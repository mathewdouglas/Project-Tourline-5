#!/usr/bin/env python3
"""Step 2b attribution & causal-slope analyzer."""
import argparse
import csv
import glob
import math
import os
import statistics
import sys
from collections import Counter, defaultdict


def pct(vals, p):
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = (len(s) - 1) * (p / 100.0)
    lo = int(math.floor(idx))
    hi = min(len(s) - 1, lo + 1)
    frac = idx - lo
    return s[lo] * (1.0 - frac) + s[hi] * frac


def load_frame_csv(path, clk_lo=None, clk_hi=None, min_draws=500):
    all_rows = []
    with open(path, "r", newline="") as f:
        r = csv.DictReader(f)
        for row in r:
            try:
                if None in row or any(v is None for v in row.values()):
                    continue
                d = {k: float(v) for k, v in row.items()}
            except (ValueError, TypeError):
                continue
            all_rows.append(d)
    # Slice from the last race-start clock reset (clock_ms < 500 before clock_ms >= 2000)
    if clk_lo is not None and clk_lo >= 1000:
        start_idx = 0
        for i, d in enumerate(all_rows):
            if d["clock_ms"] < 500:
                start_idx = i
        all_rows = all_rows[start_idx:]
    rows = []
    for d in all_rows:
        if min_draws and d["draws"] < min_draws:
            continue
        if clk_lo is not None and d["clock_ms"] < clk_lo:
            continue
        if clk_hi is not None and d["clock_ms"] > clk_hi:
            continue
        rows.append(d)
    return rows


def cmd_accept(args):
    all_crit, all_wwrk, all_rwrk, all_gpu, all_wtot = [], [], [], [], []
    tot_frames = tot_rep_vb = tot_drop = 0
    for p in args.csvs:
        rows = load_frame_csv(p, 2000, 12000)
        if not rows:
            print(f"[WARN] empty 2-12s window: {p}")
            continue
        rep_vb = 0
        drop = 0
        prev_pc = prev_rc = None
        for r in rows:
            pc = int(r["dxgi_present_cnt"])
            rc = int(r["dxgi_refresh_cnt"])
            if prev_pc is not None and pc > prev_pc and rc > 0 and prev_rc > 0:
                dp = pc - prev_pc
                dr = rc - prev_rc
                if dr > dp:
                    rep_vb += (dr - dp)
                if dp > dr and dr > 0:
                    drop += (dp - dr)
            if pc > 0:
                prev_pc, prev_rc = pc, rc
        crits = [r["crit_work_ms"] for r in rows]
        wwrks = [r["walker_work_ms"] for r in rows]
        rwrks = [r["replay_work_ms"] for r in rows]
        wtots = [r["walker_total_ms"] for r in rows]
        gpus = [r["gpu_ms"] for r in rows]
        print(
            f"{os.path.basename(p)}: n={len(rows)} fps={len(rows)/10.0:.2f} "
            f"crit(mean={statistics.mean(crits):.2f} p99={pct(crits,99):.2f} p99.9={pct(crits,99.9):.2f} max={max(crits):.2f}) "
            f"wwrk_mean={statistics.mean(wwrks):.2f} rwrk_mean={statistics.mean(rwrks):.2f} gpu_mean={statistics.mean(gpus):.2f} "
            f"rep_vb={rep_vb} drop={drop}"
        )
        all_crit.extend(crits)
        all_wwrk.extend(wwrks)
        all_rwrk.extend(rwrks)
        all_gpu.extend(gpus)
        all_wtot.extend(wtots)
        tot_frames += len(rows)
        tot_rep_vb += rep_vb
        tot_drop += drop
    if all_crit:
        print("\n=== AGGREGATE (seconds 2-12) ===")
        print(f"Total frames: {tot_frames} ({tot_frames / (10.0 * max(1, len(args.csvs))):.2f} avg FPS)")
        print(f"DXGI GetFrameStatistics: repeated_vblanks={tot_rep_vb}, dropped_frames={tot_drop}")
        print(f"crit_work_ms   : mean={statistics.mean(all_crit):.2f} p95={pct(all_crit,95):.2f} p99={pct(all_crit,99):.2f} p99.9={pct(all_crit,99.9):.2f} max={max(all_crit):.2f}  [gate: p99.9<=15.5, max<=16.2]")
        print(f"walker_work_ms : mean={statistics.mean(all_wwrk):.2f} p99={pct(all_wwrk,99):.2f} max={max(all_wwrk):.2f}")
        print(f"replay_work_ms : mean={statistics.mean(all_rwrk):.2f} p99={pct(all_rwrk,99):.2f} max={max(all_rwrk):.2f}")
        print(f"walker_total_ms: mean={statistics.mean(all_wtot):.2f} p99={pct(all_wtot,99):.2f} max={max(all_wtot):.2f}")
        print(f"gpu_ms         : mean={statistics.mean(all_gpu):.2f} p99={pct(all_gpu,99):.2f} max={max(all_gpu):.2f}")


