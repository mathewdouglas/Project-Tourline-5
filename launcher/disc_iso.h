// A disc image (.iso) as the player's disc, read in place: nothing is unpacked but its small files.
//
// The image must be decrypted already. Nothing here decrypts one, and one that still is encrypted is refused
// with a message that says so.
//
// The launcher and the engine know a disc as a folder with PS3_GAME in it. For an image that folder is made in
// <storage>\disc-iso\<id>: files up to 8 MB are copied out (PARAM.SFO, icons, the trophy file); every larger
// one (GT.VOL, the videos) is a 256-byte record of where its bytes are in the image, the same record a virtual
// install uses (volmap.h), with the image as its volume. The engine follows it (runtime libs/filesystem/cellFs.c,
// GT5P_DISC_IMAGE names the image), and extent_of() does so here. The update package on the disc is copied out
// while setup needs a real file of it, and removed afterwards.
// The folder is made again when the image's size or write time changes. The image itself is only read.
// PT5_DISC_ISO=0: images are not accepted, as before 0.9.0.
#pragma once

namespace disc_iso {
constexpr const char* guest_image = "/dev_bdvd/disc.iso";
constexpr uint64_t sector = 2048, small_file = 8ull << 20;
inline bool enabled() { return env(L"PT5_DISC_ISO") != L"0"; }
inline bool named(const fs::path& p) { return _wcsicmp(p.extension().c_str(), L".iso") == 0; }

struct File { std::wstring path; uint64_t at = 0, size = 0; };   // path: below PS3_GAME, with '/'

// Reads the ISO 9660 folders of an image. Everything in it is untrusted: every number is checked against the file.
class Reader {
    std::ifstream in; uint64_t bytes = 0; bool wide = false; size_t folders = 0;
    std::vector<File> files;
    [[noreturn]] static void broken() {
        wrong(L"This disc image is damaged or incomplete: its list of files cannot be read. Copy or dump it again.", L"Damaged");
    }
    static uint32_t le32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }
    std::vector<unsigned char> get(uint64_t at, uint64_t n) {
        if (at > bytes || n > bytes - at) broken();
        std::vector<unsigned char> b(static_cast<size_t>(n));
        in.clear(); in.seekg(static_cast<std::streamoff>(at));
        if (!in.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(n))) broken();
        return b;
    }
    std::wstring name_of(const unsigned char* p, size_t n) const {
        std::wstring s;
        if (wide) for (size_t i = 0; i + 1 < n; i += 2) s += static_cast<wchar_t>(p[i] << 8 | p[i + 1]);
        else for (size_t i = 0; i < n; ++i) s += static_cast<wchar_t>(p[i]);
        if (const auto cut = s.rfind(L';'); cut != std::wstring::npos) s.resize(cut);
        if (!wide) while (s.size() > 1 && s.back() == L'.') s.pop_back();   // "NAME." has no extension
        // These become file names in the storage folder.
        if (s.empty() || s.size() > 128 || s == L"." || s == L".." || s.back() == L'.' || s.back() == L' ' || s.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) broken();
        for (const wchar_t c : s) if (c < 32) broken();
        return s;
    }
    void folder(uint64_t at, uint64_t size, const std::wstring& path, int depth) {
        if (depth > 8 || ++folders > 1000 || size > (4ull << 20)) broken();
        const auto b = get(at, size);
        File open; bool more = false;   // a file over 4 GB is stored in several parts
        for (size_t i = 0; i < b.size();) {
            const size_t n = b[i];
            if (!n) { i = (i / sector + 1) * static_cast<size_t>(sector); continue; }   // the rest of this sector is empty
            if (n < 34 || i + n > b.size() || 33u + b[i + 32] > n) broken();
            const unsigned char* r = b.data() + i; i += n;
            if (r[32] == 1 && r[33] < 2) continue;                       // the folder itself, and the one above
            const uint64_t from = le32(r + 2) * sector + r[1] * sector, length = le32(r + 10);
            const auto name = name_of(r + 33, r[32]);
            const std::wstring full = path.empty() ? name : path + L"/" + name;
            if (r[25] & 2) {
                if (more) broken();
                if (depth || _wcsicmp(name.c_str(), L"PS3_GAME") == 0) folder(from, length, depth ? full : L"", depth + 1);
                continue;
            }
            if (!depth) continue;
            if (more) {
                if (open.path != full) broken();
                if (from != open.at + open.size)
                    wrong(L"This disc image stores " + name + L" in pieces that do not follow each other, and Project Tourline 5 cannot read it that way. Extract the image and choose the folder instead.", L"Not supported");
                open.size += length;
            } else open = {full, from, length};
            more = (r[25] & 0x80) != 0;
            if (more && length % sector) broken();
            if (more) continue;
            if (open.at > bytes || open.size > bytes - open.at)
                wrong(L"This disc image is incomplete: it ends before " + name + L" does. Copy or dump it again.", L"Incomplete");
            if (files.size() >= 4000) broken();
            files.push_back(open);
        }
        if (more) broken();
    }
