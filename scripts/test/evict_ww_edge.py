"""A render target's first and last page when it goes back to the game's memory (RSX_RT_EVICT_WW_EDGE).

Compiles the backend's rt_evict_edges() and checks when a page shared with a neighbour is still written back:
  - written since, but the page next to it inside the target was not: the neighbour's write, write back;
  - the page next to it was written too: the game replaced the target's bytes (#110), leave it alone;
  - a target that starts or ends on a page, one within a single page, and the switch off: as before.
Needs the runtime with this repo's patch applied: PS3RECOMP_DIR or ../ps3recomp-tourline5.
"""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

MAIN = r'''
int main(int argc, char** argv)
{
    (void)argv;
    static u32 gen[0x100000];
    s_tww_page_gen = gen;
    const u32 lo = 0xC66F9880u, hi = lo + 256u * 512u * 4u;   /* the damage map: 0x880 into its first page */
    const u32 a = lo >> 12, b = (hi - 1u) >> 12;
    int bad = 0;
#define T(want, l, h) do { int g_ = rt_evict_edges(l, h, 5); int w_ = argc > 1 ? 0 : (want); \
        if (g_ != w_) { printf("line %d: %d, wanted %d\n", __LINE__, g_, w_); bad++; } } while (0)
    T(0, lo, hi);
    gen[a] = 6; T(1, lo, hi);
    gen[b] = 6; T(3, lo, hi);
    gen[b - 1] = 6; T(1, lo, hi);
    gen[a + 1] = 6; T(0, lo, hi);
    gen[b] = gen[b - 1] = gen[a + 1] = 0;
    T(0, a << 12, hi);                       /* starts on a page: not shared */
    gen[a] = 0; gen[b] = 6; T(0, lo, (b + 1) << 12);
    gen[b] = 0; gen[a] = 6; T(0, lo, lo + 64);                 /* one page */
    gen[a + 1] = 6; T(0, lo, ((a + 1) << 12) + 64);            /* two, both written */
    gen[a + 1] = 0; T(1, lo, ((a + 1) << 12) + 64);
    return bad;
}
'''


def main():
    be = backend_text(RUNTIME).replace("\r\n", "\n")
    i = be.index("static int rt_evict_edges(")
    fn = be[i:be.index("\n}\n", i) + 3]
    wb = be[be.index("static void off_rt_evict_writeback(int slot)"):be.index("/* Free a target as eviction does")]
    assert "nskip -= (edge & 1) + (edge >> 1);" in wb and wb.index("nskip -= ") < wb.index("if (nskip == pg1 - pg0 + 1u)")
    assert "if (pgskip && (edge & 1)) pgskip[0] = 0;" in wb and "if (pgskip && (edge & 2)) pgskip[pg1 - pg0] = 0;" in wb
    work = Path(tempfile.mkdtemp(prefix="test-edge-", dir=ROOT / "scratch"))
    try:
        (work / "t.c").write_text("#include <stdio.h>\n#include <stdlib.h>\n#include <stdint.h>\ntypedef uint32_t u32;\n"
                                  "static u32* s_tww_page_gen;\n" + fn + MAIN, encoding="utf-8")
        cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
        subprocess.run([cc, "-O1", "-D_CRT_SECURE_NO_WARNINGS", str(work / "t.c"), "-o", str(work / "t.exe")], check=True)
        env = {k: v for k, v in os.environ.items() if k != "RSX_RT_EVICT_WW_EDGE"}
        subprocess.run([str(work / "t.exe")], check=True, env=env)
        subprocess.run([str(work / "t.exe"), "off"], check=True, env=dict(env, RSX_RT_EVICT_WW_EDGE="0"))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("evict_ww_edge: PASS")


if __name__ == "__main__":
    main()
