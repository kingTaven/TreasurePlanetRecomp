/* tp_customlevels.h - custom levels from packages.
 * A package declares a level as a [[record]] of kind "level"; picking it in a menu makes a
 * spare "host" slot load the level's own files with a donor level's code. */
#ifndef TP_CUSTOMLEVELS_H
#define TP_CUSTOMLEVELS_H
#include <stdint.h>

void        tp_custom_activate(void);           /* the start of a session: their memory set aside */
int         tp_custom_count(void);              /* installed custom levels (valid records) */
const char *tp_custom_label(int i);             /* its name in the menus */
uint32_t    tp_custom_prepare(int i);           /* host slot now loads it: that slot, 0 if not */
void        tp_custom_release(void);            /* undo a prepare not yet played (a stock pick) */
const char *tp_custom_active(uint32_t slot);    /* the custom level a slot loads now, or NULL */
void        tp_custom_frame(void);              /* vblank: host's own record back once left */
int         tp_custom_has_scenery(void);        /* an installed level has a scenery file (tp_scene.c) */
const char *tp_custom_scenery(void);            /* the one of the level that is loaded, or NULL */

#endif
