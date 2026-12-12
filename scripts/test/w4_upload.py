"""Compare W4 producer output with the renderer's production index helpers.

Uses synthetic final PUT bytes, no game dump or GPU required. Set PS3RECOMP_DIR
to the patched runtime if it isn't in the default sibling directory.
"""
import os
from pathlib import Path
import subprocess
import tempfile

from w4_drawrec import find_clang_cl

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

HARNESS = r"""
#include "gt5p_w4_ixcons_core.h"
#include "rsx_ix_fast.h"
#include <cassert>
#include <array>
using namespace w4upload;

static uint32_t resolve(int local, uint32_t off) {
    return !local && off < 0x100000 ? 0x40000000 + off : ~0u;
}

static void check_indices() {
    Prepared p;
    uint8_t src[2064];
    uint32_t ref[1024], written[1024], seed = 42;
    for (uint32_t n = 1; n <= 1024; ++n) {
        for (unsigned a = 0; a < 16; ++a) {
            uint8_t* q = src + a;
            for (unsigned i = 0; i < n*2; i++) {
                seed = seed * 1664525u + 1013904223u;
                q[i] = uint8_t(seed >> 24);
            }
            if (a < 2) memset(q, a ? 255 : 0, 2*n);
            uint32_t lo = ~0u, hi = 0;
            rsx_ix_decode_u16_minmax(q, n, 0, ref, &lo, &hi);
            memset(&p, 0x55, sizeof p);
            assert(prepare_span(p, 7, n, 0x40008000, q));
            assert(p.idx_ea == 0x40008000 && p.first == 7 && p.count == n);
            assert(lo == p.vmin && hi == p.vmax);
            assert(!memcmp(p.be, q, 2*n) && !memcmp(p.indices, ref, 4*n));
            if (n < 1024) assert(p.be[2*n] == 0x55 && p.indices[n] == 0x55555555);
            // Final upload depends on the runtime's placement, including a
            // reused region whose base may be lower than the minimum index.
            const uint32_t base = lo / 2;
            rsx_ix_rebase_copy(written, p.indices, n, 0u - base);
            for (unsigned i = 0; i < n; i++) assert(written[i] == ref[i] - base);
        }
    }
    assert(!prepare_span(p, 0, 0, 0, src) && !p.count);
    assert(!prepare_span(p, 0, 1025, 0, src));
    assert(!prepare_span(p, 0, 1, 0, nullptr));
    assert(!prepare_span(p, 0, 2, 0xfffffffe, src));
    assert(!prepare_span(p, 0, 1, 1, src));
    assert(!prepare_span(p, 0x1000000, 1, 0, src));
}

int main() {
    check_indices();
    static w4drawrec::Engine e;
    static uint8_t scratch[w4drawrec::kScratchBytes];
    w4drawrec::Inv v;
    v.scratch = scratch;
    e.begin(v, 1, 0x40080000, 128, 0x40000000);
    // A vertex stream followed by indices spanning a 16 KiB chunk boundary.
    std::array<uint8_t, 18432> ls;
    for (unsigned i = 0; i < ls.size(); ++i) ls[i] = uint8_t(i * 41u + 9u);
    e.geom_put(v, ls.data(), 0x40010000, 16384);
    e.geom_put(v, ls.data()+16384, 0x40014000, 2048);
    assert(v.nx == 1 && v.used == ls.size());
    auto vertices = geometry_span(v, 0x40010000, 16320);
    assert(vertices && !memcmp(vertices, ls.data(), 16320));
    assert(!geometry_span(v, 0x4000ffff, 2));
    assert(!geometry_span(v, 0x400147ff, 2));
    assert(!geometry_span(v, 0xffffffff, 2));
    assert(!geometry_span(v, 0x40010000, 0));
    w4drawrec::Rec r{};
    r.idx_off = 0x13fb0;
    r.prim = 5; r.idx_fmt = 0x11; r.flags = w4drawrec::F_INVALIDATE;
    r.nb = 5;
    for (unsigned i = 0; i < 5; i++) {
        r.b[i].first = 8 + 256*i;
        r.b[i].count = i == 4 ? 2 : 256;
    }
    Prepared p;
    auto prepare = [](Prepared& out, const w4drawrec::Inv& v, const w4drawrec::Rec& r, w4drawrec::ResolveFn map) {
        out.count = 0;
        if (!map) return false;
        w4ix::Run runs[w4drawrec::kMaxBatches];
        if (!w4ix::runs_of(r, runs)) return false;
        const auto& run = runs[0];
        const auto base = map(0, r.idx_off);
        const auto* src = index_source(v, map, r.idx_off, base, run.first, run.count);
        return prepare_span(out, run.first, run.count, base, src);
    };
    assert(prepare(p, v, r, resolve));
    assert(p.first == 8 && p.count == 1024 && p.idx_ea == 0x40013fb0);
    assert(!memcmp(p.be, ls.data()+16320, 2048));
    // A shorter run ending before the next whole batch would exceed 1024.
    r.b[0].count = 255;
    for (unsigned i = 1; i < 5; ++i) --r.b[i].first;
    assert(prepare(p, v, r, resolve) && p.count == 1023);
    ++r.b[1].first;
    assert(prepare(p, v, r, resolve) && p.count == 255);
    --r.b[1].first;
    assert(!prepare(p, v, r, nullptr) && !p.count);
    auto broken = [](int l, uint32_t off) { return resolve(l,off) + (off >= 0x14000); };
    assert(!prepare(p, v, r, broken));
    for (auto bad : {0xfffffff8u, 0xaffffu, 0x20000u, 0x13fb1u}) {
        r.idx_off = bad; assert(!prepare(p, v, r, resolve));
    }
    r.idx_off = 0x13fb0;
    assert(!index_source(v, resolve, 0x13fb0, 0x40013fc0, 8, 256));
    assert(!index_source(v, resolve, 0xfffffff0, 0x40013fb0, 8, 256));
    assert(!index_source(v, resolve, 0x13fb0, 0xfffffffe, 8, 256));
    r.bpkt[1] = 1;
    assert(prepare(p, v, r, resolve) && p.count == 255);
    r.nb = 1;
    r.b[0].count = 3;
    v.trunc = 1; assert(!prepare(p, v, r, resolve));
    v.trunc = 0; assert(prepare(p, v, r, resolve));
    const uint8_t snapshot = p.be[0];
    scratch[16320] ^= 1; ls[16320] ^= 2;
    assert(p.be[0] == snapshot && p.be[0] != ls[16320] && p.be[0] != scratch[16320]);
    e.geom_put(v, ls.data(), 0x40013fc4, 16);
    assert(!prepare(p, v, r, resolve) && !p.count); // ambiguous partial overlap
    v.x[1].scratch_off = 0xffffffffu;
    assert(!geometry_span(v, 0x40013fc4, 4));
    e.end(v);
    assert(!geometry_span(v, 0x40010000, 8));
    puts("W4 upload: 16384 index spans, final rebasing, split PUTs and rejection cases passed");
}
"""


def main():
    with tempfile.TemporaryDirectory(prefix="w4-upload-") as td:
        src = Path(td) / "test.cpp"
        exe = Path(td) / "test.exe"
        src.write_text(HARNESS, encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/std:c++17", "/O2", "/W4",
                        "/EHsc", "-msse4.1", f"/I{ROOT / 'src'}", f"/I{RT / 'libs/video'}",
                        str(src), f"/Fe:{exe}"], cwd=td, check=True)
        subprocess.run([str(exe)], cwd=td, check=True, timeout=30)


if __name__ == "__main__":
    main()
