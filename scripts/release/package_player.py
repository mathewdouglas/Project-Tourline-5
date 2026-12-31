"""Package a completed BCUS98114-v104 Release build as a player ZIP; never builds or runs anything.

Strict allowlist: the engine, its runtime DLLs, glyph assets, licences and
the setup notes. No game files, saves, caches, settings, logs or lifted
sources are copied. The player supplies the game (packaging/START-HERE.txt).
Only the SHA-256 of the matching decrypted executable enters the ZIP.

    python scripts/release/package_player.py --build-dir build --elf input/EMAIN.ELF \
        --runtime ../ps3recomp-tourline5 --vc-runtime-dir <VC Redist x64 CRT> --output out/pt5.zip

Usually called by scripts/release/clean_build.py.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'pgo'))
import provenance  # noqa: E402

TARGET = 'BCUS98114-v104'
TARGET_211 = 'BCUS98114-v211'
ENGINE = 'gt5.exe'
RUNTIME_DLLS = ('SDL2.dll', 'avcodec-61.dll', 'avutil-59.dll', 'swresample-5.dll', 'dxcompiler.dll', 'dxil.dll')
VC_DLLS = ('msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')   # what gt5.exe and tourline5.exe import
MSVC_IMPORT_RE = re.compile(r'^(msvcp140\w*|vcruntime140\w*|concrt140|vccorlib140)\.dll$', re.I)
DXC_NOTICES = ('LICENSE-LLVM.txt', 'LICENSE-MIT.txt', 'LICENSE-MS.txt', 'VERSION.txt')
# Leading bytes of files that must never be distributed: ELF (decrypted
# executables, SPU images), SELF/SPRX, PARAM.SFO, PS3 package, PUP.
FORBIDDEN_MAGIC = (b'\x7fELF', b'SCE\x00', b'\x00PSF', b'\x7fPKG', b'SCEUF')

FFMPEG_SOURCE = '''FFmpeg in this package
======================

avcodec-61.dll, avutil-59.dll and swresample-5.dll are FFmpeg 7.1, an
unmodified LGPL shared build from BtbN/FFmpeg-Builds:

  build:   {name}
  release: https://github.com/BtbN/FFmpeg-Builds/releases/tag/{tag}
  archive: https://github.com/BtbN/FFmpeg-Builds/releases/download/{tag}/{name}.zip
  sha256:  {sha}

The archive's name identifies the FFmpeg source revision it was built from
(n7.1.5-12-g1fdbca85aa, https://github.com/FFmpeg/FFmpeg/commit/1fdbca85aa).
The build scripts are at https://github.com/BtbN/FFmpeg-Builds. FFmpeg is
licensed under the GNU LGPL; see FFmpeg-LICENSE.txt. The DLLs are loaded at
run time and can be replaced with any compatible build of the same major
versions. scripts/get_ffmpeg.ps1 in the port's repository fetches them.
'''

MSVC_NOTICE = '''Microsoft Visual C++ runtime
============================

msvcp140.dll, msvcp140_atomic_wait.dll, vcruntime140.dll and
vcruntime140_1.dll are redistributable files of the Microsoft Visual C++
2015-2022 runtime (x64), copied from the Visual Studio 2022 redistributable
folder ({folder}) and distributed under the Visual Studio redistribution
terms. They are Microsoft's and are not covered by this port's licence. If
they are removed, install the "Microsoft Visual C++ Redistributable for
Visual Studio 2015-2022 (x64)".
'''

AT3_NOTICE = '''ATRAC3 / ATRAC3plus decoder
===========================

gt5.exe contains the at3_standalone decoder from the ps3recomp runtime
(third_party/at3_standalone, derived from FFmpeg), licensed under the GNU
LGPL 2.1 (at3_standalone-COPYING.LGPLv2.1.txt). The complete source of this
program, including that library, the runtime pin (config/ps3recomp.json)
and the runtime patch, is public at
https://github.com/mathewdouglas/Project-Tourline-5 at tag v{version}, so
you can modify the library and rebuild the program (README, "Building from
source").
'''

DLSS_NOTICE = '''NVIDIA DLSS / DLSS Frame Generation
===================================

pt5_upscale_dlss.dll is an optional dynamic plug-in built from this port's
source (src/pt5_upscale_dlss.cpp) that bridges the renderer to NVIDIA NGX.
{dlss_bins} from the NVIDIA RTX / DLSS SDK, distributed under the NVIDIA RTX
SDKs License (NVIDIA-DLSS-LICENSE.txt). They are NVIDIA's and are not covered
by this port's licence. Removing them disables DLSS/DLAA/Frame Generation
cleanly; the port continues to run with native MSAA.
'''

FSR_NOTICE = '''AMD FSR 3.1 (FidelityFX SDK)
============================

pt5_upscale_fsr.dll is an optional dynamic plug-in built from this port's
source (src/pt5_upscale_fsr.cpp) that bridges the renderer to AMD's
FidelityFX API (upscaling and frame generation). amd_fidelityfx_dx12.dll is AMD's unmodified, signed release
binary from FidelityFX SDK {version}, distributed under the MIT licence in
FidelityFX-SDK-LICENSE.txt. It is AMD's and is not covered by this port's
licence. Removing it disables both cleanly; the port continues to run with
native MSAA or DLSS.
'''

XESS_NOTICE = '''Intel XeSS (Xe Super Sampling SDK)
==================================

pt5_upscale_xess.dll is an optional dynamic plug-in built from this port's
source (src/pt5_upscale_xess.cpp) that bridges the renderer to Intel's XeSS
D3D12 API (upscaling and Native AA). libxess.dll is Intel's unmodified, signed
release binary from Intel XeSS SDK {version}, distributed under the Intel
Simplified Software License in Intel-XeSS-LICENSE.txt; the software inside it by
others is listed in Intel-XeSS-third-party-programs.txt. It is Intel's and is
not covered by this port's licence. Removing it disables XeSS cleanly; the
port continues to run with native MSAA, DLSS, or FSR.
'''


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def regular(path):
    path = Path(path)
    if not path.is_file() or path.is_symlink():
        raise ValueError(f'Missing file or unexpected link: {path}')
    for parent in path.parents:
        if parent.is_symlink() or (hasattr(parent, 'is_junction') and parent.is_junction()):
            raise ValueError(f'Input reached through a link: {path}')
    return path


def pe_x64(path):
    regular(path)
    with path.open('rb') as f:
        dos = f.read(64)
        if len(dos) != 64 or dos[:2] != b'MZ':
            raise ValueError(f'Expected a Windows binary: {path}')
        f.seek(int.from_bytes(dos[60:64], 'little'))
        if f.read(6) != b'PE\0\0\x64\x86':
            raise ValueError(f'Expected an x64 PE binary: {path}')
    return path


def pe_x64_imports(path):
    """Return lowercased DLL names from a PE32+ import directory (empty for header-only stubs)."""
    data = Path(path).read_bytes()
    if len(data) < 64 or data[:2] != b'MZ':
        return set()
    pe_off = int.from_bytes(data[60:64], 'little')
    if pe_off + 24 > len(data) or data[pe_off:pe_off + 6] != b'PE\0\0\x64\x86':
        return set()
    nsec = int.from_bytes(data[pe_off + 6:pe_off + 8], 'little')
    opt_size = int.from_bytes(data[pe_off + 20:pe_off + 22], 'little')
    opt_off = pe_off + 24
    if opt_size < 128 or opt_off + opt_size > len(data):
        return set()
    if int.from_bytes(data[opt_off:opt_off + 2], 'little') != 0x20B:
        return set()
    if int.from_bytes(data[opt_off + 108:opt_off + 112], 'little') < 2:
        return set()
    imp_rva = int.from_bytes(data[opt_off + 120:opt_off + 124], 'little')
    imp_size = int.from_bytes(data[opt_off + 124:opt_off + 128], 'little')
    if not imp_rva or not imp_size:
        return set()
    sec_off = opt_off + opt_size
    sections = []
    for i in range(nsec):
        s = sec_off + i * 40
        if s + 40 > len(data):
            break
        vsize = int.from_bytes(data[s + 8:s + 12], 'little')
        vaddr = int.from_bytes(data[s + 12:s + 16], 'little')
        rsize = int.from_bytes(data[s + 16:s + 20], 'little')
        rptr = int.from_bytes(data[s + 20:s + 24], 'little')
        sections.append((vaddr, max(vsize, rsize), rptr, rsize))

    def rva_to_off(rva):
        for vaddr, span, rptr, rsize in sections:
            if vaddr <= rva < vaddr + span and rva - vaddr < rsize:
                return rptr + (rva - vaddr)
        return None

    off = rva_to_off(imp_rva)
    if off is None:
        return set()
    names = set()
    while off + 20 <= len(data):
        desc = data[off:off + 20]
        if desc == b'\0' * 20:
            break
        name_rva = int.from_bytes(desc[12:16], 'little')
        name_off = rva_to_off(name_rva)
        if name_off is not None:
            end = data.find(b'\0', name_off)
            if end > name_off:
                names.add(data[name_off:end].decode('ascii', errors='replace').lower())
        off += 20
    return names


def check_vc_imports(files):
    """Refuse to package a binary that imports an MSVC runtime DLL missing from the package."""
    bundled = {k.lower() for k in files}
    for name, path in files.items():
        if '/' in name or not name.lower().endswith(('.exe', '.dll')):
            continue
        for dll in sorted(pe_x64_imports(path)):
            if MSVC_IMPORT_RE.match(dll) and dll not in bundled:
                raise ValueError(f'{name} imports {dll}, which is missing from VC_DLLS')


def text(path, limit=1_200_000):
    regular(path)
    data = path.read_bytes()
    if len(data) > limit or b'\0' in data:
        raise ValueError(f'Expected a text notice: {path}')
    return path


def port_version():
    m = re.search(r'project\(\s*\S+\s+VERSION\s+(\d+\.\d+\.\d+)', (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8'))
    if not m:
        raise ValueError('CMakeLists.txt project() has no VERSION')
    return m.group(1)


def ffmpeg_pin():
    s = (ROOT / 'scripts/get_ffmpeg.ps1').read_text(encoding='utf-8')
    pick = lambda key: re.search(r'\$' + key + r'\s*=\s*"([^"]+)"', s).group(1)
    return dict(tag=pick('Tag'), name=pick('Name'), sha=pick('Sha256'))


def recomplauncher_manifest():
    path = text(ROOT / 'launcher/recomplauncher.json')
    document = json.loads(path.read_text(encoding='utf-8'))
    programs = document.get('start', {}).get('program') if isinstance(document, dict) else None
    valid_programs = (
        isinstance(programs, list)
        and len(programs) >= 1
        and programs[0] == 'tourline5.exe'
        and all(isinstance(p, str) and p.endswith('.AppImage') for p in programs[1:])
    )
    if not isinstance(document, dict) or document.get('format') != 1 or not valid_programs:
        raise ValueError('recomplauncher.json must start tourline5.exe')
    return path


def collect_dlss(build, deps, files, generated):
    """Add the optional NVIDIA DLSS/DLSS-G plug-in and release DLLs when built."""
    plugin = build / 'pt5_upscale_dlss.dll'
    if not plugin.is_file():
        return
    dlss_rel = deps / 'dlss/lib/Windows_x86_64/rel'
    files['pt5_upscale_dlss.dll'] = pe_x64(plugin)
    sr = pe_x64(build / 'nvngx_dlss.dll')
    if sha(sr) != sha(regular(dlss_rel / 'nvngx_dlss.dll')):
        raise ValueError(f'nvngx_dlss.dll beside the engine differs from {dlss_rel / "nvngx_dlss.dll"}')
    files['nvngx_dlss.dll'] = sr
    has_fg = False
    fg_path = build / 'nvngx_dlssg.dll'
    if fg_path.is_file():
        fg = pe_x64(fg_path)
        if sha(fg) != sha(regular(dlss_rel / 'nvngx_dlssg.dll')):
            raise ValueError(f'nvngx_dlssg.dll beside the engine differs from {dlss_rel / "nvngx_dlssg.dll"}')
        files['nvngx_dlssg.dll'] = fg
        has_fg = True
    files['licenses/NVIDIA-DLSS-LICENSE.txt'] = text(deps / 'dlss/LICENSE.txt')
    generated['licenses/NVIDIA-DLSS-NOTICE.txt'] = DLSS_NOTICE.format(
        dlss_bins=('nvngx_dlss.dll and nvngx_dlssg.dll are unmodified release redistributable binaries'
                   if has_fg else 'nvngx_dlss.dll is an unmodified release redistributable binary'))


def collect_fsr(build, files, generated):
    """Add the optional AMD FSR plug-in, AMD's signed DLL and its MIT licence when built."""
    plugin = build / 'pt5_upscale_fsr.dll'
    if not plugin.is_file():
        return
    import importlib.util
    spec = importlib.util.spec_from_file_location('get_fidelityfx', ROOT / 'scripts/get_fidelityfx.py')
    ffx = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ffx)
    files['pt5_upscale_fsr.dll'] = pe_x64(plugin)
    amd = pe_x64(build / 'amd_fidelityfx_dx12.dll')
    if sha(amd) != ffx.FILES['PrebuiltSignedDLL/amd_fidelityfx_dx12.dll']:
        raise ValueError('amd_fidelityfx_dx12.dll beside the engine is not the pinned FidelityFX SDK ' + ffx.VERSION + ' DLL')
    files['amd_fidelityfx_dx12.dll'] = amd
    lic = regular(build / 'licenses/fidelityfx/LICENSE.txt')
    if sha(lic) != ffx.FILES['LICENSE.txt']:
        raise ValueError('FidelityFX licence beside the engine is not the pinned ' + ffx.VERSION + ' text')
    files['licenses/FidelityFX-SDK-LICENSE.txt'] = lic
    generated['licenses/AMD-FSR-NOTICE.txt'] = FSR_NOTICE.format(version=ffx.VERSION)


