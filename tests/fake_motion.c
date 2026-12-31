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
static PsxMotionExact   exact[2][FAKE_COMMANDS];
static uint32_t         thin[2][64][3];

void fake_motion_reset(void) {
    PsxMotionPresentFn present = fm.present;
    const uint32_t serial = fm.serial;
    const int fine = fm.fine;
    memset(&fm, 0, sizeof fm);
    memset(exact, 0, sizeof exact);
    fm.present = present;
    fm.fine = fine;
    fm.serial = serial + 8u;                            /* each picture has its own number, as in the game */
    fm.presents = 2;
    for (int k = 0; k < 2; ++k) { fm.p[k].vertex = vertex[k]; fm.p[k].batch = batch[k]; fm.p[k].blend = blend[k]; fm.p[k].command = command[k]; }
    if (fine) for (int k = 0; k < 2; ++k) { fm.p[k].exact = exact[k]; fm.p[k].thin = thin[k]; }
}

int  psx_motion_set_enabled(int on) { return on; }
void psx_motion_set_callbacks(PsxMotionFlipFn flip, PsxMotionPresentFn present) { (void)flip; fm.present = present; }
const PsxMotionPicture *psx_motion_shown(void) { return fm.p[0].serial ? &fm.p[0] : NULL; }
const PsxMotionPicture *psx_motion_next(void) { return fm.p[1].serial ? &fm.p[1] : NULL; }
uint32_t psx_motion_presents(void) { return fm.presents; }
void  psx_motion_set_rate(int many) { fm.many = many; }
float psx_motion_share(void) { return fm.share > 0.0f ? fm.share : 0.5f; }
int   psx_motion_in_row(void) { return 0; }
int   psx_motion_same_two(void) { return fm.same; }
int  psx_motion_can_draw(void) { return 1; }
void psx_motion_area(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void psx_motion_draw(const uint32_t *words, int n, uint32_t addr) {
    if (fm.drawn >= FAKE_COMMANDS || n > 12) return;
    memcpy(fm.draw[fm.drawn], words, 4u * (size_t)n);
    fm.exact[fm.drawn].known = 0;
    fm.addr[fm.drawn++] = addr;
}
void psx_motion_draw_exact(const uint32_t *words, int n, uint32_t addr, const uint8_t *at, uint32_t corners, const PsxMotionExact *e) {
    (void)at; (void)corners;
    if (fm.drawn >= FAKE_COMMANDS || n > 12) return;
    psx_motion_draw(words, n, addr);
    fm.exact[fm.drawn - 1] = *e;
}
void psx_motion_thin_face(const int32_t at[3][2]) { if (fm.thins < 64) memcpy(fm.thin[fm.thins++], at, sizeof fm.thin[0]); }
int  psx_motion_again(void) { ++fm.agains; fm.drawn = fm.thins = 0; return 1; }
int  psx_motion_margin(void) { return 0; }
void psx_motion_keep_textures(void) { if (!fm.drawn) ++fm.kept; }
void psx_motion_rest(void) { ++fm.rests; }

int g_psx_motion_on = 0;                                /* the record's own side: what a plugin that draws tells it */
uint32_t g_psx_motion_ra = 0;
fake_told ft;
void psx_motion_vertex(const int16_t *v, int64_t mac1, int64_t mac2, int64_t mac3, const int16_t *rt, const int32_t *tr, int32_t ofx, int32_t ofy,
                       uint16_t h, uint16_t sz, uint32_t sxy, const int32_t *at) {
    (void)v; (void)mac1; (void)mac2; (void)mac3; (void)rt; (void)tr; (void)ofx; (void)ofy; (void)h; (void)sz; (void)at;
    ft.last[0] = ft.last[1]; ft.last[1] = ft.last[2]; ft.last[2] = sxy;
    ++ft.vertices;
}
void psx_motion_swc2(uint32_t addr, uint32_t reg) {     /* SXY0 to SXY2: the last three vertices */
    if (ft.words < 4096 && reg >= 12u && reg <= 14u) { ft.addr[ft.words] = addr; ft.sxy[ft.words++] = ft.last[reg - 12u]; }
}

int  gr_backend(void) { return 0; }
int  gr_scale(void) { return 1; }
int  gr_render_wide_display(uint32_t *out, int pitch, int base_x, int y, int h) { (void)out; (void)pitch; (void)base_x; (void)y; (void)h; return 0; }
int  gl_renderer_fbo_peek(int x, int y, int w, int h, uint16_t *out) { (void)x; (void)y; (void)w; (void)h; (void)out; return 0; }
uint16_t gpu_vram_peek(int x, int y) { (void)x; (void)y; return 0; }
uint8_t *g_psx_ram = NULL;
uint8_t *memory_get_scratchpad_ptr(void) { return NULL; }
