#!/usr/bin/env python3
"""Private race-clock recorder: where vblank ticks and lv2 timers go, beside the race clock.

build OUT [--base BUILD]  compile checked private copies of cellGcmSys.c and sys_timer.c, the current
                          cellSpurs.c and main.cpp, and scripts/diag/clock_rec_probe.cpp; relink into OUT.
windows CSV FRAMES.csv     clock, CPU and frame pacing over the same endpoints (onset-10, 10-20, 20-30 s)
read CSV                  (GT5P_CLOCKREC_FULL=1 runs) summarise one window (GT5P_CLOCKREC=<csv> arms it at RaceStart+1.5 s for 45 s).

Normal sources, runtime and build directories are only read.
"""
import collections
import csv
import hashlib
import json
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = ROOT / "scratch/runtime"
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"
LLD = r"C:\Program Files\LLVM\bin\lld-link.exe"


def replace(s, old, new):
    assert s.count(old) == 1, (old[:90], s.count(old))
    return s.replace(old, new)


DECL = """extern volatile LONG clockrec_on;
void clockrec_tick(unsigned,int);
void clockrec_deliver(unsigned,long,long long,long long,long long);
void clockrec_refused(void);
long long clockrec_now(void);
"""


def gcm(s):
    s = replace(s, "static volatile LONG s_gcm_pending = 0;", DECL + "static volatile LONG s_gcm_pending = 0;")
    s = replace(s, "void cellGcmTickVBlank(void) { s_vblank_count++; PS3_FREC('V', s_vblank_count, 1, 0); GCM_PENDING_SET(1); }",
                "void cellGcmTickVBlank(void) { s_vblank_count++; PS3_FREC('V', s_vblank_count, 1, 0); "
                "clockrec_tick(s_vblank_count, (GCM_PENDING_SET(1) & 1) != 0); }")
    s = replace(s, "    if (!GCM_PUMP_TRY_ENTER()) return;\n    long p = (long)GCM_PENDING_TAKE();",
                "    if (!GCM_PUMP_TRY_ENTER()) { clockrec_refused(); return; }\n    long p = (long)GCM_PENDING_TAKE();\n"
                "    const long long cr0 = clockrec_now(); const unsigned crv = s_vblank_count; long long cr1 = cr0;")
    s = replace(s, "    /* The second vertical-sync handler: a second clock", "    cr1 = clockrec_now();\n    /* The second vertical-sync handler: a second clock")
    s = replace(s, "    if (p & 2) {\n        s_flip_status = CELL_GCM_FLIP_STATUS_DONE;\n        if (s_flip_handler_opd && g_ps3_guest_caller) {",
                "    if ((p & 1) && clockrec_on) clockrec_deliver(crv, p, cr0, cr1, clockrec_now());\n"
                "    if (p & 2) {\n        s_flip_status = CELL_GCM_FLIP_STATUS_DONE;\n        if (s_flip_handler_opd && g_ps3_guest_caller) {")
    return s


def timer(s):
    old = """    sys_event_queue_push_by_id((uint32_t)t->event_queue_id, t->source,
                               t->data1, t->data2, expired_at);"""
    s = replace(s, old, "    int rc = (int)sys_event_queue_push_by_id((uint32_t)t->event_queue_id, t->source, t->data1, t->data2, expired_at);\n"
                        "    clockrec_timer((unsigned)(t - g_sys_timers), (unsigned)t->event_queue_id, expired_at, ps3_system_time_us(), rc);")
    return replace(s, "static void timer_send_event(sys_timer_info* t, uint64_t expired_at)\n{",
                   "void clockrec_timer(unsigned,unsigned,uint64_t,uint64_t,int);\nstatic void timer_send_event(sys_timer_info* t, uint64_t expired_at)\n{")


def spin(s):
    s = replace(s, "    if (i < 64) { SwitchToThread();", "    if (i < 64) { clockrec_spin[GetCurrentThreadId() & 4095] = 1; SwitchToThread(); clockrec_spin[GetCurrentThreadId() & 4095] = 0;")
    s = replace(s, "    WaitForSingleObject(timer, INFINITE);\n    if (t0) ps3_tl_rec('Q'", "    clockrec_spin[GetCurrentThreadId() & 4095] = 1; WaitForSingleObject(timer, INFINITE); clockrec_spin[GetCurrentThreadId() & 4095] = 0;\n    if (t0) ps3_tl_rec('Q'")
    return replace(s, "static int spin_prof_on(void)", 'extern "C" volatile LONG clockrec_spin[4096];\nstatic int spin_prof_on(void)')


