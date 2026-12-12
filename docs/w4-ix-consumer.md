# W4 native index consumer (`GT5P_W4_IX`)

Status: default off, 01.04 only, private exe only. Not in a release.

The renderer's GPU-fetch u16 index decode takes the indices of a W4
(`b0196FF40` `func_0001036C`) draw from a run the port prepared at publication.
It does so only after comparing the exact bytes the decode would read.

## Switches

| Switch | Meaning |
| --- | --- |
| `GT5P_W4_IX=1` | Shadow mode. The renderer decodes as before, then calls the port into a temporary buffer and compares the two word by word, including min/max. |
| `GT5P_W4_IX=2` | Use mode. A supplied result replaces the decode; any decline decodes as before. |
| `GT5P_W4_IX_REPORT=<s>` | Report interval in seconds (default 10, `0` none). |
| `GT5P_W4_IX_OUT=<file>` | Also append each report to this file. |
| `GT5P_W4_IX_SELFCHECK=0` | Skip the producer's self-check (default on). Diagnostic only; use mode relies on the check. |

Unset, empty or any other value leaves everything off. The renderer then pays
one predicted-not-taken branch per GPU-fetch u16 indexed upload.

## Data flow

1. **Producer: W4 lane threads, existing publication hooks.**
   - `0x1036C`: opens the invocation.
   - `0x4128`/`0x4170`: before each geometry PUT, the final LS source bytes are
     copied into the thread's scratch. Split 16 KiB chunks merge into one extent.
   - The command PUT (`ea == cmd_slot_ea`) builds a storage-free
     `w4drawrec::Rec` from the exact bytes being published
     (`Engine::build_rec`, batch hashes skipped).
   - **`0x41A0`, after that PUT, per backend draw:**
     - Split the block into the backend draws the renderer will make: within one
       method packet, extend from each batch over contiguous following batches
       up to 1024 indices, as `rsx_process_draw_index_run` does.
     - Prepare each run from this invocation's own PUT bytes with
       `w4upload::prepare_span` (`src/gt5p_w4_upload.h`, owned by the native
       geometry work; a reference decoder is used when that header is absent).
     - Self-check the prepared run against a plain decode of the same bytes:
       `first`, `count`, `idx_ea`, the byte copy, every index, and min/max.
     - Publish it into a seqlocked slot keyed by the guest EA of the run's
       first index (4096 slots, direct mapped).
   - A run is skipped when:
     - the index format is not u16 or not in MAIN;
     - the invocation's geometry was truncated;
     - the IO map does not match;
     - the run's bytes are not all inside this invocation's PUTs;
     - the IO-to-EA mapping is not the linear view the renderer reads.
2. **Consumer: the FIFO walker, in `upload_tris_vp_indexed`.**
   - Called only for GPU-fetch, u16, `ix_fast_on` uploads with
     `count <= 1024`.
   - The renderer passes its actual index base EA
     (`resolve(index_array_offset)`), `first`, `count` and `src_be`, the
     pointer its decode reads.
   - `lookup()` supplies the prepared run only if all of these hold:
     - the slot is not being written;
     - its key, `idx_ea`, `first` and `count` equal the request;
     - `memcmp(prepared.be, src_be, 2*count) == 0`;
     - the slot's sequence is unchanged after the copy.
   - The renderer adds nothing when `vertex_base_index` is non-zero: it declines
     and decodes. It merges the carried prefix's range into min/max itself.

## What correctness rests on

- **Live bytes match the prepared bytes.** This is compared at the read, against
  the same pointer the decode would use. Each byte is read once, as the decode
  reads it.
- **The prepared indices match the decode of the prepared bytes.** This is
  checked on the producer before publication.

Nothing else is assumed: no hash, no generation, no ownership of the guest
range between publication and consumption, and no assumption about slot
reuse. A stale, foreign or torn slot fails one of the checks above and the
renderer decodes as before.

Guest memory, command bytes, DMA, barriers, semaphores and the abort path are
untouched. Every hook only reads LS and copies it.

## Expected value

