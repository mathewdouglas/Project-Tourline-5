/* The game's packed files and textures, unpacked by the PC at once.
 *
 * The game unpacks (deflate) in two places, as a PS3 had to:
 *  - a track's textures and models, while it loads and while driving: a thread hands each piece of up to 64 KB to an SPU
 *    program and looks every half millisecond whether it is done. The call that fills in the job and sends it off is
 *    hooked (gt5p_unpack_piece): the piece is unpacked here instead, the job's word says done, and the thread goes on.
 *  - everything else (cars, pages, scripts): a routine of its own on whichever thread has read the file (gt5p_unpack_file).
 * Deflate has one answer, so the bytes are the same. A stream this does not take goes the game's own way.
 *
 * The idea, the rules and the decoder come from gt5-recomp (MIT, MormonFTP-hub; third_party_notices/gt5-recomp-LICENSE.txt),
 * gt5_unpack.cpp. The functions were found again in 01.04 and 02.11: "unpack" in config/targets.json, with the place of the
 * job's block, which differs.
 *
 * GT5P_UNPACK=1 (default) on, 0 the game's own way, 2 both, compared byte for byte (tests; the game's bytes stay).
 * scripts/test/unpack.py after any change. */
#ifdef GT5P_UNPACK_ADDRS
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <memory>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_inflate.h"
#include "gt5p_script_patch.h"
#include "gt5p_vm_check.h"

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern const func_entry function_table[];
extern const uint64_t function_table_count;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern uint8_t* vm_base;
void vm_write32(uint64_t, uint32_t);
int spu_coh_is_reserved(uint32_t ea);
}

