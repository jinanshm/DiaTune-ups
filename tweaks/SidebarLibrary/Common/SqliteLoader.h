#pragma once
#include <cstdint>
#include <string>

struct sqlite3;
struct sqlite3_stmt;

namespace SL {

constexpr int kSqliteOk = 0;
constexpr int kSqliteRow = 100;
constexpr int kSqliteDone = 101;
constexpr int kSqliteOpenReadOnly = 0x00000001;
constexpr int kSqliteOpenNoMutex = 0x00008000;

struct SqliteApi {
    bool loaded = false;
    int (*open_v2)(const char* filename, sqlite3** ppDb, int flags, const char* zVfs) = nullptr;
    int (*close)(sqlite3* db) = nullptr;
    int (*prepare_v2)(sqlite3* db, const char* zSql, int nByte, sqlite3_stmt** ppStmt, const char** pzTail) = nullptr;
    int (*step)(sqlite3_stmt* stmt) = nullptr;
    int (*finalize)(sqlite3_stmt* stmt) = nullptr;
    int (*bind_text)(sqlite3_stmt* stmt, int idx, const char* val, int nByte, void (*dtor)(void*)) = nullptr;
    const unsigned char* (*column_text)(sqlite3_stmt* stmt, int col) = nullptr;
    const void* (*column_blob)(sqlite3_stmt* stmt, int col) = nullptr;
    int (*column_bytes)(sqlite3_stmt* stmt, int col) = nullptr;
    int64_t (*column_int64)(sqlite3_stmt* stmt, int col) = nullptr;
    int (*column_int)(sqlite3_stmt* stmt, int col) = nullptr;
};

const SqliteApi& GetSqlite();

inline void SqliteTransient(void*) {}

} // namespace SL
