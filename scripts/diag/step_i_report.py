#!/usr/bin/env python3
"""Step I analyzer: I(a) walker tail, I(b) W6/W4 pricing, I(c) W4 timeline, I(d) replay tail, I(e) busy cores."""
import csv
import math
import os
import re
import statistics
import sys
from collections import defaultdict


def pct(vals, p):
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = (len(s) - 1) * (p / 100.0)
    lo = int(math.floor(idx))
    hi = min(len(s) - 1, lo + 1)
    return s[lo] * (1.0 - (idx - lo)) + s[hi] * (idx - lo)


def load_race_csv(path, lo=2000, hi=12000, min_draws=500):
    all_rows = []
    with open(path, "r", newline="") as f:
        for r in csv.DictReader(f):
            try:
                if None in r or any(v is None for v in r.values()):
                    continue
                all_rows.append({k: float(v) for k, v in r.items()})
            except (ValueError, TypeError):
                continue
    start_idx = 0
    for i, d in enumerate(all_rows):
        if d["clock_ms"] < 500:
            start_idx = i
    return [d for d in all_rows[start_idx:] if d["draws"] >= min_draws and lo <= d["clock_ms"] <= hi]


def analyze_ia_id(detail_csv):
    rows = load_race_csv(detail_csv)
    if not rows:
        print("No rows in", detail_csv)
        return
    wacts = [r["walker_active_ms"] for r in rows]
    p45, p55, p95 = pct(wacts, 45), pct(wacts, 55), pct(wacts, 95)
    med = [r for r in rows if p45 <= r["walker_active_ms"] <= p55]
    tail = [r for r in rows if r["walker_active_ms"] > p95]

    print(f"=== I(a) WALKER TAIL (heavy 2-12s: n={len(rows)}, median=[{p45:.2f}..{p55:.2f}]ms n={len(med)}, tail >p95({p95:.2f}ms) n={len(tail)}) ===")
    def summarize(lbl, grp):
        m_tot = [r["m_drawix_n"]+r["m_drawarr_n"]+r["m_mrun_n"]+r["m_subch_n"]+r["m_tex_n"]+r["m_surf_n"]+r["m_other_n"] for r in grp]
        draws = [r["draws"] for r in grp]
        wact  = [r["walker_active_ms"] for r in grp]
        wcpu  = [r["walker_cpu_ms"] for r in grp]
        wcyc  = [r["walker_cycles"] for r in grp]
        dix_ms = [r["m_drawix_ms"] for r in grp]
        darr_ms = [r["m_drawarr_ms"] for r in grp]
        mrun_ms = [r["m_mrun_ms"] for r in grp]
        sub_ms = [r["m_subch_ms"] for r in grp]
        tex_ms = [r["m_tex_ms"] for r in grp]
        srf_ms = [r["m_surf_ms"] for r in grp]
        oth_ms = [r["m_other_ms"] for r in grp]
        vtx_kb = [r["vtx_up_kb"] for r in grp]
        ix_kb  = [r["ix_up_kb"] for r in grp]
        per_draw_us = [1000.0 * r["m_drawix_ms"] / max(1.0, r["m_drawix_n"]) for r in grp]
        cyc_per_m = [r["walker_cycles"] / max(1.0, m) for r, m in zip(grp, m_tot)]
        eff_ghz = [r["walker_cycles"] / max(1.0, r["walker_active_ms"] * 1e6) for r in grp]
        nondraw_ms = [a + b + c + d + e for a, b, c, d, e in zip(mrun_ms, sub_ms, tex_ms, srf_ms, oth_ms)]
        print(f"  [{lbl}] walker_active={statistics.mean(wact):.2f}ms (cpu={statistics.mean(wcpu):.2f}ms) | draws={statistics.mean(draws):.0f} | draw_ix={statistics.mean(dix_ms):.2f}ms ({statistics.mean(per_draw_us):.2f} us/draw) | draw_arr={statistics.mean(darr_ms):.2f}ms")
        print(f"    non-draw split (sum={statistics.mean(nondraw_ms):.2f}ms): mrun(VP/const)={statistics.mean(mrun_ms):.2f}ms, subch1-7={statistics.mean(sub_ms):.2f}ms, tex_m={statistics.mean(tex_ms):.2f}ms, surf_m={statistics.mean(srf_ms):.2f}ms, other_m={statistics.mean(oth_ms):.2f}ms")
        print(f"    uploads: vtx={statistics.mean(vtx_kb):.0f} KiB, ix={statistics.mean(ix_kb):.0f} KiB | methods={statistics.mean(m_tot):.0f} | cyc/method={statistics.mean(cyc_per_m):.1f} | eff_GHz(cyc/wall)={statistics.mean(eff_ghz):.2f}")

    summarize("MEDIAN", med)
    summarize("TAIL>p95", tail)

    rwrks = [r["replay_work_ms"] for r in rows]
    rp45, rp55, rp95 = pct(rwrks, 45), pct(rwrks, 55), pct(rwrks, 95)
    rmed = [r for r in rows if rp45 <= r["replay_work_ms"] <= rp55]
    rtail = [r for r in rows if r["replay_work_ms"] > rp95]
    print(f"\n=== I(d) REPLAY TAIL (median=[{rp45:.2f}..{rp55:.2f}]ms n={len(rmed)}, tail >p95({rp95:.2f}ms) n={len(rtail)}) ===")
    for lbl, grp in [("MEDIAN", rmed), ("TAIL>p95", rtail)]:
        print(f"  [{lbl}] replay_work={statistics.mean(r['replay_work_ms'] for r in grp):.2f}ms | predraw={statistics.mean(r['predraw_ms'] for r in grp):.2f}ms (srv={statistics.mean(r['predraw_srv_ms'] for r in grp):.2f}ms) | "
              f"pso_sync={statistics.mean(r['pso_sync'] for r in grp):.2f} pso_fplk={statistics.mean(r['pso_fplk'] for r in grp):.2f} | "
              f"srv_tot={statistics.mean(r['srv_tot'] for r in grp):.0f} skip_a4={statistics.mean(r['srv_skip_a4'] for r in grp):.0f} wrote={statistics.mean(r['srv_wrote'] for r in grp):.0f} srv_write_ms={statistics.mean(r['srv_ms'] for r in grp):.2f}ms")