def collect_xess(build, files, generated):
    """Add the optional Intel XeSS plug-in, Intel's signed DLL and its licence when built."""
    plugin = build / 'pt5_upscale_xess.dll'
    if not plugin.is_file():
        return
    import importlib.util
    spec = importlib.util.spec_from_file_location('get_xess', ROOT / 'scripts/get_xess.py')
    xess = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(xess)
    files['pt5_upscale_xess.dll'] = pe_x64(plugin)
    intel = pe_x64(build / 'libxess.dll')
    if sha(intel) != xess.FILES['bin/libxess.dll']:
        raise ValueError('libxess.dll beside the engine is not the pinned Intel XeSS SDK ' + xess.VERSION + ' DLL')
    files['libxess.dll'] = intel
    lic = regular(build / 'licenses/xess/LICENSE.txt')
    if sha(lic) != xess.FILES['LICENSE.txt']:
        raise ValueError('Intel XeSS licence beside the engine is not the pinned ' + xess.VERSION + ' text')
    files['licenses/Intel-XeSS-LICENSE.txt'] = lic
    tpp = regular(build / 'licenses/xess/third-party-programs.txt')
    if sha(tpp) != xess.FILES['third-party-programs.txt']:
        raise ValueError('Intel XeSS third-party notices beside the engine are not the pinned ' + xess.VERSION + ' text')
    files['licenses/Intel-XeSS-third-party-programs.txt'] = tpp
    generated['licenses/Intel-XeSS-NOTICE.txt'] = XESS_NOTICE.format(version=xess.VERSION)


