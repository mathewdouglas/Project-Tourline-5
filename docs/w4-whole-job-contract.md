# W4 Whole-Job Native Replacement Contract (`b0196FF40`, 01.04)

**Status:** Static reverse-engineering blueprint complete (2026-12-13, zero live game runs).  
**Target:** `BCUS98114` 01.04 SPU image `b0196FF40` (`0x04000..0x1189C`, 503 lifted functions).  
**Goal:** Replace the entire W4 car-geometry SPU job with a native C++ AVX2 bytecode VM (`GT5P_NATIVE_W4_VM=1`, `=0` rollback) to cut W4 CPU from **`64.6 ms/frame`** (4 SPU lanes) down to **`~10–15 ms/frame`**, freeing 3+ physical cores so the already-built `RSX_ASYNC_PREP=1` walker (**`7.71 ms/frame`** crowded busy = 130 FPS headroom) can unlock **80–120+ FPS**.

---

## 1. Why Whole-Job Replacement Is Required

On a 6-core / 12-thread desktop CPU with RTX 4060 (`~4.2 ms` GPU):
- Current all-time bit-exact Monza 01.04 record (`hyb4w4-r1x-on`, `RSX_ASYNC_PREP=0`, all 52 SPU images AVX2+selfloop + native `9500`/`C318`/`CD30`): **55.98 FPS** (2–12 s), crowded 5–7 s cycle `20.73 ms` (`48.2 FPS`).
- Current crowded CPU demand is `~123 ms/frame` across 6 physical cores:
  - **W4 (`b0196FF40`, 4 SPURS lanes):** `64.58 ms/frame` (`16.15 ms/lane`) — **52% of total CPU!**
  - **W6 (`b0173BF00`):** `~17 ms/frame`
  - **RSX Walker:** `14.22 ms/frame` (`RSX_ASYNC_PREP=0`) → **`7.71 ms/frame`** (`RSX_ASYNC_PREP=1`, proven in `hyb3on-r1x-on`) + `~7.5 ms` Stage 2 draw-prep
  - **D3D12 Replay + PPU:** `~26 ms/frame`
- Leaf-by-leaf SPU kernel hooking (`9500`, `C318`, `CD30`, `cull`, `skin`) hits diminishing returns because ~50%+ of W4's remaining `64.6 ms` is spent in:
  1. Per-opcode SPU interpreter glue (`spu_ls_read128` + `rotqby` + `shufb` unaligned scalar loads/stores, 16-byte stack spills, indirect-branch hops),
  2. Unhooked medium kernels (`0x9400`/`0x96A0`/`0x9E10`, `0x6B40`/`0x6D20`/`0x9900`, `0x7138`/`0x6F10`, `0x7610`/`0xDF80`/`0xE780`, `0xDF00`, `0xB9C0..0xC1C0`),
  3. `spu_wrch_impl` DMA/channel overhead during `0x1036C` publication.

Replacing the entire `b0196FF40` job at its clean bytecode VM entry (`func_00005340`) eliminates **all three** at once while keeping 100% compatibility with `wwsjob`, `RSX_ASYNC_PREP=1`, and bit-exact fallback.

---

## 2. Entry/Exit ABI & WWS Integration (`0x107D8` → `0x04A30` → `0x05340`)

Verified from `wwsjob/spu_recomp.c` (`0x031B0`), `b0196FF40/spu_recomp.c`, and live Monza LS snapshots (`D:\pt5-geom104\unpackcap\*.bin`):

1. **WWS Module Header (`LS 0x4000`):**
   - `*(u32*)0x4010 = 0x0000C7D8` → `wwsjob 0x31B0` computes job entry `0x4000 + 0xC7D8 = 0x107D8` and calls it with `r3 = wws_job_ctx` (`0x1330`), `r4 = 0`, `lr = 0x3280`.
2. **CRT0 (`0x107D8..0x1089C`):**
   - Saves `r80..r82`, `r126`, `lr`; stores `r3` (`wws_job_ctx`) at `LS 0x118A0` and `0` at `LS 0x118B0`.
   - Loads 8 user-data words from `*(u32*)(wws_job_ctx + 0x20)` into `r3..r10` and calls **`func_00004A30`** (`main()`).
   - On return to `0x10884`, returns elapsed decrementer cycles in `r3` to `wwsjob 0x3280`.
