#include "Tasks.h"

#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>

namespace mux = winrt::Microsoft::UI::Xaml;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;
namespace muxi = winrt::Microsoft::UI::Xaml::Input;
namespace muxm = winrt::Microsoft::UI::Xaml::Media;

namespace SidebarLib {
namespace {

std::wstring MakeId() {
    static unsigned long s_seq = 1;
    wchar_t buf[64]{};
    swprintf_s(buf, _countof(buf), L"%llu-%lu", GetTickCount64(), s_seq++);
    return buf;
}

std::wstring EscapeField(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (c == L'\n' || c == L'\r' || c == L'\t') out += L' ';
        else out += c;
    }
    return out;
}

bool ContainsNoCase(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != hay.end();
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
    return out;
}

muxm::SolidColorBrush Brush(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return muxm::SolidColorBrush(winrt::Windows::UI::Color{a, r, g, b});
}

}  // namespace

TaskStore& TaskStore::Shared() {
    static TaskStore s_instance;
    return s_instance;
}

void TaskStore::SetBaseDir(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
    m_path = dir + L"\\tasks.tsv";
    if (!m_loaded) Load();
}

void TaskStore::Load() {
    m_items.clear();
    m_loaded = true;
    if (m_path.empty()) return;

    HANDLE hf = CreateFileW(m_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;

    DWORD sz = GetFileSize(hf, nullptr);
    std::string data;
    if (sz > 0 && sz < 4 * 1024 * 1024) {
        data.resize(sz);
        DWORD read = 0;
        ReadFile(hf, data.data(), sz, &read, nullptr);
    }
    CloseHandle(hf);

    size_t pos = 0;
    while (pos < data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string line = data.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = eol + 1;

        size_t t1 = line.find('\t');
        size_t t2 = (t1 == std::string::npos) ? std::string::npos : line.find('\t', t1 + 1);
        size_t t3 = (t2 == std::string::npos) ? std::string::npos : line.find('\t', t2 + 1);
        if (t1 == std::string::npos || t2 == std::string::npos || t3 == std::string::npos) continue;

        TaskItem item;
        item.id = Utf8ToWide(line.substr(0, t1));
        item.completed = (line.substr(t1 + 1, t2 - t1 - 1) == "1");
        item.cleared = (line.substr(t2 + 1, t3 - t2 - 1) == "1");
        item.text = Utf8ToWide(line.substr(t3 + 1));
        if (!item.id.empty() && !item.text.empty()) {
            m_items.push_back(std::move(item));
        }
    }
}

void TaskStore::Save() {
    if (m_path.empty()) return;
    std::string out;
    for (const auto& it : m_items) {
        out += WideToUtf8(it.id);
        out += '\t';
        out += (it.completed ? '1' : '0');
        out += '\t';
        out += (it.cleared ? '1' : '0');
        out += '\t';
        out += WideToUtf8(EscapeField(it.text));
        out += '\n';
    }
    std::wstring tmp = m_path + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hf, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
        CloseHandle(hf);
        MoveFileExW(tmp.c_str(), m_path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

std::vector<TaskItem> TaskStore::ActiveTasks() const {
    std::vector<TaskItem> out;
    for (const auto& it : m_items) {
        if (!it.completed && !it.cleared) out.push_back(it);
    }
    return out;
}

std::vector<TaskItem> TaskStore::CompletedTasks() const {
    std::vector<TaskItem> out;
    for (const auto& it : m_items) {
        if (it.completed && !it.cleared) out.push_back(it);
    }
    return out;
}

std::vector<TaskItem> TaskStore::RecoverableTasks() const {
    std::vector<TaskItem> out;
    for (const auto& it : m_items) {
        if (it.cleared) out.push_back(it);
    }
    return out;
}

void TaskStore::AddTask(const std::wstring& text) {
    if (text.empty()) return;
    TaskItem item;
    item.id = MakeId();
    item.text = EscapeField(text);
    m_items.insert(m_items.begin(), std::move(item));
    Save();
}

void TaskStore::ToggleTask(const std::wstring& id) {
    for (auto& it : m_items) {
        if (it.id == id) {
            it.completed = !it.completed;
            Save();
            return;
        }
    }
}

void TaskStore::ClearTask(const std::wstring& id) {
    for (auto& it : m_items) {
        if (it.id == id) {
            it.cleared = true;
            Save();
            return;
        }
    }
}

void TaskStore::RestoreTask(const std::wstring& id) {
    for (auto& it : m_items) {
        if (it.id == id) {
            it.completed = false;
            it.cleared = false;
            Save();
            return;
        }
    }
}

void TaskStore::DeleteForever(const std::wstring& id) {
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
        [&](const TaskItem& it) { return it.id == id; }), m_items.end());
    Save();
}

mux::FrameworkElement BuildTasksView(
    const std::wstring& query,
    int filter,
    std::function<void()> onRefresh) {
    // Match TaskView.m: scrollable task list on top, bottom-docked rounded composer
    muxc::Grid root;
    muxc::RowDefinition r0, r1;
    r0.Height(mux::GridLength{1, mux::GridUnitType::Star});
    r1.Height(mux::GridLengthHelper::Auto());
    root.RowDefinitions().Append(r0);
    root.RowDefinitions().Append(r1);

    std::vector<TaskItem> shown;
    for (const auto& t : TaskStore::Shared().AllItems()) {
        if (!ContainsNoCase(t.text, query)) continue;
        if (filter == 3) {
            if (t.cleared) shown.push_back(t);
        } else if (filter == 2) {
            if (!t.cleared && t.completed) shown.push_back(t);
        } else if (filter == 1) {
            if (!t.cleared && !t.completed) shown.push_back(t);
        } else {
            if (!t.cleared) shown.push_back(t);
        }
    }

    muxc::ScrollViewer scroll;
    muxc::StackPanel list;
    list.Spacing(4);
    list.Padding(mux::Thickness{4, 4, 4, 8});

    if (shown.empty()) {
        muxc::TextBlock empty;
        empty.Text(!query.empty() ? L"No matching tasks"
                   : filter == 3   ? L"No deleted tasks"
                   : filter == 2   ? L"No completed tasks yet"
                                   : L"All clear. Add a task below.");
        empty.FontSize(14);
        empty.HorizontalAlignment(mux::HorizontalAlignment::Center);
        empty.Foreground(Brush(255, 150, 150, 158));
        empty.Margin(mux::Thickness{16, 48, 16, 16});
        list.Children().Append(empty);
    } else {
        for (const auto& t : shown) {
            muxc::Border cell;
            cell.MinHeight(50);
            cell.CornerRadius(mux::CornerRadius{10, 10, 10, 10});
            cell.Background(Brush(26, 255, 255, 255));
            cell.Padding(mux::Thickness{12, 8, 10, 8});

            muxc::Grid row;
            row.ColumnSpacing(10);
            muxc::ColumnDefinition c0, c1, c2;
            c0.Width(mux::GridLengthHelper::Auto());
            c1.Width(mux::GridLength{1, mux::GridUnitType::Star});
            c2.Width(mux::GridLengthHelper::Auto());
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);

            std::wstring tid = t.id;
            if (filter != 3) {
                muxc::CheckBox cb;
                cb.MinWidth(0);
                cb.Padding(mux::Thickness{0, 0, 0, 0});
                cb.IsChecked(t.completed);
                cb.VerticalAlignment(mux::VerticalAlignment::Center);
                cb.Checked([tid, onRefresh](auto&&, auto&&) {
                    TaskStore::Shared().ToggleTask(tid);
                    if (onRefresh) onRefresh();
                });
                cb.Unchecked([tid, onRefresh](auto&&, auto&&) {
                    TaskStore::Shared().ToggleTask(tid);
                    if (onRefresh) onRefresh();
                });
                muxc::Grid::SetColumn(cb, 0);
                row.Children().Append(cb);
            }

            muxc::TextBlock lbl;
            lbl.Text(t.text);
            lbl.FontSize(14);
            lbl.TextWrapping(mux::TextWrapping::Wrap);
            lbl.VerticalAlignment(mux::VerticalAlignment::Center);
            if (t.completed || t.cleared) {
                lbl.Foreground(Brush(255, 145, 145, 152));
            }
            muxc::Grid::SetColumn(lbl, 1);
            row.Children().Append(lbl);

            if (t.cleared) {
                muxc::StackPanel btns;
                btns.Orientation(muxc::Orientation::Horizontal);
                btns.Spacing(4);
                muxc::Button resBtn;
                resBtn.Content(winrt::box_value(L"Restore"));
                resBtn.FontSize(11);
                resBtn.Click([tid, onRefresh](auto&&, auto&&) {
                    TaskStore::Shared().RestoreTask(tid);
                    if (onRefresh) onRefresh();
                });
                btns.Children().Append(resBtn);
                muxc::Button delBtn;
                delBtn.Content(winrt::box_value(L"\uE74D"));
                delBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
                delBtn.FontSize(12);
                delBtn.Click([tid, onRefresh](auto&&, auto&&) {
                    TaskStore::Shared().DeleteForever(tid);
                    if (onRefresh) onRefresh();
                });
                btns.Children().Append(delBtn);
                muxc::Grid::SetColumn(btns, 2);
                row.Children().Append(btns);
            } else {
                muxc::Button delBtn;
                delBtn.Content(winrt::box_value(L"\uE711"));
                delBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
                delBtn.FontSize(11);
                delBtn.Background(Brush(0, 0, 0, 0));
                delBtn.BorderThickness(mux::Thickness{0, 0, 0, 0});
                delBtn.Click([tid, onRefresh](auto&&, auto&&) {
                    TaskStore::Shared().ClearTask(tid);
                    if (onRefresh) onRefresh();
                });
                muxc::Grid::SetColumn(delBtn, 2);
                row.Children().Append(delBtn);
            }

            cell.Child(row);
            list.Children().Append(cell);
        }
    }

    scroll.Content(list);
    muxc::Grid::SetRow(scroll, 0);
    root.Children().Append(scroll);

    // Bottom-docked rounded composer (46px tall, radius 12) matching TaskView.m
    muxc::Border composer;
    composer.Height(46);
    composer.Margin(mux::Thickness{4, 8, 4, 2});
    composer.CornerRadius(mux::CornerRadius{12, 12, 12, 12});
    composer.Background(Brush(45, 255, 255, 255));
    composer.BorderThickness(mux::Thickness{1, 1, 1, 1});
    composer.BorderBrush(Brush(35, 255, 255, 255));
    composer.Padding(mux::Thickness{10, 0, 6, 0});

    muxc::Grid compGrid;
    compGrid.ColumnSpacing(6);
    muxc::ColumnDefinition cc0, cc1;
    cc0.Width(mux::GridLength{1, mux::GridUnitType::Star});
    cc1.Width(mux::GridLengthHelper::Auto());
    compGrid.ColumnDefinitions().Append(cc0);
    compGrid.ColumnDefinitions().Append(cc1);

    muxc::TextBox input;
    input.PlaceholderText(L"Add a task\u2026");
    input.BorderThickness(mux::Thickness{0, 0, 0, 0});
    input.Background(Brush(0, 0, 0, 0));
    input.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::Grid::SetColumn(input, 0);
    compGrid.Children().Append(input);

    muxc::Button addBtn;
    addBtn.Width(32);
    addBtn.Height(32);
    addBtn.Padding(mux::Thickness{0, 0, 0, 0});
    addBtn.CornerRadius(mux::CornerRadius{16, 16, 16, 16});
    addBtn.Content(winrt::box_value(L"\uE74A"));  // Arrow up
    addBtn.FontFamily(muxm::FontFamily(L"Segoe Fluent Icons"));
    addBtn.FontSize(13);
    addBtn.VerticalAlignment(mux::VerticalAlignment::Center);
    muxc::ToolTipService::SetToolTip(addBtn, winrt::box_value(L"Add task (Enter)"));
    muxc::Grid::SetColumn(addBtn, 1);
    compGrid.Children().Append(addBtn);

    auto submit = [input, onRefresh]() {
        std::wstring text(input.Text());
        if (!text.empty()) {
            TaskStore::Shared().AddTask(text);
            input.Text(L"");
            if (onRefresh) onRefresh();
        }
    };
    addBtn.Click([submit](auto&&, auto&&) { submit(); });
    input.KeyDown([submit](auto&&, muxi::KeyRoutedEventArgs const& e) {
        if (e.Key() == winrt::Windows::System::VirtualKey::Enter) {
            submit();
            e.Handled(true);
        }
    });

    composer.Child(compGrid);
    muxc::Grid::SetRow(composer, 1);
    root.Children().Append(composer);

    return root;
}

}  // namespace SidebarLib
