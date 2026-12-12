"""W4 run occupancy in complete walker cycles of a Monza 01.04 CPU record.

Lane CPU includes polling and instrumentation. A lane can be off CPU inside a
run. Empty slots do not prove runnable work existed. Exit is not publication.
"""
from bisect import bisect_right
from collections import Counter


def park_times(seg, first_wake, wake, main_ring, hz):
    """Split matched waits at the PUT marker. Keep possible retries separate.

    An earlier wait for the same address may have ended on a timeout or
    another kick. Never reassign it to a later producer in the critical path.
    """
    totals = Counter()
    park = idle = address = None
    pending = 0
    for event in seg:
        kind = event[3]
        if kind == "k":
            park = event
            if park[4:6] != address:
                pending = 0
            address = park[4:6]
        elif kind == "i":
            idle = event
        elif kind == "I" and idle is not None:
            start, end = idle[0], event[0]
            io = idle[4]
            idle = None
            if event is first_wake or io < main_ring or not park or park[4] != io:
                pending = 0
                continue
            row = wake.get(park[6] >> 2)
            if not row or row[0][0] > end:
                pending += end - start
                continue
            put, _, run, _ = row
            if (run and run[4] >> 8 == 4 and park[0] <= put[0]
                    and put[4] <= park[5] < put[4] + put[5]):
                totals["prior_same_address_ms"] += pending
                totals["before_put_ms"] += max(0, put[0] - start)
                totals["after_put_ms"] += end - max(start, put[0])
            pending = 0
    return {k: v * 1000 / hz for k, v in totals.items()}


def measure(threads, cycles, hz, tsc):
    """Take events in thread sequence order. Reject ambiguous cycle assignment."""
    if not cycles or hz <= 0 or tsc <= 0:
        raise ValueError("missing cycles or clock")
    starts = [lo for lo, _ in cycles]
    groups = [[] for _ in cycles]
    for events in threads:
        active = None
        seen = False
        for t, _, _, kind, code, dispatch, _, cpu in events:
            if kind not in ("l", "L") or code >> 8 != 4:
                continue
            lane = code & 255
            if kind == "l":
                if active is not None:
                    raise ValueError("nested lane run")
                active = t, lane, dispatch, cpu
            elif active is None:
                if seen or t > starts[0]:
                    raise ValueError("unmatched W4 exit")
            else:
                begin, slot, job, base = active
                active = None
                if (slot, job) != (lane, dispatch) or begin > t or cpu < base or base < 0:
                    raise ValueError("invalid lane pair")
                i = bisect_right(starts, begin) - 1
                if i >= 0 and begin < cycles[i][1]:
                    if t > cycles[i][1]:
                        raise ValueError("W4 run crosses cycle end")
                    groups[i].append((begin, t, lane, cpu - base))
                elif i + 1 < len(cycles) and t > starts[i + 1]:
                    raise ValueError("W4 run crosses cycle start")
            seen = True
        if active and active[0] < cycles[-1][1]:
            raise ValueError("incomplete W4 run")

    totals = Counter()
    for (lo, hi), runs in zip(cycles, groups):
        if len({r[2] for r in runs}) != 4:
            raise ValueError("expected four W4 lanes per cycle")
        wall = sum(end - start for start, end, _, _ in runs)
        cpu_ms = sum(r[3] for r in runs) * 1000 / tsc
        if cpu_ms <= 0:
            raise ValueError("missing W4 CPU ticks")
        scale = 1000 / hz
        totals["lane_cpu_ms"] += cpu_ms
        totals["runs"] += len(runs)
        totals["frame_ms"] += (hi - lo) * scale
        totals["cpu_per_slot_ms"] += cpu_ms / 4
        totals["off_cpu_per_slot_ms"] += (wall * scale - cpu_ms) / 4
        totals["outside_runs_per_slot_ms"] += (hi - lo - wall / 4) * scale
        totals["before_first_ms"] += (min(r[0] for r in runs) - lo) * scale
        totals["after_last_ms"] += (hi - max(r[1] for r in runs)) * scale
        # Account for the full cycle, including all gaps between dispatches.
        edges = []
        for start, end, lane, _ in runs:
            if start < end:
                edges.extend(((start, 1, lane), (end, -1, lane)))
        busy = set()
        prev = lo
        for t, direction, lane in sorted(edges):
            totals[f"occupied_{len(busy)}_ms"] += (t - prev) * scale
            if direction == 1:
                if lane in busy:
                    raise ValueError("overlapping runs of the same lane")
                busy.add(lane)
            else:
                busy.remove(lane)
            prev = t
        totals["occupied_0_ms"] += (hi - prev) * scale
    return {k: v / len(cycles) for k, v in totals.items()}
