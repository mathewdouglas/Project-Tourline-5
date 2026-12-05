"""Deterministic Monza 2-12 s RSX replay capture, offline microbenchmark, and A/B harness (Step 1).

Usage:
  python scripts/bench/monza_replay.py bench <capture_dir> [--bench-exe EXE] [--runs 3] [--prof]
  python scripts/bench/monza_replay.py ab <capture_dir> --env-a K=V --env-b K=V [--pairs 2]

Guarantees:
  - Fixed car (Mercedes-Benz SLS AMG: -Car 37 on 01.04, -Car 10 on 02.11) and fixed save seed.
  - Bit-exact determinism check across every offline replay run (frame count, draw count,
    index count, and 64-bit FNV-1a stream digest must match).
  - Reports renderer critical-path ms/frame (walker wall/CPU, GPU timestamp ms) and paired
    SPU-wait ms by job from spu_waits.json (if present in capture_dir).
  - A/B mode stops immediately at the first invalid arm (determinism mismatch, GPU timestamp
    failure, non-zero exit, or host CPU > 18% pre-arm).
"""
import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

DEFAULT_BENCH_EXE = Path(r"D:\pt5-replay\bin\rsx_replay_bench.exe")


def host_cpu_pct():
    try:
        out = subprocess.check_output(
            ["powershell", "-NoProfile", "-Command",
             "(Get-Counter '\\Processor(_Total)\\% Processor Time' -SampleInterval 1 -MaxSamples 2).CounterSamples | Measure-Object CookedValue -Average | Select-Object -ExpandProperty Average"],
            text=True, timeout=15
        ).strip()
        return float(out)
    except Exception:
        return -1.0


def run_once(bench_exe: Path, cap_dir: Path, extra_env: dict, shader_cache: str = "", prof: bool = False):
    env = os.environ.copy()
    for k in list(env.keys()):
        if k.startswith(("GT5P_", "RSX_", "SPU_", "SPURS_", "PS3_", "PAD_", "GCM_")):
            del env[k]
    env["RSX_GPU_TIME"] = "1"
    env["RSX_SHADER_ASYNC"] = "1"
    env["RSX_SHADER_INTERP"] = "1"
    env["RSX_SHADER_INTERP_PSO_ASYNC"] = "1"
    env["RSX_SHADER_INTERP_PSO_DISK"] = "1"
    env["RSX_SHADER_INTERP_VP"] = "1"
    if shader_cache:
        env["RSX_SHADER_CACHE"] = shader_cache
    if prof:
        env["RSX_DRAWPROF"] = "1"
        env["RSX_REPLAYPROF"] = "1"
    env.update(extra_env)

    with tempfile.NamedTemporaryFile(suffix=".json", delete=False) as tf:
        json_path = Path(tf.name)
    try:
        p = subprocess.run(
            [str(bench_exe), str(cap_dir), "--json", str(json_path)],
            env=env, capture_output=True, text=True, timeout=300
        )
        if p.returncode != 0:
            raise RuntimeError(f"rsx_replay_bench exited {p.returncode}:\n{p.stderr[-1000:]}")
        data = json.loads(json_path.read_text(encoding="utf-8"))
        drawprof = [l for l in p.stderr.splitlines() if "[drawprof]" in l]
        replayprof = [l for l in p.stderr.splitlines() if "[replayprof]" in l]
        present = [l for l in p.stderr.splitlines() if "[present-thread]" in l]
        data["drawprof_lines"] = drawprof
        data["replayprof_lines"] = replayprof
        data["present_lines"] = present
        return data
    finally:
        json_path.unlink(missing_ok=True)


def check_valid(run_data: dict, ref_data: dict | None, label: str):
    if run_data.get("frames", 0) <= 0:
        raise ValueError(f"{label}: 0 frames replayed")
    if run_data.get("ix_draws", 0) <= 0:
        raise ValueError(f"{label}: 0 indexed draws replayed")
    if run_data.get("gpu_ms", {}).get("n", 0) <= 0:
        raise ValueError(f"{label}: no valid GPU timestamps collected")
    if ref_data is not None:
        for k in ("frames", "ix_draws", "arr_draws", "indices", "methods", "digest"):
            if run_data[k] != ref_data[k]:
                raise ValueError(
                    f"{label}: determinism mismatch on {k}: got {run_data[k]} vs ref {ref_data[k]}"
                )


def print_spu_waits(cap_dir: Path):
    spu_path = cap_dir / "spu_waits.json"
    if not spu_path.is_file():
        return
    spu = json.loads(spu_path.read_text(encoding="utf-8"))
    print("\nPaired SPU-wait ms per cycle by job (Monza 01.04 SLS, race 2-12 s):")
    for k, v in spu.get("spu_ring_waits_ms_per_cycle", {}).items():
        print(f"  {k:24s}: {v}")
    if "main_ring_wait_ms_per_cycle" in spu:
        print(f"  {'main_ring_wait (all/late/ok)':24s}: {spu['main_ring_wait_ms_per_cycle']}")
    if "w4_decomp" in spu:
        print(f"  {'w4_decomp':24s}: {spu['w4_decomp']}")


