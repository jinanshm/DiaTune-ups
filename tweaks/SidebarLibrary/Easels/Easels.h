#pragma once
// Port of Patches/Easels/Easels.h, Geometry.h, Canvas.h, StoreInternal.h

#include "../Common/Json.h"
#include "../Common/Platform.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>

namespace SL {

struct EaselPoint {
    double x = 0.0;
    double y = 0.0;
};

struct EaselRect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    double maxX() const { return x + w; }
    double maxY() const { return y + h; }
    double midX() const { return x + w * 0.5; }
    double midY() const { return y + h * 0.5; }
    bool contains(double px, double py) const { return px >= x && px <= x + w && py >= y && py <= y + h; }
    bool intersects(const EaselRect& o) const {
        return !(o.x > x + w || o.x + o.w < x || o.y > y + h || o.y + o.h < y);
    }
};

struct EaselSnapGuide {
    int axis = 0; // 0 = vertical (x), 1 = horizontal (y)
    double position = 0.0;
};

struct EaselSnapResult {
    EaselRect rect;
    std::vector<EaselSnapGuide> guides;
};

struct EaselRecognitionResult {
    bool recognized = false;
    std::string type;
    std::vector<EaselPoint> points;
    EaselRect rect{};
};

struct EaselSummary {
    std::string id;
    std::string profile = "Default";
    std::wstring title = L"Untitled";
    double modified = 0.0;
    uint64_t revision = 0;
};

struct EaselPaletteColor {
    std::array<double, 4> rgba;
    const wchar_t* name;
    bool darkCheckmark;
};

// Palette.cpp
const std::vector<EaselPaletteColor>& EaselPalette();
std::array<double, 4> EaselResolveObjectColor(const JsonValue& obj, bool darkTheme);
bool EaselObjectCanColor(const JsonValue& obj);

// Title.cpp
std::wstring EaselDisplayTitle(const std::wstring& title);
std::wstring EaselExtractTitle(const JsonValue::Array& objects);
JsonValue EaselMakeTextObject(const std::wstring& text, const EaselRect& frame, uint64_t order, bool placeholder);
JsonValue EaselPrepareTitleSnapshot(const JsonValue& snapshot);
JsonValue EaselGrowTitle(const JsonValue& obj);

// Validation.cpp
bool EaselIsValidSnapshot(const JsonValue& snapshot);

// Geometry.cpp
EaselRect EaselDragRect(EaselPoint anchor, EaselPoint end, bool square);
EaselPoint EaselStraightEnd(EaselPoint anchor, EaselPoint end);
std::vector<EaselPoint> EaselShapeTemplate(const std::string& type, const EaselRect& bounds);
EaselRect EaselObjectRect(const JsonValue& obj);
JsonValue EaselRectToJson(const EaselRect& r);
JsonValue EaselPointsToJson(const std::vector<EaselPoint>& pts);
std::vector<EaselPoint> EaselJsonToPoints(const JsonValue& arr);
JsonValue EaselTransformObject(const JsonValue& obj, const EaselRect& newFrame);

// Recognition.cpp
EaselRecognitionResult EaselRecognizeStroke(const std::vector<EaselPoint>& points);

// Snapping.cpp
EaselSnapResult EaselSnapRect(const EaselRect& proposed, const std::vector<EaselRect>& neighbors,
                              double canvasW, double canvasH, bool bypass, double radius = 4.0);

// Document.cpp
class EaselDocument {
public:
    explicit EaselDocument(const JsonValue& snapshot);
    static std::shared_ptr<EaselDocument> CreateNew(double width, double height, const std::string& profile);

    const std::string& id() const { return m_id; }
    const std::string& profile() const { return m_profile; }
    void setProfile(const std::string& p) { m_profile = p; }
    double canvasWidth() const { return m_width; }
    double canvasHeight() const { return m_height; }
    uint64_t revision() const { return m_revision; }
    double created() const { return m_created; }
    double modified() const { return m_modified; }
    bool deleted() const { return m_deleted; }
    void setDeleted(bool d) { m_deleted = d; }

    const JsonValue::Array& objects() const { return m_objects; }
    std::wstring title() const { return EaselDisplayTitle(EaselExtractTitle(m_objects)); }

