// advancedcolors.cpp - Zen Browser style Advanced Theme Selector tweak (see advancedcolors.h).

#include "advancedcolors.h"

#define NOMINMAX
#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Documents.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>
#include <winrt/Microsoft.UI.Xaml.h>

#include "cdp.h"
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

extern bool IsDiaNewTab();

namespace AdvancedColors {
namespace {

constexpr wchar_t kMenuItemName[] = L"diatweaksAdvancedColorsItem";
constexpr wchar_t kIconMenuItemName[] = L"diatweaksProfileIconItem";
constexpr wchar_t kMenuItemText[] = L"Advanced Colors";
constexpr wchar_t kPopupCardName[] = L"diatweaksAdvancedColorsCard";
constexpr wchar_t kGrainOverlayName[] = L"diatweaksGrainOverlay";
constexpr wchar_t kIniSection[] = L"advancedColors";

// ZenGradientGenerator constants (ported from zen-browser/desktop ZenGradientGenerator.mjs)
constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxDots = 3;
constexpr double kMinOpacity = 0.25;
constexpr double kMaxOpacity = 0.80;
constexpr double kMinLayerAlpha = 0.20;
constexpr double kMaxLayerAlpha = 0.88;
constexpr double kTextOpacity = 0.90;
constexpr double kTextTint = 0.12;
constexpr int kGradientStops = 10;
constexpr double kDefaultGrain = 10.0 / 16.0;

constexpr double kRefPad = 364.0;
constexpr double kRefCenter = 182.0;
constexpr double kRefRadius = 182.0;
constexpr double kVisPad = 304.0;
constexpr double kVisCenter = kVisPad * 0.5;
constexpr double kVisRadius = kVisPad * 0.5 - 22.0;  // keeps 36px primary dot inside pad
constexpr double kPrimaryDotSize = 36.0;
constexpr double kSecondaryDotSize = 20.0;

constexpr double kCardWidth = 332.0;  // 304 + 2*14 padding
constexpr double kTexDialSize = 72.0;

enum DotType : uint8_t {
    kDotFloat = 0,
    kDotExplicitLightness = 1,
    kDotExplicitBlackWhite = 2,
};

enum HarmonyType : uint8_t {
    kHarmonyFloating = 0,
    kHarmonySingleAnalogous = 1,
    kHarmonyComplementary = 2,
    kHarmonyAnalogous = 3,
    kHarmonySplitComplementary = 4,
    kHarmonyTriadic = 5,
};

struct ThemeDot {
    double x = kRefCenter;  // in 364x364 ref coordinates
    double y = kRefCenter;
    uint8_t type = kDotFloat;
    bool hasExact = false;
    uint8_t exactR = 0;
    uint8_t exactG = 0;
    uint8_t exactB = 0;
};

struct ProfileTheme {
    bool active = false;
    bool hasCustomColor = false;
    int themeMode = 0;  // 0 = Auto (Zen luminance check or OS), 1 = Light, 2 = Dark
    double opacity = 0.55;
    double lightness = 50.0;
    double texture = 0.0;       // 0..1 intensity
    uint8_t textureType = 0;    // 0=none, 1=sand, 2=grain, 3=denim, 4=paper
    uint8_t harmony = kHarmonyFloating;
    std::vector<ThemeDot> dots;
};

constexpr const wchar_t* kGrainKeys[5] = {L"none", L"sand", L"grain", L"denim", L"paper"};
constexpr const wchar_t* kGrainLabels[5] = {L"None", L"Sand", L"Grain", L"Denim", L"Paper"};

const wchar_t* GrainKeyFor(uint8_t t) {
    return kGrainKeys[std::clamp<int>(t, 0, 4)];
}
const wchar_t* GrainLabelFor(uint8_t t) {
    return kGrainLabels[std::clamp<int>(t, 0, 4)];
}

struct PresetSwatch {
    double x, y;
    double lightness;
    uint8_t type;
    uint8_t harmony;
    int numDots;
    uint8_t c1[3];
    uint8_t c2[3];
    uint8_t c3[3];
    const wchar_t* label;
};

// All 7 preset pages from zen-browser/desktop src/browser/base/content/zen-panels/theme-picker.inc
constexpr PresetSwatch kPresetPages[7][9] = {
    // Page 0: Vibrant 1-Dot
    {
        {330, 248, 95, kDotExplicitLightness, kHarmonyFloating, 1, {242, 234, 228}, {}, {}, L"Warm Cream"},
        {282, 127, 95, kDotExplicitLightness, kHarmonyFloating, 1, {242, 155, 187}, {}, {}, L"Rose Pink"},
        {255, 75,  65, kDotExplicitLightness, kHarmonyFloating, 1, {166, 114, 157}, {}, {}, L"Dusty Plum"},
        {244, 165, 95, kDotExplicitLightness, kHarmonyFloating, 1, {242, 94, 107},  {}, {}, L"Coral Red"},
        {234, 190, 100, kDotExplicitLightness, kHarmonyFloating, 1, {255, 133, 88}, {}, {}, L"Tangerine"},
        {217, 220, 97, kDotExplicitLightness, kHarmonyFloating, 1, {248, 213, 88},  {}, {}, L"Warm Gold"},
        {135, 191, 91, kDotExplicitLightness, kHarmonyFloating, 1, {52, 232, 149},  {}, {}, L"Mint Green"},
        {84,  145, 85, kDotExplicitLightness, kHarmonyFloating, 1, {108, 186, 217}, {}, {}, L"Sky Aqua"},
        {99,  54,  54, kDotExplicitLightness, kHarmonyFloating, 1, {102, 103, 137}, {}, {}, L"Dusk Indigo"},
    },
    // Page 1: Vibrant 3-Dot Analogous Gradients
    {
        {330, 248, 95, kDotExplicitLightness, kHarmonyAnalogous, 3, {242, 234, 228}, {238, 242, 228}, {242, 228, 234}, L"Cream Trio"},
        {282, 127, 95, kDotExplicitLightness, kHarmonyAnalogous, 3, {242, 155, 187}, {242, 196, 155}, {224, 155, 242}, L"Blossom Trio"},
        {255, 75,  65, kDotExplicitLightness, kHarmonyAnalogous, 3, {166, 114, 157}, {166, 114, 114}, {132, 114, 166}, L"Plum Trio"},
        {244, 165, 95, kDotExplicitLightness, kHarmonyAnalogous, 3, {242, 94, 107},  {242, 204, 94},  {242, 94, 230},  L"Sunset Coral Trio"},
        {234, 190, 100, kDotExplicitLightness, kHarmonyAnalogous, 3, {255, 133, 88}, {238, 255, 88},  {255, 88, 182},  L"Citrus Trio"},
        {217, 220, 97, kDotExplicitLightness, kHarmonyAnalogous, 3, {248, 213, 88},  {150, 248, 88},  {248, 88, 96},   L"Solar Trio"},
        {135, 191, 91, kDotExplicitLightness, kHarmonyAnalogous, 3, {52, 232, 149},  {52, 165, 232},  {105, 232, 52},  L"Aurora Trio"},
        {84,  145, 85, kDotExplicitLightness, kHarmonyAnalogous, 3, {108, 186, 217}, {121, 108, 217}, {108, 217, 157}, L"Lagoon Trio"},
        {99,  54,  54, kDotExplicitLightness, kHarmonyAnalogous, 3, {102, 103, 137}, {130, 102, 137}, {102, 132, 137}, L"Twilight Trio"},
    },
    // Page 2: Soft Pastel 1-Dot
    {
        {349, 219, 100, kDotExplicitLightness, kHarmonyFloating, 1, {254, 251, 250}, {}, {}, L"Porcelain"},
        {323, 94,  100, kDotExplicitLightness, kHarmonyFloating, 1, {255, 233, 243}, {}, {}, L"Sakura Mist"},
        {274, 47,  95,  kDotExplicitLightness, kHarmonyFloating, 1, {241, 209, 236}, {}, {}, L"Lavender Milk"},
        {319, 154, 100, kDotExplicitLightness, kHarmonyFloating, 1, {255, 203, 209}, {}, {}, L"Blush"},
        {319, 219, 100, kDotExplicitLightness, kHarmonyFloating, 1, {255, 224, 211}, {}, {}, L"Apricot Cream"},
        {288, 292, 100, kDotExplicitLightness, kHarmonyFloating, 1, {255, 249, 229}, {}, {}, L"Buttercream"},
        {38,  265, 99,  kDotExplicitLightness, kHarmonyFloating, 1, {222, 253, 235}, {}, {}, L"Mint Ice"},
        {17,  125, 99,  kDotExplicitLightness, kHarmonyFloating, 1, {220, 243, 252}, {}, {}, L"Cloud Blue"},
        {88,  36,  90,  kDotExplicitLightness, kHarmonyFloating, 1, {197, 198, 229}, {}, {}, L"Periwinkle"},
    },
    // Page 3: Soft Pastel 3-Dot Analogous Gradients
    {
        {349, 219, 100, kDotExplicitLightness, kHarmonyAnalogous, 3, {254, 251, 250}, {254, 254, 250}, {254, 250, 252}, L"Porcelain Trio"},
        {323, 94,  100, kDotExplicitLightness, kHarmonyAnalogous, 3, {255, 233, 243}, {255, 241, 233}, {249, 233, 255}, L"Sakura Trio"},
        {274, 47,  95,  kDotExplicitLightness, kHarmonyAnalogous, 3, {241, 209, 236}, {241, 209, 209}, {219, 209, 241}, L"Lavender Trio"},
        {319, 154, 100, kDotExplicitLightness, kHarmonyAnalogous, 3, {255, 203, 209}, {255, 240, 203}, {255, 203, 252}, L"Blush Trio"},
        {319, 219, 100, kDotExplicitLightness, kHarmonyAnalogous, 3, {255, 224, 211}, {249, 255, 211}, {255, 211, 235}, L"Apricot Trio"},
        {288, 292, 100, kDotExplicitLightness, kHarmonyAnalogous, 3, {255, 249, 229}, {239, 255, 229}, {255, 229, 231}, L"Buttercream Trio"},
        {38,  265, 99,  kDotExplicitLightness, kHarmonyAnalogous, 3, {222, 253, 235}, {222, 245, 253}, {235, 253, 222}, L"Mint Trio"},
        {17,  125, 99,  kDotExplicitLightness, kHarmonyAnalogous, 3, {220, 243, 252}, {224, 220, 252}, {220, 252, 234}, L"Cloud Trio"},
        {88,  36,  90,  kDotExplicitLightness, kHarmonyAnalogous, 3, {197, 198, 229}, {223, 197, 229}, {197, 225, 229}, L"Periwinkle Trio"},
    },
    // Page 4: Deep / Moody 1-Dot
    {
        {188, 53,  35, kDotExplicitLightness, kHarmonyFloating, 1, {78, 58, 90},   {}, {}, L"Deep Violet"},
        {244, 111, 41, kDotExplicitLightness, kHarmonyFloating, 1, {105, 53, 88},  {}, {}, L"Plum Wine"},
        {255, 170, 56, kDotExplicitLightness, kHarmonyFloating, 1, {143, 64, 66},  {}, {}, L"Burgundy"},
        {233, 199, 69, kDotExplicitLightness, kHarmonyFloating, 1, {177, 109, 64}, {}, {}, L"Burnt Ochre"},
        {232, 226, 84, kDotExplicitLightness, kHarmonyFloating, 1, {215, 179, 93}, {}, {}, L"Antique Gold"},
        {250, 299, 80, kDotExplicitLightness, kHarmonyFloating, 1, {205, 204, 164},{}, {}, L"Warm Sage"},
        {85,  275, 66, kDotExplicitLightness, kHarmonyFloating, 1, {122, 169, 130},{}, {}, L"Moss Green"},
        {112, 197, 38, kDotExplicitLightness, kHarmonyFloating, 1, {34, 97, 73},   {}, {}, L"Deep Pine"},
        {117, 136, 42, kDotExplicitLightness, kHarmonyFloating, 1, {38, 69, 107},  {}, {}, L"Midnight Blue"},
    },
    // Page 5: Deep / Moody 3-Dot Analogous Gradients
    {
        {188, 53,  35, kDotExplicitLightness, kHarmonyAnalogous, 3, {78, 58, 90},   {90, 58, 75},   {58, 65, 90},   L"Deep Violet Trio"},
        {244, 111, 41, kDotExplicitLightness, kHarmonyAnalogous, 3, {105, 53, 88},  {105, 61, 53},  {79, 53, 105},  L"Plum Wine Trio"},
        {255, 170, 56, kDotExplicitLightness, kHarmonyAnalogous, 3, {143, 64, 66},  {143, 128, 64}, {143, 64, 132}, L"Burgundy Trio"},
        {233, 199, 69, kDotExplicitLightness, kHarmonyAnalogous, 3, {177, 109, 64}, {151, 177, 64}, {177, 64, 113}, L"Ochre Trio"},
        {232, 226, 84, kDotExplicitLightness, kHarmonyAnalogous, 3, {215, 179, 93}, {149, 215, 93}, {215, 93, 109}, L"Gold Trio"},
        {250, 299, 80, kDotExplicitLightness, kHarmonyAnalogous, 3, {205, 204, 164},{172, 205, 164},{205, 170, 164},L"Sage Trio"},
        {85,  275, 66, kDotExplicitLightness, kHarmonyAnalogous, 3, {122, 169, 130},{122, 169, 169},{153, 169, 122},L"Moss Trio"},
        {112, 197, 38, kDotExplicitLightness, kHarmonyAnalogous, 3, {34, 97, 73},   {34, 68, 97},   {47, 97, 34},   L"Pine Trio"},
        {117, 136, 42, kDotExplicitLightness, kHarmonyAnalogous, 3, {38, 69, 107},  {64, 38, 107},  {38, 107, 87},  L"Midnight Trio"},
    },
    // Page 6: Monochrome Grayscale Steps
    {
        {340.0, 180, 90, kDotExplicitBlackWhite, kHarmonyFloating, 1, {230, 230, 230}, {}, {}, L"Mist White"},
        {337.5, 180, 88, kDotExplicitBlackWhite, kHarmonyFloating, 1, {224, 224, 224}, {}, {}, L"Silver"},
        {315.0, 180, 75, kDotExplicitBlackWhite, kHarmonyFloating, 1, {192, 192, 192}, {}, {}, L"Cloud Gray"},
        {292.5, 180, 63, kDotExplicitBlackWhite, kHarmonyFloating, 1, {160, 160, 160}, {}, {}, L"Pewter"},
        {270.0, 180, 50, kDotExplicitBlackWhite, kHarmonyFloating, 1, {128, 128, 128}, {}, {}, L"Neutral Gray"},
        {247.5, 180, 38, kDotExplicitBlackWhite, kHarmonyFloating, 1, {96, 96, 96},    {}, {}, L"Graphite"},
        {225.0, 180, 25, kDotExplicitBlackWhite, kHarmonyFloating, 1, {64, 64, 64},    {}, {}, L"Charcoal"},
        {202.5, 180, 13, kDotExplicitBlackWhite, kHarmonyFloating, 1, {32, 32, 32},    {}, {}, L"Obsidian"},
        {180.0, 180, 0,  kDotExplicitBlackWhite, kHarmonyFloating, 1, {8, 8, 8},       {}, {}, L"Noir"},
    },
};

const wchar_t* kPageNames[7] = {
    L"Vibrant",
    L"Vibrant Gradient",
    L"Pastel",
    L"Pastel Gradient",
    L"Deep",
    L"Deep Gradient",
    L"Monochrome",
};

std::atomic<bool> g_enabled{false};
// Effective theme mode (0=Auto/system, 1=Light, 2=Dark) published by the UI
// thread for the CDP web-theme worker; the worker must not query XAML/engine
// state (WinUI objects are thread-affine), so it only reads this atomic.
std::atomic<int> g_webThemeMode{0};
std::mutex g_cfgMutex;
std::wstring g_configPath;
std::map<std::wstring, ProfileTheme> g_profiles;

// ---- Zen Color Math & OKLab Blending ---------------------------------------

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
};

constexpr Rgb kDarkUnderlay{19, 19, 19};
constexpr Rgb kLightUnderlay{255, 255, 255};

winrt::Windows::UI::Color ToColor(Rgb c, uint8_t a = 255) {
    return winrt::Windows::UI::Color{a, c.r, c.g, c.b};
}

Rgb BlendRgbStruct(Rgb a, Rgb b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    auto mix = [t](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(x + (y - x) * t)), 0, 255));
    };
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b)};
}

winrt::Windows::UI::Color BlendRgb(winrt::Windows::UI::Color a,
                                   winrt::Windows::UI::Color b,
                                   double t) {
    return ToColor(BlendRgbStruct({a.R, a.G, a.B}, {b.R, b.G, b.B}, t));
}

double SrgbToLinear(double ch255) {
    double c = ch255 / 255.0;
    double a = std::abs(c);
    double sign = (c < 0.0) ? -1.0 : (c > 0.0 ? 1.0 : 0.0);
    return sign * (a <= 0.04045 ? a / 12.92 : std::pow((a + 0.055) / 1.055, 2.4));
}

uint8_t LinearToSrgbByte(double c) {
    double a = std::abs(c);
    double sign = (c < 0.0) ? -1.0 : (c > 0.0 ? 1.0 : 0.0);
    double g = sign * (a <= 0.0031308 ? a * 12.92 : 1.055 * std::pow(a, 1.0 / 2.4) - 0.055);
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(g * 255.0)), 0, 255));
}

void RgbToOklab(Rgb col, double& L, double& A, double& B) {
    double lr = SrgbToLinear(col.r);
    double lg = SrgbToLinear(col.g);
    double lb = SrgbToLinear(col.b);
    double l = std::cbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb);
    double m = std::cbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb);
    double s = std::cbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb);
    L = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    A = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    B = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
}

Rgb OklabToRgb(double labL, double labA, double labB) {
    double l = std::pow(labL + 0.3963377774 * labA + 0.2158037573 * labB, 3.0);
    double m = std::pow(labL - 0.1055613458 * labA - 0.0638541728 * labB, 3.0);
    double s = std::pow(labL - 0.0894841775 * labA - 1.2914855480 * labB, 3.0);
    double lr = +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    double lg = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    double lb = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
    return {LinearToSrgbByte(lr), LinearToSrgbByte(lg), LinearToSrgbByte(lb)};
}

Rgb MixInOklab(Rgb c1, Rgb c2, double t) {
    double L1, a1, b1, L2, a2, b2;
    RgbToOklab(c1, L1, a1, b1);
    RgbToOklab(c2, L2, a2, b2);
    return OklabToRgb(L1 + (L2 - L1) * t, a1 + (a2 - a1) * t, b1 + (b2 - b1) * t);
}

double HueToRgbComp(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

Rgb HslToRgbStruct(double h01, double s01, double l01) {
    s01 = std::clamp(s01, 0.0, 1.0);
    l01 = std::clamp(l01, 0.0, 1.0);
    double r, g, b;
    if (s01 <= 1e-6) {
        r = g = b = l01;
    } else {
        double q = l01 < 0.5 ? l01 * (1.0 + s01) : l01 + s01 - l01 * s01;
        double p = 2.0 * l01 - q;
        r = HueToRgbComp(p, q, h01 + 1.0 / 3.0);
        g = HueToRgbComp(p, q, h01);
        b = HueToRgbComp(p, q, h01 - 1.0 / 3.0);
    }
    auto byte = [](double x) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(x * 255.0)), 0, 255));
    };
    return {byte(r), byte(g), byte(b)};
}

void RgbToHslDeg(Rgb col, double& outHue, double& outSat, double& outLight) {
    double r = col.r / 255.0;
    double g = col.g / 255.0;
    double b = col.b / 255.0;
    double mx = (std::max)({r, g, b});
    double mn = (std::min)({r, g, b});
    double d = mx - mn;
    double h = 0.0;
    if (d > 1e-6) {
        if (mx == r) h = std::fmod((g - b) / d, 6.0);
        else if (mx == g) h = (b - r) / d + 2.0;
        else h = (r - g) / d + 4.0;
    }
    outHue = std::fmod(h * 60.0 + 360.0, 360.0);
    outLight = (mn + mx) * 0.5;
    outSat = (d <= 1e-6) ? 0.0 : d / (1.0 - std::abs(2.0 * outLight - 1.0));
}

Rgb HsbToRgbStruct(double hueDeg, double sat01, double bright01) {
    double h = std::fmod(std::fmod(hueDeg, 360.0) + 360.0, 360.0);
    sat01 = std::clamp(sat01, 0.0, 1.0);
    bright01 = std::clamp(bright01, 0.0, 1.0);
    double c = bright01 * sat01;
    double x = c * (1.0 - std::abs(std::fmod(h / 60.0, 2.0) - 1.0));
    double m = bright01 - c;
    double r = 0, g = 0, b = 0;
    int sector = static_cast<int>(h / 60.0) % 6;
    switch (sector) {
        case 0: r = c; g = x; b = 0; break;
        case 1: r = x; g = c; b = 0; break;
        case 2: r = 0; g = c; b = x; break;
        case 3: r = 0; g = x; b = c; break;
        case 4: r = x; g = 0; b = c; break;
        default: r = c; g = 0; b = x; break;
    }
    auto byte = [](double v) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v * 255.0)), 0, 255));
    };
    return {byte(r + m), byte(g + m), byte(b + m)};
}

Rgb GetColorFromPosition(double xRef, double yRef, uint8_t type, double& curLightness) {
    double dx = xRef - kRefCenter;
    double dy = yRef - kRefCenter;
    double dist = (std::min)(std::hypot(dx, dy), kRefRadius);
    double angle = std::atan2(dy, dx) * 180.0 / kPi;
    if (angle < 0.0) angle += 360.0;
    double normDist = 1.0 - (dist / kRefRadius);  // 1 at center, 0 at edge

    if (type == kDotExplicitBlackWhite) {
        double l = std::round((1.0 - normDist) * 100.0);
        uint8_t v = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(l * 2.55)), 0, 255));
        return {v, v, v};
    }
    if (type == kDotExplicitLightness) {
        return HsbToRgbStruct(angle, normDist, std::clamp(curLightness / 100.0, 0.0, 1.0));
    }
    double sat = 90.0 + (1.0 - normDist) * 10.0;
    double light = std::round((1.0 - normDist) * 100.0);
    curLightness = light;
    return HslToRgbStruct(angle / 360.0, sat / 100.0, light / 100.0);
}

Rgb ResolveDotRgb(const ThemeDot& d, double& curLightness) {
    if (d.hasExact) return {d.exactR, d.exactG, d.exactB};
    return GetColorFromPosition(d.x, d.y, d.type, curLightness);
}

void CalculateInitialPosition(Rgb col, double& outX, double& outY) {
    double hue = 0, sat = 0, light = 0;
    RgbToHslDeg(col, hue, sat, light);
    double rad = (hue / 360.0) * 2.0 * kPi;
    double r = kRefRadius * std::clamp(sat, 0.15, 0.95);
    outX = kRefCenter + r * std::cos(rad);
    outY = kRefCenter + r * std::sin(rad);
}

double RelativeLuminance(Rgb c) {
    auto ch = [](uint8_t u) -> double {
        double v = u / 255.0;
        return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * ch(c.r) + 0.7152 * ch(c.g) + 0.0722 * ch(c.b);
}

double ContrastRatio(Rgb a, Rgb b) {
    double l1 = RelativeLuminance(a);
    double l2 = RelativeLuminance(b);
    double mx = (std::max)(l1, l2);
    double mn = (std::min)(l1, l2);
    return (mx + 0.05) / (mn + 0.05);
}

double LayerIntensity(double opacity) {
    double range = kMaxOpacity - kMinOpacity;
    if (range <= 1e-6) return 1.0;
    return std::clamp((opacity - kMinOpacity) / range, 0.0, 1.0);
}

double LayerAlpha(double opacity) {
    double i = LayerIntensity(opacity);
    return kMinLayerAlpha + (kMaxLayerAlpha - kMinLayerAlpha) * (i * i);
}

bool ShouldBeDarkMode(Rgb accent, double opacity) {
    double alpha = LayerAlpha(opacity);
    Rgb bgDark = BlendRgbStruct(kDarkUnderlay, accent, alpha);
    Rgb darkTitle{245, 245, 247};
    Rgb lightTitle{24, 24, 28};
    // Match ZenGradientGenerator::shouldBeDarkMode contrast test
    double darkC = ContrastRatio(bgDark, BlendRgbStruct(bgDark, darkTitle, kTextOpacity));
    double lightC = ContrastRatio(bgDark, BlendRgbStruct(bgDark, lightTitle, kTextOpacity));
    // Also check if picked accent itself is very bright (e.g. high-lightness pastel)
    if (RelativeLuminance(accent) > 0.56 && alpha >= 0.45) return false;
    return darkC >= lightC;
}

// Forward declaration: calls the unhooked RegGetValueW once IAT hooks are
// installed so SystemPrefersDark() always reflects the real Windows theme.
static LSTATUS CallRealRegGetValueW(HKEY hKey, LPCWSTR lpSubKey, LPCWSTR lpValue, DWORD dwFlags,
                                    LPDWORD pdwType, void* pvData, LPDWORD pcbData);

// True when Windows itself is in dark app mode. This is what Dia follows
// natively, so it is the fallback for Auto and the value forced
// DWM immersive-dark mode returns to when no override is active.
bool SystemPrefersDark() {
    DWORD light = 0;
    DWORD cb = sizeof(light);
    if (CallRealRegGetValueW(HKEY_CURRENT_USER,
                             L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                             L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &cb) ==
        ERROR_SUCCESS) {
        return light == 0;
    }
    return true;
}

// ---- Scoped OS-theme view for THIS process only -----------------------------
// Dia's adaptive tab bar / omnibox / Chromium scheme key off the OS
// app-theme value (AppsUseLightTheme), read in-process via advapi32.
// Flipping the real registry value (earlier approach) changes Windows for
// every app — not acceptable. Instead, IAT-hook the registry/DWM reads in
// this process only: Dia and Chromium see the forced value, the system
// is untouched, and toggling is live via an atomic + a scoped
// WM_SETTINGCHANGE broadcast to Dia's own windows.
#pragma comment(lib, "psapi.lib")
#include <psapi.h>

// Minimal NT types for the Nt* registry hooks below (winternl.h cannot be
// included inside this anonymous namespace).
struct NtUnicodeString {
    USHORT Length;
    USHORT MaximumLength;
    wchar_t* Buffer;
};
struct NtObjectAttributes {
    ULONG Length;
    HANDLE RootDirectory;
    NtUnicodeString* ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
};
enum NtKeyValueInfoClass : int {
    NtKeyValueBasicInformation = 0,
    NtKeyValuePartialInformation = 1,
    NtKeyValuePartialAlign64Information = 2,
    NtKeyValueFullInformation = 5,
    NtKeyValueFullAlign64Information = 6,
};
struct NtKeyValuePartialInfo {
    ULONG TitleIndex;
    ULONG Type;
    ULONG DataLength;
    UCHAR Data[1];
};
struct NtKeyValueFullInfo {
    ULONG TitleIndex;
    ULONG Type;
    ULONG DataOffset;
    ULONG DataLength;
    ULONG NameLength;
    UCHAR Name[1];
};

static std::atomic<int> g_forcedOsTheme{-1};  // -1 pass-through, 0 dark, 1 light

using FnRegQueryValueExW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnRegQueryValueExA = LSTATUS(WINAPI*)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnRegGetValueW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, void*, LPDWORD);
using FnRegOpenKeyExW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
using FnRegOpenKeyExA = LSTATUS(WINAPI*)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
using FnRegOpenKeyTransactedW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY, HANDLE, HANDLE);
using FnRegCloseKey = LSTATUS(WINAPI*)(HKEY);
using FnDwmGetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, void*, DWORD);

static FnRegQueryValueExW g_origRegQueryValueExW = nullptr;
static FnRegQueryValueExA g_origRegQueryValueExA = nullptr;
static FnRegGetValueW g_origRegGetValueW = nullptr;
static FnRegOpenKeyExW g_origRegOpenKeyExW = nullptr;
static FnRegOpenKeyExA g_origRegOpenKeyExA = nullptr;
static FnRegOpenKeyTransactedW g_origRegOpenKeyTransactedW = nullptr;
static FnRegCloseKey g_origRegCloseKey = nullptr;
static FnDwmGetWindowAttribute g_origDwmGetWindowAttribute = nullptr;

static thread_local bool t_bypassOsThemeHook = false;

static LSTATUS CallRealRegGetValueW(HKEY hKey, LPCWSTR lpSubKey, LPCWSTR lpValue, DWORD dwFlags,
                                    LPDWORD pdwType, void* pvData, LPDWORD pcbData) {
    bool prev = t_bypassOsThemeHook;
    t_bypassOsThemeHook = true;
    LSTATUS st = g_origRegGetValueW
                     ? g_origRegGetValueW(hKey, lpSubKey, lpValue, dwFlags, pdwType, pvData, pcbData)
                     : RegGetValueW(hKey, lpSubKey, lpValue, dwFlags, pdwType, pvData, pcbData);
    t_bypassOsThemeHook = prev;
    return st;
}

static std::mutex g_themeKeyMx;
static std::set<HKEY> g_personalizeKeys;
static std::atomic<size_t> g_personalizeKeyCount{0};

