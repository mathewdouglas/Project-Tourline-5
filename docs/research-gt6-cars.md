# Feasibility Assessment: Porting Gran Turismo 6 Cars into Gran Turismo 5

*Branch: `research/gt6-cars` | Date: 2027-01-02*

All format facts below were verified directly against the user's local read-only
dumps (no game assets, keys, or binaries are committed):

- **GT6 dump:** `NPEA00502` (PSN Digital Europe, `APP_VER 01.05`, volume ID
  `GT6-PISCINAS-323419048`, 15.85 GiB `PDIPFS`, 34,014 virtual files, **1,243 cars**).
- **GT5 02.11:** `BCUS98114` (`APP_VER 02.11`, volume ID
  `GT5-US-PATAGONIAN-22798263`, 13.67 GiB, 48,364 virtual files, **1,149 cars**),
  plus GT5 Master Mod 2.0.0 (`+300` added / `395` changed virtual files, adding
  3 complete cars via `PS3_FS_OVERLAY`).
- **GT5 01.04:** `BCUS98114` (`APP_VER 01.04`, 41,542 virtual files, **1,088 cars**).

Between GT6 01.05 and GT5 02.11: **1,069 car codes are shared**, **174 are
GT6-only** (138 Premium with `meter`, 36 Standard without `meter`), and 80 are
GT5-only.

---

## Executive Summary

**Verdict: Feasible via an offline local converter (reading the user's own GT6
dump and emitting a standard GT5 `PS3_FS_OVERLAY` mod tree) — NOT via direct
file copy.**

- **What works as-is (zero or trivial conversion):**
  - **PDIPFS volume/crypto pipeline:** Identical 4-register LFSR cipher
    (17/19/23/29-bit), identical `[tQb` VolHeader word-chained CRC32 unscrambler,
    identical `[tQn` 4-tree TOC, identical base-36 `PDIPFS` path encoding
    (`K/`, `5*/`, `9/`), identical `0xFFF7EEC5` raw-deflate framing. Keys are
    read locally from the user's own decrypted executable at conversion time
    (never shipped).
  - **Audio (`carsound/`):** 49/50 sampled shared `engine/*.esgx` files are
    byte-identical; new GT6-only `engine/*.esgx`, `normal0..3/*.esgx`,
    `turbo0..3/*.esgx`, `start/*.sgd`, and `se/*.sgd` use the exact same `ESGX`
    and `SGXD`/`WAVE` headers as GT5. Only 4 files in GT6 01.05 use the new
    `carsound/aes/*` (`SDEF`) synth format and need an `ESGX` fallback.
  - **Cockpit gauge packs (`car/meter`):** `STRB` format is byte-for-byte
    identical (`00010097` is 259,588 bytes, identical header in GT5 and GT6).
  - **Thumbnails (`car/thumbnail_L`, `car/thumbnail_S`):** Identical standalone
    `TXS3` containers (e.g., `thumbnail_L` is 83,203 bytes in both games).
  - **Texture descriptors (`TXS3` inside `MDL3`):** Identical 32-byte
    `CellGcmTexture` descriptors (DXT1/DXT3/DXT5/swizzled formats). The only
    difference is storage location: GT5 stores pixels inline (`TXS3` flag `0`),
    while GT6 streams pixels from `body_s` (`TXS3` flag `1`, descriptor offset
    `0`).
