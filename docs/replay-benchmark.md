# Saved Monza replay benchmark

`scripts/test/gt5boot.ps1 -Route replay` boots **01.04**, opens GT Mode ->
My Home -> Replay Theater, opens a pinned recording and selects Play. It sends
**Select once** after the replay clock starts, selecting bumper view. There is
no throttle input. This route is separate from the old Arcade Monza start.

The user's recording is Monza, two laps, 16 cars, Mercedes-Benz SLS AMG '10,
saved on 2026-12-02. The replay and save index are private game data and must
never be committed. Keeping the index is necessary: copying only the `.dat`
does not add it to Replay Theater.

## Private fixture

Keep a read-only seed containing the save directory and replay files, and a
separate installed test root with `input/EMAIN.ELF` and `gamedata/`. Copy the
installed game data once; do not point the test root at a player's storage.
The runner restores only the manifest's pinned save/replay files before each
boot. It refuses junctions/symlinks in those paths, changed seed hashes,
traversal, duplicate destinations, and an unmarked test root.

Create `.gt5-replay-test-root` in the disposable root, containing exactly
`GT5_REPLAY_TEST_ROOT_V1`. A private JSON manifest has this structure (replace
the placeholders and include **every file** from the save and replay seed):

```json
{
  "schema": 1,
  "target": "BCUS98114-v104",
  "seed_root": "D:/private/replay-seed",
  "run_root": "D:/private/replay-test",
  "game_dir": "D:/owned-disc/PS3_GAME/",
  "shader_cache": "D:/private/replay-cache",
  "row": 0,
  "replay_file": "replay0002.dat",
  "replay_sha256": "<SHA-256 of the selected replay>",
  "files": [
    {
      "source": "BCUS98114-GAME/GT5.0",
      "destination": "gamedata/dev_hdd0/home/00000001/savedata/BCUS98114-GAME/GT5.0",
      "sha256": "<SHA-256>"
    },
    {
      "source": "replay/replay0002.dat",
      "destination": "gamedata/dev_hdd0/game/BCUS98114/USRDIR/replay/replay0002.dat",
      "sha256": "<SHA-256>"
    }
  ]
}
```

`row` is zero-based in the pinned Theater list (date descending, all events /
courses). The runner checks that opening that row actually reads the expected
replay file **before it presses Play**. If the menu layout or fixture differs,
the run fails rather than accepting measurements from another recording.
Only 01.04 is supported; 02.11 needs its own save/recording, menu verification
and measured replay clock address.

## Run

```powershell
scripts/test/gt5boot.ps1 -Route replay -ReplayFixture D:/private/monza.json `
  -Tag replay-a -Exe D:/candidate/gt5.exe -FrameTest -Cpu `
  -SampleDelay 2 -Settle 30 `
  RSX_DRAWPROF=0 RSX_REPLAYPROF=0 GT5P_PRESENT_PROF=0
```

The EXE needs the paired DXC DLLs beside it. As with the existing runner,
`GT5P_NO_SETTINGS=1` uses built-in settings (720p); use the same explicit
graphics overrides in both arms. The replay script locks its input and root
variables. Do not run another game during comparisons.

The sample covers **replay clock 2-32 seconds**, rather than 30 wall seconds
after an asset loads. Read-only `ReadProcessMemory` samples the measured
01.04 HUD millisecond word at guest `0x421850BC`; no engine relink is needed.
Endpoint tolerance is 150 ms. A missed onset, unreadable/reset/stalled clock,
missing menu milestone, or changed replay file fails the run. Polling is
20 ms during startup and 50 ms during measurement; retain the actual endpoints.

Under `scratch/pv/<tag>`, retain `.replay.json` (fixture/replay/EXE hashes,
camera command, clock endpoints/ratio, CPU per simulated second), `.clock.csv`,
the existing `.frames.*` / `.cpu.*`, and compact `.out/.err` logs. Replay runs
skip the unreliable PrintWindow screenshots and remove their unique controller
command file in `finally`. Selected visual captures can be taken in a separate
functional run. The runner stops only its own child and preserves the seed,
test installation and shared shader cache.

A fixed recording removes opponent and driving variation. It does **not**
prove equivalent cost to live racing: replay simulation, camera, shaders and
host scheduling still matter. Warm the cache, use balanced A/B order, compare
CPU per replay second as well as FPS/pacing, and keep a live-race control for
changes that affect simulation or scheduling.

## Initial route validation (2026-12-02)

Two complete fresh boots on the published 0.3.4 01.04 EXE
(`F9E7FD2C...`, paired DXC) selected the same pinned Monza replay, sent one
Select at clock 100 / 116 ms and sampled 2.000-32.016 / 2.000-32.000 s.
Bumper view and the HUD clock word were checked visually. Twelve synthetic
fixture/route checks pass, including refusal before writes on wrong hashes,
target, marker, row, duplicate destinations and path traversal. The original
player's eight save/replay files still match their pre-test hashes.

These are **functional runs, not an optimization comparison**. The first run
had substantial shader compilation; the repeat used the same evolving cache.
Replay clock/wall was only 0.572x / 0.609x (52.521 / 49.257 wall seconds for
30 replay seconds). The cause of slow playback is not established. A fixed
replay therefore remains useful for identical scene intervals and CPU per
replay second, but its FPS must not be presented as live-race speed or a gain.
Compact evidence: `scratch/pv/m126-replay-{a,b}.*`; the first run's notes qualify
an endpoint CPU-reporting error fixed before the second run.

The private seed and reusable installed test root are retained once. Controller
command files and the synthetic test directory self-cleaned; no PrintWindow
files were created. A separate cleanup command for six probe helper/empty
files (about 2 KB total) was rejected by automatic approval, so those remain
in the private session folder. No Recycle Bin contents were changed. Free
space after validation: C: 35.32 GiB, D: 155.56 GiB.

The subsequent `m127` campaign exposed an input-file cleanup failure that
masked a route exception. Cleanup now retries three times, warns on a remaining
lock, and preserves the original exception. It accepts only the runner's unique
`.replay-pad-<GUID>.txt` names. `replay_fixture.ps1` now passes 17 checks,
including a real exclusive file lock, original-error preservation, cleanup after
unlock and refusal to remove an unrelated file. No game rerun was needed.
