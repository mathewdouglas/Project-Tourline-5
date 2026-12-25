"""What a running game holds of the PC's memory: asked for (committed) and in use (resident), the game's own 4 GB by
area and the rest by allocation.

    python scripts/diag/memmap.py PID_OR_EXE_NAME [--top 25]

Reads the address space from outside; it stops nothing and changes nothing.
"""
import argparse, collections, ctypes as C, subprocess
from ctypes import wintypes as W

class MBI(C.Structure):
    _fields_ = [("Base", C.c_uint64), ("Alloc", C.c_uint64), ("AProt", W.DWORD), ("Part", W.WORD), ("Size", C.c_uint64),
                ("State", W.DWORD), ("Prot", W.DWORD), ("Type", W.DWORD)]
class WS(C.Structure): _fields_ = [("va", C.c_uint64), ("attr", C.c_uint64)]
k = C.WinDLL("kernel32", use_last_error=True)
k.OpenProcess.restype = W.HANDLE
k.VirtualQueryEx.argtypes = [W.HANDLE, C.c_uint64, C.POINTER(MBI), C.c_size_t]; k.VirtualQueryEx.restype = C.c_size_t
k.K32QueryWorkingSetEx.argtypes = [W.HANDLE, C.c_void_p, W.DWORD]
k.K32GetMappedFileNameW.argtypes = [W.HANDLE, C.c_uint64, C.c_wchar_p, W.DWORD]
N = 65536
buf = (WS * N)()

def resident(h, lo, hi):
    n = 0
    for a in range(lo, hi, N * 4096):
        m = min(N, (hi - a) >> 12)
        for i in range(m): buf[i].va = a + (i << 12)
        if k.K32QueryWorkingSetEx(h, buf, m * 16): n += sum(1 for i in range(m) if buf[i].attr & 1)
    return n << 12

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("who"); ap.add_argument("--top", type=int, default=25); a = ap.parse_args()
    pid = int(a.who) if a.who.isdigit() else int(subprocess.run(["tasklist", "/fi", f"imagename eq {a.who}", "/nh", "/fo", "csv"],
        capture_output=True, text=True).stdout.strip().split('","')[1])
    h = k.OpenProcess(0x0410, False, pid)
    if not h: raise SystemExit(f"cannot open process {pid}: {C.get_last_error()}")
    m, at, regs = MBI(), 0, []
    while k.VirtualQueryEx(h, at, C.byref(m), C.sizeof(m)):
        regs.append((m.Base, m.Alloc, m.Size, m.State, m.Type)); at = m.Base + m.Size
    span = collections.Counter()
    for b, al, sz, st, ty in regs:
        if st != 0x10000: span[al] += sz
    guest = max((al for al in span if span[al] >= 1 << 32 and al % (1 << 32) == 0), key=lambda al: sum(r[2] for r in regs if r[1] == al and r[3] == 0x1000), default=None)
    mb = lambda x: f"{x / 1048576:8.0f}"
    tot = collections.defaultdict(lambda: [0, 0]); allocs = collections.defaultdict(lambda: [0, 0, 0]); areas = collections.defaultdict(lambda: [0, 0])
    for b, al, sz, st, ty in regs:
        if st != 0x1000: continue
        r = resident(h, b, b + sz)
        kind = "the game's own memory" if al == guest else {0x20000: "private", 0x40000: "mapped", 0x1000000: "image"}[ty]
        tot[kind][0] += sz; tot[kind][1] += r
        if al == guest:
            for p in range(b, b + sz, 1 << 16):
                areas[(p - guest) >> 28][0] += min(1 << 16, b + sz - p)
            areas[(b - guest) >> 28][1] += r
        else: x = allocs[al]; x[0] += sz; x[1] += r; x[2] = ty
    print("MB asked for / in use"); [print(mb(v[0]), mb(v[1]), n) for n, v in sorted(tot.items(), key=lambda q: -q[1][0])]
    print("the game's 256 MB areas"); [print(mb(v[0]), mb(v[1]), f"0x{n:X}0000000") for n, v in sorted(areas.items())]
    print("the largest others"); name = C.create_unicode_buffer(600)
    for al, v in sorted(allocs.items(), key=lambda q: -q[1][0])[:a.top]:
        n = name.value if v[2] != 0x20000 and k.K32GetMappedFileNameW(h, al, name, 600) else ""
        print(mb(v[0]), mb(v[1]), {0x20000: "private", 0x40000: "mapped", 0x1000000: "image"}[v[2]], f"0x{al:X}", n)
    small = collections.Counter(); 
    for al, v in allocs.items():
        if v[2] == 0x20000: small["<1" if v[0] < 1 << 20 else "1-4" if v[0] <= 4 << 20 else "4-16" if v[0] <= 16 << 20 else "16-64" if v[0] <= 64 << 20 else ">64"] += v[0]
    print("private allocations by size (MB each):", ", ".join(f"{n}: {c >> 20} MB" for n, c in small.items()))
main()
