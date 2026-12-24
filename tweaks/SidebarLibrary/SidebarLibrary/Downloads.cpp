#include "Library.h"
#include "../Common/Platform.h"
#include "../Common/SqliteLoader.h"

#include <algorithm>
#include <map>
#include <mutex>

namespace SL {
namespace {

constexpr double kChromeEpochOffsetSec = 11644473600.0;

std::mutex g_dlMx;
std::map<std::string, std::vector<LibraryFile>> g_cache;
std::map<std::string, double> g_cacheTime;

double ChromeMicrosToUnix(int64_t us) {
    if (us <= 0) return 0.0;
    return static_cast<double>(us) / 1000000.0 - kChromeEpochOffsetSec;
}

int MapChromeDownloadState(int chromeState) {
    // Chromium: 0=IN_PROGRESS, 1=COMPLETE, 2=CANCELLED, 3=INTERRUPTED, 4=INTERRUPTED_MAX
    // macOS LibraryFile: 1=in progress, 2=complete, 3=cancelled, 4=interrupted
    switch (chromeState) {
        case 0: return 1;
        case 1: return 2;
        case 2: return 3;
        default: return 4;
    }
}

std::vector<LibraryFile> LoadProfileDownloadsFromDb(const std::string& profile) {
    std::vector<LibraryFile> out;
    const auto& sq = GetSqlite();
    if (!sq.loaded) return out;
    std::wstring profDir = DiaProfileDir(profile);
    if (profDir.empty()) return out;
    std::wstring histPath = JoinPath(profDir, L"History");
    if (!FileExists(histPath)) return out;

    // Copy locked Chromium History DB (and WAL if present) to temp so live Dia never blocks reads.
    std::wstring tempDb;
    if (!CopyFileToTemp(histPath, tempDb)) return out;
    std::wstring walSrc = histPath + L"-wal";
    std::wstring tempWal;
    if (FileExists(walSrc)) {
        tempWal = tempDb + L"-wal";
        CopyFileW(walSrc.c_str(), tempWal.c_str(), FALSE);
    }

    sqlite3* db = nullptr;
    std::string tempDbUtf8 = WideToUtf8(tempDb);
    if (sq.open_v2(tempDbUtf8.c_str(), &db, kSqliteOpenReadOnly | kSqliteOpenNoMutex, nullptr) == kSqliteOk && db) {
        const char* sql =
            "SELECT d.id, d.guid, d.target_path, d.current_path, d.start_time, "
            "d.received_bytes, d.total_bytes, d.state, d.tab_url, d.site_url, "
            "(SELECT u.url FROM downloads_url_chains u WHERE u.id = d.id ORDER BY u.chain_index DESC LIMIT 1) "
            "FROM downloads d ORDER BY d.start_time DESC LIMIT 500";
        sqlite3_stmt* stmt = nullptr;
        if (sq.prepare_v2(db, sql, -1, &stmt, nullptr) == kSqliteOk && stmt) {
            while (sq.step(stmt) == kSqliteRow) {
                const char* guid = reinterpret_cast<const char*>(sq.column_text(stmt, 1));
                const char* target = reinterpret_cast<const char*>(sq.column_text(stmt, 2));
                const char* current = reinterpret_cast<const char*>(sq.column_text(stmt, 3));
                int64_t startTimeUs = sq.column_int64(stmt, 4);
                int64_t received = sq.column_int64(stmt, 5);
                int64_t total = sq.column_int64(stmt, 6);
                int chromeState = sq.column_int(stmt, 7);
                const char* tabUrl = reinterpret_cast<const char*>(sq.column_text(stmt, 8));
                const char* siteUrl = reinterpret_cast<const char*>(sq.column_text(stmt, 9));
                const char* chainUrl = reinterpret_cast<const char*>(sq.column_text(stmt, 10));

                std::wstring path = Utf8ToWide(target && target[0] ? target : (current ? current : ""));
                if (path.empty()) continue;

                LibraryFile f;
                f.profile = profile;
                f.identifier = (guid && guid[0]) ? guid : std::to_string(sq.column_int64(stmt, 0));
                f.path = path;
                f.title = FileNameFromPath(path);
                if (chainUrl && chainUrl[0]) f.source = Utf8ToWide(chainUrl);
                else if (tabUrl && tabUrl[0]) f.source = Utf8ToWide(tabUrl);
                else if (siteUrl && siteUrl[0]) f.source = Utf8ToWide(siteUrl);
                f.date = ChromeMicrosToUnix(startTimeUs);
                f.completed = received;
                f.total = total;
                f.state = MapChromeDownloadState(chromeState);
                f.missing = (f.state == 2) && !FileExists(f.path);
                f.paused = false;
                f.remaining = -1;
                out.push_back(std::move(f));
            }
            sq.finalize(stmt);
        }
        sq.close(db);
    }

    if (!tempWal.empty()) DeleteTempFile(tempWal);
    DeleteTempFile(tempDb);
    return out;
}

} // namespace

void InvalidateDownloadsCache() {
    std::lock_guard<std::mutex> lk(g_dlMx);
    g_cacheTime.clear();
}

std::vector<LibraryFile> AllDownloadFiles(const std::string& profile) {
    if (profile.empty()) return {};
    double now = NowUnixSeconds();
    {
        std::lock_guard<std::mutex> lk(g_dlMx);
        auto it = g_cacheTime.find(profile);
        if (it != g_cacheTime.end() && (now - it->second) < 3.0) {
            return g_cache[profile];
        }
    }
    auto list = LoadProfileDownloadsFromDb(profile);
    {
        std::lock_guard<std::mutex> lk(g_dlMx);
        g_cache[profile] = list;
        g_cacheTime[profile] = now;
    }
    return list;
}

std::vector<LibraryFile> VisibleDownloadFiles(const std::string& profile) {
    auto hidden = HiddenIDs(profile, false);
    auto all = AllDownloadFiles(profile);
    std::vector<LibraryFile> out;
    out.reserve(all.size());
    for (auto& f : all) {
        if (!hidden.count(f.identifier)) out.push_back(std::move(f));
    }
    return out;
}

std::vector<LibraryFile> SharedMediaFiles(bool hidden) {
    std::vector<LibraryFile> out;
    for (const auto& profile : DiaListProfiles()) {
        auto hiddenSet = HiddenIDs(profile, false);
        for (auto& f : AllDownloadFiles(profile)) {
            if ((hiddenSet.count(f.identifier) > 0) == hidden) {
                out.push_back(std::move(f));
            }
        }
    }
    return out;
}

void HideDownloadFiles(const std::string& profile, const std::vector<LibraryFile>& files) {
    SetHidden(profile, files, true);
}

} // namespace SL
