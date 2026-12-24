#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

#include "local_sdk.h"

namespace SL {

// Host bridge initialized in DiaTweak_Init.
void SetHost(const DiaTweakHost* host);
const DiaTweakHost* GetHost();
bool PatchOn(const char* key);
std::wstring StateDir();
std::wstring LibraryDir();
void Log(const char* fmt, ...);

// String conversions.
std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& w);
std::wstring ToLower(std::wstring s);
std::wstring Trim(std::wstring s);
bool ContainsCaseInsensitive(const std::wstring& haystack, const std::wstring& needle);
std::wstring FileNameFromPath(const std::wstring& path);
std::wstring ExtensionLower(const std::wstring& path);
std::wstring ParentDir(const std::wstring& path);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);

// UUID helpers matching macOS DPEaselUUID (strict uppercase canonical GUID).
std::string NewUuid();
bool IsValidUuid(const std::string& s);
bool IsValidProfileName(const std::string& s);

// Filesystem helpers.
bool FileExists(const std::wstring& path);
bool DirExists(const std::wstring& path);
bool IsRealDirectory(const std::wstring& path);
bool IsRegularFile(const std::wstring& path);
uint64_t FileSizeBytes(const std::wstring& path);
bool EnsureDir(const std::wstring& path);
bool WriteBytesAtomic(const std::wstring& path, const void* data, size_t size);
bool ReadAllBytes(const std::wstring& path, std::vector<uint8_t>& out, size_t maxBytes = 100 * 1024 * 1024);
bool RemoveDirRecursive(const std::wstring& path);
bool CopyFileToTemp(const std::wstring& src, std::wstring& outTempPath);
bool DeleteTempFile(const std::wstring& tempPath);
std::vector<std::wstring> ListDirectory(const std::wstring& dir, bool dirsOnly = false);

// Time helpers.
double NowUnixSeconds();
double NowAppleReferenceSeconds();
double AppleToUnixSeconds(double appleRefSec);
double UnixToAppleSeconds(double unixSec);
std::wstring FormatRelativeDate(double unixSec);
std::wstring FormatDateHeading(double unixSec);
std::wstring FormatByteCount(int64_t bytes);
std::wstring FormatRemainingTime(int64_t seconds);
double StartOfDayUnix(double unixSec, int dayOffset = 0);

// URL & HTML helpers.
std::string EscapeHtml(const std::string& s);
std::wstring ExtractUrlHost(const std::wstring& url);
std::wstring ExtractUrlPath(const std::wstring& url);
std::wstring ExtractUrlOrigin(const std::wstring& url);
bool CanOpenArchivedUrl(const std::wstring& url);

// Dia Windows profile & storage discovery.
std::wstring DiaLocalCacheDir();
std::wstring DiaUserDataDir();
std::wstring DiaStorableArchivePath();
std::wstring DiaProfileDir(const std::string& profile);
std::vector<std::string> DiaListProfiles();
std::string DiaProfileDirForDisplayName(const std::wstring& displayName);
std::string DiaActiveProfileName();

// Shell actions.
void ShellOpenPathOrUrl(const std::wstring& target);
void ShellRevealFile(const std::wstring& path);
bool ShellRecycleFiles(const std::vector<std::wstring>& paths);
bool ClipboardCopyFiles(const std::vector<std::wstring>& paths);
bool ClipboardCopyImageFile(const std::wstring& path);
bool ClipboardReadImagePng(std::vector<uint8_t>& outPng);
bool OpenFileDialogForImages(HWND owner, std::vector<std::wstring>& outPaths);
bool OpenFileDialogForEasel(HWND owner, std::wstring& outPath);
bool SaveFileDialog(HWND owner, const std::wstring& defaultName, const wchar_t* filter, const wchar_t* defaultExt, std::wstring& outPath);
void OpenUrlInNewTab(const std::wstring& url);

// Base64 helpers.
std::string Base64Encode(const uint8_t* data, size_t len);
bool Base64Decode(const std::string& b64, std::vector<uint8_t>& out);

} // namespace SL
