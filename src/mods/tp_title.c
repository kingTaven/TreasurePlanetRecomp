/* tp_title.c - title-screen extras.
 *
 * Items are 0x1C-byte records in a pool; menus hold first/last/selected indices.
 * The Start submenu moves to items 52+ (Start New Game [, Warp to ...], Load Game, Return),
 * the first records past the end of FRONTEND.BIN (TP_FE_BIN_END: item 51 overlaps its last
 * variables); the freed stock slot 4 becomes "Quit to Desktop" and the main menu grows from
 * 0..3 to 0..4. Our text lives in our own spare memory past the items, never in a game
 * record. Re-installed every time the frontend rebuilds its menus: on each load, and in
 * place when an attract demo is cancelled during its fade (0x800E0CD8, which rebuilds the
 * Start items' fields but not their +0x04 and +0x18).
 * 2026-12-06: until 0.1.1 the items started at 51, and the Load Game screen's counter and
 * icon angle ran through Start New Game's record (its handler: picking it after Load Game
 * jumped into the middle of FRONTEND code), and the Quit text went into Return's record.
 * Warp: Left/Right on "Warp to ..." picks a level (the option sets where the picker
 * starts); when New Game runs from that item, the next level slot is redirected.
 * Picking an attract demo holds the game's "demo playing" flag off, so it is playable. */
#include "tp_title.h"
#include "tp_customlevels.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "mod_plugins.h"
#include <stdio.h>
#include <stdlib.h>

#define TT_FIRST       52u          /* first free item index (TP_FE_ITEM(52) = TP_FE_BIN_END + 0x10) */
#define TT_WARP_ITEM   53u
#define TT_LAST_MAX    55u          /* the last item used, with Warp on */
#define TT_QUIT_ITEM   4u           /* stock slot freed by moving the Start submenu */
#define TT_LABEL_MAX   24u
#define TT_QUIT_MAX    20u
_Static_assert(TP_FE_ITEM(TT_FIRST) >= TP_FE_BIN_END, "our items must be past FRONTEND.BIN");
_Static_assert(TP_FE_ITEM(TT_LAST_MAX + 1u) <= TP_FE_FREE_ARRAYS, "the anim arrays must be past our items");
_Static_assert(TP_FE_FREE_ARRAYS + 2u * (TT_LAST_MAX + 1u) + (TT_LAST_MAX + 1u) <= TP_FE_FREE_LABEL, "arrays fit");
_Static_assert(TP_FE_FREE_LABEL + TT_LABEL_MAX <= TP_FE_QUIT_LABEL, "the Warp label fits");
_Static_assert(TP_FE_QUIT_LABEL + TT_QUIT_MAX <= TP_FE_FREE_END && TP_FE_FREE_END <= TP_HEAP_BASE, "below the heap");

static const struct { uint32_t slot; const char *name; } tt_levels[] = {
    {5, "Level 1"}, {6, "Level 2"}, {7, "Level 3"}, {8, "Level 4"}, {9, "Level 5"}, {10, "Level 6"},
    {11, "Level 7"}, {12, "Level 8"}, {13, "Level 9"}, {14, "Level 10"}, {15, "Level 11"}, {16, "Level 12"},
    {17, "Level 13"}, {18, "Level 14"}, {1, "Hub"}, {2, "Demo 1"}, {3, "Demo 2"}, {4, "Demo 3"}, {19, "Credits"},
};
#define TT_NLEVELS ((int)(sizeof tt_levels / sizeof tt_levels[0]))
/* the picker cycles through the stock slots, then the custom levels (tp_customlevels.c) */
static int tt_count(void) { return TT_NLEVELS + tp_custom_count(); }
static const char *tt_name(int i) { return i < TT_NLEVELS ? tt_levels[i].name : tp_custom_label(i - TT_NLEVELS); }

