#include "Easels.h"
#include "../Common/ImageLoader.h"
#include "../Common/Retention.h"

#include <algorithm>
#include <set>

namespace SL {
namespace {

bool IsAllowedImageExt(const std::wstring& ext) {
    static const std::set<std::wstring> kExts = {
        L"png", L"jpg", L"jpeg", L"gif", L"webp", L"bmp", L"tif", L"tiff"
    };
    return kExts.count(ext) > 0;
}

bool WriteSnapshotToDir(const JsonValue& snapshot, const std::wstring& dir, std::wstring* err) {
    if (!EaselIsValidSnapshot(snapshot)) {
        if (err) *err = L"Invalid document snapshot";
        return false;
    }
    if (!EnsureDir(dir)) {
        if (err) *err = L"Could not create Easel directory";
        return false;
    }
    std::wstring currentPath = JoinPath(dir, L"document.json");
    if (FileExists(currentPath)) {
        JsonValue old;
        if (JsonValue::ReadFile(currentPath, old) && EaselIsValidSnapshot(old)) {
            if (old.at("revision").asInt64(0) > snapshot.at("revision").asInt64(0)) {
                return true; // Never overwrite newer revision with stale snapshot.
            }
            std::vector<uint8_t> prevBytes;
            if (ReadAllBytes(currentPath, prevBytes)) {
                WriteBytesAtomic(JoinPath(dir, L"recovery.json"), prevBytes.data(), prevBytes.size());
            }
        }
    }
    if (!JsonValue::WriteFileAtomic(currentPath, snapshot, false)) {
        if (err) *err = L"Failed to write document.json";
        return false;
    }
    std::wstring displayTitle = EaselDisplayTitle(EaselExtractTitle(snapshot.at("objects").asArray()));
    JsonValue summary(JsonValue::Object{});
    summary.set("id", snapshot.at("id"));
    summary.set("title", WideToUtf8(displayTitle));
    summary.set("modified", snapshot.at("modified"));
    summary.set("revision", snapshot.at("revision"));
    summary.set("profile", snapshot.at("profile").isString() ? snapshot.at("profile") : JsonValue("Default"));
    if (!JsonValue::WriteFileAtomic(JoinPath(dir, L"summary.json"), summary, false)) {
        if (err) *err = L"Failed to write summary.json";
        return false;
    }
    std::string esc = EscapeHtml(WideToUtf8(displayTitle));
    std::string html =
        "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
        "<meta http-equiv='Content-Security-Policy' content=\"default-src 'none'; style-src 'unsafe-inline'\">"
        "<title>" + esc + "</title>"
        "<style>:root{color-scheme:light dark}body{font:17px system-ui;margin:64px;max-width:44em;color:CanvasText;background:Canvas}h1{color:CanvasText}</style>"
        "</head><body><h1>" + esc + "</h1>"
        "<p>This is a local Easel. Enable Easels in DiaTweaks to edit it. Your document and images are stored beside this page.</p>"
        "</body></html>";
    return WriteBytesAtomic(JoinPath(dir, L"index.html"), html.data(), html.size());
}

std::vector<EaselSummary> ListDirSummaries(const std::wstring& parentDir) {
    std::vector<EaselSummary> out;
    if (!IsRealDirectory(parentDir)) return out;
    for (const auto& name : ListDirectory(parentDir, true)) {
        std::string id = WideToUtf8(name);
        if (!IsValidUuid(id)) continue;
        std::wstring docDir = JoinPath(parentDir, name);
        if (!IsRealDirectory(docDir)) continue;
        JsonValue summary;
        if (JsonValue::ReadFile(JoinPath(docDir, L"summary.json"), summary, 1024 * 1024) && summary.isObject()) {
            EaselSummary s;
            s.id = id;
            s.profile = summary.at("profile").isString() ? summary.at("profile").asString() : "Default";
            s.title = Utf8ToWide(summary.at("title").asString());
            if (s.title.empty()) s.title = L"Untitled";
            s.modified = summary.at("modified").asDouble(0.0);
            s.revision = static_cast<uint64_t>(std::max<int64_t>(0, summary.at("revision").asInt64(0)));
            out.push_back(std::move(s));
            continue;
        }
        // Fallback: read document.json
        JsonValue snap;
        if (JsonValue::ReadFile(JoinPath(docDir, L"document.json"), snap) && EaselIsValidSnapshot(snap)) {
            EaselSummary s;
            s.id = id;
            s.profile = snap.at("profile").isString() ? snap.at("profile").asString() : "Default";
            s.title = EaselDisplayTitle(EaselExtractTitle(snap.at("objects").asArray()));
            s.modified = snap.at("modified").asDouble(0.0);
            s.revision = static_cast<uint64_t>(std::max<int64_t>(0, snap.at("revision").asInt64(0)));
            out.push_back(std::move(s));
        }
    }
    std::sort(out.begin(), out.end(), [](const EaselSummary& a, const EaselSummary& b) {
        return a.modified > b.modified;
    });
    return out;
}

} // namespace

EaselStore& EaselStore::Shared() {
    static EaselStore s_store(JoinPath(LibraryDir(), L"Easels"));
    return s_store;
}

EaselStore::EaselStore(const std::wstring& rootDir) : m_rootDir(rootDir) {
    EnsureDir(JoinPath(m_rootDir, L"Documents"));
    EnsureDir(JoinPath(m_rootDir, L"Trash"));
    MaintainTrash();
}

std::wstring EaselStore::DocumentDir(const std::string& id) const {
    if (!IsValidUuid(id)) return L"";
    return JoinPath(JoinPath(m_rootDir, L"Documents"), Utf8ToWide(id));
}

std::wstring EaselStore::TrashDir(const std::string& id) const {
    if (!IsValidUuid(id)) return L"";
    return JoinPath(JoinPath(m_rootDir, L"Trash"), Utf8ToWide(id));
}

std::wstring EaselStore::AssetsDir(const std::string& id) const {
    std::wstring d = DocumentDir(id);
    return d.empty() ? L"" : JoinPath(d, L"Assets");
}

std::wstring EaselStore::PageUrl(const std::string& id) const {
    std::wstring d = DocumentDir(id);
    if (d.empty()) return L"";
    std::wstring p = JoinPath(d, L"index.html");
    std::wstring url = L"file:///";
    for (wchar_t c : p) url.push_back(c == L'\\' ? L'/' : c);
    return url;
}

std::string EaselStore::IdentifierForUrl(const std::wstring& url) const {
    std::wstring lower = ToLower(url);
    if (lower.rfind(L"file:///", 0) != 0) return "";
    std::wstring docsPrefix = ToLower(JoinPath(m_rootDir, L"Documents"));
    for (auto& c : docsPrefix) if (c == L'\\') c = L'/';
    std::wstring stripped = lower.substr(8);
    if (stripped.rfind(docsPrefix + L"/", 0) != 0) return "";
    std::wstring rest = url.substr(8 + docsPrefix.size() + 1);
    size_t slash = rest.find(L'/');
    if (slash == std::wstring::npos) return "";
    std::string id = WideToUtf8(rest.substr(0, slash));
    std::string upper = id;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(toupper(c)); });
    return IsValidUuid(upper) ? upper : "";
}

