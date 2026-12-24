#include "Library.h"
#include "../Common/Platform.h"
#include "../Tasks/Tasks.h"
#include "../Easels/Easels.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <queue>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>

namespace muxs = winrt::Microsoft::UI::Xaml::Shapes;

namespace SL {

// Implemented in FileRows.cpp
mux::FrameworkElement BuildDateHeaderRow(const std::wstring& heading);
mux::FrameworkElement BuildLibraryFileRow(LibraryController* ctrl, const LibraryFile& file,
                                          std::function<void(const LibraryFile&, const mux::FrameworkElement&)> onHide);

namespace {

const DiaTweakDef kPatches[] = {
    {
        "sidebarLibrary",
        "Sidebar Library",
        "Browse Tasks, Easels, Media, Downloads and archived tabs beside your current page (Ctrl+Shift+L).",
        "Sidebar & Tab Bar",
        "\xEE\xA3\xB1", // E8F1
        false,
        85,
        nullptr,
        nullptr,
        nullptr,
        0
    },
    {
        "sidebarLibraryRecent",
        "Recent downloads preview",
        "Preview recent downloads when hovering over the Library icon.",
        "Sidebar & Tab Bar",
        "\xEE\xA2\x96", // E896
        true,
        86,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    },
    {
        "sidebarLibraryDust",
        "Dust dissolve effect",
        "Dissolve hidden or cleared items into subtle drifting particles.",
        "Sidebar & Tab Bar",
        "\xEE\x9E\x90", // E790
        true,
        87,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    },
    {
        "tasks",
        "Tasks",
        "Keep a simple local task list in Library. Completed and cleared tasks remain recoverable.",
        "Sidebar & Tab Bar",
        "\xEE\x9C\xBA", // E73A
        true,
        90,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    },
    {
        "easels",
        "Easels",
        "Keep local visual boards with shapes, text, drawings and images in your Library.",
        "Sidebar & Tab Bar",
        "\xEE\x9C\x8F", // E70F
        true,
        91,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    }
};

constexpr wchar_t kFooterBtnName[] = L"DiaTweaksSidebarLibraryButton";
constexpr wchar_t kDrawerName[] = L"DiaTweaksSidebarLibraryDrawer";

std::mutex g_uiQueueMx;
std::queue<std::function<void()>> g_uiQueue;

double EaseSmoothStep(double t) {
    t = std::max(0.0, std::min(1.0, t));
    return t * t * (3.0 - 2.0 * t);
}

mux::FrameworkElement FindNamedElement(const wchar_t* name) {
    auto* host = GetHost();
    if (!host || !host->findNodes || !host->nodeObject) return nullptr;
    uint64_t handles[8]{};
    int n = host->findNodes(name, handles, 8);
    mux::FrameworkElement fallback{nullptr};
    for (int i = 0; i < n; ++i) {
        void* raw = host->nodeObject(handles[i]);
        if (!raw) continue;
        winrt::Windows::Foundation::IInspectable insp{nullptr};
        winrt::attach_abi(insp, raw);
        auto fe = insp.try_as<mux::FrameworkElement>();
        if (!fe) continue;
        if (fe.Visibility() == mux::Visibility::Visible && fe.ActualWidth() > 0 && fe.ActualHeight() > 0) {
            return fe;
        }
        if (!fallback && fe.ActualWidth() > 0 && fe.ActualHeight() > 0) {
            fallback = fe;
        }
    }
    return fallback;
}

muxc::Panel FindCommonAncestorPanel(const mux::FrameworkElement& a, const mux::FrameworkElement& b) {
    if (!a) return nullptr;
    std::vector<mux::DependencyObject> chainA;
    mux::DependencyObject cur = a;
    while (cur && chainA.size() < 40) {
        chainA.push_back(cur);
        cur = muxm::VisualTreeHelper::GetParent(cur);
    }
    if (b) {
        cur = b;
        int depth = 0;
        while (cur && depth++ < 40) {
            for (const auto& anc : chainA) {
                if (anc == cur) {
                    if (auto p = cur.try_as<muxc::Panel>()) return p;
                }
            }
            cur = muxm::VisualTreeHelper::GetParent(cur);
        }
    }
    // Fall back to nearest Panel above `a`
    for (size_t i = 1; i < chainA.size(); ++i) {
        if (auto p = chainA[i].try_as<muxc::Panel>()) return p;
    }
    return nullptr;
}

} // namespace

LibraryController& LibraryController::Shared() {
    static LibraryController s_instance;
    return s_instance;
}

void LibraryController::ScheduleOnUi(std::function<void()> fn) {
    if (!fn) return;
    std::lock_guard<std::mutex> lk(g_uiQueueMx);
    g_uiQueue.push(std::move(fn));
}

void LibraryController::DrainUiQueue() {
    // Cap callbacks per frame so bursts of favicons/thumbnails never stall the UI thread.
    constexpr size_t kMaxPerDrain = 12;
    std::vector<std::function<void()>> batch;
    bool hasMore = false;
    {
        std::lock_guard<std::mutex> lk(g_uiQueueMx);
        while (!g_uiQueue.empty() && batch.size() < kMaxPerDrain) {
            batch.push_back(std::move(g_uiQueue.front()));
            g_uiQueue.pop();
        }
        hasMore = !g_uiQueue.empty();
    }
    for (auto& fn : batch) {
        try { fn(); } catch (...) {}
    }
    if (hasMore) StartAnimTimer();
}

mux::XamlRoot LibraryController::xamlRoot() const {
    if (m_root && m_root.IsLoaded()) return m_root.XamlRoot();
    if (auto btn = m_footerBtn.get(); btn && btn.IsLoaded()) return btn.XamlRoot();
    return nullptr;
}

void LibraryController::Initialize() {
    if (m_initialized) return;
    m_initialized = true;
    m_profile = ResolveActiveProfile();
    TasksRegisterLibrarySection();
    EaselsRegisterLibrarySection();

    std::string saved = GetSavedSection();
    m_section = Utf8ToWide(saved);
    auto names = SectionNames();
    if (std::find(names.begin(), names.end(), m_section) == names.end()) {
        m_section = names.empty() ? L"Downloads" : names.front();
    }
}

void LibraryController::Shutdown() {
    StopAnimTimer();
    if (m_searchTimer) { m_searchTimer.Stop(); m_searchTimer = nullptr; }
    if (m_recentDismissTimer) { m_recentDismissTimer.Stop(); m_recentDismissTimer = nullptr; }
    DestroyFooterHitWindow();
    DismissImmediate();
    TaskStore::FlushAll();
    EaselStore::Shared().Flush();
    if (auto btn = m_footerBtn.get()) {
        if (auto p = muxm::VisualTreeHelper::GetParent(btn).try_as<muxc::Panel>()) {
            uint32_t idx = 0;
            if (p.Children().IndexOf(btn, idx)) p.Children().RemoveAt(idx);
        }
        m_footerBtn = nullptr;
    }
}

void LibraryController::BuildUi() {
    if (m_root) return;

    m_root = muxc::Grid();
    m_root.Name(kDrawerName);
    m_root.HorizontalAlignment(mux::HorizontalAlignment::Left);
    m_root.VerticalAlignment(mux::VerticalAlignment::Stretch);
    m_root.Width(kDefaultExpandedWidth);
    muxm::RectangleGeometry clip;
    m_root.Clip(clip);
    muxc::Canvas::SetZIndex(m_root, 900);

    // Chrome background canvas (88px rail + 16px curved panel)
    m_chromeCanvas = muxc::Canvas();
    m_chromeCanvas.IsHitTestVisible(false);
    m_railBg = muxc::Border();
    m_panelBg = muxc::Border();
    m_curveOutsidePath = muxs::Path();
    m_curvePath = muxs::Path();
    m_chromeCanvas.Children().Append(m_railBg);
    m_chromeCanvas.Children().Append(m_panelBg);
    m_chromeCanvas.Children().Append(m_curveOutsidePath);
    m_chromeCanvas.Children().Append(m_curvePath);
    m_root.Children().Append(m_chromeCanvas);

    // Left 88px rail
    m_rail = muxc::Canvas();
    m_rail.Width(kRailWidth);
    m_rail.Background(MakeBrush(1, 0, 0, 0));
    m_rail.HorizontalAlignment(mux::HorizontalAlignment::Left);
    m_rail.VerticalAlignment(mux::VerticalAlignment::Stretch);

    m_sectionHighlight = muxc::Border();
    m_sectionHighlight.Width(76);
    m_sectionHighlight.Height(65);
    m_sectionHighlight.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    m_sectionHighlight.IsHitTestVisible(false);
    m_rail.Children().Append(m_sectionHighlight);

    m_backBtn = MakeUtilityButton(L"\uE72B", L"Back to tabs (Esc)", [this]() { Close(true); });
    m_rail.Children().Append(m_backBtn);
    m_root.Children().Append(m_rail);

    // Top content chrome (positioned absolutely on overlay canvas for exact macOS coordinates)
    muxc::Canvas topChrome;
    topChrome.Name(L"LibraryTopChrome");
    topChrome.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    topChrome.VerticalAlignment(mux::VerticalAlignment::Stretch);

    // Search field (36px high, r=11, magnifying glass icon)
    m_searchChrome = muxc::Border();
    m_searchChrome.Height(36);
    m_searchChrome.CornerRadius(mux::CornerRadius{11, 11, 11, 11});
    m_searchChrome.BorderThickness(mux::Thickness{1, 1, 1, 1});
    muxc::Grid searchGrid;
    muxc::ColumnDefinition sc0, sc1;
    sc0.Width(mux::GridLength{32, mux::GridUnitType::Pixel});
    sc1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    searchGrid.ColumnDefinitions().Append(sc0);
    searchGrid.ColumnDefinitions().Append(sc1);

    muxc::FontIcon mag;
    mag.Glyph(L"\uE721");
    mag.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    mag.FontSize(13);
    mag.Foreground(MakeBrush(SecondaryLabelColor()));
    mag.HorizontalAlignment(mux::HorizontalAlignment::Center);
    mag.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::Grid::SetColumn(mag, 0);
    searchGrid.Children().Append(mag);

    m_searchBox = muxc::TextBox();
    m_searchBox.BorderThickness(mux::Thickness{0, 0, 0, 0});
    m_searchBox.Background(MakeBrush(0, 0, 0, 0));
    m_searchBox.FontSize(13);
    m_searchBox.PlaceholderText(L"Search Downloads");
    m_searchBox.Padding(mux::Thickness{0, 7, 8, 6});
    m_searchBox.VerticalAlignment(mux::VerticalAlignment::Center);
    m_searchBox.TextChanged([this](auto&&, auto&&) {
        m_pendingSearchQuery = m_searchBox.Text().c_str();
        if (!m_searchTimer) {
            m_searchTimer = mux::DispatcherTimer();
            m_searchTimer.Interval(std::chrono::milliseconds(120));
            m_searchTimer.Tick([this](auto&&, auto&&) {
                m_searchTimer.Stop();
                if (m_searchQuery != m_pendingSearchQuery) {
                    m_searchQuery = m_pendingSearchQuery;
                    Reload();
                }
            });
        }
        m_searchTimer.Stop();
        m_searchTimer.Start();
    });
    muxc::Grid::SetColumn(m_searchBox, 1);
    searchGrid.Children().Append(m_searchBox);
    m_searchChrome.Child(searchGrid);

    m_filterBtn = MakeFilterChip(L"Filter downloads", {L"All files", L"Complete", L"In progress"}, 0,
                                 [this](int idx) { m_filterIndex = idx; Reload(); });
    m_refreshBtn = MakeUtilityButton(L"\uE72C", L"Refresh Library", [this]() {
        InvalidateDownloadsCache();
        if (m_section == L"Archived Tabs") {
            ChooseSection(L"Archived Tabs");
        } else {
            Reload();
        }
    });
    m_optionsBtn = MakeUtilityButton(L"\uE712", L"Library options", [this]() {
        ShowOptionsMenu(m_optionsBtn);
    });
    m_sectionActionBtn = MakeUtilityButton(L"\uE710", L"New", [this]() {
        if (auto p = ProviderForSection(m_section)) p->primaryAction(this);
    });
    m_sectionActionBtn.Visibility(mux::Visibility::Collapsed);

    // Content hosts
    m_listScroll = muxc::ScrollViewer();
    m_listScroll.VerticalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    m_listScroll.HorizontalScrollBarVisibility(muxc::ScrollBarVisibility::Disabled);
    m_listPanel = muxc::StackPanel();
    m_listPanel.Orientation(muxc::Orientation::Vertical);
    m_listPanel.Padding(mux::Thickness{0, 0, 0, 12});
    m_listScroll.Content(m_listPanel);
    m_listScroll.ViewChanged([this](auto&&, auto&&) {
        if (m_renderedFileRows >= m_rows.size() || m_appendingRows) return;
        double vo = m_listScroll.VerticalOffset();
        double maxVo = m_listScroll.ScrollableHeight();
        if (maxVo - vo < 320.0) {
            AppendMoreFileRows();
        }
    });

    m_mediaScroll = muxc::ScrollViewer();
    m_mediaScroll.VerticalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    m_mediaScroll.HorizontalScrollBarVisibility(muxc::ScrollBarVisibility::Disabled);
    m_mediaGrid = muxc::Grid();
    m_mediaScroll.Content(m_mediaGrid);
    m_mediaScroll.Visibility(mux::Visibility::Collapsed);
    m_mediaScroll.ViewChanged([this](auto&&, auto&&) {
        if (m_renderedMediaTiles >= m_files.size() || m_appendingMedia) return;
        double vo = m_mediaScroll.VerticalOffset();
        double maxVo = m_mediaScroll.ScrollableHeight();
        if (maxVo - vo < 320.0) {
            AppendMoreMediaTiles();
        }
    });

    m_customHost = muxc::Border();
    m_customHost.Visibility(mux::Visibility::Collapsed);

    m_emptyText = muxc::TextBlock();
    m_emptyText.FontSize(14);
    m_emptyText.TextAlignment(mux::TextAlignment::Center);
    m_emptyText.TextWrapping(mux::TextWrapping::Wrap);
    m_emptyText.IsHitTestVisible(false);

    // Layout canvas sits over chrome
    m_root.Children().Append(m_listScroll);
    m_root.Children().Append(m_mediaScroll);
    m_root.Children().Append(m_customHost);
    m_root.Children().Append(m_emptyText);
    m_root.Children().Append(m_searchChrome);
    m_root.Children().Append(m_filterBtn);
    m_root.Children().Append(m_refreshBtn);
    m_root.Children().Append(m_optionsBtn);
    m_root.Children().Append(m_sectionActionBtn);

    // Use top-left alignment for exact coordinate placement
    auto pinTopLeft = [](const mux::FrameworkElement& el) {
        el.HorizontalAlignment(mux::HorizontalAlignment::Left);
        el.VerticalAlignment(mux::VerticalAlignment::Top);
    };
    pinTopLeft(m_listScroll);
    pinTopLeft(m_mediaScroll);
    pinTopLeft(m_customHost);
    pinTopLeft(m_emptyText);
    pinTopLeft(m_searchChrome);
    pinTopLeft(m_filterBtn);
    pinTopLeft(m_refreshBtn);
    pinTopLeft(m_optionsBtn);
    pinTopLeft(m_sectionActionBtn);

    // Dust dissolve overlay
    m_dustCanvas = muxc::Canvas();
    m_dustCanvas.IsHitTestVisible(false);
    m_root.Children().Append(m_dustCanvas);

    // Right-click on blank surface swallows cleanly
    m_root.RightTapped([](auto&&, auto&& e) { e.Handled(true); });

    BuildCategories();
    UpdateChromeSurface();
}

void LibraryController::BuildCategories() {
    if (!m_rail) return;
    for (auto& kv : m_categoryBtns) {
        uint32_t idx = 0;
        if (m_rail.Children().IndexOf(kv.second, idx)) m_rail.Children().RemoveAt(idx);
    }
    m_categoryBtns.clear();

    auto names = SectionNames();
    if (std::find(names.begin(), names.end(), m_section) == names.end()) {
        m_section = L"Media";
    }
    for (const auto& name : names) {
        std::wstring glyph = L"\uE896";
        if (name == L"Media") glyph = L"\uE91B";
        else if (name == L"Downloads") glyph = L"\uE896";
        else if (name == L"Archived Tabs") glyph = L"\uE7B8";
        else if (auto p = ProviderForSection(name)) glyph = p->symbol();

        auto btn = MakeCategoryButton(name, glyph, name == m_section, [this, name]() {
            ChooseSection(name);
        });
        m_rail.Children().Append(btn);
        m_categoryBtns.emplace_back(name, btn);
    }
}

void LibraryController::MoveSectionHighlight(bool animated) {
    if (!m_sectionHighlight || m_categoryBtns.empty()) return;
    double h = m_root ? m_root.ActualHeight() : 800;
    if (h <= 0) h = 800;
    size_t count = m_categoryBtns.size();
    double startY = std::max(60.0, (h - static_cast<double>(count) * 78.0) / 2.0);
    double targetY = startY;
    for (size_t i = 0; i < count; ++i) {
        double by = startY + static_cast<double>(i) * 78.0;
        muxc::Canvas::SetLeft(m_categoryBtns[i].second, 6.0);
        muxc::Canvas::SetTop(m_categoryBtns[i].second, by);
        if (m_categoryBtns[i].first == m_section) targetY = by;
    }

    muxc::Canvas::SetLeft(m_sectionHighlight, 6.0);
    if (!animated || !m_highlightPlaced) {
        m_highlightCurrentY = m_highlightTargetY = targetY;
        m_highlightAnimating = false;
        m_highlightPlaced = true;
        muxc::Canvas::SetTop(m_sectionHighlight, targetY);
    } else if (std::fabs(targetY - m_highlightTargetY) > 0.5) {
        m_highlightStartY = m_highlightCurrentY;
        m_highlightTargetY = targetY;
        m_highlightAnimBeganMs = static_cast<double>(GetTickCount64());
        m_highlightAnimating = true;
        StartAnimTimer();
    }
}

void LibraryController::ChooseSection(const std::wstring& section) {
    SL::Log("SidebarLibrary: ChooseSection '%S' -> '%S'", m_section.c_str(), section.c_str());
    m_showHidden = false;
    m_section = section;
    SetSavedSection(WideToUtf8(section));

    for (auto& kv : m_categoryBtns) {
        bool active = (kv.first == m_section);
        kv.second.Tag(winrt::box_value(active));
        if (!active) kv.second.Background(MakeBrush(1, 0, 0, 0));
    }
    MoveSectionHighlight(true);

    m_searchQuery.clear();
    m_pendingSearchQuery.clear();
    if (m_searchTimer) m_searchTimer.Stop();
    if (m_searchBox) m_searchBox.Text(L"");
    m_filterIndex = 0;

    if (m_section == L"Archived Tabs") {
        std::vector<std::wstring> items = {L"All dates", L"Today", L"Past week", L"Past month"};
        UpdateFilterChipSelection(m_filterBtn, items, 0);
        uint64_t gen = ++m_archiveGen;
        std::string prof = m_profile;
        LoadArchiveAsync(prof, [this, gen, prof](std::vector<LibraryFile> recs) {
            ScheduleOnUi([this, gen, prof, recs = std::move(recs)]() {
                if (m_archiveGen != gen || m_profile != prof) return;
                m_archive = std::move(recs);
                Reload();
            });
        });
    } else if (m_section == L"Downloads") {
        UpdateFilterChipSelection(m_filterBtn, {L"All files", L"Complete", L"In progress"}, 0);
    }

    Reload();
}

void LibraryController::RefreshHeaderChrome() {
    auto provider = ProviderForSection(m_section);
    bool isCustom = (provider != nullptr);
    bool isMedia = (m_section == L"Media");
    bool isArchive = (m_section == L"Archived Tabs");

    // Clear previous custom header buttons when section changes
    if (m_customSection != m_section) {
        for (auto& hb : m_customHeaderBtns) {
            uint32_t idx = 0;
            if (m_root && m_root.Children().IndexOf(hb, idx)) m_root.Children().RemoveAt(idx);
        }
        m_customHeaderBtns.clear();
        m_customContent = nullptr;
        if (m_customHost) m_customHost.Child(nullptr);
        m_customSection = m_section;

        if (isCustom) {
            m_customContent = provider->makeContent(this);
            if (m_customHost) m_customHost.Child(m_customContent);
            auto btns = provider->headerButtons(m_customContent, this);
            for (auto& hb : btns) {
                hb.HorizontalAlignment(mux::HorizontalAlignment::Left);
                hb.VerticalAlignment(mux::VerticalAlignment::Top);
                if (m_root) m_root.Children().Append(hb);
                m_customHeaderBtns.push_back(hb);
            }
        }
    }

    if (isCustom) {
        std::wstring action = provider->primaryActionTitle();
        m_sectionActionBtn.Visibility(action.empty() ? mux::Visibility::Collapsed : mux::Visibility::Visible);
        if (!action.empty()) muxc::ToolTipService::SetToolTip(m_sectionActionBtn, winrt::box_value(action));
        m_refreshBtn.Visibility(mux::Visibility::Collapsed);
        m_optionsBtn.Visibility(mux::Visibility::Collapsed);
        m_filterBtn.Visibility(mux::Visibility::Collapsed);
        m_listScroll.Visibility(mux::Visibility::Collapsed);
        m_mediaScroll.Visibility(mux::Visibility::Collapsed);
        m_emptyText.Visibility(mux::Visibility::Collapsed);
        m_customHost.Visibility(mux::Visibility::Visible);
        m_searchBox.PlaceholderText(L"Search " + m_section);
    } else {
        m_sectionActionBtn.Visibility(mux::Visibility::Collapsed);
        m_customHost.Visibility(mux::Visibility::Collapsed);
        m_refreshBtn.Visibility(mux::Visibility::Visible);
        m_optionsBtn.Visibility(mux::Visibility::Visible);
        m_filterBtn.Visibility(isMedia ? mux::Visibility::Collapsed : mux::Visibility::Visible);
        m_listScroll.Visibility(isMedia ? mux::Visibility::Collapsed : mux::Visibility::Visible);
        m_mediaScroll.Visibility(isMedia ? mux::Visibility::Visible : mux::Visibility::Collapsed);
        m_searchBox.PlaceholderText(L"Search " + (m_showHidden ? (L"Hidden " + m_section) : m_section));
        if (isArchive) {
            std::vector<std::wstring> items = {L"All dates", L"Today", L"Past week", L"Past month"};
            UpdateFilterChipSelection(m_filterBtn, items, m_filterIndex);
        } else if (!isMedia) {
            std::vector<std::wstring> items = {L"All files", L"Complete", L"In progress"};
            UpdateFilterChipSelection(m_filterBtn, items, m_filterIndex);
        }
    }
}

void LibraryController::ReloadArchiveIfNeeded() {
    uint64_t gen = ++m_archiveGen;
    std::string prof = m_profile;
    LoadArchiveAsync(prof, [this, gen, prof](std::vector<LibraryFile> recs) {
        ScheduleOnUi([this, gen, prof, recs = std::move(recs)]() {
            if (m_archiveGen != gen || m_profile != prof) return;
            m_archive = std::move(recs);
            if (m_expanded && m_section == L"Archived Tabs") Reload();
        });
    });
}

std::string LibraryController::ResolveActiveProfile() {
    // Port of macOS ProfileIdentity.m / WindowContext.m: read the active space's
    // display name from Dia's SpaceSwitcherButton > TitleTextPresenter TextBlock
    // and map it via User Data/Local State (profile.info_cache) to the exact
    // Chromium profile directory ("Default", "Profile 1", "Profile 2", "Profile 3").
    if (auto presenter = FindNamedElement(L"TitleTextPresenter")) {
        std::vector<mux::DependencyObject> stack{presenter};
        int guard = 0;
        while (!stack.empty() && guard++ < 32) {
            auto cur = stack.back();
            stack.pop_back();
            if (auto tb = cur.try_as<muxc::TextBlock>()) {
                std::wstring txt = Trim(tb.Text().c_str());
                if (!txt.empty()) {
                    m_lastSpaceName = txt;
                    std::string mapped = DiaProfileDirForDisplayName(txt);
                    if (!mapped.empty()) return mapped;
                    break;
                }
            }
            int cnt = muxm::VisualTreeHelper::GetChildrenCount(cur);
            for (int i = 0; i < cnt; ++i) {
                stack.push_back(muxm::VisualTreeHelper::GetChild(cur, i));
            }
        }
    }
    return DiaActiveProfileName();
}

void LibraryController::Reload() {
    if (!m_root) return;
    std::string activeProf = ResolveActiveProfile();
    if (!activeProf.empty() && activeProf != m_profile) {
        SL::Log("SidebarLibrary: profile changed '%s' -> '%s' (space='%S')",
                m_profile.c_str(), activeProf.c_str(), m_lastSpaceName.c_str());
        m_profile = activeProf;
        m_archive.clear();
        if (m_section == L"Archived Tabs") ReloadArchiveIfNeeded();
    }

    RefreshHeaderChrome();

    if (auto provider = ProviderForSection(m_section)) {
        provider->reloadContent(m_customContent, m_searchQuery);
        Layout();
        return;
    }

    bool isMedia = (m_section == L"Media");
    bool isArchive = (m_section == L"Archived Tabs");
    auto hidden = HiddenIDs(m_profile, isArchive);

    if (isArchive) {
        double cutoff = 0.0;
        if (m_filterIndex == 1) cutoff = StartOfDayUnix(NowUnixSeconds(), 0);
        else if (m_filterIndex == 2) cutoff = StartOfDayUnix(NowUnixSeconds(), -7);
        else if (m_filterIndex == 3) cutoff = StartOfDayUnix(NowUnixSeconds(), -30);

        m_files.clear();
        for (const auto& f : m_archive) {
            if ((hidden.count(f.identifier) > 0) != m_showHidden) continue;
            if (cutoff > 0.0 && f.date < cutoff) continue;
            if (!m_searchQuery.empty() &&
                !ContainsCaseInsensitive(f.title, m_searchQuery) &&
                !ContainsCaseInsensitive(f.source, m_searchQuery)) continue;
            m_files.push_back(f);
        }
    } else {
        std::vector<LibraryFile> source;
        if (isMedia) {
            source = SharedMediaFiles(m_showHidden);
        } else if (m_showHidden) {
            for (const auto& f : AllDownloadFiles(m_profile)) {
                if (hidden.count(f.identifier) > 0) source.push_back(f);
            }
        } else {
            source = VisibleDownloadFiles(m_profile);
        }
        m_files = FilterFiles(source, m_searchQuery, m_filterIndex, isMedia);
    }

    if (isMedia) RebuildMediaGrid();
    else RebuildFileList();

    m_emptyText.Visibility(m_files.empty() ? mux::Visibility::Visible : mux::Visibility::Collapsed);
    if (m_files.empty()) {
        if (!m_searchQuery.empty()) m_emptyText.Text(L"No matching files");
        else if (m_showHidden) m_emptyText.Text(L"No hidden items. Hidden items stay on your PC.");
        else if (isArchive) m_emptyText.Text(L"No archived tabs in this profile.");
        else if (isMedia) m_emptyText.Text(L"Downloaded images and videos from all profiles appear here.");
        else m_emptyText.Text(L"Downloads from this profile appear here.");
    }

    Layout();
}

void LibraryController::HideWithOptionalDust(const std::vector<LibraryFile>& files,
                                             const std::vector<mux::FrameworkElement>& visuals) {
    if (files.empty() || m_dustAnimating) return;
    if (!PatchOn("sidebarLibraryDust") || visuals.empty() || !m_dustCanvas) {
        SetHidden(m_profile, files, true);
        Reload();
        return;
    }
    m_dustAnimating = true;
    std::string prof = m_profile;
    visuals.front().Opacity(0.15);
    SpawnDustDissolve(m_dustCanvas, visuals.front(), [this, prof, files]() {
        SetHidden(prof, files, true);
        m_dustAnimating = false;
        Reload();
    });
}

void LibraryController::RebuildFileList() {
    if (!m_listPanel) return;
    m_listPanel.Children().Clear();
    m_rows = BuildDateSections(m_files);
    m_renderedFileRows = 0;
    if (m_listScroll) m_listScroll.ChangeView(nullptr, 0.0, nullptr, true);
    AppendMoreFileRows();
}

void LibraryController::AppendMoreFileRows() {
    if (!m_listPanel || m_appendingRows || m_renderedFileRows >= m_rows.size()) return;
    m_appendingRows = true;
    const size_t batch = (m_renderedFileRows == 0) ? 40 : 30;
    const size_t end = std::min(m_rows.size(), m_renderedFileRows + batch);
    for (size_t i = m_renderedFileRows; i < end; ++i) {
        const auto& entry = m_rows[i];
        if (entry.isHeader) {
            m_listPanel.Children().Append(BuildDateHeaderRow(entry.headerText));
        } else {
            m_listPanel.Children().Append(BuildLibraryFileRow(this, entry.file,
                [this](const LibraryFile& f, const mux::FrameworkElement& row) {
                    if (m_showHidden) {
                        SetHidden(m_profile, {f}, false);
                        Reload();
                    } else {
                        HideWithOptionalDust({f}, {row});
                    }
                }));
        }
    }
    m_renderedFileRows = end;
    m_appendingRows = false;
}

void LibraryController::RebuildMediaGrid() {
    if (!m_mediaGrid) return;
    m_mediaGrid.Children().Clear();
    m_mediaGrid.ColumnDefinitions().Clear();
    m_mediaGrid.RowDefinitions().Clear();
    m_renderedMediaTiles = 0;

    double availW = std::max(120.0, m_expandedWidth - 116.0);
    m_mediaCols = availW < 280.0 ? 1 : 2;
    m_mediaSpacing = 12.0;
    m_mediaTileW = std::floor((availW - m_mediaSpacing * (m_mediaCols + 1)) / m_mediaCols);
    m_mediaTileH = 150.0;

    for (int c = 0; c < m_mediaCols; ++c) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{m_mediaTileW + m_mediaSpacing, mux::GridUnitType::Pixel});
        m_mediaGrid.ColumnDefinitions().Append(cd);
    }
    m_mediaGrid.Padding(mux::Thickness{m_mediaSpacing / 2.0, 8, m_mediaSpacing / 2.0, 12});
    if (m_mediaScroll) m_mediaScroll.ChangeView(nullptr, 0.0, nullptr, true);
    AppendMoreMediaTiles();
}

