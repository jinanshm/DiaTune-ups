#pragma once

#include <functional>
#include <string>
#include <vector>
#include <winrt/Microsoft.UI.Xaml.h>

namespace SidebarLib {

struct TaskItem {
    std::wstring id;
    std::wstring text;
    bool completed = false;
    bool cleared = false;
};

class TaskStore {
public:
    static TaskStore& Shared();

    void SetBaseDir(const std::wstring& dir);
    void Load();
    void Save();

    std::vector<TaskItem> ActiveTasks() const;
    std::vector<TaskItem> CompletedTasks() const;
    std::vector<TaskItem> RecoverableTasks() const;
    std::vector<TaskItem> AllItems() const { return m_items; }

    void AddTask(const std::wstring& text);
    void ToggleTask(const std::wstring& id);
    void ClearTask(const std::wstring& id);
    void RestoreTask(const std::wstring& id);
    void DeleteForever(const std::wstring& id);

private:
    std::wstring m_path;
    std::vector<TaskItem> m_items;
    bool m_loaded = false;
};

// filter: 0 = All, 1 = Incomplete, 2 = Completed, 3 = Deleted
winrt::Microsoft::UI::Xaml::FrameworkElement BuildTasksView(
    const std::wstring& query,
    int filter,
    std::function<void()> onRefresh);

}  // namespace SidebarLib
