# Changelog

All notable changes to **DiaTweaks (Dia Tune-ups) for Windows** will be documented in this file.

## [1.2.2] - 2026-12-26

### Changed
- **Redesigned Tune-ups Settings page with breadcrumb navigation.** Mirrors Dia's native `Profiles › Personal` layout: a concise root hub (**Preset**, **Categories**, **Dia Tune-ups**, **Actions**) branching into 7 focused sub-pages (**Window & Appearance**, **Toolbar**, **Sidebar & Tabs**, **Pages & Navigation**, **Content & Fonts**, **Developer Tools**, **Local Tweaks**).
- **25 custom monochrome outline icons.** Added a cohesive `24×24` Fluent / SF Symbols-style vector icon family (`assets/icons/tuneups/`, compiled into `src/xaml/tuneups_icons.h`) that adapts live to Light and Dark themes.
- **Direct link to the Local Tweaks Store.** Added an **Open store** button under `Tune-ups › Local Tweaks` linking straight to `https://jinanshm.github.io/DiaTune-ups/`.

## [1.2.1] - 2026-12-26

### Fixed
- **In-app and CLI updater now works reliably.**
  - Fixed the stale GitHub repository slug (`DiaTweaks-Win` → `DiaTune-ups`) and stale hardcoded version check (`1.1.2`).
  - Added `scripts/update.ps1` and `diatweaks update` to handle both **release-zip installs** (downloads `DiaTuneups-Windows-*.zip` from GitHub Releases and hot-swaps locked `.dll`/`.exe` files via `*.old.<timestamp>`) and **git-clone installs** (`git pull --ff-only origin master` + `scripts/build.ps1 -SkipAgent -NoKillDia`).
  - Stopped `build.ps1` from force-killing Dia during in-app updates (new `-NoKillDia` switch).
  - Checked real exit codes and logged update output to `%LOCALAPPDATA%\DiaTweaks\update.log` instead of always showing `"Updated ✓"`.

## [1.2.0] - 2026-12-24

