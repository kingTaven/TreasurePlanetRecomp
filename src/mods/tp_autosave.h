/* tp_autosave.h - the game keeps the start of every level by itself, and the hub's: the last three, as save states no
 * menu of the framework shows. The settings menu's Game page goes back to them. tp_autosave_get/put, the switch, are
 * in tp_widescreen.c, which owns tp_settings.ini. */
#ifndef TP_AUTOSAVE_H
#define TP_AUTOSAVE_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

void tp_autosave_frame(void);                           /* standard vblank, after tp_watch_frame */
int  tp_autosave_count(void);
int  tp_autosave_text(int n, char *out, size_t cap);    /* newest first: "Level 5, 14:05"; 0: there is none */
void tp_autosave_load(int n);                           /* as soon as the game runs on */

#ifdef __cplusplus
}
#endif
#endif
