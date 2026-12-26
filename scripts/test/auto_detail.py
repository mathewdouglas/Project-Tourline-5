"""Drive src/gt5p_autodetail.cpp with made-up races and check that it settles.

    python scripts/test/auto_detail.py [-v]

Each case gives the frame rate the PC could reach at every step, over time.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <cstdio>
#include <cstdlib>
#include "gt5p_lod.h"
#include "gt5p_reflect.h"
#include "gt5p_autodetail.h"
double g_test_now = 1000.0;
static int in_race = 1, faces = 6; static Gt5pLodConfig caps;
void gt5p_lod_set_caps(const Gt5pLodConfig& c) { caps = c; }
void gt5p_reflect_cap_faces(int f) { faces = f; }
extern "C" int gt5p_flip_interval(void) { return 1; }
extern "C" int gt5p_patches_in_race(void) { return in_race; }
static int interval = 1;
extern "C" int gt5p_game_frame_interval(void) { return interval; }
extern "C" int gt5p_timing_asked(void) { return 0; }
static double monitor_cap = 0;
extern "C" double rsx_d3d12_monitor_cap(void) { return monitor_cap; }
struct Result { double share; int step, changes, deepest; };
/* fps(step, t): what the PC could reach; the display holds it to 59.94. */
template <class F> static Result race(double secs, F fps) {
    const double t0 = g_test_now; int n = 0, last = gt5p_autodetail_step(); Result r = {};
    double tail = 0; int tailn = 0;
    while (g_test_now - t0 < secs) {
        double f = fps(gt5p_autodetail_step(), g_test_now - t0); if (f > 59.94) f = 59.94;
        g_test_now += 1.0 / f; n++;
        if (g_test_now - t0 > secs / 2) { tail += 1.0 / f; tailn++; }
        gt5p_autodetail_frame();
        const int s = gt5p_autodetail_step();
        if (s != last) { r.changes++; last = s; }
        if (s > r.deepest) r.deepest = s;
    }
    r.share = tailn / tail / 59.94; r.step = last; return r;
}
static void leave() { in_race = 0; for (int i = 0; i < 60; i++) { g_test_now += 1 / 59.94; gt5p_autodetail_frame(); } in_race = 1; }
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static void show(const char* n, Result r) { printf("%-34s second half %.1f%%, step %d, %d changes, deepest %d\n", n, r.share * 100, r.step, r.changes, r.deepest); }
/* h.exe SETTINGS_PATH FPS: one race of one session. */
static int session(const char* path, double fps) {
    _putenv_s("GT5P_AUTO_DETAIL", "1"); gt5p_autodetail_init(path);
    leave(); gt5p_autodetail_frame(); gt5p_autodetail_frame();
    const int first = gt5p_autodetail_step();
    Result r = race(60, [fps](int s, double) { return fps + 6.0 * s; });
    leave(); printf("first %d last %d share %.3f\n", first, r.step, r.share); return 0;
}
int main(int argc, char** argv) {
    if (argc > 2) return session(argv[1], atof(argv[2]));
    _putenv_s("GT5P_AUTO_DETAIL_START", "0");
    _putenv_s("GT5P_AUTO_DETAIL", "1"); gt5p_autodetail_init(nullptr);
    Result r = race(120, [](int, double) { return 80.0; });
    show("fast PC", r); CHECK(r.changes == 0);
    r = race(300, [](int s, double) { return 44.0 + 6.0 * s; });
    show("slow PC", r); CHECK(r.share > 0.97 && r.deepest <= 5 && r.changes < 16);
    leave(); CHECK(gt5p_autodetail_step() == 0 && caps.car_detail == 100 && faces == 6);
    r = race(20, [](int s, double) { return 44.0 + 6.0 * s; });
    show("its next race starts lower", r); CHECK(r.share > 0.97);
    r = race(400, [](int s, double t) { return (t < 60 ? 44.0 : 80.0) + 6.0 * s; });
    show("the field spreads out", r); CHECK(r.step == 0);
    leave(); race(100, [](int, double) { return 90.0; }); leave();
    interval = 2; r = race(20, [](int, double) { return 29.97; }); interval = 1;
    show("the 30 fps page before a race", r); CHECK(r.changes == 0);
    r = race(20, [](int s, double) { return 50.0 + 5.0 * s; });
    show("a slow race right after it", r); CHECK(r.share > 0.97 && r.deepest >= 1);
    leave(); race(100, [](int, double) { return 90.0; }); leave();
    r = race(80, [](int, double) { return 45.0; });
    show("the GPU is the limit", r); CHECK(r.step == 0);
    leave(); race(100, [](int, double) { return 90.0; }); leave();
    monitor_cap = 50; r = race(200, [](int, double) { return 50.0; });
    show("a 50 Hz monitor", r); CHECK(r.changes == 0);
    r = race(200, [](int s, double) { double f = 40.0 + 4.0 * s; return f > 50 ? 50.0 : f; });
    show("a slow PC on it", r); CHECK(r.deepest >= 2 && r.deepest < 7 && r.share > 0.8);
    leave(); race(100, [](int, double) { return 50.0; }); leave(); monitor_cap = 0;
    r = race(80, [](int, double) { return 50.0; });
    show("50 fps on a 60 Hz monitor", r); CHECK(r.changes > 0); leave(); race(100, [](int, double) { return 90.0; }); leave();
    r = race(1, [](int, double) { return 45.0; }); g_test_now += 5;   /* a pause */
    gt5p_autodetail_enable(false); gt5p_autodetail_frame(); CHECK(gt5p_autodetail_step() == 0);
    puts(bad ? "FAILED" : "PASS"); return bad;
}
"""


def main():
    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-property", "installationPath"], text=True).strip()
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "h.cpp").write_text(HARNESS, encoding="utf-8")
        (td / "b.bat").write_text(
            f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul 2>nul\n@set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -DGT5P_AUTODETAIL_TEST -D_CRT_SECURE_NO_WARNINGS -I"{REPO / "src"}" '
            f'"{td / "h.cpp"}" "{REPO / "src/gt5p_autodetail.cpp"}" /Fo"{td}\\\\" /Fe:"{td / "h.exe"}"\n', encoding="utf-8")
        subprocess.run(["cmd", "/c", str(td / "b.bat")], check=True, stdout=subprocess.DEVNULL)
        r = subprocess.run([str(td / "h.exe")], capture_output=True, text=True)
        print(r.stdout, end="")
        if "-v" in sys.argv:
            print(r.stderr, end="")
        # The step a race settled at is where the next session starts.
        ini = td / "gt5p_settings.toml"
        kept = td / "gt5p_autodetail.txt"
        def session(fps):
            out = subprocess.run([str(td / "h.exe"), str(ini), str(fps)], capture_output=True, text=True, check=True).stdout
            print("session", out.strip())
            w = out.split()
            return int(w[1]), int(w[3]), float(w[5])
        kept.write_text("step 0\n")
        a = session(38.0)
        b = session(38.0)
        kept.write_text("step 5\n")
        c = [session(90.0)[0] for _ in range(8)]
        ok = a[0] == 0 and b[0] >= 3 and b[2] > 0.97 and c[-1] < 5 and c == sorted(c, reverse=True)
        kept.write_text("rubbish")
        session(90.0)
        print("sessions", "PASS" if ok else "FAILED")
        return r.returncode or not ok


if __name__ == "__main__":
    sys.exit(main())
