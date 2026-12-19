# AGENTS.md up to 2026-12-19 (history, not instructions)

This is the full text of `AGENTS.md` before it was rewritten on 2026-12-19, kept
so that nothing is lost. Only its link targets were changed. **Do not follow it
as current:** much of it describes GT5 Prologue or older releases, and several
defaults it calls off are now on. Current instructions are in
[AGENTS.md](../AGENTS.md), and findings in [progress-gt5.md](progress-gt5.md).

---

# AGENTS.md

Guest exceptions, #122 (2026-12-18, 2.11, `src/gt5p_guest_eh.cpp`). A
std::length_error was delivered to the script wrapper's catch, which
rethrew it when no script handler took it; rethrows were not searched, so
terminate (exit 1). Every throw is now searched and, when not delivered,
logged with its would-be handler, return chain and `what()`
(`GT5P_GUEST_EH_LOG=0` old); rethrows reach armed sites. The length_error's
cause is open. #121 (GT Auto spray) needs details. See progress-gt5.md.

SMAA, VRAM budget (2026-12-18, 0.7.0, runtime backend). `RSX_AA=smaa`
(F1 Upscaling / AA > SMAA, live) runs iryoku SMAA (MIT, `scripts/get_smaa.py`,
`<exe>/smaa`) on the scene target where DLSS would upscale, before the HUD;
scene single-sampled, no MV/jitter. 2.11 Monza 720p 50.4 FPS vs MSAA 48.3.
`RSX_VRAM_BUDGET=1` (opt-in) trims textures/heaps above
`RSX_VRAM_BUDGET_PCT` (90) of the DXGI budget; 720p races use under 1 GB.
`RSX_MV_KEEP_BLEND=1` (FG slow-build hypothesis) made 938 slow builds
against 166: off. See progress-gt5.md.

FSR 3.1 upscaler (2026-12-18, 0.7.0 start, runtime + `src/pt5_upscale_fsr.cpp`).
`RSX_UPSCALER=auto|dlss|fsr` (F1 VIDEO > Upscaler, `video.upscaler`; auto
default: DLSS on adapter vendor 0x10DE, FSR on others or when the DLSS
plug-in fails to start; dlss/fsr force one) loads `pt5_upscale_fsr.dll` through the same plug-in ABI as DLSS (eval struct
gained camera near/far/FOV from `fg_extract_camera`). Same motion vectors,
depth, jitter, scales and LOD bias as DLSS: no new shader variants. FFX has
no R16G16B16A16_UNORM or R24G8 input, so the plug-in compute-copies colour
and depth to float. AMD DLL and headers: `scripts/get_fidelityfx.py`
(SDK v1.1.4, pinned SHA-256). 2.11 Monza warm: FSR 50.7 FPS, DLSS 50.0.
FG stays DLSS-only. See progress-gt5.md.

Race compiles after the disc pass (2026-12-17, cold 2.11 Monza and HSR,
ultrawide 4x MSAA FG). The per-draw shadow unit table (`FPDYN_N`) held
16,384 programs, so a full pass built the last 6,000 without their units
and races compiled them again; it is 65,536 now, and 0.6.3/4 installs
rebuild from there. Track programs' unit 13 (shadow map, never projected)
is named by the pass and saved as learned (`GT5P_DISC_TRACK_SHADOW=0`
off). Race-compiled programs 36 -> 14 (Monza), 32 -> 12 (HSR). The rest
are the player car's own programs in single-sample stencil and 16-bit
target states, plus 4 not on the disc. `scripts/diag/race_compiles.py`
classifies them, `RSX_FP_HLSL_IDS=<dir>,<id>,...` dumps a program's texts.
The race profile needs a refresh (1,077 of 1,097 load). See progress-gt5.md.

Disc pass and race profiles (2026-12-17, after 0.6.4). The shader1
marker follows compiler/renderer compatibility across releases. Matching
completed 0.6.3/4 installs add the corrected PACB track programs once.
Race profiles follow scene samples, ultrawide, motion vectors and colour
format separately. For a shader compatibility break bump disc_tag, for
a numeric profile change bump finish_race_profile. See docs/progress-gt5.md.

Race pipelines saved once (2026-12-17, both targets). After the disc
shader pass (or once on an install that already finished it) the game
verifies its race-only pipeline profile (`gt5p_disc_pipelines.inc` for
02.11, `gt5p_disc_pipelines_v104.inc` for 01.04) and appends the loaded
entries to the race index (marker `race=1`). Later launches prepare them
at race loading with no startup cost. Monza race driver builds: 02.11 888
-> 189, 01.04 about 1,000 -> 70 (badge 27 -> 12 s). `GT5P_DISC_PIPELINES`
keeps the diagnostic per-boot mode. See docs/progress-gt5.md.

02.11 race-only preparation (2026-12-17). GT5P_DISC_PIPELINES=2
preloads race and shared recipes only, default off. 998 verified loads
in 3.8-4.8 s. Monza CPU/frame and p99 improved in two pairs, HSR timing
mixed. See docs/progress-gt5.md and scripts/test/disc_pipeline_scope.py.

02.11 shader follow-up (2026-12-17). Optional GT5P_UPDATE_SHADERS=1
adds installed models to the disc pass. GT5P_DISC_PIPELINES=1 tries
verified local shader pairs against a numeric Monza profile before
startup. Both off by default. Fewer in-race pipeline builds, mixed
timing, no confirmed CPU or FPS win. See docs/progress-gt5.md.

Disc shaders before start (2026-12-17, `src/gt5p_disc_shaders.cpp`).
The game reads its shader programs from the player's GT.VOL (keystream
parameters from the executable, `targets.json` `volume_key`; reference
`scripts/diag/gt_vol.py`) and compiles and seeds them before the first
start, and after a version, driver or renderer change (marker
`disc-shaders-v1.txt`). `GT5P_DISC_SHADERS` 1 when needed (default), 2 next
start, 0 off (test harnesses). 9 min once; cold Monza then compiles 123
shaders instead of 1,343, driver time 46.9 -> 17.5 s; 2.11 checked too (2,572 -> 613
compiles). See progress-gt5.md.

sRGB per draw (2026-12-17, runtime backend). Every sampled unit's sRGB
decode and the output encode come from b6 (words 20-21, b6 now 24 dwords:
one rebuild per player; `RSX_FP_DYN_SRGB=0` old). Unit dimension is the
SHDS sampler type (6/8 2D, 7 volume, 9 cube): `disc_shader_catalog.py`
writes `units.txt`, `RSX_SHADER_LIBRARY_RULE=3` uses it. Library pass from
the program reaches 97%/91% of reachable Monza/HSR pixel shaders at about 1
per program. Preparation before start is a full-window page
(`GT5P_PREP_PAGE_TEST=<s>` to view). See progress-gt5.md.

Shader variants (2026-12-17, measurement). The disc pass's 3.4 pixel
shaders per program were renderer texture-unit states, not weather; MSAA
does not change the text. `RSX_SHADER_LIBRARY_RULE=2` predicts one state per
program from the code (units 4-15 by unit number): 76%/59% of live Monza/HSR
pixel shaders, whole disc 33,397 instead of 103,894. The rest is texture
sRGB, readable from the car files. See progress-gt5.md.

Shaders from the disc (2026-12-17, measurement). Every live vertex
program and 94%/70% (Monza/HSR) of fragment programs are in GT.VOL's SHDS
tables; car shaders sit in each car's files (`car/race|hq/<id>`). The
library pass now takes vertex programs (`RSX_SHADER_LIBRARY_VP`) and waits
for seeds (`RSX_PSO_SEED_EARLY=1`); disc seeds cut cold Monza driver builds
60.7 -> 9.0 ms mean, race badge 40 -> 24 s. Pixel variants need learned
state profiles. Tools `scripts/diag/disc_shader_*.py`. See progress-gt5.md.

Shaders, 0.6.3 seeding (2026-12-17, runtime backend, all off). The driver
keeps each compiled shader stage: one throwaway pipeline per new pixel or
vertex shader (generic other stage, fixed state) makes its real pipelines
0.6-0.8 ms instead of 55-120 ms (diagnostic `RSX_PSO_SEED=2|4`,
`RSX_PSO_SEED_AB=1`). Seeding when the DXBC is ready (`RSX_PSO_SEED_EARLY=1`)
and the same-shader gate (`RSX_PSO_SEED_GATE=1`) measured no gain: the real
builds are queued then too, and the race start is CPU-bound and paced by new
content. Seeds must come before the draws (loading, disc). See
progress-gt5.md.

Shaders, 0.6.3 step 5 (2026-12-16, runtime backend). Repeat loads compile
only new content (load 3: 98 new programs, 0.9 s race badge). Driver builds
are about 50-90 s of builder time per cold load, mostly first builds of new
shaders. More builders, no race compile cap and normal race priority did not
drain the race-start queue faster. The replay's pending-draw cost fell
instead:
- interpreter encode cache (hashed, skips patched constants;
  `RSX_SHADER_INTERP_ENC_HASH=0`, `_ENC_CODE_ONLY=0` old);
- pending memo (`RSX_PSO_PENDING_MEMO=0` off).
Diagnostics: `RSX_PSO_LOOKUP_PROF=1`, `RSX_PSO_DRVLOG=1`. See
progress-gt5.md.

Shaders, 0.6.3 step 4 (2026-12-16, runtime backend). Units 4-15 always
apply the per-draw texel scale (1.0 for normal textures;
`RSX_FP_DYN_SCALE=0` old), and every unit's sampler comes from `b6` and a
sampler table (`RSX_FP_DYN_SAMPLERS=2`; `=1` step 3, `=0` static bank).
Cold Monza: 1.05 pixel texts per program (1.54 at step 2), GPU time and FPS
unchanged. What is left is driver pipelines per output state. See
progress-gt5.md.

Shaders, 0.6.3 step 3 (2026-12-16, runtime backend). Shadow compare,
border addressing and the sampler of a program's shadow-capable units
(projective `TXP` units plus learned ones, `warmup-v1/fp-dyn-units-v1.txt`)
are per-draw root constants (`b6`) and a sampler table, not baked texts
(`RSX_FP_DYN_UNITS=0` old, `RSX_FP_DYN_SAMPLERS=0` static bank). Static
samplers cannot be indexed. Cold Monza: texts per program 1.54 -> 1.31,
race compiles 797 -> 548. Root signature changed: one full rebuild per
player. See progress-gt5.md.

Shaders, 0.6.3 step 2 (2026-12-16, runtime backend). GT5 ships its
interpreter pipeline classes (render-state numbers only,
`RSX_SHADER_INTERP_CLASSES_BUILTIN=1` from `src/main.cpp`): a first boot's
interpreter fallbacks fell from 2,122-8,450 to 5. Draws with a compiling
vertex shader are recorded too (`RSX_PSO_DEFER_VS=0` old), and idle menus
build missing race blobs (`RSX_PSO_BAKE=0` off). Two-tier compile
(`RSX_SHADER_TIER`) and the adaptive race cap (`RSX_SHADER_WORKERS_RACE=auto`)
measured no gain and stay off: DXC is cheap, driver pipeline builds are
the cost. Menu compiles are new content. See progress-gt5.md.

Shaders, 0.6.3 step 1 (2026-12-16, runtime backend). Draws whose pixel
shader is still compiling now keep their pipeline description and are
recorded when it finishes (`RSX_PSO_DEFER=0` old); vertex shaders compile
first (`RSX_SHADER_VS_FIRST=0` old); queued sources survive a restart
(`RSX_SHADER_JOURNAL`). Cold Monza load 2: 376 race pipelines built in the
race instead of 577; load 3 badge 2.9 s instead of 6.5. Menus still
compile 150-650 shaders every boot (open). See progress-gt5.md.

Opening movie stuck after a skip (2026-12-16, runtime cellVdec). With
`EndSeq` queued behind a full picture queue the decoder thread never
finished the sequence and the movie teardown's join chain waited for ever
(about 1 boot in 10 with vsync off on 0.6.2). It now drops the pictures
still to come after 200 ms (`VDEC_END_UNBLOCK=0` old). 40/40 boots clean.
See progress-gt5.md.

