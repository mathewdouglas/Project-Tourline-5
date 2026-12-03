r"""Private diagnostic build for FIFO walk accounting (src/gt5p_walkacct.cpp; default off, GT5P_WALKACCT=1).

Relinks a candidate build's own objects into a new folder; no runtime change:
  - provenance gate: src/gt5p_present.cpp compiled WITHOUT the macro (candidate flags and profile launcher) must
    disassemble identically to the candidate's own gt5p_present.cpp.obj, else the build stops;
  - src/gt5p_present.cpp with -DGT5P_WALKACCT_BUILD replaces that object (walk_fifo brackets the FIFO walk);
  - src/gt5p_walkacct.cpp, new (wraps the renderer backend table when switched on).
The candidate folder is only read.

  walkacct_build.py --cand D:\pt5-pgo128\build_pgo_use --out D:\pt5-walkacct143
"""
import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from cwake_build import CLANG, LLD, env_vc, sha, stmt  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
OBJDUMP = r'C:\Program Files\LLVM\bin\llvm-objdump.exe'


def disasm(obj):
    out = subprocess.run([OBJDUMP, '-d', '--no-show-raw-insn', str(obj)], capture_output=True, text=True, check=True).stdout
    return [l for l in out.splitlines()[2:] if l.strip()]


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--cand', required=True); ap.add_argument('--out', required=True)
    a = ap.parse_args()
    cand = pathlib.Path(a.cand); out = pathlib.Path(a.out)
    if out.exists():
        sys.exit(f'{out} exists')
    out.mkdir(parents=True)
    ninja = (cand / 'build.ninja').read_text(errors='replace')
    venv = os.environ.copy(); venv.update(env_vc())
    rec = {'candidate': str(cand), 'candidate_exe_sha256': sha(cand / 'gt5.exe'), 'commands': []}

    def run(cmd, cwd):
        rec['commands'].append(cmd)
        r = subprocess.run(cmd, cwd=cwd, env=venv, shell=True, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-4000:], r.stderr[-4000:]); raise SystemExit(f'failed: {cmd[:200]}')

    _, v = stmt(ninja, r'src\gt5p_present.cpp.obj')
    src = ROOT / 'src' / 'gt5p_present.cpp'
    o0 = out / 'gt5p_present.nomacro.obj'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} {v["FLAGS"]} /Fo{o0} -c -- {src}', cand)
    cobj = cand / 'CMakeFiles' / 'gt5p.dir' / 'src' / 'gt5p_present.cpp.obj'
    same = disasm(o0) == disasm(cobj)
    rec['provenance_present_obj_identical'] = same
    if not same:
        raise SystemExit('provenance gate failed: gt5p_present.cpp without the macro does not reproduce the candidate object')
    o0.unlink()
    o1 = out / 'gt5p_present.cpp.obj'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} -DGT5P_WALKACCT_BUILD {v["INCLUDES"]} {v["FLAGS"]} /Fo{o1} -c -- {src}', cand)
    rt = re.search(r'-I(\S+?\\scratch\\runtime)\\include', v['INCLUDES']).group(1)
    o2 = out / 'gt5p_walkacct.cpp.obj'; s2 = ROOT / 'src' / 'gt5p_walkacct.cpp'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} -I{rt}\\libs\\video -I{ROOT / "src"} {v["FLAGS"]} /Fo{o2} -c -- {s2}', cand)
    for k, p in (('gt5p_present_cpp', src), ('gt5p_walkacct_cpp', s2), ('gt5p_walkacct_core_h', ROOT / 'src' / 'gt5p_walkacct_core.h')):
        rec[k + '_sha256'] = sha(p)
    ins, v = stmt(ninja, 'gt5.exe')
    objs = [str(cand / x) for x in ins if not x.endswith('.lib')]
    hit = [o for o in objs if o.replace('/', '\\').endswith(r'src\gt5p_present.cpp.obj')]
    if len(hit) != 1:
        raise SystemExit(f'candidate gt5p_present.cpp.obj not found exactly once: {hit}')
    objs.remove(hit[0]); rec['replaced_objects'] = hit
    libs = [str(cand / x) if x.endswith('.lib') and '\\' in x else x for x in v['LINK_LIBRARIES'].split()]
    rsp = out / 'link.rsp'
    rsp.write_text('\n'.join([str(o1), str(o2)] + objs + libs) + '\n')
    run(f'"{LLD}" /nologo @{rsp} /out:{out / "gt5.exe"} /MAP:{out / "gt5.map"} /version:0.0 {v["LINK_FLAGS"]}', out)
    for f in cand.iterdir():
        if f.suffix.lower() == '.dll':
            shutil.copy2(f, out / f.name)
    rec['exe_sha256'] = sha(out / 'gt5.exe'); rec['map_sha256'] = sha(out / 'gt5.map')
    rec['objects_from_candidate'] = len(objs)
    (out / 'build.json').write_text(json.dumps(rec, indent=1))
    rsp.unlink()
    print(json.dumps({k: rec[k] for k in rec if k != 'commands'}, indent=1))


if __name__ == '__main__':
    main()
