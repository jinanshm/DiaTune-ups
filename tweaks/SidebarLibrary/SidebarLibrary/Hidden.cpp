#include "Library.h"
#include "../Common/Json.h"
#include "../Common/Platform.h"

#include <mutex>

namespace SL {
namespace {

std::mutex g_settingsMx;

std::wstring SettingsPath() {
    return JoinPath(LibraryDir(), L"settings.json");
}

JsonValue LoadSettings() {
    JsonValue v;
    if (!JsonValue::ReadFile(SettingsPath(), v, 8 * 1024 * 1024) || !v.isObject()) {
        return JsonValue(JsonValue::Object{});
    }
    return v;
}

void SaveSettings(const JsonValue& v) {
    JsonValue::WriteFileAtomic(SettingsPath(), v, true);
}

std::string HiddenKey(bool archive) {
    return archive ? "sidebarLibraryHiddenArchive" : "sidebarLibraryHiddenFiles";
}

} // namespace

std::string GetSavedSection() {
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    std::string s = v.at("sidebarLibrarySection").asString();
    return s.empty() ? "Downloads" : s;
}

void SetSavedSection(const std::string& section) {
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    v.set("sidebarLibrarySection", section);
    SaveSettings(v);
}

std::set<std::string> HiddenIDs(const std::string& profile, bool archive) {
    std::set<std::string> out;
    if (profile.empty()) return out;
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    const auto& arr = v.at(HiddenKey(archive)).at(profile).asArray();
    for (const auto& item : arr) {
        if (item.isString() && !item.asString().empty()) out.insert(item.asString());
    }
    return out;
}

void SetHidden(const std::string& profile, const std::vector<LibraryFile>& files, bool hidden) {
    if (profile.empty() || files.empty()) return;
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    for (const auto& file : files) {
        if (file.identifier.empty()) continue;
        std::string owner = file.profile.empty() ? profile : file.profile;
        std::string key = HiddenKey(file.archived);
        JsonValue map = v.at(key).isObject() ? v.at(key) : JsonValue(JsonValue::Object{});
        std::set<std::string> ids;
        for (const auto& item : map.at(owner).asArray()) {
            if (item.isString()) ids.insert(item.asString());
        }
        if (hidden) ids.insert(file.identifier);
        else ids.erase(file.identifier);
        JsonValue::Array arr;
        for (const auto& id : ids) arr.emplace_back(id);
        map.set(owner, JsonValue(std::move(arr)));
        v.set(key, std::move(map));
    }
    SaveSettings(v);
}

void RestoreHidden(const std::string& profile, bool archive) {
    if (profile.empty()) return;
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    std::string key = HiddenKey(archive);
    if (v.at(key).isObject()) {
        JsonValue map = v.at(key);
        map.mutableObject().erase(profile);
        v.set(key, std::move(map));
        SaveSettings(v);
    }
}

size_t HiddenMediaCount() {
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    size_t count = 0;
    const auto& obj = v.at(HiddenKey(false)).asObject();
    for (const auto& kv : obj) {
        count += kv.second.asArray().size();
    }
    return count;
}

void RestoreHiddenMedia() {
    std::lock_guard<std::mutex> lk(g_settingsMx);
    JsonValue v = LoadSettings();
    v.set(HiddenKey(false), JsonValue(JsonValue::Object{}));
    SaveSettings(v);
}

} // namespace SL
