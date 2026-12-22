#!/usr/bin/env python3
"""Which translated pixel programs let the sun shadow and the reflection cube be taken apart (ray tracing Stage 2)?

    FP_HLSL_DUMP=all,<dir> RSX_RT=5   in the game, then
    rt_split_coverage.py <dir> [<dir> ...] [--list]

Follows two lookups through the straight-line text the renderer writes for each program, component by component: the
shadow map (unit 13, rsx_gs13) and the reflection cube (TextureCube in unit 14). For the colour the program returns:

  0  does not depend on the lookup
  1  first degree: colour = a + b * lookup, so two evaluations recover b exactly
  2  anything else (squared, inside pow/max/min/saturate/a comparison, or the lookup steers a choice)

Sun visibility needs no more than 0/1/2 != 0: evaluating at "lit" and "in shadow" is right at both ends whatever lies
between. A traced reflection may have any colour, so its replacement needs 1. Programs without the motion vector
wrapper (RsxMvOut) are not drawn into the scene target while ray tracing is on, and are left out.
The dumps are game-derived text: keep them out of the repository.
"""
import collections
import glob
import os
import re
import sys

TOK = re.compile(r"\s*(\d+\.?\d*(?:[eE][-+]?\d+)?[uf]?|[A-Za-z_]\w*|&&|\|\||[<>=!]=|>>|<<|[-+*/%&|^!?:.,()\[\]<>])")
SAME = {"saturate": 2, "max": 2, "min": 2, "abs": 2, "log2": 2, "exp2": 2, "rsqrt": 2, "sqrt": 2, "floor": 2, "frac": 2,
        "sin": 2, "cos": 2, "pow": 2, "ddx": 1, "ddy": 1, "normalize": 2}
Z = (0, 0)


def add(a, b): return (max(a[0], b[0]), max(a[1], b[1]))
def mul(a, b): return (min(2, a[0] + b[0]), min(2, a[1] + b[1]))
def bend(a): return (2 if a[0] else 0, 2 if a[1] else 0)


def wide(a, b):
    n = max(len(a), len(b))
    return (a * n if len(a) == 1 else a), (b * n if len(b) == 1 else b)


def each(f, a, b):
    if len(a) > 1 and len(b) > 1:
        n = min(len(a), len(b))
        return [f(a[i], b[i]) for i in range(n)]
    a, b = wide(a, b)
    return [f(x, y) for x, y in zip(a, b)]


def worst(v):
    r = Z
    for x in v:
        r = add(r, x)
    return r


class Unknown(Exception):
    pass


