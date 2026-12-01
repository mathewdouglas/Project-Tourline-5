#!/usr/bin/env python3
"""
Continuation inside a list entry, offline (trk_05): the native prefix of the node-list depth pass hands the operation to the
real lifted code at 0x11F40 of b0173BF00, a registered entry. One submesh record has been read (its only read, kept in
local store); nothing of that submesh operation was done, everything before it was.

    python scripts/test/native_w6_mid.py scratch/pv/w6_fixtures_trk/w6_job_05.bin

Built on native_w6_cont.py (the boundary between entries), same rules: no lifted prefix in the bridge, no checkpoint copied.
"""
from __future__ import annotations
import argparse
import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import native_w6_cont as cont  # noqa: E402

TESTS = r'''
static bool mid_state_identical(const Job& j, uint32_t v, std::string& why, uint32_t* differing_dead) {
    static Run r;
    static uint8_t want[262144], wg[2048];
    s_br = Bridge{};
    s_reads.reset(false);
    g_resumed = 0; g_visits = 0; g_mid_visits = 0; g_watch = -1; g_mid_watch = (int)v; g_cut = 0;
    execute(j, false, r);
    if (g_mid_visits <= (int)v) { why = "boundary not reached"; return false; }
    std::memcpy(want, g_seen_ls, sizeof want); std::memcpy(wg, g_seen_gpr, sizeof wg);
    const uint32_t wl = g_seen_latch;
    g_mid_watch = -1; g_visits = 0; g_mid_visits = 0; g_cut = 1;
    s_br.visit = v;
    execute(j, true, r);
    g_cut = 0;
    if (g_resumed != 2 || s_ho.pc != W6Handoff::kMidPc) { why = "no resume"; return false; }
    const uint32_t have = be32(g_seen_ls + 0x3F374);
    s_window_bytes = have > 512u ? 512u : have;
    char t[160];
    for (uint32_t a = 0; a < 262144; ++a) {
        if (want[a] == g_seen_ls[a]) continue;
        if (dead_mid(a)) { ++*differing_dead; continue; }
        /* the three saved return addresses: 0x549C for 0x5450, 0x157BC for 0x157A8, 0x15108 for 0x12F6C */
        if ((a & ~3u) == 0x3F760u || (a & ~3u) == 0x3F4F0u || (a & ~3u) == 0x3F300u) continue;
        std::snprintf(t, sizeof t, "operation %u, local store %05X: lifted %02X, built %02X", v, a, want[a], g_seen_ls[a]);
        why = t;
        return false;
    }
    for (int g = 0; g < 128; ++g) {
        const bool whole = g == 1 || g == 82 || g == 84 || g == 93 || g == 99 || g >= 101;
        const bool word = g == 80 || g == 81 || g == 83 || g == 90 || g == 91 || g == 92 || g == 94 || g == 95 || g == 97 || g == 98 || g == 100;
        if ((whole && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 16)) || (word && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 4))) {
            std::snprintf(t, sizeof t, "operation %u, register %d", v, g); why = t; return false;
        }
    }
    if (wl != g_seen_latch) { std::snprintf(t, sizeof t, "operation %u, tag %u/%u", v, wl, g_seen_latch); why = t; return false; }
    return true;
}

static uint32_t mid_count(const Job& j) {
    static Run r;
    s_reads.reset(false);
    g_resumed = 0; g_visits = 0; g_mid_visits = 0; g_mid_watch = -1; g_watch = -1; g_cut = 0;
    execute(j, false, r);
    return r.res.done ? (uint32_t)g_mid_visits : 0u;
}

/* Node programs written from scratch, as native_w6.py's: selects, jumps, draws, up to several windows. */
static void write_programs(Job& j, Job& b2, const std::vector<uint32_t>& nodes, const std::vector<uint32_t>& subs, uint32_t sub_tab, int it, bool longer = false) {
    uint32_t ea = 0x60000000u;
    for (uint32_t nd : nodes) {
        if (b2.rd32(nd + 0x18) == 0) continue;
        std::vector<uint8_t> c;
        const uint32_t want = longer ? 1500u + rnd() % 400u : it % 3 == 0 ? 40u + rnd() % 120u : it % 3 == 1 ? 380u + rnd() % 130u : 600u + rnd() % 900u;
        auto draw = [&] {
            const uint32_t k = (subs[rnd() % subs.size()] - sub_tab) / 48u;
            if (k < 256u && (rnd() & 1u)) c.insert(c.end(), {0x3B, uint8_t(k), 0}); else c.insert(c.end(), {0x3C, uint8_t(k >> 8), uint8_t(k), 0, 0});
        };
        while (c.size() + 60u < want) {
            switch (rnd() % 5u) {
                case 0: { const uint32_t skip = rnd() % 9u; c.push_back(0x09); c.push_back(uint8_t(skip)); for (uint32_t k = 0; k < skip; ++k) c.push_back(0xEE); break; }
                case 1: { const uint32_t skip = (rnd() & 3u) ? rnd() % 9u : rnd() % 400u; c.insert(c.end(), {0x0A, uint8_t(skip >> 8), uint8_t(skip)}); for (uint32_t k = 0; k < skip; ++k) c.push_back(0xEE); break; }
                case 2: {
                    const uint32_t n = rnd() % 5u, key = 10000u + rnd() % 3u;
                    c.insert(c.end(), {0x05, uint8_t(key >> 8), uint8_t(key), uint8_t(n)});
                    const size_t tab = c.size();
                    c.resize(tab + n * 2u);
                    std::vector<size_t> at;
                    for (int d = 0; d < 4; ++d) { at.push_back(c.size()); draw(); }
                    for (uint32_t e = 0; e < n; ++e) { const uint32_t rel = uint32_t(at[rnd() % 4u] - (tab + e * 2u + 2u)); c[tab + e * 2] = uint8_t(rel >> 8); c[tab + e * 2 + 1] = uint8_t(rel); }
                    break; }
                default: draw(); break;
            }
        }
        c.push_back(0);
        const uint32_t size = (uint32_t)c.size();
        c.resize(0x1000u);
        j.mem.write_region(ea, c.data(), (uint32_t)c.size());
        j.wr32(nd + 0x18, ea); j.wr32(nd + 0x1C, size);
        ea += 0x1000;
    }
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
    const auto subs = reads_at(probe, 0x29E70u, 48);
    const auto nodes = nodes_of(probe);
    const uint32_t alloc = be32(ref.entry_ls.data() + 0x39BCC), K = lp.count;
    const uint32_t sub_tab = be32(base.ls.data() + 0x2C400 + 0x38), node_tab = be32(base.ls.data() + 0x2C400 + 0x30);
    const uint32_t V = mid_count(base);
    /* the two drawing entries */
    uint32_t draw_a = 0, draw_b = 0;
    for (uint32_t k = 0; k < K; ++k) { Job j = base; j.wr32(lp.rec + 0x50, k + 1); Job i = base; i.wr32(lp.rec + 0x50, k ? k : 1); if (mid_count(j) > (k ? mid_count(i) : 0u)) { if (!draw_a) draw_a = k; draw_b = k; } }
    Job again = base;
    for (uint32_t i = 0; i < 12; ++i) again.wr32(lp.list + i * 4, probe.rd32(lp.list + ((i & 1) ? draw_b : draw_a) * 4));
    again.wr32(lp.rec + 0x50, 12);
    const uint32_t W = mid_count(again);
    std::printf("list of %u entries (drawing entries %u and %u), %u submesh operations, %u in the repeated list\n", K, draw_a, draw_b, V, W);

    for (int which = 0; which < 2; ++which) {
        const Job& from = which ? again : base;
        const uint32_t n = which ? W : V;
        static Run r;
        s_reads.reset(false);
        execute(from, false, r);
        Tally t, p;
        uint32_t same = 0, dd = 0, lo = ~0u, hi = 0;
        std::string events;
        size_t last = ~(size_t)0;
        for (uint32_t v = 0; v < n; ++v) {
            Bridge b; b.visit = v;
            note(t, cont_check(from, b, why, &r), "hand-off", why);
            lo = std::min(lo, s_ho.ls_bytes); hi = std::max(hi, s_ho.ls_bytes);
            if (!s_ho.taken || s_ho.pc != W6Handoff::kMidPc || s_ho.visit != v) { ok = false; std::printf("    not taken at %u\n", v); }
            static Run cut;
            g_resumed = 0; g_visits = 0; g_mid_visits = 0; g_cut = 1; s_br = b;
            execute(from, true, cut);
            g_cut = 0;
            if (cut.ev.size() != last) { last = cut.ev.size(); events += " " + std::to_string(last) + " from " + std::to_string(v); }
            if (mid_state_identical(from, v, why, &dd)) ++same; else if (same + 5 > v) std::printf("    STATE %s\n", why.c_str());
            for (uint32_t s = 1; s <= 12; ++s) {
                Bridge q = b; q.poison_in = (s & 1) ? s * 7919u + v : 0; q.poison_out = (s & 2) || !(s & 1) ? s * 104729u + v : 0;
                note(p, cont_check(from, q, why, &r), "poisoned", why);
            }
        }
        ok &= report(which ? "hand-off at every submesh operation, repeated list" : "hand-off at every submesh operation, captured list", t, n);
        ok &= report("the same with irrelevant registers and local store poisoned", p, n * 12);
        ok &= same == n;
        std::printf("[%s] state identical to the lifted checkpoint outside the dead ranges: %u of %u; %u to %u bytes of local store written\n", same == n ? "PASS" : "FAIL", same, n, lo, hi);
        std::printf("    events issued before the hand-off:%s (of %zu)\n", events.c_str(), r.ev.size());
    }
    {
        Tally pr, fl, cs, cu, zd;
        uint32_t refilled = 0, program_state = 0, program_checked = 0, dd = 0;
        for (int it = 0; it < 1200; ++it) {
            Job j = base;
            write_programs(j, probe, nodes, subs, sub_tab, it);
            for (uint32_t i = 0; i < K; ++i) if (rnd() % 12 == 0) j.wr32(lp.list + i * 4, probe.rd32(lp.list + ((rnd() & 1) ? draw_b : draw_a) * 4));
            if (it & 1) { const uint32_t cnt = j.rd32(alloc + 0x48); if (cnt) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x200u + (rnd() % 0x180u) * 16u); for (uint32_t q : subs) j.wr32(q + 0x14, 1u + rnd() % 2000u); }
            const uint32_t n = mid_count(j);
            if (!n) { pr.n[kRefFailed]++; continue; }
            Bridge b; b.visit = it % 4 == 0 ? n - 1 : rnd() % n; b.poison_out = (it & 2) ? rnd() : 0;
            note(pr, cont_check(j, b, why), "written program", why);
            if (s_ho.taken && be32(g_seen_ls + 0x3F370) != be32(g_seen_ls + 0x3F37C)) ++refilled;
            if (!b.poison_out && s_ho.taken && it % 8 == 0) { ++program_checked; if (mid_state_identical(j, b.visit, why, &dd)) ++program_state; else std::printf("    STATE %s\n", why.c_str()); }
        }
        for (int it = 0; it < 800; ++it) {
            Job j = (it & 4) ? again : base;
            for (uint32_t s : subs) j.wr32(s + 0x14, (it % 5) ? rnd() % ((it & 1) ? 30000u : 3000u) : (rnd() & 1u) * 100u);
            const uint32_t cnt = j.rd32(alloc + 0x48);
            if (cnt && (it & 2)) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 0x100u) * 16u);
            const uint32_t n = (it & 4) ? W : V;
            Bridge b; b.visit = rnd() % n; b.poison_out = rnd();
            note(fl, cont_check(j, b, why), "flush and slab boundaries", why);
        }
        for (int it = 0; it < 600; ++it) {
            Job j = (it & 1) ? again : base;
            put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) ^ ((it & 2) ? 0x10u : 0) ^ (rnd() << 8));
            put_be32(j.ls.data() + 0x39A88, rnd()); put_be32(j.ls.data() + 0x39B04, rnd()); put_be32(j.ls.data() + 0x39B08, rnd() & 1u);
            j.ls[0x39B0C] = (rnd() & 1) ? 4 : (uint8_t)rnd(); j.ls[0x39B2C] = (rnd() & 1) ? 4 : (uint8_t)rnd();
            put_be32(j.ls.data() + 0x38010, rnd() & 0x3Fu);
            j.ls[0x275C0] = (uint8_t)rnd(); j.ls[0x275C1] = (uint8_t)rnd();
            const uint32_t n = mid_count(j);
            if (!n) { cs.n[kRefFailed]++; continue; }
            Bridge b; b.visit = rnd() % n; b.poison_out = rnd();
            note(cs, cont_check(j, b, why), "cache state", why);
        }
        for (int it = 0; it < 600; ++it) {
            Job j = (it & 8) ? again : base;
            if (it & 1) j.wr32(lp.cam + 0x850, rnd() & 1u);
            if (it & 2) { const uint32_t e = 0x388C0u + (rnd() % 16u) * 4; float f = rndf(-3, 3); uint32_t x; std::memcpy(&x, &f, 4); put_be32(j.ls.data() + e, x); put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) | 0x10u); }
            if (it & 4) { const uint32_t nd = (node_tab + probe.rd32(lp.list + ((rnd() & 1) ? draw_b : draw_a) * 4) * 48u + 0x2Eu) & ~3u; j.wr32(nd, j.rd32(nd) | 0x2000u); }
            const uint32_t n = mid_count(j);
            if (!n) { cu.n[kRefFailed]++; continue; }
            Bridge b; b.visit = rnd() % n; b.poison_out = rnd();
            note(cu, cont_check(j, b, why), "culling", why);
        }
        for (int it = 0; it < 400; ++it) { /* operations that draw nothing: another level of detail; all of them; only before or after */
            Job j = (it & 1) ? again : base;
            for (uint32_t s : subs) if (it % 4 == 0 || rnd() % 2) j.wr32(s + 4, (j.rd32(s + 4) & 0xFFFF00FFu) | 0x200u);
            Bridge b; b.visit = rnd() % ((it & 1) ? W : V); b.poison_out = rnd();
            note(zd, cont_check(j, b, why), "nothing drawn", why);
        }
        ok &= report("node programs written from scratch (selects, jumps, window refills)", pr, 400);
        std::printf("    of them handed over with a refilled window: %u; state identical in %u of %u compared\n", refilled, program_state, program_checked);
        ok &= refilled > 50 && program_state == program_checked;
        ok &= report("index counts and allocator room", fl, 600);
        ok &= report("matrix, binding, group and flag-byte state", cs, 200);
        ok &= report("culling", cu, 100);
        ok &= report("operations that draw nothing", zd, 300);
    }
    {
        Job one = again; /* one material: the texture stays bound */
        for (uint32_t s : subs) one.wr32(s + 4, (one.rd32(s + 4) & 0xFFFFu) | (one.rd32(subs[0] + 4) & 0xFFFF0000u));
        Job prog = again; /* programs longer than a window */
        for (int tries = 2; tries < 200; tries += 3) { prog = again; write_programs(prog, probe, nodes, subs, sub_tab, tries, true); if (mid_count(prog) > 400) break; }
        struct Base { const Job* j; uint32_t n; };
        static Run refs[4];
        const Base bases[4] = { {&base, V}, {&again, W}, {&one, W}, {&prog, mid_count(prog)} };
        for (int i = 0; i < 4; ++i) { s_reads.reset(false); execute(*bases[i].j, false, refs[i]); }
        uint32_t caught = 0, total = 0;
        for (int i = 0; i < 4; ++i) for (uint32_t v : {0u, bases[i].n / 2, bases[i].n - 1}) { Bridge b; b.visit = v; if (cont_check(*bases[i].j, b, why, &refs[i]) != kExact) { ok = false; std::printf("    the unfaulted control failed: %d %u %s\n", i, v, why.c_str()); } }
        auto must = [&](const char* what, auto make, bool equivalent = false) {
            uint32_t hits = 0, n = 0;
            for (int i = 0; i < 4; ++i)
                for (uint32_t v = 0; v < bases[i].n; v += bases[i].n > 60 ? 7 : 1) {
                    Bridge b; b.visit = v;
                    Bridge probe_run = b; /* the state there, for faults that change what was built */
                    cont_check(*bases[i].j, probe_run, why, &refs[i]);
                    if (!make(b, v)) continue;
                    ++n;
                    if (cont_check(*bases[i].j, b, why, &refs[i]) != kExact) ++hits;
                }
            if (equivalent) { std::printf("    no effect on this shape, %s: %u of %u differ (held by the byte comparison only)\n", what, hits, n); return; }
            ++total; caught += hits != 0;
            std::printf("    %s: %s (%u of %u)\n", hits ? "caught" : "MISSED", what, hits, n);
        };
        auto word = [](uint32_t v) { std::vector<uint8_t> b(4); put_be32(b.data(), v); return b; };
        auto seen = [](uint32_t a) { return be32(g_seen_ls + a); };
        must("one more visibility pair", [&](Bridge& b, uint32_t) { b.extra = 2; b.vis_ea = node_tab + probe.rd32(lp.list + draw_a * 4) * 48u + 0x2Eu; return true; });
        must("one more allocator pair", [&](Bridge& b, uint32_t) { b.extra = 1; return true; });
        must("the whole entry runs again (resume before its first operation)", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F378u, word(0x2AC00u)}); b.ls.push_back({0x3F370u, word(seen(0x3F37C))}); return true; });
        must("the operation is drawn twice (cursor at its own opcode)", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F378u, word(seen(0x3F378) - (g_seen_ls[seen(0x3F378) - 5] == 0x3C ? 5u : 3u))}); return true; });
        must("the operation is skipped (the next record in its place)", [&](Bridge& b, uint32_t v) { std::vector<uint8_t> rec(48); Job t = base; if (!t.mem.read(subs[(v + 1) % subs.size()], rec.data(), 48)) return false; b.ls.push_back({0x29E70u, rec}); return true; });
        must("the next operation is skipped (cursor one opcode on)", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F378u, word(seen(0x3F378) + 5u)}); return true; });
        must("the program window is stale", [&](Bridge& b, uint32_t) { b.ls.push_back({0x2AC00u, std::vector<uint8_t>(512, 0)}); return true; });
        must("the window's guest address is the program's start", [&](Bridge& b, uint32_t) { if (seen(0x3F370) == seen(0x3F37C)) return false; b.ls.push_back({0x3F370u, word(seen(0x3F37C))}); return true; });
        must("the window is 16 bytes off", [&](Bridge& b, uint32_t) { std::vector<uint8_t> w(g_seen_ls + 0x2AC10, g_seen_ls + 0x2AE00); b.ls.push_back({0x2AC00u, w}); return true; });
        must("the bytes left in the program are too few", [&](Bridge& b, uint32_t) { if (seen(0x3F374) <= 512u) return false; b.ls.push_back({0x3F374u, word(0)}); return true; });
        must("the interpreter's return address 0x12F6C, which is no entry", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F300u, word(0x12F6Cu)}); return true; });
        must("the node's return address 0x157A8, which is no entry", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F4F0u, word(0x157A8u)}); return true; });
        must("the node returns to the node call 0x15794", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F4F0u, word(0x15794u)}); return true; });
        must("the list cursor is one entry on", [&](Bridge& b, uint32_t) { b.regs.push_back({97, {s_ho.gpr[97][0] + 1, 0, 0, 0}}); return true; });
        must("the list stride is lost", [&](Bridge& b, uint32_t) { b.regs.push_back({100, {0, 0, 0, 0}}); return true; });
        must("the model is lost", [&](Bridge& b, uint32_t) { b.regs.push_back({82, {0x2C800u, 0, 0, 0}}); return true; });
        must("the saved model of the interpreter is lost", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F240u, word(0x2C800u)}); return true; });
        must("the saved pass struct of the interpreter is lost", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F250u, word(0x3F000u)}); return true; });
        must("a job register is lost", [&](Bridge& b, uint32_t) { b.regs.push_back({110, {1, 2, 3, 4}}); return true; });
        must("the node frame's base register is lost", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3F210u, word(16)}); return true; });
        must("the shader-pass cache is cold", [&](Bridge& b, uint32_t) { if (!seen(0x275C8)) return false; b.ls.push_back({0x275C8u, word(0)}); return true; }, true); /* binding again finds the programs held: reads only */
        must("the shader-pass cache is warm too early", [&](Bridge& b, uint32_t) { if (seen(0x275C8)) return false; b.ls.push_back({0x275C8u, word(0x47016464u)}); return true; });
        must("the fragment and vertex program caches are cold", [&](Bridge& b, uint32_t) { if (!seen(0x275D4)) return false; b.ls.push_back({0x275C8u, word(0)}); b.ls.push_back({0x275D4u, word(0)}); b.ls.push_back({0x275D8u, word(0)}); return true; }, true);
        must("the caches are cold and the context holds no program", [&](Bridge& b, uint32_t) { if (!seen(0x275C8)) return false; b.ls.push_back({0x275C8u, word(0)}); b.ls.push_back({0x275D4u, word(0)}); b.ls.push_back({0x275D8u, word(0)}); b.ls.push_back({0x3885Cu, word(0)}); return true; });
        must("the texture cache is cold", [&](Bridge& b, uint32_t) { b.ls.push_back({0x27670u, std::vector<uint8_t>(12, 0)}); return true; });
        must("the vertex-format cache is cold", [&](Bridge& b, uint32_t) { b.ls.push_back({0x275D0u, word(0)}); return true; });
        must("the state cache is cold", [&](Bridge& b, uint32_t) { b.ls.push_back({0x275CCu, word(0)}); return true; });
        must("the vertex program is uploaded again", [&](Bridge& b, uint32_t) { b.ls.push_back({0x3885Cu, word(0)}); return true; });
        must("the write position is stale", [&](Bridge& b, uint32_t) { b.ls.push_back({0x38008u, word(seen(0x38008) - 4u)}); return true; });
        must("the MFC tag channel is stale", [&](Bridge& b, uint32_t) { b.latch_xor = 1; return true; }, true);
        std::printf("[%s] planted faults inside an entry: %u of %u caught\n", caught == total ? "PASS" : "FAIL", caught, total);
        ok &= caught == total;
    }
    static const struct { const char* name; uint32_t flip; } kinds[] = {
        {"primitive type 5 -> 7", 0x0002u}, {"primitive type 5 -> 1", 0x0004u}, {"index size bit", 0x0400u}, {"pass mask bit, hidden", 0x0040u}, {"pass mask bit 2, hidden", 0x0800u} };
    for (int which = 0; which < 2; ++which) {
        const Job& from = which ? again : base;
        static Run plain, r;
        s_reads.reset(false);
        execute(from, false, plain);
        for (const auto& kind : kinds) {
            uint32_t before[6] = {}, between[6] = {}, after[6] = {}, handed = 0, visible = 0, was = 0;
            for (uint32_t at = 2; at <= plain.ordinal; ++at)
                for (uint32_t s : subs) {
                    Job j = from;
                    j.write_at(at, s, j.rd32(s) ^ (kind.flip << 16));
                    Bridge b;
                    const int v0 = cont_check(j, b, why);
                    before[v0]++;
                    b.look_ahead = true;
                    const int v1 = cont_check(j, b, why);
                    between[v1]++;
                    b.look_ahead = false; b.mid = true;
                    const int v = cont_check(j, b, why);
                    after[v]++;
                    if (v != kExact) { ok = false; std::printf("    %s at %u submesh %08X: verdict %d %s\n", kind.name, at, s, v, why.c_str()); }
                    was += v1 == kTerminal && v == kExact && s_ho.taken && s_ho.pc == W6Handoff::kMidPc;
                    if (v == kExact && s_ho.taken) { ++handed; s_reads.reset(false); execute(j, false, r); std::string w; visible += !same_events(plain, r, (size_t)-1, w); }
                }
            std::printf("    late %s, %s list: terminal %u without, %u between entries, %u inside; exact %u (%u handed over inside, %u of them with changed output, %u terminal before)\n",
                        kind.name, which ? "repeated" : "captured", before[kTerminal], between[kTerminal], after[kTerminal], after[kExact], handed, visible, was);
            ok &= after[kTerminal] == 0 && was != 0;
        }
    }
    {
        /* The same kinds in written programs and with list indices changing too. */
        Tally t;
        uint32_t handed = 0;
        for (int it = 0; it < 1500; ++it) {
            Job j = (it & 1) ? again : base;
            if (it & 2) write_programs(j, probe, nodes, subs, sub_tab, it);
            const auto& kind = kinds[rnd() % 5u];
            const int changes = 1 + rnd() % 3;
            for (int c = 0; c < changes; ++c) { const uint32_t s = subs[rnd() % subs.size()]; j.write_at(2 + rnd() % (n_ord * 3u), s, j.rd32(s) ^ (kind.flip << 16)); }
            if (it % 5 == 0) j.write_at(2 + rnd() % (n_ord * 2u), lp.list + (rnd() % 12u) * 4, probe.rd32(lp.list + ((rnd() & 1) ? draw_b : draw_a) * 4));
            Bridge b; b.mid = true; b.poison_out = (it & 4) ? rnd() : 0;
            note(t, cont_check(j, b, why), "late values in written programs", why);
            handed += s_ho.taken;
        }
        ok &= report("late kinds in written programs and repeated lists, with late indices", t, 500) && t.n[kTerminal] == 0 && t.n[kInputChanged] == 0;
        std::printf("    %u handed over\n", handed);
    }
    {
        /* Writers placed by reads, not effects: right after the nth read of a record, or visible to exactly one read. */
        Tally t, u;
        uint32_t handed = 0, fault = 0, fault_n = 0;
        for (const auto& kind : kinds)
            for (uint32_t s : subs)
                for (uint32_t nth = 1; nth <= 6; ++nth)
                    for (int shape = 0; shape < 3; ++shape) {
                        Job j = again;
                        const uint32_t good = j.rd32(s), bad = good ^ (kind.flip << 16);
                        s_reads = ReadSchedule{};
                        s_reads.ea = s;
                        if (shape == 0) s_reads.writes = {{nth, s, bad}};                     /* from the next read on */
                        if (shape == 1) s_reads.writes = {{nth, s, bad}, {nth + 1, s, good}}; /* for one read */
                        if (shape == 2) s_reads.writes = {{nth, s, bad}, {nth + 1, s, good ^ ((kind.flip == 2u ? 4u : 2u) << 16)}}; /* then another unsupported value */
                        /* recognition's own reads of this record */
                        s_reads.left = 0; s_reads.n = 1000;
                        {
                            static Run rr;
                            rr.mem = j.mem;
                            Reader rd(rr.mem, &rr);
                            const uint32_t n0 = s_reads.n;
                            gt5p_native_w6_recognize(ref.entry_ls.data(), ref.entry, rd, nullptr);
                            s_reads.skip = s_reads.n - n0;
                        }
                        Bridge b; b.mid = true;
                        const int v = cont_check(j, b, why);
                        note(t, v, "read schedule", why);
                        handed += s_ho.taken;
                        if (shape && s_ho.taken && s_ho.pc == W6Handoff::kMidPc) { b.reread = s; ++fault_n; fault += cont_check(j, b, why) != kExact; }
                        if (shape == 1) { Bridge c; c.look_ahead = true; u.n[cont_check(j, c, why)]++; }
                    }
        s_reads = ReadSchedule{};
        ok &= report("records changed right after a read, or for one read only", t, 1500) && t.n[kTerminal] == 0;
        std::printf("    %u handed over; the boundary between entries on the one-read shape: exact %u, terminal %u, wrong %u\n", handed, u.n[kExact], u.n[kTerminal], u.n[kWrong]);
        std::printf("[%s] planted: the kept record is read again at the resume: %u of %u rejected\n", fault ? "PASS" : "FAIL", fault, fault_n);
        ok &= fault != 0;
    }
    std::printf("=== MID-ENTRY CONTINUATION %s ===\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
'''

MAIN = cont.MAIN[:cont.MAIN.index('int main(int argc')] + TESTS


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('fixture')
    ap.add_argument('--timeout', type=int, default=1800)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='native_w6_mid_') as td:
        exe = cont.build(pathlib.Path(td), MAIN)
        r = subprocess.run([str(exe), args.fixture], capture_output=True, text=True, timeout=args.timeout)
        print(r.stdout, r.stderr[-2000:] if r.returncode not in (0, 1) else '', sep='', flush=True)
        if r.returncode not in (0, 1):
            print(f'harness exit {r.returncode & 0xFFFFFFFF:#x}')
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
