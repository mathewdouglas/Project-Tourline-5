#!/usr/bin/env python3
"""Where do GT5's scene programs keep the shade that is baked into the track (ray tracing, RSX_RT_OWN_LIGHT)?

    rt_ambient_coverage.py <FP_HLSL_DUMP folder>... [--list]

A scene program lights a surface with  texture * (sky cube (unit 11) * shade + sun * shadow map + lamps).  The shade is a number of
the vertex: the first colour's x, or its w where the program also has a second colour (the first one's xyz is a normal then).
rt_split_hlsl() goes by that rule. This follows both through the text of each program (rt_split_coverage.py does the reading) and says
in how many the rule holds: nothing of the sky cube reaches the colour without that number in front of it.
The dumps are game-derived text: keep them out of the repository.
"""
import collections
import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rt_split_coverage as R

# a value is the set of its products: (degree in the shade, degree in the sky cube), each up to 2
R.Z = Z = frozenset({(0, 0)})
R.add = lambda a, b: a | b
R.mul = lambda a, b: frozenset((min(2, x[0] + y[0]), min(2, x[1] + y[1])) for x in a for y in b)
R.bend = lambda a: Z if a == Z else a | frozenset({(0, 1 if any(x[1] for x in a) else 0)})


class P(R.P):
    comp = 0

    def prim(self):
        x = self.pk()
        if x == "saturate":
            self.nx(); return self.args()[0]
        if x == "rsx_gs13":
            self.nx(); self.args(); return [Z] * 4
        if x == "input" and self.t[self.i + 2] == "col0":
            self.i += 3
            return [frozenset({(1, 0)}) if k == P.comp else Z for k in range(4)]
        m = re.fullmatch(r"rsx_tex(\d*)", x)
        if m:
            self.nx(); u = m[1]
            if not u: self.want("["); u = self.nx(); self.want("]")
            self.want("."); self.nx(); self.args()
            return [frozenset({(0, 1)}) if u == "11" and self.cube else Z] * 4
        return super().prim()


R.P = P


def worst(v):
    r = frozenset()
    for x in v: r |= x
    return r


R.worst = worst


def main():
    cnt, names, seen = collections.Counter(), collections.defaultdict(list), set()
    for d in [a for a in sys.argv[1:] if not a.startswith("--")]:
        for f in sorted(glob.glob(os.path.join(d, "hlsl_*.txt")) + glob.glob(os.path.join(d, "*.hlsl"))):
            s = open(f, encoding="latin-1").read()
            s = re.sub(r"/\*.*?\*/", "", s, count=1)
            body = s[max(s.find("main(PSInput"), 0):]
            if not re.search(r"rsx_tex\[?13\]?\.Sample|rsx_gs13\(", body) or hash(s) in seen: continue
            seen.add(hash(s))
            s = re.sub(r"\bmain\(PSInput input\)[^{]*\{", "rsx_mv_inner(PSInput input) {", s).replace("TextureCube rsx_tex11 ", "TextureCube rsx_tex14 rsx_tex11 ")
            cube = "TextureCube rsx_tex14 rsx_tex11 " in s and re.search(r"rsx_tex\[?11\]?\.Sample", body)
            if not cube: s = s.replace("TextureCube rsx_tex14", "TextureCube rsx_texNN")
            P.comp = 3 if "input.col1" in body else 0
            try: out = R.program(s)[0]
            except (R.Unknown, IndexError, KeyError, ValueError, TypeError) as e: k = "not followed: " + str(e)[:40]
            else:
                free = any(x[1] and not x[0] for x in out); held = any(x[1] and x[0] for x in out)
                k = ("sky cube, " + ("rule holds" if held and not free else "has no shade" if "input.col0" not in body else "RULE FAILS" if held or free else "does not reach the colour")
                     if cube else "no sky cube, " + ("shade on something else" if any(x[0] for x in out) else "none"))
                k += ", two colours" if P.comp and "input.col0" in body else ""
            cnt[k] += 1; names[k].append(os.path.basename(f))
    for k, n in cnt.most_common(): print("%5d  %s" % (n, k))
    if "--list" in sys.argv:
        for k in names: print("\n%s\n  %s" % (k, "\n  ".join(names[k][:12])))


if __name__ == "__main__":
    main()
