/*
 * gt5p_garage_repair.cpp -- Scan and repair glitched GT5 t_garage rows in GT5.0.
 */

#include "gt5p_garage_repair.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr size_t kChunkMax = 2u * 1024u * 1024u;
constexpr int kSqliteOk = 0;
constexpr int kSqliteRow = 100;
constexpr int kSqliteDone = 101;
constexpr int kSqliteOpenReadOnly = 0x00000001;
constexpr int kSqliteOpenReadWrite = 0x00000002;

struct sqlite3;
struct sqlite3_stmt;

struct SqliteApi {
    HMODULE mod = nullptr;
    int (*open_v2)(const char*, sqlite3**, int, const char*) = nullptr;
    int (*close)(sqlite3*) = nullptr;
    int (*exec)(sqlite3*, const char*, int (*)(void*, int, char**, char**), void*, char**) = nullptr;
    int (*prepare_v2)(sqlite3*, const char*, int, sqlite3_stmt**, const char**) = nullptr;
    int (*step)(sqlite3_stmt*) = nullptr;
    int (*column_int)(sqlite3_stmt*, int) = nullptr;
    const unsigned char* (*column_text)(sqlite3_stmt*, int) = nullptr;
    int (*finalize)(sqlite3_stmt*) = nullptr;
    int (*changes)(sqlite3*) = nullptr;
    const char* (*errmsg)(sqlite3*) = nullptr;
    void (*free_fn)(void*) = nullptr;

    bool load(std::string& err) {
        if (mod) return true;
        mod = LoadLibraryW(L"winsqlite3.dll");
        if (!mod) {
            err = "winsqlite3.dll could not be loaded (Windows 10/11 built-in SQLite required).";
            return false;
        }
        auto sym = [&](auto& fn, const char* name) -> bool {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(mod, name));
            if (!fn) {
                err = std::string("winsqlite3.dll is missing ") + name;
                return false;
            }
            return true;
        };
        if (!sym(open_v2, "sqlite3_open_v2") ||
            !sym(close, "sqlite3_close") ||
            !sym(exec, "sqlite3_exec") ||
            !sym(prepare_v2, "sqlite3_prepare_v2") ||
            !sym(step, "sqlite3_step") ||
            !sym(column_int, "sqlite3_column_int") ||
            !sym(column_text, "sqlite3_column_text") ||
            !sym(finalize, "sqlite3_finalize") ||
            !sym(changes, "sqlite3_changes") ||
            !sym(errmsg, "sqlite3_errmsg") ||
            !sym(free_fn, "sqlite3_free")) {
            FreeLibrary(mod);
            mod = nullptr;
            return false;
        }
        return true;
    }
};

SqliteApi& sqlite_api() {
    static SqliteApi api;
    return api;
}

uint32_t read_be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void write_be32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t((v >> 24) & 0xFFu);
    p[1] = uint8_t((v >> 16) & 0xFFu);
    p[2] = uint8_t((v >> 8) & 0xFFu);
    p[3] = uint8_t(v & 0xFFu);
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? (size_t)n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], n, nullptr, nullptr);
    return out;
}

bool read_file_bytes(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 128LL * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    const size_t base = out.size();
    out.resize(base + (size_t)sz.QuadPart);
    size_t got = 0;
    while (got < (size_t)sz.QuadPart) {
        DWORD want = (DWORD)std::min<size_t>((size_t)sz.QuadPart - got, 1u << 20);
        DWORD rd = 0;
        if (!ReadFile(h, out.data() + base + got, want, &rd, nullptr) || rd == 0) {
            CloseHandle(h);
            return false;
        }
        got += rd;
    }
    CloseHandle(h);
    return true;
}

/* The first half of write_file_atomic(): everything is in <path>.tmp, or nothing is. */
bool write_file_tmp(const std::wstring& path, const uint8_t* data, size_t len) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t written = 0;
    while (written < len) {
        DWORD chunk = (DWORD)std::min<size_t>(len - written, 1u << 20);
        DWORD wr = 0;
        if (!WriteFile(h, data + written, chunk, &wr, nullptr) || wr != chunk) {
            CloseHandle(h);
            DeleteFileW(tmp.c_str());
            return false;
        }
        written += wr;
    }
    const BOOL kept = FlushFileBuffers(h);
    CloseHandle(h);
    if (!kept) DeleteFileW(tmp.c_str());
    return kept != 0;
}

