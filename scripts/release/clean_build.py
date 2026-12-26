"""Build the player ZIP from a fresh clone of a release tag, with only explicit private inputs.

Nothing from a development checkout's ignored folders (generated/, build/,
third_party/, shadercache/, gamedata/) is reused. The work folder gets:

  src/        a fresh clone of the repository at --ref (default v<version>)
  ps3recomp/  the pinned runtime plus this commit's patch (scripts/setup_runtime.py)
  out/        the player ZIP

Private inputs, copied from --private (a folder laid out like a checkout):
input/EMAIN.ELF (input/v211/EMAIN.ELF for 2.11) and the captured SPU images
under analysis/spu/dump and analysis/spu/taskdump, as listed in the selected
target's tracked workload table. Third-party DLLs come from pinned downloads
(get_dxc.py, get_ffmpeg.ps1, get_sdl2.ps1). The lift and build follow the
README. The run fails if the lift changes a tracked file, so the release is
reproducible from the tag.

    python scripts/release/clean_build.py --private C:/path/to/dev/checkout --work C:/pt5-release/0.1.0

With --profile, or the private checkout's default 01.04 profile when present,
the build is profile-guided (docs/pgo.md; --no-profile opts out): every compile goes
through the tag's scripts/pgo/pgocc.py with that profile, which is one more
private input. Make it from the same sources as the tag (pgo.py gen, play,
merge in a development checkout at the tag, with every post-lift step applied).
The build log is checked: the run fails if any function with counts changed
(--profile-max-stale) or if more than 2000 compiled functions have no record
(--profile-max-missing). release.ini records the profile's SHA-256.

    python scripts/release/clean_build.py --private C:/dev --work C:/pt5-release/0.1.4 \
        --profile C:/dev/scratch/pgo/gt5.profdata

Two stages in one work folder, so nothing is lifted or compiled twice:

    clean_build.py --private P --work W --prepare-only      clone, runtime, inputs, lift; configures build/
    (pgo.py gen, play and merge in W/src, GT5P_PGO_STAGE outside W)
    clean_build.py --private P --work W --from-prepared --profile X.profdata

--prepare-only records what it made in W/prepared.json. --from-prepared refuses
the folder unless the commit, target, ELF, SPU captures, runtime, third-party
files and generated/ are still exactly that, then goes on at the compile. It
may be repeated after a failed compile with the same profile.

It never launches the game, pushes, tags or publishes.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(HERE / 'scripts/pgo'))
import provenance  # noqa: E402

VC_REDIST = Path('C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Redist/MSVC')
CLANG = 'C:/Program Files/LLVM/bin/clang-cl.exe'


def run(*args, cwd, env=None):
    print('+', ' '.join(str(a) for a in args), flush=True)
    subprocess.run([str(a) for a in args], cwd=cwd, env=env, check=True)


def copy(source, dest):
    source = Path(source)
    if not source.is_file() or source.is_symlink():
        raise ValueError(f'Missing private input or unexpected link: {source}')
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, dest)


def check_spu_inputs(src, private, target_config):
    # The lifter writes each capture name in the registered image's comment.
    # Use the checked-out ref's table so an incomplete private bundle fails
    # before runtime preparation, downloads and the full lift.
    registry = target_config.get('spu_registry')
    if not registry or not (src / registry).is_file():
        return
    table = (src / registry).read_text(encoding='utf-8')
    captures = re.findall(r'/\* (task ELF )?(spujob_[0-9A-Fa-f]+_[0-9]+\.bin)\b', table)
    missing = []
    for task, name in captures:
        folder = 'taskdump' if task else 'dump'
        relative = Path('analysis/spu') / folder / name
        path = private / relative
        if not path.is_file() or path.is_symlink():
            missing.append(relative.as_posix())
    if missing:
        raise ValueError(f'Private SPU captures missing or linked under {private} '
                         f'(required by {registry}):\n' + '\n'.join(missing))


def file_sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def tree_sha(folder):
    h = hashlib.sha256()
    for p in sorted(folder.rglob('*')):
        if p.is_file():
            h.update(p.relative_to(folder).as_posix().encode() + b'\0')
            h.update(file_sha(p).encode())
    return h.hexdigest()


PREPARED = 'prepared.json'


def prepared_state(work, target):
    """What a prepared work folder holds, by content: everything the compile reads besides tracked files."""
    src = work / 'src'
    git = lambda *a: subprocess.check_output(['git', *a], cwd=src, text=True).strip()
    if git('status', '--porcelain', '--untracked-files=no'):
        raise ValueError(f'Tracked files are changed in {src}')
    return {'target': target, 'commit': git('rev-parse', 'HEAD'),
            'elf': file_sha(src / 'input/EMAIN.ELF'),
            'generated': tree_sha(src / 'generated'), 'nids': tree_sha(src / 'src/gen'),
            'spu': tree_sha(src / 'analysis/spu'), 'third_party': tree_sha(src / 'third_party')}


def check_prepared(work, target, ref, env):
    """Refuse a prepared folder that is not exactly what --prepare-only left."""
    record = work / PREPARED
    if not record.is_file():
        raise ValueError(f'{work} was not made with --prepare-only (no {PREPARED})')
    want, now = json.loads(record.read_text(encoding='utf-8')), prepared_state(work, target)
    changed = [k for k, v in now.items() if want.get(k) != v]
    if changed:
        raise ValueError(f'{work} has changed since it was prepared: {", ".join(changed)}')
    src = work / 'src'
    if ref and subprocess.check_output(['git', 'rev-parse', ref + '^{commit}'], cwd=src, text=True).strip() != now['commit']:
        raise ValueError(f'{work} was prepared from {now["commit"]}, not from {ref}')
    run(sys.executable, 'scripts/setup_runtime.py', '--check', '--path', work / 'ps3recomp', cwd=src, env=env)
    return now['commit']


def prepare(args, work, private, src, ref, env):
    """Everything before the compile: clone, runtime, private inputs, downloads and the lift. Returns the commit."""
    py = sys.executable
    work.mkdir(parents=True, exist_ok=True)
    run('git', 'clone', '--quiet', args.repo, src, cwd=work)
    run('git', '-c', 'advice.detachedHead=false', 'checkout', '--quiet', ref, cwd=src)
    commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=src, text=True).strip()
    print(f'Building {ref} = {commit}', flush=True)
    run(py, 'scripts/check_no_game_files.py', '--tracked', cwd=src, env=env)
    target_config = json.loads((src / 'config/targets.json').read_text())[args.target]
    check_spu_inputs(src, private, target_config)
    run(py, 'scripts/setup_runtime.py', '--path', work / 'ps3recomp', cwd=src, env=env)

    private_elf = private / 'input/EMAIN.ELF'
    if args.target == 'BCUS98114-v211':
        private_elf = private / 'input/v211/EMAIN.ELF'
        pin=json.loads((src/'config/pt5-player.json').read_text())['targets'][args.target]
        if private_elf.stat().st_size != pin['elf_bytes'] or file_sha(private_elf) != pin['elf_sha256']:
            raise ValueError('Private 2.11 ELF does not match the pinned identity')
    copy(private_elf, src / 'input/EMAIN.ELF')
    (src / 'input/target').write_text(args.target+'\n', encoding='ascii')
    for sub in ('dump', 'taskdump'):
        folder = private / 'analysis/spu' / sub
        for blob in sorted(folder.glob('*')):
            if blob.is_file():
                copy(blob, src / 'analysis/spu' / sub / blob.name)
    run(py, 'scripts/get_dxc.py', cwd=src, env=env)
    # AMD FSR 3.1 plug-in: pinned public FidelityFX SDK v1.1.4 files (MIT), when the tag has the fetcher.
    if (src / 'scripts/get_fidelityfx.py').is_file():
        run(py, 'scripts/get_fidelityfx.py', cwd=src, env=env)
    # Intel XeSS plug-in: pinned public Intel XeSS SDK files, when the tag has the fetcher.
    if (src / 'scripts/get_xess.py').is_file():
        run(py, 'scripts/get_xess.py', cwd=src, env=env)
    # SMAA (RSX_AA=smaa): pinned iryoku/smaa shader and lookup textures (MIT), when the tag has the fetcher.
    if (src / 'scripts/get_smaa.py').is_file():
        run(py, 'scripts/get_smaa.py', cwd=src, env=env)
    for script in ('get_ffmpeg.ps1', 'get_sdl2.ps1'):
        run('powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', f'scripts/{script}', cwd=src, env=env)
    dlss_sdk = None
    if not args.no_dlss:
        cand = args.dlss_sdk.resolve() if args.dlss_sdk else (private / 'third_party/dlss')
        if (cand / 'include/nvsdk_ngx.h').is_file() and (cand / 'lib/Windows_x86_64/x64/nvsdk_ngx_d.lib').is_file():
            dlss_sdk = cand
        elif args.dlss_sdk:
            raise ValueError(f'--dlss-sdk is missing NGX headers or nvsdk_ngx_d.lib: {cand}')
    if dlss_sdk:
        dlss_dst = src / 'third_party/dlss'
        for hdr in sorted((dlss_sdk / 'include').glob('*.h')):
            copy(hdr, dlss_dst / 'include' / hdr.name)
        copy(dlss_sdk / 'lib/Windows_x86_64/x64/nvsdk_ngx_d.lib', dlss_dst / 'lib/Windows_x86_64/x64/nvsdk_ngx_d.lib')
        copy(dlss_sdk / 'lib/Windows_x86_64/rel/nvngx_dlss.dll', dlss_dst / 'lib/Windows_x86_64/rel/nvngx_dlss.dll')
        has_fg = (dlss_sdk / 'lib/Windows_x86_64/rel/nvngx_dlssg.dll').is_file()
        if has_fg:
            copy(dlss_sdk / 'lib/Windows_x86_64/rel/nvngx_dlssg.dll', dlss_dst / 'lib/Windows_x86_64/rel/nvngx_dlssg.dll')
        copy(dlss_sdk / 'LICENSE.txt', dlss_dst / 'LICENSE.txt')
        print(f'DLSS SDK: {dlss_sdk} (SR{" + FG" if has_fg else ""})', flush=True)
    else:
        print('DLSS SDK: none (building without pt5_upscale_dlss.dll)', flush=True)

    tools = work / 'ps3recomp/tools'
    code_end = target_config['code_end']
    run(py, 'scripts/jumptables.py', '--write', cwd=src, env=env)
    run(py, 'scripts/code_labels.py', '--write', cwd=src, env=env)
    run(py, tools / 'find_functions.py', 'input/EMAIN.ELF', '--json', '--seed-json',
        target_config['seeds'], '--output', 'analysis/functions.json', cwd=src, env=env)
    functions = json.loads((src / 'analysis/functions.json').read_text())
    end = int(code_end, 16)
    (src / 'analysis/functions_code.json').write_text(json.dumps([f for f in functions if int(f['start'], 16) < end]))
    run(py, 'scripts/gen_hle_stubs.py', 'input/EMAIN.ELF', 'analysis/hle_stubs.json', cwd=src, env=env)
    lift_args = ['input/EMAIN.ELF', '--functions', 'analysis/functions_code.json',
                 '--output', 'generated', '--code-end', code_end, '--header-name', 'ppu_recomp.h',
                 '--source-name', 'ppu_recomp.c', '--hle-stubs', 'analysis/hle_stubs.json']
    if target_config.get('insn_patches'):
        lift_args += ['--insn-patches', target_config['insn_patches']]
    run(py, tools / 'ppu_lifter.py', *lift_args, cwd=src, env=env)
    run(py, 'scripts/setjmp_patch.py', cwd=src, env=env)
    run(py, 'scripts/lift_spu_jobs.py', cwd=src, env=env)
    for script in ('spin_patch.py', 'ppu_native_patch.py', 'ui_mask_patch.py', 'script_error_patch.py', 'guest_eh_patch.py', 'spu_native_patch.py', 'spu_regpromo.py', 'spu_region.py', 'spu_ib_direct.py', 'spu_w6_merge.py', 'spu_selfloop.py', 'spu_pm_chain.py'):
        run(py, f'scripts/{script}', cwd=src, env=env)
    run(py, tools / 'gen_hle_nids.py', '--all', '--out', 'src/gen/ppu_hle_nids.cpp', cwd=src, env=env)
    changed = subprocess.check_output(['git', 'status', '--porcelain', '--untracked-files=no'], cwd=src, text=True)
    if changed.strip():
        raise ValueError('The lift changed tracked files; the tag does not reproduce:\n' + changed)
    if args.compare_generated:
        same = tree_sha(src / 'generated') == tree_sha(args.compare_generated.resolve())
        print(f'generated/ identical to {args.compare_generated}: {same}', flush=True)
    return commit


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--private', required=True, type=Path)
    ap.add_argument('--work', required=True, type=Path)
    ap.add_argument('--repo', default='https://github.com/mathewdouglas/Project-Tourline-5.git')
    ap.add_argument('--ref', help='tag or commit (default: v<version in CMakeLists.txt>)')
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--vc-runtime-dir', type=Path)
    ap.add_argument('--compare-generated', type=Path,
                    help='optional generated/ of an earlier lift: report whether this lift is byte-identical')
    profile_choice = ap.add_mutually_exclusive_group()
    profile_choice.add_argument('--profile', type=Path,
                    help='a merged PGO profile (.profdata); defaults to the private checkout profile for 01.04')
    profile_choice.add_argument('--no-profile', action='store_true', help='explicitly build without PGO')
    dlss_choice = ap.add_mutually_exclusive_group()
    dlss_choice.add_argument('--dlss-sdk', type=Path,
                    help='optional NVIDIA DLSS SDK folder (defaults to <private>/third_party/dlss when present)')
    dlss_choice.add_argument('--no-dlss', action='store_true', help='explicitly build without the DLSS/FG plug-in')
    ap.add_argument('--profile-max-stale', type=int, default=0,
                    help='functions whose profile counts may be lost to a changed body (default 0)')
    ap.add_argument('--profile-max-missing', type=int, default=2000,
                    help='compiled functions the profile may have no record of (default 2000): code the '
                         'profiling run never loaded, such as the launcher, settings page or debug export; '
                         'a profile from other sources misses tens of thousands')
    ap.add_argument('--target', choices=['BCUS98114-v104','BCUS98114-v211'], default='BCUS98114-v104')
    stage = ap.add_mutually_exclusive_group()
    stage.add_argument('--prepare-only', action='store_true',
                       help='stop before the compile: the folder is ready for pgo.py gen and for --from-prepared')
    stage.add_argument('--from-prepared', action='store_true', help='compile a folder that --prepare-only made')
    ap.add_argument('--engine-only', action='store_true', help='stop after the clean build; use for the secondary 2.11 engine')
    ap.add_argument('--build-211', type=Path, help='clean 2.11 build directory to include in the unified player ZIP')
    ap.add_argument('--elf-211', type=Path, help='matching private 2.11 ELF for unified packaging')
    ap.add_argument('--profile-211', type=Path, help='the profile the separately built 2.11 engine was compiled with; '
                    'needs its <profile>.json record')
    ap.add_argument('--wait-211', type=int, default=0, metavar='MINUTES',
                    help='with --build-211: before packaging, wait up to this long for that engine-only build '
                         'to finish (its work folder\'s engine-done.txt), so both engines can build at once')
    ap.add_argument('--vt-key-file', type=Path,
                    help='VirusTotal API key file (or VT_API_KEY): scan the ZIP and its programs after packaging '
                         'and fail on any detection (scripts/release/vt.py, docs/release-av.md)')
    args = ap.parse_args()
    if args.target == 'BCUS98114-v211' and not (args.engine_only or args.prepare_only):
        raise ValueError('Build 2.11 with --engine-only, then pass its build and ELF to the 01.04 clean build for one unified ZIP')
    if bool(args.build_211) != bool(args.elf_211):
        raise ValueError('Supply both --build-211 and --elf-211')
    if not 1 <= args.jobs <= 8:
        raise ValueError('--jobs must be 1..8')
    work = args.work.resolve()
    private = args.private.resolve()
    if args.prepare_only and args.profile:
        raise ValueError('--prepare-only compiles nothing: give the profile to --from-prepared')
    if not args.profile and not args.no_profile and not args.prepare_only and args.target == 'BCUS98114-v104':
        candidate = private / 'scratch/pgo/gt5.profdata'
        if candidate.is_file():
            args.profile = candidate
            print(f'Default 01.04 PGO profile: {candidate}', flush=True)
    if args.profile_211:
        # Packaging checks it again, with the build; fail here before a long build.
        if not args.build_211:
            raise ValueError('--profile-211 needs --build-211')
        provenance.check_profile(args.profile_211.resolve(), 'BCUS98114-v211', required=True)
    profile = None
    if args.profile:
        profile = args.profile.resolve()
        if not profile.is_file() or profile.is_symlink():
            raise ValueError(f'Missing profile or unexpected link: {profile}')
        with profile.open('rb') as f:
            if f.read(8) != b'\xfflprofi\x81':
                raise ValueError(f'Not an indexed LLVM profile (llvm-profdata merge output): {profile}')
        # A profile's record (pgo.py merge) names its target. 2.11 needs one; older 01.04 profiles have none.
        provenance.check_profile(profile, args.target, required=args.target != 'BCUS98114-v104')
    if not args.from_prepared and work.exists() and any(work.iterdir()):
        raise ValueError(f'Work folder must be new or empty: {work}')
    if work == private or private in work.parents or work in private.parents or HERE in work.parents or work in HERE.parents:
        raise ValueError('Work folder must be separate from the private inputs and this checkout')
    version = re.search(r'VERSION\s+(\d+\.\d+\.\d+)', (HERE / 'CMakeLists.txt').read_text(encoding='utf-8')).group(1)
    ref = args.ref or f'v{version}'
    vc = args.vc_runtime_dir
    if vc is None:
        found = sorted(VC_REDIST.glob('14.*/x64/Microsoft.VC143.CRT'))
        if not found:
            raise ValueError('Pass --vc-runtime-dir: no Visual Studio 2022 x64 CRT redistributable found')
        vc = found[-1]
    src = work / 'src'
    py = sys.executable
    # Diagnostic switches of a developer shell must not change the lift or build.
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(('PPU_', 'SPU_', 'GT5P_', 'RSX_', 'GCM_', 'PS3_', 'PAD_'))}
    env['PS3RECOMP_DIR'] = str(work / 'ps3recomp')
    env['GT5P_TARGET'] = args.target
    env['CMAKE_BUILD_PARALLEL_LEVEL'] = str(args.jobs)
    if args.from_prepared:
        commit = check_prepared(work, args.target, args.ref, env)
        print(f'Building the prepared {commit}', flush=True)
    else:
        commit = prepare(args, work, private, src, ref, env)
    if args.prepare_only:
        run('cmd', '/d', '/c', r'scripts\build.cmd', '-DGT5P_TARGET=' + args.target, '-DGT5P_PGO_AUTO=OFF', cwd=src,
            env={**env, 'GT5P_CONFIGURE_ONLY': '1'})
        (work / PREPARED).write_text(json.dumps(prepared_state(work, args.target), indent=1) + '\n', encoding='utf-8')
        print(f'Prepared {src} ({args.target}, {commit}); nothing compiled')
        return

    # Release provenance comes from the selected private input, never an ambient
    # profile in the clean source checkout. Explicit launchers below still apply.
    build = ['cmd', '/d', '/c', r'scripts\build.cmd', '-DGT5P_TARGET='+args.target, '-DGT5P_PGO_AUTO=OFF']
    pgo_args = []
    if profile:
        pgocc = src / 'scripts/pgo/pgocc.py'
        if not pgocc.is_file():
            raise ValueError(f'{ref} has no scripts/pgo/pgocc.py: it predates profile-guided builds')
        # Outside src/, so the tree stays as the tag has it; named by content.
        used = work / 'pgo' / f'gt5-{file_sha(profile)[:12]}.profdata'
        copy(profile, used)
        if provenance.sidecar(profile).is_file():   # its record goes with it
            copy(provenance.sidecar(profile), provenance.sidecar(used))
        launcher = ';'.join(p.as_posix() for p in (Path(py), pgocc)) + ';use;' + used.as_posix()
        build += [f'-DCMAKE_C_COMPILER_LAUNCHER={launcher}', f'-DCMAKE_CXX_COMPILER_LAUNCHER={launcher}']
        pgo_args = ['--pgo-profile', used]
    # A second try after a failed compile keeps the first one's log: the profile
    # check below reads every compiled file's warnings, and Ninja skips finished files.
    started, this = work / 'build-started.txt', (file_sha(profile) if profile else 'no profile')
    again = started.is_file()
    if again and started.read_text(encoding='ascii').strip() != this:
        raise ValueError(f'{work} was already compiled with another profile: prepare a new folder')
    started.write_text(this + '\n', encoding='ascii')
    build_log(build, src, env, work / 'build.log', append=again)
    if profile:
        log = (work / 'build.log').read_text(encoding='utf-8', errors='replace').splitlines()
        stale = [l for l in log if 'hash mismatch' in l and 'up to 0 count discarded' not in l]
        missing = [l for l in log if 'no profile data available for function' in l]
        print(f'Profile {profile.name}: {len(stale)} compiled function(s) lost their counts (hash mismatch), '
              f'{len(missing)} have no record (details in {work / "build.log"})', flush=True)
        for l in stale[:20]:
            print('   ', l.strip(), flush=True)
        if len(stale) > args.profile_max_stale:
            raise ValueError('Functions with counts in the profile have changed: make the profile from the '
                             'same sources and lift as the tag (docs/pgo.md), or pass --profile-max-stale')
        if len(missing) > args.profile_max_missing:
            raise ValueError('Too many functions have no record in the profile: it does not fit these '
                             'sources (docs/pgo.md), or pass --profile-max-missing')
    if args.engine_only:
        print(f'Clean engine build: {src / "build"} ({args.target})')
        # Marks a finished engine for a packaging run waiting on it (--wait-211).
        (work / 'engine-done.txt').write_text(f'{args.target} {commit}\n', encoding='ascii')
        return
    if args.build_211 and args.wait_211:
        done = args.build_211.resolve().parent.parent / 'engine-done.txt'   # <work>/src/build -> <work>
        deadline = time.monotonic() + args.wait_211 * 60
        while not done.is_file():
            if time.monotonic() > deadline:
                raise ValueError(f'The 2.11 engine build did not finish within {args.wait_211} minutes ({done})')
            time.sleep(15)
        print(f'2.11 engine ready: {done.read_text(encoding="ascii").strip()}', flush=True)
    if args.build_211:
        pgo_args += ['--build-211', args.build_211.resolve(), '--elf-211', args.elf_211.resolve()]
        if args.profile_211: pgo_args += ['--pgo-profile-211', args.profile_211.resolve()]
    out = work / 'out' / f'project-tourline-5-v{version}-windows-x64.zip'
    run(py, 'scripts/release/package_player.py', '--build-dir', src / 'build', '--elf', src / 'input/EMAIN.ELF',
        '--runtime', work / 'ps3recomp', '--third-party', src / 'third_party', '--vc-runtime-dir', vc,
        '--output', out, *pgo_args, cwd=src, env=env)
    print(f'Player ZIP: {out}  (commit {commit}{", profile-guided" if profile else ""})')
    if args.vt_key_file or os.environ.get('VT_API_KEY'):
        key = ['--key-file', str(args.vt_key_file)] if args.vt_key_file else []
        if subprocess.call([py, 'scripts/release/vt.py', 'scan', *key, str(out)], cwd=src):
            raise SystemExit(f'VirusTotal flags {out}: do not publish it (docs/release-av.md)')
    else:
        print('NOT SCANNED: run scripts/release/vt.py scan on the ZIP before publishing (docs/release-av.md)')


def build_log(args, cwd, env, log, append=False):
    """Run the build, keeping its whole output in log; per-function profile warnings stay out of the console."""
    print('+', ' '.join(str(a) for a in args), flush=True)
    with open(log, 'a' if append else 'w', encoding='utf-8', errors='replace') as f:
        p = subprocess.Popen([str(a) for a in args], cwd=cwd, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, errors='replace')
        for line in p.stdout:
            f.write(line)
            if '[-Wbackend-plugin]' not in line:
                print(line, end='', flush=True)
        if p.wait():
            raise subprocess.CalledProcessError(p.returncode, args)


if __name__ == '__main__':
    main()
