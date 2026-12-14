/* test_tag.c - the version tag on loading screens (tp_tag.c): the game's own font read from the
 * disc's D1\GLOBAL.WAD (extracted to ../../TPData/disc from the repo; skipped without it), the
 * text drawn the way the game draws it, and the tag up exactly while the loading screen's
 * callback counts frames. Expected numbers from a separate Python drawing of the same font,
 * checked by eye on all twelve loading screens (2026-12-13). */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_tag.h"
#include "mod_plugins.h"
#include <stdlib.h>
#include <string.h>

static uint8_t *slurp(const char *path, uint32_t *n) {
    uint32_t size = 0;
    if (!psx_mod_read_disc_file(path, NULL, 0, &size) || !size) return NULL;
    uint8_t *b = (uint8_t *)malloc(size);
    if (b && !psx_mod_read_disc_file(path, b, size, n)) { free(b); b = NULL; }
    return b;
}

static void count(const uint32_t *px, int n, int *opaque, int *black) {
    *opaque = *black = 0;
    for (int i = 0; i < n; ++i) {
        if (px[i] >> 24) ++*opaque;
        if (px[i] == 0xFF000000u) ++*black;
    }
}

static void frame(uint32_t loadscreen_frames) {
    tp_w32(TP_LOADSCREEN_FRAMES, loadscreen_frames);
    tp_tag_frame();
}

void test_tag(void) {
    tt_section("loading-screen tag: the game's font, and up only on loading screens");
    uint32_t inf_n = 0, wad_n = 0;
    uint8_t *inf = slurp("D1/GLOBAL.INF", &inf_n), *wad = inf ? slurp("D1/GLOBAL.WAD", &wad_n) : NULL;
    if (!wad) { tt_skip("../../TPData/disc/D1/GLOBAL.INF and GLOBAL.WAD"); free(inf); return; }

    const uint8_t *dta = NULL, *tex = NULL;
    uint32_t tex_n = 0;
    CHECK(tp_tag_find_font(inf, inf_n, wad, wad_n, &dta, &tex, &tex_n), "TPFONT01 not found in GLOBAL.WAD");
    CHECK(dta == wad + 0x5800 && tex == wad + 0x7800 && tex_n == 15396u, "TPFONT01 at %ld/%ld, %u bytes",
          (long)(dta - wad), (long)(tex - wad), tex_n);
    static uint32_t px[256 * 64];
    int w = 0, h = 0, opaque, black;
    CHECK(tp_tag_draw(dta, tex, tex_n, "TPR 0.1.4", px, 256, 64, &w, &h), "TPR 0.1.4 not drawn");
    count(px, w * h, &opaque, &black);
    CHECK(w == 94 && h == 13, "TPR 0.1.4 is %dx%d, not 94x13 (the font's empty rows cut off)", w, h);
    CHECK(opaque == 659 && black == 208, "TPR 0.1.4: %d opaque (659), %d shadow (208)", opaque, black);
    CHECK(px[0] == 0xFF945A00u, "the T's first pixel is %08X, not the font's colour 4", px[0]);
    CHECK(px[w - 1] == 0u && px[w * h - 1] == 0u, "the right corners are not see-through");
    int top = 0, bottom = 0;
    for (int x = 0; x < w; ++x) { top |= px[x] != 0u; bottom |= px[(h - 1) * w + x] != 0u; }
    CHECK(top && bottom, "an empty first or last row");
    CHECK(tp_tag_draw(dta, tex, tex_n, "TPR dev", px, 256, 64, &w, &h) && w == 78 && h == 13,
          "TPR dev is %dx%d, not 78x13", w, h);
    count(px, w * h, &opaque, &black);
    CHECK(opaque == 624 && black == 189, "TPR dev: %d opaque (624), %d shadow (189)", opaque, black);
    CHECK(!tp_tag_draw(dta, tex, tex_n, "TPR 0.1.4", px, 90, 64, &w, &h), "drawn wider than allowed");
    CHECK(!tp_tag_find_font(inf, 24, wad, wad_n, &dta, &tex, &tex_n), "found a font in one INF entry");

    /* the vblank: the tag goes up and down with the loading screen's frame count */
    fake_reset();
    tp_tag_reset();
    fake_set_display(512u, 235u);                  /* the loading screen's display (picture_tag, 2026-12-13) */
    fake_set_version("0.1.4");
    const fake_tag *t = fake_picture_tag();
    frame(0u);
    CHECK(!tp_tag_shown(), "up with no loading screen");
    CHECK(strcmp(tp_tag_text(), "TPR 0.1.4") == 0, "the text is \"%s\"", tp_tag_text());
    frame(1u);
    CHECK(tp_tag_shown() && t->on, "not up on the loading screen's first frame");
    CHECK(t->w == 94 && t->h == 13 && t->x == 512 - 4 - 94 && t->y == 235 - 1 - 13 &&
          t->disp_w == 512 && t->disp_h == 235, "placed %dx%d at %d,%d of %dx%d", t->w, t->h, t->x,
          t->y, t->disp_w, t->disp_h);
    const int sets = t->sets;
    frame(2u);
    frame(4u);                                     /* a missed vblank: still up */
    CHECK(tp_tag_shown() && t->sets == sets, "not kept up through the screen (%d sets)", t->sets - sets);
    frame(4u);                                     /* the callback is gone: the level is on */
    CHECK(!tp_tag_shown() && !t->on, "still up after the loading screen");
    CHECK(tp_tag_frames() == 3u, "shown %u frames, not 3", tp_tag_frames());
    frame(0u);                                     /* the next load starts: zeroed */
    frame(500u);                                   /* a save state or rewind sets it */
    CHECK(!tp_tag_shown(), "up on a jump of the count");
    frame(501u);
    CHECK(tp_tag_shown(), "not up when a loaded state is on a loading screen");
    frame(501u);
    fake_set_display(0u, 0u);                      /* the display not set up yet: wait */
    frame(502u);
    CHECK(!tp_tag_shown(), "up before the display is known");
    fake_set_display(512u, 235u);                  /* the loading screen's display (picture_tag, 2026-12-13) */
    frame(503u);
    CHECK(tp_tag_shown(), "not up once the display is known");
    frame(503u);
    tp_tag_reset();
    fake_set_version("");                          /* no version: a test build */
    frame(1u);
    CHECK(strcmp(tp_tag_text(), "TPR dev") == 0, "the text is \"%s\"", tp_tag_text());
    tp_tag_reset();
    free(wad);
    free(inf);
}
