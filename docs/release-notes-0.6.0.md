# Project Tourline 5 v0.6.0

Draft for the Windows x64 player package with both 01.04 and 2.11.

## Menu fixes

- **Track selection.** Moving track photos could flash or briefly show the track map. The renderer now refreshes the image between the two blur passes.
- **Master Mod on 2.11.** The SELECT hint for PC settings now disappears when you leave Options. SELECT opens the mod's debug menu again in GT Mode and at the top menu.

## Performance

This branch includes experimental CPU optimizations for car rendering and graphics command processing. The development build used additional settings and code that differ from the player build. Its Monza results do not establish a locked 60 FPS for this release.

## Verification in progress

The 01.04 development build passed a 360-frame check of the moving High Speed Ring previews. The automated boot tests now flag explicit failures to open GT.VOL, which can leave cars missing even when the game reaches a race.

Pending release checks include fresh profile-guided builds for both engines, replay and backbuffer checks, the SPU golden test, three-scene performance measurements and a menu check on the packaged engines.
