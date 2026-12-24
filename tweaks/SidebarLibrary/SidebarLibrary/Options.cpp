#include "Library.h"
#include "../Common/Platform.h"

namespace SL {

void LibraryController::ShowOptionsMenu(const mux::FrameworkElement& anchor) {
    if (!anchor) return;
    bool isMedia = (m_section == L"Media");
    bool isArchive = (m_section == L"Archived Tabs");

    muxc::MenuFlyout menu;

    muxc::ToggleMenuFlyoutItem showHiddenItem;
    showHiddenItem.Text(L"Show Hidden Items");
    showHiddenItem.IsChecked(m_showHidden);
    showHiddenItem.Click([this](auto&&, auto&&) {
        m_showHidden = !m_showHidden;
        Reload();
    });
    menu.Items().Append(showHiddenItem);

    size_t hiddenCount = isMedia ? HiddenMediaCount() : HiddenIDs(m_profile, isArchive).size();
    muxc::MenuFlyoutItem restoreAll;
    restoreAll.Text(L"Restore All Hidden Items");
    restoreAll.IsEnabled(hiddenCount > 0);
    restoreAll.Click([this, isMedia, isArchive](auto&&, auto&&) {
        if (isMedia) RestoreHiddenMedia();
        else RestoreHidden(m_profile, isArchive);
        Reload();
    });
    menu.Items().Append(restoreAll);

    if (isArchive) {
        menu.Items().Append(muxc::MenuFlyoutSeparator());
        muxc::MenuFlyoutItem clearArchive;
        clearArchive.Text(L"Clear Library Archive\x2026");
        clearArchive.IsEnabled(!m_archive.empty());
        clearArchive.Click([this](auto&&, auto&&) {
            HWND owner = GetHost() && GetHost()->mainHwnd ? GetHost()->mainHwnd() : nullptr;
            int ans = MessageBoxW(
                owner,
                L"These entries will be hidden from Library. You can restore them from Library options \x2192 Show Hidden Items. Dia\x2019s native archive and browsing history stay intact.",
                L"Clear this profile\x2019s Library Archive?",
                MB_OKCANCEL | MB_ICONQUESTION);
            if (ans == IDOK) {
                HideWithOptionalDust(m_archive, {m_listScroll});
            }
        });
        menu.Items().Append(clearArchive);
    }

    menu.ShowAt(anchor);
}

} // namespace SL
