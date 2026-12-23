"""What the DualSense plays, checked on made-up cars (libs/input/ds_feel.h) and the packets that carry it.

    python scripts/test/ds_feel.py [--runtime DIR] [--trace car.csv --wav out.wav] [--demo out.wav]

--trace renders a drive recorded with GT5P_CAR_TRACE and says how much of it is felt.
"""
import argparse, os, pathlib, shutil, struct, subprocess, sys, tempfile, wave

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include "libs/input/pad_haptics.c"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static float L, R, P;           /* energy left, right; peak */
static float hzL;               /* zero crossings of the left side, as a pitch */
static PadCar car(float speed) {
    PadCar c; memset(&c, 0, sizeof c);
    c.speed = speed; c.gear = 3; c.rpm = 4000; c.redline = 7000; c.wheels = c.corners = c.has_vel = 1; c.vel[2] = speed;
    for (int i = 0; i < 4; i++) { c.road[i] = c.rim[i] = speed; c.load[i] = 3300; c.grip[i] = 1; c.spring[i] = 0.03f; }
    return c;
}
static double T;
static void play(Feel* h, PadCar c, float secs) {   /* 60 updates and 93.75 blocks a second, as in a race */
    double u = T; int n = 0, cross = 0; float was = 0;
    L = R = P = 0;
    for (double end = T + secs; T < end; T += FEEL_FRAMES / (double)FEEL_RATE) {
        while (u <= T) { c.t = u; feel_feed(h, &c); u += 1 / 60.0; }
        float o[2 * FEEL_FRAMES]; const float p = feel_render(h, 1, o);
        P = fmaxf(P, p);
        for (int i = 0; i < FEEL_FRAMES; i++) { L += o[2*i] * o[2*i]; R += o[2*i+1] * o[2*i+1]; n++;
            if (o[2*i] != 0) { if (was < 0 && o[2*i] > 0) cross++; was = o[2*i]; } }
    }
    L = sqrtf(L / n); R = sqrtf(R / n); hzL = cross / secs;
}
static int effect(const unsigned char* p) { return p[0]; }
int main(int argc, char** argv) {
    if (argc > 3 && !strcmp(argv[1], "trace")) {
        /* t,player,speed,throttle,brake,rpm,redline,gear,light,velx3,then per wheel road,rim,load,spring,angle,grip,kerb */
        FILE* f = fopen(argv[2], "r"); FILE* w = fopen(argv[3], "wb"); char line[2048];
        if (!f || !w) return 2;
        Feel h; feel_reset(&h); double at = -1; long blocks = 0, felt = 0, strong = 0;
        while (fgets(line, sizeof line, f)) {
            float v[39]; int n = 0; char* p = line; double t = strtod(p, &p);
            if (*p != ',') continue;
            while (*p == ',' && n < 39) v[n++] = strtof(p + 1, &p);
            if (n < 39) continue;
            PadCar c; memset(&c, 0, sizeof c); c.t = t; c.speed = v[1]; c.throttle = v[2]; c.brake = v[3]; c.rpm = v[4]; c.redline = v[5];
            c.gear = (int)v[6]; c.shift_light = (int)v[7]; c.has_vel = c.wheels = c.corners = 1; memcpy(c.vel, v + 8, 12);
            for (int i = 0; i < 4; i++) { const float* q = v + 11 + 7 * i; c.road[i]=q[0]; c.rim[i]=q[1]; c.load[i]=q[2]; c.spring[i]=q[3]; c.angle[i]=q[4]; c.grip[i]=q[5]; c.kerb[i]=(int)q[6]; }
            if (at < 0 || t - at > 1) at = t;
            feel_feed(&h, &c);
            for (; at < t; at += FEEL_FRAMES / (double)FEEL_RATE) { float o[2*FEEL_FRAMES]; const float p2 = feel_render(&h, 0.85f, o); fwrite(o, sizeof o, 1, w); blocks++; felt += p2 > 0.03f; strong += p2 > 0.5f; }
        }
        fclose(w); printf("%.1f s: felt %.1f %% of the time, strong %.1f %%\n", blocks * 32 / 3000.0, 100.0 * felt / (blocks + !blocks), 100.0 * strong / (blocks + !blocks));
        return 0;
    }
    if (argc > 2 && !strcmp(argv[1], "demo")) {
        FILE* w = fopen(argv[2], "wb"); Feel h; feel_reset(&h); PadCar c; float o[2 * FEEL_FRAMES];
        for (double t = 0; feel_demo(t, &c); t += FEEL_FRAMES / (double)FEEL_RATE) { c.t = t + 1; feel_feed(&h, &c); feel_render(&h, 0.85f, o); fwrite(o, sizeof o, 1, w); }
        fclose(w); return 0;
    }
    Feel h; PadCar c;
    /* Rolling quietly is silent, at any speed; the engine only on the grid. */
    feel_reset(&h); play(&h, car(50), 1); CHECK(P == 0);
    feel_reset(&h); c = car(0); c.rpm = 900; play(&h, c, 1); const float idle = P; CHECK(idle > 0.01f && idle < 0.12f);
    feel_reset(&h); c = car(0); c.rpm = 6500; c.throttle = 1; play(&h, c, 1); CHECK(P > 2 * idle && P < 0.45f);
    /* A kerb under one wheel: on its side, high at the front, low at the rear. */
    feel_reset(&h); c = car(40); c.spring[0] = 0.8f; play(&h, c, 1); CHECK(L > 0.1f && R == 0 && hzL > 85 && hzL < 105);
    feel_reset(&h); c = car(40); c.spring[2] = 0.8f; play(&h, c, 1); CHECK(L > 0.1f && R == 0 && hzL > 42 && hzL < 54);
    feel_reset(&h); c = car(40); c.spring[1] = 0.8f; play(&h, c, 1); CHECK(R > 0.1f && L == 0);
    /* Grip: nothing below 0.8 of it, little at the limit, a lot past it; a tyre in the air says nothing. */
    feel_reset(&h); c = car(40); c.angle[0] = c.angle[1] = 3.4f; play(&h, c, 1); CHECK(P < 0.01f);
    feel_reset(&h); c.angle[0] = c.angle[1] = 4.4f; play(&h, c, 1); const float edge = L; CHECK(edge > 0.01f);
    feel_reset(&h); c.angle[0] = c.angle[1] = 11; play(&h, c, 1); CHECK(L > 2.5f * edge);
    c.load[0] = 0; feel_reset(&h); play(&h, c, 1); CHECK(L == 0 && R > 0.1f);
    /* Grass on the right only. */
    feel_reset(&h); c = car(30); c.grip[1] = c.grip[3] = 0.4f; play(&h, c, 1); CHECK(R > 0.05f && L == 0);
    /* One knock for a gear, and it ends. */
    feel_reset(&h); c = car(40); play(&h, c, 0.2f); c.gear = 4; c.throttle = 1; play(&h, c, 0.1f); CHECK(P > 0.3f); play(&h, c, 0.4f); play(&h, c, 0.3f); CHECK(P == 0);
    /* A hit is a thud, loudest of all; the limiter stutters; everything at once stays within range. */
    feel_reset(&h); c = car(40); play(&h, c, 0.2f); c.vel[2] = 33; play(&h, c, 0.1f); CHECK(P > 0.6f);
    feel_reset(&h); c = car(60); c.shift_light = 1; c.throttle = 1; play(&h, c, 0.2f); CHECK(P == 0); play(&h, c, 1); CHECK(P > 0.15f && P < 0.4f);
    feel_reset(&h); c = car(60); for (int i = 0; i < 4; i++) { c.spring[i] = 9; c.angle[i] = 80; c.grip[i] = 0.2f; } c.shift_light = 1; c.throttle = 1; play(&h, c, 0.5f); c.vel[0] = 30; c.gear = 1; play(&h, c, 1); CHECK(P <= 1.0f);
    /* A jump lands. */
    feel_reset(&h); c = car(40); play(&h, c, 0.1f); for (int i = 0; i < 4; i++) c.load[i] = 0; play(&h, c, 0.5f); CHECK(P == 0); c = car(40); play(&h, c, 0.1f); CHECK(P > 0.4f);
    /* Without the wheels' own numbers: slip by side. Rubbish in: silence, not noise. */
    feel_reset(&h); c = car(40); c.corners = 0; c.brake = 1; c.rim[0] = 20; play(&h, c, 1); CHECK(L > 0.1f && R == 0);
    feel_reset(&h); c = car(40); c.spring[0] = c.angle[1] = c.load[2] = c.vel[0] = c.rpm = NAN; play(&h, c, 0.3f); CHECK(P <= 1.0f && P == P); play(&h, car(40), 1); play(&h, car(40), 1); CHECK(P == 0);
    /* A pause fades out in a tenth of a second or so. */
    feel_reset(&h); c = car(40); c.spring[0] = 1; play(&h, c, 0.5f); feel_rest(&h); float o[2*FEEL_FRAMES], p = 1; for (int i = 0; i < 40; i++) p = feel_render(&h, 1, o); CHECK(p == 0);

    /* The triggers. */
    FeelTriggers t; unsigned char l[11], r[11]; memset(&t, 0, sizeof t); c = car(40);
#define STEP(secs, l2, r2) for (double e = T + secs; T < e; T += 1 / 60.0) { c.t = T; feel_triggers(&t, &c, l2, r2, 3, l, r); }
    c.throttle = 1; STEP(0.5, 0, 1); CHECK(effect(l) == FEEL_RESIST && effect(r) == FEEL_RESIST);
    CHECK(l[1] == 0xFE && l[2] == 3);                                       /* the first tenth is free */
    for (int i = 2; i < 10; i++) { const unsigned f = l[3] | l[4] << 8 | l[5] << 16 | (unsigned)l[6] << 24; CHECK((f >> 3*i & 7) >= (f >> 3*(i-1) & 7)); }
    c.rim[2] = 80; STEP(0.1, 0, 1); CHECK(effect(r) == FEEL_SHAKE && r[9] == 44);
    c.rim[2] = 47; STEP(0.5, 0, 1); CHECK(effect(r) == FEEL_SHAKE && r[9] == 28); c.rim[2] = 40; STEP(0.3, 0, 1); CHECK(effect(r) == FEEL_RESIST);
    c.gear = 4; STEP(0.03, 0, 1); CHECK(effect(r) == FEEL_SHAKE && r[9] == 14); STEP(0.1, 0, 1); CHECK(effect(r) == FEEL_RESIST);
    c.throttle = 0; c.brake = 1; for (int i = 0; i < 4; i++) c.rim[i] = 34.5f; STEP(0.5, 1, 0); CHECK(effect(l) == FEEL_SHAKE && l[9] == 22);
    c.rim[0] = 0; STEP(0.2, 1, 0); CHECK(effect(l) == FEEL_SHAKE && l[9] == 11);
    CHECK(!feel_is_paddle(&t));
    /* Pedals on Cross and Square: the triggers change gears, and click. */
    memset(&t, 0, sizeof t); c = car(40); for (int i = 0; i < 6; i++) { STEP(0.1, 0, 1); STEP(0.1, 0, 0); } CHECK(feel_is_paddle(&t) && effect(l) == FEEL_CLICK && effect(r) == FEEL_CLICK);

    /* The lights climb with the engine. */
    unsigned char rgb[3], dots; int was = -1; c = car(40);
    for (c.rpm = 1000; c.rpm < 7000; c.rpm += 100) { CHECK(feel_lights(&c, rgb, &dots)); int n = 0; for (int i = 0; i < 5; i++) n += dots >> i & 1; CHECK(n >= was); was = n; } CHECK(was == 5);
    c.redline = 0; CHECK(!feel_lights(&c, rgb, &dots));

    /* Who drives: a pedal down with the controller used; not a replay. */
    FeelDriver d; memset(&d, 0, sizeof d); c.throttle = 1; int on = 0;
    for (int i = 0; i < 300; i++) on |= feel_driver(&d, 1/60.f, &c, 0); CHECK(!on);
    for (int i = 0; i < 30; i++) on = feel_driver(&d, 1/60.f, &c, 1); CHECK(on);
    c.throttle = 0; for (int i = 0; i < 300; i++) on = feel_driver(&d, 1/60.f, &c, 0); CHECK(on);
    c.throttle = 1; for (int i = 0; i < 70; i++) on = feel_driver(&d, 1/60.f, &c, 0); CHECK(!on);

    /* Two plain motors: still when rolling, front on the quick one, rear on the slow one, a hit on the slow one that ends. */
    float lo, hi, ml = 0; feel_reset(&h); c = car(40);
#define MOTORS(secs) for (double e = T + secs; T < e; T += 1 / 60.0) { c.t = T; feel_motors(&h, &c, &lo, &hi); ml = fmaxf(ml, lo); }
    MOTORS(0.5); CHECK(lo == 0 && hi == 0);
    c.angle[0] = c.angle[1] = 11; MOTORS(0.3); CHECK(hi > 0.4f && lo == 0);
    c = car(40); c.spring[3] = 0.8f; MOTORS(0.3); CHECK(lo > 0.4f && hi == 0);
    c = car(40); MOTORS(0.3); ml = 0; c.vel[2] = 33; MOTORS(0.1); CHECK(ml > 0.7f); MOTORS(1.5); CHECK(lo == 0 && hi == 0);

    /* The Bluetooth report: its checksum, and samples where they belong. */
    float pcm[64]; for (int i = 0; i < 64; i++) pcm[i] = i & 1 ? -1.f : 1.f;
    uint8_t rep[142]; CHECK(bt_report(7, pcm, rep) == 142 && rep[0] == 0x32 && rep[10] == 7 && rep[13] == 127 && rep[14] == 0x81);
    CHECK(bt_crc(0, (const uint8_t*)"123456789", 9) == 0xCBF43926u);
    CHECK(is_bluetooth("\\\\?\\HID#{00001124-0000-1000-8000-00805F9B34FB}_VID&0002054c_PID&0ce6#9") && !is_bluetooth("\\\\?\\hid#vid_054c&pid_0ce6&mi_03#8"));
    printf(bad ? "%d check(s) failed\n" : "PASS: voices, sides, pitches, triggers, lights, who drives, two motors, Bluetooth report\n", bad);
    return bad != 0;
}
"""


def to_wav(raw, out):
    d = pathlib.Path(raw).read_bytes()
    v = struct.unpack("<%df" % (len(d) // 4), d)
    with wave.open(str(out), "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(3000)
        w.writeframes(struct.pack("<%dh" % len(v), *(int(x * 32767) for x in v)))


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--runtime", default=os.environ.get("PS3RECOMP_DIR") or str(REPO / "scratch/runtime"))
    a.add_argument("--trace"); a.add_argument("--wav"); a.add_argument("--demo")
    o = a.parse_args()
    cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
    with tempfile.TemporaryDirectory() as d:
        src, exe = pathlib.Path(d, "t.c"), pathlib.Path(d, "t.exe")
        src.write_text(HARNESS)
        subprocess.run([cc, "-O1", "-Wall", "-Wno-unused-function", "-Wno-missing-braces", "-I" + o.runtime, "-o", str(exe), str(src),
                        "-lole32", "-luser32"], check=True)
        if o.trace or o.demo:
            raw = pathlib.Path(d, "out.f32")
            subprocess.run([str(exe)] + (["trace", o.trace] if o.trace else ["demo"]) + [str(raw)], check=True)
            if o.wav or o.demo:
                to_wav(raw, o.wav or o.demo)
            return 0
        return subprocess.run([str(exe)]).returncode


if __name__ == "__main__":
    sys.exit(main())
