// HolidaySeason.cpp - DiaTweaks local tweak: Anthropic seasonal snow (meandering_orbit)
// ported faithfully to C++/Win32 for Dia's native (WinUI) homepage chat box.
//
// The snow algorithms, constants and palettes below are translated from
// Anthropic's own shipped modules (captured from the Claude UI, Dec 2026):
//   76cab7ed...  drift height field, pile cursor (D), piles manager (O),
//                box/ground profiles (S/C), helpers (hash/noise/stamps)
//   754cdf3a...  snowball physics (le), plow (ie), plop (B), tug (H),
//                controller (ue), pile renderer (me/pe/de/Y), palettes (P/F)
//   73d2322e...  driver: flake field (Pe), wind field (Te), frame loop (We),
//                pointer plumbing ($e/Ze/Qe), composer squash spring (be),
//                shed puffs (_e)
// Rendering uses Anthropic's software (2D canvas) path: the same generated
// flake sprite sheet and the same per-pixel pile shading, composited into a
// click-through layered overlay window owned by Dia's main window.

#define NOMINMAX
#include "local_sdk.h"

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include <dwmapi.h>

namespace mux = winrt::Microsoft::UI::Xaml;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;
namespace muxcp = winrt::Microsoft::UI::Xaml::Controls::Primitives;
namespace muxm = winrt::Microsoft::UI::Xaml::Media;
namespace mud = winrt::Microsoft::UI::Dispatching;
namespace wf = winrt::Windows::Foundation;

// ------------------------------------------------------------------ helpers
// Anthropic: e = clamp(v, lo, hi) (shared-l-p-m-w-4 export 344)
static double Clamp(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
// Anthropic: t = lerp(a, b, t) (c2d47480a export 0)
static double Lerp(double a, double b, double t) { return a + (b - a) * t; }
// Anthropic: r = smoothstep in 76cab7ed (e = clamp)
static double Smoothstep(double e0, double e1, double x) {
    double t = Clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
// Anthropic: n = integer hash in 76cab7ed
static double Hash2(int64_t ex, int64_t ey, int64_t seed = 0) {
    int32_t r = static_cast<int32_t>(ex * 374761393LL + ey * 668265263LL + seed * 69069LL);
    r = static_cast<int32_t>(static_cast<uint32_t>(r ^ (static_cast<uint32_t>(r) >> 13)) * 1274126177u);
    r ^= static_cast<int32_t>(static_cast<uint32_t>(r) >> 16);
    return static_cast<double>(static_cast<uint32_t>(r)) / 4294967296.0;
}
// Anthropic: i = 1D value noise in 76cab7ed
static double Noise1(double x, int64_t seed) {
    double fl = std::floor(x);
    int64_t i = static_cast<int64_t>(fl);
    auto wrap = [](int64_t v, int64_t m) { v %= m; return v < 0 ? v + m : v; };
    double a = Hash2(wrap(i, 4096), seed);
    double b = Hash2(wrap(i + 1, 4096), seed);
    (void)wrap;
    return (a + (b - a) * Smoothstep(0, 1, x - fl)) * 2 - 1;
}
// Anthropic: a = 2D value noise in 76cab7ed, period per axis
static double Noise2(double x, double y, int64_t period) {
    auto wrap = [](int64_t v, int64_t m) { v %= m; return v < 0 ? v + m : v; };
    double fx = std::floor(x), fy = std::floor(y);
    int64_t ix = static_cast<int64_t>(fx), iy = static_cast<int64_t>(fy);
    double sx = Smoothstep(0, 1, x - fx), sy = Smoothstep(0, 1, y - fy);
    auto h = [&](int64_t px, int64_t py) { return Hash2(wrap(px, period), wrap(py, period)); };
    double top = h(ix, iy) * (1 - sx) + h(ix + 1, iy) * sx;
    double bot = h(ix, iy + 1) * (1 - sx) + h(ix + 1, iy + 1) * sx;
    return top + (bot - top) * sy;
}
// Anthropic: d = edge profile in 76cab7ed
static double EdgeProfile(double e, double t) {
    double k = std::min(1.0, e / t);
    return std::sqrt(k * (2 - k));
}
// Anthropic: T = max of array in 76cab7ed
static double MaxOf(const std::vector<double>& a) {
    double m = -std::numeric_limits<double>::infinity();
    for (double v : a) m = std::max(m, v);
    return m;
}
// Anthropic: x = log-sum-exp in 76cab7ed
static double LogSumExp(const std::vector<double>& vals, double temp) {
    double s = 0;
    for (double v : vals) s += std::exp(v / temp);
    return temp * std::log(s);
}
// lerp along a 1D array (q in 754cdf3a)
static double LerpArray(const std::vector<double>& arr, double t) {
    int n = static_cast<int>(arr.size()) - 1;
    if (n <= 0) return arr.empty() ? 0 : arr[0];
    if (t <= 0) return arr[0];
    if (t >= n) return arr[n];
    int i = static_cast<int>(std::floor(t));
    return arr[i] + (arr[i + 1] - arr[i]) * (t - i);
}
// box blur applied twice (J in 754cdf3a)
static std::vector<double> BoxBlurTwice(const std::vector<double>& in, int radius) {
    auto once = [&](const std::vector<double>& a) {
        std::vector<double> out(a.size(), 0);
        int n = static_cast<int>(a.size());
        for (int i = 0; i < n; i++) {
            double s = 0;
            for (int k = i - radius; k <= i + radius; k++) s += a[Clamp(k, 0, n - 1)];
            out[i] = s / (2 * radius + 1);
        }
        return out;
    };
    return once(once(in));
}
// global RNG (Anthropic uses Math.random)
static std::mt19937_64& Rng() {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    return rng;
}
static double Rand01() { return std::uniform_real_distribution<double>(0.0, 1.0)(Rng()); }

// ------------------------------------------------------------------ palette
struct Palette {
    const char* flake = "#ffffff";
    double farAlpha = 0.4, nearAlpha = 0.67;
    const char* spray = "#e9e9e8";
    const char* wisp = "#e9e9e8";
    const char* clump = "#e7e7e7";
    const char* body = "#e9e9e8";
    uint8_t ink[3] = {139, 140, 142};
    double inkAlpha = 0.11;
    bool hasEdge = false;
    uint8_t edge[4] = {0, 0, 0, 0};      // RGBA straight
    bool hasOutline = false;
    uint8_t outline[4] = {0, 0, 0, 0};
    double flakeSize = 1.0, flakeSpeed = 1.0, flakeAmount = 1.0;
    double shadeSpread = 3.0, grain = 1.0;
};

static Palette DarkPalette() { return Palette{}; }
static Palette LightPalette() {  // F() in 754cdf3a for non-dark themes
    Palette p;
    p.flake = "#aac5e6";
    p.flakeSize = 1.26; p.flakeSpeed = 1.66; p.flakeAmount = 2.2;
    p.spray = "#ddeaf9"; p.wisp = "#ddeaf9"; p.clump = "#d8e5f7"; p.body = "#ffffff";
    p.farAlpha = 1.0; p.nearAlpha = 1.0;  // inherited from P(light)
    p.hasEdge = true; p.edge[0] = 179; p.edge[1] = 196; p.edge[2] = 218; p.edge[3] = 4;  // 0.015
    p.hasOutline = true; p.outline[0] = 135; p.outline[1] = 176; p.outline[2] = 229; p.outline[3] = 13;  // 0.05
    p.ink[0] = 170; p.ink[1] = 201; p.ink[2] = 240;
    p.inkAlpha = 0.3;
    p.shadeSpread = 2.37; p.grain = 0.55;
    return p;
}

struct ColorF { double r, g, b, a; };  // straight alpha 0..1
static ColorF HexColor(const char* hex, double alpha = 1.0) {
    unsigned v = 0;
    if (hex && hex[0] == '#' && std::strlen(hex) == 7) {
        v = static_cast<unsigned>(std::strtoul(hex + 1, nullptr, 16));
    }
    return {((v >> 16) & 255) / 255.0, ((v >> 8) & 255) / 255.0, (v & 255) / 255.0, alpha};
}

// ------------------------------------------------------------------ raster buffer (premultiplied BGRA)
struct Buffer {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // owned BGRA premultiplied (when extPx == nullptr)
    uint8_t* extPx = nullptr; // optional non-owning DIB backing pointer
    Buffer() = default;
    Buffer(int w_, int h_) { Resize(w_, h_); }
    inline uint8_t* Data() { return extPx ? extPx : px.data(); }
    inline const uint8_t* DataC() const { return extPx ? extPx : px.data(); }
    void Attach(uint8_t* ptr, int w_, int h_) {
        extPx = ptr;
        w = std::max(0, w_); h = std::max(0, h_);
    }
    void Resize(int w_, int h_) {
        extPx = nullptr;
        w = std::max(0, w_); h = std::max(0, h_);
        px.assign(static_cast<size_t>(w) * h * 4, 0);
    }
    void Clear() {
        uint8_t* p = Data();
        if (p && w > 0 && h > 0) std::memset(p, 0, static_cast<size_t>(w) * h * 4);
    }
    inline uint8_t* At(int x, int y) { return Data() + (static_cast<size_t>(y) * w + x) * 4; }
    inline const uint8_t* AtC(int x, int y) const { return DataC() + (static_cast<size_t>(y) * w + x) * 4; }
    // src-over with straight color c (0..1), coverage 0..1
    void Blend(int x, int y, const ColorF& c, double cov = 1.0) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        double a = c.a * cov;
        if (a <= 0) return;
        uint8_t* d = At(x, y);
        double ia = 1.0 - a;
        d[0] = static_cast<uint8_t>(std::min(255.0, c.b * a * 255 + d[0] * ia));
        d[1] = static_cast<uint8_t>(std::min(255.0, c.g * a * 255 + d[1] * ia));
        d[2] = static_cast<uint8_t>(std::min(255.0, c.r * a * 255 + d[2] * ia));
        d[3] = static_cast<uint8_t>(std::min(255.0, a * 255 + d[3] * ia));
    }
    // blend a premultiplied BGRA pixel with extra alpha multiplier
    void BlendPremul(int x, int y, const uint8_t* s, double mul = 1.0) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t* d = At(x, y);
        double a = (s[3] / 255.0) * mul;
        if (a <= 0) return;
        double ia = 1.0 - a;
        d[0] = static_cast<uint8_t>(std::min(255.0, s[0] * mul + d[0] * ia));
        d[1] = static_cast<uint8_t>(std::min(255.0, s[1] * mul + d[1] * ia));
        d[2] = static_cast<uint8_t>(std::min(255.0, s[2] * mul + d[2] * ia));
        d[3] = static_cast<uint8_t>(std::min(255.0, s[3] * mul + d[3] * ia));
    }
};

struct Pt { double x, y; };

// scanline even-odd polygon fill with 4x vertical supersampling
static void FillPolygon(Buffer& buf, const std::vector<Pt>& pts, const ColorF& color) {
    if (pts.size() < 3) return;
    double minY = 1e30, maxY = -1e30;
    for (auto& p : pts) { minY = std::min(minY, p.y); maxY = std::max(maxY, p.y); }
    int y0 = std::max(0, static_cast<int>(std::floor(minY)));
    int y1 = std::min(buf.h - 1, static_cast<int>(std::ceil(maxY)) - 1);
    const int SS = 4;
    std::vector<double> xs;
    for (int y = y0; y <= y1; y++) {
        std::vector<double> cover(buf.w, 0.0);
        for (int s = 0; s < SS; s++) {
            double sy = y + (s + 0.5) / SS;
            xs.clear();
            for (size_t i = 0; i < pts.size(); i++) {
                Pt a = pts[i], b = pts[(i + 1) % pts.size()];
                if ((a.y <= sy && b.y > sy) || (b.y <= sy && a.y > sy)) {
                    double t = (sy - a.y) / (b.y - a.y);
                    xs.push_back(a.x + t * (b.x - a.x));
                }
            }
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                int xa = std::max(0, static_cast<int>(std::ceil(xs[i] - 0.5)));
                int xb = std::min(buf.w - 1, static_cast<int>(std::floor(xs[i + 1] - 0.5)));
                for (int x = xa; x <= xb; x++) cover[x] += 1.0 / SS;
            }
        }
        for (int x = 0; x < buf.w; x++) if (cover[x] > 0) buf.Blend(x, y, color, cover[x]);
    }
}

// thick polyline stroke by segment distance (round caps/joins)
static void StrokePolyline(Buffer& buf, const std::vector<Pt>& pts, double width, const ColorF& color, bool closed = false) {
    if (pts.size() < 2) return;
    double hw = width / 2.0;
    size_t n = closed ? pts.size() : pts.size() - 1;
    for (size_t i = 0; i < n; i++) {
        Pt a = pts[i], b = pts[(i + 1) % pts.size()];
        double minx = std::min(a.x, b.x) - hw - 1, maxx = std::max(a.x, b.x) + hw + 1;
        double miny = std::min(a.y, b.y) - hw - 1, maxy = std::max(a.y, b.y) + hw + 1;
        int x0 = std::max(0, static_cast<int>(std::floor(minx)));
        int x1 = std::min(buf.w - 1, static_cast<int>(std::ceil(maxx)));
        int y0 = std::max(0, static_cast<int>(std::floor(miny)));
        int y1 = std::min(buf.h - 1, static_cast<int>(std::ceil(maxy)));
        double dx = b.x - a.x, dy = b.y - a.y;
        double len2 = dx * dx + dy * dy;
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                double px = x + 0.5, py = y + 0.5;
                double t = len2 > 0 ? Clamp(((px - a.x) * dx + (py - a.y) * dy) / len2, 0.0, 1.0) : 0;
                double cx = a.x + t * dx, cy = a.y + t * dy;
                double dist = std::hypot(px - cx, py - cy);
                double cov = Clamp(hw + 0.5 - dist, 0.0, 1.0);
                if (cov > 0) buf.Blend(x, y, color, cov);
            }
        }
    }
}

// smooth closed path through points (C() in 754cdf3a): midpoint quadratic smoothing
static std::vector<Pt> SmoothClosedPath(const std::vector<Pt>& pts, double shrink = 0.7) {
    std::vector<Pt> out;
    size_t n = pts.size();
    if (n < 3) return pts;
    auto mid = [&](const Pt& a, const Pt& b) { return Pt{a.x + (b.x - a.x) * shrink / 2, a.y + (b.y - a.y) * shrink / 2}; };
    const int SEG = 6;
    for (size_t i = 0; i < n; i++) {
        Pt prev = pts[(i + n - 1) % n], cur = pts[i], next = pts[(i + 1) % n];
        Pt p0 = mid(cur, prev), p2 = mid(cur, next);
        for (int s = 0; s < SEG; s++) {
            double t = (s + 1.0) / SEG;
            double mt = 1 - t;
            out.push_back({mt * mt * p0.x + 2 * mt * t * cur.x + t * t * p2.x,
                           mt * mt * p0.y + 2 * mt * t * cur.y + t * t * p2.y});
        }
    }
    return out;
}

// Anthropic: c() puff stamp - 14-gon wobbly blob path (76cab7ed)
static std::vector<Pt> PuffPath(double cx, double cy, double radius, double seed, double angle, double amp) {
    std::vector<Pt> pts;
    for (int s = 0; s < 14; s++) {
        double ang = (s / 14.0) * 2 * 3.141592653589793;
        double l = radius * (1 + amp * (0.26 * std::sin(2 * ang + seed * 9) + 0.2 * std::sin(seed * 31) * std::sin(3 * ang + seed * 17)));
        pts.push_back({cx + std::cos(ang + angle) * l, cy + std::sin(ang + angle) * l});
    }
    return pts;
}

// Anthropic: s() crumb stamp path/fill (76cab7ed)
struct CrumbShape { int shape = 0; double size = 0; };
static CrumbShape MakeCrumbShape(double mass) {
    if (mass < 2) return {};
    double spread = std::exp2(0.35 * (2 * Rand01() - 1));
    return {static_cast<int>(std::floor(Rand01() * 12)), std::sqrt(mass) * 1.55 * spread};
}
static void StampCrumb(Buffer& buf, double x, double y, double scale, const CrumbShape& c, const ColorF& color) {
    double i = scale * c.size;
    if (i < 1.5) {
        int xi = static_cast<int>(x), yi = static_cast<int>(y);
        int wi = std::max(1, static_cast<int>(std::round(i)));
        for (int yy = yi; yy < yi + wi; yy++) for (int xx = xi; xx < xi + wi; xx++) buf.Blend(xx, yy, color, 1.0);
        return;
    }
    std::vector<Pt> pts;
    for (double s2 = 0; s2 < 2 * 3.141592653589793; s2 += 0.3) {
        double o = 1;
        for (double cc : {2.0, 3.0, 5.0}) o += (0.2 / cc) * std::sin(cc * s2 + Hash2(c.shape, static_cast<int64_t>(cc)) * 7);
        o *= i * 0.56;
        pts.push_back({x + std::cos(s2) * o, y + std::sin(s2) * o});
    }
    FillPolygon(buf, pts, color);
}

// ------------------------------------------------------------------ stipple look (h in 754cdf3a)
struct Look {
    Palette pal;
    std::vector<uint8_t> hashTable;   // u: 65536 bytes
    std::vector<uint8_t> shadeTable;  // m: 16384 BGRA pixels
    void Build(const Palette& p) {
        pal = p;
        hashTable.resize(65536);
        for (int d = 0; d < 65536; d++) {
            double v = Noise2((d % 256) * (158.0 / 256), (d / 256) * (158.0 / 256), 158);
            hashTable[d] = static_cast<uint8_t>(Smoothstep(0.12, 0.88, v) * 127);
        }
        shadeTable.resize(16384 * 4);
        for (int f = 0; f < 16384; f++) {
            double t = std::min(1.0, (std::floor(f / 128) / 128.0) * pal.shadeSpread);
            double nn = Clamp((t - (f % 128) / 128.0) * 5 + 0.2, 0.0, 1.0);
            double lum = pal.grain * nn + (1 - pal.grain) * t;
            shadeTable[f * 4 + 0] = pal.ink[2];
            shadeTable[f * 4 + 1] = pal.ink[1];
            shadeTable[f * 4 + 2] = pal.ink[0];
            shadeTable[f * 4 + 3] = static_cast<uint8_t>(std::round(255 * pal.inkAlpha * lum));
        }
    }
    // stipple(x, y, shade) -> BGRA pixel pointer into shadeTable
    const uint8_t* Stipple(double x, double y, double shade) const {
        int idx = std::min(127, static_cast<int>(std::floor(shade * 128))) * 128 +
                  hashTable[(static_cast<int>(y) & 255) * 256 + (static_cast<int>(x) & 255)];
        return &shadeTable[idx * 4];
    }
};

// ------------------------------------------------------------------ drift height field (f in 76cab7ed)
struct Crumb {
    CrumbShape shape;
    double x = 0, z = 0, vx = 0, vz = 0;
};

class Drift {
public:
    std::vector<Crumb> crumbs;
    double unthrownMass = 0;
    int clusterSize = 6;
    double seconds = 0;
    int width = 0;
    std::vector<double> floor_, fullDepth, depth, mass, loose;

    Drift() = default;
    Drift(double w, double radius, double fillRatio) {
        crumbs.clear();
        unthrownMass = 0; clusterSize = 6; seconds = 0;
        width = std::max(0, static_cast<int>(std::floor(w)) - 6 + 1);
        std::vector<double> edge(width);
        for (int i = 0; i < width; i++) edge[i] = std::min(i, width - 1 - i);
        floor_.resize(width); fullDepth.resize(width); depth.resize(width); mass.resize(width); loose.assign(width, 0.0);
        for (int i = 0; i < width; i++) {
            double d = edge[i];
            floor_[i] = 1 - radius + std::sqrt(std::max(0.0, radius * radius - std::pow(std::max(0.0, radius - 3 - d), 2)));
            fullDepth[i] = 10 * (0.72 + (0.16 * std::sin(i / 31.0) + 0.09 * std::sin(i / 13.0 + 2) + 0.03 * std::sin(i / 5.3))) * EdgeProfile(d, 26);
            depth[i] = fullDepth[i] * fillRatio;
            mass[i] = depth[i];
        }
    }
    double Fill() const {
        double sd = 0, sf = 0;
        for (size_t i = 0; i < depth.size(); i++) { sd += depth[i]; sf += fullDepth[i]; }
        return std::min(1.0, sd / (sf ? sf : 1.0));
    }
    bool Has(double e) const { return e >= 0 && e < width; }
    double DepthAt(double x) const {
        int i = static_cast<int>(std::round(x));
        return Has(i) ? depth[i] : 0;
    }
    double PackedDepth(int i) const { return std::min(depth[i], mass[i] / 3.4); }
    template <typename Fn>
    void Around(double x, double t, Fn&& fn) const {
        int end = std::min(width, static_cast<int>(x + t));
        for (int i = std::max(0, static_cast<int>(std::ceil(x - t))); i < end; i++) fn(i);
    }
    double Cut(int i, double amount, double looseAmt = 0) {
        double t = depth[i] - std::max(0.0, amount);
        if (t <= 0) return 0;
        double r = (mass[i] * t) / depth[i];
        depth[i] -= t; mass[i] -= r;
        loose[i] = std::max(loose[i], looseAmt);
        return r;
    }
    double Pack(int i, double target) {
        double t = std::max(0.0, depth[i] - std::max(target, PackedDepth(i)));
        depth[i] -= t;
        return t;
    }
    void Add(int i, double amount, double density = 1.0) {
        depth[i] += amount;
        mass[i] += amount * density;
    }
    void Heap(double total, double center, double radius, double density) {
        double per = (total * 15) / (16 * radius * density);
        Around(center, radius, [&](int i) {
            double k = (i - center) / radius;
            Add(i, per * std::pow(1 - k * k, 2), density);
        });
    }
    void Spray(double amount, double ox, double oz, double ovx, double ovz, double radius, double speed) {
        const double l = 1.3;
        unthrownMass += amount * 0.14;
        while (unthrownMass >= clusterSize * l) {
            double ang = Rand01() * 2 * 3.141592653589793;
            double dist = std::sqrt(Rand01());
            double px = std::cos(ang) * dist, py = std::sin(ang) * dist;
            double vx = ovx * (0.5 + Rand01() * 0.6) + px * speed;
            double vz = ovz * (0.4 + Rand01() * 0.8) + py * speed;
            double m = std::min<double>(clusterSize, 2500.0 - static_cast<double>(crumbs.size()));
            if (m >= 2) {
                crumbs.push_back({MakeCrumbShape(m), ox + px * radius, oz + py * radius, vx * 0.32, vz * 0.32});
            }
            unthrownMass -= clusterSize * l;
            clusterSize = static_cast<int>(std::floor(2 + std::pow(Rand01(), 2) * 13));
        }
    }
    void StepCrumbs(double dt, double hx, double hz, double hvx, double hvz) {
        seconds += dt;
        const double u = 1.6;
        std::vector<Crumb> keep;
        keep.reserve(crumbs.size());
        for (auto& r : crumbs) {
            double i = r.z;
            double a = std::max(0.0, 1 - ((r.x - hx) * (r.x - hx) + (i - hz) * (i - hz)) / 3600) / 2;
            double wob = u * std::sin(seconds * 2.4);
            r.vx += (hvx * a + wob - r.vx) * u * dt;
            r.vz += ((hvz * a - r.vz) * u - 780) * dt;
            r.x += r.vx * dt;
            r.z += r.vz * dt;
            int ai = static_cast<int>(std::round(r.x));
            bool dead = false;
            if (Has(ai) && i < floor_[ai] - 8) {
                r.x = ai < width / 2 ? -4 : width + 3;
                r.vx *= -0.2;
            } else if (Has(ai) && r.vz < 0 && r.z < floor_[ai] + depth[ai]) {
                Heap(1.3 * 0.6, Clamp(ai, 11, width - 12), 9, 1);
                dead = true;
            }
            if (!dead && r.z > -110) keep.push_back(r);
        }
        crumbs = std::move(keep);
    }
    bool Round(double dt) {
        int first = -1, last = -1;
        for (int i = 0; i < width; i++) if (loose[i] > 0) { if (first < 0) first = i; last = i; }
        if (first < 0) return false;
        for (int i = first; i <= last; i++) loose[i] = std::max(0.0, loose[i] - dt * 4);
        int steps = static_cast<int>(std::round(dt * 240));
        for (int s = 0; s < steps; s++) {
            for (int i = std::max(1, first - 1); i <= std::min(last, width - 3); i++) {
                double sMax = std::max(loose[i], loose[i + 1]);
                int hi = depth[i] > depth[i + 1] ? i : i + 1;
                int lo = 2 * i + 1 - hi;
                double mv = (depth[hi] - depth[lo]) * 0.2 * sMax;
                if (mv > 0.05) loose[lo] = std::max(loose[lo], sMax * 0.9);
                mass[lo] += Cut(hi, depth[hi] - mv);
                depth[lo] += mv;
            }
        }
        return true;
    }
    void BuildUp(double dt) {
        double k = 1 - std::exp(-dt / 38);
        for (int i = 0; i < width; i++) Add(i, std::max(0.0, fullDepth[i] - depth[i]) * k, 1);
    }
};

