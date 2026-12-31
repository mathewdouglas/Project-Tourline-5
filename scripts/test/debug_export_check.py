"""Exercise real log forwarding, opt-in, ZIP CRCs, bounds, the settings in the report and failure handling.

    python scripts/test/debug_export_check.py        builds the exporter (debug_export.ps1) and runs this on it"""
import os
from pathlib import Path
import subprocess
import sys
import time
import zipfile

if len(sys.argv) == 1:
    ps1 = Path(__file__).with_name('debug_export.ps1')
    done = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(ps1)], capture_output=True, text=True,
                          env=dict(os.environ, GT5P_TEST_PYTHON=sys.executable))
    if done.returncode: sys.exit(done.stdout[-3000:] + done.stderr[-3000:])
    print('PASS')
    sys.exit()
exe, root = map(Path, sys.argv[1:])
for case, value, override, disabled, file_value, effective in (
    ('default', '', None, False, True, True),
    ('fxc', '"fxc"', None, False, False, False),
    ('dxc', '"dxc"', None, False, True, True),
    ('override_fxc', '"dxc"', 'fxc', False, True, False),
    ('override_dxc', '"fxc"', 'dxc', False, False, True),
    ('invalid_file', '"invalid"', None, False, True, True),
    ('invalid_env', '"dxc"', 'invalid', False, True, False),
    ('no_settings', '"fxc"', None, True, True, True),
):
    folder = root / ('compiler_' + case); folder.mkdir()
    settings = folder / 'settings.toml'
    settings.write_text('[video]\n' + ('shader_compiler = ' + value + '\n' if value else ''))
    env = os.environ.copy()
    for key in ('RSX_SHADER_COMPILER', 'GT5P_NO_SETTINGS'): env.pop(key, None)
    env.update(GT5P_SETTINGS=str(settings), TEST_COMPILER_FILE=str(int(file_value)), TEST_COMPILER_EFFECTIVE=str(int(effective)))
    if override is not None: env['RSX_SHADER_COMPILER'] = override
    if disabled: env['GT5P_NO_SETTINGS'] = '1'
    subprocess.run([str(exe), 'compiler-settings'], cwd=folder, env=env, timeout=10, check=True)
    if not disabled:
        assert 'shader_compiler = "' + ('fxc' if file_value else 'dxc') + '"' in settings.read_text()
    print('compiler_' + case + ': passed')
for case, value, vsync, override, disabled, file_value, effective in (
    ('default', None, True, None, False, False, False),
    ('on', 'true', True, None, False, True, True),
    ('on_vsync_off', 'true', False, None, False, True, True),
    ('off', 'false', False, None, False, False, False),
    ('env_on', 'false', True, '1', False, False, True),
    ('env_off', 'true', True, '0', False, True, False),
    ('env_not_strict', 'true', True, '10', False, True, False),
    ('env_word', None, True, 'on', False, False, False),
    ('bad_value', '"yes"', True, None, False, False, False),
    ('no_settings', 'true', True, None, True, False, False),
):
    folder = root / ('vrr_' + case); folder.mkdir()
    settings = folder / 'settings.toml'
    settings.write_text('[video]\n' + (f'vrr = {value}\n' if value else '') + f'vsync = {str(vsync).lower()}\n')
    env = {k: v for k, v in os.environ.items() if k not in ('RSX_VRR', 'RSX_PRESENT_SYNC', 'GT5P_NO_SETTINGS')}
    env.update(GT5P_SETTINGS=str(settings), TEST_VRR_FILE=str(int(file_value)), TEST_VRR_EFFECTIVE=str(int(effective)), TEST_VRR_VSYNC=str(int(vsync)))
    if override is not None: env.update(RSX_VRR=override, TEST_VRR_OVERRIDE='1')
    if disabled: env['GT5P_NO_SETTINGS'] = '1'
    subprocess.run([str(exe), 'vrr-settings'], cwd=folder, env=env, timeout=10, check=True)
    if not disabled:   # the saved file reads back in the next process
        text = settings.read_text()
        assert f'vrr = {str(not file_value).lower()}\n' in text and f'vsync = {str(vsync).lower()}\n' in text
        env.update(TEST_VRR_FILE=str(int(not file_value)), TEST_VRR_EFFECTIVE=str(int(effective if override is not None else not file_value)))
        subprocess.run([str(exe), 'vrr-settings'], cwd=folder, env=env, timeout=10, check=True)
    print('vrr_' + case + ': passed')

