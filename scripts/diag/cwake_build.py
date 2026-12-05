r"""Private prototype build for the completion wake (src/gt5p_cwake.cpp, src/gt5p_cwake_core.h).

Relinks a candidate build's own objects into a new folder, with exactly two compiled changes and no runtime change:
  - src/gt5p_spin.cpp compiled with -DGT5P_CWAKE_BUILD (the timer step may call the completion wake, only with GT5P_CWAKE=1),
    with the candidate's flags and profile launcher, replacing the candidate's gt5p_spin.cpp.obj on the link line;
  - src/gt5p_cwake.cpp, new, compiled with the same flags and launcher.
The candidate folder is only read.

  cwake_build.py --cand D:\pt5-pgo128\build_pgo_use --out D:\pt5-cwake132
Writes <out>\gt5.exe, gt5.map, the DLLs beside the candidate's exe, the two objects, and build.json.
"""
import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
LLD = r'C:\Program Files\LLVM\bin\lld-link.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'


def sha(p):
    return hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest().upper()


def stmt(ninja, out_suffix):
    """(inputs, vars) of the build statement whose output ends with out_suffix."""
    lines = ninja.split('\n')
    for i, l in enumerate(lines):
        if l.startswith('build ') and l.split(':', 1)[0].endswith(out_suffix):
            v = {}
            for l2 in lines[i + 1:]:
                if not l2.startswith('  '):
                    break
                k, _, val = l2.strip().partition(' = ')
                v[k] = val
            rest = l.split(':', 1)[1].split('||')[0].split('|')[0].split()
            return rest[1:], v
    raise SystemExit(f'no build statement for {out_suffix}')


def env_vc():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = {}
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cand', required=True)
    ap.add_argument('--out', required=True)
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
        return r

    _, v = stmt(ninja, r'src\gt5p_spin.cpp.obj')
    o1 = out / 'gt5p_spin.cpp.obj'
    s1 = ROOT / 'src' / 'gt5p_spin.cpp'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} -DGT5P_CWAKE_BUILD {v["INCLUDES"]} {v["FLAGS"]} /Fo{o1} -c -- {s1}', cand)
    o2 = out / 'gt5p_cwake.cpp.obj'
    s2 = ROOT / 'src' / 'gt5p_cwake.cpp'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} -I{ROOT / "src"} {v["FLAGS"]} /Fo{o2} -c -- {s2}', cand)
    for k, p in (('gt5p_spin_cpp', s1), ('gt5p_cwake_cpp', s2), ('gt5p_cwake_core_h', ROOT / 'src' / 'gt5p_cwake_core.h'), ('gt5p_jobwait_core_h', ROOT / 'src' / 'gt5p_jobwait_core.h'),
                 ):
        rec[k + '_sha256'] = sha(p)
    ins, v = stmt(ninja, 'gt5.exe')
    objs = [str(cand / x) for x in ins if not x.endswith('.lib')]
    spin = [o for o in objs if o.replace('/', '\\').endswith(r'src\gt5p_spin.cpp.obj')]
    if len(spin) != 1:
        raise SystemExit(f'candidate gt5p_spin.cpp.obj not found exactly once: {spin}')
    objs.remove(spin[0])
    rec['replaced_object'] = spin[0]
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
    rec['runtime_spu_coherency_obj'] = str(cand / 'ps3recomp' / 'CMakeFiles' / 'ps3recomp_runtime.dir' / 'runtime' / 'spu' / 'spu_coherency.c.obj')
    rec['runtime_spu_coherency_obj_sha256'] = sha(rec['runtime_spu_coherency_obj'])
    (out / 'build.json').write_text(json.dumps(rec, indent=1))
    rsp.unlink()   # the two new objects stay beside the exe (scripts/test/cwake.py links both)
    print(json.dumps({k: rec[k] for k in rec if k != 'commands'}, indent=1))


if __name__ == '__main__':
    main()
