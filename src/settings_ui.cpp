#include "settings_ui.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace fc {

namespace {

constexpr wchar_t kSettingsClassName[] = L"FluidCursorSettingsWindowClass";

enum CtrlId : int {
    IDC_CHK_ENABLED      = 2001,
    IDC_CMB_PRESET       = 2010,
    IDC_CMB_CURSOR_STYLE = 2011,
    IDC_CMB_TRAIL_STYLE  = 2012,
    IDC_BTN_COLOR_MAIN   = 2020,
    IDC_BTN_COLOR_ACCENT = 2021,
    IDC_BTN_COLOR_TRAIL  = 2022,

    IDC_SLD_ARROW_SIZE   = 2100,
    IDC_SLD_TRAIL_WIDTH  = 2101,
    IDC_SLD_TRAIL_DUR    = 2102,
    IDC_SLD_TRAIL_OPAC   = 2103,
    IDC_SLD_MORPH_SPEED  = 2104,
    IDC_SLD_MORPH_IN     = 2105,
    IDC_SLD_MORPH_OUT    = 2106,
    IDC_SLD_AUTO_HIDE    = 2107,
    IDC_SLD_TRAIL_NODES  = 2108,

    IDC_CHK_DIR_RECOVER  = 2201,
    IDC_CHK_CLICK_PULSE  = 2202,
    IDC_CHK_HIDE_ARROW   = 2203,
    IDC_CHK_FULLSCREEN   = 2204,
    IDC_CHK_AUTOSTART    = 2205,

    IDC_BTN_RESET        = 2300,
    IDC_BTN_OPEN_JSON    = 2301,
    IDC_BTN_RESTORE_CUR  = 2302,
    IDC_BTN_CLOSE        = 2303
};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

void InitTrackBar(HWND sld, int minV, int maxV, int page) {
    SendMessageW(sld, TBM_SETRANGE, TRUE, MAKELPARAM(minV, maxV));
    SendMessageW(sld, TBM_SETPAGESIZE, 0, page);
}

int GetTrackPos(HWND sld) {
    return static_cast<int>(SendMessageW(sld, TBM_GETPOS, 0, 0));
}

void SetTrackPos(HWND sld, int v) {
    SendMessageW(sld, TBM_SETPOS, TRUE, v);
}

void SetCheck(HWND chk, bool checked) {
    SendMessageW(chk, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

bool GetCheck(HWND chk) {
    return SendMessageW(chk, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

} // namespace

SettingsUI::SettingsUI() {
    // Seed pleasant palette presets for Windows ChooseColorW custom slots
    const COLORREF defaults[16] = {
        RGB(220, 228, 240), RGB(126, 200, 255), RGB(255, 102, 178), RGB(110, 235, 195),
        RGB(168, 130, 255), RGB(255, 192, 92),  RGB(255, 96, 96),   RGB(34, 38, 48),
        RGB(245, 248, 255), RGB(72, 160, 255),  RGB(255, 166, 210), RGB(80, 215, 165),
        RGB(130, 105, 250), RGB(255, 155, 70),  RGB(220, 75, 120),  RGB(18, 20, 26)
    };
    for (int i = 0; i < 16; ++i) customColorSlots_[i] = defaults[i];
}

SettingsUI::~SettingsUI() {
    Close();
}

int SettingsUI::S(int dip) const {
    return MulDiv(dip, static_cast<int>(dpi_), 96);
}

void SettingsUI::Close() {
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
    if (fontRegular_) { DeleteObject(fontRegular_); fontRegular_ = nullptr; }
    if (fontBold_)    { DeleteObject(fontBold_);    fontBold_ = nullptr; }
    if (fontTitle_)   { DeleteObject(fontTitle_);   fontTitle_ = nullptr; }
    if (bgBrush_)     { DeleteObject(bgBrush_);     bgBrush_ = nullptr; }
}

void SettingsUI::ShowOrFocus(
    HINSTANCE hInstance,
    HICON windowIcon,
    bool enabled,
    const AppConfig& cfg,
    bool autoStart,
    const SettingsCallbacks& callbacks) {

    hInstance_ = hInstance;
    callbacks_ = callbacks;
    currentEnabled_ = enabled;
    currentCfg_ = cfg;
    currentAutoStart_ = autoStart;

    if (hwnd_ && IsWindow(hwnd_)) {
        SyncFromState(enabled, cfg, autoStart);
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        return;
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = windowIcon;
    wc.hIconSm = windowIcon;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kSettingsClassName;
    RegisterClassExW(&wc);

    // Determine monitor DPI under current mouse cursor so initial window opens crisp & centered there
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, &mi);

    HDC hdc = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX));
    ReleaseDC(nullptr, hdc);
    if (dpi_ < 96) dpi_ = 96;

    // Create temporary hidden window first to query exact Per-Monitor DPI, or use monitor scale directly
    const int clientW_dip = 540;
    const int clientH_dip = 688;
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const DWORD exStyle = WS_EX_APPWINDOW;

    RECT wr{ 0, 0, S(clientW_dip), S(clientH_dip) };
    AdjustWindowRectEx(&wr, style, FALSE, exStyle);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    int posX = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - winW) / 2;
    int posY = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - winH) / 2;

