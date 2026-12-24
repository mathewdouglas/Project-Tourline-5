#!/usr/bin/env python3
"""Fast persistent incremental PGO build & Monza screening tool for dev perf work.

Reuses an existing PGO build directory (e.g. D:\\pt5-release\\061-perf\\rc-104 and
rc-211) where the 381 MB of unchanged PPU chunks (ppu_recomp_*.cpp.obj, 85% of
clean compile time) are already built. Syncs only content-changed files from the
working checkout and ../ps3recomp-tourline5 (preserving mtimes of unchanged files
so Ninja never recompiles untouched PPU TUs), incrementally builds gt5/gt5_211 in
~15-90s, and optionally runs a fast n=1 (or n=3) Monza screen via release_gate.py.

Examples:
    # Incremental rebuild of 2.11 only (~15-60s)
    python scripts/dev_bench.py --target 211 --build

    # Re-run SPU post-lift passes, rebuild 2.11, and run 1x Monza 2.11 screen (~3m)
    python scripts/dev_bench.py --target 211 --relift-spu --build --screen

    # Rebuild both 01.04 & 02.11 and screen Monza on both (~6m)
    python scripts/dev_bench.py --target both --build --screen

    # Quick A/B env-var test on existing 2.11 exe without rebuilding
    python scripts/dev_bench.py --target 211 --screen --extra-env GT5P_SPU_W6_AVX2=0
"""
from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_RT = ROOT.parent / "ps3recomp-tourline5"
DEFAULT_STAGE = Path(r"D:\pt5-release\061-perf")
VCVARS = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
LLVM_BIN = r"C:\Program Files\LLVM\bin"

SPU_POST_LIFT = (
    "spu_native_patch.py",
    "spu_regpromo.py",
    "spu_region.py",
    "spu_ib_direct.py",
    "spu_w6_merge.py",
    "spu_selfloop.py",
    "spu_pm_chain.py",
)

SYNC_SRC_DIRS = ("src", "config", "scripts")
SYNC_SRC_FILES = ("CMakeLists.txt",)
RT_SKIP_DIRS = {".git", "build", "tests", "__pycache__"}


def sha256_bytes(p: Path) -> bytes:
    return hashlib.sha256(p.read_bytes()).digest()


def sync_file(src: Path, dst: Path) -> bool:
    if dst.is_file() and src.stat().st_size == dst.stat().st_size and sha256_bytes(src) == sha256_bytes(dst):
        return False
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)
    return True


def sync_tree(src_root: Path, dst_root: Path, skip_dirs: set[str] | None = None) -> int:
    changed = 0
    skip_dirs = skip_dirs or set()
    for dirpath, dirnames, filenames in os.walk(src_root):
        dirnames[:] = [d for d in dirnames if d not in skip_dirs]
        rel = Path(dirpath).relative_to(src_root)
        for fn in filenames:
            if fn.endswith((".pyc", ".pyo", ".orig")):
                continue
            sp = Path(dirpath) / fn
            dp = dst_root / rel / fn
            if sync_file(sp, dp):
                changed += 1
    return changed


def clean_env() -> dict[str, str]:
    env = {
        k: v for k, v in os.environ.items()
        if not k.startswith(("GT5P_", "RSX_", "SPU_", "PS3_", "PAD_", "VT_API_KEY", "PS3RECOMP_"))
    }
    parts = [p for p in env.get("PATH", "").split(";") if "WindowsApps" not in p]
    if LLVM_BIN not in parts:
        parts.insert(0, LLVM_BIN)
    env["PATH"] = ";".join(parts)
    return env