public:
    explicit Reader(const fs::path& iso) : in(iso, std::ios::binary) {
        std::error_code ec; bytes = fs::file_size(iso, ec);
        if (!in || ec) wrong(L"This disc image cannot be read:\n\n" + iso.wstring(), L"Not readable");
        uint64_t root = 0, root_size = 0;
        for (uint64_t s = 16; s < 64 && (s + 1) * sector <= bytes; ++s) {
            const auto d = get(s * sector, sector);
            if (memcmp(d.data() + 1, "CD001", 5) != 0) break;
            if (d[0] == 255) break;
            // Joliet, when it is there, has the names as they are; the first list may have them shortened.
            const bool joliet = d[0] == 2 && d[88] == 0x25 && d[89] == 0x2F && (d[90] == 0x40 || d[90] == 0x43 || d[90] == 0x45);
            if (d[0] != 1 && !joliet) continue;
            if (!root || joliet) { root = le32(d.data() + 158) * sector; root_size = le32(d.data() + 166); wide = joliet; }
        }
        if (!root) wrong(L"This file is not a disc image that Project Tourline 5 can read:\n\n" + iso.wstring() + L"\n\nChoose a decrypted .iso of your disc, or the folder with its extracted files.", L"Not a disc image");
        folder(root, root_size, L"", 0);
    }
    const std::vector<File>& list() const { return files; }
    const File* find(const wchar_t* path) const {
        for (const auto& f : files) if (_wcsicmp(f.path.c_str(), path) == 0) return &f;
        return nullptr;
    }
    std::vector<unsigned char> bytes_of(const File& f, uint64_t at, uint64_t n) {
        if (at > f.size || n > f.size - at) broken();
        return get(f.at + at, n);
    }
    uint64_t size() const { return bytes; }
};

