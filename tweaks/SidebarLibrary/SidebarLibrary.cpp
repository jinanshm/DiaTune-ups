// SidebarLibrary.cpp - Windows port of macOS Sidebar Library (88px rail + curved content surface).

#include "local_sdk.h"
#include "Tasks.h"
#include "Easels.h"

#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.h>

namespace mux = winrt::Microsoft::UI::Xaml;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;
namespace muxi = winrt::Microsoft::UI::Xaml::Input;
namespace muxm = winrt::Microsoft::UI::Xaml::Media;
namespace muxmi = winrt::Microsoft::UI::Xaml::Media::Imaging;

namespace {

DiaTweakHost g_hostStorage{};
const DiaTweakHost* g_host = nullptr;

const DiaTweakDef kPatches[] = {
    {
        "sidebarLibrary",
        "Sidebar Library",
        "Keep Tasks, Easels, Media, Downloads, and Archive in a sidebar Library drawer (Ctrl+Shift+L).",
        "Sidebar & Tab Bar",
        "\xEE\xA3\xB1",  // U+E8F1 Library icon
        false,
        86,
        nullptr,
        nullptr,
        nullptr,
        0
    },
    {
        "sidebarLibraryRecent",
        "Library recent strip",
        "Show recently opened Easels and active Tasks at the top of Sidebar Library.",
        "Sidebar & Tab Bar",
        "\xEE\xA0\x9C",
        true,
        87,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    },
    {
        "sidebarLibraryDust",
        "Library dust texture",
        "Add subtle tactile surface polish to the Sidebar Library drawer.",
        "Sidebar & Tab Bar",
        "\xEE\x9E\x90",
        true,
        88,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    },
    {
        "easels",
        "Easels",
        "Keep local visual boards with shapes, text, and drawings in your Library.",
        "Sidebar & Tab Bar",
        "\xEE\x9C\x8F",
        true,
        89,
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
        "\xEE\x9C\xBA",
        true,
        90,
        "sidebarLibrary",
        nullptr,
        nullptr,
        0
    }
};

constexpr wchar_t kLibButtonName[] = L"DiaTweaksLibraryButton";
constexpr wchar_t kLibDrawerName[] = L"DiaTweaksSidebarLibrary";

std::wstring g_activeSection = L"easels";
std::wstring g_searchQuery;
int g_taskFilter = 1;      // 0=All, 1=Incomplete, 2=Completed, 3=Deleted
int g_downloadFilter = 0;  // 0=All files, 1=Complete, 2=In progress
int g_archiveFilter = 0;   // 0=All dates, 1=Today, 2=Past week, 3=Past month
bool g_easelTrash = false;
bool g_drawerOpen = false;
bool g_isLightTheme = false;

winrt::weak_ref<muxc::Border> g_drawerRef;
winrt::weak_ref<muxc::Grid> g_contentHostRef;
winrt::weak_ref<muxc::StackPanel> g_railStackRef;
winrt::weak_ref<muxc::StackPanel> g_headerActionsRef;
winrt::weak_ref<muxc::TextBox> g_searchBoxRef;
winrt::weak_ref<mux::FrameworkElement> g_hostRootRef;
winrt::weak_ref<muxc::Button> g_libBtnRef;
winrt::weak_ref<mux::FrameworkElement> g_tabListHookedRef;
bool g_easelOpen = false;

// Saved sidebar column state so closing restores the exact native width (matching macOS HostFrames.m)
winrt::weak_ref<muxc::Grid> g_stretchedGridRef;
int g_stretchedColIndex = -1;
mux::GridLength g_origColWidth{};
bool g_hasOrigColWidth = false;

muxm::SolidColorBrush Brush(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return muxm::SolidColorBrush(winrt::Windows::UI::Color{a, r, g, b});
}

muxm::SolidColorBrush FgPrimary() {
    return g_isLightTheme ? Brush(255, 20, 24, 31) : Brush(255, 255, 255, 255);
}

muxm::SolidColorBrush FgSecondary() {
    return g_isLightTheme ? Brush(255, 58, 67, 82) : Brush(255, 190, 196, 206);
}

muxm::SolidColorBrush OverlayTint(uint8_t alpha) {
    return g_isLightTheme ? Brush(alpha, 0, 0, 0) : Brush(alpha, 255, 255, 255);
}

muxm::Brush SampleSidebarBackground(const mux::DependencyObject& startNode, bool& outIsLight) {
    outIsLight = false;
    mux::DependencyObject cur = startNode;
    for (int depth = 0; depth < 24 && cur; ++depth) {
        muxm::Brush b{nullptr};
        if (auto bd = cur.try_as<muxc::Border>()) b = bd.Background();
        else if (auto p = cur.try_as<muxc::Panel>()) b = p.Background();
        if (b) {
            if (auto scb = b.try_as<muxm::SolidColorBrush>()) {
                auto c = scb.Color();
                if (c.A > 16) {
                    double luma = (0.299 * c.R + 0.587 * c.G + 0.114 * c.B) / 255.0;
                    outIsLight = (luma > 0.52);
                    // Force opaque (A=255) so tabs behind the Library drawer never bleed through
                    return Brush(255, c.R, c.G, c.B);
                }
            } else if (auto lgb = b.try_as<muxm::LinearGradientBrush>()) {
                if (lgb.GradientStops().Size() > 0) {
                    auto c = lgb.GradientStops().GetAt(0).Color();
                    double luma = (0.299 * c.R + 0.587 * c.G + 0.114 * c.B) / 255.0;
                    outIsLight = (luma > 0.52);
                    return Brush(255, c.R, c.G, c.B);
                }
            }
        }
        cur = muxm::VisualTreeHelper::GetParent(cur);
    }
    return Brush(255, 24, 24, 28);
}

mux::FrameworkElement FindSidebarNode() {
    if (!g_host || !g_host->findNodes) return nullptr;
    for (const wchar_t* name : {L"SidebarFloatingSurface", L"SpaceIndicatorsPanel", L"SpaceIndicatorsViewport", L"SpaceSwitcherHost", L"TabListPresenter"}) {
        uint64_t handles[4]{};
        int n = g_host->findNodes(name, handles, 4);
        if (n > 0) {
            void* raw = g_host->nodeObject(handles[0]);
            if (!raw) continue;
            winrt::Windows::Foundation::IInspectable insp{nullptr};
            winrt::attach_abi(insp, raw);
            if (auto fe = insp.try_as<mux::FrameworkElement>()) return fe;
        }
    }
    return nullptr;
}

bool IsPatchOn(const char* key) {
    return g_host && g_host->tweakOn && g_host->tweakOn(key);
}

bool ContainsNoCase(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != hay.end();
}

std::wstring DownloadsDir() {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p)) && p) {
        std::wstring out(p);
        CoTaskMemFree(p);
        return out;
    }
    return L"";
}

