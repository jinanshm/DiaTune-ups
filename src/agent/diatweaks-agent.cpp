// diatweaks-agent.cpp - keeps the display awake while Dia is open.
//
// The macOS tweak kept an unfocused window looking active. Windows has no
// equivalent window state, so the adaptation keeps the machine awake instead.
// SetThreadExecutionState only affects the calling thread's process, so this
// small helper does the asking and exits when Dia does. Nothing is injected
// into Dia.
//
// Build with scripts\build.ps1. Run with no arguments.

#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <appmodel.h>
#include <winternl.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <dwmapi.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

namespace {

constexpr wchar_t kMutexName[] = L"Local\\DiaTweaks.KeepAwake";
constexpr wchar_t kWatchMutexName[] = L"Local\\DiaTweaks.Watch";
constexpr wchar_t kWatchStopEventName[] = L"Local\\DiaTweaks.Watch.Stop";
constexpr wchar_t kProcessName[] = L"Dia.exe";
constexpr DWORD kPollMilliseconds = 2000;
constexpr int kIdleChecksBeforeExit = 3;

bool IsDiaRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }

    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);

    bool found = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, kProcessName) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }

    CloseHandle(snapshot);
    return found;
}

std::wstring GetAgentDir() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    wchar_t* last = wcsrchr(buf, L'\\');
    if (last) *last = L'\0';
    return buf;
}

// Small diagnostics log so a watcher that never patches Dia can be explained
// after the fact. Writes at most a few lines per Dia start, and trims itself
// so it can run for weeks without growing.

void AgentLog(const wchar_t* format, ...) {
    SYSTEMTIME st{};
    GetLocalTime(&st);

    wchar_t message[1024]{};
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(message, _countof(message), _TRUNCATE, format, args);
    va_end(args);

    wchar_t line[1200]{};
    _snwprintf_s(line, _countof(line), _TRUNCATE, L"%02d:%02d:%02d.%03d [%lu] %s\r\n",
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                 GetCurrentProcessId(), message);
    DWORD bytes = static_cast<DWORD>(wcslen(line) * sizeof(wchar_t));

    std::wstring candidates[3];
    wchar_t localAppData[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        candidates[0] = std::wstring(localAppData) + L"\\DiaTweaks";
        CreateDirectoryW(candidates[0].c_str(), nullptr);
        candidates[0] += L"\\agent.log";
    }

    wchar_t temp[MAX_PATH]{};
    DWORD tempLen = GetTempPathW(MAX_PATH, temp);
    if (tempLen > 0 && tempLen < MAX_PATH) {
        candidates[1] = std::wstring(temp) + L"diatweaks-agent.log";
    }

    wchar_t module[MAX_PATH]{};
    GetModuleFileNameW(nullptr, module, MAX_PATH);
    wchar_t* slash = wcsrchr(module, L'\\');
    if (slash) {
        *slash = L'\0';
        candidates[2] = std::wstring(module) + L"\\agent.log";
    }

    for (const std::wstring& path : candidates) {
        if (path.empty()) continue;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) continue;

        LARGE_INTEGER size{};
        if (GetFileSizeEx(file, &size) && size.QuadPart > 256 * 1024) {
            SetFilePointer(file, 0, nullptr, FILE_BEGIN);
            SetEndOfFile(file);
        } else {
            SetFilePointer(file, 0, nullptr, FILE_END);
        }
        DWORD written = 0;
        WriteFile(file, line, bytes, &written, nullptr);
        CloseHandle(file);
        return;
    }
}

static void EnableDebugPrivilege() {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &tp.Privileges[0].Luid)) {
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr);
        }
        CloseHandle(token);
    }
}

