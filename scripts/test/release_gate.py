#!/usr/bin/env python3
"""
Per-release acceptance & regression gate for Gran Turismo 5 (0.4.0+).

One-command verification (exits 0 on PASS, non-zero on ANY failure):
  1. Offline replay digest == 0x97FC2E5D8F8F2BC4 (60-frame Monza capture).
  2. Per-frame backbuffer hash over all 600 frames == recorded value.
  3. B0 MFC golden test (8,000 mid-race W6+W4 ops, 0 mismatches, shipping defaults).
  4. 3-scene live perf suite (interleaved n>=3 per arm when --baseline-exe is
     provided, or n>=3 vs stored clean baseline in config/release-gate-baseline.json):
       - monza_104  : 01.04 crowded Monza (SLS Car 37, 2-12 s)
       - solo_tt_104: 01.04 solo Time Trial (High Speed Ring, 2-12 s)
       - monza_211  : 2.11 crowded Monza (Tab 1 Track 2 Car 10, 2-12 s)
     Fails on any hash/golden mismatch, DXGI disjoint error, run failure, or
     FPS regression > 3.0% vs baseline.
     Then one Monza race per engine the way PCs with four or fewer logical CPUs
     draw (RSX_FRAMES_IN_FLIGHT=1): it must reach its end. 0.8.7 hung the
     graphics card there and no gate saw it.
  5. Optional --low-core lanes (4c/8t, 4c/4t, 4c/4t + 30 FPS cap).
  6. Optional --soak lane: long races at 1x speed (default 120 min each on
     solo_tt_104, monza_104 and monza_211). Fails on a crash, a hang (no
     present for --soak-max-gap-ms, or a [stall] report), a race clock off
     1x, or growth between the first and last windows in frame time, the
     present queue (the input-lag proxy) or the process working set.
     Monza races end by themselves (about 63 min), so their soaks are capped
     at 55 min and anything after the race end (the replay) is not scored.

Usage:
  python scripts/test/release_gate.py
  python scripts/test/release_gate.py --baseline-exe D:/pt5-replay/bin/gt5_base.exe --n 3
  python scripts/test/release_gate.py --record-baseline --n 3
  python scripts/test/release_gate.py --soak-only --soak-minutes 120
"""
from __future__ import annotations

import argparse
import csv
import ctypes
import datetime as dt
import hashlib
import json
import math
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BASELINE_JSON = REPO_ROOT / "config" / "release-gate-baseline.json"
DEFAULT_EXE_104 = REPO_ROOT / "build" / "gt5.exe"
DEFAULT_EXE_211 = Path(r"D:\pt5-replay\bin\gt5_211_clean.exe")
DEFAULT_REPLAY_BENCH = Path(r"D:\pt5-replay\bin\rsx_replay_bench_clean.exe")
DEFAULT_B0_GOLDEN = Path(r"D:\pt5-replay\bin\b0_mfc_golden.exe")
DEFAULT_B0_TRACE = Path(r"D:\pt5-replay\b0\w6w4_midrace.bin")
DEFAULT_CAP_60 = Path(r"D:\pt5-replay\monza-v104-sls-2-12")
DEFAULT_CAP_600 = Path(r"D:\pt5-replay\monza-v104-sls-600f")
DEFAULT_STAGE_211 = Path(r"D:\pt5-release\bench-775e252-monza")
DEFAULT_SEED_104 = DEFAULT_STAGE_211 / "v104" / "save-seed" / "00000001"
DEFAULT_OUT_DIR = Path(r"D:\pt5-replay\r_gate")

EXPECTED_DIGEST_60 = "0x97FC2E5D8F8F2BC4"
MAX_FPS_DROP_PCT = 3.0
DEFAULT_MAX_PGO_STALE = 5
SOAK_SCENES = ("solo_tt_104", "monza_104", "monza_211")
SOAK_MIN_FREE_DISK_GB = 15.0
SOAK_MIN_FREE_COMMIT_GB = 8.0
# Arcade races end by themselves: Monza with Cross held ends after about 63 min
# of race clock (0.5.0 soaks, both engines), then the replay plays at 30 FPS.
# Their soaks are capped below that and cut at the race end; Time Trial runs
# on (its clock may reset per lap, so no race-end cut there).
SOAK_SCENE_MAX_MIN = {"monza_104": 55.0, "monza_211": 55.0}
SOAK_RACE_END_SCENES = ("monza_104", "monza_211")
SOAK_RACE_END_DROP_MS = 60_000.0   # race clock falls back by more than this
SOAK_RACE_END_RUN = 3600           # after at least this many advancing frames
PGO_HOT_FUNCS = (
    "gcm_rsx_process_fifo",
    "rsx_process_method",
    "render_frame_sync",
    "render_frame_body_inner",
    "vp_record_cb",
    "spurs_pool_dispatch",
    "spurs_pool_lane",
    "spurs_group_join",
    "spu_wrch",
    "spu_rdch",
)


def check_pgo_log(pgo_log: Path | None, exe_path: Path, max_stale: int) -> tuple[bool, dict]:
    """Parse PGO build/link output and fail if stale/unmatched hot functions exceed threshold."""
    if pgo_log is None:
        for cand in (exe_path.parent / "pgo_build.log", exe_path.parent.parent / "pgo_build.log"):
            if cand.is_file():
                pgo_log = cand
                break
    if pgo_log is None or not pgo_log.is_file():
        print("[Gate 0] PGO stale guard: SKIP (no --pgo-log or pgo_build.log beside exe)", flush=True)
        return True, {"checked": False, "log": None}

    text = pgo_log.read_text(encoding="utf-8", errors="replace")
    hash_mismatches = re.findall(r"function control flow change detected \(hash mismatch\)\s+(\S+)", text, re.I)
    no_prof = re.findall(r"no profile data available for function\s+'?([^'\s]+)'?", text, re.I)
    hot_bad = sorted({fn for fn in (hash_mismatches + no_prof) if any(h in fn for h in PGO_HOT_FUNCS)})
    n_stale = len(hash_mismatches)
    ok = (n_stale <= max_stale) and (len(hot_bad) == 0)
    status = "PASS" if ok else "FAIL"
    if ok and n_stale > 0:
        status = "PASS (WARN)"
    print(
        f"[Gate 0] PGO stale guard ({pgo_log.name}): hash_mismatch={n_stale} (limit {max_stale}), "
        f"no_profile={len(no_prof)}, hot_stale={len(hot_bad)} {hot_bad if hot_bad else ''} -> {status}",
        flush=True,
    )
    return ok, {
        "checked": True,
        "log": str(pgo_log),
        "hash_mismatch_count": n_stale,
        "no_profile_count": len(no_prof),
        "hot_stale_or_missing": hot_bad,
        "max_stale_limit": max_stale,
        "ok": ok,
    }


def pct(vals: list[float], p: float) -> float:
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = min(len(s) - 1, max(0, int(math.ceil(p / 100.0 * len(s))) - 1))
    return s[idx]


def build_solo_tt_pad_hold(throttle_ms: int = 60000) -> str:
    """Arcade -> Time Trial (1x RIGHT) -> High Speed Ring -> first car -> AT -> start."""
    parts = [f"@installed00.dat+{t}-{t+300}!MusicDecode:CROSS" for t in range(8000, 300001, 5000)]
    parts.append("@MusicDecode+5000-5100:RIGHT")
    parts.extend(f"@MusicDecode+{t}-{t+200}!Arcade:CROSS" for t in range(7000, 60001, 3000))
    parts.append("@Arcade+3000-3150:RIGHT")
    parts.extend(f"@Arcade+{t}-{t+200}!RaceLoad:CROSS" for t in range(5000, 80001, 3000))
    parts.extend(f"@RaceLoad+{t}-{t+200}!RaceStart:CROSS" for t in range(15000, 150001, 3000))
    parts.append(f"@RaceStart+0-{int(throttle_ms)}:CROSS")
    return ",".join(parts)


def restore_seed_104() -> None:
    dst = REPO_ROOT / "dev_hdd0" / "home" / "00000001"
    if DEFAULT_SEED_104.exists() and dst.exists():
        for item in DEFAULT_SEED_104.iterdir():
            target = dst / item.name
            if item.is_dir():
                shutil.copytree(item, target, dirs_exist_ok=True)
            else:
                shutil.copy2(item, target)


