#include "Platform.h"
#include "Json.h"

#include <commdlg.h>
#include <objidl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <memory>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <cwctype>
#include <mutex>

namespace SL {
namespace {

DiaTweakHost g_hostCopy{};
const DiaTweakHost* g_host = nullptr;
std::wstring g_baseDir;

constexpr double kAppleEpochOffset = 978307200.0; // 2001-01-01 00:00:00 UTC

bool HasReparsePoint(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

} // namespace

void SetHost(const DiaTweakHost* host) {
    if (host) {
        g_hostCopy = *host;
        g_host = &g_hostCopy;
        if (host->stateDir) {
            g_baseDir = JoinPath(host->stateDir(), L"library");
            EnsureDir(g_baseDir);
        }
    } else {
        g_host = nullptr;
    }
}

const DiaTweakHost* GetHost() { return g_host; }

bool PatchOn(const char* key) {
    if (!g_host || !g_host->tweakOn || !key) return false;
    return g_host->tweakOn(key);
}

std::wstring StateDir() {
    if (g_host && g_host->stateDir) return g_host->stateDir();
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    return n > 0 ? std::wstring(buf) + L"\\DiaTweaks" : L".";
}

std::wstring LibraryDir() {
    if (g_baseDir.empty()) {
        g_baseDir = JoinPath(StateDir(), L"library");
        EnsureDir(g_baseDir);
    }
    return g_baseDir;
}

void Log(const char* fmt, ...) {
    if (!g_host || !g_host->log || !fmt) return;
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_host->log("%s", buf);
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return s;
}

std::wstring Trim(std::wstring s) {
    size_t a = 0;
    while (a < s.size() && iswspace(s[a])) ++a;
    size_t b = s.size();
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool ContainsCaseInsensitive(const std::wstring& haystack, const std::wstring& needle) {
    if (needle.empty()) return true;
    return ToLower(haystack).find(ToLower(needle)) != std::wstring::npos;
}

std::wstring FileNameFromPath(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring ExtensionLower(const std::wstring& path) {
    std::wstring name = FileNameFromPath(path);
    size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return L"";
    return ToLower(name.substr(dot + 1));
}

std::wstring ParentDir(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"" : path.substr(0, pos);
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

std::string NewUuid() {
    GUID g{};
    CoCreateGuid(&g);
    char buf[40]{};
    std::snprintf(buf, sizeof(buf), "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                  g.Data1, g.Data2, g.Data3,
                  g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

bool IsValidUuid(const std::string& s) {
    // Exact canonical uppercase UUID: XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX
    if (s.size() != 36) return false;
    for (size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else {
            char c = s[i];
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
        }
    }
    return true;
}

bool IsValidProfileName(const std::string& s) {
    if (s.empty() || s.size() > 255) return false;
    if (s[0] == '.') return false;
    for (char c : s) {
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return false;
    }
    return true;
}

bool FileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DirExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool IsRealDirectory(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

bool IsRegularFile(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
           (attr & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

uint64_t FileSizeBytes(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    ULARGE_INTEGER sz{};
    sz.LowPart = data.nFileSizeLow;
    sz.HighPart = data.nFileSizeHigh;
    return sz.QuadPart;
}

bool EnsureDir(const std::wstring& path) {
    if (path.empty()) return false;
    if (DirExists(path)) return true;
    for (size_t i = 3; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == L'\\' || path[i] == L'/') {
            std::wstring sub = path.substr(0, i);
            CreateDirectoryW(sub.c_str(), nullptr);
        }
    }
    return DirExists(path);
}

bool WriteBytesAtomic(const std::wstring& path, const void* data, size_t size) {
    EnsureDir(ParentDir(path));
    std::wstring tmp = path + L".tmp." + std::to_wstring(GetCurrentThreadId()) + L"." + std::to_wstring(GetTickCount64());
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    size_t writtenTotal = 0;
    bool ok = true;
    while (writtenTotal < size) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(size - writtenTotal, 16 * 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(hf, ptr + writtenTotal, chunk, &written, nullptr)) { ok = false; break; }
        writtenTotal += written;
    }
    FlushFileBuffers(hf);
    CloseHandle(hf);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool ReadAllBytes(const std::wstring& path, std::vector<uint8_t>& out, size_t maxBytes) {
    out.clear();
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hf, &sz) || sz.QuadPart < 0 || static_cast<size_t>(sz.QuadPart) > maxBytes) {
        CloseHandle(hf);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    size_t readTotal = 0;
    while (readTotal < out.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(out.size() - readTotal, 16 * 1024 * 1024));
        DWORD got = 0;
        if (!ReadFile(hf, out.data() + readTotal, chunk, &got, nullptr) || got == 0) break;
        readTotal += got;
    }
    CloseHandle(hf);
    out.resize(readTotal);
    return true;
}

bool RemoveDirRecursive(const std::wstring& path) {
    if (!IsRealDirectory(path)) return false;
    std::wstring pat = JoinPath(path, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring child = JoinPath(path, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) RemoveDirectoryW(child.c_str());
                else RemoveDirRecursive(child);
            } else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return RemoveDirectoryW(path.c_str()) != FALSE;
}

bool CopyFileToTemp(const std::wstring& src, std::wstring& outTempPath) {
    wchar_t tempDir[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tempDir);
    if (n == 0 || n >= MAX_PATH) return false;
    wchar_t tempFile[MAX_PATH]{};
    if (!GetTempFileNameW(tempDir, L"dsl", 0, tempFile)) return false;
    // Open with full sharing so live Chromium/Dia DB locks don't block reading.
    HANDLE hSrc = CreateFileW(src.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hSrc == INVALID_HANDLE_VALUE) {
        DeleteFileW(tempFile);
        return false;
    }
    HANDLE hDst = CreateFileW(tempFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hDst == INVALID_HANDLE_VALUE) {
        CloseHandle(hSrc);
        DeleteFileW(tempFile);
        return false;
    }
    uint8_t buf[65536];
    DWORD got = 0;
    bool ok = true;
    while (ReadFile(hSrc, buf, sizeof(buf), &got, nullptr) && got > 0) {
        DWORD put = 0;
        if (!WriteFile(hDst, buf, got, &put, nullptr) || put != got) { ok = false; break; }
    }
    CloseHandle(hSrc);
    CloseHandle(hDst);
    if (!ok) {
        DeleteFileW(tempFile);
        return false;
    }
    outTempPath = tempFile;
    return true;
}

bool DeleteTempFile(const std::wstring& tempPath) {
    if (tempPath.empty()) return false;
    return DeleteFileW(tempPath.c_str()) != FALSE;
}

std::vector<std::wstring> ListDirectory(const std::wstring& dir, bool dirsOnly) {
    std::vector<std::wstring> out;
    if (!DirExists(dir)) return out;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (dirsOnly && !isDir) continue;
        if (!dirsOnly && isDir) continue;
        out.emplace_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

double NowUnixSeconds() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return (static_cast<double>(ui.QuadPart) - 116444736000000000.0) / 10000000.0;
}

double NowAppleReferenceSeconds() { return NowUnixSeconds() - kAppleEpochOffset; }
double AppleToUnixSeconds(double appleRefSec) { return appleRefSec + kAppleEpochOffset; }
double UnixToAppleSeconds(double unixSec) { return unixSec - kAppleEpochOffset; }

double StartOfDayUnix(double unixSec, int dayOffset) {
    time_t t = static_cast<time_t>(unixSec);
    struct tm lt{};
    localtime_s(&lt, &t);
    lt.tm_hour = 0;
    lt.tm_min = 0;
    lt.tm_sec = 0;
    lt.tm_mday += dayOffset;
    return static_cast<double>(mktime(&lt));
}

std::wstring FormatRelativeDate(double unixSec) {
    double diff = NowUnixSeconds() - unixSec;
    if (diff < 0) diff = 0;
    if (diff < 60) return L"Just now";
    if (diff < 3600) {
        int m = static_cast<int>(diff / 60);
        return std::to_wstring(m) + (m == 1 ? L" minute ago" : L" minutes ago");
    }
    if (diff < 86400) {
        int h = static_cast<int>(diff / 3600);
        return std::to_wstring(h) + (h == 1 ? L" hour ago" : L" hours ago");
    }
    int d = static_cast<int>(diff / 86400);
    if (d == 1) return L"Yesterday";
    if (d < 30) return std::to_wstring(d) + L" days ago";
    return FormatDateHeading(unixSec);
}

std::wstring FormatDateHeading(double unixSec) {
    double now = NowUnixSeconds();
    if (unixSec >= StartOfDayUnix(now, 0)) return L"Today";
    if (unixSec >= StartOfDayUnix(now, -1)) return L"Yesterday";
    time_t t = static_cast<time_t>(unixSec);
    struct tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[64]{};
    wcsftime(buf, 64, L"%B %d, %Y", &lt);
    // Strip leading zero from day
    std::wstring s(buf);
    size_t sp = s.find(L' ');
    if (sp != std::wstring::npos && sp + 2 < s.size() && s[sp + 1] == L'0') {
        s.erase(sp + 1, 1);
    }
    return s;
}

std::wstring FormatByteCount(int64_t bytes) {
    if (bytes < 0) bytes = 0;
    wchar_t buf[64]{};
    if (bytes < 1000) swprintf_s(buf, L"%lld B", static_cast<long long>(bytes));
    else if (bytes < 1000 * 1000) swprintf_s(buf, L"%.1f KB", bytes / 1000.0);
    else if (bytes < 1000LL * 1000 * 1000) swprintf_s(buf, L"%.1f MB", bytes / (1000.0 * 1000.0));
    else swprintf_s(buf, L"%.2f GB", bytes / (1000.0 * 1000.0 * 1000.0));
    return buf;
}

std::wstring FormatRemainingTime(int64_t seconds) {
    if (seconds <= 0) return L"";
    if (seconds < 60) return std::to_wstring(seconds) + L" sec remaining";
    int64_t minutes = seconds / 60 + ((seconds % 60) != 0 ? 1 : 0);
    if (minutes < 60) return std::to_wstring(minutes) + L" min remaining";
    int64_t hours = minutes / 60, rest = minutes % 60;
    if (hours < 24) {
        return rest ? (std::to_wstring(hours) + L" hr " + std::to_wstring(rest) + L" min remaining")
                    : (std::to_wstring(hours) + L" hr remaining");
    }
    int64_t days = hours / 24;
    hours %= 24;
    return hours ? (std::to_wstring(days) + L" d " + std::to_wstring(hours) + L" hr remaining")
                 : (std::to_wstring(days) + L" d remaining");
}

std::string EscapeHtml(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::wstring ExtractUrlHost(const std::wstring& url) {
    size_t schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring::npos) return L"";
    size_t start = schemeEnd + 3;
    size_t end = url.find_first_of(L"/?#", start);
    std::wstring host = end == std::wstring::npos ? url.substr(start) : url.substr(start, end - start);
    size_t at = host.rfind(L'@');
    if (at != std::wstring::npos) host = host.substr(at + 1);
    size_t colon = host.find(L':');
    if (colon != std::wstring::npos && host.front() != L'[') host = host.substr(0, colon);
    return host;
}

std::wstring ExtractUrlPath(const std::wstring& url) {
    size_t schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring::npos) return L"";
    size_t start = url.find(L'/', schemeEnd + 3);
    if (start == std::wstring::npos) return L"";
    size_t end = url.find_first_of(L"?#", start);
    return end == std::wstring::npos ? url.substr(start) : url.substr(start, end - start);
}

std::wstring ExtractUrlOrigin(const std::wstring& url) {
    size_t schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring::npos) return L"";
    size_t end = url.find_first_of(L"/?#", schemeEnd + 3);
    std::wstring origin = end == std::wstring::npos ? url : url.substr(0, end);
    return origin + L"/";
}

bool CanOpenArchivedUrl(const std::wstring& url) {
    size_t colon = url.find(L':');
    if (colon == std::wstring::npos) return false;
    std::wstring scheme = ToLower(url.substr(0, colon));
    if (scheme == L"http" || scheme == L"https" || scheme == L"dia" || scheme == L"chrome" || scheme == L"chrome-extension") {
        return !ExtractUrlHost(url).empty();
    }
    if (scheme == L"file") {
        return url.size() > 7;
    }
    if (scheme == L"about") {
        std::wstring spec = ToLower(url.substr(colon + 1));
        return spec == L"blank" || spec == L"newtab";
    }
    return false;
}

std::wstring DiaLocalCacheDir() {
    wchar_t localApp[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    if (n == 0) return L"";
    std::wstring packages = JoinPath(localApp, L"Packages");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(packages, L"TheBrowserCompany.Dia_*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                std::wstring candidate = JoinPath(packages, std::wstring(fd.cFileName) + L"\\LocalCache\\Local\\Dia");
                if (DirExists(candidate)) {
                    FindClose(h);
                    return candidate;
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::wstring unpackaged = JoinPath(localApp, L"Dia");
    return DirExists(unpackaged) ? unpackaged : L"";
}

std::wstring DiaUserDataDir() {
    std::wstring cache = DiaLocalCacheDir();
    if (cache.empty()) return L"";
    std::wstring ud = JoinPath(cache, L"User Data");
    return DirExists(ud) ? ud : L"";
}

std::wstring DiaStorableArchivePath() {
    std::wstring cache = DiaLocalCacheDir();
    return cache.empty() ? L"" : JoinPath(cache, L"StorableAutoArchive.json");
}

std::wstring DiaProfileDir(const std::string& profile) {
    if (!IsValidProfileName(profile)) return L"";
    std::wstring ud = DiaUserDataDir();
    return ud.empty() ? L"" : JoinPath(ud, Utf8ToWide(profile));
}

std::vector<std::string> DiaListProfiles() {
    std::vector<std::string> profiles;
    std::wstring ud = DiaUserDataDir();
    if (ud.empty()) return profiles;
    for (const auto& name : ListDirectory(ud, true)) {
        if (name == L"Default" || name.rfind(L"Profile ", 0) == 0) {
            std::wstring hist = JoinPath(JoinPath(ud, name), L"History");
            if (FileExists(hist)) profiles.push_back(WideToUtf8(name));
        }
    }
    std::sort(profiles.begin(), profiles.end(), [](const std::string& a, const std::string& b) {
        if (a == "Default") return b != "Default";
        if (b == "Default") return false;
        return a < b;
    });
    return profiles;
}

std::string DiaProfileDirForDisplayName(const std::wstring& displayName) {
    if (displayName.empty()) return "";
    std::wstring ud = DiaUserDataDir();
    if (ud.empty()) return "";
    std::wstring localState = JoinPath(ud, L"Local State");

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(localState.c_str(), GetFileExInfoStandard, &fad)) return "";
    uint64_t fsize = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
    uint64_t mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime;
    if (fsize > 8 * 1024 * 1024) return "";

    static std::mutex s_mx;
    static uint64_t s_cachedSize = 0;
    static uint64_t s_cachedMtime = 0;
    static std::wstring s_cachedPath;
    static std::vector<std::pair<std::wstring, std::string>> s_entries;

    std::lock_guard<std::mutex> lk(s_mx);
    if (s_cachedPath != localState || s_cachedSize != fsize || s_cachedMtime != mtime) {
        s_entries.clear();
        JsonValue root;
        if (JsonValue::ReadFile(localState, root, 8 * 1024 * 1024) && root.isObject()) {
            const auto& cache = root.at("profile").at("info_cache");
            if (cache.isObject()) {
                for (const auto& kv : cache.asObject()) {
                    if (!IsValidProfileName(kv.first) || !kv.second.isObject()) continue;
                    std::wstring nm = Trim(Utf8ToWide(kv.second.at("name").asString()));
                    if (!nm.empty()) s_entries.emplace_back(nm, kv.first);
                }
            }
        }
        s_cachedPath = localState;
        s_cachedSize = fsize;
        s_cachedMtime = mtime;
    }

    std::wstring want = Trim(displayName);
    std::string found;
    for (const auto& e : s_entries) {
        if (e.first == want) {
            if (!found.empty()) return ""; // ambiguous name -> match macOS ProfileIdentity.m
            found = e.second;
        }
    }
    return found;
}

std::string DiaActiveProfileName() {
    // Check Chromium Local State for last_used profile, falling back to Default / first profile.
    std::wstring ud = DiaUserDataDir();
    if (!ud.empty()) {
        std::wstring localState = JoinPath(ud, L"Local State");
        // Keep simple & fast: scan via file read if needed.
        // We don't want circular includes; read directly with simple search.
        std::vector<uint8_t> bytes;
        if (ReadAllBytes(localState, bytes, 4 * 1024 * 1024)) {
            std::string s(bytes.begin(), bytes.end());
            size_t pos = s.find("\"last_used\"");
            if (pos != std::string::npos) {
                size_t colon = s.find(':', pos + 11);
                if (colon != std::string::npos) {
                    size_t q1 = s.find('"', colon + 1);
                    if (q1 != std::string::npos) {
                        size_t q2 = s.find('"', q1 + 1);
                        if (q2 != std::string::npos) {
                            std::string prof = s.substr(q1 + 1, q2 - q1 - 1);
                            if (IsValidProfileName(prof) && DirExists(JoinPath(ud, Utf8ToWide(prof)))) {
                                return prof;
                            }
                        }
                    }
                }
            }
        }
    }
    auto list = DiaListProfiles();
    return list.empty() ? "Default" : list.front();
}

void ShellOpenPathOrUrl(const std::wstring& target) {
    if (target.empty()) return;
    ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ShellRevealFile(const std::wstring& path) {
    if (path.empty()) return;
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
    if (pidl) {
        SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
    } else {
        std::wstring arg = L"/select,\"" + path + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

bool ShellRecycleFiles(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return false;
    std::wstring multi;
    for (const auto& p : paths) {
        multi += p;
        multi.push_back(L'\0');
    }
    multi.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = multi.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOERRORUI | FOF_SILENT | FOF_NOCONFIRMATION;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool ClipboardCopyFiles(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return false;
    size_t bytes = sizeof(DROPFILES) + sizeof(wchar_t);
    for (const auto& p : paths) bytes += (p.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!hg) return false;
    auto* df = static_cast<DROPFILES*>(GlobalLock(hg));
    if (!df) { GlobalFree(hg); return false; }
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES));
    for (const auto& p : paths) {
        wmemcpy(dst, p.c_str(), p.size());
        dst += p.size() + 1;
    }
    GlobalUnlock(hg);
    if (!OpenClipboard(nullptr)) { GlobalFree(hg); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, hg)) { GlobalFree(hg); CloseClipboard(); return false; }
    CloseClipboard();
    return true;
}

static void EnsureGdiPlus() {
    static ULONG_PTR s_token = 0;
    if (!s_token) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&s_token, &input, nullptr);
    }
}

bool ClipboardCopyImageFile(const std::wstring& path) {
    EnsureGdiPlus();
    Gdiplus::Bitmap bmp(path.c_str());
    if (bmp.GetLastStatus() != Gdiplus::Ok) return false;
    HBITMAP hbm = nullptr;
    if (bmp.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &hbm) != Gdiplus::Ok || !hbm) return false;
    BITMAP bm{};
    GetObjectW(hbm, sizeof(bm), &bm);
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = bm.bmWidth;
    bi.biHeight = bm.bmHeight;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    size_t imgBytes = static_cast<size_t>(bm.bmWidth) * static_cast<size_t>(bm.bmHeight) * 4;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sizeof(bi) + imgBytes);
    if (!hg) { DeleteObject(hbm); return false; }
    void* mem = GlobalLock(hg);
    std::memcpy(mem, &bi, sizeof(bi));
    HDC hdc = GetDC(nullptr);
    GetDIBits(hdc, hbm, 0, bm.bmHeight, static_cast<uint8_t*>(mem) + sizeof(bi), reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS);
    ReleaseDC(nullptr, hdc);
    GlobalUnlock(hg);
    DeleteObject(hbm);
    if (!OpenClipboard(nullptr)) { GlobalFree(hg); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_DIB, hg)) { GlobalFree(hg); CloseClipboard(); return false; }
    CloseClipboard();
    return true;
}

static bool GetEncoderClsid(const wchar_t* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return false;
    std::vector<uint8_t> buf(size);
    auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(info[i].MimeType, format) == 0) {
            *pClsid = info[i].Clsid;
            return true;
        }
    }
    return false;
}

bool ClipboardReadImagePng(std::vector<uint8_t>& outPng) {
    outPng.clear();
    if (!IsClipboardFormatAvailable(CF_BITMAP) && !IsClipboardFormatAvailable(CF_DIB)) return false;
    if (!OpenClipboard(nullptr)) return false;
    HBITMAP hbm = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
    if (!hbm) { CloseClipboard(); return false; }
    EnsureGdiPlus();
    std::unique_ptr<Gdiplus::Bitmap> bmp(Gdiplus::Bitmap::FromHBITMAP(hbm, nullptr));
    CloseClipboard();
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) return false;
    CLSID pngClsid{};
    if (!GetEncoderClsid(L"image/png", &pngClsid)) return false;
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;
    bool ok = bmp->Save(stream, &pngClsid, nullptr) == Gdiplus::Ok;
    if (ok) {
        HGLOBAL hg = nullptr;
        if (SUCCEEDED(GetHGlobalFromStream(stream, &hg))) {
            SIZE_T sz = GlobalSize(hg);
            void* ptr = GlobalLock(hg);
            if (ptr && sz > 0) {
                outPng.assign(static_cast<uint8_t*>(ptr), static_cast<uint8_t*>(ptr) + sz);
            }
            GlobalUnlock(hg);
        }
    }
    stream->Release();
    return !outPng.empty();
}

