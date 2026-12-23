#!/usr/bin/env python3
"""Find where an executable keeps the player's car (config/targets.json, "car_data").

Reads the ELF only. Classes are found by their RTTI names, and every field by
the displacement the game's own getter in GTVehicle::DirectCarStatus loads, so
nothing is carried from one version to another. The method and the field list
come from gt5-recomp's gt5_telemetry.cpp (MIT, third_party_notices/).

  python scripts/diag/car_data_layout.py <EMAIN.ELF> [--slots]
"""
import re, struct, sys

LO, HI = 0x10000, 0x02000000


class Image:
    def __init__(self, path):
        d = open(path, "rb").read()
        assert d[:4] == b"\x7fELF" and d[4] == 2 and d[5] == 2, "not a 64-bit big-endian ELF"
        self.m = bytearray(HI)
        off, = struct.unpack_from(">Q", d, 32)
        size, num = struct.unpack_from(">HH", d, 54)
        for i in range(num):
            t, _, o, v, _, fs, _, _ = struct.unpack_from(">IIQQQQQQ", d, off + i * size)
            if t == 1 and fs and v + fs <= HI:
                self.m[v:v + fs] = d[o:o + fs]

    def w(self, a):
        return struct.unpack_from(">I", self.m, a)[0] if self.ok(a) else 0

    @staticmethod
    def ok(a):
        return LO <= a < HI - 4 and not a & 3

    def words(self, value, frm=LO):
        pat, at = struct.pack(">I", value), frm
        while True:
            at = self.m.find(pat, at)
            if at < 0:
                return
            if not at & 3:
                yield at
            at += 1

    def vtable(self, name):
        for m in re.finditer(rb"(?<![A-Za-z0-9_])" + re.escape(name.encode()) + b"\0", self.m):
            for h in self.words(m.start()):
                if not self.w(h - 4):
                    continue
                for v in self.words(h - 4):
                    if self.w(v - 4) == 0:
                        return v - 4
        return 0

    def slot(self, vt, n):
        opd = self.w(vt + 8 + 4 * n)
        return (opd, self.w(opd)) if self.ok(opd) else (0, 0)

    @staticmethod
    def target(a, w):
        li = w & 0x03FFFFFC
        return a + (li - 0x04000000 if li & 0x02000000 else li)

    def stub(self, t):
        w = self.w(t + 12)
        return self.target(t + 12, w) if self.w(t) == 0xF8410028 and w >> 26 == 18 and not w & 3 else t

    def disps(self, code, depth=1):
        """(op, displacement) loads of a getter and of what it calls first."""
        out, reach, calls = [], code, []
        for i in range(48):
            a = code + 4 * i
            w = self.w(a)
            op, ra = w >> 26, w >> 16 & 31
            if op in (32, 34, 40, 42, 48, 50) and ra not in (1, 2):
                out.append(({32: "u32", 34: "u8", 40: "u16", 42: "s16", 48: "f32", 50: "f64"}[op], w & 0xFFFF))
            if op == 14 and ra not in (0, 1, 2):
                out.append(("addi", w & 0xFFFF))
            if op == 16:
                bd = w & 0xFFFC
                reach = max(reach, a + (bd - 0x10000 if bd & 0x8000 else bd))
            if op == 18 and w & 3 == 1:
                calls.append(self.stub(self.target(a, w)))
            if (w == 0x4E800020 or (op == 18 and not w & 3)) and a >= reach:
                break
        if depth:
            for c in calls[:8]:
                if self.ok(c):
                    out += self.disps(c, depth - 1)
        return out


# name, displacement(s) known from 1.00 and 2.11
FIELDS = [("tacho", 0x674), ("speed", 0x820), ("gear", (0x6DC, 0x6E0)), ("brake", 0x60C), ("throttle", 0x600),
          ("accel", 0x604), ("steer", 0x87C), ("handbrake", 0x610), ("lat_g", 0x82C), ("velocity", 0x7CC),
          ("shift_rpm", 0x66A), ("redline", (0x2BE, 0x2AA))]


def main():
    im = Image(sys.argv[1])
    drv, car, st = (im.vtable(n) for n in ("N7GTPilot14CarDriverHumanE", "N9GTVehicle9CarObjectE",
                                           "N9GTVehicle15DirectCarStatusE"))
    print("vtables: CarDriverHuman %08X  CarObject %08X  DirectCarStatus %08X" % (drv, car, st))
    if not (drv and car and st):
        sys.exit("a class was not found")
    for s in range(30, 90):
        (_, c0), (opd, c1) = im.slot(drv, s - 1), im.slot(drv, s)
        a0, a1 = im.w(c0), im.w(c1)
        if a0 >> 16 == a1 >> 16 == 0x8863 and im.w(c0 + 4) == im.w(c1 + 4) == 0x4E800020 and (a1 & 0xFFFF) == (a0 & 0xFFFF) + 1:
            print("driver getter: slot %d, descriptor %08X, code %08X, lbz r3,0x%X(r3)" % (s, opd, c1, a1 & 0xFFFF))
            hook = (s, opd, c1, a1 & 0xFFFF)
            break
    else:
        sys.exit("the driver's getter was not found")
    slots = {}
    for s in range(130):
        code = im.slot(st, s)[1]
        if not im.ok(code):
            break
        slots[s] = im.disps(code)
        if "--slots" in sys.argv:
            print("  slot %3d %08X %s" % (s, code, " ".join("%s+%X" % d for d in slots[s][:12])))
    good = True
    for name, disp in FIELDS:
        hits = [(s, k, d) for s, v in slots.items() for k, d in v
                if d in (disp if isinstance(disp, tuple) else (disp,))]
        print("%-10s %s" % (name, "  ".join("slot %d %s+%X" % h for h in hits) or "NOT FOUND"))
        good &= bool(hits)
    print("all fields found" if good else "SOME FIELDS ARE MISSING")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
