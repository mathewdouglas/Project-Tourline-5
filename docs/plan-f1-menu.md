# Plan: the F1 menu in two styles

Status: design only, 2026-12-28. Nothing of this is in the game yet.
Mock-up: [mockups/f1-menu-mockup.html](mockups/f1-menu-mockup.html). Open it in a
browser; mouse, keyboard and controller work. It holds no game picture.

The user asked for an F1 menu that matches the new launcher, and for a choice of two styles.

| Style | What it is |
| --- | --- |
| Original | Today's menu, unchanged: fourteen pages, the look of the game's own options |
| Modern | The launcher's look: always dark, Archivo, Kenney's button symbols, a white frame that glides |

**System > Menus > Menu style** changes it at once and keeps the chosen row. The row is on
Original's SYSTEM page too. Planned as `GT5P_MENU_STYLE` and a key in `gt5p_settings.toml`.
Both styles show the same settings and change the same values. The style also covers the quit
question and the messages (speed, AI driver, picture saved, shaders). Which one a new player gets
first is still open; the mock-up starts with Modern.

## Modern

- The game keeps running in view. The picture moves to the upper left (23% left, 9% up), and
  the list and the text lie on dark that fades into it.
- Square / X, "See the picture": the menu shrinks to one strip with the chosen setting, over the
  whole picture. It can still be changed there.
- The chosen row is explained at the bottom left: what it does, whether it loads the graphics
  card or the processor, whether it needs a restart, and all its choices. Numbers are sliders with
  a mark at the game's own value.
- "2 changes need a restart" and "Restart now" are always in the bottom line. The rows
  have a yellow dot.
- A setting that does nothing until another one is on is grey and says which one.
- L1 and R1 change the page, L2 and R2 the group.

| Page | Groups | From today's pages |
| --- | --- | --- |
| Picture | Screen, Upscaling, Ray tracing, HDR, Shaders | VIDEO, HDR, SHADERS, some of GAME |
| Detail | Cars and track, Shadows, Reflections | DETAIL |
| Driving | Cockpit, Chase view, On screen | COCKPIT, most of PATCHES, some of GAME |
| Controls | Controller, Feel, Shortcuts, Keyboard, Wheel, Wheel buttons | CONTROLLERS, FEEDBACK, HOTKEYS, KEYBOARD, WHEEL, WHEEL MAP |
| Game | one list | GAME, two of PATCHES |
| System | Performance, Menus, Help | SYSTEM, Unlock FPS, video memory |

All 154 rows of the 0.8.9 branch, read out of `src/gt5p_settings_ui.cpp`, have exactly one place, and there
is one new row, Menu style. Values set by an environment variable stay locked and say so, as today.

## Building it

- `items()` stays the only list of settings. Modern adds a table: row, page, group, short label,
  short help. A test fails when a row has no place or has two.
- The menu is painted into a bitmap and blended over the game's frame
  (`rsx_d3d12_overlay_set`). Modern can use the launcher's Direct2D and DirectWrite painter
  (`launcher/ui/ui.cpp`) for that bitmap instead of GDI. Its font and symbols ship already.
- Not tried yet: moving the game's picture (a shifted copy when the frame is presented; with
  Frame Generation it has to happen after the made-up frames), and the cost of repainting while
  the frame glides. If moving the picture turns out badly, it stays in place and the rest works
  the same.
- The race display is part of the picture that moves. In 21:9 the list keeps its width and the
  picture gets the rest.