bool EaselStore::Save(const std::shared_ptr<EaselDocument>& doc, std::wstring* err) {
    if (!doc || doc->deleted()) {
        if (err) *err = L"The Easel is deleted";
        return false;
    }
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(m_mx);
        ok = WriteSnapshotToDir(doc->Snapshot(), DocumentDir(doc->id()), err);
    }
    if (ok) NotifyCatalogChanged();
    return ok;
}

std::shared_ptr<EaselDocument> EaselStore::Load(const std::string& id, std::wstring* err) {
    std::lock_guard<std::mutex> lk(m_mx);
    std::wstring dir = DocumentDir(id);
    if (dir.empty()) { if (err) *err = L"Invalid Easel ID"; return nullptr; }
    JsonValue snap;
    if (!JsonValue::ReadFile(JoinPath(dir, L"document.json"), snap)) {
        if (!JsonValue::ReadFile(JoinPath(dir, L"recovery.json"), snap)) {
            if (err) *err = L"Saved Easel could not be read.";
            return nullptr;
        }
    }
    if (!EaselIsValidSnapshot(snap)) {
        if (err) *err = L"Saved Easel failed validation.";
        return nullptr;
    }
    return std::make_shared<EaselDocument>(snap);
}

std::shared_ptr<EaselDocument> EaselStore::LoadTrashed(const std::string& id, std::wstring* err) {
    std::lock_guard<std::mutex> lk(m_mx);
    std::wstring dir = TrashDir(id);
    if (dir.empty()) { if (err) *err = L"Invalid Easel ID"; return nullptr; }
    JsonValue snap;
    if (!JsonValue::ReadFile(JoinPath(dir, L"document.json"), snap) || !EaselIsValidSnapshot(snap)) {
        if (err) *err = L"Trashed Easel could not be read.";
        return nullptr;
    }
    auto doc = std::make_shared<EaselDocument>(snap);
    doc->setDeleted(true);
    return doc;
}