static bool ContainsAsciiNoCaseLenW(const wchar_t* hay, size_t hayLen,
                                    const wchar_t* needle, size_t needleLen) {
    if (!hay || needleLen == 0 || hayLen < needleLen) return false;
    const size_t limit = hayLen - needleLen;
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needleLen; ++j) {
            wchar_t a = hay[i + j];
            wchar_t b = needle[j];
            if (a >= L'A' && a <= L'Z') a += (L'a' - L'A');
            if (a != b) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

static bool EqualsAsciiNoCaseLenW(const wchar_t* s, size_t len,
                                  const wchar_t* needle, size_t needleLen) {
    if (!s || len != needleLen) return false;
    for (size_t i = 0; i < needleLen; ++i) {
        wchar_t a = s[i];
        if (a >= L'A' && a <= L'Z') a += (L'a' - L'A');
        if (a != needle[i]) return false;
    }
    return true;
}

static bool IsThemeRegValueW(const wchar_t* name) {
    if (!name) return false;
    return _wcsicmp(name, L"AppsUseLightTheme") == 0 ||
           _wcsicmp(name, L"SystemUsesLightTheme") == 0;
}

static bool IsThemeRegValueA(const char* name) {
    if (!name) return false;
    return _stricmp(name, "AppsUseLightTheme") == 0 ||
           _stricmp(name, "SystemUsesLightTheme") == 0;
}

static bool SubKeyIsPersonalize(const wchar_t* sub) {
    if (!sub || !*sub) return false;
    static constexpr wchar_t kNeedle[] = L"themes\\personalize";
    return ContainsAsciiNoCaseLenW(sub, wcslen(sub), kNeedle, _countof(kNeedle) - 1);
}

static bool SubKeyIsPersonalizeA(const char* sub) {
    if (!sub || !*sub) return false;
    static constexpr char kNeedle[] = "themes\\personalize";
    constexpr size_t needleLen = sizeof(kNeedle) - 1;
    const size_t hayLen = strlen(sub);
    if (hayLen < needleLen) return false;
    const size_t limit = hayLen - needleLen;
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needleLen; ++j) {
            unsigned char a = static_cast<unsigned char>(sub[i + j]);
            if (a >= 'A' && a <= 'Z') a += ('a' - 'A');
            if (static_cast<char>(a) != kNeedle[j]) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

static void TrackPersonalizeKey(HKEY hKey) {
    std::lock_guard<std::mutex> lk(g_themeKeyMx);
    if (g_personalizeKeys.insert(hKey).second) {
        g_personalizeKeyCount.store(g_personalizeKeys.size(), std::memory_order_relaxed);
    }
}

static LSTATUS WINAPI HookRegOpenKeyExW(HKEY hKey, LPCWSTR lpSubKey, DWORD ulOptions,
                                         REGSAM samDesired, PHKEY phkResult) {
    LSTATUS st = g_origRegOpenKeyExW(hKey, lpSubKey, ulOptions, samDesired, phkResult);
    if (st == ERROR_SUCCESS && phkResult && *phkResult && SubKeyIsPersonalize(lpSubKey)) {
        TrackPersonalizeKey(*phkResult);
    }
    return st;
}

static LSTATUS WINAPI HookRegOpenKeyExA(HKEY hKey, LPCSTR lpSubKey, DWORD ulOptions,
                                         REGSAM samDesired, PHKEY phkResult) {
    LSTATUS st = g_origRegOpenKeyExA(hKey, lpSubKey, ulOptions, samDesired, phkResult);
    if (st == ERROR_SUCCESS && phkResult && *phkResult && SubKeyIsPersonalizeA(lpSubKey)) {
        TrackPersonalizeKey(*phkResult);
    }
    return st;
}

static LSTATUS WINAPI HookRegOpenKeyTransactedW(HKEY hKey, LPCWSTR lpSubKey, DWORD ulOptions,
                                                 REGSAM samDesired, PHKEY phkResult, HANDLE hTransaction,
                                                 HANDLE reserved) {
    LSTATUS st = g_origRegOpenKeyTransactedW(hKey, lpSubKey, ulOptions, samDesired, phkResult,
                                             hTransaction, reserved);
    if (st == ERROR_SUCCESS && phkResult && *phkResult && SubKeyIsPersonalize(lpSubKey)) {
        TrackPersonalizeKey(*phkResult);
    }
    return st;
}

static bool IsPersonalizeKey(HKEY hKey) {
    if (g_personalizeKeyCount.load(std::memory_order_relaxed) == 0) return false;
    std::lock_guard<std::mutex> lk(g_themeKeyMx);
    return g_personalizeKeys.find(hKey) != g_personalizeKeys.end();
}

static LSTATUS WINAPI HookRegCloseKey(HKEY hKey) {
    if (hKey && g_personalizeKeyCount.load(std::memory_order_relaxed) != 0) {
        std::lock_guard<std::mutex> lk(g_themeKeyMx);
        if (g_personalizeKeys.erase(hKey) > 0) {
            g_personalizeKeyCount.store(g_personalizeKeys.size(), std::memory_order_relaxed);
        }
    }
    return g_origRegCloseKey(hKey);
}

static LSTATUS WINAPI HookRegQueryValueExW(HKEY hKey, LPCWSTR lpValueName, LPDWORD lpReserved,
                                           LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    LSTATUS st = g_origRegQueryValueExW(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData);
    int forced = t_bypassOsThemeHook ? -1 : g_forcedOsTheme.load();
    if (st == ERROR_SUCCESS && forced >= 0 && IsThemeRegValueW(lpValueName) &&
        IsPersonalizeKey(hKey) && lpData && lpcbData && *lpcbData >= sizeof(DWORD)) {
        *reinterpret_cast<DWORD*>(lpData) = static_cast<DWORD>(forced);
        *lpcbData = sizeof(DWORD);
        if (lpType) *lpType = REG_DWORD;
    }
    return st;
}

static LSTATUS WINAPI HookRegQueryValueExA(HKEY hKey, LPCSTR lpValueName, LPDWORD lpReserved,
                                           LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    LSTATUS st = g_origRegQueryValueExA(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData);
    int forced = t_bypassOsThemeHook ? -1 : g_forcedOsTheme.load();
    if (st == ERROR_SUCCESS && forced >= 0 && IsThemeRegValueA(lpValueName) &&
        IsPersonalizeKey(hKey) && lpData && lpcbData && *lpcbData >= sizeof(DWORD)) {
        *reinterpret_cast<DWORD*>(lpData) = static_cast<DWORD>(forced);
        *lpcbData = sizeof(DWORD);
        if (lpType) *lpType = REG_DWORD;
    }
    return st;
}

static LSTATUS WINAPI HookRegGetValueW(HKEY hKey, LPCWSTR lpSubKey, LPCWSTR lpValue, DWORD dwFlags,
                                       LPDWORD pdwType, void* pvData, LPDWORD pcbData) {
    LSTATUS st = g_origRegGetValueW(hKey, lpSubKey, lpValue, dwFlags, pdwType, pvData, pcbData);
    int forced = t_bypassOsThemeHook ? -1 : g_forcedOsTheme.load();
    if (st == ERROR_SUCCESS && forced >= 0 && IsThemeRegValueW(lpValue) &&
        (SubKeyIsPersonalize(lpSubKey) || IsPersonalizeKey(hKey)) && pvData &&
        pcbData && *pcbData >= sizeof(DWORD)) {
        *reinterpret_cast<DWORD*>(pvData) = static_cast<DWORD>(forced);
        *pcbData = sizeof(DWORD);
        if (pdwType) *pdwType = REG_DWORD;
    }
    return st;
}

static HRESULT WINAPI HookDwmGetWindowAttribute(HWND hwnd, DWORD dwAttribute, void* pvAttribute,
                                                DWORD cbAttribute) {
    HRESULT hr = g_origDwmGetWindowAttribute(hwnd, dwAttribute, pvAttribute, cbAttribute);
    int forced = g_forcedOsTheme.load();
    if (hr == S_OK && forced >= 0 && dwAttribute == 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */ &&
        pvAttribute && cbAttribute >= sizeof(int)) {
        *reinterpret_cast<int*>(pvAttribute) = forced ? 0 : 1;
    }
    return hr;
}

static bool PatchIat(HMODULE mod, const char* dllName, const char* funcName, void* hookFn,
                     void** origSlot) {
    auto patch = [&](HMODULE m) -> bool {
        BYTE* base = reinterpret_cast<BYTE*>(m);
        __try {
            auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
            auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
            auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
            if (!dir.VirtualAddress || !dir.Size) return false;
            auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
            for (; desc->Name; ++desc) {
                const char* dll = reinterpret_cast<const char*>(base + desc->Name);
                if (_stricmp(dll, dllName) != 0) continue;
                auto* ilt = reinterpret_cast<IMAGE_THUNK_DATA64*>(base +
                    (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
                auto* iat = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);
                for (; ilt->u1.AddressOfData; ++ilt, ++iat) {
                    if (ilt->u1.Ordinal & IMAGE_ORDINAL_FLAG64) continue;
                    auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + ilt->u1.AddressOfData);
                    if (strcmp(reinterpret_cast<const char*>(ibn->Name), funcName) != 0) continue;
                    if (!*origSlot) *origSlot = reinterpret_cast<void*>(iat->u1.Function);
                    DWORD old = 0;
                    if (!VirtualProtect(&iat->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) {
                        return false;
                    }
                    iat->u1.Function = reinterpret_cast<ULONGLONG>(hookFn);
                    DWORD tmp = 0;
                    VirtualProtect(&iat->u1.Function, sizeof(void*), old, &tmp);
                    FlushInstructionCache(GetCurrentProcess(), &iat->u1.Function, sizeof(void*));
                    return true;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        return false;
    };
    return patch(mod);
}

using NtStatus = LONG;
using FnNtOpenKey = NtStatus(NTAPI*)(PHANDLE, ACCESS_MASK, NtObjectAttributes*);
using FnNtOpenKeyEx = NtStatus(NTAPI*)(PHANDLE, ACCESS_MASK, NtObjectAttributes*, ULONG);
using FnNtQueryValueKey = NtStatus(NTAPI*)(HANDLE, NtUnicodeString*, NtKeyValueInfoClass, PVOID,
                                           ULONG, PULONG);
using FnSHRegGetValueW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, void*, LPDWORD);

static FnNtOpenKey g_origNtOpenKey = nullptr;
static FnNtOpenKeyEx g_origNtOpenKeyEx = nullptr;
static FnNtQueryValueKey g_origNtQueryValueKey = nullptr;
static FnSHRegGetValueW g_origSHRegGetValueW = nullptr;

static bool UnicodeIsPersonalize(const NtUnicodeString* name, HANDLE rootDir) {
    if (!name || !name->Buffer || name->Length == 0) return false;
    const size_t len = name->Length / sizeof(wchar_t);
    static constexpr wchar_t kFullNeedle[] = L"themes\\personalize";
    static constexpr wchar_t kLeafNeedle[] = L"personalize";
    if (ContainsAsciiNoCaseLenW(name->Buffer, len, kFullNeedle, _countof(kFullNeedle) - 1)) return true;
    if (rootDir && EqualsAsciiNoCaseLenW(name->Buffer, len, kLeafNeedle, _countof(kLeafNeedle) - 1) &&
        IsPersonalizeKey(reinterpret_cast<HKEY>(rootDir))) return true;
    return false;
}

static NtStatus NTAPI HookNtOpenKey(PHANDLE KeyHandle, ACCESS_MASK DesiredAccess,
                                    NtObjectAttributes* ObjectAttributes) {
    NtStatus st = g_origNtOpenKey(KeyHandle, DesiredAccess, ObjectAttributes);
    if (st == 0 && KeyHandle && *KeyHandle && ObjectAttributes &&
        UnicodeIsPersonalize(ObjectAttributes->ObjectName, ObjectAttributes->RootDirectory)) {
        TrackPersonalizeKey(reinterpret_cast<HKEY>(*KeyHandle));
    }
    return st;
}

static NtStatus NTAPI HookNtOpenKeyEx(PHANDLE KeyHandle, ACCESS_MASK DesiredAccess,
                                      NtObjectAttributes* ObjectAttributes, ULONG OpenOptions) {
    NtStatus st = g_origNtOpenKeyEx(KeyHandle, DesiredAccess, ObjectAttributes, OpenOptions);
    if (st == 0 && KeyHandle && *KeyHandle && ObjectAttributes &&
        UnicodeIsPersonalize(ObjectAttributes->ObjectName, ObjectAttributes->RootDirectory)) {
        TrackPersonalizeKey(reinterpret_cast<HKEY>(*KeyHandle));
    }
    return st;
}

static NtStatus NTAPI HookNtQueryValueKey(HANDLE KeyHandle, NtUnicodeString* ValueName,
                                          NtKeyValueInfoClass KeyValueInformationClass,
                                          PVOID KeyValueInformation, ULONG Length,
                                          PULONG ResultLength) {
    NtStatus st = g_origNtQueryValueKey(KeyHandle, ValueName, KeyValueInformationClass,
                                        KeyValueInformation, Length, ResultLength);
    int forced = t_bypassOsThemeHook ? -1 : g_forcedOsTheme.load();
    if (st != 0 || forced < 0 || !ValueName || !ValueName->Buffer || !KeyValueInformation) return st;
    std::wstring vn(ValueName->Buffer, ValueName->Length / sizeof(wchar_t));
    if (!IsThemeRegValueW(vn.c_str())) return st;
    if (!IsPersonalizeKey(reinterpret_cast<HKEY>(KeyHandle))) return st;
    if (KeyValueInformationClass == NtKeyValuePartialInformation ||
        KeyValueInformationClass == NtKeyValuePartialAlign64Information) {
        auto* info = reinterpret_cast<NtKeyValuePartialInfo*>(KeyValueInformation);
        if (info->Type == REG_DWORD && info->DataLength >= sizeof(DWORD)) {
            *reinterpret_cast<DWORD*>(info->Data) = static_cast<DWORD>(forced);
        }
    } else if (KeyValueInformationClass == NtKeyValueFullInformation ||
               KeyValueInformationClass == NtKeyValueFullAlign64Information) {
        auto* info = reinterpret_cast<NtKeyValueFullInfo*>(KeyValueInformation);
        if (info->Type == REG_DWORD && info->DataLength >= sizeof(DWORD)) {
            *reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(info) + info->DataOffset) =
                static_cast<DWORD>(forced);
        }
    }
    return st;
}

static LSTATUS WINAPI HookSHRegGetValueW(HKEY hKey, LPCWSTR lpSubKey, LPCWSTR lpValue,
                                         DWORD dwFlags, void* pvData, LPDWORD pcbData) {
    LSTATUS st = g_origSHRegGetValueW(hKey, lpSubKey, lpValue, dwFlags, pvData, pcbData);
    int forced = g_forcedOsTheme.load();
    if (st == ERROR_SUCCESS && forced >= 0 && IsThemeRegValueW(lpValue) &&
        (SubKeyIsPersonalize(lpSubKey) || IsPersonalizeKey(hKey)) && pvData &&
        pcbData && *pcbData >= sizeof(DWORD)) {
        *reinterpret_cast<DWORD*>(pvData) = static_cast<DWORD>(forced);
        *pcbData = sizeof(DWORD);
    }
    return st;
}

static std::mutex g_patchMx;
static std::set<HMODULE> g_patchedMods;

// UISettings.GetColorValue vtable patch: Dia's shell queries system theme
// colors through UISettings (values come from the system theme service,
// which is why registry IAT hooks above changed nothing). Patching the
// shared class vtable slot (IUnknown3 + IInspectable3 + GetColorValue = 6)
// in this process only makes Dia see forced light/dark system colors;
// Dia's own native adaptation then does the rest.
using FnGetColorValue = int32_t(STDMETHODCALLTYPE*)(void*, int32_t, winrt::Windows::UI::Color*);
static FnGetColorValue g_origGetColorValue = nullptr;

static int32_t STDMETHODCALLTYPE HookGetColorValue(void* self, int32_t type,
                                                    winrt::Windows::UI::Color* result) {
    int32_t hr = g_origGetColorValue(self, type, result);
    int forced = g_forcedOsTheme.load();
    if (hr == 0 && forced >= 0 && result) {
        if (type == 0) {  // Background
            *result = forced ? winrt::Windows::UI::Color{255, 255, 255, 255}
                             : winrt::Windows::UI::Color{255, 0, 0, 0};
        } else if (type == 1) {  // Foreground
            *result = forced ? winrt::Windows::UI::Color{255, 0, 0, 0}
                             : winrt::Windows::UI::Color{255, 255, 255, 255};
        }
        static std::atomic<uint32_t> s_loggedTypes{0};
        if (type >= 0 && type < 32) {
            uint32_t bit = 1u << static_cast<uint32_t>(type);
            if ((s_loggedTypes.fetch_or(bit) & bit) == 0) {
                Log("advancedColors: UISettings.GetColorValue(type=%d) -> forced=%d (%u,%u,%u,%u)",
                    type, forced, result->A, result->R, result->G, result->B);
            }
        }
    }
    return hr;
}

static void EnsureUISettingsHook() {
    static std::once_flag s_once;
    std::call_once(s_once, []() {
        try {
            winrt::Windows::UI::ViewManagement::UISettings settings;
            static winrt::Windows::UI::ViewManagement::UISettings s_keepAlive = settings;
            void* abi = winrt::get_abi(settings);
            if (!abi) return;
            void*** vtbl = reinterpret_cast<void***>(abi);
            void** slot = &(*vtbl)[6];
            g_origGetColorValue = reinterpret_cast<FnGetColorValue>(*slot);
            DWORD old = 0;
            if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
                *slot = reinterpret_cast<void*>(&HookGetColorValue);
                DWORD tmp = 0;
                VirtualProtect(slot, sizeof(void*), old, &tmp);
                FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
                Log("advancedColors: UISettings.GetColorValue hooked (orig=%p)",
                    (void*)g_origGetColorValue);
            }
        } catch (...) {}
    });
}

static void PatchAllModules() {
    HMODULE selfMod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&PatchAllModules), &selfMod);

    HMODULE mods[1024]{};
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) return;
    DWORD count = needed / sizeof(HMODULE);
    if (count > 1024) count = 1024;
    struct ApiHook {
        const char* dll;
        const char* fn;
        void* hook;
        void** orig;
    };
    const ApiHook hooks[] = {
        {"advapi32.dll", "RegQueryValueExW", reinterpret_cast<void*>(&HookRegQueryValueExW),
         reinterpret_cast<void**>(&g_origRegQueryValueExW)},
        {"advapi32.dll", "RegQueryValueExA", reinterpret_cast<void*>(&HookRegQueryValueExA),
         reinterpret_cast<void**>(&g_origRegQueryValueExA)},
        {"advapi32.dll", "RegGetValueW", reinterpret_cast<void*>(&HookRegGetValueW),
         reinterpret_cast<void**>(&g_origRegGetValueW)},
        {"advapi32.dll", "RegOpenKeyExW", reinterpret_cast<void*>(&HookRegOpenKeyExW),
         reinterpret_cast<void**>(&g_origRegOpenKeyExW)},
        {"advapi32.dll", "RegOpenKeyExA", reinterpret_cast<void*>(&HookRegOpenKeyExA),
         reinterpret_cast<void**>(&g_origRegOpenKeyExA)},
        {"advapi32.dll", "RegOpenKeyTransactedW",
         reinterpret_cast<void*>(&HookRegOpenKeyTransactedW),
         reinterpret_cast<void**>(&g_origRegOpenKeyTransactedW)},
        {"advapi32.dll", "RegCloseKey", reinterpret_cast<void*>(&HookRegCloseKey),
         reinterpret_cast<void**>(&g_origRegCloseKey)},
        // Microsoft.UI.Windowing.Core.dll and Microsoft.UI.Windowing.dll import
        // registry APIs through the API-set forwarders rather than advapi32.dll.
        {"api-ms-win-core-registry-l1-1-0.dll", "RegQueryValueExW",
         reinterpret_cast<void*>(&HookRegQueryValueExW),
         reinterpret_cast<void**>(&g_origRegQueryValueExW)},
        {"api-ms-win-core-registry-l1-1-0.dll", "RegGetValueW",
         reinterpret_cast<void*>(&HookRegGetValueW),
         reinterpret_cast<void**>(&g_origRegGetValueW)},
        {"api-ms-win-core-registry-l1-1-0.dll", "RegOpenKeyExW",
         reinterpret_cast<void*>(&HookRegOpenKeyExW),
         reinterpret_cast<void**>(&g_origRegOpenKeyExW)},
        {"api-ms-win-core-registry-l1-1-0.dll", "RegCloseKey",
         reinterpret_cast<void*>(&HookRegCloseKey),
         reinterpret_cast<void**>(&g_origRegCloseKey)},
        {"api-ms-win-core-registry-l1-1-1.dll", "RegGetValueW",
         reinterpret_cast<void*>(&HookRegGetValueW),
         reinterpret_cast<void**>(&g_origRegGetValueW)},
        {"api-ms-win-core-registry-l1-1-1.dll", "RegQueryValueExW",
         reinterpret_cast<void*>(&HookRegQueryValueExW),
         reinterpret_cast<void**>(&g_origRegQueryValueExW)},
        {"dwmapi.dll", "DwmGetWindowAttribute",
         reinterpret_cast<void*>(&HookDwmGetWindowAttribute),
         reinterpret_cast<void**>(&g_origDwmGetWindowAttribute)},
        {"ntdll.dll", "NtOpenKey", reinterpret_cast<void*>(&HookNtOpenKey),
         reinterpret_cast<void**>(&g_origNtOpenKey)},
        {"ntdll.dll", "NtOpenKeyEx", reinterpret_cast<void*>(&HookNtOpenKeyEx),
         reinterpret_cast<void**>(&g_origNtOpenKeyEx)},
        {"ntdll.dll", "NtQueryValueKey", reinterpret_cast<void*>(&HookNtQueryValueKey),
         reinterpret_cast<void**>(&g_origNtQueryValueKey)},
        {"shlwapi.dll", "SHRegGetValueW", reinterpret_cast<void*>(&HookSHRegGetValueW),
         reinterpret_cast<void**>(&g_origSHRegGetValueW)},
    };
    std::lock_guard<std::mutex> lk(g_patchMx);
    int newly = 0;
    for (DWORD i = 0; i < count; ++i) {
        if (mods[i] == selfMod) continue;  // keep our own SystemPrefersDark() unspoofed
        if (g_patchedMods.find(mods[i]) != g_patchedMods.end()) continue;
        g_patchedMods.insert(mods[i]);
        ++newly;
        for (const auto& h : hooks) {
            PatchIat(mods[i], h.dll, h.fn, h.hook, h.orig);
        }
    }
    if (newly > 0) {
        Log("advancedColors: scoped OS-theme hooks patched %d modules (ntQuery=%p)",
            newly, (void*)g_origNtQueryValueKey);
    }
}

static void EnsureOsThemeHooks() {
    static std::once_flag s_once;
    std::call_once(s_once, []() {
        PatchAllModules();
        Log("advancedColors: scoped OS-theme hooks installed (query=%p get=%p open=%p close=%p dwm=%p ntQuery=%p)",
            (void*)g_origRegQueryValueExW, (void*)g_origRegGetValueW,
            (void*)g_origRegOpenKeyExW, (void*)g_origRegCloseKey,
            (void*)g_origDwmGetWindowAttribute, (void*)g_origNtQueryValueKey);
    });
}

// Per-process Win32/uxtheme app mode (Windows 10 1903+/11 undocumented ordinals).
// Flips ShouldAppsUseDarkMode() and Win32 menus/dialogs for this process only
// without modifying the Windows registry or affecting other apps.
static void ApplyUxThemeAppMode(int wantOs) {
    static std::once_flag s_once;
    static int(WINAPI * s_setPreferredAppMode)(int) = nullptr;
    static void(WINAPI * s_flushMenuThemes)() = nullptr;
    static void(WINAPI * s_refreshImmersive)() = nullptr;
    static bool(WINAPI * s_shouldAppsUseDark)() = nullptr;
    std::call_once(s_once, []() {
        HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
        if (!ux) ux = LoadLibraryW(L"uxtheme.dll");
        if (!ux) return;
        s_setPreferredAppMode = reinterpret_cast<int(WINAPI*)(int)>(
            GetProcAddress(ux, MAKEINTRESOURCEA(135)));
        s_flushMenuThemes = reinterpret_cast<void(WINAPI*)()>(
            GetProcAddress(ux, MAKEINTRESOURCEA(136)));
        s_refreshImmersive = reinterpret_cast<void(WINAPI*)()>(
            GetProcAddress(ux, MAKEINTRESOURCEA(104)));
        s_shouldAppsUseDark = reinterpret_cast<bool(WINAPI*)()>(
            GetProcAddress(ux, MAKEINTRESOURCEA(132)));
        Log("advancedColors: uxtheme resolved (setAppMode=%p flush=%p refresh=%p shouldDark=%p)",
            (void*)s_setPreferredAppMode, (void*)s_flushMenuThemes,
            (void*)s_refreshImmersive, (void*)s_shouldAppsUseDark);
    });
    // PreferredAppMode: 0 = Default, 1 = AllowDark, 2 = ForceDark, 3 = ForceLight
    int appMode = (wantOs == 1) ? 3 : (wantOs == 0) ? 2 : 0;
    int prevMode = s_setPreferredAppMode ? s_setPreferredAppMode(appMode) : -1;
    if (s_refreshImmersive) s_refreshImmersive();
    if (s_flushMenuThemes) s_flushMenuThemes();
    bool nowDark = s_shouldAppsUseDark ? s_shouldAppsUseDark() : false;
    Log("advancedColors: uxtheme appMode %d -> %d (ShouldAppsUseDarkMode=%d)",
        prevMode, appMode, nowDark ? 1 : 0);
}

static void BroadcastThemeChangeToOwnWindows(bool onlyUnseen) {
    static std::mutex s_notifiedMx;
    static std::set<HWND> s_notifiedHwnds;
    if (!onlyUnseen) {
        std::lock_guard<std::mutex> lk(s_notifiedMx);
        s_notifiedHwnds.clear();
    }
    std::vector<HWND> targets;
    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == GetCurrentProcessId()) {
                reinterpret_cast<std::vector<HWND>*>(lp)->push_back(hwnd);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&targets));
    for (HWND hwnd : targets) {
        if (onlyUnseen) {
            std::lock_guard<std::mutex> lk(s_notifiedMx);
            if (s_notifiedHwnds.count(hwnd)) continue;
            s_notifiedHwnds.insert(hwnd);
        } else {
            std::lock_guard<std::mutex> lk(s_notifiedMx);
            s_notifiedHwnds.insert(hwnd);
        }
        SendMessageTimeoutW(hwnd, WM_SETTINGCHANGE, 0,
                            reinterpret_cast<LPARAM>(L"ImmersiveColorSet"),
                            SMTO_ABORTIFHUNG, 500, nullptr);
    }
}

// Sets the process-wide WinUI Application theme, exactly as a Windows
// light/dark system theme would: every XamlRoot (main window, Settings
// window, flyouts/popups created later) whose elements inherit the theme
// resolves Light/Dark together, including ThemeResource brushes and
// ActualTheme. WinUI3's ApplicationTheme has no Default value, so
// System/Auto resolves to the current Windows preference.
void ApplyApplicationTheme(int effMode) {
    static std::recursive_mutex s_mx;
    std::lock_guard<std::recursive_mutex> lock(s_mx);

    // Install scoped in-process OS-theme hooks (registry/NT/DWM/UISettings)
    // before flipping Application.RequestedTheme so listeners that fire
    // immediately on theme change already see the forced value.
    EnsureOsThemeHooks();
    EnsureUISettingsHook();

    int wantOs = (effMode == 1) ? 1 : (effMode == 2) ? 0 : -1;
    int prevOs = g_forcedOsTheme.exchange(wantOs);
    bool changed = (prevOs != wantOs);

    if (changed) {
        if (wantOs >= 0) PatchAllModules();
        ApplyUxThemeAppMode(wantOs);
    } else if (wantOs >= 0) {
        static std::atomic<int> s_rescanTick{0};
        if ((s_rescanTick.fetch_add(1) % 50) == 0) {
            PatchAllModules();
        }
    }

    try {
        auto app = mux::Application::Current();
        if (app) {
            mux::ApplicationTheme want = (effMode == 1)   ? mux::ApplicationTheme::Light
                                         : (effMode == 2) ? mux::ApplicationTheme::Dark
                                                          : (SystemPrefersDark()
                                                                 ? mux::ApplicationTheme::Dark
                                                                 : mux::ApplicationTheme::Light);
            auto curApp = app.RequestedTheme();
            if (curApp != want) {
                try {
                    app.RequestedTheme(want);
                    auto afterApp = app.RequestedTheme();
                    static int s_lastAppLog = -1;
                    int tag = (static_cast<int>(curApp) << 8) | (static_cast<int>(want) << 4) | static_cast<int>(afterApp);
                    if (tag != s_lastAppLog) {
                        s_lastAppLog = tag;
                        Log("advancedColors: Application.RequestedTheme %d -> want %d, after %d",
                            static_cast<int>(curApp), static_cast<int>(want), static_cast<int>(afterApp));
                    }
                } catch (winrt::hresult_error const& e) {
                    static HRESULT s_lastHr = S_OK;
                    if (e.code() != s_lastHr) {
                        s_lastHr = e.code();
                        Log("advancedColors: Application.RequestedTheme(%d) threw 0x%08lx",
                            static_cast<int>(want), static_cast<unsigned long>(e.code()));
                    }
                }
            }
        }
    } catch (...) {}

    // Notify Dia's own windows only (never HWND_BROADCAST) so WinUI/Chromium
    // listeners re-read through our in-process hooks without touching Windows.
    if (changed) {
        BroadcastThemeChangeToOwnWindows(false);
        Log("advancedColors: scoped OS theme for Dia -> %d (mode %d)", wantOs, effMode);
    } else if (wantOs >= 0) {
        BroadcastThemeChangeToOwnWindows(true);
    }
}

bool EffectiveIsDark(const ProfileTheme& cfg) {
    if (cfg.themeMode == 1) return false;
    if (cfg.themeMode == 2) return true;
    if (cfg.active && cfg.hasCustomColor && !cfg.dots.empty()) {
        double tmpL = cfg.lightness;
        Rgb primary = ResolveDotRgb(cfg.dots[0], tmpL);
        return ShouldBeDarkMode(primary, cfg.opacity);
    }
    try {
        auto t = mux::Application::Current().RequestedTheme();
        if (t == mux::ApplicationTheme::Dark) return true;
        if (t == mux::ApplicationTheme::Light) return false;
    } catch (...) {}
    return SystemPrefersDark();
}

void HarmonyAnglesFor(uint8_t harmony, std::vector<double>& outAngles) {
    outAngles.clear();
    switch (harmony) {
        case kHarmonySingleAnalogous: outAngles = {310.0}; break;
        case kHarmonyComplementary: outAngles = {180.0}; break;
        case kHarmonyAnalogous: outAngles = {50.0, 310.0}; break;
        case kHarmonySplitComplementary: outAngles = {150.0, 210.0}; break;
        case kHarmonyTriadic: outAngles = {120.0, 240.0}; break;
        default: break;
    }
}

void RecomputeHarmonyDots(ProfileTheme& cfg) {
    if (cfg.dots.empty()) {
        cfg.harmony = kHarmonyFloating;
        return;
    }
    if (cfg.dots.size() == 1) {
        cfg.harmony = kHarmonyFloating;
        return;
    }
    if (cfg.harmony == kHarmonyFloating) return;

    std::vector<double> angles;
    HarmonyAnglesFor(cfg.harmony, angles);
    if (angles.empty()) return;

    const ThemeDot& primary = cfg.dots[0];
    double dx = primary.x - kRefCenter;
    double dy = primary.y - kRefCenter;
    double baseAngle = std::fmod(std::atan2(dy, dx) * 180.0 / kPi + 360.0, 360.0);
    double dist = (std::min)(std::hypot(dx, dy), kRefRadius);

    size_t wantTotal = (std::min)(static_cast<size_t>(kMaxDots), angles.size() + 1);
    cfg.dots.resize(wantTotal);
    for (size_t i = 0; i + 1 < wantTotal; ++i) {
        double aDeg = std::fmod(baseAngle + angles[i], 360.0);
        double rad = aDeg * kPi / 180.0;
        ThemeDot& d = cfg.dots[i + 1];
        d.x = kRefCenter + dist * std::cos(rad);
        d.y = kRefCenter + dist * std::sin(rad);
        d.type = primary.type;
        d.hasExact = false;
    }
}

struct ComputedPalette {
    winrt::Windows::UI::Color top{};
    winrt::Windows::UI::Color bottom{};
    winrt::Windows::UI::Color pill{};
    winrt::Windows::UI::Color toolbar{};
    winrt::Windows::UI::Color pageTop{};
    winrt::Windows::UI::Color pageBottom{};
    std::vector<winrt::Windows::UI::Color> gradientStops;
    bool isDark = true;
};

int GetThemeModeForConfig(const ProfileTheme& cfg) {
    if (!cfg.active) return 0;
    if (cfg.themeMode == 1 || cfg.themeMode == 2) return cfg.themeMode;
    if (cfg.hasCustomColor && !cfg.dots.empty()) {
        return EffectiveIsDark(cfg) ? 2 : 1;
    }
    return 0;
}

ComputedPalette ComputePalette(const ProfileTheme& cfg) {
    ComputedPalette p{};
    p.isDark = EffectiveIsDark(cfg);
    double alpha = LayerAlpha(cfg.opacity);
    double intensity = LayerIntensity(cfg.opacity);
    Rgb underlay = p.isDark ? kDarkUnderlay : kLightUnderlay;
    double effAlpha = p.isDark ? alpha : (alpha * 0.62);

    double tmpL = cfg.lightness;
    std::vector<Rgb> rawDots;
    rawDots.reserve(cfg.dots.size());
    for (const auto& d : cfg.dots) {
        Rgb c = ResolveDotRgb(d, tmpL);
        if (!p.isDark && RelativeLuminance(c) < 0.45) {
            c = BlendRgbStruct(c, {244, 244, 250}, 0.42);
        }
        rawDots.push_back(c);
    }
    if (rawDots.empty()) {
        // No custom color (explicit Light/Dark only): neutral Dia-like
        // surfaces instead of a tinted accent, so painting the chrome in
        // explicit-mode-only flows looks like Dia's own light/dark theme.
        rawDots.push_back(p.isDark ? Rgb{42, 44, 52} : Rgb{233, 234, 238});
    }

    auto comp = [&](Rgb c) -> Rgb { return BlendRgbStruct(underlay, c, effAlpha); };

    if (rawDots.size() == 1) {
        Rgb c0 = comp(rawDots[0]);
        Rgb c1 = p.isDark ? BlendRgbStruct(c0, {10, 10, 14}, 0.14)
                          : BlendRgbStruct(c0, {245, 245, 250}, 0.12);
        p.top = ToColor(c0);
        p.bottom = ToColor(c1);
        p.gradientStops = {p.top, p.bottom};
    } else if (rawDots.size() == 2) {
        for (int i = 0; i < kGradientStops; ++i) {
            double u = static_cast<double>(i) / (kGradientStops - 1);
            Rgb mixed = MixInOklab(rawDots[0], rawDots[1], u);
            p.gradientStops.push_back(ToColor(comp(mixed)));
        }
        p.top = p.gradientStops.front();
        p.bottom = p.gradientStops.back();
    } else {
        for (int i = 0; i < kGradientStops; ++i) {
            double u = static_cast<double>(i) / (kGradientStops - 1);
            Rgb mixed = (u < 0.5)
                ? MixInOklab(rawDots[0], rawDots[1], u * 2.0)
                : MixInOklab(rawDots[1], rawDots[2], (u - 0.5) * 2.0);
            p.gradientStops.push_back(ToColor(comp(mixed)));
        }
        p.top = p.gradientStops.front();
        p.bottom = p.gradientStops.back();
    }

    Rgb tbBase = p.isDark ? Rgb{23, 23, 26} : Rgb{242, 243, 247};
    p.pill = p.isDark
        ? BlendRgb(p.top, ToColor(Rgb{255, 255, 255}), 0.14)
        : BlendRgb(p.top, ToColor(Rgb{255, 255, 255}), 0.34);
    p.toolbar = p.isDark
        ? BlendRgb(ToColor(tbBase), p.top, 0.48 + 0.34 * intensity)
        : BlendRgb(ToColor(tbBase), p.top, 0.36 + 0.28 * intensity);
    p.pageTop = BlendRgb(ToColor(p.isDark ? Rgb{18, 19, 22} : Rgb{250, 250, 252}), p.top,
                         p.isDark ? (0.42 + 0.34 * intensity) : (0.34 + 0.26 * intensity));
    p.pageBottom = BlendRgb(ToColor(p.isDark ? Rgb{14, 15, 18} : Rgb{242, 243, 247}), p.bottom,
                            p.isDark ? (0.42 + 0.34 * intensity) : (0.34 + 0.26 * intensity));
    return p;
}

