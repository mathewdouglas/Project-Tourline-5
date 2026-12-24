/* Car geometry jobs start as soon as they are prepared, not when the last one is.
 *
 * GT5's workload 4 makes the car geometry of a frame from a job list. Workload 6 walks the scene and
 * workload 5 prepares each car part; between them they fill that list. Its first entry is a barrier: a
 * counter that is zero once the last of those jobs is done, so the first car waited for the last one.
 *
 * A job of workload 5 puts its car jobs in the list first and writes their data a little later, and
 * so does the job of workload 6 that asked for it (measured with the check below). An entry is safe
 * to start once every job of the two that was running when the entry was there already is done: jobs
 * that begin later cannot be the ones that made it. That is what is kept here: a mark in each of the
 * two lists, moved on whenever one of those jobs is done. Entries below it are handed out, those
 * above it look like the end of the list, and at the counter's zero everything is as it always was.
 * The entries keep their order.
 *
 * GT5P_CAR_GATE=1 turns it on (the default with 10 or more logical CPUs); 0: as on a PS3.
 *
 * GT5P_CAR_GATE_CHECK=1: what a job that starts right after it was put in the list would have found.
 *   For every job of workload 4: when its entry was written, whether the command slot it fills held
 *   its placeholder then, and whether anything it read was written by another workload after that. */
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include "../spu/spu_context.h"

extern "C" {
#include "ps3emu/chainrec.h"
extern uint8_t* vm_base;
int gt5p_patches_in_race(void);
int cellSpurs_cur_tid_wid(void);
uint32_t cellSpurs_wkl_hd_ea(uint32_t wid);
int cellSpurs_kick(uint32_t wid, uint32_t ready);   /* libs/spurs: a ready-count store, unless it is there already */
void gt5p_geo_half(uint32_t half);        /* gt5p_early_geometry.cpp */
extern void (*g_spu_put_hook)(uint32_t ea, uint32_t size);
}

namespace {
uint32_t be32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return _byteswap_ulong(v); }
uint32_t rd32(uint32_t a) { return be32(vm_base + a); }
uint32_t rd16(uint32_t a) { return (uint32_t)vm_base[a] << 8 | vm_base[a + 1u]; }
bool gate_on() { const char* e = getenv("GT5P_CAR_GATE"); return e && *e == '1'; }
uint32_t s_owner, s_gate[2], s_hd;                 /* the counters of the two halves; the queue of workload 4 */
volatile bool s_open;
volatile unsigned s_early, s_kicks, s_held;

/* ---- how far each list is safe ---- */
struct Mark { uint32_t seq, tail[2]; };
struct Lane { uint32_t run[3]; };         /* when the lane's jobs of workload 5 and 6 began; 0: none */
SRWLOCK s_lock = SRWLOCK_INIT;
Lane s_lane[64]; int s_lanes; uint32_t s_seq;
Mark s_mark[64]; int s_marks;             /* oldest first */
uint32_t s_tail[2]; bool s_filled[2];     /* the first empty entry; the list was cleared for its frame */
volatile LONG s_safe[2];
thread_local int t_lane = -1;

Lane* lane()                              /* lock held */
{
    if (t_lane < 0 && s_lanes < 64) t_lane = s_lanes++;
    return t_lane < 0 ? nullptr : &s_lane[t_lane];
}
void look_at_lists()                      /* lock held: how many entries there are now */
{
    for (uint32_t h = 0; h < 2u; h++) {
        const uint32_t list = rd32(s_hd + 0x30u + h * 4u);
        if (!s_filled[h] || list < 0x10000u || list >= 0xC0000000u) continue;
        uint32_t i = s_tail[h];
        while (i < 0x2000u && rd16(list + i * 8u + 2u)) i++;
        s_tail[h] = i;
    }
}
/* One job of the two workloads is done. True: the active list's mark moved past an entry that waits. */
bool move_mark()                          /* lock held */
{
    look_at_lists();
    const Mark m = { s_seq, { s_tail[0], s_tail[1] } };
    if (s_marks == 64) s_marks--;         /* full: the newest takes the place of the one before it */
    s_mark[s_marks++] = m;
    uint32_t oldest = ~0u;
    for (int i = 0; i < s_lanes; i++) for (uint32_t v : s_lane[i].run) if (v) oldest = std::min(oldest, v);
    int n = 0; while (n < s_marks && s_mark[n].seq < oldest) n++;
    if (!n) return false;
    bool moved = false;
    for (uint32_t h = 0; h < 2u; h++) {
        const LONG v = s_filled[h] ? (LONG)s_mark[n - 1].tail[h] : 0;
        if (v > s_safe[h]) { InterlockedExchange(&s_safe[h], v); moved = true; }
    }
    s_marks -= n; memmove(s_mark, s_mark + n, sizeof(Mark) * (size_t)s_marks);
    return moved;
}