Indirect calls set LR (2026-12-16, #119; **re-lift both targets**). The
runtime lifter now stores the return address before `bctrl`, `blrl` and their
conditional forms, as `bl` does (`PPU_LIFT_ICALL_LR=0` at lift: old code). A
stale saved LR stopped 2.11's guest exception search at `func_00A3A984`
(`std::length_error` not delivered, exit code 1). Test
`scripts/test/ppu_icall_lr.py`. #82: F1 WHEEL MAP binds Gear 1-6/Reverse to
any device's button; `wheel.aux_devices` / `PS3_WHEEL_AUX` opens a named
gamepad-class shifter adapter. See progress-gt5.md.

Mouse in menus on 2.11 (2026-12-16). Vtable `0x016F34B0`; the pointer
block (+0x300..+0x33F) sits 4 bytes later than 01.04's, the drawn position
does not move (`render_context_shift` "4,0", `GT5P_RC_SHIFT`). Checked on
stock 2.11 (top menu, Course Maker's scrolling cards) and with the Master
Mod (its wider top menu, Online Race popup). See progress-gt5.md.

Mouse in menus (2026-12-16, default on, 01.04). `src/gt5p_mouse.cpp`
puts GT5's menu arrow under the PC cursor and steers the focus toward it
with injected D-pad taps. Clicks become Cross and Circle, and any pad or
keyboard button hands the arrow back. The arrow lives in `mRenderContextPS3`
(vtable `render_context_vtable`): +0x31C target, +0x300 focus rect. Keep
follow_cursor (+0x328) on, or the D-pad stops moving the focus. GT5's own
mouse data is read only by its poller (`PPU_GUARD_READ=1`). Switches:
`GT5P_MOUSE_POINTER=0` off (also F1), `GT5P_MOUSE_TEST`. See progress-gt5.md.

0.6.2 follow-up screens (2026-12-15, 01.04 Monza, nothing kept on). Stage
delay test (`RSX_STAGE_DELAY=<stage>:<us>`): 3 ms on replay costs 1.68 ms per
frame, on PPU delivery 1.20 ms, on the walker 0.35 ms. `GCM_2D_DRAIN_EFFECTS=1`
(opt-in) removes about 2 ms per frame of walker drain wait with no FPS change.
An SSE FP-identity compare and write-watch off were both no better or worse.
Boot-to-boot spread is about 8 FPS. See progress-gt5.md.

Walker vertex-cache & constant follow-ups (2026-12-13, all dropped). On top of
`RSX_TS_HASH=1` (runtime `4a3b4377`), three opt-in experiments failed Monza 01.04
OFF/ON/ON/OFF A/B and were reverted: `RSX_VC_COMPACT` (~0.1 ms/f, split FPS),
`RSX_VCB_RANGE` (-1.2 FPS both pairs), and `RSX_VC_WW` (verify exact, 0
mismatches in ~1M+ skips, ~70-88 harvests/f, walker CPU 12.44 to 12.02 ms/f,
but `GetWriteWatch` kernel contention added +0.28 to +0.42 ms/f off-CPU wait,
leaving 0-8 s wall flat 12.64 to 12.53 ms and crowded 5-7 s wall worse 14.17 to
14.54 ms). See progress-gt5.md.

Walker texture list (2026-12-13). `RSX_TS_HASH=1` (default off, runtime
`4a3b4377`) indexes the walker's distinct bound-texture list instead of a
linear scan per bound unit (about 9% of walker CPU). Same list, order and
cap (`scripts/test/rsx_ts_hash.py`). Monza 01.04 with packet state, CPU 11
walker, unpack and vec, two pairs: walker CPU 13.28 to 12.48 ms/frame,
crowded walker busy 15.0 to 14.4 ms, FPS 53.49 to 53.92, pacing mixed.
See progress-gt5.md.

W4 vertex/packing helpers (2026-12-13). Private `GT5P_W4_VEC` (default off):
`scripts/diag/w4_vec.py` copies b0196FF40 0xB800-0xD400 functions with exact
AVX2 fma/fms/fnms (double lanes) and byte shifts; control flow and hops unchanged.
960 captured states exact (`scripts/test/w4_vec.py`). Same-exe Monza 01.04 with
packet state, CPU 11 walker and unpack on: FPS 52.51 to 53.64, crowded W4 CPU
69.67 to 67.66 ms, both pairs; pacing mixed. Region merge (`w4_region.py`) was
slower. See progress-gt5.md.

Private W4 unpack (2026-12-13). With packet state and CPU 11 walker, AVX2
loops 96A0 and 9E10 improved Monza 01.04 in two pairs, 50.25 to 52.36 FPS,
crowded W4 CPU 72.19 to 68.91 ms/cycle. Private lift only, default off.
See scripts/diag/w4_unpack.py, scripts/test/w4_unpack.py and progress-gt5.md.
Check fresh PGO and rendered parity before adoption.

Crowded Monza 01.04 (2026-12-13). With packet state and CPU 11 walker,
car-only FMA cut W4 CPU from 71.75 to 63.73 ms/cycle, FPS mixed, rounding
differs. Keep opt-in. Native geometry alone did not help. Use
`scripts/diag/critpath.py <rec.csv> --window 5 7 --w4`. Fresh W4 profile
and run table in docs/progress-gt5.md. Both W4 and walker time matter.

Transient vertex uploads (2026-12-13). Keep `RSX_VRAW_BATCH` off. Moving
the upload copy to replay added about 0.43 ms/frame to early copy with
inconsistent walker CPU and FPS in two Monza 01.04 pairs without walker
affinity. Runtime `644e12ef`, test `scripts/test/rsx_vraw_batch.py`,
see docs/progress-gt5.md. Ring identity and bounds checks apply in both modes.

Walker CPU (2026-12-13). `GT5P_WALKER_CPUS=800` (default off) gives the walker
logical CPU 11 alone; lanes, replay and the process default CPU set avoid it. Monza 01.04,
4 base and 3 on boots: FPS 50.44 to 53.02, walker preemption 2.49 to 0.34 ms/frame. A whole
core cut walker CPU to about 11 ms but starved the lanes. W4 is now the limit: 71-75 ms of
lane CPU per frame with the field on screen, against 66.7 at 60 FPS. See progress-gt5.md.

Vertex shader lookup (2026-12-13). Keep `RSX_VP_REUSE` off. Exact program
reuse cut lookup by about 0.22 ms/frame with packet processing on in two
profiled Monza 01.04 pairs. Neither pair improved walker CPU or FPS.
Runtime `c93faa22`, test `scripts/test/rsx_vp_reuse.py`, see docs/progress-gt5.md.

RSX walker packet processing (2026-12-13). `RSX_PACKET_STATE=1` opts into
direct vertex/index setup and SIMD vertex program and constant updates
(runtime `31150f82`, test `scripts/test/rsx_packet_state.py`). Private 01.04
Monza OFF/ON/ON/OFF, walker CPU 14.26 to 12.97 ms/frame and FPS 49.00 to
50.72. SPU wait rose by 0.96 ms/frame, pacing mixed. Keep default off
pending release, 02.11 and low-core checks. See docs/progress-gt5.md.

W4 geometry and guarded index reuse (2026-12-13, 01.04 only). Keep
`GT5P_NATIVE_GEOMETRY` and `GT5P_W4_IX` off by default. The combined Monza
screen showed no throughput gain. IX mode 1 compares with the renderer,
mode 2 substitutes only matching u16 runs under exclusive slot access.
Keep live byte checks, guest writes and normal vertex fetch. See
`docs/w4-ix-consumer.md` and `scripts/diag/w4_geometry.py`.

Latest W4 draw record (2026-12-12): `GT5P_W4_DRAWREC` (default off, diagnostic, no bypass) builds a native record
per W4 `func_0001036C` publication and compares it with the renderer's decode at consumption (runtime `fb65547c`
callback `g_ps3_w4_drawrec`; `src/gt5p_w4_drawrec_core.h`, test `scripts/test/w4_drawrec.py`). Monza 2 s: 23.6% of
indexed draws match a W4 record with 0 field or byte mismatches. Those draws cost the backend 1.65 ms per frame, 0.76 of
it upload (armed). Ownership between publication and consumption is not proven. See progress-gt5.md, 2026-12-12.

Latest frame profile (2026-12-12): `scripts/diag/critpath.py` gives every ms of the Monza frame one cause from a
`GT5P_FRAMEREC=@RaceStart+10,8 GT5P_FRAMEREC_CPU=1` record (milestone-relative window, per-event thread CPU). The
frame is the walker: 16.2 of 19.4 ms is its own work (13.8 CPU, 2.35 preempted by ABOVE_NORMAL lanes and replay on
shared CPUs); gFKsE 1.8, W4 0.4, W6/W5/replay/GPU off the path. `GT5P_WALKER_PRIO=highest` moved the preemption onto
W4's lanes: no gain established, off. Work on walker CPU first. See progress-gt5.md, 2026-12-12.

Latest walk destinations (2026-12-04, m146): the live Monza opening's ~5,000 NV308A transfers per frame are
fragment-program inline-constant patches. 91-96% of words land on constant slots that draws visit, and the surface
base is the program itself (~540 programs/s). 65-79% of the words store the value already in place, and no foreign
write was seen. Address-level only: not proof that values are consumed or that stores can be skipped. W6 side lists
are a candidate producer (offline match), not measured. No material safe skip is established; the synthetic skip
scenario is not a live ceiling or a bound on a native producer-to-draw route. No prototype. Observer
`GT5P_FKOBS` (private); see progress-gt5.md m146.

Latest walk identity (2026-12-03, m145): the live Monza opening's subchannel 1-7 load is about 5,000 NV308A
inline image transfers per frame (subch 5: point/size, then 4 colour words written to guest memory) plus their
NV3062 surface setups (subch 3), all through the walker's general per-word body. These are guest-memory effects,
not shown redundant. Offline, the production walker costs 75 ns per transfer in a hot cache (about 0.4 ms/f; dispatch
estimate about 0.35 ms/f under synthetic conditions), far below m144's live 2.71 ms upper bound; the gap is unmeasured.
That estimate is not a demonstrated live ceiling (addresses, cache ownership and the writes-only pass differ).
No prototype. m144's "37,410 packets/f" are attempted words plus burst peeks.
Counter observer `GT5P_SUBHIST` (private); see
progress-gt5.md m145.

Latest walk accounting (2026-12-03, m144): with a controlled cache (seed copies per arm), the live Monza
opening's command layer splits into small classes (0.04-0.09 us per scope entry). The largest specific method class is
subchannel 1-7 traffic on the walker's general per-word body. It costs 2.71 ms/f at guest 2-12 s with about 37,000
counter entries per frame (attempted words plus rejected burst peeks, not packets); that is an upper bound including
observer cost. m145 identifies the traffic above; redundancy remains unestablished. No prototype. The observer
inflates the walk by 7-11%. m143c's cold c1 confounds its perturbation comparison. Critical-path status unknown.
See progress-gt5.md m144.

Latest walk accounting (2026-12-03, m143c): the live Monza opening's walk (13.3 ms/frame) is about half indexed-draw
recording at a flat 2.6 us per draw and half residual command interpretation (6.8 ms), conserved against the frame log
(within 0.5%). Walks per frame rise 7.5 -> 48 (producer-fed parks). No single redundant >=1 ms block was found, and
the residual is unsplit. Private observer `GT5P_WALKACCT_BUILD`; see progress-gt5.md m143.

Latest opening profile (2026-12-03, m140/m141): live Monza guest 2-12 s costs about 3.3 cores more than 22-32 s:
W4 +2.1 cores, W6 one lane at 0.91 core (about 18 ms per 20 ms frame) against 0.5, walker/replay +0.3 each,
PPU flat. Walker extra = draw count (about 2,290 against 1,190 indexed draws per frame, ~2.8 us each). Shipped
`SPU_IB_DIRECT` showed no qualifying W6 hop reduction (failed screening gate, no screen); it halves W4 hops without a
measurable CPU saving. m142 offline audit (`scripts/diag/w6_ibd_audit.py`): W6's computed targets are almost never in
the rewrite's case lists (target-set miss); no material live saving or transferable per-hop bound was established,
so the direction is stopped. The 0.17-0.47 ms/frame scenario is an assumption-based screening estimate, not a ceiling.
Tools: `scripts/diag/thread_poll.ps1`, `scripts/diag/opening_read.py`, `cwake_live.py --profile-arm`.

Latest live diagnosis (2026-12-03, m139): in the live Monza race `9qstY` enters the W2 job-list wait about
1,019 times/s but never spins: every wait is over at its first check (zero spin-helper calls; no thread takes
the unpatched `C3508C` loop copy), and its callers differ from the replay's. The completion wake has no live
target. Private observer `GT5P_SPINOBS_BUILD` (default off); see `docs/cwake-prototype.md` m139.

Latest live check (2026-12-03, m138): the private replay-targeted completion wake did not bind or signal in
the live Monza ON run. Race/recorder/gates were clean, but the set stopped on scope validity; no live gain.
Hook is timer-tier-only, so different caller versus wait finishing earlier remains unknown. Preserve
`scratch/pv/m136-*`, `m137-*`, `m138-*`; read the live-check section in `docs/cwake-prototype.md`. Do not widen
guards or enable defaults from the replay-only result.

Latest performance checkpoint (2026-12-03, m135): root ran the user's requested bounded replay test with the
repaired `124ce45` harness. Four valid private completion-wake OFF/ON/ON/OFF arms meet the promising-screen
clock/CPU rules; presented FPS and pacing are mixed. No production/default change or confirmation campaign.
Read `docs/cwake-prototype.md` m135 and preserve `scratch/pv/m135-*` evidence before continuing.

Context for AI agents working in this repository. Read this before touching the
pipeline; the README describes the upstream port, and this file describes what
this fork is doing differently.

Paths that belong to one machine (the game dump, RPCS3, Ghidra) are kept out of
this file. They live in `AGENTS.local.md`, which is gitignored; read it if it
exists, and create it on a new machine.

## What this repo is

A static recompilation of Gran Turismo 5 Prologue (PS3) to native Windows x86-64,
built on [ps3recomp](https://github.com/sp00nznet/ps3recomp). The game's PowerPC
executable is lifted to C, compiled with clang-cl, and linked against the
ps3recomp runtime, which stands in for the PS3 operating system.

- `origin` is the working fork, `mathewdouglas/Project-Tourline-5`.
- `upstream` is `sp00nznet/GT5P`.

Upstream status is pre-alpha: it boots, loads 116 assets from the game's packed
filesystem, and then the main thread parks in a wait. It has never drawn a frame.
See [README.md](../README.md), [ROADMAP.md](../ROADMAP.md) and
[docs/progress.md](progress.md).

## The goal of this fork

Upstream targets one build only: **NPUA80075 v02.00**, the US PSN release.

The copy available here is **BCUS98158, version 3**, the US disc release. It is a
different build, so the upstream pipeline does not apply to it unchanged. The
work in this fork is to reverse engineer the disc build far enough to re-derive
everything the pipeline hard-codes for v02.00, then get it to at least the same
boot milestone upstream reaches.

Treat every statement about BCUS98158 as a hypothesis unless it appears under
"Measured on the disc build" below.

## Current GT5 continuation (2026-11-11, GT5 Phase 40)

This branch targets **Gran Turismo 5 BCUS98114-v104**. The Prologue history
below is retained as evidence. Read [docs/progress-gt5.md](progress-gt5.md)
and [docs/prologue-sync-review.md](prologue-sync-review.md) first.

The default runtime is now the isolated `../ps3recomp-tourline5`, pinned by
`config/ps3recomp.json` to 5244db9 plus this branch's compatibility patch.
Run `.venv\Scripts\python scripts/setup_runtime.py` to create it, or `--check`
to verify it. `PS3RECOMP_DIR` overrides build, lift and test paths. The shared
`../ps3recomp-gt5p-master` was left untouched; its older references below are
historical. Refresh `patches/ps3recomp-5244db9-local.patch` from the isolated
runtime after changes, preserving raw bytes, and verify clean application.
Do not substitute Prologue's v0.18 patch: it lacks GT5-specific runtime fixes.

Selected shared changes through Tourline Prologue v0.2.5 (`7d0ab12`) are
ported. Native control-assignment and opening-option hooks still need GT5
measurements; never copy their Prologue addresses. New controls and feedback
options are neutral/off by default. Existing explicit preload-off settings
are preserved. All rollbacks and validation are in the review document.

DXC is the default compiler since release 0.1.0 (F1 SHADERS, or
`RSX_SHADER_COMPILER=fxc` for rollback). Fetch its pinned DLL pair with `scripts/get_dxc.py`
and rebuild. Synthetic differences remain documented. DXC stores
all compiler-dependent caches under `dxc-1.8.2502-sm60-v1/`; do not move old FXC
recipes into it. See [docs/dxc.md](dxc.md) and Phase 34 for the synthetic
differences, live checks and offline preparation contract.

**2.11 update executable (bring-up, `feat/gt5-v211`).** Plan and inventory in
[docs/plan-gt5-v211.md](plan-gt5-v211.md). The second target
`BCUS98114-v211` reaches the animated menu. 2.11 exactly (the last content
update; 2.17 is refused). One launcher and one ZIP carry both engines; owned
DLC offline support remains acceptance work. Private 2.11 inputs are present.
Never upgrade the 01.04 RPCS3 install in place or carry v104 addresses across.

**0.3.5 draw-prep (`perf/v0.3.5-draw-prep`, 2026-11-30).** `RSX_IX_FAST` (`libs/video/rsx_ix_fast.h`,
`libs/video/rsx_d3d12_backend.c`, **default ON**, `=0` rollback; test `scripts/test/rsx_ix_fast.py`
compiles actual production upload/finish/write routines with a hand-copied `commit_draw` helper omitting
`FR->ix_slot_*` metadata/merge eligibility, 8-stage mixed sequence + 160 SIMD edge cases bit-exact on
final buffer/state, live `RSX_CMD_CHECK=1` `0` reports): fuses SSE4.1 BE index decode + bias + min/max
and defers `vb` subtraction into 128-bit WC stores in `ix_write_range()`. Genuine uninstrumented 2-pair
Monza A/B (`m93-uninst-*`, `54D07CA1...` 6-run PGO `0` stale hashes, via fixed `gt5boot.ps1` `639589e`,
`0` `[drawprof]`/`[replayprof]`/`[present-prof]`): **2/2 pairs** better on FPS (`50.15 -> 51.10`, weaker
second OFF run drives much of the mean), walk wall (`12.87 -> 12.27 ms/f`), walk CPU (`12.46 -> 11.98 ms/f`,
`-3.9%`), `present` (`64.28% -> 62.05%`), direct process CPU/actual frames (`~133.77 -> 130.11 ms/f`),
and late (`33.85% -> 29.55%`); max frame time was slightly higher in pair A. Earlier `m90`/`m91`/`m92`
runs before `639589e` were symmetrically instrumented due to `=0` enabling presence-checked profilers.
Experimental `RSX_VCB_WB` is now **default ON** (`=0` rollback, temporary `RSX_VCB_PROF` removed;
`scripts/test/rsx_vcb_wb.py` compiles actual production `vp_record_cb` with `-msse4.1 -ffp-contract=off
-fno-strict-aliasing`, 12-draw bit-exact parity including null `dr`, absent `b1`, partial-range fallback,
and ultrawide; stubs unrelated fragment-constant/remap helpers and covers CPU prep only): eliminates
uncached WC upload-buffer reads (`expansion[0]`, `c[0..15]`, `vpx` jitter, `mvt` unjitter) by preparing
`b1`/`vpx` in WB locals and classifying garbage projection from CPU `rsx_state` on the normal full-bank
path. Consolidated source-fit 6-run PGO (`9B0A3BEF...`, `build_pgo_use\gt5.exe` `37A03222...`, `0` stale
hashes) combined same-exe A/B (BOTH OFF vs BOTH ON, `0` profilers): Monza 2 pairs (`m96-comb-*`) cut
walk CPU `11.83 -> 10.93 ms/f` (`-0.90 ms/f`, `-7.6%`, 2/2) and `present` CPU `11.95 -> 11.10 ms/f`
(`-7.1%`, 2/2), FPS `51.50 -> 52.15` (2/2), exact process CPU split 1/2 (`128.74 -> 127.83 ms/f`);
capped HSR 1 pair (`m96-hsr-*`) cut walk CPU `7.34 -> 6.61 ms/f` (`-9.9%`) and `present` `7.41 -> 6.77
ms/f` (`-8.6%`), exact process CPU `94.57 -> 95.61 ms/f`. On 4c/4t (`GT5P_CPU_MASK=55`), **2 of 2 matched
pairs** (`m96-55-0a/1a` `27.8 -> 22.4 FPS`, and reverse-order HUD-clock pair `m97-55-1c/0c` `28.1 -> 26.1
FPS`, HUD clock `0.7335x -> 0.7018x`, exact proc CPU/f `133.81 -> 145.93 ms/f`; `m97-55-1b` stalled at
opening movie before indexed draws) were adverse despite lower `walk`/`present` CPU/f — kept as an
**unresolved adverse/contradictory 4c/4t result** (no all-topology default-on claim). Both-target visual
smokes (`RSX_CMD_CHECK=1`, real GPU backbuffer `CELLMARK_DUMP`): 01.04 (`37A03222...`) & 02.11
(`0E507061...`) both `0` `CMD_CHECK`, `0` `PSO FAIL`, clean 3D race frames. `RSX_VRAW_DIRECT` was
**rejected & dropped** from production runtime. Refreshed Monza `framerec.py` capture (`m97-frec-race`,
`195` cycles) matched `w4 img51` (`b0196FF40`) `pc 0x04170` as the immediate covering PUT for `99.6%`
of matched walker stalls. This does not exclude upstream W6/W5 release dependencies or prove W4 compute
causes the waits. The `36.50`/`18.29 ms/cyc` lane-run sums are wall intervals, not CPU accounting.
Sequence-linked causal decomposition of `m97-frec-race.csv` showed **`3.61 ms/cyc` (`78.5%`)** of W4-covered
walker wait (`5.54` late vs `1.66` normal, `95.8%` of the late-frame spike) occurs **before W4 is released**
(`gFKsE/w1 -> w6 -> w5 -> w4`, exact split unknown), while W4 in-flight exec wait is `0.72 ms/cyc`.
[docs/v035-scene-producer-contract.md](v035-scene-producer-contract.md) now documents the concrete
`b0196FF40` `func_0001036C` publication-boundary contract (`scripts/diag/framerec.py --w4-decomp`
reproduces the decomposition with matched/ambiguous/unmatched counts). Diagnostic-only
`GT5P_W4_PUB_SHADOW=<start_s>,<len_s>` (default OFF, 01.04 only; `src/gt5p_w4_pub_shadow_core.h`,
`src/gt5p_w4_pub_shadow.cpp`, runtime `5f27d1d9`, test `scripts/test/w4_pub_shadow.py` 10/10 PASS)
captures pre-copy LS snapshots at `0x4128`/`0x4170` into a bounded `<=128 MiB` append-only CPU arena
and verifies WB walker bytes (`s_vraw_mirror` / index decode): Monza `500 ms` (`84.93/99.69 MiB`, `0`
drops, `12,902` uniquely matched draws, `8.24 MiB` idx + `65.68 MiB` vtx `0` mismatches, `7.15 MiB`
cache-hit unobserved) and HSR `351 ms` (`RSX_CMD_CHECK=1`, `0` `CMD_CHECK`, `0` `PSO FAIL`, `0`
mismatches). Relinked `build\gt5.exe` (`244546A4...`) verified `933dfa9` `<=4`-CPU defaults (`0/0`
default, `1/1` override). The m97 pair is the only new low-core HUD-clock
comparison; m96 measured FPS/CPU only. Following coordinator review, GT5 startup now defaults both
renderer switches OFF for process affinity masks containing at most four logical CPUs; explicit
values still override. Desktop runtime defaults remain ON. Rebuild to use this startup policy.
See `progress-gt5.md`.

Coordinator audit after `a2c485b`: `--w4-decomp` uses the latest preceding ready event,
not a release token consumed by dispatch; the quoted upstream source shares and before-release
proportions are candidate associations. The publication observer also supplies candidate matches:
it re-reads commands and index source bytes after decode; vertex WB copies are observed directly.
Repeated comparisons plus unobserved cache-hit bytes do not establish unique publication coverage
(the approximately 97% claim is withdrawn). Keep the observer default OFF; no consumer bypass is
approved. The 12-case core suite passes, but its concurrent test joins before disarm and does not
exercise production close-during-callback/timeout. The next investigation targets upstream item
identity rather than a broad W4 rewrite. See the newest diagnostic audit in `docs/progress-gt5.md`.

**Chain-recorder audit (2026-12-01).** `GT5P_CHAIN_REC` remains default OFF.
The m99 full-chain claim is withdrawn: all 56,124 publication P records have active slot
0xFFFF and zero job identifiers. The old analyzer guessed a later completion J instead;
it now rejects invalid P identities (zero full item associations on the saved capture).
Legacy E observes a manager claim-cursor advance, not producer enqueue. A/C are progress
occupancy WALL intervals, not compute CPU. Dependency d samples precede the actual atomic
retry loop and do not establish committed decrements. W6 activity is a promising lead,
not proof of a particular upstream dependency or a non-DMA hotspot. Native helper hits
with no fallbacks do not establish zero observer overhead or zero DMA/coherence cost.
See the newest coordinator audit in `docs/progress-gt5.md`; validate active-job token,
queue semantics and observer effect before optimizing. Core-buffer and analyzer-gate tests
are in `scripts/test/chainrec.py`. No consumer bypass is authorized.

**`GT5P_CHAIN_REC` v2 active-body token repair (2026-12-01).** Default OFF, 01.04 only
(`src/gt5p_chainrec_core.h`, `src/gt5p_chainrec.cpp`, runtime `42884383` adding
`spu_coh_unwatch_line` for disarm cleanup; fresh-apply raw byte identity `5/5 PASS`).
Active body slot is LS `0x12E0` (set at `wwsjob 0x31B0`, moved to `0x12F0` after return at
`0x3298`); `CtxBodyTable` (keyed by `spu_context*`) mints monotonic `tok` across `s/P/e/J`
and links post-`PUTLLC` committed `1->0` dep releases (`c` at `0x3820` with `lr==0x25E8`,
cleared at `0x25E8`). Scoped by default to `W4+W5` (`wid_mask=0x30`, 2 watched lines),
zero arbitrary guest EA reads, explicit `slot_gen` invalidation on list/epoch/`>64` reset.
`m100-preflight` (`400 ms` Monza, `build\gt5.exe` `73E69819...`): `PREFLIGHT: PASS`
(`valid=11,379`, `INVALID=0`, `window_edge=4`, `id_mismatch=0`, `order_viol=0`, `dropped=0`,
`0` W6 bails), `252/252` covering PUTs bound to verified W4 body tokens, `13/13` committed
`W5->W4` dep releases (`0x01AC1080` / `0x01AC1400`) linked to exact completing `W5` body
tokens. `W6->W5` item identity and W6 function-level costs remain unmeasured; matched
unarmed control (`m100-unarmed`) keeps observer overhead unexcluded. See `progress-gt5.md`.

**W6 review qualification (2026-12-01).** The m101 profile below is a locator with
over half of samples unprinted/unclassified, not proof of a flat complete body or
a measured 0.9-1.5 ms/frame saving. See the newest coordinator decision in
`docs/progress-gt5.md`. Only a default-off small-copy experiment is approved;
no overlay bypass, reservation-check change or lock striping. The updated
`lanecomp.py` includes omitted buckets in its denominator explicitly.

**Native W6 parked after payoff review (2026-12-02).** Preserve the offline code, tests, fixtures and evidence. No further input-class expansion, live activation or new coverage campaign at this checkpoint. No game-level gain is demonstrated; current live acceptance and complete-operation cost are unmeasured. Any reopening must establish acceptance/cost before more implementation. See `docs/v035-scene-producer-contract.md`, "what it is worth".

**Native W6 Milestone 4, offline (2026-12-02).** `src/gt5p_native_w6.cpp` also takes the node-list depth pass
(`0x0453`), alpha-tested and opaque, with the matrix cache decoded (10 of 42 fixtures eligible). Not built, no switch, never
live; Milestone 3's live contracts stay open. Earlier errors found and fixed: cull switch at header `+0x5C`, texture byte 9,
surface words, line-cache way numbers, half-float surfaces, MFC tag after a node's last draw. Submesh records are read where the
body reads them (third step); other model records are still read once. **Continuation (offline, `trk_05`):** a native prefix can resume the
lifted pass at `0x157E0` between list entries (`gt5p_native_w6_pass_handoff`, `scripts/test/native_w6_cont.py`, `native_w6_runtime.py --handoff 74`); a late
unsupported submesh record resumes inside its entry at `0x11F40` and a changed list index at `0x15334`, a late unsupported material record at `0x17DA8` and texture record at `0xF4A0`, each with the bytes of its one read (`native_w6_mid.py`, `native_w6_index.py`, `native_w6_material.py`, `native_w6_texture.py`, `scripts/diag/w6_live.py`). Never decide from bytes that are not the ones used: look-ahead was retired for that. The job's own stall-and-notify is delivered exactly at all three entries
(`native_w6_irq.py`), but a lifted take inside one operation (`22040`) has no boundary. Offline only; general IRQ, other read-once classes and concurrency stay open. Test: `scripts/test/native_w6.py <fixtures> --planted`. See Milestone 4 in
[docs/v035-scene-producer-contract.md](v035-scene-producer-contract.md).

**Completion wake prototype (m132, 2026-12-03): offline only, awaiting root.** See
[docs/cwake-prototype.md](cwake-prototype.md).
- **What it is:** `9qstY`'s timer step can also end on the W2 header commit. Private build only:
  `scripts/diag/cwake_build.py`, compiled with `GT5P_CWAKE_BUILD` (never in CMake) and switched on with
  `GT5P_CWAKE=1`.
- **Scope, all required, else the original step:** `GT5P_CWAKE_THREAD`, `_CALLER` and `_WID`.
- **Guarantees:** the timer is always armed, and the guest predicate decides completion.
- **Tests:** `scripts/test/cwake.py` (40 checks).
- **Not run in the game; no performance claim.**
- **Live screen (2026-12-03): invalid at its first run, stopped.** On the review exe `72A5A465...`, the off arm's
  scripted replay route diverged after GT Life ("Replay details were not reached"). There was no crash, and the
  ON arms never ran. See the last section of docs/cwake-prototype.md.
- **Route diagnosis (m133):** two menu-only runs did not find the cause (one dropped DOWN does not reproduce it),
  so no screen was run. An earlier input-merge guess was wrong: the replay route sets `PAD_HOLD_MERGE=0`.
- **Hardened route (m134):** after GT Life the route's steps are acknowledged PAD_FILE commands (`Send-GT5PadCommand`).
  Its one validation failed closed at the first command: the guard treated `gt5boot`'s CRLF initialisation as a
  pending command. Fixed; the fresh validation `m134-v1` passed (pinned replay shown,
  one Select). The screen f0/n1/n2/f3 is **invalid**: n1's CPU window ends 1 ms past its clock log, and f3's POST
  host CPU was 18.5%. ON bound and signalled (about 98-99% of steps ended by event). No classification.

**Job-list wait of `9qstY` (m131, 2026-12-03): one W2 job per wait, mostly after the job's commit.**
- **Live result** (p1, replay about 12.0-14.1 s): every wait is for one `Wws_Job/ElemSetUpdate` job (W2 header
  `0x4024E080`, descriptor `0x422493C0`; body image unknown).
  - 911 waits per second, 59.6% of `9qstY`'s wall time.
  - Medians: 15 us unclaimed, 68 us in flight, 448 us from the commit to the recorder's probe read. That read is not
    the guest's observation.
  - The 100 us timer step lasts about 520 us.
- **Next target:** none under the predeclared rule. A commit-driven wake for this poll is a candidate awaiting root.
  Observer effect not excluded.
- **Runs are gated on free commit of at least 8 GiB** (`scratch/pv/m131-run.ps1`).

**Earlier m131 state (superseded by the live result above):**
- **The wait.** `func_00C350C0` is the spin-patched loop of the wait at `0x00C3503C`. It exits when
  `min(row +2..+0xE) >= target`, with `row = *(queue+0x80) + 0x40 + 16*q`: the WWS claim cursor and the per-SPU
  in-flight markers.
- **Recorder.** Default off, private build only (`scripts/diag/jobwait_build.py`):
  - `src/gt5p_jobwait.cpp`, not in CMake;
  - a hook in `src/gt5p_spin.cpp` under `GT5P_JOBWAIT_HOOK`, never defined in CMake.

  Analyzer `scripts/diag/jobwait_read.py`; tests `jobwait.py` and `jobwait_read.py`.
- **Discovery run.** It crashed during the opening movie before arming. The host's free commit was 3.3 GB of 65 GB.
  No rerun.
- See docs/diagnosis-m128.md section 8.

**Lock-line cost on a quiet host (m130, 2026-12-03).** A default-off probe (`patches/experiments/lockline-prof/`,
`src/gt5p_llprof.cpp`, neither built nor in the production patch) measured replay 12-15 s on a private relink.
- **Probe cost reading:** contended-path CPU bracket about 0.21 cores (2.7% of process CPU), including probe
  work; not strict production wait-CPU bounds. Lock busy about 13% under the probe.
- **Holders:** `spu_wrch` holds 70% of the time in about 100 ns sections. Ready-count stores hold 15% in 3 us
  sections, and condition-variable wakes run under the lock.
- **Decision:** no intervention passes the predeclared bar; the Phase 42 sleep fallback is kept (tested armed and
  unarmed). Wake-after-unlock has a context-lifetime hazard; no CPU-saving ceiling follows from the
  first-holder wait-wall share. See docs/diagnosis-m128.md section 7.

**Priority screen of `9qstY` (m129, 2026-12-02): inconclusive.** A predeclared within-run test (private relink, not
release performance) set only `9qstY` to Windows NORMAL in alternate replay clips. Normal was faster in 7 of 10
same-clip comparisons, mean +0.049 clock/wall, against an across-boot no-op spread of 0.083: inconclusive, and no
follow-up campaign. The hook and controller are diagnostic and default off: `patches/experiments/prio-screen/`, and
`src/gt5p_prio_screen.cpp`, which is not in CMake. Neither is part of the production patch or the build. See
docs/diagnosis-m128.md section 6.

**Replay OS trace analysed (m128 step 3/4, reader v2, 2026-12-02).** `scripts/diag/etw_m128.py` reads window-only xperf
dumps of `m128-etw2` (never the whole ETL; test `scripts/test/etw_m128.py`).
- **What it checks:** exe, map and trace agree, functions come from exact `.pdata` extents, stacks are xperf's or
  resolved in log order, and thread identity comes from the run log. v1's stack figures are superseded.
- **The run was heavily perturbed** (clock 0.574 against 0.78-0.94, busy host): read it as this run's paths, not
  quiet-control magnitudes.
- **`9qstY` (host 98204):** 26% running, 44% ready without a CPU, about 40% in the timer-polled job-list wait
  `func_00C350C0`.
- **`g_lockline` spin:** about 0.5 core.
- **GPU execution time:** not in the trace.
- **Proposed, not built:** a within-run alternating priority test of `9qstY` alone. See docs/diagnosis-m128.md
  sections 4-5.

**Provisional replay diagnosis (m128, 2026-12-02).** On a clean source-fit PGO candidate (`D:\pt5-pgo128`,
`GT5P_PGO_STAGE`) the replay clock is unstable run to run (0.73-0.90), with roughly steady FPS except one outlier.
This does not prove discarded simulation steps or absence of dropped frames. The simulation thread `9qstY` is runnable-without-CPU in 28-36% of coarse observations (outside sampler `scripts/diag/os_state.exe`,
not an elapsed ready-time measurement or event trace); taking CPUs 2-5 from the other threads made playback worse. Step 4 remains provisional, not a completed limiting-chain diagnosis. An elevated WPR trace is still owed
(`scripts/diag/etw_capture.ps1`, needs the user's administrator shell). Do not read replay differences under 0.15 clock
as effects. See [docs/diagnosis-m128.md](diagnosis-m128.md).

**`PS3_HOST_AVOID_PPU` repaired, W6 re-entry still parked (2026-12-02).** Opt-in (`=1`; unset, empty or `0` off): the present thread and all SPURS pool lanes stay off the guest PPU threads' CPUs; `cellSpurs.c` composes every lane affinity change with `g_spurs_lane_allowed_mask`
(published by `gt5p_present.cpp` before lanes start). Test `host_avoid_ppu.py`; live masks `scripts/diag/lane_affinity.py watch|read`. The present-replay, sound-chain, kernel and renderer threads are not covered. W6 re-entry retried with it on the saved replay (`docs/replay-benchmark.md`):
clock lower in both pairs, CPU per simulated second higher in all; do not enable. See [docs/w6-scheduling-reentry.md](w6-scheduling-reentry.md).

**VRR / allow tearing (2026-12-02, opt-in, default off).** `video.vrr` / `RSX_VRR=1` (strict), restart: `libs/video/rsx_vrr.h` and `swap_present()` in the D3D12 backend; frames with generated frames keep the plain path; a refused tearing Present falls back once for the session (`RSX_FAIL_TEST=tearing[:frame]` tests it). It cannot tell whether a monitor runs VRR, which was not established here. Tests: `scripts/test/vrr_policy.py [--device]`. Short live checks on both engines; see [docs/plan-vrr.md](plan-vrr.md).

**02.11 PGO build (2026-12-02, measured, not default, not released).** `scripts/pgo/pgo.py` follows the checkout's target: any
target but 01.04 uses `scratch/pgo/<target>/`, `build_pgo_{gen,use}_<target>/`, its own exe, the pinned ELF, and a
profile record (`<profile>.json`) that `use` and `clean_build.py` check; 01.04 paths are unchanged (`scripts/test/pgo_target.py`).
Monza A B B A against the non-PGO control of the same tree: 29.0 -> 32.7 FPS, CPU/frame -15.5%, race clock kept; car list +5% FPS.
Opponents are random each boot on 2.11. `scripts/diag/ext_clock.cpp`/`.py` read the race clock (2.11 `0x422F16BC`, this
build's Arcade races only) and CPU from outside. Use 2 compile jobs on 16 GB. See [docs/pgo.md](pgo.md).

**W6 re-entry, one extra lane (2026-12-01): failed its pilot, parked.** `GT5P_W6_REENTER_MAX_EXTRA` (default 1, only
with the still-off `GT5P_W6_REENTER`) caps newly taken lanes per pass, not total W6 concurrency (peak overlap still
4). First 10 s at Monza: race clock 0.992 OFF, 0.952 ON, CPU per simulated second +8.7% on the same endpoints.
Recorder for aligned CPU/clock/frame windows: `scripts/diag/clock_rec.py windows`. Next recommended: isolated
02.11 PGO, not more scheduler tuning. See [docs/w6-scheduling-reentry.md](w6-scheduling-reentry.md).

**W6 re-entry race clock (2026-12-01).** The clock loss is real (first 10 s 0.991-0.997 OFF, 0.947-0.983 ON, four
pairs) and is starvation of the simulation thread `9qstY`: same work, ready 19% to 38% of the time, guest CPUs 16%
to 4% idle; vblanks and timers are fine (`scripts/diag/clock_rec.py`, race clock word `0x421850BC` on this route
only). A lane-placement mitigation failed and was removed. Keep `GT5P_W6_REENTER` off; see
[docs/w6-scheduling-reentry.md](w6-scheduling-reentry.md).

**W6 re-entry prototype (2026-12-01, default OFF).** `GT5P_W6_REENTER=1` (01.04, exact W6 registration;
`libs/spurs/spurs_w6_reentry.h`): a committed ready store may wake pruned eligible lanes once per pass. Tests
`w6_reentry.py`, `w6_wws_multilane.py` pass; one functional run clean. Monza non-PGO 2 pairs: +2.8/+2.0 FPS, late
-7.7/-7.4 points, busiest lane 18 -> 10 ms, but process CPU +1.8/+5.0% a frame and the **race clock about 2% slower
in both pairs (unexplained)**. Do not enable or widen it before that is understood. See
[docs/w6-scheduling-reentry.md](w6-scheduling-reentry.md).

**W6 re-entry diagnostic checkpoint (2026-12-01).** Supersedes the read-only audit
below: [docs/w6-scheduling-reentry.md](w6-scheduling-reentry.md). Default-off private
two-unit relink, one rendered Monza window plus matched unarmed control (`m111-*`),
no scheduler override. Actual W6 priorities are `07 07 07 07 07 07 00 00`, max 4,
ready 8; 144/192 dispatches select lane 0, but jobs also launch on lanes 1-3.
591 committed claims in 31 complete passes follow failed joins while other
priority-eligible lanes remain pruned. Barrier/zero-entry exits are separate;
this confirms host re-entry exclusion, not independent effects or a saving.
Recorder tests pass, zero drops/quiesce waits; snapshots are not globally atomic.
Next fix design initializes excluded arguments and coalesces ready notifications
with at most one W6 expansion burst per pass, preserving guest bounds, join_lock,
remaining and exactly-once wake/teardown. Design only: stop for coordinator review.
Partial M4 and the actual-pass-argument oracle qualification remain preserved.
Production runtime/reference exe/map/profile/patch unchanged; no PGO/02.11/VRR.

**W6 audit checkpoint / native expansion paused (2026-12-01).** Current direction is
the bounded read-only concurrency audit in [docs/w6-concurrency-audit.md](w6-concurrency-audit.md).
W6 registers min/max contention 1/4, ready 8; the saved chain window has 108 one-lane
dispatches and one four-lane empty pass, with 835 bodies on lane 0. Host pruning and
joins restricted to selected lanes are a re-entry lead, not proof of guest-intended
parallelism or independent publications. Actual W6 priority bytes and complete WWS
ordering remain unproved. No global `SPURS_FORCE_SPUS`, concurrency override, live native
hook or new build campaign. Partial M4 schema/expression work is preserved offline;
no track fixture newly eligible. Mutation helpers now target actual pass-entry r3
instead of previous-job initial LS `0xC40`; corrected suite passes, earlier targeted
mutation counts need that qualification. See newest progress entry. Separate 02.11
PGO and optional VRR are inventoried only. Stop at the coordinator checkpoint.

**Native scene-processing Milestone 3 — offline integration candidate (2026-12-01).** Supersedes M2's
parity wording. Boundary: pass function LS `0x5158` of `b0173BF00` (returns to `0x42FC`); lifted setup,
finish and manager stay. Lock-line commands ignore tags (the traced tag is the last `MFC_TagID` write, now
modelled). `scripts/test/native_w6.py` finds 0 wrong (78,535 exact + 5,780 declined mutations; terminal cases
apart); `native_w6_runtime.py` runs `src/gt5p_native_w6_adapter.cpp` on the real runtime and manager (10/10).
Pass 207.9 -> 38.8 us median offline. Live coverage, observation only (`scripts/diag/w6_cov.py`): **1.9% of
W6 body time**; 96.3% declines at the model expression/animation tables, so no live substitution and no speed-up
claim. Interrupts arriving mid-pass, post-effect errors and real concurrency remain open contracts.

**Native scene-processing Milestone 2 — offline Variant-A operation (2026-12-01).**
`src/gt5p_native_w6.{h,cpp}` (not in the build, no switch, never run live) compiles one complete W6
operation, an instanced static-mesh MDL3 pass. `scripts/test/native_w6.py <fixtures> [--fuzz N]` compares
every ordered external effect with the real lifted body in isolated memory: `w6_job_05` is exact (68
effects, padding included), 9 of 10 fixtures decline cleanly, and slab-size, allocator, relocation, chain,
matrix/cull, camera, visibility and byte-mutation sweeps have 0 wrong results. The guard covers one pass
shape; live coverage and timing are unmeasured and no speed-up is claimed. Pass context (`LS 0x38000`) and
model header (`0x2C400`) are per-job input DMA. Do not accept a matching fixture alone: the mutation run
found dozens of holes one had hidden. Limits: Milestone 2 in `docs/v035-scene-producer-contract.md`.

**Native scene-processing Milestone 1 — W6 (`b0173BF00`) -> W5 (`b01968CC0`) executable boundary contract & replay (2026-12-01).**
Added default-OFF `g_ps3_mfc_trace` in `spu_wrch` (`scratch/runtime` `04e4ee20`, cumulative patch
`B88F3097...` fresh-apply verified), fixed `wwsjob 0x3080` `desc_ea` halfword mask (`(w0 & 0xFFFF)==1`),
added `gt5p_chain_w6_push` (`b0173BF00 0x1B668`), and bounded `GT5P_W6_FIXTURE` (`src/gt5p_w6_fixture.cpp`,
`32 MiB` cap). `m105-w6w5.csv` (`scripts/diag/w6w5_link.py`, 400.5 ms Monza) matched **`1,157 / 1,157`
(`100.0%`)** of `W5` (`b01968CC0`) jobs 1-to-1 by chronological `desc_ea` to `W6` `type=1 size=80` pushes
into `W5` `hd_ea = 0x01AC1600` (`0` overwrites; `W6` 835 jobs = `346.70 ms` wall; `W5` 1,157 jobs = `52.59 ms`).
Captured 10 real complete `W6` operations (`7.68 MiB`: `6` Variant-A RSX-only + `4` Variant-B `W6 -> W5`
emitting up to `9,923` ops, `14` W5 jobs, `284` allocator atomic pairs/job); `scripts/test/w6_replay.py`
(linking real `b0173BF00` + `wwsjob`) passed **`10/10` (`0` mismatches across `20,701` MFC ops & `571,704 B`
of outputs)** under a supplied MFC transcript. This is not full-state/IRQ/concurrency parity:
final GPR/LS differences are currently reported but excluded from acceptance, and selected manager
prefetch events are skipped. Repeated equal exact-range GETs are observations, not immutability proof.
The Q hook is push-entry intent; descriptor chronology is a candidate association, not a verified
committed queue-slot generation. Proceed with offline native Variant-A development and oracle
hardening, retaining original allocation/publication order; no live batching/substitution yet.
Full contract and native host design in `docs/v035-scene-producer-contract.md` (Milestone 1). Reference
`build\gt5.exe` (`4CEFF838FEF4F033...`) untouched.

**`SPU_LS_DIRECT` W6 experiment — ARCHIVED / REMOVED FROM PRODUCTION (zero-cost closeout, 2026-12-01).**
Opt-in direct-LS addressing (`&ctx->ls_store[lsa]`, release dispatch/drain/IRQ guards, `GT5P_SPU_LS_DIRECT_W6`
on portable 01.04 `b0173BF00`) passed static assembly (`ls_ptr 48->0` in `17C38+23AB0`) and Stage B offline
parity/guard checks, but paired non-PGO Monza screens showed no repeatable material gain: earlier `m103`
(2 pairs, potentially affected by concurrent user game; preserved unchanged) and quiet-host `m104`
(3 balanced AB/BA/AB pairs, short pre/post checks `HostCPU 8.3–14.6%`, `GPU3D 0.22–0.28%`): 3-pair means
**FPS `47.40 -> 47.40` (`+0.00`, pair deltas `[-1.00, +0.50, +0.50]`)**, `ProcCPU/f 144.74 -> 144.53 ms
(-0.14%)`, `TopLane/f 17.16 -> 17.25 ms (+0.09 ms)`, `SumLane/f 75.14 -> 75.48 ms (+0.33 ms)`, Late
`44.80 -> 43.87%` (no all-image impossibility claim; short checks do not prove zero external load).
Archived as optional, non-auto-applied patches under `patches/experiments/spu-ls-direct/` (`runtime.patch`,
`repo.patch`, `README.md`) and removed completely from normal production sources (`scratch/runtime`
reverted to `42884383`, canonical `patches/ps3recomp-5244db9-local.patch` restored to `1AAA8770...` and
fresh-apply verified, `0` active code hits, obsolete `D:` staging dirs recycled). Retained 0.3.5 desktop
renderer defaults (`RSX_IX_FAST`, `RSX_VCB_WB`), `933dfa9` `<=4`-CPU startup policy, default-OFF
diagnostics, and reference `build\gt5.exe` (`4CEFF838FEF4F033...`) unchanged. See `docs/progress-gt5.md`.

**W6/W5 coherent-unit architecture check — HONEST STOP (2026-12-01).** With zero runtime changes
(`scratch/runtime` stays `42884383`), added opt-in `GT5P_SAMPLE_WID_TOP` (`src/gt5p_present.cpp`,
default `300`) and real loaded body-image resolution at `wwsjob 0x31B0` in default-OFF `GT5P_CHAIN_REC`
(`scripts/test/chainrec.py` PASS, `spu_native_patch.py --check` PASS). `m102-w5id` (`PREFLIGHT: PASS`,
`INVALID=0`, `0` W6 bails) established that **100% of `W5` jobs (`1,486/1,486`, including all `15/15`
committed `W5 -> W4` releasing jobs) run `b01968CC0` (`image_id=50`, 29 KB, 6 C functions)**. Full-bucket
`m102-w6full` (`GT5P_SAMPLE_WID_TOP=4096`, `6,708/6,708` W6 samples printed, **`0` unprinted**, `0`
W6 bails, `15.08 ms CPU/f` on W6 lane) showed lifted `b0173BF00` body is **`57.1%`** of W6, **flat across
`176` active C functions** (`cfn_10BA8` #1 at `2.8%`, top 5 `12.6%`, top 10 `20.5%`, top 20 `29.3%`, top
80 `50.8%`), plus `18.0%` `dma/copy`, `8.7%` `dispatch`, `6.5%` `other`, `5.2%` `lockline`. **Stop /
exact blockers:** (1) no qualifying bounded W6 sub-unit was identified in this study of the 176-function
`b0173BF00` scene compiler; exclusive function shares do not rule out a larger inclusive operation.
The sample readout still has 1.7% unattributed and 0.2% aliases; derived milliseconds are screening
estimates from different sample/CPU populations. (2) `W6 -> W5` (`b0173BF00` -> `b01968CC0`) produced/consumed input EA linkage
is not established (`b0173BF00` `0x19528`/`0x196C0` publishes via 6-slot atomic ring + 4 B PUT, with
`gcm_note_spu_put`/`spurs_ready_line_written` in `m102-w6full`, while `m102-w5id` recorded code DMA
`0x01968CC0` and `desc_ea=0`). See `docs/progress-gt5.md`.

**`SPU_MFC_FASTCOPY` copy-only screen — DROPPED (2026-12-01).** Disassembly of `build\gt5.exe`
(`73E69819...`) confirmed `spu_mfc_blocking_xfer_fast + 0x390` and `spu_wrch + 0x790` call
imported `VCRUNTIME140.dll!memcpy`. Inline SSE2 `16/32/48/64` B copy passed `native_scene_dma.py`
(`=1`/`=0`), `PAGE_NOACCESS` guarded-page tests, and assembly check, but actual-path timing
saved only `~0.94–1.04 ns/op` (`3.13 -> 2.09 ns` warm, `10.19 -> 9.25 ns` cold 16 MiB) —
`~0.05 ms/frame` projected on W6 using historical call counts. Whole-process saving and
the game's cache/memory-latency share were not measured by this screen.
Reverted cleanly (runtime stays `42884383`, patch/exe unchanged); no live campaign run.

The coherent W6/W5 investigation has stopped at that limit. Next is a source/disassembly-only
code-generation audit against prior rejected experiments in `docs/spu-codegen.md`: identify one
recurring removable pattern and its semantic boundary, or report no candidate. No new runs,
recorders, builds, re-lifts, PGO or prototype in this pass. No isolated copy substitutions,
lock striping, overlay bypass or queue/IRQ changes. Retained renderer defaults and <=4-CPU
protection remain unchanged.

**W6 (`b0173BF00`) CPU cost classification (2026-12-01).** Monza `-Cpu` `m101-w6prof` vs unarmed
`m101-w6ctrl` (`build\gt5.exe` `73E69819...` / matching `build\gt5.map`, all recorders/broad
profilers OFF, `0` W6 native bails): W6 runs on one dedicated `spurs-lane` at `75.7–76.8%` of a
core (`15.38–15.50 ms CPU/frame`; unarmed `50.0 FPS` / `6.58 cores`, sampled `48.9 FPS` /
`6.79 cores`). Across `4,839` W6 samples (`2,355` in top-200, `2,484` unprinted flat tail):
lifted `b0173BF00` is completely flat (top fn `10BA8` only `1.3%` of ALL W6, `~0.20 ms/f`).
Host runtime dominates: `spu_mfc_blocking_xfer_fast` + `gt5p_scene_23340` (`11.7%` ALL, `~1.81 ms/f`,
`268` samples in DLL `memcpy`), `spu_wrch` + MFC (`6.2%` ALL, `~0.96 ms/f`, `153` DLL `memcpy`),
dispatch (`spu_drain_call_impl` + `spu_indirect_branch` `8.3%` ALL, `~1.28 ms/f`), lock-line/coh
(`5.7%` ALL, `~0.88 ms/f`, `213` in `spu_lockline_lock`). Ranked #1 shared target (01.04 & 02.11):
MFC fast-path small-copy + inline coherence/overlay guard (`~0.9–1.5 ms/f` W6 screening bound +
whole-process W4/W5/W1/W0 savings); #2: lock-line striping / dispatch. See `progress-gt5.md`.

**Release 0.3.4 (`v0.3.4`, 2026-11-30).** Tagged at `583714fc` (runtime `7cb1e775`, unified ZIP
`9C0EB8DB...`, 5-route PGO `43C57300...` with `0` stale hashes). Ports `SPU_WRCH_INLINE=1` (`=0` old),
`RSX_FRAME_COPY_EARLY=1`, `RSX_REPLAY_SPLIT=1`, `GT5P_FEW_CPUS=1`, and native scene-producer DMA/gather
(`GT5P_NATIVE_SCENE_DMA=1`, `GT5P_NATIVE_SCENE_GATHER=1`; `=0` old) to both **01.04** (`b0173BF00`
`0x23340`/`0x1105C`) and **02.11** (`b01599C80` `0x238F0`/`0x11114`). Packaged Monza HUD clock `0.9997x`
real time (`52.6–52.7 FPS`), 4c/4t (`55`) `21.90 -> 26.27 FPS` (`+20.0%`), Defender `0` threats, VT
single-engine `Webroot`/`APEX` flags accepted and documented by user (strict `ALLOWED` unchanged).

**0.3.4 measured (`0.3.4`, 2026-11-29).** The replay now submits the frame's buffer copy at its
start (`RSX_FRAME_COPY_EARLY`, on; `=0` old): the walker's wait for the GPU halved at Monza
(3.7-4.5 -> 2 ms), +1 FPS there, High Speed Ring unchanged at 59.9. The 30 fps cap
(`GT5P_FLIP_INTERVAL=2`) now holds the walker at a flip until its vblank, as hardware does (GT5 does
not pace by flip status): 30 fps, race clock real time. The replay also submits mid-frame, at the
first target switch past half the draws (`RSX_REPLAY_SPLIT`, on; `=0` old): GPU wait 1.5 -> 0.6 ms,
+0.7 FPS at Monza; the walker now mostly waits on the game's SPU work (one lane at 82%, car body
`b0196FF40`). `RSX_VTXCACHE_WRITE_WATCH=1` measured slower (upload 2.5 -> 4.9 ms), stays off.
The walker's idle time is the game's own serial chain (PPU frame build, then the car pass), not the
walker: dropping all draws left Monza's FPS unchanged. Computed SPU branches can dispatch directly
(`SPU_IB_DIRECT`, post-lift `scripts/spu_ib_direct.py`, required): render lanes -10% CPU, no FPS on 12
threads, +8-12% on 4, so on only with four CPUs or fewer. The in-process sampler under-reads busy
non-lane threads (game thread, walker); use cycle counts, not its per-thread tables.
Car geometry batch (`GT5P_CAR_BATCH=1`, experimental, built but not run): `0xAD30`..`0xB4E0` of
`b0196FF40` (transform, glue and frame, cull) as one host call, a multi-target hook from
`spu_native_patch.py`; validated exact (`native_cull.py --batch`), no FPS gain, stays off.
`GT5P_GEOTRACE=<start s>,<len s>` (`src/gt5p_geotrace.cpp`, `scripts/diag/geotrace.py`) traces SPU puts,
FIFO jumps, labels, draws and car batches out of band. Address-level evidence (not byte ownership,
no generation ids, no frame boundaries: the `F` hook never fires on GT5) is consistent with one car
batch -> one command block + indices (puts at LS `0x4128`/`0x4170`) -> one draw. Draw bridge not built.
`GT5P_PPROF=<start>,<len>` (`src/gt5p_pprof.cpp`, `scripts/diag/pprof.py`) attributes PPU threads' CPU by
instrumented spans: build `build_pprof` from `scripts/diag/pprof_patch.py`'s copy of `generated/`
(`--restore`/`--reapply` keep timestamps; never into `build/`); test `scripts/test/pprof_probe.cmd`.
Monza: `gFKsE`'s build phase is its own CPU, flat; its largest subtree is the PDIScene render passes
(`func_009F90E4`, RTTI-named); the car pass is SPU compute with no mid-pass waits; ready-count stores and
indirect dispatch are ~1% each. The wide profile over-attributes 6-10% and is a locator only
(see progress-gt5.md). `scripts/diag/tl_wid.py` breaks a workload's passes down from `PS3_TIMELINE`.
Native block copy (`GT5P_PPU_MEMMOVE`, experimental, default 0, `=1` on, `=2` stats): the game's copy
`func_00D42090` natively when exact (0-7 B forward, longer only without overlap, inline span; lines an
SPU reserves mid-copy go through `vm_write8`), hooked by the required post-lift step
`scripts/ppu_native_patch.py` (`ppu_native_hooks`, 01.04 only); tests `scripts/test/ppu_memmove.py`,
`scripts/test/ppu_native_abi.py` (no caller reads the registers it leaves different). -1 point of a core
per frame thread, FPS unchanged; off because store order/overread cannot be made identical.
Narrow attribution (`GT5P_PPROF_NARROW=1`, `scripts/diag/pprof_narrow.py`, ~40 wrapped entries in a
PGO build): Monza build 8.7 ms CPU, scene passes 4.35, per-car renderers ~2.7 in 8 categories; car list
UI walk 3.1 of 6.5; nothing above ~10% of the build. Lifted vector code is already SIMD; locals for VRs
gave 1.00x (dropped). See progress-gt5.md.
Car SPU pass (workload 4, normal play): ~8 ms per lane a frame, busy time 50% lifted body (clusters
LS 0x9400-0xA400 unpacking ~12%, 0xB800-0xD400 skinning/normals/packing ~20%), dispatch 11%, natives
10%, DMA 9%, interrupt path ~8% (interpreted save/restore stub), lock line 4%, polling ~2%
(`scripts/diag/lanecomp.py`). The car-body natives decline whenever an SPU interrupt is pending,
which here is usually: a stall-and-notify the runtime holds for `SPU_SN_DEFER` (4) hops.
`GT5P_NATIVE_IRQ_SERVICE=1` (experimental, off) re-enters the kernel through hops at its entry until the
runtime delivers it (4 hops), then runs native (0xF970 0.7% -> 100%; lane time ~-3%, FPS unchanged).
`GT5P_NATIVE_IRQ_DEFER=1` (experimental, off) moves the handler after the kernel instead (unproven).
`GT5P_NATIVE_IRQ_STATS=1`, `GT5P_NATIVE_F970_STATS=1` count; runtime `g_spu_irq_takes` counts takes. With four logical CPUs or fewer guest
priorities are not mapped (`GT5P_FEW_CPUS=0` maps them): with the mapping, `GT5P_CPU_MASK=55`/`0F`
stopped at the opening movie 9 of 9 times. A 4-thread race still runs at 0.85 speed (open).
`RSX_VCB_RANGE` and `SPU_WRCH_INLINE` measured no gain and stay off; Low-end PC no longer lowers
`RSX_PSO_RESIDENT_MAX` (it cost 7 FPS). Compare only within the 0.3.4 build (stale PGO); refresh
PGO with a `monza` route before release. Patch sections are regenerated per file from
`scratch/runtime` (`git diff --binary 5244db9 -- <file>`, which reproduces the old section first).
See progress-gt5.md, newest entry.

**0.3.4 first pass (`0.3.4`, 2026-11-29, unmeasured).** Builds use a private copy of the 0.3.3
runtime: `PS3RECOMP_DIR=<worktree>/scratch/runtime` (0.3.3 itself built against `../ps3recomp-v031-fix`,
not the manifest's `ps3recomp-tourline5`). New, all off by default until measured: `gt5boot.ps1 -Monza`
(full-field benchmark with recording/replay splits) and a `monza` PGO route; `RSX_REPLAYPROF=1` (replay
stages, same-pipeline runs); `RSX_VCB_RANGE=1` (copy only the vertex constants a program reads);
`SPU_WRCH_INLINE=1` (inline MFC field writes, no re-lift); `performance.frame_cap = 30`
(`GT5P_FLIP_INTERVAL=2`, race clock unverified); `performance.low_end` (`GT5P_LOW_END=1`);
`GT5P_CPU_MASK=<hex>` to approximate a smaller CPU (placement now stays inside the process mask,
`PS3_CORES_PROCESS_MASK=0` old). Refresh the runtime patch by copying `scratch/runtime`'s working
tree into a fresh `5244db9` checkout, `git add -N` the untracked files only, and `git diff --binary
HEAD`: that reproduced 0.3.3's patch byte for byte. Measurements owed and deferred items:
progress-gt5.md, newest entry.

**2.11 Options hint (#79, 2026-11-28).** Returning from Options to GT Mode
re-reads `9/B5/X4` (measured on 2.11). `GTLife=9/B5/X4` and `GTLife:screen`
in its target config clear the hint through the same screen hook as 01.04.
The older options-word check alone still left the hint visible in 0.3.2.
See the newest #79 entry in `docs/progress-gt5.md` for live verification and rollback.

**2.11 player setup (2026-11-15).** Optional RecompLauncher update-package
folder (all 21 packages through 2.11), or an existing complete installation.
Native setup verifies the chain, installs with its isolated headless RPCS3 behind one progress window, decrypts
and imports without replacing 01.04. F1 GAME offers setup and a version
selector/restart when managed by the launcher. Existing 01.04 storage stays
in place; 2.11 uses `targets/BCUS98114-v211`, with separate saves/caches and
shared PC settings. Both engines can be packaged together. 2.11 is still
experimental: [live checks](gt5-v211-live-checks.md) pass F1/restart; the
race audio NaNs and the race freeze are fixed. The freeze was guest threads
sharing one TLS block (runtime: `sys_initialize_tls` now hands the template to
created threads, `PS3_TLS_FROM_CRT=0` old; blocks packed, `PS3_TLS_PACK=0`
old); this applies to 01.04 too. The car list (same car as 01.04, Zonda R)
went 15 -> 32-35 FPS (01.04: 37): lanes rejoin a running pass
(`SPURS_LANE_JOIN`, runtime, `=0` off) and GT5 sets `SPURS_LANE_RETRY=0`
(`src/main.cpp`); see plan-gt5-v211.md. Open: white specks on car edges, stronger
on 2.11; the user sees them faintly on 01.04 too (not a 2.11 regression).
Renderer failures can be injected (`RSX_FAIL_TEST`, docs/renderer-errors.md). The startup stall after `installed00.dat` (boot movie's video
sequence never ended) did not reproduce in 95 boots of the current build,
cause unknown (gt5-v211-live-checks.md). Race/parity acceptance is outstanding. See
[setup-v211.md](setup-v211.md). Tests: `player_setup.py`,
`recomplauncher_manifest.py`, `player_package.py` under `scripts/test`.

**Virtual install (in progress, `feat/gt5-v211`).** Installed `PDIPFS` files that are
byte copies of a `GT.VOL` range (6.23 GiB of a 6.5 GB 01.04 install) become 256-byte records;
the runtime's cellFs serves them from the disc (`libs/filesystem/volmap.c`, `PS3_FS_VOLMAP=0`
off, `=2` full check per open; writes turn a record back into the file first). The launcher
converts during import and after the game's own first-boot install (`launcher/volmap.h`,
`PT5_VOLMAP=0` off; only with an engine whose `pt5-release.ini` says `volmap=1`).
`scripts/volmap.py convert|restore|verify|stats` is the reference tool. Test:
`scripts/test/volmap_fs.py`. A converted install (6.7 GB -> 435 MB) reached a race in game; the launcher's own conversion is not yet run.
The game's first-boot install now records as it runs (`cellFs.c` install recording, `PS3_FS_VOLMAP_INSTALL=0` off): 232 MB
instead of 6.5 GB, 342 s instead of 427 s, identical files. Its "Data Installation Recommendation" prompt and "Installation
complete" dialog are answered by the runtime (`PAD_AUTO_INSTALL`, from `install_prompt_file` in `config/targets.json`;
`GT5P_AUTO_INSTALL=0` leaves them to the player). See docs/plan-gt5-v211.md (T23).

**Race RAM (2026-11-27).** A race's ~1.6 GB process heap is mostly driver pipeline objects
(~16,600 alive, ~60-100 KB each; `RSX_PSO_RESIDENT_MAX=4096` saves ~1.2 GB but adds hitches, so not
default). The race pack is streamed to disk (version 2, `RSX_RACE_PACK_STREAM=0` old in-memory v1): it
held up to 768 MB in the race's first minute. `GT5P_HEAP_LOG=<s>` and the F8 report show heap use.
The pack now matches member by member (`RSX_RACE_PACK_MEMBERS=0` whole index), rewritten only past
`RSX_RACE_PACK_REFRESH_PCT` (10) drift; a full preload cap rejects before any file read
(`RSX_PSO_ROOM_FIRST=0` old); recipes recorded under other settings no longer mark it stale
(`RSX_RACE_PACK_DESC_STALE=1` old); leftover `race-pack-v1.bin.*.tmp` are removed at worker start
(`RSX_RACE_PACK_TMP_CLEAN=0`). Monza gate 48-60 s -> ~2 s, no rewrite. Each race's drawn pipelines
are recorded (`warmup-v1/race-sessions/`, `RSX_RACE_SESSIONS=0` off); the derived race set
`race-set-v1.txt` (recorded races newest first, then the index, `RSX_RACE_SET_MAX` 4096;
`RSX_RACE_SET=0` whole index) is what the gate prepares and the pack holds (402 -> 115 MB). The startup
menu phase leaves the race set's room (`RSX_RACE_SET_RESERVE=0` old). A race draws 600-1,800
pipelines, decided mostly by the car; the track is not knowable at the gate. See progress-gt5.md.

**Prologue renderer ports (GT5 Phase 47).** All default on, measured at High Speed Ring:
`RSX_PSO_FAST_LOOKUP` (learned table `warmup-v1/fp-lookup-gt5-v1-<tag>.bin`: a miss whose mapped
pipeline is resident skips HLSL/DXBC; `=0` off, `=2` checks every mapping, 0 mismatches), placed
textures in 64 MB heaps (`RSX_TEX_PLACED=0` committed) whose released ranges return only after the
next GPU wait, a 64 MB staging ring (`RSX_TEX_RING_MB=0` off) and `RSX_TEX_LRU` (`=0` old). Race
start 182 -> ~85 ms, grid 246 -> 125-148 ms, same FPS and working set. The table's tag covers
compiler, root signature and all `RSX_`/`FP_`/`VP_` values except texture, cache and diagnostic ones:
add a new translation switch outside those prefixes to `fplk_epoch`. Not ported: re-targeting learned
sets after an MSAA change (GT5 relearns them in the first race). Test:
`scripts/test/texture_heap_alloc_native.py`.

**SPU integer helpers (2026-11-14).** Integer-only SIMD bitwise/control-mask/
shift helpers default on (`GT5P_SPU_CODEGEN_HELPERS=OFF` at CMake configure
for rollback). Matching non-PGO 720p repeats: HSR +3.7%, Eiger rain +5.6%,
car list +2.4% (overlapping runs); Eiger p99 did not improve. Larger lazy-local/
System V/cached-LS variants regressed HSR and remain private/off; the existing
16-entry fingerprint memo already fits the traced route. Existing Eiger
regions and audio arithmetic policy are preserved. No re-lift is required.
See [docs/spu-codegen.md](spu-codegen.md) for evidence, exact-test coverage,
rollback and optional experiment reproduction. Regenerate PGO profiles before
releasing changed sources.

**Race pack and helper prewarm (GT5 Phase 35, run in game in Phase 36).** The
loading gate prepares the learned race set on four helper threads
(`RSX_RACE_PREWARM_THREADS`, `=1` old) from one file,
`shadercache/warmup-v1/race-pack-v1.bin` (`RSX_RACE_PREWARM_PACK=0` old,
`RSX_RACE_PREWARM_PACK_WRITE=0` read-only, `RSX_RACE_PACK_KEEP=1` keeps its
bytes). The renderer writes the pack itself; it is derived data, never
tracked. Test: `scripts/test/race_prewarm.py` (WARP, synthetic).
`scripts/test/pso_async.py` covers the rollback path only. The live checks
still owed are in the review document's "Follow-up" section.
`patches/incremental/` holds single-change copies of runtime edits that are
already inside the main patch; `setup_runtime.py` does not read them.

**Shaders before start, GPU driver stamp (GT5 Phase 44).** Preload known
shaders has a third choice, Before start (`RSX_SHADER_WARMUP_STARTUP=1`,
`shader_warmup_before_start`): learned menu then race sets on cores - 1
(`RSX_SHADER_WARMUP_THREADS`) while the guest waits, with a "Preparing
shaders N / M" badge. `<cache>/gpu-stamp.txt` records GPU and driver; after
a change, older `pso_*.bin` and the race pack are rebuilt unread and the
before-start pass runs once (`RSX_PSO_GPU_STAMP=0`,
`RSX_PSO_GPU_STAMP_PRELOAD=0`). Test: `scripts/test/gpu_stamp.py` (WARP).

**Profile-guided builds.** `scripts/pgo/pgo.py gen|play|merge|use|ab`
builds `build_pgo_use/gt5.exe` from a High Speed Ring profile: +6% FPS
there, late frames 24% -> 13%, car list about +2.5%. The profile is
derived data in `scratch/pgo/`; never commit it. `gt5boot.ps1 -Exe` runs
another build. Player builds become PGO with `clean_build.py --profile`
(a profile made from the release's own sources and full post-lift steps;
the build fails if hot functions lost their counts). `pgo.py gen`/`use`
refuse a `generated/` missing a post-lift step. See [docs/pgo.md](pgo.md).

**Loader-request crashes (0.1.11, runtime).** GT5's task wait (01.04
`0x00BF3D44`) waits once, no loop. The runtime's lwcond table (1024 slots,
never freed) filled after a few menu/race loads, then waits returned at once:
dead tasks on stacks, null vtables, aborts and hangs (#34/#37/#41/#43/#44/#45).
lwcond slots are now freed with their last waiter (`PS3_LWCOND_SLOT_FREE=0`
old) and lwmutex slots on destroy (`PS3_LWM_SLOT_FREE=0` old). Test:
`scripts/test/sync_slots.py`. Never key host state by guest address without
freeing it.

**2.11 picture freeze (0.1.12, runtime).** #28/#36/#38/#39/#47: a
workload-flag kick that met workload 4's running pass was consumed by it
and lost when the lanes were already past their last look at the list
(`gFKsE` polled `0x00B95248` for ever). Such a kick is now pending and sets
the flag again when the pass ends, as hardware consumes the flag only at
dispatch (`SPURS_FLAG_KICK_KEEP=2` default, `=1` only refused kicks, `=0`
old). Reproduce: 2.11 Arcade car list with Right every 3 s for 10 minutes
(2 of 2 runs froze before; 0 in 34 min after). `SPURS_KEVLOG=4` (GT5 default) prints the
workload's passes, lane exits, joins and kicks in every stall dump. See
progress-gt5.md.

**Car damage streaks (0.1.12, runtime).** #42/#47: GT5 scratches each
car's 256x512 damage map with a border-addressed scratch texture; the
sampler bank had no border mode, so clamp stretched its edges over whole
panels. Border units (RSX wrap 4/7) now return their border colour outside
0..1 via a per-unit shader wrapper keyed in the pipeline (`RSX_TEX_BORDER_ADDR=0`
old); such draws wait for their pipeline rather than use the interpreter.
Reproduce: `gt5boot.ps1 -Route race -FrameTest` (Fiat scrapes the walls).
See progress-gt5.md.

**Texture slots and stale textures (0.1.12, runtime).** #49/#52 (track
map gone until restart) logged `texture slots full (1024)`; the table is
2048, past 1024 only for a frame's overflow (`RSX_TEX_SLOTS=1024`,
`RSX_TEX_SLOTS_SOFT`). Held textures were only sample-checked: the damage
map and lighting cubes stayed stale; a per-frame full re-check budget
re-uploads them (`RSX_TEX_CSUM_ROLL=0` old). Map fix unconfirmed. #48 (2.11
freeze at 3x speed, lanes' 1 MB rings full) not reproduced. See
progress-gt5.md.

