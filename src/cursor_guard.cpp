#include "cursor_guard.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <cstring>
#include <cwctype>

namespace fc {

namespace {

// Standard Win32 OEM cursor resource IDs for SetSystemCursor
struct SlotSpec {
    DWORD ocrId;
    LPCWSTR idcId;
    CursorShape shape;
};

static const SlotSpec kSlots[static_cast<size_t>(CursorShape::Count)] = {
    { 32512, IDC_ARROW,    CursorShape::Arrow      }, // OCR_NORMAL
    { 32649, IDC_HAND,     CursorShape::Hand       }, // OCR_HAND
    { 32513, IDC_IBEAM,    CursorShape::IBeam      }, // OCR_IBEAM
    { 32644, IDC_SIZEWE,   CursorShape::ResizeH    }, // OCR_SIZEWE
    { 32645, IDC_SIZENS,   CursorShape::ResizeV    }, // OCR_SIZENS
    { 32642, IDC_SIZENWSE, CursorShape::ResizeNWSE }, // OCR_SIZENWSE
    { 32643, IDC_SIZENESW, CursorShape::ResizeNESW }, // OCR_SIZENESW
    { 32515, IDC_CROSS,    CursorShape::Cross      }, // OCR_CROSS
    { 32646, IDC_SIZEALL,  CursorShape::MoveAll    }  // OCR_SIZEALL
};

bool IsWindowCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    HRESULT hr = DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return SUCCEEDED(hr) && cloaked != 0;
}

bool IsOwnOverlay(HWND hwnd, const std::vector<HWND>& overlays) {
    for (HWND o : overlays) {
        if (o == hwnd) return true;
    }
    return false;
}

struct TokenPrivilegeInfo {
    bool elevated = false;
    bool uiAccess = false;
    DWORD integrityRid = SECURITY_MANDATORY_MEDIUM_RID;
};

TokenPrivilegeInfo QueryTokenPrivileges(HANDLE hProc) {
    TokenPrivilegeInfo info{};
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(hProc, TOKEN_QUERY, &hToken)) {
        return info;
    }

    TOKEN_ELEVATION elev{};
    DWORD retLen = 0;
    if (GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &retLen)) {
        info.elevated = (elev.TokenIsElevated != 0);
    }

    DWORD uiAccess = 0;
    if (GetTokenInformation(hToken, TokenUIAccess, &uiAccess, sizeof(uiAccess), &retLen)) {
        info.uiAccess = (uiAccess != 0);
    }

    BYTE ilBuf[256]{};
    if (GetTokenInformation(hToken, TokenIntegrityLevel, ilBuf, sizeof(ilBuf), &retLen)) {
        auto* til = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(ilBuf);
        if (til && til->Label.Sid) {
            UCHAR subAuthCount = *GetSidSubAuthorityCount(til->Label.Sid);
            if (subAuthCount > 0) {
                info.integrityRid = *GetSidSubAuthority(til->Label.Sid, subAuthCount - 1);
            }
        }
    }

    CloseHandle(hToken);
    return info;
}

bool EqualsIgnoreCase(const wchar_t* a, const wchar_t* b) {
    return _wcsicmp(a, b) == 0;
}

bool ContainsIgnoreCase(const wchar_t* haystack, const wchar_t* needle) {
    if (!haystack || !needle || !*needle) return false;
    const size_t nLen = wcslen(needle);
    for (const wchar_t* p = haystack; *p; ++p) {
        if (_wcsnicmp(p, needle, nLen) == 0) return true;
    }
    return false;
}

