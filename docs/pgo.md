# Profile-guided builds (PGO)

A PGO build compiles `gt5.exe` twice. The first build is instrumented: it
counts every branch. One run of the game writes those counts to a profile. The
second build reads the profile and lays out code by how it actually runs:

- hot code is packed together;
- branches are ordered the way they usually go;
- inlining goes where the calls are;
- code that never ran is compiled for size.

This covers the lifted PPU code, the lifted SPU code and the runtime alike,
since all three compile through the same compiler launcher.

The approach follows Soulbrandt's `tools/pgo` and its docs/58 (MIT,
JonathanDC64/Soulbrandt). The scripts here are written for this build.

## Commands

Ordinary 01.04 builds now use `scratch/pgo/gt5.profdata` by default when present
(`GT5P_PGO_AUTO=ON`). Run `scripts\build.cmd -DGT5P_PGO_AUTO=OFF` for an unprofiled
build; the next ordinary `build.cmd` invocation restores automatic PGO. Checkouts
without a profile build unprofiled, and other game targets are unchanged. Explicit
compiler launchers take precedence. The private profile is copied by content hash,
so changing it rebuilds affected objects. Refresh it after changing compiled sources.
`pgo.py ab` always disables automatic PGO for its baseline.

A profile fits only the `GT5P_PPU_FAST` setting it was made with (on by default since
2026-12-23): make a new one after changing it.

```
.venv\Scripts\python scripts\pgo\pgo.py gen          # build_pgo_gen\gt5.exe, instrumented (2 jobs)
.venv\Scripts\python scripts\pgo\pgo.py play         # High Speed Ring race route; counts -> scratch\pgo\profraw
.venv\Scripts\python scripts\pgo\pgo.py play --routes hsr,rome,eiger,carlist
.venv\Scripts\python scripts\pgo\pgo.py merge        # -> scratch\pgo\gt5.profdata
.venv\Scripts\python scripts\pgo\pgo.py use          # build_pgo_use\gt5.exe, optimised (4 jobs)
.venv\Scripts\python scripts\pgo\pgo.py ab           # alternating frame tests: build\ vs build_pgo_use\
.venv\Scripts\python scripts\pgo\pgo.py ab --route carlist --rounds 2
.venv\Scripts\python scripts\pgo\pgo.py clean-gen    # delete build_pgo_gen\ once merged
```

`play --routes` trains each selected route per run; all four pass through the menus and
loading, while the car-list route stays on the car list. A route that does not produce a
fresh frame sample fails instead of being reported as completed training. Preserve or move
old `scratch/pgo/profraw` and `gt5.profdata` before training changed sources: `merge` consumes
every raw profile in that folder.
Both `gen` and `use` refresh their CMake options from the normal build on every invocation;
reusing a profile-directory path cannot retain an older experiment's build options.

`ab --route hsr|rome|eiger|carlist` now measures process CPU as well as frame pacing.
CPU milliseconds per frame divide aggregate CPU time across all threads by the measured
frame intervals; CPU cores report aggregate CPU seconds divided by wall seconds. Read both:
a build that draws more frames can use more CPU per second while using less per frame.
Results are saved as `scratch/pgo/ab-<route>.txt` and the latest `ab.txt`. These comparisons
are against the normal non-PGO build of the same sources, not against an older PGO release.