**2.11 race audio underruns (0.1.12).** The extended-range check runs only
in the images named by `audio_extended_range_images` (2.11: the EQ
`j0B07CA3D`): 482-511 underruns -> 1 per race, no NaN with scrubbing off
(`-DGT5P_AUDIO_RANGE_ALL=ON` old). See audio.md.

**Antivirus (release check).** Bitdefender `Gen:Variant.Lazy` scores the
first 16 KB of `.text`: every PGO `gt5.exe` 0.1.4-0.1.10 was flagged because
lld's call-graph sort and a cold `main()` moved `main.cpp` off the start.
`gt5p` links with `/call-graph-profile-sort:no` (`-DGT5P_PGO_CG_SORT=ON` old)
and `pgocc.py` builds `main.cpp` unprofiled (`GT5P_PGO_PROFILE_MAIN=1` old);
same FPS. Scan every release before publishing: `clean_build.py
--vt-key-file` or `scripts/release/vt.py scan <zip>`; `vt.py variant` makes
int3-filled copies for bisecting. Never upload anything but release files.
See [docs/release-av.md](release-av.md).

**Crash reports (launcher).** After a crash, a freeze of 10 s or more, or an
error exit, `tourline5.exe` offers a scrubbed ZIP under
`<storage>/logs/reports` and a pre-filled GitHub issue
(`launcher/crash_report.h`; `PT5_CRASH_REPORT=0` off). `GT5P_CRASH_TEST=<ms>`
crashes the game on purpose. The game also writes a minidump to
`logs\crashdumps` (`GT5P_MINIDUMP=0` off, newest `GT5P_MINIDUMP_KEEP`=5 kept);
reports name it but never include it. Test: `scripts/test/player_setup.py` (end).

**Unmapped texture reads are logged.** `[io-unmapped]` lines name a MAIN
texture bound at an offset with no IO mapping (the backend then reads VRAM
instead); `RSX_IO_UNMAPPED=0` off, `=2` check mode. None at High Speed Ring.
See progress-gt5.md, 2026-11-12.


**gt5-recomp ideas (2026-11-22, `perf/gt5recomp-natives`).** PPU AltiVec byte moves are
shuffles (`runtime/ppu/ppu_vshuf.h`, PPU chunks `-msse4.1`; `PPU_VSHUF=0` at lift,
`GT5P_PPU_SSE41=OFF`): -3% game CPU. Native fast blocks from gt5-recomp (MIT) run in the FMA
copies of the mixer `jD58063CD` and EQ `jEB79FDFC` (`audio_native_hooks` in targets.json,
`src/gt5p_native_mixer.c`, `src/gt5p_native_eq.c`; `GT5P_NATIVE_MIXER=0`, `GT5P_NATIVE_EQ=0`,
`-DGT5P_NATIVE_SPU_HOOKS=OFF`): sound chain 60% -> 37% busy. A new hooked function needs
`scripts/test/native_audio.py` on captured states first (identical registers and LS). Re-lift
after pulling (lifter change). See progress-gt5.md, 2026-11-22.

**Further native CPU experiments (2026-11-22).** 01.04 has opt-in integer bulk fills
(`GT5P_NATIVE_FILL=1`) and coverage-table culling (`GT5P_NATIVE_CULL_TABLE=1`); both remain
off because live tests did not establish a CPU saving, despite exact replay checks.
Re-run `spu_native_patch.py` after lifting. `spu_fill.py` checks 2,400 full states;
`native_cull.py --table-only --expand` checks the new cull actually executes.
`pgo.py play --routes hsr,rome,eiger,carlist` trains a mixed profile; `ab --route ...`
compares CPU per frame and per second as well as pacing. Fresh profiles stay private,
and comparisons against an unprofiled build are not gains over an older PGO release.
See the newest entry in docs/progress-gt5.md for measurements and rollbacks.

**PGO default accepted (2026-11-22).** The user accepted the mixed profile's Eiger
pacing tradeoff. Ordinary 01.04 `scripts/build.cmd` builds now use the local
`scratch/pgo/gt5.profdata` when present (`-DGT5P_PGO_AUTO=OFF` opts out); no profile
falls back to unprofiled. Explicit compiler launchers and 2.11 are unchanged.
`pgo.py ab` explicitly disables AUTO for its baseline. Clean 01.04 releases select
the private checkout profile by default; `--no-profile` opts out. Profiles still
need refreshing for changed compiled sources; release source-fit checks remain.

**SPU runtime fast paths & Eiger PPU/wake fixes (2026-11-23).** `runtime/spu/spu_channels.c`
adds `SPU_OVL_FAST` (O(1) EA hash + 64-bit sig bloom in `spu_overlay_note_get`),
`SPU_FLAT_DISPATCH` (lazy per-image 64K flat `spu_fn` table in `spu_lookup_fast`),
`SPU_IRQ_FAST` (stay on `SPU_FAST` during IRQ handlers when `int_enable == 0`), and
`SPU_TSC_CLOCK` (calibrated invariant `__rdtsc()` in `spu_host_ns()`), each `=0` off.
Same-exe A/B: Car list `50.3 -> 53.3 FPS` (+6.0%, late `48.8/21.7% -> 20.0/15.9%`), Rome
`57.4 -> 58.1 FPS` (p99 `25.8 -> 23.2 ms`, late `9.9% -> 6.8%`). `config/targets.json`
(01.04 `spin_waits`) adds `0x00C350C0` (`GT5P_SPIN_YIELD=0` off; Eiger top PPU thread
`70.1% -> 43.1%`, process CPU `5.75 -> 5.41 cores`), and `src/main.cpp` defaults
`SPURS_SPU_KICK_WAKE=1` for GT5 (`=0` off; Eiger `53.6 -> 55.6 FPS`, median `17.9 -> 17.0 ms`).
Refreshed 4-route PGO rebuilt `build/gt5.exe` with 0 stale hash mismatches. `runtime/spu/spu_helpers.h`
also vectorizes `spu_frest`, `spu_frsqest`, `spu_csflt`, `spu_cuflt`, `spu_cflts`, `spu_gb`, and
`spu_fsm` under SSE4.1 (`-DSPU_FLOAT_SCALAR` rollback; `scripts/test/spu_helpers_sse.py`, 7M bit-exact
checks): with refreshed PGO, HSR `59.5 FPS` (`1.3%` late, p99 `20.6 ms`), Rome `58.1 FPS` (`6.5%` late,
p99 `24.1 ms`), Eiger heavy rain `54.3 FPS` (`17.7%` late, p99 `23.8 ms`, `4.89 cores`), Car list
`55.4 FPS` (`10.4%` late, p99 `24.0 ms`). See progress-gt5.md.

**Eiger native grid pass & default-on coverage-table cull (2026-11-23).** `src/gt5p_native_eiger.c`
hooks `b01697100` `0x8298 -> 0x8934` (`GT5P_NATIVE_EIGER=0` off; `scripts/test/native_eiger.py`,
200 randomized states bit-exact for both double and FMA; `scripts/spu_region.py` updated to
preserve `/* spu_native_patch */` lines): 2.55M live hits, 0 bails, Eiger `54.3 -> 58.5 FPS`
(`17.7% -> 5.2%` late, median `16.7 ms`). With SPU runtime overhead down to `21.4%` of Workload 4,
`0xB240` became `20.5%` of Car list; `GT5P_NATIVE_CULL_TABLE` is now default on (`=0` off;
`native_cull.py --table-only --expand` 854 states / 1,750 calls bit-identical): Car list
`55.5 -> 59.0 FPS` (`10.0% -> 2.9%` late). Selective ThinLTO (`-flto=thin` on SPU+runtime) was
tested and not kept (no Car list gain). Refreshed 4-route PGO `build/gt5.exe`: HSR `59.1 FPS`
(`2.2%` late), Car list `58.5 FPS` (`3.2%` late), Eiger `58.5 FPS` (`5.2%` late), Rome `57.7-58.4 FPS`
(`6.0-8.1%` late). Re-run `spu_native_patch.py` after lifting. See progress-gt5.md.

