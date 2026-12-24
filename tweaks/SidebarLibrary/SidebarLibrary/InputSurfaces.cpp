#include "Library.h"

#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Windows.Foundation.h>

namespace SL {

muxc::Button MakeFilterChip(const std::wstring& tooltip, const std::vector<std::wstring>& items,
                            int selectedIndex, std::function<void(int)> onSelect) {
    // Port of InputSurfaces.m DPLibraryFilterButton (rounded 11px chip, 36px high, filter icon + label).
    muxc::Button btn;
    btn.Width(122);
    btn.Height(36);
    btn.Padding(mux::Thickness{10, 0, 10, 0});
    btn.HorizontalContentAlignment(mux::HorizontalAlignment::Left);
    btn.CornerRadius(mux::CornerRadius{11, 11, 11, 11});
    btn.BorderThickness(mux::Thickness{1, 1, 1, 1});
    btn.BorderBrush(MakeBrush(LabelColor(22)));
    btn.Background(MakeBrush(LabelColor(12)));

    muxc::StackPanel sp;
    sp.Orientation(muxc::Orientation::Horizontal);
    sp.Spacing(7);
    sp.VerticalAlignment(mux::VerticalAlignment::Center);

    muxc::FontIcon icon;
    icon.Glyph(L"\uE71C"); // Filter icon
    icon.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    icon.FontSize(13);
    icon.Foreground(MakeBrush(SecondaryLabelColor()));
    sp.Children().Append(icon);

    muxc::TextBlock label;
    std::wstring current = (selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < items.size())
        ? items[selectedIndex] : L"Filter";
    label.Text(current);
    label.FontSize(13);
    label.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    label.Foreground(MakeBrush(LabelColor(235)));
    label.TextTrimming(mux::TextTrimming::CharacterEllipsis);
    label.MaxWidth(82);
    sp.Children().Append(label);

    btn.Content(sp);
    if (!tooltip.empty()) muxc::ToolTipService::SetToolTip(btn, winrt::box_value(tooltip));

    auto weakBtn = winrt::make_weak(btn);
    btn.Click([weakBtn, items, onSelect](auto&&, auto&&) {
        auto b = weakBtn.get();
        if (!b) return;
        muxc::MenuFlyout menu;
        int cur = winrt::unbox_value_or<int>(b.Tag(), 0);
        for (size_t i = 0; i < items.size(); ++i) {
            muxc::ToggleMenuFlyoutItem item;
            item.Text(items[i]);
            item.IsChecked(static_cast<int>(i) == cur);
            int idx = static_cast<int>(i);
            item.Click([weakBtn, items, idx, onSelect](auto&&, auto&&) {
                if (auto btnLive = weakBtn.get()) {
                    UpdateFilterChipSelection(btnLive, items, idx);
                }
                if (onSelect) onSelect(idx);
            });
            menu.Items().Append(item);
        }
        menu.ShowAt(b);
    });
    btn.Tag(winrt::box_value(selectedIndex));
    return btn;
}

void UpdateFilterChipSelection(const muxc::Button& chip, const std::vector<std::wstring>& items, int selectedIndex) {
    if (!chip) return;
    chip.Tag(winrt::box_value(selectedIndex));
    if (auto sp = chip.Content().try_as<muxc::StackPanel>()) {
        if (sp.Children().Size() >= 2) {
            if (auto tb = sp.Children().GetAt(1).try_as<muxc::TextBlock>()) {
                if (selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < items.size()) {
                    tb.Text(items[selectedIndex]);
                }
            }
        }
        if (sp.Children().Size() >= 1) {
            if (auto ic = sp.Children().GetAt(0).try_as<muxc::FontIcon>()) {
                ic.Foreground(MakeBrush(SecondaryLabelColor()));
            }
        }
    }
    chip.BorderBrush(MakeBrush(LabelColor(22)));
    chip.Background(MakeBrush(LabelColor(12)));
}

} // namespace SL
