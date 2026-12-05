"""Clock-aligned metrics for a 01.04 live race, using ext_clock rec-quiet.

The original runner outputs stay unchanged. Reads TAG.clk.csv, TAG.frames.csv,
TAG.out/.err and the PRE/POST gate logs. The sampling window is guest seconds
2..32, with aligned 2..12, 12..22, 22..32 segments. No extrapolation.
"""
import argparse
import bisect
import csv
import json
import math
from pathlib import Path
import re
import statistics

from cwake_validate import gate_rows, require


def clock_metrics(rows, frame_rows, begin=2000, end=32000):
    require(len(rows) >= 3, 'clock recording too short')
    ticks = [int(r['qpc']) for r in rows]
    frequencies = [int(r['qpc_freq']) for r in rows]
    cpu = [int(r['cpu_100ns']) for r in rows]
    guest = [int(r['421850BC']) for r in rows]
    unix = [float(r['unix_ms']) for r in rows]
    require(len(set(frequencies)) == 1 and frequencies[0] > 0, 'QPC frequency invalid')
    frequency = frequencies[0]
    require(all(b > a for a, b in zip(ticks, ticks[1:])), 'QPC not advancing')
    require(all(b >= a for a, b in zip(cpu, cpu[1:])), 'CPU counter moved backwards')
    require(all(math.isfinite(x) for x in unix) and all(b >= a for a, b in zip(unix, unix[1:])), 'UTC invalid')
    # RaceStart is an asset-read milestone. In a live race the word can still
    # contain a loading value until the race initializes it. Arm on an observed
    # zero, then require monotonic progression for the entire retained trace.
    # A reset after arming is always rejected, including after the primary window.
    zero = next((i for i, value in enumerate(guest) if value == 0), None)
    require(zero is not None, 'race zero/onset was not observed')
    ticks = ticks[zero:]; cpu = cpu[zero:]; guest = guest[zero:]; unix = unix[zero:]
    require(guest[0] <= begin and guest[-1] >= end, 'guest window not covered / onset missed')
    require(all(0 <= x <= 900000 for x in guest) and all(b >= a for a, b in zip(guest, guest[1:])), 'guest clock reset/invalid')

    def point(at):
        i = bisect.bisect_left(guest, at)
        if i == 0:
            require(guest[0] == at, 'uncovered clock point')
            return ticks[0], cpu[0], unix[0]
        require(i < len(guest), 'uncovered clock point')
        fraction = (at - guest[i-1]) / (guest[i] - guest[i-1])
        return tuple(values[i-1] + fraction * (values[i] - values[i-1]) for values in (ticks, cpu, unix))

    def window(a, b):
        t0, c0, u0 = point(a); t1, c1, u1 = point(b)
        wall = (t1 - t0) / frequency; sim = (b - a) / 1000
        require(wall > 0 and c1 > c0, 'window did not advance')
        interior = [ticks[i+1] - ticks[i] for i in range(len(ticks)-1) if ticks[i+1] >= t0 and ticks[i] <= t1]
        max_gap = max(interior) / frequency
        require(max_gap <= .250, 'clock sampling gap exceeds 250 ms')
        frames = [r for r in frame_rows if u0 <= r[0] <= u1]
        require(len(frames) > 10, 'too few frames in clock window')
        intervals = [b[0] - a[0] for a, b in zip(frames, frames[1:])]
        ordered = sorted(intervals)
        return dict(guest_start_ms=a, guest_end_ms=b, sample_start_ms=u0, sample_end_ms=u1,
                    wall_seconds=wall, clock_wall=sim/wall, process_cpu_seconds=(c1-c0)/1e7,
                    cpu_per_sim_s=(c1-c0)/1e7/sim, cores=(c1-c0)/1e7/wall,
                    frames=len(frames), fps=(len(frames)-1)*1000/(frames[-1][0]-frames[0][0]),
                    p50_ms=statistics.median(intervals), p99_ms=ordered[min(len(ordered)-1, int(.99*len(ordered)))],
                    max_ms=max(intervals), late_percent=100*sum(x>20 for x in intervals)/len(intervals), max_sampling_gap_ms=max_gap*1000)

    return dict(primary=window(begin, end), segments=[window(a, a+10000) for a in range(begin, end, 10000)],
                raw_rows=len(rows), pre_zero_rows=zero, armed_clock_start_ms=guest[0], raw_clock_end_ms=guest[-1])