// ------------------------------------------------------------------ profiles (76cab7ed)
struct BoxPeak { double at, a, b; };
static const BoxPeak kBoxPeaks[] = {{0.13, 0.27, 50}, {0.43, 0.28, 68}, {0.79, 0.33, 82}};
// S(x, w, stage) - snow depth on the composer top edge
static double BoxProfile(double x, double w, double stage) {
    std::vector<double> vals;
    for (auto& pk : kBoxPeaks) {
        double t = x / w - pk.at;
        vals.push_back(pk.b * (1 - std::pow(t / pk.a, 2)));
    }
    double r = LogSumExp(vals, 15);
    double n = (r + (44 + 4 * std::sin(x / 41 + 0.4) + 4 * std::sin(x / 97 + 2.6) - r) * 0.55 * (1 - stage)) * std::pow(stage, 0.8);
    return n * EdgeProfile(std::min(x, w - 1 - x), 12 + n * 1.1);
}
struct GroundPeak { double at, a, b, c, d, e, f, g, h, i, j; };
static const GroundPeak kGroundPeaks[] = {
    {0.04, 0.155, 0.22, 0.135, -0.2, 0.026, 0.034, 0.22, 0.95, 0.2, 0.006},
    {0.335, 0.062, 0.13, 0.075, 0.9, 0.016, 0.012, 0.11, 0.95, 0.1, 0.007},
    {0.425, 0.037, 0.06, 0.05, 0.3, 0.008, 0.008, 0.17, 0.8, 0.045, 0.005},
    {0.56, 0.006, 0.1, 0.1, 3, 0, 1, 0.24, 0.45, 0.08, 0.07},
    {0.795, 0.128, 0.115, 0.2, 0.72, 0.03, 0.027, 0.19, 1.05, 0.26, 0.005},
    {0.972, 0.19, 0.14, 0.16, 0.12, -0.017, 0.03, 0.13, 0.85, 0.16, 0.009},
};
// C(x, w) - ground drift profile
static double GroundProfile(double x, double w) {
    std::vector<double> vals;
    for (auto& pk : kGroundPeaks) {
        double n = x / w - pk.at;
        double i = n < 0 ? pk.b : pk.c;
        vals.push_back(0.85 * pk.a * std::exp(-std::pow(n / i, 2)));
    }
    return (1.39 * (0.032 + LogSumExp(vals, 0.011))) / 0.23;
}
// w(e, t, n, r) - ground occlusion peaks added into e[] (76cab7ed)
static void GroundPeaksAdd(std::vector<double>& e, double t, const std::vector<double>& n, double r) {
    int i = static_cast<int>(n.size());
    if (i <= 0) return;
    for (auto& a : kGroundPeaks) {
        double o = std::max(0.0, n[std::min(i - 1, static_cast<int>(std::floor(a.at * i)))] - t) / r;
        double s = i * (a.at + a.e * std::sin(o / a.f) - a.d * o);
        double c = a.h / (1 + std::pow(o / a.i, 3));
        double l = i * a.g;
        double aa = i * a.j * (1 + o * 9);
        double end = std::min<double>(i, s + l);
        for (int u = std::max(0, static_cast<int>(std::ceil(s))); u < end; u++) {
            if (u < 0 || u >= static_cast<int>(e.size())) continue;
            double dd = 1 - (u - s) / l;
            e[u] += c * dd * (0.6 + 0.4 * dd) * std::min(1.0, (u - s) / aa);
        }
    }
}
// E() smoothing spline (76cab7ed)
static void SplineSmooth(std::vector<double>& e, const std::vector<double>& t) {
    int n = static_cast<int>(e.size());
    if (n < 3) return;
    std::vector<double> nn(n, 0.0);
    for (int i = 2; i < n; i++) nn[i] = 2 * nn[i - 1] - nn[i - 2] + t[i - 1];
    std::vector<double> r(n);
    for (int i = 0; i < n; i++) r[i] = e[i] + nn[i];
    auto slope = [&](int a2, int b2) { return (r[b2] - r[a2]) / static_cast<double>(b2 - a2); };
    std::vector<int> idx(n, 0);
    for (int a = 1; a < n; a++) {
        int o = a - 1;
        while (o > 0 && slope(idx[o], o) > slope(o, a)) o = idx[o];
        idx[a] = o;
    }
    for (int a = n - 1; a >= 1; a--) {
        int o = idx[a];
        for (int s2 = o + 1; s2 < a; s2++) e[s2] = r[o] + slope(o, a) * (s2 - o) - nn[s2];
    }
}

// ------------------------------------------------------------------ pile cursor (D in 76cab7ed)
struct Pile;
using PileProfileFn = double (*)(double x, double w, double stage);

class Pile {
public:
    int width = 0;
    std::vector<double> depth, fallSpeed, cutTo, stage, scale, fullDepth;
    std::vector<std::vector<double>> depthByStage;

    Pile() = default;
    Pile(int e_, PileProfileFn n_, const Pile* prev = nullptr) { Init(e_, n_, prev); }

    void Init(int e_, PileProfileFn n_, const Pile* prev) {
        // Snapshot the previous pile first: callers pass &this when refitting.
        std::vector<double> prevStage, prevScale;
        int prevWidth = 0;
        if (prev) { prevStage = prev->stage; prevScale = prev->scale; prevWidth = prev->width; }
        width = e_;
        depth.assign(width, 0.0);
        fallSpeed.assign(width, 0.0);
        cutTo.assign(width, std::numeric_limits<double>::infinity());
        auto mapX = [&](double t) { return (t * prevWidth) / (e_ ? e_ : 1); };
        stage.resize(width); scale.resize(width);
        for (int idx = 0; idx < width; idx++) {
            double ex = mapX(idx);
            double cur = 0;
            if (prev) {
                int i0 = static_cast<int>(std::floor(ex));
                double v0 = (i0 >= 0 && i0 < prevWidth) ? prevStage[i0] : 0;
                double v1 = (i0 + 1 >= 0 && i0 + 1 < prevWidth) ? prevStage[i0 + 1] : v0;
                cur = Lerp(v0, v1, ex - std::floor(ex));
            }
            stage[idx] = cur;
            int si = static_cast<int>(std::floor(ex));
            scale[idx] = (prev && si >= 0 && si < prevWidth) ? prevScale[si] : 1.0;
        }
        depthByStage.resize(width);
        for (int x = 0; x < width; x++) {
            depthByStage[x].assign(33, 0.0);
            for (int rr = 1; rr <= 32; rr++)
                depthByStage[x][rr] = std::max(depthByStage[x][rr - 1] + 1e-4, n_(x, width, rr / 32.0));
        }
        fullDepth.resize(width);
        for (int x = 0; x < width; x++) fullDepth[x] = depthByStage[x][32];
        RoundDugSnow();
        Grow(0);
    }
    double Peak(int from = 0, int to = -1) const {
        if (to < 0) to = width;
        double m = 1.0;
        for (int i = std::max(0, from); i < std::min(width, to); i++) m = std::max(m, fullDepth[i]);
        return m;
    }
    template <typename Fn>
    void ScaleToward(Fn&& target, double dt, double tau) {
        double fast = 1 - std::exp(-dt / 0.04);
        double slow = 1 - std::exp(-dt / tau);
        bool changed = false;
        for (int a = 0; a < width; a++) {
            double o = Clamp(target(a), 1e-4, 1.0) - scale[a];
            changed = changed || (o > scale[a] * 0.02);
            scale[a] += o * (o < 0 ? fast : slow);
        }
        if (changed) RoundDugSnow();
    }
    void Grow(double e) {
        for (int t = 0; t < width; t++) {
            stage[t] += (32 - stage[t]) * e;
            int rr = std::min(31, static_cast<int>(std::floor(stage[t])));
            auto& n = depthByStage[t];
            depth[t] = scale[t] * (n[rr] + (n[rr + 1] - n[rr]) * (stage[t] - rr));
        }
    }
    void Dig(double x0, double x1, double handZ) {
        int lo = std::max(0, static_cast<int>(std::floor(x0)) - 14);
        int hi = std::min(width, static_cast<int>(std::ceil(x1)) + 14);
        bool any = false;
        for (int i = lo; i < hi; i++) if (depth[i] > std::max(0.5, handZ - 12)) { any = true; break; }
        if (handZ < -14 || !any) return;
        for (int r = 0; r < width; r++) {
            double i = std::max({x0 - 10 - r, r - x1 - 10, 0.0});
            i = std::max(0.0, handZ - 26) + 1.5 * (std::hypot(i, 9.0) - 9);
            if (i < depth[r]) cutTo[r] = std::min(cutTo[r], i);
        }
    }
    void Spare(double x, double radius, double z) {
        for (int r = 0; r < width; r++) {
            double i = std::max(0.0, std::abs(r - x) - radius);
            cutTo[r] = std::max(cutTo[r], z - 0.9 * i);
        }
    }
    template <typename Fn>
    void CaveIn(double dt, Fn&& throwFn) {
        int a = -1, b = -1;
        for (int i = 0; i < width; i++) if (std::isfinite(cutTo[i])) { if (a < 0) a = i; b = i; }
        if (a < 0) return;
        for (int s = a; s <= b; s++) {
            double c = depth[s] - cutTo[s];
            fallSpeed[s] += 4200 * dt;
            double l = std::min(c, (170 + fallSpeed[s]) * dt);
            if (l > 0) { throwFn(s, l, depth[s], c * 0.7); depth[s] -= l; }
            if (l >= c) { cutTo[s] = std::numeric_limits<double>::infinity(); fallSpeed[s] = 0; }
        }
        int end = std::min(width - 1, b + 50);
        for (int t = 0; t < 144; t++)
            for (int r = std::max(1, a - 50); r < end; r++)
                depth[r] = std::min(depth[r], (depth[r - 1] + depth[r + 1]) / 2 + 0.012);
        for (int e = 0; e < width; e++) Lower(e, depth[e]);
    }
    double Take(int col, double amount) {
        double t = std::min(amount, depth[col]);
        if (t <= 0) return 0;
        Lower(col, depth[col] - t);
        return t;
    }
    void Add(int col, double amount) {
        double head = fullDepth[col] * scale[col] - depth[col];
        stage[col] = 32;
        Lower(col, depth[col] + std::min(head, amount * std::min(1.0, head / 20)));
    }
    void RoundDugSnow() {
        std::vector<double> target(width);
        for (int i = 0; i < width; i++) target[i] = 32 / (fullDepth[i] * scale[i] * 24);
        auto st = stage;
        SplineSmooth(st, target);
        stage = st;
    }
    void Lower(int col, double targetDepth) {
        auto& n = depthByStage[col];
        double r = targetDepth / scale[col];
        int i = std::min(31, static_cast<int>(std::floor(stage[col])));
        while (i > 0 && n[i] > r) i--;
        stage[col] = i + std::max(0.0, (r - n[i]) / (n[i + 1] - n[i]));
        depth[col] = targetDepth;
    }
};

// profile adapters with captured width (BoxProfile needs w; we bake it into lambdas via static thread_local)
static thread_local int g_profileWidth = 0;
static double BoxProfileAdapter(double x, double, double stage) { return BoxProfile(x, g_profileWidth, stage); }
static thread_local std::vector<double> g_groundProfile;
static thread_local double g_groundDepthPx = 0;
static double GroundProfileAdapter(double x, double, double stage) {
    int i = static_cast<int>(x);
    double base = (i >= 0 && i < static_cast<int>(g_groundProfile.size())) ? g_groundProfile[i] : 0;
    return g_groundDepthPx * base * stage;
}

// ------------------------------------------------------------------ piles manager (O in 76cab7ed)
struct Grain {
    CrumbShape shape;
    double x = 0, y = 0, vx = 0, vy = 0, drag = 2.5, secondsLeft = 0;
};
struct Pt2 { double x = 0, y = 0; };

class Piles {
public:
    Pile onBox, ground;
    std::vector<Grain> grains;
    double groundDepth = 0;
    Pt2 hand{0, 0};
    double handVx = 0, handVy = 0, handAt = 0;
    double unthrownArea = 0;

    void FitBox(int w) {
        g_profileWidth = w;
        onBox.Init(w, &BoxProfileAdapter, &onBox);
    }
    void FitGround(int w, int pageH) {
        int n = static_cast<int>(std::round(pageH * 0.23));
        if (w == ground.width && n == static_cast<int>(groundDepth)) return;
        groundDepth = n;
        g_groundProfile.resize(w);
        for (int i = 0; i < w; i++) g_groundProfile[i] = GroundProfile(i, w);
        g_groundDepthPx = n;
        ground.Init(w, &GroundProfileAdapter, &ground);
    }
    // layout: aboveBox / belowContent in CSS px (no recents in Dia)
    void KeepWithin(double aboveBox, double belowContent, double dt, bool recentInput) {
        double l = (aboveBox - 20) / onBox.Peak();
        onBox.ScaleToward([&](int) { return l; }, dt, 10);
        double u = belowContent < 24 ? 0 : std::min(1.0, (belowContent - 12) / ground.Peak());
        ground.ScaleToward([&](int) { return u; }, dt, recentInput ? std::numeric_limits<double>::infinity() : 20);
    }
    void Grow(double dt, double elapsed) {
        double n = Clamp(elapsed - 8.0, 0.0, dt);
        onBox.Grow(1 - std::exp(-dt / 360));
        ground.Grow(1 - std::exp(-n / 1080));
    }
    void Dig(double prevX, Pt2 cur, double timeMs, Pt2 boxOrigin, double pageHeight, std::optional<double> pushedX) {
        double c = std::max(4.0, timeMs - handAt);
        auto vel = [&](double curV, double delta) {
            if (c > 200) return 0.0;
            return curV + (Clamp(delta / c * 1e3, -1500, 1500) - curV) * (1 - std::exp(-c / 30));
        };
        handVx = vel(handVx, cur.x - hand.x);
        handVy = vel(handVy, cur.y - hand.y);
        hand = cur; handAt = timeMs;
        double r = std::min(prevX, cur.x), t = std::max(prevX, cur.x);
        double inf = std::numeric_limits<double>::infinity();
        onBox.Dig(std::min(r - boxOrigin.x, pushedX.value_or(inf)),
                  std::max(t - boxOrigin.x, pushedX.value_or(-inf)),
                  boxOrigin.y - cur.y + (pushedX.has_value() ? 14 : 0));
        ground.Dig(r, t, pageHeight - cur.y);
    }
    template <typename InsideFn>
    void Step(double dt, double elapsed, Pt2 boxOrigin, double pageHeight, InsideFn&& inside) {
        double a = std::min(dt, 1.0 / 30);
        onBox.CaveIn(a, [&](int col, double amt, double depthAt, double frac) {
            Throw(amt, {boxOrigin.x + col, boxOrigin.y - 7 - depthAt}, frac);
        });
        ground.CaveIn(a, [&](int col, double amt, double depthAt, double frac) {
            Throw(amt, {static_cast<double>(col), pageHeight - depthAt}, frac);
        });
        std::vector<Grain> keep;
        for (auto& g : grains) {
            g.vx += (34 * std::sin(g.y / 37 + elapsed * 1.7) - g.vx) * g.drag * a;
            g.vy += ((26 * std::sin(g.x / 43 - elapsed) - g.vy) * g.drag + 430) * a;
            g.x += g.vx * a; g.y += g.vy * a;
            g.secondsLeft -= a;
            if (g.secondsLeft > 0 && !inside(g.x, g.y)) keep.push_back(g);
        }
        grains = std::move(keep);
    }
    void Throw(double amount, Pt2 at, double frac) {
        double speed = std::hypot(handVx, handVy);
        unthrownArea += amount * 0.14;
        while (unthrownArea > 0 && grains.size() < 7000) {
            int cnt = static_cast<int>(std::floor(1 + std::pow(Rand01(), 3) * 12));
            double s = 0.2 + Rand01() * 0.6;
            double y = at.y + Rand01() * frac;
            double vx = handVx * s + (at.x - hand.x) * 1.1 + (Rand01() - 0.5) * 70;
            double vy = std::min(0.0, handVy) * s - (50 + speed * 0.36) * (0.25 + Rand01() * 0.75);
            auto shape = MakeCrumbShape(cnt);
            if (shape.size >= 0 && cnt >= 2) {
                grains.push_back({shape, at.x, y, vx * 0.32, vy * 0.32,
                                  cnt < 3 ? 4 + Rand01() * 4 : 2.2 + Rand01() * 0.5,
                                  0.32 + Rand01() * 0.4 + Rand01() * 0.11});
            }
            unthrownArea -= cnt * 5;
        }
        unthrownArea = std::min(unthrownArea, 0.0);
    }
};

// ------------------------------------------------------------------ shared ball helpers (754cdf3a)
struct Ball;
struct CarriedState { double lean = 0, spin = 0; };
struct CarryingState { bool held = false; double secondsDown = 0; };
struct RidingState { double lean = 0, seconds = 0; };
struct TexCache {
    std::string key;
    std::vector<uint8_t> px;
    int size = 0;
    bool empty = true;
};

struct Ball {
    double x = 0, z = 0, vx = 0, vz = 0;
    double mass = 0, angle = 0, flatness = 0;
    double secondsAsHead = 0, secondsFaceless = 0;
    double settled = 0;
    Pt2 gaze{0, 0};
    std::shared_ptr<Ball> on;
    std::shared_ptr<Ball> mergingInto;
    std::optional<CarriedState> carried;
    std::optional<CarryingState> carrying;
    std::optional<RidingState> riding;
    bool grounded = false, wedged = false, hasScarf = false, counted = false;
    TexCache tex;
};

static double BallRadius(const Ball& b) { return std::sqrt(b.mass / 1.6 / 3.141592653589793); }
static double BallRadiusMass(double mass) { return std::sqrt(mass / 1.6 / 3.141592653589793); }
// f(e, n) contact distance (754cdf3a)
static double ContactDist(const Ball& e, const Ball& n) {
    const Ball& higher = e.z > n.z ? e : n;
    double settled = higher.settled;
    return (BallRadius(e) + BallRadius(n)) * Lerp(0.88, 0.81, settled);
}
// L(ball) stack chain root-first
static std::vector<std::shared_ptr<Ball>> StackChain(const std::shared_ptr<Ball>& b) {
    std::vector<std::shared_ptr<Ball>> chain{b};
    for (auto cur = b->on; cur; cur = cur->on) {
        bool exists = false;
        for (auto& x : chain) if (x == cur) { exists = true; break; }
        if (exists) break;
        chain.insert(chain.begin(), cur);
    }
    return chain;
}
// R(e) total stack height above ball
static double StackHeight(const std::shared_ptr<Ball>& e) {
    double sum = 0;
    for (auto& t : StackChain(e)) if (t->on) sum += ContactDist(*t, *t->on);
    return sum;
}
// T(e, t) settle flatten {at, a} (754cdf3a)
struct SettleInfo { double at, a; };
static SettleInfo SettleOf(const Ball* e, const Ball* other) {
    if (!e || !e->settled || !other) return {-2, 1};
    double n = BallRadius(*e);
    double r = (n + BallRadius(*other)) * 0.87;
    double t = (std::pow(BallRadius(*other), 2) - r * r - n * n) / (2 * r * n);
    return {std::min(-0.3, t), 1 - 0.5 * e->settled};
}
// W(e, t, n) separate balls, returns approach speed (754cdf3a)
static double SeparateBalls(Ball& e, Ball& t, double n) {
    double r = std::hypot(e.x - t.x, e.z - t.z);
    if (!r || r >= n) return 0;
    double i = (e.x - t.x) / r, j = (e.z - t.z) / r;
    double a = std::max(0.0, -e.vx * i - e.vz * j);
    e.x = t.x + i * n; e.z = t.z + j * n;
    e.vx += a * i; e.vz += a * j;
    return a;
}
// I(e, t, angle) place e on top of t (754cdf3a)
static void PlaceOn(Ball& e, const Ball& t, double ang) {
    double r = ContactDist(e, t);
    e.x = t.x + std::sin(ang) * r;
    e.z = t.z + std::cos(ang) * r;
    e.vx = 0; e.vz = 0;
}
// se(t, n, r, i) carried lean update (754cdf3a)
static void UpdateCarried(Ball& t, Ball& n, double r, double dt) {
    if (!t.carried) t.carried = CarriedState{std::atan2(t.x - n.x, t.z - n.z), 0};
    auto& a = *t.carried;
    double target = r + (n.carried ? n.carried->lean : 0) * 0.55;
    a.spin += ((target - a.lean) * 170 - a.spin * 8) * dt;
    a.lean = Clamp(a.lean + a.spin * dt, -0.55, 0.55);
    PlaceOn(t, n, a.lean);
    t.vx = n.vx * 0.9;
    t.vz = n.vz;
}
// ce(e, t, n) merge transfer (754cdf3a)
static void MergeTransfer(Ball& e, Ball& t, double dt) {
    double r = e.mass < 30 ? e.mass : e.mass * 11 * dt;
    e.mass -= r; t.mass += r;
    e.x += (t.vx * 0.6 + (t.x - e.x) * 2) * dt;
}

// ------------------------------------------------------------------ plow (ie in 754cdf3a)
class Plow {
public:
    double mass = 0, way = 1, back = 0, halfWidth = 0, height = 0, depthAhead = 0, lumpShift = 0, strain = 0, jolt = 0, squash = 0;
    Drift* drift = nullptr;
    std::vector<double> depth;

    explicit Plow(Drift* d = nullptr) : drift(d) {}
    void Bind(Drift* d) { drift = d; depth.assign(d ? d->width : 0, 0.0); }
    void Clear() {
        std::fill(depth.begin(), depth.end(), 0.0);
        mass = 0; height = 0; halfWidth = 0;
    }
    void LetGo() {
        if (!mass || !drift) return;
        for (int i = 0; i < static_cast<int>(depth.size()) && i < drift->width; i++)
            drift->Add(i, std::max(0.0, depth[i] - drift->depth[i]), 1.2);
        Clear();
    }
    void Touch(Pt2 p, Pt2 delta, double speed) {
        if (!drift) return;
        bool heavy = mass > 40;
        if (p.y < (heavy ? -20 : -9) || p.y > 38) { LetGo(); return; }
        if (!heavy && -delta.y > std::abs(delta.x) * 1.5) { Dent(p); return; }
        if ((p.x - back) * way < -5) LetGo();
        if (!mass) {
            way = delta.x < 0 ? -1 : 1;
            back = p.x - delta.x;
            depthAhead = std::min(8.0, drift->DepthAt(p.x + way * 8));
        }
        double forward = (p.x - back) * way;
        if (forward > 0) PlowRun(p, forward, std::min(1100.0, speed));
    }
    void Dent(Pt2 p) {
        double added = 0;
        drift->Around(p.x, 11, [&](int r) {
            double k = (r - p.x) / 5.6;
            added += 2.5 * drift->Pack(r, p.y + std::pow(k, 4) - drift->floor_[r]);
        });
        strain += added;
        if (strain > 80) {
            strain = 0;
            drift->Spray(7, p.x, p.y + 7, 0, 70, 6, 40);
        }
    }
    void PlowRun(Pt2 p, double forward, double speed) {
        Drift& a = *drift;
        double o = way, s = halfWidth, c = height;
        double l = std::max(0.0, std::min(forward - 7, 30 - mass * 0.4));
        double gained = 0;
        a.Around(p.x, 12, [&](int col) {
            double kk = col - p.x;
            gained += a.Cut(col, std::max(0.9, l - a.floor_[col]) + kk * kk * 0.22);
        });
        back = p.x;
        lumpShift += forward * 0.16;
        mass += gained * std::max(0.0, 1 - mass / 1100);
        if (!mass) return;
        double front = p.x + o * s * 1.8;
        depthAhead += (std::min(8.0, a.DepthAt(front + o * 4)) - depthAhead) * forward * 0.03;
        double shed = mass * forward * 0.035 * std::pow(Clamp((speed - 450) / 650, 0.0, 1.0), 2);
        mass -= shed;
        a.Spray(shed, p.x + o * s, c, o * speed * 0.6, 70 + speed * 0.2, 4, 40);
        if (o > 0 ? front > a.width : front < 0) {
            double edge = o > 0 ? a.width : 0;
            double drop = std::min(mass, forward * (3 + mass / std::max(8.0, (edge - p.x) * o)));
            mass -= drop;
            a.Spray(drop, edge + o * 10, c * 0.35, o * std::min(150.0, 30 + speed / 2), 0, 6, 14);
        }
        strain += gained + (forward * mass) / 250;
        if (strain > 80) {
            double nn = 0.3 + std::min(0.7, mass / 900);
            strain = Rand01() * 45;
            jolt = 1;
            a.Spray(5 + nn * 12, p.x + o * s * 1.4, c * 0.9 + 1, o * (speed * 1.15 + 30), 75, 3, 25);
        }
        if (mass < 0.01) Clear();
    }
    bool Shape(double dt) {
        jolt *= std::exp(-14 * dt);
        squash += (jolt - squash) * (1 - std::exp(-30 * dt));
        if (!mass || !drift) return false;
        double e = std::min(1.0, mass / 30);
        double r = std::sqrt(mass * 0.2);
        height = (depthAhead * 0.75 * e + r) * (1 - 0.1 * squash);
        halfWidth = (4 * e + r * 1.25) * (1 + 0.08 * squash);
        double center = back + way * (2 + halfWidth);
        std::fill(depth.begin(), depth.end(), 0.0);
        if (static_cast<int>(depth.size()) != drift->width) depth.assign(drift->width, 0.0);
        drift->Around(center, halfWidth, [&](int col) {
            double aa = std::pow(std::max(0.0, 1 - std::pow(std::abs((col - center) / halfWidth), 2.3)), 0.6);
            double o = (col - center) * way - lumpShift;
            double s1 = std::abs(std::sin(o / 3.7 + std::sin(o / 7.3)));
            double o2 = std::abs(std::sin(o / 1.45 + 1.7 * std::sin(o / 4.1)));
            double lump = (1.9 * s1 + 0.8 * o2 - 1.5) * std::min(1.0, r / 7);
            double edge = std::min(col, drift->width - 1 - col);
            depth[col] = (height * aa + lump * std::sqrt(std::max(0.0, aa))) * EdgeProfile(edge, 12);
        });
        return squash > 0.01;
    }
};