def cmd_timing(args):
    rows_h = load_frame_csv(args.csv, 2000, 12000)
    rows_n = load_frame_csv(args.csv, 22000, 32000)
    cols = [
        "draws", "gpu_ms", "replay_total_ms", "replay_work_ms",
        "wait_gpu_ms", "copy_early_ms", "housekeep_ms", "cmd_reset_ms",
        "predraw_ms", "draw_loop_ms", "postdraw_ms", "submit_ms",
        "present_ms", "move_next_ms", "walker_total_ms", "walker_work_ms",
        "walker_cpu_ms", "walker_wait_replay_ms", "walker_wait_vsync_ms",
        "walker_wait_gpu_ms", "gfkse_blk_ms", "gfkse_blk2_ms",
    ]
    for label, rows in [("HEAVY (2-12s)", rows_h), ("NORMAL (22-32s)", rows_n)]:
        if not rows:
            continue
        print(f"\n=== {label} (n={len(rows)}) ===")
        for c in cols:
            vals = [r[c] for r in rows]
            print(f"  {c:22s}: mean={statistics.mean(vals):7.2f}  p50={pct(vals,50):7.2f}  p95={pct(vals,95):7.2f}  max={max(vals):7.2f}")
        # Sample 3 representative frames (heavy: near max draws; normal: median draws)
        if "HEAVY" in label:
            sample = sorted(rows, key=lambda r: -r["draws"])[:3]
        else:
            s = sorted(rows, key=lambda r: r["walker_total_ms"])
            mid = len(s) // 2
            sample = s[max(0, mid - 1):mid + 2]
        print("  Sample 3 frames:")
        for r in sample:
            print(
                f"    f={int(r['frame'])} clk={int(r['clock_ms'])} draws={int(r['draws'])} "
                f"w_tot={r['walker_total_ms']:.2f} w_cpu={r['walker_cpu_ms']:.2f} w_wrep={r['walker_wait_replay_ms']:.2f} "
                f"r_tot={r['replay_total_ms']:.2f} r_wrk={r['replay_work_ms']:.2f} "
                f"[wg={r['wait_gpu_ms']:.2f} ce={r['copy_early_ms']:.2f} hk={r['housekeep_ms']:.2f} cr={r['cmd_reset_ms']:.2f} "
                f"pre={r['predraw_ms']:.2f} dl={r['draw_loop_ms']:.2f} pd={r['postdraw_ms']:.2f} sub={r['submit_ms']:.2f} "
                f"pres={r['present_ms']:.2f} mn={r['move_next_ms']:.2f}] gpu={r['gpu_ms']:.2f} gfkse_blk={r['gfkse_blk_ms']:.2f}"
            )


def ols_slope(xs, ys):
    n = len(xs)
    if n < 2:
        return 0.0
    mx = sum(xs) / n
    my = sum(ys) / n
    num = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    den = sum((x - mx) ** 2 for x in xs)
    return num / den if den > 1e-9 else 0.0


