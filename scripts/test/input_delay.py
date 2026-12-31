"""How long a button takes to the screen.

    python scripts/test/input_delay.py PAD.txt CAM.txt
    python scripts/test/input_delay.py --steer PAD.txt CAM.txt
    python scripts/test/input_delay.py --self-test

PAD.txt comes from PAD_LAG_TEST=<milestone>,<ms>,<mask>,<presses>,<file> and CAM.txt from
RSX_CAM_LOG=<milestone>,<ms>,<pictures>,<file>, both of one run and with a button that turns the camera at once (the
view behind). Each press and each release is followed: pressed, read by the game, the first picture made with the
turned camera, ready, given to Windows, shown by the monitor.

--steer: the buttons were left and right in turn (mask 0x00200080), the car turns slowly and one press alone says
little. The camera's turning rate after all presses is laid over each other; the delay ends where it leaves what it
was before the press. Without the AI at the wheel, on a straight.
"""
import math
import statistics
import sys


def load_pad(path):
    rows = [line.split() for line in open(path)]
    return [(int(r[0]), float(r[1]), float(r[2])) for r in rows if len(r) == 3]


def load_cam(path):
    out = []
    for line in open(path):
        r = line.split()
        if len(r) < 21:
            continue
        m = [float(x) for x in r[5:21]]
        pic = dict(frame=int(r[0]), made=float(r[1]), ready=float(r[2]), given=float(r[3]), fwd=m[12:15], seen=0.0)
        if len(r) >= 25:
            pic.update(sync=float(r[22]), sref=int(r[23]), pref=int(r[24]))
        out.append(pic)
    known = [p for p in out if p.get("sref")]
    period = 0.0
    if len(known) > 1 and known[-1]["sref"] > known[0]["sref"]:
        period = (known[-1]["sync"] - known[0]["sync"]) / (known[-1]["sref"] - known[0]["sref"])
    for p in known:
        # Unsigned counters: the picture's own refresh is at or before the last one Windows reports.
        p["seen"] = p["sync"] + (p["pref"] - p["sref"]) * period
    return out, period


def turned(a, b):
    na, nb = (math.sqrt(sum(x * x for x in v)) for v in (a, b))
    if na < 1e-9 or nb < 1e-9:
        return False
    return sum(x * y for x, y in zip(a, b)) / (na * nb) < 0.0


def follow(pad, cam):
    rows = []
    for i, (down, at, read) in enumerate(pad):
        if read <= 0:
            continue
        end = pad[i + 1][1] if i + 1 < len(pad) else read + 400.0
        # The first picture given to the screen after the read; the turned one cannot be before it.
        first = next((k for k, p in enumerate(cam) if p["given"] > read), None)
        if not first:
            continue
        hit = next((k for k in range(first, len(cam)) if cam[k]["made"] < end + 200.0 and
                    turned(cam[k - 1]["fwd"], cam[k]["fwd"])), None)
        if hit is None or cam[hit]["given"] - read > 400.0:
            continue
        p = cam[hit]
        rows.append(dict(down=down, press_read=read - at, read_made=p["made"] - read, made_ready=p["ready"] - p["made"],
                         ready_given=p["given"] - p["ready"], given_seen=p["seen"] - p["given"] if p["seen"] else None,
                         total=(p["seen"] or p["given"]) - at, pictures=hit - first))
    return rows


NAMES = (("press_read", "pressed -> read by the game"), ("read_made", "read -> its picture's draws are taken over"),
         ("made_ready", "-> picture recorded, ready to be given"), ("ready_given", "-> given to Windows"),
         ("given_seen", "-> shown by the monitor"), ("total", "pressed -> shown"), ("pictures", "other pictures given in between"))


def report(rows, cam, period):
    print("%d changes followed, %d pictures" % (len(rows), len(cam)), end="")
    gaps = [b["given"] - a["given"] for a, b in zip(cam, cam[1:])]
    if gaps:
        print(", one every %.2f ms" % statistics.mean(gaps), end="")
    print(", monitor %.2f Hz" % (1000.0 / period) if period else "")
    for key, name in NAMES:
        v = sorted(r[key] for r in rows if r[key] is not None)
        if v:
            print("  %-46s median %6.1f   from %6.1f to %6.1f" % (name, statistics.median(v), v[0], v[-1]))


