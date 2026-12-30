"""The change to the game's pit stop script (src/gt5p_script_patch.cpp), offline, on scripts made up here.

Builds small compiled scripts with the instructions the real one has, runs the real code over them, and then plays the
changed function with a little stack machine of its own: the list must come out as [-1] + what the game adds, the file as
large as before, and everything else untouched. A script with a jump behind the change, one that is not understood and one
without the lists must come back as they were.
Usage: python scripts/test/script_patch.py"""
import os, pathlib, shutil, struct, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
MAIN = r'''
#include "gt5p_script_patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>
int main(int n, char** v) {
    gt5p_script_second_map(getenv("TWO") != nullptr);
    for (int i = 1; i < n; i++) {
        FILE* f = fopen(v[i], "rb"); fseek(f, 0, 2); size_t k = ftell(f); rewind(f); std::vector<uint8_t> b(k); fread(b.data(), 1, k, f); fclose(f);
        printf("%d\n", gt5p_script_patch(b.data(), k));
        f = fopen(v[i], "wb"); fwrite(b.data(), 1, k, f); fclose(f);
    }
}
'''
FUNC, INT, JUMP, NIL, STR, POP, ARR, PUSH, BOOL = 10, 12, 13, 22, 29, 54, 50, 51, 65
ATTR_EVAL, VAR_PUSH, VAR_EVAL, ASSIGN_POP, BINARY, CALL, STATE = 37, 36, 38, 57, 5, 6, 55

def num(v):
    if v < 0x80: return bytes([v])
    if v < 0x4000: return bytes([0x80 | v >> 8, v & 255])
    return bytes([0xC0 | v >> 16, v >> 8 & 255, v & 255])

class Names:
    def __init__(s, before): s.t = [f"n{i}" for i in range(before)]
    def __call__(s, n):
        if n not in s.t: s.t.append(n)
        return num(s.t.index(n))

def ins(line, op, rest=b""): return struct.pack("<IB", line, op) + rest
def i32(v): return struct.pack("<i", v)
def names(*n): return i32(len(n)) + b"".join(n)
def body(code): return bytes([0, 12, 0]) + i32(0) * 2 + i32(0) * 4 + i32(len(code)) + b"".join(code)

def script(before, name="get_tire_list", jump=False, odd=False):
    n = Names(before)
    lst = [ins(7, ARR, i32(0)), ins(7, VAR_PUSH, names(n("tlist")) + i32(1)), ins(7, ASSIGN_POP),
           ins(8, VAR_EVAL, names(n("tlist")) + i32(1)), ins(8, VAR_EVAL, names(n("data")) + i32(2)),
           ins(8, ATTR_EVAL, names(n("cp"))), ins(8, ATTR_EVAL, names(n("getHavingTireList"))),
           ins(8, INT, i32(3)), ins(8, CALL, i32(1)), ins(8, BINARY, n("+")), ins(8, STATE, b"\x01")]
    if jump: lst.insert(0, ins(6, JUMP, i32(5)))
    if odd: lst.append(ins(9, 200))
    main = [ins(1, FUNC, n("other") + body([ins(2, INT, i32(5)), ins(2, STATE, b"\x01")])), ins(4, FUNC, n(name) + body(lst)), ins(9, STATE, b"\x01")]
    code = body(main)
    return b"ADCH012\0" + num(len(n.t)) + b"".join(num(len(x)) + x.encode() for x in n.t) + code, n.t

