r"""Read a lock-line probe dump (src/gt5p_llprof.cpp) against the exe, its map and the run log.

  llprof_read.py <dump> --exe gt5.exe --map gt5.map --err <run .err> [--json out.json] [--top 25]

Functions come from the exe's .pdata extents (chained entries followed to their primary) named by the map, as
in etw_m128.py; a call site is a return address and is looked up at address - 1. Thread roles come from the run
log's [hostthread] and [THREAD] lines. All sums are over the armed window only.

  hold      wall time the lock was held (TSC), one holder at a time, so sum(hold) / window = lock busy share;
  wait      wall time from the first failed exchange to acquisition (TSC), contended acquisitions only;
  CPU bracket  QueryThreadCycleTime (empirically calibrated TSC units): cycle interval includes hold and probe
               work; lower endpoint subtracts hold wall, never below 0. These are not strict production
               wait-CPU bounds. Query/backtrace overhead is not subtracted;
  spins/yields/sleeps  pause iterations, SwitchToThread and Sleep(1) calls of the production wait loop.
The holder a waiter saw first is read racily; zero or changing owners are 'transition' (not attributed).
"""
import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from etw_m128 import PE, Resolver, identities, load_map  # noqa: E402

HB = 28


def parse(path):
    H = {}; C = {}; T = []; S = []; P = []; B = []
    for line in open(path):
        f = line.split()
        if not f:
            continue
        if f[0] == 'H':
            H = {k: v for k, v in (x.split('=', 1) for x in f[1:])}
        elif f[0] == 'C':
            C[int(f[1])] = (int(f[2]), int(f[3]))
        elif f[0] == 'T':
            T.append(dict(zip(('slot', 'tid', 'entered', 'n', 'n_cont', 'transitions', 'site_overflow', 'pair_overflow'),
                              map(int, f[1:9]))))
        elif f[0] == 'S':
            a, hh, wh = line.split('|')
            g = a.split()
            keys = ('tid', 'site', 'wid1', 'n', 'n_cont', 'spins', 'yields', 'sleeps', 'hold', 'hold_max', 'wait',
                    'wait_max', 'cyc_upper', 'cyc_lower')
            d = {k: (int(v, 16) if k == 'site' else int(v)) for k, v in zip(keys, g[1:])}
            d['hh'] = list(map(int, hh.split())); d['wh'] = list(map(int, wh.split()))
            S.append(d)
        elif f[0] == 'P':
            P.append({'tid': int(f[1]), 'site': int(f[2], 16), 'blk': int(f[3], 16), 'n': int(f[4]), 'wait': int(f[5])})
        elif f[0] == 'B':
            B.append({'tid': int(f[1]), 'site': int(f[2], 16), 'wid1': int(f[3]), 'contended': int(f[4]),
                      'frames': [int(x, 16) for x in f[6:10]]})
    return H, C, T, S, P, B