def restore_seed_211(stage: Path) -> None:
    src = stage / "v211" / "save-seed"
    dst = stage / "v211" / "root" / "gamedata" / "dev_hdd0" / "home"
    r = subprocess.run(
        ["robocopy.exe", str(src), str(dst), "/MIR", "/XJ", "/R:0", "/W:0",
         "/NFL", "/NDL", "/NJH", "/NJS", "/NP"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    if r.returncode >= 8:
        raise RuntimeError(f"2.11 save-seed restore failed (robocopy exit={r.returncode})")


def parse_frame_csv(csv_path: Path, win_start_ms: float = 2000.0, win_end_ms: float = 12000.0) -> dict:
    with open(csv_path, "r", newline="", encoding="utf-8", errors="replace") as f:
        rows = [r for r in csv.DictReader(f) if r.get("clock_ms") not in (None, "") and r.get("present_ret_qpc_ms") not in (None, "")]
    if not rows:
        raise RuntimeError(f"Empty frame CSV: {csv_path}")

    # Extract the longest monotonic race-clock segment (filters out boot garbage & pre-race countdown)
    segs: list[list[dict]] = []
    cur: list[dict] = []
    prev_c = -1.0
    for r in rows:
        c = float(r["clock_ms"])
        if 0.0 < c < 1_000_000.0 and (c >= prev_c or not cur):
            cur.append(r)
            prev_c = c
        else:
            if cur:
                segs.append(cur)
            cur = [r] if (0.0 < c < 1_000_000.0) else []
            prev_c = c if (0.0 < c < 1_000_000.0) else -1.0
    if cur:
        segs.append(cur)
    if not segs:
        raise RuntimeError(f"No valid race-clock segment in {csv_path}")

    seg = max(segs, key=len)
    win = [r for r in seg if win_start_ms <= float(r["clock_ms"]) <= win_end_ms]
    if len(win) < 50:
        raise RuntimeError(f"Too few frames ({len(win)}) in {win_start_ms}-{win_end_ms} ms window of {csv_path}")

    qpc = [float(r["present_ret_qpc_ms"]) for r in win]
    dts = [qpc[i] - qpc[i - 1] for i in range(1, len(qpc))]
    span_s = (qpc[-1] - qpc[0]) / 1000.0
    clk_span_s = (float(win[-1]["clock_ms"]) - float(win[0]["clock_ms"])) / 1000.0
    clk_ratio = clk_span_s / span_s if span_s > 0 else 0.0
    fps = (len(win) - 1) / span_s if span_s > 0 else 0.0
    qpc_gt25 = sum(1 for d in dts if d > 25.0)
    qpc_gt33_4 = sum(1 for d in dts if d > 33.4)
    pct_gt33_4 = (100.0 * qpc_gt33_4 / len(dts)) if dts else 0.0

    p0 = int(win[0]["dxgi_present_cnt"])
    p1 = int(win[-1]["dxgi_present_cnt"])
    dropped = max(0, (len(win) - 1) - (p1 - p0))
    disjoint = sum(1 for r in win if int(r["dxgi_hr"], 0) != 0)

    return {
        "frames": len(win),
        "clock_start_s": float(win[0]["clock_ms"]) / 1000.0,
        "clock_end_s": float(win[-1]["clock_ms"]) / 1000.0,
        "clock_ratio": clk_ratio,
        "fps": fps,
        "wa_vals": [float(r["walker_active_ms"]) for r in win],
        "ws_vals": [float(r["walker_wait_spu_ms"]) for r in win],
        "rw_vals": [float(r["replay_work_ms"]) for r in win],
        "gpu_vals": [float(r["gpu_ms"]) for r in win],
        "qpc_gt25": qpc_gt25,
        "qpc_gt33_4": qpc_gt33_4,
        "pct_gt33_4": pct_gt33_4,
        "p99_dt_ms": pct(dts, 99.0),
        "dropped": dropped,
        "disjoint": disjoint,
    }


def aggregate_runs(runs: list[dict]) -> dict:
    wa = [v for r in runs for v in r["wa_vals"]]
    ws = [v for r in runs for v in r["ws_vals"]]
    rw = [v for r in runs for v in r["rw_vals"]]
    gp = [v for r in runs for v in r["gpu_vals"]]
    return {
        "n_runs": len(runs),
        "frames_total": sum(r["frames"] for r in runs),
        "per_run_fps": [round(r["fps"], 3) for r in runs],
        "fps_mean": round(statistics.mean(r["fps"] for r in runs), 3),
        "walker_active_mean_ms": round(statistics.mean(wa), 3),
        "walker_active_p999_ms": round(pct(wa, 99.9), 3),
        "walker_wait_spu_mean_ms": round(statistics.mean(ws), 3),
        "walker_wait_spu_p999_ms": round(pct(ws, 99.9), 3),
        "replay_work_mean_ms": round(statistics.mean(rw), 3),
        "replay_work_p999_ms": round(pct(rw, 99.9), 3),
        "gpu_mean_ms": round(statistics.mean(gp), 3),
        "qpc_gt25_total": sum(r["qpc_gt25"] for r in runs),
        "qpc_gt25_per_run": round(statistics.mean(r["qpc_gt25"] for r in runs), 2),
        "dropped_total": sum(r["dropped"] for r in runs),
        "disjoint_total": sum(r["disjoint"] for r in runs),
    }


def check_one_frame_mode(scene: str, exe: Path, out_dir: Path, run=None) -> tuple[bool, str]:
    """One race with RSX_FRAMES_IN_FLIGHT=1, src/main.cpp's default with four or fewer logical CPUs.
    Not a speed test: it passes when the race clock runs through the window without a device error."""
    csv_out = out_dir / f"{scene}_one_frame.csv"
    csv_out.unlink(missing_ok=True)   # never score an older run's file
    try:
        m = (run or run_scene_once)(scene, exe, f"rg-{scene}-oneframe", csv_out, out_dir, extra_kv=["RSX_FRAMES_IN_FLIGHT=1"])
    except (RuntimeError, OSError, ValueError, subprocess.TimeoutExpired) as e:
        return False, f"the race did not run: {str(e)[:300]}"
    ok = m["disjoint"] == 0 and m["clock_end_s"] >= 11.0
    return ok, f"FPS={m['fps']:.2f} clock to {m['clock_end_s']:.1f}s disjoint={m['disjoint']}"


SCAN_KV = ["RSX_RACE_PREDICT=1", "GT5P_DISC_PAIRS=0"]
MIN_SCANNED_FILES = 12   # a crowded Monza start reads 16 cars and the track; the crash of #137 was at the 11th


def check_scan_mode(scene: str, exe: Path, out_dir: Path, run=None, log: Path | None = None) -> tuple[bool, str]:
    """One race with the scan of the race's files on, as with a graphics driver that builds pipelines slowly
    (0.8.7 to 0.8.10 crashed there, #135 and #137; no test PC is that slow, so nothing ever ran it).
    Not a speed test: the files must have been scanned and the race clock must run through the window."""
    tag = f"rg-{scene}-scan"
    csv_out = out_dir / f"{scene}_scan.csv"
    # 02.11 runs the staged harness, which logs beside itself. Its shader cache needs the disc's catalog.
    log = log or (DEFAULT_STAGE_211 / "harness" if scene == "monza_211" else REPO_ROOT) / "scratch" / "pv" / f"{tag}.err"
    for old in (csv_out, log):
        old.unlink(missing_ok=True)   # never score an older run's file
    try:
        m = (run or run_scene_once)(scene, exe, tag, csv_out, out_dir, extra_kv=SCAN_KV)
    except (RuntimeError, OSError, ValueError, subprocess.TimeoutExpired) as e:
        return False, f"the race did not run: {str(e)[:300]}"
    text = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
    files = text.count("[race-predict-scan] #")
    why = "" if files else next((f" ({l.strip()})" for l in text.splitlines() if "[race-predict] disabled" in l), "")
    ok = files >= MIN_SCANNED_FILES and m["disjoint"] == 0 and m["clock_end_s"] >= 11.0
    return ok, (f"files scanned={files} (min {MIN_SCANNED_FILES}){why} FPS={m['fps']:.2f} "
                f"clock to {m['clock_end_s']:.1f}s disjoint={m['disjoint']}")


# The game's AI drives the player's car in the crowded Monza scenes, so it stays
# in the pack. main() turns this off when a build or a stored baseline in the
# comparison is older than the AI driver: a lone car draws far less.
AI_DRIVER = True


def has_ai_driver(exe: Path) -> bool:
    return b"GT5P_AI_DRIVER" in exe.read_bytes()


def run_scene_once(scene: str, exe: Path, tag: str, csv_out: Path, out_dir: Path, timeout_s: int = 360,
                   extra_kv: list[str] | None = None, settle_s: int | None = None, gap_s: int | None = None,
                   throttle_ms: int | None = None, parse: bool = True) -> dict:
    """One driven boot. settle_s/gap_s override gt5boot's -Settle/-Gap,
    throttle_ms holds Cross that long from RaceStart (soak), and parse=False
    returns the process result instead of the 2-12 s metrics."""
    t0 = time.time()
    env = os.environ.copy()
    # Shipping defaults: ensure no diagnostic/override env vars leak in
    for k in (
        "SPU_MFC_FAST", "SPU_MFC_FAST_GET", "SPU_MFC_FAST_PUT", "SPU_MFC_FAST_TAG",
        "SPURS_LANE_CYC", "RSX_STEP_I", "RSX_PREPASS_KEYFIX", "RSX_PREPASS_NOPSO",
        "RSX_PSO_LAST_FAST", "RSX_FPLK_CONTENT", "RSX_SRV_FAST",
    ):
        env.pop(k, None)
    if throttle_ms is not None:
        # A soak is at 1x: no inherited game-speed override.
        for k in ("GT5P_GAME_SPEED", "GT5P_GAME_SPEED_AT"):
            env.pop(k, None)

    if scene == "monza_104":
        restore_seed_104()
        cmd = [
            "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
            str(REPO_ROOT / "scripts" / "test" / "gt5boot.ps1"),
            "-Tag", tag, "-Monza", "-Settle", "14", "-Exe", str(exe),
            "RSX_CLOCK_EA=0x421850BC", f"RSX_FRAME_CSV={csv_out}",
            "RSX_PRESENT_SYNC=0", "RSX_VRR=0", "RSX_FG=0", "RSX_GPU_TIME=1",
            "GT5P_PRESENT_PROF=0", "RSX_DRAWPROF=0", "RSX_REPLAYPROF=0",
        ]
    elif scene == "solo_tt_104":
        restore_seed_104()
        hold = build_solo_tt_pad_hold(throttle_ms or 60000)
        cmd = [
            "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
            str(REPO_ROOT / "scripts" / "test" / "gt5boot.ps1"),
            "-Tag", tag, "-Route", "race", "-FrameTest", "-SampleDelay", "2", "-Settle", "14",
            "-Exe", str(exe),
            f"PAD_HOLD={hold}",
            "RSX_CLOCK_EA=0x421850BC", f"RSX_FRAME_CSV={csv_out}",
            "RSX_PRESENT_SYNC=0", "RSX_VRR=0", "RSX_FG=0", "RSX_GPU_TIME=1",
            "GT5P_PRESENT_PROF=0", "RSX_DRAWPROF=0", "RSX_REPLAYPROF=0",
        ]
    elif scene == "monza_211":
        stage = DEFAULT_STAGE_211
        data = stage / "v211"
        sc211 = out_dir / "v211_shadercache"
        sc211.mkdir(parents=True, exist_ok=True)
        if not any(sc211.iterdir()):   # not one file by name: the copied folder may lack it, and the warm race asks too
            src_sc = Path(r"D:\pt5-replay\s6\v211_shadercache")
            if not src_sc.exists():
                src_sc = data / "shadercache"
            if src_sc.exists():
                shutil.copytree(src_sc, sc211, dirs_exist_ok=True)
                # The copy is old and lacks most race pipelines: the first race on it draws with stand-in shaders at
                # about 50 FPS, with every engine. A player's folder is prepared before the first race and does not
                # do this (progress, 2026-12-30), so one race goes first and is not counted.
                print("  monza_211: a new shader folder, so one race first that does not count", flush=True)
                run_scene_once(scene, exe, f"{tag}-warm", csv_out.with_name(csv_out.stem + "_warm.csv"), out_dir, parse=False)
        disc_val = (stage / "disc.env").read_text(encoding="utf-8").strip()
        if disc_val.startswith("GT5P_GAME_DIR="):
            disc_val = disc_val[len("GT5P_GAME_DIR="):]
        env["GT5P_GAME_DIR"] = disc_val
        screens211 = (stage / "screens211.txt").read_text(encoding="utf-8").strip()
        root211 = str(data / "root").replace("\\", "/")
        sc211s = str(sc211).replace("\\", "/")
        restore_seed_211(stage)
        cmd = [
            "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
            str(stage / "harness" / "scripts" / "test" / "gt5boot.ps1"),
            "-Tag", tag, "-Exe", str(exe),
            "-Route", "race", "-Tab", "1", "-Track", "2", "-Car", "10",
            "-Settle", "16", "-Gap", "23", "-SampleDelay", "2",
            f"GT5P_ROOT={root211}", f"PS3_VFS_ROOT={root211}",
            f"RSX_SHADER_CACHE={sc211s}", f"PAD_MILESTONE_FILES={screens211}",
            # The staged harness predates these defaults in gt5boot.ps1: no disc
            # shader pass before start (0.6.3) and no mouse pointer (0.6.2).
            "GT5P_DISC_SHADERS=0", "GT5P_MOUSE_POINTER=0",
            "RSX_CLOCK_EA=0x422F16BC", f"RSX_FRAME_CSV={csv_out}",
            "RSX_PRESENT_SYNC=0", "RSX_VRR=0", "RSX_FG=0", "RSX_GPU_TIME=1",
            "GT5P_PRESENT_PROF=0", "RSX_DRAWPROF=0", "RSX_REPLAYPROF=0",
        ]
    else:
        raise ValueError(f"Unknown scene: {scene}")

    if scene != "solo_tt_104":
        cmd.append(f"GT5P_AI_DRIVER={2 if AI_DRIVER and throttle_ms is None else 0}")
    if settle_s is not None:
        cmd[cmd.index("-Settle") + 1] = str(int(settle_s))
    if gap_s is not None:
        if "-Gap" in cmd:
            cmd[cmd.index("-Gap") + 1] = str(int(gap_s))
        else:
            cmd[cmd.index("-Settle"):cmd.index("-Settle")] = ["-Gap", str(int(gap_s))]
    if throttle_ms is not None and scene != "solo_tt_104":
        # Monza routes: Cross from RaceStart for the whole soak (the Monza
        # FrameTest hold ends at 900 s; 2.11's route holds none).
        cmd[cmd.index("-Settle"):cmd.index("-Settle")] = ["-ExtraHold", f"@RaceStart+1000-{int(throttle_ms)}:CROSS"]
    if throttle_ms is not None and scene != "monza_211":
        # The gate scores the soak's CSV itself; gt5boot's PowerShell frame
        # statistics over a 2-hour race never finished (0.5.0 soak, 2026-12-11).
        # 2.11 runs the staged harness copy, which has no -FrameTest.
        cmd.insert(cmd.index("-Settle"), "-NoFrameStats")
    if extra_kv:
        cmd.extend(extra_kv)

    print(f"  [{dt.datetime.now().strftime('%H:%M:%S')}] RUN {scene} ({tag}) -> {exe.name}", flush=True)
    proc = _run_tree(cmd, env, timeout_s, exe)
    elapsed = time.time() - t0
    if not parse:
        return {"returncode": proc.returncode, "stdout": proc.stdout, "stderr": proc.stderr, "elapsed_s": elapsed}
    if proc.returncode != 0:
        raise RuntimeError(f"Scene {scene} ({tag}) failed (exit={proc.returncode}, {elapsed:.0f}s):\n{proc.stderr[-800:]}")
    metrics = parse_frame_csv(csv_out)
    print(
        f"  [{dt.datetime.now().strftime('%H:%M:%S')}] DONE {scene} ({tag}) {elapsed:.0f}s | "
        f"FPS={metrics['fps']:.2f} wa={statistics.mean(metrics['wa_vals']):.2f} "
        f"ws={statistics.mean(metrics['ws_vals']):.2f} gpu={statistics.mean(metrics['gpu_vals']):.2f} "
        f"clk={metrics['clock_start_s']:.1f}-{metrics['clock_end_s']:.1f}s qpc>25={metrics['qpc_gt25']} "
        f"drop={metrics['dropped']} disj={metrics['disjoint']}",
        flush=True,
    )
    return metrics

def _run_tree(cmd: list[str], env: dict, timeout_s: int, exe: Path) -> subprocess.CompletedProcess:
    """subprocess.run for gt5boot that cannot hang. Output goes to temp files,
    not pipes: the game inherits the driver's handles, so after a timeout a
    pipe read waits for the game. A timeout kills the driver's whole tree and
    then any game still running from `exe` (one game at a time), and raises
    TimeoutExpired as subprocess.run does."""
    with tempfile.TemporaryFile() as fo, tempfile.TemporaryFile() as fe:
        p = subprocess.Popen(cmd, cwd=str(REPO_ROOT), env=env, stdout=fo, stderr=fe, stdin=subprocess.DEVNULL)
        try:
            rc = p.wait(timeout=timeout_s)
        except subprocess.TimeoutExpired:
            subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True)
            _kill_exe(exe)
            p.wait()
            raise
        fo.seek(0); fe.seek(0)
        out = fo.read().decode("utf-8", errors="replace")
        err = fe.read().decode("utf-8", errors="replace")
    return subprocess.CompletedProcess(cmd, rc, out, err)


def _kill_exe(exe: Path) -> None:
    """Kills processes whose image path is `exe` (orphaned games)."""
    ps = (f"Get-CimInstance Win32_Process -Filter \"Name='{exe.name}'\" | "
          f"Where-Object {{ $_.ExecutablePath -eq '{exe}' }} | "
          "ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }")
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True)


