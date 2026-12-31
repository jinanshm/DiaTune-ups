#include "fonts.h"

#include <windows.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <dwrite_2.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cwctype>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "cdp.h"

using Microsoft::WRL::ComPtr;

namespace Fonts {
namespace {

constexpr int kDevToolsPort = 9222;

std::atomic<LogFn> g_logFn{nullptr};
std::atomic<bool> g_segoeVar{false};
std::atomic<bool> g_notoEmoji{false};
std::atomic<bool> g_notoMono{false};
std::atomic<uint64_t> g_revision{1};
std::once_flag g_initOnce;

void FLog(const wchar_t* fmt, ...) {
    LogFn fn = g_logFn.load();
    if (!fn) return;
    wchar_t buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    fn(buf);
}

std::wstring Trim(std::wstring s) {
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    if (s.size() >= 2 &&
        ((s.front() == L'"' && s.back() == L'"') || (s.front() == L'\'' && s.back() == L'\''))) {
        s = s.substr(1, s.size() - 2);
    }
    return s;
}

std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return s;
}

std::vector<std::wstring> SplitFamilies(const std::wstring& list) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(L',', start);
        std::wstring item = (comma == std::wstring::npos)
                                ? list.substr(start)
                                : list.substr(start, comma - start);
        item = Trim(std::move(item));
        if (!item.empty()) out.push_back(std::move(item));
        if (comma == std::wstring::npos) break;
        start = comma + 1;
    }
    return out;
}

bool IsEmojiFamilyName(const std::wstring& name) {
    const std::wstring l = Lower(Trim(name));
    return l == L"segoe ui emoji" || l == L"noto color emoji" ||
           l == L"noto color emoji flags" || l == L"noto emoji" ||
           l == L"apple color emoji" || l == L"twemoji mozilla" ||
           l == L"android emoji" || l == L"emojione mozilla" ||
           l == L"emojisymbols";
}

bool IsEmojiFontToRedirect(const wchar_t* familyName) {
    if (!familyName || !familyName[0]) return false;
    return _wcsicmp(familyName, L"Segoe UI Emoji") == 0 ||
           _wcsicmp(familyName, L"Apple Color Emoji") == 0 ||
           _wcsicmp(familyName, L"Twemoji Mozilla") == 0 ||
           _wcsicmp(familyName, L"Android Emoji") == 0 ||
           _wcsicmp(familyName, L"EmojiOne Mozilla") == 0 ||
           _wcsicmp(familyName, L"EmojiSymbols") == 0;
}

bool IsSegoeUiFamilyNameW(const wchar_t* familyName) {
    if (!familyName || !familyName[0]) return false;
    // Fast first-char rejection so 95%+ of font lookups return in ~1 ns with zero allocations.
    const wchar_t c = static_cast<wchar_t>(towlower(familyName[0]));
    if (c != L's' && c != L'a' && c != L'-' && c != L'b' && c != L'x') return false;
    return _wcsicmp(familyName, L"Segoe UI") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Light") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Semilight") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Semibold") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Bold") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Black") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Variable") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Variable Text") == 0 ||
           _wcsicmp(familyName, L"Segoe UI Variable Small") == 0 ||
           _wcsicmp(familyName, L"sans-serif") == 0 ||
           _wcsicmp(familyName, L"system-ui") == 0 ||
           _wcsicmp(familyName, L"-apple-system") == 0 ||
           _wcsicmp(familyName, L"BlinkMacSystemFont") == 0 ||
           _wcsicmp(familyName, L"XamlAutoFontFamily") == 0;
}

bool IsRegionalIndicator(uint32_t cp) {
    return cp >= 0x1F1E6 && cp <= 0x1F1FF;
}

bool IsEmojiJoinOrModifier(uint32_t cp) {
    return cp == 0x200D || cp == 0xFE0F || cp == 0xFE0E || cp == 0x20E3 ||
           (cp >= 0x1F3FB && cp <= 0x1F3FF) ||
           (cp >= 0xE0020 && cp <= 0xE007F);
}

bool IsBareAsciiKeycapBase(uint32_t cp) {
    return cp == 0x20 || cp == 0x23 || cp == 0x2A || (cp >= 0x30 && cp <= 0x39);
}

uint32_t DecodeUtf16(const WCHAR* text, UINT32 len, UINT32 pos, UINT32* step) {
    *step = 1;
    if (!text || pos >= len) return 0;
    WCHAR c = text[pos];
    if (c >= 0xD800 && c <= 0xDBFF && pos + 1 < len) {
        WCHAR low = text[pos + 1];
        if (low >= 0xDC00 && low <= 0xDFFF) {
            *step = 2;
            return 0x10000u + ((static_cast<uint32_t>(c) - 0xD800u) << 10) +
                   (static_cast<uint32_t>(low) - 0xDC00u);
        }
    }
    return static_cast<uint32_t>(c);
}

// ================================================================ DirectWrite Hooks

// Exact COM vtable indices verified against Windows SDK 10.0.26100.0 dwrite*.h:
//   IDWriteFontCollection:  IUnknown(3) + GetFontFamilyCount(3), GetFontFamily(4),
//                           FindFamilyName(5), GetFontFromFontFace(6)
//   IDWriteFontCollection1: + GetFontSet(7), GetFontFamily(8)
//   IDWriteFontCollection2: + GetFontFamily(9), GetMatchingFonts(10),
//                           GetFontFamilyModel(11), GetFontSet(12)
//   IDWriteFontFallback:    IUnknown(3) + MapCharacters(3)
//   IDWriteFontFallback1:   + MapCharacters(4)

using FindFamilyNameFn = HRESULT(STDMETHODCALLTYPE*)(IDWriteFontCollection*, WCHAR const*, UINT32*, BOOL*);
using GetMatchingFontsFn = HRESULT(STDMETHODCALLTYPE*)(IDWriteFontCollection2*, WCHAR const*, DWRITE_FONT_AXIS_VALUE const*, UINT32, IDWriteFontList2**);
using MapCharactersFn = HRESULT(STDMETHODCALLTYPE*)(
    IDWriteFontFallback*, IDWriteTextAnalysisSource*, UINT32, UINT32,
    IDWriteFontCollection*, WCHAR const*, DWRITE_FONT_WEIGHT, DWRITE_FONT_STYLE,
    DWRITE_FONT_STRETCH, UINT32*, IDWriteFont**, FLOAT*);
