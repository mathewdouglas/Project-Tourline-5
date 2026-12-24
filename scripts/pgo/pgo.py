"""Profile-guided (PGO) builds of gt5.exe with clang-cl's IR instrumentation.

They live beside the normal build/, in build_pgo_gen/ and build_pgo_use/,
configured like build/ (target, runtime, GT5P_* options) plus a compiler
launcher (scripts/pgo/pgocc.py) that adds the profile flags. Ordinary build/
also uses a local profile by default; ab explicitly disables it for its baseline.
A profile comes from running the game, so it is derived data like the
lift: it stays in scratch/pgo/ and is never committed.

    pgo.py gen [--jobs 2]        instrumented build: build_pgo_gen/gt5.exe
    pgo.py play [--runs 1] [--routes hsr,rome,eiger,carlist,monza] [NAME=VALUE ...]
                                 selected routes (High Speed Ring by default:
                                 boot, menus, car list, loading and racing)
                                 on the instrumented
                                 build; counts go to scratch/pgo/profraw/ while
                                 it runs (continuous mode), so the scripted kill
                                 loses nothing
    pgo.py merge                 scratch/pgo/profraw/*.profraw -> scratch/pgo/gt5.profdata
    pgo.py use [--jobs 4]        optimised build: build_pgo_use/gt5.exe
    pgo.py ab [--rounds 4] [--route hsr|rome|eiger|carlist|monza]
                               frame/CPU tests alternating build/gt5.exe and
                                 build_pgo_use/gt5.exe (after bringing build/
                                 up to date), with a paired summary
    pgo.py clean-gen             delete build_pgo_gen/ (about 3 GB) once the
                                 profile is merged
    pgo.py verify                print the target, paths and identities; build nothing

Each target has its own files. The target is the checkout's (GT5P_TARGET or
input/target). 01.04 (BCUS98114-v104) keeps the paths above. Any other target
uses scratch/pgo/<target>/, build_pgo_{gen,use}_<target>/ and its own exe name, and
is stricter: input/EMAIN.ELF must match config/pt5-player.json, build/ must be that
target's non-PGO build (ab measures it as it is and never rebuilds it), and a
profile needs the provenance file merge writes beside it (<profile>.json). A
profile, raw-count folder or build/ of another target is refused.
--game-env FILE (before the command): NAME=VALUE lines for every game run, for a
target whose game data is elsewhere (GT5P_ROOT, PS3_VFS_ROOT, GT5P_GAME_DIR).

A profile fits the sources and the lift it was made from. After a re-lift or a
source change, a stale profile still builds (changed functions just get no
counts); `use` prints how many functions no longer match.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
from target import NAME as TARGET, TARGET as TARGET_CONFIG, EXE_NAME  # noqa: E402
import provenance  # noqa: E402

DEFAULT = TARGET == 'BCUS98114-v104'
PGO = ROOT / 'scratch' / 'pgo' if DEFAULT else ROOT / 'scratch' / 'pgo' / TARGET
NORMAL = ROOT / 'build'
BUILD = {m: ROOT / (f'build_pgo_{m}' if DEFAULT else f'build_pgo_{m}_{TARGET}') for m in ('gen', 'use')}
# GT5P_PGO_STAGE=<dir>: profile, raw counts and both PGO build folders under <dir> instead of
# scratch/pgo and build_pgo_*: a candidate that leaves the default profile and builds alone.
STAGE = os.environ.get('GT5P_PGO_STAGE')
if STAGE:
    PGO = Path(STAGE) / 'pgo'
    BUILD = {m: Path(STAGE) / f'build_pgo_{m}' for m in ('gen', 'use')}
# GT5P_PGO_MAP=1: the optimised link also writes <build>/gt5.map (same link, so it matches the exe).
MAP = os.environ.get('GT5P_PGO_MAP', '0') not in ('', '0')
EXE = f'{EXE_NAME}.exe'
PROFILE = PGO / f'{EXE_NAME}.profdata'
GAME_ENV = []
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
LLVM = Path(r'C:\Program Files\LLVM\bin')
CACHE_KEYS = re.compile(r'^(GT5P_[A-Z0-9_]+|PS3RECOMP_DIR|PS3RECOMP_RSX_VULKAN|PT5_[A-Z0-9_]+|'
                        r'CMAKE_BUILD_TYPE|CMAKE_(C|CXX)_COMPILER):(BOOL|STRING|PATH|FILEPATH|UNINITIALIZED)=(.*)$')


def say(msg):
    print('[pgo]', msg, flush=True)


def normal_settings():
    cache = NORMAL / 'CMakeCache.txt'
    if not cache.is_file():
        sys.exit(f'[pgo] no {cache}: build the normal way first (scripts\\build.cmd -DGT5P_TARGET=...)')
    check_normal(cache.read_text(errors='replace'))
    out = []
    for line in cache.read_text(errors='replace').splitlines():
        m = CACHE_KEYS.match(line)
        if m:
            out.append(f'-D{m.group(1)}={m.group(4)}')
    return out


def check_normal(cache):
    """build/ must belong to this target, and for a target other than 01.04 be unprofiled."""
    found = re.search(r'^GT5P_TARGET:\w+=(.*)$', cache, re.M)
    if found and found[1].strip() != TARGET:
        sys.exit(f'[pgo] build/ is {found[1]}, not {TARGET}: use a checkout of that target')
    if not DEFAULT:
        if not found:
            sys.exit('[pgo] build/ does not say which target it is')
        if re.search(r'^CMAKE_(C|CXX)_COMPILER_LAUNCHER:\w+=.+$', cache, re.M):
            sys.exit('[pgo] build/ uses a compiler launcher: it is not a plain control')


def check_identity():
    if not DEFAULT:
        provenance.check_elf(ROOT, TARGET)


def run_bat(path, lines, log):
    path.write_text('@echo off\r\n' + '\r\n'.join(lines) + '\r\n')
    with open(log, 'w', encoding='utf-8', errors='replace') as f:
        return subprocess.call(['cmd', '/c', str(path)], stdout=f, stderr=subprocess.STDOUT)


def build(mode, arg, jobs):
    d = BUILD[mode]
    d.mkdir(parents=True, exist_ok=True)
    launcher = f'{sys.executable};{ROOT / "scripts/pgo/pgocc.py"};{mode};{arg}'.replace('\\', '/')
    defs = ' '.join(f'"{x}"' for x in normal_settings())
    lines = [f'set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"',
             f'call "{VCVARS}" >nul', 'if errorlevel 1 exit /b 1']
    # Refresh normal-build options even when the profile directory is the same:
    # a reused PGO cache may still contain options from an older experiment.
    # A changed profile path in the launcher also makes Ninja rebuild objects.
    lines.append(f'cmake -S "{ROOT}" -B "{d}" -G Ninja {defs} '
                 f'"-DCMAKE_C_COMPILER_LAUNCHER={launcher}" "-DCMAKE_CXX_COMPILER_LAUNCHER={launcher}" || exit /b 1')
    if mode == 'gen':
        # The instrumented objects ask for clang's profile runtime, built /MT
        # (libcmt); the game is /MD.
        res = subprocess.run([str(LLVM / 'clang-cl.exe'), '--print-resource-dir'], capture_output=True,
                             text=True).stdout.strip()
        lib = Path(res) / 'lib' / 'windows'
        if not (lib / 'clang_rt.profile-x86_64.lib').is_file():
            sys.exit(f'[pgo] no clang_rt.profile-x86_64.lib under {lib}')
        lines.append(f'set "_LINK_=/LIBPATH:"{lib}" /NODEFAULTLIB:libcmt.lib"')
    elif MAP:
        lines.append(f'set "_LINK_=/MAP:{d / EXE_NAME}.map"')
    else:
        lines.append('set _LINK_=')
    lines.append(f'cmake --build "{d}" --target gt5p --parallel {jobs} || exit /b 1')
    say(f'building {d.name} ({jobs} jobs); log {d / "pgo_build.log"}')
    code = run_bat(d / 'pgo_build.bat', lines, d / 'pgo_build.log')
    if code:
        log = (d / 'pgo_build.log').read_text(errors='replace').splitlines()
        for l in [l for l in log if ' error' in l or 'error:' in l][:20] or log[-20:]:
            print('   ', l)
        sys.exit(f'[pgo] build in {d} failed')
    (d / 'pgo.arg').write_text(arg)
    exe = d / EXE
    if not exe.is_file():
        sys.exit(f'[pgo] no {exe}')
    say(f'built {exe}')
    return d


# Checked by window shots on 2.11 (docs/pgo.md): High Speed Ring, Rome, Monza with car 37, the car list (Zonda R).
V211_ROUTES = {'hsr': ('race', ()), 'rome': ('race', ('-Tab', '2')),
               'monza': ('race', ('-Tab', '1', '-Track', '2', '-Car', '37')),
               'carlist': ('carlist', ('-ShotsFrom', 'CarList'))}
ROUTES = {
    'hsr': ('race', ()),
    'rome': ('race', ('-Tab', '2')),
    'eiger': ('race', ('-Track', '6')),
    'carlist': ('carlist', ('-ShotsFrom', 'CarList')),
    # Monza with a premium field (McLaren, car 37): the 25-30 s after the start
    # where recording and replay of 3,000-4,000 draws a frame are the limit,
    # paths the other routes barely reach (progress-gt5.md, 2026-11-26).
    'monza': ('race', ('-Tab', '1', '-Track', '2', '-Car', '37')),
}
if not DEFAULT:
    # Track and car indices belong to an executable's menus: only routes checked on this target.
    ROUTES = {'BCUS98114-v211': V211_ROUTES}.get(TARGET, {})
ROUTE_NAMES = ','.join(ROUTES)


def gt5boot(tag, exe, extra=(), frame_test=True, settle=40, route='hsr', cpu=False):
    destination, navigation = ROUTES[route]
    args = ['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(ROOT / 'scripts/test/gt5boot.ps1'),
            '-Tag', tag, '-Route', destination, '-Settle', str(settle), '-Exe', str(exe)]
    if frame_test:
        args.append('-FrameTest')
    if cpu:
        args.append('-Cpu')
    args += list(navigation)
    if not DEFAULT and TARGET_CONFIG.get('screen_files'):
        args.append('PAD_MILESTONE_FILES=' + TARGET_CONFIG['screen_files'])
    args += GAME_ENV
    args += list(extra)
    process = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, errors='replace')
    out = process.stdout + ('\n' + process.stderr if process.stderr else '')
    (ROOT / 'scratch/pv' / f'{tag}.run.txt').write_text(out)
    if process.returncode:
        sys.exit(f'[pgo] {tag}: test driver exited {process.returncode}; see scratch/pv/{tag}.run.txt')
    return out


POST_LIFT = ('spin_patch.py', 'ppu_native_patch.py', 'ui_mask_patch.py', 'script_error_patch.py', 'guest_eh_patch.py', 'spu_native_patch.py', 'spu_regpromo.py', 'spu_region.py', 'spu_ib_direct.py', 'spu_w6_merge.py', 'spu_selfloop.py', 'spu_pm_chain.py')


def check_lift():
    """Refuse a generated/ that misses a required post-lift step: a profile of
    it would not fit a release build, whose lift applies them all."""
    bad = []
    for s in POST_LIFT:
        out = subprocess.run([sys.executable, str(ROOT / 'scripts' / s), '--check'], cwd=ROOT,
                             capture_output=True, text=True, errors='replace').stdout
        bad += [f'{s}: {l.strip()}' for l in out.splitlines()
                if 'NOT patched' in l or 'needs patching' in l or 'not listed' in l]
    if bad:
        print('\n'.join('    ' + l for l in bad[:20]))
        sys.exit('[pgo] generated/ is missing post-lift steps (above): run them first (AGENTS.md, Tools)')


def cmd_gen(a):
    check_identity()
    check_lift()
    (PGO / 'profraw').mkdir(parents=True, exist_ok=True)
    provenance.mark_raw(PGO / 'profraw', TARGET)
    build('gen', str(PGO / 'profraw').replace('\\', '/'), a.jobs)
    say('next: scripts/pgo/pgo.py play')


def cmd_play(a):
    exe = BUILD['gen'] / EXE
    if not exe.is_file():
        sys.exit(f'[pgo] no {exe}: run gen first')
    raw = PGO / 'profraw'
    provenance.check_raw(raw, TARGET)
    raw.mkdir(parents=True, exist_ok=True)
    # %p: a file per run; %c: continuous mode, counts written while it runs.
    env = [f'LLVM_PROFILE_FILE={raw.as_posix()}/{EXE_NAME}-%p%c.profraw'] + a.vars
    routes = a.routes.split(',')
    if not routes or any(route not in ROUTES for route in routes):
        sys.exit(f'[pgo] --routes must be comma-separated {ROUTE_NAMES}')
    for i in range(a.runs):
        for route in routes:
            out = gt5boot(f'pgo-play-{route}{i + 1}', exe, env, settle=a.settle, route=route)
            if 'FrameTest: frames ' not in out:
                sys.exit(f'[pgo] {route} did not finish its training route; see scratch/pv/pgo-play-{route}{i + 1}.run.txt')
            say(f'run {i + 1} {route}: ' + ' | '.join(l for l in out.splitlines() if 'FrameTest' in l or 'RaceStart' in l))
    files = sorted(raw.glob('*.profraw'))
    say(f'{len(files)} profile file(s), {sum(f.stat().st_size for f in files) >> 20} MB; next: pgo.py merge')


def cmd_merge(a):
    files = sorted((PGO / 'profraw').glob('*.profraw'))
    if not files:
        sys.exit(f'[pgo] no profiles in {PGO / "profraw"}: run play first')
    provenance.check_raw(PGO / 'profraw', TARGET)
    check_identity()
    out = PROFILE
    subprocess.run([str(LLVM / 'llvm-profdata.exe'), 'merge', '-o', str(out)] + [str(f) for f in files], check=True)
    provenance.write(out, ROOT, TARGET, files)
    say(f'merged {len(files)} run(s) into {out} ({out.stat().st_size >> 20} MB); next: pgo.py use')


def profile_fit(log):
    """(changed functions that lost counts, functions the profile has no record of) in a build log."""
    lines = log.splitlines()
    stale = sum(1 for l in lines if 'hash mismatch' in l and 'up to 0 count discarded' not in l)
    missing = sum(1 for l in lines if 'no profile data available for function' in l)
    return stale, missing


def cmd_use(a):
    prof = Path(a.profile) if a.profile else PROFILE
    if not prof.is_file():
        sys.exit(f'[pgo] no profile at {prof}: run merge first')
    provenance.check_profile(prof, TARGET, required=not DEFAULT)
    check_identity()
    check_lift()
    # A copy named by content: a new profile is a new path, so ninja rebuilds.
    digest = hashlib.sha256(prof.read_bytes()).hexdigest()[:12]
    use = PGO / 'use' / f'{EXE_NAME}-{digest}.profdata'
    use.parent.mkdir(parents=True, exist_ok=True)
    if not use.is_file():
        shutil.copyfile(prof, use)
    d = build('use', str(use).replace('\\', '/'), a.jobs)
    log = (d / 'pgo_build.log').read_text(errors='replace')
    stale, missing = profile_fit(log)
    say(f'in what this build compiled: {stale} function(s) the profile no longer fits, '
        f'{missing} it has no record of')
    say('next: scripts/pgo/pgo.py ab')


FRAMES = re.compile(r'frames (\d+) over [\d.]+ s: ([\d.]+) FPS; interval median ([\d.]+) ms, p99 ([\d.]+) ms.*?'
                    r'late \(>20 ms\) ([\d.]+)%; walk ([\d.]+) ms/frame')


def rebuild_normal(a):
    say('bringing build/ up to date (same sources as the PGO build)')
    if run_bat(PGO / 'normal_build.bat', [f'set "CMAKE_BUILD_PARALLEL_LEVEL={a.jobs}"',
               f'call "{ROOT / "scripts/build.cmd"}" -DGT5P_PGO_AUTO=OFF || exit /b 1'], PGO / 'normal_build.log'):
        sys.exit(f'[pgo] normal build failed: {PGO / "normal_build.log"}')


def cmd_ab(a):
    pgo_exe = BUILD['use'] / EXE
    if not pgo_exe.is_file():
        sys.exit(f'[pgo] no {pgo_exe}: run use first')
    if DEFAULT:
        rebuild_normal(a)
    else:
        # Never rebuilt: the control is the build whose settings the profile builds copied.
        normal_settings()
        if not (NORMAL / EXE).is_file():
            sys.exit(f'[pgo] no {NORMAL / EXE}')
    sides = {'A': NORMAL / EXE, 'B': pgo_exe}
    res = {'A': [], 'B': []}
    for r in range(a.rounds):
        order = 'AB' if r % 2 == 0 else 'BA'   # alternate, so drift falls on both sides
        for s in order:
            tag = f'pgoab-{a.route}-{s}{r + 1}'
            launch_ms = time.time_ns() // 1_000_000
            out = gt5boot(tag, sides[s], settle=a.settle, route=a.route, cpu=True)
            # A failed route must not reuse a previous run's files with this tag.
            m = FRAMES.search(out)
            if not m:
                say(f'{tag}: no frame test result (see scratch/pv/{tag}.run.txt)')
                res[s].append(None)
                continue
            v = dict(fps=float(m[2]), median=float(m[3]), p99=float(m[4]), late=float(m[5]), walk=float(m[6]))
            cpu_file = ROOT / 'scratch/pv' / f'{tag}.cpu.json'
            frame_file = ROOT / 'scratch/pv' / f'{tag}.frames.json'
            if not cpu_file.is_file() or not frame_file.is_file():
                sys.exit(f'[pgo] {tag}: missing CPU/frame measurement')
            cpu, frames = json.loads(cpu_file.read_text()), json.loads(frame_file.read_text())
            if (cpu['sample_start_ms'] < launch_ms or
                cpu['sample_start_ms'] != frames['sample_start_ms'] or
                cpu['sample_end_ms'] != frames['sample_end_ms']):
                sys.exit(f'[pgo] {tag}: stale or mismatched CPU/frame window')
            v['cpu_ms_frame'] = 1000 * cpu['process_cpu_seconds'] / (frames['frames'] - 1)
            v['cpu_cores'] = cpu['process_cpu_seconds'] / cpu['seconds']
            res[s].append(v)
            say(f'{tag} ({"normal" if s == "A" else "PGO"}): {v["fps"]:.1f} FPS, late {v["late"]:.1f}%, '
                f'p99 {v["p99"]:.1f} ms, walk {v["walk"]:.2f} ms, '
                f'CPU {v["cpu_ms_frame"]:.2f} ms/frame ({v["cpu_cores"]:.2f} cores)')
    pairs = [(x, y) for x, y in zip(res['A'], res['B']) if x and y]
    if not pairs:
        sys.exit('[pgo] no complete rounds')
    lines = ['| | normal | PGO | PGO - normal (mean of rounds) | rounds PGO better |', '|---|---|---|---|---|']
    for k, better in (('fps', 1), ('late', -1), ('p99', -1), ('walk', -1), ('cpu_ms_frame', -1), ('cpu_cores', -1)):
        A = [p[0][k] for p in pairs]; B = [p[1][k] for p in pairs]
        diff = [b - x for x, b in zip(A, B)]
        wins = sum(1 for d in diff if d * better > 0)
        lines.append(f'| {k} | {statistics.mean(A):.2f} | {statistics.mean(B):.2f} | '
                     f'{statistics.mean(diff):+.2f} ({statistics.mean(diff) / statistics.mean(A) * 100:+.1f}%) | '
                     f'{wins} of {len(pairs)} |')
    table = '\n'.join(lines)
    (PGO / 'ab.txt').write_text(table + '\n')
    (PGO / f'ab-{a.route}.txt').write_text(table + '\n')
    print(table)


def cmd_clean_gen(a):
    d = BUILD['gen']
    if d.is_dir():
        shutil.rmtree(d)
        say(f'removed {d}')


def cmd_verify(a):
    check_identity()
    normal_settings()
    prof = provenance.check_profile(PROFILE, TARGET, required=not DEFAULT) if PROFILE.is_file() else None
    print(json.dumps({'target': TARGET, 'exe': EXE, 'profile': str(PROFILE), 'profraw': str(PGO / 'profraw'),
                      'builds': {k: str(v) for k, v in BUILD.items()}, 'normal': str(NORMAL),
                      'routes': list(ROUTES), 'profile_provenance': prof}, indent=1))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--game-env', type=Path, help='file of NAME=VALUE lines for the game runs')
    sub = p.add_subparsers(dest='cmd', required=True)
    g = sub.add_parser('gen'); g.add_argument('--jobs', type=int, default=2); g.set_defaults(fn=cmd_gen)
    g = sub.add_parser('play'); g.add_argument('--runs', type=int, default=1); g.add_argument('--settle', type=int, default=60)
    g.add_argument('--routes', default='hsr', help=f'comma-separated {ROUTE_NAMES}')
    g.add_argument('vars', nargs='*', help='NAME=VALUE for the game'); g.set_defaults(fn=cmd_play)
    g = sub.add_parser('merge'); g.set_defaults(fn=cmd_merge)
    g = sub.add_parser('use'); g.add_argument('--jobs', type=int, default=4); g.add_argument('--profile')
    g.set_defaults(fn=cmd_use)
    g = sub.add_parser('ab'); g.add_argument('--rounds', type=int, default=4); g.add_argument('--settle', type=int, default=40)
    g.add_argument('--route', choices=ROUTES, default='hsr')
    g.add_argument('--jobs', type=int, default=4); g.set_defaults(fn=cmd_ab)
    g = sub.add_parser('verify'); g.set_defaults(fn=cmd_verify)
    g = sub.add_parser('clean-gen'); g.set_defaults(fn=cmd_clean_gen)
    a = p.parse_args()
    if a.game_env:
        GAME_ENV[:] = [x.strip() for x in a.game_env.read_text(encoding='utf-8').splitlines()
                       if x.strip() and not x.startswith('#')]
    a.fn(a)


if __name__ == '__main__':
    main()
