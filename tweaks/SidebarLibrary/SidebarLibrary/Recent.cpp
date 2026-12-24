#include "Library.h"
#include "../Common/ImageLoader.h"
#include "../Common/Platform.h"

#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>

namespace SL {

void LibraryController::CancelRecentDismiss() {
    if (m_recentDismissTimer && m_recentDismissTimer.IsEnabled()) {
        m_recentDismissTimer.Stop();
    }
}

void LibraryController::ScheduleRecentDismiss() {
    if (!m_recentDismissTimer) {
        m_recentDismissTimer = mux::DispatcherTimer();
        m_recentDismissTimer.Interval(std::chrono::milliseconds(250));
        m_recentDismissTimer.Tick([this](auto&&, auto&&) {
            m_recentDismissTimer.Stop();
            if (!m_footerHovered && !m_recentCardHovered) {
                DismissRecentPreview();
            }
        });
    }
    m_recentDismissTimer.Stop();
    m_recentDismissTimer.Start();
}

void LibraryController::DismissRecentPreview() {
    CancelRecentDismiss();
    m_recentCardHovered = false;
    if (auto p = m_recentPopup.get()) {
        p.IsOpen(false);
        m_recentPopup = nullptr;
    }
}

void LibraryController::ShowRecentPreview(const mux::FrameworkElement& anchor) {
    if (!anchor || m_expanded || !PatchOn("sidebarLibrary") || !PatchOn("sidebarLibraryRecent")) return;
    CancelRecentDismiss();
    if (auto existing = m_recentPopup.get(); existing && existing.IsOpen()) {
        return;
    }
    DismissRecentPreview();

    auto files = FilterFiles(VisibleDownloadFiles(m_profile), L"", 1, false);
    std::vector<LibraryFile> existing;
    for (const auto& f : files) {
        if (FileExists(f.path)) {
            existing.push_back(f);
            if (existing.size() >= 4) break;
        }
    }
    if (existing.empty()) return;

    // Port of Recent.m: 260px wide, 12 + count*62 height, cornerRadius 12, 44x44 thumbnail, filename + relative date.
    double cardHeight = 12.0 + static_cast<double>(existing.size()) * 62.0;
    muxc::Border card;
    card.Width(260);
    card.Height(cardHeight);
    card.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    card.Background(MakeBrush(SurfaceColor(248)));
    card.BorderBrush(MakeBrush(LabelColor(36)));
    card.BorderThickness(mux::Thickness{1, 1, 1, 1});
    card.Padding(mux::Thickness{6, 6, 6, 6});

    muxc::StackPanel sp;
    sp.Spacing(2);

    for (const auto& f : existing) {
        muxc::Grid row;
        row.Width(248);
        row.Height(60);
        row.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        row.Background(MakeBrush(0, 0, 0, 0));

        muxc::ColumnDefinition c0, c1;
        c0.Width(mux::GridLength{60, mux::GridUnitType::Pixel});
        c1.Width(mux::GridLength{1, mux::GridUnitType::Star});
        row.ColumnDefinitions().Append(c0);
        row.ColumnDefinitions().Append(c1);

        muxc::Border iconBox;
        iconBox.Width(44);
        iconBox.Height(44);
        iconBox.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        iconBox.Margin(mux::Thickness{8, 0, 8, 0});
        iconBox.Background(MakeBrush(LabelColor(12)));
        iconBox.VerticalAlignment(mux::VerticalAlignment::Center);
        muxc::Image img;
        img.Width(44);
        img.Height(44);
        img.Stretch(muxm::Stretch::UniformToFill);
        iconBox.Child(img);
        muxc::Grid::SetColumn(iconBox, 0);
        row.Children().Append(iconBox);

        auto weakImg = winrt::make_weak(img);
        LoadThumbnailAsync(f.path, 96, [this, weakImg](int w, int h, std::vector<uint8_t> bgra) {
            ScheduleOnUi([weakImg, w, h, bgra = std::move(bgra)]() {
                if (auto live = weakImg.get()) live.Source(CreateWriteableBitmap(w, h, bgra.data()));
            });
        });

        muxc::StackPanel textCol;
        textCol.VerticalAlignment(mux::VerticalAlignment::Center);
        textCol.Spacing(2);
        textCol.Margin(mux::Thickness{0, 0, 8, 0});
        muxc::Grid::SetColumn(textCol, 1);

        muxc::TextBlock nameTb;
        nameTb.Text(FileNameFromPath(f.path));
        nameTb.FontSize(13);
        nameTb.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
        nameTb.Foreground(MakeBrush(LabelColor(240)));
        nameTb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
        nameTb.MaxLines(1);
        textCol.Children().Append(nameTb);

        muxc::TextBlock dateTb;
        dateTb.Text(FormatRelativeDate(f.date));
        dateTb.FontSize(11);
        dateTb.Foreground(MakeBrush(SecondaryLabelColor()));
        textCol.Children().Append(dateTb);
        row.Children().Append(textCol);

        auto weakRow = winrt::make_weak(row);
        row.PointerEntered([weakRow](auto&&, auto&&) {
            if (auto r = weakRow.get()) r.Background(MakeBrush(LabelColor(16)));
        });
        row.PointerExited([weakRow](auto&&, auto&&) {
            if (auto r = weakRow.get()) r.Background(MakeBrush(0, 0, 0, 0));
        });
        row.PointerPressed([this, f](auto&&, auto&& e) {
            if (e.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed()) {
                DismissRecentPreview();
                ShellOpenPathOrUrl(f.path);
            }
        });
        row.RightTapped([this, f, weakRow](auto&&, auto&& e) {
            e.Handled(true);
            if (auto r = weakRow.get()) {
                muxc::MenuFlyout m;
                auto add = [&](const wchar_t* label, std::function<void()> fn) {
                    muxc::MenuFlyoutItem it;
                    it.Text(label);
                    it.Click([this, fn = std::move(fn)](auto&&, auto&&) {
                        DismissRecentPreview();
                        fn();
                    });
                    m.Items().Append(it);
                };
                add(L"Open", [f]() { ShellOpenPathOrUrl(f.path); });
                add(L"Copy", [f]() { ClipboardCopyFiles({f.path}); });
                add(L"Show in Explorer", [f]() { ShellRevealFile(f.path); });
                add(L"Hide from Library", [this, f]() { HideDownloadFiles(m_profile, {f}); });
                m.ShowAt(r);
            }
        });

        sp.Children().Append(row);
    }

    card.Child(sp);

    mux::Controls::Primitives::Popup popup;
    popup.XamlRoot(anchor.XamlRoot());
    // IMPORTANT: IsLightDismissEnabled(true) installs a full-window invisible layer that
    // swallows the user's click on the Library icon itself! Dismiss via grace timer instead.
    popup.IsLightDismissEnabled(false);
    popup.Child(card);

    card.PointerEntered([this](auto&&, auto&&) {
        m_recentCardHovered = true;
        CancelRecentDismiss();
    });
    card.PointerExited([this](auto&&, auto&&) {
        m_recentCardHovered = false;
        ScheduleRecentDismiss();
    });

    try {
        auto pos = anchor.TransformToVisual(nullptr).TransformPoint({0, 0});
        double x = std::max(8.0, static_cast<double>(pos.X));
        double y = std::max(8.0, static_cast<double>(pos.Y) - cardHeight - 2.0);
        popup.HorizontalOffset(x);
        popup.VerticalOffset(y);
    } catch (...) {}

    popup.IsOpen(true);
    m_recentPopup = popup;
}

} // namespace SL
