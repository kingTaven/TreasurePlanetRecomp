/* tp_feats.h - achievements of our own, from the game's record of what a player has found, won and beaten.
 * The settings menu shows them on a page of their own and announces a new one over the game (tp_menu.cpp). */
#ifndef TP_FEATS_H
#define TP_FEATS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define TP_FEATS 20

void tp_feats_frame(void);                              /* standard vblank */
const char *tp_feat_name(int n);
void tp_feat_how(int n, char *out, size_t cap);         /* how to earn it, and since when it is */
int  tp_feat_state(int n, char *out, size_t cap);       /* 1: earned; out: "Done", or how far it is */
int  tp_feats_done(void);                               /* how many are earned */
int  tp_feats_helped(void);                             /* Invulnerability, Ammo or No Clock is on: none are given meanwhile */
int  tp_feats_news(char *head, size_t head_cap, char *text, size_t text_cap);    /* the next message, 0: none waits */
int  tp_feats_messages_get(void);
int  tp_feats_messages_put(int on);                     /* 0: it could not be saved */

#ifdef __cplusplus
}
#endif
#endif
