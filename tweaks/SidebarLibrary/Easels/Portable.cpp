#include "Easels.h"
#include "../Common/ImageLoader.h"

#include <algorithm>
#include <sstream>

namespace SL {
namespace {

constexpr char kDataBegin[] = "<!--DIATWEAKS_EASEL_DATA_BEGIN-->";
constexpr char kDataEnd[] = "<!--DIATWEAKS_EASEL_DATA_END-->";

std::string MimeForExt(const std::wstring& ext) {
    if (ext == L"jpg" || ext == L"jpeg") return "image/jpeg";
    if (ext == L"gif") return "image/gif";
    if (ext == L"webp") return "image/webp";
    if (ext == L"bmp") return "image/bmp";
    return "image/png";
}

std::wstring ExtForMime(const std::string& mime) {
    if (mime == "image/jpeg") return L"jpg";
    if (mime == "image/gif") return L"gif";
    if (mime == "image/webp") return L"webp";
    if (mime == "image/bmp") return L"bmp";
    return L"png";
}

} // namespace

bool ExportPortableEaselHtml(const std::shared_ptr<EaselDocument>& doc, bool editable,
                             const std::wstring& outPath, std::wstring* err) {
    if (!doc || doc->deleted()) {
        if (err) *err = L"This Easel cannot be exported.";
        return false;
    }
    JsonValue snapshot = doc->Snapshot();
    JsonValue assetsJson(JsonValue::Object{});
    size_t totalBytes = 0;

    for (const auto& obj : snapshot.at("objects").asArray()) {
        if (obj.at("type").asString() != "image") continue;
        std::string assetId = obj.at("asset").asString();
        if (assetsJson.has(assetId)) continue;
        std::wstring p = EaselStore::Shared().FindAssetPath(doc->id(), assetId);
        if (p.empty()) continue;
        std::vector<uint8_t> bytes;
        if (!ReadAllBytes(p, bytes, 50 * 1024 * 1024)) continue;
        totalBytes += bytes.size();
        if (totalBytes > 100 * 1024 * 1024) {
            if (err) *err = L"The images are too large for a portable Easel (100 MB limit).";
            return false;
        }
        JsonValue entry(JsonValue::Object{});
        entry.set("mime", MimeForExt(ExtensionLower(p)));
        entry.set("data", Base64Encode(bytes.data(), bytes.size()));
        assetsJson.set(assetId, std::move(entry));
    }

    // Render crisp light & dark PNG previews embedded directly in the HTML preview.
    int lw = 0, lh = 0, dw = 0, dh = 0;
    std::vector<uint8_t> lBgra, dBgra, lPng, dPng;
    double scale = std::min(1.5, std::min(2400.0 / doc->canvasWidth(), 2400.0 / doc->canvasHeight()));
    RenderEaselToBgra(doc, doc->objects(), {}, {}, false, {}, false, {240, 120, 60, 255}, "", scale, lw, lh, lBgra);
    RenderEaselToBgra(doc, doc->objects(), {}, {}, false, {}, true, {120, 190, 255, 255}, "", scale, dw, dh, dBgra);
    EncodeBgraToPng(lw, lh, lBgra.data(), lPng);
    EncodeBgraToPng(dw, dh, dBgra.data(), dPng);

    std::string lB64 = Base64Encode(lPng.data(), lPng.size());
    std::string dB64 = Base64Encode(dPng.data(), dPng.size());
    std::string titleEsc = EscapeHtml(WideToUtf8(doc->title()));

    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset='utf-8'>"
         << "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         << "<title>" << titleEsc << "</title>"
         << "<style>:root{color-scheme:light dark}body{margin:0;background:Canvas;color:CanvasText;"
         << "display:flex;justify-content:center;padding:24px;font-family:system-ui,sans-serif}"
         << "img{max-width:100%;height:auto;border-radius:12px;box-shadow:0 8px 32px rgba(0,0,0,.14)}"
         << ".dark{display:none}@media(prefers-color-scheme:dark){.light{display:none}.dark{display:block}}</style>"
         << "</head><body>";
    if (!lB64.empty()) html << "<img class='light' alt='" << titleEsc << "' src='data:image/png;base64," << lB64 << "'>";
    if (!dB64.empty()) html << "<img class='dark' alt='" << titleEsc << "' src='data:image/png;base64," << dB64 << "'>";

    if (editable) {
        JsonValue bundle(JsonValue::Object{});
        bundle.set("format", "diatweaks-easel-v1");
        bundle.set("snapshot", std::move(snapshot));
        bundle.set("assets", std::move(assetsJson));
        html << "\n" << kDataBegin << "\n" << bundle.Stringify(false) << "\n" << kDataEnd << "\n";
    }
    html << "</body></html>";

    std::string content = html.str();
    if (!WriteBytesAtomic(outPath, content.data(), content.size())) {
        if (err) *err = L"Failed to write exported file.";
        return false;
    }
    return true;
}

std::shared_ptr<EaselDocument> ImportPortableEaselFile(const std::wstring& path,
                                                       const std::string& profile,
                                                       std::wstring* err) {
    std::vector<uint8_t> bytes;
    if (!ReadAllBytes(path, bytes, 128 * 1024 * 1024) || bytes.empty()) {
        if (err) *err = L"Could not read the selected Easel file.";
        return nullptr;
    }
    std::string text(bytes.begin(), bytes.end());
    size_t b = text.find(kDataBegin);
    size_t e = text.find(kDataEnd);
    std::string jsonStr;
    if (b != std::string::npos && e != std::string::npos && e > b) {
        size_t start = b + sizeof(kDataBegin) - 1;
        jsonStr = text.substr(start, e - start);
    } else {
        jsonStr = text;
    }

    JsonValue parsed;
    if (!JsonValue::Parse(jsonStr, parsed) || !parsed.isObject()) {
        if (err) *err = L"The selected file is not an editable Easel package.";
        return nullptr;
    }

    JsonValue snap = parsed.has("snapshot") ? parsed.at("snapshot") : parsed;
    if (!EaselIsValidSnapshot(snap)) {
        if (err) *err = L"The Easel document inside this file failed validation.";
        return nullptr;
    }

    // Create an independent editable copy in the active profile.
    std::string newId = NewUuid();
    snap.set("id", newId);
    snap.set("profile", profile.empty() ? "Default" : profile);
    snap.set("modified", NowUnixSeconds());
    snap.set("revision", 0);

    auto doc = std::make_shared<EaselDocument>(snap);
    if (!EaselStore::Shared().Save(doc, err)) return nullptr;

    if (parsed.at("assets").isObject()) {
        std::wstring assetsDir = EaselStore::Shared().AssetsDir(newId);
        EnsureDir(assetsDir);
        for (const auto& kv : parsed.at("assets").asObject()) {
            if (!IsValidUuid(kv.first)) continue;
            std::string b64 = kv.second.at("data").asString();
            std::string mime = kv.second.at("mime").asString();
            std::vector<uint8_t> raw;
            if (!b64.empty() && Base64Decode(b64, raw)) {
                std::wstring dst = JoinPath(assetsDir, Utf8ToWide(kv.first) + L"." + ExtForMime(mime));
                WriteBytesAtomic(dst, raw.data(), raw.size());
            }
        }
    }
    return doc;
}

} // namespace SL
