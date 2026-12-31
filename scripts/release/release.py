"""Run a release from a frozen commit to a tested, scanned ZIP. It never tags, pushes or publishes.

    .venv/Scripts/python scripts/release/release.py --ref HEAD             run, or go on where it stopped
    .venv/Scripts/python scripts/release/release.py --ref HEAD --status    show the steps and their times
    .venv/Scripts/python scripts/release/release.py --ref HEAD --until freeze     only the checks before the freeze

Everything goes into <out>/<version>-<commit>/, one folder per commit, so a
changed commit can never reuse an older one's files. state.json there records
each finished step; start the same command again after a failure and only the
steps that are not done run. Each step's output is in logs/<step>.log.

The steps, in order. Those on one line run at the same time:

  commit                     version, changelog, release notes, pushed, nothing changed
  prepare-104 prepare-211    clean clone, runtime and lift (clean_build.py --prepare-only)
  shaders tests-*            every ray tracing shader; launcher, settings and packaging tests, from the clean clone
  gen-104, boot-104          instrumented build (also the compile check), then a race on it with ray tracing on
  gen-211, boot-211          the same for 02.11
  freeze                     from here on the commit is final
  play-104, play-211         training races, then the profiles
  build-211, build-104       final builds in the prepared folders, and the ZIP
  bench defender             replay benchmark for the gate; Windows Defender on the ZIP
  gate scan                  release gate; VirusTotal (network only, so it does not disturb the gate)
  report                     size, SHA-256, step times and the commands left for you

Races never overlap a compile. A game step waits while another copy of the
game runs, and stops below 8 GiB of free commit or 15 GiB of free disk.

gate, scan and defender do not stop the others when they fail. The release then
ends as "not ready" until the step passes or is accepted with a reason:

    release.py --ref HEAD --accept scan "Webroot and VirIT, as in 0.8.1"

A small update can lean on the release before it:

    release.py --ref HEAD --patch-of D:/pt5-release/0.8.10-9fbf69bb

Both engines are then built with that release's profiles, so nothing is
compiled twice and no training races run; the boot races use the final engines.
The gate runs its new engines only and compares them with that release's gate
results. The lifted code must be the same, which prepare-* checks. A few functions may have changed since the profiles (PATCH_MAX_STALE),
none of them hot. Only for a release that does not touch the lift or hot code.
The choice is kept in state.json.

--rehearsal leaves out the checks on the notes and on what is pushed, to try
the process on an ordinary commit. Its folder ends in -rehearsal.

Private paths come from scratch/release.json (--config); docs/release-process.md
describes it. The VirusTotal key comes from vt_key_file there, or VT_API_KEY.
"""
import argparse
import ctypes
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = Path(__file__).resolve().parents[2]
PY = sys.executable
T104, T211 = 'BCUS98114-v104', 'BCUS98114-v211'
EXE = {'104': 'gt5.exe', '211': 'gt5_211.exe'}
TARGET = {'104': T104, '211': T211}
ROUTES = {'104': ('hsr,rome,monza', []), '211': ('hsr,rome,monza,carlist', [])}
TESTS = ('player_setup', 'launcher_saves_updates', 'player_package', 'pgo_target', 'vt_not_scanned',
         'recomplauncher_manifest', 'release_steps', 'switches_exist', 'debug_export_check',
         'script_patch', 'script_load', 'race_display', 'pit_stop', 'disc_iso', 'launcher_update', 'unzip', 'handover')
SOFT = ('gate', 'scan', 'defender')      # a failure waits for a decision; it does not stop the other steps
GAMES = ('gt5.exe', 'gt5_211.exe')
COMPILERS = ('clang-cl.exe', 'ninja.exe', 'lld-link.exe')
MIN_COMMIT_GB, MIN_DISK_GB = 8, 15
PATCH_MAX_STALE = 100      # functions changed since the profiles of --patch-of
BAD_LOG = re.compile(r'\[GT5P\] EXCEPTION|PSO FAIL|FATAL|falling back to Stage 1|device removed', re.I)


class Failed(Exception):
    pass


def free_commit_gb():
    class M(ctypes.Structure):
        _fields_ = [('len', ctypes.c_uint32), ('load', ctypes.c_uint32)] + [
            (n, ctypes.c_uint64) for n in ('phys', 'aphys', 'page', 'apage', 'virt', 'avirt', 'ext')]
    m = M()
    m.len = ctypes.sizeof(M)
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
    return m.apage / 2**30


