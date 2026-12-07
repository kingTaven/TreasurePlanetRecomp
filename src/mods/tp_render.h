/* tp_render.h - a larger render space, always on (tp_render.c). */
#ifndef TP_RENDER_H
#define TP_RENDER_H

#include <stddef.h>
#include <stdint.h>

#define TP_RENDER_SPACE (1024u * 1024u)   /* bytes a frame may draw: 8.9x the game's 117,760 */

void tp_render_activate(void);           /* standard activation: the two buffers, reserved once */
void tp_render_frame(void);              /* standard vblank: buffers and limit kept, peak measured */
int  tp_render_active(void);             /* both buffers and the limit are ours */
void tp_render_summary(char *out, size_t cap);   /* "Render 36K of 1024K, peak 80K" */
void tp_render_queues(char *out, size_t cap);    /* "Near 31/256 (peak 46)  Clip 34 (peak 40)  Big 2" */

#endif
