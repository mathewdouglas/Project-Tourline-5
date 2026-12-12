# v0.3.5 Native Producer Boundary & Ownership Contract (01.04)

## Active architecture project (2026-12-01)

The user has authorized work on a complete native scene-processing replacement.
This supersedes the hold on new optimization work. The first target is one
coherent W6 scene-compilation operation feeding a W5 item, followed through to
its guest-visible publication/dependency effects. This is a candidate boundary,
not an established W6-to-W5 item link or a proven current critical path.
The historical measurements below retain their stated qualifications.

The replacement may span many original C functions. Exclusive sample spread
and the absence of a large leaf are not reasons to reject a semantic operation.
The objective is to remove intermediate transfer/descriptor work through host
memory and batching, rather than substitute another DMA wrapper or arithmetic
leaf. Native code must perform the operation; calling the lifted body from a
host queue does not establish an architectural replacement.

### First milestone: an executable boundary contract

- Identify a real W5 consumed descriptor/payload after job preparation, its
  source EA and length, and the corresponding W6 output with generation/item
  identity. Code-image DMA, a ready-count timestamp or matching payload bytes
  alone do not identify that edge. Account for slot reuse, partial publications,
  reuse across jobs, and intervening writes. Use the repaired body tokens and
  existing captures/source first; add only targeted instrumentation for a
  specific missing fact.
- Trace that output backward through the whole W6 operation to its stable
  inputs. Record descriptor layout, referenced spans and aliasing, output writes,
  allocations, atomics, IRQ/yield points and ordered dependency notifications.
  Identify which inputs are immutable, owned, or must be re-read. Do not assume
  a convenient entry snapshot is semantically valid under concurrent producers.
- Produce a bounded private replay fixture from a real complete operation,
  including normal and variant behavior where observed. Run the existing
  operation against the fixture and compare all guest-visible outputs and
  ordered external effects. A function excerpt with mocked transfers does not
  replace this integration boundary.
- Specify a host representation and native execution path that can eliminate
  intermediate LS staging/transfer/descriptor work inside this boundary. State
  ownership, lifetime/retirement, exact external publication points and fallback
  eligibility before removing any guest write. Initially retain external guest
  outputs and scheduling semantics so the native path can be shadow-compared.
- Estimate candidate cost using the complete operation, separating wall time,
  CPU and overlapping work. Existing exclusive samples are screening evidence;
  neither summed inclusive spans nor top host-thread CPU prove removable cost.
  A small per-function share is not a stop condition. Report a concrete missing
  contract if the operation cannot yet be replayed; do not substitute another
  helper experiment or expand into an unrestricted tracing campaign.

### Implementation and acceptance

After coordinator review of this first milestone, implement a default-off
native operation with preflight eligibility and a lifted fallback before any
side effects. Do not run both paths against live guest state; shadow/replay must
isolate duplicate allocations, atomic transitions and notifications. Preserve
floating-point policy, guest-visible output bytes and required ordering. A
subsequent owned consumer handoff requires separate proof of lifetime and all
readers; it is not authorized merely by sampled equality.

Measure total CPU per completed guest operation/frame, dependency completion
latency, pacing and guest clock, then FPS. Use matched production settings and
quiet-host controls; compiler/stale-PGO or diagnostic effects must be separated.
Both 01.04 and 02.11 are eventual scope, with target-specific mapping established
independently and lightweight second-target validation once a candidate is
retained. No release/default change follows from a prototype alone.

Keep retained renderer defaults and the <=4-CPU protection. Do not revive the
archived direct-LS experiment. Clean scoped run artifacts on success, failure
and cancellation; recycle obsolete retained builds without emptying the bin,
protect inputs/saves/caches/published archives, and maintain the existing disk
reserve. No publish, tag or merge is part of this project authorization.

---

## Milestone 1: W6 (`b0173BF00`) -> W5 (`b01968CC0`) Executable Boundary Contract & Native Design (01.04, 2026-12-01)

### M1.1 Producer-Consumer Address Associations (`m105-w6w5.csv`, `scripts/diag/w6w5_link.py`)

Coordinator review: Q is recorded at function entry before the queue push's
successful commit. The analyzer pairs a pending descriptor EA with the next
consumer start; it does not mint or verify a committed queue-slot generation.
The reported matches are useful observed address/order associations, not yet
proof of exact publication identity under retries, reuse or multiple producers.
- **Instrumentation (default OFF; `scratch/runtime` `04e4ee20`, `patches/ps3recomp-5244db9-local.patch` `B88F3097...` fresh-apply verified; `D:\pt5-w6cap\gt5.exe` non-PGO scratch build, reference `build\gt5.exe` `4CEFF838...` untouched):**
  - Fixed `wwsjob 0x3080` (`gt5p_chain_slot_claim`): `ceqhi(LS[0x1420], 1)` checks the low 16 bits `(w0 & 0xFFFF) == 1` (`desc_ea = LS[0x1424]`, `desc_size = (w0 >> 16) & 511`).
  - Added `'M'`/`'U'` (DMA list entries `1..2` from `LS[0xEB0 + slot*256]` and `userData[0..2]` from `LS[LS[0x1350]]`) at `wwsjob 0x31B0` for `wid == 5` and `wid == 6`, plus void observer `gt5p_chain_w6_push` (`'Q'`) at `b0173BF00 0x1B668`.
- **Measured link (`m105-w6w5.csv`, 400.5 ms Monza at 140 s, `wid_mask=0x70`, `94,216` events, `0` dropped, `0` W6 native bails, pre-run `HostCPU=14.23%`, `GPU3D=0.53%`):**
  - WWS queue headers: `w4=0x01AC0C80`, `w5=0x01AC1600`, `w6=0x019E1700`.
  - `W6` (`b0173BF00`): `835` jobs started / `835` ended; complete-span wall `median=123.3 us`, `mean=415.7 us`, `p95=1,998.2 us`, `max=5,296.6 us`, `sum=346.70 ms` (`86.6%` of 400.5 ms wall on one lane; wall != exclusive CPU and does not by itself prove exclusive critical-path bound).
  - `W5` (`b01968CC0`): `1,157` jobs started / `1,157` ended; complete-span wall `median=24.7 us`, `mean=45.5 us`, `p95=138.7 us`, `sum=52.59 ms`; `16` committed `W5 -> W4` dep releases.
  - `W6` `'Q'` pushes at `b0173BF00 0x1B668`: **`1,157`** `type=1 size=80 q_hd=0x01AC1600 [== w5 hd_ea] lr=0x1BA98` + `17` `type=4 size=0 q_hd=0x01AC1600 lr=0x1B6EC`.
  - **Exact `desc_ea` chronological generation match:** **`1,157 / 1,157` (`100.0%`)** of `W5` jobs matched 1-to-1 to a preceding `W6` `type=1` push (`overwritten_before_consume=0`, `w5_pre_window=0`, `w6_post_window=0`; `1,022` unique `desc_ea`s, `135` reused across `>1` job; `W6 push -> W5 start` latency `median=42.6 us`, `p95=203.0 us`; `1..14` W5 jobs per Variant-B W6 job).

### M1.2 Complete-Span Fixtures & Shared-State Observations (`10` Real Monza Fixtures)
- **Private bounded fixtures (`GT5P_W6_FIXTURE`, default OFF, `32 MiB` hard cap; `7.68 MiB` total across 10 complete `wwsjob 0x31B0 -> 0x3298` jobs, `0` truncated):**
  - **Variant A (RSX-only scene compilation, `scratch/pv/w6_fixtures`, 6 jobs, `3.37 MiB`):** `321–963` MFC ops/job (`305–843` GETs, `2–16` PUTs = `1,908–24,436 B`, `0` W5 job descriptors, `1` 4-byte GCM jump, `9–101` atomics).
  - **Variant B (`W6 -> W5` emitting scene compilation, `scratch/pv/w6_fixtures_w5`, 4 jobs, `4.31 MiB`):** `529–9,923` MFC ops/job (`460–8,543` GETs, `23–610` PUTs = `15,844–324,916 B`, **`1–14` W5 job descriptors**, `1` 4-byte GCM jump, `43–767` atomics).
- **Inputs (observed repeated-read equality vs. change across recorded GETs):**
  - Entry descriptor at `wwsjob 0x31B0`: `LS[0xEB0 + slot*256]` (DMA0 = scene work buffer `0x41Bxxxxx`/`0x412xxxxx`, DMA1 = model/material table `0x46F7xxxx`/`0x4707xxxx`/`0x42A1xxxx`/`0x43E5xxxx`, DMA2 = `0x0173BF00` code) + `userData[0..5]` at `LS[LS[0x1350]]` (`ud0` = scene command stream EA, `ud1` = RSX/pass context EA, `ud3` = optional auxiliary/W5 context EA).
  - **Sampled equality, not immutability proof:** The analyzer compares repeated exact `(EA, size)` observations to their first recorded value. It reports equal scene/model/material reads in these fixtures, and changes at queue headers and a W6 atomic line. It does not track differently sized overlapping reads, unseen writes/change-and-restore, ownership or all executions. These observations alone do not authorize entry snapshots, cached scene reads or removing synchronization. Classification of the changing addresses and ownership still needs source-backed evidence.
- **Outputs & Ordered External Effects:**
  1. **RSX command-buffer chunks** (`MFC_PUT`, `32–2,032 B`, up to `318 KiB` in `w6_job_03`) allocated from the shared frame/RSX bump allocator (`GETLLAR`/`PUTLLC` on `0x41326000` / `0x40A46000` — up to `284` atomic pairs in one job!).
  2. **Contiguous W5 Job Descriptors + inline payload** (`MFC_PUT`, `192–1,264 B` at `desc_ea` allocated from the same bump pool): `128 B` header (`+0x10`: `1C84A400 01968CC0` W5 code EA; `+0x18`: encoded payload length + `desc_ea + 0x80` inline payload EA; `+0x20`: `00000800` + W4 dep counter EA `0x01AC1080`/`0x01AC1400`; `+0x28`: `00000600` + `userData`), followed immediately by W5's payload stream at `desc_ea + 0x80`.
  3. **Ordered queue & dependency commits:** `0x1B668` atomic push `(size=80, type=1, desc_ea)` into W5 `hd_ea = 0x01AC1600`; `0x238C8` atomic increment on W4 dep counter (`0x01AC1000`/`0x01AC1380`); `0x19C08 -> 0x19B68 -> 0x26490` SPURS readyCount bump (`0x40016800`/`0x40026Cxx`); `0x19604` RSX free-list return (`0x41326000`/`0x40A46000`); `MFC_BARRIER (0xC0)` followed by final 4-byte GCM `JUMP` (`0x196C0` to `LS[0x39BD0].w3`).
  4. **IRQ boundary:** `wwsjob` background stall-and-notify IRQs only prefetch the *next* W6 job (`0x019E1700` + `LS < 0x4000`) and never mutate `b0173BF00`'s LS `[0x4000..0x3FFFF]` or its external outputs.

### M1.3 Executable Reference Replay (`scripts/test/w6_replay.py --replay`)
- Links **real** `generated/spu_lifted/b0173BF00/spu_recomp.c` + **real** `generated/spu_lifted/wwsjob/spu_recomp.c` (only `SPURS_PM_SELECT_WORKLOAD_LS` `0x09D0` returns `0` = no preemption, matching `spu_channels.c`; zero mocked scene leaves).
- **Reported result: `10 / 10` output/atomic-intent transcripts matched** (`6/6` Variant A + `4/4` Variant B) under supplied GET data and atomic results. This is not full-state/IRQ/concurrency replay. The harness substitutes channel/drain behavior, skips manager-prefetch-classified operations, compares attempted atomic-store bytes and injects captured success/failure rather than proving commits against a shared memory model. Coordinator independently reproduced all six Variant-A transcript matches: each still has 36 final GPR differences and 224–731 differing LS bytes, excluded from the current acceptance predicate. The existing skip classifier is broader than a verified individual IRQ event. Handoff-live state and any justified manager-state exclusions must be established before live substitution.

### M1.4 Implementable Native Host Design (Shadow-Comparable, Guest-Compatible First Prototype)

Coordinator disposition: proceed with an offline native Variant-A semantic
prototype alongside oracle hardening. This section is a proposed architecture,
not a completed ownership/allocation proof. Initially preserve allocation calls,
addresses and publication order. Allocator batching changes shared allocation
interleavings, embedded addresses, free-list behavior and consumer availability;
a host lock or release fence alone does not establish equivalence. No live
allocator batching, input caching or native job substitution is approved yet.
- **Entry & Eligibility Boundary (`wwsjob 0x31B0` for `wid == 6 && body_src_ea == 0x0173BF00`, default OFF `GT5P_NATIVE_W6=0`):**
  - Preflight check *before any side effect* reads `userData[0..5]`, `in_dma[0..1]`, and scene header flags directly from host `vm_base` (big-endian load helpers at boundary). Any unrecognized command opcode, unsupported variant flag, or out-of-range EA aborts cleanly before emitting any guest write/atomic and falls back to lifted `b0173BF00`.
- **Host Representation & Eliminated Work:**
  - Replace all `305–8,543` tiny SPU `MFC_GET`s (`16–96 B`) and `17–2,427` redundant re-reads with direct host `vm_base + ea` reads (with endian conversion only on decoded control fields; raw vertex/shader/GCM constant words stay BE for zero-cost passthrough).
  - Stage RSX command-buffer words and W5 job descriptor+payload bytes in thread-local host WB buffers (`std::vector<uint8_t>` / fixed arena per W6 lane, zero heap churn per job).
  - **Batch allocator commits:** Instead of `12–284` separate `GETLLAR`/`PUTLLC` round-trips on `0x41326000`/`0x40A46000` per job, acquire one contiguous chunk (or bounded batch chunks) via the existing `spu_lockline_lock()` atomic helper, copy staged BE command/descriptor bytes directly to `vm_base`, and return any unused tail via the exact same 6-slot free-list protocol (`0x19604`) if needed.
- **Exact Guest-Compatible Publication & Synchronization Points (Preserved Initially):**
  - Retain all externally observable guest writes and ordering: (1) write contiguous RSX command buffer + W5 job descriptors (`desc_ea`) to `vm_base`, (2) `std::atomic_thread_fence(release)`, (3) push `(size=80, type=1, desc_ea)` to `W5` `0x01AC1600` + increment W4 dep counter (`0x01AC1080`/`0x01AC1400`) + bump SPURS readyCount under `spu_lockline_lock()`, (4) write final 4-byte GCM `JUMP` (`LS[0x39BD0].w3`) and call `gcm_note_spu_put` / `spurs_ready_line_written`.
  - No consumer bypass or queue reorder in Phase 1; shadow verification runs against the offline `w6_replay.py` fixture suite (isolated memory/atomic model, never double-executing against live shared guest atomics).
- **Staged Implementation Plan (pending coordinator approval):**
  - Stage 1: Implement native Variant-A (RSX-only) compiler against `w6_fixtures/w6_job_00..05.bin` (verifying byte-exact RSX command buffer + GCM jump + allocator commits offline).
  - Stage 2: Extend to Variant-B (`W6 -> W5` emitting) against `w6_fixtures_w5/w6_job_00..03.bin` (verifying byte-exact W5 descriptors, payloads, queue pushes, dep increments, and readyCount bumps offline).
  - Stage 3: Live quiet-host Monza A/B (`GT5P_NATIVE_W6=0` vs `=1`) measuring complete-span W6 CPU/frame, W5/W4 dependency latency, pacing, HUD clock, and FPS; then independently map 02.11 (`b01599C80`) once 01.04 is retained.

---

Date: 2026-12-01  
Branch: `perf/v0.3.5-draw-prep`  
Measured binary: `build_pgo_use\gt5.exe` (`37A03222...`, 01.04 consolidated source-fit 6-run PGO, `0` stale hashes, runtime `9bd1b201`). This binary predates the `933dfa9` startup policy; that policy is source-only until the next relink.
Scope: **Design and measurement contract only** (no producer bypass, draw bridge, diagnostic shadow, GPU compute, task graph, lifter change, or 02.11 address mapping implemented).