def build(out, base):
    assert out.resolve() not in (base.resolve(), ROOT / "build") and not (out / "gt5.exe").exists()
    assert "GT5P_TARGET:STRING=BCUS98114-v104" in (base / "CMakeCache.txt").read_text()
    out.mkdir(parents=True, exist_ok=True)
    cmds = subprocess.check_output([shutil.which("ninja"), "-t", "commands", "gt5.exe"], cwd=base, text=True).splitlines()

    def same(s):
        return s
    jobs = [(r"libs\spurs\cellSpurs.c", RT / "libs/spurs/cellSpurs.c", same, False),
            (r"libs\video\cellGcmSys.c", RT / "libs/video/cellGcmSys.c", gcm, False),
            (r"runtime\syscalls\sys_timer.c", RT / "runtime/syscalls/sys_timer.c", timer, False),
            (r"src\gt5p_spin.cpp", ROOT / "src/gt5p_spin.cpp", spin, True),
            (r"src\main.cpp", ROOT / "src/main.cpp", same, True)]
    extra, swaps, ev = [], {}, {}
    for suffix, source, patch, swap in jobs:
        text = patch(source.read_text(encoding="utf-8"))
        text = re.sub(r'#include "([^"]+)"', lambda m: '#include "' + (source.parent / m[1]).resolve().as_posix() + '"'
                      if (source.parent / m[1]).exists() else m[0], text)
        target, obj = out / source.name, out / (source.stem + ".obj")
        target.write_text(text, encoding="utf-8")
        line = re.sub(r"-clang:-M[DTF]\S*", "", next(c for c in cmds if c.rstrip().endswith(suffix)))
        old = re.search(r"/Fo(\S+)", line)[1]
        line = line[:line.index(" -c -- ")].replace("/Fo" + old, "/Fo" + str(obj))
        if suffix.endswith("main.cpp"):
            line += r' -DGT5P_TARGET_KEY=\"BCUS98114-v104\"'
        with (out / (source.stem + ".log")).open("w") as log:
            subprocess.run(line + f' -c -- "{target}"', cwd=base, check=True, stdout=log, stderr=subprocess.STDOUT)
        if swap:
            swaps[old] = str(obj)
        else:
            extra.append(str(obj))
        ev[str(source.relative_to(ROOT))] = hashlib.sha256(source.read_bytes()).hexdigest()
    probe = ROOT / "scripts/diag/clock_rec_probe.cpp"
    subprocess.run(f'"{CLANG}" /nologo /O2 /DNDEBUG /MD /EHsc /std:c++17 /W3 /I"{RT / "runtime/syscalls"}" /I"{RT / "runtime/ppu"}" /I"{RT / "include"}" /I"{RT}" /c "{probe}" /Fo"{out / "probe.obj"}"', check=True)
    extra.append(str(out / "probe.obj"))
    lines = (base / "build.ninja").read_text().splitlines()
    i = next(k for k, l in enumerate(lines) if l.startswith("build gt5.exe: "))
    inputs = lines[i].split(": ", 1)[1].split("|")[0].split()[1:]
    libs = next(l for l in lines[i:] if l.strip().startswith("LINK_LIBRARIES")).split("=", 1)[1].split()
    assert sum(x in swaps for x in inputs) == 2
    (out / "link.rsp").write_text("\n".join([swaps.get(x, x) for x in inputs] + extra + libs))
    sys.path.insert(0, str(ROOT / "scripts/test"))
    import native_w6
    (out / "link.cmd").write_text(f'@echo off\ncall "{native_w6.find_vs_vcvars()}" >nul\n"{LLD}" /nologo @"{out / "link.rsp"}" '
                                  f'/out:"{out / "gt5.exe"}" /MAP:"{out / "gt5.map"}" /machine:x64 /INCREMENTAL:NO /subsystem:console /call-graph-profile-sort:no\n')
    subprocess.run(["cmd", "/c", str(out / "link.cmd")], cwd=base, check=True)
    for f in base.glob("*.dll"):
        shutil.copy2(f, out)
    for f in (probe, RT / "libs/spurs/spurs_w6_reentry.h"):
        ev[str(f.relative_to(ROOT))] = hashlib.sha256(f.read_bytes()).hexdigest()
    ev["exe_sha256"] = hashlib.sha256((out / "gt5.exe").read_bytes()).hexdigest()
    (out / "provenance.json").write_text(json.dumps(ev, indent=2))
    print(json.dumps(ev, indent=2))


