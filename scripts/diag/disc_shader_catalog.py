"""Extract every SHDS vertex and fragment program from local files into a catalog.

  .venv\\Scripts\\python scripts\\diag\\disc_shader_catalog.py <out dir> <file|dir>...
out/vp/vp_<hash>.bin : vertex program, host words up to END, named by the renderer's cache hash
out/fp/<n>/<structure16>.fp : one raw payload per fragment structure (chunks of 16000 for the library pass)
out/index.json : counts and defined pairs
out/units.txt : "<structure16> <cube units> <volume units>" (hex masks) for RSX_SHADER_LIBRARY_UNITS, from
  each program's parameter table (SHDS +0x2C, 0x48-byte records keyed by the program's metadata offset;
  sampler lists at +0x14 and +0x38, 16-byte entries: name offset, type << 24 | unit; type 9 cube, 7 volume)
Game-derived output: keep it local.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pair_coverage import param_program, fragment_ranges, vp_program, vp_hash  # noqa: E402
from fp_coverage import structure  # noqa: E402
import re
import struct

SAMPLER = re.compile(rb'[A-Za-z_][A-Za-z0-9_]{1,63}')


def sampler_units(d, base, h, nfp, frec):
    """{metadata offset: (cube mask, volume mask)} from the SHDS parameter table, or {} if it does not parse."""
    metas = {m for m, o, z in frec}
    ptab = struct.unpack_from('>I', d, h + 0x2C)[0]
    out = {}
    for i in range(4 * nfp):
        r = base + ptab + 0x48 * i
        if r + 0x48 > len(d): break
        f = struct.unpack_from('>18I', d, r)
        if f[0] not in metas: continue
        cube = vol = 0
        try:
            for lst, n in ((f[5], f[2] & 0xFF), (f[14], (f[2] >> 8) & 0xFF)):
                for k in range(n if lst else 0):
                    no, tw = struct.unpack_from('>II', d, base + lst + 16 * k)
                    e = d.find(b'\0', base + no, base + no + 80)
                    if e < 0 or not SAMPLER.fullmatch(d[base + no:e]): raise ValueError
                    u = tw & 0xFF
                    if u > 15: raise ValueError
                    if tw >> 24 == 9: cube |= 1 << u
                    elif tw >> 24 == 7: vol |= 1 << u
        except (struct.error, ValueError):
            continue
        out[f[0]] = (cube, vol)
    return out


def main():
    out = Path(sys.argv[1]); (out / 'vp').mkdir(parents=True, exist_ok=True)
    files = []
    for a in sys.argv[2:]:
        p = Path(a)
        files += [q for q in p.rglob('*') if q.is_file()] if p.is_dir() else [p]
    vps, fps, pairs, ntab, nfiles = {}, {}, set(), 0, 0
    units = {}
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
                    frec3 = [struct.unpack_from('>III', d, base + tfp + i * 0x20) for i in range(nfp)]
                    frec = [(o, z) for m, o, z in frec3]
                    defs = [struct.unpack_from('>HH', d, base + tdef + i * 0x0C + 8) for i in range(ndef)]
                except struct.error:
                    continue
                if not all(o and z and base + o + z <= len(d) for o, z in vrec): continue
                ranges = fragment_ranges(d, base, h, frec)
                if not d.startswith(b"PACB") and not all(ranges): continue
                ntab += 1
                vh = []
                for o, z in vrec:
                    prog = vp_program(d[base + o:base + o + z])
                    hh = vp_hash(prog) if prog else None
                    if hh and hh not in vps: vps[hh] = prog
                    vh.append(hh)
                fh = []
                su = sampler_units(d, base, h, nfp, frec3)
                for (m, _, _), data in zip(frec3, ranges):
                    if not data:
                        fh.append(None)
                        continue
                    o, z = data
                    raw = d[o:o + z]
                    st = structure(raw)
                    if st and st not in fps: fps[st] = raw
                    if st and m in su:
                        c0, v0 = units.get(st[:16], (0, 0))
                        units[st[:16]] = (c0 | su[m][0], v0 | su[m][1])
                    fh.append(st)
                defs = [(a, param_program(d, base, h, nfp, b)) for a, b in defs]
                for a, b in defs:
                    if b is not None and a < nvp and vh[a] and fh[b]: pairs.add((vh[a], fh[b]))
                break
    for hh, prog in vps.items():
        (out / 'vp' / f'vp_{hh:08x}.bin').write_bytes(prog)
    for i, (st, raw) in enumerate(sorted(fps.items())):
        dd = out / 'fp' / str(i // 16000); dd.mkdir(parents=True, exist_ok=True)
        (dd / f'{st[:16]}.fp').write_bytes(raw)
    (out / 'units.txt').write_text(''.join(f'{s} {c:x} {v:x}\n' for s, (c, v) in sorted(units.items())))
    (out / 'index.json').write_text(json.dumps(dict(files=nfiles, tables=ntab, vp=len(vps), fp=len(fps),
                                                    pairs=sorted([f'{a:08x}', b] for a, b in pairs))))
    print(f'{nfiles} files, {ntab} tables, {len(vps)} vertex programs, {len(fps)} fragment structures, {len(pairs)} pairs, {len(units)} with unit types')


if __name__ == '__main__':
    main()