uint64_t ColorKey(winrt::Windows::UI::Color a, winrt::Windows::UI::Color b) {
    return (static_cast<uint64_t>(a.R) << 40) | (static_cast<uint64_t>(a.G) << 32) |
           (static_cast<uint64_t>(a.B) << 24) | (static_cast<uint64_t>(b.R) << 16) |
           (static_cast<uint64_t>(b.G) << 8) | static_cast<uint64_t>(b.B);
}

uint64_t PaletteKey(const ComputedPalette& pal, double texture, uint8_t textureType) {
    uint64_t k = ColorKey(pal.top, pal.bottom);
    if (pal.gradientStops.size() >= 3) {
        auto mid = pal.gradientStops[pal.gradientStops.size() / 2];
        k ^= (static_cast<uint64_t>(mid.R) << 48) | (static_cast<uint64_t>(mid.G) << 8) ^ mid.B;
    }
    k ^= (static_cast<uint64_t>(std::lround(texture * 16.0)) |
          (static_cast<uint64_t>(textureType) << 5)) << 56;
    if (pal.isDark) k ^= 0x0080000000000000ULL;
    return k;
}

// ---- Coordinate Mapping between 304px Visual Pad & 364px Ref Space ---------

void RefToVis(double xRef, double yRef, double& outX, double& outY) {
    double scale = kVisRadius / kRefRadius;
    outX = kVisCenter + (xRef - kRefCenter) * scale;
    outY = kVisCenter + (yRef - kRefCenter) * scale;
}

void VisToRef(double xVis, double yVis, double& outX, double& outY) {
    double scale = kRefRadius / kVisRadius;
    double dx = (xVis - kVisCenter) * scale;
    double dy = (yVis - kVisCenter) * scale;
    double dist = std::hypot(dx, dy);
    if (dist > kRefRadius && dist > 1e-6) {
        dx = dx * (kRefRadius / dist);
        dy = dy * (kRefRadius / dist);
    }
    outX = kRefCenter + dx;
    outY = kRefCenter + dy;
}

// ---- Procedural Bitmaps (Zen 6x6 Dot-Grid & Film Grain) --------------------

muxm_imaging::WriteableBitmap CreateDotGridPadBitmap(int w, int h) {
    muxm_imaging::WriteableBitmap bmp(w, h);
    auto buf = bmp.PixelBuffer();
    uint8_t* dst = buf.data();
    if (!dst) return bmp;

    constexpr int kStep = 6;  // Zen CSS: background-size: 6px 6px
    for (int y = 0; y < h; ++y) {
        int dy = y % kStep;
        for (int x = 0; x < w; ++x) {
            int dx = x % kStep;
            bool isDot = (dx == 3 && dy == 3);
            uint8_t r = isDot ? 54 : 38;
            uint8_t g = isDot ? 54 : 38;
            uint8_t b = isDot ? 58 : 41;
            size_t idx = static_cast<size_t>((y * w + x) * 4);
            dst[idx + 0] = b;
            dst[idx + 1] = g;
            dst[idx + 2] = r;
            dst[idx + 3] = 255;
        }
    }
    bmp.Invalidate();
    return bmp;
}

muxm_imaging::WriteableBitmap CreateGrainBitmap(uint8_t textureType, double amount01, int width, int height) {
    muxm_imaging::WriteableBitmap bmp(width, height);
    auto buf = bmp.PixelBuffer();
    uint8_t* dst = buf.data();
    if (!dst) return bmp;

    uint8_t effType = (textureType == 0) ? 1 : std::clamp<uint8_t>(textureType, 1, 4);
    int amt = (textureType == 0) ? 45 : std::clamp(static_cast<int>(std::lround(amount01 * 100.0)), 10, 100);
    std::vector<uint8_t> tile(200 * 200 * 4);
    Engine_GenerateGrainTile(GrainKeyFor(effType), amt, tile.data());

    for (int y = 0; y < height; ++y) {
        int ty = y % 200;
        const uint8_t* srcRow = tile.data() + static_cast<size_t>(ty) * 200 * 4;
        uint8_t* dstRow = dst + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
        for (int x = 0; x < width; ++x) {
            int tx = x % 200;
            const uint8_t* sp = srcRow + static_cast<size_t>(tx) * 4;
            uint8_t* dp = dstRow + static_cast<size_t>(x) * 4;
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
            dp[3] = sp[3];
        }
    }
    bmp.Invalidate();
    return bmp;
}

// ---- Persistence (xaml.cfg [advancedColors]) -------------------------------

std::wstring SerializeProfile(const ProfileTheme& cfg) {
    wchar_t head[128]{};
    swprintf_s(head, L"v3;%d;%d;%d;%.4f;%.2f;%.4f;%u;%u;%zu",
               cfg.active ? 1 : 0,
               cfg.hasCustomColor ? 1 : 0,
               cfg.themeMode,
               cfg.opacity,
               cfg.lightness,
               cfg.texture,
               static_cast<unsigned>(cfg.textureType),
               static_cast<unsigned>(cfg.harmony),
               cfg.dots.size());
    std::wstring out(head);
    for (const auto& d : cfg.dots) {
        wchar_t dbuf[64]{};
        swprintf_s(dbuf, L"|%.2f,%.2f,%u,%d,%u,%u,%u",
                   d.x, d.y, static_cast<unsigned>(d.type),
                   d.hasExact ? 1 : 0,
                   static_cast<unsigned>(d.exactR),
                   static_cast<unsigned>(d.exactG),
                   static_cast<unsigned>(d.exactB));
        out += dbuf;
    }
    return out;
}

bool ParseProfile(const wchar_t* text, ProfileTheme& out) {
    if (!text || !*text) return false;
    std::wstring s(text);

    if (s.rfind(L"v3;", 0) == 0 || s.rfind(L"v2;", 0) == 0) {
        size_t pipe = s.find(L'|');
        std::wstring hdr = (pipe == std::wstring::npos) ? s : s.substr(0, pipe);
        int act = 0, hasCol = 0, mode = 0;
        double op = 0.55, light = 50.0, tex = 0.0;
        unsigned texType = 0, harm = 0;
        size_t count = 0;
        if (s.rfind(L"v3;", 0) == 0) {
            if (swscanf_s(hdr.c_str(), L"v3;%d;%d;%d;%lf;%lf;%lf;%u;%u;%zu",
                          &act, &hasCol, &mode, &op, &light, &tex, &texType, &harm, &count) < 7) {
                return false;
            }
        } else {
            if (swscanf_s(hdr.c_str(), L"v2;%d;%d;%d;%lf;%lf;%lf;%u;%zu",
                          &act, &hasCol, &mode, &op, &light, &tex, &harm, &count) < 6) {
                return false;
            }
            texType = (tex > 0.01) ? 1u : 0u;
        }
        out.active = (act != 0);
        out.hasCustomColor = (hasCol != 0);
        out.themeMode = std::clamp(mode, 0, 2);
        out.opacity = std::clamp(op, kMinOpacity, kMaxOpacity);
        out.lightness = std::clamp(light, 0.0, 100.0);
        out.texture = std::clamp(tex, 0.0, 1.0);
        out.textureType = static_cast<uint8_t>((std::min)(texType, 4u));
        out.harmony = static_cast<uint8_t>((std::min)(harm, 5u));
        out.dots.clear();
        if (pipe != std::wstring::npos) {
            size_t pos = pipe + 1;
            while (pos < s.size() && out.dots.size() < static_cast<size_t>(kMaxDots)) {
                size_t next = s.find(L'|', pos);
                std::wstring tok = (next == std::wstring::npos) ? s.substr(pos) : s.substr(pos, next - pos);
                ThemeDot td;
                unsigned t = 0, r = 0, g = 0, b = 0;
                int ex = 0;
                if (swscanf_s(tok.c_str(), L"%lf,%lf,%u,%d,%u,%u,%u",
                              &td.x, &td.y, &t, &ex, &r, &g, &b) >= 3) {
                    td.type = static_cast<uint8_t>((std::min)(t, 2u));
                    td.hasExact = (ex != 0);
                    td.exactR = static_cast<uint8_t>(std::clamp(r, 0u, 255u));
                    td.exactG = static_cast<uint8_t>(std::clamp(g, 0u, 255u));
                    td.exactB = static_cast<uint8_t>(std::clamp(b, 0u, 255u));
                    out.dots.push_back(td);
                }
                if (next == std::wstring::npos) break;
                pos = next + 1;
            }
        }
        return true;
    }

    // Backward compatibility with v1 format: act,hasCol,mode,h,s,inten
    int act = 0, hasCol = 0, mode = 0;
    double h = 208.0, sat = 0.72, inten = 90.0;
    if (swscanf_s(text, L"%d,%d,%d,%lf,%lf,%lf", &act, &hasCol, &mode, &h, &sat, &inten) < 3) {
        return false;
    }
    out.active = (act != 0);
    out.hasCustomColor = (hasCol != 0);
    out.themeMode = std::clamp(mode, 0, 2);
    out.opacity = kMinOpacity + (std::clamp(inten, 0.0, 100.0) / 100.0) * (kMaxOpacity - kMinOpacity);
    out.lightness = (mode == 1) ? 88.0 : 48.0;
    out.texture = 0.0;
    out.harmony = kHarmonyFloating;
    out.dots.clear();
    if (out.hasCustomColor) {
        ThemeDot d;
        double rad = (h / 360.0) * 2.0 * kPi;
        double dist = kRefRadius * std::clamp(sat, 0.15, 0.92);
        d.x = kRefCenter + dist * std::cos(rad);
        d.y = kRefCenter + dist * std::sin(rad);
        d.type = kDotFloat;
        out.dots.push_back(d);
    }
    return true;
}

ProfileTheme GetProfileTheme(const std::wstring& profileName) {
    std::wstring key = profileName.empty() ? L"Default" : profileName;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    auto it = g_profiles.find(key);
    if (it != g_profiles.end()) return it->second;

    ProfileTheme cfg{};
    if (!g_configPath.empty()) {
        wchar_t buf[512]{};
        GetPrivateProfileStringW(kIniSection, key.c_str(), L"", buf, _countof(buf), g_configPath.c_str());
        ParseProfile(buf, cfg);
    }
    g_profiles[key] = cfg;
    return cfg;
}

void SaveProfileTheme(const std::wstring& profileName, const ProfileTheme& cfg, bool writeDisk) {
    std::wstring key = profileName.empty() ? L"Default" : profileName;
    std::wstring path;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        g_profiles[key] = cfg;
        path = g_configPath;
    }
    if (writeDisk && !path.empty()) {
        if (!cfg.active) {
            WritePrivateProfileStringW(kIniSection, key.c_str(), nullptr, path.c_str());
        } else {
            std::wstring val = SerializeProfile(cfg);
            WritePrivateProfileStringW(kIniSection, key.c_str(), val.c_str(), path.c_str());
        }
    }
}

// ---- XAML Visual Helpers ---------------------------------------------------