def sync_stage(v: str, stage: Path, rt_src: Path) -> tuple[int, int]:
    rc = stage / f"rc-{v}"
    dst_src = rc / "src"
    dst_rt = rc / "ps3recomp"
    if not (dst_src / "build" / "build.ninja").is_file():
        sys.exit(f"[dev_bench] missing persistent build dir: {dst_src / 'build' / 'build.ninja'}")

    n_src = 0
    for f in SYNC_SRC_FILES:
        if (ROOT / f).is_file() and sync_file(ROOT / f, dst_src / f):
            n_src += 1
    for d in SYNC_SRC_DIRS:
        if (ROOT / d).is_dir():
            n_src += sync_tree(ROOT / d, dst_src / d, skip_dirs={"__pycache__", "gen"})
    n_rt = sync_tree(rt_src, dst_rt, skip_dirs=RT_SKIP_DIRS)
    return n_src, n_rt


def relift_spu(v: str, stage: Path) -> None:
    rc = stage / f"rc-{v}"
    wd = rc / "src"
    rt = rc / "ps3recomp"
    env = clean_env()
    env["GT5P_TARGET"] = f"BCUS98114-v{v}"
    env["PS3RECOMP_DIR"] = str(rt)

    # Restore clean pre-patch SPU sources or re-lift SPU only (never touches ppu_recomp*.cpp!)
    t0 = time.time()
    print(f"[dev_bench] rc-{v}: re-lifting SPU jobs + SPU POST_LIFT (PPU untouched)...", flush=True)
    # Snapshot existing SPU files so unchanged SPU TUs keep their mtime after relift+postlift!
    spu_dir = wd / "generated" / "spu_lifted"
    prev_blobs = {}
    if spu_dir.is_dir():
        for p in spu_dir.glob("*/spu_recomp.c"):
            prev_blobs[p] = (p.stat().st_mtime, p.read_bytes())
        for bak in spu_dir.glob("*/*.orig"):
            bak.unlink()

    subprocess.run([sys.executable, "-u", "scripts/lift_spu_jobs.py"], cwd=wd, env=env, check=True)
    for script in SPU_POST_LIFT:
        subprocess.run([sys.executable, "-u", f"scripts/{script}"], cwd=wd, env=env, check=True)

    restored = changed = 0
    for p, (old_mtime, old_bytes) in prev_blobs.items():
        if p.is_file() and p.read_bytes() == old_bytes:
            os.utime(p, (old_mtime, old_mtime))
            restored += 1
        else:
            changed += 1
    print(f"[dev_bench] rc-{v}: SPU relift done in {time.time() - t0:.1f}s ({changed} changed, {restored} unchanged mtimes preserved)", flush=True)


def incremental_build(v: str, stage: Path, jobs: int) -> Path:
    rc = stage / f"rc-{v}"
    wd = rc / "src"
    bld = wd / "build"
    exe = bld / ("gt5.exe" if v == "104" else "gt5_211.exe")
    env = clean_env()
    t0 = time.time()
    bat = rc / "_dev_inc_build.cmd"
    bat.write_text(
        f'@echo off\n'
        f'call "{VCVARS}" >nul || exit /b 1\n'
        f'cmake --build "{bld}" --target gt5p --parallel {jobs} || exit /b 1\n',
        encoding="ascii",
    )
    print(f"[dev_bench] rc-{v}: incremental Ninja build (--parallel {jobs})...", flush=True)
    r = subprocess.run(["cmd.exe", "/d", "/c", str(bat)], cwd=wd, env=env)
    if r.returncode != 0:
        sys.exit(r.returncode)
    print(f"[dev_bench] rc-{v}: built {exe} in {time.time() - t0:.1f}s", flush=True)
    return exe