using MapCharacters1Fn = HRESULT(STDMETHODCALLTYPE*)(
    IDWriteFontFallback1*, IDWriteTextAnalysisSource*, UINT32, UINT32,
    IDWriteFontCollection*, WCHAR const*, DWRITE_FONT_AXIS_VALUE const*, UINT32,
    UINT32*, FLOAT*, IDWriteFontFace5**);

template <typename Fn>
struct VtableMap {
    static constexpr int kCap = 16;
    struct Entry {
        void** vt;
        Fn fn;
    };
    Entry entries[kCap]{};
    std::atomic<int> count{0};

    Fn Find(void** vt) const {
        const int n = count.load(std::memory_order_acquire);
        for (int i = 0; i < n; ++i) {
            if (entries[i].vt == vt) return entries[i].fn;
        }
        return nullptr;
    }

    // Must be called while holding g_dwMx, before patching the vtable slot.
    void Record(void** vt, Fn fn) {
        if (!vt || !fn) return;
        const int n = count.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) {
            if (entries[i].vt == vt) return;
        }
        if (n < kCap) {
            entries[n] = {vt, fn};
            count.store(n + 1, std::memory_order_release);
        }
    }
};

std::mutex g_dwMx;
VtableMap<FindFamilyNameFn> g_origFindFamily;
VtableMap<GetMatchingFontsFn> g_origGetMatching;
VtableMap<MapCharactersFn> g_origMapChars;
VtableMap<MapCharacters1Fn> g_origMapChars1;
std::set<void**> g_patchedCollections;
std::set<void**> g_patchedFallbacks;

ComPtr<IDWriteFactory> g_dwFactory;
ComPtr<IDWriteFontCollection> g_sysCollection;

// Cached emoji fonts (guarded by g_emojiFontMx) so MapCharacters doesn't hit
// FindFamilyName on every single emoji run.
std::mutex g_emojiFontMx;
bool g_emojiFontsLoaded = false;
bool g_emojiFontsMono = false;
ComPtr<IDWriteFont> g_cachedNotoMain;
ComPtr<IDWriteFont> g_cachedNotoFlags;
ComPtr<IDWriteFontFace5> g_cachedNotoMainFace;
ComPtr<IDWriteFontFace5> g_cachedNotoFlagsFace;

thread_local bool t_inHook = false;

bool PatchVtableSlot(void** vt, size_t slot, void* hook, void** outOrig) {
    if (!vt || !hook) return false;
    DWORD old = 0;
    if (!VirtualProtect(&vt[slot], sizeof(void*), PAGE_READWRITE, &old)) return false;
    void* prev = vt[slot];
    if (prev == hook) {
        VirtualProtect(&vt[slot], sizeof(void*), old, &old);
        return false;
    }
    if (outOrig) *outOrig = prev;
    InterlockedExchangePointer(&vt[slot], hook);
    VirtualProtect(&vt[slot], sizeof(void*), old, &old);
    return true;
}

FindFamilyNameFn OrigFindFor(IDWriteFontCollection* self) {
    if (!self) return nullptr;
    return g_origFindFamily.Find(*reinterpret_cast<void***>(self));
}

GetMatchingFontsFn OrigGetMatchingFor(IDWriteFontCollection2* self) {
    if (!self) return nullptr;
    return g_origGetMatching.Find(*reinterpret_cast<void***>(self));
}

MapCharactersFn OrigMapCharsFor(IDWriteFontFallback* self) {
    if (!self) return nullptr;
    return g_origMapChars.Find(*reinterpret_cast<void***>(self));
}

MapCharacters1Fn OrigMapChars1For(IDWriteFontFallback1* self) {
    if (!self) return nullptr;
    return g_origMapChars1.Find(*reinterpret_cast<void***>(self));
}

bool FontFamilyIsSegoeUiEmoji(IDWriteFont* font) {
    if (!font) return false;
    ComPtr<IDWriteFontFamily> fam;
    if (FAILED(font->GetFontFamily(&fam)) || !fam) return false;
    ComPtr<IDWriteLocalizedStrings> names;
    if (FAILED(fam->GetFamilyNames(&names)) || !names || names->GetCount() == 0) return false;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(names->FindLocaleName(L"en-us", &idx, &exists)) || !exists) idx = 0;
    UINT32 len = 0;
    if (FAILED(names->GetStringLength(idx, &len)) || len == 0 || len >= 63) return false;
    wchar_t buf[64]{};
    if (FAILED(names->GetString(idx, buf, len + 1))) return false;
    return _wcsicmp(buf, L"Segoe UI Emoji") == 0;
}

bool FontFaceIsSegoeUiEmoji(IDWriteFontFace5* face) {
    if (!face) return false;
    ComPtr<IDWriteLocalizedStrings> names;
    BOOL exists = FALSE;
    if (FAILED(face->GetInformationalStrings(DWRITE_INFORMATIONAL_STRING_WIN32_FAMILY_NAMES, &names, &exists)) ||
        !exists || !names || names->GetCount() == 0) {
        if (FAILED(face->GetInformationalStrings(DWRITE_INFORMATIONAL_STRING_PREFERRED_FAMILY_NAMES, &names, &exists)) ||
            !exists || !names || names->GetCount() == 0) {
            return false;
        }
    }
    UINT32 idx = 0;
    BOOL locExists = FALSE;
    if (FAILED(names->FindLocaleName(L"en-us", &idx, &locExists)) || !locExists) idx = 0;
    UINT32 len = 0;
    if (FAILED(names->GetStringLength(idx, &len)) || len == 0 || len >= 63) return false;
    wchar_t buf[64]{};
    if (FAILED(names->GetString(idx, buf, len + 1))) return false;
    return _wcsicmp(buf, L"Segoe UI Emoji") == 0;
}