bool IsHighBandClassName(const wchar_t* cls) {
    static const wchar_t* kClasses[] = {
        L"Shell_TrayWnd",
        L"Shell_SecondaryTrayWnd",
        L"ControlCenterWindow",
        L"TopLevelWindowForOverflowXamlIsland",
        L"NotifyIconOverflowWindow",
        L"Windows.UI.Core.CoreWindow",
        L"Xaml_WindowedPopupClass",
        L"XamlExplorerHostIslandWindow",
        L"Microsoft.UI.Content.PopupWindowSiteBridge",
        L"TaskListThumbnailWnd",
        L"MultitaskingViewFrame",
        L"ForegroundStaging",
        // Windows native & third-party IME candidate/toolbar windows
        L"CiceroUIWndFrame",
        L"MSCTFIME UI",
        L"IME",
        L"Microsoft.IME.UIManager.CandidateWindow.Host",
        L"Microsoft.IME.CandidateWindow.View",
        L"SoPY_Comp",
        L"SoPY_Status",
        L"Sogou_Candidate",
        L"WeTypeCandidateWindow",
        L"Weasel"
    };
    for (const wchar_t* k : kClasses) {
        if (EqualsIgnoreCase(cls, k)) return true;
    }
    // Catch IME candidate window variants across Windows builds and third-party Chinese IMEs
    if (ContainsIgnoreCase(cls, L"CandidateWindow") ||
        ContainsIgnoreCase(cls, L"IME.UIManager") ||
        ContainsIgnoreCase(cls, L"SoPY_") ||
        ContainsIgnoreCase(cls, L"WeType") ||
        ContainsIgnoreCase(cls, L"Sogou")) {
        return true;
    }
    return false;
}

// Windows 10/11 Z-Order Band IDs (returned by user32!GetWindowBand)
constexpr DWORD kZbidDefault                = 0;
constexpr DWORD kZbidDesktop                = 1;
constexpr DWORD kZbidUIAccess               = 2;
constexpr DWORD kZbidImmersiveBackground    = 12;
constexpr DWORD kZbidGenuineWindows         = 14;
constexpr DWORD kZbidImmersiveRestricted    = 15;
constexpr DWORD kZbidLock                   = 17;
constexpr DWORD kZbidAboveLockUX            = 18;

// Returns true when `targetBand` sits strictly above `selfBand` in Windows' visual Z-band hierarchy.
bool IsBandAboveSelf(DWORD targetBand, DWORD selfBand) {
    if (targetBand == kZbidDefault || targetBand == selfBand) return false;
    if (targetBand == kZbidImmersiveBackground) return false; // sits below standard desktop

    if (selfBand == kZbidDesktop || selfBand == kZbidDefault) {
        // Every non-desktop, non-background band (UIAccess, Immersive Notification / OpenWith,
        // Shell Flyouts, System Tools, Lock, etc.) renders strictly above ZBID_DESKTOP.
        return true;
    }

    if (selfBand == kZbidUIAccess) {
        // ZBID_UIACCESS renders above standard immersive/shell/system-tools bands,
        // but still sits below Genuine Windows, Restricted, Lock, and Above-Lock UX bands.
        return targetBand == kZbidGenuineWindows ||
               targetBand == kZbidImmersiveRestricted ||
               targetBand == kZbidLock ||
               targetBand == kZbidAboveLockUX ||
               targetBand > kZbidAboveLockUX;
    }

    return targetBand > selfBand;
}

bool IsSecuritySystemProcessName(const wchar_t* exeName) {
    static const wchar_t* kSecProcs[] = {
        L"LockApp.exe",
        L"CredentialUIBroker.exe",
        L"ConsentUI.exe",
        L"SmartScreen.exe",
        L"UserAccountBroker.exe"
    };
    for (const wchar_t* k : kSecProcs) {
        if (EqualsIgnoreCase(exeName, k)) return true;
    }
    return false;
}

bool IsHighBandProcessName(const wchar_t* exeName) {
    static const wchar_t* kProcs[] = {
        L"ShellHost.exe",
        L"ShellExperienceHost.exe",
        L"StartMenuExperienceHost.exe",
        L"SearchHost.exe",
        L"SearchApp.exe",
        L"TextInputHost.exe",
        L"ScreenClippingHost.exe",
        L"OpenWith.exe",
        L"PickerHost.exe",
        L"FilePicker.exe",
        L"LockApp.exe",
        L"CredentialUIBroker.exe",
        L"ConsentUI.exe",
        L"SmartScreen.exe",
        L"UserAccountBroker.exe",
        // Native Windows & popular Chinese IME host processes (run in ZBID_UIACCESS / high band)
        L"ChsIME.exe",
        L"ChtIME.exe",
        L"JpnIME.exe",
        L"KorIME.exe",
        L"ctfmon.exe",
        L"TabTip.exe",
        L"SogouCloud.exe",
        L"SGTool.exe",
        L"WeType.exe",
        L"WeTypeService.exe",
        L"WeTypeRenderer.exe",
        L"QQPYUser.exe",
        L"BaiduIME.exe",
        L"WeaselServer.exe"
    };
    for (const wchar_t* k : kProcs) {
        if (EqualsIgnoreCase(exeName, k)) return true;
    }
    return false;
}

} // namespace

