#pragma once
// Port of Patches/SidebarLibrary/Retention.h
// Recovery starts at deletion, never at creation or last edit. Legacy trash gets a full grace period.

#include "Json.h"
#include "Platform.h"
#include <cmath>

namespace SL {

constexpr double kLocalRecoveryPeriod = 30.0 * 24.0 * 60.0 * 60.0;

inline bool LocalDeletionExpired(double deletedAt, double now) {
    return std::isfinite(deletedAt) && deletedAt > 0.0 && (now - deletedAt) >= kLocalRecoveryPeriod;
}

inline std::wstring LocalDeletionMarker(const std::wstring& dir) {
    return JoinPath(dir, L"deleted.json");
}

inline bool LocalRecordDeletion(const std::wstring& dir, double now) {
    if (!IsRealDirectory(dir)) return false;
    JsonValue obj(JsonValue::Object{});
    obj.set("schema", 1);
    obj.set("deletedAt", now);
    return JsonValue::WriteFileAtomic(LocalDeletionMarker(dir), obj, false);
}

inline bool LocalReadDeletionTime(const std::wstring& dir, double& outDeletedAt) {
    outDeletedAt = 0.0;
    std::wstring marker = LocalDeletionMarker(dir);
    if (!IsRegularFile(marker)) return false;
    if (FileSizeBytes(marker) > 1024) return false;
    JsonValue v;
    if (!JsonValue::ReadFile(marker, v, 1024)) return false;
    if (!v.isObject() || v.at("schema").asInt64(-1) != 1) return false;
    if (!v.at("deletedAt").isNumber()) return false;
    double t = v.at("deletedAt").asDouble(0.0);
    if (!std::isfinite(t) || t <= 0.0) return false;
    outDeletedAt = t;
    return true;
}

inline void LocalMaintainTrash(const std::wstring& trashDir, double now) {
    if (!IsRealDirectory(trashDir)) return;
    for (const auto& name : ListDirectory(trashDir, true)) {
        std::string utf8 = WideToUtf8(name);
        if (!IsValidUuid(utf8)) continue;
        std::wstring child = JoinPath(trashDir, name);
        if (!IsRealDirectory(child)) continue;
        double stamp = 0.0;
        if (!LocalReadDeletionTime(child, stamp)) {
            LocalRecordDeletion(child, now);
            continue;
        }
        if (LocalDeletionExpired(stamp, now)) {
            RemoveDirRecursive(child);
        }
    }
}

} // namespace SL