// ------------------------------------------------------------------ plop (B in 754cdf3a)
struct Plop {
    std::vector<std::shared_ptr<Ball>> balls;
    double slumped = 0, secondsLanded = 0, fallSpeed = 0;
    double middle = 0, radius = 0, reach = 0, ground = 0;
    Drift* drift = nullptr;
    Pile* pile = nullptr;

    Plop() = default;
    Plop(const std::vector<std::shared_ptr<Ball>>& src, Drift* d, Pile* p) : drift(d), pile(p) {
        balls = src;
        double span = src.back()->x - src.front()->x;
        double a = Clamp(src.front()->vx, -300, 300) / 9;
        middle = Clamp(src.front()->x + span + a, 44, d->width - 44);
        radius = 0;
        for (auto& b : src) radius = std::max(radius, BallRadius(*b));
        reach = radius * 3.2;
        ground = TopAt(middle);
    }
    double TopAt(double x) const {
        int i = static_cast<int>(std::round(x));
        double pileDepth = (pile && i >= 0 && i < static_cast<int>(pile->depth.size())) ? pile->depth[i] : 0;
        return pileDepth + Lerp(drift->DepthAt(x), 7, std::min(1.0, pileDepth / 30));
    }
    bool Step(double dt) {
        if (!secondsLanded) {
            if (balls[0]->z - BallRadius(*balls[0]) > TopAt(balls[0]->x) + 2) {
                fallSpeed += 1100 * dt;
                for (auto& b : balls) b->z -= fallSpeed * dt;
                return true;
            }
            Splash();
        }
        secondsLanded += dt;
        double e = secondsLanded;
        double n = 1 - (1 + 7.8 * e) * std::exp(-9 * e);
        double t = 0;
        for (size_t i = 0; i < balls.size(); i++) t += BallRadius(*balls[i]) * std::pow(0.85, static_cast<double>(i));
        Heap(t * (n - slumped));
        slumped = n;
        return e < 1;
    }
    void Splash() {
        for (double sgn : {-1.0, 1.0}) {
            drift->Spray(radius * 26, middle + sgn * radius * 1.3, TopAt(middle) + radius * 0.8, sgn * 520, 560, 8, 170);
        }
    }
    void Heap(double amount) {
        drift->Around(middle, reach, [&](int o) {
            double k = (o - middle) / reach;
            double s = amount * std::pow(1 - k * k, 2) * EdgeProfile(std::min(o, drift->width - 1 - o), 40);
            double c = s * Smoothstep(8, 22, pile->depth[o]);
            double l = 1 - Smoothstep(38, 60, drift->depth[o]);
            pile->Add(o, c);
            drift->Add(o, (s - c) * l, 0.6);
        });
    }
};

// tug (H in 754cdf3a)
struct Tug {
    double seconds = 0, lean = 0;
    bool atEnd = false;
    std::vector<std::shared_ptr<Ball>> stack;
    Pt2 from{};
    double giveX = 0;
    std::optional<Pt2> pointerFrom;
    Tug() = default;
    Tug(const std::vector<std::shared_ptr<Ball>>& st, Ball& b) : stack(st), from{b.x, b.z} {
        giveX = std::min(2.0 * 0.75, BallRadius(b) / 2);
    }
    bool IsOver() const { return atEnd || seconds > 0.06; }
    Pt2 Step(double dt, Pt2 pointer, double width) {
        if (!pointerFrom) pointerFrom = pointer;
        double a = pointer.x - pointerFrom->x;
        double n = pointer.y - pointerFrom->y;
        if (seconds || std::abs(a) > 2 || std::abs(n) > 2) seconds += dt;
        double t = std::tanh(a / 2);
        double x = from.x + t * giveX;
        lean = -t * 0.26;
        atEnd = seconds > 0 && std::min(x, width - x) < 70;
        return {x, from.y + Clamp(n, -2, 2)};
    }
};

static constexpr double kMaxMass = 5300;  // U in 754cdf3a

// ------------------------------------------------------------------ snowballs (le in 754cdf3a)
class Balls {
public:
    std::vector<std::shared_ptr<Ball>> all;
    std::vector<std::shared_ptr<Plop>> plops;
    bool ploppedInHand = false;
    double pushWay = 1;
    Drift* drift = nullptr;
    Pile* pile = nullptr;
    std::shared_ptr<Ball> held, pushed;
    std::optional<Tug> tug;

    Balls() = default;
    Balls(Drift* d, Pile* p) : drift(d), pile(p) {}

    void TakeFrom(Balls& other) {
        all = other.all;
        double dn = drift->width - other.drift->width;
        double t = std::max(1.0, other.drift->width - 80.0);
        for (auto& r : all) r->x += dn * Clamp((r->x - 40) / t, 0.0, 1.0);
    }
    std::shared_ptr<Ball> Make(Pt2 pos, double vx, double vz, double m, double flatness) {
        auto b = std::make_shared<Ball>();
        b->x = pos.x; b->z = pos.y; b->vx = vx; b->vz = vz;
        b->mass = m; b->angle = Rand01() * 6; b->flatness = flatness;
        all.push_back(b);
        if (static_cast<int>(all.size()) > 12) Burst(all.front(), 0);
        return b;
    }
    std::shared_ptr<Ball> Near(Pt2 p, double dist) const {
        std::shared_ptr<Ball> found;
        for (auto& r : all) if (std::hypot(r->x - p.x, r->z - p.y) < BallRadius(*r) + dist) found = r;
        return found;
    }
    bool IsSlumpingAt(double x) const {
        for (auto& p : plops) if (std::abs(p->middle - x) < p->radius * 4) return true;
        return false;
    }
    void Push(std::shared_ptr<Ball> b, double way) { pushed = b; pushWay = way; }
    void Hold(std::shared_ptr<Ball> b) {
        tug = TugOn(b);
        held = b;
        CarryUpdate(0, b);
    }
    bool IsPlanted(const std::shared_ptr<Ball>& e) const { return e != held && Carries(e); }
    void Drop() {
        ploppedInHand = false;
        if (held && held->mass < 20) Burst(held, 0);
        held.reset();
    }
    void SinkWithPile(const std::vector<double>& before) {
        std::vector<double> shift(all.size(), 0);
        for (size_t i = 0; i < all.size(); i++) {
            auto root = StackChain(all[i])[0];
            int n = static_cast<int>(std::round(root->x));
            if (!root->grounded || !drift->Has(n)) continue;
            double s = std::min(root->z - BallRadius(*root), (n >= 0 && n < static_cast<int>(before.size())) ? before[n] : 0);
            shift[i] = std::max(0.0, s - ((n >= 0 && n < static_cast<int>(pile->depth.size())) ? pile->depth[n] : 0));
        }
        for (size_t i = 0; i < all.size(); i++) all[i]->z -= shift[i];
    }
    void WobbleHeads(double dir) {
        for (auto& t : all)
            if (t->secondsAsHead && !t->carried && !t->riding)
                t->riding = RidingState{dir * 0.1, -0.36};
    }
    void FollowHand(Pt2 e, Pt2 handPos, Pt2 delta) {
        if (pushed) {
            auto o = pushed;
            double r = BallRadius(*o);
            bool zone = e.y > -20 && e.y < o->z + r + 40;
            bool nearPush = std::abs((o->x - e.x) * pushWay + 10) < r + 32;
            if (!held && o->mass && o->z > -6 && zone && nearPush) return;
            pushed.reset();
        }
        if (held || std::abs(delta.x) <= std::abs(delta.y) || e.y < -9) return;
        double a = (delta.x > 0) ? 1 : -1;
        std::shared_ptr<Ball> found;
        for (auto& r : all) {
            double rad = BallRadius(*r);
            double off = (r->x - handPos.x) * a;
            if (!r->on && !Carries(r) && r->grounded && e.y > r->z - rad - 20 && e.y < r->z + rad &&
                off > 0 && off < rad + 3 + std::abs(delta.x)) { found = r; break; }
        }
        Push(found, a);
    }
    bool Step(double dt, Pt2 pointer, double pageHeight) {
        std::vector<Pt2> before;
        for (auto& b : all) before.push_back({b->x, b->z});
        if (!held && !(tug && tug->seconds)) tug.reset();
        if (!tug && held) tug = TugOn(held);
        Pt2 target = tug ? tug->Step(dt, pointer, drift->width) : pointer;
        int steps = std::max(1, static_cast<int>(std::ceil(dt * 240)));
        double sub = dt / steps;
        for (int s = 0; s < steps; s++) {
            for (auto& c : all) {
                if (c->mergingInto && c->mergingInto->mass) {
                    MergeTransfer(*c, *c->mergingInto, sub);
                } else if (c->mass && (c == held || !(c->carried || c->riding))) {
                    c->mergingInto.reset();
                    Move(*c, sub, target, pageHeight);
                }
            }
        }
        StepPlops(dt);
        bool changed = false;
        for (size_t i = 0; i < all.size() && i < before.size(); i++) {
            auto& e = all[i];
            if (e->flatness > 0.01 || e->mergingInto || e->carrying || e->riding ||
                std::hypot(e->x - before[i].x, e->z - before[i].y) > dt) changed = true;
        }
        std::vector<std::shared_ptr<Ball>> keep;
        for (auto& e : all) if (e->mass && (e->z > -1200 || StackChain(e)[0] == held)) keep.push_back(e);
        all = std::move(keep);
        Settle(dt);
        RidingUpdate(dt);
        CarryUpdate(dt, held);
        for (auto& a : all)
            if (a->grounded && IsPlanted(a)) pile->Spare(a->x, BallRadius(*a) + 8, a->z - BallRadius(*a) - 1);
        for (auto& a : all) {
            bool o = a->on && !Carries(a);
            double s = 0;
            if (o && (a->secondsAsHead > 0 || BallRadius(*StackChain(a)[0]) >= 10.5))
                s = std::min(2.2, a->secondsAsHead + dt);
            changed = changed || (s != a->secondsAsHead);
            a->secondsAsHead = s;
            bool faceless = (a->wedged && std::hypot(a->vx, a->vz) < 25) || (o && !s);
            a->secondsFaceless = faceless ? a->secondsFaceless + dt : 0;
            a->hasScarf = s > 0 && ((a->on && a->on->on) || a->hasScarf);
            if (s && a->on) {
                a->mass += std::max(0.0, a->on->mass * 0.45 - a->mass) * 7 * dt;
                double tx = Clamp((pointer.x - a->x) / 60, -1, 1) - a->gaze.x;
                double tz = Clamp((pointer.y - (a->z + BallRadius(*a) / 4)) / 70, -1, 1) - a->gaze.y;
                changed = changed || (std::hypot(tx, tz) > 0.02);
                a->gaze.x += tx * 9 * dt;
                a->gaze.y += tz * 9 * dt;
            }
        }
        return changed || !plops.empty();
    }
    bool CountNewSnowman() {
        for (auto& stack : Snowmen()) {
            bool anyCounted = false;
            for (auto& b : stack) anyCounted = anyCounted || b->counted;
            if (anyCounted) continue;
            for (auto& b : stack) b->counted = true;
            return true;
        }
        return false;
    }
    std::vector<std::vector<std::shared_ptr<Ball>>> Snowmen() const {
        std::vector<std::vector<std::shared_ptr<Ball>>> out;
        for (auto& b : all) if (b->on && b->secondsAsHead) out.push_back(StackChain(b));
        return out;
    }
    std::optional<Tug> TugOn(const std::shared_ptr<Ball>& e) const {
        for (auto& stack : Snowmen()) {
            bool hit = false;
            for (size_t i = 0; i + 1 < stack.size(); i++) if (stack[i] == e) hit = true;
            if (hit) return Tug(stack, *e);
        }
        return std::nullopt;
    }
    void StepPlops(double dt) {
        if (tug && tug->IsOver()) { PlopStack(tug->stack); tug.reset(); }
        for (auto& t : all) {
            if (Carries(t)) continue;
            auto n = StackChain(t);
            bool heavy = t->on && t->on != held && BallRadius(*t) > BallRadius(*t->on) * 1.2 && t->on->mass > 0;
            bool faceless = t->secondsFaceless > 0.1;
            if (n.size() > 3 || heavy || faceless) PlopStack(n);
        }
        for (auto& st : Snowmen())
            if (!drift->Has(static_cast<double>(std::round(st[0]->x)))) PlopStack(st);
        for (auto& t : all) {
            if (t->mass >= kMaxMass) {
                t->mass = kMaxMass;
                if (t->grounded && !Carries(t)) PlopStack({t});
            }
        }
        std::vector<std::shared_ptr<Plop>> keep;
        for (auto& p : plops) if (p->Step(dt)) keep.push_back(p);
        plops = std::move(keep);
    }
    void PlopStack(const std::vector<std::shared_ptr<Ball>>& src) {
        std::vector<std::shared_ptr<Ball>> live;
        for (auto& b : src) if (b->mass) live.push_back(b);
        if (!live.empty()) {
            // JS copies ball values into the plop; originals are zeroed afterwards.
            auto copy = std::make_shared<Plop>();
            std::vector<std::shared_ptr<Ball>> clones;
            for (auto& b : live) clones.push_back(std::make_shared<Ball>(*b));
            *copy = Plop(clones, drift, pile);
            plops.push_back(copy);
        }
        for (auto& e : live) {
            e->mass = 0;
            if (e == held) { held.reset(); ploppedInHand = true; }
        }
    }
    bool Carries(const std::shared_ptr<Ball>& e) const {
        for (auto& t : all) if (t->on == e) return true;
        return false;
    }
    double ReachAbove(const Ball* e) const {
        for (auto& t : all)
            if (t->carried && t->on.get() == e) return ContactDist(*e, *t) + ReachAbove(t.get());
        return BallRadius(*e);
    }
    void Move(Ball& t, double dt, Pt2 target, double pageHeight) {
        Drift& a = *drift;
        double ox = t.x, oz = t.z;
        double c = BallRadius(t);
        bool heldBall = (&t == held.get());
        t.grounded = false;
        if (heldBall) {
            double u = 1700 / (1 + t.mass / 600);
            double f = 1.7 * std::sqrt(u);
            t.vx += ((target.x - t.x) * u - t.vx * f) * dt;
            t.vz += ((target.y - t.z) * u - t.vz * f) * dt;
        } else if (&t == pushed.get()) {
            double u = 1500 / (1 + t.mass / 1500);
            double push = std::max(0.0, (target.x - t.x) * pushWay + c + 3);
            t.vx += (pushWay * push * u - t.vx * 1.8 * std::sqrt(u)) * dt;
        } else {
            t.vx -= t.vx * 0.5 * dt;
        }
        t.vz -= 1500 * dt;
        t.x += t.vx * dt;
        t.z += t.vz * dt;
        t.flatness *= 1 - 7 * dt;
        if (heldBall && t.mass < 230 && std::abs(t.z) < 26) {
            a.Around(t.x, 22, [&](int col) {
                double k = (col - t.x) / 22;
                t.mass += a.Cut(col, a.depth[col] - 60 * dt * (1 - k * k), 0.4);
            });
        }
        int ri = static_cast<int>(std::round(t.x));
        if (a.Has(ri) && oz > a.floor_[ri] - 3) {
            MeetDrift(t, ri, dt, {ox, oz});
        } else {
            double above = ReachAbove(&t) - c;
            auto clampPos = [&](Pt2 p) {
                return Pt2{Clamp(p.x, 11.0, a.width - 12.0), Clamp(p.y, 14 - pageHeight - above, -14.0)};
            };
            auto ok = [&](Pt2 p) { Pt2 q = clampPos(p); return q.x == p.x && q.y == p.y; };
            if (heldBall && ok({t.x, t.z}) && !ok({ox, oz})) {
                t.x = ox; t.z = oz; t.vx = 0; t.vz = 0;
            }
            Pt2 cp = clampPos({t.x, t.z});
            Ball tmp{};
            tmp.x = cp.x; tmp.z = cp.y;
            if (SeparateBalls(t, tmp, c + 13) > 470 && !heldBall && !t.carrying) Burst(SoftSelf(t), 0);
        }
        MeetOthers(t, ox, dt);
        if (!t.carrying) t.angle += ((t.x - ox) / std::max(c, 6.0)) * (t.grounded ? 1 : 0.15);
    }
    void MeetDrift(Ball& t, int n, double dt, Pt2 prev) {
        Drift& a = *drift;
        double o = BallRadius(t);
        bool s = (&t != held.get());
        double moved = std::abs(t.x - prev.x);
        double surface = a.floor_[n] + a.PackedDepth(n) + o - 1;
        double limit = surface + (t.on ? 0 : std::min(pile->depth[n], std::max(0.0, prev.y - surface) + moved * 1.2));
        if (t.z < limit) {
            t.z = limit;
            t.grounded = true;
            bool rolling = !t.carrying && std::abs(t.vx) > 25;
            if (rolling) {
                double e = ((moved * 4) / o) * std::max(0.0, 1 - t.mass / 6000);
                a.Around(t.x, o, [&](int col) {
                    double k = (col - t.x) / o;
                    t.mass += pile->Take(col, e * (1 - k * k));
                });
            }
            if (s && !t.carrying && t.vz < -470) { Burst(SoftSelf(t), 0.45); return; }
            t.vz = 0;
            if (s) {
                double slope = a.floor_[std::min(a.width - 1, n + 1)] - a.floor_[std::max(0, n - 1)];
                t.vx -= Clamp(t.vx, -90 * dt, 90 * dt) + slope * 400 * dt;
            }
        }
        bool rolling = !t.carrying && std::abs(t.vx) > 25;
        double fcut = 0;
        a.Around(t.x, o, [&](int col) {
            double kk = col - t.x;
            double under = t.z - std::sqrt(std::max(0.0, o * o - kk * kk)) - a.floor_[col];
            if (rolling) fcut += a.Cut(col, std::max(0.25, under - 1), 0.5);
            else a.Pack(col, under + 1.5);
        });
        t.vx *= t.mass / (t.mass + fcut);
        t.mass += fcut;
    }
    std::shared_ptr<Ball> SoftSelf(Ball& t) {
        for (auto& b : all) if (b.get() == &t) return b;
        return nullptr;
    }
    void MeetOthers(Ball& e, double prevX, double dt) {
        bool selfFree = (&e != held.get());
        std::shared_ptr<Ball> skip = (e.on && e.on != held) ? held : nullptr;
        e.on.reset();
        bool wedged = false;
        for (auto& o : all) {
            if (o.get() == &e || o == skip || !e.mass || !o->mass || o->carried ||
                (o->carrying && o->carrying->held) || o->mergingInto) continue;
            double sx = e.x - o->x, sz = e.z - o->z;
            double dist = std::hypot(sx, sz);
            double u = ContactDist(e, *o);
            if (dist >= u || sz < -dist / 2) continue;
            if (selfFree && o != held && !e.carrying &&
                std::hypot(e.vx - o->vx, e.vz - o->vz) > 470) {
                Burst(o, 0); Burst(SoftSelf(e), 0); return;
            }
            if (!Shove(e, *o, u - dist)) {
                SeparateBalls(e, *o, u);
                wedged = wedged || (selfFree && sz > 0);
                if (selfFree && sz > 0.6 * dist && !Carries(o) && !o->wedged) {
                    e.x = prevX - sx * 6 * dt;
                    e.vx = 0; e.vz = 0;
                    e.on = o;
                }
            }
        }
        e.wedged = wedged && !e.on && !e.grounded;
    }
    bool Shove(Ball& e, Ball& t, double overlap) {
        double r = e.z - BallRadius(e) - (t.z - BallRadius(t));
        bool groundedPair = e.grounded || t.grounded;
        if (!(std::abs(r) < std::min(BallRadius(e), BallRadius(t)) * 0.9) || !groundedPair) return false;
        double dir = e.x < t.x ? -1 : 1;
        bool heavy = e.mass > t.mass * 3;
        bool active = (&e == held.get() || &e == pushed.get());
        auto tPtr = SoftSelf(t);
        bool planted = tPtr ? IsPlanted(tPtr) : false;
        if (planted && &e == pushed.get()) pushed.reset();
        if (planted || !heavy || e.carrying || tPtr == held || !(e.vx * dir < (active ? -20 : -90))) {
            // fall through to positional shove below
        } else {
            t.mergingInto = SoftSelf(e);
            t.on.reset();
            drift->Spray(14, t.x, t.z + 4, e.vx * 0.6, 80, 4, 45);
            return true;
        }
        double aShare = t.mass > e.mass * 3 ? 1 : t.mass / (e.mass + t.mass);
        double eShare = heavy ? 0 : aShare;
        bool ePlanted = IsPlanted(SoftSelf(e));
        if (planted != ePlanted) eShare = planted ? 1 : 0;
        double rel = std::min(0.0, (e.vx - t.vx) * dir);
        e.x += dir * overlap * eShare;
        t.x -= dir * overlap * (1 - eShare);
        e.vx -= dir * rel * eShare;
        t.vx += dir * rel * (1 - eShare);
        return true;
    }
    void Burst(std::shared_ptr<Ball> b, double frac) {
        if (!b) return;
        double r = BallRadius(*b);
        if (frac) drift->Heap(b->mass * frac, b->x, r * 2.1, 1.2);
        drift->Spray(b->mass * (1 - frac), b->x, b->z + 2, b->vx / 2, 110, r, 170);
        b->mass = 0;
    }
    void Settle(double dt) {
        std::vector<double> before(all.size());
        for (size_t i = 0; i < all.size(); i++) before[i] = StackHeight(all[i]);
        for (auto& i : all) {
            double target = (i->on || i->carrying) ? 1.0 : 0.0;
            i->settled += (target - i->settled) * 14 * dt;
        }
        for (size_t i = 0; i < all.size(); i++) all[i]->z += StackHeight(all[i]) - before[i];
    }
    void RidingUpdate(double dt) {
        for (auto& t : all) {
            if (t->riding && t->on && t->on->mass && t != held && t->riding->seconds < 1.3) {
                t->riding->seconds += dt;
                double ang = t->riding->lean * std::exp(-2.6 * t->riding->seconds) *
                             std::cos(12 * t->riding->seconds * t->riding->seconds);
                PlaceOn(*t, *t->on, ang);
            } else {
                t->riding.reset();
            }
        }
    }
    void CarryUpdate(double dt, const std::shared_ptr<Ball>& heldBall) {
        auto childrenOf = [&](const std::shared_ptr<Ball>& parent) {
            std::vector<std::shared_ptr<Ball>> out;
            for (auto& t : all) if (t->on == parent && t != heldBall) out.push_back(t);
            return out;
        };
        if (heldBall && !childrenOf(heldBall).empty())
            heldBall->carrying = CarryingState{true, 0};
        std::vector<std::shared_ptr<Ball>> placed;
        std::function<void(const std::shared_ptr<Ball>&, double)> place = [&](const std::shared_ptr<Ball>& parent, double leanBase) {
            for (auto& child : childrenOf(parent)) {
                bool seen = false;
                for (auto& p : placed) if (p == child) seen = true;
                if (seen) continue;
                placed.push_back(child);
                UpdateCarried(*child, *parent, leanBase, dt);
                place(child, leanBase);
            }
        };
        for (auto& c : all) {
            if (!c->carrying) continue;
            auto& l = *c->carrying;
            bool isHeld = (c == heldBall);
            bool thrown = l.held && !isHeld && std::hypot(c->vx, c->vz) > 1000;
            bool down = !isHeld && ((c->on || c->wedged) || c->grounded);
            l.held = isHeld;
            l.secondsDown = down ? l.secondsDown + dt : 0;
            if (down) c->vx *= std::exp(-22 * dt);
            if (thrown || l.secondsDown > 0.7 || childrenOf(c).empty() || c->riding) {
                c->carrying.reset();
            } else {
                double lean = Clamp(-c->vx / 900, -0.2, 0.2) + (isHeld && tug ? tug->lean : 0);
                place(c, lean);
            }
        }
        for (auto& c : all) {
            bool seen = false;
            for (auto& p : placed) if (p == c) seen = true;
            if (!seen) c->carried.reset();
        }
    }
};

