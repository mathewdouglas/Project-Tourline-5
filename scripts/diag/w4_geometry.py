"""Read paired Monza RSX_FRAME_CSV and CPU-stamped GT5P_FRAMEREC captures.

    python scripts/diag/w4_geometry.py path/to/run.csv [path/to/next.csv ...]

Each run.csv needs a sibling run.rec.csv from the same boot. The gate measures
race clock 2-12 s. CPU figures use complete walker cycles in the shorter
@RaceStart+10,8 recording. W4 is aggregate thread CPU, including polling.
"""
import bisect
import csv
import json
from pathlib import Path
from statistics import mean
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "test"))
from release_gate import parse_frame_csv


def read_record(path):
    meta, env, active, runs, marks = {}, {}, {}, [], []
    walker = None
    with path.open(encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("#"):
                key, *fields = line.split()
                if key == "#thread" and int(fields[-1]):
                    raise ValueError(f"{path}: dropped events")
                if key == "#env":
                    name, _, value = fields[0].partition("=")
                    env[name] = value
                meta[key] = fields
                continue
            t, tid, _, kind, a, b, _, cpu = line.split(",")
            if kind == "u" and a == "0":
                if walker is not None and tid != walker:
                    raise ValueError("multiple walkers")
                walker = tid
                marks.append(int(t))
            if kind not in ("l", "L") or int(a) >> 8 != 4:
                continue
            if kind == "l":
                if tid in active:
                    raise ValueError("overlapping lane runs")
                active[tid] = int(t), int(cpu), a, b
            elif tid in active:
                start, base, lane, dispatch = active.pop(tid)
                if (lane, dispatch) != (a, b) or base > int(cpu) or start > int(t):
                    raise ValueError("inconsistent lane events")
                runs.append((start, int(t), int(a) & 255, int(cpu) - base))
    if (env.get("GT5P_FRAMEREC_CPU") != "1" or meta["#quiesce"][-1] != "0"
            or len(marks) < 2 or not runs or not any(r[3] for r in runs)):
        raise ValueError("missing or incomplete CPU capture")
    marks.sort()
    cycles = [{} for _ in marks[:-1]]
    excluded = set()
    for start, end, lane, ticks in runs:
        i = bisect.bisect_right(marks, start) - 1
        j = bisect.bisect_right(marks, end) - 1
        if i != j:
            excluded.update(range(i, j + 1))
        elif 0 <= i < len(cycles):
            cycles[i][lane] = cycles[i].get(lane, 0) + ticks
    for start, *_ in active.values():
        excluded.update(range(bisect.bisect_right(marks, start) - 1, len(cycles)))
    totals = [sum(c.values()) for i, c in enumerate(cycles)
              if i not in excluded and c.keys() == {0, 1, 2, 3}]
    if not totals:
        raise ValueError("no complete four-lane cycles")
    hz = float(meta["#qpc_hz"][0])
    return {
        "geometry": int(env["GT5P_NATIVE_GEOMETRY"]),
        "ix": int(env["GT5P_W4_IX"]),
        "w4_cpu_ms": mean(totals) * 1000 / float(meta["#tsc_hz"][0]),
        "cycles": len(totals), "excluded": len(cycles) - len(totals),
    }, marks[0] * 1000 / hz, marks[-1] * 1000 / hz


def summarize(path):
    result, start, end = read_record(path.with_suffix(".rec.csv"))
    gate = parse_frame_csv(path)
    with path.open(newline="") as f:
        rows = [r for r in csv.DictReader(f) if r.get("present_ret_qpc_ms")
                and start <= float(r["present_ret_qpc_ms"]) < end]
    if not rows or abs(len(rows) - result["cycles"] - result["excluded"]) > 3:
        raise ValueError(f"{path}: frame and recorder windows disagree")
    result.update(tag=path.stem, fps=gate["fps"], clock=gate["clock_ratio"],
                  p99_ms=gate["p99_dt_ms"], over25=gate["qpc_gt25"],
                  frames=gate["frames"], dropped=gate["dropped"], disjoint=gate["disjoint"],
                  walker_cpu_ms=mean(float(r["walker_cpu_ms"]) for r in rows),
                  walker_spu_wait_ms=mean(float(r["walker_wait_spu_ms"]) for r in rows),
                  draws=mean(int(r["draws"]) for r in rows),
                  pso_creates=sum(int(r["pso_new_creates"]) for r in rows))
    return result


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    print(json.dumps([summarize(Path(p)) for p in sys.argv[1:]], indent=2))
