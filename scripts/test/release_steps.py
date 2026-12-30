"""release.py and clean_build.py's two stages, with synthetic files: nothing is compiled, launched, tagged or sent.

    .venv/Scripts/python scripts/test/release_steps.py
"""
import contextlib
import io
import json
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/release'))
import clean_build  # noqa: E402
import release  # noqa: E402

checks = 0


def ok(cond, what):
    global checks
    checks += 1
    if not cond:
        sys.exit(f'FAIL: {what}')


def refused(fn, exc, words, what):
    try:
        fn()
    except exc as e:
        ok(words in str(e), f'{what}: said "{e}"')
    else:
        ok(False, f'{what}: accepted')


class Fake(release.Release):
    """The real plan and bookkeeping; the steps only note that they ran."""
    def __init__(self, tmp, fail=(), commit='a' * 40, patch_of=None):
        super().__init__({'out': str(tmp)}, '9.9.9', commit, False, patch_of)
        self.logs.mkdir(parents=True, exist_ok=True)
        self.fail, self.ran, self.spans = set(fail), [], {}

    def call(self, step):
        start = time.monotonic()
        with self.lock:
            self.ran.append(step)
        time.sleep(0.05)
        self.spans[step] = (start, time.monotonic())
        if step == 'report':
            self.zip().parent.mkdir(parents=True, exist_ok=True)
            self.zip().write_bytes(b'zip')
            return self.s_report(step)
        if step in self.fail:
            raise release.Failed('made to fail')


def quiet(fn, *a):
    with contextlib.redirect_stdout(io.StringIO()) as out:
        return fn(*a), out.getvalue()


def plan_and_resume(tmp):
    r = Fake(tmp / 'all')
    steps = [s for g in r.plan() for s in g]
    code, out = quiet(r.go)
    ok(code == 0 and sorted(r.ran) == sorted(steps), 'a clean run does every step once')
    ok('Ready.' in out and 'git tag v9.9.9' in out, 'the report gives the tag command instead of running it')
    at = steps.index
    ok(max(at('boot-104'), at('boot-211'), at('shaders')) < at('freeze') < min(at('play-104'), at('build-211')),
       'checks come before the freeze, training and final builds after it')
    ok(r.spans['scan'][0] < r.spans['gate'][1] and r.spans['gate'][0] < r.spans['scan'][1], 'scan runs beside the gate')
    races = {'boot-104', 'boot-211', 'play-104', 'play-211', 'gate'}
    compiles = {'gen-104', 'gen-211', 'build-104', 'build-211', 'bench'}
    ok(not any(races & set(g) and compiles & set(g) for g in r.plan()), 'no race runs beside a compile')

    r = Fake(tmp / 'resume', fail=['gen-211'])
    ok(quiet(r.go)[0] == 1 and 'boot-211' not in r.ran and 'play-104' not in r.ran, 'a failed step stops what follows')
    done = set(r.ran) - {'gen-211'}
    again = Fake(tmp / 'resume')
    ok(quiet(again.go)[0] == 0 and not done & set(again.ran) and again.ran[0] == 'gen-211', 'the next start goes on there')
    ok(json.loads(again.state_file.read_text())['steps']['gen-211']['status'] == 'done', 'and records it')

    r = Fake(tmp / 'killed')
    r.record('commit', status='done')
    r.record('prepare-104', status='running')      # the process was killed here
    quiet(r.go, 'prepare-104')
    ok(sorted(r.ran) == ['prepare-104', 'prepare-211'], 'a step that was running when the PC stopped is run again; --until stops')

    r = Fake(tmp / 'soft', fail=['scan'])
    code, out = quiet(r.go)
    ok(code == 1 and 'gate' in r.ran and 'NOT READY: scan' in out and 'git tag' not in out, 'a detection leaves it not ready')
    r = Fake(tmp / 'soft')
    r.record('scan', status='accepted', note='accepted: known')
    code, out = quiet(r.go)
    ok(code == 0 and r.ran == ['report'] and 'accepted: known' in out, 'an accepted scan is not run again and is reported')

    refused(lambda: Fake(tmp / 'soft', commit='a' * 8 + 'b' * 32), release.Failed, 'belongs to', 'another commit in the same folder')
    a, b = release.only_one(tmp), None
    refused(lambda: release.only_one(tmp), release.Failed, 'another release run', 'two runs at once')
    a.close()
    release.only_one(tmp).close()


