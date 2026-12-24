#include "Tasks.h"
#include "../Common/Json.h"
#include "../Common/Platform.h"

#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace SL {
namespace {

std::mutex g_storesMx;
std::map<std::string, std::unique_ptr<TaskStore>> g_profileStores;

bool ValidTaskArray(const JsonValue& arr, std::set<std::string>& ids, std::vector<TaskItem>& out) {
    if (!arr.isArray() || arr.asArray().size() > 50000) return false;
    for (const auto& entry : arr.asArray()) {
        if (!entry.isObject()) return false;
        if (!entry.at("id").isString() || !entry.at("text").isString() ||
            !entry.at("completed").isBool() || !entry.at("created").isNumber()) return false;
        std::string id = entry.at("id").asString();
        if (!IsValidUuid(id) || ids.count(id)) return false;
        std::wstring text = Utf8ToWide(entry.at("text").asString());
        if (text.empty() || text.size() > 4096) return false;
        ids.insert(id);
        TaskItem item;
        item.id = id;
        item.text = text;
        item.completed = entry.at("completed").asBool();
        item.created = entry.at("created").asDouble();
        if (entry.at("deletedAt").isNumber() && std::isfinite(entry.at("deletedAt").asDouble())) {
            item.deletedAt = entry.at("deletedAt").asDouble();
        }
        out.push_back(std::move(item));
    }
    return true;
}

JsonValue SerializeTasks(const std::vector<TaskItem>& list, bool includeDeletedAt) {
    JsonValue::Array arr;
    arr.reserve(list.size());
    for (const auto& it : list) {
        JsonValue obj(JsonValue::Object{});
        obj.set("id", it.id);
        obj.set("text", WideToUtf8(it.text));
        obj.set("completed", it.completed);
        obj.set("created", it.created);
        if (includeDeletedAt && it.deletedAt > 0.0) {
            obj.set("deletedAt", it.deletedAt);
        }
        arr.push_back(std::move(obj));
    }
    return JsonValue(std::move(arr));
}

} // namespace

TaskStore& TaskStore::Shared() {
    return StoreForProfile("Profile 1");
}

TaskStore& TaskStore::StoreForProfile(const std::string& profile) {
    std::string prof = IsValidProfileName(profile) ? profile : "Default";
    std::lock_guard<std::mutex> lk(g_storesMx);
    auto it = g_profileStores.find(prof);
    if (it == g_profileStores.end()) {
        // Strictly isolate each Windows profile ("Default" keeps root Tasks/,
        // all other profiles like "Profile 1", "Profile 2", "Profile 3" get Tasks/Profiles/<prof>/).
        std::wstring root = (prof == "Default")
            ? JoinPath(LibraryDir(), L"Tasks")
            : JoinPath(JoinPath(LibraryDir(), L"Tasks\\Profiles"), Utf8ToWide(prof));
        auto store = std::make_unique<TaskStore>(root);
        auto* ptr = store.get();
        g_profileStores[prof] = std::move(store);
        ptr->MaintainRecovery();
        return *ptr;
    }
    it->second->MaintainRecovery();
    return *it->second;
}

void TaskStore::FlushAll() {
    std::lock_guard<std::mutex> lk(g_storesMx);
    for (auto& kv : g_profileStores) kv.second->Flush();
}

TaskStore::TaskStore(const std::wstring& rootDir) : m_rootDir(rootDir) {
    LoadFromDisk();
}

void TaskStore::LoadFromDisk() {
    std::wstring path = JoinPath(m_rootDir, L"tasks.json");
    if (!FileExists(path)) {
        m_loaded = true;
        return;
    }
    JsonValue snapshot;
    if (!JsonValue::ReadFile(path, snapshot, 32 * 1024 * 1024) || !snapshot.isObject() ||
        snapshot.at("schema").asInt64(-1) != 1) {
        m_error = L"Saved tasks could not be read. The original file has been preserved.";
        m_loaded = true;
        return;
    }
    std::set<std::string> ids;
    std::vector<TaskItem> items, cleared;
    if (!ValidTaskArray(snapshot.at("items"), ids, items) ||
        !ValidTaskArray(snapshot.at("cleared"), ids, cleared)) {
        m_error = L"Saved tasks could not be read. The original file has been preserved.";
        m_loaded = true;
        return;
    }
    m_items = std::move(items);
    m_cleared = std::move(cleared);
    m_loaded = true;
}

void TaskStore::SaveToDisk() {
    JsonValue snap(JsonValue::Object{});
    snap.set("schema", 1);
    snap.set("items", SerializeTasks(m_items, false));
    snap.set("cleared", SerializeTasks(m_cleared, true));
    std::string err;
    if (!JsonValue::WriteFileAtomic(JoinPath(m_rootDir, L"tasks.json"), snap, true, &err)) {
        m_error = L"Could not save tasks: " + Utf8ToWide(err);
    }
    Publish();
}

void TaskStore::Publish() {
    if (m_onChanged) m_onChanged();
}

bool TaskStore::Add(const std::wstring& rawText) {
    std::wstring text = Trim(rawText);
    if (!m_loaded || !m_error.empty() || text.empty() || text.size() > 4096 || m_items.size() >= 50000) {
        return false;
    }
    TaskItem item;
    item.id = NewUuid();
    item.text = text;
    item.completed = false;
    item.created = NowUnixSeconds();
    m_items.insert(m_items.begin(), std::move(item));
    SaveToDisk();
    return true;
}

void TaskStore::SetCompleted(bool completed, const std::string& id) {
    if (!m_loaded || !m_error.empty()) return;
    for (auto& it : m_items) {
        if (it.id == id) {
            if (it.completed == completed) return;
            it.completed = completed;
            SaveToDisk();
            return;
        }
    }
}

void TaskStore::Clear() {
    if (!m_loaded || !m_error.empty() || m_items.empty() || (m_items.size() + m_cleared.size()) > 50000) return;
    double now = NowUnixSeconds();
    for (auto it = m_items.rbegin(); it != m_items.rend(); ++it) {
        TaskItem copy = *it;
        copy.deletedAt = now;
        m_cleared.insert(m_cleared.begin(), std::move(copy));
    }
    m_items.clear();
    SaveToDisk();
}

void TaskStore::RestoreCleared() {
    if (!m_loaded || !m_error.empty() || m_cleared.empty() || (m_items.size() + m_cleared.size()) > 50000) return;
    for (auto it = m_cleared.rbegin(); it != m_cleared.rend(); ++it) {
        TaskItem copy = *it;
        copy.deletedAt = 0.0;
        m_items.insert(m_items.begin(), std::move(copy));
    }
    m_cleared.clear();
    SaveToDisk();
}

void TaskStore::Flush() {
    // Atomic writes happen synchronously on mutation in this port.
}

} // namespace SL