    hwnd_ = CreateWindowExW(
        exStyle,
        kSettingsClassName,
        L"FluidCursor 设置  —  实时预览生效",
        style,
        posX, posY, winW, winH,
        nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return;

    // Re-adjust cleanly if window landed on a different-DPI monitor
    UINT actualDpi = GetDpiForWindow(hwnd_);
    if (actualDpi >= 96 && actualDpi != dpi_) {
        dpi_ = actualDpi;
        RECT r2{ 0, 0, S(clientW_dip), S(clientH_dip) };
        AdjustWindowRectExForDpi(&r2, style, FALSE, exStyle, dpi_);
        int w2 = r2.right - r2.left;
        int h2 = r2.bottom - r2.top;
        int x2 = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w2) / 2;
        int y2 = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h2) / 2;
        SetWindowPos(hwnd_, nullptr, x2, y2, w2, h2, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    bgBrush_ = CreateSolidBrush(RGB(248, 249, 252));

    auto makeFont = [&](int pt, int weight) -> HFONT {
        return CreateFontW(
            -MulDiv(pt, static_cast<int>(dpi_), 72),
            0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            L"Microsoft YaHei UI");
    };
    fontRegular_ = makeFont(9, FW_NORMAL);
    fontBold_    = makeFont(9, FW_SEMIBOLD);
    fontTitle_   = makeFont(12, FW_BOLD);

    CreateControls(hwnd_);
    PopulateFromState();

    // Subtle Win11 rounded window corners (safe no-op on Win10)
    DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref));

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    SetForegroundWindow(hwnd_);
}