// ------------------------------------------------------------------ controller (ue in 754cdf3a)
class Controller {
public:
    Pt2 pointer{0, 1000}, lastPointer{0, 1000}, hand{0, 1000};
    double speed = 0, gathered = 0;
    Drift* drift = nullptr;
    Pile* pile = nullptr;
    Plow bank;
    Balls balls;

    Controller() = default;
    Controller(Drift* d, Pile* p) : drift(d), pile(p), bank(d), balls(d, p) {}

    void Point(Pt2 p, bool reset) {
        pointer = p;
        if (reset) {
            bank.LetGo();
            balls.pushed.reset();
            hand = p;
            lastPointer = p;
        }
    }
    bool IsOverBall() const { return balls.Near(pointer, 0) != nullptr; }
    std::shared_ptr<Ball> BallUnderFinger() const {
        std::shared_ptr<Ball> best;
        double bestDist = 1e30;
        for (auto& b : balls.all) {
            double dist = std::max(0.0, std::hypot(b->x - pointer.x, b->z - pointer.y) - BallRadius(*b));
            if (dist < bestDist + 1e-9 && (dist < bestDist - 1e-9 || (best && b->z > best->z))) { best = b; bestDist = dist; }
        }
        return (best && bestDist < 14) ? best : nullptr;
    }
    bool CanGrab() const {
        bool deep = false;
        for (double off : {-20.0, 0.0, 20.0})
            deep = deep || drift->DepthAt(pointer.x + off) > std::max(1.5, pointer.y - 12);
        return balls.Near(pointer, 5) != nullptr || balls.pushed != nullptr || (pointer.y > -4 && deep);
    }
    void Grab() {
        bank.LetGo();
        auto nearBall = balls.Near(pointer, 5);
        auto under = BallUnderFinger();
        auto target = (nearBall && under) ? under : (balls.pushed ? balls.pushed : balls.Make(pointer, 0, 0, 0.01, 0));
        balls.Hold(target);
    }
    bool Step(double rawDt, double pageHeight) {
        double dt = Clamp(rawDt, 0.002, 1.0 / 30);
        double dxTotal = pointer.x - hand.x;
        Pt2 u;
        u.x = dxTotal * (bank.mass && dxTotal * bank.way > 0 ? 1 - std::exp(-dt / (0.008 + bank.mass / 16000)) : 1);
        u.y = pointer.y - hand.y;
        double ptrSpeed = std::hypot(pointer.x - lastPointer.x, pointer.y - lastPointer.y) / dt;
        speed += (std::min(1500.0, ptrSpeed) - speed) * 20 * dt;
        lastPointer = pointer;
        balls.FollowHand(pointer, hand, u);
        bool holding = balls.held || balls.pushed || balls.ploppedInHand || balls.IsSlumpingAt(pointer.x);
        if (holding) {
            bank.LetGo();
        } else if (!balls.Near(pointer, 8)) {
            int steps = std::max(1, static_cast<int>(std::ceil(std::hypot(u.x, u.y) / 2)));
            for (int d2 = 1; d2 <= steps; d2++) {
                Pt2 f{u.x / steps, u.y / steps};
                bank.Touch({hand.x + f.x * d2, hand.y + f.y * d2}, f, speed);
            }
        }
        Gather(u);
        hand = {hand.x + u.x, pointer.y};
        if (bank.mass > 300 && speed < 600) Curl();
        bool changed = balls.Step(dt, pointer, pageHeight);
        drift->StepCrumbs(dt, hand.x, hand.y, Clamp(u.x / dt, -900, 900), Clamp(u.y / dt, -900, 900));
        bool shaped = bank.Shape(dt);
        bool rounded = drift->Round(dt);
        bool bankActive = bank.mass > 0 && std::abs(dxTotal) > 0.05;
        return changed || shaped || rounded || bankActive || !drift->crumbs.empty();
    }
    void Gather(Pt2 u) {
        if (std::abs(u.x) < 0.05) return;
        double s = u.x > 0 ? 1 : -1;
        auto pileAt = [&](double off) {
            int idx = static_cast<int>(Clamp(std::round(pointer.x + s * off), 0.0, pile->width - 1.0));
            return pile->depth[idx];
        };
        bool deep = drift->Has(pointer.x) && pointer.y > -10 && std::max(pileAt(12), pileAt(40)) > pointer.y - 22;
        auto nearBall = balls.pushed ? balls.pushed : (balls.held ? balls.held : balls.Near(pointer, 30));
        bool plantedAhead = false;
        for (auto& e : balls.all) {
            double off = (e->x - pointer.x) * s;
            if (off > 0 && off < 110 && balls.IsPlanted(e)) plantedAhead = true;
        }
        if (nearBall || balls.ploppedInHand || balls.IsSlumpingAt(pointer.x) || plantedAhead ||
            !deep || speed > 600 || gathered * s < 0) {
            gathered = 0;
        } else if (std::abs(u.y) <= std::abs(u.x) * 1.5 && (gathered += u.x, std::abs(gathered) >= 44)) {
            double m = std::max(bank.mass + 40, 90 + std::min(110.0, pileAt(40) * 10));
            auto made = balls.Make({pointer.x + s * 10, pileAt(10) + BallRadiusMass(m) + 1}, s * speed, 0, m, 1);
            balls.Push(made, s);
            bank.Clear();
            gathered = 0;
        }
    }
    void Curl() {
        double r = 2 + bank.halfWidth;
        auto made = balls.Make({bank.back + bank.way * r, 7.5}, bank.way * speed, 0, bank.mass + 90, 1);
        balls.Push(made, bank.way);
        drift->Around(bank.back + (bank.way * (r - 6)) / 2, (r + 6) / 2, [&](int col) { drift->Cut(col, 0.9); });
        bank.Clear();
    }
};

// ------------------------------------------------------------------ wisps (he in 754cdf3a)
class Wisps {
public:
    struct Wisp { double x = 0, z = 0, vx = 0, vz = 0, secondsLeft = 0, seed = 0; };
    std::vector<Wisp> all;
    void Step(const std::vector<double>& depthArr, double dt, double timeSec) {
        double dtc = std::min(dt, 0.05);
        double top = MaxOf(depthArr);
        double gate = top > 28 ? Clamp(std::sin(timeSec * 0.9), -0.3, 1.0) : 0;
        int firstMax = 0;
        for (size_t i = 0; i < depthArr.size(); i++) if (depthArr[i] == top) { firstMax = static_cast<int>(i); break; }
        for (double n = dtc * 18 * gate; Rand01() < n; n--) {
            int idx = std::max(0, static_cast<int>(std::floor(firstMax - Rand01() * 16)));
            double z = (idx < static_cast<int>(depthArr.size())) ? depthArr[idx] + 1 : 1;
            all.push_back({static_cast<double>(idx), z, 22 + Rand01() * 36, 2 + Rand01() * 12, 0.6 + Rand01() * 1.7, Rand01()});
        }
        std::vector<Wisp> keep;
        for (auto& w : all) {
            w.vz -= 13 * dtc;
            w.x += w.vx * dtc;
            w.z += w.vz * dtc;
            w.secondsLeft -= dtc;
            if (w.secondsLeft > 0) keep.push_back(w);
        }
        all = std::move(keep);
    }
};

// ------------------------------------------------------------------ shed puffs (_e in 73d2322e)
class Sheds {
public:
    struct Puff { double x = 0, z = 0, vx = 0, vz = 0, radius = 0, angle = 0, secondsLeft = 0; };
    std::vector<Puff> all;
    void Shed(double dir, const std::vector<double>& heights) {
        int n = dir < 0 ? 14 : static_cast<int>(heights.size()) - 1 - 14;
        double t = (n >= 0 && n < static_cast<int>(heights.size())) ? heights[n] : 0;
        if (t < 0.5) return;
        const double radii[] = {1.0, 0.7, 0.5, 0.4};
        for (int r = 0; r < 4; r++) {
            all.push_back({
                n + dir * (8 - r * 5 - Rand01() * 2),
                -std::numeric_limits<double>::infinity(),
                dir * (54 - r * 4 + Rand01() * 10), 0,
                radii[r] * (1.8 + 1.4 * Smoothstep(0, 10, t)),
                Rand01() * 6, 1.2 + r * 0.1});
        }
    }
    void Step(double dt, const std::vector<double>& floorArr, const std::vector<double>& depthArr) {
        const double z = 2.4;
        std::vector<Puff> keep;
        for (auto& r : all) {
            int i = static_cast<int>(std::round(r.x));
            r.vz -= (300 + r.vz * z) * dt;
            r.x += r.vx * dt;
            r.z += r.vz * dt;
            r.angle += (r.vx * dt) / 6;
            if (i >= 0 && i < static_cast<int>(depthArr.size())) {
                double surf = floorArr[i] + depthArr[i] + r.radius / 2;
                r.z = std::max(r.z, surf);
            } else {
                r.vx -= r.vx * z * dt;
            }
            r.secondsLeft -= dt;
            if (r.secondsLeft > 0) keep.push_back(r);
        }
        all = std::move(keep);
    }
};

// ------------------------------------------------------------------ pile renderer (me/pe/de/Y in 754cdf3a)
static std::vector<double> ShapeHeights(const std::vector<double>& e, double t) {
    // Y(e, t): tooth layer + sine shaping (754cdf3a)
    int len = static_cast<int>(e.size());
    std::vector<double> toothSrc(len);
    for (int n = 0; n < len; n++) {
        double x = n / t + 0.42 * (Noise1(n / t / 1.5, 3) * 0.5 + 0.5) + 5;
        int fl = static_cast<int>(std::floor(x));
        toothSrc[n] = (0.4 + 0.6 * (Hash2(fl, 11) )) * std::pow(std::sin((x - fl) * 3.141592653589793), 0.8) - 0.42;
    }
    auto tooth = BoxBlurTwice(toothSrc, 2);
    std::vector<double> out(len);
    for (int i = 0; i < len; i++) {
        double v = e[i];
        double rr = 0.7 * (Noise1(i / 13.0, 21) * 0.5 + 0.5) + 0.3 * (Noise1(i / 5.5, 22) * 0.5 + 0.5);
        out[i] = v
            + std::sin(i / 19.0 + 1.4 * std::sin(i / 53.0)) * Noise2(2, 24, std::max(1.0, std::round(v)))
              * (2 - 1.5 * Noise2(40, 70, std::max(1.0, std::round(v))))
            + tooth[i] * 0.6 * std::tanh(v / 9)
            + rr * 0.34 * Noise2(0, 12, std::max(1.0, std::round(v)));
    }
    return out;
}

static std::vector<Pt> SubdividePath(const std::vector<Pt>& pts) {
    std::vector<Pt> out;
    size_t n = pts.size();
    for (size_t i = 0; i < n; i++) {
        Pt a = pts[i], b = pts[(i + 1) % n];
        double d = std::hypot(b.x - a.x, b.y - a.y);
        std::vector<double> fracs = d > 3 ? std::vector<double>{0.25, 0.75} : std::vector<double>{0.5};
        for (double f : fracs) out.push_back({a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f});
    }
    return out;
}

// de(t, n): silhouette points from a height array (754cdf3a)
static std::vector<Pt> SilhouettePoints(const std::vector<double>& t, bool boxFloor) {
    int r = static_cast<int>(t.size()) - 1;
    if (r < 0) return {};
    auto smoothed = BoxBlurTwice(t, 9);
    double o = boxFloor ? 1.0 : 0.0;
    std::vector<Pt> left, right;
    for (int l = 0; l <= r; l += (std::min(l, r - l) < 24 ? 1 : 2)) {
        int d = std::min(l, r - l);
        int side = l < r / 2 ? -1 : 1;
        double p = boxFloor && l < static_cast<int>(t.size()) ? 0 : 0;
        double mval = smoothed[side < 0 ? Clamp(34, 0, r) : Clamp(r - 34, 0, r)];
        double h = std::sin(std::pow(Clamp(t[l] / (mval * 1.15 + 1), 0.0, 1.0), 0.62) * 3.141592653589793);
        h = side * o * (1 - Smoothstep(0, 90, d)) * (3 * Smoothstep(3, 20, mval) + mval * 0.11 * h);
        double g = o * (0.55 * Smoothstep(2.5, 12, mval) + 0.45 * Smoothstep(10, 30, mval));
        double fx = l + side * 5.5 * g * (1 - Smoothstep(0, 46, d));
        double g2 = 9.5 * g * EdgeProfile(d, 14);
        double dd = g2 + (o * (0.55 * Smoothstep(2.5, 12, std::max(smoothed[l], mval * (1 - Smoothstep(0, 20, d)))) +
                                0.45 * Smoothstep(10, 30, std::max(smoothed[l], mval * (1 - Smoothstep(0, 20, d))))) *
                          (5.46 + 1.76 * std::sin(l / 21.0 + 1.3 * std::sin(l / 67.0) + 1.9) +
                           1.1 * std::sin(l / 47.0 + 2.4)) - g2) * Smoothstep(8, 62, d);
        (void)p;
        left.push_back({fx + h * 0.26, t[l]});
        right.push_back({fx + h * 0.06, -std::min(1.0, t[l] / 2) - dd});
    }
    std::vector<Pt> pts = left;
    for (int i = static_cast<int>(right.size()) - 1; i >= 0; i--) {
        if (i == static_cast<int>(right.size()) - 1 || i == 0) continue;
        pts.push_back(right[i]);
    }
    return boxFloor ? SubdividePath(SubdividePath(pts)) : pts;
}

// Z() lumps (754cdf3a)
static double LumpZ(double e) { return 0.55 * Smoothstep(2.5, 12, e) + 0.45 * Smoothstep(10, 30, e); }

// fe(e, t) slope factor (754cdf3a)
static std::vector<double> SlopeFactors(const std::vector<double>& e, double t) {
    int n = static_cast<int>(e.size()) - 1;
    std::vector<double> out(e.size(), 0);
    double run = 0, peak = 0;
    for (int s = 0; s < static_cast<int>(e.size()); s++) {
        double o = (e[std::max(0, s - 2)] - e[std::min(n, s + 2)]) / 4;
        o = Smoothstep(-0.02, 0.1, o - t);
        run = o > 0.5 ? run + 1 : run * 0.9;
        peak = std::max(peak * 0.972, o * (0.45 + 0.55 * std::exp(-run / 40)));
        out[s] = peak;
    }
    return out;
}

class PileRenderer {
public:
    Buffer sheet;                 // shade+silhouette sheet at 2x
    std::vector<double> painted;
    bool showing = false;
    int version = 0;  // bumped on every Repaint (for layer caching)
    int depthLen = 0;

    bool HasChanged(const std::vector<double>& depthArr, bool boxFloor) {
        bool anyBig = false;
        for (double v : depthArr) if (v > 0.15) { anyBig = true; break; }
        if (anyBig) {
            if (!showing) return true;
            return IsStale(depthArr, boxFloor);
        }
        return showing;
    }
    bool IsStale(const std::vector<double>& depthArr, bool boxFloor) const {
        double thresh = boxFloor ? 0.15 : 0.75;
        if (depthArr.size() != painted.size()) return true;
        for (size_t i = 0; i < depthArr.size(); i++)
            if (std::abs(depthArr[i] - painted[i]) > thresh) return true;
        return false;
    }
    // Repaint the sheet from Anthropic's pe() shading + de() silhouette.
    void Repaint(const Look& look, const std::vector<double>& depthArr, bool boxFloor, double pageHeight) {
        version++;
        painted = depthArr;
        showing = true;
        int len = static_cast<int>(depthArr.size());
        depthLen = len;
        int a = len + 60;
        int o = static_cast<int>((std::ceil((MaxOf(depthArr) + 8) / 30.0) + 1) * 30);
        sheet.Resize(a * 2, o * 2);

        // shade buffer (shadow) at sheet resolution
        Buffer shade(a * 2, o * 2);
        ShadePe(shade, look, depthArr, boxFloor, pageHeight);

        // silhouette
        auto shaped = ShapeHeights(depthArr, boxFloor ? 38 : 68.4);
        auto pts = SilhouettePoints(shaped, boxFloor);
        std::vector<Pt> sheetPts;
        for (auto& p : pts) sheetPts.push_back({60 + 2 * p.x, 60 + 2 * p.y});

        // body fill
        FillPolygon(sheet, sheetPts, HexColor(look.pal.body));
        // source-atop shade: blend shade pixels where silhouette is opaque.
        // Silhouette mask via scanline coverage reuse: fill into mask buffer first.
        Buffer mask(a * 2, o * 2);
        FillPolygon(mask, sheetPts, {1, 1, 1, 1});
        for (int y = 0; y < sheet.h; y++) {
            for (int x = 0; x < sheet.w; x++) {
                uint8_t* m = mask.At(x, y);
                if (!m[3]) continue;
                const uint8_t* s = shade.AtC(x, y);
                uint8_t* d = sheet.At(x, y);
                double sa = s[3] / 255.0;
                // source-atop onto the opaque body fill (premultiplied math, clamped)
                d[0] = static_cast<uint8_t>(std::min(255.0, s[0] * sa + d[0] * (1 - sa)));
                d[1] = static_cast<uint8_t>(std::min(255.0, s[1] * sa + d[1] * (1 - sa)));
                d[2] = static_cast<uint8_t>(std::min(255.0, s[2] * sa + d[2] * (1 - sa)));
            }
        }
        // edge/outline strokes (m in 754cdf3a)
        const Palette& pal = look.pal;
        if (pal.hasEdge) {
            ColorF ec{pal.edge[0] / 255.0, pal.edge[1] / 255.0, pal.edge[2] / 255.0, pal.edge[3] / 255.0};
            StrokePolyline(sheet, sheetPts, 13, ec, true);
            StrokePolyline(sheet, sheetPts, 7, ec, true);
        }
        if (pal.hasOutline) {
            ColorF oc{pal.outline[0] / 255.0, pal.outline[1] / 255.0, pal.outline[2] / 255.0, pal.outline[3] / 255.0};
            StrokePolyline(sheet, sheetPts, 1.6, oc, true);
        }
    }
    // pe() per-pixel shading into shade buffer (754cdf3a)
    void ShadePe(Buffer& shade, const Look& look, const std::vector<double>& rArr, bool boxFloor, double pageHeight) {
        int W = shade.w, H = shade.h;
        int d = static_cast<int>(rArr.size()) - 1;
        if (d < 0 || W <= 0 || H <= 0) return;
        auto f = BoxBlurTwice(rArr, 7);
        auto p = SlopeFactors(f, boxFloor ? 0 : 0.8);
        std::vector<double> m = f;
        if (boxFloor) {
            int lim = std::min(26, d);
            for (int n2 = 0; n2 < static_cast<int>(f.size()); n2++)
                m[n2] = std::max(f[n2], f[Clamp(n2, lim, d - lim)]);
        }
        // h[t] = t*0.7 + t*t*0.009 - 17*sin(t/13)*exp(-t/60), t in [0, H/2)
        std::vector<double> hcurve(H / 2);
        for (int t = 0; t < H / 2; t++)
            hcurve[t] = t * 0.7 + t * t * 0.009 - 17 * std::sin(t / 13.0) * std::exp(-t / 60.0);
        std::vector<double> g(rArr.size(), 0.0);
        int nb = static_cast<int>(std::ceil(W / 2.0 / 23)) + 1;
        std::vector<double> noiseRow(nb, 0.0);
        std::vector<double> vmap(W / 2);
        for (int t = 0; t < W / 2; t++) {
            double e = t / 23.0;
            vmap[t] = std::floor(e) + Smoothstep(0, 1, e - std::floor(e));
        }
        for (int y = -18; y < H / 2 - 30; y++) {
            if (pageHeight > 0) {
                std::fill(g.begin(), g.end(), 0.0);
                GroundPeaksAdd(g, y, f, pageHeight);
            }
            int bRow = (y + 30) * 2;
            for (int x = 0; x < nb; x++) noiseRow[x] = 0.54 * (Noise2(x, (y + 99) / 13.0, 4096) - 0.5);
            for (int x = 0; x < W; x += 2) {
                int S = static_cast<int>(Clamp(x / 2 - 30, 0, d));
                double C = m[S];
                if (y > std::max(C, rArr[S]) + 8) continue;
                double w = std::max(0.0, C - y);
                double T = LerpArray(noiseRow, vmap[x / 2]);
                double w2 = LerpArray(p, S + (LerpArray(hcurve, w) + T * 46)) / (1 + w * w / 4500);
                double T2 = 1 - Smoothstep(-10, 4 + C * (boxFloor ? 0.42 : 0.8), y + T * 12);
                double Sval = Smoothstep(3, 26, C) * (0.54 * std::max(g[S], w2) + 0.16 * T2) + 0.012;
                const uint8_t* col = look.Stipple(x, bRow, Sval);
                for (int yy = bRow; yy < bRow + 2 && yy < H; yy++)
                    for (int xx = x; xx < x + 2 && xx < W; xx++) {
                        uint8_t* dst = shade.At(xx, yy);
                        std::memcpy(dst, col, 4);
                    }
            }
        }
    }
    // Blit sheet to dest buffer. originX/originY = CSS coords of logical (0,0);
    // z grows upward; dest is y-down CSS pixels scaled by `scale` internally via dest buffer size.
    void Blit(Buffer& dst, double originXcss, double originYcss, double scale, double heightScale, double clipTopZ, double clipLeft, double clipWidth) const {
        if (sheet.w == 0) return;
        // iterate dest pixels in the pile bbox
        double x0css = originXcss + clipLeft;
        double x1css = originXcss + clipLeft + clipWidth;
        double yTopCss = originYcss - clipTopZ * heightScale - 40 * scale;
        double yBotCss = originYcss + 12;
        int dx0 = std::max(0, static_cast<int>(std::floor(x0css * scale)));
        int dx1 = std::min(dst.w - 1, static_cast<int>(std::ceil(x1css * scale)));
        int dy0 = std::max(0, static_cast<int>(std::floor(yTopCss * scale)));
        int dy1 = std::min(dst.h - 1, static_cast<int>(std::ceil(yBotCss * scale)));
        for (int dy = dy0; dy <= dy1; dy++) {
            double cssY = (dy + 0.5) / scale;
            double lz = (originYcss - cssY) / (heightScale ? heightScale : 1);
            if (lz < -11 || lz > clipTopZ) continue;
            for (int dx = dx0; dx <= dx1; dx++) {
                double cssX = (dx + 0.5) / scale;
                double lx = cssX - originXcss;
                if (lx < clipLeft || lx > clipLeft + clipWidth) continue;
                double spx = 60 + 2 * lx;
                double spy = 60 + 2 * lz;
                // bilinear sample
                int ix = static_cast<int>(std::floor(spx)), iy = static_cast<int>(std::floor(spy));
                double fx = spx - ix, fy = spy - iy;
                double acc[4] = {0, 0, 0, 0};
                for (int oy = 0; oy <= 1; oy++) for (int ox = 0; ox <= 1; ox++) {
                    int sx = ix + ox, sy = iy + oy;
                    if (sx < 0 || sy < 0 || sx >= sheet.w || sy >= sheet.h) continue;
                    double wt = (ox ? fx : 1 - fx) * (oy ? fy : 1 - fy);
                    const uint8_t* s = sheet.AtC(sx, sy);
                    for (int c = 0; c < 4; c++) acc[c] += s[c] * wt;
                }
                uint8_t tmp[4];
                for (int c = 0; c < 4; c++) tmp[c] = static_cast<uint8_t>(std::min(255.0, acc[c]));
                if (tmp[3]) dst.BlendPremul(dx, dy, tmp, 1.0);
            }
        }
    }
};