bool IsImageFile(const std::wstring& name) {
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = name.substr(dot);
    for (wchar_t& c : ext) c = towlower(c);
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" ||
           ext == L".gif" || ext == L".bmp";
}

bool IsMediaFile(const std::wstring& name) {
    if (IsImageFile(name)) return true;
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = name.substr(dot);
    for (wchar_t& c : ext) c = towlower(c);
    return ext == L".mp4" || ext == L".mov" || ext == L".mp3" || ext == L".wav";
}

bool IsInProgressFile(const std::wstring& name) {
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = name.substr(dot);
    for (wchar_t& c : ext) c = towlower(c);
    return ext == L".crdownload" || ext == L".part" || ext == L".tmp";
}

std::wstring FormatBytes(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        swprintf_s(buf, _countof(buf), L"%.1f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024ULL * 1024ULL) {
        swprintf_s(buf, _countof(buf), L"%.1f MB", bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        swprintf_s(buf, _countof(buf), L"%.0f KB", bytes / 1024.0);
    } else {
        swprintf_s(buf, _countof(buf), L"%llu B", bytes);
    }
    return buf;
}

std::wstring DateBucket(const FILETIME& ft) {
    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER uNow{}, uFile{};
    uNow.LowPart = nowFt.dwLowDateTime;
    uNow.HighPart = nowFt.dwHighDateTime;
    uFile.LowPart = ft.dwLowDateTime;
    uFile.HighPart = ft.dwHighDateTime;
    if (uNow.QuadPart < uFile.QuadPart) return L"Today";
    uint64_t diffHours = (uNow.QuadPart - uFile.QuadPart) / (10000000ULL * 3600ULL);
    if (diffHours < 24) return L"Today";
    if (diffHours < 48) return L"Yesterday";
    if (diffHours < 24 * 7) return L"Past week";
    return L"Earlier";
}

struct DownloadEntry {
    std::wstring name;
    std::wstring fullPath;
    FILETIME ft{};
    uint64_t size = 0;
    bool inProgress = false;
};

std::vector<DownloadEntry> LoadDownloadEntries(bool mediaOnly) {
    std::vector<DownloadEntry> out;
    std::wstring dir = DownloadsDir();
    if (dir.empty()) return out;

    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring name = fd.cFileName;
            if (!ContainsNoCase(name, g_searchQuery)) continue;
            bool inProg = IsInProgressFile(name);
            if (mediaOnly) {
                if (!IsMediaFile(name)) continue;
            } else {
                if (g_downloadFilter == 1 && inProg) continue;
                if (g_downloadFilter == 2 && !inProg) continue;
            }
            uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            out.push_back({name, dir + L"\\" + name, fd.ftLastWriteTime, sz, inProg});
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }

    std::sort(out.begin(), out.end(), [](const DownloadEntry& a, const DownloadEntry& b) {
        return CompareFileTime(&a.ft, &b.ft) > 0;
    });
    if (out.size() > 60) out.resize(60);
    return out;
}