def running(names):
    out = subprocess.run(['tasklist', '/FO', 'CSV', '/NH'], capture_output=True, text=True, errors='replace').stdout.lower()
    return sorted({n for n in names if f'"{n}"' in out})


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def git(*args, cwd=HERE, check=True):
    r = subprocess.run(['git', *args], cwd=cwd, capture_output=True, text=True, errors='replace')
    if check and r.returncode:
        raise Failed(f'git {" ".join(args)}: {r.stderr.strip()}')
    return r.stdout.strip() if check else r


def env_file(path):
    lines = Path(path).read_text(encoding='utf-8').splitlines()
    return dict(l.strip().split('=', 1) for l in lines if l.strip() and not l.startswith('#'))


class Release:
    def __init__(self, cfg, version, commit, rehearsal, patch_of=None):
        self.cfg, self.version, self.commit, self.rehearsal = cfg, version, commit, rehearsal
        self.dir = Path(cfg['out']) / f'{version}-{commit[:8]}{"-rehearsal" if rehearsal else ""}'
        self.logs = self.dir / 'logs'
        self.state_file = self.dir / 'state.json'
        self.lock = threading.Lock()
        self.state = {'version': version, 'commit': commit, 'steps': {}}
        if self.state_file.is_file():
            self.state = json.loads(self.state_file.read_text(encoding='utf-8'))
            if self.state['commit'] != commit:
                raise Failed(f'{self.state_file} belongs to {self.state["commit"]}')
        if patch_of:
            patch_of = str(Path(patch_of).resolve())
            if self.state['steps'] and self.state.get('patch_of') != patch_of:
                raise Failed('this release was started without --patch-of, or with another one')
            self.state['patch_of'] = patch_of
        self.patch_of = Path(self.state['patch_of']) if self.state.get('patch_of') else None

    # -- folders -------------------------------------------------------------
    def work(self, e):
        return self.dir / f'rc-{e}'

    def src(self, e):
        return self.work(e) / 'src'

    def training(self, e):
        return self.dir / f'training-{e}'

    def gen_exe(self, e):
        return self.training(e) / 'build_pgo_gen' / EXE[e]

    def profile(self, e):
        if self.patch_of:
            found = sorted((self.patch_of / f'rc-{e}/pgo').glob('*.profdata'))
            if len(found) != 1:
                raise Failed(f'{self.patch_of} has {len(found)} profiles for {e}, not one')
            return found[0]
        return self.training(e) / 'pgo' / EXE[e].replace('.exe', '.profdata')

    def max_stale(self):
        return PATCH_MAX_STALE if self.patch_of else 0

    def final_exe(self, e):
        return self.src(e) / 'build' / EXE[e]

    def zip(self):
        return self.work('104') / 'out' / f'project-tourline-5-v{self.version}-windows-x64.zip'

    # -- state ---------------------------------------------------------------
    def record(self, step, **what):
        with self.lock:
            self.state['steps'].setdefault(step, {}).update(what)
            tmp = self.state_file.with_suffix('.tmp')
            tmp.write_text(json.dumps(self.state, indent=1) + '\n', encoding='utf-8')
            os.replace(tmp, self.state_file)

    def status(self, step):
        return self.state['steps'].get(step, {}).get('status', '')

    def settled(self, step):
        return self.status(step) in ('done', 'accepted')

    # -- running commands ----------------------------------------------------
    def env(self, e=None, **more):
        """A clean environment: a developer shell's switches must not reach a build, a test or a race."""
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('PPU_', 'SPU_', 'GT5P_', 'RSX_', 'GCM_', 'PS3_', 'PAD_', 'LLVM_PROFILE', 'VT_'))}
        if e:
            env.update(GT5P_TARGET=TARGET[e], PS3RECOMP_DIR=str(self.work(e) / 'ps3recomp'),
                       GT5P_PGO_STAGE=str(self.training(e)))
        env.update({k: str(v) for k, v in more.items()})
        return env

    def run(self, step, *args, cwd=HERE, env=None):
        log = self.logs / f'{step}.log'
        with open(log, 'a', encoding='utf-8', errors='replace') as f:
            f.write(f'\n+ {" ".join(str(a) for a in args)}\n')
            f.flush()
            code = subprocess.call([str(a) for a in args], cwd=cwd, env=env or self.env(), stdout=f,
                                   stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        if code:
            raise Failed(f'exit code {code}; see {log}')

    def aside(self, path):
        """Move the leftovers of a failed try out of the way. Nothing is deleted."""
        if path.exists() and (path.is_file() or any(path.iterdir())):
            n = 1
            while (self.dir / f'failed-{n}-{path.name}').exists():
                n += 1
            path.rename(self.dir / f'failed-{n}-{path.name}')

    def game_ready(self, step):
        told = False
        while busy := running(GAMES + COMPILERS):
            if not told:
                say(f'{step}: waiting for {", ".join(busy)} to finish')
                told = True
            time.sleep(10)
        commit, disk = free_commit_gb(), shutil.disk_usage(self.dir).free / 2**30
        if commit < MIN_COMMIT_GB or disk < MIN_DISK_GB:
            raise Failed(f'{commit:.1f} GiB of free commit and {disk:.0f} GiB of free disk; '
                         f'a race needs {MIN_COMMIT_GB} and {MIN_DISK_GB}')

    # -- steps ---------------------------------------------------------------
    def s_commit(self, step):
        if self.rehearsal:
            return 'rehearsal: notes and push not checked'
        show = lambda f: git('show', f'{self.commit}:{f}', check=False)
        problems = []
        if not re.search(rf'^## \[{re.escape(self.version)}\]', show('CHANGELOG.md').stdout, re.M):
            problems.append(f'CHANGELOG.md has no entry for {self.version}')
        if show(f'docs/release-notes-{self.version}.md').returncode:
            problems.append(f'docs/release-notes-{self.version}.md is missing')
        if not git('branch', '-r', '--contains', self.commit):
            problems.append('the commit is not pushed')
        tag = git('rev-parse', '--verify', '--quiet', f'refs/tags/v{self.version}^{{commit}}', check=False).stdout.strip()
        if tag and tag != self.commit:
            problems.append(f'the tag v{self.version} already names {tag[:8]}')
        if self.patch_of:
            problems += self.patch_problems()
        if git('diff', '--name-only', self.commit, '--', 'scripts', 'config'):
            problems.append('scripts/ or config/ here differ from the commit: check it out first')
        stale = handler_list_problem(self.commit)
        if stale:
            problems.append(stale)
        if problems:
            raise Failed('; '.join(problems))
        return 'version, changelog, notes and push are in order'

    def patch_problems(self):
        """Why this commit cannot lean on the release in patch_of."""
        try:
            old = json.loads((self.patch_of / 'state.json').read_text(encoding='utf-8'))
            for e in TARGET:
                self.profile(e)
            self.gate_reference(write=False)
        except (OSError, ValueError, KeyError, Failed) as e:
            return [f'--patch-of {self.patch_of}: {e}']
        if not all(old['steps'].get(s, {}).get('status') in ('done', 'accepted') for s in ('build-104', 'build-211', 'gate')):
            return [f'--patch-of {self.patch_of}: that release was not finished']
        return []

    def gate_reference(self, write=True):
        """The release before this one's gate results, in the form of the gate's baseline file."""
        ref = json.loads((HERE / 'config/release-gate-baseline.json').read_text(encoding='utf-8'))
        old = json.loads((self.patch_of / 'gate/last_gate_report.json').read_text(encoding='utf-8'))
        if set(ref['scenes']) - set(old['scenes']):
            raise Failed('its gate did not race every scene')
        ref.update(scenes=old['scenes'], recorded_at=old['timestamp'], git_head=self.patch_of.name)
        path = self.dir / 'gate-reference.json'
        if write:
            path.write_text(json.dumps(ref, indent=1) + '\n', encoding='utf-8')
        return path

    def prepare(self, step, e):
        self.aside(self.work(e))
        self.run(step, PY, 'scripts/release/clean_build.py', '--target', TARGET[e], '--prepare-only', '--repo', HERE,
                 '--ref', self.commit, '--private', self.cfg[f'private_{e}'], '--work', self.work(e))
        if self.patch_of:
            other = lift_differences(self.patch_of / f'rc-{e}/src/generated', self.src(e) / 'generated')
            if other:
                raise Failed(f'the lift is not the one the profiles were made with ({len(other)} files, first {other[0]}): '
                             'start this release without --patch-of')
            return f'the same lifted code as in {self.patch_of.name}'

    def s_shaders(self, step):
        self.run(step, PY, 'scripts/test/rt_shaders.py', '--runtime', self.work('104') / 'ps3recomp', cwd=self.src('104'),
                 env=self.env('104'))

    def test(self, step, name):
        file = f'scripts/test/{name}.py'
        if not (self.src('104') / file).is_file():
            raise Failed(f'the commit has no {file}')
        (self.src('104') / 'scratch').mkdir(exist_ok=True)      # the tests work there; a clean clone has none
        self.run(step, PY, file, cwd=self.src('104'), env=self.env(PS3RECOMP_DIR=self.work('104') / 'ps3recomp'))

    def gen(self, step, e):
        self.run(step, PY, 'scripts/pgo/pgo.py', 'gen', '--jobs', self.cfg.get('jobs_gen', 2), cwd=self.src(e), env=self.env(e))

    def boot(self, step, e):
        """A race on the instrumented engine (--patch-of: the final one) with ray tracing on: 0.8.0 shipped a ray tracing shader that did not compile."""
        self.game_ready(step)
        game, tag = env_file(self.cfg[f'env_{e}']), f'release-boot-{e}'
        counts = self.dir / 'boot-counts'      # never into the training folder
        counts.mkdir(exist_ok=True)
        self.run(step, 'powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', 'scripts/test/gt5boot.ps1',
                 '-Tag', tag, '-Route', 'race', '-Settle', 20, '-Gap', 5, '-Exe', self.final_exe(e) if self.patch_of else self.gen_exe(e),
                 *[f'{k}={v}' for k, v in game.items()], 'RSX_RT=5',
                 f'LLVM_PROFILE_FILE={counts.as_posix()}/{e}-%p%c.profraw', cwd=self.src(e), env=self.env(e))
        pv = self.src(e) / 'scratch/pv'
        return check_boot((self.logs / f'{step}.log').read_text(encoding='utf-8', errors='replace'),
                          (pv / f'{tag}.err').read_text(encoding='utf-8', errors='replace'),
                          len(list(pv.glob(f'{tag}.menu*.png'))), pv)

    def s_freeze(self, step):
        return f'{self.commit} is final: a fix from here on is a new commit and a new run'

    def play(self, step, e):
        self.game_ready(step)
        raw = self.training(e) / 'pgo/profraw'
        for f in raw.glob('*.profraw'):      # a stopped try must not count twice
            self.aside(f)
        seed = self.cfg.get(f'save_seed_{e}')
        if seed:
            restore_seed(Path(seed[0]), Path(seed[1]), env_file(self.cfg[f'env_{e}'])['GT5P_ROOT'])
        pgo = [PY, 'scripts/pgo/pgo.py', '--game-env', self.cfg[f'env_{e}']]
        self.run(step, *pgo, 'play', '--routes', ROUTES[e][0], cwd=self.src(e), env=self.env(e))
        self.run(step, PY, 'scripts/pgo/pgo.py', 'merge', cwd=self.src(e), env=self.env(e))

    def s_build_211(self, step):
        self.build(step, '211', '--engine-only')

    def s_build_104(self, step):
        self.aside(self.zip())
        self.build(step, '104', '--build-211', self.src('211') / 'build', '--elf-211', self.src('211') / 'input/EMAIN.ELF',
                   '--profile-211', self.profile('211'))

    def build(self, step, e, *more):
        self.run(step, PY, 'scripts/release/clean_build.py', '--target', TARGET[e], '--from-prepared', '--repo', HERE,
                 '--ref', self.commit, '--private', self.cfg[f'private_{e}'], '--work', self.work(e),
                 '--jobs', self.cfg.get('jobs', 4), '--profile', self.profile(e), '--profile-max-stale', self.max_stale(), *more)
        if self.patch_of:
            hot = hot_without_profile((self.work(e) / 'build.log').read_text(encoding='utf-8', errors='replace'))
            if hot:                       # the gate would say so an hour later
                raise Failed(f'{", ".join(hot)} changed since the profiles of {self.patch_of.name}: too much for --patch-of, '
                             'run without it for fresh profiles')

    def s_bench(self, step):
        rt, build = self.work('104') / 'ps3recomp', self.src('104') / 'build'
        out = self.dir / 'bench'
        out.mkdir(exist_ok=True)
        libs = 'd3d12 dxgi dxguid d3dcompiler user32 gdi32 ws2_32 winmm advapi32 ole32 bcrypt'.split()
        inc = ' '.join(f'/I"{rt / d}"' for d in ('', 'include', 'libs/video', 'runtime/memory', 'runtime/ppu'))
        bat = out / 'bench.cmd'
        bat.write_text('@echo off\r\n'
                       'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\r\n'
                       f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /O2 /MD /EHsc {inc} "{self.src("104")}\\scripts\\bench\\rsx_replay_bench.cpp" '
                       f'/Fo:"{out}\\\\" /Fe:"{out}\\rsx_replay_bench.exe" "{build}\\ps3recomp\\ps3recomp_runtime.lib" '
                       + ' '.join(l + '.lib' for l in libs) + '\r\n')
        self.run(step, 'cmd', '/d', '/c', bat, cwd=out)
        for dll in ('SDL2.dll', 'dxcompiler.dll', 'dxil.dll'):
            shutil.copy2(build / dll, out / dll)

    def s_defender(self, step):
        exe = Path(os.environ.get('ProgramFiles', 'C:/Program Files')) / 'Windows Defender/MpCmdRun.exe'
        self.run(step, exe, '-Scan', '-ScanType', 3, '-File', self.zip(), '-DisableRemediation')

    def s_gate(self, step):
        self.game_ready(step)
        base = []
        if self.patch_of:
            base = ['--baseline-json', self.gate_reference()]
        elif self.cfg.get('baseline_104'):
            base = ['--baseline-exe', self.cfg['baseline_104'], '--baseline-exe211', self.cfg['baseline_211']]
        game = {k: v for k, v in env_file(self.cfg['env_104']).items() if not k.startswith('PAD_')}
        self.run(step, PY, 'scripts/test/release_gate.py', '--exe', self.final_exe('104'), '--exe211', self.final_exe('211'),
                 '--replay-bench', self.dir / 'bench/rsx_replay_bench.exe', '--pgo-log', self.work('104') / 'build.log',
                 '--max-pgo-stale', self.max_stale(), '--n', 3, *base, '--out-dir', self.dir / 'gate', env=self.env(**game))

    def s_scan(self, step):
        env = self.env()
        key = self.cfg.get('vt_key_file')
        if not key:
            if not os.environ.get('VT_API_KEY'):
                raise Failed('no VirusTotal key: set VT_API_KEY, or vt_key_file in the configuration')
            env['VT_API_KEY'] = os.environ['VT_API_KEY']
        self.run(step, PY, 'scripts/release/vt.py', 'scan', *(['--key-file', key] if key else []), self.zip(), env=env)

    def s_report(self, step):
        z = self.zip()
        text = [f'Project Tourline 5 v{self.version}, commit {self.commit}', f'{z}', f'{z.stat().st_size:,} bytes, SHA-256 {sha(z)}', '']
        text += self.table()
        open_ = [s for s in SOFT if not self.settled(s)]
        text += ['']
        if open_:
            text += [f'NOT READY: {", ".join(open_)} did not pass. Read the log, then fix it, or '
                     '--accept <step> "<reason>" if the user says so.']
        elif self.rehearsal:
            text += ['Rehearsal finished: do not publish this ZIP.']
        else:
            text += ['Ready. Nothing is tagged or published. On the user\'s go:',
                     f'  git tag v{self.version} {self.commit} && git push origin v{self.version}',
                     f'  gh release create v{self.version} "{z}" --title "Project Tourline 5 v{self.version}" '
                     f'--notes-file docs/release-notes-{self.version}.md']
        (self.dir / 'report.txt').write_text('\n'.join(text) + '\n', encoding='utf-8')
        print('\n'.join(text))
        if open_:
            raise Failed('not ready')

    def table(self):
        rows = []
        for step in [s for group in self.plan() for s in group]:
            s = self.state['steps'].get(step, {})
            t = f'{s["seconds"] / 60:6.1f} min' if s.get('seconds') is not None else ''
            rows.append(f'{step:<32}{s.get("status", "-"):<10}{t:>11}  {s.get("note", "")}'.rstrip())
        return rows

    def plan(self):
        if self.patch_of:
            return [['commit'], ['prepare-104', 'prepare-211'], ['shaders'] + [f'tests-{t}' for t in TESTS], ['freeze'],
                    ['build-211'], ['build-104'], ['bench', 'defender'], ['boot-104'], ['boot-211'], ['gate', 'scan'], ['report']]
        return [['commit'], ['prepare-104', 'prepare-211'], ['shaders'] + [f'tests-{t}' for t in TESTS],
                ['gen-104'], ['boot-104'], ['gen-211'], ['boot-211'], ['freeze'],
                ['play-104'], ['play-211'], ['build-211'], ['build-104'], ['bench', 'defender'], ['gate', 'scan'], ['report']]

    def call(self, step):
        own = getattr(self, 's_' + step.replace('-', '_'), None)
        if own:
            return own(step)
        name, arg = step.split('-', 1)
        return self.test(step, arg) if name == 'tests' else getattr(self, name)(step, arg)

    def one(self, step):
        """Run one step and record it. Returns whether the release may go on."""
        t = time.monotonic()
        self.record(step, status='running', started=dt.datetime.now().isoformat(timespec='seconds'), note='')
        say(f'{step}: started')
        try:
            note, status = self.call(step) or '', 'done'
        except Failed as e:
            note, status = str(e), 'failed'
        except Exception as e:      # recorded, so that the next start knows
            note, status = f'{type(e).__name__}: {e}', 'failed'
        seconds = round(time.monotonic() - t, 1)
        self.record(step, status=status, seconds=seconds, note=note)
        say(f'{step}: {status} after {seconds / 60:.1f} min{"; " + note if note else ""}')
        return status == 'done' or step in SOFT

    def go(self, until=None):
        for group in self.plan():
            todo = [s for s in group if not self.settled(s) or s == 'report']
            results = {}
            threads = [threading.Thread(target=lambda s=s: results.__setitem__(s, self.one(s))) for s in todo]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            if not all(results.values()):
                return 1
            if until in group:
                return 0
        return 0


def check_boot(out, err, shots, where):
    """The boot test's verdict from the driver's output, the game's log and the number of window shots."""
    if 'RaceStart ' not in out or not re.search(r'^RaceStart -?[\d.]+ s after that', out, re.M):
        raise Failed(f'the race was not reached; see {where}')
    if re.search(r'^exited\s*$', out, re.M):
        raise Failed(f'the game closed during the race; see {where}')
    bad = BAD_LOG.search(err)
    if bad:
        raise Failed(f'the game logged "{bad[0]}"; see {where}')
    if '[dxr] pass #' not in err:
        raise Failed(f'ray tracing never ran; see {where}')
    if not shots:
        raise Failed(f'no window shots; see {where}')
    return f'race reached with ray tracing on; look at the {shots} shots in {where}'


def lift_differences(a, b):
    """The files in which two lifts differ. Bytes above 127 are left out: a dash in a comment depends on the console.
    So are line endings (that step rewrites a file it hooks) and the lines of ppu_native_patch.py: a new hook changes one function, which the build counts as out of date
    (PATCH_MAX_STALE)."""
    names = [{p.relative_to(d).as_posix() for p in d.rglob('*') if p.is_file()} for d in (a, b)]
    if not names[0] or not names[1]:
        raise Failed(f'no lifted code in {a if not names[0] else b}')
    high = bytes(range(128, 256))
    text = lambda p: re.sub(rb'[^\n]*/\* ppu_native_patch \*/\n', b'', p.read_bytes().replace(b'\r\n', b'\n')).translate(None, high)
    same = lambda n: text(a / n) == text(b / n)
    return sorted(names[0] ^ names[1]) + sorted(n for n in names[0] & names[1] if not same(n))


def handler_list_problem(commit):
    """src/gen/ppu_hle_nids.cpp in the commit against the runtime here, in a second. The clean lift makes the
    same check six minutes in (0.8.5 stopped there: a new cell* function without the regenerated list)."""
    rt = Path(os.environ.get('PS3RECOMP_DIR') or HERE.parent / 'ps3recomp-tourline5')
    tool = rt / 'tools/gen_hle_nids.py'
    check = [PY, 'scripts/setup_runtime.py', '--check']
    if not tool.is_file() or subprocess.run(check, cwd=HERE, env={**os.environ, 'PS3RECOMP_DIR': str(rt)},
                                            capture_output=True).returncode:
        return None                      # no runtime here that is the commit's own: the lift will tell
    with tempfile.TemporaryDirectory() as d:
        out = Path(d) / 'nids.cpp'
        subprocess.run([PY, str(tool), '--all', '--out', str(out)], check=True, capture_output=True)
        want = out.read_text()
    have = git('show', f'{commit}:src/gen/ppu_hle_nids.cpp', check=False).stdout
    if have.replace('\r\n', '\n').strip() != want.strip():
        return 'src/gen/ppu_hle_nids.cpp is not what the runtime gives: run its tools/gen_hle_nids.py --all and commit it'
    return None


def restore_seed(seed, home, root):
    """Put the test root's saves back as the training expects them. Only inside the test root."""
    seed, home, root = seed.resolve(), home.resolve(), Path(root).resolve()
    if root not in home.parents or not seed.is_dir() or not any(seed.iterdir()):
        raise Failed(f'save seed {seed} -> {home}: the destination must be inside {root}, and the seed not empty')
    if 'save data' in str(home).lower():
        raise Failed(f'{home} looks like a player save folder')
    r = subprocess.run(['robocopy', str(seed), str(home), '/MIR', '/XJ', '/R:0', '/W:0', '/NFL', '/NDL', '/NJH', '/NJS', '/NP'],
                       capture_output=True)
    if r.returncode >= 8:
        raise Failed(f'restoring the save seed failed (robocopy {r.returncode})')


def say(msg):
    print(f'[{dt.datetime.now():%H:%M:%S}] {msg}', flush=True)


def only_one(folder):
    """A lock that Windows drops when this process ends, however it ends."""
    import msvcrt
    f = open(folder / 'release.lock', 'w')
    try:
        msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        raise Failed(f'another release run is using {folder}') from None
    return f


def hot_without_profile(build_log):
    """The functions the game spends its time in (the gate's list) that a build log names as not matching their profile."""
    sys.path.insert(0, str(HERE / 'scripts/test'))
    from release_gate import PGO_HOT_FUNCS
    names = re.findall(r"(?:hash mismatch\)|no profile data available for function)\s+'?([^'\s]+)", build_log, re.I)
    return sorted({n for n in names if any(h in n for h in PGO_HOT_FUNCS)})


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--ref', required=True, help='the commit to release')
    ap.add_argument('--config', type=Path, default=HERE / 'scratch/release.json')
    ap.add_argument('--status', action='store_true', help='show the steps and stop')
    ap.add_argument('--until', help='stop after this step (and those that run with it)')
    ap.add_argument('--accept', nargs=2, metavar=('STEP', 'REASON'), help=f'accept a failed {", ".join(SOFT)}: the user decides')
    ap.add_argument('--patch-of', type=Path, metavar='FOLDER', help="a small update: use this finished release's profiles and gate results")
    ap.add_argument('--rehearsal', action='store_true', help='try the process on a commit that is no release')
    a = ap.parse_args()
    cfg = json.loads(a.config.read_text(encoding='utf-8'))
    commit = git('rev-parse', '--verify', a.ref + '^{commit}')
    version = re.search(r'VERSION\s+(\d+\.\d+\.\d+)', git('show', f'{commit}:CMakeLists.txt'))[1]
    r = Release(cfg, version, commit, a.rehearsal, a.patch_of)
    if a.until and a.until not in [s for g in r.plan() for s in g]:
        raise Failed(f'no step is called {a.until}')
    if a.status:
        print(f'{r.dir}')
        print('\n'.join(r.table()))
        return 0
    r.logs.mkdir(parents=True, exist_ok=True)
    lock = only_one(r.dir)      # held until the process ends
    if a.accept:
        step, reason = a.accept
        if step not in SOFT or r.status(step) != 'failed' or not reason.strip():
            raise Failed(f'only a failed {", ".join(SOFT)} can be accepted, with a reason')
        r.record(step, status='accepted', note=f'accepted: {reason.strip()}')
    say(f'v{version} from {commit[:8]} in {r.dir}')
    code = r.go(a.until)
    lock.close()
    return code


if __name__ == '__main__':
    try:
        sys.exit(main())
    except Failed as e:
        sys.exit(f'release.py: {e}')
