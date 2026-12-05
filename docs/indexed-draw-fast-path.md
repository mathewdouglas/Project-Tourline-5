# Indexed draw fast path for the Monza opening

## Critical path decision

In the live m140 guest 2-12 s window, W6 uses about 0.91 of one core
while the game presents about 50 frames/s. The m105 trace places the
two large jobs at 4.455 and 2.507 ms of lane wall per cycle. The earlier
0.85 ms estimate covers the jobs eligible for the existing offline native
W6 prototype. Its estimated saving was about 0.57 ms of lane wall per
cycle. Neither estimate links the 2.507 ms job to a live frame deadline.

The older draw-off experiment freed 9.6 ms of walker time and shortened
its cycle by 2.47 ms. The freed time partly became waits in the SPU rings.
The producer associated with those waits and the size of the exposed
delay may change when draw work, replay and GPU submission are present.
The recorded W4 park/PUT edges identify real waits. They do not establish
an item-level edge from the 2.507 ms W6 job to a frame in m140. Park W6
as an optimization candidate for this opening.

## What the existing captures classify

The denominator is indexed backend callbacks, after FIFO coalescing.
At 2-12 s, m143c counted 2,330/frame at 6.08 ms/frame. Do not substitute
RSX array words, new draw records or GPU draw calls for this denominator.

| Evidence | What it identifies | Missing for a joint draw pattern |
| --- | --- | --- |
| m143c walk accounting | Indexed, non-indexed and immediate backend call counts and costs | Primitive, index layout, command order and per-draw state |
| m144 FIFO accounting | Exclusive time by method class, including 0.77 ms/frame for draw methods | Per-draw boundaries and method sequences |
| m145 subchannels | About 4,991 NV308A point/size plus four-word transfers per frame, interspersed with NV3062 state setup | The draw, render target or method sequence surrounding each transfer |
| m146 fragment constants | Address-level overlap, repeated values and draw-time slot visits | Consumed values and generation, NV308A-to-draw join, indexed type and per-draw bind changes |

The m144-m146 diagnostic logs print only the first eight ordinary raw
indexed commands. Those form a boot-time run of 256-index chunks with one
strip index binding. They are outside the opening population. The m140
drawprof opening windows have 1,740-1,866 calls reaching record assembly
for 2,185-2,338 indexed callbacks, roughly 80%. This counter also precedes
some validation and does not count successful submissions. Its ratio
cannot identify a shared sequence or its fast-path eligibility.

The saved captures cannot verify 80% joint coverage. A future capture
needs one observation per indexed callback. Associate the command span
with the same callback via a walker-local sequence number, including
callbacks that merge or decline. Count the full denominator within the
guest clock window. Record the normalized method order, packet split,
primitive, index width and location, merge result, vertex fetch mode,
state/bind generations, NV308A/NV3062 boundaries and barriers between
records. Record effect generations and lengths alongside these fields
without retaining guest contents in a production package. Keep per-draw
cost separate from pattern count. Report mutually exclusive pattern
counts and their union on a later run. An 80% hit rate must apply to the
opening's covered window with capture losses accounted for.

## Default-off design

Use checked, precompiled walker routines for verified patterns. Each
routine records into the same owned frame and hands it to the existing
D3D12 replay. The first candidates to classify are a run of adjacent
triangle-list index chunks that meets the current 1,024-index
coalescer, and a complete single triangle-list chunk with 16-bit
GPU-fetched geometry. Separate main/local memory and record/merge
outcomes when their effect paths differ. A triangle strip, fan, quad,
32-bit index format, restart, unsupported fetch mode or validation
miss takes the generic path until its own pattern has a checked
routine. These are candidate shapes from the implementation.

Validate the complete command span and required resources before
committing a fast path. Use only already-published FIFO bytes and do
not cross a PUT boundary, park/jump/call, semaphore/report, copy,
flip, target transition, texture invalidation, or an unhandled method.
The existing walker coalesces compatible triangle chunks and the
backend already merges ranges within a BEGIN epoch. Preserve its
coalescing, restart, merge, fallbacks and draw record accounting.
A fast path must leave the same parser, RSX, upload and replay state
at the next generic command. A guard miss has no partial effects.

### Guest writes, constants and ordering

- W4 geometry payload and FIFO publication, W5 job/ready/dependency
  commits, W6 command/side-list writes, semaphore labels and guest
  memory writes retain their original timing and ordering. Observe
  completed guest publications through the existing walker and PUT
  synchronization. W6 is only a candidate source of live inline
  patches. Never infer ownership by workload name or matching bytes.
