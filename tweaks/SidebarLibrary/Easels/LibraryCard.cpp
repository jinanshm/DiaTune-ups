#include "Easels.h"
#include "../SidebarLibrary/Library.h"

#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>

namespace SL {

mux::FrameworkElement BuildEaselCard(const EaselSummary& summary, bool trashed,
                                     double cardWidth, double cardHeight,
                                     std::function<void()> onRefresh) {
    // Port of LibraryCard.m: outer hover pill (r=14), inner paper card (8px inset, r=9, 3px white border),
    // accent pencil icon above 17px SemiBold title.
    muxc::Grid root;
    root.Width(cardWidth);
    root.Height(cardHeight);
    root.CornerRadius(mux::CornerRadius{14, 14, 14, 14});
    root.Background(MakeBrush(0, 0, 0, 0));

    muxc::Border paper;
    paper.Margin(mux::Thickness{8, 8, 8, 8});
    paper.CornerRadius(mux::CornerRadius{9, 9, 9, 9});
    paper.Background(MakeBrush(IsLightTheme() ? wui::Color{225, 255, 255, 255} : wui::Color{215, 44, 44, 50}));
    paper.BorderBrush(MakeBrush(IsLightTheme() ? wui::Color{180, 255, 255, 255} : wui::Color{90, 255, 255, 255}));
    paper.BorderThickness(mux::Thickness{3, 3, 3, 3});
    paper.Padding(mux::Thickness{13, 13, 13, 13});

    muxc::Grid inner;
    muxc::StackPanel bottomContent;
    bottomContent.VerticalAlignment(mux::VerticalAlignment::Bottom);
    bottomContent.Spacing(6);

    muxc::FontIcon mark;
    mark.Glyph(L"\uE70F"); // Edit / Pencil
    mark.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    mark.FontSize(20);
    mark.Foreground(MakeBrush(AccentColor(mark)));
    mark.HorizontalAlignment(mux::HorizontalAlignment::Left);
    bottomContent.Children().Append(mark);

    muxc::TextBlock titleTb;
    titleTb.Text(summary.title);
    titleTb.FontSize(17);
    titleTb.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    titleTb.Foreground(MakeBrush(LabelColor(240)));
    titleTb.TextWrapping(mux::TextWrapping::Wrap);
    titleTb.MaxLines(2);
    titleTb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
    bottomContent.Children().Append(titleTb);
    inner.Children().Append(bottomContent);

    if (trashed) {
        muxc::Button restore;
        restore.Content(winrt::box_value(L"Restore"));
        restore.Height(26);
        restore.FontSize(11);
        restore.Padding(mux::Thickness{10, 0, 10, 0});
        restore.CornerRadius(mux::CornerRadius{6, 6, 6, 6});
        restore.HorizontalAlignment(mux::HorizontalAlignment::Right);
        restore.VerticalAlignment(mux::VerticalAlignment::Top);
        restore.Click([summary, onRefresh](auto&&, auto&&) {
            EaselStore::Shared().Restore(summary.id);
            if (onRefresh) onRefresh();
        });
        inner.Children().Append(restore);
    }

    paper.Child(inner);
    root.Children().Append(paper);

    auto weakRoot = winrt::make_weak(root);
    root.PointerEntered([weakRoot](auto&&, auto&&) {
        if (auto r = weakRoot.get()) r.Background(MakeBrush(LabelColor(18)));
    });
    root.PointerExited([weakRoot](auto&&, auto&&) {
        if (auto r = weakRoot.get()) r.Background(MakeBrush(0, 0, 0, 0));
    });
    if (!trashed) {
        root.PointerPressed([summary](auto&&, auto&& e) {
            if (e.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed()) {
                auto doc = EaselStore::Shared().Load(summary.id);
                if (doc) EaselOpenEditor(doc);
            }
        });
    }
    root.RightTapped([summary, trashed, weakRoot, onRefresh](auto&&, auto&& e) {
        e.Handled(true);
        auto r = weakRoot.get();
        if (!r) return;
        muxc::MenuFlyout menu;
        if (trashed) {
            muxc::MenuFlyoutItem restore;
            restore.Text(L"Restore Easel");
            restore.Click([summary, onRefresh](auto&&, auto&&) {
                EaselStore::Shared().Restore(summary.id);
                if (onRefresh) onRefresh();
            });
            menu.Items().Append(restore);
        } else {
            muxc::MenuFlyoutItem rename;
            rename.Text(L"Rename Easel\x2026");
            rename.Click([summary, weakRoot, onRefresh](auto&&, auto&&) {
                auto doc = EaselStore::Shared().Load(summary.id);
                auto r = weakRoot.get();
                if (doc && r) {
                    EaselShowRenameDialog(r.XamlRoot(), doc, onRefresh);
                }
            });
            menu.Items().Append(rename);

            muxc::MenuFlyoutItem del;
            del.Text(L"Delete Easel");
            del.Click([summary, onRefresh](auto&&, auto&&) {
                EaselStore::Shared().Trash(summary.id);
                if (onRefresh) onRefresh();
            });
            menu.Items().Append(del);
        }
        menu.ShowAt(r);
    });

    return root;
}

} // namespace SL
