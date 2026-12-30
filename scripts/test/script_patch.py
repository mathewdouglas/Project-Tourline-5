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
#include <vector>
int main(int n, char** v) {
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
            if op == FUNC: nm = s.num(); s.function(out, nm); code.append((op, nm))
            elif op in (VAR_PUSH, VAR_EVAL): code.append((op, [s.num() for _ in range(s.i32())], s.i32()))
            elif op == ATTR_EVAL: code.append((op, [s.num() for _ in range(s.i32())]))
            elif op in (STR, BINARY): code.append((op, s.num()))
            elif op in (BOOL, STATE): code.append((op, s.u8()))
            elif op in (INT, JUMP, ARR, CALL): code.append((op, s.i32()))
            else: assert op in (NIL, POP, PUSH, ASSIGN_POP), op; code.append((op,))
        out[name] = code

def play(code, t):
    st, var, pc, steps = [], {}, 0, 0
    while pc < len(code):
        c = code[pc]; pc += 1; steps += 1
        assert steps < 1000
        op = c[0]
        if op == ARR: st.append([])
        elif op == NIL: st.append(None)
        elif op in (INT, BOOL): st.append(c[1])
        elif op == STR: st.append(t[c[1]])
        elif op == POP: st.pop()
        elif op == PUSH: v = st.pop(); st[-1].append(v)
        elif op == JUMP: assert c[1] >= pc; pc = c[1]
        elif op == VAR_PUSH: st.append(("ref", t[c[1][0]]))
        elif op == ASSIGN_POP: r = st.pop(); var[r[1]] = st.pop()
        elif op == VAR_EVAL: st.append(var.get(t[c[1][0]], t[c[1][0]]))
        elif op == ATTR_EVAL: st.append((st.pop(), t[c[1][0]]))
        elif op == CALL: a = [st.pop() for _ in range(c[1])]; f = st.pop(); st.append([f[1], *a])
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
    assert not any(run(GT5P_PIT_KEEP_TIRES="0")) and all(f.read_bytes() == b for f, (b, _) in zip(files, every))
print(f"script_patch: ok ({len(cases)} scripts changed, {len(same)} left alone)")