namespace {
constexpr uint32_t kAddr[3] = { GT5P_UNPACK_ADDRS };   /* the job's start, where its block hangs, the processor's own routine */
constexpr uint32_t kMark = 0xFFF7EEC5u;                /* a packed file: this, minus its size (both little-endian), the stream */
constexpr uint32_t kRuns = 0xFFFDFAACu;                /* the job's word while the SPU works; 1 when it has unpacked everything */
constexpr uint32_t kPiece = 96 * 1024;                 /* the game's largest is 64 KB */
constexpr uint32_t kTop = 0xE0000000u;                 /* above it is nothing the game loads into */
thread_local int t_pass;                               /* the hook has called this function itself: let it run */

int mode() {
    static const int m = [] { const char* e = getenv("GT5P_UNPACK"); return e && *e ? atoi(e) : 1; }();
    return m;
}
uint32_t be(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return _byteswap_ulong(v); }
uint32_t le(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return v; }
/* What of [ea, ea + n) is there from its start on. */
uint32_t there(uint32_t ea, uint64_t n) {
    if (ea < 0x10000u || ea >= kTop) return 0;
    const uint64_t end = ea + n < kTop ? ea + n : kTop;
    uint64_t a = ea;
    while (a < end) {
        uint64_t next = (a & ~0xFFFFull) + 0x10000u;
        if (next > end) next = end;
        if (!gt5p_vm::readable(vm_base, (uint32_t)a, (uint32_t)(next - a))) break;
        a = next;
    }
    return (uint32_t)(a - ea);
}
double now_ms() {
    static const double per = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000.0 / (double)f.QuadPart; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * per;
}

struct Sum { std::atomic<unsigned> n{0}, no{0}, wrong{0}; std::atomic<unsigned long long> in{0}, out{0}, us{0}, game_us{0}; } s_sum[2];
std::atomic<unsigned long long> s_last{0};
/* One line for what was unpacked before a pause of two seconds: a load. */
void account() {
    const unsigned long long t = GetTickCount64(), before = s_last.exchange(t);
    if (!before || t - before < 2000) return;
    static std::atomic<int> lines{0};
    if (s_sum[0].n + s_sum[1].n < 20 || lines++ >= 60) return;
    for (int k = 0; k < 2; k++) {
        Sum& s = s_sum[k];
        const unsigned n = s.n.exchange(0), no = s.no.exchange(0), wrong = s.wrong.exchange(0);
        const double in = (double)s.in.exchange(0) / 1048576.0, out = (double)s.out.exchange(0) / 1048576.0;
        const double ms = (double)s.us.exchange(0) / 1000.0, game = (double)s.game_us.exchange(0) / 1000.0;
        if (!n && !no) continue;
        fprintf(stderr, "[unpack] %u %s, %.1f MB into %.1f, %.0f ms", n, k ? "files" : "pieces", in, out, ms);
        if (mode() == 2) fprintf(stderr, "; the game's own way %.0f ms, %u differ", game, wrong);
        fprintf(stderr, no ? "; %u left to the game\n" : "\n", no);
    }
}

/* n: the packed bytes at most. size: the room, 0 = what the header says. The bytes made, or -1: nothing is known about `to` then. */
long long unpack(uint32_t src, uint64_t n, uint32_t dst, uint64_t size, bool header, uint8_t* to, size_t* used) {
    n = there(src, n);
    if (header) {
        if (n < 9 || le(src) != kMark) return -1;                 /* (the game's routine knows gzip files too) */
        const int32_t minus = (int32_t)le(src + 4);
        if (minus >= 0 || (size && size != (uint64_t)-(int64_t)minus)) return -1;
        size = (uint64_t)-(int64_t)minus;
        src += 8;
        n -= 8;
    }
    if (!n || !size || size > 0x10000000u || dst < 0x10000u || dst + size > kTop) return -1;
    if (src < dst + size && dst < src + n) return -1;             /* in place: the game's order of reads and writes counts */
    static thread_local std::unique_ptr<gt5p_inflate> work;
    if (!work) work.reset(new gt5p_inflate);
    if (!to) {
        /* A line an SPU has reserved has to be written its way; the game's data is in none. */
        for (uint64_t a = dst & ~127u; a < dst + size; a += 128) if (spu_coh_is_reserved((uint32_t)a)) return -1;
        to = vm_base + dst;
    }
    const long long made = work->run(vm_base + src, (size_t)n, to, (size_t)size, used);
    return header && made != (long long)size ? -1 : made;
}

void lifted(int which, ppu_context* ctx) {
    static void (*const fn[2])(ppu_context*) = {
        [] { for (uint64_t i = 0; i < function_table_count; i++) if (function_table[i].addr == kAddr[0]) return function_table[i].func; return (void (*)(ppu_context*))nullptr; }(),
        [] { for (uint64_t i = 0; i < function_table_count; i++) if (function_table[i].addr == kAddr[2]) return function_table[i].func; return (void (*)(ppu_context*))nullptr; }() };
    if (!fn[which]) { fprintf(stderr, "[unpack] function %08X is not in the table\n", kAddr[which * 2]); abort(); }
    t_pass = which + 1;
    fn[which](ctx);
    while (g_trampoline_fn) { void (*t)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; t(ctx); }
}
void differs(const char* what, uint32_t src, uint32_t dst, long long made, const uint8_t* ours) {
    static std::atomic<int> lines{0};
    if (lines++ >= 20) return;
    long long at = 0;
    while (at < made && ours[at] == vm_base[dst + at]) at++;
    fprintf(stderr, "[unpack] DIFFERENT: %s %08X to %08X, %lld bytes, the first at %lld\n", what, src, dst, made, at);
}
/* The largest a file may unpack to in the compared mode. */
uint64_t file_size(uint32_t src) { const int32_t minus = (int32_t)le(src + 4); return minus < 0 ? (uint64_t)-(int64_t)minus : 0; }
}

