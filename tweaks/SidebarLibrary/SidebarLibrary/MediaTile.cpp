#include "Library.h"
#include "../Common/ImageLoader.h"
#include "../Common/Platform.h"

#include <algorithm>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>

namespace SL {

mux::FrameworkElement BuildMediaTile(LibraryController* ctrl, const LibraryFile& file, double tileWidth, double tileHeight) {
    // Port of MediaTile.m: outer hover pill (r=13, 3px inset), white framed mat (4px border), 1.025x hover scale.
    muxc::Grid root;
    root.Width(tileWidth);
    root.Height(tileHeight);
    root.Background(MakeBrush(0, 0, 0, 0));

    muxc::Border hoverBg;
    hoverBg.Margin(mux::Thickness{3, 3, 3, 3});
    hoverBg.CornerRadius(mux::CornerRadius{13, 13, 13, 13});
    hoverBg.Background(MakeBrush(0, 0, 0, 0));
    root.Children().Append(hoverBg);

    muxc::Border mat;
    mat.Background(MakeBrush(255, 255, 255, 255));
    mat.Padding(mux::Thickness{4, 4, 4, 4});
    mat.HorizontalAlignment(mux::HorizontalAlignment::Center);
    mat.VerticalAlignment(mux::VerticalAlignment::Center);
    mat.Width(std::max(40.0, std::min(tileWidth - 32.0, tileHeight - 32.0)) + 8.0);
    mat.Height(std::max(40.0, std::min(tileWidth - 32.0, tileHeight - 32.0)) + 8.0);
    mat.BorderBrush(MakeBrush(LabelColor(26)));
    mat.BorderThickness(mux::Thickness{1, 1, 1, 1});
    mat.RenderTransformOrigin(winrt::Windows::Foundation::Point{0.5f, 0.5f});
    muxm::ScaleTransform scale;
    scale.ScaleX(1.0);
    scale.ScaleY(1.0);
    mat.RenderTransform(scale);

    muxc::Image img;
    img.Stretch(muxm::Stretch::Uniform);
    mat.Child(img);
    root.Children().Append(mat);

    std::wstring name = FileNameFromPath(file.path);
    std::wstring tip = FileExists(file.path) ? name : (name + L" \x2014 File moved or unavailable");
    muxc::ToolTipService::SetToolTip(root, winrt::box_value(tip));

    // Badge for video files
    if (IsMovieExtension(ExtensionLower(file.path))) {
        muxc::Border badge;
        badge.Background(MakeBrush(170, 0, 0, 0));
        badge.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        badge.Padding(mux::Thickness{5, 2, 5, 2});
        badge.HorizontalAlignment(mux::HorizontalAlignment::Right);
        badge.VerticalAlignment(mux::VerticalAlignment::Bottom);
        badge.Margin(mux::Thickness{0, 0, 12, 12});
        muxc::FontIcon play;
        play.Glyph(L"\uE768");
        play.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
        play.FontSize(10);
        play.Foreground(MakeBrush(255, 255, 255, 255));
        badge.Child(play);
        root.Children().Append(badge);
    }

    // Async thumbnail loading sized to the mat
    auto weakImg = winrt::make_weak(img);
    auto weakMat = winrt::make_weak(mat);
    double maxInnerW = std::max(32.0, tileWidth - 36.0);
    double maxInnerH = std::max(32.0, tileHeight - 36.0);
    LoadThumbnailAsync(file.path, 256, [ctrl, weakImg, weakMat, maxInnerW, maxInnerH](int w, int h, std::vector<uint8_t> bgra) {
        if (!ctrl || w <= 0 || h <= 0) return;
        ctrl->ScheduleOnUi([weakImg, weakMat, maxInnerW, maxInnerH, w, h, bgra = std::move(bgra)]() {
            auto imgLive = weakImg.get();
            auto matLive = weakMat.get();
            if (!imgLive || !matLive) return;
            auto wb = CreateWriteableBitmap(w, h, bgra.data());
            imgLive.Source(wb);
            double fit = std::min(maxInnerW / static_cast<double>(w), maxInnerH / static_cast<double>(h));
            double fw = std::max(28.0, w * fit);
            double fh = std::max(28.0, h * fit);
            matLive.Width(fw + 8.0);
            matLive.Height(fh + 8.0);
        });
    });

    auto weakHover = winrt::make_weak(hoverBg);
    auto weakScale = winrt::make_weak(scale);
    root.PointerEntered([weakHover, weakScale](auto&&, auto&&) {
        if (auto h = weakHover.get()) h.Background(MakeBrush(LabelColor(20)));
        if (auto s = weakScale.get()) { s.ScaleX(1.025); s.ScaleY(1.025); }
    });
    root.PointerExited([weakHover, weakScale](auto&&, auto&&) {
        if (auto h = weakHover.get()) h.Background(MakeBrush(0, 0, 0, 0));
        if (auto s = weakScale.get()) { s.ScaleX(1.0); s.ScaleY(1.0); }
    });
    root.PointerPressed([ctrl, file](auto&&, auto&& e) {
        auto pt = e.GetCurrentPoint(nullptr);
        if (pt.Properties().IsLeftButtonPressed() && ctrl) {
            ctrl->OpenFile(file);
        }
    });
    auto weakRoot = winrt::make_weak(root);
    root.RightTapped([ctrl, file, weakRoot](auto&&, auto&& e) {
        e.Handled(true);
        if (auto r = weakRoot.get(); r && ctrl) {
            ctrl->ShowFileContextMenu(r, file);
        }
    });

    return root;
}

} // namespace SL
