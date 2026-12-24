#include "Library.h"

#include <algorithm>
#include <mutex>

namespace SL {
namespace {

std::mutex g_secMx;
std::vector<std::shared_ptr<SectionProvider>> g_providers;

} // namespace

void RegisterSection(std::shared_ptr<SectionProvider> provider) {
    if (!provider) return;
    std::lock_guard<std::mutex> lk(g_secMx);
    for (const auto& existing : g_providers) {
        if (existing->title() == provider->title()) return;
    }
    g_providers.push_back(std::move(provider));
    std::sort(g_providers.begin(), g_providers.end(),
              [](const std::shared_ptr<SectionProvider>& a, const std::shared_ptr<SectionProvider>& b) {
                  if (a->sectionOrder() != b->sectionOrder()) return a->sectionOrder() < b->sectionOrder();
                  return a->title() < b->title();
              });
}

std::shared_ptr<SectionProvider> ProviderForSection(const std::wstring& title) {
    std::lock_guard<std::mutex> lk(g_secMx);
    for (const auto& p : g_providers) {
        if (p->isEnabled() && p->title() == title) return p;
    }
    return nullptr;
}

std::vector<std::wstring> SectionNames() {
    std::vector<std::wstring> names;
    {
        std::lock_guard<std::mutex> lk(g_secMx);
        for (const auto& p : g_providers) {
            if (p->isEnabled()) names.push_back(p->title());
        }
    }
    names.push_back(L"Media");
    names.push_back(L"Downloads");
    names.push_back(L"Archived Tabs");
    return names;
}

void NotifySectionsChanged() {
    LibraryController::Shared().RefreshChromeAndTheme();
    if (LibraryController::Shared().IsExpanded()) {
        LibraryController::Shared().Reload();
    }
}

} // namespace SL
