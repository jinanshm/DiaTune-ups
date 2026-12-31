// localtweaks.cpp - Dynamic local tweak DLL loader and state manager.

#include "localtweaks.h"
#include "local_sdk.h"
#include "engine.h"

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace LocalTweaks {
namespace {

struct LoadedModule {
    std::wstring id;
    std::wstring kind;
    std::wstring path;
    std::wstring status;
    std::wstring error;
    HMODULE mod = nullptr;
    PFN_DiaTweak_Tick fnTick = nullptr;
    PFN_DiaTweak_Apply fnApply = nullptr;
    PFN_DiaTweak_ElementAdded fnAdded = nullptr;
    PFN_DiaTweak_Shutdown fnShutdown = nullptr;
    std::vector<LocalPatchInfo> patches;
};

std::recursive_mutex g_mx;
std::vector<LoadedModule> g_modules;
std::atomic<bool> g_initialized{false};
std::atomic<bool> g_localSafeMode{false};
std::atomic<bool> g_firstTickDone{false};

std::wstring Utf8ToWide(const char* s) {
    if (!s || !s[0]) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::string JsonEscape(const std::wstring& w) {
    std::string s = WideToUtf8(w);
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
    }
    return out;
}

std::wstring ConfigPath() {
    return Engine_Dir() + L"\\xaml.cfg";
}

std::wstring LocalStatePath() {
    return Engine_Dir() + L"\\local-state.json";
}

std::wstring LoadingFlagPath() {
    return Engine_Dir() + L"\\local-loading.flag";
}

// ---- Host callbacks exposed via DiaTweakHost ----

void Host_Log(const char* fmt, ...) {
    if (!fmt) return;
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Engine_Log("%s", buf);
}

const wchar_t* Host_StateDir() {
    static thread_local std::wstring s_dir;
    s_dir = Engine_Dir();
    return s_dir.c_str();
}

const wchar_t* Host_LocalDir() {
    static thread_local std::wstring s_local;
    s_local = LocalDir();
    return s_local.c_str();
}

bool Host_TweakOn(const char* key) {
    if (!key) return false;
    return Engine_TweakOn(Utf8ToWide(key));
}

int Host_TweakValue(const char* key, wchar_t* buf, int bufChars) {
    if (!key || !buf || bufChars <= 0) return 0;
    std::wstring val = Engine_TweakValue(Utf8ToWide(key));
    wcsncpy_s(buf, bufChars, val.c_str(), _TRUNCATE);
    return static_cast<int>(val.size());
}

void Host_SetTweak(const char* key, bool on, const wchar_t* value) {
    if (!key) return;
    std::wstring wkey = Utf8ToWide(key);
    if (value) {
        std::wstring wval(value);
        Engine_SetTweak(wkey, on, &wval);
    } else {
        Engine_SetTweak(wkey, on, nullptr);
    }
}

void Host_ForEachNode(DiaTweakNodeCallback cb, void* userData) {
    if (!cb) return;
    Engine_ForEachNode([&](const NodeRef& r) {
        DiaTweakNodeRef ref{};
        ref.handle = static_cast<uint64_t>(r.handle);
        ref.type = r.type.c_str();
        ref.name = r.name.c_str();
        cb(&ref, userData);
    });
}

int Host_FindNodes(const wchar_t* name, uint64_t* outHandles, int maxHandles) {
    if (!name || !outHandles || maxHandles <= 0) return 0;
    auto nodes = Engine_FindNodes(name);
    int count = static_cast<int>(nodes.size());
    if (count > maxHandles) count = maxHandles;
    for (int i = 0; i < count; ++i) {
        outHandles[i] = static_cast<uint64_t>(nodes[i]);
    }
    return count;
}

uint64_t Host_ParentNode(uint64_t handle) {
    return static_cast<uint64_t>(Engine_Parent(static_cast<InstanceHandle>(handle)));
}

int Host_NodeName(uint64_t handle, wchar_t* buf, int bufChars) {
    if (!buf || bufChars <= 0) return 0;
    std::wstring name = Engine_Name(static_cast<InstanceHandle>(handle));
    wcsncpy_s(buf, bufChars, name.c_str(), _TRUNCATE);
    return static_cast<int>(name.size());
}

int Host_NodeType(uint64_t handle, wchar_t* buf, int bufChars) {
    if (!buf || bufChars <= 0) return 0;
    std::wstring type = Engine_Type(static_cast<InstanceHandle>(handle));
    wcsncpy_s(buf, bufChars, type.c_str(), _TRUNCATE);
    return static_cast<int>(type.size());
}

void* Host_NodeObject(uint64_t handle) {
    return static_cast<void*>(Engine_Object(static_cast<InstanceHandle>(handle)));
}

void Host_OpenInNewTab(const wchar_t* text) {
    if (!text) return;
    Ui_OpenInNewTab(text);
}

struct FindMainCtx {
    DWORD pid = 0;
    HWND best = nullptr;
};

BOOL CALLBACK EnumMainHwndProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindMainCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;
    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, _countof(cls));
    if (wcscmp(cls, L"WinUIDesktopWin32WindowClass") == 0) {
        RECT r{};
        GetWindowRect(hwnd, &r);
        if ((r.right - r.left) >= 320 && (r.bottom - r.top) >= 240) {
            ctx->best = hwnd;
            return FALSE;
        }
    }
    return TRUE;
}