CursorGuard::CursorGuard() = default;

CursorGuard::~CursorGuard() {
    Shutdown();
}

bool CursorGuard::CreateTransparentCursorSlots() {
    // Give each slot its own unique transparent 32x32 cursor object so Windows maintains
    // a distinct shared HCURSOR handle per slot, enabling exact 1:1 shape identification!
    BYTE andMask[128];
    BYTE xorMask[128];
    std::memset(andMask, 0xFF, sizeof(andMask));
    std::memset(xorMask, 0x00, sizeof(xorMask));

    for (size_t i = 0; i < kSlotCount; ++i) {
        transparentCursors_[i] = CreateCursor(
            GetModuleHandleW(nullptr),
            static_cast<int>(i), 0, // distinct dummy hotspot on invisible 32x32 avoids any OS dedup
            32, 32,
            andMask, xorMask);
        if (!transparentCursors_[i]) return false;
    }
    return true;
}

bool CursorGuard::Initialize() {
    if (initialized_) return true;

    auto selfPriv = QueryTokenPrivileges(GetCurrentProcess());
    selfElevated_ = selfPriv.elevated;
    selfUIAccess_ = selfPriv.uiAccess;
    selfOverlayBand_ = selfUIAccess_ ? kZbidUIAccess : kZbidDesktop;
    selfBandQueried_ = false;

    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        getWindowBand_ = reinterpret_cast<GetWindowBandFn>(GetProcAddress(hUser32, "GetWindowBand"));
    }

    for (size_t i = 0; i < kSlotCount; ++i) {
        HCURSOR shared = LoadCursorW(nullptr, kSlots[i].idcId);
        sharedHandles_[i] = shared;
        if (shared) {
            savedCursors_[i] = static_cast<HCURSOR>(CopyIcon(shared));
        }
    }

    if (!CreateTransparentCursorSlots()) {
        return false;
    }
    initialized_ = true;
    return true;
}

void CursorGuard::Shutdown() {
    cursorsHidden_ = false;
    selfBandQueried_ = false;
    lastRestoreAttemptMs_ = 0;
    RestoreSavedCursors();

    for (size_t i = 0; i < kSlotCount; ++i) {
        if (transparentCursors_[i]) {
            DestroyCursor(transparentCursors_[i]);
            transparentCursors_[i] = nullptr;
        }
        if (savedCursors_[i]) {
            DestroyCursor(savedCursors_[i]);
            savedCursors_[i] = nullptr;
        }
        sharedHandles_[i] = nullptr;
    }
    initialized_ = false;
}

void CursorGuard::EmergencyRestoreSystemCursors() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Control Panel\\Cursors",
            0,
            KEY_READ,
            &key) != ERROR_SUCCESS) {
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        return;
    }

    bool restoredAny = false;
    static const wchar_t* kRegistryNames[kSlotCount] = {
        L"Arrow", L"Hand", L"IBeam", L"SizeWE", L"SizeNS",
        L"SizeNWSE", L"SizeNESW", L"Crosshair", L"SizeAll"
    };
    for (size_t i = 0; i < kSlotCount; ++i) {
        const auto& slot = kSlots[i];
        wchar_t path[1024]{};
        DWORD size = sizeof(path);
        DWORD type = 0;
        if (RegQueryValueExW(
                key,
                kRegistryNames[i],
                nullptr,
                &type,
                reinterpret_cast<LPBYTE>(path),
                &size) != ERROR_SUCCESS) {
            continue;
        }
        if (type == REG_EXPAND_SZ) {
            wchar_t expanded[1024]{};
            if (ExpandEnvironmentStringsW(path, expanded, 1024) != 0) {
                wcscpy_s(path, expanded);
            }
        }
        HCURSOR cursor = LoadCursorFromFileW(path);
        if (cursor && SetSystemCursor(cursor, slot.ocrId)) {
            restoredAny = true;
        } else if (cursor) {
            DestroyCursor(cursor);
        }
    }
    RegCloseKey(key);

    if (!restoredAny) {
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    }
}

