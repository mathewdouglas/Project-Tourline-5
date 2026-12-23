#pragma once
/* Automatic detail (gt5p_autodetail.cpp): while a race cannot hold its frame
 * rate, the least visible detail is held down a step at a time, and given back
 * when there is room. */
void gt5p_autodetail_init(void);
void gt5p_autodetail_enable(bool on);          /* live, from the F1 page */
int  gt5p_autodetail_step(void);               /* 0 = the player's own detail */
extern "C" void gt5p_autodetail_frame(void);   /* once per game frame shown */
