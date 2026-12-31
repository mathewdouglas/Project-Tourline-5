// Unpacks a ZIP without Windows' tar.exe, which Wine and old Windows 10 do not have (#143).
//
// Files that are stored or deflated, ZIP64 too; every file's length and CRC are checked. A ZIP is untrusted: a name
// that leads out of the folder, a link, an encrypted file or a number that does not fit the file is refused, and
// nothing in it is run. Files are read and written through mappings, so a large one does not need its size in memory.
// PT5_UNZIP=0: only tar.exe, as before 0.9.0; 1: always this. Test: scripts/test/unzip.py.
#pragma once
#include "../src/gt5p_inflate.h"
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace unzip {
namespace fs = std::filesystem;

struct Map {   // a whole file in memory, to read or (with a size) to write
    HANDLE file = INVALID_HANDLE_VALUE, map = nullptr; unsigned char* p = nullptr; uint64_t n = 0;
    ~Map() { if (p) UnmapViewOfFile(p); if (map) CloseHandle(map); if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
    Map() = default; Map(const Map&) = delete; Map& operator=(const Map&) = delete;
    bool read(const fs::path& path) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        LARGE_INTEGER s{};
        if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &s) || !s.QuadPart) return false;
        n = static_cast<uint64_t>(s.QuadPart);
        map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        return map && (p = static_cast<unsigned char*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0)));
    }
    bool write(const fs::path& path, uint64_t size) {
        file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        n = size;
        if (!size) return true;
        map = CreateFileMappingW(file, nullptr, PAGE_READWRITE, static_cast<DWORD>(size >> 32), static_cast<DWORD>(size), nullptr);
        return map && (p = static_cast<unsigned char*>(MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0)));
    }
};

struct Entry { std::wstring name; bool folder = false; uint16_t method = 0; uint32_t crc = 0; uint64_t packed = 0, size = 0, at = 0; };