inline std::wstring id_of(const fs::path& iso) {   // one folder for each image
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : fs::absolute(iso).lexically_normal().wstring()) h = (h ^ towlower(c)) * 1099511628211ull;
    wchar_t t[17]; swprintf(t, 17, L"%016llx", static_cast<unsigned long long>(h)); return t;
}
inline fs::path root() { return data / L"disc-iso"; }
inline std::wstring stamp(const fs::path& iso) {
    std::error_code a, b; const auto size = fs::file_size(iso, a); const auto time = fs::last_write_time(iso, b);
    return a || b ? std::wstring{} : L"1|" + std::to_wstring(size) + L"|" + std::to_wstring(time.time_since_epoch().count());
}
// The image a disc folder of ours was made from, or empty: any other folder.
inline fs::path image_of(const fs::path& game) {
    const auto ini = game.parent_path() / L"disc-image.ini"; std::error_code e;
    if (game.filename() != L"PS3_GAME" || !fs::is_regular_file(ini, e)) return {};
    return profile(ini, L"game", L"image");
}
inline void drop(const fs::path& made) {   // a folder this file made; never through a link
    std::error_code e;
    if (!fs::is_directory(made, e) || GetFileAttributesW(made.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return;
    for (const auto& entry : fs::recursive_directory_iterator(made))
        if (GetFileAttributesW(entry.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) fail(L"This folder contains a link; remove it by hand: " + made.wstring());
    fs::remove_all(made);
}
inline std::string record(const File& f, Reader& iso) {
    std::string r(256, '\0');
    const auto put = [&](size_t at, uint64_t v, int n) { for (int i = 0; i < n; ++i) r[at + i] = static_cast<char>(v >> (8 * i)); };
    const auto head = iso.bytes_of(f, 0, 16), tail = iso.bytes_of(f, f.size - 16, 16);
    memcpy(r.data(), "PT5VMAP1", 8); put(8, 1, 4); put(12, 256, 4); put(16, f.at, 8); put(24, f.size, 8);
    put(32, 1ull << 32, 8);   // VOLMAP_NO_CRC: the disc check reads the whole file, once
    memcpy(r.data() + 40, head.data(), 16); memcpy(r.data() + 56, tail.data(), 16);
    put(72, iso.size(), 8); memcpy(r.data() + 80, guest_image, strlen(guest_image));
    return r;
}
// The disc folder for an image: <storage>\disc-iso\<id>, made now unless it is there already.
inline fs::path folder_of(const fs::path& chosen) {
    const auto iso = fs::absolute(chosen).lexically_normal();
    if (!enabled()) wrong(L"Disc images are turned off (PT5_DISC_ISO=0). Extract the ISO first, then select the extracted folder.", L"Not extracted");
    runtime_path(iso);
    const auto dir = root() / id_of(iso), ini = dir / L"disc-image.ini"; const auto now = stamp(iso);
    if (now.empty()) wrong(L"This disc image is not there now:\n\n" + iso.wstring(), L"Not found");
    std::error_code e;
    if (profile(ini, L"game", L"stamp") == now && fs::is_regular_file(dir / L"PS3_GAME" / L"PARAM.SFO", e)) return dir;
    Reader in(iso);
    const auto* sfo = in.find(L"PARAM.SFO");
    if (!sfo) wrong(L"This disc image has no PS3_GAME folder with a PARAM.SFO in it, so it is not a PS3 game disc:\n\n" + iso.wstring(), L"Wrong disc");
    // The list of files is readable in an encrypted image too; the files are not.
    const auto starts = [&](const File* f, std::initializer_list<unsigned char> with) {
        if (!f || f->size < 16) return true;
        const auto b = in.bytes_of(*f, 0, with.size()); return std::equal(with.begin(), with.end(), b.begin());
    };
    const auto about = in.bytes_of(*sfo, 0, std::min<uint64_t>(sfo->size, 65536)); const std::string ours = "BCUS98114";
    const bool gt5 = std::search(about.begin(), about.end(), ours.begin(), ours.end()) != about.end();   // game_folder names any other game
    if (!starts(sfo, {0, 'P', 'S', 'F'}) || !starts(in.find(L"USRDIR/EBOOT.BIN"), {'S', 'C', 'E', 0}) ||
        (gt5 && !starts(in.find(L"USRDIR/GT.VOL"), {0x49, 0xC1, 0x69, 0x50})))
        wrong(L"This disc image is still encrypted, or damaged:\n\n" + iso.wstring() + L"\n\nProject Tourline 5 reads decrypted images only and does not decrypt them. Decrypt it first, or choose a folder with your disc's extracted files.", L"Encrypted");
    fs::create_directories(root());
    const auto made = root() / (id_of(iso) + L".new-" + std::to_wstring(GetCurrentProcessId()));
    drop(made);
    try {
        for (const auto& f : in.list()) {
            const auto to = made / L"PS3_GAME" / fs::path(f.path).make_preferred();
            fs::create_directories(to.parent_path());
            std::ofstream out(to, std::ios::binary | std::ios::trunc);
            if (f.size > small_file) { const auto r = record(f, in); out.write(r.data(), static_cast<std::streamsize>(r.size())); }
            else if (f.size) { const auto b = in.bytes_of(f, 0, f.size); out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); }
            out.close();
            if (!out) fail(L"Could not write " + to.wstring() + L". Check free space.");
        }
        { std::ofstream f(made / L"disc-image.ini", std::ios::binary); f.write("\xff\xfe", 2); }
        setting(made / L"disc-image.ini", L"image", iso); setting(made / L"disc-image.ini", L"stamp", now);
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, (made / L"disc-image.ini").c_str());
        drop(dir); fs::rename(made, dir);
    } catch (...) { try { drop(made); } catch (...) {} throw; }
    fwprintf(stderr, L"[disc-iso] reading the disc from %ls\n", iso.c_str());
    return dir;
}
// The only image in a folder without PS3_GAME, or empty.
inline fs::path only_image(const fs::path& folder) {
    fs::path found; std::error_code e;
    if (!enabled()) return {};
    for (const auto& f : fs::directory_iterator(folder, e)) if (f.is_regular_file(e) && named(f.path())) { if (!found.empty()) return {}; found = f.path(); }
    return found;
}
// What setup.ini keeps for a disc folder: the image, because the folder belongs to the storage it is in.
inline fs::path stored(const fs::path& game) { const auto iso = image_of(game); return iso.empty() ? game : iso; }
}  // namespace disc_iso

// Where a disc file's bytes are: the file itself, or a part of the player's disc image.
struct Extent { fs::path host; uint64_t at = 0, size = 0; bool image = false; };
static Extent extent_of(const fs::path& p, std::error_code& ec) {
    Extent e{p, 0, fs::file_size(p, ec), false};
    if (ec || e.size != 256) return e;
    unsigned char r[256]; std::ifstream f(p, std::ios::binary);
    if (!f.read(reinterpret_cast<char*>(r), 256) || memcmp(r, "PT5VMAP1", 8) != 0 || strcmp(reinterpret_cast<char*>(r) + 80, disc_iso::guest_image) != 0) return e;
    fs::path game = p.parent_path();
    for (int i = 0; i < 6 && game.filename() != L"PS3_GAME"; ++i) game = game.parent_path();
    const auto image = disc_iso::image_of(game);
    if (image.empty()) return e;
    const auto get = [&](size_t at) { uint64_t v = 0; for (int i = 7; i >= 0; --i) v = v << 8 | r[at + i]; return v; };
    return {image, get(16), get(24), true};
}
static uint64_t disc_size(const fs::path& p, std::error_code& ec) { return extent_of(p, ec).size; }
