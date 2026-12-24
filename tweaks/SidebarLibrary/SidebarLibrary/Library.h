#pragma once
// Port of Patches/SidebarLibrary/Library.h and Patches/SidebarLibrary/Sections.h

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>

namespace mux = winrt::Microsoft::UI::Xaml;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;
namespace muxm = winrt::Microsoft::UI::Xaml::Media;
namespace wui = winrt::Windows::UI;

namespace SL {

// ---- Model (DPLibraryFile) ----
struct LibraryFile {
    std::string identifier;
    std::wstring path;
    std::wstring source;
    std::wstring title;
    std::string spaceID;
    std::string profile;
    bool archived = false;
    bool missing = false;
    double date = 0.0;       // Unix seconds
    int state = 0;           // 1 = in progress, 2 = complete, 3 = cancelled, 4 = interrupted
    int64_t completed = 0;
    int64_t total = 0;
    int64_t remaining = -1;
    bool paused = false;

    std::string key() const {
        return profile.empty() ? identifier : (profile + "|" + identifier);
    }
};

struct RowEntry {
    bool isHeader = false;
    std::wstring headerText;
    LibraryFile file;
};

// ---- Section provider interface (DPLibrarySectionProvider) ----
class LibraryController;

class SectionProvider {
public:
    virtual ~SectionProvider() = default;
    virtual std::wstring title() const = 0;
    virtual std::wstring symbol() const = 0; // Segoe Fluent Icon glyph
    virtual int sectionOrder() const { return 500; }
    virtual bool isEnabled() const = 0;
    virtual double preferredLibraryWidth() const { return 510.0; }
    virtual std::wstring primaryActionTitle() const { return L""; }
    virtual mux::FrameworkElement makeContent(LibraryController* controller) = 0;
    virtual void reloadContent(const mux::FrameworkElement& content, const std::wstring& query) = 0;
    virtual void primaryAction(LibraryController* controller) = 0;
    virtual std::vector<mux::FrameworkElement> headerButtons(const mux::FrameworkElement& content, LibraryController* controller) {
        (void)content; (void)controller; return {};
    }
};

void RegisterSection(std::shared_ptr<SectionProvider> provider);
std::vector<std::wstring> SectionNames();
std::shared_ptr<SectionProvider> ProviderForSection(const std::wstring& title);
void NotifySectionsChanged();

// ---- Theme & Colors (Theme.cpp) ----
bool IsLightTheme();
wui::Color AccentColor(const mux::FrameworkElement& anyEl = nullptr);
wui::Color LabelColor(uint8_t alpha = 255);
wui::Color SecondaryLabelColor();
wui::Color SurfaceColor(uint8_t alpha);
wui::Color ControlBgColor(uint8_t alpha);
muxm::SolidColorBrush MakeBrush(wui::Color c);
muxm::SolidColorBrush MakeBrush(uint8_t a, uint8_t r, uint8_t g, uint8_t b);

// ---- Settings / Hidden items (Hidden.cpp) ----
std::string GetSavedSection();
void SetSavedSection(const std::string& section);
std::set<std::string> HiddenIDs(const std::string& profile, bool archive);
void SetHidden(const std::string& profile, const std::vector<LibraryFile>& files, bool hidden);
void RestoreHidden(const std::string& profile, bool archive);
size_t HiddenMediaCount();
void RestoreHiddenMedia();

// ---- Data / Files / Filtering ----
bool IsMovieExtension(const std::wstring& extLower);
bool IsMediaFile(const LibraryFile& file);
bool IsEaselArchivedFile(const LibraryFile& file);
std::vector<LibraryFile> FilterFiles(const std::vector<LibraryFile>& files, const std::wstring& query, int filterIndex, bool media);
std::wstring FileDetailText(const LibraryFile& file);
std::vector<RowEntry> BuildDateSections(const std::vector<LibraryFile>& files);

// ---- Archive (Archive.cpp) ----
std::vector<LibraryFile> ParseArchiveJson(const std::string& jsonBytes, const std::string& profile);
void LoadArchiveAsync(const std::string& profile, std::function<void(std::vector<LibraryFile>)> cb);

// ---- Downloads (Downloads.cpp) ----
std::vector<LibraryFile> AllDownloadFiles(const std::string& profile);
std::vector<LibraryFile> VisibleDownloadFiles(const std::string& profile);
std::vector<LibraryFile> SharedMediaFiles(bool hidden);
void HideDownloadFiles(const std::string& profile, const std::vector<LibraryFile>& files);
void InvalidateDownloadsCache();

// ---- Favicons & Thumbnails ----
void LoadFaviconAsync(const std::string& profile, const std::wstring& url,
                      std::function<void(int w, int h, std::vector<uint8_t> bgra)> cb);
void LoadThumbnailAsync(const std::wstring& path, int maxDim,
                        std::function<void(int w, int h, std::vector<uint8_t> bgra)> cb);

// ---- UI Factories ----
muxc::Button MakeUtilityButton(const std::wstring& glyph, const std::wstring& tooltip, std::function<void()> onClick);
muxc::Button MakeCategoryButton(const std::wstring& title, const std::wstring& glyph, bool active, std::function<void()> onClick);
muxc::Button MakeFilterChip(const std::wstring& tooltip, const std::vector<std::wstring>& items,
                            int selectedIndex, std::function<void(int)> onSelect);
void UpdateFilterChipSelection(const muxc::Button& chip, const std::vector<std::wstring>& items, int selectedIndex);

// ---- Surface / Chrome / Motion / Host ----
constexpr double kRailWidth = 88.0;
constexpr double kContentCurveRadius = 16.0;
constexpr double kDefaultExpandedWidth = 510.0;

class LibraryController {
public:
    static LibraryController& Shared();