def pct(h, q):
    """Upper edge (ticks) of the bucket holding quantile q."""
    n = sum(h)
    if not n:
        return 0
    c = 0
    for b, v in enumerate(h):
        c += v
        if c >= q * n:
            return 2 ** (b + 1)
    return 2 ** HB


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dump'); ap.add_argument('--exe', required=True); ap.add_argument('--map', required=True)
    ap.add_argument('--err', required=True); ap.add_argument('--json'); ap.add_argument('--top', type=int, default=25)
    a = ap.parse_args()
    H, C, T, S, P, B = parse(a.dump)
    pe = PE(a.exe)
    base = int(H['base'], 16)
    R = Resolver([(base, base + pe.size_of_image, 'gt5.exe')], pe, load_map(a.map))
    fn = lambda addr: R.sym(addr, ret=True)[1] if addr else 'transition/unknown'
    ids = identities(a.err)
    role = lambda tid: ids[tid][-1][2] if tid in ids else f'host{tid}'
    hz = float(H['tsc_hz']); qpf = int(H['qpf'])
    win = (int(H['qpc1']) - int(H['qpc0'])) / qpf
    proc = (int(H['proc1_100ns']) - int(H['proc0_100ns'])) / 1e7
    ms = lambda ticks: ticks * 1000.0 / hz
    out = {'header': H, 'window_s': win, 'process_cpu_s': proc, 'process_cores': proc / win}
    print(f"window {H['start_ms']}..{H['end_ms']} replay ms, {win:.3f} s wall; mode {H['mode']}; slots {H['slots']}, "
          f"unslotted acquisitions {H['unslotted']}, settled {H['settled']}; process CPU {proc:.3f} s = {proc / win:.2f} cores")
    tcpu = {tid: v[0] / 1e7 for tid, v in C.items()}
    if H['mode'] != 'on':
        out['threads'] = {str(t): {'role': role(t), 'cpu_s': c} for t, c in tcpu.items()}
        if a.json:
            json.dump(out, open(a.json, 'w'), indent=1)
        return
    tot = collections.Counter()
    for s in S:
        for k in ('n', 'n_cont', 'spins', 'yields', 'sleeps', 'hold', 'wait', 'cyc_upper', 'cyc_lower'):
            tot[k] += s[k]
    tot['transitions'] = sum(t['transitions'] for t in T)
    tot['site_overflow'] = sum(t['site_overflow'] for t in T)
    hh = [sum(s['hh'][b] for s in S) for b in range(HB)]
    wh_cont = [sum(s['wh'][b] for s in S) for b in range(HB)]
    wh_cont[0] -= tot['n'] - tot['n_cont']    # uncontended acquisitions are counted in bucket 0
    out['totals'] = dict(tot)
    print(f"acquisitions {tot['n']:,} ({tot['n'] / win:,.0f}/s), contended {tot['n_cont']:,} "
          f"({100.0 * tot['n_cont'] / max(tot['n'], 1):.2f}%), first holder unattributed {tot['transitions']:,}")
    print(f"hold: sum {ms(tot['hold']):.1f} ms = lock busy {100.0 * ms(tot['hold']) / 1000 / win:.2f}% of the window; "
          f"p50 <= {pct(hh, .5) * 1e9 / hz:.0f} ns, p99 <= {pct(hh, .99) * 1e9 / hz:.0f} ns, p99.99 <= {pct(hh, .9999) * 1e9 / hz:.0f} ns")
    print(f"wait (contended): sum {ms(tot['wait']):.1f} ms wall = {ms(tot['wait']) / 1000 / win:.3f} waiter-threads on average; "
          f"p50 <= {pct(wh_cont, .5) * 1e9 / hz:.0f} ns, p99 <= {pct(wh_cont, .99) * 1e9 / hz:.0f} ns")
    lo, up = ms(tot['cyc_lower']) / 1000, ms(tot['cyc_upper']) / 1000
    print(f"instrumented contended-path CPU bracket (includes probe work): {lo:.4f}..{up:.4f} s = {lo / win:.4f}..{up / win:.4f} cores "
          f"({100 * lo / proc:.2f}..{100 * up / proc:.2f}% of process CPU); spins {tot['spins']:,}, yields {tot['yields']:,}, "
          f"sleeps {tot['sleeps']:,}")
    out["cpu_bracket_scope"] = "Instrumented contended path; includes probe overhead; not strict production wait-CPU bounds. Legacy wait_cores/wait_cpu_share keys retained."
    out.update(lock_busy=ms(tot['hold']) / 1000 / win, wait_threads=ms(tot['wait']) / 1000 / win,
               wait_cores=[lo / win, up / win], wait_cpu_share=[lo / proc, up / proc])
    # hold mass by duration bucket
    mass = [(b, sum(s['hh'][b] for s in S)) for b in range(HB)]
    print('hold count by duration bucket: ' + ', '.join(f'<{2 ** (b + 1) * 1e9 / hz:.0f}ns:{c}' for b, c in mass if c))

    def agg(key):
        g = collections.defaultdict(collections.Counter); mx = collections.defaultdict(lambda: [0, 0])
        for s in S:
            k = key(s)
            for f2 in ('n', 'n_cont', 'spins', 'yields', 'sleeps', 'hold', 'wait', 'cyc_upper', 'cyc_lower'):
                g[k][f2] += s[f2]
            mx[k][0] = max(mx[k][0], s['hold_max']); mx[k][1] = max(mx[k][1], s['wait_max'])
        return g, mx

    def table(title, g, mx, extra=None):
        print(f'\n{title}')
        print(f"{'':52s} {'acq/s':>9} {'cont%':>6} {'hold ms':>8} {'hold%':>6} {'mean ns':>8} {'max us':>7} "
              f"{'wait ms':>8} {'probeCPU ms':>14} {'sleeps':>6}" + (f" {extra[0]:>8}" if extra else ''))
        rows = sorted(g.items(), key=lambda kv: -(kv[1]['hold'] + kv[1]['cyc_upper']))
        res = []
        for k, c in rows[:a.top]:
            line = (f"{str(k)[:52]:52s} {c['n'] / win:9.0f} {100.0 * c['n_cont'] / max(c['n'], 1):6.1f} {ms(c['hold']):8.2f} "
                    f"{100.0 * c['hold'] / max(tot['hold'], 1):6.1f} {c['hold'] * 1e9 / hz / max(c['n'], 1):8.0f} "
                    f"{mx[k][0] * 1e6 / hz:7.1f} {ms(c['wait']):8.2f} {ms(c['cyc_lower']):6.2f}..{ms(c['cyc_upper']):6.2f} "
                    f"{c['sleeps']:6d}")
            if extra:
                line += f" {extra[1](k):8.3f}"
            print(line)
        for k, c in rows:
            res.append({'key': str(k), **{x: c[x] for x in c}, 'hold_max': mx[k][0], 'wait_max': mx[k][1]})
        return res
    tid_role = {t['tid']: role(t['tid']) for t in T}
    g, mx = agg(lambda s: tid_role.get(s['tid'], str(s['tid'])) + (f" w{s['wid1'] - 1}" if s['wid1'] else ''))
    out['by_role'] = table('by thread role (and workload while on a lane)', g, mx)
    rc = collections.defaultdict(float)
    for t in T:
        rc[tid_role[t['tid']]] += tcpu.get(t['tid'], 0.0)
    g, mx = agg(lambda s: fn(s['site']))
    out['by_site_function'] = table('by call-site function (holder side and waiter side)', g, mx)
    g, mx = agg(lambda s: (fn(s['site']), s['wid1'] - 1 if s['wid1'] else -1))
    out['by_site_function_wid'] = table('by call-site function and workload (-1 = not a lane)', g, mx)
    pairs = collections.defaultdict(lambda: [0, 0])
    for p in P:
        k = (fn(p['site']), fn(p['blk']))
        pairs[k][0] += p['n']; pairs[k][1] += p['wait']
    print('\ncontention: waiter site -> first holder site seen')
    prow = sorted(pairs.items(), key=lambda kv: -kv[1][1])
    for (w, h), (n, wt) in prow[:a.top]:
        print(f"  {w[:44]:44s} <- {h[:44]:44s} n={n:8d} wait {ms(wt):8.2f} ms")
    out['pairs'] = [{'waiter': w, 'holder': h, 'n': n, 'wait_ticks': wt} for (w, h), (n, wt) in prow]
    callers = collections.defaultdict(collections.Counter)
    for b in B:
        chain = ' < '.join(fn(x) for x in b['frames'][1:3] if x)
        callers[fn(b['site'])][chain] += 1
    print('\nsparse backtraces (1 in 1024 acquisitions, 1 in 64 contended), callers of each site function')
    out['callers'] = {}
    for s_fn, cc in sorted(callers.items(), key=lambda kv: -sum(kv[1].values()))[:a.top]:
        print(f"  {s_fn[:60]} ({sum(cc.values())})")
        for chain, n in cc.most_common(4):
            print(f"      {n:5d}  {chain[:110]}")
        out['callers'][s_fn] = cc.most_common(10)
    thr = []
    for t in T:
        thr.append({'tid': t['tid'], 'role': tid_role[t['tid']], 'cpu_s': tcpu.get(t['tid']), **t})
    out['threads'] = thr
    if a.json:
        json.dump(out, open(a.json, 'w'), indent=1, default=str)


if __name__ == '__main__':
    main()