- **What requires an offline converter:**
  1. **3D Models (`MDL3` v14 + `PMSH` + `body_s` -> `MDL3` v8):** **Biggest
     engineering item.** 100% of GT6 car models (`hq/body`, `race/body`,
     `interior`, `hq/wheel`, `race/wheel`) are `MDL3 v14` with `PMSH`
     (PackedMesh) and raw-deflate streamed `body_s`; 100% of GT5 car models are
     `MDL3 v8` with inline vertex/index buffers and no `PMSH` parser in
     `EMAIN.ELF`.
     - **Adaptive Tessellation split (measured across all 174 GT6-only cars):**
       - **81 of 174** GT6-only `race/body` models (74 `hq/body`) have
         `PMSH table1 count == 0`: pure packed triangle/strip meshes, **no
         subdivision patches**.
       - **93 of 174** GT6-only `race/body` models (100 `hq/body`) have
         `PMSH table1 count > 0`: verified to contain explicit bicubic B-spline /
         Catmull-Clark subdivision stencil weights (`4/9 = 0x3ee38e39`,
         `1/9 = 0x3de38e39`, `1/36 = 0x3ce38e39`). These can be evaluated/baked
         offline into static GT5 triangle meshes (no runtime SPU tessellator
         required).
  2. **Shaders (`SHDS`) & Materials (`MDL3MaterialSet`):**
     - `MDL3MaterialSet` (+0xE4, 52-byte material records), `models[]` (+0x30,
       48-byte records), and `SHDS` (+0xFC, 40-byte VP records, 32-byte FP
       records) have the same container layout, and GT6 `SHDS` contains standard
       RSX VP/FP microcode.
     - **However**, GT6 car shaders reference **6 new samplers**
       (`additionalLightMap0`, `anisoTangentMapSampler`,
       `colorShiftMaskMapSampler`, `realTimeShadowMapColor`,
       `scatterColorShiftMapSampler`, `sphereEmissionColorMapSampler`), **6 new
       VP uniforms** (`ambientCube`, `casterBias`, `clipToShadowMatrix`,
       `frameBufferSize`, `matrixPalette`, `shadowPosMatrix`), and **25 new FP
       parameters** (`additionalLightParam`, `genericParameterArray[0..25]`,
       etc.) that GT5's renderer does not bind.
     - **Recommended path:** Remap GT6 car materials onto **GT5's native car
       `SHDS` shader library** (extracted from the user's own GT5 base cars:
       body paint/clearcoat, glass, chrome, carbon, lamps, interior, rubber,
       calipers, decals). This avoids runtime shader-binder hooks and preserves
       100% compatibility with GT5's lighting, shadows, wet tracks,
       `RSX_RT` ray tracing, and precompiled shader cache.
  3. **Car Metadata (`CAR5` v1 -> v0):** Same magic `CAR5` and shared core
     offsets; GT6 increments version `+0x0C` from `0` to `1` and inserts two
     extra tables at `+0x38..+0x44`. Stripping those two tables and re-basing
     offsets produces a valid GT5 `CAR5` v0 file.
  4. **Database (`SpecDB` SQLite -> GT5 `.dbt`/`.idi`/`.sdb`):** GT6 stores
     `SpecDB` in encrypted SQLite (`specdb/GT6/DB0105.dat`, `DB0106.dat`) plus
     unencrypted `NDB0` (`specdb/GT6/US/CarName.dat`), using the same core
     domain tables (`GENERIC_CAR`, `ENGINE`, `CHASSIS`, `DRIVETRAIN`, `GEAR`,
     `SUSPENSION`, `PAINT_COLOR_INFO`, etc.). GT5 uses 63 fixed-row-width
     `GTDB` `.dbt` + `GTID` `.idi` tables plus `.sdb` string banks under
     `specdb/GT5_JP3010/`. Master Mod 2.0.0 confirms the exact set of ~28 tables
     that gain rows when adding a car to GT5.
  5. **MDL3 Setup/VM Bytecode:** Core VM bytecode (`+0x64`) starts identically
     between GT5 and GT6, while model render-command streams (`models[i].cmd_off`)
     differ in layout and use expanded opcodes (`0x4A` / `0x4B` and new command
     headers). A converter must emit GT5 v8 model render commands (and map
     submesh/LOD/paint/light triggers accordingly).

---

## Detailed Comparison: GT6 01.05 vs GT5 02.11 / 01.04

### 1. Volume, Overlay, and File Layout

