"""free_look.py: offline check of the look-around camera's turning (src/gt5p_free_look.cpp).

Builds the part between the [free-look-math] marks on its own and checks: the chase view keeps its distance
and height and still looks at the car; other views turn in place; the stick's directions; the way back ends at
exactly 0 (the game's own numbers); bad numbers are refused. Needs clang-cl."""
import shutil, subprocess, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
MAIN = r'''
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
@@
static int bad; static void ck(bool ok, const char* what) { if (!ok) { printf("FAIL %s\n", what); bad++; } }
static bool nr(double a, double b, double e = 1e-3) { return fabs(a - b) < e; }
int main()
{
    /* a chase eye 6 m behind (+z) and 2 m above a car, pitched down a little */
    const float car[3] = {100.f, 5.f, -40.f};
    const double p = 0.2, c = cos(p), s = sin(p);
    const float in[16] = {1,0,0,0, 0,(float)c,(float)-s,0, 0,(float)s,(float)c,0, 100.f, 7.f, -34.f, 1.f};
    float out[16];
    for (int d = -360; d <= 360; d += 15) {
        const double y = d * kPi / 180.0;
        ck(turn_about(in, car, y, out), "chase accepted");
        const double dx = out[12] - car[0], dz = out[14] - car[2];
        ck(nr(hypot(dx, dz), 6.0) && nr(out[13], 7.0), "chase keeps distance and height");
        ck(nr(out[9], in[9]) && nr(out[8] * 6.0, c * dx) && nr(out[10] * 6.0, c * dz), "chase still looks at the car");
        ck(turn_head(in, y, out) && !memcmp(out + 12, in + 12, 16) && !memcmp(out + 4, in + 4, 16), "head turns in place");
        for (float* m : {out}) for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++)
            ck(nr(m[4*a]*m[4*b] + m[4*a+1]*m[4*b+1] + m[4*a+2]*m[4*b+2], a == b ? 1.0 : 0.0), "head matrix is a rotation");
    }
    ck(turn_head(in, stick_turn(1, 1.0, 0.0, 0.0), out), "right");
    ck(-out[8] > 0.9f, "stick right looks right");        /* the view direction is -back */
    ck(nr(stick_turn(1, 0.0, -1.0, 0.0), 0.0), "forward is ahead");
    ck(nr(fabs(stick_turn(1, 0.0, 1.0, 0.0)), kPi), "pulled back is behind");
    ck(nr(stick_turn(2, 1.0, 1.0, 0.0), -kPi / 2) && stick_turn(2, 0.0, 1.0, 0.0) == 0.0, "mode 2 is left and right only");
    ck(stick_turn(1, 0.1, 0.1, 1.0) == 0.0 && stick_turn(2, 0.1, 0.0, 1.0) == 0.0, "dead zone");
    for (int t = -170; t < 170; t += 10) {                 /* going round behind takes the short way */
        const double now = stick_turn(1, sin(t * kPi / 180), -cos(t * kPi / 180), -t * kPi / 180);
        ck(fabs(wrap_angle(now + t * kPi / 180)) < 1e-6 && fabs(now + t * kPi / 180) < kPi, "short way");
    }
    double y = 3.0; int n = 0; while (y != 0.0 && n < 1000) { y = follow(y, 0.0, 1.0 / 60); n++; }
    ck(y == 0.0 && n < 90, "back to exactly 0 within 1.5 s");
    double a = 1.0, b = 1.0; for (int i = 0; i < 6; i++) a = follow(a, 2.0, 1.0 / 30); for (int i = 0; i < 24; i++) b = follow(b, 2.0, 1.0 / 120);
    ck(nr(a, b, 1e-9), "same at every frame rate");
    float x[16]; memcpy(x, in, sizeof x); x[3 * 4] = NAN;
    ck(!turn_about(x, car, 1.0, out) && !turn_head(x, 1.0, out), "bad numbers refused");
    memcpy(x, in, sizeof x); x[14] += 100.f; ck(!turn_about(x, car, 1.0, out), "an eye far from the car is left alone");
    /* the driver's seat */
    const Seat seat{0.05, 0.10, 0.20, 0.1};
    ck(sit(in, seat, 0.0, out), "seat accepted");
    ck(nr(out[12] - in[12], 0.05) && nr(out[13] - in[13], 0.10 * c - 0.20 * s) && nr(out[14] - in[14], 0.10 * -s - 0.20 * c), "seat moves right, up and forward");
    ck(nr(-out[9], sin(0.1 - p)) && !memcmp(out, in, 12), "positive tilt looks up, no roll");
    for (int d = -180; d <= 180; d += 15) {
        ck(sit(in, seat, d * kPi / 180.0, out), "seat with a turned head");
        for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++)
            ck(nr(out[4*a]*out[4*b] + out[4*a+1]*out[4*b+1] + out[4*a+2]*out[4*b+2], a == b ? 1.0 : 0.0), "seat matrix is a rotation");
        ck(nr(out[12] - in[12], 0.05), "the seat does not move with the head");
    }
    ck(!Seat{}.any() && sit(in, Seat{}, 0.0, out) && !memcmp(out, in, 64), "nothing moved is the game's own");
    memcpy(x, in, sizeof x); x[13] = NAN; ck(!sit(x, seat, 0.0, out), "bad numbers refused (seat)");
    printf(bad ? "%d failed\n" : "free look: all checks passed\n", bad); return bad != 0;
}
'''
src = (ROOT / "src/gt5p_free_look.cpp").read_text(encoding="utf-8")
math = src.split("/* [free-look-math] */")[1].split("/* [/free-look-math] */")[0]
cc = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
with tempfile.TemporaryDirectory() as d:
    (Path(d) / "t.cpp").write_text(MAIN.replace("@@", math), encoding="utf-8")
    r = subprocess.run([cc, "/nologo", "/std:c++17", "/O2", "/EHsc", "t.cpp"], cwd=d, capture_output=True, text=True)
    if r.returncode: sys.exit(r.stdout + r.stderr)
    sys.exit(subprocess.run([str(Path(d) / "t.exe")]).returncode)