static struct {
    int warp_on;                  /* Start Level feature */
    int sel;                      /* picker position */
    int install_refused, fe_patched, quit_sent;
    uint16_t prev_btn;
    uint32_t prev_ng_flag;
    uint32_t redirect_target;     /* 0 = none */
    int in_demo;
    unsigned demo_clears;
} tt;

/* FRONTEND code changes Quit to Desktop depends on, applied as runtime code writes each
 * time the title loads. Each word must be stock, already patched (the Start Level
 * feature's identical file patches, mods/preloaded/.../treasureplanet.debug manifest) or
 * the arrays' old place (0.1.0-0.1.1: 0x800E3F74 / 0x800E3FE2, 55 items, a file patch of an
 * older debug package); anything else and nothing is touched. */
static const uint32_t tt_fe_code[][4] = {   /* address, stock, new, old */
    /* per-item anim arrays relocated past our items, sized for 56 (laser on items 52+) */
    {0x800D9624u,0x24453DC8u,0x24453F90u,0x24453F74u},{0x800D962Cu,0x24643C84u,0x24644000u,0x24643FE2u},
    {0x800D96A4u,0x28C2001Au,0x28C20038u,0x28C20037u},{0x800DB7A4u,0x24423C84u,0x24424000u,0x24423FE2u},
    {0x800DBAA8u,0x25083C84u,0x25084000u,0x25083FE2u},{0x800DBAB4u,0x24423DC8u,0x24423F90u,0x24423F74u},
    {0x800DD9BCu,0x24423DC8u,0x24423F90u,0x24423F74u},
    /* Silver's menu pose: clamp the box index before the change check (5th box) */
    {0x800E0F40u,0x10850016u,0x00054082u,0},{0x800E0F44u,0x00000000u,0x00A82823u,0},
    {0x800E0F48u,0x84C20012u,0x10850014u,0},{0x800E0F4Cu,0x00000000u,0x84C20012u,0},
    {0x800E0F50u,0x14400012u,0x3C035555u,0},{0x800E0F54u,0x3C035555u,0x14400011u,0},
    {0x800E0F58u,0x34635556u,0x34635556u,0},{0x800E0F5Cu,0x00052300u,0x00052300u,0},
    {0x800E0F60u,0x00830018u,0x00830018u,0},{0x800E0F64u,0x3C06800Eu,0x3C06800Eu,0},
    {0x800E0F68u,0x3C02800Eu,0xA4E53784u,0},{0x800E0F6Cu,0xA4E53784u,0x94C53782u,0},
    {0x800E0F70u,0x94C53782u,0x000427C3u,0},{0x800E0F74u,0x000427C3u,0xA4C53780u,0},
    {0x800E0F78u,0xA4453780u,0x00001810u,0},{0x800E0F7Cu,0x00001810u,0x00641823u,0},
    {0x800E0F80u,0x00641823u,0x000310C0u,0},{0x800E0F84u,0x00031C00u,0x00431023u,0},
    {0x800E0F88u,0x00031C03u,0x000212C3u,0},{0x800E0F8Cu,0x000310C0u,0xA4C23782u,0},
    {0x800E0F90u,0x00431023u,0x00000000u,0},{0x800E0F94u,0x000212C3u,0x00000000u,0},
    {0x800E0F98u,0xA4C23782u,0x00000000u,0},
};

static void tt_apply_frontend_code(void) {
    if (tt.fe_patched) return;
    const int n = (int)(sizeof tt_fe_code / sizeof tt_fe_code[0]);
    for (int i = 0; i < n; ++i) {
        const uint32_t cur = tp_r32(tt_fe_code[i][0]);
        if (cur != tt_fe_code[i][1] && cur != tt_fe_code[i][2] && !(tt_fe_code[i][3] && cur == tt_fe_code[i][3])) {
            tt.fe_patched = -1;
            tp_log(TPL_DEBUG, "FRONTEND code at %08X unexpected (%08X), title menu extras skipped", tt_fe_code[i][0], cur);
            return;
        }
    }
    for (int i = 0; i < n; ++i)
        if (tp_r32(tt_fe_code[i][0]) != tt_fe_code[i][2]) psx_mod_write_code_word(tt_fe_code[i][0], tt_fe_code[i][2]);
    tt.fe_patched = 1;
}