void SettingsUI::CreateControls(HWND hwnd) {
    auto addCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT font) -> HWND {
        HWND c = CreateWindowExW(
            0, cls, text, WS_CHILD | WS_VISIBLE | style,
            S(x), S(y), S(w), S(h),
            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInstance_, nullptr);
        if (c && font) {
            SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
        return c;
    };

    // --- Header Bar ---
    addCtrl(L"STATIC", L"FluidCursor", SS_LEFT, 18, 14, 150, 26, 0, fontTitle_);
    chkEnabled_ = addCtrl(L"BUTTON", L"启用动态变形特效 (Ctrl+Alt+M)", BS_AUTOCHECKBOX | WS_TABSTOP, 180, 16, 225, 22, IDC_CHK_ENABLED, fontBold_);
    addCtrl(L"STATIC", L"修改即时生效", SS_RIGHT, 415, 18, 105, 20, 0, fontRegular_);

    // --- Section 1: Appearance & Custom HEX Colors ---
    addCtrl(L"BUTTON", L"外观主题与自定义样式", BS_GROUPBOX, 16, 48, 508, 128, 0, fontBold_);

    addCtrl(L"STATIC", L"颜色主题", SS_LEFT, 32, 72, 140, 18, 0, fontRegular_);
    addCtrl(L"STATIC", L"指针样式", SS_LEFT, 196, 72, 140, 18, 0, fontRegular_);
    addCtrl(L"STATIC", L"拖尾样式", SS_LEFT, 360, 72, 140, 18, 0, fontRegular_);

    cmbPreset_ = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 32, 92, 152, 160, IDC_CMB_PRESET, fontRegular_);
    const wchar_t* presets[] = { L"极简雾白", L"Skydive 冰蓝", L"墨曜暗灰", L"极轻幽影", L"自定义 HEX" };
    for (const wchar_t* s : presets) SendMessageW(cmbPreset_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

    cmbCursorStyle_ = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 196, 92, 152, 160, IDC_CMB_CURSOR_STYLE, fontRegular_);
    const wchar_t* cStyles[] = { L"Skydive 圆角无柄", L"经典带柄锐角", L"osu! 圆环准星", L"极简悬浮光点", L"系统光标（Vision）" };
    for (const wchar_t* s : cStyles) SendMessageW(cmbCursorStyle_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

    cmbTrailStyle_ = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 360, 92, 148, 160, IDC_CMB_TRAIL_STYLE, fontRegular_);
    const wchar_t* tStyles[] = { L"液态彗星流光", L"霓虹辉光丝带", L"osu! 光点尾迹", L"极细轻盈丝线" };
    for (const wchar_t* s : tStyles) SendMessageW(cmbTrailStyle_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

    addCtrl(L"STATIC", L"自定义调色（点击自动启用自定义主题）：", SS_LEFT, 32, 126, 260, 18, 0, fontRegular_);
    btnColorMain_   = addCtrl(L"BUTTON", L"主体色", BS_OWNERDRAW | WS_TABSTOP, 32, 144, 152, 24, IDC_BTN_COLOR_MAIN, fontRegular_);
    btnColorAccent_ = addCtrl(L"BUTTON", L"光晕色", BS_OWNERDRAW | WS_TABSTOP, 196, 144, 152, 24, IDC_BTN_COLOR_ACCENT, fontRegular_);
    btnColorTrail_  = addCtrl(L"BUTTON", L"拖尾色", BS_OWNERDRAW | WS_TABSTOP, 360, 144, 148, 24, IDC_BTN_COLOR_TRAIL, fontRegular_);

    // --- Section 2: Feel, Morph & Performance Sliders ---
    addCtrl(L"BUTTON", L"手感、变形与性能调节（拖动滑块实时预览）", BS_GROUPBOX, 16, 186, 508, 322, 0, fontBold_);

    auto addSlider = [&](int rowIdx, const wchar_t* label, int id, int minV, int maxV, int page) -> SliderRow {
        int y = 212 + rowIdx * 32;
        addCtrl(L"STATIC", label, SS_LEFT, 32, y + 3, 128, 20, 0, fontRegular_);
        HWND sld = addCtrl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 162, y, 256, 26, id, fontRegular_);
        InitTrackBar(sld, minV, maxV, page);
        HWND val = addCtrl(L"STATIC", L"", SS_RIGHT, 422, y + 3, 86, 20, 0, fontBold_);
        return { sld, val };
    };

    sldArrowSize_    = addSlider(0, L"指针大小",     IDC_SLD_ARROW_SIZE,  12, 56, 4);
    sldTrailWidth_   = addSlider(1, L"拖尾粗细",     IDC_SLD_TRAIL_WIDTH, 3,  32, 2);
    sldTrailDur_     = addSlider(2, L"拖尾时长",     IDC_SLD_TRAIL_DUR,   60, 500, 25);
    sldTrailOpacity_ = addSlider(3, L"拖尾透明度",   IDC_SLD_TRAIL_OPAC,  5,  100, 10);
    sldMorphSpeed_   = addSlider(4, L"变形起步速度", IDC_SLD_MORPH_SPEED, 40, 800, 40);
    sldMorphIn_      = addSlider(5, L"融化过渡时长", IDC_SLD_MORPH_IN,    15, 200, 15);
    sldMorphOut_     = addSlider(6, L"恢复过渡时长", IDC_SLD_MORPH_OUT,   30, 300, 20);
    sldAutoHide_     = addSlider(7, L"静止自动隐藏", IDC_SLD_AUTO_HIDE,   0,  30,  2);
    sldTrailNodes_   = addSlider(8, L"轨迹精度节点", IDC_SLD_TRAIL_NODES, 12, 48,  4);

    // --- Section 3: Interaction & Behavior Toggles ---
    addCtrl(L"BUTTON", L"交互与安全行为", BS_GROUPBOX, 16, 518, 508, 108, 0, fontBold_);

    chkDirRecover_ = addCtrl(L"BUTTON", L"顺/逆时针惯性回正动画",    BS_AUTOCHECKBOX | WS_TABSTOP, 32,  568, 226, 22, IDC_CHK_DIR_RECOVER, fontRegular_);
    chkClickPulse_ = addCtrl(L"BUTTON", L"点击微光波纹反馈",         BS_AUTOCHECKBOX | WS_TABSTOP, 32,  594, 226, 22, IDC_CHK_CLICK_PULSE, fontRegular_);

    chkHideArrow_  = addCtrl(L"BUTTON", L"移动时隐藏原生指针（融合）", BS_AUTOCHECKBOX | WS_TABSTOP, 276, 542, 236, 22, IDC_CHK_HIDE_ARROW,  fontRegular_);
    chkFullscreen_ = addCtrl(L"BUTTON", L"全屏游戏/视频自动暂停",    BS_AUTOCHECKBOX | WS_TABSTOP, 276, 568, 236, 22, IDC_CHK_FULLSCREEN,  fontRegular_);
    chkAutoStart_  = addCtrl(L"BUTTON", L"开机自动启动",             BS_AUTOCHECKBOX | WS_TABSTOP, 276, 594, 236, 22, IDC_CHK_AUTOSTART,   fontRegular_);

    // --- Footer Action Buttons ---
    addCtrl(L"BUTTON", L"恢复默认",       BS_PUSHBUTTON | WS_TABSTOP, 16,  640, 88,  30, IDC_BTN_RESET,       fontRegular_);
    addCtrl(L"BUTTON", L"打开 JSON",      BS_PUSHBUTTON | WS_TABSTOP, 112, 640, 96,  30, IDC_BTN_OPEN_JSON,   fontRegular_);
    addCtrl(L"BUTTON", L"重置系统光标",   BS_PUSHBUTTON | WS_TABSTOP, 216, 640, 108, 30, IDC_BTN_RESTORE_CUR, fontRegular_);
    addCtrl(L"BUTTON", L"关闭",           BS_DEFPUSHBUTTON | WS_TABSTOP, 434, 640, 90, 30, IDC_BTN_CLOSE,    fontBold_);
}