inline uint32_t le(const unsigned char* p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
inline uint64_t le64(const unsigned char* p) { return le(p, 4) | static_cast<uint64_t>(le(p + 4, 4)) << 32; }
inline uint32_t crc32(uint32_t crc, const unsigned char* p, uint64_t n) {
    static const auto table = [] {
        std::vector<uint32_t> t(256);
        for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
        return t;
    }();
    const uint32_t* const t = table.data();
    for (crc = ~crc; n--; ++p) crc = t[(crc ^ *p) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// "a/b.txt" -> a path below the folder; empty for one that could lead elsewhere or that Windows reads as something else.
inline std::wstring clean(std::wstring s, bool& folder) {
    for (auto& c : s) if (c == L'/') c = L'\\';
    folder = !s.empty() && s.back() == L'\\';
    while (!s.empty() && s.back() == L'\\') s.pop_back();
    while (s.rfind(L".\\", 0) == 0) s.erase(0, 2);
    if (s.empty() || s == L"." || s.size() > 2000) { folder = folder || s == L"."; return s == L"." ? s : std::wstring(); }
    for (size_t a = 0; a <= s.size();) {
        const size_t b = std::min(s.find(L'\\', a), s.size());
        const std::wstring part = s.substr(a, b - a);
        if (part.empty() || part.back() == L'.' || part.back() == L' ') return {};      // also "." and ".."
        for (const wchar_t c : part) if (c < 32 || wcschr(L"<>:\"|?*", c)) return {};
        std::wstring stem = part.substr(0, part.find(L'.'));
        for (auto& c : stem) c = static_cast<wchar_t>(towupper(c));
        while (!stem.empty() && stem.back() == L' ') stem.pop_back();
        if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" || stem == L"CONIN$" || stem == L"CONOUT$" ||
            (stem.size() == 4 && (stem.rfind(L"COM", 0) == 0 || stem.rfind(L"LPT", 0) == 0) && iswdigit(stem[3]))) return {};
        a = b + 1;
    }
    return s;
}

inline const wchar_t* const damaged = L"The ZIP is damaged or incomplete. Download it again.";

// The files in a ZIP. Returns why it cannot be read; empty: it can.
inline std::wstring list(const Map& z, std::vector<Entry>& out) {
    if (z.n < 22 || (le(z.p, 4) != 0x04034b50 && le(z.p, 4) != 0x06054b50)) return L"This file is not a ZIP.";
    uint64_t end = z.n - 22;                                  // the end record, behind it a comment of up to 64 KB
    const uint64_t stop = end > 0xFFFF ? end - 0xFFFF : 0;
    while (le(z.p + end, 4) != 0x06054b50 || end + 22 + le(z.p + end + 20, 2) > z.n) if (end-- == stop) return damaged;
    uint64_t count = le(z.p + end + 10, 2), size = le(z.p + end + 12, 4), at = le(z.p + end + 16, 4);
    if (le(z.p + end + 4, 2) && le(z.p + end + 4, 2) != 0xFFFF) return L"The ZIP has more than one part. Pack it as one file.";
    if ((count == 0xFFFF || size == 0xFFFFFFFF || at == 0xFFFFFFFF) && end >= 20 && le(z.p + end - 20, 4) == 0x07064b50) {
        const uint64_t e64 = le64(z.p + end - 12);
        if (z.n < 56 || e64 > z.n - 56 || le(z.p + e64, 4) != 0x06064b50) return damaged;
        count = le64(z.p + e64 + 32); size = le64(z.p + e64 + 40); at = le64(z.p + e64 + 48);
    }
    if (at > z.n || size > z.n - at || count > size / 46) return damaged;
    const unsigned char* p = z.p + at; const unsigned char* const last = p + size;
    out.reserve(static_cast<size_t>(count));
    for (uint64_t i = 0; i < count; ++i) {
        if (last - p < 46 || le(p, 4) != 0x02014b50) return damaged;
        const uint32_t flags = le(p + 8, 2), names = le(p + 28, 2), extra = le(p + 30, 2), comment = le(p + 32, 2);
        if (static_cast<uint64_t>(last - p) < 46ull + names + extra + comment || !names) return damaged;
        Entry e;
        e.method = static_cast<uint16_t>(le(p + 10, 2)); e.crc = le(p + 16, 4);
        e.packed = le(p + 20, 4); e.size = le(p + 24, 4);
        uint64_t head = le(p + 42, 4);
        const char* const raw = reinterpret_cast<const char*>(p + 46);
        const UINT page = flags & 0x800 ? CP_UTF8 : 437;      // Wine without that page: Windows' own
        for (const UINT cp : {page, static_cast<UINT>(CP_OEMCP)}) {
            const int n = MultiByteToWideChar(cp, 0, raw, static_cast<int>(names), nullptr, 0);
            if (n <= 0) continue;
            e.name.resize(static_cast<size_t>(n));
            MultiByteToWideChar(cp, 0, raw, static_cast<int>(names), e.name.data(), n);
            break;
        }
        const std::wstring shown = e.name;
        e.name = clean(e.name, e.folder);
        if (e.name.empty()) return L"The ZIP contains a name that cannot be used here (" + shown.substr(0, 200) + L").";
        if (flags & 1) return L"The ZIP has a password. Unpack it and pack it again without one.";
        const uint32_t made_by = le(p + 5, 1), mode = le(p + 40, 2) & 0xF000;
        if ((made_by == 3 || made_by == 19) && mode && mode != 0x8000 && mode != 0x4000) return L"The ZIP contains a link (" + shown.substr(0, 200) + L").";
        for (const unsigned char *x = p + 46 + names, *xe = x + extra; xe - x >= 4;) {       // ZIP64 numbers
            const uint32_t id = le(x, 2), n = le(x + 2, 2);
            x += 4;
            if (static_cast<uint32_t>(xe - x) < n) break;
            if (id == 1) {
                const unsigned char* v = x; const unsigned char* const ve = x + n;
                for (uint64_t* f : {&e.size, &e.packed, &head}) if (*f == 0xFFFFFFFF) { if (ve - v < 8) return damaged; *f = le64(v); v += 8; }
            }
            x += n;
        }
        if (!e.folder) {
            if (e.method != 0 && e.method != 8)
                return L"The ZIP is packed in a way this launcher cannot read (" + shown.substr(0, 200) + L", method " + std::to_wstring(e.method) +
                       L"). Unpack it and pack it again as an ordinary ZIP.";
            if (z.n < 30 || head > z.n - 30 || le(z.p + head, 4) != 0x04034b50) return damaged;
            e.at = head + 30 + le(z.p + head + 26, 2) + le(z.p + head + 28, 2);
            if (e.at > z.n || e.packed > z.n - e.at || (!e.method && e.packed != e.size)) return damaged;
            if (e.size / 1100 > e.packed + 1) return damaged;    // deflate never does better than 1032 to 1
        }
        out.push_back(std::move(e));
        p += 46ull + names + extra + comment;
    }
    return {};
}

// Unpacks a ZIP into a folder that is there. Returns why it could not; empty: done, or `cancel` was set.
// `packed`: how many of the ZIP's bytes are done.
inline std::wstring extract(const fs::path& zip, const fs::path& to, const std::atomic<bool>& cancel, std::atomic<uint64_t>& packed) {
    Map z; std::vector<Entry> files; std::error_code ec;
    if (!z.read(zip)) return L"The ZIP cannot be read: " + zip.wstring();
    if (auto why = list(z, files); !why.empty()) return why;
    uint64_t all = 0;
    for (const auto& e : files) { if (e.size > UINT64_MAX / 2 - all) return damaged; all += e.size; }
    if (const auto s = fs::space(to, ec); !ec && s.available < all) return L"There is not enough free space to unpack the ZIP: it needs " + std::to_wstring((all >> 20) + 1) + L" MB.";
    const auto inflate = std::make_unique<gt5p_inflate>();
    fs::path made;
    for (const auto& e : files) {
        if (cancel) return {};
        const fs::path path = to / e.name, folder = e.folder ? path : path.parent_path();
        if (folder != made) { fs::create_directories(folder, ec); if (ec) return L"A folder could not be made: " + folder.wstring(); made = folder; }
        if (e.folder) continue;
        Map o;
        if (!o.write(path, e.size)) return L"A file could not be written: " + path.wstring() + L" (Windows error " + std::to_wstring(GetLastError()) + L").";
        const unsigned char* const from = z.p + e.at;
        if (e.method == 0) for (uint64_t i = 0; i < e.size && !cancel; i += 1 << 20) memcpy(o.p + i, from + i, static_cast<size_t>(std::min<uint64_t>(1 << 20, e.size - i)));
        else {
            unsigned char none = 0;
            if (inflate->run(from, static_cast<size_t>(e.packed), o.p ? o.p : &none, static_cast<size_t>(e.size)) != static_cast<long long>(e.size))
                return std::wstring(damaged) + L" (" + e.name + L")";
        }
        uint32_t crc = 0;
        for (uint64_t i = 0; i < e.size && !cancel; i += 1 << 20) crc = crc32(crc, o.p + i, std::min<uint64_t>(1 << 20, e.size - i));
        if (cancel) return {};
        if (crc != e.crc) return std::wstring(damaged) + L" (" + e.name + L")";
        packed += e.packed;
    }
    return {};
}
}  // namespace unzip
