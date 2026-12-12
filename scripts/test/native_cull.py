"""The car render job's native triangle loop (src/gt5p_native_cull.c, jump hook at b0196FF40
0xAF88) against the lifted loop, on captured real states of the cull (entry 0xAB00): each state
runs the whole cull to its return in both builds; local store, the return pc and every register
but the SPU ABI's volatile r2-r79 must match. Run once for the copy that computes fma through
doubles (default build) and once for an FMA copy (-mfma).

Capture first (game-derived data: keep it in scratch/):
    .venv\\Scripts\\python scripts\\diag\\spu_capture_patch.py b0196FF40 AB00
    (build) then a Rome race (gt5boot.ps1 -Route race -Tab 2) with
    GT5P_SPU_CAPTURE=scratch\\pv\\cullcap.bin GT5P_SPU_CAPTURE_N=60 GT5P_SPU_CAPTURE_GAP_MS=1500 GT5P_SPU_CAPTURE_AFTER_MS=0
    .venv\\Scripts\\python scripts\\diag\\spu_capture_patch.py --restore b0196FF40
Then (generated/ with spu_native_patch.py applied):
    .venv\\Scripts\\python scripts\\test\\native_cull.py [--states scratch\\pv\\cullcap.bin]

--batch compares the car geometry batch (GT5P_CAR_BATCH, gt5p_carbatch_ad30: 0xAD30 -> 0xB4E0
as one host call) with the lifted code, on the same 0xAB00 states run to the function's
return, and fails unless the batch completed batches natively. With --expand it also covers
smaller batches and both facing signs.

--geometry compares the default hooks, the original batch and the direct
projection/compaction path against the lift. It also checks coverage lookups
and all compaction masks for 1-16 triangles.
"""
from pathlib import Path
import argparse, os, struct, subprocess, sys, tempfile
root = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("--states", default=str(root / "scratch" / "pv" / "cullcap.bin"))
ap.add_argument("--reps", type=int, default=5)
ap.add_argument("--expand", action="store_true", help="also replay smaller batches and both facing signs from each captured input")
mode = ap.add_mutually_exclusive_group()
mode.add_argument("--table-only", action="store_true", help="compare the new coverage-table path with the existing native cull enabled on both sides")
mode.add_argument("--batch", action="store_true", help="compare the car geometry batch (GT5P_CAR_BATCH) with the lifted code")
mode.add_argument("--geometry", action="store_true", help="compare both car batch implementations against the lift")
ap.add_argument("--patterns", default="", help="with --expand: also each case with the batch's sample pattern set to each "
                "of these (comma list): 5 selects the coverage-table cull (0xB210) from the same captured input and "
                "table, 1 makes the plain native cull decline (the lifted loop finishes the batch)")
ap.add_argument("--irq", action="store_true", help="run every state with an SPU interrupt pending (batches must leave at the drain hop)")
a = ap.parse_args()
if a.expand:
    raw = Path(a.states).read_bytes()
    record_size = 24 + 128 * 16 + 0x40000
    if len(raw) % record_size:
        sys.exit("incomplete capture record")
    folder = Path(tempfile.mkdtemp(prefix="cull-expanded-", dir=root / "scratch"))
    expanded = folder / "states.bin"
    count = 0
    with expanded.open("wb") as out:
        for off in range(0, len(raw), record_size):
            record = raw[off:off + record_size]
            if record[:8] != b"SPUCAP1\0" or struct.unpack_from("<I", record, 8)[0] != 0xAB00:
                sys.exit("--expand requires cull-entry (0xAB00) states")
            line = struct.unpack_from("<I", record, 24 + 4 * 16)[0] & 0x3FFF0
            view = struct.unpack_from("<I", record, 24 + 5 * 16)[0] & 0x3FFF0
            ls = 24 + 128 * 16
            ntri = struct.unpack_from(">I", record, ls + line)[0]
            for n in sorted({v for v in (1, 2, 3, 4, 5, 7, 8, 15, 16, ntri // 2, ntri - 1, ntri) if 0 < v <= ntri}):
                for flip in (False, True):
                    for pat in [None] + [int(p) for p in a.patterns.split(",") if p]:
                        case = bytearray(record)
                        struct.pack_into(">I", case, ls + line, n)
                        case[ls + view + 1] = 0x01 if flip else 0xFF
                        if pat is not None:
                            case[ls + view] = pat  # the batch's sample pattern (the 0xAB00 hook reads it)
                        out.write(case)
                        count += 1
    a.states = str(expanded)
    print(f"expanded to {count} captured-input cases", flush=True)
lifted_src = (root / "generated/spu_lifted/b0196FF40/spu_recomp.c").read_text(encoding="utf-8")
if "gt5p_cull_af88" not in lifted_src or ((a.batch or a.geometry) and "gt5p_carbatch_ad30" not in lifted_src):
    sys.exit("the hook is not in generated/: run scripts/spu_native_patch.py")
env = dict(os.environ, BENCH_IGNORE_REGS="2-79")
env.pop("GT5P_NATIVE_GEOMETRY", None)
if a.geometry:
    env.pop("GT5P_CAR_BATCH", None)
    env.pop("GT5P_CAR_BATCH_STATS", None)
if a.irq:
    env["BENCH_IRQ_PENDING"] = "1"
if a.table_only:
    env["GT5P_NATIVE_CULL_TABLE"] = "1"
rc = 0
for fma in ("", "-mfma,"):
    print("== fma/fnms", "fused (-mfma)" if fma else "through doubles")
    variants = ["--variant", f"lifted={fma}/D{'NC_TABLE_FORCE_OFF' if a.table_only else 'NC_FORCE_OFF'}"]
    if a.geometry:
        variants += ["--variant", f"default={fma}/DSPU_DUMMY",
                     "--variant", f"batch={fma}/DNC_CAR_BATCH_TEST",
                     "--variant", f"geometry={fma}/DNC_CAR_BATCH_TEST,/DNC_GEOMETRY_TEST"]
    else:
        flag = "NC_CAR_BATCH_TEST" if a.batch else "NC_TABLE_TEST" if a.table_only else "SPU_DUMMY"
        variants += ["--variant", f"native={fma}/D{flag}"]
    r = subprocess.run([sys.executable, str(root / "scripts/test/spu_loop_bench.py"), "--image", "b0196FF40",
                        "--states", a.states, "--reps", str(a.reps), *variants], env=env)
    rc |= r.returncode
sys.exit(rc)
