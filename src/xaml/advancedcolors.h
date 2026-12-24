// advancedcolors.h - Advanced Theme Selector tweak for DiaTweaks.
//
// Adds an "Advanced Colors" entry inside the tab bar right-click context menu
// under Edit Profile -> below theme colors and Customize, as well as in
// Settings -> Profiles > <Profile> below the Color row. Opens a floating WinUI
// theme selector with a Light/Dark switch, 2D color pad, intensity slider, and
// preset colors, applying live theme colors and Light/Dark RequestedTheme per profile.

#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Xaml.h>

namespace AdvancedColors {

// Enables or disables the tweak. When disabled, removes injected menu items,
// closes any open selector popup, and restores Dia's original theme/brushes.
void SetEnabled(bool enabled);

// Returns whether the tweak is currently enabled.
bool Enabled();

// Reads persisted [advancedColors] settings from xaml.cfg.
void LoadConfig(const std::wstring& configPath);

// Called every UI timer tick to inject "Advanced Colors" into open Edit Profile menus.
void Tick();

// Applies the active profile's Light/Dark RequestedTheme and custom colors to the
// current UI thread's XAML elements. Called before UpdateWindowMaterial() and
// UpdateSidebarTranslucency().
void ApplyTheme();

// Returns true and writes the active profile's computed tint color if the tweak
// is enabled and has an active custom color for the current profile.
bool GetActiveTintColor(winrt::Windows::UI::Color& out);

// Returns the active profile's overridden theme mode:
// 0 = Follow Dia/Windows default, 1 = Light, 2 = Dark.
int GetActiveThemeMode();

// Opens the Advanced Colors selector popup anchored near `anchor` for `profileName`.
void OpenForProfile(winrt::Microsoft::UI::Xaml::FrameworkElement const& anchor,
                    const std::wstring& profileName);

// Clears any custom color override for `profileName` (e.g. when user picks a native swatch).
void ResetProfileColorOnly(const std::wstring& profileName);

// Resets all Advanced Colors settings (color + Light/Dark mode) for `profileName`.
void ResetProfile(const std::wstring& profileName);

// Reads a summary for Settings -> Profiles UI display.
bool GetProfileSummary(const std::wstring& profileName,
                       bool& outActive,
                       bool& outHasColor,
                       int& outThemeMode,
                       winrt::Windows::UI::Color& outPreviewColor);

}  // namespace AdvancedColors

// Implemented in diatweaks-xaml.cpp for AdvancedColors to query/refresh Dia state.
// Global native browser theme mode from Settings -> Tabs -> Window appearance:
// 0 = System (follow Windows), 1 = Light, 2 = Dark.
int Engine_GlobalThemeMode();
std::wstring Engine_ActiveProfileName();
std::wstring Engine_ProfileNameForRoot(const winrt::Microsoft::UI::Xaml::UIElement& rootEl);
bool Engine_IsSidebarOpen();
bool Engine_WindowMaterialActive();
bool Engine_TranslucentSidebarActive();
bool Engine_ToolbarClearActive();
bool Engine_NewTabPaintingActive();
void Engine_OnAdvancedColorsChanged();
// Opens the profile Emoji/Icon picker popup in the given XamlRoot at DIP
// coordinates (captured from the menu item before the menu closes).
void Engine_OpenProfileIconPicker(const winrt::Microsoft::UI::Xaml::XamlRoot& xr, double x, double y,
                                  bool light, const std::wstring& profileName);
bool Engine_DiaCurrentTintColor(winrt::Windows::UI::Color& out);
void Engine_GenerateGrainTile(const std::wstring& material, int amount, uint8_t* outPremulBgra200);
