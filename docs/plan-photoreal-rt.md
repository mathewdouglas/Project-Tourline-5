# Plan: photorealistic ray tracing

Status (2026-12-22): investigation only. Nothing was built, run or measured for
it. Labels used below:

- **Code**: read in the source on this branch (`68e99d4`).
- **Log**: taken from a run made earlier, already on disk.
- **Vendor**: stated by the vendor's own document, linked at the end.
- **Estimate** / **Hypothesis**: not checked. Do not quote as a result.

`dxr:N` is a line of `libs/video/rsx_rt_dxr.h` in the runtime, and `backend:N` a
line of `rsx_d3d12_backend.c`. Both come from
`patches/ps3recomp-5244db9-local.patch`.

## Summary

1. **Hardware ray tracing almost certainly does not run in v0.8.0.** The trace
   shader uses two names that are declared nowhere (`sw`, `sh`, `dxr:1202`). DXC
   should reject it, and the code then falls back to the screen-space effects
   without telling the player. Fix this first.
2. **The biggest limit is how the light is added, not how many rays are cast.**
   GT5 draws a finished, lit picture, and the ray-traced result is a tint and an
   addition on top of it. Shadows darken light the sun never gave, and car
   reflections are added to the reflections GT5 already drew.
3. **The game's shaders can give us what is missing.** We already rewrite every
   fragment program to add a motion-vector output. The same method can output the
   sun's share of a pixel, its reflection weight and its reflection direction,
   straight from GT5's own material maths. This is the central idea of the plan.
4. **Path:** a hybrid renderer. Keep GT5's materials and base lighting, and
   replace its sun shadows, car reflections and ambient light with traced ones.
   Do not aim for full path tracing in races.
5. **Best first stage: Stage 1, repair and correct what exists.** It is small,
   changes no game shader, and every later comparison depends on it.

## 1. What the current implementation does

### 1.1 Passes (Code)

The effects run once a frame, after GT5's last depth-tested draw into the scene
target and before DLSS/FSR, SMAA, GT5's exposure and bloom, and the HUD
(`backend:26600`).

| Pass | Resolution | Work per pixel |
| --- | --- | --- |
| Static track structure | - | Rebuilt when the set of visible meshes changes, or every 60 frames |
| Moving-object structure | - | Rebuilt every frame |
| Trace (`cs_6_5`, inline `RayQuery`) | 0.5x, 0.75x or 1.0x per axis | See 1.2 |
| Volumetric light | 1/4 per axis | 8 steps, a sun ray each; at night up to 4 headlight rays a step |
| À-Trous filter, 3 passes | Trace size | 9 taps each. Reflections pass through unfiltered |
| Composite | Full | 9-tap depth-aware upsample, then the blend in 1.4 |

There are three hardware tiers: `RSX_RT=3` shadows and AO, `4` adds reflections,
`5` adds GI, lamps, headlights and volumetrics.

### 1.2 Rays (Code)

| Effect | Rays, near / over 45 m / over 110 m | Range |
| --- | --- | --- |
| Primary (material and normal) | 1, to 75 m | Short window around the depth |
| Sun shadow | 4 / 2 / 1 | 240 m |
| AO and diffuse GI, shared | 6 / 3 / 2 (at most 4 when GI is off) | 5-9 m outdoors, 2.4 m indoors |
| Headlights and tail lights | Up to 2 for each of 8 cars, at night | 40 m / 12 m |
| Lamps | Up to 1 for each of 16 | 38 m |
| Bright screen pixels | 1 shadow ray, chosen from 8 candidates | 30 m |
| Reflection | 1, glossy moving objects only | 140 m |

A bad night pixel can cost over 40 rays; a daylight one about 12.

### 1.3 What the rays can hit (Code)

- Only meshes GT5 drew into the scene target **this frame**, as one triangle
  soup for the track (147,456 triangles at most) and one for moving objects
  (49,152). When a buffer is full, the rest is dropped without a message.
- Each triangle has three normals and one flat colour: the average of four
  blocks of the draw's first 2D texture. No UVs, textures or normal maps.
- "Glossy" means the draw samples a cubemap. "Chrome or glass" means the
  average colour is nearly white or nearly black (`dxr:454`), so white and black
  paint counts as chrome.