STATIC, METHOD, ATTR_PUSH, LEAVE, JFALSE = 28, 20, 3, 49, 15
def race(before, one=True, places=24):
    """The race display: a list of places for 4:3, and onInitialize with a map for one player or two."""
    n = Names(before)
    ve = lambda *w, slot=1: ins(20, VAR_EVAL, names(*[n(x) for x in w]) + i32(slot))
    at = lambda *w: ins(20, ATTR_EVAL, names(*[n(x) for x in w]))
    leave = ins(0, LEAVE, i32(0) + i32(3))
    call = lambda first, clip, car, who: [*first, at("begin"), ve("ORG"), *clip, *car, ve("OP"), at("race_map_view_mode"), ve("map_scale"), ins(20, INT, i32(who)), ins(20, CALL, i32(6)), ins(20, POP)]
    own = call([ve("MapClip", "CourseMapFace", "MapClip::CourseMapFace")], [ve("MapClip", "MapClip")], [ve("MapClip", "ComCar", "MapClip::ComCar")], 0)
    two = [ve("DivWork"), at("appendChild"), ve("context"), ve("B"), at("doCopy"), ins(20, CALL, i32(0)), ins(20, CALL, i32(2)), ins(20, POP),
           ins(20, BOOL, b"\x01"), ve("DivWork"), ins(20, ATTR_PUSH, names(n("visible"))), ins(20, ASSIGN_POP), *own,
           *call([ve("DivWork"), at("MapClip", "CourseMapFace", "MapClip::CourseMapFace")], [ve("DivWork"), at("MapClip")], [ve("DivWork"), at("MapClip", "ComCar", "MapClip::ComCar")], 1), leave]
    head = [ins(18, POP)] if not one else [ins(18, BOOL, b"\x00")]
    k = 1 + 1 + len(two) + 1
    code = [*head, ins(18, JFALSE, i32(k)), *two, ins(18, JUMP, i32(k + len(own) + 1)), *own, leave, ins(30, INT, i32(77)), ins(30, STATE, b"\x01")]
    table = [ins(3, STATIC, n("sLayoutSD")), ins(3, ARR, i32(places))]
    for i in range(places): table += [ins(4, ARR, i32(2)), ins(4, INT, i32(i)), ins(4, PUSH), ins(4, INT, i32(9)), ins(4, PUSH), ins(4, PUSH)]
    table += [ins(3, VAR_PUSH, names(n("sLayoutSD")) + i32(5)), ins(3, ASSIGN_POP)]
    main = body([*table, ins(9, METHOD, n("onInitialize") + body(code)), ins(9, INT, i32(1)), ins(9, STATE, b"\x01")])
    return b"ADCH012\0" + num(len(n.t)) + b"".join(num(len(x)) + x.encode() for x in n.t) + main, n.t

class Reader:
    def __init__(s, b): s.b, s.p = b, 8
    def u8(s): s.p += 1; return s.b[s.p - 1]
    def i32(s): s.p += 4; return struct.unpack_from("<i", s.b, s.p - 4)[0]
    def num(s):
        c = s.u8()
        if c < 0x80: return c
        if c < 0xC0: return (c & 0x3F) << 8 | s.u8()
        return (c & 0x1F) << 16 | s.u8() << 8 | s.u8()
    def function(s, out, name):
        s.p += 3 + 8 + 16
        code = []
        for _ in range(s.i32()):
            line, op = s.i32(), s.u8()
            if op in (FUNC, METHOD): nm = s.num(); s.function(out, nm); code.append((op, nm))
            elif op in (VAR_PUSH, VAR_EVAL): code.append((op, [s.num() for _ in range(s.i32())], s.i32()))
            elif op == LEAVE: s.i32(); s.i32(); code.append((op,))
            elif op in (ATTR_EVAL, ATTR_PUSH): code.append((op, [s.num() for _ in range(s.i32())]))
            elif op in (STR, BINARY, STATIC): code.append((op, s.num()))
            elif op in (BOOL, STATE): code.append((op, s.u8()))
            elif op in (INT, JUMP, JFALSE, ARR, CALL): code.append((op, s.i32()))
            else: assert op in (NIL, POP, PUSH, ASSIGN_POP), op; code.append((op,))
        out[name] = code

def play(code, t, did=None):
    st, var, pc, steps = [], {}, 0, 0
    while pc < len(code):
        c = code[pc]; pc += 1; steps += 1
        assert steps < 1000
        op = c[0]
        if op == ARR: st.append([])
        elif op == NIL: st.append(None)
        elif op in (INT, BOOL): st.append(c[1])
        elif op == STR: st.append(t[c[1]])
        elif op == POP:
            v = st.pop()
            if did is not None and isinstance(v, list): did.append(v)
        elif op == PUSH: v = st.pop(); st[-1].append(v)
        elif op == JUMP: assert c[1] >= pc; pc = c[1]
        elif op == JFALSE:
            assert c[1] >= pc
            if not st.pop(): pc = c[1]
        elif op in (LEAVE, STATIC, METHOD): pass
        elif op == ATTR_PUSH: st.append(("ref", (st.pop(), t[c[1][0]])))
        elif op == VAR_PUSH: st.append(("ref", t[c[1][0]]))
        elif op == ASSIGN_POP:
            r = st.pop(); var[r[1]] = st.pop()
            if did is not None: did.append((r[1], var[r[1]]))
        elif op == VAR_EVAL: st.append(var.get(t[c[1][0]], t[c[1][0]]))
        elif op == ATTR_EVAL: st.append((st.pop(), t[c[1][0]]))
        elif op == CALL: a = [st.pop() for _ in range(c[1])][::-1]; f = st.pop(); st.append([f[1] if did is None else f, *a])
        elif op == BINARY: b = st.pop(); a = st.pop(); st.append(a + b)
        elif op == STATE: assert len(st) == 1, st; return st[0]

