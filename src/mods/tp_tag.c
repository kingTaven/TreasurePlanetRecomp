/* tp_tag.c - the recomp's version tag on every loading screen: "TPR 0.1.4" (a test build:
 * "TPR dev") in the game's own gold menu font, bottom right, just under the end of the loading
 * bar. Standard, always on, never during play.
 *
 * When: while the loading screen is up its vblank callback (0x8005BBA8) adds 1 to
 * TP_LOADSCREEN_FRAMES each frame it draws (tp_game.h). The plugins' vblank runs just before
 * the frame is shown, and the game's own vblank work right after, so a count that rose since
 * the last vblank means the frame about to be shown is a loading-screen frame. The game's
 * memory is only read.
 * What: the letters are TPFONT01 from D1\GLOBAL.WAD on the player's own disc (read once), drawn
 * the way the game's text routine (0x800954B8) draws them: each glyph's u, v, width and height
 * from TPFONT01.DTA, the next one a width further on; the menus' shadow (0x8006FABC) is the
 * same text in black 2 right and 1 down, under it.
 * How: the host draws it on the picture (host_osd.h, the picture tag), so it scales with the
 * picture and never reaches the game's memory, VRAM or save states. */
#include "tp_tag.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include "host_osd.h"
#include "psx_lobby_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TG_MAX_W      256           /* host_osd's picture-tag limit */
#define TG_MAX_H      64
/* Placed by its letters (the font's empty rows cut off): their right edge 4 native pixels in from
 * the display's, their last row 1 above its last: rows 221-233, under the bar's frame on every
 * loading screen (the screen shows 512 x 235, the top 235 rows of the 240-row pictures). The
 * frame's dark lower edge reaches row 221 at x 423-438, where 5 pixels of the tops of "TP" sit
 * on it; below row 221 nothing of the frame (the 14 pictures with the bar, 2026-12-13). */
#define TG_RIGHT      4
#define TG_BOTTOM     1
#define TG_SHADOW_X   2             /* the menus' shadow offset */
#define TG_SHADOW_Y   1
#define TG_INF_ENTRY  24u

static struct {
    int tried, ok;                  /* the font: read once */
    uint32_t px[TG_MAX_W * TG_MAX_H];
    int w, h;
    char text[48];
    uint32_t last;                  /* TP_LOADSCREEN_FRAMES at the last vblank */
    int shown;
    uint32_t frames, screens;       /* this screen's frames shown; screens so far */
} TG;

const char *tp_tag_text(void) {
    if (!TG.text[0]) {
        const char *v = psx_lobby_game_version();
        snprintf(TG.text, sizeof TG.text, "TPR %s", (v && v[0]) ? v : "dev");
    }
    return TG.text;
}

int tp_tag_shown(void) { return TG.shown; }
uint32_t tp_tag_frames(void) { return TG.frames; }
void tp_tag_reset(void) {
    memset(&TG, 0, sizeof TG);
    host_osd_set_picture_tag(NULL, 0, 0, 0, 0, 0, 0);
}

static uint32_t tg_colour(const uint8_t *clut, unsigned i) {
    const unsigned v = (unsigned)clut[i * 2u] | ((unsigned)clut[i * 2u + 1u] << 8);
    if (v == 0u) return 0u;                          /* colour 0 is see-through */
    const unsigned r = v & 31u, g = (v >> 5) & 31u, b = (v >> 10) & 31u;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) |
           ((b << 3) | (b >> 2));
}

static int tg_row_used(const uint32_t *px, int width, int row) {
    for (int x = 0; x < width; ++x)
        if (px[(size_t)row * (size_t)width + (size_t)x]) return 1;
    return 0;
}

int tp_tag_draw(const uint8_t *dta, const uint8_t *tex, uint32_t tex_size, const char *text,
                uint32_t *out, int max_w, int max_h, int *w, int *h) {
    if (!dta || !tex || !text || !out || tex_size < 36u) return 0;
    const unsigned tw = (unsigned)tex[32] | ((unsigned)tex[33] << 8);
    const unsigned th = (unsigned)tex[34] | ((unsigned)tex[35] << 8);
    if (!tw || !th || (tw & 1u) || 36u + tw * th / 2u > tex_size) return 0;
    int width = TG_SHADOW_X, height = 0;
    for (const unsigned char *c = (const unsigned char *)text; *c; ++c) {
        const uint8_t *g = dta + (unsigned)*c * 4u;
        if (g[0] + (unsigned)g[2] > tw || g[1] + (unsigned)g[3] > th) return 0;
        width += g[2];
        if (g[3] + TG_SHADOW_Y > height) height = g[3] + TG_SHADOW_Y;
    }
    if (width > max_w || height > max_h || height <= TG_SHADOW_Y) return 0;
    memset(out, 0, (size_t)width * (size_t)height * sizeof *out);
    for (int pass = 0; pass < 2; ++pass) {           /* the shadow first, the letters on it */
        const int ox = pass ? 0 : TG_SHADOW_X, oy = pass ? 0 : TG_SHADOW_Y;
        int x = 0;
        for (const unsigned char *c = (const unsigned char *)text; *c; ++c) {
            const uint8_t *g = dta + (unsigned)*c * 4u;
            for (unsigned gy = 0; gy < g[3]; ++gy)
                for (unsigned gx = 0; gx < g[2]; ++gx) {
                    const unsigned u = g[0] + gx, v = g[1] + gy;
                    const uint8_t b = tex[36u + (v * tw + u) / 2u];
                    const unsigned idx = (u & 1u) ? (b >> 4) : (b & 15u);
                    const uint32_t col = tg_colour(tex, idx);
                    if (!col) continue;
                    out[(size_t)(oy + (int)gy) * (size_t)width + (size_t)(ox + x + (int)gx)] =
                        pass ? col : 0xFF000000u;
                }
            x += g[2];
        }
    }
    int top = 0, bottom = height - 1;                /* the rows the letters and shadow use */
    while (top < height && !tg_row_used(out, width, top)) ++top;
    while (bottom > top && !tg_row_used(out, width, bottom)) --bottom;
    if (top >= height) return 0;
    memmove(out, out + (size_t)top * (size_t)width,
            (size_t)(bottom - top + 1) * (size_t)width * sizeof *out);
    *w = width;
    *h = bottom - top + 1;
    return 1;
}

