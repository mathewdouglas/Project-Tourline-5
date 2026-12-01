# W6 pruning and re-entry diagnostic checkpoint (2026-12-01)

**Confirmed: host pruning can exclude otherwise priority-eligible W6 lanes after
fresh type-1 work becomes claimable.** This is a scheduling opportunity, not a
measured saving or proof that arbitrary W6 bodies may reorder their effects.
**Refuted: W6 is invariably serial, or every four-lane retry finds no work.**
Native M4 remains paused; no scheduler override or native activation was added.

## Instrument and evidence

`scripts/diag/w6_sched.py build OUT --base BUILD` patches checked private copies
of `cellSpurs.c` and lifted `wwsjob`, compiles those two units and a recorder, and
relinks existing objects. Normal sources/runtime/build are only read. The
non-PGO base here was `D:\pt5-w6cap`; private engine
`D:\pt5-w6sched\gt5.exe` SHA256
`78F9AC6F1C1472391B986A1D301B77E4E6050851C7BA0107486C30C2225118FF`.
This is not a source-fit PGO or release performance comparison.

Unset `GT5P_W6_SCHED` leaves the private hooks unarmed. With a private output
prefix, a worker waits for `<prefix>.arm`, opens one 400 ms window and quiesces
before writing `<prefix>.bin`. No production CMake entry or environment switch
was added. Fixed 65,536 x 248-byte records use 15.5 MiB, retained until exit;
reservation/drop counters are atomic, with no added hot-path locks, allocation
or formatting. Timeout retains the buffer and reports INVALID. File output is
after close; native DMA/gather trace guards are untouched (`g_ps3_mfc_trace` is
never enabled). This is not a per-DMA/instruction trace.

Host records include the instance, dispatch generation, queue argument, live
max/ready/nSpus, actual eight guest priority bytes **and their EA**, host table
priorities/owner, lane count, dispatch allow mask, selected/in/run/event/work
bits, eight idle streaks and remaining. Join rejection includes its temporary
remaining reservation, before it is returned. D/j/N/T/W are sampled under the
existing join lock; lane completion and guest fields can still race. Before/
after generation/remaining/busy/ready/max checks detect some races only.
**Neither equal checks nor one record establish a globally atomic snapshot.**

Manager records copy only existing LS/registers, including the actual GETLLAR
header at LS 0x80, queue/list/epoch/progress, virtual SPU number, decoded entry,
dependency result and successful claim. TLS instance/generation/lane comes from
the host lane launch. No new arbitrary queue/model EA reads are made. Site IDs
are instrumentation labels, not sampled PCs: `2460` means after entry decode
before branch 0x2480; legacy ID `24F4` means dependency-result branch **0x2504**;
`24B8` is after successful type-1 PUTLLC status. `250C` is no-job return, `2518`
queue switch, `3080` manager claim handoff, `31B0/3298` launch/return (including
manager setup), `342C` retirement entry, `2CF0` exit path. Retirement entry is
not a committed completion. No producer enqueue hook is claimed.

K records are after the host lazy ready store/barrier. r records are transitions
observed in the existing coherence-write callback, **not exclusively SPU writes**.
Their association with D/E time intervals is a candidate association; they do
not carry an atomic dispatch token or prove producer enqueue/publication order.
The subsequent successful claim supplies stronger evidence of published work.

Private evidence: `scratch/pv/m111-w6sched.{bin,json,out,err}`, screenshots,
frame/CPU records, `m111-build-provenance.json`, `m111-recorder-tests.txt`.
`w6_sched.py read ...bin` reproduces the compact results. Raw queue observations
and fixtures remain ignored. The initial `m110-*` pilot mistakenly set
`PS3_HEADLESS=1`, which skips the backend. Its empty frame log is not accepted as
the rendered race/control result. Headless was unset for m111 because presentation
is necessary to this measurement (setting it to `0` would still enable it).

## Rendered Monza window

One window at the RaceStart milestone +12 s, **401.4142 ms**, 15,184 records,
zero drops, zero quiesce waits; 191 complete passes and two window-edge passes.
The screenshot confirms a moving 16-car race. No extra window was needed.

- PDI instance `0x4FFC2000`, W6 queue `0x019E1700`, max 4, ready 8, nSpus 5.
  Actual priorities at `0x4FFC2BD8`: **07 07 07 07 07 07 00 00**, identical to
  the host table. Dispatch allow FF; requested mask 0F in lane-bit notation.
- 192 dispatches: 144 selected 01, 20 selected 03, 25 selected 09, three selected
  0F. Manager launches by lanes 0/1/2/3: **532/38/1/55**. The 624 complete
  launch-to-return spans peak at four overlapping spans; these include setup
  and are not compute CPU accounting or a body-only overlap measurement.
- 2,505 join attempts, 2,490 no-lane rejections, 48 lane wakes, one teardown
  refusal (an attempt can wake several lanes). Three host snapshots detected
  field changes. The analyzer excludes changed D/N candidates, missing pass
  boundaries, a decision preceding the rejection, and absent successful claims.
- **591 successful type-1 claims in 31 complete passes** followed a rejected
  join and a subsequent type-1 decision while priority/host-mask-eligible lanes
  remained outside `lane_in`. 493 were in passes with no join wake. These are
  claims, not 591 independent parallel jobs or additional CPU-saving units.