ComPtr<IDWriteFont> LoadSystemFont(IDWriteFontCollection* coll, const wchar_t* name) {
    if (!coll || !name) return nullptr;
    FindFamilyNameFn orig = OrigFindFor(coll);
    UINT32 idx = 0;
    BOOL exists = FALSE;
    HRESULT hr = orig ? orig(coll, name, &idx, &exists) : coll->FindFamilyName(name, &idx, &exists);
    if (FAILED(hr) || !exists) return nullptr;
    ComPtr<IDWriteFontFamily> fam;
    if (FAILED(coll->GetFontFamily(idx, &fam)) || !fam) return nullptr;
    ComPtr<IDWriteFont> font;
    if (FAILED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, &font))) {
        return nullptr;
    }
    return font;
}

void EnsureEmojiFontsLoaded(bool mono,
                            ComPtr<IDWriteFont>& outMain,
                            ComPtr<IDWriteFont>& outFlags,
                            ComPtr<IDWriteFontFace5>& outMainFace,
                            ComPtr<IDWriteFontFace5>& outFlagsFace) {
    std::lock_guard<std::mutex> lock(g_emojiFontMx);
    if (!g_emojiFontsLoaded || g_emojiFontsMono != mono) {
        g_emojiFontsLoaded = true;
        g_emojiFontsMono = mono;
        g_cachedNotoMain.Reset();
        g_cachedNotoFlags.Reset();
        g_cachedNotoMainFace.Reset();
        g_cachedNotoFlagsFace.Reset();

        if (!g_sysCollection && g_dwFactory) {
            g_dwFactory->GetSystemFontCollection(&g_sysCollection, FALSE);
        }
        if (g_sysCollection) {
            if (mono) {
                g_cachedNotoMain = LoadSystemFont(g_sysCollection.Get(), kNotoMonoFamily);
            }
            if (!g_cachedNotoMain) {
                g_cachedNotoMain = LoadSystemFont(g_sysCollection.Get(), kNotoColorFamily);
            }
            g_cachedNotoFlags = LoadSystemFont(g_sysCollection.Get(), kNotoFlagsFamily);

            if (g_cachedNotoMain) {
                ComPtr<IDWriteFontFace> ff;
                if (SUCCEEDED(g_cachedNotoMain->CreateFontFace(&ff)) && ff) {
                    ff.As(&g_cachedNotoMainFace);
                }
            }
            if (g_cachedNotoFlags) {
                ComPtr<IDWriteFontFace> ff;
                if (SUCCEEDED(g_cachedNotoFlags->CreateFontFace(&ff)) && ff) {
                    ff.As(&g_cachedNotoFlagsFace);
                }
            }
            FLog(L"fonts: emoji cache loaded (mono=%d main=%d flags=%d)",
                 mono ? 1 : 0, g_cachedNotoMain ? 1 : 0, g_cachedNotoFlags ? 1 : 0);
        }
    }
    outMain = g_cachedNotoMain;
    outFlags = g_cachedNotoFlags;
    outMainFace = g_cachedNotoMainFace;
    outFlagsFace = g_cachedNotoFlagsFace;
}

bool FontHasCp(IDWriteFont* font, uint32_t cp) {
    if (!font) return false;
    BOOL has = FALSE;
    return SUCCEEDED(font->HasCharacter(cp, &has)) && has;
}

bool FaceHasCp(IDWriteFontFace5* face, uint32_t cp) {
    if (!face) return false;
    return face->HasCharacter(cp) != FALSE;
}

template <typename HasFn>
UINT32 MeasureNotoRun(const WCHAR* text, UINT32 availLen, UINT32 maxLen,
                      bool isFlagRun, HasFn hasCp) {
    UINT32 pos = 0;
    UINT32 limit = (availLen < maxLen) ? availLen : maxLen;
    while (pos < limit) {
        UINT32 step = 1;
        uint32_t cp = DecodeUtf16(text, limit, pos, &step);
        if (pos == 0) {
            pos += step;
            continue;
        }
        if (IsEmojiJoinOrModifier(cp)) {
            pos += step;
            continue;
        }
        if (isFlagRun) {
            if (!IsRegionalIndicator(cp) || !hasCp(cp)) break;
        } else {
            if (IsRegionalIndicator(cp) || IsBareAsciiKeycapBase(cp) || !hasCp(cp)) break;
        }
        pos += step;
    }
    return pos;
}

HRESULT STDMETHODCALLTYPE HookedFindFamilyName(
    IDWriteFontCollection* self, WCHAR const* familyName, UINT32* index, BOOL* exists) {
    FindFamilyNameFn orig = OrigFindFor(self);
    if (!orig) return E_FAIL;

    if (!t_inHook && familyName) {
        t_inHook = true;
        if (g_segoeVar.load() && IsSegoeUiFamilyNameW(familyName)) {
            UINT32 tmpIdx = 0;
            BOOL tmpExists = FALSE;
            HRESULT hr = orig(self, kVarDisplayFamily, &tmpIdx, &tmpExists);
            if (SUCCEEDED(hr) && tmpExists) {
                if (index) *index = tmpIdx;
                if (exists) *exists = TRUE;
                t_inHook = false;
                return hr;
            }
        }
        if (g_notoEmoji.load() && IsEmojiFontToRedirect(familyName)) {
            const wchar_t* target = g_notoMono.load() ? kNotoMonoFamily : kNotoColorFamily;
            UINT32 tmpIdx = 0;
            BOOL tmpExists = FALSE;
            HRESULT hr = orig(self, target, &tmpIdx, &tmpExists);
            if (FAILED(hr) || !tmpExists) {
                hr = orig(self, kNotoColorFamily, &tmpIdx, &tmpExists);
            }
            if (SUCCEEDED(hr) && tmpExists) {
                if (index) *index = tmpIdx;
                if (exists) *exists = TRUE;
                t_inHook = false;
                return hr;
            }
        }
        t_inHook = false;
    }
    return orig(self, familyName, index, exists);
}

