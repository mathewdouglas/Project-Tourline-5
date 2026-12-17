# Project Tourline 5 — v0.6.4 Release Notes (2026-12-17)

Hotfix for **01.04** and **2.11** players with **Frame Generation or DLSS** on. 0.6.3 builds the game's shaders from your disc before the first start, but it did not build the versions of them that Frame Generation and DLSS draw with, so races still compiled hundreds of shaders and stuttered.

## Fixed

- **Shader pass with Frame Generation or DLSS:** with either on, scene draws use a motion-vector version of each pixel shader. The shader pass now builds and prepares that version too.
  - Players without Frame Generation or DLSS keep their finished pass; nothing runs again.
  - With either on, the pass runs once more at the next start and takes about twice as long as before (about 13 minutes on a 6-core CPU). Press Enter to stop it; the rest continues at the next start.
  - 2.11 Monza at 3440x1440, 4x MSAA, Frame Generation 2x: race shader compiles 377 -> 90, graphics driver build time 58.4 -> 12.2 s, 28.7 -> 41.9 FPS.
  - Switches: `RSX_DISC_MV=0` (plain shaders only, as 0.6.3), `RSX_PSO_SEED_OUTPUTS=0`.

## Known limits

- With Frame Generation on, about 200 race pipelines still take over 5 ms each to build (12 s in all in the test above, against under 1 s with it off).
- The saved race pipeline list was learned at 16:9 without Frame Generation. Ultrawide and Frame Generation players build those pipelines during the race instead.
- Measured on 2.11 only; 01.04 runs the same renderer code. This hotfix was built from fresh clones with 0.6.3's training profiles and without the release gate.

## Requirements and getting started

Unchanged from 0.6.3: download `project-tourline-5-v0.6.4-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings. See the [README](../README.md) and the [0.6.3 release notes](release-notes-0.6.3.md).