#!/usr/bin/env python3
"""
Continuation study, offline: a native prefix of the node-list depth pass (trk_05) hands the operation to the real
lifted code at one boundary, the registered entry 0x157E0 of b0173BF00 (after every effect of list entry k-1, before
the list read of entry k).

    python scripts/test/native_w6_cont.py scratch/pv/w6_fixtures_trk/w6_job_05.bin

The native prefix runs its own entries and writes the state itself (gt5p_native_w6_pass_handoff); the lifted suffix is
the generated code, unmodified except for observers at 0x157E0, 0x15334 and 0x11F40 in a temporary copy. The lifted prefix is never run in
the bridge, and no lifted checkpoint is copied into it: checkpoints are only compared with.

The resume goes through a trampoline to 0x157E0 from the pass's own call site (0x42F8), so the drain loop of that call
dispatches it. native_w6_runtime.py --handoff 74 does the same on the real spu_drain.c, spu_channels.c and spu_coherency.c.
"""
from __future__ import annotations
import argparse
import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import native_w6 as base  # noqa: E402


def swap(text: str, old: str, new: str) -> str:
    assert text.count(old) == 1, (text.count(old), old[:80])
    return text.replace(old, new)


GLUE_EXTRA = r'''
/* The boundary observer, and the resume. */
uint8_t g_entry_gpr[2048], g_resume_gpr[2048];
int g_watch = -1, g_visits, g_resumed, g_visits_at_resume, g_cut;
uint32_t g_resume_pc = 0x157E0u;
int g_mid_watch = -1, g_mid_visits, g_index_watch = -1, g_index_visits, g_mat_watch = -1, g_mat_visits, g_tex_watch = -1, g_tex_visits;
uint8_t g_seen_ls[262144], g_seen_gpr[2048];
uint32_t g_seen_latch;
int g_entry_room = -1; /* both arms: at the pass's entry, this many words are left in the stream buffer (an earlier pass's commands before them) */
static void entry_room(spu_context* ctx) {
    if (g_entry_room < 0) return;
    uint8_t* p = ctx->ls + 0x38000;
    const uint32_t begin = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3], end = (uint32_t)p[4] << 24 | (uint32_t)p[5] << 16 | (uint32_t)p[6] << 8 | p[7];
    uint32_t cur = end - (uint32_t)g_entry_room * 4u;
    if (cur < begin || cur > end) cur = begin;
    for (uint32_t a = begin; a < cur; a += 4) { ctx->ls[a] = 0; ctx->ls[a + 1] = 0; ctx->ls[a + 2] = (uint8_t)(a >> 8); ctx->ls[a + 3] = (uint8_t)a; }
    p[8] = (uint8_t)(cur >> 24); p[9] = (uint8_t)(cur >> 16); p[10] = (uint8_t)(cur >> 8); p[11] = (uint8_t)cur;
}
static void observe(spu_context* ctx) {
    memcpy(g_seen_ls, ctx->ls, 262144); memcpy(g_seen_gpr, ctx->gpr, 2048); g_seen_latch = ctx->mfc_tag;
}
void w6_boundary_hook(spu_context* ctx) {
    if (g_resumed == 1) { g_resumed = 2; observe(ctx); if (g_cut) { memcpy(s_r->end_ls, ctx->ls, 1); longjmp(s_out, 3); } }
    else if (g_visits == g_watch) observe(ctx);
    g_visits++;
}
void w6_mid_hook(spu_context* ctx) {
    if (g_resumed == 1) { g_resumed = 2; observe(ctx); if (g_cut) { memcpy(s_r->end_ls, ctx->ls, 1); longjmp(s_out, 3); } }
    else if (g_mid_visits == g_mid_watch) observe(ctx);
    g_mid_visits++;
}
void w6_index_hook(spu_context* ctx) {
    if (g_resumed == 1) { g_resumed = 2; observe(ctx); if (g_cut) { memcpy(s_r->end_ls, ctx->ls, 1); longjmp(s_out, 3); } }
    else if (g_index_visits == g_index_watch) observe(ctx);
    g_index_visits++;
}
void w6_material_hook(spu_context* ctx) {
    if (g_resumed == 1) { g_resumed = 2; observe(ctx); if (g_cut) { memcpy(s_r->end_ls, ctx->ls, 1); longjmp(s_out, 3); } }
    else if (g_mat_visits == g_mat_watch) observe(ctx);
    g_mat_visits++;
}
void w6_texture_hook(spu_context* ctx) {
    if (g_resumed == 1) { g_resumed = 2; observe(ctx); if (g_cut) { memcpy(s_r->end_ls, ctx->ls, 1); longjmp(s_out, 3); } }
    else if (g_tex_visits == g_tex_watch) observe(ctx);
    g_tex_visits++;
}
static int resume(spu_context* ctx) {
    memcpy(ctx->gpr, g_resume_gpr, 2048);
    g_visits_at_resume = g_visits + g_mid_visits + g_index_visits + g_mat_visits + g_tex_visits;
    g_resumed = 1;
    ctx->pc = g_resume_pc;
    g_spu_trampoline_fn = lookup_fn(ctx->pc);
    if (!g_spu_trampoline_fn) fail();
    return 3;
}
'''

