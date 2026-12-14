# DXC guest shader compiler

GT5 can compile its translated vertex and fragment shaders with Microsoft's
DirectX Shader Compiler (DXC), targeting shader model 6.0. **DXC is the default
since 0.1.0** (maintainer decision, 2026-11-11). The synthetic output
differences below are still open; FXC is one setting away.
GT5's address tables, SPU code and rendering fixes are unchanged.

From the repository root:

```powershell
.venv\Scripts\python scripts/get_dxc.py
scripts\build.cmd -DGT5P_TARGET=BCUS98114-v104
```

The fetcher verifies the official **v1.8.2502** archive and each extracted file
by SHA-256. CMake copies `dxcompiler.dll` and `dxil.dll` beside `build/gt5.exe`
and their notices to `build/licenses/dxc`. Binaries stay gitignored. Downloads
are explicit; a build does not download dependencies. `--zip FILE` supports a
previously downloaded pinned archive.

To use FXC, select **F1 > Shaders > Shader compiler > FXC**, then restart.
The equivalent setting is:

```toml
[video]
shader_compiler = "fxc"
```

`RSX_SHADER_COMPILER=fxc` (or `dxc`) overrides the file; with neither set,
DXC is used, also for test runs with `GT5P_NO_SETTINGS=1`. An existing
settings file that already says `"fxc"` keeps FXC. Unknown environment
selections use FXC. Missing
compiler/validator DLLs or a device without shader model 6.0 also select FXC
before any guest shaders compile. Startup logs and F8 diagnostics identify the
actual compiler. A failure to compile an individual DXC shader is reported;
it cannot silently introduce an FXC stage into a DXIL pipeline.

FXC retains the existing `shadercache/` files. DXC uses the child directory
`shadercache/dxc-1.8.2502-sm60-v1/` for bytecode, bundles, shader packs,
pipeline blobs, recipes, indexes and learned profiles. An explicit
`RSX_SHADER_CACHE=PATH` selects the parent, and `RSX_SHADER_CACHE=0` disables
both disk caches. The environment value itself is never rewritten. Old caches
are retained; a first DXC visit must learn/compile its own shaders and pipelines.

The guest stages use HLSL 2018 with IEEE strictness (`-Gis`), preserving the
output NaN guards. Literal texture/sampler arrays are rewritten to separate
register declarations, matching the renderer's sparse root signatures. The
port's own paired helper shaders continue using FXC.

Offline preparation selects its compiler explicitly:

```powershell
.venv\Scripts\python scripts/precompile_shaders.py --compiler dxc --scope executable
```

Existing `--assets`, `--compile-only`, `--limit` and cache options still apply.
The tool checks the installed compiler pair, uses the matching namespace, and
reports a device fallback instead of claiming a DXC preparation succeeded.

## Validation and remaining differences

The production compiler regression is
`.venv\Scripts\python scripts/test/shader_compiler.py`. It extracts the actual
backend implementation and checks concurrent initialization/compilation,
signed DXIL, repeatable output, sparse resource bindings on WARP, compilation
errors, explicit FXC, invalid selection and missing DLL fallbacks. Settings,
bundle and asynchronous pipeline regressions also cover the integration.

Live cold and warm GT5 High Speed Ring runs render the road, cars, crowd, HUD
and rear-view image. Startup warmup prepared 859 recorded DXC recipes with
zero rejections. These are short rendering checks, not full-race acceptance or
performance comparisons; the intermittent freeze from GT5 Phase 32 remains open.

`scripts/test/compiler_parity.cpp` is an optional GPU diagnostic adopted from
Prologue. Dump local translated sources with
`RSX_SHADER_SRC_DUMP=scratch/dxc/corpus` (up to 1,000 attempts / 64 MiB) and
build the harness using the command in its header. **Never commit that corpus.**

On the RTX 4060, two randomized trials of the first 100 captured GT5 sources
executed 20 vertex and 75 pixel shaders; five CPU-fetch vertex shaders were
unsupported by the harness. All supported sources compiled. Ten shaders were
flagged: four vertex shaders had non-finite differences, and six pixel shaders
had values beyond the diagnostic's 1/1024 tolerance. There were no discard
coverage differences. Smooth textures reduced the flagged pixel count to four.
An FXC-vs-FXC optimization-level control produced zero output differences.
These synthetic inputs do not establish a visible game defect, but they also
do not establish parity. They were open when DXC became the default; FXC is
the rollback if a visible difference is found. The offline preparer
(`precompile_shaders.py`) also defaults to DXC now.

## Reusing fragment shaders during first visits

`RSX_FP_SOURCE_MEMO` is an opt-in replay optimization. The existing
`RSX_FP_MEMO` handles a returning pipeline. This table also recognizes a
fragment shader when its vertex shader, blend or other pipeline state changes.

