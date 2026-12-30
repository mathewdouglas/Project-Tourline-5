/* Hands the game its menu scripts with our changes in them (gt5p_script_patch.cpp has the changes).
 *
 * The game does not unpack a script into one piece of memory: its loader reads it from a stream, a few bytes at a time,
 * and the stream unpacks 4 KB when it runs out. So the stream's read is hooked. When a new stream's first bytes are a
 * script's, the rest is read here with the game's own function, changed, and handed out from our copy. Every other stream
 * goes the game's way.
 *
 * The rest must not be a byte more than the script: the stream says 4096 even for a last piece of 100 bytes, and one asked
 * for more after its last piece waits forever for the thread that unpacks. A script says itself where it ends, so it is
 * followed while it comes in (gt5p_script_length), and the next 4 KB are only fetched when it goes on.
 *
 * "script_read" in config/targets.json: the read (r3 the stream, r4 where to, r5 how much; returns how much), then the
 * stream's fields: its buffer, how much is in it, how much of that is used, and the bytes taken
 * from the file (0: no such field). A stream nothing was read from has 0 and 0 in the two; one of ours holds 4096 and 4096,
 * so that the game's own read would get the next piece.
 *
 * A copy goes when all of it is handed out or when a new stream begins at the same address. Nothing is hooked into when no
 * change is wanted (GT5P_PIT_KEEP_TIRES=0 and no second map). scripts/test/script_load.py after any change. */
#include "gt5p_script_patch.h"
#ifdef GT5P_SCRIPT_READ_AT
#include "ppu_context.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <map>
#include <mutex>
#include <vector>

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern const func_entry function_table[];
extern const uint64_t function_table_count;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern uint8_t* vm_base;
}

namespace {
constexpr uint32_t kAt[5] = { GT5P_SCRIPT_READ_AT };
constexpr uint32_t kBuffer = kAt[1], kFilled = kAt[2], kUsed = kAt[3], kTaken = kAt[4];
constexpr uint32_t kPage = 0x1000;
constexpr size_t kMost = 16u << 20;                  /* the largest script is under 1 MB */

struct Copy { std::vector<uint8_t> data; size_t at = 0; uint32_t last = 0; };   /* last: a piece behind it is still in the stream's buffer */
std::mutex s_lock;
std::map<uint32_t, Copy> s_copies;
std::atomic<int> s_count{0};
thread_local bool t_pass;                            /* the hook has called the read itself: let it run */

uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
void wr32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }

uint32_t game_read(ppu_context* ctx, uint32_t stream, uint32_t dst, uint32_t n) {
    static void (*const fn)(ppu_context*) = [] {
        for (uint64_t i = 0; i < function_table_count; i++) if (function_table[i].addr == kAt[0]) return function_table[i].func;
        return (void (*)(ppu_context*))nullptr;
    }();
    if (!fn) return 0;
    ctx->gpr[3] = stream; ctx->gpr[4] = dst; ctx->gpr[5] = n;
    t_pass = true;
    fn(ctx);
    while (g_trampoline_fn) { void (*t)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; t(ctx); }
    t_pass = false;
    return (uint32_t)ctx->gpr[3];
}

struct Pull { ppu_context* ctx; uint32_t stream, dst, buffer; std::vector<uint8_t>* data; };
/* The next 4 KB, by the game. */
bool pull(void* p) {
    const Pull& g = *(const Pull*)p;
    if (!game_read(g.ctx, g.stream, g.dst, 1)) return false;
    const uint32_t k = rd32(g.stream + kFilled);
    if (!k || k > kPage || g.data->size() + k > kMost) return false;
    g.data->insert(g.data->end(), vm_base + g.buffer, vm_base + g.buffer + k);
    wr32(g.stream + kUsed, k);                       /* all of it is taken: the next read gets more */
    return true;
}