- NV3062 establishes the destination DMA, format, pitch and offset.
  NV308A uses that state and writes each word into guest memory at the
  correct byte order and scope. Other consumers may observe the
  writes. Leave all guest writes in place even when m146 found equal
  values. No suppression or movement across draws is approved.
- At the original draw point, resolve the correct program location
  and instruction image and capture the actual, sanitized values
  selected by the current collector. Keep its count cap and
  malformed-program fallback. If a native representation can prove
  the same owned snapshot bytes and initialized destination range,
  batch the writes to the host upload buffer or suppress a redundant
  host write. A guest program address, a visited slot or equality to
  a prior NV308A value does not prove that reuse. Keep replay's
  draw-specific texture-scale updates separate, including when
  previously identical fragment payloads later diverge.

### Bind caching and indexed draws

- Key the state and bind template to the complete inputs relevant to
  the pipeline, target, depth/stencil, viewport/scissor, vertex
  layout, index binding, shader identity and constants, textures and
  sampler state. Use proven live generations for aliased resources.
  Invalidate on every existing effect that can reset the context,
  including command-list restart/split and resource reuse. Preserve
  descriptor lifetime, PSO readiness and texture visibility rules.
  The existing replay already skips several unchanged states.
- Preserve exact endian conversion, GPU/CPU vertex fetch, index
  bias/min/max, range checks, resource limits and upload order. Build
  the same owned index/vertex/constant records and keep the frame,
  clip, texture snapshot and descriptor storage alive until replay
  and its GPU fence retire them. Do not give asynchronous replay a
  borrowed guest FIFO, W4/W6 geometry range or mutable shader payload.
- Verify identical ordered guest effects, read visibility, final RSX
  state, draw records, captured constants and upload bytes against
  the generic path. Exercise split runs, intervening writes,
  buffer/offset reuse, second-frame retirement and all fallback
  paths. Host bind or submit counts alone cannot establish parity.

## Cost of the work each option touches

These are ceilings on eliminating the measured buckets wholesale.
They include the work that a correct path still has to do. Each
belongs to its stated capture, and none establishes a counterfactual
frame-time ceiling or permits adding overlapping buckets.

| Option | Evidence and ceiling in ms/frame | Decision |
| --- | --- | --- |
| Precompiled FIFO dispatch for indexed draw patterns | m144 spends 0.77 on **all** draw methods. Adding the entire 0.94 header decoder gives 1.71 even if all headers were draw headers. The indexed subset's decoder share is unknown. | No proven removable 1 ms. |
| Batch fragment upload and skip equal host writes | m140's full constant-recording bucket is 0.89-1.04. Older m95 splits out fragment layout, reads and value capture as 0.36-0.55 in heavy windows. Only a fraction can be saved while preserving those reads. The full m144 subchannel bucket is 2.71 including observer and unrelated work. m145's controlled synthetic NV308A/NV3062 dispatcher estimate is about 0.35. | Retain guest writes. No live 1 ms saving established. |
| Cache walker state and bind preparation | m140 vertex-program lookup, surface lookup and fetch descriptors sum to 0.96-1.03. The older 0.3.4 replay split attributes 0.20 to binds alone and 1.75-1.90 to pipeline lookup plus state changes, 0.45 to textures. The current opening runs lack a replay split and many state changes are already skipped. These are separate threads and runs. | No current 1 ms saving established. |
| Direct indexed preparation | m140 upload/validation/vertex preparation is 2.51-2.69, including 1.72-1.90 for GPU-fetch finish. Draw-record assembly is a separate 0.70-0.75. Existing index coalescing, SIMD, merge and reuse are already on. The whole 6.08 indexed bucket includes work every correct indexed path must preserve. | Largest bucket worth separating by eligible shape. No proof of a redundant 1 ms block or >=80% coverage. |

The earlier Monza m94 experiment tested direct writes into the host upload
ring with vertex-region reuse disabled. The direct copy saved about 0.26
ms/frame of walker CPU relative to the reuse-disabled control. Disabling
reuse also lost region extension and draw merges, with 1.9-2.1 ms/frame
more replay wall than the reuse-enabled default. An indexed specialization
must retain region reuse and distinguish time on new, extended and reused
regions before claiming an upload saving. See the November 30 draw-prep
entry in [progress-gt5.md](progress-gt5.md).

At 2,330 callbacks/frame, 80% coverage means about 1,864 callbacks.
Reaching 1 ms/frame would take an average net saving of **0.54 us per
accepted callback**, including guards. The older draw-off test and
present-thread timings show that scheduling and overlap can hide CPU
savings. Require a live comparison aligned to guest 2-12 s, with frame
pacing, clock/wall, CPU and attempt costs measured on the same input
configuration. The saved data support the design screen and the
decision to stop before implementing any of the fast paths.
