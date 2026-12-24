# Project Tourline 5 — v0.8.4 Release Notes (2026-12-25)

Frame Generation for every graphics card, ray tracing that knows more of the track, less waiting, and saves that survive a crash. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

## Picture

- **Frame Generation on every graphics card.** AMD's FSR 3.1 Frame Generation now works next to NVIDIA's, on AMD, Intel and older NVIDIA cards. `F1 > VIDEO > Frame Generation type` chooses. It needs a display of about 120 Hz. We could only test it on a 100 Hz one, so please tell us how it looks.
- **Ray tracing remembers the track.** Cars reflect what is behind the camera or hidden in its own colours, and light bouncing off the track has the right colour there too.
- **Ray tracing: trees, leaves and fences cast real shadows,** with their real holes. Trees near the track cast none before.
- **Ray tracing: sharper shadow edges,** also with `Performance` quality.
- **Ray tracing: better light in the shade.** Corners no longer darken sunlight, and the light of the sky is not counted twice.

## Less waiting

- **Races load faster with vsync on (01.04).** On our 100 Hz monitor the last part of loading takes 3.9 seconds instead of 6.6. 02.11 does not gain from this.
- **Menu pages change faster.** The fades take half the time. Everything else in the menus keeps its speed.
- **The page before a race runs at 60 FPS** instead of 30.

## Safer and smoother

- **A crash while saving no longer costs you the save.** The new one takes the old one's place only when it is complete.
- **Fewer lost frames at race starts on graphics cards with a slow driver** (#120): from the second start on, the game prepares most of what a race draws while it loads. We could only test this with a simulated slow driver, so please tell us.

- **The 02.11 car list no longer loses the graphics card.** With ray tracing at 1440p, the game stopped with a graphics error a few seconds after the list opened. 0.8.3 has this too.
- **A rare freeze in races is fixed.** The picture could stop for good when the game's drawing commands were read before they were fully written.

## Known issues

- **The first start after the update builds a few shaders again.** This can cause a few short stutters.
- **Reflection sharpness with ray tracing.** The car list error came with the sharper reflections of 0.8.3, but we do not know why. With ray tracing on, automatic is now the game's own size. Choosing 2x or 4x in F1 there can bring the error back.
- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, set `RSX_FRAMES_IN_FLIGHT=1` and please send a debug report.

## Going back

| Change | Switch |
| --- | --- |
| AMD's Frame Generation | `RSX_FG_AMD=0` |
| What ray tracing remembers | `RSX_RT_MEMORY=0` |
| Real holes in leaves and fences, tree shadows | `RSX_RT_ALPHA=0`, `RSX_RT_TREES=0` |
| Sharper shadow edges | `RSX_RT_SUN_FULL=0` |
| Ray traced light in the shade | `RSX_RT_AO_SKY=0`, `RSX_RT_GI_SKY=1` |
| Race loading | `GT5P_LOAD_UNSYNCED=0` |
| Menu pages, page before a race | `GT5P_PAGE_SPEED=1`, `GT5P_30FPS_AT_SET=0` |
| Saves | `PS3_SAVEDATA_ATOMIC=0` |
| Slow drivers | `GT5P_RACE_PIPELINES=0` |
| Reflections at 2x with ray tracing | `RSX_REFLECTION_SCALE=2` |
| The rare freeze | `SPU_PUT_HEAD_LAST=0`, `GCM_STUCK_BAD_BRANCH=1` |