| Aspect | GT5 01.04 | GT5 02.11 | GT6 01.05 (`NPEA00502`) |
| --- | --- | --- | --- |
| Volume format | `GT.VOL` + `PDIPFS` (`[tQb`/`[tQn`) | `GT.VOL` + `PDIPFS` (`[tQb`/`[tQn`) | `PDIPFS` (`[tQb`/`[tQn`) |
| Keystream cipher | 4-LFSR (17/19/23/29-bit) | Identical | Identical |
| VolHeader (`K/4D`) | 160 B (`seed=1` + chained `~crc32`) | Identical | Identical |
| Compression framing | LE `0xFFF7EEC5`, `-size`, raw deflate | Identical | Identical (`body_s` uses chunked raw deflate) |
| Car model paths | `car/{hq,race,interior,info,meter}/<code>` + `wheel/{hq,race}/<code>` | Identical | `car/<c1>/<c2>/{hq,race}/{body,body_s,wheel}`, `info`, `interior`, `meter` |
| Total cars (`car/hq`) | 1,088 | 1,149 | 1,243 (174 GT6-only vs 02.11) |
| Overlay support in PT5 | `PS3_FS_OVERLAY` supported | `PS3_FS_OVERLAY` + Mod Manager + Master Mod proven | Source only (read-only) |

GT5's `PS3_FS_OVERLAY` (`cellFs.c`) intercepts read-only opens/stats under
`/dev_hdd0/game/BCUS98114/USRDIR/PDIPFS/...` without modifying the base install.
Master Mod 2.0.0 proves that replacing `PDIPFS/K/4D`, the TOC node, modified
`specdb/GT5_JP3010/*` nodes, and new `car/*`, `wheel/*`, and `carsound/*` nodes
in an overlay folder adds complete playable cars (3 restored cars in Master Mod:
`+3` rows in `GENERIC_CAR`, `ENGINE`, `MODEL_INFO`, `DEFAULT_PARTS`,
`CAR_CUSTOM_INFO`, `WHEEL`, `GEAR`, `MUFFLER`, etc.).

### 2. 3D Models (`MDL3`), `PMSH`, `body_s`, and Adaptive Tessellation

Measured across 20 GT5 v2.11 cars and 274 GT6 01.05 cars (all 174 GT6-only +
100 shared):

| Component | GT5 (`v8`) | GT6 (`v14`) | Impact |
| --- | --- | --- | --- |
| `MDL3` version (`+0x0C`) | `8` (wheels: `6`) | `14` (bodies, interiors, wheels) | Converter must emit `MDL3 v8` (and `v6` or `v8` for wheels) |
| Geometry storage | Inline RSX vertex/index buffers referenced by `shapes[i]` (`+0x38`, 48 B/entry) | `shapes[i]` has `fvf_idx = 0xFFFF`, zeroed inline vtx/idx; geometry lives in `PMSH` (`+0xD0`) + streamed `body_s` | Converter unpacks `body_s` + `PMSH` into inline GT5 `FVF` + vertex/index buffers |
| `body_s` format | N/A | Sequential raw-deflate chunks; inflated header has `w1` (mesh/tex split), `w2` (total inflated size), `w3 = w2 - w1`, mesh chunk table at `+0x20` (32 B/entry with OBB + buffer offsets), texture offset table at `w7`, and raw DXT pixels at `w1..w2` | Straightforward to unpack in Python/C++ |
| `PMSH` versions | Absent (0 `PMSH` refs in GT5 `EMAIN.ELF`) | `0x20000` and `0x20001` (`100%` of sampled GT6 cars) | GT5 cannot load `PMSH` natively |
| `PMSH table1` (Adaptive Tessellation) | Absent | `0` entries on 99% of shared cars and **81/174** GT6-only `race/body` (74/174 `hq/body`); `>0` entries on **93/174** GT6-only `race/body` (100/174 `hq/body`). Verified `table1` stores bicubic B-spline / Catmull-Clark weights (`4/9`, `1/9`, `1/36`) | Phase 1 converter handles the **81 non-tessellated GT6-only cars** with direct triangle unpacking; Phase 2 adds offline subdivision baking for the remaining **93 tessellated cars** |
| `models[]` (`+0x30`) | 48-byte records | 48-byte records (identical stride/layout) | Direct structural mapping |
| `MDL3MaterialSet` (`+0xE4`) | 52-byte material records | 52-byte material records (identical stride/layout) | Direct structural mapping after shader remapping |
| Setup / VM commands | `models[i].cmd_off` + VM at `+0x64` | `+0x64` VM starts identically; `models[i].cmd_off` uses expanded command opcodes (incl. `0x4A`/`0x4B`) | Converter must translate or synthesize GT5 v8 model draw/LOD/paint/light command streams |
| `CAR5` (`info`) | Version `0` (`+0x0C = 0`) | Version `1` (`+0x0C = 1`, adds 2 tables at `+0x38..+0x44`) | Strip 2 extra tables, re-base offsets, set version `0` |