    void Initialize();
    void Shutdown();
    void Tick();
    void OnPatchApplied(const char* key, bool on);

    void Toggle();
    void Show(bool animated = true);
    void Close(bool animated = true);
    void DismissImmediate();
    bool IsExpanded() const { return m_expanded; }

    void ChooseSection(const std::wstring& section);
    void Reload();
    void Layout();
    void RefreshChromeAndTheme();

    std::string activeProfile() const { return m_profile; }
    std::wstring activeSection() const { return m_section; }
    bool showHidden() const { return m_showHidden; }
    void setShowHidden(bool v) { m_showHidden = v; }

    muxc::Grid rootView() const { return m_root; }
    mux::XamlRoot xamlRoot() const;
    double expandedWidth() const { return m_expandedWidth; }

    void OpenFile(const LibraryFile& file);
    void ShowFileContextMenu(const mux::FrameworkElement& anchor, const LibraryFile& file);
    void ShowOptionsMenu(const mux::FrameworkElement& anchor);
    void ShowRecentPreview(const mux::FrameworkElement& anchor);
    void DismissRecentPreview();
    void ScheduleRecentDismiss();
    void CancelRecentDismiss();

    void ScheduleOnUi(std::function<void()> fn);
    void DrainUiQueue();
    void OnFooterHoverChanged(bool hovered);
    void OnFooterClicked();

private:
    LibraryController() = default;
    void BuildUi();
    void BuildCategories();
    void UpdateChromeSurface();
    void MoveSectionHighlight(bool animated);
    void ApplyExpansion(double e);
    void UpdateMountHosts();
    void UnmountHosts();
    void EnsureFooterButton();
    void SyncFooterHitWindow();
    void DestroyFooterHitWindow();
    void PollShortcuts();
    void StartAnimTimer();
    void StopAnimTimer();
    void StepAnimations();
    void CaptureSidebarHostForExpansion();
    void ApplySidebarWidthExpansion(double e);
    void RestoreSidebarHostAfterExpansion();
    void CaptureNativeChildWindows();
    void ShiftNativeChildWindows(double expansion);
    void RestoreNativeChildWindows();
    void RebuildFileList();
    void AppendMoreFileRows();
    void RebuildMediaGrid();
    void AppendMoreMediaTiles();
    void HideWithOptionalDust(const std::vector<LibraryFile>& files, const std::vector<mux::FrameworkElement>& visuals);
    void RefreshHeaderChrome();
    std::string ResolveActiveProfile();
    void ReloadArchiveIfNeeded();