class P:
    def __init__(self, s, env, cube):
        self.t, self.i, self.env, self.cube = TOK.findall(s), 0, env, cube

    def pk(self): return self.t[self.i] if self.i < len(self.t) else ""
    def nx(self): self.i += 1; return self.t[self.i - 1]

    def want(self, x):
        if self.pk() != x:
            raise Unknown("wanted %s, got %s" % (x, self.pk()))
        self.i += 1

    def expr(self):
        c = self.binary(0)
        if self.pk() == "?":
            self.nx(); a = self.expr(); self.want(":"); b = self.expr()
            r = each(add, a, b)
            k = bend(worst(c))
            return [add(x, k) for x in r]
        return c

    LEV = [("||",), ("&&",), ("|",), ("^",), ("&",), ("==", "!="), ("<", ">", "<=", ">="), ("<<", ">>"), ("+", "-"), ("*", "/", "%")]

    def binary(self, l):
        if l == len(self.LEV):
            return self.unary()
        a = self.binary(l + 1)
        while self.pk() in self.LEV[l]:
            o = self.nx(); b = self.binary(l + 1)
            if o in "+-": a = each(add, a, b)
            elif o == "*": a = each(mul, a, b)
            elif o == "/": a = each(lambda x, y: add(x, bend(y)), a, b)
            else: a = [bend(x) for x in each(add, a, b)]
        return a

    def unary(self):
        if self.pk() in ("-", "!", "+"):
            o = self.nx(); v = self.unary()
            return [bend(x) for x in v] if o == "!" else v
        if self.pk() == "(" and self.i + 2 < len(self.t) and self.t[self.i + 2] == ")" and re.fullmatch(r"(float|int|uint|bool)[234]?", self.t[self.i + 1]):
            n = self.t[self.i + 1]; self.i += 3; v = self.unary()
            k = int(n[-1]) if n[-1] in "234" else 1
            return v * k if len(v) == 1 else v[:k]
        return self.post(self.prim())

    def args(self):
        self.want("("); a = []
        while self.pk() != ")":
            a.append(self.expr())
            if self.pk() == ",": self.nx()
        self.nx()
        return a

    def prim(self):
        x = self.nx()
        if x == "(":
            v = self.expr(); self.want(")"); return v
        if x[0].isdigit():
            return [Z]
        if self.pk() == "(":
            a = self.args()
            if re.fullmatch(r"(float|int|uint|bool)[234]", x):
                return [c for v in a for c in v]
            if x == "dot":
                m = each(mul, a[0], a[1]); return [worst(m)]
            if x == "lerp":
                k = each(mul, each(add, a[0], a[1]), a[2]); return each(add, a[0], k)
            if x == "cross": return [worst(each(mul, a[0], a[1]))] * 3
            if x == "rsx_gs13": return [(1, worst(a[0] + a[1])[1] and 2)] * 4
            if re.fullmatch(r"rsx_(sd|gb|expand_tex|mip)\w*", x):    # what is done to a sample before the program sees it
                return a[0] if len(a[0]) == 4 else a[0] * 4
            if x in ("rsx_window_pos",): return [Z] * 4
            if x in ("any", "all", "length"): return [bend(worst(a[0]))]
            k = SAME.get(x)
            if k == 1: return a[0]
            v = a[0]
            for b in a[1:]: v = each(add, v, b)
            v = [bend(c) for c in v]
            if k == 2 or re.match(r"rsx_", x): return v if k else [worst(v)] * 4
            raise Unknown("call " + x)
        if x in ("r", "h") and self.pk() == "[":
            self.nx(); n = self.nx(); self.want("]"); return self.env[x + n]
        if x in self.env: return self.env[x]
        if x in ("cc0", "cc1"): return self.env.setdefault(x, [Z] * 4)
        if x == "input":
            self.want("."); self.nx(); return [Z] * 4
        if x == "rsx_tex" and self.pk() == "[":
            self.nx(); x += self.nx(); self.want("]")
        m = re.fullmatch(r"rsx_tex(\d+)", x)
        if m:
            self.want("."); self.nx()
            c = worst([q for v in self.args() for q in v])     # a lookup steered by one of the two
            return [add(bend(c), (0, 1) if m[1] == "14" and self.cube else Z)] * 4
        while self.pk() == "[":                                # constants and tables
            self.nx(); self.expr(); self.want("]")
        return [Z] * 4

    def post(self, v):
        while self.pk() == ".":
            self.nx(); s = self.nx()
            ix = ["xyzwrgba".index(c) % 4 for c in s]
            v = [v[0] if len(v) == 1 else v[k] for k in ix]
        return v


def close(t, i):
    """The bracket that closes the one at i."""
    o = t[i]; c = {"(": ")", "{": "}"}[o]; n = 0
    for k in range(i, len(t)):
        n += (t[k] == o) - (t[k] == c)
        if not n: return k
    raise Unknown("brackets")


