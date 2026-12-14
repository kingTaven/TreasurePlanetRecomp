/* tp_research.h - reverse-engineering tools behind the "Research Tools" feature (Mods page,
 * off by default). Files go to research/disc/ in the working folder.
 *   F5 RAM snapshot ram_NN.bin (2 MB), F8 VRAM dump vram_NN.bin (1024 x 512, 16-bit)
 *   tpin   logs every button, game-state and animation-slot change
 *   tphit  logs fields of enemies and breakables that change unexpectedly (hits)
 *   tplv   logs the player model per level, one RAM snapshot per new model (player_L<slot>_<model>.bin) */
#ifndef TP_RESEARCH_H
#define TP_RESEARCH_H

int  tp_research_on(void);      /* the feature is enabled: modules may log more detail */
void tp_research_activate(void);
void tp_research_frame(void);   /* feature vblank */
void tp_research_hook(void);    /* from the frame hook: work that must run inside the game frame */

#endif
