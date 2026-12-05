# Pipeline loading and per-draw first use in the live Monza opening

Audit only, on `research/grok-pipeline-first-use` from `ba806f5`. No engine change, no launch, no cache write.
Private backend read at `a7ac927d` in
`C:\Users\GGPC\.t3\worktrees\GT5-work\v0.3.4\scratch\runtime`. Evidence is `scratch\pv\m143c-{c1,o1,c2}.*`
in that checkout. Walk accounting numbers are the conserved o1 split in `docs/progress-gt5.md`.

**Finding.** The 4096-pipeline race pack is built on four unnamed helpers and the loading gate returns ready
before the race (wall 672-797 ms). During guest 2-12 s the named pipeline threads are about 0.03-0.05 core,
shader-compile sums to 0.0000 core, and `[pso-queue] built` moves by 0 to +12. Guest 2-12 s is still about
50 FPS when the learned fast lookup is warm (o1 50.6, c2 49.7) and when it is cold (c1 50.5). The opening's
extra CPU lines up with more draws, more constant-bank copies and busier W4/W6, on every arm. That is a
consistent geometry story. It is not a per-car proof, and one cold/warm sequence is not a controlled cause.

## 1. Paths, threads, and the counter that already exists

Backend file: `libs\video\rsx_d3d12_backend.c` at `a7ac927d`. Walker: `src\gt5p_present.cpp` in this tree.

| What | Thread | Existing counter |
|---|---|---|
| Race-pack create | Four unnamed below-normal helpers (`pso_prewarm_helper`, default `RSX_RACE_PREWARM_THREADS` 4). They call `pso_prepare_packed`, which sets preload and creates from the pack blob. | `[race-prewarm] N helper threads`, `finished: ready= elapsed_ms=`, then the split line. Gate: `[race-prewarm] loading gate ready`. |
| Gate wait | The guest loader that opened `LoadingRoot.gpb`. The comment and the call site say this is neither the render thread nor the window thread. Budget `RSX_RACE_PREWARM_WAIT_MS`, default 30000. | The gate line. `elapsed_ms` on `finished` is wall. |
| Async demand build | `pso-worker` plus `pso-demand` (default 3 when the machine has at least 8 processors). `pso_queue_get` on the replay thread returns `E_PENDING` without `CreateGraphicsPipelineState`. | `[pso-queue]` every 5 s **while a job finishes**. `built` is `s_pso_done`. `helpers` is demand-pool completions. Opening-window CPU is the 1 Hz poller. |
| Driver `CreateGraphicsPipelineState`, including a cached blob | Whichever thread calls `create_guest_pso_driver`: a prewarm helper at the gate, or a demand worker later. | `[pso-hitch]` when the call is at least `RSX_PSO_HITCH_MS` (default 50), with `hosttid` and `cached_blob`. `g_rsx_pipelines_built` counts calls, not time. |
| Disk PSO blob | Same create path. `fopen` of `pso_<hash>.bin`, then the driver call. | `[pso-disk]` only if `RSX_PSO_TIMING=1`. The split's "blob reads, all callers" is summed QPC across every caller and every phase, so it can exceed the gate's wall. |
| HLSL / DXBC | The thread that misses. A disk `.dxbc` hit returns and does **not** increment `g_rsx_shaders_compiled`. A miss calls `shader_compile` and increments it. | Six `shader-compile` threads in the poller. `[pso-time]` only if `RSX_PSO_TIMING=1`. |
| Learned fast lookup | Replay thread, inside the fragment-pipeline getter, after the in-process `s_fpi` probe. A hit installs one `vp_fp` entry and returns the resident PSO. Absent, or mapped but not in `s_pso_warm`, falls through. `fplk_put` runs before `pso_queue_get`, so a mapping can be stored for a PSO that `RSX_PSO_RETAIN_DEMAND` (default off) does not keep. | `[fast-lookup] N entries loaded (tag …)` once. Then every 5 s a **cumulative** `hit / absent / not-resident / recorded / entries`. |
| In-process key cache | Replay thread. `s_fpi` hits return before fast lookup. | `[present-thread]` `caches: N pipelines` is `vp_fp_n`, a level, not a driver-create count. |
| Draw recording and constant banks | Walker, named `present` (`present_thread`). `vp_record_cb` memcpy's a bank when the reuse key misses, and increments `s_vcb_*`. Walk accounting wraps this walk. | `[present-thread]` `constant banks copies/calls (KiB)` is a 5 s rate. o1's `draw_ix` bucket contains it. |
| Replay | `present-replay` (`rt_main` calls `render_frame_sync`). | `[present-thread]` `replay ms` and `walker waited ms for it`, 5 s rates. No guest timestamp on the line. |
| Screen draw whose PSO is pending | Replay skips it (`continue`). Screen-sized targets are redrawn next frame. Only a small offscreen target waits (`RSX_PSO_WAIT_OFFSCREEN_MS` default 500, frame cap default 4000). | `[PSO] offscreen draw … waited`. No matching wait line for the race scene. |
| Badge | Badge thread. Preload sets `t_shader_preload` and does not feed "Compiling shaders". | `[shader-badge] shown …: N shaders and pipelines`. `N` is demand shader compiles **and** demand pipeline builds finished in the burst. |

