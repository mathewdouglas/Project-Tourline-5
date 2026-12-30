/*
 * Bounded complete-operation fixture capturer for W6 (b0173BF00) on 01.04.
 *
 * Activated ONLY when GT5P_W6_FIXTURE=<start_s>,<count>,<dir> is set (default OFF).
 * When off, g_ps3_mfc_trace remains NULL and every hook exits on one bool check.
 *
 * Binary format (little-endian host structs, magic "W6FX", version 1):
 *   FixtureHeader (128 bytes)
 *   init_ls[262144]
 *   init_gpr[128 * 16]
 *   MfcOpRecord[num_ops], each:
 *     MfcOpHeader (32 bytes) + payload[payload_bytes]
 *   final_ls[262144]
 *   final_gpr[128 * 16]
 */
#include "gt5p_w6_fixture.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ps3emu/chainrec.h"
#include "../spu/spu_context.h"

namespace {

constexpr uint32_t kFixtureMagic   = 0x58463657u; /* "W6FX" */
constexpr uint32_t kFixtureVersion = 1u;
constexpr uint32_t kMaxJobBytes    = 8u * 1024u * 1024u;
uint64_t           kMaxTotalBytes  = 32ull * 1024ull * 1024ull; /* with GT5P_W6_FIXTURE_EA: 256 MiB */
constexpr uint32_t kW6SourceEa     = 0x0173BF00u;

struct FixtureHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t job_seq;
    uint32_t wws_slot;
    uint32_t hd_q;
    uint32_t job_idx;
    uint32_t desc_ea;
    uint32_t desc_size;
    int32_t  body_img;
    uint32_t body_src_ea;
    uint32_t tok;
    uint32_t init_pc;
    uint32_t init_image_id;
    uint32_t init_int_enable;
    uint32_t init_event_mask;
    uint32_t final_pc;
    uint32_t num_ops;
    uint32_t truncated;
    uint64_t qpc_freq;
    uint64_t qpc_start;
    uint64_t qpc_end;
    uint64_t thread_cpu_ns;
    uint32_t reserved[6];
};
static_assert(sizeof(FixtureHeader) == 128, "FixtureHeader must be 128 bytes");

struct MfcOpHeader {
    uint32_t seq;
    uint32_t cmd;
    uint32_t lsa;
    uint32_t ea;
    uint32_t size;
    uint32_t tag;
    uint32_t atomic_stat;
    uint32_t payload_bytes;
};
static_assert(sizeof(MfcOpHeader) == 32, "MfcOpHeader must be 32 bytes");

std::atomic<int>   s_armed{0};
std::atomic<void*> s_active_ctx{nullptr};

double   s_start_s = 0.0;
uint32_t s_target_count = 0;
uint32_t s_captured_count = 0;
/* GT5P_W6_FIXTURE_EA=<hex,hex,...>: jobs of these programs instead (address of the program), the wanted number of
 * each, in a folder of its own. */
uint32_t s_ea[24] = {kW6SourceEa};
uint32_t s_ea_count[24];
uint32_t s_ea_n = 1, s_ea_cur = 0;
bool     s_ea_list = false;
uint64_t s_total_bytes_written = 0;
int      s_w5_only = 0;
uint32_t s_hdr_size = 0;
char     s_out_dir[512] = "scratch/pv/w6_fixtures";

struct JobCapture {
    FixtureHeader hdr{};
    uint8_t init_ls[262144]{};
    uint8_t init_gpr[128 * 16]{};
    uint8_t final_ls[262144]{};
    uint8_t final_gpr[128 * 16]{};
    std::vector<uint8_t> ops_blob;
    uint32_t op_seq = 0;
    uint32_t w5_pushes = 0;
    uint64_t thread_cpu_start_100ns = 0;
    /* Staged pre-op buffer for PUTLLC/PUTLLUC or list elements */
    uint8_t  pre_atom_buf[128]{};
    uint32_t pre_atom_lsa = 0;
    uint32_t pre_atom_ea = 0;
    uint32_t pre_atom_cmd = 0;
    bool     has_pre_atom = false;
    std::vector<uint32_t> pre_list_words; /* pairs of (size_and_flags, eal) */
};

JobCapture* s_cap = nullptr;

inline uint64_t qpc_now() {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (uint64_t)q.QuadPart;
}

inline uint64_t thread_cpu_100ns() {
    FILETIME c, e, k, u;
    if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return 0;
    uint64_t kk = ((uint64_t)k.dwHighDateTime << 32) | k.dwLowDateTime;
    uint64_t uu = ((uint64_t)u.dwHighDateTime << 32) | u.dwLowDateTime;
    return kk + uu;
}

