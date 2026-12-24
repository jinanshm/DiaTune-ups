#include "Easels.h"

#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <unordered_map>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>

namespace mux = winrt::Microsoft::UI::Xaml;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;
namespace muxi = winrt::Microsoft::UI::Xaml::Input;
namespace muxm = winrt::Microsoft::UI::Xaml::Media;
namespace muxmi = winrt::Microsoft::UI::Xaml::Media::Imaging;
namespace muxsh = winrt::Microsoft::UI::Xaml::Shapes;

namespace SidebarLib {
namespace {

std::wstring MakeEaselId() {
    static unsigned long s_seq = 1;
    wchar_t buf[64]{};
    swprintf_s(buf, _countof(buf), L"easel-%llu-%lu", GetTickCount64(), s_seq++);
    return buf;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
    return out;
}

std::string JsonEsc(const std::wstring& w) {
    std::string s = WideToUtf8(w);
    std::string out;
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += static_cast<char>(c);
    }
    return out;
}

std::string ReadAllUtf8(const std::wstring& path) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return "";
    DWORD sz = GetFileSize(hf, nullptr);
    std::string out;
    if (sz > 0 && sz < 8 * 1024 * 1024) {
        out.resize(sz);
        DWORD read = 0;
        ReadFile(hf, out.data(), sz, &read, nullptr);
    }
    CloseHandle(hf);
    return out;
}

