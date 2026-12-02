"""Campaign-stop regressions on synthetic files and the runner's actual endpoint code."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/diag'))
from cwake_validate import validate

EXE = '72A5A4653F176A0B9D8F13BDAB6A0CE4F40D1497E1DE38E45C1412BBD4B7A58A'
FIXTURE = 'E2AA42B0274BD99560020F3C4E4377A63E1007983E64EEBA7FD14184D1AEE823'
checks = 0


with tempfile.TemporaryDirectory(prefix='gt5-cwake-gates-') as folder:
    pv = Path(folder)
    tag = 'synthetic'
    host = pv / 'host.jsonl'; memory = pv / 'memory.jsonl'

    def write(ext, value):
        (pv / (tag + ext)).write_text(value, encoding='utf-8')

    def setup(mode='on'):
        write('.clock.csv', 'unix_ms,replay_ms\n999,1999\n1100,2100\n1201,2201\n')
        write('.cpu.json', json.dumps(dict(sample_start_ms=1000, sample_end_ms=1200, process_cpu_seconds=.8)))
        write('.frames.txt', 'frames 12: 50.0 FPS; interval median 20.0 ms, p99 22.0 ms; late (>20 ms) 10.0%\n')
        write('.replay.json', json.dumps(dict(camera='bumper', select_count=1, target='BCUS98114-v104',
                                              exe_sha256=EXE, fixture_sha256=FIXTURE)))
        write('.out', '[milestone] ReplaySelected at 100 ms\n[milestone] ReplayDetails at 115 ms\n'
                      '[milestone] ReplayLoad at 200 ms\n[milestone] RaceStart at 300 ms\n'
                      '[cellPad] PAD_FILE press 0x0001\n')
        write('.err', '' if mode == 'off' else
              "[cwake] bound: thread '9qstY' host 17 caller 003E7458 wid 2 header 4024E080\n"
              '[cwake] state=1 line=4024E080 steps: done-before-wait 1 event 40 timer 2 timer-after-fail 0 spurious 0 '
              '| watch calls 55 signals 41 below 14 unarmed 0 other-line 0 '
              '| fallback site=3 caller=4 thread=0 wid=0 line=0 scope=0 ctx=0 core=0\n')
        host.write_text('\n'.join(json.dumps(dict(label=label, cpu_mean=12)) for label in (f'PRE {tag} try 0', f'POST {tag}')))
        memory.write_text('\n'.join(json.dumps(dict(label=label, commit_free_gib=18)) for label in (f'PRE {tag}', f'POST {tag}')))

    def check(mode='on'):
        return validate(pv, tag, mode, host, memory)

    def refused(change, contains, mode='on'):
        global checks
        setup(mode); change()
        try:
            check(mode)
        except ValueError as error:
            assert contains in str(error), str(error)
        else:
            raise AssertionError('Invalid run was accepted')
        checks += 1

    def replace(ext, old, new):
        path = pv / (tag + ext)
        path.write_text(path.read_text().replace(old, new))

    setup(); assert check()['covered']; checks += 1
    setup('off'); assert check('off')['covered']; checks += 1
    setup(); replace('.err', '[cwake] bound', '[cwake] state=0 line=00000000\n[cwake] bound')
    assert check()['covered']; checks += 1
    refused(lambda: write('.clock.csv', 'unix_ms,replay_ms\n999,1999\n1199,2199\n'), 'covered')
    refused(lambda: write('.clock.csv', 'unix_ms,replay_ms\n999,1999\n1100,1950\n1201,2201\n'), 'monotonic')
    refused(lambda: write('.clock.csv', 'unix_ms,replay_ms\n999,1999\n1201,2201\n1100,2100\n'), 'monotonic')
    refused(lambda: write('.clock.csv', 'unix_ms,replay_ms\n999,1999\n1201,nan\n'), 'finite')
    refused(lambda: host.write_text(host.read_text().replace('"cpu_mean": 12', '"cpu_mean": 18.5')), 'host CPU')
    refused(lambda: host.write_text(host.read_text().splitlines()[0] + '\n' +
                                   json.dumps(dict(label=f'POST {tag}', cpu_mean=18.5))), 'POST synthetic: host CPU')
    refused(lambda: host.write_text(host.read_text().splitlines()[0]), 'PRE or POST')
    refused(lambda: host.write_text(host.read_text() + '\n' + host.read_text().splitlines()[-1]), 'PRE or POST')
    refused(lambda: memory.write_text(memory.read_text().replace('18', '7')), 'free commit')
    refused(lambda: memory.write_text(memory.read_text().splitlines()[0] + '\n' +
                                     json.dumps(dict(label=f'POST {tag}', commit_free_gib=7))), 'POST synthetic: free commit')
    refused(lambda: replace('.err', 'state=1', 'state=2'), 'state invalid')
    refused(lambda: replace('.err', 'timer-after-fail 0', 'timer-after-fail 1'), 'timer arm')
    refused(lambda: replace('.err', 'event 40', 'event 0'), 'never signalled')
    refused(lambda: replace('.err', 'header 4024E080', 'header 4024E100'), 'binding')
    refused(lambda: replace('.err', 'line=0 scope=0', 'line=1 scope=0'), 'fallback line')
    refused(lambda: replace('.err', '[cwake] bound', '[lockline] warning\n[cwake] bound'), 'anomaly')
    refused(lambda: replace('.err', '[cwake] bound', '[replayprof] active\n[cwake] bound'), 'profiler')
    refused(lambda: replace('.out', '0x0001', '0x0010'), 'Select admission')
    refused(lambda: replace('.out', 'ReplaySelected', 'WrongReplay'), 'identity/details')
    refused(lambda: replace('.replay.json', EXE, '0' * 64), 'executable')
    refused(lambda: replace('.frames.txt', '50.0 FPS', 'missing FPS'), 'nonfinite')
    refused(lambda: write('.err', '[cwake] state=1 event 1\n'), 'OFF arm', 'off')
    # A command-line failure must be visible to a set script as a nonzero exit.
    setup(); replace('.err', 'timer-after-fail 0', 'timer-after-fail 1')
    result = subprocess.run([sys.executable, str(ROOT / 'scripts/diag/cwake_validate.py'), str(pv), tag,
                             '--mode', 'on', '--host-log', str(host), '--memory-log', str(memory)],
                            capture_output=True, text=True)
    assert result.returncode == 1 and 'INVALID:' in result.stderr; checks += 1

    # Execute the actual runner fragments, with a deliberately slow process
    # refresh. This reproduces the gap after the loop's last clock row.
    source = (ROOT / 'scripts/test/gt5boot.ps1').read_text()
    start = source[source.index("    if ($Route -eq 'replay') {\n        # Read again"):source.index('    $sw = [Diagnostics.Stopwatch]::StartNew(); $i = 0')]
    end = source[source.index('    $tS1 = [DateTimeOffset]'):source.index('        $rows = foreach ($t in $p.Threads)')]
    test = r'''
$ErrorActionPreference = 'Stop'
$Route='replay'; $Cpu=$true; $Monza=$false; $SampleDelay=2; $clockStart=2000
$clockRows=New-Object 'System.Collections.Generic.List[string]'
$origin=[DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()-2000
$replayClock=[pscustomobject]@{}
$replayClock | Add-Member ScriptMethod Read { [uint32]([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()-$origin) }
$p=[pscustomobject]@{ HasExited=$false; Threads=@(); TotalProcessorTime=[TimeSpan]::FromSeconds(1) }
$p | Add-Member ScriptMethod Refresh { Start-Sleep -Milliseconds 20 }
'''
    test += start + '\n$clockEnd=$replayClock.Read()\n$clockRows.Add("$([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()),$clockEnd")\nStart-Sleep -Milliseconds 3\n'
    test += end + '\n}\n'
    test += r'''
$first=[long](($clockRows[1] -split ',')[0]); $last=[long](($clockRows[$clockRows.Count-1] -split ',')[0])
if ($first -gt $tS0 -or $last -lt $tS1) { throw 'CPU endpoints not bracketed by actual clock reads' }
if ($last -le [long](($clockRows[$clockRows.Count-2] -split ',')[0])) { throw 'No later clock observation was taken' }
'PASS: actual runner endpoints bracket CPU window'
'''
    script = pv / 'endpoints.ps1'; script.write_text(test)
    result = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(script)],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, result.stdout + result.stderr
    checks += 1

    # Actual set driver: both an exception in the per-run script and a
    # validator refusal must prevent the second game launch.
    for failure in ('launch', 'validation'):
        evidence = pv / failure; evidence.mkdir()
        launches = pv / f'{failure}-launches.txt'
        runner = pv / f'{failure}-run.ps1'
        runner.write_text("param($Tag,$Kind,$Vars)\n$Tag | Add-Content -LiteralPath '" + str(launches) + "'\n" +
                          ("throw 'synthetic launch failure'\n" if failure == 'launch' else "# No measurements: validation must fail.\n"))
        result = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                                 str(ROOT / 'scripts/diag/cwake_set.ps1'), '-RunScript', str(runner),
                                 '-EvidenceDir', str(evidence), '-Prefix', 'stop', '-HostLog', str(host),
                                 '-MemoryLog', str(memory), '-Python', sys.executable],
                                capture_output=True, text=True, timeout=30)
        assert result.returncode != 0, result.stdout + result.stderr
        assert launches.read_text().splitlines() == ['stop-f0'], launches.read_text()
        checks += 1

print(f'PASS: {checks} completion-wake campaign/endpoint checks')
