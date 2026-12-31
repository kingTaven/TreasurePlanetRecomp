/* tp_live.h - the mods that can be switched while the game runs (tp_live.c). */
#ifndef TP_LIVE_H
#define TP_LIVE_H
#ifdef __cplusplus
extern "C" {
#endif
void tp_live_activate(void);                                             /* a session starts: as the Mods page has them */
void tp_live_started(void);                                              /* their activation: nothing more to do */
void tp_live_frame(void);                                                /* one vblank: the work of those that are on */
int  tp_live_get(const char *package, const char *feature);              /* 1 on, 0 off, -1 only starts with the game */
int  tp_live_set(const char *package, const char *feature, int on);      /* 1: switched, at once */
#ifdef __cplusplus
}
#endif
#endif
