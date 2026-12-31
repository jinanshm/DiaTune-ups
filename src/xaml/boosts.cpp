// boosts.cpp - Arc Boosts & Zap tweak implementation (see boosts.h).

#include "boosts.h"

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>

#include "cdp.h"
#include "devmode.h"
#include "engine.h"

namespace mux = winrt::Microsoft::UI::Xaml;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;
namespace muxc_primitives = winrt::Microsoft::UI::Xaml::Controls::Primitives;
namespace muxi = winrt::Microsoft::UI::Xaml::Input;
namespace muxa = winrt::Microsoft::UI::Xaml::Automation;
namespace muxm = winrt::Microsoft::UI::Xaml::Media;
namespace muxm_imaging = winrt::Microsoft::UI::Xaml::Media::Imaging;
namespace muxsh = winrt::Microsoft::UI::Xaml::Shapes;
using Inspectable = winrt::Windows::Foundation::IInspectable;

#define Log Engine_Log

namespace Boosts {
namespace {

constexpr int kDevToolsPort = 9222;
constexpr wchar_t kBoostBtnName[] = L"DiaTweaksBoostButton";
constexpr wchar_t kBoostPaletteName[] = L"DiaTweaksBoostsPalette";

// 20 curated fonts matching Arc Boosts' 4x5 font grid.
struct FontEntry {
    const wchar_t* label;
    const wchar_t* xamlFamily;
    const char* cssFamily;
};

constexpr FontEntry kFonts[20] = {
    {L"Aa", L"Segoe UI Variable", ""},
    {L"Aa", L"Segoe UI Variable", "'Segoe UI Variable', 'Segoe UI', sans-serif"},
    {L"Aa", L"Segoe UI", "'Segoe UI', system-ui, sans-serif"},
    {L"Aa", L"Georgia", "Georgia, serif"},
    {L"Aa", L"Times New Roman", "'Times New Roman', Times, serif"},
    {L"Aa", L"Cambria", "Cambria, Georgia, serif"},
    {L"Aa", L"Consolas", "Consolas, monospace"},
    {L"Aa", L"Cascadia Code", "'Cascadia Code', Consolas, monospace"},
    {L"Aa", L"Courier New", "'Courier New', Courier, monospace"},
    {L"Aa", L"Verdana", "Verdana, Geneva, sans-serif"},
    {L"Aa", L"Trebuchet MS", "'Trebuchet MS', sans-serif"},
    {L"Aa", L"Tahoma", "Tahoma, sans-serif"},
    {L"Aa", L"Palatino Linotype", "'Palatino Linotype', 'Book Antiqua', Palatino, serif"},
    {L"Aa", L"Garamond", "Garamond, serif"},
    {L"Aa", L"Bahnschrift", "Bahnschrift, sans-serif"},
    {L"Aa", L"Impact", "Impact, Haettenschweiler, sans-serif"},
    {L"Aa", L"Comic Sans MS", "'Comic Sans MS', cursive"},
    {L"Aa", L"Gabriola", "Gabriola, cursive"},
    {L"Aa", L"Lucida Handwriting", "'Lucida Handwriting', cursive"},
    {L"Aa", L"Segoe Script", "'Segoe Script', cursive"},
};

struct BoostConfig {
    std::string boostName = "Boost";
    bool hasColor = false;
    double dotAngleDeg = 180.0;
    double dotDistance = 0.0;
    double secondaryAngleDelta = 35.0;
    int themeMode = 0;    // 0 = Auto, 1 = Light (Normal), 2 = Dark (Invert)
    int contrast = 75;    // 5..95 (Oklab tint/contrast strength, matching Zen)
    int brightness = 100; // 50..150
    int saturation = 100; // 0..200
    bool paused = false;
    bool focusMode = false;
    int fontIndex = 0;    // 0 = Default, 1..19
    int fontSizePct = 100;// 75..160
    int textCase = 0;     // 0 = Normal, 1 = lowercase, 2 = UPPERCASE, 3 = Capitalize
    std::vector<std::string> zaps;
    std::string customCss;
    std::string customJs;

    bool IsEmpty() const {
        return !hasColor && dotDistance <= 0.01 && themeMode == 0 && contrast == 75 &&
               brightness == 100 && saturation == 100 && !focusMode && fontIndex == 0 &&
               fontSizePct == 100 && textCase == 0 && zaps.empty() &&
               customCss.empty() && customJs.empty() &&
               (boostName.empty() || boostName == "Boost");
    }
};

// ---- UTF-8 / JSON helpers --------------------------------------------------

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    sprintf_s(buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

// Extracts a JSON string value by key from a flat or simple JSON object.
bool ExtractJsonString(const std::string& json, const char* key, std::string& out) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return false;
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    p++;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
    if (p >= json.size() || json[p] != '"') return false;
    p++;
    std::string val;
    while (p < json.size()) {
        char c = json[p++];
        if (c == '"') {
            out = val;
            return true;
        }
        if (c == '\\' && p < json.size()) {
            char e = json[p++];
            switch (e) {
                case '"': val.push_back('"'); break;
                case '\\': val.push_back('\\'); break;
                case '/': val.push_back('/'); break;
                case 'b': val.push_back('\b'); break;
                case 'f': val.push_back('\f'); break;
                case 'n': val.push_back('\n'); break;
                case 'r': val.push_back('\r'); break;
                case 't': val.push_back('\t'); break;
                case 'u':
                    if (p + 4 <= json.size()) {
                        unsigned code = 0;
                        if (sscanf_s(json.substr(p, 4).c_str(), "%x", &code) == 1 && code < 0x80) {
                            val.push_back(static_cast<char>(code));
                        }
                        p += 4;
                    }
                    break;
                default: val.push_back(e); break;
            }
        } else {
            val.push_back(c);
        }
    }
    return false;
}

bool ExtractJsonNumber(const std::string& json, const char* key, double& out) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return false;
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    p++;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t')) p++;
    if (p >= json.size()) return false;
    char* end = nullptr;
    double v = strtod(json.c_str() + p, &end);
    if (end == json.c_str() + p) return false;
    out = v;
    return true;
}

bool ExtractJsonBool(const std::string& json, const char* key, bool& out) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return false;
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    p++;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t')) p++;
    if (json.compare(p, 4, "true") == 0) { out = true; return true; }
    if (json.compare(p, 5, "false") == 0) { out = false; return true; }
    return false;
}

std::vector<std::string> ExtractJsonStringArray(const std::string& json, const char* key) {
    std::vector<std::string> out;
    std::string needle = std::string("\"") + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return out;
    p = json.find('[', p + needle.size());
    if (p == std::string::npos) return out;
    p++;
    while (p < json.size()) {
        while (p < json.size() && (json[p] == ' ' || json[p] == ',' || json[p] == '\n' || json[p] == '\r' || json[p] == '\t')) p++;
        if (p >= json.size() || json[p] == ']') break;
        if (json[p] != '"') { p++; continue; }
        p++;
        std::string item;
        while (p < json.size()) {
            char c = json[p++];
            if (c == '"') break;
            if (c == '\\' && p < json.size()) {
                char e = json[p++];
                if (e == 'n') item.push_back('\n');
                else if (e == 'r') item.push_back('\r');
                else if (e == 't') item.push_back('\t');
                else item.push_back(e);
            } else {
                item.push_back(c);
            }
        }
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

// ---- Color math ------------------------------------------------------------

void HslToRgb(double h, double s, double l, uint8_t& r, uint8_t& g, uint8_t& b) {
    h = h - std::floor(h);
    if (h < 0) h += 1.0;
    auto hue2rgb = [](double p, double q, double t) {
        if (t < 0) t += 1.0;
        if (t > 1) t -= 1.0;
        if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
        if (t < 1.0 / 2.0) return q;
        if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
        return p;
    };
    double rr, gg, bb;
    if (s <= 0.0001) {
        rr = gg = bb = l;
    } else {
        double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
        double p = 2.0 * l - q;
        rr = hue2rgb(p, q, h + 1.0 / 3.0);
        gg = hue2rgb(p, q, h);
        bb = hue2rgb(p, q, h - 1.0 / 3.0);
    }
    r = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(rr * 255.0)), 0, 255));
    g = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(gg * 255.0)), 0, 255));
    b = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(bb * 255.0)), 0, 255));
}

// Computes primary and secondary dot colors matching ZenBoostsEditor.mjs.
void PickerColors(const BoostConfig& cfg,
                  winrt::Windows::UI::Color& primary,
                  winrt::Windows::UI::Color& secondary) {
    double dist = std::clamp(cfg.dotDistance, 0.0, 1.0);
    double ang1 = cfg.dotAngleDeg / 360.0;
    double ang2 = (cfg.dotAngleDeg + cfg.secondaryAngleDelta) / 360.0;
    uint8_t r1 = 255, g1 = 255, b1 = 255;
    uint8_t r2 = 28, g2 = 28, b2 = 30;
    if (dist > 0.01) {
        HslToRgb(ang1, dist, 0.55, r1, g1, b1);
        HslToRgb(ang2, dist, 0.22, r2, g2, b2);
    }
    primary = {255, r1, g1, b1};
    secondary = {255, r2, g2, b2};
}

// ---- Storage (%LOCALAPPDATA%\DiaTweaks\boosts\<domain>.json) ---------------

std::wstring BoostsDir() {
    wchar_t appData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData))) {
        return {};
    }
    std::wstring dir = std::wstring(appData) + L"\\DiaTweaks\\boosts";
    CreateDirectoryW((std::wstring(appData) + L"\\DiaTweaks").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring SanitizeDomain(const std::wstring& domain) {
    std::wstring out;
    for (wchar_t c : domain) {
        if (iswalnum(c) || c == L'.' || c == L'-' || c == L'_') out.push_back(static_cast<wchar_t>(towlower(c)));
        else out.push_back(L'_');
    }
    return out;
}

std::wstring DomainOfUrl(const std::wstring& url) {
    size_t p = url.find(L"://");
    if (p == std::wstring::npos) return {};
    std::wstring scheme = url.substr(0, p);
    for (auto& c : scheme) c = static_cast<wchar_t>(towlower(c));
    if (scheme != L"http" && scheme != L"https") return {};
    std::wstring rest = url.substr(p + 3);
    size_t end = rest.find_first_of(L"/?#:");
    std::wstring host = (end == std::wstring::npos) ? rest : rest.substr(0, end);
    if (host.compare(0, 4, L"www.") == 0) host = host.substr(4);
    for (auto& c : host) c = static_cast<wchar_t>(towlower(c));
    return host;
}

std::string SerializeBoost(const BoostConfig& cfg) {
    char numBuf[256];
    sprintf_s(numBuf, "\"boostName\":\"%s\",\"hasColor\":%s,\"dotAngleDeg\":%.2f,\"dotDistance\":%.4f,\"secondaryAngleDelta\":%.2f,",
              JsonEscape(cfg.boostName.empty() ? "Boost" : cfg.boostName).c_str(),
              cfg.hasColor ? "true" : "false", cfg.dotAngleDeg, cfg.dotDistance, cfg.secondaryAngleDelta);
    std::string out = "{";
    out += numBuf;
    out += "\"themeMode\":" + std::to_string(cfg.themeMode) + ",";
    out += "\"contrast\":" + std::to_string(cfg.contrast) + ",";
    out += "\"brightness\":" + std::to_string(cfg.brightness) + ",";
    out += "\"saturation\":" + std::to_string(cfg.saturation) + ",";
    out += "\"paused\":" + std::string(cfg.paused ? "true" : "false") + ",";
    out += "\"focusMode\":" + std::string(cfg.focusMode ? "true" : "false") + ",";
    out += "\"fontIndex\":" + std::to_string(cfg.fontIndex) + ",";
    out += "\"fontSizePct\":" + std::to_string(cfg.fontSizePct) + ",";
    out += "\"textCase\":" + std::to_string(cfg.textCase) + ",";
    out += "\"zaps\":[";
    for (size_t i = 0; i < cfg.zaps.size(); ++i) {
        if (i) out += ",";
        out += "\"" + JsonEscape(cfg.zaps[i]) + "\"";
    }
    out += "],";
    out += "\"customCss\":\"" + JsonEscape(cfg.customCss) + "\",";
    out += "\"customJs\":\"" + JsonEscape(cfg.customJs) + "\"";
    out += "}";
    return out;
}

BoostConfig DeserializeBoost(const std::string& json) {
    BoostConfig cfg;
    std::string trimmed = json;
    size_t first = trimmed.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return cfg;
    if (trimmed[first] != '{') {
        // Raw CSS (e.g. Arc Boost CSS / Stylus export)
        cfg.customCss = json;
        cfg.boostName = "Imported CSS";
        return cfg;
    }

    ExtractJsonString(json, "boostName", cfg.boostName);
    if (cfg.boostName.empty()) ExtractJsonString(json, "name", cfg.boostName);

    ExtractJsonBool(json, "hasColor", cfg.hasColor);
    ExtractJsonNumber(json, "dotAngleDeg", cfg.dotAngleDeg);
    ExtractJsonNumber(json, "dotDistance", cfg.dotDistance);
    if (!ExtractJsonNumber(json, "secondaryAngleDelta", cfg.secondaryAngleDelta)) {
        ExtractJsonNumber(json, "secondaryDotAngleDegDelta", cfg.secondaryAngleDelta);
    }
    if (cfg.dotDistance > 0.01) cfg.hasColor = true;

    double num = 0;
    if (ExtractJsonNumber(json, "themeMode", num)) cfg.themeMode = static_cast<int>(num);
    bool smartInvert = false;
    if (ExtractJsonBool(json, "smartInvert", smartInvert) && smartInvert) cfg.themeMode = 2;

    if (ExtractJsonNumber(json, "contrast", num)) {
        cfg.contrast = std::clamp(static_cast<int>(num <= 1.0 ? std::round(num * 100.0) : num), 5, 95);
    }
    if (ExtractJsonNumber(json, "brightness", num)) {
        cfg.brightness = std::clamp(static_cast<int>(num <= 2.0 ? std::round(num * 100.0) : num), 50, 150);
    }
    if (ExtractJsonNumber(json, "saturation", num)) {
        cfg.saturation = std::clamp(static_cast<int>(num <= 2.0 ? std::round(num * 100.0) : num), 0, 200);
    }
    ExtractJsonBool(json, "paused", cfg.paused);
    ExtractJsonBool(json, "focusMode", cfg.focusMode);
    if (ExtractJsonNumber(json, "fontIndex", num)) cfg.fontIndex = std::clamp(static_cast<int>(num), 0, 19);
    if (ExtractJsonNumber(json, "fontSizePct", num)) cfg.fontSizePct = std::clamp(static_cast<int>(num), 75, 160);
    if (ExtractJsonNumber(json, "sizeOverride", num)) cfg.fontSizePct = std::clamp(static_cast<int>(std::round(num * 100.0)), 75, 160);

    std::string tcStr;
    if (ExtractJsonString(json, "textCaseOverride", tcStr)) {
        if (tcStr == "lowercase") cfg.textCase = 1;
        else if (tcStr == "uppercase") cfg.textCase = 2;
        else if (tcStr == "capitalize") cfg.textCase = 3;
    } else if (ExtractJsonNumber(json, "textCase", num)) {
        cfg.textCase = std::clamp(static_cast<int>(num), 0, 3);
    }

    std::string ff;
    if (ExtractJsonString(json, "fontFamily", ff) && !ff.empty()) {
        for (int i = 1; i < 20; ++i) {
            if (std::string(kFonts[i].cssFamily).find(ff) != std::string::npos) {
                cfg.fontIndex = i;
                break;
            }
        }
    }

    cfg.zaps = ExtractJsonStringArray(json, "zaps");
    if (cfg.zaps.empty()) cfg.zaps = ExtractJsonStringArray(json, "zappedSelectors");
    if (!ExtractJsonString(json, "customCss", cfg.customCss)) {
        ExtractJsonString(json, "customCSS", cfg.customCss);
    }
    if (!ExtractJsonString(json, "customJs", cfg.customJs)) {
        ExtractJsonString(json, "customJS", cfg.customJs);
    }
    return cfg;
}

// ---- Global state & worker thread ------------------------------------------

std::atomic<bool> g_enabled{false};
std::mutex g_stateMx;
std::map<std::wstring, BoostConfig> g_domainConfigs;
std::wstring g_activeDomain;
std::wstring g_activeUrl;
std::wstring g_activeTargetId;
std::wstring g_activeSocket;
std::wstring g_preferredTitle;
uint64_t g_configRevision = 1;
std::atomic<bool> g_zapModeRequested{false};
std::atomic<bool> g_zapModeActive{false};
std::atomic<bool> g_forceSync{false};
std::atomic<bool> g_paletteDirty{false};

std::thread g_worker;
std::atomic<bool> g_workerStop{false};
std::mutex g_wakeMx;
std::condition_variable g_wakeCv;

BoostConfig LoadConfigForDomain(const std::wstring& domain) {
    if (domain.empty()) return {};
    {
        std::lock_guard<std::mutex> lk(g_stateMx);
        auto it = g_domainConfigs.find(domain);
        if (it != g_domainConfigs.end()) return it->second;
    }
    BoostConfig cfg;
    std::wstring dir = BoostsDir();
    if (!dir.empty()) {
        std::wstring path = dir + L"\\" + SanitizeDomain(domain) + L".json";
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD sz = GetFileSize(h, nullptr);
            if (sz > 0 && sz < 1024 * 1024) {
                std::string data(sz, '\0');
                DWORD read = 0;
                if (ReadFile(h, data.data(), sz, &read, nullptr)) {
                    data.resize(read);
                    cfg = DeserializeBoost(data);
                }
            }
            CloseHandle(h);
        }
    }
    std::lock_guard<std::mutex> lk(g_stateMx);
    g_domainConfigs[domain] = cfg;
    return cfg;
}

