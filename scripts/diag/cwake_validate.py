"""Fail a completion-wake campaign before its next arm on any invalid run.

Call after the runner's PRE/POST samples, before launching another game:
  cwake_validate.py PV TAG --mode on|off --host-log FILE --memory-log FILE

This validates a run, not a gain. It never repairs/extrapolates old measurements.
"""
import argparse
import json
import math
from pathlib import Path
import re

from cwake_ab import run


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def read_json(path):
    return json.loads(Path(path).read_text(encoding='utf-8-sig'))


def gate_rows(path, tag):
    rows = [json.loads(s) for s in Path(path).read_text(encoding='utf-8-sig').splitlines() if s.strip()]
    pre = [r for r in rows if r.get('label') == f'PRE {tag}' or r.get('label', '').startswith(f'PRE {tag} try ')]
    post = [r for r in rows if r.get('label') == f'POST {tag}']
    require(bool(pre) and len(post) == 1, f'{tag}: missing/duplicate PRE or POST gate')
    return pre[-1], post[0]


def validate(pv, tag, mode, host_log, memory_log):
    pv = Path(pv)
    host = gate_rows(host_log, tag)
    memory = gate_rows(memory_log, tag)
    for row in host:
        value = float(row['cpu_mean'])
        require(math.isfinite(value) and 0 <= value <= 18, f"{row['label']}: host CPU gate failed")
    for row in memory:
        value = float(row['commit_free_gib'])
        require(math.isfinite(value) and value >= 8, f"{row['label']}: free commit gate failed")
    metrics = run(str(pv), tag)  # Includes strict CPU/clock coverage; never clamp.
    require(all(math.isfinite(metrics[k]) for k in ('clock_wall', 'cpu_per_replay_s', 'fps', 'p50', 'p99', 'late')),
            f'{tag}: missing/nonfinite metrics')
    require(metrics['clock_wall'] > 0 and metrics['cpu_per_replay_s'] > 0 and metrics['fps'] > 0,
            f'{tag}: nonpositive metrics')
    err = (pv / f'{tag}.err').read_text(errors='replace')
    require(not metrics['anomalies'] and not re.search(r'\[lockline\]|ACCESS VIOLATION', err, re.I),
            f'{tag}: anomaly or lock-line warning')
    require(not re.search(r'^\[(drawprof|replayprof|present-prof)\]', err, re.M), f'{tag}: profiler active')
    replay = read_json(pv / f'{tag}.replay.json')
    require(replay['camera'] == 'bumper' and replay['select_count'] == 1, f'{tag}: wrong camera/Select count')
    require(replay['target'] == 'BCUS98114-v104', f'{tag}: wrong replay target')
    require(replay['exe_sha256'].upper() == '72A5A4653F176A0B9D8F13BDAB6A0CE4F40D1497E1DE38E45C1412BBD4B7A58A',
            f'{tag}: wrong review executable')
    require(replay['fixture_sha256'].upper() == 'E2AA42B0274BD99560020F3C4E4377A63E1007983E64EEBA7FD14184D1AEE823',
            f'{tag}: wrong fixture')
    out = (pv / f'{tag}.out').read_text(errors='replace')
    require(len(re.findall(r'\[cellPad\] PAD_FILE press 0x0001', out)) == 1, f'{tag}: Select admission count')
    selected = re.findall(r'\[milestone\] ReplaySelected at (\d+) ms', out)
    details = re.findall(r'\[milestone\] ReplayDetails at (\d+) ms', out)
    require(len(selected) == len(details) == 1 and abs(int(selected[0]) - int(details[0])) <= 1000,
            f'{tag}: replay identity/details not verified')
    require('[milestone] ReplayLoad at ' in out and '[milestone] RaceStart at ' in out,
            f'{tag}: replay did not start')
    bound = re.findall(r'^\[cwake\] bound.*$', err, re.M)
    if mode == 'on':
        require(len(bound) == 1 and re.search(r'9qstY.*caller 003E7458 wid 2 header 4024E080', bound[0]),
                f'{tag}: missing/wrong/duplicate wake binding')
        counters = metrics['cwake']
        # state=0 before the target is reached is ordinary unbound startup.
        require('state=1 ' in counters and not re.search(r'^\[cwake\] state=2\b', err, re.M),
                f'{tag}: wake state invalid')
        require(re.search(r'event [1-9]\d*\b', counters) and re.search(r'signals [1-9]\d*\b', counters),
                f'{tag}: wake never signalled')
        require(re.search(r'timer-after-fail 0\b', counters), f'{tag}: timer arm failed')
        for name in ('thread', 'wid', 'line', 'scope', 'ctx', 'core'):
            require(re.search(rf'\b{name}=0\b', counters.split('| fallback', 1)[-1]),
                    f'{tag}: target fallback {name}')
    else:
        require(not bound and not metrics['cwake'], f'{tag}: OFF arm activated wake')
    return metrics


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('pv'); p.add_argument('tag')
    p.add_argument('--mode', required=True, choices=('on', 'off'))
    p.add_argument('--host-log', required=True); p.add_argument('--memory-log', required=True)
    a = p.parse_args()
    try:
        result = validate(a.pv, a.tag, a.mode, a.host_log, a.memory_log)
    except (ValueError, KeyError, OSError, IndexError) as error:
        p.exit(1, f'INVALID: {error}\n')
    print(json.dumps({'valid': True, **result}))


if __name__ == '__main__':
    main()