void SettingsUI::PopulateFromState() {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    suppressEvents_ = true;

    SetCheck(chkEnabled_, currentEnabled_);
    SendMessageW(cmbPreset_, CB_SETCURSEL, static_cast<WPARAM>(static_cast<int>(currentCfg_.preset)), 0);
    SendMessageW(cmbCursorStyle_, CB_SETCURSEL, static_cast<WPARAM>(static_cast<int>(currentCfg_.cursorStyle)), 0);
    SendMessageW(cmbTrailStyle_, CB_SETCURSEL, static_cast<WPARAM>(static_cast<int>(currentCfg_.trailStyle)), 0);

    SetTrackPos(sldArrowSize_.slider, static_cast<int>(std::lround(currentCfg_.arrowSize)));
    SetTrackPos(sldTrailWidth_.slider, static_cast<int>(std::lround(currentCfg_.trailWidth)));
    SetTrackPos(sldTrailDur_.slider, static_cast<int>(std::lround(currentCfg_.trailDurationMs)));
    SetTrackPos(sldTrailOpacity_.slider, static_cast<int>(std::lround(currentCfg_.trailOpacity * 100.0f)));
    SetTrackPos(sldMorphSpeed_.slider, static_cast<int>(std::lround(currentCfg_.morphStartSpeed)));
    SetTrackPos(sldMorphIn_.slider, static_cast<int>(std::lround(currentCfg_.morphInMs)));
    SetTrackPos(sldMorphOut_.slider, static_cast<int>(std::lround(currentCfg_.morphOutMs)));
    SetTrackPos(sldAutoHide_.slider, static_cast<int>(std::lround(std::min(currentCfg_.autoHideDelaySec, 30.0f))));
    SetTrackPos(sldTrailNodes_.slider, std::clamp(currentCfg_.maxTrailNodes, 12, 48));

    SetCheck(chkDirRecover_, currentCfg_.directionalRecovery);
    SetCheck(chkClickPulse_, currentCfg_.clickPulse);
    SetCheck(chkHideArrow_, currentCfg_.hideSystemArrow);
    SetCheck(chkFullscreen_, currentCfg_.pauseInFullscreen);
    SetCheck(chkAutoStart_, currentAutoStart_);

    UpdateSliderValueLabels();
    InvalidateRect(btnColorMain_, nullptr, TRUE);
    InvalidateRect(btnColorAccent_, nullptr, TRUE);
    InvalidateRect(btnColorTrail_, nullptr, TRUE);

    suppressEvents_ = false;
}

