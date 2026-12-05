/* tp_customlevels.h - custom levels from packages.
 * A package declares a level as a [[record]] of kind "level"; picking it in a menu makes a
 * spare "host" slot load the level's own files with a donor level's code. */
#ifndef TP_CUSTOMLEVELS_H
#define TP_CUSTOMLEVELS_H
#include <stdint.h>

int         tp_custom_count(void);              /* installed custom levels (valid records) */
const char *tp_custom_label(int i);             /* its name in the menus */
uint32_t    tp_custom_prepare(int i);           /* host slot now loads it: that slot, 0 if not */
void        tp_custom_release(void);            /* undo a prepare not yet played (a stock pick) */
const char *tp_custom_active(uint32_t slot);    /* the custom level a slot loads now, or NULL */
void        tp_custom_frame(void);              /* vblank: host's own record back once left */

#endif