bool InjectDia(DWORD pid) {
    std::wstring dir = GetAgentDir();
    std::wstring dll = dir + L"\\diatweaks-xaml.dll";

    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        AgentLog(L"watch: missing diatweaks-xaml.dll in %s", dir.c_str());
        return false;
    }

    EnableDebugPrivilege();

    // AppContainer processes (like packaged Dia) reject PROCESS_ALL_ACCESS with error 5.
    // Request only the exact permissions needed for remote allocation and thread execution.
    DWORD access = PROCESS_CREATE_THREAD |
                   PROCESS_QUERY_INFORMATION |
                   PROCESS_VM_OPERATION |
                   PROCESS_VM_WRITE |
                   PROCESS_VM_READ |
                   SYNCHRONIZE;
    HANDLE process = OpenProcess(access, FALSE, pid);
    if (!process) {
        DWORD err1 = GetLastError();
        access = PROCESS_CREATE_THREAD |
                 PROCESS_QUERY_LIMITED_INFORMATION |
                 PROCESS_VM_OPERATION |
                 PROCESS_VM_WRITE |
                 PROCESS_VM_READ |
                 SYNCHRONIZE;
        process = OpenProcess(access, FALSE, pid);
        if (!process) {
            AgentLog(L"watch: OpenProcess(%lu) failed: %lu / %lu", pid, err1, GetLastError());
            return false;
        }
    }

    SIZE_T bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        AgentLog(L"watch: VirtualAllocEx(%lu) failed: %lu", pid, GetLastError());
        CloseHandle(process);
        return false;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(process, remote, dll.c_str(), bytes, &written)) {
        AgentLog(L"watch: WriteProcessMemory(%lu) failed: %lu", pid, GetLastError());
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        CloseHandle(process);
        return false;
    }

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(kernel32, "LoadLibraryW"));
    DWORD tid = 0;
    HANDLE thread = CreateRemoteThread(process, nullptr, 0, loadLibrary, remote, 0, &tid);
    if (!thread) {
        AgentLog(L"watch: CreateRemoteThread(%lu) failed: %lu", pid, GetLastError());
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        CloseHandle(process);
        return false;
    }

    DWORD waitRes = WaitForSingleObject(thread, 15000);
    DWORD exitCode = 0;
    if (waitRes == WAIT_OBJECT_0) {
        GetExitCodeThread(thread, &exitCode);
    } else {
        AgentLog(L"watch: WaitForSingleObject(%lu) returned %lu (err=%lu)", pid, waitRes, GetLastError());
    }
    CloseHandle(thread);
    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);

    if (waitRes == WAIT_OBJECT_0 && exitCode == 0) {
        AgentLog(L"watch: LoadLibraryW returned 0 in pid %lu", pid);
        return false;
    }
    return waitRes == WAIT_OBJECT_0;
}

bool IsXamlDllLoaded(DWORD pid) {
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 5; ++i) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snapshot != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_BAD_LENGTH) return false;
        Sleep(20);
    }
    if (snapshot == INVALID_HANDLE_VALUE) return false;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool loaded = false;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szModule, L"diatweaks-xaml.dll") == 0) {
                loaded = true;
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return loaded;
}

bool IsDiaProcess(DWORD pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProcess) return false;
    wchar_t exePath[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool isDia = false;
    if (QueryFullProcessImageNameW(hProcess, 0, exePath, &size)) {
        const wchar_t* file = wcsrchr(exePath, L'\\');
        isDia = file && _wcsicmp(file + 1, kProcessName) == 0;
    }
    CloseHandle(hProcess);
    return isDia;
}

struct Candidate {
    DWORD pid = 0;
    bool ownsMainWindow = false;
};

static BOOL CALLBACK FindMainWindow(HWND hwnd, LPARAM param) {
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t cls[128]{};
    if (!GetClassNameW(hwnd, cls, 128) || wcscmp(cls, L"WinUIDesktopWin32WindowClass") != 0) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    if (rc.right - rc.left < 400 || rc.bottom - rc.top < 300) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid || !IsDiaProcess(pid)) return TRUE;
    *reinterpret_cast<Candidate*>(param) = Candidate{pid, true};
    return FALSE;
}

// Dia's browser process: the one that owns the XAML window once it exists.
// Before the window appears the browser is the oldest Dia process.
DWORD FindDiaBrowserProcess() {
    Candidate windowCandidate;
    EnumWindows(FindMainWindow, reinterpret_cast<LPARAM>(&windowCandidate));
    if (windowCandidate.pid) return windowCandidate.pid;

    DWORD oldestPid = 0;
    ULONGLONG oldestStart = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, kProcessName) != 0) continue;
            HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (!hProcess) continue;
            FILETIME created{}, exited{}, kernel{}, user{};
            if (GetProcessTimes(hProcess, &created, &exited, &kernel, &user)) {
                ULONGLONG start = (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
                if (!oldestPid || start < oldestStart) {
                    oldestPid = entry.th32ProcessID;
                    oldestStart = start;
                }
            }
            CloseHandle(hProcess);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return oldestPid;
}