def steer(pad, cam):
    """[(ms after the read, mean change of the turning rate towards the pressed side)], one entry a picture."""
    step = statistics.median(b["made"] - a["made"] for a, b in zip(cam, cam[1:]))
    rate = []
    for a, b in zip(cam, cam[1:]):
        d = math.atan2(b["fwd"][0], b["fwd"][2]) - math.atan2(a["fwd"][0], a["fwd"][2])
        d = (d + math.pi) % (2 * math.pi) - math.pi
        rate.append((b["made"], d / (b["made"] - a["made"])))
    rows = []
    for n, (down, _, read) in enumerate(p for p in pad if p[0]):
        near = [(t - read, r) for t, r in rate if -150.0 < t - read < 330.0]
        before = [r for t, r in near if t < 0]
        if read <= 0 or len(before) < 5:
            continue
        base = statistics.mean(before)
        rows.append((-1 if n % 2 else 1, [(t, r - base) for t, r in near]))
    bins = {}
    for side, near in rows:
        for t, r in near:
            bins.setdefault(math.floor(t / step), []).append(side * r)
    out = [((k + 0.5) * step, statistics.mean(v)) for k, v in sorted(bins.items()) if len(v) >= len(rows) // 2]
    end = statistics.mean(r for t, r in out if t > 250.0)
    return [(t, r / end) for t, r in out], len(rows)


def onset(curve):
    noise = max(3.0 * statistics.pstdev([r for t, r in curve if t < 0]), 0.02)
    for i, (t, r) in enumerate(curve):
        if t > 0 and all(x > noise for _, x in curve[i:i + 3]):
            return t, noise
    return None, noise


def self_test():
    # 60 pictures a second, each 5 ms to make and 3 ms to record; what the game reads turns up two pictures later,
    # and the monitor shows a picture at the second refresh after it was given.
    per, cam, pad = 1000.0 / 60.0, [], []
    for n in range(20):
        pad.append((1 - n % 2, 1000.0 + n * 437.0, 0.0))
    reads = []
    for d, at, _ in pad:
        k = math.ceil((at - 1000.0) / per)
        reads.append((d, at, 1000.0 + k * per))
    for k in range(-60, 700):
        t = 1000.0 + k * per
        back = 0
        for d, _, r in reads:
            if r <= t - 2 * per + 1e-6:
                back = d
        cam.append(dict(made=t + 5.0, ready=t + 8.0, given=t + 8.5, fwd=[-1.0 if back else 1.0, 0.0, 0.1], seen=t + 2 * per))
    rows = follow(reads, cam)
    assert len(rows) == 20, len(rows)
    for r in rows:
        assert abs(r["read_made"] - (2 * per + 5.0)) < 1e-6, r
        assert r["pictures"] == 2, r
        assert abs(r["total"] - r["press_read"] - 4 * per) < 1e-6, r
        assert 0.0 <= r["press_read"] <= per + 1e-6, r
    # A press nobody read, and one after the last picture, are left out.
    assert follow([(1, 1000.0, 0.0), (0, 1e6, 1e6 + 1)], cam) == []
    # A car that starts to turn 50 ms after the read, in turn to both sides, on a road that bends a little.
    yaw, cam, pad = 0.0, [], [(1, 1000.0 + n * 1000.0, 1003.0 + n * 1000.0) for n in range(16)]
    for k in range(1100):
        t = k * per
        turn = 1e-6
        for n, (_, _, r) in enumerate(pad):
            if r + 50.0 < t < r + 400.0:
                turn += (-1 if n % 2 else 1) * min(1.0, (t - r - 50.0) / 100.0) * 1e-3
        yaw += turn * per
        cam.append(dict(made=t, fwd=[math.sin(yaw), 0.0, math.cos(yaw)]))
    curve, n = steer(pad, cam)
    at, _ = onset(curve)
    assert n == 16 and at and 50.0 <= at <= 50.0 + 2.5 * per, (n, at)
    print("input_delay: ok")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
    elif len(sys.argv) == 4 and sys.argv[1] == "--steer":
        pictures, _ = load_cam(sys.argv[3])
        line, presses = steer(load_pad(sys.argv[2]), pictures)
        start, floor = onset(line)
        print("%d presses; the car begins to turn %s ms after the read (over %.3f of its full rate)" % (
            presses, "%.0f" % start if start else "?", floor))
        print("  " + "  ".join("%.0f:%.2f" % p for p in line if p[0] > -40.0))
    elif len(sys.argv) == 3:
        pictures, refresh = load_cam(sys.argv[2])
        report(follow(load_pad(sys.argv[1]), pictures), pictures, refresh)
    else:
        sys.exit(__doc__)