// ------------------------------------------------------------------ flake sprite sheet (h in 754cdf3a)
struct FlakeSheet {
    Buffer buf;
    int cell = 10;
    double arm = 2.4;
    void Build(const Palette& pal) {
        double scale = pal.flakeSize;
        cell = std::max(1, static_cast<int>(std::ceil(10 * scale)));
        arm = 2.4 * scale;
        buf.Resize(48 * cell, 12 * cell);
        ColorF col = HexColor(pal.flake);
        for (int row = 0; row < 12; row++) {
            for (int colI = 0; colI < 48; colI++) {
                auto pts = PuffPath((colI + 0.5) * cell, (row + 0.5) * cell, arm, row, (colI / 48.0) * 2 * 3.141592653589793, 1.0);
                FillPolygon(buf, pts, col);
            }
        }
    }
    void Stamp(Buffer& dst, double x, double y, double size, double phase01, double size01, double scale, double alphaMul) const {
        if (buf.w == 0) return;
        double dest = (cell * size) / arm;
        int colI = static_cast<int>(std::floor((phase01 - std::floor(phase01)) * 48));
        int rowI = std::min(11, static_cast<int>(std::floor(size01 * 12)));
        double sx0 = colI * cell, sy0 = rowI * cell;
        int dx0 = static_cast<int>(std::floor((x - dest / 2) * scale));
        int dx1 = static_cast<int>(std::ceil((x + dest / 2) * scale));
        int dy0 = static_cast<int>(std::floor((y - dest / 2) * scale));
        int dy1 = static_cast<int>(std::ceil((y + dest / 2) * scale));
        for (int dy = dy0; dy <= dy1; dy++) {
            for (int dx = dx0; dx <= dx1; dx++) {
                double u = ((dx + 0.5) / scale - (x - dest / 2)) / dest;
                double v = ((dy + 0.5) / scale - (y - dest / 2)) / dest;
                if (u < 0 || u >= 1 || v < 0 || v >= 1) continue;
                double spx = sx0 + u * cell, spy = sy0 + v * cell;
                int ix = static_cast<int>(std::floor(spx)), iy = static_cast<int>(std::floor(spy));
                double fx = spx - ix, fy = spy - iy;
                double acc[4] = {0, 0, 0, 0};
                for (int oy = 0; oy <= 1; oy++) for (int ox = 0; ox <= 1; ox++) {
                    int sx = ix + ox, sy = iy + oy;
                    if (sx < 0 || sy < 0 || sx >= buf.w || sy >= buf.h) continue;
                    double wt = (ox ? fx : 1 - fx) * (oy ? fy : 1 - fy);
                    const uint8_t* s = buf.AtC(sx, sy);
                    for (int c = 0; c < 4; c++) acc[c] += s[c] * wt;
                }
                uint8_t tmp[4];
                for (int c = 0; c < 4; c++) tmp[c] = static_cast<uint8_t>(std::min(255.0, acc[c] * alphaMul));
                if (tmp[3]) dst.BlendPremul(dx, dy, tmp, 1.0);
            }
        }
    }
};

// ------------------------------------------------------------------ ball drawing (O/E/A/te/ne in 754cdf3a)
static void DrawBallBody(Buffer& dst, const Look& look, Ball& ball, const Ball* neighbor, const Ball* settleOther, double scale, double originXcss, double originYcss, double heightScale) {
    double u = BallRadius(ball);
    if (u < 0.5) return;
    SettleInfo si = SettleOf(&ball, settleOther ? settleOther : (neighbor ? neighbor : ball.on.get()));
    std::vector<Pt> path;
    std::vector<Pt> seam;
    for (double f = 0; f < 2 * 3.141592653589793; f += 0.15) {
        double wob = 1 + 0.025 * std::sin(3 * (f + ball.angle)) + 0.018 * std::sin(5 * (f + ball.angle) + 1);
        double rad = u * wob;
        double sn = std::sin(f);
        double s = si.at * u - sn * rad;
        double c = std::max(0.0, s) * (1 - si.a);
        double lx = ball.x + std::cos(f) * rad * (1 + ball.flatness * 0.35 * (1 - sn));
        double lz = ball.z + sn * rad + c - ball.flatness * 2.4 * (1 + sn);
        path.push_back({(originXcss + lx) * scale, (originYcss - lz * heightScale) * scale});
        if (s > -0.1 * u) seam.push_back({(originXcss + lx) * scale, (originYcss - lz * heightScale) * scale});
    }
    ColorF body = HexColor(look.pal.body);
    FillPolygon(dst, path, body);
    // stipple texture (E)
    {
        int i = std::max(1, static_cast<int>(std::ceil(u)));
        int o = neighbor ? static_cast<int>(std::round(BallRadius(*neighbor))) : 0;
        int sDist = neighbor ? static_cast<int>(std::round(ContactDist(*neighbor, ball))) : 0;
        std::string key = std::to_string(i) + " " + std::to_string(o) + " " + std::to_string(sDist) + " " +
                          std::to_string(static_cast<int>(std::round(si.a * 20))) + " " + look.pal.body;
        if (ball.tex.empty || ball.tex.key != key) {
            int c = i * 4 + 16;
            ball.tex.px.assign(static_cast<size_t>(c) * c * 4, 0);
            ball.tex.size = c;
            ball.tex.key = key;
            ball.tex.empty = false;
            for (int p = 0; p < c * c; p++) {
                double mx = ((p % c) - c / 2.0) / 2;
                double hy = (std::floor(p / c) - c / 2.0) / 2;
                double g = std::hypot(mx / i + 0.36, hy / i - 0.27);
                g = 0.22 * Smoothstep(0.92, 1.14, g) + 0.16 * Smoothstep(1.05, 1.4, g);
                double under = 0;
                double tval;
                if (o) {
                    double uu = (hy - sDist + 2.5 * (1 - si.a)) / o;
                    uu = std::min(uu, si.at + (uu - si.at) / si.a);
                    double dist2 = std::hypot(mx - o * 0.2, uu * o);
                    under = 0.42 * (1 - Smoothstep(1.12, 1.34, dist2 / o));
                }
                (void)tval;
                double shade = 0.012 + std::max(g, under);
                const uint8_t* col = look.Stipple(mx * 2, hy * 2, shade);
                std::memcpy(&ball.tex.px[static_cast<size_t>(p) * 4], col, 4);
            }
        }
        // clip to path and draw texture at 0.82 alpha, dest size = texSize/2 centered
        double texHalf = ball.tex.size / 2.0;
        double cx = (originXcss + ball.x) * scale, cy = (originYcss - ball.z * heightScale) * scale;
        double destHalf = texHalf * scale / 1.0;  // texture drawn at size texHalf CSS px
        int x0 = std::max(0, static_cast<int>(std::floor(cx - destHalf)));
        int x1 = std::min(dst.w - 1, static_cast<int>(std::ceil(cx + destHalf)));
        int y0 = std::max(0, static_cast<int>(std::floor(cy - destHalf)));
        int y1 = std::min(dst.h - 1, static_cast<int>(std::ceil(cy + destHalf)));
        // point-in-polygon mask via ray cast per pixel (paths are small)
        auto inside = [&](double px, double py) {
            bool inside2 = false;
            for (size_t a2 = 0, b2 = path.size() - 1; a2 < path.size(); b2 = a2++) {
                Pt pi = path[a2], pj = path[b2];
                if ((pi.y > py) != (pj.y > py) && px < (pj.x - pi.x) * (py - pi.y) / (pj.y - pi.y) + pi.x) inside2 = !inside2;
            }
            return inside2;
        };
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                if (!inside(x + 0.5, y + 0.5)) continue;
                double u01 = (x + 0.5 - (cx - destHalf)) / (2 * destHalf);
                double v01 = (y + 0.5 - (cy - destHalf)) / (2 * destHalf);
                int sx = Clamp(static_cast<int>(u01 * ball.tex.size), 0, ball.tex.size - 1);
                int sy = Clamp(static_cast<int>(v01 * ball.tex.size), 0, ball.tex.size - 1);
                const uint8_t* s = &ball.tex.px[(static_cast<size_t>(sy) * ball.tex.size + sx) * 4];
                dst.BlendPremul(x, y, s, 0.82);
            }
        }
    }
    // edge/outline strokes (m)
    const Palette& pal = look.pal;
    if (pal.hasEdge) {
        ColorF ec{pal.edge[0] / 255.0, pal.edge[1] / 255.0, pal.edge[2] / 255.0, pal.edge[3] / 255.0};
        StrokePolyline(dst, path, 13 * scale, ec, true);
        StrokePolyline(dst, path, 7 * scale, ec, true);
    }
    if (pal.hasOutline) {
        ColorF oc{pal.outline[0] / 255.0, pal.outline[1] / 255.0, pal.outline[2] / 255.0, pal.outline[3] / 255.0};
        StrokePolyline(dst, path, 1.6 * scale, oc, true);
    }
    // seam stroke
    if (seam.size() > 1) {
        double alpha = (0.25 + pal.inkAlpha) * (1 - si.a);
        ColorF sc{pal.ink[0] / 255.0, pal.ink[1] / 255.0, pal.ink[2] / 255.0, alpha};
        StrokePolyline(dst, seam, 1.6 * scale, sc, false);
    }
}

// head decorations (A in 754cdf3a)
static const Pt kEyeLeft[] = {{-1, 0.35}, {-0.25, 1.1}, {0.85, 0.75}, {1, -0.45}, {0.1, -1.05}, {-0.85, -0.7}};
static const Pt kEyeRight[] = {{-0.85, 0.85}, {0.5, 1.05}, {1.1, -0.1}, {0.4, -1.05}, {-0.95, -0.55}};
static const Pt kNose[] = {{28.8, 3.3}, {22.4, 3.4}, {19.6, 3.5}, {12.8, 4.3}, {0.2, 4.7}, {-3.1, 3}, {-5, 0.6}, {-4.7, -1.5}, {0.4, -4.6}, {7.2, -3.8}, {23.2, -1.8}, {28.6, -1}};
struct ScarfPart { const char* color; double rounding; std::vector<Pt> corners; };
static const std::vector<ScarfPart> kScarf = {
    {"#c66146", 0.28, {{0.14, -0.95}, {0.66, -0.9}, {0.93, -2.08}, {0.33, -2.21}}},
    {"#d97757", 0.47, {{-0.85, -0.57}, {0, -0.72}, {0.86, -0.54}, {0.9, -1}, {0.05, -1.21}, {-0.88, -1.04}}},
};
static constexpr double kHeadDelay = 0.25;  // x in 754cdf3a

static void DrawHead(Buffer& dst, Ball& head, Ball& body, double slumped, double scale, double originXcss, double originYcss, double heightScale) {
    double o = head.secondsAsHead - kHeadDelay;
    if (o <= 0) return;
    double s = 1 - std::exp(-7 * o) * std::cos(14 * o);
    double c = BallRadius(head);
    Pt gaze{0.6 + (head.gaze.x - 0.6) * 0.79, head.gaze.y * 0.79};
    double ux = head.x + gaze.x * c * 0.25;
    double f = std::min(c, 6 + c * 0.45) * s;
    double p = f * 0.125 * (1 - Smoothstep(0, 0.12, slumped));
    double mz = head.z + c * (0.34 + 0.11 * gaze.y);
    auto toDev = [&](Pt lp) { return Pt{(originXcss + lp.x) * scale, (originYcss - lp.y * heightScale) * scale}; };
    ColorF dark = HexColor("#3d3d3a");
    for (int side = -1; side <= 1; side += 2) {
        const Pt* eye = side < 0 ? kEyeLeft : kEyeRight;
        int n = side < 0 ? 6 : 5;
        std::vector<Pt> lp;
        for (int i = 0; i < n; i++) lp.push_back({ux + side * c * 0.32 + eye[i].x * p, mz + eye[i].y * p});
        auto path = SmoothClosedPath(lp, 0.7);
        std::vector<Pt> dev;
        for (auto& q : path) dev.push_back(toDev(q));
        FillPolygon(dst, dev, dark);
    }
    double h = f * 0.03;
    double wz = head.z + c * (0.12 * gaze.y + 0.02);
    double T = gaze.x < 0 ? -1 : 1;
    double E = std::max({0.14, std::abs(gaze.x), slumped});
    {
        std::vector<Pt> lp;
        for (auto& np : kNose) {
            double e = np.x, t = np.y;
            lp.push_back({ux + T * e * (e > 0 ? E : 1) * h, wz + (t + e * (0.07 + 0.16 * gaze.y)) * h});
        }
        auto path = SmoothClosedPath(lp, 0.7);
        std::vector<Pt> dev;
        for (auto& q : path) dev.push_back(toDev(q));
        FillPolygon(dst, dev, HexColor("#d97757"));
    }
    if (head.hasScarf) {
        for (auto& part : kScarf) {
            std::vector<Pt> lp;
            for (auto& cp : part.corners) lp.push_back({head.x + cp.x * c, head.z + cp.y * c});
            auto path = SmoothClosedPath(lp, part.rounding);
            std::vector<Pt> dev;
            for (auto& q : path) dev.push_back(toDev(q));
            FillPolygon(dst, dev, HexColor(part.color));
        }
    }
    // stick arms
    double A2 = BallRadius(body);
    double j = (4.05 + A2 * 0.37) * s;
    double osc = std::sin(std::min(1.0, o / 1.9) * 3.141592653589793) * (0.3 + 0.27 * std::sin(o * 15));
    for (int side = -1; side <= 1; side += 2) {
        double base = 0.52 + (side > 0 ? osc : 0);
        auto armPt = [&](double e, double extra) {
            double aa = 0.145 * (e - 0.8) + 0.038 * std::sin(e * 9 + side);
            double ang = base + extra + aa;
            return Pt{body.x + side * (A2 * 0.85 + std::cos(ang) * j * e), body.z + A2 * 0.24 + std::sin(ang) * j * e};
        };
        std::vector<Pt> lp;
        for (int f2 = 0; f2 <= 12; f2++) lp.push_back(armPt(f2 / 12.0, 0));
        std::vector<Pt> dev;
        for (auto& q : lp) dev.push_back(toDev(q));
        StrokePolyline(dst, dev, 1.75 * scale, dark, false);
        std::vector<Pt> twig{toDev(armPt(0.65, 0)), toDev(armPt(0.9, 0.28))};
        StrokePolyline(dst, twig, 1.75 * scale, dark, false);
    }
}

// plop stack drawing (te in 754cdf3a) - slumped silhouette
static void DrawPlopStack(Buffer& dst, const Look& look, Plop& plop, double scale, double originXcss, double originYcss) {
    auto& balls = plop.balls;
    if (balls.empty()) return;
    double top = 1e30, bottom = -1e30;
    for (auto& b : balls) { top = std::min(top, b->z - BallRadius(*b)); bottom = std::max(bottom, b->z + BallRadius(*b)); }
    double sl = plop.slumped;
    double h = Smoothstep(0, 0.5, sl);
    double cwide = Lerp(plop.radius * 2.2, plop.reach * 0.95, h);
    double middle = plop.middle;
    double width = plop.drift->width;
    auto soft = [](double e, double t) { return e / std::pow(1 + std::pow(e / t, 4), 0.25); };
    double gTop = Lerp(top, std::min(top, std::min(plop.TopAt(middle - cwide), plop.TopAt(middle + cwide)) - 6), h);
    double gBot = Lerp(bottom, plop.TopAt(middle) - 3, std::pow(sl, 0.8));
    std::vector<Pt> leftPts, rightPts;
    for (int y = 0; y <= 80; y++) {
        double b = Smoothstep(0, 80, y);
        double e = Lerp(top + 0.01, bottom - 0.01, b);
        double minx = 1e30, maxx = -1e30;
        for (auto& t2 : balls) {
            double nn = BallRadius(*t2) * BallRadius(*t2) - (e - t2->z) * (e - t2->z);
            if (nn > 0) { minx = std::min(minx, t2->x - std::sqrt(nn)); maxx = std::max(maxx, t2->x + std::sqrt(nn)); }
        }
        if (maxx <= minx) continue;
        double S = cwide * std::sqrt(1 - std::pow(b, 0.75));
        double bb = Lerp(gTop, gBot, b);
        leftPts.push_back({Lerp(minx, middle - soft(S, std::max(1.0, middle - 4)), h), bb});
        rightPts.insert(rightPts.begin(), Pt{Lerp(maxx, middle + soft(S, std::max(1.0, width - middle - 4)), h), bb});
    }
    std::vector<Pt> pts = leftPts;
    pts.insert(pts.end(), rightPts.begin(), rightPts.end());
    std::vector<Pt> dev;
    for (auto& q : pts) dev.push_back({(originXcss + q.x) * scale, (originYcss - q.y) * scale});
    FillPolygon(dst, dev, HexColor(look.pal.body));
    const Palette& pal = look.pal;
    if (pal.hasEdge) {
        ColorF ec{pal.edge[0] / 255.0, pal.edge[1] / 255.0, pal.edge[2] / 255.0, pal.edge[3] / 255.0};
        StrokePolyline(dst, dev, 13 * scale, ec, true);
        StrokePolyline(dst, dev, 7 * scale, ec, true);
    }
    // ink gradient wash (globalAlpha 0.7)
    double x0 = middle - cwide * 0.2, x1 = middle + cwide * 0.3;
    for (int yy = static_cast<int>(std::floor((originYcss - bottom) * scale)); yy <= static_cast<int>(std::ceil((originYcss - top) * scale)); yy++) {
        for (int xx = static_cast<int>(std::floor((originXcss + middle - cwide) * scale)); xx <= static_cast<int>(std::ceil((originXcss + middle + cwide) * scale)); xx++) {
            double px = (xx + 0.5) / scale - originXcss;
            double t = (px - x0) / (x1 - x0);
            double alpha = Lerp(0.02, pal.inkAlpha, Clamp(t, 0.0, 1.0)) * 0.7;
            if (alpha <= 0) continue;
            // point-in-polygon test in logical coords
            double py = originYcss - (yy + 0.5) / scale;
            bool inside = false;
            for (size_t i2 = 0, j2 = pts.size() - 1; i2 < pts.size(); j2 = i2++) {
                Pt pi = pts[i2], pj = pts[j2];
                if ((pi.y > py) != (pj.y > py) && px < (pj.x - pi.x) * (py - pi.y) / (pj.y - pi.y) + pi.x) inside = !inside;
            }
            if (inside) dst.Blend(xx, yy, {pal.ink[0] / 255.0, pal.ink[1] / 255.0, pal.ink[2] / 255.0, alpha}, 1.0);
        }
    }
}

// ------------------------------------------------------------------ shared tweak state
struct RectF { double x = 0, y = 0, w = 0, h = 0; };

struct SharedState {
    std::mutex mx;
    bool enabled = false;
    bool hasBox = false;
    double boxX = 0, boxY = 0, boxW = 0, boxH = 0;   // CSS px, relative to Dia client
    double cornerRadius = 18;
    bool lightTheme = false;
    HWND mainHwnd = nullptr;
    double dpiScale = 1.0;
    RECT clientScreen{0, 0, 0, 0};                    // physical px
    std::vector<RectF> popupRects;                    // open menu/flyout rects (CSS px)
    bool popupHideAll = false;                        // modal dialog open
};

static DiaTweakHost g_hostStorage{};
static const DiaTweakHost* g_host = nullptr;
static SharedState g_shared;
// Set synchronously by the newTabPage Visibility callback (UI thread) the
// moment Dia switches away from the start page, so the overlay hides on the
// same frame instead of lingering until the next 250ms bounds poll.
static std::atomic<bool> g_newTabHidden{false};
static std::vector<winrt::weak_ref<mux::FrameworkElement>> g_newTabChain;
static std::vector<int64_t> g_newTabTokens;
static winrt::weak_ref<mux::FrameworkElement> g_cardRef;
static winrt::event_token g_cardSizeToken{};
static bool g_cardSizeHooked = false;
static winrt::weak_ref<mux::XamlRoot> g_xamlRootRef;
static mud::DispatcherQueueTimer g_uiTimer{nullptr};
static winrt::event_token g_uiTimerToken{};
static std::string g_lastPopupLog;
static HWND g_overlay = nullptr;
static HANDLE g_wakeEvent = nullptr;
static HWND g_browserHwnd = nullptr;
static void SignalAnimWake() {
    if (g_wakeEvent) SetEvent(g_wakeEvent);
}
static void HideOverlayNow() {
    g_newTabHidden.store(true);
    if (g_overlay && IsWindow(g_overlay)) ShowWindowAsync(g_overlay, SW_HIDE);
}
static void StopUiTimer() {
    if (g_uiTimer) {
        try {
            g_uiTimer.Stop();
            g_uiTimer.Tick(g_uiTimerToken);
        } catch (...) {}
        g_uiTimer = nullptr;
        g_uiTimerToken = {};
    }
}
static void UnhookCardSize() {
    if (g_cardSizeHooked) {
        if (auto card = g_cardRef.get()) {
            try { card.SizeChanged(g_cardSizeToken); } catch (...) {}
        }
        g_cardSizeHooked = false;
        g_cardSizeToken = {};
    }
}
static void ReevaluateNewTabVisibility() {
    bool alive = false, vis = true;
    for (auto& w : g_newTabChain) {
        if (auto fe = w.get()) {
            alive = true;
            try { if (fe.Visibility() != mux::Visibility::Visible) { vis = false; break; } } catch (...) {}
        }
    }
    if (!alive) return;
    if (!vis) {
        HideOverlayNow();
        std::lock_guard<std::mutex> lk(g_shared.mx);
        g_shared.hasBox = false;
        g_shared.popupRects.clear();
        g_shared.popupHideAll = false;
    } else {
        g_newTabHidden.store(false);
        SignalAnimWake();
    }
}
static std::atomic<bool> g_enabled{false};
static HANDLE g_animThread = nullptr;
static std::atomic<bool> g_stopAnim{false};

static bool IsHolidayOn() {
    return g_host && g_host->tweakOn && g_host->tweakOn("holidaySeason");
}

// ------------------------------------------------------------------ engine (driver V in 73d2322e, condensed pacing)
struct WindParticle { double x, y, vx, vy, strength; };
struct Flake { double a, b, c, d, e, f; };

class SquashSpring {  // be in 73d2322e
public:
    double height = 0, speed = 0, squashLeft = 0;
    static constexpr double B = 103.92304845413264;  // sqrt(10800)
    void MoveGround(double e) { height -= e; speed = std::min(speed, B); }
    bool IsMoving() const { return height != 0 || squashLeft > 0; }
    double HeightScale() const { return 1 - 0.06 * std::sin(squashLeft * squashLeft * 3.141592653589793); }
    bool Step(double dt) {
        squashLeft = std::max(0.0, squashLeft - dt / 0.26);
        int steps = std::max(1, static_cast<int>(std::ceil(dt * 240)));
        double sub = dt / steps;
        for (int n = 0; n < steps && height != 0; n++) {
            speed = height < 0 ? B - height / 0.04 : speed - 900 * sub;
            height += speed * sub;
            if (speed < 0 && height <= 0) { height = 0; speed = 0; squashLeft = 1; return true; }
        }
        return false;
    }
};

// Fast premultiplied composite of a same-size layer over dst (64-bit skip on clear pixels).
static void CompositeLayer(Buffer& dst, const Buffer& layer) {
    if (dst.w != layer.w || dst.h != layer.h) return;
    const uint8_t* srow = layer.DataC();
    uint8_t* drow = dst.Data();
    size_t rowBytes = static_cast<size_t>(dst.w) * 4;
    for (int y = 0; y < dst.h; y++, srow += rowBytes, drow += rowBytes) {
        const uint32_t* sp = reinterpret_cast<const uint32_t*>(srow);
        int x = 0;
        for (; x + 1 < dst.w; x += 2) {
            if (*reinterpret_cast<const uint64_t*>(sp + x) == 0) continue;
            for (int k = 0; k < 2; k++) {
                int xx = x + k;
                if (!sp[xx]) continue;
                const uint8_t* s = srow + static_cast<size_t>(xx) * 4;
                uint8_t* d = drow + static_cast<size_t>(xx) * 4;
                uint32_t ia = 255 - s[3];
                d[0] = static_cast<uint8_t>(std::min(255u, s[0] + ((d[0] * ia + 127) / 255)));
                d[1] = static_cast<uint8_t>(std::min(255u, s[1] + ((d[1] * ia + 127) / 255)));
                d[2] = static_cast<uint8_t>(std::min(255u, s[2] + ((d[2] * ia + 127) / 255)));
                d[3] = static_cast<uint8_t>(std::min(255u, s[3] + ((d[3] * ia + 127) / 255)));
            }
        }
        if (x < dst.w && sp[x]) {
            const uint8_t* s = srow + static_cast<size_t>(x) * 4;
            uint8_t* d = drow + static_cast<size_t>(x) * 4;
            uint32_t ia = 255 - s[3];
            d[0] = static_cast<uint8_t>(std::min(255u, s[0] + ((d[0] * ia + 127) / 255)));
            d[1] = static_cast<uint8_t>(std::min(255u, s[1] + ((d[1] * ia + 127) / 255)));
            d[2] = static_cast<uint8_t>(std::min(255u, s[2] + ((d[2] * ia + 127) / 255)));
            d[3] = static_cast<uint8_t>(std::min(255u, s[3] + ((d[3] * ia + 127) / 255)));
        }
    }
}

