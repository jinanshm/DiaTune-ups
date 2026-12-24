#include "Library.h"

#include <cmath>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>

namespace muxs = winrt::Microsoft::UI::Xaml::Shapes;

namespace SL {

mux::FrameworkElement BuildDownloadProgressRing(double progress, bool paused, bool determinate) {
    // Port of DownloadProgress.m: 36x36 ring, 2.5px stroke, track 0.13 alpha, accent arc + icon.
    muxc::Grid root;
    root.Width(36);
    root.Height(36);

    muxs::Ellipse track;
    track.Width(28);
    track.Height(28);
    track.Stroke(MakeBrush(LabelColor(33))); // ~0.13 alpha
    track.StrokeThickness(2.5);
    track.HorizontalAlignment(mux::HorizontalAlignment::Center);
    track.VerticalAlignment(mux::VerticalAlignment::Center);
    root.Children().Append(track);

    wui::Color ink = paused ? SecondaryLabelColor() : AccentColor(root);
    double clamped = std::max(0.0, std::min(1.0, progress));
    if (determinate && clamped > 0.0) {
        constexpr double r = 12.75;
        constexpr double cx = 18.0;
        constexpr double cy = 18.0;
        constexpr double pi = 3.14159265358979323846;
        if (clamped >= 0.999) {
            muxs::Ellipse full;
            full.Width(28);
            full.Height(28);
            full.Stroke(MakeBrush(ink));
            full.StrokeThickness(2.5);
            full.HorizontalAlignment(mux::HorizontalAlignment::Center);
            full.VerticalAlignment(mux::VerticalAlignment::Center);
            root.Children().Append(full);
        } else {
            double startRad = -pi / 2.0;
            double endRad = startRad + clamped * 2.0 * pi;
            winrt::Windows::Foundation::Point p0{static_cast<float>(cx + r * std::cos(startRad)),
                                                 static_cast<float>(cy + r * std::sin(startRad))};
            winrt::Windows::Foundation::Point p1{static_cast<float>(cx + r * std::cos(endRad)),
                                                 static_cast<float>(cy + r * std::sin(endRad))};
            muxm::PathFigure fig;
            fig.StartPoint(p0);
            muxm::ArcSegment seg;
            seg.Point(p1);
            seg.Size(winrt::Windows::Foundation::Size{static_cast<float>(r), static_cast<float>(r)});
            seg.IsLargeArc(clamped > 0.5);
            seg.SweepDirection(muxm::SweepDirection::Clockwise);
            fig.Segments().Append(seg);
            muxm::PathGeometry geo;
            geo.Figures().Append(fig);
            muxs::Path arc;
            arc.Data(geo);
            arc.Stroke(MakeBrush(ink));
            arc.StrokeThickness(2.5);
            arc.StrokeStartLineCap(muxm::PenLineCap::Round);
            arc.StrokeEndLineCap(muxm::PenLineCap::Round);
            root.Children().Append(arc);
        }
    }

    muxc::FontIcon icon;
    icon.Glyph(paused ? L"\uE769" : L"\uE896"); // Pause : Download
    icon.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    icon.FontSize(12);
    icon.Foreground(MakeBrush(ink));
    icon.HorizontalAlignment(mux::HorizontalAlignment::Center);
    icon.VerticalAlignment(mux::VerticalAlignment::Center);
    root.Children().Append(icon);
    return root;
}

} // namespace SL