void SaveConfigForDomain(const std::wstring& domain, const BoostConfig& cfg) {
    if (domain.empty()) return;
    {
        std::lock_guard<std::mutex> lk(g_stateMx);
        g_domainConfigs[domain] = cfg;
        g_configRevision++;
    }
    std::wstring dir = BoostsDir();
    if (!dir.empty()) {
        std::wstring path = dir + L"\\" + SanitizeDomain(domain) + L".json";
        if (cfg.IsEmpty()) {
            DeleteFileW(path.c_str());
        } else {
            std::string json = SerializeBoost(cfg);
            HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
                CloseHandle(h);
            }
        }
    }
    g_forceSync.store(true);
    g_wakeCv.notify_all();
}

// ---- CSS & JS generation ---------------------------------------------------

std::string BuildBoostCss(const BoostConfig& cfg) {
    std::string css;

    if (!cfg.paused) {
        // 1. Filters (contrast, brightness, saturation) + Dark/Light mode + Vibe tint
        std::string filterParts;
        if (cfg.brightness != 100) {
            char buf[48];
            sprintf_s(buf, "brightness(%.2f) ", cfg.brightness / 100.0);
            filterParts += buf;
        }
        if (cfg.saturation != 100) {
            char buf[48];
            sprintf_s(buf, "saturate(%.2f) ", cfg.saturation / 100.0);
            filterParts += buf;
        }
        if (!filterParts.empty()) {
            css += "html { filter: " + filterParts + " !important; }\n";
        }

        if (cfg.themeMode == 1) {
            css += "html { color-scheme: light !important; }\n";
        } else if (cfg.themeMode == 2) {
            css += "html { color-scheme: dark !important; }\n";
        }

        if (cfg.hasColor && cfg.dotDistance > 0.01) {
            winrt::Windows::UI::Color p{}, s{};
            PickerColors(cfg, p, s);
            char vars[512];
            sprintf_s(vars,
                ":root {\n"
                "  --arc-palette-background: rgb(%d,%d,%d);\n"
                "  --arc-palette-foregroundPrimary: rgb(%d,%d,%d);\n"
                "  --arc-palette-foregroundSecondary: rgb(%d,%d,%d);\n"
                "}\n",
                p.R, p.G, p.B, p.R, p.G, p.B, s.R, s.G, s.B);
            css += vars;
        }
    }

    // 2. Font override (preserve icon fonts and code blocks)
    if (cfg.fontIndex > 0 && cfg.fontIndex < 20 && kFonts[cfg.fontIndex].cssFamily[0]) {
        css += "*:not(i):not([class*=\"icon\"]):not([class*=\"Icon\"]):not(code):not(pre):not(kbd):not(samp) "
               "{ font-family: " + std::string(kFonts[cfg.fontIndex].cssFamily) + " !important; }\n";
    }

    // 3. Size override
    if (cfg.fontSizePct != 100) {
        css += "html { font-size: " + std::to_string(cfg.fontSizePct) + "% !important; }\n";
    }

    // 4. Text case override
    if (cfg.textCase == 1) css += "body, body * { text-transform: lowercase !important; }\n";
    else if (cfg.textCase == 2) css += "body, body * { text-transform: uppercase !important; }\n";
    else if (cfg.textCase == 3) css += "body, body * { text-transform: capitalize !important; }\n";

    // 5. Focus mode (dims sidebars/nav/footer until hovered, matching Zen Focus)
    if (cfg.focusMode) {
        css += "aside, nav, footer, [role=\"complementary\"] { opacity: 0.16 !important; transition: opacity 0.2s ease !important; }\n"
               "aside:hover, nav:hover, footer:hover, [role=\"complementary\"]:hover { opacity: 1 !important; }\n";
    }

    // 6. Zapped selectors
    if (!cfg.zaps.empty()) {
        for (size_t i = 0; i < cfg.zaps.size(); ++i) {
            if (i) css += ", ";
            css += cfg.zaps[i];
        }
        css += " { display: none !important; }\n";
    }

    // 6. Custom CSS
    if (!cfg.customCss.empty()) {
        css += cfg.customCss + "\n";
    }

    return css;
}

// Zen Browser's Oklab duotone + luminance-preserving invert engine (ported from nsZenBoostsColorFilter.cpp).
const char* kOklabEngineJs = R"JS((function(){
if (window.__dtOklabEngine) return;
const s2l = (c) => { c /= 255; return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4); };
const l2s = (c) => { c = Math.max(0, c); const v = c <= 0.0031308 ? 12.92 * c : 1.055 * Math.pow(c, 1 / 2.4) - 0.055; return Math.max(0, Math.min(255, Math.round(v * 255))); };
const toOklab = (r, g, b) => {
  const lr = s2l(r), lg = s2l(g), lb = s2l(b);
  const l = Math.cbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb);
  const m = Math.cbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb);
  const s = Math.cbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb);
  return [
    0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
    1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
    0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s
  ];
};
const rotateLab = (lab, deg) => {
  const rad = deg * Math.PI / 180, c = Math.cos(rad), s = Math.sin(rad);
  return [lab[0], lab[1] * c - lab[2] * s, lab[1] * s + lab[2] * c];
};
const invertLum = (r, g, b) => {
  const ri = 255 - r, gi = 255 - g, bi = 255 - b;
  const sum = Math.max(ri, gi, bi) + Math.min(ri, gi, bi);
  return [Math.max(18, sum - ri), Math.max(18, sum - gi), Math.max(18, sum - bi)];
};
const filterChannel = (r, g, b, acc, comp, blendFactor) => {
  const orig = toOklab(r, g, b);
  const halfW = Math.max(0.05, Math.min(0.5, 0.5 - blendFactor * 0.45));
  let t = Math.max(0, Math.min(1, (orig[0] - (0.5 - halfW)) / (2 * halfW)));
  t = t * t * (3 - 2 * t);
  const selL = acc[0] + (comp[0] - acc[0]) * t;
  const selA = acc[1] + (comp[1] - acc[1]) * t;
  const selB = acc[2] + (comp[2] - acc[2]) * t;
  const bA = orig[1] + (selA - orig[1]) * blendFactor;
  const bB = orig[2] + (selB - orig[2]) * blendFactor;
  const lumDelta = selL - orig[0];
  const fL = orig[0] + lumDelta * (blendFactor * blendFactor * 0.5);
  const rot = (lumDelta > 0 ? -1 : 1) * blendFactor * blendFactor * 0.25;
  const cR = Math.cos(rot), sR = Math.sin(rot);
  const fA = bA * cR - bB * sR, fB = bA * sR + bB * cR;
  const fl = Math.pow(fL + 0.3963377774 * fA + 0.2158037573 * fB, 3);
  const fm = Math.pow(fL - 0.1055613458 * fA - 0.0638541728 * fB, 3);
  const fs = Math.pow(fL - 0.0894841775 * fA - 1.2914855480 * fB, 3);
  return [
    l2s(4.0767416621 * fl - 3.3077115913 * fm + 0.2309699292 * fs),
    l2s(-1.2684380046 * fl + 2.6097574011 * fm - 0.3413193965 * fs),
    l2s(-0.0041960863 * fl - 0.7034186147 * fm + 1.7076147010 * fs)
  ];
};
const parseRgba = (s) => {
  if (!s || s === 'transparent') return null;
  const m = s.match(/rgba?\((\d+),\s*(\d+),\s*(\d+)(?:,\s*([\d.]+))?\)/);
  if (!m) return null;
  const a = m[4] !== undefined ? parseFloat(m[4]) : 1;
  return a <= 0.01 ? null : [+m[1], +m[2], +m[3], a];
};
const origCache = new WeakMap();
const restoreAll = () => {
  for (const el of document.querySelectorAll('*')) {
    const rec = origCache.get(el);
    if (!rec) continue;
    el.style.backgroundColor = rec.ib;
    el.style.color = rec.ic;
    el.style.borderColor = rec.ibd;
    origCache.delete(el);
  }
};
window.__dtOklabEngine = {
  opts: null,
  mo: null,
  raf: 0,
  run(opts) {
    this.opts = opts;
    if (!opts || (!opts.invert && !opts.tint)) {
      if (this.mo) { this.mo.disconnect(); this.mo = null; }
      restoreAll();
      return;
    }
    const acc = opts.tint ? toOklab(opts.r, opts.g, opts.b) : null;
    const comp = acc ? rotateLab(acc, opts.delta || 0) : null;
    const bf = opts.contrast || 0.75;
    const xform = (c) => {
      let r = c[0], g = c[1], b = c[2];
      if (opts.invert) [r, g, b] = invertLum(r, g, b);
      if (acc) [r, g, b] = filterChannel(r, g, b, acc, comp, bf);
      return c[3] < 0.99 ? `rgba(${r},${g},${b},${c[3]})` : `rgb(${r},${g},${b})`;
    };
    const processEl = (el) => {
      if (!el || el.id === '__diatweaks_zap_host') return;
      let rec = origCache.get(el);
      if (!rec) {
        const cs = getComputedStyle(el);
        rec = {
          bg: parseRgba(cs.backgroundColor),
          fg: parseRgba(cs.color),
          bd: parseRgba(cs.borderTopColor),
          ib: el.style.backgroundColor,
          ic: el.style.color,
          ibd: el.style.borderColor
        };
        origCache.set(el, rec);
      }
      if (rec.bg) el.style.setProperty('background-color', xform(rec.bg), 'important');
      if (rec.fg) el.style.setProperty('color', xform(rec.fg), 'important');
      if (rec.bd) el.style.setProperty('border-color', xform(rec.bd), 'important');
    };
    processEl(document.documentElement);
    processEl(document.body);
    let n = 0;
    for (const el of document.querySelectorAll('body *')) {
      processEl(el);
      if (++n > 2500) break;
    }
    if (!this.mo && document.body) {
      this.mo = new MutationObserver(() => {
        if (this.raf) return;
        this.raf = requestAnimationFrame(() => {
          this.raf = 0;
          if (this.opts) this.run(this.opts);
        });
      });
      this.mo.observe(document.body, { childList: true, subtree: true });
    }
  }
};
})();)JS";