void CursorGuard::SetCursorsHidden(bool hide) {
    if (!initialized_ || cursorsHidden_ == hide) return;

    if (hide) {
        bool anySucceeded = false;
        for (size_t i = 0; i < kSlotCount; ++i) {
            if (!transparentCursors_[i]) continue;
            HCURSOR copy = static_cast<HCURSOR>(CopyIcon(transparentCursors_[i]));
            if (copy) {
                if (SetSystemCursor(copy, kSlots[i].ocrId)) {
                    anySucceeded = true;
                } else {
                    DestroyCursor(copy);
                }
            }
            sharedHandles_[i] = LoadCursorW(nullptr, kSlots[i].idcId);
        }
        if (anySucceeded) {
            cursorsHidden_ = true;
            lastRestoreAttemptMs_ = 0;
        }
    } else {
        RestoreSavedCursors();
    }
}

void CursorGuard::RestoreSavedCursors() {
    if (!initialized_) return;

    ULONGLONG nowMs = GetTickCount64();
    if (lastRestoreAttemptMs_ != 0 && (nowMs - lastRestoreAttemptMs_ < 250)) {
        return;
    }
    lastRestoreAttemptMs_ = nowMs;

    bool allRestored = true;
    for (size_t i = 0; i < kSlotCount; ++i) {
        if (savedCursors_[i]) {
            HCURSOR copy = static_cast<HCURSOR>(CopyIcon(savedCursors_[i]));
            if (copy) {
                if (!SetSystemCursor(copy, kSlots[i].ocrId)) {
                    DestroyCursor(copy);
                    allRestored = false;
                }
            } else {
                allRestored = false;
            }
        } else {
            allRestored = false;
        }
        sharedHandles_[i] = LoadCursorW(nullptr, kSlots[i].idcId);
    }
    bool restored = allRestored;
    if (!restored) {
        if (nowMs - lastEmergencyRestoreMs_ >= 1000) {
            lastEmergencyRestoreMs_ = nowMs;
            if (SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0) != FALSE) {
                restored = true;
            }
        }
        for (size_t i = 0; i < kSlotCount; ++i) {
            sharedHandles_[i] = LoadCursorW(nullptr, kSlots[i].idcId);
        }
    }
    if (restored) {
        cursorsHidden_ = false;
        lastRestoreAttemptMs_ = 0;
    }
}

bool CursorGuard::DetectShapeFromHandle(HCURSOR hCur, CursorShape& outShape) const {
    if (!hCur) return false;
    for (size_t i = 0; i < kSlotCount; ++i) {
        if (hCur == sharedHandles_[i] || hCur == LoadCursorW(nullptr, kSlots[i].idcId)) {
            outShape = kSlots[i].shape;
            return true;
        }
    }
    return false;
}

bool CursorGuard::IsBusyWaitCursor(HCURSOR hCur) const {
    if (!hCur) return false;
    return hCur == LoadCursorW(nullptr, IDC_WAIT) ||
           hCur == LoadCursorW(nullptr, IDC_APPSTARTING);
}

bool CursorGuard::IsFullscreenAppActive() const {
    // Pure local Win32 check (zero Explorer/Shell RPC like SHQueryUserNotificationState,
    // which can block when installers refresh Shell icons or Explorer is busy).
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;

    wchar_t cls[64]{};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 ||
        wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 ||
        wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        return false;
    }

    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if ((style & WS_CAPTION) != 0) {
        return false;
    }

    RECT wr{};
    if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    if (wr.left <= mi.rcMonitor.left &&
        wr.top <= mi.rcMonitor.top &&
        wr.right >= mi.rcMonitor.right &&
        wr.bottom >= mi.rcMonitor.bottom) {
        return !IsWindowCloaked(fg);
    }
    return false;
}

