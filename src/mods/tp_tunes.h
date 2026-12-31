/* tp_tunes.h - Crash Bandicoot's own sounds and music in a custom level (tp_tunes.c). */
#ifndef TP_TUNES_H
#define TP_TUNES_H
#include <stdint.h>
#include "tp_gool.h"

typedef struct { float eye[3], right[3], ahead[3]; } tunes_ear;        /* the camera, in Treasure Planet */

int   tp_tunes_open(const go_level *l);      /* the level's sounds and songs; 0: it has none */
void  tp_tunes_close(void);
int   tp_tunes_music(void);                  /* the level has songs of its own */
void  tp_tunes_song(int number);             /* 0 the level's; another one plays once, then that goes on; -1: fades out */
int   tp_tunes_play(int from, const int32_t at[3], int on_screen, int sound, int volume);          /* -> its number, -1: none */
void  tp_tunes_set(int from, int what, int32_t value, const int32_t at[3], int number);            /* number 0: for the next one */
void  tp_tunes_quiet(int from);              /* that thing is gone */
void  tp_tunes_step(const tunes_ear *ear, const go_world *w);          /* a thirtieth of a second */
void  tp_tunes_frame(void);                  /* each vblank */
void  tp_tunes_start(void);                  /* a fresh level */
void *tp_tunes_state(uint32_t *bytes);       /* all that changes, for a save state */

#endif