static void tt_copy_item(uint32_t dst, uint32_t src) { tp_copy_words(dst, src, TP_FE_ITEM_SIZE); }
static void tt_write_label(void) {
    char buf[TT_LABEL_MAX];
    snprintf(buf, sizeof buf, "Warp to %s", tt_name(tt.sel));
    tp_write_string(TP_FE_FREE_LABEL, buf, TT_LABEL_MAX);
}
static void tt_install(void) {
    const uint32_t srange = tp_r32(TP_FE_MENU_START + 0x0Cu);         /* first | last << 8 | sel << 16 */
    if ((srange & 0xFFFFu) != 0x0604u) return;                         /* stock 4..6: not installed yet */
    const uint32_t id4 = tp_r16(TP_FE_ITEM(4)), id5 = tp_r16(TP_FE_ITEM(5)), id6 = tp_r16(TP_FE_ITEM(6));
    if (id4 != 4u || id5 != 5u || id6 != 6u) {                         /* not the game's Start items: copying */
        if (!tt.install_refused) {                                     /* them would spread whatever they hold */
            tt.install_refused = 1;
            tp_log(TPL_DEBUG, "title Start items not the game's (ids %X %X %X), title menu extras not installed", id4, id5, id6);
        }
        return;
    }
    uint32_t n = TT_FIRST;
    tt_copy_item(TP_FE_ITEM(n++), TP_FE_ITEM(4));                      /* Start New Game */
    if (tt.warp_on) {
        tt_copy_item(TP_FE_ITEM(n), TP_FE_ITEM(4));                    /* Warp to ... (same handler) */
        tp_w32(TP_FE_ITEM(n) + 0x0Cu, TP_FE_FREE_LABEL);
        tp_w32(TP_FE_ITEM(n) + 0x10u, 0u);
        ++n;
        tt_write_label();
    }
    tt_copy_item(TP_FE_ITEM(n++), TP_FE_ITEM(5));                      /* Load Game */
    tt_copy_item(TP_FE_ITEM(n++), TP_FE_ITEM(6));                      /* Return */
    tp_fill_words(TP_FE_FREE_ARRAYS, 0u, TP_FE_FREE_LABEL - TP_FE_FREE_ARRAYS);   /* anim arrays */
    tp_w32(TP_FE_MENU_START + 0x0Cu, (srange & 0xFF000000u) | TT_FIRST | ((n - 1u) << 8) | (TT_FIRST << 16));
    const uint32_t mrange = tp_r32(TP_FE_MENU_MAIN + 0x0Cu);
    if ((mrange & 0xFFFFu) == 0x0300u) {                               /* stock main menu 0..3: add Quit */
        tp_write_string(TP_FE_QUIT_LABEL, "Quit to Desktop", TT_QUIT_MAX);
        tp_w16(TP_FE_ITEM(TT_QUIT_ITEM) + 0u, 0x007Fu);                /* unknown id: the handler just logs */
        tp_w32(TP_FE_ITEM(TT_QUIT_ITEM) + 0x04u, 0u);
        tp_w32(TP_FE_ITEM(TT_QUIT_ITEM) + 0x0Cu, TP_FE_QUIT_LABEL);
        tp_w32(TP_FE_ITEM(TT_QUIT_ITEM) + 0x10u, 0u);
        tp_w32(TP_FE_ITEM(TT_QUIT_ITEM) + 0x18u, 0u);
        tp_w32(TP_FE_MENU_MAIN + 0x0Cu, (mrange & 0xFFFF00FFu) | (TT_QUIT_ITEM << 8));
    }
    tp_log(TPL_DEBUG, "title menu extras installed (warp %d, quit 1)", tt.warp_on);
}