std::string BuildApplyScript(const BoostConfig& cfg, bool includeJs) {
    std::string css = BuildBoostCss(cfg);
    std::string js = "(function(){\n";
    if (css.empty()) {
        js += "var s=document.getElementById('diatweaks-boost-style'); if(s) s.remove();\n";
    } else {
        js += "var css=\"" + JsonEscape(css) + "\";\n"
              "var apply=function(){\n"
              "  var root=document.head||document.documentElement;\n"
              "  if(!root) return false;\n"
              "  var s=document.getElementById('diatweaks-boost-style');\n"
              "  if(!s){ s=document.createElement('style'); s.id='diatweaks-boost-style'; root.appendChild(s); }\n"
              "  if(s.textContent!==css) s.textContent=css;\n"
              "  return true;\n"
              "};\n"
              "if(!apply()) document.addEventListener('DOMContentLoaded', apply, {once:true});\n";
    }

    bool doColorFilter = !cfg.paused && (cfg.themeMode == 2 || (cfg.hasColor && cfg.dotDistance > 0.01));
    if (doColorFilter) {
        winrt::Windows::UI::Color p{}, s{};
        PickerColors(cfg, p, s);
        char opts[256];
        sprintf_s(opts,
            "{invert:%s,tint:%s,r:%d,g:%d,b:%d,delta:%.2f,contrast:%.2f}",
            (cfg.themeMode == 2) ? "true" : "false",
            (cfg.hasColor && cfg.dotDistance > 0.01) ? "true" : "false",
            p.R, p.G, p.B, cfg.secondaryAngleDelta, cfg.contrast / 100.0);
        js += std::string(kOklabEngineJs) + "\n"
              "var runColor=function(){ if(window.__dtOklabEngine) window.__dtOklabEngine.run(" + opts + "); };\n"
              "if(document.body) runColor(); else document.addEventListener('DOMContentLoaded', runColor, {once:true});\n";
    } else {
        js += "if(window.__dtOklabEngine) window.__dtOklabEngine.run(null);\n";
    }

    if (includeJs && !cfg.customJs.empty()) {
        js += "if(!window.__diaTweaksBoostJsRan){ window.__diaTweaksBoostJsRan=true;\n"
              "  try{ " + cfg.customJs + " }catch(e){ console.error('[DiaTweaks Boost]', e); }\n"
              "}\n";
    }
    js += "})();";
    return js;
}

// Self-contained Shadow-DOM Arc Zap overlay & popover matching Arc's exact Zap UI.
const char* kZapScript = R"JS((function(){
if (window.__diaTweaksZapActive) return 'already';
window.__diaTweaksZapActive = true;
window.__diaTweaksZapQueue = window.__diaTweaksZapQueue || [];
window.__diaTweaksUnzapQueue = window.__diaTweaksUnzapQueue || [];
const zappedList = Array.isArray(window.__dtZapEntries) ? [...window.__dtZapEntries] : [];

const host = document.createElement('div');
host.id = '__diatweaks_zap_host';
host.style.cssText = 'position:fixed;inset:0;pointer-events:none;z-index:2147483647;';
(document.documentElement || document.body).appendChild(host);
const shadow = host.attachShadow({ mode: 'closed' });

const style = document.createElement('style');
style.textContent = `
  .hl {
    position: fixed;
    pointer-events: none;
    background: rgba(255, 214, 10, 0.32);
    border: 2px solid #FFD60A;
    border-radius: 4px;
    box-sizing: border-box;
    transition: all 60ms ease-out;
  }
  .hl-related {
    position: fixed;
    pointer-events: none;
    background: rgba(255, 159, 10, 0.25);
    border: 2px dashed #FF9F0A;
    border-radius: 4px;
    box-sizing: border-box;
  }
  .pop {
    position: fixed;
    pointer-events: auto;
    background: rgba(252, 252, 254, 0.96);
    backdrop-filter: blur(18px);
    border: 1px solid rgba(0, 0, 0, 0.10);
    border-radius: 14px;
    box-shadow: 0 12px 34px rgba(0, 0, 0, 0.24), 0 2px 8px rgba(0, 0, 0, 0.10);
    font-family: 'Segoe UI Variable', 'Segoe UI', system-ui, sans-serif;
    overflow: hidden;
    user-select: none;
    min-width: 350px;
    max-width: 480px;
    display: none;
  }
  .row {
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 8px;
  }
  .btn-zap {
    background: linear-gradient(180deg, #FF3B30 0%, #E02418 100%);
    color: #fff;
    border: none;
    border-radius: 9px;
    padding: 8px 14px;
    font-size: 13px;
    font-weight: 600;
    cursor: pointer;
    box-shadow: 0 1px 2px rgba(0,0,0,0.16);
    white-space: nowrap;
  }
  .btn-zap:hover { filter: brightness(1.06); }
  .btn-rel {
    position: relative;
    flex: 1;
    height: 33px;
    border-radius: 9px;
    background: #8E8E93;
    overflow: hidden;
    cursor: ew-resize;
    display: flex;
    align-items: center;
    justify-content: center;
    border: none;
    padding: 0 12px;
    box-shadow: 0 1px 2px rgba(0,0,0,0.14);
  }
  .btn-rel-fill {
    position: absolute;
    left: 0; top: 0; bottom: 0;
    width: 50%;
    background: linear-gradient(180deg, #FFA91B 0%, #F58A07 100%);
    pointer-events: none;
    transition: width 60ms linear;
  }
  .btn-rel-lbl {
    position: relative;
    z-index: 1;
    color: #fff;
    font-size: 13px;
    font-weight: 600;
    white-space: nowrap;
    pointer-events: none;
  }
  .btn-cancel {
    background: linear-gradient(180deg, #6E6E73 0%, #525257 100%);
    color: #fff;
    border: none;
    border-radius: 9px;
    padding: 8px 14px;
    font-size: 13px;
    font-weight: 600;
    cursor: pointer;
    box-shadow: 0 1px 2px rgba(0,0,0,0.14);
    white-space: nowrap;
  }
  .btn-cancel:hover { filter: brightness(1.08); }
    .selbar {
    background: rgba(242, 242, 247, 0.95);
    border-top: 1px solid rgba(0,0,0,0.06);
    padding: 6px 11px;
    font-size: 11px;
    color: #6E6E73;
    font-family: 'Cascadia Code', Consolas, monospace;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .zbar {
    position: fixed;
    left: 50%;
    bottom: 20px;
    transform: translateX(-50%);
    pointer-events: auto;
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 7px 10px;
    background: rgba(252, 252, 254, 0.95);
    backdrop-filter: blur(18px);
    border: 1px solid rgba(0,0,0,0.10);
    border-radius: 14px;
    box-shadow: 0 10px 28px rgba(0,0,0,0.22);
    font-family: 'Segoe UI Variable', 'Segoe UI', system-ui, sans-serif;
    user-select: none;
  }
  .zbar-list {
    display: flex;
    align-items: center;
    gap: 5px;
    flex-wrap: wrap;
    max-width: 420px;
  }
  .zbar-pill {
    min-width: 24px;
    height: 24px;
    padding: 0 7px;
    border: none;
    border-radius: 7px;
    background: #EBEBF0;
    color: #1C1C1E;
    font-size: 12px;
    font-weight: 600;
    cursor: pointer;
  }
  .zbar-pill:hover {
    background: #FF3B30;
    color: #fff;
  }
  .zbar-hint {
    font-size: 12px;
    color: #6E6E73;
    padding: 0 4px;
  }
  .zbar-done {
    background: #1C1C1E;
    color: #fff;
    border: none;
    border-radius: 8px;
    padding: 6px 12px;
    font-size: 12px;
    font-weight: 600;
    cursor: pointer;
  }
`;
shadow.appendChild(style);

const hl = document.createElement('div');
hl.className = 'hl';
hl.style.display = 'none';
shadow.appendChild(hl);

const relContainer = document.createElement('div');
shadow.appendChild(relContainer);

const pop = document.createElement('div');
pop.className = 'pop';
pop.innerHTML = `
  <div class="row">
    <button class="btn-zap" id="zThis">Zap this</button>
    <div class="btn-rel" id="zRel" title="Click or drag to broaden related elements">
      <div class="btn-rel-fill" id="zRelFill"></div>
      <span class="btn-rel-lbl" id="zRelLbl">Zap all related elements</span>
    </div>
    <button class="btn-cancel" id="zCancel">Cancel</button>
  </div>
  <div class="selbar" id="zSel"></div>
`;
shadow.appendChild(pop);

const zThis = shadow.getElementById('zThis');
const zRel = shadow.getElementById('zRel');
const zRelFill = shadow.getElementById('zRelFill');
const zRelLbl = shadow.getElementById('zRelLbl');
const zCancel = shadow.getElementById('zCancel');
const zSel = shadow.getElementById('zSel');

const zbar = document.createElement('div');
zbar.className = 'zbar';
const zbarList = document.createElement('div');
zbarList.className = 'zbar-list';
const zbarDone = document.createElement('button');
zbarDone.className = 'zbar-done';
zbarDone.textContent = 'Done';
zbar.appendChild(zbarList);
zbar.appendChild(zbarDone);
shadow.appendChild(zbar);

function renderZapBar() {
  zbarList.innerHTML = '';
  zappedList.forEach((sel, idx) => {
    const b = document.createElement('button');
    b.className = 'zbar-pill';
    b.textContent = String(idx + 1);
    b.title = 'Click to un-zap: ' + sel;
    b.addEventListener('mouseenter', () => { b.textContent = '\u00D7'; });
    b.addEventListener('mouseleave', () => { b.textContent = String(idx + 1); });
    b.addEventListener('click', (e) => {
      e.stopPropagation();
      zappedList.splice(idx, 1);
      window.__diaTweaksUnzapQueue.push(sel);
      renderZapBar();
    });
    zbarList.appendChild(b);
  });
  const hint = document.createElement('span');
  hint.className = 'zbar-hint';
  hint.textContent = zappedList.length ? 'Click a number to un-zap' : 'Click any element to zap';
  zbarList.appendChild(hint);
}
zbarDone.addEventListener('click', (e) => { e.stopPropagation(); cleanup(); });
renderZapBar();

let lockedEl = null;
let hoverEl = null;
let relLevel = 0.5;
let draggingRel = false;

function escIdent(s) {
  return (window.CSS && CSS.escape) ? CSS.escape(s) : s.replace(/[^a-zA-Z0-9_-]/g, '\\$&');
}

function uniqueSelector(el) {
  if (!el || el.nodeType !== 1) return '';
  if (el.id) return '#' + escIdent(el.id);
  const parts = [];
  let cur = el;
  while (cur && cur.nodeType === 1 && cur !== document.documentElement) {
    let part = cur.tagName.toLowerCase();
    const cls = Array.from(cur.classList || []).filter(c => c && !c.startsWith('__')).slice(0, 2);
    if (cls.length) part += '.' + cls.map(escIdent).join('.');
    const parent = cur.parentElement;
    if (parent) {
      const sibs = Array.from(parent.children).filter(c => c.tagName === cur.tagName);
      if (sibs.length > 1) part += ':nth-of-type(' + (sibs.indexOf(cur) + 1) + ')';
    }
    parts.unshift(part);
    cur = parent;
    if (cur && cur.id) { parts.unshift('#' + escIdent(cur.id)); break; }
    if (parts.length >= 4) break;
  }
  return parts.join(' > ');
}

function relatedSelector(el, level) {
  if (!el || el.nodeType !== 1) return '';
  const cls = Array.from(el.classList || []).filter(c => c && !c.startsWith('__'));
  if (level < 0.35) {
    return uniqueSelector(el);
  } else if (level < 0.72) {
    if (cls.length) return el.tagName.toLowerCase() + '.' + cls.slice(0, 2).map(escIdent).join('.');
    if (el.parentElement) return uniqueSelector(el.parentElement) + ' > ' + el.tagName.toLowerCase();
    return el.tagName.toLowerCase();
  } else {
    if (cls.length) return '.' + escIdent(cls[0]);
    if (el.parentElement) {
      const pCls = Array.from(el.parentElement.classList || []).filter(c => c && !c.startsWith('__'));
      if (pCls.length) return '.' + escIdent(pCls[0]) + ' > ' + el.tagName.toLowerCase();
    }
    return el.tagName.toLowerCase();
  }
}

function breadcrumbText(sel) {
  return '\u25B8  ' + sel.replace(/\s*>\s*/g, ' ');
}

function updateBox(el) {
  if (!el) { hl.style.display = 'none'; return; }
  const r = el.getBoundingClientRect();
  hl.style.display = 'block';
  hl.style.left = r.left + 'px';
  hl.style.top = r.top + 'px';
  hl.style.width = Math.max(4, r.width) + 'px';
  hl.style.height = Math.max(4, r.height) + 'px';
}

function showRelatedBoxes(sel) {
  relContainer.innerHTML = '';
  if (!sel) return;
  try {
    const matches = document.querySelectorAll(sel);
    zRelLbl.textContent = 'Zap all related elements (' + matches.length + ')';
    let count = 0;
    for (const m of matches) {
      if (m === host || host.contains(m)) continue;
      const r = m.getBoundingClientRect();
      if (r.width < 1 || r.height < 1) continue;
      const d = document.createElement('div');
      d.className = 'hl-related';
      d.style.left = r.left + 'px';
      d.style.top = r.top + 'px';
      d.style.width = r.width + 'px';
      d.style.height = r.height + 'px';
      relContainer.appendChild(d);
      if (++count >= 60) break;
    }
  } catch (e) {}
}

function commitZap(sel) {
  if (!sel) return;
  window.__diaTweaksZapQueue.push(sel);
  if (!zappedList.includes(sel)) zappedList.push(sel);
  renderZapBar();
  let s = document.getElementById('diatweaks-boost-style');
  if (!s) {
    s = document.createElement('style');
    s.id = 'diatweaks-boost-style';
    (document.head || document.documentElement).appendChild(s);
  }
  s.textContent += '\n' + sel + ' { display: none !important; }\n';
  unlockTarget();
}

function unlockTarget() {
  lockedEl = null;
  pop.style.display = 'none';
  relContainer.innerHTML = '';
  zRelLbl.textContent = 'Zap all related elements';
}

function cleanup() {
  window.__diaTweaksZapActive = false;
  document.removeEventListener('mousemove', onMove, true);
  document.removeEventListener('click', onClick, true);
  document.removeEventListener('keydown', onKey, true);
  host.remove();
}

function onMove(e) {
  if (lockedEl) return;
  const el = document.elementFromPoint(e.clientX, e.clientY);
  if (!el || el === host || el === document.documentElement || el === document.body) {
    hoverEl = null;
    updateBox(null);
    return;
  }
  hoverEl = el;
  updateBox(el);
}

function onClick(e) {
  if (e.composedPath().includes(host)) return;
  e.preventDefault();
  e.stopPropagation();
  const el = document.elementFromPoint(e.clientX, e.clientY);
  if (!el || el === host || el === document.documentElement || el === document.body) return;
  lockedEl = el;
  updateBox(el);
  const sel = uniqueSelector(el);
  zSel.textContent = breadcrumbText(sel);
  relLevel = 0.5;
  zRelFill.style.width = '50%';
  showRelatedBoxes(relatedSelector(el, relLevel));

  const r = el.getBoundingClientRect();
  pop.style.display = 'block';
  const pw = pop.offsetWidth || 380;
  const ph = pop.offsetHeight || 80;
  let left = Math.max(12, Math.min(window.innerWidth - pw - 12, r.left));
  let top = (r.bottom + 10 + ph <= window.innerHeight) ? (r.bottom + 10) : Math.max(12, r.top - ph - 10);
  pop.style.left = left + 'px';
  pop.style.top = top + 'px';
}

