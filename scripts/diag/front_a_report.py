#!/usr/bin/env python3
"""Front A sub-step report generator (A1, A2, A3, A4, P1 diagnostic)."""
import argparse
import csv
import math
import os
import statistics
from collections import Counter


def pct(vs, p):
    if not vs:
        return 0.0
    s = sorted(vs)
    i = (len(s) - 1) * (p / 100.0)
    lo = int(math.floor(i))
    hi = min(len(s) - 1, lo + 1)
    f = i - lo
    return s[lo] * (1.0 - f) + s[hi] * f


def load_race(path, lo=2000, hi=12000, min_draws=500):
    all_rows = []
    with open(path, "r", newline="") as f:
        for r in csv.DictReader(f):
            if None in r or any(v is None for v in r.values()):
                continue
            try:
                d = {k: float(v) for k, v in r.items()}
            except (ValueError, TypeError):
                continue
            all_rows.append(d)
    start_idx = 0
    if lo is not None and min_draws:
        for i, d in enumerate(all_rows):
            if d["draws"] >= min_draws and d["clock_ms"] < 500:
                start_idx = i
    rows = []
    for d in all_rows[start_idx:]:
        if min_draws and d["draws"] < min_draws:
            continue
        if lo is not None and d["clock_ms"] < lo:
            continue
        if hi is not None and d["clock_ms"] > hi:
            continue
        rows.append(d)
    return rows


def fmt_stats(vs):
    if not vs:
        return "n/a"
    return f"{statistics.mean(vs):6.2f} / {pct(vs,95):6.2f} / {pct(vs,99):6.2f} / {pct(vs,99.9):6.2f} / {max(vs):6.2f}"


def analyze_pso(path):
    if not path or not os.path.exists(path):
        return None
    all_rows = []
    with open(path, "r", newline="") as f:
        for r in csv.DictReader(f):
            if None in r or any(v is None for v in r.values()):
                continue
            all_rows.append(r)
    # Find last clock_ms < 500 reset if present
    start_idx = 0
    for i, r in enumerate(all_rows):
        if int(r["clock_ms"]) < 500 and int(r["frame"]) > 500:
            start_idx = i
    rows = [r for r in all_rows[start_idx:] if 2000 <= int(r["clock_ms"]) <= 12000]
    by_kind = Counter(r["kind"] for r in rows)
    by_nkind = Counter(r["nearest_kind"] for r in rows)
    by_cause = Counter()
    for r in rows:
        if r["kind"] == "fplk_hit":
            continue
        df = r["diff_fields"]
        if not df or df == "-":
            by_cause["NEW_FP"] += 1
        else:
            flds = tuple(sorted(item.split(":")[0] for item in df.split("|")))
            by_cause[flds] += 1
    return len(rows), dict(by_kind), dict(by_nkind), by_cause.most_common(8)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--label", required=True)
    ap.add_argument("--voff", nargs="+", required=True, help="3 VSync-OFF timer CSVs")
    ap.add_argument("--von", nargs="*", default=[], help="5 VSync-ON locked-check CSVs")
    ap.add_argument("--pso", default="", help="PSO creation log CSV")
    ap.add_argument("--digest", default="")
    args = ap.parse_args()

    print(f"================ {args.label} ================")
    if args.digest:
        print(f"Offline replay hash: {args.digest}")

    # 3 VSync-OFF timer runs (heavy 2-12s)
    voff_all = []
    fps_voff = []
    for p in args.voff:
        rs = load_race(p, 2000, 12000)
        voff_all.extend(rs)
        qints = [b["present_ret_qpc_ms"] - a["present_ret_qpc_ms"] for a, b in zip(rs[:-1], rs[1:]) if b["present_ret_qpc_ms"] > a["present_ret_qpc_ms"]]
        if qints:
            fps_voff.append(1000.0 * len(qints) / sum(qints))
    print(f"\n[VSync-OFF Timer Runs: n_runs={len(args.voff)}, n_frames={len(voff_all)}, avg_FPS={statistics.mean(fps_voff) if fps_voff else 0:.2f}]")
    print(f"  {'Metric (ms)':22s}:   mean /    p95 /    p99 /  p99.9 /    max")
    for col in [
        "replay_work_ms", "predraw_ms", "predraw_srv_ms", "predraw_pso_ms", "predraw_other_ms",
        "draw_loop_ms", "draw_pso_ms", "walker_total_ms", "walker_active_ms", "walker_cpu_ms",
        "walker_wait_spu_ms", "walker_wait_replay_ms", "walker_wait_gpu_ms",
        "gpu_ms", "crit_work_old_ms", "crit_work_new_ms",
    ]:
        print(f"  {col:22s}: {fmt_stats([r[col] for r in voff_all])}")
    serial_vs = [r["walker_active_ms"] + r["walker_wait_spu_ms"] + r["walker_wait_replay_ms"] + r["walker_wait_gpu_ms"] for r in voff_all]
    print(f"  {'walker_serial_sum_ms':22s}: {fmt_stats(serial_vs)}")
    print("\n  chain_ms split (mean / p95 / p99 / p99.9 / max):")
    for col in ["ch_u_U_ms", "ch_U_w65_ms", "ch_U_w4d_ms", "ch_w4d_wake_ms", "ch_tot_ms"]:
        vs = [r[col] for r in voff_all if r.get(col, 0) > 0]
        print(f"  {col:22s}: {fmt_stats(vs)}")

    # 5 VSync-ON locked check runs
    if args.von:
        tot_gt25 = tot_drop = tot_disj = tot_frames = 0
        fps_von = []
        for p in args.von:
            rs = load_race(p, 2000, 12000)
            tot_frames += len(rs)
            disj = sum(1 for r in rs if int(r["dxgi_hr"]) == 0x887A000B)
            tot_disj += disj
            ok = [r for r in rs if int(r["dxgi_hr"]) == 0 and r["dxgi_present_cnt"] > 0]
            drop = (int(ok[-1]["dxgi_present_cnt"]) - int(ok[0]["dxgi_present_cnt"]) - (len(ok) - 1)) if len(ok) >= 2 else 0
            tot_drop += max(0, drop)
            qints = [b["present_ret_qpc_ms"] - a["present_ret_qpc_ms"] for a, b in zip(rs[:-1], rs[1:]) if b["present_ret_qpc_ms"] > a["present_ret_qpc_ms"]]
            if qints:
                tot_gt25 += sum(1 for x in qints if x > 25.0)
                fps_von.append(1000.0 * len(qints) / sum(qints))
        print(f"\n[VSync-ON Locked Check: n_runs={len(args.von)}, n_frames={tot_frames}, avg_FPS={statistics.mean(fps_von) if fps_von else 0:.2f}]")
        print(f"  QPC >25ms count: {tot_gt25} (avg {tot_gt25/max(1,len(args.von)):.1f}/run) | DXGI dropped: {tot_drop} | disjoint: {tot_disj}")

    # PSO creations
    pso = analyze_pso(args.pso)
    if pso:
        tot, by_k, by_nk, causes = pso
        print(f"\n[PSO Creations (2-12s): total={tot}, by_kind={by_k}, by_nearest={by_nk}]")
        for c, n in causes:
            print(f"  {n:4d}x  {c}")


if __name__ == "__main__":
    main()