def cmd_slopes(args):
    # Expects files named <target>_<ms>ms_r<run>.csv in args.dir, plus base_0ms_r<run>.csv
    base_files = sorted(glob.glob(os.path.join(args.dir, "base_0ms_r*.csv")))
    targets = ["w6", "w4", "w5", "replay_block", "pso_lookup"]
    spins = [0.0, 1.0, 2.0, 4.0]
    for bucket, lo, hi in [("HEAVY (2-12s)", 2000, 12000), ("NORMAL (22-32s)", 22000, 32000)]:
        print(f"\n=== CAUSAL SLOPES: {bucket} ===")
        print(f"{'target':14s} {'0ms_ft':>8s} {'1ms_ft':>8s} {'2ms_ft':>8s} {'4ms_ft':>8s} {'ft_slope':>9s} {'gfk_slope':>10s} {'inj_4ms':>8s} {'hit_slope':>10s}")
        for tgt in targets:
            xs, ax, ft_ys, gk_ys = [], [], [], []
            by_ms = {}
            inj4 = 0.0
            hit_xs, hit_ft, hit_gk = [], [], []
            for sp in spins:
                if sp == 0.0:
                    files = base_files
                else:
                    files = sorted(glob.glob(os.path.join(args.dir, f"{tgt}_{int(sp)}ms_r*.csv")))
                if not files:
                    continue
                fts, gks, injs = [], [], []
                for fp in files:
                    rows = load_frame_csv(fp, lo, hi)
                    if not rows:
                        continue
                    fts.append(statistics.mean(r["walker_total_ms"] for r in rows))
                    gks.append(statistics.mean(r["gfkse_blk_ms"] for r in rows))
                    injs.append(statistics.mean(r["spin_ms"] for r in rows))
                    # Per-frame regression on actual spin_ms (handles targets that span multiple epochs)
                    if sp > 0.0:
                        hits = [r for r in rows if r["spin_ms"] > 0.5 * sp]
                        if hits:
                            hit_xs.append(statistics.mean(r["spin_ms"] for r in hits))
                            hit_ft.append(statistics.mean(r["walker_total_ms"] for r in hits))
                            hit_gk.append(statistics.mean(r["gfkse_blk_ms"] for r in hits))
                    else:
                        hit_xs.append(0.0)
                        hit_ft.append(statistics.mean(r["walker_total_ms"] for r in rows))
                        hit_gk.append(statistics.mean(r["gfkse_blk_ms"] for r in rows))
                if fts:
                    by_ms[sp] = statistics.mean(fts)
                    if sp == 4.0:
                        inj4 = statistics.mean(injs)
                    for ft, gk, inj in zip(fts, gks, injs):
                        xs.append(sp)
                        ax.append(inj)
                        ft_ys.append(ft)
                        gk_ys.append(gk)
            s_ft = ols_slope(ax, ft_ys) if max(ax, default=0) > 0.1 else 0.0
            s_gk = ols_slope(ax, gk_ys) if max(ax, default=0) > 0.1 else 0.0
            s_hit = ols_slope(hit_xs, hit_ft) if max(hit_xs, default=0) > 0.1 else 0.0
            print(
                f"{tgt:14s} "
                f"{by_ms.get(0.0,0):8.2f} {by_ms.get(1.0,0):8.2f} {by_ms.get(2.0,0):8.2f} {by_ms.get(4.0,0):8.2f} "
                f"{s_ft:+9.3f} {s_gk:+10.3f} {inj4:8.2f} {s_hit:+10.3f}"
            )


