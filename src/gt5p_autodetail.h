#pragma once
/* Automatic detail (gt5p_autodetail.cpp): while a race cannot hold its frame
 * rate, the least visible detail is held down a step at a time, and given back
 * when there is room. */
/* settings_path: where the player's settings are; the step to start from is kept
 * beside them. Null or empty: not kept. */
void gt5p_autodetail_init(const char* settings_path);
void gt5p_autodetail_enable(bool on);          /* live, from the F1 page */
bool gt5p_autodetail_on(void);
int  gt5p_autodetail_step(void);               /* 0 = the player's own detail */
extern "C" void gt5p_autodetail_frame(void);   /* once per game frame shown */