inline uint32_t ls_u32_be(const uint8_t* ls, uint32_t addr) {
    uint32_t a = addr & 0x3FFFCu;
    return ((uint32_t)ls[a] << 24) | ((uint32_t)ls[a + 1] << 16) |
           ((uint32_t)ls[a + 2] << 8) | (uint32_t)ls[a + 3];
}

void append_op(JobCapture* cap, uint32_t cmd, uint32_t lsa, uint32_t ea,
               uint32_t size, uint32_t tag, uint32_t atomic_stat,
               const uint8_t* payload, uint32_t payload_bytes) {
    if (cap->ops_blob.size() + sizeof(MfcOpHeader) + payload_bytes > kMaxJobBytes) {
        cap->hdr.truncated = 1u;
        return;
    }
    MfcOpHeader h{};
    h.seq = cap->op_seq++;
    h.cmd = cmd;
    h.lsa = lsa;
    h.ea = ea;
    h.size = size;
    h.tag = tag;
    h.atomic_stat = atomic_stat;
    h.payload_bytes = payload_bytes;
    const size_t off = cap->ops_blob.size();
    cap->ops_blob.resize(off + sizeof(MfcOpHeader) + payload_bytes);
    std::memcpy(cap->ops_blob.data() + off, &h, sizeof(MfcOpHeader));
    if (payload && payload_bytes) {
        std::memcpy(cap->ops_blob.data() + off + sizeof(MfcOpHeader), payload, payload_bytes);
    }
    cap->hdr.num_ops++;
}

void record_list_elements(JobCapture* cap, const uint8_t* ls, uint32_t cmd,
                          uint32_t dest_lsa, uint32_t tag,
                          const std::vector<uint32_t>& words) {
    const uint32_t base_cmd = cmd & ~0x04u;
    const size_t n = words.size() / 2;
    uint32_t cur_lsa = dest_lsa & 0x3FFFFu;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t sf = words[i * 2];
        const uint32_t eal = words[i * 2 + 1];
        const uint32_t xfer_size = sf & 0x7FFFu;
        const bool stall_notify = (sf >> 31) != 0;
        if (xfer_size) {
            const uint32_t transfer_lsa = ((cur_lsa & ~15u) | (eal & 15u)) & 0x3FFFFu;
            uint8_t tmp[16384];
            const uint32_t ncpy = xfer_size <= sizeof(tmp) ? xfer_size : (uint32_t)sizeof(tmp);
            for (uint32_t k = 0; k < ncpy; ++k) {
                tmp[k] = ls[(transfer_lsa + k) & 0x3FFFFu];
            }
            append_op(cap, base_cmd | 0x100u /* list-expanded flag */,
                      transfer_lsa, eal, xfer_size, tag, 0u, tmp, ncpy);
            cur_lsa = ((cur_lsa & ~15u) + ((xfer_size + 15u) & ~15u)) & 0x3FFFFu;
        }
        if (stall_notify) break;
    }
}

