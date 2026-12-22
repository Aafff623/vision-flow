#include "tray_ui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace fc {

namespace {

constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"FluidCursor";
constexpr GUID kTrayGuid = {
    0x7f4c9e21, 0x1d35, 0x4f4e, { 0x9a, 0x7e, 0x23, 0x6c, 0x91, 0x4d, 0x58, 0x02 }
};

} // namespace

TrayUI::TrayUI() = default;

TrayUI::~TrayUI() {
    Shutdown();
}

HICON TrayUI::CreateDynamicTrayIcon() {
    // Procedurally draw a crisp 32x32 Skydive-style rounded dart + misty arc icon
    const int W = 32, H = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = W;
    bi.bV5Height = -H; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP colorBmp = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!colorBmp || !bits) return LoadIconW(nullptr, IDI_APPLICATION);

    auto* px = static_cast<uint32_t*>(bits);
    std::memset(px, 0, W * H * sizeof(uint32_t));

    // Draw a glowing sky-blue/white crescent trail + rounded upper-left dart
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float fx = static_cast<float>(x) + 0.5f;
            float fy = static_cast<float>(y) + 0.5f;

            // Soft circular dark-slate badge with glowing blue rim
            float dx = fx - 16.0f;
            float dy = fy - 16.0f;
            float distC = std::hypot(dx, dy);

            float r = 0, g = 0, b = 0, a = 0;

            // Subtle translucent dark-indigo backdrop circle
            if (distC < 15.2f) {
                float edge = std::clamp(15.2f - distC, 0.0f, 1.0f);
                r = 0.12f; g = 0.16f; b = 0.24f; a = 0.92f * edge;
                // Rim highlight
                float rim = std::exp(-std::abs(distC - 14.0f) * 1.4f);
                r += 0.26f * rim;
                g += 0.58f * rim;
                b += 0.96f * rim;
            }

            // Sweeping tail arc from bottom-right to upper-left
            float bestTrail = 0.0f;
            for (int s = 0; s < 16; ++s) {
                float t = static_cast<float>(s) / 15.0f;
                float tx = 11.0f + t * 14.5f;
                float ty = 11.0f + t * 12.0f + std::sin(t * 3.14159f) * 3.5f;
                float rad = 3.2f * std::pow(1.0f - t, 1.15f);
                float d = std::hypot(fx - tx, fy - ty) - rad;
                float cov = std::clamp(1.0f - (d + 0.5f), 0.0f, 1.0f);
                bestTrail = std::max(bestTrail, cov * (1.0f - t) * 0.78f);
            }
            if (bestTrail > 0.0f) {
                r = r * (1.0f - bestTrail) + 0.52f * bestTrail;
                g = g * (1.0f - bestTrail) + 0.80f * bestTrail;
                b = b * (1.0f - bestTrail) + 1.00f * bestTrail;
                a = std::max(a, bestTrail);
            }

            // Rounded dart pointer pointing upper-left at (9, 8)
            float angle = -2.15f;
            float ca = std::cos(angle), sa = std::sin(angle);
            float rx = fx - 9.0f;
            float ry = fy - 8.0f;
            float lx = rx * ca + ry * sa;
            float ly = -rx * sa + ry * ca;
            // Simple dart wedge in local coords (tip at 0, body in [-12, 0])
            float halfW = std::clamp((-lx) * 0.48f, 0.0f, 6.2f);
            float dDart = 10.0f;
            if (lx <= 1.2f && lx >= -13.0f) {
                float dSide = std::abs(ly) - halfW;
                float dBack = -lx - 11.5f;
                float dFront = lx;
                dDart = std::max(dSide, std::max(dBack, dFront)) - 1.2f;
                // Carve rear concave notch
                float dNotch = std::hypot(lx + 14.2f, ly) - 4.4f;
                dDart = std::max(dDart, -dNotch);
            }
            float dartCov = std::clamp(0.6f - dDart, 0.0f, 1.0f);
            if (dartCov > 0.0f) {
                r = r * (1.0f - dartCov) + 0.96f * dartCov;
                g = g * (1.0f - dartCov) + 0.98f * dartCov;
                b = b * (1.0f - dartCov) + 1.00f * dartCov;
                a = std::max(a, dartCov);
            }

            uint8_t ub = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
            uint8_t ug = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
            uint8_t ur = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
            uint8_t ua = static_cast<uint8_t>(std::clamp(a * 255.0f, 0.0f, 255.0f));
            px[y * W + x] = (static_cast<uint32_t>(ua) << 24) |
                            (static_cast<uint32_t>(ur) << 16) |
                            (static_cast<uint32_t>(ug) << 8) |
                            static_cast<uint32_t>(ub);
        }
    }

    HBITMAP maskBmp = CreateBitmap(W, H, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = colorBmp;
    ii.hbmMask = maskBmp;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

bool TrayUI::Initialize(HWND hostHwnd) {
    if (added_) return true;

    icon_ = CreateDynamicTrayIcon();
    std::memset(&nid_, 0, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hostHwnd;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_GUID;
    nid_.guidItem = kTrayGuid;
    nid_.uCallbackMessage = WM_TRAY_ICON;
    nid_.hIcon = icon_;
    wcsncpy_s(nid_.szTip, L"Vision Flow - 双击设置 / 右键菜单 (Ctrl+Alt+M)", _TRUNCATE);

    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    if (!added_) {
        nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    }
    if (added_) {
        nid_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid_);
    }
    return added_;
}

bool TrayUI::ReAdd() {
    if (!icon_ || !nid_.hWnd) return false;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_GUID;
    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    if (!added_) {
        nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    }
    if (added_) {
        nid_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid_);
    }
    return added_;
}

