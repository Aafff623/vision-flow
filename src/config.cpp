#include "config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <iomanip>

namespace fc {

namespace {

std::string Trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool ParseHexRGB(const std::string& raw, float& r, float& g, float& b) {
    std::string s = Trim(raw);
    if (!s.empty() && s[0] == '#') s.erase(s.begin());
    if (s.size() == 3) {
        int h0 = HexVal(s[0]), h1 = HexVal(s[1]), h2 = HexVal(s[2]);
        if (h0 < 0 || h1 < 0 || h2 < 0) return false;
        r = static_cast<float>(h0 * 17) / 255.0f;
        g = static_cast<float>(h1 * 17) / 255.0f;
        b = static_cast<float>(h2 * 17) / 255.0f;
        return true;
    }
    if (s.size() == 6 || s.size() == 8) {
        int d[6];
        for (int i = 0; i < 6; ++i) {
            d[i] = HexVal(s[static_cast<size_t>(i)]);
            if (d[i] < 0) return false;
        }
        r = static_cast<float>((d[0] << 4) | d[1]) / 255.0f;
        g = static_cast<float>((d[2] << 4) | d[3]) / 255.0f;
        b = static_cast<float>((d[4] << 4) | d[5]) / 255.0f;
        return true;
    }
    return false;
}

bool ExtractJsonString(const std::string& json, const std::string& key, std::string& out) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    size_t q1 = json.find('"', pos + 1);
    if (q1 == std::string::npos) return false;
    size_t q2 = json.find('"', q1 + 1);
    if (q2 == std::string::npos) return false;
    out = json.substr(q1 + 1, q2 - q1 - 1);
    return true;
}

bool ExtractJsonFloat(const std::string& json, const std::string& key, float& out) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    size_t end = pos;
    while (end < json.size() &&
           (std::isdigit(static_cast<unsigned char>(json[end])) ||
            json[end] == '.' || json[end] == '-' || json[end] == '+')) {
        ++end;
    }
    if (end == pos) return false;
    try {
        out = std::stof(json.substr(pos, end - pos));
        return std::isfinite(out);
    } catch (...) {
        return false;
    }
}

bool ExtractJsonInt(const std::string& json, const std::string& key, int& out) {
    float f = 0.0f;
    if (!ExtractJsonFloat(json, key, f)) return false;
    out = static_cast<int>(std::lround(f));
    return true;
}

bool ExtractJsonBool(const std::string& json, const std::string& key, bool& out) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (json.compare(pos, 4, "true") == 0) {
        out = true;
        return true;
    }
    if (json.compare(pos, 5, "false") == 0) {
        out = false;
        return true;
    }
    return false;
}

bool GetFileLastWriteTime(const std::wstring& path, FILETIME& ft) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return false;
    }
    ft = data.ftLastWriteTime;
    return true;
}

} // namespace

const wchar_t* PresetDisplayName(ThemePreset preset) {
    switch (preset) {
    case ThemePreset::Mist:     return L"极简雾白 (视频风格)";
    case ThemePreset::Skydive:  return L"Skydive 冰蓝清透";
    case ThemePreset::Obsidian: return L"墨曜暗灰 (高对比)";
    case ThemePreset::Pure:     return L"极轻幽影 (深色专注)";
    case ThemePreset::Custom:   return L"自定义配色 (HEX)";
    }
    return L"极简雾白";
}

std::string PresetKeyName(ThemePreset preset) {
    switch (preset) {
    case ThemePreset::Mist:     return "mist";
    case ThemePreset::Skydive:  return "skydive";
    case ThemePreset::Obsidian: return "obsidian";
    case ThemePreset::Pure:     return "pure";
    case ThemePreset::Custom:   return "custom";
    }
    return "mist";
}

ThemePreset ParsePresetKey(const std::string& key) {
    std::string k = ToLower(Trim(key));
    if (k == "skydive") return ThemePreset::Skydive;
    if (k == "obsidian") return ThemePreset::Obsidian;
    if (k == "pure") return ThemePreset::Pure;
    if (k == "custom") return ThemePreset::Custom;
    return ThemePreset::Mist;
}

