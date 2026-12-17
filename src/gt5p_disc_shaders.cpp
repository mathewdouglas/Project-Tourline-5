/* GT5 0.6.3: build the game's shaders from the player's own disc before the game starts.
 *
 * GT5's shader programs sit in its model files (MDL3: cars, wheels, tyres, characters, crowds) and track
 * packs (PACB) inside the disc's GT.VOL, each in an SHDS table: vertex programs, fragment programs and the
 * fragment programs' sampler lists. This pass reads every such file once, keeps the distinct programs in a
 * local catalog (<shader cache>/disc-programs-v1.bin; derived from the player's disc, never shipped) and
 * hands them to the renderer (rsx_d3d12_backend_disc_*), which compiles each in the state a draw is
 * expected to use and has the driver build each compiled stage once (seeding). A first visit then finds its
 * shaders compiled and the driver's pipelines take about 1 ms instead of 55-120 ms.
 *
 * GT.VOL (BCUS98114), measured on the player's file (docs/progress-gt5.md, 2026-12-17):
 * - Every stored entry is XOR-encrypted with a keystream from four rotating registers of 17, 19, 23 and
 *   29 bits. Their start values come from the entry's seed (its file index), a CRC-32 of a name string
 *   and four polynomials; the string and polynomials are read from the player's own executable in guest
 *   memory (targets.json volume_key: their addresses). No key is shipped or stored here.
 * - The table of contents is the entry at 0x800, compressed (little-endian 0xFFF7EEC5, minus the size,
 *   then raw deflate). Its fourth tree (offset at +0xC) lists every stored entry: pages of a 12-bit header
 *   (0x800 leaf, count) and 12-bit entry offsets, entries "flags, index, [compressed size,] size,
 *   segment" in a prefix-length integer code. Data starts at the first 0x800 boundary after the table.
 * Only MDL3 and PACB files hold SHDS tables (measured over the whole volume), so other entries are skipped
 * after their first bytes.
 *
 * GT5P_DISC_SHADERS: 0 off, 1 (default) when needed: never done with this shader format, renderer setup, driver
 * or disc, or left unfinished (resumes), 2 every start. F1 > SHADERS > Precompile game shaders.
 * Enter on the page stops the pass (the rest is built at the next start).
 * GT5P_DISC_VOLUME_KEY=<string address>,<polynomials address> overrides targets.json. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "gt5p_settings.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_SUPPORT_ZLIB
#define STBI_NO_JPEG
#define STBI_NO_PNG
#define STBI_NO_BMP
#define STBI_NO_PSD
#define STBI_NO_TGA
#define STBI_NO_GIF
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "../libs/codec/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

extern "C" {
extern uint8_t* vm_base;
int cellfs_translate_path(const char* ps3_path, char* host_buf, size_t buf_size);
int rsx_d3d12_backend_disc_begin(int seed_threads);
unsigned long long rsx_d3d12_backend_disc_tag(void);
const char* rsx_d3d12_backend_disc_cache_dir(void);
int rsx_d3d12_backend_disc_fp(const unsigned char* code, unsigned bytes, unsigned cube, unsigned vol);
int rsx_d3d12_backend_disc_vp(const unsigned char* code, unsigned bytes);
void rsx_d3d12_backend_disc_progress(long* compiling, long* seeding, long long* seeded);
void rsx_d3d12_backend_disc_end(void);

/* Read by the preparation page (gt5p_shaderbusy.cpp). Stage 0 idle, 1 reading the disc, 2 building,
 * 3 finishing shaders, 4 race pipelines, 5 all pipelines. */
volatile long g_disc_stage, g_disc_read_done, g_disc_read_total, g_disc_done, g_disc_total, g_disc_stop;
volatile long long g_disc_seeded;
}

#ifndef GT5P_TARGET_KEY
#define GT5P_TARGET_KEY ""
#endif
#ifndef GT5P_VOLUME_KEY
#define GT5P_VOLUME_KEY ""
#endif