`[present-thread]` peaks (`vb`, `ib`, `raw`, `draws`) are session peaks. The printer resets banks, replay time, walker wait and self-copy bytes. It does not reset peaks. Self-copy MiB is GPU copy size recorded during replay. The CPU copy-wait on that line stayed under 1.4 ms.

These were off in the m143 logs (no matching lines in the three `err` files): `[replayprof]`, `[drawprof]`, `[pso-disk]`, `[pso-time]`, `[tex-ww]`, `[D3D12] frame took`. `RSX_REPLAYPROF` would split the replay loop into target, pipeline (lookup and `SetPipelineState`), state, textures, bind, draw and rest (`rsx_d3d12_backend.c` around the `RP_*` enum). `RSX_HITCH_LOG` opens with `fopen(..., "wx")`, caps at 32768 rows, and adds per-batch `pso_ms`, `cb_ms`, `tex_ms` plus replay-thread-only `rt_driver_us` / `rt_driver_calls` / `rt_cache_us`. The non-`rt` driver totals include helpers. Both names are in `fplk_env_ignored`, with `RSX_SHADER_CACHE`, `RSX_PSO_TIMING`, `RSX_DRAWPROF`, `RSX_VCB_RANGE` and `RSX_RACE_`. The fast-lookup tag still hashes the exe's size and last-write time.

Line anchors in `rsx_d3d12_backend.c`: hitch and replayprof 1079-1206; shader busy versus preload 4896-4930; DXBC disk hit 5716-5738; `shader-compile` name 5952; driver call and `[pso-hitch]` 6131-6166; disk blob 6531-6604; retain default 6640-6645; `[pso-queue]` 6824-6844; demand-thread count 6765-6773; `pso_queue_get` 6901-6950; gate 7302-7348; `pso_prepare_packed` 7608-7658; split print 8024-8028; helpers 8030-8136; `pso-worker` name 8157-8160; tag ignore list and epoch 8774-8791; fast-lookup load and 5 s totals 8850 and 8942-8951; in-process hit, then hit / absent / not-resident 9229-9287; `fplk_put` then `pso_queue_get` 10517-10531; `vp_record_cb` copies 13208-13223; `[present-thread]` 18126-18140; `present-replay` and `t_frame_thread` 18019-18031 and 19055-19063; hitch CSV 19010-19051; screen-sized skip versus small-target wait 20912-21004. Walker name and walk wrap: `src\gt5p_present.cpp` 976-1031. Badge burst: `src\gt5p_shaderbusy.cpp` 209-232 in the private checkout.

`[pso-queue] built` of 1290-1394 is the async demand table (`s_pso_done`). The race pack is the separate `ready=4096`. Prewarm does not increment `s_pso_done`.

## 2. What m143 can support

Same tag on all three arms: `9ee240de50b985cb`. c1 loaded 0 entries and wrote the file (it ends near 3591). o1 then loaded 3583. c2 loaded 4274. A new exe changes the tag by size, last-write time and the RSX environment. Each arm is a fresh process, so process-local caches are not shared. Disk and driver-managed cache effects can persist between launches; their state was not controlled or measured. The arms ran in that order, and o1 carries the walk-accounting observer.