MAIN = r'''
extern "C" {
extern uint8_t g_entry_gpr[2048], g_resume_gpr[2048], g_seen_ls[262144], g_seen_gpr[2048];
extern int g_watch, g_visits, g_resumed, g_visits_at_resume, g_cut, g_entry_room;
extern uint32_t g_seen_latch, g_resume_pc;
extern int g_mid_watch, g_mid_visits, g_index_watch, g_index_visits, g_mat_watch, g_mat_visits, g_tex_watch, g_tex_visits;
extern int g_w6_semantic, g_w6_running, g_w6_lookahead, g_w6_reread_index, g_w6_stale_material, g_w6_reread_material, g_w6_stale_texture, g_w6_reread_texture, g_w6_hit_reread; /* in the test's copy of the native source */
}

/* Reads are told apart by what they are for, in both arms:
 *   lifted      every get the lifted code issues (all semantic)
 *   semantic    the native pass's own reads at the body's points (Mfc::read, marked in the test's copy of the source)
 *   observation the native pass's other reads: recognition, and records read only to classify a changed one
 * Writers are placed right after the nth semantic read of a word. `raw_align` counts observations after recognition too,
 * as the retired schedule did (negative control). */
enum ReadKind { kLifted, kSemantic, kRecognition, kObservation };
struct ReadSchedule {
    struct W { uint32_t ea, after, at, value; }; /* after the nth semantic read of word `ea`: value to `at` */
    std::vector<W> writes;
    std::unordered_map<uint32_t, uint32_t> n;
    bool raw_align = false;
    bool trace = false;
    uint32_t trace_ea = 0;
    void reset(bool) { n.clear(); }
};
static ReadSchedule s_reads;
/* ---- one bridged run ---- */
struct Change { uint32_t a; std::vector<uint8_t> b; };
struct Bridge {
    uint32_t stop = 0xFFFFFFFFu;
    bool look_ahead = false;                           /* historical negative control, only in the test's copy */
    bool index_again = false;                          /* historical: a changed index is handed over to be read again */
    uint32_t index = 0xFFFFFFFFu;                      /* forced hand-off after this entry's index read */
    uint32_t pc = 0;                                   /* planted: another resume entry */
    uint32_t visit = 0xFFFFFFFFu;                      /* forced hand-off at this submesh operation */
    uint32_t material = 0xFFFFFFFFu;                   /* forced hand-off after this operation's material read */
    bool stale_material = false;                       /* historical: the material as recognised, whatever was read since */
    uint32_t texture = 0xFFFFFFFFu;                    /* forced hand-off after this operation's texture read */
    int stale_texture = 0;                             /* historical: 1 the record as it was at recognition, 2 as it was right after the material */
    bool reread_texture = false;                       /* planted: the kept texture record is read again after the decision */
    bool hit_reread = false;                           /* planted: a bound texture's record is read again */
    bool reread_material = false;                      /* planted: the kept material is read again after the decision */
    bool mid = false;                                  /* hand off at an unsupported submesh record or a changed index */
    uint32_t poison_in = 0, poison_out = 0;            /* seeds: irrelevant state at the pass's entry, at the resume */
    std::vector<Change> ls;                            /* applied after the state was built (planted faults) */
    std::vector<std::pair<int, std::array<uint32_t, 4>>> regs;
    int extra = 0;                                     /* 1: one more allocator pair, 2: one more visibility pair */
    uint32_t vis_ea = 0;
    int latch_xor = 0;
    uint32_t reread = 0;                               /* planted: the kept record is read again, from this EA */
    uint32_t stale_q = 0;                              /* quadword put back to its value at the pass's entry */
};
static Bridge s_br;
static W6Handoff s_ho;
static std::vector<Span> s_own; /* local store the resumed code may not need: see kDead */

/* Local store this boundary does not carry: written by the lifted code again before it is read. Every range is
 * justified from the disassembly in the contract document. */
static const Span kDead[] = {
    {0x00080, 0x00100},                     /* lock-line buffer */
    {0x27480, 0x27580},                     /* chain record staging (0x4880 before use) */
    {0x275C8, 0x275CC}, {0x275D4, 0x275DC}, /* shader-pass and program caches: cleared at 0x12C14 */
    {0x27960, 0x27A60}, {0x29E70, 0x29F30}, {0x2AB40, 0x2AB80}, {0x2AC00, 0x2AE00}, {0x2B200, 0x2B340}, /* record staging */
    {0x3E800, 0x3F4E0},                     /* stack below the list frame */
    {0x3F4F0, 0x3F5C0},                     /* locals of the list frame */
};
static bool dead(uint32_t a) { for (const auto& s : kDead) if (a >= s.lo && a < s.hi) return true; return false; }
/* The same for the boundary inside an entry: the caches are live, and two more frames. */
static const Span kDeadMid[] = {
    {0x00080, 0x00100}, {0x27480, 0x27580}, {0x27960, 0x27A60}, {0x29ED0, 0x29F30}, {0x2AB40, 0x2AB80}, {0x2B200, 0x2B340},
    {0x3E800, 0x3F100}, {0x3F110, 0x3F210}, /* below and inside 0x11E88's frame */
    {0x3F260, 0x3F2F0},                     /* saved r80..r88 of the interpreter: written before read by every handler */
    {0x3F310, 0x3F360}, {0x3F369, 0x3F370}, {0x3F380, 0x3F3F0}, /* locals of 0x129E0 */
    {0x3F480, 0x3F4E0},                     /* saved r80..r85 of the list loop */
    {0x3F500, 0x3F5C0},                     /* locals of the list frame */
};
static uint32_t s_window_bytes = 512; /* of the program window, what holds the program */
static bool dead_mid(uint32_t a) {
    for (const auto& s : kDeadMid) if (a >= s.lo && a < s.hi) return true;
    if (((a >= 0x3F400 && a < 0x3F480) || (a >= 0x3F220 && a < 0x3F230)) && (a & 15u) >= 4) return true; /* preferred words only: saved r86..r93, the node flag */
    return a >= 0x2AC00 + s_window_bytes && a < 0x2AE00;
}
static uint8_t s_vf_ptr[4], s_tex_ptr[4];
static uint32_t s_seed;
static uint32_t mix() { s_seed = s_seed * 1664525u + 1013904223u; return s_seed >> 7; }

static void poison_entry(uint8_t* ls) {
    s_seed = s_br.poison_in;
    auto fill = [&](uint32_t lo, uint32_t hi) { for (uint32_t a = lo; a < hi; ++a) ls[a] = (uint8_t)mix(); };
    /* what the lifted setup overwrites whole, and volatile registers (r3/r4 are the arguments) */
    fill(0x273D0, 0x27480); fill(0x27580, 0x275B3); fill(0x275C8, 0x275E4); fill(0x27670, 0x27730);
    fill(0x27D60, 0x28840); fill(0x288C0, 0x28DC0);
    const uint32_t sp = (uint32_t)g_entry_gpr[16] | (uint32_t)g_entry_gpr[17] << 8 | (uint32_t)g_entry_gpr[18] << 16;
    fill(0x3E800, sp - 0x80); /* below the pass's frame, its save area included */
    for (int g = 2; g < 80; ++g) if (g != 3 && g != 4) for (int i = 0; i < 16; ++i) g_entry_gpr[g * 16 + i] = (uint8_t)mix();
}
static void poison_resume(uint8_t* ls, W6Handoff& ho) {
    s_seed = s_br.poison_out;
    auto junk = [&](int g, int from) { for (int i = from; i < 4; ++i) ho.gpr[g][i] = mix() * 2654435761u; };
    for (int g = 0; g < 128; ++g) {
        if (g == 1 || g == 126 || (g >= 104 && g != 126)) continue;       /* the stack pointer and callee-saved ones */
        if (g == 98 && ho.pc == W6Handoff::kIndexPc) junk(g, 1); /* the index: the preferred word */
        else if ((g >= 2 && g <= 85) || g == 0 || g == 96 || g == 98 || g == 100) junk(g, 0);
        else if (g >= 86 && g <= 103 && g != 99) junk(g, 1);              /* only the preferred word is used */
    }
    for (const auto& s : kDead) for (uint32_t a = s.lo; a < s.hi; ++a) ls[a] = (uint8_t)mix();
}

static void poison_mid(uint8_t* ls, W6Handoff& ho) {
    s_seed = s_br.poison_out;
    auto junk = [&](int g, int from) { for (int i = from; i < 4; ++i) ho.gpr[g][i] = mix() * 2654435761u; };
    for (int g = 0; g < 128; ++g) {
        if (g == 0 || (g >= 2 && g <= 79) || (g >= 85 && g <= 89) || g == 96 || g == 98) junk(g, 0);
        else if (g == 80 || (g >= 82 && g <= 84) || (g >= 90 && g <= 92) || g == 94 || g == 95 || g == 97 || g == 100) junk(g, 1);
    }
    const uint32_t have = (uint32_t)be32(ls + 0x3F374) > 512u ? 512u : be32(ls + 0x3F374);
    s_window_bytes = have;
    for (uint32_t a = 0; a < 262144; ++a) if (dead_mid(a)) ls[a] = (uint8_t)mix();
}

/* After the material read: 0x11E88's locals hold the vertex format, 0x17C38's frame is there, the record is staged. */
static bool dead_material(uint32_t a) {
    const uint32_t mat = s_ho.gpr[86][0];
    if (a >= 0x2B200u && a < 0x2B340u) return !((a >= mat + 4 && a < mat + 8) || (a >= mat + 0x10 && a < mat + 0x30));
    if (a >= 0x3F110u && a < 0x3F210u) {
        const uint32_t q = a & ~15u, vf = be32(s_vf_ptr);
        if (q == 0x3F110u || q == 0x3F160u || q == 0x3F200u) return (a & 15u) >= 4u; /* return address, alternate record, format pointer */
        return !(a >= vf && a < vf + 0x78u);
    }
    if (a >= 0x3F040u && a < 0x3F100u) {
        const uint32_t r = 80u + (0x3F0FFu - a) / 16u;
        if (r == 80u || r == 83u || r == 88u || r == 89u) return (a & 15u) >= 4u; /* what 0x121D0 uses of 0x11E88's registers */
        return r != 91u; /* r81, r82, r84..r87, r90: written or dropped; the last slot is r126 */
    }
    return dead_mid(a);
}
static void poison_material(uint8_t* ls, W6Handoff& ho) {
    s_seed = s_br.poison_out;
    auto junk = [&](int g, int from) { for (int i = from; i < 4; ++i) ho.gpr[g][i] = mix() * 2654435761u; };
    for (int g = 0; g < 128; ++g) {
        if (g == 0 || (g >= 2 && g <= 79) || (g >= 82 && g <= 85) || g == 91 || g == 96 || g == 98) junk(g, 0);
        else if (g == 80 || g == 81 || (g >= 86 && g <= 90) || g == 92 || g == 94 || g == 95 || g == 97 || g == 100) junk(g, 1);
    }
    const uint32_t have = (uint32_t)be32(ls + 0x3F374) > 512u ? 512u : be32(ls + 0x3F374);
    s_window_bytes = have;
    std::memcpy(s_vf_ptr, ls + 0x3F200, 4);
    for (uint32_t a = 0; a < 262144; ++a) if (dead_material(a)) ls[a] = (uint8_t)mix();
}

/* After the texture read: two more frames, the record on the stack, the shader pass staged. 0x17C38's frame at 3F000,
 * 0x17418's at 3EF90, 0xF400's at 3EF00. */
static bool dead_texture(uint32_t a) {
    const uint32_t mat = s_ho.gpr[86][0], sp = s_ho.gpr[84][0], rec = be32(s_tex_ptr);
    if (a >= 0x2B200u && a < 0x2B340u) {
        if (a >= sp && a < sp + 40u) return false;                  /* shader pass */
        return !(a >= mat + 0x10 && a < mat + 0x30);                /* texture indices: read again by the repeated call */
    }
    if (a >= 0x3EF00u && a < 0x3F040u) {
        if (a >= rec && a < rec + 52u) return false;
        const uint32_t q = a & ~15u;
        if (q == 0x3EF60u) return (a & 15u) >= 4u;                  /* the record's pointer */
        if (q == 0x3EFA0u || q == 0x3EF80u) return (a & 15u) >= 4u; /* return address 174C4, cursor */
        if (q == 0x3EF70u) return false;                            /* base register */
        if (q == 0x3F010u) return (a & 15u) >= 4u;                  /* return address 17EA4 */
        if (q == 0x3EFE0u || q == 0x3EFC0u) return (a & 15u) >= 4u; /* r81, r83 of 0x17C38 */
        return q != 0x3EFB0u;                                       /* its base register; r80 and r82 are dropped */
    }
    return dead_material(a);
}
static void poison_texture(uint8_t* ls, W6Handoff& ho) {
    s_seed = s_br.poison_out;
    auto junk = [&](int g, int from) { for (int i = from; i < 4; ++i) ho.gpr[g][i] = mix() * 2654435761u; };
    for (int g = 0; g < 128; ++g) {
        if (g == 0 || (g >= 2 && g <= 79) || g == 91 || g == 96 || g == 98) junk(g, 0);
        else if ((g >= 80 && g <= 90) || g == 92 || g == 94 || g == 95 || g == 97 || g == 100) junk(g, 1);
    }
    const uint32_t have = (uint32_t)be32(ls + 0x3F374) > 512u ? 512u : be32(ls + 0x3F374);
    s_window_bytes = have;
    std::memcpy(s_vf_ptr, ls + 0x3F200, 4);
    std::memcpy(s_tex_ptr, ls + 0x3EF60, 4);
    for (uint32_t a = 0; a < 262144; ++a) if (dead_texture(a)) ls[a] = (uint8_t)mix();
}

static W6Status bridge_pass(uint8_t* ls, W6PassEntry& en, W6GuestMem& mem, W6EffectSink& sink, W6CompileStats* st) {
    g_w6_lookahead = s_br.look_ahead;
    g_w6_reread_index = s_br.index_again;
    g_w6_stale_material = s_br.stale_material;
    g_w6_reread_material = s_br.reread_material;
    g_w6_stale_texture = s_br.stale_texture;
    g_w6_reread_texture = s_br.reread_texture;
    g_w6_hit_reread = s_br.hit_reread;
    if (s_br.index == 0xFFFFFFFFu && s_br.stop == 0xFFFFFFFFu && !s_br.look_ahead && s_br.visit == 0xFFFFFFFFu && s_br.material == 0xFFFFFFFFu && s_br.texture == 0xFFFFFFFFu && !s_br.mid) { s_ho.taken = false; return gt5p_native_w6_pass(ls, en, mem, sink, st); }
    static uint8_t at_entry[262144];
    std::memcpy(at_entry, ls, sizeof at_entry);
    if (s_br.poison_in) poison_entry(ls);
    s_ho = W6Handoff{};
    s_ho.stop_at = s_br.stop;
    s_ho.stop_index = s_br.index;
    s_ho.stop_visit = s_br.visit;
    s_ho.stop_material = s_br.material;
    s_ho.stop_texture = s_br.texture;
    s_ho.mid_entry = s_br.mid;
    std::memcpy(s_ho.gpr, g_entry_gpr, 2048);
    const W6Status rc = gt5p_native_w6_pass_handoff(ls, en, mem, sink, s_ho, st);
    if (rc != W6Status::kOk || !s_ho.taken) {
        if (!st->effects_started && s_br.poison_in) std::memcpy(ls, at_entry, sizeof at_entry);
        return rc;
    }
    if (s_br.poison_out) { if (s_ho.pc == W6Handoff::kMidPc) poison_mid(ls, s_ho); else if (s_ho.pc == W6Handoff::kMaterialPc) poison_material(ls, s_ho); else if (s_ho.pc == W6Handoff::kTexturePc) poison_texture(ls, s_ho); else poison_resume(ls, s_ho); }
    if (s_br.reread) mem.read(s_br.reread, ls + 0x29E70, 48);
    if (s_br.extra) {
        const uint32_t ea = s_br.extra == 1 ? be32(ls + 0x39BCC) : s_br.vis_ea & ~127u;
        sink.getllar(0x80, ea, en.mfc_tag);
        if (s_br.extra == 1) { uint8_t* p = ls + 0x80 + (be32(ls + 0x9C) ? 0x1C : 4); put_be32(p, be32(p) - 0x4000u); }
        sink.putllc(0x80, ea, en.mfc_tag);
    }
    for (const auto& c : s_br.ls) std::memcpy(ls + c.a, c.b.data(), c.b.size());
    if (s_br.stale_q) std::memcpy(ls + s_br.stale_q, at_entry + s_br.stale_q, 16);
    for (const auto& r : s_br.regs) std::memcpy(s_ho.gpr[r.first], r.second.data(), 16);
    en.mfc_tag ^= (uint32_t)s_br.latch_xor;
    std::memcpy(g_resume_gpr, s_ho.gpr, 2048);
    g_resume_pc = s_br.pc ? s_br.pc : s_ho.pc;
    return rc;
}

static int cont_check(const Job& j, const Bridge& br, std::string& why, Run* ref_in = nullptr) {
    static Run own, nat;
    Run& ref = ref_in ? *ref_in : own;
    g_resumed = 0; g_cut = 0; g_watch = -1; g_mid_watch = -1; g_index_watch = -1; g_mat_watch = -1; g_tex_watch = -1; g_visits = 0; g_mid_visits = 0; g_index_visits = 0; g_mat_visits = 0; g_tex_visits = 0;
    if (s_reads.trace) std::printf("    all-lifted run\n");
    if (!ref_in) { s_reads.reset(false); execute(j, false, ref); }
    g_resumed = 0; g_visits = 0; g_mid_visits = 0; g_index_visits = 0; g_mat_visits = 0; g_tex_visits = 0;
    if (s_reads.trace) std::printf("    bridged run\n");
    s_reads.reset(true);
    s_br = br;
    s_ho.taken = false;
    execute(j, true, nat);
    if (nat.st.effects_started && nat.rc != W6Status::kOk) {
        why = gt5p_native_w6_status_str(nat.rc);
        std::string w;
        if (!same_events(ref, nat, std::min(ref.ev.size(), nat.ev.size()), w)) { why += " after a different prefix: " + w; return kWrong; }
        if (nat.rc == W6Status::kErrorEffectSinkFailed && !ref.res.done) return kRefFailed; /* both stop: a record the capture lacks */
        return nat.rc == W6Status::kErrorInputChanged ? kInputChanged : kTerminal;
    }
    if (!ref.res.done) { why = "reference failed"; return kRefFailed; }
    if (nat.rc != W6Status::kOk) { why = gt5p_native_w6_status_str(nat.rc); return kDeclined; }
    if (s_ho.taken && (g_resumed != 2 || g_visits_at_resume != 0)) { why = "lifted code ran before the resume, or the resume did not reach its entry"; return kWrong; }
    if (!nat.res.done) { why = "bridged run did not finish"; return kWrong; }
    return same_events(ref, nat, (size_t)-1, why) && same_handoff(ref, nat, why) && same_matrix_state(ref, nat, why) ? kExact : kWrong;
}

/* The gets of one address range, in order and with their extents (lifted ones and the native pass's own) */
static std::vector<std::pair<uint32_t, uint32_t>> s_gets;
static uint32_t s_gets_lo, s_gets_hi;
static void note_read(Run* r, uint32_t ea, uint32_t size, int kind, const void* data) {
    if (s_gets_hi && (kind == kLifted || kind == kSemantic) && ea < s_gets_hi && ea + size > s_gets_lo) s_gets.push_back({ea, size});
    for (size_t k = 0; s_reads.trace && k < 1; ++k)
        if (s_reads.trace_ea >= ea && s_reads.trace_ea < ea + size) {
            static const char* const nm[] = {"lifted semantic", "native semantic", "native recognition", "native observation"};
            std::printf("      %s read of %08X[%u] at effect ordinal %u%s: word %08X\n", nm[kind], ea, size, r->ordinal,
                        g_resumed ? " (after the hand-off)" : "", be32((const uint8_t*)data + (s_reads.trace_ea - ea)));
        }
    if (s_reads.writes.empty() || kind == kRecognition || (kind == kObservation && !s_reads.raw_align)) return;
    uint32_t seen[16], count = 0;
    for (const auto& w : s_reads.writes) {
        if (w.ea < ea || w.ea >= ea + size) continue;
        bool first = true;
        for (uint32_t k = 0; k < count; ++k) first &= seen[k] != w.ea;
        if (first && count < 16) { seen[count++] = w.ea; s_reads.n[w.ea]++; }
    }
    for (const auto& w : s_reads.writes)
        if (w.ea >= ea && w.ea < ea + size && w.after == s_reads.n[w.ea]) {
            uint8_t b[4];
            put_be32(b, w.value);
            r->mem.write_region(w.at, b, 4);
            if (s_reads.trace) std::printf("      writer: after read %u of %08X, %08X = %08X\n", w.after, w.ea, w.at, w.value);
        }
}

/* The built state against the lifted one at the same boundary: everything but kDead must be the same bytes. */
static bool state_identical(const Job& j, uint32_t k, std::string& why, uint32_t* differing_dead) {
    static Run r;
    static uint8_t want[262144], wg[2048];
    s_br = Bridge{};
    g_resumed = 0; g_visits = 0; g_watch = (int)k; g_cut = 0;
    execute(j, false, r);
    if (g_visits <= (int)k) { why = "boundary not reached"; return false; }
    std::memcpy(want, g_seen_ls, sizeof want); std::memcpy(wg, g_seen_gpr, sizeof wg);
    const uint32_t wl = g_seen_latch;
    g_watch = -1; g_visits = 0; g_cut = 1;
    s_br.stop = k;
    execute(j, true, r);
    g_cut = 0;
    if (g_resumed != 2) { why = "no resume"; return false; }
    char t[160];
    const uint32_t sp1 = 0x3F750u;
    for (uint32_t a = 0; a < 262144; ++a) {
        if (want[a] == g_seen_ls[a]) continue;
        if (dead(a)) { ++*differing_dead; continue; }
        if (a >= sp1 + 0x10u && a < sp1 + 0x14u) continue; /* saved return address: 0x549C for 0x5450 */
        std::snprintf(t, sizeof t, "entry %u, local store %05X: lifted %02X, built %02X", k, a, want[a], g_seen_ls[a]);
        why = t;
        return false;
    }
    for (int g = 0; g < 128; ++g) {
        const bool whole = g == 1 || g == 86 || g == 87 || g == 88 || g == 89 || g == 90 || g == 92 || g == 99 || (g >= 101);
        const bool word = g == 91 || g == 93 || g == 94 || g == 95 || g == 97;
        if ((whole && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 16)) || (word && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 4))) {
            std::snprintf(t, sizeof t, "entry %u, register %d", k, g); why = t; return false;
        }
    }
    if (k && wl != g_seen_latch) /* before the first entry the next command is its list read, which sets it */ { std::snprintf(t, sizeof t, "entry %u, tag %u/%u", k, wl, g_seen_latch); why = t; return false; }
    return true;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    ref_init_images();
    Job base;
    if (argc < 2 || !load_job(argv[1], base)) return 2;
    bool ok = true;
    std::string why;
    static Run ref;
    execute(base, false, ref);
    if (!ref.res.done) return 2;
    const uint32_t ph = ref.entry.pass_ea, n_ord = ref.ordinal;
    Job probe = base;
    const ListPass lp = list_pass_of(probe, ph);
    const uint32_t alloc = be32(ref.entry_ls.data() + 0x39BCC);
    /* which entries have effects: their visibility lines appear in the log */
    const uint32_t node_tab = be32(base.ls.data() + 0x2C400 + 0x30);
    const auto subs = reads_at(probe, 0x29E70u, 48);
    const uint32_t K = lp.count;
    std::printf("list of %u entries, %zu events (pass from %zu), %u command ordinals\n", K, ref.ev.size(), ref.events_at_pass, n_ord);

    /* Events done by the native prefix per boundary */
    std::vector<size_t> done(K + 1);
    {
        Tally t;
        uint32_t lo = ~0u, hi = 0, dd = 0, same = 0;
        for (uint32_t k = 0; k <= K; ++k) {
            Bridge b; b.stop = k;
            const int v = cont_check(base, b, why);
            t.n[v]++;
            if (v == kWrong) std::printf("    WRONG entry %u: %s\n", k, why.c_str());
            lo = std::min(lo, s_ho.ls_bytes); hi = std::max(hi, s_ho.ls_bytes);
            static Run cut;
            g_resumed = 0; g_visits = 0; g_cut = 1; s_br = b;
            execute(base, true, cut);
            g_cut = 0;
            done[k] = cut.ev.size();
            if (state_identical(base, k, why, &dd)) ++same; else std::printf("    STATE %s\n", why.c_str());
        }
        ok &= report("hand-off at every boundary (0..count)", t, K + 1);
        ok &= same == K + 1;
        std::printf("[%s] state identical to the lifted checkpoint outside the dead ranges: %u of %u; %u to %u bytes of local store written, 128 registers\n",
                    same == K + 1 ? "PASS" : "FAIL", same, K + 1, lo, hi);
        std::printf("    events issued by the native prefix:");
        for (uint32_t k = 0; k <= K; ++k) if (k == 0 || done[k] != done[k - 1]) std::printf(" %zu from entry %u", done[k], k);
        std::printf(" (of %zu)\n", ref.ev.size());
    }
    uint32_t draw_a = 0, draw_b = 0;
    for (uint32_t k = 0; k < K; ++k) if (done[k + 1] != done[k]) { if (!draw_a) draw_a = k; draw_b = k; }
    std::vector<uint32_t> stops; /* first, each one where the event count changes and its neighbours, last */
    for (uint32_t k = 0; k <= K; ++k)
        if (k == 0 || k == K || done[k] != done[k - 1] || (k < K && done[k + 1] != done[k])) stops.push_back(k);

    {
        Tally t;
        for (uint32_t k : stops)
            for (uint32_t s = 1; s <= 40; ++s) {
                Bridge b; b.stop = k;
                b.poison_in = (s & 1) ? s * 7919u : 0; b.poison_out = (s & 2) || !(s & 1) ? s * 104729u : 0;
                note(t, cont_check(base, b, why, &ref), "poisoned irrelevant state", why);
            }
        ok &= report("irrelevant incoming and outgoing registers and local store poisoned", t, (uint32_t)stops.size() * 40);
    }
    {
        /* list order, repeats, out-of-range entries; flush boundaries; cache state; culling */
        Tally t, u, c, m;
        Job b2 = base;
        for (int it = 0; it < 600; ++it) {
            Job j = base;
            const uint32_t n = 1 + rnd() % K;
            j.wr32(lp.rec + 0x50, n);
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t r = rnd() % 16u;
                /* the drawing nodes often, so that caches are warm at the boundary */
                j.wr32(lp.list + i * 4, r == 0 ? 0xFFFFFFFFu : r < 8 ? b2.rd32(lp.list + stops[rnd() % stops.size()] % K * 4) : b2.rd32(lp.list + rnd() % K * 4));
            }
            Bridge b; b.stop = rnd() % (n + 1); b.poison_in = rnd(); b.poison_out = rnd();
            note(t, cont_check(j, b, why), "list order and repeats", why);
        }
        for (int it = 0; it < 600; ++it) {
            Job j = base;
            for (uint32_t s : subs) j.wr32(s + 0x14, rnd() % ((it & 1) ? 30000u : 3000u));
            const uint32_t cnt = j.rd32(alloc + 0x48);
            if (cnt && (it & 2)) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 0x100u) * 16u);
            for (uint32_t i = 0; i < K; ++i) if (rnd() % 3 == 0) j.wr32(lp.list + i * 4, b2.rd32(lp.list + stops[rnd() % stops.size()] % K * 4));
            Bridge b; b.stop = rnd() % (K + 1); b.poison_out = rnd();
            note(u, cont_check(j, b, why), "flush and slab boundaries", why);
        }
        for (int it = 0; it < 400; ++it) { /* matrix cache, bindings, groups, MFC tag seen at the entry */
            Job j = base;
            put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) ^ ((it & 1) ? 0x10u : 0) ^ (rnd() << 8));
            put_be32(j.ls.data() + 0x39A88, rnd());
            put_be32(j.ls.data() + 0x39B04, rnd());
            put_be32(j.ls.data() + 0x39B08, rnd() & 1u);
            j.ls[0x39B0C] = (rnd() & 1) ? 4 : (uint8_t)rnd(); j.ls[0x39B2C] = (rnd() & 1) ? 4 : (uint8_t)rnd();
            put_be32(j.ls.data() + 0x38010, rnd() & 0x3Fu);
            j.ls[0x275C0] = (uint8_t)rnd(); j.ls[0x275C1] = (uint8_t)rnd(); /* flag bytes the setup keeps part of */
            for (uint32_t a : {0x275B3u, 0x275C2u, 0x275C3u, 0x3F77Cu, 0x3F788u, 0x3F79Cu}) j.ls[a] = (uint8_t)rnd();
            Bridge b; b.stop = stops[rnd() % stops.size()]; b.poison_out = rnd();
            note(m, cont_check(j, b, why), "cache state", why);
        }
        for (int it = 0; it < 400; ++it) { /* culling: cull switch, model matrix, boxes, visibility flag already set */
            Job j = base;
            const uint32_t cam = lp.cam;
            if (it & 1) j.wr32(cam + 0x850, rnd() & 1u);
            if (it & 2) { const uint32_t e = 0x388C0u + (rnd() % 16u) * 4; float f = rndf(-3, 3); uint32_t x; std::memcpy(&x, &f, 4); put_be32(j.ls.data() + e, x); put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) | 0x10u); }
            if (it & 4) { const uint32_t nd = node_tab + (b2.rd32(lp.list + stops[rnd() % stops.size()] % K * 4) % 230u) * 48u; uint32_t v = 0; uint8_t raw[4];
                if (j.mem.read((nd + 0x2E) & ~3u, raw, 4)) { v = be32(raw); j.wr32((nd + 0x2E) & ~3u, v | 0x2000u); } }
            Bridge b; b.stop = rnd() % (K + 1); b.poison_out = rnd();
            note(c, cont_check(j, b, why), "culling", why);
        }
        ok &= report("list order, repeats and out-of-range entries, random boundary", t, 300);
        ok &= report("index counts and allocator room (flush and slab boundaries), random boundary", u, 300);
        ok &= report("matrix, binding, group and flag-byte state", m, 100);
        ok &= report("culling", c, 100);
    }
    {
        /* Faults: every one must be rejected at some boundary; the live quadwords are counted, not assumed. */
        struct Fault { const char* what; Bridge b; };
        uint32_t caught = 0, total = 0;
        Job warm = base; /* the drawing nodes again and again */
        for (uint32_t i = 0; i < 12; ++i) warm.wr32(lp.list + i * 4, probe.rd32(lp.list + ((i & 1) ? draw_b : draw_a) * 4));
        warm.wr32(lp.rec + 0x50, 12);
        Job one = warm; /* and with one material, so that the texture stays bound across entries */
        for (uint32_t s : subs) one.wr32(s + 4, (one.rd32(s + 4) & 0xFFFFu) | (one.rd32(subs[0] + 4) & 0xFFFF0000u));
        static Run warm_ref, one_ref;
        execute(warm, false, warm_ref);
        execute(one, false, one_ref);
        auto must = [&](const char* what, auto make) {
            uint32_t hits = 0, n = 0;
            for (uint32_t k : stops) { Bridge b; b.stop = k; if (!make(b, k)) continue; ++n; if (cont_check(base, b, why, &ref) != kExact) ++hits; }
            for (uint32_t k = 1; k <= 12; ++k) { Bridge b; b.stop = k; if (!make(b, k)) continue; ++n; if (cont_check(warm, b, why, &warm_ref) != kExact) ++hits; ++n; if (cont_check(one, b, why, &one_ref) != kExact) ++hits; }
            { Bridge b; b.stop = 3; if (cont_check(warm, b, why, &warm_ref) != kExact || cont_check(one, b, why, &one_ref) != kExact) { std::printf("    the unfaulted control failed: %s\n", why.c_str()); ok = false; } }
            ++total; caught += hits != 0;
            std::printf("    %s: %s (%u of %u boundaries)\n", hits ? "caught" : "MISSED", what, hits, n);
        };
        must("the last entry's effects are issued twice (index and cursor one behind)", [&](Bridge& b, uint32_t k) {
            if (!k || (k > 12 && done[k] == done[k - 1])) return false;
            b.regs.push_back({97, {k - 1, k - 1, k - 1, k - 1}}); b.regs.push_back({94, {lp.list + (k - 1) * 4, 4, 0, 0}}); return true; });
        must("an entry is skipped (index and cursor one ahead)", [&](Bridge& b, uint32_t k) {
            if (k >= K || (k > 12 && done[k + 1] == done[k])) return false;
            b.regs.push_back({97, {k + 1, k + 1, k + 1, k + 1}}); b.regs.push_back({94, {lp.list + (k + 1) * 4, 4, 0, 0}}); return true; });
        must("one more allocator pair", [&](Bridge& b, uint32_t) { b.extra = 1; return true; });
        must("one more visibility pair", [&](Bridge& b, uint32_t) { b.extra = 2; b.vis_ea = node_tab + (probe.rd32(lp.list + (stops[1] % K) * 4) % 230u) * 48u + 0x2Eu; return true; });
        must("the saved return address is stale", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F760u, {0, 1, 0x57, 0xA8}}); return true; });
        must("the lifted return address 0x5450, which is no entry", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F760u, {0, 0, 0x54, 0x50}}); return true; });
        must("the stack pointer is the caller's", [&](Bridge& b, uint32_t) { b.regs.push_back({1, {0x3F750u, 0, 0, 0}}); return true; });
        must("a callee-saved register of the job is lost", [&](Bridge& b, uint32_t) { b.regs.push_back({110, {1, 2, 3, 4}}); return true; });
        must("the model argument is lost", [&](Bridge& b, uint32_t k) { if (k >= K) return false; b.regs.push_back({103, {0x2C800u, 0, 0, 0}}); return true; });
        must("the write position is one word behind", [&](Bridge& b, uint32_t k) { if (!k) return false; b.ls.push_back({0x3800Bu, {(uint8_t)0}}); return true; });
        must("the stream's guest address is stale", [&](Bridge& b, uint32_t) { b.ls.push_back({0x39BF4u, {0x46, 0, 0, 0}}); return true; });
        must("the MFC tag channel is stale", [&](Bridge& b, uint32_t k) { if (k < K && k != 12) return false; b.latch_xor = 1; return true; });
        must("the texture cache is cold", [&](Bridge& b, uint32_t) { b.ls.push_back({0x27670u, std::vector<uint8_t>(12, 0)}); return true; });
        must("the vertex-format cache is cold", [&](Bridge& b, uint32_t) { b.ls.push_back({0x275D0u, std::vector<uint8_t>(4, 0)}); return true; });
        must("the state cache is cold", [&](Bridge& b, uint32_t) { b.ls.push_back({0x275CCu, std::vector<uint8_t>(4, 0)}); return true; });
        must("the once-only register is sent again", [&](Bridge& b, uint32_t) { b.ls.push_back({0x275DCu, std::vector<uint8_t>(4, 0xFF)}); return true; });
        must("the vertex program is uploaded again", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3885Cu, std::vector<uint8_t>(4, 0)}); return true; });
        must("the pass header copy is missing its flags", [&](Bridge& b, uint32_t k) { if (k >= K) return false; b.ls.push_back({0x27580u + 0x20, std::vector<uint8_t>(16, 0)}); return true; });
        must("the surface groups are sent again", [&](Bridge& b, uint32_t) { b.ls.push_back({0x38010u, {0, 0, 0, 0x2}}); return true; });
        std::printf("[%s] planted bridge faults: %u of %u caught\n", caught == total ? "PASS" : "FAIL", caught, total);
        ok &= caught == total;

        /* Which of the built quadwords matter on this fixture (liveness by substitution, not a proof) */
        static uint8_t entry_ls[262144];
        std::memcpy(entry_ls, ref.entry_ls.data(), sizeof entry_ls);
        for (uint32_t k : {0u, stops[stops.size() / 2], K}) {
            uint32_t built = 0, matter = 0;
            Bridge b; b.stop = k;
            cont_check(base, b, why, &ref);
            static uint8_t have[262144];
            std::memcpy(have, g_seen_ls, sizeof have);
            for (uint32_t q = 0x100; q < 262144; q += 16) {
                if (std::memcmp(have + q, entry_ls + q, 16) == 0) continue;
                ++built;
                b.stale_q = q;
                if (cont_check(base, b, why, &ref) != kExact) ++matter;
            }
            std::printf("    entry %u: %u quadwords differ from the pass's entry, %u break the job on this fixture when left stale\n", k, built, matter);
        }
    }
    {
        /* Late values. First the list index: changed between two effects, at every entry. */
        Tally t0, t1;
        uint32_t handed = 0;
        const uint32_t some[] = {0xFFFFFFFFu, probe.rd32(lp.list), probe.rd32(lp.list + stops[stops.size() / 2] % K * 4), probe.rd32(lp.list + (K - 1) * 4)};
        for (uint32_t at = 2; at <= n_ord; ++at)
            for (uint32_t i = 0; i < K; ++i)
                for (uint32_t v : some) {
                    if (v == probe.rd32(lp.list + i * 4)) continue;
                    Job j = base;
                    j.write_at(at, lp.list + i * 4, v);
                    Bridge b;
                    t0.n[cont_check(j, b, why)]++;
                    b.mid = true;
                    note(t1, cont_check(j, b, why), "late list index", why);
                    handed += s_ho.taken;
                }
        report("late list index, without the bridge (for comparison)", t0, 0);
        ok &= report("late list index, with the bridge", t1, 100) && t1.n[kInputChanged] == 0 && t1.n[kTerminal] == 0;
        std::printf("    %u runs handed over\n", handed);
    }
    std::printf("=== CONTINUATION %s ===\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
'''