HRESULT STDMETHODCALLTYPE HookedGetMatchingFonts(
    IDWriteFontCollection2* self,
    WCHAR const* familyName,
    DWRITE_FONT_AXIS_VALUE const* fontAxisValues,
    UINT32 fontAxisValueCount,
    IDWriteFontList2** fontList) {
    GetMatchingFontsFn orig = OrigGetMatchingFor(self);
    if (!orig) return E_FAIL;

    if (!t_inHook && familyName) {
        t_inHook = true;
        if (g_segoeVar.load() && IsSegoeUiFamilyNameW(familyName)) {
            ComPtr<IDWriteFontList2> candidate;
            HRESULT hr = orig(self, kVarDisplayFamily, fontAxisValues, fontAxisValueCount, &candidate);
            if (SUCCEEDED(hr) && candidate && candidate->GetFontCount() > 0) {
                *fontList = candidate.Detach();
                t_inHook = false;
                return hr;
            }
            // Typographic collections expose "Segoe UI Variable" with an opsz axis.
            std::vector<DWRITE_FONT_AXIS_VALUE> axes;
            if (fontAxisValues && fontAxisValueCount > 0) {
                axes.assign(fontAxisValues, fontAxisValues + fontAxisValueCount);
            }
            bool hasOpsz = false;
            for (auto& a : axes) {
                if (a.axisTag == DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE) {
                    a.value = 36.0f;
                    hasOpsz = true;
                }
            }
            if (!hasOpsz) {
                axes.push_back({DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE, 36.0f});
            }
            candidate.Reset();
            hr = orig(self, L"Segoe UI Variable", axes.data(), static_cast<UINT32>(axes.size()), &candidate);
            if (SUCCEEDED(hr) && candidate && candidate->GetFontCount() > 0) {
                *fontList = candidate.Detach();
                t_inHook = false;
                return hr;
            }
        }
        if (g_notoEmoji.load() && IsEmojiFontToRedirect(familyName)) {
            const wchar_t* target = g_notoMono.load() ? kNotoMonoFamily : kNotoColorFamily;
            ComPtr<IDWriteFontList2> candidate;
            HRESULT hr = orig(self, target, fontAxisValues, fontAxisValueCount, &candidate);
            if (FAILED(hr) || !candidate || candidate->GetFontCount() == 0) {
                candidate.Reset();
                hr = orig(self, kNotoColorFamily, fontAxisValues, fontAxisValueCount, &candidate);
            }
            if (SUCCEEDED(hr) && candidate && candidate->GetFontCount() > 0) {
                *fontList = candidate.Detach();
                t_inHook = false;
                return hr;
            }
        }
        t_inHook = false;
    }
    return orig(self, familyName, fontAxisValues, fontAxisValueCount, fontList);
}

HRESULT STDMETHODCALLTYPE HookedMapCharacters(
    IDWriteFontFallback* self,
    IDWriteTextAnalysisSource* analysisSource,
    UINT32 textPosition,
    UINT32 textLength,
    IDWriteFontCollection* baseFontCollection,
    WCHAR const* baseFamilyName,
    DWRITE_FONT_WEIGHT baseWeight,
    DWRITE_FONT_STYLE baseStyle,
    DWRITE_FONT_STRETCH baseStretch,
    UINT32* mappedLength,
    IDWriteFont** mappedFont,
    FLOAT* scale) {
    MapCharactersFn orig = OrigMapCharsFor(self);
    if (!orig) return E_FAIL;

    HRESULT hr = orig(self, analysisSource, textPosition, textLength,
                      baseFontCollection, baseFamilyName, baseWeight, baseStyle,
                      baseStretch, mappedLength, mappedFont, scale);

    if (t_inHook || !g_notoEmoji.load() || FAILED(hr) || !mappedFont || !*mappedFont ||
        !mappedLength || *mappedLength == 0 || !analysisSource) {
        return hr;
    }

    t_inHook = true;
    if (FontFamilyIsSegoeUiEmoji(*mappedFont)) {
        const WCHAR* text = nullptr;
        UINT32 avail = 0;
        if (SUCCEEDED(analysisSource->GetTextAtPosition(textPosition, &text, &avail)) &&
            text && avail > 0) {
            UINT32 step = 1;
            uint32_t cp = DecodeUtf16(text, avail, 0, &step);
            bool allow = !IsBareAsciiKeycapBase(cp);
            if (!allow && avail > step) {
                UINT32 nextStep = 1;
                uint32_t nextCp = DecodeUtf16(text, avail, step, &nextStep);
                if (nextCp == 0xFE0F || nextCp == 0x20E3) allow = true;
            }
            if (allow) {
                ComPtr<IDWriteFont> mainFont, flagsFont;
                ComPtr<IDWriteFontFace5> mainFace, flagsFace;
                EnsureEmojiFontsLoaded(g_notoMono.load(), mainFont, flagsFont, mainFace, flagsFace);

                const bool isFlag = IsRegionalIndicator(cp);
                IDWriteFont* chosen = nullptr;
                if (isFlag && FontHasCp(flagsFont.Get(), cp)) {
                    chosen = flagsFont.Get();
                } else if (FontHasCp(mainFont.Get(), cp)) {
                    chosen = mainFont.Get();
                } else if (FontHasCp(flagsFont.Get(), cp)) {
                    chosen = flagsFont.Get();
                }
                if (chosen) {
                    UINT32 runLen = MeasureNotoRun(
                        text, avail, *mappedLength, chosen == flagsFont.Get(),
                        [&](uint32_t c) { return FontHasCp(chosen, c); });
                    if (runLen > 0) {
                        (*mappedFont)->Release();
                        chosen->AddRef();
                        *mappedFont = chosen;
                        *mappedLength = runLen;
                        if (scale) *scale = 1.0f;
                    }
                }
            }
        }
    }
    t_inHook = false;
    return hr;
}