HWND Host_MainHwnd() {
    FindMainCtx ctx{GetCurrentProcessId(), nullptr};
    EnumWindows(EnumMainHwndProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

bool Host_IsSafeMode() {
    return Engine_SafeMode() || g_localSafeMode.load();
}

DiaTweakHost BuildHost() {
    DiaTweakHost h{};
    h.abiVersion = DIATWEAK_ABI_VERSION;
    h.log = Host_Log;
    h.stateDir = Host_StateDir;
    h.localDir = Host_LocalDir;
    h.tweakOn = Host_TweakOn;
    h.tweakValue = Host_TweakValue;
    h.setTweak = Host_SetTweak;
    h.forEachNode = Host_ForEachNode;
    h.findNodes = Host_FindNodes;
    h.parentNode = Host_ParentNode;
    h.nodeName = Host_NodeName;
    h.nodeType = Host_NodeType;
    h.nodeObject = Host_NodeObject;
    h.openInNewTab = Host_OpenInNewTab;
    h.mainHwnd = Host_MainHwnd;
    h.isSafeMode = Host_IsSafeMode;
    return h;
}

// SEH-guarded helpers (isolated in C-style functions without C++ unwind objects).
bool SafeCallInit(PFN_DiaTweak_Init fn, const DiaTweakHost* host, const DiaTweakDef** defs, int* count, DWORD* excCode) {
    __try {
        return fn(host, defs, count);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (excCode) *excCode = GetExceptionCode();
        return false;
    }
}

void SafeCallTick(PFN_DiaTweak_Tick fn, DWORD* excCode) {
    __try {
        fn();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (excCode) *excCode = GetExceptionCode();
    }
}

void SafeCallApply(PFN_DiaTweak_Apply fn, const char* key, bool on, const wchar_t* val) {
    __try {
        fn(key, on, val);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SafeCallAdded(PFN_DiaTweak_ElementAdded fn, const wchar_t* name) {
    __try {
        fn(name);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SafeCallShutdown(PFN_DiaTweak_Shutdown fn) {
    __try {
        fn();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void WriteLocalStateJson() {
    std::string json = "{\n  \"abiVersion\": " + std::to_string(DIATWEAK_ABI_VERSION) +
                       ",\n  \"safeMode\": " + (g_localSafeMode.load() ? "true" : "false") +
                       ",\n  \"items\": [";
    for (size_t i = 0; i < g_modules.size(); ++i) {
        const auto& m = g_modules[i];
        if (i > 0) json += ",";
        json += "\n    {\n";
        json += "      \"id\": \"" + JsonEscape(m.id) + "\",\n";
        json += "      \"kind\": \"" + JsonEscape(m.kind) + "\",\n";
        json += "      \"status\": \"" + JsonEscape(m.status) + "\",\n";
        if (!m.error.empty()) {
            json += "      \"error\": \"" + JsonEscape(m.error) + "\",\n";
        } else {
            json += "      \"error\": null,\n";
        }
        json += "      \"path\": \"" + JsonEscape(m.path) + "\",\n";
        json += "      \"patches\": [";
        for (size_t j = 0; j < m.patches.size(); ++j) {
            const auto& p = m.patches[j];
            if (j > 0) json += ",";
            json += "\n        {\n";
            json += "          \"key\": \"" + JsonEscape(p.key) + "\",\n";
            json += "          \"title\": \"" + JsonEscape(p.title) + "\",\n";
            json += "          \"detail\": \"" + JsonEscape(p.detail) + "\",\n";
            json += "          \"section\": \"" + JsonEscape(p.section) + "\",\n";
            json += "          \"defaultOn\": " + std::string(p.defaultOn ? "true" : "false") + ",\n";
            json += "          \"order\": " + std::to_string(p.order) + ",\n";
            json += "          \"supported\": true,\n";
            json += "          \"local\": true\n";
            json += "        }";
        }
        json += "\n      ]\n";
        json += "    }";
    }
    json += "\n  ]\n}\n";

    std::wstring path = LocalStatePath();
    std::wstring tmp = path + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hf, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
        CloseHandle(hf);
        MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

void TryLoadDll(LoadedModule& item, const DiaTweakHost& host, std::set<std::wstring>& usedKeys) {
    HMODULE mod = LoadLibraryW(item.path.c_str());
    if (!mod) {
        DWORD err = GetLastError();
        wchar_t msg[128]{};
        swprintf_s(msg, _countof(msg), L"LoadLibrary failed (error %lu)", err);
        item.status = L"failed";
        item.error = msg;
        return;
    }

    auto fnAbi = reinterpret_cast<PFN_DiaTweak_GetAbiVersion>(GetProcAddress(mod, "DiaTweak_GetAbiVersion"));
    auto fnInit = reinterpret_cast<PFN_DiaTweak_Init>(GetProcAddress(mod, "DiaTweak_Init"));
    if (!fnAbi || !fnInit) {
        item.status = L"incompatible";
        item.error = L"Missing DiaTweak_GetAbiVersion or DiaTweak_Init export";
        FreeLibrary(mod);
        return;
    }

    int abi = fnAbi();
    if (abi != DIATWEAK_ABI_VERSION) {
        wchar_t msg[160]{};
        swprintf_s(msg, _countof(msg), L"Built for DiaTweaks ABI v%d (expected v%d) — recompile from source",
                   abi, DIATWEAK_ABI_VERSION);
        item.status = L"incompatible";
        item.error = msg;
        FreeLibrary(mod);
        return;
    }

    const DiaTweakDef* defs = nullptr;
    int count = 0;
    DWORD exc = 0;
    if (!SafeCallInit(fnInit, &host, &defs, &count, &exc)) {
        wchar_t msg[160]{};
        if (exc != 0) {
            swprintf_s(msg, _countof(msg), L"Crashed during DiaTweak_Init (0x%08lX)", exc);
        } else {
            swprintf_s(msg, _countof(msg), L"DiaTweak_Init returned false");
        }
        item.status = L"failed";
        item.error = msg;
        FreeLibrary(mod);
        return;
    }

    if (defs && count > 0) {
        for (int i = 0; i < count; ++i) {
            const DiaTweakDef& d = defs[i];
            std::wstring key = Utf8ToWide(d.key);
            if (key.empty()) continue;
            if (IsBuiltInKey(key) || usedKeys.count(key)) {
                Engine_Log("localtweaks: dropping duplicate key '%s' from %S", d.key, item.id.c_str());
                continue;
            }
            usedKeys.insert(key);
            LocalPatchInfo p;
            p.key = key;
            p.title = Utf8ToWide(d.title);
            if (p.title.empty()) p.title = key;
            p.detail = Utf8ToWide(d.detail);
            p.section = Utf8ToWide(d.section);
            if (p.section.empty()) p.section = L"Local";
            p.icon = Utf8ToWide(d.icon);
            p.defaultOn = d.defaultOn;
            p.order = d.order > 0 ? d.order : 1000 + i;
            p.requiresKey = Utf8ToWide(d.requiresKey);
            p.disabledByKey = Utf8ToWide(d.disabledByKey);
            if (d.choices && d.choiceCount > 0) {
                for (int c = 0; c < d.choiceCount; ++c) {
                    std::wstring cv = Utf8ToWide(d.choices[c].value);
                    std::wstring cl = Utf8ToWide(d.choices[c].label);
                    if (!cv.empty()) p.choices.emplace_back(cv, cl.empty() ? cv : cl);
                }
            }
            item.patches.push_back(std::move(p));
        }
    }

    item.mod = mod;
    item.fnTick = reinterpret_cast<PFN_DiaTweak_Tick>(GetProcAddress(mod, "DiaTweak_Tick"));
    item.fnApply = reinterpret_cast<PFN_DiaTweak_Apply>(GetProcAddress(mod, "DiaTweak_Apply"));
    item.fnAdded = reinterpret_cast<PFN_DiaTweak_ElementAdded>(GetProcAddress(mod, "DiaTweak_ElementAdded"));
    item.fnShutdown = reinterpret_cast<PFN_DiaTweak_Shutdown>(GetProcAddress(mod, "DiaTweak_Shutdown"));
    item.status = L"loaded";
    Engine_Log("localtweaks: loaded %S (%zu patch(es))", item.id.c_str(), item.patches.size());
}

}  // namespace

std::wstring LocalDir() {
    std::wstring dir = Engine_Dir() + L"\\local";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool IsEnabled() {
    return GetPrivateProfileIntW(L"tweaks", L"localTweaks", 1, ConfigPath().c_str()) != 0;
}

void SetEnabled(bool on) {
    WritePrivateProfileStringW(L"tweaks", L"localTweaks", on ? L"1" : L"0", ConfigPath().c_str());
    if (on) {
        g_localSafeMode.store(false);
        DeleteFileW(LoadingFlagPath().c_str());
    }
}

void Init() {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    if (g_initialized.exchange(true)) return;

    std::wstring dir = LocalDir();

    if (!IsEnabled() || Engine_SafeMode()) {
        Engine_Log("localtweaks: disabled or in safe mode");
        WriteLocalStateJson();
        return;
    }

    // If a previous launch crashed while loading/ticking local tweaks, enter local safe mode.
    std::wstring flag = LoadingFlagPath();
    if (GetFileAttributesW(flag.c_str()) != INVALID_FILE_ATTRIBUTES) {
        g_localSafeMode.store(true);
        DeleteFileW(flag.c_str());
        Engine_Log("localtweaks: previous launch crashed while local tweaks were active; entering local safe mode");
        WriteLocalStateJson();
        return;
    }

    // Create loading guard flag; cleared after first successful Tick().
    HANDLE hf = CreateFileW(flag.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) CloseHandle(hf);

    static DiaTweakHost s_host = BuildHost();
    s_host = BuildHost();
    std::set<std::wstring> usedKeys;

    WIN32_FIND_DATAW fd{};
    std::wstring pattern = dir + L"\\*";
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring name = fd.cFileName;
            std::wstring full = dir + L"\\" + name;

            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (name.starts_with(L".")) continue;
                LoadedModule item;
                item.id = name;
                item.kind = L"folder";
                std::wstring dllPath = full + L"\\" + name + L".dll";
                if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    // Fallback: any *.dll inside the folder
                    WIN32_FIND_DATAW subFd{};
                    HANDLE hSub = FindFirstFileW((full + L"\\*.dll").c_str(), &subFd);
                    if (hSub != INVALID_HANDLE_VALUE) {
                        dllPath = full + L"\\" + subFd.cFileName;
                        FindClose(hSub);
                    } else {
                        dllPath.clear();
                    }
                }
                if (dllPath.empty()) {
                    item.path = full;
                    item.status = L"failed";
                    item.error = L"Not built yet — run: diatweaks local build " + name;
                } else {
                    item.path = dllPath;
                    TryLoadDll(item, s_host, usedKeys);
                }
                g_modules.push_back(std::move(item));
            } else {
                size_t dot = name.rfind(L'.');
                if (dot == std::wstring::npos) continue;
                std::wstring ext = name.substr(dot);
                std::wstring stem = name.substr(0, dot);
                if (_wcsicmp(ext.c_str(), L".dll") == 0) {
                    LoadedModule item;
                    item.id = stem;
                    item.kind = L"dll";
                    item.path = full;
                    TryLoadDll(item, s_host, usedKeys);
                    g_modules.push_back(std::move(item));
                } else if (_wcsicmp(ext.c_str(), L".cpp") == 0) {
                    // Single-file .cpp local tweak: look for companion .dll in .build\<stem>.dll or <stem>.dll
                    std::wstring builtDll = dir + L"\\.build\\" + stem + L".dll";
                    if (GetFileAttributesW(builtDll.c_str()) == INVALID_FILE_ATTRIBUTES) {
                        // Also check same-dir <stem>.dll (if not already loaded)
                        std::wstring sameDirDll = dir + L"\\" + stem + L".dll";
                        if (GetFileAttributesW(sameDirDll.c_str()) == INVALID_FILE_ATTRIBUTES) {
                            LoadedModule item;
                            item.id = stem;
                            item.kind = L"cpp";
                            item.path = full;
                            item.status = L"failed";
                            item.error = L"Not built yet — run: diatweaks local build " + stem;
                            g_modules.push_back(std::move(item));
                        }
                    } else {
                        LoadedModule item;
                        item.id = stem;
                        item.kind = L"cpp";
                        item.path = builtDll;
                        TryLoadDll(item, s_host, usedKeys);
                        g_modules.push_back(std::move(item));
                    }
                }
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    WriteLocalStateJson();
}

void Tick() {
    if (!g_initialized.load()) Init();
    if (!Engine_TweakOn(L"localTweaks") || Engine_SafeMode() || g_localSafeMode.load()) return;

    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (auto& m : g_modules) {
        if (m.mod && m.fnTick) {
            DWORD exc = 0;
            SafeCallTick(m.fnTick, &exc);
            if (exc != 0) {
                wchar_t msg[128]{};
                swprintf_s(msg, _countof(msg), L"Crashed in DiaTweak_Tick (0x%08lX)", exc);
                m.status = L"failed";
                m.error = msg;
                m.fnTick = nullptr;
                WriteLocalStateJson();
            }
        }
    }
    if (!g_firstTickDone.exchange(true)) {
        DeleteFileW(LoadingFlagPath().c_str());
    }
}

void ElementAdded(const std::wstring& name) {
    if (!Engine_TweakOn(L"localTweaks") || Engine_SafeMode() || g_localSafeMode.load()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (auto& m : g_modules) {
        if (m.mod && m.fnAdded) {
            SafeCallAdded(m.fnAdded, name.c_str());
        }
    }
}

void NotifyApply(const std::wstring& key, bool on, const std::wstring& value) {
    if (!Engine_TweakOn(L"localTweaks") || Engine_SafeMode() || g_localSafeMode.load()) return;
    std::string ukey = WideToUtf8(key);
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (auto& m : g_modules) {
        if (!m.mod || !m.fnApply) continue;
        for (const auto& p : m.patches) {
            if (p.key == key) {
                SafeCallApply(m.fnApply, ukey.c_str(), on, value.c_str());
                break;
            }
        }
    }
}

void Shutdown() {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (auto& m : g_modules) {
        if (m.mod) {
            if (m.fnShutdown) SafeCallShutdown(m.fnShutdown);
            FreeLibrary(m.mod);
            m.mod = nullptr;
        }
    }
    g_modules.clear();
    DeleteFileW(LoadingFlagPath().c_str());
}

std::vector<LocalItemInfo> GetItems() {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    std::vector<LocalItemInfo> out;
    for (const auto& m : g_modules) {
        LocalItemInfo info;
        info.id = m.id;
        info.kind = m.kind;
        info.status = m.status;
        info.error = m.error;
        info.path = m.path;
        info.patches = m.patches;
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<LocalPatchInfo> GetPatches() {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    std::vector<LocalPatchInfo> out;
    for (const auto& m : g_modules) {
        if (m.status == L"loaded") {
            for (const auto& p : m.patches) out.push_back(p);
        }
    }
    return out;
}

bool HasKey(const std::wstring& key) {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (const auto& m : g_modules) {
        for (const auto& p : m.patches) {
            if (p.key == key) return true;
        }
    }
    return false;
}

bool GetDefaultOn(const std::wstring& key) {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (const auto& m : g_modules) {
        for (const auto& p : m.patches) {
            if (p.key == key) return p.defaultOn;
        }
    }
    return false;
}

std::wstring GetDefaultValue(const std::wstring& key) {
    std::lock_guard<std::recursive_mutex> lk(g_mx);
    for (const auto& m : g_modules) {
        for (const auto& p : m.patches) {
            if (p.key == key) {
                if (!p.choices.empty()) return p.choices[0].first;
                return p.defaultOn ? L"1" : L"0";
            }
        }
    }
    return L"";
}

}  // namespace LocalTweaks
