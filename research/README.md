# Unmerged work

This branch (`research/unmerged`) is `feature/0.9.1` plus this folder. It keeps what was tried or studied on old branches and never went into a release, so that those branches could be removed (2027-01-01). Nothing in it is built or shipped. Do not merge the branch; take out what you need.

| Folder | What it is | Made | State |
| --- | --- | --- | --- |
| `codebase-review/` | `feature-ideas-2026-12.md`: 12 ranked feature ideas and more. The diff also has the first text of the codebase review; the newer one is `docs/codebase-review-2026-12.md` | 2026-12-26 | Ideas. Several are in by now (seat, HDR, telemetry) |
| `car-render-work/` | What a crowded Monza start draws and why: tools that replay W6's saved scenes (`w6_asset_replay.py`, `w6_reject_replay.py`), and the finding that simpler models for far cars would be the next thing to try | 2026-12-04 | Research, 01.04 only |
| `pipeline-first-use/` | How long a pipeline's first use takes, and counters for the command walker's work (`walkacct_*`). Found no repeated host work of 1 ms or more | 2026-12-03 | Done; the tools are for 0.3.4's source |
| `native-w4-geometry/` | Skinning, culling and dynamic triangles of W4 in AVX2. Exact on 384 recorded jobs and 1.4 to 1.9 times as fast offline, never run in the game | 2026-12-13 | See "Tried and not kept" in `AGENTS.md` (`GT5P_NATIVE_GEOMETRY`, `GT5P_NATIVE_SKIN`) before going on |

To use one, make a branch at the commit it began from and apply it:

```
git switch -c try-it <base>
git apply research/<folder>/changes.diff      # copy the file out first
```

| Folder | Old branch | Base | Last commit |
| --- | --- | --- | --- |
| `codebase-review/` | `research/codebase-review-2026-12` | `0d1b11d9` | `552862ad` |
| `car-render-work/` | `research/car-render-work` | `eb73dcd5` | `9c4eaf95` |
| `pipeline-first-use/` | `research/grok-pipeline-first-use` | `ba806f5c` | `00b78c1d` |
| `native-w4-geometry/` | `t3/native-w4-geometry-opcodes` | `25f5b346` | `b19ba35f` |

`commits.txt` lists each one's commits.