class _MemStat(ctypes.Structure):
    _c = ctypes
    _fields_ = [("dwLength", _c.c_uint32), ("dwMemoryLoad", _c.c_uint32),
                ("ullTotalPhys", _c.c_uint64), ("ullAvailPhys", _c.c_uint64),
                ("ullTotalPageFile", _c.c_uint64), ("ullAvailPageFile", _c.c_uint64),
                ("ullTotalVirtual", _c.c_uint64), ("ullAvailVirtual", _c.c_uint64),
                ("ullAvailExtendedVirtual", _c.c_uint64)]


def free_commit_gb() -> float:
    st = _MemStat()
    st.dwLength = ctypes.sizeof(st)
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
        return float("inf")
    return st.ullAvailPageFile / 2**30


class WorkingSetSampler(threading.Thread):
    """Samples the game's working set by image name once a minute. Only one
    game runs at a time (standing rule), so the image name is enough."""

    def __init__(self, image: str, period_s: float = 60.0):
        super().__init__(daemon=True)
        self.image = image
        self.period_s = period_s
        self.samples: list[tuple[float, float]] = []  # (wall s since start, MB)
        self._stop = threading.Event()
        self._t0 = time.time()

    def stop(self) -> None:
        self._stop.set()

    def run(self) -> None:
        while not self._stop.wait(self.period_s):
            try:
                out = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {self.image}", "/FO", "CSV", "/NH"],
                                     capture_output=True, text=True, timeout=30).stdout
            except Exception:
                continue
            for row in csv.reader(out.splitlines()):
                if len(row) >= 5 and row[0].lower() == self.image.lower():
                    kb = re.sub(r"[^0-9]", "", row[4])
                    if kb:
                        self.samples.append((time.time() - self._t0, int(kb) / 1024.0))
                    break


