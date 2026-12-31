"""A small ISO 9660 writer for the tests of disc images (disc_iso.py, launcher_window.py)."""
import struct

SECTOR = 2048


def iso(files, joliet=True, parts=(), gap=(), cut=0, loop=False, names=None):
    """files: path -> bytes. parts: stored in parts of 4 MB. gap: those parts do not follow each other. names: path -> other name."""
    both = lambda f, n: struct.pack('<' + f, n) + struct.pack('>' + f, n)
    tree = {}
    for p, d in files.items():
        node = tree
        for part in p.split('/')[:-1]: node = node.setdefault(part, {})
        node[p.split('/')[-1]] = d
    body = bytearray(SECTOR * 400); at = {}

    def place(data):
        s = len(body) // SECTOR; body.extend(data); body.extend(b'\0' * (-len(data) % SECTOR)); return s

    def data_of(node, path=''):
        for n, d in node.items():
            full = f'{path}/{n}'.strip('/')
            if isinstance(d, dict): data_of(d, full); continue
            size = 4 << 20 if full in parts else max(len(d), 1); at[full] = []
            for i in range(0, max(len(d), 1), size):
                if i and full in gap: place(b'gap')
                at[full].append((place(d[i:i + size]), len(d[i:i + size])))
    data_of(tree)
    table = [20]

    def folder(node, path, wide, parent):
        def rec(name, where, size, flags):
            r = both('I', where) + both('I', size) + b'\0' * 7 + bytes([flags, 0, 0]) + both('H', 1) + bytes([len(name)]) + name
            r += b'\0' * ((len(r) + 2) % 2); return bytes([len(r) + 2, 0]) + r
        mine = table[0]; table[0] += 4; rows = [rec(b'\0', mine, 4 * SECTOR, 2), rec(b'\1', parent or mine, 4 * SECTOR, 2)]
        for n, d in node.items():
            full = f'{path}/{n}'.strip('/'); shown = (names or {}).get(full, n)
            if isinstance(d, dict): rows.append(rec(shown.encode('utf-16-be') if wide else shown.upper().encode(), mine if loop and full.count('/') == 1 else folder(d, full, wide, mine), 4 * SECTOR, 2)); continue
            name = (shown + ';1').encode('utf-16-be') if wide else ((shown if '.' in shown else shown + '.').upper() + ';1').encode()
            rows += [rec(name, s, k, 0 if i + 1 == len(at[full]) else 0x80) for i, (s, k) in enumerate(at[full])]
        out = b''
        for r in rows:
            if len(out) % SECTOR + len(r) > SECTOR: out += b'\0' * (-len(out) % SECTOR)
            out += r
        assert len(out) <= 4 * SECTOR; body[mine * SECTOR:mine * SECTOR + len(out)] = out; return mine

    def descriptor(kind, wide, s):
        root = folder(tree, '', wide, 0); d = bytearray(SECTOR); d[0] = kind; d[1:7] = b'CD001\1'
        if wide: d[88:91] = b'%/E'
        d[158:166] = both('I', root); d[166:174] = both('I', 4 * SECTOR); body[s * SECTOR:(s + 1) * SECTOR] = d
    descriptor(1, False, 16)
    if joliet: descriptor(2, True, 17)
    end = 18 if joliet else 17; body[end * SECTOR:end * SECTOR + 7] = b'\xffCD001\1'
    return bytes(body[:len(body) - cut] if cut else body), at
