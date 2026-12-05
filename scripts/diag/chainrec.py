#!/usr/bin/env python3
"""Reproducible causal chain analyzer for GT5P_CHAIN_REC CSV traces (v1 & v2).

v2 traces carry an explicit per-spu_context monotonic execution token (`tok`)
minted at wwsjob 0x31B0 (body launch, LS 0x12D0 -> 0x12E0), cross-checked
directly at W4 publication ('P' at b0196FF40 0x10754 via LS 0x12E0), closed at
wwsjob 0x3298 ('e', body return), retired at wwsjob 0x342C ('J'), and linked to
post-PUTLLC committed 1->0 dependency releases ('c' at wwsjob 0x3820, lr=0x25E8).

Strict invariants:
- Never repairs an invalid/missing 'P' identity from a later same-tid 'J'.
- Enforces causal order (s.qpc <= P.qpc <= e.qpc <= J.qpc) and exact (hd_q, job_idx)
  equality across 's'/'P'/'e'/'J' sharing a token.
- Legacy 'E' = WWS claim-cursor advance (NOT producer enqueue).
- 'A'/'C' = inflight progress occupancy WALL (NOT body-only CPU); 's'->'e' = active
  body WALL interval (still WALL, not host CPU).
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
    version = 1
    with path.open("r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("# chainrec "):
                toks = line.split()
                if len(toks) >= 3 and toks[2].startswith("v"):
                    try:
                        version = int(toks[2][1:])
                    except ValueError:
                        pass
                for tok in toks[3:]:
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
            tok_val = int(parts[7]) if len(parts) >= 8 else 0
            events.append((
                int(parts[0]),
                int(parts[1]),
                parts[2],
                int(parts[3], 16),
                int(parts[4], 16),
                int(parts[5], 16),
                int(parts[6], 16),
                len(events),
                tok_val,
            ))
    events.sort(key=lambda e: (e[0], e[7]))
    meta["_version"] = str(version)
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


def valid_publication_identity(pe, hd_to_wid, require_tok: bool = False) -> bool:
    """Reject unknown active slots or mismatched header/wid; never repair via nearby J."""
    wid = (pe[3] >> 16) & 0xFF
    active_slot = pe[3] & 0xFFFF
    hd_q = pe[5]
    tok = pe[8] if len(pe) >= 9 else 0
    if active_slot >= 3:
        return False
    if hd_to_wid.get(hd_q & ~127) != wid or (hd_q & 127) >= 4:
        return False
    if require_tok and tok == 0:
        return False
    return True


def correlate_body_tokens(events, hd_to_wid, version: int):
    """Validate and correlate 's' (body start), 'P' (W4 pub), 'e' (body end), 'J' (retire)
    strictly by monotonic exec_token (v2) or strict direct P identity (v1).
    Returns a summary dict with exact verified bodies and violation counts."""
    s_by_tok = {}
    e_by_tok = {}
    j_by_tok = {}
    p_by_tok = defaultdict(list)
    dup_s = dup_e = dup_j = 0

    P_evs = []
    for ev in events:
        k = ev[2]
        tok = ev[8]
        if k == "s" and tok:
            if tok in s_by_tok:
                dup_s += 1
            else:
                s_by_tok[tok] = ev
        elif k == "e" and tok:
            if tok in e_by_tok:
                dup_e += 1
            else:
                e_by_tok[tok] = ev
        elif k == "J" and tok:
            if tok in j_by_tok:
                dup_j += 1
            else:
                j_by_tok[tok] = ev
        elif k == "P":
            P_evs.append(ev)

    valid_P = []
    invalid_P = 0
    window_edge_P = 0
    id_mismatch_P = 0
    order_viol_P = 0

    for pe in P_evs:
        if not valid_publication_identity(pe, hd_to_wid, require_tok=(version >= 2)):
            # Distinguish window-edge (valid LS 0x12E0/hd_q but tok==0 because body started pre-window)
            if version >= 2 and valid_publication_identity(pe, hd_to_wid, require_tok=False) and pe[8] == 0:
                window_edge_P += 1
            else:
                invalid_P += 1
            continue
        tok = pe[8]
        if version >= 2:
            se = s_by_tok.get(tok)
            ee = e_by_tok.get(tok)
            je = j_by_tok.get(tok)
            if se is None:
                window_edge_P += 1
                continue
            # Check exact (hd_q, job_idx) equality across s, P, and (if present) e, J
            p_id = (pe[5], pe[6])
            if (se[4], se[5]) != p_id:
                id_mismatch_P += 1
                continue
            if ee is not None and (ee[4], ee[5]) != p_id:
                id_mismatch_P += 1
                continue
            if je is not None and (je[4], je[5]) != p_id:
                id_mismatch_P += 1
                continue
            # Enforce causal ordering: s.qpc <= P.qpc <= e.qpc <= J.qpc
            if not (se[0] <= pe[0]):
                order_viol_P += 1
                continue
            if ee is not None and not (pe[0] <= ee[0]):
                order_viol_P += 1
                continue
            if ee is not None and je is not None and not (ee[0] <= je[0]):
                order_viol_P += 1
                continue
            p_by_tok[tok].append(pe)
            valid_P.append((pe, se, ee, je))
        else:
            valid_P.append((pe, None, None, None))

    multi_p_bodies = sum(1 for plist in p_by_tok.values() if len(plist) > 1)
    return {
        "total_P": len(P_evs),
        "valid_P": valid_P,
        "invalid_P": invalid_P,
        "window_edge_P": window_edge_P,
        "id_mismatch_P": id_mismatch_P,
        "order_viol_P": order_viol_P,
        "dup_tokens": dup_s + dup_e + dup_j,
        "s_by_tok": s_by_tok,
        "e_by_tok": e_by_tok,
        "j_by_tok": j_by_tok,
        "p_by_tok": p_by_tok,
        "multi_p_bodies": multi_p_bodies,
    }


def publication_matches_put(item, we, freq) -> bool:
    """A synchronous covering PUT must follow publication preparation within its body.

    Same EA/thread/time remains a candidate association: w does not carry tok.
    Never accept a future P or a PUT after the matched body's observed return.
    """
    pe, se, ee, je = item
    return (
        pe[4] == we[3]
        and pe[1] == we[1]
        and pe[0] <= we[0]
        and we[0] - pe[0] <= int(0.002 * freq)
        and (ee is None or we[0] <= ee[0])
    )


def analyze(path: Path, show_chains: int = 3, preflight: bool = False) -> int:
    meta, hd_to_wid, events = parse_trace(path)
    version = int(meta.get("_version", "1"))
    freq = float(meta.get("qpc_freq", "10000000"))
    q0 = int(meta.get("qpc_start", str(events[0][0] if events else 0)))
    win_ms = float(meta.get("win_ms", "0") or "0")
    dropped = int(meta.get("dropped", "0") or "0")
    ev_per_s = (len(events) * 1000.0 / win_ms) if win_ms > 0 else 0.0

    print(f"=== CHAINREC ANALYSIS (v{version}): {path.name} ===")
    print("CAUTION: E=claim-cursor advance, not enqueue; A/C=progress occupancy WALL, not compute CPU; s->e=active body WALL.")
    print(
        f"Window: {meta.get('win_ms', '?')} ms | Quiesce: {meta.get('quiesce_ms', '?')} ms | "
        f"Proc CPU: {meta.get('proc_cpu_ms', '?')} ms | wid_mask: {meta.get('wid_mask', 'all')} | "
        f"Watched wids: {meta.get('watched_wids', '?')} | Events: {len(events)} ({ev_per_s:,.0f}/s) | Dropped: {dropped}"
    )
    if hd_to_wid:
        print("WWS hd_ea map:", " ".join(f"w{w}=0x{ea:08X}" for ea, w in sorted(hd_to_wid.items(), key=lambda x: x[1])))

    counts = Counter(e[2] for e in events)
    print("Event counts:", " ".join(f"{k}={v}" for k, v in sorted(counts.items())))

    tok_res = correlate_body_tokens(events, hd_to_wid, version)
    print(
        f"\nDirect W4 publication ('P') token verification (v{version}):\n"
        f"  total_P={tok_res['total_P']} | valid={len(tok_res['valid_P'])} | "
        f"INVALID={tok_res['invalid_P']} | window_edge={tok_res['window_edge_P']} | "
        f"id_mismatch={tok_res['id_mismatch_P']} | order_viol={tok_res['order_viol_P']} | "
        f"dup_tokens={tok_res['dup_tokens']} | multi_P_bodies={tok_res['multi_p_bodies']}"
    )

    if preflight:
        ok = (
            dropped == 0
            and len(tok_res["valid_P"]) > 0
            and tok_res["invalid_P"] == 0
            and tok_res["id_mismatch_P"] == 0
            and tok_res["order_viol_P"] == 0
            and tok_res["dup_tokens"] == 0
        )
        print(f"PREFLIGHT: {'PASS' if ok else 'FAIL'}")
        return 0 if ok else 2

    # Index remaining events
    u_evs = []
    k_by_seq = defaultdict(list)
    w_by_seq = defaultdict(list)
    E_by_key = {}
    A_by_wqs = defaultdict(list)
    B_evs = []
    c_evs = []
    R_evs = []
    K_evs = []
    r_evs = []
    D_evs = []

    for e in events:
        k = e[2]
        if k == "u":
            u_evs.append(e)
        elif k == "k":
            k_by_seq[e[5]].append(e)
        elif k == "w":
            w_by_seq[e[5]].append(e)
        elif k == "E":
            E_by_key[((e[3] >> 16) & 0xFF, (e[3] >> 8) & 0xFF, e[4] & 0xFFFF, e[6])] = e
        elif k == "B":
            B_evs.append(e)
        elif k == "A":
            A_by_wqs[((e[3] >> 16) & 0xFF, (e[3] >> 8) & 0xFF, e[4] & 0xFFFF)].append(e)
        elif k == "c":
            c_evs.append(e)
        elif k == "R":
            R_evs.append(e)
        elif k == "K":
            K_evs.append(e)
        elif k == "r":
            r_evs.append(e)
        elif k == "D":
            D_evs.append(e)

    # Cycles from 'u'
    cycles = []
    for ci in range(len(u_evs) - 1):
        t0, t1 = u_evs[ci][0], u_evs[ci + 1][0]
        cycles.append((ci, t0, t1, qpc_to_ms(t1 - t0, freq)))
    norm_cycs = [c for c in cycles if c[3] <= 20.0]
    late_cycs = [c for c in cycles if c[3] > 20.0]
    print(f"\nCycles (from 'u'): total={len(cycles)}, <=20ms={len(norm_cycs)}, >20ms={len(late_cycs)}")
    if cycles:
        print("  Cycle wall:", fmt_stats([c[3] for c in cycles]))
    if len(norm_cycs) < 5 or len(late_cycs) < 5:
        print("  NOTE: Fewer than 5 cycles in <=20ms or >20ms bucket; no normal-vs-late comparison claimed.")
    if B_evs:
        b_wids = Counter(((e[3] >> 16) & 0xFF) for e in B_evs)
        print("  Header resets/jumps ('B'): " + f"{len(B_evs)} (" + ", ".join(f"w{w}:{c}" for w, c in sorted(b_wids.items())) + ")")

    # Match 'k' -> 'w' by exact park_seq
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

    # Index valid 'P' by cmd_slot_ea
    P_by_cmd = defaultdict(list)
    for item in tok_res["valid_P"]:
        P_by_cmd[item[0][4]].append(item)

    u_starts = [c[1] for c in cycles]
    p_matched = p_ambig = p_missing = 0
    w4_chains = []
    for seq, ke, we in kw_matched:
        ci = bisect.bisect_right(u_starts, we[0]) - 1
        cyc_t0, cyc_dur = (cycles[ci][1], cycles[ci][3]) if (0 <= ci < len(cycles) and cycles[ci][1] <= we[0] <= cycles[ci][2]) else (q0, 0.0)
        if not (0 <= ci < len(cycles) and cycles[ci][1] <= we[0] <= cycles[ci][2]):
            ci = -1
        put_ea = we[3]
        wait_ms = qpc_to_ms(we[0] - ke[0], freq)
        cands = [
            it for it in P_by_cmd.get(put_ea, [])
            if publication_matches_put(it, we, freq)
        ]
        pe = se = ee = je = None
        if len(cands) == 1:
            pe, se, ee, je = cands[0]
            p_matched += 1
        elif len(cands) > 1:
            p_ambig += 1
        else:
            p_missing += 1

        w4_chains.append({
            "seq": seq, "ci": ci, "cyc_t0": cyc_t0, "cyc_dur": cyc_dur,
            "ke": ke, "we": we, "pe": pe, "se": se, "ee": ee, "je": je,
            "wait_ms": wait_ms, "put_ea": put_ea, "park_ea": ke[4],
        })

    print(f"\nW4 covering-PUT -> verified 'P' (direct body token) binding:")
    print(f"  matched={p_matched}, ambiguous={p_ambig}, missing={p_missing}")

    # Active body WALL ('s' -> 'e') stats for W4 and W5
    for wid_label, wid_val in [("W4", 4), ("W5", 5)]:
        body_durs = []
        for tok, se in tok_res["s_by_tok"].items():
            if ((se[3] >> 16) & 0xFF) != wid_val:
                continue
            ee = tok_res["e_by_tok"].get(tok)
            if ee is not None and ee[0] >= se[0]:
                body_durs.append(qpc_to_ms(ee[0] - se[0], freq))
        if body_durs:
            print(f"  {wid_label} active body WALL ('s'->'e'): {fmt_stats(body_durs)} (sum={sum(body_durs):.2f} ms)")

    # Committed 1->0 dependency releases ('c', post-PUTLLC commit at 0x3820 lr=0x25E8)
    if c_evs:
        by_pair = Counter((((e[3] >> 16) & 0xFF), e[3] & 0xFFFF, e[4]) for e in c_evs)
        print(f"\nCommitted 1->0 dependency releases ('c', post-PUTLLC commit, total={len(c_evs)}):")
        for (sw, tw, dep_ea), cnt in by_pair.most_common(12):
            tok_linked = sum(1 for e in c_evs if ((e[3] >> 16) & 0xFF) == sw and (e[3] & 0xFFFF) == tw and e[4] == dep_ea and e[8] in tok_res["s_by_tok"])
            print(f"  w{sw} -> w{tw} dep_ea=0x{dep_ea:08X}: {cnt} committed releases ({tok_linked} linked to exact completing body token)")

    # Walker idle ('i' -> 'I') breakdown
    idle_intervals = []
    open_i = None
    for e in events:
        if e[2] == "i":
            open_i = e
        elif e[2] == "I" and open_i is not None:
            t0, t1 = open_i[0], e[0]
            dur = qpc_to_ms(t1 - t0, freq)
            seq = open_i[5]
            ks = k_by_seq.get(seq, [])
            is_park = bool(ks and ks[0][0] <= t0 and abs(ks[0][4] - open_i[4]) < 256)
            idle_intervals.append((t0, t1, dur, open_i[4], seq, is_park))
            open_i = None
    n_cyc = max(1, len(cycles))
    park_idles = [x for x in idle_intervals if x[5]]
    nonpark_idles = [x for x in idle_intervals if not x[5]]
    park_with_w = [x for x in park_idles if x[4] in w_by_seq]
    park_no_w = [x for x in park_idles if x[4] not in w_by_seq]
    print(f"\nWalker idle ('i'->'I') WALL (total={len(idle_intervals)}, sum={sum(x[2] for x in idle_intervals):.2f} ms, {sum(x[2] for x in idle_intervals)/n_cyc:.2f} ms/cyc):")
    print(f"  Park-jump idle:     sum={sum(x[2] for x in park_idles):.2f} ms ({sum(x[2] for x in park_idles)/n_cyc:.2f} ms/cyc) | with_w={len(park_with_w)}, no_w_timeout={len(park_no_w)} ({sum(x[2] for x in park_no_w):.2f} ms)")
    print(f"  Non-park (GET=PUT): sum={sum(x[2] for x in nonpark_idles):.2f} ms ({sum(x[2] for x in nonpark_idles)/n_cyc:.2f} ms/cyc) | {fmt_stats([x[2] for x in nonpark_idles])}")

    # Coalesce consecutive parks on the SAME park_ea -> link to verified body start ('s') and committed 'c' predecessor!
    k_sorted = sorted([e for e in events if e[2] == "k"], key=lambda e: e[0])
    chain_by_seq = {ch["seq"]: ch for ch in w4_chains}
    episodes = []
    cur_ep = None
    for ke in k_sorted:
        seq, ea = ke[5], ke[4]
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
                "park_ea": ea, "first_k": ke, "last_k": ke, "n_parks": 1,
                "seqs": [seq], "we": ch["we"] if ch is not None else None, "ch": ch,
            }
            if cur_ep["we"] is not None:
                episodes.append(cur_ep)
                cur_ep = None
    if cur_ep is not None:
        episodes.append(cur_ep)

    ep_res = [ep for ep in episodes if ep["we"] is not None]
    pre_s_ms = in_body_ms = unm_ms = 0.0
    pre_s_n = in_body_n = unm_n = 0
    for ep in ep_res:
        k0, w_t = ep["first_k"][0], ep["we"][0]
        ch = ep["ch"]
        if ch and ch["se"] is not None:
            s_t = ch["se"][0]
            if s_t > k0:
                pre_s_n += 1
                pre_s_ms += qpc_to_ms(s_t - k0, freq)
                in_body_ms += qpc_to_ms(w_t - s_t, freq)
            else:
                in_body_n += 1
                in_body_ms += qpc_to_ms(w_t - k0, freq)
        else:
            unm_n += 1
            unm_ms += qpc_to_ms(w_t - k0, freq)
    ep_sum = pre_s_ms + in_body_ms + unm_ms
    print(f"\nCoalesced same-park_ea stall episodes (resolved={len(ep_res)}, sum={ep_sum:.2f} ms, {ep_sum/n_cyc:.2f} ms/cyc):")
    if ep_sum > 0:
        print(f"  first_k -> body_start ('s'):     {pre_s_ms:.2f} ms ({100.0*pre_s_ms/ep_sum:.1f}%, {pre_s_ms/n_cyc:.2f} ms/cyc, count={pre_s_n})")
        print(f"  max(k0, 's') -> 'w' (W4 body):   {in_body_ms:.2f} ms ({100.0*in_body_ms/ep_sum:.1f}%, {in_body_ms/n_cyc:.2f} ms/cyc)")
        print(f"  unmatched (no verified 'P'/'s'): {unm_ms:.2f} ms ({100.0*unm_ms/ep_sum:.1f}%, count={unm_n})")

    # Show committed outgoing notifications occurring before W4 starts. Their source body
    # token is direct; destination item/counter generation is not recorded as consumed.
    top_eps = sorted(ep_res, key=lambda ep: -(ep["we"][0] - ep["first_k"][0]))
    for idx, ep in enumerate(top_eps[:show_chains]):
        ch = ep["ch"]
        t0 = ch["cyc_t0"]
        k0, w_t = ep["first_k"][0], ep["we"][0]
        dur = qpc_to_ms(w_t - k0, freq)
        se, pe, ee, je = ch["se"], ch["pe"], ch["ee"], ch["je"]
        print(f"\n=== TOP STALL EPISODE #{idx+1}: seqs={ep['seqs']} ({ep['n_parks']} parks) cyc={ch['ci']} ({ch['cyc_dur']:.2f} ms) total_wait={dur:.3f} ms ea=0x{ep['park_ea']:08X} ===")
        print(f"  [+{qpc_to_ms(k0-t0, freq):7.3f} ms] first_k(seq={ep['seqs'][0]}) walker parked on 0x{ep['park_ea']:08X}")
        if se and pe:
            tok = pe[8]
            print(f"  [+{qpc_to_ms(se[0]-t0, freq):7.3f} ms] s(tok={tok}) W4 body start slot={se[3]&0xFFFF} hd_q=0x{se[4]:08X} job_idx={se[5]} img={se[6]}")
            print(f"  [+{qpc_to_ms(pe[0]-t0, freq):7.3f} ms] P(tok={tok}) W4 pub slot={pe[3]&0xFFFF} cmd_ea=0x{pe[4]:08X} hd_q=0x{pe[5]:08X} job_idx={pe[6]}")
            print(f"  [+{qpc_to_ms(w_t-t0, freq):7.3f} ms] w(seq={ep['seqs'][-1]}) covering PUT ea=0x{ep['we'][3]:08X} len=0x{ep['we'][4]:X}")
            if ee:
                print(f"  [+{qpc_to_ms(ee[0]-t0, freq):7.3f} ms] e(tok={tok}) W4 body return (body WALL={qpc_to_ms(ee[0]-se[0], freq):.3f} ms)")
            if je:
                print(f"  [+{qpc_to_ms(je[0]-t0, freq):7.3f} ms] J(tok={tok}) W4 job retire hd_q=0x{je[4]:08X} job_idx={je[5]}")
            # Show committed w5->w4 'c' releases in [k0 .. se[0]]
            if se[0] > k0:
                c_in = [e for e in c_evs if k0 <= e[0] <= se[0] and (e[3] & 0xFFFF) == 4]
                if c_in:
                    for ce in c_in:
                        sw = (ce[3] >> 16) & 0xFF
                        w5_s = tok_res["s_by_tok"].get(ce[8])
                        w5_e = tok_res["e_by_tok"].get(ce[8])
                        w5_txt = (
                            f"body_tok={ce[8]} (s=+{qpc_to_ms(w5_s[0]-t0, freq):.3f}ms, dur={qpc_to_ms(w5_e[0]-w5_s[0], freq):.3f}ms, job_idx={w5_s[5]})"
                            if (w5_s and w5_e) else f"body_tok={ce[8]}"
                        )
                        print(f"  [+{qpc_to_ms(ce[0]-t0, freq):7.3f} ms] c(COMMITTED w{sw}->w4) dep_ea=0x{ce[4]:08X} rdy={ce[5]} from {w5_txt}; W4 's' +{qpc_to_ms(se[0]-ce[0], freq):.3f} ms later (destination-item link unproven)")
                else:
                    print("  [   UNKNOWN ] No committed 'c' (->w4) inside [first_k .. 's']; checking W4 dispatches/PPU K:")
                    for de in D_evs:
                        if k0 <= de[0] <= se[0] and de[3] == 4:
                            print(f"    [+{qpc_to_ms(de[0]-t0, freq):7.3f} ms] D(dispatch w4) rdy={de[4]}")
                    for ke_ppu in K_evs:
                        if k0 <= ke_ppu[0] <= se[0] and ke_ppu[3] == 4:
                            print(f"    [+{qpc_to_ms(ke_ppu[0]-t0, freq):7.3f} ms] K(PPU->w4) val={ke_ppu[4]} old_r={ke_ppu[5]}")
        else:
            print("  [   UNKNOWN ] No verified direct 'P'/'s' body token for this covering PUT")

    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Analyze GT5P_CHAIN_REC CSV traces (v1 & v2)")
    ap.add_argument("csv", type=Path)
    ap.add_argument("--chains", type=int, default=3)
    ap.add_argument("--preflight", action="store_true", help="Exit non-zero if any direct P identity/token invariant fails")
    args = ap.parse_args()
    return analyze(args.csv, show_chains=args.chains, preflight=args.preflight)


if __name__ == "__main__":
    raise SystemExit(main())