### 3. Textures (`TXS3`)

- **Embedded `TXS3` inside `MDL3` (`+0x48`):**
  - Header layout and 32-byte `CellGcmTexture` entries (`offset`, `size`,
    `format/mip/dim`, `w/h`) are **identical** between GT5 and GT6.
  - GT5 uses flag `+0x12 = 0` with inline pixel offsets inside `MDL3`; GT6 uses
    flag `+0x12 = 1` with `offset = 0` and streams pixel payloads from `body_s`
    (indexed by the texture offset table at `body_s_raw[w7]` starting at
    `body_s_raw[w1]`, with high-res mip tail appended after the deflated chunks).
  - Conversion: copy each texture's bytes from `body_s` into the output GT5
    `MDL3` data tail, write the resulting inline offsets into the `TXS3` image
    table, and set flag `+0x12 = 0`.
- **Standalone `TXS3` (`car/thumbnail_L`, `car/thumbnail_S`, `piece/gt6/car_img`):**
  - Byte-compatible standalone `TXS3` files (same 83,203-byte size for
    `thumbnail_L`). Usable directly for GT5 `car/thumbnail_L` / `thumbnail_M`.

### 4. Shaders (`SHDS`)

- Both games embed `SHDS` at `MDL3 + 0xFC` with identical 40-byte VP records
  (`uc_start = 0x30`, standard RSX VP microcode) and 32-byte FP records.
- Measured across 10 GT5 Premium vs 10 GT6-only Premium cars:
  - **Shared:** 31 sampler names, 18 VP uniforms, 13 FP parameters match.
  - **GT6-only additions (not bound by GT5's engine):**
    - 6 samplers: `additionalLightMap0`, `anisoTangentMapSampler`,
      `colorShiftMaskMapSampler`, `realTimeShadowMapColor`,
      `scatterColorShiftMapSampler`, `sphereEmissionColorMapSampler`.
    - 6 VP uniforms: `ambientCube`, `casterBias`, `clipToShadowMatrix`,
      `frameBufferSize`, `matrixPalette`, `shadowPosMatrix`.
    - 25 FP params: `additionalLightParam`, `emissionScale_0`,
      `frameBufferSize`, `genericParameterArray[0..25]`,
      `realTimeShadowMapColor`.
- **Implication:** Passing GT6 `SHDS` shaders straight to GT5 will fail or
  render black/broken lighting because GT5 will not populate those uniforms or
  samplers (untested live — hypothesis based on GT5's shader table diff;
  `matrixPalette` also indicates GPU skinning on some GT6 parts). Mapping GT6
  materials onto GT5's existing car `SHDS` templates (using material/sampler
  role matching: diffuse, normal, specular, reflectivity, emission, dirt, paint
  color-shift) is cleaner, requires zero GT5 engine hooks, and works with
  Tourline 5's `RSX_RT` and disc shader cache.

### 5. Database (`SpecDB`)

- **GT5 (`specdb/GT5_JP3010/`):** 141 files (63 `.dbt` `GTDB` tables + 63 `.idi`
  `GTID` index tables + 10 `.sdb` string banks + 2 `.tbd`/`.tbi` pairs). Both
  01.04 and 02.11 use `specdb/GT5_JP3010/` with identical row sizes (e.g.,
  `GENERIC_CAR` = 47 B/row, `ENGINE` = 116 B/row, `CHASSIS` = 68 B/row,
  `DRIVETRAIN` = 21 B/row, `MODEL_INFO` = 59 B/row, `DEFAULT_PARTS` = 322 B/row).