const wchar_t* CursorStyleDisplayName(CursorStyle style) {
    switch (style) {
    case CursorStyle::Skydive: return L"Skydive 圆角无柄";
    case CursorStyle::Classic: return L"经典带柄锐角";
    case CursorStyle::Osu:     return L"osu! 圆环准星";
    case CursorStyle::Dot:     return L"极简悬浮光点";
    case CursorStyle::Custom:  return L"系统光标（Vision）";
    }
    return L"Skydive 圆角无柄";
}

std::string CursorStyleKeyName(CursorStyle style) {
    switch (style) {
    case CursorStyle::Skydive: return "skydive";
    case CursorStyle::Classic: return "classic";
    case CursorStyle::Osu:     return "osu";
    case CursorStyle::Dot:     return "dot";
    case CursorStyle::Custom:  return "custom";
    }
    return "skydive";
}

CursorStyle ParseCursorStyleKey(const std::string& key) {
    std::string k = ToLower(Trim(key));
    if (k == "classic") return CursorStyle::Classic;
    if (k == "osu") return CursorStyle::Osu;
    if (k == "dot") return CursorStyle::Dot;
    if (k == "custom") return CursorStyle::Custom;
    return CursorStyle::Skydive;
}

const wchar_t* TrailStyleDisplayName(TrailStyle style) {
    switch (style) {
    case TrailStyle::Comet:   return L"液态彗星流光";
    case TrailStyle::Neon:    return L"霓虹辉光丝带";
    case TrailStyle::Beads:   return L"osu! 光点尾迹";
    case TrailStyle::Minimal: return L"极细轻盈丝线";
    }
    return L"液态彗星流光";
}

std::string TrailStyleKeyName(TrailStyle style) {
    switch (style) {
    case TrailStyle::Comet:   return "comet";
    case TrailStyle::Neon:    return "neon";
    case TrailStyle::Beads:   return "beads";
    case TrailStyle::Minimal: return "minimal";
    }
    return "comet";
}

TrailStyle ParseTrailStyleKey(const std::string& key) {
    std::string k = ToLower(Trim(key));
    if (k == "neon") return TrailStyle::Neon;
    if (k == "beads" || k == "osu") return TrailStyle::Beads;
    if (k == "minimal") return TrailStyle::Minimal;
    return TrailStyle::Comet;
}