mux::FrameworkElement BuildDownloadsView() {
    muxc::ScrollViewer scroll;
    muxc::StackPanel root;
    root.Spacing(4);
    root.Padding(mux::Thickness{4, 4, 4, 8});

    auto entries = LoadDownloadEntries(false);
    if (entries.empty()) {
        muxc::TextBlock empty;
        empty.Text(g_searchQuery.empty() ? L"No downloads yet" : L"No matching downloads");
        empty.FontSize(14);
        empty.HorizontalAlignment(mux::HorizontalAlignment::Center);
        empty.Foreground(Brush(255, 150, 150, 158));
        empty.Margin(mux::Thickness{16, 48, 16, 16});
        root.Children().Append(empty);
        scroll.Content(root);
        return scroll;
    }

    std::wstring lastBucket;
    for (const auto& f : entries) {
        std::wstring bucket = DateBucket(f.ft);
        if (bucket != lastBucket) {
            lastBucket = bucket;
            muxc::TextBlock hdr;
            hdr.Text(bucket);
            hdr.FontSize(12);
            hdr.FontWeight(winrt::Windows::UI::Text::FontWeight{600});
            hdr.Foreground(Brush(255, 165, 165, 175));
            hdr.Margin(mux::Thickness{6, 10, 6, 4});
            root.Children().Append(hdr);
        }

        muxc::Button rowBtn;
        rowBtn.Height(60);
        rowBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        rowBtn.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
        rowBtn.Padding(mux::Thickness{10, 6, 10, 6});
        rowBtn.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
        rowBtn.Background(Brush(22, 255, 255, 255));
        rowBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});

        muxc::Grid row;
        row.ColumnSpacing(12);
        muxc::ColumnDefinition c0, c1;
        c0.Width(mux::GridLengthHelper::Auto());
        c1.Width(mux::GridLength{1, mux::GridUnitType::Star});
        row.ColumnDefinitions().Append(c0);
        row.ColumnDefinitions().Append(c1);

        muxc::Border iconBox;
        iconBox.Width(36);
        iconBox.Height(36);
        iconBox.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        iconBox.Background(Brush(32, 255, 255, 255));
        muxc::FontIcon icon;
        icon.Glyph(IsImageFile(f.name) ? L"\uEB9F" : L"\uE8A5");
        icon.FontSize(16);
        iconBox.Child(icon);
        muxc::Grid::SetColumn(iconBox, 0);
        row.Children().Append(iconBox);

        muxc::StackPanel info;
        info.VerticalAlignment(mux::VerticalAlignment::Center);
        muxc::TextBlock nameTb;
        nameTb.Text(f.name);
        nameTb.FontSize(13);
        nameTb.FontWeight(winrt::Windows::UI::Text::FontWeight{500});
        nameTb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
        info.Children().Append(nameTb);

        muxc::TextBlock subTb;
        subTb.Text(f.inProgress ? L"In progress" : FormatBytes(f.size));
        subTb.FontSize(11);
        subTb.Foreground(Brush(255, 155, 155, 165));
        info.Children().Append(subTb);
        muxc::Grid::SetColumn(info, 1);
        row.Children().Append(info);

        rowBtn.Content(row);
        std::wstring path = f.fullPath;
        rowBtn.Click([path](auto&&, auto&&) {
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        });

        muxc::MenuFlyout menu;
        muxc::MenuFlyoutItem openItem;
        openItem.Text(L"Open");
        openItem.Click([path](auto&&, auto&&) {
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        });
        menu.Items().Append(openItem);
        muxc::MenuFlyoutItem showItem;
        showItem.Text(L"Show in Explorer");
        showItem.Click([path](auto&&, auto&&) {
            std::wstring arg = L"/select,\"" + path + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
        });
        menu.Items().Append(showItem);
        rowBtn.ContextFlyout(menu);

        root.Children().Append(rowBtn);
    }

    scroll.Content(root);
    return scroll;
}

mux::FrameworkElement BuildMediaView() {
    muxc::ScrollViewer scroll;
    auto entries = LoadDownloadEntries(true);
    if (entries.empty()) {
        muxc::TextBlock empty;
        empty.Text(g_searchQuery.empty() ? L"No downloaded media yet" : L"No matching media");
        empty.FontSize(14);
        empty.HorizontalAlignment(mux::HorizontalAlignment::Center);
        empty.Foreground(Brush(255, 150, 150, 158));
        empty.Margin(mux::Thickness{16, 48, 16, 16});
        scroll.Content(empty);
        return scroll;
    }

    // 3-column thumbnail grid matching Media.m / MediaTile.m
    muxc::Grid grid;
    grid.ColumnSpacing(10);
    grid.RowSpacing(10);
    grid.Padding(mux::Thickness{4, 4, 4, 8});
    for (int c = 0; c < 3; ++c) {
        muxc::ColumnDefinition cd;
        cd.Width(mux::GridLength{1, mux::GridUnitType::Star});
        grid.ColumnDefinitions().Append(cd);
    }
    size_t rows = (entries.size() + 2) / 3;
    for (size_t r = 0; r < rows; ++r) {
        muxc::RowDefinition rd;
        rd.Height(mux::GridLengthHelper::Auto());
        grid.RowDefinitions().Append(rd);
    }

    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& f = entries[i];
        std::wstring path = f.fullPath;

        muxc::Button tile;
        tile.Height(112);
        tile.Padding(mux::Thickness{0, 0, 0, 0});
        tile.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        tile.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
        tile.VerticalContentAlignment(mux::VerticalAlignment::Stretch);
        tile.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
        tile.Background(Brush(28, 255, 255, 255));
        tile.BorderThickness(mux::Thickness{1, 1, 1, 1});
        tile.BorderBrush(Brush(32, 255, 255, 255));

        if (IsImageFile(f.name)) {
            muxc::Image img;
            img.Stretch(muxm::Stretch::UniformToFill);
            muxmi::BitmapImage bmp;
            bmp.DecodePixelWidth(240);
            bmp.UriSource(winrt::Windows::Foundation::Uri(L"file:///" + path));
            img.Source(bmp);
            tile.Content(img);
        } else {
            muxc::StackPanel sp;
            sp.VerticalAlignment(mux::VerticalAlignment::Center);
            sp.HorizontalAlignment(mux::HorizontalAlignment::Center);
            sp.Spacing(4);
            muxc::FontIcon ic;
            ic.Glyph(L"\uE714");
            ic.FontSize(22);
            sp.Children().Append(ic);
            muxc::TextBlock tb;
            tb.Text(f.name);
            tb.FontSize(10);
            tb.MaxWidth(100);
            tb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
            sp.Children().Append(tb);
            tile.Content(sp);
        }

        muxc::ToolTipService::SetToolTip(tile, winrt::box_value(f.name));
        tile.Click([path](auto&&, auto&&) {
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        });

        muxc::Grid::SetColumn(tile, static_cast<int>(i % 3));
        muxc::Grid::SetRow(tile, static_cast<int>(i / 3));
        grid.Children().Append(tile);
    }

    scroll.Content(grid);
    return scroll;
}

