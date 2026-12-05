"""PGO files of one target stay apart from another's (scripts/pgo, clean_build.py). Synthetic files only; nothing is built.

    python scripts/test/pgo_target.py
"""
import importlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
sys.path.insert(0, str(ROOT / 'scripts/pgo'))
sys.path.insert(0, str(ROOT / 'scripts/release'))
V104, V211 = 'BCUS98114-v104', 'BCUS98114-v211'
passed = 0


def ok(cond, what):
    global passed
    assert cond, what
    passed += 1


def refused(fn, text):
    try:
        fn()
    except SystemExit as e:
        ok(text in str(e.code), f'refused with {e.code!r}, expected {text!r}')
    else:
        raise AssertionError(f'not refused: {text}')


def load(target):
    os.environ['GT5P_TARGET'] = target
    for m in ('target', 'pgo'):
        sys.modules.pop(m, None)
    return importlib.import_module('pgo')


def main():
    import clean_build
    import provenance
    old, new = load(V104), None
    ok(old.PGO == ROOT / 'scratch/pgo' and old.PROFILE == ROOT / 'scratch/pgo/gt5.profdata', '01.04 profile path')
    ok(old.BUILD == {'gen': ROOT / 'build_pgo_gen', 'use': ROOT / 'build_pgo_use'} and old.EXE == 'gt5.exe', '01.04 build paths')
    ok(set(old.ROUTES) == {'hsr', 'rome', 'eiger', 'carlist', 'monza'}, '01.04 routes')
    new = load(V211)
    ok(new.EXE == 'gt5_211.exe' and new.PROFILE.name == 'gt5_211.profdata', '2.11 names')
    ok(not ({new.PGO, new.PROFILE, *new.BUILD.values()} & {old.PGO, old.PROFILE, *old.BUILD.values()}), 'shared paths')
    ok(new.PGO / 'profraw' != old.PGO / 'profraw', 'shared raw folder')

    # Another target's build/, or a profiled one, is not a 2.11 control.
    refused(lambda: new.check_normal(f'GT5P_TARGET:STRING={V104}\n'), 'not ' + V211)
    refused(lambda: old.check_normal(f'GT5P_TARGET:STRING={V211}\n'), 'not ' + V104)
    refused(lambda: new.check_normal(f'GT5P_TARGET:STRING={V211}\nCMAKE_C_COMPILER_LAUNCHER:STRING=py;pgocc.py\n'), 'launcher')
    refused(lambda: new.check_normal(''), 'which target')
    new.check_normal(f'GT5P_TARGET:STRING={V211}\nGT5P_PGO_AUTO:BOOL=OFF\n')

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        raw = tmp / 'raw'; raw.mkdir()
        (raw / 'a.profraw').write_bytes(b'x')
        provenance.check_raw(raw, V104)                       # unmarked folders are 01.04's
        refused(lambda: provenance.check_raw(raw, V211), 'counts of ' + V104)
        refused(lambda: provenance.mark_raw(raw, V211), 'counts of ' + V104)
        (raw / 'a.profraw').unlink()
        provenance.mark_raw(raw, V211); provenance.check_raw(raw, V211)
        refused(lambda: provenance.check_raw(raw, V104), 'counts of ' + V211)
        refused(lambda: provenance.mark_raw(raw, V104), 'counts of ' + V211)

        prof = tmp / 'p.profdata'; prof.write_bytes(b'\xfflprofi\x81' + b'synthetic')
        refused(lambda: provenance.check_profile(prof, V211, True), 'provenance')
        ok(provenance.check_profile(prof, V104, False) is None, 'old 01.04 profile without a record')
        provenance.write(prof, ROOT, V104, [])
        refused(lambda: provenance.check_profile(prof, V211, True), f'{V104} profile')
        provenance.check_profile(prof, V104, False)

        # clean_build refuses it before it makes its work folder.
        work = tmp / 'work'
        def clean(*extra):
            return subprocess.run([sys.executable, str(ROOT / 'scripts/release/clean_build.py'), '--private', str(tmp / 'private'),
                                   '--work', str(work), '--profile', str(prof), *extra], capture_output=True, text=True)
        r = clean('--target', V211, '--engine-only')
        ok(r.returncode and f'is a {V104} profile' in r.stderr and not work.exists(), r.stderr)
        provenance.write(prof, ROOT, V211, [])
        provenance.check_profile(prof, V211, True)
        r = clean()
        ok(r.returncode and f'is a {V211} profile' in r.stderr and not work.exists(), r.stderr)
        # A 2.11 profile for packaging is checked before the build.
        wrong = tmp / 'w.profdata'; wrong.write_bytes(b'x'); provenance.write(wrong, ROOT, V104, [])

        def package(p, *extra):
            return subprocess.run([sys.executable, str(ROOT / 'scripts/release/clean_build.py'), '--private', str(tmp / 'private'),
                                   '--work', str(work), '--no-profile', '--profile-211', str(p), *extra], capture_output=True, text=True)
        both = ('--build-211', str(tmp), '--elf-211', str(tmp))
        r = package(wrong, *both)
        ok(r.returncode and f'is a {V104} profile' in r.stderr and not work.exists(), r.stderr)
        r = package(prof)
        ok(r.returncode and 'needs --build-211' in r.stderr and not work.exists(), r.stderr)
        prof.write_bytes(prof.read_bytes() + b'!')
        refused(lambda: provenance.check_profile(prof, V211, True), 'differs')

        # The executable must be the target's own.
        fake = tmp / 'checkout'
        (fake / 'config').mkdir(parents=True); (fake / 'input').mkdir()
        (fake / 'config/pt5-player.json').write_text(json.dumps({'targets': {V211: {'elf_sha256': provenance.sha(prof)}}}))
        refused(lambda: provenance.check_elf(fake, V211), 'is not the')
        (fake / 'input/EMAIN.ELF').write_bytes(prof.read_bytes())
        ok(provenance.check_elf(fake, V211) == provenance.sha(prof), 'own executable')
        refused(lambda: provenance.check_elf(fake, 'OTHER'), 'no identity')

        # Diagnose missing target captures before a clean build prepares the runtime.
        config = {'spu_registry': 'spu_workloads.c'}
        registry = fake / config['spu_registry']
        job = 'spujob_1111111111111111_16.bin'
        task = 'spujob_2222222222222222_32.bin'
        registry.write_text(f'    /* {job} */\n    /* task ELF {task}, entry LS 0x3050 */\n')
        private = tmp / 'private'
        dump = private / 'analysis/spu/dump'
        taskdump = private / 'analysis/spu/taskdump'
        dump.mkdir(parents=True)
        taskdump.mkdir()
        (dump / job).write_bytes(b'job')
        (dump / task).write_bytes(b'wrong folder')
        try:
            clean_build.check_spu_inputs(fake, private, config)
        except ValueError as e:
            ok(f'analysis/spu/taskdump/{task}' in str(e) and job not in str(e), str(e))
        else:
            raise AssertionError('Missing SPU task capture was accepted')
        (taskdump / task).write_bytes(b'task')
        clean_build.check_spu_inputs(fake, private, config)

        # ab never rebuilds build/ for 2.11.
        class Stop(Exception):
            pass
        with mock.patch.object(new, 'ROOT', tmp), mock.patch.object(new, 'NORMAL', tmp / 'build'), \
                mock.patch.object(new, 'BUILD', {'use': tmp / 'use'}), mock.patch.object(new, 'PGO', tmp), \
                mock.patch.object(new, 'run_bat', side_effect=AssertionError('rebuilt')), \
                mock.patch.object(new, 'gt5boot', side_effect=Stop):
            for d in ('build', 'use'):
                (tmp / d).mkdir(); (tmp / d / new.EXE).write_bytes(b'')
            (tmp / 'build/CMakeCache.txt').write_text(f'GT5P_TARGET:STRING={V211}\n')
            try:
                new.cmd_ab(mock.Mock(rounds=1, route='hsr', settle=1, jobs=1))
            except Stop:
                ok(True, '')
            else:
                raise AssertionError('ab did not reach its first run')
            (tmp / 'build/CMakeCache.txt').write_text(f'GT5P_TARGET:STRING={V104}\n')
            refused(lambda: new.cmd_ab(mock.Mock(rounds=1, route='hsr', settle=1, jobs=1)), 'not ' + V211)
    print(f'PASS: {passed} checks')


if __name__ == '__main__':
    main()
