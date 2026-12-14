/* tp_tag.h - the recomp's version tag on every loading screen (standard, always on). */
#ifndef TP_TAG_H
#define TP_TAG_H
#include <stdint.h>

void tp_tag_frame(void);               /* standard vblank: always runs */

/* For the tests. The tag's text ("TPR 0.1.4"; "TPR dev" from a test build). */
const char *tp_tag_text(void);
/* Draw text in the game's own font: dta is TPFONT01.DTA (256 x u8 u, v, width, height), tex
 * TPFONT01.BIN (16 15-bit colours, u16 width, u16 height, 4-bit pixels, tex_size bytes). Writes
 * w x h ARGB8888 pixels (0 = see-through) with the menus' black shadow 2 right and 1 down, the
 * rows no letter or shadow uses cut off (h 13 for "TPR 0.1.4"). Returns 0 if the font is not one or the text does not fit max_w x max_h. */
int tp_tag_draw(const uint8_t *dta, const uint8_t *tex, uint32_t tex_size, const char *text,
                uint32_t *out, int max_w, int max_h, int *w, int *h);
/* The font from a GLOBAL.INF / GLOBAL.WAD pair (24-byte entries: u32 sector, u32 size,
 * char name[16]): pointers into wad. 0 if either file is missing or the wrong size. */
int tp_tag_find_font(const uint8_t *inf, uint32_t inf_size, const uint8_t *wad, uint32_t wad_size,
                     const uint8_t **dta, const uint8_t **tex, uint32_t *tex_size);
/* 1 while the tag is up; the count of loading-screen frames it has been up for. */
int tp_tag_shown(void);
uint32_t tp_tag_frames(void);
void tp_tag_reset(void);               /* forget the font and the state (tests) */
#endif