void TrayUI::Shutdown() {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

void TrayUI::UpdateTooltip(bool enabled, ThemePreset preset) {
    if (!added_) return;
    std::wstring tip = L"Vision Flow - ";
    tip += enabled ? PresetDisplayName(preset) : L"已暂停 (Ctrl+Alt+M 恢复)";
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    nid_.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayUI::ShowContextMenu(
    HWND hostHwnd,
    bool enabled,
    const AppConfig& cfg,
    const std::function<void(bool)>& onMenuOpenState) {

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, CMD_OPEN_SETTINGS, L"打开设置面板...");
    SetMenuDefaultItem(menu, CMD_OPEN_SETTINGS, FALSE);
    AppendMenuW(menu, MF_STRING | (enabled ? MF_CHECKED : 0),
                CMD_TOGGLE_ENABLE, L"启用动态变形拖尾\tCtrl+Alt+M");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Theme presets submenu
    HMENU themeMenu = CreatePopupMenu();
    AppendMenuW(themeMenu, MF_STRING | (cfg.preset == ThemePreset::Mist ? MF_CHECKED : 0),
                CMD_PRESET_MIST, L"极简雾白（视频同款）");
    AppendMenuW(themeMenu, MF_STRING | (cfg.preset == ThemePreset::Skydive ? MF_CHECKED : 0),
                CMD_PRESET_SKYDIVE, L"Skydive 冰蓝清透");
    AppendMenuW(themeMenu, MF_STRING | (cfg.preset == ThemePreset::Obsidian ? MF_CHECKED : 0),
                CMD_PRESET_OBSIDIAN, L"墨曜暗灰（高对比）");
    AppendMenuW(themeMenu, MF_STRING | (cfg.preset == ThemePreset::Pure ? MF_CHECKED : 0),
                CMD_PRESET_PURE, L"极轻幽影（深色专注）");
    AppendMenuW(themeMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(themeMenu, MF_STRING | (cfg.preset == ThemePreset::Custom ? MF_CHECKED : 0),
                CMD_PRESET_CUSTOM, L"自定义 HEX 配色 (config.json)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themeMenu), L"颜色主题");

    // Cursor geometry style submenu
    HMENU styleMenu = CreatePopupMenu();
    AppendMenuW(styleMenu, MF_STRING | (cfg.cursorStyle == CursorStyle::Skydive ? MF_CHECKED : 0),
                CMD_STYLE_SKYDIVE, L"Skydive 圆角无柄箭头");
    AppendMenuW(styleMenu, MF_STRING | (cfg.cursorStyle == CursorStyle::Classic ? MF_CHECKED : 0),
                CMD_STYLE_CLASSIC, L"经典带柄锐角箭头");
    AppendMenuW(styleMenu, MF_STRING | (cfg.cursorStyle == CursorStyle::Osu ? MF_CHECKED : 0),
                CMD_STYLE_OSU, L"osu! 圆环准星");
    AppendMenuW(styleMenu, MF_STRING | (cfg.cursorStyle == CursorStyle::Dot ? MF_CHECKED : 0),
                CMD_STYLE_DOT, L"极简悬浮光点");
    AppendMenuW(styleMenu, MF_STRING | (cfg.cursorStyle == CursorStyle::Custom ? MF_CHECKED : 0),
                CMD_STYLE_CUSTOM, L"系统光标（Vision Cursor）");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(styleMenu), L"指针样式");

    // Trail style submenu
    HMENU trailMenu = CreatePopupMenu();
    AppendMenuW(trailMenu, MF_STRING | (cfg.trailStyle == TrailStyle::Comet ? MF_CHECKED : 0),
                CMD_TRAIL_COMET, L"液态彗星流光（默认）");
    AppendMenuW(trailMenu, MF_STRING | (cfg.trailStyle == TrailStyle::Neon ? MF_CHECKED : 0),
                CMD_TRAIL_NEON, L"霓虹辉光丝带");
    AppendMenuW(trailMenu, MF_STRING | (cfg.trailStyle == TrailStyle::Beads ? MF_CHECKED : 0),
                CMD_TRAIL_BEADS, L"osu! 光点尾迹");
    AppendMenuW(trailMenu, MF_STRING | (cfg.trailStyle == TrailStyle::Minimal ? MF_CHECKED : 0),
                CMD_TRAIL_MINIMAL, L"极细轻盈丝线");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(trailMenu), L"拖尾样式");

    // Smooth auto-hide idle cursor submenu
    HMENU hideMenu = CreatePopupMenu();
    bool ahOff = (cfg.autoHideDelaySec < 0.5f);
    bool ah2   = (cfg.autoHideDelaySec >= 0.5f && cfg.autoHideDelaySec < 3.5f);
    bool ah5   = (cfg.autoHideDelaySec >= 3.5f && cfg.autoHideDelaySec < 7.5f);
    bool ah10  = (cfg.autoHideDelaySec >= 7.5f);
    AppendMenuW(hideMenu, MF_STRING | (ahOff ? MF_CHECKED : 0), CMD_AUTOHIDE_OFF, L"关闭（常显）");
    AppendMenuW(hideMenu, MF_STRING | (ah2 ? MF_CHECKED : 0),   CMD_AUTOHIDE_2S,  L"静止 2 秒后渐隐");
    AppendMenuW(hideMenu, MF_STRING | (ah5 ? MF_CHECKED : 0),   CMD_AUTOHIDE_5S,  L"静止 5 秒后渐隐");
    AppendMenuW(hideMenu, MF_STRING | (ah10 ? MF_CHECKED : 0),  CMD_AUTOHIDE_10S, L"静止 10 秒后渐隐");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(hideMenu), L"静止自动隐藏指针");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (cfg.hideSystemArrow ? MF_CHECKED : 0),
                CMD_TOGGLE_HIDE_ARROW, L"移动时隐藏原生指针（融合变形）");
    AppendMenuW(menu, MF_STRING | (cfg.directionalRecovery ? MF_CHECKED : 0),
                CMD_TOGGLE_DIR_RECOVER, L"顺逆时针惯性回正动画");
    AppendMenuW(menu, MF_STRING | (cfg.clickPulse ? MF_CHECKED : 0),
                CMD_TOGGLE_CLICK_PULSE, L"点击微光波纹反馈");
    AppendMenuW(menu, MF_STRING | (cfg.clickBurst ? MF_CHECKED : 0),
                CMD_TOGGLE_CLICK_BURST, L"点击像素爆破");
    AppendMenuW(menu, MF_STRING | (cfg.pauseInFullscreen ? MF_CHECKED : 0),
                CMD_TOGGLE_FULLSCREEN, L"全屏游戏/视频自动暂停");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING, CMD_OPEN_CONFIG, L"编辑参数配置 (config.json)...");
    AppendMenuW(menu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0),
                CMD_TOGGLE_AUTOSTART, L"开机自动启动");
    AppendMenuW(menu, MF_STRING, CMD_RESTORE_CURSOR, L"立即重置系统光标");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_EXIT, L"退出并恢复原生指针");

    POINT pt{};
    GetCursorPos(&pt);

    if (onMenuOpenState) onMenuOpenState(true);
    SetForegroundWindow(hostHwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hostHwnd, nullptr);
    PostMessageW(hostHwnd, WM_NULL, 0, 0);
    if (onMenuOpenState) onMenuOpenState(false);

    DestroyMenu(menu);
}

bool TrayUI::IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    bool exists = (RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

bool TrayUI::SetAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enable) {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring val = L"\"";
        val += exePath;
        val += L"\"";
        ok = (RegSetValueExW(
                  hKey, kRunValueName, 0, REG_SZ,
                  reinterpret_cast<const BYTE*>(val.c_str()),
                  static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
    } else {
        LSTATUS st = RegDeleteValueW(hKey, kRunValueName);
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

} // namespace fc