- **GT6 (`specdb/GT6/`):** Encrypted SQLite (`DB0105.dat` 15.7 MB, `DB0106.dat`
  16.4 MB; both share the same page-0 keystream, distinct from `menudb.dat`)
  plus unencrypted `NDB0` (`US/CarName.dat`, `JP/CarName.dat`). `scripts/gt6/main.adc`
  confirms GT6 preserves the same core table taxonomy (`GENERIC_CAR`, `ENGINE`,
  `CHASSIS`, `DRIVETRAIN`, `GEAR`, `SUSPENSION`, `PAINT_COLOR_INFO`, etc.).
- **Open item for PoC implementation:** Extract GT6's SQLite VFS cipher from
  `pdiFileStream` (`sqlite_methods.cxx`, RTTI at `0x110A9C4` in GT6 01.05
  `EMAIN.elf`) so the offline converter reads GT6's `DB0106.dat` directly
  without external tools. (Alternatively, for a single-car model-only PoC, a
  donor GT5 SpecDB car slot can be used first to validate geometry/textures
  independently of SpecDB conversion.)

### 6. Audio (`carsound/`)

- **Direct compatibility:** `carsound/engine/*.esgx`, `normal0..3/*.esgx`,
  `turbo0..3/*.esgx`, `start/*.sgd`, and `se/*.sgd` match GT5's `ESGX` and
  `SGXD`/`WAVE` headers identically (49/50 shared `engine/*.esgx` are
  byte-identical).
- **Fallback needed for 4 cars only:** GT6 01.05 has only 4 `carsound/aes/*`
  (`SDEF` magic, ~2 KB) Advanced Exhaust Sound definitions (`57921`, `57923`,
  `57980`, `57998`), which GT5 does not support; those fall back to their base
  `ESGX` sound ID or a matching donor engine sound.

---

## Target Recommendation: GT5 `02.11` vs `01.04`

**Recommended target: `BCUS98114-v211` (`gt5_211.exe`),** with `01.04` optional
later:

1. **Mod infrastructure already proven:** Project Tourline 5's launcher Mod
   Manager (`launcher/mods.h`, `PS3_FS_OVERLAY`) and GT5 Master Mod 2.0.0
   already validate adding new `car/*`, `wheel/*`, `carsound/*`, and
   `specdb/GT5_JP3010/*` entries on `02.11` without touching base game data.
2. **Fewer cars to port:** `02.11` already includes 61 post-`01.04` update/DLC
   cars (1,149 vs 1,088), leaving 174 GT6-only cars instead of ~235.
3. **Compatibility with Master Mod:** Because Master Mod targets `02.11` (and
   unlocks Arcade/Dealership car lists and debug cameras useful for inspecting
   converted cars), building the converter for `02.11` allows testing alongside
   Master Mod's tooling and debug camera.
4. **Zero format divergence:** `01.04` and `02.11` share `MDL3 v8`, `CAR5 v0`,
   `TXS3`, `ESGX`, and `specdb/GT5_JP3010/` row sizes — so once the converter
   works on `02.11`, emitting an overlay for `01.04` only requires reading
   `01.04`'s base TOC and `SpecDB` as the merge base.

---

## Concrete Step-by-Step Plan: First Single-Car Proof of Concept

**Goal:** Get **one GT6-only Premium non-tessellated car** (`m1 == 0` in both
`hq/body` and `race/body`, e.g., `00010112` or `00010113` from the user's local
`NPEA00502` dump) rendering, driving, and sounding right in GT5 `02.11` via an
isolated `PS3_FS_OVERLAY` folder, with zero game assets committed to git.

### Stage 1 — Local Asset Extraction & `PMSH` Unpacker (Offline Python, no game run)
1. **Clean reader library (`scripts/gt6_port/` or scratch tool):** Read GT6
   `NPEA00502` PDIPFS using keys read dynamically from the user's local
   decrypted GT6 executable (never hardcoded or committed).
