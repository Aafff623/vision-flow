#pragma once

#include <Windows.h>
#include <array>
#include <vector>

namespace fc {

enum class CursorShape : int {
    Arrow      = 0, // OCR_NORMAL    / IDC_ARROW
    Hand       = 1, // OCR_HAND      / IDC_HAND
    IBeam      = 2, // OCR_IBEAM     / IDC_IBEAM
    ResizeH    = 3, // OCR_SIZEWE    / IDC_SIZEWE
    ResizeV    = 4, // OCR_SIZENS    / IDC_SIZENS
    ResizeNWSE = 5, // OCR_SIZENWSE  / IDC_SIZENWSE
    ResizeNESW = 6, // OCR_SIZENESW  / IDC_SIZENESW
    Cross      = 7, // OCR_CROSS     / IDC_CROSS
    MoveAll    = 8, // OCR_SIZEALL   / IDC_SIZEALL
    Count      = 9
};

enum class CursorControlMode {
    CustomCursorAndTrail, // Recognized standard cursor hidden; render unified SDF shape + morph + trail
    TrailOnly,            // Custom app cursor (e.g. PS brush) or user chose not to hide system cursors
    Suspended             // Hidden by app/game, fullscreen game, Win11 Shell/ControlCenter/elevated window, or paused
};

struct CursorGuardState {
    CursorControlMode mode = CursorControlMode::Suspended;
    CursorShape shape = CursorShape::Arrow;
    bool requestTopmostRefresh = false;
};

class CursorGuard {
public:
    CursorGuard();
    ~CursorGuard();

    bool Initialize();
    void Shutdown();

    // Emergency restore safe to call from crash/exit/guardian handlers
    static void EmergencyRestoreSystemCursors();

    // Update hiding state and detect exact active cursor shape.
    // desktopAccessible is false when UAC Secure Desktop or Lock Screen is active.
    CursorGuardState Update(
        bool userEnabled,
        bool wantHideSystemCursors,
        bool pauseInFullscreen,
        bool desktopAccessible,
        POINT cursorPt,
        const std::vector<HWND>& overlayWindows);

    bool AreSystemCursorsHidden() const { return cursorsHidden_; }

private:
    static constexpr size_t kSlotCount = static_cast<size_t>(CursorShape::Count);

    bool CreateTransparentCursorSlots();
    void SetCursorsHidden(bool hide);
    void RestoreSavedCursors();
    bool DetectShapeFromHandle(HCURSOR hCur, CursorShape& outShape) const;
    bool IsBusyWaitCursor(HCURSOR hCur) const;
    bool IsFullscreenAppActive() const;
    bool IsHighBandOrElevatedWindow(HWND hitHwnd, HWND rootHwnd, DWORD selfBand) const;
    bool IsPointOccludedAboveOverlays(POINT pt, const std::vector<HWND>& overlayWindows, bool& outRequestTopmost);

    using GetWindowBandFn = BOOL(WINAPI*)(HWND, PDWORD);

    std::array<HCURSOR, kSlotCount> transparentCursors_{};
    std::array<HCURSOR, kSlotCount> savedCursors_{};
    std::array<HCURSOR, kSlotCount> sharedHandles_{};

    GetWindowBandFn getWindowBand_ = nullptr;
    DWORD selfOverlayBand_ = 1; // ZBID_DESKTOP by default; queried live from overlay HWND
    bool selfBandQueried_ = false;

    bool initialized_ = false;
    bool selfElevated_ = false;
    bool selfUIAccess_ = false;
    bool cursorsHidden_ = false;
    bool occludedState_ = false;
    bool cachedZOrderOccluded_ = false;
    HWND cachedHit_ = nullptr;
    HWND cachedHitRoot_ = nullptr;
    HWND lastLiftAttemptHwnd_ = nullptr;
    bool cachedHitHighBand_ = false;
    ULONGLONG lastZOrderPollMs_ = 0;
    ULONGLONG lastOcclusionChangeMs_ = 0;
    ULONGLONG lastFullscreenCheckMs_ = 0;
    ULONGLONG lastEmergencyRestoreMs_ = 0;
    ULONGLONG lastRestoreAttemptMs_ = 0;
    ULONGLONG lastLiftAttemptMs_ = 0;
    bool cachedFullscreen_ = false;
};

} // namespace fc
