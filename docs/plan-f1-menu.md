# Plan: the F1 menu in two styles

Status: built for 0.8.9 on `feature/f1-menu`, 2026-12-28. Modern is the default (user's decision for new players);
players who update get it too, because their settings file has no `[menu] style` yet.
Mock-up: [mockups/f1-menu-mockup.html](mockups/f1-menu-mockup.html). Open it in a
browser; mouse, keyboard and controller work. It holds no game picture.

The user asked for an F1 menu that matches the new launcher, and for a choice of two styles.

| Style | What it is |
| --- | --- |
| Original | Today's menu, unchanged: fourteen pages, the look of the game's own options |
| Modern | The launcher's look: always dark, Archivo, Kenney's button symbols, a white frame that glides |

**System > Menus > Menu style** changes it at once and keeps the chosen row. The row is on
Original's SYSTEM page too. `GT5P_MENU_STYLE=modern|original`, and `[menu] style` in `gt5p_settings.toml`.
Both styles show the same settings and change the same values. The style also covers the quit
question and the messages (speed, AI driver, picture saved, shaders).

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

## How it is built

| File | What it does |
| --- | --- |
| `src/gt5p_settings_ui.cpp` | `items()` is the only list of settings; both styles change values through the same functions |
| `src/gt5p_menu_map.h` | For each setting: page, group, short name, short help, what it loads, other words for its choices |
| `src/gt5p_menu_host.h` | Joins the two: rows, keyboard, controller, mouse, when to paint |
| `src/gt5p_menu_modern.h` | Layout, movement and drawing, with `launcher/ui/draw.h` (Direct2D). Knows no settings |
| `src/gt5p_menu_sign.cpp` | Messages over the game in the same look, and the typeface for the shader badges and "Preparing shaders" |
| Runtime, `rsx_d3d12_overlay_stage` | Moves the finished picture aside and darkens it, before the menu is blended over it |

- **A new setting** needs its row in `items()` and one line in `gt5p_menu_map.h`.
  `scripts/test/menu_modern.py` fails when a row has no place or two, when a place has no row, when the number of words
  differs from the number of choices, or when something does not fit. `--out FOLDER` saves every page as a picture.
- **Cost of painting:** the whole menu takes 1.5 ms at 1920x1080, 2.4 ms at 3440x1440 and 4.3 ms at 3840x2160, on the
  page's own thread and only when something changed or moves.
- **Moving the picture:** a copy of the back buffer, drawn back moved and darkened, only while the menu is open. Frame
  Generation rests meanwhile.
- **Falls back to Original** by itself without Direct2D, without the overlay (`RSX_OVERLAY=0`) and with
  `GT5P_SETTINGS_UI_LEGACY=1`.
- In 21:9 the list keeps its width and the picture gets the rest.
