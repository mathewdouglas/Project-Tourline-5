# W4 native index consumer (`GT5P_W4_IX`)

**Removed in 0.8.9** (code, switches and tests): it brought no gain. The text
below describes it as it was; the code is in the history before 0.8.9.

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
       `w4upload::prepare_span` (`src/gt5p_w4_upload.h`). A single pass snapshots
       the big-endian bytes, widens them to host u32 and finds the unsigned
       range. The index address is the array base. The source starts at
       `idx_ea + 2 * first`. The renderer still chooses the final vertex base.
     - Self-check the prepared run against a plain decode of the same bytes:
       `first`, `count`, `idx_ea`, the byte copy, every index, and min/max.
     - Publish it into an exclusively held slot keyed by the guest EA of the run's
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
     - a single compare/exchange takes the slot without waiting;
     - its key, `idx_ea`, `first` and `count` equal the request;
     - `memcmp(prepared.be, src_be, 2*count) == 0`;
     - the walker holds the slot until it finishes copying the indices and range.
   - The renderer adds nothing when `vertex_base_index` is non-zero: it declines
     and decodes. It merges the carried prefix's range into min/max itself.

## What correctness rests on

- **Live bytes match the prepared bytes.** The comparison uses the same pointer
  the decode would use. A mismatch returns to the renderer's normal read.
- **The prepared indices match the decode of the prepared bytes.** This is
  checked on the producer before publication.

The slot key is a hint. The comparison can accept an older publication with
identical bytes because the result depends only on the supplied u16 values.
It cannot establish ownership or lifetime for a vertex buffer. The renderer
continues to fetch vertex data normally. Both slot readers and writers try
once and fall back if busy. A sequence check after a non-atomic copy alone
would allow a C++ data race on the payload.

Guest memory, command bytes, DMA, barriers, semaphores and the abort path are
untouched. Every hook only reads LS and copies it.

## Expected value

- Use mode trades a SIMD decode for lookup, byte comparison and copying.
  The initial functional checks below suggest about 0.1 ms per frame of
  avoidable decode at Monza. The actual net cost depends on cache locality.
- Most of the 0.76 ms per frame upload bound measured for W4 draws (see
  `docs/progress-gt5.md`, 2026-12-12) is vertex copying. The same
  compare-at-read rule would cancel any vertex shortcut.
- A material saving needs a proof, cheaper than reading the bytes, that they
  have not changed since the PUT. That is not established.

## Tests

`scripts/test/w4_upload.py` checks 16,384 spans against the production
`rsx_ix_fast.h` decoder and final rebase. It also checks invalid mappings,
overlapping PUTs and the lifetime of the snapshot.

`scripts/test/w4_ix.py` runs 13 synthetic cases with the reference decoder
and with `w4upload::prepare_span`, including nonzero first indices and retries
after a byte mismatch. Other cases include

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

### 2026-12-13 combined geometry and index screen, Monza 01.04

One rendered boot per configuration in table order, using the same private
executable and warmed shader cache. The save seed was copied before each boot.
The relink used the 0.5.1-rc-104 objects and runtime units listed below,
with the new SIMD producer and exclusive slot access. Changed functions have
stale PGO data. SHA-256 `08cc2ed3ef4ba66f90b91049a54b6575fe79b74b10919bc9403d3858068c62d9`.

The warm-up (`wix4s`) enabled native geometry, shadow mode, self-check and
`RSX_CMD_CHECK=1`. Periodic reports across boot and racing showed 1,268,284
supplied comparisons, all equal, zero producer self-check failures and zero
command-check errors. Report counters are sampled concurrently and the last
partial interval is unreported. The four timed boots kept self-check enabled
and set `GT5P_W4_IX_REPORT=0`.

Use the `monza_104` release gate with frame CSV, `GT5P_FRAMEREC=@RaceStart+10,8`
and `GT5P_FRAMEREC_CPU=1`. Set `GT5P_NATIVE_GEOMETRY` and `GT5P_W4_IX` explicitly.
Save each recorder file beside its frame CSV as `<tag>.rec.csv`. Recompute
from the private capture directory with
`python <repo>/scripts/diag/w4_geometry.py wix4o.csv wix4g.csv wix4b.csv wix4i.csv`.

FPS, race clock / wall time, p99 frame interval and counts over 25 ms cover
guest seconds 2–12. CPU, draw count and SPU wait use the shorter recorder
window. Walker CPU and SPU wait are ms per presented frame. W4 is summed
thread CPU in ms per complete four-lane cycle, including polling and recorder
overhead. It overlaps walker execution and cannot be added to frame time.

| Run | Geometry / IX | FPS | Clock | p99 ms | >25 ms / intervals | Walker | SPU wait | W4 | Cycles | Draws/frame |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| wix4o | 0 / 0 | 49.47 | 0.9993 | 41.00 | 45 / 495 | 13.75 | 1.36 | 52.30 | 392 | 2030 |
| wix4g | 1 / 0 | 48.55 | 0.9908 | 37.74 | 57 / 490 | 13.82 | 1.08 | 50.98 | 396 | 2030 |
| wix4b | 1 / 2 | 46.38 | 0.9974 | 35.77 | 89 / 465 | 14.91 | 1.03 | 54.11 | 364 | 2031 |
| wix4i | 0 / 2 | 48.66 | 0.9993 | 32.91 | 61 / 487 | 13.95 | 1.14 | 53.55 | 386 | 2032 |

The combined run spent more CPU on the walker and across W4. Its p99 was
lower, yet the share of frame intervals over 25 ms rose from 9.1% to 19.1%.
Geometry alone reduced W4 CPU in this sample without improving throughput.
Each boot had a different opponent roster. A single boot per setting cannot
separate small effects from run variance. Keep both switches off by default.

No recorder cycles were excluded and all four runs had zero dropped or
disjoint presents. New graphics pipeline state creation counts in recorder
order were 280, 49, 18 and 15. The shared cache did not equalize this work.
Screenshots around race second 17 showed the track, mirror and HUD, with
no nearby cars to assess. They do not establish car rendering parity.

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

Those checks found no mismatches. The initial implementation allowed a reader
and writer to access the same payload concurrently. The combined runs above
use exclusive slot access on both sides.