mux::FrameworkElement BuildArchiveView() {
    muxc::ScrollViewer scroll;
    muxc::StackPanel root;
    root.Spacing(6);
    root.Padding(mux::Thickness{4, 4, 4, 8});

    auto rec = SidebarLib::TaskStore::Shared().RecoverableTasks();
    if (rec.empty()) {
        muxc::TextBlock empty;
        empty.Text(L"No archived items yet.");
        empty.FontSize(14);
        empty.HorizontalAlignment(mux::HorizontalAlignment::Center);
        empty.Foreground(Brush(255, 150, 150, 158));
        empty.Margin(mux::Thickness{16, 48, 16, 16});
        root.Children().Append(empty);
    } else {
        for (const auto& t : rec) {
            if (!ContainsNoCase(t.text, g_searchQuery)) continue;
            muxc::Border card;
            card.Padding(mux::Thickness{10, 8, 10, 8});
            card.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
            card.Background(Brush(24, 255, 255, 255));
            muxc::TextBlock tb;
            tb.Text(t.text);
            tb.FontSize(13);
            tb.TextTrimming(mux::TextTrimming::CharacterEllipsis);
            card.Child(tb);
            root.Children().Append(card);
        }
    }
    scroll.Content(root);
    return scroll;
}

void RefreshHeaderAndBody();

void BuildRailButtons() {
    auto railStack = g_railStackRef.get();
    if (!railStack) return;
    railStack.Children().Clear();

    struct SecDef {
        const wchar_t* id;
        const wchar_t* label;
        const wchar_t* glyph;
        const char* patchKey;
    };
    const SecDef kSecs[] = {
        {L"easels", L"Easels", L"\uE70F", "easels"},
        {L"tasks", L"Tasks", L"\uE73A", "tasks"},
        {L"media", L"Media", L"\uEB9F", nullptr},
        {L"downloads", L"Downloads", L"\uE896", nullptr},
        {L"archive", L"Archive", L"\uE7B8", nullptr},
    };

    bool activeVisible = false;
    for (const auto& s : kSecs) {
        if (s.patchKey && !IsPatchOn(s.patchKey)) continue;
        if (g_activeSection == s.id) activeVisible = true;
    }
    if (!activeVisible) g_activeSection = L"downloads";

    for (const auto& s : kSecs) {
        if (s.patchKey && !IsPatchOn(s.patchKey)) continue;
        bool active = (g_activeSection == s.id);

        muxc::Button btn;
        btn.Width(76);
        btn.Height(65);
        btn.Padding(mux::Thickness{4, 6, 4, 6});
        btn.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
        btn.Background(active ? OverlayTint(g_isLightTheme ? 28 : 42) : Brush(0, 0, 0, 0));
        btn.BorderThickness(mux::Thickness{0, 0, 0, 0});

        muxc::StackPanel sp;
        sp.Spacing(4);
        sp.HorizontalAlignment(mux::HorizontalAlignment::Center);
        sp.VerticalAlignment(mux::VerticalAlignment::Center);

        muxc::FontIcon ic;
        ic.Glyph(s.glyph);
        ic.FontSize(18);
        ic.Foreground(active ? FgPrimary() : FgSecondary());
        ic.HorizontalAlignment(mux::HorizontalAlignment::Center);
        sp.Children().Append(ic);

        muxc::TextBlock lbl;
        lbl.Text(s.label);
        lbl.FontSize(11);
        lbl.Foreground(active ? FgPrimary() : FgSecondary());
        lbl.HorizontalAlignment(mux::HorizontalAlignment::Center);
        sp.Children().Append(lbl);

        btn.Content(sp);
        std::wstring sid = s.id;
        btn.Click([sid](auto&&, auto&&) {
            g_activeSection = sid;
            g_searchQuery.clear();
            g_easelTrash = false;
            if (auto sb = g_searchBoxRef.get()) sb.Text(L"");
            BuildRailButtons();
            RefreshHeaderAndBody();
        });
        railStack.Children().Append(btn);
    }
}

void CloseDrawer();

void CloseEaselOverlay() {
    g_easelOpen = false;
    auto hr = g_hostRootRef.get();
    auto panel = hr.try_as<muxc::Panel>();
    if (!panel) return;
    for (uint32_t i = 0; i < panel.Children().Size(); ++i) {
        if (auto fe = panel.Children().GetAt(i).try_as<mux::FrameworkElement>()) {
            if (fe.Name() == L"DiaTweaksEaselEditor") {
                panel.Children().RemoveAt(i);
                break;
            }
        }
    }
}

void OpenEaselAndCloseDrawer(const std::wstring& eid) {
    auto hr = g_hostRootRef.get();
    CloseDrawer();
    if (hr) {
        g_easelOpen = true;
        SidebarLib::OpenEaselEditorOverlay(hr, eid, []() { g_easelOpen = false; });
    }
}