/* The second half: <path>.tmp becomes the file. */
bool commit_file_tmp(const std::wstring& path) {
    std::wstring tmp = path + L".tmp";
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool write_file_atomic(const std::wstring& path, const uint8_t* data, size_t len) {
    return write_file_tmp(path, data, len) && commit_file_tmp(path);
}

struct ParsedSave {
    std::vector<uint8_t> raw;
    uint32_t cnt = 0;
    uint32_t hash = 0;
    uint32_t sz1 = 0;
    uint32_t sz2 = 0;
    uint32_t db_len = 0;
    size_t db_off = 0;
    uint8_t tail = 0;
    int part_count = 0;
};

bool load_and_parse_save(const std::wstring& save_dir, ParsedSave& ps, bool& found_save, std::string& err) {
    found_save = false;
    std::wstring p0 = save_dir + L"\\GT5.0";
    if (GetFileAttributesW(p0.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "No GT5.0 save file found.";
        return false;
    }
    found_save = true;
    ps.raw.clear();
    ps.part_count = 0;
    for (int i = 0; i < 64; ++i) {
        std::wstring pi = save_dir + L"\\GT5." + std::to_wstring(i);
        if (GetFileAttributesW(pi.c_str()) == INVALID_FILE_ATTRIBUTES) break;
        if (!read_file_bytes(pi, ps.raw)) {
            err = "Could not read GT5." + std::to_string(i);
            return false;
        }
        ps.part_count++;
    }
    if (ps.raw.size() < 32 + 11 + 16) {
        err = "GT5.0 is too small to contain a garage database.";
        return false;
    }
    ps.cnt = read_be32(ps.raw.data() + 0);
    ps.hash = read_be32(ps.raw.data() + 4);
    ps.sz1 = read_be32(ps.raw.data() + 8);
    ps.sz2 = read_be32(ps.raw.data() + 12);
    if (uint64_t(32) + uint64_t(ps.sz1) + uint64_t(ps.sz2) != ps.raw.size()) {
        err = "GT5.0 header size mismatch (save may be encrypted or truncated).";
        return false;
    }
    const size_t c2_off = 32u + (size_t)ps.sz1;
    if (ps.sz2 < 11u + 16u) {
        err = "GT5.0 garage chunk is too small.";
        return false;
    }
    const uint8_t tag1 = ps.raw[c2_off + 0];
    const uint32_t l1 = read_be32(ps.raw.data() + c2_off + 1);
    const uint8_t tag2 = ps.raw[c2_off + 5];
    const uint32_t l2 = read_be32(ps.raw.data() + c2_off + 6);
    if (tag1 != 0x0Eu || tag2 != 0x06u || l1 != l2 + 10u || ps.sz2 != l2 + 11u) {
        err = "GT5.0 garage chunk framing mismatch.";
        return false;
    }
    ps.db_off = c2_off + 10u;
    ps.db_len = l2;
    ps.tail = ps.raw[ps.db_off + ps.db_len];
    static const char kMagic[16] = "SQLite format 3";
    if (ps.db_len < 16u || memcmp(ps.raw.data() + ps.db_off, kMagic, 16) != 0) {
        err = "GT5.0 garage chunk is not a plaintext SQLite 3 database.";
        return false;
    }
    return true;
}

struct TempDbGuard {
    std::wstring path;
    ~TempDbGuard() {
        if (!path.empty()) {
            DeleteFileW(path.c_str());
            DeleteFileW((path + L"-journal").c_str());
            DeleteFileW((path + L"-wal").c_str());
            DeleteFileW((path + L"-shm").c_str());
        }
    }
};

bool write_temp_db(const uint8_t* data, size_t len, TempDbGuard& guard, std::string& err) {
    wchar_t dir[MAX_PATH] = {};
    wchar_t tmp[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"gt5", 0, tmp)) {
        err = "Could not create temporary file for SQLite check.";
        return false;
    }
    guard.path = tmp;
    if (!write_file_atomic(guard.path, data, len)) {
        err = "Could not write temporary SQLite database.";
        return false;
    }
    return true;
}

bool check_integrity(SqliteApi& api, sqlite3* db, std::string& err) {
    sqlite3_stmt* st = nullptr;
    if (api.prepare_v2(db, "PRAGMA integrity_check;", -1, &st, nullptr) != kSqliteOk) {
        err = std::string("PRAGMA integrity_check failed: ") + api.errmsg(db);
        return false;
    }
    bool ok = false;
    if (api.step(st) == kSqliteRow) {
        const unsigned char* txt = api.column_text(st, 0);
        ok = txt && strcmp(reinterpret_cast<const char*>(txt), "ok") == 0;
    }
    api.finalize(st);
    if (!ok) err = "Embedded garage SQLite database failed integrity_check.";
    return ok;
}

bool get_garage_columns(SqliteApi& api, sqlite3* db, std::set<std::string>& cols, std::string& err) {
    sqlite3_stmt* st = nullptr;
    if (api.prepare_v2(db, "PRAGMA table_info(t_garage);", -1, &st, nullptr) != kSqliteOk) {
        err = std::string("Could not inspect t_garage: ") + api.errmsg(db);
        return false;
    }
    while (api.step(st) == kSqliteRow) {
        const unsigned char* name = api.column_text(st, 1);
        if (name) cols.insert(reinterpret_cast<const char*>(name));
    }
    api.finalize(st);
    if (cols.empty()) {
        err = "t_garage table was not found in the save database.";
        return false;
    }
    return true;
}

bool has_v2_columns(const std::set<std::string>& cols) {
    static const char* kV2[] = {
        "riding_order", "slot_id", "carparameterB", "carparameterC",
        "cp_commentA", "cp_commentB", "cp_commentC", "invalid", "length", "car_category"
    };
    for (const char* c : kV2)
        if (cols.find(c) == cols.end()) return false;
    return true;
}

const char* kRepairableWhere =
    "carparameter IS NOT NULL AND length(carparameter) > 0 AND ("
    "slot_id IS NULL OR invalid IS NULL OR "
    "carparameterB IS NULL OR carparameterC IS NULL OR "
    "riding_order IS NULL OR "
    "cp_commentA IS NULL OR cp_commentB IS NULL OR cp_commentC IS NULL OR "
    "length IS NULL OR car_category IS NULL)";

const char* kUnrecoverableWhere =
    "carparameter IS NULL OR length(carparameter) = 0";

bool create_backup(const std::wstring& save_dir, int part_count, std::wstring& backup_dir, std::string& err) {
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    wchar_t stamp[64];
    swprintf(stamp, 64, L".pre-repair-%04u%02u%02u-%02u%02u%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    backup_dir = save_dir + stamp;
    if (!CreateDirectoryW(backup_dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        err = "Could not create save backup folder.";
        return false;
    }
    for (int i = 0; i < part_count; ++i) {
        std::wstring name = L"\\GT5." + std::to_wstring(i);
        if (!CopyFileW((save_dir + name).c_str(), (backup_dir + name).c_str(), FALSE)) {
            err = "Could not copy GT5." + std::to_string(i) + " to backup folder.";
            return false;
        }
    }
    return true;
}

void delete_cached_hdd1_dbs(const std::wstring& hdd1_dir) {
    if (hdd1_dir.empty()) return;
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((hdd1_dir + L"\\game*.db").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            DeleteFileW((hdd1_dir + L"\\" + fd.cFileName).c_str());
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

} /* namespace */

Gt5pGarageScanResult gt5p_garage_scan(const std::wstring& save_dir) {
    Gt5pGarageScanResult res;
    auto& api = sqlite_api();
    if (!api.load(res.error)) return res;

    ParsedSave ps;
    if (!load_and_parse_save(save_dir, ps, res.found_save, res.error)) return res;

    TempDbGuard tmp;
    if (!write_temp_db(ps.raw.data() + ps.db_off, ps.db_len, tmp, res.error)) return res;

    sqlite3* db = nullptr;
    if (api.open_v2(wide_to_utf8(tmp.path).c_str(), &db, kSqliteOpenReadOnly, nullptr) != kSqliteOk) {
        res.error = db ? api.errmsg(db) : "sqlite3_open_v2 failed.";
        if (db) api.close(db);
        return res;
    }

    if (!check_integrity(api, db, res.error)) {
        api.close(db);
        return res;
    }

    std::set<std::string> cols;
    if (!get_garage_columns(api, db, cols, res.error)) {
        api.close(db);
        return res;
    }

    /* Total car count */
    {
        sqlite3_stmt* st = nullptr;
        if (api.prepare_v2(db, "SELECT count(*) FROM t_garage;", -1, &st, nullptr) == kSqliteOk) {
            if (api.step(st) == kSqliteRow) res.total_cars = api.column_int(st, 0);
            api.finalize(st);
        }
    }

    const bool has_name_en = cols.find("name_EN") != cols.end();
    const char* name_col = has_name_en ? "COALESCE(name_EN, '')" : "''";

    /* 1. Repairable rows (GT5 2.00+ NULL columns with intact carparameter) */
    if (has_v2_columns(cols)) {
        std::string sql = std::string("SELECT garage_id, ") + name_col +
                          " FROM t_garage WHERE " + kRepairableWhere + " ORDER BY garage_id;";
        sqlite3_stmt* st = nullptr;
        if (api.prepare_v2(db, sql.c_str(), -1, &st, nullptr) != kSqliteOk) {
            res.error = std::string("Scan query failed: ") + api.errmsg(db);
            api.close(db);
            return res;
        }
        while (api.step(st) == kSqliteRow) {
            Gt5pGlitchedCar c;
            c.garage_id = api.column_int(st, 0);
            const unsigned char* nm = api.column_text(st, 1);
            c.name = nm ? reinterpret_cast<const char*>(nm) : "";
            c.repairable = true;
            res.cars.push_back(std::move(c));
            res.repairable_count++;
        }
        api.finalize(st);
    }

    /* 2. Unrecoverable rows (missing/empty carparameter blob) */
    {
        std::string sql = std::string("SELECT garage_id, ") + name_col +
                          " FROM t_garage WHERE " + kUnrecoverableWhere + " ORDER BY garage_id;";
        sqlite3_stmt* st = nullptr;
        if (api.prepare_v2(db, sql.c_str(), -1, &st, nullptr) != kSqliteOk) {
            res.error = std::string("Unrecoverable scan query failed: ") + api.errmsg(db);
            api.close(db);
            return res;
        }
        while (api.step(st) == kSqliteRow) {
            Gt5pGlitchedCar c;
            c.garage_id = api.column_int(st, 0);
            const unsigned char* nm = api.column_text(st, 1);
            c.name = nm ? reinterpret_cast<const char*>(nm) : "";
            c.repairable = false;
            res.cars.push_back(std::move(c));
            res.unrecoverable_count++;
        }
        api.finalize(st);
    }

    api.close(db);
    res.ok = true;
    return res;
}

Gt5pGarageRepairResult gt5p_garage_repair(const std::wstring& save_dir,
                                          const std::wstring& hdd1_dir) {
    Gt5pGarageRepairResult res;
    auto& api = sqlite_api();
    if (!api.load(res.error)) return res;

    ParsedSave ps;
    bool found_save = false;
    if (!load_and_parse_save(save_dir, ps, found_save, res.error)) return res;

    TempDbGuard tmp;
    if (!write_temp_db(ps.raw.data() + ps.db_off, ps.db_len, tmp, res.error)) return res;

    sqlite3* db = nullptr;
    if (api.open_v2(wide_to_utf8(tmp.path).c_str(), &db, kSqliteOpenReadWrite, nullptr) != kSqliteOk) {
        res.error = db ? api.errmsg(db) : "sqlite3_open_v2 failed.";
        if (db) api.close(db);
        return res;
    }

    if (!check_integrity(api, db, res.error)) {
        api.close(db);
        return res;
    }

    std::set<std::string> cols;
    if (!get_garage_columns(api, db, cols, res.error)) {
        api.close(db);
        return res;
    }

    char* errmsg = nullptr;
    if (api.exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, &errmsg) != kSqliteOk) {
        res.error = errmsg ? errmsg : "BEGIN IMMEDIATE failed.";
        if (errmsg) api.free_fn(errmsg);
        api.close(db);
        return res;
    }

    if (has_v2_columns(cols)) {
        std::string sql =
            std::string("UPDATE t_garage SET ") +
            "riding_order  = COALESCE(riding_order, 0), "
            "slot_id       = COALESCE(slot_id, 0), "
            "carparameterB = COALESCE(carparameterB, carparameter), "
            "carparameterC = COALESCE(carparameterC, carparameter), "
            "cp_commentA   = COALESCE(cp_commentA, ''), "
            "cp_commentB   = COALESCE(cp_commentB, ''), "
            "cp_commentC   = COALESCE(cp_commentC, ''), "
            "invalid       = COALESCE(invalid, 0), "
            "length        = COALESCE(length, 0), "
            "car_category  = COALESCE(car_category, 0) "
            "WHERE " + kRepairableWhere + ";";
        if (api.exec(db, sql.c_str(), nullptr, nullptr, &errmsg) != kSqliteOk) {
            res.error = errmsg ? errmsg : "UPDATE t_garage failed.";
            if (errmsg) api.free_fn(errmsg);
            api.exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
            api.close(db);
            return res;
        }
        res.repaired_count = api.changes(db);
    }

    {
        std::string sql = std::string("DELETE FROM t_garage WHERE ") + kUnrecoverableWhere + ";";
        if (api.exec(db, sql.c_str(), nullptr, nullptr, &errmsg) != kSqliteOk) {
            res.error = errmsg ? errmsg : "DELETE FROM t_garage failed.";
            if (errmsg) api.free_fn(errmsg);
            api.exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
            api.close(db);
            return res;
        }
        res.removed_count = api.changes(db);
    }

    if (api.exec(db, "COMMIT;", nullptr, nullptr, &errmsg) != kSqliteOk) {
        res.error = errmsg ? errmsg : "COMMIT failed.";
        if (errmsg) api.free_fn(errmsg);
        api.close(db);
        return res;
    }

    if (!check_integrity(api, db, res.error)) {
        api.close(db);
        return res;
    }

    api.close(db);

    if (res.repaired_count == 0 && res.removed_count == 0) {
        res.ok = true;
        return res;
    }

    std::vector<uint8_t> new_db;
    if (!read_file_bytes(tmp.path, new_db) || new_db.size() < 16) {
        res.error = "Could not read back repaired SQLite database.";
        return res;
    }
    if (new_db.size() > 0x7FFFFFF0u) {
        res.error = "Repaired SQLite database is unexpectedly large.";
        return res;
    }

    /* Always back up before touching the live save files. */
    if (!create_backup(save_dir, ps.part_count, res.backup_dir, res.error)) {
        return res;
    }

    const uint32_t new_l2 = (uint32_t)new_db.size();
    const uint32_t new_l1 = new_l2 + 10u;
    const uint32_t new_sz2 = new_l2 + 11u;

    std::vector<uint8_t> out;
    out.reserve(32u + (size_t)ps.sz1 + (size_t)new_sz2);
    out.insert(out.end(), ps.raw.begin(), ps.raw.begin() + 32u + (size_t)ps.sz1);
    write_be32(out.data() + 12, new_sz2);

    uint8_t frame[10];
    frame[0] = 0x0Eu;
    write_be32(frame + 1, new_l1);
    frame[5] = 0x06u;
    write_be32(frame + 6, new_l2);
    out.insert(out.end(), frame, frame + 10);
    out.insert(out.end(), new_db.begin(), new_db.end());
    out.push_back(ps.tail);

    const int n_parts = (int)((out.size() + kChunkMax - 1) / kChunkMax);
    /* Every part is on the disk before the first one is replaced: a full disk leaves the save as it was. */
    auto part = [&](int i) { return save_dir + L"\\GT5." + std::to_wstring(i); };
    for (int i = 0; i < n_parts; ++i) {
        const size_t off = (size_t)i * kChunkMax;
        const size_t len = std::min<size_t>(kChunkMax, out.size() - off);
        if (!write_file_tmp(part(i), out.data() + off, len)) {
            for (int k = 0; k < i; ++k) DeleteFileW((part(k) + L".tmp").c_str());
            res.error = "Failed writing repaired GT5." + std::to_string(i) + " (the save was not changed).";
            return res;
        }
    }
    for (int i = 0; i < n_parts; ++i) {
        if (!commit_file_tmp(part(i))) {
            for (int k = i + 1; k < n_parts; ++k) DeleteFileW((part(k) + L".tmp").c_str());
            res.error = "Failed writing repaired GT5." + std::to_string(i) +
                        " (original save is preserved in backup folder).";
            return res;
        }
    }
    for (int j = n_parts; j < ps.part_count; ++j) {
        DeleteFileW((save_dir + L"\\GT5." + std::to_wstring(j)).c_str());
    }

    delete_cached_hdd1_dbs(hdd1_dir);
    res.ok = true;
    return res;
}
