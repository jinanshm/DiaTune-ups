#include "Tasks.h"
#include "../SidebarLibrary/Library.h"
#include "../Common/Platform.h"

#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Windows.System.h>

namespace SL {

struct TaskViewState {
    TaskStore* store = nullptr;
    int filter = 1; // 0=All, 1=Incomplete, 2=Completed, 3=Deleted
    std::wstring query;
    muxc::Grid root{nullptr};
    muxc::StackPanel listPanel{nullptr};
    muxc::TextBlock emptyText{nullptr};
    muxc::TextBox input{nullptr};
    muxc::Button addBtn{nullptr};
    muxc::Button filterBtn{nullptr};
    muxc::Button optionsBtn{nullptr};

    void Reload() {
        if (!store || !listPanel) return;
        listPanel.Children().Clear();
        const auto& src = (filter == 3) ? store->cleared() : store->items();
        size_t shown = 0;
        for (const auto& it : src) {
            if (filter == 1 && it.completed) continue;
            if (filter == 2 && !it.completed) continue;
            if (!query.empty() && !ContainsCaseInsensitive(it.text, query)) continue;
            auto cell = BuildTaskCell(it, filter == 3, store,
                [this]() { Reload(); },
                [](const mux::FrameworkElement&) {});
            listPanel.Children().Append(cell);
            ++shown;
        }
        emptyText.Visibility(shown == 0 ? mux::Visibility::Visible : mux::Visibility::Collapsed);
        if (shown == 0) {
            if (!store->error().empty()) emptyText.Text(store->error());
            else if (!query.empty()) emptyText.Text(L"No matching tasks");
            else if (filter == 3) emptyText.Text(L"No deleted tasks");
            else if (filter == 2) emptyText.Text(L"No completed tasks yet");
            else emptyText.Text(L"All clear. Add a task below.");
        }
        UpdateFilterChipSelection(filterBtn, {L"All", L"Incomplete", L"Completed", L"Deleted"}, filter);
        bool canAdd = store->loaded() && store->error().empty();
        input.IsEnabled(canAdd);
        bool hasText = !Trim(input.Text().c_str()).empty();
        addBtn.IsEnabled(canAdd && hasText);
        addBtn.Background(MakeBrush(hasText ? AccentColor(addBtn) : LabelColor(28)));
    }
};

// Keep one shared state per mounted task view
static std::shared_ptr<TaskViewState> g_activeTaskState;

mux::FrameworkElement CreateTaskContentView(const std::string& profile) {
    auto state = std::make_shared<TaskViewState>();
    state->store = &TaskStore::StoreForProfile(profile);
    g_activeTaskState = state;

    muxc::Grid root;
    muxc::RowDefinition r0, r1;
    r0.Height(mux::GridLength{1, mux::GridUnitType::Star});
    r1.Height(mux::GridLength{64, mux::GridUnitType::Pixel});
    root.RowDefinitions().Append(r0);
    root.RowDefinitions().Append(r1);
    state->root = root;

    muxc::ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    scroll.HorizontalScrollBarVisibility(muxc::ScrollBarVisibility::Disabled);
    state->listPanel = muxc::StackPanel();
    state->listPanel.Orientation(muxc::Orientation::Vertical);
    state->listPanel.Padding(mux::Thickness{0, 0, 8, 8});
    scroll.Content(state->listPanel);
    muxc::Grid::SetRow(scroll, 0);
    root.Children().Append(scroll);

    state->emptyText = muxc::TextBlock();
    state->emptyText.FontSize(14);
    state->emptyText.Foreground(MakeBrush(SecondaryLabelColor()));
    state->emptyText.TextAlignment(mux::TextAlignment::Center);
    state->emptyText.TextWrapping(mux::TextWrapping::Wrap);
    state->emptyText.VerticalAlignment(mux::VerticalAlignment::Center);
    state->emptyText.HorizontalAlignment(mux::HorizontalAlignment::Center);
    state->emptyText.Margin(mux::Thickness{24, 0, 24, 0});
    state->emptyText.IsHitTestVisible(false);
    muxc::Grid::SetRow(state->emptyText, 0);
    root.Children().Append(state->emptyText);

    // Floating bottom composer (TaskView.m: 46px tall, r=12, input + 32x32 arrow.up send button)
    muxc::Border composer;
    composer.Height(46);
    composer.Margin(mux::Thickness{8, 8, 8, 10});
    composer.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    composer.Background(MakeBrush(ControlBgColor(190)));
    composer.BorderBrush(MakeBrush(LabelColor(32)));
    composer.BorderThickness(mux::Thickness{1, 1, 1, 1});
    muxc::Grid::SetRow(composer, 1);

    muxc::Grid compGrid;
    muxc::ColumnDefinition cc0, cc1;
    cc0.Width(mux::GridLength{1, mux::GridUnitType::Star});
    cc1.Width(mux::GridLength{42, mux::GridUnitType::Pixel});
    compGrid.ColumnDefinitions().Append(cc0);
    compGrid.ColumnDefinitions().Append(cc1);

    state->input = muxc::TextBox();
    state->input.PlaceholderText(L"Add a task\x2026");
    state->input.FontSize(14);
    state->input.BorderThickness(mux::Thickness{0, 0, 0, 0});
    state->input.Background(MakeBrush(0, 0, 0, 0));
    state->input.Padding(mux::Thickness{14, 11, 8, 10});
    state->input.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::Grid::SetColumn(state->input, 0);
    compGrid.Children().Append(state->input);

    state->addBtn = muxc::Button();
    state->addBtn.Width(32);
    state->addBtn.Height(32);
    state->addBtn.Padding(mux::Thickness{0, 0, 0, 0});
    state->addBtn.CornerRadius(mux::CornerRadius{9, 9, 9, 9});
    state->addBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    state->addBtn.VerticalAlignment(mux::VerticalAlignment::Center);
    state->addBtn.HorizontalAlignment(mux::HorizontalAlignment::Center);
    muxc::FontIcon upIcon;
    upIcon.Glyph(L"\uE74A"); // Up arrow
    upIcon.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    upIcon.FontSize(14);
    upIcon.Foreground(MakeBrush(255, 255, 255, 255));
    state->addBtn.Content(upIcon);
    muxc::ToolTipService::SetToolTip(state->addBtn, winrt::box_value(L"Add task (Enter)"));
    muxc::Grid::SetColumn(state->addBtn, 1);
    compGrid.Children().Append(state->addBtn);

    composer.Child(compGrid);
    root.Children().Append(composer);

    // Header filter & options buttons
    state->filterBtn = MakeFilterChip(L"Show tasks", {L"All", L"Incomplete", L"Completed", L"Deleted"}, state->filter,
        [state](int idx) {
            state->filter = idx;
            state->Reload();
        });
    state->optionsBtn = MakeUtilityButton(L"\uE712", L"Task actions", [state]() {
        if (!state->store) return;
        muxc::MenuFlyout menu;
        muxc::MenuFlyoutItem clearDone;
        clearDone.Text(L"Clear Completed");
        clearDone.Click([state](auto&&, auto&&) { state->store->ClearCompleted(); state->Reload(); });
        menu.Items().Append(clearDone);

        muxc::MenuFlyoutItem clearAll;
        clearAll.Text(L"Clear All Tasks");
        clearAll.IsEnabled(!state->store->items().empty());
        clearAll.Click([state](auto&&, auto&&) { state->store->Clear(); state->Reload(); });
        menu.Items().Append(clearAll);

        menu.Items().Append(muxc::MenuFlyoutSeparator());

        muxc::MenuFlyoutItem restoreDel;
        restoreDel.Text(L"Restore Deleted Tasks");
        restoreDel.IsEnabled(!state->store->cleared().empty());
        restoreDel.Click([state](auto&&, auto&&) { state->store->RestoreCleared(); state->Reload(); });
        menu.Items().Append(restoreDel);
        menu.ShowAt(state->optionsBtn);
    });

    auto doAdd = [state]() {
        if (!state->store) return;
        if (state->store->Add(state->input.Text().c_str())) {
            state->input.Text(L"");
            state->Reload();
        }
    };
    state->addBtn.Click([doAdd](auto&&, auto&&) { doAdd(); });
    state->input.TextChanged([state](auto&&, auto&&) {
        bool hasText = !Trim(state->input.Text().c_str()).empty();
        state->addBtn.IsEnabled(hasText && state->store && state->store->loaded() && state->store->error().empty());
        state->addBtn.Background(MakeBrush(hasText ? AccentColor(state->addBtn) : LabelColor(28)));
    });
    state->input.KeyDown([doAdd](auto&&, auto&& e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter) {
            e.Handled(true);
            doAdd();
        }
    });

    state->Reload();
    return root;
}

std::vector<mux::FrameworkElement> GetTaskHeaderButtons() {
    if (!g_activeTaskState) return {};
    return {g_activeTaskState->filterBtn, g_activeTaskState->optionsBtn};
}

void ReloadTaskContentView(const std::string& profile, const std::wstring& query) {
    if (!g_activeTaskState) return;
    g_activeTaskState->store = &TaskStore::StoreForProfile(profile);
    g_activeTaskState->query = query;
    g_activeTaskState->Reload();
}

} // namespace SL
