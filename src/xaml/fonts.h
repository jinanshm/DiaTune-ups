#pragma once

#include <string>

namespace Fonts {

using LogFn = void(*)(const wchar_t* line);

// Optional logger hook so fonts.cpp writes into xaml.log without pulling in
// diatweaks-xaml.cpp's internals.
void SetLogCallback(LogFn fn);

// Installs DirectWrite vtable hooks and starts the background CDP web-font
// worker thread. Safe to call multiple times (only initializes once).
void Init();

// Updates the desired font state. DirectWrite hooks observe the change
// immediately via atomics; the CDP worker pushes updated CSS/JS to all open
// pages and iframes on the next tick.
void Update(bool segoeUiVariable, bool notoEmoji, bool notoMono);

// Returns true when familyName names an icon/symbol font that must never be
// overridden (Segoe Fluent Icons, Segoe MDL2 Assets, Segoe UI Symbol, etc.).
bool IsIconFont(const std::wstring& familyName);

// Returns true when familyName is an old Segoe UI, a non-Display Segoe UI
// Variable variant, or a generic sans-serif / system-ui token that should be
// interpreted as "Segoe UI Variable Display".
bool IsReplaceableSansFamily(const std::wstring& familyName);

// Composes a WinUI / DirectWrite FontFamily fallback chain from baseFamily.
// Returns an empty string when baseFamily is an icon font (caller should skip).
// When emojiFirst is true, Noto emoji families are placed before the text
// family (best for pure-emoji / keycap elements); otherwise the text family
// comes first so Noto's space/digit/punctuation glyphs never distort text.
std::wstring ComposeUiFontChain(const std::wstring& baseFamily,
                                bool segoeUiVariable,
                                bool notoEmoji,
                                bool notoMono,
                                bool emojiFirst = false);

// Target family names.
constexpr const wchar_t* kVarDisplayFamily = L"Segoe UI Variable Display";
constexpr const wchar_t* kNotoColorFamily = L"Noto Color Emoji";
constexpr const wchar_t* kNotoFlagsFamily = L"Noto Color Emoji Flags";
constexpr const wchar_t* kNotoMonoFamily = L"Noto Emoji";

}  // namespace Fonts