| Step | Time here (i5-12400F, 16 GB) | Notes |
|---|---|---|
| `gen` | about 20 min at 2 jobs | Configured like `build\` (target, runtime, `GT5P_*` options). The exe is 394 MB. Four jobs risks running out of memory on 16 GB. |
| `play` | about 3 min | Runs `gt5boot.ps1 -Route race -FrameTest` (boot, menus, car list, loading, 60 s of racing). The instrumented game races at about 17 FPS. 54 MB of counts. |
| `merge` | seconds | 59 MB profile. |
| `use` | about 12 min at 4 jobs | Prints how many functions no longer match the profile (0 when the sources and lift are the ones it was made from). |
| `ab` | about 25 min for 4 rounds | Rebuilds `build\` first so both sides have the same sources. Each round runs both builds, and the order flips every round. |

- **Paths**: `build_pgo_*\` are ignored (`build_*/`); the profile lives in
  `scratch\pgo\`. It is made by running the game, so it is derived data like
  the lift and is never committed.
- **Running it**: `gt5boot.ps1 -Exe <path>` runs any build;
  `build_pgo_use\gt5.exe` also runs directly like `build\gt5.exe`.

## How it works

- **Compiler launcher**: `scripts\pgo\pgocc.py` is set as
  `CMAKE_C_COMPILER_LAUNCHER` and `CMAKE_CXX_COMPILER_LAUNCHER` of the PGO build
  folders only. It puts the profile flags into every compile command, so a new
  profile path recompiles everything. CMake's own try_compile checks run
  without them.
- **IR instrumentation**: `-fprofile-generate` / `-fprofile-use`, with
  `-static-func-full-module-prefix=false` so a profile fits a checkout in
  another folder.
- **Continuous mode**: `LLVM_PROFILE_FILE=...gt5-%p%c.profraw`, with
  `-runtime-counter-relocation` and value profiling off. Counts are written
  while the game runs, so the test script's kill loses nothing.
- **The instrumented link**: clang's `clang_rt.profile-x86_64.lib` is built
  `/MT`, and the game is `/MD`. `gen` passes `/LIBPATH` and
  `/NODEFAULTLIB:libcmt.lib` through lld-link's `_LINK_`. Soulbrandt also
  needed a `getenv` thunk; this build does not, because it does not override
  `__imp_getenv`.
- **Staleness**: a profile fits the sources and lift it was made from.
  Changed functions lose their counts (clang's "hash mismatch" warning), and
  everything else keeps its counts. Re-run `gen`, `play` and `merge` after a
  re-lift or larger source changes.
- **Layout and antivirus**: `src/main.cpp` is compiled without the profile
  and `gt5p` links with `/call-graph-profile-sort:no`, so `main.cpp`'s code
  stays at the start of `.text`. With the profile, Bitdefender flagged every
  PGO release 0.1.4-0.1.10; with both changes it is clean at the same FPS
  ([release-av.md](release-av.md); `GT5P_PGO_PROFILE_MAIN=1`,
  `-DGT5P_PGO_CG_SORT=ON` restore the old layout).

## Measured (2026-11-12)

Same sources (main 6066fe8 plus these scripts), same runtime (main's patch),
same lift. The profile came from one High Speed Ring race route.

**High Speed Ring frame test** (`pgo.py ab`, 4 rounds, 40 s windows):

| | normal | PGO | PGO - normal | rounds PGO better |
|---|---|---|---|---|
| FPS | 53.45 | 56.65 | +3.20 (+6.0%) | 4 of 4 |
| late (>20 ms) | 24.1% | 13.2% | -10.9 points (-45%) | 4 of 4 |
| p99 interval | 32.4 ms | 32.8 ms | +0.4 ms | 1 of 4 |
| FIFO walk | 8.79 ms | 7.54 ms | -1.26 ms (-14%) | 4 of 4 |

Every PGO run (56.5-56.8 FPS) was above every normal run (53.1-54.0). This
machine's usual spread between runs is about 5 FPS, but within this
interleaved set each side varied by under 1 FPS. The picture and race state
match (same HUD and speed, lap timer within 0.3 s). Both builds logged the
same 16 SPU microstep lines and no faults.

**Arcade car list**, out of sample (the profile only passed through it):
alternating A, B, B, A, mean of the last 35 s:

| Run | FPS |
|---|---|
| normal A1 | 49.2 |
| PGO B2 | 51.0 |
| PGO B3 | 50.9 |
| normal A4 | 50.1 |

That is about +2.5%; the car list is held by the SPU job chain (workload 4).

**Not measured**: other tracks, Eiger in rain, menus beyond the route, and a
profile merged from several routes.

## Mixed-route refresh (2026-11-22)

The 01.04 profile trained on HSR, Rome, Eiger and the Fiat car list fits the final
sources (zero lost function counts). Against the same-source unprofiled build,
HSR uses 9.0% less CPU per frame, the Fiat list 4.8% less and Eiger rain 9.2% less.
HSR and the car list improve pacing, but Eiger's p99 worsens in both pairs and its
mean FPS drops. The user accepted that tradeoff and selected it as the default local
01.04 profile. Full results and sample limitations are in
the newest entry of [progress-gt5.md](progress-gt5.md).

## Releases

`scripts\release\clean_build.py` defaults to the private checkout's
`scratch/pgo/gt5.profdata` for 01.04 when present. `--profile <profdata>` selects another
profile, and `--no-profile` explicitly opts out. All existing profile-fit checks remain.
The script builds the player ZIP
profile-guided. The profile is one more private input, like the ELF: the clean
clone's own `scripts\pgo\pgocc.py` compiles everything with it, and
`release.ini` in the ZIP records its SHA-256 (`pgo_profile_sha256`).

Releases use `scripts/release/release.py`, which does all of this in order
([release-process.md](release-process.md)). By hand, make the profile from the
release's sources:

1. Check out the release tag in a development checkout. Its `generated\` must
   be the tag's lift with every post-lift step applied. `pgo.py gen` and
   `use` refuse a lift that misses one.
2. `pgo.py gen`, `play`, `merge` (about 25 minutes).
3. `clean_build.py --private <checkout> --work <new folder> --profile <checkout>\scratch\pgo\gt5.profdata`.

`clean_build.py --prepare-only` makes a folder where `pgo.py gen`, `play` and
`merge` can run without compiling the ordinary build first, and
`--from-prepared --profile ...` then builds that same folder.

`clean_build.py` reads clang's per-function warnings from the build log
(`build.log` in the work folder):

| Count | Meaning | Limit |
|---|---|---|
| lost counts (hash mismatch) | a function that ran while profiling has a different body now | 0 (`--profile-max-stale`) |
| no record | code the profiling run never loaded: the launcher (another exe), the settings page, debug export, glyph art | 2000 (`--profile-max-missing`) |

A profile that fits these sources gives no lost counts and about 500 functions
with no record. A profile from other sources misses tens of thousands.

**First test (2026-11-13)**: the profile behind the measurements above failed
this check with 25 functions that lost counts. They were the hot loops of
bodies `b01697100` and `b0196FF40`: this checkout's `generated\` had never had
`spu_regpromo.py` and `spu_region.py` applied, and the release lift applies
them. Both sides of the A/B used the same lift, so the High Speed Ring result
stands. `spu_region` targets an Eiger loop that does not run there, and the
promoted copies are off by default. After the two steps were applied, the dev
lift was byte-identical to the release lift, and the profile was made again.
The release test then passed (0 lost counts, 435 without a record), and its
packaged `gt5.exe` ran 55.1 and 55.7 FPS at High Speed Ring against 54.9 for
the earlier PGO build in the same session.

## 2.11 profile-guided build (2026-12-02, measured, not released)

The 2.11 engine has always been built without a profile. This is its first source-fit one. Nothing is on by default:
ordinary 2.11 builds, `LocalPGO.cmake` and releases are unchanged, and 01.04 keeps its paths and files.

**Tooling.** `pgo.py` follows the checkout's target. Anything but 01.04 uses `scratch/pgo/<target>/`,
`build_pgo_{gen,use}_<target>/` and its own exe name; needs `input/EMAIN.ELF` to match `config/pt5-player.json`; refuses a
`build/` of another target or one with a compiler launcher; never rebuilds `build/` in `ab`; offers only routes checked on
that executable. `merge` writes `<profile>.json` (target, ELF, commit, raw runs); `use` and `clean_build.py` refuse a record of
another target or a changed profile, and require one for 2.11. 01.04 profiles without a record are still accepted. `verify` prints
it all, `--game-env` supplies another data root. Test: `scripts/test/pgo_target.py` (25 checks, synthetic, builds nothing).

**Builds.** A fresh clone in `D:\pt5-211\b`, one lift and runtime (5244db9 + patch `0cc2d897`) for all three; tracked tree clean at
`6ac4c5b` (compiled sources last changed in `aeb8519`); clang 23.1.3, Release; identical `GT5P_*`, flags and DXC pair (`f79943b0`, `62736e99`)
beside each engine. Run 1 used `clean_build.py --target BCUS98114-v211 --engine-only --no-profile` and stopped after the lift: the tracked
HLE table missed two 0.3.5 diagnostic helpers (regenerated in `aeb8519`; **any 0.3.5 release would have stopped there, and that
changes one compiled file, so the 01.04 profile needs its usual refresh**). The build then ran as clean_build does. Five parallel jobs ran out of memory; two
work. `generated/` was lifted before that commit; no lifter input changed.

| | SHA-256 | |
|---|---|---|
| Control, non-PGO | `ce6e52e3` | `build\gt5_211.exe` |
| Instrumented (deleted) | `798edba9` | 4 routes, 60 s each |
| Profile | `edfd8f04` | 55 MB, 4 runs, `gt5_211.profdata.json` |
| PGO candidate | `fa345576` | **0 stale, 21 without a record** |

Training: `pgo.py --game-env ... play --routes hsr,rome,monza,carlist`: High Speed Ring, Rome (Tab 2), Monza (Tab 1, Track 2, car 37) and
the car list (Zonda R), each confirmed by window shots on the control first. Eiger is not trained. Game data is a copy of
the stock 2.11 test root; the original's 57,058 files and its 7,622-file cache kept names, sizes and times. **No overlay was present
(`PS3_FS_OVERLAY` unset, no `mods` folder), so Master Mod is not covered.**

**Functional.** Control on all four routes and candidate on Monza with `RSX_CMD_CHECK=1`: 0 CMD_CHECK, PSO FAIL, FATAL or script errors, DXC
1.8.2502; shots show correct scenes, mirror, HUD. Clean again in all measured runs (without CMD_CHECK).

**Race clock.** `scripts/diag/ext_clock.cpp` reads the game from outside, so the engines need no relink. `find` located the player's race time in ms at
`0x422F16BC` (same on High Speed Ring, Rome and Monza, not a 01.04 address); a Monza shot reads 18.166 s where the word is 18,300 at the time the
shot file was written (the shot is taken first). `rec` samples word and process CPU together every 50 ms; `ext_clock.py` cuts frames to the same samples.

**Race A/B** (predeclared order A B B A, Monza, 720p defaults, all profilers unset and 0 of their lines, host 9.6-11.5% before each run). 30 s
from the clock's start, process CPU, clock and frames on the same endpoints:

| | A1 | B2 | B3 | A4 | Mean A | Mean B | |
|---|---|---|---|---|---|---|---|
| FPS | 28.28 | 34.02 | 31.39 | 29.76 | 29.02 | 32.71 | **+12.7%** |
| CPU ms / frame | 242.3 | 201.1 | 205.6 | 239.1 | 240.7 | 203.4 | **-15.5%** |
| Mcycles / frame | 602.5 | 498.0 | 519.5 | 591.4 | 597.0 | 508.8 | -14.8% |
| CPU s / simulated s | 6.887 | 6.876 | 6.466 | 7.142 | 7.015 | 6.671 | -4.9% |
| Clock / wall | 0.9949 | 0.9953 | 0.9979 | 0.9966 | 0.9958 | 0.9966 | no loss |
| Late > 20 ms | 94.3% | 79.7% | 88.5% | 94.3% | 94.3% | 84.1% | |
| p99 ms | 85.8 | 89.9 | 61.8 | 73.1 | 79.5 | 75.9 | not separated |
| FIFO walk ms (46 s window) | 11.55 | 9.82 | 9.34 | 11.44 | 11.50 | 9.58 | -16.7% |

Both pairs agree in FPS (+20.3% and +5.5%), CPU/frame (-17.0% and -14.0%) and late share; the race is CPU-bound and far from 60,
so the saving goes mostly into more frames. CPU per simulated second: -0.2% and -9.5%. The candidate's frames/s and the control's overlap in
single 10 s intervals (interval 0-10 s: 29.7/33.9 A, 38.6/31.5 B). Load outside the game 15.5-17.5% of the machine in all runs.

**Car list** (one pair, 40 s, same car, nothing compiled): 37.4 -> 39.3 FPS (+5.1%), 160.6 -> 147.9 CPU ms/frame (-7.9%), walk 8.67 -> 7.34 ms,
late 100% in both, median 26.4 -> 25.1 ms. Lanes are still at 80% of a core: the list is held by its SPU pass.

**Limits.** 2.11 picks a new set of opponents each boot, so runs compare different fields, and new cars compile shaders in the race: the
measured runs wrote 54, 32, 36 and 31 new shaders (four unmeasured warm-up runs, B A B A, went 563, 392, 209, 57). The four warm-up runs
gave the same direction (30.8 and 31.8 FPS control, 35.1 and 34.1 candidate, over 46 s) but are not counted. Two pairs, one heavy route, one machine, no
low-core sweep, no Eiger, no long race, no packaged build. Not a comparison with the 0.3.4 package or the 01.04 engine.

**Review (2026-12-02).** Tooling accepted, candidate retained for 0.3.5 release preparation; the size of the gain is provisional (different opponent fields, shaders compiled in each run), and the CPU per simulated second saving is less consistent than CPU per frame. `clean_build.py` did not run end to end here: it stopped after the lift and its build step was resumed by hand, so this is not a clean release acceptance.

**Clean rebuild of the measured source, 2026-12-04.** The first run stopped
at the tracked-file check. The ordinary checkout's private bundle lacked
four job captures and one task capture used in the measured build. The
release script now reports these missing names from the selected ref's
workload table before preparing the runtime. The wrong-bundle CLI test and
the 28 target and profile tests passed.

With a verified copy of the benchmark's private inputs and profile
`edfd8f048309`, `clean_build.py --target BCUS98114-v211 --engine-only`
completed at `6ac4c5b` with two compile jobs. One preceding attempt stopped
at a transient SDL download error. The successful lift reproduced
`generated/` byte for byte and left the source checkout clean. The full
release build reported zero profiled function hash mismatches and 973
functions without a record, within the existing 2,000 limit. Most extra
missing records in this build came from the launcher and settings UI.
The original measured build log also contains LLVM value-site warnings
(20,927 there, 20,925 in the clean build), separate from function hash
mismatches and missing function records.

The clean `gt5_211.exe` (`3742b36d`) passes the package x64 and profile
identity checks. Its six packaged runtime DLLs match the measured build.
The executable and its code section differ from the original benchmark
binary (`fa345576`). The 29.0 to 32.7 FPS result belongs to that original
binary. No game was launched for the clean rebuild. The clean build,
profile copy, marker and logs are in the private `repro-final-6ac4c5b`
folder beside the original `pt5-211` benchmark checkout.

**Release use.** Retrain at the release commit. `clean_build.py --target BCUS98114-v211 --engine-only --profile <2.11 profile>` (needs `<profile>.json`), then package the 01.04 build with `--build-211`, `--elf-211` and `--profile-211 <the same profile>`. `--profile-211` is now checked like `--profile`: record present, 2.11, unchanged, and the profile that build was compiled with; a profiled 2.11 build without it is refused, as is a wrong-target `--pgo-profile` for 01.04 (01.04 profiles without a record are still accepted). Tests: `player_package.py`, `pgo_target.py`. Identities are in `scratch/pgo/BCUS98114-v211/manifest.json` (private, `D:\pt5-211\b\src`). The training data copy and cache were recycled after that record.

Reproduce, in a 2.11 checkout: `pgo.py gen --jobs 2`, `--game-env F play --routes hsr,rome,monza,carlist`, `merge`, `use --jobs 2`.

**Local 0.3.5 release candidate, 2026-12-04.** Both clean lifts and
Release engines were built from `775e252`. The old 2.11 profile lost
counts in `spurs_pool_lane` on this revision. Four training runs from
the release source (High Speed Ring, Rome, Monza and the car list)
produced `7cd57d651637`. The build with that profile reported zero
discarded function counts and 528 functions without a record. The
01.04 engine used `5a11926f9d33` and reported zero discarded function
counts and 975 functions without a record.

The unified Windows x64 ZIP passed CRC checks on all 134 entries. Both
engine hashes match the release and launcher manifests and both profile
hashes match the build inputs. The archive contains neither private game
files nor profile data. ZIP SHA-256
`f86589cdcddd8843860592bb46f2a862fa8e3c7ccd04b1fe2bbac7be6ee48b81`.
The 12.7% Monza comparison still refers to the earlier 2.11 binary
described above.

## Open

- **Release cadence**: re-profile for every release. Code changes since the
  profile lose their counts, and the release check refuses them.
- **A/B measurements**: a change measured on PGO builds needs a profile per
  side, since changed code has no counts in the other side's profile. Keep
  A/Bs on normal builds unless both sides are profiled.
- **Profile coverage**: `play --routes hsr,rome,eiger,carlist` now collects
  those scenes explicitly. Recheck each important route when refreshing a profile;
  broader training alone does not establish a performance gain.

`tourline5.exe` is compiled without a profile (`pgocc.py`): the profile is the game's, and a launcher function with the same name as
one of the game's counted as changed, which stops a release build.
