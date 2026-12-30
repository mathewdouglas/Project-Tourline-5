"""The race display's editor (src/gt5p_hud.cpp, src/gt5p_hud_text.h), offline, for both versions' fields.

Compiles the real file with a made-up page of widgets in memory. Checks where a part's corner ends up when it is moved, made
larger or left out, that a value the game sets itself is kept, that taking a change back restores every byte but the
"has changed" bit, that nothing is written without a change, and that the text of the settings survives reading and writing.
Usage: python scripts/test/race_display.py   (PS3RECOMP_DIR: the runtime, for ppu_context.h)"""
import json, os, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
if not (RT / "runtime/ppu/ppu_context.h").is_file():
    RT = ROOT.parent / "ps3recomp-tourline5"
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
MAIN = r'''
#include "ppu_context.h"
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "gt5p_hud.h"
#include "gt5p_hud_text.h"
static const uint32_t K[] = { GT5P_HUD_AT };
enum { FN, FIRST, SHIFT, SCALE, CENTRE, CHANGED, BIT, PLACE, TEXT, SHOWN, SHOWN_BIT, TOLD, TOLD_BIT };
static bool two_wanted, two_there; void gt5p_script_second_map(bool on) { two_wanted = on; } bool gt5p_script_has_second_map(void) { return two_there; }
extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
static int drawn; static void draw(ppu_context*) { drawn++; }
extern const func_entry function_table[]; const func_entry function_table[] = { { 0x1234, nullptr, "" }, { K[FN], draw, "" } };
extern const uint64_t function_table_count; const uint64_t function_table_count = 2;
uint8_t* vm_base; static void (*hook)(ppu_context*);
void ppu_register_function(uint64_t a, void (*f)(ppu_context*)) { if (a == K[FN]) hook = f; }
}
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void w32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }
static uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
static void wf(uint32_t a, float f) { uint32_t v; memcpy(&v, &f, 4); w32(a, v); }
static float rf(uint32_t a) { uint32_t v = r32(a); float f; memcpy(&f, &v, 4); return f; }
static uint32_t top = 0x20000;
static uint32_t widget(uint32_t parent, const char* name, float x, float y, float w, float h, float cx, float cy) {
    const uint32_t a = top; top += 0x400;
    const uint32_t rec = top, text = K[TEXT] ? rec + K[TEXT] : rec + 0x40; top += 0x100;
    strcpy((char*)vm_base + text, name); w32(a + 0x18, rec); if (!K[TEXT]) w32(rec + 4, text);
    const float p[4] = { x, y, w, h }; for (int i = 0; i < 4; i++) wf(a + K[PLACE] + 4 * i, p[i]);
    wf(a + K[CENTRE], cx); wf(a + K[CENTRE] + 4, cy); wf(a + K[SCALE], 1); wf(a + K[SCALE] + 4, 1);
    if (parent) {
        w32(a + 0x48, parent);
        uint32_t at = parent + K[FIRST];
        while (r32(at)) at = r32(at) + 0x50;
        w32(at, a);
    }
    return a;
}
/* Where the game draws a point of a widget: around its centre. */
static float at(uint32_t w, int axis, float part) {
    const float place = rf(w + K[PLACE] + 4 * axis), len = rf(w + K[PLACE] + 8 + 4 * axis), c = rf(w + K[CENTRE] + 4 * axis);
    return place + c * len + rf(w + K[SHIFT] + 4 * axis) + rf(w + K[SCALE] + 4 * axis) * (part - c) * len;
}
static bool near_(float a, float b) { return fabsf(a - b) < 0.01f; }
int main() {
    vm_base = (uint8_t*)VirtualAlloc(nullptr, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    const uint32_t page = widget(0, "OnboardMeterRoot", 0, 0, 1920, 1080, .5f, .5f), face = widget(page, "RaceDisplayFace", 0, 0, 1, 1, .5f, .5f);
    const uint32_t map = widget(page, "MapClip", 20, 160, 400, 400, .5f, .5f), right = widget(page, "InfoRight", 0, 0, 1920, 1080, .5f, .5f);
    const uint32_t best = widget(right, "BestLap", 1584, 124, 304, 92, .5f, .5f), last = widget(right, "LastLap", 1584, 222, 304, 92, 1, 0);
    const uint32_t names = widget(page, "DriverName", 0, 0, 360, 48, .5f, .5f), lap = widget(page, "LastLap", 1, 2, 3, 4, 0, 0);
    wf(last + K[SCALE], .9f); wf(last + K[SCALE] + 4, .9f);
    _putenv("GT5P_HUD=");
    gt5p_hud_install();
    CHECK(hook && gt5p_hud_available());
    static ppu_context c; memset(&c, 0, sizeof c); c.gpr[3] = face;
    static uint8_t was[1 << 20]; memcpy(was, vm_base, sizeof was);
    hook(&c); CHECK(drawn == 1 && !memcmp(was, vm_base, sizeof was));                       /* no change: nothing is written */

    gt5p_hud_read("map:100,-40,50,1;totals:-200,10,150,1;names:300,300,200,0;nonsense:1,2;tires:9,9,100,1");
    for (int k = 0; k < 3; k++) hook(&c);                                                 /* again and again: no drift */
    CHECK(near_(at(map, 0, 0), 120) && near_(at(map, 0, 1), 320) && near_(at(map, 1, 0), 120) && near_(at(map, 1, 1), 320));
    CHECK(near_(at(best, 0, 1), 1688) && near_(at(best, 0, 0), 1688 - 456) && near_(at(best, 1, 0), 32 + 92 * 1.5f + 10));
    CHECK(near_(at(last, 0, 1), 1688) && near_(rf(last + K[SCALE]), 1.35f) && near_(at(last, 1, 0), 32 + 190 * 1.5f + 10));
    CHECK(rf(names + K[SCALE]) == 0 && rf(names + K[SCALE] + 4) == 0);
    CHECK((r32(map + K[CHANGED]) & K[BIT]) && !r32(lap + K[CHANGED]) && !r32(right + K[CHANGED]));
    CHECK(!memcmp(was + lap, vm_base + lap, 0x300) && !memcmp(was + right, vm_base + right, 0x300));

    wf(best + K[SHIFT], 7); wf(best + K[SHIFT] + 4, 0); wf(best + K[SCALE], 1); wf(best + K[SCALE] + 4, 1);   /* the game sets it */
    hook(&c); CHECK(near_(at(best, 0, 1), 1688 + 7 * 1.5f));
    w32(best + K[CHANGED], 0); hook(&c); CHECK(!r32(best + K[CHANGED]));                   /* nothing new: not marked */

    gt5p_hud_read(nullptr); hook(&c);
    CHECK(rf(best + K[SHIFT]) == 7 && rf(best + K[SCALE]) == 1);
    wf(best + K[SHIFT], 0);
    for (uint32_t w : { map, best, last, names }) w32(w + K[CHANGED], 0);
    CHECK(!memcmp(was, vm_base, sizeof was));                                             /* as it was */
    hook(&c); CHECK(!memcmp(was, vm_base, sizeof was));

    const uint32_t work = widget(page, "DivWork", 0, 0, 1920, 1080, .5f, .5f), two = widget(work, "MapClip", 20, 160, 400, 400, .5f, .5f);
    CHECK(!two_wanted);
    gt5p_hud_read("map2:0,0,100,1"); CHECK(two_wanted); two_there = true; hook(&c);
    CHECK(!(r32(two + K[SHOWN]) & K[SHOWN_BIT]) && !(K[TOLD] && r32(two + K[TOLD])));        /* hidden, as the first one is */
    w32(map + K[SHOWN], r32(map + K[SHOWN]) | K[SHOWN_BIT]); const uint32_t others = r32(two + K[SHOWN]); hook(&c);
    CHECK(r32(two + K[SHOWN]) == (others | K[SHOWN_BIT]) && (!K[TOLD] || r32(two + K[TOLD]) == K[TOLD_BIT]));
    w32(map + K[SHOWN], r32(map + K[SHOWN]) & ~K[SHOWN_BIT]); hook(&c); CHECK(r32(two + K[SHOWN]) == others);
    CHECK(near_(at(two, 0, 1), 1888) && near_(at(two, 0, 0), 1588) && near_(at(two, 1, 1), 1052) && near_(at(two, 1, 0), 752) && near_(at(map, 0, 0), 20));
    gt5p_hud_read("map2:-10,-20,200,1"); hook(&c); CHECK(near_(at(two, 0, 1), 1878) && near_(at(two, 0, 0), 1278) && near_(at(two, 1, 1), 1032));
    gt5p_hud_read(""); CHECK(!two_wanted); hook(&c); hook(&c); CHECK(rf(two + K[SCALE]) == 0);            /* a map that is there stays hidden */
    GT5PHud m; m.read("map2:0,0,100,1"); CHECK(m.text() == "map2:0,0,100,1"); m.read("map2:0,0,100,0"); CHECK(m.text().empty());

    gt5p_hud_read("map:5,5"); w32(page + K[FIRST], map); hook(&c); CHECK(near_(rf(map + K[SHIFT]), 0));    /* not the page's first */
    c.gpr[3] = 0x7000; hook(&c); c.gpr[3] = 0; hook(&c); CHECK(drawn == 17);

    GT5PHud h; h.read("map:1,2,300,1;fuel:-5,0,100,0;lap:99999,-99999,9999,7;names:4,4,50,1;dials:x;time:3");
    CHECK(h.text() == "map:1,2,300,1;fuel:-5,0,100,0;lap:1920,-1080,300,1");
    GT5PHud g; g.read(h.text().c_str()); CHECK(g.text() == h.text());
    g.read(""); CHECK(g.text().empty()); g.read(";;map:;:"); CHECK(g.text().empty());
    printf("ok\n");
}
'''
targets = json.loads((ROOT / "config/targets.json").read_text(encoding="utf-8"))
bad = 0
for name in ("BCUS98114-v104", "BCUS98114-v211"):
    t = targets["targets"][name] if "targets" in targets else targets[name]
    at = ",".join(v + "u" for v in t["race_display"])
    with tempfile.TemporaryDirectory(prefix="pt5-hud-") as d:
        d = pathlib.Path(d); (d / "main.cpp").write_text(MAIN)
        r = subprocess.run([clang, "/nologo", "/O2", "/EHsc", "/std:c++20", "-Wno-everything", "/D_CRT_SECURE_NO_WARNINGS", f"/DGT5P_HUD_AT={at}", "/DGT5P_VM_PAGES_HOST=0",
                            "/I", str(RT / "runtime/ppu"), "/I", str(RT / "include"), "/I", str(ROOT / "src"), "main.cpp", str(ROOT / "src/gt5p_hud.cpp"), "/Fe:t.exe"], cwd=d, capture_output=True, text=True)
        if r.returncode: print(r.stdout[-3000:] + r.stderr[-3000:]); sys.exit(1)
        r = subprocess.run([str(d / "t.exe")], capture_output=True, text=True)
        print(name, r.stdout.strip() or f"ended with {r.returncode:#x}"); bad |= r.stdout.strip() != "ok"
print("race_display:", "FAILED" if bad else "ok"); sys.exit(bad)