2. **Decode `PMSH` + `body_s` (`m1 == 0` path first):**
   - Reverse-engineer the exact 48-byte `PMSH table0` mesh descriptor, `table2`
     stream bindings, `table3` FVF/quantization descriptors, and `body_s` mesh
     chunk vertex/index packing from `00010097` (shared car — we have the exact
     ground-truth GT5 `MDL3 v8` geometry for the same car to validate vertex
     positions, normals, UVs, and winding!).
   - Export the unpacked GT6 car to `.obj`/`.glb` locally in `scratch/` and
     verify bounding box, triangle count, normals, and UVs against GT5's
     `00010097` before touching GT5 `MDL3` serialization.
3. **Unpack `TXS3` pixels from `body_s`:** Reconstruct inline `TXS3` textures
   (including mip-0 tail bytes after the deflated chunk stream) and verify
   headers match GT5 `TXS3` (`flags=0`, valid RSX `CellGcmTexture` offsets).

### Stage 2 — `MDL3 v14 -> v8` + `CAR5 v1 -> v0` Converter (Donor-Slot Validation)
1. **Start with a donor GT5 car slot** (e.g., replace one existing Arcade car's
   `car/race/<code>`, `car/hq/<code>`, `car/interior/<code>`, `car/info/<code>`,
   `wheel/race/<code>`, `wheel/hq/<code>` via `PS3_FS_OVERLAY` + overlay TOC):
   this isolates 3D/material/texture validation from `SpecDB` conversion!
2. **Emit GT5 `MDL3 v8`:**
   - Serialize unpacked `PMSH` vertices/indices into inline GT5 `FVF` + `shapes[]`
     buffers.
   - Embed unpacked `TXS3` (`flags=0`) inline.
   - Map GT6 materials onto a clean **GT5 native `SHDS` car shader bank**
     (sourced from a local GT5 Premium car's `SHDS` at conversion time: body
     paint, glass, chrome, plastic/carbon, lights, decals) matching sampler
     roles (`diffuseMapSampler`, `normalMapSampler`, `specularMapSampler`,
     `emissionMapSampler`, etc.).
   - Emit valid GT5 `v8` `models[]` render-command streams (starting with static
     body + LOD0 + wheels, then adding headlights/brake lights/steering/cockpit
     VM bindings).
3. **Convert `CAR5 v1 -> v0`** for `car/info/<code>` (strip GT6's 2 extra tables,
   re-base offsets, set version `0`).
4. **Live test in `gt5_211.exe`** (via `D:/pt5-perf/shared/turn.sh` once the
   v0.9.2 release lock is free) using an isolated scratch root + `PS3_FS_OVERLAY`:
   verify car list preview, race load, cockpit view, wheels, lighting, and no
   SPU W4/W6 faults (also check `GT5P_NATIVE_W4_VM=0` vs `1` and `GT5P_CAR_KEEP=0`
   vs `1` to confirm native SPU hooks accept the emitted `MDL3 v8`).

### Stage 3 — Standalone New Car Entry (`SpecDB` + Audio + Thumbnails)
1. **Decrypt GT6 `DB0106.dat` locally** (reverse `pdiFileStream` in GT6
   `EMAIN.elf`) and map GT6 SQLite rows (`GENERIC_CAR`, `ENGINE`, `CHASSIS`,
   `DRIVETRAIN`, `GEAR`, `SUSPENSION`, `BRAKE`, `MODEL_INFO`, `VARIATION`,
   `DEFAULT_PARTS`, `CAR_CUSTOM_INFO`, `WHEEL`, `CAR_NAME_*`) into GT5
   `specdb/GT5_JP3010/*.dbt` + `*.idi` + `*.sdb` (using Master Mod 2.0.0's exact
   28-table diff as a structural checklist).
2. **Copy `carsound/*` (`ESGX`/`SGXD`), `car/meter` (`STRB`), and
   `car/thumbnail_L`/`S` (`TXS3`)** directly from GT6 into the overlay PDIPFS
   and rebuild the overlay TOC + `K/4D`.
3. **Add the car to Arcade / Dealership** and verify a full race lap + pit/replay
   in `gt5_211.exe`.

