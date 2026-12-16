"""Coverage of a live RSX_FP_CATALOG run by a disc_shader_catalog.py catalog.
  .venv\\Scripts\\python scripts\\diag\\disc_shader_coverage.py <live dir> <disc cat dir>
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fp_coverage import structure  # noqa: E402

SALT = 0x6A09E667
live, cat = Path(sys.argv[1]), Path(sys.argv[2])
dvp = {int(p.stem[3:], 16) for p in (cat / 'vp').glob('vp_*.bin')}
dfp = {p.stem for p in (cat / 'fp').rglob('*.fp')}
idx = json.loads((cat / 'index.json').read_text())
dpairs = {(int(a, 16), b[:16]) for a, b in idx['pairs']}
fps = {}
for p in live.glob('fp_*.bin'):
    s = structure(p.read_bytes())
    if s: fps[p.stem[3:]] = s[:16]
pairs = set()
for line in (live / 'pairs-v1.txt').read_text().split('\n'):
    if line.strip():
        v, f = line.split(); s = fps.get(f.zfill(16))
        if s: pairs.add((int(v, 16), s))
def vp_on(v): return v in dvp or (v ^ SALT) in dvp
def base(v): return v if v in dvp else v ^ SALT
lv = {v for v, _ in pairs}; lf = {f for _, f in pairs}
gpu = sum(1 for v in lv if v not in dvp and (v ^ SALT) in dvp)
pct = lambda a, b: f'{a}/{b} ({100 * a / max(1, b):.1f}%)'
print('disc:', idx['vp'], 'VP,', idx['fp'], 'FP structures,', len(dpairs), 'defined pairs')
print('live distinct VP (incl gpu-fetch variants):', len(lv), ' on disc:', pct(sum(map(vp_on, lv)), len(lv)), ' of which gpu-fetch variant:', gpu)
print('live distinct VP programs:', len({base(v) for v in lv if vp_on(v)} | {v for v in lv if not vp_on(v)}))
print('live distinct FP structures:', len(lf), ' on disc:', pct(len(lf & dfp), len(lf)))
both = sum(1 for v, f in pairs if vp_on(v) and f in dfp)
print('live pairs:', len(pairs), ' VP on disc', pct(sum(vp_on(v) for v, _ in pairs), len(pairs)),
      ' FP on disc', pct(sum(f in dfp for _, f in pairs), len(pairs)), ' both', pct(both, len(pairs)),
      ' defined together', pct(sum((base(v), f) in dpairs for v, f in pairs), len(pairs)))