mux::FrameworkElement FindVisualEl(const mux::DependencyObject& root,
                                   const std::function<bool(const mux::FrameworkElement&)>& pred) {
    if (!root) return nullptr;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    while (!stack.empty() && guard++ < 800) {
        auto cur = stack.back();
        stack.pop_back();
        if (auto fe = cur.try_as<mux::FrameworkElement>(); fe && pred(fe)) return fe;
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 800; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
    return nullptr;
}

template <typename T>
T ObjFromHandle(InstanceHandle h) {
    IInspectable* raw = Engine_Object(h);
    if (!raw) return nullptr;
    Inspectable obj{nullptr};
    winrt::copy_from_abi(obj, raw);
    raw->Release();
    return obj.try_as<T>();
}

muxm::Brush GetBg(const mux::DependencyObject& d) {
    try {
        if (auto b = d.try_as<muxc::Border>()) return b.Background();
        if (auto g = d.try_as<muxc::Grid>()) return g.Background();
        if (auto p = d.try_as<muxc::Panel>()) return p.Background();
        if (auto c = d.try_as<muxc::ContentControl>()) return c.Background();
        if (auto cp = d.try_as<muxc::ContentPresenter>()) return cp.Background();
        if (auto sh = d.try_as<muxsh::Shape>()) return sh.Fill();
    } catch (...) {}
    return nullptr;
}

void SetBg(const mux::DependencyObject& d, const muxm::Brush& brush) {
    try {
        if (auto b = d.try_as<muxc::Border>()) { b.Background(brush); return; }
        if (auto g = d.try_as<muxc::Grid>()) { g.Background(brush); return; }
        if (auto p = d.try_as<muxc::Panel>()) { p.Background(brush); return; }
        if (auto c = d.try_as<muxc::ContentControl>()) { c.Background(brush); return; }
        if (auto cp = d.try_as<muxc::ContentPresenter>()) { cp.Background(brush); return; }
        if (auto sh = d.try_as<muxsh::Shape>()) { sh.Fill(brush); return; }
    } catch (...) {}
}

bool BrushHasVisibleOpaqueOrSemi(const muxm::Brush& b) {
    if (!b) return false;
    try {
        if (auto sb = b.try_as<muxm::SolidColorBrush>()) return sb.Color().A > 8;
        if (auto gb = b.try_as<muxm::GradientBrush>()) {
            for (auto const& st : gb.GradientStops()) {
                if (st.Color().A > 8) return true;
            }
        }
        if (b.try_as<muxm::AcrylicBrush>() || b.try_as<muxm::XamlCompositionBrushBase>()) {
            return true;
        }
    } catch (...) {}
    return false;
}

bool BrushHasStrongAlpha(const muxm::Brush& b) {
    if (!b) return false;
    try {
        if (auto sb = b.try_as<muxm::SolidColorBrush>()) return sb.Color().A >= 0x1E;
        if (auto gb = b.try_as<muxm::GradientBrush>()) {
            for (auto const& st : gb.GradientStops()) {
                if (st.Color().A >= 0x1E) return true;
            }
        }
    } catch (...) {}
    return false;
}

bool BrushHasReducedAlpha(const muxm::Brush& b) {
    if (!b) return false;
    try {
        if (auto sb = b.try_as<muxm::SolidColorBrush>()) return sb.Color().A > 0 && sb.Color().A < 0xF4;
        if (auto gb = b.try_as<muxm::GradientBrush>()) {
            for (auto const& st : gb.GradientStops()) {
                if (st.Color().A > 0 && st.Color().A < 0xF4) return true;
            }
        }
    } catch (...) {}
    return false;
}

muxm::LinearGradientBrush MakeVerticalGradient(winrt::Windows::UI::Color top,
                                               winrt::Windows::UI::Color bottom) {
    muxm::LinearGradientBrush lg;
    lg.StartPoint({0.5f, 0.0f});
    lg.EndPoint({0.5f, 1.0f});
    muxm::GradientStop s0, s1;
    s0.Color(top);
    s0.Offset(0.0);
    s1.Color(bottom);
    s1.Offset(1.0);
    lg.GradientStops().Append(s0);
    lg.GradientStops().Append(s1);
    return lg;
}

muxm::LinearGradientBrush MakePaletteBrush(const ComputedPalette& pal, bool diagonal) {
    muxm::LinearGradientBrush lg;
    if (diagonal) {
        lg.StartPoint({0.0f, 0.0f});
        lg.EndPoint({0.85f, 1.0f});
    } else {
        lg.StartPoint({0.5f, 0.0f});
        lg.EndPoint({0.5f, 1.0f});
    }
    const auto& stops = pal.gradientStops;
    if (stops.empty()) {
        return MakeVerticalGradient(pal.top, pal.bottom);
    }
    if (stops.size() == 1) {
        muxm::GradientStop s0, s1;
        s0.Color(stops[0]);
        s0.Offset(0.0);
        s1.Color(stops[0]);
        s1.Offset(1.0);
        lg.GradientStops().Append(s0);
        lg.GradientStops().Append(s1);
        return lg;
    }
    for (size_t i = 0; i < stops.size(); ++i) {
        muxm::GradientStop st;
        st.Color(stops[i]);
        st.Offset(static_cast<double>(i) / static_cast<double>(stops.size() - 1));
        lg.GradientStops().Append(st);
    }
    return lg;
}

// ---- Theme State Application & Restoration ---------------------------------

struct SavedBrushEntry {
    winrt::weak_ref<mux::DependencyObject> el;
    muxm::Brush saved{nullptr};
    muxm::Brush applied{nullptr};
    uint64_t colorKey = 0;
    bool isBorder = false;
};

struct SavedThemeEntry {
    winrt::weak_ref<mux::FrameworkElement> el;
    mux::ElementTheme saved = mux::ElementTheme::Default;
    mux::ElementTheme applied = mux::ElementTheme::Default;
};

struct SavedImageEntry {
    winrt::weak_ref<muxc::Image> img;
    muxm::ImageSource saved{nullptr};
    int width = 0;
    int height = 0;
    std::vector<uint8_t> origBgra;
    bool capturePending = false;
    uint64_t appliedKey = 0;
};

struct SavedShaderLogoEntry {
    winrt::weak_ref<mux::FrameworkElement> shaderEl;
    winrt::weak_ref<muxc::Image> overlayImg;
    uint64_t appliedKey = 0;
};

thread_local std::vector<SavedBrushEntry> t_savedBrushes;
thread_local std::vector<SavedThemeEntry> t_savedThemes;
thread_local std::vector<SavedImageEntry> t_savedImages;
thread_local std::vector<SavedShaderLogoEntry> t_savedShaderLogos;
thread_local muxm_imaging::WriteableBitmap t_sharedGrainBmp{nullptr};
thread_local uint64_t t_sharedGrainKey = 0;

muxm::Brush GetBorderBrush(const mux::DependencyObject& d) {
    try {
        if (auto b = d.try_as<muxc::Border>()) return b.BorderBrush();
        if (auto g = d.try_as<muxc::Grid>()) return g.BorderBrush();
        if (auto c = d.try_as<muxc::Control>()) return c.BorderBrush();
        if (auto cp = d.try_as<muxc::ContentPresenter>()) return cp.BorderBrush();
    } catch (...) {}
    return nullptr;
}

void SetBorderBrush(const mux::DependencyObject& d, const muxm::Brush& brush) {
    try {
        if (auto b = d.try_as<muxc::Border>()) { b.BorderBrush(brush); return; }
        if (auto g = d.try_as<muxc::Grid>()) { g.BorderBrush(brush); return; }
        if (auto c = d.try_as<muxc::Control>()) { c.BorderBrush(brush); return; }
        if (auto cp = d.try_as<muxc::ContentPresenter>()) { cp.BorderBrush(brush); return; }
    } catch (...) {}
}

void RestoreAllImages() {
    for (auto& e : t_savedImages) {
        if (auto img = e.img.get()) {
            try { img.Source(e.saved); } catch (...) {}
        }
    }
    t_savedImages.clear();

    for (auto& e : t_savedShaderLogos) {
        if (auto sh = e.shaderEl.get()) {
            try { sh.Opacity(1.0); } catch (...) {}
        }
        if (auto ov = e.overlayImg.get()) {
            try {
                if (auto parent = muxm::VisualTreeHelper::GetParent(ov).try_as<muxc::Panel>()) {
                    uint32_t idx = 0;
                    if (parent.Children().IndexOf(ov, idx)) {
                        parent.Children().RemoveAt(idx);
                    }
                }
            } catch (...) {}
        }
    }
    t_savedShaderLogos.clear();
}

void RemoveGrainOverlays();

enum class InkPropKind : uint8_t {
    TextFg = 0,
    CtrlFg = 1,
    IconFg = 2,
    ShapeFill = 3,
    ShapeStroke = 4,
    RunFg = 5,
};

struct SavedInkEntry {
    winrt::weak_ref<mux::DependencyObject> el;
    mux::XamlRoot xr{nullptr};
    InkPropKind kind = InkPropKind::TextFg;
    muxm::Brush saved{nullptr};
    muxm::Brush applied{nullptr};
    bool isDark = true;
};

thread_local std::vector<SavedInkEntry> t_savedInks;

void ApplyInkProp(const mux::DependencyObject& el, InkPropKind kind, const muxm::Brush& b) {
    try {
        switch (kind) {
            case InkPropKind::TextFg:
                if (auto tb = el.try_as<muxc::TextBlock>()) tb.Foreground(b);
                break;
            case InkPropKind::CtrlFg:
                if (auto ctrl = el.try_as<muxc::Control>()) ctrl.Foreground(b);
                break;
            case InkPropKind::IconFg:
                if (auto ic = el.try_as<muxc::IconElement>()) ic.Foreground(b);
                break;
            case InkPropKind::ShapeFill:
                if (auto sh = el.try_as<muxsh::Shape>()) sh.Fill(b);
                break;
            case InkPropKind::ShapeStroke:
                if (auto sh = el.try_as<muxsh::Shape>()) sh.Stroke(b);
                break;
            case InkPropKind::RunFg:
                if (auto run = el.try_as<winrt::Microsoft::UI::Xaml::Documents::Run>()) run.Foreground(b);
                else if (auto span = el.try_as<winrt::Microsoft::UI::Xaml::Documents::Span>()) span.Foreground(b);
                break;
        }
    } catch (...) {}
}

muxm::Brush GetInkProp(const mux::DependencyObject& el, InkPropKind kind) {
    try {
        switch (kind) {
            case InkPropKind::TextFg:
                if (auto tb = el.try_as<muxc::TextBlock>()) return tb.Foreground();
                break;
            case InkPropKind::CtrlFg:
                if (auto ctrl = el.try_as<muxc::Control>()) return ctrl.Foreground();
                break;
            case InkPropKind::IconFg:
                if (auto ic = el.try_as<muxc::IconElement>()) return ic.Foreground();
                break;
            case InkPropKind::ShapeFill:
                if (auto sh = el.try_as<muxsh::Shape>()) return sh.Fill();
                break;
            case InkPropKind::ShapeStroke:
                if (auto sh = el.try_as<muxsh::Shape>()) return sh.Stroke();
                break;
            case InkPropKind::RunFg:
                if (auto run = el.try_as<winrt::Microsoft::UI::Xaml::Documents::Run>()) return run.Foreground();
                if (auto span = el.try_as<winrt::Microsoft::UI::Xaml::Documents::Span>()) return span.Foreground();
                break;
        }
    } catch (...) {}
    return nullptr;
}

void RestoreAllInks() {
    for (auto& e : t_savedInks) {
        if (auto el = e.el.get()) {
            ApplyInkProp(el, e.kind, e.saved);
        }
    }
    t_savedInks.clear();
}

void RestoreInksForRoot(const mux::XamlRoot& xr) {
    for (int i = static_cast<int>(t_savedInks.size()) - 1; i >= 0; --i) {
        auto& e = t_savedInks[static_cast<size_t>(i)];
        auto el = e.el.get();
        bool match = false;
        if (el) {
            try {
                if (auto ui = el.try_as<mux::UIElement>()) match = (ui.XamlRoot() == xr);
            } catch (...) {}
        }
        if (!el || match) {
            if (el) ApplyInkProp(el, e.kind, e.saved);
            t_savedInks.erase(t_savedInks.begin() + i);
        }
    }
}

void SaveAndFixInkIfNeeded(const mux::DependencyObject& el, InkPropKind kind, bool isDark,
                           double lightLum = 0.55) {
    if (!el) return;
    muxm::Brush cur = GetInkProp(el, kind);
    auto sb = cur.try_as<muxm::SolidColorBrush>();
    if (!sb) return;
    winrt::Windows::UI::Color c{};
    try { c = sb.Color(); } catch (...) { return; }
    if (c.A < 0x18) return;

    double lum = RelativeLuminance(Rgb{c.R, c.G, c.B});
    bool wrongPolarity = isDark ? (lum < 0.25) : (lum > lightLum);

    for (auto& e : t_savedInks) {
        if (e.kind == kind && e.el.get() == el) {
            if (e.isDark == isDark) {
                if (cur != e.applied) {
                    if (wrongPolarity) {
                        e.saved = cur;
                        uint8_t outA = c.A;
                        if (!isDark && outA < 0x80) outA = static_cast<uint8_t>((std::min)(255, static_cast<int>(outA) * 2));
                        winrt::Windows::UI::Color ink = isDark
                            ? winrt::Windows::UI::Color{outA, 245, 245, 248}
                            : winrt::Windows::UI::Color{outA, 24, 24, 28};
                        auto nb = muxm::SolidColorBrush(ink);
                        e.applied = nb;
                        ApplyInkProp(el, kind, nb);
                    }
                }
                return;
            } else {
                // Polarity switched: restore original first so lum checks original brush
                ApplyInkProp(el, kind, e.saved);
                cur = e.saved;
                sb = cur ? cur.try_as<muxm::SolidColorBrush>() : nullptr;
                if (!sb) return;
                try { c = sb.Color(); } catch (...) { return; }
                lum = RelativeLuminance(Rgb{c.R, c.G, c.B});
                wrongPolarity = isDark ? (lum < 0.25) : (lum > 0.55);
                if (!wrongPolarity) return;
                uint8_t outA = c.A;
                if (!isDark && outA < 0x80) outA = static_cast<uint8_t>((std::min)(255, static_cast<int>(outA) * 2));
                winrt::Windows::UI::Color ink = isDark
                    ? winrt::Windows::UI::Color{outA, 245, 245, 248}
                    : winrt::Windows::UI::Color{outA, 24, 24, 28};
                auto nb = muxm::SolidColorBrush(ink);
                e.isDark = isDark;
                e.applied = nb;
                ApplyInkProp(el, kind, nb);
                return;
            }
        }
    }

    if (!wrongPolarity) return;
    uint8_t outA = c.A;
    if (!isDark && outA < 0x80) outA = static_cast<uint8_t>((std::min)(255, static_cast<int>(outA) * 2));
    winrt::Windows::UI::Color ink = isDark
        ? winrt::Windows::UI::Color{outA, 245, 245, 248}
        : winrt::Windows::UI::Color{outA, 24, 24, 28};
    auto nb = muxm::SolidColorBrush(ink);
    SavedInkEntry ne;
    ne.el = winrt::make_weak(el);
    ne.kind = kind;
    ne.saved = cur;
    ne.applied = nb;
    ne.isDark = isDark;
    ApplyInkProp(el, kind, nb);
    t_savedInks.push_back(std::move(ne));
}

// Unconditional ink correction (no luminance test): saves the original
// brush and applies the polarity ink. Used for the omnibox, whose adaptive
// ink can be a non-solid brush or sit in the mid-luminance band the
// threshold-based pass misses.
void ForceSaveAndFixInk(const mux::DependencyObject& el, InkPropKind kind, bool isDark) {
    if (!el) return;
    muxm::Brush cur = GetInkProp(el, kind);
    if (!cur) return;
    uint8_t outA = 255;
    if (auto sb = cur.try_as<muxm::SolidColorBrush>()) {
        try { outA = sb.Color().A; } catch (...) {}
    }
    if (outA < 0x18) outA = 0x18;
    if (!isDark && outA < 0x80) outA = static_cast<uint8_t>((std::min)(255, static_cast<int>(outA) * 2));
    winrt::Windows::UI::Color ink = isDark
        ? winrt::Windows::UI::Color{outA, 245, 245, 248}
        : winrt::Windows::UI::Color{outA, 24, 24, 28};
    auto nb = muxm::SolidColorBrush(ink);
    for (auto& e : t_savedInks) {
        if (e.kind == kind && e.el.get() == el) {
            if (e.isDark == isDark) {
                if (cur != e.applied) {
                    e.saved = cur;
                    e.applied = nb;
                    ApplyInkProp(el, kind, nb);
                }
                return;
            }
            ApplyInkProp(el, kind, e.saved);
            e.isDark = isDark;
            e.applied = nb;
            ApplyInkProp(el, kind, nb);
            return;
        }
    }
    SavedInkEntry ne;
    ne.el = winrt::make_weak(el);
    ne.kind = kind;
    ne.saved = cur;
    ne.applied = nb;
    ne.isDark = isDark;
    ApplyInkProp(el, kind, nb);
    t_savedInks.push_back(std::move(ne));
}

void FixSubtreeInkContrast(const mux::DependencyObject& root, bool isDark, double lightLum = 0.55,
                           bool force = false) {
    if (!root) return;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    auto fixInk = [&](const mux::DependencyObject& el, InkPropKind kind) {
        if (force) ForceSaveAndFixInk(el, kind, isDark);
        else SaveAndFixInkIfNeeded(el, kind, isDark, lightLum);
    };
    // Whole subtree: the old 250-node cap left most text/icons unfixed when
    // a light custom palette was painted under Dia's dark-theme ink.
    while (!stack.empty() && guard++ < 100000) {
        auto cur = stack.back();
        stack.pop_back();
        std::wstring nm;
        double w = 0.0, h = 0.0;
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            try {
                nm = fe.Name().c_str();
                w = fe.ActualWidth();
                h = fe.ActualHeight();
            } catch (...) {}
            if (nm == L"BackgroundRect" || nm == kPopupCardName) continue;
            if (fe.try_as<muxc::RichEditBox>() || fe.try_as<muxc::TextBox>()) {
                fixInk(cur, InkPropKind::CtrlFg);
                // Dia's omnibox (QueryTextBox) bakes its adaptive text color
                // into the document's character formatting, which no XAML
                // Foreground fix reaches. Recolor the document range directly.
                if (auto reb = cur.try_as<muxc::RichEditBox>()) {
                    try {
                        auto doc = reb.Document();
                        int32_t len = doc.GetRange(0, 0).StoryLength();
                        if (len > 0) {
                            auto range = doc.GetRange(0, len);
                            winrt::Windows::UI::Color inkC =
                                isDark ? winrt::Windows::UI::Color{255, 245, 245, 248}
                                       : winrt::Windows::UI::Color{255, 24, 24, 28};
                            range.CharacterFormat().ForegroundColor(inkC);
                        }
                    } catch (...) {}
                }
                // Fall through and descend: the visible URL/text often lives
                // in an inner TextBlock/run whose ink also needs fixing.
            }
            if (auto rtb = cur.try_as<muxc::RichTextBlock>()) {
                std::function<void(const winrt::Microsoft::UI::Xaml::Documents::Inline&)> fixInline =
                    [&](const winrt::Microsoft::UI::Xaml::Documents::Inline& inl) {
                        if (!inl) return;
                        if (inl.try_as<winrt::Microsoft::UI::Xaml::Documents::Run>() ||
                            inl.try_as<winrt::Microsoft::UI::Xaml::Documents::Span>()) {
                            fixInk(inl, InkPropKind::RunFg);
                        }
                        if (auto span = inl.try_as<winrt::Microsoft::UI::Xaml::Documents::Span>()) {
                            for (auto const& child : span.Inlines()) fixInline(child);
                        }
                    };
                try {
                    for (auto const& block : rtb.Blocks()) {
                        if (auto para = block.try_as<winrt::Microsoft::UI::Xaml::Documents::Paragraph>()) {
                            for (auto const& inl : para.Inlines()) fixInline(inl);
                        }
                    }
                } catch (...) {}
            }
        }
        if (cur.try_as<muxc::TextBlock>()) {
            fixInk(cur, InkPropKind::TextFg);
        } else if (cur.try_as<muxc::IconElement>()) {
            fixInk(cur, InkPropKind::IconFg);
        } else if (cur.try_as<muxc::Control>()) {
            fixInk(cur, InkPropKind::CtrlFg);
        } else if (cur.try_as<muxsh::Shape>() && w > 0.0 && w <= 36.0 && h > 0.0 && h <= 36.0) {
            fixInk(cur, InkPropKind::ShapeFill);
            fixInk(cur, InkPropKind::ShapeStroke);
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void RestoreAllBrushes() {
    for (auto& e : t_savedBrushes) {
        if (auto el = e.el.get()) {
            if (e.isBorder) SetBorderBrush(el, e.saved);
            else SetBg(el, e.saved);
        }
    }
    t_savedBrushes.clear();
    RestoreAllInks();
    RestoreAllImages();
    RemoveGrainOverlays();
}

void RestoreAllThemes() {
    for (auto& e : t_savedThemes) {
        if (auto el = e.el.get()) {
            try { el.RequestedTheme(e.saved); } catch (...) {}
        }
    }
    t_savedThemes.clear();
}

void ApplyElementTheme(const mux::FrameworkElement& fe, mux::ElementTheme want) {
    if (!fe) return;
    for (auto& e : t_savedThemes) {
        if (e.el.get() == fe) {
            if (fe.RequestedTheme() != want) {
                try { fe.RequestedTheme(want); } catch (...) {}
            }
            e.applied = want;
            return;
        }
    }
    SavedThemeEntry entry;
    entry.el = winrt::make_weak(fe);
    try { entry.saved = fe.RequestedTheme(); } catch (...) {}
    entry.applied = want;
    try { fe.RequestedTheme(want); } catch (...) {}
    t_savedThemes.push_back(std::move(entry));
}

void ApplyElementBrush(const mux::DependencyObject& el,
                       const muxm::Brush& brush,
                       uint64_t key,
                       bool allowTranslucentFade) {
    if (!el || !brush) return;
    auto current = GetBg(el);

    for (auto& e : t_savedBrushes) {
        if (!e.isBorder && e.el.get() == el) {
            if (e.colorKey != key) {
                e.colorKey = key;
                e.applied = brush;
                SetBg(el, brush);
                return;
            }
            if (current != e.applied) {
                if (allowTranslucentFade && BrushHasReducedAlpha(current)) {
                    return;
                }
                e.saved = current;
                e.applied = brush;
                SetBg(el, brush);
            }
            return;
        }
    }

    SavedBrushEntry entry;
    entry.el = winrt::make_weak(el);
    entry.saved = current;
    entry.applied = brush;
    entry.colorKey = key;
    entry.isBorder = false;
    SetBg(el, brush);
    t_savedBrushes.push_back(std::move(entry));
}

void ApplyElementBorderBrush(const mux::DependencyObject& el,
                             const muxm::Brush& brush,
                             uint64_t key) {
    if (!el || !brush) return;
    auto current = GetBorderBrush(el);

    for (auto& e : t_savedBrushes) {
        if (e.isBorder && e.el.get() == el) {
            if (e.colorKey != key || current != e.applied) {
                if (current != e.applied) e.saved = current;
                e.colorKey = key;
                e.applied = brush;
                SetBorderBrush(el, brush);
            }
            return;
        }
    }

    SavedBrushEntry entry;
    entry.el = winrt::make_weak(el);
    entry.saved = current;
    entry.applied = brush;
    entry.colorKey = key;
    entry.isBorder = true;
    SetBorderBrush(el, brush);
    t_savedBrushes.push_back(std::move(entry));
}

void RestoreSingleBrush(const mux::DependencyObject& el) {
    for (int i = static_cast<int>(t_savedBrushes.size()) - 1; i >= 0; --i) {
        auto& e = t_savedBrushes[static_cast<size_t>(i)];
        if (e.el.get() == el) {
            if (e.isBorder) SetBorderBrush(el, e.saved);
            else SetBg(el, e.saved);
            t_savedBrushes.erase(t_savedBrushes.begin() + i);
        }
    }
}

void RestoreSubtreeBrushes(const mux::DependencyObject& root) {
    if (!root) return;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    while (!stack.empty() && guard++ < 400) {
        auto cur = stack.back();
        stack.pop_back();
        RestoreSingleBrush(cur);
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 400; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

std::vector<mux::UIElement> BrowserRootElements() {
    std::vector<mux::UIElement> roots;
    std::set<void*> seen;
    for (const wchar_t* seed : {L"ContentGroup", L"NavigationChromeHost", L"TabStripContentHost",
                                L"WindowDragHeader", L"SidebarBorder", L"advanced"}) {
        for (auto h : Engine_FindNodes(seed)) {
            if (auto fe = ObjFromHandle<mux::FrameworkElement>(h)) {
                try {
                    if (auto xr = fe.XamlRoot()) {
                        if (auto content = xr.Content()) {
                            void* abi = winrt::get_abi(content);
                            if (seen.insert(abi).second) {
                                roots.push_back(content);
                            }
                        }
                    }
                } catch (...) {}
            }
        }
    }
    return roots;
}

muxc::Panel WindowBgPanelForRootEl(const mux::UIElement& rootEl) {
    if (!rootEl) return nullptr;
    std::vector<mux::DependencyObject> queue{rootEl};
    for (size_t i = 0; i < queue.size() && i < 200; ++i) {
        auto cur = queue[i];
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            std::wstring nm;
            try { nm = fe.Name().c_str(); } catch (...) {}
            if (nm == L"ClientAreaPresenter") {
                try {
                    int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
                    for (int c = 0; c < n; ++c) {
                        if (auto panel = muxm::VisualTreeHelper::GetChild(cur, c).try_as<muxc::Grid>()) {
                            return panel;
                        }
                    }
                } catch (...) {}
                return nullptr;
            }
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int c = 0; c < n && queue.size() < 200; ++c) {
                queue.push_back(muxm::VisualTreeHelper::GetChild(cur, c));
            }
        } catch (...) {}
    }
    return nullptr;
}

void RestoreImagesForRoot(const mux::XamlRoot& xr) {
    if (!xr) return;
    for (int i = static_cast<int>(t_savedImages.size()) - 1; i >= 0; --i) {
        auto& e = t_savedImages[static_cast<size_t>(i)];
        auto img = e.img.get();
        bool match = false;
        if (img) {
            try { match = (img.XamlRoot() == xr); } catch (...) {}
        }
        if (!img || match) {
            if (img) {
                try { img.Source(e.saved); } catch (...) {}
            }
            t_savedImages.erase(t_savedImages.begin() + i);
        }
    }

    for (int i = static_cast<int>(t_savedShaderLogos.size()) - 1; i >= 0; --i) {
        auto& e = t_savedShaderLogos[static_cast<size_t>(i)];
        auto sh = e.shaderEl.get();
        auto ov = e.overlayImg.get();
        bool match = false;
        if (sh) {
            try { match = (sh.XamlRoot() == xr); } catch (...) {}
        } else if (ov) {
            try { match = (ov.XamlRoot() == xr); } catch (...) {}
        }
        if ((!sh && !ov) || match) {
            if (sh) {
                try { sh.Opacity(1.0); } catch (...) {}
            }
            if (ov) {
                try {
                    if (auto parent = muxm::VisualTreeHelper::GetParent(ov).try_as<muxc::Panel>()) {
                        uint32_t idx = 0;
                        if (parent.Children().IndexOf(ov, idx)) {
                            parent.Children().RemoveAt(idx);
                        }
                    }
                } catch (...) {}
            }
            t_savedShaderLogos.erase(t_savedShaderLogos.begin() + i);
        }
    }
}

void ApplyElementTheme(const mux::FrameworkElement& fe, mux::ElementTheme want);

void RemoveGrainOverlayForPanel(const muxc::Panel& panel) {
    if (!panel) return;
    try {
        auto ch = panel.Children();
        for (int i = static_cast<int>(ch.Size()) - 1; i >= 0; --i) {
            if (auto fe = ch.GetAt(static_cast<uint32_t>(i)).try_as<mux::FrameworkElement>()) {
                if (fe.Name() == kGrainOverlayName) {
                    ch.RemoveAt(static_cast<uint32_t>(i));
                }
            }
        }
    } catch (...) {}
}

void RemoveGrainOverlays() {
    for (const auto& rootEl : BrowserRootElements()) {
        RemoveGrainOverlayForPanel(WindowBgPanelForRootEl(rootEl));
    }
}

void RestoreElementTheme(const mux::FrameworkElement& fe) {
    if (!fe) return;
    for (int i = static_cast<int>(t_savedThemes.size()) - 1; i >= 0; --i) {
        auto& e = t_savedThemes[static_cast<size_t>(i)];
        auto savedFe = e.el.get();
        if (!savedFe || savedFe == fe) {
            if (savedFe == fe) {
                try { fe.RequestedTheme(e.saved); } catch (...) {}
            }
            t_savedThemes.erase(t_savedThemes.begin() + i);
        }
    }
}

bool NodeInRoot(const mux::DependencyObject& d, const mux::XamlRoot& xr) {
    if (!d || !xr) return false;
    try {
        if (auto ui = d.try_as<mux::UIElement>()) {
            return ui.XamlRoot() == xr;
        }
    } catch (...) {}
    return false;
}

void EnforceThemeInSubtree(const mux::DependencyObject& root, mux::ElementTheme wantTheme,
                           bool skipAdaptiveNavBar = false) {
    if (!root) return;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    while (!stack.empty() && guard++ < 100000) {
        auto cur = stack.back();
        stack.pop_back();
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            std::wstring nm;
            try { nm = fe.Name().c_str(); } catch (...) {}
            if (nm == kPopupCardName) continue;
            if (skipAdaptiveNavBar &&
                (nm == L"NavigationChromeHost" || nm == L"NavigationBarHost" ||
                 nm == L"NavigationBarContent")) {
                continue;
            }
            try {
                auto req = fe.RequestedTheme();
                if (req != mux::ElementTheme::Default && req != wantTheme) {
                    ApplyElementTheme(fe, wantTheme);
                }
            } catch (...) {}
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void RestoreThemesForRoot(const mux::XamlRoot& xr) {
    for (int i = static_cast<int>(t_savedThemes.size()) - 1; i >= 0; --i) {
        auto& e = t_savedThemes[static_cast<size_t>(i)];
        auto savedFe = e.el.get();
        bool match = false;
        if (savedFe) {
            try { match = (savedFe.XamlRoot() == xr); } catch (...) {}
        }
        if (!savedFe || match) {
            if (savedFe) {
                try { savedFe.RequestedTheme(e.saved); } catch (...) {}
            }
            t_savedThemes.erase(t_savedThemes.begin() + i);
        }
    }
}

void ApplyThemeToRootAndPopups(const mux::UIElement& rootEl, int effMode,
                               bool skipAdaptiveNavBar = false) {
    if (!rootEl) return;
    mux::XamlRoot xr{nullptr};
    try { xr = rootEl.XamlRoot(); } catch (...) {}
    auto rootFe = rootEl.try_as<mux::FrameworkElement>();

    if (effMode == 1 || effMode == 2) {
        mux::ElementTheme wantTheme =
            (effMode == 1) ? mux::ElementTheme::Light : mux::ElementTheme::Dark;
        if (rootFe) ApplyElementTheme(rootFe, wantTheme);
        // Whole-root pass catches explicit opposite-theme ancestors outside
        // the seeded chrome subtrees (e.g. the space/profile label in the
        // drag header), whose ThemeResource ink otherwise stays flipped.
        // Throttled: full-tree walk every 4th tick is plenty (seeded passes
        // below still run every tick).
        static thread_local int s_rootEnforceTick = 0;
        if (rootFe && (s_rootEnforceTick++ % 4) == 0) {
            EnforceThemeInSubtree(rootFe, wantTheme, skipAdaptiveNavBar);
        }
        if (xr) {
            const wchar_t* chromeSeedsAll[] = {
                L"SpaceSwitcherButton", L"TabStripContentHost", L"TabStripInset",
                L"WindowDragHeader", L"NavigationChromeHost", L"NavigationBarHost",
                L"NavigationBarContent", L"SidebarBorder", L"SidebarFloatingSurface"};
            const wchar_t* chromeSeedsSkipNav[] = {
                L"SpaceSwitcherButton", L"TabStripContentHost", L"TabStripInset",
                L"WindowDragHeader", L"SidebarBorder", L"SidebarFloatingSurface"};
            if (skipAdaptiveNavBar) {
                for (const wchar_t* seed : chromeSeedsSkipNav) {
                    for (auto h : Engine_FindNodes(seed)) {
                        if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                            EnforceThemeInSubtree(dep, wantTheme, true);
                        }
                    }
                }
            } else {
                for (const wchar_t* seed : chromeSeedsAll) {
                    for (auto h : Engine_FindNodes(seed)) {
                        if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                            EnforceThemeInSubtree(dep, wantTheme, false);
                        }
                    }
                }
            }
            try {
                for (auto const& p : muxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(xr)) {
                    if (!p.IsOpen()) continue;
                    mux::FrameworkElement childFe{nullptr};
                    try { childFe = p.Child().try_as<mux::FrameworkElement>(); } catch (...) {}
                    if (childFe && childFe.Name() == kPopupCardName) continue;
                    ApplyElementTheme(p, wantTheme);
                    if (childFe) {
                        ApplyElementTheme(childFe, wantTheme);
                        EnforceThemeInSubtree(childFe, wantTheme);
                    }
                }
            } catch (...) {}
        }
    } else {
        if (xr) {
            RestoreThemesForRoot(xr);
        } else if (rootFe) {
            RestoreElementTheme(rootFe);
        }
    }
}

void ApplyGrainOverlay(const muxc::Panel& panel, uint8_t textureType, double texture) {
    if (!panel) return;
    if (textureType == 0 || texture <= 0.01) {
        try {
            auto ch = panel.Children();
            for (int i = static_cast<int>(ch.Size()) - 1; i >= 0; --i) {
                if (auto fe = ch.GetAt(static_cast<uint32_t>(i)).try_as<mux::FrameworkElement>()) {
                    if (fe.Name() == kGrainOverlayName) {
                        ch.RemoveAt(static_cast<uint32_t>(i));
                    }
                }
            }
        } catch (...) {}
        return;
    }

    int amt = std::clamp(static_cast<int>(std::lround(texture * 100.0)), 10, 100);
    uint64_t wantKey = (static_cast<uint64_t>(textureType) << 16) | static_cast<uint64_t>(amt);
    if (!t_sharedGrainBmp || t_sharedGrainKey != wantKey) {
        t_sharedGrainBmp = CreateGrainBitmap(textureType, texture, 800, 600);
        t_sharedGrainKey = wantKey;
    }

    muxc::Image overlay{nullptr};
    try {
        for (uint32_t i = 0; i < panel.Children().Size(); ++i) {
            if (auto img = panel.Children().GetAt(i).try_as<muxc::Image>()) {
                if (img.Name() == kGrainOverlayName) {
                    overlay = img;
                    break;
                }
            }
        }
        if (!overlay) {
            overlay = muxc::Image();
            overlay.Name(kGrainOverlayName);
            overlay.Stretch(muxm::Stretch::UniformToFill);
            overlay.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
            overlay.VerticalAlignment(mux::VerticalAlignment::Stretch);
            overlay.IsHitTestVisible(false);
            muxc::Grid::SetRowSpan(overlay, 16);
            muxc::Grid::SetColumnSpan(overlay, 16);
            panel.Children().InsertAt(0, overlay);
        }
        overlay.Source(t_sharedGrainBmp);
        overlay.Opacity(0.55);
    } catch (...) {}
}

// ---- Zen Browser Theme Picker Floating Popup UI ----------------------------

// Morphable sine wave path points ported from ZenGradientGenerator.mjs
struct SineCubic {
    double x1, y1, x2, y2, x, y;
};
constexpr SineCubic kZenSineSegments[12] = {
    {60.14, -8.503, 68.906, -8.503, 77.671, 27.395},
    {86.438, 63.293, 95.205, 63.293, 103.971, 27.395},
    {112.738, -8.503, 121.504, -8.503, 130.271, 27.395},
    {139.037, 63.293, 147.803, 63.293, 156.57, 27.395},
    {165.335, -8.503, 174.101, -8.503, 182.868, 27.395},
    {191.634, 63.293, 200.4, 63.293, 209.167, 27.395},
    {217.933, -8.503, 226.7, -8.503, 235.467, 27.395},
    {244.233, 63.293, 252.999, 63.293, 261.765, 27.395},
    {270.531, -8.503, 279.297, -8.503, 288.064, 27.395},
    {296.83, 63.293, 305.596, 63.293, 314.363, 27.395},
    {323.13, -8.503, 331.896, -8.503, 340.662, 27.395},
    {349.428, 63.293, 358.195, 63.293, 366.961, 27.395},
};

struct PopupUi {
    muxc_primitives::Popup popup{nullptr};
    muxc::Border card{nullptr};
    muxc::Grid padGrid{nullptr};
    muxc::TextBlock clickToAddHint{nullptr};

    // Up to 3 draggable dots inside the pad
    std::array<muxc::Border, kMaxDots> dotEls{nullptr, nullptr, nullptr};
    std::array<muxm::TranslateTransform, kMaxDots> dotTransforms{nullptr, nullptr, nullptr};
    std::array<muxm::SolidColorBrush, kMaxDots> dotFills{nullptr, nullptr, nullptr};

    // Scheme buttons (Auto / Light / Dark)
    winrt::weak_ref<muxc::Button> btnAuto;
    winrt::weak_ref<muxc::Button> btnLight;
    winrt::weak_ref<muxc::Button> btnDark;

    // Color actions (+ Add, - Remove, Cycle Harmony)
    winrt::weak_ref<muxc::Button> btnAddDot;
    winrt::weak_ref<muxc::Button> btnRemoveDot;
    winrt::weak_ref<muxc::Button> btnHarmony;

    // Presets pagination
    int currentPage = 4;  // default Deep page in dark mode
    std::array<winrt::weak_ref<muxc::Border>, 9> presetEls{};
    winrt::weak_ref<muxc::Button> btnPageLeft;
    winrt::weak_ref<muxc::Button> btnPageRight;
    winrt::weak_ref<muxc::TextBlock> pageTitleText;

    // Zen Sine-Wave Opacity Slider
    muxc::Grid waveTrackGrid{nullptr};
    muxsh::Path wavePath{nullptr};
    muxm::PathFigure waveFigure{nullptr};
    std::array<muxm::BezierSegment, 12> waveSegs{
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    muxm::GradientStop waveStop1{nullptr};
    muxm::GradientStop waveStop2{nullptr};
    muxc::Border waveThumb{nullptr};
    muxm::TranslateTransform waveThumbTransform{nullptr};
    double waveTrackWidth = 216.0;
    bool draggingWave = false;

    // Zen Texture / Grain Circular Dial
    muxc::Grid texDialGrid{nullptr};
    std::array<muxsh::Ellipse, 16> texDialDots{
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    muxc::Image texFaceImg{nullptr};
    muxc::TextBlock texLabel{nullptr};
    uint8_t lastFaceType = 255;
    int lastFaceAmt = -1;
    muxc::Border texHandle{nullptr};
    muxm::RotateTransform texHandleRotate{nullptr};
    muxm::TranslateTransform texHandleTranslate{nullptr};
    bool draggingTex = false;
    bool texMovedDuringDrag = false;

    std::wstring profileName = L"Default";
    int draggedDotIndex = -1;
    bool draggingPad = false;
    bool syncing = false;
    ULONGLONG lastDiskWrite = 0;
};

thread_local PopupUi t_popup;

bool StartsWithNoCase(std::wstring_view s, std::wstring_view prefix) {
    return s.size() >= prefix.size() && _wcsnicmp(s.data(), prefix.data(), prefix.size()) == 0;
}

void UpdateWaveVisuals(double opacity, bool hasColors) {
    if (!t_popup.waveFigure || !t_popup.waveThumb || !t_popup.waveThumbTransform) return;

    double progress = hasColors ? LayerIntensity(opacity) : 1.0;
    progress = std::clamp(progress, 0.0, 1.0);
    double w = t_popup.waveTrackWidth;
    if (w < 40.0) w = 216.0;

    constexpr double xMin = 51.373;
    constexpr double xMax = 366.961;
    constexpr double refY = 27.395;
    double scaleX = w / (xMax - xMin);
    double midY = 18.0;
    double ampScale = 0.24 * progress;  // ~ +/- 8.5px wave amplitude cleanly inside 36px height

    t_popup.waveFigure.StartPoint({0.0f, static_cast<float>(midY)});
    for (int i = 0; i < 12; ++i) {
        const auto& s = kZenSineSegments[i];
        if (!t_popup.waveSegs[i]) continue;
        t_popup.waveSegs[i].Point1({
            static_cast<float>((s.x1 - xMin) * scaleX),
            static_cast<float>(midY + (s.y1 - refY) * ampScale)
        });
        t_popup.waveSegs[i].Point2({
            static_cast<float>((s.x2 - xMin) * scaleX),
            static_cast<float>(midY + (s.y2 - refY) * ampScale)
        });
        t_popup.waveSegs[i].Point3({
            static_cast<float>((s.x - xMin) * scaleX),
            static_cast<float>(midY + (s.y - refY) * ampScale)
        });
    }

    if (t_popup.waveStop1 && t_popup.waveStop2) {
        t_popup.waveStop1.Offset(progress);
        t_popup.waveStop2.Offset((std::min)(1.0, progress + 0.001));
    }

    if (!hasColors) {
        t_popup.waveThumb.Visibility(mux::Visibility::Collapsed);
    } else {
        t_popup.waveThumb.Visibility(mux::Visibility::Visible);
        double thumbW = 8.0 + progress * 4.0;
        double thumbH = 22.0 + progress * 10.0;
        t_popup.waveThumb.Width(thumbW);
        t_popup.waveThumb.Height(thumbH);
        t_popup.waveThumb.CornerRadius(mux::CornerRadius{thumbW * 0.5, thumbW * 0.5, thumbW * 0.5, thumbW * 0.5});
        double tx = progress * (w - thumbW);
        t_popup.waveThumbTransform.X(tx);
        t_popup.waveThumbTransform.Y(midY - thumbH * 0.5);
    }
}

void UpdateTextureDialVisuals(uint8_t textureType, double texture) {
    double clamped = std::clamp(texture, 0.0, 1.0);
    bool active = (textureType > 0 && clamped > 0.01);
    double center = kTexDialSize * 0.5;
    double radius = kTexDialSize * 0.5 - 6.0;

    if (t_popup.texFaceImg) {
        int amt = std::clamp(static_cast<int>(std::lround(clamped * 100.0)), 10, 100);
        if (active && (t_popup.lastFaceType != textureType || std::abs(t_popup.lastFaceAmt - amt) >= 4)) {
            t_popup.texFaceImg.Source(CreateGrainBitmap(textureType, clamped, 64, 64));
            t_popup.lastFaceType = textureType;
            t_popup.lastFaceAmt = amt;
        }
        t_popup.texFaceImg.Opacity(active ? (0.35 + 0.55 * clamped) : 0.0);
    }
    if (t_popup.texLabel) {
        t_popup.texLabel.Text(GrainLabelFor(active ? textureType : 0));
    }
    for (int i = 0; i < 16; ++i) {
        if (!t_popup.texDialDots[i]) continue;
        double frac = static_cast<double>(i) / 16.0;
        bool dotOn = active && (frac <= clamped + 0.02);
        t_popup.texDialDots[i].Opacity(dotOn ? 0.95 : 0.28);
    }
    if (t_popup.texHandle && t_popup.texHandleRotate && t_popup.texHandleTranslate) {
        double angleDeg = active ? (clamped * 360.0) : 0.0;
        double rad = (angleDeg - 90.0) * kPi / 180.0;
        double hx = center + std::cos(rad) * (radius - 2.0);
        double hy = center + std::sin(rad) * (radius - 2.0);
        t_popup.texHandleTranslate.X(hx - 3.0);
        t_popup.texHandleTranslate.Y(hy - 6.0);
        t_popup.texHandleRotate.CenterX(3.0);
        t_popup.texHandleRotate.CenterY(6.0);
        t_popup.texHandleRotate.Angle(angleDeg);
    }
}

void RefreshPresetRow(const ProfileTheme& cfg) {
    int page = std::clamp(t_popup.currentPage, 0, 6);
    if (auto lbl = t_popup.pageTitleText.get()) {
        lbl.Text(kPageNames[page]);
    }
    if (auto bl = t_popup.btnPageLeft.get()) bl.IsEnabled(page > 0);
    if (auto br = t_popup.btnPageRight.get()) br.IsEnabled(page < 6);

    for (int i = 0; i < 9; ++i) {
        auto sw = t_popup.presetEls[i].get();
        if (!sw) continue;
        const auto& pr = kPresetPages[page][i];
        if (pr.numDots >= 3) {
            muxm::LinearGradientBrush lg;
            lg.StartPoint({0.0f, 0.0f});
            lg.EndPoint({1.0f, 1.0f});
            muxm::GradientStop s0, s1, s2;
            s0.Color({255, pr.c1[0], pr.c1[1], pr.c1[2]});
            s0.Offset(0.0);
            s1.Color({255, pr.c2[0], pr.c2[1], pr.c2[2]});
            s1.Offset(0.5);
            s2.Color({255, pr.c3[0], pr.c3[1], pr.c3[2]});
            s2.Offset(1.0);
            lg.GradientStops().Append(s0);
            lg.GradientStops().Append(s1);
            lg.GradientStops().Append(s2);
            sw.Background(lg);
        } else {
            sw.Background(muxm::SolidColorBrush({255, pr.c1[0], pr.c1[1], pr.c1[2]}));
        }

        bool selected = false;
        if (cfg.active && cfg.hasCustomColor && !cfg.dots.empty() &&
            static_cast<int>(cfg.dots.size()) == pr.numDots) {
            double dist = std::hypot(cfg.dots[0].x - pr.x, cfg.dots[0].y - pr.y);
            if (dist < 10.0) selected = true;
        }
        sw.BorderBrush(muxm::SolidColorBrush(
            selected ? winrt::Windows::UI::Color{245, 255, 255, 255}
                     : winrt::Windows::UI::Color{64, 255, 255, 255}));
        sw.BorderThickness(selected ? mux::Thickness{2, 2, 2, 2} : mux::Thickness{1, 1, 1, 1});
    }
}

void SyncPopupControls() {
    if (!t_popup.popup) return;
    ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
    t_popup.syncing = true;

    bool hasColors = cfg.active && cfg.hasCustomColor && !cfg.dots.empty();
    if (t_popup.clickToAddHint) {
        t_popup.clickToAddHint.Visibility(hasColors ? mux::Visibility::Collapsed : mux::Visibility::Visible);
    }

    double tmpL = cfg.lightness;
    for (int i = 0; i < kMaxDots; ++i) {
        if (!t_popup.dotEls[i] || !t_popup.dotTransforms[i] || !t_popup.dotFills[i]) continue;
        if (hasColors && i < static_cast<int>(cfg.dots.size())) {
            const auto& d = cfg.dots[i];
            Rgb raw = ResolveDotRgb(d, tmpL);
            double vx = 0, vy = 0;
            RefToVis(d.x, d.y, vx, vy);
            double sz = (i == 0) ? kPrimaryDotSize : kSecondaryDotSize;
            t_popup.dotTransforms[i].X(vx - sz * 0.5);
            t_popup.dotTransforms[i].Y(vy - sz * 0.5);
            t_popup.dotFills[i].Color(ToColor(raw));
            t_popup.dotEls[i].Visibility(mux::Visibility::Visible);
        } else {
            t_popup.dotEls[i].Visibility(mux::Visibility::Collapsed);
        }
    }

    auto styleScheme = [](const winrt::weak_ref<muxc::Button>& wb, bool on) {
        if (auto b = wb.get()) {
            b.Background(muxm::SolidColorBrush(
                on ? winrt::Windows::UI::Color{55, 255, 255, 255}
                   : winrt::Windows::UI::Color{0, 0, 0, 0}));
            b.Opacity(on ? 1.0 : 0.65);
        }
    };
    styleScheme(t_popup.btnAuto, cfg.themeMode == 0);
    styleScheme(t_popup.btnLight, cfg.themeMode == 1);
    styleScheme(t_popup.btnDark, cfg.themeMode == 2);

    size_t dotCount = hasColors ? cfg.dots.size() : 0;
    if (auto b = t_popup.btnAddDot.get()) {
        bool en = dotCount < static_cast<size_t>(kMaxDots);
        b.IsEnabled(en);
        b.Opacity(en ? 0.90 : 0.35);
    }
    if (auto b = t_popup.btnRemoveDot.get()) {
        bool en = dotCount > 0;
        b.IsEnabled(en);
        b.Opacity(en ? 0.90 : 0.35);
    }
    if (auto b = t_popup.btnHarmony.get()) {
        bool en = dotCount >= 2;
        b.IsEnabled(en);
        b.Opacity(en ? 0.90 : 0.35);
    }

    RefreshPresetRow(cfg);
    UpdateWaveVisuals(cfg.opacity, hasColors);
    UpdateTextureDialVisuals(cfg.textureType, cfg.texture);

    t_popup.syncing = false;
}

void CommitThemeUpdate(const ProfileTheme& cfg, bool forceDiskWrite) {
    ULONGLONG now = GetTickCount64();
    bool writeDisk = forceDiskWrite || (now - t_popup.lastDiskWrite >= 180);
    if (writeDisk) t_popup.lastDiskWrite = now;
    SaveProfileTheme(t_popup.profileName, cfg, writeDisk);
    SyncPopupControls();
    Engine_OnAdvancedColorsChanged();
}

muxc::Button MakeOverlayIconButton(const wchar_t* glyph, const wchar_t* tooltip, double fontSize = 13.0) {
    muxc::FontIcon ic;
    ic.Glyph(glyph);
    ic.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons, Segoe MDL2 Assets"));
    ic.FontSize(fontSize);
    ic.Foreground(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0xF0, 0xF0, 0xF4}));

    muxc::Button btn;
    btn.Content(ic);
    btn.Width(30);
    btn.Height(30);
    btn.MinWidth(0);
    btn.MinHeight(0);
    btn.Padding(mux::Thickness{0, 0, 0, 0});
    btn.CornerRadius(mux::CornerRadius{15, 15, 15, 15});
    btn.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{0, 0, 0, 0}));
    btn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    muxc::ToolTipService::SetToolTip(btn, winrt::box_value(tooltip));
    return btn;
}

void BuildPopup(const mux::XamlRoot& xamlRoot) {
    muxc_primitives::Popup popup;
    popup.IsLightDismissEnabled(true);
    if (xamlRoot) popup.XamlRoot(xamlRoot);

    muxc::Border card;
    card.Name(kPopupCardName);
    card.RequestedTheme(mux::ElementTheme::Dark);
    card.Width(kCardWidth);
    card.Padding(mux::Thickness{14, 14, 14, 14});
    card.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    card.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0x1E, 0x1E, 0x20}));
    card.BorderBrush(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0x36, 0x36, 0x3B}));
    card.BorderThickness(mux::Thickness{1, 1, 1, 1});
    try {
        card.Shadow(muxm::ThemeShadow());
        card.Translation({0.0f, 0.0f, 32.0f});
    } catch (...) {}

    muxc::StackPanel root;
    root.Spacing(12);

    // ---- 1. Zen Dot-Grid Polar Pad with Scheme Pills, Up to 3 Dots, & Actions ----
    muxc::Border padBorder;
    padBorder.Width(kVisPad);
    padBorder.Height(kVisPad);
    padBorder.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
    padBorder.BorderThickness(mux::Thickness{1, 1, 1, 1});
    padBorder.BorderBrush(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0x32, 0x32, 0x36}));
    padBorder.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0x26, 0x26, 0x29}));

    muxc::Grid padGrid;
    padGrid.Width(kVisPad);
    padGrid.Height(kVisPad);
    padGrid.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{1, 0, 0, 0}));

    muxc::Image padImg;
    padImg.Width(kVisPad);
    padImg.Height(kVisPad);
    padImg.Source(CreateDotGridPadBitmap(static_cast<int>(kVisPad), static_cast<int>(kVisPad)));
    padImg.Stretch(muxm::Stretch::Fill);
    padImg.IsHitTestVisible(false);
    padGrid.Children().Append(padImg);

    muxc::TextBlock hint;
    hint.Text(L"Click anywhere to add a color");
    hint.FontSize(12);
    hint.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    hint.Foreground(muxm::SolidColorBrush(winrt::Windows::UI::Color{160, 0xEA, 0xEA, 0xEE}));
    hint.HorizontalAlignment(mux::HorizontalAlignment::Center);
    hint.VerticalAlignment(mux::VerticalAlignment::Center);
    hint.IsHitTestVisible(false);
    padGrid.Children().Append(hint);
    t_popup.clickToAddHint = hint;

    // Secondary dots added before primary dot so primary stays visually on top
    for (int i = kMaxDots - 1; i >= 0; --i) {
        double sz = (i == 0) ? kPrimaryDotSize : kSecondaryDotSize;
        double bw = (i == 0) ? 5.0 : 3.0;
        muxm::TranslateTransform tr;
        muxm::SolidColorBrush fill(winrt::Windows::UI::Color{255, 0x26, 0x45, 0x6B});
        muxc::Border dot;
        dot.Width(sz);
        dot.Height(sz);
        dot.CornerRadius(mux::CornerRadius{sz * 0.5, sz * 0.5, sz * 0.5, sz * 0.5});
        dot.BorderThickness(mux::Thickness{bw, bw, bw, bw});
        dot.BorderBrush(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0xFF, 0xFF, 0xFF}));
        dot.Background(fill);
        dot.HorizontalAlignment(mux::HorizontalAlignment::Left);
        dot.VerticalAlignment(mux::VerticalAlignment::Top);
        dot.RenderTransform(tr);
        dot.IsHitTestVisible(false);
        dot.Visibility(mux::Visibility::Collapsed);
        try {
            dot.Shadow(muxm::ThemeShadow());
            dot.Translation({0.0f, 0.0f, (i == 0) ? 12.0f : 6.0f});
        } catch (...) {}

        padGrid.Children().Append(dot);
        t_popup.dotEls[i] = dot;
        t_popup.dotTransforms[i] = tr;
        t_popup.dotFills[i] = fill;
    }

    // Scheme toggle pill bar (top center of pad: Auto | Light | Dark)
    muxc::StackPanel schemeRow;
    schemeRow.Orientation(muxc::Orientation::Horizontal);
    schemeRow.Spacing(4);
    schemeRow.HorizontalAlignment(mux::HorizontalAlignment::Center);
    schemeRow.VerticalAlignment(mux::VerticalAlignment::Top);
    schemeRow.Margin(mux::Thickness{0, 8, 0, 0});

    auto btnAuto = MakeOverlayIconButton(L"\uE945", L"Auto Light/Dark (contrast)", 12.0);
    auto btnLight = MakeOverlayIconButton(L"\uE706", L"Light Mode", 13.0);
    auto btnDark = MakeOverlayIconButton(L"\uE708", L"Dark Mode", 13.0);

    btnAuto.Click([](auto&&, auto&&) {
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        cfg.active = true;
        cfg.themeMode = 0;
        if (!cfg.hasCustomColor && cfg.dots.empty()) cfg.active = false;
        CommitThemeUpdate(cfg, true);
    });
    btnLight.Click([](auto&&, auto&&) {
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        cfg.active = true;
        cfg.themeMode = 1;
        CommitThemeUpdate(cfg, true);
    });
    btnDark.Click([](auto&&, auto&&) {
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        cfg.active = true;
        cfg.themeMode = 2;
        CommitThemeUpdate(cfg, true);
    });
    schemeRow.Children().Append(btnAuto);
    schemeRow.Children().Append(btnLight);
    schemeRow.Children().Append(btnDark);
    padGrid.Children().Append(schemeRow);
    t_popup.btnAuto = winrt::make_weak(btnAuto);
    t_popup.btnLight = winrt::make_weak(btnLight);
    t_popup.btnDark = winrt::make_weak(btnDark);

    // Subtle top-right reset button
    auto resetBtn = MakeOverlayIconButton(L"\uE777", L"Reset profile to Dia default", 12.0);
    resetBtn.HorizontalAlignment(mux::HorizontalAlignment::Right);
    resetBtn.VerticalAlignment(mux::VerticalAlignment::Top);
    resetBtn.Margin(mux::Thickness{0, 8, 8, 0});
    resetBtn.Opacity(0.65);
    resetBtn.Click([](auto&&, auto&&) {
        ProfileTheme reset{};
        CommitThemeUpdate(reset, true);
    });
    padGrid.Children().Append(resetBtn);

    // Bottom center dot actions (+ Add Dot, - Remove Dot, Cycle Harmony)
    muxc::StackPanel actionsRow;
    actionsRow.Orientation(muxc::Orientation::Horizontal);
    actionsRow.Spacing(6);
    actionsRow.HorizontalAlignment(mux::HorizontalAlignment::Center);
    actionsRow.VerticalAlignment(mux::VerticalAlignment::Bottom);
    actionsRow.Margin(mux::Thickness{0, 0, 0, 8});

    auto btnAddDot = MakeOverlayIconButton(L"\uE710", L"Add gradient color (up to 3)", 13.0);
    auto btnRemoveDot = MakeOverlayIconButton(L"\uE738", L"Remove gradient color", 13.0);
    auto btnHarmony = MakeOverlayIconButton(L"\uE8AB", L"Cycle gradient harmony", 13.0);

    btnAddDot.Click([](auto&&, auto&&) {
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        if (static_cast<int>(cfg.dots.size()) >= kMaxDots) return;
        cfg.active = true;
        cfg.hasCustomColor = true;
        if (cfg.dots.empty()) {
            ThemeDot d{kRefCenter + 55.0, kRefCenter - 40.0, kDotFloat};
            cfg.dots.push_back(d);
            cfg.harmony = kHarmonyFloating;
        } else if (cfg.dots.size() == 1) {
            cfg.harmony = kHarmonySingleAnalogous;
            ThemeDot d2{kRefCenter, kRefCenter, cfg.dots[0].type};
            cfg.dots.push_back(d2);
            RecomputeHarmonyDots(cfg);
        } else {
            cfg.harmony = kHarmonyAnalogous;
            ThemeDot d3{kRefCenter, kRefCenter, cfg.dots[0].type};
            cfg.dots.push_back(d3);
            RecomputeHarmonyDots(cfg);
        }
        CommitThemeUpdate(cfg, true);
    });
    btnRemoveDot.Click([](auto&&, auto&&) {
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        if (cfg.dots.empty()) return;
        cfg.dots.pop_back();
        if (cfg.dots.empty()) {
            cfg.hasCustomColor = false;
            if (cfg.themeMode == 0) cfg.active = false;
            cfg.harmony = kHarmonyFloating;
        } else if (cfg.dots.size() == 1) {
            cfg.harmony = kHarmonyFloating;
        } else {
            cfg.harmony = kHarmonySingleAnalogous;
            RecomputeHarmonyDots(cfg);
        }
        CommitThemeUpdate(cfg, true);
    });
    btnHarmony.Click([](auto&&, auto&&) {
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        if (cfg.dots.size() < 2) return;
        if (cfg.dots.size() == 2) {
            cfg.harmony = (cfg.harmony == kHarmonySingleAnalogous) ? kHarmonyComplementary : kHarmonySingleAnalogous;
        } else {
            if (cfg.harmony == kHarmonyAnalogous) cfg.harmony = kHarmonySplitComplementary;
            else if (cfg.harmony == kHarmonySplitComplementary) cfg.harmony = kHarmonyTriadic;
            else if (cfg.harmony == kHarmonyTriadic) cfg.harmony = kHarmonyFloating;
            else cfg.harmony = kHarmonyAnalogous;
        }
        RecomputeHarmonyDots(cfg);
        CommitThemeUpdate(cfg, true);
    });
    actionsRow.Children().Append(btnAddDot);
    actionsRow.Children().Append(btnRemoveDot);
    actionsRow.Children().Append(btnHarmony);
    padGrid.Children().Append(actionsRow);
    t_popup.btnAddDot = winrt::make_weak(btnAddDot);
    t_popup.btnRemoveDot = winrt::make_weak(btnRemoveDot);
    t_popup.btnHarmony = winrt::make_weak(btnHarmony);

    auto pointOverOverlayControls = [](double x, double y) -> bool {
        if (y <= 42.0 && ((x >= 96.0 && x <= 208.0) || x >= 262.0)) return true;
        if (y >= kVisPad - 42.0 && x >= 94.0 && x <= 210.0) return true;
        return false;
    };

    auto applyPadDrag = [](double vx, double vy, bool flushDisk) {
        double rx = 0, ry = 0;
        VisToRef(vx, vy, rx, ry);
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        cfg.active = true;
        cfg.hasCustomColor = true;
        if (cfg.dots.empty()) {
            ThemeDot d{rx, ry, kDotFloat};
            cfg.dots.push_back(d);
            t_popup.draggedDotIndex = 0;
        }
        int idx = std::clamp(t_popup.draggedDotIndex, 0, static_cast<int>(cfg.dots.size()) - 1);
        ThemeDot& target = cfg.dots[idx];
        target.x = rx;
        target.y = ry;
        target.hasExact = false;
        if (target.type == kDotExplicitLightness) target.type = kDotFloat;

        if (idx == 0) {
            if (cfg.dots.size() >= 2 && cfg.harmony != kHarmonyFloating) {
                RecomputeHarmonyDots(cfg);
            }
            // Refresh lightness for float dot
            GetColorFromPosition(target.x, target.y, target.type, cfg.lightness);
        } else {
            // Dragging a secondary dot switches to free placement (floating harmony)
            cfg.harmony = kHarmonyFloating;
        }
        CommitThemeUpdate(cfg, flushDisk);
    };

    padGrid.PointerPressed([pointOverOverlayControls, applyPadDrag](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        auto g = s.template try_as<mux::UIElement>();
        if (!g) return;
        auto pt = e.GetCurrentPoint(g);
        if (pointOverOverlayControls(pt.Position().X, pt.Position().Y)) return;

        auto props = pt.Properties();
        if (props.IsRightButtonPressed()) {
            // Right-click a dot to remove it (like Zen's onDotMouseUp button === 2)
            ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
            int hit = -1;
            double bestD = 26.0;
            for (int i = 0; i < static_cast<int>(cfg.dots.size()); ++i) {
                double vx = 0, vy = 0;
                RefToVis(cfg.dots[i].x, cfg.dots[i].y, vx, vy);
                double d = std::hypot(pt.Position().X - vx, pt.Position().Y - vy);
                if (d < bestD) { bestD = d; hit = i; }
            }
            if (hit >= 0) {
                cfg.dots.erase(cfg.dots.begin() + hit);
                if (cfg.dots.empty()) {
                    cfg.hasCustomColor = false;
                    if (cfg.themeMode == 0) cfg.active = false;
                    cfg.harmony = kHarmonyFloating;
                } else if (cfg.dots.size() == 1) {
                    cfg.harmony = kHarmonyFloating;
                } else {
                    cfg.harmony = kHarmonySingleAnalogous;
                    RecomputeHarmonyDots(cfg);
                }
                CommitThemeUpdate(cfg, true);
                e.Handled(true);
            }
            return;
        }

        if (!props.IsLeftButtonPressed()) return;
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        int hit = 0;
        double bestD = 26.0;
        for (int i = 0; i < static_cast<int>(cfg.dots.size()); ++i) {
            double vx = 0, vy = 0;
            RefToVis(cfg.dots[i].x, cfg.dots[i].y, vx, vy);
            double d = std::hypot(pt.Position().X - vx, pt.Position().Y - vy);
            if (d < bestD) { bestD = d; hit = i; }
        }
        t_popup.draggedDotIndex = cfg.dots.empty() ? 0 : hit;
        t_popup.draggingPad = true;
        g.CapturePointer(e.Pointer());
        applyPadDrag(pt.Position().X, pt.Position().Y, false);
        e.Handled(true);
    });
    padGrid.PointerMoved([applyPadDrag](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_popup.draggingPad) return;
        if (auto g = s.template try_as<mux::UIElement>()) {
            auto pos = e.GetCurrentPoint(g).Position();
            applyPadDrag(pos.X, pos.Y, false);
        }
    });
    padGrid.PointerReleased([applyPadDrag](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_popup.draggingPad) return;
        t_popup.draggingPad = false;
        if (auto g = s.template try_as<mux::UIElement>()) {
            auto pos = e.GetCurrentPoint(g).Position();
            g.ReleasePointerCapture(e.Pointer());
            applyPadDrag(pos.X, pos.Y, true);
        }
        t_popup.draggedDotIndex = -1;
    });
    padGrid.PointerCanceled([](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        t_popup.draggingPad = false;
        t_popup.draggedDotIndex = -1;
        if (auto g = s.template try_as<mux::UIElement>()) {
            g.ReleasePointerCapture(e.Pointer());
        }
    });

    padBorder.Child(padGrid);
    root.Children().Append(padBorder);

    // ---- 2. Paginated Preset Swatch Carousel (< 9 circles > + subtle page name) ----
    muxc::StackPanel presetsSection;
    presetsSection.Spacing(6);

    muxc::Grid pagesBar;
    pagesBar.ColumnSpacing(2);
    muxc::ColumnDefinition pcL, pcMid, pcR;
    pcL.Width(mux::GridLengthHelper::Auto());
    pcMid.Width(mux::GridLength{1, mux::GridUnitType::Star});
    pcR.Width(mux::GridLengthHelper::Auto());
    pagesBar.ColumnDefinitions().Append(pcL);
    pagesBar.ColumnDefinitions().Append(pcMid);
    pagesBar.ColumnDefinitions().Append(pcR);

    auto btnPageLeft = MakeOverlayIconButton(L"\uE76B", L"Previous preset palette", 11.0);
    btnPageLeft.Width(24);
    btnPageLeft.Height(24);
    btnPageLeft.Click([](auto&&, auto&&) {
        t_popup.currentPage = (std::max)(0, t_popup.currentPage - 1);
        RefreshPresetRow(GetProfileTheme(t_popup.profileName));
    });
    muxc::Grid::SetColumn(btnPageLeft, 0);
    pagesBar.Children().Append(btnPageLeft);
    t_popup.btnPageLeft = winrt::make_weak(btnPageLeft);

    muxc::Grid swatchesRow;
    swatchesRow.ColumnSpacing(3);
    for (int i = 0; i < 9; ++i) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{1, mux::GridUnitType::Star});
        swatchesRow.ColumnDefinitions().Append(cd);

        muxc::Border sw;
        sw.Width(24);
        sw.Height(24);
        sw.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
        sw.HorizontalAlignment(mux::HorizontalAlignment::Center);
        sw.VerticalAlignment(mux::VerticalAlignment::Center);

        muxc::Button btn;
        btn.Content(sw);
        btn.Padding(mux::Thickness{0, 0, 0, 0});
        btn.MinWidth(0);
        btn.MinHeight(0);
        btn.Width(26);
        btn.Height(26);
        btn.CornerRadius(mux::CornerRadius{13, 13, 13, 13});
        btn.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{0, 0, 0, 0}));
        btn.BorderThickness(mux::Thickness{0, 0, 0, 0});
        btn.HorizontalAlignment(mux::HorizontalAlignment::Center);
        btn.Click([i](auto&&, auto&&) {
            int page = std::clamp(t_popup.currentPage, 0, 6);
            const auto& pr = kPresetPages[page][i];
            ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
            cfg.active = true;
            cfg.hasCustomColor = true;
            cfg.lightness = pr.lightness;
            cfg.harmony = pr.harmony;
            cfg.dots.clear();
            ThemeDot d0{pr.x, pr.y, pr.type, true, pr.c1[0], pr.c1[1], pr.c1[2]};
            cfg.dots.push_back(d0);
            if (pr.numDots >= 2) {
                cfg.dots.push_back({kRefCenter, kRefCenter, pr.type});
            }
            if (pr.numDots >= 3) {
                cfg.dots.push_back({kRefCenter, kRefCenter, pr.type});
            }
            RecomputeHarmonyDots(cfg);
            if (pr.numDots >= 3) {
                if (cfg.dots.size() >= 2) {
                    cfg.dots[1].hasExact = true;
                    cfg.dots[1].exactR = pr.c2[0];
                    cfg.dots[1].exactG = pr.c2[1];
                    cfg.dots[1].exactB = pr.c2[2];
                }
                if (cfg.dots.size() >= 3) {
                    cfg.dots[2].hasExact = true;
                    cfg.dots[2].exactR = pr.c3[0];
                    cfg.dots[2].exactG = pr.c3[1];
                    cfg.dots[2].exactB = pr.c3[2];
                }
            }
            CommitThemeUpdate(cfg, true);
        });
        muxc::Grid::SetColumn(btn, i);
        swatchesRow.Children().Append(btn);
        t_popup.presetEls[i] = winrt::make_weak(sw);
    }
    muxc::Grid::SetColumn(swatchesRow, 1);
    pagesBar.Children().Append(swatchesRow);

    auto btnPageRight = MakeOverlayIconButton(L"\uE76C", L"Next preset palette", 11.0);
    btnPageRight.Width(24);
    btnPageRight.Height(24);
    btnPageRight.Click([](auto&&, auto&&) {
        t_popup.currentPage = (std::min)(6, t_popup.currentPage + 1);
        RefreshPresetRow(GetProfileTheme(t_popup.profileName));
    });
    muxc::Grid::SetColumn(btnPageRight, 2);
    pagesBar.Children().Append(btnPageRight);
    t_popup.btnPageRight = winrt::make_weak(btnPageRight);

    presetsSection.Children().Append(pagesBar);

    muxc::TextBlock pageLbl;
    pageLbl.Text(kPageNames[t_popup.currentPage]);
    pageLbl.FontSize(11);
    pageLbl.Foreground(muxm::SolidColorBrush(winrt::Windows::UI::Color{140, 0xE0, 0xE0, 0xE4}));
    pageLbl.HorizontalAlignment(mux::HorizontalAlignment::Center);
    presetsSection.Children().Append(pageLbl);
    t_popup.pageTitleText = winrt::make_weak(pageLbl);

    root.Children().Append(presetsSection);

    // ---- 3. Bottom Controls: Zen Sine-Wave Opacity Slider + Circular Texture Dial ----
    muxc::Grid bottomRow;
    bottomRow.ColumnSpacing(12);
    muxc::ColumnDefinition bc0, bc1;
    bc0.Width(mux::GridLength{1, mux::GridUnitType::Star});
    bc1.Width(mux::GridLengthHelper::Auto());
    bottomRow.ColumnDefinitions().Append(bc0);
    bottomRow.ColumnDefinitions().Append(bc1);

    // Sine-wave slider track + thumb
    muxc::Grid waveGrid;
    waveGrid.Height(36);
    waveGrid.VerticalAlignment(mux::VerticalAlignment::Center);
    waveGrid.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{1, 0, 0, 0}));
    muxc::ToolTipService::SetToolTip(waveGrid, winrt::box_value(L"Theme color intensity"));

    muxm::LinearGradientBrush waveBrush;
    waveBrush.StartPoint({0.0f, 0.5f});
    waveBrush.EndPoint({1.0f, 0.5f});
    muxm::GradientStop ws0, ws1, ws2;
    ws0.Color({255, 0xC4, 0xC6, 0xCC});
    ws0.Offset(0.0);
    ws1.Color({255, 0xC4, 0xC6, 0xCC});
    ws1.Offset(0.5);
    ws2.Color({95, 0xA1, 0xA1, 0xA8});
    ws2.Offset(0.501);
    waveBrush.GradientStops().Append(ws0);
    waveBrush.GradientStops().Append(ws1);
    waveBrush.GradientStops().Append(ws2);
    t_popup.waveStop1 = ws1;
    t_popup.waveStop2 = ws2;

    muxm::PathFigure wf;
    muxm::PathSegmentCollection segs;
    for (int i = 0; i < 12; ++i) {
        muxm::BezierSegment bs;
        t_popup.waveSegs[i] = bs;
        segs.Append(bs);
    }
    wf.Segments(segs);
    muxm::PathGeometry pg;
    pg.Figures().Append(wf);
    muxsh::Path wavePath;
    wavePath.Data(pg);
    wavePath.Stroke(waveBrush);
    wavePath.StrokeThickness(4.0);
    wavePath.StrokeStartLineCap(muxm::PenLineCap::Round);
    wavePath.StrokeEndLineCap(muxm::PenLineCap::Round);
    wavePath.StrokeLineJoin(muxm::PenLineJoin::Round);
    wavePath.IsHitTestVisible(false);
    waveGrid.Children().Append(wavePath);
    t_popup.wavePath = wavePath;
    t_popup.waveFigure = wf;

    muxm::TranslateTransform thumbTr;
    muxc::Border thumb;
    thumb.Width(10);
    thumb.Height(26);
    thumb.CornerRadius(mux::CornerRadius{5, 5, 5, 5});
    thumb.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0xFF, 0xFF, 0xFF}));
    thumb.HorizontalAlignment(mux::HorizontalAlignment::Left);
    thumb.VerticalAlignment(mux::VerticalAlignment::Top);
    thumb.RenderTransform(thumbTr);
    thumb.IsHitTestVisible(false);
    waveGrid.Children().Append(thumb);
    t_popup.waveThumb = thumb;
    t_popup.waveThumbTransform = thumbTr;
    t_popup.waveTrackGrid = waveGrid;

    waveGrid.SizeChanged([](Inspectable const& s, mux::SizeChangedEventArgs const& e) {
        t_popup.waveTrackWidth = e.NewSize().Width;
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        UpdateWaveVisuals(cfg.opacity, cfg.active && cfg.hasCustomColor && !cfg.dots.empty());
    });

    auto applyWavePoint = [](double x, bool flushDisk) {
        double w = (std::max)(40.0, t_popup.waveTrackWidth);
        double frac = std::clamp(x / w, 0.0, 1.0);
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        if (!cfg.hasCustomColor) return;
        cfg.active = true;
        cfg.opacity = kMinOpacity + frac * (kMaxOpacity - kMinOpacity);
        CommitThemeUpdate(cfg, flushDisk);
    };
    waveGrid.PointerPressed([applyWavePoint](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        auto g = s.template try_as<mux::UIElement>();
        if (!g) return;
        t_popup.draggingWave = true;
        g.CapturePointer(e.Pointer());
        applyWavePoint(e.GetCurrentPoint(g).Position().X, false);
    });
    waveGrid.PointerMoved([applyWavePoint](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_popup.draggingWave) return;
        if (auto g = s.template try_as<mux::UIElement>()) {
            applyWavePoint(e.GetCurrentPoint(g).Position().X, false);
        }
    });
    waveGrid.PointerReleased([applyWavePoint](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_popup.draggingWave) return;
        t_popup.draggingWave = false;
        if (auto g = s.template try_as<mux::UIElement>()) {
            g.ReleasePointerCapture(e.Pointer());
            applyWavePoint(e.GetCurrentPoint(g).Position().X, true);
        }
    });
    waveGrid.PointerCanceled([](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        t_popup.draggingWave = false;
        if (auto g = s.template try_as<mux::UIElement>()) g.ReleasePointerCapture(e.Pointer());
    });

    muxc::Grid::SetColumn(waveGrid, 0);
    bottomRow.Children().Append(waveGrid);

    // Circular Texture / Grain Dial (16 radial dots + center grain preview + rotating pill handle)
    muxc::Grid texDial;
    texDial.Width(kTexDialSize);
    texDial.Height(kTexDialSize);
    texDial.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{1, 0, 0, 0}));
    muxc::ToolTipService::SetToolTip(texDial, winrt::box_value(L"Background grain texture (click or drag)"));

    double dialCenter = kTexDialSize * 0.5;
    double dialRadius = kTexDialSize * 0.5 - 6.0;
    for (int i = 0; i < 16; ++i) {
        double rad = (static_cast<double>(i) / 16.0) * 2.0 * kPi - kPi * 0.5;
        double dx = dialCenter + std::cos(rad) * dialRadius;
        double dy = dialCenter + std::sin(rad) * dialRadius;
        muxsh::Ellipse dot;
        dot.Width(3.5);
        dot.Height(3.5);
        dot.Fill(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0xD8, 0xD8, 0xDF}));
        dot.HorizontalAlignment(mux::HorizontalAlignment::Left);
        dot.VerticalAlignment(mux::VerticalAlignment::Top);
        muxm::TranslateTransform tr;
        tr.X(dx - 1.75);
        tr.Y(dy - 1.75);
        dot.RenderTransform(tr);
        dot.IsHitTestVisible(false);
        texDial.Children().Append(dot);
        t_popup.texDialDots[i] = dot;
    }

    muxc::Border faceBorder;
    faceBorder.Width(42);
    faceBorder.Height(42);
    faceBorder.CornerRadius(mux::CornerRadius{21, 21, 21, 21});
    faceBorder.BorderThickness(mux::Thickness{1, 1, 1, 1});
    faceBorder.BorderBrush(muxm::SolidColorBrush(winrt::Windows::UI::Color{70, 0xFF, 0xFF, 0xFF}));
    faceBorder.HorizontalAlignment(mux::HorizontalAlignment::Center);
    faceBorder.VerticalAlignment(mux::VerticalAlignment::Center);
    muxm::LinearGradientBrush faceGrad;
    faceGrad.StartPoint({1.0f, 1.0f});
    faceGrad.EndPoint({0.0f, 0.0f});
    muxm::GradientStop fg0, fg1;
    fg0.Color({35, 0xFF, 0xFF, 0xFF});
    fg0.Offset(0.0);
    fg1.Color({10, 0x00, 0x00, 0x00});
    fg1.Offset(1.0);
    faceGrad.GradientStops().Append(fg0);
    faceGrad.GradientStops().Append(fg1);
    faceBorder.Background(faceGrad);
    faceBorder.IsHitTestVisible(false);

    muxc::Image faceImg;
    faceImg.Width(40);
    faceImg.Height(40);
    faceImg.Stretch(muxm::Stretch::UniformToFill);
    faceImg.Source(CreateGrainBitmap(1, 0.5, 64, 64));
    faceImg.Opacity(0.0);
    faceBorder.Child(faceImg);
    texDial.Children().Append(faceBorder);
    t_popup.texFaceImg = faceImg;

    muxm::RotateTransform rotTr;
    muxm::TranslateTransform trTr;
    muxm::TransformGroup tg;
    tg.Children().Append(rotTr);
    tg.Children().Append(trTr);
    muxc::Border texHandle;
    texHandle.Width(6);
    texHandle.Height(12);
    texHandle.CornerRadius(mux::CornerRadius{3, 3, 3, 3});
    texHandle.Background(muxm::SolidColorBrush(winrt::Windows::UI::Color{255, 0xDC, 0xDC, 0xE2}));
    texHandle.HorizontalAlignment(mux::HorizontalAlignment::Left);
    texHandle.VerticalAlignment(mux::VerticalAlignment::Top);
    texHandle.RenderTransform(tg);
    texHandle.IsHitTestVisible(false);
    texDial.Children().Append(texHandle);
    t_popup.texHandle = texHandle;
    t_popup.texHandleRotate = rotTr;
    t_popup.texHandleTranslate = trTr;
    t_popup.texDialGrid = texDial;

    auto applyTexPoint = [](double x, double y, bool flushDisk) {
        double c = kTexDialSize * 0.5;
        double deg = std::atan2(y - c, x - c) * 180.0 / kPi + 90.0;
        if (deg < 0.0) deg += 360.0;
        double step = std::round((deg / 360.0) * 16.0) / 16.0;
        if (step >= 0.99) step = 0.0;
        ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
        if (!cfg.hasCustomColor) return;
        cfg.active = true;
        if (step > 0.01 && cfg.textureType == 0) cfg.textureType = 1;  // default to Sand
        cfg.texture = step;
        CommitThemeUpdate(cfg, flushDisk);
    };
    texDial.PointerPressed([](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        auto g = s.template try_as<mux::UIElement>();
        if (!g) return;
        t_popup.draggingTex = true;
        t_popup.texMovedDuringDrag = false;
        g.CapturePointer(e.Pointer());
    });
    texDial.PointerMoved([applyTexPoint](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_popup.draggingTex) return;
        t_popup.texMovedDuringDrag = true;
        if (auto g = s.template try_as<mux::UIElement>()) {
            auto p = e.GetCurrentPoint(g).Position();
            applyTexPoint(p.X, p.Y, false);
        }
    });
    texDial.PointerReleased([applyTexPoint](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        if (!t_popup.draggingTex) return;
        t_popup.draggingTex = false;
        if (auto g = s.template try_as<mux::UIElement>()) {
            g.ReleasePointerCapture(e.Pointer());
            if (!t_popup.texMovedDuringDrag) {
                ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
                if (cfg.hasCustomColor) {
                    cfg.active = true;
                    cfg.textureType = static_cast<uint8_t>((cfg.textureType + 1) % 5);
                    if (cfg.textureType == 0) {
                        cfg.texture = 0.0;
                    } else if (cfg.texture <= 0.01) {
                        cfg.texture = kDefaultGrain;
                    }
                    CommitThemeUpdate(cfg, true);
                }
            } else {
                auto p = e.GetCurrentPoint(g).Position();
                applyTexPoint(p.X, p.Y, true);
            }
        }
    });
    texDial.PointerCanceled([](auto&& s, muxi::PointerRoutedEventArgs const& e) {
        t_popup.draggingTex = false;
        if (auto g = s.template try_as<mux::UIElement>()) g.ReleasePointerCapture(e.Pointer());
    });

    muxc::StackPanel texWrap;
    texWrap.Spacing(2);
    texWrap.HorizontalAlignment(mux::HorizontalAlignment::Center);
    texWrap.Children().Append(texDial);

    muxc::TextBlock texLbl;
    texLbl.Text(L"None");
    texLbl.FontSize(10);
    texLbl.Foreground(muxm::SolidColorBrush(winrt::Windows::UI::Color{140, 0xE0, 0xE0, 0xE4}));
    texLbl.HorizontalAlignment(mux::HorizontalAlignment::Center);
    texWrap.Children().Append(texLbl);
    t_popup.texLabel = texLbl;

    muxc::Grid::SetColumn(texWrap, 1);
    bottomRow.Children().Append(texWrap);
    root.Children().Append(bottomRow);

    card.Child(root);
    popup.Child(card);

    t_popup.popup = popup;
    t_popup.card = card;
    t_popup.padGrid = padGrid;
}