def patch_of(tmp):
    """--patch-of: the profiles and gate results of the release before."""
    old = tmp / 'old'
    for e in ('104', '211'):
        (old / f'rc-{e}/pgo').mkdir(parents=True)
        (old / f'rc-{e}/pgo/x{e}.profdata').write_text('x')
    (old / 'gate').mkdir()
    scenes = json.loads((ROOT / 'config/release-gate-baseline.json').read_text())['scenes']
    for s in scenes.values():
        s['fps_mean'] = 59.5
    head = release.git('rev-parse', 'HEAD')
    (old / 'gate/last_gate_report.json').write_text(json.dumps({'timestamp': 't', 'scenes': scenes}))
    state = {'commit': head, 'steps': {s: {'status': 'done'} for s in ('build-104', 'build-211', 'gate')}}
    (old / 'state.json').write_text(json.dumps(state))

    r = Fake(tmp / 'new', commit=head, patch_of=old)
    steps = [s for g in r.plan() for s in g]
    ok(not [s for s in steps if s.startswith(('gen-', 'play-'))], 'no instrumented build and no training')
    ok({'shaders', 'boot-104', 'boot-211', 'gate', 'scan', 'defender'} <= set(steps), 'every check stays')
    ok(max(steps.index('build-104'), steps.index('build-211')) < steps.index('boot-104') < steps.index('gate'),
       'the boot races use the final engines')
    ok(not any(any(s.startswith(('boot', 'gate')) for s in g) and any(s.startswith(('build', 'bench')) for s in g) for g in r.plan()),
       'no race runs beside a compile')
    ok(r.patch_problems() == [] and r.profile('211').name == 'x211.profdata', 'a finished release can be leaned on')
    ref = json.loads(r.gate_reference().read_text())
    ok(ref['scenes']['monza_211']['fps_mean'] == 59.5 and ref['bb600']['combined_sha256'], 'the gate compares with its results')
    ok(quiet(r.go)[0] == 0 and Fake(tmp / 'new', commit=head).patch_of == old.resolve(), 'the next start remembers it')
    quiet(Fake(tmp / 'full').go, 'commit')
    refused(lambda: Fake(tmp / 'full', patch_of=old), release.Failed, 'started without', 'a switch in the middle')
    log = ('warning: r.c: function control flow change detected (hash mismatch) {} Hash = 1 up to 0 count discarded\n'
           'warning: no profile data available for function cold_one Hash = 2 up to 0 count discarded\n')
    ok(release.hot_without_profile(log.format('fplk_load')) == [], 'a cold function may differ from its profile')
    ok(release.hot_without_profile(log.format('render_frame_body_inner')) == ['render_frame_body_inner'], 'a hot one may not')
    a, b = tmp / 'lift-a', tmp / 'lift-b'
    for d, dash in ((a, b'\x97'), (b, b'\xe2\x80\x94')):
        d.mkdir()
        (d / 'f.cpp').write_bytes(b'/* x ' + dash + b' y */ r3 = 1;')
    ok(release.lift_differences(a, b) == [], 'a comment saved in another code page is the same lift')
    (b / 'h.cpp').write_bytes(b'void f() {\n        if (gt5p_x(ctx)) return; /* ppu_native_patch */\r\n  r3 = 1;\n}\n')
    (a / 'h.cpp').write_bytes(b'void f() {\r\n  r3 = 1;\r\n}\r\n')
    ok(release.lift_differences(a, b) == [], 'a new hook of our own is the same lift')
    (b / 'f.cpp').write_bytes(b'/* x y */ r3 = 2;')
    (b / 'g.cpp').write_bytes(b'')
    ok(release.lift_differences(a, b) == ['g.cpp', 'f.cpp'], 'changed and new lifted files are found')
    state['steps']['gate']['status'] = 'failed'
    (old / 'state.json').write_text(json.dumps(state))
    ok('not finished' in r.patch_problems()[0], 'an unfinished release is refused')
    (old / 'rc-104/pgo/x104.profdata').unlink()
    ok('0 profiles' in r.patch_problems()[0], 'a missing profile is refused')


