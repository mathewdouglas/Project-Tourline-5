"""Static verifier for GT5 LOD discovery on BCUS98114-v104 and BCUS98114-v211 ELFs.

Loads each PS3 ELF's PT_LOAD segments into a virtual address image and runs the
exact RTTI + PPC code-pattern discovery used by src/gt5p_lod.cpp, asserting
every car render vtable, K/T render-state words, small-car factor, and
GTCourse::EnvironmentParameterInterface push slot + lod offset are uniquely found.
"""
import pathlib
import struct
import sys

H = 0xFFFF0000
F = 0xFFFFFFFF

K_TPICK_TOC = [(0x81220000, H), (0x38600000, F), (0xC1A90010, F), (0xFF8D0800, F)]
K_TPICK_ABS = [(0x3D200000, H), (0x38600000, F), (0xC1A90000, H), (0xFF8D0800, F)]
K_KPICK_TOC = [(0x81220000, H), (0x54A5103A, F), (0xC1A20000, H), (0x7C641B78, F), (0x7CA51670, F), (0xC0090014, F)]
K_KPICK_ABS = [(0x3D200000, H), (0x54A5103A, F), (0x7C641B78, F), (0x7CA51670, F), (0xC1A90000, H)]
K_SMALL_TOC = [
    (0x81220000, H), (0xC1820000, H), (0x38000001, F), (0xC00B0000, F),
    (0xEC210032, F), (0xC1A90004, F), (0xEC210372, F), (0xEC2107F2, F), (0xFF816000, F),
]
K_SMALL_ABS = [
    (0x3D200000, H), (0x38000001, F), (0xC1AB0000, F), (0xEC210372, F), (0xC0090000, H),
    (0x3D200000, H), (0xEC210032, F), (0xC0090000, H), (0xEC2107F2, F), (0xFF810000, F),
]

CAR_CALLS = [
    ("normal",  b"N8GTRender11CarGraphics4Impl16CallNormalRenderE\x00"),
    ("wheels",  b"N8GTRender11CarGraphics4Impl26CallNormalRenderWithWheelsE\x00"),
    ("shadow",  b"N8GTRender11CarGraphics4Impl16CallShadowRenderE\x00"),
    ("reflect", b"N8GTRender11CarGraphics4Impl17CallReflectRenderE\x00"),
]


def s16(w):
    v = w & 0xFFFF
    return v - 0x10000 if v >= 0x8000 else v


