#include "Tasks.h"
#include "../SidebarLibrary/Library.h"

#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Text.h>

namespace SL {

mux::FrameworkElement BuildTaskCell(
    const TaskItem& item,
    bool deletedView,
    TaskStore* store,
    std::function<void()> onChanged,
    std::function<void(const mux::FrameworkElement&)> onDeleteVisual) {

    // Port of TaskCell.m: 54px row, hover pill r=11, 28x28 check circle button, 14px text, inline editing.
    muxc::Grid row;
    row.MinHeight(50);
    row.Margin(mux::Thickness{2, 2, 2, 2});
    row.CornerRadius(mux::CornerRadius{11, 11, 11, 11});
    row.Background(MakeBrush(0, 0, 0, 0));

    muxc::ColumnDefinition c0, c1;
    c0.Width(mux::GridLength{deletedView ? 12.0 : 38.0, mux::GridUnitType::Pixel});
    c1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    row.ColumnDefinitions().Append(c0);
    row.ColumnDefinitions().Append(c1);

    if (!deletedView) {
        muxc::Button check;
        check.Width(28);
        check.Height(28);
        check.Padding(mux::Thickness{0, 0, 0, 0});
        check.Margin(mux::Thickness{6, 0, 0, 0});
        check.Background(MakeBrush(0, 0, 0, 0));
        check.BorderThickness(mux::Thickness{0, 0, 0, 0});
        check.CornerRadius(mux::CornerRadius{14, 14, 14, 14});
        check.VerticalAlignment(mux::VerticalAlignment::Center);

        muxc::FontIcon ic;
        ic.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
        ic.FontSize(18);
        ic.Glyph(item.completed ? L"\uE73E" : L"\uEA3A"); // CheckMark in circle / CircleRing
        if (item.completed) ic.Glyph(L"\uEC61"); // CompletedSolid
        ic.Foreground(MakeBrush(item.completed ? AccentColor(check) : SecondaryLabelColor()));
        check.Content(ic);
        muxc::ToolTipService::SetToolTip(check, winrt::box_value(item.completed ? L"Mark incomplete" : L"Complete task"));
        check.Click([store, item, onChanged](auto&&, auto&&) {
            if (!store) return;
            store->SetCompleted(!item.completed, item.id);
            if (onChanged) onChanged();
        });
        muxc::Grid::SetColumn(check, 0);
        row.Children().Append(check);
    }

    muxc::Grid textHost;
    textHost.VerticalAlignment(mux::VerticalAlignment::Center);
    textHost.Margin(mux::Thickness{0, 8, 12, 8});
    muxc::Grid::SetColumn(textHost, 1);

    muxc::TextBlock label;
    label.Text(item.text);
    label.FontSize(14);
    label.TextWrapping(mux::TextWrapping::Wrap);
    label.MaxLines(2);
    label.TextTrimming(mux::TextTrimming::CharacterEllipsis);
    label.Foreground(MakeBrush(item.completed ? SecondaryLabelColor() : LabelColor(240)));
    if (item.completed) {
        label.TextDecorations(winrt::Windows::UI::Text::TextDecorations::Strikethrough);
    }
    textHost.Children().Append(label);

    muxc::TextBox editor;
    editor.Text(item.text);
    editor.FontSize(14);
    editor.BorderThickness(mux::Thickness{0, 0, 0, 0});
    editor.Background(MakeBrush(ControlBgColor(140)));
    editor.Padding(mux::Thickness{4, 2, 4, 2});
    editor.Visibility(mux::Visibility::Collapsed);
    textHost.Children().Append(editor);

    row.Children().Append(textHost);

    auto weakLabel = winrt::make_weak(label);
    auto weakEditor = winrt::make_weak(editor);
    auto startEdit = [deletedView, weakLabel, weakEditor]() {
        if (deletedView) return;
        auto l = weakLabel.get();
        auto e = weakEditor.get();
        if (!l || !e) return;
        l.Visibility(mux::Visibility::Collapsed);
        e.Visibility(mux::Visibility::Visible);
        e.Focus(mux::FocusState::Programmatic);
        e.SelectAll();
    };
    auto commitEdit = [store, item, weakLabel, weakEditor, onChanged](bool cancel) {
        auto l = weakLabel.get();
        auto e = weakEditor.get();
        if (!l || !e || e.Visibility() != mux::Visibility::Visible) return;
        std::wstring newText = cancel ? item.text : std::wstring(e.Text().c_str());
        e.Visibility(mux::Visibility::Collapsed);
        l.Visibility(mux::Visibility::Visible);
        if (!cancel && store) {
            store->Edit(newText, item.id);
            if (onChanged) onChanged();
        }
    };

    editor.LostFocus([commitEdit](auto&&, auto&&) { commitEdit(false); });
    editor.KeyDown([commitEdit](auto&&, auto&& e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter) {
            e.Handled(true);
            commitEdit(false);
        } else if (e.Key() == winrt::Windows::System::VirtualKey::Escape) {
            e.Handled(true);
            commitEdit(true);
        }
    });

    auto weakRow = winrt::make_weak(row);
    row.PointerEntered([weakRow](auto&&, auto&&) {
        if (auto r = weakRow.get()) r.Background(MakeBrush(LabelColor(12))); // ~0.045 alpha
    });
    row.PointerExited([weakRow](auto&&, auto&&) {
        if (auto r = weakRow.get()) r.Background(MakeBrush(0, 0, 0, 0));
    });
    if (!deletedView) {
        label.Tapped([startEdit](auto&&, auto&& e) { e.Handled(true); startEdit(); });
    }
    row.RightTapped([deletedView, store, item, weakRow, startEdit, onChanged, onDeleteVisual](auto&&, auto&& e) {
        e.Handled(true);
        auto r = weakRow.get();
        if (!r || !store) return;
        muxc::MenuFlyout menu;
        if (deletedView) {
            muxc::MenuFlyoutItem restore;
            restore.Text(L"Restore");
            restore.Click([store, item, onChanged](auto&&, auto&&) {
                store->Restore(item.id);
                if (onChanged) onChanged();
            });
            menu.Items().Append(restore);
        } else {
            muxc::MenuFlyoutItem edit;
            edit.Text(L"Edit");
            edit.Click([startEdit](auto&&, auto&&) { startEdit(); });
            menu.Items().Append(edit);

            muxc::MenuFlyoutItem del;
            del.Text(L"Delete");
            del.Click([store, item, r, onChanged, onDeleteVisual](auto&&, auto&&) {
                if (onDeleteVisual) onDeleteVisual(r);
                store->Remove(item.id);
                if (onChanged) onChanged();
            });
            menu.Items().Append(del);
        }
        menu.ShowAt(r);
    });

    return row;
}

} // namespace SL
