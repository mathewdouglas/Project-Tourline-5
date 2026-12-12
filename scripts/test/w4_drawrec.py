#!/usr/bin/env python3
"""Synthetic tests for the production GT5P_W4_DRAWREC core (src/gt5p_w4_drawrec_core.h).

A fake guest (EA = 0x40000000 + IO offset) stands in for memory; each test drives the
producer calls in the order the W4 hooks fire (0x1036C begin, 0x4128/0x4170 PUTs,
0x41A0 done, 0x10764 exit / 0x1078C abort), performs the copies the guest PUT would,
then feeds renderer observations as the walker would report them.

  1. Full publication -> verified draw (attrs, index buffer, batch run, min/max, hash, vertex extents)
  2. Observation before the PUT completes -> pending_race, never matched
  3. Reused command slot: the old generation is stale, the new one matches
  4. Renderer disagrees: attribute offset, index format, min/max -> counted, not verified
  5. Index bytes changed after publication -> idx_hash mismatch
  6. Call not on batch boundaries -> range_unaligned; foreign attribute -> counted
  7. Abort publishes no record; PUTs outside an invocation are counted
  8. 16 KiB split geometry merges into one extent; indices across the split hash correctly
  9. Indices outside the invocation's geometry / jump in block / unknown method -> flags
 10. Record cap -> drops counted, earlier records intact
 11. Four producer threads + one walker thread, no lost or torn records
 12. Partial consumption and over-consumption are reported per record
 13. The walker reads the block through another IO alias -> still matched; unmapped offset counted

Builds in a TemporaryDirectory that cleans itself.
"""
import os, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC_DIR = ROOT / "src"

