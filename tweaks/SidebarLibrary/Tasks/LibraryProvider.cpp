#include "Tasks.h"
#include "../Common/Platform.h"
#include "../SidebarLibrary/Library.h"

namespace SL {

// Implemented in TaskView.cpp
mux::FrameworkElement CreateTaskContentView(const std::string& profile);
std::vector<mux::FrameworkElement> GetTaskHeaderButtons();
void ReloadTaskContentView(const std::string& profile, const std::wstring& query);

class TaskSectionProvider : public SectionProvider {
public:
    std::wstring title() const override { return L"Tasks"; }
    std::wstring symbol() const override { return L"\uE73A"; } // CheckList
    int sectionOrder() const override { return 0; }
    bool isEnabled() const override { return PatchOn("tasks"); }
    std::wstring primaryActionTitle() const override { return L""; }

    mux::FrameworkElement makeContent(LibraryController* controller) override {
        return CreateTaskContentView(controller ? controller->activeProfile() : "Default");
    }

    std::vector<mux::FrameworkElement> headerButtons(const mux::FrameworkElement&, LibraryController*) override {
        return GetTaskHeaderButtons();
    }

    void reloadContent(const mux::FrameworkElement&, const std::wstring& query) override {
        ReloadTaskContentView(LibraryController::Shared().activeProfile(), query);
    }

    void primaryAction(LibraryController*) override {}
};

void TasksRegisterLibrarySection() {
    RegisterSection(std::make_shared<TaskSectionProvider>());
}

} // namespace SL