function onKey(e) {
  if (e.key === 'Escape') {
    if (lockedEl) unlockTarget();
    else cleanup();
  }
}

zThis.addEventListener('click', (e) => {
  e.stopPropagation();
  if (lockedEl) commitZap(uniqueSelector(lockedEl));
});

zRel.addEventListener('mousedown', (e) => {
  e.stopPropagation();
  draggingRel = true;
  const rect = zRel.getBoundingClientRect();
  relLevel = Math.max(0.1, Math.min(1, (e.clientX - rect.left) / rect.width));
  zRelFill.style.width = Math.round(relLevel * 100) + '%';
  if (lockedEl) {
    const sel = relatedSelector(lockedEl, relLevel);
    zSel.textContent = breadcrumbText(sel);
    showRelatedBoxes(sel);
  }
});
window.addEventListener('mousemove', (e) => {
  if (!draggingRel || !lockedEl) return;
  const rect = zRel.getBoundingClientRect();
  relLevel = Math.max(0.1, Math.min(1, (e.clientX - rect.left) / rect.width));
  zRelFill.style.width = Math.round(relLevel * 100) + '%';
  const sel = relatedSelector(lockedEl, relLevel);
  zSel.textContent = breadcrumbText(sel);
  showRelatedBoxes(sel);
});
window.addEventListener('mouseup', () => {
  if (!draggingRel) return;
  draggingRel = false;
});
zRel.addEventListener('click', (e) => {
  e.stopPropagation();
  if (!lockedEl) return;
  const rect = zRel.getBoundingClientRect();
  const ratio = (e.clientX - rect.left) / rect.width;
  if (ratio <= Math.max(0.5, relLevel)) {
    commitZap(relatedSelector(lockedEl, relLevel));
  }
});

zCancel.addEventListener('click', (e) => {
  e.stopPropagation();
  cleanup();
});

document.addEventListener('mousemove', onMove, true);
document.addEventListener('click', onClick, true);
document.addEventListener('keydown', onKey, true);
return 'started';
})();)JS";

// ---- Background CDP sync thread --------------------------------------------

std::map<std::wstring, uint64_t> g_injectedTargets;

void SyncPageWithBoost(int port, const std::wstring& socket, const std::wstring& targetId,
                       const std::wstring& domain, uint64_t rev) {
    BoostConfig cfg = LoadConfigForDomain(domain);
    std::string script = BuildApplyScript(cfg, true);
    std::string evalParams = "{\"expression\":\"" + JsonEscape(script) + "\"}";
    Cdp::SendToPage(port, socket, targetId, "Runtime.evaluate", evalParams);

    auto it = g_injectedTargets.find(targetId);
    if (it == g_injectedTargets.end() || it->second != rev) {
        if (!cfg.IsEmpty()) {
            Cdp::SendToPage(port, socket, targetId, "Page.enable", "{}");
            std::string docScript = BuildApplyScript(cfg, true);
            std::string addParams = "{\"source\":\"" + JsonEscape(docScript) + "\"}";
            Cdp::SendToPage(port, socket, targetId, "Page.addScriptToEvaluateOnNewDocument", addParams);
        }
        g_injectedTargets[targetId] = rev;
    }
}

void WorkerLoop() {
    while (!g_workerStop.load()) {
        bool enabled = g_enabled.load();
        bool zapReq = g_zapModeRequested.exchange(false);
        bool force = g_forceSync.exchange(false);

        if (enabled) {
            std::wstring prefTitle;
            {
                std::lock_guard<std::mutex> lk(g_stateMx);
                prefTitle = g_preferredTitle;
            }
            std::wstring url, targetId, socket, domain;
            std::vector<Cdp::Target> targets;
            if (Cdp::ListTargets(kDevToolsPort, targets)) {
                if (Cdp::FocusedPageUrl(kDevToolsPort, prefTitle, url, targetId) && !url.empty()) {
                    domain = DomainOfUrl(url);
                }
                if (targetId.empty() || domain.empty()) {
                    for (const auto& t : targets) {
                        if (t.type != L"page") continue;
                        std::wstring td = DomainOfUrl(t.url);
                        if (!td.empty()) {
                            targetId = t.id;
                            url = t.url;
                            domain = td;
                            socket = t.websocketDebuggerUrl;
                            break;
                        }
                    }
                } else {
                    for (const auto& t : targets) {
                        if (t.id == targetId) {
                            socket = t.websocketDebuggerUrl;
                            break;
                        }
                    }
                }
            }

            uint64_t rev = 0;
            bool targetChanged = false;
            {
                std::lock_guard<std::mutex> lk(g_stateMx);
                if (targetId != g_activeTargetId || domain != g_activeDomain || url != g_activeUrl) {
                    targetChanged = true;
                }
                g_activeUrl = url;
                g_activeTargetId = targetId;
                g_activeSocket = socket;
                g_activeDomain = domain;
                rev = g_configRevision;
            }

            if (!targetId.empty() && !socket.empty() && !domain.empty()) {
                if (targetChanged || force) {
                    SyncPageWithBoost(kDevToolsPort, socket, targetId, domain, rev);
                    g_paletteDirty.store(true);
                }

                if (zapReq) {
                    BoostConfig cfg = LoadConfigForDomain(domain);
                    std::string seed = "window.__dtZapEntries=[";
                    for (size_t i = 0; i < cfg.zaps.size(); ++i) {
                        if (i) seed += ",";
                        seed += "\"" + JsonEscape(cfg.zaps[i]) + "\"";
                    }
                    seed += "];\n";
                    std::string evalParams = "{\"expression\":\"" + JsonEscape(seed + kZapScript) + "\",\"returnByValue\":true}";
                    Cdp::SendToPage(kDevToolsPort, socket, targetId, "Runtime.evaluate", evalParams);
                    g_zapModeActive.store(true);
                }

                if (g_zapModeActive.load()) {
                    std::string pollExpr =
                        "(function(){var q=window.__diaTweaksZapQueue||[];"
                        "var u=window.__diaTweaksUnzapQueue||[];"
                        "window.__diaTweaksZapQueue=[];window.__diaTweaksUnzapQueue=[];"
                        "return JSON.stringify({active:!!window.__diaTweaksZapActive,q:q,u:u});})()";
                    std::string res = Cdp::SendToPage(
                        kDevToolsPort, socket, targetId, "Runtime.evaluate",
                        "{\"expression\":\"" + JsonEscape(pollExpr) + "\",\"returnByValue\":true}");
                    std::string val;
                    if (ExtractJsonString(res, "value", val)) {
                        bool active = false;
                        ExtractJsonBool(val, "active", active);
                        g_zapModeActive.store(active);
                        auto newZaps = ExtractJsonStringArray(val, "q");
                        auto remZaps = ExtractJsonStringArray(val, "u");
                        if (!newZaps.empty() || !remZaps.empty()) {
                            BoostConfig cfg = LoadConfigForDomain(domain);
                            for (const auto& z : newZaps) {
                                if (std::find(cfg.zaps.begin(), cfg.zaps.end(), z) == cfg.zaps.end()) {
                                    cfg.zaps.push_back(z);
                                }
                            }
                            for (const auto& u : remZaps) {
                                cfg.zaps.erase(std::remove(cfg.zaps.begin(), cfg.zaps.end(), u), cfg.zaps.end());
                            }
                            SaveConfigForDomain(domain, cfg);
                            g_paletteDirty.store(true);
                        }
                    }
                }
            }
        }

        std::unique_lock<std::mutex> lk(g_wakeMx);
        g_wakeCv.wait_for(lk, std::chrono::milliseconds(g_zapModeActive.load() ? 200 : 750));
    }
}

void EnsureWorkerStarted() {
    if (!g_worker.joinable()) {
        g_workerStop.store(false);
        g_worker = std::thread(WorkerLoop);
    }
}

// ---- XAML UI: Address bar button & Floating Arc Boosts Palette -------------

struct PaletteWidgets {
    muxc_primitives::Popup popup{nullptr};
    winrt::weak_ref<muxc::Border> rootCard;
    winrt::weak_ref<muxc::TextBlock> vibesLabel;
    winrt::weak_ref<muxc::Canvas> pickerCanvas;
    winrt::weak_ref<muxsh::Ellipse> primaryDot;
    winrt::weak_ref<muxsh::Ellipse> secondaryDot;
    winrt::weak_ref<muxsh::Ellipse> orbitCircle;
    winrt::weak_ref<muxc::Button> modeBtn;
    winrt::weak_ref<muxc::Button> slidersBtn;
    winrt::weak_ref<muxc::Button> pauseBtn;
    winrt::weak_ref<muxc::StackPanel> slidersDrawer;
    winrt::weak_ref<muxc::Slider> contrastSlider;
    winrt::weak_ref<muxc::Slider> brightnessSlider;
    winrt::weak_ref<muxc::Slider> saturationSlider;
    winrt::weak_ref<muxc::TextBlock> contrastVal;
    winrt::weak_ref<muxc::TextBlock> brightnessVal;
    winrt::weak_ref<muxc::TextBlock> saturationVal;
    std::vector<winrt::weak_ref<muxc::Border>> fontHighlights;
    winrt::weak_ref<muxc::TextBlock> sizeLabel;
    winrt::weak_ref<muxc::Button> caseBtn;
    winrt::weak_ref<muxc::TextBlock> caseLabel;
    winrt::weak_ref<muxc::TextBlock> zapCount;
    winrt::weak_ref<muxc::Button> focusBtn;
    winrt::weak_ref<muxc::TextBlock> focusLabel;
    winrt::weak_ref<muxc::TextBox> renameBox;
    winrt::weak_ref<muxc::Button> vibesBtn;
    winrt::weak_ref<muxc::StackPanel> mainView;
    winrt::weak_ref<muxc::StackPanel> codeView;
    winrt::weak_ref<muxc::StackPanel> shareView;
    winrt::weak_ref<muxc::TextBlock> shareSummary;
    winrt::weak_ref<muxc::TextBlock> shareStatus;
    winrt::weak_ref<muxc::TextBox> cssBox;
    winrt::weak_ref<muxc::TextBox> jsBox;
    winrt::weak_ref<muxc::TextBlock> shareLabel;
    bool slidersOpen = false;
    bool codeOpen = false;
    bool shareOpen = false;
    bool renaming = false;
    bool draggingPicker = false;
    bool draggingSecondary = false;
    bool isDark = false;
};

thread_local PaletteWidgets t_pal;

void WriteClipboardText(const std::wstring& w) {
    if (OpenClipboard(nullptr)) {
        EmptyClipboard();
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
        if (hg) {
            void* p = GlobalLock(hg);
            if (p) {
                memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(hg);
                SetClipboardData(CF_UNICODETEXT, hg);
            }
        }
        CloseClipboard();
    }
}

std::string ReadClipboardText() {
    std::string out;
    if (OpenClipboard(nullptr)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h))) {
                out = Narrow(p);
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
    }
    return out;
}

bool PickSaveBoostFile(const std::wstring& defaultName, std::wstring& outPath) {
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg))) || !dlg) return false;
    COMDLG_FILTERSPEC spec[] = {{L"Boost JSON (*.json)", L"*.json"}};
    dlg->SetFileTypes(1, spec);
    dlg->SetDefaultExtension(L"json");
    dlg->SetFileName(defaultName.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(GetForegroundWindow()))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR psz = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                outPath = psz;
                CoTaskMemFree(psz);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

bool PickOpenBoostFile(std::wstring& outPath) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg))) || !dlg) return false;
    COMDLG_FILTERSPEC spec[] = {
        {L"Boosts & Styles (*.json;*.css)", L"*.json;*.css"},
        {L"All Files (*.*)", L"*.*"}
    };
    dlg->SetFileTypes(2, spec);
    bool ok = false;
    if (SUCCEEDED(dlg->Show(GetForegroundWindow()))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR psz = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                outPath = psz;
                CoTaskMemFree(psz);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

muxm::SolidColorBrush BrushRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return muxm::SolidColorBrush(winrt::Windows::UI::Color{a, r, g, b});
}

// Generates Zen Browser's circular HSL color selector wheel -> WriteableBitmap.
muxm_imaging::WriteableBitmap CreateVibesPickerBitmap(int w, int h, bool isDark) {
    muxm_imaging::WriteableBitmap bmp(w, h);
    auto buf = bmp.PixelBuffer();
    uint8_t* dst = buf.data();
    if (!dst) return bmp;

    const double cx = (w - 1) * 0.5;
    const double cy = (h - 1) * 0.5;
    const double maxR = std::min(w, h) * 0.5 - 4.0;
    constexpr double kTwoPi = 6.283185307179586;

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            double dx = x - cx;
            double dy = y - cy;
            double rDist = std::sqrt(dx * dx + dy * dy);
            uint8_t r = 0, g = 0, b = 0, a = 0;

            if (rDist <= maxR + 1.5) {
                double norm = std::clamp(rDist / maxR, 0.0, 1.0);
                double angle = std::atan2(dy, dx);
                if (angle < 0.0) angle += kTwoPi;
                double hue = angle / kTwoPi;
                // Zen's wheel: neutral center (white in light mode, deep charcoal in dark mode)
                // smoothly transitioning to saturated rainbow at the outer rim.
                double light = isDark ? (0.16 + 0.39 * norm) : (0.98 - 0.43 * norm);
                HslToRgb(hue, norm, light, r, g, b);

                if (rDist > maxR - 0.5) {
                    double t = std::clamp((maxR + 1.5 - rDist) / 2.0, 0.0, 1.0);
                    a = static_cast<uint8_t>(std::round(t * 255.0));
                } else {
                    a = 255;
                }
            }

            size_t idx = static_cast<size_t>((y * w + x) * 4);
            dst[idx + 0] = static_cast<uint8_t>((b * a) / 255);
            dst[idx + 1] = static_cast<uint8_t>((g * a) / 255);
            dst[idx + 2] = static_cast<uint8_t>((r * a) / 255);
            dst[idx + 3] = a;
        }
    }
    bmp.Invalidate();
    return bmp;
}