namespace {

uint32_t s_img[4];   /* code base, size, data base, size: the executable's own SHDS tables */

inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
inline uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

uint64_t fnv64(const uint8_t* p, size_t n, uint64_t h = 1469598103934665603ull)
{
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

/* ---- the volume's keystream ---- */
const unsigned kW[4] = {17, 19, 23, 29};

struct VolKey { uint32_t base; uint32_t poly[4]; };

uint32_t crc_magic(const uint8_t* s, size_t n)
{
    uint32_t crc = 0;
    for (size_t i = 0; i < n; i++) {
        crc ^= (uint32_t)s[i] << 24;
        for (int b = 0; b < 8; b++) crc = (crc << 1) ^ ((crc & 0x80000000u) ? 0x04C11DB7u : 0u);
    }
    return ~crc;
}

/* Per-register byte tables: register j's byte i is tab[j][i % w_j]; extended by 8 for 8-byte reads. */
struct Stream { uint8_t tab[4][40]; };

void make_stream(const VolKey& k, uint32_t seed, Stream& st)
{
    uint32_t v = k.base ^ seed;
    for (int j = 0; j < 4; j++) {
        for (int b = 0; b < 32; b++) v = (v << 1) ^ ((v & 0x80000000u) ? k.poly[j] : 0u);
        v = ~v;
        const unsigned w = kW[j]; const uint32_t mask = (1u << w) - 1;
        uint32_t r = v & mask;
        for (unsigned i = 0; i < w; i++) { st.tab[j][i] = (uint8_t)r; r = ((r >> 8) | ((r & 255u) << (w - 8))) & mask; }
        for (unsigned i = w; i < w + 8; i++) st.tab[j][i] = st.tab[j][i - w];
    }
}

/* XOR data, which starts at byte pos of the entry. */
void xor_stream(const Stream& st, uint8_t* d, size_t n, uint64_t pos)
{
    unsigned i[4];
    for (int j = 0; j < 4; j++) i[j] = (unsigned)(pos % kW[j]);
    size_t o = 0;
    for (; o + 8 <= n; o += 8) {
        uint64_t x, a, b, c, e;
        memcpy(&a, st.tab[0] + i[0], 8); memcpy(&b, st.tab[1] + i[1], 8);
        memcpy(&c, st.tab[2] + i[2], 8); memcpy(&e, st.tab[3] + i[3], 8);
        memcpy(&x, d + o, 8); x ^= a ^ b ^ c ^ e; memcpy(d + o, &x, 8);
        for (int j = 0; j < 4; j++) { i[j] += 8; if (i[j] >= kW[j]) i[j] -= kW[j]; }
    }
    for (; o < n; o++) {
        d[o] ^= st.tab[0][i[0]] ^ st.tab[1][i[1]] ^ st.tab[2][i[2]] ^ st.tab[3][i[3]];
        for (int j = 0; j < 4; j++) if (++i[j] == kW[j]) i[j] = 0;
    }
}

struct Entry { uint32_t index, comp, size, seg; bool compressed; };

struct Volume {
    HANDLE h = INVALID_HANDLE_VALUE;
    uint64_t size = 0, data = 0;
    VolKey key{};
    std::vector<Entry> entries;
    uint32_t ident = 0;   /* CRC-32 of the stored table of contents */
    ~Volume() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool read(uint64_t off, void* buf, uint32_t n) const
    {
        OVERLAPPED ov{}; ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
        DWORD got = 0;
        return ReadFile(h, buf, n, &got, &ov) && got == n;
    }
};

/* The table's integer code: 0xxxxxxx; 10xxxxxx +1 byte; 110xxxxx +2; 1110xxxx +3; 1111xxxx +4. */
bool vint(const std::vector<uint8_t>& t, size_t& p, uint32_t& v)
{
    if (p >= t.size()) return false;
    const uint8_t c = t[p];
    const int extra = c < 0x80 ? 0 : c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (p + 1 + extra > t.size()) return false;
    uint32_t x = extra == 4 ? 0 : (uint32_t)(c & (0x7Fu >> extra));
    for (int i = 1; i <= extra; i++) x = x << 8 | t[p + i];
    v = x; p += 1 + extra;
    return true;
}
uint32_t bits12(const std::vector<uint8_t>& t, size_t byte, unsigned k)
{
    const size_t bit = byte * 8 + (size_t)k * 12, b = bit / 8;
    if (b + 2 >= t.size()) return 0xFFFFFFFFu;
    const uint32_t v = (uint32_t)t[b] << 16 | (uint32_t)t[b + 1] << 8 | t[b + 2];
    return (v >> (12 - (bit % 8))) & 0xFFFu;
}

bool open_volume(Volume& vol, std::string& why)
{
    char path[1024];
    if (const char* e = getenv("GT5P_GT_VOL"); e && *e) snprintf(path, sizeof path, "%s", e);
    else if (cellfs_translate_path("/dev_bdvd/PS3_GAME/USRDIR/GT.VOL", path, sizeof path) != 0) { why = "no disc mapping"; return false; }
    vol.h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (vol.h == INVALID_HANDLE_VALUE) { why = std::string("cannot open ") + path; return false; }
    LARGE_INTEGER sz; if (!GetFileSizeEx(vol.h, &sz)) { why = "size"; return false; }
    vol.size = (uint64_t)sz.QuadPart;

    /* Key parameters from the player's executable, already in guest memory. */
    const char* ke = getenv("GT5P_DISC_VOLUME_KEY"); if (!ke || !*ke) ke = GT5P_VOLUME_KEY;
    unsigned long ma = 0, pa = 0;
    if (!ke || sscanf(ke, "%lx,%lx", &ma, &pa) != 2 || !ma || !pa || !vm_base) { why = "no volume_key for this executable"; return false; }
    const uint8_t* m = vm_base + ma; size_t ml = 0;
    while (ml < 64 && m[ml] >= 0x20 && m[ml] < 0x7F) ml++;
    if (ml < 4 || m[ml] != 0) { why = "key string not found"; return false; }
    vol.key.base = crc_magic(m, ml);
    for (int j = 0; j < 4; j++) vol.key.poly[j] = be32(vm_base + pa + 4 * j);

    /* The table of contents: the compressed entry at 0x800, its seed a small index. */
    std::vector<uint8_t> raw(8);
    if (!vol.read(0x800, raw.data(), 8)) { why = "read"; return false; }
    uint32_t toc_seed = 0xFFFFFFFFu; int32_t toc_size = 0;
    for (uint32_t s = 0; s < 64 && toc_seed == 0xFFFFFFFFu; s++) {
        uint8_t h8[8]; memcpy(h8, raw.data(), 8);
        Stream st; make_stream(vol.key, s, st); xor_stream(st, h8, 8, 0);
        uint32_t mg; int32_t ng; memcpy(&mg, h8, 4); memcpy(&ng, h8 + 4, 4);
        if (mg == 0xFFF7EEC5u && ng < 0 && ng > -(64 << 20)) { toc_seed = s; toc_size = -ng; }
    }
    if (toc_seed == 0xFFFFFFFFu) { why = "table of contents not found (different disc or executable?)"; return false; }
    const uint32_t span = (uint32_t)std::min<uint64_t>(vol.size - 0x800, 32u << 20);
    raw.resize(span);
    if (!vol.read(0x800, raw.data(), span)) { why = "read"; return false; }
    { Stream st; make_stream(vol.key, toc_seed, st); xor_stream(st, raw.data(), raw.size(), 0); }
    std::vector<uint8_t> t(toc_size);
    /* stb decodes until the output is full; the stored length is not recorded, so take it from the input used. */
    stbi__zbuf a; memset(&a, 0, sizeof a);
    a.zbuffer = raw.data() + 8; a.zbuffer_end = raw.data() + raw.size();
    if (!stbi__do_zlib(&a, (char*)t.data(), toc_size, 0, 0) || (int)(a.zout - a.zout_start) != toc_size) { why = "table of contents does not inflate"; return false; }
    /* stb reads up to four bytes ahead: the data start is one of two boundaries; the first entry decides. */
    const size_t used = 8 + (size_t)(a.zbuffer - (raw.data() + 8));
    const uint64_t cand[2] = {(0x800 + used - 4 + 0x7FF) & ~(uint64_t)0x7FF, (0x800 + used + 0x7FF) & ~(uint64_t)0x7FF};
    vol.data = cand[1];
    vol.ident = (uint32_t)(fnv64(t.data(), t.size()) ^ (fnv64(t.data(), t.size()) >> 32));
    if (t.size() < 16 || be32(t.data()) != 0x5B74516Eu) { why = "table of contents magic"; return false; }

    /* The entry tree: leaf pages one after another up to the root page. */
    const size_t tree = be32(t.data() + 12);
    if (tree + 6 >= t.size()) { why = "tree offset"; return false; }
    const size_t root = tree + ((size_t)t[tree + 1] << 16 | (size_t)t[tree + 2] << 8 | t[tree + 3]);
    size_t p = tree + 6;
    while (p < root) {
        const uint32_t hdr = bits12(t, p, 0);
        if (hdr == 0xFFFFFFFFu || !(hdr & 0x800)) { why = "entry page"; return false; }
        const unsigned n = hdr & 0x7FF; size_t end = p;
        for (unsigned k = 0; k < n; k++) {
            const uint32_t o = bits12(t, p, 1 + k);
            size_t q = p + o; if (o == 0xFFFFFFFFu || q >= t.size()) { why = "entry offset"; return false; }
            const uint8_t fl = t[q++]; Entry e{}; uint32_t a1 = 0;
            if (!vint(t, q, e.index) || !vint(t, q, a1)) { why = "entry"; return false; }
            e.compressed = fl & 1;
            if (e.compressed) { e.comp = a1; if (!vint(t, q, e.size)) { why = "entry"; return false; } }
            else e.comp = e.size = a1;
            if (!vint(t, q, e.seg)) { why = "entry"; return false; }
            if (vol.data + (uint64_t)e.seg * 0x800 + e.comp > vol.size) { why = "entry past the end"; return false; }
            vol.entries.push_back(e); end = q;
        }
        if (end <= p) { why = "empty page"; return false; }
        p = end;
    }
    if (p != root || vol.entries.empty()) { why = "entry pages"; return false; }
    if (cand[0] != cand[1]) {
        vol.data = 0;
        for (const Entry& e : vol.entries) {
            if (!e.compressed) continue;
            for (uint64_t c : cand) {
                uint8_t h8[8]; Stream st; make_stream(vol.key, e.index, st);
                if (!vol.read(c + (uint64_t)e.seg * 0x800, h8, 8)) continue;
                xor_stream(st, h8, 8, 0);
                uint32_t mg; int32_t ng; memcpy(&mg, h8, 4); memcpy(&ng, h8 + 4, 4);
                if (mg == 0xFFF7EEC5u && (uint32_t)-ng == e.size) { vol.data = c; break; }
            }
            break;
        }
        if (!vol.data) { why = "data start"; return false; }
    }
    return true;
}

/* ---- programs ---- */
struct Prog { std::string code; uint32_t cube = 0, vol = 0, refs = 0; bool vp = false, track = false; };

struct Catalog {
    std::mutex lk;
    std::unordered_map<uint64_t, Prog> fp, vp;
};

/* A fragment program's identity without its inline constants (scripts/diag/fp_coverage.py structure()). */
bool fp_structure(const uint8_t* b, size_t n, uint64_t& id)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t o = 0; o + 16 <= n;) {
        uint32_t w[4];
        for (int i = 0; i < 4; i++) { const uint32_t x = be32(b + o + 4 * i); w[i] = x << 16 | x >> 16; }
        h = fnv64(b + o, 16, h); o += 16;
        if ((w[1] & 3) == 2 || (w[2] & 3) == 2 || (w[3] & 3) == 2) {
            if (o + 16 > n) return false;
            o += 16;
        }
        if (w[0] & 1) { id = h; return true; }
    }
    return false;
}