def cmd_bench(args):
    cap_dir = Path(args.capture_dir)
    bench_exe = Path(args.bench_exe)
    extra = dict(kv.split("=", 1) for kv in (args.env or []))
    runs = []
    for i in range(args.runs):
        r = run_once(bench_exe, cap_dir, extra, shader_cache=args.shader_cache, prof=(args.prof and i == args.runs - 1))
        check_valid(r, runs[0] if runs else None, f"run-{i+1}")
        runs.append(r)
        print(
            f"run {i+1}: frames={r['frames']} ix_draws={r['ix_draws']} digest={r['digest']} | "
            f"walker_wall={r['walker_wall_ms']['mean']:.2f} ms (p99 {r['walker_wall_ms']['p99']:.2f}) | "
            f"walker_cpu={r['walker_cpu_ms']['mean']:.2f} ms | "
            f"gpu={r['gpu_ms']['mean']:.2f} ms (p99 {r['gpu_ms']['p99']:.2f}, max {r['gpu_ms']['max']:.2f})"
        )
    w_means = [r["walker_wall_ms"]["mean"] for r in runs]
    g_means = [r["gpu_ms"]["mean"] for r in runs]
    cv = (statistics.stdev(w_means) / statistics.mean(w_means) * 100.0) if len(w_means) > 1 else 0.0
    print(f"\nDETERMINISM: PASS ({len(runs)}/{len(runs)} identical digest {runs[0]['digest']}, "
          f"frames={runs[0]['frames']}, ix_draws={runs[0]['ix_draws']}, indices={runs[0]['indices']}, wall CV={cv:.2f}%)")
    print(f"Renderer critical-path mean: walker_wall={statistics.mean(w_means):.2f} ms/f, "
          f"walker_cpu={statistics.mean(r['walker_cpu_ms']['mean'] for r in runs):.2f} ms/f, "
          f"gpu={statistics.mean(g_means):.2f} ms/f")
    if args.prof:
        if runs[-1]["drawprof_lines"]:
            print("\n[drawprof]:")
            for l in runs[-1]["drawprof_lines"][-3:]:
                print(" ", l)
        if runs[-1]["replayprof_lines"]:
            print("\n[replayprof]:")
            for l in runs[-1]["replayprof_lines"][-3:]:
                print(" ", l)
    print_spu_waits(cap_dir)


def cmd_ab(args):
    cap_dir = Path(args.capture_dir)
    bench_exe = Path(args.bench_exe)
    env_a = dict(kv.split("=", 1) for kv in (args.env_a or []))
    env_b = dict(kv.split("=", 1) for kv in (args.env_b or []))
    order = ["A", "B", "B", "A"][:args.pairs * 2] if args.pairs == 2 else (["A", "B"] * args.pairs)
    ref = None
    arms = {"A": [], "B": []}
    for idx, arm in enumerate(order, 1):
        cpu = host_cpu_pct()
        if cpu > args.max_host_cpu:
            print(f"STOP INVALID ARM ({arm} #{idx}): host CPU {cpu:.1f}% > {args.max_host_cpu}%", file=sys.stderr)
            sys.exit(1)
        try:
            r = run_once(bench_exe, cap_dir, env_a if arm == "A" else env_b, shader_cache=args.shader_cache)
            check_valid(r, ref, f"arm-{arm}-{idx}")
        except Exception as exc:
            print(f"STOP INVALID ARM ({arm} #{idx}): {exc}", file=sys.stderr)
            sys.exit(1)
        if ref is None:
            ref = r
        arms[arm].append(r)
        print(f"arm {arm} (#{idx}, host {cpu:.1f}%): walker_wall={r['walker_wall_ms']['mean']:.2f} ms, "
              f"walker_cpu={r['walker_cpu_ms']['mean']:.2f} ms, gpu={r['gpu_ms']['mean']:.2f} ms, digest={r['digest']}")
    wa = statistics.mean(r["walker_wall_ms"]["mean"] for r in arms["A"])
    wb = statistics.mean(r["walker_wall_ms"]["mean"] for r in arms["B"])
    ca = statistics.mean(r["walker_cpu_ms"]["mean"] for r in arms["A"])
    cb = statistics.mean(r["walker_cpu_ms"]["mean"] for r in arms["B"])
    ga = statistics.mean(r["gpu_ms"]["mean"] for r in arms["A"])
    gb = statistics.mean(r["gpu_ms"]["mean"] for r in arms["B"])
    print(f"\nA/B SUMMARY (all arms valid, digest={ref['digest']}):")
    print(f"  walker_wall: {wa:.3f} -> {wb:.3f} ms/f ({(wb/wa-1)*100:+.1f}%)")
    print(f"  walker_cpu : {ca:.3f} -> {cb:.3f} ms/f ({(cb/ca-1)*100:+.1f}%)")
    print(f"  gpu        : {ga:.3f} -> {gb:.3f} ms/f ({(gb/ga-1)*100:+.1f}%)")


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p1 = sub.add_parser("bench")
    p1.add_argument("capture_dir")
    p1.add_argument("--bench-exe", default=str(DEFAULT_BENCH_EXE))
    p1.add_argument("--shader-cache", default=r"D:\pt5-release\bench-775e252-monza\v104\shadercache")
    p1.add_argument("--runs", type=int, default=3)
    p1.add_argument("--env", action="append")
    p1.add_argument("--prof", action="store_true")
    p1.set_defaults(fn=cmd_bench)

    p2 = sub.add_parser("ab")
    p2.add_argument("capture_dir")
    p2.add_argument("--bench-exe", default=str(DEFAULT_BENCH_EXE))
    p2.add_argument("--shader-cache", default=r"D:\pt5-release\bench-775e252-monza\v104\shadercache")
    p2.add_argument("--env-a", action="append")
    p2.add_argument("--env-b", action="append")
    p2.add_argument("--pairs", type=int, default=2)
    p2.add_argument("--max-host-cpu", type=float, default=18.0)
    p2.set_defaults(fn=cmd_ab)

    args = ap.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