void w6_mfc_trace(void* vctx, int phase, uint32_t cmd,
                  uint32_t lsa, uint32_t ea, uint32_t size,
                  uint32_t tag, uint32_t atomic_stat) {
    if (vctx != s_active_ctx.load(std::memory_order_acquire)) return;
    JobCapture* cap = s_cap;
    if (!cap) return;
    const spu_context* ctx = (const spu_context*)vctx;
    const uint8_t* ls = ctx->ls;

    const bool is_plain_put = (cmd == 0x20u || cmd == 0x21u || cmd == 0x22u);
    const bool is_plain_get = (cmd == 0x40u || cmd == 0x41u || cmd == 0x42u);
    const bool is_list_put  = (cmd == 0x24u || cmd == 0x25u || cmd == 0x26u);
    const bool is_list_get  = (cmd == 0x44u || cmd == 0x45u || cmd == 0x46u);
    const bool is_getllar   = (cmd == 0xD0u);
    const bool is_putll     = (cmd == 0xB4u || cmd == 0xB0u || cmd == 0xB8u);

    if (phase == 0) {
        if (is_plain_put) {
            uint8_t tmp[16384];
            const uint32_t ncpy = size <= sizeof(tmp) ? size : (uint32_t)sizeof(tmp);
            const uint32_t base = lsa & 0x3FFFFu;
            for (uint32_t k = 0; k < ncpy; ++k) tmp[k] = ls[(base + k) & 0x3FFFFu];
            append_op(cap, cmd, base, ea, size, tag, 0u, tmp, ncpy);
        } else if (is_list_put || is_list_get) {
            const uint32_t num_el = (size / 8u) <= 2048u ? (size / 8u) : 2048u;
            cap->pre_list_words.resize(num_el * 2u);
            const uint32_t list_lsa = ea & 0x3FFFFu;
            for (uint32_t i = 0; i < num_el; ++i) {
                cap->pre_list_words[i * 2u]     = ls_u32_be(ls, list_lsa + i * 8u);
                cap->pre_list_words[i * 2u + 1] = ls_u32_be(ls, list_lsa + i * 8u + 4u);
            }
            if (is_list_put) {
                record_list_elements(cap, ls, cmd, lsa, tag, cap->pre_list_words);
            }
        } else if (is_putll) {
            const uint32_t base = lsa & 0x3FF80u;
            std::memcpy(cap->pre_atom_buf, ls + base, 128);
            cap->pre_atom_lsa = base;
            cap->pre_atom_ea  = ea & ~127u;
            cap->pre_atom_cmd = cmd;
            cap->has_pre_atom = true;
        }
    } else {
        if (is_plain_get) {
            uint8_t tmp[16384];
            const uint32_t ncpy = size <= sizeof(tmp) ? size : (uint32_t)sizeof(tmp);
            const uint32_t base = lsa & 0x3FFFFu;
            for (uint32_t k = 0; k < ncpy; ++k) tmp[k] = ls[(base + k) & 0x3FFFFu];
            append_op(cap, cmd, base, ea, size, tag, 0u, tmp, ncpy);
        } else if (is_list_get) {
            record_list_elements(cap, ls, cmd, lsa, tag, cap->pre_list_words);
        } else if (is_getllar) {
            const uint32_t base = lsa & 0x3FF80u;
            append_op(cap, cmd, base, ea & ~127u, 128u, tag, atomic_stat, ls + base, 128u);
        } else if (is_putll && cap->has_pre_atom) {
            if (cap->pre_atom_ea == 0x01AC1600u && atomic_stat == 0u) cap->w5_pushes++;
            append_op(cap, cap->pre_atom_cmd, cap->pre_atom_lsa, cap->pre_atom_ea,
                      128u, tag, atomic_stat, cap->pre_atom_buf, 128u);
            cap->has_pre_atom = false;
        } else if (!is_plain_put && !is_list_put) {
            append_op(cap, cmd, lsa, ea, size, tag, atomic_stat, nullptr, 0u);
        }
    }
}

void write_manifest() {
    char path[600];
    std::snprintf(path, sizeof(path), "%s/manifest.json", s_out_dir);
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "{\n  \"version\": %u,\n  \"target_count\": %u,\n  \"captured_count\": %u,\n  \"total_bytes\": %llu,\n  \"budget_bytes\": %llu\n}\n",
                 kFixtureVersion, s_target_count, s_captured_count,
                 (unsigned long long)s_total_bytes_written,
                 (unsigned long long)kMaxTotalBytes);
    std::fclose(f);
}

DWORD WINAPI fixture_arm_thread(LPVOID) {
    DWORD rem_ms = (DWORD)(s_start_s * 1000.0);
    while (rem_ms > 0) {
        DWORD step = rem_ms > 100u ? 100u : rem_ms;
        Sleep(step);
        rem_ms -= step;
    }
    CreateDirectoryA(s_out_dir, nullptr);
    s_cap = new JobCapture();
    s_cap->ops_blob.reserve(2u * 1024u * 1024u);
    g_ps3_mfc_trace = w6_mfc_trace;
    s_armed.store(1, std::memory_order_release);
    fprintf(stderr, "[w6-fixture] armed at %.1f s: target=%u jobs, dir=%s, budget=%u MiB\n",
            s_start_s, s_target_count, s_out_dir, (unsigned)(kMaxTotalBytes / (1024u * 1024u)));
    return 0;
}

} // namespace

