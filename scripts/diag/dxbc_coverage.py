"""Compiled-shader coverage: live cache DXBC (by type) present in a library cache.
  .venv\\Scripts\\python scripts\\diag\\dxbc_coverage.py <live cache dir> <library cache dir>
"""
import glob, os, struct, sys, collections

def kinds(d):
    out = {}
    for f in glob.glob(os.path.join(d, 'dxc-1.8.2502-sm60-v1', '*.dxbc')):
        b = open(f, 'rb').read(); i = b.find(b'DXIL')
        out[os.path.basename(f)] = (struct.unpack_from('<I', b, i + 8)[0] >> 16) if i >= 0 else -1
    return out

live, lib = kinds(sys.argv[1]), kinds(sys.argv[2])
for k, name in ((0, 'pixel'), (1, 'vertex')):
    L = {f for f, t in live.items() if t == k}; B = {f for f, t in lib.items() if t == k}
    print(f'{name}: live {len(L)}, library {len(B)}, live found in library {len(L & B)} ({100 * len(L & B) / max(1, len(L)):.1f}%)')
