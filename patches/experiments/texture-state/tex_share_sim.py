#!/usr/bin/env python3
"""Offline reuse simulator for the replay pre-pass's texture resolution.

Reads RSX_CAP manifests (manifest.txt, one per captured frame) and counts,
for the draws in submission order, how many texture-unit resolutions each
reuse policy would still have to run:

  none      every sampled unit of every draw resolves (RSX_SRV_SHARE=0)
  share1    RSX_SRV_SHARE as built: a draw whose inputs equal the previous
            resolving draw's (one owner) reuses the owner's whole table
  shareN    the same with an N-entry owner table (most recent first)
  unit      per-unit reuse: a unit resolves only if its record differs from
            the last resolved record of that unit (whole memo dropped when
            the colour targets or stencil bit 26 change)
  share1+unit  share1 first; a draw that misses resolves only changed units

The manifest carries no fragment-program sampled mask, so every bound unit
counts as sampled (RSX_SRV_FAST=0 behaviour): all counts are upper bounds on
work and lower bounds on reuse. It also carries no target-table generation,
sub-viewport count or copy pointers, so those invalidations are not modelled
(they reduce reuse for every policy alike; inside one race frame they are rare).

Unit key: offset, format, size, depth, remap, location, and (--strict, the
default) control0/filter/address too, which the backend keeps outside the
compared record; --loose drops those three.

Usage: tex_share_sim.py <manifest.txt|capture dir>... [--loose] [--n 2,4,8,16]
"""
import os
import re
import sys

DRAW = re.compile(r"^op(\d+) DRAW\s+rt=0x([0-9A-F]+) mrt=0x([0-9A-F]+)/0x([0-9A-F]+)/0x([0-9A-F]+)")
DS = re.compile(r"^\s+ds=0x([0-9A-F]+)")
UNIT = re.compile(r"^\s+t(\d+) off=0x([0-9A-F]+) fmt=0x([0-9A-F]+) \S+ (\d+)x(\d+) depth=(\d+) remap=0x([0-9A-F]+) "
                  r"ctl0=0x([0-9A-F]+) filter=0x([0-9A-F]+) address=0x([0-9A-F]+) loc=(\w+)")


def parse(path, strict=True):
    """Draws as (target key, {unit: unit key}) in submission order."""
    draws, cur = [], None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = DRAW.match(line)
            if m:
                cur = [(m.group(2), m.group(3), m.group(4), m.group(5)), {}, 0]
                draws.append(cur)
                continue
            if line.startswith("op"):
                cur = None
                continue
            if cur is None:
                continue
            m = DS.match(line)
            if m:
                cur[2] = int(m.group(1), 16) & (1 << 26)
                continue
            m = UNIT.match(line)
            if m:
                g = m.groups()
                key = g[1:7] + (g[10],) + (g[7:10] if strict else ())
                cur[1][int(g[0])] = key
    return [((d[0], d[2]), d[1]) for d in draws]


def table_key(tgt, units):
    return (tgt, tuple(sorted(units.items())))


def simulate(draws, ns):
    total = sum(len(u) for _, u in draws)
    res = {"draws": len(draws), "none": total}
    # share-N (N=1 is the built policy)
    for n in ns:
        owners, work, hits = [], 0, 0
        for tgt, units in draws:
            k = table_key(tgt, units)
            if k in owners:
                hits += 1
                if n > 1:   # most recent first
                    owners.remove(k); owners.insert(0, k)
                continue
            work += len(units)
            owners.insert(0, k)
            del owners[n:]
        res["share%d" % n] = (work, hits)
    # per-unit
    def unit_work(draws, with_share):
        memo, mtgt, work, owner = {}, None, 0, None
        for tgt, units in draws:
            k = table_key(tgt, units)
            if with_share and k == owner:
                continue
            owner = k
            if tgt != mtgt:
                memo, mtgt = {}, tgt
            for u, key in units.items():
                if memo.get(u) != key:
                    work += 1
                    memo[u] = key
        return work
    res["unit"] = unit_work(draws, False)
    res["share1+unit"] = unit_work(draws, True)
    return res


def main(argv):
    strict = "--loose" not in argv
    ns = [1, 2, 4, 8, 16]
    paths = []
    it = iter(argv)
    for a in it:
        if a == "--loose":
            continue
        if a == "--n":
            ns = sorted({1} | {int(x) for x in next(it).split(",")})
            continue
        if os.path.isdir(a):
            for root, _, files in os.walk(a):
                if "manifest.txt" in files:
                    paths.append(os.path.join(root, "manifest.txt"))
        else:
            paths.append(a)
    if not paths:
        print(__doc__)
        return 2
    for p in sorted(paths):
        r = simulate(parse(p, strict), ns)
        t = r["none"] or 1
        print("%s: %d draws, %d unit resolutions without sharing (%s keys)" % (p, r["draws"], r["none"],
              "strict" if strict else "loose"))
        for n in ns:
            w, h = r["share%d" % n]
            print("  share%-3d draws reused %5.1f%%  unit work %6d (%5.1f%%)" % (n, 100.0 * h / max(r["draws"], 1), w, 100.0 * w / t))
        for k in ("unit", "share1+unit"):
            print("  %-11s                       unit work %6d (%5.1f%%)" % (k, r[k], 100.0 * r[k] / t))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