std::wstring ActiveDomainCopy() {
    std::lock_guard<std::mutex> lk(g_stateMx);
    return g_activeDomain;
}

void RefreshPaletteControls() {
    auto popup = t_pal.popup;
    if (!popup || !popup.IsOpen()) return;
    std::wstring domain = ActiveDomainCopy();
    BoostConfig cfg = LoadConfigForDomain(domain);

    if (auto lbl = t_pal.vibesLabel.get()) {
        std::wstring title = cfg.boostName.empty() ? L"Boost" : Widen(cfg.boostName);
        if (title == L"Boost" && !domain.empty()) title = domain;
        if (title.size() > 18) title = title.substr(0, 17) + L"\u2026";
        lbl.Text(title);
    }
    if (auto vb = t_pal.vibesBtn.get()) vb.Visibility(t_pal.renaming ? mux::Visibility::Collapsed : mux::Visibility::Visible);
    if (auto rb = t_pal.renameBox.get()) rb.Visibility(t_pal.renaming ? mux::Visibility::Visible : mux::Visibility::Collapsed);

    // Update polar dual color dots + orbit circle on the 2D picker (matching ZenBoostsEditor)
    if (auto pDot = t_pal.primaryDot.get()) {
        if (auto sDot = t_pal.secondaryDot.get()) {
            winrt::Windows::UI::Color p{}, s{};
            PickerColors(cfg, p, s);
            pDot.Fill(muxm::SolidColorBrush(p));
            sDot.Fill(muxm::SolidColorBrush(s));

            constexpr double kCenterX = 90.0;
            constexpr double kCenterY = 90.0;
            constexpr double kMaxR = 82.0;
            double r = std::clamp(cfg.dotDistance, 0.0, 1.0) * kMaxR;
            double rad1 = cfg.dotAngleDeg * 3.14159265 / 180.0;
            double rad2 = (cfg.dotAngleDeg + cfg.secondaryAngleDelta) * 3.14159265 / 180.0;

            double px = kCenterX + std::cos(rad1) * r;
            double py = kCenterY + std::sin(rad1) * r;
            double sx = kCenterX + std::cos(rad2) * r;
            double sy = kCenterY + std::sin(rad2) * r;

            muxc::Canvas::SetLeft(pDot, px - 13.0);
            muxc::Canvas::SetTop(pDot, py - 13.0);
            muxc::Canvas::SetLeft(sDot, sx - 9.0);
            muxc::Canvas::SetTop(sDot, sy - 9.0);
            sDot.Visibility(cfg.dotDistance > 0.04 ? mux::Visibility::Visible : mux::Visibility::Collapsed);

            if (auto orb = t_pal.orbitCircle.get()) {
                orb.Width(r * 2.0);
                orb.Height(r * 2.0);
                orb.Fill(BrushRgb(p.R, p.G, p.B, 34));
                muxc::Canvas::SetLeft(orb, kCenterX - r);
                muxc::Canvas::SetTop(orb, kCenterY - r);
                orb.Visibility(cfg.dotDistance > 0.04 ? mux::Visibility::Visible : mux::Visibility::Collapsed);
            }
        }
    }

    auto styleModeBtn = [](const winrt::weak_ref<muxc::Button>& wb, bool active) {
        if (auto b = wb.get()) {
            if (t_pal.isDark) {
                b.Background(active ? BrushRgb(204, 204, 204) : BrushRgb(38, 38, 38));
                b.Foreground(active ? BrushRgb(28, 28, 30) : BrushRgb(243, 243, 243));
            } else {
                b.Background(active ? BrushRgb(58, 58, 58) : BrushRgb(235, 235, 237));
                b.Foreground(active ? BrushRgb(252, 252, 254) : BrushRgb(58, 58, 59));
            }
        }
    };
    styleModeBtn(t_pal.modeBtn, cfg.themeMode != 0);
    styleModeBtn(t_pal.slidersBtn, t_pal.slidersOpen);
    styleModeBtn(t_pal.pauseBtn, cfg.paused);

    if (auto dr = t_pal.slidersDrawer.get()) {
        dr.Visibility(t_pal.slidersOpen ? mux::Visibility::Visible : mux::Visibility::Collapsed);
    }
    if (auto s = t_pal.contrastSlider.get()) s.Value(cfg.contrast);
    if (auto s = t_pal.brightnessSlider.get()) s.Value(cfg.brightness);
    if (auto s = t_pal.saturationSlider.get()) s.Value(cfg.saturation);
    if (auto v = t_pal.contrastVal.get()) v.Text(std::to_wstring(cfg.contrast) + L"%");
    if (auto v = t_pal.brightnessVal.get()) v.Text(std::to_wstring(cfg.brightness) + L"%");
    if (auto v = t_pal.saturationVal.get()) v.Text(std::to_wstring(cfg.saturation) + L"%");

    for (size_t i = 0; i < t_pal.fontHighlights.size(); ++i) {
        if (auto bg = t_pal.fontHighlights[i].get()) {
            bg.Background(static_cast<int>(i) == cfg.fontIndex
                ? (t_pal.isDark ? BrushRgb(68, 68, 72) : BrushRgb(209, 209, 214))
                : BrushRgb(0, 0, 0, 0));
        }
    }

    if (auto sz = t_pal.sizeLabel.get()) {
        sz.Text(cfg.fontSizePct == 100 ? L"Size" : std::to_wstring(cfg.fontSizePct) + L"%");
    }

    if (auto cb = t_pal.caseBtn.get()) {
        if (auto cl = t_pal.caseLabel.get()) {
            bool active = (cfg.textCase != 0);
            cb.Background(active ? BrushRgb(255, 69, 0) : (t_pal.isDark ? BrushRgb(38, 38, 38) : BrushRgb(235, 235, 237)));
            cl.Foreground(active ? BrushRgb(255, 255, 255) : (t_pal.isDark ? BrushRgb(243, 243, 243) : BrushRgb(58, 58, 59)));
            if (cfg.textCase == 1) cl.Text(L"aa");
            else if (cfg.textCase == 2) cl.Text(L"AA");
            else cl.Text(L"Aa");
        }
    }

    if (auto zc = t_pal.zapCount.get()) {
        zc.Text(std::to_wstring(cfg.zaps.size()));
    }

    if (auto fb = t_pal.focusBtn.get()) {
        if (auto fl = t_pal.focusLabel.get()) {
            if (cfg.focusMode) {
                fb.Background(t_pal.isDark ? BrushRgb(204, 204, 204) : BrushRgb(58, 58, 58));
                fl.Foreground(t_pal.isDark ? BrushRgb(28, 28, 30) : BrushRgb(252, 252, 254));
            } else {
                fb.Background(t_pal.isDark ? BrushRgb(38, 38, 38) : BrushRgb(235, 235, 237));
                fl.Foreground(t_pal.isDark ? BrushRgb(243, 243, 243) : BrushRgb(58, 58, 59));
            }
        }
    }

    if (auto ss = t_pal.shareSummary.get()) {
        std::wstring sum = (domain.empty() ? L"No site" : domain) + L"\n";
        sum += L"Colors: " + std::wstring((cfg.hasColor && cfg.dotDistance > 0.01) ? L"Custom" : L"Default");
        sum += L"  |  Font: " + std::wstring(cfg.fontIndex > 0 ? kFonts[cfg.fontIndex].xamlFamily : L"Default");
        sum += L"\nZaps: " + std::to_wstring(cfg.zaps.size());
        sum += L"  |  Code: " + std::wstring((!cfg.customCss.empty() || !cfg.customJs.empty()) ? L"Yes" : L"None");
        ss.Text(sum);
    }

    if (auto mv = t_pal.mainView.get()) mv.Visibility((t_pal.codeOpen || t_pal.shareOpen) ? mux::Visibility::Collapsed : mux::Visibility::Visible);
    if (auto cv = t_pal.codeView.get()) cv.Visibility(t_pal.codeOpen ? mux::Visibility::Visible : mux::Visibility::Collapsed);
    if (auto sv = t_pal.shareView.get()) sv.Visibility(t_pal.shareOpen ? mux::Visibility::Visible : mux::Visibility::Collapsed);
    if (auto rc = t_pal.rootCard.get()) rc.Width(t_pal.codeOpen ? 360.0 : 238.0);
}