- Complete-pass no-job returns: lane 0 had 456 nonzero-dependency and 203 zero-
  entry returns; lanes 1/2/3 had respectively **40/2/60** nonzero-dependency and
  **56/6/57** zero-entry returns. No new per-lane guest eligibility denial was
  observed at these claim exits; an earlier/uninstrumented gate is not excluded.

Representative source-linked sequences:

1. **Pruned after notification:** dispatch 13923 selects 01; lanes 1-3 have idle
   streak 19, though all four priority bytes are 7. K seq699 stores ready 8->8;
   rejected join seq701 still has selected/run 01. Decision seq702 sees a type-1
   entry, queue 1/list `0x4FFB1000`, epoch `0xFFFFFFB2`, cursor/completed 119/119
   with lane-0 inflight 118 and other inflight markers FFFF. Successful claim
   seq703 follows. Recorded gaps are 2.5 us then 0.3 us. `lane_in` cannot change
   within that dispatch, so the absent lanes cannot rejoin through the existing
   scan. The notification is not proof that the entry was already present at K.
2. **Arrival/availability matters:** full retry 13952 gives lanes 0/1 four/five
   launches, but lanes 2/3 see zero entries twice and leave in 7.9/7.0 us. Full
   retry 14016 launches jobs on all four lanes (2/1/1/2). Thus an empty retry
   is not evidence of persistent guest exclusion.
3. **Synchronization refusal:** full retry 14080 has lanes 1-3 each observe a
   type-2 barrier twice with dependency halfword 1 at pointer `0x41260400` +14, then
   leave. Lane 0 later sees that halfword zero, advances, sees zero entries and
   leaves. This particular suffix contains no later type-1 job. Queue draining
   and barrier refusal must remain distinct.

The matched same-executable unarmed Monza run is `m111-w6ctrl`: 42.0 FPS / 6.71
process cores / 87.3 ms maximum interval, versus armed 43.4 FPS / 6.65 cores /
170.3 ms maximum. Both use the same 30 s post-milestone sampling phase, broad
profilers off; the armed recorder occupies only 400 ms of that phase. These short runs
do not exclude observer effect: the recorder adds calls/atomics and extends the
existing join critical section; a 400 ms perturbation is diluted in a 30 s mean.
No FPS gain or zero-overhead claim is made.

## Smallest next implementation/test step (design only)

Use an **opt-in, W6-only ready-notification reconsideration**, bound to the
verified 01.04 instance/PM/queue registration. Keep max/ready/eligible priorities
and queue policy as upper bounds. Before testing it live:

1. Initialize `lane_a` for every eligible lane during dispatch under join_lock,
   including initially pruned lanes: arguments, virtual SPU, working/did_work,
   kick handles, delays and lane-work state. Publish the pass only afterward.
   A mid-pass expansion must never run a stale `lane_a` from an older pass.
2. A committed ready notification sets a coalesced reconsideration bit/epoch;
   consume it outside coherence locks and under the existing join lock. Never
   acquire join_lock in the ready-line coherence callback. Recheck pass identity,
   busy/remaining >0, live bounds and each lane's run bit. Reserve remaining
   before CAS-selecting an eligible idle lane, undo unused reservations, and
   issue exactly one event for each successful 0->1 run transition. Preserve
   lane-return decrement and last-return teardown/wake ordering. Promote a newly
   selected lane into `lane_in` for joins/end-of-pass bookkeeping only with the
   successful reservation/selection; retain real work-based idle accounting.
3. Do not expand from every busy-loop readyCount==8 poll. The window contains
   2,505 join attempts: polling can repeatedly wake lanes into the same blocked
   barrier. Notifications also repeat (845 K plus 731 r), so coalesce bursts and
   bound the first experiment to **one pruned-lane expansion burst per pass**.
   Clear/reset that budget only at pass teardown, not on repeated ready 8 stores.
   An early notification before append may still miss work; that limitation
   should be measured, not hidden with an unbounded retry loop. A later design
   could use a verified publication/claim epoch if the bounded version misses it.
4. Compile a scheduler harness with the actual selection/accounting routines:
   previously excluded arguments, concurrent ready/last-return, CAS failure,
   zero remaining, repeated notification, reduced max/priority and next-pass
   reuse. Require no duplicate context execution, lost wake or remaining leak.
   Then one bounded default-off scheduling A/B is a separate review decision.

The remaining **WWS** contract is narrower than the native rewrite's full
ownership/IRQ contract. Preserve atomic unique `(queue EA, list, epoch, index)`
claim at 0x23A8/0x2498, lane-specific lowest-inflight progress, slot reuse/wrap and
type-4 queue switching; preserve type-2 dependency waits; validate retirement's
atomic lane marker update at 0x34B8 before its dependency releases. Confirm
per-lane attach/exit writes do not overwrite another queue's progress row.
For scene outputs, retain ordered buffer writes/tag completion before the final
GCM link and W5 descriptor/dependency publication, and prove their address/
lifetime contract in the bounded job family exercised. The trace does not
observe every producer commit or consumer read, so it cannot finish that proof.

Existing lifted bodies and IRQ handling remain in use; native M4's mid-pass
interrupt/partial-effect fallback blockers are not new prerequisites for a
bounded scheduler test. Parallel execution should honor guest barriers and
publication dependencies, **not** reproduce every serial allocation address or
unrelated-effect interleaving byte for byte. Atomic allocators alone are still
insufficient. The observed normal multi-lane launches motivate that bounded test
without authorizing arbitrary concurrency or claiming whole-project safety.
