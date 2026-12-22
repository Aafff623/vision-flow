#pragma once

#include "config.h"
#include <Windows.h>
#include <shellapi.h>
#include <functional>

namespace fc {

enum TrayCmd : UINT {
    CMD_OPEN_SETTINGS      = 1000,
    CMD_TOGGLE_ENABLE      = 1001,

    CMD_PRESET_MIST        = 1010,
    CMD_PRESET_SKYDIVE     = 1011,
    CMD_PRESET_OBSIDIAN    = 1012,
    CMD_PRESET_PURE        = 1013,
    CMD_PRESET_CUSTOM      = 1014,

    CMD_STYLE_SKYDIVE      = 1050,
    CMD_STYLE_CLASSIC      = 1051,
    CMD_STYLE_OSU          = 1052,
    CMD_STYLE_DOT          = 1053,
    CMD_STYLE_CUSTOM       = 1054,

    CMD_TRAIL_COMET        = 1060,
    CMD_TRAIL_NEON         = 1061,
    CMD_TRAIL_BEADS        = 1062,
    CMD_TRAIL_MINIMAL      = 1063,

    CMD_AUTOHIDE_OFF       = 1070,
    CMD_AUTOHIDE_2S        = 1071,
    CMD_AUTOHIDE_5S        = 1072,
    CMD_AUTOHIDE_10S       = 1073,

    CMD_TOGGLE_HIDE_ARROW  = 1020,
    CMD_TOGGLE_CLICK_PULSE = 1021,
    CMD_TOGGLE_CLICK_BURST = 1025,
    CMD_TOGGLE_FULLSCREEN  = 1022,
    CMD_TOGGLE_DIR_RECOVER = 1023,

    CMD_OPEN_CONFIG        = 1030,
    CMD_TOGGLE_AUTOSTART   = 1031,
    CMD_RESTORE_CURSOR     = 1040,
    CMD_EXIT               = 1099
};

constexpr UINT WM_TRAY_ICON = WM_APP + 101;
constexpr int HOTKEY_TOGGLE_ID = 1;

class TrayUI {
public:
    TrayUI();
    ~TrayUI();

    bool Initialize(HWND hostHwnd);
    void Shutdown();
    bool ReAdd();

    void UpdateTooltip(bool enabled, ThemePreset preset);
    HICON Icon() const { return icon_; }
    void ShowContextMenu(
        HWND hostHwnd,
        bool enabled,
        const AppConfig& cfg,
        const std::function<void(bool)>& onMenuOpenState);

    static bool IsAutoStartEnabled();
    static bool SetAutoStartEnabled(bool enable);

private:
    HICON CreateDynamicTrayIcon();

    NOTIFYICONDATAW nid_{};
    HICON icon_ = nullptr;
    bool added_ = false;
};

} // namespace fc