Guest windows from `opening.json` (poller cores are samples of thread time, not simulated work and not a critical path):

| arm | guest s | FPS | cores | late % | frames | walk wall / cpu ms | present | replay | pso-worker | pso-demand | shader-compile | W4 sum (4) | W6 sum |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c1 cold | 2-12 | 50.47 | 7.58 | 36.6 | 506 | 13.12 / 13.13 | 0.676 | 0.688 | 0.0329 | 0.0032 | 0.0000 | 2.27 | 0.89 |
| c1 | 12-22 | 59.60 | 5.73 | 3.0 | 596 | 8.84 / 8.78 | 0.517 | 0.500 | 0.0007 | 0.0000 | 0.0000 | 1.17 | 0.67 |
| c1 | 22-32 | 59.94 | 4.36 | 0.0 | 600 | 6.37 / 6.37 | 0.393 | 0.379 | 0.0009 | 0.0000 | 0.0000 | 0.36 | 0.49 |
| o1 warm | 2-12 | 50.64 | 7.66 | 44.5 | 507 | 13.20 / 12.92 | 0.682 | 0.708 | 0.0352 | 0.0000 | 0.0000 | 2.41 | 0.89 |
| o1 | 12-22 | 57.84 | 5.90 | 7.8 | 579 | 9.46 / 9.11 | 0.532 | 0.531 | 0.0020 | 0.0031 | 0.0000 | 1.23 | 0.70 |
| o1 | 22-32 | 59.94 | 4.31 | 0.0 | 600 | 6.51 / 6.37 | 0.380 | 0.370 | 0.0011 | 0.0000 | 0.0000 | 0.37 | 0.49 |
| c2 warm | 2-12 | 49.73 | 7.71 | 43.6 | 499 | 13.24 / 12.97 | 0.647 | 0.709 | 0.0472 | 0.0031 | 0.0000 | 2.44 | 0.90 |
| c2 | 12-22 | 59.64 | 5.94 | 2.9 | 597 | 8.92 / 8.67 | 0.547 | 0.533 | 0.0040 | 0.0000 | 0.0000 | 1.24 | 0.67 |
| c2 | 22-32 | 59.94 | 4.48 | 0.2 | 600 | 6.42 / 6.27 | 0.377 | 0.408 | 0.0016 | 0.0000 | 0.0000 | 0.36 | 0.51 |

c1's opening W6 sum is one thread at 0.885 plus a few idle names. Shader-compile is six threads. Demand is three.

The opening is a sustained stretch: about 500 frames near 50 FPS, late share 37-45%, p99 in the tens of ms (`docs/progress-gt5.md`). It is not a hitch storm. The only `[pso-hitch]` in the three logs is c1 at the gate: `frame=5008 driver_ms=86.763 cached_blob=1 hosttid=100684`. That tid is neither present (`60376`) nor present-replay (`107920`).

Gate, before racing:

| arm | wall ms | ready | summed create ms | summed blob-read ms | pack read ms |
|---|---:|---:|---:|---:|---:|
| c1 | 797 | 4096 | 2459 | 1288 | 123 |
| o1 | 672 | 4096 | 2161 | 3544 | 118 |
| c2 | 672 | 4096 | 2186 | 1109 | 133 |

o1's blob sum is larger than the gate wall because the split is cumulative across phases and callers. Four helpers make summed create time larger than wall. The pack file itself was read in about 120 ms.

`[present-thread]` has no guest clock. These are the post-gate 5 s windows whose replay is above 12 ms, then the last window. Deltas are from the previous fast-lookup total.

| arm | replay ms in the high cluster | walker waited for replay | bank copies | fast-lookup delta | `caches` across the cluster | last window |
|---|---|---|---:|---|---|---|
| c1 | 17.31, 13.17, 16.17, 13.51 | 1.07, 0.40, 1.06, 0.28 | 1187, 1101, 1138, 1111 | absent +744, +172, +484, +36 (hits +10, +0, +0, +0; not-resident +4, +0, +2, +2) | 2313 → 3005 | replay 5.29, banks 586, caches 3030 |
| o1 | 14.75, 12.66, 15.31, 13.34 | 0.40, 0.09, 0.17, 0.05 | 1192, 1092, 1158, 1093 | hits +718, +168, +474, +42 (absent +12, +6, +2, +0; not-resident +2, +0, +0, +0) | 2395 → 3085 | replay 5.12, banks 580, caches 3110 |
| c2 | 15.09, 13.20, 16.29, 13.07 | 0.54, 0.30, 0.38, 0.26 | 1194, 1086, 1161, 1086 | hits +719, +164, +470, +40 (absent +28, +12, +12, +6; not-resident +6, +2, +0, +0) | 2329 → 3031 | replay 5.41, banks 579, caches 3054 |

