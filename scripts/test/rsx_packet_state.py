"""Compare the production RSX_PACKET_STATE run with the original run plus
the attribute helper and scalar index setters. No GPU or game data required.
Set PS3RECOMP_DIR to the runtime with the current compatibility patch.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from clang_env import find_clang_cl

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "rsx_commands.h"
static int reuse, packets;
#define RSX_REPLAY_CAP_BUILD
static int g_rsx_rcap_active;
static u32 captured, captured_method;
static void rsx_rcap_method_run(u32 method, const u8* be, u32 n) {
    assert(g_rsx_rcap_active && be);
    captured += n;
    captured_method = method;
}
static int rsx_hot_on(void) { return 1; }
static int rsx_vp_same_on(void) { return reuse; }
static int rsx_vc_same_on(void) { return reuse; }
static u32 written[2];   /* what each way says it changed */
static void rsx_mark_written(const rsx_state* state, u32 bits) { (void)state; written[packets] |= bits; }
#define getenv(x) NULL
/* PRODUCTION */
static rsx_state a, b, base;
static unsigned seed = 123;
static u32 rnd(void) { return seed = 1664525u * seed + 1013904223u; }
static void check(u32 m, const u8* src, u32 n) {
    a = b = base;
    written[0] = written[1] = 0;
    packets = 1;
    u32 k = rsx_process_method_run(&a, m, src, n);
    packets = 0;
    u32 ref = rsx_process_method_run(&b, m, src, n);
    if (!ref) {
        for (; ref < n; ++ref) {
            u32 v, method = m + 4*ref;
            memcpy(&v, src + 4*ref, 4);
            v = __builtin_bswap32(v);
            if (method == NV4097_SET_INDEX_ARRAY_ADDRESS) b.index_array_offset = v;
            else if (method == NV4097_SET_INDEX_ARRAY_DMA) b.index_array_dma = v;
            else if (process_vertex_attrib_method(&b, method, v)) break;
        }
    }
    assert(k == ref && !memcmp(&a, &b, sizeof(a)));
    assert(!(written[0] & ~written[1]));   /* the fast way may announce more, never less */
}
int main(void) {
    u8 buf[176] = {0};
    packets = 1;
    g_rsx_rcap_active = 1;
    assert(!rsx_process_method_run(&a, 0x1680, buf, 16));
    assert(!rsx_process_method_run(&a, 0x181c, buf, 2));
    assert(rsx_process_method_run(&a, 0xb80, buf, 32) == 32);
    assert(captured == 32 && captured_method == 0xb80);
    assert(rsx_process_method_run(&a, 0x1efc, buf, 33) == 33);
    assert(captured == 65 && captured_method == 0x1efc);
    g_rsx_rcap_active = 0;
    /* Four complete vectors and a load at the upper end of the bank.
       Replays include a negative zero and two distinct NaN payloads. */
    reuse = 1;
    buf[2] = 1; buf[3] = 252;
    buf[4] = 0x80;
    buf[8] = buf[12] = 0x7f;
    buf[9] = buf[13] = 0xc0;
    buf[11] = 1; buf[15] = 2;
    check(0x1efc, buf, 17);
    assert(a.vc_gen == 3 && a.vertex_constants_lo == 508 && a.vertex_constants_hi == 511);
    base = a;
    base.vertex_constants_dirty = 0;
    check(0x1efc, buf, 17);
    assert(a.vc_gen == 3 && a.vertex_constants_dirty);
    buf[11] = 2;
    check(0x1efc, buf, 17);
    assert(a.vc_gen == 4);
    check(0xb80, buf, 32);
    assert(a.vp_ucode_gen == 32);
    base = a;
    base.vp_ucode_write = 0;
    base.vp_dirty = 0;
    check(0xb80, buf, 32);
    assert(!a.vp_dirty && a.vp_ucode_gen == 32);
    buf[127] ^= 1;
    check(0xb80, buf, 32);
    assert(a.vp_dirty && a.vp_ucode_gen == 33);
    const u32 methods[] = {0xb80,0xb90,0xbfc,0x1efc,0x1f00,0x1f04,0x1f10,0x1f7c,
        0x1680,0x16bc,0x16c0,0x1740,0x177c,0x1780,0x1808,0x181c,0x1820,0x1824};
    const u32 loads[] = {0, 40, 504, 511, 512, 0xffffffff};
    int cases = 0;
    for (int t = 0; t < 8000; ++t) {
        reuse = t & 1;
        for (unsigned i=0;i<sizeof(buf);i++) buf[i] = (u8)(rnd() >> 24);
        const u32 m = methods[(rnd() >> 8) % (sizeof(methods)/4)];
        const u32 n = 1 + ((rnd() >> 8) % 36);
        u8* src = buf + (t % 16);
        const u32 load = loads[(rnd() >> 8) % 6];
        if (m == 0x1efc) { u32 v = __builtin_bswap32(load); memcpy(src, &v, 4); }
        base.transform_constant_load = load;
        base.vertex_constants_dirty = (t >> 1) & 1;
        base.vertex_constants_lo = 13; base.vertex_constants_hi = 47;
        base.vp_dirty = 0;
        base.vp_ucode_write = t % 5 ? 16 : sizeof(base.vp_ucode) - 16;
        base.vp_ucode_bytes = (t % 3) * 64;
        base.vc_gen = base.vp_ucode_gen = ~3u;
        check(m, src, n);
        base = b;
        base.vp_ucode_write = t % 5 ? 16 : sizeof(base.vp_ucode) - 16;
        base.vp_dirty = base.vertex_constants_dirty = 0;
        check(m, src, n);
        src[(rnd() >> 8) % (4*n)] ^= 0x80;
        check(m, src, n);
        cases += 3;
    }
    printf("PASS replay capture, generation checks and %d randomized packets\n", cases);
}
"""


def main():
    code = (RT / "libs/video/rsx_commands.c").read_text(encoding="utf-8")

    def section(start, end):
        i = code.index(start)
        return code[i:code.index(end, i)]

    prod = section("static int process_vertex_attrib_method(", "/* -----")
    prod += section("static inline int rsx_vc_changed(", "static int rsx_hot_method(")
    prod += section("static void rsx_vp_word(", "/* A non-incrementing DRAW_INDEX_ARRAY")
    # Select both branches in one process without changing either implementation.
    prod = prod[:prod.index("    static int packets = -1;")] + prod[prod.index("    int fast = packets;"):]
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "packet.c"
        exe = src.with_suffix(".exe")
        src.write_text(HARNESS.replace("/* PRODUCTION */", prod), encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/O2", "/std:c17", "-msse4.1",
                        f"/I{RT / 'libs/video'}", f"/I{RT / 'include'}", str(src),
                        f"/Fe:{exe}"], cwd=td, check=True)
        subprocess.run([str(exe)], cwd=td, check=True)


if __name__ == "__main__":
    main()