class ElfImage:
    def __init__(self, path: pathlib.Path):
        data = path.read_bytes()
        assert data[:4] == b"\x7fELF" and data[4] == 2 and data[5] == 2, "Not ELF64 BE"
        e_phoff = struct.unpack_from(">Q", data, 32)[0]
        e_phentsize, e_phnum = struct.unpack_from(">HH", data, 54)
        segs = []
        lo, hi = 1 << 64, 0
        for i in range(e_phnum):
            p_type, p_flags, p_off, p_vaddr, _, p_filesz, p_memsz, _ = struct.unpack_from(
                ">IIQQQQQQ", data, e_phoff + i * e_phentsize
            )
            if p_type == 1 and p_memsz > 0:
                segs.append((p_vaddr, p_off, p_filesz, p_memsz))
                lo = min(lo, p_vaddr)
                hi = max(hi, p_vaddr + p_memsz)
        self.lo = lo
        self.hi = hi
        buf = bytearray(hi - lo)
        for vaddr, off, filesz, _ in segs:
            buf[vaddr - lo : vaddr - lo + filesz] = data[off : off + filesz]
        self.buf = bytes(buf)

    def in_img(self, ea):
        return self.lo <= ea and ea + 4 <= self.hi

    def rd32(self, ea):
        if not self.in_img(ea):
            return 0
        return struct.unpack_from(">I", self.buf, ea - self.lo)[0]

    def find_bytes(self, needle: bytes):
        out = []
        pos = 0
        while True:
            idx = self.buf.find(needle, pos)
            if idx < 0:
                break
            out.append(self.lo + idx)
            pos = idx + 1
        return out

    def find_word(self, val: int):
        needle = struct.pack(">I", val)
        out = []
        pos = 0
        while True:
            idx = self.buf.find(needle, pos)
            if idx < 0:
                break
            if idx % 4 == 0:
                out.append(self.lo + idx)
            pos = idx + 1
        return out

    def find_code(self, pat):
        first_val, first_mask = pat[0]
        hits = []
        n = len(pat)
        # Fast scan using struct.unpack_from on 4-byte aligned offsets
        end = len(self.buf) - 4 * n
        buf = self.buf
        lo = self.lo
        for off in range(0, end + 1, 4):
            w0 = struct.unpack_from(">I", buf, off)[0]
            if (w0 & first_mask) != first_val:
                continue
            ok = True
            for k in range(1, n):
                wk = struct.unpack_from(">I", buf, off + 4 * k)[0]
                if (wk & pat[k][1]) != pat[k][0]:
                    ok = False
                    break
            if ok:
                hits.append(lo + off)
        return hits

    def branch_target(self, ea):
        w = self.rd32(ea)
        if (w >> 26) != 18 or (w & 2):
            return 0
        off = w & 0x03FFFFFC
        if off & 0x02000000:
            off -= 0x04000000
        return ea + off

    def bl_target(self, ea):
        w = self.rd32(ea)
        if (w & 0xFC000003) != 0x48000001:
            return 0
        return self.branch_target(ea)

    def through_stub(self, t):
        if (
            self.in_img(t)
            and self.rd32(t) == 0xF8410028
            and (self.rd32(t + 4) >> 16) == 0x3C42
            and (self.rd32(t + 8) >> 16) == 0x3842
        ):
            return self.branch_target(t + 12)
        return t

    def find_typeinfo(self, name: bytes):
        hits = self.find_bytes(name)
        assert len(hits) == 1, f"name {name} hits={len(hits)}"
        name_ea = hits[0]
        tis = []
        for h in self.find_word(name_ea):
            if self.in_img(h - 4) and self.in_img(self.rd32(h - 4)):
                tis.append(h - 4)
        assert len(tis) == 1, f"typeinfo for {name} hits={len(tis)}"
        return tis[0]

    def find_vtables(self, name: bytes):
        ti = self.find_typeinfo(name)
        vts = []
        for v in self.find_word(ti):
            if self.rd32(v - 4) == 0 and self.in_img(self.rd32(v + 4)):
                vts.append(v - 4)
        return vts

    def reaches(self, code, depth, inside):
        for i in range(512):
            ea = code + 4 * i
            if not self.in_img(ea):
                break
            w = self.rd32(ea)
            if w == 0x4E800020:
                nx = self.rd32(ea + 4)
                if (nx >> 16) == 0xF821 or nx == 0x7C0802A6:
                    break
                continue
            if (w >> 26) != 18:
                continue
            link = (w & 1) != 0
            raw = self.branch_target(ea)
            if not link and code < raw < code + 4 * 512:
                continue
            t = self.through_stub(raw)
            if not t or not self.in_img(t):
                continue
            if t <= inside and inside - t < 0x200:
                if not any(self.rd32(a) == 0x4E800020 for a in range(t, inside, 4)):
                    return True
            if depth > 1 and self.reaches(t, depth - 1, inside):
                return True
            if not link:
                break
        return False


