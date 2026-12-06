#!/usr/bin/env python3
"""Step 0 instrumentation validation & report."""
import csv
import math
import statistics
import sys


def pct(vs, p):
    if not vs:
        return 0.0
    s = sorted(vs)
    i = (len(s) - 1) * (p / 100.0)
    lo = int(math.floor(i))
    hi = min(len(s) - 1, lo + 1)
    f = i - lo
    return s[lo] * (1.0 - f) + s[hi] * f


def load(path, lo=None, hi=None, min_draws=500):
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
    # Find the final race start (last index where clock_ms < 500 and draws >= min_draws)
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


def stat_line(name, vs):
    if not vs:
        return f"  {name:24s}: (empty)"
    return (
        f"  {name:24s}: mean={statistics.mean(vs):6.2f}  p50={pct(vs,50):6.2f}  "
        f"p95={pct(vs,95):6.2f}  p99={pct(vs,99):6.2f}  p99.9={pct(vs,99.9):6.2f}  max={max(vs):6.2f}"
    )


def analyze_window(label, rows):
    print(f"\n=== {label} (n={len(rows)}) ===")
    if len(rows) < 2:
        return
    # 0a: DXGI validation + QPC present intervals
    disjoint = sum(1 for r in rows if int(r["dxgi_hr"]) == 0x887A000B)
    errs = sum(1 for r in rows if int(r["dxgi_hr"]) != 0)
    ok_rows = [r for r in rows if int(r["dxgi_hr"]) == 0 and r["dxgi_refresh_cnt"] > 0]
    rep_events = 0
    rep_extra_vblanks = 0
    if len(ok_rows) >= 2:
        for a, b in zip(ok_rows[:-1], ok_rows[1:]):
            dr = int(b["dxgi_refresh_cnt"]) - int(a["dxgi_refresh_cnt"])
            if dr > 1:
                rep_events += 1
                rep_extra_vblanks += (dr - 1)
        d_pres = int(ok_rows[-1]["dxgi_present_cnt"]) - int(ok_rows[0]["dxgi_present_cnt"])
        d_ref = int(ok_rows[-1]["dxgi_refresh_cnt"]) - int(ok_rows[0]["dxgi_refresh_cnt"])
        d_sref = int(ok_rows[-1]["dxgi_sync_refresh"]) - int(ok_rows[0]["dxgi_sync_refresh"])
        d_sqpc = ok_rows[-1]["dxgi_sync_qpc_ms"] - ok_rows[0]["dxgi_sync_qpc_ms"]
        disp_hz = (d_sref * 1000.0 / d_sqpc) if d_sqpc > 100.0 else 0.0
        app_presents = len(ok_rows) - 1
        dropped = d_pres - app_presents
        print(f"  [0a DXGI] ok={len(ok_rows)}/{len(rows)} errs={errs} disjoint={disjoint}")
        print(f"            d_PresentCount={d_pres} app_presents={app_presents} dropped={dropped}")
        print(f"            d_PresentRefresh={d_ref} d_SyncRefresh={d_sref} over {d_sqpc/1000.0:.3f}s => display_hz={disp_hz:.3f} Hz")
        print(f"            repeated(dRef>1 events)={rep_events}, sum(dRef-1)={rep_extra_vblanks}")
    # QPC present intervals
    qpc_ints = [b["present_ret_qpc_ms"] - a["present_ret_qpc_ms"] for a, b in zip(rows[:-1], rows[1:]) if b["present_ret_qpc_ms"] > a["present_ret_qpc_ms"]]
    if qpc_ints:
        q_gt20 = sum(1 for x in qpc_ints if x > 20.0)
        q_gt25 = sum(1 for x in qpc_ints if x > 25.0)
        q_fps = 1000.0 * len(qpc_ints) / sum(qpc_ints)
        print(f"  [0a QPC ] n={len(qpc_ints)} fps={q_fps:.2f} mean={statistics.mean(qpc_ints):.2f} p50={pct(qpc_ints,50):.2f} p99={pct(qpc_ints,99):.2f} max={max(qpc_ints):.2f} | >20ms={q_gt20} >25ms={q_gt25}")
    # 0c: Walker split & crit_work_ms old vs new
    for col in [
        "walker_total_ms", "walker_active_ms", "walker_cpu_ms",
        "walker_wait_spu_ms", "walker_wait_main_ms", "walker_wait_replay_ms", "walker_wait_gpu_ms",
        "replay_work_ms", "gpu_ms", "crit_work_old_ms", "crit_work_new_ms",
    ]:
        print(stat_line(col, [r[col] for r in rows]))
    # 0d: predraw split + draw_pso
    for col in ["predraw_ms", "predraw_srv_ms", "predraw_pso_ms", "predraw_other_ms", "draw_loop_ms", "draw_pso_ms"]:
        print(stat_line(col, [r[col] for r in rows]))


def main():
    vsync_csv = sys.argv[1]
    w6_csv = sys.argv[2] if len(sys.argv) > 2 else None
    off_csv = sys.argv[3] if len(sys.argv) > 3 else None

    print(">>> LIVE VSYNC-ON VALIDATION RUN <<<")
    analyze_window("HEAVY (2-12s)", load(vsync_csv, 2000, 12000))
    analyze_window("NORMAL (22-32s)", load(vsync_csv, 22000, 32000))

    if w6_csv:
        rs = load(w6_csv, 2000, 12000)
        hits = sum(1 for r in rs if r["spin_ms"] > 2.0)
        print(f"\n>>> [0e] PER-PASS W6 4ms SPIN VALIDATION (2-12s, n={len(rs)}) <<<")
        print(f"  hits(>2ms)={hits}/{len(rs)} ({100.0*hits/max(1,len(rs)):.1f}%)  mean_spin_ms={statistics.mean(r['spin_ms'] for r in rs):.3f}  mean_ft={statistics.mean(r['walker_total_ms'] for r in rs):.2f} ms")

    if off_csv:
        rs = load(off_csv, min_draws=0)[5:]
        print(f"\n>>> OFFLINE REPLAY PREDRAW SPLIT (frames 5..59, n={len(rs)}) <<<")
        for col in ["replay_work_ms", "predraw_ms", "predraw_srv_ms", "predraw_pso_ms", "predraw_other_ms", "draw_loop_ms", "draw_pso_ms", "walker_cpu_ms"]:
            print(stat_line(col, [r[col] for r in rs]))


if __name__ == "__main__":
    main()