ThemeColors AppConfig::ResolveTheme() const {
    ThemeColors t{};
    switch (preset) {
    case ThemePreset::Mist:
        t.arrowFill   = { 0.89f, 0.91f, 0.95f, arrowOpacity };
        t.arrowRim    = { 0.20f, 0.23f, 0.30f, 0.56f };
        t.arrowShadow = { 0.04f, 0.05f, 0.08f, 0.32f };
        t.trailCore   = { 0.66f, 0.70f, 0.76f, 1.0f };
        t.trailEdge   = { 0.16f, 0.19f, 0.25f, 0.22f };
        t.trailAlphaScale = 1.0f;
        t.glowBoost = glowStrength;
        break;

    case ThemePreset::Skydive:
        t.arrowFill   = { 0.95f, 0.98f, 1.00f, arrowOpacity };
        t.arrowRim    = { 0.28f, 0.64f, 0.98f, 0.82f };
        t.arrowShadow = { 0.18f, 0.56f, 0.98f, 0.42f };
        t.trailCore   = { 0.72f, 0.89f, 1.00f, 1.0f };
        t.trailEdge   = { 0.22f, 0.62f, 1.00f, 0.48f };
        t.trailAlphaScale = 1.25f;
        t.glowBoost = std::max(glowStrength, 0.42f);
        break;

    case ThemePreset::Obsidian:
        t.arrowFill   = { 0.13f, 0.14f, 0.18f, std::min(1.0f, arrowOpacity + 0.04f) };
        t.arrowRim    = { 0.96f, 0.97f, 1.00f, 0.90f };
        t.arrowShadow = { 0.02f, 0.03f, 0.06f, 0.34f };
        t.trailCore   = { 0.26f, 0.29f, 0.36f, 1.0f };
        t.trailEdge   = { 0.90f, 0.93f, 0.98f, 0.34f };
        t.trailAlphaScale = 1.15f;
        t.glowBoost = glowStrength * 0.6f;
        break;

    case ThemePreset::Pure:
        t.arrowFill   = { 0.82f, 0.84f, 0.88f, std::min(arrowOpacity, 0.82f) };
        t.arrowRim    = { 0.98f, 0.99f, 1.00f, 0.28f };
        t.arrowShadow = { 0.02f, 0.03f, 0.05f, 0.22f };
        t.trailCore   = { 0.76f, 0.79f, 0.84f, 1.0f };
        t.trailEdge   = { 0.08f, 0.10f, 0.14f, 0.10f };
        t.trailAlphaScale = 0.62f;
        t.glowBoost = glowStrength * 0.45f;
        break;

    case ThemePreset::Custom: {
        float cr = 0.86f, cg = 0.89f, cb = 0.94f;
        float ar = 0.49f, ag = 0.78f, ab = 1.00f;
        ParseHexRGB(customColorHex, cr, cg, cb);
        ParseHexRGB(customAccentHex, ar, ag, ab);

        float tr = cr * 0.65f + ar * 0.35f;
        float tg = cg * 0.65f + ag * 0.35f;
        float tb = cb * 0.65f + ab * 0.35f;
        if (!customTrailHex.empty()) {
            ParseHexRGB(customTrailHex, tr, tg, tb);
        }

        // Auto-adapt contrast rim based on fill luminance so custom themes stay readable on dark & light windows
        float fillLuma = 0.2126f * cr + 0.7152f * cg + 0.0722f * cb;
        float rimR = ar, rimG = ag, rimB = ab, rimA = 0.80f;
        if (fillLuma < 0.25f) {
            rimR = std::max(ar, 0.85f);
            rimG = std::max(ag, 0.85f);
            rimB = std::max(ab, 0.85f);
            rimA = 0.88f;
        }

        t.arrowFill   = { cr, cg, cb, arrowOpacity };
        t.arrowRim    = { rimR, rimG, rimB, rimA };
        t.arrowShadow = { ar * 0.45f, ag * 0.45f, ab * 0.45f, 0.38f };
        t.trailCore   = { tr, tg, tb, 1.0f };
        t.trailEdge   = { ar, ag, ab, 0.48f };
        t.trailAlphaScale = 1.20f;
        t.glowBoost = std::max(glowStrength, 0.35f);
        break;
    }
    }

    // Apply trail style visual tuning cleanly on top of any theme
    if (trailStyle == TrailStyle::Neon) {
        t.glowBoost = std::clamp(t.glowBoost + 0.55f, 0.55f, 1.0f);
        t.trailAlphaScale = std::min(t.trailAlphaScale * 1.18f, 1.6f);
        t.trailEdge.a = std::max(t.trailEdge.a, 0.58f);
    } else if (trailStyle == TrailStyle::Minimal) {
        t.glowBoost *= 0.45f;
        t.trailAlphaScale *= 0.85f;
    }

    return t;
}

ConfigManager::ConfigManager(const std::wstring& path) : path_(path) {}

void ConfigManager::TouchWriteTime() {
    if (GetFileLastWriteTime(path_, lastWriteTime_)) {
        hasWriteTime_ = true;
    }
}

