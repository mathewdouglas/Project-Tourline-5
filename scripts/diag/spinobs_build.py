r"""Private diagnostic build for the spin-wait observer (src/gt5p_spinobs.cpp; default off, GT5P_SPINOBS=1).

Relinks a candidate build's own objects into a new folder with exactly three compiled changes, no runtime change:
  - src/gt5p_spin.cpp with -DGT5P_SPINOBS_BUILD (each gt5p_spin_pause call is counted first; the step is unchanged),
    replacing the candidate's gt5p_spin.cpp.obj;
  - generated/ppu_recomp_005.cpp copied and patched by spinobs_patch.py (hooks in func_00C3503C and func_00C3508C),
    compiled under the same base name with the chunk's own flags and profile launcher, replacing that chunk's object;
  - src/gt5p_spinobs.cpp, new.
The candidate folder and generated/ are only read.

  spinobs_build.py --cand D:\pt5-pgo128\build_pgo_use --out D:\pt5-spinobs139
Writes <out>\gt5.exe, gt5.map, the DLLs beside the candidate's exe, the objects, the patched chunk and build.json.
"""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from cwake_build import CLANG, LLD, env_vc, sha, stmt  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
CHUNK = 'ppu_recomp_005.cpp'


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

    # 1. the spin helper with the observer call
    _, v = stmt(ninja, r'src\gt5p_spin.cpp.obj')
    o1 = out / 'gt5p_spin.cpp.obj'; s1 = ROOT / 'src' / 'gt5p_spin.cpp'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} -DGT5P_SPINOBS_BUILD {v["INCLUDES"]} {v["FLAGS"]} /Fo{o1} -c -- {s1}', cand)
    # 2. the observer
    o2 = out / 'gt5p_spinobs.cpp.obj'; s2 = ROOT / 'src' / 'gt5p_spinobs.cpp'
    run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} -I{ROOT / "src"} {v["FLAGS"]} /Fo{o2} -c -- {s2}', cand)
    # 3. the patched chunk, same base name (static functions' profile names use it)
    src_chunk = ROOT / 'generated' / CHUNK
    cdir = out / 'chunk'; cdir.mkdir()
    s3 = cdir / CHUNK
    r = subprocess.run([sys.executable, str(ROOT / 'scripts' / 'diag' / 'spinobs_patch.py'), str(src_chunk), str(s3)],
                       capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stdout + r.stderr)
    rec['patch'] = r.stdout.strip()
    _, v3 = stmt(ninja, 'generated\\' + CHUNK + '.obj')
    o3 = out / (CHUNK + '.obj')
    run(f'{v3["LAUNCHER"]} "{CLANG}" /nologo -TP {v3.get("DEFINES", "")} {v3["INCLUDES"]} {v3["FLAGS"]} /Fo{o3} -c -- {s3}', cand)
    for k, p in (('gt5p_spin_cpp', s1), ('gt5p_spinobs_cpp', s2), ('gt5p_spinobs_core_h', ROOT / 'src' / 'gt5p_spinobs_core.h'),
                 ('generated_chunk', src_chunk), ('patched_chunk', s3)):
        rec[k + '_sha256'] = sha(p)
    cand_chunk_obj = cand / 'CMakeFiles' / 'gt5p.dir' / 'generated' / (CHUNK + '.obj')
    rec['candidate_chunk_obj_mtime'] = os.path.getmtime(cand_chunk_obj)
    rec['generated_chunk_mtime'] = os.path.getmtime(src_chunk)
    if rec['generated_chunk_mtime'] > rec['candidate_chunk_obj_mtime']:
        raise SystemExit('generated chunk is newer than the candidate object: not the source it was built from')
    # link
    ins, v = stmt(ninja, 'gt5.exe')
    objs = [str(cand / x) for x in ins if not x.endswith('.lib')]
    for suffix in (r'src\gt5p_spin.cpp.obj', 'generated\\' + CHUNK + '.obj'):
        hit = [o for o in objs if o.replace('/', '\\').endswith(suffix)]
        if len(hit) != 1:
            raise SystemExit(f'candidate {suffix} not found exactly once: {hit}')
        objs.remove(hit[0])
        rec.setdefault('replaced_objects', []).append(hit[0])
    libs = [str(cand / x) if x.endswith('.lib') and '\\' in x else x for x in v['LINK_LIBRARIES'].split()]
    rsp = out / 'link.rsp'
    rsp.write_text('\n'.join([str(o1), str(o2), str(o3)] + objs + libs) + '\n')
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