def run_screen(scenes: list[str], stage: Path, n: int, extra_env: list[str]) -> None:
    sys.path.insert(0, str(ROOT / "scripts" / "test"))
    import release_gate as rg

    env_file = Path(r"D:\pt5-release\0.5.1-training-104.env")
    if env_file.is_file():
        for line in env_file.read_text().splitlines():
            if "=" in line and not line.strip().startswith("#"):
                k, val = line.split("=", 1)
                os.environ.setdefault(k.strip(), val.strip())

    out_dir = stage / "dev_screen"
    out_dir.mkdir(parents=True, exist_ok=True)
    exe104 = stage / "rc-104" / "src" / "build" / "gt5.exe"
    exe211 = stage / "rc-211" / "src" / "build" / "gt5_211.exe"

    print(f"\n=== DEV SCREEN (n={n}, scenes={','.join(scenes)}, extra={extra_env or 'shipping defaults'}) ===", flush=True)
    results = []
    for scene in scenes:
        exe = exe211 if scene.endswith("_211") else exe104
        if not exe.is_file():
            sys.exit(f"[dev_bench] missing {exe}")
        runs = []
        for i in range(1, n + 1):
            tag = f"dev-{scene}-r{i}"
            csv_out = out_dir / f"{tag}.csv"
            m = rg.run_scene_once(scene, exe, tag, csv_out, out_dir, extra_kv=extra_env or None)
            runs.append(m)
            print(
                f"  {scene} r{i}: FPS={m['fps']:.2f} wa={m['wa_mean']:.2f}/{m['wa_p999']:.2f} "
                f"ws={m['ws_mean']:.2f} gpu={m['gpu_mean']:.2f} qpc>25={m['qpc_gt25']} "
                f"drop={m['drops']} disj={m['disjoints']}",
                flush=True,
            )
        avg_fps = sum(r["fps"] for r in runs) / len(runs)
        avg_wa = sum(r["wa_mean"] for r in runs) / len(runs)
        avg_ws = sum(r["ws_mean"] for r in runs) / len(runs)
        avg_qpc = sum(r["qpc_gt25"] for r in runs) / len(runs)
        results.append((scene, avg_fps, avg_wa, avg_ws, avg_qpc))

    print("\n--- DEV SCREEN SUMMARY ---")
    print("| Scene | FPS | wa_mean | ws_mean | QPC>25/run |")
    print("|---|---:|---:|---:|---:|")
    for scene, fps, wa, ws, qpc in results:
        print(f"| {scene} | {fps:.2f} | {wa:.2f} | {ws:.2f} | {qpc:.1f} |")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--target", choices=("104", "211", "both"), default="211")
    ap.add_argument("--stage", type=Path, default=DEFAULT_STAGE, help="Persistent PGO stage dir (default D:\\pt5-release\\061-perf)")
    ap.add_argument("--runtime", type=Path, default=DEFAULT_RT, help="Local ps3recomp-tourline5 directory")
    ap.add_argument("--jobs", type=int, default=8, help="Ninja parallel jobs (safe at 8+ when PPU is cached)")
    ap.add_argument("--no-sync", action="store_true", help="Skip syncing worktree/runtime edits into stage")
    ap.add_argument("--relift-spu", action="store_true", help="Re-lift SPU + run SPU POST_LIFT without touching PPU")
    ap.add_argument("--build", action="store_true", help="Run incremental Ninja build")
    ap.add_argument("--screen", action="store_true", help="Run fast Monza live screen")
    ap.add_argument("--scenes", help="Comma-separated scenes for --screen (default matches --target)")
    ap.add_argument("--n", type=int, default=1, help="Runs per scene for --screen (default 1)")
    ap.add_argument("--extra-env", action="append", default=[], help="Extra KEY=VAL passed to gt5boot (repeatable)")
    args = ap.parse_args()

    targets = ["104", "211"] if args.target == "both" else [args.target]
    for v in targets:
        if not args.no_sync and (args.build or args.relift_spu):
            t0 = time.time()
            ns, nr = sync_stage(v, args.stage, args.runtime)
            print(f"[dev_bench] rc-{v}: synced {ns} src + {nr} runtime changed files in {time.time() - t0:.1f}s", flush=True)
        if args.relift_spu:
            relift_spu(v, args.stage)
        if args.build:
            incremental_build(v, args.stage, args.jobs)

    if args.screen:
        if args.scenes:
            scenes = [s.strip() for s in args.scenes.split(",") if s.strip()]
        else:
            scenes = [f"monza_{v}" for v in targets]
        run_screen(scenes, args.stage, args.n, args.extra_env)

    return 0


if __name__ == "__main__":
    sys.exit(main())
