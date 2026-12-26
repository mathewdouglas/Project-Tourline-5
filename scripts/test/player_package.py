"""Check player staging/ZIP output and refusal paths without game/dependency binaries."""
import shutil
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import subprocess
import tempfile
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('player_package', ROOT / 'scripts/release/package_player.py')
package = importlib.util.module_from_spec(spec); spec.loader.exec_module(package)
work = Path(tempfile.mkdtemp(prefix='player-package-', dir=ROOT/'scratch'))
fixture = work/'source'; fixture.mkdir()
(fixture/'config').mkdir()
(fixture/'CMakeLists.txt').write_text('project(pt5 VERSION 0.1.0)\n')
elf = work/'private.elf'
header = bytearray(20); header[:6] = b'\x7fELF\x02\x02'; header[18:20] = b'\0\x15'; elf.write_bytes(header)
(fixture/'config/pt5-player.json').write_text(json.dumps({'elf_bytes':20,'elf_sha256':hashlib.sha256(header).hexdigest()}))
files = {}
for name, content in {'gt5.exe': b'MZsynthetic engine', 'tourline5.exe': b'MZsynthetic launcher',
                      'START-HERE.txt': b'synthetic instructions'}.items():
    source=fixture/name; source.write_bytes(content); files[name]=source
generated={'licenses/NOTICE.txt':'synthetic notice'}
files['recomplauncher.json'] = package.recomplauncher_manifest()
# The production collector must refuse a manifest that bypasses native setup.
(fixture/'launcher').mkdir()
manifest = fixture/'launcher/recomplauncher.json'
for program, valid in [('tourline5.exe', True), ('gt5.exe', False)]:
    manifest.write_text(json.dumps({'format': 1, 'start': {'program': [program]}}))
    with patch.object(package, 'ROOT', fixture):
        try:
            package.recomplauncher_manifest()
            assert valid
        except ValueError:
            assert not valid


def run(*args, fails=False):
    argv=['package', '--build-dir', str(fixture), '--elf', str(elf), '--runtime',str(fixture),
          '--vc-runtime-dir',str(fixture), *map(str,args)]
    with patch.object(package,'ROOT',fixture), patch.object(package,'collect',return_value=(files,dict(generated))), patch.object(sys,'argv',argv):
        try:
            package.main()
        except ValueError as e:
            assert fails and (fails is True or fails in str(e)), str(e); return
        assert not fails, 'Expected refusal'


stage=work/'player'; archive=work/'player.zip'
run('--stage-dir',stage,'--output',archive)
expected={*files,*generated,'release.ini','pt5-release.ini'}
assert {p.relative_to(stage).as_posix() for p in stage.rglob('*') if p.is_file()} == expected
with zipfile.ZipFile(archive) as z:
    assert set(z.namelist()) == expected
    assert z.read('gt5.exe') == files['gt5.exe'].read_bytes()
    assert json.loads(z.read('recomplauncher.json'))['start']['program'] == ['tourline5.exe']
    assert 'engine_sha256='+package.sha(files['gt5.exe']) in z.read('pt5-release.ini').decode()
    assert all(not z.read(name).startswith(b'\x7fELF') for name in z.namelist())
run('--stage-dir',stage,fails=True)
run('--output',archive,fails=True)
run('--stage-dir',fixture,fails=True)
elf.write_bytes(header+b'wrong')
run('--stage-dir',work/'wrong-identity',fails=True)
elf.write_bytes(header)
original=package.shutil.copy2


def changed(source,destination):
    original(source,destination)
    if Path(source).name=='gt5.exe': Path(source).write_bytes(b'MZchanged during copy')


with patch.object(package.shutil,'copy2',changed):
    run('--stage-dir',work/'changed',fails=True)
# Exercise source-build staging without configuring or rebuilding the shared build/.
cmake_stage = work/'cmake-stage'; cmake_stage.mkdir()
subprocess.run(['cmake', '-DPT5_ENGINE='+str(files['gt5.exe']), '-DPT5_DEST='+str(cmake_stage),
                '-DPT5_SOURCE='+str(ROOT), '-P', str(ROOT/'scripts/stage_player.cmake')], check=True)