### Added
- **Local tweaks support.** Load custom tweak DLLs and C++ source packages directly from `%LOCALAPPDATA%\DiaTweaks\local\` via `diatweaks local list|add|build|remove|open|export|doctor`, with a stable `local_sdk.h` ABI. On by default via the `localTweaks` toggle.
- **Advanced theme selector (`advancedColors`).** Adds *Advanced Colors* under Edit Profile › Customize with a Light/Dark toggle, WinUI color selector, intensity slider, and preset colors.
- **Choose your mode (`themeMode`).** Adds a Light/Dark/System mode selector under Settings › Tabs › Window appearance scoped strictly to Dia without changing your system theme.
- **Arc Boosts (`arcBoosts`).** Customize any website's colors, brightness/contrast/saturation, fonts, size, case, zap elements, and custom CSS/JS from the address bar.
- **Window & tab controls.** Added `edgeToEdgeMode` (`always` or `fullscreen`), `zoomOnDoubleClick`, `peekExpand` (`blend`, `dissolve`, `moveFirst`, `snap`), `ctrlSpaces`, and `undoCloseTab`.

### Fixed
- **Unique tweak ordering with local tweaks.** `Read-Manifest` auto-assigns non-colliding `order` values when merging installed local tweaks.
- **Smoke tests with local tweaks installed.** Built-in README checks skip user-installed local tweaks so tests pass both locally and in CI.

## [1.1.5] - 2026-11-19

### Fixed
- **Patching at sign-in works again.** The background watcher is now `diatweaks-watch.exe` and the injector is `diatweaks-loader.exe`. On some PCs, security software silently intercepts the old `diatweaks-agent.exe` and `diatweaks-inject.exe` file names, so the watcher exited without running and Dia was never patched. The sign-in shortcut is rewritten to the new helper the next time tweaks are applied.
- **No console window at sign-in.** The watcher is a windowless helper, so no CMD/PowerShell window pops up and stays open.
- **Morning Brief no longer turns the screen grey-black.** The dark scrim drawn over the New Tab wallpaper is stepped aside while Dia shows the Morning Brief preview popup, so the popup shows the wallpaper instead of a flat black wash behind it.

### Changed
- **Profile/chrome colour follows the space in the top tab layout.** With no `SidebarFloatingTint` present, the window material tint now falls back to the strongest local space colour (the space dots and the tab-strip chrome) instead of the Windows accent, so the chrome next to the coloured Dia logo stays in tune with the active space.
- **Developer-mode tab mark appears in the top tab layout.** The mark now finds tab rows in both the sidebar (`RowsPanel`) and the top tab strip (`TabList*` / `TabStrip*`), matches the active tab by its on-screen centre instead of Y only, and spans the row's grid cell so the yellow-on-black dashed outline surrounds the whole tab.
- **Profile emojis stay in the sidebar** with the same behaviour as 1.1.4: the custom emoji row is used only while Dia's sidebar is open, and the native space switcher is left alone otherwise.

## [1.1.4] - 2026-11-18

### Fixed
- **Profile emojis stay in the sidebar.** With the sidebar closed (the top tab layout) the custom emoji row no longer appears in the title bar. The tweak now only replaces the space switcher while Dia's sidebar is open; otherwise Dia's native switcher is left exactly as Dia draws it.
- **The developer-mode tab mark matches Dia's dev styling.** The active developer tab is outlined with a solid black ring and yellow dashes on top, so the outline reads as yellow dashes separated by black instead of a yellow ring with black dashes.

## [1.1.3] - 2026-11-18

### Fixed
- **Patching no longer misses Dia.** The launch watcher now targets Dia's browser process instead of every `Dia.exe` helper, checks whether the XAML helper is already loaded, and retries every three seconds until it is. Dia is patched whether it starts from the taskbar, Start, a pinned icon, a link, or `diatweaks launch`.
- **Developer Mode toolbar clears immediately.** Turning the tweak off now removes the icon row and striped tab mark at once instead of waiting on the page tracker. Teardown detaches the strip from whatever parent it currently has, restores Dia's hover opacity chain, the extensions repeater's original visibility, and the host's content, so no ghost icons or hover-only rows are left behind. The short grace period is only used when the page state is genuinely ambiguous.
- **Window frame tweaks survive redraws.** Edge-to-edge, square corners and the window material are re-applied about once a second while enabled, so windows opened after startup and Dia's own frame redraws keep their styling.

### Changed
- **Faster background patching.** `apply` skips re-injection when the helper is already in Dia, profile font rewrites and keep-awake process scans are marker-gated, and `xaml.cfg` plus the changelog copy are written only when their content changes (atomically). The startup watcher's idle tick now costs about 0.1 s instead of seconds.

## [1.1.2] - 2026-11-18

### Added
- **Hide history suggestions** (`hideHistorySuggestions`): Keeps visited pages and past searches out of the address and command bar suggestions. Ported from zioder/WinDiaTweaks (which follows JaceThings/DiaTweaks on macOS). Chromium autocomplete results are filtered before Dia builds the suggestion list, so the arrow keys, Enter and inline completion all follow. Searching, Chat, search suggestions and open tabs still show; browsing history itself is untouched.
- **Arc pinned tabs** (`arcPinnedTabs`): On hover, a pinned tab that has left its pinned page shows a minus that returns it, and one still on its page shows a close button, matching Arc. Ported from zioder/WinDiaTweaks. The button is overlaid in a popup rather than inserted into Dia's row, and presses Dia's own buttons.

## [1.1.1] - 2026-11-17

### Added
- **Material Translucency Slider**: New slider under *Window → Window material* in the Tune-ups panel. It sets how far the space colour fades while the sidebar is open (0% keeps the full colour, 100% leaves only the Mica/Acrylic backdrop). Saved as `materialTransparency` in `state.json` and `xaml.cfg`.
- **Silent Launcher**: `diatweaks.vbs` applies/launches the tweaks with no CMD window. Point a shortcut at it (`wscript.exe "...\diatweaks.vbs" launch`) for a completely silent launch.

### Changed
- With *Translucent sidebar* on and the sidebar open, the window now uses an Acrylic backdrop even when *Mica* is selected, so the desktop shows through the way the Settings window does.
- The sidebar space colour no longer keeps a fixed tint while the sidebar is open; the new slider controls it instead.
- **One-click updates**: The update card is now a single *Update Tune-ups* button. One click checks GitHub, tells you what was found, then pulls and rebuilds automatically.
- **Smarter update detection**: New builds are detected by comparing the checked-out git commit with GitHub's latest commit on `master`, so an update is found even when no GitHub release was published or the hard-coded version was not bumped. Falls back to the changelog version when there is no local git checkout.
- **No console windows**: The in-panel updater and the `update.ps1`/`update-dll.ps1` scripts now start hidden child processes, so applying an update never flashes an open CMD window.
- **Patch Dia however it's opened** (`normalLaunch`) is now on by default, so a startup watcher keeps the tweaks active for any shortcut, pinned icon, or link.

### Fixed
- The developer-mode striped tab mark and toolbar no longer jump to a tab the user just switched to. The mark waits until the page tracker has described the new tab instead of reusing the previous tab's origin for a second.
- **Developer-mode toolbar icons no longer appear only on hover.** Dia's trailing toolbar stack has a hover-only opacity binding; it was being restored whenever the page tracker momentarily disagreed about the active tab. The developer state and toolbar now have a short stable latch, and the stack is kept opaque while the toolbar is actually present.
- Developer-mode toolbar icons now choose light or dark from the real on-screen toolbar colour (including Mica/Acrylic and custom site toolbars) instead of the inherited app theme, and hover no longer rebuilds or flickers the strip.
- Toolbar palette changes now recolour the existing developer toolbar in place instead of rebuilding it.

## [1.1.0] - 2026-11-15

### Added
- **Tune-ups Settings Panel**: Full settings page integrated directly into Dia's native Settings sidebar (with live presets: *Arc*, *Arc for Windows*, *None*, and *Custom*).
- **Developer Mode Toolbar**: Developer tools toggle in tab and site menus with Arc-inspired toolbar: Responsive device mode, element inspector, console, network panel, and extension tools.
- **Peek Link Preview**: Preview links in an animated floating card before navigating (`Shift+click`, `Hold`, `Ctrl+Shift+click`, or `Alt+click`) with *Genie*, *Ease In/Out*, or *Zoom* animations.
- **Tactile Sidebar Grain**: Procedural texture generator supporting *Sand*, *Fine Grain*, *Denim weave*, and *Paper fiber* textures with interactive Amount and Softness sliders.
- **Window Backdrop Materials**: Support for Windows 11 *Mica*, *Mica Alt*, and *Acrylic* backdrops combined with edge-to-edge frameless styling.
- **Daily Painting Wallpaper**: Displays curated fine art from Dia's Morning Brief as high-resolution wallpaper on the New Tab page.
- **Segoe UI Variable Font**: Option to force Windows 11's modern Segoe UI Variable typography instead of system defaults.
- **Clean Search Box**: Minimalist single-line New Tab and Command Bar (`Ctrl+T` / `Ctrl+L`).
- **Profile Emojis**: Custom emoji icons replacing color dots in the space switcher.
- **In-Panel Updates & Changelog**: Built-in update checker card and expandable changelog viewer directly within the Tune-ups panel.
- **Support the Developer**: Integrated Buy Me a Coffee link (`https://buymeacoffee.com/jinansh_`) to support ongoing open-source development.
