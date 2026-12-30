/* Changes to the game's own menu scripts, made in memory while a script is unpacked (gt5p_script_patch.cpp). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* One unpacked file. Anything but a script that has something to change is left alone; the size never changes.
 * Returns how many places were changed. */
int gt5p_script_patch(uint8_t* file, size_t size);
