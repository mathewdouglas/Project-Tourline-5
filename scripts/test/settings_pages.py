"""settings_pages.py EXE OUT_DIR [NAME=VALUE ...]: pictures of every F1 page, and the page's scrolling.

Starts the game with the page open on a settings file of its own, posts keys, wheel turns and clicks to the
page's window (never the desktop's), and saves a picture of the game window after each step. Look at them:
no row may touch the next one. The caller sets the root folders as for any run (GT5P_ROOT, PS3_VFS_ROOT,
GT5P_GAME_DIR, RSX_SHADER_CACHE). Needs Pillow.

GT5P_MENU_STYLE=modern as an argument: every group of the Modern style instead, the picture alone with one
setting, the quit question and a message (docs/plan-f1-menu.md).
RACE_DISPLAY=1 as an argument: only that page; the map is moved with single presses, a held button, and back."""
import ctypes, os, re, subprocess, sys, time
from ctypes import wintypes as wt
from pathlib import Path
from PIL import Image

u, gd = ctypes.windll.user32, ctypes.windll.gdi32
u.SetProcessDPIAware()
u.FindWindowW.restype = wt.HWND
u.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
u.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
u.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
u.GetDC.restype, u.GetDC.argtypes = wt.HDC, [wt.HWND]
u.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
u.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
u.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
gd.CreateCompatibleDC.restype, gd.CreateCompatibleDC.argtypes = wt.HDC, [wt.HDC]
gd.CreateCompatibleBitmap.restype = wt.HBITMAP
gd.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gd.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
gd.DeleteObject.argtypes, gd.DeleteDC.argtypes = [wt.HGDIOBJ], [wt.HDC]
gd.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p, ctypes.c_void_p, wt.UINT]
LEFT, RIGHT = 0x25, 0x27
DOWN, UP, PGDN, KEY, WHEEL, CLICK = 0x28, 0x26, 0x22, 0x100, 0x20A, 0x201

exe, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
out.mkdir(parents=True, exist_ok=True)
toml = out / "pages.toml"
if toml.exists(): toml.unlink()
env = dict(os.environ, GT5P_SETTINGS=str(toml), GT5P_SETTINGS_UI="1", GT5P_SETTINGS_UI_DBG="1", PS3_VERBOSE="0",
           FS_HIDE="grim/file/contents", GT5P_MOUSE_POINTER="0", GT5P_DISC_SHADERS="0", GT5P_MENU_STYLE="original")
env.pop("GT5P_NO_SETTINGS", None)
env.update(a.split("=", 1) for a in sys.argv[3:])
style = env["GT5P_MENU_STYLE"]
if style == "modern":   # the default, and only without the switch can the page change it
    del env["GT5P_MENU_STYLE"]
only_hud = env.pop("RACE_DISPLAY", "") == "1"
log = out / "err.txt"
p = subprocess.Popen([str(exe)], cwd=os.environ.get("GT5P_ROOT") or None, env=env,
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=open(log, "wb"))

def window(cls):
    h, pid = u.FindWindowW(cls, None), wt.DWORD()
    if h: u.GetWindowThreadProcessId(h, ctypes.byref(pid))
    return h if h and pid.value == p.pid else None

def shot(tag):
    h, r = window("ps3recomp_d3d12"), wt.RECT()
    u.GetClientRect(h, ctypes.byref(r))
    dc = u.GetDC(h); m = gd.CreateCompatibleDC(dc); b = gd.CreateCompatibleBitmap(dc, r.right, r.bottom)
    old = gd.SelectObject(m, b); u.PrintWindow(h, m, 3); gd.SelectObject(m, old)
    head = (ctypes.c_uint32 * 10)(40, r.right, (-r.bottom) & 0xFFFFFFFF, 1 | 32 << 16)
    px = ctypes.create_string_buffer(r.right * r.bottom * 4)
    gd.GetDIBits(m, b, 0, r.bottom, px, head, 0)
    gd.DeleteObject(b); gd.DeleteDC(m); u.ReleaseDC(h, dc)
    im = Image.frombuffer("RGB", (r.right, r.bottom), px, "raw", "BGRX", 0, 1)
    im.save(out / f"{tag}.png"); return im

def post(msg, w, l=0, n=1, to="gt5p_settings"):
    for _ in range(n):
        u.PostMessageW(window(to), msg, w, l); time.sleep(0.03)
    time.sleep(0.35)

def turn(key):
    """A key that goes to another group: until the page says so."""
    n, end = len(page()), time.time() + 3
    post(KEY, ord(key))
    while len(page()) == n and time.time() < end: time.sleep(0.05)
    time.sleep(0.25)

