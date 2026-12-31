"""The video in the F8 report (src/gt5p_clip.cpp): made-up pictures through the graphics card's encoder and the one in
software, read back with Windows' own reader. No game. Needs a PC with Media Foundation.

    python scripts/test/report_clip.py"""
import os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
VC = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    d = Path(tmp); bat = d / 'b.cmd'
    bat.write_text(f'@call "{VC}" >nul\n@"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /std:c++20 /EHsc /D_CRT_SECURE_NO_WARNINGS /I"{ROOT}\\src" '
                   f'/Fo"{d}\\\\" /Fe"{d}\\t.exe" "{ROOT}\\scripts\\test\\report_clip.cpp"\n')
    b = subprocess.run(['cmd', '/c', str(bat)], capture_output=True, text=True)
    if b.returncode: sys.exit(b.stdout[-3000:] + b.stderr[-3000:])
    def run(a):
        name, mode, n, h = a
        r = subprocess.run([str(d / 't.exe'), str(d / (name + '.mp4')), str(n), str(h)], capture_output=True, text=True, timeout=60,
                           env=dict(os.environ, GT5P_REPORT_VIDEO=str(mode)))
        return name, mode, n, r.returncode, r.stdout, r.stderr
    bad = 0
    for name, mode, n, rc, out, err in ThreadPoolExecutor(2).map(run, (('card', 1, 840, 720), ('software', 2, 840, 720), ('card_wide', 1, 240, 536), ('off', 0, 60, 720))):
        v = dict(l.split(' ', 1) for l in out.splitlines() if ' ' in l)
        if mode == 0: ok = rc == 2 and v.get('bytes') == '0'
        elif rc: ok = False
        else:
            fps = 60 if mode == 1 else 30; s = float(v['seconds']); f = int(v['frames']); full = n > 600
            ok = (9.9 <= s <= 11.6 if full else s >= n / 60 + 0.3) and abs(f - (s - 0.5) * fps) <= 6 and 480 <= float(v['gap_ms']) <= 560
            ok &= int(v['bytes']) < 14_000_000 and 80 <= int(v['low']) and int(v['high']) <= 160
            if mode == 1: ok &= int(v['swings']) > f * 0.95      # each picture is there: a flicker shows
        bad += not ok
        print(('passed ' if ok else 'FAILED ') + name + ': ' + ', '.join(f'{k} {x}' for k, x in v.items()) + ('' if ok else f' rc {rc} {err[-500:]}'))
    sys.exit(bool(bad))