std::vector<EaselSummary> EaselStore::List() {
    std::lock_guard<std::mutex> lk(m_mx);
    return ListDirSummaries(JoinPath(m_rootDir, L"Documents"));
}

std::vector<EaselSummary> EaselStore::ListTrashed() {
    std::lock_guard<std::mutex> lk(m_mx);
    LocalMaintainTrash(JoinPath(m_rootDir, L"Trash"), NowUnixSeconds());
    return ListDirSummaries(JoinPath(m_rootDir, L"Trash"));
}

bool EaselStore::Trash(const std::string& id, std::wstring* err) {
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(m_mx);
        std::wstring src = DocumentDir(id);
        std::wstring dst = TrashDir(id);
        if (src.empty() || !IsRealDirectory(src)) {
            if (err) *err = L"Easel not found";
            return false;
        }
        EnsureDir(JoinPath(m_rootDir, L"Trash"));
        if (DirExists(dst)) RemoveDirRecursive(dst);
        ok = MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
        if (ok) LocalRecordDeletion(dst, NowUnixSeconds());
        else if (err) *err = L"Failed to move Easel to Trash";
    }
    if (ok) NotifyCatalogChanged();
    return ok;
}

bool EaselStore::Restore(const std::string& id, std::wstring* err) {
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(m_mx);
        std::wstring src = TrashDir(id);
        std::wstring dst = DocumentDir(id);
        if (src.empty() || !IsRealDirectory(src)) {
            if (err) *err = L"Deleted Easel not found";
            return false;
        }
        EnsureDir(JoinPath(m_rootDir, L"Documents"));
        ok = MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
        if (ok) DeleteFileW(LocalDeletionMarker(dst).c_str());
        else if (err) *err = L"Failed to restore Easel";
    }
    if (ok) NotifyCatalogChanged();
    return ok;
}

void EaselStore::MaintainTrash() {
    std::lock_guard<std::mutex> lk(m_mx);
    LocalMaintainTrash(JoinPath(m_rootDir, L"Trash"), NowUnixSeconds());
}

bool EaselStore::ImportAssetFile(const std::string& docId, const std::wstring& srcPath,
                                 std::string& outAssetId, int& outW, int& outH, std::wstring* err) {
    std::wstring ext = ExtensionLower(srcPath);
    if (!IsAllowedImageExt(ext)) {
        if (err) *err = L"Unsupported image format";
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!ReadAllBytes(srcPath, bytes, 50 * 1024 * 1024) || bytes.empty()) {
        if (err) *err = L"Image could not be read (50 MB limit).";
        return false;
    }
    return ImportAssetBytes(docId, bytes, ext, outAssetId, outW, outH, err);
}

bool EaselStore::ImportAssetBytes(const std::string& docId, const std::vector<uint8_t>& bytes, const std::wstring& ext,
                                  std::string& outAssetId, int& outW, int& outH, std::wstring* err) {
    std::wstring assets = AssetsDir(docId);
    if (assets.empty() || !EnsureDir(assets)) {
        if (err) *err = L"Could not create Assets folder";
        return false;
    }
    std::vector<uint8_t> tmpBgra;
    if (!DecodeImageBytes(bytes.data(), bytes.size(), 4096, outW, outH, tmpBgra) || outW <= 0 || outH <= 0) {
        if (err) *err = L"File is not a valid image";
        return false;
    }
    outAssetId = NewUuid();
    std::wstring safeExt = IsAllowedImageExt(ext) ? ext : L"png";
    std::wstring dst = JoinPath(assets, Utf8ToWide(outAssetId) + L"." + safeExt);
    if (!WriteBytesAtomic(dst, bytes.data(), bytes.size())) {
        if (err) *err = L"Failed to save image asset";
        return false;
    }
    return true;
}

std::wstring EaselStore::FindAssetPath(const std::string& docId, const std::string& assetId) const {
    if (!IsValidUuid(docId) || !IsValidUuid(assetId)) return L"";
    std::wstring assets = AssetsDir(docId);
    if (!DirExists(assets)) return L"";
    static const wchar_t* kExts[] = {L"png", L"jpg", L"jpeg", L"gif", L"webp", L"bmp", L"tif", L"tiff"};
    std::wstring base = Utf8ToWide(assetId) + L".";
    for (const wchar_t* ext : kExts) {
        std::wstring candidate = JoinPath(assets, base + ext);
        if (FileExists(candidate)) return candidate;
    }
    return L"";
}

} // namespace SL
