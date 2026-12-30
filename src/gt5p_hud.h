/* The race display's parts, each movable, scalable and hideable (gt5p_hud.cpp). */
#pragma once

bool gt5p_hud_available(void);              /* false: this version of the game is not known, or GT5P_HUD_EDIT=0 */
void gt5p_hud_read(const char* text);       /* gt5p_hud_text.h; "" or nullptr: the game's own display. Live. */
void gt5p_hud_install(void);