def _soak_window(rows: list[dict], base: tuple[int, int]) -> dict:
    qpc = [r["q"] for r in rows]
    dts = [qpc[i] - qpc[i - 1] for i in range(1, len(qpc))]
    span_s = (qpc[-1] - qpc[0]) / 1000.0 if len(qpc) > 1 else 0.0
    clk = 0.0
    for i in range(1, len(rows)):
        d = rows[i]["c"] - rows[i - 1]["c"]
        if 0.0 < d < 1000.0:  # lap/restart resets and garbage are skipped
            clk += d
    # Present queue: our presents minus DXGI's displayed presents, relative to
    # the race's first frame (frames held back before the display = lag).
    f0, p0 = base
    queue = [(r["f"] - f0) - (r["p"] - p0) for r in rows if r["p"] > 0]
    pipe = [r["pipe"] for r in rows]
    draws = sum(r["d"] for r in rows)
    return {
        "frames": len(rows),
        "seconds": round(span_s, 1),
        "fps": round((len(rows) - 1) / span_s, 2) if span_s > 0 else 0.0,
        "median_dt_ms": round(pct(dts, 50.0), 2),
        "p99_dt_ms": round(pct(dts, 99.0), 2),
        "max_dt_ms": round(max(dts), 1) if dts else 0.0,
        "clock_ratio": round(clk / 1000.0 / span_s, 4) if span_s > 0 else 0.0,
        "queue_mean": round(statistics.mean(queue), 2) if queue else 0.0,
        "pipeline_mean_ms": round(statistics.mean(pipe), 2) if pipe else 0.0,
        # Walker + replay time scales with the draws on screen (cars near the
        # camera); per draw it is comparable between windows of one race.
        "draws_mean": round(draws / len(rows), 1) if rows else 0.0,
        "pipeline_us_per_draw": round(sum(pipe) * 1000.0 / draws, 3) if draws else 0.0,
    }


SOAK_RACE_START_RUN = 600       # frames of steady race-clock advance
SOAK_GAP_LEAD_IN_MS = 30_000.0  # hang checks also cover this much before it


def find_race_start(rows: list[dict]) -> int | None:
    """Index of the race's start: the first row past the opening value of the
    first race-clock run that advances steadily (0..1000 ms a frame) for at
    least SOAK_RACE_START_RUN frames and by at least 5 s. Boot garbage, the
    still grid and Monza's countdown run (about 5 s, then a reset to 0) are
    not such a run; a still clock at its head is skipped. Falls back to the first plausible clock value."""
    i, n = 0, len(rows)
    while i < n:
        if not (0.0 <= rows[i]["c"] < 60_000.0):
            i += 1
            continue
        j = i
        while j + 1 < n and 0.0 <= rows[j + 1]["c"] - rows[j]["c"] <= 1000.0:
            j += 1
        if j - i >= SOAK_RACE_START_RUN and rows[j]["c"] - rows[i]["c"] >= 5000.0:
            # The first frame of sustained motion (1 s of clock in 60 frames):
            # skips a still clock (grid hold, frozen countdown) at the run's head.
            for k in range(i, j - 60):
                if rows[k + 60]["c"] - rows[k]["c"] >= 500.0:
                    return k
            return i
        i = j + 1
    return next((i for i, r in enumerate(rows) if 0.0 < r["c"] < 1_000_000.0), None)


def find_race_end(race: list[dict]) -> int | None:
    """Index of the first row after the race ended: the race clock falls back
    by more than SOAK_RACE_END_DROP_MS after advancing steadily for at least
    SOAK_RACE_END_RUN frames (the replay restarts it). Boot garbage and the
    countdown's reset never have such a run before them."""
    run = 0
    pc = None
    for i, r in enumerate(race):
        c = r["c"]
        if pc is not None:
            d = c - pc
            if d < -SOAK_RACE_END_DROP_MS and run >= SOAK_RACE_END_RUN:
                return i
            if 0.0 < d <= 1000.0:
                run += 1
            elif d != 0.0:
                run = 0
        pc = c
    return None


def parse_soak_csv(csv_path: Path, window_s: float, cut_race_end: bool = False) -> dict:
    """Whole-run soak metrics from RSX_FRAME_CSV. The race starts at the
    first row with a plausible race clock; early = the window after a
    warm-up of one window, late = the last window. With cut_race_end the
    rows after the race's own end (find_race_end) are left out."""
    rows: list[dict] = []
    with open(csv_path, "r", newline="", encoding="utf-8", errors="replace") as f:
        for r in csv.DictReader(f):
            try:
                q = float(r["present_ret_qpc_ms"])
                c = float(r["clock_ms"])
                row = {"q": q, "c": c, "f": int(r["frame"]), "p": int(r["dxgi_present_cnt"]),
                       "hr": int(r["dxgi_hr"], 0), "d": int(r.get("draws") or 0),
                       "pipe": float(r["walker_active_ms"]) + float(r["replay_work_ms"])}
            except (KeyError, TypeError, ValueError):
                continue  # a torn last line after a crash
            if q > 0.0:
                rows.append(row)
    start = find_race_start(rows)
    if start is None:
        raise RuntimeError(f"No race clock in {csv_path}")
    race = rows[start:]
    lead = [r for r in rows[:start] if r["q"] >= rows[start]["q"] - SOAK_GAP_LEAD_IN_MS]
    race_end_s = None
    after_race_s = 0.0
    if cut_race_end:
        e = find_race_end(race)
        if e is not None:
            race_end_s = round((race[e]["q"] - race[0]["q"]) / 1000.0, 1)
            after_race_s = round((race[-1]["q"] - race[e]["q"]) / 1000.0, 1)
            race = race[:e]
    b = next((r for r in race if r["p"] > 0), race[0])
    base = (b["f"], b["p"])
    t0, t1 = race[0]["q"], race[-1]["q"]
    # Hang checks include the lead-in: a stall at the start (grid, countdown)
    # is one the player sees.
    seen = lead + race
    dts = [seen[i]["q"] - seen[i - 1]["q"] for i in range(1, len(seen))]
    win_ms = window_s * 1000.0
    early = [r for r in race if t0 + win_ms <= r["q"] < t0 + 2 * win_ms]
    late = [r for r in race if r["q"] >= t1 - win_ms]
    if len(early) < 50 or len(late) < 50 or late[0]["q"] < (early[-1]["q"] if early else t1):
        raise RuntimeError(f"Race too short for two {window_s:.0f} s windows in {csv_path}")
    return {
        "race_seconds": round((t1 - t0) / 1000.0, 1),
        "race_end_s": race_end_s,
        "after_race_s": after_race_s,
        "frames": len(race),
        "max_gap_ms": round(max(dts), 1) if dts else 0.0,
        "gaps_over_250ms": sum(1 for d in dts if d > 250.0),
        "disjoint": sum(1 for r in race if r["hr"] != 0),
        # From the early window on: before it the clock can be valid but
        # still (countdown, grid), which is not a speed fault.
        "overall": _soak_window([r for r in race if r["q"] >= t0 + win_ms], base),
        "early": _soak_window(early, base),
        "late": _soak_window(late, base),
    }