/* A vertex record's microcode, host-order words up to END (pair_coverage.py vp_program()). */
bool vp_words(const uint8_t* b, size_t n, std::string& out)
{
    if (n < 0x14) return false;
    const uint32_t start = be32(b + 0x10);
    if (start % 16 || start >= n) return false;
    out.clear();
    for (size_t o = start; o + 16 <= n; o += 16) {
        uint8_t ins[16];
        for (int i = 0; i < 16; i += 4) { ins[i] = b[o + i + 3]; ins[i + 1] = b[o + i + 2]; ins[i + 2] = b[o + i + 1]; ins[i + 3] = b[o + i]; }
        out.append((const char*)ins, 16);
        if (ins[12] & 1) return true;
        if (out.size() > 65536) return false;
    }
    return false;
}

bool sampler_name(const uint8_t* d, size_t n, size_t at)
{
    if (at >= n) return false;
    size_t k = 0;
    for (; k < 80 && at + k < n && d[at + k]; k++) {
        const uint8_t c = d[at + k];
        const bool alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        if (!(alpha || (k && c >= '0' && c <= '9'))) return false;
    }
    return k >= 2 && k <= 64 && at + k < n && !d[at + k];
}

// A track PACB splits its MDL3s across the metadata section and separate
// data sections. SHDS+0x28 is the split point in model-relative offsets.
// Match the model by its directory entry, never by size alone (ties exist).
struct TrackData {
    size_t split = 0, offset = 0, bytes = 0;
};
static TrackData track_data(const uint8_t* d, size_t n, size_t model, size_t h)
{
    if (n < 0x150 || memcmp(d, "PACB", 4) || be32(d + 0x3c) != 17 ||
        model >= n || n - model < 8 || h < model || h > n - 0x44) return {};
    const size_t table = be32(d + 0x48), size = be32(d + 0x4c);
    if (table < 0x150 || table > n || size < 0x100 || size > n - table ||
        model < table || h + 0x44 > table + size) return {};
    const size_t split = be32(d + h + 0x28), total = be32(d + model + 4);
    if (split < h + 0x44 - model || split > table + size - model || split >= total) return {};
    static const unsigned slots[][2] = {{1,1}, {2,2}, {3,3}, {4,4}, {5,5}, {6,12}, {8,6}, {24,9}, {30,13}};
    for (const auto& slot : slots) {
        if (table + be32(d + table + 4 * slot[0]) != model) continue;
        const uint8_t* section = d + 0x48 + 16 * slot[1];
        const size_t off = be32(section), len = be32(section + 4);
        if (off < table + size || off > n || len > n - off || len != total - split) return {};
        return {split, off, len};
    }
    return {};
}

