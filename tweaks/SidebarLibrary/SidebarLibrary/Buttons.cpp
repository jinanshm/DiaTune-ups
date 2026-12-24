#include "Library.h"
#include "../Common/Platform.h"

#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Windows.Foundation.h>

namespace muxi = winrt::Microsoft::UI::Xaml::Input;

namespace SL {

muxc::Button MakeUtilityButton(const std::wstring& glyph, const std::wstring& tooltip, std::function<void()> onClick) {
    muxc::Button btn;
    btn.Width(30);
    btn.Height(30);
    btn.Padding(mux::Thickness{0, 0, 0, 0});
    btn.CornerRadius(mux::CornerRadius{11, 11, 11, 11});
    btn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    btn.Background(MakeBrush(1, 0, 0, 0)); // A=1 keeps full 30x30 box hit-testable in WinUI 3
    btn.IsTabStop(false);

    muxc::FontIcon icon;
    icon.Glyph(glyph);
    icon.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    icon.FontSize(14);
    icon.Foreground(MakeBrush(LabelColor(220)));
    btn.Content(icon);

    if (!tooltip.empty()) {
        muxc::ToolTipService::SetToolTip(btn, winrt::box_value(tooltip));
    }

    auto weakBtn = winrt::make_weak(btn);
    btn.PointerEntered([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) b.Background(MakeBrush(LabelColor(16)));
    });
    btn.PointerExited([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) b.Background(MakeBrush(1, 0, 0, 0));
    });
    btn.PointerPressed([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) b.Background(MakeBrush(LabelColor(26)));
    });
    btn.PointerReleased([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) b.Background(MakeBrush(LabelColor(16)));
    });
    if (onClick) {
        btn.Click([onClick = std::move(onClick)](auto&&, auto&&) { onClick(); });
    }
    return btn;
}

muxc::Button MakeCategoryButton(const std::wstring& title, const std::wstring& glyph, bool active, std::function<void()> onClick) {
    // Matches macOS DPLibraryCategoryCell: 76x65, icon 22px above 12px Medium label, accent icon.
    muxc::Button btn;
    btn.Width(76);
    btn.Height(65);
    btn.Padding(mux::Thickness{0, 0, 0, 0});
    btn.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    btn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    btn.Background(MakeBrush(1, 0, 0, 0)); // A=1 keeps full 76x65 box hit-testable in WinUI 3
    btn.Tag(winrt::box_value(active));

    muxc::StackPanel sp;
    sp.Orientation(muxc::Orientation::Vertical);
    sp.HorizontalAlignment(mux::HorizontalAlignment::Center);
    sp.VerticalAlignment(mux::VerticalAlignment::Center);
    sp.Spacing(6);

    muxc::FontIcon icon;
    icon.Glyph(glyph);
    icon.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    icon.FontSize(20);
    icon.HorizontalAlignment(mux::HorizontalAlignment::Center);
    icon.Foreground(MakeBrush(AccentColor(btn)));
    sp.Children().Append(icon);

    muxc::TextBlock label;
    label.Text(title == L"Archived Tabs" ? L"Archive" : title);
    label.FontSize(12);
    label.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Medium());
    label.Foreground(MakeBrush(LabelColor(235)));
    label.HorizontalAlignment(mux::HorizontalAlignment::Center);
    label.TextTrimming(mux::TextTrimming::CharacterEllipsis);
    label.MaxWidth(72);
    sp.Children().Append(label);

    btn.Content(sp);
    muxc::ToolTipService::SetToolTip(btn, winrt::box_value(title));

    auto weakBtn = winrt::make_weak(btn);
    btn.PointerEntered([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) {
            bool isActive = winrt::unbox_value_or<bool>(b.Tag(), false);
            if (!isActive) b.Background(MakeBrush(LabelColor(10)));
        }
    });
    btn.PointerExited([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) b.Background(MakeBrush(1, 0, 0, 0));
    });
    if (onClick) {
        btn.Click([onClick = std::move(onClick)](auto&&, auto&&) { onClick(); });
    }
    return btn;
}

} // namespace SL