def run_soak(scene: str, exe: Path, minutes: float, out_dir: Path, args) -> dict:
    """One soak: drive to the race, hold throttle for `minutes`, then judge."""
    tag = f"rg-soak-{scene}"
    csv_out = out_dir / f"soak_{scene}.csv"
    if csv_out.exists():
        csv_out.unlink()
    race_s = int(minutes * 60)
    # A present gap longer than --soak-stall-dump-ms writes a stall dump
    # (threads, main-thread callers) to the game's stderr log: rare hitches,
    # such as 0.5.0's one 2.6 s race-start stall at Monza, then come with
    # what the game was doing. No cost unless a gap happens.
    dump_kv: list[str] = []
    if args.soak_stall_dump_ms > 0:
        dump_kv = [f"GT5P_STALL_MS={int(args.soak_stall_dump_ms)}", "GT5P_STALL_STACKS=1",
                   "GT5P_STALL_DUMPS=3", "GT5P_STALL_SECOND_MS=700", "GT5P_STALL_LOG=0"]
    sampler = WorkingSetSampler(exe.name)
    sampler.start()
    try:
        res = run_scene_once(scene, exe, tag, csv_out, out_dir, timeout_s=race_s + 1200,
                             extra_kv=dump_kv, settle_s=race_s, gap_s=max(30, min(600, race_s // 12)),
                             throttle_ms=(race_s + 120) * 1000, parse=False)
    except subprocess.TimeoutExpired:
        res = {"returncode": None, "stdout": "", "stderr": "gt5boot timed out", "elapsed_s": race_s + 1200}
    finally:
        sampler.stop()
    pv = REPO_ROOT / "scratch" / "pv"
    err_txt = ""
    for ext in (".err", ".out"):
        f = pv / f"{tag}{ext}"
        if f.exists():
            err_txt += f.read_text(encoding="utf-8", errors="replace")
    crash = re.findall(r"\[GT5P\] EXCEPTION 0x[0-9A-Fa-f]+[^\n]*", err_txt)
    stalls = re.findall(r"\[stall\] no present for \d+ ms[^\n]*", err_txt)
    # Dumps below the hang limit are evidence, not failures (the CSV's gap
    # check judges those).
    hang_stalls = [x for x in stalls
                   if float(re.search(r"for (\d+) ms", x).group(1)) >= args.soak_max_gap_ms]
    exited = "exited" in (res.get("stdout") or "").split()
    failures: list[str] = []
    info: dict = {"exe": str(exe), "minutes": minutes, "gt5boot_exit": res["returncode"],
                  "wall_s": round(res["elapsed_s"], 1), "crash": crash[:3], "stalls": stalls[:5],
                  "stall_dump_log": str(pv / f"{tag}.err") if stalls else None,
                  "exited_early": exited}
    if res["returncode"] != 0:
        failures.append(f"gt5boot exit {res['returncode']}: {(res.get('stderr') or '')[-300:].strip()}")
    if crash:
        failures.append(f"crash: {crash[0]}")
    if exited and not crash:
        failures.append("game exited before the soak ended")
    if hang_stalls:
        failures.append(f"hang: {hang_stalls[0]}")
    window_s = min(args.soak_window_s, race_s / 4.0)
    m = None
    if csv_out.exists():
        try:
            m = parse_soak_csv(csv_out, window_s, cut_race_end=scene in SOAK_RACE_END_SCENES)
        except RuntimeError as e:
            failures.append(str(e))
    else:
        failures.append(f"no frame CSV ({csv_out})")
    if m:
        info.update(m)
        e, l = m["early"], m["late"]
        if m["race_seconds"] < race_s * 0.95:
            if m["race_end_s"] is not None:
                failures.append(f"race ended by itself after {m['race_seconds'] / 60:.1f} min of {race_s / 60:.0f} "
                                f"(replay followed); lower --soak-minutes")
            else:
                failures.append(f"race ran {m['race_seconds']:.0f} s of {race_s} s (crash or hang)")
        if m["max_gap_ms"] > args.soak_max_gap_ms:
            failures.append(f"hang: {m['max_gap_ms']:.0f} ms without a present (limit {args.soak_max_gap_ms})")
        if m["disjoint"]:
            failures.append(f"{m['disjoint']} DXGI frame-statistics errors")
        if not (args.soak_min_clock <= m["overall"]["clock_ratio"] <= 2.0 - args.soak_min_clock):
            failures.append(f"race clock {m['overall']['clock_ratio']:.3f}x, not 1x (min {args.soak_min_clock})")
        lim = 1.0 + args.soak_max_growth_pct / 100.0
        if l["median_dt_ms"] > e["median_dt_ms"] * lim:
            failures.append(f"frame time grew {e['median_dt_ms']:.2f} -> {l['median_dt_ms']:.2f} ms median")
        if l["p99_dt_ms"] > max(e["p99_dt_ms"] * lim, e["p99_dt_ms"] + 2.0):
            failures.append(f"p99 frame time grew {e['p99_dt_ms']:.2f} -> {l['p99_dt_ms']:.2f} ms")
        if l["queue_mean"] > e["queue_mean"] + args.soak_max_queue_growth:
            failures.append(f"present queue grew {e['queue_mean']:.2f} -> {l['queue_mean']:.2f} frames (input lag)")
        if l["pipeline_us_per_draw"] > max(e["pipeline_us_per_draw"] * lim, e["pipeline_us_per_draw"] + 0.5):
            failures.append(f"walker+replay grew {e['pipeline_us_per_draw']:.2f} -> {l['pipeline_us_per_draw']:.2f} us/draw "
                            f"({e['pipeline_mean_ms']:.2f} -> {l['pipeline_mean_ms']:.2f} ms/frame at "
                            f"{e['draws_mean']:.0f} -> {l['draws_mean']:.0f} draws)")
    ws = sampler.samples
    info["working_set_mb"] = [round(v) for _, v in ws]
    if len(ws) >= 4:
        # From the race's first window on (loading is done by then).
        base_t = ws[-1][0] - race_s + window_s
        settled = [v for t, v in ws if t >= base_t] or [v for _, v in ws]
        growth = settled[-1] - settled[0]
        info["working_set_growth_mb"] = round(growth)
        if growth > args.soak_max_ws_growth_mb:
            failures.append(f"working set grew {growth:.0f} MB ({settled[0]:.0f} -> {settled[-1]:.0f} MB)")
    # Housekeeping: keep the last window shot and the logs, drop the rest.
    shots = sorted(pv.glob(f"{tag}.menu*.png"), key=lambda f: f.stat().st_mtime)
    for f in shots[:-1]:
        f.unlink(missing_ok=True)
    info["ok"] = not failures
    info["failures"] = failures
    return info


def check_replay_digest(bench: Path, cap_dir: Path) -> tuple[bool, str]:
    print(f"[Gate 1] Offline replay digest ({cap_dir.name})...", flush=True)
    env = os.environ.copy()
    for k in ("RSX_PREPASS_KEYFIX", "RSX_PREPASS_NOPSO", "RSX_PSO_LAST_FAST", "RSX_FPLK_CONTENT", "RSX_SRV_FAST"):
        env.pop(k, None)
    r = subprocess.run([str(bench), str(cap_dir)], cwd=str(REPO_ROOT), env=env, capture_output=True, text=True, timeout=300)
    out = r.stdout + "\n" + r.stderr
    m = re.search(r"digest=(0x[0-9A-Fa-f]+)", out)
    digest = m.group(1).upper().replace("0X", "0x") if m else "MISSING"
    ok = (r.returncode == 0) and (digest == EXPECTED_DIGEST_60)
    print(f"  digest={digest} (expected {EXPECTED_DIGEST_60}) -> {'PASS' if ok else 'FAIL'}", flush=True)
    return ok, digest


def check_backbuffer_600(bench: Path, cap_dir: Path, expected_hash: str | None, out_dir: Path) -> tuple[bool, dict]:
    print(f"[Gate 2] 600-frame per-frame backbuffer hash ({cap_dir.name})...", flush=True)
    bb_csv = out_dir / "gate_bb600.csv"
    if bb_csv.exists():
        bb_csv.unlink()
    env = os.environ.copy()
    for k in ("RSX_PREPASS_KEYFIX", "RSX_PREPASS_NOPSO", "RSX_PSO_LAST_FAST", "RSX_FPLK_CONTENT", "RSX_SRV_FAST"):
        env.pop(k, None)
    env["RSX_BB_HASH_FILE"] = str(bb_csv)
    r = subprocess.run([str(bench), str(cap_dir)], cwd=str(REPO_ROOT), env=env, capture_output=True, text=True, timeout=600)
    out = r.stdout + "\n" + r.stderr
    if r.returncode != 0 or not bb_csv.exists():
        print(f"  FAIL: replay exited {r.returncode} or missing {bb_csv}", flush=True)
        return False, {"frames": 0, "combined_sha256": "MISSING", "digest": "MISSING"}

    m = re.search(r"digest=(0x[0-9A-Fa-f]+)", out)
    digest = m.group(1).upper().replace("0X", "0x") if m else "MISSING"
    frame_hashes: list[str] = []
    last_cum = ""
    with open(bb_csv, "r", encoding="utf-8") as f:
        for row in csv.DictReader(f):
            h = row.get("bb_hash") or row.get("hash") or row.get("fnv1a") or ""
            if h:
                frame_hashes.append(h.strip())
            if row.get("cum_hash"):
                last_cum = row["cum_hash"].strip()
    combined = hashlib.sha256("\n".join(frame_hashes).encode("ascii")).hexdigest()
    info = {
        "frames": len(frame_hashes),
        "cum_hash": last_cum,
        "combined_sha256": combined,
        "digest": digest,
    }
    if expected_hash is None:
        ok = len(frame_hashes) == 600
        print(f"  recorded frames={len(frame_hashes)} sha256={combined[:16]}... digest={digest} -> {'PASS' if ok else 'FAIL'}", flush=True)
    else:
        ok = (len(frame_hashes) == 600) and (combined == expected_hash)
        print(
            f"  frames={len(frame_hashes)}/600 sha256={combined[:16]}... (expected {expected_hash[:16]}...) "
            f"-> {'PASS' if ok else 'FAIL'}",
            flush=True,
        )
    return ok, info


def check_b0_golden(exe: Path, trace: Path) -> tuple[bool, str]:
    print(f"[Gate 3] B0 MFC golden test (8,000 mid-race ops, shipping defaults)...", flush=True)
    env = os.environ.copy()
    for k in ("SPU_MFC_FAST", "SPU_MFC_FAST_GET", "SPU_MFC_FAST_PUT", "SPU_MFC_FAST_TAG"):
        env.pop(k, None)
    r = subprocess.run([str(exe), str(trace)], cwd=str(REPO_ROOT), env=env, capture_output=True, text=True, timeout=120)
    line = (r.stdout + "\n" + r.stderr).strip().splitlines()[-1] if (r.stdout or r.stderr) else ""
    ok = (r.returncode == 0) and ("mismatches=0" in (r.stdout + r.stderr)) and ("PASS" in (r.stdout + r.stderr))
    print(f"  {line} -> {'PASS' if ok else 'FAIL'}", flush=True)
    return ok, line


def main() -> int:
    ap = argparse.ArgumentParser(description="GT5 per-release acceptance & regression gate")
    ap.add_argument("--exe", type=Path, default=DEFAULT_EXE_104, help="Candidate 01.04 gt5.exe")
    ap.add_argument("--exe211", type=Path, default=DEFAULT_EXE_211, help="Candidate 2.11 gt5.exe")
    ap.add_argument("--baseline-exe", type=Path, default=None, help="Optional baseline 01.04 exe for interleaved A/B")
    ap.add_argument("--baseline-exe211", type=Path, default=None, help="Optional baseline 2.11 exe for interleaved A/B")
    ap.add_argument("--replay-bench", type=Path, default=DEFAULT_REPLAY_BENCH)
    ap.add_argument("--b0-golden", type=Path, default=DEFAULT_B0_GOLDEN)
    ap.add_argument("--b0-trace", type=Path, default=DEFAULT_B0_TRACE)
    ap.add_argument("--cap60", type=Path, default=DEFAULT_CAP_60)
    ap.add_argument("--cap600", type=Path, default=DEFAULT_CAP_600)
    ap.add_argument("--baseline-json", type=Path, default=DEFAULT_BASELINE_JSON)
    ap.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    ap.add_argument("--n", type=int, default=3, help="Runs per arm per scene (minimum 3)")
    ap.add_argument("--record-baseline", action="store_true", help="Record clean baseline into --baseline-json")
    ap.add_argument("--skip-perf", action="store_true", help="Run only correctness gates (1-3)")
    ap.add_argument("--low-core", action="store_true",
                    help="Run low-core gate lanes (4c/8t mask FF, 4c/4t mask 55 cold boot, 4c/4t + 30 FPS cap)")
    ap.add_argument("--sim-prio-off", action="store_true",
                    help="Pass GT5P_SIM_PRIO_BOOST=0 to --low-core lanes for fix-OFF comparison")
    ap.add_argument("--pgo-log", type=Path, default=None, help="Optional PGO build log to check for stale functions")
    ap.add_argument("--max-pgo-stale", type=int, default=DEFAULT_MAX_PGO_STALE,
                    help=f"Max allowed PGO hash-mismatch warnings before failing (default: {DEFAULT_MAX_PGO_STALE})")
    ap.add_argument("--soak", action="store_true", help="Gate 6: long races at 1x speed (see --soak-minutes)")
    ap.add_argument("--soak-only", action="store_true", help="Run only the soak lane (skips gates 0-4)")
    ap.add_argument("--soak-minutes", type=float, default=120.0, help="Race minutes per soak scene (default 120)")
    ap.add_argument("--soak-scenes", default=",".join(SOAK_SCENES),
                    help=f"Comma-separated soak scenes (default {','.join(SOAK_SCENES)})")
    ap.add_argument("--soak-stall-dump-ms", type=float, default=1000.0,
                    help="Stall dump (threads, main-thread callers) after a present gap this long (default 1000; 0 off)")
    ap.add_argument("--soak-no-cap", action="store_true",
                    help="Do not cap scenes whose race ends by itself (Monza: 55 min)")
    ap.add_argument("--soak-window-s", type=float, default=300.0,
                    help="Early/late comparison window in seconds (default 300; a quarter of short soaks)")
    ap.add_argument("--soak-max-gap-ms", type=float, default=2000.0, help="Longest present gap before a hang (default 2000)")
    ap.add_argument("--soak-min-clock", type=float, default=0.97, help="Minimum race clock/wall ratio (default 0.97)")
    ap.add_argument("--soak-max-growth-pct", type=float, default=10.0,
                    help="Allowed early->late growth of median/p99 frame time and walker+replay (default 10%%)")
    ap.add_argument("--soak-max-queue-growth", type=float, default=1.0,
                    help="Allowed early->late growth of the present queue in frames (default 1.0)")
    ap.add_argument("--soak-max-ws-growth-mb", type=float, default=768.0,
                    help="Allowed working-set growth over the race in MB (default 768)")
    ap.add_argument("--game-root", type=Path, default=None,
                    help="01.04 project root holding input\\EMAIN.ELF (sets GT5P_ROOT; default: this checkout or the inherited GT5P_ROOT)")
    args = ap.parse_args()
    if args.game_root:
        os.environ["GT5P_ROOT"] = str(args.game_root)
    if args.soak_only:
        args.soak = True

    if args.n < 3:
        print("ERROR: --n must be >= 3 per release-gate policy.", file=sys.stderr)
        return 2

    soak_scenes = [x.strip() for x in args.soak_scenes.split(",") if x.strip()] if args.soak else []
    for sc in soak_scenes:
        if sc not in SOAK_SCENES:
            print(f"ERROR: Unknown soak scene {sc} (one of {', '.join(SOAK_SCENES)})", file=sys.stderr)
            return 2
    if args.soak_only:
        return run_soak_lane(args, soak_scenes)

    req_paths = [args.replay_bench, args.b0_golden, args.b0_trace, args.cap60, args.cap600]
    if not args.skip_perf:
        req_paths.extend([args.exe, args.exe211])
        if args.baseline_exe:
            req_paths.append(args.baseline_exe)
        if args.baseline_exe211:
            req_paths.append(args.baseline_exe211)
    for rp in req_paths:
        if not rp.exists():
            print(f"ERROR: Required path not found: {rp}", file=sys.stderr)
            return 2

    args.out_dir.mkdir(parents=True, exist_ok=True)
    baseline = None
    if not args.record_baseline:
        if not args.baseline_json.exists():
            print(f"ERROR: Missing baseline file {args.baseline_json}. Run with --record-baseline first.", file=sys.stderr)
            return 2
        baseline = json.loads(args.baseline_json.read_text(encoding="utf-8"))

    failures: list[str] = []
    report: dict = {
        "timestamp": dt.datetime.now().isoformat(timespec="seconds"),
        "mode": "record_baseline" if args.record_baseline else "gate_check",
        "n": args.n,
        "exe_104": str(args.exe),
        "exe_211": str(args.exe211),
    }

    # Gate 0: PGO stale guard (auto-runs if --pgo-log or pgo_build.log beside --exe exists)
    ok0, pgo_info = check_pgo_log(args.pgo_log, args.exe, args.max_pgo_stale)
    report["gate0_pgo_stale"] = pgo_info
    if not ok0:
        failures.append(
            f"Gate 0 PGO stale guard FAILED: hash_mismatch={pgo_info.get('hash_mismatch_count')} "
            f"(limit {args.max_pgo_stale}), hot_stale={pgo_info.get('hot_stale_or_missing')}"
        )

    # Gate 1: 60-frame offline replay digest
    ok1, digest60 = check_replay_digest(args.replay_bench, args.cap60)
    report["gate1_replay_digest"] = {"ok": ok1, "digest": digest60, "expected": EXPECTED_DIGEST_60}
    if not ok1:
        failures.append(f"Gate 1 digest mismatch: {digest60} != {EXPECTED_DIGEST_60}")

    # Gate 2: 600-frame per-frame backbuffer hash
    exp_bb600 = None if args.record_baseline else baseline["bb600"]["combined_sha256"]
    ok2, bb600_info = check_backbuffer_600(args.replay_bench, args.cap600, exp_bb600, args.out_dir)
    report["gate2_bb600"] = {"ok": ok2, **bb600_info}
    if not ok2:
        failures.append(f"Gate 2 600-frame backbuffer hash mismatch or incomplete ({bb600_info})")

    # Gate 3: B0 golden test
    ok3, b0_line = check_b0_golden(args.b0_golden, args.b0_trace)
    report["gate3_b0_golden"] = {"ok": ok3, "summary": b0_line}
    if not ok3:
        failures.append(f"Gate 3 B0 golden test failed: {b0_line}")

    # Gate 4: 3-scene perf suite
    scenes_report: dict = {}
    if not args.skip_perf:
        print(f"[Gate 4] 3-scene live perf suite (n={args.n} per arm)...", flush=True)
        scene_defs = [
            ("monza_104", args.exe, args.baseline_exe),
            ("solo_tt_104", args.exe, args.baseline_exe),
            ("monza_211", args.exe211, args.baseline_exe211),
        ]
        for scene, cand_exe, base_exe in scene_defs:
            global AI_DRIVER
            live = base_exe is not None and not args.record_baseline
            stored_ai = args.record_baseline or bool(baseline["scenes"][scene].get("ai_driver"))
            AI_DRIVER = has_ai_driver(cand_exe) and (has_ai_driver(base_exe) if live else stored_ai)
            if scene != "solo_tt_104":
                print(f"  {scene}: {'the AI drives' if AI_DRIVER else 'a lone car (a build or baseline without the AI driver)'}", flush=True)
            cand_runs: list[dict] = []
            base_runs: list[dict] = []
            if base_exe is not None and not args.record_baseline:
                # Strict interleaved ABABAB
                for i in range(1, args.n + 1):
                    base_runs.append(run_scene_once(scene, base_exe, f"rg-{scene}-base-{i}", args.out_dir / f"{scene}_base_r{i}.csv", args.out_dir))
                    cand_runs.append(run_scene_once(scene, cand_exe, f"rg-{scene}-cand-{i}", args.out_dir / f"{scene}_cand_r{i}.csv", args.out_dir))
                cand_agg = aggregate_runs(cand_runs)
                base_agg = aggregate_runs(base_runs)
                ref_fps = base_agg["fps_mean"]
                ref_source = f"interleaved:{base_exe.name}"
            else:
                for i in range(1, args.n + 1):
                    cand_runs.append(run_scene_once(scene, cand_exe, f"rg-{scene}-r{i}", args.out_dir / f"{scene}_r{i}.csv", args.out_dir))
                cand_agg = aggregate_runs(cand_runs)
                base_agg = None if args.record_baseline else baseline["scenes"][scene]
                ref_fps = cand_agg["fps_mean"] if args.record_baseline else base_agg["fps_mean"]
                ref_source = "recorded" if args.record_baseline else "stored_baseline"

            delta_pct = 0.0 if ref_fps <= 0 else ((cand_agg["fps_mean"] - ref_fps) / ref_fps) * 100.0
            scene_ok = (cand_agg["disjoint_total"] == 0) and (args.record_baseline or delta_pct >= -MAX_FPS_DROP_PCT)
            if not scene_ok:
                failures.append(
                    f"Gate 4 {scene} FAILED: FPS={cand_agg['fps_mean']:.2f} vs ref={ref_fps:.2f} "
                    f"({delta_pct:+.2f}%, limit -{MAX_FPS_DROP_PCT:.1f}%), disjoint={cand_agg['disjoint_total']}"
                )
            scenes_report[scene] = {
                "ok": scene_ok,
                "ref_source": ref_source,
                "ai_driver": AI_DRIVER and scene != "solo_tt_104",
                "ref_fps": ref_fps,
                "fps_delta_pct": round(delta_pct, 2),
                **cand_agg,
            }

        if not args.record_baseline:
            print("[Gate 4b] One frame at a time, as with few CPUs (RSX_FRAMES_IN_FLIGHT=1)...", flush=True)
            report["one_frame_mode"] = {}
            for scene, cand_exe in (("monza_104", args.exe), ("monza_211", args.exe211)):
                AI_DRIVER = has_ai_driver(cand_exe)
                ok1f, line = check_one_frame_mode(scene, cand_exe, args.out_dir)
                report["one_frame_mode"][scene] = {"ok": ok1f, "summary": line}
                print(f"  {scene}: {line} -> {'PASS' if ok1f else 'FAIL'}", flush=True)
                if not ok1f:
                    failures.append(f"Gate 4b {scene} with RSX_FRAMES_IN_FLIGHT=1 FAILED: {line}")

            # One engine is enough: both are built from the same file.
            print("[Gate 4c] The race's files scanned, as with a slow graphics driver (RSX_RACE_PREDICT=1)...", flush=True)
            AI_DRIVER = has_ai_driver(args.exe)
            oksc, line = check_scan_mode("monza_104", args.exe, args.out_dir)
            report["scan_mode"] = {"monza_104": {"ok": oksc, "summary": line}}
            print(f"  monza_104: {line} -> {'PASS' if oksc else 'FAIL'}", flush=True)
            if not oksc:
                failures.append(f"Gate 4c monza_104 with RSX_RACE_PREDICT=1 FAILED: {line}")

    AI_DRIVER = False   # the few-CPU scenes below keep the lone car their limits were set with
    report["scenes"] = scenes_report

    # Gate 5 (optional --low-core): 4c/8t, 4c/4t cold boot, and 4c/4t + 30 FPS cap
    low_core_report: dict = {}
    if args.low_core:
        sim_flag = "GT5P_SIM_PRIO_BOOST=0" if args.sim_prio_off else "GT5P_SIM_PRIO_BOOST=1"
        print(f"[Gate 5] Low-core lanes ({sim_flag})...", flush=True)
        lc_defs = [
            ("4c8t_monza",    "monza_104",   ["GT5P_CPU_MASK=FF", "GT5P_FLIP_INTERVAL=1", sim_flag], 0.97, None),
            ("4c4t_monza",    "monza_104",   ["GT5P_CPU_MASK=55", "GT5P_FLIP_INTERVAL=1", sim_flag], 0.97, None),
            ("4c4t_30_hsr",   "solo_tt_104", ["GT5P_CPU_MASK=55", "GT5P_FLIP_INTERVAL=2", "RSX_PRESENT_SYNC=1", sim_flag], 0.98, 1.0),
            ("4c4t_30_monza", "monza_104",   ["GT5P_CPU_MASK=55", "GT5P_FLIP_INTERVAL=2", "RSX_PRESENT_SYNC=1", sim_flag], 0.98, 1.0),
        ]
        for lc_name, sc_name, kv, min_clk, max_pct_gt33_4 in lc_defs:
            m = run_scene_once(sc_name, args.exe, f"rg-lc-{lc_name}", args.out_dir / f"lc_{lc_name}.csv", args.out_dir, extra_kv=kv)
            ok_clk = m["clock_ratio"] >= min_clk
            ok_pace = True if max_pct_gt33_4 is None else (m["pct_gt33_4"] < max_pct_gt33_4)
            ok_lc = ok_clk and ok_pace and (m["disjoint"] == 0)
            if not ok_lc:
                failures.append(
                    f"Gate 5 {lc_name} FAILED: clk_ratio={m['clock_ratio']:.4f} (min {min_clk:.2f}), "
                    f">33.4ms={m['pct_gt33_4']:.2f}% (max {max_pct_gt33_4}), disj={m['disjoint']}"
                )
            low_core_report[lc_name] = {
                "ok": ok_lc,
                "fps": round(m["fps"], 2),
                "clock_ratio": round(m["clock_ratio"], 4),
                "pct_gt33_4": round(m["pct_gt33_4"], 2),
                "p99_dt_ms": round(m["p99_dt_ms"], 2),
                "disjoint": m["disjoint"],
            }
            print(
                f"  [Gate 5] {lc_name:14s}: FPS={m['fps']:.2f} clk_ratio={m['clock_ratio']:.4f} "
                f">33.4ms={m['pct_gt33_4']:.2f}% p99={m['p99_dt_ms']:.2f}ms -> {'PASS' if ok_lc else 'FAIL'}",
                flush=True,
            )
    report["low_core"] = low_core_report

    # Gate 6 (optional --soak): long races at 1x speed
    if soak_scenes and not args.record_baseline:
        soak_report = soak_lane(args, soak_scenes, failures)
        report["soak"] = soak_report

    report["passed"] = len(failures) == 0
    report["failures"] = failures

    # Print summary table
    print("\n=== RELEASE GATE SUMMARY ===", flush=True)
    print(f"  Gate 1 (60f digest): {'PASS' if ok1 else 'FAIL'} ({digest60})")
    print(f"  Gate 2 (600f BB)   : {'PASS' if ok2 else 'FAIL'} ({bb600_info['frames']}/600, sha256={bb600_info['combined_sha256'][:16]}...)")
    print(f"  Gate 3 (B0 golden) : {'PASS' if ok3 else 'FAIL'}")
    if scenes_report:
        print("\n| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | drop | disj | Status |")
        print("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|")
        for sc, d in scenes_report.items():
            print(
                f"| {sc} | {d['fps_mean']:.2f} | {d['ref_fps']:.2f} | {d['fps_delta_pct']:+.2f}% | "
                f"{d['walker_active_mean_ms']:.2f}/{d['walker_active_p999_ms']:.2f} | "
                f"{d['walker_wait_spu_mean_ms']:.2f} | {d['replay_work_p999_ms']:.2f} | "
                f"{d['gpu_mean_ms']:.2f} | {d['qpc_gt25_per_run']:.1f} | "
                f"{d['dropped_total']} | {d['disjoint_total']} | {'PASS' if d['ok'] else 'FAIL'} |"
            )

    last_rep = args.out_dir / "last_gate_report.json"
    last_rep.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    if args.record_baseline:
        if failures:
            print("\nERROR: Refusing to save baseline because correctness gates failed:", file=sys.stderr)
            for f in failures:
                print(f"  - {f}", file=sys.stderr)
            return 1
        baseline_payload = {
            "recorded_at": report["timestamp"],
            "git_head": subprocess.check_output(["git", "rev-parse", "--short", "HEAD"], cwd=str(REPO_ROOT), text=True).strip(),
            "replay_digest_60": EXPECTED_DIGEST_60,
            "bb600": bb600_info,
            "scenes": {
                sc: {k: v for k, v in d.items() if k not in ("ok", "ref_source", "ref_fps", "fps_delta_pct")}
                for sc, d in scenes_report.items()
            },
        }
        args.baseline_json.parent.mkdir(parents=True, exist_ok=True)
        args.baseline_json.write_text(json.dumps(baseline_payload, indent=2) + "\n", encoding="utf-8")
        print(f"\nSaved clean baseline to {args.baseline_json}", flush=True)
        return 0

    if failures:
        print("\nRELEASE GATE: FAIL", file=sys.stderr)
        for f in failures:
            print(f"  - {f}", file=sys.stderr)
        return 1

    print("\nRELEASE GATE: PASS", flush=True)
    return 0


def soak_lane(args, scenes: list[str], failures: list[str]) -> dict:
    print(f"[Gate 6] Soak lane: {', '.join(scenes)} at 1x, {args.soak_minutes:g} min each...", flush=True)
    out: dict = {}
    for sc in scenes:
        exe = args.exe211 if sc.endswith("_211") else args.exe
        if not exe.exists():
            failures.append(f"Gate 6 soak {sc}: missing exe {exe}")
            out[sc] = {"ok": False, "failures": [f"missing exe {exe}"]}
            continue
        free_c = free_commit_gb()
        free_d = shutil.disk_usage(args.out_dir).free / 2**30
        if free_c < SOAK_MIN_FREE_COMMIT_GB or free_d < SOAK_MIN_FREE_DISK_GB:
            msg = f"host short of room: {free_c:.1f} GB free commit (min {SOAK_MIN_FREE_COMMIT_GB:g}), " \
                  f"{free_d:.1f} GiB free disk (min {SOAK_MIN_FREE_DISK_GB:g})"
            failures.append(f"Gate 6 soak {sc} not run: {msg}")
            out[sc] = {"ok": False, "failures": [msg]}
            continue
        minutes = args.soak_minutes
        cap = SOAK_SCENE_MAX_MIN.get(sc)
        if cap is not None and minutes > cap and not args.soak_no_cap:
            print(f"  [Gate 6] {sc}: capped at {cap:g} min (the race ends by itself; --soak-no-cap to keep "
                  f"{minutes:g})", flush=True)
            minutes = cap
        info = run_soak(sc, exe, minutes, args.out_dir, args)
        out[sc] = info
        e, l = info.get("early", {}), info.get("late", {})
        print(
            f"  [Gate 6] {sc:12s}: {info.get('race_seconds', 0):.0f} s, FPS {e.get('fps', 0):.1f}->{l.get('fps', 0):.1f}, "
            f"p99 {e.get('p99_dt_ms', 0):.1f}->{l.get('p99_dt_ms', 0):.1f} ms, queue {e.get('queue_mean', 0):.2f}->"
            f"{l.get('queue_mean', 0):.2f}, clock {info.get('overall', {}).get('clock_ratio', 0):.3f}x, "
            f"max gap {info.get('max_gap_ms', 0):.0f} ms, WS +{info.get('working_set_growth_mb', 0)} MB "
            f"-> {'PASS' if info['ok'] else 'FAIL'}",
            flush=True,
        )
        for f in info["failures"]:
            failures.append(f"Gate 6 soak {sc}: {f}")
    return out


def run_soak_lane(args, scenes: list[str]) -> int:
    args.out_dir.mkdir(parents=True, exist_ok=True)
    failures: list[str] = []
    report = {
        "timestamp": dt.datetime.now().isoformat(timespec="seconds"),
        "mode": "soak_only",
        "exe_104": str(args.exe),
        "exe_211": str(args.exe211),
        "soak": soak_lane(args, scenes, failures),
    }
    report["passed"] = not failures
    report["failures"] = failures
    (args.out_dir / "last_soak_report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if failures:
        print("\nSOAK LANE: FAIL", file=sys.stderr)
        for f in failures:
            print(f"  - {f}", file=sys.stderr)
        return 1
    print("\nSOAK LANE: PASS", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