void RefreshHeaderAndBody() {
    if (auto sb = g_searchBoxRef.get()) {
        if (g_activeSection == L"easels") sb.PlaceholderText(L"Search Easels");
        else if (g_activeSection == L"tasks") sb.PlaceholderText(L"Search Tasks");
        else if (g_activeSection == L"media") sb.PlaceholderText(L"Search Media");
        else if (g_activeSection == L"downloads") sb.PlaceholderText(L"Search Downloads");
        else sb.PlaceholderText(L"Search Archived Tabs");
    }

    if (auto ha = g_headerActionsRef.get()) {
        ha.Children().Clear();
        if (g_activeSection == L"easels") {
            muxc::Button impBtn;
            impBtn.Width(32);
            impBtn.Height(32);
            impBtn.Padding(mux::Thickness{0, 0, 0, 0});
            impBtn.Content(winrt::box_value(L"\uE896"));
            impBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
            muxc::ToolTipService::SetToolTip(impBtn, winrt::box_value(L"Import Easel"));
            impBtn.Click([](auto&&, auto&&) {
                wchar_t file[MAX_PATH]{};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.lpstrFilter = L"Easel Files (*.easel)\0*.easel\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile = file;
                ofn.nMaxFile = _countof(file);
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    SidebarLib::EaselDoc doc;
                    if (SidebarLib::EaselStore::Shared().ImportEaselFile(file, doc)) {
                        OpenEaselAndCloseDrawer(doc.id);
                    }
                }
            });
            ha.Children().Append(impBtn);

            muxc::Button trashBtn;
            trashBtn.Width(32);
            trashBtn.Height(32);
            trashBtn.Padding(mux::Thickness{0, 0, 0, 0});
            trashBtn.Content(winrt::box_value(L"\uE74D"));
            trashBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
            if (g_easelTrash) trashBtn.Background(Brush(64, 45, 212, 191));
            muxc::ToolTipService::SetToolTip(trashBtn, winrt::box_value(g_easelTrash ? L"Back to Easels" : L"Recently Deleted Easels"));
            trashBtn.Click([](auto&&, auto&&) {
                g_easelTrash = !g_easelTrash;
                RefreshHeaderAndBody();
            });
            ha.Children().Append(trashBtn);

            muxc::Button newBtn;
            newBtn.Width(32);
            newBtn.Height(32);
            newBtn.Padding(mux::Thickness{0, 0, 0, 0});
            newBtn.Content(winrt::box_value(L"\uE710"));
            newBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
            muxc::ToolTipService::SetToolTip(newBtn, winrt::box_value(L"New Easel"));
            newBtn.Click([](auto&&, auto&&) {
                auto list = SidebarLib::EaselStore::Shared().ListEasels(false);
                auto doc = SidebarLib::EaselStore::Shared().CreateEasel(L"Untitled");
                OpenEaselAndCloseDrawer(doc.id);
            });
            ha.Children().Append(newBtn);
        } else if (g_activeSection == L"tasks") {
            muxc::ComboBox box;
            box.Width(118);
            for (const wchar_t* lbl : {L"All", L"Incomplete", L"Completed", L"Deleted"}) {
                muxc::ComboBoxItem it;
                it.Content(winrt::box_value(lbl));
                box.Items().Append(it);
            }
            box.SelectedIndex(g_taskFilter);
            box.SelectionChanged([](auto&& sender, auto&&) {
                if (auto cb = sender.try_as<muxc::ComboBox>()) {
                    g_taskFilter = cb.SelectedIndex();
                    RefreshHeaderAndBody();
                }
            });
            ha.Children().Append(box);
        } else if (g_activeSection == L"downloads") {
            muxc::ComboBox box;
            box.Width(114);
            for (const wchar_t* lbl : {L"All files", L"Complete", L"In progress"}) {
                muxc::ComboBoxItem it;
                it.Content(winrt::box_value(lbl));
                box.Items().Append(it);
            }
            box.SelectedIndex(g_downloadFilter);
            box.SelectionChanged([](auto&& sender, auto&&) {
                if (auto cb = sender.try_as<muxc::ComboBox>()) {
                    g_downloadFilter = cb.SelectedIndex();
                    RefreshHeaderAndBody();
                }
            });
            ha.Children().Append(box);

            muxc::Button refBtn;
            refBtn.Width(32);
            refBtn.Height(32);
            refBtn.Padding(mux::Thickness{0, 0, 0, 0});
            refBtn.Content(winrt::box_value(L"\uE72C"));
            refBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
            muxc::ToolTipService::SetToolTip(refBtn, winrt::box_value(L"Refresh"));
            refBtn.Click([](auto&&, auto&&) { RefreshHeaderAndBody(); });
            ha.Children().Append(refBtn);
        } else if (g_activeSection == L"media") {
            muxc::Button refBtn;
            refBtn.Width(32);
            refBtn.Height(32);
            refBtn.Padding(mux::Thickness{0, 0, 0, 0});
            refBtn.Content(winrt::box_value(L"\uE72C"));
            refBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
            muxc::ToolTipService::SetToolTip(refBtn, winrt::box_value(L"Refresh"));
            refBtn.Click([](auto&&, auto&&) { RefreshHeaderAndBody(); });
            ha.Children().Append(refBtn);
        }
    }

    auto bodyHost = g_contentHostRef.get();
    if (!bodyHost) return;
    bodyHost.Children().Clear();

    if (g_activeSection == L"easels" && IsPatchOn("easels")) {
        muxc::ScrollViewer scroll;
        scroll.Content(SidebarLib::BuildEaselsView(
            g_searchQuery,
            g_easelTrash,
            [](const std::wstring& eid) { OpenEaselAndCloseDrawer(eid); },
            []() { RefreshHeaderAndBody(); }));
        bodyHost.Children().Append(scroll);
    } else if (g_activeSection == L"tasks" && IsPatchOn("tasks")) {
        bodyHost.Children().Append(SidebarLib::BuildTasksView(
            g_searchQuery,
            g_taskFilter,
            []() { RefreshHeaderAndBody(); }));
    } else if (g_activeSection == L"media") {
        bodyHost.Children().Append(BuildMediaView());
    } else if (g_activeSection == L"downloads") {
        bodyHost.Children().Append(BuildDownloadsView());
    } else {
        bodyHost.Children().Append(BuildArchiveView());
    }
}

mux::FrameworkElement FindWindowRootGrid() {
    if (!g_host || !g_host->findNodes) return nullptr;
    uint64_t handles[8]{};
    int n = g_host->findNodes(L"SpaceSwitcherHost", handles, 8);
    if (n <= 0) n = g_host->findNodes(L"TabListPresenter", handles, 8);
    if (n <= 0) return nullptr;

    void* raw = g_host->nodeObject(handles[0]);
    if (!raw) return nullptr;
    winrt::Windows::Foundation::IInspectable insp{nullptr};
    winrt::attach_abi(insp, raw);
    mux::DependencyObject cur = insp.try_as<mux::DependencyObject>();

    mux::FrameworkElement topPanel{nullptr};
    for (int depth = 0; depth < 32 && cur; ++depth) {
        if (auto p = cur.try_as<muxc::Grid>()) {
            topPanel = p;
        }
        cur = muxm::VisualTreeHelper::GetParent(cur);
    }
    return topPanel;
}