void ShowPopupAt(const mux::XamlRoot& xamlRoot, POINT screenPt, const std::wstring& profileName) {
    if (!xamlRoot) return;
    if (!t_popup.popup) {
        BuildPopup(xamlRoot);
    }
    auto popup = t_popup.popup;
    if (!popup) return;

    if (popup.XamlRoot() != xamlRoot) {
        popup.IsOpen(false);
        popup.XamlRoot(xamlRoot);
    }

    t_popup.profileName = profileName.empty() ? L"Default" : profileName;

    ProfileTheme cfg = GetProfileTheme(t_popup.profileName);
    if (!cfg.active && cfg.dots.empty()) {
        winrt::Windows::UI::Color cur{};
        if (Engine_DiaCurrentTintColor(cur)) {
            double rx = kRefCenter, ry = kRefCenter;
            CalculateInitialPosition({cur.R, cur.G, cur.B}, rx, ry);
            t_popup.currentPage = (RelativeLuminance({cur.R, cur.G, cur.B}) > 0.45) ? 2 : 4;
            // Seed preview dot without marking active yet
            cfg.dots.push_back({rx, ry, kDotFloat});
            SaveProfileTheme(t_popup.profileName, cfg, false);
        }
    } else if (cfg.dots.empty()) {
        t_popup.currentPage = EffectiveIsDark(cfg) ? 4 : 2;
    }

    SyncPopupControls();

    double left = 40.0;
    double top = 80.0;
    try {
        double scale = xamlRoot.RasterizationScale();
        if (scale <= 0.0) scale = 1.0;
        HWND hwnd = nullptr;
        if (auto env = xamlRoot.ContentIslandEnvironment()) {
            hwnd = reinterpret_cast<HWND>(env.AppWindowId().Value);
        }
        if (!hwnd) hwnd = GetForegroundWindow();
        POINT clientPt = screenPt;
        if (hwnd && IsWindow(hwnd)) {
            ScreenToClient(hwnd, &clientPt);
        }
        double dipX = clientPt.x / scale;
        double dipY = clientPt.y / scale;

        double maxW = xamlRoot.Size().Width;
        double maxH = xamlRoot.Size().Height;
        constexpr double kPopupW = kCardWidth;
        constexpr double kPopupH = 472.0;

        left = dipX + 10.0;
        top = dipY - 40.0;
        if (maxW > kPopupW + 24.0) left = std::clamp(left, 12.0, maxW - kPopupW - 12.0);
        if (maxH > kPopupH + 24.0) top = std::clamp(top, 12.0, maxH - kPopupH - 12.0);
    } catch (...) {}

    popup.HorizontalOffset(left);
    popup.VerticalOffset(top);
    popup.IsOpen(true);
}

// ---- Edit Profile Menu Injection -------------------------------------------

using ItemVector = winrt::Windows::Foundation::Collections::IVector<muxc::MenuFlyoutItemBase>;

ItemVector MenuItemsOf(muxc::ItemsControl& presenter) {
    try {
        if (auto src = presenter.ItemsSource()) {
            if (auto vec = src.try_as<ItemVector>()) return vec;
        }
    } catch (...) {}
    try {
        auto items = presenter.Items();
        if (items) {
            if (auto vec = items.try_as<ItemVector>()) return vec;
        }
    } catch (...) {}
    return nullptr;
}

