/* tp_research.h - reverse-engineering tools, all behind the "Research Tools" feature
 * (Mods page, experimental, off by default). Nothing here runs in normal play.
 *   F5   RAM snapshot  -> research/disc/ram_NN.bin   (2 MB, PS1 byte order)
 *   F8   VRAM dump     -> research/disc/vram_NN.bin  (1024 x 512, 16-bit, via the GPU port)
 *   tpin logs every button, game-state and animation-slot change
 *   tphit logs fields of enemies and breakables that change unexpectedly (hits)
 *   tplv logs the player model per level, with one RAM snapshot per new model
 *        (research/disc/player_L<slot>_<model>.bin, what jim_extract.py reads)
 * Paths are relative to the working directory: launch from the project folder. */
#ifndef TP_RESEARCH_H
#define TP_RESEARCH_H

int  tp_research_on(void);      /* the feature is enabled: modules may log more detail */
void tp_research_activate(void);
void tp_research_frame(void);   /* feature vblank */
void tp_research_hook(void);    /* from the frame hook: work that must run inside the game frame */

#endif
