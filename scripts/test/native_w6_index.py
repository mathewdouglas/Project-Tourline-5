#!/usr/bin/env python3
"""
Continuation after a list index read, offline (trk_05): the native prefix of the node-list depth pass hands the operation to
the real lifted code at 0x15334 of b0173BF00, a registered entry. The entry's index has been read once and is kept in r98;
nothing else of the entry was done. Together with the hand-off inside a submesh operation (native_w6_mid.py) and no
look-ahead.

    python scripts/test/native_w6_index.py scratch/pv/w6_fixtures_trk/w6_job_05.bin

The retired look-ahead and the retired second read of a changed index exist only in this test's copy of the native source,
as negative controls; the first is traced read by read.
"""
from __future__ import annotations
import argparse
import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import native_w6_cont as cont  # noqa: E402
import native_w6_mid as mid  # noqa: E402

TESTS = r'''
static bool index_state_identical(const Job& j, uint32_t k, uint32_t list_ea, std::string& why, uint32_t* differing_dead) {
    static Run r;
    static uint8_t want[262144], wg[2048];
    s_br = Bridge{};
    s_reads.reset(false);
    g_resumed = 0; g_visits = 0; g_mid_visits = 0; g_index_visits = 0; g_watch = -1; g_mid_watch = -1; g_index_watch = (int)k; g_cut = 0;
    execute(j, false, r);
    if (g_index_visits <= (int)k) { why = "boundary not reached"; return false; }
    std::memcpy(want, g_seen_ls, sizeof want); std::memcpy(wg, g_seen_gpr, sizeof wg);
    const uint32_t wl = g_seen_latch;
    g_index_watch = -1; g_visits = 0; g_mid_visits = 0; g_index_visits = 0; g_cut = 1;
    s_br.index = k;
    execute(j, true, r);
    g_cut = 0;
    if (g_resumed != 2 || s_ho.pc != W6Handoff::kIndexPc) { why = "no resume"; return false; }
    char t[160];
    const uint32_t staged = 0x3F530u + ((list_ea + k * 4u) & 15u);
    for (uint32_t a = 0; a < 262144; ++a) {
        if (want[a] == g_seen_ls[a]) continue;
        const bool index_copy = (a >= 0x3F500u && a < 0x3F504u) || (a >= staged && a < staged + 4u);
        if (dead(a) && !index_copy) { ++*differing_dead; continue; }
        if (a >= 0x3F760u && a < 0x3F764u) continue; /* saved return address: 0x549C for 0x5450 */
        std::snprintf(t, sizeof t, "entry %u, local store %05X: lifted %02X, built %02X", k, a, want[a], g_seen_ls[a]);
        why = t;
        return false;
    }
    for (int g = 0; g < 128; ++g) {
        const bool whole = g == 1 || g == 86 || g == 87 || g == 88 || g == 89 || g == 90 || g == 92 || g == 99 || (g >= 101);
        const bool word = g == 91 || g == 93 || g == 94 || g == 95 || g == 97 || g == 98;
        if ((whole && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 16)) || (word && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 4))) {
            std::snprintf(t, sizeof t, "entry %u, register %d", k, g); why = t; return false;
        }
    }
    if (wl != g_seen_latch) { std::snprintf(t, sizeof t, "entry %u, tag %u/%u", k, wl, g_seen_latch); why = t; return false; }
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
    const auto subs = reads_at(probe, 0x29E70u, 48);
    const auto nodes = nodes_of(probe);
    const uint32_t alloc = be32(ref.entry_ls.data() + 0x39BCC), K = lp.count;
    const uint32_t sub_tab = be32(base.ls.data() + 0x2C400 + 0x38), node_tab = be32(base.ls.data() + 0x2C400 + 0x30);
    const uint32_t draw_a = 50, draw_b = 51; /* the drawing entries, checked below */
    for (uint32_t k : {draw_a, draw_b}) {
        Job j = base, i = base;
        j.wr32(lp.rec + 0x50, k + 1); i.wr32(lp.rec + 0x50, k);
        if (mid_count(j) <= mid_count(i)) { std::printf("entry %u draws nothing\n", k); return 1; }
    }
    Job again = base;
    for (uint32_t i = 0; i < 12; ++i) again.wr32(lp.list + i * 4, probe.rd32(lp.list + ((i & 1) ? draw_b : draw_a) * 4));
    again.wr32(lp.rec + 0x50, 12);
    const uint32_t idx_a = probe.rd32(lp.list + draw_a * 4), idx_b = probe.rd32(lp.list + draw_b * 4), idx_quiet = probe.rd32(lp.list);
    std::printf("list of %u entries at %08X, node indices %X and %X draw, %X does not\n", K, lp.list, idx_a, idx_b, idx_quiet);

    for (int which = 0; which < 2; ++which) {
        const Job& from = which ? again : base;
        const uint32_t n = which ? 12 : K;
        static Run r;
        s_reads.reset(false);
        execute(from, false, r);
        Tally t, p;
        uint32_t same = 0, dd = 0, lo = ~0u, hi = 0;
        for (uint32_t k = 0; k < n; ++k) {
            Bridge b; b.index = k;
            note(t, cont_check(from, b, why, &r), "index hand-off", why);
            if (!s_ho.taken || s_ho.pc != W6Handoff::kIndexPc || s_ho.entry != k) { ok = false; std::printf("    not taken at %u\n", k); }
            lo = std::min(lo, s_ho.ls_bytes); hi = std::max(hi, s_ho.ls_bytes);
            if (index_state_identical(from, k, lp.list, why, &dd)) ++same; else if (same + 5 > k) std::printf("    STATE %s\n", why.c_str());
            for (uint32_t s = 1; s <= 12; ++s) {
                Bridge q = b; q.poison_in = (s & 1) ? s * 7919u + k : 0; q.poison_out = (s & 2) || !(s & 1) ? s * 104729u + k : 0;
                note(p, cont_check(from, q, why, &r), "poisoned", why);
            }
        }
        ok &= report(which ? "hand-off after every index read, repeated list" : "hand-off after every index read, captured list", t, n);
        ok &= report("the same with irrelevant registers and local store poisoned", p, n * 12);
        ok &= same == n;
        std::printf("[%s] state identical to the lifted checkpoint outside the dead ranges: %u of %u; %u to %u bytes of local store written\n", same == n ? "PASS" : "FAIL", same, n, lo, hi);
    }
    {
        Tally l, f, m, pr;
        for (int it = 0; it < 600; ++it) {
            Job j = base;
            const uint32_t n = 1 + rnd() % K;
            j.wr32(lp.rec + 0x50, n);
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t r = rnd() % 16u;
                j.wr32(lp.list + i * 4, r == 0 ? 0xFFFFFFFFu : r == 1 ? 0xE6u + rnd() % 64u : r < 8 ? (rnd() & 1 ? idx_a : idx_b) : probe.rd32(lp.list + rnd() % K * 4));
            }
            Bridge b; b.index = rnd() % n; b.poison_in = rnd(); b.poison_out = rnd();
            note(l, cont_check(j, b, why), "lists", why);
        }
        for (int it = 0; it < 600; ++it) {
            Job j = (it & 4) ? again : base;
            for (uint32_t s : subs) j.wr32(s + 0x14, (it % 5) ? rnd() % ((it & 1) ? 30000u : 3000u) : (rnd() & 1u) * 100u);
            const uint32_t cnt = j.rd32(alloc + 0x48);
            if (cnt && (it & 2)) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 0x100u) * 16u);
            Bridge b; b.index = rnd() % ((it & 4) ? 12u : K); b.poison_out = rnd();
            note(f, cont_check(j, b, why), "flush and slab boundaries", why);
        }
        for (int it = 0; it < 400; ++it) {
            Job j = (it & 1) ? again : base;
            put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) ^ ((it & 2) ? 0x10u : 0) ^ (rnd() << 8));
            put_be32(j.ls.data() + 0x39A88, rnd()); put_be32(j.ls.data() + 0x39B04, rnd()); put_be32(j.ls.data() + 0x39B08, rnd() & 1u);
            j.ls[0x39B0C] = (rnd() & 1) ? 4 : (uint8_t)rnd(); j.ls[0x39B2C] = (rnd() & 1) ? 4 : (uint8_t)rnd();
            put_be32(j.ls.data() + 0x38010, rnd() & 0x3Fu);
            Bridge b; b.index = rnd() % ((it & 1) ? 12u : K); b.poison_out = rnd();
            note(m, cont_check(j, b, why), "cache state", why);
        }
        for (int it = 0; it < 300; ++it) {
            Job j = again;
            write_programs(j, probe, nodes, subs, sub_tab, it);
            Bridge b; b.index = rnd() % 12u; b.poison_out = (it & 2) ? rnd() : 0;
            note(pr, cont_check(j, b, why), "written programs", why);
        }
        ok &= report("list order, repeats and out-of-range entries, random entry", l, 300);
        ok &= report("index counts and allocator room", f, 400);
        ok &= report("matrix, binding and group state", m, 100);
        ok &= report("node programs written from scratch", pr, 100);
    }
    {
        uint32_t caught = 0, total = 0;
        static Run again_ref;
        s_reads.reset(false);
        execute(again, false, again_ref);
        auto must = [&](const char* what, auto make, bool equivalent = false) {
            uint32_t hits = 0, n = 0;
            for (int w = 0; w < 2; ++w)
                for (uint32_t k : {0u, 1u, 11u, 49u, 50u, 51u, 52u, 73u}) {
                    if (w && k > 11) continue;
                    Bridge b; b.index = k;
                    const Job& j = w ? again : base;
                    if (!make(b, k, w)) continue;
                    ++n;
                    if (cont_check(j, b, why, w ? &again_ref : &ref) != kExact) ++hits;
                }
            if (equivalent) { std::printf("    no effect on this shape, %s: %u of %u differ (held by the byte comparison only)\n", what, hits, n); return; }
            ++total; caught += hits != 0;
            std::printf("    %s: %s (%u of %u)\n", hits ? "caught" : "MISSED", what, hits, n);
        };
        auto word = [](uint32_t v) { std::vector<uint8_t> b(4); put_be32(b.data(), v); return b; };
        for (uint32_t k : {0u, 50u, 73u}) { Bridge b; b.index = k; if (cont_check(base, b, why, &ref) != kExact) { ok = false; std::printf("    the unfaulted control failed: %s\n", why.c_str()); } }
        must("the kept index is another node", [&](Bridge& b, uint32_t, int) { b.regs.push_back({98, {idx_a, idx_a, idx_a, idx_a}}); return true; });
        must("the kept index is out of range", [&](Bridge& b, uint32_t, int) { b.regs.push_back({98, {0xFFFFFFFFu, 0, 0, 0}}); return true; });
        must("the cursor is one entry on", [&](Bridge& b, uint32_t k, int) { b.regs.push_back({94, {lp.list + (k + 1) * 4, 4, 0, 0}}); return true; });
        must("the cursor is one entry behind", [&](Bridge& b, uint32_t k, int) { if (!k) return false; b.regs.push_back({94, {lp.list + (k - 1) * 4, 4, 0, 0}}); return true; });
        must("the entry count is one on", [&](Bridge& b, uint32_t k, int) { b.regs.push_back({97, {k + 1, k + 1, k + 1, k + 1}}); return true; });
        must("the entry count is one behind", [&](Bridge& b, uint32_t k, int) { if (!k) return false; b.regs.push_back({97, {k - 1, k - 1, k - 1, k - 1}}); return true; });
        must("the entry's node was already visited (one more visibility pair)", [&](Bridge& b, uint32_t k, int) { b.extra = 2; b.vis_ea = node_tab + (k == 50 ? idx_a : idx_b) * 48u + 0x2Eu; return true; });
        must("one more allocator pair", [&](Bridge& b, uint32_t, int) { b.extra = 1; return true; });
        must("the previous entry runs again", [&](Bridge& b, uint32_t k, int w) { if (!k) return false; const uint32_t prev = w ? ((k - 1) & 1 ? idx_b : idx_a) : probe.rd32(lp.list + (k - 1) * 4);
            b.regs.push_back({98, {prev, prev, prev, prev}}); b.regs.push_back({97, {k - 1, 0, 0, 0}}); b.regs.push_back({94, {lp.list + (k - 1) * 4, 4, 0, 0}}); return true; });
        must("the pass struct is lost", [&](Bridge& b, uint32_t, int) { b.regs.push_back({101, {0x3F000u, 0, 0, 0}}); return true; });
        must("the list record pointer is lost", [&](Bridge& b, uint32_t, int) { b.regs.push_back({86, {0x3F000u, 0, 0, 0}}); return true; });
        must("the streams flag is set", [&](Bridge& b, uint32_t, int) { b.regs.push_back({99, {1, 1, 1, 1}}); return true; }, true); /* every stream pointer is 0, so the calls do nothing */
        must("the saved return address is 0x5450, no entry", [&](Bridge& b, uint32_t, int) { b.ls.push_back({0x3F760u, word(0x5450u)}); return true; });
        must("a job register is lost", [&](Bridge& b, uint32_t, int) { b.regs.push_back({110, {1, 2, 3, 4}}); return true; });
        must("the stream's write position is stale", [&](Bridge& b, uint32_t k, int) { if (k < 1) return false; b.ls.push_back({0x3800Bu, {(uint8_t)0}}); return true; });
        must("the vertex-format cache is cold", [&](Bridge& b, uint32_t, int) { b.ls.push_back({0x275D0u, word(0)}); return true; });
        std::printf("[%s] planted faults after an index read: %u of %u caught\n", caught == total ? "PASS" : "FAIL", caught, total);
        ok &= caught == total;
    }
    const uint32_t values[] = { 0xFFFFFFFFu, 0xE6u, idx_a, idx_b, idx_quiet, probe.rd32(lp.list + (K - 1) * 4) };
    {
        /* Effect-scheduled: an index changed before each effect, every entry; then also submesh kinds, no look-ahead. */
        Tally t0, t1, t2, c;
        uint32_t handed = 0, handed2 = 0;
        for (int which = 0; which < 2; ++which) {
            const Job& from = which ? again : base;
            static Run r;
            s_reads.reset(false);
            execute(from, false, r);
            for (uint32_t at = 2; at <= r.ordinal; ++at)
                for (uint32_t i = 0; i < (which ? 12u : K); ++i)
                    for (uint32_t v : values) {
                        Job j = from;
                        if (v == j.rd32(lp.list + i * 4)) continue;
                        j.write_at(at, lp.list + i * 4, v);
                        Bridge b;
                        t0.n[cont_check(j, b, why)]++;
                        b.mid = true;
                        note(which ? t2 : t1, cont_check(j, b, why), "late index", why);
                        (which ? handed2 : handed) += s_ho.taken && s_ho.pc == W6Handoff::kIndexPc;
                    }
        }
        static const uint32_t flips[] = { 2u, 4u, 0x400u, 0x40u, 0x800u };
        for (int it = 0; it < 1500; ++it) {
            Job j = (it & 1) ? again : base;
            if (it & 2) write_programs(j, probe, nodes, subs, sub_tab, it);
            for (int q = 0; q < 2; ++q) j.write_at(2 + rnd() % (n_ord * 2u), lp.list + (rnd() % ((it & 1) ? 12u : K)) * 4, values[rnd() % 6u]);
            for (int q = rnd() % 3; q > 0; --q) { const uint32_t s = subs[rnd() % subs.size()]; j.write_at(2 + rnd() % (n_ord * 2u), s, j.rd32(s) ^ (flips[rnd() % 5u] << 16)); }
            Bridge b; b.mid = true; b.poison_out = (it & 4) ? rnd() : 0;
            note(c, cont_check(j, b, why), "late indices and records", why);
        }
        {
            /* Nothing drawn at recognition, the first draw behind a late record or index, programs the context already holds */
            Tally n;
            for (int it = 0; it < 400; ++it) {
                Job j = (it & 1) ? again : base;
                for (uint32_t s : subs) j.wr32(s + 4, (j.rd32(s + 4) & 0xFFFF00FFu) | 0x200u);
                const uint32_t s = subs[rnd() % subs.size()];
                j.write_at(2 + rnd() % n_ord, s + 4, probe.rd32(s + 4));
                if (it & 2) j.write_at(2 + rnd() % n_ord, lp.list + (rnd() % 12u) * 4, values[rnd() % 6u]);
                if (it & 4) { put_be32(j.ls.data() + 0x39C14, be32(ref.res.exit_ls + 0x39C14)); put_be32(j.ls.data() + 0x39C18, be32(ref.res.exit_ls + 0x39C18)); }
                Bridge b; b.mid = true;
                note(n, cont_check(j, b, why), "first draw late", why);
            }
            ok &= report("nothing drawn at recognition, a late first draw", n, 100);
        }
        report("late index without a bridge, both lists (for comparison)", t0, 0);
        ok &= report("late index, captured list", t1, 1000) && t1.n[kInputChanged] == 0 && t1.n[kTerminal] == 0 && t1.n[kRefFailed] == 0;
        ok &= report("late index, repeated list", t2, 300) && t2.n[kInputChanged] == 0 && t2.n[kTerminal] == 0 && t2.n[kRefFailed] == 0;
        std::printf("    handed over after an index read: %u and %u\n", handed, handed2);
        ok &= report("late indices and the five submesh kinds together, written programs, no look-ahead", c, 500) && c.n[kInputChanged] == 0 && c.n[kTerminal] == 0;
        ok &= handed > 100 && handed2 > 100;
    }
    {
        /* Read-scheduled: a value visible to one index read only, then restored or changed again. Aligned on semantic reads. */
        Tally t, old;
        uint32_t handed = 0, planted = 0, planted_n = 0;
        for (int which = 0; which < 2; ++which)
            for (uint32_t i = 1; i < (which ? 12u : K); ++i)
                for (uint32_t v : values)
                    for (int shape = 0; shape < 3; ++shape) {
                        Job j = which ? again : base;
                        const uint32_t w = lp.list + i * 4, good = j.rd32(w);
                        if (v == good) continue;
                        s_reads = ReadSchedule{};
                        /* bad from the read of the entry before; after its own read: kept, restored, or changed again */
                        s_reads.writes = {{w - 4, 1, w, v}};
                        if (shape == 1) s_reads.writes.push_back({w, 1, w, good});
                        if (shape == 2) s_reads.writes.push_back({w, 1, w, v == idx_a ? idx_b : idx_a});
                        Bridge b; b.mid = true;
                        note(t, cont_check(j, b, why), "index read schedule", why);
                        const bool here = s_ho.taken && s_ho.pc == W6Handoff::kIndexPc;
                        handed += here;
                        if (here && shape) {
                            b.index_again = true; /* the retired hand-off at 0x157E0: the index is read a second time */
                            ++planted_n;
                            const int o = cont_check(j, b, why);
                            old.n[o]++;
                            planted += o == kWrong;
                        }
                    }
        s_reads = ReadSchedule{};
        ok &= report("an index visible to one read: kept, restored, changed again", t, 800) && t.n[kTerminal] == 0 && t.n[kInputChanged] == 0;
        std::printf("    %u handed over after that read\n", handed);
        std::printf("[%s] negative control, the index read again at the resume: wrong %u of %u, exact %u\n", planted ? "PASS" : "FAIL", planted, planted_n, old.n[kExact]);
        ok &= planted > 50;
    }
    {
        /* The retired look-ahead under the record schedule that gave 170 differences: every run, both alignments. */
        static const uint32_t flips[] = { 2u, 4u, 0x400u, 0x40u, 0x800u };
        uint32_t raw[6] = {}, semantic[6] = {}, raw_wrong_semantic_ok = 0;
        uint32_t first_s = 0, first_nth = 0, first_flip = 0;
        for (uint32_t flip : flips)
            for (uint32_t s : subs)
                for (uint32_t nth = 1; nth <= 6; ++nth) {
                    Job j = again;
                    const uint32_t good = j.rd32(s), bad = good ^ (flip << 16);
                    int v[2];
                    for (int a = 0; a < 2; ++a) {
                        s_reads = ReadSchedule{};
                        s_reads.raw_align = a == 0;
                        s_reads.writes = {{s, nth, s, bad}, {s, nth + 1, s, good}};
                        Bridge b; b.look_ahead = true;
                        v[a] = cont_check(j, b, why);
                    }
                    raw[v[0]]++; semantic[v[1]]++;
                    if (v[0] == kWrong) {
                        raw_wrong_semantic_ok += v[1] == kExact;
                        if (!first_s) { first_s = s; first_nth = nth; first_flip = flip; }
                    }
                }
        std::printf("    retired look-ahead, record visible bad to one read (690 runs):\n"
                    "      writers counted on every read after recognition: exact %u, terminal %u, wrong %u\n"
                    "      writers counted on semantic reads only:          exact %u, terminal %u, wrong %u\n"
                    "      wrong in the first and exact in the second: %u\n",
                    raw[kExact], raw[kTerminal], raw[kWrong], semantic[kExact], semantic[kTerminal], semantic[kWrong], raw_wrong_semantic_ok);
        if (first_s) {
            std::printf("    trace of the first wrong run: submesh record %08X, read number %u, flag bit %X (semantic use: draw at 0x11F40)\n", first_s, first_nth, first_flip);
            for (int a = 0; a < 2; ++a) {
                Job j = again;
                const uint32_t good = j.rd32(first_s), bad = good ^ (first_flip << 16);
                s_reads = ReadSchedule{};
                s_reads.raw_align = a == 0;
                s_reads.trace = true; s_reads.trace_ea = first_s;
                s_reads.writes = {{first_s, first_nth, first_s, bad}, {first_s, first_nth + 1, first_s, good}};
                std::printf("   %s\n", a ? "aligned on semantic reads" : "aligned on every read");
                Bridge b; b.look_ahead = true;
                const int v = cont_check(j, b, why);
                std::printf("      hand-off %s at entry %u; verdict %s %s\n", s_ho.taken ? "taken" : "not taken", s_ho.entry, v == kExact ? "exact" : v == kWrong ? "wrong" : "terminal", why.c_str());
            }
        }
        s_reads = ReadSchedule{};
        ok &= raw[kWrong] != 0;
        /* The candidate under the same schedules, where no observation may shift a writer */
        Tally t;
        for (uint32_t flip : flips)
            for (uint32_t s : subs)
                for (uint32_t nth = 1; nth <= 6; ++nth) {
                    Job j = again;
                    const uint32_t good = j.rd32(s), bad = good ^ (flip << 16);
                    s_reads = ReadSchedule{};
                    s_reads.raw_align = true;
                    s_reads.writes = {{s, nth, s, bad}, {s, nth + 1, s, good}};
                    Bridge b; b.mid = true;
                    note(t, cont_check(j, b, why), "candidate", why);
                }
        s_reads = ReadSchedule{};
        ok &= report("the candidate on the same schedules, writers counted on every read after recognition", t, 600) && t.n[kTerminal] == 0;
    }
    std::printf("=== INDEX CONTINUATION %s ===\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
'''

MAIN = mid.MAIN[:mid.MAIN.index('int main(int argc')] + TESTS


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('fixture')
    ap.add_argument('--timeout', type=int, default=1800)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='native_w6_index_') as td:
        exe = cont.build(pathlib.Path(td), MAIN)
        r = subprocess.run([str(exe), args.fixture], capture_output=True, text=True, timeout=args.timeout)
        print(r.stdout, r.stderr[-2000:] if r.returncode not in (0, 1) else '', sep='', flush=True)
        if r.returncode not in (0, 1):
            print(f'harness exit {r.returncode & 0xFFFFFFFF:#x}')
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
