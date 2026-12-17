"""Match an RSX_PSO_DRVLOG race to a local prepared race index.

Use a private copy of the compiler cache made before a race, plus an old
log with RSX_CMD_CHECK=1 (it records the root pointer used by the logger).
The three 32-bit diagnostic hashes are evidence of coverage, not identity
checks or a prediction of wall time. The renderer verifies the real PSOs.
"""
import argparse
from collections import Counter
from functools import lru_cache
from pathlib import Path
import re
import struct


def fnv(data):
    h = 2166136261
    for b in data:
        h = (h ^ b) * 16777619 & 0xffffffff
    return h


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--index", default="race-v1.txt",
                        help="race-set-v1.txt: the set the loading gate prepared")
    args = parser.parse_args()
    warm = args.cache / "warmup-v1"
    text = args.log.read_text(errors="replace")
    roots = re.findall(r"\[cmd-check\] root signature ([0-9A-Fa-f]+):", text)
    _, gate, race = text.partition("[race-prewarm] loading gate ready")
    if not gate or not roots:
        parser.error("need a race gate and root signature logs")
    calls = [(int(ps, 16), int(vs, 16), int(st, 16), float(ms))
             for ps, vs, st, ms in re.findall(r"\[pso-drv\] ps=(\w+) vs=(\w+) st=(\w+) il=\d+ ms=([\d.]+)", race)]
    if not calls:
        parser.error("missing driver logs")

    @lru_cache(None)
    def stage(key):
        return fnv((warm / f"code_{key:016x}.dxbc").read_bytes())

    # Same six descriptor regions and final two mixes as the backend logger.
    # Recover the logged root pointer from each matching stage/state tuple.
    index = set()
    for line in (warm / args.index).read_text().splitlines():
        key = int(line, 16)
        path = warm / f"pso_{key:016x}.recipe"
        if not path.exists():  # listed by a race the game was stopped in
            continue
        b = path.read_bytes()
        if len(b) != 2760 or struct.unpack_from("<QIIQ", b) != (0x31574D5241503547, 1, 2760, key):
            raise ValueError(f"unexpected recipe {line}")
        vs, ps = struct.unpack_from("<QQ", b, 24)
        d = b[48:704]
        state = fnv(d[120:448] + d[452:548] + d[580:612] + d[616:624] + d[612:616])
        topology, targets = struct.unpack_from("<II", d, 572)
        mask = struct.unpack_from("<I", d, 448)[0]
        inputs = struct.unpack_from("<I", d, 560)[0]
        state = (state ^ targets ^ (inputs << 8) ^ (topology << 16) ^ mask) * 16777619 & 0xffffffff
        index.add((stage(ps), stage(vs), state))
    matches = Counter()
    for root in roots:
        pointer = int(root, 16) & 0xffffffff
        for ps, vs, st, _ in calls:
            if (ps, vs, ((st * pow(16777619, -1, 2**32)) & 0xffffffff) ^ pointer) in index:
                matches[pointer] += 1
    if not matches:
        parser.error("no matching driver calls")
    root = matches.most_common(1)[0][0]
    ready = {(ps, vs, (st ^ root) * 16777619 & 0xffffffff) for ps, vs, st in index}
    for label, group in (("all", calls), ("over 5 ms", [c for c in calls if c[3] > 5])):
        hits = [c for c in group if c[:3] in ready]
        print(f"{label}: {len(hits)}/{len(group)} matched, "
              f"{sum(c[3] for c in hits):.1f}/{sum(c[3] for c in group):.1f} summed driver ms")


if __name__ == "__main__":
    main()
