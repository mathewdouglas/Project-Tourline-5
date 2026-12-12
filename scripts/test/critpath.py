"""Synthetic check of scripts/diag/critpath.py: a hand-built GT5P_FRAMEREC record with known spans.

    python scripts/test/critpath.py

Two identical 20 ms walker cycles (qpc at 1 MHz, so 1 tick = 1 us), each:
  0.0-1.0   start wait: delivery 'U' at 0.3 inside gFKsE's syscall 107 (0.1-0.5: its wake), then gFKsE running
  3.0-5.0   SPU-ring wait: park, covered by a W4 PUT at 4.9 from a lane run that started at 4.0;
            W4's pass was dispatched at 3.8 after a ready write at 3.5 from a W5 lane run started at 2.0
  8.0-9.0   main-ring wait: gFKsE running
  12.0-12.5 submit wait for the replay, 12.5-12.7 GPU fence
  the rest  walker busy (20 - 1 - 2 - 1 - 0.7 = 15.3 ms)
With CPU cycles (1 GHz TSC): the walker uses 12.3 ms of CPU outside its waits, and the W4 lane is on CPU for
half its run. Expected per-frame attribution is checked to 1 us.
"""
import json, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "..", "diag", "critpath.py")

def build(path):
    ev = []          # (qpc, tid, kind, a, b, c, cyc)
    cyc = {"100": 0, "200": 0, "300": 0, "400": 0}
    def e(t, tid, k, a=0, b=0, c=0, cpu=None):
        if cpu is not None: cyc[tid] = cpu
        ev.append((int(t * 1000), tid, k, a, b, c, int(cyc[tid] * 1e6)))  # cpu in ms -> cycles at 1 GHz
    for f in range(2):
        o = 20.0 * f
        wc = 12.3 * f          # walker CPU at the cycle start (ms)
        # walker (tid 100)
        e(o + 0.0, "100", "u", 0, 0x100, 0, cpu=wc)
        e(o + 0.0, "100", "i", 0x100, 0, 1)
        e(o + 1.0, "100", "I", 0x100, 0, 0, cpu=wc)            # waits use no CPU
        e(o + 2.9, "100", "k", 0x2000000, 0x30000000, (10 + f) << 2 | 1, cpu=wc + 1.9 * 12.3 / 15.3)
        e(o + 3.0, "100", "i", 0x2000000, 0, 1, cpu=wc + 2.0 * 12.3 / 15.3)
        e(o + 5.0, "100", "I", 0x2000000, 0, 0)
        e(o + 8.0, "100", "i", 0x200, 0, 1, cpu=wc + 5.0 * 12.3 / 15.3)
        e(o + 9.0, "100", "I", 0x200, 0, 0)
        e(o + 12.0, "100", "S", 0, 0, 0, cpu=wc + 8.0 * 12.3 / 15.3)
        e(o + 12.5, "100", "S", 1, 0, 0)
        e(o + 12.7, "100", "S", 2, 0, 0)
        e(o + 12.7, "100", "S", 3, 0, 0)
        # gFKsE (tid 200): a blocking syscall 107 over 0.1-0.5 (recorded at its end with its length in us)
        e(o + 0.5, "200", "Y", 107, 0, 400, cpu=3.0 * f)
        e(o + 0.3, "300", "U", 0, 0, 0)                        # delivery, on another PPU thread
        e(o + 19.0, "200", "Y", 47, 0, 25, cpu=3.0 * f + 2.0)
        # W5 lane (tid 400 for f even ... use one lane thread each): run 2.0-3.6, ready write for W4 at 3.5
        lt = "400"
        e(o + 2.0, lt, "l", 5 << 8 | 0, 50 + f, 0, cpu=4.0 * f)
        e(o + 3.5, lt, "r", 4, 0 << 8 | 1, 0)
        e(o + 3.6, lt, "L", 5 << 8 | 0, 50 + f, 0, cpu=4.0 * f + 1.6)
        e(o + 3.8, "300", "D", 4, 70 + f, 1)
        # W4 lane on tid 400 too (after its W5 run): 4.0-5.2, PUT covering park 10+f at 4.9; on CPU half the time
        e(o + 4.0, lt, "l", 4 << 8 | 0, 70 + f, 0, cpu=4.0 * f + 1.6)
        e(o + 4.9, lt, "w", 0x30000000, 4, 10 + f, cpu=4.0 * f + 1.6 + 0.45)
        e(o + 4.9, lt, "x", 7, 0x4170, 0x4128)
        e(o + 5.2, lt, "L", 4 << 8 | 0, 70 + f, 0, cpu=4.0 * f + 1.6 + 0.6)
    e(40.0, "100", "u", 0, 0x100, 0, cpu=24.6)
    e(40.0, "100", "i", 0x100, 0, 1)
    e(41.0, "100", "I", 0x100, 0, 0)
    seq = {}
    with open(path, "w") as f:
        f.write("#framerec 2\n#qpc_hz 1000000\n#armed 0 41000\n#tsc_hz 1000000000\n")
        for tid, nm in (("100", "present"), ("200", "gFKsE"), ("300", "spurs-kernel"), ("400", "spurs-lane")):
            f.write(f"#thread {tid} {nm} 0 0\n")
        for q, tid, k, a, b, c, cy in sorted(ev, key=lambda x: (x[0], x[1])):
            s = seq.get(tid, 0); seq[tid] = s + 1
            f.write(f"{q},{tid},{s},{k},{a},{b},{c},{cy}\n")