def analyze_ib_ic(w6log, frame_csv):
    print("\n=== I(b) W6 AND W4 RUNTIME-OP PRICING ===")
    lines = open(w6log, "r", errors="ignore").read().splitlines()
    in_tl = False
    qpf = 10000000.0
    tl = []
    for l in lines:
        if l.startswith("# PRICE_") or l.startswith("  rdch ") or l.startswith("  wrch ") or l.startswith("  GET_") or l.startswith("  PUT ") or l.startswith("  ATOMIC ") or l.startswith("  TOTAL_CH "):
            print(l)
        elif l.startswith("# W4_TIMELINE"):
            m = re.search(r"qpf=(\d+)", l)
            if m:
                qpf = float(m.group(1))
            in_tl = True
        elif in_tl and not l.startswith("epoch,") and "," in l:
            parts = l.split(",")
            if len(parts) == 7:
                tl.append((int(parts[0]), int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]), int(parts[5]), int(parts[6])))

    if tl:
        print(f"\n=== I(c) W4 PER-LANE TIMELINE (total passes recorded={len(tl)}) ===")
        # Group by frame epoch
        by_ep = defaultdict(list)
        for ev in tl:
            by_ep[ev[0]].append(ev)
        # Compute per-pass wake latency (start - disp) and run duration (end - start), and gap from last_w5_qpc
        wake_us, run_us, w5_gap_us = [], [], []
        by_lane_run = defaultdict(list)
        by_lane_wake = defaultdict(list)
        for ep, evs in by_ep.items():
            for (_, clk, lane, dq, sq, eq, w5q) in evs:
                r = (eq - sq) * 1e6 / qpf
                w = (sq - dq) * 1e6 / qpf if dq > 0 and sq >= dq else 0.0
                if 0 <= r < 500000:
                    run_us.append(r)
                    by_lane_run[lane].append(r)
                if 0 <= w < 500000:
                    wake_us.append(w)
                    by_lane_wake[lane].append(w)
                if w5q > 0 and dq >= w5q:
                    g = (dq - w5q) * 1e6 / qpf
                    if 0 <= g < 50000:
                        w5_gap_us.append(g)
        print(f"  All W4 passes: n={len(run_us)}, mean_run={statistics.mean(run_us):.1f}us (p95={pct(run_us,95):.1f}us), "
              f"mean_wake_lat(start-disp)={statistics.mean(wake_us):.1f}us (p95={pct(wake_us,95):.1f}us, p99={pct(wake_us,99):.1f}us), "
              f"mean_w5_to_disp={statistics.mean(w5_gap_us) if w5_gap_us else 0:.1f}us")
        # Per-epoch burst span across the 4 lanes
        burst_spans, burst_run_sum, burst_wake_sum, burst_idle_sum = [], [], [], []
        for ep, evs in by_ep.items():
            if len(evs) < 4:
                continue
            t0 = min(e[3] if e[3] > 0 else e[4] for e in evs)
            t1 = max(e[5] for e in evs)
            span_ms = (t1 - t0) * 1000.0 / qpf
            if span_ms <= 0.1 or span_ms > 100.0:
                continue
            rsum = sum((e[5] - e[4]) * 1000.0 / qpf for e in evs if e[5] >= e[4])
            wsum = sum((e[4] - e[3]) * 1000.0 / qpf for e in evs if e[3] > 0 and e[4] >= e[3])
            isum = max(0.0, 4.0 * span_ms - rsum - wsum)
            burst_spans.append(span_ms)
            burst_run_sum.append(rsum / 4.0)
            burst_wake_sum.append(wsum / 4.0)
            burst_idle_sum.append(isum / 4.0)
        if burst_spans:
            sp = statistics.mean(burst_spans)
            rn = statistics.mean(burst_run_sum)
            wk = statistics.mean(burst_wake_sum)
            idl = statistics.mean(burst_idle_sum)
            print(f"  Per-frame 4-lane W4 burst (n={len(burst_spans)} frames, mean span={sp:.2f}ms, p95={pct(burst_spans,95):.2f}ms):")
            print(f"    Per-lane avg: running={rn:.2f}ms ({100*rn/sp:.1f}%), waiting_to_be_woken={wk:.2f}ms ({100*wk/sp:.1f}%), idle/waiting_on_W5={idl:.2f}ms ({100*idl/sp:.1f}%)")
            # Late frames (span > p75)
            p75 = pct(burst_spans, 75)
            l_idx = [i for i, s in enumerate(burst_spans) if s > p75]
            if l_idx:
                lsp = statistics.mean(burst_spans[i] for i in l_idx)
                lrn = statistics.mean(burst_run_sum[i] for i in l_idx)
                lwk = statistics.mean(burst_wake_sum[i] for i in l_idx)
                lidl = statistics.mean(burst_idle_sum[i] for i in l_idx)
                print(f"    Late-burst (>p75={p75:.2f}ms, n={len(l_idx)}, mean span={lsp:.2f}ms): running={lrn:.2f}ms ({100*lrn/lsp:.1f}%), waiting_to_be_woken={lwk:.2f}ms ({100*lwk/lsp:.1f}%), idle/waiting_on_W5={lidl:.2f}ms ({100*lidl/lsp:.1f}%)")