- Blended draws are left out. Alpha-tested ones are in, but as solid triangles
  (`dxr:2049`), so a fence or a tree card should cast a solid shadow.
- Lamps are found by "small, static and bright texture" (`dxr:508`).

### 1.4 How light is added (Code)

`colour = scene x shadowTint x AO + (scene + 0.04) x GI + reflection x 0.42 + fog`

`shadowTint` runs from a dark blue to a slight warm boost. The scene target is
`R16G16B16A16_UNORM`, so everything is clamped to 1.0. Whether its values are
linear or sRGB-encoded has not been measured
([plan-fsr3-xess.md](plan-fsr3-xess.md), 4.1).

### 1.5 History (Code)

One exponential blend (22% new) with a colour clamp. There is **no depth, normal
or object test**, so uncovered pixels take the wrong history. Motion vectors
exist only while DLSS, FSR or frame generation is on; otherwise cars are
reprojected as if parked. "ReSTIR-style" is a choice between 8 screen pixels in
one frame. Nothing is reused between frames or neighbours, which is where ReSTIR
gets its quality.

### 1.6 Cost: what is known

| Item | Value | Kind |
| --- | --- | --- |
| Whole-frame GPU, RT off | 4.18 ms Monza 01.04, 5.37 ms solo, 3.88 ms Monza 2.11 (v0.8.0 gate). A recent run of the same Monza scene rendered 1280x720 | Log |
| Replay thread, RT off | 8-11.5 ms crowded Monza, 3.7 ms solo | Log |
| GPU cost of any RT pass | **Never measured** | - |
| CPU cost of collecting geometry | **Never measured**. It runs on the command walker, the thread that limits crowded races | Code |
| FPS with RT | 41.8-60 per 5 s at 720p, full trace scale (`dxr_opt`), one run, capped at 60, no matched run without RT | Log |

Older logs show three problems the progress notes do not:

- **The mesh cache mostly misses:** 39% hits after 3,600 frames in `dxr_opt`,
  32% after 4,800 in the user's session. Misses decode vertices on the CPU.
- **The static structure is not reused while driving.** In `dxr_opt` the reuse
  count stands at 194 from frame 600 to 3,600, while the notes read those 194 as
  a gain. The set of visible meshes changes almost every frame, so the
  slow-build, fast-trace kind is rebuilt each time. Menus do reuse it.
- **The moving-object buffer is full** (exactly 49,152) in many logged menu and
  showroom frames, so parts of the scene are missing there.

## 2. Defects to fix before adding anything

| # | Defect | Effect | Evidence |
| --- | --- | --- | --- |
| D1 | `sw` and `sh` undeclared in the only trace shader | All three hardware tiers fall back to screen-space. GT5's shadow maps stay on in that case | Code. Added in `3f632dc` (12:53, Dec 22) and present in tag `v0.8.0`. The last log with working DXR is from 07:22 that day. Not compiled here, so confirm it |
| D2 | GI and AO rays accept the first triangle found, not the nearest (`dxr:786`, `dxr:973`), yet use its distance and colour | Light and colour from the wrong surface, unstable AO | Code |
| D3 | Surfaces facing away from the sun get `sunVis = 1` (`dxr:950`), and so the *sunlit boost* | Shaded sides are brightened | Code |
| D4 | Traced sun shadows need sky in the top 12% of the picture (`dxr:840`, `927`), but GT5's shadow maps are skipped regardless | Under a bridge, in a tunnel or behind a cockpit roof, sun shadows may vanish | Code; look not checked |
| D5 | The rear-view mirror is inside the scene target with its own camera; the pass uses the main camera for every pixel | Wrong shadows, AO and GI in the mirror | Code |
| D6 | RT turns MSAA off for the scene (`backend:17940`) but turns on no other anti-aliasing | Jagged picture unless DLSS, FSR or SMAA is on | Code |
| D7 | Mesh and colour caches are keyed by guest address and never checked against content | Stale shapes or colours after a track or car change; against the rule in AGENTS.md | Code |
| D8 | Sun radius 0.036 rad; the real sun's is about 0.0047 | Shadow edges about 8 times too soft | Code |
| D9 | The lamp rule reports 16 lamps, the maximum, in daylight on High Speed Ring | White signs probably act as lamps | Log; cause is a hypothesis |
| D10 | Every moving glossy object gets headlights, placed 1.8 m ahead of its origin | Lights on cars whose lights are off; one lamp instead of two | Code |
| D11 | The release notes and changelog say RT Standard has one-bounce GI; the code enables GI only in RT Full (`dxr:2145`) | Wrong description | Code |

