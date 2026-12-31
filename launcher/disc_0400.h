// The 04.00 disc: the US "Gran Turismo 5: XL Edition" (docs/plan-disc-0400.md).
// It is set up as GT5 2.11 only: it carries no 01.04. The player provides the
// update packages between the one on the disc and 02.11; nothing is downloaded.
//
// Nobody has given us this disc's sizes and hashes yet, so what is checked is
// what the files say about themselves:
//   - DATA000.PKG: its header's magic, content id, size and APP_VER, and the
//     SHA-1 every official package ends with (over all but its last 32 bytes);
//   - GT.VOL: the first four bytes, which every GT5 volume shares (the discs'
//     and the installed ones). A copy from an encrypted disc image differs;
//   - after installing: the package's APP_VER and its amount of data.
// Setup writes logs/disc-0400.txt (file sizes and sample hashes, no contents),
// which problem reports carry: with one of those a real reference list can be made.
// PT5_DISC_0400=0: only disc 02.00 is accepted, as before.
#pragma once

namespace disc0400 {
constexpr const char* version = "04.00";
inline bool enabled() { return env(L"PT5_DISC_0400") != L"0"; }
inline bool is(const fs::path& game) {
    std::error_code ec;
    return enabled() && !game.empty() && fs::is_regular_file(game / L"PARAM.SFO", ec) &&
           sfo_value(game / L"PARAM.SFO", "VERSION") == version;
}

}
static fs::path disc_package_file(const fs::path& disc);   // launcher.cpp
namespace disc0400 {
struct Bundled { std::string app_ver; uint64_t items = 0, data = 0; };

inline uint64_t be(const std::vector<unsigned char>& b, size_t at, size_t n) {
    if (at > b.size() || n > b.size() - at) fail(L"The update package on your disc (PS3_GAME\\INSDIR\\DATA000.PKG) has a damaged header. Extract or dump the disc again.");
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v = v << 8 | b[at + i];
    return v;
}

// Reads and checks the disc's own update package.
inline Bundled bundled(const fs::path& disc, bool verify = true) {
    const auto package = disc / L"INSDIR" / L"DATA000.PKG";
    std::error_code ec;
    const Extent from = extent_of(package, ec);   // in a disc image: a part of it
    const uint64_t size = from.size;
    if (ec || !size) fail(L"Your disc copy is missing PS3_GAME\\INSDIR\\DATA000.PKG, the update stored on the disc. Extract or dump the disc again with its INSDIR folder.");
    std::vector<unsigned char> b(static_cast<size_t>(std::min<uint64_t>(size, 4096)));
    std::ifstream f(from.host, std::ios::binary); f.seekg(static_cast<std::streamoff>(from.at));
    if (!f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()))) fail(L"Could not read " + package.wstring());
    f.close();
    const std::wstring damaged = L"The update package on your disc (PS3_GAME\\INSDIR\\DATA000.PKG) is damaged or incomplete. Extract or dump the disc again.";
    if (be(b, 0, 4) != 0x7F504B47 || be(b, 0x18, 8) != size) fail(damaged);
    if (text_at(b, 0x30, 0x24).find("BCUS98114") == std::string::npos)
        fail(L"The update package on your disc is for another game or region. Project Tourline 5 supports the US disc (BCUS98114).");
    Bundled r;
    r.items = be(b, 0x14, 4);
    size_t at = static_cast<size_t>(be(b, 8, 4));
    for (uint64_t i = 0, n = be(b, 0xC, 4); i < n && i < 64; ++i) {
        const auto id = be(b, at, 4), length = be(b, at + 4, 4);
        if (id == 4 && length == 8) r.data = be(b, at + 8, 8);
        if (id == 8 && length == 8) {   // ..., package version, APP_VER: two BCD bytes each
            char v[8]; snprintf(v, sizeof v, "%02x.%02x", static_cast<unsigned>(be(b, at + 14, 1)), static_cast<unsigned>(be(b, at + 15, 1)));
            r.app_ver = v;
        }
        at += 8 + static_cast<size_t>(length);
    }
    const auto sfo = disc / L"INSDIR" / L"PARAM.SFO";
    if (r.app_ver.empty() && fs::is_regular_file(sfo, ec)) r.app_ver = sfo_value(sfo, "APP_VER");
    if (r.app_ver.empty() || !r.data) fail(L"Setup could not read the version of the update on your disc (PS3_GAME\\INSDIR\\DATA000.PKG). Please report this with \"Save a problem report\".");
    if (verify) {
        std::vector<unsigned char> tail(32);
        const auto whole = disc_package_file(disc);
        std::ifstream t(whole, std::ios::binary);
        t.seekg(-32, std::ios::end);
        if (!t.read(reinterpret_cast<char*>(tail.data()), 32)) fail(damaged);
        std::wstring own;
        for (int i = 0; i < 20; ++i) { own += L"0123456789abcdef"[tail[i] >> 4]; own += L"0123456789abcdef"[tail[i] & 15]; }
        if (hash(whole, true, 32) != own) fail(damaged);
    }
    return r;
}

