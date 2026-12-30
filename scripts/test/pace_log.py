"""The [pace] lines (src/gt5p_pacelog.h), offline: made-up races with known pictures. Even pictures give no long one; each kind of
long picture is counted and gets the right words; the three longest are kept in order; a change of the usual frame rate (vsync to
half, a heavier part of the track) is not taken for a row of long pictures for ever; a minute starts empty but keeps the race's clock.
Usage: python scripts/test/pace_log.py"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
MAIN = r"""
#include "gt5p_pacelog.h"
#include <string>
static int bad; static char t[1200];
static void check(bool ok, const char* what) { printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { bad++; printf("        %s\n", t); } }
static bool has(const char* s) { return strstr(t, s) != nullptr; }
static gt5p_pace::Picture pic(double ms) { gt5p_pace::Picture x; x.ms = ms; x.free = 0.4; x.own = 0.5; x.gpu = 8; return x; }
int main() {
    gt5p_pace q; auto add = [&](gt5p_pace& g, gt5p_pace::Picture x) { return g.add(x); };
    q.start(); add(q, pic(1000)); auto h = pic(1000); q.add(h); check(h.at > 1.99 && h.at < 2.01, "the picture is told its second of the race");
    gt5p_pace p; p.start();
    for (int i = 0; i < 3600; i++) add(p, pic(16.6 + (i & 1) * 0.2));
    check(p.report(t, sizeof t) && has("59.9 FPS") && has(" 0 long") && has("over 16.8 ms") && has("processor 60% (game 50%)") && has("0 to 60 s"), "an even minute: no long picture");
    auto a = pic(90); a.wait = 70; auto b = pic(60); b.gpu = 58; auto c = pic(70); c.free = 0.01; c.own = 0.95; auto d = pic(50); d.free = 0.02; d.own = 0.4;
    auto e = pic(45); e.mb = 100; auto f = pic(120);
    const char* want[] = { "waited for a shader", "graphics card was busy", "processor was full", "other programs", "many textures", "the game itself" };
    gt5p_pace::Picture all[] = { a, b, c, d, e, f }; bool words = true, longer = true;
    for (int k = 0; k < 6; k++) { for (int i = 0; i < 500; i++) add(p, pic(16.7)); longer &= add(p, all[k]); words &= strstr(gt5p_pace::cause(all[k]), want[k]) != nullptr; }
    check(p.report(t, sizeof t) && longer && has(" 6 long") && has("60 to 1"), "six long pictures are counted, and the race's clock goes on");
    const std::string s = t; const size_t x = s.find("120 ms at"), y = s.find("90 ms at"), z = s.find("70 ms at");
    check(x < y && y < z && z != std::string::npos && !has("60 ms at"), "the three longest, the longest first");
    check(words, "each cause has its words");
    int n = 0; for (int i = 0; i < 900; i++) n += add(p, pic(33.4)); int late = 0; for (int i = 0; i < 900; i++) late += add(p, pic(33.4));
    check(n > 0 && n < 400 && late == 0, "half the frame rate becomes the usual one");
    p.start(); check(!p.report(t, sizeof t), "nothing to say about no pictures");
    p.start(); for (int i = 0; i < 700; i++) add(p, pic(8.3)); check(!add(p, pic(20)) && p.report(t, sizeof t) && has(" 0 long"), "20 ms at 120 FPS is under 25 ms: not reported");
    puts(bad ? "FAIL" : "PASS"); return bad;
}
"""
with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    (d / "m.cpp").write_text(MAIN)
    vs = subprocess.run([os.path.expandvars(r"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"), "-latest", "-products", "*", "-property", "installationPath"], capture_output=True, text=True).stdout.strip()
    (d / "b.cmd").write_text(f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n@"{clang}" /nologo /O2 /EHsc -D_CRT_SECURE_NO_WARNINGS -Wall -Wno-c++98-compat -w "/I{ROOT / "src"}" m.cpp /Fe:t.exe\n')
    r = subprocess.run(["cmd", "/c", str(d / "b.cmd")], cwd=d, capture_output=True, text=True)
    if r.returncode:
        sys.exit("FAIL: does not build\n" + r.stdout + r.stderr)
    sys.exit(subprocess.run([str(d / "t.exe")]).returncode)
