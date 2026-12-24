#include "Library.h"
#include "../Common/ImageLoader.h"
#include "../Common/Platform.h"
#include "../Common/SqliteLoader.h"
#include "../Common/ThreadPool.h"

#include <map>
#include <mutex>
#include <vector>

namespace SL {
namespace {

using FaviconCb = std::function<void(int w, int h, std::vector<uint8_t> bgra)>;

struct CachedBitmap {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> bgra;
};

struct DbHandle {
    sqlite3* db = nullptr;
    std::wstring tempPath;
    double copiedAt = 0.0;
};

std::mutex g_favMx;
std::map<std::string, CachedBitmap> g_favCache;
std::map<std::string, std::vector<FaviconCb>> g_inFlight;
std::mutex g_dbMx;
std::map<std::string, DbHandle> g_dbHandles;

std::wstring EscapeLike(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 8);
    for (wchar_t c : s) {
        if (c == L'\\' || c == L'%' || c == L'_') out.push_back(L'\\');
        out.push_back(c);
    }
    return out;
}

sqlite3* GetOpenFaviconDb(const std::string& profile) {
    const auto& sq = GetSqlite();
    if (!sq.loaded) return nullptr;
    double now = NowUnixSeconds();
    std::lock_guard<std::mutex> lk(g_dbMx);
    auto& h = g_dbHandles[profile];
    if (h.db && (now - h.copiedAt) < 120.0) return h.db;

    if (h.db) { sq.close(h.db); h.db = nullptr; }
    if (!h.tempPath.empty()) { DeleteTempFile(h.tempPath); h.tempPath.clear(); }

    std::wstring profDir = DiaProfileDir(profile);
    if (profDir.empty()) return nullptr;
    std::wstring src = JoinPath(profDir, L"Favicons");
    if (!FileExists(src)) return nullptr;
    if (!CopyFileToTemp(src, h.tempPath)) return nullptr;

    if (sq.open_v2(WideToUtf8(h.tempPath).c_str(), &h.db, kSqliteOpenReadOnly | kSqliteOpenNoMutex, nullptr) != kSqliteOk) {
        if (h.db) { sq.close(h.db); h.db = nullptr; }
        DeleteTempFile(h.tempPath);
        h.tempPath.clear();
        return nullptr;
    }
    h.copiedAt = now;
    return h.db;
}

bool QueryFaviconBytes(const std::string& profile, const std::wstring& url, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    const auto& sq = GetSqlite();
    if (!sq.loaded) return false;
    std::wstring origin = ExtractUrlOrigin(url);
    if (origin.empty()) return false;

    std::lock_guard<std::mutex> lk(g_dbMx);
    sqlite3* db = GetOpenFaviconDb(profile);
    if (!db) return false;

    for (int exact = 1; exact >= 0; --exact) {
        const char* sql = exact
            ? "SELECT b.image_data FROM icon_mapping m JOIN favicon_bitmaps b ON b.icon_id=m.icon_id WHERE m.page_url=? ORDER BY b.width DESC LIMIT 1"
            : "SELECT b.image_data FROM icon_mapping m JOIN favicon_bitmaps b ON b.icon_id=m.icon_id WHERE m.page_url LIKE ? ESCAPE '\\' ORDER BY b.width DESC LIMIT 1";
        sqlite3_stmt* stmt = nullptr;
        if (sq.prepare_v2(db, sql, -1, &stmt, nullptr) == kSqliteOk && stmt) {
            std::string val = WideToUtf8(exact ? url : (EscapeLike(origin) + L"%"));
            sq.bind_text(stmt, 1, val.c_str(), -1, SqliteTransient);
            if (sq.step(stmt) == kSqliteRow) {
                int len = sq.column_bytes(stmt, 0);
                const void* blob = sq.column_blob(stmt, 0);
                if (blob && len > 0 && len < 4 * 1024 * 1024) {
                    const auto* p = static_cast<const uint8_t*>(blob);
                    outBytes.assign(p, p + len);
                }
            }
            sq.finalize(stmt);
        }
        if (!outBytes.empty()) break;
    }
    return !outBytes.empty();
}

} // namespace

void LoadFaviconAsync(const std::string& profile, const std::wstring& url,
                      std::function<void(int w, int h, std::vector<uint8_t> bgra)> cb) {
    if (!cb || profile.empty() || url.empty()) return;
    std::wstring origin = ExtractUrlOrigin(url);
    if (origin.empty()) return;
    std::string cacheKey = profile + "|" + WideToUtf8(origin);

    {
        std::lock_guard<std::mutex> lk(g_favMx);
        auto it = g_favCache.find(cacheKey);
        if (it != g_favCache.end()) {
            if (it->second.w > 0) cb(it->second.w, it->second.h, it->second.bgra);
            return;
        }
        auto inf = g_inFlight.find(cacheKey);
        if (inf != g_inFlight.end()) {
            // Deduplicate concurrent requests for the same origin!
            inf->second.push_back(std::move(cb));
            return;
        }
        g_inFlight[cacheKey].push_back(std::move(cb));
    }

    PostWork([profile, url, cacheKey]() {
        std::vector<uint8_t> raw;
        CachedBitmap decoded;
        if (QueryFaviconBytes(profile, url, raw)) {
            DecodeImageBytes(raw.data(), raw.size(), 64, decoded.w, decoded.h, decoded.bgra);
        }
        std::vector<FaviconCb> callbacks;
        {
            std::lock_guard<std::mutex> lk(g_favMx);
            if (g_favCache.size() > 512) g_favCache.clear();
            g_favCache[cacheKey] = decoded;
            auto it = g_inFlight.find(cacheKey);
            if (it != g_inFlight.end()) {
                callbacks = std::move(it->second);
                g_inFlight.erase(it);
            }
        }
        if (decoded.w > 0 && !decoded.bgra.empty()) {
            for (auto& fn : callbacks) {
                fn(decoded.w, decoded.h, decoded.bgra);
            }
        }
    });
}

} // namespace SL