class Engine {
public:
    // anchors (CSS px, relative to client)
    double kw = 0, kh = 0;                 // client size
    double boxX = 0, boxY = 0, boxW = 0, boxH = 0;
    double greetY = 0;
    std::string shape;
    bool visible = false;

    Drift drift;
    Piles piles;
    std::optional<Controller> controller;
    Wisps wisps;
    Sheds sheds;
    SquashSpring squash;
    PileRenderer pileRenderer, groundRenderer;
    FlakeSheet sheet;
    Look look;
    bool lookLight = false;
    bool sheetReady = false;

    std::vector<Flake> flakes;
    std::vector<WindParticle> wind;
    double activityE = 0, alphaR = 0;
    // Anthropic gates ground behind 600s; Dia sessions are short, so start the
    // ground early (8s) but keep flake-activity ramp from 0 for natural feel.
    // (original 1080s growth constant preserved).
    double elapsedL = 0.0;                 // L: accumulated active seconds
    double visStartMs = 0, lastInputMs = -1e30, lastFitMs = 0;
    double lastX = std::numeric_limits<double>::quiet_NaN();
    Pt2 lastPointerRaw{0, 0};
    bool hasLastPointer = false;
    double groundFitW = 0, groundFitH = 0;

    void SetTheme(bool light) {
        if (sheetReady && light == lookLight) return;
        lookLight = light;
        look.Build(light ? LightPalette() : DarkPalette());
        sheet.Build(look.pal);
        sheetReady = true;
    }
    bool Measure(double clientW, double clientH, double bx, double by, double bw, double bh, double corner) {
        kw = clientW; kh = clientH;
        greetY = by - 150;
        boxX = bx; boxY = by; boxW = bw; boxH = bh;
        bool wasVisible = visible;
        visible = clientW > 0 && bw > 0 && bh > 0;
        if (visible != wasVisible) visStartMs = NowMs();
        if (!visible) return false;
        std::string newShape = std::to_string(static_cast<int>(std::round(bw)));
        if (newShape != shape) {
            // Debounce rebuilds during window drags: recreating the drift +
            // pile profiles every frame is the main resize-jank source. Only
            // rebuild once the width has been stable for 60ms (or never built).
            double nowMeasure = NowMs();
            if (newShape != pendingShape) { pendingShape = newShape; shapeChangeMs = nowMeasure; }
            bool settled = !controller || (nowMeasure - shapeChangeMs >= 60 && nowMeasure - lastRebuildMs >= 150);
            if (settled) {
                shape = newShape;
                pendingShape.clear();
                lastRebuildMs = nowMeasure;
                double fill = controller ? drift.Fill() : 1.0;
                Drift nd(bw, corner, fill);
                auto oldBalls = controller ? controller->balls.all : std::vector<std::shared_ptr<Ball>>{};
                drift = std::move(nd);
                piles.FitBox(drift.width);
                controller.emplace(&drift, &piles.onBox);
                if (!oldBalls.empty()) {
                    controller->balls.all = oldBalls;
                }
            }
        }
        // squash spring follows small card top movements (resets cleanly on hide/teleport).
        if (lastTop > -1e29 && std::abs(by - lastTop) > 0.5) {
            double dy = lastTop - by;
            if (std::abs(dy) <= 120.0) squash.MoveGround(std::round(dy));
            else { squash.height = 0; squash.speed = 0; squash.squashLeft = 0; }
        }
        lastTop = by;
        return true;
    }
    void ResetAnchor() {
        lastTop = -1e30;
        squash.height = 0;
        squash.speed = 0;
        squash.squashLeft = 0;
    }
    static double NowMs() {
        static LARGE_INTEGER freq{};
        if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
        LARGE_INTEGER c{};
        QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
    }
    double ActivityRamp(double nowMs) const {  // J(t)
        return Clamp((nowMs - visStartMs - 300000) / 3300000, 0.0, 1.0);
    }
    // pointer move in client CSS coords (t)
    void PointerMove(double cx, double cy, double timeMs) {
        if (!visible || !sheetReady) return;
        Pt2 p{cx - boxX - 3 - 0, boxY - cy};
        // driver: q.point({x: t.x-p.x-3, z: p.y-t.y}, j===undefined)
        bool first = std::isnan(lastX);
        controller->Point(p, first);
        Pt2 origin{boxX + 3, boxAdjustedY()};
        double prevX = std::isnan(lastX) ? cx : lastX;
        piles.Dig(prevX, {cx, cy}, timeMs, origin, kh,
                  controller->balls.pushed ? std::optional<double>(controller->balls.pushed->x) : std::nullopt);
        // wind samples (Ze)
        if (hasLastPointer && timeMs - lastTimeMs <= 250) {
            double dx = cx - lastPointerRaw.x, dy = cy - lastPointerRaw.y;
            double dist = std::hypot(dx, dy);
            if (dist >= 14) {
                double speed = dist / (timeMs - lastTimeMs + 1);
                double k = std::min(1.25, 0.45 + 0.6 * speed) * std::min(1.0, 90 / dist);
                wind.push_back({cx, cy, dx * k, -dy * k, 1.0});
            }
        }
        lastPointerRaw = {cx, cy};
        lastTimeMs = timeMs;
        hasLastPointer = true;
        lastX = cx;
        lastInputMs = timeMs;
        Wake();
    }
    void PointerLeave() { lastX = std::numeric_limits<double>::quiet_NaN(); }
    bool ButtonDown(double cx, double cy, double timeMs) {
        if (!visible || !sheetReady) return false;
        // driver nt(): grab only when over snow/balls, not over interactive elements.
        // The chat box interior is interactive; the pile sits above its top edge.
        Pt2 p{cx - boxX - 3, boxAdjustedY() - cy};
        controller->Point(p, std::isnan(lastX));
        if (!controller->CanGrab()) return false;
        if (cy > boxY + 4) return false;  // inside the card itself: leave clicks to Dia
        controller->Grab();
        lastInputMs = timeMs;
        Wake();
        return true;
    }
    void ButtonUp() {
        if (controller) controller->balls.Drop();
    }
    // Clamp negative height so the overlay (which sits ABOVE Dia) never draws
    // the snow pile down inside the chatbox when the card grows upward.
    double boxAdjustedY() const { return boxY - std::max(0.0, squash.height); }
    bool Wake() { return true; }

    // one frame: dt seconds; layout here is Dia-specific (no DOM content rects).
    void Step(double dtRaw, double nowMs) {
        if (!visible || !controller) return;
        double dt = std::min(0.25, std::max(0.0, dtRaw));
        combinedCache = CombinedHeights();
        if (squash.Step(dt)) {
            sheds.Shed(-1, combinedCache);
            sheds.Shed(1, combinedCache);
            controller->balls.WobbleHeads(-1);
        }
        double adjY = boxAdjustedY();
        // layout (de/he equivalents): generous space above/below on Dia's home page
        double aboveBox = 140.0;
        double belowContent = kh > 0 ? std::max(0.0, kh - (boxY + boxH)) : 0;

        bool idle = (nowMs - visStartMs) > (DiaForeground() ? 7200000.0 : 180000.0);
        activityE = std::max(ActivityRamp(nowMs), activityE - dt / 4);
        if (activityE < 0) activityE = 0;
        alphaR = sheetReady ? Clamp(alphaR + (idle ? -dt : dt) / 1.5, 0.0, 1.0) : 0;

        for (auto& w : wind) w.strength *= std::exp(-dt / 1.05);
        std::vector<WindParticle> keepWind;
        for (auto& w : wind) if (w.strength > 0.03) keepWind.push_back(w);
        wind = std::move(keepWind);
        if (static_cast<int>(wind.size()) > 160) wind.erase(wind.begin(), wind.begin() + (wind.size() - 160));

        bool active = controller->Step(dt, boxH + squash.height);
        if (controller->balls.CountNewSnowman() && g_host && g_host->log)
            g_host->log("HolidaySeason: snowman built (claudeai.meandering_orbit.built)");

        elapsedL += dt;
        if (elapsedL > 8.0 && elapsedL - lastFitSec > 0.5) {
            lastFitSec = elapsedL;
            piles.FitGround(static_cast<int>(std::ceil(kw)) + 3, static_cast<int>(std::min(kw, kh)));
        }
        drift.BuildUp(dt);
        auto before = piles.onBox.depth;
        piles.KeepWithin(aboveBox, belowContent, dt, (nowMs - lastInputMs) < 600);
        piles.Grow(dt, elapsedL);
        controller->balls.SinkWithPile(before);
        auto inside = [&](double x, double y) {
            return !(x > boxX && x < boxX + boxW && y > adjY && y < adjY + boxH + 34);
        };
        piles.Step(dt, elapsedL, {boxX + 3, adjY}, kh, inside);

        wisps.Step(combinedCache, dt, elapsedL);
        sheds.Step(dt, drift.floor_, combinedCache);
        (void)active;
    }
    std::vector<double> CombinedHeights() {
        // ue(q, K.onBox) = j({drift, bank}, onBox)
        std::vector<double> out(drift.width, 0);
        for (int i = 0; i < drift.width; i++) {
            double bankD = (controller && i < static_cast<int>(controller->bank.depth.size())) ? controller->bank.depth[i] : 0;
            double base = std::max(drift.depth[i], bankD);
            double n = piles.onBox.depth[i];
            double edge = std::min(i, drift.width - 1 - i);
            out[i] = base + (7 * EdgeProfile(edge, 26) - base) * std::min(1.0, n / 30) + n;
        }
        return out;
    }
    bool DiaForeground() const {
        HWND fg = GetForegroundWindow();
        HWND ownership = nullptr;
        { std::lock_guard<std::mutex> lk(g_shared.mx); ownership = g_shared.mainHwnd; }
        return ownership && (fg == ownership || GetAncestor(fg, GA_ROOT) == ownership);
    }

    bool IsIdle() const {
        if (alphaR > 0.02 || !controller) return false;
        auto& b = controller->balls;
        return b.all.empty() && b.plops.empty() && drift.crumbs.empty() && piles.grains.empty() &&
               sheds.all.empty() && wisps.all.empty() && !squash.IsMoving() && controller->bank.mass == 0;
    }
    bool IsActivelyAnimating() const {
        if (!controller) return false;
        if (squash.IsMoving() || controller->bank.mass > 0 || controller->balls.held || controller->balls.pushed) return true;
        if (!controller->balls.plops.empty() || !drift.crumbs.empty() || !piles.grains.empty() || !sheds.all.empty()) return true;
        return !wind.empty();
    }
    void Render(Buffer& dst, double scale) {
        if (!visible || !controller || !sheetReady) return;
        double adjY = boxAdjustedY();
        double hs = squash.HeightScale();
        DrawFlakes(dst, scale);
        // pile repaint check (sheet itself is drawn later, after balls - driver ze() order)
        std::vector<double> combined = (static_cast<int>(combinedCache.size()) == drift.width) ? combinedCache : CombinedHeights();
        if (pileRenderer.HasChanged(combined, true) && pendingShape.empty())
            pileRenderer.Repaint(look, combined, true, 0);
        // crumbs of the drift (se)
        {
            ColorF spray = HexColor(look.pal.spray);
            for (auto& c : drift.crumbs) {
                double alpha = 0.95 * std::min(1.0, 1 + c.z / 110);
                StampCrumb(dst, (boxX + 3 + c.x) * scale, (adjY - c.z * hs) * scale, alpha * scale, c.shape, spray);
            }
        }
        // sheds
        {
            ColorF clump = HexColor(look.pal.clump);
            for (auto& pf : sheds.all) {
                double rad = pf.radius * Smoothstep(0, 0.5, pf.secondsLeft);
                std::vector<Pt> pts;
                for (double a = 0; a < 2 * 3.141592653589793; a += 0.4) {
                    double o2 = a + pf.angle;
                    double rr = rad * (1 + 0.14 * std::sin(2 * o2) + 0.1 * std::sin(3 * o2 + 1));
                    pts.push_back({(boxX + 3 + pf.x + std::cos(a) * rr) * scale, (adjY - (pf.z + std::sin(a) * rr) * hs) * scale});
                }
                FillPolygon(dst, pts, clump);
            }
        }
        // balls + heads, then pile sheet over their bases (driver ze() order).
        // The pile sheet is cached into a layer and only re-blitted when it
        // actually repaints or moves - bilinear sheet sampling every frame
        // over the whole pile bbox was a major per-frame cost.
        DrawBallsAndHeads(dst, scale, hs);
        if (pileRenderer.showing) {
            bool keyChanged = pileLayerKeyX != boxX + 3 || pileLayerKeyY != adjY || pileLayerKeyW != boxW ||
                              pileLayerKeyScale != scale || pileLayerKeyHs != hs;
            if (pileRenderer.version != pileLayerVersion || keyChanged) {
                if (pileLayer.w != dst.w || pileLayer.h != dst.h) pileLayer.Resize(dst.w, dst.h);
                pileLayer.Clear();
                pileRenderer.Blit(pileLayer, boxX + 3, adjY, scale, hs, 140, -3, boxW);
                pileLayerVersion = pileRenderer.version;
                pileLayerKeyX = boxX + 3; pileLayerKeyY = adjY; pileLayerKeyW = boxW;
                pileLayerKeyScale = scale; pileLayerKeyHs = hs;
            }
            CompositeLayer(dst, pileLayer);
        }
        for (auto& plop : controller->balls.plops) DrawPlop(plop, dst, scale, hs);
        // wisps
        {
            ColorF wc = HexColor(look.pal.wisp);
            for (auto& w : wisps.all) {
                double alpha = std::min(0.9, w.secondsLeft) * alphaR;
                auto pts = PuffPath((boxX + 3 + w.x) * scale, (adjY - w.z * hs) * scale,
                                     0.54 * std::pow(2.0, 1.6 * w.seed) * scale, w.seed * 7, w.secondsLeft * (w.seed - 0.5) * 8.4, 1.3);
                ColorF c = wc; c.a *= alpha;
                FillPolygon(dst, pts, c);
            }
        }
        // ground sheet at bottom (drawn after pile in ze())
        {
            auto& gd = piles.ground.depth;
            if (!gd.empty() && groundRenderer.HasChanged(gd, false) && pendingShape.empty())
                groundRenderer.Repaint(look, gd, false, std::min(kw, kh));
            if (groundRenderer.showing) {
                bool keyChanged = groundLayerKeyY != kh || groundLayerKeyScale != scale;
                if (groundRenderer.version != groundLayerVersion || keyChanged) {
                    if (groundLayer.w != dst.w || groundLayer.h != dst.h) groundLayer.Resize(dst.w, dst.h);
                    groundLayer.Clear();
                    groundRenderer.Blit(groundLayer, -1, kh, scale, 1.0, 1e9, -3, kw + 6);
                    groundLayerVersion = groundRenderer.version;
                    groundLayerKeyY = kh; groundLayerKeyScale = scale;
                }
                CompositeLayer(dst, groundLayer);
            }
        }
        // grains (spray thrown by cave-ins), screen coords
        {
            ColorF spray = HexColor(look.pal.spray);
            for (auto& g : piles.grains) {
                double n2 = std::min(1.25, g.secondsLeft * 3);
                StampCrumb(dst, g.x * scale, g.y * scale, n2 * scale, g.shape, spray);
            }
        }
    }
    void DrawBallsAndHeads(Buffer& dst, double scale, double hs) {
        auto& balls = controller->balls;
        std::vector<std::shared_ptr<Ball>> sorted = balls.all;
        std::sort(sorted.begin(), sorted.end(), [](auto& a, auto& b) { return a->z < b->z; });
        double adjY = boxAdjustedY();
        for (auto& b : sorted) {
            const Ball* neighbor = nullptr;
            for (auto& o : balls.all) if (o->on == b) { neighbor = o.get(); break; }
            DrawBallBody(dst, look, *b, neighbor, b->on.get(), scale, boxX + 3, adjY, hs);
        }
        for (auto& b : balls.all)
            if (b->on && b->secondsAsHead > kHeadDelay) DrawHead(dst, *b, *b->on, 0, scale, boxX + 3, adjY, hs);
    }
    void DrawPlop(std::shared_ptr<Plop> plop, Buffer& dst, double scale, double hs) {
        double adjY = boxAdjustedY();
        if (plop->slumped > 0) {
            DrawPlopStack(dst, look, *plop, scale, boxX + 3, adjY);
            return;
        }
        for (size_t i = 0; i < plop->balls.size(); i++) {
            const Ball* neighbor = (i + 1 < plop->balls.size()) ? plop->balls[i + 1].get() : nullptr;
            const Ball* below = (i > 0) ? plop->balls[i - 1].get() : nullptr;
            DrawBallBody(dst, look, *plop->balls[i], neighbor, below, scale, boxX + 3, adjY, hs);
        }
    }
    void DrawFlakes(Buffer& dst, double scale) {
        if (alphaR <= 0.001 && activityE <= 0.001) return;  // fully faded: skip all flake work
        double t = kw, n = kh;
        if (t <= 0 || n <= 0) return;
        double sizeScale = look.pal.flakeSize, speedScale = look.pal.flakeSpeed, amountScale = look.pal.flakeAmount;
        double o = std::min((t * n) / 11000.0 * amountScale, 4000.0);
        double a = std::min(60.0 / amountScale, 4000.0 / (o ? o : 1));
        int target = static_cast<int>(std::round(o * std::pow(a, activityE)));
        double driftTerm = activityE * activityE * (62 + 24 * std::sin(elapsedL / 2.3));
        double fadeS = Clamp((elapsedL - 8.0) / 5.0, 0.0, 1.0);
        while (static_cast<int>(flakes.size()) < target)
            flakes.push_back({Rand01() * t, Rand01() * n, 0, 0, std::pow(Rand01(), 1.6), Rand01() * 7});
        flakes.resize(target);
        double adjY = boxAdjustedY();
        for (auto& l : flakes) {
            double g = l.a + std::sin(elapsedL * (0.3 + l.f * 0.04) + l.f) * (7 + l.e * 12);
            Pt2 windv = WindAt(g, l.b/*y*/);
            double v = std::min(1.0, (3.5 + l.e * 2.5) * lastDt);
            l.c += (windv.x + driftTerm * (0.6 + l.e) - l.c) * v;
            l.d += (windv.y + 30 * activityE - l.d) * v;
            l.a = std::fmod(l.a + l.c * lastDt + t, t);
            if (l.a < 0) l.a += t;
            double fall = (15 + l.e * 20) * speedScale;
            double prevB = l.b;
            l.b = std::max(-20.0, prevB + (fall + l.d) * lastDt);
            double sz = (0.92 + l.e * 0.63) * sizeScale;
            bool overBox = g > boxX && g < boxX + boxW && l.b > adjY && l.b < adjY + boxH + 34;
            if (l.b > n || (prevB <= adjY && overBox)) { l.a = Rand01() * t; l.b = -4; continue; }
            if (overBox) continue;
            double u = look.pal.farAlpha + l.e * (look.pal.nearAlpha - look.pal.farAlpha);
            double hfade = fadeS + (n - l.b) / (n * 0.4);
            u *= std::min({alphaR, hfade, (l.b - 44) / 60});
            if (u <= 0) continue;
            // Anthropic stampFlake(ctx,x,y,size, f/7, L*(f-3.5)*0.2):
            // cell column comes from the time phase, row from the sway seed.
            double phase01 = elapsedL * (l.f - 3.5) * 0.2 / (2 * 3.141592653589793);
            sheet.Stamp(dst, g, l.b, sz, phase01, l.f / 7, scale, u);
        }
    }
    Pt2 WindAt(double x, double y) const {
        if (wind.empty()) return {0, 0};
        double ax = 0, ay = 0;
        for (auto& e : wind) {
            double dx = x - e.x, dy = y - e.y;
            if (std::abs(dx) > 315 || std::abs(dy) > 315) continue;
            double o = e.strength * std::exp(-(dx * dx + dy * dy) / (2 * 105.0 * 105.0));
            double s = (e.vx * dy - e.vy * dx) / (105.0 * 105.0);
            ax += o * (e.vx - s * dy);
            ay += o * (e.vy + s * dx);
        }
        double norm = std::hypot(1.0, std::hypot(ax, ay) / 340) / 0.4;
        return {ax / norm, ay / norm};
    }

    double lastDt = 0.0;
    double lastFitSec = 0;
    std::vector<double> combinedCache;  // computed once per Step, reused by Render
    std::string pendingShape;
    double shapeChangeMs = 0, lastRebuildMs = 0;
    Buffer pileLayer, groundLayer;
    int pileLayerVersion = -1, groundLayerVersion = -1;
    double pileLayerKeyX = 1e30, pileLayerKeyY = 0, pileLayerKeyW = 0, pileLayerKeyScale = 0, pileLayerKeyHs = 0;
    double groundLayerKeyY = 0, groundLayerKeyScale = 0;
    double lastTimeMs = 0;
    double lastTop = -1e30;
};

// ------------------------------------------------------------------ overlay window + anim thread
static Engine g_engine;
static Buffer g_frame;
static HBITMAP g_dib = nullptr;
static HDC g_memdc = nullptr;
static void* g_dibBits = nullptr;
static int g_dibW = 0, g_dibH = 0;

