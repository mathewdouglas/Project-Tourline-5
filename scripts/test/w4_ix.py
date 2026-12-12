#!/usr/bin/env python3
"""Synthetic tests for the GT5P_W4_IX core (src/gt5p_w4_ixcons_core.h): guarded native
index preparation for W4 draws.

A fake guest (EA = 0x40000000 + IO offset) stands in for memory. Each test drives the
producer calls in hook order (0x1036C begin, 0x4128/0x4170 PUTs, 0x41A0 done, exit),
performs the copies the guest PUT would, then calls lookup() as the renderer's decode
does, with the exact live bytes it would read.

  1. Run split mirrors rsx_process_draw_index_run (packet ends, 1024 cap, gaps, lone batch)
  2. Publication -> lookup supplies exactly the decode of the live bytes, with min/max
  3. Live bytes changed after publication -> declined (bytes), never supplied
  4. Different first / count / index base -> declined (key)
  5. Indices outside the invocation's geometry, non-u16, VRAM, truncated geometry -> nothing published
  6. A wrong producer (indices or bytes) is refused by the self-check; nothing published
  7. Slot being written (odd sequence) -> declined (busy)
  8. Command PUT without completion (abort/exit before 0x41A0) -> nothing published
  9. 16 KiB split geometry: a run across the split is prepared from the merged extent
 10. A later publication to the same first-index EA replaces the earlier one
 11. Four writer threads + one reader on shared slots: every supplied result equals the
     decode of the reader's bytes (the reader takes exclusive access without waiting)
 12. Run both reference and production w4upload::prepare_span
 13. Nonzero first index, packet boundary, replaced bytes and a retry after rejection

Builds in a TemporaryDirectory that cleans itself.
"""
import subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC_DIR = ROOT / "src"

