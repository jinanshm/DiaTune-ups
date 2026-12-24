#include "SqliteLoader.h"

#define NOMINMAX
#include <windows.h>

namespace SL {

const SqliteApi& GetSqlite() {
    static SqliteApi s_api;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        HMODULE mod = LoadLibraryW(L"winsqlite3.dll");
        if (mod) {
            s_api.open_v2 = reinterpret_cast<decltype(s_api.open_v2)>(GetProcAddress(mod, "sqlite3_open_v2"));
            s_api.close = reinterpret_cast<decltype(s_api.close)>(GetProcAddress(mod, "sqlite3_close"));
            s_api.prepare_v2 = reinterpret_cast<decltype(s_api.prepare_v2)>(GetProcAddress(mod, "sqlite3_prepare_v2"));
            s_api.step = reinterpret_cast<decltype(s_api.step)>(GetProcAddress(mod, "sqlite3_step"));
            s_api.finalize = reinterpret_cast<decltype(s_api.finalize)>(GetProcAddress(mod, "sqlite3_finalize"));
            s_api.bind_text = reinterpret_cast<decltype(s_api.bind_text)>(GetProcAddress(mod, "sqlite3_bind_text"));
            s_api.column_text = reinterpret_cast<decltype(s_api.column_text)>(GetProcAddress(mod, "sqlite3_column_text"));
            s_api.column_blob = reinterpret_cast<decltype(s_api.column_blob)>(GetProcAddress(mod, "sqlite3_column_blob"));
            s_api.column_bytes = reinterpret_cast<decltype(s_api.column_bytes)>(GetProcAddress(mod, "sqlite3_column_bytes"));
            s_api.column_int64 = reinterpret_cast<decltype(s_api.column_int64)>(GetProcAddress(mod, "sqlite3_column_int64"));
            s_api.column_int = reinterpret_cast<decltype(s_api.column_int)>(GetProcAddress(mod, "sqlite3_column_int"));
            s_api.loaded = s_api.open_v2 && s_api.close && s_api.prepare_v2 &&
                           s_api.step && s_api.finalize && s_api.bind_text &&
                           s_api.column_text && s_api.column_blob && s_api.column_bytes &&
                           s_api.column_int64 && s_api.column_int;
        }
    }
    return s_api;
}

} // namespace SL
