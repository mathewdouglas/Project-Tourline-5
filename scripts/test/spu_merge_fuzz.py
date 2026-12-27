"""The merged SPU programs (scripts/spu_w6_merge.py, TARGETS_SWITCHED) against the blocks one by one, from random states.
Takes generated/spu_lifted as it is after the lift, merges copies and compares every block of every program.
  python scripts/test/spu_merge_fuzz.py [--gen DIR] [--states N] [--seed N] [--jobs N] [--patience N] [program ...]

TOO FEW BLOCKS: under 60% compared, the others did not end from random states. More --states and --patience help."""
import argparse, concurrent.futures as cf, json, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path
R = Path(__file__).resolve().parents[2]; sys.path.insert(0, str(R / "scripts"))
import spu_w6_merge as M, spu_selfloop as L
RT = Path(os.environ.get("PS3RECOMP_DIR") or R / "scratch/runtime")
CL = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
ap = argparse.ArgumentParser(); ap.add_argument("--gen", default=str(R / "generated/spu_lifted")); ap.add_argument("--states", default="8")
ap.add_argument("--seed", default="1"); ap.add_argument("--patience", default="2"); ap.add_argument("--jobs", type=int, default=4); ap.add_argument("--target", default="BCUS98114-v104"); ap.add_argument("names", nargs="*")
A = ap.parse_args(); G = Path(A.gen)
math_images = set(json.loads((R / "config/targets.json").read_text(encoding="utf-8"))[A.target].get("audio_extended_zero_images", []))

def plain(name):
    """The program before any merge: the newest file, with later steps taken out."""
    f = G / name / "spu_recomp.c"; t = f.read_text(encoding="utf-8", errors="replace")
    for tag in (".selfloop.orig", ".w6merge.orig"):
        o = f.with_name(f.name + tag)
        if o.is_file() and (L_MARK in t or M.MARK in t): t = o.read_text(encoding="utf-8", errors="replace")
    if M.MARK in t or L_MARK in t: sys.exit(f"{name}: no file from before the merge")
    return t
L_MARK = "/* spu_selfloop begin */"

# Of two NaNs x86 keeps the first operand, and which one that is is the compiler's choice. Random states are full of
# them, so here every float result that is a NaN gets the same bits on both sides.
FLOATS = ("fa", "fs", "fm", "fma", "fms", "fnms", "fi", "frds"); DOUBLES = ("dfa", "dfs", "dfm", "dfma", "dfms", "dfnms", "dfnma", "fesd")
INCLUDE = '#include "../../runtime/spu/spu_helpers.h"'
def one_nan(f):
    t = f.read_text(encoding="utf-8"); assert t.count(INCLUDE) == 1
    t = re.sub(rf"\bspu_({'|'.join(FLOATS + DOUBLES)})\(", r"cz_\1(", t)
    for fn, un in (("w6_around", "w6_au"), ("spu_sl_round", "spu_sl_u")):
        t = re.sub(rf"(u128 {fn}\(__m256d v\) \{{ return ){un}\((.*?)\); \}}", rf"\1cz({un}(\2)); }}", t)
    w = "static __forceinline u128 cz(u128 v) { for (int i = 0; i < 4; i++) if ((v._u32[i] & 0x7FFFFFFFu) > 0x7F800000u) v._u32[i] = 0x7FC00000u; return v; }\n"
    w += "".join(f"#define cz_{x}(...) cz(spu_{x}(__VA_ARGS__))\n" for x in FLOATS)
    w += "static __forceinline u128 czd(u128 v) { for (int i = 0; i < 4; i += 2) if ((v._u32[i] & 0x7FFFFFFFu) > 0x7FF00000u || ((v._u32[i] & 0x7FFFFFFFu) == 0x7FF00000u && v._u32[i + 1])) v._u32[i] = 0x7FF80000u, v._u32[i + 1] = 0; return v; }\n"
    w += "".join(f"#define cz_{x}(...) czd(spu_{x}(__VA_ARGS__))\n" for x in DOUBLES)
    f.write_text(t.replace(INCLUDE, INCLUDE + "\n" + w), encoding="utf-8", newline="")