/* The SHDS tables of one file (scripts/diag/disc_shader_catalog.py). */
void scan(const uint8_t* d, size_t n, Catalog& cat)
{
    struct Found { uint64_t id; std::string code; uint32_t cube, vol; bool vp, track; };
    std::vector<Found> found;
    std::vector<size_t> models;   /* MDL3 positions, for the table's base */
    for (size_t s = 0; s + 4 <= n;) {
        const uint8_t* mp = (const uint8_t*)memchr(d + s, 'M', n - s);
        if (!mp) break;
        const size_t m = (size_t)(mp - d); s = m + 1;
        if (m + 4 <= n && !memcmp(d + m, "MDL3", 4)) models.push_back(m);
    }
    for (size_t s = 0;;) {
        const uint8_t* hp = (const uint8_t*)memchr(d + s, 'S', n - s);
        if (!hp) break;
        const size_t h = (size_t)(hp - d); s = h + 1;
        if (h + 0x44 > n || memcmp(d + h, "SHDS", 4)) continue;
        const uint16_t ndef = be16(d + h + 0x16), nvp = be16(d + h + 0x18), nfp = be16(d + h + 0x34);
        const uint32_t tvp = be32(d + h + 0x20), tfp = be32(d + h + 0x40), ptab = be32(d + h + 0x2C);
        if (!(nvp && nvp <= 8192 && nfp && nfp <= 8192 && ndef <= 16384)) continue;
        size_t model = SIZE_MAX;   /* the last MDL3 ending at or before the table */
        { auto it = std::upper_bound(models.begin(), models.end(), h >= 4 ? h - 4 : 0);
          if (h >= 4 && it != models.begin()) model = *(it - 1); }
        const size_t bases[2] = {model, h};
        for (size_t bi = model == SIZE_MAX ? 1 : 0; bi < 2; bi++) {
            const size_t base = bases[bi];
            const bool packed = base == model && n >= 4 && !memcmp(d, "PACB", 4);
            const auto data = packed ? track_data(d, n, base, h) : TrackData{};
            const size_t limit = data.bytes ? base + data.split : n;
            auto ok = [&](size_t o, size_t z) { return o && z && base + o + z <= limit; };
            bool good = base + tvp + (size_t)nvp * 0x28 <= limit && base + tfp + (size_t)nfp * 0x20 <= limit;
            for (unsigned i = 0; good && i < nvp; i++) good = ok(be32(d + base + tvp + i * 0x28), be32(d + base + tvp + i * 0x28 + 4));
            if (!packed)
                for (unsigned i = 0; good && i < nfp; i++) good = ok(be32(d + base + tfp + i * 0x20 + 4), be32(d + base + tfp + i * 0x20 + 8));
            if (!good) continue;
            /* Sampler types by the fragment program's metadata offset. */
            std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> units;
            for (unsigned i = 0; i < nfp; i++) units.emplace(be32(d + base + tfp + i * 0x20), std::make_pair(0u, 0u));
            for (unsigned i = 0; i < 4u * nfp; i++) {
                const size_t r = base + ptab + 0x48 * (size_t)i;
                if (r + 0x48 > limit) break;
                auto it = units.find(be32(d + r));
                if (it == units.end()) continue;
                const uint32_t f2 = be32(d + r + 8), lists[2] = {be32(d + r + 20), be32(d + r + 56)};
                const unsigned counts[2] = {f2 & 0xFF, (f2 >> 8) & 0xFF};
                uint32_t cube = 0, volm = 0; bool bad = false;
                for (int l = 0; l < 2 && !bad; l++) {
                    if (!lists[l]) continue;
                    for (unsigned k = 0; k < counts[l] && !bad; k++) {
                        const size_t e = base + lists[l] + 16 * (size_t)k;
                        if (e + 8 > limit) { bad = true; break; }
                        const uint32_t no = be32(d + e), tw = be32(d + e + 4), u = tw & 0xFF;
                        if (!sampler_name(d, limit, base + no) || u > 15) { bad = true; break; }
                        if (tw >> 24 == 9) cube |= 1u << u; else if (tw >> 24 == 7) volm |= 1u << u;
                    }
                }
                if (!bad) it->second = {cube, volm};
            }
            for (unsigned i = 0; i < nvp; i++) {
                const size_t o = base + be32(d + base + tvp + i * 0x28), z = be32(d + base + tvp + i * 0x28 + 4);
                Found f{}; f.vp = true;
                if (!vp_words(d + o, z, f.code)) continue;
                uint32_t hh = 2166136261u;
                for (unsigned char c : f.code) hh = (hh ^ c) * 16777619u;
                f.id = hh ? hh : 1; found.push_back(std::move(f));
            }
            for (unsigned i = 0; i < nfp; i++) {
                const uint8_t* rec = d + base + tfp + i * 0x20;
                const size_t rel = be32(rec + 4), z = be32(rec + 8);
                size_t o = base + rel;
                Found f{};
                if (packed) {
                    if (!data.bytes || rel < data.split || rel - data.split >= data.bytes ||
                        !z || z % 16 || z > data.bytes - (rel - data.split)) continue;
                    o = data.offset + (rel - data.split);
                    f.track = true;
                }
                if (!fp_structure(d + o, z, f.id)) continue;
                f.code.assign((const char*)d + o, z);
                const auto& u = units[be32(rec)]; f.cube = u.first; f.vol = u.second;
                found.push_back(std::move(f));
            }
            break;
        }
    }
    if (found.empty()) return;
    std::lock_guard<std::mutex> g(cat.lk);
    for (auto& f : found) {
        Prog& p = (f.vp ? cat.vp : cat.fp)[f.id];
        if (p.code.empty()) { p.code = std::move(f.code); p.vp = f.vp; }
        p.track |= f.track; p.cube |= f.cube; p.vol |= f.vol; p.refs++;
    }
}

/* Installed update packages add loose model and course files under
 * PDIPFS/9/XX/XX. Only consider the two-level alphanumeric layout. Never
 * recurse through links or open the player's save directories. */
struct UpdateFile { std::string path; uint32_t size; };

static bool update_name(const char* p)
{
    for (int i = 0; i < 2; ++i)
        if (!(p[i] >= '0' && p[i] <= '9') && !(p[i] >= 'A' && p[i] <= 'Z')) return false;
    return !p[2];
}

