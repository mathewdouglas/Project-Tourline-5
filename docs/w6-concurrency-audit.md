# W6 concurrency audit, 2026-12-01

Follow-up: the bounded diagnostic milestone is recorded in
[W6 scheduling re-entry](w6-scheduling-reentry.md). It recovers actual priorities
and distinguishes empty/barrier exits, multi-lane work and host pruning. The
read-only evidence and missing measurements below describe the earlier checkpoint.

Read-only audit of existing 01.04 source, logs and captures, after the coordinator
paused native model-family expansion. No new game run, recorder, runtime edit,
whole-game build, PGO training or concurrency override. Native execution stays off.

## Finding and next action

W6 is **not registered with a one-SPU maximum**. The saved startup registers
`Wws_Job/MdlSetJobArray`, queue `0x019E1700`, as workload 6 with min/max contention
1/4 on the five-SPU PDI instance. Four host lane threads exist. The race capture
has ready count 8, yet almost all recorded dispatches send one lane. The source
contains a host idle-pruning/re-entry limit consistent with this observation.
This is a scheduling lead, not proof that the guest workload is intended to run
in parallel, that pruning causes the measured body cost, or that overriding it
would be correct.

The next useful observation is a bounded, W6-only account of **why a lane leaves
empty and whether it can re-enter when work arrives**. At the same generation,
retain live guest max contention, priority bytes, ready count, host lane selection
and prune state, and the manager's queue/row/claim outcome. Observe before changing
scheduling. Do not use global `SPURS_FORCE_SPUS`.

## Evidence already available

Private inputs: `scratch/pv/m108-w6cap.out`, `m108-w6cap.err`,
`m105-w6w5.csv` and the 42 fixtures in `w6_fixtures*`.
`scripts/diag/w6_dispatch_audit.py scratch/pv/m105-w6w5.csv` reproduces
`scratch/pv/m109-w6-dispatch-audit.json`.

- Startup: `m108-w6cap.out` lines 31-33 and 206-209 give PDI's five SPUs and W6's
  min/max 1/4. `m108-w6cap.err` lines 3373-3380 give ready 8 and host lanes 0-3.
  These are startup values; they do not establish every later live max-contention
  byte or the priority table in the race.
- Saved 400.478 ms chain window: 835 W6 body starts, all on host thread 70804;
  109 dispatch records, 108 with sent/ready = 1/8 and one with 4/8;
  1,127 ready stores with value 8. Lane 0 has 109 entry/exit pairs; lanes 1-3
  have one each. The event schema records **lanes sent**, not guest max contention.
- The four-lane dispatch is sequence 13440, divisible by 64. Relative to its
  dispatch, lane 0 leaves at 15.4 us, lane 1 at 26.6, lane 2 at 35.0 and lane 3
  at 27.9; no body starts inside any of those intervals. The next body starts
  879.1 us after dispatch. These are wall intervals in an instrumented window.
  They fit an empty dispatch before later work, not a demonstration of four
  lanes attempting the same ready job.
- All 42 saved fixture contexts contain virtual SPU number 0 at LS `0x1C8`.
  Fixture capture selects one active context, so this alone is not coverage of
  other lanes; the separate chain window is the stronger body-thread observation.

## Guest inputs versus host limits

Source references are in the isolated `scratch/runtime`, HEAD `04e4ee20`.
Its working tree was clean during this audit. Do not reset it for the manifest's
strict pinned-HEAD warning: the coordinator established source equivalence after
line-ending normalization, not raw-byte identity.

1. `libs/spurs/cellSpurs.c:1680` copies workload priorities and publishes real
   guest min/max contention and workload info. The versioned initializer at
   `:1863` reads argument nine from the guest stack. Existing logs give W6 max 4.
2. Dispatch at `:3201` reads **live guest** `SPURS_WKL_MAXCONT`, clamps to 1..6,
   then caps by ready count when the ready gate is enabled. Ready 8 is a requested
   SPU allowance here, not a count of eight independently runnable bodies.
   `SPURS_SINGLE_ASYNC` at `:3262` already keeps a one-lane workload off the kernel
   thread. `src/main.cpp` enables the ready gate and disables lane retries for GT5.