HRESULT STDMETHODCALLTYPE HookedMapCharacters1(
    IDWriteFontFallback1* self,
    IDWriteTextAnalysisSource* analysisSource,
    UINT32 textPosition,
    UINT32 textLength,
    IDWriteFontCollection* baseFontCollection,
    WCHAR const* baseFamilyName,
    DWRITE_FONT_AXIS_VALUE const* fontAxisValues,
    UINT32 fontAxisValueCount,
    UINT32* mappedLength,
    FLOAT* scale,
    IDWriteFontFace5** mappedFontFace) {
    MapCharacters1Fn orig = OrigMapChars1For(self);
    if (!orig) return E_FAIL;

    HRESULT hr = orig(self, analysisSource, textPosition, textLength,
                      baseFontCollection, baseFamilyName, fontAxisValues, fontAxisValueCount,
                      mappedLength, scale, mappedFontFace);

    if (t_inHook || !g_notoEmoji.load() || FAILED(hr) || !mappedFontFace || !*mappedFontFace ||
        !mappedLength || *mappedLength == 0 || !analysisSource) {
        return hr;
    }

    t_inHook = true;
    if (FontFaceIsSegoeUiEmoji(*mappedFontFace)) {
        const WCHAR* text = nullptr;
        UINT32 avail = 0;
        if (SUCCEEDED(analysisSource->GetTextAtPosition(textPosition, &text, &avail)) &&
            text && avail > 0) {
            UINT32 step = 1;
            uint32_t cp = DecodeUtf16(text, avail, 0, &step);
            bool allow = !IsBareAsciiKeycapBase(cp);
            if (!allow && avail > step) {
                UINT32 nextStep = 1;
                uint32_t nextCp = DecodeUtf16(text, avail, step, &nextStep);
                if (nextCp == 0xFE0F || nextCp == 0x20E3) allow = true;
            }
            if (allow) {
                ComPtr<IDWriteFont> mainFont, flagsFont;
                ComPtr<IDWriteFontFace5> mainFace, flagsFace;
                EnsureEmojiFontsLoaded(g_notoMono.load(), mainFont, flagsFont, mainFace, flagsFace);

                const bool isFlag = IsRegionalIndicator(cp);
                IDWriteFontFace5* chosen = nullptr;
                if (isFlag && FaceHasCp(flagsFace.Get(), cp)) {
                    chosen = flagsFace.Get();
                } else if (FaceHasCp(mainFace.Get(), cp)) {
                    chosen = mainFace.Get();
                } else if (FaceHasCp(flagsFace.Get(), cp)) {
                    chosen = flagsFace.Get();
                }
                if (chosen) {
                    UINT32 runLen = MeasureNotoRun(
                        text, avail, *mappedLength, chosen == flagsFace.Get(),
                        [&](uint32_t c) { return FaceHasCp(chosen, c); });
                    if (runLen > 0) {
                        (*mappedFontFace)->Release();
                        chosen->AddRef();
                        *mappedFontFace = chosen;
                        *mappedLength = runLen;
                        if (scale) *scale = 1.0f;
                    }
                }
            }
        }
    }
    t_inHook = false;
    return hr;
}

void PatchCollectionObject(IDWriteFontCollection* coll) {
    if (!coll) return;
    void** vt = *reinterpret_cast<void***>(coll);
    {
        std::lock_guard<std::mutex> lock(g_dwMx);
        if (g_patchedCollections.count(vt)) return;
        g_patchedCollections.insert(vt);
    }

    // Record the original function pointer BEFORE replacing the vtable slot
    // so concurrent DirectWrite callers never see orig == nullptr.
    if (vt[5] != reinterpret_cast<void*>(&HookedFindFamilyName)) {
        {
            std::lock_guard<std::mutex> lock(g_dwMx);
            g_origFindFamily.Record(vt, reinterpret_cast<FindFamilyNameFn>(vt[5]));
        }
        if (PatchVtableSlot(vt, 5, reinterpret_cast<void*>(&HookedFindFamilyName), nullptr)) {
            FLog(L"fonts: hooked IDWriteFontCollection::FindFamilyName (vt=%p)", vt);
        }
    }

    ComPtr<IDWriteFontCollection2> c2;
    if (SUCCEEDED(coll->QueryInterface(__uuidof(IDWriteFontCollection2), &c2)) && c2) {
        void** vt2 = *reinterpret_cast<void***>(c2.Get());
        if (vt2[10] != reinterpret_cast<void*>(&HookedGetMatchingFonts)) {
            {
                std::lock_guard<std::mutex> lock(g_dwMx);
                g_origGetMatching.Record(vt2, reinterpret_cast<GetMatchingFontsFn>(vt2[10]));
            }
            if (PatchVtableSlot(vt2, 10, reinterpret_cast<void*>(&HookedGetMatchingFonts), nullptr)) {
                FLog(L"fonts: hooked IDWriteFontCollection2::GetMatchingFonts (vt=%p)", vt2);
            }
        }
    }
}

void PatchFallbackObject(IDWriteFontFallback* fb) {
    if (!fb) return;
    void** vt = *reinterpret_cast<void***>(fb);
    {
        std::lock_guard<std::mutex> lock(g_dwMx);
        if (g_patchedFallbacks.count(vt)) return;
        g_patchedFallbacks.insert(vt);
    }

    if (vt[3] != reinterpret_cast<void*>(&HookedMapCharacters)) {
        {
            std::lock_guard<std::mutex> lock(g_dwMx);
            g_origMapChars.Record(vt, reinterpret_cast<MapCharactersFn>(vt[3]));
        }
        if (PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&HookedMapCharacters), nullptr)) {
            FLog(L"fonts: hooked IDWriteFontFallback::MapCharacters (vt=%p)", vt);
        }
    }

    ComPtr<IDWriteFontFallback1> fb1;
    if (SUCCEEDED(fb->QueryInterface(__uuidof(IDWriteFontFallback1), &fb1)) && fb1) {
        void** vt1 = *reinterpret_cast<void***>(fb1.Get());
        if (vt1[4] != reinterpret_cast<void*>(&HookedMapCharacters1)) {
            {
                std::lock_guard<std::mutex> lock(g_dwMx);
                g_origMapChars1.Record(vt1, reinterpret_cast<MapCharacters1Fn>(vt1[4]));
            }
            if (PatchVtableSlot(vt1, 4, reinterpret_cast<void*>(&HookedMapCharacters1), nullptr)) {
                FLog(L"fonts: hooked IDWriteFontFallback1::MapCharacters (vt=%p)", vt1);
            }
        }
    }
}