static void update_files(const std::string& dir, bool leaf, std::vector<UpdateFile>& files)
{
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dir + "/*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (g_disc_stop) break;
        if (!update_name(fd.cFileName) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const std::string path = dir + "/" + fd.cFileName;
        if (!leaf && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) update_files(path, true, files);
        if (leaf && !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !fd.nFileSizeHigh &&
            fd.nFileSizeLow >= 512 && fd.nFileSizeLow <= (256u << 20))
            files.push_back({path, fd.nFileSizeLow});
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* The loose files lack GT.VOL's directory records. Index the known header
 * prefixes for 2.11's 16-bit entry indices. Validate the decoded header,
 * bounded inflation and SHDS tables before accepting a program. */
struct UpdateIndex {
    std::unordered_map<uint32_t, uint32_t> prefix;
    void init(const VolKey& key)
    {
        prefix.reserve(65536);
        for (uint32_t i = 0; i < 65536; ++i) {
            Stream st; make_stream(key, i, st);
            uint32_t v = 0; xor_stream(st, (uint8_t*)&v, sizeof v, 0);
            prefix.emplace(v, i);
        }
    }
    bool identify(const VolKey& key, const uint8_t* head, Entry& e) const
    {
        uint32_t stored; memcpy(&stored, head, 4);
        for (uint32_t magic : {0xFFF7EEC5u, 0x334C444Du, 0x42434150u}) {
            auto it = prefix.find(stored ^ magic);
            if (it == prefix.end()) continue;
            e.index = it->second;
            e.compressed = magic == 0xFFF7EEC5u;
            e.size = e.comp;
            if (e.compressed) {
                Stream st; make_stream(key, e.index, st);
                uint32_t neg; memcpy(&neg, head + 4, 4);
                xor_stream(st, (uint8_t*)&neg, 4, 4);
                e.size = 0u - neg;
                if (e.size < 64 || e.size > (512u << 20)) continue;
            }
            return true;
        }
        return false;
    }
};

/* Read every model and track pack. 0 on failure. */
bool read_disc(Volume& vol, Catalog& cat, const char* update)
{
    std::vector<uint32_t> order(vol.entries.size());
    for (uint32_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return vol.entries[a].seg < vol.entries[b].seg; });
    std::vector<UpdateFile> files;
    UpdateIndex index;
    if (*update) {
        update_files(update, false, files);
        if (!files.empty()) index.init(vol.key);
    }
    const size_t count = order.size() + files.size();
    std::atomic<long> models{0};
    g_disc_read_total = (long)count; g_disc_read_done = 0;
    std::atomic<uint32_t> next{0}; std::atomic<uint64_t> in_flight{0}, bytes{0}; std::atomic<long> failed{0};
    const uint64_t budget = 1024ull << 20;
    auto work = [&]() {
        std::vector<uint8_t> raw, out;
        for (;;) {
            if (g_disc_stop) return;
            const uint32_t k = next++;
            if (k >= count) return;
            const bool loose = k >= order.size();
            Entry e{};
            Volume file;
            uint64_t off = 0;
            if (loose) {
                const UpdateFile& f = files[k - order.size()];
                file.h = CreateFileA(f.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                e.comp = f.size;
            } else {
                e = vol.entries[order[k]];
                off = vol.data + (uint64_t)e.seg * 0x800;
            }
            const Volume& source = loose ? file : vol;
            Stream st;
            uint8_t head[4096]; const uint32_t hn = std::min<uint32_t>(e.comp, sizeof head);
            bool want = false;
            if (hn >= 16 && source.read(off, head, hn) && (!loose || index.identify(vol.key, head, e))) {
                make_stream(vol.key, e.index, st);
                xor_stream(st, head, hn, 0);
                if (e.compressed) {
                    uint32_t mg; int32_t ng; memcpy(&mg, head, 4); memcpy(&ng, head + 4, 4);
                    char peek[8] = {0};
                    if (mg == 0xFFF7EEC5u && (uint32_t)-ng == e.size) {
                        stbi__zbuf a; memset(&a, 0, sizeof a);
                        a.zbuffer = head + 8; a.zbuffer_end = head + hn;
                        stbi__do_zlib(&a, peek, sizeof peek, 0, 0);   /* fails when full; the bytes stay */
                        /* a stored deflate block writes nothing when it does not fit: decode such files in full */
                        static const char zero[8] = {0};
                        want = !memcmp(peek, "MDL3", 4) || !memcmp(peek, "PACB", 4) || !memcmp(peek, zero, 8);
                    }
                } else want = !memcmp(head, "MDL3", 4) || !memcmp(head, "PACB", 4);
            }
            if (want) {
                const uint64_t need = (uint64_t)e.comp + (e.compressed ? e.size : 0);
                for (;;) {   /* bounded memory; one entry may always run */
                    uint64_t cur = in_flight.load();
                    if ((cur == 0 || cur + need <= budget) && in_flight.compare_exchange_weak(cur, cur + need)) break;
                    Sleep(1);
                }
                raw.resize(e.comp);
                if (source.read(off, raw.data(), e.comp)) {
                    xor_stream(st, raw.data(), raw.size(), 0);
                    const uint8_t* d = raw.data(); size_t n = raw.size();
                    if (e.compressed) {
                        out.resize(e.size);
                        stbi__zbuf a; memset(&a, 0, sizeof a);
                        a.zbuffer = raw.data() + 8; a.zbuffer_end = raw.data() + raw.size();
                        if (stbi__do_zlib(&a, (char*)out.data(), (int)e.size, 0, 0) && (uint32_t)(a.zout - a.zout_start) == e.size) { d = out.data(); n = out.size(); }
                        else { d = nullptr; failed++; }
                    }
                    if (d) { scan(d, n, cat); bytes += n; if (loose) ++models; }
                } else failed++;
                in_flight -= need;
                if (raw.capacity() > (64u << 20)) { std::vector<uint8_t>().swap(raw); std::vector<uint8_t>().swap(out); }
            }
            InterlockedIncrement(&g_disc_read_done);
        }
    };
    int nt = (int)std::thread::hardware_concurrency(); nt = std::max(2, std::min(nt - 1, 12));
    std::vector<std::thread> th;
    for (int i = 0; i < nt; i++) th.emplace_back(work);
    for (auto& t : th) t.join();
    fprintf(stderr, "[disc-shaders] read %zu entries (%.1f GB of models and track packs, %ld unreadable) on %d threads\n",
            count, bytes.load() / 1e9, failed.load(), nt);
    if (*update) fprintf(stderr, "[disc-shaders] update: %ld models/packs from %zu files\n", models.load(), files.size());
    return !g_disc_stop;
}

/* The executable's own tables (menus). */
void read_image(Catalog& cat)
{
    for (int i = 0; i < 4; i += 2) if (s_img[i] && s_img[i + 1]) scan(vm_base + s_img[i], s_img[i + 1], cat);
}

/* ---- local catalog and progress marker ---- */
/* Only the present thread runs this pass. Keep the catalogue and its
 * resume cursor paired even when both targets share a cache directory. */
static const char* s_catalog_suffix = "";
std::string cache_file(bool marker)
{
    const char* dir = rsx_d3d12_backend_disc_cache_dir();
    return std::string(dir && *dir ? dir : "shadercache") +
           (marker ? "/disc-shaders" : "/disc-programs") + s_catalog_suffix +
           (marker ? "-v1.txt" : "-v1.bin");
}

const char kCatMagic[8] = {'G', 'T', '5', 'D', 'S', 'C', '0', '2'};

bool save_catalog(const std::vector<Prog>& progs, uint64_t vsize, uint32_t ident)
{
    const std::string path = cache_file(false), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(kCatMagic, 1, 8, f) == 8;
    const uint64_t hdr[2] = {vsize, ((uint64_t)ident << 32) | (uint32_t)progs.size()};
    ok = ok && fwrite(hdr, sizeof hdr, 1, f) == 1;
    for (const Prog& p : progs) {
        const uint32_t r[5] = {p.vp ? 1u : p.track ? 2u : 0u, p.cube, p.vol, p.refs, (uint32_t)p.code.size()};
        ok = ok && fwrite(r, sizeof r, 1, f) == 1 && fwrite(p.code.data(), 1, p.code.size(), f) == p.code.size();
    }
    ok = fclose(f) == 0 && ok;
    if (!ok || !MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(tmp.c_str()); return false; }
    return true;
}

bool load_catalog(std::vector<Prog>& progs, uint64_t vsize, uint32_t ident)
{
    FILE* f = fopen(cache_file(false).c_str(), "rb");
    if (!f) return false;
    char m[8]; uint64_t hdr[2]; bool ok = fread(m, 1, 8, f) == 8 && !memcmp(m, kCatMagic, 8) && fread(hdr, sizeof hdr, 1, f) == 1 &&
                                         hdr[0] == vsize && (uint32_t)(hdr[1] >> 32) == ident;
    const uint32_t n = ok ? (uint32_t)hdr[1] : 0;
    for (uint32_t i = 0; ok && i < n; i++) {
        uint32_t r[5];
        if (fread(r, sizeof r, 1, f) != 1 || r[0] > 2 || !r[4] || r[4] > (1u << 20)) {
            ok = false;
            break;
        }
        Prog p; p.vp = r[0] == 1; p.track = r[0] == 2; p.cube = r[1]; p.vol = r[2]; p.refs = r[3]; p.code.resize(r[4]);
        if (fread(&p.code[0], 1, r[4], f) != r[4]) { ok = false; break; }
        progs.push_back(std::move(p));
    }
    fclose(f);
    if (!ok) progs.clear();
    return ok && !progs.empty();
}

// FPDYN_N in the 0.6.3/0.6.4 renderer (rsx_d3d12_backend.c).
constexpr long kOldFpDynPrograms = 16384;
// Track programs sample the track's shadow map on unit 13 without projection, so the renderer only
// learned it as a per-draw shadow unit during a race and compiled those programs again (all 27 learned
// unit-13 programs in measured caches are track programs, both targets). The pass names it.
constexpr uint32_t kTrackShadowUnits = 0x2000;
static bool track_shadow_on()
{
    const char* e = getenv("GT5P_DISC_TRACK_SHADOW");
    return !(e && e[0] == '0');
}
// Bump only for a change to generated shader text or seed compatibility.
// 0.6.3 and 0.6.4 used the release number. Their renderer hashes still
// distinguish drivers, root signatures and the 0.6.4 motion-vector pass.
static std::string disc_tag(uint64_t renderer)
{
    char tag[40];
    snprintf(tag, sizeof tag, "shader1-%016llx", (unsigned long long)renderer);
    return tag;
}
static bool compatible_tag(const std::string& old, const std::string& wanted)
{
    if (old == wanted) return true;
    return wanted.compare(0, 8, "shader1-") == 0 &&
           (old == "0.6.3-" + wanted.substr(8) || old == "0.6.4-" + wanted.substr(8));
}

struct Marker { unsigned profile = 0; std::string tag; long next = 0; long total = 0; bool done = false, race = false; };

Marker read_marker()
{
    Marker mk;
    FILE* f = fopen(cache_file(true).c_str(), "r");
    if (!f) return mk;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "tag=", 4)) mk.tag = line + 4;
        else if (!strncmp(line, "profile=", 8)) mk.profile = (unsigned)strtoul(line + 8, nullptr, 10);
        else if (!strncmp(line, "next=", 5)) mk.next = atol(line + 5);
        else if (!strncmp(line, "total=", 6)) mk.total = atol(line + 6);
        else if (!strcmp(line, "done=1")) mk.done = true;
        else if (!strcmp(line, "race=1")) mk.race = true;
    }
    fclose(f);
    return mk;
}

