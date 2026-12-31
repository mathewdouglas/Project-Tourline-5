"""Going early from a pit stop (src/gt5p_pit.cpp), offline, for both versions' fields.

Compiles the real file with a made-up race in memory: a car in the pits, its order and the race's clock. Checks how many litres
are in the car and when the work ends after a press, that tires and another driver still take their time, that a press outside a
stop does nothing, that other cars and online cars are left alone, and that GT5P_PIT_GO=0 writes nothing.
Usage: python scripts/test/pit_stop.py   (PS3RECOMP_DIR: the runtime, for ppu_context.h)"""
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
#include <stdlib.h>
#include <string.h>
static const uint32_t K[] = { GT5P_PIT_AT };
enum { ORDER, STEP, STRIDE, REMOTE, END, COPY, LEFT, CLOCK, BOX };
extern "C" {
uint8_t* vm_base; int gt5p_player_car(void) { return 2; }
int gt5p_pit_order(void*); int gt5p_pit_step(void*); int gt5p_pit_crew(void*); unsigned gt5p_pit_gain(void); void gt5p_pit_go(void);
}
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void w32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }
static uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
static void w64(uint32_t a, uint64_t v) { v = _byteswap_uint64(v); memcpy(vm_base + a, &v, 8); }
static uint64_t r64(uint32_t a) { uint64_t v; memcpy(&v, vm_base + a, 8); return _byteswap_uint64(v); }
static void wf(uint32_t a, float f) { uint32_t v; memcpy(&v, &f, 4); w32(a, v); }
static float rf(uint32_t a) { uint32_t v = r32(a); float f; memcpy(&f, &v, 4); return f; }
enum { RACE = 0x10000, CARS = 0x20000, ORDERS = 0x40000, TIME = 0x50000, SENT = 0x51000, COPIES = 0x52000 };
static ppu_context c;
static uint32_t car(int i) { return CARS + i * K[STRIDE]; }
static uint8_t* ord(int i) { return vm_base + ORDERS + i * 28 + 8; }
static void step(uint64_t now) { w64(TIME + K[CLOCK], now); memset(&c, 0, sizeof c); c.gpr[3] = RACE; gt5p_pit_step(&c); }
/* The game asks whether a box's crew is done: whether we answer. */
static bool crew(int box, uint32_t race = RACE) { memset(&c, 0, sizeof c); c.gpr[3] = race; c.gpr[4] = box; const int r = gt5p_pit_crew(&c); return r && c.gpr[3] == 1; }
/* The menu's order for car i, and the work starting at `now`, as the game has it. */
static void stop(int i, int tires, int litres, int more_ms, uint64_t now) {
    uint8_t* o = vm_base + SENT; memset(o, 0, 28); o[1] = o[2] = (uint8_t)tires; o[5] = (uint8_t)litres;
    const int t = litres * 5 > (tires != -1 ? 80 : 0) ? litres * 5 : tires != -1 ? 80 : 0; o[0xE] = t >> 8; o[0xF] = t & 255;
    memset(&c, 0, sizeof c); c.gpr[3] = RACE; c.gpr[4] = i; c.gpr[5] = SENT; gt5p_pit_order(&c);
    memcpy(ord(i), o, 20);
    w64(car(i) + K[END], now + t * 100 + more_ms); if (K[COPY]) { w32(car(i) + K[COPY], COPIES + i * 16); w64(COPIES + i * 16 + 8, now + t * 100 + more_ms); }
    if (K[LEFT]) wf(car(i) + K[LEFT], (float)litres);
    w32(car(i) + 8, 5); vm_base[car(i) + K[BOX]] = (uint8_t)(i + 10);
}
int main(int n, char** v) {
    vm_base = (uint8_t*)VirtualAlloc(nullptr, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    w32(RACE + 0x234, CARS); w32(RACE + 0x93C, ORDERS); w32(RACE + 0x1C, TIME);
    const bool off = n > 1;
    if (!off) {                                                                               /* the crew's animation */
        stop(2, -1, 0, 0, 1000000); step(1000000); CHECK(gt5p_pit_gain() == 10700 && !crew(12)); step(1003000); CHECK(gt5p_pit_gain() == 7700);
        gt5p_pit_go(); step(1003016); CHECK(crew(12) && !crew(13) && !crew(12, RACE + 16) && !gt5p_pit_gain()); step(1003032); CHECK(crew(12) && !gt5p_pit_gain());
        w32(car(2) + 8, 4); step(1003048); CHECK(!crew(12));                                  /* over once it leaves */
        stop(2, 7, 0, 0, 1100000); step(1100000); gt5p_pit_go(); step(1100016); CHECK(!crew(12)); w32(car(2) + 8, 3); step(1100032);     /* tires */
        stop(2, -1, 0, 9000, 1200000); w32(ORDERS + 2 * 28 + 4, 9 << 16); step(1200000); gt5p_pit_go(); step(1200016); CHECK(!crew(12));  /* another driver */
        w32(ORDERS + 2 * 28 + 4, 0); w32(car(2) + 8, 3); step(1200032);
    }
    gt5p_pit_go(); step(1000); CHECK(gt5p_pit_gain() == 0);                                  /* no stop: nothing */
    stop(2, -1, 60, 0, 100000); stop(3, -1, 50, 0, 100000); stop(2, -1, 60, 0, 100000);      /* 30 s of fuel only; another car too */
    static uint8_t was[1 << 20]; memcpy(was, vm_base, sizeof was);
    step(100000); step(110000);
    if (off) { gt5p_pit_go(); step(110016); w64(TIME + K[CLOCK], r64(TIME + K[CLOCK])); memcpy(was + TIME, vm_base + TIME, 0x40); CHECK(!gt5p_pit_gain() && !memcmp(was, vm_base, sizeof was)); printf("ok\n"); return 0; }
    if (K[LEFT]) {                                                                            /* 02.11: a little each step */
        CHECK(gt5p_pit_gain() == 30000); wf(car(2) + K[LEFT], 40); step(110016); CHECK(gt5p_pit_gain() == 20000);
        gt5p_pit_go(); step(110032); CHECK(rf(car(2) + K[LEFT]) == 0 && rf(car(3) + K[LEFT]) == 50 && !gt5p_pit_gain());
        CHECK(r64(car(2) + K[END]) == 130000 && ord(2)[5] == 60);
        w32(car(2) + 8, 3); step(110048); gt5p_pit_go(); step(110064);                        /* it leaves: a press is too late */
        stop(2, 1, 60, 0, 200000); step(200000); CHECK(gt5p_pit_gain() == 30000);
        w32(car(2) + K[REMOTE], 1); step(200016); gt5p_pit_go(); step(200032); CHECK(!gt5p_pit_gain() && rf(car(2) + K[LEFT]) == 60);
        printf("ok\n"); return 0;
    }
    CHECK(gt5p_pit_gain() == 20000);
    gt5p_pit_go(); step(110016);
    CHECK(ord(2)[5] == 20 && r64(car(2) + K[END]) == 110016 && r64(COPIES + 2 * 16 + 8) == 110016 && !gt5p_pit_gain());
    CHECK(ord(3)[5] == 50 && r64(car(3) + K[END]) == 125000);
    w32(car(2) + 8, 3); step(110032); gt5p_pit_go(); step(110048); CHECK(ord(2)[5] == 20);

    stop(2, 7, 60, 0, 200000); step(200000); step(202000); CHECK(gt5p_pit_gain() == 22000);  /* tires take their 8 s */
    gt5p_pit_go(); step(202016); CHECK(r64(car(2) + K[END]) == 208000 && ord(2)[5] == 16 && ord(2)[1] == 7);
    w32(car(2) + 8, 3); step(208016);
    stop(2, 7, 10, 0, 300000); step(300000); step(301000); CHECK(!gt5p_pit_gain());           /* tires longer than fuel: nothing to save */
    gt5p_pit_go(); step(301016); CHECK(r64(car(2) + K[END]) == 308000 && ord(2)[5] == 10);
    w32(car(2) + 8, 3); step(308016);
    stop(2, -1, 100, 12000, 400000); step(400000); step(405000); CHECK(gt5p_pit_gain() == 50000);   /* another driver: 12 s */
    gt5p_pit_go(); step(405016); CHECK(r64(car(2) + K[END]) == 412000 && ord(2)[5] == 24);
    w32(car(2) + 8, 3); step(412016);
    stop(2, -1, 60, 0, 600000); step(600017); step(605000); CHECK(gt5p_pit_gain() == 25000);                  /* first seen a picture late, as in the game */
    gt5p_pit_go(); step(605017); CHECK(r64(car(2) + K[END]) == 605017 && ord(2)[5] == 10);
    w32(car(2) + 8, 3); step(605032);
    stop(2, 7, 60, 0, 700000); step(700017); step(702017); gt5p_pit_go(); step(702034); CHECK(r64(car(2) + K[END]) == 708017 && ord(2)[5] == 16);
    w32(car(2) + 8, 3); step(708032);
    stop(2, -1, 60, 0, 500000); w32(car(2) + K[REMOTE], 1); step(500000); gt5p_pit_go(); step(501000); CHECK(ord(2)[5] == 60 && !gt5p_pit_gain());
    printf("ok\n");
}
'''
targets = json.loads((ROOT / "config/targets.json").read_text(encoding="utf-8"))
targets = targets.get("targets", targets)
bad = 0
for name in ("BCUS98114-v104", "BCUS98114-v211"):
    at = ",".join(v + "u" for v in targets[name]["pit_stop"])
    with tempfile.TemporaryDirectory(prefix="pt5-pit-") as d:
        d = pathlib.Path(d); (d / "main.cpp").write_text(MAIN)
        r = subprocess.run([clang, "/nologo", "/O2", "/EHsc", "/std:c++20", "-Wno-everything", "/D_CRT_SECURE_NO_WARNINGS", f"/DGT5P_PIT_AT={at}",
                            "/I", str(RT / "runtime/ppu"), "/I", str(RT / "include"), "/I", str(ROOT / "src"), "main.cpp", str(ROOT / "src/gt5p_pit.cpp"), "/Fe:t.exe"], cwd=d, capture_output=True, text=True)
        if r.returncode: print(r.stdout[-3000:] + r.stderr[-3000:]); sys.exit(1)
        for args, env in (([], "1"), (["off"], "0")):
            r = subprocess.run([str(d / "t.exe"), *args], capture_output=True, text=True, env={**os.environ, "GT5P_PIT_GO": env})
            print(name, f"GT5P_PIT_GO={env}", r.stdout.strip() or f"ended with {r.returncode:#x}"); bad |= r.stdout.strip() != "ok"
print("pit_stop:", "FAILED" if bad else "ok"); sys.exit(bad)
