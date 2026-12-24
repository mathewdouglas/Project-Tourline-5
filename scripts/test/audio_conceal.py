"""Gaps in the sound are faded over (libs/audio/audio_conceal.h): sound without gaps stays bit for bit the same.

    python scripts/test/audio_conceal.py [--runtime DIR]
"""
import argparse, os, pathlib, shutil, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <stdio.h>
#include "libs/audio/audio_conceal.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
#define B 60
static float in[B * AC_N * 8], out[B * AC_N * 8]; static AudioConceal a;
static float step(const float* s, int from, int to, int ch) {      /* the largest jump between two frames */
    float m = 0; for (int f = from * (int)AC_N + 1; f < to * (int)AC_N; f++) for (int k = 0; k < ch; k++) m = fmaxf(m, fabsf(s[f * ch + k] - s[(f - 1) * ch + k])); return m; }
static void run(int ch, int g0, int g1) {                          /* tones; blocks g0 to g1 - 1 are missing */
    memset(&a, 0, sizeof a);
    for (int f = 0; f < B * (int)AC_N; f++) for (int k = 0; k < ch; k++)
        in[f * ch + k] = f / (int)AC_N >= g0 && f / (int)AC_N < g1 ? 0.0f : 0.5f * cosf(6.2831853f * (220.0f + 55 * k) * f / 48000.0f);
    memcpy(out, in, sizeof in);
    for (int b = 0; b < B; b++) audio_conceal(&a, out + b * AC_N * ch, ch);
}
int main(void) {
    const int chs[3] = { 2, 6, 8 };
    for (int c = 0; c < 3; c++) {
        const int ch = chs[c]; float tone, cut, now;
        run(ch, B, B); CHECK(!memcmp(in, out, B * AC_N * ch * sizeof(float))); CHECK(a.gaps == 0); tone = step(in, 0, B, ch);
        for (int len = 1; len < 30; len++) {
            run(ch, 20, 20 + len); cut = step(in, 0, B, ch); now = step(out, 0, B, ch);
            CHECK(a.gaps == 1); CHECK(cut > 0.2f); CHECK(now < 1.6f * tone + 0.005f);
            CHECK(!memcmp(in, out, 20 * AC_N * ch * sizeof(float)));                                     /* before it: untouched */
            CHECK(!memcmp(in + ((20 + len) * AC_N + AC_JOIN) * ch, out + ((20 + len) * AC_N + AC_JOIN) * ch, ((B - 20 - len) * AC_N - AC_JOIN) * ch * sizeof(float)));
            for (int f = 24 * AC_N; f < (20 + len) * (int)AC_N; f++) CHECK(out[f * ch] == 0.0f);         /* a long one ends in silence */
            if (c == 0 && (len == 1 || len == 10)) printf("gap of %2d blocks: largest jump %.3f, was %.3f, the tone's own %.3f\n", len, now, cut, tone);
        }
    }
    /* silence before the first sound stays silent; a sound that begins softly is untouched */
    memset(&a, 0, sizeof a); memset(out, 0, sizeof out); audio_conceal(&a, out, 2); for (unsigned i = 0; i < AC_N * 2; i++) CHECK(out[i] == 0.0f); CHECK(a.gaps == 0);
    run(2, 10, 30); { float s[AC_N * 2], t[AC_N * 2]; memset(s, 0, sizeof s); for (int i = 0; i < 6; i++) { memset(s, 0, sizeof s); audio_conceal(&a, s, 2); }
        for (unsigned i = 0; i < AC_N * 2; i++) s[i] = 0.3f * sinf(0.02f * (float)(i / 2)); memcpy(t, s, sizeof s); audio_conceal(&a, s, 2); CHECK(!memcmp(s, t, sizeof s)); }
    /* another number of channels: nothing old is played */
    run(2, B, B); memset(out, 0, AC_N * 6 * sizeof(float)); audio_conceal(&a, out, 6); for (unsigned i = 0; i < AC_N * 6; i++) CHECK(out[i] == 0.0f);
    printf(bad ? "FAILED: %d\n" : "PASS\n", bad);
    return bad != 0;
}
"""

ap = argparse.ArgumentParser()
ap.add_argument('--runtime', default=os.environ.get('PS3RECOMP_DIR') or str(REPO / 'scratch' / 'runtime'))
a = ap.parse_args()
cl = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
with tempfile.TemporaryDirectory() as d:
    src, exe = pathlib.Path(d, 't.c'), pathlib.Path(d, 't.exe')
    src.write_text(HARNESS)
    subprocess.run([cl, '-O1', '-Wall', '-Wno-unused-function', '-I', a.runtime, str(src), '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
