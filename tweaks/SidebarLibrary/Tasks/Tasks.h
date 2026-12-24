#pragma once
// Port of Patches/Tasks/Tasks.h and StoreInternal.h

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>

namespace SL {

struct TaskItem {
    std::string id;
    std::wstring text;
    bool completed = false;
    double created = 0.0;
    double deletedAt = 0.0; // 0 if active
};

class TaskStore {
public:
    static TaskStore& Shared();
    static TaskStore& StoreForProfile(const std::string& profile);
    static void FlushAll();

    explicit TaskStore(const std::wstring& rootDir);

    const std::vector<TaskItem>& items() const { return m_items; }
    const std::vector<TaskItem>& cleared() const { return m_cleared; }
    bool loaded() const { return m_loaded; }
    const std::wstring& error() const { return m_error; }

    bool Add(const std::wstring& text);
    void SetCompleted(bool completed, const std::string& id);
    void Clear();
    void RestoreCleared();
    void Flush();

    // StoreEditing.cpp
    void Edit(const std::wstring& text, const std::string& id);
    void Remove(const std::string& id);
    void Restore(const std::string& id);
    void ClearCompleted();

    // Retention.cpp
    void MaintainRecovery();

    void SetOnChanged(std::function<void()> cb) { m_onChanged = std::move(cb); }

private:
    void LoadFromDisk();
    void SaveToDisk();
    void Publish();

    std::wstring m_rootDir;
    std::vector<TaskItem> m_items;
    std::vector<TaskItem> m_cleared;
    bool m_loaded = false;
    std::wstring m_error;
    std::function<void()> m_onChanged;
    mutable std::mutex m_mx;
};

void TasksRegisterLibrarySection();

winrt::Microsoft::UI::Xaml::FrameworkElement BuildTaskCell(
    const TaskItem& item,
    bool deletedView,
    TaskStore* store,
    std::function<void()> onChanged,
    std::function<void(const winrt::Microsoft::UI::Xaml::FrameworkElement&)> onDeleteVisual);

} // namespace SL
