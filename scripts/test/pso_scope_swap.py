#!/usr/bin/env python3
"""Source wiring of the low-RAM pipeline scope swap (0.5.0, RSX_PSO_SCOPE_SWAP).

Checks the runtime patch and the port's sources, not a live run: the policy
(physical-memory threshold, overrides, log line), startup skipping the race
set, the release at race load and at race end, the menu set prepared again,
and the F3 profiler / F8 report hooks. The live measurements are in
docs/progress-gt5.md (0.5.0 low-RAM entry)."""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
patch = (ROOT / "patches" / "ps3recomp-5244db9-local.patch").read_text(encoding="utf-8", errors="replace")
key = "diff --git a/libs/video/rsx_d3d12_backend.c b/libs/video/rsx_d3d12_backend.c"
i = patch.index(key)
j = patch.find("\ndiff --git ", i + 10)
backend = "\n".join(l[1:] for l in patch[i:j].splitlines() if l.startswith("+"))
prof = (ROOT / "src" / "gt5p_profview.cpp").read_text(encoding="utf-8")
export = (ROOT / "src" / "gt5p_debug_export.cpp").read_text(encoding="utf-8")

fails = 0


def check(name: str, ok: bool) -> None:
    global fails
    print(f"{'PASS' if ok else 'FAIL'} {name}")
    fails += 0 if ok else 1


check("policy reads RSX_PSO_SCOPE_SWAP and RSX_LOW_RAM_GB",
      'getenv("RSX_PSO_SCOPE_SWAP")' in backend and 'getenv("RSX_LOW_RAM_GB")' in backend)
check("auto threshold defaults to 24 GB of physical memory",
      re.search(r"atof\(g\)\s*:\s*24\.0", backend) is not None and "ullTotalPhys" in backend)
check("decision is logged once as [low-ram]", "[low-ram] %.1f GB physical memory: pipeline scope swap" in backend
      and "InterlockedCompareExchange(&g_rsx_pso_scope_swap" in backend)
check("startup skips the race set under the swap", "if(pso_race_on() && !pso_scope_swap()) {" in backend)
check("race load releases outside the race index",
      "|| pso_scope_swap()) || !pso_warm_on()) return 0;" in backend and "if(index[0])pso_warm_keep_only(index);" in backend)
check("race end requests the menu swap",
      "if (pso_scope_swap()) InterlockedExchange(&s_scope_menu_request, 1);" in backend)
check("worker releases outside the menu index and prepares the menu set again",
      "if(menu_index[0])pso_warm_keep_only(menu_index);" in backend
      and "pso_startup_open(&startup,dir);fprintf(stderr,\"[pso-swap] menu set preparing again" in backend)
check("worker wakes for the request", "&& !scope_menu) {" in backend)
check("F8 report line carries scope_swap and phys_mb", "scope_swap=%d phys_mb=%ld" in backend)
check("profiler getter exported", "long rsx_d3d12_pso_prepared(void)" in backend)
check("profiler shows memory and the swap",
      "rsx_d3d12_pso_prepared()" in prof and "(low-RAM swap)" in prof and "K32GetProcessMemoryInfo" in prof)
check("report allowlist names the switches", '"RSX_PSO_SCOPE_SWAP", "RSX_LOW_RAM_GB"' in export)

print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