    bool m_initialized = false;
    bool m_expanded = false;
    bool m_closing = false;
    bool m_ownsHost = false;
    bool m_showHidden = false;
    bool m_dustAnimating = false;

    double m_expansion = 0.0;
    double m_animStart = 0.0;
    double m_animTarget = 0.0;
    double m_animBeganMs = 0.0;
    double m_animDurationMs = 380.0;
    bool m_animating = false;

    double m_originalSidebarWidth = 204.0;
    double m_expandedWidth = kDefaultExpandedWidth;
    double m_lastThemeCheckMs = 0.0;
    double m_lastDataPollMs = 0.0;
    wui::Color m_lastAccent{};
    bool m_lastLight = false;
    bool m_hasAccent = false;

    std::string m_profile = "Default";
    std::wstring m_lastSpaceName;
    double m_lastSbActualW = -1.0;
    std::wstring m_section = L"Downloads";
    std::wstring m_customSection;
    std::wstring m_searchQuery;
    int m_filterIndex = 0;
    uint64_t m_archiveGen = 0;

    std::vector<LibraryFile> m_archive;
    std::vector<LibraryFile> m_files;
    std::vector<RowEntry> m_rows;
    size_t m_renderedFileRows = 0;
    size_t m_renderedMediaTiles = 0;
    int m_mediaCols = 2;
    double m_mediaTileW = 160.0;
    double m_mediaTileH = 150.0;
    double m_mediaSpacing = 12.0;
    bool m_appendingRows = false;
    bool m_appendingMedia = false;

    // 60 FPS animation timer (runs ONLY while animating) + search debounce timer
    mux::DispatcherTimer m_animTimer{nullptr};
    mux::DispatcherTimer m_searchTimer{nullptr};
    std::wstring m_pendingSearchQuery;

    // Visual tree handles
    winrt::weak_ref<muxc::Panel> m_mountParent;
    winrt::weak_ref<mux::FrameworkElement> m_sidebarHost;
    winrt::weak_ref<mux::FrameworkElement> m_sidebarRootGrid;
    winrt::weak_ref<mux::FrameworkElement> m_pageHost;
    winrt::weak_ref<muxc::Button> m_footerBtn;
    winrt::weak_ref<mux::Controls::Primitives::Popup> m_recentPopup;

    // Saved sidebar host properties for true sidebar expansion (matches dragging Dia's sidebar)
    struct SavedWidthNode {
        winrt::weak_ref<mux::FrameworkElement> el;
        double origWidth = 0.0;
        double origMinWidth = 0.0;
        double origMaxWidth = 0.0;
    };
    struct SavedColDef {
        muxc::ColumnDefinition col{nullptr};
        mux::GridLength origWidth{};
        double origMinWidth = 0.0;
        double origMaxWidth = 0.0;
    };
    std::vector<SavedWidthNode> m_savedSidebarWidths;
    std::vector<SavedColDef> m_savedSidebarCols;
    muxc::ColumnDefinition m_pendingRestoreCol{nullptr};
    mux::GridLength m_pendingRestoreWidth{};
    int m_pendingRestoreTicks = 0;
    bool m_hasSavedPageMargin = false;
    mux::Thickness m_savedPageHostMargin{};
    double m_pageOrigWidth = 0.0;
    bool m_hasSavedPageWidth = false;
    double m_savedPageFeWidth = 0.0;
    bool m_sidebarExpandedNatively = false;
    bool m_chromeUseTransparentBg = false;
    bool m_loggedExpandResult = false;