def collect_smaa(build, files):
    """Add SMAA's shader, lookup textures and MIT licence (smaa/ beside the engine) when built."""
    d = build / 'smaa'
    if not (d / 'SMAA.hlsl').is_file():
        return
    import importlib.util
    spec = importlib.util.spec_from_file_location('get_smaa', ROOT / 'scripts/get_smaa.py')
    smaa = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(smaa)
    hlsl = regular(d / 'SMAA.hlsl')
    if sha(hlsl) != smaa.FILES['SMAA.hlsl']:
        raise ValueError('smaa/SMAA.hlsl beside the engine is not the pinned iryoku/smaa file')
    lic = regular(build / 'licenses/smaa/LICENSE.txt')
    if sha(lic) != smaa.FILES['LICENSE.txt']:
        raise ValueError('SMAA licence beside the engine is not the pinned text')
    for name, size in smaa.SIZES.items():
        p = regular(d / name)
        if p.stat().st_size != size:
            raise ValueError(f'smaa/{name} beside the engine has the wrong size')
        files['smaa/' + name] = p
    files['smaa/SMAA.hlsl'] = hlsl
    files['licenses/SMAA-LICENSE.txt'] = lic


def collect(args, version):
    build = args.build_dir.resolve()
    cache = regular(build / 'CMakeCache.txt').read_text(encoding='utf-8', errors='replace')
    if not re.search(rf'^GT5P_TARGET:STRING={re.escape(TARGET)}$', cache, re.M):
        raise ValueError(f'The build must target {TARGET}')
    if not re.search(r'^CMAKE_BUILD_TYPE:STRING=Release$', cache, re.M):
        raise ValueError('Only a completed Release build can be packaged')
    deps = args.third_party.resolve()
    files = {ENGINE: pe_x64(build / ENGINE),
             'tourline5.exe': pe_x64(build / 'tourline5.exe'),
             'LICENSE.txt': text(ROOT / 'LICENSE'),
             'START-HERE.txt': text(ROOT / 'launcher/START-HERE.txt'),
             'CHANGELOG.md': text(ROOT / 'CHANGELOG.md')}
    files['recomplauncher.json'] = recomplauncher_manifest()
    for name in ('Change storage.cmd', 'Change game files.cmd', 'Verify game files.cmd', 'Open storage.cmd', 'Copy 01.04 save to 2.11.cmd',
                 'Restore a save.cmd', 'Check for updates.cmd'):
        files[name] = text(ROOT / 'launcher' / name)
    for name in RUNTIME_DLLS:
        files[name] = pe_x64(build / name)
    # The DLLs beside the engine must be the pinned downloads.
    pinned = {'SDL2.dll': deps / 'SDL2.dll', 'dxcompiler.dll': deps / 'dxc/dxcompiler.dll',
              'dxil.dll': deps / 'dxc/dxil.dll'}
    pinned.update({n: deps / 'ffmpeg/bin' / n for n in ('avcodec-61.dll', 'avutil-59.dll', 'swresample-5.dll')})
    for name, source in pinned.items():
        if sha(files[name]) != sha(regular(source)):
            raise ValueError(f'{name} beside the engine differs from {source}')
    import importlib.util
    spec = importlib.util.spec_from_file_location('get_dxc', ROOT / 'scripts/get_dxc.py')
    get_dxc = importlib.util.module_from_spec(spec); spec.loader.exec_module(get_dxc)
    if not get_dxc.installed(deps / 'dxc'):
        raise ValueError('third_party/dxc is not the pinned DXC release (scripts/get_dxc.py)')
    vc = args.vc_runtime_dir.resolve()
    for name in VC_DLLS:
        files[name] = pe_x64(vc / name)
    lic = 'licenses/'
    files[lic + 'SDL2-README-SDL.txt'] = text(deps / 'README-SDL.txt')
    files[lic + 'FFmpeg-LICENSE.txt'] = text(deps / 'ffmpeg/LICENSE.txt')
    for name in DXC_NOTICES:
        files[lic + 'DXC-' + name] = text(deps / 'dxc' / name)
    runtime = args.runtime.resolve()
    files[lic + 'ps3recomp-LICENSE.txt'] = text(runtime / 'LICENSE')
    at3 = runtime / 'third_party/at3_standalone'
    files[lic + 'at3_standalone-COPYING.LGPLv2.1.txt'] = text(at3 / 'COPYING.LGPLv2.1')
    files[lic + 'at3_standalone-README.txt'] = text(at3 / 'README.txt')
    files[lic + 'Archivo-OFL.txt'] = text(ROOT / 'third_party_notices/Archivo-OFL.txt')   # the launcher's typeface
    files[lic + 'tomlplusplus-LICENSE.txt'] = text(ROOT / 'external/tomlplusplus/LICENSE')
    # Native SPU fast blocks (src/gt5p_native_mixer.c), steering wheel emulation (libs/hardware/wheel_*.c) and the cockpit field of view (src/gt5p_cockpit_fov.cpp) adapted from gt5-recomp.
    files[lic + 'gt5-recomp-LICENSE.txt'] = text(ROOT / 'third_party_notices/gt5-recomp-LICENSE.txt')
    generated = {lic + 'FFmpeg-SOURCE.txt': FFMPEG_SOURCE.format(**ffmpeg_pin()),
                 lic + 'MSVC-NOTICE.txt': MSVC_NOTICE.format(folder=vc.name if vc.name else str(vc)),
                 lic + 'at3_standalone-NOTICE.txt': AT3_NOTICE.format(version=version)}
    collect_dlss(build, deps, files, generated)
    collect_fsr(build, files, generated)
    collect_xess(build, files, generated)
    collect_smaa(build, files)
    # Glyph art (Kenney, CC0) and its manifest: explicit extensions only.
    glyphs = ROOT / 'assets/glyphs'
    for p in sorted(glyphs.rglob('*')):
        if p.is_symlink() or (hasattr(p, 'is_junction') and p.is_junction()):
            raise ValueError(f'Asset links are not distributable: {p}')
        if not p.is_file():
            continue
        if p.suffix.lower() == '.png':
            with p.open('rb') as f:
                if f.read(8) != b'\x89PNG\r\n\x1a\n':
                    raise ValueError(f'Invalid PNG asset: {p}')
        elif p.suffix.lower() == '.txt':
            text(p, 256_000)
        else:
            raise ValueError(f'Unreviewed asset: {p}')
        files['assets/glyphs/' + p.relative_to(glyphs).as_posix()] = p
    for needed in ('assets/glyphs/textures.txt', 'assets/glyphs/kenney/License.txt'):
        if needed not in files:
            raise ValueError(f'Missing {needed}')
    return files, generated


