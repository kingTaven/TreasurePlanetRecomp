/* tp_hud.c - spread the level HUD for 16:9.
 * Each element's draw offset moves, never the panel's x: the slide animations read and write x
 * (moving it made an easing panel run away). Elements in the outer quarters (x < 128 or x > 384)
 * move the full margin, keeping their distance from the edge; the middle half spreads in
 * proportion, so centred messages stay centred. Only in normal play and in the menus over it (a race
 * shows its HUD behind the pause menu), after 5 calm frames (right after a level change the overlay
 * still holds the old panels). tools/hud_audit.py checks run logs. */
#include "tp_hud.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include <stddef.h>

#define TP_MAX_PANELS 32
#define TP_MAX_CAND   256

/* The game's own draw offsets, in the panels' order in memory: numbers in every level's start code
 * (LEVEL1 0x800D98F0). A race moves the seventh panel and adds three (LEVEL9 0x800DAC04), a boss adds
 * two (LEVEL12 0x800DAAFC). Never read from memory: a save state made at 16:9 has them moved already. */
static const struct { int n; int16_t dx[12]; } hud_sets[] = {
    {  9, { 400, 422, 160, -5, 280, 280,  50, 160, -30 } },
    { 11, { 400, 422, 160, -5, 280, 280,  50, 160, -30, 256, 404 } },        /* a boss */
    { 12, { 400, 422, 160, -5, 280, 280, 128, 160, -30, 390, 380, 30 } },    /* a race */
};
static const int16_t *tp_hud_own(int n) {
    for (size_t i = 0; i < sizeof hud_sets / sizeof hud_sets[0]; ++i) if (hud_sets[i].n == n) return hud_sets[i].dx;
    return NULL;
}

static struct { uint32_t addr, cb[3], desc; int16_t dx0; } hud[TP_MAX_PANELS];
static int hud_n = 0;
static uint32_t hud_level = 0xFFFFFFFFu;
static unsigned hud_wait = 0, hud_tries = 0;

static int tp_in_ovl(uint32_t p) { return p >= TP_OVL_LO && p < TP_OVL_HI && (p & 3u) == 0u; }
static int tp_hud_live(uint32_t c) { return tp_r32(c) == TP_MIPS_JR_RA && tp_r32(c + 4u) == TP_MIPS_NOP; }

/* Panels: +0 s16 x, +4 -> descriptor (+0x0C draw offset), callbacks at +0x0C/+0x10/+0x14. One
 * HUD's panels share their last two callbacks: a family. One of a size we don't know stays as it is.
 * A live panel's last callback is the HUD's empty routine (jr ra; nop) in the loaded overlay;
 * an earlier level's leftovers point into other code and fail that. */
static void tp_hud_scan(void) {
    static uint32_t cand[TP_MAX_CAND], trip[TP_MAX_CAND][3];
    int nc = 0;
    for (uint32_t p = TP_OVL_LO; p + 0x24u < TP_OVL_HI && nc < TP_MAX_CAND; p += 4u) {
        const uint32_t a = tp_r32(p + 0x0Cu);
        if (!tp_in_ovl(a)) continue;
        const uint32_t b = tp_r32(p + 0x10u), c = tp_r32(p + 0x14u);
        if (!tp_in_ovl(b) || !tp_in_ovl(c) || !tp_in_ovl(tp_r32(p + 0x04u))) continue;
        const int16_t x = tp_s16(p);
        if (x < -100 || x > 600) continue;
        if (!tp_hud_live(c)) continue;                           /* a leftover of an earlier level */
        cand[nc] = p; trip[nc][0] = a; trip[nc][1] = b; trip[nc][2] = c; ++nc;
    }
    hud_n = 0;
    for (int j = 0; j < nc && hud_n < TP_MAX_PANELS; ++j) {
        int fam = 0, nth = 0;
        for (int i = 0; i < nc; ++i) if (trip[i][1] == trip[j][1] && trip[i][2] == trip[j][2]) { ++fam; nth += i < j; }
        const int16_t *own = tp_hud_own(fam);
        if (!own) continue;
        const uint32_t p = cand[j], e = tp_r32(p + 0x04u);
        const int16_t x = tp_s16(p), dx = own[nth];
        hud[hud_n].addr = p;
        hud[hud_n].cb[0] = trip[j][0]; hud[hud_n].cb[1] = trip[j][1]; hud[hud_n].cb[2] = trip[j][2];
        hud[hud_n].desc = e; hud[hud_n].dx0 = dx;
        tp_log_detail(TPL_HUD, "level %u panel %08X x %d + dx %d = %d (family %08X, %d panels)", hud_level, p, x, dx, x + dx, trip[j][1], fam);
        ++hud_n;
    }
}

static int tp_hud_shift(int item, int32_t m) {
    if (item >= 384) return m;
    if (item <= 128) return -m;
    return (item - 256) * m / 255;
}
static void tp_hud_apply(int32_t m) {
    for (int i = 0; i < hud_n; ++i) {
        const int x = tp_s16(hud[i].addr);                      /* the panel's live x (it slides) */
        const int16_t want = (int16_t)(hud[i].dx0 + tp_hud_shift(x + hud[i].dx0, m));
        const uint32_t dx = hud[i].desc + TP_HUD_DESC_DX;
        if (tp_s16(dx) != want) tp_w16(dx, (uint16_t)want);
    }
}

void tp_hud_frame(int32_t m) {
    const uint32_t lvl = tp_r32(TP_LEVEL_CUR);
    if (lvl == TP_SLOT_TITLE || lvl > 24u) { hud_n = 0; hud_level = lvl; return; }   /* title / invalid */
    if (lvl != hud_level) { hud_level = lvl; hud_n = 0; hud_wait = 5u; hud_tries = 0; }
    const uint32_t state = tp_r32(TP_GAME_STATE);
    if (state != TP_STATE_PLAY && state != TP_STATE_PROMPT) { if (hud_wait < 5u) hud_wait = 5u; return; }
    if (hud_wait) { --hud_wait; return; }
    for (int i = 0; i < hud_n; ++i) {                            /* overlay replaced? (the old panels can outlive it) */
        const uint32_t p = hud[i].addr;
        if (tp_r32(p + 0x0Cu) != hud[i].cb[0] || tp_r32(p + 0x10u) != hud[i].cb[1] || tp_r32(p + 0x14u) != hud[i].cb[2]
            || !tp_hud_live(hud[i].cb[2])) {
            hud_n = 0; hud_tries = 0; break;
        }
    }
    if (hud_n == 0) {
        ++hud_tries;
        tp_hud_scan();                                           /* every frame until found */
        if (hud_n == 0 && hud_tries % 300u == 0u) tp_log_detail(TPL_HUD, "level %u still searching (%u frames)", hud_level, hud_tries);
        return;
    }
    tp_hud_apply(m);
}
