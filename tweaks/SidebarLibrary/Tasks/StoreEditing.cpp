#include "Tasks.h"
#include "../Common/Platform.h"

#include <algorithm>

namespace SL {

void TaskStore::Edit(const std::wstring& rawText, const std::string& id) {
    std::wstring text = Trim(rawText);
    if (!m_loaded || !m_error.empty() || text.empty() || text.size() > 4096) return;
    for (auto& it : m_items) {
        if (it.id == id) {
            if (it.text == text) return;
            it.text = text;
            SaveToDisk();
            return;
        }
    }
}

void TaskStore::Remove(const std::string& id) {
    if (!m_loaded || !m_error.empty() || (m_items.size() + m_cleared.size()) > 50000) return;
    for (auto it = m_items.begin(); it != m_items.end(); ++it) {
        if (it->id == id) {
            TaskItem copy = *it;
            copy.deletedAt = NowUnixSeconds();
            m_cleared.insert(m_cleared.begin(), std::move(copy));
            m_items.erase(it);
            SaveToDisk();
            return;
        }
    }
}

void TaskStore::Restore(const std::string& id) {
    if (!m_loaded || !m_error.empty() || (m_items.size() + m_cleared.size()) > 50000) return;
    for (auto it = m_cleared.begin(); it != m_cleared.end(); ++it) {
        if (it->id == id) {
            TaskItem copy = *it;
            copy.deletedAt = 0.0;
            m_items.insert(m_items.begin(), std::move(copy));
            m_cleared.erase(it);
            SaveToDisk();
            return;
        }
    }
}

void TaskStore::ClearCompleted() {
    if (!m_loaded || !m_error.empty() || (m_items.size() + m_cleared.size()) > 50000) return;
    double now = NowUnixSeconds();
    std::vector<TaskItem> kept;
    bool any = false;
    for (auto& it : m_items) {
        if (it.completed) {
            TaskItem copy = it;
            copy.deletedAt = now;
            m_cleared.insert(m_cleared.begin(), std::move(copy));
            any = true;
        } else {
            kept.push_back(std::move(it));
        }
    }
    if (!any) return;
    m_items = std::move(kept);
    SaveToDisk();
}

} // namespace SL