def program(s):
    """(shadow, cube) degree of the returned colour, or a reason it could not be followed"""
    b = s[s.index("rsx_mv_inner(PSInput input) {"):]
    b = b[:b.index("\n}")]
    env = collections.defaultdict(lambda: [Z] * 4)
    cube = bool(re.search(r"TextureCube\s+rsx_tex14\b", s))
    st = re.sub(r"\[unroll\][^\n]*|\bfloat4 [rh]\[\d+\][^\n]*|float4 cc0[^\n]*|/\*.*?\*/", "", b[b.index("\n"):])
    res = {"out": None, "kill": Z}

    def one(x, may):
        """may: None, or what steers the branch this statement is in (its value then only adds to the old one)"""
        x = x.strip()
        if not x or x.startswith(("PSOutput", "return _out", "break")): return
        m = re.match(r"(?:float4 )?(_\w+|(?:r|h)\[\d+\]|cc\d)(?:\.([xyzw]+))? = (.*)$", x, re.S)
        if m:
            v = P(m[3], env, cube).expr()
            k = m[1].replace("[", "").replace("]", "")
            old = list(env[k]) if k in env else [Z] * 4
            for i, c in enumerate(m[2] or "xyzw"):
                n = v[0] if len(v) == 1 else v[i]
                q = "xyzw".index(c)
                old[q] = n if may is None or k[0] == "_" else add(add(old[q], n), may)
            env[k] = old
            if k in ("_o0", "_o") and res["out"] is None: res["out"] = old      # before the output is encoded, or a NaN is made 0
        elif x.startswith("rsx_atest("): res["kill"] = add(res["kill"], worst(P(x[9:], env, cube).expr()))
        elif re.match(r"_out\.t\d|_o\.rgb = rsx_l2s", x) or "discard" in x or x.startswith("clip"): pass
        elif x.startswith("return "):
            if res["out"] is None: res["out"] = P(x[7:], env, cube).expr()
        else: raise Unknown(x[:60])

    def block(t, may):
        i = 0
        while i < len(t):
            m = re.match(r"\s+", t[i:])
            if m: i += m.end(); continue
            if t[i] == "{":
                e = close(t, i); block(t[i + 1:e], may); i = e + 1; continue
            m = re.match(r"(?:\[\w+\]\s*)?(if|for|while|else)\b\s*", t[i:])
            if m:
                i += m.end(); c = ""
                if t[i] == "(": e = close(t, i); c = t[i:e + 1]; i = e + 1
                k = worst(P(c, env, cube).expr()) if m[1] == "if" and c else Z
                k = bend(add(k, may or Z))
                while t[i].isspace(): i += 1
                if t[i] == "{": e = close(t, i); body = t[i + 1:e]
                elif re.match(r"(?:\[\w+\]\s*)?(if|for|while)\b", t[i:]):     # the branch holds another one: both steer it
                    may2, may = may, k; e = i; i -= 0
                    q = t.index("{", i); f = close(t, q); block(t[i:f + 1], k); may = may2; i = f + 1; continue
                else: e = t.index(";", i); body = t[i:e + 1]
                for _ in range(3 if m[1] != "if" and m[1] != "else" else 1): block(body, k)
                i = e + 1; continue
            e = t.index(";", i) if ";" in t[i:] else len(t)
            one(t[i:e], may); i = e + 1

    block(st, None)
    out, kill = res["out"], res["kill"]
    if out is None: raise Unknown("no colour")
    return worst(out[:3]), kill, cube, "rsx_gs13(" in b


def main():
    dirs = [a for a in sys.argv[1:] if not a.startswith("--")]
    seen, cnt, why, wrapped, texts = set(), collections.Counter(), collections.Counter(), 0, 0
    names = collections.defaultdict(set)
    for d in dirs:
        for f in sorted(glob.glob(os.path.join(d, "hlsl_*.txt"))):
            s = open(f, encoding="latin-1").read(); texts += 1
            if "RsxMvOut" not in s: continue
            key = hash(s)
            if key in seen: continue
            seen.add(key); wrapped += 1
            try:
                (sh, cu), kill, cube, shadow = program(s)
            except (Unknown, IndexError, KeyError, ValueError) as e:
                if "--trace" in sys.argv: raise
                cnt["not followed"] += 1; why[str(e)[:70]] += 1; names["not followed"].add(os.path.basename(f)); continue
            k = "shadow %s, cube %s" % ("-" if not shadow else sh, "-" if not cube else cu)
            cnt[k] += 1; names[k].add(os.path.basename(f))
            if kill != Z: cnt["(alpha test depends on a lookup)"] += 1
    print("%d texts, %d different scene programs" % (texts, wrapped))
    for k, n in cnt.most_common(): print("%5d  %s" % (n, k))
    for k, n in why.most_common(12): print("   why: %4d  %s" % (n, k))
    if "--list" in sys.argv:
        for k in names: print("\n%s\n  %s" % (k, "\n  ".join(sorted(names[k])[:12])))


if __name__ == "__main__":
    main()
