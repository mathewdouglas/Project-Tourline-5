"""The native pieces of the job manager (src/gt5p_native_wws.c) against the lifted code, offline.

Made-up states cover the rare paths (transfers still under way, lost atomics, buffers in the way). With --rec,
states recorded in a race (GT5P_WWS_REC=<file>) are run as they were and with random changes. Same commands in the
same order, same local store, same results; see quiet() in native_wws.c for what is left out.

    python scripts/test/native_wws.py [--rounds 200000] [--rec scratch/wws_104.rec] [--jobs 6]
"""
import argparse, os, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]; sys.path.insert(0, str(ROOT / "scripts"))
import target
CL = r"C:\Program Files\LLVM\bin\clang-cl.exe"
a = argparse.ArgumentParser(); a.add_argument("--rounds", type=int, default=200000); a.add_argument("--rec", default=""); a.add_argument("--jobs", type=int, default=4)
a.add_argument("--only", default=""); a.add_argument("--keep", default=""); a.add_argument("--opt", default="/O2"); a = a.parse_args()
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5")); GEN = ROOT / "generated/spu_lifted/wwsjob"
img = next(p for p in (ROOT / "analysis/spu/wwsjob.bin", ROOT / "scratch/wws.bin") if p.exists())
with tempfile.TemporaryDirectory(dir=ROOT / "scratch", ignore_cleanup_errors=True) as t:
    exe = Path(a.keep or t) / "native_wws.exe"
    r = subprocess.run([CL, "/nologo", a.opt, "-msse4.1", "/w", "/DSPU_LS_NO_PROBES", f"/I{ROOT / 'src'}", f"/I{RT / 'runtime/spu'}", f"/I{RT / 'include'}", f"/I{GEN}",
                        str(ROOT / "scripts/test/native_wws.c"), str(GEN / "spu_recomp.c"), f"/Fo{t}\\", f"/Fe{exe}"], capture_output=True, text=True)
    if r.returncode: sys.exit(r.stdout[-6000:] + r.stderr[-6000:])
    env = dict(os.environ); env.pop("GT5P_NATIVE_WWSJOB", None)
    if a.only: env["WWS_ONLY"] = a.only
    n = max(1, a.jobs)
    ps = [subprocess.Popen([str(exe), str(img), str(a.rounds // n), a.rec, str(k)], stdout=subprocess.PIPE, text=True, env=env) for k in range(n)]
    bad = 0
    for k, p in enumerate(ps):
        try: out = p.communicate(timeout=600)[0]
        except subprocess.TimeoutExpired: p.kill(); out = p.communicate()[0] + "timed out\n"
        bad |= p.returncode != 0
        if k == 0 or p.returncode: print(f"part {k}:\n{out}", end="")
print("native_wws:", "FAILED" if bad else f"ok, {n} parts")
sys.exit(bad)