for name, text, expected, override in (
    ('default', '', 0, None),
    ('set', 'trigger_deadzone=5\ntrigger_curve=2\nadaptive_triggers=true\ntrigger_rumble=true\nsdl_rumble=true\n', 5, None),
    ('invalid', 'trigger_deadzone=21\ntrigger_curve=3\nadaptive_triggers="yes"\n', 0, None),
    ('override', 'trigger_deadzone=5\ntrigger_curve=2\nadaptive_triggers=true\ntrigger_rumble=true\nsdl_rumble=true\n', 5, '10'),
):
    folder = root / ('controls_' + name); folder.mkdir()
    settings = folder / 'settings.toml'; settings.write_text('[input]\n' + text)
    env = os.environ.copy()
    for key in ('PAD_TRIGGER_DEADZONE','PAD_TRIGGER_CURVE','PAD_ADAPTIVE_TRIGGERS','PAD_TRIGGER_RUMBLE','PAD_SDL_RUMBLE','GT5P_NO_SETTINGS'):
        env.pop(key,None)
    if override is not None: env['PAD_TRIGGER_DEADZONE'] = override
    env.update(GT5P_SETTINGS=str(settings),TEST_CONTROLS_FILE=str(expected),TEST_CONTROLS_EFFECTIVE=override or str(expected))
    subprocess.run([str(exe),'controls-settings'],cwd=folder,env=env,timeout=10,check=True)
    saved = settings.read_text()
    assert 'trigger_deadzone = ' + str(expected) in saved and 'preload_indicator = true' in saved
    print('controls_' + name + ': passed')

for case, value, override, disabled, file_value, effective in (
    ('default', '', None, False, True, True),
    ('explicit_off', 'false', None, False, False, False),
    ('on', 'true', None, False, True, True),
    ('override_off', 'true', '0', False, True, False),
    ('override_on', 'false', '1', False, False, True),
    ('invalid', '"yes"', None, False, True, True),
    ('no_settings', 'true', '1', True, True, True),
):
    folder = root / ('warmup_' + case); folder.mkdir()
    settings = folder / 'settings.toml'
    settings.write_text('[video]\n' + ('shader_warmup = ' + value + '\n' if value else ''))
    env = os.environ.copy()
    for key in ('RSX_SHADER_WARMUP', 'GT5P_NO_SETTINGS'): env.pop(key, None)
    env.update(GT5P_SETTINGS=str(settings), TEST_WARMUP_FILE=str(int(file_value)), TEST_WARMUP_EFFECTIVE=str(int(effective)))
    if override is not None: env['RSX_SHADER_WARMUP'] = override
    if disabled: env['GT5P_NO_SETTINGS'] = '1'
    subprocess.run([str(exe), 'warmup-settings'], cwd=folder, env=env, timeout=10, check=True)
    if not disabled:
        assert ('shader_warmup = ' + str(not file_value).lower()) in settings.read_text()
    print('warmup_' + case + ': passed')

