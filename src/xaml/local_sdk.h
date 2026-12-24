#pragma once
// local_sdk.h - C ABI for DiaTweaks Windows local tweak plugins.
//
// A local tweak is a Windows DLL (compiled from .cpp/.h or dropped in as .dll)
// placed under %LOCALAPPDATA%\DiaTweaks\local\. It exports:
//   int  DiaTweak_GetAbiVersion(void);
//   bool DiaTweak_Init(const DiaTweakHost* host, const DiaTweakDef** outDefs, int* outCount);
// and optionally:
//   void DiaTweak_Tick(void);
//   void DiaTweak_Apply(const char* key, bool on, const wchar_t* value);
//   void DiaTweak_ElementAdded(const wchar_t* name);
//   void DiaTweak_Shutdown(void);

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>

#define DIATWEAK_ABI_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct DiaTweakChoice {
    const char* value;
    const char* label;
} DiaTweakChoice;

typedef struct DiaTweakDef {
    const char* key;
    const char* title;
    const char* detail;
    const char* section;        // NULL or "" -> "Local"
    const char* icon;           // UTF-8 Segoe Fluent Icon glyph (optional)
    bool defaultOn;
    int order;
    const char* requiresKey;    // optional
    const char* disabledByKey;  // optional
    const DiaTweakChoice* choices;
    int choiceCount;
} DiaTweakDef;

typedef struct DiaTweakNodeRef {
    uint64_t handle;
    const wchar_t* type;
    const wchar_t* name;
} DiaTweakNodeRef;

typedef void (*DiaTweakNodeCallback)(const DiaTweakNodeRef* node, void* userData);

typedef struct DiaTweakHost {
    int abiVersion;
    void (*log)(const char* fmt, ...);
    const wchar_t* (*stateDir)(void);
    const wchar_t* (*localDir)(void);
    bool (*tweakOn)(const char* key);
    int (*tweakValue)(const char* key, wchar_t* buf, int bufChars);
    void (*setTweak)(const char* key, bool on, const wchar_t* value);
    void (*forEachNode)(DiaTweakNodeCallback cb, void* userData);
    int (*findNodes)(const wchar_t* name, uint64_t* outHandles, int maxHandles);
    uint64_t (*parentNode)(uint64_t handle);
    int (*nodeName)(uint64_t handle, wchar_t* buf, int bufChars);
    int (*nodeType)(uint64_t handle, wchar_t* buf, int bufChars);
    void* (*nodeObject)(uint64_t handle);  // AddRef'd IInspectable*
    void (*openInNewTab)(const wchar_t* text);
    HWND (*mainHwnd)(void);
    bool (*isSafeMode)(void);
} DiaTweakHost;

typedef int (*PFN_DiaTweak_GetAbiVersion)(void);
typedef bool (*PFN_DiaTweak_Init)(const DiaTweakHost* host, const DiaTweakDef** outDefs, int* outCount);
typedef void (*PFN_DiaTweak_Tick)(void);
typedef void (*PFN_DiaTweak_Apply)(const char* key, bool on, const wchar_t* value);
typedef void (*PFN_DiaTweak_ElementAdded)(const wchar_t* name);
typedef void (*PFN_DiaTweak_Shutdown)(void);

#ifdef __cplusplus
}
#endif