void InstallDirectWriteHooks() {
    ComPtr<IDWriteFactory> factory;
    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                     reinterpret_cast<IUnknown**>(factory.GetAddressOf()));
    if (FAILED(hr) || !factory) {
        FLog(L"fonts: DWriteCreateFactory failed (0x%08X)", static_cast<unsigned>(hr));
        return;
    }
    g_dwFactory = factory;

    ComPtr<IDWriteFontCollection> sysColl;
    if (SUCCEEDED(factory->GetSystemFontCollection(&sysColl, FALSE)) && sysColl) {
        g_sysCollection = sysColl;
        PatchCollectionObject(sysColl.Get());
    }

    ComPtr<IDWriteFactory6> f6;
    if (SUCCEEDED(factory.As(&f6)) && f6) {
        ComPtr<IDWriteFontCollection2> c2Wws;
        if (SUCCEEDED(f6->GetSystemFontCollection(FALSE, DWRITE_FONT_FAMILY_MODEL_WEIGHT_STRETCH_STYLE, &c2Wws)) && c2Wws) {
            PatchCollectionObject(c2Wws.Get());
        }
        ComPtr<IDWriteFontCollection2> c2Typo;
        if (SUCCEEDED(f6->GetSystemFontCollection(FALSE, DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC, &c2Typo)) && c2Typo) {
            PatchCollectionObject(c2Typo.Get());
        }
    }

    ComPtr<IDWriteFactory2> f2;
    if (SUCCEEDED(factory.As(&f2)) && f2) {
        ComPtr<IDWriteFontFallback> fb;
        if (SUCCEEDED(f2->GetSystemFontFallback(&fb)) && fb) {
            PatchFallbackObject(fb.Get());
        }
    }
}

// ================================================================ Web (CDP) Font Worker

std::string BuildWebFontCss(bool segoeVar, bool notoEmoji, bool notoMono) {
    std::ostringstream css;

    if (segoeVar) {
        static const char* kSansAliases[] = {
            "Segoe UI",
            "Segoe UI Light",
            "Segoe UI Semilight",
            "Segoe UI Semibold",
            "Segoe UI Bold",
            "Segoe UI Black",
            "Segoe UI Variable",
            "Segoe UI Variable Text",
            "Segoe UI Variable Small",
            "ABC Oracle",
            "ABCOracle",
            "ABC Oracle Triple",
            "system-ui",
            "-apple-system",
            "BlinkMacSystemFont",
        };
        for (const char* alias : kSansAliases) {
            css << "@font-face{font-family:\"" << alias
                << "\";src:local(\"Segoe UI Variable Display\");font-weight:100 900;font-style:normal;}\n";
            css << "@font-face{font-family:\"" << alias
                << "\";src:local(\"Segoe UI Variable Display\");font-weight:100 900;font-style:italic;}\n";
        }
        // Override Dia's built-in Chat and New Tab body font variables so they
        // always use Segoe UI Variable Display even if page CSS loads later.
        css << ":root{--dia-ff-text:\"Segoe UI Variable Display\"";
        if (notoEmoji) css << ",\"__dt_noto_flags\",\"__dt_noto_emoji\"";
        css << ",sans-serif !important;--home-font-body:\"Segoe UI Variable Display\"";
        if (notoEmoji) css << ",\"__dt_noto_flags\",\"__dt_noto_emoji\"";
        css << ",sans-serif !important;}\n";
    }

    if (notoEmoji) {
        const char* mainLocal = notoMono ? "Noto Emoji" : "Noto Color Emoji";
        // Regional-indicator flags range (separate font in 3D Noto Color Emoji).
        const char* kFlagsRange = "U+1F1E6-1F1FF";
        // Emoji ranges deliberately excluding bare ASCII space/digits/#/* so
        // ordinary text numbers and punctuation are never replaced.
        const char* kEmojiRange =
            "U+200D,U+203C,U+2049,U+20E3,U+2139,U+2194-2199,U+21A9-21AA,"
            "U+231A-231B,U+2328,U+23CF,U+23E9-23F3,U+23F8-23FA,U+24C2,"
            "U+25AA-25AB,U+25B6,U+25C0,U+25FB-25FE,U+2600-27BF,U+2934-2935,"
            "U+2B05-2B07,U+2B1B-2B1C,U+2B50,U+2B55,U+3030,U+303D,U+3297,U+3299,"
            "U+FE0F,U+1F000-1F1E5,U+1F200-1FAFF";

        static const char* kEmojiAliases[] = {
            "Segoe UI Emoji",
            "Apple Color Emoji",
            "Twemoji Mozilla",
            "Android Emoji",
            "EmojiOne Mozilla",
            "EmojiSymbols",
            "__dt_noto_emoji",
        };
        for (const char* alias : kEmojiAliases) {
            if (!notoMono) {
                css << "@font-face{font-family:\"" << alias
                    << "\";src:local(\"Noto Color Emoji Flags\");unicode-range:"
                    << kFlagsRange << ";}\n";
            }
            css << "@font-face{font-family:\"" << alias
                << "\";src:local(\"" << mainLocal
                << "\");unicode-range:" << kEmojiRange << ";}\n";
        }
        css << "@font-face{font-family:\"__dt_noto_flags\";src:local(\""
            << (notoMono ? "Noto Emoji" : "Noto Color Emoji Flags")
            << "\");unicode-range:" << kFlagsRange << ";}\n";
    }

    return css.str();
}