def one(name, tmp):
    src = plain(name); d = Path(tmp) / name; out = []
    for side in ("old", "new"):
        p = d / side / name; p.mkdir(parents=True); shutil.copy(G / name / "spu_recomp.h", p / "spu_recomp.h"); (p / "spu_recomp.c").write_text(src, encoding="utf-8", newline="")
    with open(os.devnull, "w") as nul:
        so, sys.stdout = sys.stdout, nul
        try: M.merge_file(d / "new" / name / "spu_recomp.c", "", switched=True); L.patch_dir(d / "new", "")
        finally: sys.stdout = so
    for side in ("old", "new"): one_nan(d / side / name / "spu_recomp.c")
    f = d / "old" / name / "spu_recomp.c"
    for x in (f, f.with_name("spu_recomp.h")): x.write_text(x.read_text(encoding="utf-8").replace(f"gt5p_{name}_", f"old_{name}_"), encoding="utf-8", newline="")
    return d

def build_run(name, d):
    inc = [f"/I{x}" for x in (RT / "runtime/spu", R / "src", R / "generated", RT / "include", RT / "runtime/memory")]
    opt = ["/nologo", "/O2", "/std:c17", "/MD", "/w", "/utf-8", "-msse4.1", "/D_CRT_SECURE_NO_WARNINGS", "/DSPU_CODEGEN_HELPERS", "/DSPU_LS_NO_PROBES"]
    aud = ["/DGT5P_AUDIO_EXTENDED_RANGE_BUILD=0", "/DGT5P_AUDIO_EXTENDED_ZERO=1", f"/FI{R / 'src/gt5p_spu_audio_math.h'}"] if name in math_images else []
    objs = []
    for side in ("old", "new"):
        o = d / f"{side}.obj"; objs.append(str(o))
        subprocess.run([CL, "/c", *opt, *aud, *inc, str(d / side / name / "spu_recomp.c"), f"/Fo{o}"], check=True, capture_output=True, text=True)
    exe = d / "fuzz.exe"
    link = [CL, *opt, *inc, f"/DOLD_REG=old_{name}_spu_recomp_register", f"/DNEW_REG=gt5p_{name}_spu_recomp_register", str(R / "scripts/test/spu_merge_fuzz.c"), *objs, f"/Fo{d}/", f"/Fe{exe}"]
    r = subprocess.run(link, capture_output=True, text=True)
    want = sorted(set(re.findall(r"undefined symbol: (\w+)", r.stdout + r.stderr)))
    if r.returncode and want:      # the native replacements and their switches: "not taken" on both sides
        st = d / "stubs.c"; st.write_text("".join(f"int {w};\n" if w.startswith("g_") else f"int {w}(void) {{ return 0; }}\n" for w in want))
        r = subprocess.run([*link, str(st)], capture_output=True, text=True)
    r.check_returncode()
    res = []
    for avx in ("1", "0"):
        go = lambda n, p: subprocess.run([str(exe), n, A.seed, p], capture_output=True, text=True, env={**os.environ, "GT5P_SPU_W6_AVX2": avx})
        r = go(A.states, A.patience)
        if "TOO FEW" in r.stdout and not os.environ.get("FUZZ_ONLY"): r = go(str(int(A.states) * 4), "20")
        res.append((r.returncode, f"{name} (AVX2 {'on' if avx == '1' else 'off'}) {r.stdout.strip()}{'' if r.returncode in (0, 1) else f' EXIT CODE {r.returncode & 0xFFFFFFFF:#x} ' + r.stderr.strip()[-300:]}"))
    return res

names = A.names or [n for n in M.TARGETS_SWITCHED if (G / n / "spu_recomp.c").exists()]; bad = 0
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
    dirs = {n: one(n, tmp) for n in names}
    with cf.ThreadPoolExecutor(A.jobs) as ex:
        fu = {ex.submit(build_run, n, d): n for n, d in dirs.items()}
        for f in cf.as_completed(fu):
            try:
                for rc, text in f.result(): bad += rc != 0; print(text, flush=True)
            except subprocess.CalledProcessError as e: bad += 1; print(fu[f], "BUILD FAILED", (e.stdout or "")[-1500:], (e.stderr or "")[-1500:], flush=True)
print("spu_merge_fuzz:", "FAIL" if bad else "PASS"); sys.exit(bool(bad))
