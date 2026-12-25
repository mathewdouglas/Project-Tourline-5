r"""Test the live comparison of a setting inside one race (src/gt5p_ab_live.h, gt5p_ab.cpp) without the game.

    .venv\Scripts\python scripts\test\ab_live.py [frames.csv ...]

A made-up race whose cost moves by 40%, with noise, stutters and work carried over into the next picture. With
frame logs of gt5boot -FrameTest it also uses their real frame times, adding a known effect to them.
"""
import csv
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include "gt5p_ab_live.h"
static int bad;
#define CHECK(c, ...) do { bool ok_ = (c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); puts(""); if (!ok_) bad++; } while (0)
/* eff: what "on" does to a picture's time; half of it only reaches the picture after */
static ab_live race(const std::vector<double>& ft, double eff, int len, unsigned seed) {
    ab_live a; a.init(len, 3, seed); double t = 1000, c = 0; int s = a.picture(t, c), last = s;
    for (double x : ft) { x *= 1 + eff * (s + last) / 2.0; last = s; t += x; c += x * 3 + 5; s = a.picture(t, c); }
    return a;
}
static std::vector<double> made(unsigned seed, int n, bool stutter) {
    std::mt19937 g(seed); std::normal_distribution<double> z(0, 1); std::vector<double> v; double slow = 0;
    for (int i = 0; i < n; i++) {
        slow = slow * 0.995 + z(g) * 0.02; double x = 14 * (1 + 0.2 * sin(i / 90.0) + slow * 0.3 + 0.05 * z(g));
        if (stutter && g() % 400 == 0) x += 120;
        v.push_back(x < 5 ? 5 : x);
    }
    return v;
}
static void many(const char* what, const std::vector<std::vector<double>>& r, double eff) {
    double sum = 0, rng = 0; int in = 0, n = 0; const double want = 100 * (1 / (1 + eff) - 1);
    for (auto& f : r) for (unsigned k = 0; k < 40; k++) { ab_live a = race(f, eff, 8, 7919 * k + 3); n++; sum += a.fps(); rng += 100 * a.time.range(); in += fabs(a.fps() - want) <= 100 * a.time.range(); }
    CHECK(fabs(sum / n - want) < 0.35 && in > n * 0.88, "%s: effect %+.2f%%, found %+.2f%% on average, range +-%.2f, true value inside in %d of %d", what, want, sum / n, rng / n, in, n);
}
int main(int ac, char** av) {
    std::vector<std::vector<double>> a, b, real;
    for (unsigned s = 1; s <= 25; s++) { a.push_back(made(s, 7000, false)); b.push_back(made(s + 100, 7000, true)); }
    many("made-up race, nothing switched", a, 0); many("made-up race, 2% slower", a, 0.02); many("made-up race, 3% faster", a, -0.03);
    many("with stutters, nothing switched", b, 0); many("with stutters, 2% slower", b, 0.02);
    ab_live c = race(b[0], 0, 8, 5); CHECK(c.hitch[0] + c.hitch[1] > 5, "stutters are left out (%d, %d)", c.hitch[0], c.hitch[1]);
    { ab_live x; x.init(8, 3, 9); int s = x.picture(0, 0), run = 0, ch = 0, wrong = 0, on = 0; double t = 0;
      for (int i = 1; i <= 8000; i++) { int o = s; t += 10; s = x.picture(t, t); run++; on += o; if (s != o) { ch++; if (run % 8) wrong++; run = 0; } }
      CHECK(!wrong && ch > 450 && ch < 1000 && on == 4000 && x.time.n == 500, "blocks of 8 pictures, each state as often (%d changes, %d on, %d pairs)", ch, on, x.time.n); 
      const int n = x.time.n; x.restart(); s = x.picture(1e6, 0); CHECK(x.time.n == n, "a new race goes on with the totals"); }
    { ab_live x; x.init(1, 3, 9); CHECK(x.len == 5, "too short a block is made longer"); }
    for (int i = 1; i < ac; i++) { std::vector<double> v; FILE* f = fopen(av[i], "r"); double d; while (f && fscanf(f, "%lf", &d) == 1) v.push_back(d); if (f) fclose(f); if (v.size() > 300) real.push_back(v); }
    if (!real.empty()) { many("real frame times, nothing switched", real, 0); many("real frame times, 2% slower", real, 0.02); }
    return bad;
}
"""


def main() -> int:
    clang = os.environ.get("CLANGXX") or r"C:\Program Files\LLVM\bin\clang++.exe"
    with tempfile.TemporaryDirectory() as td:
        src, exe, files = Path(td) / "t.cpp", Path(td) / "t.exe", []
        src.write_text(HARNESS)
        subprocess.run([clang, "-std=c++17", "-O2", "-Wall", "-Wno-deprecated-declarations", "-I", str(ROOT / "src"), str(src), "-o", str(exe)], check=True)
        for i, p in enumerate(sys.argv[1:]):
            r = [x for x in csv.DictReader(open(p, errors="replace")) if x["present_ret_qpc_ms"] and x["draws"] and x["clock_ms"]]
            d = [float(b["present_ret_qpc_ms"]) - float(a["present_ret_qpc_ms"]) for a, b in zip(r, r[1:])
                 if float(b["clock_ms"]) > float(a["clock_ms"]) > 0 and int(b["draws"]) > 300]
            files.append(Path(td) / f"{i}.txt"); files[-1].write_text("\n".join(f"{x:.4f}" for x in d if 0 < x < 2000))
        bad = subprocess.run([str(exe), *map(str, files)]).returncode
    print("ab_live:", "FAIL" if bad else "PASS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
