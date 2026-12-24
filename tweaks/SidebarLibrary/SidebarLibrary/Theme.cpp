#include "Library.h"
#include "../Common/Platform.h"

#include <algorithm>
#include <cmath>

namespace SL {
namespace {

void RgbToHsv(uint8_t r8, uint8_t g8, uint8_t b8, double& h, double& s, double& v) {
    double r = r8 / 255.0, g = g8 / 255.0, b = b8 / 255.0;
    double mx = std::max({r, g, b});
    double mn = std::min({r, g, b});
    double d = mx - mn;
    v = mx;
    s = mx > 1e-6 ? d / mx : 0.0;
    if (d < 1e-6) {
        h = 0.0;
    } else if (mx == r) {
        h = std::fmod((g - b) / d + 6.0, 6.0) / 6.0;
    } else if (mx == g) {
        h = ((b - r) / d + 2.0) / 6.0;
    } else {
        h = ((r - g) / d + 4.0) / 6.0;
    }
}

wui::Color HsvToColor(double h, double s, double v, uint8_t a = 255) {
    double c = v * s;
    double x = c * (1.0 - std::fabs(std::fmod(h * 6.0, 2.0) - 1.0));
    double m = v - c;
    double r = 0, g = 0, b = 0;
    int sector = static_cast<int>(h * 6.0) % 6;
    switch (sector) {
        case 0: r = c; g = x; b = 0; break;
        case 1: r = x; g = c; b = 0; break;
        case 2: r = 0; g = c; b = x; break;
        case 3: r = 0; g = x; b = c; break;
        case 4: r = x; g = 0; b = c; break;
        default: r = c; g = 0; b = x; break;
    }
    auto clamp255 = [](double val) -> uint8_t {
        int i = static_cast<int>(val * 255.0 + 0.5);
        return static_cast<uint8_t>(std::clamp(i, 0, 255));
    };
    return wui::Color{a, clamp255(r + m), clamp255(g + m), clamp255(b + m)};
}

bool ExtractMostChromatic(const muxm::Brush& brush, wui::Color& best, double& bestChroma) {
    if (!brush) return false;
    bool found = false;
    auto consider = [&](wui::Color c) {
        if (c.A < 32) return;
        double h, s, v;
        RgbToHsv(c.R, c.G, c.B, h, s, v);
        if (s > bestChroma) {
            bestChroma = s;
            best = c;
            found = true;
        }
    };
    if (auto solid = brush.try_as<muxm::SolidColorBrush>()) {
        consider(solid.Color());
    } else if (auto lin = brush.try_as<muxm::LinearGradientBrush>()) {
        for (const auto& stop : lin.GradientStops()) {
            consider(stop.Color());
        }
    }
    return found;
}

} // namespace

bool IsLightTheme() {
    auto* host = GetHost();
    // 1. Check Dia's explicit themeMode tweak setting if set.
    if (host && host->tweakValue) {
        wchar_t buf[32]{};
        host->tweakValue("themeMode", buf, 32);
        if (wcscmp(buf, L"light") == 0) return true;
        if (wcscmp(buf, L"dark") == 0) return false;
    }
    // 2. Inspect actual RequestedTheme on Dia's NavigationChromeHost / SidebarBorder.
    if (host && host->findNodes && host->nodeObject) {
        uint64_t handles[4]{};
        int n = host->findNodes(L"NavigationChromeHost", handles, 4);
        if (n <= 0) n = host->findNodes(L"SidebarBorder", handles, 4);
        for (int i = 0; i < n; ++i) {
            void* raw = host->nodeObject(handles[i]);
            if (!raw) continue;
            winrt::Windows::Foundation::IInspectable insp{nullptr};
            winrt::attach_abi(insp, raw);
            if (auto fe = insp.try_as<mux::FrameworkElement>()) {
                auto act = fe.ActualTheme();
                if (act == mux::ElementTheme::Light) return true;
                if (act == mux::ElementTheme::Dark) return false;
            }
        }
    }
    // 3. Fall back to Windows AppsUseLightTheme registry key.
    DWORD val = 1, sz = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
        return val != 0;
    }
    return true;
}

wui::Color AccentColor(const mux::FrameworkElement&) {
    // Port of Theme.m: sample Dia's actual profile gradient (SidebarFloatingTint), never Windows blue.
    auto* host = GetHost();
    double chroma = 0.02;
    wui::Color best{};
    bool found = false;
    if (host && host->findNodes && host->nodeObject) {
        uint64_t handles[8]{};
        int n = host->findNodes(L"SidebarFloatingTint", handles, 8);
        for (int i = 0; i < n; ++i) {
            void* raw = host->nodeObject(handles[i]);
            if (!raw) continue;
            winrt::Windows::Foundation::IInspectable insp{nullptr};
            winrt::attach_abi(insp, raw);
            if (auto border = insp.try_as<muxc::Border>()) {
                try {
                    if (ExtractMostChromatic(border.Background(), best, chroma)) {
                        found = true;
                    }
                } catch (...) {}
            }
        }
    }
    if (!found) {
        // Fallback: check DiaTweaks persisted lastProfileTint in xaml.cfg
        std::wstring cfg = JoinPath(StateDir(), L"xaml.cfg");
        wchar_t buf[32]{};
        GetPrivateProfileStringW(L"tweaks", L"lastProfileTint", L"", buf, 32, cfg.c_str());
        unsigned int rgb = 0;
        if (buf[0] == L'#' && swscanf_s(buf + 1, L"%x", &rgb) == 1) {
            best = wui::Color{255, static_cast<uint8_t>((rgb >> 16) & 0xFF),
                              static_cast<uint8_t>((rgb >> 8) & 0xFF),
                              static_cast<uint8_t>(rgb & 0xFF)};
            double h, s, v;
            RgbToHsv(best.R, best.G, best.B, h, s, v);
            if (s > 0.02) found = true;
        }
    }
    if (!found) return LabelColor(); // Neutral profiles retain label contrast.
    bool dark = !IsLightTheme();
    double h, s, v;
    RgbToHsv(best.R, best.G, best.B, h, s, v);
    return HsvToColor(h, std::max(0.45, s), dark ? 0.90 : 0.48, 255);
}

wui::Color LabelColor(uint8_t alpha) {
    return IsLightTheme() ? wui::Color{alpha, 24, 24, 28} : wui::Color{alpha, 242, 242, 246};
}

wui::Color SecondaryLabelColor() {
    return LabelColor(156);
}

wui::Color SurfaceColor(uint8_t alpha) {
    return IsLightTheme() ? wui::Color{alpha, 244, 244, 246} : wui::Color{alpha, 32, 32, 36};
}

wui::Color ControlBgColor(uint8_t alpha) {
    return IsLightTheme() ? wui::Color{alpha, 255, 255, 255} : wui::Color{alpha, 46, 46, 52};
}

muxm::SolidColorBrush MakeBrush(wui::Color c) {
    return muxm::SolidColorBrush(c);
}

muxm::SolidColorBrush MakeBrush(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return muxm::SolidColorBrush(wui::Color{a, r, g, b});
}

} // namespace SL
