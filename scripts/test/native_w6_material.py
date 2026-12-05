#!/usr/bin/env python3
"""
The material record, offline (trk_05): the node-list depth pass reads it once for each alpha-tested draw, where the lifted code
does (the get that returns to 0x17DA8 of b0173BF00), and draws from those bytes. A value this shape does not support is handed to
the real lifted code at 0x17DA8, a registered entry, with the bytes just read in its buffer.

    python scripts/test/native_w6_material.py scratch/pv/w6_fixtures_trk/w6_job_05.bin

The flags at +8 (read on their own at 0x18190), the texture, state and shader-pass records are other reads and stay as they were.
Using the recognised material (the behaviour before) and reading a kept one again exist only in this test's copy of the source.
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
static void counters() { g_resumed = 0; g_visits = 0; g_mid_visits = 0; g_index_visits = 0; g_mat_visits = 0; g_tex_visits = 0; g_watch = -1; g_mid_watch = -1; g_index_watch = -1; g_mat_watch = -1; g_tex_watch = -1; g_cut = 0; }

/* The n-th material read is made by submesh operation `visit`. */
static bool material_state_identical(const Job& j, uint32_t n, uint32_t visit, std::string& why, uint32_t* differing_dead) {
    static Run r;
    static uint8_t want[262144], wg[2048];
    s_br = Bridge{};
    s_reads.reset(false);
    counters();
    g_mat_watch = (int)n;
    execute(j, false, r);
    if (g_mat_visits <= (int)n) { why = "boundary not reached"; return false; }
    std::memcpy(want, g_seen_ls, sizeof want); std::memcpy(wg, g_seen_gpr, sizeof wg);
    const uint32_t wl = g_seen_latch;
    counters();
    g_cut = 1;
    s_br.material = visit;
    execute(j, true, r);
    g_cut = 0;
    if (g_resumed != 2 || s_ho.pc != W6Handoff::kMaterialPc) { why = "no resume"; return false; }
    const uint32_t have = be32(g_seen_ls + 0x3F374);
    s_window_bytes = have > 512u ? 512u : have;
    std::memcpy(s_vf_ptr, g_seen_ls + 0x3F200, 4);
    char t[160];
    for (uint32_t a = 0; a < 262144; ++a) {
        /* 0x17C38's frame stands 32 bytes higher, without the wrapper 0x116F8's: its saved registers are compared in their places */
        if (a >= 0x3F040u && a < 0x3F100u) {
            if (!dead_material(a) && want[a - 32u] != g_seen_ls[a]) { std::snprintf(t, sizeof t, "read %u, saved register at %05X: lifted %02X, built %02X", n, a, want[a - 32u], g_seen_ls[a]); why = t; return false; }
            continue;
        }
        if (want[a] == g_seen_ls[a]) continue;
        if (dead_material(a)) { ++*differing_dead; continue; }
        /* saved return addresses: 0x549C for 0x5450, 0x157BC for 0x157A8, 0x15108 for 0x12F6C, 0x121D0 for 0x12178 and 0x1174C */
        if ((a & ~3u) == 0x3F760u || (a & ~3u) == 0x3F4F0u || (a & ~3u) == 0x3F300u || (a & ~3u) == 0x3F110u) continue;
        std::snprintf(t, sizeof t, "read %u, local store %05X: lifted %02X, built %02X", n, a, want[a], g_seen_ls[a]);
        why = t;
        return false;
    }
    for (int g = 0; g < 128; ++g) {
        const bool whole = g == 99 || g >= 101 || g == 93;
        const bool word = g == 80 || g == 81 || (g >= 86 && g <= 90) || g == 92 || g == 94 || g == 95 || g == 97 || g == 98 || g == 100;
        if ((whole && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 16)) || (word && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 4))) {
            std::snprintf(t, sizeof t, "read %u, register %d: %08X / %08X", n, g, *(uint32_t*)(wg + g * 16), *(uint32_t*)(g_seen_gpr + g * 16)); why = t; return false;
        }
    }
    if (*(uint32_t*)(g_seen_gpr + 16) != *(uint32_t*)(wg + 16) + 32u) { why = "stack pointer"; return false; }
    if (wl != g_seen_latch) { std::snprintf(t, sizeof t, "read %u, tag %u/%u", n, wl, g_seen_latch); why = t; return false; }
    return true;
}

static void line(const char* name, const uint32_t v[6]) {
    std::printf("      %-58s exact %u, wrong %u, terminal after effects %u, declined before effects %u, reference failed %u\n", name, v[kExact], v[kWrong], v[kTerminal] + v[kInputChanged], v[kDeclined], v[kRefFailed]);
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
    const uint32_t alloc = be32(ref.entry_ls.data() + 0x39BCC);
    const uint8_t* mh = base.ls.data() + 0x2C400;
    const uint32_t sub_tab = be32(mh + 0x38), mat_tab = be32(mh + 0xEC), n_mat_hdr = be32(mh + 0xE4);
    const uint32_t draw_a = 50, draw_b = 51;
    /* A second state record and a second shader pass, where the capture has none: the state with another alpha reference, the
     * pass a copy (its program pair is bound again) */
    {
        uint8_t st[160], sp[40];
        const uint32_t m0 = mat_tab + (probe.rd32(subs[0] + 4) >> 16) * 52u, w = probe.rd32(m0 + 4);
        const uint32_t state_ea = be32(mh + 0xF4) + (w & 0xFFFFu) * 160u, spass_ea = be32(mh + 0xF0) + (w >> 16) * 40u;
        if (!probe.mem.read(state_ea, st, 160) || !probe.mem.read(spass_ea, sp, 40)) return 2;
        put_be32(st + 0x0C, be32(st + 0x0C) ^ 0x21u);
        base.mem.write_region(state_ea + 160, st, 160);
        base.mem.write_region(spass_ea + 40, sp, 40);
        for (uint32_t a = spass_ea + 80; a < ((spass_ea + 95u) & ~15u); a += 4) { uint8_t z[4] = {}; if (!probe.mem.read(a, z, 4)) base.mem.write_region(a, z, 4); } /* the get's rounding */
        probe = base;
    }
    Job again = base;
    for (uint32_t i = 0; i < 12; ++i) again.wr32(lp.list + i * 4, probe.rd32(lp.list + ((i & 1) ? draw_b : draw_a) * 4));
    again.wr32(lp.rec + 0x50, 12);
    std::vector<uint32_t> mats, texs;
    for (uint32_t s : subs) {
        const uint32_t m = mat_tab + (probe.rd32(s + 4) >> 16) * 52u;
        uint8_t rec[52];
        if (!probe.mem.read(m, rec, 52) || be32(rec + 8) != 0x40010001u) continue; /* a culled submesh's: not in the capture */
        if (std::find(mats.begin(), mats.end(), m) == mats.end()) mats.push_back(m);
    }
    for (uint32_t m : mats) { const uint32_t t = probe.rd32(m + 0x10) >> 16; if (std::find(texs.begin(), texs.end(), t) == texs.end()) texs.push_back(t); }
    std::printf("%zu submesh records, %zu materials (table %08X, header word %08X), %zu textures\n", subs.size(), mats.size(), mat_tab, n_mat_hdr, texs.size());

    for (int which = 0; which < 2; ++which) {
        const Job& from = which ? again : base;
        static Run r;
        s_reads.reset(false);
        counters();
        execute(from, false, r);
        const uint32_t reads = (uint32_t)g_mat_visits;
        const uint32_t visits = mid_count(from);
        Tally t, p;
        uint32_t n = 0, same = 0, dd = 0, lo = ~0u, hi = 0;
        for (uint32_t v = 0; v < visits; ++v) {
            Bridge b; b.material = v;
            const int verdict = cont_check(from, b, why, &r);
            if (!s_ho.taken) { if (verdict != kExact) ok = false; continue; } /* culled: no material read */
            note(t, verdict, "hand-off", why);
            if (s_ho.pc != W6Handoff::kMaterialPc || s_ho.visit != v) { ok = false; std::printf("    not taken at %u\n", v); }
            lo = std::min(lo, s_ho.ls_bytes); hi = std::max(hi, s_ho.ls_bytes);
            if (material_state_identical(from, n, v, why, &dd)) ++same; else if (same + 5 > n) std::printf("    STATE %s\n", why.c_str());
            ++n;
            for (uint32_t s = 1; s <= 12; ++s) {
                Bridge q = b; q.poison_in = (s & 1) ? s * 7919u + v : 0; q.poison_out = (s & 2) || !(s & 1) ? s * 104729u + v : 0;
                note(p, cont_check(from, q, why, &r), "poisoned", why);
            }
        }
        ok &= n == reads;
        ok &= report(which ? "hand-off after every material read, repeated list" : "hand-off after every material read, captured list", t, reads);
        ok &= report("the same with irrelevant registers and local store poisoned", p, n * 12);
        ok &= same == n;
        std::printf("[%s] state identical to the lifted checkpoint outside the dead ranges: %u of %u (lifted material reads %u); %u to %u bytes of local store written\n", same == n ? "PASS" : "FAIL", same, n, reads, lo, hi);
    }
    {
        Tally pr, fl, cs;
        for (int it = 0; it < 600; ++it) {
            Job j = base;
            write_programs(j, probe, nodes, subs, sub_tab, it);
            if (it & 1) { const uint32_t cnt = j.rd32(alloc + 0x48); if (cnt) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x200u + (rnd() % 0x180u) * 16u); for (uint32_t q : subs) j.wr32(q + 0x14, 1u + rnd() % 2000u); }
            const uint32_t n = mid_count(j);
            if (!n) { pr.n[kRefFailed]++; continue; }
            Bridge b; b.material = rnd() % n; b.poison_out = (it & 2) ? rnd() : 0;
            note(pr, cont_check(j, b, why), "written program", why);
        }
        for (int it = 0; it < 600; ++it) {
            Job j = (it & 4) ? again : base;
            for (uint32_t s : subs) j.wr32(s + 0x14, (it % 5) ? rnd() % ((it & 1) ? 30000u : 3000u) : (rnd() & 1u) * 100u);
            const uint32_t cnt = j.rd32(alloc + 0x48);
            if (cnt && (it & 2)) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 0x100u) * 16u);
            Bridge b; b.material = rnd() % 23u; b.poison_out = rnd();
            note(fl, cont_check(j, b, why), "flush and slab boundaries", why);
        }
        for (int it = 0; it < 400; ++it) {
            Job j = (it & 1) ? again : base;
            put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) ^ ((it & 2) ? 0x10u : 0) ^ (rnd() << 8));
            put_be32(j.ls.data() + 0x39A88, rnd()); put_be32(j.ls.data() + 0x39B04, rnd()); put_be32(j.ls.data() + 0x39B08, rnd() & 1u);
            j.ls[0x39B0C] = (rnd() & 1) ? 4 : (uint8_t)rnd(); j.ls[0x39B2C] = (rnd() & 1) ? 4 : (uint8_t)rnd();
            put_be32(j.ls.data() + 0x38010, rnd() & 0x3Fu);
            j.ls[0x275C0] = (uint8_t)rnd(); j.ls[0x275C1] = (uint8_t)rnd();
            Bridge b; b.material = rnd() % 23u; b.poison_out = rnd();
            note(cs, cont_check(j, b, why), "cache state", why);
        }
        ok &= report("node programs written from scratch", pr, 300);
        ok &= report("index counts and allocator room", fl, 400);
        ok &= report("matrix, binding, group and flag-byte state", cs, 100);
    }

    /* --- values --- */
    struct Kind { const char* name; uint32_t off, mask; uint32_t value; bool supported; };
    std::vector<Kind> kinds;
    for (uint32_t t : texs) kinds.push_back({"texture index: another one in use", 0x10, 0xFFFF0000u, t << 16, true});
    kinds.push_back({"bytes the draw does not use (+0, +C, +30)", 0x00, 0xFFFFFFFFu, 0xA5A5A5A5u, true});
    kinds.push_back({"bytes the draw does not use (+0, +C, +30)", 0x0C, 0xFFFFFFFFu, 0x5A5A5A5Au, true});
    kinds.push_back({"bytes the draw does not use (+0, +C, +30)", 0x30, 0xFFFFFFFFu, 0x11223344u, true});
    kinds.push_back({"other units: another value meaning none", 0x10, 0x0000FFFFu, 0x0000FF01u, true});
    kinds.push_back({"other units: another value meaning none", 0x18, 0xFFFFFFFFu, 0xFF80FFFEu, true});
    const size_t n_supported = kinds.size();
    kinds.push_back({"second unit gets a texture", 0x10, 0x0000FFFFu, texs[0], false});
    kinds.push_back({"last unit gets a texture", 0x2C, 0x0000FFFFu, texs[1 % texs.size()], false});
    kinds.push_back({"unit 0 none", 0x10, 0xFFFF0000u, 0xFFFF0000u, false});
    const uint32_t w4 = probe.rd32(mats[0] + 4);
    kinds.push_back({"another state record", 0x04, 0x0000FFFFu, (w4 + 1u) & 0xFFFFu, false});
    kinds.push_back({"another shader pass", 0x04, 0xFFFF0000u, w4 + 0x10000u, false});
    const size_t n_kinds = kinds.size();
    /* Not parity: the lifted run needs a record the capture does not have */
    kinds.push_back({"texture index whose record the capture lacks", 0x10, 0xFFFF0000u, 0x00F00000u, false});
    auto changed = [&](Job& j, const Kind& k, uint32_t m) { const uint32_t v = j.rd32(m + k.off); return (v & ~k.mask) | (k.value & k.mask); };

    {
        /* Effect-scheduled: from each effect on; there and back; and back to front. */
        struct Row { const char* name; uint32_t before[6] = {}, plain[6] = {}, after[6] = {}, handed = 0, visible = 0; };
        for (int which = 0; which < 2; ++which) {
            const Job& from = which ? again : base;
            static Run plain, r;
            s_reads.reset(false);
            execute(from, false, plain);
            std::vector<Row> rows;
            for (size_t q = 0; q < kinds.size(); ++q) {
                const Kind& k = kinds[q];
                if (rows.empty() || std::strcmp(rows.back().name, k.name)) { rows.push_back(Row{}); rows.back().name = k.name; }
                Row& row = rows.back();
                for (uint32_t m : mats)
                    for (uint32_t at = 2; at <= plain.ordinal; ++at)
                        for (uint32_t back : {0u, 1u, 3u}) {
                            Job j = from;
                            const uint32_t good = j.rd32(m + k.off), bad = changed(j, k, m);
                            if (good == bad) continue;
                            j.write_at(at, m + k.off, bad);
                            if (back) j.write_at(at + back, m + k.off, good);
                            Bridge b;
                            b.stale_material = true;
                            row.before[cont_check(j, b, why)]++;
                            b.stale_material = false;
                            row.plain[cont_check(j, b, why)]++;
                            b.mid = true;
                            const int v = cont_check(j, b, why);
                            row.after[v]++;
                            if (v == kWrong || v == kTerminal || v == kInputChanged) { ok = false; std::printf("    %s at %u material %08X: %d %s\n", k.name, at, m, v, why.c_str()); }
                            if (v == kExact && s_ho.taken) { ++row.handed; ok &= s_ho.pc == W6Handoff::kMaterialPc; }
                            if (v == kExact && !back) { s_reads.reset(false); execute(j, false, r); std::string w; row.visible += !same_events(plain, r, (size_t)-1, w); }
                        }
            }
            std::printf("  effect-scheduled, %s list\n", which ? "repeated" : "captured");
            for (Row& row : rows) {
                std::printf("    %s (%u handed over at 17DA8; %u of the kept changes alter the output)\n", row.name, row.handed, row.visible);
                line("material as recognised (before)", row.before);
                line("read at its point, no hand-off", row.plain);
                line("read at its point, hand-off", row.after);
                ok &= (row.after[kExact] != 0 || row.after[kRefFailed] != 0) && row.after[kWrong] == 0 && row.plain[kWrong] == 0;
            }
        }
    }
    {
        /* Read-scheduled, semantic reads only: changed from the nth read on, for one read, then another value, and only before */
        uint32_t before[2][6] = {}, after[2][6] = {}, reread[6] = {}, handed = 0, reread_n = 0, kept_ok = 0;
        for (size_t q = 0; q < n_kinds; ++q)
            for (uint32_t m : mats)
                for (uint32_t nth = 1; nth <= 6; ++nth)
                    for (int shape = 0; shape < 4; ++shape) {
                        const Kind& k = kinds[q];
                        Job j = again;
                        const uint32_t w = m + k.off, good = j.rd32(w), bad = changed(j, k, m);
                        if (good == bad) continue;
                        const uint32_t third = (good & ~k.mask) | ((k.off == 0x10 && k.mask == 0xFFFF0000u ? texs[2 % texs.size()] << 16 : k.value ^ 0x00020002u) & k.mask);
                        s_reads = ReadSchedule{};
                        if (shape == 0) s_reads.writes = {{w, nth, w, bad}};
                        if (shape == 1) s_reads.writes = {{w, nth, w, bad}, {w, nth + 1, w, good}};
                        if (shape == 2) s_reads.writes = {{w, nth, w, bad}, {w, nth + 1, w, k.supported ? third : good}, {w, nth + 2, w, bad}};
                        if (shape == 3) s_reads.writes = {{w, nth, w, good}, {w, nth + 1, w, bad}, {w, nth + 2, w, good}};
                        Bridge b;
                        b.stale_material = true;
                        before[q >= n_supported][cont_check(j, b, why)]++;
                        b.stale_material = false;
                        b.mid = true;
                        const int v = cont_check(j, b, why);
                        after[q >= n_supported][v]++;
                        if (v == kWrong || v == kTerminal || v == kInputChanged) { ok = false; std::printf("    %s read %u shape %d material %08X: %d %s\n", k.name, nth, shape, m, v, why.c_str()); }
                        if (s_ho.taken && s_ho.pc == W6Handoff::kMaterialPc) {
                            ++handed;
                            /* the bytes the lifted code resumed on are the ones that decided */
                            const uint32_t at = s_ho.gpr[86][0] + k.off;
                            kept_ok += be32(g_seen_ls + at) == bad;
                            if (shape) { b.reread_material = true; ++reread_n; reread[cont_check(j, b, why)]++; }
                        }
                    }
        s_reads = ReadSchedule{};
        std::printf("  read-scheduled, repeated list\n");
        line("supported values, material as recognised (before)", before[0]);
        line("supported values", after[0]);
        line("unsupported values, material as recognised (before)", before[1]);
        line("unsupported values, hand-off", after[1]);
        std::printf("    %u handed over, the kept bytes are the ones read in %u\n", handed, kept_ok);
        line("planted: the kept record read again after the decision", reread);
        ok &= after[0][kExact] > 500 && after[1][kExact] > 200 && before[0][kWrong] != 0 && before[1][kWrong] != 0 && handed && kept_ok == handed;
        std::printf("[%s] planted stale read: %u and %u wrong; planted second read: %u of %u wrong\n", before[0][kWrong] && before[1][kWrong] && reread[kWrong] ? "PASS" : "FAIL", before[0][kWrong], before[1][kWrong], reread[kWrong], reread_n);
        ok &= reread[kWrong] != 0;
    }
    {
        /* With late submesh records (other material index, kinds), indices, written programs. No flags change. */
        Tally t;
        uint32_t handed[3] = {};
        static const uint32_t flips[] = { 2u, 4u, 0x400u, 0x40u, 0x800u };
        for (int it = 0; it < 3000; ++it) {
            Job j = (it & 1) ? again : base;
            if (it & 2) write_programs(j, probe, nodes, subs, sub_tab, it);
            for (int c = 1 + rnd() % 3; c > 0; --c) {
                const Kind& k = kinds[(it & 4) ? rnd() % n_supported : rnd() % n_kinds];
                const uint32_t m = mats[rnd() % mats.size()];
                j.write_at(2 + rnd() % (n_ord * 3u), m + k.off, changed(j, k, m));
            }
            if (it % 3 == 0) { const uint32_t s = subs[rnd() % subs.size()]; j.write_at(2 + rnd() % (n_ord * 2u), s + 4, (j.rd32(s + 4) & 0xFFFFu) | ((mats[rnd() % mats.size()] - mat_tab) / 52u) << 16); }
            if (it % 5 == 0) { const uint32_t s = subs[rnd() % subs.size()]; j.write_at(2 + rnd() % (n_ord * 2u), s, j.rd32(s) ^ (flips[rnd() % 5u] << 16)); }
            if (it % 7 == 0) j.write_at(2 + rnd() % (n_ord * 2u), lp.list + (rnd() % 12u) * 4, probe.rd32(lp.list + ((rnd() & 1) ? draw_b : draw_a) * 4));
            Bridge b; b.mid = true; b.poison_out = (it & 8) ? rnd() : 0;
            note(t, cont_check(j, b, why), "combined", why);
            if (s_ho.taken) handed[s_ho.pc == W6Handoff::kMaterialPc ? 0 : s_ho.pc == W6Handoff::kMidPc ? 1 : 2]++;
        }
        ok &= report("late materials with late submesh records, indices and written programs", t, 1000) && t.n[kTerminal] == 0 && t.n[kInputChanged] == 0;
        std::printf("    handed over after a material %u, a submesh record %u, an index %u\n", handed[0], handed[1], handed[2]);
        ok &= handed[0] > 50;
    }
    {
        /* Not this class, for the record: the flags halfword (its own read) and the records behind the material */
        uint32_t opaque[6] = {}, flags[6] = {}, state[6] = {}, tex[6] = {};
        const uint32_t tex_tab = be32(mh + 0xF8);
        for (uint32_t m : mats)
            for (uint32_t at = 2; at <= n_ord; ++at) {
                Job j = again;
                j.write_at(at, m + 8, j.rd32(m + 8) ^ 0x40000000u);
                Bridge b; b.mid = true;
                flags[cont_check(j, b, why)]++;
                Job o = again;
                o.write_at(at, m + 8, o.rd32(m + 8) ^ 0x80000000u);
                opaque[cont_check(o, b, why)]++;
            }
        for (uint32_t x : texs)
            for (uint32_t at = 2; at <= n_ord; ++at) {
                Job j = again;
                const uint32_t ea = tex_tab + x * 68u;
                j.write_at(at, ea + 4, j.rd32(ea + 4) ^ 0x80u);
                Bridge b; b.mid = true;
                tex[cont_check(j, b, why)]++;
            }
        const auto states = reads_at(probe, 0x2B2A0u, 160);
        for (uint32_t s : states)
            for (uint32_t at = 2; at <= n_ord; ++at) {
                Job j = again;
                j.write_at(at, s + 0x0C, j.rd32(s + 0x0C) ^ 0x21u);
                Bridge b; b.mid = true;
                state[cont_check(j, b, why)]++;
            }
        std::printf("  still read once at recognition (not repaired here)\n");
        line("material flags halfword, coverage bit", flags);
        line("material flags halfword, opaque bit", opaque);
        line("texture record", tex);
        line("state record", state);
    }
    {
        uint32_t caught = 0, total = 0;
        static Run again_ref;
        s_reads.reset(false);
        execute(again, false, again_ref);
        static Run one_ref; /* one material: the texture stays bound */
        Job one = again;
        for (uint32_t s : subs) one.wr32(s + 4, (one.rd32(s + 4) & 0xFFFFu) | (one.rd32(subs[0] + 4) & 0xFFFF0000u));
        execute(one, false, one_ref);
        s_reads.reset(false);
        execute(base, false, ref);
        auto must = [&](const char* what, auto make, bool equivalent = false) {
            uint32_t hits = 0, n = 0;
            for (int w = 0; w < 3; ++w)
                for (uint32_t v = 0; v < 24u; ++v) {
                    Bridge b; b.material = v;
                    const Job& j = w == 2 ? one : w ? again : base;
                    Run* rr = w == 2 ? &one_ref : w ? &again_ref : &ref;
                    if (cont_check(j, b, why, rr) != kExact) { ok = false; std::printf("    the unfaulted control failed: %s\n", why.c_str()); }
                    if (!s_ho.taken || !make(b)) continue;
                    ++n;
                    if (cont_check(j, b, why, rr) != kExact) ++hits;
                }
            if (equivalent) { std::printf("    no effect on this shape, %s: %u of %u differ\n", what, hits, n); return; }
            ++total; caught += hits != 0;
            std::printf("    %s: %s (%u of %u)\n", hits ? "caught" : "MISSED", what, hits, n);
        };
        auto word = [](uint32_t v) { std::vector<uint8_t> b(4); put_be32(b.data(), v); return b; };
        auto kept = [&](uint32_t off) { return s_ho.gpr[86][0] + off; };
        auto seen = [](uint32_t a) { return be32(g_seen_ls + a); };
        must("the kept texture index is another one", [&](Bridge& b) { const uint32_t v = seen(kept(0x10)); b.ls.push_back({kept(0x10), word((v & 0xFFFFu) | ((v >> 16) == texs[0] ? texs[1 % texs.size()] : texs[0]) << 16)}); return true; });
        must("the kept second unit has a texture", [&](Bridge& b) { b.ls.push_back({kept(0x12), {0, (uint8_t)texs[0]}}); return true; });
        must("the kept record is off by four bytes", [&](Bridge& b) { const uint32_t p = kept(4); b.regs.push_back({86, {p, p, p, p}}); return true; });
        must("the kept record is missing", [&](Bridge& b) { b.regs.push_back({86, {0x2C000u, 0, 0, 0}}); return true; });
        must("the material header is lost", [&](Bridge& b) { b.regs.push_back({81, {0x2C000u, 0, 0, 0}}); return true; });
        must("the draw is skipped (returns to 0x122A4)", [&](Bridge& b) { b.ls.push_back({0x3F110u, word(0x122A4u)}); return true; });
        must("the return address is 0x1174C, no entry", [&](Bridge& b) { b.ls.push_back({0x3F110u, word(0x1174Cu)}); return true; });
        must("the return address is 0x12178, no entry", [&](Bridge& b) { b.ls.push_back({0x3F110u, word(0x12178u)}); return true; });
        must("the vertex format pointer is lost", [&](Bridge& b) { b.ls.push_back({0x3F060u, word(0x3F000u)}); return true; });
        must("the vertex format record is stale", [&](Bridge& b) { b.ls.push_back({0x3F17Cu, std::vector<uint8_t>(0x20, 0)}); return true; });
        must("the vertex format's guest address is lost", [&](Bridge& b) { b.ls.push_back({0x3F0C0u, word(0)}); return true; });
        must("the saved submesh record pointer is lost", [&](Bridge& b) { b.ls.push_back({0x3F0F0u, word(0x2C000u)}); return true; });
        must("the kept submesh record is stale", [&](Bridge& b) { b.ls.push_back({0x29E80u, std::vector<uint8_t>(16, 0)}); return true; });
        must("the stream index is 1", [&](Bridge& b) { b.ls.push_back({0x3F070u, word(1)}); return true; }, true); /* one stream */
        must("the whole operation runs again (resume at 0x11F40)", [&](Bridge& b) { b.pc = 0x11F40u; return true; });
        must("the shader pass is taken from the last draw (resume at 0x17E08)", [&](Bridge& b) { b.pc = 0x17E08u; return true; });
        must("one more allocator pair", [&](Bridge& b) { b.extra = 1; return true; });
        must("the texture cache is cold", [&](Bridge& b) { if (!seen(0x27670)) return false; b.ls.push_back({0x27670u, std::vector<uint8_t>(12, 0)}); return true; });
        must("the state cache is cold", [&](Bridge& b) { if (!seen(0x275CC)) return false; b.ls.push_back({0x275CCu, word(0)}); return true; });
        must("the write position is stale", [&](Bridge& b) { b.ls.push_back({0x38008u, word(seen(0x38008) - 4u)}); return true; });
        must("a job register is lost", [&](Bridge& b) { b.regs.push_back({110, {1, 2, 3, 4}}); return true; });
        must("the kept flags word is changed (not used)", [&](Bridge& b) { b.ls.push_back({kept(8), word(0)}); return true; }, true);
        std::printf("[%s] planted faults after a material read: %u of %u caught\n", caught == total ? "PASS" : "FAIL", caught, total);
        ok &= caught == total;
    }
    std::printf("=== MATERIAL READ %s ===\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
'''

MAIN = mid.MAIN[:mid.MAIN.index('int main(int argc')] + TESTS


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('fixture')
    ap.add_argument('--timeout', type=int, default=1800)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='native_w6_material_') as td:
        exe = cont.build(pathlib.Path(td), MAIN)
        r = subprocess.run([str(exe), args.fixture], capture_output=True, text=True, timeout=args.timeout)
        print(r.stdout, r.stderr[-2000:] if r.returncode not in (0, 1) else '', sep='', flush=True)
        if r.returncode not in (0, 1):
            print(f'harness exit {r.returncode & 0xFFFFFFFF:#x}')
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