static bool IsWindowCloaked(HWND hwnd) {
    BOOL cloaked = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

// Sandwich g_overlay strictly immediately above mainHwnd and below every other
// window sitting in front of mainHwnd (Settings, Notepad, Chrome, taskbar).
static void KeepOverlaySandwiched(HWND mainHwnd) {
    if (!g_overlay || !mainHwnd || !IsWindow(g_overlay) || !IsWindow(mainHwnd)) return;
    if (GetWindow(g_overlay, GW_HWNDNEXT) == mainHwnd) return;
    HWND above = GetWindow(mainHwnd, GW_HWNDPREV);
    while (above && above == g_overlay) above = GetWindow(above, GW_HWNDPREV);
    HWND insertAfter = (!above || (GetWindowLongW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) ? HWND_TOP : above;
    SetWindowPos(g_overlay, insertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// Fast check: is mainHwnd completely covered by a non-transparent window above it,
// or is a same-process Settings window overlapping it?
static bool IsMainWindowFullyOccluded(HWND mainHwnd, const RECT& clientScreen) {
    DWORD selfPid = GetCurrentProcessId();
    // Always hide if a same-process "Settings" window overlaps mainHwnd's client area.
    for (HWND h = FindWindowExW(nullptr, nullptr, L"WinUIDesktopWin32WindowClass", L"Settings");
         h; h = FindWindowExW(nullptr, h, L"WinUIDesktopWin32WindowClass", L"Settings")) {
        if (h == g_overlay || h == mainHwnd || !IsWindowVisible(h) || IsIconic(h) || IsWindowCloaked(h)) continue;
        DWORD wpid = 0;
        GetWindowThreadProcessId(h, &wpid);
        if (wpid != selfPid) continue;
        RECT r{}, inter{};
        if (GetWindowRect(h, &r) && IntersectRect(&inter, &r, &clientScreen) &&
            (inter.right - inter.left) >= 100 && (inter.bottom - inter.top) >= 100) {
            return true;
        }
    }
    if (GetForegroundWindow() == mainHwnd) return false;
    RECT target = clientScreen;
    int tw = target.right - target.left, th = target.bottom - target.top;
    if (tw <= 0 || th <= 0) return true;
    for (HWND h = GetWindow(mainHwnd, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV)) {
        if (h == g_overlay || !IsWindowVisible(h) || IsIconic(h) || IsWindowCloaked(h)) continue;
        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if (ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW)) continue;
        RECT r{};
        if (!GetWindowRect(h, &r)) continue;
        if (r.left <= target.left + 8 && r.top <= target.top + 8 &&
            r.right >= target.right - 8 && r.bottom >= target.bottom - 8) {
            return true;
        }
    }
    return false;
}

static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ClearFrameRect(Buffer& frame, double xCss, double yCss, double wCss, double hCss, double scale) {
    if (wCss <= 0 || hCss <= 0 || frame.w <= 0 || frame.h <= 0) return;
    int x0 = std::max(0, static_cast<int>(std::floor(xCss * scale)));
    int y0 = std::max(0, static_cast<int>(std::floor(yCss * scale)));
    int x1 = std::min(frame.w, static_cast<int>(std::ceil((xCss + wCss) * scale)));
    int y1 = std::min(frame.h, static_cast<int>(std::ceil((yCss + hCss) * scale)));
    if (x0 >= x1 || y0 >= y1) return;
    size_t rowBytes = static_cast<size_t>(x1 - x0) * 4;
    for (int y = y0; y < y1; ++y) {
        std::memset(frame.At(x0, y), 0, rowBytes);
    }
}

struct Win32MenuMaskCtx {
    DWORD pid = 0;
    Buffer* frame = nullptr;
    RECT clientScreen{0, 0, 0, 0};
    double dpiScale = 1.0;
    double renderScale = 1.0;
};

static BOOL CALLBACK EnumWin32MenusProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<Win32MenuMaskCtx*>(lp);
    if (!IsWindowVisible(hwnd) || hwnd == g_overlay) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, _countof(cls));
    if (std::wcscmp(cls, L"#32768") != 0) return TRUE;
    RECT r{};
    if (!GetWindowRect(hwnd, &r)) return TRUE;
    double xCss = (r.left - ctx->clientScreen.left) / ctx->dpiScale;
    double yCss = (r.top - ctx->clientScreen.top) / ctx->dpiScale;
    double wCss = (r.right - r.left) / ctx->dpiScale;
    double hCss = (r.bottom - r.top) / ctx->dpiScale;
    ClearFrameRect(*ctx->frame, xCss - 4, yCss - 4, wCss + 8, hCss + 12, ctx->renderScale);
    return TRUE;
}

static bool EnsureOverlay(HWND owner) {
    if (!owner || !IsWindow(owner)) return false;
    if (g_overlay && IsWindow(g_overlay)) {
        if (GetWindow(g_overlay, GW_OWNER) == owner) return true;
        DestroyWindow(g_overlay);
        g_overlay = nullptr;
    }
    HINSTANCE inst = GetModuleHandleW(L"HolidaySeason.dll");
    if (!inst) inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DiaTweaksHolidaySeason";
    RegisterClassW(&wc);
    g_overlay = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        wc.lpszClassName, L"", WS_POPUP,
        0, 0, 1, 1, owner, nullptr, inst, nullptr);
    if (g_overlay) SetTimer(g_overlay, 1, 16, nullptr);
    return g_overlay != nullptr;
}

static DWORD WINAPI AnimThread(LPVOID) {
    // message queue for timer
    MSG msg{};
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, 0x0002 /* PM_NOINVALIDATE */);

    double lastMs = Engine::NowMs();
    bool lastButton = false;
    POINT lastCursor{-1, -1};
    bool haveCursor = false;
    bool idle = false;
    double smX = 0, smY = 0, smW = 0, smH = 0;
    bool smInit = false;
    double showStableSince = 0;
    double lastInteractionMs = -1e30;
    DWORD frameWaitMs = 33;

    while (!g_stopAnim.load()) {
        // Event-driven wait: 0% CPU while hidden/occluded, adaptive FPS when visible.
        if (g_wakeEvent) {
            MsgWaitForMultipleObjectsEx(1, &g_wakeEvent, frameWaitMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        } else {
            MsgWaitForMultipleObjectsEx(0, nullptr, frameWaitMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) break;
        }
        double nowMs = Engine::NowMs();
        double dt = (nowMs - lastMs) / 1000.0;
        lastMs = nowMs;
        if (dt > 0.25) dt = 0.25;
        g_engine.lastDt = dt;

        // snapshot shared state
        bool enabled = false, hasBox = false, light = false, popupHideAll = false;
        double bx = 0, by = 0, bw = 0, bh = 0, corner = 18, dpiScale = 1.0;
        RECT clientScreen{0, 0, 0, 0};
        HWND mainHwnd = nullptr;
        std::vector<RectF> popupRects;
        {
            std::lock_guard<std::mutex> lk(g_shared.mx);
            enabled = g_shared.enabled;
            hasBox = g_shared.hasBox && !g_newTabHidden.load();
            bx = g_shared.boxX; by = g_shared.boxY; bw = g_shared.boxW; bh = g_shared.boxH;
            corner = g_shared.cornerRadius;
            light = g_shared.lightTheme;
            mainHwnd = g_shared.mainHwnd;
            dpiScale = g_shared.dpiScale;
            clientScreen = g_shared.clientScreen;
            popupRects = g_shared.popupRects;
            popupHideAll = g_shared.popupHideAll;
        }
        // Defer creating g_overlay until we have a valid owner HWND so it is
        // never created unowned (an unowned WS_POPUP gets buried behind Dia the
        // moment the user clicks Dia to dismiss an auto-hidden taskbar).
        if (!mainHwnd || !IsWindow(mainHwnd)) {
            if (g_overlay && IsWindowVisible(g_overlay)) ShowWindow(g_overlay, SW_HIDE);
            frameWaitMs = 500;
            continue;
        }
        if (!EnsureOverlay(mainHwnd)) {
            frameWaitMs = 200;
            continue;
        }
        // Fresh client rect every frame so window resizes / auto-hide taskbar stay locked.
        {
            POINT o{0, 0};
            ClientToScreen(mainHwnd, &o);
            RECT cr{};
            GetClientRect(mainHwnd, &cr);
            clientScreen = {o.x, o.y, o.x + (cr.right - cr.left), o.y + (cr.bottom - cr.top)};
            UINT dpi = GetDpiForWindow(mainHwnd);
            if (dpi) dpiScale = dpi / 96.0;
        }
        int clientWpx = clientScreen.right - clientScreen.left;
        int clientHpx = clientScreen.bottom - clientScreen.top;
        bool occluded = IsMainWindowFullyOccluded(mainHwnd, clientScreen);
        bool show = enabled && hasBox && !popupHideAll && !occluded && IsWindow(mainHwnd) && !IsIconic(mainHwnd) &&
                    clientWpx > 50 && clientHpx > 50 && !g_newTabHidden.load();
        if (!show) {
            smInit = false;
            idle = false;
            showStableSince = 0;
            g_engine.ResetAnchor();
            if (g_overlay && IsWindowVisible(g_overlay)) ShowWindow(g_overlay, SW_HIDE);
            // Sleep quietly until woken by tab switch / focus / shutdown.
            frameWaitMs = occluded ? 120 : 500;
            continue;
        }
        // Wait for the new-tab page content to paint & settle before showing,
        // then smoothly fade in over 180ms via DWM SourceConstantAlpha (zero CPU).
        if (showStableSince == 0) showStableSince = nowMs;
        double sinceShow = nowMs - showStableSince;
        if (sinceShow < 180.0) {
            if (g_overlay && IsWindowVisible(g_overlay)) ShowWindow(g_overlay, SW_HIDE);
            frameWaitMs = 16;
            continue;
        }
        uint8_t windowAlpha = static_cast<uint8_t>(std::round(255.0 * Clamp((sinceShow - 180.0) / 180.0, 0.0, 1.0)));

        double renderScale = std::min(2.0, dpiScale);
        double clientWcss = clientWpx / dpiScale;
        double clientHcss = clientHpx / dpiScale;

        g_engine.SetTheme(light);
        // Snap Y and H directly so typing/expanding the composer never lets snow
        // lag inside the chat box; gently smooth horizontal drifts only.
        if (!smInit || std::abs(bx - smX) > 250 || std::abs(by - smY) > 250) {
            smX = bx; smY = by; smW = bw; smH = bh; smInit = true;
            g_engine.ResetAnchor();
        } else {
            auto approach = [](double cur, double target, double k) {
                double d = target - cur;
                return std::abs(d) < 0.5 ? target : cur + d * k;
            };
            smX = approach(smX, bx, 0.45);
            smW = approach(smW, bw, 0.45);
            smY = by;
            smH = bh;
        }
        bool vis = g_engine.Measure(clientWcss, clientHcss, smX, smY, smW, smH, corner);

        // pointer polling (client CSS coords) - only when mainHwnd is foreground
        bool isFg = (GetForegroundWindow() == mainHwnd);
        POINT cur{};
        bool havePos = isFg && GetCursorPos(&cur) != FALSE;
        bool inClient = havePos && cur.x >= clientScreen.left && cur.x < clientScreen.right &&
                        cur.y >= clientScreen.top && cur.y < clientScreen.bottom;
        bool button = isFg && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        if (inClient && vis) {
            double cx = (cur.x - clientScreen.left) / dpiScale;
            double cy = (cur.y - clientScreen.top) / dpiScale;
            if (!haveCursor || cur.x != lastCursor.x || cur.y != lastCursor.y) {
                g_engine.PointerMove(cx, cy, nowMs);
                lastCursor = cur;
                haveCursor = true;
                lastInteractionMs = nowMs;
            }
            if (button && !lastButton) { g_engine.ButtonDown(cx, cy, nowMs); lastInteractionMs = nowMs; }
            if (!button && lastButton) { g_engine.ButtonUp(); lastInteractionMs = nowMs; }
        } else {
            if (haveCursor && !inClient) { g_engine.PointerLeave(); haveCursor = false; }
            if (!button && lastButton) g_engine.ButtonUp();
        }
        lastButton = button;

        g_engine.Step(dt, nowMs);
        idle = g_engine.IsIdle();

        // Render directly into the DIB backing store (eliminates 4MB memcpy per frame).
        int bwPx = static_cast<int>(std::round(clientWcss * renderScale));
        int bhPx = static_cast<int>(std::round(clientHcss * renderScale));
        if (bwPx > 0 && bhPx > 0) {
            if (!g_memdc) g_memdc = CreateCompatibleDC(nullptr);
            if (g_dib && (bwPx != g_dibW || bhPx != g_dibH)) {
                DeleteObject(g_dib); g_dib = nullptr; g_dibBits = nullptr;
            }
            if (!g_dib) {
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = bwPx;
                bi.bmiHeader.biHeight = -bhPx;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                g_dib = CreateDIBSection(g_memdc, &bi, DIB_RGB_COLORS, &g_dibBits, nullptr, 0);
                g_dibW = bwPx; g_dibH = bhPx;
            }
            if (g_dib && g_dibBits) {
                g_frame.Attach(static_cast<uint8_t*>(g_dibBits), bwPx, bhPx);
                g_frame.Clear();
                g_engine.Render(g_frame, renderScale);
                // Mask out open WinUI menus/flyouts (and their drop shadow margin) so snow stays behind them.
                for (const auto& pr : popupRects) {
                    ClearFrameRect(g_frame, pr.x, pr.y, pr.w, pr.h, renderScale);
                }
                // Only enumerate desktop windows for Win32 menus when one actually exists.
                if (FindWindowW(L"#32768", nullptr)) {
                    Win32MenuMaskCtx mctx{GetCurrentProcessId(), &g_frame, clientScreen, dpiScale, renderScale};
                    EnumWindows(EnumWin32MenusProc, reinterpret_cast<LPARAM>(&mctx));
                }
                HGDIOBJ oldObj = SelectObject(g_memdc, g_dib);
                POINT dstPt{clientScreen.left, clientScreen.top};
                SIZE sz{bwPx, bhPx};
                POINT srcPt{0, 0};
                BLENDFUNCTION bf{};
                bf.BlendOp = AC_SRC_OVER;
                bf.BlendFlags = 0;
                bf.SourceConstantAlpha = windowAlpha;
                bf.AlphaFormat = AC_SRC_ALPHA;
                UpdateLayeredWindow(g_overlay, nullptr, &dstPt, &sz, g_memdc, &srcPt, 0, &bf, ULW_ALPHA);
                if (oldObj) SelectObject(g_memdc, oldObj);
                // Sandwich strictly above mainHwnd and below Settings / other windows
                // BEFORE showing so it can never flash over another window.
                KeepOverlaySandwiched(mainHwnd);
                if (!IsWindowVisible(g_overlay)) {
                    ShowWindow(g_overlay, SW_SHOWNOACTIVATE);
                    KeepOverlaySandwiched(mainHwnd);
                }
            }
        }
        // Adaptive cadence: 60fps only while interacting, 30fps passive snowfall,
        // 15fps when unfocused, 100ms when idle.
        bool active = g_engine.IsActivelyAnimating() || (nowMs - lastInteractionMs) < 600.0;
        if (idle) frameWaitMs = 100;
        else if (!isFg) frameWaitMs = 66;
        else if (active) frameWaitMs = 16;
        else frameWaitMs = 33;
    }
    if (g_overlay) { DestroyWindow(g_overlay); g_overlay = nullptr; }
    if (g_dib) { DeleteObject(g_dib); g_dib = nullptr; g_dibBits = nullptr; g_dibW = 0; g_dibH = 0; }
    if (g_memdc) { DeleteDC(g_memdc); g_memdc = nullptr; }
    return 0;
}

static void StartAnimThread() {
    if (g_animThread) return;
    if (!g_wakeEvent) g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stopAnim.store(false);
    g_animThread = CreateThread(nullptr, 0, AnimThread, nullptr, 0, nullptr);
}
static void StopAnimThread() {
    g_stopAnim.store(true);
    SignalAnimWake();
    if (g_animThread) {
        WaitForSingleObject(g_animThread, 2000);
        CloseHandle(g_animThread);
        g_animThread = nullptr;
    }
    if (g_wakeEvent) {
        CloseHandle(g_wakeEvent);
        g_wakeEvent = nullptr;
    }
}

// ------------------------------------------------------------------ Dia bounds (UI thread)
static bool TryGetElementBounds(mux::FrameworkElement fe, double& x, double& y, double& w, double& h) {
    try {
        if (!fe) return false;
        if (fe.Visibility() != mux::Visibility::Visible) return false;
        if (fe.ActualWidth() < 1 || fe.ActualHeight() < 1) return false;
        // TransformToVisual root -> DIP coords relative to client origin
        auto transform = fe.TransformToVisual(mux::UIElement{nullptr});
        wf::Point p = transform.TransformPoint(wf::Point{0, 0});
        x = p.X; y = p.Y; w = fe.ActualWidth(); h = fe.ActualHeight();
        return std::isfinite(x) && std::isfinite(y) && w > 0 && h > 0;
    } catch (...) {
        return false;
    }
}

static bool TryGetElementBoundsPeer(mux::FrameworkElement fe, HWND mainHwnd, double& x, double& y, double& w, double& h) {
    try {
        if (!fe || !mainHwnd) return false;
        auto peer = winrt::Microsoft::UI::Xaml::Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(fe);
        if (!peer) return false;
        wf::Rect r = peer.GetBoundingRectangle();
        if (r.Width < 1 || r.Height < 1) return false;
        POINT origin{0, 0};
        ClientToScreen(mainHwnd, &origin);
        UINT dpi = GetDpiForWindow(mainHwnd);
        double scale = dpi ? dpi / 96.0 : 1.0;
        if (scale <= 0) scale = 1.0;
        x = (r.X - origin.x) / scale;
        y = (r.Y - origin.y) / scale;
        w = r.Width / scale;
        h = r.Height / scale;
        return std::isfinite(x) && std::isfinite(y) && w > 0 && h > 0;
    } catch (...) {
        return false;
    }
}

static bool HasVisibleBackground(mux::FrameworkElement const& fe) {
    try {
        muxm::Brush brush{nullptr};
        if (auto bd = fe.try_as<muxc::Border>()) brush = bd.Background();
        else if (auto p = fe.try_as<muxc::Panel>()) brush = p.Background();
        else if (auto c = fe.try_as<muxc::Control>()) brush = c.Background();
        if (!brush) return false;
        if (auto scb = brush.try_as<muxm::SolidColorBrush>()) return scb.Color().A > 16;
        return true;
    } catch (...) {
        return false;
    }
}

static void CollectPopupRectsFromElement(mux::FrameworkElement const& rootEl, HWND mainHwnd, double clientWcss, double clientHcss,
                                         std::vector<RectF>& outRects, bool& outHideAll, int depth, int& visited, std::string* outReason) {
    if (!rootEl || depth > 16 || visited > 256 || outHideAll) return;
    visited++;
    try {
        if (rootEl.Visibility() != mux::Visibility::Visible) return;
        std::wstring cls = std::wstring(winrt::get_class_name(rootEl));
        if (cls.find(L"ToolTip") != std::wstring::npos) return;

        double x = 0, y = 0, w = 0, h = 0;
        if (!TryGetElementBounds(rootEl, x, y, w, h) && !TryGetElementBoundsPeer(rootEl, mainHwnd, x, y, w, h)) return;
        if (w < 20 || h < 20) return;

        bool isDialog = cls.find(L"ContentDialog") != std::wstring::npos ||
                        cls.find(L"NavigationView") != std::wstring::npos ||
                        cls.find(L"Settings") != std::wstring::npos;
        bool isMenuPresenter = cls.find(L"MenuFlyoutPresenter") != std::wstring::npos ||
                               cls.find(L"FlyoutPresenter") != std::wstring::npos ||
                               cls.find(L"CommandBarFlyout") != std::wstring::npos ||
                               cls.find(L"TeachingTip") != std::wstring::npos ||
                               cls.find(L"PopupBorder") != std::wstring::npos;

        if (isDialog) {
            outHideAll = true;
            if (outReason) {
                char buf[160]{};
                snprintf(buf, sizeof(buf), "popup-dialog %.0fx%.0f", w, h);
                *outReason = buf;
            }
            return;
        }

        bool fullWindow = (clientWcss > 100 && clientHcss > 100 && w >= clientWcss * 0.85 && h >= clientHcss * 0.85);
        if (fullWindow) {
            if (HasVisibleBackground(rootEl)) {
                outHideAll = true;
                if (outReason) *outReason = "popup-fullwindow";
                return;
            }
            int count = muxm::VisualTreeHelper::GetChildrenCount(rootEl);
            for (int i = 0; i < count && visited <= 256 && !outHideAll; ++i) {
                if (auto ch = muxm::VisualTreeHelper::GetChild(rootEl, i).try_as<mux::FrameworkElement>()) {
                    CollectPopupRectsFromElement(ch, mainHwnd, clientWcss, clientHcss, outRects, outHideAll, depth + 1, visited, outReason);
                }
            }
            return;
        }

        if (isMenuPresenter || HasVisibleBackground(rootEl)) {
            if (w >= 380 && h >= 280) {
                outHideAll = true;
                if (outReason) {
                    char buf[160]{};
                    snprintf(buf, sizeof(buf), "popup-large %.0f,%.0f %.0fx%.0f", x, y, w, h);
                    *outReason = buf;
                }
                return;
            }
            // Subtle shadow margin so snow never overlaps a menu's drop shadow.
            outRects.push_back({x - 6, y - 6, w + 12, h + 16});
            return;
        }

        size_t before = outRects.size();
        int count = muxm::VisualTreeHelper::GetChildrenCount(rootEl);
        for (int i = 0; i < count && visited <= 256 && !outHideAll; ++i) {
            if (auto ch = muxm::VisualTreeHelper::GetChild(rootEl, i).try_as<mux::FrameworkElement>()) {
                CollectPopupRectsFromElement(ch, mainHwnd, clientWcss, clientHcss, outRects, outHideAll, depth + 1, visited, outReason);
            }
        }
        if (depth == 0 && !outHideAll && outRects.size() == before) {
            outRects.push_back({x - 6, y - 6, w + 12, h + 16});
        }
    } catch (...) {}
}

static bool IsSameOrDescendant(mux::DependencyObject el, mux::DependencyObject const& ancestor) {
    if (!el || !ancestor) return false;
    try {
        for (int depth = 0; el && depth < 48; ++depth) {
            if (el == ancestor) return true;
            el = muxm::VisualTreeHelper::GetParent(el);
        }
    } catch (...) {}
    return false;
}

// Detect any in-tree modal overlay (like Dia's Settings dialog) drawn above CommandBarCard
// inside the same XamlRoot, even when it is NOT a Popup and regardless of nesting depth.
static void CheckCardCoveredByInTreeOverlay(mux::XamlRoot const& xamlRoot, mux::FrameworkElement const& card,
                                          double cx, double cy, double cw, double ch, HWND mainHwnd,
                                          std::vector<RectF>& outRects, bool& outHideAll, std::string* outReason) {
    if (outHideAll || !xamlRoot || !card || cw < 40 || ch < 20) return;
    try {
        auto rootContent = xamlRoot.Content();
        if (!rootContent) return;
        wf::Point probe{static_cast<float>(cx + cw * 0.5), static_cast<float>(cy + ch * 0.5)};
        auto hits = muxm::VisualTreeHelper::FindElementsInHostCoordinates(probe, rootContent);
        if (!hits) return;

        for (auto const& ui : hits) {
            if (!ui) continue;
            if (ui == card) break; // Reached the chatbox itself; everything after is behind it.
            if (IsSameOrDescendant(ui, card)) continue; // Inside the chatbox (TextBox/buttons).
            if (IsSameOrDescendant(card, ui)) continue; // Ancestor wrapper containing the chatbox.

            auto fe = ui.try_as<mux::FrameworkElement>();
            if (!fe) continue;
            if (fe.Visibility() != mux::Visibility::Visible) continue;
            if (fe.Opacity() <= 0.1) continue;

            std::wstring cls = std::wstring(winrt::get_class_name(fe));
            if (cls.find(L"ToolTip") != std::wstring::npos) continue;

            double x = 0, y = 0, w = 0, h = 0;
            if (!TryGetElementBounds(fe, x, y, w, h) && !TryGetElementBoundsPeer(fe, mainHwnd, x, y, w, h)) continue;
            if (w < 120 || h < 120) continue;

            bool isModalType = cls.find(L"ContentDialog") != std::wstring::npos ||
                               cls.find(L"NavigationView") != std::wstring::npos ||
                               cls.find(L"Settings") != std::wstring::npos;
            if (!isModalType && !HasVisibleBackground(fe)) continue;

            if (isModalType || (w >= 260 && h >= 220)) {
                outHideAll = true;
                if (outReason) {
                    std::string clsA;
                    for (wchar_t c : cls) clsA.push_back((c >= 32 && c < 127) ? static_cast<char>(c) : '?');
                    char buf[200]{};
                    snprintf(buf, sizeof(buf), "hit-modal %s %.0f,%.0f %.0fx%.0f", clsA.c_str(), x, y, w, h);
                    *outReason = buf;
                }
                return;
            }
            outRects.push_back({x - 6, y - 6, w + 12, h + 16});
        }
    } catch (...) {}
}

static void RefreshPopups(mux::XamlRoot const& xamlRoot, HWND mainHwnd, std::vector<RectF>& outRects, bool& outHideAll,
                          std::string* outReason = nullptr) {
    outRects.clear();
    outHideAll = false;
    if (!xamlRoot || !mainHwnd || !IsWindow(mainHwnd)) return;

    try {
        auto pops = muxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(xamlRoot);
        if (pops.Size() == 0) return;
        RECT cr{};
        GetClientRect(mainHwnd, &cr);
        UINT dpi = GetDpiForWindow(mainHwnd);
        double dpiScale = dpi ? dpi / 96.0 : 1.0;
        if (dpiScale <= 0) dpiScale = 1.0;
        double clientWcss = (cr.right - cr.left) / dpiScale;
        double clientHcss = (cr.bottom - cr.top) / dpiScale;

        for (auto const& pop : pops) {
            if (outHideAll) break;
            if (!pop || !pop.IsOpen()) continue;
            auto child = pop.Child().try_as<mux::FrameworkElement>();
            if (!child) continue;
            int visited = 0;
            CollectPopupRectsFromElement(child, mainHwnd, clientWcss, clientHcss, outRects, outHideAll, 0, visited, outReason);
        }
    } catch (...) {}
}

static bool IsBrowserWindowCandidate(HWND hwnd, DWORD pid) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != pid) return false;
    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, _countof(cls));
    if (std::wcscmp(cls, L"WinUIDesktopWin32WindowClass") != 0) return false;
    wchar_t title[128]{};
    GetWindowTextW(hwnd, title, _countof(title));
    if (std::wcscmp(title, L"Settings") == 0) return false;
    RECT r{};
    GetWindowRect(hwnd, &r);
    return (r.right - r.left) >= 320 && (r.bottom - r.top) >= 240;
}

