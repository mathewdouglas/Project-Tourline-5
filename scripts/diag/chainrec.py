#!/usr/bin/env python3
"""Reproducible causal chain analyzer for GT5P_CHAIN_REC CSV traces.

Reconstructs exact item-level chains across:
  RSX walker ('u','k','w','i','I')
  <-> W4 command-block publication ('P' -> immediate 'J' on same tid -> (w4_hd_q, job_idx))
  <-> WWS queue slot lifecycle ('E','B','A','C' keyed by (wid, q, slot, slot_gen))
  <-> WWS job completion & dependency fan-in ('J','j','d','R' keyed by dep_ea)
  <-> SPURS ready-count / dispatch / lane runs ('K','r','D','l','L')

Reports matched, ambiguous, dropped, and window-edge/missing counts honestly;
P/J/A associations require a valid direct publication identity. Temporal matching
is still a candidate association, not proof of a complete upstream dependency.
Legacy 'E' means a WWS claim-cursor advance, NOT producer enqueue. A/C delimit
inflight progress occupancy, including manager/DMA/preemption, not body-only CPU.
"""
from __future__ import annotations

import argparse
import bisect
import statistics
from collections import Counter, defaultdict
from pathlib import Path


def parse_trace(path: Path):
    meta = {}
    hd_to_wid = {}
    events = []
    with path.open("r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("# chainrec "):
                for tok in line.split()[3:]:
                    if "=" in tok:
                        k, v = tok.split("=", 1)
                        meta[k] = v
                continue
            if line.startswith("# hd_ea"):
                for tok in line.split()[2:]:
                    if "=" in tok:
                        wk, ea_s = tok.split("=", 1)
                        wid = int(wk[1:])
                        hd_to_wid[int(ea_s, 16)] = wid
                continue
            if line.startswith("qpc,"):
                continue
            parts = line.split(",")
            if len(parts) < 7:
                continue
            events.append((
                int(parts[0]),
                int(parts[1]),
                parts[2],
                int(parts[3], 16),
                int(parts[4], 16),
                int(parts[5], 16),
                int(parts[6], 16),
                len(events),
            ))
    events.sort(key=lambda e: (e[0], e[7]))
    return meta, hd_to_wid, events


def qpc_to_ms(dq: int, freq: float) -> float:
    return (dq * 1000.0) / freq


def fmt_stats(vals: list[float]) -> str:
    if not vals:
        return "n=0"
    s = sorted(vals)
    n = len(s)
    med = s[n // 2]
    p90 = s[min(n - 1, int(0.90 * n))]
    return f"n={n} med={med:.3f} p90={p90:.3f} max={s[-1]:.3f} mean={statistics.mean(s):.3f} ms"


def valid_publication_identity(pe, hd_to_wid) -> bool:
    """Reject unknown active slots; a nearby completion cannot replace missing identity."""
    wid = (pe[3] >> 16) & 0xFF
    active_slot = pe[3] & 0xFFFF
    hd_q = pe[5]
    return active_slot < 3 and hd_to_wid.get(hd_q & ~127) == wid and (hd_q & 127) < 4


def analyze(path: Path, show_chains: int = 3) -> int:
    meta, hd_to_wid, events = parse_trace(path)
    freq = float(meta.get("qpc_freq", "10000000"))
    q0 = int(meta.get("qpc_start", str(events[0][0] if events else 0)))

    print(f"=== CHAINREC ANALYSIS: {path.name} ===")
    print("CAUTION: E=claim-cursor advance, not enqueue; A/C=progress occupancy WALL, not compute CPU.")
    print(
        f"Window: {meta.get('win_ms', '?')} ms | Quiesce: {meta.get('quiesce_ms', '?')} ms | "
        f"Proc CPU: {meta.get('proc_cpu_ms', '?')} ms | Watched wids: {meta.get('watched_wids', '?')} | "
        f"Events: {len(events)} | Dropped: {meta.get('dropped', '?')}"
    )
    if hd_to_wid:
        print("WWS hd_ea map:", " ".join(f"w{w}=0x{ea:08X}" for ea, w in sorted(hd_to_wid.items(), key=lambda x: x[1])))

    counts = Counter(e[2] for e in events)
    print("Event counts:", " ".join(f"{k}={v}" for k, v in sorted(counts.items())))

    # Index events by type and per-thread sequence for exact P -> J binding
    u_evs = []
    k_by_seq = defaultdict(list)  # seq = e[5] (c)
    w_by_seq = defaultdict(list)  # seq = e[5] (c)
    E_by_key = {}                 # (wid, q, slot, gen) -> ev
    A_by_wqs = defaultdict(list)  # (wid, q, slot) -> [ev]
    C_by_wqs = defaultdict(list)  # (wid, q, slot) -> [ev]
    P_evs = []
    J_by_tid = defaultdict(list)
    d_evs = []
    R_evs = []
    K_evs = []
    r_evs = []
    D_evs = []
    l_evs = []
    L_evs = []
    B_evs = []

    for e in events:
        qpc, tid, k, a, b, c, d, idx = e
        if k == "u":
            u_evs.append(e)
        elif k == "k":
            k_by_seq[c].append(e)
        elif k == "w":
            w_by_seq[c].append(e)
        elif k == "E":
            wid = (a >> 16) & 0xFF
            q = (a >> 8) & 0xFF
            slot = b & 0xFFFF
            gen = d
            E_by_key[(wid, q, slot, gen)] = e
        elif k == "B":
            B_evs.append(e)
        elif k == "A":
            wid = (a >> 16) & 0xFF
            q = (a >> 8) & 0xFF
            slot = b & 0xFFFF
            A_by_wqs[(wid, q, slot)].append(e)
        elif k == "C":
            wid = (a >> 16) & 0xFF
            q = (a >> 8) & 0xFF
            slot = b & 0xFFFF
            C_by_wqs[(wid, q, slot)].append(e)
        elif k == "P":
            P_evs.append(e)
        elif k == "J":
            J_by_tid[tid].append(e)
        elif k == "d":
            d_evs.append(e)
        elif k == "R":
            R_evs.append(e)
        elif k == "K":
            K_evs.append(e)
        elif k == "r":
            r_evs.append(e)
        elif k == "D":
            D_evs.append(e)
        elif k == "l":
            l_evs.append(e)
        elif k == "L":
            L_evs.append(e)

    # Bind each 'P' to its immediate subsequent 'J' on the EXACT same thread (within 1 ms)
    J_qpc_by_tid = {tid: [je[0] for je in jlist] for tid, jlist in J_by_tid.items()}
    P_bound = []  # (pe, je_or_none)
    P_by_cmd = defaultdict(list)
    pj_ok = pj_miss = pj_invalid = pj_identity_mismatch = 0
    for pe in P_evs:
        if not valid_publication_identity(pe, hd_to_wid):
            pj_invalid += 1
            continue
        tid = pe[1]
        jlist = J_by_tid.get(tid, [])
        jq = J_qpc_by_tid.get(tid, [])
        pos = bisect.bisect_left(jq, pe[0])
        je = None
        if pos < len(jlist) and (jlist[pos][0] - pe[0]) <= int(0.002 * freq):
            if (jlist[pos][4], jlist[pos][5]) != (pe[5], pe[6]):
                pj_identity_mismatch += 1
                continue
            je = jlist[pos]
            pj_ok += 1
        else:
            pj_miss += 1
        P_bound.append((pe, je))
        P_by_cmd[pe[4]].append((pe, je))

    # 1. Cycle segmentation from 'u'
    cycles = []
    for ci in range(len(u_evs) - 1):
        t0 = u_evs[ci][0]
        t1 = u_evs[ci + 1][0]
        dur_ms = qpc_to_ms(t1 - t0, freq)
        cycles.append((ci, t0, t1, dur_ms))
    norm_cycs = [c for c in cycles if c[3] <= 20.0]
    late_cycs = [c for c in cycles if c[3] > 20.0]
    print(f"\nCycles (from 'u'): total={len(cycles)}, normal(<=20ms)={len(norm_cycs)}, late(>20ms)={len(late_cycs)}")
    if cycles:
        print("  Cycle wall:", fmt_stats([c[3] for c in cycles]))
    if B_evs:
        b_wids = Counter(((e[3] >> 16) & 0xFF) for e in B_evs)
        print(f"  Queue bursts ('B', delta>64): {len(B_evs)} (" + ", ".join(f"w{w}:{c}" for w, c in sorted(b_wids.items())) + ")")

    # 2. Match 'k' -> 'w' by exact park_seq (field c = e[5])
    all_seqs = sorted(set(k_by_seq.keys()) | set(w_by_seq.keys()))
    kw_matched = []
    kw_missing_k = kw_missing_w = kw_ambig = 0
    for seq in all_seqs:
        ks = k_by_seq.get(seq, [])
        ws = w_by_seq.get(seq, [])
        if len(ks) == 1 and len(ws) == 1:
            kw_matched.append((seq, ks[0], ws[0]))
        elif len(ks) == 0:
            kw_missing_k += 1
        elif len(ws) == 0:
            kw_missing_w += 1
        else:
            kw_ambig += 1
    print(f"\nWalker park-jump -> covering-PUT ('k'->'w' by exact park_seq):")
    print(f"  matched={len(kw_matched)}, missing_k={kw_missing_k}, missing_w={kw_missing_w}, ambiguous={kw_ambig}")
    print(f"  P identity: valid={len(P_evs)-pj_invalid}, INVALID={pj_invalid}; invalid records excluded from item chains")
    print(f"  P -> same-tid J candidates: matched={pj_ok}, missing={pj_miss}, identity_mismatch={pj_identity_mismatch}")

    # 3. Correlate each (k, w) to exact 'P' (cmd_slot_ea == w.a == put_ea) -> 'J' -> 'A' -> 'E'
    p_matched = p_ambig = p_missing = 0
    e_matched = e_window_edge = e_missing = 0
    w4_chains = []
    u_starts = [c[1] for c in cycles]

    for seq, ke, we in kw_matched:
        ci = bisect.bisect_right(u_starts, we[0]) - 1
        is_late = False
        cyc_dur = 0.0
        cyc_t0 = q0
        if 0 <= ci < len(cycles) and cycles[ci][1] <= we[0] <= cycles[ci][2]:
            cyc_t0 = cycles[ci][1]
            cyc_dur = cycles[ci][3]
            is_late = cyc_dur > 20.0
        else:
            ci = -1

        put_ea = we[3]  # w.a = covering PUT EA
        park_ea = ke[4] # k.b = parked EA
        wait_ms = qpc_to_ms(we[0] - ke[0], freq)
        # Match P where P.b == put_ea (or park_ea) and P.tid == w.tid within +-2ms
        cands = [
            (pe, je)
            for (pe, je) in P_by_cmd.get(put_ea, [])
            if pe[1] == we[1] and abs(we[0] - pe[0]) <= int(0.002 * freq)
        ]
        pe = je = None
        if len(cands) == 1:
            pe, je = cands[0]
            p_matched += 1
        elif len(cands) > 1:
            before = [(p, j) for (p, j) in cands if p[0] <= we[0]]
            if len(before) == 1:
                pe, je = before[0]
                p_matched += 1
            else:
                p_ambig += 1
        else:
            p_missing += 1

        enq_ev = acq_ev = comp_ev = None
        w4_wid = w4_q = w4_slot = w4_gen = None
        if pe is not None and je is not None:
            hd_q = je[4]
            w4_hd = hd_q & ~127
            w4_q = hd_q & 3
            w4_slot = je[5] & 0xFFFF
            w4_wid = hd_to_wid.get(w4_hd)
            if w4_wid is not None:
                # Find the exact 'A' event for (w4_wid, w4_q, w4_slot) immediately preceding pe[0]
                a_list = [ae for ae in A_by_wqs.get((w4_wid, w4_q, w4_slot), []) if ae[0] <= pe[0]]
                if a_list:
                    acq_ev = a_list[-1]
                    w4_gen = acq_ev[6]
                    if w4_gen == 0:
                        e_window_edge += 1
                    else:
                        enq_ev = E_by_key.get((w4_wid, w4_q, w4_slot, w4_gen))
                        if enq_ev is not None:
                            e_matched += 1
                        else:
                            e_missing += 1
                else:
                    e_window_edge += 1

        w4_chains.append({
            "seq": seq, "ci": ci, "is_late": is_late, "cyc_t0": cyc_t0, "cyc_dur": cyc_dur,
            "ke": ke, "we": we, "pe": pe, "je": je, "acq": acq_ev, "enq": enq_ev,
            "w4_wid": w4_wid, "w4_q": w4_q, "w4_slot": w4_slot, "w4_gen": w4_gen,
            "wait_ms": wait_ms, "put_ea": put_ea, "park_ea": park_ea,
        })

    print(f"\nW4 covering-PUT -> valid 'P' -> 'J' -> ('A', 'E') candidate association:")
    print(f"  'P' matched={p_matched}, ambiguous={p_ambig}, missing={p_missing}")
    print(f"  'E' matched={e_matched}, window_edge(gen=0/pre-window)={e_window_edge}, missing={e_missing}")

    # 4. Walker idle ('i' -> 'I') decomposition: park-jump vs non-park (GET==PUT) waits!
    idle_intervals = []  # (t0, t1, dur_ms, get_ea, seq, is_park, ci)
    open_i = None
    for e in events:
        if e[2] == "i":
            open_i = e
        elif e[2] == "I" and open_i is not None:
            t0, t1 = open_i[0], e[0]
            dur = qpc_to_ms(t1 - t0, freq)
            seq = open_i[5]
            # Is this idle interval inside a k->w park-jump for this seq?
            ks = k_by_seq.get(seq, [])
            is_park = bool(ks and ks[0][0] <= t0 and abs(ks[0][4] - open_i[4]) < 256)
            ci = bisect.bisect_right(u_starts, t1) - 1
            if not (0 <= ci < len(cycles) and cycles[ci][1] <= t1 <= cycles[ci][2]):
                ci = -1
            idle_intervals.append((t0, t1, dur, open_i[4], seq, is_park, ci))
            open_i = None

    park_idles = [x for x in idle_intervals if x[5]]
    nonpark_idles = [x for x in idle_intervals if not x[5]]
    park_with_w = [x for x in park_idles if x[4] in w_by_seq]
    park_no_w = [x for x in park_idles if x[4] not in w_by_seq]
    w_to_I_ms = []
    for t0, t1, dur, ea, seq, _, ci in park_with_w:
        we = w_by_seq[seq][0]
        if t1 >= we[0]:
            w_to_I_ms.append(qpc_to_ms(t1 - we[0], freq))
    n_cyc = max(1, len(cycles))
    print(f"\nWalker idle ('i' -> 'I') breakdown (total={len(idle_intervals)}, sum={sum(x[2] for x in idle_intervals):.2f} ms, {sum(x[2] for x in idle_intervals)/n_cyc:.2f} ms/cyc):")
    print(f"  Park-jump idle:       sum={sum(x[2] for x in park_idles):.2f} ms ({sum(x[2] for x in park_idles)/n_cyc:.2f} ms/cyc) | {fmt_stats([x[2] for x in park_idles])}")
    print(f"    with 'w' wake:      sum={sum(x[2] for x in park_with_w):.2f} ms ({sum(x[2] for x in park_with_w)/n_cyc:.2f} ms/cyc) | {fmt_stats([x[2] for x in park_with_w])}")
    print(f"    'w' -> 'I' OS wake: sum={sum(w_to_I_ms):.2f} ms ({sum(w_to_I_ms)/n_cyc:.2f} ms/cyc) | {fmt_stats(w_to_I_ms)}")
    print(f"    NO 'w' (timeout!):  sum={sum(x[2] for x in park_no_w):.2f} ms ({sum(x[2] for x in park_no_w)/n_cyc:.2f} ms/cyc) | {fmt_stats([x[2] for x in park_no_w])}")
    print(f"  Non-park (GET=PUT):   sum={sum(x[2] for x in nonpark_idles):.2f} ms ({sum(x[2] for x in nonpark_idles)/n_cyc:.2f} ms/cyc) | {fmt_stats([x[2] for x in nonpark_idles])}")
    if park_no_w:
        top_nw = sorted(park_no_w, key=lambda x: -x[2])[:5]
        print("  Top 5 park-jump NO-'w' waits (timeout or non-covering wake):")
        for t0, t1, dur, ea, seq, _, ci in top_nw:
            print(f"    cyc={ci} seq={seq} dur={dur:.3f} ms park_ea=0x{ea:08X}")
    if nonpark_idles:
        top_np = sorted(nonpark_idles, key=lambda x: -x[2])[:5]
        print("  Top 5 non-park idle waits:")
        for t0, t1, dur, ea, seq, _, ci in top_np:
            # Find which workloads were running/dispatched during [t0..t1]
            d_wids = Counter(e[3] for e in D_evs if t0 <= e[0] <= t1)
            k_wids = Counter(e[3] for e in K_evs if t0 <= e[0] <= t1)
            j_wids = Counter(((e[3] >> 16) & 0xFF) for e in events if e[2] == "J" and t0 <= e[0] <= t1)
            print(f"    cyc={ci} dur={dur:.3f} ms ea=0x{ea:08X} | during wait: D={dict(sorted(d_wids.items()))} K={dict(sorted(k_wids.items()))} J={dict(sorted(j_wids.items()))}")

    # 5. Dependency counter & ready-store summary
    dep_fires = defaultdict(list)
    for de in d_evs:
        qpc, tid, _, a, dep_ea, dep_word, hd_q, _ = de
        src_wid = (a >> 16) & 0xFF
        if src_wid == 0xFF:
            src_wid = -1
        old_cnt = (dep_word >> 16) & 0xFFFF
        tgt_wid = (dep_word >> 8) & 0xFF
        rdy_val = dep_word & 0xFF
        if old_cnt == 1 and rdy_val != 0:
            dep_fires[tgt_wid].append((qpc, src_wid, dep_ea, old_cnt, rdy_val, hd_q))

    print("\nWWS dependency counter triggers ('d' with old_cnt==1 && ready_val!=0):")
    for tw in sorted(dep_fires.keys()):
        srcs = Counter(x[1] for x in dep_fires[tw])
        src_str = ", ".join(f"w{sw}:{cnt}" for sw, cnt in srcs.most_common())
        print(f"  -> target w{tw}: {len(dep_fires[tw])} triggers (by src_wid: {src_str})")

    # 5. Stage QPC WALL gaps
    for label, filt in [
        ("ALL", lambda x: True),
        ("NORMAL (<=20ms)", lambda x: x["ci"] >= 0 and not x["is_late"]),
        ("LATE (>20ms)", lambda x: x["ci"] >= 0 and x["is_late"]),
    ]:
        sub = [x for x in w4_chains if filt(x)]
        if not sub:
            continue
        park_to_wake = [x["wait_ms"] for x in sub]
        enq_to_acq = [qpc_to_ms(x["acq"][0] - x["enq"][0], freq) for x in sub if x["enq"] and x["acq"]]
        acq_to_pub = [qpc_to_ms(x["pe"][0] - x["acq"][0], freq) for x in sub if x["acq"] and x["pe"]]
        pub_to_wake = [qpc_to_ms(x["we"][0] - x["pe"][0], freq) for x in sub if x["pe"]]
        enq_to_wake = [qpc_to_ms(x["we"][0] - x["enq"][0], freq) for x in sub if x["enq"]]
        enq_after_park = [qpc_to_ms(x["enq"][0] - x["ke"][0], freq) for x in sub if x["enq"] and x["enq"][0] > x["ke"][0]]
        enq_before_park = [qpc_to_ms(x["ke"][0] - x["enq"][0], freq) for x in sub if x["enq"] and x["enq"][0] <= x["ke"][0]]
        print(f"\nStage QPC WALL gaps [{label}] (waits={len(sub)}, sum_wait={sum(park_to_wake):.2f} ms):")
        print(f"  k -> w (walker park->wake):     {fmt_stats(park_to_wake)}")
        print(f"  E -> A (W4 claim-cursor->inflight):   {fmt_stats(enq_to_acq)}")
        print(f"  A -> P (W4 acquire->publish):   {fmt_stats(acq_to_pub)}")
        print(f"  P -> w (publish->covering PUT): {fmt_stats(pub_to_wake)}")
        print(f"  E -> w (W4 claim-cursor->wake):      {fmt_stats(enq_to_wake)}")
        print(f"  E AFTER k (wait before E!):     {fmt_stats(enq_after_park)}")
        print(f"  E BEFORE k (claim-cursor already advanced):    {fmt_stats(enq_before_park)}")

    # 6. Per-cycle breakdown of long waits (> 1.0 ms): how much happens BEFORE E vs E->A vs A->w!
    big_waits = [x for x in w4_chains if x["wait_ms"] >= 0.5]
    if big_waits:
        pre_e_sum = 0.0
        e_to_a_sum = 0.0
        a_to_w_sum = 0.0
        unmatched_sum = 0.0
        n_pre_e = n_e_before_k = n_unm = 0
        for x in big_waits:
            k_t, w_t = x["ke"][0], x["we"][0]
            if x["enq"] and x["acq"]:
                e_t, a_t = x["enq"][0], x["acq"][0]
                if e_t > k_t:
                    n_pre_e += 1
                    pre_e_sum += qpc_to_ms(e_t - k_t, freq)
                    e_to_a_sum += qpc_to_ms(max(a_t, e_t) - e_t, freq)
                    a_to_w_sum += qpc_to_ms(w_t - max(a_t, e_t), freq)
                else:
                    n_e_before_k += 1
                    if a_t > k_t:
                        e_to_a_sum += qpc_to_ms(a_t - k_t, freq)
                        a_to_w_sum += qpc_to_ms(w_t - a_t, freq)
                    else:
                        a_to_w_sum += qpc_to_ms(w_t - k_t, freq)
            else:
                n_unm += 1
                unmatched_sum += x["wait_ms"]
        tot = pre_e_sum + e_to_a_sum + a_to_w_sum + unmatched_sum
        print(f"\nLong walker waits (>=0.5 ms, n={len(big_waits)}, total={tot:.2f} ms):")
        print(f"  k -> E (before observed W4 claim-cursor advance): {pre_e_sum:.2f} ms ({100.0*pre_e_sum/tot:.1f}%, count={n_pre_e})")
        print(f"  max(k,E) -> A (claim-cursor to inflight marker): {e_to_a_sum:.2f} ms ({100.0*e_to_a_sum/tot:.1f}%)")
        print(f"  max(k,A) -> w (W4 inflight progress interval):     {a_to_w_sum:.2f} ms ({100.0*a_to_w_sum/tot:.1f}%)")
        print(f"  unmatched (no E/A):                    {unmatched_sum:.2f} ms ({100.0*unmatched_sum/tot:.1f}%, count={n_unm})")

    # 7. Coalesce consecutive parks on the SAME park_ea into logical stall episodes!
    # When WaitForSingleObject times out (no 'w'), the walker re-parks on the SAME park_ea
    # with seq+1, seq+2, ... until the covering 'w' finally lands.
    k_sorted = sorted([e for e in events if e[2] == "k"], key=lambda e: e[0])
    episodes = []  # list of dicts: park_ea, first_k, last_k, we, pe, je, acq, enq, n_parks, total_ms, ...
    cur_ep = None
    chain_by_seq = {ch["seq"]: ch for ch in w4_chains}
    for ke in k_sorted:
        seq = ke[5]
        ea = ke[4]
        ch = chain_by_seq.get(seq)
        if cur_ep is not None and cur_ep["park_ea"] == ea and cur_ep["we"] is None:
            cur_ep["last_k"] = ke
            cur_ep["n_parks"] += 1
            cur_ep["seqs"].append(seq)
            if ch is not None:
                cur_ep["we"] = ch["we"]
                cur_ep["ch"] = ch
                episodes.append(cur_ep)
                cur_ep = None
        else:
            if cur_ep is not None:
                episodes.append(cur_ep)
            cur_ep = {
                "park_ea": ea,
                "first_k": ke,
                "last_k": ke,
                "n_parks": 1,
                "seqs": [seq],
                "we": ch["we"] if ch is not None else None,
                "ch": ch,
            }
            if cur_ep["we"] is not None:
                episodes.append(cur_ep)
                cur_ep = None
    if cur_ep is not None:
        episodes.append(cur_ep)

    ep_resolved = [ep for ep in episodes if ep["we"] is not None]
    ep_multi = [ep for ep in ep_resolved if ep["n_parks"] > 1]
    ep_tot_ms = [qpc_to_ms(ep["we"][0] - ep["first_k"][0], freq) for ep in ep_resolved]
    ep_pre_e_ms = 0.0
    ep_e_to_a_ms = 0.0
    ep_a_to_w_ms = 0.0
    ep_unm_ms = 0.0
    ep_pre_e_n = 0
    for ep in ep_resolved:
        k0 = ep["first_k"][0]
        w_t = ep["we"][0]
        ch = ep["ch"]
        if ch and ch["enq"] and ch["acq"]:
            e_t, a_t = ch["enq"][0], ch["acq"][0]
            if e_t > k0:
                ep_pre_e_n += 1
                ep_pre_e_ms += qpc_to_ms(e_t - k0, freq)
                ep_e_to_a_ms += qpc_to_ms(max(a_t, e_t) - e_t, freq)
                ep_a_to_w_ms += qpc_to_ms(w_t - max(a_t, e_t), freq)
            else:
                if a_t > k0:
                    ep_e_to_a_ms += qpc_to_ms(a_t - k0, freq)
                    ep_a_to_w_ms += qpc_to_ms(w_t - a_t, freq)
                else:
                    ep_a_to_w_ms += qpc_to_ms(w_t - k0, freq)
        else:
            ep_unm_ms += qpc_to_ms(w_t - k0, freq)
    ep_sum = ep_pre_e_ms + ep_e_to_a_ms + ep_a_to_w_ms + ep_unm_ms
    print(f"\nCoalesced same-park_ea stall episodes (resolved={len(ep_resolved)}, multi-park/timeout={len(ep_multi)}, sum={ep_sum:.2f} ms, {ep_sum/n_cyc:.2f} ms/cyc):")
    print(f"  Episode first_k -> w:                 {fmt_stats(ep_tot_ms)}")
    if ep_sum > 0:
        print(f"  first_k -> E (before observed W4 claim-cursor advance): {ep_pre_e_ms:.2f} ms ({100.0*ep_pre_e_ms/ep_sum:.1f}%, {ep_pre_e_ms/n_cyc:.2f} ms/cyc, count={ep_pre_e_n})")
        print(f"  max(k0,E) -> A (claim-cursor to inflight marker):        {ep_e_to_a_ms:.2f} ms ({100.0*ep_e_to_a_ms/ep_sum:.1f}%, {ep_e_to_a_ms/n_cyc:.2f} ms/cyc)")
        print(f"  max(k0,A) -> w (W4 inflight progress interval):   {ep_a_to_w_ms:.2f} ms ({100.0*ep_a_to_w_ms/ep_sum:.1f}%, {ep_a_to_w_ms/n_cyc:.2f} ms/cyc)")
        print(f"  unmatched (no E/A):                   {ep_unm_ms:.2f} ms ({100.0*ep_unm_ms/ep_sum:.1f}%)")

    # Dump top coalesced episodes with full upstream W5/W6/W1/PPU activity!
    top_eps = sorted(ep_resolved, key=lambda ep: -(ep["we"][0] - ep["first_k"][0]))
    for idx, ep in enumerate(top_eps[:show_chains]):
        ch = ep["ch"]
        t0 = ch["cyc_t0"]
        k0 = ep["first_k"][0]
        w_t = ep["we"][0]
        dur = qpc_to_ms(w_t - k0, freq)
        enq, acq, pe, je = ch["enq"], ch["acq"], ch["pe"], ch["je"]
        print(f"\n=== TOP COALESCED STALL EPISODE #{idx+1}: seqs={ep['seqs']} ({ep['n_parks']} parks) cyc={ch['ci']} ({ch['cyc_dur']:.2f} ms) total_wait={dur:.3f} ms ea=0x{ep['park_ea']:08X} ===")
        print(f"  [+{qpc_to_ms(k0-t0, freq):7.3f} ms] first_k(seq={ep['seqs'][0]}) walker parked on 0x{ep['park_ea']:08X}")
        if enq:
            sw = enq[3] & 0xFF
            sw_s = "PPU" if sw == 0xFF else f"w{sw}"
            print(f"  [+{qpc_to_ms(enq[0]-t0, freq):7.3f} ms] E(w{ch['w4_wid']},q{ch['w4_q']},slot={ch['w4_slot']},gen={ch['w4_gen']}) by {sw_s} (pre-E wait={qpc_to_ms(enq[0]-k0, freq):.3f} ms)")
        if acq:
            print(f"  [+{qpc_to_ms(acq[0]-t0, freq):7.3f} ms] A(w{ch['w4_wid']},q{ch['w4_q']},slot={ch['w4_slot']},gen={ch['w4_gen']}) on spu={acq[3]&0xFF}")
        if pe and je:
            print(f"  [+{qpc_to_ms(pe[0]-t0, freq):7.3f} ms] P/w(w{ch['w4_wid']},tid={pe[1]}) cmd_slot_ea=0x{pe[4]:08X} job_idx={je[5]}")
        # Summarize what ran on EVERY workload during [k0 .. E or w_t]
        end_t = enq[0] if (enq and enq[0] > k0) else w_t
        j_cnt = Counter(((e[3] >> 16) & 0xFF) for e in events if e[2] == "J" and k0 <= e[0] <= end_t)
        d_cnt = Counter(e[3] for e in D_evs if k0 <= e[0] <= end_t)
        k_cnt = Counter(e[3] for e in K_evs if k0 <= e[0] <= end_t)
        dep_trig = []
        for de in d_evs:
            if k0 <= de[0] <= end_t:
                oc = (de[5] >> 16) & 0xFFFF
                tw = (de[5] >> 8) & 0xFF
                rv = de[5] & 0xFF
                sw = (de[3] >> 16) & 0xFF
                if oc == 1 and rv != 0:
                    dep_trig.append((de[0], sw, tw, de[4], rv))
        print(f"  Activity during [first_k .. E] ({qpc_to_ms(end_t-k0, freq):.3f} ms):")
        print(f"    Jobs completed ('J'): {dict(sorted(j_cnt.items()))}")
        print(f"    SPURS dispatches ('D'): {dict(sorted(d_cnt.items()))}")
        print(f"    PPU ready stores ('K'): {dict(sorted(k_cnt.items()))}")
        if dep_trig:
            w4_trigs = [x for x in dep_trig if x[2] == 4]
            other_trigs = Counter((x[1], x[2]) for x in dep_trig if x[2] != 4)
            print(f"    Dep triggers -> w4: {[(f'+{qpc_to_ms(x[0]-t0, freq):.3f}ms', f'w{x[1]}->w{x[2]}', f'dep=0x{x[3]:08X}', f'rdy={x[4]}') for x in w4_trigs]}")
            print(f"    Dep triggers -> other: {dict(other_trigs)}")
        # Lane occupancy (l -> L) and W6 A -> C inflight progress occupancy during [k0 .. end_t]
        ep_dur = max(1e-9, qpc_to_ms(end_t - k0, freq))
        occ_parts = []
        for wid in (1, 4, 5, 6):
            active = 0
            b_st = None
            b_q = 0
            l_q = 0
            l_st = {}
            for e in events:
                if e[0] > end_t:
                    break
                if e[2] == "l" and (e[3] >> 8) == wid:
                    if active == 0:
                        b_st = e[0]
                    active += 1
                    l_st[e[1]] = e[0]
                elif e[2] == "L" and (e[3] >> 8) == wid:
                    if active > 0:
                        active -= 1
                        if active == 0 and b_st is not None:
                            s = max(b_st, k0); en = min(e[0], end_t)
                            if en > s:
                                b_q += (en - s)
                            b_st = None
                    st = l_st.pop(e[1], None)
                    if st is not None:
                        s = max(st, k0); en = min(e[0], end_t)
                        if en > s:
                            l_q += (en - s)
            if active > 0 and b_st is not None and end_t > max(b_st, k0):
                b_q += (end_t - max(b_st, k0))
            for st in l_st.values():
                if end_t > max(st, k0):
                    l_q += (end_t - max(st, k0))
            occ_parts.append(f"w{wid}={qpc_to_ms(b_q, freq):.2f}ms({100.0*qpc_to_ms(b_q, freq)/ep_dur:.1f}%,lane={qpc_to_ms(l_q, freq):.2f}ms)")
        print("    Lane-run wall occupancy ('l'->'L'): " + " ".join(occ_parts))
        # W6 A -> C inflight progress occupancy inside [k0 .. end_t]
        in_w6 = {}
        w6_q = 0
        w6_jobs = []
        for e in events:
            if e[0] > end_t:
                break
            if e[2] == "A" and ((e[3] >> 16) & 0xFF) == 6:
                in_w6[((e[3] >> 8) & 0xFF, e[3] & 0xFF)] = (e[0], e[4])
            elif e[2] == "C" and ((e[3] >> 16) & 0xFF) == 6:
                st = in_w6.pop(((e[3] >> 8) & 0xFF, e[3] & 0xFF), None)
                if st is not None:
                    s = max(st[0], k0); en = min(e[0], end_t)
                    if en > s:
                        w6_q += (en - s)
                        w6_jobs.append((qpc_to_ms(en - s, freq), st[1]))
        for st in in_w6.values():
            s = max(st[0], k0)
            if end_t > s:
                w6_q += (end_t - s)
                w6_jobs.append((qpc_to_ms(end_t - s, freq), st[1]))
        w6_jobs.sort(reverse=True)
        w6_ms = qpc_to_ms(w6_q, freq)
        top_w6 = ", ".join(f"slot{sl}:{d:.2f}ms" for d, sl in w6_jobs[:4])
        print(f"    W6 A->C progress occupancy WALL: {w6_ms:.2f}ms ({100.0*w6_ms/ep_dur:.1f}%, n={len(w6_jobs)}; top4: {top_w6})")

    # 8. Dump representative chains
    def dump_chain(title: str, ch: dict):
        t0 = ch["cyc_t0"]
        ke, we, pe, je, acq, enq = ch["ke"], ch["we"], ch["pe"], ch["je"], ch["acq"], ch["enq"]
        print(f"\n--- {title}: seq={ch['seq']} cycle={ch['ci']} ({ch['cyc_dur']:.2f} ms) wait={ch['wait_ms']:.3f} ms put_ea=0x{ch['put_ea']:08X} ---")
        print(f"  [+{qpc_to_ms(ke[0]-t0, freq):7.3f} ms] k(seq={ch['seq']}) walker parked io=0x{ke[3]:08X} ea=0x{ke[4]:08X}")
        if enq:
            sw = enq[3] & 0xFF
            sw_s = "PPU" if sw == 0xFF else f"w{sw}"
            print(f"  [+{qpc_to_ms(enq[0]-t0, freq):7.3f} ms] E(w{ch['w4_wid']},q{ch['w4_q']},slot={ch['w4_slot']},gen={ch['w4_gen']}) by {sw_s} (tid={enq[1]}) entry_w0=0x{enq[5]:08X}")
        else:
            print("  [   UNKNOWN ] E(w4): missing or pre-window")
        if acq:
            spu = acq[3] & 0xFF
            print(f"  [+{qpc_to_ms(acq[0]-t0, freq):7.3f} ms] A(w{ch['w4_wid']},q{ch['w4_q']},slot={ch['w4_slot']},gen={ch['w4_gen']}) on spu={spu}")
        if pe:
            print(f"  [+{qpc_to_ms(pe[0]-t0, freq):7.3f} ms] P(w{ch['w4_wid']},tid={pe[1]}) cmd_slot_ea=0x{pe[4]:08X}")
        if je:
            print(f"  [+{qpc_to_ms(je[0]-t0, freq):7.3f} ms] J(w{ch['w4_wid']},tid={je[1]}) hd_q=0x{je[4]:08X} job_idx={je[5]} dep0=0x{je[6]:08X}")
        print(f"  [+{qpc_to_ms(we[0]-t0, freq):7.3f} ms] w(seq={ch['seq']},tid={we[1]}) covering PUT ea=0x{we[3]:08X} len=0x{we[4]:X}")

        # Show SPURS / WWS activity during [ke[0] - 1ms .. we[0]]
        win_lo = min(ke[0], enq[0] if enq else ke[0]) - int(0.001 * freq)
        win_hi = we[0]
        rel = []
        for e in K_evs:
            if win_lo <= e[0] <= win_hi and e[3] in (1, 4, 5, 6):
                rel.append((e[0], f"K(PPU->w{e[3]}) val={e[4]} old_r={e[5]} busy={e[6]}"))
        for e in d_evs:
            if win_lo <= e[0] <= win_hi:
                oc = (e[5] >> 16) & 0xFFFF
                tw = (e[5] >> 8) & 0xFF
                rv = e[5] & 0xFF
                sw = (e[3] >> 16) & 0xFF
                if oc == 1 and rv != 0 and tw in (1, 4, 5, 6):
                    rel.append((e[0], f"d(w{sw}->w{tw}) dep=0x{e[4]:08X} 1->0 rdy={rv}"))
        for e in R_evs:
            if win_lo <= e[0] <= win_hi and (e[3] & 0xFFFF) in (4, 5, 6):
                sw = (e[3] >> 16) & 0xFF
                tw = e[3] & 0xFFFF
                rel.append((e[0], f"R(w{sw}->w{tw}) val={e[4]} lr=0x{e[6]:X}"))
        for e in D_evs:
            if win_lo <= e[0] <= win_hi and e[3] in (4, 5, 6):
                rel.append((e[0], f"D(dispatch w{e[3]}) rdy={e[4]}"))
        rel.sort(key=lambda x: x[0])
        if rel:
            print(f"  Upstream triggers in [min(k,E)-1ms .. w] ({len(rel)} total, showing up to 25):")
            for q, txt in rel[:25]:
                print(f"    [+{qpc_to_ms(q-t0, freq):7.3f} ms] {txt}")

    # Pick top longest waits (with matched E)
    top_waits = sorted([x for x in w4_chains if x["ci"] >= 0], key=lambda x: -x["wait_ms"])
    for idx, ch in enumerate(top_waits[:show_chains]):
        dump_chain(f"LONGEST WAIT #{idx+1}", ch)

    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Analyze GT5P_CHAIN_REC CSV traces")
    ap.add_argument("csv", type=Path)
    ap.add_argument("--chains", type=int, default=3)
    args = ap.parse_args()
    return analyze(args.csv, show_chains=args.chains)


if __name__ == "__main__":
    raise SystemExit(main())
