#include "Tasks.h"
#include "../Common/Retention.h"

namespace SL {

void TaskStore::MaintainRecovery() {
    if (!m_loaded || !m_error.empty() || m_cleared.empty()) return;
    double now = NowUnixSeconds();
    std::vector<TaskItem> kept;
    bool changed = false;
    for (auto& it : m_cleared) {
        if (LocalDeletionExpired(it.deletedAt, now)) {
            changed = true;
            continue;
        }
        if (!std::isfinite(it.deletedAt) || it.deletedAt <= 0.0) {
            it.deletedAt = now;
            changed = true;
        }
        kept.push_back(std::move(it));
    }
    if (changed) {
        m_cleared = std::move(kept);
        SaveToDisk();
    }
}

} // namespace SL