static HWND ResolveBrowserHwnd(mux::FrameworkElement const& fe) {
    DWORD pid = GetCurrentProcessId();
    // Exact HWND from WinUI 3 ContentIslandEnvironment (never picks Settings).
    if (fe) {
        try {
            if (auto root = fe.XamlRoot()) {
                if (auto env = root.ContentIslandEnvironment()) {
                    HWND h = reinterpret_cast<HWND>(static_cast<uintptr_t>(env.AppWindowId().Value));
                    if (IsBrowserWindowCandidate(h, pid)) {
                        g_browserHwnd = h;
                        return h;
                    }
                }
            }
        } catch (...) {}
    }
    if (IsBrowserWindowCandidate(g_browserHwnd, pid)) return g_browserHwnd;
    if (g_host && g_host->mainHwnd) {
        HWND h = g_host->mainHwnd();
        if (IsBrowserWindowCandidate(h, pid)) {
            g_browserHwnd = h;
            return h;
        }
    }
    struct FindCtx { DWORD pid; HWND best = nullptr; long bestArea = 0; } fctx{pid};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<FindCtx*>(lp);
        if (!IsBrowserWindowCandidate(h, c->pid)) return TRUE;
        RECT r{};
        GetWindowRect(h, &r);
        long area = (r.right - r.left) * (r.bottom - r.top);
        if (area > c->bestArea) { c->bestArea = area; c->best = h; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&fctx));
    if (fctx.best) g_browserHwnd = fctx.best;
    return fctx.best;
}

static void RefreshCardAndPopupsFast() {
    if (!g_enabled.load()) return;
    // Fast tab-switch check: hide immediately if any watched ancestor collapsed.
    bool chainAlive = false, chainVisible = true;
    for (auto& w : g_newTabChain) {
        if (auto fe = w.get()) {
            chainAlive = true;
            try { if (fe.Visibility() != mux::Visibility::Visible) { chainVisible = false; break; } } catch (...) {}
        }
    }
    if (chainAlive && !chainVisible) {
        HideOverlayNow();
        StopUiTimer();
        std::lock_guard<std::mutex> lk(g_shared.mx);
        g_shared.hasBox = false;
        g_shared.popupRects.clear();
        g_shared.popupHideAll = false;
        return;
    }
    if (g_newTabHidden.load()) return;
    HWND mainHwnd = g_browserHwnd;
    if (!mainHwnd || !IsWindow(mainHwnd)) return;

    bool haveCard = false;
    double cx = 0, cy = 0, cw = 0, ch = 0, cardCorner = 0;
    if (auto card = g_cardRef.get()) {
        try {
            if (card.Visibility() != mux::Visibility::Visible) {
                HideOverlayNow();
                StopUiTimer();
                std::lock_guard<std::mutex> lk(g_shared.mx);
                g_shared.hasBox = false;
                return;
            }
        } catch (...) {}
        if (TryGetElementBounds(card, cx, cy, cw, ch) || TryGetElementBoundsPeer(card, mainHwnd, cx, cy, cw, ch)) {
            if (cw >= 160 && ch >= 40 && cy > 100) {
                haveCard = true;
                try {
                    if (auto b = card.try_as<muxc::Border>()) cardCorner = b.CornerRadius().TopLeft;
                } catch (...) {}
            }
        }
    }

    std::vector<RectF> rects;
    bool hideAll = false;
    std::string reason;
    auto root = g_xamlRootRef.get();
    if (root) {
        RefreshPopups(root, mainHwnd, rects, hideAll, &reason);
        if (!hideAll && haveCard) {
            if (auto card = g_cardRef.get()) {
                CheckCardCoveredByInTreeOverlay(root, card, cx, cy, cw, ch, mainHwnd, rects, hideAll, &reason);
            }
        }
    }

    if (hideAll) {
        HideOverlayNow();
    }

    std::string pLog;
    if (hideAll) pLog = reason.empty() ? "hideAll" : ("hideAll (" + reason + ")");
    else if (!rects.empty()) {
        char buf[128]{};
        snprintf(buf, sizeof(buf), "count=%zu first=%.0f,%.0f %.0fx%.0f", rects.size(), rects[0].x, rects[0].y, rects[0].w, rects[0].h);
        pLog = buf;
    }
    if (pLog != g_lastPopupLog) {
        g_lastPopupLog = pLog;
        if (g_host && g_host->log && !pLog.empty()) {
            g_host->log("HolidaySeason: popup %s", pLog.c_str());
        }
    }

    {
        std::lock_guard<std::mutex> lk(g_shared.mx);
        if (haveCard && g_shared.hasBox) {
            g_shared.boxX = cx; g_shared.boxY = cy; g_shared.boxW = cw; g_shared.boxH = ch;
            if (cardCorner > 0) g_shared.cornerRadius = cardCorner;
        }
        bool changedHide = (g_shared.popupHideAll != hideAll);
        g_shared.popupRects = std::move(rects);
        g_shared.popupHideAll = hideAll;
        if (changedHide) SignalAnimWake();
    }
}

static void EnsureUiTimer(mux::FrameworkElement const& fe) {
    if (g_uiTimer || !fe) return;
    try {
        auto dq = fe.DispatcherQueue();
        if (!dq) return;
        g_uiTimer = dq.CreateTimer();
        g_uiTimer.Interval(std::chrono::milliseconds(50));
        g_uiTimer.IsRepeating(true);
        g_uiTimerToken = g_uiTimer.Tick([](mud::DispatcherQueueTimer const&, wf::IInspectable const&) {
            RefreshCardAndPopupsFast();
        });
        g_uiTimer.Start();
    } catch (...) {
        g_uiTimer = nullptr;
    }
}

static bool UpdateBoundsFromHost() {
    if (!g_host || !g_host->findNodes || !g_host->nodeObject || !g_host->mainHwnd) return false;
    HWND mainHwnd = ResolveBrowserHwnd(g_cardRef.get());
    if (!mainHwnd || !IsWindow(mainHwnd)) return false;

    struct Cand { double x, y, w, h, corner; bool light; int themeRaw = -1; mux::FrameworkElement cardFe{nullptr}; };
    std::optional<Cand> best;
    uint64_t bestHandle = 0;
    auto consider = [&](uint64_t handle, mux::FrameworkElement fe) {
        double x, y, w, h;
        if (!TryGetElementBounds(fe, x, y, w, h) && !TryGetElementBoundsPeer(fe, mainHwnd, x, y, w, h)) return;
        if (w < 160) return;  // small/narrow windows: the card can be this slim
        // Only the center new-tab chat box: the toolbar/address AssistantBar
        // sits at the very top (Y < ~90 DIP) on every page.
        if (y <= 100) return;

        // Anchor directly to CommandBarCard (outer Border) so typing/suggestions
        // never flip the anchor down 12px into CommandBarContentGrid.
        double cx = x, cy = y, cw = w, ch = h;
        double cardCorner = 0;
        mux::FrameworkElement chosenCard = fe;
        mux::FrameworkElement namedCard{nullptr};
        mux::FrameworkElement namedRoot{nullptr};
        mux::FrameworkElement sizeFallback{nullptr};
        double sfX = 0, sfY = 0, sfW = 0, sfH = 0, sfCorner = 0;
        try {
            mux::DependencyObject cur = fe;
            for (int depth = 0; depth < 16 && cur; ++depth) {
                auto afe = cur.try_as<mux::FrameworkElement>();
                if (afe) {
                    std::wstring nm;
                    try { nm = std::wstring(afe.Name()); } catch (...) {}
                    if (nm == L"CommandBarCard") { namedCard = afe; break; }
                    if (nm == L"CommandBarContainerRoot" && !namedRoot) namedRoot = afe;
                    if (!sizeFallback && afe != fe) {
                        double ax, ay, aw, ah;
                        if (TryGetElementBounds(afe, ax, ay, aw, ah) || TryGetElementBoundsPeer(afe, mainHwnd, ax, ay, aw, ah)) {
                            if (aw >= w + 40 && ah >= h + 50) {
                                sizeFallback = afe;
                                sfX = ax; sfY = ay; sfW = aw; sfH = ah;
                                if (auto ab = afe.try_as<muxc::Border>()) sfCorner = ab.CornerRadius().TopLeft;
                            }
                        }
                    }
                }
                cur = muxm::VisualTreeHelper::GetParent(cur);
            }
        } catch (...) {}

        if (auto target = namedCard ? namedCard : namedRoot) {
            double ax, ay, aw, ah;
            if (TryGetElementBounds(target, ax, ay, aw, ah) || TryGetElementBoundsPeer(target, mainHwnd, ax, ay, aw, ah)) {
                cx = ax; cy = ay; cw = aw; ch = ah;
                chosenCard = target;
                try {
                    if (auto ab = target.try_as<muxc::Border>()) cardCorner = ab.CornerRadius().TopLeft;
                } catch (...) {}
            }
        } else if (sizeFallback) {
            cx = sfX; cy = sfY; cw = sfW; ch = sfH; cardCorner = sfCorner;
            chosenCard = sizeFallback;
        }

        double corner = 18;
        bool light = false;
        int themeRaw = -1;
        if (auto border = chosenCard.try_as<muxc::Border>()) corner = border.CornerRadius().TopLeft;
        else if (auto border = fe.try_as<muxc::Border>()) corner = border.CornerRadius().TopLeft;
        {
            // theme: actual theme, else nearest solid background luminance,
            // else the system background (Dia usually follows it).
            bool themeKnown = false;
            try {
                auto actual = fe.ActualTheme();
                themeRaw = static_cast<int>(actual);
                if (actual == mux::ElementTheme::Light) { light = true; themeKnown = true; }
                else if (actual == mux::ElementTheme::Dark) { light = false; themeKnown = true; }
            } catch (...) {}
            if (!themeKnown) {
                mux::DependencyObject cur = fe;
                for (int depth = 0; depth < 24 && cur; ++depth) {
                    muxm::Brush brush{nullptr};
                    if (auto bd = cur.try_as<muxc::Border>()) brush = bd.Background();
                    else if (auto p = cur.try_as<muxc::Panel>()) brush = p.Background();
                    if (brush) {
                        if (auto scb = brush.try_as<muxm::SolidColorBrush>()) {
                            auto c = scb.Color();
                            if (c.A > 16) {
                                double luma = (0.299 * c.R + 0.587 * c.G + 0.114 * c.B) / 255.0;
                                light = luma > 0.52;
                                themeKnown = true;
                                break;
                            }
                        }
                    }
                    cur = muxm::VisualTreeHelper::GetParent(cur);
                }
            }
            if (!themeKnown) {
                try {
                    winrt::Windows::UI::ViewManagement::UISettings settings;
                    auto c = settings.GetColorValue(winrt::Windows::UI::ViewManagement::UIColorType::Background);
                    double luma = (0.299 * c.R + 0.587 * c.G + 0.114 * c.B) / 255.0;
                    light = luma > 0.5;
                    themeKnown = true;
                } catch (...) {}
            }
        }
        Cand cand{cx, cy, cw, ch, cardCorner > 0 ? cardCorner : corner, light, themeRaw, chosenCard};
        // Prefer the center new-tab chat box (below the toolbar); among matches take the lowest one.
        if (!best || cand.y > best->y) { best = cand; bestHandle = handle; }
    };

    // Fast path: reuse the last successful element handle; full name scan
    // only on a miss (tab switch, layout rebuild, first run).
    static uint64_t s_cacheHandle = 0;
    bool triedCache = false;
    if (s_cacheHandle && g_host->nodeObject) {
        void* raw = g_host->nodeObject(s_cacheHandle);
        if (raw) {
            wf::IInspectable insp{nullptr};
            winrt::attach_abi(insp, raw);
            if (auto fe = insp.try_as<mux::FrameworkElement>()) {
                consider(s_cacheHandle, fe);
                triedCache = best.has_value();
            }
        }
    }
    if (!triedCache) {
        const wchar_t* names[] = {L"AssistantBar", L"QueryTextBoxHost", L"QueryTextBox",
                                  L"ChatInput", L"ComposerHost", L"AssistantPanelHost"};
        for (const wchar_t* name : names) {
            uint64_t handles[16]{};
            int n = g_host->findNodes(name, handles, 16);
            for (int i = 0; i < n; i++) {
                void* raw = g_host->nodeObject(handles[i]);
                if (!raw) continue;
                wf::IInspectable insp{nullptr};
                winrt::attach_abi(insp, raw);
                if (auto fe = insp.try_as<mux::FrameworkElement>()) consider(handles[i], fe);
            }
            if (best) {
                // AssistantBar has two instances (toolbar + center). The center one
                // is what we want; any later name is a fallback only.
                if (wcscmp(name, L"AssistantBar") == 0 && best->y > 120) break;
                if (wcscmp(name, L"AssistantBar") != 0) break;
            }
        }
        s_cacheHandle = bestHandle;
    }

    // New-tab gate: reuse cached newTabPage chain when alive (avoids scanning
    // 1000+ XAML nodes every tick!). Full forEachNode scan only on cache miss.
    bool newTabExists = false, newTabVisible = false;
    auto checkGridVisible = [&](mux::FrameworkElement const& fe) -> bool {
        try {
            if (!fe || fe.Visibility() != mux::Visibility::Visible || fe.ActualWidth() < 1) return false;
            auto pt = fe.TransformToVisual(nullptr).TransformPoint({0, 0});
            double aw = fe.ActualWidth(), ah = fe.ActualHeight();
            if (aw > 10 && ah > 10 && (pt.Y + ah < -400 || pt.Y > 12000 || pt.X + aw < -400 || pt.X > 12000))
                return false;
            return true;
        } catch (...) {
            return false;
        }
    };
    if (!g_newTabChain.empty()) {
        if (auto cachedGrid = g_newTabChain[0].get()) {
            newTabExists = true;
            newTabVisible = checkGridVisible(cachedGrid);
            if (newTabVisible) {
                for (size_t i = 1; i < g_newTabChain.size(); i++) {
                    if (auto anc = g_newTabChain[i].get()) {
                        try { if (anc.Visibility() != mux::Visibility::Visible) { newTabVisible = false; break; } } catch (...) {}
                    }
                }
            }
        }
    }
    if (!newTabExists && best && g_host->forEachNode && g_host->nodeObject) {
        struct Ctx { bool exists = false, visible = false; muxc::Grid grid{nullptr}; } ctx;
        g_host->forEachNode([](const DiaTweakNodeRef* node, void* ud) {
            auto* c = static_cast<Ctx*>(ud);
            if (!node || !node->type || std::wcscmp(node->type, L"Microsoft.UI.Xaml.Controls.Grid") != 0) return;
            void* raw = g_host->nodeObject(node->handle);
            if (!raw) return;
            wf::IInspectable insp{nullptr};
            winrt::attach_abi(insp, raw);
            auto fe = insp.try_as<mux::FrameworkElement>();
            if (!fe) return;
            try {
                if (winrt::Microsoft::UI::Xaml::Automation::AutomationProperties::GetName(fe) == L"newTabPage") {
                    c->exists = true;
                    c->grid = fe.try_as<muxc::Grid>();
                    if (fe.Visibility() == mux::Visibility::Visible && fe.ActualWidth() >= 1) {
                        c->visible = true;
                        try {
                            auto pt = fe.TransformToVisual(nullptr).TransformPoint({0, 0});
                            double aw = fe.ActualWidth(); double ah = fe.ActualHeight();
                            if (aw > 10 && ah > 10 && (pt.Y + ah < -400 || pt.Y > 12000 || pt.X + aw < -400 || pt.X > 12000))
                                c->visible = false;
                        } catch (...) {}
                    }
                }
            } catch (...) {}
        }, &ctx);
        newTabExists = ctx.exists;
        newTabVisible = ctx.visible;
        if (ctx.grid) {
            try {
                bool sameChain = !g_newTabChain.empty() && g_newTabChain[0].get() == ctx.grid;
                if (!sameChain) {
                    for (size_t i = 0; i < g_newTabChain.size() && i < g_newTabTokens.size(); i++) {
                        if (auto old = g_newTabChain[i].get()) {
                            try { old.UnregisterPropertyChangedCallback(mux::UIElement::VisibilityProperty(), g_newTabTokens[i]); } catch (...) {}
                        }
                    }
                    g_newTabChain.clear();
                    g_newTabTokens.clear();
                    mux::FrameworkElement cur = ctx.grid;
                    for (int depth = 0; depth < 12 && cur; ++depth) {
                        g_newTabChain.push_back(winrt::make_weak(cur));
                        int64_t token = cur.RegisterPropertyChangedCallback(
                            mux::UIElement::VisibilityProperty(),
                            [](mux::DependencyObject const&, mux::DependencyProperty const&) {
                                ReevaluateNewTabVisibility();
                            });
                        g_newTabTokens.push_back(token);
                        cur = muxm::VisualTreeHelper::GetParent(cur).try_as<mux::FrameworkElement>();
                    }
                    if (g_host && g_host->log)
                        g_host->log("HolidaySeason: newTab visibility watchers=%zu", g_newTabChain.size());
                }
            } catch (...) {}
        }
    }
    bool showBox = best.has_value() && (!newTabExists || newTabVisible);
    // Re-verify exact browser HWND from the active card's XamlRoot (never Settings).
    if (showBox && best && best->cardFe) {
        HWND resolved = ResolveBrowserHwnd(best->cardFe);
        if (resolved && IsWindow(resolved)) mainHwnd = resolved;
        // Wait until the new-tab card itself has finished fading in.
        try {
            if (best->cardFe.Opacity() < 0.9) showBox = false;
        } catch (...) {}
    }

    if (showBox) {
        g_newTabHidden.store(false);
        SignalAnimWake();
    } else {
        HideOverlayNow();
    }

    // Collect open WinUI popup/menu rects and check for in-tree modal overlays (e.g. Settings).
    std::vector<RectF> popupRects;
    bool popupHideAll = false;
    std::string popupReason;
    if (showBox && best && best->cardFe) {
        try {
            if (auto root = best->cardFe.XamlRoot()) {
                g_xamlRootRef = winrt::make_weak(root);
                RefreshPopups(root, mainHwnd, popupRects, popupHideAll, &popupReason);
                if (!popupHideAll) {
                    CheckCardCoveredByInTreeOverlay(root, best->cardFe, best->x, best->y, best->w, best->h,
                                                   mainHwnd, popupRects, popupHideAll, &popupReason);
                }
            }
        } catch (...) {}
        if (popupHideAll) HideOverlayNow();
        // Hook SizeChanged on CommandBarCard so typing/resizing updates boxY/boxH immediately.
        if (g_cardRef.get() != best->cardFe) {
            UnhookCardSize();
            g_cardRef = winrt::make_weak(best->cardFe);
            try {
                g_cardSizeToken = best->cardFe.SizeChanged([](wf::IInspectable const&, mux::SizeChangedEventArgs const&) {
                    RefreshCardAndPopupsFast();
                });
                g_cardSizeHooked = true;
            } catch (...) {}
        }
        EnsureUiTimer(best->cardFe);
    } else {
        StopUiTimer();
    }

    RECT clientScreen{0, 0, 0, 0};
    {
        POINT origin{0, 0};
        ClientToScreen(mainHwnd, &origin);
        RECT cr{};
        GetClientRect(mainHwnd, &cr);
        clientScreen = {origin.x, origin.y, origin.x + (cr.right - cr.left), origin.y + (cr.bottom - cr.top)};
    }
    UINT dpi = GetDpiForWindow(mainHwnd);
    double dpiScale = dpi ? dpi / 96.0 : 1.0;

    static std::string s_lastLog;
    std::string stateLine;
    // Hide immediately on tab switch (no 600ms transient-hold lag!).
    {
        std::lock_guard<std::mutex> lk(g_shared.mx);
        g_shared.mainHwnd = mainHwnd;
        g_shared.clientScreen = clientScreen;
        g_shared.dpiScale = dpiScale > 0 ? dpiScale : 1.0;
        g_shared.popupRects = std::move(popupRects);
        g_shared.popupHideAll = popupHideAll;
        if (showBox) {
            g_shared.hasBox = true;
            g_shared.boxX = best->x; g_shared.boxY = best->y;
            g_shared.boxW = best->w; g_shared.boxH = best->h;
            g_shared.cornerRadius = best->corner > 0 ? best->corner : 18;
            g_shared.lightTheme = best->light;
            char buf[160]{};
            snprintf(buf, sizeof(buf), "found %.0f,%.0f %.0fx%.0f r=%.0f light=%d actual=%d", best->x, best->y, best->w, best->h, best->corner, best->light ? 1 : 0, best->themeRaw);
            stateLine = buf;
        } else {
            g_shared.hasBox = false;
            stateLine = "not found";
        }
    }
    if (stateLine != s_lastLog) {
        s_lastLog = stateLine;
        if (g_host && g_host->log) g_host->log("HolidaySeason: chatbox %s", stateLine.c_str());
    }
    return best.has_value();
}

// ------------------------------------------------------------------ exports
static const DiaTweakDef kPatches[] = {
    {
        "holidaySeason",
        "Holiday Season",
        "Anthropic-style seasonal snow on Dia's chat box: falling snow, a pile that grows on the composer, and snowballs you can gather, stack into snowmen and throw.",
        "Local",
        "\xE2\x9D\x84",  // snowflake
        true,
        1000,
        nullptr,
        nullptr,
        nullptr,
        0
    },
};

extern "C" {

__declspec(dllexport) int DiaTweak_GetAbiVersion(void) {
    return DIATWEAK_ABI_VERSION;
}

__declspec(dllexport) bool DiaTweak_Init(const DiaTweakHost* host, const DiaTweakDef** outDefs, int* outCount) {
    if (!host || host->abiVersion != DIATWEAK_ABI_VERSION) return false;
    g_hostStorage = *host;
    g_host = &g_hostStorage;
    if (outDefs) *outDefs = kPatches;
    if (outCount) *outCount = static_cast<int>(sizeof(kPatches) / sizeof(kPatches[0]));
    if (g_host->log) g_host->log("HolidaySeason: initialized (Anthropic snow engine, C++ port)");
    return true;
}

__declspec(dllexport) void DiaTweak_Tick(void) {
    if (!g_host) return;
    try {
        bool on = IsHolidayOn();
        g_enabled.store(on);
        {
            std::lock_guard<std::mutex> lk(g_shared.mx);
            g_shared.enabled = on;
        }
        if (!on) {
            HideOverlayNow();
            StopUiTimer();
            std::lock_guard<std::mutex> lk(g_shared.mx);
            g_shared.hasBox = false;
            g_shared.popupRects.clear();
            g_shared.popupHideAll = false;
            return;
        }
        // Instant hide: if the watched newTabPage chain is collapsed (tab switch),
        // hide before doing any heavier bounds work.
        bool chainAlive = false, chainVisible = true;
        for (auto& w : g_newTabChain) {
            if (auto fe = w.get()) {
                chainAlive = true;
                try { if (fe.Visibility() != mux::Visibility::Visible) { chainVisible = false; break; } } catch (...) {}
            }
        }
        // Note: do NOT hide based on a one-shot offscreen transform here.
        // Taskbar auto-hide / window resizes can transiently move the grid offscreen
        // and this fast-path would hide without recovery. The scan in
        // UpdateBoundsFromHost() performs the authoritative offscreen check.
        if (chainAlive && !chainVisible) {
            HideOverlayNow();
            StopUiTimer();
            std::lock_guard<std::mutex> lk(g_shared.mx);
            g_shared.hasBox = false;
            g_shared.popupRects.clear();
            g_shared.popupHideAll = false;
            StartAnimThread();
            return;
        }
        // Populate mainHwnd and bounds BEFORE starting the animation thread so
        // g_overlay is always created owned by Dia's main window.
        UpdateBoundsFromHost();
        StartAnimThread();
    } catch (...) {
    }
}

__declspec(dllexport) void DiaTweak_Apply(const char* key, bool on, const wchar_t*) {
    if (!key || std::strcmp(key, "holidaySeason") != 0) return;
    g_enabled.store(on);
    {
        std::lock_guard<std::mutex> lk(g_shared.mx);
        g_shared.enabled = on;
    }
    if (on) {
        UpdateBoundsFromHost();
        StartAnimThread();
        SignalAnimWake();
    } else {
        HideOverlayNow();
        StopUiTimer();
    }
}

__declspec(dllexport) void DiaTweak_ElementAdded(const wchar_t*) {
}

__declspec(dllexport) void DiaTweak_Shutdown(void) {
    StopUiTimer();
    UnhookCardSize();
    try {
        for (size_t i = 0; i < g_newTabChain.size() && i < g_newTabTokens.size(); i++) {
            if (auto el = g_newTabChain[i].get())
                el.UnregisterPropertyChangedCallback(mux::UIElement::VisibilityProperty(), g_newTabTokens[i]);
        }
    } catch (...) {}
    g_newTabChain.clear();
    g_newTabTokens.clear();
    StopAnimThread();
}

}  // extern "C"