Coordinator follow-up after `a2c485b` (2026-12-01): a default-off diagnostic now exists; Section 3 below records its intended contract, not proof that implementation satisfies every condition. Its live comparisons are candidate matches. Command association re-reads guest command bytes; the index hook re-reads the original guest pointer after decode rather than a retained raw decode snapshot. Only the WB vertex mirror comparison observes the copied vertex bytes. Matching identical command bytes is not a consumer generation token, and live callbacks currently record pass `0`. Repeated byte counts plus unobserved cache-hit bytes cannot establish unique publication-byte coverage; the reported approximately 97% coverage claim is withdrawn. No consumer bypass is approved.

The saved `--w4-decomp` implementation chooses the latest preceding positive ready event using timestamp order. It does not record which release caused a dispatch. Its zero ambiguity count covers only its implemented duplicate/tie checks, not causal uniqueness. Consequently the source counts, pre-release proportions and representative upstream chains below are candidate associations, not established causal edges. Isolate the upstream item identity before assigning the delay to a particular workload.

---

## Native W6: what it is worth, from existing evidence (2026-12-02)

No new run, capture or benchmark. **Demonstrated game performance so far: none.** The code is in no build and has never run live; everything since Milestone 3 is correctness. Fixture and mutation counts say nothing about speed.

### What is supported, and its live share

| Operation | Fixtures | Share of W6 body wall at Monza | Basis |
|---|---|---|---|
| instanced static-mesh pass (Milestones 2, 3) | 1 | **1.9%** (48 of 2,487 jobs, 16.8 of 880.8 ms) | measured recognition, `m107-w6cov`, one window; input bytes changed during all 48 (allocator and stream lines) |
| node-list depth pass (Milestone 4), a 3-job group in each cycle | 9 | **about 2.1%**: mean 0.46 ms (0.28 to 0.56) of 20.4 ms W6 wall a cycle, 16 cycles of `m105-w6w5.csv` | **inferred** from job order and length against the 32-job capture; that recognition accepts these jobs live is not measured |
| everything else | | about 96% | the same cycles, same inference: the two large passes 4.5 ms (22%) and 2.5 ms (12%), the six-job group 1.7 ms (8%), the rest other models |

Together about 4%, 0.85 ms of one lane's wall a cycle, if every candidate is accepted. This is an estimated share of body wall time, not a measured share of job count or exclusive CPU time. The one-read work covers the second line on one fixture; it adds no coverage.

### Do the offline ratios still hold?

They are pass-level, offline, warm, one fixture, alone. Not measured since: the last figure is 14.0 to 14.8 us native against 45.0 to 47.1 lifted for `trk_05` (third step: recognition, planning, adapter, submesh re-reads inside; 0.31), up from 13.0 in the first step.
Later additions are not in it: 74 list-index, 17 material and 17 texture gets on that job (the index gets existed), the comparisons, and the resume bookkeeping when a hand-off is asked for. Building a hand-off (about 8 KiB and 128 registers) is
not in any ratio and is paid only when taken; then the lifted suffix runs as well, so a job handed over early can cost **more** than the lifted one. The 23 submesh re-reads cost about 1 us on a busier host; 34 more gets would be of that order, so roughly 0.33 is the
current guess for `trk_05`, unmeasured. Live jobs are longer than their offline copies (350 us against 208 for the instanced pass; the depth group about 150 each against 45 to 86), so the live ratio is unknown in either direction.

### Plausible payoff

Applying the guessed ratio 0.33 to the inferred coverage gives about 0.57 ms of lane wall time per cycle. This is an illustrative calculation, not a measured saving or an exclusive-CPU estimate. What it would do to a frame is unknown: W6 feeds the car pass through W5, other work overlaps it, and neither recognition overhead nor hand-off frequency has been measured live.
The parked re-entry experiment cannot calibrate an FPS prediction for this code: it changed concurrency, process CPU and simulation speed. Its FPS delta must not be scaled in proportion to a lane-time reduction. Even the arithmetic conversion from a hypothetical 20 ms frame to 19.43 ms assumes every saved instant shortens the critical path; it is not an established upper bound or expected result for this implementation.
The direct-addressing screen also failed to establish a gain, but it changed different code and does not predict this implementation's outcome. There is no supported numerical FPS forecast for native W6.

### What it would still cost

Open before anything live, each with its own study: state, shader pass, program, vertex format, node, box, node program and flags records; the opaque prefix; general interrupts; real concurrency and peer timing; allocator and unknown-commit recovery; readability; recognition cost on rejected jobs (the estimated unsupported share above is of body wall time, not job count); a switch, a live checker, 02.11 addresses. Broader coverage would
need the two large passes (34% of the wall), which are other pass families with W5 publication, matrix palettes and shader variety, at more contracts than the depth pass has.

### Recommendation

**Coordinator disposition: park native W6 here**, preserving the offline code, tests, fixtures and contracts. No further input-class work, native activation or coverage campaign is authorized by this checkpoint. The correctness results do not establish enough performance benefit to justify the remaining integration cost. The texture return alias is retained only as a conditional offline demonstrator: its repeated local-store tests require the held texture, inactive other units and disabled tail, and have no general concurrency or interrupt-safety claim.
If reopened, measure actual recognition acceptance and accepted body time before expanding semantics, then refresh complete-operation timing including all current reads and any hand-off cost. A proposed minimum such as 15% of W6 body time is a screening rule, not a promise of frame-rate improvement; CPU work and critical-path placement must also be assessed. Better-supported work already measured: the 02.11 profile-guided build (29.0 to 32.7 FPS at Monza, -15.5% CPU a frame), not released.

## Milestone 4, one-read texture record, offline (2026-12-02)

**Result: the texture record is read once, where the lifted code reads it and only when another texture is bound, and emitted from those bytes; a record this shape does not support is handed over at `0xF4A0` with them, after the state's commands.**
`trk_05`, offline. Source `src/gt5p_native_w6.{h,cpp}`, `..._adapter.cpp`; test `scripts/test/native_w6_texture.py`. Not in the build, never live. Supersedes the texture lines under "Open" in the material section below.

### The read (source)

| | |
|---|---|
| caller | `0x17418(material copy, table, pass)`: units 0..15, a halfword each at `+10`; `>= 0` a texture at `table + 68 * index`, `-1..-255` nothing. Called after the state, before the programs, for every alpha-tested draw |
| cache | `0xF400(cache, unit, EA)`: 12 bytes a unit at `27670`. Word 0 equal to the EA: returns, no read, no command. Else word 0 = EA and word 1 = 0 **before** the get. Cleared at the pass's setup, kept across draws, nodes and entries |
| get | `(EA & ~15, (EA & 15) + 67 & F0)`, tag 8, returning to `0xF4A0` (registered). 64 bytes here |
| copy | on `0xF400`'s stack (`+20`), pointer at `+60`; used until `0x1C1F8` has copied 13 words to the stream, then dead |
| use (`0x1C1F8`) | byte 9 = 0: the body's default texture instead; words 0 and 9 get their method from the unit (word 0 keeps its count half); words 1..8, 10..12 as they are |

On `trk_05` the captured list binds 17 times in 17 draws, so each is a read. A held texture is never read again, whatever guest memory holds.

### What changed

Recognition still inspects the record (a bad one declines); nothing of it is kept. The pass issues the same get at that point on the same misses and emits from it. A changed material that selects another texture reads that
record there too, not right after the material. Unsupported after the read: byte 9 = 0, another first word, another tenth word. Eligibility is unchanged and no texture value was added.

### The hand-off at `0xF4A0` and its return chain

State of the `0x17DA8` hand-off, plus: cache word 0 = the new EA and the state cache set; frames of `0x17418` and `0xF400` with their saved registers; the record and its pointer; the shader pass record at `2B260` (recognised bytes, its own class); `r80..r85`, `r126`.
7,849 to 8,045 bytes. The state's commands are in the stream buffer, partly flushed or not: stream position, allocator, IO words and the pending bytes are the prefix's own, as at every other boundary.

| From | Return address | |
|---|---|---|
| `0xF400` | `0x174C4` | registered: the rest of the unit loop |
| `0x17418` | **`0x17EA4` for `0x17EBC`** (no entry) | the call of `0x17418` again, from the same material copy. Unit 0 is held by the cache word set before the get, the other units are none (the shape requires it of the copy), and the tail at `0x174D0` is off (header byte `+30` is `EF`, read once): no read, no command, no state. It returns to `0x17EBC` by host return |
| `0x17C38` | `0x121D0` | as before |

This is the one thing the bridge executes twice: 16 tests of local store, no transfer. It is checked by the order, address and extent of every texture get (below) and by the planted cold cache, which then reads and binds again. `0x17FD0` would be a shorter return only when the programs are bound; it skips the bind otherwise (planted, caught).

### Results

