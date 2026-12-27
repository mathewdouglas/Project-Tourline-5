"""Structural regression test for #110 (purple/garbled My Home icons after Photo Travel, 2.11).

The eviction write-back of a retired render target must not overwrite pages the guest
rewrote after the target was filled from guest memory (RSX_RT_EVICT_WW). This checks the
source wiring only (the write-watch path needs GetWriteWatch and is checked live):
  - the switch exists and defaults on;
  - a target records its write-watch generation when it is seeded from guest memory;
  - the eviction skips the whole write-back when every page is newer, and otherwise
    skips the newer pages pixel by pixel;
  - the renderer's own writes into guest memory (eviction, small-target and readback
    write-backs) are not taken for guest writes by other targets.
Needs the runtime with this repo's patch applied: PS3RECOMP_DIR or ../ps3recomp-tourline5.
"""
import os
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))


def cut(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def main():
    be = backend_text(RUNTIME).replace("\r\n", "\n")
    on = cut(be, "static int rt_evict_ww_on(void)", "static void off_rt_ww_own_write(")
    assert 'getenv("RSX_RT_EVICT_WW")' in on and "on = !(e && e[0] == '0');" in on, "switch must default on, =0 off"

    assert "r->ww_gen = 0;" in be, "new targets start with no generation"
    assert "if (r->gsum_ok) r->ww_gen = tex_ww_harvest(lea, w * h * 4u);" in be, \
        "seeding from guest memory records the generation"

    wb = cut(be, "static void off_rt_evict_writeback(int slot)", "/* Free a target as eviction does")
    assert "nskip += s_tww_page_gen[p] > r->ww_gen;" in wb
    assert "if (nskip == pg1 - pg0 + 1u)" in wb and "return; }" in wb[wb.index("if (nskip == pg1 - pg0 + 1u)"):], \
        "all pages rewritten: no write-back"
    assert "pgskip[p - pg0] = s_tww_page_gen[p] > r->ww_gen;" in wb
    assert "if (!skip && pgskip) skip = pgskip[" in wb, "per-page skip in the pixel loop"
    assert wb.count("free(pgskip);") == 1 and wb.index("pgskip = (u8*)calloc") > wb.index("if (why)"), \
        "allocated after the early returns, freed once"
    assert "off_rt_ww_own_write(src, w * h * 4u);" in wb
    # The old content-hash guard is kept: the new rule only removes write-backs.
    assert "gsum" in wb

    own = cut(be, "static void off_rt_ww_own_write(", "static void off_rt_evict_writeback(int slot)")
    assert "if (!o->res || !o->ww_gen) continue;" in own and "if (g) o->ww_gen = g;" in own

    assert be.count("off_rt_ww_own_write(") == 5, "definition, eviction, wb_flush and two in lrb_flush"
    assert "off_rt_ww_own_write(s_wb_done[bk][k].ea" in be
    assert "off_rt_ww_own_write(s_lrb[k].ea, s_lrb[k].h * s_lrb[k].pitch);" in be
    assert "if (s_lrb[k].dst_ea) off_rt_ww_own_write(s_lrb[k].dst_ea" in be
    print("issue_110_evict_ww: PASS")


if __name__ == "__main__":
    main()