void CloseDrawer() {
    g_drawerOpen = false;
    if (g_hasOrigColWidth) {
        if (auto sg = g_stretchedGridRef.get()) {
            if (g_stretchedColIndex >= 0 && g_stretchedColIndex < static_cast<int>(sg.ColumnDefinitions().Size())) {
                sg.ColumnDefinitions().GetAt(g_stretchedColIndex).Width(g_origColWidth);
            }
        }
        g_hasOrigColWidth = false;
        g_stretchedColIndex = -1;
        g_stretchedGridRef = nullptr;
    }
    if (auto d = g_drawerRef.get()) {
        if (auto p = muxm::VisualTreeHelper::GetParent(d).try_as<muxc::Panel>()) {
            for (uint32_t i = 0; i < p.Children().Size(); ++i) {
                if (p.Children().GetAt(i) == d) {
                    p.Children().RemoveAt(i);
                    break;
                }
            }
        }
    }
    g_drawerRef = nullptr;
    g_contentHostRef = nullptr;
    g_railStackRef = nullptr;
    g_headerActionsRef = nullptr;
    g_searchBoxRef = nullptr;
}

void OpenDrawer() {
    auto rootEl = FindWindowRootGrid();
    auto rootPanel = rootEl.try_as<muxc::Panel>();
    if (!rootPanel) {
        if (g_host && g_host->log) g_host->log("SidebarLibrary: OpenDrawer failed (no rootPanel)");
        return;
    }
    g_hostRootRef = rootEl;

    CloseEaselOverlay();
    CloseDrawer();
    g_drawerOpen = true;
    if (g_host && g_host->log) g_host->log("SidebarLibrary: OpenDrawer opened");

    auto sidebarNode = FindSidebarNode();
    bool isLight = false;
    muxm::Brush sidebarBrush = sidebarNode ? SampleSidebarBackground(sidebarNode, isLight) : Brush(242, 22, 22, 26);
    g_isLightTheme = isLight;

    // Stretch the sidebar column to 510px so the page shifts right (matching macOS HostFrames.m)
    if (sidebarNode) {
        mux::DependencyObject child = sidebarNode;
        mux::DependencyObject cur = muxm::VisualTreeHelper::GetParent(child);
        for (int depth = 0; depth < 20 && cur; ++depth) {
            if (auto g = cur.try_as<muxc::Grid>(); g && g.ColumnDefinitions().Size() >= 2) {
                if (auto cfe = child.try_as<mux::FrameworkElement>()) {
                    int col = muxc::Grid::GetColumn(cfe);
                    if (col == 0 && g.ColumnDefinitions().GetAt(0).Width().GridUnitType == mux::GridUnitType::Pixel) {
                        g_stretchedGridRef = g;
                        g_stretchedColIndex = col;
                        g_origColWidth = g.ColumnDefinitions().GetAt(col).Width();
                        g_hasOrigColWidth = true;
                        g.ColumnDefinitions().GetAt(col).Width(mux::GridLength{510, mux::GridUnitType::Pixel});
                        break;
                    }
                }
            }
            child = cur;
            cur = muxm::VisualTreeHelper::GetParent(cur);
        }
    }

    // 510px wide drawer using the sidebar's exact color/material
    muxc::Border drawer;
    drawer.Name(kLibDrawerName);
    drawer.Width(510);
    drawer.HorizontalAlignment(mux::HorizontalAlignment::Left);
    drawer.VerticalAlignment(mux::VerticalAlignment::Stretch);
    drawer.Background(sidebarBrush);
    drawer.BorderThickness(mux::Thickness{0, 0, 1, 0});
    drawer.BorderBrush(OverlayTint(g_isLightTheme ? 28 : 36));
    if (g_isLightTheme) {
        drawer.RequestedTheme(mux::ElementTheme::Light);
    } else {
        drawer.RequestedTheme(mux::ElementTheme::Dark);
    }

    muxc::Grid shell;
    muxc::ColumnDefinition sc0, sc1;
    sc0.Width(mux::GridLength{88, mux::GridUnitType::Pixel});  // 88px left rail matching Mac
    sc1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    shell.ColumnDefinitions().Append(sc0);
    shell.ColumnDefinitions().Append(sc1);

    // ---- Left 88px Rail ----
    muxc::Grid rail;
    rail.Background(OverlayTint(g_isLightTheme ? 10 : 18));
    muxc::RowDefinition rr0, rr1;
    rr0.Height(mux::GridLength{1, mux::GridUnitType::Star});
    rr1.Height(mux::GridLengthHelper::Auto());
    rail.RowDefinitions().Append(rr0);
    rail.RowDefinitions().Append(rr1);

    muxc::StackPanel railStack;
    railStack.VerticalAlignment(mux::VerticalAlignment::Center);
    railStack.HorizontalAlignment(mux::HorizontalAlignment::Center);
    railStack.Spacing(10);
    g_railStackRef = railStack;
    muxc::Grid::SetRow(railStack, 0);
    rail.Children().Append(railStack);

    muxc::Button backBtn;
    backBtn.Width(34);
    backBtn.Height(34);
    backBtn.Margin(mux::Thickness{10, 8, 10, 14});
    backBtn.Padding(mux::Thickness{0, 0, 0, 0});
    backBtn.HorizontalAlignment(mux::HorizontalAlignment::Left);
    backBtn.Content(winrt::box_value(L"\uE72B"));  // Back arrow
    backBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    backBtn.Foreground(FgPrimary());
    backBtn.Background(Brush(0, 0, 0, 0));
    backBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    muxc::ToolTipService::SetToolTip(backBtn, winrt::box_value(L"Back to tabs (Esc)"));
    backBtn.Click([](auto&&, auto&&) { CloseDrawer(); });
    muxc::Grid::SetRow(backBtn, 1);
    rail.Children().Append(backBtn);

    muxc::Grid::SetColumn(rail, 0);
    shell.Children().Append(rail);

    // ---- Right Curved Content Surface (CornerRadius 16 top-left matching Chrome.m) ----
    muxc::Border contentChrome;
    contentChrome.CornerRadius(mux::CornerRadius{16, 0, 0, 0});
    contentChrome.Background(g_isLightTheme ? Brush(90, 255, 255, 255) : Brush(32, 255, 255, 255));
    contentChrome.Margin(mux::Thickness{0, 6, 0, 0});
    contentChrome.Padding(mux::Thickness{14, 14, 14, 12});

    muxc::Grid contentGrid;
    contentGrid.RowSpacing(12);
    muxc::RowDefinition cr0, cr1;
    cr0.Height(mux::GridLengthHelper::Auto());
    cr1.Height(mux::GridLength{1, mux::GridUnitType::Star});
    contentGrid.RowDefinitions().Append(cr0);
    contentGrid.RowDefinitions().Append(cr1);

    // Top bar: Search + Section Header Actions
    muxc::Grid topBar;
    topBar.ColumnSpacing(8);
    muxc::ColumnDefinition tc0, tc1;
    tc0.Width(mux::GridLength{1, mux::GridUnitType::Star});
    tc1.Width(mux::GridLengthHelper::Auto());
    topBar.ColumnDefinitions().Append(tc0);
    topBar.ColumnDefinitions().Append(tc1);

    muxc::TextBox searchBox;
    searchBox.Height(34);
    searchBox.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
    searchBox.Text(g_searchQuery);
    searchBox.TextChanged([](auto&& sender, auto&&) {
        if (auto tb = sender.try_as<muxc::TextBox>()) {
            g_searchQuery = std::wstring(tb.Text());
            RefreshHeaderAndBody();
        }
    });
    g_searchBoxRef = searchBox;
    muxc::Grid::SetColumn(searchBox, 0);
    topBar.Children().Append(searchBox);

    muxc::StackPanel headerActions;
    headerActions.Orientation(muxc::Orientation::Horizontal);
    headerActions.Spacing(6);
    headerActions.VerticalAlignment(mux::VerticalAlignment::Center);
    g_headerActionsRef = headerActions;
    muxc::Grid::SetColumn(headerActions, 1);
    topBar.Children().Append(headerActions);

    muxc::Grid::SetRow(topBar, 0);
    contentGrid.Children().Append(topBar);

    muxc::Grid bodyHost;
    g_contentHostRef = bodyHost;
    muxc::Grid::SetRow(bodyHost, 1);
    contentGrid.Children().Append(bodyHost);

    contentChrome.Child(contentGrid);
    muxc::Grid::SetColumn(contentChrome, 1);
    shell.Children().Append(contentChrome);

    drawer.Child(shell);
    if (auto rg = rootPanel.try_as<muxc::Grid>()) {
        int rows = static_cast<int>(rg.RowDefinitions().Size());
        int cols = static_cast<int>(rg.ColumnDefinitions().Size());
        muxc::Grid::SetRow(drawer, 0);
        muxc::Grid::SetRowSpan(drawer, rows > 0 ? rows : 1);
        muxc::Grid::SetColumn(drawer, 0);
        muxc::Grid::SetColumnSpan(drawer, cols > 0 ? cols : 1);
    }
    muxc::Canvas::SetZIndex(drawer, 1000);
    g_drawerRef = drawer;
    rootPanel.Children().Append(drawer);

    BuildRailButtons();
    RefreshHeaderAndBody();
}

