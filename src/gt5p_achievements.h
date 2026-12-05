/* RecompLauncher Achievements (Recomp Achievements SDK format version 1)
 * bridge for Project Tourline 5 (Gran Turismo 5).
 *
 * When launched from RecompLauncher with an active achievements session,
 * RL_SESSION names a Windows named pipe (\\.\pipe\RecompLauncher-<session>).
 * This module connects to that pipe, forwards GT5's native PS3 trophy unlocks
 * from sceNpTrophy, sends trophy metadata parsed from the player's own
 * TROPHY.TRP, reports previously-saved unlocks as "earlier" (Casual), and
 * flags save loads and speedhack use so Ranked rules stay accurate.
 *
 * Outside RecompLauncher (RL_SESSION unset) or with GT5P_ACHIEVEMENTS=0,
 * install() does not connect and registers no HLE wrappers (zero overhead).
 */
#ifndef GT5P_ACHIEVEMENTS_H
#define GT5P_ACHIEVEMENTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Connect to RL_SESSION (if present and not disabled) and register the
 * sceNpTrophy / cellSaveData HLE wrappers. Call BEFORE ppu_hle_register_all()
 * so context wrappers run ahead of the default HLE table. */
void gt5p_achievements_install(void);

/* Call once per presented frame from the present loop. Increments the frame
 * counter and drains incoming launcher messages (e.g. "quiet") without blocking. */
void gt5p_achievements_frame(void);

/* Mark the current session Casual (e.g. "speedhack"). Sent at most once per
 * distinct reason per session. */
void gt5p_achievements_casual(const char* reason);

/* 1 when connected to RecompLauncher's session pipe. */
int gt5p_achievements_connected(void);

/* 1 when RecompLauncher sent "quiet" (launcher handles unlock toasts). */
int gt5p_achievements_quiet_toasts(void);

/* Close the session pipe cleanly. Also registered with atexit() on connect. */
void gt5p_achievements_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* GT5P_ACHIEVEMENTS_H */