static void tt_menu(void) {
    if (tp_r32(TP_FE_ITEM(4) + 8u) != TP_FE_NEWGAME_HND) { tt.install_refused = 0; tt.fe_patched = 0; return; }   /* FRONTEND not loaded */
    tt_apply_frontend_code();
    if (tt.fe_patched < 0) return;
    tt_install();
    const uint16_t down = (uint16_t)~tp_r16(TP_PAD_RAW), edge = down & (uint16_t)~tt.prev_btn;
    tt.prev_btn = down;
    const uint32_t cm = tp_r32(TP_MENU_PAGE);
    const uint32_t sel = tp_is_ram(cm) ? tp_r8(cm + 0x0Eu) : 0xFFu;
    if (tt.warp_on && cm == TP_FE_MENU_START && sel == TT_WARP_ITEM) {
        if (edge & TP_BTN_RIGHT) { tt.sel = (tt.sel + 1) % tt_count(); tt_write_label(); }
        if (edge & TP_BTN_LEFT)  { tt.sel = (tt.sel + tt_count() - 1) % tt_count(); tt_write_label(); }
    }
    if (!tt.quit_sent && cm == TP_FE_MENU_MAIN && sel == TT_QUIT_ITEM && (edge & TP_BTN_CROSS)) {
        tt.quit_sent = 1;
        tp_log(TPL_DEBUG, "Quit to Desktop");
        tp_request_quit();
    }
}

void tp_title_warp_activate(void) {
    char buf[16];
    uint32_t start = TP_SLOT_LEVEL1;
    tt.warp_on = 1;
    if (psx_mod_option_value("treasureplanet.debug", "start-level", "level", buf, sizeof buf)) start = (uint32_t)atoi(buf);
    tt.sel = 0;
    for (int i = 0; i < TT_NLEVELS; ++i) if (tt_levels[i].slot == start) tt.sel = i;
    tp_log(TPL_DEBUG, "warp picker starts at %s", tt_name(tt.sel));
}

void tp_title_frame(void) {
    const uint32_t cur = tp_r32(TP_LEVEL_CUR);
    if (cur == TP_SLOT_TITLE) {
        tt_menu();
        const uint32_t ng = tp_r8(TP_FE_NEWGAME_FLAG);               /* the New Game handler just ran */
        if (tt.warp_on && ng && !tt.prev_ng_flag) {
            const uint32_t cm = tp_r32(TP_MENU_PAGE);
            const int warp = cm == TP_FE_MENU_START && tp_r8(cm + 0x0Eu) == TT_WARP_ITEM;
            uint32_t target = 0u;
            if (warp && tt.sel >= TT_NLEVELS) target = tp_custom_prepare(tt.sel - TT_NLEVELS);   /* its host slot */
            else if (warp) { tp_custom_release(); target = tt_levels[tt.sel].slot; }
            if (target && target != TP_SLOT_LEVEL1) {
                tt.redirect_target = target;
                tp_w32(TP_LEVEL_NEXT, tt.redirect_target);
                tp_log(TPL_DEBUG, "Warp -> %s (slot %u)", tt_name(tt.sel), tt.redirect_target);
            }
        }
        tt.prev_ng_flag = ng;
        tt.in_demo = 0;
    } else {
        tt.prev_ng_flag = 0;
    }
    if (tt.redirect_target && cur == tt.redirect_target) {
        tt.redirect_target = 0;
        tt.in_demo = cur >= TP_SLOT_DEMO1 && cur < TP_SLOT_LEVEL1;
    }
    if (tt.in_demo && tp_r32(TP_DEMO_ACTIVE) != 0u) {
        tp_w32(TP_DEMO_ACTIVE, 0u);
        if (tt.demo_clears++ < 3u) tp_log(TPL_DEBUG, "cleared demo-playing flag");
    }
}
