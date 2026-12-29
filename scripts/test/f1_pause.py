"""f1_pause.py: offline check of F1 race-pause decisions (GT5P_SETTINGS_PAUSE_LIVE)
and mouse/F1 button-injection isolation.

Extracts decide_pause_live from src/gt5p_settings_ui.cpp and verifies every live,
fallback, and rollback case, plus verifies src/gt5p_mouse.cpp's set_inject preserves
F1's kStart pulse when clearing a mouse tap.

  python scripts/test/f1_pause.py [clang++]
"""
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
CC = sys.argv[1] if len(sys.argv) > 1 else r"C:\Program Files\LLVM\bin\clang++.exe"

ui_src = (ROOT / "src/gt5p_settings_ui.cpp").read_text(encoding="utf-8")
mouse_src = (ROOT / "src/gt5p_mouse.cpp").read_text(encoding="utf-8")

part = re.search(r"/\* \[f1-pause\].*?/\* \[/f1-pause\] \*/", ui_src, re.S)
assert part, "missing [f1-pause] block in src/gt5p_settings_ui.cpp"
assert "g_pad_inject_buttons = (g_pad_inject_buttons & ~s_mouse_inject) | bits;" in mouse_src, \
    "gt5p_mouse.cpp set_inject must only clear s_mouse_inject (not F1's kStart)"
assert "g_pad_inject_buttons &= ~kStart;" in ui_src, \
    "gt5p_settings_ui.cpp must only clear kStart on s_inject_until expiry"

TEST = r"""
#include <cstdint>
#include <cstdio>
%s
static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("line %%d: %%s\n", __LINE__, #c); } } while (0)

int main() {
    /* 1. Live mode (default): driving with no menu rendered pauses even when RaceStart (55/04) never fired. */
    CHECK(decide_pause_live(/*in_race=*/0, /*drives=*/1, /*ra=*/1, /*menu_up=*/0, true) == kPauseYes);
    CHECK(decide_pause_live(1, 1, 1, 0, true) == kPauseYes);
    /* Rolling start / countdown (drives=2) with RaceStart missing. */
    CHECK(decide_pause_live(0, 2, 0, 0, true) == kPauseYes);
    /* Single live hook available: AI driver alone still works without RaceStart; RA alone requires in_race
     * because GTInput::RaceInput also ticks during the top-menu background demo and while paused. */
    CHECK(decide_pause_live(0, 1, -1, 0, true) == kPauseYes);
    CHECK(decide_pause_live(1, -1, 1, 0, true) == kPauseYes);
    CHECK(decide_pause_live(0, -1, 1, 0, true) == kPauseNo);  /* top-menu demo with GT5P_AI_DRIVER=0 */
    CHECK(decide_pause_live(0, 0, 1, 0, true) == kPauseNo);   /* top-menu demo/screensaver: drives=0 wins over ra=1 */

    /* 2. Live mode: interactive menu already drawn (pause bar, starting grid, popup) NEVER toggles Start. */
    CHECK(decide_pause_live(1, 1, 1, 1, true) == kPauseNo);   /* just paused (<500 ms stale drives/ra) */
    CHECK(decide_pause_live(1, 0, 1, 1, true) == kPauseNo);   /* already paused (>500 ms, ra still ticking) */
    CHECK(decide_pause_live(0, 0, 0, 1, true) == kPauseNo);   /* starting grid / main menu */
    CHECK(decide_pause_live(0, 2, 1, 1, true) == kPauseNo);   /* popup over rolling start */

    /* 3. Live mode: driving, but mRenderContext hook unavailable -> fall back to mListBox scan. */
    CHECK(decide_pause_live(0, 1, 1, -1, true) == kPauseNeedScan);
    CHECK(decide_pause_live(1, 2, 0, -1, true) == kPauseNeedScan);

    /* 4. Live mode: not ticking (menu screensaver, replay, >500 ms hitch, or Prologue hooks off). */
    CHECK(decide_pause_live(0, 0, 0, 0, true) == kPauseNo);        /* screensaver / non-race */
    CHECK(decide_pause_live(0, -1, -1, -1, true) == kPauseNo);     /* Prologue menu */
    CHECK(decide_pause_live(1, 0, 0, 0, true) == kPauseNeedScan);  /* >500 ms hitch or replay -> check mListBox */
    CHECK(decide_pause_live(1, -1, -1, -1, true) == kPauseNeedScan); /* Prologue / hooks disabled -> legacy scan */

    /* 5. Rollback (GT5P_SETTINGS_PAUSE_LIVE=0): ignores live hooks, exact legacy behavior. */
    CHECK(decide_pause_live(0, 1, 1, 0, false) == kPauseNo);
    CHECK(decide_pause_live(1, 0, 0, 1, false) == kPauseNeedScan);
    CHECK(decide_pause_live(1, 1, 1, 0, false) == kPauseNeedScan);

    /* 6. Mouse/F1 inject isolation: clearing mouse tap must preserve F1's kStart. */
    const uint32_t kStart = 1u << 3, kCross = 1u << 14;
    uint32_t inj = 0, mouse_inj = 0;
    auto mouse_set = [&](uint32_t bits) { inj = (inj & ~mouse_inj) | bits; mouse_inj = bits; };
    mouse_set(kCross);              /* mouse click tap in flight */
    inj |= kStart;                  /* F1 opens and pulses Start */
    mouse_set(0);                   /* gt5p_mouse_poll give_back clears its tap on the same tick */
    CHECK(inj == kStart);           /* kStart survives! */
    inj &= ~kStart;                 /* F1 timer expires */
    CHECK(inj == 0);

    printf(bad ? "FAILED\n" : "f1_pause: PASS (21 checks)\n");
    return bad != 0;
}
""" % part.group(0)

with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    (td / "t.cpp").write_text(TEST, encoding="utf-8")
    subprocess.run([CC, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-o", str(td / "t.exe"), str(td / "t.cpp")], check=True)
    sys.exit(subprocess.run([str(td / "t.exe")]).returncode)