def cmd_w6(args):
    summary = {}
    events = []
    in_ea = False
    with open(args.path, "r") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("# W6_SUMMARY"):
                continue
            if line.startswith("passes="):
                for tok in line.split():
                    k, v = tok.split("=")
                    summary[k] = float(v)
            elif line.startswith("# EA_TRACE"):
                in_ea = True
            elif in_ea and not line.startswith("epoch,"):
                ep, clk, wid, op, ea, sz = line.split(",")
                events.append((int(ep), int(clk), int(wid), op, int(ea, 16), int(sz)))
    print("=== W6 INTERNALS (2-12s heavy window) ===")
    run_ms = summary.get("run_ms", 0.0)
    get_ms = summary.get("get_ms", 0.0)
    put_ms = summary.get("put_ms", 0.0)
    atom_ms = summary.get("atom_tot_ms", 0.0)
    ch_rd = summary.get("ch_rd_ms", 0.0)
    ch_wr = summary.get("ch_wr_ms", 0.0)
    # Note: spu_wrch wraps DMA+atomic too, so report both raw and non-overlapping
    dma_atom = get_ms + put_ms + atom_ms
    ch_other = max(0.0, (ch_rd + ch_wr) - dma_atom)
    guest_ms = max(0.0, run_ms - max(dma_atom, ch_rd + ch_wr))
    print(f"Passes: {int(summary.get('passes',0))}, Total run_ms: {run_ms:.1f} ms, Dispatch latency: {summary.get('disp_lat_ms',0):.1f} ms")
    if run_ms > 0:
        print(f"  Guest code execution : {guest_ms:8.1f} ms ({100*guest_ms/run_ms:5.1f}%)")
        print(f"  DMA GET              : {get_ms:8.1f} ms ({100*get_ms/run_ms:5.1f}%)  [{int(summary.get('get_n',0))} ops, {summary.get('get_mb',0):.1f} MiB]")
        print(f"  DMA PUT              : {put_ms:8.1f} ms ({100*put_ms/run_ms:5.1f}%)  [{int(summary.get('put_n',0))} ops, {summary.get('put_mb',0):.1f} MiB]")
        print(f"  Atomics (lockline)   : {atom_ms:8.1f} ms ({100*atom_ms/run_ms:5.1f}%)  [{int(summary.get('atom_n',0))} ops]")
        print(f"  Channel rd/wr (other): {ch_other:8.1f} ms ({100*ch_other/run_ms:5.1f}%)  [rd={ch_rd:.1f} ms/{int(summary.get('ch_rd_n',0))}, wr={ch_wr:.1f} ms/{int(summary.get('ch_wr_n',0))}]")
    # Analyze EA overlaps across frames
    w6_puts_by_ep = defaultdict(set)
    w6_gets_by_ep = defaultdict(set)
    w5_gets_by_ep = defaultdict(set)
    w4_gets_by_ep = defaultdict(set)
    for ep, clk, wid, op, ea, sz in events:
        # 4 KiB page granularity for fast overlap test
        p0 = ea >> 12
        p1 = (ea + max(1, sz) - 1) >> 12
        pages = range(p0, min(p1 + 1, p0 + 64))
        if wid == 6 and op == "PUT":
            w6_puts_by_ep[ep].update(pages)
        elif wid == 6 and op == "GET":
            w6_gets_by_ep[ep].update(pages)
        elif wid == 5 and op == "GET":
            w5_gets_by_ep[ep].update(pages)
        elif wid == 4 and op == "GET":
            w4_gets_by_ep[ep].update(pages)
    eps = sorted(w6_puts_by_ep.keys())
    if len(eps) >= 2:
        w6_next_ov = [len(w6_puts_by_ep[ep] & w6_gets_by_ep.get(ep + 1, set())) for ep in eps[:-1]]
        w5_same_ov = [len(w6_puts_by_ep[ep] & w5_gets_by_ep.get(ep, set())) for ep in eps]
        w5_next_ov = [len(w6_puts_by_ep[ep] & w5_gets_by_ep.get(ep + 1, set())) for ep in eps[:-1]]
        w4_same_ov = [len(w6_puts_by_ep[ep] & w4_gets_by_ep.get(ep, set())) for ep in eps]
        w4_next_ov = [len(w6_puts_by_ep[ep] & w4_gets_by_ep.get(ep + 1, set())) for ep in eps[:-1]]
        print(f"\nEA page overlaps across {len(eps)} frames (avg W6 PUT pages/frame = {statistics.mean(len(w6_puts_by_ep[e]) for e in eps):.1f}):")
        print(f"  W6(N) PUT -> W6(N+1) GET: avg {statistics.mean(w6_next_ov):.1f} pages (max {max(w6_next_ov)})")
        print(f"  W6(N) PUT -> W5(N)   GET: avg {statistics.mean(w5_same_ov):.1f} pages (max {max(w5_same_ov)})")
        print(f"  W6(N) PUT -> W5(N+1) GET: avg {statistics.mean(w5_next_ov):.1f} pages (max {max(w5_next_ov)})")
        print(f"  W6(N) PUT -> W4(N)   GET: avg {statistics.mean(w4_same_ov):.1f} pages (max {max(w4_same_ov)})")
        print(f"  W6(N) PUT -> W4(N+1) GET: avg {statistics.mean(w4_next_ov):.1f} pages (max {max(w4_next_ov)})")


