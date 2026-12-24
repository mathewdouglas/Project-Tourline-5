"""SPU event acknowledge under the context's own line locks (SPU_COH_ACK_STRIPES), against real threads.
Builds event_ack.c with the runtime's spu_coherency.c. PS3RECOMP_DIR or scratch/runtime names the runtime.
  no event lost, none of a line already let go of, nothing written to a context after its end;
  the same without any lock has to fail, or the test sees nothing."""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path
R = Path(__file__).resolve().parents[2]; RT = Path(os.environ.get("PS3RECOMP_DIR") or R / "scratch/runtime")
cl = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
secs = sys.argv[1] if len(sys.argv) > 1 else "6"
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as t:
    exe = Path(t) / "event_ack.exe"
    subprocess.run([cl, "/nologo", "/O2", "/w", "/MD", "/std:c17", "/clang:-mavx2", f"/I{RT/'include'}", f"/I{RT/'runtime/spu'}", f"/I{RT}",
                    str(R / "scripts/test/event_ack.c"), f"/Fe:{exe}", f"/Fo:{t}/"], check=True)
    bad = 0
    for mode, want in ((0, 0), (1, 0), (2, 1)):
        rc = subprocess.run([str(exe), str(mode), secs]).returncode
        ok = rc == want; bad += not ok
        print("PASS" if ok else "FAIL", ("=0: all 64 locks", "=1: the context's own", "no lock is caught")[mode], flush=True)
print("event_ack:", "FAIL" if bad else "PASS"); sys.exit(bool(bad))
