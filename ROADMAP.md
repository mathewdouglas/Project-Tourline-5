# Project Tourline 5 — Roadmap (0.4.x to 1.0.0)

**Current release:** **v0.7.0** (2026-12-20) — see [v0.7.0 release notes](docs/release-notes-0.7.0.md) and [CHANGELOG.md](CHANGELOG.md).

**Next:** 0.8.0 (locked 60 FPS on a crowded grid) and remaining 0.7.x items (mode status matrix, rendering bug triage, language selector).

**Guiding principle:** 1.0 means a newcomer with a US disc can set up, race, and file a reproducible bug. We measure before optimizing, fix what stops people from playing first, decide the supported engine before per-engine work, then widen reach and freeze.

---

## Milestones

| Milestone | Focus | Status |
|---|---|---|
| **0.4.0** | **Performance, live detail/camera controls & critical fixes:** Per-release regression gate with PGO stale-profile guard; walker 2D fast path; W6 multi-core split; ~1.5 s background menu shader warmup; 2.11 GUI-launcher update fix (#103); HDR cockpit raindrops (#111) & wet-track reflections (#112); Photo Mode capture/tint fixes (#106); live LOD & shadow controls (`F1 > DETAIL`); live cockpit FOV (`F1 > GAME`); garage save repair (`F1 > SYSTEM`). | **Released** (2026-12-09) |
| **0.4.1** | **Docs, low-core gate, launcher cap & cache/RAM measurement:** Updated README and roadmap; 4-core/8-thread and 4-core/4-thread regression gate lanes with sim-thread priority fix and 30 FPS cap verification; launcher exposure of `performance.frame_cap`; second-launch warmup and 16 GB / 12 GB RAM/paging measurement to decide when memory trimming lands. | **Released** (2026-12-09; 0.4.2 followed on 2026-12-10) |
| **0.5.0** | **Setup hardening, stability & diagnostics:** Checksummed RPCS3 download with mirror URL and clear error paths (done on `0.5.0`: no mirror is hosted for now, so a failed download tells the player to download the file manually); ~~manual import of unpacked or user-supplied updates~~ (done on `0.5.0`); ~~FAT32-split `GT.VOL` joining before disc check~~ (done on `0.5.0`); ~~setup/update logs included in problem reports~~ (done on `0.5.0`); ~~local crash dump/report naming faulting DLL and Windows/Defender stop reasons~~ (done on `0.5.0`); ~~soak test in the release gate~~ (done on `0.5.0`: High Speed Ring passed its 2-hour soak, 6 h 41 min in all; the Monza 01.04 and 2.11 soaks were left out by decision); input-delay investigation (#72); ~~confirm garage save repair across reported saves (#73/#98/#105)~~ (confirmed resolved 2026-12-10); ~~conditional free-after-warmup / low-RAM sizing if the 0.4.1 measurement shows >=10% warmup CPU share or paging at 16 GB~~ (done on `0.5.0`: low-RAM pipeline scope swap, below 24 GB). | **Released** (2026-12-11, #72 input delay moved later; 0.5.1 on 2026-12-12) |
| **0.6.0** | **2.11 decision gate** (decided early: 2.11 is no longer experimental from 0.5.0, judged on par with 01.04)**:** ~~Resolve remaining 2.11 blockers (#102/#103)~~ (#103 closed), soak migrated saves, and promote 2.11 only if it meets the 1.0 stability and pacing bars. **Outcome:** both engines are supported. The 0.6.x line also shipped the large CPU work (native car-geometry VM, async draw preparation; Monza 01.04 49.3 -> 59.3 FPS on the gate), render-only Unlock FPS on both engines (0.6.1), mouse in menus and gear binding on any device (0.6.2, #82, #119), and the disc shader pass with saved race pipelines (0.6.3), with its Frame Generation/DLSS hotfix (0.6.4). | **Released** (0.6.0 2026-12-14; 0.6.1 2026-12-14; 0.6.2 2026-12-16; 0.6.3 and 0.6.4 2026-12-17) |
| **0.7.0** | **Upscaling for all GPUs, mode coverage & language:** (1) **AMD FSR 3.1 upscaling and Native AA** through a second upscaler plug-in (`pt5_upscale_fsr.dll`, FidelityFX SDK v1.1.4, MIT, AMD's signed DLL), using the same motion vectors, depth, jitter and texture LOD bias as DLSS so switching between them builds no new shaders (started 2026-12-18); then SMAA for players without a temporal upscaler (done 2026-12-18, `RSX_AA=smaa`); then texture LOD bias checks for DLSS/DLAA/FSR. (2) Shader stutter follow-up from 0.6.4: the ~200 slow pipeline builds left with Frame Generation on (keep-blend hypothesis refuted 2026-12-18), and race profiles for ultrawide/Frame Generation installs. (3) Full status matrix for Photo Mode, Course Maker, replays, and B-Spec (fix cheap blockers, document the rest); clean replay video export failure and Photo Mode export. (4) Rendering bug triage (#100, #93, #71, #69, #67, #33, #11, #49). (5) Language selector (#50). (6) Conditional opt-in DXGI VRAM budget if testing shows paging/evictions on 8 GB cards (opt-in switch built 2026-12-18, `RSX_VRAM_BUDGET=1`; 720p uses under 1 GB of 7.2, high-resolution 8 GB check owed). Deferred from the FSR plan: FSR Frame Generation (proxy swap chain), XeSS. | **In progress** (from 2026-12-18) |
| **0.8.0** | **Locked 60 FPS on a crowded grid:** Resume crowded-grid Monza performance work behind the regression gate. Start with static + sampling SPU job profiling to rank W6 workloads, then cut W6 ms/frame by >=15% while keeping bit-exact offline replay digests unchanged. Build free-after-warmup / low-RAM sizing here if the 0.4.1 measurement shows 3–10% warmup share or >=1 GB resident (and it was not pulled into 0.5.0). **Bar:** crowded Monza on the reference PC (60 Hz display, VSync on) with zero Present intervals over 25 ms and zero dropped frames. | Planned |
| **0.9.0** | **Release Candidate freeze:** Bug fixes only; clean-VM Windows 10 & 11 setup tests; gamepad, steering wheel, Steam Controller, and DualShock 4 Bluetooth smoke tests; antivirus vendor submissions. | Planned |
| **1.0.0** | **1.0 release:** Definition of done met, no new features. | Planned |

---

## 1.0.0 Definition of Done

- **Measurement conditions:** 1080p, 60 Hz display with VSync on, Frame Generation off, on named routes and settings.
- **Setup:** Clean Windows 10 and Windows 11 — disc folder to first race in 15 minutes or less, 10/10 runs; a blocked RPCS3 URL falls back to a clear manual download path (no mirror is hosted).
- **Performance (reference i5-12400F + RTX 4060):** Solo and races of 8 cars or fewer show no Present interval over 25 ms across 5 named tracks; crowded 16-car grids hold a locked 60 FPS (0.8.0 bar); below the 60 FPS tier, a clean 30 FPS cap.
- **CPU tiers:** 6-core/12-thread CPUs target the 60 FPS tier; 4-core CPUs run the official 30 FPS cap.
- **Stability:** 2-hour soak at 1x speed on 3 tracks with 0 crashes, 0 hangs, and no input-lag growth; no open crash issue with a reproducer.
- **Saves:** 1.x loads 1.0 saves cleanly, verified by the release gate.
- **GPUs:** NVIDIA verified; AMD and Intel at least community-tested.
- **Documentation & hygiene:** README, FAQ, known issues, mode status table, and support matrix current; no-game-files CI green; every runtime feature has an environment-variable rollback switch.

---

## Key Decisions

- **Locked 60 FPS on a crowded grid is a 1.0 requirement** (targeted in 0.8.0, the one milestone with a dedicated performance bar). Any performance change that delivers under 30% of its expected gain is stopped rather than carried forward.
- **Every runtime change ships with a rollback switch** (`=0` env var) and must preserve bit-exact offline replay digests when disabled.
- **Memory behaviour stays transparent:** low-RAM adjustments are logged and surfaced in the profiler rather than shrinking silently, and caches remain bounded.
- **Clean-room & legal boundaries:** Project Tourline 5 never ships a native PKG unpacker, game-derived shader packs, or RPCS3 code.

---

## Left Out of 1.0

These are explicitly out of scope for 1.0 (some may be revisited in post-1.0 patches):

- Online / LAN multiplayer (PSN services for GT5 shut down in 2013)
- Vulkan / Linux / Steam Deck ports
- Non-US disc regions and update `2.17`
- Built-in DLC or update installers, save/credit editors, and texture packs
- Course Maker export, HDR output, and mouse steering
- Optional hardware ray tracing (DXR). Defer all prototyping until after 1.0. If revisited, start with one PIX or RenderDoc D3D12 frame capture to check mesh alignment and assess topology conversion. Consider frozen-frame ambient occlusion in Photo Mode or the Showroom as the first effect.
- Non-AVX2 CPU support and build-on-user-PC tooling
- Code signing (unless antivirus vendor submissions fail)
- Long-tail wheel hardware quirks (#82) and per-event rule tweaks (#104), handled as normal patches
