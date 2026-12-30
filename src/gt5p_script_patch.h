/* Changes to the game's own menu scripts, made in memory while a script is read (gt5p_script_patch.cpp). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vector>

/* One whole script. Anything but a script that has something to change is left alone; the size never changes.
 * Returns how many places were changed. */
int gt5p_script_patch(uint8_t* file, size_t size);

/* How long a script is that comes in piece by piece: more() adds the next piece to `data` and is only asked when the script
 * itself says that it goes on. 0: not understood, or more() had nothing. */
size_t gt5p_script_length(std::vector<uint8_t>& data, bool (*more)(void*), void* arg);

/* Whether any change is wanted at all (gt5p_script_load.cpp asks before it touches a stream). */
bool gt5p_script_patch_wanted(void);

/* A second course map with the whole track in every race whose script is read from now on (gt5p_hud.cpp decides). */
void gt5p_script_second_map(bool on);
/* Whether a script was given one: its map is there from then on, wanted or not. */
bool gt5p_script_has_second_map(void);