void BuildPalettePopup(const mux::XamlRoot& xamlRoot) {
    bool isDark = false;
    try {
        if (xamlRoot) {
            if (auto fe = xamlRoot.Content().try_as<mux::FrameworkElement>()) {
                isDark = (fe.ActualTheme() == mux::ElementTheme::Dark);
            }
        }
    } catch (...) {}
    t_pal.isDark = isDark;

    auto bgCard = isDark ? BrushRgb(28, 28, 30) : BrushRgb(252, 252, 254);
    auto borderCard = isDark ? BrushRgb(58, 58, 60) : BrushRgb(237, 237, 239);
    auto bgBtn = isDark ? BrushRgb(38, 38, 38) : BrushRgb(235, 235, 237);
    auto bgSub = isDark ? BrushRgb(38, 38, 38) : BrushRgb(255, 255, 255);
    auto fgPrim = isDark ? BrushRgb(243, 243, 243) : BrushRgb(58, 58, 59);
    auto fgSec = isDark ? BrushRgb(177, 177, 177) : BrushRgb(114, 114, 114);

    muxc_primitives::Popup popup;
    popup.IsLightDismissEnabled(true);

    muxc::Border card;
    card.Name(kBoostPaletteName);
    card.Width(238);
    card.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(14));
    card.Background(bgCard);
    card.BorderBrush(borderCard);
    card.BorderThickness(mux::Thickness{1, 1, 1, 1});
    card.Padding(mux::Thickness{12, 10, 12, 12});
    card.Translation(winrt::Windows::Foundation::Numerics::float3{0.0f, 0.0f, 24.0f});
    try { card.Shadow(muxm::ThemeShadow()); } catch (...) {}
    if (isDark) card.RequestedTheme(mux::ElementTheme::Dark);
    else card.RequestedTheme(mux::ElementTheme::Light);

    muxc::StackPanel outer;
    outer.Spacing(8);

    // ---- Header: (x)   Vibes v   (reset) ----
    muxc::Grid header;
    muxc::ColumnDefinition c0, c1, c2;
    c0.Width(mux::GridLength{28, mux::GridUnitType::Pixel});
    c1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    c2.Width(mux::GridLength{28, mux::GridUnitType::Pixel});
    header.ColumnDefinitions().Append(c0);
    header.ColumnDefinitions().Append(c1);
    header.ColumnDefinitions().Append(c2);

    muxc::Button closeBtn;
    closeBtn.Width(22); closeBtn.Height(22);
    closeBtn.Padding(mux::Thickness{0, 0, 0, 0});
    closeBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(11));
    closeBtn.Background(bgBtn);
    closeBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    muxc::FontIcon closeIcon;
    closeIcon.Glyph(L"\uE711"); closeIcon.FontSize(9);
    closeIcon.Foreground(fgSec);
    closeBtn.Content(closeIcon);
    closeBtn.Click([](auto&&, auto&&) {
        if (t_pal.popup) t_pal.popup.IsOpen(false);
    });
    muxc::Grid::SetColumn(closeBtn, 0);
    header.Children().Append(closeBtn);

    muxc::Button vibesBtn;
    vibesBtn.Padding(mux::Thickness{8, 3, 8, 3});
    vibesBtn.Background(BrushRgb(0, 0, 0, 0));
    vibesBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    vibesBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(8));
    vibesBtn.HorizontalAlignment(mux::HorizontalAlignment::Center);
    muxc::StackPanel vibesStack;
    vibesStack.Orientation(muxc::Orientation::Horizontal);
    vibesStack.Spacing(4);
    muxc::TextBlock vibesLbl;
    vibesLbl.Text(L"Vibes");
    vibesLbl.FontSize(13);
    vibesLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    vibesLbl.Foreground(fgPrim);
    muxc::FontIcon chev;
    chev.Glyph(L"\uE70D"); chev.FontSize(10);
    chev.Foreground(fgSec);
    chev.VerticalAlignment(mux::VerticalAlignment::Center);
    vibesStack.Children().Append(vibesLbl);
    vibesStack.Children().Append(chev);
    vibesBtn.Content(vibesStack);

    muxc::MenuFlyout presetsFlyout;
    struct VibePreset { const wchar_t* name; double ang; double dist; double delta; int mode; };
    static constexpr VibePreset kPresets[] = {
        {L"Default", 180.0, 0.0, 35.0, 0},
        {L"Matcha", 118.0, 0.55, 40.0, 1},
        {L"Midnight", 232.0, 0.65, 45.0, 2},
        {L"Warm Paper", 38.0, 0.42, 25.0, 1},
        {L"Lavender", 272.0, 0.52, 35.0, 1},
        {L"Sunset", 14.0, 0.68, 30.0, 1},
    };
    for (int pi = 0; pi < 6; ++pi) {
        muxc::MenuFlyoutItem item;
        item.Text(kPresets[pi].name);
        item.Click([pi](auto&&, auto&&) {
            std::wstring d = ActiveDomainCopy();
            if (d.empty()) return;
            BoostConfig cfg = LoadConfigForDomain(d);
            if (pi == 0) {
                cfg.hasColor = false;
                cfg.dotDistance = 0.0;
                cfg.themeMode = 0;
            } else {
                cfg.hasColor = true;
                cfg.paused = false;
                cfg.dotAngleDeg = kPresets[pi].ang;
                cfg.dotDistance = kPresets[pi].dist;
                cfg.secondaryAngleDelta = kPresets[pi].delta;
                cfg.themeMode = kPresets[pi].mode;
            }
            SaveConfigForDomain(d, cfg);
            RefreshPaletteControls();
        });
        presetsFlyout.Items().Append(item);
    }
    presetsFlyout.Items().Append(muxc::MenuFlyoutSeparator());

    muxc::MenuFlyoutItem renameItem;
    renameItem.Text(L"Rename Boost");
    renameItem.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        BoostConfig cfg = LoadConfigForDomain(d);
        if (auto rb = t_pal.renameBox.get()) {
            rb.Text(Widen(cfg.boostName.empty() ? "Boost" : cfg.boostName));
        }
        t_pal.renaming = true;
        RefreshPaletteControls();
    });
    presetsFlyout.Items().Append(renameItem);

    muxc::MenuFlyoutItem importFileItem;
    importFileItem.Text(L"Import (.json / .css)");
    importFileItem.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        std::wstring path;
        if (!PickOpenBoostFile(path)) return;
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD sz = GetFileSize(h, nullptr);
            if (sz > 0 && sz < 2 * 1024 * 1024) {
                std::string data(sz, '\0');
                DWORD read = 0;
                if (ReadFile(h, data.data(), sz, &read, nullptr)) {
                    data.resize(read);
                    SaveConfigForDomain(d, DeserializeBoost(data));
                    RefreshPaletteControls();
                }
            }
            CloseHandle(h);
        }
    });
    presetsFlyout.Items().Append(importFileItem);

    muxc::MenuFlyoutItem pasteItem;
    pasteItem.Text(L"Paste Boost (JSON / CSS)");
    pasteItem.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        std::string txt = ReadClipboardText();
        if (txt.empty()) return;
        SaveConfigForDomain(d, DeserializeBoost(txt));
        RefreshPaletteControls();
    });
    presetsFlyout.Items().Append(pasteItem);

    muxc::MenuFlyoutItem exportFileItem;
    exportFileItem.Text(L"Export (.json)");
    exportFileItem.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        std::wstring path;
        if (!PickSaveBoostFile(Widen(cfg.boostName.empty() ? "boost" : cfg.boostName), path)) return;
        std::string json = SerializeBoost(cfg);
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
            CloseHandle(h);
        }
    });
    presetsFlyout.Items().Append(exportFileItem);

    muxc::MenuFlyoutItem resetItem;
    resetItem.Text(L"Reset Boost");
    resetItem.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        SaveConfigForDomain(d, BoostConfig{});
        RefreshPaletteControls();
    });
    presetsFlyout.Items().Append(resetItem);
    vibesBtn.Flyout(presetsFlyout);
    muxc::Grid::SetColumn(vibesBtn, 1);
    header.Children().Append(vibesBtn);

    muxc::TextBox renameBox;
    renameBox.FontSize(12);
    renameBox.Height(26);
    renameBox.Visibility(mux::Visibility::Collapsed);
    renameBox.LostFocus([](auto&&, auto&&) {
        if (!t_pal.renaming) return;
        std::wstring d = ActiveDomainCopy();
        if (!d.empty()) {
            BoostConfig cfg = LoadConfigForDomain(d);
            if (auto rb = t_pal.renameBox.get()) {
                std::string n = Narrow(std::wstring(rb.Text()));
                if (!n.empty()) cfg.boostName = n;
                SaveConfigForDomain(d, cfg);
            }
        }
        t_pal.renaming = false;
        RefreshPaletteControls();
    });
    muxc::Grid::SetColumn(renameBox, 1);
    header.Children().Append(renameBox);

    muxc::Button shuffleBtn;
    shuffleBtn.Width(24); shuffleBtn.Height(24);
    shuffleBtn.Padding(mux::Thickness{0, 0, 0, 0});
    shuffleBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(12));
    shuffleBtn.Background(BrushRgb(0, 0, 0, 0));
    shuffleBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    shuffleBtn.HorizontalAlignment(mux::HorizontalAlignment::Right);
    muxc::ToolTipService::SetToolTip(shuffleBtn, winrt::box_value(L"Shuffle vibe"));
    muxc::FontIcon shuffleIcon;
    shuffleIcon.Glyph(L"\uE8B1"); shuffleIcon.FontSize(12);
    shuffleIcon.Foreground(fgSec);
    shuffleBtn.Content(shuffleIcon);
    shuffleBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        uint32_t seed = GetTickCount();
        auto rnd = [&seed]() {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<double>((seed >> 8) & 0xFFFF) / 65535.0;
        };
        cfg.hasColor = true;
        cfg.paused = false;
        cfg.dotAngleDeg = rnd() * 360.0;
        cfg.dotDistance = 0.25 + rnd() * 0.70;
        cfg.secondaryAngleDelta = rnd() * 360.0;
        cfg.themeMode = (rnd() > 0.6) ? 2 : 1;
        cfg.fontIndex = static_cast<int>(rnd() * 19.99);
        SaveConfigForDomain(d, cfg);
        RefreshPaletteControls();
    });
    muxc::Grid::SetColumn(shuffleBtn, 2);
    header.Children().Append(shuffleBtn);
    outer.Children().Append(header);

    // ---- Main Vibes View ----
    muxc::StackPanel mainView;
    mainView.Spacing(10);

    // 1. Circular Zen-style Color Selector Wheel
    muxc::Grid pickerGrid;
    pickerGrid.Width(180);
    pickerGrid.Height(180);
    pickerGrid.HorizontalAlignment(mux::HorizontalAlignment::Center);

    muxc::Image pickerImg;
    pickerImg.Width(180);
    pickerImg.Height(180);
    pickerImg.Source(CreateVibesPickerBitmap(180, 180, isDark));
    pickerImg.Stretch(muxm::Stretch::Fill);
    pickerGrid.Children().Append(pickerImg);

    muxc::Canvas dotCanvas;
    dotCanvas.Width(180);
    dotCanvas.Height(180);
    dotCanvas.Background(BrushRgb(255, 255, 255, 1));

    muxsh::Ellipse orb;
    orb.Width(0); orb.Height(0);
    orb.Stroke(BrushRgb(0, 0, 0, 32));
    orb.StrokeThickness(1.5);
    orb.IsHitTestVisible(false);
    orb.Visibility(mux::Visibility::Collapsed);

    muxsh::Ellipse pDot;
    pDot.Width(26); pDot.Height(26);
    pDot.Stroke(BrushRgb(255, 255, 255));
    pDot.StrokeThickness(2.2);
    pDot.Fill(BrushRgb(200, 130, 240));
    pDot.IsHitTestVisible(false);

    muxsh::Ellipse sDot;
    sDot.Width(18); sDot.Height(18);
    sDot.Stroke(BrushRgb(255, 255, 255));
    sDot.StrokeThickness(2.0);
    sDot.Fill(BrushRgb(24, 24, 28));
    sDot.IsHitTestVisible(false);

    dotCanvas.Children().Append(orb);
    dotCanvas.Children().Append(pDot);
    dotCanvas.Children().Append(sDot);

    auto applyPickerPos = [](const winrt::Windows::Foundation::Point& pt, bool secondary) {
        constexpr double kCenterX = 90.0;
        constexpr double kCenterY = 90.0;
        constexpr double kMaxR = 82.0;
        double dx = pt.X - kCenterX;
        double dy = pt.Y - kCenterY;
        double angleDeg = std::atan2(dy, dx) * 180.0 / 3.14159265;
        if (angleDeg < 0) angleDeg += 360.0;
        double dist = std::min(1.0, std::sqrt(dx * dx + dy * dy) / kMaxR);
        if (!secondary && dist < 0.06) dist = 0.0;

        std::wstring d = ActiveDomainCopy();
        BoostConfig cfg = d.empty() ? BoostConfig{} : LoadConfigForDomain(d);
        if (secondary) {
            double delta = angleDeg - cfg.dotAngleDeg;
            while (delta < 0) delta += 360.0;
            while (delta >= 360.0) delta -= 360.0;
            cfg.secondaryAngleDelta = delta;
        } else {
            cfg.dotAngleDeg = angleDeg;
            cfg.dotDistance = dist;
            cfg.hasColor = (dist > 0.01);
            cfg.paused = false;
        }

        // Update dots immediately for responsive feel even before CDP sync
        if (auto pDotW = t_pal.primaryDot.get()) {
            if (auto sDotW = t_pal.secondaryDot.get()) {
                double r = cfg.dotDistance * kMaxR;
                double rad1 = cfg.dotAngleDeg * 3.14159265 / 180.0;
                double rad2 = (cfg.dotAngleDeg + cfg.secondaryAngleDelta) * 3.14159265 / 180.0;
                muxc::Canvas::SetLeft(pDotW, kCenterX + std::cos(rad1) * r - 13.0);
                muxc::Canvas::SetTop(pDotW, kCenterY + std::sin(rad1) * r - 13.0);
                muxc::Canvas::SetLeft(sDotW, kCenterX + std::cos(rad2) * r - 9.0);
                muxc::Canvas::SetTop(sDotW, kCenterY + std::sin(rad2) * r - 9.0);
                winrt::Windows::UI::Color p{}, s{};
                PickerColors(cfg, p, s);
                pDotW.Fill(muxm::SolidColorBrush(p));
                sDotW.Fill(muxm::SolidColorBrush(s));
            }
        }
        if (!d.empty()) {
            SaveConfigForDomain(d, cfg);
            RefreshPaletteControls();
        }
    };
    dotCanvas.PointerPressed([applyPickerPos](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        t_pal.draggingPicker = true;
        auto pt = e.GetCurrentPoint(s.template try_as<mux::UIElement>()).Position();
        t_pal.draggingSecondary = false;
        if (auto sDotW = t_pal.secondaryDot.get()) {
            if (sDotW.Visibility() == mux::Visibility::Visible) {
                double sx = muxc::Canvas::GetLeft(sDotW) + 9.0;
                double sy = muxc::Canvas::GetTop(sDotW) + 9.0;
                double d2 = (pt.X - sx) * (pt.X - sx) + (pt.Y - sy) * (pt.Y - sy);
                if (d2 <= 16.0 * 16.0) t_pal.draggingSecondary = true;
            }
        }
        if (auto c = s.template try_as<muxc::Canvas>()) c.CapturePointer(e.Pointer());
        applyPickerPos(pt, t_pal.draggingSecondary);
    });
    dotCanvas.PointerMoved([applyPickerPos](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_pal.draggingPicker) return;
        applyPickerPos(e.GetCurrentPoint(s.template try_as<mux::UIElement>()).Position(), t_pal.draggingSecondary);
    });
    dotCanvas.PointerReleased([](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        t_pal.draggingPicker = false;
        t_pal.draggingSecondary = false;
        if (auto c = s.template try_as<muxc::Canvas>()) c.ReleasePointerCapture(e.Pointer());
    });
    pickerGrid.Children().Append(dotCanvas);
    mainView.Children().Append(pickerGrid);

    // 2. 3 Mode / Filter Buttons (Lightbulb, Sliders, Bypass)
    muxc::Grid modeRow;
    modeRow.ColumnSpacing(8);
    for (int i = 0; i < 3; ++i) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{1, mux::GridUnitType::Star});
        modeRow.ColumnDefinitions().Append(cd);
    }

    auto makeModeBtn = [](const wchar_t* glyph, int col) {
        muxc::Button b;
        b.Height(34);
        b.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        b.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
        b.BorderThickness(mux::Thickness{0, 0, 0, 0});
        b.Background(BrushRgb(235, 235, 240));
        b.Foreground(BrushRgb(44, 44, 46));
        muxc::FontIcon fi;
        fi.Glyph(glyph);
        fi.FontSize(14);
        b.Content(fi);
        muxc::Grid::SetColumn(b, col);
        return b;
    };

    auto modeBtn = makeModeBtn(L"\uEA80", 0);
    muxc::ToolTipService::SetToolTip(modeBtn, winrt::box_value(L"Cycle Auto / Light / Dark"));
    modeBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        cfg.themeMode = (cfg.themeMode + 1) % 3;
        cfg.paused = false;
        SaveConfigForDomain(d, cfg);
        RefreshPaletteControls();
    });
    modeRow.Children().Append(modeBtn);

    auto slidersBtn = makeModeBtn(L"\uE9E9", 1);
    muxc::ToolTipService::SetToolTip(slidersBtn, winrt::box_value(L"Contrast, Brightness & Saturation"));
    slidersBtn.Click([](auto&&, auto&&) {
        t_pal.slidersOpen = !t_pal.slidersOpen;
        RefreshPaletteControls();
    });
    modeRow.Children().Append(slidersBtn);

    auto pauseBtn = makeModeBtn(L"\uF140", 2);
    muxc::ToolTipService::SetToolTip(pauseBtn, winrt::box_value(L"Bypass colors & filters"));
    pauseBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        cfg.paused = !cfg.paused;
        SaveConfigForDomain(d, cfg);
        RefreshPaletteControls();
    });
    modeRow.Children().Append(pauseBtn);
    mainView.Children().Append(modeRow);

    // 3. Inline Sliders Drawer (Contrast, Brightness, Saturation)
    muxc::StackPanel drawer;
    drawer.Spacing(4);
    drawer.Padding(mux::Thickness{10, 8, 10, 8});
    drawer.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    drawer.Background(bgSub);
    drawer.BorderBrush(borderCard);
    drawer.BorderThickness(mux::Thickness{1, 1, 1, 1});
    drawer.Visibility(mux::Visibility::Collapsed);

    auto addFilterSlider = [&](const wchar_t* title, double minV, double maxV,
                               winrt::weak_ref<muxc::Slider>& outSlider,
                               winrt::weak_ref<muxc::TextBlock>& outVal,
                               int fieldIdx) {
        muxc::Grid hdr;
        muxc::TextBlock t;
        t.Text(title); t.FontSize(11); t.Foreground(BrushRgb(60, 60, 67));
        muxc::TextBlock v;
        v.Text(L"100%"); v.FontSize(11); v.Foreground(BrushRgb(110, 110, 115));
        v.HorizontalAlignment(mux::HorizontalAlignment::Right);
        hdr.Children().Append(t);
        hdr.Children().Append(v);
        drawer.Children().Append(hdr);

        muxc::Slider sl;
        sl.Minimum(minV); sl.Maximum(maxV); sl.StepFrequency(5); sl.Value(100);
        sl.Margin(mux::Thickness{0, -4, 0, 0});
        sl.ValueChanged([fieldIdx](auto&&, muxc::Primitives::RangeBaseValueChangedEventArgs const& e) {
            std::wstring d = ActiveDomainCopy();
            if (d.empty()) return;
            int nv = static_cast<int>(std::round(e.NewValue()));
            BoostConfig cfg = LoadConfigForDomain(d);
            int cur = (fieldIdx == 0) ? cfg.contrast : (fieldIdx == 1 ? cfg.brightness : cfg.saturation);
            if (cur == nv) return;
            if (fieldIdx == 0) cfg.contrast = nv;
            else if (fieldIdx == 1) cfg.brightness = nv;
            else cfg.saturation = nv;
            cfg.paused = false;
            SaveConfigForDomain(d, cfg);
            RefreshPaletteControls();
        });
        drawer.Children().Append(sl);
        outSlider = winrt::make_weak(sl);
        outVal = winrt::make_weak(v);
    };
    addFilterSlider(L"Contrast", 5, 95, t_pal.contrastSlider, t_pal.contrastVal, 0);
    addFilterSlider(L"Brightness", 50, 150, t_pal.brightnessSlider, t_pal.brightnessVal, 1);
    addFilterSlider(L"Saturation", 0, 200, t_pal.saturationSlider, t_pal.saturationVal, 2);
    mainView.Children().Append(drawer);

    // 4. 4x5 Font Grid + Native Font ComboBox (matching Zen #zen-boost-font-wrapper)
    muxc::Border fontCard;
    fontCard.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(12));
    fontCard.Background(bgSub);
    fontCard.BorderBrush(borderCard);
    fontCard.BorderThickness(mux::Thickness{1, 1, 1, 1});
    fontCard.Padding(mux::Thickness{6, 6, 6, 6});

    muxc::StackPanel fontWrapper;
    fontWrapper.Spacing(4);

    muxc::Grid fontGrid;
    for (int c = 0; c < 5; ++c) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{1, mux::GridUnitType::Star});
        fontGrid.ColumnDefinitions().Append(cd);
    }
    for (int r = 0; r < 4; ++r) {
        muxc::RowDefinition rd;
        rd.Height(mux::GridLength{30, mux::GridUnitType::Pixel});
        fontGrid.RowDefinitions().Append(rd);
    }

    t_pal.fontHighlights.clear();
    for (int i = 0; i < 20; ++i) {
        muxc::Border hlBg;
        hlBg.Width(28); hlBg.Height(26);
        hlBg.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(13));
        hlBg.HorizontalAlignment(mux::HorizontalAlignment::Center);
        hlBg.VerticalAlignment(mux::VerticalAlignment::Center);

        muxc::TextBlock aa;
        aa.Text(kFonts[i].label);
        aa.FontFamily(muxm::FontFamily(kFonts[i].xamlFamily));
        aa.FontSize(13);
        aa.Foreground(fgPrim);
        aa.HorizontalAlignment(mux::HorizontalAlignment::Center);
        aa.VerticalAlignment(mux::VerticalAlignment::Center);
        hlBg.Child(aa);

        muxc::Button cell;
        cell.Padding(mux::Thickness{0, 0, 0, 0});
        cell.Background(BrushRgb(0, 0, 0, 0));
        cell.BorderThickness(mux::Thickness{0, 0, 0, 0});
        cell.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        cell.VerticalAlignment(mux::VerticalAlignment::Stretch);
        cell.Content(hlBg);
        cell.Click([i](auto&&, auto&&) {
            std::wstring d = ActiveDomainCopy();
            if (d.empty()) return;
            BoostConfig cfg = LoadConfigForDomain(d);
            cfg.fontIndex = (cfg.fontIndex == i) ? 0 : i;
            SaveConfigForDomain(d, cfg);
            RefreshPaletteControls();
        });

        muxc::Grid::SetRow(cell, i / 5);
        muxc::Grid::SetColumn(cell, i % 5);
        fontGrid.Children().Append(cell);
        t_pal.fontHighlights.push_back(winrt::make_weak(hlBg));
    }
    fontWrapper.Children().Append(fontGrid);
    muxc::Border fontSep;
    fontSep.Height(1);
    fontSep.Background(borderCard);
    fontSep.Margin(mux::Thickness{4, 2, 4, 2});
    fontWrapper.Children().Append(fontSep);

    muxc::ComboBox fontCombo;
    fontCombo.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    fontCombo.FontSize(12);
    fontCombo.PlaceholderText(L"System font...");
    fontCombo.BorderThickness(mux::Thickness{0, 0, 0, 0});
    fontCombo.Background(BrushRgb(0, 0, 0, 0));
    for (int i = 0; i < 20; ++i) {
        muxc::ComboBoxItem item;
        item.Content(winrt::box_value(i == 0 ? L"Default font" : kFonts[i].xamlFamily));
        item.FontFamily(muxm::FontFamily(kFonts[i].xamlFamily));
        fontCombo.Items().Append(item);
    }
    fontCombo.SelectionChanged([](auto&& sender, auto&&) {
        if (auto cb = sender.template try_as<muxc::ComboBox>()) {
            int idx = cb.SelectedIndex();
            if (idx < 0 || idx >= 20) return;
            std::wstring d = ActiveDomainCopy();
            if (d.empty()) return;
            BoostConfig cfg = LoadConfigForDomain(d);
            if (cfg.fontIndex == idx) return;
            cfg.fontIndex = idx;
            SaveConfigForDomain(d, cfg);
            RefreshPaletteControls();
        }
    });
    fontWrapper.Children().Append(fontCombo);
    fontCard.Child(fontWrapper);
    mainView.Children().Append(fontCard);

    // 5. Size & Case Row
    muxc::Grid sizeCaseRow;
    sizeCaseRow.ColumnSpacing(8);
    for (int i = 0; i < 2; ++i) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{1, mux::GridUnitType::Star});
        sizeCaseRow.ColumnDefinitions().Append(cd);
    }

    muxc::Border sizePill;
    sizePill.Height(36);
    sizePill.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    sizePill.Background(bgBtn);
    muxc::Grid sizeGrid;
    for (int i = 0; i < 3; ++i) {
        muxc::ColumnDefinition cd;
        cd.Width(i == 1 ? mux::GridLength{1, mux::GridUnitType::Star} : mux::GridLength{26, mux::GridUnitType::Pixel});
        sizeGrid.ColumnDefinitions().Append(cd);
    }
    auto makeStepBtn = [](const wchar_t* txt, int col, int delta) {
        muxc::Button b;
        b.Content(winrt::box_value(txt));
        b.FontSize(13);
        b.Padding(mux::Thickness{0, 0, 0, 0});
        b.Background(BrushRgb(0, 0, 0, 0));
        b.BorderThickness(mux::Thickness{0, 0, 0, 0});
        b.Foreground(BrushRgb(110, 110, 115));
        b.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        b.VerticalAlignment(mux::VerticalAlignment::Stretch);
        b.Click([delta](auto&&, auto&&) {
            std::wstring d = ActiveDomainCopy();
            if (d.empty()) return;
            BoostConfig cfg = LoadConfigForDomain(d);
            cfg.fontSizePct = std::clamp(cfg.fontSizePct + delta, 75, 160);
            SaveConfigForDomain(d, cfg);
            RefreshPaletteControls();
        });
        muxc::Grid::SetColumn(b, col);
        return b;
    };
    sizeGrid.Children().Append(makeStepBtn(L"-", 0, -10));
    muxc::TextBlock sizeLbl;
    sizeLbl.Text(L"Size");
    sizeLbl.FontSize(13);
    sizeLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    sizeLbl.Foreground(fgPrim);
    sizeLbl.HorizontalAlignment(mux::HorizontalAlignment::Center);
    sizeLbl.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::Grid::SetColumn(sizeLbl, 1);
    sizeGrid.Children().Append(sizeLbl);
    sizeGrid.Children().Append(makeStepBtn(L"+", 2, 10));
    sizePill.Child(sizeGrid);
    muxc::Grid::SetColumn(sizePill, 0);
    sizeCaseRow.Children().Append(sizePill);

    muxc::Button caseBtn;
    caseBtn.Height(36);
    caseBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    caseBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    caseBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    caseBtn.Background(BrushRgb(235, 235, 240));
    muxc::TextBlock caseLbl;
    caseLbl.Text(L"Aa");
    caseLbl.FontSize(13);
    caseLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    caseLbl.Foreground(BrushRgb(28, 28, 30));
    caseBtn.Content(caseLbl);
    caseBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        cfg.textCase = (cfg.textCase + 1) % 4;
        SaveConfigForDomain(d, cfg);
        RefreshPaletteControls();
    });
    muxc::Grid::SetColumn(caseBtn, 1);
    sizeCaseRow.Children().Append(caseBtn);
    mainView.Children().Append(sizeCaseRow);

    // 6. Zap Row
    muxc::Button zapBtn;
    zapBtn.Height(36);
    zapBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    zapBtn.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
    zapBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    zapBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    zapBtn.Background(bgBtn);
    zapBtn.Padding(mux::Thickness{12, 0, 12, 0});
    muxc::Grid zapGrid;
    muxc::TextBlock zapLbl;
    zapLbl.Text(L"Zap");
    zapLbl.FontSize(13);
    zapLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    zapLbl.Foreground(fgPrim);
    zapLbl.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::TextBlock zapCnt;
    zapCnt.Text(L"0");
    zapCnt.FontSize(13);
    zapCnt.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    zapCnt.Foreground(fgSec);
    zapCnt.HorizontalAlignment(mux::HorizontalAlignment::Right);
    zapCnt.VerticalAlignment(mux::VerticalAlignment::Center);
    zapGrid.Children().Append(zapLbl);
    zapGrid.Children().Append(zapCnt);
    zapBtn.Content(zapGrid);
    zapBtn.Click([](auto&&, auto&&) {
        if (t_pal.popup) t_pal.popup.IsOpen(false);
        g_zapModeRequested.store(true);
        g_wakeCv.notify_all();
    });
    mainView.Children().Append(zapBtn);

    // 6b. Focus Row (matching Zen #zen-boost-focus)
    muxc::Button focusBtn;
    focusBtn.Height(36);
    focusBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    focusBtn.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
    focusBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    focusBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    focusBtn.Background(bgBtn);
    focusBtn.Padding(mux::Thickness{12, 0, 12, 0});
    muxc::Grid focusGrid;
    muxc::TextBlock focusLbl;
    focusLbl.Text(L"Focus");
    focusLbl.FontSize(13);
    focusLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    focusLbl.Foreground(fgPrim);
    focusLbl.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::FontIcon focusIcon;
    focusIcon.Glyph(L"\uE727");
    focusIcon.FontSize(13);
    focusIcon.Foreground(fgSec);
    focusIcon.HorizontalAlignment(mux::HorizontalAlignment::Right);
    focusIcon.VerticalAlignment(mux::VerticalAlignment::Center);
    focusGrid.Children().Append(focusLbl);
    focusGrid.Children().Append(focusIcon);
    focusBtn.Content(focusGrid);
    focusBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        cfg.focusMode = !cfg.focusMode;
        SaveConfigForDomain(d, cfg);
        RefreshPaletteControls();
    });
    mainView.Children().Append(focusBtn);

    // 7. Code {} Row
    muxc::Button codeBtn;
    codeBtn.Height(36);
    codeBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    codeBtn.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
    codeBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    codeBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    codeBtn.Background(bgBtn);
    codeBtn.Padding(mux::Thickness{12, 0, 12, 0});
    muxc::Grid codeGrid;
    muxc::TextBlock codeLbl;
    codeLbl.Text(L"Code");
    codeLbl.FontSize(13);
    codeLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    codeLbl.Foreground(fgPrim);
    codeLbl.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::TextBlock bracesLbl;
    bracesLbl.Text(L"{}");
    bracesLbl.FontSize(13);
    bracesLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    bracesLbl.Foreground(fgSec);
    bracesLbl.HorizontalAlignment(mux::HorizontalAlignment::Right);
    bracesLbl.VerticalAlignment(mux::VerticalAlignment::Center);
    codeGrid.Children().Append(codeLbl);
    codeGrid.Children().Append(bracesLbl);
    codeBtn.Content(codeGrid);
    codeBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        BoostConfig cfg = LoadConfigForDomain(d);
        if (auto cb = t_pal.cssBox.get()) cb.Text(Widen(cfg.customCss));
        if (auto jb = t_pal.jsBox.get()) jb.Text(Widen(cfg.customJs));
        t_pal.codeOpen = true;
        RefreshPaletteControls();
    });
    mainView.Children().Append(codeBtn);

    // 8. Share Button
    muxc::Button shareBtn;
    shareBtn.Height(38);
    shareBtn.Margin(mux::Thickness{0, 2, 0, 0});
    shareBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    shareBtn.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
    shareBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    shareBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    shareBtn.Background(BrushRgb(47, 84, 235));
    shareBtn.Padding(mux::Thickness{12, 0, 12, 0});
    muxc::Grid shareGrid;
    muxc::TextBlock shareLbl;
    shareLbl.Text(L"Share");
    shareLbl.FontSize(13);
    shareLbl.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    shareLbl.Foreground(BrushRgb(255, 255, 255));
    shareLbl.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::FontIcon shareIcon;
    shareIcon.Glyph(L"\uE72D");
    shareIcon.FontSize(13);
    shareIcon.Foreground(BrushRgb(255, 255, 255));
    shareIcon.HorizontalAlignment(mux::HorizontalAlignment::Right);
    shareIcon.VerticalAlignment(mux::VerticalAlignment::Center);
    shareGrid.Children().Append(shareLbl);
    shareGrid.Children().Append(shareIcon);
    shareBtn.Content(shareGrid);
    shareBtn.Click([](auto&&, auto&&) {
        t_pal.shareOpen = true;
        if (auto st = t_pal.shareStatus.get()) st.Text(L"");
        RefreshPaletteControls();
    });
    mainView.Children().Append(shareBtn);
    outer.Children().Append(mainView);

    // ---- Share / Import / Export View ----
    muxc::StackPanel shareView;
    shareView.Spacing(8);
    shareView.Visibility(mux::Visibility::Collapsed);

    muxc::Border summaryCard;
    summaryCard.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(10));
    summaryCard.Background(bgSub);
    summaryCard.BorderBrush(borderCard);
    summaryCard.BorderThickness(mux::Thickness{1, 1, 1, 1});
    summaryCard.Padding(mux::Thickness{10, 8, 10, 8});
    muxc::TextBlock shareSummary;
    shareSummary.FontSize(12);
    shareSummary.Foreground(fgPrim);
    shareSummary.TextWrapping(mux::TextWrapping::Wrap);
    summaryCard.Child(shareSummary);
    shareView.Children().Append(summaryCard);

    muxc::TextBlock shareStatus;
    shareStatus.FontSize(11);
    shareStatus.Foreground(fgSec);
    shareView.Children().Append(shareStatus);

    auto makeActionBtn = [&](const wchar_t* text, bool accent) {
        muxc::Button b;
        b.Content(winrt::box_value(text));
        b.Height(34);
        b.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        b.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(9));
        b.BorderThickness(mux::Thickness{0, 0, 0, 0});
        b.Background(accent ? BrushRgb(47, 84, 235) : bgBtn);
        b.Foreground(accent ? BrushRgb(255, 255, 255) : fgPrim);
        return b;
    };

    auto copyShareBtn = makeActionBtn(L"Copy Share Code (JSON)", true);
    copyShareBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        WriteClipboardText(Widen(SerializeBoost(LoadConfigForDomain(d))));
        if (auto st = t_pal.shareStatus.get()) st.Text(L"Copied Boost JSON to clipboard.");
    });
    shareView.Children().Append(copyShareBtn);

    auto exportBtn = makeActionBtn(L"Export .json File", false);
    exportBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        std::wstring path;
        if (!PickSaveBoostFile(Widen(cfg.boostName.empty() ? "boost" : cfg.boostName), path)) return;
        std::string json = SerializeBoost(cfg);
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
            CloseHandle(h);
            if (auto st = t_pal.shareStatus.get()) st.Text(L"Exported Boost file.");
        }
    });
    shareView.Children().Append(exportBtn);

    auto importBtn = makeActionBtn(L"Import Zen / Arc (.json / .css)", false);
    importBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        std::wstring path;
        if (!PickOpenBoostFile(path)) return;
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD sz = GetFileSize(h, nullptr);
            if (sz > 0 && sz < 2 * 1024 * 1024) {
                std::string data(sz, '\0');
                DWORD read = 0;
                if (ReadFile(h, data.data(), sz, &read, nullptr)) {
                    data.resize(read);
                    SaveConfigForDomain(d, DeserializeBoost(data));
                    RefreshPaletteControls();
                    if (auto st = t_pal.shareStatus.get()) st.Text(L"Imported Boost.");
                }
            }
            CloseHandle(h);
        }
    });
    shareView.Children().Append(importBtn);

    auto pasteShareBtn = makeActionBtn(L"Paste from Clipboard", false);
    pasteShareBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        std::string txt = ReadClipboardText();
        if (txt.empty()) return;
        SaveConfigForDomain(d, DeserializeBoost(txt));
        RefreshPaletteControls();
        if (auto st = t_pal.shareStatus.get()) st.Text(L"Applied Boost from clipboard.");
    });
    shareView.Children().Append(pasteShareBtn);

    auto shareBackBtn = makeActionBtn(L"Back", false);
    shareBackBtn.Click([](auto&&, auto&&) {
        t_pal.shareOpen = false;
        RefreshPaletteControls();
    });
    shareView.Children().Append(shareBackBtn);
    outer.Children().Append(shareView);

    // ---- Code Editor View ----
    muxc::StackPanel codeView;
    codeView.Spacing(8);
    codeView.Visibility(mux::Visibility::Collapsed);

    muxc::TextBlock cssHdr;
    cssHdr.Text(L"Custom CSS"); cssHdr.FontSize(12);
    cssHdr.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    cssHdr.Foreground(fgPrim);
    codeView.Children().Append(cssHdr);

    muxc::TextBox cssBox;
    cssBox.AcceptsReturn(true);
    cssBox.Height(120);
    cssBox.FontFamily(muxm::FontFamily(L"Cascadia Code, Consolas"));
    cssBox.FontSize(11.5);
    cssBox.PlaceholderText(L"/* CSS overrides for this site */");
    codeView.Children().Append(cssBox);

    muxc::TextBlock jsHdr;
    jsHdr.Text(L"Custom JS"); jsHdr.FontSize(12);
    jsHdr.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    jsHdr.Foreground(fgPrim);
    codeView.Children().Append(jsHdr);

    muxc::TextBox jsBox;
    jsBox.AcceptsReturn(true);
    jsBox.Height(90);
    jsBox.FontFamily(muxm::FontFamily(L"Cascadia Code, Consolas"));
    jsBox.FontSize(11.5);
    jsBox.PlaceholderText(L"// JS run on page load");
    codeView.Children().Append(jsBox);

    muxc::Grid codeBtns;
    codeBtns.ColumnSpacing(8);
    for (int i = 0; i < 2; ++i) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{1, mux::GridUnitType::Star});
        codeBtns.ColumnDefinitions().Append(cd);
    }
    muxc::Button backBtn;
    backBtn.Content(winrt::box_value(L"Back"));
    backBtn.Height(34);
    backBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    backBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(9));
    backBtn.Click([](auto&&, auto&&) {
        t_pal.codeOpen = false;
    t_pal.shareOpen = false;
    t_pal.renaming = false;
        RefreshPaletteControls();
    });
    muxc::Grid::SetColumn(backBtn, 0);
    codeBtns.Children().Append(backBtn);

    muxc::Button applyBtn;
    applyBtn.Content(winrt::box_value(L"Apply"));
    applyBtn.Height(34);
    applyBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    applyBtn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(9));
    applyBtn.Background(BrushRgb(47, 84, 235));
    applyBtn.Foreground(BrushRgb(255, 255, 255));
    applyBtn.Click([](auto&&, auto&&) {
        std::wstring d = ActiveDomainCopy();
        if (d.empty()) return;
        BoostConfig cfg = LoadConfigForDomain(d);
        if (auto cb = t_pal.cssBox.get()) cfg.customCss = Narrow(std::wstring(cb.Text()));
        if (auto jb = t_pal.jsBox.get()) cfg.customJs = Narrow(std::wstring(jb.Text()));
        SaveConfigForDomain(d, cfg);
        t_pal.codeOpen = false;
    t_pal.shareOpen = false;
    t_pal.renaming = false;
        RefreshPaletteControls();
    });
    muxc::Grid::SetColumn(applyBtn, 1);
    codeBtns.Children().Append(applyBtn);
    codeView.Children().Append(codeBtns);
    outer.Children().Append(codeView);

    muxc::ScrollViewer sv;
    sv.VerticalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    sv.HorizontalScrollBarVisibility(muxc::ScrollBarVisibility::Disabled);
    sv.Content(outer);
    card.Child(sv);
    popup.Child(card);
    if (xamlRoot) popup.XamlRoot(xamlRoot);

    t_pal.popup = popup;
    t_pal.rootCard = winrt::make_weak(card);
    t_pal.vibesLabel = winrt::make_weak(vibesLbl);
    t_pal.pickerCanvas = winrt::make_weak(dotCanvas);
    t_pal.primaryDot = winrt::make_weak(pDot);
    t_pal.secondaryDot = winrt::make_weak(sDot);
    t_pal.orbitCircle = winrt::make_weak(orb);
    t_pal.modeBtn = winrt::make_weak(modeBtn);
    t_pal.slidersBtn = winrt::make_weak(slidersBtn);
    t_pal.pauseBtn = winrt::make_weak(pauseBtn);
    t_pal.slidersDrawer = winrt::make_weak(drawer);
    t_pal.sizeLabel = winrt::make_weak(sizeLbl);
    t_pal.caseBtn = winrt::make_weak(caseBtn);
    t_pal.caseLabel = winrt::make_weak(caseLbl);
    t_pal.zapCount = winrt::make_weak(zapCnt);
    t_pal.focusBtn = winrt::make_weak(focusBtn);
    t_pal.focusLabel = winrt::make_weak(focusLbl);
    t_pal.renameBox = winrt::make_weak(renameBox);
    t_pal.vibesBtn = winrt::make_weak(vibesBtn);
    t_pal.mainView = winrt::make_weak(mainView);
    t_pal.codeView = winrt::make_weak(codeView);
    t_pal.shareView = winrt::make_weak(shareView);
    t_pal.shareSummary = winrt::make_weak(shareSummary);
    t_pal.shareStatus = winrt::make_weak(shareStatus);
    t_pal.cssBox = winrt::make_weak(cssBox);
    t_pal.jsBox = winrt::make_weak(jsBox);
    t_pal.shareLabel = winrt::make_weak(shareLbl);
}