std::wstring ItemTextOf(const muxc::MenuFlyoutItemBase& itemBase) {
    if (!itemBase) return L"";
    try {
        if (auto sub = itemBase.try_as<muxc::MenuFlyoutSubItem>()) {
            std::wstring t(sub.Text());
            if (!t.empty()) return t;
        }
        if (auto mi = itemBase.try_as<muxc::MenuFlyoutItem>()) {
            std::wstring t(mi.Text());
            if (!t.empty()) return t;
        }
        auto found = FindVisualEl(itemBase, [](const mux::FrameworkElement& fe) {
            if (auto tb = fe.try_as<muxc::TextBlock>()) {
                return !tb.Text().empty();
            }
            return false;
        });
        if (auto tb = found.try_as<muxc::TextBlock>()) {
            return std::wstring(tb.Text());
        }
    } catch (...) {}
    return L"";
}

bool HasNamedMenuItem(const ItemVector& items, const wchar_t* name) {
    try {
        for (uint32_t i = 0; i < items.Size(); ++i) {
            if (auto fe = items.GetAt(i).try_as<mux::FrameworkElement>()) {
                if (fe.Name() == name) return true;
            }
        }
    } catch (...) {}
    return false;
}

bool HasOurAdvancedItem(const ItemVector& items) {
    return HasNamedMenuItem(items, kMenuItemName);
}

void RemoveOurItemFrom(const ItemVector& items) {
    try {
        for (int i = static_cast<int>(items.Size()) - 1; i >= 0; --i) {
            if (auto fe = items.GetAt(static_cast<uint32_t>(i)).try_as<mux::FrameworkElement>()) {
                if (fe.Name() == kMenuItemName || fe.Name() == kIconMenuItemName) {
                    items.RemoveAt(static_cast<uint32_t>(i));
                }
            }
        }
    } catch (...) {}
}

std::wstring ProfileNameForMenu(const mux::XamlRoot& xr) {
    if (xr) {
        try {
            if (auto content = xr.Content()) {
                std::wstring p = Engine_ProfileNameForRoot(content);
                if (!p.empty()) return p;
            }
        } catch (...) {}
    }
    return Engine_ActiveProfileName();
}

struct SavedSwatchRingEntry {
    winrt::weak_ref<mux::UIElement> el;
    double savedOpacity = 1.0;
    muxm::Brush savedBorder{nullptr};
    bool isBorderBrush = false;
};
thread_local std::vector<SavedSwatchRingEntry> t_savedSwatchRings;

void RestoreSwatchRings() {
    for (auto& e : t_savedSwatchRings) {
        if (auto el = e.el.get()) {
            try {
                if (e.isBorderBrush) {
                    if (auto b = el.try_as<muxc::Border>()) b.BorderBrush(e.savedBorder);
                } else {
                    el.Opacity(e.savedOpacity);
                }
            } catch (...) {}
        }
    }
    t_savedSwatchRings.clear();
}

void SaveAndHideSwatchRingBorder(const muxc::Border& b) {
    if (!b) return;
    for (const auto& e : t_savedSwatchRings) {
        if (e.isBorderBrush && e.el.get() == b) return;
    }
    SavedSwatchRingEntry e;
    e.el = winrt::make_weak(b.try_as<mux::UIElement>());
    try {
        e.savedBorder = b.BorderBrush();
        e.isBorderBrush = true;
        b.BorderBrush(muxm::SolidColorBrush(winrt::Windows::UI::Color{0, 0, 0, 0}));
        t_savedSwatchRings.push_back(std::move(e));
    } catch (...) {}
}

void SaveAndHideSwatchRingOpacity(const mux::UIElement& el) {
    if (!el) return;
    for (const auto& e : t_savedSwatchRings) {
        if (!e.isBorderBrush && e.el.get() == el) return;
    }
    SavedSwatchRingEntry e;
    e.el = winrt::make_weak(el);
    try {
        e.savedOpacity = el.Opacity();
        e.isBorderBrush = false;
        el.Opacity(0.0);
        t_savedSwatchRings.push_back(std::move(e));
    } catch (...) {}
}

void UpdateNativeSwatchRing(const mux::DependencyObject& swatchRow, bool hideRing) {
    if (!swatchRow) return;
    if (!hideRing) {
        RestoreSwatchRings();
        return;
    }
    static thread_local bool s_loggedSwatch = false;
    bool logRow = !s_loggedSwatch;
    if (logRow) s_loggedSwatch = true;

    std::vector<mux::DependencyObject> stack{swatchRow};
    int guard = 0;
    while (!stack.empty() && guard++ < 220) {
        auto cur = stack.back();
        stack.pop_back();
        if (cur != swatchRow) {
            if (auto fe = cur.try_as<mux::FrameworkElement>()) {
                double w = 0.0, h = 0.0;
                try { w = fe.ActualWidth(); h = fe.ActualHeight(); } catch (...) {}
                if (w > 10.0 && w <= 44.0 && h > 10.0 && h <= 44.0) {
                    if (auto sh = cur.try_as<muxsh::Shape>()) {
                        try {
                            auto st = sh.Stroke();
                            auto fl = sh.Fill();
                            if (logRow) {
                                Log("advancedColors: swatch Shape %.0fx%.0f hasStroke=%d hasFill=%d",
                                    w, h, BrushHasVisibleOpaqueOrSemi(st) ? 1 : 0,
                                    BrushHasVisibleOpaqueOrSemi(fl) ? 1 : 0);
                            }
                            if (BrushHasVisibleOpaqueOrSemi(st) && !BrushHasVisibleOpaqueOrSemi(fl)) {
                                SaveAndHideSwatchRingOpacity(fe);
                            }
                        } catch (...) {}
                    } else if (auto b = cur.try_as<muxc::Border>()) {
                        try {
                            auto bt = b.BorderThickness();
                            auto bb = b.BorderBrush();
                            auto bg = b.Background();
                            if (bt.Left >= 0.5 && BrushHasVisibleOpaqueOrSemi(bb)) {
                                if (logRow) {
                                    Log("advancedColors: swatch Border %.0fx%.0f bt=%.1f hasBb=1 hasBg=%d",
                                        w, h, bt.Left, BrushHasVisibleOpaqueOrSemi(bg) ? 1 : 0);
                                }
                                if (!BrushHasVisibleOpaqueOrSemi(bg)) {
                                    SaveAndHideSwatchRingOpacity(fe);
                                } else {
                                    SaveAndHideSwatchRingBorder(b);
                                }
                            }
                        } catch (...) {}
                    } else if (auto ctrl = cur.try_as<muxc::Control>()) {
                        try {
                            auto bt = ctrl.BorderThickness();
                            auto bb = ctrl.BorderBrush();
                            if (bt.Left >= 0.5 && BrushHasVisibleOpaqueOrSemi(bb)) {
                                if (logRow) {
                                    Log("advancedColors: swatch Ctrl %.0fx%.0f type='%ls' bt=%.1f",
                                        w, h, std::wstring(winrt::get_class_name(cur)).c_str(), bt.Left);
                                }
                                ctrl.BorderBrush(muxm::SolidColorBrush(winrt::Windows::UI::Color{0, 0, 0, 0}));
                            }
                        } catch (...) {}
                    }
                }
            }
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 220; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void AttachNativeSwatchClearHook(const muxc::MenuFlyoutItemBase& swatchItem,
                                 const mux::XamlRoot& fallbackRoot) {
    if (!swatchItem) return;
    try {
        auto fe = swatchItem.try_as<mux::FrameworkElement>();
        if (!fe || fe.Tag()) return;
        fe.Tag(winrt::box_value(L"dtHooked"));
        winrt::weak_ref<mux::XamlRoot> rootWeak = fallbackRoot ? winrt::make_weak(fallbackRoot) : nullptr;
        fe.AddHandler(
            mux::UIElement::PointerReleasedEvent(),
            winrt::box_value(muxi::PointerEventHandler([rootWeak](Inspectable const& sender, muxi::PointerRoutedEventArgs const&) {
                mux::XamlRoot xr = rootWeak.get();
                if (auto sfe = sender.try_as<mux::FrameworkElement>()) {
                    if (auto sxr = sfe.XamlRoot()) xr = sxr;
                }
                RestoreSwatchRings();
                ResetProfileColorOnly(ProfileNameForMenu(xr));
            })),
            true);
    } catch (...) {}
}

void InsertAdvancedColorsInto(const ItemVector& items, const mux::XamlRoot& fallbackRoot) {
    if (!items || items.Size() == 0) return;

    if (items.Size() >= 2) {
        std::wstring firstTxt = ItemTextOf(items.GetAt(0));
        if (!StartsWithNoCase(firstTxt, L"Customize") &&
            !StartsWithNoCase(firstTxt, L"Rename") &&
            !StartsWithNoCase(firstTxt, L"Profile settings")) {
            AttachNativeSwatchClearHook(items.GetAt(0), fallbackRoot);
            ProfileTheme profCfg = GetProfileTheme(ProfileNameForMenu(fallbackRoot));
            UpdateNativeSwatchRing(items.GetAt(0), profCfg.active && profCfg.hasCustomColor);
        }
    }

    // "Change Profile Icon" only exists when the profile-emoji tweak is on.
    const bool profileEmojiOn =
        GetPrivateProfileIntW(L"tweaks", L"profileEmoji", 0, g_configPath.c_str()) != 0;
    const bool hasAdv = HasOurAdvancedItem(items);
    const bool hasIconPresent = HasNamedMenuItem(items, kIconMenuItemName);
    if (!profileEmojiOn && hasIconPresent) {
        try {
            for (int i = static_cast<int>(items.Size()) - 1; i >= 0; --i) {
                if (auto fe = items.GetAt(static_cast<uint32_t>(i)).try_as<mux::FrameworkElement>()) {
                    if (fe.Name() == kIconMenuItemName) {
                        items.RemoveAt(static_cast<uint32_t>(i));
                    }
                }
            }
        } catch (...) {}
    }
    const bool hasIcon = profileEmojiOn && hasIconPresent;
    if (hasAdv && hasIcon) return;

    int customizeIdx = -1;
    int renameOrSettingsIdx = -1;
    for (uint32_t i = 0; i < items.Size(); ++i) {
        std::wstring txt = ItemTextOf(items.GetAt(i));
        if (txt.empty()) continue;
        if (customizeIdx < 0 && StartsWithNoCase(txt, L"Customize")) {
            customizeIdx = static_cast<int>(i);
        } else if (renameOrSettingsIdx < 0 &&
                   (StartsWithNoCase(txt, L"Rename") || StartsWithNoCase(txt, L"Profile settings"))) {
            renameOrSettingsIdx = static_cast<int>(i);
        }
    }

    uint32_t insertIdx = items.Size();
    if (customizeIdx >= 0) {
        insertIdx = static_cast<uint32_t>(customizeIdx + 1);
    } else if (renameOrSettingsIdx >= 0) {
        insertIdx = static_cast<uint32_t>(renameOrSettingsIdx);
    } else if (items.Size() >= 2) {
        insertIdx = 2;
    }

    winrt::weak_ref<mux::XamlRoot> rootWeak = fallbackRoot ? winrt::make_weak(fallbackRoot) : nullptr;
    uint32_t nextIdx = insertIdx;

    if (!hasAdv) {
        muxc::MenuFlyoutItem item;
        item.Name(kMenuItemName);
        item.Text(kMenuItemText);

        item.Click([rootWeak](Inspectable const& sender, auto&&) {
            mux::XamlRoot xr = rootWeak.get();
            if (auto mi = sender.try_as<muxc::MenuFlyoutItem>()) {
                if (auto mxr = mi.XamlRoot()) xr = mxr;
            }
            POINT pt{};
            GetCursorPos(&pt);
            std::wstring prof = ProfileNameForMenu(xr);
            auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
            if (dq) {
                dq.TryEnqueue([xr, pt, prof]() {
                    ShowPopupAt(xr, pt, prof);
                });
            } else {
                ShowPopupAt(xr, pt, prof);
            }
        });

        try {
            if (nextIdx <= items.Size()) {
                items.InsertAt(nextIdx, item);
            } else {
                items.Append(item);
            }
            Log("advancedColors: added '%ls' at index %u", kMenuItemText, nextIdx);
            ++nextIdx;
        } catch (...) {}
    }

    if (profileEmojiOn && !hasIcon) {
        // "Change Profile Icon" right in the Edit Profile submenu, so the
        // picker is reachable without opening Settings. Placement is
        // captured from the item while the menu is still up, then the
        // picker opens deferred (after the menu closes).
        muxc::MenuFlyoutItem iconItem;
        iconItem.Name(kIconMenuItemName);
        iconItem.Text(L"Change Profile Icon");
        try {
            muxc::FontIcon fic;
            fic.Glyph(L"\uE8D2");
            fic.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons, Segoe MDL2 Assets"));
            iconItem.Icon(fic);
        } catch (...) {}

        iconItem.Click([rootWeak](Inspectable const& sender, auto&&) {
            mux::XamlRoot xr = rootWeak.get();
            double ix = 0.0, iy = 0.0;
            bool light = true;
            if (auto mi = sender.try_as<muxc::MenuFlyoutItem>()) {
                if (auto mxr = mi.XamlRoot()) xr = mxr;
                try {
                    auto origin = mi.TransformToVisual(nullptr).TransformPoint({0, 0});
                    ix = origin.X;
                    iy = origin.Y + mi.ActualHeight() + 6.0;
                    light = (mi.ActualTheme() == mux::ElementTheme::Light);
                } catch (...) {}
            }
            std::wstring prof = ProfileNameForMenu(xr);
            auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
            if (dq) {
                dq.TryEnqueue([xr, ix, iy, light, prof]() {
                    Engine_OpenProfileIconPicker(xr, ix, iy, light, prof);
                });
            } else {
                Engine_OpenProfileIconPicker(xr, ix, iy, light, prof);
            }
        });

        try {
            if (nextIdx <= items.Size()) {
                items.InsertAt(nextIdx, iconItem);
            } else {
                items.Append(iconItem);
            }
            Log("advancedColors: added 'Change Profile Icon' at index %u", nextIdx);
        } catch (...) {}
    }
}

void UpdateMenus() {
    if (!Engine_HasOpenMenu()) return;

    Engine_ForEachNode([](const NodeRef& node) {
        if (node.type != L"Microsoft.UI.Xaml.Controls.MenuFlyoutPresenter") return;

        auto presenter = ObjFromHandle<muxc::ItemsControl>(node.handle);
        if (!presenter) return;

        auto items = MenuItemsOf(presenter);
        if (!items) return;

        mux::XamlRoot xr = nullptr;
        try { xr = presenter.XamlRoot(); } catch (...) {}

        for (uint32_t i = 0; i < items.Size(); ++i) {
            if (auto sub = items.GetAt(i).try_as<muxc::MenuFlyoutSubItem>()) {
                std::wstring txt(sub.Text());
                if (StartsWithNoCase(txt, L"Edit Profile") || StartsWithNoCase(txt, L"Edit Space")) {
                    auto subItems = sub.Items();
                    if (subItems && subItems.Size() > 0) {
                        InsertAdvancedColorsInto(subItems, xr);
                    }
                }
            }
        }

        bool isProfileSubmenu = false;
        for (uint32_t i = 0; i < items.Size(); ++i) {
            std::wstring txt = ItemTextOf(items.GetAt(i));
            if (StartsWithNoCase(txt, L"Profile settings") || StartsWithNoCase(txt, L"Rename")) {
                isProfileSubmenu = true;
                break;
            }
        }
        if (isProfileSubmenu) {
            InsertAdvancedColorsInto(items, xr);
        }
    });
}

void CleanupMenuItems() {
    if (!Engine_HasOpenMenu()) return;
    Engine_ForEachNode([](const NodeRef& node) {
        if (node.type != L"Microsoft.UI.Xaml.Controls.MenuFlyoutPresenter") return;
        auto presenter = ObjFromHandle<muxc::ItemsControl>(node.handle);
        if (!presenter) return;
        auto items = MenuItemsOf(presenter);
        if (!items) return;
        RemoveOurItemFrom(items);
        for (uint32_t i = 0; i < items.Size(); ++i) {
            if (auto sub = items.GetAt(i).try_as<muxc::MenuFlyoutSubItem>()) {
                RemoveOurItemFrom(sub.Items());
            }
        }
    });
}

// ---- Top-Tab Chrome & New Tab Dia Logo Tinting -----------------------------

std::wstring NearestDiaLogoAssetName(const ProfileTheme& cfg, const ComputedPalette& pal) {
    double tmpL = cfg.lightness;
    Rgb primary = cfg.dots.empty() ? Rgb{pal.top.R, pal.top.G, pal.top.B} : ResolveDotRgb(cfg.dots[0], tmpL);
    double h = 0.0, s = 0.0, l = 0.0;
    RgbToHslDeg(primary, h, s, l);

    const wchar_t* themeName = L"neutral";
    bool isMonoDot = !cfg.dots.empty() && cfg.dots[0].type == kDotExplicitBlackWhite;
    if (!isMonoDot && s >= 0.14) {
        struct HueAnchor {
            double hue;
            const wchar_t* name;
        };
        static constexpr HueAnchor kAnchors[] = {
            {358.0, L"red"},
            {24.0,  L"orange"},
            {54.0,  L"yellow"},
            {135.0, L"green"},
            {205.0, L"blue"},
            {272.0, L"purple"},
            {326.0, L"pink"},
        };
        double bestDist = 999.0;
        for (const auto& a : kAnchors) {
            double d = std::abs(h - a.hue);
            if (d > 180.0) d = 360.0 - d;
            if (d < bestDist) {
                bestDist = d;
                themeName = a.name;
            }
        }
    }
    std::wstring fname(themeName);
    if (pal.isDark) fname += L"-dark";
    fname += L".png";
    return fname;
}

const std::vector<uint8_t>* LoadDiaBundleLogoTexture(const std::wstring& assetName, int size) {
    static thread_local std::map<std::wstring, std::vector<uint8_t>> s_cache;
    std::wstring cacheKey = assetName + L"#" + std::to_wstring(size);
    auto it = s_cache.find(cacheKey);
    if (it != s_cache.end()) {
        return it->second.empty() ? nullptr : &it->second;
    }

    std::vector<uint8_t> pixels;
    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        if (wchar_t* slash = wcsrchr(exePath, L'\\')) *slash = L'\0';
        std::wstring fullPath = std::wstring(exePath) + L"\\BoostBrowser_PowerUp.bundle\\" + assetName;
        winrt::com_ptr<IWICImagingFactory> fac;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(fac.put()))) && fac) {
            winrt::com_ptr<IWICBitmapDecoder> dec;
            if (SUCCEEDED(fac->CreateDecoderFromFilename(fullPath.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnLoad, dec.put())) && dec) {
                winrt::com_ptr<IWICBitmapFrameDecode> frame;
                winrt::com_ptr<IWICFormatConverter> conv;
                winrt::com_ptr<IWICBitmapScaler> scaler;
                if (SUCCEEDED(dec->GetFrame(0, frame.put())) && frame &&
                    SUCCEEDED(fac->CreateFormatConverter(conv.put())) && conv &&
                    SUCCEEDED(conv->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0,
                                               WICBitmapPaletteTypeCustom)) &&
                    SUCCEEDED(fac->CreateBitmapScaler(scaler.put())) && scaler &&
                    SUCCEEDED(scaler->Initialize(conv.get(), static_cast<UINT>(size), static_cast<UINT>(size),
                                                 WICBitmapInterpolationModeFant))) {
                    std::vector<uint8_t> tmp(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
                    if (SUCCEEDED(scaler->CopyPixels(nullptr, static_cast<UINT>(size * 4),
                                                     static_cast<UINT>(tmp.size()), tmp.data()))) {
                        pixels = std::move(tmp);
                        Log("advancedColors: loaded Dia logo texture '%ls' (%dx%d)", assetName.c_str(), size, size);
                    }
                }
            }
        }
    }
    auto [insIt, ok] = s_cache.emplace(cacheKey, std::move(pixels));
    return insIt->second.empty() ? nullptr : &insIt->second;
}

void ComputeLogoTintColors(const ProfileTheme& cfg,
                           const ComputedPalette& pal,
                           winrt::Windows::UI::Color& outDark,
                           winrt::Windows::UI::Color& outLight,
                           std::wstring& outAssetName,
                           uint64_t& outKey) {
    outAssetName = NearestDiaLogoAssetName(cfg, pal);
    double tmpL = cfg.lightness;
    Rgb primary = cfg.dots.empty() ? Rgb{pal.top.R, pal.top.G, pal.top.B} : ResolveDotRgb(cfg.dots[0], tmpL);
    double intensity = LayerIntensity(cfg.opacity);
    double h = 0, s = 0, l = 0;
    RgbToHslDeg(primary, h, s, l);
    Rgb vivid = HsbToRgbStruct(h, std::clamp(s * (0.30 + 0.70 * intensity), 0.0, 1.0), pal.isDark ? 0.88 : 0.60);
    if (pal.isDark) {
        outDark = BlendRgb(pal.top, ToColor(vivid), 0.55);
        outLight = BlendRgb(ToColor(vivid), {255, 255, 255, 255}, 0.45);
    } else {
        outDark = BlendRgb(ToColor(vivid), {255, 30, 34, 40}, 0.16);
        outLight = BlendRgb(pal.top, ToColor(vivid), 0.42);
    }
    uint64_t fnv = 14695981039346656037ULL;
    for (wchar_t ch : outAssetName) {
        fnv ^= static_cast<uint64_t>(ch);
        fnv *= 1099511628211ULL;
    }
    outKey = fnv;
}

void ApplyTintedBitmapToImage(SavedImageEntry& e,
                              const muxc::Image& img,
                              winrt::Windows::UI::Color logoDark,
                              winrt::Windows::UI::Color logoLight,
                              uint64_t logoKey) {
    if (!img || e.origBgra.empty() || e.width <= 0 || e.height <= 0) return;
    size_t expected = static_cast<size_t>(e.width) * static_cast<size_t>(e.height) * 4;
    if (e.origBgra.size() < expected) return;

    muxm_imaging::WriteableBitmap wb(e.width, e.height);
    auto buf = wb.PixelBuffer();
    uint8_t* dst = buf.data();
    if (!dst) return;

    const uint8_t* src = e.origBgra.data();
    int dR = static_cast<int>(logoLight.R) - static_cast<int>(logoDark.R);
    int dG = static_cast<int>(logoLight.G) - static_cast<int>(logoDark.G);
    int dB = static_cast<int>(logoLight.B) - static_cast<int>(logoDark.B);

    size_t pxCount = static_cast<size_t>(e.width) * static_cast<size_t>(e.height);
    for (size_t i = 0; i < pxCount; ++i) {
        size_t idx = i * 4;
        uint8_t b = src[idx + 0];
        uint8_t g = src[idx + 1];
        uint8_t r = src[idx + 2];
        uint8_t a = src[idx + 3];
        if (a == 0) {
            dst[idx + 0] = 0;
            dst[idx + 1] = 0;
            dst[idx + 2] = 0;
            dst[idx + 3] = 0;
            continue;
        }
        double invA = 255.0 / static_cast<double>(a);
        double ur = (std::min)(255.0, static_cast<double>(r) * invA);
        double ug = (std::min)(255.0, static_cast<double>(g) * invA);
        double ub = (std::min)(255.0, static_cast<double>(b) * invA);
        double lum = (0.2126 * ur + 0.7152 * ug + 0.0722 * ub) / 255.0;
        double u = std::clamp((lum - 0.16) / 0.72, 0.0, 1.0);

        int tr = static_cast<int>(std::lround(logoDark.R + dR * u));
        int tg = static_cast<int>(std::lround(logoDark.G + dG * u));
        int tb = static_cast<int>(std::lround(logoDark.B + dB * u));

        dst[idx + 0] = static_cast<uint8_t>(std::clamp((tb * static_cast<int>(a) + 127) / 255, 0, 255));
        dst[idx + 1] = static_cast<uint8_t>(std::clamp((tg * static_cast<int>(a) + 127) / 255, 0, 255));
        dst[idx + 2] = static_cast<uint8_t>(std::clamp((tr * static_cast<int>(a) + 127) / 255, 0, 255));
        dst[idx + 3] = a;
    }
    wb.Invalidate();
    try {
        img.Source(wb);
        e.appliedKey = logoKey;
    } catch (...) {}
}

muxm_imaging::WriteableBitmap CreateDiaCrescentBitmap(int size,
                                                         const std::wstring& assetName,
                                                         winrt::Windows::UI::Color logoDark,
                                                         winrt::Windows::UI::Color logoLight) {
    muxm_imaging::WriteableBitmap bmp(size, size);
    auto buf = bmp.PixelBuffer();
    uint8_t* dst = buf.data();
    if (!dst) return bmp;

    const std::vector<uint8_t>* bundleTex = LoadDiaBundleLogoTexture(assetName, size);

    // Exact proportions from Dia's LogoTexturedMask.hlsl
    constexpr double kRadius = 7.9426;
    constexpr double kVerticalRadius = 8.0497;
    constexpr double kIndenterRadius = 12.1569;
    constexpr double kIndenterOffset = 15.3948;
    constexpr double kBlend = 1.0259;
    constexpr double kFlatDepth = 0.52;
    constexpr double kDiameterToViewRatio = 76.0 / 84.0;

    double S = static_cast<double>(size);
    double pixelsPerUnit = S * kDiameterToViewRatio / (2.0 * kRadius);
    double depth = kFlatDepth * kRadius;

    auto smoothMax = [](double a, double b, double blend) -> double {
        double prog = std::clamp(0.5 + 0.5 * (a - b) / blend, 0.0, 1.0);
        return b + (a - b) * prog + blend * prog * (1.0 - prog);
    };

    for (int y = 0; y < size; ++y) {
        double v = (y + 0.5) / S - 0.5;
        double py = v * S / pixelsPerUnit;
        for (int x = 0; x < size; ++x) {
            double u = (x + 0.5) / S - 0.5;
            double px = u * S / pixelsPerUnit;

            double q = (px * px) / (kRadius * kRadius) + (py * py) / (kVerticalRadius * kVerticalRadius);
            double ellipseDist = (std::sqrt((std::max)(0.0, q)) - 1.0) * kRadius;
            double sdf = ellipseDist;
            if (q < 1.3) {
                double halfDepth = depth * std::sqrt((std::max)(0.0, 1.0 - q));
                double dy = py - kIndenterOffset;
                double rem = kIndenterRadius * kIndenterRadius - (px * px + dy * dy);
                double indHalf = (rem >= 0.0) ? std::sqrt(rem) : -std::sqrt(-rem);
                double cut = indHalf - halfDepth;
                sdf = smoothMax(ellipseDist, cut, kBlend);
            }

            double edgePx = sdf * pixelsPerUnit;
            double feather = std::clamp((1.4 - edgePx) / 5.6, 0.0, 1.0);
            double cov = feather * feather * (3.0 - 2.0 * feather);
            size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4;
            if (cov <= 0.002) {
                dst[idx + 0] = 0;
                dst[idx + 1] = 0;
                dst[idx + 2] = 0;
                dst[idx + 3] = 0;
                continue;
            }

            int r = 0, g = 0, b = 0;
            uint8_t texAlpha = 255;
            if (bundleTex && bundleTex->size() >= idx + 4) {
                b = (*bundleTex)[idx + 0];
                g = (*bundleTex)[idx + 1];
                r = (*bundleTex)[idx + 2];
                texAlpha = (*bundleTex)[idx + 3];
                // Subtle bottom edge shade matching kShadeOpacity = 0.05
                double edgeShade = (py > 0.0) ? (1.0 - 0.05 * std::clamp((py / kVerticalRadius), 0.0, 1.0)) : 1.0;
                r = static_cast<int>(std::lround(r * edgeShade));
                g = static_cast<int>(std::lround(g * edgeShade));
                b = static_cast<int>(std::lround(b * edgeShade));
            } else {
                double cloud = 0.5
                    + 0.22 * std::sin(u * 9.5 + v * 6.0 + 0.7)
                    + 0.16 * std::cos(u * 17.0 - v * 13.0 + 1.2)
                    + 0.12 * std::sin((u + v) * 24.0);
                double lightGrad = 0.55 - 0.35 * v - 0.25 * u;
                double mixT = std::clamp(0.35 * cloud + 0.65 * lightGrad, 0.0, 1.0);
                r = static_cast<int>(std::lround(logoDark.R + (logoLight.R - logoDark.R) * mixT));
                g = static_cast<int>(std::lround(logoDark.G + (logoLight.G - logoDark.G) * mixT));
                b = static_cast<int>(std::lround(logoDark.B + (logoLight.B - logoDark.B) * mixT));
            }

            uint8_t a = static_cast<uint8_t>(std::clamp(
                static_cast<int>(std::lround(cov * (texAlpha / 255.0) * 255.0)), 0, 255));
            dst[idx + 0] = static_cast<uint8_t>(std::clamp((b * a + 127) / 255, 0, 255));
            dst[idx + 1] = static_cast<uint8_t>(std::clamp((g * a + 127) / 255, 0, 255));
            dst[idx + 2] = static_cast<uint8_t>(std::clamp((r * a + 127) / 255, 0, 255));
            dst[idx + 3] = a;
        }
    }
    bmp.Invalidate();
    return bmp;
}