void write_marker(const Marker& mk)
{
    const std::string path = cache_file(true), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return;
    const bool wrote = fprintf(f, "tag=%s\nnext=%ld\ntotal=%ld\nprofile=%u\n%s%s", mk.tag.c_str(), mk.next, mk.total, mk.profile,
                               mk.done ? "done=1\n" : "", mk.done && mk.race ? "race=1\n" : "") >= 0;
    if (fclose(f) == 0 && wrote) MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    else DeleteFileA(tmp.c_str());
}

/* Enter on the game's window or the page stops the pass. */
bool stop_requested()
{
    HWND fg = GetForegroundWindow(); DWORD pid = 0;
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || pid != GetCurrentProcessId()) return false;
    return (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
}

}  // namespace

extern "C" void gt5p_disc_shaders_image(uint32_t code_base, uint32_t code_size, uint32_t data_base, uint32_t data_size)
{
    s_img[0] = code_base; s_img[1] = code_size; s_img[2] = data_base; s_img[3] = data_size;
}

struct DiscPipeline { uint64_t hash, vs, ps; uint32_t state, scope; };
/* One numeric profile per executable (scripts/diag/disc_pipeline_profile.py): pipeline hashes,
 * shader lookup hashes and fixed-function state, learned from a private Monza race. */