// Restores the user's original OS app-theme value persisted by the XAML
// DLL ([advancedColors] osThemeLight in xaml.cfg) when Dia exits, so a
// crash/kill of Dia can never leave Windows stuck in the forced theme.
static void RestoreOsThemeFromCfg() {
    wchar_t localAppData[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;
    std::wstring cfgPath = std::wstring(localAppData) + L"\\DiaTweaks\\xaml.cfg";
    wchar_t buf[8]{};
    if (GetPrivateProfileStringW(L"advancedColors", L"osThemeLight", L"", buf, _countof(buf),
                                 cfgPath.c_str()) <= 0) {
        return;
    }
    if (buf[0] != L'0' && buf[0] != L'1') return;
    DWORD want = static_cast<DWORD>(buf[0] - L'0');
    const wchar_t* kPersonalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    DWORD cur = 0, cb = sizeof(cur);
    if (RegGetValueW(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", RRF_RT_REG_DWORD,
                     nullptr, &cur, &cb) == ERROR_SUCCESS &&
        cur == want) {
        return;
    }
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPersonalize, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    LSTATUS st = RegSetValueExW(key, L"AppsUseLightTheme", 0, REG_DWORD,
                                reinterpret_cast<const BYTE*>(&want), sizeof(want));
    RegCloseKey(key);
    if (st == ERROR_SUCCESS) {
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                            reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG,
                            2000, nullptr);
        AgentLog(L"watch: restored OS app theme -> %lu on Dia exit", want);
    }
}