- Use mode can save at most the u16 decode's cost minus the memcmp, plus the
  lookup. At Monza that is under about 0.1 ms per frame of decode, so the
  saving cannot exceed roughly 0.05 ms per frame.
- Most of the 0.76 ms per frame upload bound measured for W4 draws (see
  `docs/progress-gt5.md`, 2026-12-12) is vertex copying. The same
  compare-at-read rule would cancel any vertex shortcut.
- A material saving needs a proof, cheaper than reading the bytes, that they
  have not changed since the PUT. That is not established.

## Tests

`scripts/test/w4_ix.py` runs 12 synthetic cases, with the reference decoder
and with `w4upload::prepare_span` when present:

- the run split;
- an exact supply;
- changed live bytes;
- key mismatches;
- skipped publications;
- refused wrong producers;
- busy slots;
- an incomplete PUT;
- 16 KiB split geometry;
- replacement;
- a 4-writer/1-reader stress, where every supplied result must equal the
  decode of the reader's bytes.

Run it through `scratch/serial-test.py`.

## Runtime

- `include/ps3emu/w4_ix.h` declares `g_ps3_w4_ix_mode`, `g_ps3_w4_ix` and
  `g_ps3_w4_ix_stat[]`.
- `libs/video/rsx_d3d12_backend.c` contains `w4_ix_decode()` and the call in
  `upload_tris_vp_indexed`.

## Measurements

See the dated entries below; newest first.

### 2026-12-13: functional checks, Monza, 01.04

These are functional checks, not an A/B comparison. The FPS of each run
(39.5, 43.0) is single-run noise.

**Exe and runs**

- Private exe: `D:\pt5-release\w4ix-exe\gt5.exe`. It is the 0.5.1-rc-104
  objects plus:
  - rt-perf `23facdf5` (backend and `rsx_commands.c`);
  - this checkout's `gt5p_w4_pub_shadow.cpp`, `gt5p_native_cull.c` (`db149ba`),
    `gt5p_framerec.cpp` and `gt5p_present.cpp`.
- The release `main.cpp` and `gt5p_settings_ui.cpp` objects are kept: the
  checkout's `main.cpp` needs a CMake define the release build lacks, and the
  settings change only concerns the Options hint.
- Each run went boot to race end, with reports every 5 s:
  `scripts/test/release_gate.py` scene `monza_104`, `RSX_CMD_CHECK=1`.

**Results**

| | shadow (`=1`) | use (`=2`) |
| --- | ---: | ---: |
| W4 runs prepared | 1,053,650 | 1,169,016 |
| producer self-check failures | 0 | 0 |
| uploads offered | 3,041,377 | 3,139,385 |
| supplied | 1,029,573 (33.9%) | 1,143,619 (36.4%) |
| shadow equal / MISMATCH | 1,029,573 / **0** | - |
| declined: live bytes differ | 39 | 9 |
| declined: slot changed while read | 3 | 3 |
| `CMD_CHECK` / `PSO FAIL` | 0 / 0 | 0 / 0 |
| race clock | 0.999 | 0.999 |

Of the uploads not supplied, nearly all are key misses: draws that are not W4
publications.

**Cost (rdtsc, steady race windows, in ms per second)**

| Path | Shadow | Use |
| --- | ---: | ---: |
| Decode | 17-21, all offered uploads | 14-16, declined uploads only |
| Callback | 15-18 | 14-18 |

- The decode avoided on supplied draws is therefore about 3-5 ms/s. The
  callback costs about 15 ms/s.
- Use mode makes the walker about 10 ms/s slower, about 0.25 ms per frame.
- The producer costs another 45-62 ms/s of W4 lane CPU. Most of that is copying
  every geometry PUT into scratch.
- **Why the callback is slower:** a supplied run reads the prepared bytes, the
  prepared indices and the live bytes. All three were written on another core,
  so all are cache-cold on the walker. The decode reads only the live bytes,
  with SIMD.
- The compact key array already rejects non-W4 draws without touching a slot.

**Conclusion:** the shortcut is exact and safe, but it is not a saving. Leave
it off unless the combined producer/consumer benchmark shows otherwise.
