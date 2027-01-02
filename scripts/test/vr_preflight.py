"""Read-only OpenXR VR preflight & target address verifier.

    python scripts/test/vr_preflight.py [--elf-v104 PATH] [--elf-v211 PATH]

Checks (without launching the game or touching saves):
1. Khronos OpenXR headers present in third_party/openxr/include/openxr/openxr.h.
2. Host OpenXR runtime discovery (XR_RUNTIME_JSON / Windows HKLM ActiveRuntime),
   JSON manifest parsing, openxr_loader.dll or direct runtime library_path DLL.
3. Optional verification of every vr_* address in config/targets.json against
   local BCUS98114-v104 and/or BCUS98114-v211 EMAIN.ELF files (RTTI names,
   vtable headers, slot OPDs, code targets, and stereo BSS bounds).
"""
import argparse
import json
import os
import pathlib
import struct
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]


def check_headers():
    hdr = REPO / "third_party" / "openxr" / "include" / "openxr" / "openxr.h"
    plat = REPO / "third_party" / "openxr" / "include" / "openxr" / "openxr_platform.h"
    if hdr.is_file() and plat.is_file():
        print(f"[OK]   OpenXR SDK headers: {hdr.parent}")
        return True
    print(f"[WARN] OpenXR SDK headers missing ({hdr}); run scripts/get_openxr.py")
    return False


def check_runtime():
    rt_json = os.environ.get("XR_RUNTIME_JSON", "").strip()
    source = "XR_RUNTIME_JSON"
    if not rt_json and sys.platform == "win32":
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Khronos\OpenXR\1") as hk:
                val, _ = winreg.QueryValueEx(hk, "ActiveRuntime")
                rt_json = str(val).strip()
                source = r"HKLM\SOFTWARE\Khronos\OpenXR\1\ActiveRuntime"
        except OSError:
            pass
    if not rt_json:
        print("[WARN] No OpenXR ActiveRuntime found in registry or XR_RUNTIME_JSON")
        return False
    p = pathlib.Path(rt_json)
    if not p.is_file():
        print(f"[FAIL] ActiveRuntime manifest missing: {p} (from {source})")
        return False
    print(f"[OK]   OpenXR ActiveRuntime ({source}): {p}")
    try:
        manifest = json.loads(p.read_text(encoding="utf-8"))
        lib = manifest.get("runtime", {}).get("library_path", "")
    except Exception as ex:
        print(f"[FAIL] Could not parse OpenXR manifest JSON: {ex}")
        return False
    lib_path = pathlib.Path(lib)
    if not lib_path.is_absolute():
        lib_path = (p.parent / lib_path).resolve()
    if lib_path.is_file():
        print(f"[OK]   Runtime library_path: {lib_path}")
    else:
        print(f"[FAIL] Runtime library_path not found: {lib_path}")
        return False

    loader_cands = [
        p.parent / "bin" / "win64" / "openxr_loader.dll",
        p.parent / "openxr_loader.dll",
    ]
    found_loader = next((c for c in loader_cands if c.is_file()), None)
    if found_loader:
        print(f"[OK]   OpenXR loader beside runtime: {found_loader}")
    else:
        print("[INFO] No openxr_loader.dll beside runtime (vr.inc will use direct xrNegotiateLoaderRuntimeInterface)")
    return True


