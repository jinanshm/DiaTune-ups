#include "Library.h"
#include "../Common/Platform.h"
#include "../Easels/Easels.h"

namespace SL {

bool IsEaselArchivedFile(const LibraryFile& file) {
    if (!file.archived) return false;
    return !EaselStore::Shared().IdentifierForUrl(file.source).empty();
}

std::wstring FileDetailText(const LibraryFile& file) {
    std::wstring host = ExtractUrlHost(file.source);
    if (host.rfind(L"www.", 0) == 0) host = host.substr(4);
    if (IsEaselArchivedFile(file)) return L"Easel";
    if (file.archived) {
        if (!host.empty()) {
            std::wstring p = ExtractUrlPath(file.source);
            return (p == L"/" ? host : host + p);
        }
        return file.source;
    }
    if (file.state == 1) {
        std::wstring done = FormatByteCount(file.completed > 0 ? file.completed : 0);
        std::wstring total = file.total > 0 ? FormatByteCount(file.total) : L"?";
        std::wstring timeStr = file.remaining > 0 ? (L" \x00B7 " + FormatRemainingTime(file.remaining)) : L"";
        return (file.paused ? L"Paused \x00B7 " : L"Downloading \x00B7 ") + done + L" / " + total + timeStr;
    }
    if (file.missing) return L"File moved or deleted";
    if (file.state == 4) return L"Download interrupted";
    std::wstring kind = IsMediaFile(file)
        ? (IsMovieExtension(ExtensionLower(file.path)) ? L"Video" : L"Image")
        : L"Download";
    return host.empty() ? kind : (kind + L" from " + host);
}

} // namespace SL