**Native vertex stage & cold-cache stutter reduction (`perf/v0.1.17-locked60`, 2026-11-23).**
`src/gt5p_native_cull.c` adds `gt5p_cull_ad30` (`b0196FF40` / 2.11 `b017BD780` `0xAD30 -> 0xAEB4`,
`GT5P_NATIVE_VTX=0` off; 8-wide AVX2 vertex transform + per-lane scalar `fi` fallback;
`native_cull.py --expand` 854 states bit-exact: `2.12x` double, `2.81x` fused; `spu_regpromo.py`
updated to preserve leading `/* spu_native_patch */` hooks). `gt5p_native_eiger.c` uses 1-lane
scalar `frest`/`frsqest`/`fi` and direct cell unpack/store (`native_eiger.py` 200 states bit-exact).
In `rsx_d3d12_backend.c`, `RSX_SHADER_WORKER_AFFINITY` now defaults ON (`=0` off), `RSX_PSO_WAIT_CV`
(`=0` old `Sleep(1)`) wakes offscreen PSO waits immediately on completion, and `RSX_SHADER_WORKERS_RACE`
(default `2`, `=0` unlimited) caps concurrent DXC compiles during live races: cold HSR `>100 ms`
hitches `19 -> 7` (-63%), `>50 ms` `57 -> 39` (-32%), max `282.6 -> 171.3 ms` (-39%), cold 60 s race
`59.1 FPS` (`2.6%` late). `rsx_d3d12_backend.c` also adds 4-way O(1) `vp_upload_tex_slot` fast-hit
(`RSX_TEX_FAST_HIT=0` off), D3D12 draw-loop state-diffing (`RSX_D3D_STATE_DIFF=0` off), range-guarded
`off_rt_find_in`, and unset-unit `s_srvc` fast path: Rome `present-replay` `50.6% -> 42.5%` (-16%),
opening 40 s `57.7 -> 58.2 FPS` (`8.1% -> 5.6%` late, `0` `RSX_CMD_CHECK` reports). `gt5p_cull_f970`
(`b0196FF40` / 2.11 `b017BD780` `0xF970 -> 0xFA78`, `GT5P_NATIVE_F970=0` off; 8-wide AVX2 signed
transform) and `gt5p_rain_a220` (`b016B5B00` `0xA220 -> RET`, `GT5P_NATIVE_RAIN_VOL=0` off; sphere +
12-plane weather volume test; `"RET"` target added to `spu_native_patch.py`) are verified bit-exact
(`scripts/test/native_spu_extra.py`, SSE4.1/FMA/AVX2+FMA): Car list `57.9 -> 58.7 FPS` (`6.6% -> 3.2%`
late), Rome max `32.3 -> 27.5 ms`, Eiger rain `56.8 -> 58.5-59.3 FPS` (`8.1% -> 2.1-3.8%` late, p99
`35.6 -> 21.1 ms`). `gt5p_cull_a3c0` (`b0196FF40` / 2.11 `b017BD780` `0xA3C0 -> RET`,
`GT5P_NATIVE_A3C0=0` off; SSSE3 `palignr`+`pshufb` triangle-strip index decompressor directly in
big-endian LS order; 500 states bit-exact across 256 KB LS in `native_spu_extra.py`): Car list
`58.2 -> 59.1 FPS` (`4.0% -> 2.4%` late), Rome late `6.3% -> 5.4%` (`4.95 -> 4.81 cores`). `gt5p_cull_c440`
(`b0196FF40` / 2.11 `b017BD780` `0xC440 -> RET`, `GT5P_NATIVE_C440=0` off; single-pass SSE4.1/FMA
RSX `CMP` 10_11_11 normal packer bypassing `0xC5E0`; 300 states bit-exact across 256 KB LS in
`native_spu_extra.py`): Car list `59.1 -> 59.4 FPS` (`2.4% -> 1.8%` late, top 4 lanes `-4.5%` each,
`5.38 -> 5.23 cores`), Rome `57.9 -> 58.4 FPS` (`6.8% -> 5.1%` late, max `46.6 -> 29.3 ms`). On
refreshed 4-route PGO `c1ff88396753`: HSR `59.8 FPS` (`0.5%` late, p99 `19.2 ms`, `4.71 cores`),
Eiger heavy rain `58.8 FPS` (`4.3%` late, p99 `23.0 ms`, `5.20 cores`). See progress-gt5.md.

**DXC fallback VS & `VS_PENDING` PSO fix (0.1.16, runtime).** `#70`/`#71` logged `[FP] PSO FAIL (0x80070057) vs_idx=-1`:
when `RSX_SHADER_INTERP_VP=1` drew a `VS_PENDING` draw, `vp_get_fp_pso()` fell back to `s_d3d.vp_vs_blob` (compiled with
FXC `vs_5_0`) and paired it with a DXC `ps_6_0` pixel shader, which D3D12 rejects with `E_INVALIDARG`. `vp_get_fp_pso()`
now populates `vp_ps_hold` and skips PSO creation for `VS_PENDING` when `vp_interp_cfg()` is active
(`RSX_VP_PENDING_NO_PSO=0` old), and `compile_vp()` compiles `s_d3d.vp_vs_blob` through `d3d_compile_cached` so any
genuine `vs_idx == -1` fallback matches the active compiler (`RSX_VP_FALLBACK_DXC=0` old). Test:
`scripts/test/vp_fallback_pso.py` (WARP). See progress-gt5.md.

