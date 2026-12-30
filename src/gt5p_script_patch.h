/* Changes to the game's own menu scripts, made in memory while a script is unpacked (gt5p_script_patch.cpp). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* One unpacked file. Anything but a script that has something to change is left alone; the size never changes.
 * Returns how many places were changed. */
int gt5p_script_patch(uint8_t* file, size_t size);

/* A second course map with the whole track in every race whose script is unpacked from now on (gt5p_hud.cpp decides). */
void gt5p_script_second_map(bool on);
/* Whether a script was given one: its map is there from then on, wanted or not. */
bool gt5p_script_has_second_map(void);