bool ConfigManager::Load() {
    std::ifstream ifs(path_);
    if (!ifs.is_open()) {
        Save();
        TouchWriteTime();
        return false;
    }
    std::stringstream ss;
    ss << ifs.rdbuf();
    std::string content = ss.str();

    std::string sVal;
    if (ExtractJsonString(content, "preset", sVal)) {
        config_.preset = ParsePresetKey(sVal);
    }
    if (ExtractJsonString(content, "cursorStyle", sVal)) {
        config_.cursorStyle = ParseCursorStyleKey(sVal);
    }
    if (ExtractJsonString(content, "trailStyle", sVal)) {
        config_.trailStyle = ParseTrailStyleKey(sVal);
    }
    ExtractJsonFloat(content, "arrowSize", config_.arrowSize);
    ExtractJsonFloat(content, "trailWidth", config_.trailWidth);
    ExtractJsonFloat(content, "trailDurationMs", config_.trailDurationMs);
    ExtractJsonFloat(content, "trailOpacity", config_.trailOpacity);
    ExtractJsonFloat(content, "arrowOpacity", config_.arrowOpacity);
    ExtractJsonFloat(content, "morphStartSpeed", config_.morphStartSpeed);
    ExtractJsonFloat(content, "morphFullSpeed", config_.morphFullSpeed);
    ExtractJsonFloat(content, "morphInMs", config_.morphInMs);
    ExtractJsonFloat(content, "morphOutMs", config_.morphOutMs);
    ExtractJsonBool(content, "hideSystemArrow", config_.hideSystemArrow);
    ExtractJsonBool(content, "pauseInFullscreen", config_.pauseInFullscreen);
    ExtractJsonBool(content, "clickPulse", config_.clickPulse);
    ExtractJsonBool(content, "directionalRecovery", config_.directionalRecovery);
    ExtractJsonFloat(content, "glowStrength", config_.glowStrength);
    ExtractJsonFloat(content, "autoHideDelaySec", config_.autoHideDelaySec);
    ExtractJsonInt(content, "maxTrailNodes", config_.maxTrailNodes);
    ExtractJsonString(content, "customColor", config_.customColorHex);
    ExtractJsonString(content, "customAccent", config_.customAccentHex);
    ExtractJsonString(content, "customTrailColor", config_.customTrailHex);
    ExtractJsonBool(content, "clickBurst", config_.clickBurst);
    ExtractJsonFloat(content, "clickBurstSpread", config_.clickBurstSpread);
    ExtractJsonFloat(content, "clickBurstDurationMs", config_.clickBurstDurationMs);
    ExtractJsonInt(content, "clickBurstParticles", config_.clickBurstParticles);
    ExtractJsonBool(content, "clickBurstRainbow", config_.clickBurstRainbow);

    ClampConfig(config_);
    TouchWriteTime();
    return true;
}

void ConfigManager::ClampConfig(AppConfig& cfg) {
    cfg.arrowSize        = std::clamp(cfg.arrowSize, 12.0f, 56.0f);
    cfg.trailWidth       = std::clamp(cfg.trailWidth, 3.0f, 32.0f);
    cfg.trailDurationMs  = std::clamp(cfg.trailDurationMs, 60.0f, 600.0f);
    cfg.trailOpacity     = std::clamp(cfg.trailOpacity, 0.05f, 1.0f);
    cfg.arrowOpacity     = std::clamp(cfg.arrowOpacity, 0.2f, 1.0f);
    cfg.morphStartSpeed  = std::clamp(cfg.morphStartSpeed, 40.0f, 1200.0f);
    cfg.morphFullSpeed   = std::clamp(cfg.morphFullSpeed, cfg.morphStartSpeed + 120.0f, 4000.0f);
    cfg.morphInMs        = std::clamp(cfg.morphInMs, 15.0f, 300.0f);
    cfg.morphOutMs       = std::clamp(cfg.morphOutMs, 30.0f, 500.0f);
    cfg.glowStrength     = std::clamp(cfg.glowStrength, 0.0f, 1.0f);
    cfg.autoHideDelaySec = std::clamp(cfg.autoHideDelaySec, 0.0f, 300.0f);
    cfg.maxTrailNodes    = std::clamp(cfg.maxTrailNodes, 12, 48);
    cfg.clickBurstSpread     = std::clamp(cfg.clickBurstSpread, 16.0f, 200.0f);
    cfg.clickBurstDurationMs = std::clamp(cfg.clickBurstDurationMs, 120.0f, 2000.0f);
    cfg.clickBurstParticles  = std::clamp(cfg.clickBurstParticles, 4, 32);
}

COLORREF ConfigManager::ParseHexToColorRef(const std::string& hex, COLORREF fallback) {
    float r = 0, g = 0, b = 0;
    if (!ParseHexRGB(hex, r, g, b)) return fallback;
    BYTE rb = static_cast<BYTE>(std::clamp(std::lround(r * 255.0f), 0L, 255L));
    BYTE gb = static_cast<BYTE>(std::clamp(std::lround(g * 255.0f), 0L, 255L));
    BYTE bb = static_cast<BYTE>(std::clamp(std::lround(b * 255.0f), 0L, 255L));
    return RGB(rb, gb, bb);
}

std::string ConfigManager::ColorRefToHex(COLORREF color) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X",
                  static_cast<unsigned>(GetRValue(color)),
                  static_cast<unsigned>(GetGValue(color)),
                  static_cast<unsigned>(GetBValue(color)));
    return std::string(buf);
}