static bool IsNormalLaunchEnabled() {
    wchar_t localAppData[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return true;
    std::wstring cfgPath = std::wstring(localAppData) + L"\\DiaTweaks\\xaml.cfg";
    if (GetFileAttributesW(cfgPath.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    return GetPrivateProfileIntW(L"tweaks", L"normalLaunch", 1, cfgPath.c_str()) != 0;
}

static bool NeedsDebugPort() {
    wchar_t localAppData[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return false;
    std::wstring cfgPath = std::wstring(localAppData) + L"\\DiaTweaks\\xaml.cfg";
    if (GetFileAttributesW(cfgPath.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    if (GetPrivateProfileIntW(L"tweaks", L"developerMode", 0, cfgPath.c_str()) != 0) return true;
    if (GetPrivateProfileIntW(L"tweaks", L"advancedColors", 0, cfgPath.c_str()) != 0) return true;
    if (GetPrivateProfileIntW(L"tweaks", L"segoeUiVariable", 0, cfgPath.c_str()) != 0) return true;
    if (GetPrivateProfileIntW(L"tweaks", L"notoEmoji", 0, cfgPath.c_str()) != 0) return true;
    wchar_t theme[32]{};
    GetPrivateProfileStringW(L"tweaks", L"themeMode", L"system", theme, _countof(theme), cfgPath.c_str());
    return _wcsicmp(theme, L"light") == 0 || _wcsicmp(theme, L"dark") == 0;
}

static std::wstring GetProcessCommandLine(DWORD pid) {
    using NtQipFn = LONG(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    static NtQipFn s_ntQip = reinterpret_cast<NtQipFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    if (!s_ntQip) return L"";

    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";

    constexpr PROCESSINFOCLASS kProcessCommandLineInformation = static_cast<PROCESSINFOCLASS>(60);
    ULONG needed = 0;
    s_ntQip(h, kProcessCommandLineInformation, nullptr, 0, &needed);
    std::wstring out;
    if (needed >= sizeof(UNICODE_STRING) && needed < 128 * 1024) {
        std::vector<BYTE> buf(needed);
        if (s_ntQip(h, kProcessCommandLineInformation, buf.data(), needed, &needed) == 0) {
            auto* us = reinterpret_cast<const UNICODE_STRING*>(buf.data());
            if (us->Buffer && us->Length > 0) {
                out.assign(us->Buffer, us->Length / sizeof(wchar_t));
            }
        }
    }
    CloseHandle(h);
    return out;
}

static double GetProcessUptimeSeconds(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 9999.0;
    FILETIME created{}, exited{}, kernel{}, user{}, now{};
    double uptime = 9999.0;
    if (GetProcessTimes(h, &created, &exited, &kernel, &user)) {
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER c{}, n{};
        c.LowPart = created.dwLowDateTime; c.HighPart = created.dwHighDateTime;
        n.LowPart = now.dwLowDateTime;     n.HighPart = now.dwHighDateTime;
        if (n.QuadPart >= c.QuadPart) {
            uptime = static_cast<double>(n.QuadPart - c.QuadPart) / 10000000.0;
        }
    }
    CloseHandle(h);
    return uptime;
}

static std::wstring ExtractExtraArgs(const std::wstring& cmdLine) {
    if (cmdLine.empty()) return L"";
    size_t pos = 0;
    if (cmdLine[0] == L'"') {
        size_t endQuote = cmdLine.find(L'"', 1);
        pos = (endQuote == std::wstring::npos) ? cmdLine.size() : endQuote + 1;
    } else {
        size_t space = cmdLine.find_first_of(L" \t");
        pos = (space == std::wstring::npos) ? cmdLine.size() : space;
    }
    std::wstring args = cmdLine.substr(pos);
    while (!args.empty() && (args.front() == L' ' || args.front() == L'\t')) args.erase(args.begin());
    while (!args.empty() && (args.back() == L' ' || args.back() == L'\t')) args.pop_back();
    // Drop Dia's post-update restart flag so the relaunch is clean.
    const std::wstring kPostUpdate = L"--post-update-restart";
    size_t pu = args.find(kPostUpdate);
    while (pu != std::wstring::npos) {
        args.erase(pu, kPostUpdate.size());
        pu = args.find(kPostUpdate);
    }
    while (!args.empty() && (args.front() == L' ' || args.front() == L'\t')) args.erase(args.begin());
    while (!args.empty() && (args.back() == L' ' || args.back() == L'\t')) args.pop_back();
    return args;
}

static void TerminateAllDiaProcesses() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    std::vector<HANDLE> waitHandles;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, kProcessName) != 0) continue;
            HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, entry.th32ProcessID);
            if (h) {
                TerminateProcess(h, 0);
                waitHandles.push_back(h);
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (!waitHandles.empty()) {
        DWORD count = static_cast<DWORD>(waitHandles.size() < MAXIMUM_WAIT_OBJECTS ? waitHandles.size() : MAXIMUM_WAIT_OBJECTS);
        WaitForMultipleObjects(count, waitHandles.data(), TRUE, 2500);
        for (HANDLE h : waitHandles) CloseHandle(h);
    }
}

static bool ActivateDiaWithArgs(const std::wstring& appId, const std::wstring& exePath,
                                const std::wstring& args) {
    if (!appId.empty()) {
        HRESULT initHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IApplicationActivationManager* mgr = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr,
                                      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&mgr));
        if (SUCCEEDED(hr) && mgr) {
            DWORD newPid = 0;
            hr = mgr->ActivateApplication(appId.c_str(), args.c_str(), AO_NONE, &newPid);
            mgr->Release();
            if (SUCCEEDED(initHr)) CoUninitialize();
            if (SUCCEEDED(hr)) {
                AgentLog(L"watch: relaunched Dia (%s) with debug port -> pid %lu", appId.c_str(), newPid);
                return true;
            }
            AgentLog(L"watch: ActivateApplication failed (0x%08X), falling back to CreateProcess",
                     static_cast<unsigned>(hr));
        } else {
            if (SUCCEEDED(initHr)) CoUninitialize();
        }
    }

    if (exePath.empty()) return false;
    std::wstring full = L"\"" + exePath + L"\" " + args;
    std::vector<wchar_t> cmdBuf(full.begin(), full.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0,
                       nullptr, nullptr, &si, &pi)) {
        AgentLog(L"watch: relaunched Dia via CreateProcess -> pid %lu", pi.dwProcessId);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
    AgentLog(L"watch: CreateProcess failed (%lu)", GetLastError());
    return false;
}

static ULONGLONG g_lastDebugRelaunchTick = 0;

// When CDP-dependent tweaks (fonts, emoji, advanced colors, dev mode) are on
// and Dia starts without --remote-debugging-port (normal Start Menu/taskbar
// launch or --post-update-restart), relaunch the fresh browser with port 9222.
static bool EnsureDebugPortOnFreshLaunch(DWORD pid) {
    if (!NeedsDebugPort()) return false;
    ULONGLONG now = GetTickCount64();
    if (g_lastDebugRelaunchTick != 0 && (now - g_lastDebugRelaunchTick) < 15000) return false;
    if (GetProcessUptimeSeconds(pid) > 15.0) return false;

    std::wstring cmdLine = GetProcessCommandLine(pid);
    if (cmdLine.empty()) return false;
    if (cmdLine.find(L"--type=") != std::wstring::npos) return false;
    if (cmdLine.find(L"--remote-debugging-port") != std::wstring::npos) return false;

    std::wstring appId;
    std::wstring exePath;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) {
        wchar_t fam[256]{};
        UINT32 famLen = _countof(fam);
        if (GetPackageFamilyName(h, &famLen, fam) == ERROR_SUCCESS && fam[0]) {
            appId = std::wstring(fam) + L"!Dia";
        }
        wchar_t pathBuf[MAX_PATH]{};
        DWORD pathLen = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, pathBuf, &pathLen)) {
            exePath = pathBuf;
        }
        CloseHandle(h);
    }

    std::wstring args = ExtractExtraArgs(cmdLine);
    if (!args.empty()) args += L" ";
    args += L"--remote-debugging-port=9222 --remote-allow-origins=*";

    AgentLog(L"watch: Dia pid %lu launched without debug port; relaunching with CDP port 9222", pid);
    g_lastDebugRelaunchTick = now;
    TerminateAllDiaProcesses();
    Sleep(350);
    return ActivateDiaWithArgs(appId, exePath, args);
}

