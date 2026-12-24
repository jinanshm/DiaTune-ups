#include "Easels.h"
#include "../Common/ImageLoader.h"
#include "../SidebarLibrary/Library.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Windows.System.h>

namespace SL {
namespace {

struct EditorState {
    std::shared_ptr<EaselDocument> doc;
    std::string tool = "select"; // select, image, text, oval, rectangle, arrow, pen
    std::array<double, 4> color{0.0, 0.0, 0.0, 1.0};
    bool colorSemantic = true;
    bool shapeOutline = false;
    double strokeWidth = 3.0;

    std::vector<std::string> selection;
    std::vector<EaselSnapGuide> guides;
    bool hasMarquee = false;
    EaselRect marquee{};

    bool dragging = false;
    int resizeHandle = -1; // -1 none/move, 0..7 handles
    EaselPoint dragStart{};
    EaselPoint dragLast{};
    JsonValue::Array dragInitialObjects;
    std::vector<EaselPoint> penSamples;
    JsonValue draftObject;
    bool hasDraft = false;

    std::string editingTextId;
    bool open = false;

    // UI refs
    winrt::weak_ref<muxc::Panel> mountParent;
    muxc::Grid overlay{nullptr};
    muxc::TextBox titleBox{nullptr};
    muxc::Image canvasImage{nullptr};
    muxc::Canvas canvasHost{nullptr};
    muxc::TextBox textEditor{nullptr};
    muxc::Button undoBtn{nullptr};
    muxc::Button redoBtn{nullptr};
    muxc::Button colorBtn{nullptr};
    muxc::Border ctxWell{nullptr};
    muxc::StackPanel contextBar{nullptr};
    std::map<std::string, muxc::Button> toolButtons;

    double zoom = 1.0;

    void RefreshToolButtons() {
        auto acc = AccentColor(overlay);
        for (auto& kv : toolButtons) {
            bool active = (kv.first == tool);
            kv.second.Background(MakeBrush(active ? wui::Color{45, acc.R, acc.G, acc.B} : wui::Color{0, 0, 0, 0}));
            if (auto ic = kv.second.Content().try_as<muxc::FontIcon>()) {
                ic.Foreground(MakeBrush(active ? acc : LabelColor(230)));
            }
        }
        if (colorBtn) {
            auto c = colorSemantic ? LabelColor() :
                wui::Color{255, static_cast<uint8_t>(color[0] * 255), static_cast<uint8_t>(color[1] * 255), static_cast<uint8_t>(color[2] * 255)};
            if (auto tb = colorBtn.Content().try_as<muxc::TextBlock>()) tb.Foreground(MakeBrush(c));
        }
        if (undoBtn) undoBtn.IsEnabled(doc && doc->CanUndo());
        if (redoBtn) redoBtn.IsEnabled(doc && doc->CanRedo());
        RebuildContextBar();
    }

    void Render() {
        if (!doc || !canvasImage) return;
        JsonValue::Array list = dragging && !dragInitialObjects.empty() ? dragInitialObjects : doc->objects();
        if (hasDraft && draftObject.isObject()) list.push_back(draftObject);

        bool dark = !IsLightTheme();
        auto acc = AccentColor(overlay);
        std::array<uint8_t, 4> accBgra = {acc.B, acc.G, acc.R, acc.A};

        int w = 0, h = 0;
        std::vector<uint8_t> bgra;
        double dpr = 1.0;
        try {
            if (overlay && overlay.XamlRoot()) dpr = overlay.XamlRoot().RasterizationScale();
            else if (auto xr = LibraryController::Shared().xamlRoot()) dpr = xr.RasterizationScale();
        } catch (...) {}
        dpr = std::clamp(dpr, 1.0, 3.0);
        double renderScale = dpr * zoom;
        if (RenderEaselToBgra(doc, list, selection, guides, hasMarquee, marquee, dark, accBgra, editingTextId, renderScale, w, h, bgra)) {
            double logW = doc->canvasWidth() * zoom;
            double logH = doc->canvasHeight() * zoom;
            canvasImage.Source(CreateWriteableBitmap(w, h, bgra.data()));
            canvasImage.Stretch(muxm::Stretch::Fill);
            canvasImage.Width(logW);
            canvasImage.Height(logH);
            canvasHost.Width(logW);
            canvasHost.Height(logH);
        }
        if (undoBtn) undoBtn.IsEnabled(doc->CanUndo());
        if (redoBtn) redoBtn.IsEnabled(doc->CanRedo());
    }

    void SaveDoc() {
        if (doc) EaselStore::Shared().Save(doc);
    }

