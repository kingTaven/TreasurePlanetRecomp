/* tp_pictures.h - more pictures than video memory has room for: each is loaded when it is needed (tp_pictures.c). */
#ifndef TP_PICTURES_H
#define TP_PICTURES_H
#include <stdint.h>

int  tp_pictures_open(const void *block, uint32_t bytes);    /* a scenery file's block "TPPC" -> how many sheets; 0: not usable */
void tp_pictures_close(void);
void tp_pictures_again(void);                /* video memory was written over: all of them are to be loaded again */
void tp_pictures_begin(uint32_t words);      /* a new picture of the game's; room for its packets that load */
int  tp_pictures_need(uint32_t sheet, uint32_t eight, uint32_t *uv, uint32_t *page);     /* where it is, for a packet; 0: no room for it. eight: 8 bits a dot */
uint32_t tp_pictures_load(uint32_t *out, uint32_t base, uint32_t *last);     /* the packets that load what is new, linked; out[0] is at base. -> words; last: where the last one begins */
void tp_pictures_report(uint32_t *most, uint32_t *cells, uint32_t *missing); /* since the last report: the most cells needed at once, of how many; sheets that found no room */
#endif
