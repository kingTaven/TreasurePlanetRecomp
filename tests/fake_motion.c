/* tests/fake_motion.c - stand-ins for the framework's motion record and renderer (psx_motion.h), for tp_sixty.c.
 * test_sixty.c makes two pictures here as the record would have kept them; what the mod draws in between is kept. */
#include "fake_motion.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

fake_motion fm;
static PsxMotionVertex  vertex[2][FAKE_VERTICES];
static PsxMotionBatch   batch[2][FAKE_BATCHES];
static PsxMotionBlend   blend[2][4];
static PsxMotionCommand command[2][FAKE_COMMANDS];

void fake_motion_reset(void) {
    PsxMotionPresentFn present = fm.present;
    const uint32_t serial = fm.serial;
    memset(&fm, 0, sizeof fm);
    fm.present = present;
    fm.serial = serial + 8u;                            /* each picture has its own number, as in the game */
    fm.presents = 2;
    for (int k = 0; k < 2; ++k) { fm.p[k].vertex = vertex[k]; fm.p[k].batch = batch[k]; fm.p[k].blend = blend[k]; fm.p[k].command = command[k]; }
}

int  psx_motion_set_enabled(int on) { return on; }
void psx_motion_set_callbacks(PsxMotionFlipFn flip, PsxMotionPresentFn present) { (void)flip; fm.present = present; }
const PsxMotionPicture *psx_motion_shown(void) { return fm.p[0].serial ? &fm.p[0] : NULL; }
const PsxMotionPicture *psx_motion_next(void) { return fm.p[1].serial ? &fm.p[1] : NULL; }
uint32_t psx_motion_presents(void) { return fm.presents; }
int  psx_motion_can_draw(void) { return 1; }
void psx_motion_area(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void psx_motion_draw(const uint32_t *words, int n, uint32_t addr) {
    (void)addr;
    if (fm.drawn < FAKE_COMMANDS && n <= 12) memcpy(fm.draw[fm.drawn++], words, 4u * (size_t)n);
}
int  psx_motion_again(void) { ++fm.agains; fm.drawn = 0; return 1; }
int  psx_motion_margin(void) { return 0; }
void psx_motion_keep_textures(void) { if (!fm.drawn) ++fm.kept; }
void psx_motion_rest(void) {}

int  gr_backend(void) { return 0; }
int  gr_scale(void) { return 1; }
int  gr_render_wide_display(uint32_t *out, int pitch, int base_x, int y, int h) { (void)out; (void)pitch; (void)base_x; (void)y; (void)h; return 0; }
int  gl_renderer_fbo_peek(int x, int y, int w, int h, uint16_t *out) { (void)x; (void)y; (void)w; (void)h; (void)out; return 0; }
uint16_t gpu_vram_peek(int x, int y) { (void)x; (void)y; return 0; }
uint8_t *g_psx_ram = NULL;
uint8_t *memory_get_scratchpad_ptr(void) { return NULL; }
