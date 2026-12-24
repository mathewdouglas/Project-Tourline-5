"""Which pipeline states a race draws with the shader pairs its files define.

race_states.py <shader cache> [<race pairs>=<race session> ...] [--table out.inc]

Input: races run with GT5P_RACE_PIPELINES=1 RSX_RACE_PREDICT_LOG=1, which
write race-pairs-<n>.txt (a pair's shader hashes and the "kind": word 2 of the
disc's parameter record), and the session lists and recipes the renderer keeps
in warmup-v1. Without names, the newest sessions are taken in order.

Prints, for each race predicted from the others: the share of its pipelines
found, how many are asked for, and how the most likely ones do. --table writes
the C table for rsx_race_states.inc from all races.
"""
from collections import Counter, defaultdict
from pathlib import Path
import struct
import sys

DESC = 48   # offset of the D3D12 description in a recipe


def recipe(path):
    b = path.read_bytes()
    if len(b) < DESC + 656 or struct.unpack_from('<Q', b)[0] != 0x31574D5241503547: return None
    vs, ps = struct.unpack_from('<QQ', b, 24)
    u = lambda o: struct.unpack_from('<I', b, DESC + o)[0]
    blend = tuple(u(128 + 4 * i) for i in (0, 2, 3, 4, 5, 6, 7))   # enable, src, dst, op, src a, dst a, op a
    state = dict(a2c=u(120), blend=blend, mask=b[DESC + 164], cull=u(456), ccw=u(460), bias=(u(464), u(472)),
                 depth=(u(496), u(500), u(504)), stencil=u(508), rts=u(576), fmt=u(580), dsv=u(612), samples=u(616),
                 topo=u(572), inputs=u(560))
    return vs, ps, tuple(sorted(state.items()))


def usable(s):
    """What the renderer's prediction can build: one target with depth, no
    vertex inputs, no stencil or depth bias."""
    return (s['rts'] == 1 and s['dsv'] == 45 and s['depth'][0] and not s['stencil'] and s['bias'] == (0, 0)
            and not s['inputs'] and s['topo'] == 3 and not s['a2c'])


def table(c, n, out):
    """The C table. The commonest state's format and sample count are the scene's."""
    every = Counter()
    for s in c.values(): every.update(s)
    scene = next(dict(s) for s, _ in every.most_common() if usable(dict(s)))
    scene = scene['fmt'], scene['samples']
    states = {}

    def line(s):
        s = dict(s)
        if not usable(s): return None
        if (s['fmt'], s['samples']) == scene: where = 1, 0
        elif s['samples'] != 1: return None
        elif s['fmt'] == scene[0]: where = 0, 0
        elif s['fmt'] == 28: where = 0, 1
        else: return None
        e, src, dst, op, sa, da, oa = s['blend']
        return e, src, dst, op, sa, da, oa, s['mask'], s['cull'], s['ccw'], s['depth'][1], s['depth'][2], *where

    rows = []
    def row(kind, track, counts, pairs):
        got = Counter()
        for s, hits in counts.items():
            if (l := line(s)): got[l] += hits
        best = [(l, min(100, round(100 * h / pairs))) for l, h in got.most_common(8)]
        best = [(l, p) for l, p in best if p >= 10]
        if best: rows.append((kind, track, pairs, [(states.setdefault(l, len(states)), p) for l, p in best]))
    for k in sorted(n):
        if n[k] >= 8: row(*k, c[k], n[k])
    for track in (0, 1):
        both = Counter()
        for k in n:
            if k[1] == track: both.update(c[k])
        row(0xFFFFFFFF, track, both, sum(v for k, v in n.items() if k[1] == track))
    text = ['/* Made by scripts/diag/race_states.py from recorded races. blend (enable, source, destination,',
            ' * op, alpha source, destination, op), write mask, cull, counter-clockwise, depth write, depth',
            ' * function, scene, rgba8. */', 'static const RacePredState k_pred_states[] = {']
    text += ['    { ' + ', '.join(map(str, l)) + ' },' for l in states]
    text += ['};', '/* 0xFFFFFFFF: every other kind of a model (0) or a track (1). */',
             'static const RacePredKind k_pred_kinds[] = {']
    text += [f'    {{ 0x{k:08X}u, {t}, {{ ' + ', '.join(f'{{{i}, {p}}}' for i, p in best) + f' }} }},   /* {pairs} pairs */'
             for k, t, pairs, best in rows]
    out.write_text('\n'.join(text + ['};', '']), newline='\n')
    print(f'{out}: {len(states)} states, {len(rows)} kinds')