/* ---- the check ---- */
const uint32_t kEntries = 1024, kCells = (0x02000000u + 0x20000000u) >> 4;
/* 16-byte cells of the executable's data and heap, main memory at 0x4... and video memory */
uint32_t cell(uint32_t ea)
{
    if (ea < 0x02000000u) return ea >> 4;
    if (ea >= 0x40000000u && ea < 0x50000000u) return (0x02000000u + (ea - 0x40000000u)) >> 4;
    if (ea >= 0xC0000000u && ea < 0xD0000000u) return (0x12000000u + (ea - 0xC0000000u)) >> 4;
    return kCells;
}
struct Entry { uint32_t type, ea, at, slot_ok_at; uint8_t by; bool slot_ok; };
struct Check {
    SRWLOCK lock = SRWLOCK_INIT;
    uint32_t *read = nullptr; volatile LONG raced = 0; int rshown = 0; unsigned rpage[16] = {};
    uint32_t* last = nullptr;             /* per 16 bytes: microseconds << 3 | writer's workload */
    LONGLONG t0 = 0, hz = 1;
    void (*next)(uint32_t, uint32_t) = nullptr;
    uint32_t list[2] = {}, hd = 0, cursor[2] = {};
    Entry e[2][kEntries] = {};
    std::map<uint32_t, uint32_t> desc[2]; /* job descriptor -> entry */
    unsigned jobs = 0, unknown = 0, slot_late = 0, slot_never = 0, gets = 0, late = 0, maybe = 0;
    std::map<uint32_t, unsigned> page; unsigned by[8] = {}, pushed_by[8] = {}, types[8] = {};
    uint32_t worst = 0; int shown = 0; ULONGLONG print = 0;
    double lead = 0;
} ck;
bool s_ck_on;
thread_local uint32_t t_push[3]; thread_local int t_run = -1;   /* when the entries of the jobs this lane holds were written; the one whose code runs */
uint32_t now_us() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (uint32_t)((q.QuadPart - ck.t0) * 1000000 / ck.hz) + 1u; }