assert (cmake_stage/'recomplauncher.json').read_bytes() == files['recomplauncher.json'].read_bytes()
print('PASS: stage/ZIP allowlist, launcher/engine manifests, no ELF, existing destinations, wrong identity and changing inputs')
print('Evidence:',work)

# Unified ZIP: validate the secondary target/ELF and declare its own engine hash.
header211=header+b'synthetic 2.11 identity'
elf211=work/'private211.elf';elf211.write_bytes(header211)
pins=json.loads((fixture/'config/pt5-player.json').read_text())
pins['targets']={'BCUS98114-v211':{'elf_bytes':len(header211),'elf_sha256':hashlib.sha256(header211).hexdigest()}}
(fixture/'config/pt5-player.json').write_text(json.dumps(pins))
secondary=work/'build211';secondary.mkdir()
(secondary/'CMakeCache.txt').write_text('GT5P_TARGET:STRING=BCUS98114-v211\nCMAKE_BUILD_TYPE:STRING=Release\n')
# Minimal valid x64 PE header for the production binary validator.
pe=bytearray(134);pe[:2]=b'MZ';pe[60:64]=(128).to_bytes(4,'little');pe[128:134]=b'PE\0\0\x64\x86'
(secondary/'gt5_211.exe').write_bytes(pe)
for name in package.RUNTIME_DLLS:
    source=fixture/name;source.write_bytes(pe);files[name]=source
    (secondary/name).write_bytes(pe)
dual_zip=work/'dual.zip'
run('--output',dual_zip,'--build-211',secondary,'--elf-211',elf211)
with zipfile.ZipFile(dual_zip) as z:
    assert z.read('gt5_211.exe')==pe
    ini=z.read('pt5-release.ini').decode()
    assert '[BCUS98114-v104]' in ini and '[BCUS98114-v211]' in ini and 'experimental=1' not in ini
    assert all(not z.read(n).startswith(b'\x7fELF') for n in z.namelist())
# A 2.11 profile is named only with its record, for that target, unchanged, and used by that build.
provenance=package.provenance
cache211=secondary/'CMakeCache.txt'; plain=cache211.read_text()


def pgo(name,profile,fails=False):
    named=['--pgo-profile-211',profile] if profile else []
    run('--output',work/name,'--build-211',secondary,'--elf-211',elf211,*named,fails=fails)


def launcher(p):
    cache211.write_text(plain+'CMAKE_C_COMPILER_LAUNCHER:STRING=py;pgocc.py;use;/x/gt5_211-'+package.sha(p)[:12]+'.profdata\n')


prof=work/'p.profdata'; prof.write_bytes(b'synthetic 2.11 profile'); launcher(prof)
pgo('n1.zip',prof,'provenance')                              # no record
provenance.write(prof,fixture,'BCUS98114-v104',[])
pgo('n2.zip',prof,'BCUS98114-v104 profile')                  # another target
provenance.write(prof,fixture,'BCUS98114-v211',[])
pgo('n3.zip',None,'name it')                                 # profiled build, no profile named
other=work/'q.profdata'; other.write_bytes(b'another 2.11 profile'); provenance.write(other,fixture,'BCUS98114-v211',[])
pgo('n4.zip',other,'did not use')                            # not the one the build used
cache211.write_text(plain); pgo('n5.zip',prof,'did not use') # unprofiled build
launcher(prof); pgo('good.zip',prof)
with zipfile.ZipFile(work/'good.zip') as z:
    assert 'pgo_profile_sha256='+package.sha(prof) in z.read('release.ini').decode()
prof.write_bytes(prof.read_bytes()+b'!'); pgo('n6.zip',prof,'differs')   # changed since merge
run('--output',work/'n7.zip','--pgo-profile-211',other,fails='needs --build-211')
run('--output',work/'n8.zip','--pgo-profile',other,fails='BCUS98114-v211 profile')   # 2.11 profile given for 01.04
legacy=work/'legacy.profdata'; legacy.write_bytes(b'old 01.04 profile'); run('--output',work/'legacy.zip','--pgo-profile',legacy)
cache211.write_text(plain)
run('--output',work/'incomplete.zip','--build-211',secondary,fails=True)
elf211.write_bytes(b'wrong')
run('--output',work/'bad211.zip','--build-211',secondary,'--elf-211',elf211,fails=True)
print('PASS: unified ZIP includes both engines, independent hashes, no experimental marker and no game executables')

