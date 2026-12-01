"""Analyze W6 -> W5 -> W4 item-level producer/consumer identity from chainrec v2.1 CSV."""
import argparse
import collections
import csv
import pathlib
import statistics


def parse_hex(s: str) -> int:
    return int(s, 16)


def analyze(csv_path: pathlib.Path):
    qpc_freq = 10_000_000.0
    hd_ea = {}
    w6_starts = {}   # tok -> (qpc, slot, hd_q, job_idx, body_img)
    w6_ends = {}     # tok -> qpc
    w6_meta = {}     # tok -> (desc_ea, body_src_ea, desc_size)
    w6_dma = {}      # tok -> (dma1_ea, dma1_sz, dma2_ea)
    w6_ud = {}       # tok -> (ud0, ud1, ud2)
    w6_pushes = []   # (qpc, w0, q_hd_ea, desc_ea, lr_pc, w6_tok)

    w5_starts = {}   # tok -> (qpc, slot, hd_q, job_idx, body_img)
    w5_ends = {}     # tok -> qpc
    w5_meta = {}     # tok -> (desc_ea, body_src_ea, desc_size)
    w5_dma = {}      # tok -> (dma1_ea, dma1_sz, dma2_ea)
    w5_ud = {}       # tok -> (ud0, ud1, ud2)
    w5_releases = [] # (qpc, dep_ea, ready_val, done_hd_q, w5_tok)

    with csv_path.open('r', encoding='utf-8', errors='replace') as f:
        for line in f:
            if line.startswith('# chainrec'):
                for part in line.split():
                    if part.startswith('qpc_freq='):
                        qpc_freq = float(part.split('=')[1])
            elif line.startswith('# hd_ea'):
                for part in line.split()[2:]:
                    if '=' in part:
                        k, v = part.split('=')
                        hd_ea[k] = int(v, 16)
            elif line.startswith('qpc,'):
                break
        reader = csv.reader(f)
        for row in reader:
            if len(row) < 8:
                continue
            qpc = int(row[0])
            kind = row[2]
            a = parse_hex(row[3])
            b = parse_hex(row[4])
            c = parse_hex(row[5])
            d = parse_hex(row[6])
            tok = int(row[7])
            if kind == 's':
                wid = a >> 16
                slot = a & 0xFFFF
                if wid == 6:
                    w6_starts[tok] = (qpc, slot, b, c, d)
                elif wid == 5:
                    w5_starts[tok] = (qpc, slot, b, c, d)
            elif kind == 'e':
                wid = a >> 16
                if wid == 6:
                    w6_ends[tok] = qpc
                elif wid == 5:
                    w5_ends[tok] = qpc
            elif kind == 'm':
                if tok in w6_starts:
                    w6_meta[tok] = (b, c, d)
                elif tok in w5_starts:
                    w5_meta[tok] = (b, c, d)
            elif kind == 'M':
                wid = a >> 16
                if wid == 6:
                    w6_dma[tok] = (b, c, d)
                elif wid == 5:
                    w5_dma[tok] = (b, c, d)
            elif kind == 'U':
                wid = a >> 16
                if wid == 6:
                    w6_ud[tok] = (b, c, d)
                elif wid == 5:
                    w5_ud[tok] = (b, c, d)
            elif kind == 'Q':
                w6_pushes.append((qpc, a, b, c, d, tok))
            elif kind == 'c':
                wid = a >> 16
                if wid == 5:
                    w5_releases.append((qpc, b, c, d, tok))

    w5_hd = hd_ea.get('w5', 0)
    print(f'=== W6 -> W5 -> W4 Causal Link Analysis: {csv_path.name} ===')
    print(f'hd_ea: ' + ', '.join(f'{k}=0x{v:08X}' for k, v in sorted(hd_ea.items())))
    print(f'W6 jobs started: {len(w6_starts)}, ended: {len(w6_ends)}')
    print(f'W5 jobs started: {len(w5_starts)}, ended: {len(w5_ends)}, W5->W4 committed dep releases: {len(w5_releases)}')

    # Complete-span W6 and W5 wall durations
    w6_durs = [(w6_ends[t] - w6_starts[t][0]) * 1e6 / qpc_freq for t in w6_starts if t in w6_ends and w6_ends[t] >= w6_starts[t][0]]
    w5_durs = [(w5_ends[t] - w5_starts[t][0]) * 1e6 / qpc_freq for t in w5_starts if t in w5_ends and w5_ends[t] >= w5_starts[t][0]]
    if w6_durs:
        print(f'W6 complete-span wall (N={len(w6_durs)}): median={statistics.median(w6_durs):.1f} us, mean={statistics.mean(w6_durs):.1f} us, p95={sorted(w6_durs)[int(0.95*len(w6_durs))]:.1f} us, max={max(w6_durs):.1f} us, sum={sum(w6_durs)/1000.0:.2f} ms')
    if w5_durs:
        print(f'W5 complete-span wall (N={len(w5_durs)}): median={statistics.median(w5_durs):.1f} us, mean={statistics.mean(w5_durs):.1f} us, p95={sorted(w5_durs)[int(0.95*len(w5_durs))]:.1f} us, max={max(w5_durs):.1f} us, sum={sum(w5_durs)/1000.0:.2f} ms')

    # Inspect W6 'Q' push events
    push_by_type = collections.Counter((w0 & 0xFFFF, (w0 >> 16) & 511, q_hd, lr) for _, w0, q_hd, _, lr, _ in w6_pushes)
    print(f'\nW6 push events (Q): total={len(w6_pushes)}')
    for (tp, sz, qhd, lr), cnt in push_by_type.most_common(10):
        match_w5 = ' [== w5 hd_ea!]' if qhd == w5_hd else ''
        print(f'  type={tp} size={sz} q_hd=0x{qhd:08X}{match_w5} lr=0x{lr:05X}: {cnt}')

    # Strictly match W6 type=1 pushes (desc_ea) to W5 starts (desc_ea) in chronological order
    # Build chronological stream per desc_ea to detect any overwrite/reuse before consumption
    events_by_ea = collections.defaultdict(list)
    w6_type1 = [(qpc, w0, q_hd, desc_ea, lr, tok) for (qpc, w0, q_hd, desc_ea, lr, tok) in w6_pushes if (w0 & 0xFFFF) == 1]
    for qpc, w0, q_hd, desc_ea, lr, tok in w6_type1:
        events_by_ea[desc_ea].append((qpc, 'P', tok, q_hd, (w0 >> 16) & 511))
    w5_nonzero_desc = 0
    for tok, (desc_ea, src_ea, dsz) in w5_meta.items():
        if desc_ea != 0:
            w5_nonzero_desc += 1
            events_by_ea[desc_ea].append((w5_starts[tok][0], 'C', tok, src_ea, dsz))

    matched = []
    overwritten = 0
    w5_before_window = 0
    w6_after_window = 0
    reused_eas = 0
    for desc_ea, evs in events_by_ea.items():
        evs.sort(key=lambda x: x[0])
        pending = None
        c_cnt = 0
        for ev in evs:
            if ev[1] == 'P':
                if pending is not None:
                    overwritten += 1
                pending = ev
            else:
                c_cnt += 1
                if pending is not None:
                    lat_us = (ev[0] - pending[0]) * 1e6 / qpc_freq
                    matched.append((desc_ea, pending[2], ev[2], lat_us, pending[3], ev[3], ev[4]))
                    pending = None
                else:
                    w5_before_window += 1
        if pending is not None:
            w6_after_window += 1
        if c_cnt > 1:
            reused_eas += 1

    print(f'\n=== Exact W6 -> W5 desc_ea Generation Matching ===')
    print(f'W6 type=1 pushes: {len(w6_type1)} (valid w6_tok!=0: {sum(1 for x in w6_type1 if x[5] != 0)})')
    print(f'W5 jobs with non-zero desc_ea: {w5_nonzero_desc}/{len(w5_meta)}')
    print(f'Unique desc_ea pool: {len(events_by_ea)} (reused across >1 job: {reused_eas})')
    print(f'Matched W6->W5 edges: {len(matched)} | overwritten_before_consume={overwritten} | w5_pre_window={w5_before_window} | w6_post_window={w6_after_window}')
    if matched:
        lats = [m[3] for m in matched]
        print(f'W6 push -> W5 start latency: median={statistics.median(lats):.1f} us, p95={sorted(lats)[int(0.95*len(lats))]:.1f} us, max={max(lats):.1f} us')
        pushes_per_w6 = collections.Counter(m[1] for m in matched)
        print(f'Matched W5 jobs per W6 job: min={min(pushes_per_w6.values())}, median={statistics.median(pushes_per_w6.values()):.1f}, max={max(pushes_per_w6.values())}')

    # Sample 5 matched W6 -> W5 chains with full W5 dma1/dma2/userData
    print('\n=== Sample Matched W6 -> W5 Items ===')
    for desc_ea, w6_tok, w5_tok, lat_us, qhd, src_ea, dsz in matched[:8]:
        d1_ea, d1_sz, d2_ea = w5_dma.get(w5_tok, (0, 0, 0))
        u0, u1, u2 = w5_ud.get(w5_tok, (0, 0, 0))
        w6_d_ea, w6_src, w6_dsz = w6_meta.get(w6_tok, (0, 0, 0))
        print(f'  W6 tok={w6_tok:4d} (in_desc=0x{w6_d_ea:08X} sz={w6_dsz:3d}) --[q_hd=0x{qhd:08X} desc=0x{desc_ea:08X} sz={dsz:3d} +{lat_us:6.1f}us]--> '
              f'W5 tok={w5_tok:4d} (body=0x{src_ea:08X} dma1=0x{d1_ea:08X}[{d1_sz}] dma2=0x{d2_ea:08X} ud={u0:08X},{u1:08X},{u2:08X})')


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('csv', type=pathlib.Path)
    args = ap.parse_args()
    analyze(args.csv)
