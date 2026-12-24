#include "Library.h"
#include "../Common/Platform.h"

namespace SL {

void LibraryController::OpenFile(const LibraryFile& file) {
    if (file.archived) {
        if (CanOpenArchivedUrl(file.source)) {
            OpenUrlInNewTab(file.source);
            Close(true);
        } else {
            MessageBeep(MB_OK);
        }
        return;
    }
    if (file.state == 2 && FileExists(file.path)) {
        ShellOpenPathOrUrl(file.path);
    } else {
        MessageBeep(MB_OK);
    }
}

void LibraryController::ShowFileContextMenu(const mux::FrameworkElement& anchor, const LibraryFile& file) {
    if (!anchor) return;
    muxc::MenuFlyout menu;

    if (file.archived) {
        muxc::MenuFlyoutItem openItem;
        openItem.Text(L"Open in New Tab");
        openItem.Click([this, file](auto&&, auto&&) { OpenFile(file); });
        menu.Items().Append(openItem);

        muxc::MenuFlyoutItem copyUrl;
        copyUrl.Text(L"Copy Link");
        copyUrl.Click([file](auto&&, auto&&) {
            if (!OpenClipboard(nullptr)) return;
            EmptyClipboard();
            size_t bytes = (file.source.size() + 1) * sizeof(wchar_t);
            HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hg) {
                memcpy(GlobalLock(hg), file.source.c_str(), bytes);
                GlobalUnlock(hg);
                SetClipboardData(CF_UNICODETEXT, hg);
            }
            CloseClipboard();
        });
        menu.Items().Append(copyUrl);

        muxc::MenuFlyoutItem toggleHide;
        bool wasHidden = m_showHidden;
        toggleHide.Text(wasHidden ? L"Restore to Library" : L"Hide from Library");
        toggleHide.Click([this, file, anchor, wasHidden](auto&&, auto&&) {
            if (wasHidden) {
                SetHidden(m_profile, {file}, false);
                Reload();
            } else {
                HideWithOptionalDust({file}, {anchor});
            }
        });
        menu.Items().Append(toggleHide);
        menu.ShowAt(anchor);
        return;
    }

    bool isMedia = (m_section == L"Media");
    bool exists = (file.state == 2) && FileExists(file.path);

    muxc::MenuFlyoutItem openItem;
    openItem.Text(L"Open");
    openItem.IsEnabled(exists);
    openItem.Click([this, file](auto&&, auto&&) { OpenFile(file); });
    menu.Items().Append(openItem);

    muxc::MenuFlyoutItem copyItem;
    copyItem.Text(isMedia ? L"Copy Image" : L"Copy");
    copyItem.IsEnabled(exists);
    copyItem.Click([file, isMedia](auto&&, auto&&) {
        if (isMedia) ClipboardCopyImageFile(file.path);
        else ClipboardCopyFiles({file.path});
    });
    menu.Items().Append(copyItem);

    muxc::MenuFlyoutItem revealItem;
    revealItem.Text(L"Show in Explorer");
    revealItem.IsEnabled(exists);
    revealItem.Click([file](auto&&, auto&&) { ShellRevealFile(file.path); });
    menu.Items().Append(revealItem);

    menu.Items().Append(muxc::MenuFlyoutSeparator());

    bool wasHidden = m_showHidden;
    muxc::MenuFlyoutItem hideItem;
    hideItem.Text(wasHidden ? L"Restore to Library" : L"Hide from Library");
    hideItem.Click([this, file, anchor, wasHidden](auto&&, auto&&) {
        if (wasHidden) {
            SetHidden(m_profile, {file}, false);
            Reload();
        } else {
            HideWithOptionalDust({file}, {anchor});
        }
    });
    menu.Items().Append(hideItem);

    if (!isMedia) {
        muxc::MenuFlyoutItem trashItem;
        trashItem.Text(L"Move to Recycle Bin");
        trashItem.IsEnabled(exists);
        trashItem.Click([this, file](auto&&, auto&&) {
            if (ShellRecycleFiles({file.path})) {
                InvalidateDownloadsCache();
                Reload();
            }
        });
        menu.Items().Append(trashItem);
    }

    menu.ShowAt(anchor);
}

} // namespace SL
