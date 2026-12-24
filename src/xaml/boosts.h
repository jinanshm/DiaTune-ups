// boosts.h - Arc Boosts & Zap tweak for DiaTweaks.
//
// Recreates Arc Browser's Boosts 2.0 floating palette and Zap element remover
// for any website, using Dia's WinUI XAML tree for the toolbar button &
// floating Boosts palette and Chromium DevTools Protocol (cdp.h) for live
// per-domain CSS/JS injection and the Shadow-DOM Zap overlay.

#pragma once

namespace Boosts {

// Enables or disables the Arc Boosts tweak. When disabled, removes the
// address-bar Boost button, closes any open palette, and clears injected styles.
void SetEnabled(bool enabled);

// Returns whether the Arc Boosts tweak is currently enabled.
bool Enabled();

// Called on the UI thread on every timer tick. Places the Boost paintbrush
// button in the address bar, syncs active tab/domain boosts via CDP, and
// polls any newly zapped selectors from the active page.
void Tick();

}  // namespace Boosts
