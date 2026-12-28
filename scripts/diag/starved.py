"""starved.py EXE_PART SECONDS [TOP]: which threads of a running program were ready to run but got no CPU.

Looks at the thread states of the process about 60 times a second (nothing is injected, no admin rights) and prints, for
each thread, the share of the time it was ready (waiting for a CPU) and running, the longest wait for a CPU, its base
priority and its name. A freeze while other programs are busy shows here as a thread with a long ready time.
"""
import collections
import ctypes as C
import ctypes.wintypes as W
import struct
import sys
import time

nt, k = C.WinDLL("ntdll"), C.WinDLL("kernel32")
k.OpenThread.restype = W.HANDLE
k.GetThreadDescription.argtypes = [W.HANDLE, C.POINTER(C.c_void_p)]
buf = C.create_string_buffer(8 << 20)


def threads(part):
    n = W.ULONG()
    if nt.NtQuerySystemInformation(5, buf, len(buf), C.byref(n)) & 0xFFFFFFFF:
        return []
    o = 0
    while True:
        nxt, cnt = struct.unpack_from("<II", buf, o)
        ln, _, ptr = struct.unpack_from("<HHxxxxQ", buf, o + 0x38)
        if ptr and part in C.wstring_at(ptr, ln // 2).lower():
            return [struct.unpack_from("<Q", buf, o + 0x100 + i * 0x50 + 48) + struct.unpack_from("<iiIII", buf, o + 0x100 + i * 0x50 + 56)
                    for i in range(cnt)]
        if not nxt:
            return []
        o += nxt


def name(tid):
    h = k.OpenThread(0x0800, False, tid)
    if not h:
        return "?"
    p = C.c_void_p()
    s = C.wstring_at(p.value) if k.GetThreadDescription(h, C.byref(p)) >= 0 and p.value else ""
    k.CloseHandle(W.HANDLE(h))
    return s or "tid %d" % tid


def main():
    part, secs, top = sys.argv[1].lower(), float(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) > 3 else 25
    ready, run, base, since, worst = (collections.defaultdict(float) for _ in range(5))
    names, last, t0 = {}, time.perf_counter(), time.perf_counter()
    while last - t0 < secs:
        time.sleep(0.012)
        now = time.perf_counter()
        for tid, _, bp, sw, state, _ in threads(part):
            base[tid] = bp
            if state in (1, 3, 7):                  # ready, standby, deferred ready
                ready[tid] += now - last
                key = (tid, sw)                     # the same wait goes on while the thread was not switched in
                since.setdefault(key, last)
                if now - since[key] > worst[tid]:
                    worst[tid] = now - since[key]
                    names.setdefault(tid, name(tid))
            elif state == 2:
                run[tid] += now - last
        last = now
    total = last - t0
    print("ready  running  longest wait  base  thread")
    for tid in sorted(ready, key=lambda t: -ready[t])[:top]:
        print("%4.0f%%  %6.0f%%  %9.2f s  %4d  %s" % (100 * ready[tid] / total, 100 * run[tid] / total, worst[tid], base[tid], names.get(tid) or name(tid)))
    print("most of the CPU: " + ", ".join("%s %.0f%%" % (names.get(t) or name(t), 100 * run[t] / total) for t in sorted(run, key=lambda t: -run[t])[:10]))


if __name__ == "__main__":
    main()