bool WriteAllUtf8(const std::wstring& path, const std::string& content) {
    std::wstring tmp = path + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(hf, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
    CloseHandle(hf);
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

// Lightweight JSON helpers for .easel files
std::string ExtractJsonString(const std::string& obj, const std::string& key, size_t start = 0) {
    std::string pat = "\"" + key + "\"";
    size_t p = obj.find(pat, start);
    if (p == std::string::npos) return "";
    p = obj.find(':', p + pat.size());
    if (p == std::string::npos) return "";
    p = obj.find('"', p + 1);
    if (p == std::string::npos) return "";
    ++p;
    std::string res;
    while (p < obj.size() && obj[p] != '"') {
        if (obj[p] == '\\' && p + 1 < obj.size()) {
            char n = obj[++p];
            if (n == 'n') res += '\n';
            else if (n == 'r') res += '\r';
            else if (n == 't') res += '\t';
            else res += n;
        } else {
            res += obj[p];
        }
        ++p;
    }
    return res;
}

double ExtractJsonDouble(const std::string& obj, const std::string& key, double defVal = 0.0) {
    std::string pat = "\"" + key + "\"";
    size_t p = obj.find(pat);
    if (p == std::string::npos) return defVal;
    p = obj.find(':', p + pat.size());
    if (p == std::string::npos) return defVal;
    ++p;
    while (p < obj.size() && (obj[p] == ' ' || obj[p] == '\t')) ++p;
    return std::strtod(obj.c_str() + p, nullptr);
}

winrt::Windows::UI::Color ParseHexColor(const std::wstring& hex) {
    if (hex.size() == 7 && hex[0] == L'#') {
        unsigned long v = wcstoul(hex.c_str() + 1, nullptr, 16);
        return winrt::Windows::UI::Color{255,
            static_cast<uint8_t>((v >> 16) & 0xFF),
            static_cast<uint8_t>((v >> 8) & 0xFF),
            static_cast<uint8_t>(v & 0xFF)};
    }
    return winrt::Windows::UI::Color{255, 0x2D, 0xD4, 0xBF};
}

muxm::SolidColorBrush Brush(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return muxm::SolidColorBrush(winrt::Windows::UI::Color{a, r, g, b});
}

std::string SerializeEasel(const EaselDoc& doc) {
    std::string j = "{\n";
    j += "  \"version\": 1,\n";
    j += "  \"id\": \"" + JsonEsc(doc.id) + "\",\n";
    j += "  \"title\": \"" + JsonEsc(doc.title) + "\",\n";
    j += "  \"updatedAt\": " + std::to_string(doc.updatedAt) + ",\n";
    j += "  \"trashed\": " + std::string(doc.trashed ? "true" : "false") + ",\n";
    j += "  \"items\": [";
    for (size_t i = 0; i < doc.items.size(); ++i) {
        const auto& it = doc.items[i];
        if (i > 0) j += ",";
        std::string kind = "rect";
        if (it.kind == EaselItemKind::Ellipse) kind = "ellipse";
        else if (it.kind == EaselItemKind::Text) kind = "text";
        else if (it.kind == EaselItemKind::Stroke) kind = "stroke";
        else if (it.kind == EaselItemKind::Arrow) kind = "arrow";
        else if (it.kind == EaselItemKind::Image) kind = "image";
        j += "\n    {";
        j += "\"id\": \"" + JsonEsc(it.id) + "\", ";
        j += "\"kind\": \"" + kind + "\", ";
        j += "\"x\": " + std::to_string(it.x) + ", ";
        j += "\"y\": " + std::to_string(it.y) + ", ";
        j += "\"w\": " + std::to_string(it.w) + ", ";
        j += "\"h\": " + std::to_string(it.h) + ", ";
        j += "\"filled\": " + std::string(it.filled ? "true" : "false") + ", ";
        j += "\"color\": \"" + JsonEsc(it.color) + "\", ";
        j += "\"text\": \"" + JsonEsc(it.text) + "\"";
        if (!it.points.empty()) {
            j += ", \"points\": [";
            for (size_t pi = 0; pi < it.points.size(); ++pi) {
                if (pi > 0) j += ",";
                j += "[" + std::to_string(it.points[pi].x) + "," + std::to_string(it.points[pi].y) + "]";
            }
            j += "]";
        }
        j += "}";
    }
    j += "\n  ]\n}\n";
    return j;
}

bool ParseEasel(const std::string& raw, EaselDoc& out) {
    if (raw.empty()) return false;
    out = EaselDoc{};
    out.id = Utf8ToWide(ExtractJsonString(raw, "id"));
    out.title = Utf8ToWide(ExtractJsonString(raw, "title"));
    if (out.title.empty()) out.title = L"Untitled Easel";
    out.updatedAt = static_cast<uint64_t>(ExtractJsonDouble(raw, "updatedAt", 0));
    out.trashed = (raw.find("\"trashed\": true") != std::string::npos || raw.find("\"trashed\":true") != std::string::npos);

    size_t itemsPos = raw.find("\"items\"");
    if (itemsPos == std::string::npos) return !out.id.empty();
    size_t arrStart = raw.find('[', itemsPos);
    if (arrStart == std::string::npos) return !out.id.empty();

    size_t pos = arrStart + 1;
    while (pos < raw.size()) {
        size_t objStart = raw.find('{', pos);
        if (objStart == std::string::npos) break;
        // Find matching '}' accounting for strings and nested '['
        int depth = 0;
        bool inStr = false;
        size_t objEnd = objStart;
        for (; objEnd < raw.size(); ++objEnd) {
            char c = raw[objEnd];
            if (c == '"' && (objEnd == 0 || raw[objEnd - 1] != '\\')) inStr = !inStr;
            if (inStr) continue;
            if (c == '{') depth++;
            else if (c == '}') {
                depth--;
                if (depth == 0) break;
            }
        }
        if (objEnd >= raw.size()) break;
        std::string obj = raw.substr(objStart, objEnd - objStart + 1);
        pos = objEnd + 1;

        EaselItem item;
        item.id = Utf8ToWide(ExtractJsonString(obj, "id"));
        std::string kind = ExtractJsonString(obj, "kind");
        if (kind == "ellipse") item.kind = EaselItemKind::Ellipse;
        else if (kind == "text") item.kind = EaselItemKind::Text;
        else if (kind == "stroke") item.kind = EaselItemKind::Stroke;
        else if (kind == "arrow") item.kind = EaselItemKind::Arrow;
        else if (kind == "image") item.kind = EaselItemKind::Image;
        else item.kind = EaselItemKind::Rect;
        item.filled = (obj.find("\"filled\": false") == std::string::npos && obj.find("\"filled\":false") == std::string::npos);
        item.x = ExtractJsonDouble(obj, "x", 40);
        item.y = ExtractJsonDouble(obj, "y", 40);
        item.w = ExtractJsonDouble(obj, "w", 120);
        item.h = ExtractJsonDouble(obj, "h", 80);
        std::wstring col = Utf8ToWide(ExtractJsonString(obj, "color"));
        if (!col.empty()) item.color = col;
        item.text = Utf8ToWide(ExtractJsonString(obj, "text"));

        size_t ptsPos = obj.find("\"points\"");
        if (ptsPos != std::string::npos) {
            size_t pArr = obj.find('[', ptsPos);
            if (pArr != std::string::npos) {
                size_t pCur = pArr + 1;
                while (pCur < obj.size()) {
                    size_t pairStart = obj.find('[', pCur);
                    size_t arrEnd = obj.find(']', pCur);
                    if (pairStart == std::string::npos || (arrEnd != std::string::npos && arrEnd < pairStart)) break;
                    size_t comma = obj.find(',', pairStart);
                    size_t pairEnd = obj.find(']', pairStart);
                    if (comma == std::string::npos || pairEnd == std::string::npos) break;
                    double px = std::strtod(obj.c_str() + pairStart + 1, nullptr);
                    double py = std::strtod(obj.c_str() + comma + 1, nullptr);
                    item.points.push_back({px, py});
                    pCur = pairEnd + 1;
                }
            }
        }
        if (item.id.empty()) item.id = MakeEaselId();
        out.items.push_back(std::move(item));
    }
    return true;
}

}  // namespace

EaselStore& EaselStore::Shared() {
    static EaselStore s_instance;
    return s_instance;
}

void EaselStore::SetBaseDir(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
    m_dir = dir + L"\\easels";
    CreateDirectoryW(m_dir.c_str(), nullptr);
}

std::wstring EaselStore::PathForId(const std::wstring& id) const {
    return m_dir + L"\\" + id + L".easel";
}

std::vector<EaselDoc> EaselStore::ListEasels(bool includeTrashed) const {
    std::vector<EaselDoc> out;
    if (m_dir.empty()) return out;
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((m_dir + L"\\*.easel").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            EaselDoc doc;
            if (ParseEasel(ReadAllUtf8(m_dir + L"\\" + fd.cFileName), doc)) {
                if (doc.id.empty()) {
                    std::wstring fn = fd.cFileName;
                    size_t dot = fn.rfind(L'.');
                    doc.id = (dot == std::string::npos) ? fn : fn.substr(0, dot);
                }
                if (includeTrashed || !doc.trashed) {
                    out.push_back(std::move(doc));
                }
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    std::sort(out.begin(), out.end(), [](const EaselDoc& a, const EaselDoc& b) {
        return a.updatedAt > b.updatedAt;
    });
    return out;
}

std::vector<EaselDoc> EaselStore::ListTrashed() const {
    std::vector<EaselDoc> out;
    for (auto& d : ListEasels(true)) {
        if (d.trashed) out.push_back(std::move(d));
    }
    return out;
}

bool EaselStore::LoadEasel(const std::wstring& id, EaselDoc& out) const {
    return ParseEasel(ReadAllUtf8(PathForId(id)), out);
}

bool EaselStore::SaveEasel(EaselDoc& doc) {
    if (doc.id.empty()) doc.id = MakeEaselId();
    doc.updatedAt = GetTickCount64();
    return WriteAllUtf8(PathForId(doc.id), SerializeEasel(doc));
}

EaselDoc EaselStore::CreateEasel(const std::wstring& title) {
    EaselDoc doc;
    doc.id = MakeEaselId();
    doc.title = title.empty() ? L"Untitled Easel" : title;
    SaveEasel(doc);
    return doc;
}

bool EaselStore::DuplicateEasel(const std::wstring& id, EaselDoc& out) {
    if (!LoadEasel(id, out)) return false;
    out.id = MakeEaselId();
    out.title += L" (Copy)";
    return SaveEasel(out);
}

bool EaselStore::RenameEasel(const std::wstring& id, const std::wstring& newTitle) {
    EaselDoc doc;
    if (!LoadEasel(id, doc)) return false;
    doc.title = newTitle.empty() ? L"Untitled Easel" : newTitle;
    return SaveEasel(doc);
}

void EaselStore::TrashEasel(const std::wstring& id) {
    EaselDoc doc;
    if (!LoadEasel(id, doc)) return;
    doc.trashed = true;
    SaveEasel(doc);
}

void EaselStore::RestoreEasel(const std::wstring& id) {
    EaselDoc doc;
    if (!LoadEasel(id, doc)) return;
    doc.trashed = false;
    SaveEasel(doc);
}

void EaselStore::DeleteEasel(const std::wstring& id) {
    DeleteFileW(PathForId(id).c_str());
}

bool EaselStore::ExportEaselFile(const EaselDoc& doc, const std::wstring& destPath) const {
    return WriteAllUtf8(destPath, SerializeEasel(doc));
}

bool EaselStore::ImportEaselFile(const std::wstring& srcPath, EaselDoc& out) {
    if (!ParseEasel(ReadAllUtf8(srcPath), out)) return false;
    out.id = MakeEaselId();
    return SaveEasel(out);
}

bool EaselStore::ExportHtml(const EaselDoc& doc, const std::wstring& htmlPath) const {
    std::string html = "<!DOCTYPE html><html><head><meta charset='utf-8'><title>" +
        JsonEsc(doc.title) + "</title><style>"
        "body{margin:0;background:#141418;color:#f4f4f6;font-family:'Segoe UI',sans-serif;}"
        ".bar{padding:14px 20px;border-bottom:1px solid #2a2a32;font-weight:600;}"
        ".board{position:relative;width:100vw;height:calc(100vh - 50px);overflow:auto;}"
        "</style></head><body><div class='bar'>" + WideToUtf8(doc.title) +
        "</div><div class='board'><svg width='1600' height='1000' xmlns='http://www.w3.org/2000/svg'>";
    for (const auto& it : doc.items) {
        std::string col = WideToUtf8(it.color);
        if (it.kind == EaselItemKind::Rect) {
            html += "<rect x='" + std::to_string(it.x) + "' y='" + std::to_string(it.y) +
                    "' width='" + std::to_string(it.w) + "' height='" + std::to_string(it.h) +
                    "' rx='8' fill='" + col + "33' stroke='" + col + "' stroke-width='2'/>";
        } else if (it.kind == EaselItemKind::Ellipse) {
            double cx = it.x + it.w * 0.5, cy = it.y + it.h * 0.5;
            html += "<ellipse cx='" + std::to_string(cx) + "' cy='" + std::to_string(cy) +
                    "' rx='" + std::to_string(it.w * 0.5) + "' ry='" + std::to_string(it.h * 0.5) +
                    "' fill='" + col + "33' stroke='" + col + "' stroke-width='2'/>";
        } else if (it.kind == EaselItemKind::Text) {
            html += "<text x='" + std::to_string(it.x) + "' y='" + std::to_string(it.y + 18) +
                    "' fill='" + col + "' font-size='16'>" + WideToUtf8(it.text) + "</text>";
        } else if (it.kind == EaselItemKind::Stroke && it.points.size() >= 2) {
            html += "<polyline fill='none' stroke='" + col + "' stroke-width='3' stroke-linecap='round' points='";
            for (const auto& pt : it.points) {
                html += std::to_string(pt.x) + "," + std::to_string(pt.y) + " ";
            }
            html += "'/>";
        }
    }
    html += "</svg></div></body></html>";
    return WriteAllUtf8(htmlPath, html);
}

static bool EaselTitleMatches(const std::wstring& title, const std::wstring& query) {
    if (query.empty()) return true;
    auto it = std::search(title.begin(), title.end(), query.begin(), query.end(),
        [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != title.end();
}

mux::FrameworkElement BuildEaselsView(
    const std::wstring& query,
    bool showTrash,
    std::function<void(const std::wstring& easelId)> onOpenEasel,
    std::function<void()> onRefresh) {
    auto all = showTrash ? EaselStore::Shared().ListTrashed() : EaselStore::Shared().ListEasels(false);
    std::vector<EaselDoc> easels;
    for (auto& d : all) {
        if (EaselTitleMatches(d.title, query)) easels.push_back(std::move(d));
    }

    if (easels.empty()) {
        muxc::StackPanel emptyWrap;
        emptyWrap.HorizontalAlignment(mux::HorizontalAlignment::Center);
        emptyWrap.VerticalAlignment(mux::VerticalAlignment::Center);
        emptyWrap.Spacing(12);
        emptyWrap.Margin(mux::Thickness{24, 60, 24, 24});

        muxc::FontIcon ic;
        ic.Glyph(L"\uE70F");
        ic.FontSize(32);
        ic.Foreground(Brush(255, 160, 160, 170));
        ic.HorizontalAlignment(mux::HorizontalAlignment::Center);
        emptyWrap.Children().Append(ic);

        muxc::TextBlock empty;
        empty.Text(!query.empty() ? L"No matching Easels"
                   : showTrash    ? L"No recently deleted Easels."
                                  : L"No Easels yet. Collect images, text and drawings in your first board.");
        empty.FontSize(13);
        empty.TextAlignment(mux::TextAlignment::Center);
        empty.TextWrapping(mux::TextWrapping::Wrap);
        empty.Foreground(Brush(255, 160, 160, 170));
        emptyWrap.Children().Append(empty);

        if (query.empty() && !showTrash) {
            muxc::Button newBtn;
            newBtn.Content(winrt::box_value(L"New Easel"));
            newBtn.HorizontalAlignment(mux::HorizontalAlignment::Center);
            newBtn.Click([onOpenEasel, onRefresh](auto&&, auto&&) {
                auto list = EaselStore::Shared().ListEasels(false);
                std::wstring title = L"Easel " + std::to_wstring(list.size() + 1);
                auto doc = EaselStore::Shared().CreateEasel(title);
                if (onRefresh) onRefresh();
                if (onOpenEasel) onOpenEasel(doc.id);
            });
            emptyWrap.Children().Append(newBtn);
        }
        return emptyWrap;
    }

    // 2-column card grid matching LibraryContent.m & LibraryCard.m
    muxc::Grid grid;
    grid.ColumnSpacing(12);
    grid.RowSpacing(12);
    grid.Padding(mux::Thickness{4, 4, 4, 8});
    muxc::ColumnDefinition col0, col1;
    col0.Width(mux::GridLength{1, mux::GridUnitType::Star});
    col1.Width(mux::GridLength{1, mux::GridUnitType::Star});
    grid.ColumnDefinitions().Append(col0);
    grid.ColumnDefinitions().Append(col1);

    size_t rows = (easels.size() + 1) / 2;
    for (size_t r = 0; r < rows; ++r) {
        muxc::RowDefinition rd;
        rd.Height(mux::GridLengthHelper::Auto());
        grid.RowDefinitions().Append(rd);
    }

    for (size_t idx = 0; idx < easels.size(); ++idx) {
        const auto& doc = easels[idx];
        std::wstring eid = doc.id;

        muxc::Button cardBtn;
        cardBtn.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
        cardBtn.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
        cardBtn.VerticalContentAlignment(mux::VerticalAlignment::Stretch);
        cardBtn.Height(156);
        cardBtn.Padding(mux::Thickness{14, 14, 14, 14});
        cardBtn.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
        cardBtn.Background(Brush(245, 255, 255, 255));
        cardBtn.BorderThickness(mux::Thickness{1, 1, 1, 1});
        cardBtn.BorderBrush(Brush(40, 0, 0, 0));

        muxc::Grid inner;
        muxc::RowDefinition ir0, ir1, ir2;
        ir0.Height(mux::GridLength{1, mux::GridUnitType::Star});
        ir1.Height(mux::GridLengthHelper::Auto());
        ir2.Height(mux::GridLengthHelper::Auto());
        inner.RowDefinitions().Append(ir0);
        inner.RowDefinitions().Append(ir1);
        inner.RowDefinitions().Append(ir2);

        muxc::FontIcon mark;
        mark.Glyph(L"\uE70F");
        mark.FontSize(20);
        mark.Foreground(muxm::SolidColorBrush(ParseHexColor(L"#2DD4BF")));
        mark.VerticalAlignment(mux::VerticalAlignment::Bottom);
        mark.Margin(mux::Thickness{0, 0, 0, 8});
        muxc::Grid::SetRow(mark, 0);
        inner.Children().Append(mark);

        muxc::TextBlock title;
        title.Text(doc.title);
        title.FontSize(16);
        title.FontWeight(winrt::Windows::UI::Text::FontWeight{600});
        title.Foreground(Brush(255, 24, 24, 28));
        title.TextTrimming(mux::TextTrimming::CharacterEllipsis);
        muxc::Grid::SetRow(title, 1);
        inner.Children().Append(title);

        muxc::TextBlock sub;
        sub.Text(showTrash ? L"Deleted \u2022 Right-click to restore"
                           : std::to_wstring(doc.items.size()) + L" item(s)");
        sub.FontSize(11);
        sub.Foreground(Brush(255, 110, 115, 125));
        muxc::Grid::SetRow(sub, 2);
        inner.Children().Append(sub);

        cardBtn.Content(inner);

        if (!showTrash) {
            cardBtn.Click([eid, onOpenEasel](auto&&, auto&&) {
                if (onOpenEasel) onOpenEasel(eid);
            });
        }

        // Right-click context menu matching LibraryCard.m
        muxc::MenuFlyout menu;
        if (showTrash) {
            muxc::MenuFlyoutItem res;
            res.Text(L"Restore Easel");
            res.Click([eid, onRefresh](auto&&, auto&&) {
                EaselStore::Shared().RestoreEasel(eid);
                if (onRefresh) onRefresh();
            });
            menu.Items().Append(res);

            muxc::MenuFlyoutItem perm;
            perm.Text(L"Delete Permanently");
            perm.Click([eid, onRefresh](auto&&, auto&&) {
                EaselStore::Shared().DeleteEasel(eid);
                if (onRefresh) onRefresh();
            });
            menu.Items().Append(perm);
        } else {
            muxc::MenuFlyoutItem dup;
            dup.Text(L"Duplicate Easel");
            dup.Click([eid, onRefresh](auto&&, auto&&) {
                EaselDoc copy;
                EaselStore::Shared().DuplicateEasel(eid, copy);
                if (onRefresh) onRefresh();
            });
            menu.Items().Append(dup);

            muxc::MenuFlyoutItem expHtml;
            expHtml.Text(L"Export Preview HTML");
            expHtml.Click([eid](auto&&, auto&&) {
                EaselDoc d;
                if (EaselStore::Shared().LoadEasel(eid, d)) {
                    wchar_t tmp[MAX_PATH]{};
                    GetTempPathW(_countof(tmp), tmp);
                    std::wstring p = std::wstring(tmp) + d.id + L".html";
                    if (EaselStore::Shared().ExportHtml(d, p)) {
                        ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                }
            });
            menu.Items().Append(expHtml);

            muxc::MenuFlyoutItem del;
            del.Text(L"Delete Easel");
            del.Click([eid, onRefresh](auto&&, auto&&) {
                EaselStore::Shared().TrashEasel(eid);
                if (onRefresh) onRefresh();
            });
            menu.Items().Append(del);
        }
        cardBtn.ContextFlyout(menu);

        muxc::Grid::SetColumn(cardBtn, static_cast<int>(idx % 2));
        muxc::Grid::SetRow(cardBtn, static_cast<int>(idx / 2));
        grid.Children().Append(cardBtn);
    }

    return grid;
}

void OpenEaselEditorOverlay(
    const mux::FrameworkElement& hostRoot,
    const std::wstring& easelId,
    std::function<void()> onClosed) {
    auto panel = hostRoot.try_as<muxc::Panel>();
    if (!panel) return;

    // Remove any existing easel editor overlay
    for (uint32_t i = 0; i < panel.Children().Size(); ++i) {
        if (auto fe = panel.Children().GetAt(i).try_as<mux::FrameworkElement>()) {
            if (fe.Name() == L"DiaTweaksEaselEditor") {
                panel.Children().RemoveAt(i);
                break;
            }
        }
    }

    struct EditorState {
        EaselDoc doc;
        std::wstring tool = L"select";  // "select", "text", "ellipse", "rect", "arrow", "draw"
        bool filled = true;             // outline vs filled for Circle & Square
        std::wstring color = L"#FF3B30";
        std::wstring selectedId;
        bool dragging = false;
        double startX = 0, startY = 0;
        double itemOrigX = 0, itemOrigY = 0;
        double lastPtX = 0, lastPtY = 0;

        // Incremental rendering maps (avoids clearing/rebuilding canvas on PointerMoved!)
        std::unordered_map<std::wstring, mux::UIElement> elementMap;
        std::unordered_map<std::wstring, muxmi::BitmapImage> imageCache;
        mux::UIElement activeEl{nullptr};
        muxsh::Polyline activePoly{nullptr};
        muxsh::Polyline activeArrowHead{nullptr};
        muxsh::Line activeArrowLine{nullptr};
        std::function<void()> refreshToolHighlight;
    };
    auto st = std::make_shared<EditorState>();
    if (!EaselStore::Shared().LoadEasel(easelId, st->doc)) return;

    // Seamless full white canvas covering the right-hand page area (matching macOS img 2)
    muxc::Border surface;
    surface.Name(L"DiaTweaksEaselEditor");
    surface.RequestedTheme(mux::ElementTheme::Light);
    surface.Background(Brush(255, 255, 255, 255));
    surface.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    surface.VerticalAlignment(mux::VerticalAlignment::Stretch);
    surface.CornerRadius(mux::CornerRadius{0, 0, 0, 0});
    surface.Margin(mux::Thickness{0, 0, 0, 0});

    // Anchor into the page column (Column 1+) and span ALL rows
    if (auto rg = panel.try_as<muxc::Grid>()) {
        int rows = static_cast<int>(rg.RowDefinitions().Size());
        int cols = static_cast<int>(rg.ColumnDefinitions().Size());
        muxc::Grid::SetRow(surface, 0);
        muxc::Grid::SetRowSpan(surface, rows > 0 ? rows : 1);
        if (cols >= 2) {
            muxc::Grid::SetColumn(surface, 1);
            muxc::Grid::SetColumnSpan(surface, cols - 1);
        } else {
            muxc::Grid::SetColumn(surface, 0);
            muxc::Grid::SetColumnSpan(surface, 1);
        }
    }
    muxc::Canvas::SetZIndex(surface, 2000);

    muxc::Grid layout;
    layout.IsTabStop(true);

    // Interactive full-bleed white canvas
    muxc::Canvas canvas;
    canvas.Background(Brush(255, 255, 255, 255));
    canvas.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    canvas.VerticalAlignment(mux::VerticalAlignment::Stretch);
    layout.Children().Append(canvas);

    // Separate overlay canvas strictly for the selection box & corner handles
    muxc::Canvas selLayer;
    selLayer.IsHitTestVisible(false);
    selLayer.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
    selLayer.VerticalAlignment(mux::VerticalAlignment::Stretch);
    layout.Children().Append(selLayer);

    // Centered bold title at the top ("Untitled") matching macOS
    muxc::TextBox titleBox;
    titleBox.Text(st->doc.title.empty() ? L"Untitled" : st->doc.title);
    titleBox.FontSize(28);
    titleBox.FontWeight(winrt::Windows::UI::Text::FontWeight{700});
    titleBox.Foreground(Brush(255, 28, 28, 30));
    titleBox.Background(Brush(0, 0, 0, 0));
    titleBox.BorderThickness(mux::Thickness{0, 0, 0, 0});
    titleBox.Padding(mux::Thickness{10, 2, 10, 2});
    titleBox.HorizontalAlignment(mux::HorizontalAlignment::Center);
    titleBox.VerticalAlignment(mux::VerticalAlignment::Top);
    titleBox.TextAlignment(mux::TextAlignment::Center);
    titleBox.Margin(mux::Thickness{0, 24, 0, 0});
    titleBox.MinWidth(160);
    titleBox.LostFocus([st](auto&& sender, auto&&) {
        if (auto tb = sender.try_as<muxc::TextBox>()) {
            std::wstring t(tb.Text());
            if (t.empty()) t = L"Untitled";
            if (t != st->doc.title) {
                st->doc.title = t;
                tb.Text(t);
                EaselStore::Shared().SaveEasel(st->doc);
            }
        }
    });
    titleBox.KeyDown([st](auto&& sender, muxi::KeyRoutedEventArgs const& e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter) {
            if (auto tb = sender.try_as<muxc::TextBox>()) {
                std::wstring t(tb.Text());
                if (!t.empty()) {
                    st->doc.title = t;
                    EaselStore::Shared().SaveEasel(st->doc);
                }
            }
            e.Handled(true);
        }
    });
    layout.Children().Append(titleBox);

    auto updateArrowHead = [](muxsh::Polyline const& headPoly, double x1, double y1, double x2, double y2) {
        double dx = x2 - x1;
        double dy = y2 - y1;
        double len = std::hypot(dx, dy);
        muxm::PointCollection pts;
        if (len >= 2.0) {
            double angle = std::atan2(dy, dx);
            double head = std::min(len * 0.4, 14.0);
            constexpr double kPi = 3.14159265358979323846;
            double r1 = angle + kPi / 6.0;
            double r2 = angle - kPi / 6.0;
            pts.Append(winrt::Windows::Foundation::Point{static_cast<float>(x2 - head * std::cos(r1)), static_cast<float>(y2 - head * std::sin(r1))});
            pts.Append(winrt::Windows::Foundation::Point{static_cast<float>(x2), static_cast<float>(y2)});
            pts.Append(winrt::Windows::Foundation::Point{static_cast<float>(x2 - head * std::cos(r2)), static_cast<float>(y2 - head * std::sin(r2))});
        }
        headPoly.Points(pts);
    };

    auto updateSelectionOverlay = [st, selLayer]() {
        selLayer.Children().Clear();
        if (st->selectedId.empty()) return;
        for (const auto& it : st->doc.items) {
            if (it.id != st->selectedId) continue;
            double x = it.x, y = it.y, w = std::max(12.0, it.w), h = std::max(12.0, it.h);
            if (it.kind == EaselItemKind::Arrow) {
                x = std::min(it.x, it.x + it.w);
                y = std::min(it.y, it.y + it.h);
                w = std::max(12.0, std::abs(it.w));
                h = std::max(12.0, std::abs(it.h));
            } else if (it.kind == EaselItemKind::Stroke && !it.points.empty()) {
                double minX = it.points[0].x, maxX = minX, minY = it.points[0].y, maxY = minY;
                for (const auto& p : it.points) {
                    minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
                    minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
                }
                x = minX; y = minY; w = std::max(12.0, maxX - minX); h = std::max(12.0, maxY - minY);
            }
            muxsh::Rectangle box;
            box.Width(w + 8);
            box.Height(h + 8);
            box.Stroke(Brush(255, 0, 122, 255));
            box.StrokeThickness(1.25);
            box.Fill(Brush(0, 0, 0, 0));
            muxc::Canvas::SetLeft(box, x - 4);
            muxc::Canvas::SetTop(box, y - 4);
            selLayer.Children().Append(box);

            // 4 corner handles matching macOS CanvasDraw.m
            const double hx[4] = {x - 4, x + w + 4, x - 4, x + w + 4};
            const double hy[4] = {y - 4, y - 4, y + h + 4, y + h + 4};
            for (int k = 0; k < 4; ++k) {
                muxsh::Rectangle handle;
                handle.Width(7);
                handle.Height(7);
                handle.Fill(Brush(255, 0, 122, 255));
                handle.Stroke(Brush(255, 255, 255, 255));
                handle.StrokeThickness(1.0);
                muxc::Canvas::SetLeft(handle, hx[k] - 3.5);
                muxc::Canvas::SetTop(handle, hy[k] - 3.5);
                selLayer.Children().Append(handle);
            }
            break;
        }
    };

    auto createItemElement = [st, updateArrowHead](const EaselItem& it) -> mux::UIElement {
        auto col = ParseHexColor(it.color);
        if (it.kind == EaselItemKind::Rect) {
            muxsh::Rectangle rect;
            rect.Width(std::max(12.0, it.w));
            rect.Height(std::max(12.0, it.h));
            rect.RadiusX(4);
            rect.RadiusY(4);
            if (it.filled) {
                rect.Fill(muxm::SolidColorBrush(col));
                rect.StrokeThickness(0.0);
            } else {
                rect.Fill(Brush(0, 0, 0, 0));
                rect.Stroke(muxm::SolidColorBrush(col));
                rect.StrokeThickness(2.5);
            }
            muxc::Canvas::SetLeft(rect, it.x);
            muxc::Canvas::SetTop(rect, it.y);
            return rect;
        } else if (it.kind == EaselItemKind::Ellipse) {
            muxsh::Ellipse ell;
            ell.Width(std::max(12.0, it.w));
            ell.Height(std::max(12.0, it.h));
            if (it.filled) {
                ell.Fill(muxm::SolidColorBrush(col));
                ell.StrokeThickness(0.0);
            } else {
                ell.Fill(Brush(0, 0, 0, 0));
                ell.Stroke(muxm::SolidColorBrush(col));
                ell.StrokeThickness(2.5);
            }
            muxc::Canvas::SetLeft(ell, it.x);
            muxc::Canvas::SetTop(ell, it.y);
            return ell;
        } else if (it.kind == EaselItemKind::Text) {
            muxc::TextBlock tb;
            tb.Text(it.text.empty() ? L"Text" : it.text);
            tb.FontSize(22);
            tb.Foreground(muxm::SolidColorBrush(col));
            muxc::Canvas::SetLeft(tb, it.x);
            muxc::Canvas::SetTop(tb, it.y);
            return tb;
        } else if (it.kind == EaselItemKind::Image && !it.text.empty()) {
            muxc::Image img;
            img.Width(std::max(80.0, it.w));
            img.Height(std::max(80.0, it.h));
            img.Stretch(muxm::Stretch::UniformToFill);
            auto itCache = st->imageCache.find(it.text);
            if (itCache != st->imageCache.end()) {
                img.Source(itCache->second);
            } else {
                muxmi::BitmapImage bmp;
                bmp.UriSource(winrt::Windows::Foundation::Uri(L"file:///" + it.text));
                st->imageCache[it.text] = bmp;
                img.Source(bmp);
            }
            muxc::Canvas::SetLeft(img, it.x);
            muxc::Canvas::SetTop(img, it.y);
            return img;
        } else if (it.kind == EaselItemKind::Arrow) {
            muxc::Canvas grp;
            muxsh::Line line;
            line.X1(it.x);
            line.Y1(it.y);
            line.X2(it.x + it.w);
            line.Y2(it.y + it.h);
            line.Stroke(muxm::SolidColorBrush(col));
            line.StrokeThickness(3.0);
            line.StrokeStartLineCap(muxm::PenLineCap::Round);
            line.StrokeEndLineCap(muxm::PenLineCap::Round);
            muxsh::Polyline head;
            head.Stroke(muxm::SolidColorBrush(col));
            head.StrokeThickness(3.0);
            head.StrokeStartLineCap(muxm::PenLineCap::Round);
            head.StrokeEndLineCap(muxm::PenLineCap::Round);
            head.StrokeLineJoin(muxm::PenLineJoin::Round);
            updateArrowHead(head, it.x, it.y, it.x + it.w, it.y + it.h);
            grp.Children().Append(line);
            grp.Children().Append(head);
            return grp;
        } else if (it.kind == EaselItemKind::Stroke) {
            muxsh::Polyline poly;
            muxm::PointCollection pts;
            for (const auto& p : it.points) {
                pts.Append(winrt::Windows::Foundation::Point{static_cast<float>(p.x), static_cast<float>(p.y)});
            }
            poly.Points(pts);
            poly.Stroke(muxm::SolidColorBrush(col));
            poly.StrokeThickness(3.0);
            poly.StrokeStartLineCap(muxm::PenLineCap::Round);
            poly.StrokeEndLineCap(muxm::PenLineCap::Round);
            poly.StrokeLineJoin(muxm::PenLineJoin::Round);
            return poly;
        }
        return nullptr;
    };

    auto renderCanvas = [st, canvas, createItemElement, updateSelectionOverlay]() {
        canvas.Children().Clear();
        st->elementMap.clear();
        for (const auto& it : st->doc.items) {
            if (auto el = createItemElement(it)) {
                st->elementMap.insert_or_assign(it.id, el);
                canvas.Children().Append(el);
            }
        }
        updateSelectionOverlay();
    };

    // ---- Bottom-left Floating Pill Toolbar matching img 2 ----
    muxc::Border pill;
    pill.HorizontalAlignment(mux::HorizontalAlignment::Left);
    pill.VerticalAlignment(mux::VerticalAlignment::Bottom);
    pill.Margin(mux::Thickness{18, 0, 0, 18});
    pill.Padding(mux::Thickness{6, 5, 6, 5});
    pill.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    pill.Background(Brush(245, 245, 245, 247));
    pill.BorderThickness(mux::Thickness{1, 1, 1, 1});
    pill.BorderBrush(Brush(32, 0, 0, 0));

    muxc::StackPanel bar;
    bar.Orientation(muxc::Orientation::Horizontal);
    bar.Spacing(2);

    auto makeIconBtn = [&](const wchar_t* glyph, const wchar_t* tip) {
        muxc::Button b;
        b.Width(34);
        b.Height(34);
        b.Padding(mux::Thickness{0, 0, 0, 0});
        b.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
        b.Background(Brush(0, 0, 0, 0));
        b.BorderThickness(mux::Thickness{0, 0, 0, 0});
        b.Foreground(Brush(255, 50, 52, 58));
        b.Content(winrt::box_value(glyph));
        b.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
        b.FontSize(15);
        muxc::ToolTipService::SetToolTip(b, winrt::box_value(tip));
        return b;
    };

    // 1. Select / Pointer
    auto ptrBtn = makeIconBtn(L"\uE8B0", L"Select & Move");
    ptrBtn.Click([st](auto&&, auto&&) { st->tool = L"select"; });
    bar.Children().Append(ptrBtn);

    // 2. Insert Image
    auto imgBtn = makeIconBtn(L"\uEB9F", L"Add Image");
    imgBtn.Click([st, renderCanvas](auto&&, auto&&) {
        wchar_t file[MAX_PATH]{};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.webp;*.bmp)\0*.png;*.jpg;*.jpeg;*.webp;*.bmp\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = _countof(file);
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&ofn)) {
            EaselItem it;
            it.id = MakeEaselId();
            it.kind = EaselItemKind::Image;
            it.x = 180 + static_cast<double>((st->doc.items.size() % 4) * 30);
            it.y = 140 + static_cast<double>((st->doc.items.size() % 4) * 30);
            it.w = 240;
            it.h = 300;
            it.text = file;
            st->doc.items.push_back(std::move(it));
            EaselStore::Shared().SaveEasel(st->doc);
            renderCanvas();
        }
    });
    bar.Children().Append(imgBtn);

    // 3. Text (Aa)
    muxc::Button aaBtn;
    aaBtn.Width(34);
    aaBtn.Height(34);
    aaBtn.Padding(mux::Thickness{0, 0, 0, 0});
    aaBtn.CornerRadius(mux::CornerRadius{8, 8, 8, 8});
    aaBtn.Background(Brush(0, 0, 0, 0));
    aaBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
    aaBtn.Foreground(Brush(255, 50, 52, 58));
    aaBtn.Content(winrt::box_value(L"Aa"));
    aaBtn.FontSize(14);
    aaBtn.FontWeight(winrt::Windows::UI::Text::FontWeight{500});
    muxc::ToolTipService::SetToolTip(aaBtn, winrt::box_value(L"Add Text"));
    aaBtn.Click([st, canvas, renderCanvas](auto&&, auto&&) {
        muxc::TextBox tb;
        tb.PlaceholderText(L"Type text...");
        tb.FontSize(22);
        tb.Foreground(muxm::SolidColorBrush(ParseHexColor(st->color)));
        tb.Background(Brush(230, 255, 255, 255));
        tb.BorderThickness(mux::Thickness{1, 1, 1, 1});
        tb.BorderBrush(Brush(60, 0, 0, 0));
        double tx = 140.0 + static_cast<double>((st->doc.items.size() % 5) * 28);
        double ty = 160.0 + static_cast<double>((st->doc.items.size() % 5) * 28);
        muxc::Canvas::SetLeft(tb, tx);
        muxc::Canvas::SetTop(tb, ty);
        tb.KeyDown([st, tb, tx, ty, renderCanvas](auto&&, muxi::KeyRoutedEventArgs const& e) {
            if (e.Key() == winrt::Windows::System::VirtualKey::Enter) {
                std::wstring txt(tb.Text());
                if (!txt.empty()) {
                    EaselItem it;
                    it.id = MakeEaselId();
                    it.kind = EaselItemKind::Text;
                    it.x = tx;
                    it.y = ty;
                    it.w = 180;
                    it.h = 36;
                    it.color = st->color;
                    it.text = txt;
                    st->doc.items.push_back(std::move(it));
                    EaselStore::Shared().SaveEasel(st->doc);
                }
                renderCanvas();
                e.Handled(true);
            }
        });
        canvas.Children().Append(tb);
        tb.Focus(mux::FocusState::Programmatic);
    });
    bar.Children().Append(aaBtn);

    // Helper for Circle / Square outline vs filled flyout (matching img 2!)
    auto attachShapeFlyout = [st](muxc::Button& b, const wchar_t* toolName) {
        muxc::MenuFlyout mf;
        muxc::MenuFlyoutItem outlineItem;
        outlineItem.Text(L"Outline");
        outlineItem.Click([st, toolName](auto&&, auto&&) {
            st->tool = toolName;
            st->filled = false;
        });
        mf.Items().Append(outlineItem);

        muxc::MenuFlyoutItem fillItem;
        fillItem.Text(L"Filled");
        fillItem.Click([st, toolName](auto&&, auto&&) {
            st->tool = toolName;
            st->filled = true;
        });
        mf.Items().Append(fillItem);
        b.Flyout(mf);
    };

    // 4. Circle / Ellipse
    auto ellBtn = makeIconBtn(L"\uEA3A", L"Circle (Outline / Filled)");
    attachShapeFlyout(ellBtn, L"ellipse");
    bar.Children().Append(ellBtn);

    // 5. Rectangle / Square
    auto rectBtn = makeIconBtn(L"\uE739", L"Rectangle (Outline / Filled)");
    attachShapeFlyout(rectBtn, L"rect");
    bar.Children().Append(rectBtn);

    // 6. Arrow
    auto arrowBtn = makeIconBtn(L"\uE72A", L"Arrow");
    arrowBtn.Click([st](auto&&, auto&&) { st->tool = L"arrow"; });
    bar.Children().Append(arrowBtn);

    // 7. Freehand Draw
    auto drawBtn = makeIconBtn(L"\uE70F", L"Draw");
    drawBtn.Click([st](auto&&, auto&&) { st->tool = L"draw"; });
    bar.Children().Append(drawBtn);

    // 8. Color swatch dot with color picker flyout
    muxc::Button colorBtn;
    colorBtn.Width(28);
    colorBtn.Height(28);
    colorBtn.Margin(mux::Thickness{4, 3, 4, 3});
    colorBtn.Padding(mux::Thickness{0, 0, 0, 0});
    colorBtn.CornerRadius(mux::CornerRadius{14, 14, 14, 14});
    colorBtn.Background(muxm::SolidColorBrush(ParseHexColor(st->color)));
    colorBtn.BorderThickness(mux::Thickness{1, 1, 1, 1});
    colorBtn.BorderBrush(Brush(45, 0, 0, 0));

    muxc::Flyout colorFlyout;
    muxc::StackPanel swatchRow;
    swatchRow.Orientation(muxc::Orientation::Horizontal);
    swatchRow.Spacing(8);
    swatchRow.Padding(mux::Thickness{6, 6, 6, 6});
    for (const wchar_t* hex : {L"#FF3B30", L"#00B4D8", L"#3B82F6", L"#10B981", L"#F59E0B", L"#8B5CF6", L"#18181B"}) {
        muxc::Button sw;
        sw.Width(24);
        sw.Height(24);
        sw.Padding(mux::Thickness{0, 0, 0, 0});
        sw.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
        sw.Background(muxm::SolidColorBrush(ParseHexColor(hex)));
        std::wstring h = hex;
        sw.Click([st, colorBtn, colorFlyout, h](auto&&, auto&&) {
            st->color = h;
            colorBtn.Background(muxm::SolidColorBrush(ParseHexColor(h)));
            colorFlyout.Hide();
        });
        swatchRow.Children().Append(sw);
    }
    colorFlyout.Content(swatchRow);
    colorBtn.Flyout(colorFlyout);
    bar.Children().Append(colorBtn);

    pill.Child(bar);
    layout.Children().Append(pill);

    // ---- Bottom-right floating Share / Export / Close button matching img 2 ----
    muxc::Button shareBtn;
    shareBtn.Width(36);
    shareBtn.Height(36);
    shareBtn.HorizontalAlignment(mux::HorizontalAlignment::Right);
    shareBtn.VerticalAlignment(mux::VerticalAlignment::Bottom);
    shareBtn.Margin(mux::Thickness{0, 0, 18, 18});
    shareBtn.Padding(mux::Thickness{0, 0, 0, 0});
    shareBtn.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
    shareBtn.Background(Brush(245, 245, 245, 247));
    shareBtn.BorderThickness(mux::Thickness{1, 1, 1, 1});
    shareBtn.BorderBrush(Brush(32, 0, 0, 0));
    shareBtn.Foreground(Brush(255, 50, 52, 58));
    shareBtn.Content(winrt::box_value(L"\uE72D"));  // Share glyph
    shareBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    muxc::MenuFlyout shareMenu;
    muxc::MenuFlyoutItem expHtml;
    expHtml.Text(L"Preview HTML");
    expHtml.Click([st](auto&&, auto&&) {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(_countof(tmp), tmp);
        std::wstring p = std::wstring(tmp) + st->doc.id + L".html";
        if (EaselStore::Shared().ExportHtml(st->doc, p)) {
            ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    });
    shareMenu.Items().Append(expHtml);
    muxc::MenuFlyoutItem undoItem;
    undoItem.Text(L"Undo Last Item");
    undoItem.Click([st, renderCanvas](auto&&, auto&&) {
        if (!st->doc.items.empty()) {
            st->doc.items.pop_back();
            EaselStore::Shared().SaveEasel(st->doc);
            renderCanvas();
        }
    });
    shareMenu.Items().Append(undoItem);
    muxc::MenuFlyoutItem closeItem;
    closeItem.Text(L"Close Easel");
    closeItem.Click([panel, surface, onClosed](auto&&, auto&&) {
        for (uint32_t i = 0; i < panel.Children().Size(); ++i) {
            if (panel.Children().GetAt(i) == surface) {
                panel.Children().RemoveAt(i);
                break;
            }
        }
        if (onClosed) onClosed();
    });
    shareMenu.Items().Append(closeItem);
    shareBtn.Flyout(shareMenu);
    layout.Children().Append(shareBtn);

    // Canvas pointer interaction (100% incremental, ZERO rebuilds during PointerMoved!)
    canvas.PointerPressed([st, canvas, createItemElement, updateSelectionOverlay](auto&&, muxi::PointerRoutedEventArgs const& e) {
        auto pt = e.GetCurrentPoint(canvas).Position();
        canvas.CapturePointer(e.Pointer());
        st->dragging = true;
        st->startX = pt.X;
        st->startY = pt.Y;
        st->lastPtX = pt.X;
        st->lastPtY = pt.Y;
        st->activeEl = nullptr;
        st->activePoly = nullptr;
        st->activeArrowLine = nullptr;
        st->activeArrowHead = nullptr;

        if (st->tool == L"select") {
            st->selectedId.clear();
            for (auto it = st->doc.items.rbegin(); it != st->doc.items.rend(); ++it) {
                double bx = it->x, by = it->y, bw = std::max(40.0, it->w), bh = std::max(30.0, it->h);
                if (it->kind == EaselItemKind::Arrow) {
                    bx = std::min(it->x, it->x + it->w) - 10;
                    by = std::min(it->y, it->y + it->h) - 10;
                    bw = std::abs(it->w) + 20;
                    bh = std::abs(it->h) + 20;
                } else if (it->kind == EaselItemKind::Stroke && !it->points.empty()) {
                    double minX = it->points[0].x, maxX = minX, minY = it->points[0].y, maxY = minY;
                    for (const auto& p : it->points) {
                        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
                        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
                    }
                    bx = minX - 10; by = minY - 10;
                    bw = (maxX - minX) + 20; bh = (maxY - minY) + 20;
                }
                if (pt.X >= bx && pt.X <= bx + bw && pt.Y >= by && pt.Y <= by + bh) {
                    st->selectedId = it->id;
                    st->itemOrigX = it->x;
                    st->itemOrigY = it->y;
                    auto found = st->elementMap.find(it->id);
                    if (found != st->elementMap.end()) st->activeEl = found->second;
                    break;
                }
            }
            updateSelectionOverlay();
        } else {
            EaselItem item;
            item.id = MakeEaselId();
            item.color = st->color;
            item.filled = st->filled;
            item.x = pt.X;
            item.y = pt.Y;
            item.w = 1;
            item.h = 1;
            if (st->tool == L"ellipse") item.kind = EaselItemKind::Ellipse;
            else if (st->tool == L"arrow") item.kind = EaselItemKind::Arrow;
            else if (st->tool == L"draw") {
                item.kind = EaselItemKind::Stroke;
                item.points.push_back({pt.X, pt.Y});
            } else {
                item.kind = EaselItemKind::Rect;
            }
            st->doc.items.push_back(item);
            st->selectedId = item.id;
            if (auto el = createItemElement(st->doc.items.back())) {
                st->elementMap.insert_or_assign(item.id, el);
                st->activeEl = el;
                if (item.kind == EaselItemKind::Stroke) {
                    st->activePoly = el.try_as<muxsh::Polyline>();
                } else if (item.kind == EaselItemKind::Arrow) {
                    if (auto grp = el.try_as<muxc::Canvas>(); grp && grp.Children().Size() >= 2) {
                        st->activeArrowLine = grp.Children().GetAt(0).try_as<muxsh::Line>();
                        st->activeArrowHead = grp.Children().GetAt(1).try_as<muxsh::Polyline>();
                    }
                }
                canvas.Children().Append(el);
            }
        }
    });

    canvas.PointerMoved([st, canvas, updateArrowHead, updateSelectionOverlay](auto&&, muxi::PointerRoutedEventArgs const& e) {
        if (!st->dragging) return;
        auto pt = e.GetCurrentPoint(canvas).Position();
        if (st->tool == L"select" && !st->selectedId.empty() && st->activeEl) {
            double dx = pt.X - st->startX;
            double dy = pt.Y - st->startY;
            for (auto& it : st->doc.items) {
                if (it.id == st->selectedId) {
                    it.x = st->itemOrigX + dx;
                    it.y = st->itemOrigY + dy;
                    if (it.kind != EaselItemKind::Arrow && it.kind != EaselItemKind::Stroke) {
                        muxc::Canvas::SetLeft(st->activeEl, it.x);
                        muxc::Canvas::SetTop(st->activeEl, it.y);
                    }
                    break;
                }
            }
            updateSelectionOverlay();
        } else if (!st->doc.items.empty()) {
            auto& back = st->doc.items.back();
            if (back.kind == EaselItemKind::Stroke && st->activePoly) {
                double ddx = pt.X - st->lastPtX;
                double ddy = pt.Y - st->lastPtY;
                if (ddx * ddx + ddy * ddy >= 4.0) {  // >= 2px sample spacing -> smooth & lightweight
                    st->lastPtX = pt.X;
                    st->lastPtY = pt.Y;
                    back.points.push_back({pt.X, pt.Y});
                    st->activePoly.Points().Append(winrt::Windows::Foundation::Point{pt.X, pt.Y});
                }
            } else if (back.kind == EaselItemKind::Arrow && st->activeArrowLine && st->activeArrowHead) {
                back.w = pt.X - st->startX;
                back.h = pt.Y - st->startY;
                st->activeArrowLine.X2(pt.X);
                st->activeArrowLine.Y2(pt.Y);
                updateArrowHead(st->activeArrowHead, st->startX, st->startY, pt.X, pt.Y);
            } else if (st->activeEl) {
                back.x = std::min(st->startX, static_cast<double>(pt.X));
                back.y = std::min(st->startY, static_cast<double>(pt.Y));
                back.w = std::abs(pt.X - st->startX);
                back.h = std::abs(pt.Y - st->startY);
                if (auto fe = st->activeEl.try_as<mux::FrameworkElement>()) {
                    muxc::Canvas::SetLeft(fe, back.x);
                    muxc::Canvas::SetTop(fe, back.y);
                    fe.Width(std::max(1.0, back.w));
                    fe.Height(std::max(1.0, back.h));
                }
            }
        }
    });

    canvas.PointerReleased([st, canvas, updateSelectionOverlay](auto&&, muxi::PointerRoutedEventArgs const& e) {
        if (!st->dragging) return;
        st->dragging = false;
        canvas.ReleasePointerCapture(e.Pointer());
        st->activeEl = nullptr;
        st->activePoly = nullptr;
        st->activeArrowLine = nullptr;
        st->activeArrowHead = nullptr;
        updateSelectionOverlay();
        EaselStore::Shared().SaveEasel(st->doc);
    });

    // Keyboard shortcuts inside Easel (Delete / Backspace / Escape)
    layout.KeyDown([st, panel, surface, renderCanvas, updateSelectionOverlay, onClosed](auto&&, muxi::KeyRoutedEventArgs const& e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Delete || e.Key() == winrt::Windows::System::VirtualKey::Back) {
            if (!st->selectedId.empty()) {
                st->doc.items.erase(std::remove_if(st->doc.items.begin(), st->doc.items.end(),
                    [&](const EaselItem& it) { return it.id == st->selectedId; }), st->doc.items.end());
                st->selectedId.clear();
                EaselStore::Shared().SaveEasel(st->doc);
                renderCanvas();
                e.Handled(true);
            }
        } else if (e.Key() == winrt::Windows::System::VirtualKey::Escape) {
            if (!st->selectedId.empty()) {
                st->selectedId.clear();
                updateSelectionOverlay();
            } else {
                for (uint32_t i = 0; i < panel.Children().Size(); ++i) {
                    if (panel.Children().GetAt(i) == surface) {
                        panel.Children().RemoveAt(i);
                        break;
                    }
                }
                if (onClosed) onClosed();
            }
            e.Handled(true);
        }
    });

    renderCanvas();
    surface.Child(layout);
    panel.Children().Append(surface);
}

}  // namespace SidebarLib
