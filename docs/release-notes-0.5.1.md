# Project Tourline 5 â v0.5.1 Release Notes (draft, 2026-12-12)

A bug-fix release on 0.5.0: two runtime fixes, nothing else changed.

## Fixed

- **Opening movie freezing (#102):** the opening movie could stop after a few seconds while the game kept running, on both engines, most often on PCs with 5 to 8 CPUs. It was a deadlock in the runtime's SPU task handling. On the CPU layouts that froze 23 of 30 times before, the movie played through in 10 of 10 runs (`SPURS_TASK_START_FIX=0` rollback).
- **Blank names in race standings:** most rows of the race standings board had no driver name, the player's included (a 0.5.0 regression from the #110 fix). The renderer now keeps each name's image when it frees it (`RSX_RT_EVICT_WW_DRAW=0` rollback).

---

## Verification Summary

To be filled in from the release build and gate.