def check_profile(profile, target, build_dir, required):
    """A profile named in release.ini must belong to the target; for 2.11 it must be the one the build used.

    required (2.11): the profile needs its record, and a profiled build cannot be packaged without naming it.
    """
    cache = build_dir / 'CMakeCache.txt'
    found = re.search(r'^CMAKE_C_COMPILER_LAUNCHER:\w+=(.*)$', cache.read_text(errors='replace'), re.M) if cache.is_file() else None
    launcher = found[1].strip() if found else ''
    if not profile:
        if required and 'pgocc.py' in launcher:
            raise ValueError(f'The {target} build used a profile: name it, so its record can be checked')
        return
    try:
        provenance.check_profile(regular(profile), target, required=required)
    except SystemExit as e:
        raise ValueError(str(e)) from None
    # pgo.py and clean_build.py name the profile a build used by its content.
    if required and f'-{sha(profile)[:12]}.profdata' not in launcher:
        raise ValueError(f'The {target} build did not use {profile}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--build-dir', required=True, type=Path)
    ap.add_argument('--elf', required=True, type=Path, help='the matching decrypted executable; only its SHA-256 is stored')
    ap.add_argument('--runtime', required=True, type=Path, help='the ps3recomp checkout the build used')
    ap.add_argument('--third-party', type=Path, default=ROOT / 'third_party')
    ap.add_argument('--vc-runtime-dir', required=True, type=Path)
    ap.add_argument('--output', type=Path, help='write a player ZIP')
    ap.add_argument('--stage-dir', type=Path, help='write an unpacked player folder (must be empty)')
    ap.add_argument('--pgo-profile', type=Path, help='the profile a profile-guided build used; only its SHA-256 is stored')
    ap.add_argument('--build-211', type=Path, help='completed BCUS98114-v211 Release build to include beside 01.04')
    ap.add_argument('--elf-211', type=Path, help='private matching 2.11 ELF (validated, never packaged)')
    ap.add_argument('--pgo-profile-211', type=Path, help='2.11 profile provenance; never use the 01.04 profile')
    args = ap.parse_args()
    version = port_version()
    if not args.output and not args.stage_dir:
        ap.error('Supply --output and/or --stage-dir')
    output = args.output.resolve() if args.output else None
    stage = args.stage_dir.resolve() if args.stage_dir else None
    if output and output.exists():
        raise ValueError('Refusing to overwrite an existing package')
    if stage and stage.exists() and (not stage.is_dir() or any(stage.iterdir())):
        raise ValueError('Choose an empty stage directory; existing player folders are never overwritten')
    elf = regular(args.elf)
    with elf.open('rb') as f:
        header = f.read(20)
    if header[:6] != b'\x7fELF\x02\x02' or header[18:20] != b'\x00\x15':
        raise ValueError('Expected the decrypted big-endian PowerPC64 ELF')
    identity = json.loads((ROOT / 'config/pt5-player.json').read_text())
    if elf.stat().st_size != identity['elf_bytes'] or sha(elf) != identity['elf_sha256']:
        raise ValueError('The supplied ELF does not match the launcher\'s BCUS98114 update 01.04 identity')
    files, generated = collect(args, version)
    if bool(args.build_211) != bool(args.elf_211):
        raise ValueError('Supply both --build-211 and --elf-211')
    check_profile(args.pgo_profile, TARGET, args.build_dir, required=False)
    if args.pgo_profile_211 and not args.build_211:
        raise ValueError('--pgo-profile-211 needs --build-211')
    additional = ''
    if args.build_211:
        pin = identity['targets']['BCUS98114-v211']
        elf211 = regular(args.elf_211)
        if elf211.stat().st_size != pin['elf_bytes'] or sha(elf211) != pin['elf_sha256']:
            raise ValueError('The supplied 2.11 ELF does not match its pinned identity')
        cache211 = regular(args.build_211 / 'CMakeCache.txt').read_text()
        if not re.search(r'^GT5P_TARGET:STRING=BCUS98114-v211$', cache211, re.M) or not re.search(r'^CMAKE_BUILD_TYPE:STRING=Release$', cache211,re.M):
            raise ValueError('--build-211 must be a completed BCUS98114-v211 Release build')
        check_profile(args.pgo_profile_211, TARGET_211, args.build_211, required=True)
        files['gt5_211.exe'] = pe_x64(args.build_211 / 'gt5_211.exe')
        for name in RUNTIME_DLLS:
            if sha(regular(args.build_211 / name)) != sha(files[name]):
                raise ValueError(f'2.11 runtime dependency differs: {name}')
        additional = ('\n[BCUS98114-v211]\nengine_sha256=' + sha(files['gt5_211.exe']) + '\nvolmap=1\n')
        if args.pgo_profile_211:
            additional += 'pgo_profile_sha256=' + sha(regular(args.pgo_profile_211)) + '\n'

    release = ('[release]\nschema=1\nproduct=Project Tourline 5\n'
               f'port_version={version}\ntarget={TARGET}\ngame=BCUS98114 01.04\n'
               f'elf_sha256={sha(elf)}\nengine_sha256={sha(files[ENGINE])}\n')
    if args.pgo_profile:
        release += f'pgo_profile_sha256={sha(regular(args.pgo_profile))}\n'
    if 'pt5_upscale_fsr.dll' in files:
        release += f'fsr_plugin_sha256={sha(files["pt5_upscale_fsr.dll"])}\n'
    if 'pt5_upscale_xess.dll' in files:
        release += f'xess_plugin_sha256={sha(files["pt5_upscale_xess.dll"])}\n'
    if 'pt5_upscale_dlss.dll' in files:
        release += f'dlss_plugin_sha256={sha(files["pt5_upscale_dlss.dll"])}\n'
    # volmap=1: the engine serves virtual-install records (launcher/volmap.h).
    generated['pt5-release.ini'] = f'[game]\ntarget={TARGET}\nengine_sha256={sha(files[ENGINE])}\nvolmap=1\n\n[{TARGET}]\nengine_sha256={sha(files[ENGINE])}\nvolmap=1\n' + additional
    release += additional
    # What this release consists of: the launcher's updater (launcher/updater.h) replaces, adds and removes only these.
    generated['player-files.txt'] = ''.join(f'{n}\n' for n in sorted({*files, *generated, 'release.ini', 'player-files.txt'}))
    check_vc_imports(files)
    before = {n: (p.stat().st_size, p.stat().st_mtime_ns) for n, p in files.items()}
    if stage:
        # Prevent copying a source directory into itself (including via aliases).
        for path in files.values():
            resolved = path.resolve()
            if stage == resolved or stage in resolved.parents:
                raise ValueError('Stage directory must not contain package inputs')
        for folder in (ROOT / 'assets', ROOT / 'launcher', args.build_dir.resolve() / 'assets', args.build_dir.resolve() / 'licenses'):
            if stage.is_relative_to(folder.resolve()):
                raise ValueError('Stage directory must be separate from input assets and licenses')
        stage.mkdir(parents=True, exist_ok=True)
        for name, content in {**generated, 'release.ini': release}.items():
            destination = stage / name; destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_text(content, encoding='utf-8')
        for name, source in files.items():
            destination = stage / name; destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, destination)
            if before[name] != (source.stat().st_size, source.stat().st_mtime_ns):
                raise ValueError(f'Input changed while staging: {source}')
            if sha(source) != sha(destination):
                raise ValueError(f'Staged file differs from its input: {source}')
            with destination.open('rb') as f:
                head = f.read(8)
            if any(head.startswith(m) for m in FORBIDDEN_MAGIC):
                raise ValueError(f'Refusing a game-format file: {name}')
        print(f'Staged {stage}: {len(files) + len(generated) + 1} files, no game data')
    if not output:
        return
    output.parent.mkdir(parents=True, exist_ok=True)
    partial = output.with_suffix(output.suffix + '.partial')
    if partial.exists():
        raise ValueError(f'A previous partial package exists: {partial}')
    try:
        with zipfile.ZipFile(partial, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            z.writestr('release.ini', release)
            for name, content in generated.items():
                z.writestr(name, content)
            for name, p in files.items():
                z.write(p, name)
                if before[name] != (p.stat().st_size, p.stat().st_mtime_ns):
                    raise ValueError(f'Input changed while packaging: {p}')
        with zipfile.ZipFile(partial) as z:
            for info in z.infolist():
                with z.open(info) as f:
                    head = f.read(8)
                if any(head.startswith(m) for m in FORBIDDEN_MAGIC):
                    raise ValueError(f'Refusing a game-format file: {info.filename}')
            with z.open(ENGINE) as f:
                h = hashlib.sha256()
                for chunk in iter(lambda: f.read(1 << 20), b''):
                    h.update(chunk)
            if h.hexdigest() != sha(files[ENGINE]):
                raise ValueError('Packaged engine differs from the manifest')
            names = z.namelist()
        partial.rename(output)
    except BaseException:
        partial.unlink(missing_ok=True)
        raise
    print(f'Created {output}: {len(names)} files, no game data')
    print(f'SHA-256 {sha(output)}')


if __name__ == '__main__':
    main()
