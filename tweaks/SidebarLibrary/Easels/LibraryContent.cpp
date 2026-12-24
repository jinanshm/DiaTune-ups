#include "Easels.h"
#include "../SidebarLibrary/Library.h"

#include <algorithm>
#include <cmath>

namespace SL {

// Implemented in LibraryCard.cpp
mux::FrameworkElement BuildEaselCard(const EaselSummary& summary, bool trashed,
                                     double cardWidth, double cardHeight,
                                     std::function<void()> onRefresh);

struct EaselContentState {
    std::string profile = "Default";
    std::wstring query;
    bool showTrash = false;

    muxc::Grid root{nullptr};
    muxc::ScrollViewer scroll{nullptr};
    muxc::Grid grid{nullptr};
    muxc::StackPanel emptyPanel{nullptr};
    muxc::TextBlock emptyText{nullptr};
    muxc::Button createBtn{nullptr};
    muxc::Button importBtn{nullptr};
    muxc::Button trashBtn{nullptr};

    void Reload() {
        if (!grid) return;
        grid.Children().Clear();
        grid.ColumnDefinitions().Clear();
        grid.RowDefinitions().Clear();

        auto all = showTrash ? EaselStore::Shared().ListTrashed() : EaselStore::Shared().List();
        std::vector<EaselSummary> filtered;
        for (const auto& s : all) {
            if (!profile.empty() && s.profile != profile) {
                continue;
            }
            if (!query.empty() && !ContainsCaseInsensitive(s.title, query)) continue;
            filtered.push_back(s);
        }

        double availW = std::max(140.0, LibraryController::Shared().expandedWidth() - 120.0);
        int cols = availW >= 330.0 ? 2 : 1;
        double gap = 16.0;
        double cardW = std::max(80.0, (availW - gap * (cols + 1)) / cols);
        double cardH = std::max(150.0, std::min(190.0, cardW));

        for (int c = 0; c < cols; ++c) {
            muxc::ColumnDefinition cd;
            cd.Width(mux::GridLength{cardW + gap, mux::GridUnitType::Pixel});
            grid.ColumnDefinitions().Append(cd);
        }
        size_t rows = (filtered.size() + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols);
        for (size_t r = 0; r < rows; ++r) {
            muxc::RowDefinition rd;
            rd.Height(mux::GridLength{cardH + gap, mux::GridUnitType::Pixel});
            grid.RowDefinitions().Append(rd);
        }
        grid.Padding(mux::Thickness{gap * 0.5, gap * 0.5, gap * 0.5, gap});

        for (size_t i = 0; i < filtered.size(); ++i) {
            auto card = BuildEaselCard(filtered[i], showTrash, cardW, cardH, [this]() { Reload(); });
            card.Margin(mux::Thickness{gap * 0.5, gap * 0.5, gap * 0.5, gap * 0.5});
            muxc::Grid::SetColumn(card, static_cast<int>(i % cols));
            muxc::Grid::SetRow(card, static_cast<int>(i / cols));
            grid.Children().Append(card);
        }

        bool isEmpty = filtered.empty();
        emptyPanel.Visibility(isEmpty ? mux::Visibility::Visible : mux::Visibility::Collapsed);
        createBtn.Visibility((isEmpty && query.empty() && !showTrash) ? mux::Visibility::Visible : mux::Visibility::Collapsed);
        if (isEmpty) {
            if (!query.empty()) emptyText.Text(L"No matching Easels");
            else if (showTrash) emptyText.Text(L"No recently deleted Easels.");
            else emptyText.Text(L"No Easels yet. Collect images, text and drawings in your first board.");
        }

        auto acc = AccentColor(trashBtn);
        trashBtn.Background(MakeBrush(showTrash ? wui::Color{30, acc.R, acc.G, acc.B} : wui::Color{0, 0, 0, 0}));
        if (auto ic = trashBtn.Content().try_as<muxc::FontIcon>()) {
            ic.Foreground(MakeBrush(showTrash ? acc : LabelColor(220)));
        }
        muxc::ToolTipService::SetToolTip(trashBtn, winrt::box_value(showTrash ? L"Back to Easels" : L"Recently Deleted Easels"));
    }
};

static std::shared_ptr<EaselContentState> g_easelState;

mux::FrameworkElement CreateEaselLibraryView(const std::string& profile) {
    auto st = std::make_shared<EaselContentState>();
    st->profile = profile.empty() ? "Default" : profile;
    g_easelState = st;

    st->root = muxc::Grid();
    st->scroll = muxc::ScrollViewer();
    st->scroll.VerticalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    st->scroll.HorizontalScrollBarVisibility(muxc::ScrollBarVisibility::Disabled);
    st->grid = muxc::Grid();
    st->scroll.Content(st->grid);
    st->root.Children().Append(st->scroll);

    st->emptyPanel = muxc::StackPanel();
    st->emptyPanel.Spacing(12);
    st->emptyPanel.HorizontalAlignment(mux::HorizontalAlignment::Center);
    st->emptyPanel.VerticalAlignment(mux::VerticalAlignment::Center);
    st->emptyPanel.MaxWidth(280);

    muxc::FontIcon icon;
    icon.Glyph(L"\uE70F");
    icon.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    icon.FontSize(32);
    icon.Foreground(MakeBrush(SecondaryLabelColor()));
    icon.HorizontalAlignment(mux::HorizontalAlignment::Center);
    st->emptyPanel.Children().Append(icon);

    st->emptyText = muxc::TextBlock();
    st->emptyText.FontSize(14);
    st->emptyText.Foreground(MakeBrush(SecondaryLabelColor()));
    st->emptyText.TextAlignment(mux::TextAlignment::Center);
    st->emptyText.TextWrapping(mux::TextWrapping::Wrap);
    st->emptyPanel.Children().Append(st->emptyText);

    st->createBtn = muxc::Button();
    st->createBtn.Content(winrt::box_value(L"New Easel"));
    st->createBtn.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
    st->createBtn.Padding(mux::Thickness{18, 6, 18, 6});
    st->createBtn.HorizontalAlignment(mux::HorizontalAlignment::Center);
    st->createBtn.Click([st](auto&&, auto&&) {
        EaselCreateNewAndOpen(st->profile);
    });
    st->emptyPanel.Children().Append(st->createBtn);
    st->root.Children().Append(st->emptyPanel);

    st->importBtn = MakeUtilityButton(L"\uE896", L"Import Easel (.easel / .html)", [st]() {
        HWND owner = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
        std::wstring path;
        if (OpenFileDialogForEasel(owner, path)) {
            std::wstring err;
            auto doc = ImportPortableEaselFile(path, st->profile, &err);
            if (doc) {
                st->Reload();
                EaselOpenEditor(doc);
            } else {
                MessageBoxW(owner, err.c_str(), L"Couldn\x2019t import Easel", MB_OK | MB_ICONWARNING);
            }
        }
    });

    st->trashBtn = MakeUtilityButton(L"\uE74D", L"Recently Deleted Easels", [st]() {
        st->showTrash = !st->showTrash;
        st->Reload();
    });

    EaselStore::Shared().SetOnCatalogChanged([st]() {
        LibraryController::Shared().ScheduleOnUi([st]() { st->Reload(); });
    });

    st->Reload();
    return st->root;
}

std::vector<mux::FrameworkElement> GetEaselHeaderButtons() {
    if (!g_easelState) return {};
    return {g_easelState->importBtn, g_easelState->trashBtn};
}

void ReloadEaselLibraryView(const std::string& profile, const std::wstring& query) {
    if (!g_easelState) return;
    g_easelState->profile = profile.empty() ? "Default" : profile;
    g_easelState->query = query;
    g_easelState->Reload();
}

} // namespace SL
