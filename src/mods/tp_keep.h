/* tp_keep.h - what a player wants to keep: a picture of the game (F9), and copies of the memory cards. */
#ifndef TP_KEEP_H
#define TP_KEEP_H
#ifdef __cplusplus
extern "C" {
#endif
void tp_keep_cards(void);                   /* a card that has changed since its last copy is copied */
void tp_keep_frame(void);                   /* standard vblank: the cards at the first one, then F9 */
void tp_keep_set_root(const char *dir);     /* where the screenshots folder goes: "" = the game's folder */
#ifdef __cplusplus
}
#endif
#endif
