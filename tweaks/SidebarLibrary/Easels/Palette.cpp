#include "Easels.h"

namespace SL {

const std::vector<EaselPaletteColor>& EaselPalette() {
    // Exact 11 colors from macOS Palette.m
    static const std::vector<EaselPaletteColor> kColors = {
        {{1.00, 1.00, 1.00, 1.00}, L"White", true},
        {{1.00, 0.83, 0.16, 1.00}, L"Yellow", true},
        {{1.00, 0.57, 0.24, 1.00}, L"Orange", false},
        {{0.98, 0.23, 0.10, 1.00}, L"Red", false},
        {{0.00, 0.84, 0.52, 1.00}, L"Green", false},
        {{0.05, 0.45, 0.02, 1.00}, L"Dark Green", false},
        {{0.00, 0.00, 0.00, 1.00}, L"Black", false},
        {{0.65, 0.65, 0.65, 1.00}, L"Gray", true},
        {{0.70, 0.00, 0.65, 1.00}, L"Purple", false},
        {{0.00, 0.72, 0.88, 1.00}, L"Cyan", false},
        {{0.23, 0.17, 0.95, 1.00}, L"Blue", false},
    };
    return kColors;
}

bool EaselObjectCanColor(const JsonValue& obj) {
    return obj.at("type").asString() != "image";
}

std::array<double, 4> EaselResolveObjectColor(const JsonValue& obj, bool darkTheme) {
    bool semantic = obj.at("semanticInk").asBool(false);
    if (semantic || !obj.has("color")) {
        return darkTheme ? std::array<double, 4>{0.95, 0.95, 0.97, 1.0}
                         : std::array<double, 4>{0.10, 0.10, 0.12, 1.0};
    }
    const auto& c = obj.at("color").asArray();
    if (c.size() != 4) {
        return darkTheme ? std::array<double, 4>{0.95, 0.95, 0.97, 1.0}
                         : std::array<double, 4>{0.10, 0.10, 0.12, 1.0};
    }
    double r = c[0].asDouble(), g = c[1].asDouble(), b = c[2].asDouble(), a = c[3].asDouble();
    std::string storedApp = obj.at("colorAppearance").asString();
    std::string curApp = darkTheme ? "dark" : "light";
    // Flip pure black/white automatically across light/dark themes when appearance mismatches.
    if (!storedApp.empty() && storedApp != curApp) {
        if (darkTheme && r < 0.08 && g < 0.08 && b < 0.08) return {0.95, 0.95, 0.97, a};
        if (!darkTheme && r > 0.92 && g > 0.92 && b > 0.92) return {0.10, 0.10, 0.12, a};
    }
    return {r, g, b, a};
}

} // namespace SL
