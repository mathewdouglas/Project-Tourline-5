# Scratch cleanup record

## Ongoing retention policy (user instruction, 2026-11-30)

Housekeeping is part of each build, test and benchmark run, including failure
and cancellation paths. Use a run-owned manifest and `finally`/exit handling;
do not delete unrelated files just because their name or age resembles a test.
Reuse disposable harness directories instead of leaving a new build or copied
fixture for every test case.

Retain the published baseline, current working build/runtime/profile, one
executable/map per required hash, compact raw results and configuration/hash
metadata, selected screenshots and unresolved failure repros needed for review.
Never remove source changes, game inputs/installations, saves, shared shader
caches or another active run's outputs. Unique helper scripts and reference
captures require inspection before retirement. Keep evidence files referenced
by an open review until that review finishes; `scratch/pv/` is not disposable
as a whole.

Clean newly created transient fixtures through their ordinary self-cleaning
lifecycle. Send superseded retained builds/captures and duplicate artifacts to
the Windows Recycle Bin, following the user's preference. Resolve every target
against its intended root; reject paths outside it and reparse points, and do
not touch a running process's dependencies. Never empty the Recycle Bin without
an explicit user instruction. Recycling is recoverable but does not reclaim
space until the user empties it.

Check system/temp/output free space before and after each run. Keep a 15 GiB
reserve for large builds/captures, allowing for the estimated peak output and
temporary files. Prefer the roomier staging drive; if scoped cleanup does not
leave enough headroom, stop creating large outputs and report the shortage.
Do not wait until the disk is full. Include a brief retained-path/cleanup/free-
space summary at every coordinator checkpoint.

The 2026-11-30 cleanup recycled obsolete profiling/harness builds, old RenderDoc
outputs, retired worktrees and local 0.3.2 release staging. The current 0.3.4
runtime/profile/builds, performance evidence, source, game installations and
saves were preserved. Some retired worktree source skeletons were retained
because they contain junctions into active inputs. Local manifests are under
the main checkout's `scratch/architecture-review/` directory. Historical paths
can refer to recycled artifacts; record that fact rather than changing the
original measurement.

## 2026-10-19

The user requested removal of unneeded scratch data. The folder contained
29,329 files / 25,279,624,018 bytes (23.54 GiB) before cleanup.

Sent 15,439,331,542 bytes (14.38 GiB), across 1,880 file/directory targets, to
the Windows Recycle Bin. Afterwards `scratch/` contained approximately
20,610 files / 9.16 GiB, including the small local cleanup manifests. This is
a reduction in the working folder, not a claim that disk space was reclaimed;
the Recycle Bin must be emptied to reclaim its occupied space. Automatic
approval review blocked the initial permanent bulk deletion with the generic
reason "blocked by policy"; recoverable recycling succeeded instead.

Removed from the working folder:

- Obsolete scratch-only generated-code snapshots and old executable baselines.
- Historical device-removal image/log dumps and the old `cap41b` capture set.
- Repeated `scratch/pv/cap_*` output, except `cap_hudnative87` and
  `cap_rd_racehudpin87` retained for the recent map investigation.
- Reproducible `debug-export-test-*` fixture directories and old performance
  output. The diagnostic source `scratch/perf/f8c0.c` was preserved.
- Top-level historical `.out`/`.err` logs, old `ppu_recomp*.orig` copies and
  the before-inline executable/map.
- Failed/superseded RPCS3 road captures: `rpcroad_frame11673.rdc` and
  `rpcroadnext_frame5228..5231.rdc`, plus the duplicate water frame 4112.
  Historical progress entries can still refer to these removed artifacts.

Preserved:

- `scratch/rdoc/hsrroad-reference.rrc.gz` and its useful RenderDoc replay
  `rpcroadreplay_frame187.rdc`.
- Other standalone RenderDoc captures, including the recent race/map capture,
  and all three original reference captures under `scratch/renderdoc/`.
- Recent race images/logs, extracted process-35540 reports, diagnostic helper
  scripts and the remaining small investigations.
- All shader-cache directories, including isolated test caches under scratch.
- Original debug exports under `logs/debug/`, the current `build/`, active
  `generated/`, original game data and tracked files.

Every target was resolved and checked to be a descendant of the exact workspace
`scratch` directory before recycling; reparse points were rejected. The local
plan/result are in `scratch/cleanup-20261019-{plan,result}.json` (gitignored).
No running game was found. Existing RenderDoc processes were left alone.

For future cleanup, preserve reusable reference frames and current open-bug
evidence first. Test fixtures and duplicate capture outputs can be regenerated;
unique helpers and captures should be inspected before removal. Existing
historical documentation is evidence of earlier measurements, not a guarantee
that every scratch artifact remains on disk.