// How many of update_packages[] the disc's own update already covers.
inline size_t covered(const Bundled& b) {
    const std::wstring v(b.app_ver.begin(), b.app_ver.end());
    if (v == targets[0].version) return 0;
    for (size_t i = 0; i < std::size(update_packages); ++i) if (v == update_packages[i].version) return i + 1;
    fail(L"Your disc carries GT5 update " + v + L". Project Tourline 5 supports 2.11, and an update cannot be taken back, so this disc cannot be set up from its own files. Import an existing 2.11 installation instead.");
}

// The versions a player has to provide, e.g. "02.02, 02.03, ... 02.11".
inline std::wstring wanted(size_t first) {
    std::wstring s;
    for (size_t i = first; i < std::size(update_packages); ++i) s += (i > first ? L", " : L"") + std::wstring(update_packages[i].version);
    return s;
}

// Every GT5 volume starts with these bytes; one from an encrypted image does not.
inline bool volume_header_ok(const fs::path& volume) {
    unsigned char b[4] = {};
    std::error_code ec; const Extent from = extent_of(volume, ec);
    std::ifstream f(from.host, std::ios::binary); f.seekg(static_cast<std::streamoff>(from.at));
    return f.read(reinterpret_cast<char*>(b), 4) && b[0] == 0x49 && b[1] == 0xC1 && b[2] == 0x69 && b[3] == 0x50;
}

// logs/disc-0400.txt: "<bytes> <sample SHA-256> <path>" for each disc file.
inline void describe(const fs::path& game, const fs::path& volume, const fs::path& out) {
    try {
        std::vector<std::pair<std::string, fs::path>> files;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(game, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && files.size() < 400; it.increment(ec))
            if (it->is_regular_file(ec)) files.push_back({crash_report::narrow(fs::relative(it->path(), game).generic_wstring(), CP_UTF8), it->path()});
        if (volume != game / L"USRDIR" / L"GT.VOL") files.push_back({"USRDIR/GT.VOL (joined)", volume});
        std::sort(files.begin(), files.end());
        fs::create_directories(out.parent_path());
        std::ofstream f(out, std::ios::binary);
        f << "Gran Turismo 5 disc 04.00: file sizes and sample hashes (disc_check::sample_sha256). No file contents.\n";
        for (const auto& [name, path] : files) {
            const uint64_t size = disc_size(path, ec);
            const auto sample = size ? disc_check::sample_sha256(path, size) : std::wstring(L"-");
            f << size << ' ' << crash_report::narrow(sample.empty() ? L"unreadable" : sample, CP_UTF8) << ' ' << name << '\n';
        }
    } catch (...) {}   // information only
}
}  // namespace disc0400