def validate(pv, tag, mode, host_log, memory_log, profile_arm=()):
    pv = Path(pv)
    for r in gate_rows(host_log, tag):
        x = float(r['cpu_mean']); require(math.isfinite(x) and 0 <= x <= 18, f"{r['label']}: host CPU gate")
    for r in gate_rows(memory_log, tag):
        x = float(r['commit_free_gib']); require(math.isfinite(x) and x >= 8, f"{r['label']}: commit gate")
    record = json.loads((pv/f'{tag}.rec.json').read_text(encoding='utf-8-sig'))
    require(record['exit_code'] == 0 and record['mode'] == 'rec-quiet', 'clock recorder failed/wrong mode')
    rows = list(csv.DictReader((pv/f'{tag}.clk.csv').open()))
    frames = []
    for line in (pv/f'{tag}.frames.csv').read_text().splitlines():
        try:
            values = [float(x) for x in line.split(',')]
            if len(values) == 3:
                frames.append(values)
        except ValueError:
            pass
    result = clock_metrics(rows, frames)
    out = (pv/f'{tag}.out').read_text(errors='replace'); err = (pv/f'{tag}.err').read_text(errors='replace')
    for name in ('Arcade', 'TrackList', 'CarList', 'RaceLoad', 'RaceStart'):
        require(f'[milestone] {name} at ' in out, f'missing race milestone {name}')
    require('[milestone] ReplayLoad at ' not in out, 'replay instead of live race')
    require(not re.search(r'PSO FAIL|\[RSX_CMD_CHECK\]|\[CMD_CHECK\]|ACCESS VIOLATION|FATAL|script-error|\[stall\]|\[lockline\]', err, re.I), 'game anomaly')
    # A profile arm names exactly the profilers it was predeclared with; any other one still invalidates the run.
    active = set(re.findall(r'^\[(drawprof|replayprof|present-prof)\]', err, re.M))
    require(active == set(profile_arm), f'profiler active: {sorted(active)} (declared {sorted(profile_arm)})')
    bound = re.findall(r'^\[cwake\] bound.*$', err, re.M)
    counters = re.findall(r'^\[cwake\] state=.*$', err, re.M)
    if mode == 'on':
        require(len(bound)==1 and re.search(r"9qstY.*caller 003E7458 wid 2 header 4024E080", bound[0]), 'wake binding')
        require(counters and 'state=1 ' in counters[-1] and not re.search(r'^\[cwake\] state=2\b', err, re.M), 'wake state')
        last = counters[-1]
        require(re.search(r'event [1-9]\d*\b', last) and re.search(r'timer-after-fail 0\b', last), 'wake events/timer failure')
        for name in ('thread','wid','line','scope','ctx','core'):
            require(re.search(rf'\b{name}=0\b', last.split('| fallback',1)[-1]), f'wake target fallback {name}')
        result['cwake_cumulative'] = last
    else:
        require(not bound and not counters, 'OFF wake active')
    result.update(tag=tag, mode=mode, valid=True, profile_arm=sorted(profile_arm))
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('pv'); p.add_argument('tag'); p.add_argument('--mode',choices=('off','on'),required=True)
    p.add_argument('--host-log',required=True);p.add_argument('--memory-log',required=True)
    p.add_argument('--profile-arm',action='append',default=[],choices=('drawprof','replayprof','present-prof'),
                   help='predeclared profile arm: exactly these profilers must be active (others still invalid)')
    a=p.parse_args()
    try:
        result=validate(a.pv,a.tag,a.mode,a.host_log,a.memory_log,tuple(a.profile_arm))
    except (ValueError,KeyError,OSError,IndexError) as error:
        p.exit(1,f'INVALID: {error}\n')
    (Path(a.pv)/f'{a.tag}.live.json').write_text(json.dumps(result,indent=2))
    print(json.dumps({'tag':a.tag,'valid':True,**result['primary']}))


if __name__=='__main__':main()