**v0.3.2 fixes & controller features (`0.3.2`, 2026-11-26, #89-#93).** `#92` (Ford GT40 Mk.IV inverted in main view on `0.3.1`): `rsx_cull_key()` now sets bit 2 for `cull_face_enable == 0` only when `front_face == 0x0900` (explicit CW mirror pass) so both main view (`#92`) and rear-view mirror (`#86`) agree with `#30`'s inverted `SV_IsFrontFace`. `#93` (harsh/banded car reflections): `vp_upload_tex_slot()` now uploads full mip pyramids for static cubemaps (`RSX_TEX_CUBE_MIPS=0` rollback, `sv.TextureCube.MipLevels = levels`) and fixes `_face_bytes` for DXT3/DXT5 cubemaps via `rsx_texture_layout()`. `#89` (`[tex-ww-miss]` / stale textures): `tex_slot_unchanged()` now forces `tex_dense_sum()` before advancing `c->ww_gen = ww_now` whenever `GetWriteWatch` reports a write (`!ww_clean`) and sparse `tex_csum` collides (`RSX_TEX_WW_DENSE_DIRTY=0` rollback). `#90`: added live `F1 > CONTROLLERS` options for Right-Stick-to-D-Pad (`PAD_RS_DPAD=off|in_race|always`, `cellPad_set_rs_dpad`/`cellPad_set_in_race`) for in-race RA functions, plus remappable controller (`GT5P_SPEED_PAD`) and keyboard (`GT5P_SPEED_KEY`, default `F2`) game-speed toggle hotkeys. `#91`: `managed_rpcs3()` in `launcher/launcher.cpp` pre-creates `rpcs3/log/` so headless 2.11 PKG installation can open `log/RPCS3.log`, and `install_package()` logs the exit code + `installed` flag to `logs/install-package.err` on failure. Tests: `scripts/test/issues_85_88.py`, `scripts/test/issues_89_91.py`.

**v0.3.1 bug fixes (`0.3.1`, 2026-11-25, #85-#88).** `#86` (rear-view mirror chrome/white streaks on two-sided cars): `rsx_cull_key()` now preserves bit 2 (`front_face == 0x0901`, CCW) even when `cull_face_enable == 0` (`RSX_CULL_FRONT_FACE_ALWAYS=0` rollback) so `SV_IsFrontFace`/`FACING` flips in mirrored passes. `#88` (missing car panels in generated thumbnails): offscreen PSO wait separates per-draw `RSX_PSO_WAIT_OFFSCREEN_MS` (default `500`) from per-frame `RSX_PSO_WAIT_OFFSCREEN_FRAME_MS` (default `4000`, `=500` rollback) and only adds per-draw timeouts to `gave_up[]`. `#85` (11 s freeze after F1 menu change): `cellGcmSys.c` parks and retries unmapped `JUMP`/`CALL` for up to `GCM_BAD_BRANCH_RETRY_MS` (default `50` ms, `=0` rollback) before resyncing `get` to `put`. `#87` (2.11 boot crash `GlobalStatus.ad:155` `10HException`): `scripts/guest_eh_patch.py` now supports `pad_body` for cold landing pads omitted from a lifted function, and `BCUS98114-v211` registers `0x009F67A4` (`call 0x009F683C`, `pad 0x009F6850`) in `config/targets.json`. Test: `scripts/test/issues_85_88.py`.

**v0.3.1 shader interpreter overhaul (`0.3.1`, 2026-11-25).** Dynamic 16-sampler heap (`RSX_SHADER_INTERP_DYN_SAMP=0` rollback) replacing 3×16-way static-sampler switches in `gen_fp_interp_hlsl.py`, parallel background variant compile (`RSX_SHADER_INTERP_BG_WORKERS=2`, `targets=1` first; `6,735 -> 2,250 ms`), 2-worker demand PSO pool (`RSX_SHADER_INTERP_PSO_WORKERS=2`) + `pso_wait_notify()`, border-addressed 2D textures (`RSX_SHADER_INTERP_BORDER=0`), `nodisc` prewarm parity (`INTERP_PREP_MAX=2048`), VP interpreter `Load4`/guarded `VP_SRC`/`switch` overhaul (`vp_interp.hlsl`), persistent FP encode cache (`RSX_SHADER_INTERP_ENC_CACHE=0`), `VpSeen.input_mask` caching, `tex_mask`-filtered descriptor copies (`RSX_SHADER_INTERP_BIND_MASK=0`), and O(1) `s_interp_pso_ht[8192]`. Same-exe HSR A/B: cold dropped draws `33,957 -> 900` (-97.3%), interpreter PSO max `4,818 -> 606 ms` (-87.4%), forced-interpreter `31.5 -> 37.3 FPS` (+18.4%), p99 `110.4 -> 43.8 ms` (-60.3%), max `682.9 -> 80.1 ms` (-88.3%).

**v0.3.0 upstream `ps3recomp` v0.19.0/v0.20.0 runtime ports (`release/v0.3.0`, 2026-11-25).**
Cherry-picked into the isolated runtime and folded into `patches/ps3recomp-5244db9-local.patch`:
fair FIFO `lwmutex` handoff (`PR #822`, `ppu_sysprx.cpp`, preserving `PS3_LWM_SLOT_FREE` and `PS3_LWM_FUTEX=0`),
slotted-VS FP PSOs surviving `vp_gen` bumps (`PR #774`, `rsx_d3d12_backend.c`),
`rsx_gpu_wait_alive()` so GPU fence waits only give up on `DEVICE_REMOVED` (`PR #764`, `rsx_gpu_wait.h` + `rsx_d3d12_backend.c`),
SSSE3 16-byte `SPU_LS_VEC` quadword LS load/store (`PR #637`, `spu_context.h`, `-DSPU_LS_VEC=0` rollback),
Windows host-boot QPC timebase/system time (`PR #788`, `sys_timer.c` + `ppu_sysprx.cpp`),
positional Nintendo face buttons (`PR #810`, `cellPad.c`, `SDL_GAMECONTROLLER_USE_BUTTON_LABELS=0` in both static and dynamic SDL paths),
and opt-in `RSX_FP_SAFE_DIV=1` (`PR #601`) and `PS3RECOMP_GCM_SPU_PUT_KICK=1` (`PR #816`).
Verified with `setup_runtime.py --check`, fresh-`5244db9` `git apply --check`, `sync_slots.py`, `spu_helpers_sse.py`, `tls_reuse.py`, and live HSR smoke test.

**v0.2.1 renderer fixes (`fix/v0.2.1`, 2026-11-24, runtime).** `#76` (cockpit/rear-of-car
overdraw): `vp_get_fp_pso` and `interp_get_pso` left `DepthClipEnable = FALSE` (`pd = {0}`),
clamping behind-camera geometry to `z = 0.0`. `rsx_commands` now decodes `NV4097_SET_ZMIN_MAX_CONTROL`
(`0x1D78`, reset default `1`), `rsx_cull_key` bit 3 encodes depth-clip-disable (`0 = TRUE`,
matching `rsx_interp_classes`; `RSX_DEPTH_CLIP=0` rollback), and both PSO builders set
`DepthClipEnable`. `#70` (8192 pipeline cache flush in long dealership sessions): raised
`VP_FP_CACHE` `8192 -> 32768`, `FPI_N` `16384 -> 65536`, `s_fp_orphan` `512 -> 2048`. `#74`
(long-session TLS window exhaustion at 248 thread creates): `ppu_loader.cpp` now recycles
exited threads' TLS blocks via `ppu_tls_free_block` / `g_ppu_tls_free_fn` (`PS3_TLS_REUSE=0`
rollback; `scripts/test/tls_reuse.py`, 1,200 churn cycles).
PGTA-inspired additions: SSE2 `spu_shlqbii`/`spu_rotqbii` (`-DSPU_QBI_SCALAR` rollback;
`spu_helpers_sse.py`, 9M bit-exact), `s_stack_reset_hint[1024]`, `GCM_FAST_BLIT` (`=0` off),
`PSO_WARM_MAX` `8192 -> 16384` + `RSX_PSO_RESERVE=4096` (`=0` off), Windows `GetWriteWatch`
256 KB sub-block texture tracking (`RSX_TEX_WRITE_WATCH=0` off, `RSX_TEX_WW_CHECK=1` verify;
Rome checksums `-90%`, `present-replay` `50.3% -> 44.0%` core, Car List checksums `-78%`,
p99 `23.5 -> 22.5 ms`, `0` misses), `GCM_FIFO_BURST` (`=0` off; Rome `present` `55.3% -> 52.0%`
core, walk `-0.50 ms/frame`) + 4-lane `tex_dense_sum`, and RPCS3 patch support (`ppu_lifter.py --insn-patches`, `scripts/rpcs3_patches.py`, `config/patches_bcus98114_{v104,v211}.json`, `src/gt5p_patches.{h,cpp}`) with live F1 `GAME` menu **Looser Chase Camera** (#77) on both 01.04 (`0x019AFE70`) and 02.11 (`0x017FDF40`) (`GT5_PATCH_LOOSER_CHASE_CAMERA`, `GT5_CHASE_CAM_DAMPER`, `GT5_CHASE_CAM_MAX_ANGLE`; default off; `scripts/test/rpcs3_patches.py`) and live `Unlock FPS` on 2.11 (`GT5_PATCH_UNLOCK_FPS`, `#53`). Also fixed `#79` (`GT5P_OPTIONS_WORD=0x017E0D1C=1` clears 2.11 Options hint when returning to GT Mode) and `#80` (Moza R3 wheel: 256-button `WheelRaw`, up to 4 aux USB shifters/button boxes on buttons `129..256`, `s_has_hat`-gated POV so button D-pads work, and `D-Pad Up/Down/Left/Right` in `F1 > WHEEL MAP`). See progress-gt5.md.

**Car skinning kernel (`0.3.4`, 2026-11-30, default off).** b0196FF40's skinning routine
(0xC740/0xC760) has a bit-exact native kernel (`src/gt5p_native_skin.c`, `GT5P_NATIVE_SKIN=1`;
`_RESUME=0` declines instead of resuming after a pending stall-and-notify is taken; `_STATS=1`).
Semantics come from `scripts/diag/spu_symbolic.py --model` (exact on all Monza captures); test
`scripts/test/native_skin.py`. Monza A/B: ~95% of native calls resumed, no measurable W4/FPS change,
so it stays off. `SPURS_LANE_CYC` now also prints each workload's pass time (runtime). See
progress-gt5.md.

**Frame generation refresh guard (`perf/v0.3.3-field-gpu`, 2026-11-26, runtime).** Each generated
frame is a present and presents are held to the display rate, so FG 2x on a 100 Hz display capped GT5
at 50 real FPS (HSR race at 3440x1440 DLAA: 45.6 FPS, 73% late; FG off 59.4). FG now generates at most
`floor(Hz*1.03/60)-1` frames (2x from 117 Hz) for the window's monitor, and with none skips the FG
feature and HUD-less copy (`RSX_FG_REFRESH_GUARD=0` old; `scripts/test/fg_refresh_guard.py`). Self-read
snapshots cost little at High Speed Ring but up to 1.3 GB a frame with premium cars close (below). Guest copies into a
texture the replaying frame binds now snapshot it instead of making the walker wait for the replay
(`RSX_COPY_SNAP_REPLAY=0` old; Monza start 41.9 -> 46.6 FPS, walk 15.2 -> 11.6 ms; `copy waits` on
`[present-thread]`; `scripts/test/copy_snap_replay.py`). Monza route: `gt5boot.ps1 -Route race -Tab 1
-Track 2`. Self-read snapshots (premium cars' headlamp glass reads the scene on unit 10, three layers
after one texture-cache invalidate) are shared by draws with the same invalidate count, viewport and
scissor (`RSX_SELF_EPOCH=0` old), copy only targets the program reads (`RSX_SELF_READ_ONLY=0`) and
resolve MSAA straight into the snapshot (`RSX_SELF_RESOLVE=0`); `RSX_SELF_TRACE=<n>` logs large ones;
`RSX_SELF_SCISSOR=1` (region copy) stays off: mip chains read outside their viewport. Test:
`scripts/test/self_read_share.py`. See progress-gt5.md.

**Saves over 2 MiB (#94/#95/#99, runtime, 2026-11-28).** 2.11 splits a save into 2 MiB parts
(`GT5.0`, `GT5.1`, ...) and looks up the parts after the first in its own `setBuf->buf`; the runtime
now puts the stat file list there, as a console does (`PS3_SAVEDATA_LIST_IN_BUF=0` old: only `GT5.0`
loaded, script read error at boot). Saves honour `reCreateMode` YES: files the save did not write are
removed after it succeeds (`PS3_SAVEDATA_RECREATE=0` old). Test: `scripts/test/savedata_split.py`.
#98 (`Garage2.ad:75`) is the open #64/#73 garage class. See progress-gt5.md.

**Display scaling (#97, 2026-11-28).** `gt5.exe` is per-monitor DPI aware (`src/gt5p_dpi.h`,
`GT5P_DPI_AWARE=0` old): at 300% scaling it rendered at a third of the screen's pixels. The F3 profiler and
shader badges run DPI-unaware threads (fixed-pixel layouts, scaled by Windows). New overlay windows with
fixed pixel layouts must do the same.

**Steering wheels (`release/v0.2.0`).** GT5 drives Logitech wheels
with its own `cellUsbd` driver; the runtime now shows it an emulated G27
whatever wheel the PC has (DirectInput, force feedback), plus `cellPadLdd*`.
Adapted from gt5-recomp (MIT, `third_party_notices/gt5-recomp-LICENSE.txt`).
F1 `WHEEL` (presets + live FFB + G HUB/PS4-mode hints), `WHEEL MAP`
(interactive live axis/button binding + telemetry), and `[wheel]` TOML;
`PS3_WHEEL=off` turns it off. No game addresses. Offline unit test
(`scripts/test/wheel_g27.py`), virtual-wheel race, and live Logitech G29
(`046D:C24F`) hardware check all pass. See [docs/wheels.md](wheels.md).

**Game sound fixed (2026-11-14).** Menus and races were silent: the DSP
image `j9804ABA8` produced NaN PCM from two SPU arithmetic differences (0 x
extended-range is 0; single precision truncates). Audio images force-include
`src/gt5p_spu_audio_math.h` (`audio_extended_zero_images`, CMake
`GT5P_AUDIO_EXTENDED_ZERO=OFF` rollback); `spu_native_patch.py` scopes the
coefficient constructor calls in round-toward-zero
(`spu_audio_round_zero_calls`, `GT5P_AUDIO_ROUND_ZERO=0` off). Re-run
`spu_native_patch.py` after any SPU lift. Tests: `audio_extended.py`,
`audio_coefficients.py`. See [docs/audio.md](audio.md).

**Headlamp glass (2026-11-16).** The California's black lamps were a scene
read on unit 10 without a snapshot, plus ignored `SET_SHADER_WINDOW` state.
All 16 units now use the self-read path; only units read by the shader
trigger a copy. MSAA becomes dirty after each draw, including after a
mid-pass resolve. WPOS honours the guest origin and pixel centre in both
compiled and interpreted shaders (`RSX_SHADER_WINDOW=0` old coordinates;
`RT_NO_SELFCOPY=1` old copies). Confirmed by the user on 01.04, California
and another affected car. Tests: `rt_self_read.py`, `shader_window.py`
(WARP). See the headlamp entry in [docs/progress-gt5.md](progress-gt5.md).

**Startup status (0.1.10, launcher).** A slow Play start (over 1.5 s to the
game window) shows a status window naming the step (`launcher/start_status.h`,
`PT5_START_STATUS=0` off); every start logs step times to
`<storage>/logs/launcher-start.txt` (in problem reports). The reported
one-minute first start after an update was not reproduced; ask for that file.

**Game copy check (0.1.10, launcher).** Setup, RecompLauncher preparation
and the first start of an older install SHA-256 the disc files the engine
reads (GT.VOL, MOVIE; `launcher/disc_files.h` from `scripts/disc_manifest.py`),
stored per file in `<storage>/disc-check.ini`, after a fast sampled pass (catches encrypted-ISO extractions, #15/#35); play warns (Play anyway/Quit,
exit 3), setup refuses. `PT5_DISC_CHECK=0` off, `PT5_DISC_MANIFEST` for tests,
`--verify-disc` / Verify game files.cmd. Reports carry `GT5P_DISC_CHECK`, the
version and mods. See setup.md "Game copy check"; test in `player_setup.py`.

**Issues #37/#36 (0.1.10, runtime).** lwmutex owner and recursion count
now live in the runtime's lock slot, not read back from guest memory
(`PS3_LWM_HOST_STATE=0` old): a loader request freed while its worker still
locked it wedged the 2.11 main-menu load. Log caps `n++ < N` wrapped after
2^31 calls and reopened (14.8 GB of `[spurs-pm] DMA` lines); they saturate
now. The stall dump lists the last 32 GET_REPORTs (`GCM_REPORT_RING=0` off)
for the open #36 garage freeze. The runtime patch has a second, appended
section for these; see progress-gt5.md. Tests: `lwmutex_host_state.py`,
`gcm_report_memory.py`.

**Script errors end the game (#55/#56/#57/#64, open).** GT5's script engine
reports errors through one routine (`script_error_func`: 2.11 `0x009C3048`,
01.04 `0x00B3FE1C`) that throws a guest C++ exception. `scripts/script_error_patch.py`
(required post-lift step) logs `[script-error] <kind> <file>:<line>: <message>`
and, after the routine composes it (`script_error_compose_ret`), the script
frames (`name:line;...`); `GT5P_SCRIPT_ERROR_LOG=0` off. Guest exceptions
never reached handlers (`__builtin_eh_return` is lifted as a return); now the
port searches the game's tables and delivers to armed catch sites (`guest_eh`
in config/targets.json, 2.11 only: the engine's native-call wrapper
`0x009DA95C`; required post-lift step `scripts/guest_eh_patch.py`,
`src/gt5p_guest_eh.cpp`, `GT5P_GUEST_EH=0` off). #64 is a save car (Kubelwagen,
"!" in the garage) whose data is nil: no script catches it and a console's
search ends in terminate too, so it still exits (cause of the nil open).
See progress-gt5.md.

**Fragment FACING (#30, 2026-11-21).** The decompiler returned 0 for the
RSX FACING input; programs that multiply a normal by it (the Ford Mark IV
body) lost lighting and paint (white instead of red). FACING now reads
`SV_IsFrontFace` with the sign inverted (the port's front is the reverse of
the RSX's; the inverse matches RPCS3); the interpreter takes the same sign.
`RSX_FP_FACING=0` old zero, `=3` uninverted. `RSX_CAP_SMALLTEX=1` dumps a
captured frame's small textures. See progress-gt5.md.

**Player name (#60, 2026-11-21).** `game.player_name` in gt5p_settings.toml
(1-16 letters, digits, spaces, `.-_'`; empty = "User") sets `PS3_USER_NAME`,
which the runtime's current-user name (cellSysutil, cellUserInfo) returns.
Shown on GT Life. F1 > GAME > Player name types it (keyboard; Enter keeps,
Escape cancels; takes effect after a restart). Item rows with `text = true` are typed text.

**Garage thumbnails (runtime, 2026-11-21).** Were noise: 1:1 blits of a
GPU-only surface over 64x64 now read back (`RSX_BLIT_READBACK_LARGE=0` off),
synchronously at the blit by cutting the frame (`RSX_BLIT_READBACK_SYNC=0`:
next frame), and a target that grows keeps its picture (`RSX_RT_GROW_KEEP=0`
old). Textures over a target bind it before sub-viewport captures
(`RSX_SUBVP_RT_FIRST=0`). `RSX_BLIT_READBACK_DUMP=<dir>` dumps readbacks.
See progress-gt5.md.

**Release 0.3.3** (tag `v0.3.3`, commit `341f187`): built and verified
(59.9 FPS packaged HSR, Defender clean), published 2026-11-29;
VirusTotal 1 engine each on the exes (Webroot/APEX heuristics, as 0.3.2). A 2.11 clean build needs `--private` = the `feat-gt5-v211`
worktree (2.11 job captures). See progress-gt5.md.

**Release 0.1.15** (tag `v0.1.15`, commit `bc00f98`): the #30 FACING fix;
built like 0.1.14. VirusTotal: Microsoft `Wacatac.B!ml` on `tourline5.exe`
only (local Defender clean; published with a note, see progress-gt5.md).

**Release 0.1.14** (tag `v0.1.14`, commit `6feca45`): garage thumbnails,
2.11 guest exception delivery, script frames in the log, player name; built
like 0.1.13, VirusTotal clean. See progress-gt5.md.

**Release 0.1.13** (tag `v0.1.13`, commit `dc3143e`): 0.1.12 plus the
script-error log; built like 0.1.12, VirusTotal clean. See progress-gt5.md.

**Release 0.1.12** (tag `v0.1.12`, commit `1c98718`): the 2.11 freeze
(flag kick), 2.11 race audio, car damage border addressing and the texture
slot/stale-texture fixes; built like 0.1.11, VirusTotal clean. See
progress-gt5.md.

**Release 0.1.11** (tag `v0.1.11`, commit `6d66309`): the sync slot fix,
F2 game speed and the PGO antivirus layout; packaged with the VirusTotal
check on. See progress-gt5.md.

**Release 0.1.9** (tag `v0.1.9`, commit `f5732a8`): 01.04 is profile-guided
from a fresh High Speed Ring profile of this commit; 2.11 is not. See
progress-gt5.md. The launcher offers, once, to copy
the 01.04 save into 2.11 before 2.11's first start without its own save
(`offer_104_save`, `PT5_SAVE_COPY=0|1`, `--copy-104-save`; setup-v211.md).
21:9 popup text cut off (GT Life's first Information messages): GT5's text
renderer (`func_00A5D384`/`94`, 2.11 `0x008F53B8`) puts its NDC clip edges
(c[133]) and label mask (c[131]) at x/(W/2) - 1; `ui_mask_patch.py` now
patches them too (`ui_mask_sites`). Reproduce on a fresh save (move the save
folder aside): Cross into GT Life shows the popup.
2.11 now has 21:9 (aspect constants measured: `0x0148EF40`; two copies each
of the UI and scene-camera ones, comma lists in `config/targets.json`); 2.11
loads constants by `lis`+`lfs`, not `d(r2)`. Checked at 1080p/1440p/4K.
Run a 2.11 engine with gt5boot.ps1 as docs/gt5-v211-live-checks.md says.
2.11 now has every 01.04 settings-page feature (measured 2026-11-16, in
`config/targets.json`): Options marker `9/JW/EG`, `top_menu_word`
`0x017E3C88=16` (counts up to 0x16 as the top menu loads, 0 elsewhere;
`0x017E0D1C` looked right but is 2 in races too), `mListBox` vtable
`0x016F4198` (found by its RTTI name `8mListBox`), `movie_screen`. Button
prompts needed nothing: 2.11's button textures match 01.04's hashes.
GT5 Master Mod 2.0.0a (US, data only) runs on 2.11 through the runtime
overlay `PS3_FS_OVERLAY=<mod dir>[;<dir>]` (`cellFs.c`; read-only opens and
stats of `USRDIR/...` prefer the overlay, writes go to the install; unset =
off): banner, Select debug menu, Arcade race. It changes four screen markers;
launcher/F1 support: `launcher/mods.h` installs a ZIP's `PDIPFS` trees
into `<version storage>/mods/<id>` (checks `PDIPFS_ORIGINAL` against the
install; add-ons as `addons/<folder>`), F1 > Game > Mod/Mods hand back by
exit code (`pt5_restart::mod_select|N`, `mods_manage`), and the launcher sets
`PS3_FS_OVERLAY` before each start (`PT5_MODS=0` off; `--mods`,
`--install-mod`, `--remove-mod`). See setup-v211.md "Mods"; test in
`player_setup.py`.
Launcher starts: the installed-data check (`volmap::signature`) reads the
listing only (opening all ~16,700 files took 67 s cold; `PT5_VOLMAP_SIG=1`
old), and `hash()` hashes each file once per run (`PT5_HASH_MEMO=0` off).
2.11 was checked live to load an 01.04 save. Surround output (#21): GT5
mixes discrete 5.1 into its 8-channel port; `AUDIO_OUTPUT_CHANNELS=2|6|8|auto`
(runtime cellAudio/cellAvconfExt; `audio.output`, F1 AUDIO, RecompLauncher
Sound Output) plays it, stereo default; `AUDIO_CHSTAT=1` logs per-channel
levels (audio.md).

**Release 0.1.8** (tag `v0.1.8`, commit `1258f29`): both engines built at
once with `clean_build.py --wait-211` (21 min); see progress-gt5.md. Write
the CHANGELOG entry before building: the ZIP carries it.
Windows 10 "Close
0x80070057" (#16/#18/#19) was a cube texture's faces staged at 256-byte
offsets; faces are now 512-aligned (`RSX_TEX_CUBE_ALIGN=0` old).
`RSX_CMD_CHECK=1` logs commands older runtimes reject (renderer-errors.md):
Windows 11's runtime and debug layer accept some. 01.04 race audio stuttered
since 0.1.6: the 2.11 extended-range audio check is now built only for
targets with `audio_extended_range` (audio.md). Check race audio with
`AUDIO_RATE=1 SPURS_JC_STATS=1` before a release.

**Release 0.1.7** (tag `v0.1.7`, commit `2d6439c`) is 0.1.6 plus the F1
DEBUG page crash fix (issue #17), built the same way with the 0.1.6 profile.
To find a crash in a release engine, relink its build's objects with `/MAP`
(progress-gt5.md, 0.1.7).

**Release 0.1.6** (tag `v0.1.6`, commit `48fbb76`) is the first ZIP with
both engines: PGO 01.04 plus the experimental, non-PGO 2.11 engine
(`clean_build.py --build-211 --elf-211`). Its 01.04 profile came from the
clean build's own lift (the dev `generated/` differed); see progress-gt5.md.

**Release 0.1.3** (tag `v0.1.3`) is 0.1.2 plus the antivirus fix
(runtime env defaults from one table; Bitdefender `Gen:Variant.Lazy`), built
from the 0.1.2 tag, not from main.

**Release 0.1.2** (tag `v0.1.2`) includes the Phase 42 race-freeze fix,
Phase 43 Eiger weather-crash fix and RecompLauncher Easy Setup. It uses the
same clean-build/player-package workflow; only changes on main are included.

**Release 0.1.1** (tag `v0.1.1`) adds the launcher, ultrawide and Phase 40 CPU
work; built and packaged the same way as 0.1.0.

**Release 0.1.0.** DXC is the default guest compiler (`RSX_SHADER_COMPILER=fxc`
for FXC; measurement runs now use DXC's cache folder). Player ZIPs come from
`scripts/release/clean_build.py` (fresh clone of the tag, explicit private
inputs, pinned downloads) and `scripts/release/package_player.py`
(allowlist; never game files). Releases carry the ZIP; the tag is
`v<CMake project VERSION>`.

**DLSS / DLAA (0.2.0, planned, `release/v0.2.0`).** Plan, research and steps in
[docs/plan-dlss.md](plan-dlss.md). Step 1 (scene/HUD boundary, `RSX_SCENE_LOG`,
logging only) is in the runtime patch and measured on 01.04 races; step 2's
matrix layout is measured (`RSX_SCENE_CONSTS`, `scripts/diag/scene_consts.py`);
camera motion vectors work for the main view (`RSX_MV=1`, `RSX_MV_VIEW=<px>|c<amp>`,
mirror open); per-object vectors work too (`RSX_MV=2`, check readback `[mv] check`); camera jitter works (`RSX_JITTER=<n>`, Halton(2,3); sign checked with `RSX_JITTER_FIXED`). Test engines relink the 0.1.11 release objects with only the
backend recompiled (`scratch/dlss-build/relink.py`, from `C:/pt5-release/av-test`).

**Car-list render pass (Phase 44).** Workload 4 (body `0x0196FF40`, four lanes)
is the car-list frame's critical path. GT5 now starts all lanes together
(`SPURS_LANE_STAGGER_MS` defaults to 0 for GT5; `=1` old): car list +9%,
High Speed Ring unchanged. Measured and left off: register promotion of the
hot body functions (`scripts/spu_regpromo.py`, post-SPU-lift step after
`spu_native_patch.py`; `GT5P_SPU_REGPROMO=1`, `=2` check, `=3` A/B) is 14%
slower; `PS3_USLEEP_GCM_WAKE=1` and `SPU_DRAIN_RET_FAST` (on, exact) show no
measurable change. Plan: [docs/plan-gt5-render-pass.md](plan-gt5-render-pass.md).
**Car list: lanes pinned by race scope (Phase 46).** Outside races GT5 pins
workload 4's lanes (the car list's render pass) instead of 0 and 1
(`SPURS_LANE_PIN_SCOPE=1`, set by `src/main.cpp`; `=0` the fixed set;
`SPURS_LANE_PIN_MENU`/`_RACE` name the sets; the renderer reports the scope).
Car list +8 to 18%; races unchanged within noise. `SPURS_LANE_PIN_AB=3`
compares two pinning sets within one boot. Merging the render body's loops
(`spu_region.py`) was exact but not measurable in game; the opt-in FMA copy
adds about 5% more there. `spu_loop_bench.py` now handles routines that leave
through indirect branches (`--ranges`) and several captured routines.
**Eiger Nordwand in rain (Phase 45)** runs ~47 FPS, and no change or
combination beats the default (spread ~5 FPS; `scratch\go.ps1 -Eiger` in the
Phase 44 worktree drives there). Cause, measured by delay injection: one
serial loop in workload 0's body `0x01697100` (LS 0x7F10-0x8948, ~20,000
iterations, ~15 ms a frame) gates workload 1 and the frame; it does not run
at High Speed Ring. Its offline benchmark is `scripts/test/spu_loop_bench.py`
(states from `scripts/diag/spu_capture_patch.py b01697100 7FE0` and
`GT5P_SPU_CAPTURE`, kept in `scratch/`). **`scripts/spu_region.py` is a
required post-SPU-lift step (after `spu_regpromo.py`)**: it merges the listed
loops (`spu_regions`) into one function each with the registers as `__m128i`
locals; exact on the captured states, frames 7.5-8% shorter at Eiger
(`GT5P_SPU_REGION=0` old, `=3` A/B). Faster helpers and `u128` promotion were
not faster; `SPURS_SPU_KICK_WAKE=1` (SPU ready-count stores wake the kernel)
was not measurable and is off. `GT5P_SPU_FMA` takes `1` (all `spu_fma_images`, now four
bodies) or body names (`b0196FF40` = the old `1`); `SPURS_LANE_RETRY_MAX`
and `SPURS_LANE_KICK_WAKE` are measured experiments, off.

**Eiger weather crash fixed (Phase 43).** The SPU lift seeds uncovered code
after unconditional branches in job bodies (`return_gap_seeds`,
`SPU_GAP_SEEDS=0` off); re-lift SPU after pulling. A `[spu-smc] microstep
img=1` line names an unlifted body entry.

**GT5 race freeze fixed (Phase 42).** Lock-line waiters sleep after 1 ms
(`SPU_LOCKLINE_SLEEP_US`, 0 = old spin), so an IDLE-priority PPU holder is no
longer starved: 0 freezes in 6 HSR races against 3 in 5. `[lockline]` names
long holds. Tests: `scripts/test/fzhunt.ps1` (live), `lockline_inversion.py`.

**GT5 ultrawide (Phase 41).** 21:9 works on GT5: `aspect_16_9_float`,
`ui_aspect_16_9_float` and `scene_camera_aspect_16_9_float` are measured for
v104 in `config/targets.json`. Race, car list and menu checked at 1080p/1440p;
other modes are unchecked. Never reuse these addresses for another executable.

**Course Maker (2026-11-14).** Its map-panel colour/depth clear no longer
presents half a frame: scissored display clears are ordered rectangle ops
(`RSX_SCISSORED_CLEAR=0` rollback; `scripts/test/scissored_clear.py`). Private
720p live checks pass at 16:9; 21:9 stops flickering but still has a misplaced
map and clipped right labels. Those aspect-dependent defects remain open.
See [docs/course-maker-investigation.md](course-maker-investigation.md).

**GT5 CPU work (Phase 40).** Five measured SPU-progress wait loops now yield
(`spin_waits`; run `scripts/spin_patch.py` after lifting). GT5 audio uses target-specific CPU-dispatched FMA images
(`GT5P_AUDIO_NATIVE=0` off); the measured render body has an opt-in FMA copy
(`GT5P_SPU_FMA=1`, content fingerprint checked). Native table clears use
bulk writes, retaining the lifted final iteration. Tests: `audio_native.py`,
`audio_math.py`, `audio_gt5.py`, `spu_clear.py`, `spin_waits.py` under
`scripts/test/`.
High Speed Ring tracing found no render-thread pacing sleep, so GT5's
`frame_pacer_sleep_lr` remains unset. See Phase 40 for coverage and limits.

**GT5 screens for the settings page (GT5 Phase 38).** Skip opening movie,
F1 race pause, the Options "PC settings" tag and controller-style button
prompts work on GT5. Their GT5 values are in `config/targets.json`
(`movie_screen`, `screen_roles`, `top_menu_word`, `menu_listbox_vtable`,
`menu_listbox_range`, the `OpeningMovie`/`RaceGrid`/`Options` screen files)
and `assets/glyphs/textures.txt` (GT5 section, `order=rgba`). All are
measured for v104; never reuse them for another executable.

**GT5 race scope (GT5 Phase 36).** GT5 has no `.gpb` screen names, so the
renderer never learned or prepared a race set until its screen files were
measured. `config/targets.json` (`screen_files`, `scope_labels`) names them
for BCUS98114-v104 and `src/main.cpp` sets `PAD_MILESTONE_FILES` and
`RSX_SCOPE_LABELS` from it (`GT5P_RACE_SCOPE=0` off). They are measured for
Arcade races only; never reuse them for another executable. Race members now
leave the menu index (`RSX_PSO_MENU_EXCLUDE_RACE=0` old). Race pack verified
live: see Phase 36. `PAD_FILE_LOG=2` logs every file stat/open, for finding a
screen's marker file. A private test build can be linked from another
checkout's objects without rebuilding the lifted code: Phase 36 notes.

**Parallel draw-miss pipelines (0.1.5, in progress).** `pso-demand` helpers
build queued pipelines beside the `pso-worker`, busiest first, off the PPU
CPUs; queue 1024 with a hash index; learning ring drained in batches.
Switches `RSX_PSO_DEMAND_THREADS`, `_PRIORITY_USES`, `_DEMAND_AFFINITY`,
`_LEARN_BATCH`. Never let a new builder thread share the guest PPU CPUs:
it delays menus. See progress-gt5.md.
GT5's frame thread (guest priority 2240) was mapped to Windows IDLE and
starved for 150-360 ms in the worst frames (WPR trace; `worst_frames.py`,
`etw_frames.py`). GT5 now sets `PS3_PPU_PRIO_LOW=lowest` with
`PS3_PPU_PRIO_LOW_MAX=2240`; lifting the whole band cost ~1 FPS. Shader
builders take `RSX_SHADER_WORKER_PRIO_RACE` (idle) in races.

**Disc-only setup (2026-11-14).** With only the disc folder, the launcher
downloads the pinned official RPCS3 (`rpcs3_*` in `config/pt5-player.json`)
to `<storage>/tools`, installs `INSDIR/DATA000.PKG` by pressing Install through
UI Automation, decrypts, imports, then deletes the tool (`PT5_RPCS3_DOWNLOAD=0`
old behaviour). Never put PS3 keys in the launcher. See progress-gt5.md.

**Player setup (GT5 Phase 37).** `build/tourline5.exe` selects storage, a GT5
disc dump and the 01.04 installed data/executable. RPCS3 can decrypt a temporary
copy. The disc stays in place; installed data is copied/verified into storage.
The default is `%LOCALAPPDATA%\ProjectTourline5`; custom/external storage is
remembered. Change storage copies verified data and preserves the source.
See [docs/setup.md](setup.md). The launcher owns F1 restarts through
`src/pt5_restart.h`; direct developer launches retain their existing behavior.
`config/pt5-player.json` pins the executable identity. Release packaging now
includes the launcher/shortcuts and supports `--stage-dir`; no game files enter
the package. `scripts/test/player_setup.py` uses synthetic identities/processes.

**Split-storage disc access (GT5 Phase 39).** cellFs mapping destinations may
be absolute: do not prepend the writable VFS root to them. This is required
for the launcher's disc selection; otherwise `GT.VOL` fails to open and Options
artwork is missing with both compilers. `PS3_FS_ABSOLUTE_MAPPINGS=0` reproduces
the old mapping. Regression: `scripts/test/cellfs_paths.py`.

## Start here: historical Prologue state (2026-10-21, Phase 108)

Read this section first when picking the work up in a new session on this
machine. Everything below it is the long record; [docs/progress.md](progress.md)
has the evidence, newest phase first (Phase 108 is the latest).

### What works now

- Boots to the main menu (a save exists; a "Confirmation" popup shows on
  News every boot), with the 3D scene behind it, about 30 fps.
- Dealerships: every manufacturer page draws, cars and floor, 22 to 30 fps;
  the page freeze is fixed (Phase 64).
- Arcade, then Daytona: the Race Mode page (the "pit") draws, and the crew
  walk and kneel (Phase 72), about 29 to 30 fps.
- Single Race loads, and the track, ground and stands draw; about 30 fps
  (Phases 69 and 70).
- The opening movie plays when the TV content is visible (Phases 50, 67).
  Menu sound plays.
- 1080p is multisampled, and shadows are softened (Phase 71).
- The 1080p Kyoto menu's black tree rectangles are fixed (Phase 74).
- MSAA depth reaches depth of field, fixing excess menu blur (Phase 75;
  `RSX_MSAA_DEPTH_COPY=0` restores the wrong, empty depth source).
- The race crowd has coloured spectators (Phase 76, `RSX_FOG=0` restores
  raw-coordinate replication). The texture cache now uses 1024 slots by
  default; 512 dropped race texture binds (`RSX_TEX_SLOTS=512` to compare).
- Controller discovery now runs on an SDL owner thread; detached handles are
  retired before rescanning. WASAPI follows default-output changes and retries
  lost devices (Phase 77). `PAD_HOTPLUG=0` and `AUDIO_HOTPLUG=0` disable these
  paths. Isolated recovery checks: `scripts/test/hotplug.ps1`.
- High Speed Ring's heavily speckled road is improved by correct samplers on
  all 16 units and authored compressed-texture mips (Phase 78). Pipeline keys
  ignore unused texture bindings and share identical fragment code across
  addresses; native driver pipelines now persist beside DXBC in `shadercache/`.
  `scripts/test/race.ps1 -Track HighSpeedRing` warms a local race cache.
- Cars no longer draw over the High Speed Ring bridge (Phase 79): scene
  depth survives shadow/colour-only passes, with real guest depth clears
  kept in order. `RSX_DEPTH_KEEP=0` restores the fault. Verified at 1080p/2x
  MSAA; `race.ps1 -IntroShots` captures the introduction. Shared shader
  bytecode also stays in a bounded memory cache (`RSX_DXBC_MEM=0` bypasses).
- Distant grass, hills and road now use the uploaded mip chain in per-draw
  views (Phase 80); previously those views exposed only level zero.
  `RSX_TEX_MIP_VIEWS=0` restores the grain. Loading-list fonts also reset
  reused shadow-pass state before building their glyph atlas
  (`RSX_MASK_STATE_RESET=0` restores missing glyph parts and white blocks).
  `race.ps1 -LoadingShots` captures the list before it disappears.

- Road normal maps now honour TEX `_bx2`, with typed per-channel expansion,
  and compressed road textures stop at their valid mip count on the shorter
  axis (Phase 81). Switches: `RSX_TEX_EXPAND=0`, `RSX_BC_MIP_LIMIT=0`.

- Opening copyright, Sony and Polyphony screens now appear at 1080p (Phase
  82). Size alone no longer substitutes the black frame copy for their
  1920x1080 uploads. `SCREEN_AS_TEX=1` restores the old heuristic; actual
  render-target/display sampling still resolves by address.

- Dark areas no longer pulse together with the title's dither noise (Phase
  83): texel-addressed 2D textures on units 4-15 now receive coordinate
  conversion too. `RSX_UNNORM_HI=0` restores the dark dealership-floor flicker.
  Verified at 1080p/2x MSAA, with menu, 720p and opening-logo checks.
  `scripts/test/unnorm_hi.ps1` checks the actual backend helpers without a GPU.

### Open work, in the order the user left it

**Latest: anisotropic filtering (Phase 133).** The title asks for none
(TEXTURE_CONTROL0 max-aniso 0). The bank's linear and trilinear samplers
are now `D3D12_FILTER_ANISOTROPIC` (`RSX_ANISO`, default 16; F1 GAME >
Texture filtering, `game.anisotropy`). The root signature is part of the
pipeline key, so the first run after changing it rebuilds every pipeline:
captures then show missing draws. That is the rebuild, not a fault.

**Cockpit mirrors (Phase 132).** The cockpit view stamps its
mirror shapes into the scene's stencil (REPLACE, ref 1/3) and draws each
mirror through a stencil test. The glyph-mask redirect
(`rsx_stencil_mask_pass`) took those stamps. It now applies only to the
text's fill and erase ops (INVERT, INCR/DECR_WRAP, ZERO;
`RSX_STENCIL_MASK_ANY=1` old). Draws that test stencil keep their zeta
(`RSX_STENCIL_ZETA=0` old).

**No dither, no banding (Phase 131).** The title's 8-bit colour
targets are kept at 16 bits per channel (`RSX_HIGH_PRECISION`, `rsx_hp()`,
`R16G16B16A16_UNORM`). Guest-memory fills, write-backs and readbacks
convert. The title's dither noise is neutral (a sample of 0.5, expanding to
0): unit 15 in materials, unit 1 in the final tone map
(`RSX_GAME_DITHER=1` keeps it). Draws into the 8-bit display add a +-1-step
triangular noise per host pixel (`RSX_FINAL_DITHER=0` off). Setting: F1
GAME > Smooth colour (`game.smooth_colour`). Open, not caused by this: the
cockpit view's mirrors are black in 8-bit too.

**Race at full width, labels, dither (Phase 130).**

- **Race at full width:** at 1440p and 4K the race scene (the title's
  1280-wide surface, stretched to 1920) is rendered at the full host width.
  Targets record the guest width they hold (`OffRT.gw`, `rt_gw()`), since
  1280 and 1920 now have one host size (`RSX_RACE_FULLWIDTH=0` off).
- **My Page labels:** the cut-off is fixed by the new required post-lift
  step `scripts/ui_mask_patch.py`. `func_00768340` subtracted 1.0 instead
  of the layout's share of the screen.
- **Dither noise:** sampled at host pixels (`RSX_WPOS_NOISE_HOST=0` off).

**4K (Phase 129).** `"2160p"` / `"4k"` renders natively at
3840x2160 (5120x2160 at 21:9, 64/27). Depth buffers and the depth copy grow
past 2048 rows, and zb surfaces may be up to 8192 per side. Warm HSR frame
test: 59.2 FPS (59.3 ultrawide).

**Native 1440p (Phase 128).** `"1440p"` now renders natively
(`RSX_RENDER_HEIGHT=1440`): stage B's scaling is applied in y as well
(`uw_host_h`/`uw_guest_h`, `rs_on()`), and WPOS y goes through
`rsx_alphatest.w`. The game still lays out at 1080p, so the field of view is
unchanged. `GT5P_RENDER_NATIVE=0` renders 1080p and upscales instead.

**Borderless fullscreen and 1440p (Phase 127).** F1 VIDEO > Window
(`video.window`, `RSX_WINDOW_MODE=borderless`) and Resolution 2560 x 1440
(`"1440p"`, 3440x1440 at 21:9). The backend's output pass scales the
render into a swap chain of another size (`RSX_OUTPUT_SIZE`,
`RSX_OUTPUT_PASS=0` off, `RSX_OUTPUT_FILTER=linear`). 1440p renders at
1080p (2580x1080 ultrawide: `RSX_ULTRAWIDE_ASPECT`, aspect 43/18).

**Ultrawide scene cameras and opening screens (Phase 126).**
The menu background, dealer and pit cameras take 16/9 from
`scene_camera_aspect_16_9_float` (`0x01280924`), now patched too
(`GT5P_ULTRAWIDE_CAM=0` off). Full-screen images uploaded to main memory
(copyright, Sony, Polyphony) are pillarboxed by the vertex shader
(`vp_posoffset.w = -0.75`, `RSX_ULTRAWIDE_PILLAR=0` off).

**Ultrawide renders natively (Phase 125).** For 21:9 the
backend makes the title's full-screen targets 4/3 wider (`uw_host_w`,
`s_gw`/`s_gh` are the guest's display), scales viewports, scissors, depth
clears, readbacks and WPOS, and presents 2560x1080 1:1 (`RSX_ULTRAWIDE=2`;
`GT5P_ULTRAWIDE=anamorphic` is stage A).

**Ultrawide setting (Phase 124).** F1 VIDEO > Aspect ratio, or
`video.aspect = "21:9"`, turns ultrawide on (restart needed).

**Ultrawide step 3 (Phase 123).** `GT5P_ULTRAWIDE=1` also patches
the menus' UI aspect (`ui_aspect_16_9_float`), so the game centres menus at
16:9. Full-screen dims and fades are stretched to the 21:9 edges by the
vertex shader (`vp_posoffset.w`, `RSX_ULTRAWIDE_EDGES`). Open: the My Page
label cut-off, and the F1 page and movie still stretched.

**Ultrawide stage A (Phase 122).** Run it with
`GT5P_ULTRAWIDE=1 GT5P_RESOLUTION=1080p`. The port patches the aspect at load
and the backend makes the window 21:9 (`RSX_ULTRAWIDE`); the swap chain
stretches the 16:9 frame over it. Races and the dealer are correct and
nothing is culled at the edges. Menu 2D is stretched (step 3). Native-width
targets are stage B.

**Ultrawide step 1 (Phase 121).** The game's aspect ratio is one
table entry, `aspect_16_9_float` (`0x01287DD0`), read once at boot by
`func_007AE548`. Writing 64/27 there at load (`GT5P_POKE_BOOT=01287DD0=4017B426`)
gives the race camera a 21:9 projection with the same vertical field of view,
and the race HUD then lays itself out centred. Menus keep their full-width 2D
layout. Next steps are in [docs/plan-ultrawide.md](plan-ultrawide.md).
New tools: `GT5P_POKE`, `GT5P_POKE_BOOT`, `RSX_CAP_VPFULL`.

**Rebindable keyboard (Phase 120).** The settings file has a
`[keyboard]` section and the F1 page a Keyboard tab (Cross/Enter, then the
key; a key in use swaps; Defaults). Both go through `PAD_KEYMAP`
(`cross=Z,...`). The code is `src/gt5p_keymap.*` and cellPad's
`pad_keyboard_set_vk`. The key art follows the bindings.

**Button prompts follow the controller (Phase 119).** Kenney's
CC0 art (`assets/glyphs/kenney/`) is painted over the game's button
textures, which are listed by content hash in `assets/glyphs/textures.txt`:
the 52x52 Cross by "Enter", the 460x720 button-assignment diagram and
its 14 red highlight rings (redrawn around the new icons). The
backend hook is `rsx_tex_set_replacer`, and the cellPad device is
`g_pad_device_family`. A PlayStation pad keeps the original art.
Switches:

- `GT5P_GLYPHS=auto|playstation|xbox|nintendo|keyboard|0` (F1: INPUT >
  Button prompts);
- `RSX_TEX_REPL_DUMP=<dir>` finds new hashes;
- `GT5P_GLYPHS_CYCLE` tests the live switch.

**Tunnel lighting fixed (Phase 118).** The title meters exposure from
a 16x8 block it blits (NV3089) out of a GPU-only surface; our blit copied
stale guest memory, so adaptation never ran. Such blits now record a
readback in command order (`RSX_BLIT_READBACK=0` off). Draw records are
reused: new draws must clear `readback`. Non-window-sized targets get their
own depth buffer when they depth-test (`RSX_RT_OWN_DEPTH=0`), fixing the car
reflection probe; its cube copies a face skipped while bound later in the
frame (`RSX_CUBE_RT_ONCE=1` old). Tools: `rdoc_expo.py`, `rdoc_vlit.py`, `rdoc_smalldraws.py`,
`GT5P_WATCH=addr>off`, `RSX_SKIPDBG_FP`.

**Settings in a race pause it (Phase 117).** Opening the page
while racing presses Start for the title (cellPad `g_pad_inject_buttons`),
unless a pause bar or grid menu is shown: found by scanning guest memory for
mListBox (`menu_listbox_vtable`). `GT5P_SETTINGS_PAUSE=0` off. New
diagnostics: `GT5P_MEMSNAP` + `scripts/diag/memsnap_diff.py` (find state
variables by memory diff), `GT5P_WATCH`, `GT5P_SETTINGS_TOGGLE_AT`,
`race.ps1 -ExtraHold`.

**Settings page as a game settings popup (Phase 116).** Copies the
game's "Steering Settings" popup (value boxes, drop-down buttons and lists),
pages switched with L1/R1. `settings_test.ps1` presses Page Down to reach
the Shaders page.

**Game-style settings page; Escape asks (Phase 115).** The page
copied the game's Options screen and pill buttons, measured from 1080p
shots; Escape shows a copy of its Confirmation popup ("Quit Gran Turismo 5
Prologue?", `GT5P_ESC_CONFIRM=0` closes at once). Test:
`scripts/test/quit_confirm.ps1`.

**Settings page in the game's picture (Phase 114).** F1/PS now
draws the page into the frame (backend `rsx_d3d12_overlay_set`, blended
before present), styled like the game's popups; on the game's own Options
screen a "SELECT PC settings" tag opens it with Select. Escape no longer
closes the game while it is up. Switches: `GT5P_SETTINGS_UI_LEGACY=1` /
`RSX_OVERLAY=0` (old window), `GT5P_OPTIONS_HINT=0`, `GT5P_SETTINGS_UI_ALPHA`;
`GT5P_SETTINGS_UI_DBG=1` prints each screen script. `settings_test.ps1
[-Legacy]`. Still open: the dark tunnel interior.

**Barrier fixed; stale pipeline blobs found (Phase 113).** The
native pipeline blob key left out the root signature (static samplers), so
blobs from older builds served old sampler setups: this, not saturation, was
the road streaking of Phases 94/97. The key now includes it
(`RSX_PSO_KEY_RS=0` old key); fragment source saturation is the default
(`RSX_FP_SOURCE_RANGE=0` legacy), fixing the black barrier (user-confirmed).
The tunnel interior is still dark. Diagnostics: `RSX_FP_SATLOG`,
`RSX_FP_SAT_OPS`, `RSX_FP_SAT_PROG`, `RSX_FP_SAT_VIS`.

**Native sorted walk; SPU interrupts measured (Phase 111).** The
race workloads' sorted-list insertion (body 0x0133A700, 0x43E8) now runs
natively (`src/gt5p_spu_native.c`, hooked by the new required post-lift step
`scripts/spu_native_patch.py`): workloads 5/6 ~11.2 -> ~9.2 ms a pass in an
A/B within one boot; `GT5P_SPU_NATIVE=2` checks every walk against the
lifted code (0 mismatches in millions). The dealer's SPU interrupts are only
~2.5% of render-lane CPU (`SPU_IRQSTAT=1` now reports cycles): not worth
reworking. The rest of its 40% runtime share is call/return dispatch.

**SPU profile, where rewrites would pay (Phase 110).** Ferrari
dealer render workloads 0/1 take ~29-30 ms a lane pass (SPU-bound at 30
FPS): 60% body b01376080 (0xF8C0 18%, rest spread), 40% runtime, with ~33,000
SPU interrupts/s from the job manager's tag-update events. Race workloads 5/6
are 90% body 0x0133A700, 40% in one sorted-list walk at 0x43E8/0x43E0 (68-byte
nodes, float key at +60). `spu_fi` is now SSE (bit-identical, `-DSPU_FI_SCALAR`
for the old): race workloads 5/6 11.0-11.4 -> 10.0-10.5 ms. New tools:
`SPU_IRQSTAT=1`, `SPU_EXP_AB=1` with `g_spu_exp` (`abcyc.py --key exp`),
`scripts/diag/widprof.py` (sums `GT5P_SAMPLE_WID` tables by function and image). See Phase 110 for the plan.

**Hood-camera audio fixed; controller during tests (Phase 109).**
Sound cut out in the hood camera: the mixer's IIR filter (image j65DD2F53,
0x1E8) ran on denormal floats, which x86 computes ~100x slower and the SPU
flushes. Threads that run SPU code now set MXCSR FTZ/DAZ (`SPU_FTZ=0` off):
hood camera 35-42% silent blocks and ~6 underruns/s -> 0. Backward transfers
in job images and bodies are now direct tail calls too (`lift_spu_jobs.py`;
`SPU_CHAIN_BACK=0` at lift or run time off): workloads 5/6 ~14% less lane
time. Test runs merge a connected controller and the keyboard into the
`PAD_HOLD` script (`PAD_HOLD_MERGE=0` script only). Open: the post-race
replay shows about four overlaid frames and a noise strip on the right edge
(F8 reports from process 34220).

**FIFO walk trimmed (Phase 108).** Changes, each with an off switch:

- Hot data methods (immediate vertex data, transform constants) skip the
  dispatcher's long test chain (`RSX_HOT_METHODS=0`).
- Immediate vertices copy only the attributes the vertex program reads
  (`RSX_IMM_MASK=0`).
- Fragment constants no longer clear a 32 KB block on every draw
  (`RSX_FPK_FAST=0`).

Walk 7.75 -> 6.65 ms per frame. The frame test is now at its ceiling:
59.5 FPS, median 16.6 ms, p99 20 ms, 1% of frames late. `RSX_DRAWPROF=1`
splits draw recording by stage.

**Inline memory access, chained SPU bodies (Phase 107).** The build
now defaults to `GT5P_VM_INLINE=ON`. Out-of-line `vm_read*`/`vm_write*` were
about 65% of the race render thread's CPU (14.1 -> 5.8 ms a frame). The exe is
176 MB, and changing the option recompiles every lifted chunk.
`lift_spu_jobs.py` now chains forward transfers in job bodies as well as job
images (`--chain` updates an existing `generated/`; `SPU_CHAIN_BODIES=0`
skips). This cut the race's one-SPU workloads 5/6 (body `0x0133A700`, the
frame's critical path) from 17 to ~6 ms. Frame test: 59 FPS, 3% late, p99
~27 ms. `GT5P_SAMPLE_WID=<wid>` profiles one workload's SPU code.

**The title's frame pacer (Phase 106).** The render thread pads each
frame with a sleep up to the slowest of its last four once one passes a
vblank (`func_007AF300`, sleep returns to `0x00B24AF4`). Our ms-scale jitter
made it copy every hitch onto the next frames. That sleep is now skipped
(`frame_pacer_sleep_lr` in `config/targets.json`; `GT5P_PACER_PAD=1` keeps
it). Frame test 55 -> ~58 FPS, ~14% -> 7-9% late, p99 ~43 -> ~30 ms. Game
speed is unchanged, and the rolling start still runs at 30.
`scripts/diag/rtsplit.py` splits render-thread frames (timeline `C`/`Q`).

**Frame-time test and a cheaper FIFO walk (Phase 105).**
`race.ps1 -FrameTest` is the 60-FPS pass/fail number: 60 s of HSR racing
after the rolling start, with FPS, p99, % of intervals over 20 ms and walk
per frame (`GT5P_FRAME_LOG`). The walk is CPU work, not waiting. A method
fast path (`GCM_WALK_FAST=0` off) and NOP-loop parks (`GCM_NOP_PARK=0` off)
take it from 12.5 to 9.8 ms/frame. The SPU jobs park the walker on 31 NOPs
plus a JUMP back, which it used to lap ~5,500 times a frame; never skip
those runs fast (the circling watchdog then drops the SPU lists). Frame
test: 51.6 -> ~55 FPS, 27% -> ~14% late. Remaining walk: ~5.6 ms of draw
recording (`RSX_VTX_SKIP=1` drops draws: 4.2 ms walk, 58.8 FPS). The
resident pipeline cap is 8192; menus have their own shader pack.

**Memory (Phase 104).** Private bytes overstate RAM: the NVIDIA
driver backs every GPU allocation with equal page-file commit that is never
resident, so read the working set (F8 now leads with it). Per-frame buffers
follow measured peaks: `RSX_DRAW_CAP` 6144 (was 12288) and raw vertices 48 MB
(`RSX_VTXGPU_MB`, was 96). Race working set 2.84 -> 2.59 GB, FPS unchanged.
The 1 GB mapped view in the process is NVIDIA's own shader cache file.

**Race-start stalls (Phase 103).** The user's 0.6-1.3 s race-start
stalls were the replay thread reading shader bytecode one file at a time from
a 54,000-file cache: 4.9 ms per cold read, with little RAM free to keep them
warm. Races now record their shaders into `shadercache/race-shaders-v1.pack`
and read it back in one read at loading (`RSX_SHADER_PACK=0` off): replay
shader reads 9.1 s -> 0.8 s per run. Race preparation was also turned away by
the 4096 resident cap (menu 1449 + race 3922); `RSX_PSO_RACE_EVICT=1` makes room
but adds 12.6 s of loading, so it is opt-in. See Phase 103.

**Race slow motion fixed (Phase 102).** The race clock ran at
0.38-0.55 of real time: the title advances its simulation from a timer that
its IDLE-priority timer service ("Main Thread", loop at `0x913270`) fires, and
two guest CPUs left it too little time. Guest threads now get both hardware
threads of two cores (`PS3_PPU_CORES=topo-ht`, default; `=topo` previous):
clock 0.97. **The rolling start is meant to be 30 FPS (user).** Vblank ticks
run on their own thread (`GT5P_VBLANK_THREAD=0` reverts); they had waited out
13-17 ms FIFO walks. The generic vertex buffer is 64 MB per half
(`RSX_VPVB_MB`; 320 old): about 1 GB less private memory. F8 reports add
process memory and buffer peaks. `race.ps1 -RaceShots <n>` with the HUD timer
measures game speed. Race windows of 40-56 FPS remain. See Phase 102.
The roadmap to a locked 60 with upscaling headroom is
[docs/plan-60fps.md](plan-60fps.md).

**Toward 60 FPS in races (Phase 101), not reached yet.** One-SPU SPURS
workloads now run on lane threads instead of blocking the kernel
(`SPURS_SINGLE_ASYNC=0`). Guest spin waits on SPU progress yield via a new
required post-lift step, `scripts/spin_patch.py` (`GT5P_SPIN_YIELD=0`); they
had starved Main Thread (host IDLE priority) on the two guest CPUs. Per-frame
vertex/index/constant buffers are mirrored in video memory by a copy list each
frame (`RSX_VRAM_FRAME=0`). Timeline frames 25.8 -> 17.5 ms in a race window;
introduction GPU time 12-15 -> 6-10 ms. The introduction still locks to 30 FPS
(render list passes ~14 ms, FIFO walk ~17 ms/frame). `race.ps1 -Cpu` and
`scripts/diag/rdoc_gputime.py` are the new measurement tools. See Phase 101.

**Review fixes (Phase 100).** Startup preload now prepares the learned
menu set, then the race set, and stops; race loading cancels it
(`RSX_SHADER_WARMUP_SCAN=1` restores the full directory scan). Draw-miss
pipelines no longer stay in the resident set (`RSX_PSO_RETAIN_DEMAND=1`);
`RSX_PSO_RESIDENT_MAX` lowers the cap. Recipes unused for 14 days of play are
pruned and both indexes compacted newest-first at worker start
(`RSX_PSO_RECIPE_KEEP_DAYS=0` disables). Texture staging buffers are freed
after 120 idle frames (`RSX_TEX_UPLOAD_KEEP=0` keeps them). Audio uses device
notifications instead of 500-ms polling (`AUDIO_HOTPLUG_POLL=1`). Measured at
1080p/2x HSR with preload on: about 265 MB less mean private memory, startup
preparation 9.3 s instead of 36.7 s, no race recipes rejected. The open
rendering bugs below were deliberately left alone. See Phase 100.

**Background startup warmup (Phase 99).** With startup warmup and async
pipelines enabled, the present owner queues the preparation pass and releases
startup immediately. The existing below-normal worker services live draws
first, learned opening/menu recipes next, then the remaining recipes. Race
loading interrupts the remaining startup pass. Membership:
`shadercache/warmup-v1/menu-v1.txt`, learned during boot/menu visits; preserve it.
`RSX_SHADER_WARMUP_BACKGROUND=0` or `RSX_PSO_ASYNC=0` selects legacy blocking
startup. Precompile-only completion remains blocking. No new F1 toggle: existing
Preload known shaders help now describes background behavior. One native call
cannot be preempted; first visits still learn and may show late details.
`pso99-movie` shows copyright and movie frames while preparation runs for 27 s;
`pso99-menu-priority`/`pso99-menu-ui` prepare 132 menu records first, then reach
visible Kyoto/menu UI. WARP scheduler/shutdown, four real preload fixtures and
23 settings/export checks pass. See Phase 99 for limits and evidence.

**Latest: race loading preparation / async pipelines (Phase 98).** F1 now has
Background pipeline creation (`video.pipeline_async`, `RSX_PSO_ASYNC`) and
Prepare race pipelines (`video.race_preload`, `RSX_RACE_PREWARM`), both default
On. Guest native pipeline creation uses one bounded worker; pending draws use
the existing asynchronous-shader policy. Limits: 256 queue jobs, 64 MiB copied
sources, 4096 resident pipelines. Both switches accept 0 for rollback.
The loading script waits up to 30 s for the learned race set while render/audio
continue (`RSX_RACE_PREWARM_WAIT_MS=0` disables waiting). This is a shared set
of observed race states, not per-track exhaustive discovery; first visits can
still show late details. Index: `shadercache/warmup-v1/race-v1.txt`; preserve it.
The learn run records 1059 recipes; `pso98-warm2` makes all ready with zero
rejections during loading, reaches gameplay at 1080p/2x. The user accidentally
closed the preceding warm run; do not diagnose it as a crash. FPS samples are
not controlled benchmarks. Synthetic production-queue WARP, settings/export,
F1/restart, startup-preload and texture/mirror regressions pass. F8 now reports
queue state and copied-source memory; pipeline counts include cached driver
creations. See Phase 98 for ownership, timeout, shutdown and validation limits.

**Latest: rolling-start reports and saturation (Phase 97).** Five F8 ZIPs
from process 1592 are in `logs/debug/` (19:23:58-19:25:32). Intro submission
gaps reach 852 ms; the final report has a 704 ms gap and 118 new pipelines
without additional completed bytecode. `scripts/diag/debug_pacing.py` reads
the ZIPs directly. Cached driver calls now enter busy/timing diagnostics;
`RSX_PSO_HITCH_MS` defaults to 50 ms (0 disables log lines). Phase 98 adds
asynchronous driver creation; this earlier phase was diagnosis. User warmup is
on; measurement scripts
normally disable settings and must explicitly enable it for comparisons.
Source saturation can now be tested independently: `RSX_FP_SOURCE_RANGE=0`
or unset is legacy, `1` full experimental ranges, `2` saturation only. The
saturation-only run still streaks roads; rollback has normal asphalt. Keep
both candidates opt-in. GPU arithmetic tests pass, not full rendering acceptance. Exact barrier appearance and tunnel lighting remain open; road streaks
also remain. Retained RPCS3 road replay is not a matching tunnel reference.

**Latest: wheel volume textures (Phase 96).** The Golf's spinning-wheel
material uses 32x16x8 and 64x64x8 textures. The backend previously uploaded
only their first plane and sampled XY. It now decodes/uploads full volumes,
uses Texture3D/XYZ and keys profiles by volume units (`RSX_TEX3D=0` rollback;
`RSX_TEX_DIMDBG=1` traces dimensions). CPU and WARP tests pass; a live race
capture confirms full resources and wheel bindings. Close Golf side-view
acceptance is still required; a fully covered wheel-centre pixel is not proof
of correct gaps. See Phase 96 and `scripts/test/volume_textures.ps1`.
Tunnel lighting remains open; keep the existing tunnel captures.

**Latest: mirror depth-clear reuse (Phase 95).** The speed-hint glyph mask
reuses scene depth at `02420000`; stale cached mask ownership discarded the
mirror-protecting depth-zero clear. Real scene depth clears now survive that
reuse (`RSX_DEPTH_CLEAR_REUSE=0` rolls back). Helper regression and all 17
export cases pass; a live post-bridge shot retains the mirror sky. Bounded
trace: `RSX_CLEAR_TRACE=1`. Tunnel lighting and blue Golf rims remain open.
Retained tunnel captures are `scratch/rdoc/graphics94-manual_frame{10164,10650}.rdc`;
do not ask for another tunnel drive. The exit capture's wheel shader uses
procedural spinning-wheel coverage and is a different material from the Golf.
The user supplied two Golf captures (`graphics95-golf_frame{7330,8018}.rdc`). Since Phase 109 a connected controller
and the focused window's keys play over a `PAD_HOLD` script (`PAD_HOLD_MERGE=0`: script only).
`RSX_FP_SOURCE_RANGE=1` remains experimental. A default-off run also showed
road streaks, so Phase 94's apparent correlation was not exclusive evidence.
Tests: `scripts/test/depth_clear_reuse.ps1`, `scripts/test/debug_export.ps1`.

**Latest: audio worker headroom (Phase 93).** Profiling identifies three hot
audio images, especially image 4's DSP loops. Windows/Clang builds compile
private FMA copies of images 4/7/9, selected before SPU workers start only when
CPU and OS support AVX/FMA. `GT5P_AUDIO_NATIVE=0` restores the portable images.
A quiet HSR race measured 78.2% of a core on the sound worker against 92.0%
portable in 25-second CPU windows. See Phase 93 for underrun and FPS limits.
Native arithmetic matches scalar `fmaf` across six million tested lanes;
dispatch/registry tests cover unsupported hardware and exact image matching.
No generated source is tracked; wrappers live under `build/`.
The user's screenshots show about 12 GB RAM in use without the game, 15 GB
with it on this 16 GB system. Memory pressure may contribute to pauses, but
the screenshots do not prove paging caused a particular freeze.

**Latest: captured render-queue corruption fixed (Phase 92).** The runtime
duplicated the workload pointer into both halves of SPU r4, accidentally
enabling WWS profiling against the live job queue. Lane 4's final profiling
write clipped the first two job pointers from `2A...` to `0A...`; those jobs
then left unfilled FIFO blocks. A retained pause capture identifies the exact
missing block, descriptor, profiling writeback address and matching payload.
Passing the actual argument high/low words disables profiling when its high
word is zero, preserving the queue. `SPURS_PM_ARG64=0` restores the defect.
`scripts/test/spurs_arg.py` reproduces both progress-row/first-job overwrites
and clipped pointer bits with the real lifted routines and synthetic memory;
corrected/default modes and a separate valid profiling buffer pass.
Corrected 1080p/2x HSR reached ResultRoot after the driven two-lap race,
with no 350-ms stall snapshot in 240 seconds of sampling. The user reports
that it ran much better. A default-path Daytona run completed 180 seconds
without the ring deadlock, with one brief caught-up-FIFO gap; the car ended
stopped off-track, so its 60-FPS median is not a driving benchmark.
Earlier Phase 64's "bookkeeping" interpretation
was incomplete: those writes are optional profiling with a bad pointer.
Read Phase 92 before revisiting ring-size/shared-ring theories. Phase 93 reduces
sound-worker load; remaining audio underruns and stable 60 FPS are open.

**Loading freezes and core placement before Phase 92 (Phase 91).** An inline graphics
callback could signal before syscall 107 queued its waiter. It now pumps after
queuing/releasing the mutex (`PS3_COND_DEFER_GCM=0` restores old ordering);
`scripts/test/cond_callback.py` reproduces the old defect and passes the fix.
At that phase loading freezes and one/two/one-second driving pauses still occurred.
The user reports driving freezes later in lap two and just before lap one's
finish line; a fixed lap-transition trigger is unproven. `snapshot91`'s final
shot reaches lap 2 at 0'23.088 without a stall snapshot, but not a full finish.
Follow output-ring head/label ownership and the parked command's producer next;
never skip unfilled FIFO commands. Default PPU placement is now
`PS3_PPU_CORES=topo`; `=3` restores the previous shared-core placement.
Individual 1080p HSR medians: 33.50 FPS legacy, 46.50 topology, 54.07 topology
plus callback fix; these sample changing scenes, not a precise A/B gain.
Modern dealership checks remain about 30 FPS either way. Priority mapping stays
enabled. Diagnostics: `GT5P_STALL_MS=350`, `GT5P_STALL_STACKS=1`,
`PS3_SC_CONTEXT=1`, `PS3_COND_TRACE_ID=106`. Read Phase 91 before repeating
experiments; failed FMA/label-wait experiments were removed.

**Eiger lag, audio chopping and recurring freeze (Phase 90).** Report
process 40872 reproduces London's 1/2/1-second command-production gaps with
shader busy/pending both zero and no device loss. Its `spurs-jc` thread is
97-99% of a core. This run also captured 156 MB of verbose per-job logging;
`PS3_VERBOSE` was unset, so redirected IDE/export output enabled it implicitly.
Startup now defaults `PS3_VERBOSE=0` for every output type; F1 Runtime log On
or explicit `PS3_VERBOSE=1` still restores full tracing. Debug export remains
useful with Runtime log Auto/Off. Paired 1080p dealer runs recorded 25 audio
underruns with verbose logging versus zero with the corrected default, and
chain job time fell from roughly 80-98% to 40-50%. These are not Eiger FPS
measurements. A quiet 1080p High Speed Ring race still reaches 95-98% chain
busy with five audio underruns, so race-mixer throughput is also open. Quiet
runs still hit unfinished FIFO blocks: the rendering freeze is open and must
not be described as fixed by logging/precompilation.

**Xbox/keyboard prompt assessment:** [docs/plan-input-glyphs.md](plan-input-glyphs.md)
records current bindings and the proposed asset/input/settings work. No prompt
atlas or font codepoint has been identified yet, and no glyph setting is enabled.
Keyboard currently acts as a fallback only; automatic device switching also
requires input arbitration while a controller stays connected.

**Experimental Vulkan feasibility:** [docs/plan-vulkan.md](plan-vulkan.md)
assesses the existing Linux-only runtime backend, Windows integration, GT5P
feature gaps and acceptance gates. This is a plan, not an enabled renderer.
The next proposed task is isolated Windows bring-up; D3D12 remains the default.


**Offline game-shader preparation (Phase 89).**
`scripts/precompile_shaders.py` and [docs/shader-precompile.md](shader-precompile.md)
are the workflow. SHDS fragment tables were located in the ELF and unpacked
MDL3 assets. The disc inventory has 14465 records / 8142 distinct raw payloads
in 1115 bundles; the executable alone has 52 records / 51 payloads. Do not
track catalogs, bytecode, external unpacker source/keys or the source index.
GTToolsSharp is an external local unpacker, not a source dependency.

Preparation uses the real backend text generator/async compiler before guest
entry and exits (`GT5P_SHADER_PRECOMPILE_ONLY=1`). Normal play learns source-state
profiles in `shadercache/fp-profiles-v2/` (`RSX_SHADER_PROFILES=0` disables).
The default offline pass applies up to 64 learned profiles with matching
texture-unit usage; `--profile-limit 256` increases coverage and
`--all-profile-combinations` is a slower broad cross-product. Base-only
preparation barely helped the dealership test: do not claim that inventory
size proves useful cache coverage. The same decoded programs with observed
states avoided compiler work: a paired 1080p dealership route with an offline
scene catalog produced 191 new DXBC entries versus 294 without it (35% fewer).
Both used 15 s settle; this is not an FPS benchmark or London verification.
The player's normal cache now has about 35000 newly prepared DXBC entries.
Native PSOs,
vertex programs, runtime-generated/fixed-up programs and unseen states remain
open. Some raw payloads fail validation or have out-of-bounds register
references; these are logged/skipped, not complete coverage.

`RSX_FP_CATALOG` optionally records live raw programs for local matching. Its
hot-path seen cache is essential; an initial filesystem lookup on every draw
dropped throughput badly and was fixed before shipping. It defaults off.
Tests: `scripts/test/shader_library.py` (synthetic) and
`scripts/test/shader_library_runtime.py` (real compiler, isolated scratch cache).
`--compile-only` resumes an existing catalog, preserving completed entries.

**London pauses and startup preload (Phase 88).** Two exports from
process 13712 (`27320247aa00`) overlap the same stall sequence. Early hitch
samples often have shader compilation active; the later 1/2/1-second gaps
have busy=0/pending=0, almost all time in idle waiting, and a FIFO parked on
an unfinished `FFFFFFFF` command block. Render SPURS groups are idle with no
ready work. This narrows the long freeze to command production, not a proven
shader or GPU fault; the producer/guest scheduling cause remains open. Do not
skip the unfinished block to force progress. Use
`scripts/diag/debug_reports.py logs/debug --pid 13712` for the evidence.

F1 VIDEO now offers **Preload known shaders**, default Off,
`video.shader_warmup` / `RSX_SHADER_WARMUP=1`; restart required. Normal play
records derived pipeline recipes under `shadercache/warmup-v1/` (never track
them); `RSX_PSO_RECIPES=0` disables recipes. Preload prepares up to 4096 known
pipelines before guest execution and retains them for normal lookups. New
variants still compile later; this is not exhaustive shader discovery. Keep
the shader cache enabled. Old caches learn recipes on the first new-build run.
The old "Precompile shaders" option is now "Background shader compilation";
its TOML key/behavior is unchanged. Verified: 333 known PSOs loaded in 344 ms,
256+ memory hits en route to a working 1080p dealership; invalid recipe and
truncated bytecode safely skipped. More startup time and RAM; leave opt-in.
Checks: `scripts/test/shader_warmup.py`, `scripts/test/settings_test.ps1`,
`scripts/test/debug_export.ps1`. Full London race comparison still needed.

**Earlier test reports (Phase 87):** the user reports stutters and a recoverable
black/frozen image during ordinary driving while physics continues, missing
replay controls even after input, and a dark High Speed Ring tunnel. These are
open. Five exports from process 35540 show both expensive early presents and
later 1/2/1-second delivery gaps not explained by the old timing categories.
Do not call either a shader-compilation diagnosis. New exports include
`hitches.txt`: up to eight live state samples during gaps over 250 ms, only
while Debug export is On (`GT5P_HITCH_CAPTURE=0` disables). Report v2 adds idle,
vblank and flip timings. `scripts/diag/debug_reports.py logs/debug --pid 35540`
summarises the original reports without extracting game images.

The missing 1080p track-map outline has a measured fix: MAIN texture offsets
must not alias LOCAL render targets (`RSX_RT_LOCATION=0` restores the fault).
The source outline was intact; the GPU sampled an old 1920x1080 target instead.
A moving 1080p race now shows the outline. Replay controls and tunnel lighting
have not been verified fixed by this change.

**Also open: High Speed Ring at 1080p can corrupt during the grid preview.** The
user's new screenshots show large pale planes and broken grid text after an
initially correct preview. This is still open; the screenshots alone cannot
establish whether presents stopped or which data became corrupt. Phase 86 adds
an opt-in diagnostic export: F1 settings, DEBUG, Debug export On; then F3,
Export debug report (or F8 while F3 is visible). Attach the ZIP from
`logs/debug/`. Enable it before reproducing to retain recent logs. It applies
live and defaults Off; `GT5P_DEBUG_EXPORT=0` disables it, and no environment
value can enable it without the settings option. Tests: `scripts/test/debug_export.ps1`.

**High Speed Ring water appearance is closed (Phase 85):** the user compared
it with RPCS3 and confirmed the same dark appearance there. No colour or
filtering change was shipped. Capture diagnostics now save sampler registers
with each draw rather than consulting later live state; see Phase 85.

The preceding Daytona idle-grid blackout stopped
reproducing for the user once heavy shader compilation ended. A warm three-minute
grid idle followed by a moving Daytona race passed (Phase 84); cold-cache
reliability is unverified. High Speed Ring still reproduced the older race-start
stall. `race.ps1 -GridIdleSeconds 180 -IntroShots` records the idle/entry sequence
and now rejects an FPS sample interval with no actual presents.

The previous report is **menu/dealership flicker**, most apparent in the dark
lower-left dealership floor. Phase 83 corrects the spatial dither coordinates:
a ten-frame control restores the broad near-black pulses; the fixed patch's
brightness range is about 91% smaller. This fixes coherent brightness flicker;
ordinary fine-edge aliasing at 2x MSAA is a separate quality limit. Read Phase
83 for the GPU evidence and comparison commands.

The previous report is **High Speed Ring's remaining road-surface bands**,
compared with RPCS3 (ignore the reference screenshot's HDR brightness).
Phase 81 fixes ignored TEX `_bx2` normal expansion (`RSX_TEX_EXPAND=0`
restores it) and excess compressed mip levels (`RSX_BC_MIP_LIMIT=0`).
The lighting atlas itself matches RPCS3. Its reusable local reference is
`scratch/rdoc/hsrroad-reference.rrc.gz`: replay it with RPCS3's
`--rsx-capture` option instead of repeating live race navigation. It was
saved with Alt+C and inspected under RenderDoc. Read Phase 81 for exact
pixels, diagnostic files and validation limits. The final 1080p preview
capture verifies signed normal decoding and reference mip counts; full-race
verification was blocked by start stalls, also seen with both switches off.
Earlier reports were **pixelly backgrounds and broken loading fonts**,
following High Speed Ring's loading/compilation, 60 fps and race graphics
request (Phases 78-80). The font atlas, scenery mip views, bridge
occlusion, road corruption and redundant pipeline builds have
fixes; a verified 720p/2x-MSAA race measured a median 41 fps over 25 s, not 60.
Other black materials/geometry in the race remain to investigate. Beware
benchmarking the starting-grid preview: Start at `QuickArcadeRoot+5000`, with
retries, and inspect the final shot for the racing HUD. Dropping all draws
also removes the HUD, so that alone cannot confirm the race actually started.
The PPU-inline experiment was not adopted then; since Phase 107 the build
defaults to `GT5P_VM_INLINE=ON`. Phase 79 records the earlier observations.

0. **Phases 76 to 73 (2026-10-18), read them first.** The race start froze every
   time; fixed in the walker (11 of 12 races clean at 1080p). The user's
   four reports, by state:
   - **1080p menu black slab**: fixed in Phase 74. The title sets A2C
     without the AA bit (`0xFFFF0010`); the cutout substitute now follows
     A2C alone (`RSX_A2C_REQUIRE_AA=1` restores the old rule). Phase 73's
     contrary trace never reached the menu scene; do not use it as evidence.
   - **Dealer floor reflects the menu's trees**: not visible on one direct
     menu-to-Acura visit after Phase 74's fix; pit round trip still unverified.
   - **Race crowd smeared**: fixed in Phase 76. Missing fixed-function
     `FOGC.y` turned the generated spectator atlas into fog-colour silhouettes.
     A separate 512-slot texture limit dropped race binds; default is now 1024.
   - **Race freeze and noise**: fixed, except for a rarer second shape
     (Phase 73, "Open").
   Test at the user's settings: `GT5P_RESOLUTION=1080p RSX_MSAA=2`. Drive
   into the race with `"PAD_HOLD=$DaytonaHold,$DaytonaRaceHold,$DaytonaStartHold"`.
1. **Texture-load warning (promised to the user, not started).** When a
   texture cannot be read, show an on-screen badge like "Compiling shaders"
   and log a line. Cases: an unmapped address, an unsupported format, slot
   exhaustion. The badge to copy is `src/gt5p_shaderbusy.cpp`, which reads
   `g_rsx_shader_busy` from the backend. It needs an env switch, like every
   new behaviour.
2. **Parked; the user is trying to reproduce it.** Go to the Race Mode page,
   then back to the main menu: black slabs appear in the menu scene. Then
   the dealer floor reflects the menu's trees. That suggests stale render
   targets or cube faces reused by address; this is unverified.
   `scripts\test\roundtrip.ps1 -Pit` drives menu, pit, menu, dealer. Its
   Circle to close the menu popup (`@PitSceneRoot+23000`) comes too early,
   so move it later. On the last runs, an Arcade round trip alone showed
   nothing.
3. **Loading-screen text fixed in Phase 80:** glyph-mask draws inherited
   `zonly` from reused shadow draw records and went to depth-only targets.
   A warm shader cache did not prevent it. The 720p and 1080p lists now draw
   completely; see Phase 80 for captures and the switches that were ruled out.
4. **Speed and long-standing items:** the "Next" bullet at the end of the
   list below, and [docs/plan-30fps.md](plan-30fps.md).

### Local state of this machine

- **ps3recomp** is at `../ps3recomp-gt5p-master`, based on `5244db9`, with
  local changes in 63 files. `patches/ps3recomp-5244db9-local.patch` is
  their backup. After every change there, refresh it with bash, not
  PowerShell, whose `>` re-encodes the file:

  ```bash
  cd ../ps3recomp-gt5p-master && git diff > ../GT5P/patches/ps3recomp-5244db9-local.patch \
    && git apply --check -R ../GT5P/patches/ps3recomp-5244db9-local.patch
  ```

- **`generated/` is current.** It was lifted with the PPU lifter of
  Phase 69 and the SPU lifter of Phase 72, and `build/gt5p.exe` is built
  from it. A ps3recomp lifter change needs a re-lift:
  - PPU: the README steps, then `scripts/setjmp_patch.py`,
    `scripts/spin_patch.py` and `scripts/ui_mask_patch.py` (all required;
    `--check` reports);
  - SPU: `.venv\Scripts\python scripts\lift_spu_jobs.py`, which takes
    about 20 s and rewrites `src/gen/spu_workloads_bcus98158.c` (diff it),
    then `scripts/spu_native_patch.py` (required; also after `--chain`).

  Then grep `generated/` for `/* TODO:` lines other than `.word`.
- **Instrumentation helpers patch `generated/` in place.** Before any real
  build, check that no `generated/*.fnc_orig`, `*.spc_orig` or
  `generated/spu_lifted/*/*.sfc_orig` files are left; `--restore` puts the
  originals back.
- **`shadercache/`**: never move or delete it. For a cold test, use
  `RSX_SHADER_CACHE=<empty dir>`.
- **`scratch/`** is gitignored working space:
  - **Per-run cleanup is required (user instruction, 2026-11-30).** Every build,
    test and benchmark must finish with scoped housekeeping, including failures
    and cancellations. Track files created by that run; clean disposable harness
    outputs and duplicate fixtures in `finally`/exit handling. Keep the current
    executable/map once per hash, compact results/configuration metadata, selected
    visual evidence and unresolved repros required for review. Never sweep a whole
    `scratch/pv/`, shared cache or runtime directory as disposable.
  - Check actual free space before and after runs on the system, temp and output
    drives. Do not start a large run below 15 GiB free or if its estimated peak
    would cross that reserve; use the roomier drive or report the shortage.
    Recycle obsolete retained artifacts as the user requested; never empty the
    Recycle Bin automatically or claim recycling freed disk space. Ordinary
    short-lived test fixtures should retain their self-cleaning lifecycle.
    Include retained artifacts, cleanup performed and actual free space in each
    checkpoint. See [scratch maintenance](scratch-maintenance.md).
  - Cleanup on 2026-10-19 sent 14.38 GiB of redundant output/backups to the
    Recycle Bin. Some historical capture paths no longer exist; see
    [docs/scratch-maintenance.md](scratch-maintenance.md). Reusable RPCS3
    references, recent race evidence and shader caches were preserved.
  - `scratch/pv/` holds run logs and shots.
  - It also holds the old copies of the scripts now in `scripts/test` and
    `scripts/diag`. **The tracked copies are canonical.**
  - One-off hooks written for Phase 72 (`palette_hook.py`,
    `palcopy_hook.py`, `bonemat_hook.py`) have guest addresses baked in.
- **`analysis/`** holds:
  - `rtti.json` (class names for vtables);
  - `b01376080.bin` and `.dis` (the SPU geometry job and its disassembly);
  - `spu/body_*.bin` (the job bodies).
- **Another session owns** `scripts/instrument_alloc.py` and
  `src/gt5p_allocwatch.cpp`: never stage those.

### Build, play, test

- Build: `$env:CMAKE_BUILD_PARALLEL_LEVEL="4"; cmd /c "scripts\build.cmd -DGT5P_TARGET=BCUS98158"`
  (PowerShell). Never put a compile definition on the whole target.
- Play: `play.cmd`. F1 opens settings, F3 the profiler.
- Automated runs: `scripts\test\*.ps1`. Each one launches the exe with
  `GT5P_NO_SETTINGS=1`, `FS_HIDE=grim/file/contents` and `PS3_VERBOSE=0`.
  Each follows `[milestone]` lines, not fixed sleeps, and kills the game in
  a `finally`. Logs and shots go to `scratch\pv\<tag>.*`. Any extra
  `NAME=VALUE` argument becomes an environment variable for the game. Quote
  values that contain commas (`"PPU_WWATCH_REGS=26,27"`): PowerShell splits
  them otherwise.

| Script | Drives to | Use |
| --- | --- | --- |
| `milestone.ps1` | (library) | `$ToDealers`, `$DealerHold`, `$DaytonaHold`, `$DaytonaRaceHold`, `$FerrariHold`, `Wait-Milestone`, `Stop-Stragglers` |
| `winshot.ps1` | Acura dealer page | `-Tag t -Settle 20 -Shots 3 -Gap 3`: window shots (PrintWindow) |
| `pitshot.ps1` | Daytona Race Mode page | The same. For the race: `"PAD_HOLD=$DaytonaHold,$DaytonaRaceHold"` after dot-sourcing `milestone.ps1`, with `-Settle 70` |
| `roundtrip.ps1` | menu, Arcade or pit, menu, dealer | `-Pit`, `-Every 3` (a shot every 3 s), `-NoArcade`, `-MenuOnly` (stop after menu shot) |
| `dealer.ps1`, `revisit.ps1` | any dealer, or N in a row | `-Moves "DOWN,RIGHT,..." -Enter`; Ferrari is `DOWN,RIGHT,RIGHT,RIGHT,RIGHT` |
| `perf.ps1` | dealer page | fps and CPU, median of `-N` runs; `-Ferrari`, `-Watch <s>` for stalls |
| `cpu3.ps1` | dealer page | CPU per host thread, named by guest thread |
| `pvshot.ps1`, `capshot.ps1` | dealer page | hold a page for `RSX_CAP`; `capshot` saves the backbuffer |
| `rdcap.ps1` | any (`-Hold`) | a RenderDoc capture of the `RSX_CAP` frame (`RENDERDOC_CMD` overrides the path) |
| `movshot.ps1`, `winping.ps1` | boot with the movie | movie frames; whether the window answers messages |
| `settings_test.ps1`, `settings_restart_test.ps1`, `badge_test.ps1` | F1 page, shader badge | UI checks |
| `inp.ps1` | none | a windowed run for someone to drive, with a shot every 5 s |
| `race.ps1` | High Speed Ring race | `-FrameTest` (60 s pass/fail frame times), `-RaceShots <n>` (HUD timer, game speed), `-Cpu`, `-IntroShots`, `-LoadingShots` |

`scripts\diag\` holds the helpers:

- Log readers:
  - `maplook.py` and `lanesum.py`: sample profiles against `build/gt5p.map`;
  - `tl.py`: `PS3_TIMELINE`;
  - `abcyc.py`: `SPU_FAST_AB` runs;
  - `ab.py`: A/B boots.
- Instrumenters (all with `--restore`):
  - `fncount_patch.py <lo-hi>...`: per-10-s call counts for PPU functions
    in an address range;
  - `spufn_count.py <body>`: the same for every lifted function of one SPU
    body;
  - `spcheck_patch.py <func>...`: callees that leak a stack frame.
- `find_bodies.py`: finds SPU job bodies.
- `rdoc_*.py`: run inside `qrenderdoc --python`, with `RDOC_CAP` and
  `RDOC_OUT` set.

### How the last bugs were found (Phases 68 to 72)

Measure first, then narrow. These were the steps:

1. Call counters, to see whether code runs at all.
2. `SPU_DMA_RANGE` with `_AFTER`, `_HIST` and `HIST_LS`, to see what an SPU
   job reads and writes.
3. `PPU_WWATCH*`, to find who stores a value.
4. `RSX_CAP` with `RSX_CAP_AFTER=<milestone>,<ms>` manifests (`a0=`, `fp=`,
   textures per draw), to see what a draw used.
5. RenderDoc, for pixel history.
6. A perturbation test: halve the palette and see whether the picture
   changes. That one separates "data wrong" from "data unused".

Three bugs this way were lifter bugs that compile cleanly and fail
silently. A dropped jump table and `bisl $r0,$r0` were found by asking
"does this code ever run?", not by reading it.

### The user's standing rules

- Commit **and push** to `origin` at the end of every turn.
- No game data, keys, decrypted executables, generated source or decompiled
  code in tracked files. Never `--no-verify`, never `git add -f`.
- RPCS3 is GPLv2: learn from it, never copy from it.
- Use `PS3_VERBOSE=0` for anything measured.
- One `gt5p.exe` at a time.
- Never pipe a run script into `Select-Object -First`.
- No desktop screen grabs; shoot the game window (PrintWindow).
- Every new behaviour gets an env switch.
- Never arm the page guard from boot on a hot page: the menus drop to
  11 fps.
- Don't spawn sub-agents unless asked.
- Use they/them for the user. Give short status updates during long work.

## Measured on the disc build

Measured 2026-10-12 with ps3recomp `master` tools. The game dump is at
the path recorded in `AGENTS.local.md`.
`EMAIN.SELF`, `EBOOT.BIN` and `PARAM.SFO` are copied to `input/disc/`, and the
decrypted game is `input/disc/USRDIR/EMAIN.elf`. Analysis output is in
`analysis/disc/`.

| | v02.00 (upstream) | BCUS98158 v03.00 |
| --- | --- | --- |
| `PS3_SYSTEM_VER` | 02.1500 | 02.6000 |
| Executable layout | `EBOOT.BIN` launcher + `EMAIN.SELF` | Same split |
| SELF type | NPDRM, needs `.rap` | Plain disc SELF, no `.rap` |
| End of last executable section | `0xBE0AF4` | `0xE3EC24` |
| Functions found | 42,316 | 43,137 below the code end (45,324 before filtering) |
| Imports | 439 across 26 modules | 565 across 31 modules |
| Game data | `PDIPFS` tree of loose files | `GT.VOL` (2.05 GB) and `TV.DAT` (2.12 GB), single files |

- The function count was taken with no seed file, so it is not like for like
  with upstream's, which used `config/extra_seeds.json`.
- Modules the disc build imports that v02.00 does not: `cellSysutilAvc2`,
  `cellRec`, `cellSaveData`, `cellKey2char`, `cellSync`, `cellOskExtUtility`.
  v02.00 imports `cellVpost`; the disc build does not. No file named for
  `cellRec` or `cellOskExtUtility` exists under ps3recomp's `libs/`; whether
  that means they are unimplemented is not checked.
- The game data difference is the largest unknown. Upstream's boot milestone is
  counted in `PDIPFS` file opens, and this dump has no `PDIPFS` tree. How the
  disc build reads `GT.VOL` is not yet investigated.
- `USRDIR/GAMEDATA.ESP` is 304 bytes larger than `EMAIN.SELF`, and its first 16
  bytes are the bitwise complement of a SELF header. Its purpose is unknown.
- RPCS3 decrypts from the command line:
  `rpcs3.exe --decrypt <path>` (install path in `AGENTS.local.md`),
  writing `<name>.elf` beside the input. `EBOOT.BIN` passed in the same call
  produced no output file; not investigated.

## GT5 bring-up (BCUS98114)

Initial triage measured 2026-10-17 on the US disc dump, PARAM.SFO version
02.00 (`APP_VER` 01.00, `PS3_SYSTEM_VER` 03.5600, category `DG`). Unlike
GT5P, its `PS3_GAME/USRDIR` has one retail `EBOOT.BIN` rather than a separate
`EMAIN.SELF`; the decrypted ELF is 26,029,448 bytes. The dump has a 12 GB
`GT.VOL` and a `MOVIE` directory. Decryption was done with RPCS3's GUI utility.

| Measurement | BCUS98158 v03.00 | BCUS98114 v02.00 |
| --- | ---: | ---: |
| Last executable section end | `0xE3EC24` | `0x111C684` |
| `find_functions.py` total / below code end | 45,324 / 43,137 | 62,989 / 60,448 |
| Unique OPD functions (`ppu_loader.py`) | not recorded | 27,012 |
| Imports | 565 across 31 modules | 716 across 42 modules |

The function-finder count is heuristic and differs from the number of unique
OPD functions. Compared with BCUS98158, GT5 imports these additional modules:
`cellCamera`, `cellGame`, `cellMusicDecodeUtility`, `cellPhotoUtility`,
`cellRudp`, `cellSail`, `cellSailRec`, `cellSysutilNpEula`, `cellUsbPspcm`,
`cellUserInfo`, `cellVideoExportUtility`, `sceNpCommerce2`, `sceNpTrophy` and
`sceNpUtil`; GT5 does not import `cellMusicUtility`, `cellSync` or
`cellSysutilAvconfExt`.

BCUS98114 has its own lift and Release build (`build\gt5.exe`). As of
Phase 3 (2026-10-23, after merging Prologue Phases 71-133) a boot reads
`GT.VOL`, builds its PDIPFS cache and runs 28 lifted WWS job bodies. Since
Phase 4 it **shows its first screen** (the epilepsy warning), then a black
screen while it keeps running at ~60 flips/s; what follows is open. Phase 3 fixed seven runtime/lifter blockers
(uncommitted-page reads, missing imports, real lwcond waits, lv2 one-shot
timers, job bodies); Phase 4 fixed a PPU lifter bug (split-off epilogue
fragments restored r29-r31 from the wrong stack offset); Prologue needs a
re-lift to pick that up. Read
[docs/progress-gt5.md](progress-gt5.md) Phase 3 before continuing.
GT5 sets `PS3_LWCOND_REAL=1` and `PS3_TIMER_ONESHOT=1` by default; Prologue
keeps the old runtime behaviour for both.

**Since Phase 6 (2026-10-27) the target is the 01.04 update executable,**
`BCUS98114-v104` in `config/targets.json` (`title_id` keeps the game id
BCUS98114). That is what consoles and RPCS3 run: the disc's
`INSDIR/DATA000.PKG` installs it to the hard disk before the first boot.
`input/EMAIN.ELF` is its decrypted `EBOOT.BIN`. The 01.00 disc executable is
kept in `input/disc/EBOOT.elf`, and its lift in `analysis/v100-generated/`.
Build with `scripts\build.cmd -DGT5P_TARGET=BCUS98114-v104`.

`gamedata/dev_hdd0/game/BCUS98114` must hold the package's 1,330 `PDIPFS`
files. They are copied from RPCS3's install; the list is
`scratch/rpcs3/pkg_files.txt`. Since Phase 7 GT5 reaches its **logo** after the warning. Required
pre-lift step: `scripts/code_labels.py --write` (computed-goto labels).
Since Phase 8 the first-boot SQLite database works (cellFs open-mode fix) and
the install runs past `9/DC/DS`. Skipping the install by seeding RPCS3's
finished one is noted there for later.
Since Phase 9 the install runs to its end as in RPCS3 (746 of 747 file
steps, `grim2` cache created) and GT5 draws its own (still empty) panel.
GT5 now defaults to `PS3_USER_MEM_ACCOUNT=1` (lv2 free-memory accounting),
`PS3_PAGE_FAULT=2` (faults reach GT5's pager with flat mmapper blocks) and
`PS3_MMAPPER_LV2_AREA=1`; `PS3_MMAPPER_SHM=1` still corrupts the heap.
Since Phase 10 GT5 reaches its **main menu** (music-decode imports fixed).
Phase 11 fixed the heap corruption (doubled SPURS job completions,
`SPURS_SYNTH_SKIP_SENT`); the menu still runs below 1 fps because a render
SPU job waits on an RSX label. Phase 12 fixed that (the FIFO walker dropped
SPU display lists; `GCM_PARK_PUTWIN`): the menu runs at 30 fps with its 3D
background. Phase 13 fixed its garbled buttons and badge: a 256x1 target
was sized as the window and swallowed the UI texture pool
(`RSX_RT_SMALL_CLIP`). Phase 14 added FFmpeg (copy or fetch
`third_party/ffmpeg`), and Phase 15 made the movies play: ps3recomp has
SPURS Taskset2, and the movie's YUV-to-ARGB task ELF is lifted
(`lift_spu_jobs.py` lifts task ELFs captured into `analysis/spu/taskdump`).
Phase 17 made the game's own sound play: the runtime's stand-in SPURS job
completions are off for GT5 (`spurs_synth_job_done`, `GT5P_SPURS_SYNTH_DONE`). Phase 18 fixed the Arcade
car-list crash (job bodies linked at 0x4000, `lift_spu_jobs.py` `link_base`;
span-aware drain lookup). Phase 19 painted the cars (half-float border cube
textures) and cut car-list freezes (`spu_sn_defer`). Phase 20 fixed the rest
(MFC slots leaked by one-shot SPU jobs): a race now loads. `$GT5CarListHold`
in `milestone.ps1` drives to the car list.
Test GT5 with `scripts/test/gt5boot.ps1` (milestone-timed presses, `-Fresh`
for a first boot, `-Movie` for the opening movie). Read
[docs/progress-gt5.md](progress-gt5.md) Phase 20 first.

## What is tied to v02.00

These are the known build-specific inputs. Each one has to be re-derived or
re-verified against the disc executable.

| Item | Where | Why it is build-specific |
| --- | --- | --- |
| Code boundary `0xBE0AF4` | README lift commands (`--code-end`, the `functions_code.json` filter) | End of the last executable section in v02.00 |
| Function seeds | [config/extra_seeds.json](../config/extra_seeds.json) | Function start addresses from v02.00 |
| `setjmp`/`longjmp` patch | [scripts/setjmp_patch.py](../scripts/setjmp_patch.py), [src/gt5p_longjmp.cpp](../src/gt5p_longjmp.cpp) | Patches specific lifted functions; required after every lift |
| SPU workloads | [src/gen/spu_workloads.c](../src/gen/spu_workloads.c), [scripts/lift_spu_jobs.py](../scripts/lift_spu_jobs.py) | SPU images are embedded in the executable at v02.00 offsets |
| Import list | [config/gt5p.toml](../config/gt5p.toml) `[modules]`, `src/gen/ppu_hle_nids.cpp` | 439 imports across 26 modules in v02.00; the disc build may differ |
| Instrumentation | [src/gt5p_allocwatch.cpp](../src/gt5p_allocwatch.cpp), [src/gt5p_bbcount.cpp](../src/gt5p_bbcount.cpp), `scripts/instrument_alloc.py` | Refer to guest addresses by number |
| Function names in docs | `func_009386C4` and similar in ROADMAP and progress log | Named by v02.00 address; they will not match |

## Where the disc build stands

This is the running record, oldest findings first, newest at the end of
the list (Phase 72). For the current state, read "Start here" above. Some
bullets near the top describe stages long since passed. They are kept
because later phases refer to them; where they conflict with a later
bullet, the later one is right.

- **A save exists, so the title boots straight to the main menu** (no
  agreement). Since a car was bought, a "Confirmation" popup shows on News
  every boot. The routes in `scripts\test\milestone.ps1` close it
  (`$ToDealers`, `$DaytonaHold`). Move `gamedata/dev_hdd0` aside to get the
  first-boot screens back. The old `scratch/menu.ps1` and
  `scratch/auto.ps1` drive those first-boot screens and are not tracked.
- **The Car Dealer page draws (Phase 42).** Choosing a manufacturer shows
  the cars on the showroom floor with the page's 2D layer, as on RPCS3. The
  backend had been dropping about 4,000 of each frame's 4,300 draws: its
  per-frame vertex and draw caps were too small (`FRAME_BUDGET=<frame>`
  shows requested against kept). Fragment programs over 4 KB and with more
  than 64 constants are handled now. Compiled shaders are kept in
  `shadercache/` (gitignored), so only a first-ever entry stalls (about
  9 s). Generic vertices are stored with only
  the attributes the program reads (`RSX_VTX_MASK=0` for all 16).
  Phases 39-41 describe the logo-only stage it replaces.
- **Dealership frame rate (Phase 43): 17.5 fps, up from 7.4.** The title's
  own threads cap it at about 20 (`RSX_VTX_SKIP=1` drops every draw and still
  only reaches 20). **The serial limit is the present thread (Phase 45):**
  per frame about 37 ms of FIFO walk, 39% of it `read_vp_vertex`, plus 9 ms of
  present, all on one thread, with `PDI:1` and main close behind. The SPU
  render jobs (Phase 43's "critical path") wait on it for ring space;
  making their code faster gained nothing (Phases 44.2, 45.1, 45.2).
  `GT5P_PRESENT_SLEEP=<ms>` (outer sleep, default 4) and
  `RSX_PRESENT_SYNC=0` (no vsync wait) are measurement switches.
  `SPU_REGCACHE=1` lifts SPU code with registers in locals: correct, slower.
  **Phase 46:** indexed draws keep an index buffer (`RSX_VTX_INDEXED=0` to
  expand as before; `RSX_VTXSTAT=1` for per-path upload stats), about 19.5
  fps. **The dealership stall (Phase 54) is down to about 1 run in 12** from
  about 1 in 5: the title's kicks of its one-SPU workload
  (`cellSpursReadyCountStore`) were lost to a race with the policy module's
  `PUTLLC`; ready-count stores now take the lock line (`SPURS_READY_COH=0`
  undoes it). The stalls left are unexplained; `SPURS_KEVLOG=4`,
  `GT5P_THREADS=2` and `GT5P_PEEK=016FA5E0,0139A880` are the tools.
  **Test runs follow milestones (Phase 54):** `[milestone] <screen>` lines,
  `PAD_HOLD` presses relative to one (`@TopMenuTemplate+8000-8300:CROSS`,
  `!<other>` for a retry), and `scripts\test\milestone.ps1` (`$DealerHold`,
  `Wait-Milestone`) used by `perf.ps1`, `cpu3.ps1` and `capshot.ps1`. The
  page is up about 29 s after launch; `perf.ps1` counts and cuts short
  stalled runs (`-Watch <s>` to look for them).
  Car materials: cube maps on units 4-15 (`RSX_CUBE_HI=0`), cubes whose faces
  are render targets (`RSX_CUBE_RT=0`), constant remaps (`RSX_REMAP_CONST=0`),
  sRGB decode on units 4-15 (`RSX_GAMMA_HI=0`); `FP_IDCOLOR=3` and `FP_SHOW`
  trace a material (46.4); depth test follows the title (`RSX_DEPTH_STATE=0`);
  **the rims now draw (Phase 47)**: ps3recomp's PPU lifter emitted `stvlx`,
  `stvrx`, `lswi`, `stswi` and `vsum4sbs` as no-ops; with them lowered the
  rims are drawn and the title issues its shadow pass. **The shadow map
  works (Phase 49)**: a pass with colour target NONE draws into its own
  depth buffer (`RSX_ZONLY=0` to undo), and units bound to it with a depth
  format compare in the shader (`RSX_SHADOW=0`: always lit;
  `RSX_SHADOW_SHOW=1..6` views the term; `RSX_CAP` dumps the map;
  `RSX_CAP_ZB=<n>` and `scripts\test\capshot.ps1` capture a dealership frame).
  Debug views must skip programs that only have the unit bound, and the car
  pass writes three targets (`_out.t0`). Also from Phase 49:

  - one-pixel viewports are honoured (`RSX_VP_MIN2=1` for the old 2x2
    minimum);
  - draws of up to 16 pixels are written back into guest memory a frame
    later (`RSX_RT_WB=0` to stop).

  After any re-lift,
  grep `generated/` for `/* TODO:` other than `.word`; frame captures
  that ignore desktop windows: `CELLMARK_DUMP*` (46.5);
  `RSX_TEXUNITDBG=<n>` lists every bound unit of the first n programs.
  **F3 in the game window shows a live profiler** (`GT5P_PROFVIEW=1` shows
  it at start, `=0` disables it): fps, frame intervals by vblank count, the
  present thread's split per frame, CPU per named thread (Phase 45.4).
  Frames are quantised to vblanks, so present-thread work must drop below
  about 33 ms for 30 fps.
  The job lanes are threads made per dispatch, so a
  per-thread CPU table misses about 3 cores: use `scripts/test/cpu3.ps1` and
  `GT5P_SAMPLE=all` (or `GT5P_SAMPLE=4` for the busiest live threads), then
  `scripts/diag/maplook.py build/gt5p.map <log>`. `scripts/test/perf.ps1 -Tag <t> -N 3`
  repeats the Phase 43 measurement and prints the median (Phase 44).
- Guest PPU threads stay on mask 3 (both hardware threads of core 0): it
  measured faster than two separate cores or no pinning (Phase 44.1).
  `PS3_PPU_CORES=<hex>|topo` to change it, `PS3_HOST_AVOID_PPU=1` keeps the
  present thread and lanes off those CPUs (within noise).
  Switches that undo the speed-ups: `RSX_VFAST=0` (`=check` compares),
  `VM_SLOW=1`, `HLE_ROUTE_MEMO=0`; `getenv` is cached per call site in hot
  files (`include/ps3emu/getenv_cache.h`, ps3recomp), so a switch must be
  set before launch.
- `GCM_FTRACE=<flip>,<n>`: every command header the FIFO walker decodes
  between `SetPrepareFlip` calls, with its first argument. This title writes
  no flip words, so frame boundaries come from those calls.
- `boot_from=gamedata` (`GT5P_ARGS`) runs from an installed
  `dev_hdd0/game/BCUS98158`; the default `bdvd` reads `GT.VOL` (Phase 42).
- Logs: stdout and stderr are flushed every second (`GT5P_FLUSH_MS`), so a
  killed run keeps its tail. Before Phase 41 the last 64 KB was lost.
- The game's TV/news files (RPCS3's `grim/file/contents`, 2 GB) are not in
  `gamedata/`. With them the title plays a PAMF movie at boot, and the run
  crashes in `func_0099CAA0` (Phase 41).
- Antialiasing: a target that asks for it is drawn multisampled, shaded per
  sample, and resolved when read (`RSX_MSAA=<n>`, default 4, 1 turns it off;
  `RSX_SSAA=0` shades per pixel).
- Controllers: `SDL2.dll` beside the exe is loaded at run time and reads
  every controller (DualSense included); `scripts/get_sdl2.ps1` fetches it
  into `third_party/` (gitignored) and the build copies it. Without it,
  XInput and the keyboard. `PAD_NO_SDL=1` ignores it. A `PAD_HOLD` script
  now wins over a connected controller.
- **Menus and scene now match RPCS3 in content (Phase 37, 2026-10-14).**
  Menu images were immediate-mode strips and fans, which were dropped; shade
  was black because sRGB decode on read (`SET_TEXTURE_ADDRESS` bits 20-22)
  and encode on write (method `0x1FEC`) were ignored; the road was black
  because fragment inputs TEX8 and TEX9 were zero. `0x1D7C` is the
  antialiasing control, not the gamma enable. Switches: `IMM_QUADS_ONLY=1`,
  `RSX_NO_GAMMA=1`.
- Also Phase 37: strips, fans and polygons split over several draw
  batches of one `BEGIN`/`END` are now continued (`STRIP_NOCONT=1`); the
  alpha test is now really applied in generated shaders (`FP_NO_ATEST=1`)
  and alpha-to-coverage is stood in for by a test at one half
  (`RSX_NO_A2C=1`).
- Open from Phase 37: the 2D layer is about 0.55 times as bright as
  RPCS3's. This build draws exactly what the vertex colours and blend
  state say; what RPCS3 does differently is not found. Coverage, colour
  byte order and the scene are ruled out. Fragment programs get only
  texture units 0 to 3.
- Samplers follow the title's filter and wrap settings from a bank of
  twelve static samplers in s4 to s15 (`RSX_SAMP_FIXED=1` for the old fixed
  ones, `RSX_SAMPDBG=1` to list what the title sets). A `ps_5_0` shader has
  sixteen sampler registers; do not declare one past s15.
- **To play it:** `play.cmd` in the project root, or double-click
  `build\gt5.exe` for BCUS98114 (`build\gt5p.exe` for Prologue targets). The
  exe finds the project root by looking for
  `input\EMAIN.ELF` upwards from its own folder (`GT5P_ROOT` to name it),
  turns verbose logging off when its output is a console, and exits when
  the window is closed. Keyboard: arrows, Z Cross, X Circle, A Square,
  S Triangle, Q/W L1/R1, 1/2 L2/R2, Enter Start, Tab Select.
  `gt5p_settings.toml` (written at the root on first start, Phase 48) sets
  resolution, MSAA, vsync, shader cache and input. An environment variable
  wins over it. Measurement scripts set `GT5P_NO_SETTINGS=1`; new ones must
  too.
- `RSX_METHHIST=<n>` prints every RSX method sent in the first n, with
  counts and first values: the way to find a register nothing reads.
  `RSX_GAMMADBG=1`, `GCM_REPORTDBG=<n>`. Capture manifests print `gam=` and
  `sw=` per draw.
- **The 3D scene shows behind the main menu (Phase 34, 2026-10-14).** A
  street of half-timbered houses, captioned "Altstadt, Ahrweiler". It takes
  about 30 s after the menu appears to reach full brightness, and some
  surfaces stay black; neither is investigated. Eight faults in ps3recomp's
  D3D12 path were behind the black window; Phase 34 lists them with the
  switch that undoes each. "Nothing is drawn behind the text" further down
  is history.
- **The one-frame-a-second menu is fixed (Phase 35).** The backend stopped
  presenting on flips for good once a single display clear had ended a
  frame, and this title stops clearing the display at the menu. 8 of 8
  boots good afterwards. A title bar stuck at `draws: 2048` means frames
  are piling up unpresented, not that the title is slow.
- **Sound (Phases 35 and 36).** The menu music had 40 to 49% of its blocks
  empty; a 330 s run now has none and no underrun. The mixer's job chain
  runs at full rate (3,190 jobs a second on the menu) at 58% of a core, and
  the audio mixer follows the blocks the title has written through a small
  jitter buffer instead of reading at a fixed place. Measured on the menu
  only, and nobody has listened yet.
- Sound diagnostics: `AUDIO_RATE=1` (empty-block share, underruns, mixer
  tick jitter), `AUDIO_GAPDBG=1` (each dropout with the ring at that
  moment), `AUDIO_LEADDBG=1` (where the title writes), `SPURS_JC_STATS=1`
  (job rate and cost), `SPURS_JG_GAPDBG=<ms>` (late guard notifies),
  `SPURS_JC_SAMPLE=<chain>` with `scripts/diag/maplook.py` and a `/MAP` link
  (where the walker's time goes).
- **Do not launch with `GT5P_MAINSTACK` set when judging sound or smoothness.**
  It suspends guest threads every N seconds; `scripts/test/inp.ps1` used to set
  it to 5 and that alone was an 85 ms dropout every 5 s.
- `scripts/lift_spu_jobs.py` now post-processes the job images it lifts
  (forward transfers become direct tail calls); `--chain` applies that to
  images already in `generated/`. Re-lifting without it puts the sound
  walker back to about 80% of a core.
- The menu runs at 31 frames a second with the main thread at 93% of a
  core. The console runs it at 60.
- `scratch/menu.ps1 <dir>` drives a windowed boot to the menu and stays
  there (`PAD_HOLD_STOP_DRAWS`); `-Late 30000` for a boot slowed by
  `D3D12_DBG=1`. Earlier timed scripts either stuck on "Confirmation" or
  pressed Cross once more and left for the dealership before the menu had
  faded in.
- `FRAME_CUT_OP=<n>` with `RSX_CAP` shows the display as record `n` left it.
  `FPK_FP=<hex program>` prints a fragment program's constants as uploaded.
  `RT_TEXDBG=<n>` prints how each texture over a render target resolved.
- Fragment-program debug switches that rewrite the shader text
  (`FP_SHOW`, `FP_IDCOLOR`) look for the text `_po.c0 =`; the decompiler in this
  tree ends with `float4 _o = h[0]` (or `r[0]`). Check they took effect.

- **The bad boot is found and fixed (Phase 33).** It was never a heap fault.
  ps3recomp left a job chain's walker thread alive after
  `cellSpursShutdownJobChain`, the title re-creates its sound chain at the
  same address many times, and two walkers then ran one job twice. The extra
  completion event made a later query return before its job had run; a block
  sized from that empty answer was overrun, and the overrun wrote floats into
  the allocator's free list. "Allocation retried for ever", "runaway
  sound-bank fixup" and at least one unflagged short boot are all this.
  The entries below about that fault are history; keep them for the record of
  what was ruled out.
- To test for it, do not rely on `bootcheck`: run with `GT5P_ARENA_TRACE=1`
  and look for a fill pass larger than its dry run (`scripts/diag/ab.py` counts
  them). `SPURS_JG_TRACE=1` prints each guard notify, guard opening and job.

- 20 of 20 boots: 129 `GT.VOL` opens, 27 paths, about 610 flips in 20 s. The
  last three paths are `BootRoot.gpb` (RPCS3's next step), `AgreementRoot.gpb`
  and `serverlist2_us.xml`.
- Main sitting in `sys_cond_wait` at `lr=0x00B391F4` is normal. It has handed a
  request to a script thread. It is not the stop, and was never a deadlock.
- Three cellGcm defects in ps3recomp were behind the old "stop": 16 IO mapping
  slots, two handlers stored but never called, and user commands routed to a
  path with no listener.
- About 1 boot in 6 used to go wrong during sound start-up (Phase 18). After
  the cellGcm fixes that is 1 in 29. Its cause is not found. `boot.py` and
  `soak.py` recognise such a boot and run again
  ([scripts/bootcheck.py](../scripts/bootcheck.py)); `SOAK_KEEP_BAD=1` keeps them.
- Ruled out for that fault, by measurement: a held mutex, a spurious condition
  wake, stack overflow, main's missing thread id, the cellFs descriptor table,
  the lightweight mutex on the heap. Do not re-test these without a new reason.
- Frames now run for the whole boot: about 1,180 flips in 60 s, 13 a second
  once the per-frame SPU job starts (Phase 21). Until Phase 21 they stopped at
  about 610.
- With a window the title now shows its first screen, the "Online User
  Agreement", with readable text (Phase 25). It draws text by filling glyph
  outlines into the stencil buffer with colour writes off, then sampling the
  depth-stencil surface as a texture (Phase 23); the backend sends those draws
  to a colour target instead. Three ps3recomp faults hid the result: texture
  coordinates given in texels were not scaled, immediate-mode draws
  (`SET_VERTEX_DATA2F_M` between `BEGIN` and `END`) were dropped, and the
  guest scissor was not applied.
- Nothing is drawn behind the text yet.
- Keyboard input reaches the title: down to the end of the agreement, right,
  Z accepts, and a "Confirmation" screen about auto-save follows; Z again
  starts the top menu loading (`TopRoot.gpb`, `TopMenuTemplate.gpb`, then
  scene scripts, a character and motions). "Confirmation" takes its OK only
  once that load has finished. Then comes the main menu, and Cross on it
  enters Dealerships ("ACURA"); text only on black in both (Phase 28).
- The dealership is not usable. A good boot ends there one of two ways,
  about evenly (Phase 30): a frame every 4 s, with the job manager's policy
  module walking its command list without end on the SPURS kernel thread; or
  a device removal (`DXGI_ERROR_DEVICE_HUNG`) on the first frame that adds the
  scene's post-processing targets, after which the window is frozen at
  `draws: 167`. Neither cause is found; Phase 30 lists what is ruled out.
  None of the 3D scene is visible in either.
- `scratch/cpu.ps1` drives to the dealership and prints per-thread CPU with
  the threads named. Use it before guessing which side is slow.
- A windowed run whose title shows well under 1 frame a second: look for
  `PSO FAIL` in the log before anything else, and run with `D3D12_DBG=1` to
  get the reason printed beside it.
- A windowed boot that shows dark blue and `draws: 0` is the Phase 22 heap
  fault, about 1 boot in 4 with a window. Dark blue is the backend's default
  clear colour. Retry it; do not read anything else into it.
- The crash that used to follow was `cellHttpUtilParseUri` zero-filling 2.7 KB
  of guest stack (Phase 27). When an HLE function takes a guest structure,
  check its size against the SDK before trusting a host-side `memset`.
- `scripts/test/inp.ps1 <secs>` runs a windowed boot for someone to drive, with a
  capture every 5 s. `scratch/auto.ps1 <tag>` builds and drives it unattended
  with `PAD_HOLD` (timed button presses, no keyboard or focus needed).
- Frame rate was bounded by Windows timer granularity; `src/main.cpp` now
  calls `timeBeginPeriod(1)` (`GT5P_TIMER_RES=0` to undo). 62 frames a second
  on the confirmation screen against 20 before.
- Lifted vector stores do not reach `PPU_WWATCH`. For "who cleared this",
  use `PPU_WW_GUARD=1`, with `PPU_WW_GUARD_FN=<fn>` to arm it late.
- A `bctr` the lifter cannot match to a jump table is now a tail call
  (`ps3_indirect_tail`), not a nested call. If `[ppu] recursion cap` ever
  prints, treat the run as corrupt from that line on: the runtime has skipped
  a guest call.
- A windowed run someone is typing into is not a clean measurement. Say so
  when asking for one, or use `PS3_HEADLESS=1`.
- `FP_ONE`, `FP_SHOW` and the other switches that rewrite `_po.c0 = ` in the
  generated shader may do nothing: the decompiler in this tree ends with
  `float4 _o = ...`. Only `FP_ONE` has been fixed. Check that a switch took
  effect before reading a result from it.
- Diagnostics that write files (`VTX_DUMP`, `VP_DUMP`, `CELLMARK_DUMP`) put
  them in the working directory unless told otherwise. Move them to `scratch/`;
  they are derived from the running game.
- A bad boot is a heap allocation that comes back empty and is not checked
  (Phase 22). Guest threads are now scheduled by PS3 priority on two cores
  (`PS3_PPU_PRIO_SCHED=2`, set in `src/main.cpp`), and with that 1 boot in 52
  went bad against about 1 in 4 without. Why the heap is empty is not known.
  `PS3_PPU_PRIO_SCHED=0` brings the fault back for study.
- The job manager's policy module must be lifted at `0xA00`, where SPURS loads
  it, not at 0. `scripts/lift_spu_jobs.py` now does that, and also lifts the
  job bodies the module streams into its own local store
  (`wws_job_bodies` in `config/targets.json`). Before this the SPURS kernel
  thread was stuck in workload 0 for the whole run.
- A new job body shows up as `[spu-smc] microstep ... handing to the
  interpreter`. Do not trust the interpreter with it: dump it with
  `SPU_DUMP_OVL`, add it to `wws_job_bodies` and re-lift.
- Phase 31's all-boots-fail observation was superseded on 2026-10-13:
  later runs again showed mixed outcomes (Phase 32 in `docs/progress.md`). A
  six-run, 20-second headless soak had three normal 129-open boots and three
  known-bad signatures; a second soak had one suspicious low-progress run.
  The 2 KB allocator failure is still unexplained.
- REA cannot open the executable (64-bit PowerPC ELF is "unsupported").
  `scripts\ghidra_decomp.ps1 0xADDR ...` runs Ghidra headless on chosen
  functions instead; its first import is slow and unproven. Do not run it
  while booting the title.
- The device removal is fixed (Phase 33, last subsection): a render target
  recreated mid-frame was released while the open command list still used
  it, and pipelines declared a depth buffer where none was bound. What is
  left there is a different stop: the dealership shows one new picture (text
  on solid green) and then no more frames, and the main menu stops answering
  a few seconds after the first Right press. `wait_for_gpu STUCK` is printed
  to stdout, not stderr; keep both streams.
- Compare brightness with RPCS3 from its framebuffer in a RenderDoc capture, never from screenshots: they can be taken in HDR (Phase 49.4, a false lead).
- **The opening movie plays (Phase 50).** It is the TV content under
  `gamedata/.../grim/file/contents` (RPCS3's install; this port does not run
  the title's own `TV.DAT` install). Decoding needs FFmpeg:
  `scripts\get_ffmpeg.ps1`, then rebuild. Measurement runs must set
  `FS_HIDE=grim/file/contents` (`boot.py`, `soak.py` and `scratch\*.ps1` do):
  with the content visible the movie plays and the menu misses the scripted
  presses. Switches: `PAMF_OFF`, `CODEC_FFMPEG=0`, `VDEC_PTS_FILL=0`,
  `DMUX_PTS_FILL=0`, `RSX_TEX_SNAP=0`; traces `DMUX_TRACE`, `VDEC_TRACE`,
  `ADEC_TRACE`, `RSX_TEX_SNAPDBG`. A job body the SPU interpreter runs can
  stall a title silently: grep for `[spu-smc]` first.
- **F1 settings page (Phase 52)**, `src/gt5p_settings_ui.cpp`: a GDI window
  over the game like the F3 profiler; the PS button opens it too. A new
  setting is a field, its TOML key and one row in `items()`. While it is open
  the title sees every pad at rest (`g_pad_input_blocked`, cellPad.c).
  `GT5P_SETTINGS_UI=0` none, `=1` open at start; `scripts\test\settings_test.ps1`
  drives it with posted keys against a scratch settings file. The
  "Compiling shaders" badge (`src/gt5p_shaderbusy.cpp`, 52.1) reads
  `g_rsx_shader_busy` from the backend; `GT5P_SHADER_INDICATOR=0` hides it.
  Windows over the game must not call synchronous `SetWindowPos` each tick:
  the game window's thread is the present thread, often busy.
- **Car paint, glass (Phase 51).** `LG2` takes `|x|` (`RSX_LG2_ABS=0`): a
  NaN from `log2` of a negative turned whole panels black. The blend
  constant (`0x031C`) reaches D3D12 now (`RSX_BLEND_COLOR=0`): the glass
  blends with it. The dealership alternates car colours per visit; compare
  captures by colour name. `TEXRACE_FP=<fp>` checksums a program's bound
  textures at each draw.
- **Phase 56 (lanes, GPU vertex fetch):** SPU lanes are a per-workload thread
  pool woken by events (`SPURS_LANE_POOL`), the kernel wakes on kicks
  (`SPURS_KERN_WAKE`), idle lanes are pruned, stagger is 1 ms: title-only
  23 to 29 fps. Indexed uploads copy raw guest vertex bytes and the VS decodes
  them (`RSX_VTX_GPU`, `=0` for the CPU path, `=check` to verify): 15.7 to
  17.2 fps with drawing. A triangle list split over records must carry its
  leftover indices (256-index batches): never let a batch become its own
  record without that. `PS3_TIMELINE` + `scripts/diag/tl.py` show what a frame
  waits on; `scripts\test\winshot.ps1` captures the game window at the page.
  Never pipe a run script into `Select-Object -First` (it skipped closing the
  game; the scripts now close it in a `finally`).
- **Phase 57 (cross-frame vertex cache):** vertex streams that repeat from
  frame to frame are copied once into a persistent area of `s_vraw`;
  `RSX_VTXCACHE=0` turns it off, `RSX_VTXCACHE_VERIFY=draw` compares every
  draw. It gives about 19.6 fps. Half of each frame's indexed draws are the
  SPU's output ring, new every frame. `RSX_XFSTAT=1` measures repetition.
- **Phase 58 (present):**
  - per-draw SRV writes the slot already holds are skipped
    (`RSX_SRV_CACHE=0` writes them all);
  - replay and present run on a `present-replay` thread
    (`RSX_PRESENT_THREAD=0`: on the walker).

  The walker records into one `FrameSet` (reached as `FR`) while the thread
  replays the other. Per-frame record state must live in `FrameSet`, never in
  a plain global. That gives 25.1 fps. The frame is now about 8 ms of flip
  wait plus a 30 ms SPU pass; the title alone does 29.3.
  `scripts\test\movshot.ps1` captures the opening movie, and
  `scripts\test\winping.ps1` checks that the window answers messages.
- **Phase 59:** `GT5P_PRESENT_SLEEP` defaults to 1 ms, and lifted SPU code is
  built with `SPU_LS_NO_PROBES` (`-DGT5P_SPU_PROBES=ON` keeps the probes).
  That gives about 30.6 fps at the page. Never evict by shifting a cache that
  others index by slot: the vertex-shader cache (4,096) never evicts, and the
  pipeline cache (8,192, hashed) is emptied whole at a frame start when full.
  Cache sizes print on the `[present-thread]` line.
- **Phase 60 (dealers other than Acura):** they froze on entry. Three
  fixes:
  - a fourth job body (`0x01371A00`) is in `wws_job_bodies`;
  - the FIFO walker no longer abandons an SPU display list parked at its
    write head (`GCM_PARK_RESYNC=1` for the old rule);
  - there are 512 texture slots (`RSX_TEX_SLOTS`).

  Mercedes and Ferrari now run at 22-23 fps. `scripts\test\dealer.ps1 -Moves
  "DOWN,RIGHT,RIGHT,RIGHT,RIGHT" -Enter` is Ferrari. Scripted directions are
  D-pad only (`PAD_HOLD_STICK=1`): the stick doubled every move.
- **Phase 61 (Ferrari):** the cars change per visit, and with them the frame
  rate: 20 to 28 fps. The SPU render pass costs 30.5 to 41 ms of CPU per
  lane, against about 31 ms for 30 fps. `perf.ps1 -Ferrari` saves a window
  shot per run. Changes:
  - the contention byte is stored under the lock line (`SPURS_CONT_COH=0`);
    this was a stall;
  - texture-slot views sit past the per-draw windows;
  - three more job bodies are lifted (`scripts/diag/find_bodies.py`);
  - the vblank runs at 59.94 Hz (`GT5P_VBLANK_HZ`);
  - the walker wakes on the SPU write it waits for (`GCM_WALK_WAKE=0`).

  `SPURS_JL_SPU3`, `SPURS_LANE_CPUS` and `SPURS_LANE_STAGGER_US` are
  experiments that stall; leave them off.
- **Phase 62 (SPU runtime):** the bookkeeping around lifted SPU code has
  fast paths behind `g_spu_fast` (`SPU_FAST=0` for the old ones): render
  lanes need 1.15 times less CPU, and Ferrari runs at a median 25 fps.
  - Measure SPU changes within one boot: `SPU_FAST_AB=1 SPURS_LANE_CYC=1`,
    then `scripts/diag/abcyc.py`. Across boots the car pair changes the numbers
    more than any change does.
  - Profile with `GT5P_SAMPLE=all GT5P_SAMPLE_GRAIN=16 GT5P_SAMPLE_TOP=1500`
    and `scripts/diag/lanesum.py`; 256-byte buckets misname functions.
  - The SPU lifter turns `ila $rN,X; bi $rN` into a direct transfer
    (`SPU_LIFT_CONST_BI=0` at lift time to stop).
- **Phase 63:**
  - Render lanes pinned to their own cores run 1.14 times faster
    (`SPURS_LANE_PIN=2`, "SPU lanes on own cores" in settings), but the
    dealer page then freezes about 1 visit in 5. It stays off.
  - `GT5P_STALL_DUMP` (on) prints threads, workloads, lanes and the FIFO
    walker 3 s and 8 s into any stall.
  - The freezes are the ring-space deadlock (lanes spinning at `0x4560`) or
    a list whose lanes all left with jobs queued; see Phase 63.
- **Phase 64: the dealer-page freeze is fixed** (0 in 20 Ferrari visits).
  - A WWS job list's header names its allowed SPUs at `+0x2F` (the render
    lists say `0xEF`, no SPU 3). Each SPU writes a bookkeeping row at
    `+0x40 + 16 * spuNum` with plain `PUT`s, and SPU 3's is queue 3's
    progress row. Lanes outside the mask are no longer sent
    (`SPURS_LANE_MASK=0` sends them).
  - The SPU coherence registry holds 32 contexts (`SPU_COH_CTX_MAX`); it held
    8 and this title has 17.
  - Lane pinning is the default (`SPURS_LANE_PIN=2` from `src/main.cpp`,
    Strict in settings): Ferrari median 28.2 fps against 24.8, 0 freezes
    in 20. `SPURS_LANE_PIN=0` for the scheduler's placement.
  - `RSX_GPU_TIME` (on): the GPU's time per frame, on `[present-prof]` and in
    F3. `SPU_ROWLOG=<line>,...` logs the writes to a line for the stall dump.
  - The lifter's `stvx`, `stvlx`, `stvrx` and `dcbz` still bypass the
    lock-line lock: suspect them if an SPU line ever loses a PPU write.
- **Phase 65: dealers visited one after another no longer slow down.** The
  pipeline cache thrashed once a 128-entry list of texel-addressed programs
  ran out (`RSX_UNNORM_KEYFIX=0` for the old way). `PSOMISSDBG=2` names the
  key field behind pipeline misses; `scripts\test\revisit.ps1` visits N dealers
  in a row (a 2 s Circle backs out, after any other press on the page).
  - **Shaders not on disk compile on a worker pool** (`RSX_SHADER_ASYNC=1`,
    set by `src/main.cpp`; settings "Precompile shaders", on). Draws wait
    out of the frame meanwhile. An empty cache's first dealer page shows
    within about 3 s instead of over a minute. Test cold with
    `RSX_SHADER_CACHE=<empty dir>`, never by moving `shadercache/`.
    `RSX_PSO_TIMING=1` splits miss time.
  - `RSX_SHADER_ASYNC_HOLD=1` (hold the last full picture) brings Phase
    63's first deadlock shape back in 2 of 3 cold visits: that race is
    still there, only rare.
- **Phase 66 (a track):** with a car bought the menu opens on News under a
  popup; `$ToDealers` in `scripts/test/milestone.ps1` (Circle, hold Right to the
  end, four Lefts, Cross) is the route now, `$DaytonaHold` drives Arcade to
  Daytona. Daytona froze on its logo: a render job the job manager suspended
  at an interrupt point and resumed in a later run returned through
  addresses with no lifted code. The lift now adds resume entries for those
  (`--resume-funcs`, `SPU_RESUME_SEEDS=0` to lift without). Open: the track
  behind the race menus is black, and the race load stops after
  `[ppu] bctr to NULL` calls (Phase 66).
- **Phase 67:** the opening movie played to its end now lets the game go
  on: a demuxer reset is always answered with DEMUX_DONE
  (`DMUX_RESET_DONE=0`), and the video decoder gives a picture per AU
  (`VDEC_IDLE_DRAIN`, `VDEC_EOS_DRAIN`). "Skip opening movie" in settings
  (`PAD_SKIP_MOVIE=MovieRoot`). The game window has its own message thread,
  so dragging or clicking it no longer stops the picture
  (`RSX_WINDOW_THREAD=0` undoes it). The settings page is two columns. A
  stall dump from a game started by hand goes to `logs\stall-*.log`
  (`GT5P_STALL_LOG=0`): ask for that file when someone reports a freeze.
- **Phase 68: the track behind the race menus shows.**
  `SET_VERTEX_DATA3F_M` has a 16-byte slot per attribute; it was decoded
  with 12, so the screen copy's diffuse colour was a UI panel's leftover
  black (`RSX_VDATA3F_STRIDE12=1` for the old decode).
  - Judge a scene 30 s or more after it opens: the pages fade in.
    `RSX_CAP_AFTER=<milestone>,<ms>` captures late.
  - The store watch now takes `PPU_WWATCH_AFTER`, `_REGS` and `_PEEK`
    (`_PEEK_REG`, `_PEEK_DEREF`).
  - The page guard takes `PPU_GUARD_LINE`, `PPU_GUARD_LATE`,
    `PPU_GUARD_SKIP_LR` and `PPU_GUARD_AFTER`. Never arm it from boot on a
    hot page: the menus drop to 11 fps.
  - Open: no ground or track on the starting grid.
- **Phase 69: the race loads and runs (30 fps).** A switch whose table base
  is loaded through a prologue register, behind seeded case starts, lifted
  as an unresolved tail jump. Its function's epilogue never ran, so a render
  thread leaked 0x150 bytes per call and sank into the next thread's stack.
  - The lifter now retries such bases from the real entry. **Re-lift after
    updating ps3recomp.**
  - `PPU_STACK_CHECK=1` and `scripts/diag/spcheck_patch.py` find a leaking
    callee. `[ppu] indirect tail to ...: no lifted entry` names a dropped
    jump.
  - Library callbacks run on the caller's stack (`PPU_CB_SHARED_STACK=1` for
    the old shared one).
- **Phase 70: the race's ground and track draw.**
  - A depth surface wins over a stale colour target at the same address
    (`RT_DEPTH_FIRST=0`).
  - A target is sized no larger than its draws' viewport and scissor
    (`RSX_RT_CAP_VP=0`). The race's 1440-row clip had dropped the depth
    buffer.
- **Phase 71: 1080p antialiasing and softer shadows.**
  - At 1080p the title asks for no antialiasing. The window-sized scene
    target is multisampled anyway (`RSX_MSAA_FORCE=0` to stop).
  - Shadow compares average four 2x2 compares (`RSX_SHADOW_SOFT=0`).
  - The pit crew's bind pose is open: motions load and `CMotionEx` runs,
    but the SPU skins with bind-pose matrices.
- **Phase 72: the pit crew animate.** The SPU skinning never ran.
  - The SPU lifter's `bisl $r0, $r0` wrote the link before reading the
    target (`SPU_LIFT_BISL_LINKFIRST=1` at lift time for the old order).
  - Indirect branch targets now drop their two low bits, as the hardware
    does (`SPU_BI_LOWBITS=1` keeps them).
  - `lift_spu_jobs.py` seeds the targets of absolute code-address tables
    (`SPU_ABS_TABLES=0` without).
  - **Re-lift the SPU code after updating ps3recomp.**
  - `SPU_DMA_RANGE_HIST` shows a job's inputs.
  - Open, left at the user's request: the menu's black slabs after the
    Race Mode page, and the menu's trees reflected on the dealer floor
    (`scripts/test/roundtrip.ps1 -Pit`).
- Next, as of Phase 72 (the user's own order is under "Start here"):
  - the texture-load warning;
  - the menu after the Race Mode page, and the dealer reflection;
  - re-check the Kyoto slabs and the loading-screen text.

  Then the older items, none re-measured since the phase named:
  - the 30 fps plan, `docs/plan-30fps.md`. Phase 55 put the title's ceiling
    in the SPU job pipeline, so step 5b and the job lists' critical path
    are next;
  - Ferrari-class dealer pages at 20 to 28 fps (Phase 61);
  - the floor reflection (46.4);
  - the dim 2D layer (Phase 37);
  - texture units 4 and up in fragment programs;
  - sound in a race, which has more voices than the menu;
  - the audio thread's 14 to 30 ms stalls (Phase 36);
  - the `TV.DAT` install that RPCS3 starts about 20 s after `BootRoot.gpb`.

Diagnostics added for this: `GT5P_THREADS=1` (every guest thread and held
mutex with each main-thread sample), `PS3_SYNCLOG=1` (failed locks, with the
lock object), `PS3_LWM_CHECK=1` (two threads inside one lightweight mutex).
`PS3_LWM_TRACE=<guest address>` logs acquisition and release order for one
guest lwmutex (see Phase 32); it filters out main-thread events to preserve
space for other guest threads.
For the job manager: `SPURS_PM_TRACE=1` (each policy-module run and how it
ended), `SPURS_PM_FLOW=1 SPURS_PM_FLOW_ALL=1` (the control-flow trail of a run
still going after 5 s; add `SPURS_PM_FLOW_FREEZE=<hex pc>` to keep the
transfers around one address), `SPU_DUMP_OVL=<existing dir>,0x4000` (each job body the
module streams in). Do not set `SPU_ATOM_EA`: it ignores its line cap and wrote
1.8 GB in 30 s.

Build note: `GT5P_*` compile definitions are scoped to `src/main.cpp`. Do not
put a definition on the whole `gt5p` target; changing one recompiles all ten
lifted chunks at once and exhausts memory. If a full rebuild is needed, set
`CMAKE_BUILD_PARALLEL_LEVEL=4` first.

The ps3recomp checkout at `../ps3recomp-gt5p-master` carries local, uncommitted
changes in 63 files under `include/`, `libs/`, `runtime/` and `tools/` (2026-10-20). The disc build does not
boot without the ones in `libs/spurs/cellSpurs.c`, `libs/system/cellGame.c`
`runtime/syscalls/lv2_register.c` and `libs/video/cellGcmSys.*`, and `src/main.cpp` no longer compiles
without the ones in `runtime/syscalls/sys_ppu_thread.*`.
A copy is kept in `patches/ps3recomp-5244db9-local.patch`; refresh it after any
further change there, and do not reset that checkout without it.

### RPCS3 as a reference

RPCS3 (install path in `AGENTS.local.md`) runs this build, and its log
is the reference for what a correct boot does.

- Boot: `rpcs3.exe --no-gui "<dump>\PS3_GAME\USRDIR\EBOOT.BIN"`. A game window
  opens. The first boot compiles for about four minutes before the game starts.
- The log is `log\RPCS3.log`. RPCS3 locks it while running; close RPCS3 first.
- `python scripts/rpcs3log.py <log> --copy scratch/rpcs3.log` summarises it.
- RPCS3 is GPLv2. Read it and its logs to learn behaviour; do not copy its code
  into this repo or into ps3recomp.
- RPCS3's hard disk now holds the game's own install at
  `dev_hdd0\game\BCUS98158` (4,345 files, 4.0 GB, possibly incomplete),
  including a `PDIPFS` tree.

Useful commands:

- `python scripts/soak.py 6 40` runs six boots and prints counts per run.
- `python scripts/boot.py 40 NAME=VALUE ...` runs one boot and summarises the
  log. `PS3_HLE_TRACE=200000 PS3_SCTRACE=1` traces imports and syscalls.
- `python scripts/cdis.py 0xADDR` disassembles a function.
- On a crash the port prints the faulting thread's guest call chain and
  registers.

## Plan

Steps 1 to 5 have been done once; step 6 is where the work is.

1. **Get a plain ELF.** Done: `input/disc/USRDIR/EMAIN.elf`.
2. **Measure the gap.** Done.
3. **Load it into Ghidra** and build the function database. Use it to locate the
   disc-build counterparts of the v02.00 functions the patches depend on.
4. **Re-derive the build-specific inputs** in the table above, one at a time.
   Do not carry a v02.00 address across without confirming the function at the
   new address is the same code.
5. **Lift, patch and build** with the README pipeline, using the new values.
6. **Compare boot behaviour** with upstream's milestone: 116 PDIPFS assets,
   deterministic across runs (`bash scripts/soak.sh 8 40`).

Keep disc-build values separate from upstream's so the fork can still merge from
`upstream`. Prefer new config files or parameters over editing v02.00 values in
place.

## Per-build constants

Addresses and boot settings that belong to one executable live in
[config/targets.json](../config/targets.json), keyed by title id. Add a new
build-specific value there, not in a script or source file.

- Scripts read it through [scripts/target.py](../scripts/target.py). The build in
  use is `GT5P_TARGET`, else the first line of `input/target`, else `NPUA80075`.
  On this machine `input/target` says `BCUS98158`.
- CMake reads the same file. Pass the build explicitly:
  `scripts\build.cmd -DGT5P_TARGET=BCUS98158`.
- `scripts/jumptables.py --write`, `scripts/setjmp_patch.py` and
  `scripts/lift_spu_jobs.py` follow the target. `lift_spu_jobs.py` also cuts the
  policy module out of the executable and lifts it.
- `scripts/find_setjmp.py` locates the guest `setjmp`/`longjmp` by instruction
  shape, for a build where their addresses are not known.

Layout this machine uses for the disc build:

- `input/EMAIN.ELF` is the decrypted disc executable.
- `input/pkg/` holds `PARAM.SFO` and `USRDIR/`. The large files in `USRDIR` are
  NTFS hard links to the dump, not copies. Deleting them is safe; writing to
  them changes the dump.
- `../ps3recomp` is a junction to `../ps3recomp-gt5p-master`, because several
  scripts look for the toolkit under that name.

## Tools

### In this repo

Run Python through the repo's virtual environment: `.venv\Scripts\python`.

| Script | Purpose |
| --- | --- |
| `scripts/build.cmd` | Configure and build Release with clang-cl and Ninja |
| `scripts/self_metainfo.py`, `scripts/decrypt_self.py` | SELF decryption helpers; need a `data/keys` file that is not in the repo |
| `scripts/setjmp_patch.py` | Post-lift patch, required after every lift |
| `scripts/spin_patch.py` | Post-lift patch, required after every lift: guest spin waits on SPU progress yield (`spin_waits` in `config/targets.json`) |
| `scripts/ppu_native_patch.py` | Post-lift patch, required after every lift (after `spin_patch.py`): native replacements at the entry of listed lifted PPU functions (`ppu_native_hooks`; `src/gt5p_ppu_native.cpp`); 01.04: the block copy (`GT5P_PPU_MEMMOVE=0` off) |
| `scripts/ui_mask_patch.py` | Post-lift patch, required after every lift: text fade/clip masks centred in ultrawide (`ui_mask_sites`, Prologue's `ui_label_mask_func`; `GT5P_UI_MASK_FIX=0` off) |
| `scripts/script_error_patch.py` | Post-lift patch, required after every lift: logs the game's script errors at `script_error_func` before they throw (`GT5P_SCRIPT_ERROR_LOG=0` off) |
| `scripts/guest_eh_patch.py` | Post-lift patch, required for targets with `guest_eh` (2.11): delivers guest C++ exceptions to armed catch sites (`src/gt5p_guest_eh.cpp`); `GT5P_GUEST_EH=0` off |
| `scripts/spu_native_patch.py` | Post-SPU-lift patch, required: hooks native replacements (`src/gt5p_spu_native.c`) into lifted SPU blocks (`spu_native_hooks`); `GT5P_SPU_NATIVE=0` off, `=2` check |
| `scripts/spu_regpromo.py` | Post-SPU-lift patch, after `spu_native_patch.py`: copies of hot lifted SPU functions with registers in locals (`spu_regpromo`); `GT5P_SPU_REGPROMO=0` off (default), `1` on, `2` check, `3` A/B; measured slower (Phase 44) |
| `scripts/spu_region.py` | Post-SPU-lift patch, required, after `spu_regpromo.py`: merges listed loops of lifted SPU functions into one with registers as `__m128i` locals (`spu_regions`); `GT5P_SPU_REGION=1` default, `0` off, `3` A/B; Eiger frames 7.5-8% shorter (Phase 45) |
| `scripts/spu_ib_direct.py` | Post-SPU-lift patch, required, after `spu_region.py`: computed branches in the job bodies dispatch straight to nearby `ila`-loaded entries (`switch`, trampoline fallback); runtime `SPU_IB_DIRECT=1` (on by default with 4 or fewer CPUs, `GT5P_FEW_CPUS`) |
| `scripts/test/spu_loop_bench.py`, `scripts/diag/spu_capture_patch.py` | Offline timing and exact comparison of a lifted SPU routine on captured real states (`GT5P_SPU_CAPTURE`; Phase 45) |
| `scripts/lift_spu_jobs.py` | Lift the policy module, the captured job images and the job bodies; writes `src/gen/spu_workloads_bcus98158.c` |
| `scripts/soak.sh`, `soak.py`, `boot.py` | Repeated or single headless boots with a summary |
| `scripts/test/*.ps1` | Drive the game to a page and measure or shoot it (table under "Start here") |
| `scripts/diag/*.py` | Log readers, call-count instrumenters, RenderDoc scripts (under "Start here") |
| `scripts/dis.py`, `cdis.py`, `xref.py`, `vtab.py`, `rtti.py`, `jumptables.py` | Static analysis helpers over the ELF (`cdis.py 0xADDR` disassembles a function, `xref.py 0xADDR` lists callers, `vtab.py 0xVTABLE` lists slots) |
| `scripts/audit_branch.py`, `audit_cmp.py`, `bbcount.py` | Lifter audits and basic-block counting |

### ps3recomp

Checked out at `../ps3recomp-gt5p-master`, on `master`. The README was tested at
commit `795ac34`; if a build misbehaves, check that commit out before debugging
anything else. `scripts/build.cmd` finds it by that path, or set `PS3RECOMP_DIR`.

Its `tools/` folder holds `pkg_extract.py`, `elf_parser.py`,
`find_functions.py`, `ppu_lifter.py` and `gen_hle_nids.py`.

### RPCS3

Used for decryption only: **Utilities > Decrypt PS3 Binaries**. It writes a
`.elf` next to the file it was given. This replaces the `ps3sce` step in the
README, which needs a tool with no prebuilt Windows release and a keys file.
Upstream validated its pipeline with `ps3sce`, not RPCS3, so if a lift looks
wrong, suspect the decrypted file first.

### Ghidra

Ghidra 12.1.4 is installed; its path is in `AGENTS.local.md`.
It needs JDK 21, which is at `C:\Program Files\Java\jdk-21.0.4`. The `java` on
PATH is Java 8, so point Ghidra at the JDK 21 folder explicitly.

The target is a 64-bit big-endian PowerPC ELF. Keep the Ghidra project outside
the repo, or under a gitignored folder such as `analysis/`.

### REA

[morluto/rea](https://github.com/morluto/rea) is an MCP server and CLI that lets
an agent drive a reverse-engineering backend, here Ghidra, and returns findings
with their evidence.

- Installed globally as `rea` (6.4.0, `npm install --global rea-agents`) and
  registered with Claude Code as the `rea` MCP server in `~/.claude.json`. Its
  skill, `reverse-engineer-anything`, is in `~/.claude/skills/`.
- The server entry sets `JAVA_HOME` (JDK 21) and `GHIDRA_INSTALL_DIR`. When
  running `rea` from a terminal, set `JAVA_HOME` to the JDK 21 folder first,
  because the default `java` is Java 8 and REA rejects it.
- Check health with `rea doctor --client claude_code --provider ghidra` and
  `rea mcp doctor`.
- On Windows the Ghidra provider is read-only: REA reports that it does not
  allow database changes such as renaming or annotating. Do those in the Ghidra
  GUI.

Use REA for questions about the binary: what a function does, who calls it,
where a value comes from. Use the ps3recomp tools for anything that feeds the
lift, so the pipeline's inputs stay reproducible from scripts.

### Build toolchain

Visual Studio 2022 Community (C++ workload), LLVM 23 at `C:\Program Files\LLVM`,
CMake, Ninja, Python 3.13. All installed. `scripts/build.cmd` hard-codes the
Visual Studio and LLVM paths.

## Working rules

- **Measure before concluding.** The upstream log records that structural
  readings of lifted code were wrong far more often than the measurements under
  them. Before stating a conclusion, run the command that would falsify it.
  Label anything untested as a hypothesis in the text itself.
- **Set `PS3_VERBOSE=0` when a number matters.** Verbose logging serialises every
  guest thread on one lock and changes what the title does.
- **Use `PS3_HEADLESS=1`** for automated runs.
- **Host backtraces mis-attribute frames.** Do not treat a repeated function in
  a backtrace as a finding.
- **Record findings** in [docs/progress.md](progress.md), newest phase
  first, leaving earlier readings in place when later ones correct them.

## What must never be committed

No game data, keys, decrypted executables or generated source. `.gitignore`
already covers `input/`, `generated/`, `analysis/`, `data/keys`, `build/` and the
game file extensions. Ghidra databases and decompiler output derived from the
game binary belong in those ignored folders too. Do not paste decompiled game
code into tracked files; describe behaviour and cite addresses.

This is enforced, not just asked for:

- `scripts/check_no_game_files.py` refuses files by name, extension, directory,
  size and magic bytes, so a renamed or force-added game file is still caught.
- `.githooks/pre-commit` runs it on every commit. Enable it once per clone with
  `git config core.hooksPath .githooks`. It is enabled on this machine.
- `.github/workflows/no-game-files.yml` runs it on GitHub for every push.
- Never bypass it with `git commit --no-verify` or `git add -f`. If it refuses a
  file that is legitimately ours, change the rule in the script and say why.