    int HitTestHandle(const JsonValue& obj, EaselPoint p) {
        EaselRect r = EaselObjectRect(obj);
        std::vector<EaselPoint> handles = {
            {r.x - 4, r.y - 4}, {r.midX(), r.y - 4}, {r.maxX() + 4, r.y - 4},
            {r.x - 4, r.midY()},                     {r.maxX() + 4, r.midY()},
            {r.x - 4, r.maxY() + 4}, {r.midX(), r.maxY() + 4}, {r.maxX() + 4, r.maxY() + 4}
        };
        for (size_t i = 0; i < handles.size(); ++i) {
            if (std::fabs(p.x - handles[i].x) <= 9.0 && std::fabs(p.y - handles[i].y) <= 9.0) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    int FindObjectAt(EaselPoint p) {
        if (!doc) return -1;
        const auto& objs = doc->objects();
        int bestIdx = -1;
        double bestZ = -1e18;
        for (size_t i = 0; i < objs.size(); ++i) {
            EaselRect r = EaselObjectRect(objs[i]);
            EaselRect hit{r.x - 6, r.y - 6, r.w + 12, r.h + 12};
            if (hit.contains(p.x, p.y)) {
                double z = objs[i].at("z").asDouble(0.0);
                if (z >= bestZ) { bestZ = z; bestIdx = static_cast<int>(i); }
            }
        }
        return bestIdx;
    }

    void ApplyCurrentColor(JsonValue& obj) {
        obj.set("semanticInk", colorSemantic);
        obj.set("colorAppearance", IsLightTheme() ? "light" : "dark");
        if (!colorSemantic) {
            obj.set("color", JsonValue(JsonValue::Array{color[0], color[1], color[2], color[3]}));
        }
    }

    void BeginInlineText(const std::string& id) {
        if (!doc || !textEditor) return;
        for (const auto& o : doc->objects()) {
            if (o.at("id").asString() == id && o.at("type").asString() == "text") {
                editingTextId = id;
                EaselRect r = EaselObjectRect(o);
                muxc::Canvas::SetLeft(textEditor, r.x);
                muxc::Canvas::SetTop(textEditor, r.y);
                textEditor.Width(std::max(120.0, r.w));
                textEditor.Height(std::max(44.0, r.h));
                textEditor.FontSize(std::clamp(o.at("size").asDouble(24.0), 8.0, 240.0));
                textEditor.FontWeight(o.at("bold").asBool(false) ? winrt::Microsoft::UI::Text::FontWeights::Bold()
                                                                 : winrt::Microsoft::UI::Text::FontWeights::Normal());
                textEditor.Text(Utf8ToWide(o.at("text").asString()));
                textEditor.Visibility(mux::Visibility::Visible);
                textEditor.Focus(mux::FocusState::Programmatic);
                textEditor.SelectAll();
                Render();
                break;
            }
        }
    }

    void EndInlineText() {
        if (editingTextId.empty() || !doc || !textEditor) return;
        std::string id = editingTextId;
        std::wstring newText = textEditor.Text().c_str();
        editingTextId.clear();
        textEditor.Visibility(mux::Visibility::Collapsed);
        auto next = doc->objects();
        bool changed = false;
        for (auto& o : next) {
            if (o.at("id").asString() == id) {
                o.set("text", WideToUtf8(newText));
                o.set("placeholder", false);
                changed = true;
                break;
            }
        }
        if (changed) {
            doc->ReplaceObjects(next, true);
            if (titleBox) titleBox.Text(doc->title());
            SaveDoc();
        }
        Render();
    }

    void DeleteSelection() {
        if (!doc || selection.empty()) return;
        std::set<std::string> del(selection.begin(), selection.end());
        JsonValue::Array next;
        for (const auto& o : doc->objects()) {
            if (!del.count(o.at("id").asString())) next.push_back(o);
        }
        selection.clear();
        doc->ReplaceObjects(next, true);
        SaveDoc();
        RefreshToolButtons();
        Render();
    }

    void BringToFront(bool front) {
        if (!doc || selection.empty()) return;
        auto next = doc->objects();
        double edgeZ = front ? -1e9 : 1e9;
        for (const auto& o : next) {
            double z = o.at("z").asDouble(0.0);
            edgeZ = front ? std::max(edgeZ, z) : std::min(edgeZ, z);
        }
        std::set<std::string> sel(selection.begin(), selection.end());
        double cur = front ? (edgeZ + 1.0) : (edgeZ - 1.0);
        for (auto& o : next) {
            if (sel.count(o.at("id").asString())) {
                o.set("z", cur);
                cur += front ? 1.0 : -1.0;
            }
        }
        doc->ReplaceObjects(next, true);
        SaveDoc();
        Render();
    }

    void PlaceImageFile(const std::wstring& path) {
        if (!doc) return;
        std::string assetId;
        int iw = 0, ih = 0;
        std::wstring err;
        if (!EaselStore::Shared().ImportAssetFile(doc->id(), path, assetId, iw, ih, &err)) {
            HWND owner = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
            MessageBoxW(owner, err.c_str(), L"Couldn\x2019t import image", MB_OK | MB_ICONWARNING);
            return;
        }
        double scale = std::min(1.0, std::min(480.0 / std::max(1, iw), 480.0 / std::max(1, ih)));
        double w = std::max(40.0, iw * scale);
        double h = std::max(40.0, ih * scale);
        double order = static_cast<double>(doc->objects().size() + 1);
        JsonValue obj(JsonValue::Object{});
        obj.set("id", NewUuid());
        obj.set("type", "image");
        obj.set("asset", assetId);
        obj.set("order", order);
        obj.set("z", order);
        obj.set("rect", EaselRectToJson({(doc->canvasWidth() - w) * 0.5, 180.0, w, h}));
        auto next = doc->objects();
        next.push_back(obj);
        doc->ReplaceObjects(next, true);
        selection = {obj.at("id").asString()};
        SaveDoc();
        tool = "select";
        RefreshToolButtons();
        Render();
    }

    void RebuildContextBar() {
        if (!contextBar || !doc) return;
        contextBar.Children().Clear();
        if (selection.size() != 1) {
            contextBar.Visibility(mux::Visibility::Collapsed);
            if (ctxWell) ctxWell.Visibility(mux::Visibility::Collapsed);
            return;
        }
        const JsonValue* sel = nullptr;
        for (const auto& o : doc->objects()) {
            if (o.at("id").asString() == selection.front()) { sel = &o; break; }
        }
        if (!sel) {
            contextBar.Visibility(mux::Visibility::Collapsed);
            if (ctxWell) ctxWell.Visibility(mux::Visibility::Collapsed);
            return;
        }
        std::string type = sel->at("type").asString();
        bool any = false;

        if (type == "text") {
            any = true;
            auto id = sel->at("id").asString();
            auto szMinus = MakeUtilityButton(L"\uE738", L"Smaller text", [this, id]() {
                auto next = doc->objects();
                for (auto& o : next) if (o.at("id").asString() == id) o.set("size", std::max(8.0, o.at("size").asDouble(24.0) - 4.0));
                doc->ReplaceObjects(next, true); SaveDoc(); Render();
            });
            auto szPlus = MakeUtilityButton(L"\uE710", L"Larger text", [this, id]() {
                auto next = doc->objects();
                for (auto& o : next) if (o.at("id").asString() == id) o.set("size", std::min(240.0, o.at("size").asDouble(24.0) + 4.0));
                doc->ReplaceObjects(next, true); SaveDoc(); Render();
            });
            auto boldBtn = MakeUtilityButton(L"\uE8DD", L"Toggle Bold", [this, id]() {
                auto next = doc->objects();
                for (auto& o : next) if (o.at("id").asString() == id) o.set("bold", !o.at("bold").asBool(false));
                doc->ReplaceObjects(next, true); SaveDoc(); Render();
            });
            contextBar.Children().Append(szMinus);
            contextBar.Children().Append(szPlus);
            contextBar.Children().Append(boldBtn);
        } else if (type == "oval" || type == "rectangle" || type == "heart") {
            any = true;
            auto id = sel->at("id").asString();
            auto toggleOutline = MakeUtilityButton(L"\uE739", L"Fill / Outline", [this, id]() {
                auto next = doc->objects();
                for (auto& o : next) if (o.at("id").asString() == id) o.set("outline", !o.at("outline").asBool(false));
                doc->ReplaceObjects(next, true); SaveDoc(); Render();
            });
            contextBar.Children().Append(toggleOutline);
        }

        auto frontBtn = MakeUtilityButton(L"\uE74A", L"Bring to front", [this]() { BringToFront(true); });
        auto backBtn = MakeUtilityButton(L"\uE74B", L"Send to back", [this]() { BringToFront(false); });
        auto delBtn = MakeUtilityButton(L"\uE74D", L"Delete (Del)", [this]() { DeleteSelection(); });
        contextBar.Children().Append(frontBtn);
        contextBar.Children().Append(backBtn);
        contextBar.Children().Append(delBtn);
        auto vis = (any || !selection.empty()) ? mux::Visibility::Visible : mux::Visibility::Collapsed;
        contextBar.Visibility(vis);
        if (ctxWell) ctxWell.Visibility(vis);
    }

    void ShowPalettePopover(const mux::FrameworkElement& anchor) {
        EndInlineText();
        muxc::Border box;
        box.Width(232);
        box.Height(94);
        box.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
        box.Background(MakeBrush(SurfaceColor(250)));
        box.BorderBrush(MakeBrush(LabelColor(36)));
        box.BorderThickness(mux::Thickness{1, 1, 1, 1});
        box.Padding(mux::Thickness{12, 12, 12, 12});

        muxc::Canvas cv;
        auto popup = std::make_shared<mux::Controls::Primitives::Popup>();
        popup->XamlRoot(anchor.XamlRoot());
        popup->IsLightDismissEnabled(true);

        const auto& pal = EaselPalette();
        for (size_t i = 0; i < pal.size(); ++i) {
            const auto& p = pal[i];
            muxc::Button sw;
            sw.Width(24);
            sw.Height(24);
            sw.Padding(mux::Thickness{0, 0, 0, 0});
            sw.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
            sw.BorderThickness(mux::Thickness{1, 1, 1, 1});
            sw.BorderBrush(MakeBrush(100, 128, 128, 128));
            sw.Background(MakeBrush(255, static_cast<uint8_t>(p.rgba[0] * 255),
                                    static_cast<uint8_t>(p.rgba[1] * 255),
                                    static_cast<uint8_t>(p.rgba[2] * 255)));
            muxc::ToolTipService::SetToolTip(sw, winrt::box_value(p.name));
            muxc::Canvas::SetLeft(sw, (i % 6) * 35.0);
            muxc::Canvas::SetTop(sw, (i / 6) * 36.0);
            sw.Click([this, p, popup](auto&&, auto&&) {
                color = p.rgba;
                colorSemantic = false;
                if (doc && !selection.empty()) {
                    std::set<std::string> sel(selection.begin(), selection.end());
                    auto next = doc->objects();
                    bool any = false;
                    for (auto& o : next) {
                        if (sel.count(o.at("id").asString()) && EaselObjectCanColor(o)) {
                            ApplyCurrentColor(o);
                            any = true;
                        }
                    }
                    if (any) { doc->ReplaceObjects(next, true); SaveDoc(); }
                }
                RefreshToolButtons();
                Render();
                popup->IsOpen(false);
            });
            cv.Children().Append(sw);
        }
        box.Child(cv);
        popup->Child(box);
        try {
            auto pt = anchor.TransformToVisual(nullptr).TransformPoint({0, 0});
            popup->HorizontalOffset(std::max(8.0, pt.X - 60.0));
            popup->VerticalOffset(std::max(8.0, pt.Y - 102.0));
        } catch (...) {}
        popup->IsOpen(true);
    }

    void ShowExportMenu(const mux::FrameworkElement& anchor) {
        EndInlineText();
        if (!doc) return;
        HWND owner = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
        muxc::MenuFlyout m;

        muxc::MenuFlyoutItem expEdit;
        expEdit.Text(L"Export Editable Copy (.easel)\x2026");
        expEdit.Click([this, owner](auto&&, auto&&) {
            std::wstring outPath;
            if (SaveFileDialog(owner, doc->title() + L".easel", L"Portable Easel (*.easel)\0*.easel\0", L"easel", outPath)) {
                std::wstring err;
                if (!ExportPortableEaselHtml(doc, true, outPath, &err)) {
                    MessageBoxW(owner, err.c_str(), L"Export failed", MB_OK | MB_ICONWARNING);
                }
            }
        });
        m.Items().Append(expEdit);

        muxc::MenuFlyoutItem expPrev;
        expPrev.Text(L"Export Preview Only (.html)\x2026");
        expPrev.Click([this, owner](auto&&, auto&&) {
            std::wstring outPath;
            if (SaveFileDialog(owner, doc->title() + L".html", L"HTML Preview (*.html)\0*.html\0", L"html", outPath)) {
                std::wstring err;
                if (!ExportPortableEaselHtml(doc, false, outPath, &err)) {
                    MessageBoxW(owner, err.c_str(), L"Export failed", MB_OK | MB_ICONWARNING);
                }
            }
        });
        m.Items().Append(expPrev);

        m.Items().Append(muxc::MenuFlyoutSeparator());

        muxc::MenuFlyoutItem rename;
        rename.Text(L"Rename Easel\x2026");
        rename.Click([this, anchor](auto&&, auto&&) {
            EaselShowRenameDialog(anchor.XamlRoot(), doc, [this]() {
                if (titleBox && doc) titleBox.Text(doc->title());
                Render();
            });
        });
        m.Items().Append(rename);

        muxc::MenuFlyoutItem del;
        del.Text(L"Delete Easel");
        del.Click([this](auto&&, auto&&) {
            std::string id = doc->id();
            EaselCloseEditor();
            EaselStore::Shared().Trash(id);
        });
        m.Items().Append(del);

        m.ShowAt(anchor);
    }
};

static std::unique_ptr<EditorState> g_editor;

muxc::Panel FindEditorMountParent() {
    auto* host = GetHost();
    if (!host || !host->findNodes || !host->nodeObject) return nullptr;
    uint64_t handles[4]{};
    int n = host->findNodes(L"ContentGroup", handles, 4);
    for (int i = 0; i < n; ++i) {
        void* raw = host->nodeObject(handles[i]);
        if (!raw) continue;
        winrt::Windows::Foundation::IInspectable insp{nullptr};
        winrt::attach_abi(insp, raw);
        if (auto p = insp.try_as<muxc::Panel>()) return p;
    }
    return nullptr;
}

} // namespace

bool EaselEditorIsOpen() {
    return g_editor && g_editor->open;
}

void EaselCloseEditor() {
    if (!g_editor) return;
    g_editor->EndInlineText();
    g_editor->SaveDoc();
    if (g_editor->overlay) {
        if (auto p = muxm::VisualTreeHelper::GetParent(g_editor->overlay).try_as<muxc::Panel>()) {
            uint32_t idx = 0;
            if (p.Children().IndexOf(g_editor->overlay, idx)) p.Children().RemoveAt(idx);
        }
    }
    g_editor->open = false;
    g_editor.reset();
}

void EaselOpenEditor(const std::shared_ptr<EaselDocument>& doc) {
    if (!doc) return;
    EaselCloseEditor();
    auto parent = FindEditorMountParent();
    if (!parent) return;

    // Close drawer so the Easel editor fills the full content stage.
    LibraryController::Shared().Close(true);

    g_editor = std::make_unique<EditorState>();
    auto* st = g_editor.get();
    st->doc = doc;
    st->mountParent = parent;
    st->open = true;

    muxc::Grid overlay;
    overlay.Background(MakeBrush(IsLightTheme() ? wui::Color{255, 245, 245, 247} : wui::Color{255, 22, 22, 26}));
    // Leave Dia's top navigation bar & window controls (Minimize/Maximize/Close/Downloads)
    // completely uncovered and clickable above the Easel editor.
    double topChromeH = 40.0;
    if (auto* host = GetHost(); host && host->findNodes && host->nodeObject) {
        uint64_t handles[4]{};
        int n = host->findNodes(L"NavigationChromeHost", handles, 4);
        for (int i = 0; i < n; ++i) {
            void* raw = host->nodeObject(handles[i]);
            if (!raw) continue;
            winrt::Windows::Foundation::IInspectable insp{nullptr};
            winrt::attach_abi(insp, raw);
            if (auto fe = insp.try_as<mux::FrameworkElement>(); fe && fe.ActualHeight() >= 28.0 && fe.ActualHeight() <= 80.0) {
                topChromeH = fe.ActualHeight();
                break;
            }
        }
    }
    overlay.Margin(mux::Thickness{0, topChromeH, 0, 0});
    overlay.CornerRadius(mux::CornerRadius{0, 0, 8, 8});
    muxc::Canvas::SetZIndex(overlay, 950);
    if (auto pg = parent.try_as<muxc::Grid>()) {
        int rows = static_cast<int>(pg.RowDefinitions().Size());
        int cols = static_cast<int>(pg.ColumnDefinitions().Size());
        muxc::Grid::SetRow(overlay, 0);
        muxc::Grid::SetColumn(overlay, 0);
        muxc::Grid::SetRowSpan(overlay, std::max(1, rows));
        muxc::Grid::SetColumnSpan(overlay, std::max(1, cols));
    }
    muxc::RowDefinition r0, r1;
    r0.Height(mux::GridLength{48, mux::GridUnitType::Pixel});
    r1.Height(mux::GridLength{1, mux::GridUnitType::Star});
    overlay.RowDefinitions().Append(r0);
    overlay.RowDefinitions().Append(r1);
    st->overlay = overlay;

    // Top bar
    muxc::Border topBar;
    topBar.Background(MakeBrush(SurfaceColor(235)));
    topBar.BorderBrush(MakeBrush(LabelColor(22)));
    topBar.BorderThickness(mux::Thickness{0, 0, 0, 1});
    muxc::Grid::SetRow(topBar, 0);

    muxc::Grid tbGrid;
    tbGrid.Padding(mux::Thickness{10, 0, 10, 0});
    muxc::ColumnDefinition tc0, tc1, tc2;
    tc0.Width(mux::GridLength{0, mux::GridUnitType::Auto});
    tc1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    tc2.Width(mux::GridLength{0, mux::GridUnitType::Auto});
    tbGrid.ColumnDefinitions().Append(tc0);
    tbGrid.ColumnDefinitions().Append(tc1);
    tbGrid.ColumnDefinitions().Append(tc2);

    auto backBtn = MakeUtilityButton(L"\uE72B", L"Back to Library", []() {
        EaselCloseEditor();
        LibraryController::Shared().Show(true);
    });
    muxc::Grid::SetColumn(backBtn, 0);
    tbGrid.Children().Append(backBtn);

    st->titleBox = muxc::TextBox();
    st->titleBox.Text(doc->title());
    st->titleBox.FontSize(14);
    st->titleBox.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
    st->titleBox.BorderThickness(mux::Thickness{0, 0, 0, 0});
    st->titleBox.Background(MakeBrush(0, 0, 0, 0));
    st->titleBox.HorizontalAlignment(mux::HorizontalAlignment::Center);
    st->titleBox.VerticalAlignment(mux::VerticalAlignment::Center);
    st->titleBox.MaxWidth(400);
    st->titleBox.LostFocus([st](auto&&, auto&&) {
        if (st->doc) { st->doc->Rename(st->titleBox.Text().c_str()); st->SaveDoc(); st->Render(); }
    });
    muxc::Grid::SetColumn(st->titleBox, 1);
    tbGrid.Children().Append(st->titleBox);

    muxc::StackPanel rightCtrls;
    rightCtrls.Orientation(muxc::Orientation::Horizontal);
    rightCtrls.Spacing(4);
    rightCtrls.VerticalAlignment(mux::VerticalAlignment::Center);
    st->undoBtn = MakeUtilityButton(L"\uE7A7", L"Undo (Ctrl+Z)", [st]() {
        if (st->doc && st->doc->Undo()) { st->SaveDoc(); st->Render(); st->RefreshToolButtons(); }
    });
    st->redoBtn = MakeUtilityButton(L"\uE7A6", L"Redo (Ctrl+Y)", [st]() {
        if (st->doc && st->doc->Redo()) { st->SaveDoc(); st->Render(); st->RefreshToolButtons(); }
    });
    auto closeBtn = MakeUtilityButton(L"\uE711", L"Close Easel", []() { EaselCloseEditor(); });
    rightCtrls.Children().Append(st->undoBtn);
    rightCtrls.Children().Append(st->redoBtn);
    rightCtrls.Children().Append(closeBtn);
    muxc::Grid::SetColumn(rightCtrls, 2);
    tbGrid.Children().Append(rightCtrls);

    topBar.Child(tbGrid);
    overlay.Children().Append(topBar);

    // Scrollable canvas area
    muxc::ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    scroll.HorizontalScrollBarVisibility(muxc::ScrollBarVisibility::Auto);
    scroll.Padding(mux::Thickness{24, 24, 24, 96});
    muxc::Grid::SetRow(scroll, 1);

    muxc::Border canvasPaper;
    canvasPaper.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
    canvasPaper.BorderBrush(MakeBrush(LabelColor(30)));
    canvasPaper.BorderThickness(mux::Thickness{1, 1, 1, 1});
    canvasPaper.HorizontalAlignment(mux::HorizontalAlignment::Center);
    canvasPaper.VerticalAlignment(mux::VerticalAlignment::Top);

    st->canvasHost = muxc::Canvas();
    st->canvasHost.Width(doc->canvasWidth());
    st->canvasHost.Height(doc->canvasHeight());
    st->canvasHost.Background(MakeBrush(0, 0, 0, 0));

    st->canvasImage = muxc::Image();
    st->canvasImage.Width(doc->canvasWidth());
    st->canvasImage.Height(doc->canvasHeight());
    st->canvasHost.Children().Append(st->canvasImage);

    st->textEditor = muxc::TextBox();
    st->textEditor.AcceptsReturn(true);
    st->textEditor.TextWrapping(mux::TextWrapping::Wrap);
    st->textEditor.Visibility(mux::Visibility::Collapsed);
    st->textEditor.BorderThickness(mux::Thickness{1, 1, 1, 1});
    st->textEditor.BorderBrush(MakeBrush(AccentColor(overlay)));
    st->textEditor.Background(MakeBrush(ControlBgColor(235)));
    st->textEditor.LostFocus([st](auto&&, auto&&) { st->EndInlineText(); });
    st->canvasHost.Children().Append(st->textEditor);

    canvasPaper.Child(st->canvasHost);
    scroll.Content(canvasPaper);
    overlay.Children().Append(scroll);

    // Canvas pointer interactions
    st->canvasHost.PointerPressed([st](auto&&, auto&& e) {
        if (!st->doc) return;
        st->EndInlineText();
        auto pt = e.GetCurrentPoint(st->canvasHost).Position();
        EaselPoint p{pt.X, pt.Y};
        st->dragStart = st->dragLast = p;
        st->dragging = true;
        st->resizeHandle = -1;
        st->guides.clear();
        st->hasMarquee = false;
        st->hasDraft = false;
        st->penSamples.clear();
        st->canvasHost.CapturePointer(e.Pointer());

        if (st->tool == "select") {
            // Check resize handle on single selection first
            if (st->selection.size() == 1) {
                for (const auto& o : st->doc->objects()) {
                    if (o.at("id").asString() == st->selection.front()) {
                        int h = st->HitTestHandle(o, p);
                        if (h >= 0) {
                            st->resizeHandle = h;
                            st->dragInitialObjects = st->doc->objects();
                            return;
                        }
                        break;
                    }
                }
            }
            int idx = st->FindObjectAt(p);
            if (idx >= 0) {
                std::string hitId = st->doc->objects()[idx].at("id").asString();
                bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                if (shift) {
                    auto it = std::find(st->selection.begin(), st->selection.end(), hitId);
                    if (it != st->selection.end()) st->selection.erase(it);
                    else st->selection.push_back(hitId);
                } else if (std::find(st->selection.begin(), st->selection.end(), hitId) == st->selection.end()) {
                    st->selection = {hitId};
                }
                st->dragInitialObjects = st->doc->objects();
                st->RefreshToolButtons();
                st->Render();
            } else {
                st->selection.clear();
                st->hasMarquee = true;
                st->marquee = {p.x, p.y, 0, 0};
                st->RefreshToolButtons();
                st->Render();
            }
        } else if (st->tool == "text") {
            st->dragging = false;
            double order = static_cast<double>(st->doc->objects().size() + 1);
            auto t = EaselMakeTextObject(L"Text", {p.x, p.y, 220, 44}, static_cast<uint64_t>(order), false);
            st->ApplyCurrentColor(t);
            auto next = st->doc->objects();
            next.push_back(t);
            st->doc->ReplaceObjects(next, true);
            st->selection = {t.at("id").asString()};
            st->tool = "select";
            st->RefreshToolButtons();
            st->BeginInlineText(t.at("id").asString());
        } else if (st->tool == "pen") {
            st->penSamples.push_back(p);
        }
    });

    st->canvasHost.PointerMoved([st](auto&&, auto&& e) {
        if (!st->dragging || !st->doc) return;
        auto pt = e.GetCurrentPoint(st->canvasHost).Position();
        EaselPoint p{pt.X, pt.Y};
        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;

        if (st->tool == "select") {
            if (st->hasMarquee) {
                st->marquee = EaselDragRect(st->dragStart, p, false);
                st->Render();
                return;
            }
            if (st->selection.empty()) return;
            st->dragInitialObjects = st->doc->objects();
            double dx = p.x - st->dragStart.x;
            double dy = p.y - st->dragStart.y;
            if (st->resizeHandle >= 0 && st->selection.size() == 1) {
                for (auto& o : st->dragInitialObjects) {
                    if (o.at("id").asString() == st->selection.front()) {
                        EaselRect r = EaselObjectRect(o);
                        if (st->resizeHandle == 0 || st->resizeHandle == 3 || st->resizeHandle == 5) { r.x += dx; r.w -= dx; }
                        if (st->resizeHandle == 2 || st->resizeHandle == 4 || st->resizeHandle == 7) { r.w += dx; }
                        if (st->resizeHandle == 0 || st->resizeHandle == 1 || st->resizeHandle == 2) { r.y += dy; r.h -= dy; }
                        if (st->resizeHandle == 5 || st->resizeHandle == 6 || st->resizeHandle == 7) { r.h += dy; }
                        if (r.w < 8) r.w = 8;
                        if (r.h < 8) r.h = 8;
                        o = EaselTransformObject(o, r);
                        break;
                    }
                }
            } else {
                std::set<std::string> sel(st->selection.begin(), st->selection.end());
                std::vector<EaselRect> neighbors;
                EaselRect lead{};
                bool hasLead = false;
                for (const auto& o : st->dragInitialObjects) {
                    if (sel.count(o.at("id").asString())) {
                        if (!hasLead) { lead = EaselObjectRect(o); hasLead = true; }
                    } else {
                        neighbors.push_back(EaselObjectRect(o));
                    }
                }
                if (hasLead) {
                    lead.x += dx; lead.y += dy;
                    auto snap = EaselSnapRect(lead, neighbors, st->doc->canvasWidth(), st->doc->canvasHeight(), alt);
                    dx += (snap.rect.x - lead.x);
                    dy += (snap.rect.y - lead.y);
                    st->guides = snap.guides;
                }
                for (auto& o : st->dragInitialObjects) {
                    if (sel.count(o.at("id").asString())) {
                        EaselRect r = EaselObjectRect(o);
                        r.x += dx; r.y += dy;
                        o = EaselTransformObject(o, r);
                    }
                }
            }
            st->Render();
        } else if (st->tool == "oval" || st->tool == "rectangle") {
            EaselRect r = EaselDragRect(st->dragStart, p, shift);
            JsonValue obj(JsonValue::Object{});
            obj.set("id", NewUuid());
            obj.set("type", st->tool);
            obj.set("order", static_cast<double>(st->doc->objects().size() + 1));
            obj.set("z", static_cast<double>(st->doc->objects().size() + 1));
            obj.set("rect", EaselRectToJson(r));
            obj.set("outline", st->shapeOutline);
            obj.set("stroke", st->strokeWidth);
            st->ApplyCurrentColor(obj);
            st->draftObject = std::move(obj);
            st->hasDraft = true;
            st->Render();
        } else if (st->tool == "arrow") {
            EaselPoint end = shift ? EaselStraightEnd(st->dragStart, p) : p;
            EaselRect r = EaselDragRect(st->dragStart, end, false);
            r.w = std::max(1.0, r.w);
            r.h = std::max(1.0, r.h);
            JsonValue obj(JsonValue::Object{});
            obj.set("id", NewUuid());
            obj.set("type", "arrow");
            obj.set("order", static_cast<double>(st->doc->objects().size() + 1));
            obj.set("z", static_cast<double>(st->doc->objects().size() + 1));
            obj.set("rect", EaselRectToJson(r));
            obj.set("points", EaselPointsToJson({st->dragStart, end}));
            obj.set("stroke", st->strokeWidth);
            st->ApplyCurrentColor(obj);
            st->draftObject = std::move(obj);
            st->hasDraft = true;
            st->Render();
        } else if (st->tool == "pen") {
            if (st->penSamples.empty() || std::hypot(p.x - st->penSamples.back().x, p.y - st->penSamples.back().y) >= 2.0) {
                st->penSamples.push_back(p);
                double minX = p.x, maxX = p.x, minY = p.y, maxY = p.y;
                for (const auto& s : st->penSamples) {
                    minX = std::min(minX, s.x); maxX = std::max(maxX, s.x);
                    minY = std::min(minY, s.y); maxY = std::max(maxY, s.y);
                }
                JsonValue obj(JsonValue::Object{});
                obj.set("id", NewUuid());
                obj.set("type", "pen");
                obj.set("order", static_cast<double>(st->doc->objects().size() + 1));
                obj.set("z", static_cast<double>(st->doc->objects().size() + 1));
                obj.set("rect", EaselRectToJson({minX, minY, std::max(1.0, maxX - minX), std::max(1.0, maxY - minY)}));
                obj.set("points", EaselPointsToJson(st->penSamples));
                obj.set("stroke", st->strokeWidth);
                st->ApplyCurrentColor(obj);
                st->draftObject = std::move(obj);
                st->hasDraft = true;
                st->Render();
            }
        }
        st->dragLast = p;
    });

    st->canvasHost.PointerReleased([st](auto&&, auto&& e) {
        if (!st->dragging || !st->doc) return;
        st->canvasHost.ReleasePointerCapture(e.Pointer());
        st->dragging = false;
        st->guides.clear();

        if (st->tool == "select") {
            if (st->hasMarquee) {
                st->hasMarquee = false;
                st->selection.clear();
                for (const auto& o : st->doc->objects()) {
                    if (st->marquee.intersects(EaselObjectRect(o))) {
                        st->selection.push_back(o.at("id").asString());
                    }
                }
            } else if (!st->dragInitialObjects.empty()) {
                st->doc->ReplaceObjects(st->dragInitialObjects, true);
                st->dragInitialObjects.clear();
                st->SaveDoc();
            }
        } else if (st->hasDraft && st->draftObject.isObject()) {
            JsonValue finalObj = st->draftObject;
            st->hasDraft = false;
            // Shift-release or clean pen stroke recognition
            if (st->tool == "pen" && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
                auto rec = EaselRecognizeStroke(st->penSamples);
                if (rec.recognized) {
                    finalObj.set("type", rec.type);
                    finalObj.set("rect", EaselRectToJson(rec.rect));
                    finalObj.set("points", EaselPointsToJson(rec.points));
                    if (rec.type == "oval" || rec.type == "rectangle" || rec.type == "heart") {
                        finalObj.set("outline", true);
                    }
                }
            }
            auto next = st->doc->objects();
            next.push_back(finalObj);
            st->doc->ReplaceObjects(next, true);
            if (st->tool != "pen") {
                st->selection = {finalObj.at("id").asString()};
                st->tool = "select";
            }
            st->SaveDoc();
        }
        st->penSamples.clear();
        st->RefreshToolButtons();
        st->Render();
    });

    st->canvasHost.DoubleTapped([st](auto&&, auto&& e) {
        if (!st->doc) return;
        auto pt = e.GetPosition(st->canvasHost);
        int idx = st->FindObjectAt({pt.X, pt.Y});
        if (idx >= 0 && st->doc->objects()[idx].at("type").asString() == "text") {
            st->BeginInlineText(st->doc->objects()[idx].at("id").asString());
        }
    });

    // Bottom floating toolbar (Editor.m: 7 tools + color well + export well)
    muxc::StackPanel dock;
    dock.Orientation(muxc::Orientation::Horizontal);
    dock.Spacing(8);
    dock.HorizontalAlignment(mux::HorizontalAlignment::Center);
    dock.VerticalAlignment(mux::VerticalAlignment::Bottom);
    dock.Margin(mux::Thickness{16, 0, 16, 16});
    muxc::Grid::SetRow(dock, 1);

    muxc::Border toolbar;
    toolbar.Height(46);
    toolbar.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    toolbar.Background(MakeBrush(SurfaceColor(242)));
    toolbar.BorderBrush(MakeBrush(LabelColor(32)));
    toolbar.BorderThickness(mux::Thickness{1, 1, 1, 1});
    toolbar.Padding(mux::Thickness{5, 0, 5, 0});

    muxc::StackPanel toolRow;
    toolRow.Orientation(muxc::Orientation::Horizontal);
    toolRow.Spacing(4);
    toolRow.VerticalAlignment(mux::VerticalAlignment::Center);

    struct ToolDef { const char* id; const wchar_t* glyph; const wchar_t* tip; };
    static const ToolDef kTools[] = {
        {"select",    L"\uE8B0", L"Select (V)"},
        {"image",     L"\uEB9F", L"Image (I)"},
        {"text",      L"\uE8D2", L"Text (T)"},
        {"oval",      L"\uEA3A", L"Oval (O)"},
        {"rectangle", L"\uE739", L"Rectangle (R)"},
        {"arrow",     L"\uE72A", L"Arrow (A)"},
        {"pen",       L"\uED63", L"Pen (P) \x2014 hold Shift to snap shapes"},
    };
    for (const auto& td : kTools) {
        std::string tid = td.id;
        auto btn = MakeUtilityButton(td.glyph, td.tip, [st, tid]() {
            if (tid == "image") {
                HWND owner = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
                std::vector<std::wstring> paths;
                if (OpenFileDialogForImages(owner, paths) && !paths.empty()) {
                    st->PlaceImageFile(paths.front());
                }
                return;
            }
            st->tool = tid;
            st->RefreshToolButtons();
        });
        btn.Width(36);
        btn.Height(36);
        st->toolButtons[tid] = btn;
        toolRow.Children().Append(btn);
    }
    toolbar.Child(toolRow);
    dock.Children().Append(toolbar);

    // Color well
    muxc::Border colorWell;
    colorWell.Width(46);
    colorWell.Height(46);
    colorWell.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    colorWell.Background(MakeBrush(SurfaceColor(242)));
    colorWell.BorderBrush(MakeBrush(LabelColor(32)));
    colorWell.BorderThickness(mux::Thickness{1, 1, 1, 1});
    st->colorBtn = muxc::Button();
    st->colorBtn.Width(36);
    st->colorBtn.Height(36);
    st->colorBtn.Padding(mux::Thickness{0, 0, 0, 0});
    st->colorBtn.Background(MakeBrush(0, 0, 0, 0));
    st->colorBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    st->colorBtn.HorizontalAlignment(mux::HorizontalAlignment::Center);
    st->colorBtn.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::TextBlock dot;
    dot.Text(L"\u25CF");
    dot.FontSize(22);
    st->colorBtn.Content(dot);
    muxc::ToolTipService::SetToolTip(st->colorBtn, winrt::box_value(L"Drawing color"));
    st->colorBtn.Click([st](auto&&, auto&&) { st->ShowPalettePopover(st->colorBtn); });
    colorWell.Child(st->colorBtn);
    dock.Children().Append(colorWell);

    // Context toolbar (shown ONLY when selecting an object — hide the outer border too!)
    muxc::Border ctxWell;
    ctxWell.Height(46);
    ctxWell.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    ctxWell.Background(MakeBrush(SurfaceColor(242)));
    ctxWell.BorderBrush(MakeBrush(LabelColor(32)));
    ctxWell.BorderThickness(mux::Thickness{1, 1, 1, 1});
    ctxWell.Padding(mux::Thickness{5, 0, 5, 0});
    ctxWell.Visibility(mux::Visibility::Collapsed);
    st->contextBar = muxc::StackPanel();
    st->contextBar.Orientation(muxc::Orientation::Horizontal);
    st->contextBar.Spacing(2);
    st->contextBar.VerticalAlignment(mux::VerticalAlignment::Center);
    st->contextBar.Visibility(mux::Visibility::Collapsed);
    ctxWell.Child(st->contextBar);
    st->ctxWell = ctxWell;
    dock.Children().Append(ctxWell);

    // Export well
    muxc::Border exportWell;
    exportWell.Width(46);
    exportWell.Height(46);
    exportWell.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    exportWell.Background(MakeBrush(SurfaceColor(242)));
    exportWell.BorderBrush(MakeBrush(LabelColor(32)));
    exportWell.BorderThickness(mux::Thickness{1, 1, 1, 1});
    auto expBtn = MakeUtilityButton(L"\uE72D", L"Export or Rename Easel", nullptr);
    expBtn.Width(36);
    expBtn.Height(36);
    expBtn.HorizontalAlignment(mux::HorizontalAlignment::Center);
    expBtn.VerticalAlignment(mux::VerticalAlignment::Center);
    expBtn.Click([st, expBtn](auto&&, auto&&) { st->ShowExportMenu(expBtn); });
    exportWell.Child(expBtn);
    dock.Children().Append(exportWell);

    overlay.Children().Append(dock);
    parent.Children().Append(overlay);

    // Keyboard shortcuts (Ctrl+Z, Ctrl+Y, Delete, V/T/O/R/A/P)
    overlay.KeyDown([st](auto&&, auto&& e) {
        if (!st->editingTextId.empty()) return;
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        auto key = e.Key();
        if (ctrl && key == winrt::Windows::System::VirtualKey::Z) {
            e.Handled(true);
            if (st->doc && st->doc->Undo()) { st->SaveDoc(); st->Render(); st->RefreshToolButtons(); }
        } else if (ctrl && key == winrt::Windows::System::VirtualKey::Y) {
            e.Handled(true);
            if (st->doc && st->doc->Redo()) { st->SaveDoc(); st->Render(); st->RefreshToolButtons(); }
        } else if (key == winrt::Windows::System::VirtualKey::Delete || key == winrt::Windows::System::VirtualKey::Back) {
            e.Handled(true);
            st->DeleteSelection();
        } else if (key == winrt::Windows::System::VirtualKey::V) { st->tool = "select"; st->RefreshToolButtons(); }
        else if (key == winrt::Windows::System::VirtualKey::T) { st->tool = "text"; st->RefreshToolButtons(); }
        else if (key == winrt::Windows::System::VirtualKey::O) { st->tool = "oval"; st->RefreshToolButtons(); }
        else if (key == winrt::Windows::System::VirtualKey::R) { st->tool = "rectangle"; st->RefreshToolButtons(); }
        else if (key == winrt::Windows::System::VirtualKey::A) { st->tool = "arrow"; st->RefreshToolButtons(); }
        else if (key == winrt::Windows::System::VirtualKey::P) { st->tool = "pen"; st->RefreshToolButtons(); }
        else if (ctrl && key == winrt::Windows::System::VirtualKey::V) {
            std::vector<uint8_t> png;
            if (ClipboardReadImagePng(png) && st->doc) {
                std::string assetId; int iw = 0, ih = 0;
                if (EaselStore::Shared().ImportAssetBytes(st->doc->id(), png, L"png", assetId, iw, ih)) {
                    double scale = std::min(1.0, std::min(480.0 / std::max(1, iw), 480.0 / std::max(1, ih)));
                    JsonValue obj(JsonValue::Object{});
                    obj.set("id", NewUuid()); obj.set("type", "image"); obj.set("asset", assetId);
                    obj.set("order", static_cast<double>(st->doc->objects().size() + 1));
                    obj.set("z", static_cast<double>(st->doc->objects().size() + 1));
                    obj.set("rect", EaselRectToJson({120, 180, std::max(40.0, iw * scale), std::max(40.0, ih * scale)}));
                    auto next = st->doc->objects(); next.push_back(obj);
                    st->doc->ReplaceObjects(next, true); st->SaveDoc(); st->Render();
                }
            }
        }
    });

    st->RefreshToolButtons();
    st->Render();
}

void EaselCreateNewAndOpen(const std::string& profile) {
    auto doc = EaselDocument::CreateNew(960.0, 1200.0, profile);
    std::wstring err;
    if (EaselStore::Shared().Save(doc, &err)) {
        EaselOpenEditor(doc);
    } else {
        HWND owner = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
        MessageBoxW(owner, err.c_str(), L"Couldn\x2019t save Easel", MB_OK | MB_ICONWARNING);
    }
}

void EaselShowRenameDialog(const winrt::Microsoft::UI::Xaml::XamlRoot& xamlRoot,
                           const std::shared_ptr<EaselDocument>& doc,
                           std::function<void()> onRenamed) {
    if (!doc) return;
    mux::XamlRoot xr = xamlRoot ? xamlRoot : LibraryController::Shared().xamlRoot();
    if (!xr) return;

    muxc::ContentDialog dlg;
    dlg.XamlRoot(xr);
    dlg.Title(winrt::box_value(L"Rename Easel"));
    dlg.PrimaryButtonText(L"Rename");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(muxc::ContentDialogButton::Primary);
    dlg.RequestedTheme(IsLightTheme() ? mux::ElementTheme::Light : mux::ElementTheme::Dark);

    muxc::StackPanel body;
    body.Spacing(8);
    body.MinWidth(320);

    muxc::TextBlock prompt;
    prompt.Text(L"Enter a name for this Easel:");
    prompt.FontSize(13);
    prompt.Foreground(MakeBrush(SecondaryLabelColor()));
    body.Children().Append(prompt);

    muxc::TextBox input;
    input.Text(doc->title());
    input.PlaceholderText(L"Untitled");
    input.FontSize(14);
    input.MinWidth(300);
    input.SelectAll();
    body.Children().Append(input);

    dlg.Content(body);
    dlg.Opened([input](auto&&, auto&&) {
        input.Focus(mux::FocusState::Programmatic);
        input.SelectAll();
    });

    auto op = dlg.ShowAsync();
    op.Completed([doc, input, onRenamed = std::move(onRenamed)](auto&& asyncInfo, auto&& status) {
        if (status != winrt::Windows::Foundation::AsyncStatus::Completed) return;
        if (asyncInfo.GetResults() == muxc::ContentDialogResult::Primary) {
            std::wstring name = input.Text().c_str();
            doc->Rename(name);
            EaselStore::Shared().Save(doc);
            if (onRenamed) onRenamed();
        }
    });
}

} // namespace SL