def modern():
    """Every group of every page, then the other views."""
    seen = []
    for _ in range(6):
        while True:
            now = page()[-1]
            if now in seen: break
            seen.append(now); shot(f"{len(seen):02d} {now.replace(':', ' -')}")
            turn("C")
        turn("E")
    print(f"{len(seen)} groups:", ", ".join(seen))
    if len(seen) != 23: bad.append(f"{len(seen)} groups, not 23")
    post(KEY, ord("X")); time.sleep(1); shot("x1 see the picture"); post(KEY, ord("X"))
    post(KEY, 0x1B); time.sleep(1); shot("x2 closed")
    post(KEY, 0x1B, to="ps3recomp_d3d12"); time.sleep(1); shot("x3 quit question")
    post(KEY, 0x1B); time.sleep(1); shot("x4 closed after the question")
    post(KEY, 0x70); time.sleep(1); shot("x5 open again")
    for _ in range(40):   # the row that changes the style, and back from the other one
        if page()[-1] == "System: Menus": break
        if page()[-1].split(":")[0] != "System": turn("E")
        else: turn("C")
    post(KEY, 0x27); time.sleep(1); shot("x6 Original from Modern")
    post(KEY, 0x25); time.sleep(1); shot("x7 Modern from Original")
    print("\n".join(re.findall(r"\[settings-ui\] 100 pictures.*", log.read_text(errors="replace"))))

def race_display():
    """A part moved one by one and with the button held; what the settings file says of it."""
    def at():
        m = re.search(r'^race_display = "(.*)"', toml.read_text(encoding="utf-8"), re.M)
        m = re.search(r"map:(-?\d+),(-?\d+),(\d+)", m[1] if m else "")
        return tuple(map(int, m.groups())) if m else (0, 0, 100)
    def see(what, ok):
        shot(f"rd {what}"); print(f"{what}: {at()}{'' if ok(*at()) else '  WRONG'}")
        if not ok(*at()): bad.append(what)
    want = "Driving: Race display" if style == "modern" else "RACE DISPLAY"
    for _ in range(25):
        if page() and page()[-1] == want: break
        if style != "modern": post(KEY, PGDN)
        else: turn("C" if page() and page()[-1].startswith("Driving") else "E")
    else: bad.append("page not found"); return
    post(KEY, RIGHT); post(KEY, DOWN)
    shot("rd part"); post(KEY, DOWN); post(KEY, DOWN)
    for _ in range(3): post(KEY, RIGHT)
    see("right three times", lambda x, y, s: x == 3)
    post(KEY, RIGHT, n=14)
    see("right held", lambda x, y, s: 20 < x < 150)
    post(KEY, LEFT, n=60); see("left held stops at the game's place", lambda x, y, s: x == 0)
    post(KEY, LEFT); see("left once", lambda x, y, s: x == -1)
    post(KEY, DOWN); post(KEY, LEFT); post(KEY, LEFT); see("up twice", lambda x, y, s: (x, y) == (-1, -2))
    post(KEY, DOWN); post(KEY, RIGHT); see("one percent larger", lambda x, y, s: (x, y, s) == (-1, -2, 101))
    if style != "modern":
        post(KEY, 0x0D); post(KEY, DOWN); shot("rd open list"); post(KEY, 0x0D); see("picked in the list", lambda x, y, s: s == 102)

def page(): return re.findall(r"\[settings-ui\] page (\S.*?)\r?\n", log.read_text(errors="replace"))
def top():
    """The first row shown and the last it can be, from the page's own log line."""
    m = re.findall(r"scrolled to (\d+) of (\d+)", log.read_text(errors="replace"))
    return (int(m[-1][0]), int(m[-1][1])) if m else None

bad = []
try:
    end = time.time() + 60
    while not (window("gt5p_settings") and window("ps3recomp_d3d12")) and time.time() < end and p.poll() is None: time.sleep(0.5)
    time.sleep(8)
    if only_hud: race_display()
    elif style == "modern": modern()
    else: shot("00 VIDEO")
    seen, k = ["VIDEO"], 1
    while style != "modern" and not only_hud and k < 20:
        post(KEY, PGDN)
        name = [x for x in page() if not x.startswith("ready")][-1]
        if name in seen: break
        seen.append(name); shot(f"{k:02d} {name}")
        if name == "DETAIL":   # the one page with more than 14 rows
            # Pictures cannot tell: the scene behind the page moves.
            def step(what, want, *a, **kw):
                post(*a, **kw); shot(f"{k:02d} {name} {what}"); t = top()
                ok = t is not None and (t[0] == 0 if want == "top" else t[0] == t[1] > 0)
                print(f"{name}: {what}: row {t[0] if t else '-'}{'' if ok else '  WRONG'}")
                if not ok: bad.append(f"{name}: {what}")
            down, up, low = (-120 & 0xFFFF) << 16, 120 << 16, (480 << 16) | 1097
            step("wheel down", "end", WHEEL, down, n=9)
            step("wheel up", "top", WHEEL, up, n=9)
            step("bar clicked low", "end", CLICK, 1, low)
            step("wheel up again", "top", WHEEL, up, n=9)
            step("wheel over the game", "end", WHEEL, down, n=9, to="ps3recomp_d3d12")   # as from the mouse
            step("wheel up over the game", "top", WHEEL, up, n=9, to="ps3recomp_d3d12")
        k += 1
    if style != "modern" and not only_hud: print("pages:", ", ".join(seen))
finally:
    if p.poll() is not None: bad.append(f"the game ended by itself ({p.returncode})")
    else: p.terminate(); p.wait(30)
print("FAIL " + "; ".join(bad) if bad else f"PASS: now look at the pictures in {out}")
sys.exit(bool(bad))