def verify_elf(label: str, path: pathlib.Path):
    print(f"=== {label}: {path} ===")
    img = ElfImage(path)
    print(f"  image: 0x{img.lo:08X}..0x{img.hi:08X}")

    # 1. Car render vtables
    opds = {}
    for short, name in CAR_CALLS:
        vts = img.find_vtables(name)
        assert len(vts) == 1, f"{short} vtables={len(vts)}"
        opd = img.rd32(vts[0] + 8)
        code = img.rd32(opd)
        toc = img.rd32(opd + 4)
        refs = len(img.find_word(opd))
        assert img.in_img(opd) and img.in_img(code) and refs == 1, f"{short} opd=0x{opd:X} refs={refs}"
        opds[short] = (opd, code, toc)
        print(f"  car[{short:7s}]: opd=0x{opd:08X} code=0x{code:08X} toc=0x{toc:08X}")

    # 2. K and T words
    ta, tb = img.find_code(K_TPICK_TOC), img.find_code(K_TPICK_ABS)
    ka, kb = img.find_code(K_KPICK_TOC), img.find_code(K_KPICK_ABS)
    assert len(ta) + len(tb) == 1, f"T hits toc={len(ta)} abs={len(tb)}"
    assert len(ka) + len(kb) == 1, f"K hits toc={len(ka)} abs={len(kb)}"
    if ta:
        # Find TOC via PDIGraphics::ModelSet::Callback
        cb_vts = img.find_vtables(b"N11PDIGraphics8ModelSet8CallbackE\x00")
        toc = 0
        for vt in cb_vts:
            for i in range(64):
                o = img.rd32(vt + 8 + 4 * i)
                if not img.in_img(o) or not img.in_img(img.rd32(o)):
                    break
                c = img.rd32(o)
                for k in range(256):
                    if img.bl_target(c + 4 * k) == ta[0]:
                        toc = img.rd32(o + 4)
                        break
                if toc:
                    break
            if toc:
                break
        assert toc != 0, "TOC not found for T/K"
        t_ea = img.rd32(toc + s16(img.rd32(ta[0]))) + 0x10
        k_ea = img.rd32(toc + s16(img.rd32(ka[0]))) + 0x14
        mode = "TOC"
    else:
        t_ea = (s16(img.rd32(tb[0])) << 16) + s16(img.rd32(tb[0] + 8))
        k_ea = (s16(img.rd32(kb[0])) << 16) + s16(img.rd32(kb[0] + 16))
        mode = "ABS"
    assert k_ea == t_ea + 4, f"K=0x{k_ea:X} != T+4 (0x{t_ea+4:X})"
    print(f"  PDIGraphics LOD ({mode}): T=0x{t_ea:08X}, K=0x{k_ea:08X}")

    # 3. Small-car factor
    sa, sb = img.find_code(K_SMALL_TOC), img.find_code(K_SMALL_ABS)
    assert len(sa) + len(sb) == 1, f"small hits toc={len(sa)} abs={len(sb)}"
    if sa:
        small_ea = img.rd32(opds["normal"][2] + s16(img.rd32(sa[0]))) + 4
    else:
        small_ea = (s16(img.rd32(sb[0])) << 16) + s16(img.rd32(sb[0] + 16))
    print(f"  CarGraphics small_factor: 0x{small_ea:08X}")

    # 4. Environment push tail + s_lod + GTCourse::EnvironmentParameterInterface slots
    hits = []
    for off in range(0, len(img.buf) - 24, 4):
        w0 = struct.unpack_from(">I", img.buf, off)[0]
        if w0 != 0xC07F0010:
            continue
        w1, w2 = struct.unpack_from(">II", img.buf, off + 4)
        if w1 != 0xC09F0014 or (w2 & 0xFC000003) != 0x48000001:
            continue
        b = off + 12
        if struct.unpack_from(">I", img.buf, b)[0] == 0xE8410028:
            b += 4
        wb0, wb1 = struct.unpack_from(">II", img.buf, b)
        if wb0 == 0x887F0018 and (wb1 & 0xFC000003) == 0x48000001:
            hits.append(img.lo + off)
    assert len(hits) == 1, f"push_tail hits={len(hits)}"
    push_tail = hits[0]
    imms = []
    for ea in range(push_tail - 4, push_tail - 0x80, -4):
        w = img.rd32(ea)
        if (w & 0xFFE00000) == 0x3BE00000 and ((w >> 16) & 31) > 2:
            imms.append(s16(w))
            if len(imms) == 2:
                break
    assert len(imms) == 2
    s_lod = min(imms)
    assert max(imms) - s_lod == 0x1C and 0x1000 <= s_lod <= 0x2000
    print(f"  env push_tail=0x{push_tail:08X} s_lod=0x{s_lod:04X} (lodEnv=0x{s_lod+0x1C:04X})")

    # Secondary vtable slot [2] on GTCourse::EnvironmentParameterInterface
    ge = img.find_typeinfo(b"N8PDIScene17GlobalEnvironmentE\x00")
    ti = img.find_typeinfo(b"N8GTCourse29EnvironmentParameterInterfaceE\x00")
    n_bases = img.rd32(ti + 0xC)
    base_off = -1
    for i in range(n_bases):
        if img.rd32(ti + 0x10 + 8 * i) == ge:
            base_off = img.rd32(ti + 0x14 + 8 * i) >> 8
            break
    assert base_off > 0, "GlobalEnvironment base not found"
    neg_off = (0 - base_off) & 0xFFFFFFFF
    sec_vts = [v + 4 for v in img.find_word(ti) if img.rd32(v - 4) == neg_off and img.in_img(img.rd32(v + 4))]
    assert len(sec_vts) == 1, f"sec_vts={len(sec_vts)}"
    thunk_opd = img.rd32(sec_vts[0] + 8)
    thunk_code = img.rd32(thunk_opd)
    assert img.rd32(thunk_code) == (0x38630000 | ((-base_off) & 0xFFFF))
    body = img.branch_target(thunk_code + 4)
    assert img.reaches(body, 4, push_tail), "body does not reach push_tail"
    print(f"  env track thunk: base_off=+{base_off} opd=0x{thunk_opd:08X} thunk=0x{thunk_code:08X} body=0x{body:08X}")
    print(f"  PASS ({label})\n")


if __name__ == "__main__":
    targets = [
        ("BCUS98114-v104", pathlib.Path(r"D:\pt5-040-111\root_v104\input\EMAIN.ELF")),
        ("BCUS98114-v211", pathlib.Path(r"D:\pt5-040-111\root_v211\input\EMAIN.ELF")),
    ]
    for label, p in targets:
        if not p.exists():
            print(f"SKIP {label}: {p} not found")
            continue
        verify_elf(label, p)
    print("ALL STATIC LOD CHECKS PASSED")