3. **`main()` (`0x04A30..0x04D28`):**
   - `0x4B28`: Calls `wws_ctx->fn_30(sp + 0x20)` (configures WWS input/scratch DMA buffers).
   - `0x4B50`: Calls `wws_ctx->fn_34(0, 1, 0, 1)` → acquires **Buffer 1 (`in_buf`)**: `LS_ptr = (ret.w1 & 0xFFFF) << 2` (e.g., `0x17000`), `tag = ret.w0 & 0xFFFF`. **Crucial:** `wwsjob` has *already* DMA-GET'd the entire car-mesh input packet + bytecode program into `in_buf` before `0x4A30` runs.
   - `0x4B98`: Calls `wws_ctx->fn_34(0, 2, 0, 1)` → acquires **Buffer 2 (`w4_ctx`)**: `LS_ptr = (ret.w1 & 0xFFFF) << 2` (e.g., `0x1F000`), 64 KB (`0x10000`) workspace.
   - `0x4C14`: Zeroes `w4_ctx[0x000..0x500)` (`1280` B); sets `w4_ctx+0x90 = in_buf`, `+0x94 = tag1`, `+0x98 = tag2`, `+0xA0 = w4_ctx + 0x500` (bump ptr), `+0xB0 = w4_ctx + 0x10000` (limit). Reads `u16 cmd_len = *(u16*)(in_buf + 0x0E)`, allocates `align16(cmd_len)` from bump, copies `in_buf[0..align16(cmd_len))` into it, stores pointer at `w4_ctx + 0x1C0` (`cmd_buf`).
   - `0x4CF0`: Calls **`func_00005340(w4_ctx)`** — **THE ENTIRE W4 JOB EXECUTION**.
   - `0x4CF8`: Calls `wws_ctx->fn_48(0, 2, 0)` (releases scratch Buffer 2) and returns.

### Crucial Architectural Finding: Near-Zero Guest-RAM Reads Inside `b0196FF40`
`b0196FF40` does **not** chase guest-RAM mesh pointers on its own. All mesh vertices, indices, skin weights, bone matrices, cull matrices, and descriptors are **already packed into `in_buf` in LS** by `wwsjob` before `0x05340` is entered!
The **only** guest-RAM accesses inside `0x05340` are:
1. Optional 16 B `MFC_GET` of `poll_ea` (`job_desc + 0x18`, in `op 0x04` → `0x6A90` and `op 0x00` → `0x1025C`).
2. Atomic `GETLLAR`/`PUTLLC` on `ring_alloc_ea` (`job_desc + 0x10`, in `op 0x00` → `0x41E8`) OR 4 B `GET` of RSX `GET` label (`w4_ctx + 0x8C`, `0x4550`).
3. Output `MFC_PUT`s in `op 0x00` (`0x1036C` Writes 1, 2, 3, or Abort NOP).
4. Rare `op 0x1A` (`0x7548` → `0x7590`, **0 occurrences** in all 576 Monza captures).

At `op 0x1F` (`0x074A0`), after Phase 1 has copied/unpacked everything it needs out of `in_buf`, `b0196FF40` calls `wws_ctx->fn_48(0, 1, 0)` and `wws_ctx->fn_44()` to release `in_buf` early so `wwsjob` can double-buffer the next job's input while Phase 2 compute runs.

---

## 3. `w4_ctx` Memory Map (`+0x000 .. +0x4FF`)