void TogglePalette(const muxc::Button& anchor) {
    if (!t_pal.popup) {
        BuildPalettePopup(anchor.XamlRoot());
    }
    auto popup = t_pal.popup;
    if (!popup) return;
    if (popup.IsOpen()) {
        popup.IsOpen(false);
        return;
    }

    t_pal.codeOpen = false;
    t_pal.shareOpen = false;
    t_pal.renaming = false;
    if (auto sl = t_pal.shareLabel.get()) sl.Text(L"Share");

    try {
        if (auto root = anchor.XamlRoot()) {
            popup.XamlRoot(root);
            auto transform = anchor.TransformToVisual(root.Content());
            auto pt = transform.TransformPoint({0, 0});
            double maxW = root.Size().Width;
            double maxH = root.Size().Height;
            double left = std::max(12.0, pt.X - 210.0 + anchor.ActualWidth());
            if (maxW > 260.0) left = std::min(left, maxW - 250.0);
            double top = pt.Y + anchor.ActualHeight() + 8.0;
            if (auto rc = t_pal.rootCard.get()) {
                rc.MaxHeight(std::max(260.0, maxH - top - 16.0));
            }
            popup.HorizontalOffset(left);
            popup.VerticalOffset(top);
        }
    } catch (...) {}

    popup.IsOpen(true);
    RefreshPaletteControls();
    g_forceSync.store(true);
    g_wakeCv.notify_all();
}