void SettingsUI::SyncFromState(bool enabled, const AppConfig& cfg, bool autoStart) {
    currentEnabled_ = enabled;
    currentCfg_ = cfg;
    currentAutoStart_ = autoStart;
    if (hwnd_ && IsWindow(hwnd_)) {
        PopulateFromState();
    }
}

void SettingsUI::UpdateSliderValueLabels() {
    wchar_t buf[64]{};

    std::swprintf(buf, 64, L"%.0f px", currentCfg_.arrowSize);
    SetWindowTextW(sldArrowSize_.valLabel, buf);

    std::swprintf(buf, 64, L"%.0f px", currentCfg_.trailWidth);
    SetWindowTextW(sldTrailWidth_.valLabel, buf);

    std::swprintf(buf, 64, L"%.0f ms", currentCfg_.trailDurationMs);
    SetWindowTextW(sldTrailDur_.valLabel, buf);

    std::swprintf(buf, 64, L"%.0f%%", currentCfg_.trailOpacity * 100.0f);
    SetWindowTextW(sldTrailOpacity_.valLabel, buf);

    std::swprintf(buf, 64, L"%.0f px/s", currentCfg_.morphStartSpeed);
    SetWindowTextW(sldMorphSpeed_.valLabel, buf);

    std::swprintf(buf, 64, L"%.0f ms", currentCfg_.morphInMs);
    SetWindowTextW(sldMorphIn_.valLabel, buf);

    std::swprintf(buf, 64, L"%.0f ms", currentCfg_.morphOutMs);
    SetWindowTextW(sldMorphOut_.valLabel, buf);

    if (currentCfg_.autoHideDelaySec < 0.5f) {
        SetWindowTextW(sldAutoHide_.valLabel, L"关闭");
    } else {
        std::swprintf(buf, 64, L"%.0f 秒", currentCfg_.autoHideDelaySec);
        SetWindowTextW(sldAutoHide_.valLabel, buf);
    }

    std::swprintf(buf, 64, L"%d 节点", currentCfg_.maxTrailNodes);
    SetWindowTextW(sldTrailNodes_.valLabel, buf);
}

void SettingsUI::ReadControlsAndNotify(bool saveToDisk) {
    if (suppressEvents_) return;

    int pSel = static_cast<int>(SendMessageW(cmbPreset_, CB_GETCURSEL, 0, 0));
    if (pSel >= 0 && pSel <= 4) currentCfg_.preset = static_cast<ThemePreset>(pSel);

    int cSel = static_cast<int>(SendMessageW(cmbCursorStyle_, CB_GETCURSEL, 0, 0));
    if (cSel >= 0 && cSel <= 4) currentCfg_.cursorStyle = static_cast<CursorStyle>(cSel);

    int tSel = static_cast<int>(SendMessageW(cmbTrailStyle_, CB_GETCURSEL, 0, 0));
    if (tSel >= 0 && tSel <= 3) currentCfg_.trailStyle = static_cast<TrailStyle>(tSel);

    currentCfg_.arrowSize        = static_cast<float>(GetTrackPos(sldArrowSize_.slider));
    currentCfg_.trailWidth       = static_cast<float>(GetTrackPos(sldTrailWidth_.slider));
    currentCfg_.trailDurationMs  = static_cast<float>(GetTrackPos(sldTrailDur_.slider));
    currentCfg_.trailOpacity     = static_cast<float>(GetTrackPos(sldTrailOpacity_.slider)) / 100.0f;
    currentCfg_.morphStartSpeed  = static_cast<float>(GetTrackPos(sldMorphSpeed_.slider));
    currentCfg_.morphFullSpeed   = std::max(currentCfg_.morphStartSpeed + 450.0f, 1050.0f);
    currentCfg_.morphInMs        = static_cast<float>(GetTrackPos(sldMorphIn_.slider));
    currentCfg_.morphOutMs       = static_cast<float>(GetTrackPos(sldMorphOut_.slider));
    currentCfg_.autoHideDelaySec = static_cast<float>(GetTrackPos(sldAutoHide_.slider));
    currentCfg_.maxTrailNodes    = GetTrackPos(sldTrailNodes_.slider);

    currentCfg_.directionalRecovery = GetCheck(chkDirRecover_);
    currentCfg_.clickPulse          = GetCheck(chkClickPulse_);
    currentCfg_.hideSystemArrow     = GetCheck(chkHideArrow_);
    currentCfg_.pauseInFullscreen   = GetCheck(chkFullscreen_);

    ConfigManager::ClampConfig(currentCfg_);
    UpdateSliderValueLabels();

    if (callbacks_.onConfigChanged) {
        callbacks_.onConfigChanged(currentCfg_, saveToDisk);
    }
}

