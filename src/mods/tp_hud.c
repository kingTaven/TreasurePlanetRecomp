/* tp_hud.c - spread the level HUD for 16:9.
 *
 * FINDING THE PANELS. HUD panels are structs in the level overlay: +0 s16 x, +4 ->
 * descriptor (its +0x0C = the element's draw offset), callbacks at +0x0C/+0x10/+0x14.
 * One HUD's panels share their last two callbacks; a level can have more than one such
 * family (a boss fight adds the boss's panels), so every family of 3+ is spread.
 * A live panel's last callback is the HUD's empty routine (jr ra; nop) in the overlay
 * loaded now. Leftovers of an earlier level keep their old callback addresses, which
 * now point into other code, so they fail this - however many levels ago they were
 * written. (Older builds also kept a list of panels moved in the previous level; with
 * draw offsets the panels themselves never move, and the live check covers it.)
 *
 * MOVING THEM. Each element's DRAW OFFSET moves, not the panel's x: the game's slide
 * animations read and write x (moving x fed back into an easing panel and ran it
 * away), while the offset is only ever read for drawing. Elements in the outer quarters
 * of the 4:3 screen (x < 128 or x > 384) move the full margin, so they keep their
 * distance from the screen edge, like a native widescreen HUD; the middle half spreads
 * in proportion, so the top row stays balanced and centred messages stay centred.
 *
 * WHEN. Only in normal play, after 5 calm frames (right after a level change the
 * overlay area still holds the previous level's panels). Our offsets go back before
 * any rescan: they live in level data a race restart doesn't reload, and a rescan must
 * read the game's own values. tools/hud_audit.py checks every level from the logs. */
#include "tp_hud.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_widescreen.h"

#define TP_MAX_PANELS 32
#define TP_MAX_CAND   256

static struct { uint32_t addr, cb[3], desc; int16_t dx0, last_dx; } hud[TP_MAX_PANELS];
static int hud_n = 0;
static uint32_t hud_level = 0xFFFFFFFFu;
static unsigned hud_wait = 0, hud_tries = 0;

static int tp_in_ovl(uint32_t p) { return p >= TP_OVL_LO && p < TP_OVL_HI && (p & 3u) == 0u; }
static int tp_hud_live(uint32_t c) { return tp_r32(c) == TP_MIPS_JR_RA && tp_r32(c + 4u) == TP_MIPS_NOP; }

static void tp_hud_forget(void) {
    for (int i = 0; i < hud_n; ++i)                              /* our offsets back, where still ours */
        if (hud[i].last_dx != TP_WS_UNSET && tp_s16(hud[i].desc + TP_HUD_DESC_DX) == hud[i].last_dx)
            tp_w16(hud[i].desc + TP_HUD_DESC_DX, (uint16_t)hud[i].dx0);
    hud_n = 0;
}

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
        int fam = 0;
        for (int i = 0; i < nc; ++i) if (trip[i][1] == trip[j][1] && trip[i][2] == trip[j][2]) ++fam;
        if (fam < 3) continue;
        const uint32_t p = cand[j], e = tp_r32(p + 0x04u);
        const int16_t x = tp_s16(p), dx = tp_s16(e + TP_HUD_DESC_DX);
        hud[hud_n].addr = p;
        hud[hud_n].cb[0] = trip[j][0]; hud[hud_n].cb[1] = trip[j][1]; hud[hud_n].cb[2] = trip[j][2];
        hud[hud_n].desc = e; hud[hud_n].dx0 = dx;
        hud[hud_n].last_dx = TP_WS_UNSET;
        tp_log_detail(TPL_HUD, "level %u panel %08X x %d + dx %d = %d (family %08X, %d panels)", hud_level, p, x, dx, x + dx, trip[j][1], fam);
        ++hud_n;
    }
    if (hud_n < 3) hud_n = 0;                                    /* not a HUD yet: keep searching */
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
        tp_ws_field(hud[i].desc + TP_HUD_DESC_DX, hud[i].dx0, want, &hud[i].last_dx);
    }
}

void tp_hud_frame(int32_t m) {
    const uint32_t lvl = tp_r32(TP_LEVEL_CUR);
    if (lvl == TP_SLOT_TITLE || lvl > 24u) { tp_hud_forget(); hud_level = lvl; return; }   /* title / invalid */
    if (lvl != hud_level) { hud_level = lvl; tp_hud_forget(); hud_wait = 5u; hud_tries = 0; }
    if (tp_r32(TP_GAME_STATE) != TP_STATE_PLAY) { if (hud_wait < 5u) hud_wait = 5u; return; }
    if (hud_wait) { --hud_wait; return; }
    for (int i = 0; i < hud_n; ++i) {                            /* overlay replaced? */
        const uint32_t p = hud[i].addr;
        if (tp_r32(p + 0x0Cu) != hud[i].cb[0] || tp_r32(p + 0x10u) != hud[i].cb[1] || tp_r32(p + 0x14u) != hud[i].cb[2]) {
            tp_hud_forget(); hud_tries = 0; break;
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
