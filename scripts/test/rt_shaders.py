"""Compiles every built-in ray tracing shader of the runtime offline.

    .venv/Scripts/python scripts/test/rt_shaders.py [--runtime DIR] [--dxc dxc.exe]

A shader that does not compile makes the renderer fall back to the
screen-space effects (or to none) with only a log line, so a build does not
show it. Takes the HLSL strings out of libs/video/rsx_rt_*.h and compiles each
one as the renderer does: DXC with strict HLSL 2018 for the 6.x profiles, FXC for 5.0.
Exit 1 on any failure, and if a shader is found that this test has no profile for.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KITS = Path(r'C:\Program Files (x86)\Windows Kits\10\bin')
# (entry, profile) per shader; the composite is one string with two entry points.
PROFILES = {
    'k_dxr_trace_hlsl': [('main', 'cs_6_5')],
    'k_dxr_vol_hlsl': [('main', 'cs_6_5')],
    'k_dxr_atrous_hlsl': [('main', 'cs_6_0')],
    'k_dxr_comp_hlsl': [('vs', 'vs_5_0'), ('ps', 'ps_5_0')],
    'k_rtm_decode_hlsl': [('main', 'cs_6_5')],
    'k_rtk_mask_hlsl': [('main', 'cs_5_0')],
    'k_rt_trace_hlsl': [('main', 'cs_6_0')],
    'k_rt_comp_hlsl': [('vs', 'vs_5_0'), ('ps', 'ps_5_0')],
}
ARRAY = re.compile(r'static const char (k_\w*hlsl)\[\]\s*=(.*?)";\s*$', re.S | re.M)
TOKEN = re.compile(r'"((?:[^"\\]|\\.)*)"|/\*.*?\*/|//[^\n]*|(\S+)', re.S)
ESC = {'n': '\n', 't': '\t', '"': '"', '\\': '\\', 'r': '\r'}


def literal(body, name):
    out = []
    for m in TOKEN.finditer(body):
        if m[1] is not None:
            out.append(re.sub(r'\\(.)', lambda e: ESC[e[1]], m[1]))
        elif m[2]:
            sys.exit(f'{name}: cannot read {m[2][:40]!r} between the string pieces')
    return ''.join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--runtime', type=Path, default=Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch' / 'runtime'))
    ap.add_argument('--dxc', type=Path)
    a = ap.parse_args()
    dxc = a.dxc or next(iter(sorted(KITS.glob('10.*/x64/dxc.exe'), reverse=True)), None)
    if not dxc:
        sys.exit('no dxc.exe: install the Windows SDK or pass --dxc')
    fxc = next(iter(sorted(KITS.glob('10.*/x64/fxc.exe'), reverse=True)), None)
    if not fxc:
        sys.exit('no fxc.exe: install the Windows SDK')
    jobs, failed = [], 0
    for h in sorted((a.runtime / 'libs' / 'video').glob('rsx_rt_*.h')):
        text = h.read_text(encoding='utf-8').replace('\r\n', '\n')
        for m in ARRAY.finditer(text):
            if m[1] not in PROFILES:
                print(f'FAIL {h.name} {m[1]}: no profile for it in this test')
                failed += 1
                continue
            src = literal(m[2] + '"', m[1])
            # RSX_RT_FIX, RSX_RT_MESH, RSX_RT_MEMORY, RSX_RT_ALPHA, RSX_RT_HIT_TEX and RSX_RT_SOFT_HOLES make different texts of the same shader
            texts = ('00000', '10000', '11000', '11100', '11010', '11110', '11111', '110101', '111111') if '#if RT_MESH' in src else ('00000', '11000') if '#if RT_FIX' in src else ('',)
            for fix in texts:
                text_ = f'#define RT_FIX {fix[0]}\n#define RT_MESH {fix[1]}\n#define RT_MEM {fix[2]}\n#define RT_ALPHA {fix[3]}\n#define RT_TEX {fix[4]}\n#define RT_SOFT {fix[5:] or 0}\n{src}' if fix else src
                if 'RT_SNAP' in src: text_ = '#define RT_SNAP 1e-5f\n' + text_   # RSX_RT_DEPTH_SNAP; its value does not matter here
                jobs += [(m[1], text_, e, p, fix) for e, p in PROFILES[m[1]]]
                # RSX_RT_REFL_FULL: the same text holds the reflection pass
                if '#ifdef RT_REFL' in src and fix[0] == '1':
                    jobs += [(m[1] + '+RT_REFL', '#define RT_REFL 1\n' + text_, e, p, fix) for e, p in PROFILES[m[1]]]
    missing = set(PROFILES) - {j[0] for j in jobs}
    for name in sorted(missing):
        print(f'FAIL {name}: not found in {a.runtime}')
    with tempfile.TemporaryDirectory() as tmp:
        def run(job):
            name, src, entry, prof, fix = job
            f = Path(tmp) / f'{name}.{entry}{fix}.hlsl'
            f.write_text(src, encoding='utf-8')
            tool = [str(fxc), '/nologo', '/O3'] if prof.endswith('_5_0') else [str(dxc), '-nologo', '-HV', '2018', '-Ges', '-O3']
            return job, subprocess.run(tool + ['-T', prof, '-E', entry, '-Fo', str(f) + '.bin', str(f)],
                                       capture_output=True, text=True)
        with ThreadPoolExecutor(4) as ex:
            for (name, _, entry, prof, fix), r in ex.map(run, jobs):
                print(f'{"FAIL" if r.returncode else "ok  "} {name} {entry} {prof}{f" RT_FIX={fix[0]} RT_MESH={fix[1]}" if fix else ""}')
                if r.returncode:
                    failed += 1
                    print('\n'.join('     ' + l.replace(tmp, '') for l in r.stderr.splitlines() if 'error' in l))
    failed += len(missing)
    print(f'{len(jobs)} shaders, {failed} failed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
