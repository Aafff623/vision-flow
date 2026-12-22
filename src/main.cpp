#include "config.h"
#include "cursor_guard.h"
#include "motion_engine.h"
#include "d3d_renderer.h"
#include "settings_ui.h"
#include "tray_ui.h"

#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='amd64' publicKeyToken='6595b64144ccf1df' language='*'\"")

#include <Windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace {

using namespace fc;

constexpr UINT WM_APP_UPDATE_TRAY      = WM_APP + 20;
constexpr UINT WM_APP_REFRESH_TOPMOST  = WM_APP + 21;
constexpr UINT WM_APP_DESTROY_RETIRED  = WM_APP + 22;

struct PendingSample {
    float x;
    float y;
    double t;
};

struct PendingClick {
    bool down;
    float x;
    float y;
    double t;
};

class AppController {
public:
    AppController() {
        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        qpcFreq_ = static_cast<double>(freq.QuadPart);
    }

    double NowSec() const {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        return static_cast<double>(now.QuadPart) / qpcFreq_;
    }

    std::wstring GetExeDirectory() const {
        wchar_t buf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        std::wstring path(buf);
        size_t pos = path.find_last_of(L"\\/");
        return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
    }

    int Run(HINSTANCE hInstance, const std::wstring& previewOutPath, const std::wstring& shapesOutPath, const std::wstring& customOutPath, bool openSettingsOnStart) {
        hInstance_ = hInstance;
        std::wstring cfgPath = GetExeDirectory() + L"\\config.json";
        configMgr_ = std::make_unique<ConfigManager>(cfgPath);
        configMgr_->Load();

        // Offline GPU visual verification modes (no desktop overlay windows needed)
        if (!previewOutPath.empty() || !shapesOutPath.empty() || !customOutPath.empty()) {
            D3DRenderer renderer;
            if (!renderer.InitializeDeviceOnly()) return 2;
            bool ok = true;
            if (!previewOutPath.empty()) {
                ok = ok && renderer.RenderVerificationSheet(previewOutPath, configMgr_->Get());
            }
            if (!shapesOutPath.empty()) {
                ok = ok && renderer.RenderShapesShowcase(shapesOutPath, configMgr_->Get());
            }
            if (!customOutPath.empty()) {
                ok = ok && renderer.RenderCustomShowcase(customOutPath, configMgr_->Get());
            }
            renderer.Shutdown();
            return ok ? 0 : 3;
        }

        // Single-instance check (if already running and --settings passed, focus existing settings!)
        HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\FluidCursor_SingleInstance_Mutex");
        if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (mutex) CloseHandle(mutex);
            if (openSettingsOnStart) {
                if (HWND existing = FindWindowW(L"FluidCursorHostWindowClass", nullptr)) {
                    PostMessageW(existing, WM_COMMAND, CMD_OPEN_SETTINGS, 0);
                }
            }
            return 0;
        }

        wakeEvent_ = CreateEventW(nullptr, FALSE, TRUE, nullptr);
        stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        guardianEventName_ = L"Local\\FluidCursor_GracefulExit_" + std::to_wstring(GetCurrentProcessId());
        gracefulRestoreEvent_ = CreateEventW(nullptr, TRUE, FALSE, guardianEventName_.c_str());
        if (!gracefulRestoreEvent_) {
            CloseHandle(stopEvent_);
            CloseHandle(wakeEvent_);
            CloseHandle(mutex);
            return 1;
        }

        // Launch tiny zero-CPU guardian child process so abnormal termination restores cursors.
        SpawnCursorGuardian();

        // Register hidden message window AND all overlay windows strictly on the main UI thread.
        // Because the main thread NEVER performs blocking D3D/DWM/VBlank/RPC/file calls,
        // Windows can never flag FluidCursorOverlay as "Not Responding" or ghost the screen!
        if (!CreateHostWindow()) {
            CloseHandle(stopEvent_);
            CloseHandle(wakeEvent_);
            CloseHandle(gracefulRestoreEvent_);
            CloseHandle(mutex);
            return 1;
        }

        if (!D3DRenderer::RegisterOverlayClass(hInstance_)) {
            DestroyWindow(hostHwnd_);
            CloseHandle(stopEvent_);
            CloseHandle(wakeEvent_);
            CloseHandle(gracefulRestoreEvent_);
            CloseHandle(mutex);
            return 1;
        }

        RebuildOverlayWindowsOnMainThread();

