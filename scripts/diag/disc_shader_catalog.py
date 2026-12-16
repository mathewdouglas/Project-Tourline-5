"""Extract every SHDS vertex and fragment program from local files into a catalog.

  .venv\\Scripts\\python scripts\\diag\\disc_shader_catalog.py <out dir> <file|dir>...
out/vp/vp_<hash>.bin : vertex program, host words up to END, named by the renderer's cache hash
out/fp/<n>/<structure16>.fp : one raw payload per fragment structure (chunks of 16000 for the library pass)
out/index.json : counts and defined pairs
Game-derived output: keep it local.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pair_coverage import vp_program, vp_hash  # noqa: E402
from fp_coverage import structure  # noqa: E402
import struct


def main():
    out = Path(sys.argv[1]); (out / 'vp').mkdir(parents=True, exist_ok=True)
    files = []
    for a in sys.argv[2:]:
        p = Path(a)
        files += [q for q in p.rglob('*') if q.is_file()] if p.is_dir() else [p]
    vps, fps, pairs, ntab, nfiles = {}, {}, set(), 0, 0
    for f in files:
        try: d = f.read_bytes()
        except OSError: continue
        if b'SHDS' not in d: continue
        nfiles += 1
        s = 0
        while True:
            h = d.find(b'SHDS', s)
            if h < 0: break
            s = h + 4
            if h + 0x44 > len(d): continue
            ndef, nvp = struct.unpack_from('>HH', d, h + 0x16)
            tdef, tvp = struct.unpack_from('>II', d, h + 0x1C)
            nfp = struct.unpack_from('>H', d, h + 0x34)[0]
            tfp = struct.unpack_from('>I', d, h + 0x40)[0]
            if not (0 < nvp <= 8192 and 0 < nfp <= 8192 and ndef <= 16384): continue
            model = d.rfind(b'MDL3', 0, h)
            for base in ([model, h] if model >= 0 else [h]):
                try:
                    vrec = [struct.unpack_from('>II', d, base + tvp + i * 0x28) for i in range(nvp)]
                    frec = [struct.unpack_from('>II', d, base + tfp + i * 0x20 + 4) for i in range(nfp)]
                    defs = [struct.unpack_from('>HH', d, base + tdef + i * 0x0C + 8) for i in range(ndef)]
                except struct.error:
                    continue
                if not all(o and z and base + o + z <= len(d) for o, z in vrec + frec): continue
                ntab += 1
                vh = []
                for o, z in vrec:
                    prog = vp_program(d[base + o:base + o + z])
                    hh = vp_hash(prog) if prog else None
                    if hh and hh not in vps: vps[hh] = prog
                    vh.append(hh)
                fh = []
                for o, z in frec:
                    raw = d[base + o:base + o + z]
                    st = structure(raw)
                    if st and st not in fps: fps[st] = raw
                    fh.append(st)
                for a, b in defs:
                    if a < nvp and b < nfp and vh[a] and fh[b]: pairs.add((vh[a], fh[b]))
                break
    for hh, prog in vps.items():
        (out / 'vp' / f'vp_{hh:08x}.bin').write_bytes(prog)
    for i, (st, raw) in enumerate(sorted(fps.items())):
        dd = out / 'fp' / str(i // 16000); dd.mkdir(parents=True, exist_ok=True)
        (dd / f'{st[:16]}.fp').write_bytes(raw)
    (out / 'index.json').write_text(json.dumps(dict(files=nfiles, tables=ntab, vp=len(vps), fp=len(fps),
                                                    pairs=sorted([f'{a:08x}', b] for a, b in pairs))))
    print(f'{nfiles} files, {ntab} tables, {len(vps)} vertex programs, {len(fps)} fragment structures, {len(pairs)} pairs')


if __name__ == '__main__':
    main()