HARNESS = r"""
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#include "gt5p_w4_ixcons_core.h"
#ifdef USE_UPLOAD
#include "gt5p_w4_upload.h"
using P = w4upload::Prepared;
static bool prep(P& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) { return w4upload::prepare_span(o, f, c, ea, be); }
#else
using P = w4ix::RefPrepared;
static bool prep(P& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) { return w4ix::ref_prepare_span(o, f, c, ea, be); }
#endif
using namespace w4ix;
namespace drn = w4drawrec;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static constexpr uint32_t kBase = 0x40000000u, kMem = 16u << 20;
static std::vector<uint8_t> g_mem(kMem);
static uint32_t res(int local, uint32_t off) {
    if (local != 0) return kNone;
    if (off < kMem) return kBase + off;
    return kNone;
}
static uint8_t* gp(uint32_t ea) { return g_mem.data() + (ea - kBase); }

struct Fix {
    std::vector<Slot<P>> slots;
    Table<P> t;
    std::vector<uint8_t> scratch;
    Fix() : slots(kSlots), scratch(drn::kScratchBytes * 8) {
        t.s = slots.data(); t.prepare = prep; t.resolve = res;
    }
    void mk(Prod& w, int i) { w.inv.scratch = scratch.data() + (size_t)i * drn::kScratchBytes; }
};

static void be32w(std::vector<uint8_t>& v, uint32_t x) { v.push_back(x >> 24); v.push_back(x >> 16); v.push_back(x >> 8); v.push_back(x); }
static void meth(std::vector<uint8_t>& v, uint32_t m, std::initializer_list<uint32_t> d) {
    be32w(v, ((uint32_t)d.size() << 18) | m); for (uint32_t x : d) be32w(v, x);
}
static void batches(std::vector<uint8_t>& v, std::initializer_list<std::pair<uint32_t,uint32_t>> b) {
    be32w(v, 0x40000000u | ((uint32_t)b.size() << 18) | 0x1824u);
    for (auto& p : b) be32w(v, ((p.second - 1u) << 24) | p.first);
}
/* A command block: index array at io idx_io with format fmt, then batch packets. */
static std::vector<uint8_t> block(uint32_t idx_io, uint32_t fmt,
                                  std::vector<std::vector<std::pair<uint32_t,uint32_t>>> pk) {
    std::vector<uint8_t> v;
    meth(v, 0x1680u, { 0x00100000u | 0x80000000u });
    meth(v, 0x181Cu, { idx_io });
    meth(v, 0x1820u, { fmt });
    meth(v, 0x1808u, { 5u });
    for (auto& b : pk) {
        be32w(v, 0x40000000u | ((uint32_t)b.size() << 18) | 0x1824u);
        for (auto& p : b) be32w(v, ((p.second - 1u) << 24) | p.first);
    }
    meth(v, 0x1808u, { 0u });
    while (v.size() % 16) be32w(v, 0);
    return v;
}
static constexpr uint32_t kCmdIo = 0x10000u, kIdxIo = 0x200000u;
static std::vector<uint8_t> idxbytes(uint32_t n, uint32_t seed) {
    std::vector<uint8_t> b(2 * n);
    uint32_t s = seed * 2654435761u + 1u;
    for (uint32_t i = 0; i < n; ++i) { s = s * 1103515245u + 12345u; uint32_t x = (s >> 8) % 3000u; b[2*i] = x >> 8; b[2*i+1] = x; }
    return b;
}
/* One W4 invocation: geometry PUT(s) of the index bytes, then the command PUT, then done. */
static void publish(Table<P>& t, Prod& w, const std::vector<uint8_t>& cmd, const std::vector<uint8_t>& idx,
                    uint32_t idx_io = kIdxIo, bool done = true, uint32_t split = 0) {
    t.begin(w, 1, kBase + kCmdIo, (uint32_t)cmd.size(), kBase);
    const uint32_t ea = kBase + idx_io;
    if (split && split < idx.size()) {
        std::memcpy(gp(ea), idx.data(), split); t.put(w, idx.data(), ea, split);
        std::memcpy(gp(ea + split), idx.data() + split, idx.size() - split);
        t.put(w, idx.data() + split, ea + split, (uint32_t)idx.size() - split);
    } else if (!idx.empty()) {
        std::memcpy(gp(ea), idx.data(), idx.size()); t.put(w, idx.data(), ea, (uint32_t)idx.size());
    }
    std::memcpy(gp(kBase + kCmdIo), cmd.data(), cmd.size());
    t.put(w, cmd.data(), kBase + kCmdIo, (uint32_t)cmd.size());
    if (done) t.publish(w);
    t.close(w);
}
/* The renderer's call: decode reference + lookup. */
static int draw(Table<P>& t, uint32_t first, uint32_t count, uint32_t* out, uint32_t& mn, uint32_t& mx,
                uint32_t idx_io = kIdxIo, const uint8_t* src = nullptr) {
    const uint32_t idx_ea = kBase + idx_io;
    return t.lookup(idx_ea, first, count, src ? src : gp(idx_ea + 2u * first), out, &mn, &mx);
}
static bool equals_decode(const uint32_t* out, uint32_t n, const uint8_t* be, uint32_t mn, uint32_t mx) {
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    for (uint32_t k = 0; k < n; ++k) { uint32_t v = ((uint32_t)be[2*k] << 8) | be[2*k+1];
        if (out[k] != v) return false; if (v < lo) lo = v; if (v > hi) hi = v; }
    return lo == mn && hi == mx;
}

static void t1() {
    drn::Inv v{}; v.cmd_ea = kBase + kCmdIo; v.io_base = kBase;
    auto cmd = block(kIdxIo, 0x11, { { {0,256},{256,256},{512,256},{768,256},{1024,256} }, { {1280,256} }, { {1536,99},{1700,30} }, { {2000,7} } });
    drn::Rec r{};
    drn::Engine::build_rec(v, cmd.data(), (uint32_t)cmd.size(), res, r, false);
    Run runs[drn::kMaxBatches];
    uint32_t n = runs_of(r, runs);
    CHECK(r.nb == 9);
    CHECK(n == 6);
    CHECK(runs[0].first == 0 && runs[0].count == 1024);       /* 1024 cap */
    CHECK(runs[1].first == 1024 && runs[1].count == 256);     /* rest of packet */
    CHECK(runs[2].first == 1280 && runs[2].count == 256);     /* packet end stops coalescing */
    CHECK(runs[3].first == 1536 && runs[3].count == 99);      /* gap */
    CHECK(runs[4].first == 1700 && runs[4].count == 30);
    CHECK(runs[5].first == 2000 && runs[5].count == 7);
    /* lone batch in its own packet is its own run */
    auto cmd2 = block(kIdxIo, 0x11, { { {0,6} } });
    drn::Rec r2{}; drn::Engine::build_rec(v, cmd2.data(), (uint32_t)cmd2.size(), res, r2, false);
    CHECK(runs_of(r2, runs) == 1 && runs[0].count == 6);
}

static void t2_3_4() {
    Fix f; Prod w; f.mk(w, 0);
    auto idx = idxbytes(600, 1);
    auto cmd = block(kIdxIo, 0x11, { { {0,256},{256,256},{512,88} } });
    publish(f.t, w, cmd, idx);
    CHECK(f.t.st.prepared.load() == 1);
    static uint32_t out[1024]; uint32_t mn = 0, mx = 0;
    CHECK(draw(f.t, 0, 600, out, mn, mx) == 1);
    CHECK(equals_decode(out, 600, gp(kBase + kIdxIo), mn, mx));
    /* t3: live bytes change */
    uint8_t* live = gp(kBase + kIdxIo + 2 * 300); live[1] ^= 1;
    CHECK(draw(f.t, 0, 600, out, mn, mx) == 0);
    CHECK(f.t.st.miss_bytes == 1);
    live[1] ^= 1;
    CHECK(draw(f.t, 0, 600, out, mn, mx) == 1);
    /* t4: different first / count / base */
    CHECK(draw(f.t, 0, 599, out, mn, mx) == 0);
    CHECK(draw(f.t, 1, 599, out, mn, mx) == 0);
    CHECK(draw(f.t, 0, 600, out, mn, mx, kIdxIo + 0x1000) == 0);
    CHECK(f.t.st.miss_key == 3);
    CHECK(draw(f.t, 0, 0, out, mn, mx) == 0 && f.t.st.decl_count == 1);
    CHECK(draw(f.t, 0, 1025, out, mn, mx) == 0 && f.t.st.decl_count == 2);
}

static void t5() {
    Fix f; Prod w; f.mk(w, 0);
    auto idx = idxbytes(300, 2);
    /* index range past the PUT bytes */
    publish(f.t, w, block(kIdxIo, 0x11, { { {0,256},{256,100} } }), idx);
    CHECK(f.t.st.runs_outside.load() == 1 && f.t.st.prepared.load() == 0);
    /* u32 indices, VRAM indices */
    publish(f.t, w, block(kIdxIo, 0x01 | 0x00, { { {0,100} } }), idx);   /* fmt type 0 -> u32 */
    publish(f.t, w, block(kIdxIo, 0x10, { { {0,100} } }), idx);          /* location 0 -> VRAM */
    CHECK(f.t.st.recs_skipped.load() == 2 && f.t.st.prepared.load() == 0);
    /* truncated geometry: more extents than kept */
    Prod w2; f.mk(w2, 1);
    auto cmd = block(kIdxIo, 0x11, { { {0,100} } });
    f.t.begin(w2, 1, kBase + kCmdIo, (uint32_t)cmd.size(), kBase);
    std::vector<uint8_t> junk(64);
    for (uint32_t i = 0; i < drn::kMaxExtents + 1; ++i) f.t.put(w2, junk.data(), kBase + 0x400000u + 0x1000u * i, 64);
    std::memcpy(gp(kBase + kIdxIo), idx.data(), idx.size()); f.t.put(w2, idx.data(), kBase + kIdxIo, (uint32_t)idx.size());
    f.t.put(w2, cmd.data(), kBase + kCmdIo, (uint32_t)cmd.size()); f.t.publish(w2); f.t.close(w2);
    CHECK(f.t.st.geom_trunc.load() == 1 && f.t.st.prepared.load() == 0);
}

static bool bad_indices(P& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) {
    bool ok = prep(o, f, c, ea, be); o.indices[c / 2] += 1; return ok; }
static bool bad_minmax(P& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) {
    bool ok = prep(o, f, c, ea, be); o.vmax += 1; return ok; }
static bool bad_be(P& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) {
    bool ok = prep(o, f, c, ea, be); o.be[0] ^= 0x80; return ok; }
static bool bad_first(P& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) {
    bool ok = prep(o, f, c, ea, be); o.first += 1; return ok; }

static void t6() {
    auto idx = idxbytes(200, 3);
    auto cmd = block(kIdxIo, 0x11, { { {0,200} } });
    PrepareFn<P> bad[] = { bad_indices, bad_minmax, bad_be, bad_first };
    for (auto b : bad) {
        Fix f; Prod w; f.mk(w, 0); f.t.prepare = b;
        publish(f.t, w, cmd, idx);
        CHECK(f.t.st.selfcheck_fail.load() == 1 && f.t.st.prepared.load() == 0);
        static uint32_t out[1024]; uint32_t mn, mx;
        CHECK(draw(f.t, 0, 200, out, mn, mx) == 0);
    }
}

static void t7() {
    Fix f; Prod w; f.mk(w, 0);
    auto idx = idxbytes(100, 4);
    publish(f.t, w, block(kIdxIo, 0x11, { { {0,100} } }), idx);
    Slot<P>& s = f.slots[Table<P>::slot_of(kBase + kIdxIo)];
    s.seq.fetch_add(1);
    static uint32_t out[1024]; uint32_t mn, mx;
    CHECK(draw(f.t, 0, 100, out, mn, mx) == 0 && f.t.st.busy == 1);
    /* a producer meeting a busy slot skips it */
    publish(f.t, w, block(kIdxIo, 0x11, { { {0,100} } }), idx);
    CHECK(f.t.st.slot_busy.load() == 1);
    s.seq.fetch_add(1);
    CHECK(draw(f.t, 0, 100, out, mn, mx) == 1);
}

static void t8() {
    Fix f; Prod w; f.mk(w, 0);
    auto idx = idxbytes(100, 5);
    publish(f.t, w, block(kIdxIo, 0x11, { { {0,100} } }), idx, kIdxIo, false);
    CHECK(f.t.st.prepared.load() == 0);
    f.t.publish(w);                      /* done after close: ignored */
    CHECK(f.t.st.prepared.load() == 0);
    static uint32_t out[1024]; uint32_t mn, mx;
    CHECK(draw(f.t, 0, 100, out, mn, mx) == 0);
}

static void t9() {
    Fix f; Prod w; f.mk(w, 0);
    auto idx = idxbytes(1024, 6);
    publish(f.t, w, block(kIdxIo, 0x11, { { {0,256},{256,256},{512,256},{768,256} } }), idx, kIdxIo, true, 700);
    CHECK(f.t.st.prepared.load() == 1 && f.t.st.runs_outside.load() == 0);
    static uint32_t out[1024]; uint32_t mn, mx;
    CHECK(draw(f.t, 0, 1024, out, mn, mx) == 1 && equals_decode(out, 1024, gp(kBase + kIdxIo), mn, mx));
}

static void t10() {
    Fix f; Prod w; f.mk(w, 0);
    auto a = idxbytes(120, 7), b = idxbytes(120, 8);
    auto cmd = block(kIdxIo, 0x11, { { {0,120} } });
    publish(f.t, w, cmd, a);
    publish(f.t, w, cmd, b);
    static uint32_t out[1024]; uint32_t mn, mx;
    CHECK(draw(f.t, 0, 120, out, mn, mx) == 1 && equals_decode(out, 120, b.data(), mn, mx));
    CHECK(draw(f.t, 0, 120, out, mn, mx, kIdxIo, a.data()) == 0);   /* old bytes no longer offered */
}

static void t11() {
    Fix f;
    std::vector<std::vector<uint8_t>> var;
    for (int i = 0; i < 4; ++i) var.push_back(idxbytes(512, 100 + i));
    auto cmd = block(kIdxIo, 0x11, { { {0,256},{256,256} } });
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> pubs{0};
    /* Writers bypass guest memory (each its own scratch) and publish variants to one key. */
    std::vector<std::thread> th;
    for (int t = 0; t < 4; ++t) th.emplace_back([&, t] {
        Prod w; f.mk(w, t);
        uint32_t k = t;
        while (!stop.load(std::memory_order_relaxed)) {
            const auto& idx = var[k++ & 3];
            f.t.begin(w, t, kBase + kCmdIo, (uint32_t)cmd.size(), kBase);
            f.t.put(w, idx.data(), kBase + kIdxIo, (uint32_t)idx.size());
            f.t.put(w, cmd.data(), kBase + kCmdIo, (uint32_t)cmd.size());
            f.t.publish(w); f.t.close(w);
            pubs.fetch_add(1, std::memory_order_relaxed);
        }
    });
    static uint32_t out[1024];
    uint64_t hits = 0, wrong = 0;
    for (int it = 0; it < 400000; ++it) {
        const auto& src = var[it & 3];
        uint32_t mn = 0, mx = 0;
        std::memset(out, 0xEE, sizeof(out));
        if (f.t.lookup(kBase + kIdxIo, 0, 512, src.data(), out, &mn, &mx)) {
            ++hits; if (!equals_decode(out, 512, src.data(), mn, mx)) ++wrong;
        }
    }
    stop = true; for (auto& x : th) x.join();
    std::printf("  t11: pubs=%llu hits=%llu wrong=%llu busy=%llu race=%llu bytes=%llu slot_busy=%llu\n",
                (unsigned long long)pubs.load(), (unsigned long long)hits, (unsigned long long)wrong,
                (unsigned long long)f.t.st.busy, (unsigned long long)f.t.st.race, (unsigned long long)f.t.st.miss_bytes,
                (unsigned long long)f.t.st.slot_busy.load());
    CHECK(wrong == 0);
    CHECK(hits > 0);
    CHECK(f.t.st.selfcheck_fail.load() == 0);
}

static void t13() {
    Fix f; Prod w; f.mk(w, 0);
    auto idx = idxbytes(300, 7);
    publish(f.t, w, block(kIdxIo, 0x11, { { {8,256} }, { {264,36} } }), idx);
    CHECK(f.t.st.prepared.load() == 2);
    uint32_t out[1024], mn, mx;
    CHECK(!draw(f.t, 8, 292, out, mn, mx));
    CHECK(draw(f.t, 8, 256, out, mn, mx) && equals_decode(out, 256, idx.data()+16, mn, mx));
    uint8_t* live = gp(kBase + kIdxIo + 528);
    live[71] ^= 1;
    CHECK(!draw(f.t, 264, 36, out, mn, mx));
    live[71] ^= 1;
    CHECK(draw(f.t, 264, 36, out, mn, mx) && equals_decode(out, 36, idx.data()+528, mn, mx));
}

int main() {
    t1(); t2_3_4(); t5(); t6(); t7(); t8(); t9(); t10(); t11(); t13();
    std::printf("%s (%d failures)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
"""

def find_clang_cl():
    for cand in [r"C:\Program Files\LLVM\bin\clang-cl.exe", r"C:\Program Files (x86)\LLVM\bin\clang-cl.exe"]:
        if Path(cand).exists():
            return cand
    return "clang-cl"

def build_run(td, name, extra):
    src = Path(td) / f"{name}.cpp"
    exe = Path(td) / f"{name}.exe"
    src.write_text(HARNESS, encoding="utf-8")
    cmd = [find_clang_cl(), "/nologo", "/std:c++17", "/O2", "/W3", "/EHsc", f"/I{SRC_DIR}", *extra, str(src), f"/Fe:{exe}"]
    r = subprocess.run(cmd, cwd=td, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr); return False
    r2 = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
    print(r2.stdout, end="")
    if r2.stderr: print(r2.stderr, end="")
    return r2.returncode == 0

def main():
    ok = True
    with tempfile.TemporaryDirectory() as td:
        print("reference prepare_span:")
        ok &= build_run(td, "w4_ix_ref", [])
        print("w4upload::prepare_span:")
        ok &= build_run(td, "w4_ix_upload", ["/DUSE_UPLOAD"])
    print("w4_ix:", "PASS" if ok else "FAIL")
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