        if (!tray_.Initialize(hostHwnd_)) {
            D3DRenderer::DestroyOverlayWindows(activeOverlays_);
            DestroyWindow(hostHwnd_);
            CloseHandle(stopEvent_);
            CloseHandle(wakeEvent_);
            CloseHandle(gracefulRestoreEvent_);
            CloseHandle(mutex);
            return 1;
        }

        RegisterRawMouseInput();
        RegisterHotKey(hostHwnd_, HOTKEY_TOGGLE_ID, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M');

        // Start dedicated D3D11 + DirectComposition render thread (owns ZERO HWNDs)
        running_.store(true, std::memory_order_release);
        renderThread_ = std::thread(&AppController::RenderThreadMain, this);

        if (openSettingsOnStart) {
            OpenSettingsWindow();
        }

        // Pure non-blocking Win32 UI message loop (with dialog keyboard navigation for SettingsUI)
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (settingsUI_.IsOpen() && IsDialogMessageW(settingsUI_.Handle(), &msg)) {
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        settingsUI_.Close();

        // Graceful shutdown: stop render thread FIRST so all DirectComposition targets detach
        // cleanly before main thread destroys overlay HWNDs.
        running_.store(false, std::memory_order_release);
        SetEvent(stopEvent_);
        SetEvent(wakeEvent_);
        if (renderThread_.joinable()) {
            renderThread_.join();
        }

        UnregisterHotKey(hostHwnd_, HOTKEY_TOGGLE_ID);
        tray_.Shutdown();
        DestroyRetiredOverlaysOnMainThread();
        D3DRenderer::DestroyOverlayWindows(activeOverlays_);
        DestroyWindow(hostHwnd_);
        SetEvent(gracefulRestoreEvent_);
        CloseHandle(stopEvent_);
        CloseHandle(wakeEvent_);
        CloseHandle(gracefulRestoreEvent_);
        CloseHandle(mutex);

        return 0;
    }

private:
    void SpawnCursorGuardian() const {
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) return;
        DWORD selfPid = GetCurrentProcessId();
        std::wstring cmdLine = L"\"";
        cmdLine += exePath;
        cmdLine += L"\" --cursor-guardian ";
        cmdLine += std::to_wstring(selfPid);
        cmdLine += L" \"";
        cmdLine += guardianEventName_;
        cmdLine += L"\"";

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back(L'\0');

        if (CreateProcessW(
                exePath,
                cmdBuf.data(),
                nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    bool CreateHostWindow() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = StaticHostWndProc;
        wc.hInstance = hInstance_;
        wc.lpszClassName = L"FluidCursorHostWindowClass";
        RegisterClassExW(&wc);

        hostHwnd_ = CreateWindowExW(
            0,
            wc.lpszClassName,
            L"FluidCursorHost",
            WS_OVERLAPPEDWINDOW,
            0, 0, 0, 0,
            nullptr, nullptr, hInstance_, this);
        taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
        return hostHwnd_ != nullptr;
    }

    void RebuildOverlayWindowsOnMainThread() {
        auto fresh = D3DRenderer::CreateOverlayWindows(hInstance_);
        {
            std::lock_guard<std::mutex> lk(overlayMutex_);
            // Keep old HWNDs alive until renderThread_ finishes detaching DComp targets
            // and signals WM_APP_DESTROY_RETIRED back to mainThread.
            for (const auto& old : activeOverlays_) {
                pendingRetireOverlays_.push_back(old);
            }
            activeOverlays_ = fresh;
            sharedOverlayDescs_ = fresh;
            ++overlayGen_;
        }
        SetEvent(wakeEvent_);
    }

    void DestroyRetiredOverlaysOnMainThread() {
        std::vector<MonitorWindowDesc> toDestroy;
        {
            std::lock_guard<std::mutex> lk(overlayMutex_);
            toDestroy.swap(readyToDestroyOverlays_);
            if (!running_.load(std::memory_order_acquire)) {
                for (const auto& rem : pendingRetireOverlays_) {
                    toDestroy.push_back(rem);
                }
                pendingRetireOverlays_.clear();
            }
        }
        D3DRenderer::DestroyOverlayWindows(toDestroy);
    }

    void RegisterRawMouseInput() {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01; // Generic desktop controls
        rid.usUsage = 0x02;     // Mouse
        rid.dwFlags = RIDEV_INPUTSINK;
        rid.hwndTarget = hostHwnd_;
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
    }

    void HandleRawInput(HRAWINPUT hRaw) {
        UINT size = 0;
        if (GetRawInputData(hRaw, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) {
            return;
        }
        if (size > rawBuf_.size()) rawBuf_.resize(size);
        if (GetRawInputData(hRaw, RID_INPUT, rawBuf_.data(), &size, sizeof(RAWINPUTHEADER)) != size) {
            return;
        }

        const auto* raw = reinterpret_cast<const RAWINPUT*>(rawBuf_.data());
        if (raw->header.dwType != RIM_TYPEMOUSE) return;

        const RAWMOUSE& m = raw->data.mouse;
        POINT pt{};
        if (!GetCursorPos(&pt)) return;
        double now = NowSec();

        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(inputMutex_);
            if (m.lLastX != 0 || m.lLastY != 0) {
                pendingSamples_.push_back({ static_cast<float>(pt.x), static_cast<float>(pt.y), now });
                if (pendingSamples_.size() > 256) {
                    pendingSamples_.erase(pendingSamples_.begin(), pendingSamples_.begin() + 128);
                }
                wake = true;
            }
            if (m.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN)) {
                pendingClicks_.push_back({ true, static_cast<float>(pt.x), static_cast<float>(pt.y), now });
                wake = true;
            }
            if (m.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP)) {
                pendingClicks_.push_back({ false, static_cast<float>(pt.x), static_cast<float>(pt.y), now });
                wake = true;
            }
        }
        if (wake) {
            SetEvent(wakeEvent_);
        }
    }

