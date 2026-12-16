"""Reference reader for GT5's GT.VOL (BCUS98114), the format src/gt5p_disc_shaders.cpp reads.

Derived from the player's own files (docs/progress-gt5.md, 2026-12-17). Nothing secret is stored here:
the name string and the four polynomials are read from the player's executable at the addresses in
config/targets.json (volume_key).

  gt_vol.py --elf <EMAIN.ELF> --vol <GT.VOL> [--target BCUS98114-v104] stats
  gt_vol.py ... check [N]        decrypt N random entries under 4 MB and check each inflates (or is stored)
  gt_vol.py ... extract IDX OUT  write one entry's decoded bytes

Output is derived from the game: keep it in scratch/ or outside the repository.
"""
import argparse
import json
import pathlib
import random
import struct
import sys
import zlib

W = (17, 19, 23, 29)
ROOT = pathlib.Path(__file__).resolve().parents[2]


def elf_bytes_at(elf, vaddr, size=None):
    """Bytes of a 64-bit big-endian ELF at a virtual address (program headers)."""
    phoff, = struct.unpack_from('>Q', elf, 0x20)
    phentsize, phnum = struct.unpack_from('>HH', elf, 0x36)
    for i in range(phnum):
        p = phoff + i * phentsize
        typ, = struct.unpack_from('>I', elf, p)
        off, va, _, filesz = struct.unpack_from('>QQQQ', elf, p + 8)
        if typ == 1 and va <= vaddr < va + filesz:
            o = off + vaddr - va
            return elf[o:o + size] if size else elf[o:elf.index(b'\0', o)]
    raise SystemExit(f'address {vaddr:#x} is not in the executable')


class Key:
    def __init__(self, elf, spec):
        s, p = (int(x, 16) for x in spec.split(','))
        name = elf_bytes_at(elf, s)
        self.polys = struct.unpack('>4I', elf_bytes_at(elf, p, 16))
        crc = 0
        for b in name:
            crc ^= b << 24
            for _ in range(8):
                crc = ((crc << 1) ^ (0x04C11DB7 if crc & 0x80000000 else 0)) & 0xFFFFFFFF
        self.base = ~crc & 0xFFFFFFFF

    def regs(self, seed):
        v, r = self.base ^ seed, []
        for p, w in zip(self.polys, W):
            for _ in range(32):
                v = ((v << 1) ^ (p if v & 0x80000000 else 0)) & 0xFFFFFFFF
            v = ~v & 0xFFFFFFFF
            r.append(v & ((1 << w) - 1))
        return r

    def xor(self, data, seed):
        """Each byte is XORed with the low bytes of the four registers, each rotated right by 8 per byte."""
        tables = []
        for v, w in zip(self.regs(seed), W):
            m, t = (1 << w) - 1, []
            for _ in range(w):           # period w
                t.append(v & 255)
                v = ((v >> 8) | (v << (w - 8))) & m
            tables.append(t)
        out = bytearray(data)
        for i in range(len(out)):
            out[i] ^= tables[0][i % 17] ^ tables[1][i % 19] ^ tables[2][i % 23] ^ tables[3][i % 29]
        return bytes(out)


def varint(t, p):
    c = t[p]
    if c < 0x80: return c, p + 1
    if c < 0xC0: return ((c & 0x3F) << 8) | t[p + 1], p + 2
    if c < 0xE0: return ((c & 0x1F) << 16) | (t[p + 1] << 8) | t[p + 2], p + 3
    if c < 0xF0: return ((c & 0x0F) << 24) | int.from_bytes(t[p + 1:p + 4], 'big'), p + 4
    return int.from_bytes(t[p + 1:p + 5], 'big'), p + 5


def b12(t, p, n):
    out, bit = [], p * 8
    for _ in range(n):
        v = int.from_bytes(t[bit // 8:bit // 8 + 3], 'big')
        out.append((v >> (12 - bit % 8)) & 0xFFF)
        bit += 12
    return out


class Volume:
    def __init__(self, path, key):
        self.f, self.key = open(path, 'rb'), key
        self.f.seek(0x800)
        head = self.f.read(16)
        for seed in range(64):           # the table of contents' seed
            d = key.xor(head, seed)
            if struct.unpack_from('<I', d)[0] == 0xFFF7EEC5:
                break
        else:
            raise SystemExit('table of contents not found (wrong key?)')
        self.f.seek(0x800)
        raw = self.f.read(0x200000)
        d = key.xor(raw, seed)
        z = zlib.decompressobj(-15)
        self.toc = z.decompress(d[8:])
        used = len(raw) - 8 - len(z.unused_data)
        if self.toc[:4] != struct.pack('>I', 0x5B74516E):
            print('warning: unexpected table magic', self.toc[:4].hex(), file=sys.stderr)
        self.data = (0x800 + 8 + used + 0x7FF) & ~0x7FF
        tree, = struct.unpack_from('>I', self.toc, 0xC)
        self.entries = self.walk(tree)

    def walk(self, b):
        t = self.toc
        root = int.from_bytes(t[b + 1:b + 4], 'big')
        p, out = b + 6, []
        while p < b + root:
            h = b12(t, p, 1)[0]
            n = h & 0x7FF
            assert h & 0x800, f'non-leaf page at {p - b:#x}'
            for o in b12(t, p, 1 + n)[1:]:
                q = p + o
                fl = t[q]
                idx, q = varint(t, q + 1)
                a, q = varint(t, q)
                if fl & 1:
                    size, q = varint(t, q)
                    csize = a
                else:
                    size, csize = a, None
                seg, q = varint(t, q)
                out.append((idx, csize, size, seg))
            p = q
        return out

    def read(self, e, limit=None):
        idx, csize, size, seg = e
        self.f.seek(self.data + seg * 0x800)
        raw = self.key.xor(self.f.read(csize if csize is not None else size), idx)
        if csize is None:
            return raw
        if struct.unpack_from('<I', raw)[0] != 0xFFF7EEC5:
            raise ValueError(f'entry {idx}: no compression header')
        return zlib.decompressobj(-15).decompress(raw[8:], limit or 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--vol', required=True)
    ap.add_argument('--target', default='BCUS98114-v104')
    ap.add_argument('cmd', choices=['stats', 'check', 'extract'])
    ap.add_argument('args', nargs='*')
    a = ap.parse_args()
    spec = json.load(open(ROOT / 'config' / 'targets.json'))[a.target]['volume_key']
    vol = Volume(a.vol, Key(open(a.elf, 'rb').read(), spec))
    ents = vol.entries
    if a.cmd == 'stats':
        comp = sum(1 for e in ents if e[1] is not None)
        print(f'{len(ents)} entries ({comp} compressed), indices {min(e[0] for e in ents)}-{max(e[0] for e in ents)}, '
              f'data at {vol.data:#x}, {sum(e[2] for e in ents) / 1e9:.1f} GB decoded')
    elif a.cmd == 'check':
        n = int(a.args[0]) if a.args else 40
        bad = 0
        small = [e for e in ents if (e[1] or e[2]) < (4 << 20)]   # pure Python: skip the large ones
        for e in random.sample(small, min(n, len(small))):
            try:
                d = vol.read(e)
                if len(d) != e[2]: raise ValueError(f'size {len(d)} != {e[2]}')
            except Exception as x:
                bad += 1
                print('entry', e[0], x)
        print(f'{n - bad}/{n} entries decode')
        sys.exit(1 if bad else 0)
    else:
        idx = int(a.args[0], 0)
        e = next(e for e in ents if e[0] == idx)
        pathlib.Path(a.args[1]).write_bytes(vol.read(e))


if __name__ == '__main__':
    main()