cases = [("%d names" % k, script(k), [-1, "getHavingTireList", 3]) for k in list(range(110, 135)) + [0, 5, 400, 16370, 16384, 20000]]
same = [("another function", script(5, "get_list")), ("a jump behind it", script(5, jump=True)), ("an unknown instruction", script(5, odd=True)), ("no script", (b"x" * 500, []))]
with tempfile.TemporaryDirectory(prefix="pt5-script-") as d:
    d = pathlib.Path(d)
    (d / "main.cpp").write_text(MAIN)
    r = subprocess.run([clang, "/nologo", "/std:c++20", "/EHsc", "/O1", "/W3", "/D_CRT_SECURE_NO_WARNINGS", f"/I{ROOT / 'src'}", "main.cpp", str(ROOT / "src/gt5p_script_patch.cpp"), "/Fe:t.exe"], cwd=d, capture_output=True, text=True)
    assert not r.returncode, r.stdout + r.stderr
    files = [d / f"{i}.adc" for i in range(len(cases) + len(same))]
    every = [c[1] for c in cases] + [c[1] for c in same]
    def run(**env):
        for f, (b, _) in zip(files, every): f.write_bytes(b)
        r = subprocess.run([str(d / "t.exe"), *map(str, files)], capture_output=True, text=True, env={**os.environ, **env})
        assert not r.returncode, r.stderr
        return [int(x) for x in r.stdout.split()]
    got = run()
    for (what, (b, t), want), f, k in zip(cases, files, got):
        a = f.read_bytes(); old, new = {}, {}
        r0, r1 = Reader(b), Reader(a)
        for r, o in ((r0, old), (r1, new)):
            for _ in range(r.num()): k2 = r.num(); r.p += k2
            r.function(o, "main")
        key = t.index("get_tire_list")
        assert k == 1 and len(a) == len(b), (what, k)
        assert r1.p == len(a), (what, "the end is not where it was")
        assert play(old[key], t) == want[1:] and play(new[key], t) == want, (what, play(new[key], t))
        assert {x: old[x] for x in old if x != key} == {x: new[x] for x in new if x != key}, what
    for (what, (b, _)), f, k in zip(same, files[len(cases):], got[len(cases):]):
        assert k == 0 and f.read_bytes() == b, what
    # The second map: one player gets it, everything else plays as before.
    maps = [race(k) for k in (3, 100, 118, 120, 122, 124, 126, 128, 300, 16370, 17000)] + [race(5, places=40), race(200, places=15)]
    small = [race(5, places=2)]
    for f, (b, _) in zip(files, maps + small): f.write_bytes(b)
    def tool(**env):
        r = subprocess.run([str(d / "t.exe"), *map(str, files[:len(maps + small)])], capture_output=True, text=True, env={**os.environ, **env})
        assert not r.returncode, r.stderr
        return [int(x) for x in r.stdout.split()]
    assert not any(tool()) and all(f.read_bytes() == b for f, (b, _) in zip(files, maps + small)), "not asked for"
    got = tool(TWO="1")
    assert got == [1] * len(maps) + [0], got
    assert files[len(maps)].read_bytes() == small[0][0], "no room: left alone"
    for (b, t), f in zip(maps, files):
        a = f.read_bytes(); assert len(a) == len(b)
        o = []
        for x in (b, a):
            r = Reader(x); e = {}
            for _ in range(r.num()): k = r.num(); r.p += k
            r.function(e, "main"); assert r.p == len(x)
            did, top = [], []
            assert play(e[t.index("onInitialize")], t, did) == 77 and play(e["main"], t, top) == 1
            o.append((did, top, e[t.index("onInitialize")]))
        (did0, top0, code0), (did1, top1, code1) = o
        assert len(did0) == 1 and did1[0] == did0[0] and did1[1:] == [
            [("DivWork", "appendChild"), "context", [("MapClip", "doCopy")]], (("DivWork", "visible"), 1),
            [(("DivWork", "MapClip"), "begin"), "ORG", ("DivWork", "MapClip"), ("DivWork", "MapClip"), 3, "map_scale", 0]], did1
        assert top0[-1][0] == "sLayoutSD" and top1[-1] == ("sLayoutSD", []) and len(top1) == 1
        two = [list(c) for c in code0]; two[0] = [BOOL, 1]; new = [list(c) for c in code1]; new[0] = [BOOL, 1]     # two players
        da, db = [], []
        assert play(two, t, da) == 77 and play(new, t, db) == 77 and da == db and len(da) == 4
    assert not any(run(GT5P_PIT_KEEP_TIRES="0")) and all(f.read_bytes() == b for f, (b, _) in zip(files, every))
print(f"script_patch: ok ({len(cases)} scripts changed, {len(same)} left alone)")