subprocess.run(['cmake','-DPT5_ENGINE='+str(secondary/'gt5_211.exe'),'-DPT5_TARGET=BCUS98114-v211',
                '-DPT5_DEST='+str(cmake_stage),'-DPT5_SOURCE='+str(ROOT),'-P',str(ROOT/'scripts/stage_player.cmake')],check=True)
metadata=(cmake_stage/'pt5-release.ini').read_text()
assert '[BCUS98114-v104]' in metadata and '[BCUS98114-v211]' in metadata
print('PASS: source staging preserves declarations for both engines')

# Optional DLSS/DLSS-G plug-in: packages rel/ DLLs + license, refuses mismatched (e.g. dev/) DLLs.
dlss_build = work/'dlss-build'; dlss_build.mkdir()
dlss_deps  = work/'dlss-deps'
dlss_rel   = dlss_deps/'dlss/lib/Windows_x86_64/rel'; dlss_rel.mkdir(parents=True)
(dlss_deps/'dlss/LICENSE.txt').write_text('NVIDIA RTX SDKs LICENSE (synthetic)\n', encoding='utf-8')
pe_sr = bytes(pe) + b'SR-REL'; pe_fg = bytes(pe) + b'FG-REL'; pe_pl = bytes(pe) + b'PLUGIN'
(dlss_build/'pt5_upscale_dlss.dll').write_bytes(pe_pl)
(dlss_build/'nvngx_dlss.dll').write_bytes(pe_sr); (dlss_rel/'nvngx_dlss.dll').write_bytes(pe_sr)
(dlss_build/'nvngx_dlssg.dll').write_bytes(pe_fg); (dlss_rel/'nvngx_dlssg.dll').write_bytes(pe_fg)
dfiles, dgen = {}, {}
package.collect_dlss(dlss_build, dlss_deps, dfiles, dgen)
assert set(dfiles) == {'pt5_upscale_dlss.dll', 'nvngx_dlss.dll', 'nvngx_dlssg.dll', 'licenses/NVIDIA-DLSS-LICENSE.txt'}
assert 'licenses/NVIDIA-DLSS-NOTICE.txt' in dgen and 'nvngx_dlssg.dll' in dgen['licenses/NVIDIA-DLSS-NOTICE.txt']
# Mismatched nvngx_dlss.dll (e.g. dev/ DLL) must be refused.
(dlss_build/'nvngx_dlss.dll').write_bytes(bytes(pe) + b'SR-DEV')
try:
    package.collect_dlss(dlss_build, dlss_deps, {}, {})
    raise AssertionError('Expected mismatch refusal for nvngx_dlss.dll')
except ValueError:
    pass
# Absent plug-in is cleanly skipped.
empty_build = work/'no-dlss'; empty_build.mkdir()
efiles, egen = {}, {}
package.collect_dlss(empty_build, dlss_deps, efiles, egen)
assert not efiles and not egen
print('PASS: optional DLSS/DLSS-G plug-in packaging, rel/ hash verification, and clean skip when absent')

# Optional AMD FSR plug-in: AMD's pinned signed DLL + MIT licence, refuses any other DLL.
ffx = ROOT/'third_party/fidelityfx'
if (ffx/'amd_fidelityfx_dx12.dll').is_file() and (ffx/'LICENSE.txt').is_file():
    fsr_build = work/'fsr-build'; (fsr_build/'licenses/fidelityfx').mkdir(parents=True)
    (fsr_build/'pt5_upscale_fsr.dll').write_bytes(bytes(pe) + b'FSR-PLUGIN')
    shutil.copyfile(ffx/'amd_fidelityfx_dx12.dll', fsr_build/'amd_fidelityfx_dx12.dll')
    shutil.copyfile(ffx/'LICENSE.txt', fsr_build/'licenses/fidelityfx/LICENSE.txt')
    ffiles, fgen = {}, {}
    package.collect_fsr(fsr_build, ffiles, fgen)
    assert set(ffiles) == {'pt5_upscale_fsr.dll', 'amd_fidelityfx_dx12.dll', 'licenses/FidelityFX-SDK-LICENSE.txt'}
    assert 'v1.1.4' in fgen['licenses/AMD-FSR-NOTICE.txt']
    (fsr_build/'amd_fidelityfx_dx12.dll').write_bytes(bytes(pe) + b'OTHER-AMD')
    try:
        package.collect_fsr(fsr_build, {}, {})
        raise AssertionError('Expected refusal for an unpinned amd_fidelityfx_dx12.dll')
    except ValueError:
        pass
    nfiles, ngen = {}, {}
    package.collect_fsr(empty_build, nfiles, ngen)
    assert not nfiles and not ngen
    print('PASS: optional FSR plug-in packaging, pinned AMD DLL and licence, and clean skip when absent')