for case, text, override, disabled, file_value, effective in (
    ('default', '', None, False, True, True),
    ('off', 'false', None, False, False, False),
    ('override_on', 'false', '1', False, False, True),
    ('override_off', 'true', '0', False, True, False),
    ('invalid', '"yes"', None, False, True, True),
    ('no_settings', 'false', None, True, True, True),
):
    folder = root / ('pipeline_' + case); folder.mkdir()
    settings = folder / 'settings.toml'
    settings.write_text('[video]\n' + (f'pipeline_async = {text}\nrace_preload = {text}\n' if text else ''))
    env = os.environ.copy()
    for key in ('RSX_PSO_ASYNC', 'RSX_RACE_PREWARM', 'GT5P_NO_SETTINGS'):
        env.pop(key, None)
    env.update(GT5P_SETTINGS=str(settings), TEST_PIPELINE_FILE=str(int(file_value)), TEST_PIPELINE_EFFECTIVE=str(int(effective)))
    if override is not None:
        env['RSX_PSO_ASYNC'] = env['RSX_RACE_PREWARM'] = override
    if disabled:
        env['GT5P_NO_SETTINGS'] = '1'
    subprocess.run([str(exe), 'pipeline-settings'], cwd=folder, env=env, timeout=10, check=True)
    if not disabled:
        saved = settings.read_text()
        assert ('pipeline_async = ' + str(not file_value).lower()) in saved
        assert ('race_preload = ' + str(not file_value).lower()) in saved
    print('pipeline_' + case + ': passed')