void LibraryController::AppendMoreMediaTiles() {
    if (!m_mediaGrid || m_appendingMedia || m_renderedMediaTiles >= m_files.size()) return;
    m_appendingMedia = true;
    const size_t batch = (m_renderedMediaTiles == 0) ? 16 : 12;
    const size_t end = std::min(m_files.size(), m_renderedMediaTiles + batch);
    const size_t neededRows = (end + static_cast<size_t>(m_mediaCols) - 1) / static_cast<size_t>(m_mediaCols);
    while (m_mediaGrid.RowDefinitions().Size() < neededRows) {
        muxc::RowDefinition rd;
        rd.Height(mux::GridLength{m_mediaTileH + m_mediaSpacing, mux::GridUnitType::Pixel});
        m_mediaGrid.RowDefinitions().Append(rd);
    }
    for (size_t i = m_renderedMediaTiles; i < end; ++i) {
        auto tile = BuildMediaTile(this, m_files[i], m_mediaTileW, m_mediaTileH);
        tile.Margin(mux::Thickness{m_mediaSpacing / 2.0, m_mediaSpacing / 2.0, m_mediaSpacing / 2.0, m_mediaSpacing / 2.0});
        muxc::Grid::SetColumn(tile, static_cast<int>(i % m_mediaCols));
        muxc::Grid::SetRow(tile, static_cast<int>(i / m_mediaCols));
        m_mediaGrid.Children().Append(tile);
    }
    m_renderedMediaTiles = end;
    m_appendingMedia = false;
}

