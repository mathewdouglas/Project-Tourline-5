"""hdr_view.py: look at and check an HDR picture (RSX_HDR) on a normal monitor.

    python scripts/diag/hdr_view.py <capture folder> [--paper 200] [--peak 1000] [--png out.png]

The folder is one frame of RSX_CAP (backbuffer.bmp, hdr_scene_WxH.raw, hdr_out_WxH.raw). Prints how much of
the picture is above white and how bright it gets, and computes the output again from the first two files as
rsx_hdr.h's shader does (only when the picture is not scaled): the difference should be a step or two of 1023.
The PNG has the picture as a normal monitor shows it, the same exposed three stops down (what is still bright
is above white), and a map: grey up to white, then blue, green, yellow, red to the peak. Needs Pillow."""
import argparse, glob, os, re, struct, sys

M1, M2, C1, C2, C3 = 0.1593017578125, 78.84375, 0.8359375, 18.8515625, 18.6875
def pq_nits(v):
    p = v ** (1 / M2)
    return 10000 * (max(p - C1, 0) / (C2 - C3 * p)) ** (1 / M1)
def nits_pq(n):
    y = min(max(n / 10000, 0), 1) ** M1
    return ((C1 + C2 * y) / (1 + C3 * y)) ** M2
def smooth(a, b, x):
    t = min(max((x - a) / (b - a), 0), 1)
    return t * t * (3 - 2 * t)
BACK = ((1.660491, -0.587641, -0.072850), (-0.124550, 1.132900, -0.008349), (-0.018151, -0.100579, 1.118730))
WIDE = ((0.627404, 0.329283, 0.043313), (0.069097, 0.919540, 0.011362), (0.016391, 0.088013, 0.895595))
def mul(m, c): return [sum(r[i] * c[i] for i in range(3)) for r in m]

def expected(f, h, paper, peak):
    d = max(abs(f[i] - min(max(h[i], 0), 1)) for i in range(3))
    k = 1 - smooth(2.5 / 255, 10 / 255, d)
    n = [paper * ((1 - k) * f[i] ** 2.2 + k * max(h[i], 0) ** 2.2) for i in range(3)]
    m, knee = max(n), max(paper, 0.6 * peak)
    room = max(peak - knee, 1)
    if m > knee:
        s = (knee + room * (1 - 2.718281828459045 ** (-(m - knee) / room))) / m
        n = [x * s for x in n]
    return [nits_pq(max(x, 0)) for x in mul(WIDE, n)]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir"); ap.add_argument("--paper", type=float, default=200); ap.add_argument("--peak", type=float, default=1000)
    ap.add_argument("--png"); ap.add_argument("--step", type=int, default=2)
    a = ap.parse_args()
    from PIL import Image
    out = glob.glob(os.path.join(a.dir, "hdr_out_*.raw"))
    if not out: sys.exit("no hdr_out_*.raw: was RSX_HDR on?")
    w, h = map(int, re.search(r"_(\d+)x(\d+)\.raw", out[0]).groups())
    o = open(out[0], "rb").read()
    sc = glob.glob(os.path.join(a.dir, "hdr_scene_*.raw"))
    s = open(sc[0], "rb").read() if sc else None
    same = bool(sc) and f"_{w}x{h}.raw" in sc[0]
    bb = Image.open(os.path.join(a.dir, "backbuffer.bmp")).convert("RGB")
    same = same and bb.size == (w, h)
    px = bb.load()
    lut = [pq_nits(i / 1023) for i in range(1024)]
    cols, rows = range(0, w, a.step), range(0, h, a.step)
    pic = [Image.new("RGB", (len(cols), len(rows))) for _ in range(3)]
    pp = [p.load() for p in pic]
    above, top, n, worst, bad, scene_over, scene_top = 0, 0.0, 0, 0, 0, 0, 0.0
    for j, y in enumerate(rows):
        for i, x in enumerate(cols):
            v = struct.unpack_from("<I", o, (y * w + x) * 4)[0]
            q = (v & 1023, v >> 10 & 1023, v >> 20 & 1023)
            c = [max(t, 0) for t in mul(BACK, [lut[t] for t in q])]
            m = max(c); n += 1; above += m > a.paper * 1.05; top = max(top, m)
            if s:
                hd = struct.unpack_from("<3e", s, (y * w + x) * 8)
                scene_over += max(hd) > 1.02; scene_top = max(scene_top, max(hd))
                if same:
                    e = expected([t / 255 for t in px[x, y]], hd, a.paper, a.peak)
                    d = max(abs(round(e[t] * 1023) - q[t]) for t in range(3)); worst = max(worst, d); bad += d > 3
            enc = lambda l: int(255 * min(l, 1) ** (1 / 2.2) + 0.5)
            pp[0][i, j] = tuple(enc(t / a.paper) for t in c)
            pp[1][i, j] = tuple(enc(t / a.paper / 8) for t in c)
            r = m / a.paper
            if r <= 1.05: pp[2][i, j] = (enc(r * 0.5),) * 3
            else:
                g = min((m - a.paper) / max(a.peak - a.paper, 1), 1)
                pp[2][i, j] = (0, int(255 * g * 4), 255) if g < 0.25 else (0, 255, 0) if g < 0.5 else (255, 255, 0) if g < 0.75 else (255, 0, 0)
    print(f"{w}x{h}: {100 * above / n:.2f}% above white, brightest {top:.0f} nits" +
          (f"; 3D picture: {100 * scene_over / n:.2f}% above 1, highest {scene_top:.2f}" if s else "; no 3D picture"))
    if same: print(f"output against the formula: worst {worst} of 1023, {100 * bad / n:.3f}% more than 3")
    if a.png:
        t = Image.new("RGB", (pic[0].width, pic[0].height * 3))
        for k, p in enumerate(pic): t.paste(p, (0, k * pic[0].height))
        t.save(a.png); print(a.png)
    return 1 if same and bad > n / 1000 else 0
if __name__ == "__main__": sys.exit(main())