def cmd_pso(args):
    frames = {int(r["frame"]): r for r in load_frame_csv(args.frame_csv)} if args.frame_csv else {}
    by_kind = Counter()
    by_nkind = Counter()
    field_counts = Counter()
    durs_by_kind = defaultdict(list)
    frames_with_create = set()
    frames_with_fplk = set()
    with open(args.pso_log, "r", newline="") as f:
        r = csv.DictReader(f)
        for row in r:
            clk = int(row["clock_ms"])
            if clk < 2000 or clk > 12000:
                continue
            fr = int(row["frame"])
            kind = row["kind"]
            nk = row["nearest_kind"]
            dur = float(row["dur_us"])
            by_kind[kind] += 1
            by_nkind[nk] += 1
            durs_by_kind[kind].append(dur)
            if kind == "fplk_hit":
                frames_with_fplk.add(fr)
            else:
                frames_with_create.add(fr)
            df = row["diff_fields"]
            if df and df != "-":
                for item in df.split("|"):
                    fld = item.split(":")[0]
                    field_counts[fld] += 1
    print("=== PSO ADDITIONS (seconds 2-12) ===")
    print("By kind:", dict(by_kind))
    for k, vs in durs_by_kind.items():
        print(f"  {k:12s}: n={len(vs)} mean={statistics.mean(vs):.1f} us p95={pct(vs,95):.1f} us max={max(vs):.1f} us sum={sum(vs)/1000.0:.2f} ms")
    print("By nearest_kind:", dict(by_nkind))
    print("Top differing fields:", field_counts.most_common(12))
    if frames:
        heavy = [r for r in frames.values() if 2000 <= r["clock_ms"] <= 12000]
        late = [r for r in heavy if r["walker_total_ms"] > 20.0]
        late_any = sum(1 for r in late if int(r["frame"]) in (frames_with_create | frames_with_fplk))
        late_new = sum(1 for r in late if int(r["frame"]) in frames_with_create)
        print(f"Late frames (>20 ms) in 2-12s: {len(late)} / {len(heavy)}")
        print(f"  Coinciding with ANY vp_fp add (incl fplk_hit): {late_any} ({100*late_any/max(1,len(late)):.1f}%)")
        print(f"  Coinciding with NEW compile/create           : {late_new} ({100*late_new/max(1,len(late)):.1f}%)")


def cmd_tmap(args):
    mode = None
    threads = []
    hists = []
    with open(args.path, "r") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("# THREAD_CPU"):
                mode = "thr"
                continue
            if line.startswith("# CORE_HIST"):
                mode = "hist"
                continue
            if line.startswith("tid,") or line.startswith("tag,"):
                continue
            if mode == "thr":
                p = line.split(",")
                threads.append((p[1], int(p[0]), float(p[4]), float(p[7])))
            elif mode == "hist":
                p = line.split(",")
                hists.append((p[0], int(p[1]), [int(x) for x in p[2:]]))
    print("=== THREAD CPU BUDGET (heavy 2-12s vs normal 22-32s) ===")
    for name, tid, hp, np in sorted(threads, key=lambda x: -x[2]):
        print(f"  {name:24s} (tid={tid:6d}): heavy={hp:6.1f}%  normal={np:6.1f}%")
    print(f"  TOTAL heavy cores: {sum(x[2] for x in threads)/100.0:.2f}  |  normal cores: {sum(x[3] for x in threads)/100.0:.2f}")
    print("\n=== LOGICAL CPU / P-CORE PLACEMENT (heavy 2-12s) ===")
    pcore_load = [0] * 6
    for tag, sub, cs in sorted(hists):
        tot = sum(cs)
        if tot == 0:
            continue
        pcores = [cs[2*i] + cs[2*i+1] for i in range(6)]
        top_p = sorted(range(6), key=lambda i: -pcores[i])[:2]
        for i in range(6):
            pcore_load[i] += pcores[i]
        label = f"{tag}[{sub}]" if tag != "spurs_lane" else f"W{sub>>4}.L{sub&0xF}"
        dist = " ".join(f"P{i}:{100*pcores[i]/tot:4.0f}%" for i in range(6) if pcores[i] > 0)
        print(f"  {label:18s} (n={tot:6d}): {dist}")


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p0 = sub.add_parser("accept")
    p0.add_argument("csvs", nargs="+")
    p1 = sub.add_parser("timing")
    p1.add_argument("csv")
    p2 = sub.add_parser("slopes")
    p2.add_argument("dir")
    p3 = sub.add_parser("w6")
    p3.add_argument("path")
    p4 = sub.add_parser("pso")
    p4.add_argument("pso_log")
    p4.add_argument("--frame-csv", default="")
    p5 = sub.add_parser("tmap")
    p5.add_argument("path")
    args = ap.parse_args()
    {"accept": cmd_accept, "timing": cmd_timing, "slopes": cmd_slopes, "w6": cmd_w6, "pso": cmd_pso, "tmap": cmd_tmap}[args.cmd](args)


if __name__ == "__main__":
    main()