bool ConfigManager::Save() const {
    std::ofstream ofs(path_, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << std::fixed << std::setprecision(2);
    ofs << "{\n";
    ofs << "  \"preset\": \"" << PresetKeyName(config_.preset) << "\",\n";
    ofs << "  \"cursorStyle\": \"" << CursorStyleKeyName(config_.cursorStyle) << "\",\n";
    ofs << "  \"trailStyle\": \"" << TrailStyleKeyName(config_.trailStyle) << "\",\n";
    ofs << "  \"arrowSize\": " << config_.arrowSize << ",\n";
    ofs << "  \"trailWidth\": " << config_.trailWidth << ",\n";
    ofs << "  \"trailDurationMs\": " << config_.trailDurationMs << ",\n";
    ofs << "  \"trailOpacity\": " << config_.trailOpacity << ",\n";
    ofs << "  \"arrowOpacity\": " << config_.arrowOpacity << ",\n";
    ofs << "  \"morphStartSpeed\": " << config_.morphStartSpeed << ",\n";
    ofs << "  \"morphFullSpeed\": " << config_.morphFullSpeed << ",\n";
    ofs << "  \"morphInMs\": " << config_.morphInMs << ",\n";
    ofs << "  \"morphOutMs\": " << config_.morphOutMs << ",\n";
    ofs << "  \"hideSystemArrow\": " << (config_.hideSystemArrow ? "true" : "false") << ",\n";
    ofs << "  \"pauseInFullscreen\": " << (config_.pauseInFullscreen ? "true" : "false") << ",\n";
    ofs << "  \"clickPulse\": " << (config_.clickPulse ? "true" : "false") << ",\n";
    ofs << "  \"directionalRecovery\": " << (config_.directionalRecovery ? "true" : "false") << ",\n";
    ofs << "  \"glowStrength\": " << config_.glowStrength << ",\n";
    ofs << "  \"autoHideDelaySec\": " << config_.autoHideDelaySec << ",\n";
    ofs << "  \"maxTrailNodes\": " << config_.maxTrailNodes << ",\n";
    ofs << "  \"customColor\": \"" << config_.customColorHex << "\",\n";
    ofs << "  \"customAccent\": \"" << config_.customAccentHex << "\",\n";
    ofs << "  \"customTrailColor\": \"" << config_.customTrailHex << "\",\n";
    ofs << "  \"clickBurst\": " << (config_.clickBurst ? "true" : "false") << ",\n";
    ofs << "  \"clickBurstSpread\": " << config_.clickBurstSpread << ",\n";
    ofs << "  \"clickBurstDurationMs\": " << config_.clickBurstDurationMs << ",\n";
    ofs << "  \"clickBurstParticles\": " << config_.clickBurstParticles << ",\n";
    ofs << "  \"clickBurstRainbow\": " << (config_.clickBurstRainbow ? "true" : "false") << "\n";
    ofs << "}\n";
    return true;
}

bool ConfigManager::PollHotReload() {
    FILETIME ft{};
    if (!GetFileLastWriteTime(path_, ft)) return false;
    if (!hasWriteTime_ || CompareFileTime(&ft, &lastWriteTime_) != 0) {
        lastWriteTime_ = ft;
        hasWriteTime_ = true;
        return Load();
    }
    return false;
}

void ConfigManager::SetPreset(ThemePreset preset) {
    config_.preset = preset;
    Save();
    TouchWriteTime();
}

void ConfigManager::SetCursorStyle(CursorStyle style) {
    config_.cursorStyle = style;
    Save();
    TouchWriteTime();
}

void ConfigManager::SetTrailStyle(TrailStyle style) {
    config_.trailStyle = style;
    Save();
    TouchWriteTime();
}

void ConfigManager::SetAutoHideDelaySec(float sec) {
    config_.autoHideDelaySec = std::clamp(sec, 0.0f, 300.0f);
    Save();
    TouchWriteTime();
}

void ConfigManager::UpdateConfig(const AppConfig& cfg, bool saveToDisk) {
    config_ = cfg;
    ClampConfig(config_);
    if (saveToDisk) {
        Save();
        TouchWriteTime();
    }
}

void ConfigManager::ResetToDefaults() {
    config_ = AppConfig{};
    Save();
    TouchWriteTime();
}

} // namespace fc