/* Written by a job that prepares, after a car job had read it? */
void wrote(uint32_t c, uint32_t ea, uint32_t size, int wid, uint32_t t)
{
    const uint32_t rd = ck.read[c];
    if (!rd || (wid != 5 && wid != 6) || t - rd > 8000u) return;   /* later: the memory's next use */
    ck.read[c] = 0; InterlockedIncrement(&ck.raced);
    ck.rpage[(ea >> 20) & 15]++;
    if (ck.rshown < 30) { ck.rshown++; fprintf(stderr, "[car-gate] check: too late: %08X+%X by workload %d, %.3f ms after a car job read it\n", ea, size, wid, (t - rd) / 1000.0); }
}
bool slot_ready(uint32_t desc)
{
    const uint32_t slot = rd32(desc + 0x20u);
    if (slot < 0x40000000u || slot >= 0x50000000u) return true;   /* not a command slot */
    const uint32_t w = rd32(slot);
    return (w >> 29) == 1u && (w & 0x1FFFFFFCu) == ((slot - 0x40000000u) & 0x1FFFFFFCu);
}
void scan_list(uint32_t ea, uint32_t size, int wid, uint32_t t)   /* lock held */
{
    for (int h = 0; h < 2; h++) {
        const uint32_t l = ck.list[h];
        if (!l || ea >= l + kEntries * 8u || ea + size <= l) continue;
        const uint32_t a = std::max(ea, l), b = std::min(ea + size, l + kEntries * 8u);
        for (uint32_t i = (a - l) / 8u; i < (b - l + 7u) / 8u; i++) {
            const uint32_t w0 = rd32(l + i * 8u), w1 = rd32(l + i * 8u + 4u);
            Entry& e = ck.e[h][i];
            if (!(w0 & 0xFFFFu)) { e.type = 0; continue; }
            if (e.type == w0 && e.ea == w1) continue;
            e.type = w0; e.ea = w1; e.at = t; e.by = (uint8_t)wid; e.slot_ok = true;
            ck.pushed_by[wid & 7]++; ck.types[w0 & 7]++;
            if ((w0 & 0xFFFFu) == 1u) { ck.desc[h][w1] = i; e.slot_ok = slot_ready(w1); }
        }
    }
}
void put_hook(uint32_t ea, uint32_t size)
{
    if (ck.next) ck.next(ea, size);
    if (!size || ea >= 0xE0000000u) return;
    const int wid = cellSpurs_cur_tid_wid();
    const uint32_t t = now_us(), v = t << 3 | ((uint32_t)wid & 7u);
    const uint32_t c0 = cell(ea), c1 = cell(ea + size - 1u);
    if (c1 < kCells) for (uint32_t c = c0; c <= c1; c++) { ck.last[c] = v; if (wid != 4) wrote(c, ea, size, wid, t); }
    if (ea + size > ck.list[0] && ea < ck.list[1] + kEntries * 8u) {
        AcquireSRWLockExclusive(&ck.lock); scan_list(ea, size, wid, t); ReleaseSRWLockExclusive(&ck.lock);
    }
}
void got(uint32_t ea, uint32_t size)   /* workload 4 read this */
{
    if (!size || ea < 0x10000u || ea >= 0xE0000000u) return;
    if ((ea & ~127u) == ck.hd) return;
    for (int h = 0; h < 2; h++) if (ea >= ck.list[h] && ea < ck.list[h] + kEntries * 8u) return;
    const uint32_t t = now_us(); (void)t;
    uint32_t lo = 0, since = 0;           /* a lane holds up to three jobs: the newest entry, or that of the running job, counts */
    for (uint32_t v : t_push) if (v) { since = std::max(since, v); lo = lo ? std::min(lo, v) : v; }
    if (!since) return;
    if (t_run >= 0 && t_push[t_run]) lo = since = t_push[t_run];
    ck.gets++;
    const uint32_t c0 = cell(ea), c1 = cell(ea + size - 1u);
    if (c1 >= kCells) return;
    for (uint32_t c = c0; c <= c1; c++) ck.read[c] = t;
    for (uint32_t c = c0; c <= c1; c++) {
        const uint32_t v = ck.last[c], w = v & 7u;
        if (!v || w == 4u || (v >> 3) <= lo) continue;
        if ((v >> 3) <= since) { ck.maybe++; break; }
        ck.late++; ck.by[w]++; ck.page[ea >> 12]++; ck.worst = std::max(ck.worst, (v >> 3) - since);
        if (ck.shown < 40) { ck.shown++;
            fprintf(stderr, "[car-gate] check: read %08X+%X, +%X written by workload %u %.3f ms after the entry\n", ea, size, (c - c0) * 16u, w, ((v >> 3) - since) / 1000.0); }
        break;
    }
}
void trace(void* vc, int phase, uint32_t cmd, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t, uint32_t stat)
{
    if (phase != 1) return;
    cmd &= 0xFFu; (void)lsa;
    const int wid = cellSpurs_cur_tid_wid();
    if (cmd == 0xB4u || cmd == 0xB0u || cmd == 0xB8u) {
        if (cmd == 0xB4u && (stat & 1u)) return;
        ea &= ~127u; const uint32_t t = now_us(); const uint32_t c0 = cell(ea);
        if (c0 < kCells) for (uint32_t c = c0; c < c0 + 8u; c++) ck.last[c] = t << 3 | ((uint32_t)wid & 7u);   /* counters: not "too late" */
        if (ea + 128u > ck.list[0] && ea < ck.list[1] + kEntries * 8u) {
            AcquireSRWLockExclusive(&ck.lock); scan_list(ea, 128u, wid, t); ReleaseSRWLockExclusive(&ck.lock);
        }
        return;
    }
    if (wid != 4 || cmd < 0x40u || cmd > 0x4Fu) return;
    AcquireSRWLockExclusive(&ck.lock);
    if (cmd & 4u) {
        const spu_context* c = (const spu_context*)vc;
        for (uint32_t i = 0; i + 8u <= size; i += 8u) {
            const uint8_t* p = c->ls + ((ea + i) & 0x3FFF8u);
            got(be32(p + 4), be32(p) & 0x7FFFu);
        }
    } else got(ea, size);
    if (GetTickCount64() - ck.print > 5000) {
        ck.print = GetTickCount64();
        fprintf(stderr, "[car-gate] check 5 s: passed early %u, kicks %u, held %u; TOO LATE %ld; %u jobs (%u unknown) taken %.2f ms after their entry on average; slot not filled in yet at the entry: %u (by the job's own start %u still not); "
                "%u reads, %u written by others after the entry (worst %.2f ms; %u more perhaps), by workload", s_early, s_kicks, s_held, InterlockedExchange(&ck.raced, 0), ck.jobs, ck.unknown, ck.jobs ? ck.lead / ck.jobs : 0.0, ck.slot_late + ck.slot_never, ck.slot_never, ck.gets, ck.late, ck.worst / 1000.0, ck.maybe);
        for (int i = 0; i < 8; i++) fprintf(stderr, " %u", ck.by[i]);
        fprintf(stderr, "; entries by workload"); for (int i = 0; i < 8; i++) fprintf(stderr, " %u", ck.pushed_by[i]);
        fprintf(stderr, ", by type"); for (int i = 0; i < 8; i++) fprintf(stderr, " %u", ck.types[i]);
        fprintf(stderr, "; pages:"); int n = 0; for (auto& x : ck.page) if (n++ < 40) fprintf(stderr, " %05X:%u", x.first, x.second);
        fprintf(stderr, " (%zu)\n", ck.page.size());
        s_early = s_kicks = s_held = 0; ck.page.clear(); memset(ck.by, 0, sizeof ck.by); memset(ck.pushed_by, 0, sizeof ck.pushed_by); memset(ck.types, 0, sizeof ck.types);
        ck.unknown = ck.jobs = ck.slot_late = ck.slot_never = ck.gets = ck.late = ck.maybe = 0; ck.worst = 0; ck.lead = 0;
    }
    ReleaseSRWLockExclusive(&ck.lock);
}
void check_arm()
{
    static bool done; if (done || !gt5p_patches_in_race()) return;
    done = true;
    ck.last = (uint32_t*)VirtualAlloc(nullptr, (size_t)kCells * 4u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ck.read = (uint32_t*)VirtualAlloc(nullptr, (size_t)kCells * 4u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ck.hd = cellSpurs_wkl_hd_ea(4);
    if (!ck.last || !ck.read || !ck.hd) { fprintf(stderr, "[car-gate] check: not armed\n"); return; }
    ck.list[0] = rd32(ck.hd + 0x30u); ck.list[1] = rd32(ck.hd + 0x34u);
    LARGE_INTEGER q; QueryPerformanceFrequency(&q); ck.hz = q.QuadPart; QueryPerformanceCounter(&q); ck.t0 = q.QuadPart;
    ck.print = GetTickCount64();
    fprintf(stderr, "[car-gate] check: queue %08X, lists %08X %08X\n", ck.hd, ck.list[0], ck.list[1]);
    ck.next = g_spu_put_hook; g_spu_put_hook = put_hook; g_ps3_mfc_trace = trace; s_ck_on = true;
}
} // namespace

/* The function that sets up a frame's half of the car job memory, just before the jobs are started
 * (ppu_native_hooks). r3 is that half; its gate is at +0x300. The jobs of the other half are done. */
extern "C" int gt5p_car_gate_half(void* vc)
{
    static const bool check = [] { const char* e = getenv("GT5P_CAR_GATE_CHECK"); return e && *e == '1'; }();
    static const bool on = gate_on();
    const uint32_t gate = (uint32_t)((ppu_context*)vc)->gpr[3] + 0x300u;
    gt5p_geo_half(gate - 0x300u);
    if (gate != s_gate[0] && gate != s_gate[1]) {
        const uint32_t a = s_gate[0] ? s_gate[0] : gate;
        s_gate[0] = std::min(a, gate); s_gate[1] = std::max(a, gate);
        fprintf(stderr, "[car-gate] gates at %08X %08X\n", s_gate[0], s_gate[1]);
    }
    const bool race = gt5p_patches_in_race() && s_gate[0] != s_gate[1];
    if (race && !s_hd) s_hd = cellSpurs_wkl_hd_ea(4);
    s_open = on && race && s_hd;
    if (!check || !race) return 0;
    check_arm();
    if (!s_ck_on) return 0;
    AcquireSRWLockExclusive(&ck.lock);
    const uint32_t h = gate == s_gate[0] ? 1u : 0u;   /* the other half: its jobs are done */
    memset(ck.e[h], 0, sizeof ck.e[h]); ck.desc[h].clear();
    ReleaseSRWLockExclusive(&ck.lock);
    return 0;
}

/* The check: the job manager takes an entry (wwsjob 0x3080), starts its code (0x31B0) and is done with it (0x3298). */
extern "C" void gt5p_car_gate_claim(spu_context* c)
{
    if (!s_ck_on || cellSpurs_cur_tid_wid() != 4) return;
    if ((be32(c->ls + 0x1420u) & 0xFFFFu) != 1u) return;
    const uint32_t slot = be32(c->ls + 0x12C0u), ea = be32(c->ls + 0x1424u);
    if (slot > 2u) return;
    const uint32_t q = rd32(ck.hd + 8u) & 1u;
    AcquireSRWLockExclusive(&ck.lock);
    t_push[slot] = 0;
    for (uint32_t i = 0; i < 2u; i++) {
        const uint32_t h = q ^ i; auto it = ck.desc[h].find(ea);
        if (it == ck.desc[h].end()) continue;
        const Entry& e = ck.e[h][it->second];
        t_push[slot] = e.at; ck.jobs++; ck.lead += (now_us() - e.at) / 1000.0;
        if (!e.slot_ok) { if (slot_ready(ea)) ck.slot_late++; else ck.slot_never++; }
        break;
    }
    if (!t_push[slot]) ck.unknown++;
    ReleaseSRWLockExclusive(&ck.lock);
}
extern "C" void gt5p_car_gate_body(spu_context* c) { if (s_ck_on) { const uint32_t s = be32(c->ls + 0x12D0u); t_run = s < 3u ? (int)s : -1; } }
extern "C" void gt5p_car_gate_body_end(spu_context*) { t_run = -1; }

/* The game clears a list for the frame it begins to build (0x00D15FE4: r3 the queue's owner, r4 the half). */
extern "C" int gt5p_car_gate_clear(void* vc)
{
    const uint32_t h = (uint32_t)((ppu_context*)vc)->gpr[4];
    if (h > 1u) return 0;
    AcquireSRWLockExclusive(&s_lock);
    s_filled[h] = false; s_tail[h] = 1u; InterlockedExchange(&s_safe[h], 0);
    for (int i = 0; i < s_marks; i++) s_mark[i].tail[h] = 0;
    ReleaseSRWLockExclusive(&s_lock);
    s_owner = (uint32_t)((ppu_context*)vc)->gpr[3];
    return 0;
}
/* ... and then sets the queue's row back (0x00D1AAC0, for every queue: r3 the queue, r4 the row). */
extern "C" int gt5p_car_gate_cleared(void* vc)
{
    const ppu_context* c = (const ppu_context*)vc;
    const uint32_t h = (uint32_t)c->gpr[4];
    if (!s_owner || (uint32_t)c->gpr[3] != s_owner + 0x80u || h > 1u) return 0;
    AcquireSRWLockExclusive(&s_lock);
    s_filled[h] = true; s_tail[h] = 1u;   /* entry 0 is the barrier's, and is written last */
    ReleaseSRWLockExclusive(&s_lock);
    return 0;
}

/* The job manager looks at a barrier entry (wwsjob 0x24C0, r62 the counter's address). 1: it is passed. */
extern "C" int gt5p_car_gate_pass(spu_context* c, int)
{
    if (!s_open || cellSpurs_cur_tid_wid() != 4) return 0;
    const uint32_t ea = c->gpr[62]._u32[0];
    if (ea != s_gate[0] && ea != s_gate[1]) return 0;
    if (rd16(ea)) s_early++;
    return 1;
}

/* The job manager is about to take the next entry (wwsjob 0x2460: r5 the row, r4 the entry).
 * 1: it is not safe yet; go on as at the end of the list. */
extern "C" int gt5p_car_gate_entry(spu_context* c, int)
{
    if (!s_open || cellSpurs_cur_tid_wid() != 4) return 0;
    const uint32_t h = c->gpr[5]._u32[0], at = c->gpr[4]._u32[0] & 0xFFFFu;
    if (h > 1u || !at || (LONG)at < s_safe[h]) return 0;
    if (!rd16(s_gate[h])) return 0;       /* the jobs that fill the list are all done */
    s_held++;
    memset(&c->gpr[3], 0, sizeof c->gpr[3]);
    return 1;
}

/* A job of workload 5 or 6 begins (wwsjob 0x31B0) */
extern "C" void gt5p_car_gate_begin(spu_context* c)
{
    static const bool on = gate_on();
    if (!on) return;
    const int wid = cellSpurs_cur_tid_wid();
    if (wid != 5 && wid != 6) return;
    const uint32_t slot = be32(c->ls + 0x12D0u);
    AcquireSRWLockExclusive(&s_lock);
    Lane* l = lane();
    if (l && slot < 3u) l->run[slot] = ++s_seq; else s_filled[0] = s_filled[1] = false;
    ReleaseSRWLockExclusive(&s_lock);
}
/* ... and is done, with all it wrote (0x342C). Car jobs that are safe now are started; a lane that
 * found none has left. */
extern "C" void gt5p_car_gate_kick(spu_context* c)
{
    static const bool on = gate_on();
    if (!on) return;
    const int wid = cellSpurs_cur_tid_wid();
    if (wid != 5 && wid != 6) return;
    const uint32_t slot = (c->gpr[0]._u32[0] >> 5) & 0xFFu;
    AcquireSRWLockExclusive(&s_lock);
    Lane* l = lane();
    if (l && slot < 3u) l->run[slot] = 0;
    const bool moved = s_hd && move_mark();
    ReleaseSRWLockExclusive(&s_lock);
    if (!moved || !s_open) return;
    const uint32_t h = rd32(s_hd + 8u);
    if (h > 1u || !rd16(s_gate[h])) return;                                /* the last job starts them itself */
    if ((LONG)rd16(s_hd + 0x40u + h * 16u) >= s_safe[h]) return;           /* nothing waits */
    if (cellSpurs_kick(4, 4)) s_kicks++;
}

/* The jobs that fill the list of the frame started last are not all done. */
extern "C" int gt5p_car_gate_filling(void)
{
    if (!s_open) return 0;
    const uint32_t h = rd32(s_hd + 8u);
    return h < 2u && rd16(s_gate[h]) != 0;
}

/* The start waits until the jobs of the frame before are done, by looking at their list (0x00D15F80;
 * 02.11: 0x00B95248). While the barrier held the list up that could not go wrong. Now a list that is
 * still being filled can be worked off to its end for a moment: wait for the last preparing job first. */
extern "C" int gt5p_car_gate_wait(void*)
{
    if (!gt5p_car_gate_filling()) return 0;
    const ULONGLONG t = GetTickCount64();
    for (int i = 0; gt5p_car_gate_filling() && GetTickCount64() - t < 200; i++) {
        if (i < 64) YieldProcessor(); else if (i < 256) SwitchToThread(); else Sleep(1);
    }
    return 0;
}