bool OpenFileDialogForImages(HWND owner, std::vector<std::wstring>& outPaths) {
    outPaths.clear();
    std::vector<wchar_t> buf(32768, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Images\0*.png;*.jpg;*.jpeg;*.gif;*.webp;*.bmp;*.tif;*.tiff\0All Files\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = static_cast<DWORD>(buf.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    outPaths.emplace_back(buf.data());
    return true;
}

bool OpenFileDialogForEasel(HWND owner, std::wstring& outPath) {
    outPath.clear();
    wchar_t buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Portable Easel (*.easel;*.html)\0*.easel;*.html\0All Files\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    outPath = buf;
    return true;
}

bool SaveFileDialog(HWND owner, const std::wstring& defaultName, const wchar_t* filter, const wchar_t* defaultExt, std::wstring& outPath) {
    outPath.clear();
    wchar_t buf[MAX_PATH]{};
    wcsncpy_s(buf, defaultName.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = defaultExt;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return false;
    outPath = buf;
    return true;
}

void OpenUrlInNewTab(const std::wstring& url) {
    if (g_host && g_host->openInNewTab) {
        g_host->openInNewTab(url.c_str());
    } else {
        ShellOpenPathOrUrl(url);
    }
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(i + 1 < len ? kB64[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < len ? kB64[v & 63] : '=');
    }
    return out;
}

bool Base64Decode(const std::string& b64, std::vector<uint8_t>& out) {
    out.clear();
    static int8_t tbl[256];
    static bool init = false;
    if (!init) {
        std::memset(tbl, -1, sizeof(tbl));
        for (int i = 0; i < 64; ++i) tbl[static_cast<uint8_t>(kB64[i])] = static_cast<int8_t>(i);
        init = true;
    }
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : b64) {
        if (c == '=' || c == ' ' || c == '\r' || c == '\n' || c == '\t') continue;
        int8_t val = tbl[c];
        if (val < 0) return false;
        buf = (buf << 6) | static_cast<uint32_t>(val);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFF));
        }
    }
    return true;
}

} // namespace SL