    JsonValue Snapshot() const;
    void ReplaceObjects(const JsonValue::Array& newObjects, bool recordUndo = true);
    void Rename(const std::wstring& newTitle);

    bool CanUndo() const { return !m_undoStack.empty(); }
    bool CanRedo() const { return !m_redoStack.empty(); }
    bool Undo();
    bool Redo();

private:
    std::string m_id;
    std::string m_profile = "Default";
    double m_width = 960.0;
    double m_height = 1200.0;
    double m_created = 0.0;
    double m_modified = 0.0;
    uint64_t m_revision = 0;
    bool m_deleted = false;
    JsonValue::Array m_objects;
    std::vector<JsonValue::Array> m_undoStack;
    std::vector<JsonValue::Array> m_redoStack;
};

// Store.cpp
class EaselStore {
public:
    static EaselStore& Shared();
    explicit EaselStore(const std::wstring& rootDir);

    const std::wstring& rootDir() const { return m_rootDir; }
    std::wstring DocumentDir(const std::string& id) const;
    std::wstring TrashDir(const std::string& id) const;
    std::wstring AssetsDir(const std::string& id) const;
    std::wstring PageUrl(const std::string& id) const;
    std::string IdentifierForUrl(const std::wstring& url) const;

    bool Save(const std::shared_ptr<EaselDocument>& doc, std::wstring* err = nullptr);
    std::shared_ptr<EaselDocument> Load(const std::string& id, std::wstring* err = nullptr);
    std::shared_ptr<EaselDocument> LoadTrashed(const std::string& id, std::wstring* err = nullptr);
    std::vector<EaselSummary> List();
    std::vector<EaselSummary> ListTrashed();
    bool Trash(const std::string& id, std::wstring* err = nullptr);
    bool Restore(const std::string& id, std::wstring* err = nullptr);
    void MaintainTrash();
    void Flush() {}

    // Assets
    bool ImportAssetFile(const std::string& docId, const std::wstring& srcPath,
                         std::string& outAssetId, int& outW, int& outH, std::wstring* err = nullptr);
    bool ImportAssetBytes(const std::string& docId, const std::vector<uint8_t>& bytes, const std::wstring& ext,
                          std::string& outAssetId, int& outW, int& outH, std::wstring* err = nullptr);
    std::wstring FindAssetPath(const std::string& docId, const std::string& assetId) const;

    void SetOnCatalogChanged(std::function<void()> cb) { m_onCatalogChanged = std::move(cb); }
    void NotifyCatalogChanged() { if (m_onCatalogChanged) m_onCatalogChanged(); }

private:
    std::wstring m_rootDir;
    std::function<void()> m_onCatalogChanged;
    mutable std::mutex m_mx;
};

// Portable.cpp
bool ExportPortableEaselHtml(const std::shared_ptr<EaselDocument>& doc, bool editable,
                             const std::wstring& outPath, std::wstring* err = nullptr);
std::shared_ptr<EaselDocument> ImportPortableEaselFile(const std::wstring& path,
                                                       const std::string& profile,
                                                       std::wstring* err = nullptr);

// CanvasDraw.cpp
bool RenderEaselToBgra(const std::shared_ptr<EaselDocument>& doc,
                       const JsonValue::Array& objects,
                       const std::vector<std::string>& selectedIds,
                       const std::vector<EaselSnapGuide>& guides,
                       bool hasMarquee, const EaselRect& marquee,
                       bool darkTheme,
                       const std::array<uint8_t, 4>& accentBgra,
                       const std::string& editingTextId,
                       double scale,
                       int& outW, int& outH, std::vector<uint8_t>& outBgra);

// Editor.cpp
void EaselOpenEditor(const std::shared_ptr<EaselDocument>& doc);
void EaselCloseEditor();
bool EaselEditorIsOpen();
void EaselCreateNewAndOpen(const std::string& profile);
void EaselShowRenameDialog(const winrt::Microsoft::UI::Xaml::XamlRoot& xamlRoot,
                           const std::shared_ptr<EaselDocument>& doc,
                           std::function<void()> onRenamed);

// LibraryProvider.cpp
void EaselsRegisterLibrarySection();

} // namespace SL
