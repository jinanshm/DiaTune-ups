#pragma once

#include <string>
#include <utility>
#include <vector>

namespace LocalTweaks {

struct LocalPatchInfo {
    std::wstring key;
    std::wstring title;
    std::wstring detail;
    std::wstring section;
    std::wstring icon;
    bool defaultOn = false;
    int order = 1000;
    std::wstring requiresKey;
    std::wstring disabledByKey;
    std::vector<std::pair<std::wstring, std::wstring>> choices;
};

struct LocalItemInfo {
    std::wstring id;
    std::wstring kind;    // "dll", "cpp", "folder"
    std::wstring status;  // "loaded", "ready", "incompatible", "failed"
    std::wstring error;
    std::wstring path;
    std::vector<LocalPatchInfo> patches;
};

void Init();
void Tick();
void ElementAdded(const std::wstring& name);
void NotifyApply(const std::wstring& key, bool on, const std::wstring& value);
void Shutdown();

bool IsEnabled();
void SetEnabled(bool on);

std::wstring LocalDir();
std::vector<LocalItemInfo> GetItems();
std::vector<LocalPatchInfo> GetPatches();

bool HasKey(const std::wstring& key);
bool GetDefaultOn(const std::wstring& key);
std::wstring GetDefaultValue(const std::wstring& key);

// Built-in key collision check hook (implemented in diatweaks-xaml.cpp).
bool IsBuiltInKey(const std::wstring& key);

}  // namespace LocalTweaks