void LibraryController::Layout() {
    if (!m_root) return;
    double width = m_expandedWidth;
    double height = m_root.ActualHeight();
    if (height <= 0) {
        if (auto p = m_mountParent.get()) height = p.ActualHeight();
        if (height <= 0) height = 800;
    }

    // Determine top offset from WindowDragHeader (44px on Windows Dia)
    double top = 44.0;
    if (auto hdr = FindNamedElement(L"WindowDragHeader")) {
        if (hdr.ActualHeight() >= 24.0 && hdr.ActualHeight() <= 80.0) {
            top = hdr.ActualHeight();
        }
    }

    m_root.Width(width);
    m_root.Height(height);
    double clipW = width;
    if (m_sidebarExpandedNatively) {
        if (auto sb = m_sidebarHost.get(); sb && sb.ActualWidth() >= 80.0 && sb.ActualWidth() < width - 1.0) {
            // Never let Library controls spill past the tinted sidebar edge onto ContentGroup!
            clipW = sb.ActualWidth();
        }
    }
    if (auto clip = m_root.Clip().try_as<muxm::RectangleGeometry>()) {
        clip.Rect({0, 0, static_cast<float>(std::max(1.0, clipW)), static_cast<float>(height)});
    }
    m_rail.Height(height);

    // Exact macOS Surface.m layout metrics
    double ctrlY = top + 14.0;
    double optionsX = width - 46.0;
    double refreshX = width - 82.0;

    m_optionsBtn.Margin(mux::Thickness{optionsX, top + 17.0, 0, 0});
    m_refreshBtn.Margin(mux::Thickness{refreshX, top + 17.0, 0, 0});
    m_sectionActionBtn.Margin(mux::Thickness{optionsX, top + 17.0, 0, 0});

    bool isCustom = (ProviderForSection(m_section) != nullptr);
    bool filtering = !isCustom && m_section != L"Media";
    double searchRight = width - 90.0;

    if (isCustom && !m_customHeaderBtns.empty()) {
        double right = (m_sectionActionBtn.Visibility() == mux::Visibility::Visible)
            ? (optionsX - 6.0) : (optionsX + 30.0);
        for (auto it = m_customHeaderBtns.rbegin(); it != m_customHeaderBtns.rend(); ++it) {
            double bw = (*it).Width();
            if (std::isnan(bw) || bw <= 0) bw = 30.0;
            double by = (bw > 60.0) ? ctrlY : (top + 17.0);
            (*it).Margin(mux::Thickness{right - bw, by, 0, 0});
            right -= bw + 6.0;
        }
        searchRight = right - 2.0;
    } else if (filtering) {
        m_filterBtn.Margin(mux::Thickness{width - 212.0, ctrlY, 0, 0});
        searchRight = width - 220.0;
    }

    double searchW = std::max(80.0, searchRight - 104.0);
    m_searchChrome.Width(searchW);
    m_searchChrome.Margin(mux::Thickness{104.0, ctrlY, 0, 0});

    double contentW = std::max(0.0, width - 104.0);
    double contentH = std::max(0.0, height - top - 74.0);
    m_listScroll.Width(contentW);
    m_listScroll.Height(contentH);
    m_listScroll.Margin(mux::Thickness{96.0, top + 66.0, 0, 0});
    m_mediaScroll.Width(contentW);
    m_mediaScroll.Height(contentH);
    m_mediaScroll.Margin(mux::Thickness{96.0, top + 66.0, 0, 0});
    m_customHost.Width(contentW);
    m_customHost.Height(contentH);
    m_customHost.Margin(mux::Thickness{96.0, top + 66.0, 0, 0});

    m_emptyText.Width(std::max(40.0, width - 130.0));
    m_emptyText.Margin(mux::Thickness{110.0, std::max(top + 80.0, height / 2.0 - 20.0), 0, 0});

    // Back button aligned to bottom-left of 88px rail
    muxc::Canvas::SetLeft(m_backBtn, 8.0);
    muxc::Canvas::SetTop(m_backBtn, std::max(0.0, height - 40.0));

    MoveSectionHighlight(false);
    UpdateChromeSurface();
}