extern "C" {

void gt5p_w6_fixture_init(void) {
    const char* env = std::getenv("GT5P_W6_FIXTURE");
    if (!env || !env[0] || env[0] == '0') return;
    double st = 0.0;
    unsigned cnt = 0;
    char dir[512] = "";
    int n = std::sscanf(env, "%lf,%u,%511[^\r\n]", &st, &cnt, dir);
    if (n < 2 || cnt == 0 || cnt > 32u) return;
    s_start_s = st;
    s_target_count = cnt;
    const char* w5o = std::getenv("GT5P_W6_FIXTURE_W5_ONLY");
    s_w5_only = (w5o && w5o[0] == '1') ? 1 : 0;
    const char* hs = std::getenv("GT5P_W6_FIXTURE_HDR"); /* hex bytes, e.g. C00 */
    s_hdr_size = hs ? (uint32_t)std::strtoul(hs, nullptr, 16) : 0u;
    if (n >= 3 && dir[0]) {
        std::snprintf(s_out_dir, sizeof(s_out_dir), "%s", dir);
    }
    if (const char* e = std::getenv("GT5P_W6_FIXTURE_EA")) {
        s_ea_n = 0;
        for (char* end; s_ea_n < 24u; e = end + 1) {
            const uint32_t v = (uint32_t)std::strtoul(e, &end, 16);
            if (end == e) break;
            s_ea[s_ea_n++] = v;
            char sub[600];
            std::snprintf(sub, sizeof(sub), "%s/%08X", s_out_dir, v);
            CreateDirectoryA(s_out_dir, nullptr); CreateDirectoryA(sub, nullptr);
            if (*end != ',') break;
        }
        s_ea_list = true;
        s_target_count = cnt * s_ea_n;
        kMaxTotalBytes = 256ull * 1024ull * 1024ull;
    }
    HANDLE h = CreateThread(nullptr, 0, fixture_arm_thread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

void gt5p_w6_fixture_on_body_start(spu_context* ctx, int cur_wid,
                                   uint32_t wws_slot, uint32_t hd_q,
                                   uint32_t job_idx, uint32_t desc_ea,
                                   uint32_t desc_size, int32_t body_img,
                                   uint32_t body_src_ea, uint32_t tok) {
    if (__builtin_expect(s_armed.load(std::memory_order_acquire) == 0, 1)) return;
    uint32_t which = 0;
    if (!s_ea_list) {
        if (cur_wid != 6 || body_src_ea != kW6SourceEa) return;
    } else {
        while (which < s_ea_n && s_ea[which] != body_src_ea) which++;
        if (which == s_ea_n || s_ea_count[which] >= s_target_count / s_ea_n) return;
    }
    if (s_hdr_size) { /* only jobs whose model-header input DMA has this size */
        const uint32_t eb = 0xEB0u + wws_slot * 256u;
        if (wws_slot >= 3u || ((ls_u32_be(ctx->ls, eb + 8u) >> 4) & 0xFFF00u) != s_hdr_size) return;
    }
    void* expected = nullptr;
    if (!s_active_ctx.compare_exchange_strong(expected, ctx, std::memory_order_acq_rel)) return;
    if (s_captured_count >= s_target_count || s_total_bytes_written >= kMaxTotalBytes) {
        s_active_ctx.store(nullptr, std::memory_order_release);
        return;
    }

    s_ea_cur = which;
    JobCapture* cap = s_cap;
    std::memset(&cap->hdr, 0, sizeof(cap->hdr));
    cap->ops_blob.clear();
    cap->op_seq = 0;
    cap->w5_pushes = 0;
    cap->has_pre_atom = false;

    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    cap->hdr.magic = kFixtureMagic;
    cap->hdr.version = kFixtureVersion;
    cap->hdr.job_seq = s_captured_count;
    cap->hdr.wws_slot = wws_slot;
    cap->hdr.hd_q = hd_q;
    cap->hdr.job_idx = job_idx;
    cap->hdr.desc_ea = desc_ea;
    cap->hdr.desc_size = desc_size;
    cap->hdr.body_img = body_img;
    cap->hdr.body_src_ea = body_src_ea;
    cap->hdr.tok = tok;
    cap->hdr.init_pc = ctx->pc;
    cap->hdr.init_image_id = (uint32_t)ctx->image_id;
    cap->hdr.init_int_enable = ctx->int_enable;
    cap->hdr.init_event_mask = ctx->event_mask;
    cap->hdr.qpc_freq = (uint64_t)freq.QuadPart;
    cap->hdr.qpc_start = qpc_now();
    cap->thread_cpu_start_100ns = thread_cpu_100ns();

    std::memcpy(cap->init_ls, ctx->ls, 262144);
    std::memcpy(cap->init_gpr, ctx->gpr, 128 * 16);
}

void gt5p_w6_fixture_on_body_end(spu_context* ctx, int cur_wid,
                                 uint32_t wws_slot, uint32_t tok) {
    (void)cur_wid; (void)wws_slot; (void)tok;
    if (__builtin_expect(s_active_ctx.load(std::memory_order_acquire) != ctx, 1)) return;

    JobCapture* cap = s_cap;
    if (s_w5_only && cap->w5_pushes == 0u) {
        s_active_ctx.store(nullptr, std::memory_order_release);
        return;
    }
    cap->hdr.qpc_end = qpc_now();
    const uint64_t cpu1 = thread_cpu_100ns();
    cap->hdr.thread_cpu_ns = (cpu1 >= cap->thread_cpu_start_100ns)
                                 ? (cpu1 - cap->thread_cpu_start_100ns) * 100ull
                                 : 0ull;
    cap->hdr.final_pc = ctx->pc;
    std::memcpy(cap->final_ls, ctx->ls, 262144);
    std::memcpy(cap->final_gpr, ctx->gpr, 128 * 16);

    const uint64_t fbytes = (uint64_t)sizeof(cap->hdr) + sizeof(cap->init_ls) +
                            sizeof(cap->init_gpr) + cap->ops_blob.size() +
                            sizeof(cap->final_ls) + sizeof(cap->final_gpr);
    if (s_total_bytes_written + fbytes > kMaxTotalBytes) {
        fprintf(stderr,
                "[w6-fixture] budget reached before write (%llu + %llu > %llu B); disarming without overshoot\n",
                (unsigned long long)s_total_bytes_written, (unsigned long long)fbytes,
                (unsigned long long)kMaxTotalBytes);
        s_armed.store(0, std::memory_order_release);
        g_ps3_mfc_trace = nullptr;
        write_manifest();
        s_active_ctx.store(nullptr, std::memory_order_release);
        return;
    }

    char path[600];
    if (s_ea_list) std::snprintf(path, sizeof(path), "%s/%08X/w6_job_%02u.bin", s_out_dir, s_ea[s_ea_cur], s_ea_count[s_ea_cur]);
    else std::snprintf(path, sizeof(path), "%s/w6_job_%02u.bin", s_out_dir, cap->hdr.job_seq);
    FILE* f = std::fopen(path, "wb");
    bool io_ok = false;
    if (f) {
        io_ok = (std::fwrite(&cap->hdr, 1, sizeof(cap->hdr), f) == sizeof(cap->hdr)) &&
                (std::fwrite(cap->init_ls, 1, sizeof(cap->init_ls), f) == sizeof(cap->init_ls)) &&
                (std::fwrite(cap->init_gpr, 1, sizeof(cap->init_gpr), f) == sizeof(cap->init_gpr)) &&
                (cap->ops_blob.empty() || std::fwrite(cap->ops_blob.data(), 1, cap->ops_blob.size(), f) == cap->ops_blob.size()) &&
                (std::fwrite(cap->final_ls, 1, sizeof(cap->final_ls), f) == sizeof(cap->final_ls)) &&
                (std::fwrite(cap->final_gpr, 1, sizeof(cap->final_gpr), f) == sizeof(cap->final_gpr)) &&
                (std::fflush(f) == 0);
        if (std::fclose(f) != 0) io_ok = false;
    }
    if (!io_ok) {
        std::remove(path);
        fprintf(stderr, "[w6-fixture] IO ERROR writing %s (removed partial file)\n", path);
        s_active_ctx.store(nullptr, std::memory_order_release);
        return;
    }
    s_total_bytes_written += fbytes;

    const double wall_us = (double)(cap->hdr.qpc_end - cap->hdr.qpc_start) * 1e6 / (double)cap->hdr.qpc_freq;
    fprintf(stderr,
            "[w6-fixture] captured %s: desc_ea=0x%08X size=%u ops=%u trunc=%u wall=%.1f us cpu=%.1f us file=%.1f KiB\n",
            path, cap->hdr.desc_ea, cap->hdr.desc_size, cap->hdr.num_ops, cap->hdr.truncated,
            wall_us, (double)cap->hdr.thread_cpu_ns / 1000.0, (double)fbytes / 1024.0);

    s_captured_count++;
    s_ea_count[s_ea_cur]++;
    if (s_captured_count >= s_target_count || s_total_bytes_written >= kMaxTotalBytes) {
        s_armed.store(0, std::memory_order_release);
        g_ps3_mfc_trace = nullptr;
        write_manifest();
        fprintf(stderr, "[w6-fixture] complete: %u/%u jobs, total=%.2f MiB (disarmed)\n",
                s_captured_count, s_target_count, (double)s_total_bytes_written / (1024.0 * 1024.0));
    }
    s_active_ctx.store(nullptr, std::memory_order_release);
}

} // extern "C"
