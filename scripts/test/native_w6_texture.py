#!/usr/bin/env python3
"""
The texture record, offline (trk_05): the node-list depth pass reads it once when another texture is bound, where the lifted code
does (the get that returns to 0xF4A0 of b0173BF00, after the state's commands), and emits it from those bytes. A record this shape
does not support is handed to the real lifted code at 0xF4A0, a registered entry, with the bytes just read in its buffer.

    python scripts/test/native_w6_texture.py scratch/pv/w6_fixtures_trk/w6_job_05.bin

Using the record as recognised, or as it was right after the material (the two behaviours before), reading a kept one again and reading
a bound one exist only in this test's copy of the source. State, shader-pass, program, vertex-format, node and flags reads stay as they were.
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

/* The n-th texture read is made by submesh operation `visit`. 0x17C38's frame and the two below it stand 32 bytes higher in the
 * built state (no wrapper 0x116F8): they are compared in their places. */
static bool texture_state_identical(const Job& j, uint32_t n, uint32_t visit, std::string& why, uint32_t* differing_dead) {
    static Run r;
    static uint8_t want[262144], wg[2048];
    s_br = Bridge{};
    s_reads.reset(false);
    counters();
    g_tex_watch = (int)n;
    execute(j, false, r);
    if (g_tex_visits <= (int)n) { why = "boundary not reached"; return false; }
    std::memcpy(want, g_seen_ls, sizeof want); std::memcpy(wg, g_seen_gpr, sizeof wg);
    const uint32_t wl = g_seen_latch;
    counters();
    g_cut = 1;
    s_br.texture = visit;
    execute(j, true, r);
    g_cut = 0;
    if (g_resumed != 2 || s_ho.pc != W6Handoff::kTexturePc) { why = "no resume"; return false; }
    const uint32_t have = be32(g_seen_ls + 0x3F374);
    s_window_bytes = have > 512u ? 512u : have;
    std::memcpy(s_vf_ptr, g_seen_ls + 0x3F200, 4);
    std::memcpy(s_tex_ptr, g_seen_ls + 0x3EF60, 4);
    char t[160];
    for (uint32_t a = 0; a < 262144; ++a) {
        if (a >= 0x3EEE0u && a < 0x3F100u) {
            if (a < 0x3EF00u || dead_texture(a) || want[a - 32u] == g_seen_ls[a]) continue;
            if ((a & ~3u) == 0x3F010u) continue; /* 0x17EA4 for 0x17EBC */
            if ((a & ~3u) == 0x3EF60u && be32(want + 0x3EF40u) + 32u == be32(g_seen_ls + 0x3EF60u)) continue; /* the record's address */
            std::snprintf(t, sizeof t, "read %u, frame %05X: lifted %02X, built %02X", n, a, want[a - 32u], g_seen_ls[a]); why = t; return false;
        }
        if (want[a] == g_seen_ls[a]) continue;
        if (dead_texture(a)) { ++*differing_dead; continue; }
        if ((a & ~3u) == 0x3F760u || (a & ~3u) == 0x3F4F0u || (a & ~3u) == 0x3F300u || (a & ~3u) == 0x3F110u) continue; /* the earlier return aliases */
        std::snprintf(t, sizeof t, "read %u, local store %05X: lifted %02X, built %02X", n, a, want[a], g_seen_ls[a]);
        why = t;
        return false;
    }
    for (int g = 0; g < 128; ++g) {
        const bool whole = g == 99 || g >= 101 || g == 93;
        const bool word = (g >= 80 && g <= 90) || g == 92 || g == 94 || g == 95 || g == 97 || g == 98 || g == 100;
        if ((whole && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 16)) || (word && std::memcmp(wg + g * 16, g_seen_gpr + g * 16, 4))) {
            std::snprintf(t, sizeof t, "read %u, register %d: %08X / %08X", n, g, *(uint32_t*)(wg + g * 16), *(uint32_t*)(g_seen_gpr + g * 16)); why = t; return false;
        }
    }
    if (*(uint32_t*)(g_seen_gpr + 16) != *(uint32_t*)(wg + 16) + 32u) { why = "stack pointer"; return false; }
    if (wl != g_seen_latch) { std::snprintf(t, sizeof t, "read %u, tag %u/%u", n, wl, g_seen_latch); why = t; return false; }
    return true;
}

/* Events issued by the native prefix up to a hand-off. */
static size_t cut_events(const Job& j, const Bridge& b, uint32_t* pending = nullptr) {
    static Run r;
    s_reads.reset(false);
    counters();
    g_cut = 1; s_br = b;
    execute(j, true, r);
    g_cut = 0;
    if (pending) *pending = be32(g_seen_ls + 0x38008) - be32(g_seen_ls + 0x38000);
    return s_ho.taken ? r.ev.size() : 0;
}

static void line(const char* name, const uint32_t v[6]) {
    std::printf("      %-62s exact %u, wrong %u, terminal after effects %u, declined before effects %u, reference failed %u\n", name, v[kExact], v[kWrong], v[kTerminal] + v[kInputChanged], v[kDeclined], v[kRefFailed]);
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
    const uint32_t sub_tab = be32(mh + 0x38), mat_tab = be32(mh + 0xEC), tex_tab = be32(mh + 0xF8);
    const uint32_t draw_a = 50, draw_b = 51;
    Job again = base;
    for (uint32_t i = 0; i < 12; ++i) again.wr32(lp.list + i * 4, probe.rd32(lp.list + ((i & 1) ? draw_b : draw_a) * 4));
    again.wr32(lp.rec + 0x50, 12);
    std::vector<uint32_t> mats, texs; /* texture records, by address */
    for (uint32_t s : subs) {
        const uint32_t m = mat_tab + (probe.rd32(s + 4) >> 16) * 52u;
        uint8_t rec[52];
        if (!probe.mem.read(m, rec, 52) || be32(rec + 8) != 0x40010001u) continue;
        if (std::find(mats.begin(), mats.end(), m) == mats.end()) mats.push_back(m);
    }
    for (uint32_t m : mats) { const uint32_t t = tex_tab + (probe.rd32(m + 0x10) >> 16) * 68u; if (std::find(texs.begin(), texs.end(), t) == texs.end()) texs.push_back(t); }
    Job one = again; /* one material: bound once, then held */
    for (uint32_t s : subs) one.wr32(s + 4, (one.rd32(s + 4) & 0xFFFFu) | ((mats[0] - mat_tab) / 52u) << 16);
    Job two = again; /* two materials in turn: bound, replaced, bound again */
    for (size_t k = 0; k < subs.size(); ++k) two.wr32(subs[k] + 4, (two.rd32(subs[k] + 4) & 0xFFFFu) | ((mats[k & 1] - mat_tab) / 52u) << 16);
    std::printf("%zu submesh records, %zu materials, %zu texture records\n", subs.size(), mats.size(), texs.size());

    const Job* jobs[4] = { &base, &again, &one, &two };
    static const char* const names[4] = { "captured list", "repeated list", "one texture held", "two textures in turn" };
    uint32_t V[4];
    for (int which = 0; which < 4; ++which) {
        const Job& from = *jobs[which];
        static Run r;
        s_reads.reset(false);
        counters();
        execute(from, false, r);
        const uint32_t reads = (uint32_t)g_tex_visits, draws = (uint32_t)g_mat_visits;
        const uint32_t visits = V[which] = mid_count(from);
        Tally t, p;
        uint32_t n = 0, same = 0, dd = 0, lo = ~0u, hi = 0, seq = 0, seq_n = 0;
        s_gets_lo = *std::min_element(texs.begin(), texs.end()); s_gets_hi = *std::max_element(texs.begin(), texs.end()) + 68u;
        s_gets.clear(); counters(); execute(from, false, r);
        const auto want_gets = s_gets;
        ok &= want_gets.size() == reads;
        for (int32_t v = -1; v < (int32_t)visits; ++v) { /* the native pass alone, then handed over at each read */
            static Run bridged;
            s_br = Bridge{};
            if (v >= 0) s_br.texture = (uint32_t)v;
            s_gets.clear(); counters(); s_ho.taken = false; execute(from, true, bridged);
            ++seq_n; seq += s_gets == want_gets;
        }
        s_gets_hi = 0; counters();
        for (uint32_t v = 0; v < visits; ++v) {
            Bridge b; b.texture = v;
            const int verdict = cont_check(from, b, why, &r);
            if (!s_ho.taken) { if (verdict != kExact) { ok = false; std::printf("    no read at %u: %s\n", v, why.c_str()); } continue; } /* culled, or the texture is held: no read */
            note(t, verdict, "hand-off", why);
            if (s_ho.pc != W6Handoff::kTexturePc || s_ho.visit != v) { ok = false; std::printf("    not taken at %u\n", v); }
            lo = std::min(lo, s_ho.ls_bytes); hi = std::max(hi, s_ho.ls_bytes);
            if (texture_state_identical(from, n, v, why, &dd)) ++same; else if (same + 5 > n) std::printf("    STATE %s\n", why.c_str());
            ++n;
            for (uint32_t s = 1; s <= 12; ++s) {
                Bridge q = b; q.poison_in = (s & 1) ? s * 7919u + v : 0; q.poison_out = (s & 2) || !(s & 1) ? s * 104729u + v : 0;
                note(p, cont_check(from, q, why, &r), "poisoned", why);
            }
        }
        std::printf("  %s: %u alpha-tested draws, %u texture reads in the lifted code, %u draws hold the texture\n", names[which], draws, reads, draws - reads);
        ok &= n == reads;
        ok &= report("hand-off after every texture read", t, reads);
        ok &= report("the same with irrelevant registers and local store poisoned", p, n * 12);
        std::printf("[%s] texture gets the same, in order, address and extent: %u of %u runs (native alone and handed over)\n", seq == seq_n ? "PASS" : "FAIL", seq, seq_n);
        ok &= seq == seq_n;
        ok &= same == n;
        std::printf("[%s] state identical to the lifted checkpoint outside the dead ranges: %u of %u; %u to %u bytes of local store written\n", same == n ? "PASS" : "FAIL", same, n, lo, hi);
    }
    {
        Tally pr, fl, cs;
        for (int it = 0; it < 600; ++it) {
            Job j = base;
            write_programs(j, probe, nodes, subs, sub_tab, it);
            if (it & 1) { const uint32_t cnt = j.rd32(alloc + 0x48); if (cnt) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x200u + (rnd() % 0x180u) * 16u); for (uint32_t q : subs) j.wr32(q + 0x14, 1u + rnd() % 2000u); }
            const uint32_t n = mid_count(j);
            if (!n) { pr.n[kRefFailed]++; continue; }
            Bridge b; b.texture = rnd() % n; b.poison_out = (it & 2) ? rnd() : 0;
            note(pr, cont_check(j, b, why), "written program", why);
        }
        for (int it = 0; it < 600; ++it) {
            Job j = *jobs[it % 4];
            for (uint32_t s : subs) j.wr32(s + 0x14, (it % 5) ? rnd() % ((it & 1) ? 30000u : 3000u) : (rnd() & 1u) * 100u);
            const uint32_t cnt = j.rd32(alloc + 0x48);
            if (cnt && (it & 2)) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 0x100u) * 16u);
            Bridge b; b.texture = rnd() % 23u; b.poison_out = rnd();
            note(fl, cont_check(j, b, why), "flush and slab boundaries", why);
        }
        for (int it = 0; it < 400; ++it) {
            Job j = *jobs[it % 4];
            put_be32(j.ls.data() + 0x39A8C, j.l32(0x39A8C) ^ ((it & 2) ? 0x10u : 0) ^ (rnd() << 8));
            put_be32(j.ls.data() + 0x39A88, rnd()); put_be32(j.ls.data() + 0x39B04, rnd()); put_be32(j.ls.data() + 0x39B08, rnd() & 1u);
            j.ls[0x39B0C] = (rnd() & 1) ? 4 : (uint8_t)rnd(); j.ls[0x39B2C] = (rnd() & 1) ? 4 : (uint8_t)rnd();
            put_be32(j.ls.data() + 0x38010, rnd() & 0x3Fu);
            j.ls[0x275C0] = (uint8_t)rnd(); j.ls[0x275C1] = (uint8_t)rnd();
            Bridge b; b.texture = rnd() % 23u; b.poison_out = rnd();
            note(cs, cont_check(j, b, why), "cache state", why);
        }
        ok &= report("node programs written from scratch", pr, 300);
        ok &= report("index counts and allocator room", fl, 400);
        ok &= report("matrix, binding, group and flag-byte state", cs, 100);
    }

    /* --- values --- */
    struct Kind { const char* name; uint32_t off, flip; bool supported; };
    static const Kind kinds[] = {
        {"offset", 0x04, 0x00000100u, true}, {"format, levels not 0", 0x08, 0x00000001u, true}, {"address", 0x0C, 0x00000010u, true},
        {"control", 0x10, 0x00000002u, true}, {"filter", 0x18, 0x01000000u, true}, {"size", 0x1C, 0x00010001u, true}, {"border", 0x20, 0x00FF00FFu, true},
        {"pitch words", 0x28, 0x00000040u, true}, {"pitch words", 0x30, 0x00000040u, true},
        {"levels 0: the body's default texture", 0x08, 0, false}, {"first header's count", 0x00, 0x00040000u, false},
        {"first header's method (rewritten by the body)", 0x00, 0x00000020u, false}, {"second header (rewritten by the body)", 0x24, 0x00010004u, false} };
    auto changed = [&](Job& j, const Kind& k, uint32_t x) { const uint32_t v = j.rd32(x + k.off); return k.flip ? v ^ k.flip : v & ~0x00FF0000u; };
    const int n_kinds = (int)(sizeof kinds / sizeof kinds[0]);

    {
        struct Row { uint32_t before[6] = {}, plain[6] = {}, after[6] = {}, handed = 0, visible = 0, inert = 0; };
        for (int which = 0; which < 4; ++which) {
            const Job& from = *jobs[which];
            static Run plain, r;
            s_reads.reset(false);
            execute(from, false, plain);
            Row rows[2];
            for (const Kind& k : kinds) {
                Row& row = rows[!k.supported];
                for (uint32_t x : texs)
                    for (uint32_t at = 2; at <= plain.ordinal; ++at)
                        for (uint32_t back : {0u, 1u, 3u}) {
                            Job j = from;
                            const uint32_t good = j.rd32(x + k.off), bad = changed(j, k, x);
                            if (good == bad) { ++row.inert; continue; }
                            j.write_at(at, x + k.off, bad);
                            if (back) j.write_at(at + back, x + k.off, good);
                            Bridge b;
                            b.stale_texture = 1;
                            row.before[cont_check(j, b, why)]++;
                            b.stale_texture = 0;
                            row.plain[cont_check(j, b, why)]++;
                            b.mid = true;
                            const int v = cont_check(j, b, why);
                            row.after[v]++;
                            if (v != kExact) { ok = false; std::printf("    %s at %u record %08X: %d %s\n", k.name, at, x, v, why.c_str()); }
                            if (v == kExact && s_ho.taken) { ++row.handed; ok &= s_ho.pc == W6Handoff::kTexturePc; }
                            if (v == kExact && !back) { s_reads.reset(false); counters(); execute(j, false, r); std::string w; row.visible += !same_events(plain, r, (size_t)-1, w); }
                        }
            }
            std::printf("  effect-scheduled, %s\n", names[which]);
            for (int u = 0; u < 2; ++u) {
                Row& row = rows[u];
                std::printf("    %s values (%u handed over at F4A0; %u of the kept changes alter the output)\n", u ? "unsupported" : "supported", row.handed, row.visible);
                line("record as recognised (before)", row.before);
                line("read at its point, no hand-off", row.plain);
                line("read at its point, hand-off", row.after);
                ok &= row.after[kExact] != 0 && row.plain[kWrong] == 0;
            }
        }
    }
    {
        /* Read-scheduled, semantic reads only, in lists that bind a record again and again (two) or many times (repeated) */
        uint32_t before[2][6] = {}, after[2][6] = {}, reread[6] = {}, handed = 0, kept_ok = 0, reread_n = 0;
        for (const Job* from : {&again, &two})
            for (const Kind& k : kinds)
                for (uint32_t x : texs)
                    for (uint32_t nth = 1; nth <= 6; ++nth)
                        for (int shape = 0; shape < 4; ++shape) {
                            Job j = *from;
                            const uint32_t w = x + k.off, good = j.rd32(w), bad = changed(j, k, x);
                            if (good == bad) continue;
                            s_reads = ReadSchedule{};
                            if (shape == 0) s_reads.writes = {{w, nth, w, bad}};
                            if (shape == 1) s_reads.writes = {{w, nth, w, bad}, {w, nth + 1, w, good}};
                            if (shape == 2) s_reads.writes = {{w, nth, w, bad}, {w, nth + 1, w, k.supported ? bad ^ 0x00000200u : good}, {w, nth + 2, w, bad}};
                            if (shape == 3) s_reads.writes = {{w, nth, w, good}, {w, nth + 1, w, bad}, {w, nth + 2, w, good}};
                            Bridge b;
                            b.stale_texture = 1;
                            before[!k.supported][cont_check(j, b, why)]++;
                            b.stale_texture = 0;
                            b.mid = true;
                            const int v = cont_check(j, b, why);
                            after[!k.supported][v]++;
                            if (v != kExact) { ok = false; std::printf("    %s read %u shape %d record %08X: %d %s\n", k.name, nth, shape, x, v, why.c_str()); }
                            if (s_ho.taken) {
                                ++handed;
                                std::memcpy(s_tex_ptr, g_seen_ls + 0x3EF60, 4);
                                kept_ok += s_ho.pc == W6Handoff::kTexturePc && be32(g_seen_ls + be32(s_tex_ptr) + k.off) == bad;
                                if (shape) { b.reread_texture = true; ++reread_n; reread[cont_check(j, b, why)]++; }
                            }
                        }
        s_reads = ReadSchedule{};
        std::printf("  read-scheduled, repeated list and two textures in turn\n");
        line("supported values, record as recognised (before)", before[0]);
        line("supported values", after[0]);
        line("unsupported values, record as recognised (before)", before[1]);
        line("unsupported values, hand-off", after[1]);
        std::printf("    %u handed over, the kept bytes are the ones read in %u\n", handed, kept_ok);
        line("planted: the kept record read again after the decision", reread);
        const bool pl = before[0][kWrong] && before[1][kWrong] && reread[kWrong];
        std::printf("[%s] planted stale read: %u and %u wrong; planted second read: %u of %u wrong\n", pl ? "PASS" : "FAIL", before[0][kWrong], before[1][kWrong], reread[kWrong], reread_n);
        ok &= pl && handed && kept_ok == handed;
    }
    {
        /* Held textures: guest bytes change, nothing is read. The planted second read of a held record must be rejected. */
        Tally t;
        uint32_t wrong = 0, n = 0;
        for (const Kind& k : kinds)
            for (uint32_t at = 2; at <= n_ord; ++at) {
                Job j = one;
                const uint32_t x = tex_tab + (probe.rd32(mats[0] + 0x10) >> 16) * 68u;
                j.write_at(at, x + k.off, changed(j, k, x));
                Bridge b; b.mid = true;
                note(t, cont_check(j, b, why), "held", why);
                if (s_ho.taken) continue; /* changed before its one read and handed over there: nothing native is left */
                b.hit_reread = true;
                ++n;
                wrong += cont_check(j, b, why) != kExact;
            }
        ok &= report("a held texture's record changes: no read, no command", t, 50);
        std::printf("[%s] planted: a held record is read and bound again: %u of %u rejected\n", wrong == n ? "PASS" : "FAIL", wrong, n);
        ok &= wrong == n;
    }
    {
        /* Ordered flush and allocation between the material read and the texture read: the stream buffer is nearly full and the slab small
         * when the state's commands are written. */
        uint32_t cases = 0, between = 0, partial = 0, alloc_between = 0, after_all[6] = {}, late2[6] = {}, stale2[6] = {}, sup2[6] = {}, sup_stale[6] = {}, handed = 0;
        Tally forced;
        uint32_t same = 0, dd = 0, states = 0;
        Bridge probe_b;
        uint32_t first = 0xFFFFFFFFu; /* the first drawing operation: the one that writes the state */
        for (uint32_t v = 0; v < V[0] && first == 0xFFFFFFFFu; ++v) { Bridge b; b.texture = v; if (cut_events(base, b)) first = v; }
        const uint32_t cnt = base.rd32(alloc + 0x48);
        for (uint32_t room = 0; room <= 24; ++room)
            for (uint32_t slab : {0u, 0x100u, 0x110u, 0x140u, 0x200u, 0x800u}) {
                Job j = base;
                g_entry_room = (int)room;
                if (slab && cnt) j.wr32(alloc + 0x54 + (cnt - 1) * 8, slab);
                static Run r;
                s_reads.reset(false); counters();
                execute(j, false, r);
                if (!r.res.done) continue;
                ++cases;
                Bridge m; m.material = first;
                Bridge x; x.texture = first;
                uint32_t pend = 0;
                const size_t e_m = cut_events(j, m), e_x = cut_events(j, x, &pend);
                if (!e_x) { ok = false; std::printf("    room %u slab %X: no hand-off\n", room, slab); continue; }
                note(forced, cont_check(j, x, why, &r), "partial state commands", why);
                for (uint32_t s = 1; s <= 6; ++s) { Bridge q = x; q.poison_out = s * 7717u + room; if (s & 1) q.poison_in = s * 31u + room; note(forced, cont_check(j, q, why, &r), "partial state commands, poisoned", why); }
                ++states;
                if (texture_state_identical(j, 0, first, why, &dd)) ++same; else std::printf("    STATE room %u slab %X: %s\n", room, slab, why.c_str());
                if (e_x <= e_m) continue;
                ++between; partial += pend != 0;
                alloc_between += e_x - e_m > 1;
                /* what the record holds changes at each effect of that flush: the texture read sees it, the material read did not */
                const uint32_t rec = tex_tab + (probe.rd32(mat_tab + (probe.rd32(subs[0] + 4) >> 16) * 52u + 0x10) >> 16) * 68u;
                for (uint32_t tx : texs)
                    for (const Kind& k : kinds)
                        for (uint32_t at = 2; at <= r.ordinal; ++at) {
                            if (k.flip == 0x00000100u || !k.supported || at < 8) {} else continue; /* one output-changing value, the unsupported ones; every ordinal near the state */
                            Job c = j;
                            const uint32_t bad = changed(c, k, tx);
                            if (bad == c.rd32(tx + k.off)) continue;
                            c.write_at(at, tx + k.off, bad);
                            Bridge b; b.mid = true;
                            const int v = cont_check(c, b, why);
                            (k.supported ? sup2 : late2)[v]++;
                            if (v != kExact) { ok = false; std::printf("    flush room %u slab %X %s at %u: %d %s\n", room, slab, k.name, at, v, why.c_str()); }
                            handed += s_ho.taken;
                            b.stale_texture = 2;
                            (k.supported ? sup_stale : stale2)[cont_check(c, b, why)]++;
                        }
                (void)rec;
            }
        g_entry_room = -1;
        std::printf("  ordered effects between the material and the texture read: %u of %u cases (%u with more than one effect, %u with bytes pending at the hand-off)\n", between, cases, alloc_between, partial);
        ok &= report("hand-off after the texture read there, plain and poisoned", forced, 200);
        std::printf("[%s] state identical to the lifted checkpoint: %u of %u\n", same == states ? "PASS" : "FAIL", same, states);
        line("supported changes", sup2);
        line("supported changes, record read right after the material", sup_stale);
        line("unsupported changes, hand-off", late2);
        line("unsupported changes, record read right after the material", stale2);
        ok &= same == states && between > 10 && partial > 5 && alloc_between > 0 && handed > 0;
        std::printf("[%s] planted: the record read right after the material: %u and %u wrong\n", sup_stale[kWrong] && stale2[kWrong] ? "PASS" : "FAIL", sup_stale[kWrong], stale2[kWrong]);
        ok &= sup_stale[kWrong] && stale2[kWrong];
        (void)after_all; (void)probe_b;
    }
    {
        /* A changed material selects another texture, whose record changes too: read at the bind, not with the material */
        Tally t;
        uint32_t handed[4] = {};
        static const uint32_t flips[] = { 2u, 4u, 0x400u, 0x40u, 0x800u };
        for (int it = 0; it < 4000; ++it) {
            Job j = *jobs[(it % 4) == 2 ? 1 : it % 4];
            if (it & 2) write_programs(j, probe, nodes, subs, sub_tab, it);
            g_entry_room = (it & 16) ? (int)(rnd() % 24u) : -1;
            if (it & 16) { const uint32_t cnt = j.rd32(alloc + 0x48); if (cnt && (it & 32)) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 64u) * 16u); }
            for (int c = 1 + rnd() % 3; c > 0; --c) { const Kind& k = kinds[(it & 4) ? rnd() % 9u : rnd() % (uint32_t)n_kinds]; const uint32_t x = texs[rnd() % texs.size()]; j.write_at(2 + rnd() % (n_ord * 3u), x + k.off, changed(j, k, x)); }
            if (it % 3 == 0) { const uint32_t m = mats[rnd() % mats.size()]; j.write_at(2 + rnd() % (n_ord * 2u), m + 0x10, (j.rd32(m + 0x10) & 0xFFFFu) | ((texs[rnd() % texs.size()] - tex_tab) / 68u) << 16); }
            if (it % 5 == 0) { const uint32_t s = subs[rnd() % subs.size()]; j.write_at(2 + rnd() % (n_ord * 2u), s + 4, (j.rd32(s + 4) & 0xFFFFu) | ((mats[rnd() % mats.size()] - mat_tab) / 52u) << 16); }
            if (it % 7 == 0) { const uint32_t s = subs[rnd() % subs.size()]; j.write_at(2 + rnd() % (n_ord * 2u), s, j.rd32(s) ^ (flips[rnd() % 5u] << 16)); }
            if (it % 11 == 0) j.write_at(2 + rnd() % (n_ord * 2u), lp.list + (rnd() % 12u) * 4, probe.rd32(lp.list + ((rnd() & 1) ? draw_b : draw_a) * 4));
            if (it % 13 == 0) { const uint32_t m = mats[rnd() % mats.size()]; j.write_at(2 + rnd() % (n_ord * 2u), m + 0x10, (j.rd32(m + 0x10) & 0xFFFF0000u) | (texs[0] - tex_tab) / 68u); }
            Bridge b; b.mid = true; b.poison_out = (it & 8) ? rnd() : 0;
            note(t, cont_check(j, b, why), "combined", why);
            if (s_ho.taken) handed[s_ho.pc == W6Handoff::kTexturePc ? 0 : s_ho.pc == W6Handoff::kMaterialPc ? 1 : s_ho.pc == W6Handoff::kMidPc ? 2 : 3]++;
        }
        g_entry_room = -1;
        ok &= report("late textures with late materials, submesh records, indices, written programs and full buffers", t, 2000) && t.n[kTerminal] == 0 && t.n[kInputChanged] == 0;
        std::printf("    handed over after a texture %u, a material %u, a submesh record %u, an index %u\n", handed[0], handed[1], handed[2], handed[3]);
        ok &= handed[0] > 100 && handed[1] > 10;
        /* the writer fires on the material read, and the one on the first read of the selected record restores it */
        uint32_t sel[6] = {}, n = 0, hand = 0;
        for (uint32_t m : mats)
            for (uint32_t x : texs)
                for (const Kind& k : kinds)
                    for (uint32_t nth = 1; nth <= 4; ++nth) {
                        Job j = again;
                        const uint32_t idx = (j.rd32(m + 0x10) & 0xFFFFu) | ((x - tex_tab) / 68u) << 16, good = j.rd32(x + k.off), bad = changed(j, k, x);
                        if (good == bad) continue;
                        j.wr32(x + k.off, good);
                        s_reads = ReadSchedule{};
                        s_reads.writes = {{m + 0x10, nth, m + 0x10, idx}, {m + 0x10, nth + 1, x + k.off, bad}, {x + k.off, 3, x + k.off, good}};
                        Bridge b; b.mid = true;
                        const int v = cont_check(j, b, why);
                        sel[v]++; ++n; hand += s_ho.taken;
                        if (v != kExact) { ok = false; std::printf("    selected %08X by %08X %s read %u: %d %s\n", x, m, k.name, nth, v, why.c_str()); }
                    }
        s_reads = ReadSchedule{};
        line("a material read selects a record, the next one changes it", sel);
        std::printf("    %u of %u handed over\n", hand, n);
        ok &= sel[kExact] == n;
    }
    {
        /* Not parity: the lifted run needs a record the capture does not have */
        uint32_t miss[6] = {};
        for (uint32_t m : mats)
            for (uint32_t at = 2; at <= n_ord; ++at) {
                Job j = again;
                j.write_at(at, m + 0x10, (j.rd32(m + 0x10) & 0xFFFFu) | 0x00F00000u);
                Bridge b; b.mid = true;
                miss[cont_check(j, b, why)]++;
            }
        line("not parity: a texture index whose record the capture lacks", miss);
        ok &= miss[kWrong] == 0;
    }
    {
        uint32_t caught = 0, total = 0;
        static Run refs[5];
        const Job& full = base; /* with 5 words of room at the entry: the state's commands straddle a flush */
        const Job* pj[5] = { &base, &again, &one, &two, &full };
        for (int i = 0; i < 5; ++i) { s_reads.reset(false); counters(); g_entry_room = i == 4 ? 5 : -1; execute(*pj[i], false, refs[i]); ok &= refs[i].res.done != 0; }
        auto must = [&](const char* what, auto make, bool equivalent = false) {
            uint32_t hits = 0, n = 0;
            for (int w = 0; w < 5; ++w)
                for (uint32_t v = 0; v < 24u; ++v) {
                    g_entry_room = w == 4 ? 5 : -1;
                    Bridge b; b.texture = v;
                    if (cont_check(*pj[w], b, why, &refs[w]) != kExact) { ok = false; std::printf("    the unfaulted control failed: %s\n", why.c_str()); }
                    if (!s_ho.taken || !make(b)) continue;
                    ++n;
                    if (cont_check(*pj[w], b, why, &refs[w]) != kExact) ++hits;
                }
            g_entry_room = -1;
            if (equivalent) { std::printf("    no effect on this shape, %s: %u of %u differ\n", what, hits, n); return; }
            ++total; caught += hits != 0;
            std::printf("    %s: %s (%u of %u)\n", hits ? "caught" : "MISSED", what, hits, n);
        };
        auto word = [](uint32_t v) { std::vector<uint8_t> b(4); put_be32(b.data(), v); return b; };
        auto seen = [](uint32_t a) { return be32(g_seen_ls + a); };
        must("a word of the kept record is another one", [&](Bridge& b) { const uint32_t p = seen(0x3EF60); b.ls.push_back({p + 4, word(seen(p + 4) ^ 0x100u)}); return true; });
        must("the kept record's pointer is off", [&](Bridge& b) { b.ls.push_back({0x3EF60u, word(seen(0x3EF60) + 4)}); return true; });
        must("the kept record is missing", [&](Bridge& b) { b.ls.push_back({0x3EF20u, std::vector<uint8_t>(64, 0)}); return true; });
        must("the unit is 1", [&](Bridge& b) { b.regs.push_back({80, {1, 1, 1, 1}}); return true; });
        must("the unit's cache does not name the texture (a second read and bind)", [&](Bridge& b) { b.ls.push_back({0x27670u, word(0)}); return true; });
        must("the unit's cache names the next texture too early", [&](Bridge& b) { b.ls.push_back({0x27670u, word(seen(0x27670) + 68u)}); return true; });
        must("the unit counter is one on", [&](Bridge& b) { b.regs.push_back({81, {1, 1, 1, 1}}); return true; }, true); /* the cursor decides; the loop runs one unit short, and none has a texture */
        must("the index cursor is one unit behind (unit 0 again as unit 1)", [&](Bridge& b) { b.ls.push_back({0x3EF80u, word(seen(0x3EF80) - 2u)}); return true; });
        must("the texture table is lost", [&](Bridge& b) { b.regs.push_back({83, {tex_tab + 68u, 0, 0, 0}}); return true; }, true); /* no unit after 0 has a texture, and the repeated call loads it again */
        must("the kept material copy is lost", [&](Bridge& b) { b.ls.push_back({s_ho.gpr[86][0] + 0x10, word(0x00000000u)}); return true; });
        must("the return address is 0x17EBC, no entry", [&](Bridge& b) { b.ls.push_back({0x3F010u, word(0x17EBCu)}); return true; });
        must("the return address is 0x17FD0 (the program bind is skipped)", [&](Bridge& b) { if (seen(0x275C8)) return false; b.ls.push_back({0x3F010u, word(0x17FD0u)}); return true; });
        must("the return address is 0x17E9C (the state's commands again)", [&](Bridge& b) { b.ls.push_back({0x3F010u, word(0x17E9Cu)}); return true; });
        must("the texture is bound twice (its return address is 0xF4A0)", [&](Bridge& b) { b.ls.push_back({0x3EFA0u, word(0xF400u)}); return true; });
        must("the state's commands are repeated (state cache cold, resume at 0x17E08)", [&](Bridge& b) { b.ls.push_back({0x275CCu, word(0)}); b.pc = 0x17E08u; return true; });
        must("the pending bytes are dropped (write position before the state's commands)", [&](Bridge& b) { if (seen(0x38008) < seen(0x38000) + 28u) return false; b.ls.push_back({0x38008u, word(seen(0x38008) - 28u)}); return true; });
        must("a pending byte is changed", [&](Bridge& b) { if (seen(0x38008) <= seen(0x38000)) return false; const uint32_t p = seen(0x38008) - 4; b.ls.push_back({p, word(seen(p) ^ 1u)}); return true; });
        must("the write position is one word on", [&](Bridge& b) { if (seen(0x38008) + 4 > seen(0x38004)) return false; b.ls.push_back({0x38008u, word(seen(0x38008) + 4u)}); return true; });
        must("one more allocator pair", [&](Bridge& b) { b.extra = 1; return true; });
        must("the shader pass copy is lost", [&](Bridge& b) { if (seen(0x275C8)) return false; b.ls.push_back({s_ho.gpr[84][0], std::vector<uint8_t>(40, 0)}); return true; });
        must("the shader pass's address is another", [&](Bridge& b) { b.ls.push_back({0x3EFC0u, word(seen(0x3EFC0) + 40u)}); return true; }, true); /* the programs are found held: reads only */
        must("the material header is lost", [&](Bridge& b) { b.ls.push_back({0x3EFE0u, word(0x2C000u)}); return true; });
        must("the draw is skipped (0x17C38 returns to 0x122A4)", [&](Bridge& b) { b.ls.push_back({0x3F110u, word(0x122A4u)}); return true; });
        must("the kept submesh record is stale", [&](Bridge& b) { b.ls.push_back({0x29E80u, std::vector<uint8_t>(16, 0)}); return true; });
        must("the vertex format record is stale", [&](Bridge& b) { b.ls.push_back({0x3F17Cu, std::vector<uint8_t>(0x20, 0)}); return true; });
        must("a job register is lost", [&](Bridge& b) { b.regs.push_back({110, {1, 2, 3, 4}}); return true; });
        must("the MFC tag channel is stale", [&](Bridge& b) { b.latch_xor = 1; return true; }, true);
        std::printf("[%s] planted faults after a texture read: %u of %u caught\n", caught == total ? "PASS" : "FAIL", caught, total);
        ok &= caught == total;
    }
    std::printf("=== TEXTURE READ %s ===\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
'''

MAIN = mid.MAIN[:mid.MAIN.index('int main(int argc')] + TESTS


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('fixture')
    ap.add_argument('--timeout', type=int, default=3000)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='native_w6_texture_') as td:
        exe = cont.build(pathlib.Path(td), MAIN)
        try:
            r = subprocess.run([str(exe), args.fixture], capture_output=True, text=True, timeout=args.timeout)
        except subprocess.TimeoutExpired as e:
            print((e.stdout or b'').decode(errors='replace'), 'TIMEOUT', sep='', flush=True)
            return 3
        print(r.stdout, r.stderr[-2000:] if r.returncode not in (0, 1) else '', sep='', flush=True)
        if r.returncode not in (0, 1):
            print(f'harness exit {r.returncode & 0xFFFFFFFF:#x}')
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
