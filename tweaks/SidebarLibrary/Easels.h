#pragma once

#include <functional>
#include <string>
#include <vector>
#include <winrt/Microsoft.UI.Xaml.h>

namespace SidebarLib {

enum class EaselItemKind {
    Rect,
    Ellipse,
    Text,
    Stroke,
    Arrow,
    Image
};

struct EaselPoint {
    double x = 0;
    double y = 0;
};

struct EaselItem {
    std::wstring id;
    EaselItemKind kind = EaselItemKind::Rect;
    double x = 40;
    double y = 40;
    double w = 140;
    double h = 90;
    bool filled = true;
    std::wstring color = L"#FF3B30";
    std::wstring text;       // text content OR image file path
    std::vector<EaselPoint> points;
};

struct EaselDoc {
    std::wstring id;
    std::wstring title;
    uint64_t updatedAt = 0;
    bool trashed = false;
    std::vector<EaselItem> items;
};

class EaselStore {
public:
    static EaselStore& Shared();

    void SetBaseDir(const std::wstring& dir);
    std::vector<EaselDoc> ListEasels(bool includeTrashed = false) const;
    std::vector<EaselDoc> ListTrashed() const;
    bool LoadEasel(const std::wstring& id, EaselDoc& out) const;
    bool SaveEasel(EaselDoc& doc);
    EaselDoc CreateEasel(const std::wstring& title);
    bool DuplicateEasel(const std::wstring& id, EaselDoc& out);
    bool RenameEasel(const std::wstring& id, const std::wstring& newTitle);
    void TrashEasel(const std::wstring& id);
    void RestoreEasel(const std::wstring& id);
    void DeleteEasel(const std::wstring& id);
    bool ExportHtml(const EaselDoc& doc, const std::wstring& htmlPath) const;
    bool ExportEaselFile(const EaselDoc& doc, const std::wstring& destPath) const;
    bool ImportEaselFile(const std::wstring& srcPath, EaselDoc& out);

private:
    std::wstring m_dir;
    std::wstring PathForId(const std::wstring& id) const;
};

winrt::Microsoft::UI::Xaml::FrameworkElement BuildEaselsView(
    const std::wstring& query,
    bool showTrash,
    std::function<void(const std::wstring& easelId)> onOpenEasel,
    std::function<void()> onRefresh);

void OpenEaselEditorOverlay(
    const winrt::Microsoft::UI::Xaml::FrameworkElement& hostRoot,
    const std::wstring& easelId,
    std::function<void()> onClosed);

}  // namespace SidebarLib