The not-resident totals at the first sample after the gate are already 801 / 1492 / 1883. That pile is menus and loading. The race adds a handful per window.

`[pso-queue]` after the gate: c1 `built` 1388 → 1392 → 1394 (helpers 1320 → 1326); o1 one line, `built=1290` (helpers 1213); c2 `pending` 3 → 1 and `built` 1346 → 1358. Badge bursts in those same stretches are 1-4 items on c1, 2 and 3 on o1, and 8, 1, 5, 1 on c2.

In-process `caches` climbs by about 1500 pipelines on every arm, including the warm ones, while `built` moves by a handful. Those admissions are `vp_fp` installs of pipelines already resident (a fast-lookup hit on o1/c2, the full path then a warm hit on c1). Count growth here is residency in the process, not compilation.

o1 walk accounting, guest seconds, from `docs/progress-gt5.md`: 2-12 s is 13.26 ms = residual 6.77 + indexed 6.08 at 2330 draws (48.3 walks/frame); 12-22 s is 8.94 = 3.87 + 4.66 at 1738 draws; 22-32 s is 6.44 = 2.81 + 3.27 at 1262 draws (7.5 walks/frame). Indexed recording is about 2.6 us/draw. The residual is unsplit; the command-layer split belongs to the other checkout and is not repeated here. Walker CPU is not shown to be the critical path.

The replay's 13-17 ms runs beside the walker. In those windows the walker waited 0.05-1.07 ms for the replay thread. The 13-17 ms is real work on `present-replay`. It is not a multi-millisecond stall of the FIFO walker. Nothing in these logs splits that replay time into `SetPipelineState`, textures and binds.

Observer, already recorded: guest 12-22 s on o1 is the adverse segment (FPS 57.84 against 59.60 / 59.64, late 7.8% against 3.0 / 2.9, walk wall 9.46 against 8.84 / 8.92). Guest 2-12 s FPS sits inside the two controls. This audit does not treat o1 as a clean control, and it does not claim the observer's overhead has been excluded.

Visible car identity and LOD were not measured. The cross-arm facts that move together are indexed draws (o1 only), constant-bank copies (about 1190 then about 580 on all three), W4 (about 2.3-2.4 cores down to 0.36) and W6 (about 0.9 down to 0.5). Frames in the opening window are 506 / 507 / 499, so the races were close and not identical.

## 3. No host change is justified

No redundant host path in this opening has a measured payoff around 1 ms/frame and a correctness bound.

The candidate that source review keeps finding is: a fast-lookup mapping whose PSO is not in `s_pso_warm` still builds HLSL, and `fplk_put` records a mapping even when retain is off. On this opening that path is the wrong size. The warm arms already take the hit path through the high-replay windows and stay near 50 FPS with bank counts matched to the cold arm. Not-resident growth during those windows is a handful per 5 s. The 0.3-0.5 ms figure in the source comment is an older note about rebuilding one HLSL string, not a measurement of these frames. A skip would also be wrong unless the recipe still matches the draw key, and retain-off means the blob may exist while the resident table does not.

Constant-bank copies sit inside the indexed-draw bucket. `RSX_VCB_WB` is already the desktop default. `RSX_VCB_RANGE` stays off after an earlier no-gain result. Indexed recording at 2.6 us/draw was conserved in m143, but its coarse bucket does not establish that the work is irreducible or that no internal block can be optimized. No new redundant block was identified by this source audit. Parked and left parked: W6 native and re-entry, completion wake, `SPU_LS_DIRECT`, fastcopy, VRAW direct, and `SPU_IB_DIRECT`.

No isolated microbench was added. There is no extracted kernel whose time is known to be both redundant and around 1 ms/frame.