    winrt::weak_ref<mux::FrameworkElement> m_sidebarContentHost; // SpacesScrollViewer (faded while Library is open)
    winrt::weak_ref<mux::FrameworkElement> m_sidebarFooterHost;  // SpaceIndicatorsViewport / SpaceSwitcherHost
    bool m_hasSavedContentHost = false;
    double m_savedContentOpacity = 1.0;
    bool m_savedContentHitTest = true;
    bool m_hasSavedFooterHost = false;
    double m_savedFooterOpacity = 1.0;
    bool m_savedFooterHitTest = true;
    double m_pageOrigLeft = 0.0;
    mux::Thickness m_savedPageMargin{};
    muxm::Transform m_savedPageTransform{nullptr};
    double m_savedPageOpacity = 1.0;

    // Saved native Win32 child windows (Chromium + sidebar caption input sink)
    struct SavedChildHwnd {
        HWND hwnd = nullptr;
        RECT origClientRect{};
        bool wasVisible = false;
        bool isSidebarSink = false;
    };
    HWND m_nativeParentHwnd = nullptr;
    std::vector<SavedChildHwnd> m_savedChildren;

    // 0ms layered child click-catcher directly above the WinUI footer icon
    HWND m_footerHitHwnd = nullptr;
    HWND m_footerHitParent = nullptr;
    RECT m_cachedFooterClientRect{};
    bool m_footerHovered = false;
    bool m_recentCardHovered = false;
    mux::DispatcherTimer m_recentDismissTimer{nullptr};
    bool m_footerTrackingLeave = false;
    double m_lastToggleMs = 0.0;
    double m_lastHostH = -1.0;

    // Library drawer UI
    muxc::Grid m_root{nullptr};
    muxc::Canvas m_chromeCanvas{nullptr};
    muxc::Border m_railBg{nullptr};
    muxc::Border m_panelBg{nullptr};
    muxc::Border m_grainOverlay{nullptr};
    mux::Shapes::Path m_curvePath{nullptr};
    mux::Shapes::Path m_curveOutsidePath{nullptr};
    muxc::Border m_sectionHighlight{nullptr};
    muxc::Canvas m_rail{nullptr};
    muxc::Button m_backBtn{nullptr};
    std::vector<std::pair<std::wstring, muxc::Button>> m_categoryBtns;

    muxc::Border m_searchChrome{nullptr};
    muxc::TextBox m_searchBox{nullptr};
    muxc::Button m_filterBtn{nullptr};
    muxc::Button m_refreshBtn{nullptr};
    muxc::Button m_optionsBtn{nullptr};
    muxc::Button m_sectionActionBtn{nullptr};
    std::vector<mux::FrameworkElement> m_customHeaderBtns;

    muxc::ScrollViewer m_listScroll{nullptr};
    muxc::StackPanel m_listPanel{nullptr};
    muxc::ScrollViewer m_mediaScroll{nullptr};
    muxc::Grid m_mediaGrid{nullptr};
    muxc::Border m_customHost{nullptr};
    mux::FrameworkElement m_customContent{nullptr};
    muxc::TextBlock m_emptyText{nullptr};
    muxc::Canvas m_dustCanvas{nullptr};

    double m_highlightCurrentY = 0.0;
    double m_highlightTargetY = 0.0;
    double m_highlightStartY = 0.0;
    double m_highlightAnimBeganMs = 0.0;
    bool m_highlightAnimating = false;
    bool m_highlightPlaced = false;
};

// Module helper exports
mux::FrameworkElement BuildDownloadProgressRing(double progress, bool paused, bool determinate);
mux::FrameworkElement BuildMediaTile(LibraryController* ctrl, const LibraryFile& file, double tileWidth, double tileHeight);
void SpawnDustDissolve(const muxc::Canvas& overlay, const mux::FrameworkElement& target, std::function<void()> onDone);

} // namespace SL