def verify_elf_target(target_name, cfg, elf_path):
    data = pathlib.Path(elf_path).read_bytes()
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 2:
        print(f"[FAIL] {target_name}: {elf_path} is not a 64-bit big-endian ELF")
        return False
    e_phoff = struct.unpack_from(">Q", data, 32)[0]
    e_phentsize, e_phnum = struct.unpack_from(">HH", data, 54)
    segs = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, _, p_offset, p_vaddr, _, p_filesz, p_memsz, _ = struct.unpack_from(">IIQQQQQQ", data, off)
        if p_type == 1 and p_memsz > 0:
            segs.append((p_vaddr, p_vaddr + p_filesz, p_vaddr + p_memsz, p_offset))

    def va_to_off(va):
        for s, e, _, fo in segs:
            if s <= va < e:
                return fo + (va - s)
        return None

    def in_mem(va):
        return any(s <= va < m for s, _, m, _ in segs)

    def rd32(va):
        o = va_to_off(va)
        return struct.unpack_from(">I", data, o)[0] if o is not None else None

    def parse_u32(val):
        return int(val, 0) if isinstance(val, str) else int(val)

    ok = True
    def check(cond, msg):
        nonlocal ok
        if not cond:
            print(f"[FAIL] {target_name}: {msg}")
            ok = False

    stereo = parse_u32(cfg["vr_stereo_flag"])
    check(in_mem(stereo) and in_mem(stereo + 0x44), f"vr_stereo_flag 0x{stereo:08X} outside ELF memory")

    # CameraParallaxAdapter
    pvt = parse_u32(cfg["vr_parallax_vtable"])
    popd = parse_u32(cfg["vr_parallax_proj_opd"])
    pfn = parse_u32(cfg["vr_parallax_proj"])
    vopd = parse_u32(cfg["vr_parallax_view_opd"])
    vfn = parse_u32(cfg["vr_parallax_view"])
    check(rd32(pvt) == 0, f"parallax vtable header at 0x{pvt:08X} != 0")
    pti = rd32(pvt + 4)
    pnm = rd32(pti + 4) if pti else None
    pnm_o = va_to_off(pnm) if pnm else None
    expect_p = b"N8PDIScene21CameraParallaxAdapterE\x00"
    check(pnm_o is not None and data[pnm_o:pnm_o + len(expect_p)] == expect_p,
          f"parallax RTTI mismatch at 0x{pvt:08X}")
    check(rd32(pvt + 8 + 2 * 4) == popd and rd32(popd) == pfn, "parallax slot 2 proj OPD/code mismatch")
    check(rd32(pvt + 8 + 3 * 4) == vopd and rd32(vopd) == vfn, "parallax slot 3 view OPD/code mismatch")

    # CameraConfigurable (used by GT5's race stereo loop)
    cvt = parse_u32(cfg["vr_cfg_vtable"])
    cpopd = parse_u32(cfg["vr_cfg_proj_opd"])
    cpfn = parse_u32(cfg["vr_cfg_proj"])
    cvopd = parse_u32(cfg["vr_cfg_view_opd"])
    cvfn = parse_u32(cfg["vr_cfg_view"])
    check(rd32(cvt) == 0, f"CameraConfigurable vtable header at 0x{cvt:08X} != 0")
    cti = rd32(cvt + 4)
    cnm = rd32(cti + 4) if cti else None
    cnm_o = va_to_off(cnm) if cnm else None
    expect_c = b"N8PDIScene18CameraConfigurableE\x00"
    check(cnm_o is not None and data[cnm_o:cnm_o + len(expect_c)] == expect_c,
          f"CameraConfigurable RTTI mismatch at 0x{cvt:08X}")
    check(rd32(cvt + 8 + 2 * 4) == cpopd and rd32(cpopd) == cpfn, "CameraConfigurable slot 2 proj OPD/code mismatch")
    check(rd32(cvt + 8 + 3 * 4) == cvopd and rd32(cvopd) == cvfn, "CameraConfigurable slot 3 view OPD/code mismatch")

    # CarDriverRenderObj
    dvt = parse_u32(cfg["vr_driver_vtable"])
    dslot = parse_u32(cfg["vr_driver_slot"])
    dopd = parse_u32(cfg["vr_driver_draw_opd"])
    dfn = parse_u32(cfg["vr_driver_draw"])
    den = parse_u32(cfg["vr_driver_enable_off"])
    check(rd32(dvt) == 0, f"driver vtable header at 0x{dvt:08X} != 0")
    dti = rd32(dvt + 4)
    dnm = rd32(dti + 4) if dti else None
    dnm_o = va_to_off(dnm) if dnm else None
    expect_d = b"N8GTRender18CarDriverRenderObjE\x00"
    check(dnm_o is not None and data[dnm_o:dnm_o + len(expect_d)] == expect_d,
          f"driver RTTI mismatch at 0x{dvt:08X}")
    check(rd32(dvt + 8 + dslot * 4) == dopd and rd32(dopd) == dfn,
          f"driver slot {dslot} draw OPD/code mismatch")
    check(den in (0x5800, 0x5900), f"unexpected vr_driver_enable_off 0x{den:X}")

    if ok:
        print(f"[OK]   {target_name}: all 16 VR target entries verified against {elf_path}")
    return ok


def main():
    ap = argparse.ArgumentParser(description="Read-only OpenXR VR preflight checker")
    ap.add_argument("--elf-v104", default="", help="Path to BCUS98114-v104 EMAIN.ELF")
    ap.add_argument("--elf-v211", default="", help="Path to BCUS98114-v211 EMAIN.ELF")
    args = ap.parse_args()

    ok = True
    ok = check_headers() and ok
    rt_ok = check_runtime()

    targets = json.loads((REPO / "config" / "targets.json").read_text(encoding="utf-8"))
    elfs = {
        "BCUS98114-v104": args.elf_v104 or r"D:\pt5-release\bench-775e252-monza\v104\root\input\EMAIN.ELF",
        "BCUS98114-v211": args.elf_v211 or r"D:\pt5-release\bench-775e252-monza\v211\root\input\EMAIN.ELF",
    }
    for name, path in elfs.items():
        if pathlib.Path(path).is_file():
            ok = verify_elf_target(name, targets[name], path) and ok
        else:
            print(f"[INFO] {name}: ELF not present at {path} (skipped)")

    if not rt_ok:
        print("[INFO] OpenXR runtime not active/found on this host (2D fallback will engage if GT5P_VR=1)")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