### Stage 4 — Adaptive Tessellation (`PMSH table1`) & Batch Support
1. Implement offline Catmull-Clark / bicubic B-spline patch evaluation for
   `PMSH table1` so the remaining **93 tessellated GT6-only cars** (including
   flagship GT6 cars like `00010111` Mazda RX500, Vision GT cars, etc.) convert
   at chosen subdivision density (e.g., level 1 for `race/body`, level 2 for
   `hq/body`).
2. Add optional launcher/CLI integration (`GT5P_GT6_IMPORT` / overlay generator)
   that reads the user's local GT6 dump once and generates a standard Tourline 5
   mod folder under `targets/BCUS98114-v211/mods/`.

---

## Packaging & Architecture Decision: Separate Project vs Launcher

**Recommendation: Build the converter as a separate standalone project**, outputting
a standard GT5 `02.11` `PDIPFS/` mod ZIP that Tourline 5's existing launcher Mod
Manager (`launcher/mods.h`, **F1 > Game > Mods**) installs without modifying
`tourline5.exe` or the game engine.

- **Zero engine/launcher changes required to load cars:** `PS3_FS_OVERLAY` and the
  Mod Manager already support non-destructive `PDIPFS/` overlays, automatic save
  backups, and in-game toggling (proven by GT5 Master Mod 2.0.0).
- **Clean dependency & release boundary:** `tourline5.exe` is a lean,
  zero-dependency Win32 C++ launcher whose release ZIP is AV-scanned and
  self-updated (`player-files.txt`). A GT6 car converter needs SQLite decryption,
  `PMSH`/`body_s` unpacking, mesh/FVF/shader remapping, Catmull-Clark subdivision
  baking, `SpecDB` `.dbt`/`.idi`/`.sdb` rebuilding, and `PDIPFS` TOC generation —
  better built in Python/Rust/standalone C++ outside Tourline 5's release gate.
- **Independent GT6 version/region matrix:** GT6 has multiple regions
  (`NPEA00502`, `BCUS98296`, `BCES01893`, `BCJS37016`), disc vs PSN layouts, and
  updates `01.00`–`01.22`; keeping the converter independent avoids coupling PT5
  releases to GT6 patch/region differences.
- **Master Mod composability & cross-platform output:** A standalone tool can
  merge onto either stock GT5 `02.11` or `02.11` + Master Mod, and its output
  `PDIPFS/` overlay also works on RPCS3 and real PS3 hardware.

---

## Reference Addresses & Format Checkpoints (Verified on Local Dumps)

No keys or game assets are stored here; addresses are recorded so a future
standalone converter can read parameters dynamically from the user's own
executables:

- **GT5 `BCUS98114` `02.11` (`EMAIN.ELF`):**
  - `volume_key` (string VA, 4-poly array VA): `0x013DEF28`, `0x0176D240` (same
    as `config/targets.json`).
  - VolHeader decryptor / `[tQb` check: `0x00A745FC` -> `0x00A7BC48` (4-LFSR XOR)
    and `0x00A74610` -> `0x00A7C44C` -> `0x00A7C37C` -> `0x00A7C33C` (word-chained
    `~crc32_04c11db7` via `0x00A9B188`).
  - `PDIPFS` base-36 path encoder: `0x00A7BD90` (alphabet at `0x013BAF70`,
    scrambler `0x00A7B774` with polynomials `0x499`/10b for `K/`, `0x8891`/15b
    for `5*/`, `0x111889`/20b for `9/`).
- **GT5 `BCUS98114` `01.04` (`EMAIN.ELF`):**
  - `volume_key`: `0x015973C8`, `0x01921240` (`config/targets.json`).
- **GT6 `NPEA00502` `01.05` (`EMAIN.SELF` decrypted locally):**
  - `volume_key` struct at `0x014C0F9C`: string VA `0x01019060` (18 bytes),
    4-poly array VA `0x0159859C`.
  - VolHeader decryptor / `[tQb` check: `0x00A2BAF0` -> `0x00A33F84`,
    `0x00A2BB04` -> `0x00A3485C` -> `0x00A3478C`.
  - SQLite VFS stream RTTI (`pdiFileStream`, `sqlite_methods.cxx`): `0x0110A9C4`
    (starting point for Stage 3 `DB0106.dat` decryption).