def analyze_ie(tmap_csv):
    print("\n=== I(e) BUSY CORES IN HEAVY BUCKET (2-12s) ===")
    rows = []
    in_cpu = False
    for line in open(tmap_csv, "r", errors="ignore"):
        line = line.strip()
        if line == "# THREAD_CPU":
            in_cpu = True
            continue
        if line.startswith("# "):
            in_cpu = False
            continue
        if in_cpu and not line.startswith("tid,") and "," in line:
            parts = line.split(",")
            if len(parts) >= 5:
                rows.append((parts[1], float(parts[4]), float(parts[2]), float(parts[3])))
    rows.sort(key=lambda x: -x[1])
    tot_cores = sum(r[1] for r in rows) / 100.0
    print(f"  Total busy cores (2-12s): {tot_cores:.2f} cores (vs 6.49 pre-Front A)")
    for name, hp, hcpu, hwall in rows[:15]:
        print(f"    {name:24s}: {hp:6.1f}% ({hcpu:7.1f} ms / {hwall:7.1f} ms)")


if __name__ == "__main__":
    base = sys.argv[1] if len(sys.argv) > 1 else r"D:\pt5-replay\step_i"
    analyze_ia_id(os.path.join(base, "stepi_r1_detail.csv"))
    analyze_ib_ic(os.path.join(base, "stepi_r2_w6w4.log"), os.path.join(base, "stepi_r2_frame.csv"))
    analyze_ie(os.path.join(base, "stepi_r1_tmap.csv"))
