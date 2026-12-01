"""Read-only dispatch/body inventory of a saved chainrec v2 window.

Uses D.c as the recorded number of lanes sent and D.d as readyCount, not
committed queue generations. Lane intervals are wall time, never CPU time.
No inference of job independence or permission to override concurrency.
"""
from __future__ import annotations

import argparse
import collections
import csv
import json
import pathlib
import re


def analyze(path: pathlib.Path, wid: int = 6) -> dict:
    with path.open() as f:
        header = f.readline()
        if not header.startswith("# chainrec v2 "):
            raise ValueError("requires the chainrec v2 event schema")
        match = re.search(r"qpc_freq=(\d+)", header)
        if not match or int(match[1]) == 0:
            raise ValueError("missing QPC frequency")
        frequency = int(match[1])
        rows = [{**r, "q": int(r["qpc"]), "tid": int(r["tid"]),
                 **{k: int(r[k], 16) for k in ("a", "b", "c", "d")}}
                for r in csv.DictReader(line for line in f if not line.startswith("#"))]
    dispatch = [r for r in rows if r["kind"] == "D" and r["a"] == wid]
    starts = [r for r in rows if r["kind"] == "s" and r["a"] >> 16 == wid]
    result = {"file": str(path), "wid": wid,
              "dispatches": len(dispatch),
              "sent_ready_counts": dict(collections.Counter(f"{r['c']}/{r['d']}" for r in dispatch)),
              "body_starts_by_tid": dict(collections.Counter(r["tid"] for r in starts)),
              "ready_store_values": dict(collections.Counter(r["b"] for r in rows if r["kind"] == "K" and r["a"] == wid)),
              "multi_lane_dispatches": []}
    for d in dispatch:
        if d["c"] < 2:
            continue
        lanes = []
        for lane in range(d["c"]):
            events = [r for r in rows if r["kind"] in ("l", "L") and
                      r["a"] == (wid << 8 | lane) and r["b"] == d["b"]]
            entered = [r for r in events if r["kind"] == "l"]
            left = [r for r in events if r["kind"] == "L"]
            item = {"lane": lane, "entries": len(entered), "exits": len(left)}
            if len(entered) == len(left) == 1 and entered[0]["q"] <= left[0]["q"]:
                a, b = entered[0], left[0]
                item.update(start_after_dispatch_us=round((a["q"] - d["q"]) * 1e6 / frequency, 3),
                            end_after_dispatch_us=round((b["q"] - d["q"]) * 1e6 / frequency, 3),
                            body_starts=sum(r["tid"] == a["tid"] and a["q"] <= r["q"] <= b["q"] for r in starts))
            lanes.append(item)
        later = [r["q"] for r in starts if r["q"] >= d["q"]]
        result["multi_lane_dispatches"].append({"sequence": d["b"], "sequence_mod_64": d["b"] % 64,
                                                "lanes": lanes,
                                                "next_body_start_us": round((min(later) - d["q"]) * 1e6 / frequency, 3) if later else None})
    result["limits"] = "Saved-window observations; source association only. No CPU accounting, queue independence or causal proof."
    return result


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("capture", type=pathlib.Path)
    ap.add_argument("--wid", type=int, default=6)
    args = ap.parse_args()
    print(json.dumps(analyze(args.capture, args.wid), indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