void SettingsUI::PickColorForButton(int ctrlId) {
    COLORREF initial = RGB(220, 228, 240);
    if (ctrlId == IDC_BTN_COLOR_MAIN) {
        initial = ConfigManager::ParseHexToColorRef(currentCfg_.customColorHex, RGB(220, 228, 240));
    } else if (ctrlId == IDC_BTN_COLOR_ACCENT) {
        initial = ConfigManager::ParseHexToColorRef(currentCfg_.customAccentHex, RGB(126, 200, 255));
    } else if (ctrlId == IDC_BTN_COLOR_TRAIL) {
        std::string src = currentCfg_.customTrailHex.empty() ? currentCfg_.customAccentHex : currentCfg_.customTrailHex;
        initial = ConfigManager::ParseHexToColorRef(src, RGB(126, 200, 255));
    }

    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = hwnd_;
    cc.rgbResult = initial;
    cc.lpCustColors = customColorSlots_;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;

    if (ChooseColorW(&cc)) {
        std::string hex = ConfigManager::ColorRefToHex(cc.rgbResult);
        if (ctrlId == IDC_BTN_COLOR_MAIN)        currentCfg_.customColorHex = hex;
        else if (ctrlId == IDC_BTN_COLOR_ACCENT) currentCfg_.customAccentHex = hex;
        else if (ctrlId == IDC_BTN_COLOR_TRAIL)  currentCfg_.customTrailHex = hex;

        // Automatically switch to Custom HEX theme so picked color previews immediately!
        currentCfg_.preset = ThemePreset::Custom;
        PopulateFromState();
        if (callbacks_.onConfigChanged) {
            callbacks_.onConfigChanged(currentCfg_, true);
        }
    }
}

void SettingsUI::DrawColorButton(const DRAWITEMSTRUCT* dis) {
    if (!dis) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;

    COLORREF swatch = RGB(220, 228, 240);
    std::wstring label;
    if (dis->CtlID == IDC_BTN_COLOR_MAIN) {
        swatch = ConfigManager::ParseHexToColorRef(currentCfg_.customColorHex, RGB(220, 228, 240));
        label = L"主体 " + Utf8ToWide(currentCfg_.customColorHex);
    } else if (dis->CtlID == IDC_BTN_COLOR_ACCENT) {
        swatch = ConfigManager::ParseHexToColorRef(currentCfg_.customAccentHex, RGB(126, 200, 255));
        label = L"光晕 " + Utf8ToWide(currentCfg_.customAccentHex);
    } else {
        std::string hex = currentCfg_.customTrailHex.empty() ? currentCfg_.customAccentHex : currentCfg_.customTrailHex;
        swatch = ConfigManager::ParseHexToColorRef(hex, RGB(126, 200, 255));
        label = currentCfg_.customTrailHex.empty()
            ? L"拖尾 自动"
            : (L"拖尾 " + Utf8ToWide(currentCfg_.customTrailHex));
    }

    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    HBRUSH fillBr = CreateSolidBrush(pressed ? RGB(232, 238, 248) : RGB(255, 255, 255));
    HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(196, 204, 218));
    HGDIOBJ oldBr = SelectObject(hdc, fillBr);
    HGDIOBJ oldPen = SelectObject(hdc, borderPen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, S(6), S(6));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(fillBr);
    DeleteObject(borderPen);

    // Draw color swatch square on left
    int pad = S(4);
    int sq = std::max(S(14), static_cast<int>(rc.bottom - rc.top) - pad * 2);
    RECT swRc{ rc.left + pad + S(2), rc.top + pad, rc.left + pad + S(2) + sq, rc.top + pad + sq };
    HBRUSH swBr = CreateSolidBrush(swatch);
    HPEN swPen = CreatePen(PS_SOLID, 1, RGB(140, 148, 162));
    oldBr = SelectObject(hdc, swBr);
    oldPen = SelectObject(hdc, swPen);
    RoundRect(hdc, swRc.left, swRc.top, swRc.right, swRc.bottom, S(4), S(4));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(swBr);
    DeleteObject(swPen);

    // Draw text label
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(32, 38, 48));
    HGDIOBJ oldFont = SelectObject(hdc, fontRegular_);
    RECT txtRc{ swRc.right + S(6), rc.top, rc.right - S(4), rc.bottom };
    DrawTextW(hdc, label.c_str(), -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
}