**Possible measurements still missing**, using the same exe and existing default-off instruments:

- `RSX_REPLAYPROF=1`, so the 13-17 ms replay is split into pipeline, textures, bind, draw and rest, with draws and pipeline changes per frame.
- `RSX_HITCH_LOG` to a fresh file per arm, for `pso_ms`, `cb_ms`, `tex_ms`, and the replay-thread `rt_driver_*` columns.

Start with one profiler at a time, with matched unarmed controls; use the hitch log separately if driver-call attribution remains necessary. Both instruments can perturb. These are diagnostic measurements, not optimization comparisons. Do not compare instrumented FPS to m143 and call the difference a performance effect. No new measurement is authorized by this report alone; the coordinator owns the current command-layer investigation.

## 4. Controlled cache and scene comparison

Do not run it in this thread. Do not write `D:\Games\Tourline 5 Save Data\shadercache`. Do not write `D:\pt5-replay-session`. Do not copy or touch the exe: the fast-lookup tag hashes that file's size and last-write time, so the arm must be the same path.

1. Point `RSX_SHADER_CACHE` at a new directory this experiment owns. One throwaway warm launch of that same exe fills it. Snapshot the directory after the process exits.
2. Each arm gets its own fresh copy of that snapshot. Arms must not share a live directory. A race appends to the learned set, so the next gate is a different set.
3. A cold-lookup arm deletes only its own copy of `fp-lookup-gt5-v1-<tag>.bin`. Do not hand-write a tag or a lookup file.
4. Leave the user's directory and the driver cache untouched. Say so in the arm notes. Three warmths stay distinct even then: disk blobs in the snapshot, the driver PSO cache (the gate still calls `CreateGraphicsPipelineState` for the pack, and c1's 87 ms hitch was a cached blob), and the in-process `vp_fp` table, which starts empty every process. Resident D3D12 PSO objects are also process-owned and must be created again at launch; the pack prewarm is separate from `vp_fp` admission.
5. Exclude, up front, everything through `[race-prewarm] loading gate ready`, and guest 0-2 s. Score guest 2-12 s against guest 22-32 s only.
6. Validity band, taken from the agreement already seen: indexed draws in 2-12 s within 10% of 2330 and in 22-32 s within 10% of 1262, and constant-bank copies in the high-replay windows within 10% of 1190 and in the late window within 10% of 580. Outside the band, the arm is a different scene. A retry is not the same content. 01.04 live Monza still changes roster and camera. Car identity is still unlogged; draw count and bank copies are the proxies these binaries already print. `RSX_DRAWPROF=1` is how a non-walkacct exe reports the draw count, and it perturbs (m140: walk about +0.4 ms/frame, FPS about -0.6 to -0.9).
7. A walk-accounting arm is not an uninstrumented control. Guest 12-22 s on o1 was adverse. Preserve and report that result; do not select or discard windows after seeing their outcome. Define primary windows and scene-matching tolerances before a future experiment, and report every segment alongside them. The proposed 10% bands above are heuristic matching rules, not proof of identical content.

`RSX_SHADER_CACHE`, `RSX_HITCH_LOG` and `RSX_REPLAYPROF` are ignored by the tag, so those settings do not by themselves fork the lookup file. Changing any other `RSX_` / `FP_` / `VP_` name, or replacing the exe, does.

## 5. Limits

- Heartbeats are 5 s and unaligned to guest seconds. The cluster above is ordered after the gate. It is not a claim that a given line is guest 2.0-12.0 s.
- c1 still took the full key path on absent, so "cold" here means an empty learned lookup, not an empty disk cache and not an empty driver cache.
- One sequence of three launches cannot separate cache warmth from opponent, camera, or the observer.
- Poller cores are not frame-critical CPU. Low named-worker CPU does not prove the replay thread never waited on the driver. The default hitch logger only reports driver calls at least 50 ms (and is bounded), so absence of race hitch lines cannot exclude shorter repeated stalls. Walker-for-replay waits and pending screen-draw skipping describe those paths, not all rendering latency. Reported zero worker CPU means no resolved increment at the poller's resolution, not proof of no activity.
- Residual FIFO time remains unsplit on purpose.
- No game was launched for this audit. The experiment in section 4 has not been run.