| Test | Result |
|---|---|
| forced hand-off after every texture read: captured, repeated, one held, two in turn | 17, 102, 1, 85, all exact; poisoned 2,460 |
| state against the lifted checkpoint, outside the dead ranges | 205 of 205 |
| texture gets in order, address and extent, native alone and handed over at each read | 441 of 441 runs the same |
| written programs; counts and allocator room; cache state | 581 (19 reference failed); 600; 400 |
| real drain, channels and coherency, alone and with a peer | 34 of 34 |
| supported values, effect-scheduled (kept, restored) | exact 34,290, wrong 0; as recognised 8,532 wrong; 3,933 kept changes alter the output |
| unsupported values, effect-scheduled | exact 15,240, wrong 0, terminal 0; 3,792 handed over (terminal without a hand-off; as recognised 1,896 wrong) |
| read-scheduled, supported / unsupported | exact 4,320 / 1,920, wrong 0 (as recognised 2,457 / 546 wrong); 1,092 handed over, kept bytes the ones read in all |
| a held record changes | 156 exact, no read |
| a material read selects a record, the next one changes it | 5,200 exact, 1,600 handed over |
| with late materials, submesh records, indices, programs, full buffers | 4,000 exact, terminal 0 (431 handed over after a texture, 141 a material, 330 a submesh, 69 an index) |
| planted: kept record read again; held record read and bound again | 408 of 816 wrong; 148 of 148 rejected |
| planted at the boundary | 23 of 23 (cache cold or early, state's commands repeated, pending bytes dropped or changed, bind repeated or skipped, ...); four have no effect on this shape |
| texture index whose record the capture lacks | 120 reference failed: not parity |

**Ordered effects between the two reads.** The lifted setup leaves the stream empty before this pass, so a flush inside the state's commands does not occur in the capture. The test leaves 0 to 24 words of the buffer at the pass's entry, in both arms, with six
slab sizes: in 72 of 150 cases the native prefix flushes between the material and the texture read (60 with allocator effects too, all 72 with state bytes pending at the hand-off).

| There | Result |
|---|---|
| hand-off after the texture read, plain and poisoned | 1,050 exact; state identical 150 of 150 |
| record changed at each effect, supported / unsupported | exact 45,120 / 42,240, wrong 0 |
| the same with the record read right after the material (the code before) | 2,268 / 504 wrong |

### Open

Unrelated classes are as they were, read once at recognition or early: state (2 of 12 one-word changes differ), shader pass and programs, vertex format, node, box, node program, flags halfword. The hand-off carries the recognised shader pass and vertex format bytes.
No hand-off after an opaque draw or with a generation record outside the model: an unsupported record there is terminal. No interrupt was delivered at `0xF4A0` (one more drain hop chain runs in the repeated call); the accepted restriction is unchanged. The native pass reads
on unit 0 only; another unit's texture is an unsupported material, handed over at `0x17DA8`. Readability, unknown commits, real concurrency, live use: as before.

## Milestone 4, one-read material record, offline (2026-12-02)

**Result: the material record is read once, where the lifted code reads it, and drawn from those bytes; values this shape does not support are handed over at `0x17DA8` with them.** `trk_05`, offline.
`src/gt5p_native_w6.{h,cpp}`, `..._adapter.cpp`, test `scripts/test/native_w6_material.py`. Not in the build, never live.

### The read (source)

| | |
|---|---|
| address | get of `(EA & ~15, (EA & 15) + 67 & F0)`, 64 or 80 bytes, returning to `0x17DA8` (registered); called through `0x116F8`, `0x17C28` |
| when | only for a visible alpha-tested draw: 17 of the 23 submesh operations; after the submesh record, the flags halfword, the cull and the vertex format record; before the shader pass, state, texture and program reads. No ordered effect lies between the submesh read and this one |
| staged | `2B220 + (EA & 15)`; used until the texture loop `0x17418` returns, then dead. Read again for every draw, also when the same material follows |
| used | shader pass index `+4`, state index `+6`, sixteen texture indices `+10..+2F`: `>= 0` a texture, `-1..-255` unit left alone, `<= -256` another path. Nothing else of the copy |
| flags `+8` | **another read** (2 bytes, `0x18190`, every operation, before the cull); the copy's own `+8` is not used |
| behind it | shader pass at `0x17E08`, state at `0x17E9C` (skipped when its address is the bound one), texture at `0xF4A0` (the same), programs. Each is a read of its own after this one |

### What changed

Recognition still inspects the material. The pass now issues the same get (same range, tag 8) at that point and compares the used bytes with the recognised ones: equal, the prepared draw; different, or a changed submesh record,
the draw is made from the bytes just read. A changed submesh record no longer reads the material ahead. Supported late: another texture index, any value in the unused bytes, any `-1..-255` in units 1 to 15. Unsupported: another state or shader pass,
a texture on units 1 to 15, none or the other path on unit 0, a texture record the shape refuses. Eligibility is unchanged.

### The hand-off at `0x17DA8`

The state of the `0x11F40` hand-off, plus: in `0x11E88`'s frame the alternate record 0, the vertex format record (the recognised bytes) and its pointer; `0x17C38`'s frame with its eleven saved registers; `r80`, `r81`, `r86..r90`, `r126`; the bytes read at `2B220`. 7,565 to 7,761 bytes, 128 registers.
The frame stands 32 bytes higher than in the lifted code because the wrapper `0x116F8` is left out. Return address `0x121D0` (registered) for `0x1174C` and `0x12178` (not): those two only test the result, which is always 1 here. With technique 0, which the
shape requires in the pass header (read once), `0x16F90` returns 0 without a read, so the one path that returns 0 is closed whatever the later records hold; `0x12188` goes to `0x121D0` because the kept submesh record's `+C` is not 0.

### Results

| Test | Result |
|---|---|
| forced hand-off after every material read, captured and repeated list | 17 and 102, all exact; with poisoned dead state 1,428 |
| state against the lifted checkpoint, outside the dead ranges | 17 of 17, 102 of 102 |
| written programs; counts and allocator room; cache state | 581 (19 reference failed); 600; 300 (100 reference failed) |
| real drain, channels and coherency, alone and with a peer | 34 of 34 |
| supported values, effect-scheduled (kept, restored, back) | exact 21,420, wrong 0 (as recognised: 7,056 wrong) |
| unsupported values, effect-scheduled | exact 7,650, wrong 0, terminal 0; 3,920 handed over (without a hand-off 3,920 terminal; as recognised 3,136 wrong) |
| supported, read-scheduled (from a read on, one read, third value, only before) | exact 3,360, wrong 0 (as recognised: 2,025 wrong) |
| unsupported, read-scheduled | exact 1,200, wrong 0 (as recognised: 876 wrong); 1,090 handed over, the kept bytes are the ones read in all |
| with late submesh records, indices and written programs | exact 3,000, wrong 0, terminal 0 |
| planted: material as recognised; kept record read again after the decision | 2,901 wrong (read-scheduled); 629 of 802 wrong |
| planted at the boundary | 20 of 20 (the stream index and the kept flags have no effect on this shape) |
| texture index whose record the capture lacks | 784 reference failed: not parity, not recovered (terminal without a hand-off) |

"Another shader pass" is a copy of the one in use at a new address, "another state record" a copy with another alpha reference, both written beside the originals; the first changes reads, not the output.
A run that says *as recognised* is this test's own copy of the source with the old behaviour.

Regressions: hand-offs at `157E0`, `15334`, `11F40` and the interrupt study pass unchanged; ten fixtures exact, 39 of 39 native planted faults, adapter 10 of 10. `--fuzz` was not run (input reads before effects are unchanged).

### Open, not closed here

Read once at recognition as before, and not covered by this result: **texture record** (120 of 120 one-word changes differ), **state record** (2 of 12 differ), shader pass and programs, vertex format (the hand-off carries the recognised bytes), node, box,
node program. **Flags halfword at +8**: the coverage bit has no effect on an alpha-tested draw (120 exact); the opaque bit needs the depth pair, which this capture lacks (120 reference failed), so it is untested and still recognised once.
For a late texture index the texture record is read just after the material, before the state's commands, not at `0xF4A0`: its own timing stays open. No hand-off exists once an opaque draw was made, or with the
program's generation record outside the model's local store: an unsupported material there is terminal, as before. Interrupts: the accepted restriction (event mask 2, nothing parked or pending, synchronous own lists, no list command) is unchanged, and
no interrupt was delivered at `17DA8`. Readability, unknown commits, real concurrency and anything live are as before.

## Milestone 4, interrupt and list-stall feasibility, offline (2026-12-02)

**Result: one proof and one blocker.** Proof: the three hand-off states take the job's own real stall-and-notify with the real handler, and return, exactly like the lifted code (172 of 172 points). Blocker: a delivery the
lifted code makes between the ordered effects of one submesh operation has no boundary to stand on. `trk_05`, offline; test only (`scripts/test/native_w6_irq.py`), no source, runtime or policy change. Interrupts are **not** closed.

### What the interrupt is here (source)

- **Enabled events.** The manager writes event mask 2 (stall-and-notify). The body writes neither the event mask nor any list or list-stall channel, and its pass issues no list. Event bits are set in the runtime by: a list
  that reaches a stall element (`mfc_run_list`, the SPU's own issue or acknowledge), lost reservations (`400h`, masked), a tag update (`1`, masked). So **in this runtime no enabled event can become pending inside a native
  segment**: it issues only GETs, PUTs and lock-line commands. An event pending at the pass's entry is a decline. A hardware-like MFC, or a runtime that ran lists asynchronously, could make one pending at any time.
  The offline adapter now requires the exact event mask `2` before any effect, as well as no parked list or masked-pending event. Masks enabling reservation-loss or tag-update, and a zero mask, decline with the entire context and LS unchanged in the focused test. This is a restriction of eligibility, not permission to defer a newly enabled event. An exit assertion alone would only detect a violation after effects and could not provide safe fallback.
- **The event.** Just before each body the manager reads the next job's descriptor (`C00`, tag 0) and issues a fenced list (`45h`) at LS `1520` whose first element is a size-0 sentinel with the notify bit. The runtime runs it inline, parks one element, and
  `SPU_SN_DEFER=4` lets four hops pass: taken at `4200` in all 42 fixtures, before the pass. That policy is untouched; the test sets the counter aside and places the event itself.
- **The take** (`spu_take_interrupt`): at a drain hop with interrupts enabled. SRR0 = pc, interrupts off, all 128 registers saved by the runtime, then the vector at LS 0. **The return** (`0xAAC`) sets interrupts on and pc = SRR0; the first enabled
  dispatch at SRR0 restores the registers and drops the host frames below the taking drain loop.
- **The handler** (`A2C`, `22F0`): spills r78 to `1530`, saves every register through a stub it writes at `3FEC0` to fixed slots `3F9C0..3FEBF`, sets its stack 2,032 bytes below the interrupted one, reads and acknowledges
  the event and the stalled tags (each acknowledge resumes the parked list), then by tag: 0 with job state 1 makes it 2 and runs the loader (`2DA0`, `1B08`) over the descriptor; 3 and 5 wait and finish a load or store; 6 publishes a finished
  store (`3350`: dependency counts and ready counts by lock line). The loader can issue list GETs.
- **SRR0 and returns.** At a hand-off hop SRR0 is the hand-off entry. The taking loop is the drain of the call at `0x42F8`, or of the enclosing call in the lifted code; the return dispatches the entry by lookup, as the hand-off does.

### Handler footprint on this job

| | Quadwords |
|---|---|
| reads (lifted handler) | `A40`, `AD0`, `C00..C2F`, `DF0`, `11B0`, `1270..128F`, `12A0`, `12D0`, `13B0..13CF`, `1440..145F`, `1530`, `1580`, `1620..163F`, `16A0`, save area |
| writes | `C20`, `12A0` (state 1 to 2), `1440..145F`, `1530`, `1580`, `3F9C0..3FFFF` |
| MFC commands | none, only the acknowledge |
| shared with the pass (572 read, 812 written, DMA and stack included) | **none** |

The loader stops because every buffer mask at `1270`/`1280` is full, and no finished store is waiting (`12F0` = -1). In all 42 fixtures the handler issues no command and leaves state 2.

### Deliveries tested

The parked list and the event are held as "not reached yet" at issue and reached at one named point, the same in both arms. The lifted arm leaves its boundary through a hop to itself, so the same drain loop delivers with the same SRR0.

| Test | Result |
|---|---|
| pending and parked at the pass's entry; parked only | native declines, local store, registers and effects unchanged |
| at `157E0` before each entry 0..74 | 75 of 75: SRR0 equal and exact, one take, one return, list drained, handler inputs below `4000` equal, final memory, manager and registers equal |
| at `15334` after each index read | 74 of 74, the same, kept index in the saved r98 |
| at `11F40` at each submesh operation | 23 of 23, the same, kept record bytes unchanged across the handler |
| negative controls (event lost, twice, kept record changed, live register changed, another resume entry) | 12 of 12 rejected |
| reached after each of the 5 effects, native segment, then hand-off or pass end | final state equal in all 20; the native take is at another place in 11 of the 15 with a hand-off, and after the pass in the 5 without one |

One value differs and is excluded: `1530` holds the interrupted r78, a scratch register with no value at these points (written by the handler's first instruction, read only by its last).
The trace of each run gives issue, hold, reach, TAKE with SRR0 and stack pointer, the commands of the handler, IRET with the parked mask and event status, hand-off and effects.

### Skipped opportunities

The lifted pass makes 1,231 drain hops, 763 with interrupts enabled; the native prefix has none, and a hand-off adds one. For this event the order does not matter: the handler and the pass share no local store and
the handler issues no command, so it commutes with any part of the pass. **That is a fact about this event on this job**, not a licence to defer: a handler that loads, stores or publishes does not commute in general, and the
captured inputs cannot produce one. Missing for it: free buffer masks for the next job, a parked list on tag 3 or 5, or a finished store with its tag 6 list. None was made up. For the same reason no handler write to an input the pass reads later exists here (footprints are disjoint), so that case
and its difference from a write to a kept record were not tested beyond the planted ones.

### The first counter-example

Event reached after the visibility pair of a node whose stream buffer then chains (captured job, first slab `100h`): the lifted code can take it at `22040`, after the allocator pair and before the IO-table get and the stream PUT.

| Effect | Command | Boundary after it |
|---|---|---|
| 1 | visibility put | yes |
| 2, 3 | allocator get, put | **no; the lifted take at `22040` is here** |
| 4 | IO-table get | no |
| 5 | stream PUT | yes |

Over 69 slab sizes, 106 such deliveries. The native prefix can be at 1 or at 5, so a handler whose effects are ordered against the allocator or the stream would be misplaced. On the unmodified fixture no such gap exists: after each of its five effects the first boundary
(`15334` or `11F40`) has exactly the effects the lifted take has.

### The smallest finer design

A cooperative yield, not a delayed delivery: test `int_enable && (event_status & event_mask)` where the lifted code can take, and hand off there. The three boundaries already give one between operations. The gap needs a fourth, inside
the stream's reservation after the allocator pair (the lifted return `22040`), with the frames of `11E88`, its callee chain and the reservation's own registers; and the same at the IO-table get. Not built. Without it the only exact statement is: a native segment may run only
while no enabled event can become pending, which holds in this runtime and not in general.

### Limits

Harness stubs and the fixed decrementer as before; one event class, one job, one take per run; peer reservations not combined; other event bits (masked here) not tried; the interpreted save stub and the runtime's own register save are both in the path, so
a handler that failed to restore would be hidden by the runtime (planted register changes are applied after it). Open as before: other read-once classes, unknown commits, readability, real concurrency, live use.

## Milestone 4, one-read list index and look-ahead retired, offline (2026-12-02)

**Result: a changed list index is handed over after its one read, with the bytes that were read; look-ahead is out of the native source.** Offline, `trk_05` only, no live use, no FPS claim.
The three hand-offs are now: `0x157E0` (forced cuts only, a demonstrator of the state), `0x15334` (index read) and `0x11F40` (submesh record read). The last two are chosen only by what a semantic read returned.

### Look-ahead, traced

The retired path read an entry's index and submesh records once more before starting the entry, decided from those bytes, and let the lifted code read them again. It exists now only in the test's copy of the source.
Reads in the trace: *semantic* (the lifted code's gets, the native pass's own at the body's points) and *observation* (recognition, classification, look-ahead). One record, 48 bytes at `46F99600`, flag bit 2; the writer makes it bad after read 2 and good after read 3.

| Effect ordinal | All lifted | Retired path, writer counting every read after recognition |
|---|---|---|
| 2 | | recognition read: good; **look-ahead read 1**: good |
| 4 | semantic read 1: good | semantic read 2: good, **writer fires: bad** |
| 7 | | **look-ahead read 3: bad**, hand-off decided; **writer fires: good** |
| 9 | semantic read 2: good, writer fires: bad | lifted semantic read: **good** |
| 14 | semantic read 3: **bad**, used by the draw; writer fires: good | lifted semantic read: **good**, used by the draw |

Both things happened in this run. The **trigger moved** (the writer fired at ordinal 4, not 9), and because of it the **consumed version changed** (the lifted job draws the third use from the bad record, the bridged one
never does: first difference in event 16, the command bytes). It also shows the defect of the design: the bytes that decided (ordinal 7) are not the bytes used (ordinal 9).
Counting the writer on semantic reads only, the same run hands over at ordinal 12 on a bad observation, the lifted code reads the same bad bytes at 14, and the job is exact.

All 690 one-read runs, each run both ways, not inferred: counted on every read 175 exact, 345 terminal, 170 wrong; counted on semantic reads 690 exact. All 170 are exact in the second, so the moved trigger accounts for each of them.
That does not make the path right: an observation that is not the use cannot preserve an operation's version, so it was removed. The candidate gives 690 exact under the every-read schedule too, because its only
extra reads of the record are recognition's, before the operation.

### The index: entry, read, state

| Lead | Verdict |
|---|---|
| `0x152E4` | inside `0x152E0`, not registered |
| `0x15300` | registered; end of the read loop, before the staged word is loaded |
| **`0x15334`** | **used.** Registered; both index sizes meet here, r98 is loaded, nothing of the entry has been done |

The lifted read is one 4-byte get (`0x15300`, `0x152E0`, tag 8) into `3F530 + (EA & 15)`, copied into the word at `3F500` and loaded into r98 (`0x15330`). The native read is the same get at the same point, once. Recognition reads
the whole list before the operation, as an observation. On a difference the native pass stops and builds the `0x157E0` state for entry k with:

| State | Value |
|---|---|
| r98 | the index in the preferred word. The other words are stack residue; r4 = r98 at `0x15794`, and `0x129E0` uses the preferred word only |
| `3F500`, `3F530 + (EA & 15)` | the four bytes read; no reader left after `0x15330` (compared anyway) |
| r94, r97 | not advanced: `0x157BC` advances them after this entry. r100 is loaded at `0x15340` from the record |
| tag channel | 8, from the read |
| r80..r85 | dead (`scripts/diag/w6_live.py`: live at `0x15334` are r86..r99 and r101..r127, callee-saved) |
| return chain | `0x549C` as before; the node call `0x15794` is a real call from here, so `0x157A8` is its own host return |

An out-of-range index is not special: `0x129E0` compares it and returns 0. 6,013 to 6,209 bytes of local store, 128 registers; time not measured.

**Also corrected:** a pass whose recognition binds no program was refused a hand-off (ten combined runs stopped on it). The generation record is now required only once a program was bound.

### Whole operations

`scripts/test/native_w6_index.py`, comparison as before.

| Test | Exact | Wrong | Not parity |
|---|---|---|---|
| hand-off after each index read: captured list (74), drawing nodes repeated (12) | 86 | 0 | |
| state against the lifted checkpoint | 86 of 86 | 0 | the return-address word differs by design |
| irrelevant state poisoned | 1,032 | 0 | |
| list order, repeats, out of range | 600 | 0 | |
| index counts and allocator room | 600 | 0 | |
| matrix, binding, group state | 300 | 0 | 100 reference failed |
| written node programs | 300 | 0 | |
| late index before each effect: every entry, six values (two drawing nodes, two others, two out of range); captured, repeated list | 5,280 and 2,340 | 0 | 665 and 900 handed over; without a bridge 1,565 stop |
| late indices and the five submesh kinds together, written programs, no look-ahead | 1,500 | 0 | |
| nothing drawn at recognition, a late first draw | 400 | 0 | |
| **index visible to one semantic read**: kept, restored, changed again; every entry but the first, both lists | 1,470 (all handed over) | 0 | |
| real `spu_drain`/`spu_channels`/`spu_coherency`, each entry, alone and with a peer | 148 | 0 | |

Negative controls. Re-reading the kept index at `0x157E0` (the retired behaviour) on the restored and changed-again runs: **697 of 980 wrong**; in the others both versions have the same effects. Planted faults 15 of 15 (wrong kept
index, cursor and count on and behind, a second visibility pair, the previous entry again, lost registers, return address, stale stream and cache); the streams flag has no effect while every stream pointer is 0 and is held by the byte comparison.
The earlier read schedules of the submesh records are now aligned on semantic reads too, with no skip count.

### What this does not cover

Writers are placed by effects and by semantic reads; two reads with nothing between them, and real concurrency, are not distinguished. Recognition still reads the other model records once. Unchanged and open: interrupts and list stalls, program changes, the other
read-once classes, unknown commits, readability, opaque prefixes (refused), live use.

## Milestone 4, continuation inside an entry, offline (2026-12-02)

**Result: go, offline, on `trk_05`.** The native prefix can also stop inside a list entry, at the registered entry `0x11F40`, and the unmodified lifted code
finishes the operation, entry, list and job identically. The five late unsupported submesh kinds have **no terminal run left**. This closes the
last section's counter-example and nothing else: no live use, no new shape, no FPS claim.

### The boundary, and why not `0x12CA0` or `0x15108`

| Entry | Place | Verdict |
|---|---|---|
| `0x12CA0` | after the visibility pair, before the program's first read | no record read yet, but covers only an entry's first submesh |
| `0x15108`, `0x12CDC` | after an opcode, before the next | the unsupported record is only known once read; resuming here reads it **again** and may see a second version |
| **`0x11F40`** | inside the submesh operation `0x11E88`, just after its 48-byte record get and before the first use of it | **used.** One read: its bytes stay in `29E70` and the lifted code takes them from there. Covers first and later operations alike |

Before it: the entry's list read, node, culling, visibility pair, every earlier operation of the entry with its uploads, flushes and slab chains, the window refill before this
opcode, and this record's get. After it: level of detail, culling, caches and draw of this operation, the rest of the node program, the rest of the list.
The records behind it (material, format, texture) are read by the lifted code at its own points; the native pass read them only to classify.

### Return entries

| Frame | Lifted return | Built | Why they are the same |
|---|---|---|---|
| `0x11E88` | `0x12F6C`, not registered | `0x15108`, registered | `0x12F6C` is one branch to `0x15108` (opcodes `3B` and `3C` share the call at `0x12F68`) |
| `0x129E0` | `0x157A8`, not registered | `0x157BC`, registered | `0x157A8..B8` does five things: r80 = r3; r3 and r98 = tests of r99; branch to `0x157BC` when r99 is 0; otherwise the call `0x1E048`. **r99 = 0** is guarded: the list record's stream words `+08..+4B` must be 0 or the pass declines. r3 and r98 are written again before any read. r80 is read once, at `0x157C4`, into r96 |
| `0x15160` | `0x5450`, not registered | `0x549C`, registered | one branch to `0x549C` |

r96 only becomes r3 at `0x157F4`, and `0x549C` writes r3 first. `scripts/diag/w6_live.py` computes this over the disassembly: at `0x157BC` the live registers of the list loop are r80 and r86..r103 but r98.
Any of the three lifted addresses in its frame, or `0x15794` for the node, is a planted fault, and each is caught.
On the real runtime the drain loop of the pass's call dispatched `0x15108`, `0x157BC` and `0x549C` (its `drain-resume` lines), with no restart or interpreter line.

### State added to the previous table

7,149 to 7,345 bytes of local store in all, 128 registers. Time not measured.

| State | Value |
|---|---|
| frame of `0x129E0` (496 bytes, sp - 496) | r86..r93 of the list loop, r126, return `0x157BC`, back chain; r80..r85 dead |
| its `+70` | draw mode, level blend 0 (`0x122F0` returns 0 when node `+12` is 0, which the pass requires), byte 0 |
| its `+80`, the program reader | {program EA + window, bytes left, `2AC00` + cursor, program EA}; the cursor is past this opcode's operands |
| `2AC00` | the 512-byte window; refills `0x16C60` (past 384: 128 kept; past 511: read again from there) |
| frame of `0x11E88` (496 bytes) | interpreter r89 (pass struct), r90 (model), r91 (mode), r92 (node flag 12), r126; return `0x15108`; back chain |
| registers | r80 = `29E70`, r81/r92 = draw mode, r82 = model, r83 = submesh, r84 = struct, r90 = 0, r91 = flag, r93 = `+70`'s address, r94..r103 the list loop's with the entry not advanced, r100 = stride |
| `29E70`, `29EA0` | the record read; the node (no reader left) |
| `275C8`, `275D4`, `275D8` | live here: shader pass, fragment key, vertex program, or 0 after a node start or a taken select |

**Dead here, from the liveness over the disassembly:** interpreter r80..r88 (no opcode the pass takes reads them before writing; r85 is written by the fetch); every local of `0x129E0` but `+70`, `+80` and the saved area;
at `0x11F40` every register but r1, r80..r84, r90..r92, r93.. up; staging `29ED0`, `2AB40`, `2B200..`, each filled by the one function that reads it. Programs with other opcodes are declined at recognition;
for them the slots `+20..+60`, `+A0`, `+F0` would also have to be considered.

### Whole operations

`scripts/test/native_w6_mid.py`, same comparison (ordered effects, tags, sizes and bytes, live-outs, matrix state, manager hand-off).

| Test | Exact | Wrong | Not parity |
|---|---|---|---|
| hand-off at each submesh operation: captured list (23), drawing nodes repeated (138) | 161 | 0 | |
| state against the lifted checkpoint, every byte outside the dead ranges, registers, tag | 161 of 161 | 0 | three return-address words differ by design |
| irrelevant registers and local store poisoned, 12 ways each | 1,932 | 0 | |
| node programs written from scratch, opcodes `05 09 0A 3B 3C`: selects, jumps, refills (317 handed over in a refilled window) | 1,169 | 0 | 31 without a reference operation |
| state compared in them | 144 of 144 | 0 | |
| index counts (0 included) and allocator room | 800 | 0 | |
| matrix, binding, group, flag-byte state | 450 | 0 | 150 reference failed |
| culling, visibility flag set | 246 | 0 | 354 reference failed |
| operations that draw nothing | 400 | 0 | |
| real `spu_drain`/`spu_channels`/`spu_coherency`, each operation, alone and with a peer | 46 | 0 | |

Captured-list hand-offs follow 4, 6 and 7 of the 13 events. **Planted faults: 27 of 27 caught** (duplicate visibility and allocator pairs, the whole entry again, an operation twice, one skipped, cursor, window contents, its guest address,
its offset and length, return addresses, frames, registers, caches). Three more change nothing here and are held by the byte comparison only: cold shader-pass cache, cold
program caches (binding again finds the programs the context holds; together with a context that holds none it is caught), and the tag channel (a record read follows before a command shows it).

### Late submesh records

| Kind, each | Terminal without | With the boundary between entries | Inside |
|---|---|---|---|
| primitive type 7, primitive type 1, index size bit, two hiding bits; captured list, 276 runs | 70 | 50 | **0** (276 exact, 70 handed over, 55 with changed output) |
| the same, repeated list, 897 runs | 729 | 345 | **0** (897 exact, 729 handed over, 541 with changed output) |

The same kinds one to three at a time, in written programs and repeated lists, with list indices changing as well: 1,500 exact, 759 handed over, nothing else.

**Read schedule.** Effect-boundary writers cannot separate reads with no effect between them, so this class also has writers placed right after the nth read of one record: changed from the next read on, for one read only, and for one read followed by
a different unsupported value. 2,070 exact, 1,725 handed over. Reading the kept record again at the resume is rejected in 850 of 1,150. The older look-ahead path gives
175 exact, 345 terminal and 170 different under this schedule. Its extra read may move when the scheduled writer fires, but that explanation is inferred, not traced; these results do not establish its correctness. The between-entry state bridge remains separately demonstrated for forced cuts, while automatic look-ahead recovery is unresolved. Changed **list-index** handoff also reads the index twice, once natively and once lifted; preserving one observation across that handoff is not established.

### What this does not cover

The five kinds are the late submesh values demonstrated. The mechanism does not look at the value, but malformed records and records the capture lacks are not claimed. Still open: opaque prefix (refused), a program without a generation record (refused),
a submesh table not on 16 bytes (refused), interrupts and list stalls (in the prefix and at the three resume hops), every other read-once class (node, box, program, material,
format, texture, state: a change in them is not looked at, before or after the hand-off), readability, sink and allocator errors with unknown commit, real concurrency, other fixtures' shapes, any live use.

### Ranked live contracts that remain

1. Look-ahead retired and traced, list index handed over on one read: done, see the section above.
2. Interrupts and list stalls at the demonstrated boundaries and their resume hops. Then the other read-once classes by measured differences, with a continuation established at each class's own read.
3. Sink and allocator errors with unknown commit. 4. Readability at each read's time. 5. Real concurrency.

## Milestone 4, continuation study: one boundary, offline (2026-12-02)

**Result: go for one boundary, with a concrete limit (closed by the section above).** A native prefix of the node-list pass can hand the operation to the unmodified
lifted suffix between two list entries, at the registered entry `0x157E0`, and the whole job is identical. The boundary does **not** recover
a value found unsupported inside an entry; the finer boundary that would need is named below and not built. Offline only, `trk_05` only:
no switch, not in the build, no live hook. "After-effect recovery" stays open.

### The boundary

`0x157E0` is the list loop's head test. `0x157BC` (the advance) falls into it after an entry, and the list setup branches to it before the first.

| | Effects |
|---|---|
| Before it, entries 0..k-1 | every visibility get/put pair, program uploads, stream flushes, slab chains and cache-line gets of those entries. Commands they emitted may still sit unflushed in the 2 KiB stream buffer: that is state, not an effect |
| After it, entry k | its list read, node read, culling, visibility pair and draws, then the rest of the list, `0x549C` (chain iterator), `0x11400`, `0x19C08`, return to `0x42FC` |

`0x15794` and `0x157A8` are not usable. `0x157A8` is a return address inside generated code, not a registered entry; entering at `0x15794` runs
`0x129E0` again, which repeats an entry's visibility pair and draws if they were already done.

**Return chain.** Generated calls are host calls: `bi $r0` only sets `ctx->pc` while `host_depth > 0`, and the drain loop of the call site compares that
with its own return address. Entering the suffix from the pass's call site (`0x42F8`) leaves no host frame for `0x15160`'s caller, so its
return address decides where the drain loop goes. The lifted one, `0x5450`, is **not registered** (it is one branch to `0x549C`), so setting a pc is not
enough. The built frame holds `0x549C`, which is registered and is where `0x5450` goes. No continuation thunk is needed. The entry hook sets
`pc = 0x157E0`, sets the trampoline to `spu_indirect_branch` and returns to the host; `spu_drain_call(ctx, 0x42FC)` then dispatches `0x157E0`, comes back with
`0x549C`, dispatches that, and ends when `0x42FC` is reached (it logs one `drain-resume` line). With `0x5450` in the frame the offline dispatcher
stops; the real runtime finished one run identically, by the drain's restart path as its source reads (not traced), which is not a contract.

### State at the boundary

All of it is built by `materialize_list_handoff()` from the registers at `0x5158`, the bytes the native pass read, and the native caches. Nothing is copied
from a lifted run. 6,005 to 6,201 bytes of local store, 128 registers. The time this takes was not measured.

| State | Value, and the code that leaves it |
|---|---|
| r1 | entry sp - 352 - 624, each word |
| r86, r101, r103, r102 | list record, pass struct, model, mode (`0x5428`..`0x5448`, `0x15160`) |
| r87..r95 | record quadwords, rotated; r94 preferred word = list + 4k |
| r97, r96, r99, r126 | k; any-drawn (dead, see below); any-stream; 0 minus `0x151E8` in the other words |
| r104..r125, r127 | the job's, untouched |
| frame of `0x5158` (352 bytes) | LR, r80..r86, r126 of the entry; back chain; iterator `{header, -1, kept, 0}`; header `+40..+6F`; list record |
| frame of `0x15160` (624 bytes) | LR `0x549C`; r80..r86 as at `0x544C` (r80 = flags & 15, r81 = model, r82 = header copy, r83 and r86 = the flag quadword turned and plain, r84 = 0, r85 = `FFFF0000`); r87..r103 of the entry; r126 = 0 minus `0x5168` |
| `273D0` | header copy, 176 bytes |
| `27580`..`275B2` | header `+00..+32` (`0x48E0`); `275C0` byte 0 = (old & 3F \| 82) & ~19, byte 1 & 7F (`0x5D28`) |
| `275CC`, `275D0`, `275DC` | state record once sent, vertex format bound, `cam[AD0]` once sent or that minus 1 |
| `27670` | 16 texture slots, cleared by `0xF3A0`; slot 0 = the bound record |
| `27D60` (2,784), `288C0` (1,280) | camera and states with overrides; pointer words at `+B08..+B57`, -1 at `+1090` (`0xFDB8`) |
| model header copy | stamp `cam[9C0] - 40000000h` in each fragment-program and set record (`0xF508`, `0xF5A8`); `cam[9C0]` in the bound program's record (`0xFCB4`) |
| `2B800`..`2B82F` | -1 after a draw (`0x199F8`) |
| `3BE00`, `3C600` | vertex and fragment program records the context words `39C14`/`39C18` name |
| `38000..0C`, `39BF4..FC`, the 2 KiB buffers, `39C80..`, `3885C..68`, `38010`, `39400`, `39A88..39B8F` | already the native pass's own state |
| MFC | tag channel = last command's; reservation, atomic status and lock-line buffer left by the real commands; no outstanding list; tag masks and size registers are written before use |
| Control | interrupt enable, mask and event status unchanged; `host_depth` and the drain loop are the call site's; image unchanged |

**Dead at this boundary, from the disassembly:** r0, r2..r85, r98 and r100 (written before read in `0x15250`..`0x15794`); r96 (only reaches r3, overwritten at
`0x549C`); the other words of r86..r97; `275C8`, `275D4`, `275D8` (cleared at `0x12C14` in each entry that passes culling, before any reader); record staging
`27480`, `27960`, `29E70`, `2AB40`, `2AC00`, `2B200`; locals `3F4F0..3F5BF`; everything below `3F4E0`; the tag channel before entry 0 (its list read sets it).

**Two facts this found.** The fragment program's generation word is stamped when it is bound, also in this shape; the native pass does not
write it (no reader left in the job, but a suffix needs it). And the second table's count in the model header is at record `+2`, not `+0`:
`list_model_supported()` bounded the wrong halfword, now corrected.

### Whole operations

`scripts/test/native_w6_cont.py scratch/pv/w6_fixtures_trk/w6_job_05.bin` (events with tags, sizes and bytes, live-outs, matrix state, manager hand-off):

| Test | Exact | Wrong | Not parity |
|---|---|---|---|
| hand-off before every entry 0..74 | 75 | 0 | |
| built local store, registers and tag against the lifted checkpoint, all bytes outside the dead ranges | 75 of 75 | 0 | one word differs by design (the return address) |
| irrelevant state poisoned: before the prefix, at the resume, both | 200 | 0 | |
| list order, repeats, out-of-range; random boundary | 600 | 0 | |
| index counts and allocator room (flush and slab boundaries) | 600 | 0 | |
| matrix, binding, group, flag-byte state | 200 | 0 | 200 reference failed (uncaptured reads) |
| culling, visibility flag already set | 241 | 0 | 159 reference failed |
| real `spu_drain`/`spu_channels`/`spu_coherency`, 0..74, alone and with a peer reserving the allocator line | 150 | 0 | |

In every bridged run the observer at `0x157E0` saw no lifted visit before the resume. The drawing entries are 50 and 51, so boundaries 51 and 52 follow
4 and 7 of the 13 events; the repeated lists cover warm caches. **Planted faults: 19 of 19 caught**, among them an entry issued twice, an entry skipped, one more
allocator pair, one more visibility pair, stale stream address, tag channel, return address (and `0x5450` itself), stack pointer, saved registers, and each cold cache.
Leaving a built quadword at its entry value breaks 25 of 352 (entry 0), 124 of 462 (51) and 179 of 526 (74): that is fixture liveness, not a
proof; completeness rests on the byte comparison and the disassembly. The entry-74 comparison includes bytes nothing on this fixture reads.

### Late values

**Superseded:** "with" below is the retired look-ahead; see the one-read sections above.

Two classes, changed before every effect. "Without" is the current native pass, "with" looks at an entry's index and submesh records before
starting it and hands over if it cannot take them.

| Late value | Without | With |
|---|---|---|
| list index (other node, repeat, out of range), every entry | 3,075 exact, 441 stopped after effects | **3,516 exact**, 441 handed over, 0 left |
| submesh flags: primitive type 7 or 1, index size bit, two bits that hide the submesh (five kinds, all handled by the lifted code with captured records); captured list, each | 206 exact, 70 terminal | 226 exact (20 handed over, 18 with changed output), **50 terminal** |
| the same, drawing nodes repeated, each | 168 exact, 729 terminal | 552 exact (384 handed over, 300 changed), **345 terminal** |

**The list-index result holds at effect-boundary resolution, in this harness.** A write between the look-ahead and the read is also caught (the
read itself hands over), but real concurrency was not run. **The submesh result is a counter-example to the boundary:** a record that
changes after its own entry's visibility store is found at `0x11F40`, when the entry's effects have begun. Resuming at `0x157E0` would repeat them; nothing
in this state can express "half an entry". It stays terminal.

**The finer boundary that class needs:** after one submesh operation, before the next opcode: `0x15108` (registered; refills the window, then `0x12CDC`),
and `0x12CA0` (registered) for an entry's first one. It adds `0x129E0`'s 496-byte frame (saved r80..r93, r126 and a return address `0x157A8` that is not
registered), the interpreter registers, the 512-byte window and reader at `sp+80`, the box and node copies, and the three shader-pass words that are dead
here. `0x157A8` would become `0x157BC`, which is equivalent only while r99 is 0 (no per-node streams) and r96 is dead. Both facts are guarded or shown here, but the
boundary is **not demonstrated**.

### What this does not cover

A sink or allocator failure with an unknown commit: the state at such a point is not a boundary, and continuation is not recovery from it. Interrupts during the
prefix or at the resume hop (the drain loop takes a pending one there, with `srr0 = 157E0`; not tested). Opaque draws (the hand-off is refused once one ran). A
program without a generation record (refused). The instanced shape. Other read-once classes: a change in node, material, texture, format or program
is not looked at. Real concurrency and readability. Any live use.

### Ranked live contracts that remain

1. A mid-entry boundary (`0x15108`/`0x12CA0`), offline on `trk_05`, only if late submesh values are to be closed. This is the next bounded step; the frame and reader state above are its whole scope.
2. Interrupts and list stalls: yield at the same boundary, and the resume hop's own interrupt.
3. Remaining read-once classes, by measured differences (texture, material, format and attributes; state and programs; node, box, program).
4. Sink and allocator errors with unknown commit: a separate ownership rule.
5. Readability at each read's own time.
6. Real concurrency, two host threads on the real coherency code.

## Milestone 4, third step: when the depth pass reads its inputs, and the submesh record repaired (2026-12-02)

Offline only; eligibility unchanged (10 of 42). One class of read-once input is repaired for supported changed values, with late unsupported values still terminal. The others are measured, not closed.

### Read schedule of the lifted pass

From `trk_05`'s capture, in effects issued before the read (13 in the job, the first four before the pass). Counts are reads / records.
"Staging" is the local-store buffer and how long the body uses it. Native: **R** = read once at recognition, **U** = at the body's own point.

| Class | Body, local store | Reads | Ordinals | Lifetime of the copy | Native | A changed value |
|---|---|---|---|---|---|---|
| pass header, camera, overrides, list record | `0x51C0`..`0x4C74`; `273D0`, `27D60`, `3F7D0`, `3F490` | 1 / 47 / 1 | 4 | whole pass, read once | R, same ordinal | no difference |
| list entry | `0x152E4`, `3F530` | 74 / 74 | 4..9 | one entry | U, compared | 22 reported |
| node | `0x12A9C`, `29EA0` | 74 / 74 | 4..9 | one node | R | 2 of 888 differ |
| node box | `0x12B68`, `29ED0` | 15 / 15 | 4..9 | one test | R | none seen with this probe |
| node program | `0x128F0`, refill `0x16C60`, `2AC00` | 4 / 4 | 6..9 | 512-byte window | R | 6 of 48 |
| **submesh** | `0x11F40`, `29E70` | 23 / 23 | 6..9 | one draw; re-read every time | **U (this step)** | **55 of 276 before, 0 after** |
| material flags (2 bytes) | `0x18190` | 23 / 13 | 6..9 | one draw | R | not probed |
| submesh box | `0x113A4`, `3EFD0` | 40 / 25 | 6..9 | one test | R | none here, 12 in `res_02` |
| vertex format, its attributes, stream table | `0x120B0`, `0x15D1C`, `0x15D7C` | 17 / 2 | 6..9 | one draw, up to 12 uses of one record | R | 4 of 18; 10 of 24 |
| material, shader pass | `0x17DA8`, `0x17E08` | 17 / 10, 17 / 1 | 6..9 | one draw | R | 37 of 120; pointers only |
| texture | `0xF4A0` | 17 / 10 | 6..9 | one draw, skipped when the EA is the bound one | R | 41 of 120 |
| state | `0x17E9C` | 1 / 1 | 6 | until another state, or an opaque draw | R | 2 of 12 |
| program pair, its descriptions and lists | `0x16F74`, `0x17738`, `0x17854` | 2 / 1 each | 6..8 | until a node, a taken select or an opaque draw | R | pointers only, not probed |
| vertex microcode, fragment header | `0x21ECC`, `0x18D5C`; `3BE00`, `3C600` | 2 / 2, 1 / 1 | 6 | until another program | R | 4 of 24; 2 of 12 |
| opaque pair table | `0x21BB8`, line cache | `res_03` only | | cached line | U, compared | reported |

The **model header** is not in this table: it is delivered to LS `2C400` by the job's own DMA before the pass, the body uses that
copy, and no read of its first 512 guest bytes happens during the pass (0 in four fixtures). Its tables elsewhere in the model are ordinary guest reads.
"No difference" means no effect differed for the one value probed, at effect-boundary resolution. It is not immutability, and two reads with no
effect between them cannot be told apart by this harness. The capture's repeated equal bytes were not used as evidence of ownership.

### The repair

The record is 48 bytes at `0x11F40`, read into `29E70` at each submesh operation, after the previous draw's last command and before anything
of this one; the body keeps that copy for the whole draw. The native pass now does the same: one 48-byte read (tag 8) per submesh operation, culled
ones included, into a copy used for that draw. An unchanged record uses what recognition prepared. A changed one is evaluated again from those
bytes, so level of detail, box, vertex format, material and values all follow the new record. There is no recheck after effects.

`ERROR_INPUT_CHANGED` was not the fix: changed values run to the end. The value domain was widened where the body is total: an index count of 0 (the
body's unindexed draw, `0x1F838`), counts up to 128,000 (the most one 2 KiB buffer holds), any offset.

Same tests on the old and new code, `trk_05`:

| Schedule | Before (exact / wrong) | After (exact / wrong) |
|---|---|---|
| index count changed before each effect (the previous information line) | 29 / 7 | 36 / 0 |
| count and offsets of every submesh, before each effect; there and back; same value rewritten | 759 / 114 | 897 / 0 |
| changed between two uses in a repeated list | 155 / 245 | 400 / 0 |
| structure (level of detail, box, format, material, ignored flags, whole record) | 1,307 / 165 | 1,472 / 0, 18 reported unsupported, 10 reference failed |
| values this shape does not support | 832 / 110 | 732 / 0, 184 declined before effects, 280 reported after |

All ten fixtures pass, all sets wrong 0. Planted faults 39 of 39 (five new: changed record ignored, only its values taken, newly
visible submesh kept hidden, unindexed draw dropped, unsupported record skipped). Adapter 10 of 10 on all ten.

### What this does not close

**The gap is the continuation.** A record that becomes one this shape does not support (other flags, an alternate record at `+2C`, a count above 128,000, or
a material or format it declines) after the pass has issued effects returns `kErrorLateInputUnsupported`. There is no way back to the lifted code, so
it is terminal: 280 of 1,196 such schedules on `trk_05`. The exact precondition for this class is: *from the pass's first effect to the last use of a
submesh, its record only takes values the shape supports*. Nothing in the source establishes that, so the class is repaired for supported values
and **not closed**. A changed record's own material, format and texture are read together at the submesh's read, not at each one's later point.

Read-once, and why: node, box and program (their reads decide the order of later ones), material, format, texture, state and program records (each
needs its own supported-value rule and the same continuation). The table shows which of them differ today. Interrupts, list stalls, readability,
after-effect recovery and real concurrency are unchanged and block anything live.

### Cost

Whole operation with recognition, planning, adapter and the new reads (1,000 runs, PGO, three times): `trk_05` 45.2, 47.1, 45.0 us lifted, 14.1, 14.8, 14.0 native
(13.0, 12.8, 13.2 in the first step); `res_03` 81.3, 79.5, 82.7 against 22.8, 21.3, 22.9 (19.9, 19.7, 19.6). Guest reads 399 and 602 (376 and 552). The host was busier than
in the earlier runs, so the increase is not a clean figure. No FPS claim.

### Ranked plan for the remaining live contracts

1. **Continuation at a boundary.** Study resuming the lifted pass from native state at an actual list-entry or submesh continuation: which registers, stack frames and local
   store it needs. `0x157A8` is a return address inside the generated `0x15794` function, not a separately registered entry. A continuation must preserve the already-issued prefix and resume before the first unhandled effect; restarting an earlier entry can duplicate effects.
   This may address late unsupported values at a proven boundary. It does not establish recovery from arbitrary sink or allocator failures, especially when commit status is unknown.
   Bounded: a proof or a counter-example on `trk_05`, offline. If it fails, stop further class expansion pending a different contract.
2. **Interrupts and list stalls**: with (1), yield at the same boundary when an enabled event is pending, and reproduce a stall at job start in the runtime test.
3. **Remaining read-once classes**, by measured differences: texture, material, vertex format and attributes; then state and programs; then node, box and program. Same method, each with its supported range.
4. **Readability**: check at each read's own time, with (1) as the failure path.
5. **Real concurrency**: two host threads on the real coherency code, after 1 to 4.

No further pass family before 1.

## Milestone 4, second step: the shadow cascades' complete depth pass, offline (2026-12-02)

The six depth passes behind `39A88 = 1FF31FB2` (`trk_06`/`07`/`21`/`22`, `res_03`/`04`) are now exact, and so is
`res_02`. **Eligible fixtures: 3 of 42 before, 10 of 42 now** (nine node-list depth passes and job 5). Still offline:
not in the build, no switch, never run live. The numbers in the first step's section below are that step's.

### Matrix state, decoded

The context at LS `0x38880` (the body's `0x1E3E0`, `0x22C10`, `0x229A0`, `0x1C618`, `0x1C730`):

| Word | Meaning in this pass |
|---|---|
| `39A48`, `39A58` | tops of the model and projection stacks: the product's only sources |
| `39A8C` bit 4 | the product cached at `39400` is out of date. Set: computed from the sources, stored, bit cleared. Clear: **the cache is used as it is**, whatever the sources hold. The other low bits are other products, the high half the inverses |
| `39A88` high half | changes not yet merged. Merged into both halves of `39B00`/`39B04` and cleared at the next register update |
| `39A88` low half (`39A8A`) | generation counters of fragment-program matrices (`0x1C530`, counters from `39AAC`). Only reached by a program with such constants. **This is where 1FF3 and 1FB2 differ, and this pass never reads or writes it** |
| `39B08` | active vertex registers, bit n = register n |
| `39B0C` + n, `39B2C` + n | what register n is bound to (4 = the product), and what was last sent (`FF` = nothing) |
| `39B04` bit 4 | the product changed since it was last sent |
| `38010` | context groups to send: 1 registers, 2 viewport, 4 scissor, 8 multisampling, `10` surface, `20` a counter |

Register 0 is sent when the product's dirty bit is set or the last sent kind is not 4; a new binding forces it. A clean
binding with a clean dirty bit sends nothing. `39A90..39ABC`, `39B0D..39B2B`, `39B2D..39B4F` and the other cached
matrices are not read. Another active register declines. The native pass writes the same post-update state, and the
test compares it (`38010`, `39400`, `39A80..`, `39B00..39B8F`).

### What else the cascades needed

The matrix word was only the first guard. Each of these was read from the disassembly, then tested:

- **Longer node programs.** The 512-byte window and its two refills, reading only what control flow reaches. Draw opcode `3B`.
- **Opaque submeshes** (material bit 15). No texture or state record; the program pair comes from a table (`39BE0`)
  through the lock-line cache (an ordered effect on a miss), drops all register bindings and forces the state record
  and shader pass again at the next alpha-tested draw. Only `res_03` draws any.
- Programs the context already holds (`3885C`, `38860`, byte `38868`), vertex formats with other attribute counts,
  submesh flags `4000`/`1000`, submesh level of detail.

### Corrections this step found

- **Milestone 3 (line cache):** a refilled way keeps its number; the old code cleared it. Wrong as soon as two lines share a set.
- **Milestones 2 to 4 (surface formats 11 and 12):** the alpha reference is sent as a half float. Now declined in both shapes.
- **First step:** reads after a node's last draw (culled submeshes, window refills), and the shader pass being forgotten at a node
  or a taken select, move the MFC tag seen by a later lock-line command. Also programs already held by the context.

### Evidence

Per fixture (nine depth passes, raw counts; all sets wrong 0, `scripts/test/native_w6.py`): whole operation identical, 13 to 23 ordered
events with tags, live-outs and manager hand-off; product cache stale and clean against different sources, each source alone
(`trk_05` 357 exact, 43 not parity); register binding and groups (1,152 combinations, 850 to 1,148 exact, the rest not parity);
bytes decoded as unread randomised; NaN, infinity, signed zero, denormals (`trk_05` 583 exact, payloads included); node programs written
from scratch 1,200; programs the context holds 128; draw kinds mixed, table across lines (`res_03`) 600; table changed under
the job 16 input changed. Live-outs: each of the 423 to 499 quadwords the lifted pass wrote outside the compared ranges was
changed at its return; none matters later. Planted faults 34 of 34 rejected (stale cache used, clean cache recomputed, wrong
half, wrong source, bit not cleared, whole word cleared, pending dropped and others). Byte sample, 1 in 11 of `res_03` and `trk_06`: 18,424
exact, 1,365 declined, 18 reference failures (4 crashes: 3 located in the lifted init and one location inferred, 13 read records the capture lacks, 1 both sides).
Runtime adapter 10 of 10 on all ten fixtures. **Not parity, and not counted:** runs whose reference reads records that were not captured
(up to 617 in one set), input-changed errors, declines.

### Cost, offline

`res_03` (36 draws, the largest), 1,000 runs each, recognition, planning, adapter and every command inside, three runs: release
flags 86.4, 86.4, 86.0 us lifted against 19.9, 19.9, 19.8 native (0.23); PGO 79.1, 78.8, 78.9 against 19.9, 19.7, 19.6 (0.25). 552 guest
reads (30,842 bytes) against 618 in the lifted job. One warm fixture, nothing else running on the lanes: no FPS figure.

### Remaining blockers, by structure

| Rank | Fixtures | What is missing |
|---|---|---|
| 1 | `0453` with `38010 = 1`, 6 (`trk_00`/`01`/`15`/`16`/`30`/`31`) | header `+24` (level of detail 0), `+74` and `+A4` set: further records after the list one, and other models' passes in them; up to 10 fragment programs and 11 secondary lists |
| 2 | `0412`, 3 (`trk_04`/`19`, `res_01`) | header mode 0 (the body's other state and selection path), 3 shader passes and states, 3 secondary constant lists; smallest of the rest (260 to 270 reads) |
| 3 | `0411` without further records, 2 (`trk_03`/`18`) | the same mode with material constants: 47 shader passes, 10 states, 23 fragment programs |
| 4 | `0411` with further records, 15 | as 3 plus 16-bit lists, chained records and other models; `trk_08`..`13` are small, `trk_02`/`w5_03` very large |
| 5 | `0413`, 3 (`trk_14`/`29`, `w5_02`) | as 1, 31 to 50 states, up to 468 lock-line gets |
| 6 | `0011`, `0050`, 3 | not studied |

Nothing here recovers the 96.3% of Milestone 3: that is the body time of every declined job.

### Not established

Unchanged and blocking for anything live: live input order, interrupts and list stalls during the pass, recovery after effects, real
concurrent SPUs, `ea_readable`. Model records are read once; changing one under the job differed in 0 to 13 runs per fixture
(information only). Fixture parity proves no ownership or immutability. The live share of this shape is unmeasured.

## Milestone 4: first real track pass, offline (2026-12-02)

`src/gt5p_native_w6.cpp` now recognises a second pass shape of the same pass function: the **node-list depth
pass** (instance flags `0x0453`), a track model's nodes drawn with one matrix into a shadow-map surface. It is a
real captured track pass, not a variant of job 5. Accepted fixtures: `w6_fixtures_trk/w6_job_05`
and `_20` (model `46F75A00`: 74 list entries, 2 visible nodes, 17 draws, 23 submeshes read, 13 ordered events each).
**Still offline: not in the build, no switch, never run live.**

### What was in the way

The 42 fixtures by pass header flags (ph `+0xA0` high half), nothing recaptured:

| Flags | Fixtures | First unsupported thing after the model gate |
|---|---|---|
| `0x0453` node list, pass 3 | 15 | context: 3 with every dirty group set, 6 with a different matrix dirty word (`39A88`), 6 with only the first group; **2 of the first 3 are now accepted** (`res_02` differs in `39B18`) |
| `0x0411`/`0x0412`/`0x0413`, list bit set, other passes | 23 | not decoded; the passes traced (`trk_04`/`19`) add a secondary constant list and more code paths |
| `0x1051` instances, pass 1 | 1 | job 5, accepted since Milestone 2 |
| `0x0011` (`res_00`), `0x0050` (`w5_00`/`01`) | 3 | not studied |

All 36 fixtures of `46F75A00` were declined by the compound model gate for two reasons that do not matter here: non-zero
optional tables (`+0x78`/`+0x7C`) and material expressions. The depth pass reads neither. The 96.3% in Milestone 3 is the
share of declined jobs' body time, not expression time and not coverage this shape gains.

### The operation

Pass header `+0xA0` selects a 96-byte list record (list EA, stride, index size, count), then the camera override block.
For each list entry the body reads the index (4 B, tag 8), then the node (level of detail, box), tests the box against
the pass's one matrix product, sets the seen bit with a lock-line pair, runs the node's byte program (`05` select on
key 10000/10001/10002, `09`/`0A` jumps, `3C` draw, `00` end) and draws each submesh whose box is visible. Emission is
one state record, one program pair, one texture per submesh, the matrix, surface and viewport once, and 256-index
batches. No slab allocation and no fragment-constant list. Reads, order and tags are kept; list entries are re-read at
run time, where the body reads them, and a change reports `kErrorInputChanged`. Anything else declines before any effect.

### Evidence

`scripts/test/native_w6.py` (pass-entry r3, ordered effects with tags, live-outs, manager hand-off). Exact / declined:

- Both fixtures: 13 of 13 events identical, 13 planted oracle differences rejected.
- Pass header, one bit at a time 592 / 560; slab sizes 1,021 / 2; allocator 299 / 56; tags 256; relocation 32.
- Node list 1,970 / 1; written node programs 500 (16,402 submeshes drawn); level of detail 300; node flags 200;
  matrices 272 (128 not parity: need records not captured); alpha state 512; index counts 686 / 14; textures and formats
  199 / 1; surface and viewport 300; writers between commands 101 / 1; list entry changed 776 exact and 112 input changed;
  outputs over inputs 712 declined. Wrong 0 in every set.
- Byte mutation, one in three positions of `trk_05`: 30,453 / 1,957, wrong 0. 12 runs where the lifted reference failed:
  8 read records that were not captured, the others crash in the lifted init before the pass (checked).
- Planted native faults: 13 of 13 caught by the suite (`--planted`).
- Real runtime adapter (`native_w6_runtime.py`): 10 of 10 on both fixtures. `w6_replay.py`: 6/6, as before.

### Corrections to Milestone 3

Testing the shared code found three things Milestone 3's fixture could not show (job 5 culls nothing), and they are fixed:

- The "boxes are not tested" switch is header halfword `+0x5C` bit 0. It was read from `+0x11`, and the submesh box
  ignored it. 103 of 400 matrix sets were wrong in the old code once the test set those bits.
- A texture record whose byte 9 is 0 gets a default texture in the body. It is now declined for the pass texture and
  scene samplers (the old check was the halfword at `+8`).
- `0x0220` and `0x1D7C` come from context `384D0` and `384C8`, and the viewport from `38518`/`3851C`, not from fixed values
  and the surface size.

### Cost of the operation, offline

As Milestone 3's table (1,000 runs, alternating batches, adapter and planning inside): `trk_05`, median lifted 49.3
(release flags; three runs 49.3, 49.0, 51.4) against native 12.9 (12.9, 12.8, 13.6) us, ratio 0.26; with the PGO profile
45.4 (45.2, 45.3) against 13.0 (12.8, 13.2) us, ratio 0.29. `trk_20`: 44.8 and 13.1 us. The third run overlapped another
test. Job 5 in the same session: 217.9 and 40.1 us. Native makes 359 guest reads (19,941 bytes) against 402 for the
whole lifted job. One warm fixture: not an FPS figure, and no live coverage is claimed.

### Not established

1. The live contracts listed in Milestone 3 (mid-pass interrupts, list-stall state at job start, no recovery after
   effects, real concurrent SPUs, the readable-page bitmap) are unchanged. Nothing here may be hooked live.
2. Model records are read once. A record changed under the job gave a different result in 7 of 36 runs (reported as
   information). Nodes the body would have skipped for the `0x2000` bit are read anyway, and an unreadable one declines.
3. Live share of this shape is unmeasured. It needs `w6_cov` on a route, which needs review first.
4. The six `39A88 = 1FF31FB2` passes: done, see the second step above.

## Milestone 3: integration candidate, offline (2026-12-01)

Supersedes the M2 parity wording. Nothing here is in the build, has a switch or has run natively in the game.

Continuation qualification (2026-12-01): targeted mutation helpers used the fixture's
initial LS `0xC40`, which can be the previous job's pass pointer. They now use r3
observed at `0x5158`; the corrected job-5 suite passes. The old targeted counts do
not establish that the named active inputs were mutated. The broad byte sweep and
separate real-runtime adapter use different paths, so this finding does not by
itself invalidate them. The partial M4 expression/schema work is preserved but
paused for the [read-only W6 scheduling audit](w6-concurrency-audit.md). It adds no
new eligible track fixture, coverage result or cost measurement; the M3 timing
table is historical, not a timing of the changed compiler.

### Boundary

The native operation is the pass function at local store `0x5158`, not the whole body. It has one caller
(`0x42F8`) and returns to `0x42FC`. The lifted body still does its setup before it (manager tags, first slab,
context and model-header relocation) and its finish after it (last flush, tail return to the allocator,
barrier, 4-byte jump, tag release); the real manager keeps job start, interrupts, next-job prefetch and
completion.

- In: r3 pass header EA, r4 model header in local store, the MFC tag latch, and the local store the lifted
  setup left.
- Out, found by poisoning each local-store word at the return: `0x27378`-`88`, `0x273A0`-`B0`, `0x38000`-`0C`
  (command buffer), `0x39BC0`-`0x39C30` (stream record, tags, masks), `0x39C80`-`0x3A000` (IO-table cache),
  `0x3AE00`-`0x3BE00` (stream buffers), stack `0x3F8D0`-`0x3F9B0`; r1 and r80-r127; tag latch, atomic status,
  reservation, events. The live set was found on one fixture. The tests compare exactly these at `0x42FC`,
  then the manager's state at body end.

### Tags

Lock-line commands ignore the tag: the runtime's GETLLAR/PUTLLC path never reads it, and the value a trace
shows is whatever `MFC_TagID` was last written. Job 5's 7 is the latch on entry. Native now models that latch,
and every command's tag is compared. Transfer tags come from the manager's allocator (`wwsjob 0x2880`, highest
free bit of the mask at `0x1290`) through the words the lifted setup stored; none is a constant in the native
code except the body's own asset tag 8. 256 other allocator masks are exact.

### Ownership

| Class | Read by native | Reason |
|---|---|---|
| Allocator, jump and IO-table lines, node visibility | at the body's own point, by GETLLAR/PUTLLC with retry | shared, written by other SPUs |
| Instance blocks and instance matrices | at the body's own point | built per frame |
| Pass header, camera, override, first matrix | before the first effect | the body reads them before its first effect too |
| Model assets (nodes, submeshes, materials, programs, textures, states) | once, before the first effect | **assumption**: not written during the job. Writing one mid-job differs (5 of 39 cases tried) |

Eligibility is decided before any effect, with plain reads only: a decline takes and drops no reservation.
Outputs overlapping an input (1,674 cases) and too little allocator room decline. An instance block that
changes after effects began ends in a reported error, never a fallback; that error path has **no live recovery**.

Live observation (not proof): for the 48 eligible jobs of one Monza second, repeating every recognition read
after the lifted pass found one changed item per job, the allocator line the job itself updates.

### Offline evidence

`scripts/test/native_w6.py`, one ordered log of every PUT, lock-line get/put and barrier (address, size, tag,
bytes, success), shared evolving memory for both sides, scripted writers between commands, real
reservation-loss semantics. Counts below are exact / declined; nothing wrong in any set.

- Job 5: 118 events identical. 13 of 13 planted oracle differences rejected, the tag included.
- Slab sizes 1,021 / 2; allocator states 229 / 95; tag masks 256; relocations 32; chain lengths 45; matrix sets
  400; camera sets 300; visibility sets 200; writers between commands 705 (25 lost stores retried);
  instance chain changed mid-job 262 / 1.
- Byte mutation: 78,535 / 5,780, wrong 0.
- **Not parity:** runs where the reference did not finish (33 allocator states, 1 writer set), 88 input-changed
  errors and 13 terminal mutation runs (effect prefix compared), 12 mutations where either side crashed or hung.
- `w6_replay.py`: 10/10 matches and 8/8 tampered fixtures rejected, as before.

### Real runtime adapter

`src/gt5p_native_w6_adapter.cpp` (not in the build) issues real commands through `spu_wrch`.
`scripts/test/native_w6_runtime.py` links it with the real runtime (channels, coherency, drain, interpreter)
and the real lifted manager and body; the manager issues the next-job prefetch list, takes its stall
interrupt and finishes the job. 10 of 10 cases are identical in guest memory, PUT-hook order, peer reservation
and events, live local store, registers, control state and manager state. They cover a second SPU context holding
the allocator, jump, node, IO-table or an untouched line, and events before or at the pass entry. With an enabled
event pending, a stalled list, saved interrupt state or a non-zero EAH the adapter declines and the lifted pass
runs. The decrementer is fixed in this test: the lifted setup and the manager store its value, the pass never reads it.

Contracts **not ready** for a live hook:

1. An interrupt arriving during the native pass waits until its return (about 40 us offline) instead of being
   taken mid-pass. The next-job prefetch is then delayed by as much; not shown harmless.
2. The fixture has no list-stall or event state at the job's start; the test covers what the manager makes itself.
3. `kErrorInputChanged` and a sink failure after effects have no recovery.
4. Real concurrent SPUs: only scripted writers and a static peer were tried.
5. `gt5p_w6_ea_readable` in the game: the runtime's page bitmap marks only pages SPU DMA has touched.

### Cost of the operation, offline

Same process, same isolated memory, same runtime commands; batches of 10 alternating sides, 1,000 runs each,
timed from the pass's entry to its return (native planning, all guest reads, adapter and every MFC command inside;
fixture loading, memory restore, lifted setup and finish outside). Job 5, 45 instances.

| Build of the lifted side and runtime | Lifted median (min, p90) | Native median (min, p90) | Ratio |
|---|---|---|---|
| Release flags | 241.4 us (223.8, 388.2) | 40.1 us (34.7, 56.0) | 0.166 |
| + the PGO profile | 207.9 us (197.0, 270.0) | 38.8 us (34.4, 50.1) | 0.187 |
| + FMA, PGO | 205.4 us (195.3, 312.5) | 29.4 us (27.4, 42.4) | 0.143 |

Native guest reads: 189 (16,078 bytes); the lifted job makes 842. Adapter cost is inside the native figure and not
separated; heap allocations were not counted. One warm fixture, no other lanes running, and the host was not
idle (p90 shows it): not an FPS claim. In game the lifted pass of the same shape took about 331 us a job
(wall, mean of 48).

### Does the shape matter?

`scripts/diag/w6_cov.py` relinks `build/`'s objects with observation calls at body start, pass entry, pass
return and body end (`GT5P_W6_COV=<s>,<ms>`, off when unset; not part of the normal build). Recognition only;
no native effect. Monza, 998 ms, 0 rows dropped, no compiler running:

| Result | Jobs | Body wall | Share of workload 6 body time |
|---|---|---|---|
| `DECLINED_MODEL_TABLES` | 2,056 (82.7%) | 848.1 ms | 96.3% |
| **Eligible** | **48 (1.9%)** | **16.8 ms** | **1.9%** |
| Other body `01765480` (never calls the pass) | 383 (15.4%) | 15.9 ms | 1.8% |

The probe added 33.3 ms, taken out of those figures; its cache effects are not. Whole-run FPS was 51.1 with one
armed second in 30, against 49.2 for the same engine unarmed: run-to-run noise, not a perturbation figure. The two
recompiled units differ from the profile where they are patched. Spans are wall intervals inside the job
(QPC around the body), keyed by thread, not by the chain recorder's tokens.

The 48 eligible jobs all have 45 instances and 40 distinct pass addresses. **If the offline ratio held, substituting
them would remove about 13 ms per second (0.25 ms a frame) of W6 lane time.** That is not worth live risk on its own.

Every declined job calls the same pass function with the same MDL3 magic and the same first four pass-header words.
In the captured fixtures the decline is the schema's check of one fixed material-expression program: those models have
larger or different expression tables (header `+0x12C`, up to 0xAF) and, for some, non-zero tables at `+0x20`/`+0x24`
and `+0x78`/`+0x7C` (read as animation tables; that meaning is a hypothesis). Six of the nine declined fixtures are
230-node models with a count of 0xAF. Recognition stops at the first reason, so **what lies behind that gate is
unknown**.

Verdict: the method gives 5-7x on this whole operation with exact effects, but this schema alone is not a useful
integration candidate. The tables behind that one gate hold 96% of the time, so they come before any live hook.

---

## Milestone 2: offline native Variant-A operation (2026-12-01)

Coordinator review after `bb99b9c`: the semantic implementation is real and
the supplied tests reproduce its output bytes and effect ordering in isolated
memory. The native effect comparator recorded but did not compare atomic tags.
Adding that check plus a negative oracle case exposes an initial allocator
mismatch on job 5: reference tag 7, native tag 0. The stronger suite currently
fails, so the earlier unqualified strict-effect result below is superseded for
that field. Resolve actual tag semantics and resource initialization rather
than copying a fixture constant or silently dropping the comparison. The
reproduction logs are private under `scratch/pv/m106-coordinator-native-w6*`.

The native harness reads scene inputs from a separate initial memory copy;
the lifted reference reads its evolving effect memory. Mutations and relocation
tests are useful within that isolated model, not evidence of live read/write
ordering or ownership. Cases where both executions stop are unvalidated terminal
cases unless their error behavior and effect prefix are also compared.

Next scope: correct the effect/resource contract, measure complete-operation
cost offline, and establish the read/ownership and manager-handoff contracts
needed for integration. A bounded observation-only coverage probe may measure
structural eligibility; it must not execute native guest effects or be called
proof of safe live eligibility. Do not broaden pass support merely to increase
coverage before the current supported operation is understood. No live native
substitution or allocator batching is approved yet.

`src/gt5p_native_w6.{h,cpp}` compiles one complete W6 operation from guest descriptors. It calls no lifted
code, plays back no recorded PUTs and interprets no SPU instructions. It is **not** in the build, has no
switch and has never run in the game. Test: `scripts/test/native_w6.py <fixture dirs> [--fuzz N]`, which runs
the real lifted `b0173BF00` + `wwsjob` against isolated sparse memory (inputs only, never recorded outputs)
and compares every external effect in one ordered log: each PUT's address, size, tag and bytes (DMA padding
included), each lock-line result, the barrier and the final jump.

### Supported schema

An instanced static-mesh MDL3 pass: one override block, then a chain of 256-byte instance blocks (31 entries
each); every node program is a single submesh; one shader pass, vertex format, state record and VP/FP pair;
one texture per material; opaque state. Anything else declines before any effect. Of the ten fixtures one is
eligible (`w6_fixtures/w6_job_05`, 45 instances); the other five Variant-A and all four Variant-B decline.
The guard is deliberately narrow and includes the one pass-context matrix-binding set measured, so live
coverage is **unknown and probably small** until more pass shapes are added.

### What the job does (recovered, and reproduced)

- **Job input, not carried state.** The pass context (`0x38000`, 0x1C00 bytes) and the model header
  (`0x2C400`) are the job's own input DMA: list sizes match and the matrix-stack pointers are in EA form at
  every entry although the body relocates them. Their exit values are dead. `0x39640`, `0x39C00`, `0x39C24`
  and `0x39C9C` are previous-job leftovers the body recomputes; they must not be read.
- **Allocator line.** Two top-down arenas (the second preferred) and a free list that is a **count plus a
  stack** of six `{ea,size}` pairs, not a bitmask. The tail above 31 bytes is pushed at the end, or dropped
  (read only, no PUTLLC) when the list is full.
- **Command stream.** Two 2048-byte buffers used in turn; a reserve that does not fit flushes the 16-byte
  aligned part and carries the rest, or chains a new 16 KiB slab with a jump. Reservations cover whole command
  groups (vertex program header 28+24n, surface 120, viewport 60, fragment program 60, texture 52, draw 36).
- **EA to IO.** Through the guest table (one halfword per MiB), one read-only lock-line get per line per job.
- **Math.** Modelview from the instance, projection and view from the pass context, two 4x4 inverses per
  instance (reciprocal estimate plus one Newton step). Clip-code culling of node and submesh boxes.
- **Visibility.** A lock-line OR into the node flag word; a node another SPU has marked 0x2000 is skipped.
- **Fragment constants.** Generation-gated upload; one is a small material expression program.

### Evidence

Job 5: 68 ordered effects identical (16 PUTs, 51 lock lines, barrier). The same comparison over changed
inputs: 1,021 first-slab sizes; 382 allocator states (55 more make the lifted body halt or leave the captured
translation table, where native also stops); 32 relocations; 45 chain lengths; 400 random matrix/view/projection
sets (11,158 drawn, 6,842 culled); 300 camera/override sets; 200 visibility-bit sets. Byte mutation, every
byte the job reads from memory plus its entry local store (job constants excluded), three edits each: 80,106 exact, 5,900 declined without effects, **0 wrong** (22 more put the allocator outside the captured table and both stop).
The mutation run found and closed dozens of holes (wrong table strides, ignored registers, unguarded state)
that the single matching fixture had hidden.

The first draft's own "logical RSX word" comparison followed a jump-like data word and compared 43 words; it
is removed. The replay oracle (`w6_replay.py`) now checks LSA, tag, exact IRQ-prefetch identities and the
`0x3298` hand-off, and rejects 8 of 8 tampered fixtures; 10 of 10 fixtures match.

### Limits before any live use

- One captured pass shape from one scene. Mutations change one byte at a time around it; they do not prove
  the guard complete for other content.
- All reads happen before the first effect. The body reads each instance as it goes, so a writer running
  concurrently with the job could be seen differently. Ownership of these records is not established.
- The DMA tags (29, 26) are what the manager handed out in all fixtures; a live version must obtain them.
- The manager side (slot, dependency decrement, queue, next-job prefetch, IRQ) is untouched and untested.
- Exit local store and registers are not reproduced. The pass context is dead at exit (above); the manager
  hand-off cells the replay oracle checks are not written by this code.
- Lock-line retries and contention are not modelled. NaN payloads follow the portable lifted arithmetic.
- **No timing was measured.** Nothing here shows a speed-up.

## 1. Upstream Causal Chain for Awaited W4 Publications (`m97-frec-race.csv`)

### 1.1 Guard & Observer Qualification
- Audited `scratch/runtime/runtime/spu/spu_channels.c` (lines 3403–3676):
  - `g_ps3_geotrace` (`GT5P_GEOTRACE`) bails both `0x23340` (`gt5p_scene_23340`) and `0x1105C` (`gt5p_scene_gather_1105c`).
  - `g_ps3_frec` (`GT5P_FRAMEREC`) keeps GETs (~97.5% of `0x23340`) and all `0x1105C` gathers native, while intentionally bailing `0x23340` PUTs (~2.5%, `216,876` bails in the 4 s armed window; `41.94M` native GET hits, `154,700` native gather hits / `0` bails) so covering-PUT attribution (`'w'`/`'x'`) is recorded.
  - Because `w6` (`b0173BF00`) PUTs fall back to lifted code during the armed window, armed `w6` wall duration is perturbed by an unquantified amount; phase-matched unarmed `w6` duration is not established here.
  - Per-run lane durations in `framerec.py` are QPC **wall** intervals, not measured thread CPU time.

### 1.2 Reported Decomposition of Covered W4 Walker Stalls (`195` Monza Cycles)

Coordinator qualification: the decomposition below is a reported analysis of this capture. Save its calculation in the analyzer with matched, ambiguous and unmatched counts before treating the numbers as independently reproducible. Workload release events do not supply per-item dependency identity. The observed in-flight wait is not a hard speedup ceiling: changing execution can change overlap and upstream contention.

In `m97-frec-race.csv` (`GT5P_FRAMEREC=132,4`, `235,652` events, `0` dropped, `195` walker cycles: `98` late `>20 ms`, `97` normal `<=20 ms`), `framerec.py` logs exact sequence-linked edges:
- Walker park `'k'` (`park_num`, `park_kind`: `2,667 / 2,667` = `100%` `kind=2` park-jump) -> covering PUT `'w'`/`'x'` (`park_num`, `ea`, `size`, `img`, `pc`, `ls_addr`) -> enclosing W4 lane run `'l'` (`wid=4`, `pass_num`) -> W4 dispatch `'D'` (`wid=4`, `pass_num`) -> preceding ready-count release `'r'` (SPU write on the releasing thread's enclosing workload/pass) or `'K'` (PPU store on `gFKsE`).

Decomposing every covered W4 `IO >= 16 MB` stall episode by where the walker wait actually falls relative to W4's release (`t_rel`), lane start (`t_l`), covering PUT (`t_w`), and walker resume (`t_end`):

| Cycle Bucket (`N`) | Total W4-Covered Wait | **Pre-Release (`t_park -> t_rel`)** | Dispatch (`t_rel -> t_l`) | **In-Flight W4 Exec (`max(t_park,t_l) -> t_w`)** | Wake (`t_w -> t_end`) |
|---|---:|---:|---:|---:|---:|
| **All (`195`)** | `4.60 ms/c` | **`3.61 ms/c`** (`78.5%`, `167` eps) | `0.02 ms/c` | **`0.72 ms/c`** (`15.7%`, `2,459` eps) | `0.24 ms/c` |
| **Late `>20 ms` (`98`)** | `6.61 ms/c` | **`5.54 ms/c`** (`83.8%`, `95` eps) | `0.03 ms/c` | **`0.78 ms/c`** (`11.8%`, `1,206` eps) | `0.26 ms/c` |
| **Normal `<=20 ms` (`97`)** | `2.56 ms/c` | **`1.66 ms/c`** (`64.8%`, `72` eps) | `0.02 ms/c` | **`0.67 ms/c`** (`26.2%`, `1,253` eps) | `0.21 ms/c` |
| **Late − Normal delta** | `+4.05 ms/c` | **`+3.88 ms/c` (`95.8%`)** | `+0.01 ms/c` | **`+0.11 ms/c` (`2.7%`)** | `+0.05 ms/c` |

**Key causal finding:**
1. **`78.5%` (`3.61 ms/cycle`) of W4-associated walker waiting — and `95.8%` (`+3.88 / +4.05 ms`) of the late-frame spike — occurs BEFORE W4 is even released.**
2. Actual in-flight waiting while W4 is executing is only **`0.72 ms/cycle`** (`0.78` late vs `0.67` normal), spread across `2,459` brief mid-pass waits (median `0.04 ms`).
3. **Exact upstream release sources for the `179` covered W4 passes:**
   - **`SPU w5` (`spurs-lane`)**: **`169 / 179`** (`94.4%`) via `r(0->4)`
   - **`SPU w6` (`spu-async`/`spurs-lane`)**: **`9 / 179`** (`5.0%`) via `r(0->4)`
   - **`PPU (gFKsE)`**: **`1 / 179`** (`0.6%`) via `K(val=4)`
4. **Who releases `w5`?** Across the 4 s capture, `w5` receives `13,227` `r(0->4)` releases: **`12,477` (`94.3%`) from `SPU w6`** (`12,463` on `spu-async`, `14` on `spurs-lane`), `583` self-re-arms from `w5`, and `167` from `gFKsE` (plus `199` `K(val=4)` from `gFKsE`). Meanwhile `gFKsE` issues `12,670` `K` stores to `w6` (and `w1` issues `679` `r(0->8)` releases to `w6`).

### 1.3 Representative Normal and Late Cycles (Exact Sequence-Linked Traces)

| Cycle | Total / SPU Wait | Awaited W4 Publication (`park_num`, `pass`, `ea`, `sz`) | Exact Causal Chain (relative to cycle start `u`) |
|---|---|---|---|
| **Normal #145** | `16.86 ms` / `3.66 ms` | `park=2352` (`kind=2`), `w4 pass=7208 lane=3`, `ea=0x41247800`, `sz=112 B`, `ls=0x33500`, `pc=0x04170` | `park @ u+4.28 ms` -> `[2.61 ms pre-release: gFKsE 39 K->w6, w6 15 r->w5]` -> `w6 pass=13238 r->w5 @ u+6.83 ms` -> `D5(34632) @ u+6.84 ms` -> `w5 r(0->4)->w4 @ u+6.89 ms` -> `D4(7208) @ u+6.90 ms` -> `l4 @ u+6.91 ms` -> **`w4 PUT @ u+7.11 ms` (`0.20 ms` exec)** -> `I @ u+7.18 ms`. Subsequent mid-pass `park=2367/2368`: `0.087 / 0.079 ms`. |
| **Normal #176** | `17.05 ms` / `3.84 ms` | `park=2794` (`kind=2`), `w4 pass=7270 lane=1`, `ea=0x41B0D780`, `sz=112 B`, `ls=0x33500`, `pc=0x04170` | `park @ u+3.65 ms` -> `[1.83 ms pre-release: gFKsE 27 K->w6, w6 12 r->w5]` -> `w6 pass=13588 r->w5 @ u+5.41 ms` -> `D5(36306) @ u+5.42 ms` -> `w5 r(0->4)->w4 @ u+5.48 ms` -> `D4(7270) @ u+5.48 ms` -> `l4 @ u+5.49 ms` -> **`w4 PUT @ u+5.73 ms` (`0.24 ms` exec)** -> `I @ u+5.76 ms`. |
| **Late #61** | `29.24 ms` / `15.29 ms` | `park=998` (`kind=2`), `w4 pass=7042 lane=1`, `ea=0x41231700`, `sz=112 B`, `ls=0x33580`, `pc=0x04170` | `park @ u+4.07 ms` -> **`[13.52 ms pre-release: gFKsE 64 K->w6, 54 K->w1, 22 K->w0; w6 37 r->w5]`** -> `w6 pass=12822 r->w5 @ u+17.50 ms` -> `D5(29903) @ u+17.52 ms` -> `w5 r(0->4)->w4 @ u+17.59 ms` -> `D4(7042) @ u+17.61 ms` -> `l4 @ u+17.62 ms` -> **`w4 PUT @ u+17.80 ms` (`0.18 ms` exec)** -> `I @ u+17.81 ms`. |
| **Late #19** | `37.81 ms` / `13.59 ms` | `park=331` (`kind=2`), `w4 pass=6958 lane=0`, `ea=0x41233C00`, `sz=112 B`, `ls=0x33500`, `pc=0x04170` | `park @ u+10.29 ms` -> **`[13.15 ms pre-release: gFKsE 64 K->w6, 55 K->w1, 68 K->w0; w6 37 r->w5]`** -> `w6 pass=12590 r->w5 @ u+23.31 ms` -> `D5(27587) @ u+23.31 ms` -> `w5 r(0->4)->w4 @ u+23.44 ms` -> `D4(6958) @ u+23.45 ms` -> `l4 @ u+23.46 ms` -> **`w4 PUT @ u+23.73 ms` (`0.27 ms` exec)** -> `I @ u+23.74 ms`. |
| **Late #75** | `29.59 ms` / `12.59 ms` | `park=1247` (`kind=2`), `w4 pass=7069 lane=0`, `ea=0x4122FE00`, `sz=112 B`, `ls=0x33580`, `pc=0x04170` | `park @ u+7.32 ms` -> **`[11.47 ms pre-release: gFKsE 47 K->w6, 38 K->w1, 16 K->w0; w6 35 r->w5]`** -> `w6 pass=12892 r->w5 @ u+18.68 ms` -> `D5(30695) @ u+18.70 ms` -> `w5 r(0->4)->w4 @ u+18.79 ms` -> `D4(7069) @ u+18.80 ms` -> `l4 @ u+18.81 ms` -> **`w4 PUT @ u+19.05 ms` (`0.24 ms` exec)** -> `I @ u+19.06 ms`. |

### 1.4 Explicitly Unknown Upstream Edges
- `m97-frec-race.csv` establishes the workload-level release chain **`gFKsE / w1 -> w6 (spu-async) -> w5 (spurs-lane) -> w4 (spurs-lane) -> walker`**, and proves the releasing `w5` pass itself takes only `0.05–0.13 ms` while `w4`'s first publication takes `0.18–0.27 ms`.
- **Unknown:** Because `w6` runs as a long-lived `spu-async` pass (spanning multiple frames) and `m97-frec-race.csv` lacks per-item job IDs inside `gFKsE -> w6 -> w5`, the exact split of the `11.5–13.5 ms` late pre-release gap between `gFKsE` PPU scene-build submission, `w1` completion, `w6` scene processing (including armed `w6` PUT-bail overhead), and `w5` batching is **not established**. Neither `w6` nor `gFKsE` can be excluded.

---

## 2. Concrete Source/Disassembly Contract: One Bounded Publication Invocation (`b0196FF40` `func_0001036C`)

Instead of rewriting W4's geometry arithmetic, the cleanest, smallest, completely concrete publication boundary in `b0196FF40` (`generated/spu_lifted/b0196FF40/spu_recomp.c`) is **`func_0001036C` (`0x1036C`..`0x107D0`)**, reached through a single tail-call stub `func_00007608` (`L4044`) and calling the single DMA PUT helper `func_000040A0` (`0x40A0`..`0x41A0`, containing `pc 0x04128` 16 KB loop and `pc 0x04170` tail PUT).

### 2.1 Concrete Struct & Descriptor Layout (01.04 `b0196FF40`)
Entry register: `r3` = `w4_ctx_ls` (saved in `r82`); `job_desc_ls = *(u32*)(w4_ctx_ls + 0x1D0)` (saved in `r80`).

| Struct / Offset | Size | Meaning (Verified from `spu_recomp.c`) |
|---|---:|---|
| `job_desc_ls + 0x10` | `4 B` | `ring_alloc_ea`: EA of shared 128-byte atomic ring-allocator line in guest RAM (`0x41E8` `GETLLAR`/`PUTLLC`, also base for `0x10454` 16 B write). |
| `job_desc_ls + 0x14` | `4 B` | `io_base_ea`: RSX IO window base EA (`0x4380` computes `rsx_offset = dst_ea - io_base_ea`). |
| `job_desc_ls + 0x18` | `4 B` | `poll_ea`: optional pre-publish poll EA (`0x103BC` -> `0x1025C`). If non-zero, spins DMA-GETting 16 B into `w4_ctx + 0x480` while `word[2] == -1`; if `word[2] == 0`, sets abort flag `w4_ctx + 0x420 = -1`. |
| `job_desc_ls + 0x20` | `4 B` | **`cmd_slot_ea`**: exact pre-reserved guest RAM EA in `IO >= 16 MB` (`0x40A4E8AC..0x41B912F0`) holding the RSX park-jump (`0x20000000 \| self_io`). |
| `job_desc_ls + 0x24` | `4 B` | **`cmd_slot_size`**: exact reserved byte size of the RSX command block (`64..176 B`, 16 B aligned; observed: `160` x1015, `112` x995, `176` x193, `128` x165, `144` x133, `96` x123, `80` x22, `64` x16). |
| `job_desc_ls + 0x28` | `4 B` | `aux_sem_ea` (in `0x103FC`) / ring-allocator mode flag (in `0x4460`): if `0`, uses atomic `GETLLAR`/`PUTLLC` allocator (`0x41E8`); if non-zero, uses per-lane ring (`w4_ctx + 0x80..0x8C`) + emits optional 16 B semaphore release (`0x10454`/`0x104B4`) + `0x1710` vertex-cache invalidate. |
| `w4_ctx + 0x80..0x8C` | `16 B` | Per-lane ring base (`+0x80`), limit (`+0x84`), cursor (`+0x88`), RSX `GET` label EA (`+0x8C`, polled at `0x4550`). |
| `w4_ctx + 0x90`, `+0xC0/+0xC4` | `4 B` | Active MFC DMA tag IDs (`poll` tag at `+0x90` word 2; output tag byte at `w4_ctx + (slot & ~3) + 0xC4`). |
| `w4_ctx + 0xD0`, `+0xE0` | `4 B` ea | **`ls_cur`** (`+0xD0`) and **`ls_start`** (`+0xE0`): staged geometry output span `[ls_start .. ls_cur)` in Local Store (vertices + indices written before `0x1036C`). |
| `w4_ctx + 0x100`, `+0x340` | `16 B` | Default sequential index-buffer generator state (`0x102E4` fills u16 `0,1,2,...` if `+0x340 == 0`). |
| `w4_ctx + 0x110` | `16 B` | Index buffer descriptor: word 1/2 = index start/end (`index_count = end - start`), word 3 = `idx_rsx_offset` (bit 31 = MAIN/VRAM location, bits `0..30` = offset). |
| `w4_ctx + 0x1A0`, `+0x1B0` | `16 B` | Optional FP patch flag (`+0x1A0 != 0` -> `0x107A0` calls `0x7410`/`0x8F40` to stage shader bytes, then emits `0x000408E4` = `+0x1B0`). |
| `w4_ctx + 0x2D0`, `+0x300/+0x310` | `16 B` ea | Vertex-attribute table LS ptr (`+0x2D0`) and active attribute bitmasks/base offsets (`+0x300`, `+0x310`) driving `0x1680 + 4*attr` emission (`0x105E8..0x1062C`). |
| `w4_ctx + 0x410` | `4 B` | Indexed-draw present flag (`!= 0` emits `0x181C`, `0x1820`, `0x1808(5)`, `0x1824` batches, `0x1808(0)`). |
| `w4_ctx + 0x420` | `4 B` | **Abort/overflow flag** (`!= 0` jumps to `0x1078C` -> `0x10080`, which PUTs a 4-byte `0x00000000` `NOP` at `cmd_slot_ea` to unpark the walker with no draw). |
| `w4_ctx + 0x430`, `+0x440` | `64 B` | Up to 16 LS fixup pointers (`+0x440[0..15]`) patched with `geom_ea - io_base_ea` during `0x4330` (`0x43A8..0x43F0`), then cleared (`+0x430 = 0`). |

### 2.2 Exact Input Reads, Emitted Byte Ranges, Side Effects & Ordering
1. **Input / snapshot conditions:**
   - Local Store geometry span `[ls_start .. ls_cur)` is already complete before `0x1036C` entry (no further vertex/index arithmetic occurs inside `0x1036C`, except optional sequential u16 index fill `0x102E4` and optional FP patch `0x107A0`).
   - External guest-RAM reads inside `0x1036C`: (a) optional 16 B poll at `poll_ea` (`0x1025C`); (b) atomic `GETLLAR`/`PUTLLC` on `ring_alloc_ea` (`0x41E8`) OR 4 B `GET` of RSX `GET` label at `w4_ctx+0x8C` (`0x4550`).
2. **Emitted byte ranges & side effects (exact order):**
   - **Write 1 — Geometry payload (`0x103FC` calls `0x4330`, then `0x40A0 -> 0x4128/0x4170`):** allocates `geom_sz = ls_cur - ls_start` bytes at `geom_ea` in `IO >= 16 MB`, patches up to 16 LS fixup words (`w4_ctx+0x440`) with `geom_ea - io_base_ea`, and issues `MFC_PUT` (`16 KB` chunks at `0x4128` + tail at `0x4170`) to `[geom_ea .. geom_ea + geom_sz)`. `0x1040C` is the continuation after the `0x4330` call, not the geometry issue entry. Capture final bytes and actual destination at the real transfer boundary, after allocation/fixups. Format: big-endian PS3 vertex attributes + big-endian `u16` indices (matching GPU-fetch).
   - **Write 2 — Optional semaphore/ring metadata (`0x10454`, `0x104B4`, only when `aux_sem_ea != 0`):** 16 B `MFC_PUT` to `ring_alloc_ea + (idx << 4)` + 16 B `MFC_PUT` of `(0x00041D6C, off, 0x00041D74, val)` (`NV4097_SET_SEMAPHORE_OFFSET` + `BACK_END_WRITE_SEMAPHORE_RELEASE`) to `aux_sem_ea`.
   - **Barrier (`0x104D4`):** `MFC_Cmd = 0xC0` (`MFC_BARRIER_CMD`) on active tag — orders Write 1 and Write 2 globally visible before Write 3.
   - **Write 3 — Command-block publication (`0x10754 -> 0x40A0 -> 0x4170`, THE WAKE POINT):** `MFC_PUT` of exact `cmd_slot_size` (`64..176 B`) to `cmd_slot_ea`, overwriting the park-jump (`0x20000000 | self_io`) with big-endian RSX methods:
     1. Optional `0x00041710, 0x00000000` (`NV4097_INVALIDATE_VERTEX_CACHE_FILE`, when `aux_sem_ea != 0`)
     2. Optional `0x000408E4, *(u32*)(w4_ctx+0x1B0)` (`M_FP_ACTIVE_PROGRAM`, when `w4_ctx+0x1A0 != 0`)
     3. `N` pairs `(0x00041680 + 4*attr, vtx_rsx_off)` (`VTXBUF_OFFSET[attr]`)
     4. When `w4_ctx+0x410 != 0`: `0x0004181C` (`IDXBUF_OFFSET`), `0x00041820` (`IDXBUF_FORMAT`, `0x10 | loc`), `0x00041808, 5` (`VERTEX_BEGIN_END(TRIANGLES)`), one or more `0x1824` (`VB_INDEX_BATCH`, emitted via `0x1011C` -> `0x72A8` respecting 128 B alignment), `0x00041808, 0` (`VERTEX_BEGIN_END(END)`)
     5. `0x00000000` (`NOP`) pad to exact `cmd_slot_size`.
   - **Abort path (`0x1078C -> 0x10080 -> 0x100D8`):** when `w4_ctx+0x420 != 0`, emits a 4-byte `0x00000000` (`NOP`) `MFC_PUT` at `cmd_slot_ea` and returns cleanly.

### 2.3 Link to Actual RSX Walker Consumption
- **Park & Wake (`scratch/runtime/libs/video/cellGcmSys.c:2238–2280`):** walker parks on `0x20000000 | self_io` at `cmd_slot_ea`; Write 3 (or Abort `NOP`) overwrites that word and wakes the walker (`s_walk_park_ea`).
- **State & Draw Dispatch (`cellGcmSys.c:2522–2544`, `rsx_commands.c`, `rsx_dispatch.c`):**
  - `0x1710` -> vertex cache invalidate; `0x08E4` -> `M_FP_ACTIVE_PROGRAM`; `0x1680+4*attr` -> `VTXBUF_OFFSET[attr]` (bit 31 = loc, bits `0..30` = offset); `0x181C`/`0x1820` -> `IDXBUF_OFFSET`/`FORMAT`; `0x1808(5)` -> begin triangles.
  - `0x1824` -> `rsx_process_draw_index_run` (`cellGcmSys.c:2533`) -> `upload_tris_vp_indexed` (`rsx_d3d12_backend.c:23926`) reads the BE `u16` indices from `[geom_ea + idx_rel ..)` and calls `vraw_put` (`:22850`) / `vgpu_finish_impl` (`:22861`) to read the BE vertex attribute ranges from `[geom_ea + attr_rel ..)` into `s_vraw_mirror` + `s_vraw_mapped` (using `RSX_IX_FAST` + `RSX_VCB_WB` on desktop).
  - `0x1808(0)` -> end; remaining words are `NOP`s up to `cmd_slot_ea + cmd_slot_size`.
- **Unknown CPU/SPU readers/aliases (MUST remain explicit):**
  - It is **not yet proven** whether any PPU thread, other SPU workload, or a second RSX pass (e.g., shadow map / reflection / motion-vector pass) re-reads `[geom_ea .. geom_ea + geom_sz)` or `[cmd_slot_ea .. cmd_slot_ea + cmd_slot_size)` after Write 3, or whether any guest writer mutates those bytes before the walker consumes them.
  - Therefore, **all guest writes (Writes 1, 2, 3, and Abort) MUST remain intact**. A byte-comparison diagnostic cannot prove absence of intervening writes or discover every non-renderer reader.

### 2.4 Safe Entry/Exit & Fallback Rule
- **Hook candidates:** `0x1036C` establishes invocation identity; actual `0x40A0` DMA issue/completion boundaries capture final bytes and addresses; `0x10754` identifies command preparation. `0x1040C` is a return continuation, not a generated function entry. Hook placement still needs implementation verification.
- **Fallback before side effects:** Any unrecognized variant (e.g., `w4_ctx+0x1A0 != 0` FP patch, `aux_sem_ea != 0` semaphore emit, `w4_ctx+0x420 != 0` abort, `geom_sz == 0`, or non-`0x1824` draw) falls through to unmodified lifted execution with zero partial side effects.

---

## 3. Approved Bounded Diagnostic: Publication Snapshots

Coordinator review (2026-12-01): implement a diagnostic-only observer, `GT5P_W4_PUB_SHADOW` default OFF, initially on 01.04. It adds work and establishes evidence for a later consumer design; no optimized consumer or performance claim is approved here.

### 3.1 Invocation, Publication and Consumption Identity
- Assign a monotonic host invocation ID at the recognized publication invocation, tied to SPU context, resident image, pass and descriptor. A reused descriptor/EA is not a generation ID. Explicitly handle aborts, nested/re-entered paths and unsupported variants.
- At actual geometry transfers, capture the final post-fixup bytes, destination and transfer extent; link all split PUTs to that invocation. Link its command-block publication to those exact geometry generations. Preserve all original DMA, barrier, coherence, notification and IRQ behavior.
- Prepare the immutable snapshot before the corresponding guest copy and record completion at the actual publication boundary. If the walker outruns observer metadata, count an observation gap; never delay the walker to manufacture coverage.
- Track the command publication as the walker consumes it, then verify each supported index/vertex span against that invocation's geometry. Newest covering EA alone is insufficient. Count overlapping generations, incomplete ranges and ambiguous associations separately. Follow existing IO/EA translation and checked page access; do not add unchecked `vm_base + ea` reads.
- Compare the bytes actually read/copied by the consumer where practical, using WB CPU data. Do not read WC upload buffers. Report cache-hit or other paths without a valid comparison point as unobserved.

### 3.2 Bounded CPU Lifetime
- Use a preallocated, bounded append-only capture arena for the short armed window (initial hard cap at most 128 MiB, with a measured/estimated volume budget). Do not recycle snapshots during the window. Disarm and quiesce CPU readers/writers before reporting/freeing.
- This first diagnostic never binds its storage to the GPU. GPU fence values do not establish CPU reader lifetime and are unnecessary here. A future GPU-consumed buffer requires a separate fence-retirement design.
- Full arena, unsupported path, aborted publication, metadata race, incomplete extent and ambiguous generation all have explicit counters. Stop capturing or decline observation safely when full. Never silently overwrite live records or block guest progress for arena space.
- Keep synchronization simple and bounded; no lock held over dispatcher/guest callbacks. No payload dumps by default, hot-path allocation, or whole-run guest-memory archive.

### 3.3 Honest Oracle and Decision Gate
- Report supported bytes/draws observed, compared bytes, equality/mismatch counts, incomplete/ambiguous/unmatched reads, dropped records, repeated reads and memory/observer cost.
- Equality establishes sampled byte agreement only. It does not prove sole writership, absence of intervening writes (including change-and-restore), global immutability, or absence of non-renderer readers. A mismatch needs validated generation/address pairing before attributing it to mutation.
- Repeated reads can be split packets or several attributes of one draw; they do not alone establish a separate render pass. Unmatched reads do not automatically identify non-W4 work.
- Begin with focused synthetic lifecycle/range tests and one short Monza window plus an HSR functional control. Report whether ownership matching is useful and what remains unobserved. Stop for coordinator review before a broader route campaign, consumer bypass, 02.11 hook mapping, guest-write removal or native command replacement.

---

### 3.4 Native draw record checked at consumption (`GT5P_W4_DRAWREC`, 2026-12-12)

A structured record per `func_0001036C` publication is built from the exact command bytes at the
command-block PUT, with per-batch index range and hash from the invocation's own geometry PUTs. It
is compared field by field with the renderer's decode when the walker consumes the block, matched
by guest EA because the walker reads blocks through another IO alias. Monza, 2 s: 44,772 of 189,338
indexed draws matched a W4 record, with 0 mismatches in attributes, index buffer, batch runs,
min/max, index bytes or vertex extents. Each drawing record was consumed exactly once. The verified
draws cost the backend 1.65 ms per frame, 0.76 ms of it index/vertex upload (armed run). That is
the bound on what a direct consumer could touch, not a saving. No bypass. Unchanged limits:
exclusive ownership between publication and consumption is not proven, and another producer
overwrites old W4 ring ranges (42,894 draws). See progress-gt5.md, 2026-12-12.

## 4. Comparison: Publication-Boundary Route vs Full W4 Native Batch Rewrite

| Dimension | Option A: `func_0001036C` Publication-Boundary Shadow -> Gated Consumer | Option B: Full W4 (`b0196FF40`) Native Car-Geometry Batch Rewrite |
|---|---|---|
| **Smallest safe first step** | Bounded observer at actual transfer boundaries, with invocation identity and CPU lifetime verified; zero guest-math rewrite. Implementation size is not established. | Broad arithmetic and variant validation across unpacking, skinning, packing and culling; remaining work is not established by the old bucket percentages. |
| **Snapshot & ownership proof** | Measures byte agreement for supported, generation-matched reads and reports coverage gaps; does not prove global immutability or identify every reader. | Does not by itself prove absence of guest readers or post-publish mutations unless paired with the same publication-boundary oracle. |
| **IRQ / SPURS / variant risk** | **Minimal:** leaves all SPU IRQ/manager/stall-and-notify semantics and every unsupported car-mesh variant untouched in lifted code. | **High:** must preserve exact SPU IRQ delivery, DMA tag barriers, `poll_ea` aborts, FP patch (`0x107A0`), and all mesh/skinning variants. |
| **Incremental work removed** | **Stage 1 (shadow):** adds diagnostic overhead (proof only). **Stage 2 (gated consumer):** targets only the verified W4 fraction of walker `vraw_put`/`vraw_cmp`/index decode (fraction to be measured by Stage 1). | Targets lifted SPU compute inside `b0196FF40` (already partially native via `0xA3C0`/`0xAD30`/`0xB210`/`0xC440`/`0xF970`). |
| **Frame-chain / late-tail ceiling (Monza)** | Targets walker work after publication, not upstream submission/release work. Actual benefit and overlap changes need a later consumer experiment; current wait intervals are not speedup ceilings. | Current trace places most associated delay before release, weakening this target. The observed `0.72 ms/c` in-flight wait is not a hard counterfactual bound on changed execution/overlap. |
| **Total-CPU effect** | Stage 1 adds bounded diagnostic work (OFF by default). Stage 2 removes redundant walker copies/compares only if Stage 1 shows a meaningful W4 byte share. | Potentially reduces SPU lane CPU (unmeasured as thread CPU; wall-interval sums do not establish CPU savings), with high maintenance/parity cost. |

### Recommendation
1. **Do NOT pursue a broad W4 arithmetic rewrite.** The causal trace proves **`78.5%` (`3.61 ms/c`)** of W4-associated walker waiting — and **`95.8%` (`+3.88 ms/c`)** of the Monza late-frame spike — occurs **before W4 is even released**, while W4 in-flight execution wait is only **`0.72 ms/c`**.
2. **Approved next bounded step:** Implement the diagnostic in Section 3, initially 01.04 only, to:
   - Measure byte agreement and ambiguity for generation-matched W4 geometry/command reads,
   - Measure supported W4 vertex/index byte coverage and repeated reads, separating packet/attribute reuse from independently identified passes, before any consumer bypass is designed.
3. **Parallel frame-chain priority (separate decision):** Because `3.61 ms/c` (`5.54 ms/c` late) of Monza's walker wait is **pre-release (`gFKsE / w1 -> w6 -> w5 -> w4`)**, any future effort aimed at **Monza FPS / late-frame tail** rather than walker CPU efficiency should first isolate whether `gFKsE` build CPU, `w1`, or `w6` (`b0173BF00`) gates the late `w5 -> w4` release.
