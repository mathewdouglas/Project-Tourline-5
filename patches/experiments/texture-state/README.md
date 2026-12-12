# Texture and sampler state preparation: audit and per-unit reuse (experimental)

Offline only. Nothing here is built into the game, applied by `setup_runtime.py`
or part of `patches/ps3recomp-5244db9-local.patch`. No game was run for this work.

## What was audited

Walker thread (on Monza's critical path, 13.8 ms/frame of CPU):

| Per-draw texture work | Cost (2026-12-12 `RSX_DRAWPROF` race run) | State |
|---|---|---|
| `tex_snap_draw` | 0.8-0.9 ms/f | `RSX_TEX_SNAP_MEMO` skips about 52% of passes (to 0.50-0.68 ms/f). Its A/B showed no resolvable gain; default off. |
| Texture registers copied into the draw record (`dr->tex[16]`, `tex_control0/filter/address`) | inside "record" 0.36 ms/f and "surface" 0.45-0.5 ms/f | Not separable from the rest of those stages. |
| `rsx_samp_key` (16-unit sampler-bank key) and the border, sRGB and shadow-compare loops in `dr_note_surface` | inside "surface" | |

Replay thread (off Monza's critical path: `critpath.py` puts replay off the path):

| Per-draw texture work | Cost | State |
|---|---|---|
| Pre-pass resolution of each sampled unit into the draw's own descriptor table | 3.95 ms/f without sharing, 3.05 ms/f with `RSX_SRV_SHARE` (instrumented, `PERF=20`) | `RSX_SRV_SHARE` reuses a whole table when every input equals the previous resolving draw's. Its race hit rate is 33-35%. |
| `srv_write_ex` | inside the above | `RSX_SRV_CACHE` already skips a write the slot already holds. |

### Walker: stop

All of the walker's remaining texture-state work together is under about 0.5 ms/frame. The
largest piece already has an exact memo (`RSX_TEX_SNAP_MEMO`), and that memo's measured saving
(about 0.25 ms/frame) was below what the Monza harness resolves. A memo of the sampler key and
register copies would save about 0.1-0.2 ms/frame at most: smaller still, and not measurable. Not built.

### Replay: one further reuse is safe and large in work, small in frame time

**Finding.** `RSX_SRV_SHARE` misses whenever any sampled unit changes, and in races consecutive draws
usually change only one or two units. Typically that is the material texture on unit 0; the lighting,
shadow and environment units stay the same. A miss still resolves every unit.

**Simulation.** `tex_share_sim.py` replays four existing GT5 capture manifests (`RSX_CAP`
`manifest.txt`, every bound unit per draw) through each policy. It reproduces the measured share hit
rate: 31.8-32.9% of draws on the three race frames, against 33-35% measured live.

Unit resolutions left, as a share of resolving every unit:

| Frame (draws) | share1 (as built) | share4 | share16 | per-unit memo |
|---|---|---|---|---|
| `cap_cube` (1,149) | 67.6% | 61.2% | 58.7% | **9.7%** |
| `cap_id3` (1,243) | 67.1% | 61.4% | 58.7% | **9.5%** |
| `cap_rd_road1` (1,159) | 68.2% | 61.9% | 59.0% | **9.7%** |
| `uwcap` menu (618) | 23.3% | 14.7% | 14.1% | **10.9%** |

What the table shows:
- A multi-entry whole-table share gains little: 6-9 points.
- Per-unit reuse removes about 86% of the race resolutions left after sharing.

The simulation's limits:
- The manifests are older GT5 frames of about 1,150 draws, not Monza (about 2,300).
- Every bound unit is counted as sampled. Live, the fragment program's mask is used, which lowers the work for every policy.
- Strict keys also compare `control0`, `filter` and `address`, which the backend does not compare. `--loose` drops them.

## `RSX_TEX_UNIT_MEMO` (this experiment)

The files:
- `tex_unit_memo.h`: the memo, header-only and without D3D types.
- `make_patch.py`: writes `runtime.patch` from a runtime tree into a private copy, and never writes the tree.
- `runtime.patch`: the backend integration. It applies with `git apply --check` to `perf/draw-cpu` `c93faa22`.

**Mode switches:** unset or `=0` off (the old path exactly); `=1` on; `=2` check mode. Check mode
resolves every unit, compares each would-be hit with the kept result, and prints
`[tex-unit-memo] MISMATCH` lines. Every 600 frames a `[tex-unit-memo]` line gives hits, misses,
kept, refused and mismatches.

**What it does.** For a draw that does not share, each sampled unit looks up the last result kept for
that unit. A hit replays it:
- the same view, written through `srv_write_ex` (a slot that already holds it is skipped);
- the unit's `tex_sc` and `tex_mip` bits, and `tex_rt[u]`;
- for units 0-3 with a constant slot, the four texture-scale constants and the `RSX_SRV_SHARE` copy of them.

A miss resolves as before, and its result is kept if it qualifies.

**What is kept:** uploaded texture slots, null views and plain render-target views only. These are
never kept, and those units always resolve:
- depth copies, display copies and constant-remap views;
- sub-viewport captures;
- depth-format (zb) shadow views and cube targets;
- self-copies.

A resolution that writes the single-assignment state (`dz_sel`, `tex_rtcube`, `s_dz_want`,
`s_dz_src`) is detected with sentinels and refused.

**Why a kept result stays valid:**
- The memo is emptied at every pre-pass.
- A slot used this frame is never evicted (eviction picks only `!used` slots) and never re-uploaded
  (`vp_upload_tex_slot` returns a used slot at once). So within a frame, the same record maps to
  the same resource.
- Targets and the depth-surface list are built in the pre-pass's first loop, before the unit loop.

**The key a hit must match:**
- the unit's whole 44-byte texture record and its cube bit;
- the frame, the target-table generation, the sub-viewport count and the display and depth copy pointers;
- the colour target and MRT offsets, stencil bit 26, and whether the draw has a constant slot.

**Off for:** shared draws, the SRV cache off, and the `s_duck_off` diagnostic.

**Known differences:** diagnostics that print from inside the unit loop (`RT_TEXDBG*`, `TEX_BINDDBG`,
the step-I counters) see misses only. As with `RSX_SRV_SHARE`, guest bytes are read once per kept
result per frame: the target-alias page check and the sub-viewport non-zero scan.

### Tests (offline)

Run `python scratch/serial-test.py <python> patches/experiments/texture-state/run_tests.py`.

**What the test does.** `tex_unit_memo_test.c` models the unit loop's decision order:
- constant remap;
- depth surface, then display;
- sub-viewport;
- cube target;
- plain target and self-copy;
- upload with per-frame `used` slots and eviction of unused slots only;
- null view.

It runs the same draw stream and the same world events twice, resolving every unit and through the
memo. It compares every draw's views, flags, `tex_rt`, constants and global depth request, and the
world's evolution (resources made, uploads per slot).

**Result:**
- **Memo as built:** 120,931 draws, 1.28M units, 0 mismatches, world the same.
- **Mutants that must be caught:** all three are.
  - Ignoring the frame: 1,542 mismatches.
  - Ignoring the depth-surface list: 50.
  - Ignoring the target generation: 1,306.
- **Informational mutants:**
  - Keeping self-copy results without replaying their flags: 5,352 mismatches.
  - Keeping display-copy results: 0 mismatches. That exclusion is conservative in the model, and could be relaxed if a live check agrees.

**Compile check.** The patched `rsx_d3d12_backend.c` compiles to an object with the 0.5.1-rc-104
flags. The only warnings are the file's usual pedantic ones; none is new in kind.

## Payoff limits

**Expected saving: about 1.5-2 ms/frame of replay-thread CPU in races** (upper bound about 2.6).
This is estimated, not measured:
- With sharing on, about 2,300 draws × about 13 bound units leave about 20,000 resolutions a frame,
  costing 3.05 ms. That is about 150 ns each, including per-draw overhead.
- The memo leaves about 10% of all units resolving fully.
- Each hit still pays a key compare (about 100 bytes) and the `srv_write_ex` slot compare, an
  assumed 30-50 ns.

**Monza FPS: none expected.** The replay thread is not on Monza's critical path, so this would show up
as replay headroom and about 1-1.5% less process CPU, not frames. The 2026-12-12 `RSX_SRV_SHARE` A/B is
the precedent: replay -0.59 ms/frame in 3 of 3 pairs, FPS unchanged.

**Where it could matter:**
- machines with four logical CPUs or fewer, where the replay thread competes for a core;
- scenes where the replay thread is the limit.

Neither is measured. The menu frame already shares 77%; per-unit reuse takes its resolutions from 23% to 11%.

**What a live check needs** (owner of live runs):
1. Apply `runtime.patch` to a private runtime copy and build the private exe.
2. Run `RSX_TEX_UNIT_MEMO=2 RSX_CMD_CHECK=1` on Monza. Expect 0 mismatches, 0 `CMD_CHECK` and a correct picture.
3. Measure `=1` against `=0` for replay work per frame (`PERF=20` pre-pass split), then process CPU.

Keep it default off unless a live measurement shows a gain.