void TintNewTabDiaLogo(const mux::FrameworkElement& ntpRoot,
                       const ProfileTheme& cfg,
                       const ComputedPalette& pal) {
    if (!ntpRoot) return;
    t_savedImages.erase(
        std::remove_if(t_savedImages.begin(), t_savedImages.end(),
                       [](const SavedImageEntry& e) { return !e.img.get(); }),
        t_savedImages.end());
    t_savedShaderLogos.erase(
        std::remove_if(t_savedShaderLogos.begin(), t_savedShaderLogos.end(),
                       [](const SavedShaderLogoEntry& e) { return !e.shaderEl.get(); }),
        t_savedShaderLogos.end());

    winrt::Windows::UI::Color logoDark{}, logoLight{};
    std::wstring assetName;
    uint64_t logoKey = 0;
    ComputeLogoTintColors(cfg, pal, logoDark, logoLight, assetName, logoKey);

    static thread_local bool s_loggedNtp = false;
    bool logNtp = !s_loggedNtp;
    if (logNtp) {
        s_loggedNtp = true;
        Log("advancedColors: inspecting newTabPage (w=%.0f h=%.0f)", ntpRoot.ActualWidth(), ntpRoot.ActualHeight());
    }

    std::vector<mux::DependencyObject> stack{ntpRoot};
    int guard = 0;
    while (!stack.empty() && guard++ < 500) {
        auto cur = stack.back();
        stack.pop_back();
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            std::wstring nm, cls;
            try {
                nm = fe.Name().c_str();
                cls = winrt::get_class_name(cur).c_str();
            } catch (...) {}
            if (cur.try_as<muxc::Button>() || cur.try_as<muxc::RichEditBox>() ||
                cur.try_as<muxc::TextBox>() ||
                nm.find(L"Avatar") != std::wstring::npos ||
                nm.find(L"Wallpaper") != std::wstring::npos ||
                nm.find(L"Painting") != std::wstring::npos ||
                nm == L"diatweaksNtpLogoOverlay") {
                continue;
            }
            if (logNtp) {
                double lw = 0, lh = 0;
                try { lw = fe.ActualWidth(); lh = fe.ActualHeight(); } catch (...) {}
                if (lw >= 28.0 && lh >= 28.0 && lw <= 400.0 && lh <= 400.0) {
                    Log("advancedColors: ntp child name='%ls' type='%ls' %.0fx%.0f vis=%d op=%.2f",
                        nm.c_str(), cls.c_str(), lw, lh, static_cast<int>(fe.Visibility()), fe.Opacity());
                }
            }

            if (cls == L"NativeAppComponent.ShaderEffectControl") {
                double w = 0, h = 0;
                try { w = fe.ActualWidth(); h = fe.ActualHeight(); } catch (...) {}
                if (w >= 32.0 && w <= 260.0 && h >= 32.0 && h <= 260.0 &&
                    fe.Visibility() == mux::Visibility::Visible) {
                    SavedShaderLogoEntry* existing = nullptr;
                    for (auto& e : t_savedShaderLogos) {
                        if (e.shaderEl.get() == fe) {
                            existing = &e;
                            break;
                        }
                    }
                    if (!existing) {
                        try {
                            if (auto parent = muxm::VisualTreeHelper::GetParent(fe).try_as<muxc::Panel>()) {
                                muxc::Image ov;
                                ov.Name(L"diatweaksNtpLogoOverlay");
                                ov.Width(w);
                                ov.Height(h);
                                ov.HorizontalAlignment(fe.HorizontalAlignment());
                                ov.VerticalAlignment(fe.VerticalAlignment());
                                auto m = fe.Margin();
                                if (parent.try_as<muxc::StackPanel>()) {
                                    ov.Margin({m.Left, m.Top - h, m.Right, m.Bottom});
                                } else {
                                    ov.Margin(m);
                                }
                                ov.Stretch(muxm::Stretch::Uniform);
                                ov.IsHitTestVisible(false);
                                if (parent.try_as<muxc::Grid>()) {
                                    muxc::Grid::SetRow(ov, muxc::Grid::GetRow(fe));
                                    muxc::Grid::SetColumn(ov, muxc::Grid::GetColumn(fe));
                                    muxc::Grid::SetRowSpan(ov, muxc::Grid::GetRowSpan(fe));
                                    muxc::Grid::SetColumnSpan(ov, muxc::Grid::GetColumnSpan(fe));
                                }
                                ov.Source(CreateDiaCrescentBitmap(168, assetName, logoDark, logoLight));
                                parent.Children().Append(ov);
                                fe.Opacity(0.0);

                                SavedShaderLogoEntry entry;
                                entry.shaderEl = winrt::make_weak(fe);
                                entry.overlayImg = winrt::make_weak(ov);
                                entry.appliedKey = logoKey;
                                t_savedShaderLogos.push_back(std::move(entry));
                                Log("advancedColors: overlay Dia logo '%ls' on ShaderEffectControl (%.0fx%.0f)",
                                    assetName.c_str(), w, h);
                            }
                        } catch (...) {}
                    } else {
                        try {
                            if (fe.Opacity() > 0.05) fe.Opacity(0.0);
                            if (auto ov = existing->overlayImg.get(); ov && existing->appliedKey != logoKey) {
                                ov.Source(CreateDiaCrescentBitmap(168, assetName, logoDark, logoLight));
                                existing->appliedKey = logoKey;
                            }
                        } catch (...) {}
                    }
                    return;
                }
            }
            if (auto img = cur.try_as<muxc::Image>()) {
                double w = 0, h = 0, op = 0;
                bool vis = false;
                try {
                    w = img.ActualWidth();
                    h = img.ActualHeight();
                    vis = (img.Visibility() == mux::Visibility::Visible);
                    op = img.Opacity();
                } catch (...) {}
                if (vis && op > 0.1 && w >= 32.0 && w <= 280.0 && h >= 32.0 && h <= 280.0 &&
                    (w / h) >= 0.55 && (w / h) <= 1.8) {
                    SavedImageEntry* existing = nullptr;
                    for (auto& e : t_savedImages) {
                        if (e.img.get() == img) {
                            existing = &e;
                            break;
                        }
                    }
                    if (!existing) {
                        muxm::ImageSource curSrc{nullptr};
                        try { curSrc = img.Source(); } catch (...) {}
                        if (curSrc) {
                            SavedImageEntry ne;
                            ne.img = winrt::make_weak(img);
                            ne.saved = curSrc;
                            ne.capturePending = true;
                            t_savedImages.push_back(std::move(ne));

                            auto weakImg = winrt::make_weak(img);
                            auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
                            muxm_imaging::RenderTargetBitmap rtb;
                            try {
                                auto rOp = rtb.RenderAsync(img);
                                rOp.Completed([rtb, weakImg, dq](auto&&, winrt::Windows::Foundation::AsyncStatus st1) {
                                    auto finishClear = [weakImg]() {
                                        for (auto& e : t_savedImages) {
                                            if (e.img.get() == weakImg.get()) {
                                                e.capturePending = false;
                                                break;
                                            }
                                        }
                                    };
                                    auto runOnUi = [dq](auto&& fn) {
                                        if (dq) dq.TryEnqueue(std::forward<decltype(fn)>(fn));
                                        else fn();
                                    };
                                    if (st1 != winrt::Windows::Foundation::AsyncStatus::Completed) {
                                        Log("advancedColors: ntp logo RenderAsync status=%d", static_cast<int>(st1));
                                        runOnUi(finishClear);
                                        return;
                                    }
                                    runOnUi([rtb, weakImg, dq, finishClear, runOnUi]() {
                                        int pw = 0, ph = 0;
                                        try {
                                            pw = rtb.PixelWidth();
                                            ph = rtb.PixelHeight();
                                        } catch (...) {}
                                        if (pw <= 0 || ph <= 0) {
                                            Log("advancedColors: ntp logo empty RenderTargetBitmap %dx%d", pw, ph);
                                            finishClear();
                                            return;
                                        }
                                        try {
                                            auto pOp = rtb.GetPixelsAsync();
                                            pOp.Completed([pw, ph, weakImg, runOnUi, finishClear](
                                                              auto&& op2, winrt::Windows::Foundation::AsyncStatus st2) {
                                                if (st2 != winrt::Windows::Foundation::AsyncStatus::Completed) {
                                                    runOnUi(finishClear);
                                                    return;
                                                }
                                                runOnUi([pw, ph, weakImg, op2]() {
                                                    auto liveImg = weakImg.get();
                                                    SavedImageEntry* target = nullptr;
                                                    for (auto& e : t_savedImages) {
                                                        if (e.img.get() == liveImg) {
                                                            target = &e;
                                                            break;
                                                        }
                                                    }
                                                    if (!target) return;
                                                    target->capturePending = false;
                                                    if (!liveImg) return;
                                                    try {
                                                        auto buf = op2.GetResults();
                                                        uint32_t len = buf ? buf.Length() : 0;
                                                        size_t need = static_cast<size_t>(pw) * static_cast<size_t>(ph) * 4;
                                                        const uint8_t* raw = buf ? buf.data() : nullptr;
                                                        if (!raw || len < need) return;
                                                        bool anyAlpha = false;
                                                        for (size_t k = 3; k < need; k += 4) {
                                                            if (raw[k] > 8) { anyAlpha = true; break; }
                                                        }
                                                        if (!anyAlpha) {
                                                            Log("advancedColors: ntp logo captured %dx%d with 0 alpha pixels", pw, ph);
                                                            return;
                                                        }
                                                        target->width = pw;
                                                        target->height = ph;
                                                        target->origBgra.assign(raw, raw + need);
                                                        Log("advancedColors: ntp logo captured %dx%d (%zu bytes)", pw, ph, need);
                                                        if (!g_enabled.load()) return;
                                                        std::wstring imgProf;
                                                        try {
                                                            if (auto ixr = liveImg.XamlRoot()) {
                                                                if (auto ic = ixr.Content()) {
                                                                    imgProf = Engine_ProfileNameForRoot(ic);
                                                                }
                                                            }
                                                        } catch (...) {}
                                                        if (imgProf.empty()) imgProf = Engine_ActiveProfileName();
                                                        ProfileTheme curCfg = GetProfileTheme(imgProf);
                                                        if (!curCfg.active || !curCfg.hasCustomColor) return;
                                                        ComputedPalette curPal = ComputePalette(curCfg);
                                                        winrt::Windows::UI::Color d{}, l{};
                                                        std::wstring dummyAsset;
                                                        uint64_t k2 = 0;
                                                        ComputeLogoTintColors(curCfg, curPal, d, l, dummyAsset, k2);
                                                        ApplyTintedBitmapToImage(*target, liveImg, d, l, k2);
                                                    } catch (...) {}
                                                });
                                            });
                                        } catch (...) {
                                            finishClear();
                                        }
                                    });
                                });
                            } catch (...) {
                                t_savedImages.back().capturePending = false;
                            }
                        }
                    } else if (!existing->capturePending && !existing->origBgra.empty()) {
                        if (existing->appliedKey != logoKey) {
                            ApplyTintedBitmapToImage(*existing, img, logoDark, logoLight, logoKey);
                        }
                    }
                    return;
                }
            } else if (auto sh = cur.try_as<muxsh::Shape>()) {
                double w = 0, h = 0;
                try { w = sh.ActualWidth(); h = sh.ActualHeight(); } catch (...) {}
                if ((nm == L"newTabPageDiaIcon" || nm == L"DiaLogo" ||
                     (w >= 36.0 && w <= 240.0 && h >= 36.0 && h <= 240.0 && (w / h) >= 0.55 && (w / h) <= 1.8)) &&
                    BrushHasVisibleOpaqueOrSemi(sh.Fill())) {
                    auto shBrush = muxm::SolidColorBrush(logoLight);
                    ApplyElementBrush(sh, shBrush, logoKey, false);
                    return;
                }
            }
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 500; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void PaintTopTabStripSubtree(const mux::DependencyObject& root,
                             const muxm::Brush& stripBrush,
                             uint64_t stripKey,
                             const muxm::Brush& activeTabBrush,
                             uint64_t activeTabKey,
                             bool paintActiveTab,
                             bool paintStripBg = true) {
    if (!root) return;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    while (!stack.empty() && guard++ < 400) {
        auto cur = stack.back();
        stack.pop_back();
        std::wstring nm;
        double w = 0, h = 0;
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            try {
                nm = fe.Name().c_str();
                w = fe.ActualWidth();
                h = fe.ActualHeight();
            } catch (...) {}
            if (nm == L"SpaceSwitcherButton" || nm == L"AssistantBar" ||
                cur.try_as<muxc::Button>() || cur.try_as<muxc::RichEditBox>() ||
                cur.try_as<muxc::TextBox>()) {
                continue;
            }
            if (cur.try_as<muxc::UserControl>()) {
                if (paintActiveTab) {
                    std::vector<mux::DependencyObject> tstack{cur};
                    int tguard = 0;
                    while (!tstack.empty() && tguard++ < 120) {
                        auto tc = tstack.back();
                        tstack.pop_back();
                        if (tc.try_as<muxc::Button>()) continue;
                        if (auto tfe = tc.try_as<mux::FrameworkElement>()) {
                            double tw = 0, th = 0;
                            try { tw = tfe.ActualWidth(); th = tfe.ActualHeight(); } catch (...) {}
                            auto bg = GetBg(tc);
                            if (tw >= 32.0 && th >= 20.0 && th <= 58.0 && BrushHasStrongAlpha(bg)) {
                                ApplyElementBrush(tc, activeTabBrush, activeTabKey, false);
                            }
                        }
                        try {
                            int tn = muxm::VisualTreeHelper::GetChildrenCount(tc);
                            for (int ti = tn - 1; ti >= 0 && tstack.size() < 120; --ti) {
                                tstack.push_back(muxm::VisualTreeHelper::GetChild(tc, ti));
                            }
                        } catch (...) {}
                    }
                } else {
                    RestoreSubtreeBrushes(cur);
                }
                continue;
            }
        }

        if (paintStripBg && w >= 80.0 && h > 0.0 && h <= 115.0) {
            auto curBg = GetBg(cur);
            if (BrushHasVisibleOpaqueOrSemi(curBg)) {
                ApplyElementBrush(cur, stripBrush, stripKey, false);
            }
        }

        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 400; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void PaintToolbarChromeSubtree(const mux::FrameworkElement& hostFe,
                               const muxm::Brush& barBrush,
                               uint64_t barKey,
                               bool includeParent) {
    if (!hostFe) return;
    double hostW = 0.0;
    try { hostW = hostFe.ActualWidth(); } catch (...) {}
    double minW = (std::max)(150.0, hostW - 48.0);

    if (includeParent) {
        try {
            if (auto parent = muxm::VisualTreeHelper::GetParent(hostFe)) {
                if (auto pfe = parent.try_as<mux::FrameworkElement>()) {
                    double pw = pfe.ActualWidth();
                    double ph = pfe.ActualHeight();
                    if (pw >= minW && ph >= 24.0 && ph <= 72.0 &&
                        BrushHasVisibleOpaqueOrSemi(GetBg(parent))) {
                        ApplyElementBrush(parent, barBrush, barKey, false);
                    }
                }
            }
        } catch (...) {}
    }

    std::vector<mux::DependencyObject> stack{hostFe};
    int guard = 0;
    while (!stack.empty() && guard++ < 250) {
        auto cur = stack.back();
        stack.pop_back();
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            std::wstring nm;
            double w = 0, h = 0;
            try {
                nm = fe.Name().c_str();
                w = fe.ActualWidth();
                h = fe.ActualHeight();
            } catch (...) {}
            if (nm == L"AssistantBar" || nm == L"PinnedExtensionsHost" ||
                nm == L"DownloadsHost" || nm == L"ChatButtonHost" ||
                cur.try_as<muxc::Button>() || cur.try_as<muxc::RichEditBox>() ||
                cur.try_as<muxc::TextBox>()) {
                continue;
            }
            if (w >= minW && h >= 20.0 && h <= 72.0 &&
                BrushHasVisibleOpaqueOrSemi(GetBg(cur))) {
                ApplyElementBrush(cur, barBrush, barKey, false);
            }
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 250; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void PaintWindowShellChrome(const mux::UIElement& rootEl,
                            const mux::DependencyObject& ownedBgPanel,
                            const muxm::Brush& fullWinBrush,
                            uint64_t fullWinKey,
                            const muxm::Brush& stripBrush,
                            uint64_t stripKey,
                            const muxm::Brush& borderBrush,
                            uint64_t borderKey,
                            bool sidebarOpen,
                            bool materialOn) {
    if (!rootEl) return;
    double rootW = 0.0, rootH = 0.0;
    try {
        if (auto rfe = rootEl.try_as<mux::FrameworkElement>()) {
            rootW = rfe.ActualWidth();
            rootH = rfe.ActualHeight();
        }
    } catch (...) {}
    if (rootW < 250.0) rootW = 800.0;
    if (rootH < 200.0) rootH = 600.0;

    static thread_local bool s_loggedShell = false;
    bool logShell = !s_loggedShell;
    if (logShell) {
        s_loggedShell = true;
        Log("advancedColors: shell dump root=%.0fx%.0f sidebarOpen=%d matOn=%d", rootW, rootH, sidebarOpen ? 1 : 0, materialOn ? 1 : 0);
    }

    std::vector<mux::DependencyObject> stack{rootEl};
    int guard = 0;
    while (!stack.empty() && guard++ < 500) {
        auto cur = stack.back();
        stack.pop_back();
        std::wstring nm;
        double w = 0.0, h = 0.0;
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            try {
                nm = fe.Name().c_str();
                w = fe.ActualWidth();
                h = fe.ActualHeight();
            } catch (...) {}
            if (nm == L"ContentGroup" || nm == L"SidebarBorder" ||
                nm == L"SidebarFloatingSurface" || nm == L"SidebarFloatingTint" ||
                nm == L"SidebarPresenter" || nm == L"NavigationChromeHost" ||
                nm == L"NavigationBarHost" || nm == L"NavigationBarContent" ||
                nm == L"SpaceSwitcherButton" || nm == L"TabStripContentHost" ||
                nm == L"DynamicPopoverRoot" || nm == L"VariantHost" ||
                nm == L"AssistantBar" || nm == L"MenuFlyoutPresenter" ||
                cur.try_as<muxc::Button>() || cur.try_as<muxc::RichEditBox>() ||
                cur.try_as<muxc::TextBox>()) {
                continue;
            }
        }

        auto curBg = GetBg(cur);
        auto curBb = GetBorderBrush(cur);
        if (logShell && w >= 200.0 && (curBg || curBb)) {
            std::wstring bgCls = curBg ? std::wstring(winrt::get_class_name(curBg)) : L"";
            std::wstring bbCls = curBb ? std::wstring(winrt::get_class_name(curBb)) : L"";
            Log("advancedColors: shell node name='%ls' type='%ls' %.0fx%.0f bg='%ls' bb='%ls'",
                nm.c_str(), std::wstring(winrt::get_class_name(cur)).c_str(), w, h,
                bgCls.c_str(), bbCls.c_str());
        }

        if (w >= 250.0) {
            if (BrushHasVisibleOpaqueOrSemi(curBg)) {
                if (h >= rootH * 0.65 && h >= 200.0) {
                    if (!(materialOn && cur == ownedBgPanel)) {
                        ApplyElementBrush(cur, fullWinBrush, fullWinKey, false);
                    }
                } else if (!sidebarOpen && h > 0.0 && h <= 115.0) {
                    ApplyElementBrush(cur, stripBrush, stripKey, false);
                }
            }
            if (BrushHasVisibleOpaqueOrSemi(curBb) && h >= rootH * 0.65 && h >= 200.0) {
                ApplyElementBorderBrush(cur, borderBrush, borderKey);
            }
        }

        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 500; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void FindVisibleNewTabPages(const mux::DependencyObject& root,
                            std::vector<mux::FrameworkElement>& out) {
    if (!root) return;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    while (!stack.empty() && guard++ < 500) {
        auto cur = stack.back();
        stack.pop_back();
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            try {
                if (std::wstring(muxa::AutomationProperties::GetName(fe)) == L"newTabPage") {
                    if (fe.Visibility() == mux::Visibility::Visible && fe.ActualWidth() > 1.0) {
                        out.push_back(fe);
                    }
                    continue;
                }
            } catch (...) {}
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 500; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

}  // namespace

void SetEnabled(bool enabled) {
    bool prev = g_enabled.exchange(enabled);
    if (prev && !enabled) {
        if (t_popup.popup && t_popup.popup.IsOpen()) {
            try { t_popup.popup.IsOpen(false); } catch (...) {}
        }
        CleanupMenuItems();
        RestoreAllBrushes();
        if (Engine_GlobalThemeMode() == 0) {
            RestoreAllThemes();
        }
    }
}

bool Enabled() {
    return g_enabled.load();
}

void LoadConfig(const std::wstring& configPath) {
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_configPath = configPath;
    g_profiles.clear();
}

static std::atomic<int> g_diagMode{-999};
static std::atomic<int> g_diagCountdown{0};
static void LogTopBarThemeDiagnostics(int activeMode, bool forceNow);
static void SyncVisibleTopBarForNativeTheme(int globalMode, bool allowOverride);

void Tick() {
    if (g_diagCountdown.load() > 0) {
        LogTopBarThemeDiagnostics(g_diagMode.load(), false);
    }
    int globalMode = Engine_GlobalThemeMode();
    if (globalMode == 1 || globalMode == 2) {
        bool hasCustom = g_enabled.load() &&
                         GetProfileTheme(Engine_ActiveProfileName()).hasCustomColor;
        if (!hasCustom) {
            SyncVisibleTopBarForNativeTheme(globalMode, true);
        }
    }
    if (!g_enabled.load()) return;
    UpdateMenus();
}

bool GetActiveTintColor(winrt::Windows::UI::Color& out) {
    if (!g_enabled.load()) return false;
    ProfileTheme cfg = GetProfileTheme(Engine_ActiveProfileName());
    if (!cfg.active || !cfg.hasCustomColor) return false;
    ComputedPalette pal = ComputePalette(cfg);
    out = pal.top;
    return true;
}

int GetActiveThemeMode() {
    if (!g_enabled.load()) return 0;
    return GetThemeModeForConfig(GetProfileTheme(Engine_ActiveProfileName()));
}

// ---- Web content theme (CDP) -------------------------------------------------
// Chromium pages (Dia chat/NTP/internal pages and web tabs) pick their
// scheme from prefers-color-scheme, which follows the OS — setting the
// WinUI Application theme does not reach the renderer. Mirror the explicit
// Light/Dark choice (and Auto+custom-color polarity) into every page target
// with Emulation.setEmulatedMedia, exactly as a system theme change would.
// Best effort: without a DevTools port (Dia not launched with
// --remote-debugging-port) ListTargets fails and this is a no-op.
void WebThemeWorker() {
    constexpr int kDevToolsPort = 9222;
    bool hadAnySessions = false;
    bool portMissing = false;
    while (true) {
        int mode = (g_enabled.load() || Engine_GlobalThemeMode() != 0) ? g_webThemeMode.load() : 0;
        if (mode != 0 || hadAnySessions) {
            std::vector<Cdp::Target> targets;
            if (Cdp::ListTargets(kDevToolsPort, targets)) {
                portMissing = false;
                std::vector<std::wstring> liveIds;
                bool anyLive = false;
                for (const auto& t : targets) {
                    if (t.type != L"page" || t.id.empty()) continue;
                    liveIds.push_back(t.id);
                    anyLive = true;
                    // Pinned sessions keep the override alive; one-shot sends
                    // would be cleared when their connection closes.
                    Cdp::SetEmulatedColorSchemePinned(kDevToolsPort, t.id, mode);
                }
                Cdp::ReleaseStalePinnedSessions(liveIds);
                hadAnySessions = (mode != 0) && anyLive;
            } else {
                portMissing = true;
            }
        }
        Sleep(portMissing ? 3000 : 700);
    }
}

void EnsureWebThemeWorker() {
    static std::once_flag s_started;
    std::call_once(s_started, []() { std::thread(WebThemeWorker).detach(); });
}

void OpenForProfile(mux::FrameworkElement const& anchor, const std::wstring& profileName) {
    if (!g_enabled.load() || !anchor) return;
    mux::XamlRoot xr = nullptr;
    try { xr = anchor.XamlRoot(); } catch (...) {}
    if (!xr) return;

    POINT pt{};
    GetCursorPos(&pt);
    try {
        double scale = xr.RasterizationScale();
        if (scale <= 0.0) scale = 1.0;
        HWND hwnd = nullptr;
        if (auto env = xr.ContentIslandEnvironment()) {
            hwnd = reinterpret_cast<HWND>(env.AppWindowId().Value);
        }
        if (hwnd && IsWindow(hwnd)) {
            auto origin = anchor.TransformToVisual(nullptr).TransformPoint({0, 0});
            POINT clientPt{
                static_cast<LONG>(std::lround((origin.X + anchor.ActualWidth() + 6.0) * scale)),
                static_cast<LONG>(std::lround(origin.Y * scale))
            };
            ClientToScreen(hwnd, &clientPt);
            pt = clientPt;
        }
    } catch (...) {}

    ShowPopupAt(xr, pt, profileName);
}

void ResetProfileColorOnly(const std::wstring& profileName) {
    ProfileTheme cfg = GetProfileTheme(profileName);
    if (cfg.active && cfg.hasCustomColor) {
        cfg.hasCustomColor = false;
        cfg.dots.clear();
        cfg.texture = 0.0;
        cfg.textureType = 0;
        cfg.harmony = kHarmonyFloating;
        if (cfg.themeMode == 0) cfg.active = false;
        SaveProfileTheme(profileName, cfg, true);
        if (t_popup.popup && t_popup.popup.IsOpen() && t_popup.profileName == profileName) {
            SyncPopupControls();
        }
        Engine_OnAdvancedColorsChanged();
    }
}

void ResetProfile(const std::wstring& profileName) {
    ProfileTheme reset{};
    SaveProfileTheme(profileName, reset, true);
    if (t_popup.popup && t_popup.popup.IsOpen() && t_popup.profileName == profileName) {
        SyncPopupControls();
    }
    Engine_OnAdvancedColorsChanged();
}

bool GetProfileSummary(const std::wstring& profileName,
                       bool& outActive,
                       bool& outHasColor,
                       int& outThemeMode,
                       winrt::Windows::UI::Color& outPreviewColor) {
    ProfileTheme cfg = GetProfileTheme(profileName);
    outActive = cfg.active;
    outHasColor = cfg.hasCustomColor;
    outThemeMode = GetActiveThemeMode();
    ComputedPalette pal = ComputePalette(cfg);
    outPreviewColor = pal.top;
    return true;
}

// Representative opaque color of a brush: solid color, or a gradient's
// middle stop (Dia's adaptive bars are often gradients).
bool BrushRepresentativeColor(const muxm::Brush& b, winrt::Windows::UI::Color& out) {
    if (!b) return false;
    try {
        if (auto sb = b.try_as<muxm::SolidColorBrush>()) {
            out = sb.Color();
            return out.A > 8;
        }
        if (auto gb = b.try_as<muxm::GradientBrush>()) {
            auto stops = gb.GradientStops();
            if (stops.Size() == 0) return false;
            out = stops.GetAt(stops.Size() / 2).Color();
            return out.A > 8;
        }
    } catch (...) {}
    return false;
}

// Dia's own brush for an element we may have painted: while the current
// brush is ours (== applied), the saved original is Dia's; otherwise the
// current brush is Dia's fresh (per-website adaptive) paint.
muxm::Brush DiaOwnBrushFor(const mux::DependencyObject& el) {
    auto cur = GetBg(el);
    for (auto& e : t_savedBrushes) {
        if (!e.isBorder && e.el.get() == el) {
            if (cur == e.applied && e.saved) return e.saved;
            break;
        }
    }
    return cur;
}

// Light/dark variant of Dia's adaptive bar color: hue preserved (per-site
// adaptation survives), lightness moved to the target polarity. Fixed
// point: a color already at the target lightness is returned unchanged,
// so sampling our own paint can never drift the color tick over tick.
winrt::Windows::UI::Color BarVariantColor(winrt::Windows::UI::Color src, bool dark,
                                          double targetLightness) {
    double h = 0, s = 0, l = 0;
    RgbToHslDeg(Rgb{src.R, src.G, src.B}, h, s, l);
    if (std::abs(l - targetLightness) < 0.05) return src;
    double ns = dark ? std::clamp(s * 0.85, 0.0, 0.55) : std::clamp(s * 0.45, 0.0, 0.50);
    Rgb out = HslToRgbStruct(h / 360.0, ns, targetLightness);
    uint8_t a = src.A > 0x80 ? src.A : static_cast<uint8_t>(0xF0);
    return ToColor(out, a);
}

static std::wstring FormatBrushBrief(const muxm::Brush& b) {
    if (!b) return L"null";
    try {
        if (auto sb = b.try_as<muxm::SolidColorBrush>()) {
            auto c = sb.Color();
            double op = sb.Opacity();
            wchar_t buf[96]{};
            swprintf_s(buf, L"Solid(%u,%u,%u,%u op=%.2f)", c.A, c.R, c.G, c.B, op);
            return buf;
        }
        if (auto gb = b.try_as<muxm::GradientBrush>()) {
            auto stops = gb.GradientStops();
            std::wstring out = L"Grad(";
            for (uint32_t i = 0; i < stops.Size() && i < 4; ++i) {
                auto c = stops.GetAt(i).Color();
                wchar_t buf[64]{};
                swprintf_s(buf, L"%s%u,%u,%u,%u", i ? L"|" : L"", c.A, c.R, c.G, c.B);
                out += buf;
            }
            out += L")";
            return out;
        }
        return std::wstring(winrt::get_class_name(b));
    } catch (...) {}
    return L"err";
}

static void LogElemBrief(const char* tag, const mux::DependencyObject& d, int depth) {
    if (!d) return;
    std::wstring nm, cls, bg = L"-", fg = L"-", fill = L"-", txt;
    int req = -1, act = -1, vis = -1;
    double op = -1, w = -1, h = -1;
    try { cls = winrt::get_class_name(d); } catch (...) {}
    if (auto fe = d.try_as<mux::FrameworkElement>()) {
        try { nm = fe.Name().c_str(); } catch (...) {}
        try { req = static_cast<int>(fe.RequestedTheme()); } catch (...) {}
        try { act = static_cast<int>(fe.ActualTheme()); } catch (...) {}
        try { vis = static_cast<int>(fe.Visibility()); } catch (...) {}
        try { op = fe.Opacity(); } catch (...) {}
        try { w = fe.ActualWidth(); h = fe.ActualHeight(); } catch (...) {}
    }
    try { bg = FormatBrushBrief(GetBg(d)); } catch (...) {}
    try {
        if (auto c = d.try_as<muxc::Control>()) fg = FormatBrushBrief(c.Foreground());
        else if (auto tb = d.try_as<muxc::TextBlock>()) {
            fg = FormatBrushBrief(tb.Foreground());
            txt = tb.Text().c_str();
            if (txt.size() > 24) txt.resize(24);
        } else if (auto fi = d.try_as<muxc::FontIcon>()) {
            fg = FormatBrushBrief(fi.Foreground());
        } else if (auto ie = d.try_as<muxc::IconElement>()) {
            fg = FormatBrushBrief(ie.Foreground());
        }
    } catch (...) {}
    try {
        if (auto sh = d.try_as<winrt::Microsoft::UI::Xaml::Shapes::Shape>()) {
            fill = FormatBrushBrief(sh.Fill());
        }
    } catch (...) {}
    Log("themeDiag[%s%*s] name='%ls' cls='%ls' req=%d act=%d vis=%d op=%.2f %.0fx%.0f bg=%ls fg=%ls fill=%ls txt='%ls'",
        tag, depth * 2, "", nm.c_str(), cls.c_str(), req, act, vis, op, w, h,
        bg.c_str(), fg.c_str(), fill.c_str(), txt.c_str());
}

static void LogTopBarThemeDiagnostics(int activeMode, bool forceNow) {
    if (!forceNow) {
        int prev = g_diagMode.load();
        if (activeMode != prev) {
            g_diagMode.store(activeMode);
            g_diagCountdown.store(10);
            return;
        }
        int left = g_diagCountdown.load();
        if (left <= 0) return;
        if (g_diagCountdown.fetch_sub(1) != 1) return;
    }

    int appReq = -1;
    try {
        if (auto app = mux::Application::Current()) {
            appReq = static_cast<int>(app.RequestedTheme());
            Log("themeDiag: mode=%d forcedOs=%d realSysDark=%d appReq=%d",
                activeMode, g_forcedOsTheme.load(), SystemPrefersDark() ? 1 : 0, appReq);
            auto res = app.Resources();
            for (const wchar_t* rk : {L"NavigationBarBackgroundBrush",
                                      L"CaptionButtonForegroundBrush",
                                      L"TextFillColorPrimaryBrush",
                                      L"SolidBackgroundFillColorTertiaryBrush"}) {
                try {
                    auto key = winrt::box_value(rk);
                    if (res.HasKey(key)) {
                        auto val = res.Lookup(key);
                        if (auto br = val.try_as<muxm::Brush>()) {
                            Log("themeDiag: res[%ls] = %ls", rk, FormatBrushBrief(br).c_str());
                        } else {
                            Log("themeDiag: res[%ls] cls=%ls", rk,
                                std::wstring(winrt::get_class_name(val)).c_str());
                        }
                    }
                } catch (...) {}
            }
        }
    } catch (...) {}

    const wchar_t* seeds[] = {L"NavigationChromeHost", L"NavigationBarHost",
                              L"NavigationBarContent", L"SidebarToggleButton",
                              L"BackButton", L"ForwardButton", L"ReloadButton",
                              L"SpaceSwitcherButton", L"WindowDragHeader",
                              L"OverflowButton", L"SidebarBorder",
                              L"SidebarFloatingSurface", L"SidebarFloatingTint",
                              L"MinimizeButton", L"MaximizeButton", L"CloseButton",
                              L"BackgroundSurface"};
    for (const wchar_t* seed : seeds) {
        auto nodes = Engine_FindNodes(seed);
        if (nodes.empty()) continue;
        // Log up to 2 instances of each seed (avoid spamming)
        size_t limit = (std::min)(nodes.size(), static_cast<size_t>(2));
        for (size_t i = 0; i < limit; ++i) {
            auto dep = ObjFromHandle<mux::DependencyObject>(nodes[i]);
            if (!dep) continue;
            LogElemBrief("seed", dep, 0);
            try {
                if (auto p = muxm::VisualTreeHelper::GetParent(dep)) {
                    LogElemBrief("par", p, 1);
                }
            } catch (...) {}
            // Walk up to 2 levels of children for SpaceSwitcherButton / NavigationBarContent / MinimizeButton
            std::wstring sname(seed);
            if (sname == L"SpaceSwitcherButton" || sname == L"SidebarToggleButton" ||
                sname == L"BackButton" || sname == L"MinimizeButton" ||
                sname == L"CloseButton" || sname == L"NavigationChromeHost") {
                const int maxDepth = (sname == L"SpaceSwitcherButton") ? 12 : 4;
                std::function<void(const mux::DependencyObject&, int)> walk =
                    [&](const mux::DependencyObject& node, int d) {
                        if (d > maxDepth) return;
                        try {
                            int n = muxm::VisualTreeHelper::GetChildrenCount(node);
                            for (int c = 0; c < n && c < 12; ++c) {
                                auto ch = muxm::VisualTreeHelper::GetChild(node, c);
                                LogElemBrief("ch", ch, d);
                                walk(ch, d + 1);
                            }
                        } catch (...) {}
                    };
                walk(dep, 1);
            }
        }
    }
}

// Returns true if `dep` and all of its visual ancestors are visible with
// non-zero opacity and `dep` has non-zero width. Dia keeps multiple hidden
// NavigationBarContent instances (one per open tab), so picking the first
// node returned by Engine_FindNodes reads a background tab instead of the
// visible bar.
static bool IsVisibleToRoot(const mux::DependencyObject& dep) {
    if (!dep) return false;
    try {
        if (auto fe = dep.try_as<mux::FrameworkElement>()) {
            if (fe.ActualWidth() < 40.0 || fe.ActualHeight() < 10.0) return false;
        }
        mux::DependencyObject cur = dep;
        for (int depth = 0; depth < 64 && cur; ++depth) {
            if (auto u = cur.try_as<mux::UIElement>()) {
                if (u.Visibility() != mux::Visibility::Visible) return false;
                if (u.Opacity() < 0.05) return false;
            }
            cur = muxm::VisualTreeHelper::GetParent(cur);
        }
        return true;
    } catch (...) {}
    return false;
}

static bool TryBrushColor(const muxm::Brush& bg, winrt::Windows::UI::Color& out) {
    if (!bg) return false;
    try {
        if (auto sb = bg.try_as<muxm::SolidColorBrush>()) {
            out = sb.Color();
            out.A = static_cast<uint8_t>(std::clamp(std::lround(out.A * sb.Opacity()), 0L, 255L));
            return true;
        }
        if (auto gb = bg.try_as<muxm::GradientBrush>()) {
            auto stops = gb.GradientStops();
            if (stops.Size() > 0) {
                out = stops.GetAt(stops.Size() / 2).Color();
                return true;
            }
        }
    } catch (...) {}
    return false;
}

struct NativeBarOverride {
    winrt::weak_ref<mux::DependencyObject> el;
    muxm::Brush saved{nullptr};
    muxm::Brush applied{nullptr};
    bool isBg = false;
    InkPropKind inkKind = InkPropKind::CtrlFg;
};
static thread_local std::vector<NativeBarOverride> t_nativeBarOverrides;

static void RestoreNativeBarOverrides() {
    for (int i = static_cast<int>(t_nativeBarOverrides.size()) - 1; i >= 0; --i) {
        auto& e = t_nativeBarOverrides[static_cast<size_t>(i)];
        if (auto el = e.el.get()) {
            try {
                if (e.isBg) {
                    if (GetBg(el) == e.applied) SetBg(el, e.saved);
                } else {
                    if (GetInkProp(el, e.inkKind) == e.applied) ApplyInkProp(el, e.inkKind, e.saved);
                }
            } catch (...) {}
        }
    }
    t_nativeBarOverrides.clear();
}

static void SetNativeBarBg(const mux::DependencyObject& el, const muxm::Brush& brush) {
    if (!el || !brush) return;
    auto cur = GetBg(el);
    for (auto& e : t_nativeBarOverrides) {
        if (e.isBg && e.el.get() == el) {
            if (cur != e.applied) e.saved = cur;
            e.applied = brush;
            if (cur != brush) SetBg(el, brush);
            return;
        }
    }
    NativeBarOverride entry;
    entry.el = winrt::make_weak(el);
    entry.saved = cur;
    entry.applied = brush;
    entry.isBg = true;
    t_nativeBarOverrides.push_back(std::move(entry));
    SetBg(el, brush);
}

static void SetNativeBarInk(const mux::DependencyObject& el, InkPropKind kind,
                            const muxm::Brush& brush) {
    if (!el || !brush) return;
    auto cur = GetInkProp(el, kind);
    for (auto& e : t_nativeBarOverrides) {
        if (!e.isBg && e.inkKind == kind && e.el.get() == el) {
            if (cur != e.applied) e.saved = cur;
            e.applied = brush;
            if (cur != brush) ApplyInkProp(el, kind, brush);
            return;
        }
    }
    NativeBarOverride entry;
    entry.el = winrt::make_weak(el);
    entry.saved = cur;
    entry.applied = brush;
    entry.isBg = false;
    entry.inkKind = kind;
    t_nativeBarOverrides.push_back(std::move(entry));
    ApplyInkProp(el, kind, brush);
}

static bool IsBarColorDark(winrt::Windows::UI::Color c, int modeHint) {
    double a = c.A / 255.0;
    double base = (modeHint == 2) ? 32.0 : 245.0;
    double r = c.R * a + base * (1.0 - a);
    double g = c.G * a + base * (1.0 - a);
    double b = c.B * a + base * (1.0 - a);
    double lum = RelativeLuminance(Rgb{static_cast<uint8_t>(r),
                                       static_cast<uint8_t>(g),
                                       static_cast<uint8_t>(b)});
    return lum < 0.45;
}

static void ApplyCaptionControlsTheme(mux::ElementTheme want);
static void RestoreCaptionControlsTheme();

// Finds the currently visible top bar surface (the Grid wrapping
// NavigationBarContent), fixes stale Light/Dark New Tab bar paint and stale
// SpaceSwitcher "Personal" title foreground using Dia's own native colors,
// and keeps Minimize/Maximize/Close matched to the visible bar surface.
static bool TryGetTopBarSurfaceIsDark(bool& outIsDark) {
    mux::DependencyObject fallbackBgEl{nullptr};
    winrt::Windows::UI::Color fallbackColor{};
    for (auto h : Engine_FindNodes(L"NavigationBarContent")) {
        auto dep = ObjFromHandle<mux::DependencyObject>(h);
        if (!dep) continue;
        bool vis = IsVisibleToRoot(dep);
        try {
            mux::DependencyObject cur = dep;
            for (int depth = 0; depth < 3 && cur; ++depth) {
                winrt::Windows::UI::Color c{};
                if (TryBrushColor(GetBg(cur), c) && c.A >= 80) {
                    if (vis) {
                        outIsDark = IsBarColorDark(c, Engine_GlobalThemeMode());
                        return true;
                    }
                    if (!fallbackBgEl) {
                        fallbackBgEl = cur;
                        fallbackColor = c;
                    }
                    break;
                }
                cur = muxm::VisualTreeHelper::GetParent(cur);
            }
        } catch (...) {}
    }
    if (fallbackBgEl) {
        outIsDark = IsBarColorDark(fallbackColor, Engine_GlobalThemeMode());
        return true;
    }
    return false;
}

static void SyncVisibleTopBarForNativeTheme(int globalMode, bool allowOverride) {
    if (!allowOverride || (globalMode != 1 && globalMode != 2)) {
        RestoreNativeBarOverrides();
        return;
    }

    const bool wantDark = (globalMode == 2);
    const bool isNtp = IsDiaNewTab();

    // 1. Keep SpaceSwitcherButton title ("Personal") synced to the button's
    //    own Foreground brush — Dia leaves TitleTextPresenter's TextBlock on
    //    stale Light ink Solid(228,0,0,0) even when SpaceSwitcherButton is
    //    already white Solid(255,255,255,255).
    for (auto h : Engine_FindNodes(L"SpaceSwitcherButton")) {
        auto btn = ObjFromHandle<muxc::Control>(h);
        if (!btn) continue;
        muxm::Brush btnFg{nullptr};
        winrt::Windows::UI::Color btnFgCol{};
        try { btnFg = btn.Foreground(); } catch (...) {}
        if (!TryBrushColor(btnFg, btnFgCol) || btnFgCol.A < 80) continue;
        double btnLum = RelativeLuminance(Rgb{btnFgCol.R, btnFgCol.G, btnFgCol.B});
        bool wantLightInk = (btnLum >= 0.5);

        std::vector<mux::DependencyObject> st{btn};
        int guard = 0;
        while (!st.empty() && guard++ < 120) {
            auto cur = st.back();
            st.pop_back();
            if (auto tb = cur.try_as<muxc::TextBlock>()) {
                winrt::Windows::UI::Color tc{};
                if (TryBrushColor(tb.Foreground(), tc) && tc.A >= 40) {
                    double tLum = RelativeLuminance(Rgb{tc.R, tc.G, tc.B});
                    if ((wantLightInk && tLum < 0.35) || (!wantLightInk && tLum > 0.65)) {
                        SetNativeBarInk(tb, InkPropKind::TextFg, btnFg);
                    }
                }
            }
            try {
                int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
                for (int i = 0; i < n; ++i) {
                    st.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
                }
            } catch (...) {}
        }
    }

    // 2. Locate the visible NavigationBarContent and its background Grid.
    mux::DependencyObject visNav{nullptr};
    mux::DependencyObject visBarGrid{nullptr};
    winrt::Windows::UI::Color visBarColor{};
    bool hasVisBarColor = false;

    for (auto h : Engine_FindNodes(L"NavigationBarContent")) {
        auto dep = ObjFromHandle<mux::DependencyObject>(h);
        if (!dep || !IsVisibleToRoot(dep)) continue;
        visNav = dep;
        try {
            mux::DependencyObject cur = dep;
            for (int depth = 0; depth < 3 && cur; ++depth) {
                winrt::Windows::UI::Color c{};
                if (TryBrushColor(GetBg(cur), c) && c.A >= 80) {
                    visBarGrid = cur;
                    visBarColor = c;
                    hasVisBarColor = true;
                    break;
                }
                cur = muxm::VisualTreeHelper::GetParent(cur);
            }
        } catch (...) {}
        if (visBarGrid) break;
    }

    bool barIsDark = wantDark;
    if (hasVisBarColor) {
        // Check our own saved original color when on NTP so toggling tabs or
        // returning to a real dark/light bar never gets stuck on our override.
        winrt::Windows::UI::Color origColor = visBarColor;
        for (auto& e : t_nativeBarOverrides) {
            if (e.isBg && e.el.get() == visBarGrid && e.saved) {
                TryBrushColor(e.saved, origColor);
                break;
            }
        }
        bool origIsDark = IsBarColorDark(origColor, globalMode);

        // On the New Tab Page, Dia can keep its Light translucent bar
        // Solid(165,255,255,255) + black icons Solid(204,0,0,0) even after
        // switching to Dark mode (or vice versa). Flip it using Dia's own
        // native toolbar surface & icon colors.
        if (isNtp && (origIsDark != wantDark)) {
            uint8_t wantA = (origColor.A >= 120 && origColor.A < 230) ? origColor.A : 255;
            winrt::Windows::UI::Color barCol = wantDark
                ? winrt::Windows::UI::Color{wantA, 45, 45, 43}      // Dia native dark bar #2D2D2B
                : winrt::Windows::UI::Color{165, 255, 255, 255};    // Dia native light bar
            winrt::Windows::UI::Color iconCol = wantDark
                ? winrt::Windows::UI::Color{178, 236, 236, 235}     // Dia native dark icon ink
                : winrt::Windows::UI::Color{204, 0, 0, 0};          // Dia native light icon ink
            SetNativeBarBg(visBarGrid, muxm::SolidColorBrush(barCol));
            auto inkBrush = muxm::SolidColorBrush(iconCol);
            if (visNav) {
                std::vector<mux::DependencyObject> st{visNav};
                int guard = 0;
                while (!st.empty() && guard++ < 250) {
                    auto cur = st.back();
                    st.pop_back();
                    if (auto btn = cur.try_as<muxc::Button>()) {
                        winrt::Windows::UI::Color bc{};
                        if (TryBrushColor(btn.Foreground(), bc) && bc.A >= 40) {
                            double lum = RelativeLuminance(Rgb{bc.R, bc.G, bc.B});
                            if ((wantDark && lum < 0.45) || (!wantDark && lum > 0.55)) {
                                SetNativeBarInk(btn, InkPropKind::CtrlFg, inkBrush);
                            }
                        }
                    } else if (auto fi = cur.try_as<muxc::FontIcon>()) {
                        winrt::Windows::UI::Color fc{};
                        if (TryBrushColor(fi.Foreground(), fc) && fc.A >= 40) {
                            double lum = RelativeLuminance(Rgb{fc.R, fc.G, fc.B});
                            if ((wantDark && lum < 0.45) || (!wantDark && lum > 0.55)) {
                                SetNativeBarInk(fi, InkPropKind::IconFg, inkBrush);
                            }
                        }
                    }
                    try {
                        int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
                        for (int i = 0; i < n; ++i) {
                            st.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
                        }
                    } catch (...) {}
                }
            }
            barIsDark = wantDark;
        } else {
            // Normal web tab or Dia already painted the matching New Tab bar:
            // keep Dia's own adaptive bar untouched and only release any
            // previous NTP bar overrides.
            for (int i = static_cast<int>(t_nativeBarOverrides.size()) - 1; i >= 0; --i) {
                auto& e = t_nativeBarOverrides[static_cast<size_t>(i)];
                auto el = e.el.get();
                if (!el) {
                    t_nativeBarOverrides.erase(t_nativeBarOverrides.begin() + i);
                    continue;
                }
                bool isBarEl = e.isBg || el.try_as<muxc::Button>() || el.try_as<muxc::FontIcon>();
                if (isBarEl) {
                    try {
                        if (e.isBg && GetBg(el) == e.applied) SetBg(el, e.saved);
                        else if (!e.isBg && GetInkProp(el, e.inkKind) == e.applied)
                            ApplyInkProp(el, e.inkKind, e.saved);
                    } catch (...) {}
                    t_nativeBarOverrides.erase(t_nativeBarOverrides.begin() + i);
                }
            }
            barIsDark = origIsDark;
        }
    }

    // 3. Always keep Minimize/Maximize/Close matched to the visible bar surface.
    ApplyCaptionControlsTheme(barIsDark ? mux::ElementTheme::Dark : mux::ElementTheme::Light);
}

static void ApplyCaptionControlsTheme(mux::ElementTheme want) {
    const wchar_t* captionSeeds[] = {L"CaptionControls", L"WindowCaptionControls",
                                     L"MinimizeButton", L"MaximizeButton", L"RestoreButton",
                                     L"CloseButton", L"TitleBar"};
    for (const wchar_t* seed : captionSeeds) {
        for (auto h : Engine_FindNodes(seed)) {
            if (auto fe = ObjFromHandle<mux::FrameworkElement>(h); fe) {
                ApplyElementTheme(fe, want);
                EnforceThemeInSubtree(fe, want);
            }
        }
    }
}

static void RestoreCaptionControlsTheme() {
    const wchar_t* captionSeeds[] = {L"CaptionControls", L"WindowCaptionControls",
                                     L"MinimizeButton", L"MaximizeButton", L"RestoreButton",
                                     L"CloseButton", L"TitleBar"};
    for (const wchar_t* seed : captionSeeds) {
        for (auto h : Engine_FindNodes(seed)) {
            if (auto fe = ObjFromHandle<mux::FrameworkElement>(h); fe) {
                RestoreElementTheme(fe);
            }
        }
    }
}

void ApplyTheme() {
    const int globalMode = Engine_GlobalThemeMode();
    if (g_diagMode.load() != globalMode && !g_enabled.load()) {
        LogTopBarThemeDiagnostics(globalMode, false);
    }
    if (!g_enabled.load()) {
        g_webThemeMode.store(globalMode);
        if (globalMode != 0) EnsureWebThemeWorker();
        ApplyApplicationTheme(globalMode);
        RestoreAllBrushes();

        if (globalMode == 1 || globalMode == 2) {
            for (const auto& rootEl : BrowserRootElements()) {
                mux::XamlRoot xr{nullptr};
                try { xr = rootEl.XamlRoot(); } catch (...) {}
                ApplyThemeToRootAndPopups(rootEl, globalMode, true);
                if (xr) {
                    RestoreInksForRoot(xr);
                    RestoreSubtreeBrushes(rootEl);
                    RestoreImagesForRoot(xr);
                    RemoveGrainOverlayForPanel(WindowBgPanelForRootEl(rootEl));
                }
            }
            SyncVisibleTopBarForNativeTheme(globalMode, true);
        } else {
            RestoreNativeBarOverrides();
            RestoreCaptionControlsTheme();
            RestoreAllThemes();
        }
        return;
    }

    // Application theme is process-wide (like the Windows system theme), so
    // drive it from the global Theme mode setting (if explicit) or else the
    // active profile. The effective mode is also published for the CDP
    // web-content worker (chat/NTP/web tabs).
    int activeMode = (globalMode != 0) ? globalMode : GetActiveThemeMode();
    if (g_diagMode.load() != activeMode) {
        LogTopBarThemeDiagnostics(activeMode, false);
    }
    g_webThemeMode.store(activeMode);
    EnsureWebThemeWorker();
    ApplyApplicationTheme(activeMode);

    // Caption-controls island (min/max/close) sits on top of Dia's top bar.
    // Match it to the actual top bar surface luminance whenever no custom
    // color overrides the bar, preventing white — □ × on a light bar (or
    // black on a dark bar).
    {
        const bool activeHasCustom =
            GetProfileTheme(Engine_ActiveProfileName()).hasCustomColor;
        if ((activeMode == 1 || activeMode == 2) && activeHasCustom) {
            ApplyCaptionControlsTheme((activeMode == 1) ? mux::ElementTheme::Light
                                                        : mux::ElementTheme::Dark);
        } else if (globalMode == 1 || globalMode == 2) {
            bool barIsDark = (globalMode == 2);
            TryGetTopBarSurfaceIsDark(barIsDark);
            ApplyCaptionControlsTheme(barIsDark ? mux::ElementTheme::Dark
                                                : mux::ElementTheme::Light);
        } else if (activeMode == 1 || activeMode == 2) {
            bool barIsDark = SystemPrefersDark();
            TryGetTopBarSurfaceIsDark(barIsDark);
            ApplyCaptionControlsTheme(barIsDark ? mux::ElementTheme::Dark
                                                : mux::ElementTheme::Light);
        } else {
            RestoreNativeBarOverrides();
            RestoreCaptionControlsTheme();
        }
    }

    auto rootEls = BrowserRootElements();
    bool sidebarOpen = Engine_IsSidebarOpen();
    bool translucent = Engine_TranslucentSidebarActive();
    bool materialOn = Engine_WindowMaterialActive();
    bool toolbarClear = Engine_ToolbarClearActive();
    bool ntpActive = Engine_NewTabPaintingActive();
    bool isNtp = IsDiaNewTab();

    auto clearBrush = muxm::SolidColorBrush(winrt::Windows::UI::Color{0, 0, 0, 0});
    uint64_t clearKey = 0xCAFE000000000001ULL;

    for (const auto& rootEl : rootEls) {
        mux::XamlRoot xr{nullptr};
        try { xr = rootEl.XamlRoot(); } catch (...) {}
        if (!xr) continue;

        std::wstring prof = Engine_ProfileNameForRoot(rootEl);
        if (prof.empty()) prof = Engine_ActiveProfileName();
        ProfileTheme cfg = GetProfileTheme(prof);

        if (!cfg.active) {
            ApplyThemeToRootAndPopups(rootEl, globalMode);
            RestoreInksForRoot(xr);
            RestoreSubtreeBrushes(rootEl);
            RestoreImagesForRoot(xr);
            RemoveGrainOverlayForPanel(WindowBgPanelForRootEl(rootEl));
            continue;
        }

        // 1. Light / Dark RequestedTheme on this window & its open popups (e.g. Search tabs)
        int rootThemeMode = (globalMode != 0) ? globalMode : GetThemeModeForConfig(cfg);
        ApplyThemeToRootAndPopups(rootEl, rootThemeMode, !cfg.hasCustomColor);

        // 2. No custom color: native theme flip ONLY. The Application +
        //    OS-theme hooks + uxtheme app mode + root/popup RequestedTheme flip
        //    above switches Dia's own native light/dark theme without touching
        //    Windows or painting custom colors.
        if (!cfg.hasCustomColor) {
            RestoreSubtreeBrushes(rootEl);
            RestoreImagesForRoot(xr);
            RemoveGrainOverlayForPanel(WindowBgPanelForRootEl(rootEl));
            if (rootThemeMode == 0 || globalMode != 0) {
                RestoreInksForRoot(xr);
                SyncVisibleTopBarForNativeTheme(globalMode, globalMode == 1 || globalMode == 2);
            } else {
                // Native only: Dia's own adaptive tab bar, omnibox ink and
                // gradients stay exactly as Dia computes them. The one
                // correction kept is open-popup ink, whose hardcoded
                // opposite-polarity text a theme flip provably cannot reach
                // (popup backgrounds flip via ThemeResource, text does not).
                const bool inkIsDark = (rootThemeMode == 2);
                try {
                    for (auto const& p : muxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(xr)) {
                        if (!p.IsOpen()) continue;
                        mux::FrameworkElement childFe{nullptr};
                        try { childFe = p.Child().try_as<mux::FrameworkElement>(); } catch (...) {}
                        if (!childFe || childFe.Name() == kPopupCardName) continue;
                        FixSubtreeInkContrast(childFe, inkIsDark);
                    }
                } catch (...) {}
                // Space-switcher label: Dia hardcodes it white for its dark
                // tint; once the tint flips light it washes out. Scoped ink
                // correction on those subtrees only (standard threshold).
                for (const wchar_t* seed : {L"SpaceSwitcherButton", L"WindowDragHeader",
                                            L"SidebarBorder"}) {
                    for (auto h : Engine_FindNodes(seed)) {
                        if (auto dep = ObjFromHandle<mux::DependencyObject>(h);
                            dep && NodeInRoot(dep, xr)) {
                            FixSubtreeInkContrast(dep, inkIsDark);
                        }
                    }
                }
            }
            continue;
        }

        // 3. Custom Colors & Multi-Dot Zen Gradient scoped strictly to this profile's window.
        ComputedPalette pal = ComputePalette(cfg);
        for (const wchar_t* seed : {L"SpaceSwitcherButton", L"NavigationChromeHost",
                                    L"NavigationBarHost", L"NavigationBarContent",
                                    L"TabStripContentHost", L"TabStripInset", L"WindowDragHeader",
                                    L"SidebarBorder", L"SidebarFloatingSurface", L"AssistantBar",
                                    L"DynamicPopoverRoot"}) {
            for (auto h : Engine_FindNodes(seed)) {
                if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                    FixSubtreeInkContrast(dep, pal.isDark);
                }
            }
        }
        // Open popups (search tabs, menus, flyouts) inherit the flipped
        // background via RequestedTheme but keep hardcoded opposite-polarity
        // text/icons; fix their ink too, every tick while open.
        try {
            for (auto const& p : muxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(xr)) {
                if (!p.IsOpen()) continue;
                mux::FrameworkElement childFe{nullptr};
                try { childFe = p.Child().try_as<mux::FrameworkElement>(); } catch (...) {}
                if (!childFe || childFe.Name() == kPopupCardName) continue;
                FixSubtreeInkContrast(childFe, pal.isDark);
            }
        } catch (...) {}
        uint64_t key = PaletteKey(pal, cfg.texture, cfg.textureType);
        auto bgBrush = MakePaletteBrush(pal, cfg.dots.size() >= 2);
        auto topSolid = muxm::SolidColorBrush(pal.top);
        uint64_t topKey = ColorKey(pal.top, pal.top);

        const muxm::Brush& stripBrush = materialOn
            ? static_cast<const muxm::Brush&>(clearBrush)
            : static_cast<const muxm::Brush&>(topSolid);
        uint64_t stripKey = materialOn ? clearKey : topKey;

        if (sidebarOpen) {
            for (auto h : Engine_FindNodes(L"SidebarFloatingTint")) {
                if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                    ApplyElementBrush(dep, bgBrush, key, translucent);
                }
            }
            for (auto h : Engine_FindNodes(L"SpacePagingRoot")) {
                if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                    auto cur = GetBg(dep);
                    if (BrushHasVisibleOpaqueOrSemi(cur)) {
                        ApplyElementBrush(dep, bgBrush, key, translucent);
                    }
                }
            }
            for (const wchar_t* name : {L"TabStripContentHost", L"TabStripInset", L"TabStripContentInset",
                                        L"WindowDragHeader"}) {
                for (auto h : Engine_FindNodes(name)) {
                    if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                        RestoreSubtreeBrushes(dep);
                    }
                }
            }
            for (auto h : Engine_FindNodes(L"SpaceSwitcherButton")) {
                if (auto fe = ObjFromHandle<mux::FrameworkElement>(h); fe && NodeInRoot(fe, xr)) {
                    if (auto bgRect = FindVisualEl(fe, [](const mux::FrameworkElement& d) {
                            return d.Name() == L"BackgroundRect";
                        })) {
                        RestoreSingleBrush(bgRect);
                    }
                }
            }
        } else {
            auto barBrush = muxm::SolidColorBrush(pal.toolbar);
            uint64_t barKey = ColorKey(pal.toolbar, pal.toolbar);
            bool paintActiveTab = !toolbarClear && !(ntpActive && isNtp);

            for (auto h : Engine_FindNodes(L"SpaceSwitcherButton")) {
                if (auto fe = ObjFromHandle<mux::FrameworkElement>(h); fe && NodeInRoot(fe, xr)) {
                    if (auto bgRect = FindVisualEl(fe, [](const mux::FrameworkElement& d) {
                            return d.Name() == L"BackgroundRect";
                        })) {
                        auto pillBrush = muxm::SolidColorBrush(pal.pill);
                        uint64_t pillKey = ColorKey(pal.pill, pal.pill);
                        ApplyElementBrush(bgRect, pillBrush, pillKey, false);
                    }
                }
            }

            for (const wchar_t* name : {L"TabStripContentHost", L"TabStripInset", L"TabStripContentInset",
                                        L"SpacePagingRoot", L"WindowDragHeader"}) {
                for (auto h : Engine_FindNodes(name)) {
                    if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                        PaintTopTabStripSubtree(dep, stripBrush, stripKey, barBrush, barKey, paintActiveTab);
                    }
                }
            }

            for (auto h : Engine_FindNodes(L"SidebarFloatingTint")) {
                if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                    RestoreSingleBrush(dep);
                }
            }
        }

        const muxm::Brush& fullWinBrush = materialOn
            ? static_cast<const muxm::Brush&>(clearBrush)
            : static_cast<const muxm::Brush&>(bgBrush);
        uint64_t fullWinKey = materialOn ? clearKey : key;
        auto panel = WindowBgPanelForRootEl(rootEl);
        PaintWindowShellChrome(rootEl, panel, fullWinBrush, fullWinKey,
                               stripBrush, stripKey, topSolid, topKey,
                               sidebarOpen, materialOn);
        if (panel) {
            if (!materialOn) {
                ApplyElementBrush(panel, bgBrush, key, false);
            } else {
                RestoreSingleBrush(panel);
            }
            ApplyGrainOverlay(panel, cfg.textureType, cfg.texture);
        }

        if (!toolbarClear && !(ntpActive && isNtp)) {
            auto barBrush = muxm::SolidColorBrush(pal.toolbar);
            uint64_t barKey = ColorKey(pal.toolbar, pal.toolbar);
            for (const wchar_t* name : {L"NavigationChromeHost", L"NavigationBarHost", L"NavigationBarContent"}) {
                bool isChrome = (std::wstring(name) == L"NavigationChromeHost");
                for (auto h : Engine_FindNodes(name)) {
                    if (auto fe = ObjFromHandle<mux::FrameworkElement>(h); fe && NodeInRoot(fe, xr)) {
                        PaintToolbarChromeSubtree(fe, barBrush, barKey, isChrome);
                    }
                }
            }
        } else {
            for (const wchar_t* name : {L"NavigationChromeHost", L"NavigationBarHost", L"NavigationBarContent"}) {
                bool isChrome = (std::wstring(name) == L"NavigationChromeHost");
                for (auto h : Engine_FindNodes(name)) {
                    if (auto dep = ObjFromHandle<mux::DependencyObject>(h); dep && NodeInRoot(dep, xr)) {
                        if (isChrome) {
                            try {
                                if (auto parent = muxm::VisualTreeHelper::GetParent(dep)) {
                                    RestoreSingleBrush(parent);
                                }
                            } catch (...) {}
                        }
                        RestoreSubtreeBrushes(dep);
                    }
                }
            }
        }

        if (isNtp) {
            auto pageBrush = (cfg.dots.size() >= 2)
                ? MakePaletteBrush(pal, true)
                : MakeVerticalGradient(pal.pageTop, pal.pageBottom);
            uint64_t pageKey = ColorKey(pal.pageTop, pal.pageBottom) ^ key;
            std::vector<mux::FrameworkElement> ntpPages;
            for (auto h : Engine_FindNodes(L"ContentGroup")) {
                if (auto g = ObjFromHandle<muxc::Grid>(h); g && NodeInRoot(g, xr)) {
                    FindVisibleNewTabPages(g, ntpPages);
                }
            }
            for (const auto& ntp : ntpPages) {
                if (!ntpActive) {
                    ApplyElementBrush(ntp, pageBrush, pageKey, false);
                }
                // Logo tinting is a custom-color effect; explicit-mode-only
                // painting must leave Dia's logo/painting untouched.
                if (cfg.hasCustomColor) {
                    TintNewTabDiaLogo(ntp, cfg, pal);
                }
            }
        }
    }
}

void PaintWindowShellChrome(const mux::UIElement& rootEl,
                            const mux::DependencyObject& ownedBgPanel,
                            const muxm::Brush& fullWinBrush,
                            uint64_t fullWinKey,
                            const muxm::Brush& stripBrush,
                            uint64_t stripKey,
                            const muxm::Brush& borderBrush,
                            uint64_t borderKey,
                            bool sidebarOpen,
                            bool materialOn) {
    if (!rootEl) return;
    double rootW = 0.0, rootH = 0.0;
    try {
        if (auto rfe = rootEl.try_as<mux::FrameworkElement>()) {
            rootW = rfe.ActualWidth();
            rootH = rfe.ActualHeight();
        }
    } catch (...) {}
    if (rootW < 250.0) rootW = 800.0;
    if (rootH < 200.0) rootH = 600.0;

    static thread_local bool s_loggedShell = false;
    bool logShell = !s_loggedShell;
    if (logShell) {
        s_loggedShell = true;
        Log("advancedColors: shell dump root=%.0fx%.0f sidebarOpen=%d matOn=%d", rootW, rootH, sidebarOpen ? 1 : 0, materialOn ? 1 : 0);
    }

    std::vector<mux::DependencyObject> stack{rootEl};
    int guard = 0;
    while (!stack.empty() && guard++ < 500) {
        auto cur = stack.back();
        stack.pop_back();
        std::wstring nm;
        double w = 0.0, h = 0.0;
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            try {
                nm = fe.Name().c_str();
                w = fe.ActualWidth();
                h = fe.ActualHeight();
            } catch (...) {}
            if (nm == L"ContentGroup" || nm == L"SidebarBorder" ||
                nm == L"SidebarFloatingSurface" || nm == L"SidebarFloatingTint" ||
                nm == L"SidebarPresenter" || nm == L"NavigationChromeHost" ||
                nm == L"NavigationBarHost" || nm == L"NavigationBarContent" ||
                nm == L"SpaceSwitcherButton" || nm == L"TabStripContentHost" ||
                nm == L"DynamicPopoverRoot" || nm == L"VariantHost" ||
                nm == L"AssistantBar" || nm == L"MenuFlyoutPresenter" ||
                cur.try_as<muxc::Button>() || cur.try_as<muxc::RichEditBox>() ||
                cur.try_as<muxc::TextBox>()) {
                continue;
            }
        }

        auto curBg = GetBg(cur);
        auto curBb = GetBorderBrush(cur);
        if (logShell && w >= 200.0 && (curBg || curBb)) {
            std::wstring bgCls = curBg ? std::wstring(winrt::get_class_name(curBg)) : L"";
            std::wstring bbCls = curBb ? std::wstring(winrt::get_class_name(curBb)) : L"";
            Log("advancedColors: shell node name='%ls' type='%ls' %.0fx%.0f bg='%ls' bb='%ls'",
                nm.c_str(), std::wstring(winrt::get_class_name(cur)).c_str(), w, h,
                bgCls.c_str(), bbCls.c_str());
        }

        if (w >= 250.0) {
            if (BrushHasVisibleOpaqueOrSemi(curBg)) {
                if (h >= rootH * 0.65 && h >= 200.0) {
                    if (!(materialOn && cur == ownedBgPanel)) {
                        ApplyElementBrush(cur, fullWinBrush, fullWinKey, false);
                    }
                } else if (!sidebarOpen && h > 0.0 && h <= 115.0) {
                    ApplyElementBrush(cur, stripBrush, stripKey, false);
                }
            }
            if (BrushHasVisibleOpaqueOrSemi(curBb) && h >= rootH * 0.65 && h >= 200.0) {
                ApplyElementBorderBrush(cur, borderBrush, borderKey);
            }
        }

        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 500; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

void FindVisibleNewTabPages(const mux::DependencyObject& root,
                            std::vector<mux::FrameworkElement>& out) {
    if (!root) return;
    std::vector<mux::DependencyObject> stack{root};
    int guard = 0;
    while (!stack.empty() && guard++ < 500) {
        auto cur = stack.back();
        stack.pop_back();
        if (auto fe = cur.try_as<mux::FrameworkElement>()) {
            try {
                if (std::wstring(muxa::AutomationProperties::GetName(fe)) == L"newTabPage") {
                    if (fe.Visibility() == mux::Visibility::Visible && fe.ActualWidth() > 1.0) {
                        out.push_back(fe);
                    }
                    continue;
                }
            } catch (...) {}
        }
        try {
            int n = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = n - 1; i >= 0 && stack.size() < 500; --i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        } catch (...) {}
    }
}

}  // namespace AdvancedColors
