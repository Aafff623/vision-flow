#pragma once

#include "config.h"
#include <Windows.h>
#include <functional>

namespace fc {

struct SettingsCallbacks {
    std::function<void(const AppConfig& cfg, bool saveToDisk)> onConfigChanged;
    std::function<void(bool enabled)> onEnabledChanged;
    std::function<void()> onResetDefaults;
    std::function<void()> onOpenConfigFile;
    std::function<void()> onRestoreCursors;
    std::function<void(bool enabled)> onAutoStartChanged;
};

class SettingsUI {
public:
    SettingsUI();
    ~SettingsUI();

    void ShowOrFocus(
        HINSTANCE hInstance,
        HICON windowIcon,
        bool enabled,
        const AppConfig& cfg,
        bool autoStart,
        const SettingsCallbacks& callbacks);

    // Sync controls when config/enabled changes externally (hotkey, tray menu, config.json hot-reload)
    void SyncFromState(bool enabled, const AppConfig& cfg, bool autoStart);

    void Close();
    bool IsOpen() const { return hwnd_ != nullptr && IsWindow(hwnd_); }
    HWND Handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls(HWND hwnd);
    void PopulateFromState();
    void ReadControlsAndNotify(bool saveToDisk);
    void UpdateSliderValueLabels();
    void PickColorForButton(int ctrlId);
    void DrawColorButton(const DRAWITEMSTRUCT* dis);

    int S(int dip) const;

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    HFONT fontRegular_ = nullptr;
    HFONT fontBold_ = nullptr;
    HFONT fontTitle_ = nullptr;
    HBRUSH bgBrush_ = nullptr;

    SettingsCallbacks callbacks_{};
    AppConfig currentCfg_{};
    bool currentEnabled_ = true;
    bool currentAutoStart_ = false;
    bool suppressEvents_ = false;
    COLORREF customColorSlots_[16]{};

    // Control handles
    HWND chkEnabled_ = nullptr;
    HWND cmbPreset_ = nullptr;
    HWND cmbCursorStyle_ = nullptr;
    HWND cmbTrailStyle_ = nullptr;
    HWND btnColorMain_ = nullptr;
    HWND btnColorAccent_ = nullptr;
    HWND btnColorTrail_ = nullptr;

    struct SliderRow {
        HWND slider = nullptr;
        HWND valLabel = nullptr;
    };
    SliderRow sldArrowSize_{};
    SliderRow sldTrailWidth_{};
    SliderRow sldTrailDur_{};
    SliderRow sldTrailOpacity_{};
    SliderRow sldMorphSpeed_{};
    SliderRow sldMorphIn_{};
    SliderRow sldMorphOut_{};
    SliderRow sldAutoHide_{};
    SliderRow sldTrailNodes_{};

    HWND chkDirRecover_ = nullptr;
    HWND chkClickPulse_ = nullptr;
    HWND chkHideArrow_ = nullptr;
    HWND chkFullscreen_ = nullptr;
    HWND chkAutoStart_ = nullptr;
};

} // namespace fc