## 3. What limits photorealism, ranked

| Rank | Gap | Why it shows |
| --- | --- | --- |
| 1 | **Light is added to a finished picture** | A shadow darkens the sky light and highlights in a pixel, not just the sun. In shadow the whole pixel falls to about a third. It reads as a grey overlay |
| 2 | **Car paint and glass reflect twice** | GT5's paint already adds `3 x Fresnel x alpha x cube`, with a 256x256 cube it draws every frame (progress-gt5.md, #93). The traced reflection goes on top. Cars fill the screen, so this is the most visible material error |
| 3 | **The traced world is a flat-coloured part of the real one** | Reflections and bounces see one colour per triangle and only what the camera sees. Objects outside the view neither reflect nor cast shadows |
| 4 | **Sky light is a guess** | Taken from 12 pixels at the top of the picture, clamped and dimmed. Traced reflections that miss use an invented gradient, although GT5's cube holds the real surroundings |
| 5 | **Noise, ghosting, lost detail** | No history rejection, no motion vectors without an upscaler, unfiltered reflections |
| 6 | **Short, crude GI** | 5-9 m reach, a linear fade, and bounce light read from the visible picture. That picture contains highlights and fog |
| 7 | **Night light is invented** | Guessed positions, colours and strengths, no link to whether a lamp is on |
| 8 | **Clamping at 1.0** | Bright sun glints, lamps and sky lose range before exposure and bloom |
| 9 | **Smoke, glass and spray** | RT runs after them, so shadows and AO of the surface behind are laid over them |
| 10 | **2010 assets** | Low-polygon trackside, small textures, standard cars. Lighting cannot fix these |

**Baked light.** GT5's road program has a lightmap and a separate shadow term
(progress-gt5.md, the purple-road entry). Tracing full GI on top of the lightmap
doubles ambient light, and any light painted into textures stays there. So new
light must *replace* a term GT5 computed, or only remove ambient light (AO).

## 4. The central idea: let GT5's shaders report their parts

`mv_wrap_hlsl()` (`backend:11025`) already wraps each translated fragment
program and adds one output. Extend it, for opaque scene draws while RT is on:

| Output | How to get it | Use |
| --- | --- | --- |
| Sun share `S` | Evaluate the program with its shadow lookup forced to 1, and again forced to 0. `S` is the difference | `colour = unshadowed - (1 - traced visibility) x S`. Ambient light, lightmap and lamps stay untouched |
| Reflection weight `W` | The same with the reflection cube's sample at 1 and at 0 | `colour = colour - W x cube + W x traced`. This keeps GT5's Fresnel, masks and damage |
| Reflection direction | The coordinate the program passes to that cube. It already includes the normal map (#93 HLSL) | The ray direction, with no guessed normal |
| Shading normal | The coordinate of the diffuse cube (unit 11), or derived from the reflection direction | AO, GI, denoising |
| Albedo (approximate) | The colour-texture product before lighting, where the program's structure allows it | GI, denoising. Needed by Ray Reconstruction |

Why this should work: a reflection added linearly is recovered exactly by two
evaluations, and most of the program is shared, so the compiler can merge it.

**Hypotheses to check first**, from HLSL dumps already used in this project:

- how many scene programs sample a shadow unit or a reflection cube, and how
  many use the result linearly (the exact-alpha test in the paint is an
  exception to look for);
- whether fog or output encoding follows the split. Outputs must be taken before
  sRGB encoding, and scaled by the fog factor;
- the cost of 3 more render targets, and of cold shaders. Monza has about 700
  programs, and each needs a new variant while RT is on.

Draws the interpreter handles, or that fail the pattern, write a "no data" mark
and keep GT5's own shadow and reflection. That only works if GT5's shadow maps
are still drawn, so `RSX_RT_REPLACE_SHADOWS` must stay off until every shadowed
program is covered.

## 5. Techniques considered

The renderer uses inline `RayQuery` in compute. That needs DXR tier 1.1: RTX 20
and later, Radeon RX 6000 and later, Intel Arc. Others keep the screen-space
modes. Versions were checked on 2026-12-22.

| Technique | Fits? | GPUs | Licence | Verdict |
| --- | --- | --- | --- | --- |
| Split-sum shadows and reflections (section 4) | Yes, ours | Tier 1.1 | Ours | **Do, Stage 2** |
| Per-mesh structures, instances, textured hits | Yes. UV streams and D3D12 textures already exist | Tier 1.1 | Ours | **Do, Stage 3** |
| Proper temporal filter (depth, normal, object, hit distance) | Yes | All | Ours, from the SVGF paper | **Do, Stage 4** |
| FidelityFX shadow and reflection denoisers (SDK 1.1.4, the version we pin) | Yes, compute | All | MIT, can be modified and shipped | **Good fallback, Stage 4** |
| NRD 4.18.0 (SIGMA, REBLUR, RELAX) | Yes. Needs normal, roughness, view depth, motion, demodulated light | All (not limited to NVIDIA by its licence) | NVIDIA RTX SDKs: ship object code only, notices, not under open-source terms | **Option, Stage 4**, as a plug-in DLL |
| Radiance cache or probes | Yes. A small world-space hash grid suits a fast camera | Tier 1.1 | Own code from papers | **Do, Stage 5** |
| SHaRC 1.6.5 | Yes, compute. 160 MiB at the suggested size | Any with the needed atomics | NVIDIA RTX SDKs | Learn from its public design. Source cannot go into our MIT patch |
| ReSTIR DI and GI (paper; RTXDI 3.2.0) | Yes. The paper reports 9.3-166x lower error at one sample | Tier 1.1 | Paper free to implement; RTXDI is NVIDIA RTX SDKs | **DI at night in Stage 5.** GI only if the cache is not enough |
| DLSS Ray Reconstruction (310.9.16) | Yes, beside our DLSS plug-in. Needs albedo, specular albedo, normal, roughness, noisy colour | RTX 20 and later | DLSS terms as reviewed in [plan-dlss.md](plan-dlss.md); a second DLL, `nvngx_dlssd.dll` | **Stage 6**, after Stage 2 data exists |
| FSR Ray Regeneration 1.2.1 (SDK 2.4) | Yes. Takes shadow visibility, AO, diffuse or specular separately, so partial use is possible | RX 9000 only | AMD grant: binary redistribution with notices | **Stage 6**, second to NVIDIA by player count (unknown, see questions) |
| FSR Radiance Caching | Technical preview | RX 9000 only | AMD grant | Wait |
| Opacity micromaps | With `RayQuery` it needs Shader Model 6.9 and tier 1.2 | NVIDIA RTX. AMD and Intel had only plans when Microsoft's page was written | API free; NVIDIA's baker is NVIDIA RTX SDKs | Later. Test alpha in the query loop first |
| Shader execution reordering | **No.** `MaybeReorderThread` is allowed only in ray-generation shaders | RTX 40/50, Arc B reorder; others accept it | API | Only if we move to ray pipelines. Not worth it for this plan |
| RTX Remix | No. Built for fixed-function DirectX 8/9 | - | - | No |

**NVIDIA RTX SDKs licence.** NRD, SHaRC and RTXDI use the same text as each
other: distribute "in object code format" inside an application, on terms at
least as protective, and not in a way that would make the SDK subject to an
open-source licence. Our repository is MIT and our shaders are compiled from
source text on the player's PC. So their shader source must not go into the patch
or the exe. A separate plug-in with precompiled shaders, like the DLSS one, is
the only shape I would consider. This is my reading, not legal advice.

### Is full path tracing feasible?

- **In a race: no, not as a goal.** It needs true material data for every
  surface, all lights, the whole track in memory and no baked light. The cost is
  also out of reach of an RTX 4060 at 60 FPS with 16 cars (Estimate).
- **As a still picture: yes, later.** A paused frame can add up samples for
  seconds. That suits Photo Mode and gives a reference to judge the real-time
  result against. Photo Mode does not pass the scene test today (reported by the
  port we took the test from, not checked in ours), so it needs its own hook.

## 6. Performance

### Where the time goes

Crowded races are limited by the CPU. At Monza the GPU works about 4-5 ms of a
16.7 ms frame, so there is GPU time to spend and almost no walker time. Two rules
follow: **ray tracing must not add work to the walker**, and its GPU work must
not delay the replay thread.

### Budget for 60 FPS on an RTX 4060

All rows are **estimates** except where marked. Aim for 15 ms of GPU, leaving
1.7 ms spare.

| Item | 1080p output (720p render, Quality) | 1440p output (720p render, Performance) |
| --- | ---: | ---: |
| GT5's own drawing | 5.5 (gate: 3.9-5.4 measured) | 5.5 |
| Extra outputs (Stage 2) | 0.5 | 0.5 |
| Structure updates | 0.8 | 0.8 |
| Sun shadow, 1 ray | 0.7 | 0.7 |
| Reflections, 1 ray, glossy pixels only | 1.0 | 1.0 |
| AO and GI, 1 ray at half the pixels, plus cache | 1.5 | 1.5 |
| Night lights, 1-2 rays (replaces the sun ray) | 0.5 | 0.5 |
| Denoising | 2.0 | 2.0 |
| Upscaling and composite | 1.0 | 1.5 |
| **Total** | **13.5** | **14.0** |

How the denoiser row was reached: NVIDIA gives 0.40 ms (SIGMA) and 2.55 ms
(REBLUR, diffuse and specular) on an RTX 4080 at native 1440p. Scaled by pixels
to 720p and by shader throughput to a 4060 (about 3.2x slower), that is about
2.4 ms. Ours should be simpler. The point is that **denoising must run at the
upscaler's input size**: at native 1440p the same work would take about 9 ms.

**Ray Reconstruction** replaces both denoising and DLSS. NVIDIA lists 1.33 ms
(1080p) and 2.28 ms (1440p) for an RTX 4070, and 5.83 / 10.27 ms for an RTX 3060.
The 4060 is not listed. Scaled by core count it would be about 2.6 and 4.4 ms, so
it could fit on RTX 40 and 50. It is a poor choice on a 3060 or older at 60 FPS.

Native rendering at 1080p has 2.25 times the pixels and at 1440p 4 times. Neither
fits this budget on a 4060 with every effect on. Frame generation can raise the
displayed rate but not the game's own.

### Tiers

| Tier | Contents | Aim |
| --- | --- | --- |
| Off / screen-space | As today | No DXR 1.1, or weak GPU |
| **RT Shadows** | Traced sun, AO | RX 6600, RTX 2060/3050 class at 1080p with upscaling |
| **RT Standard** | + traced car, glass and wet-road reflections | RTX 3060, RX 6700/7600 class |
| **RT Full** | + sky light, GI, night lights, light shafts | RTX 4060 at 1080p or 1440p with upscaling |
| **RT Ultra** (new) | + more rays, higher render size, Ray Reconstruction or Ray Regeneration | RTX 4070 and up, RX 9070 |
| **Photo** (new) | Accumulated reference for a paused frame | Any DXR card, no 60 FPS goal |

The GPU classes are guesses until timed. Radeon RX 6000 is usually weaker at
tracing than its RTX rival, so test one before promising a tier.

## 7. Recommended order of work

Every stage is off by default until accepted, has a switch that restores the old
picture, and is judged on fixed scenes (section 8). Effort: S = days,
M = one to two weeks, L = several weeks, for a person working on it full time.

### Stage 1: repair, measure, correct (**done 2026-12-22**, see [progress-gt5.md](progress-gt5.md))

- Fix D1. Add an offline test that compiles every built-in shader, so this
  cannot ship again. Show the active mode in F1, F3 and the F8 report, and say
  when it fell back.
- Add GPU timestamps per pass and CPU time for geometry collection.
- Fix D2-D11: nearest hits; no boost on surfaces facing away; one decision about
  the sun used for both traced and game shadows; leave the mirror alone; real sun
  size; motion vectors and anti-aliasing whenever RT is on; validate caches.
- History checks on depth, normal and object.
- Take the sky from GT5's cube (unit 14) when a ray misses.

| | |
| --- | --- |
| Gain | High compared with v0.8.0 today, since hardware RT is most likely not running. Medium compared with the last working build |
| Cost | Roughly neutral on the GPU (nearest hits cost more, one real denoise history saves rays). Estimate |
| Effort, risk | S-M, low |
| Depends on | Nothing |
| Rollback | `RSX_RT_FIX=0`, with `RSX_RT_SUN_RADIUS` and `RSX_RT_CUBE_SKY` |

### Stage 2: correct shadows and reflections (section 4)

**Done 2026-12-23** (`RSX_RT_SPLIT`, see [progress-gt5.md](progress-gt5.md)): 337 of 354 shadowed
programs and 180 of 184 with the cube are first degree, and all 526 have a split variant. The scene
target already has 16 bits a channel but still stops at 1.0; making it float is open. Night, rain,
tunnel, showroom and 02.11 are not checked.

- First, offline: count the scene programs that fit the pattern.
- Then add the outputs. Do reflections on cars first, because they are the most
  visible and concern few programs. Sun shadows follow.
- Switch the scene target to float while RT is on (gap 8), if GT5's later passes
  accept it.

| | |
| --- | --- |
| Gain | Highest of all stages: removes gaps 1 and 2 |
| Cost | 0.3-0.8 ms GPU (Estimate), more video memory, and one shader build for players who turn RT on |
| Effort, risk | L, high: program coverage, pipeline count, first-use stutter. Players with RT off must see no new shaders |
| Depends on | Stage 1 |
| Rollback | `RSX_RT_SPLIT=0`; `RSX_RT_REFL_REPLACE=0` and `RSX_RT_SUN_REPLACE=0` separately |

### Next after 0.8.1 (user's decision, 2026-12-23): showroom light and mirror shadows

1. **Showroom light.** The car list keeps GT5's own shadows (`RSX_RT_WORLD_MIN`), because
   its sun vector (c466) is not what lights the car.
   - **Read from the shader dumps:** the pixel programs carry a light direction of their own.
     The diffuse term is `saturate(dot(N, fp_constants[k])) * shadow`. Of 302 different
     shadowed programs (High Speed Ring and Monza runs, which pass the car list), 283 have at
     least one such saturated dot with a constant; most have two, the second for the
     highlight with the reflected view vector. 19 have none and need another way.
   - **Not measured yet:** which value the constant has in the car list, and whether it is one
     direction for the whole car. **First step:** log it beside c466 in the car list and on a
     track. On a track the two should agree, which tests the reading.
   - **Then:** find `k` when the split variant is made (the dot that is multiplied by the
     shadow lookup), take the direction from the draws, and trace that instead of c466. Give
     it a wide radius for panel light. Reflections in paint and floor follow.
   - Also check the dealership, garage and GT Auto.
2. **Mirror shadows.** The pass leaves the rear-view mirror alone, but GT5's shadow maps are
   left out for the whole frame.
   - **Seen in screenshots, not a matched pair:** at Monza the front of a car in the mirror is
     in shade with ray tracing off and evenly lit with it on.
   - **Proposed:** draw the shadow maps again when the frame has a mirror, and let a flag for
     each draw decide whether the lookup counts: yes in the mirror, always lit in the main
     picture. The cost is GT5's shadow draws (200 to 500 a frame at Monza), to be measured.
     Tracing the mirror with its own camera is the alternative.
3. **Edges in the mirror and in foliage.** Ray tracing replaces the 4x MSAA with SMAA when no
   upscaler is on (`ray_wants_smaa`). The mirror and distant trees look clearly rougher with
   it. DLSS or FSR cover the main picture. Look at this together with the mirror.

### Stage 3: a real scene for the rays

**Done 2026-12-22:** the first point below (`RSX_RT_MESH`), and an average instead of a
real alpha test for fences and trees (`RSX_RT_CUTOUT`). The rest is open.

- One structure per mesh, built once and reused, with the object's matrix in the
  instance. This ends the per-frame rebuild and moves vertex work to the GPU or a
  worker, off the walker.
- Keep static meshes after they leave the view, in world cells with a memory
  limit. Drop them on track change or when their guest memory is rewritten.
- Real textures at hits. Alpha test for fences and trees. Car wheels and glass as
  their own materials.
- Let cars reflect other cars, with their own body excluded.

| | |
| --- | --- |
| Gain | High for reflections, shadows from outside the view, trees |
| Cost | Should lower CPU cost; +0.5-1 ms GPU (Estimate). 200-400 MB video memory (Estimate), so it needs a limit on 6-8 GB cards |
| Effort, risk | L, medium-high: object lifetime, detail-level swaps leaving two copies of a mesh |
| Depends on | Stage 1. May run beside Stage 2 |
| Rollback | `RSX_RT_SCENE=0`; `RSX_RT_KEEP=0`; `RSX_RT_HIT_TEX=0`; `RSX_RT_ALPHA=0` |

### Stage 4: clean, stable picture at 1 ray

- Denoise sun visibility, diffuse and reflections separately, each with the right
  history. Use reflected motion for reflections.
- Compare our filter with the MIT FidelityFX denoisers first, and NRD only if
  neither is good enough. Then cut rays to 1 per effect.

| | |
| --- | --- |
| Gain | High in motion: less noise and ghosting |
| Cost | About 2 ms, partly paid for by fewer rays (Estimate) |
| Effort, risk | M, medium |
| Depends on | Stage 1; best after Stage 2 |
| Rollback | `RSX_RT_DENOISE=0` (old filter) |

### Stage 5: ambient light and night

- Longer AO and GI rays with a small world radiance cache for the second bounce.
- Apply ambient light only where GT5's own ambient term can be replaced. Where a
  lightmap stays, use AO only.
- Lights from data: find GT5's own light list or lamp materials instead of
  guessing. Then true ReSTIR DI (reuse over time and neighbours) for headlights,
  floodlights and tunnels.
- Wet road: use GT5's own wetness term through the Stage 2 weight. Remove the
  invented puddles.

| | |
| --- | --- |
| Gain | High at night, in tunnels, forests and the wet. Medium in open daylight |
| Cost | 1.5-2.5 ms (Estimate) |
| Effort, risk | L, high: double lighting, unknown light data |
| Depends on | Stages 2, 3 and 4 |
| Rollback | `RSX_RT_CACHE=0`, `RSX_RT_RESTIR=0`, `RSX_RT_LIGHTS=0` |

### Stage 6: vendor denoisers, optional

Ray Reconstruction for RTX through a sibling of the DLSS plug-in, then Ray
Regeneration for RX 9000. Needs usable albedo, normals and roughness, and random
rather than screen-patterned samples (NVIDIA's guide warns against the kind of
noise we use). Gain medium, effort M, risk medium: guessed roughness may smear.
Rollback `RSX_RT_VENDOR=0`.

### Stage 7: Photo Mode reference and camera finish, optional

Accumulated tracing for a paused frame. A mild, optional film-like tone curve and
exposure, kept separate from RT so each can be judged alone. Gain high for
screenshots, effort M, low risk to races. Rollback `RSX_RT_PHOTO=0`,
`RSX_TONE=0`.

## 8. How to test later

Not run now. Another thread is measuring on this PC.

1. **Scenes, same camera, RT off and on:** High Speed Ring day (open sun, tunnel),
   Monza grid, Special Stage Route 5 night, Eiger or Le Mans in rain, a cockpit
   view, the mirror, trees and fences, a white, a black and a metallic car in the
   showroom, one standard car. On both 01.04 and 2.11.
2. **Correctness views** in `RSX_RT_DEBUG`: sun share, reflection weight, normals,
   history length, "no data" pixels. Stage 2 check: with traced values replaced by
   GT5's own shadow and cube, the picture must equal RT off within rounding.
3. **Motion:** 10-second clips of fast corners, a car passing, and a camera
   change. Compare with a still reference once Stage 7 exists.
4. **Cost:** GPU per pass, walker and replay CPU per frame, pacing and the race
   clock. Three or more alternating runs a side, as AGENTS.md says. RT off must
   stay within the release gate.
5. **Fallback:** a card without tier 1.1, a missing DXC, RT switched on
   mid-race, full video memory. Test AMD hardware before calling it supported.

## 9. What not to do

| Do not | Why |
| --- | --- |
| Raise ray counts or strengths now | Gaps 1-4 are errors, not noise. More rays make a wrong picture smoother |
| Add more invented light (puddles, softboxes, lamps, glow) | It moves away from GT5's materials, and each needed later fixes for false hits |
| Turn on GI over GT5's lightmap at full strength | Doubles ambient light |
| Start with Ray Reconstruction | It cleans the input it gets. Without true albedo and normals it cannot repair the lighting |
| Copy NRD, RTXDI or SHaRC source into the patch | Licence conflict (section 5) |
| Aim for path-traced races, or move to ray pipelines for reordering | Large rewrite without the data it needs |
| Skip GT5's shadow maps while any program still depends on them | Shadows disappear (D4) |
| Judge RT by FPS at Monza alone | The scene is CPU-limited, so GPU cost hides there |

## 10. Questions for the user

1. **v0.8.0:** if the compile failure is confirmed, do you want a small 0.8.1 fix,
   or to hold it for the next release? Until then RT tiers show screen-space
   effects.
2. **Look:** real-world light, even where it differs from GT5's art, or GT5's look
   with correct shadows and reflections? I recommend the second for the default.
3. **First-use cost:** is one longer shader preparation acceptable for players who
   turn RT on (Stage 2)?
4. **Target:** is "RT Full at 60 FPS, 1080p output with DLSS or FSR Quality, RTX
   4060" the right promise? And which AMD card can be tested?
5. **Closed plug-ins:** are optional binaries such as Ray Reconstruction and NRD
   acceptable beside the MIT code, as DLSS is now?
6. **Roadmap:** ROADMAP.md still puts ray tracing after 1.0. Should this plan
   replace that, or wait?

## Sources

Read on 2026-12-22. Release versions come from GitHub's release listings.

- NRD [README](https://github.com/NVIDIA-RTX/NRD) (timings, inputs) and
  [licence](https://github.com/NVIDIA-RTX/NRD/blob/master/LICENSE.txt)
- SHaRC [integration guide](https://github.com/NVIDIA-RTX/SHARC/blob/main/docs/Integration.md)
  and [licence](https://github.com/NVIDIA-RTX/SHARC/blob/main/License.md)
- RTXDI [repository](https://github.com/NVIDIA-RTX/RTXDI) and
  [licence](https://github.com/NVIDIA-RTX/RTXDI/blob/main/LICENSE.txt)
- DLSS [releases](https://github.com/NVIDIA/DLSS/releases) and the
  [Ray Reconstruction guide](https://github.com/NVIDIA/DLSS/tree/main/doc)
  (August 2026; inputs, timings, sampling advice)
- AMD [Ray Regeneration](https://gpuopen.com/amd-fsr-rayregeneration/),
  [its manual](https://gpuopen.com/manuals/fsr_sdk/techniques/denoising/),
  [Radiance Caching](https://gpuopen.com/amd-fsr-radiancecaching/) (from a search
  extract), [SDK licence](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/main/docs/license.md)
- FidelityFX SDK 1.1.4
  [denoiser](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v1.1.4/docs/techniques/denoiser.md)
  and [MIT licence](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v1.1.4/LICENSE.txt)
- Microsoft: [opacity micromaps](https://devblogs.microsoft.com/directx/omm/),
  [execution reordering](https://devblogs.microsoft.com/directx/ser/),
  [its HLSL specification](https://github.com/microsoft/hlsl-specs/blob/main/proposals/0027-shader-execution-reordering.md),
  [Agility SDK](https://devblogs.microsoft.com/directx/directx12agility/),
  [DXR specification](https://github.com/microsoft/DirectX-Specs/blob/master/d3d/Raytracing.md)
- Papers: [ReSTIR GI](https://research.nvidia.com/publication/2021-06_restir-gi-path-resampling-real-time-path-tracing)
  (figures from a search extract),
  [SVGF](https://research.nvidia.com/publication/2017-07_spatiotemporal-variance-guided-filtering-real-time-reconstruction-path-traced) (link checked, paper not re-read)
- [RTX Remix compatibility](https://docs.omniverse.nvidia.com/kit/docs/rtx_remix/latest/docs/introduction/intro-compatibility.html)