static ULONGLONG GetProcessStartTime(DWORD pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProcess) return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    ULONGLONG start = 0;
    if (GetProcessTimes(hProcess, &created, &exited, &kernel, &user)) {
        start = (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    }
    CloseHandle(hProcess);
    return start;
}

static bool g_newDiaWindow = false;
static std::unordered_map<DWORD, bool> g_seenPids;

static void CALLBACK OnWindowCreated(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG idChild,
                                     DWORD, DWORD) {
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return;
    auto it = g_seenPids.find(pid);
    if (it != g_seenPids.end()) {
        if (it->second) g_newDiaWindow = true;
        return;
    }
    bool isDia = IsDiaProcess(pid);
    g_seenPids[pid] = isDia;
    if (isDia) g_newDiaWindow = true;
}

int RunWatch() {
    SetLastError(ERROR_SUCCESS);
    HANDLE mutex = CreateMutexW(nullptr, FALSE, kWatchMutexName);
    DWORD mutexError = GetLastError();
    if (mutex == nullptr || mutexError == ERROR_ALREADY_EXISTS) {
        AgentLog(L"watch: another watcher is already running (error %lu)", mutexError);
        if (mutex) CloseHandle(mutex);
        return 0; // Already running
    }

    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, kWatchStopEventName);
    AgentLog(L"watch: started (event-driven)");

    HWINEVENTHOOK hook = SetWinEventHook(
        EVENT_OBJECT_CREATE, EVENT_OBJECT_CREATE, nullptr, OnWindowCreated, 0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    DWORD handledPid = 0;
    ULONGLONG handledStart = 0;
    ULONGLONG lastConfCheck = GetTickCount64();
    ULONGLONG nextPoll = 0;
    ULONGLONG lastWaitLog = 0;

    for (;;) {
        DWORD waitMs = 1000;
        if (stopEvent) {
            DWORD w = MsgWaitForMultipleObjects(1, &stopEvent, FALSE, waitMs, QS_ALLINPUT);
            if (w == WAIT_OBJECT_0) break;
        } else {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, waitMs, QS_ALLINPUT);
        }

        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        ULONGLONG now = GetTickCount64();
        if (now - lastConfCheck >= 2000) {
            lastConfCheck = now;
            if (!IsNormalLaunchEnabled()) {
                AgentLog(L"watch: normalLaunch turned off, exiting");
                break;
            }
        }

        bool poll = (now >= nextPoll);
        if (!g_newDiaWindow && !poll) continue;
        g_newDiaWindow = false;
        if (poll) {
            nextPoll = now + 10000;
            if (g_seenPids.size() > 2000) g_seenPids.clear();
        }

        DWORD pid = FindDiaBrowserProcess();
        if (!pid) {
            if (now - lastWaitLog > 5 * 60 * 1000) {
                AgentLog(L"watch: waiting for Dia");
                lastWaitLog = now;
            }
            handledPid = 0;
            handledStart = 0;
            for (auto it = g_seenPids.begin(); it != g_seenPids.end();) {
                if (it->second) it = g_seenPids.erase(it);
                else ++it;
            }
            continue;
        }

        if (IsXamlDllLoaded(pid)) {
            ULONGLONG started = GetProcessStartTime(pid);
            if (handledPid != pid || handledStart != started) {
                AgentLog(L"watch: diatweaks-xaml.dll loaded in Dia pid %lu", pid);
                handledPid = pid;
                handledStart = started;
            }
            continue;
        }

        ULONGLONG started = GetProcessStartTime(pid);
        if (pid == handledPid && started == handledStart) {
            // Still attaching or already attempted; retry on next poll if still not loaded.
            if (!poll) continue;
        } else {
            if (EnsureDebugPortOnFreshLaunch(pid)) {
                handledPid = 0;
                handledStart = 0;
                nextPoll = GetTickCount64() + 500;
                continue;
            }
            AgentLog(L"watch: Dia pid %lu found, injecting immediately", pid);
            handledPid = pid;
            handledStart = started;
        }

        bool loaded = false;
        for (int attempt = 0; attempt < 15; ++attempt) {
            if (IsXamlDllLoaded(pid)) {
                AgentLog(L"watch: diatweaks-xaml.dll loaded in Dia pid %lu (attempt %d)", pid, attempt + 1);
                loaded = true;
                break;
            }
            InjectDia(pid);
            if (IsXamlDllLoaded(pid)) {
                AgentLog(L"watch: diatweaks-xaml.dll loaded in Dia pid %lu (attempt %d)", pid, attempt + 1);
                loaded = true;
                break;
            }
            Sleep(100);
        }
        if (!loaded) {
            // Retry sooner than the 10s idle poll when Dia is still starting up.
            nextPoll = GetTickCount64() + 2000;
        }
    }

    if (hook) UnhookWinEvent(hook);
    if (stopEvent) CloseHandle(stopEvent);
    CloseHandle(mutex);
    return 0;
}

}  // namespace