def build(tdir: pathlib.Path, main_text: str | None = None) -> pathlib.Path:
    h = base.HARNESS_CPP
    h = swap(h, 'static int  h_rd(void* u, uint32_t ea, void* d, uint32_t n) { return ((Run*)u)->mem.read(ea, d, n); }',
             'extern "C" { extern int g_w6_semantic, g_w6_running; }\nstatic void note_read(Run* r, uint32_t ea, uint32_t size, int kind, const void* data);\nstatic int  h_rd(void* u, uint32_t ea, void* d, uint32_t n) { const int ok = ((Run*)u)->mem.read(ea, d, n); if (ok) note_read((Run*)u, ea, n, 0, d); return ok; }')
    h = swap(h, 'explicit Reader(SparseGuestMem& mm) : m(mm) {}', 'Run* run = nullptr;\n    explicit Reader(SparseGuestMem& mm, Run* r = nullptr) : m(mm), run(r) {}')
    h = swap(h, 'bool read(uint32_t ea, void* dst, uint32_t n) override { return m.read(ea, dst, n); }',
             'bool read(uint32_t ea, void* dst, uint32_t n) override;')
    h = swap(h, 'Reader rd(r->mem);', 'Reader rd(r->mem, r);')
    h = swap(h, 'static int  h_rd(', 'bool Reader::read(uint32_t ea, void* dst, uint32_t n) { const bool ok = m.read(ea, dst, n); if (run && ok) note_read(run, ea, n, g_w6_semantic ? 1 : g_w6_running ? 3 : 2, dst); return ok; }\nstatic int  h_rd(')
    main_text = main_text or MAIN
    h = swap(h, '#include <algorithm>', '#include <algorithm>\n#include <array>')
    h = swap(h, 'r->rc = gt5p_native_w6_pass(ls, en, rd, sink, &r->st);', 'r->rc = bridge_pass(ls, en, rd, sink, &r->st);')
    h = swap(h, 'if (r->rc == W6Status::kOk) return 1;', 'if (r->rc == W6Status::kOk) return bridge_taken() ? 3 : 1;')
    h = swap(h, 'struct Reader : W6GuestMem {', 'static W6Status bridge_pass(uint8_t*, W6PassEntry&, W6GuestMem&, W6EffectSink&, W6CompileStats*);\nstatic bool bridge_taken();\nstruct Reader : W6GuestMem {')
    h = h[:h.rindex('int main(')] + swap(main_text, 'static int cont_check(', 'static bool bridge_taken() { return s_ho.taken; }\n\nstatic int cont_check(')
    g = base.REF_GLUE_C.replace('exit(2);', 'longjmp(s_out, 1);').replace('exit(4);', 'longjmp(s_out, 1);')
    g = '#include <setjmp.h>\nstatic jmp_buf s_out;\n' + swap(g, 'static jmp_buf s_out;', '')
    g = swap(g, 'int w6_entry_hook(spu_context* ctx) {', GLUE_EXTRA + 'int w6_entry_hook(spu_context* ctx) {\n    entry_room(ctx);\n    memcpy(g_entry_gpr, ctx->gpr, 2048);')
    g = swap(g, 'if (rc == 1) ctx->mfc_tag = tag;', 'if (rc == 1 || rc == 3) ctx->mfc_tag = tag;\n    if (rc == 3) return resume(ctx);')
    b = observed_body()
    (tdir / 'native.cpp').write_text(instrumented_native(), encoding='utf-8')
    for name, text in (('harness.cpp', h), ('glue.c', g), ('body.c', b)):
        (tdir / name).write_text(text, encoding='utf-8')
    clang, vcvars = base.find_clang(), base.find_vs_vcvars()
    inc = ' '.join(f'-I"{d}"' for d in (base.RUNTIME / 'runtime' / 'spu', base.RUNTIME / 'include', base.RUNTIME / 'runtime' / 'ppu', base.REPO / 'src', base.LIFTED_W6.parent))
    ref = '-O2 -msse4.1 -w -std=c17 -DNDEBUG -DSPU_CODEGEN_HELPERS -DSPU_LS_NO_PROBES'
    lines = ['@echo off', f'call "{vcvars}" >nul 2>&1']
    objs = []
    for src, fl in ((tdir / 'native.cpp', '-std=c++17 -O2 -msse4.1 -mfma -ffp-contract=off -Wall -Wextra'), (tdir / 'harness.cpp', '-std=c++17 -O2 -w'),
                    (tdir / 'glue.c', ref), (tdir / 'body.c', ref), (base.LIFTED_WWS, ref)):
        obj = tdir / (f'{len(objs)}.obj')
        objs.append(f'"{obj}"')
        lines.append(f'"{clang}" {fl} -D_CRT_SECURE_NO_WARNINGS {inc} -c "{src}" -o "{obj}" || exit /b 1')
    exe = tdir / 'cont.exe'
    lines.append(f'"{clang}" -o "{exe}" {" ".join(objs)} || exit /b 1')
    (tdir / 'build.cmd').write_text('\r\n'.join(lines) + '\r\n', encoding='utf-8')
    r = subprocess.run(['cmd', '/c', str(tdir / 'build.cmd')], capture_output=True, text=True)
    if r.returncode:
        sys.exit('BUILD FAILED:\n' + r.stdout + r.stderr)
    return exe