3. Pool dispatch at `:2766` prunes nonzero lanes after eight empty passes, with
   an every-64th-dispatch retry. Lane 0 remains selected. Its low-address queue-mask
   check reads header +0x2F, treating zero as no mask. W6's saved header byte is
   zero, so this particular host check does not explain a one-lane selection.
4. Joining at `:2313` scans only `lane_in` lanes of the current pass. A lane
   excluded by pruning cannot join that pass through this path. A new ready kick
   does not itself clear the saved idle streak. This is a concrete host limit;
   the saved four-lane empty pass and subsequent single-lane work make it worth
   observing. They do not establish the manager's reason for leaving.
5. Priority handling is incomplete as an audit result: the host stores eight
   priority bytes, but this dispatch path does not consult them for virtual-SPU
   eligibility/arbitration. W6's actual eight bytes were **not recovered** from
   these captures (the startup raw attribute dump stops before W6). Do not infer
   them from max contention or other workloads' priority tables.
6. There is also an unrelated source gap: `cellSpursSetMaxContention` at `:925`
   updates the host side table while dispatch reads the guest byte;
   `cellSpursSetPriorities` at `:938` updates only its side table. No 01.04 import
   stub for SetMaxContention was found in the current generated PPU source;
   SetPriorities is imported. Neither observation proves W6 uses a failing update.

## WWS rows and publication: independence remains unproved

The 128-byte W6 queue headers in the fixtures contain list pointers at +0x30/+0x34,
capacity masks 0x1FF at +0x20/+0x24, and progress rows at +0x40/+0x50. These
capacity fields must not be called an SPU eligibility mask. PPU `0x00D1B340`
initializes a row with head/completion halfwords and six lane halfwords set to
0xFFFF, publishes list/capacity, and uses ordering barriers. The lifted manager's
`0x23A8` claim path uses GETLLAR/PUTLLC on the header and a lane-indexed progress
halfword; `0x342C`/`0x34B8` update completion and then release dependencies.

Six possible progress slots do not prove all six are eligible, nor that an
atomic claim permits the bodies to complete in arbitrary order. The existing
replays supply one-context transcripts and do not establish a concurrent queue
execution contract. The audit has not validated every queue command/barrier or
the reason lanes 1-3 return empty.

W6 also publishes RSX command blocks and W5 descriptors, commits queue pushes,
increments/releases W4 dependencies, returns allocator space, and issues a final
barrier plus a four-byte GCM jump (`0x19528`/`0x196C0`). The track fixtures show
different final jump destinations, but that is not an ownership proof. Allocator
lines, node visibility and model/program state can be shared. Before any
concurrency change, establish descriptor/input lifetime, output ownership,
allocation/free ordering, queue and dependency commit order, and the consumer's
publication chain. Thread-safe allocators alone establish none of these.

## Other candidates: inventory only

- **Separate 02.11 PGO:** `cmake/LocalPGO.cmake` auto-selects the local profile
  only for 01.04. `scripts/pgo/pgo.py` hard-codes normal/gen/use directories and
  `scratch/pgo`; do not point it at 2.11 without target-specific paths, profile
  provenance and routes. The measured Master Mod 2.0.0a is a data overlay with
  prior banner/debug-menu/Arcade smoke evidence (`plan-gt5-v211.md`, section 4),
  not proof that every profiling route or current mod package is compatible.
  Confirm exact executable, overlay, changed screen markers, route completion
  and source-fit counts before comparing a dedicated 2.11 profile.
- **Optional VRR presentation:** the backend creates a flip-discard swapchain
  without tearing flags at `rsx_d3d12_backend.c:2468`; both real and generated
  frame Present paths (`:16578`, `:21912`) pass flags zero. No existing
  ALLOW_TEARING or ResizeBuffers path was found in that source. A future option
  needs a capability query, creation and any future resize flag preservation,
  eligible zero-sync Present flags, window/fullscreen handling and frame-gen
  coverage. Guest flip/vblank/simulation pacing must stay intact. No implementation
  or display test is part of this audit.

Sleep/affinity, AVX2, ThinLTO, large pages and reduced reflection/shadow update
rates remain future options under the coordinator's qualifications. No new
implementation campaign was started. Stop at this checkpoint for direction.