def read(path):
    text = path.read_text(encoding="utf-8", errors="replace").splitlines()
    i = next(k for k, l in enumerate(text) if l.startswith("k,tid"))
    meta = [l for l in text[:i] if l.startswith("# qpc")][0]
    f = int(meta.split()[2])
    rows = [dict(k=r["k"], tid=int(r["tid"]), q=int(r["q"]), **{n: int(r[n]) for n in "abcde"}) for r in csv.DictReader(text[i:]) if r["k"] in "TDR"]
    rows.sort(key=lambda r: r["q"])
    T = [r for r in rows if r["k"] == "T"]
    D = [r for r in rows if r["k"] == "D"]
    print(meta[2:])
    cpu = {}
    for l in text[:i]:
        m = re.match(r"# thread (start|end) (\d+) aff (\w+) base (-?\d+) prio (-?\d+) cpu_us (\d+) cycles (\d+) ?(.*)", l)
        if m:
            cpu.setdefault(int(m[2]), {})[m[1]] = (int(m[6]), m[3], int(m[4]), int(m[5]), m[8])
    names = {t: v["end"][4] for t, v in cpu.items() if "end" in v}
    # the race clock (ms): its first change is simulation onset
    on = next((k for k in range(1, len(T)) if T[k]["c"] != T[k - 1]["c"] and 0 < T[k]["c"] < 60000), None)
    if on is None:
        print("race clock did not move in the window")
        return
    t0 = T[on]["q"]

    def s(q):
        return (q - t0) / f
    print(f"window {(T[-1]['q'] - T[0]['q']) / f:.2f} s; clock starts {(t0 - T[0]['q']) / f:.2f} s in; ticks {len(T)}, "
          f"raised while one was still pending {sum(r['b'] for r in T)}, delivered {len(D)}")
    print("interval s: wall, clock, ratio | ticks raised, merged, delivered | race ticks | delivery ms mean p99 max | handlers ms mean max")
    for lo, hi in ((0, 5), (5, 10), (10, 15), (15, 20), (20, 25), (25, 30), (0, 10), (10, 30)):
        w = [r for r in T if lo <= s(r["q"]) < hi]
        if len(w) < 10:
            continue
        d = [r for r in D if lo <= s(r["c"]) < hi]
        wall, clk, tk = (w[-1]["q"] - w[0]["q"]) / f, (w[-1]["c"] - w[0]["c"]) / 1000, w[-1]["d"] - w[0]["d"]
        raised = {r["a"]: r["q"] for r in w}
        lat = sorted((r["c"] - raised[r["a"]]) * 1000 / f for r in d if r["a"] in raised)
        han = [(r["e"] - r["c"]) * 1000 / f for r in d]
        print(f"{lo:>3}-{hi:<3} {wall:6.2f} {clk:6.2f} {clk / wall:.3f} | {len(w):4d} {sum(r['b'] for r in w):3d} {len(d):4d} | {tk:4d} | "
              + (f"{sum(lat) / len(lat):.2f} {lat[int(.99 * (len(lat) - 1))]:.2f} {lat[-1]:.2f}" if lat else "-")
              + (f" | {sum(han) / len(han):.2f} {max(han):.2f}" if han else ""))
    print("deliveries by thread:", [(names.get(t) or t, n) for t, n in collections.Counter(r["tid"] for r in D if s(r["c"]) >= 0).most_common(8)])
    by = collections.defaultdict(list)
    for r in rows:
        if r["k"] == "R" and s(r["q"]) >= 0:
            by[(r["a"], r["b"])].append(r)
    for k, v in sorted(by.items(), key=lambda kv: -len(kv[1]))[:6]:
        late = sorted((r["d"] - r["c"]) / 1000 for r in v if r["c"])
        print(f"timer {k[0]} queue {k[1]}: {len(v)} fired, push results not 0: {sum(r['e'] != 0 for r in v)}, late ms "
              + (f"median {late[len(late) // 2]:.3f} p99 {late[int(.99 * (len(late) - 1))]:.3f} max {late[-1]:.3f}" if late else "-"))
    wall = (T[-1]["q"] - T[0]["q"]) / f
    both = {k: v for k, v in cpu.items() if len(v) == 2}
    print("thread, % of a core, affinity, base priority")
    for c, k, e in sorted(((v["end"][0] - v["start"][0], k, v["end"]) for k, v in both.items()), reverse=True)[:26]:
        print(f"  {str(e[4] or k):26.26s} {c / wall / 1e4:5.1f} {e[1]:>4s} {e[2]:3d}")
    print(f"process {sum(v['end'][0] - v['start'][0] for v in both.values()) / wall / 1e6:.2f} cores over the window (threads alive at both ends)")