int tp_tag_find_font(const uint8_t *inf, uint32_t inf_size, const uint8_t *wad, uint32_t wad_size,
                     const uint8_t **dta, const uint8_t **tex, uint32_t *tex_size) {
    *dta = NULL;
    *tex = NULL;
    *tex_size = 0;
    for (uint32_t i = 0; i + TG_INF_ENTRY <= inf_size; i += TG_INF_ENTRY) {
        const uint8_t *e = inf + i;
        const uint32_t sector = (uint32_t)e[0] | ((uint32_t)e[1] << 8) | ((uint32_t)e[2] << 16) |
                                ((uint32_t)e[3] << 24);
        const uint32_t size = (uint32_t)e[4] | ((uint32_t)e[5] << 8) | ((uint32_t)e[6] << 16) |
                              ((uint32_t)e[7] << 24);
        char name[17];
        memcpy(name, e + 8, 16);
        name[16] = '\0';
        if (sector > wad_size / 2048u || size > wad_size - sector * 2048u) continue;
        if (strcmp(name, "TPFONT01.DTA") == 0 && size == 1024u) *dta = wad + sector * 2048u;
        if (strcmp(name, "TPFONT01.BIN") == 0 && size >= 36u) {
            *tex = wad + sector * 2048u;
            *tex_size = size;
        }
    }
    return *dta && *tex;
}

static uint8_t *tg_read(const char *path, uint32_t *size) {
    uint32_t n = 0;
    if (!psx_mod_read_disc_file(path, NULL, 0, &n) || !n) return NULL;
    uint8_t *buf = (uint8_t *)malloc(n);
    if (buf && !psx_mod_read_disc_file(path, buf, n, size)) { free(buf); buf = NULL; }
    return buf;
}

static void tg_load(void) {
    TG.tried = 1;
    uint32_t inf_n = 0, wad_n = 0;
    uint8_t *inf = tg_read("D1/GLOBAL.INF", &inf_n);
    uint8_t *wad = inf ? tg_read("D1/GLOBAL.WAD", &wad_n) : NULL;
    const uint8_t *dta = NULL, *tex = NULL;
    uint32_t tex_n = 0;
    if (wad && tp_tag_find_font(inf, inf_n, wad, wad_n, &dta, &tex, &tex_n))
        TG.ok = tp_tag_draw(dta, tex, tex_n, tp_tag_text(), TG.px, TG_MAX_W, TG_MAX_H, &TG.w, &TG.h);
    free(wad);
    free(inf);
    if (TG.ok) tp_log(TPL_WATCH, "loading-screen tag \"%s\" (%dx%d)", TG.text, TG.w, TG.h);
    else tp_log(TPL_WATCH, "loading-screen tag: no font on the disc (D1/GLOBAL.WAD TPFONT01)");
}

void tp_tag_frame(void) {
    if (!psx_mod_game_started()) return;
    if (!TG.tried) tg_load();
    /* The callback ran since the last vblank: one more frame (two if a vblank was missed while
     * up). Any other change is not a loading screen: the count zeroed as a load starts, or
     * set by a save state or rewind. */
    const uint32_t n = tp_r32(TP_LOADSCREEN_FRAMES);
    const int up = n == TG.last + 1u || (TG.shown && n == TG.last + 2u);
    TG.last = n;
    if (up && TG.ok && !TG.shown) {
        const int dw = (int)psx_mod_display_width(), dh = (int)psx_mod_display_height();
        if (dw > TG.w + TG_RIGHT && dh > TG.h + TG_BOTTOM) {
            host_osd_set_picture_tag(TG.px, TG.w, TG.h, dw - TG_RIGHT - TG.w,
                                     dh - TG_BOTTOM - TG.h, dw, dh);
            TG.shown = 1;
            TG.frames = 0;
        }
    } else if (!up && TG.shown) {
        host_osd_set_picture_tag(NULL, 0, 0, 0, 0, 0, 0);
        TG.shown = 0;
        TG.screens++;
        tp_log(TPL_WATCH, "loading-screen tag shown %u frames (screen %u)", TG.frames, TG.screens);
    }
    if (TG.shown) TG.frames++;
}
