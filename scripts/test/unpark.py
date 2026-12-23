"""Run the rules of src/gt5p_unpark_core.h on made-up seconds: when are SPU lanes tied to idle cores?

    python scripts/test/unpark.py
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <stdio.h>
#include <string.h>
#include "gt5p_unpark_core.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
/* n CPUs, two to a core; the first `full` busy, the rest idle and maybe parked. */
static void pc(UnparkCpu* c, int n, int full, double busy, bool parked) {
    for (int i = 0; i < n; i++) c[i] = UnparkCpu{i, i & ~1, 0, i < full ? busy : 2.0, i >= full && parked};
}
int main() {
    UnparkCpu c[16];
    /* gt5-recomp's reports: 2 of 10 CPUs do everything at 8 fps; 4 of 10 at 27 to 47 fps, not quite full. */
    pc(c, 10, 2, 99, false); CHECK(unpark_squeezed(c, 10, {8.4, 59.94, 200, 45}));
    pc(c, 10, 4, 70, true);  CHECK(!unpark_squeezed(c, 10, {35, 59.94, 280, 60})); CHECK(unpark_asleep(c, 10, {35, 59.94, 280, 60}));
    /* Not these: at full rate; a slow graphics card with little work; one thread at its limit; all CPUs in use;
     * the 30 fps cap held; the loading screen shows nothing. */
    pc(c, 10, 2, 99, true);
    CHECK(!unpark_squeezed(c, 10, {59.9, 59.94, 200, 45})); CHECK(!unpark_asleep(c, 10, {59.9, 59.94, 200, 45}));
    pc(c, 10, 4, 25, true);  CHECK(!unpark_asleep(c, 10, {30, 59.94, 100, 40}));
    pc(c, 10, 2, 99, true);  CHECK(!unpark_squeezed(c, 10, {30, 59.94, 200, 97})); CHECK(!unpark_asleep(c, 10, {30, 59.94, 200, 97}));
    pc(c, 10, 8, 95, false); CHECK(!unpark_squeezed(c, 10, {30, 59.94, 760, 70})); CHECK(!unpark_asleep(c, 10, {30, 59.94, 760, 70}));
    pc(c, 10, 2, 99, true);  CHECK(!unpark_squeezed(c, 10, {29.9, 29.97, 200, 45})); CHECK(!unpark_squeezed(c, 10, {0, 59.94, 200, 45}));
    pc(c, 2, 1, 99, true);   CHECK(!unpark_squeezed(c, 2, {20, 59.94, 100, 45}));

    /* Placement: the fast kind first, whole idle cores only, none twice. */
    for (int i = 0; i < 8; i++) c[i] = UnparkCpu{i, i < 4 ? i & ~1 : i, i < 4 ? 1 : 0, i == 0 || i == 5 ? 90.0 : 1.0, false};
    CHECK(unpark_place(c, 8, 0) == 0x0C); CHECK(unpark_place(c, 8, 1) == 0x10);
    CHECK(unpark_place(c, 8, 2) == 0x40); CHECK(unpark_place(c, 8, 3) == 0x80); CHECK(unpark_place(c, 8, 4) == 0);

    /* It helps: 30 s, then 5 minutes, then for good. */
    UnparkState s = {}; int t = 0, ties = 0, frees = 0, on_s = 0;
    for (; t < 3000; t++) {
        const int w = unpark_step(&s, !s.on, s.on ? 58 : 20);
        ties += w == UNPARK_TIE; frees += w == UNPARK_FREE; on_s += s.on; CHECK(w != UNPARK_GAVE_UP);
    }
    CHECK(ties == 3 && frees == 2 && s.on && on_s > 2950);
    /* It does not help: let go after 3 s, a minute's rest, and no fourth try. */
    memset(&s, 0, sizeof s); ties = 0; int gave = 0; on_s = 0;
    for (t = 0; t < 3000; t++) { const int w = unpark_step(&s, true, 30); ties += w == UNPARK_TIE; gave += w == UNPARK_GAVE_UP; on_s += s.on; }
    CHECK(ties == 3 && gave == 3 && !s.on && on_s == 9);
    /* One bad second alone does nothing. */
    memset(&s, 0, sizeof s); for (t = 0; t < 100; t++) CHECK(unpark_step(&s, t % 2 == 0, 30) == UNPARK_NOTHING);
    printf(bad ? "%d FAILED\n" : "PASS\n", bad); return bad != 0;
}
"""


def main():
    cl = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "h.cpp").write_text(HARNESS)
        subprocess.run([cl, "/nologo", "/std:c++17", "/O1", "/W3", "/WX", "/I", str(REPO / "src"), str(td / "h.cpp"),
                        "/Fe:" + str(td / "h.exe"), "/Fo:" + str(td / "h.obj")], check=True)
        return subprocess.run([str(td / "h.exe")]).returncode


if __name__ == "__main__":
    sys.exit(main())
