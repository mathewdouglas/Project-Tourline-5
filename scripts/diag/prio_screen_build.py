"""Private diagnostic build for the priority screen (src/gt5p_prio_screen.cpp, patches/experiments/prio-screen).

Relinks a candidate build's own objects into a new folder, with exactly two compiled changes:
  - runtime/syscalls/sys_ppu_thread.c with patches/experiments/prio-screen/runtime.patch, compiled at its own
    path with the candidate's flags and profile (so unchanged functions keep their profile records; the edited
    functions have none), the patch reversed afterwards and the source hash checked;
  - src/gt5p_prio_screen.cpp, new, compiled with the GT5 sources' flags and the same profile launcher.
Both objects go on the link line ahead of the candidate's unchanged ps3recomp_runtime.lib (the new
sys_ppu_thread object defines everything the library member did, so that member is not pulled in; lld would
report duplicates otherwise). The candidate folder is only read.

  prio_screen_build.py --cand D:\\pt5-pgo128\\build_pgo_use --out D:\\pt5-prio129
Writes <out>\\gt5.exe, gt5.map, the DLLs beside the candidate's exe, and build.json (hashes, commands).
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

    rt = ROOT / 'scratch' / 'runtime'
    src = rt / 'runtime' / 'syscalls' / 'sys_ppu_thread.c'
    patch = ROOT / 'patches' / 'experiments' / 'prio-screen' / 'runtime.patch'
    before = sha(src)
    rec['sys_ppu_thread_c_sha256_before'] = before
    subprocess.run(['git', '-C', str(rt), 'apply', str(patch)], check=True)
    try:
        rec['sys_ppu_thread_c_sha256_patched'] = sha(src)
        _, v = stmt(ninja, r'runtime\syscalls\sys_ppu_thread.c.obj')
        o1 = out / 'sys_ppu_thread.c.obj'
        run(f'{v["LAUNCHER"]} "{CLANG}" /nologo {v.get("DEFINES", "")} {v["INCLUDES"]} {v["FLAGS"]} /Fo{o1} -c -- {src}', cand)
    finally:
        subprocess.run(['git', '-C', str(rt), 'apply', '-R', str(patch)], check=True)
    if sha(src) != before:
        raise SystemExit('runtime source not restored')
    rec['sys_ppu_thread_c_restored'] = True
    _, v = stmt(ninja, r'src\gt5p_spin.cpp.obj')
    o2 = out / 'gt5p_prio_screen.cpp.obj'
    s2 = ROOT / 'src' / 'gt5p_prio_screen.cpp'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} {v["FLAGS"]} /Fo{o2} -c -- {s2}', cand)
    rec['gt5p_prio_screen_cpp_sha256'] = sha(s2)
    ins, v = stmt(ninja, 'gt5.exe')
    objs = [str(cand / x) for x in ins if not x.endswith('.lib')]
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
    rsp.unlink()   # the two new objects stay beside the exe (scripts/test/prio_screen.py links the runtime one)
    print(json.dumps({k: rec[k] for k in rec if k != 'commands'}, indent=1))


if __name__ == '__main__':
    main()