def boot_verdict():
    out = 'MusicDecode at 41 s\nRaceStart 38.2 s after that\n'
    err = '[dxr] pass #1 1280x720\n'
    ok('race reached' in release.check_boot(out, err, 4, 'x'), 'a good boot passes')
    for o, e, n, words, what in (
            ('RaceStart not reached (log: x)\n', err, 4, 'not reached', 'no race'),
            (out + 'exited\n', err, 4, 'closed', 'an early exit'),
            (out, err + '[GT5P] EXCEPTION c0000005', 4, 'EXCEPTION', 'an exception'),
            (out, '[dxr] shader failed; falling back to Stage 1): x\n', 4, 'falling back', 'ray tracing that fell back (0.8.0)'),
            (out, '', 4, 'never ran', 'ray tracing that never ran'),
            (out, err, 0, 'no window', 'no shots')):
        refused(lambda: release.check_boot(o, e, n, 'x'), release.Failed, words, what)


def seeds(tmp):
    seed, root = tmp / 'seed', tmp / 'root'
    (seed / 'a').mkdir(parents=True)
    (seed / 'a/save').write_text('new')
    home = root / 'dev_hdd0/home'
    home.mkdir(parents=True)
    (home / 'old').write_text('x')
    release.restore_seed(seed, home, root)
    ok((home / 'a/save').is_file() and not (home / 'old').exists(), 'the test root gets the seed')
    refused(lambda: release.restore_seed(seed, tmp / 'elsewhere', root), release.Failed, 'must be inside', 'a folder outside the test root')
    empty = tmp / 'empty'
    empty.mkdir()
    refused(lambda: release.restore_seed(empty, home, root), release.Failed, 'not empty', 'an empty seed')
    player = tmp / 'Tourline 5 Save Data'
    (player / 'home').mkdir(parents=True)
    refused(lambda: release.restore_seed(seed, player / 'home', player), release.Failed, 'player save', 'a player save folder')


def prepared(tmp):
    """--from-prepared accepts exactly what --prepare-only left."""
    work = tmp / 'work'
    src = work / 'src'
    for f in ('input/EMAIN.ELF', 'generated/a.c', 'src/gen/n.cpp', 'analysis/spu/dump/s.bin', 'third_party/t.dll'):
        (src / f).parent.mkdir(parents=True, exist_ok=True)
        (src / f).write_text(f)
    (src / 'scripts').mkdir()
    (src / 'scripts/setup_runtime.py').write_text('')
    (src / 'tracked.c').write_text('1')
    git = lambda *a: subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'core.hooksPath=', *a],
                                    cwd=src, check=True, capture_output=True)
    git('init', '-q')
    git('add', 'tracked.c', 'scripts')
    git('commit', '-qm', 'x')
    check = lambda target='BCUS98114-v104', ref='HEAD': quiet(clean_build.check_prepared, work, target, ref, None)
    refused(check, ValueError, 'not made with --prepare-only', 'an unprepared folder')
    (work / clean_build.PREPARED).write_text(json.dumps(clean_build.prepared_state(work, 'BCUS98114-v104')))
    ok(len(check()[0]) == 40, 'an untouched folder is accepted')
    refused(lambda: check('BCUS98114-v211'), ValueError, 'target', 'the other target')
    for f, words in (('generated/a.c', 'generated'), ('input/EMAIN.ELF', 'elf'), ('third_party/t.dll', 'third_party'),
                     ('analysis/spu/dump/s.bin', 'spu'), ('src/gen/n.cpp', 'nids'), ('tracked.c', 'Tracked files')):
        before = (src / f).read_text()
        (src / f).write_text('changed')
        refused(check, ValueError, words, f'a changed {f}')
        (src / f).write_text(before)
    (src / 'generated/extra.c').write_text('')
    refused(check, ValueError, 'generated', 'an extra lifted file')
    (src / 'generated/extra.c').unlink()
    (src / 'tracked.c').write_text('2')
    git('commit', '-qam', 'y')
    refused(check, ValueError, 'commit', 'another commit checked out')


def main():
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as t:
        tmp = Path(t)
        for d, fn in (('p', plan_and_resume), ('o', patch_of), ('s', seeds), ('c', prepared)):
            (tmp / d).mkdir()
            fn(tmp / d)
        boot_verdict()
    ok(threading.active_count() == 1, 'no thread is left')
    print(f'PASS: {checks} checks')


if __name__ == '__main__':
    main()
