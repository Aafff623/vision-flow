#pragma once

#include <string>
#include <cstdint>
#include <Windows.h>

namespace fc {

enum class ThemePreset : int {
    Mist     = 0,  // Minimalist frosted translucent silver-white (matches reference video)
    Skydive  = 1,  // OpenAI Skydive inspired crisp ice-blue & white glow
    Obsidian = 2,  // High-contrast dark ink with soft white rim (great for light apps)
    Pure     = 3,  // Ultra-subtle ghost mist for dark mode focus
    Custom   = 4   // Custom user HEX colors from customColor / customAccent / customTrailColor
};

enum class CursorStyle : int {
    Skydive = 0,   // Signature rounded stemless Skydive dart
    Classic = 1,   // Sleek modern pointed arrow with refined short stem
    Osu     = 2,   // osu! inspired luminous ring + precision center dot
    Dot     = 3,   // Minimalist floating orb that stretches into comet trail
    Custom  = 4    // Bitmap cursor loaded from the current Windows cursor scheme (.cur)
};

enum class TrailStyle : int {
    Comet   = 0,   // Seamless tapered liquid comet ribbon
    Neon    = 1,   // Luminous energy ribbon with enhanced outer halo
    Beads   = 2,   // osu! inspired fading luminous orb trail along spline
    Minimal = 3    // Ultra-slim razor-clean whisper ribbon
};

struct ColorRGBA {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct ThemeColors {
    ColorRGBA arrowFill;       // Main cursor interior color
    ColorRGBA arrowRim;        // Subtle high-contrast outline / specular rim
    ColorRGBA arrowShadow;     // Soft drop shadow / halo for readability on any background
    ColorRGBA trailCore;       // Main trail ribbon color (RGB, alpha controlled separately)
    ColorRGBA trailEdge;       // Subtle contrast edge / outer glow tint of trail
    float trailAlphaScale = 1.0f;
    float glowBoost = 0.0f;
};

struct AppConfig {
    ThemePreset preset = ThemePreset::Mist;
    CursorStyle cursorStyle = CursorStyle::Skydive;
    TrailStyle trailStyle = TrailStyle::Comet;

    // Geometry in logical DIPs (automatically scaled by monitor DPI)
    float arrowSize = 22.0f;        // Overall cursor size in DIPs
    float trailWidth = 10.5f;       // Trail head diameter in DIPs
    float trailDurationMs = 175.0f; // Trail lifetime in milliseconds
    float trailOpacity = 0.42f;     // Peak trail opacity [0.05..1.0]
    float arrowOpacity = 0.94f;     // Rest cursor opacity [0.2..1.0]

    // Velocity-driven morph tuning (logical DIPs/sec)
    float morphStartSpeed = 240.0f; // Below this: crisp cursor with zero trail
    float morphFullSpeed = 1050.0f; // Above this: fully morphed into fluid trail
    float morphInMs = 60.0f;        // Fluid centroid melt into trail on swipe
    float morphOutMs = 120.0f;      // Smooth, natural bloom back on stop

    // Behavior & performance toggles
    bool hideSystemArrow = true;
    bool pauseInFullscreen = true;
    bool clickPulse = true;
    bool directionalRecovery = true;  // CW/CCW curvature-aware bloom & angular settle
    float glowStrength = 0.18f;
    float autoHideDelaySec = 0.0f;    // 0 = disabled; >0 = smoothly fade out cursor after N idle seconds
    int maxTrailNodes = 28;           // 12..48 spline nodes (28 balances silky curve & low-end GPU speed)

    // Custom hex colors (active when preset == "custom")
    std::string customColorHex = "#DCE4F0";
    std::string customAccentHex = "#7EC8FF";
    std::string customTrailHex = "";

    // Click pixel burst (ported from Mouse Trail 像素爆破)
    bool clickBurst = true;
    float clickBurstSpread = 64.0f;      // DIPs
    float clickBurstDurationMs = 500.0f; // ms
    int clickBurstParticles = 14;
    bool clickBurstRainbow = true;


    ThemeColors ResolveTheme() const;
};

class ConfigManager {
public:
    explicit ConfigManager(const std::wstring& path);

    bool Load();
    bool Save() const;
    // Returns true if file timestamp changed and config was reloaded
    bool PollHotReload();

    const AppConfig& Get() const { return config_; }
    AppConfig& Mutable() { return config_; }
    const std::wstring& Path() const { return path_; }

    void SetPreset(ThemePreset preset);
    void SetCursorStyle(CursorStyle style);
    void SetTrailStyle(TrailStyle style);
    void SetAutoHideDelaySec(float sec);
    void UpdateConfig(const AppConfig& cfg, bool saveToDisk);
    void ResetToDefaults();

    static void ClampConfig(AppConfig& cfg);
    static COLORREF ParseHexToColorRef(const std::string& hex, COLORREF fallback);
    static std::string ColorRefToHex(COLORREF color);

private:
    void TouchWriteTime();

    std::wstring path_;
    AppConfig config_;
    FILETIME lastWriteTime_{};
    bool hasWriteTime_ = false;
};

const wchar_t* PresetDisplayName(ThemePreset preset);
std::string PresetKeyName(ThemePreset preset);
ThemePreset ParsePresetKey(const std::string& key);

const wchar_t* CursorStyleDisplayName(CursorStyle style);
std::string CursorStyleKeyName(CursorStyle style);
CursorStyle ParseCursorStyleKey(const std::string& key);

const wchar_t* TrailStyleDisplayName(TrailStyle style);
std::string TrailStyleKeyName(TrailStyle style);
TrailStyle ParseTrailStyleKey(const std::string& key);

} // namespace fc