LRESULT CALLBACK SettingsUI::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsUI* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SettingsUI*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<SettingsUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsUI::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND: {
        if (bgBrush_) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, bgBrush_);
            return 1;
        }
        break;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkColor(hdc, RGB(248, 249, 252));
        SetTextColor(hdc, RGB(28, 34, 46));
        return reinterpret_cast<LRESULT>(bgBrush_ ? bgBrush_ : GetStockObject(WHITE_BRUSH));
    }

    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (dis && (dis->CtlID == IDC_BTN_COLOR_MAIN ||
                    dis->CtlID == IDC_BTN_COLOR_ACCENT ||
                    dis->CtlID == IDC_BTN_COLOR_TRAIL)) {
            DrawColorButton(dis);
            return TRUE;
        }
        break;
    }

    case WM_HSCROLL: {
        if (!suppressEvents_) {
            WORD code = LOWORD(wParam);
            bool save = (code == TB_ENDTRACK || code == TB_THUMBPOSITION || code == TB_PAGEUP || code == TB_PAGEDOWN);
            ReadControlsAndNotify(save);
        }
        return 0;
    }

    case WM_COMMAND: {
        if (suppressEvents_) return 0;
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);

        if (id == IDC_CHK_ENABLED && code == BN_CLICKED) {
            currentEnabled_ = GetCheck(chkEnabled_);
            if (callbacks_.onEnabledChanged) callbacks_.onEnabledChanged(currentEnabled_);
            return 0;
        }
        if (id == IDC_CHK_AUTOSTART && code == BN_CLICKED) {
            currentAutoStart_ = GetCheck(chkAutoStart_);
            if (callbacks_.onAutoStartChanged) callbacks_.onAutoStartChanged(currentAutoStart_);
            return 0;
        }
        if ((id == IDC_CMB_PRESET || id == IDC_CMB_CURSOR_STYLE || id == IDC_CMB_TRAIL_STYLE) && code == CBN_SELCHANGE) {
            ReadControlsAndNotify(true);
            return 0;
        }
        if ((id == IDC_CHK_DIR_RECOVER || id == IDC_CHK_CLICK_PULSE ||
             id == IDC_CHK_HIDE_ARROW || id == IDC_CHK_FULLSCREEN) && code == BN_CLICKED) {
            ReadControlsAndNotify(true);
            return 0;
        }
        if ((id == IDC_BTN_COLOR_MAIN || id == IDC_BTN_COLOR_ACCENT || id == IDC_BTN_COLOR_TRAIL) && code == BN_CLICKED) {
            PickColorForButton(id);
            return 0;
        }
        if (id == IDC_BTN_RESET && code == BN_CLICKED) {
            if (callbacks_.onResetDefaults) callbacks_.onResetDefaults();
            return 0;
        }
        if (id == IDC_BTN_OPEN_JSON && code == BN_CLICKED) {
            if (callbacks_.onOpenConfigFile) callbacks_.onOpenConfigFile();
            return 0;
        }
        if (id == IDC_BTN_RESTORE_CUR && code == BN_CLICKED) {
            if (callbacks_.onRestoreCursors) callbacks_.onRestoreCursors();
            return 0;
        }
        if (id == IDC_BTN_CLOSE && code == BN_CLICKED) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_NCDESTROY:
        hwnd_ = nullptr;
        if (fontRegular_) { DeleteObject(fontRegular_); fontRegular_ = nullptr; }
        if (fontBold_)    { DeleteObject(fontBold_);    fontBold_ = nullptr; }
        if (fontTitle_)   { DeleteObject(fontTitle_);   fontTitle_ = nullptr; }
        if (bgBrush_)     { DeleteObject(bgBrush_);     bgBrush_ = nullptr; }
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace fc