else:
    print('SKIP: FSR packaging (run scripts/get_fidelityfx.py first)')

# Optional Intel XeSS plug-in: Intel's pinned signed DLL + licence, refuses any other DLL.
xess = ROOT/'third_party/xess'
if (xess/'libxess.dll').is_file() and (xess/'LICENSE.txt').is_file():
    xess_build = work/'xess-build'; (xess_build/'licenses/xess').mkdir(parents=True)
    (xess_build/'pt5_upscale_xess.dll').write_bytes(bytes(pe) + b'XESS-PLUGIN')
    shutil.copyfile(xess/'libxess.dll', xess_build/'libxess.dll')
    shutil.copyfile(xess/'LICENSE.txt', xess_build/'licenses/xess/LICENSE.txt')
    shutil.copyfile(xess/'third-party-programs.txt', xess_build/'licenses/xess/third-party-programs.txt')
    xfiles, xgen = {}, {}
    package.collect_xess(xess_build, xfiles, xgen)
    assert set(xfiles) == {'pt5_upscale_xess.dll', 'libxess.dll', 'licenses/Intel-XeSS-LICENSE.txt',
                           'licenses/Intel-XeSS-third-party-programs.txt'}
    assert 'v3.0.2' in xgen['licenses/Intel-XeSS-NOTICE.txt']
    (xess_build/'libxess.dll').write_bytes(bytes(pe) + b'OTHER-INTEL')
    try:
        package.collect_xess(xess_build, {}, {})
        raise AssertionError('Expected refusal for an unpinned libxess.dll')
    except ValueError:
        pass
    nfiles, ngen = {}, {}
    package.collect_xess(empty_build, nfiles, ngen)
    assert not nfiles and not ngen
    print('PASS: optional XeSS plug-in packaging, pinned Intel DLL and licence, and clean skip when absent')
else:
    print('SKIP: XeSS packaging (run scripts/get_xess.py first)')

# SMAA: pinned shader, lookup textures and licence; refuses another shader, skips when absent.
smaa_src = ROOT/'third_party/smaa'
if (smaa_src/'SMAA.hlsl').is_file():
    sb = work/'smaa-build'; (sb/'smaa').mkdir(parents=True); (sb/'licenses/smaa').mkdir(parents=True)
    for n in ('SMAA.hlsl', 'AreaTex.bin', 'SearchTex.bin'):
        shutil.copyfile(smaa_src/n, sb/'smaa'/n)
    shutil.copyfile(smaa_src/'LICENSE.txt', sb/'licenses/smaa/LICENSE.txt')
    sfiles = {}
    package.collect_smaa(sb, sfiles)
    assert set(sfiles) == {'smaa/SMAA.hlsl', 'smaa/AreaTex.bin', 'smaa/SearchTex.bin', 'licenses/SMAA-LICENSE.txt'}
    (sb/'smaa/SMAA.hlsl').write_bytes(b'// other shader\n')
    try:
        package.collect_smaa(sb, {})
        raise AssertionError('Expected refusal for an unpinned SMAA.hlsl')
    except ValueError:
        pass
    nfiles = {}
    package.collect_smaa(empty_build, nfiles)
    assert not nfiles
    print('PASS: SMAA packaging, pinned shader and licence, and clean skip when absent')
else:
    print('SKIP: SMAA packaging (run scripts/get_smaa.py first)')
