# Release process

`scripts/release/release.py` takes a commit to a tested, scanned player ZIP. It
never tags, pushes or publishes: it ends with the commands for that, which run
only on the user's go.

```powershell
.venv\Scripts\python scripts\release\release.py --ref HEAD --until freeze   # checks only, before the code is frozen
.venv\Scripts\python scripts\release\release.py --ref HEAD                  # the whole run, or go on where it stopped
.venv\Scripts\python scripts\release\release.py --ref HEAD --status         # steps, times, notes
```

## Before starting

1. Set the version in `CMakeLists.txt`; write the CHANGELOG entry and
   `docs/release-notes-<version>.md`; commit and push. When it is published,
   put the new version in `README.md` (search for the old one) and `ROADMAP.md`.
2. Check out that commit: the script refuses if `scripts/` or `config/` differ from it.
3. Look at the boot test's window shots before going past `freeze`. The script
   checks the log (race reached, ray tracing ran, no error), not the picture.

## Steps

| Step | What it does |
| --- | --- |
| `commit` | Changelog, notes, pushed, no other tag of that version |
| `prepare-104`, `prepare-211` | Clean clone, runtime, private inputs, downloads, lift. Compiles nothing |
| `shaders`, `tests-*` | Every ray tracing shader; launcher, settings, packaging and release tests, all from the clean clone |
| `gen-*`, `boot-*` | The instrumented engine, which doubles as the compile check, and a short race on it with RT Full |
| `freeze` | From here on the commit is final. Any fix is a new commit and a new run |
| `play-*` | Training races, then the profile |
| `build-211`, `build-104` | Final builds in the prepared folders, 0 stale functions allowed, and the ZIP |
| `bench`, `defender` | The gate's replay benchmark; Windows Defender on the ZIP |
| `gate`, `scan` | The release gate, with the VirusTotal scan beside it |
| `report` | Size, SHA-256, step times, and the tag and publish commands |

- **Folders.** Everything is in `<out>/<version>-<commit>/`, so another commit
  cannot reuse older files. `logs/<step>.log` has each step's output,
  `state.json` what is done.
- **After a failure** run the same command again: finished steps are skipped.
  What a failed step left is renamed to `failed-<n>-...`, not deleted. A
  failed compile goes on where it stopped.
- **Decisions.** `gate`, `scan` and `defender` do not stop the others. The run
  ends as "not ready" until they pass or the user accepts the result:
  `--accept scan "Webroot and VirIT, as in 0.8.1"`. The reason goes in the report.
- **No overlap.** Races never run beside a compile, wait for another running
  game or compiler, and need 8 GiB of free commit and 15 GiB of free disk.
- **`--patch-of <folder of the release before>`** is for a small update that
  touches neither the lift nor hot code. It uses that release's profiles (no
  instrumented builds, no training races), runs the boot races on the final
  engines, and lets the gate race the new engines only, against that release's
  gate results. Every other check stays. About 1 hour instead of 2. When a hot
  function no longer matches its profile, the build step fails: run without it.
- **`--rehearsal`** tries the process on an ordinary commit.
- The boot test's counts go to `boot-counts/`, never into the training profile.
- **Linux AppImage (v0.9.0+):** once `gh release create v<version> ...`
  publishes the Windows player ZIP on GitHub, `.github/workflows/appimage.yml`
  (**Build Linux AppImage**) runs automatically on `release: [published]`,
  packages the Linux x86_64 AppImage from that release's ZIP, smoke-tests the
  launcher under Xvfb, and attaches
  `Project-Tourline-5-v<version>-linux-x86_64.AppImage` and `.sha256` to the
  release.

## Why it is quicker

For 0.8.1 each engine was compiled once without a profile (8 minutes each) only
to have a configured folder for the training build, and 01.04 was lifted a
second time for the final build (4 minutes). `clean_build.py --prepare-only`
leaves a configured folder without compiling, and `--from-prepared` compiles
that same folder after checking by content that nothing in it changed. The two
lifts run at the same time, and the scan beside the gate. The shipped files are
made by the same commands as before.

Measured on an i5-12400F with 16 GB (trial on `b3e0d19`, 2026-12-23): 39
minutes to the freeze and 39 more to the ZIP. 0.8.1 took about 102 minutes to
the ZIP, without the 6 minutes of shader, launcher and boot checks. The gate
comes on top.

## Configuration

`scratch/release.json` (ignored by git; `--config` names another file):

| Key | Meaning |
| --- | --- |
| `out` | Folder for the runs |
| `private_104`, `private_211` | Private inputs, as `clean_build.py --private` |
| `env_104`, `env_211` | `NAME=VALUE` files with the test roots, as `pgo.py --game-env` |
| `save_seed_104`, `save_seed_211` | Optional `[seed, home]`: saves put back in the test root before training |
| `baseline_104`, `baseline_211` | The previous release's engines, for the gate's comparison |
| `vt_key_file` | VirusTotal key file; empty to use `VT_API_KEY` |
| `jobs`, `jobs_gen` | Parallel compiles (4) and instrumented compiles (2) |

Tests: `scripts/test/release_steps.py` (synthetic, compiles nothing).