def instrumented_native() -> str:
    """The native source with its reads marked, and retired or faulty behaviours behind switches that only the negative controls
    set: look-ahead at an entry's index and submesh records, handing a changed index over to be read again, using the
    material as recognised, and reading a kept material again after the decision."""
    t = base.NATIVE_W6_CPP.read_text(encoding='utf-8')
    t = 'extern "C" { int g_w6_semantic, g_w6_running, g_w6_lookahead, g_w6_reread_index, g_w6_stale_material, g_w6_reread_material, g_w6_stale_texture, g_w6_reread_texture, g_w6_hit_reread; }\n' + t
    t = swap(t, '        return mem_.read(ea, dst, n);\n', '        g_w6_semantic = 1;\n        const bool got = mem_.read(ea, dst, n);\n        g_w6_semantic = 0;\n        return got;\n')
    t = swap(t, '        st.effects_started = true;\n        st.status = pl.list_pass', '        st.effects_started = true;\n        g_w6_running = 1;\n        st.status = pl.list_pass')
    t = swap(t, '    if (out) *out = st;\n    return st.status;\n}\n} // namespace', '    g_w6_running = 0;\n    if (out) *out = st;\n    return st.status;\n}\n} // namespace')
    t = swap(t, '    for (uint32_t i = 0; i < pl.list.size(); ++i) {\n        if (ho && i == ho->stop_at && state_known()) return hand_off(i, nullptr);\n', LOOK_AHEAD)
    t = swap(t, 'if (changed || !same_material(mat, cur->mat)) {', 'if (changed || (!same_material(mat, cur->mat) && !g_w6_stale_material)) {')
    t = swap(t, 'if (inside_ok && ho->mid_entry) return hand_off_inside(i, node, v, sub, cur, raw, size);', 'if (inside_ok && ho->mid_entry) { if (g_w6_reread_material) late.raw(cur->mat_ea - at, raw, size); return hand_off_inside(i, node, v, sub, cur, raw, size); }')
    # texture: the retired behaviours read it at recognition, or right after the material; the planted ones read again
    t = swap(t, '    uint32_t tex_ea = 0;\n};\n\nstruct ListNode {', '    uint32_t tex_ea = 0;\n    uint8_t early[52]{};\n};\n\nstruct ListNode {')
    t = swap(t, 'return tex_record_ok(tex) ? W6Status::kOk', 'std::memcpy(d.early, tex, 52);\n    return tex_record_ok(tex) ? W6Status::kOk')
    t = swap(t, '            const uint32_t here = visit_no++;\n', '            const uint32_t here = visit_no++;\n            uint8_t after_mat[52];\n            if (g_w6_stale_texture == 2 && !cur->opaque) late.raw(cur->tex_ea, after_mat, 52);\n')
    t = swap(t, '                    cur_tex_ea = d.tex_ea;\n', '                    cur_tex_ea = d.tex_ea;\n                    if (g_w6_stale_texture) std::memcpy(tex + at, g_w6_stale_texture == 2 ? after_mat : d.early, 52);\n')
    t = swap(t, '                        visit_no = here;\n                        return hand_off_inside(', '                        visit_no = here;\n                        if (g_w6_reread_texture) late.raw(d.tex_ea - at, tex, size);\n                        return hand_off_inside(')
    t = swap(t, 'if (d.tex_ea != cur_tex_ea) {', 'if (d.tex_ea != cur_tex_ea || g_w6_hit_reread) {')
    return swap(t, 'return hand_off(i, w); /* with the bytes', 'return hand_off(i, g_w6_reread_index ? nullptr : w); /* with the bytes')