namespace profile_v211 {
#include "gt5p_disc_pipelines.inc"
}
namespace profile_v104 {
#include "gt5p_disc_pipelines_v104.inc"
}
struct DiscProfile { const DiscPipeline* p; size_t n; const uint32_t (*states)[122]; };
static DiscProfile target_profile()
{
    if (!strcmp(GT5P_TARGET_KEY, "BCUS98114-v211"))
        return { profile_v211::kPipelines, sizeof profile_v211::kPipelines / sizeof *profile_v211::kPipelines,
                 profile_v211::kPipelineStates };
    if (!strcmp(GT5P_TARGET_KEY, "BCUS98114-v104"))
        return { profile_v104::kPipelines, sizeof profile_v104::kPipelines / sizeof *profile_v104::kPipelines,
                 profile_v104::kPipelineStates };
    return { nullptr, 0, nullptr };
}
// The numeric profiles were learned at 16:9 with 4x MSAA. For a different
// configuration verify both stages independently before hashing the new PSO.
struct DiscVariant { uint64_t key, digest, alt, alt_digest; };
static const DiscVariant kVariants[] = {
#include "gt5p_disc_variants.inc"
};
static const DiscVariant* variant(uint64_t key)
{
    const auto end = kVariants + sizeof kVariants / sizeof *kVariants;
    auto it = std::lower_bound(kVariants, end, key,
        [](const DiscVariant& v, uint64_t k) { return v.key < k; });
    return it != end && it->key == key ? it : nullptr;
}
extern "C" unsigned rsx_d3d12_backend_disc_settings();
extern "C" int rsx_d3d12_backend_disc_pipeline(uint64_t, uint64_t, uint64_t, const uint32_t*,
                                                uint64_t, uint64_t, unsigned, int, uint64_t*);

static int load_pipeline(const DiscPipeline& p, const uint32_t* state, unsigned settings, uint64_t* actual)
{
    // The captured multisampled colour/depth pairs identify scene candidates.
    // Single-sample post effects keep their original state.
    // Indices in the packed descriptor emitted by disc_pipeline_profile.py.
    constexpr int num_targets = 109, color = 110, depth = 118, sample_count = 119;
    constexpr int rgba16_unorm = 11, d24s8 = 45;
    const bool scene = state[sample_count] == 4 && state[num_targets] == 1 &&
                       state[color] == rgba16_unorm && state[depth] == d24s8;
    const bool wide = (settings & 16) != 0;
    const bool mv = scene && (settings & 32);
    const unsigned samples = scene ? (settings & 15) : state[sample_count];
    const bool rgba8 = (settings & 64) && state[color] == rgba16_unorm;
    if (!wide && !mv && !rgba8 && samples == state[sample_count])
        return rsx_d3d12_backend_disc_pipeline(p.hash, p.vs, p.ps, state, 0, 0, samples, false, actual);
    const auto v = variant(p.vs), f = variant(p.ps);
    if (!v || !f) return 0;
    return rsx_d3d12_backend_disc_pipeline(p.hash, wide ? v->alt : v->key, mv ? f->alt : f->key, state,
        wide ? v->alt_digest : v->digest, mv ? f->alt_digest : f->digest, samples, mv, actual);
}
extern "C" int rsx_d3d12_backend_disc_register(const uint64_t*, unsigned);
static bool prepare_pipelines(const char* opt, bool persist)
{
    const bool race = opt && !strcmp(opt, "2");
    const DiscProfile prof = target_profile();
    const unsigned settings = rsx_d3d12_backend_disc_settings();
    if (!opt || (!race && strcmp(opt, "1")) || !prof.n || g_disc_stop ||
        !rsx_d3d12_backend_disc_begin(0)) return false;
    const auto start = GetTickCount64();
    // Include shared recipes used in both scopes. Skip menu-only entries before any disk reads.
    std::vector<const DiscPipeline*> selected;
    for (size_t i = 0; i < prof.n; ++i)
        if (!race || (prof.p[i].scope & 2)) selected.push_back(&prof.p[i]);
    const int count = (int)selected.size();
    fprintf(stderr, "[disc-profile] %s selected %d of %zu\n", race ? "race" : "all",
            count, prof.n);
    g_disc_total = count;
    std::vector<uint64_t> loaded(count);
    g_disc_done = 0; g_disc_stage = race ? 4 : 5;
    std::atomic<int> next{0}, ok{0}, missing{0}, mismatch{0}, failed{0};
    const int nt = std::max(1, std::min((int)std::thread::hardware_concurrency() - 2, 8));
    auto work = [&]() {
        while (!g_disc_stop) {
            const int i = next++;
            if (i >= count) break;
            if (stop_requested()) { g_disc_stop = 1; break; }
            const auto& p = *selected[i];
            int r = load_pipeline(p, prof.states[p.state], settings, &loaded[i]);
            if (r == 1) ++ok;
            else if (!r) ++missing;
            else if (r == -1) ++mismatch;
            else ++failed;
            InterlockedIncrement(&g_disc_done);
        }
    };
    std::vector<std::thread> threads;
    for (int i = 1; i < nt; ++i) threads.emplace_back(work);
    work();
    for (auto& t : threads) t.join();
    fprintf(stderr, "[disc-pipelines] loaded %d missing %d mismatch %d failed %d in %llu ms on %d threads\n",
            ok.load(), missing.load(), mismatch.load(), failed.load(), GetTickCount64() - start, nt);
    if (g_disc_stop || failed || g_disc_done != count) return false;
    if (!persist) return true;
    loaded.erase(std::remove(loaded.begin(), loaded.end(), 0), loaded.end());
    if (loaded.empty()) return false;
    std::sort(loaded.begin(), loaded.end());
    loaded.erase(std::unique(loaded.begin(), loaded.end()), loaded.end());
    return rsx_d3d12_backend_disc_register(loaded.data(), (unsigned)loaded.size()) != 0;
}

/* Explicit diagnostic modes still force resident pipelines every boot.
 * The automatic path runs once, also upgrading shader-only markers. */
extern "C" void gt5p_disc_pipelines_run(void)
{
    const char* opt = getenv("GT5P_DISC_PIPELINES");
    if (opt && *opt) {
        prepare_pipelines(opt, false);
        g_disc_stage = 0;
    }
}

static void finish_race_profile(Marker& mk)
{
    const char* opt = getenv("GT5P_DISC_PIPELINES");
    // Profile revision and scene settings change independently of shader compatibility.
    const unsigned profile = 0x200u | rsx_d3d12_backend_disc_settings();
    if (!mk.done || (mk.race && mk.profile == profile) || g_disc_stop || (opt && *opt) ||
        !target_profile().n || !rsx_d3d12_backend_disc_register(nullptr, 0)) return;
    mk.race = prepare_pipelines("2", true);
    if (mk.race) { mk.profile = profile; write_marker(mk); }
    else fprintf(stderr, "[disc-profile] incomplete, will retry on next start\n");
    g_disc_stage = 0;
}

