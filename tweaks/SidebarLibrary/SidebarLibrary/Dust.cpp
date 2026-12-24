#include "Library.h"
#include "../Common/Platform.h"

#include <cmath>
#include <random>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>

namespace muxs = winrt::Microsoft::UI::Xaml::Shapes;

namespace SL {
namespace {

struct DustParticle {
    muxs::Rectangle rect{nullptr};
    double x = 0, y = 0, seed = 0, size = 3;
    wui::Color color{};
};

double SmoothDust(double lo, double hi, double v) {
    double t = std::max(0.0, std::min(1.0, (v - lo) / (hi - lo)));
    return t * t * (3.0 - 2.0 * t);
}

} // namespace

void SpawnDustDissolve(const muxc::Canvas& overlay, const mux::FrameworkElement& target, std::function<void()> onDone) {
    if (!overlay || !target || !PatchOn("sidebarLibraryDust")) {
        if (onDone) onDone();
        return;
    }

    // Port of DustView.m: 0.62s subtle particle drift dissolve.
    double tw = target.ActualWidth();
    double th = target.ActualHeight();
    if (tw <= 4 || th <= 4) {
        if (onDone) onDone();
        return;
    }

    winrt::Windows::Foundation::Point origin{0, 0};
    try {
        origin = target.TransformToVisual(overlay).TransformPoint({0, 0});
    } catch (...) {
        if (onDone) onDone();
        return;
    }

    std::mt19937 rng(static_cast<unsigned>(GetTickCount64()));
    std::uniform_real_distribution<double> u01(0.0, 1.0);
    wui::Color baseColor = LabelColor(160);
    int count = std::min(64, std::max(18, static_cast<int>((tw * th) / 600.0)));

    auto particles = std::make_shared<std::vector<DustParticle>>();
    particles->reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        DustParticle p;
        p.x = origin.X + u01(rng) * tw;
        p.y = origin.Y + u01(rng) * th;
        p.seed = u01(rng);
        p.size = 2.5 + u01(rng) * 2.5;
        p.color = baseColor;
        muxs::Rectangle r;
        r.Width(p.size);
        r.Height(p.size);
        r.Fill(MakeBrush(p.color));
        r.Opacity(0.0);
        muxc::Canvas::SetLeft(r, p.x);
        muxc::Canvas::SetTop(r, p.y);
        overlay.Children().Append(r);
        p.rect = r;
        particles->push_back(std::move(p));
    }

    auto started = static_cast<double>(GetTickCount64());
    mux::DispatcherTimer timer;
    timer.Interval(std::chrono::milliseconds(16));
    auto timerHolder = std::make_shared<mux::DispatcherTimer>(timer);
    timer.Tick([overlay, particles, started, timerHolder, onDone = std::move(onDone)](auto&&, auto&&) {
        double t = std::min(1.0, std::max(0.0, (static_cast<double>(GetTickCount64()) - started) / 620.0));
        double lift = SmoothDust(0.0, 0.24, t);
        for (auto& p : *particles) {
            double delay = 0.08 * p.seed;
            double phase = std::min(1.0, std::max(0.0, (t - delay) / (1.0 - delay)));
            double fade = 1.0 - SmoothDust(0.36, 1.0, phase);
            double move = phase * phase;
            double nx = p.x + (18.0 + 34.0 * p.seed) * move + std::sin(p.seed * 18.0 + phase * 5.0) * 3.0 * phase;
            double ny = p.y - (32.0 + 36.0 * p.seed) * move;
            double sz = p.size * (1.0 - 0.62 * SmoothDust(0.12, 1.0, phase));
            p.rect.Width(std::max(0.5, sz));
            p.rect.Height(std::max(0.5, sz));
            p.rect.Opacity(lift * fade * 0.72);
            muxc::Canvas::SetLeft(p.rect, nx);
            muxc::Canvas::SetTop(p.rect, ny);
        }
        if (t >= 1.0) {
            timerHolder->Stop();
            for (auto& p : *particles) {
                uint32_t idx = 0;
                if (overlay.Children().IndexOf(p.rect, idx)) {
                    overlay.Children().RemoveAt(idx);
                }
            }
            if (onDone) onDone();
        }
    });
    timer.Start();
}

} // namespace SL