std::string JsEscapeSingleQuoted(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 32);
    for (char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string BuildWebFontCleanupScript() {
    return
        "(function(){"
        "if(window.__dtFontsCleanup){try{window.__dtFontsCleanup();}catch(e){}}"
        "var s=document.getElementById('__diatweaks-fonts');"
        "if(s&&s.parentNode)s.parentNode.removeChild(s);"
        "})();";
}

std::string BuildWebFontScript(bool segoeVar, bool notoEmoji, bool notoMono) {
    // Pure CSS @font-face + :root variables: O(1) runtime cost, zero
    // MutationObserver, zero querySelectorAll('*'), zero layout thrash, and
    // zero retained DOM nodes (WeakSet only for the one-shot idle fallback).
    std::string css = BuildWebFontCss(segoeVar, notoEmoji, notoMono);
    std::string js;
    js.reserve(css.size() + 1800);
    js += "(function(){";
    js += "if(window.__dtFontsCleanup){try{window.__dtFontsCleanup();}catch(e){}}";
    js += "var CSS='" + JsEscapeSingleQuoted(css) + "';";
    js += "var SID='__diatweaks-fonts';";
    js += "var saved=new WeakMap();";
    js += "var touched=[];";
    js += "function injectStyle(){";
    js += "  try{";
    js += "    var host=document.head||document.documentElement;";
    js += "    if(!host)return;";
    js += "    var el=document.getElementById(SID);";
    js += "    if(!el){el=document.createElement('style');el.id=SID;el.textContent=CSS;host.appendChild(el);}";
    js += "    else{if(el.textContent!==CSS)el.textContent=CSS;if(host.lastElementChild!==el)host.appendChild(el);}";
    js += "  }catch(e){}";
    js += "}";
    js += "injectStyle();";
    js += "function onLoad(){injectStyle();}";
    js += "if(document.readyState==='loading')document.addEventListener('DOMContentLoaded',onLoad,{once:true});";
    js += "window.addEventListener('load',onLoad,{once:true});";

    if (notoEmoji) {
        // Optional one-shot idle fallback ONLY for pages that do not list any
        // emoji family on an emoji-bearing element. Strictly O(1) steady-state
        // (no MutationObserver, no querySelectorAll('*'), bounded to 300 nodes).
        js += "var EMOJI_RE=/[\\u{1F000}-\\u{1FAFF}\\u{2600}-\\u{27BF}\\u{2B05}-\\u{2B55}\\u{231A}-\\u{23FA}\\uFE0F]/u;";
        js += "var CHAIN='\"__dt_noto_flags\", \"__dt_noto_emoji\"';";
        js += "function oneShotFallback(){";
        js += "  try{";
        js += "    var root=document.body;if(!root)return;";
        js += "    var w=document.createTreeWalker(root,4,null);";
        js += "    var n,seen=0,pending=[];";
        js += "    while((n=w.nextNode())&&seen<600){";
        js += "      seen++;";
        js += "      if(n.nodeValue&&n.nodeValue.length<500&&EMOJI_RE.test(n.nodeValue)){";
        js += "        var el=n.parentElement;";
        js += "        if(el&&!saved.has(el)){";
        js += "          var tag=el.tagName;";
        js += "          if(tag!=='SCRIPT'&&tag!=='STYLE'&&tag!=='NOSCRIPT')pending.push(el);";
        js += "        }";
        js += "      }";
        js += "    }";
        js += "    if(!pending.length)return;";
        js += "    var styles=[];";
        js += "    for(var i=0;i<pending.length;i++)styles.push(getComputedStyle(pending[i]).fontFamily||'');";
        js += "    for(var j=0;j<pending.length;j++){";
        js += "      var el=pending[j],ff=styles[j];";
        js += "      if(/Emoji|Noto/i.test(ff))continue;";
        js += "      saved.set(el,[el.style.getPropertyValue('font-family'),el.style.getPropertyPriority('font-family')]);";
        js += "      touched.push(window.WeakRef?new WeakRef(el):null);";
        js += "      el.style.setProperty('font-family',ff?(ff+', '+CHAIN):CHAIN,el.style.getPropertyPriority('font-family')||'');";
        js += "    }";
        js += "  }catch(e){}";
        js += "}";
        js += "var ric=window.requestIdleCallback||function(f){setTimeout(f,1200);};";
        js += "if(document.readyState==='complete')ric(oneShotFallback);";
        js += "else window.addEventListener('load',function(){ric(oneShotFallback);},{once:true});";
    }

    js += "window.__dtFontsCleanup=function(){";
    js += "  window.removeEventListener('load',onLoad,false);";
    js += "  for(var i=0;i<touched.length;i++){try{var r=touched[i],el=r&&r.deref?r.deref():null;if(el&&saved.has(el)){var v=saved.get(el);if(v[0])el.style.setProperty('font-family',v[0],v[1]);else el.style.removeProperty('font-family');}}catch(e){}}";
    js += "  touched.length=0;";
    js += "  var s=document.getElementById(SID);if(s&&s.parentNode)s.parentNode.removeChild(s);";
    js += "};";
    js += "})();";
    return js;
}

void WebFontsWorker() {
    uint64_t cachedRev = 0;
    bool cachedVar = false;
    bool cachedNoto = false;
    bool cachedMono = false;
    std::string cachedScript;
    std::string cleanupScript = BuildWebFontCleanupScript();
    std::map<std::wstring, ULONGLONG> retryAfter;
    bool hadAnySessions = false;
    bool loggedPortMissing = false;

    while (true) {
        const bool varOn = g_segoeVar.load();
        const bool notoOn = g_notoEmoji.load();
        const bool monoOn = g_notoMono.load();
        const uint64_t rev = g_revision.load();

        if (rev != cachedRev || varOn != cachedVar || notoOn != cachedNoto || monoOn != cachedMono) {
            cachedRev = rev;
            cachedVar = varOn;
            cachedNoto = notoOn;
            cachedMono = monoOn;
            cachedScript = (varOn || notoOn) ? BuildWebFontScript(varOn, notoOn, monoOn) : std::string();
            retryAfter.clear();
            loggedPortMissing = false;
        }

        if (varOn || notoOn || hadAnySessions) {
            std::vector<Cdp::Target> targets;
            if (Cdp::ListTargets(kDevToolsPort, targets)) {
                loggedPortMissing = false;
                const ULONGLONG now = GetTickCount64();
                std::vector<std::wstring> liveIds;
                bool anyLive = false;
                for (const auto& t : targets) {
                    if (t.id.empty()) continue;
                    // Attach only to page targets — skips ad/tracker/recaptcha iframes.
                    if (t.type != L"page") continue;
                    if (t.url.rfind(L"devtools://", 0) == 0) continue;
                    liveIds.push_back(t.id);
                    if (varOn || notoOn) {
                        anyLive = true;
                        auto rit = retryAfter.find(t.id);
                        if (rit != retryAfter.end() && now < rit->second) continue;
                        if (!Cdp::SyncDocumentScriptPinned(kDevToolsPort, t.id, rev,
                                                           cachedScript, cachedScript)) {
                            retryAfter[t.id] = now + 10000;
                        } else {
                            retryAfter.erase(t.id);
                        }
                    } else {
                        Cdp::SyncDocumentScriptPinned(kDevToolsPort, t.id, rev, "", cleanupScript);
                    }
                }
                Cdp::ReleaseStaleScriptSessions(liveIds);
                for (auto it = retryAfter.begin(); it != retryAfter.end();) {
                    if (std::find(liveIds.begin(), liveIds.end(), it->first) == liveIds.end()) {
                        it = retryAfter.erase(it);
                    } else {
                        ++it;
                    }
                }
                hadAnySessions = (varOn || notoOn) && anyLive;
            } else if ((varOn || notoOn) && !loggedPortMissing) {
                loggedPortMissing = true;
                FLog(L"fonts: CDP port %d unreachable - web/chat CSS overrides require launching Dia with --remote-debugging-port=%d",
                     kDevToolsPort, kDevToolsPort);
            }
        }

        Sleep(loggedPortMissing ? 10000 : 2000);
    }
}

}  // namespace