/* Present thread, before the guest starts (gt5p_present.cpp). */
extern "C" void gt5p_disc_shaders_run(void)
{
    const char* e = getenv("GT5P_DISC_SHADERS");
    const int mode = e && *e ? atoi(e) : 1;
    if (mode <= 0) return;
    if (!rsx_d3d12_backend_disc_begin(0)) return;   /* checks the renderer only */
    char update[1024] = {};
    const char* opt = getenv("GT5P_UPDATE_SHADERS");
    const bool v211 = !strcmp(GT5P_TARGET_KEY, "BCUS98114-v211");
    if (v211 && opt && !strcmp(opt, "1")) {
        if (cellfs_translate_path("/dev_hdd0/game/BCUS98114/USRDIR/PDIPFS/9", update, sizeof update) != 0)
            update[0] = 0;
        const DWORD attr = *update ? GetFileAttributesA(update) : INVALID_FILE_ATTRIBUTES;
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
            (attr & FILE_ATTRIBUTE_REPARSE_POINT)) update[0] = 0;
    }
    s_catalog_suffix = *update ? "-211-update" : v211 ? "-211" : "";
    const auto tag = disc_tag(rsx_d3d12_backend_disc_tag());
    Marker mk = read_marker();
    const bool same = mk.tag == tag;
    // The old catalog read packed fragment offsets relative to the metadata.
    // A completed compatible installation only needs the tail (see below).
    const bool tracks_only = mode == 1 && mk.done && !same && compatible_tag(mk.tag, tag);
    if (mode == 1 && same && mk.done) {
        finish_race_profile(mk);
        return;
    }
    const ULONGLONG t0 = GetTickCount64();
    g_disc_stop = 0; g_disc_stage = 1;

    Volume vol; std::string why;
    std::vector<Prog> progs;
    if (!open_volume(vol, why)) {
        fprintf(stderr, "[disc-shaders] not run: %s\n", why.c_str());
        g_disc_stage = 0; return;
    }
    fprintf(stderr, "[disc-shaders] volume: %zu entries, table %08x\n", vol.entries.size(), vol.ident);
    /* A shared cache can see two engines with different embedded SHDS tables. */
    const uint32_t catalog_id = vol.ident ^ (v211 ? 0x211u : 0u) ^ (*update ? 0x10000u : 0u);
    const bool cached = load_catalog(progs, vol.size, catalog_id);
    if (!cached) {
        Catalog cat;
        read_image(cat);
        if (!read_disc(vol, cat, update)) { g_disc_stage = 0; return; }
        for (auto& kv : cat.vp) progs.push_back(std::move(kv.second));
        for (auto& kv : cat.fp) progs.push_back(std::move(kv.second));
        /* Vertex programs first (each holds up every draw that uses it), then by how many models share a program. */
        std::stable_sort(progs.begin(), progs.end(), [](const Prog& a, const Prog& b) {
            if (a.track != b.track) return !a.track;
            if (a.vp != b.vp) return a.vp;
            if (a.refs != b.refs) return a.refs > b.refs;
            return a.code < b.code;
        });
        if (!save_catalog(progs, vol.size, catalog_id)) fprintf(stderr, "[disc-shaders] catalog not saved\n");
        fprintf(stderr, "[disc-shaders] catalog: %zu vertex and %zu fragment programs, %.1f s\n",
                cat.vp.size(), cat.fp.size(), (GetTickCount64() - t0) / 1000.0);
    } else fprintf(stderr, "[disc-shaders] catalog loaded: %zu programs\n", progs.size());

    /* Build. Seeds on every CPU but two: the guest has not started. */
    int nt = (int)std::thread::hardware_concurrency(); nt = std::max(2, std::min(nt - 2, 12));
    rsx_d3d12_backend_disc_begin(nt);
    const bool resume = cached && same && !mk.done && mk.total == (long)progs.size() && mode == 1;
    long start = resume ? std::clamp<long>(mk.next, 0, (long)progs.size()) : 0;
    if (tracks_only) {
        // 0.6.3/0.6.4 renderers kept per-draw shadow units for 16,384 fragment programs
        // a session, so a full pass built the rest (rare car parts, all tracks) without
        // them and races compiled them again. Rebuild from there; tracks come last.
        long fragments = 0;
        while (start < (long)progs.size() && !progs[start].track &&
               (progs[start].vp || fragments++ < kOldFpDynPrograms)) ++start;
        fprintf(stderr, "[disc-shaders] compatible cache: adding %ld programs from %ld\n",
                (long)progs.size() - start, start);
    }
    mk.tag = tag; mk.total = (long)progs.size(); mk.done = false; mk.race = false;
    // Show remaining work on a top-up or resume, keeping the on-disk cursor absolute.
    g_disc_total = (long)progs.size() - start; g_disc_done = 0; g_disc_stage = 2;
    const ULONGLONG t1 = GetTickCount64();
    long i = start, rejected = 0;
    const bool track_shadow = track_shadow_on();
    for (; i < (long)progs.size(); i++) {
        if (stop_requested()) g_disc_stop = 1;
        if (g_disc_stop) break;
        const Prog& p = progs[i];
        const int ok = p.vp ? rsx_d3d12_backend_disc_vp((const unsigned char*)p.code.data(), (unsigned)p.code.size())
                            : rsx_d3d12_backend_disc_fp((const unsigned char*)p.code.data(), (unsigned)p.code.size(), p.cube,
                                                        p.vol | (p.track && track_shadow ? kTrackShadowUnits << 16 : 0u));
        if (!ok) rejected++;
        g_disc_done = i + 1 - start;
        long long seeded; rsx_d3d12_backend_disc_progress(nullptr, nullptr, &seeded); g_disc_seeded = seeded;
        if (!(i % 256)) { mk.next = std::max(start, i - 1024); write_marker(mk); }
    }
    g_disc_stage = 3;
    rsx_d3d12_backend_disc_end();
    { long long seeded; rsx_d3d12_backend_disc_progress(nullptr, nullptr, &seeded); g_disc_seeded = seeded; }
    mk.next = i; mk.done = i >= (long)progs.size();
    write_marker(mk);
    finish_race_profile(mk);
    fprintf(stderr, "[disc-shaders] %s: programs %ld-%ld of %zu, rejected %ld, build %.1f s, total %.1f s\n",
            mk.done ? "finished" : "stopped (continues at the next start)", start, i, progs.size(), rejected,
            (GetTickCount64() - t1) / 1000.0, (GetTickCount64() - t0) / 1000.0);
    /* "At next start" is a one-off: back to "when needed". */
    if (mode == 2 && mk.done && gt5p_settings_enabled() && gt5p_settings_file().disc_shaders == 2) {
        Gt5pSettings s = gt5p_settings_file(); s.disc_shaders = 1; gt5p_settings_store(s);
    }
    g_disc_stage = 0;
}