- Unset or `0` keeps the existing path.
- `1` reuses the compiler's source hash to join a pending compile or acquire
  resident bytecode. Replay still builds and checks the full pipeline key.
  A missing blob falls back to normal HLSL generation and compilation.
- `2` regenerates HLSL and compares the resulting compiler hash on eligible
  repeats. A mismatch always logs `[fp-source] MISMATCH`. With
  `RSX_PSO_TIMING=1`, the interval reports include pending and resident hits
  or verification counts. Reports are emitted on full misses, so the last
  partial interval can be absent.

The replay thread owns 8,192 entries, about 450 KiB total. No HLSL text,
guest pointers or extra bytecode references persist. The key includes the
structural program identity, export mode, texture and sampler mappings,
mask pass and output dithering. Literal fallbacks, border addressing, DLSS
and motion-vector wrappers, offline library calls and source debugging take
the original path. The disk format and compiler settings are unchanged.

Run `python scripts/test/fp_source_memo.py` to compile the production lookup
and publication blocks with stubbed compiler and bytecode responses.

### Cold Monza screen, 2026-12-15

Private incremental builds with existing PGO data, unlocked, separate empty
shader caches, `RSX_DXC_FAST=1`, `SPU_COH_STRIPE=1`, command checks and PSO
timing on. Mode 2 logged 1,735 checks on 01.04 and 3,182 on 02.11 with zero
hash mismatches. Both checks and both 01.04 performance runs had zero command
reports, PSO failures or dropped/disjoint presents. No image comparison.

One same-executable 01.04 pair, race seconds 2-10, tags
`s62c-104-neon-cold1checka0` and `s62c-104-neon-cold1checkb1`.

| Measure | Off | On |
| --- | ---: | ---: |
| FPS | 51.30 | 46.86 |
| Process CPU ms/frame | 156.86 | 167.07 |
| CPU seconds per simulation second | 8.10 | 8.08 |
| Race clock / wall | 0.99 | 0.97 |
| p99 interval ms | 36.80 | 64.64 |
| Intervals over 25 ms | 10.44% | 17.10% |

Across the available whole-boot reports, 335 pending and 2,803 resident hits
skipped generation. Full misses were 6,748 off and 6,629 on. Reported HLSL
time was 1,267 and 1,830 ms respectively. These totals cover different work
and report counts (19 and 18), including menus. The last reported compile
counts were 1,318 and 1,575. The pair shows no clear net benefit. Keep off.

## Dynamic sampler binding

`RSX_DRAW_SAMPLERS=1` compiles guest fragment shaders against the
interpreter's fixed 16-sampler heap. Two root constants carry the draw's
sampler choice, so the sampler mapping leaves the pipeline key and both the
pending and resident vertex paths share one pixel shader. Unset or any other
value keeps static sampler registers. The interpreter and utility shaders
still use those registers. A rejected root signature falls back to the
original signature for the session. Learned recipes for this mode are stored
under `warmup-samp-v1`, separate from the static-sampler recipes.

Sampler text that does not match the generated declaration is refused and
logged as `[draw-samplers] unsupported source`. Run
`python scripts/test/draw_samplers.py` to compile the production lowering and
binding, including every unit and register combination.

### Cold Monza screen, 2026-12-15

Same private incremental executable, unlocked 01.04, separate empty caches,
`RSX_DXC_FAST=1`, `SPU_COH_STRIPE=1`, command checks and PSO timing. Tags
`s62c-104-samp2-cold1checkd0` (off) and `s62c-104-samp2-cold1checkc1` (on).
Both runs had zero command reports, PSO failures, unsupported sources, and
dropped or disjoint presents. No image comparison. 02.11 was not run.

| Measure | Off | On |
| --- | ---: | ---: |
| Race 2-10 s FPS | 50.44 | 47.90 |
| Race p99 interval ms | 45.53 | 47.45 |
| Race intervals over 25 ms | 50 | 60 |
| Race clock / wall | 0.997 | 0.998 |
| Boot FrameTest FPS | 57.7 | 55.3 |
| Boot p99 interval ms | 41.5 | 43.0 |
| Boot intervals over 20 ms | 23.8% | 28.5% |
| Process cores over 23 s | 8.90 | 8.53 |
| Reported replay misses | 5,576 | 6,205 |
| Reported HLSL ms | 898 | 1,260 |
| Decompile / rewrite ms | 291 / 555 | 447 / 755 |
| `.dxbc` files | 2,070 | 2,194 |

The first-visit window did not repeat enough sampler combinations to offset
the heavier dynamic-index compiles. The cache grew and the race was slower.
Keep off. An earlier executable that left the pending vertex path on static
samplers (`s62c-104-samp-cold1checkb0` / `a1`) was also slower at 56.9 versus
53.2 boot FPS. That cut is not in this patch.