/* r3 the job, r4 where to, r5 the room there (-1: not said), r6 the packed bytes, r7 how many, r8 1: with the header. Returns 1 in r3. */
extern "C" int gt5p_unpack_piece(void* c) {
    ppu_context* const ctx = (ppu_context*)c;
    if (t_pass == 1) { t_pass = 0; return 0; }
    if (!mode() || !vm_base) return 0;
    const uint32_t obj = (uint32_t)ctx->gpr[3], dst = (uint32_t)ctx->gpr[4], src = (uint32_t)ctx->gpr[6];
    const int32_t room = (int32_t)ctx->gpr[5], n = (int32_t)ctx->gpr[7];
    const bool header = (ctx->gpr[8] & 0xFF) != 0;
    if (!there(obj, 8)) return 0;
    const uint32_t job = be(obj + 4);
    if (there(job, kAddr[1] + 4) < kAddr[1] + 4) return 0;
    const uint32_t block = be(job + kAddr[1]);
    if (there(block, 8) < 8) return 0;
    const uint32_t word = be(block + 4);
    account();
    Sum& s = s_sum[0];
    if (there(word, 4) < 4 || n <= 0 || (uint32_t)n > kPiece || (!header && room <= 0)) { s.no++; return 0; }
    std::unique_ptr<uint8_t[]> copy;
    if (mode() == 2) copy.reset(new uint8_t[room > 0 ? (size_t)room : header && there(src, 8) == 8 ? (size_t)(file_size(src) & 0x0FFFFFFFu) : 1]);
    size_t used = 0;
    const double t0 = now_ms();
    const long long made = unpack(src, (uint32_t)n, dst, room > 0 ? (uint32_t)room : 0, header, copy.get(), &used);
    const double t1 = now_ms();
    if (made < 0) { s.no++; return 0; }
    s.n++;
    s.in += used;
    s.out += (unsigned long long)made;
    s.us += (unsigned long long)((t1 - t0) * 1000.0);
    if (copy) {
        lifted(0, ctx);
        while (be(word) == kRuns && now_ms() - t1 < 5000.0) SwitchToThread();
        s.game_us += (unsigned long long)((now_ms() - t1) * 1000.0);
        if (be(word) != 1 || memcmp(copy.get(), vm_base + dst, (size_t)made)) {
            s.wrong++;
            if (be(word) != 1) fprintf(stderr, "[unpack] the job's word is %08X, not 1\n", be(word));
            else differs("piece", src, dst, made, copy.get());
        }
        return 1;
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);
    vm_write32(word, 1);
    ctx->gpr[3] = 1;
    return 1;
}

/* r3 the routine's notes on the caller's stack (nobody reads them afterwards), r4 where to, r5 the packed bytes, r6 1: with the
 * header. It does not say how many packed bytes there are: the stream has an end. */
extern "C" int gt5p_unpack_file(void* c) {
    ppu_context* const ctx = (ppu_context*)c;
    if (t_pass == 2) { t_pass = 0; return 0; }
    if (!mode() || !vm_base) return 0;
    const uint32_t dst = (uint32_t)ctx->gpr[4], src = (uint32_t)ctx->gpr[5];
    if (!(ctx->gpr[6] & 0xFF) || there(src, 9) < 9 || le(src) != kMark) return 0;
    const uint64_t size = file_size(src);
    account();
    Sum& s = s_sum[1];
    if (!size || size > 0x10000000u) { s.no++; return 0; }
    std::unique_ptr<uint8_t[]> copy;
    if (mode() == 2) copy.reset(new uint8_t[(size_t)size]);
    size_t used = 0;
    const double t0 = now_ms();
    const long long made = unpack(src, size * 9 / 8 + 4096, dst, 0, true, copy.get(), &used);   /* a stream is never larger */
    const double t1 = now_ms();
    if (made < 0) { s.no++; return 0; }
    s.n++;
    s.in += used;
    s.out += (unsigned long long)made;
    s.us += (unsigned long long)((t1 - t0) * 1000.0);
    if (copy) {
        lifted(1, ctx);
        s.game_us += (unsigned long long)((now_ms() - t1) * 1000.0);
        if (memcmp(copy.get(), vm_base + dst, (size_t)made)) { s.wrong++; differs("file", src, dst, made, copy.get()); }
    }
    gt5p_script_patch(vm_base + dst, (size_t)made);
    return 1;
}
#endif