void EnsureSidebarButton();

void ToggleDrawer() {
    bool on = IsPatchOn("sidebarLibrary");
    if (g_host && g_host->log) g_host->log("SidebarLibrary: ToggleDrawer on=%d open=%d", on ? 1 : 0, g_drawerOpen ? 1 : 0);
    if (!on) return;
    if (g_drawerOpen) CloseDrawer();
    else OpenDrawer();
    EnsureSidebarButton();
}

void EnsureTabListCloseHook() {
    if (g_tabListHookedRef.get()) return;
    if (!g_host || !g_host->findNodes) return;
    uint64_t handles[4]{};
    int n = g_host->findNodes(L"TabListPresenter", handles, 4);
    if (n <= 0) return;
    void* raw = g_host->nodeObject(handles[0]);
    if (!raw) return;
    winrt::Windows::Foundation::IInspectable insp{nullptr};
    winrt::attach_abi(insp, raw);
    if (auto fe = insp.try_as<mux::FrameworkElement>()) {
        g_tabListHookedRef = fe;
        fe.AddHandler(mux::UIElement::PointerPressedEvent(),
            winrt::box_value(muxi::PointerEventHandler([](auto&&, auto&&) {
                if (g_easelOpen) CloseEaselOverlay();
            })),
            true);
    }
}