def main():
    d = tempfile.mkdtemp(prefix="critpath-")
    rec, js = os.path.join(d, "rec.csv"), os.path.join(d, "out.json")
    try:
        build(rec)
        r = subprocess.run([sys.executable, TOOL, rec, "--json", js], capture_output=True, text=True)
        if r.returncode: print(r.stdout, r.stderr); sys.exit("FAIL: analyzer exited %d" % r.returncode)
        out = json.load(open(js))
        P = out["path_ms"]
        want = {
            "walker busy (own work)": 15.3,
            "walker waits: new commands > user command delivery": 0.3,
            "walker waits: new commands > gFKsE wake": 0.2,   # its call spanning the delivery ends at 0.5
            "walker waits: new commands > gFKsE running": 0.5,
            "walker waits: SPU ring > PUT by w4 img7 > lane running": 1.0,
            "walker waits: SPU ring > PUT by w4 img7 > lane start after dispatch": 0.2,
            "walker waits: SPU ring > PUT by w4 img7 > release -> dispatch": 0.3,
            "walker waits: SPU ring > PUT by w4 img7 > released by w5 > lane running": 0.5,
            "walker waits: main ring > gFKsE running": 1.0,
            "walker waits: replay thread": 0.5,
            "walker waits: GPU fence": 0.2,
        }
        bad = 0
        for k, v in want.items():
            got = P.get(k, 0.0)
            if abs(got - v) > 0.001: print(f"FAIL {k}: {got:.4f} != {v}"); bad += 1
        extra = {k: v for k, v in P.items() if k not in want and v > 0.0005}
        if extra: print("FAIL unexpected paths:", extra); bad += 1
        if abs(sum(P.values()) - 20.0) > 0.001: print(f"FAIL sum {sum(P.values()):.4f} != 20"); bad += 1
        if out["frames"] != 2: print("FAIL frames", out["frames"]); bad += 1
        cpu = out["resource_cpu_ms"]
        if abs(cpu.get("walker busy (own work)", 0) - 12.3) > 0.01:
            print("FAIL walker busy CPU", cpu.get("walker busy (own work)")); bad += 1
        if abs(cpu.get("SPU w4 lane running", 0) - 0.5) > 0.01:
            print("FAIL w4 lane CPU", cpu.get("SPU w4 lane running")); bad += 1
        print("critpath synthetic: " + ("PASS" if not bad else f"{bad} FAILED"))
        sys.exit(1 if bad else 0)
    finally:
        for f in (rec, js):
            if os.path.exists(f): os.remove(f)
        os.rmdir(d)

if __name__ == "__main__":
    main()
