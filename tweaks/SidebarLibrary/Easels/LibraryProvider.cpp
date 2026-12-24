#include "Easels.h"
#include "../SidebarLibrary/Library.h"

namespace SL {

// Implemented in LibraryContent.cpp
mux::FrameworkElement CreateEaselLibraryView(const std::string& profile);
std::vector<mux::FrameworkElement> GetEaselHeaderButtons();
void ReloadEaselLibraryView(const std::string& profile, const std::wstring& query);

class EaselSectionProvider : public SectionProvider {
public:
    std::wstring title() const override { return L"Easels"; }
    std::wstring symbol() const override { return L"\uE70F"; } // Edit / Pencil
    int sectionOrder() const override { return 100; }
    bool isEnabled() const override { return PatchOn("easels"); }
    std::wstring primaryActionTitle() const override { return L"New Easel"; }

    mux::FrameworkElement makeContent(LibraryController* controller) override {
        return CreateEaselLibraryView(controller ? controller->activeProfile() : "Default");
    }

    std::vector<mux::FrameworkElement> headerButtons(const mux::FrameworkElement&, LibraryController*) override {
        return GetEaselHeaderButtons();
    }

    void reloadContent(const mux::FrameworkElement&, const std::wstring& query) override {
        ReloadEaselLibraryView(LibraryController::Shared().activeProfile(), query);
    }

    void primaryAction(LibraryController* controller) override {
        EaselCreateNewAndOpen(controller ? controller->activeProfile() : "Default");
    }
};

void EaselsRegisterLibrarySection() {
    RegisterSection(std::make_shared<EaselSectionProvider>());
}

} // namespace SL
