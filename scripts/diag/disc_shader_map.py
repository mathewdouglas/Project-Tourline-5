"""Which unpacked GT.VOL files hold each vertex program / fragment structure.
  .venv\\Scripts\\python scripts\\diag\\disc_shader_map.py <vol dir> <out json>
Writes {"vp": {hash: [relpath...]}, "fp": {struct16: [relpath...]}}.
"""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pair_coverage import fragment_ranges, vp_program, vp_hash  # noqa: E402
from fp_coverage import structure  # noqa: E402

root = Path(sys.argv[1])
vmap, fmap = {}, {}
for f in root.rglob('*'):
    if not f.is_file(): continue
    try: d = f.read_bytes()
    except OSError: continue
    if b'SHDS' not in d: continue
    rel = str(f.relative_to(root)).replace('\\', '/')
    s = 0
    while True:
        h = d.find(b'SHDS', s)
        if h < 0: break
        s = h + 4
        if h + 0x44 > len(d): continue
        ndef, nvp = struct.unpack_from('>HH', d, h + 0x16)
        tvp = struct.unpack_from('>I', d, h + 0x20)[0]
        nfp = struct.unpack_from('>H', d, h + 0x34)[0]
        tfp = struct.unpack_from('>I', d, h + 0x40)[0]
        if not (0 < nvp <= 8192 and 0 < nfp <= 8192 and ndef <= 16384): continue
        model = d.rfind(b'MDL3', 0, h)
        for base in ([model, h] if model >= 0 else [h]):
            try:
                vrec = [struct.unpack_from('>II', d, base + tvp + i * 0x28) for i in range(nvp)]
                frec = [struct.unpack_from('>II', d, base + tfp + i * 0x20 + 4) for i in range(nfp)]
            except struct.error:
                continue
            if not all(o and z and base + o + z <= len(d) for o, z in vrec): continue
            ranges = fragment_ranges(d, base, h, frec)
            if not d.startswith(b"PACB") and not all(ranges): continue
            for o, z in vrec:
                p = vp_program(d[base + o:base + o + z])
                if p: vmap.setdefault(f'{vp_hash(p):08x}', set()).add(rel)
            for data in ranges:
                if not data: continue
                o, z = data
                st = structure(d[o:o + z])
                if st: fmap.setdefault(st[:16], set()).add(rel)
            break
Path(sys.argv[2]).write_text(json.dumps(dict(vp={k: sorted(v) for k, v in vmap.items()},
                                              fp={k: sorted(v) for k, v in fmap.items()})))
print(len(vmap), len(fmap))
