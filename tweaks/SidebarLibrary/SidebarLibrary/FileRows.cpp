#include "Library.h"
#include "../Common/ImageLoader.h"
#include "../Common/Platform.h"

#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Documents.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Windows.Foundation.h>

namespace SL {

// Helper used by SidebarLibrary.cpp to construct one date header or file row (FileRows.m + RowActions.m).
mux::FrameworkElement BuildDateHeaderRow(const std::wstring& heading) {
    muxc::TextBlock tb;
    tb.Text(heading);
    tb.FontSize(11);
    tb.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    tb.Foreground(MakeBrush(SecondaryLabelColor()));
    tb.Margin(mux::Thickness{14, 10, 12, 4});
    tb.Height(18);
    return tb;
}

mux::FrameworkElement BuildLibraryFileRow(LibraryController* ctrl, const LibraryFile& file,
                                          std::function<void(const LibraryFile&, const mux::FrameworkElement&)> onHide) {
    muxc::Grid row;
    row.Height(64);
    row.Margin(mux::Thickness{4, 2, 4, 2});
    row.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    row.Background(MakeBrush(0, 0, 0, 0));

    muxc::ColumnDefinition c0, c1, c2;
    c0.Width(mux::GridLength{56, mux::GridUnitType::Pixel});
    c1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    c2.Width(mux::GridLength{0, mux::GridUnitType::Auto});
    row.ColumnDefinitions().Append(c0);
    row.ColumnDefinitions().Append(c1);
    row.ColumnDefinitions().Append(c2);

    // Icon / Favicon / Thumbnail / Progress ring (36x36)
    muxc::Grid iconSlot;
    iconSlot.Width(36);
    iconSlot.Height(36);
    iconSlot.Margin(mux::Thickness{10, 0, 10, 0});
    iconSlot.HorizontalAlignment(mux::HorizontalAlignment::Center);
    iconSlot.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::Grid::SetColumn(iconSlot, 0);

    bool activeDownload = !file.archived && file.state == 1;
    if (activeDownload) {
        double prog = file.total > 0 ? static_cast<double>(file.completed) / static_cast<double>(file.total) : 0.0;
        iconSlot.Children().Append(BuildDownloadProgressRing(prog, file.paused, file.total > 0));
    } else {
        muxc::Border iconFrame;
        iconFrame.Width(36);
        iconFrame.Height(36);
        iconFrame.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        iconFrame.Background(MakeBrush(LabelColor(file.archived ? 10 : 8)));

        muxc::FontIcon fallback;
        fallback.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
        fallback.FontSize(17);
        fallback.Foreground(MakeBrush(SecondaryLabelColor()));
        if (file.archived) fallback.Glyph(IsEaselArchivedFile(file) ? L"\uE70F" : L"\uE774");
        else if (file.missing) fallback.Glyph(L"\uE8A5");
        else if (IsMediaFile(file)) fallback.Glyph(IsMovieExtension(ExtensionLower(file.path)) ? L"\uE714" : L"\uE91B");
        else fallback.Glyph(L"\uE8A5");
        fallback.HorizontalAlignment(mux::HorizontalAlignment::Center);
        fallback.VerticalAlignment(mux::VerticalAlignment::Center);
        iconFrame.Child(fallback);
        iconSlot.Children().Append(iconFrame);

        muxc::Image img;
        img.Width(36);
        img.Height(36);
        img.Stretch(file.archived ? muxm::Stretch::Uniform : muxm::Stretch::UniformToFill);
        if (file.archived) {
            img.Width(20);
            img.Height(20);
        }
        muxc::Border imgClip;
        imgClip.Width(36);
        imgClip.Height(36);
        imgClip.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        imgClip.Child(img);
        iconSlot.Children().Append(imgClip);

        auto weakImg = winrt::make_weak(img);
        auto weakFrame = winrt::make_weak(iconFrame);
        if (file.archived && !file.source.empty()) {
            LoadFaviconAsync(ctrl->activeProfile(), file.source, [ctrl, weakImg, weakFrame](int w, int h, std::vector<uint8_t> bgra) {
                ctrl->ScheduleOnUi([weakImg, weakFrame, w, h, bgra = std::move(bgra)]() {
                    auto imgLive = weakImg.get();
                    if (!imgLive) return;
                    imgLive.Source(CreateWriteableBitmap(w, h, bgra.data()));
                    if (auto f = weakFrame.get()) {
                        if (auto fi = f.Child().try_as<muxc::FontIcon>()) fi.Visibility(mux::Visibility::Collapsed);
                    }
                });
            });
        } else if (!file.archived && file.state == 2 && !file.missing) {
            LoadThumbnailAsync(file.path, 96, [ctrl, weakImg, weakFrame](int w, int h, std::vector<uint8_t> bgra) {
                ctrl->ScheduleOnUi([weakImg, weakFrame, w, h, bgra = std::move(bgra)]() {
                    auto imgLive = weakImg.get();
                    if (!imgLive) return;
                    imgLive.Source(CreateWriteableBitmap(w, h, bgra.data()));
                    if (auto f = weakFrame.get()) {
                        if (auto fi = f.Child().try_as<muxc::FontIcon>()) fi.Visibility(mux::Visibility::Collapsed);
                    }
                });
            });
        }
    }
    row.Children().Append(iconSlot);

    // Title + detail subtitle
    muxc::StackPanel textCol;
    textCol.Orientation(muxc::Orientation::Vertical);
    textCol.VerticalAlignment(mux::VerticalAlignment::Center);
    textCol.Spacing(2);
    textCol.Margin(mux::Thickness{2, 0, 6, 0});
    muxc::Grid::SetColumn(textCol, 1);

    std::wstring displayName = file.archived ? file.title : FileNameFromPath(file.path);
    if (displayName.empty()) displayName = L"Download";

    muxc::TextBlock titleTb;
    titleTb.Text(displayName);
    titleTb.FontSize(13);
    titleTb.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    titleTb.Foreground(MakeBrush(file.missing ? SecondaryLabelColor() : LabelColor(240)));
    titleTb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
    titleTb.MaxLines(1);
    if (file.missing) {
        titleTb.TextDecorations(winrt::Windows::UI::Text::TextDecorations::Strikethrough);
    }
    textCol.Children().Append(titleTb);

    std::wstring detailStr = FileDetailText(file);
    muxc::TextBlock detailTb;
    detailTb.Text(detailStr);
    detailTb.FontSize(11);
    detailTb.Foreground(MakeBrush(SecondaryLabelColor()));
    detailTb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
    detailTb.MaxLines(1);
    textCol.Children().Append(detailTb);
    row.Children().Append(textCol);

    // Hover action buttons (RowActions.m)
    muxc::StackPanel actions;
    actions.Orientation(muxc::Orientation::Horizontal);
    actions.Spacing(2);
    actions.VerticalAlignment(mux::VerticalAlignment::Center);
    actions.Margin(mux::Thickness{0, 0, 8, 0});
    actions.Opacity(0.0);
    muxc::Grid::SetColumn(actions, 2);

    auto weakRow = winrt::make_weak(row);
    if (file.archived) {
        bool showingHidden = ctrl->showHidden();
        auto hideBtn = MakeUtilityButton(showingHidden ? L"\uE777" : L"\uED1A",
                                         showingHidden ? L"Restore to Library" : L"Hide from Library",
                                         [onHide, file, weakRow]() {
                                             if (auto r = weakRow.get(); r && onHide) onHide(file, r);
                                         });
        auto reopenBtn = MakeUtilityButton(L"\uE7A7", L"Open in New Tab", [ctrl, file]() {
            ctrl->OpenFile(file);
        });
        actions.Children().Append(hideBtn);
        actions.Children().Append(reopenBtn);
    } else {
        auto moreBtn = MakeUtilityButton(L"\uE712", L"Download actions", [ctrl, file, weakRow]() {
            if (auto r = weakRow.get()) ctrl->ShowFileContextMenu(r, file);
        });
        actions.Children().Append(moreBtn);
    }
    row.Children().Append(actions);

    std::wstring tip = file.archived ? file.source : file.path;
    if (!tip.empty()) muxc::ToolTipService::SetToolTip(row, winrt::box_value(tip));

    auto weakActions = winrt::make_weak(actions);
    row.PointerEntered([weakRow, weakActions](auto&&, auto&&) {
        if (auto r = weakRow.get()) r.Background(MakeBrush(LabelColor(19))); // ~0.075 alpha
        if (auto a = weakActions.get()) a.Opacity(1.0);
    });
    row.PointerExited([weakRow, weakActions](auto&&, auto&&) {
        if (auto r = weakRow.get()) r.Background(MakeBrush(0, 0, 0, 0));
        if (auto a = weakActions.get()) a.Opacity(0.0);
    });
    row.DoubleTapped([ctrl, file](auto&&, auto&& e) {
        e.Handled(true);
        ctrl->OpenFile(file);
    });
    row.RightTapped([ctrl, file, weakRow](auto&&, auto&& e) {
        e.Handled(true);
        if (auto r = weakRow.get()) ctrl->ShowFileContextMenu(r, file);
    });

    return row;
}

} // namespace SL
