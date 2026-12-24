#include "Library.h"
#include "../Common/Json.h"
#include "../Common/Platform.h"
#include "../Common/ThreadPool.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace SL {
namespace {

struct ArchiveCacheEntry {
    uint64_t fileSize = 0;
    uint64_t writeTime = 0;
    std::vector<LibraryFile> records;
};

std::mutex g_archMx;
std::map<std::string, ArchiveCacheEntry> g_archCache;

uint64_t FileWriteStamp(const std::wstring& path, uint64_t& outSize) {
    outSize = 0;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    ULARGE_INTEGER sz{}, wt{};
    sz.LowPart = data.nFileSizeLow; sz.HighPart = data.nFileSizeHigh;
    wt.LowPart = data.ftLastWriteTime.dwLowDateTime; wt.HighPart = data.ftLastWriteTime.dwHighDateTime;
    outSize = sz.QuadPart;
    return wt.QuadPart;
}

} // namespace

std::vector<LibraryFile> ParseArchiveJson(const std::string& jsonBytes, const std::string& profile) {
    std::vector<LibraryFile> records;
    if (jsonBytes.empty() || jsonBytes.size() > 32 * 1024 * 1024 || profile.empty()) return records;
    JsonValue decoded;
    if (!JsonValue::Parse(jsonBytes, decoded) || !decoded.isObject()) return records;
    if (decoded.at("version").asInt64(-1) != 2) return records;
    if (!decoded.at("containers").isArray()) return records;

    for (const auto& container : decoded.at("containers").asArray()) {
        if (!container.isObject()) continue;
        const auto& archivedProfile = container.at("id").at("profile").at("_0");
        if (!archivedProfile.isString() || archivedProfile.asString() != profile) continue;
        if (!container.at("archivedTabs").isArray()) continue;
        const auto& arr = container.at("archivedTabs").asArray();
        records.reserve(records.size() + arr.size());
        for (const auto& entry : arr) {
            if (!entry.isObject()) continue;
            if (!entry.at("id").isString() || !entry.at("url").isString() || !entry.at("archiveDate").isNumber()) continue;
            std::wstring url = Utf8ToWide(entry.at("url").asString());
            double appleDate = entry.at("archiveDate").asDouble(0.0);
            if (!CanOpenArchivedUrl(url) || !std::isfinite(appleDate)) continue;

            LibraryFile file;
            file.archived = true;
            file.profile = profile;
            file.state = 2;
            file.identifier = entry.at("id").asString();
            file.source = url;
            std::string titleUtf8 = entry.at("title").asString();
            if (!titleUtf8.empty()) {
                file.title = Utf8ToWide(titleUtf8);
            } else {
                std::wstring host = ExtractUrlHost(url);
                file.title = !host.empty() ? host : FileNameFromPath(url);
                if (file.title.empty()) file.title = L"Untitled tab";
            }
            file.spaceID = entry.at("spaceID").asString();
            file.date = AppleToUnixSeconds(appleDate);
            records.push_back(std::move(file));
        }
    }

    std::sort(records.begin(), records.end(), [](const LibraryFile& a, const LibraryFile& b) {
        return a.date > b.date;
    });
    return records;
}

void LoadArchiveAsync(const std::string& profile, std::function<void(std::vector<LibraryFile>)> cb) {
    if (!cb) return;
    std::wstring path = DiaStorableArchivePath();
    uint64_t fsize = 0;
    uint64_t ftime = path.empty() ? 0 : FileWriteStamp(path, fsize);

    // O(1) cache hit if StorableAutoArchive.json hasn't changed on disk.
    {
        std::lock_guard<std::mutex> lk(g_archMx);
        auto it = g_archCache.find(profile);
        if (it != g_archCache.end() && it->second.fileSize == fsize && it->second.writeTime == ftime && ftime != 0) {
            cb(it->second.records);
            return;
        }
    }

    PostWork([path, profile, fsize, ftime, cb = std::move(cb)]() {
        std::vector<LibraryFile> records;
        if (!path.empty()) {
            std::vector<uint8_t> bytes;
            if (ReadAllBytes(path, bytes, 32 * 1024 * 1024)) {
                std::string s(bytes.begin(), bytes.end());
                records = ParseArchiveJson(s, profile);
                std::lock_guard<std::mutex> lk(g_archMx);
                g_archCache[profile] = ArchiveCacheEntry{fsize, ftime, records};
            }
        }
        cb(std::move(records));
    });
}

} // namespace SL