    void SyncSettingsWindow() {
        if (!settingsUI_.IsOpen()) return;
        AppConfig cfgCopy;
        {
            std::lock_guard<std::mutex> lk(configMutex_);
            cfgCopy = configMgr_->Get();
        }
        settingsUI_.SyncFromState(
            userEnabled_.load(std::memory_order_acquire),
            cfgCopy,
            TrayUI::IsAutoStartEnabled());
    }

    void OpenSettingsWindow() {
        AppConfig cfgCopy;
        {
            std::lock_guard<std::mutex> lk(configMutex_);
            cfgCopy = configMgr_->Get();
        }

        SettingsCallbacks cb{};
        cb.onConfigChanged = [this](const AppConfig& nextCfg, bool saveToDisk) {
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->UpdateConfig(nextCfg, saveToDisk);
            }
            tray_.UpdateTooltip(userEnabled_.load(std::memory_order_acquire), nextCfg.preset);
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
        };
        cb.onEnabledChanged = [this](bool nextEnabled) {
            userEnabled_.store(nextEnabled, std::memory_order_release);
            ThemePreset preset = ThemePreset::Mist;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                preset = configMgr_->Get().preset;
            }
            tray_.UpdateTooltip(nextEnabled, preset);
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
        };
        cb.onResetDefaults = [this]() {
            AppConfig fresh;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->ResetToDefaults();
                fresh = configMgr_->Get();
            }
            tray_.UpdateTooltip(userEnabled_.load(std::memory_order_acquire), fresh.preset);
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            SyncSettingsWindow();
        };
        cb.onOpenConfigFile = [this]() {
            HandleCommand(CMD_OPEN_CONFIG);
        };
        cb.onRestoreCursors = []() {
            CursorGuard::EmergencyRestoreSystemCursors();
        };
        cb.onAutoStartChanged = [](bool en) {
            TrayUI::SetAutoStartEnabled(en);
        };

        settingsUI_.ShowOrFocus(
            hInstance_,
            tray_.Icon(),
            userEnabled_.load(std::memory_order_acquire),
            cfgCopy,
            TrayUI::IsAutoStartEnabled(),
            cb);
    }

    void HandleCommand(UINT cmd) {
        // Never hold configMutex_ across Shell/Tray/Registry/SystemParametersInfo calls!
        bool needTooltipUpdate = false;
        bool openConfigFile = false;
        std::wstring cfgPathCopy;
        ThemePreset presetForTip = ThemePreset::Mist;
        bool enabledForTip = userEnabled_.load(std::memory_order_acquire);

        switch (cmd) {
        case CMD_OPEN_SETTINGS:
            OpenSettingsWindow();
            return;

        case CMD_TOGGLE_ENABLE: {
            enabledForTip = !enabledForTip;
            userEnabled_.store(enabledForTip, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                presetForTip = configMgr_->Get().preset;
            }
            needTooltipUpdate = true;
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        }
        case CMD_PRESET_MIST:
        case CMD_PRESET_SKYDIVE:
        case CMD_PRESET_OBSIDIAN:
        case CMD_PRESET_PURE:
        case CMD_PRESET_CUSTOM: {
            ThemePreset nextPreset = ThemePreset::Mist;
            if (cmd == CMD_PRESET_SKYDIVE) nextPreset = ThemePreset::Skydive;
            else if (cmd == CMD_PRESET_OBSIDIAN) nextPreset = ThemePreset::Obsidian;
            else if (cmd == CMD_PRESET_PURE) nextPreset = ThemePreset::Pure;
            else if (cmd == CMD_PRESET_CUSTOM) nextPreset = ThemePreset::Custom;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->SetPreset(nextPreset);
            }
            presetForTip = nextPreset;
            needTooltipUpdate = true;
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        }
        case CMD_STYLE_SKYDIVE:
        case CMD_STYLE_CLASSIC:
        case CMD_STYLE_OSU:
        case CMD_STYLE_DOT:
        case CMD_STYLE_CUSTOM: {
            CursorStyle nextStyle = CursorStyle::Skydive;
            if (cmd == CMD_STYLE_CLASSIC) nextStyle = CursorStyle::Classic;
            else if (cmd == CMD_STYLE_OSU) nextStyle = CursorStyle::Osu;
            else if (cmd == CMD_STYLE_DOT) nextStyle = CursorStyle::Dot;
            else if (cmd == CMD_STYLE_CUSTOM) nextStyle = CursorStyle::Custom;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->SetCursorStyle(nextStyle);
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        }
        case CMD_TRAIL_COMET:
        case CMD_TRAIL_NEON:
        case CMD_TRAIL_BEADS:
        case CMD_TRAIL_MINIMAL: {
            TrailStyle nextTrail = TrailStyle::Comet;
            if (cmd == CMD_TRAIL_NEON) nextTrail = TrailStyle::Neon;
            else if (cmd == CMD_TRAIL_BEADS) nextTrail = TrailStyle::Beads;
            else if (cmd == CMD_TRAIL_MINIMAL) nextTrail = TrailStyle::Minimal;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->SetTrailStyle(nextTrail);
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        }
        case CMD_AUTOHIDE_OFF:
        case CMD_AUTOHIDE_2S:
        case CMD_AUTOHIDE_5S:
        case CMD_AUTOHIDE_10S: {
            float delaySec = 0.0f;
            if (cmd == CMD_AUTOHIDE_2S) delaySec = 2.0f;
            else if (cmd == CMD_AUTOHIDE_5S) delaySec = 5.0f;
            else if (cmd == CMD_AUTOHIDE_10S) delaySec = 10.0f;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->SetAutoHideDelaySec(delaySec);
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        }
        case CMD_TOGGLE_HIDE_ARROW:
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->Mutable().hideSystemArrow = !configMgr_->Get().hideSystemArrow;
                configMgr_->Save();
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        case CMD_TOGGLE_DIR_RECOVER:
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->Mutable().directionalRecovery = !configMgr_->Get().directionalRecovery;
                configMgr_->Save();
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        case CMD_TOGGLE_CLICK_PULSE:
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->Mutable().clickPulse = !configMgr_->Get().clickPulse;
                configMgr_->Save();
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        case CMD_TOGGLE_CLICK_BURST:
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->Mutable().clickBurst = !configMgr_->Get().clickBurst;
                configMgr_->Save();
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        case CMD_TOGGLE_FULLSCREEN:
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->Mutable().pauseInFullscreen = !configMgr_->Get().pauseInFullscreen;
                configMgr_->Save();
            }
            configDirty_.store(true, std::memory_order_release);
            SetEvent(wakeEvent_);
            break;
        case CMD_OPEN_CONFIG:
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                configMgr_->Save();
                cfgPathCopy = configMgr_->Path();
            }
            openConfigFile = true;
            break;
        case CMD_TOGGLE_AUTOSTART:
            TrayUI::SetAutoStartEnabled(!TrayUI::IsAutoStartEnabled());
            break;
        case CMD_RESTORE_CURSOR:
            CursorGuard::EmergencyRestoreSystemCursors();
            break;
        case CMD_EXIT:
            PostQuitMessage(0);
            break;
        default:
            break;
        }

        if (needTooltipUpdate) {
            tray_.UpdateTooltip(enabledForTip, presetForTip);
        }
        SyncSettingsWindow();
        if (openConfigFile && !cfgPathCopy.empty()) {
            ShellExecuteW(nullptr, L"open", cfgPathCopy.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }

    static LRESULT CALLBACK StaticHostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        AppController* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = static_cast<AppController*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) return self->HostWndProc(hwnd, msg, wParam, lParam);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == taskbarCreatedMsg_) {
            tray_.ReAdd();
            return 0;
        }

        switch (msg) {
        case WM_INPUT:
            HandleRawInput(reinterpret_cast<HRAWINPUT>(lParam));
            return 0;

        case WM_HOTKEY:
            if (wParam == HOTKEY_TOGGLE_ID) {
                HandleCommand(CMD_TOGGLE_ENABLE);
            }
            return 0;

        case WM_TRAY_ICON:
            if (lParam == WM_LBUTTONDBLCLK) {
                OpenSettingsWindow();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                AppConfig cfgCopy;
                {
                    std::lock_guard<std::mutex> lk(configMutex_);
                    cfgCopy = configMgr_->Get();
                }
                tray_.ShowContextMenu(
                    hwnd,
                    userEnabled_.load(std::memory_order_acquire),
                    cfgCopy,
                    [this](bool open) {
                        menuOpen_.store(open, std::memory_order_release);
                        SetEvent(wakeEvent_);
                    });
            }
            return 0;

        case WM_COMMAND:
            HandleCommand(LOWORD(wParam));
            return 0;

        case WM_APP_UPDATE_TRAY: {
            ThemePreset preset = ThemePreset::Mist;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                preset = configMgr_->Get().preset;
            }
            tray_.UpdateTooltip(userEnabled_.load(std::memory_order_acquire), preset);
            SyncSettingsWindow();
            return 0;
        }

        case WM_APP_REFRESH_TOPMOST:
            D3DRenderer::RefreshOverlayTopmost(activeOverlays_);
            return 0;

        case WM_APP_DESTROY_RETIRED:
            DestroyRetiredOverlaysOnMainThread();
            return 0;

        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            RebuildOverlayWindowsOnMainThread();
            return 0;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                RebuildOverlayWindowsOnMainThread();
            }
            return TRUE;

        case WM_QUERYENDSESSION:
        case WM_ENDSESSION:
            CursorGuard::EmergencyRestoreSystemCursors();
            if (msg == WM_ENDSESSION && wParam) {
                PostQuitMessage(0);
            }
            return TRUE;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }

    static HANDLE CreateHighResFrameTimer() {
        HANDLE h = CreateWaitableTimerExW(
            nullptr, nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_ALL_ACCESS);
        if (!h) {
            h = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        }
        return h;
    }

    void WaitBoundedSec(HANDLE timer, double seconds) const {
        const double clamped = std::clamp(seconds, 0.0005, 0.060);
        if (timer) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(clamped * 10000000.0);
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                HANDLE waitHandles[2] = { stopEvent_, timer };
                WaitForMultipleObjects(2, waitHandles, FALSE, static_cast<DWORD>(clamped * 1000.0) + 15);
                return;
            }
        }
        WaitForSingleObject(stopEvent_, static_cast<DWORD>(std::max(1.0, clamped * 1000.0)));
    }

    void RenderThreadMain() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        timeBeginPeriod(1);

        HANDLE frameTimer = CreateHighResFrameTimer();

        D3DRenderer renderer;
        CursorGuard cursorGuard;
        MotionEngine motion;

        if (!renderer.InitializeDeviceOnly()) {
            if (frameTimer) CloseHandle(frameTimer);
            timeEndPeriod(1);
            CoUninitialize();
            return;
        }
        cursorGuard.Initialize();

        uint64_t attachedGen = 0;
        std::vector<MonitorWindowDesc> currentDescs;
        {
            std::lock_guard<std::mutex> lk(overlayMutex_);
            currentDescs = sharedOverlayDescs_;
            attachedGen = overlayGen_;
        }
        renderer.AttachMonitors(currentDescs);

        POINT initPt{};
        if (!GetCursorPos(&initPt)) {
            initPt = { 0, 0 };
        }
        motion.Reset(
            static_cast<float>(initPt.x),
            static_cast<float>(initPt.y),
            NowSec(),
            renderer.GetDpiScaleAt(initPt));

        AppConfig activeCfg{};
        {
            std::lock_guard<std::mutex> lk(configMutex_);
            activeCfg = configMgr_->Get();
        }

        CursorControlMode prevMode = CursorControlMode::Suspended;
        CursorShape prevShape = CursorShape::Arrow;
        POINT lastSeenPt = initPt;
        bool needFinalStaticFrame = true;
        ULONGLONG lastHotReloadCheckMs = GetTickCount64();
        ULONGLONG lastTopmostCheckMs = GetTickCount64();
        double nextFrameDeadlineSec = NowSec();

        std::vector<PendingSample> localSamples;
        std::vector<PendingClick> localClicks;
        localSamples.reserve(64);
        localClicks.reserve(16);
        MotionSnapshot snap;
        snap.trail.reserve(MotionEngine::kMaxShaderTrailPoints);

        while (running_.load(std::memory_order_acquire)) {
            // 1. Check if mainThread rebuilt overlay HWNDs (display change / DPI change / resume)
            uint64_t desiredGen = 0;
            {
                std::lock_guard<std::mutex> lk(overlayMutex_);
                desiredGen = overlayGen_;
                if (desiredGen != attachedGen) {
                    currentDescs = sharedOverlayDescs_;
                }
            }
            if (desiredGen != attachedGen) {
                // Detach all DComp targets from old HWNDs BEFORE signaling mainThread to destroy them
                renderer.DetachMonitors();
                {
                    std::lock_guard<std::mutex> lk(overlayMutex_);
                    for (const auto& old : pendingRetireOverlays_) {
                        readyToDestroyOverlays_.push_back(old);
                    }
                    pendingRetireOverlays_.clear();
                }
                PostMessageW(hostHwnd_, WM_APP_DESTROY_RETIRED, 0, 0);

                renderer.HandleDeviceLostIfNeeded(currentDescs);
                renderer.AttachMonitors(currentDescs);
                attachedGen = desiredGen;
                needFinalStaticFrame = true;
            } else if (renderer.NeedsDeviceReset()) {
                renderer.HandleDeviceLostIfNeeded(currentDescs);
                needFinalStaticFrame = true;
            }

            // 2. Periodic config.json hot-reload check (every 800ms; never calls Tray UI from render thread!)
            ULONGLONG tickMs = GetTickCount64();
            bool cfgWasDirty = configDirty_.exchange(false, std::memory_order_acq_rel);
            if (cfgWasDirty || (tickMs - lastHotReloadCheckMs >= 800)) {
                lastHotReloadCheckMs = tickMs;
                bool reloaded = false;
                {
                    std::lock_guard<std::mutex> lk(configMutex_);
                    reloaded = configMgr_->PollHotReload();
                    if (cfgWasDirty || reloaded) {
                        activeCfg = configMgr_->Get();
                        needFinalStaticFrame = true;
                    }
                }
                if (reloaded) {
                    PostMessageW(hostHwnd_, WM_APP_UPDATE_TRAY, 0, 0);
                }
            }

            // 3. Pull queued Raw Input samples & clicks
            localSamples.clear();
            localClicks.clear();
            {
                std::lock_guard<std::mutex> lk(inputMutex_);
                localSamples.swap(pendingSamples_);
                localClicks.swap(pendingClicks_);
            }

            double nowSec = NowSec();
            POINT curPt{};
            bool desktopAccessible = (GetCursorPos(&curPt) != FALSE);
            if (!desktopAccessible) {
                curPt = lastSeenPt;
            }

            const bool effectiveEnabled =
                userEnabled_.load(std::memory_order_acquire) &&
                !menuOpen_.load(std::memory_order_acquire);

            auto overlays = renderer.GetOverlayWindows();
            CursorGuardState guard = cursorGuard.Update(
                effectiveEnabled,
                activeCfg.hideSystemArrow,
                activeCfg.pauseInFullscreen,
                desktopAccessible,
                curPt,
                overlays);

            const bool visible = (guard.mode != CursorControlMode::Suspended);
            const bool showCursorShape = (guard.mode == CursorControlMode::CustomCursorAndTrail);

            if (guard.requestTopmostRefresh) {
                PostMessageW(hostHwnd_, WM_APP_REFRESH_TOPMOST, 0, 0);
            }

            const bool prevVisible = (prevMode != CursorControlMode::Suspended);
            if (guard.mode != prevMode || guard.shape != prevShape) {
                prevMode = guard.mode;
                prevShape = guard.shape;
                needFinalStaticFrame = true;
                if (!visible || !prevVisible) {
                    motion.Reset(
                        static_cast<float>(curPt.x),
                        static_cast<float>(curPt.y),
                        nowSec,
                        renderer.GetDpiScaleAt(curPt),
                        guard.shape);
                    lastSeenPt = curPt;
                }
            }

            // 4. When Suspended (elevated installer, UAC Secure Desktop, hung app, spinning wait cursor,
            //    Win11 Control Center, IME candidate window, fullscreen game, or paused):
            //    Never push motion samples and NEVER busy-spin! Clear overlay once and sleep cleanly.
            if (!visible) {
                if (desktopAccessible) {
                    lastSeenPt = curPt;
                }
                if (needFinalStaticFrame) {
                    MotionSnapshot emptySnap{};
                    if (renderer.RenderFrame(emptySnap, activeCfg, false, false, true)) {
                        needFinalStaticFrame = false;
                    }
                }

                if (!desktopAccessible) {
                    // UAC Secure Desktop or Lock Screen: gentle 60ms low-power poll
                    WaitForSingleObject(stopEvent_, 60);
                } else if (!localSamples.empty() || !localClicks.empty()) {
                    // Mouse is actively moving over an elevated installer / Control Center / IME:
                    // throttle to ~70Hz (< 0.1% CPU) instead of busy-spinning at 100% CPU!
                    WaitBoundedSec(frameTimer, 0.014);
                } else {
                    HANDLE waitHandles[2] = { stopEvent_, wakeEvent_ };
                    WaitForMultipleObjects(2, waitHandles, FALSE, 50);
                }
                nextFrameDeadlineSec = NowSec();
                continue;
            }

            // 5. Active desktop mode: feed Raw Input samples & clicks into MotionEngine
            for (const auto& s : localSamples) {
                motion.PushSample(s.x, s.y, s.t);
            }
            if (curPt.x != lastSeenPt.x || curPt.y != lastSeenPt.y) {
                motion.PushSample(static_cast<float>(curPt.x), static_cast<float>(curPt.y), nowSec);
                lastSeenPt = curPt;
                needFinalStaticFrame = true;
            }
            for (const auto& c : localClicks) {
                motion.OnMouseButton(c.down, c.x, c.y, c.t);
                needFinalStaticFrame = true;
            }

            // Gently ask mainThread to refresh topmost Z-order only while actively visible & moving
            if (!localSamples.empty() && (tickMs - lastTopmostCheckMs >= 1500)) {
                lastTopmostCheckMs = tickMs;
                PostMessageW(hostHwnd_, WM_APP_REFRESH_TOPMOST, 0, 0);
            }

            float dpiScale = renderer.GetDpiScaleAt(curPt);
            motion.Step(nowSec, dpiScale, activeCfg, showCursorShape, guard.shape, snap);

            if (!snap.isIdle || needFinalStaticFrame) {
                const bool mustSubmit = snap.isIdle || needFinalStaticFrame || (snap.masterOpacity <= 0.002f);
                bool submitted = renderer.RenderFrame(snap, activeCfg, showCursorShape, true, mustSubmit);
                if (submitted) {
                    needFinalStaticFrame = false;
                }

                if (!snap.isIdle) {
                    // Pace smoothly to the active monitor's native refresh rate using a bounded high-res timer.
                    // If low-end GPU backpressure skipped this tick, pause briefly (2ms) so next tick gets freshest mouse pos!
                    if (!submitted) {
                        WaitBoundedSec(frameTimer, 0.002);
                        nextFrameDeadlineSec = NowSec();
                    } else {
                        const double intervalSec = 1.0 / static_cast<double>(std::max(renderer.GetRefreshHzAt(curPt), 30.0f));
                        double nowAfter = NowSec();
                        if (nextFrameDeadlineSec < nowAfter - intervalSec) {
                            nextFrameDeadlineSec = nowAfter + intervalSec;
                        } else {
                            nextFrameDeadlineSec += intervalSec;
                        }
                        double remainSec = nextFrameDeadlineSec - nowAfter;
                        if (remainSec > 0.0004) {
                            WaitBoundedSec(frameTimer, remainSec);
                        }
                    }
                } else {
                    nextFrameDeadlineSec = NowSec();
                }
            } else {
                // Zero-CPU / Zero-GPU idle sleep: wake instantly on Raw Input movement,
                // or check periodically (45ms) for hover cursor shape, window changes, or auto-hide fade trigger.
                HANDLE waitHandles[2] = { stopEvent_, wakeEvent_ };
                WaitForMultipleObjects(2, waitHandles, FALSE, 45);
                nextFrameDeadlineSec = NowSec();
            }
        }

        cursorGuard.Shutdown();
        renderer.Shutdown();
        if (frameTimer) CloseHandle(frameTimer);
        timeEndPeriod(1);
        CoUninitialize();
    }

    HINSTANCE hInstance_ = nullptr;
    HWND hostHwnd_ = nullptr;
    HANDLE wakeEvent_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    HANDLE gracefulRestoreEvent_ = nullptr;
    std::wstring guardianEventName_;
    double qpcFreq_ = 1.0;

    std::unique_ptr<ConfigManager> configMgr_;
    TrayUI tray_;
    SettingsUI settingsUI_;

    std::mutex configMutex_;
    std::mutex inputMutex_;
    std::mutex overlayMutex_;

    // Main-thread owned live overlay HWNDs + async retire handshake lists
    std::vector<MonitorWindowDesc> activeOverlays_;
    std::vector<MonitorWindowDesc> sharedOverlayDescs_;
    std::vector<MonitorWindowDesc> pendingRetireOverlays_;
    std::vector<MonitorWindowDesc> readyToDestroyOverlays_;
    uint64_t overlayGen_ = 0;

    std::vector<PendingSample> pendingSamples_;
    std::vector<PendingClick> pendingClicks_;
    std::vector<BYTE> rawBuf_;

    std::atomic<bool> running_{ false };
    std::atomic<bool> userEnabled_{ true };
    std::atomic<bool> menuOpen_{ false };
    std::atomic<bool> configDirty_{ false };

        std::thread renderThread_;
        UINT taskbarCreatedMsg_ = 0;
};