bool CursorGuard::IsHighBandOrElevatedWindow(HWND hitHwnd, HWND rootHwnd, DWORD selfBand) const {
    if (!rootHwnd && !hitHwnd) return false;

    // 1. Authoritative zero-latency Window Band check (catches OpenWith.exe / ZBID_IMMERSIVE_NOTIFICATION,
    //    Quick Settings, Start Menu, Toasts, IME, Snap Assist, and any future high-band Windows UI!).
    if (getWindowBand_) {
        DWORD targetBand = 0;
        HWND bandTarget = rootHwnd ? rootHwnd : hitHwnd;
        if (getWindowBand_(bandTarget, &targetBand) && IsBandAboveSelf(targetBand, selfBand)) {
            return true;
        }
        if (hitHwnd && hitHwnd != bandTarget) {
            DWORD hitBand = 0;
            if (getWindowBand_(hitHwnd, &hitBand) && IsBandAboveSelf(hitBand, selfBand)) {
                return true;
            }
        }
    }

    // 2. Class-name fallback for unsigned desktop builds (ZBID_DESKTOP)
    if (selfBand <= kZbidDesktop) {
        wchar_t cls[128]{};
        if (hitHwnd && GetClassNameW(hitHwnd, cls, 128) > 0) {
            if (IsHighBandClassName(cls)) {
                return true;
            }
        }
        if (rootHwnd && rootHwnd != hitHwnd && GetClassNameW(rootHwnd, cls, 128) > 0) {
            if (IsHighBandClassName(cls)) {
                return true;
            }
        }
    }

    HWND checkHwnd = rootHwnd ? rootHwnd : hitHwnd;
    DWORD pid = 0;
    GetWindowThreadProcessId(checkHwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) {
        return false;
    }

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        // Access denied indicates a protected / UIAccess / elevated system process (e.g. ChsIME, UAC, admin apps)
        return (GetLastError() == ERROR_ACCESS_DENIED);
    }

    bool highBandOrElevated = false;

    auto priv = QueryTokenPrivileges(hProc);
    if ((!selfElevated_ && priv.elevated) ||
        (!selfUIAccess_ && priv.uiAccess) ||
        (!selfElevated_ && priv.integrityRid >= SECURITY_MANDATORY_HIGH_RID)) {
        highBandOrElevated = true;
    }

    if (!highBandOrElevated) {
        wchar_t pathBuf[MAX_PATH]{};
        DWORD pathLen = MAX_PATH;
        if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) && pathLen > 0) {
            const wchar_t* slash = wcsrchr(pathBuf, L'\\');
            const wchar_t* exeName = slash ? (slash + 1) : pathBuf;
            // Security/auth/lock dialogs always yield; other high-band shell processes yield when running in desktop band
            if (IsSecuritySystemProcessName(exeName) ||
                (selfBand <= kZbidDesktop && IsHighBandProcessName(exeName))) {
                highBandOrElevated = true;
            }
        }
    }

    CloseHandle(hProc);
    return highBandOrElevated;
}

bool CursorGuard::IsPointOccludedAboveOverlays(
    POINT pt,
    const std::vector<HWND>& overlayWindows,
    bool& outRequestTopmost) {

    outRequestTopmost = false;

    if (!selfBandQueried_ && !overlayWindows.empty() && getWindowBand_) {
        DWORD queried = 0;
        if (getWindowBand_(overlayWindows[0], &queried) && queried != kZbidDefault) {
            selfOverlayBand_ = queried;
            selfBandQueried_ = true;
        }
    }

    HWND hit = WindowFromPoint(pt);
    if (hit) {
        HWND hitRoot = GetAncestor(hit, GA_ROOT);
        if (!hitRoot) hitRoot = hit;
        if (!IsOwnOverlay(hitRoot, overlayWindows)) {
            if (IsHungAppWindow(hitRoot)) {
                return true;
            }
            if (hit != cachedHit_ || hitRoot != cachedHitRoot_) {
                cachedHit_ = hit;
                cachedHitRoot_ = hitRoot;
                cachedHitHighBand_ = IsHighBandOrElevatedWindow(hit, hitRoot, selfOverlayBand_);
                lastZOrderPollMs_ = 0;
            }
            if (cachedHitHighBand_) {
                return true;
            }
        }
    }

    const ULONGLONG nowMs = GetTickCount64();
    if (nowMs - lastZOrderPollMs_ < 40) {
        return cachedZOrderOccluded_;
    }
    lastZOrderPollMs_ = nowMs;
    cachedZOrderOccluded_ = false;

    if (overlayWindows.empty()) return false;

    HWND targetOverlay = nullptr;
    for (HWND o : overlayWindows) {
        RECT r{};
        if (GetWindowRect(o, &r) && PtInRect(&r, pt)) {
            targetOverlay = o;
            break;
        }
    }
    if (!targetOverlay) return false;

    int inspected = 0;
    for (HWND w = GetWindow(targetOverlay, GW_HWNDPREV);
         w != nullptr && inspected < 256;
         w = GetWindow(w, GW_HWNDPREV), ++inspected) {

        if (IsOwnOverlay(w, overlayWindows)) continue;
        if (!IsWindowVisible(w) || IsIconic(w)) continue;

        LONG_PTR exStyle = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TRANSPARENT) && (exStyle & WS_EX_LAYERED)) continue;

        RECT wr{};
        if (!GetWindowRect(w, &wr)) continue;
        if (wr.right - wr.left <= 2 || wr.bottom - wr.top <= 2) continue;
        if (!PtInRect(&wr, pt)) continue;

        if (IsWindowCloaked(w)) continue;

        // If this occluding window is a normal same-band window (e.g. classic Win32 #32768 context menu
        // or a newly spawned non-elevated topmost popup), gently ask mainThread once to lift our overlay
        // above it so FluidCursor stays seamlessly visible over standard desktop context menus!
        if (!IsHighBandOrElevatedWindow(w, w, selfOverlayBand_)) {
            if (w != lastLiftAttemptHwnd_ || (nowMs - lastLiftAttemptMs_ >= 600)) {
                lastLiftAttemptHwnd_ = w;
                lastLiftAttemptMs_ = nowMs;
                outRequestTopmost = true;
                lastZOrderPollMs_ = 0; // re-check promptly next frame to confirm lift succeeded
            }
        }

        cachedZOrderOccluded_ = true;
        return true;
    }

    return false;
}