// ================================================================ Public API

void SetLogCallback(LogFn fn) {
    g_logFn.store(fn);
}

void Init() {
    std::call_once(g_initOnce, []() {
        InstallDirectWriteHooks();
        std::thread(WebFontsWorker).detach();
    });
}

void Update(bool segoeUiVariable, bool notoEmoji, bool notoMono) {
    const bool prevVar = g_segoeVar.exchange(segoeUiVariable);
    const bool prevNoto = g_notoEmoji.exchange(notoEmoji);
    const bool prevMono = g_notoMono.exchange(notoMono);
    if (prevVar != segoeUiVariable || prevNoto != notoEmoji || prevMono != notoMono) {
        g_revision.fetch_add(1);
        FLog(L"fonts: updated state (segoeVar=%d notoEmoji=%d notoMono=%d rev=%llu)",
             segoeUiVariable ? 1 : 0, notoEmoji ? 1 : 0, notoMono ? 1 : 0,
             static_cast<unsigned long long>(g_revision.load()));
    }
}

bool IsIconFont(const std::wstring& familyName) {
    const std::wstring l = Lower(familyName);
    return l.find(L"fluent icons") != std::wstring::npos ||
           l.find(L"mdl2") != std::wstring::npos ||
           l.find(L"segoe ui symbol") != std::wstring::npos ||
           l.find(L"icon") != std::wstring::npos ||
           l.find(L"symbol") != std::wstring::npos;
}

bool IsReplaceableSansFamily(const std::wstring& familyName) {
    const std::wstring l = Lower(Trim(familyName));
    return l == L"segoe ui" ||
           l == L"segoe ui light" ||
           l == L"segoe ui semilight" ||
           l == L"segoe ui semibold" ||
           l == L"segoe ui bold" ||
           l == L"segoe ui black" ||
           l == L"segoe ui variable" ||
           l == L"segoe ui variable text" ||
           l == L"segoe ui variable small" ||
           l == L"sans-serif" ||
           l == L"system-ui" ||
           l == L"-apple-system" ||
           l == L"blinkmacsystemfont" ||
           l == L"xamlautofontfamily";
}

std::wstring ComposeUiFontChain(const std::wstring& baseFamily,
                                bool segoeUiVariable,
                                bool notoEmoji,
                                bool notoMono,
                                bool emojiFirst) {
    if (!baseFamily.empty() && IsIconFont(baseFamily)) return L"";

    // Parse baseFamily and strip existing emoji aliases / replaceable Segoe UI tokens.
    std::vector<std::wstring> keptText;
    for (auto& part : SplitFamilies(baseFamily)) {
        if (IsEmojiFamilyName(part)) continue;
        if (segoeUiVariable && IsReplaceableSansFamily(part)) continue;
        keptText.push_back(std::move(part));
    }

    std::vector<std::wstring> result;
    auto pushUnique = [&](const std::wstring& name) {
        const std::wstring ln = Lower(name);
        for (const auto& existing : result) {
            if (Lower(existing) == ln) return;
        }
        result.push_back(name);
    };

    auto pushEmoji = [&]() {
        if (!notoEmoji) return;
        if (notoMono) {
            pushUnique(kNotoMonoFamily);
        } else {
            pushUnique(kNotoColorFamily);
            pushUnique(kNotoFlagsFamily);
        }
        pushUnique(L"Segoe UI Emoji");
    };

    auto pushText = [&]() {
        if (segoeUiVariable) {
            if (keptText.empty()) {
                pushUnique(kVarDisplayFamily);
            } else {
                for (const auto& f : keptText) pushUnique(f);
                pushUnique(kVarDisplayFamily);
            }
        } else if (!keptText.empty()) {
            for (const auto& f : keptText) pushUnique(f);
        } else {
            pushUnique(L"Segoe UI");
        }
    };

    if (emojiFirst) {
        pushEmoji();
        pushText();
    } else {
        pushText();
        pushEmoji();
    }

    std::wstring out;
    for (size_t i = 0; i < result.size(); ++i) {
        if (i) out += L", ";
        out += result[i];
    }
    return out;
}

}  // namespace Fonts