LONG WINAPI CrashHandler(EXCEPTION_POINTERS*) {
    fc::CursorGuard::EmergencyRestoreSystemCursors();
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    // Enable Per-Monitor DPI Awareness V2 for native 4K sharpness & exact virtual desktop coordinates
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Ensure system cursors are always restored on any unexpected crash or abnormal exit
    SetUnhandledExceptionFilter(CrashHandler);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Parse optional CLI flags:
    //   --cursor-guardian <parentPid> : ultra-light watchdog restoring cursors on parent exit/kill
    //   --render-preview <path.png>   : offline GPU velocity-morph verification render
    //   --render-shapes <path.png>    : offline GPU 9-shape & cross-morph showcase render
    std::wstring previewPath;
    std::wstring shapesPath;
    std::wstring customPath;
    DWORD guardianParentPid = 0;
    std::wstring guardianEventName;
    bool openSettingsOnStart = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--settings") == 0) {
                openSettingsOnStart = true;
            } else if (i + 1 < argc && wcscmp(argv[i], L"--render-preview") == 0) {
                previewPath = argv[++i];
            } else if (i + 1 < argc && wcscmp(argv[i], L"--render-shapes") == 0) {
                shapesPath = argv[++i];
            } else if (i + 1 < argc && wcscmp(argv[i], L"--render-custom") == 0) {
                customPath = argv[++i];
            } else if (i + 1 < argc && wcscmp(argv[i], L"--cursor-guardian") == 0) {
                guardianParentPid = static_cast<DWORD>(wcstoul(argv[++i], nullptr, 10));
                if (i + 1 < argc) {
                    guardianEventName = argv[++i];
                }
            }
        }
        LocalFree(argv);
    }

    if (guardianParentPid != 0) {
        HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, guardianParentPid);
        HANDLE hGraceful = guardianEventName.empty()
            ? nullptr
            : OpenEventW(SYNCHRONIZE, FALSE, guardianEventName.c_str());
        HANDLE waits[2]{};
        DWORD count = 0;
        DWORD gracefulIndex = 0;
        if (hParent) {
            waits[count++] = hParent;
        }
        if (hGraceful) {
            gracefulIndex = count;
            waits[count++] = hGraceful;
        }
        DWORD waitResult = count ? WaitForMultipleObjects(count, waits, FALSE, INFINITE) : WAIT_FAILED;
        bool graceful = count && waitResult == WAIT_OBJECT_0 + gracefulIndex;
        if (hParent) {
            CloseHandle(hParent);
        }
        if (hGraceful) {
            CloseHandle(hGraceful);
        }
        if (!graceful) {
            fc::CursorGuard::EmergencyRestoreSystemCursors();
        }
        CoUninitialize();
        return 0;
    }

    AppController app;
    int exitCode = app.Run(hInstance, previewPath, shapesPath, customPath, openSettingsOnStart);

    CoUninitialize();
    return exitCode;
}