namespace {

struct EnumNativeCtx {
    HWND parent = nullptr;
    std::vector<std::pair<HWND, std::wstring>> list;
};

BOOL CALLBACK EnumDiaChildProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumNativeCtx*>(lp);
    if (GetParent(hwnd) != ctx->parent) return TRUE;
    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, _countof(cls));
    ctx->list.emplace_back(hwnd, cls);
    return TRUE;
}

} // namespace

void LibraryController::CaptureNativeChildWindows() {
    RestoreNativeChildWindows();
    HWND main = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
    if (!main) return;
    m_nativeParentHwnd = main;

    EnumNativeCtx ctx{main, {}};
    EnumChildWindows(main, EnumDiaChildProc, reinterpret_cast<LPARAM>(&ctx));

    for (const auto& entry : ctx.list) {
        HWND ch = entry.first;
        const std::wstring& cls = entry.second;
        bool isCaptionSink = (cls == L"BoostBrowser.NativeCaptionInputWindow");
        bool isChrome = (cls == L"Chrome_WidgetWin_1" || cls == L"Intermediate D3D Window");
        bool isResizeSink = (cls == L"BoostBrowser.SidebarResizeInputSink");
        if (!isCaptionSink && !isChrome && !isResizeSink) continue;

        RECT wr{};
        GetWindowRect(ch, &wr);
        POINT tl{wr.left, wr.top}, br{wr.right, wr.bottom};
        ScreenToClient(main, &tl);
        ScreenToClient(main, &br);
        int w = br.x - tl.x;
        int h = br.y - tl.y;

        if (isCaptionSink || isResizeSink) {
            // Hide the vertical sidebar caption sink (leaving top 44px drag bar alone)
            // AND hide BoostBrowser.SidebarResizeInputSink while Library is open so dragging
            // inside Library never resizes Dia's underlying sidebar out from under us!
            if (isCaptionSink && (h <= 100 || tl.x > 20)) continue;
            SavedChildHwnd sc;
            sc.hwnd = ch;
            sc.origClientRect = {tl.x, tl.y, br.x, br.y};
            sc.wasVisible = IsWindowVisible(ch) != FALSE;
            sc.isSidebarSink = true;
            m_savedChildren.push_back(sc);
            if (sc.wasVisible) ShowWindow(ch, SW_HIDE);
            SL::Log("SidebarLibrary: hid %S hwnd=%p (%dx%d)", cls.c_str(), ch, w, h);
        } else {
            SavedChildHwnd sc;
            sc.hwnd = ch;
            sc.origClientRect = {tl.x, tl.y, br.x, br.y};
            sc.wasVisible = IsWindowVisible(ch) != FALSE;
            sc.isSidebarSink = false;
            m_savedChildren.push_back(sc);
            SL::Log("SidebarLibrary: captured child hwnd=%p cls=%S rect=(%ld,%ld %dx%d)",
                    ch, cls.c_str(), tl.x, tl.y, w, h);
        }
    }
}

