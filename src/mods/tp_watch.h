/* tp_watch.h - what the game is doing, logged as it changes (tpwatch): level changes and
 * how long each level took to become playable, game state changes, region switches, and
 * disc activity. Part of the console feature; runs every frame, open or not.
 * Also the level tracker (always on), which every module's level names come from. */
#ifndef TP_WATCH_H
#define TP_WATCH_H
#include <stddef.h>
#include <stdint.h>
void tp_watch_frame(void);
unsigned tp_watch_loads(void);                            /* how often a level's data came in; counts with the console off too */
void tp_watch_data_loaded(void);                              /* from tp_gamelog.c: */
void tp_watch_load_started(void);                             /*   the level's files start loading */
void tp_watch_movie(const char *name);                        /*   its intro movie starts */
void tp_watch_status(char *out, size_t n);                    /* one line for the console header */
void tp_level_track(void);                                    /* standard vblank, registered first */
const char *tp_level_label(uint32_t slot, char *buf, size_t n);   /* "Level 9 (Spaceport Race)", "Hub", a custom
                                                                     * level's name; the level just left keeps its own */
const char *tp_state_name(uint32_t state);                    /* "play", "talk"... or "" */
#endif