LOOK_AHEAD = r'''    auto unsupported_ahead = [&](uint32_t i) {
        uint8_t w[4];
        if (!late.raw(pl.list_ea + i * 4u, w, 4) || rd_be32(w) != pl.list[i]) return true;
        if (pl.list[i] >= pl.nodes.size() || pl.nodes[pl.list[i]].skipped) return false;
        for (const ListVisit& v : pl.nodes[pl.list[i]].visits) {
            uint8_t sub[48];
            ListDraw d;
            bool drawn;
            if (!late.raw(pl.mdl.submesh_table_ea + v.submesh * 48u, sub, 48)) return true;
            if (std::memcmp(sub, v.rec, 48) != 0 && prepare_list_draw(ls, late, pl, sub, d, drawn) != W6Status::kOk) return true;
        }
        return false;
    };
    for (uint32_t i = 0; i < pl.list.size(); ++i) {
        if (ho && (i == ho->stop_at || (g_w6_lookahead && unsupported_ahead(i))) && state_known()) return hand_off(i, nullptr);
'''


def observed_body() -> str:
    """The temporary copy of the lifted body: the pass's entry and return hooks, and an observer at 0x157E0. At the entry a
    hook result of 3 leaves through the trampoline the hook set (host return to the call site's drain loop)."""
    b = base.patched_body()
    b = swap(b, 'if (w6_entry_hook(ctx)) { SPU_RET(ctx); }', '{ int _h = w6_entry_hook(ctx); if (_h == 3) return; if (_h) { SPU_RET(ctx); } }')
    e = 'void gt5p_b0173BF00_spu_func_000157E0(spu_context* ctx) {\n'
    b = swap(b, e, e + '        w6_boundary_hook(ctx);\n')
    n = 'void gt5p_b0173BF00_spu_func_00015334(spu_context* ctx) {\n'
    b = swap(b, n, n + '        w6_index_hook(ctx);\n')
    m = 'void gt5p_b0173BF00_spu_func_00011F40(spu_context* ctx) {\n'
    b = swap(b, m, m + '        w6_mid_hook(ctx);\n')
    q = 'void gt5p_b0173BF00_spu_func_00017DA8(spu_context* ctx) {\n'
    b = swap(b, q, q + '        w6_material_hook(ctx);\n')
    q = 'void gt5p_b0173BF00_spu_func_0000F4A0(spu_context* ctx) {\n'
    b = swap(b, q, q + '        w6_texture_hook(ctx);\n')
    b = b.replace('int w6_entry_hook(spu_context*);', 'void w6_texture_hook(spu_context*); int w6_entry_hook(spu_context*);', 1)
    b = b.replace('int w6_entry_hook(spu_context*);', 'void w6_material_hook(spu_context*); int w6_entry_hook(spu_context*);', 1)
    return swap(b, 'int w6_entry_hook(spu_context*);', 'int w6_entry_hook(spu_context*); void w6_boundary_hook(spu_context*); void w6_mid_hook(spu_context*); void w6_index_hook(spu_context*);')


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('fixture')
    ap.add_argument('--timeout', type=int, default=1800)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='native_w6_cont_') as td:
        exe = build(pathlib.Path(td))
        r = subprocess.run([str(exe), args.fixture], capture_output=True, text=True, timeout=args.timeout)
        print(r.stdout, r.stderr[-2000:] if r.returncode not in (0, 1) else '', sep='', flush=True)
        if r.returncode not in (0, 1):
            print(f'harness exit {r.returncode & 0xFFFFFFFF:#x}')
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