/* The next bytes of a copy, and from the file what is behind it. */
uint32_t hand_out(ppu_context* ctx, uint32_t stream, uint32_t dst, uint32_t n) {
    uint32_t k;
    {
        std::lock_guard<std::mutex> g(s_lock);
        const auto it = s_copies.find(stream);
        if (it == s_copies.end()) return game_read(ctx, stream, dst, n);
        Copy& c = it->second;
        const size_t left = c.data.size() - c.at;
        k = (uint32_t)(n < left ? n : left);
        memcpy(vm_base + dst, c.data.data() + c.at, k);
        c.at += k;
        wr32(stream + kFilled, kPage);
        wr32(stream + kUsed, kPage);
        if (kTaken) wr32(stream + kTaken, (uint32_t)c.at);
        if (c.at == c.data.size()) {
            if (c.last) {
                wr32(stream + kFilled, c.last);
                wr32(stream + kUsed, 0);
                if (kTaken) wr32(stream + kTaken, (uint32_t)c.at + c.last);
            }
            s_copies.erase(it);
            s_count.store((int)s_copies.size());
        }
    }
    return k < n ? k + game_read(ctx, stream, dst + k, n - k) : k;
}
}

extern "C" int gt5p_script_read(void* p) {
    ppu_context* const ctx = (ppu_context*)p;
    if (t_pass) { t_pass = false; return 0; }
    const uint32_t stream = (uint32_t)ctx->gpr[3], dst = (uint32_t)ctx->gpr[4], n = (uint32_t)ctx->gpr[5];
    if (s_count.load(std::memory_order_relaxed)) {
        std::unique_lock<std::mutex> g(s_lock);
        const auto it = s_copies.find(stream);
        if (it != s_copies.end()) {
            if (rd32(stream + kFilled) == kPage && rd32(stream + kUsed) == kPage) {
                g.unlock();
                ctx->gpr[3] = hand_out(ctx, stream, dst, n);
                return 1;
            }
            s_copies.erase(it);                      /* left before its end; this is another stream, or it was wound */
            s_count.store((int)s_copies.size());
        }
    }
    if (n != 8 || rd32(stream + kFilled) || rd32(stream + kUsed) || !gt5p_script_patch_wanted()) return 0;

    /* A new stream's first read, by the game; what is in the buffer afterwards is the file from its start. */
    const uint32_t got = game_read(ctx, stream, dst, n), buffer = rd32(stream + kBuffer), in = rd32(stream + kFilled);
    if (got != 8 || memcmp(vm_base + dst, "ADCH012", 8) || !buffer || in < 8 || in > kPage) { ctx->gpr[3] = got; return 1; }
    uint8_t first[8];
    memcpy(first, vm_base + dst, 8);
    Copy c;
    c.data.assign(vm_base + buffer, vm_base + buffer + in);
    wr32(stream + kUsed, in);
    Pull g = { ctx, stream, dst, buffer, &c.data };
    const size_t length = gt5p_script_length(c.data, pull, &g);
    memcpy(vm_base + dst, first, 8);
    static const bool dbg = getenv("GT5P_SCRIPT_DBG") != nullptr;
    if (dbg) fprintf(stderr, "[script] %zu bytes read, a script of %zu\n", c.data.size(), length);
    if (length) {
        c.data.resize(length);
        gt5p_script_patch(c.data.data(), length);
    } else {                                         /* not understood: as it is; its last piece is the game's to read again */
        c.last = rd32(stream + kFilled);
        if (c.data.size() <= c.last) { wr32(stream + kUsed, 8); ctx->gpr[3] = 8; return 1; }
        c.data.resize(c.data.size() - c.last);
    }
    {
        std::lock_guard<std::mutex> l(s_lock);
        s_copies[stream] = std::move(c);
        s_count.store((int)s_copies.size());
    }
    ctx->gpr[3] = hand_out(ctx, stream, dst, 8);
    return 1;
}
#else
extern "C" int gt5p_script_read(void*) { return 0; }
#endif