for case in ("missing", "off", "force_on", "kill", "no_settings", "enabled", "hitch_off", "epoch", "fault", "hung", "failure", "race", "race_old", "race_long", "race_off"):
    folder = root / case
    folder.mkdir()
    settings = folder / "settings.toml"
    settings.write_text('[game]\nplayer_name = "Secret Driver"\n[wheel]\nrotation = 540\n[debug]\n' + ('' if case == 'missing' else
        'export_enabled = ' + ('false' if case in ('off', 'force_on') else 'true') + '\n'))
    env = os.environ.copy()
    for key in ('GT5P_DEBUG_EXPORT', 'GT5P_NO_SETTINGS', 'GT5P_HITCH_CAPTURE'):
        env.pop(key, None)
    env['GT5P_SETTINGS'] = str(settings)
    diagnostics = {'SPURS_PM_ARG64': '0', 'PS3_SC_CONTEXT': '1', 'GT5P_AUDIO_NATIVE': '0', 'RSX_FP_SOURCE_RANGE': '0', 'RSX_DEPTH_CLEAR_REUSE': '0', 'RSX_TEX3D': '0', 'RSX_PSO_HITCH_MS': '75', 'RSX_PSO_ASYNC': '1', 'RSX_SHADER_WARMUP_BACKGROUND': '1', 'RSX_RACE_PREWARM': '1', 'RSX_RACE_PREWARM_WAIT_MS': '2500',
                   'GT5P_STALL_MS': '350', 'GT5P_STALL_STACKS': '1', 'RSX_TEX_UPLOAD_KEEP': '240', 'RSX_SCISSORED_CLEAR': '0',
                   'RSX_PSO_RESIDENT_MAX': '2048', 'RSX_PSO_RECIPE_KEEP_DAYS': '21', 'AUDIO_HOTPLUG_POLL': '1', 'AUDIO_PEAK': '1', 'AUDIO_NONFINITE_SCRUB': '0', 'PS3_NO_AUDIO': '0'}
    env.update(diagnostics)
    env.update(RSX_TEST_ONLY_SWITCH='set by hand', PS3_USER_NAME='Secret Driver', SOMEONE_ELSES_TOKEN='abc123', GT5P_TEST_PATH=os.environ['USERPROFILE'] + '\\x')
    if case == 'hung': env['GT5P_DEBUG_SETTINGS'] = '0'
    if case == 'force_on': env['GT5P_DEBUG_EXPORT'] = '1'
    if case == 'kill': env['GT5P_DEBUG_EXPORT'] = '0'
    if case == 'no_settings': env['GT5P_NO_SETTINGS'] = '1'
    if case == 'hitch_off': env['GT5P_HITCH_CAPTURE'] = '0'
    if case == 'failure':
        (folder / 'logs').mkdir()
        (folder / 'logs/debug').write_text('block reports directory')
    mode = 'off' if case in ('missing', 'off', 'force_on', 'kill', 'no_settings') else case
    if case == 'hitch_off': mode = 'enabled'
    race = case.startswith('race')      # what the report has of the race: the video and the game's own replay
    if race:
        mode = 'epoch'; env['TEST_VIDEO_MB'] = '10'
        (folder / 'replay2.dat').write_bytes(b'r' * (15_000_000 if case == 'race_long' else 2_000_000))
        when = time.time() + (-60 if case == 'race_old' else 60); os.utime(folder / 'replay2.dat', (when, when))
        if case == 'race_off': env['GT5P_REPORT_REPLAY'] = '0'
    with (folder / 'forwarded-out.log').open('wb') as out, (folder / 'forwarded-err.log').open('wb') as err:
        subprocess.run([str(exe), mode], cwd=folder, env=env, stdout=out, stderr=err, timeout=20, check=True)
    archives = sorted((folder / 'logs/debug').glob('*.zip')) if case != 'failure' else []
    expected = 3 if mode == 'enabled' else 1 if race or case in ('epoch', 'fault', 'hung') else 0
    assert len(archives) == expected, (case, archives)
    for n, archive in enumerate(archives):
        with zipfile.ZipFile(archive) as z:
            assert z.testzip() is None
            names = set(z.namelist())
            if case == 'hung': names.discard('game-window.bmp')
            if race:
                want = {'last-seconds.mp4'} | ({'race-replay.dat'} if case == 'race' else set())
                assert names & {'last-seconds.mp4', 'race-replay.dat'} == want, (case, names)
                assert archive.stat().st_size < 24_100_000
                names -= want
            old = case == 'hung'   # GT5P_DEBUG_SETTINGS=0
            assert names == {'README.txt', 'report.txt', 'hitches.txt', 'stdout.log', 'stderr.log'} | (set() if old else {'gt5p_settings.toml'})
            report = z.read('report.txt')
            assert b'SOMEONE_ELSES_TOKEN' not in report and b'abc123' not in report and b'Secret Driver' not in report
            assert (b'RSX_TEST_ONLY_SWITCH=set by hand' in report) != old
            if not old:
                before, after = report.split(b'SWITCHES SINCE THEN')
                assert b'RSX_TEST_ONLY_SWITCH' in before and b'RSX_TEST_ONLY_SWITCH' not in after
                assert b'GT5P_TEST_PATH=%USERPROFILE%' in before
                assert b'RSX_PRESENT_SYNC=' in after   # what the file sets
                toml = z.read('gt5p_settings.toml')
                assert b'Secret Driver' not in toml and b'rotation = 540' in toml and b'export_enabled' in toml
            assert b'test snapshot marker' in report and b'test frame marker' in report
            for key, value in diagnostics.items():
                assert (key + '=' + value).encode() in report
            history = z.read('hitches.txt')
            assert history.count(b'=== frame 300 ') == (1 if case == 'enabled' and n < 2 else 0)
            if case == 'epoch': assert b'=== frame' not in history
            if case == 'fault': assert b'Snapshot interrupted' in report
            for stream in ('stdout', 'stderr'):
                log = z.read(stream + '.log')
                assert len(log) <= 2 * 1024 * 1024 + 100
                assert b'begin overwritten marker' not in log
                assert b'disabled interval marker' not in log
                if mode == 'enabled' and n == 2:
                    if stream == 'stdout': assert b'fresh capture marker' in log
                    assert b'export stdout tail' not in log
                else: assert ('export ' + stream + ' tail').encode() in log
    out = (folder / 'forwarded-out.log').read_bytes()
    err = (folder / 'forwarded-err.log').read_bytes()
    assert b'shutdown stdout tail' in out and b'shutdown stderr tail' in err
    if mode == 'off':
        assert b'disabled stdout marker' in out and b'disabled stderr marker' in err
    else:
        assert b'begin overwritten marker' in out and b'export stdout tail' in out
        assert b'begin overwritten marker' in err and b'export stderr tail' in err
        assert len(out) >= 3 * 1024 * 1024 and len(err) >= 3 * 1024 * 1024
    assert not list(folder.rglob('*.partial'))
    print(case + ': passed')