HARNESS = r"""
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <shared_mutex>
#include <thread>
#include <vector>
#include "gt5p_w4_drawrec_core.h"
using namespace w4drawrec;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static constexpr uint32_t kBase = 0x40000000u, kMem = 16u << 20;
static std::vector<uint8_t> g_mem(kMem);
/* IO offsets 0x08000000.. alias the same memory (the walker may jump into either). */
static uint32_t res(int local, uint32_t off) {
    if (local != 0) return kNone;
    if (off < kMem) return kBase + off;
    if (off >= 0x08000000u && off - 0x08000000u < kMem) return kBase + (off - 0x08000000u);
    return kNone;
}
static int rd(uint32_t ea, uint32_t len, uint8_t* d) {
    if (ea < kBase || (uint64_t)ea - kBase + len > kMem) return 0;
    std::memcpy(d, g_mem.data() + (ea - kBase), len); return 1;
}
static std::shared_mutex g_mx;
static LockOps lk() {
    return LockOps{ &g_mx, [](void* c){ ((std::shared_mutex*)c)->lock(); }, [](void* c){ ((std::shared_mutex*)c)->unlock(); },
                    [](void* c){ ((std::shared_mutex*)c)->lock_shared(); }, [](void* c){ ((std::shared_mutex*)c)->unlock_shared(); } };
}
static void put32(std::vector<uint8_t>& v, uint32_t w) { v.push_back(w >> 24); v.push_back(w >> 16); v.push_back(w >> 8); v.push_back(w); }
static void m1(std::vector<uint8_t>& v, uint32_t m, uint32_t d) { put32(v, (1u << 18) | m); put32(v, d); }

/* Geometry in LS order: nv vertices (stride 16) then nidx u16 indices. */
struct Geo { std::vector<uint8_t> ls; uint32_t ea, vtx_off, idx_off; uint32_t nidx; };
static Geo make_geo(uint32_t ea, uint32_t nv, uint32_t nidx, uint32_t seed) {
    Geo g; g.ea = ea; g.vtx_off = ea - kBase; g.idx_off = g.vtx_off + nv * 16u; g.nidx = nidx;
    g.ls.resize(nv * 16u + nidx * 2u);
    for (uint32_t i = 0; i < nv * 16u; ++i) g.ls[i] = (uint8_t)(i * 7 + seed);
    for (uint32_t k = 0; k < nidx; ++k) { uint32_t ix = (k * 5u + seed) % nv; g.ls[nv * 16u + 2u * k] = ix >> 8; g.ls[nv * 16u + 2u * k + 1] = ix & 0xFF; }
    return g;
}
/* Command block: attrs 0 (vertex) and 3 (vertex + 12), index buffer, batches of 'bsz', END, NOP pad. */
static std::vector<uint8_t> make_cmd(const Geo& g, uint32_t bsz, uint32_t slot_sz, uint32_t extra_method = 0) {
    std::vector<uint8_t> c;
    m1(c, 0x1680, 0x80000000u | g.vtx_off);
    m1(c, 0x168C, 0x80000000u | (g.vtx_off + 12u));
    if (extra_method) m1(c, extra_method, 0);
    m1(c, 0x181C, g.idx_off);
    m1(c, 0x1820, 0x11);
    m1(c, 0x1808, 5);
    for (uint32_t f = 0; f < g.nidx; f += bsz) { uint32_t n = (g.nidx - f) < bsz ? (g.nidx - f) : bsz; m1(c, 0x1824, ((n - 1) << 24) | f); }
    m1(c, 0x1808, 0);
    while (c.size() < slot_sz) put32(c, 0);
    return c;
}
static void guest_copy(uint32_t ea, const uint8_t* src, uint32_t n) { std::memcpy(g_mem.data() + (ea - kBase), src, n); }

struct Pub { uint32_t cmd_ea; std::vector<uint8_t> cmd; Geo g; };
/* Run one publication through the producer. done=false leaves the record PENDING. */
static void publish(Engine& e, Inv& v, const Pub& p, bool done = true, bool split16k = false) {
    e.begin(v, 0x1234, p.cmd_ea, (uint32_t)p.cmd.size(), kBase);
    const uint32_t n = (uint32_t)p.g.ls.size();
    if (split16k) {
        for (uint32_t o = 0; o < n; o += 16384u) {
            uint32_t k = n - o < 16384u ? n - o : 16384u;
            e.put(v, p.g.ls.data() + o, p.g.ea + o, k); guest_copy(p.g.ea + o, p.g.ls.data() + o, k); e.put_done(v);
        }
    } else { e.put(v, p.g.ls.data(), p.g.ea, n); guest_copy(p.g.ea, p.g.ls.data(), n); e.put_done(v); }
    e.put(v, p.cmd.data(), p.cmd_ea, (uint32_t)p.cmd.size());
    if (!done) return;
    guest_copy(p.cmd_ea, p.cmd.data(), (uint32_t)p.cmd.size());
    e.put_done(v);
    e.end(v);
}
static Obs obs_for(const Pub& p, uint32_t first, uint32_t count) {
    Obs o{}; o.cmd_io = p.cmd_ea - kBase + 40u; o.primitive = 5; o.first = first; o.count = count;
    o.idx_off = p.g.idx_off; o.idx_dma = 0x11; o.attr_enabled = (1u << 0) | (1u << 3);
    o.attr_off[0] = 0x80000000u | p.g.vtx_off; o.attr_off[3] = 0x80000000u | (p.g.vtx_off + 12u);
    o.attr_fmt[0] = (16u << 8) | (3u << 4) | 2u;   /* F x3, stride 16 */
    o.attr_fmt[3] = (16u << 8) | (1u << 4) | 4u;   /* UB, stride 16 */
    o.gpu_fetch = 1; o.minmax_valid = 1;
    uint32_t lo = ~0u, hi = 0; const uint32_t nv = (p.g.idx_off - p.g.vtx_off) / 16u;
    for (uint32_t k = first; k < first + count; ++k) { uint32_t ix = (p.g.ls[nv * 16u + 2u * k] << 8) | p.g.ls[nv * 16u + 2u * k + 1]; lo = ix < lo ? ix : lo; hi = ix > hi ? ix : hi; }
    o.vmin = lo; o.vmax = hi; o.tsc_total = 1000; o.tsc_upload = 400;
    return o;
}
static Engine* fresh(uint32_t cap = 4096) {
    Engine* e = new Engine(); e->init(cap, res, rd, lk()); return e;
}
static Inv mkinv(int i) { static uint8_t s[8][kScratchBytes]; Inv v; v.scratch = s[i]; return v; }

int main() {
    { /* 1 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 100, 300, 1) }; p.cmd = make_cmd(p.g, 256, 112);
        publish(*e, v, p);
        CHECK(e->st.recs == 1 && e->st.published == 1);
        e->on_draw(obs_for(p, 0, 300));
        CHECK(e->st.matched == 1); CHECK(e->st.verified == 1); CHECK(e->st.f_attr_eq == 2);
        CHECK(e->st.f_minmax_eq == 1); CHECK(e->st.f_hash_eq == 1); CHECK(e->st.f_vtx_inside == 1);
        uint64_t f, pa, no, ov; e->coverage(f, pa, no, ov); CHECK(f == 1 && pa == 0 && no == 0 && ov == 0);
        e->shutdown(); delete e;
    }
    { /* 2 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 50, 60, 2) }; p.cmd = make_cmd(p.g, 256, 96);
        publish(*e, v, p, false);
        guest_copy(p.cmd_ea, p.cmd.data(), (uint32_t)p.cmd.size());  /* bytes visible, done not yet reported */
        e->on_draw(obs_for(p, 0, 60));
        CHECK(e->st.pending_race == 1 && e->st.matched == 0);
        e->put_done(v); e->end(v);
        e->on_draw(obs_for(p, 0, 60));
        CHECK(e->st.verified == 1);
        e->shutdown(); delete e;
    }
    { /* 3 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub a{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 50, 60, 3) }; a.cmd = make_cmd(a.g, 256, 112);
        Pub b{ kBase + 0x100000, {}, make_geo(kBase + 0x300000, 50, 90, 4) }; b.cmd = make_cmd(b.g, 256, 112);
        publish(*e, v, a); e->on_draw(obs_for(a, 0, 60));
        publish(*e, v, b); e->on_draw(obs_for(b, 0, 90));
        CHECK(e->st.matched == 2 && e->st.verified == 2 && e->st.ambiguous == 0);
        /* Identical bytes republished at the same slot: two live candidates -> ambiguous. */
        publish(*e, v, b); e->on_draw(obs_for(b, 0, 90));
        CHECK(e->st.ambiguous == 1);
        e->shutdown(); delete e;
    }
    { /* 4 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 80, 120, 5) }; p.cmd = make_cmd(p.g, 256, 112);
        publish(*e, v, p);
        Obs o = obs_for(p, 0, 120); o.attr_off[3] += 4; e->on_draw(o);
        Obs o2 = obs_for(p, 0, 120); o2.idx_dma = 0x21; e->on_draw(o2);
        Obs o3 = obs_for(p, 0, 120); o3.vmax += 1; e->on_draw(o3);
        CHECK(e->st.f_attr_ne == 1 && e->st.f_idx_fmt_ne == 1 && e->st.f_minmax_ne == 1);
        CHECK(e->st.verified == 0 && e->nsamples == 3);
        e->shutdown(); delete e;
    }
    { /* 5 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 80, 120, 6) }; p.cmd = make_cmd(p.g, 256, 112);
        publish(*e, v, p);
        g_mem[p.g.idx_off + 10] ^= 1;   /* someone rewrote an index after publication */
        e->on_draw(obs_for(p, 0, 120));
        CHECK(e->st.f_hash_ne == 1 && e->st.verified == 0);
        e->shutdown(); delete e;
    }
    { /* 6 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 100, 600, 7) }; p.cmd = make_cmd(p.g, 200, 176);
        publish(*e, v, p);
        e->on_draw(obs_for(p, 100, 200));            /* not a batch boundary */
        CHECK(e->st.f_range_unaligned == 1);
        e->on_draw(obs_for(p, 0, 200));              /* one batch */
        e->on_draw(obs_for(p, 200, 400));            /* two batches coalesced */
        CHECK(e->st.verified == 2);
        Obs o = obs_for(p, 0, 200); o.attr_enabled |= 1u << 5; o.attr_fmt[5] = (16u << 8) | (1u << 4) | 4u; o.attr_off[5] = 0x80000000u | p.g.vtx_off;
        e->on_draw(o);
        CHECK(e->st.f_attr_foreign == 1 && e->st.verified == 2);
        e->shutdown(); delete e;
    }
    { /* 7 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 20, 30, 8) }; p.cmd = make_cmd(p.g, 256, 96);
        e->begin(v, 1, p.cmd_ea, 96, kBase);
        e->abort(v);
        uint8_t nop[4] = {0};
        e->put(v, nop, p.cmd_ea, 4);
        CHECK(e->st.aborted == 1 && e->st.recs == 0 && e->st.put_outside_inv == 1);
        e->shutdown(); delete e;
    }
    { /* 8 */
        Engine* e = fresh(); Inv v = mkinv(0);
        /* 16 batches of 256 fill a 176-byte block, the largest W4 slot seen. */
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 2000, 16 * 256, 9) }; p.cmd = make_cmd(p.g, 256, 176);
        CHECK(p.g.ls.size() > 32768);
        publish(*e, v, p, true, true);
        CHECK(e->st.flag_count[8] == 0);             /* no truncation */
        for (uint32_t f = 0; f < 16 * 256; f += 1024) e->on_draw(obs_for(p, f, 1024));
        CHECK(e->st.verified == 4);
        uint64_t fu, pa, no, ov; e->coverage(fu, pa, no, ov); CHECK(fu == 1);
        e->shutdown(); delete e;
    }
    { /* 9 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 20, 30, 10) }; p.cmd = make_cmd(p.g, 256, 112);
        Pub q = p; q.g.idx_off += 0x10000;            /* indices point outside what was PUT */
        q.cmd = make_cmd(q.g, 256, 112);
        publish(*e, v, q);
        CHECK(e->st.flag_count[5] == 1);
        /* Only the command offset is invalid. Keep the reference decode
         * inside the actual geometry fixture when constructing the draw. */
        Obs outside = obs_for(p, 0, 30);
        outside.idx_off = q.g.idx_off;
        e->on_draw(outside);
        CHECK(e->st.m_unsupported_rec == 1 && e->st.verified == 0);
        Pub j = p; j.cmd_ea = kBase + 0x110000;
        std::vector<uint8_t> jc = make_cmd(j.g, 256, 0); put32(jc, 0x20000000u | 0x110000u); while (jc.size() < 128) put32(jc, 0); j.cmd = jc;
        publish(*e, v, j);
        CHECK(e->st.flag_count[11] == 1);
        Pub u = p; u.cmd_ea = kBase + 0x120000; u.cmd = make_cmd(u.g, 256, 112, 0x1D6C);
        publish(*e, v, u);
        CHECK(e->st.flag_count[2] == 1);
        e->shutdown(); delete e;
    }
    { /* 10 */
        Engine* e = fresh(4); Inv v = mkinv(0);
        std::vector<Pub> ps;
        for (int i = 0; i < 6; ++i) { Pub p{ kBase + 0x100000 + 0x1000u * i, {}, make_geo(kBase + 0x200000 + 0x10000u * i, 20, 30, 11 + i) }; p.cmd = make_cmd(p.g, 256, 96); ps.push_back(p); }
        for (auto& p : ps) publish(*e, v, p);
        CHECK(e->st.recs == 4 && e->st.rec_drops == 2);
        e->on_draw(obs_for(ps[0], 0, 30)); e->on_draw(obs_for(ps[5], 0, 30));
        CHECK(e->st.verified == 1 && e->st.unmatched == 1);
        e->shutdown(); delete e;
    }
    { /* 11 */
        Engine* e = fresh(65536);
        std::atomic<bool> stop{false};
        std::vector<std::thread> th;
        const int per = 2000;
        for (int t = 0; t < 4; ++t) th.emplace_back([&, t] {
            Inv v = mkinv(t + 1);
            for (int i = 0; i < per; ++i) {
                Pub p{ kBase + 0x400000 + 0x100u * (uint32_t)(t * per + i), {}, make_geo(kBase + 0xE00000 + 0x800u * (uint32_t)t, 30, 60, (uint32_t)(t * 31 + i)) };
                p.cmd = make_cmd(p.g, 256, 96);
                publish(*e, v, p);
            }
        });
        std::thread w([&] {
            uint64_t seen = 0;
            while (!stop.load()) { Obs o{}; o.cmd_io = 0x400000u + (uint32_t)(seen++ % (4 * per)) * 0x100u + 8u; o.primitive = 5; e->on_draw(o); }
        });
        for (auto& x : th) x.join();
        stop = true; w.join();
        CHECK(e->st.recs == 4u * per && e->st.published == 4u * per && e->st.rec_drops == 0);
        uint32_t chains = 0; for (uint32_t b = 0; b < kBuckets; ++b) for (uint32_t s = e->buckets[b]; s != kNone; s = e->recs[s].next) chains++;
        CHECK(chains == 4u * per);
        e->shutdown(); delete e;
    }
    { /* 12 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 50, 512, 20) }; p.cmd = make_cmd(p.g, 256, 112);
        Pub q{ kBase + 0x101000, {}, make_geo(kBase + 0x300000, 50, 256, 21) }; q.cmd = make_cmd(q.g, 256, 112);
        publish(*e, v, p); publish(*e, v, q);
        e->on_draw(obs_for(p, 0, 256));               /* half of p */
        e->on_draw(obs_for(q, 0, 256)); e->on_draw(obs_for(q, 0, 256));   /* q twice */
        uint64_t fu, pa, no, ov; e->coverage(fu, pa, no, ov);
        CHECK(pa == 1 && ov == 1 && fu == 0 && no == 0);
        e->shutdown(); delete e;
    }
    { /* 13 */
        Engine* e = fresh(); Inv v = mkinv(0);
        Pub p{ kBase + 0x100000, {}, make_geo(kBase + 0x200000, 40, 60, 30) }; p.cmd = make_cmd(p.g, 256, 112);
        publish(*e, v, p);
        Obs o = obs_for(p, 0, 60); o.cmd_io += 0x08000000u; e->on_draw(o);
        CHECK(e->st.verified == 1);
        Obs u = obs_for(p, 0, 60); u.cmd_io = 0x04000000u; e->on_draw(u);
        CHECK(e->st.io_unresolved == 1 && e->st.unmatched == 1);
        e->shutdown(); delete e;
    }
    if (g_fail) { std::printf("%d CHECK(S) FAILED\n", g_fail); return 1; }
    std::printf("ALL 13 W4_DRAWREC TESTS PASSED\n");
    return 0;
}
"""

def find_clang_cl():
    for cand in [r"C:\Program Files\LLVM\bin\clang-cl.exe", r"C:\Program Files (x86)\LLVM\bin\clang-cl.exe"]:
        if os.path.exists(cand):
            return cand
    return "clang-cl"

def main():
    with tempfile.TemporaryDirectory(prefix="w4_drawrec_test_") as td:
        src = Path(td) / "test_w4_drawrec.cpp"
        exe = Path(td) / "test_w4_drawrec.exe"
        src.write_text(HARNESS, encoding="utf-8")
        cmd = [find_clang_cl(), "/nologo", "/std:c++17", "/O2", "/W3", "/EHsc", f"/I{SRC_DIR}", str(src), f"/Fe:{exe}"]
        r = subprocess.run(cmd, cwd=td, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout); print(r.stderr)
            return r.returncode
        r2 = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(r2.stdout, end="")
        if r2.stderr:
            print(r2.stderr, end="", file=sys.stderr)
        return r2.returncode

if __name__ == "__main__":
    sys.exit(main())
