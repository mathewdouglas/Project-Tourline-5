"""Splits dumped pixel programs as ray tracing does (rsx_rt_split.h) and compiles them.

    .venv/Scripts/python scripts/test/rt_split.py <FP_HLSL_DUMP folder>... [--every N] [--runtime DIR] [--own]

Builds the text transform into a small program, runs it on every different scene
program of the dumps, compiles the plain and the split text with DXC, and reports
what does not fit, what does not compile, and how many instructions and texture
reads the split adds. --own: as RSX_RT_OWN_LIGHT has them. Dumped programs without the
motion vector (menus' settings) get it here, by the renderer's own function. The dumps come from the game: keep them out of git.
"""
import argparse
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KITS = Path(r'C:\Program Files (x86)\Windows Kits\10\bin')
C = '''#include "rsx_rt_split.h"
#include <stdlib.h>
#include "wrap.inc"
int main(int n, char** v) {
    const int own = atoi(v[1]);
    static char b[1 << 20];
    int bad = 0;
    for (int i = 2; i < n; i++) {
        FILE* f = fopen(v[i], "rb"); if (!f) return 2;
        b[fread(b, 1, sizeof b - 1, f)] = 0; fclose(f);
        if (!strstr(b, "struct RsxMvOut")) { if (!mv_wrap_hlsl(b, sizeof b, 1)) { printf("%s\\n", v[i]); bad++; continue; } f = fopen(v[i], "wb"); fputs(b, f); fclose(f); }
        char* m = strstr(b, "float2 mv : SV_TARGET"); if (!m) { bad++; continue; }
        if (!rt_split_hlsl(b, sizeof b, atoi(m + 21), 1, 1, own)) { printf("%s\\n", v[i]); bad++; continue; }
        char o[600]; snprintf(o, sizeof o, "%s.split", v[i]);
        f = fopen(o, "wb"); fputs(b, f); fclose(f);
    }
    return bad ? 1 : 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dumps', nargs='+', type=Path)
    ap.add_argument('--every', type=int, default=1)
    ap.add_argument('--keep', type=Path, help='keep the texts here')
    ap.add_argument('--runtime', type=Path, default=Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch' / 'runtime'))
    ap.add_argument('--own', action='store_true')
    a = ap.parse_args()
    dxc = next(iter(sorted(KITS.glob('10.*/x64/dxc.exe'), reverse=True)), None)
    if not dxc:
        sys.exit('no dxc.exe: install the Windows SDK')
    clang = shutil.which('clang-cl') or r'C:\Program Files\LLVM\bin\clang-cl.exe'
    texts = {}
    for d in a.dumps:
        for f in [*sorted(d.glob('*.txt')), *sorted(d.glob('*.hlsl'))]:
            s = f.read_bytes()
            if b'main(PSInput input)' in s and b' s : SV_TARGET' not in s and (b'struct RsxMvOut' in s or b'rsx_tex13.Sample' in s or b'rsx_tex11.Sample' in s
                                                                                         or a.own and (b').wwww) * ((fp_constants[' in s or re.search(rb'^TextureCube rsx_tex[1-9] ', s, re.M))):
                texts.setdefault(s, f.name)
    items = list(texts.items())[::a.every]
    with tempfile.TemporaryDirectory() as tmp:
        tmp = a.keep or Path(tmp)
        tmp.mkdir(exist_ok=True)
        src = (a.runtime / 'libs' / 'video' / 'd3d12' / 'pipeline_lookup.inc').read_text(encoding='utf-8')
        fn = re.search(r'^static int mv_wrap_hlsl.*?^}', src, re.S | re.M)[0]
        (tmp / 'wrap.inc').write_text('#define MV_SENTINEL "30000.0"\n' + fn + '\n')
        (tmp / 't.c').write_text(C)
        subprocess.run([clang, '/nologo', '/W3', '/D_CRT_SECURE_NO_WARNINGS', f'/I{a.runtime / "libs" / "video"}',
                        't.c', '/Fe:t.exe'], cwd=tmp, check=True, stdout=subprocess.DEVNULL)
        names = []
        for i, (s, name) in enumerate(items):
            (tmp / f'{i}.hlsl').write_bytes(s)
            names.append(f'{i}.hlsl')
        misfit = []
        for i in range(0, len(names), 400):
            misfit += subprocess.run([tmp / 't.exe', '1' if a.own else '0', *names[i:i + 400]], cwd=tmp, capture_output=True, text=True).stdout.split()

        def comp(f):
            r = subprocess.run([dxc, '-nologo', '-HV', '2018', '-Gis', '-T', 'ps_6_0', '-E', 'main', f], cwd=tmp, capture_output=True, text=True)
            if r.returncode:
                return None, r.stderr or r.stdout
            b = r.stdout[r.stdout.find('define void @main'):]
            return (len(re.findall(r'^  \S.*$', b, re.M)), len(re.findall(r'@dx\.op\.(?:sample|textureLoad)', b))), ''
        fits = [i for i in range(len(names)) if names[i] not in misfit]
        with ThreadPoolExecutor(max_workers=8) as ex:
            plain = list(ex.map(comp, [names[i] for i in fits]))
            split = list(ex.map(comp, [names[i] + '.split' for i in fits]))
    broken = [(fits[k], split[k][1]) for k in range(len(fits)) if plain[k][0] and not split[k][0]]
    for i in misfit[:8]:
        print('does not fit:', items[int(i.split('.')[0])][1])
    for i, e in broken[:4]:
        print('does not compile:', items[i][1], e[:500])
    rows = [(p[0], s[0], items[fits[k]][1]) for k, (p, s) in enumerate(zip(plain, split)) if p[0] and s[0]]
    print(f'{len(items)} programs: {len(misfit)} do not fit, {len(broken)} do not compile, {sum(not p[0] for p in plain)} plain ones do not')
    if rows:
        used = [r for r in rows if r[0] != r[1] and r[1][0] - r[0][0] > 40]
        print(f'instructions {sum(r[0][0] for r in rows)} -> {sum(r[1][0] for r in rows)}, '
              f'texture reads {sum(r[0][1] for r in rows)} -> {sum(r[1][1] for r in rows)}, '
              f'median x{statistics.median(r[1][0] / r[0][0] for r in rows):.2f}')
        for r in sorted(rows, key=lambda r: r[0][0] - r[1][0])[:5]:
            print('  most added:', r[2], r[0], '->', r[1])
        for r in sorted(rows, key=lambda r: r[0][1] - r[1][1])[:3]:
            print('  most reads added:', r[2], r[0], '->', r[1])
    return 1 if misfit or broken else 0


sys.exit(main())