static thread_local bool t_boostBtnPresent = false;

void EnsureAddressBarButton() {
    bool isNewTab = IsDiaNewTab();
    std::wstring d = ActiveDomainCopy();
    bool hasBoost = !d.empty() && !LoadConfigForDomain(d).IsEmpty();

    for (auto h : Engine_FindNodes(L"UrlBarTrailingStack")) {
        IInspectable* raw = Engine_Object(h);
        if (!raw) continue;
        Inspectable obj{nullptr};
        winrt::copy_from_abi(obj, raw);
        raw->Release();

        auto stack = obj.try_as<muxc::StackPanel>();
        if (!stack) continue;
        try {
            if (auto xr = stack.XamlRoot()) {
                if (auto env = xr.ContentIslandEnvironment()) {
                    HWND hwnd = reinterpret_cast<HWND>(env.AppWindowId().Value);
                    if (hwnd && hwnd == GetForegroundWindow()) {
                        wchar_t wtitle[512]{};
                        if (GetWindowTextW(hwnd, wtitle, _countof(wtitle)) > 0) {
                            std::wstring t(wtitle);
                            size_t dash = t.rfind(L" - Dia");
                            if (dash != std::wstring::npos) t = t.substr(0, dash);
                            std::lock_guard<std::mutex> lk(g_stateMx);
                            if (g_preferredTitle != t) {
                                g_preferredTitle = t;
                                g_forceSync.store(true);
                                g_wakeCv.notify_all();
                            }
                        }
                    }
                }
            }
            muxc::Button existingBtn{nullptr};
            for (uint32_t i = 0; i < stack.Children().Size(); ++i) {
                if (auto fe = stack.Children().GetAt(i).try_as<mux::FrameworkElement>()) {
                    if (fe.Name() == kBoostBtnName) {
                        existingBtn = fe.try_as<muxc::Button>();
                        break;
                    }
                }
            }

            if (existingBtn) {
                t_boostBtnPresent = true;
                existingBtn.Visibility(isNewTab ? mux::Visibility::Collapsed : mux::Visibility::Visible);
                if (auto grid = existingBtn.Content().try_as<muxc::Grid>()) {
                    if (grid.Children().Size() >= 2) {
                        if (auto dot = grid.Children().GetAt(1).try_as<muxsh::Ellipse>()) {
                            dot.Visibility(hasBoost ? mux::Visibility::Visible : mux::Visibility::Collapsed);
                        }
                    }
                }
                continue;
            }

            if (isNewTab) continue;

            muxc::Grid content;
            muxc::FontIcon brushIcon;
            brushIcon.Glyph(L"\uE790"); // Paintbrush/Color icon
            brushIcon.FontSize(13);
            content.Children().Append(brushIcon);

            muxsh::Ellipse dot;
            dot.Width(5); dot.Height(5);
            dot.Fill(BrushRgb(47, 84, 235));
            dot.HorizontalAlignment(mux::HorizontalAlignment::Right);
            dot.VerticalAlignment(mux::VerticalAlignment::Top);
            dot.Margin(mux::Thickness{0, 2, 2, 0});
            dot.Visibility(hasBoost ? mux::Visibility::Visible : mux::Visibility::Collapsed);
            content.Children().Append(dot);

            muxc::Button btn;
            btn.Name(kBoostBtnName);
            btn.Width(28); btn.Height(24);
            btn.Padding(mux::Thickness{0, 0, 0, 0});
            btn.Background(BrushRgb(0, 0, 0, 0));
            btn.BorderThickness(mux::Thickness{0, 0, 0, 0});
            btn.CornerRadius(mux::CornerRadiusHelper::FromUniformRadius(6));
            btn.Content(content);
            muxc::ToolTipService::SetToolTip(btn, winrt::box_value(L"Boost this site"));
            btn.Click([](auto&& sender, auto&&) {
                if (auto b = sender.template try_as<muxc::Button>()) TogglePalette(b);
            });

            stack.Children().InsertAt(0, btn);
            t_boostBtnPresent = true;
        } catch (...) {}
    }
}

void RemoveAddressBarButton() {
    if (!t_pal.popup && !t_boostBtnPresent) return;
    t_boostBtnPresent = false;
    if (t_pal.popup) {
        try { t_pal.popup.IsOpen(false); } catch (...) {}
        t_pal.popup = nullptr;
    }
    for (auto h : Engine_FindNodes(L"UrlBarTrailingStack")) {
        IInspectable* raw = Engine_Object(h);
        if (!raw) continue;
        Inspectable obj{nullptr};
        winrt::copy_from_abi(obj, raw);
        raw->Release();

        auto stack = obj.try_as<muxc::StackPanel>();
        if (!stack) continue;
        try {
            for (uint32_t i = 0; i < stack.Children().Size(); ++i) {
                if (auto fe = stack.Children().GetAt(i).try_as<mux::FrameworkElement>()) {
                    if (fe.Name() == kBoostBtnName) {
                        stack.Children().RemoveAt(i);
                        break;
                    }
                }
            }
        } catch (...) {}
    }
}

}  // namespace

void SetEnabled(bool enabled) {
    bool prev = g_enabled.exchange(enabled);
    if (enabled && !prev) {
        EnsureWorkerStarted();
        g_forceSync.store(true);
        g_wakeCv.notify_all();
    } else if (!enabled && prev) {
        g_zapModeActive.store(false);
    }
}

bool Enabled() {
    return g_enabled.load();
}

void Tick() {
    if (!g_enabled.load()) {
        RemoveAddressBarButton();
        return;
    }
    EnsureAddressBarButton();
    if (g_paletteDirty.exchange(false)) {
        RefreshPaletteControls();
    }
}

}  // namespace Boosts
