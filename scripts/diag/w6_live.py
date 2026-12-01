#!/usr/bin/env python3
"""Backward liveness of callee-saved registers and stack slots at the W6 pass's continuation entries, over the private
disassembly (scratch/re/b0173BF00.dis) and body image. Calls clobber r0, r2..r79 and read r3..r11; every return reads
r94..r127 but r126, which the frames here restore.

    python scripts/diag/w6_live.py
"""
import re
import struct

lines = {}
for l in open('scratch/re/b0173BF00.dis'):
    m = re.match(r'\s*([0-9A-Fa-f]{8}):\s+\S+\s+(\S+)\s*(.*)$', l)
    if m:
        lines[int(m.group(1), 16)] = (m.group(2), m.group(3).strip())
raw = open('analysis/spu/body_0173BF00.bin', 'rb').read()
tab = [(struct.unpack('>i', raw[0x12D3C - 0x4000 + i * 4:][:4])[0] + 0x12D3C) & 0x3ffff for i in range(75)]
STORE = ('stqd', 'stqx', 'stqa', 'stqr')


def regs(s):
    return [int(x) for x in re.findall(r'\$r(\d+)', s)]


def tgt(s):
    m = re.search(r'0x([0-9A-Fa-f]+)\s*$', s)
    return int(m.group(1), 16) if m else None


def info(a):
    op, s = lines[a]
    r = regs(s)
    use, de, succ = set(), set(), [a + 4]
    slot = None
    if op.startswith('hb') or op in ('nop', 'lnop', 'stop', 'sync', 'dsync'):
        if op == 'stop': succ = []
        return use, de, succ
    if op in ('br', 'bra'):
        return use, de, [tgt(s)]
    if op in ('brsl', 'brasl'):
        t = tgt(s)
        if t == a + 4 or t == a + 8:
            de.add(r[0]); return use, de, [t]
        de |= set(range(0, 80)) - {1}
        use |= set(range(3, 12))
        return use, de, [a + 4]
    if op == 'bisl':
        use.add(r[1]); de |= set(range(0, 80)) - {1}
        return use, de, [a + 4]
    if op == 'bi':
        use.add(r[0])
        if a == 0x12D38: return use, de, sorted(set(tab))
        if r[0] == 0: return use | set(range(94, 126)) | {127}, de, []
        return use, de, [a + 4]
    if op in ('brz', 'brnz', 'brhz', 'brhnz'):
        use.add(r[0]); return use, de, [tgt(s), a + 4]
    if op in ('biz', 'binz', 'bihz', 'bihnz'):
        use |= {r[0], r[1]}; return use, de, [a + 4]
    if op in STORE:
        use |= set(r)
        if op == 'stqd' and len(r) == 2 and r[1] == 1:
            m = re.search(r',\s*(-?0x[0-9A-Fa-f]+|-?\d+)\(', s)
            de.add(('s', int(m.group(1), 0)))
        return use, de, succ
    if op == 'wrch':
        use |= set(r); return use, de, succ
    if op == 'rdch' or op == 'rchcnt':
        de.add(r[0]); return use, de, succ
    if op == 'lqd' and len(r) == 2 and r[1] == 1:
        m = re.search(r',\s*(-?0x[0-9A-Fa-f]+|-?\d+)\(', s)
        return {1, ('s', int(m.group(1), 0))}, {r[0]}, succ
    if r:
        de.add(r[0]); use |= set(r[1:])
        if op == 'iohl': use.add(r[0])
    return use, de, succ


def run(entries, lo, hi, stop=()):
    nodes, todo = {}, list(entries)
    while todo:
        a = todo.pop()
        if a in nodes or a in stop or not (lo <= a < hi) or a not in lines: continue
        nodes[a] = info(a); todo += nodes[a][2]
    live = {a: set() for a in nodes}
    ch = True
    order = sorted(nodes, reverse=True)
    while ch:
        ch = False
        for a in order:
            u, d, s = nodes[a]
            out = set()
            for t in s: out |= live.get(t, set())
            n = u | (out - d)
            if n != live[a]: live[a] = n; ch = True
    return live


def show(t, live, a):
    v = live[a]
    print(t, '%05X' % a, 'regs', sorted(x for x in v if isinstance(x, int) and x >= 80), 'volatile', sorted(x for x in v if isinstance(x, int) and x < 80),
          'slots', ['%X' % x[1] for x in sorted(v, key=str) if not isinstance(x, int)])


if __name__ == '__main__':
    M = run([0x11F40], 0x11E88, 0x122F0)
    show('submesh operation', M, 0x11F40)
    N = run([0x157BC], 0x15160, 0x1586C)
    show('list loop', N, 0x157BC)
    show('list loop', N, 0x157E0)
    show('list loop, index read', N, 0x15334)
    L = run([0x12CDC], 0x129E0, 0x15160)
    show('interpreter, every opcode', L, 0x12CDC)
    tab = [tab[k] for k in (0x00, 0x05, 0x09, 0x0A, 0x3B, 0x3C)]
    L = run([0x12CDC], 0x129E0, 0x15160)
    show('interpreter, the six opcodes the native pass takes', L, 0x12CDC)