def windows(path, frames):
    """Aligned: CPU, clock and frames all between the same two C records."""
    text = path.read_text(encoding="utf-8", errors="replace").splitlines()
    i = next(k for k, l in enumerate(text) if l.startswith("k,tid"))
    meta = next(l for l in text[:i] if l.startswith("# qpc")).split()
    f, dropped = int(meta[2]), int(meta[6])
    T, C = [], []
    for x in csv.reader(text[i + 1:]):
        if x[0] == "T":
            T.append((int(x[2]), int(x[5]), int(x[6])))
        elif x[0] == "C":
            C.append((int(x[2]), int(x[3]) / 1e7, int(x[4]), int(x[5]) / 1e4))  # qpc, cpu s, clock ms, unix ms
    # onset: the first vblank whose clock word moved to a small positive value
    on = next(k for k in range(1, len(T)) if T[k][1] != T[k - 1][1] and 0 < T[k][1] < 60000)
    q0 = T[on][0]
    fr = [float(r[0]) for r in csv.reader(frames.open()) if len(r) == 3]
    out = {"dropped": dropped, "onset_after_arm_s": round((q0 - T[0][0]) / f, 3), "vblanks": len(T)}
    for lo, hi in ((0, 10), (10, 20), (20, 30)):
        a = min((c for c in C if (c[0] - q0) / f >= lo), key=lambda c: c[0])
        b = min((c for c in C if (c[0] - q0) / f >= hi), key=lambda c: c[0])
        wall, sim, cpu = (b[0] - a[0]) / f, (b[2] - a[2]) / 1000, b[1] - a[1]
        w = [x for x in fr if a[3] <= x < b[3]]
        d = sorted(y - x for x, y in zip(w, w[1:]))
        tk = [t for t in T if a[0] <= t[0] < b[0]]
        out[f"{lo}-{hi}"] = {"wall_s": round(wall, 3), "clock_ratio": round(sim / wall, 4),
                             "steps_short": round(len(tk) - 1 - (tk[-1][2] - tk[0][2])),
                             "cores": round(cpu / wall, 3), "cpu_ms_per_frame": round(1000 * cpu / len(w), 2),
                             "cpu_s_per_sim_s": round(cpu / sim, 3), "fps": round(len(w) / wall, 2), "frames_per_sim_s": round(len(w) / sim, 2),
                             "median_ms": round(d[len(d) // 2], 2), "p99_ms": round(d[int(.99 * (len(d) - 1))], 1), "max_ms": round(d[-1], 1),
                             "late_pct": round(100 * sum(x > 20 for x in d) / len(d), 1)}
    return out


if __name__ == "__main__":
    if sys.argv[1] == "build":
        build(pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[sys.argv.index("--base") + 1]) if "--base" in sys.argv else pathlib.Path(r"D:\pt5-w6cap"))
    elif sys.argv[1] == "windows":
        print(json.dumps(windows(pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])), indent=1))
    else:
        read(pathlib.Path(sys.argv[2]))