def main():
    args = sys.argv[1:]; out = None
    if '--table' in args: i = args.index('--table'); out = Path(args[i + 1]); del args[i:i + 2]
    if not args: raise SystemExit(__doc__)
    cache = Path(args[0]); warm = cache / 'warmup-v1'
    races = [a.split('=') for a in args[1:]]
    if not races:
        pairs = sorted(cache.glob('race-pairs-*.txt'), key=lambda p: int(p.stem.split('-')[-1]))
        sessions = sorted((warm / 'race-sessions').glob('s-*.txt'))[-len(pairs):]
        races = list(zip(pairs, sessions))
    data = []
    for pairs, session in races:
        kinds = defaultdict(set)
        for line in Path(pairs).read_text().splitlines():
            v, p, m, kind, track, _ = line.split()
            for x in (p, m):
                if int(x, 16): kinds[int(v, 16), int(x, 16)].add((int(kind, 16), int(track)))
        drawn = defaultdict(set); lost = other = 0
        for line in Path(session).read_text().splitlines():
            h = line.split()[0]; f = warm / f'pso_{h}.recipe'
            r = recipe(f) if f.exists() else None
            if not r: lost += 1; continue
            if (r[0], r[1]) in kinds: drawn[r[0], r[1]].add(r[2])
            else: other += 1
        n = sum(map(len, drawn.values()))
        print(f'{Path(session).name}: {len(kinds)} pairs defined, {len(drawn)} drawn with {n} pipelines; '
              f'{other} pipelines of other pairs, {lost} without a recipe')
        data.append((Path(session).name, kinds, drawn))

    def count(races):
        """(kind, track) -> states -> [pairs that drew it], and pairs seen drawn"""
        c = defaultdict(Counter); n = Counter()
        for _, kinds, drawn in races:
            for pair, states in drawn.items():
                for k in kinds[pair]:
                    n[k] += 1; c[k].update(states)
        return c, n

    for i, (name, kinds, drawn) in enumerate(data):
        if len(data) < 2: break
        c, n = count(data[:i] + data[i + 1:])
        every = Counter(); total = sum(n.values())
        for s in c.values(): every.update(s)
        asked = {}
        for pair, ks in kinds.items():
            for k in ks:
                src, m = (c[k], n[k]) if n[k] >= 3 else (every, total)
                for s, hits in src.items():
                    p = hits / m
                    if p >= 0.05: asked[pair, s] = max(asked.get((pair, s), 0), p)
        want = {(pair, s) for pair, states in drawn.items() for s in states}
        print(f'{name}: {len(want)} wanted')
        for at in (0.75, 0.5, 0.35, 0.25, 0.15, 0.05):
            got = {q for q, p in asked.items() if p >= at}
            print(f'   likelihood {at:.2f}+: asks {len(got)} ({len(got) / max(1, len(want)):.1f}x), '
                  f'finds {len(got & want)} ({100 * len(got & want) / max(1, len(want)):.0f}%)')

    c, n = count(data)
    print('\nkind       track pairs  states (share of the pairs drawn)')
    for k in sorted(n, key=n.get, reverse=True)[:40]:
        print(f'{k[0]:08x}   {k[1]}   {n[k]:5}  ' + '  '.join(f'{100 * v / n[k]:.0f}%' for _, v in c[k].most_common(8)))
    every = Counter()
    for s in c.values(): every.update(s)
    print('\nstates, all kinds')
    if out: table(c, n, out)
    for s, v in every.most_common(24): print(f'{v:5}  ' + ' '.join(f'{a}={b}' for a, b in s))


if __name__ == '__main__':
    main()