| Offset | Type | Meaning |
|---|---|---|
| `+0x80..+0x8C` | `u32[4]` | Per-lane output ring: `base`, `limit`, `cursor`, `rsx_get_label_ea` (used when `aux_sem_ea != 0`) |
| `+0x90..+0x98` | `u32[3]` | `in_buf` LS ptr (`+0x90`), Buffer 1 tag (`+0x94`), Buffer 2 tag (`+0x98`) |
| `+0xA0`, `+0xB0` | `u32` | Scratch bump allocator `cur` (`+0xA0`, starts at `w4_ctx + 0x500`) and `limit` (`+0xB0 = w4_ctx + 0x10000`) |
| `+0xC0/+0xC4` | `u32` | Active output MFC DMA tag IDs |
| `+0xD0`, `+0xE0` | `u32` | Output staging buffer `ls_cur` (`+0xD0`) and `ls_start` (`+0xE0`), allocated via `0x4650` |
| `+0xF0` | `u32` | Bytecode VM program counter `vm_pc` (starts at `cmd_buf + 2`) |
| `+0x100` | `u32[4]` | Vertex count (`+0x100`) & stream metadata (`op 0x06`, `op 0x07`) |
| `+0x110` | `u32[4]` | Index buffer descriptor: `ls_ptr` (`+0x110`), `start` (`+0x114`), `end` (`+0x118`), `rsx_offset` (`+0x11C`) |
| `+0x150`, `+0x160` | `u32` | Skinning vertex/weight params (`+0x150`, set by `op 0x18`) & bone matrix table LS ptr (`+0x160`, set by `op 0x19`) |
| `+0x1A0`, `+0x1B0` | `u32` | Optional FP patch flag (`+0x1A0`) and `M_FP_ACTIVE_PROGRAM` value (`+0x1B0`) |
| `+0x1C0` | `u32` | `cmd_buf` LS ptr (copied bytecode program header + instructions) |
| `+0x1D0` | `u32` | `job_desc` LS ptr (144 B struct copied by `op 0x04`; layout in [v035-scene-producer-contract.md](file:///C:/Users/GGPC/.t3/worktrees/GT5-work/0.4.0-75b91944cdde3be8/docs/v035-scene-producer-contract.md#L1212-L1229)) |
| `+0x1E0`, `+0x1F0` | `u32` | Cull frustum/planes 112 B ptr (`+0x1E0`, `op 0x0E`) and 64 B 4×4 MVP matrix ptr (`+0x1F0`, `op 0x0F`) |
| `+0x210`, `+0x220` | `u32` | Output/morph param 16 B ptr (`+0x210`, `op 0x13`) and morph/blend descriptor ptr (`+0x220`, `op 0x12`/`0x14`) |
| `+0x240`, `+0x244` | `u32` | 16 B cull/aux params (`+0x240`, `op 0x05`) and dynamic matrix array ptr (`+0x244`, `op 0x2B`, used by `op 0x2C`) |
| `+0x2B0` | `u32[4]` | Unpacked float4 position/normal/tangent stream LS pointers (read by `op 0x21`, `op 0x25`, `op 0x2C`) |
| `+0x2D0`, `+0x2E0` | `u32` | Vertex-attribute table LS ptr (`+0x2D0`) & stream descriptor (`+0x2E0`, set by `op 0x09`) |
| `+0x300`, `+0x310` | `u32` | Active output attribute bitmasks / RSX `0x1680+4*attr` base offsets (written by `op 0x2A`, read by `0x1036C`) |
| `+0x320..+0x33C` | `u32[8]` | 8 optional auxiliary stream pointers (set by `op 0x0B`) |
| `+0x340` | `u32` | Non-zero if explicit index buffer exists; `0` triggers `0x102E4` sequential `0,1,2,...` u16 generation |
| `+0x360` | `u32` | Stream/channel count (set by `op 0x07`, read by `op 0x23`) |
| `+0x3B0` | `u32` | Scratch bump checkpoint (restored at `op 0x1F` if non-zero) |
| `+0x410`, `+0x420` | `u32` | `indexed_draw_present` (`+0x410`, set to `1` by `op 0x27`) and `abort_flag` (`+0x420`) |
| `+0x430`, `+0x440` | `u32` | Output fixup pointer count (`+0x430`) and up to 16 LS fixup ptrs (`+0x440..+0x47C`) patched with `geom_ea - io_base_ea` |
| `+0x480..+0x48F` | `u32[4]` | `poll_ea` 16 B DMA-GET landing pad (`+0x488` initialized to `1` in `op 0x04`) |

---

## 4. Complete Bytecode VM Contract (`0x05340` / `0x053D8`)

`func_00005340` initializes `vm_pc = cmd_buf + 2` and loops in `0x053D8`:
1. Loads up to 32 bytes at `vm_pc` into `r4` (`vm_pc[0..15]`) and `r5` (`vm_pc[16..31]`).
2. Extracts `op = *(u8*)(vm_pc)`.
3. Calls `handler = *(u32*)(0x10A30 + op * 4)` with `(r3 = w4_ctx, r4, r5)`.
4. Advances `vm_pc += (*(u8*)(0x10A00 + op)) * 2`.
5. Terminates immediately after executing `op == 0x00` (`0x07608` → `0x1036C` publication).

### Complete 45-Opcode Table (`0x00..0x2C`) & Monza 576-Capture Frequency

Parsed across all **576/576** real Monza captures in `D:\pt5-geom104\unpackcap\*.bin`:
- **Only 21 opcodes ever execute in Monza** (14 unique straight-line programs, 10–21 ops each, **0 branches/loops**).
- **18 opcodes have 0 occurrences** in Monza (3 control-flow `0x01..0x03`, 6 NULLs, 9 rare setup/alt-pack ops).

| Op | Len | Handler | Monza (576) | Phase / Role | Key Callees & Existing Native Coverage |
|---|---:|---|---:|---|---|
| **`0x04`** | 4 B | `0x069E0` | **576** | Setup: copy 144 B `job_desc` → `+0x1D0`; kick `poll_ea` GET (`0x6A90`) if non-zero | `0x6680`, `0x6AD0` |
| **`0x07`** | 8 B | `0x06538` | **576** | Setup: vertex count (`+0x100`), stream descriptors (`+0x360`), copy stream header | `0x8F40` |
| **`0x08`** | 6 B | `0x068F8` | **576** | Setup: vertex attribute layout / output descriptor | `0x6940`, `0x69A8` |
| **`0x09`** | 8 B | `0x08880` | **563** | **Compute: Vertex Unpack** (`ubyte4`/`snorm16`/packed → float4 into `+0x2B0`) | `0x8978` → `0x9400`, **`0x9500` (native)**, `0x96A0`, `0x9E10` |
| **`0x0A`** | 4 B | `0x06ED0` | **476** | **Setup/Decompress:** unpacks compressed auxiliary/index stream into `+0x250` | `0x6B40` → `0x6C40` → `0x6D20` → `0x9900` |
| **`0x0C`** | 8 B | `0x072A0` | **576** | **Setup/Decompress:** index buffer setup/decompression (mode 0) | `0x7138` → `0x9000` / `0x6F10` (`0xA178`/`0xA280`/**`0xA3C0` native**) |
| **`0x2B`** | 4 B | `0x06718` | **368** | Setup: copy `(N*64 + 16)` B dynamic matrices → `+0x244` | `0x6680` |
| **`0x0E`** | 4 B | `0x06798` | **545** | Setup: copy 112 B cull frustum/planes → `+0x1E0` | `0x6680` |
| **`0x0F`** | 4 B | `0x06780` | **545** | Setup: copy 64 B 4×4 MVP matrix → `+0x1F0` | `0x6680` |
| **`0x13`** | 4 B | `0x06750` | **576** | Setup: copy 16 B output/morph params → `+0x210` | `0x6680` |
| **`0x14`** | 6 B | `0x06428` | **282** | Setup: morph/blend descriptor → `+0x220` | `0x64A4`, `0x650C` |
| **`0x18`** | 20 B | `0x08C40` | **434** | Setup: skinning weight/index buffers → `+0x150` (calls `0x9400`/`0x8F40`) | `0x8D88`, `0x8DA0`, `0x9400` |
| **`0x19`** | 6 B | `0x08800` | **434** | Setup: skinning bone matrices (`N*48` B) → `+0x160` (`0x9780` or `0x8F40`) | `0x9780` / `0x8F40` |
| **`0x1F`** | 2 B | `0x074A0` | **576** | **Sync:** restore bump `+0xA0`, release WWS `in_buf` (`fn_48(0,1,0)` + `fn_44()`) | `0x74D8` → `0x7518` |
| **`0x21`** | 2 B | `0x08E80` | **434** | **Compute: Skeletal Skinning** (1/2-3/4-bone pos+norm+tan) | **`0xC740`/`0xC760`/`0xC778` (native `gt5p_native_skin.c`)**, **`0xCD30` (native)** |
| **`0x23`** | 2 B | `0x07610` | **282** | **Compute: Vertex Morph / Blend / Damage** | `0x76F8` → `0xDF80`, `0x782C` → `0xE780` (table `0x117F0`) |
| **`0x2C`** | 2 B | `0x07C98` | **368** | **Compute: Secondary Geometry / Dynamic Transform-Cull** | `0x7B10` → `0xF6C0` → **`0xF970` (native `gt5p_native_cull.c`)** |
| **`0x25`** | 2 B | `0x07B08` | **545** | **Compute: Triangle Projection & Backface/Frustum Culling** (mode 0) | `0x78A8` → **`0xAB00`/`0xAD30`/`0xAF88`/`0xB210`/`0xB4E0` (native `gt5p_native_cull.c`)** |
| **`0x27`** | 2 B | `0x062F0` | **576** | **Compute: Output Index Staging** (sets `+0x410=1`, allocs output via `0x4650`, runs `0xDF00`) | `0x4650`, `0xDF00` → `0xDF20` |
| **`0x2A`** | 2 B | `0x05AE0` | **576** | **Compute: RSX Vertex Packing** (allocs output via `0x4650`, packs attributes) | `0x5C58`/`0x5CA0` → **`0xC318`/`0xC440` (native)**, `0xB9C0..0xC1C0` |
| **`0x00`** | 2 B | `0x07608` | **576** | **Publish & Halt:** ring alloc, guest geometry PUT, barrier, RSX cmd-block PUT | **`0x1036C` (contract 100% documented)** |
| *Rare* | — | — | **0** | `0x01..0x03` (VM jump/call), `0x05`, `0x06`, `0x0B`, `0x0D`, `0x12`, `0x15` (`0x7138` mode 1), `0x1A` (extra DMA GET), `0x1B`/`0x1D`, `0x1C`, `0x1E` (DMA tag wait), `0x22` (`0x8428`), `0x26` (`0x78A8` mode 1), `0x28`/`0x29` (alt vertex pack), `0x10/11/16/17/20/24` (NULL) | Fall back cleanly to lifted `0x05340` |

### Top Monza Bytecode Pipelines (All 14 Unique Sequences)
1. `160x`: `04 → 07 → 08 → 09 → 0A → 0C → 2B → 0E → 0F → 13 → 14 → 18 → 19 → 1F → 21 → 23 → 2C → 25 → 27 → 2A → 00` (full skinned + morphed + dynamic + culled car mesh)
2. `110x`: `04 → 07 → 08 → 09 → 0A → 0C → 2B → 0E → 0F → 13 → 18 → 19 → 1F → 21 → 2C → 25 → 27 → 2A → 00` (skinned + dynamic + culled)
3. `73x`: `04 → 07 → 08 → 09 → 0C → 0E → 0F → 13 → 18 → 19 → 1F → 21 → 25 → 27 → 2A → 00` (skinned + culled)
4. `66x`: `04 → 07 → 08 → 09 → 0A → 0C → 2B → 0E → 0F → 13 → 14 → 1F → 23 → 2C → 25 → 27 → 2A → 00` (rigid + morphed + dynamic + culled)
5. `26x`: `04 → 07 → 08 → 09 → 0C → 13 → 1F → 27 → 2A → 00` (minimal unskinned, unculled mesh)
*(Remaining 9 variants are subsets toggling optional `09`, `0A`, `2B/2C`, `0E/0F/25`, `14/23`, `18/19/21`.)*

---

## 5. Staged Native Whole-Job Replacement Architecture

### Hook Boundary: `func_00005340` (`GT5P_NATIVE_W4_VM=1`, default OFF until proven)
At `func_00005340(spu_context* ctx)` entry:
1. **20 ns Pre-Scan:** Walk `cmd_buf + 2` up to `op == 0x00` (max 32 ops). Verify every opcode is in the supported native bitmask (the 21 Monza opcodes; `0` branches/jumps).
2. **Zero-Side-Effect Fallback:** If any opcode is unsupported (or `cmd_buf` is malformed), return `0` immediately before mutating any LS/host state and run unmodified lifted `0x05340`.
3. **Native Execution (`src/gt5p_native_w4_vm.c`):**
   - **Phase 1 (Setup, ops `0x04..0x19`):** Read directly from `ctx->ls + in_buf` into a flat host `W4JobState` struct on the C stack (no LS bump-alloc copies, no `shufb` byte rotations). Unpack input vertices (`0x09`), weights (`0x18`), bone matrices (`0x19`), and indices (`0x0A`/`0x0C`) directly into aligned host AVX2 arrays (`float4` AoS/SoA).
   - **Sync (`0x1F`):** Invoke the tiny WWS release callback (`wws_ctx->fn_48(0, 1, 0)` + `*(u32*)0x118B0 = 1` + `wws_ctx->fn_44()`) so double-buffering stays 100% identical to lifted execution.
   - **Phase 2 (Compute, ops `0x21..0x2A`):** Run fused native AVX2 C++ kernels directly on the host stack arrays:
     - `0x21` Skinning (unified from `src/gt5p_native_skin.c` + `src/gt5p_native_w4_pack.c` `CD30`)
     - `0x23` Morph/blend (`0x7610` / `0xDF80` / `0xE780`)
     - `0x2C` Secondary dynamic transform-cull (unified from `src/gt5p_native_cull.c` `F970`)
     - `0x25` Triangle projection & culling (unified from `src/gt5p_native_cull.c` `AB00..B4E0`)
     - `0x27` Index staging (`0xDF00`) + `0x2A` RSX vertex packing (unified from `src/gt5p_native_w4_pack.c` `C318` + `C440` + `B9C0..C1C0`) directly into a contiguous host output buffer.
   - **Phase 3 (Publish, op `0x00` / `0x1036C`):**
     - Check `poll_ea` (`job_desc + 0x18`) directly via `vm_base` (if non-zero).
     - Allocate `geom_sz` bytes from `ring_alloc_ea` via host atomic CAS (or per-lane ring if `aux_sem_ea != 0`), matching `0x41E8`/`0x4330` bit-for-bit.
     - Single host `memcpy` of staged geometry into `vm_base + geom_ea` (eliminating all `0x4128`/`0x4170` `spu_wrch` loops).
     - `_mm_sfence()` / atomic release, then write the exact `cmd_slot_size` big-endian RSX command block to `vm_base + cmd_slot_ea` (waking the RSX walker).
     - Return directly to `0x04CF8` (`wws_ctx->fn_48(0, 2, 0)`).

### Execution Milestones & Verification Plan

| Milestone | Scope | Verification Gate (Offline First) |
|---|---|---|
| **M1: Whole-Job Capture & Oracle** | Add a tiny bounded capture hook at `0x05340` entry + `0x1036C` output (opt-in `GT5P_W4_VMCAP`), capture ~128 real Monza jobs covering all 14 pipelines. Build `scripts/test/native_w4_vm.py` running lifted `0x05340` vs native `gt5p_native_w4_vm` on every captured job. | **0 byte diffs** across 100% of captured output geometry buffers + RSX command blocks. |
| **M2: Native Phase 1 + Phase 2 (`src/gt5p_native_w4_vm.c`)** | Implement all 20 setup+compute opcodes natively in AVX2 (reusing `gt5p_native_w4_unpack.c`, `gt5p_native_skin.c`, `gt5p_native_cull.c`, `gt5p_native_w4_pack.c`, adding `0x0A`/`0x0C`/`0x23`/`0x27` + remaining `0x09`/`0x2A` formats). Keep `0x00` calling lifted `0x1036C` initially to isolate compute parity. | **Bit-exact** on all 128 captured jobs; offline cycle benchmark target **>=3.5x–5x** faster than lifted `0x05340`. |
| **M3: Native `0x1036C` Publish + Live Monza + `RSX_ASYNC_PREP=1`** | Move `0x1036C` ring-alloc + guest `memcpy` + RSX command block write into native C++. Live Monza 01.04 test via `scratch/serial-test.py` with `GT5P_NATIVE_W4_VM=1`, then combined with `RSX_ASYNC_PREP=1 RSX_ASYNC_PREP_CPUS=400 RSX_ASYNC_PREP_PRIO=above`. | `0` `CMD_CHECK`, `0` `PSO FAIL`, W4 CPU `64.6 → ~10–15 ms/f`, **75–100+ FPS** on Monza. |
| **M4: Optional Direct D3D12 Handoff** | If M3 still leaves walker/prep CPU as the bottleneck above 90 FPS, evaluate passing native host vertex/index spans directly to `RSX_ASYNC_PREP` (skipping BE pack + LE unpack round-trip) once ownership is proven. | Separate decision gate after M3 live measurements. |

### Clean Parallel Work-Split (Optional `gpt-6.3-astra` Delegation)
Once M1 captures are on disk, M2 splits cleanly into 3 independent, offline-testable modules:
1. **Module A (VM Shell + Setup + `0x09` Unpack + `0x0A`/`0x0C` Decompress):** `0x04, 0x07, 0x08, 0x09 (9400/9500/96A0/9E10), 0x0A (6B40/9900), 0x0C (7138/6F10/A3C0), 0x0E, 0x0F, 0x13, 0x14, 0x18, 0x19, 0x2B, 0x1F`.
2. **Module B (Transform/Morph/Cull):** `0x21` (skinning), `0x23` (morph/blend `7610/DF80/E780`), `0x2C` (`7B10/F6C0/F970`), `0x25` (`78A8/AB00..B4E0`).
3. **Module C (Index Stage + Vertex Pack + `0x1036C` Publish):** `0x27` (`62F0/DF00`), `0x2A` (`5AE0/C318/C440/B9C0..C1C0`), `0x00` (`1036C` native ring alloc + guest write + RSX cmd block).