CursorGuardState CursorGuard::Update(
    bool userEnabled,
    bool wantHideSystemCursors,
    bool pauseInFullscreen,
    bool desktopAccessible,
    POINT cursorPt,
    const std::vector<HWND>& overlayWindows) {

    CursorGuardState result{};
    result.mode = CursorControlMode::Suspended;
    result.shape = CursorShape::Arrow;

    // During UAC Secure Desktop or Lock Screen, Default and Winlogon desktops share
    // WinSta0's global system cursor slots: restore native cursors immediately so the
    // UAC / Lock screen never loses its visible mouse pointer!
    // (SetCursorsHidden guards with cursorsHidden_ and 250ms/1000ms throttling.)
    if (!desktopAccessible) {
        SetCursorsHidden(false);
        return result;
    }

    if (!userEnabled || overlayWindows.empty()) {
        SetCursorsHidden(false);
        return result;
    }

    const ULONGLONG nowMs = GetTickCount64();
    if (pauseInFullscreen) {
        if (nowMs - lastFullscreenCheckMs_ >= 250) {
            lastFullscreenCheckMs_ = nowMs;
            cachedFullscreen_ = IsFullscreenAppActive();
        }
        if (cachedFullscreen_) {
            SetCursorsHidden(false);
            return result;
        }
    }

    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || (ci.flags & CURSOR_SHOWING) == 0) {
        // Restore native cursors immediately (including ERROR_ACCESS_DENIED on UAC Secure Desktop)
        SetCursorsHidden(false);
        return result;
    }

    bool requestTopmost = false;
    bool rawOccluded = IsPointOccludedAboveOverlays(cursorPt, overlayWindows, requestTopmost);
    result.requestTopmostRefresh = requestTopmost;
    if (rawOccluded != occludedState_) {
        if (rawOccluded || (nowMs - lastOcclusionChangeMs_ >= 50)) {
            occludedState_ = rawOccluded;
            lastOcclusionChangeMs_ = nowMs;
        }
    }

    if (occludedState_) {
        SetCursorsHidden(false);
        return result;
    }

    // Native busy / wait spinning cursor (IDC_WAIT / IDC_APPSTARTING, e.g. while launching installers):
    // pause our overlay cleanly so the native spinner displays uninterrupted without thrashing cursor slots.
    if (IsBusyWaitCursor(ci.hCursor)) {
        return result;
    }

    if (!wantHideSystemCursors) {
        SetCursorsHidden(false);
        result.mode = CursorControlMode::TrailOnly;
        return result;
    }

    // Hide all 9 standard system slots so our unified SDF renderer draws every shape & smooth transition
    SetCursorsHidden(true);

    CursorShape detected = CursorShape::Arrow;
    if (DetectShapeFromHandle(ci.hCursor, detected)) {
        result.mode = CursorControlMode::CustomCursorAndTrail;
        result.shape = detected;
        return result;
    }

    // Unrecognized custom application cursor (e.g., Photoshop brush):
    // OS still shows the genuine custom cursor; we render trail only when fast-moving.
    result.mode = CursorControlMode::TrailOnly;
    result.shape = CursorShape::Arrow;
    return result;
}

} // namespace fc
