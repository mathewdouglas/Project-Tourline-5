#!/usr/bin/env python3
"""Automated, deterministic PGO retrain + optimize build for GT5 (01.04 & 2.11).

Runs an unattended, isolated PGO cycle in a few minutes:
  1. Compiles instrumented (IR-PGO) hot runtime + port TUs with pgocc.py gen flags
     (-fprofile-generate, -mllvm -runtime-counter-relocation, -mllvm -disable-vp=true,
      -mllvm -static-func-full-module-prefix=false) and links gt5_pgo_gen.exe /
     rsx_replay_bench_pgo_gen.exe (and gt5_211_pgo_gen.exe when --target includes v211).
  2. Executes deterministic training workloads (with coexistence wait):
       - v104: 60-frame offline Monza replay + short scripted Monza 01.04 race
       - v211: short scripted Monza 2.11 race
  3. Merges the fresh .profraw counts with the existing base .profdata via
     llvm-profdata merge (preserving unchanged lifted PPU/SPU profile counts while
     adding fresh exact-hash counts for every modified runtime/port function).
  4. Recompiles with IR-PGO use flags (-fprofile-use, -mllvm
     -static-func-full-module-prefix=false, -mllvm -pgo-warn-missing-function),
     captures all PGO diagnostics to <stage>/pgo_build.log, links the optimized
     binaries into <stage>/bin/, and prints a stale-function summary.

Usage:
  python scripts/pgo/retrain_pgo.py --stage D:\\pt5-040-pgo-test --runtime D:\\pt5-040-2dfast\\runtime --target v104
  python scripts/pgo/retrain_pgo.py --stage D:\\pt5-040-pgo-rel  --runtime D:\\pt5-040-2dfast\\runtime --target both
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"
LLVM_AR = r"C:\Program Files\LLVM\bin\llvm-ar.exe"
LLVM_PROFDATA = r"C:\Program Files\LLVM\bin\llvm-profdata.exe"
VCVARS = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"

DEFAULT_RC_104 = Path(r"D:\pt5-release\0.3.7-rc-104")
DEFAULT_RC_211 = Path(r"D:\pt5-release\0.3.7-rc-211")
DEFAULT_STAGE_DATA = Path(r"D:\pt5-release\bench-775e252-monza")
DEFAULT_CAP_60 = Path(r"D:\pt5-replay\monza-v104-sls-2-12")
DEFAULT_DLL_SRC = Path(r"D:\pt5-replay\bin")

RUNTIME_TUS = (
    ("libs/video/cellGcmSys.c", "cellGcmSys.c.obj"),
    ("libs/video/rsx_commands.c", "rsx_commands.c.obj"),
    ("libs/video/rsx_d3d12_backend.c", "rsx_d3d12_backend.c.obj"),
    ("libs/spurs/cellSpurs.c", "cellSpurs.c.obj"),
)

HOT_FUNCTIONS = (
    "gcm_rsx_process_fifo",
    "rsx_process_method",
    "render_frame_sync",
    "vp_record_cb",
    "spurs_pool_dispatch",
    "spurs_pool_lane",
    "spurs_group_join",
    "spu_wrch",
    "spu_rdch",
)


def vcenv() -> dict:
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True, check=True)
    env = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition("=")
        if k:
            env[k] = v
    return env


def wait_for_no_game() -> None:
    while True:
        r = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "if (Get-Process -Name gt5*, tourline5* -ErrorAction SilentlyContinue) { exit 0 } else { exit 1 }"],
            capture_output=True,
        )
        if r.returncode != 0:
            return
        print("  [retrain] waiting for running gt5/tourline5 process...", flush=True)
        time.sleep(3)


def parse_ninja_inputs(ninja_path: Path, target_prefix: str) -> list[str]:
    text = ninja_path.read_text(encoding="utf-8")
    m = re.search(rf"^build {re.escape(target_prefix)}: [^\s]+ (.+?)(?:\s*\|\s*|\s*\|\|\s*|$)", text, re.M)
    if not m:
        raise RuntimeError(f"Target {target_prefix} not found in {ninja_path}")
    return [tok.replace("$:", ":") for tok in m.group(1).strip().split()]


def run_capture(cmd: list[str], env: dict, log_fh=None, cwd: Path | None = None, timeout: int = 360) -> subprocess.CompletedProcess:
    r = subprocess.run(cmd, env=env, cwd=str(cwd) if cwd else None, capture_output=True, text=True, timeout=timeout)
    if log_fh is not None:
        log_fh.write(f"$ {' '.join(cmd[:8])} ...\n")
        if r.stdout:
            log_fh.write(r.stdout)
        if r.stderr:
            log_fh.write(r.stderr)
        log_fh.flush()
    if r.returncode != 0:
        sys.stderr.write(r.stdout[-3000:])
        sys.stderr.write(r.stderr[-3000:])
        raise RuntimeError(f"Command failed (exit={r.returncode}): {cmd[0]}")
    return r


def compile_and_link(
    mode: str,  # "gen" or "use"
    target: str,  # "v104" or "v211"
    rt_dir: Path,
    src_root: Path,
    rc_dir: Path,
    bdir: Path,
    out_exe: Path,
    prof_arg: Path,
    env: dict,
    log_fh,
    extra_defs: list[str] | None = None,
) -> Path:
    rc_build = rc_dir / "src" / "build"
    ninja = rc_build / "build.ninja"
    exe_name = "gt5.exe" if target == "v104" else "gt5_211.exe"
    bdir.mkdir(parents=True, exist_ok=True)

    keep_names = ["-mllvm", "-static-func-full-module-prefix=false"]
    if mode == "gen":
        pgo_flags = [
            f"-fprofile-generate={prof_arg.as_posix()}",
            "-mllvm", "-runtime-counter-relocation",
            "-mllvm", "-disable-vp=true",
            *keep_names,
        ]
    else:
        pgo_flags = [
            f"-fprofile-use={prof_arg.as_posix()}",
            *keep_names,
            "-mllvm", "-pgo-warn-missing-function",
        ]

    includes = [
        f"-I{rt_dir / d}" for d in (
            "include", "libs/system", "libs/filesystem", "libs/input", "libs/audio",
            "libs/video", "libs/network", "libs/spurs", "libs/sync", "libs/codec",
            "libs/font", "libs/misc", "runtime/spu",
        )
    ]
    cflags = [
        "/nologo", "/DWIN32", "/D_WINDOWS", "/O2", "/Ob2", "/DNDEBUG", "/std:c17",
        "-MD", "-fno-strict-aliasing", "-ffp-contract=off", "-msse4.1",
        *pgo_flags,
        *(extra_defs or []),
    ]

    override_rt: dict[str, Path] = {}
    for rel_src, obj_name in RUNTIME_TUS:
        obj = bdir / obj_name
        run_capture([CLANG, *cflags, *includes, "/c", str(rt_dir / rel_src), f"/Fo{obj}"], env, log_fh)
        override_rt[obj_name] = obj

    present_obj = bdir / "gt5p_present.cpp.obj"
    cxxflags = [
        "/nologo", "/DWIN32", "/D_WINDOWS", "/EHsc", "/O2", "/Ob2", "/DNDEBUG",
        "-std:c++20", "-MD", "/W3", "/bigobj", "/utf-8",
        "/wd4244", "/wd4267", "/wd4146", "/wd4305", "/wd4018",
        "-D_CRT_SECURE_NO_WARNINGS",
        '-DGT5P_DEFAULT_WINDOW_TITLE="Gran Turismo 5 (ps3recomp)"',
        *pgo_flags,
        f"-I{rc_build}", f"-I{src_root / 'src'}", f"-I{src_root / 'src' / 'compat'}",
        f"-I{rc_dir / 'src' / 'generated'}",
        f"-I{rt_dir / 'include'}", f"-I{rt_dir / 'runtime' / 'ppu'}",
        f"-I{rt_dir / 'runtime' / 'memory'}", f"-I{rt_dir / 'runtime' / 'syscalls'}",
    ]
    run_capture([CLANG, *cxxflags, "/c", str(src_root / "src" / "gt5p_present.cpp"), f"/Fo{present_obj}"], env, log_fh)

    rt_objs_raw = parse_ninja_inputs(ninja, r"ps3recomp\ps3recomp_runtime.lib")
    rt_objs = [str(override_rt[Path(rel).name]) if Path(rel).name in override_rt else str(rc_build / rel) for rel in rt_objs_raw]
    rt_lib = bdir / "ps3recomp_runtime.lib"
    if rt_lib.exists():
        rt_lib.unlink()
    ar_rsp = bdir / "ar.rsp"
    ar_rsp.write_text("\n".join(f'"{p}"' for p in rt_objs) + "\n", encoding="utf-8")
    run_capture([LLVM_AR, "rcs", str(rt_lib), f"@{ar_rsp}"], env, log_fh)

    exe_objs_raw = parse_ninja_inputs(ninja, exe_name)
    exe_objs = [str(present_obj) if Path(rel).name == "gt5p_present.cpp.obj" else str(rc_build / rel) for rel in exe_objs_raw]
    libs = [
        str(rt_lib),
        "ws2_32.lib", "xinput.lib", "ole32.lib", "bcrypt.lib", "shell32.lib",
        "d3d12.lib", "dxgi.lib", "dxguid.lib", "d3dcompiler.lib",
        "kernel32.lib", "user32.lib", "gdi32.lib", "winspool.lib",
        "oleaut32.lib", "uuid.lib", "comdlg32.lib", "advapi32.lib",
    ]
    link_rsp = bdir / "link.rsp"
    link_rsp.write_text("\n".join(f'"{p}"' for p in exe_objs + libs) + "\n", encoding="utf-8")
    link_cmd = [CLANG, "/nologo", "-MD"]
    if mode == "gen":
        link_cmd.append(f"-fprofile-generate={prof_arg.as_posix()}")
    link_cmd.extend([f"@{link_rsp}", f"/Fe{out_exe}", "/link", "/machine:x64", "/INCREMENTAL:NO", "/subsystem:console"])
    run_capture(link_cmd, env, log_fh)
    return rt_lib


def stage_dlls(dst_dir: Path) -> None:
    dst_dir.mkdir(parents=True, exist_ok=True)
    for dll in (
        "SDL2.dll", "dxcompiler.dll", "dxil.dll",
        "avcodec-61.dll", "avutil-59.dll", "swresample-5.dll",
        "nvngx_dlss.dll", "nvngx_dlssg.dll", "pt5_upscale_dlss.dll",
    ):
        s = DEFAULT_DLL_SRC / dll
        if s.is_file() and not (dst_dir / dll).is_file():
            shutil.copy2(s, dst_dir / dll)


def analyze_pgo_log(log_text: str) -> dict:
    hash_mismatches = re.findall(r"function control flow change detected \(hash mismatch\)\s+(\S+)", log_text, re.I)
    no_prof = re.findall(r"no profile data available for function\s+'?([^'\s]+)'?", log_text, re.I)
    val_sites = len(re.findall(r"Inconsistent number of value sites", log_text, re.I))
    hot_hits = []
    for fn in hash_mismatches + no_prof:
        if any(h in fn for h in HOT_FUNCTIONS):
            hot_hits.append(fn)
    return {
        "hash_mismatch_count": len(hash_mismatches),
        "hash_mismatch_funcs": sorted(set(hash_mismatches)),
        "no_profile_count": len(no_prof),
        "hot_stale_or_missing": sorted(set(hot_hits)),
        "value_site_warnings": val_sites,
    }


def train_v104(stage: Path, rt_dir: Path, gen_exe: Path, gen_rt_lib: Path, env: dict, settle_s: int, extra_game_env: list[str]) -> list[Path]:
    profraw_dir = stage / "profraw_104"
    if profraw_dir.exists():
        shutil.rmtree(profraw_dir)
    profraw_dir.mkdir(parents=True, exist_ok=True)
    gen_bin = gen_exe.parent
    stage_dlls(gen_bin)

    # Build instrumented replay bench for deterministic 60-frame Monza replay training
    bench_gen = gen_bin / "rsx_replay_bench_gen.exe"
    run_capture([
        CLANG, "/nologo", "/O2", "/MD", "/EHsc",
        f"-fprofile-generate={profraw_dir.as_posix()}",
        "-mllvm", "-runtime-counter-relocation",
        "-mllvm", "-disable-vp=true",
        "-mllvm", "-static-func-full-module-prefix=false",
        f"/I{rt_dir}", f"/I{rt_dir / 'include'}", f"/I{rt_dir / 'libs' / 'video'}",
        f"/I{rt_dir / 'runtime' / 'memory'}", f"/I{rt_dir / 'runtime' / 'ppu'}",
        str(ROOT / "scripts" / "bench" / "rsx_replay_bench.cpp"),
        f"/Fe:{bench_gen}", f"/Fo{gen_bin}\\",
        str(gen_rt_lib),
        "d3d12.lib", "dxgi.lib", "dxguid.lib", "d3dcompiler.lib",
        "user32.lib", "gdi32.lib", "ws2_32.lib", "winmm.lib",
        "advapi32.lib", "ole32.lib", "bcrypt.lib",
    ], env)

    # 1. Fixed 60-frame Monza offline replay
    wait_for_no_game()
    e_rep = env.copy()
    e_rep["LLVM_PROFILE_FILE"] = str(profraw_dir / "replay-%p.profraw")
    print("[retrain] v104 training 1/2: 60-frame Monza replay...", flush=True)
    subprocess.run([str(bench_gen), str(DEFAULT_CAP_60)], cwd=str(ROOT), env=e_rep, check=True, timeout=300,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    # 2. Short scripted Monza 01.04 race
    wait_for_no_game()
    disc_dir = (DEFAULT_STAGE_DATA / "disc.env").read_text(encoding="utf-8").strip().removeprefix("GT5P_GAME_DIR=")
    v104_root = str(DEFAULT_STAGE_DATA / "v104" / "root").replace("\\", "/")
    sc104 = stage / "shadercache_104"
    if not sc104.exists():
        src_sc = DEFAULT_STAGE_DATA / "v104" / "shadercache"
        if src_sc.exists():
            shutil.copytree(src_sc, sc104, dirs_exist_ok=True)
    e_race = env.copy()
    e_race["GT5P_GAME_DIR"] = disc_dir
    prof_pat = str(profraw_dir / "gt5-104-%p%c.profraw")
    print(f"[retrain] v104 training 2/2: scripted Monza race (Settle={settle_s}s)...", flush=True)
    cmd = [
        "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
        str(ROOT / "scripts" / "test" / "gt5boot.ps1"),
        "-Tag", f"pgo_train_104_{int(time.time())}", "-Monza", "-Settle", str(settle_s),
        "-Exe", str(gen_exe),
        f"LLVM_PROFILE_FILE={prof_pat}",
        f"GT5P_ROOT={v104_root}", f"PS3_VFS_ROOT={v104_root}",
        f"RSX_SHADER_CACHE={str(sc104).replace(chr(92), '/')}",
        "RSX_PRESENT_SYNC=0", "RSX_VRR=0", "RSX_FG=0",
        "GT5P_PRESENT_PROF=0", "RSX_DRAWPROF=0", "RSX_REPLAYPROF=0",
        *extra_game_env,
    ]
    r = subprocess.run(cmd, cwd=str(ROOT), env=e_race, capture_output=True, text=True, timeout=360)
    if r.returncode != 0:
        raise RuntimeError(f"v104 PGO race failed (exit={r.returncode}):\n{r.stderr[-600:]}")
    raws = sorted(profraw_dir.glob("*.profraw"))
    if not raws:
        raise RuntimeError(f"No .profraw files produced in {profraw_dir}")
    print(f"[retrain] v104 collected {len(raws)} .profraw file(s)", flush=True)
    return raws


def train_v211(stage: Path, gen_exe: Path, env: dict, settle_s: int, extra_game_env: list[str]) -> list[Path]:
    profraw_dir = stage / "profraw_211"
    if profraw_dir.exists():
        shutil.rmtree(profraw_dir)
    profraw_dir.mkdir(parents=True, exist_ok=True)
    stage_dlls(gen_exe.parent)

    wait_for_no_game()
    disc_dir = (DEFAULT_STAGE_DATA / "disc.env").read_text(encoding="utf-8").strip().removeprefix("GT5P_GAME_DIR=")
    screens211 = (DEFAULT_STAGE_DATA / "screens211.txt").read_text(encoding="utf-8").strip()
    v211_root = str(DEFAULT_STAGE_DATA / "v211" / "root").replace("\\", "/")
    sc211 = stage / "shadercache_211"
    if not sc211.exists():
        src_sc = Path(r"D:\pt5-replay\s6\v211_shadercache")
        if not src_sc.exists():
            src_sc = DEFAULT_STAGE_DATA / "v211" / "shadercache"
        if src_sc.exists():
            shutil.copytree(src_sc, sc211, dirs_exist_ok=True)

    e_race = env.copy()
    e_race["GT5P_GAME_DIR"] = disc_dir
    prof_pat = str(profraw_dir / "gt5-211-%p%c.profraw")
    print(f"[retrain] v211 training: scripted Monza 2.11 race (Settle={settle_s}s)...", flush=True)
    cmd = [
        "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
        str(DEFAULT_STAGE_DATA / "harness" / "scripts" / "test" / "gt5boot.ps1"),
        "-Tag", f"pgo_train_211_{int(time.time())}", "-Exe", str(gen_exe),
        "-Route", "race", "-Tab", "1", "-Track", "2", "-Car", "10",
        "-Settle", str(settle_s), "-Gap", "23", "-SampleDelay", "2",
        f"LLVM_PROFILE_FILE={prof_pat}",
        f"GT5P_ROOT={v211_root}", f"PS3_VFS_ROOT={v211_root}",
        f"RSX_SHADER_CACHE={str(sc211).replace(chr(92), '/')}",
        f"PAD_MILESTONE_FILES={screens211}",
        "RSX_PRESENT_SYNC=0", "RSX_VRR=0", "RSX_FG=0",
        "GT5P_PRESENT_PROF=0", "RSX_DRAWPROF=0", "RSX_REPLAYPROF=0",
        *extra_game_env,
    ]
    r = subprocess.run(cmd, cwd=str(ROOT), env=e_race, capture_output=True, text=True, timeout=360)
    if r.returncode != 0:
        raise RuntimeError(f"v211 PGO race failed (exit={r.returncode}):\n{r.stderr[-600:]}")
    raws = sorted(profraw_dir.glob("*.profraw"))
    if not raws:
        raise RuntimeError(f"No .profraw files produced in {profraw_dir}")
    print(f"[retrain] v211 collected {len(raws)} .profraw file(s)", flush=True)
    return raws


def retrain_one(target: str, stage: Path, rt_dir: Path, src_root: Path, rc_dir: Path, base_prof: Path, env: dict, settle_s: int, extra_game_env: list[str]) -> dict:
    t0 = time.time()
    gen_dir = stage / f"gen_{target}"
    use_dir = stage / f"use_{target}"
    bin_dir = stage / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    stage_dlls(bin_dir)

    gen_exe = gen_dir / ("gt5_gen.exe" if target == "v104" else "gt5_211_gen.exe")
    out_exe = bin_dir / ("gt5.exe" if target == "v104" else "gt5_211.exe")
    profraw_dir = stage / f"profraw_{target[1:]}"
    merged_prof = stage / f"gt5_{target}_merged.profdata"
    use_log = stage / f"pgo_build_{target}.log"

    print(f"\n=== Retraining {target} in {stage} ===", flush=True)
    with open(stage / f"pgo_gen_{target}.log", "w", encoding="utf-8") as lf:
        gen_rt_lib = compile_and_link("gen", target, rt_dir, src_root, rc_dir, gen_dir, gen_exe, profraw_dir, env, lf)

    if target == "v104":
        raws = train_v104(stage, rt_dir, gen_exe, gen_rt_lib, env, settle_s, extra_game_env)
    else:
        raws = train_v211(stage, gen_exe, env, settle_s, extra_game_env)

    # Merge fresh profraws + existing base profdata
    print(f"[retrain] merging {len(raws)} profraw(s) + base {base_prof.name} -> {merged_prof.name}...", flush=True)
    merge_cmd = [LLVM_PROFDATA, "merge", "-output", str(merged_prof), *[str(p) for p in raws]]
    if base_prof.is_file():
        merge_cmd.append(str(base_prof))
    subprocess.run(merge_cmd, check=True)

    # Optimize build with full PGO diagnostics logged
    print(f"[retrain] compiling optimized {out_exe.name} with {merged_prof.name}...", flush=True)
    with open(use_log, "w", encoding="utf-8") as lf:
        use_rt_lib = compile_and_link("use", target, rt_dir, src_root, rc_dir, use_dir, out_exe, merged_prof, env, lf)

    # Also build rsx_replay_bench_clean.exe + b0_mfc_golden.exe for v104
    if target == "v104":
        run_capture([
            CLANG, "/nologo", "/O2", "/MD", "/EHsc",
            f"/I{rt_dir}", f"/I{rt_dir / 'include'}", f"/I{rt_dir / 'libs' / 'video'}",
            f"/I{rt_dir / 'runtime' / 'memory'}", f"/I{rt_dir / 'runtime' / 'ppu'}",
            str(ROOT / "scripts" / "bench" / "rsx_replay_bench.cpp"),
            f"/Fe:{bin_dir / 'rsx_replay_bench_clean.exe'}", f"/Fo{use_dir}\\",
            str(use_rt_lib),
            "d3d12.lib", "dxgi.lib", "dxguid.lib", "d3dcompiler.lib",
            "user32.lib", "gdi32.lib", "ws2_32.lib", "winmm.lib",
            "advapi32.lib", "ole32.lib", "bcrypt.lib",
        ], env)
        run_capture([
            CLANG, "/nologo", "/O2", "/MD", "/EHsc",
            f"/I{rt_dir}", f"/I{rt_dir / 'include'}", f"/I{rt_dir / 'runtime' / 'spu'}",
            str(ROOT / "scripts" / "test" / "b0_mfc_golden.cpp"),
            f"/Fe:{bin_dir / 'b0_mfc_golden.exe'}", f"/Fo{use_dir}\\",
            str(use_rt_lib),
            "ws2_32.lib", "winmm.lib", "advapi32.lib", "ole32.lib", "bcrypt.lib",
            "user32.lib", "gdi32.lib", "d3d12.lib", "dxgi.lib", "dxguid.lib", "d3dcompiler.lib",
        ], env)

    # Copy pgo_build.log beside bin/ so release_gate.py auto-discovers it
    shutil.copy2(use_log, bin_dir / "pgo_build.log")

    stats = analyze_pgo_log(use_log.read_text(encoding="utf-8", errors="replace"))
    stats["elapsed_s"] = round(time.time() - t0, 1)
    stats["out_exe"] = str(out_exe)
    stats["profdata"] = str(merged_prof)
    stats["pgo_log"] = str(use_log)
    print(
        f"[retrain] DONE {target} in {stats['elapsed_s']}s | "
        f"hash_mismatch={stats['hash_mismatch_count']} no_prof={stats['no_profile_count']} "
        f"hot_stale={len(stats['hot_stale_or_missing'])}",
        flush=True,
    )
    return stats


def main() -> int:
    ap = argparse.ArgumentParser(description="Automated PGO retrain + optimize build for GT5")
    ap.add_argument("--stage", type=Path, required=True, help="Isolated output directory (e.g. D:\\pt5-040-pgo-test)")
    ap.add_argument("--runtime", type=Path, required=True, help="Isolated ps3recomp runtime directory")
    ap.add_argument("--src-root", type=Path, default=ROOT, help="GT5 source checkout (default: current repo)")
    ap.add_argument("--target", choices=("v104", "v211", "both"), default="both")
    ap.add_argument("--settle", type=int, default=10, help="Race training settle seconds (default: 10)")
    ap.add_argument("--game-env", action="append", default=[], help="Extra NAME=VALUE passed to training race")
    args = ap.parse_args()

    args.stage.mkdir(parents=True, exist_ok=True)
    env = vcenv()
    summary = {}
    if args.target in ("v104", "both"):
        summary["v104"] = retrain_one(
            "v104", args.stage, args.runtime, args.src_root, DEFAULT_RC_104,
            DEFAULT_RC_104 / "pgo" / "gt5-5a11926f9d33.profdata", env, args.settle, args.game_env,
        )
    if args.target in ("v211", "both"):
        summary["v211"] = retrain_one(
            "v211", args.stage, args.runtime, args.src_root, DEFAULT_RC_211,
            DEFAULT_RC_211 / "pgo" / "gt5-7cd57d651637.profdata", env, args.settle, args.game_env,
        )
    (args.stage / "retrain_summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