void LibraryController::ShiftNativeChildWindows(double expansion) {
    if (m_savedChildren.empty() || !m_nativeParentHwnd) return;
    double scale = 1.0;
    if (auto xr = xamlRoot()) scale = xr.RasterizationScale();
    if (scale <= 0.1) scale = 1.0;
    int deltaPx = static_cast<int>(std::lround(std::max(0.0, (m_expandedWidth - m_originalSidebarWidth) * expansion * scale)));

    for (const auto& sc : m_savedChildren) {
        if (sc.isSidebarSink || !IsWindow(sc.hwnd)) continue;
        int x = sc.origClientRect.left + deltaPx;
        int y = sc.origClientRect.top;
        // Shrink width by deltaPx so Chromium's right edge stays flush inside the window
        // (matching native sidebar resize instead of clipping off the right side).
        int w = std::max(100, static_cast<int>(sc.origClientRect.right - sc.origClientRect.left) - deltaPx);
        int h = sc.origClientRect.bottom - sc.origClientRect.top;
        SetWindowPos(sc.hwnd, nullptr, x, y, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
}

void LibraryController::RestoreNativeChildWindows() {
    for (const auto& sc : m_savedChildren) {
        if (!IsWindow(sc.hwnd)) continue;
        if (sc.isSidebarSink) {
            if (sc.wasVisible) ShowWindow(sc.hwnd, SW_SHOWNOACTIVATE);
        } else {
            int x = sc.origClientRect.left;
            int y = sc.origClientRect.top;
            int w = sc.origClientRect.right - sc.origClientRect.left;
            int h = sc.origClientRect.bottom - sc.origClientRect.top;
            SetWindowPos(sc.hwnd, nullptr, x, y, w, h,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
    }
    m_savedChildren.clear();
    m_nativeParentHwnd = nullptr;
}

void LibraryController::CaptureSidebarHostForExpansion() {
    m_savedSidebarWidths.clear();
    m_savedSidebarCols.clear();
    m_pendingRestoreCol = nullptr;
    m_pendingRestoreTicks = 0;
    m_hasSavedPageMargin = false;
    m_hasSavedPageWidth = false;
    m_sidebarExpandedNatively = false;
    m_chromeUseTransparentBg = false;
    m_loggedExpandResult = false;

    auto sb = m_sidebarHost.get();
    auto mountParent = m_mountParent.get();
    if (!sb || !mountParent) return;

    // Log mountParent columns & direct children once so we always see exact layout geometry
    if (auto mpGrid = mountParent.try_as<muxc::Grid>()) {
        for (uint32_t i = 0; i < mpGrid.ColumnDefinitions().Size(); ++i) {
            auto cd = mpGrid.ColumnDefinitions().GetAt(i);
            SL::Log("SidebarLibrary: mpCol[%u] type=%d val=%.1f min=%.1f max=%.1f actual=%.1f",
                    i, static_cast<int>(cd.Width().GridUnitType), cd.Width().Value,
                    cd.MinWidth(), cd.MaxWidth(), cd.ActualWidth());
        }
        for (uint32_t i = 0; i < mpGrid.Children().Size(); ++i) {
            if (auto ch = mpGrid.Children().GetAt(i).try_as<mux::FrameworkElement>()) {
                if (ch.Name() == kDrawerName || ch.Name() == kFooterBtnName) continue;
                SL::Log("SidebarLibrary: mpChild[%u] name='%S' cls='%S' col=%d span=%d w=%.1f ml=%.1f",
                        i, ch.Name().c_str(), winrt::get_class_name(ch).c_str(),
                        muxc::Grid::GetColumn(ch), muxc::Grid::GetColumnSpan(ch),
                        ch.ActualWidth(), ch.Margin().Left);
            }
        }
    }

    // Walk up from SidebarBorder to mountParent, saving every sidebar-sized ancestor
    // + strong ColumnDefinition refs so we expand Dia's REAL sidebar identically to dragging.
    mux::DependencyObject cur = sb;
    int depth = 0;
    while (cur && depth < 12) {
        auto fe = cur.try_as<mux::FrameworkElement>();
        auto parent = muxm::VisualTreeHelper::GetParent(cur);
        if (fe) {
            double aw = fe.ActualWidth();
            SL::Log("SidebarLibrary: sbChain[%d] name='%S' cls='%S' w=%.1f (set=%.1f max=%.1f) col=%d",
                    depth, fe.Name().c_str(), winrt::get_class_name(fe).c_str(),
                    aw, fe.Width(), fe.MaxWidth(), muxc::Grid::GetColumn(fe));

            if (aw >= m_originalSidebarWidth - 4.0 && aw <= m_originalSidebarWidth + 4.0) {
                SavedWidthNode node;
                node.el = fe;
                node.origWidth = fe.Width();
                node.origMinWidth = fe.MinWidth();
                node.origMaxWidth = fe.MaxWidth();
                m_savedSidebarWidths.push_back(node);
            }
            if (auto pg = parent.try_as<muxc::Grid>(); pg && pg.ColumnDefinitions().Size() >= 2) {
                int col = muxc::Grid::GetColumn(fe);
                if (col >= 0 && static_cast<uint32_t>(col) < pg.ColumnDefinitions().Size()) {
                    auto cd = pg.ColumnDefinitions().GetAt(static_cast<uint32_t>(col));
                    SL::Log("SidebarLibrary: sbCol[%d] col=%d/%u type=%d val=%.1f min=%.1f max=%.1f actual=%.1f",
                            depth, col, pg.ColumnDefinitions().Size(),
                            static_cast<int>(cd.Width().GridUnitType), cd.Width().Value,
                            cd.MinWidth(), cd.MaxWidth(), cd.ActualWidth());
                    if (cd.Width().GridUnitType == mux::GridUnitType::Pixel &&
                        cd.Width().Value >= m_originalSidebarWidth - 10.0) {
                        m_savedSidebarCols.push_back({cd, cd.Width(), cd.MinWidth(), cd.MaxWidth()});
                        m_sidebarExpandedNatively = true;
                    }
                }
            }
        }
        if (parent == mountParent) break;
        cur = parent;
        ++depth;
    }

    // If Dia uses a non-column layout (or ContentGroup is in a sibling/Grid), save ContentGroup margin
    if (auto page = m_pageHost.get()) {
        m_savedPageHostMargin = page.Margin();
        m_pageOrigLeft = m_savedPageHostMargin.Left;
        m_hasSavedPageMargin = true;
        m_savedPageFeWidth = page.Width();
        m_pageOrigWidth = page.ActualWidth();
        m_hasSavedPageWidth = true;
        SL::Log("SidebarLibrary: pageHost name='%S' w=%.1f marginL=%.1f col=%d colSpan=%d",
                page.Name().c_str(), page.ActualWidth(), m_savedPageHostMargin.Left,
                muxc::Grid::GetColumn(page), muxc::Grid::GetColumnSpan(page));
    }

    // Fade Dia's native tabs & space switcher dots while Library occupies the sidebar.
    if (auto sc = FindNamedElement(L"SpacesScrollViewer")) {
        m_sidebarContentHost = sc;
        m_savedContentOpacity = sc.Opacity();
        m_savedContentHitTest = sc.IsHitTestVisible();
        m_hasSavedContentHost = true;
        sc.IsHitTestVisible(false);
    }
    if (auto fi = FindNamedElement(L"SpaceIndicatorsViewport")) {
        m_sidebarFooterHost = fi;
        m_savedFooterOpacity = fi.Opacity();
        m_savedFooterHitTest = fi.IsHitTestVisible();
        m_hasSavedFooterHost = true;
        fi.IsHitTestVisible(false);
    }
}

void LibraryController::ApplySidebarWidthExpansion(double e) {
    double curW = m_originalSidebarWidth + (m_expandedWidth - m_originalSidebarWidth) * e;
    double delta = std::max(0.0, curW - m_originalSidebarWidth);

    for (const auto& col : m_savedSidebarCols) {
        if (col.col) {
            if (!std::isnan(col.origMaxWidth) && std::isfinite(col.origMaxWidth) && col.origMaxWidth < curW) {
                col.col.MaxWidth(curW);
            }
            col.col.Width(mux::GridLength{curW, mux::GridUnitType::Pixel});
        }
    }
    // If we already have a real Pixel ColumnDefinition (mpCol[0]), let WinUI stretch
    // SidebarBorder & RootGrid automatically instead of overriding their Width directly
    // (which avoids triggering Dia's internal resize clamp/persistence).
    if (!m_sidebarExpandedNatively) {
        for (const auto& node : m_savedSidebarWidths) {
            if (auto fe = node.el.get()) {
                if (!std::isnan(node.origMaxWidth) && std::isfinite(node.origMaxWidth) && node.origMaxWidth < curW) {
                    fe.MaxWidth(curW);
                }
                fe.Width(curW);
            }
        }
    }
    // When Dia has a real Pixel Grid ColumnDefinition for the sidebar (mpCol[0]),
    // WinUI natively pushes ContentGroup and resizes both sidebar & page cleanly
    // in lockstep. Never double-apply ContentGroup.Margin.Left in that case!
    if (e >= 0.99 && !m_loggedExpandResult) {
        m_loggedExpandResult = true;
        double actualSbW = m_sidebarHost.get() ? m_sidebarHost.get().ActualWidth() : -1.0;
        double colActual = (!m_savedSidebarCols.empty() && m_savedSidebarCols[0].col)
            ? m_savedSidebarCols[0].col.ActualWidth() : -1.0;
        double colSet = (!m_savedSidebarCols.empty() && m_savedSidebarCols[0].col)
            ? m_savedSidebarCols[0].col.Width().Value : -1.0;
        auto page = m_pageHost.get();
        SL::Log("SidebarLibrary: expandResult e=1.0 target=%.1f colSet=%.1f colAct=%.1f sbAct=%.1f pageAct=%.1f pageML=%.1f native=%d",
                curW, colSet, colActual, actualSbW,
                page ? page.ActualWidth() : -1.0,
                page ? page.Margin().Left : -1.0,
                m_sidebarExpandedNatively ? 1 : 0);
    }

    if (!m_sidebarExpandedNatively && m_hasSavedPageMargin) {
        if (auto page = m_pageHost.get()) {
            auto m = m_savedPageHostMargin;
            m.Left = m_pageOrigLeft + delta;
            page.Margin(m);
        }
    }
    bool wantTransparent = m_sidebarExpandedNatively;
    if (wantTransparent != m_chromeUseTransparentBg) {
        m_chromeUseTransparentBg = wantTransparent;
        UpdateChromeSurface();
    }
    if (m_hasSavedContentHost) {
        if (auto sc = m_sidebarContentHost.get()) {
            sc.Opacity(std::max(0.0, 1.0 - e * 1.8));
        }
    }
    if (m_hasSavedFooterHost) {
        if (auto fi = m_sidebarFooterHost.get()) {
            fi.Opacity(std::max(0.0, 1.0 - e * 1.8));
        }
    }
}

void LibraryController::RestoreSidebarHostAfterExpansion() {
    m_pendingRestoreCol = nullptr;
    m_pendingRestoreTicks = 0;
    for (const auto& col : m_savedSidebarCols) {
        if (col.col) {
            col.col.MinWidth(col.origMinWidth);
            col.col.MaxWidth(col.origMaxWidth);
            col.col.Width(col.origWidth);
            if (!m_pendingRestoreCol) {
                m_pendingRestoreCol = col.col;
                m_pendingRestoreWidth = col.origWidth;
                m_pendingRestoreTicks = 4; // guard ~1s against Dia's async SizeChanged writing back 480px
            }
            SL::Log("SidebarLibrary: restored col width=%.1f (actual=%.1f)",
                    col.origWidth.Value, col.col.ActualWidth());
        }
    }
    m_savedSidebarCols.clear();
    for (const auto& node : m_savedSidebarWidths) {
        if (auto fe = node.el.get()) {
            fe.Width(node.origWidth);
            fe.MinWidth(node.origMinWidth);
            fe.MaxWidth(node.origMaxWidth);
        }
    }
    m_savedSidebarWidths.clear();
    if (m_hasSavedPageMargin) {
        if (auto page = m_pageHost.get()) page.Margin(m_savedPageHostMargin);
        m_hasSavedPageMargin = false;
    }
    if (m_hasSavedPageWidth) {
        if (auto page = m_pageHost.get()) page.Width(m_savedPageFeWidth);
        m_hasSavedPageWidth = false;
    }
    if (m_hasSavedContentHost) {
        if (auto sc = m_sidebarContentHost.get()) {
            sc.Opacity(m_savedContentOpacity);
            sc.IsHitTestVisible(m_savedContentHitTest);
        }
        m_hasSavedContentHost = false;
        m_sidebarContentHost = nullptr;
    }
    if (m_hasSavedFooterHost) {
        if (auto fi = m_sidebarFooterHost.get()) {
            fi.Opacity(m_savedFooterOpacity);
            fi.IsHitTestVisible(m_savedFooterHitTest);
        }
        m_hasSavedFooterHost = false;
        m_sidebarFooterHost = nullptr;
    }
    m_sidebarExpandedNatively = false;
    m_chromeUseTransparentBg = false;
    m_loggedExpandResult = false;
}

void LibraryController::ApplyExpansion(double e) {
    m_expansion = std::max(0.0, std::min(1.0, e));
    double curW = m_originalSidebarWidth + (m_expandedWidth - m_originalSidebarWidth) * m_expansion;
    if (m_root) {
        // Clip cleanly to the animated expanded width (never slide off-screen left or clip at 204!)
        m_root.Width(m_expandedWidth);
        m_root.RenderTransform(nullptr);
        m_root.Opacity(std::min(1.0, m_expansion * 1.5));
        if (auto clip = m_root.Clip().try_as<muxm::RectangleGeometry>()) {
            double h = m_root.ActualHeight() > 0 ? m_root.ActualHeight() : 800.0;
            clip.Rect({0, 0, static_cast<float>(std::max(1.0, curW)), static_cast<float>(h)});
        }
    }
    ApplySidebarWidthExpansion(m_expansion);
    ShiftNativeChildWindows(m_expansion);
}

void LibraryController::UpdateMountHosts() {
    auto sidebar = FindNamedElement(L"SidebarBorder");
    if (!sidebar) sidebar = FindNamedElement(L"SpacePagingRoot");
    auto page = FindNamedElement(L"ContentGroup");
    if (!page && !sidebar) {
        SL::Log("SidebarLibrary: UpdateMountHosts failed (no ContentGroup or SidebarBorder)");
        return;
    }

    auto parent = FindCommonAncestorPanel(page ? page : sidebar, sidebar);
    if (!parent) {
        SL::Log("SidebarLibrary: UpdateMountHosts failed (no common ancestor Panel)");
        return;
    }

    m_mountParent = parent;
    m_pageHost = page;
    m_sidebarHost = sidebar;

    double parentW = parent.ActualWidth();
    if (parentW <= 0) parentW = 1280;
    double preferred = kDefaultExpandedWidth;
    if (auto p = ProviderForSection(m_section)) preferred = p->preferredLibraryWidth();
    double pageMin = preferred > 510.0 ? 200.0 : 320.0;
    m_originalSidebarWidth = (sidebar && sidebar.ActualWidth() >= 80.0) ? sidebar.ActualWidth() : 0.0;
    m_expandedWidth = std::max(m_originalSidebarWidth, std::min(preferred, parentW - pageMin));

    SL::Log("SidebarLibrary: mounting in parent=%S (%.0fx%.0f) sidebar=%.0f page=%s expanded=%.0f",
            parent.Name().c_str(), parentW, parent.ActualHeight(),
            m_originalSidebarWidth, page ? "yes" : "no", m_expandedWidth);

    if (page) {
        m_savedPageTransform = page.RenderTransform();
        m_savedPageOpacity = page.Opacity();
    }

    CaptureSidebarHostForExpansion();

    // ALWAYS mount in mountParent (full-window panel) at ZIndex=900, LEFT-aligned,
    // so NOTHING inside SidebarBorder (204px) can clip Library or swallow rail clicks!
    if (m_root && muxm::VisualTreeHelper::GetParent(m_root) != parent) {
        if (auto oldP = muxm::VisualTreeHelper::GetParent(m_root).try_as<muxc::Panel>()) {
            uint32_t idx = 0;
            if (oldP.Children().IndexOf(m_root, idx)) oldP.Children().RemoveAt(idx);
        }
        if (auto pg = parent.try_as<muxc::Grid>()) {
            int rows = static_cast<int>(pg.RowDefinitions().Size());
            int cols = static_cast<int>(pg.ColumnDefinitions().Size());
            muxc::Grid::SetRow(m_root, 0);
            muxc::Grid::SetColumn(m_root, 0);
            muxc::Grid::SetRowSpan(m_root, std::max(1, rows));
            muxc::Grid::SetColumnSpan(m_root, std::max(1, cols));
        }
        muxc::Canvas::SetZIndex(m_root, 900);
        parent.Children().Append(m_root);
    }
}

void LibraryController::UnmountHosts() {
    StopAnimTimer();
    RestoreNativeChildWindows();
    RestoreSidebarHostAfterExpansion();
    if (auto page = m_pageHost.get()) {
        page.RenderTransform(m_savedPageTransform);
        page.Opacity(m_savedPageOpacity);
    }
    if (m_root) {
        if (auto p = muxm::VisualTreeHelper::GetParent(m_root).try_as<muxc::Panel>()) {
            uint32_t idx = 0;
            if (p.Children().IndexOf(m_root, idx)) p.Children().RemoveAt(idx);
        }
    }
    m_expanded = false;
    m_closing = false;
    m_animating = false;
    m_expansion = 0.0;
    m_pageHost = nullptr;
    m_sidebarHost = nullptr;
    m_mountParent = nullptr;
    if (auto btn = m_footerBtn.get()) {
        btn.Visibility(PatchOn("sidebarLibrary") ? mux::Visibility::Visible : mux::Visibility::Collapsed);
    }
    SyncFooterHitWindow();
}

void LibraryController::Show(bool animated) {
    try {
        if (!PatchOn("sidebarLibrary")) {
            SL::Log("SidebarLibrary: Show ignored (patch off)");
            return;
        }
        DismissRecentPreview();
        if (!m_root) {
            SL::Log("SidebarLibrary: building UI");
            BuildUi();
        }
        if (m_expanded && !m_closing) return;

        m_profile = ResolveActiveProfile();
        BuildCategories();
        UpdateMountHosts();
        if (!m_mountParent.get()) {
            SL::Log("SidebarLibrary: Show aborted (no mount parent)");
            return;
        }

        m_expanded = true;
        m_closing = false;
        m_footerHovered = false;
        if (auto btn = m_footerBtn.get()) btn.Visibility(mux::Visibility::Collapsed);
        SyncFooterHitWindow();
        CaptureNativeChildWindows();

        Reload();
        Layout();

        if (m_section == L"Archived Tabs") {
            ReloadArchiveIfNeeded();
        }

        if (animated) {
            m_animStart = m_expansion;
            m_animTarget = 1.0;
            m_animDurationMs = std::max(140.0, 260.0 * std::fabs(1.0 - m_animStart));
            m_animBeganMs = static_cast<double>(GetTickCount64());
            m_animating = true;
            ApplyExpansion(m_expansion);
            StartAnimTimer();
        } else {
            m_animating = false;
            ApplyExpansion(1.0);
        }
        SL::Log("SidebarLibrary: Show complete (section=%S profile=%s)", m_section.c_str(), m_profile.c_str());
    } catch (winrt::hresult_error const& e) {
        SL::Log("SidebarLibrary: Show hresult_error 0x%08X: %S", static_cast<unsigned>(e.code()), e.message().c_str());
    } catch (...) {
        SL::Log("SidebarLibrary: Show unknown exception");
    }
}

void LibraryController::Close(bool animated) {
    if (!m_expanded) return;
    SL::Log("SidebarLibrary: Close(animated=%d) origW=%.1f", animated ? 1 : 0, m_originalSidebarWidth);
    m_closing = true;
    if (!animated) {
        UnmountHosts();
        return;
    }
    m_animStart = m_expansion;
    m_animTarget = 0.0;
    m_animDurationMs = std::max(140.0, 220.0 * std::fabs(m_animStart));
    m_animBeganMs = static_cast<double>(GetTickCount64());
    m_animating = true;
    StartAnimTimer();
}

void LibraryController::DismissImmediate() {
    DismissRecentPreview();
    UnmountHosts();
}

void LibraryController::Toggle() {
    double now = static_cast<double>(GetTickCount64());
    if (now - m_lastToggleMs < 250.0) return; // debounce Win32 + XAML dual delivery
    m_lastToggleMs = now;
    SL::Log("SidebarLibrary: Toggle called (expanded=%d closing=%d)", m_expanded ? 1 : 0, m_closing ? 1 : 0);
    if (!PatchOn("sidebarLibrary")) return;
    if (m_expanded && !m_closing) Close(true);
    else Show(true);
}

void LibraryController::RefreshChromeAndTheme() {
    if (!m_root) return;
    BuildCategories();
    UpdateChromeSurface();
    if (m_expanded) Layout();
}

void LibraryController::EnsureFooterButton() {
    bool on = PatchOn("sidebarLibrary");
    if (auto existing = m_footerBtn.get()) {
        if (existing.IsLoaded()) {
            // O(1) fast path: toggle visibility based on sidebar open state & drawer state.
            bool sidebarVisible = true;
            if (auto sb = m_sidebarHost.get()) {
                sidebarVisible = (sb.Visibility() == mux::Visibility::Visible && sb.ActualWidth() >= 80.0);
            }
            auto want = (on && !m_expanded && sidebarVisible) ? mux::Visibility::Visible : mux::Visibility::Collapsed;
            if (existing.Visibility() != want) existing.Visibility(want);
            return;
        }
        m_footerBtn = nullptr;
    }
    if (!on) return;

    // Mount OUTSIDE SpacePagingRoot / SpacesScrollViewer / SpaceSwitcherHost!
    // Those transparent controls sit across the bottom of the sidebar and swallow all
    // pointer clicks. Attaching to the window's common ancestor Panel (above both
    // SidebarBorder and ContentGroup) guarantees unobstructed click hit-testing.
    auto sidebar = FindNamedElement(L"SidebarBorder");
    auto page = FindNamedElement(L"ContentGroup");
    if (!sidebar) return;

    muxc::Panel panel = FindCommonAncestorPanel(page ? page : sidebar, sidebar);
    if (!panel) {
        panel = muxm::VisualTreeHelper::GetParent(sidebar).try_as<muxc::Panel>();
    }
    if (!panel) return;
    m_sidebarHost = sidebar;

    // Check if already appended (O(children) only once on attach, never on tick)
    for (uint32_t i = 0; i < panel.Children().Size(); ++i) {
        if (auto b = panel.Children().GetAt(i).try_as<muxc::Button>()) {
            if (b.Name() == kFooterBtnName) {
                m_footerBtn = b;
                return;
            }
        }
    }

    muxc::Button btn = MakeUtilityButton(L"\uE8F1", L"Sidebar Library (Ctrl+Shift+L)", [this]() {
        SL::Log("SidebarLibrary: footer button clicked");
        DismissRecentPreview();
        Toggle();
    });
    btn.Name(kFooterBtnName);
    btn.Background(MakeBrush(1, 0, 0, 0));
    btn.IsHitTestVisible(true);
    btn.HorizontalAlignment(mux::HorizontalAlignment::Left);
    btn.VerticalAlignment(mux::VerticalAlignment::Bottom);
    btn.Margin(mux::Thickness{8, 0, 0, 8});
    if (auto pg = panel.try_as<muxc::Grid>()) {
        int rows = static_cast<int>(pg.RowDefinitions().Size());
        int cols = static_cast<int>(pg.ColumnDefinitions().Size());
        muxc::Grid::SetRow(btn, 0);
        muxc::Grid::SetColumn(btn, 0);
        muxc::Grid::SetRowSpan(btn, std::max(1, rows));
        muxc::Grid::SetColumnSpan(btn, std::max(1, cols));
    }
    muxc::Canvas::SetZIndex(btn, 1000);

    auto weakBtn = winrt::make_weak(btn);
    btn.PointerEntered([this, weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) {
            b.Background(MakeBrush(LabelColor(18)));
            ShowRecentPreview(b);
        }
    });
    btn.PointerExited([weakBtn](auto&&, auto&&) {
        if (auto b = weakBtn.get()) b.Background(MakeBrush(1, 0, 0, 0));
    });

    panel.Children().Append(btn);
    m_footerBtn = btn;
    SL::Log("SidebarLibrary: footer button attached ABOVE sidebar in %S (%.0fx%.0f)",
            panel.Name().c_str(), panel.ActualWidth(), panel.ActualHeight());
    SyncFooterHitWindow();
}

namespace {

constexpr wchar_t kFooterHitClass[] = L"DiaTweaksSidebarLibraryHitTarget";

LRESULT CALLBACK FooterHitWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctrl = reinterpret_cast<LibraryController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_MOUSEMOVE:
            if (ctrl) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                ctrl->OnFooterHoverChanged(true);
            }
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return 0;
        case WM_MOUSELEAVE:
            if (ctrl) ctrl->OnFooterHoverChanged(false);
            return 0;
        case WM_LBUTTONDOWN:
            SetCapture(hwnd);
            return 0;
        case WM_LBUTTONUP: {
            bool hadCapture = (GetCapture() == hwnd);
            if (hadCapture) ReleaseCapture();
            POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            RECT rc{};
            GetClientRect(hwnd, &rc);
            if (hadCapture && PtInRect(&rc, pt) && ctrl) {
                ctrl->OnFooterClicked();
            }
            return 0;
        }
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

void LibraryController::OnFooterHoverChanged(bool hovered) {
    if (hovered == m_footerHovered) return;
    m_footerHovered = hovered;
    if (auto btn = m_footerBtn.get()) {
        btn.Background(hovered ? MakeBrush(LabelColor(18)) : MakeBrush(1, 0, 0, 0));
        if (hovered && !m_expanded) {
            CancelRecentDismiss();
            ShowRecentPreview(btn);
        } else if (!hovered) {
            ScheduleRecentDismiss();
        }
    }
}

void LibraryController::OnFooterClicked() {
    SL::Log("SidebarLibrary: 0ms layered hit-target clicked");
    DismissRecentPreview();
    OnFooterHoverChanged(false);
    Toggle();
}

void LibraryController::DestroyFooterHitWindow() {
    if (m_footerHitHwnd && IsWindow(m_footerHitHwnd)) {
        DestroyWindow(m_footerHitHwnd);
    }
    m_footerHitHwnd = nullptr;
    m_footerHitParent = nullptr;
    m_cachedFooterClientRect = {};
}

void LibraryController::SyncFooterHitWindow() {
    auto btn = m_footerBtn.get();
    bool shouldShow = PatchOn("sidebarLibrary") && !m_expanded && btn && btn.IsLoaded() &&
                      btn.Visibility() == mux::Visibility::Visible;
    HWND main = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
    if (!shouldShow || !main) {
        if (m_footerHitHwnd && IsWindow(m_footerHitHwnd) && IsWindowVisible(m_footerHitHwnd)) {
            ShowWindow(m_footerHitHwnd, SW_HIDE);
        }
        return;
    }

    // Compute exact client-coordinate rect of the WinUI button once layout is valid.
    double scale = 1.0;
    try {
        if (btn.XamlRoot()) scale = btn.XamlRoot().RasterizationScale();
    } catch (...) {}
    if (scale <= 0.1) scale = 1.0;

    RECT clientRc{};
    GetClientRect(main, &clientRc);
    if (clientRc.bottom < 120) return;

    int x = static_cast<int>(std::lround(8.0 * scale));
    int bw = static_cast<int>(std::lround((btn.ActualWidth() > 10 ? btn.ActualWidth() : 30.0) * scale));
    int bh = static_cast<int>(std::lround((btn.ActualHeight() > 10 ? btn.ActualHeight() : 30.0) * scale));
    int y = clientRc.bottom - static_cast<int>(std::lround(8.0 * scale)) - bh;
    try {
        auto pt = btn.TransformToVisual(nullptr).TransformPoint({0, 0});
        // Trust XAML TransformToVisual once the button is actually laid out in the bottom half.
        if (pt.Y > 80.0) {
            x = static_cast<int>(std::lround(pt.X * scale));
            y = static_cast<int>(std::lround(pt.Y * scale));
        }
    } catch (...) {}
    RECT want{x, y, x + bw, y + bh};

    if (!m_footerHitHwnd || !IsWindow(m_footerHitHwnd) || m_footerHitParent != main) {
        DestroyFooterHitWindow();
        static bool s_reg = false;
        if (!s_reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = FooterHitWndProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = kFooterHitClass;
            wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
            wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
            RegisterClassW(&wc);
            s_reg = true;
        }
        // Layered child window with alpha=1 sits ABOVE BoostBrowser.NativeCaptionInputWindow
        // so Win32 delivers clicks/hover instantaneously in 0ms with zero polling latency.
        m_footerHitHwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOOLWINDOW,
            kFooterHitClass, L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            want.left, want.top, want.right - want.left, want.bottom - want.top,
            main, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (m_footerHitHwnd) {
            SetWindowLongPtrW(m_footerHitHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
            SetLayeredWindowAttributes(m_footerHitHwnd, 0, 1, LWA_ALPHA);
            SetWindowPos(m_footerHitHwnd, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            m_footerHitParent = main;
            m_cachedFooterClientRect = want;
            SL::Log("SidebarLibrary: 0ms hit-target created at (%ld,%ld %ldx%ld) scale=%.2f",
                    want.left, want.top, want.right - want.left, want.bottom - want.top, scale);
        }
        return;
    }

    if (memcmp(&want, &m_cachedFooterClientRect, sizeof(RECT)) != 0 || !IsWindowVisible(m_footerHitHwnd)) {
        m_cachedFooterClientRect = want;
        SetWindowPos(m_footerHitHwnd, HWND_TOP, want.left, want.top,
                     want.right - want.left, want.bottom - want.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

void LibraryController::StartAnimTimer() {
    if (!m_animTimer) {
        m_animTimer = mux::DispatcherTimer();
        m_animTimer.Interval(std::chrono::milliseconds(16)); // ~60 FPS only while animating
        m_animTimer.Tick([this](auto&&, auto&&) { StepAnimations(); });
    }
    if (!m_animTimer.IsEnabled()) m_animTimer.Start();
}

void LibraryController::StopAnimTimer() {
    if (m_animTimer && m_animTimer.IsEnabled()) m_animTimer.Stop();
}

void LibraryController::StepAnimations() {
    DrainUiQueue();
    double nowMs = static_cast<double>(GetTickCount64());

    if (m_animating) {
        double p = std::min(1.0, std::max(0.0, (nowMs - m_animBeganMs) / m_animDurationMs));
        double e = EaseSmoothStep(p);
        ApplyExpansion(m_animStart + (m_animTarget - m_animStart) * e);
        if (p >= 1.0) {
            m_animating = false;
            if (m_closing) UnmountHosts();
            else Layout();
        }
    }

    if (m_highlightAnimating && m_sectionHighlight) {
        double p = std::min(1.0, std::max(0.0, (nowMs - m_highlightAnimBeganMs) / 200.0));
        double e = EaseSmoothStep(p);
        m_highlightCurrentY = m_highlightStartY + (m_highlightTargetY - m_highlightStartY) * e;
        muxc::Canvas::SetTop(m_sectionHighlight, m_highlightCurrentY);
        if (p >= 1.0) m_highlightAnimating = false;
    }

    bool hasQueued = false;
    {
        std::lock_guard<std::mutex> lk(g_uiQueueMx);
        hasQueued = !g_uiQueue.empty();
    }
    if (!m_animating && !m_highlightAnimating && !hasQueued) {
        StopAnimTimer();
    }
}

void LibraryController::PollShortcuts() {
    static bool s_wasCtrlShiftL = false;
    static bool s_wasEsc = false;

    HWND fg = GetForegroundWindow();
    HWND main = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
    bool focused = (!main || fg == main);

    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool lKey = (GetAsyncKeyState('L') & 0x8000) != 0;
    bool combo = focused && ctrl && shift && lKey;
    if (combo && !s_wasCtrlShiftL) {
        SL::Log("SidebarLibrary: Ctrl+Shift+L pressed");
        Toggle();
    }
    s_wasCtrlShiftL = combo;

    bool esc = focused && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (esc && !s_wasEsc && m_expanded && !EaselEditorIsOpen()) {
        Close(true);
    }
    s_wasEsc = esc;
}

void LibraryController::OnPatchApplied(const char* key, bool on) {
    if (!key) return;
    if (strcmp(key, "sidebarLibrary") == 0) {
        if (!on) DismissImmediate();
        EnsureFooterButton();
    } else if (strcmp(key, "tasks") == 0 || strcmp(key, "easels") == 0) {
        NotifySectionsChanged();
    } else if (strcmp(key, "sidebarLibraryRecent") == 0 && !on) {
        DismissRecentPreview();
    }
}

void LibraryController::Tick() {
    DrainUiQueue();
    double nowMs = static_cast<double>(GetTickCount64());

    if (m_animating || m_highlightAnimating) {
        StepAnimations();
    }

    // Periodic footer anchor + theme check (O(1) fast path in steady state, NO blind data polling!)
    if (nowMs - m_lastThemeCheckMs > 250.0) {
        m_lastThemeCheckMs = nowMs;
        EnsureFooterButton();
        SyncFooterHitWindow();
        if (!m_expanded && m_pendingRestoreTicks > 0 && m_pendingRestoreCol) {
            --m_pendingRestoreTicks;
            double curVal = m_pendingRestoreCol.Width().Value;
            double wantVal = m_pendingRestoreWidth.Value;
            if (std::fabs(curVal - wantVal) > 1.0) {
                SL::Log("SidebarLibrary: post-close restore guard %.1f -> %.1f", curVal, wantVal);
                m_pendingRestoreCol.Width(m_pendingRestoreWidth);
            }
            if (m_pendingRestoreTicks == 0) m_pendingRestoreCol = nullptr;
        }
        if (m_expanded) {
            // Keep Dia's sidebar caption sink hidden if Dia re-showed it after layout (O(1))
            for (const auto& sc : m_savedChildren) {
                if (sc.isSidebarSink && IsWindow(sc.hwnd) && IsWindowVisible(sc.hwnd)) {
                    ShowWindow(sc.hwnd, SW_HIDE);
                }
            }
            // Keep sidebar width and Library content strictly locked in Library mode (O(1)):
            // Because BoostBrowser.SidebarResizeInputSink is hidden while Library is open,
            // any drift on mpCol[0] came from Dia's own layout/space-switch; snap it right back.
            if (!m_animating && !m_closing) {
                if (!m_savedSidebarCols.empty() && m_savedSidebarCols[0].col) {
                    double colVal = m_savedSidebarCols[0].col.Width().Value;
                    if (std::fabs(colVal - m_expandedWidth) > 2.0) {
                        ApplySidebarWidthExpansion(1.0);
                    }
                }
                if (auto sb = m_sidebarHost.get()) {
                    double sbW = sb.ActualWidth();
                    if (sbW >= 80.0 && std::fabs(sbW - m_lastSbActualW) > 1.0) {
                        m_lastSbActualW = sbW;
                        Layout();
                    }
                }
                // Live space-switch profile detection (O(1) XAML TextBlock check; reloads only on actual switch)
                std::string curProf = ResolveActiveProfile();
                if (!curProf.empty() && curProf != m_profile) {
                    SL::Log("SidebarLibrary: live space switch '%s' -> '%s' (space='%S')",
                            m_profile.c_str(), curProf.c_str(), m_lastSpaceName.c_str());
                    m_profile = curProf;
                    m_archive.clear();
                    Reload();
                    if (m_section == L"Archived Tabs") ReloadArchiveIfNeeded();
                }
            }
            bool light = IsLightTheme();
            wui::Color acc = AccentColor(m_root);
            bool themeChanged = (!m_hasAccent || light != m_lastLight || acc.R != m_lastAccent.R || acc.G != m_lastAccent.G || acc.B != m_lastAccent.B);
            double curH = m_mountParent.get() ? m_mountParent.get().ActualHeight() : 0.0;
            bool sizeChanged = (curH > 0.0 && std::fabs(curH - m_lastHostH) > 0.5);
            if (themeChanged) {
                bool lightFlipped = (m_hasAccent && light != m_lastLight);
                m_hasAccent = true;
                m_lastLight = light;
                m_lastAccent = acc;
                UpdateChromeSurface();
                if (lightFlipped) BuildCategories();
                MoveSectionHighlight(false);
                Layout();
                m_lastHostH = curH;
            } else if (sizeChanged) {
                Layout();
                m_lastHostH = curH;
            }
        }
    }

    if (PatchOn("sidebarLibrary")) {
        PollShortcuts();
    } else {
        DestroyFooterHitWindow();
        if (m_expanded) DismissImmediate();
    }
}

} // namespace SL

// ---- DiaTweaks Local Tweak DLL exports ----
extern "C" {

__declspec(dllexport) int DiaTweak_GetAbiVersion(void) {
    return DIATWEAK_ABI_VERSION;
}

__declspec(dllexport) bool DiaTweak_Init(const DiaTweakHost* host, const DiaTweakDef** outDefs, int* outCount) {
    if (!host || host->abiVersion != DIATWEAK_ABI_VERSION) return false;
    SL::SetHost(host);
    SL::LibraryController::Shared().Initialize();
    if (outDefs) *outDefs = SL::kPatches;
    if (outCount) *outCount = static_cast<int>(sizeof(SL::kPatches) / sizeof(SL::kPatches[0]));
    SL::Log("SidebarLibrary: initialized modular Windows port (%d patches)", static_cast<int>(sizeof(SL::kPatches) / sizeof(SL::kPatches[0])));
    return true;
}

__declspec(dllexport) void DiaTweak_Tick(void) {
    try {
        SL::LibraryController::Shared().Tick();
    } catch (...) {}
}

__declspec(dllexport) void DiaTweak_Apply(const char* key, bool on, const wchar_t*) {
    try {
        SL::LibraryController::Shared().OnPatchApplied(key, on);
    } catch (...) {}
}

__declspec(dllexport) void DiaTweak_Shutdown(void) {
    try {
        SL::LibraryController::Shared().Shutdown();
    } catch (...) {}
}

} // extern "C"