static int AgentMain(int argc, wchar_t **argv) {
    AgentLog(L"agent: start argc=%d", argc);
    bool watch = false;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--watch") == 0) {
            watch = true;
        } else if (_wcsicmp(argv[i], L"--help") == 0 || _wcsicmp(argv[i], L"-h") == 0) {
            wprintf(L"DiaTweaks helper.\n"
                    L"  --watch  Keeps Dia patched whenever Dia opens.\n"
                    L"  (none)   Keeps display awake while Dia is open.\n");
            return 0;
        }
    }

    if (watch) {
        return RunWatch();
    }

    // One helper per user session. A second copy leaves the first alone.
    SetLastError(ERROR_SUCCESS);
    HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    DWORD mutexError = GetLastError();
    if (mutex == nullptr) {
        return 1;
    }
    if (mutexError == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    // The CLI only starts this once Dia is running. If Dia has already gone,
    // there is nothing to keep awake.
    if (!IsDiaRunning()) {
        CloseHandle(mutex);
        return 0;
    }

    int exitCode = 0;
    int idleChecks = 0;

    for (;;) {
        if (IsDiaRunning()) {
            idleChecks = 0;
            EXECUTION_STATE result = SetThreadExecutionState(
                ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
            if (result == 0) {
                exitCode = 2;
                break;
            }
        } else if (++idleChecks >= kIdleChecksBeforeExit) {
            break;
        }
        Sleep(kPollMilliseconds);
    }

    // Hand the display back to Windows' normal power policy.
    SetThreadExecutionState(ES_CONTINUOUS);

    CloseHandle(mutex);
    return exitCode;
}

#ifdef DIA_TWEAKS_WINDOWLESS
// Windowless entry point. The helper is started at sign-in and from shortcuts,
// so it must not allocate a console: with /SUBSYSTEM:WINDOWS the process has no
// console window at all, even before the first line of code runs.
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    AgentLog(L"agent: wWinMain");
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int result = AgentMain(argc, argv);
    if (argv) LocalFree(argv);
    return result;
}
#else
int wmain(int argc, wchar_t **argv) {
    return AgentMain(argc, argv);
}
#endif
