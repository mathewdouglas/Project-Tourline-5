# Project Tourline 5 — v0.6.0 Release Notes (2026-12-14)

Major CPU performance release for both **01.04** and **2.11** (native AVX2+FMA car-geometry VM, asynchronous RSX draw preparation, and SPU W6 dispatch/block-merge optimizations), plus fixes for track-selection preview flickering and the 2.11 Master Mod Options hint.

## Performance

- **Native AVX2+FMA car-geometry VM (01.04 & 2.11):** Replaces the hot W4 car-render bytecode VM (`b0196FF40` on 01.04, byte-identical `b017BD780` on 2.11) with native AVX2+FMA unpack, skinning, culling, dynamic transforms, and vertex packing (`GT5P_NATIVE_W4_VM=0` / `GT5P_W4_VM_FMA=0` rollback). Guarded at runtime by CPUID + XGETBV so CPUs without AVX2/FMA fall back safely to lifted SSE4.1.
- **Asynchronous RSX draw preparation & walker fast paths:** Moves heavy draw-prep work onto a dedicated SPSC worker (`RSX_ASYNC_PREP=1`), enables direct vertex/index packet setup with SIMD vertex-program/constant updates (`RSX_PACKET_STATE=1`), and indexes the walker's bound-texture list (`RSX_TS_HASH=1`) on >4-CPU systems (`=0` rolls back each switch).
- **SPU W6 codegen & runtime optimizations (01.04 & 2.11):** Adds in-TU indirect-branch dispatch tables and pure basic-block merging on W6 (`b0173BF00` / `b01599C80`), fast uncontended SPU lock-line acquisition/release, and an inline small-DMA fast path.
- **CPU-topology-aware lane scaling:** 3-lane W6 splitting (`GT5P_W6_SPLIT=3`), dedicated walker affinity (`GT5P_WALKER_CPUS`), and elevated/dedicated async-prep affinity (`RSX_ASYNC_PREP_PRIO=above`, `RSX_ASYNC_PREP_CPUS`) engage at `>= 10` logical CPUs, keeping 4-core/4-thread and 4-core/8-thread systems unpinned.

## Fixed

- **Track selection preview flicker:** Moving track photos could flash or briefly show part of the track map. The renderer now refreshes the track-preview snapshot between dependent blur passes.
- **Master Mod on 2.11 (`SELECT PC settings` hint):** The Options hint now follows the game's `OptionProject` rather than loaded screen files (`GT5P_PROJECT_VTABLE=0` restores the old check), so the hint disappears when leaving Options and `SELECT` opens the mod's debug menu again in GT Mode and at the top menu.

---

## Verification Summary

- **Build:** Clean lift and fresh profile-guided builds of both engines from `9aebbd8` (01.04 and 2.11).
- **PGO fit (Gate 0):** `0` `hash_mismatch` and `0` `hot_stale` functions on both `BCUS98114-v104` and `BCUS98114-v211` (`1,198` unexercised) — **PASS**.
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.5.1) — **PASS**
  - **Gate 3 (B0 MFC golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, shipping defaults, `n=3`, `0` drops, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `59.30` | `49.30` | `+20.29%` | `7.91 / 22.30` | `3.08` | `38.11` | `3.96` | `9.3` | **PASS** |
| `solo_tt_104` | `59.95` | `59.88` | `+0.11%` | `3.29 / 6.06` | `0.04` | `8.05` | `5.41` | `0.0` | **PASS** |
| `monza_211` | `54.55` | `47.99` | `+13.68%` | `6.96 / 22.68` | `6.76` | `46.06` | `4.53` | `38.0` | **PASS** |

- **Unified Player ZIP:** `project-tourline-5-v0.6.0-windows-x64.zip` (`134` files, `227,323,575` bytes, no game data, SHA-256 `b4c9d8b9c38774a3b08195f29ff193230364fc3538a02b8e779d1be5d2c591e3`).
- **Windows Defender:** `0` threats in the ZIP or its extracted contents.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/64`, `gt5.exe` `1/65`, and `gt5_211.exe` `1/67` (Webroot `W32.Malware.gen`, same single-engine heuristic as 0.4.2–0.5.1); `tourline5.exe` `2/69` (APEX `Malicious`, Microsoft `Trojan:Win32/Wacatac.B!ml` — unsigned launcher ML false positive, cleared by local Windows Defender, tracked for 0.6.1); all 12 DLLs `0`.
