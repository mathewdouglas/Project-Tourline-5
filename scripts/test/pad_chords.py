"""Controller hotkeys (#90): the combination rules (pad_chords.h) and the names in gt5p_settings.toml.

Compiles the header and the settings' own name functions and plays button sequences through them. No game."""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR", ROOT / "scratch" / "runtime"))
CLANG = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"

src = (ROOT / "src" / "gt5p_settings.cpp").read_text(encoding="utf-8")
names = src[src.index("const struct { const char* name; int bit; } kPadBtnMap"):src.index("int speed_key_code(")]

MAIN = r'''
#include <stdio.h>
#include <string.h>
#include <string>
#include "pad_chords.h"
%s
static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("line %%d: %%s\n", __LINE__, #c); } } while (0)
enum { SEL = 1, L3 = 2, R3 = 4, TRI = 1 << 12, CROSS = 1 << 14 };
static volatile unsigned masks[PAD_CHORDS];
static unsigned hide, was;
static int hits;
/* One poll: what the game sees; counts the combination's presses. */
static unsigned poll(unsigned held, unsigned mask)
{
    hits += pad_chord_hit(held, held & ~was, mask);
    was = held;
    return held & ~pad_chord_hide(held, masks, PAD_CHORDS, &hide);
}
static void fresh(unsigned m) { masks[0] = m; hide = was = 0; hits = 0; }
int main()
{
    fresh(L3 | R3);
    CHECK(poll(L3, L3 | R3) == L3);                 /* the first alone reaches the game */
    CHECK(poll(L3 | R3, L3 | R3) == 0 && hits == 1);
    CHECK(poll(L3 | R3, L3 | R3) == 0 && hits == 1); /* held: once */
    CHECK(poll(R3, L3 | R3) == 0);                  /* the one still held stays hidden */
    CHECK(poll(L3 | R3, L3 | R3) == 0 && hits == 2); /* the other pressed again: a new press */
    CHECK(poll(0, L3 | R3) == 0);
    CHECK(poll(R3, L3 | R3) == R3 && hits == 2);    /* all let go: normal again */
    fresh(SEL | TRI);
    CHECK(poll(CROSS | SEL | TRI, SEL | TRI) == CROSS && hits == 1); /* other buttons go on: still accelerating */
    CHECK(poll(CROSS | TRI, SEL | TRI) == CROSS);
    CHECK(poll(CROSS, SEL | TRI) == CROSS);
    CHECK(poll(CROSS | TRI, SEL | TRI) == (CROSS | TRI) && hits == 1);
    fresh(L3);                                      /* a single button: as before, the game sees it */
    CHECK(poll(L3, L3) == L3 && hits == 1);
    CHECK(poll(L3, L3) == L3 && hits == 1);
    fresh(0);                                       /* off */
    CHECK(poll(0xFFFF, 0) == 0xFFFF && hits == 0);

    CHECK(pad_btn_code("off") == 0 && pad_btn_code("L3") == L3 && pad_btn_code("l3+r3") == (L3 | R3));
    CHECK(pad_btn_code("Select + Triangle") == (SEL | TRI) && pad_btn_code(" r3 ") == R3);
    for (const char* v : { "", "+", "l3+", "l3+l3", "l3+off", "off+l3", "l3+r3+select", "nope", "l3+nope" })
        if (pad_btn_code(v) >= 0) { bad++; printf("taken: \"%%s\"\n", v); }
    CHECK(pad_btn_name(0) == "off" && pad_btn_name(L3) == "l3");
    for (int a = 0; a < 16; a++) for (int b = 0; b < 16; b++) {
        const int m = 1 << a | 1 << b;
        CHECK(pad_btn_code(pad_btn_name(m).c_str()) == m);
    }
    puts(bad ? "FAILED" : "PASS");
    return bad != 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    p = pathlib.Path(d)
    (p / "t.cpp").write_text(MAIN % names, encoding="utf-8")
    subprocess.run([CLANG, "-nologo", "-EHsc", "-w", "-std:c++20", "-I", str(RT / "libs" / "input"), "t.cpp", "-o", "t.exe"], cwd=d, check=True)
    sys.exit(subprocess.run([str(p / "t.exe")]).returncode)