void EnsureSidebarButton() {
    if (!g_host || !g_host->findNodes) return;
    bool on = IsPatchOn("sidebarLibrary");

    // Fast path: if our button is already alive AND loaded in the visual tree, just toggle visibility!
    if (auto existing = g_libBtnRef.get()) {
        if (existing.IsLoaded()) {
            auto want = (on && !g_drawerOpen) ? mux::Visibility::Visible : mux::Visibility::Collapsed;
            if (existing.Visibility() != want) existing.Visibility(want);
            return;
        }
        g_libBtnRef = nullptr;
    }

    // Anchor at the bottom-left of the sidebar (SpaceIndicatorsPanel / SpaceIndicatorsViewport row),
    // matching macOS Footer.m (6px from left, bottom-aligned).
    uint64_t handles[8]{};
    int n = g_host->findNodes(L"SpaceIndicatorsViewport", handles, 8);
    if (n <= 0) n = g_host->findNodes(L"SpaceIndicatorsPanel", handles, 8);
    if (n <= 0) n = g_host->findNodes(L"SidebarFloatingSurface", handles, 8);

    for (int i = 0; i < n; ++i) {
        void* raw = g_host->nodeObject(handles[i]);
        if (!raw) continue;
        winrt::Windows::Foundation::IInspectable insp{nullptr};
        winrt::attach_abi(insp, raw);
        auto fe = insp.try_as<mux::FrameworkElement>();
        if (!fe) continue;

        auto parent = muxm::VisualTreeHelper::GetParent(fe).try_as<muxc::Panel>();
        if (!parent) continue;

        muxc::Button existing{nullptr};
        for (uint32_t j = 0; j < parent.Children().Size(); ++j) {
            if (auto child = parent.Children().GetAt(j).try_as<muxc::Button>()) {
                if (child.Name() == kLibButtonName) {
                    existing = child;
                    break;
                }
            }
        }

        if (existing) {
            g_libBtnRef = existing;
            existing.Visibility((on && !g_drawerOpen) ? mux::Visibility::Visible : mux::Visibility::Collapsed);
            continue;
        }

        if (!on) continue;

        muxc::Button btn;
        btn.Name(kLibButtonName);
        btn.Width(30);
        btn.Height(30);
        btn.Content(winrt::box_value(L"\uE8F1"));
        btn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
        btn.FontSize(15);
        btn.Padding(mux::Thickness{0, 0, 0, 0});
        btn.Margin(mux::Thickness{8, 0, 0, 8});
        btn.HorizontalAlignment(mux::HorizontalAlignment::Left);
        btn.VerticalAlignment(mux::VerticalAlignment::Bottom);
        if (auto pg = parent.try_as<muxc::Grid>()) {
            int rows = static_cast<int>(pg.RowDefinitions().Size());
            muxc::Grid::SetRow(btn, 0);
            muxc::Grid::SetRowSpan(btn, rows > 0 ? rows : 1);
            muxc::Grid::SetColumn(btn, 0);
        }
        muxc::Canvas::SetZIndex(btn, 500);
        btn.Background(Brush(1, 0, 0, 0));  // A=1 ensures full 30x30 box is hit-testable in WinUI 3
        btn.BorderThickness(mux::Thickness{0, 0, 0, 0});
        muxc::ToolTipService::SetToolTip(btn, winrt::box_value(L"Sidebar Library (Ctrl+Shift+L)"));
        btn.Click([](auto&&, auto&&) { ToggleDrawer(); });
        btn.Visibility(g_drawerOpen ? mux::Visibility::Collapsed : mux::Visibility::Visible);
        parent.Children().Append(btn);
        g_libBtnRef = btn;
    }
}

void PollShortcut() {
    static bool s_wasPressed = false;
    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool lKey = (GetAsyncKeyState('L') & 0x8000) != 0;
    bool pressed = ctrl && shift && lKey;
    if (pressed && !s_wasPressed) {
        HWND fg = GetForegroundWindow();
        HWND main = g_host && g_host->mainHwnd ? g_host->mainHwnd() : nullptr;
        if (!main || fg == main) {
            ToggleDrawer();
        }
    }
    s_wasPressed = pressed;

    if (g_drawerOpen && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
        CloseDrawer();
    }
}

}  // namespace

extern "C" {

__declspec(dllexport) int DiaTweak_GetAbiVersion(void) {
    return DIATWEAK_ABI_VERSION;
}

__declspec(dllexport) bool DiaTweak_Init(const DiaTweakHost* host, const DiaTweakDef** outDefs, int* outCount) {
    if (!host || host->abiVersion != DIATWEAK_ABI_VERSION) return false;
    g_hostStorage = *host;
    g_host = &g_hostStorage;

    std::wstring baseDir = g_host->stateDir ? std::wstring(g_host->stateDir()) + L"\\library" : L"";
    if (!baseDir.empty()) {
        SidebarLib::TaskStore::Shared().SetBaseDir(baseDir);
        SidebarLib::EaselStore::Shared().SetBaseDir(baseDir);
    }

    if (outDefs) *outDefs = kPatches;
    if (outCount) *outCount = static_cast<int>(sizeof(kPatches) / sizeof(kPatches[0]));
    if (g_host->log) g_host->log("SidebarLibrary: initialized (5 patches)");
    return true;
}

__declspec(dllexport) void DiaTweak_Tick(void) {
    if (!g_host) return;
    try {
        static int s_tick = 0;
        if (++s_tick % 10 == 0) {
            EnsureSidebarButton();
            EnsureTabListCloseHook();
        }
        if (IsPatchOn("sidebarLibrary")) {
            PollShortcut();
        } else if (g_drawerOpen) {
            CloseDrawer();
        }
    } catch (...) {
    }
}

__declspec(dllexport) void DiaTweak_Apply(const char*, bool, const wchar_t*) {
    EnsureSidebarButton();
    if (!IsPatchOn("sidebarLibrary") && g_drawerOpen) {
        CloseDrawer();
    } else if (g_drawerOpen) {
        BuildRailButtons();
        RefreshHeaderAndBody();
    }
}

__declspec(dllexport) void DiaTweak_Shutdown(void) {
    CloseDrawer();
}

}  // extern "C"
