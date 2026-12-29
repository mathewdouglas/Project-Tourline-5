"""Offline verification for Wine / Proton compatibility fixes (0.8.10).

Compiles and runs small C and C++ test programs exercising:
  1. src/pt5_wine.h (C++) and runtime/include/ps3emu/wine_host.h (C)
     under unset (auto), PT5_WINE=0, and PT5_WINE=1.
  2. Static-audit checks ensuring every Wine/Proton guard and rollback
     switch stays wired in launcher/, src/, and runtime/.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))


def find_compiler(cxx=False):
    names = ("clang++", "g++", "clang-cl", "cl") if cxx else ("clang", "gcc", "clang-cl", "cl")
    for c in names:
        if shutil.which(c):
            return c
    llvm = Path(r"C:\Program Files\LLVM\bin") / ("clang++.exe" if cxx else "clang.exe")
    return str(llvm) if llvm.exists() else None


def compile_and_run(src_path, exe_path, cxx=False, include_dirs=()):
    cc = find_compiler(cxx=cxx)
    assert cc, f"no {'C++' if cxx else 'C'} compiler found"
    base = Path(cc).name.lower()
    if base in ("cl.exe", "cl", "clang-cl.exe", "clang-cl"):
        cmd = [cc, "/nologo", "/EHsc" if cxx else "/TC", str(src_path)]
        for inc in include_dirs:
            cmd.append(f"/I{inc}")
        cmd.append(f"/Fe{exe_path}")
    else:
        cmd = [cc, "-std=c++17" if cxx else "-std=c11", "-D_CRT_SECURE_NO_WARNINGS", str(src_path)]
        for inc in include_dirs:
            cmd.extend(["-I", str(inc)])
        cmd.extend(["-o", str(exe_path)])
    res = subprocess.run(cmd, cwd=src_path.parent, capture_output=True, text=True)
    assert res.returncode == 0, f"compile failed ({cc}):\n{res.stdout}\n{res.stderr}"

    for mode, expect_active in (("auto", 0), ("0", 0), ("1", 1)):
        env = os.environ.copy()
        if mode == "auto":
            env.pop("PT5_WINE", None)
        else:
            env["PT5_WINE"] = mode
        run = subprocess.run([str(exe_path)], env=env, capture_output=True, text=True, check=True)
        out = run.stdout.strip()
        parts = out.split("|")
        got = int(parts[0])
        desc = parts[1] if len(parts) > 1 else ""
        # On real Windows (not Wine), auto == 0. On Wine, auto == 1.
        if mode != "auto":
            assert got == expect_active, f"{src_path.name} PT5_WINE={mode}: got {got}, want {expect_active}"
        if got == 1:
            assert desc.startswith("Wine"), f"{src_path.name} PT5_WINE={mode}: bad describe '{desc}'"
        else:
            assert desc == "", f"{src_path.name} PT5_WINE={mode}: expected empty describe, got '{desc}'"


def test_headers():
    work = Path(tempfile.mkdtemp(prefix="wine-compat-", dir=ROOT / "scratch"))
    try:
        c_src = work / "test_c.c"
        c_src.write_text(
            '#include <stdio.h>\n'
            '#include "ps3emu/wine_host.h"\n'
            'int main(void) {\n'
            '    char buf[128] = {0};\n'
            '    int a = ps3_wine_active();\n'
            '    ps3_wine_describe(buf, sizeof buf);\n'
            '    printf("%d|%s\\n", a, buf);\n'
            '    return 0;\n'
            '}\n',
            encoding="utf-8",
        )
        compile_and_run(c_src, work / "test_c.exe", cxx=False, include_dirs=[RUNTIME / "include"])

        cxx_src = work / "test_cxx.cpp"
        cxx_src.write_text(
            '#include <cstdio>\n'
            '#include "pt5_wine.h"\n'
            'int main() {\n'
            '    char buf[128] = {};\n'
            '    int a = pt5_wine_active() ? 1 : 0;\n'
            '    int ai = pt5_appimage_active() ? 1 : 0;\n'
            '    pt5_wine_describe(buf, sizeof buf);\n'
            '    printf("%d|%s|%d\\n", a, buf, ai);\n'
            '    return 0;\n'
            '}\n',
            encoding="utf-8",
        )
        compile_and_run(cxx_src, work / "test_cxx.exe", cxx=True, include_dirs=[ROOT / "src"])
        for pt5_ai, appimage_env, want_ai in (
            (None, None, 0),
            (None, "/tmp/Project-Tourline-5.AppImage", 1),
            ("1", None, 1),
            ("0", "/tmp/Project-Tourline-5.AppImage", 0),
        ):
            env = os.environ.copy()
            env.pop("PT5_APPIMAGE", None)
            env.pop("APPIMAGE", None)
            if pt5_ai is not None:
                env["PT5_APPIMAGE"] = pt5_ai
            if appimage_env is not None:
                env["APPIMAGE"] = appimage_env
            run = subprocess.run([str(work / "test_cxx.exe")], env=env, capture_output=True, text=True, check=True)
            got_ai = int(run.stdout.strip().split("|")[2])
            assert got_ai == want_ai, f"PT5_APPIMAGE={pt5_ai} APPIMAGE={appimage_env}: got {got_ai}, want {want_ai}"
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("[PASS] pt5_wine.h (C++) and ps3emu/wine_host.h (C) compile and honor PT5_WINE/PT5_APPIMAGE")


def test_wiring():
    # 1. Runtime MEM_WRITE_WATCH disabled under Wine with RSX_TEX_WRITE_WATCH=1 override
    vm_h = (RUNTIME / "runtime/memory/vm.h").read_text(encoding="utf-8")
    assert "wine_host.h" in vm_h and "ps3_wine_active()" in vm_h, "vm.h missing Wine write-watch guard"
    tex_inc = (RUNTIME / "libs/video/d3d12/textures.inc").read_text(encoding="utf-8")
    assert "ps3_wine_active()" in tex_inc, "textures.inc missing Wine write-watch guard"

    # 2. Runtime EnumAdapters1 fallback populates adapter vendor/VRAM when IDXGIFactory6 doesn't
    wd_inc = (RUNTIME / "libs/video/d3d12/window_device.inc").read_text(encoding="utf-8")
    assert "EnumAdapters1 fallback" in wd_inc, "window_device.inc missing EnumAdapters1 fallback"

    # 3. Launcher crash_report.h must NOT hard-link wevtapi.lib, and must skip Event Log on Wine
    cr_h = (ROOT / "launcher/crash_report.h").read_text(encoding="utf-8")
    assert 'pragma comment(lib, "wevtapi.lib")' not in cr_h, "crash_report.h still statically links wevtapi.lib"
    assert 'LoadLibraryExW(L"wevtapi.dll"' in cr_h, "crash_report.h missing dynamic wevtapi.dll load"
    assert "pt5_wine_active()" in cr_h and "pt5_wine_describe" in cr_h, "crash_report.h missing Wine checks"

    # 4. Launcher Direct2D software fallback + DirectWrite multi-font fallback + Linux browser shortcuts
    ui_cpp = (ROOT / "launcher/ui/ui.cpp").read_text(encoding="utf-8")
    assert "D2D1_RENDER_TARGET_TYPE_SOFTWARE" in ui_cpp and "PT5_UI_D2D_SW" in ui_cpp, "ui.cpp missing D2D software fallback"
    draw_h = (ROOT / "launcher/ui/draw.h").read_text(encoding="utf-8")
    assert "Liberation Sans" in draw_h and "fallback_family()" in draw_h, "draw.h missing font fallback"
    fb_h = (ROOT / "launcher/file_browser.h").read_text(encoding="utf-8")
    assert "pt5_wine_active()" in fb_h and "Z:\\\\home" in fb_h, "file_browser.h missing Wine Linux shortcuts"

    # 5. src/ checks: dynamic SetProcessInformation, unpark Wine skip, dxgi.dll search dirs
    main_cpp = (ROOT / "src/main.cpp").read_text(encoding="utf-8")
    assert 'GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation")' in main_cpp, \
        "main.cpp still hard-links SetProcessInformation"
    assert "pt5_wine_describe" in main_cpp, "main.cpp missing Wine startup log"
    unpark_cpp = (ROOT / "src/gt5p_unpark.cpp").read_text(encoding="utf-8")
    assert "pt5_wine_active()" in unpark_cpp, "gt5p_unpark.cpp missing Wine skip"
    settings_cpp = (ROOT / "src/gt5p_settings.cpp").read_text(encoding="utf-8")
    assert 'LoadLibraryExA("dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)' in settings_cpp, \
        "gt5p_settings.cpp still restricts dxgi.dll to System32"

    # 6. AppImage read-only install & desktop-shortcut guards
    hub_h = (ROOT / "launcher/hub.h").read_text(encoding="utf-8")
    assert "pt5_appimage_active()" in hub_h, "hub.h missing AppImage desktop-shortcut guard"
    assert "pt5_appimage_active()" in cr_h, "crash_report.h missing AppImage tag"
    up_inc = (RUNTIME / "libs/video/d3d12/upscale.inc").read_text(encoding="utf-8")
    assert "upscale_logs_dir(" in up_inc and "RSX_UPSCALE_LOGS_IN_EXE" in up_inc, \
        "upscale.inc missing read-only install logs redirect"

    print("[PASS] all Wine/Proton/AppImage runtime, src/, and launcher/ guards and rollback switches verified")


if __name__ == "__main__":
    test_headers()
    test_wiring()
