"""Compare a setting from GT5P_AB logs: pairs of runs, one with GT5P_AB=<s>, one with GT5P_AB=<s>,1.
  python scripts/diag/ab_pairs.py A.err B.err [A2.err B2.err ...]
For every stretch of the race that both runs of a pair have, with the setting off in one and on in the other."""
import math, re, sys
def read(p): return {int(m[1]): (int(m[2]), float(m[3]), float(m[4]), float(m[5])) for m in re.finditer(r"\[ab\] k=(\d+) s=(\d) fps=(\S+) mcyc=(\S+) ms=(\S+)", open(p, errors="replace").read())}
f = sys.argv[1:]; rows = []
for a, b in zip(f[::2], f[1::2]):
    x, y = read(a), read(b)
    for k in sorted(x.keys() & y.keys()):
        if x[k][0] != y[k][0]: rows.append((k, *((x[k], y[k]) if x[k][0] == 0 else (y[k], x[k]))))
if not rows: sys.exit("no pairs")
if len(rows) < 40:
    for k, o, n in rows: print(f"  {k:3d}  off {o[1]:6.1f} fps {o[2]:7.1f} Mcyc   on {n[1]:6.1f} fps {n[2]:7.1f} Mcyc")
for i, what in ((1, "FPS"), (2, "Mcycles a picture"), (3, "CPU ms a picture")):
    d = [math.log(n[i] / o[i]) for _, o, n in rows if o[i] > 0 and n[i] > 0]; m = sum(d) / len(d)
    se = math.sqrt(sum((v - m) ** 2 for v in d) / max(1, len(d) - 1) / len(d))
    print(f"{what:18s} on against off {100*(math.exp(m)-1):+6.2f}%  +- {200*se:.2f} (95%), {len(d)} stretches")
