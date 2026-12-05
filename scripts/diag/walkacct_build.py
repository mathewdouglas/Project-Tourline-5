r"""Private diagnostic build for FIFO walk accounting (src/gt5p_walkacct.cpp; default off, GT5P_WALKACCT=1).

Relinks a candidate build's own objects into a new folder; no runtime change:
  - provenance gate: src/gt5p_present.cpp compiled WITHOUT the macro (candidate flags and profile launcher) must
    disassemble identically to the candidate's own gt5p_present.cpp.obj, else the build stops;
  - src/gt5p_present.cpp with -DGT5P_WALKACCT_BUILD replaces that object (walk_fifo brackets the FIFO walk);
  - src/gt5p_walkacct.cpp, new (wraps the renderer backend table when switched on).
With --rt, also the command layer (m144), from a PRIVATE patched copy of the runtime's libs/video/cellGcmSys.c
(scripts/diag/walkacct_rt_patch.py); the runtime file is only read:
  - gate A: the runtime's cellGcmSys.c with the candidate's flags and profile launcher must disassemble identically to
    the candidate's cellGcmSys.c.obj (the candidate was built from this source);
  - gate B: the patched copy compiled WITHOUT GT5P_WALKACCT_RT must disassemble identically too (the hooks compile out,
    and the copy's static functions still match their profile records: pgocc keys them by file name only);
  - profile check: the copy compiled WITH the macro must give no profile warning that gate B's compile did not (the
    hooks are bare calls, which add no CFG edge);
  - that object is linked ahead of the runtime library, so the library's member is not pulled.
The candidate folder is only read.

With --subhist instead (m145): only the subchannel histogram (src/gt5p_subhist.cpp, GT5P_SUBHIST=1) and the
cellGcmSys.c copy from scripts/diag/subhist_rt_patch.py (-DGT5P_SUBHIST_RT), with the same gates A, B and profile
check; gt5p_present.cpp stays the candidate's own object.

With --fkobs instead (m146): only the fragment-constant patch observer (src/gt5p_fkobs.cpp, GT5P_FKOBS=1) and two
copies from scripts/diag/fkobs_rt_patch.py (-DGT5P_FKOBS_RT): cellGcmSys.c (the NV308A inline write) and
rsx_d3d12_backend.c (the draw-time constant read), each with its own gates A, B and profile check.

  walkacct_build.py --cand D:\pt5-pgo128\build_pgo_use --out D:\pt5-walkacct143 [--rt | --subhist | --fkobs]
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
    ap.add_argument('--rt', action='store_true', help='also the command-layer scopes (private cellGcmSys.c copy)')
    ap.add_argument('--subhist', action='store_true', help='only the subchannel histogram (private cellGcmSys.c copy)')
    ap.add_argument('--fkobs', action='store_true', help='only the fragment-constant patch observer (two private copies)')
    a = ap.parse_args()
    if a.rt + a.subhist + a.fkobs > 1:
        sys.exit('--rt, --subhist and --fkobs are exclusive')
    if a.subhist or a.fkobs:
        a.rt = True
    alone = a.subhist or a.fkobs           # the observer alone: gt5p_present.cpp stays the candidate's object
    macro = 'GT5P_FKOBS_RT' if a.fkobs else 'GT5P_SUBHIST_RT' if a.subhist else 'GT5P_WALKACCT_RT'
    patcher = ROOT / 'scripts' / 'diag' / ('fkobs_rt_patch.py' if a.fkobs else 'subhist_rt_patch.py' if a.subhist
                                           else 'walkacct_rt_patch.py')
    # (runtime file, patcher kind argument or '')
    rtfiles = [('cellGcmSys.c', 'gcm'), ('rsx_d3d12_backend.c', 'backend')] if a.fkobs else [('cellGcmSys.c', '')]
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
    rt = re.search(r'-I(\S+?\\scratch\\runtime)\\include', v['INCLUDES']).group(1)
    if alone:
        nm = 'gt5p_fkobs' if a.fkobs else 'gt5p_subhist'
        o2 = out / f'{nm}.cpp.obj'; s2 = ROOT / 'src' / f'{nm}.cpp'
        run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} -I{ROOT / "src"} {v["FLAGS"]} /Fo{o2} -c -- {s2}', cand)
        newobjs = [str(o2)]
        for k, p in ((f'{nm}_cpp', s2), (f'{nm}_core_h', ROOT / 'src' / f'{nm}_core.h')):
            rec[k + '_sha256'] = sha(p)
    else:
        o1 = out / 'gt5p_present.cpp.obj'
        run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} -DGT5P_WALKACCT_BUILD {v["INCLUDES"]} {v["FLAGS"]} /Fo{o1} -c -- {src}', cand)
        o2 = out / 'gt5p_walkacct.cpp.obj'; s2 = ROOT / 'src' / 'gt5p_walkacct.cpp'
        run(f'{v["LAUNCHER"]} "{CLANG}" /nologo -TP {v.get("DEFINES", "")} {v["INCLUDES"]} -I{rt}\\libs\\video -I{ROOT / "src"} {v["FLAGS"]} /Fo{o2} -c -- {s2}', cand)
        newobjs = [str(o1), str(o2)]
        for k, p in (('gt5p_present_cpp', src), ('gt5p_walkacct_cpp', s2), ('gt5p_walkacct_core_h', ROOT / 'src' / 'gt5p_walkacct_core.h')):
            rec[k + '_sha256'] = sha(p)
    rtobj = []
    if a.rt:
        cdir = out / 'rtsrc'; cdir.mkdir()

        def warn(r):
            return sorted(set(l.strip() for l in (r.stdout + r.stderr).splitlines()
                              if 'profile' in l.lower() or 'hash mismatch' in l.lower() or 'out of date' in l.lower()))
        for fname, kind in rtfiles:
            stem = fname[:-2]
            _, vr = stmt(ninja, 'libs\\video\\' + fname + '.obj')
            rsrc = pathlib.Path(rt) / 'libs' / 'video' / fname
            cobj_r = cand / 'ps3recomp' / 'CMakeFiles' / 'ps3recomp_runtime.dir' / 'libs' / 'video' / (fname + '.obj')

            def cc(extra, csource, obj):
                return run(f'{vr["LAUNCHER"]} "{CLANG}" /nologo -TC {vr.get("DEFINES", "")} {extra} {vr["INCLUDES"]} '
                           f'{vr["FLAGS"]} /Fo{obj} -c -- {csource}', cand)
            tag = '' if fname == 'cellGcmSys.c' else stem + '_'
            ga = out / f'{stem}.orig.obj'; cc('', rsrc, ga)
            rec[f'rt_{tag}gate_a_identical'] = disasm(ga) == disasm(cobj_r)
            if not rec[f'rt_{tag}gate_a_identical']:
                raise SystemExit(f'gate A failed: the runtime {fname} does not reproduce the candidate object')
            csrc = cdir / fname
            run(f'"{sys.executable}" "{patcher}" {kind} "{rsrc}" "{csrc}"', cand)
            gb = out / f'{stem}.nomacro.obj'; rb = cc('', csrc, gb)
            rec[f'rt_{tag}gate_b_identical'] = disasm(gb) == disasm(cobj_r)
            if not rec[f'rt_{tag}gate_b_identical']:
                raise SystemExit(f'gate B failed: the patched {fname} without the macro does not reproduce the candidate object')
            o3 = out / (fname + '.obj'); rm = cc(f'-D{macro} -I{ROOT / "src"}', csrc, o3)
            new = [l for l in warn(rm) if l not in warn(rb)]
            rec[f'rt_{tag}profile_warnings_nomacro'] = warn(rb); rec[f'rt_{tag}profile_warnings_new'] = new
            if new:
                raise SystemExit(f'profile check failed ({fname}): new warnings with the macro: {new[:5]}')
            rec[f'rt_{tag}runtime_source_sha256'] = sha(rsrc); rec[f'rt_{tag}copy_sha256'] = sha(csrc)
            ga.unlink(); gb.unlink()
            rtobj.append(str(o3))
        rec['rt_patch_script'] = patcher.name; rec['rt_patch_script_sha256'] = sha(patcher); rec['rt_macro'] = macro
    ins, v = stmt(ninja, 'gt5.exe')
    objs = [str(cand / x) for x in ins if not x.endswith('.lib')]
    hit = [o for o in objs if o.replace('/', '\\').endswith(r'src\gt5p_present.cpp.obj')]
    if len(hit) != 1:
        raise SystemExit(f'candidate gt5p_present.cpp.obj not found exactly once: {hit}')
    if not alone:
        objs.remove(hit[0]); rec['replaced_objects'] = hit
    libs = [str(cand / x) if x.endswith('.lib') and '\\' in x else x for x in v['LINK_LIBRARIES'].split()]
    rsp = out / 'link.rsp'
    rsp.write_text('\n'.join(newobjs + rtobj + objs + libs) + '\n')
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
