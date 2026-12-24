#include "Library.h"
#include "../Common/Platform.h"

#include <algorithm>
#include <set>

namespace SL {
namespace {

const std::set<std::wstring>& ImageExts() {
    static const std::set<std::wstring> s = {
        L"png", L"jpg", L"jpeg", L"gif", L"webp", L"bmp", L"ico", L"svg",
        L"tif", L"tiff", L"heic", L"heif", L"avif", L"jxl"
    };
    return s;
}

const std::set<std::wstring>& MovieExts() {
    static const std::set<std::wstring> s = {
        L"mp4", L"mov", L"m4v", L"webm", L"mkv", L"avi", L"wmv", L"flv", L"mpg", L"mpeg", L"ogv"
    };
    return s;
}

} // namespace

bool IsMovieExtension(const std::wstring& extLower) {
    return MovieExts().count(extLower) > 0;
}

bool IsMediaFile(const LibraryFile& file) {
    std::wstring ext = ExtensionLower(file.path);
    if (ext.empty() || ext.size() > 128) return false;
    return ImageExts().count(ext) > 0 || MovieExts().count(ext) > 0;
}

std::vector<LibraryFile> FilterFiles(const std::vector<LibraryFile>& files, const std::wstring& query, int filterIndex, bool media) {
    std::wstring trimmed = Trim(query);
    std::vector<LibraryFile> result;
    result.reserve(files.size());
    for (const auto& file : files) {
        if (file.path.empty() || file.state == 3) continue;
        if (media && (!IsMediaFile(file) || file.state != 2)) continue;
        if (media && !FileExists(file.path)) continue;
        if (filterIndex == 1 && file.state != 2) continue;
        if (filterIndex == 2 && file.state != 1) continue;
        if (!trimmed.empty() && !ContainsCaseInsensitive(FileNameFromPath(file.path), trimmed)) continue;
        result.push_back(file);
    }
    std::sort(result.begin(), result.end(), [](const LibraryFile& a, const LibraryFile& b) {
        if (a.date != b.date) return a.date > b.date;
        return a.identifier < b.identifier;
    });
    return result;
}

} // namespace SL
