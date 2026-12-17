"""Where a race's own pixel shader compiles come from, against the disc pass.

usage: race_compiles.py <compiler cache dir> <run .err> [--table N]

The cache is the run's own (holding disc-programs*-v1.bin from its disc pass);
the log needs RSX_SHADER_QLOG=1 (and RSX_PSO_DRVLOG=1 for driver builds).
Each program compiled after the race loading gate is put in one class:
  not on disc     no SHDS program with that identity (runtime-made or patched)
  past N          on disc, at fragment position N or later in the pass's build
                  order (the 0.6.3/0.6.4 renderer's 16,384-entry per-draw
                  shadow-unit table had filled there, so the pass built it
                  without those units; gt5p_disc_shaders.cpp kOldFpDynPrograms)
  within N        on disc and early: another state variant the pass did not build
Identity is rsx_fp_structural_hash (rsx_fp_decompiler.c), recomputed here.
"""
import argparse
from collections import Counter
from pathlib import Path
import re
import struct


def identity(code):
    """FNV-1a style (basis 0) over "FPS1", the instruction words (not inline constants), counts."""
    out, n, c, o = bytearray(b"FPS1"), 0, 0, 0
    while o + 16 <= len(code):
        out += code[o:o + 16]
        n += 1
        end = code[o + 1] & 1
        if (code[o + 5] | code[o + 9] | code[o + 13]) & 2 and any((code[o + j] & 3) == 2 for j in (5, 9, 13)):
            o += 16
            c += 1
        o += 16
        if end:
            break
    out += struct.pack("<II", n, c)
    h = 0
    for x in out:
        h = ((h ^ x) * 0x100000001b3) & 0xffffffffffffffff
    return f"{h:016x}"


def catalog_positions(cache):
    files = sorted(cache.glob("disc-programs*-v1.bin"))
    if not files:
        raise SystemExit(f"no disc-programs*-v1.bin in {cache}")
    b = files[0].read_bytes()
    if b[:8] != b"GT5DSC02":
        raise SystemExit(f"{files[0]}: unknown catalog format")
    count = struct.unpack_from("<Q", b, 16)[0] & 0xffffffff
    pos, i, fragment = {}, 24, 0
    for _ in range(count):
        kind, _cube, _vol, _refs, size = struct.unpack_from("<5I", b, i)
        if kind != 1:   # 0 model fragment program, 2 track fragment program, 1 vertex
            pos[identity(b[i + 20:i + 20 + size])] = fragment
            fragment += 1
        i += 20 + size
    return pos


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cache", type=Path)
    ap.add_argument("log", type=Path)
    ap.add_argument("--table", type=int, default=16384)
    args = ap.parse_args()
    pos = catalog_positions(args.cache)
    text = args.log.read_text(errors="replace")
    pre, gate, race = text.partition("[race-prewarm] loading gate ready")
    if not gate:
        raise SystemExit("no race loading gate in the log")
    compiles = re.findall(r"\[shc-q\].*?tgt=ps_6_0 h=\w+ id=(\w+) race=\d", race)
    ids = set(compiles)
    n = args.table
    cls = Counter("not on disc" if k not in pos else f"past {n}" if pos[k] >= n else f"within {n}" for k in ids)
    print(f"{len(pos)} fragment programs in the disc catalog")
    print(f"race pixel shader compiles: {len(compiles)} ({len(ids)} programs): " +
          ", ".join(f"{k} {v}" for k, v in sorted(cls.items())))
    # Units learned this session (RSX_FP_DYN_UNITS): the pass could not know them, so the
    # race built such a program baked first; later starts use the learned units.
    dyn = args.cache / "warmup-v1" / "fp-dyn-units-v1.txt"
    if dyn.exists():
        learned = {}
        for line in dyn.read_text().split("\n"):
            f = line.split()
            if len(f) == 2:
                learned[f[0]] = learned.get(f[0], 0) | int(f[1], 16)
        hit = Counter(f"{learned[k]:x}" for k in ids if k in learned)
        print(f"of those, shadow units learned this session: {sum(hit.values())} programs (" +
              ", ".join(f"units {k}: {v}" for k, v in sorted(hit.items())) + ")")
    drv = [float(ms) for ms in re.findall(r"\[pso-drv\] .*? ms=([\d.]+)", race)]
    if drv:
        slow = [ms for ms in drv if ms > 5]
        print(f"race driver builds: {len(drv)}, {sum(drv) / 1000:.1f} s; over 5 ms: {len(slow)}, {sum(slow) / 1000:.1f} s")


if __name__ == "__main__":
    main()
