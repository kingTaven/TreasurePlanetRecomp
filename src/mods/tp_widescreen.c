/* tp_widescreen.c - the widescreen setting and every adjustment that follows it.
 *
 * Activation: the window opens 16:9 (so switching never squeezes it) with the world
 * classifier on; the setting picks 16:9 or 4:3 pillarboxed inside it.
 * Every frame each adjustment is a function of the live margin m
 * (psx_mod_widescreen_x_margin: 85 at 16:9, 0 at 4:3) and writes stock + f(m), so
 * m = 0 puts the stock value back and the mode can change while the game runs:
 *   - the level HUD (tp_hud.c);
 *   - debug text: font x and the 2D clip;
 *   - title menus: the label clip, FRONTEND code immediates (menu rest positions,
 *     button prompts) as runtime code writes, and anchors of menus already built;
 *   - in-game prompts: menu, confirm and option-page margins and text clips.
 * Culling, letterbox and dims are mode-neutral build-time patches in game.toml. */
#include "tp_widescreen.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_hud.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "host_osd.h"
#include <stdio.h>

/* Framework (main.cpp): live display-aspect switch, the one the debug server uses. */
int psx_debug_display_aspect(int num, int den, int adaptive);

static int tp_world_scene(void) { return psx_mod_game_started(); }

/* -------------------------------------------------------------------- setting -- */
#define TP_SETTINGS_FILE "tp_settings.ini"
static int ws_on = 0;            /* the setting */
static int ws_applied = -1;      /* what the display is set to; -1 = not yet */

static void tp_settings_path(char *out, size_t n) { snprintf(out, n, "%s%s", tp_exe_dir(), TP_SETTINGS_FILE); }

static void tp_settings_load(void) {
    char path[1024], line[128];
    tp_settings_path(path, sizeof path);
    FILE *f = tp_fopen(path, "r");
    if (!f) return;                                   /* no file yet: defaults */
    while (fgets(line, sizeof line, f)) {
        int v;
        if (sscanf(line, " widescreen = %d", &v) == 1) ws_on = v ? 1 : 0;
    }
    fclose(f);
}
/* Whole or not at all: written to tp_settings.ini.tmp, then put in place in one step (tp_replace_file). Written
 * over in place, a crash or a full drive mid-write left an empty file. 1 if saved. */
static int tp_settings_save(void) {
    char path[1024], tmp[1040];
    tp_settings_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = tp_fopen(tmp, "w");
    if (!f) { tp_log(TPL_WIDE, "could not write %s", tmp); return 0; }
    fprintf(f, "# Treasure Planet Recompiled settings (written by the game)\n");
    fprintf(f, "widescreen = %d\n", ws_on);
    int ok = !ferror(f) && fflush(f) == 0;
    ok = fclose(f) == 0 && ok;
    ok = ok && tp_replace_file(tmp, path);
    if (!ok) {
        tp_remove(tmp);
        tp_log(TPL_WIDE, "could not save %s (drive full or folder not writable?); the old file is kept", path);
    }
    return ok;
}

static void tp_ws_apply(int on) {
    if (!psx_debug_display_aspect(on ? 16 : 4, on ? 9 : 3, 0)) { tp_log(TPL_WIDE, "aspect switch rejected"); return; }
    ws_applied = on;
    tp_log(TPL_WIDE, "display %s", on ? "16:9" : "4:3");
}

int tp_widescreen_get(void) { return ws_on; }
void tp_widescreen_set(int on) {
    on = on ? 1 : 0;
    if (on == ws_on) return;
    ws_on = on;
    const int saved = tp_settings_save();
    if (ws_applied >= 0) tp_ws_apply(on);             /* before game start the boot check applies it */
    if (saved) host_osd_push(on ? "Widescreen: On" : "Widescreen: Off", 1500);
    else host_osd_push(on ? "Widescreen: On (could not be saved)" : "Widescreen: Off (could not be saved)", 3000);
}

void tp_widescreen_activate(void) {
    tp_settings_load();
    (void)psx_mod_set_fixed_display_aspect(16u, 9u);  /* window shape only */
    psx_mod_set_world_scene_predicate(tp_world_scene);
    tp_log(TPL_WIDE, "setting widescreen = %d", ws_on);
}

void tp_ws_field(uint32_t addr, int16_t stock, int16_t want, int16_t *prev) {
    const int16_t v = tp_s16(addr);
    if ((v == stock || v == *prev) && v != want) tp_w16(addr, (uint16_t)want);
    *prev = want;
}

/* ----------------------------------------------------------------- debug text -- */
static void tp_ws_debugtext(int32_t m) {
    static int16_t cx = TP_WS_UNSET, cw = TP_WS_UNSET, fx = TP_WS_UNSET;
    tp_ws_field(TP_CLIP2D,      0,   (int16_t)-m,            &cx);
    tp_ws_field(TP_CLIP2D + 4u, 512, (int16_t)(512 + 2 * m), &cw);
    const uint32_t h = tp_r32(TP_OPT_DEBUG_INFO);
    const int on = tp_is_ram(h) && tp_r32(h + TP_OPT_VALUE) == 1u;
    tp_ws_field(TP_DBG_FONT_X, 20, (int16_t)(on ? 20 - m : 20), &fx);
}

/* --------------------------------------------------------------- title menus --
 * Menu draw 0x800DB4EC: boxes, labels and Silver's laser all derive from the active
 * menu's anchor (8 anchors of 0x1C bytes; the 9th slot is the label clip). The anchor
 * initializer 0x800E0968 runs each time a menu is built and stores, as words, with
 * h = max(width, 150) / 2: +0 x (slides between the rests), +4 width, +8 -h,
 * +0x0C h + 512 off-screen right (immediate at 0x800E09A0), +0x10 h + 50 left rest
 * (0x800E099C), +0x14 462 - h right rest (0x800E09A8), +0x18 state.
 * The code writes make newly built menus come out right; tp_title_anchors fixes menus
 * built under a different margin (open while the mode changes, or built at boot). */
static const struct { uint32_t addr; uint16_t op; int16_t stock; int8_t dir; } ws_fe_imm[] = {
    { 0x800E099Cu, 0x24A3, 0x0032, -1 },   /* addiu v1,a1,50     left rest          */
    { 0x800E09A0u, 0x24A4, 0x0200, +1 },   /* addiu a0,a1,512    off-screen right   */
    { 0x800E09A8u, 0x2402, 0x01CE, +1 },   /* addiu v0,zero,462  right rest         */
    { 0x800E0918u, 0x2402, 0x0020, -1 },   /* addiu v0,zero,32   Select x           */
    { 0x800E0924u, 0x2403, 0x0022, -1 },   /* addiu v1,zero,34   Select shadow x    */
    { 0x800E0884u, 0x2402, 0x01E0, +1 },   /* addiu v0,zero,480  Cancel right edge  */
    { 0x800DC25Cu, 0x2402, 0x0020, -1 },   /* L/R : Select x (toggles, sliders)     */
    { 0x800DC268u, 0x2402, 0x0022, -1 },   /* L/R : Select shadow                   */
    { 0x800DF430u, 0x2402, 0x0020, -1 },   /* third prompt set: Select x            */
    { 0x800DF438u, 0x2402, 0x0022, -1 },   /*   Select shadow                       */
    { 0x800DF4A0u, 0x2402, 0x01E0, +1 },   /*   Cancel right edge                   */
};
#define WS_FE_IMM_N ((int)(sizeof ws_fe_imm / sizeof ws_fe_imm[0]))

static int32_t tp_abs(int32_t v) { return v < 0 ? -v : v; }

static void tp_title_anchors(int32_t m) {
    for (uint32_t i = 0; i < TP_FE_ANCHOR_N; ++i) {
        const uint32_t a = TP_FE_ANCHORS + i * TP_FE_ANCHOR_SIZE;
        const int32_t w = (int32_t)tp_r32(a + 0x04u), h = -(int32_t)tp_r32(a + 0x08u);
        if (w < 150 || w > 640 || h != w / 2) continue;           /* not built yet */
        const int32_t off = (int32_t)tp_r32(a + 0x0Cu), lft = (int32_t)tp_r32(a + 0x10u), rgt = (int32_t)tp_r32(a + 0x14u);
        const int32_t d = h + 50 - lft;                           /* the margin it was built with */
        if (d < 0 || d > 200 || off != h + 512 + d || rgt != 462 - h + d || d == m) continue;
        const int32_t delta = m - d, x = (int32_t)tp_r32(a);
        const int32_t dl = tp_abs(x - lft), dr = tp_abs(x - rgt), doff = tp_abs(x - off);
        const int32_t nx = x + ((dl <= dr && dl <= doff) ? -delta : delta);   /* x moves with its nearest rest */
        tp_w32(a + 0x0Cu, (uint32_t)(off + delta));
        tp_w32(a + 0x10u, (uint32_t)(lft - delta));
        tp_w32(a + 0x14u, (uint32_t)(rgt + delta));
        tp_w32(a, (uint32_t)nx);
        tp_log_detail(TPL_WIDE, "anchor %u margin %d -> %d, x %d -> %d", i, (int)d, (int)m, (int)x, (int)nx);
    }
}

static void tp_title_widescreen(int32_t m) {
    if (tp_r32(TP_FE_ITEM(4) + 8u) != TP_FE_NEWGAME_HND) return;  /* FRONTEND not loaded */
    static int16_t lx = TP_WS_UNSET, lw = TP_WS_UNSET;
    tp_ws_field(TP_FE_LABEL_CLIP,      0,   (int16_t)-m,            &lx);
    tp_ws_field(TP_FE_LABEL_CLIP + 4u, 512, (int16_t)(512 + 2 * m), &lw);
    static int16_t last[WS_FE_IMM_N];
    static int init = 0;
    if (!init) { for (int i = 0; i < WS_FE_IMM_N; ++i) last[i] = TP_WS_UNSET; init = 1; }
    for (int i = 0; i < WS_FE_IMM_N; ++i) {
        const uint32_t w = tp_r32(ws_fe_imm[i].addr);
        const int16_t cur = (int16_t)(w & 0xFFFFu);
        if ((w >> 16) != ws_fe_imm[i].op) continue;               /* not this code */
        if (cur != ws_fe_imm[i].stock && cur != last[i]) continue;  /* not ours to touch */
        const int16_t want = (int16_t)(ws_fe_imm[i].stock + ws_fe_imm[i].dir * m);
        if (cur != want) psx_mod_write_code_word(ws_fe_imm[i].addr, (w & 0xFFFF0000u) | (uint16_t)want);   /* only on change: it invalidates native code */
        last[i] = want;
    }
    tp_title_anchors(m);
}

/* ------------------------------------------------------------ in-game prompts --
 * Two drawers place "X : Select" / "Triangle : Cancel":
 *  1. the menu renderer 0x8006CC2C and confirm dialog 0x8006E15C, from the menu clip
 *     rect (game.toml patches ws-mprompt-* / ws-cprompt-*): we widen that clip;
 *  2. the option-page callback 0x8006E944, at margins A/B (ws-prompt-* make those reads
 *     signed): each becomes stock - reveal.
 * Both draw through the in-game text clip, which culls characters outside it, so the
 * full-screen form {0, 512} is widened too. m = 0 restores every value. */
typedef struct { int have; int16_t stock, written; } tp_margin_t;
static void tp_ws_margin(uint32_t addr, tp_margin_t *s, int32_t m) {   /* stock - m; re-learns stock if the game writes */
    const int16_t v = tp_s16(addr);
    if (!s->have || v != s->written) { s->stock = v; s->have = 1; }
    const int16_t target = (int16_t)(s->stock - m);
    if (v != target) tp_w16(addr, (uint16_t)target);
    s->written = target;
}
static void tp_ws_prompts(int32_t m) {
    static tp_margin_t ma, mb;
    tp_ws_margin(TP_PROMPT_MARGIN_A, &ma, m);
    tp_ws_margin(TP_PROMPT_MARGIN_B, &mb, m);
    /* full-screen clip {0, 512}: x and w together (the game briefly changes x alone) */
    static int16_t fs_x = TP_WS_UNSET, fs_w = TP_WS_UNSET;
    const int16_t x = tp_s16(TP_INGAME_CLIP), w = tp_s16(TP_INGAME_CLIP + 4u);
    const int16_t nx = (int16_t)-m, nw = (int16_t)(512 + 2 * m);
    if (((x == 0 && w == 512) || (x == fs_x && w == fs_w)) && (x != nx || w != nw)) {
        tp_w16(TP_INGAME_CLIP, (uint16_t)nx);
        tp_w16(TP_INGAME_CLIP + 4u, (uint16_t)nw);
    }
    fs_x = nx; fs_w = nw;
    /* menu panel clip {30, 20, 452, 200} (builder 0x8006B530): x and w independently */
    static int16_t mc_x = TP_WS_UNSET, mc_w = TP_WS_UNSET;
    tp_ws_field(TP_INGAME_CLIP,      30,  (int16_t)(30 - m),      &mc_x);
    tp_ws_field(TP_INGAME_CLIP + 4u, 452, (int16_t)(452 + 2 * m), &mc_w);
}

/* ------------------------------------------------- Options menus: Widescreen --
 * Title and in-game menus share one item format: 0x1C-byte records, word 0 =
 * flags << 16 | index. Flags: 0x0001 slider, 0x0002 back, 0x0004 submenu, 0x0008
 * toggle, 0x8000 handler (+0x08); 0x0010/0x0020/0x0080 cursor state. A toggle's value
 * is byte 1 of +0x14. The two menus encode On/Off oppositely: in-game (0x8006BE88)
 * 0 = "On"; title (0x800DA684) 0 = "Off". "Screen Setup" (CRT position, no use in the
 * recomp) becomes "Widescreen" in both. */
typedef struct { uint32_t item, index, handler; int invert, last; } tp_opt_t;
static tp_opt_t ws_opts[2] = {
    { TP_OPTS_TITLE_ITEM,  9u, TP_OPTS_TITLE_HND, 0, -1 },
    { TP_OPTS_GAME_ITEM,  16u, TP_OPTS_GAME_HND,  1, -1 },
};
static uint32_t tp_opt_encode(const tp_opt_t *o, int on) { return (uint32_t)(o->invert ? !on : on); }

static void tp_opt_label(uint32_t p) {                     /* rewrite the label, only if it still reads "Screen Setup" */
    static const char stock[] = "Screen Setup", mine[] = "Widescreen";
    if (!tp_is_ram(p)) return;
    for (uint32_t i = 0; i < sizeof stock; ++i) if (tp_r8(p + i) != (uint8_t)stock[i]) return;
    for (uint32_t i = 0; i < sizeof stock; ++i) tp_w8(p + i, i < sizeof mine ? (uint8_t)mine[i] : 0u);
}
static void tp_opt_sync(tp_opt_t *o) {
    const uint32_t w0 = tp_r32(o->item);
    if ((w0 & 0xFFFFu) != o->index) return;                  /* not this record */
    const uint32_t flags = w0 >> 16, hnd = tp_r32(o->item + 0x08u);
    if (hnd == o->handler && (flags & 0x8000u)) {            /* stock Screen Setup: install */
        tp_opt_label(tp_r32(o->item + 0x0Cu));
        tp_w32(o->item, (((flags & 0x00F0u) | 0x0008u) << 16) | o->index);
        tp_w32(o->item + 0x08u, 0u);
        tp_w32(o->item + 0x14u, tp_opt_encode(o, ws_on) << 8);
        o->last = ws_on;
        tp_log(TPL_WIDE, "option installed at %08X (%s)", o->item, ws_on ? "On" : "Off");
        return;
    }
    if ((flags & 0xFF0Fu) != 0x0008u || hnd != 0u) return;   /* not our toggle */
    const uint32_t v14 = tp_r32(o->item + 0x14u);
    int on = ((v14 >> 8) & 0xFFu) ? 1 : 0;
    if (o->invert) on = !on;
    if (o->last < 0) o->last = on;
    if (on != o->last) {                                     /* the player flipped it */
        o->last = on;
        tp_log(TPL_WIDE, "option toggled at %08X -> %s", o->item, on ? "On" : "Off");
        tp_widescreen_set(on);
    } else if (on != ws_on) {                                /* changed elsewhere */
        tp_w32(o->item + 0x14u, (v14 & 0xFFFF00FFu) | (tp_opt_encode(o, ws_on) << 8));
        o->last = ws_on;
    }
}
static void tp_options_sync(void) {
    if (tp_r32(TP_LEVEL_CUR) == TP_SLOT_TITLE && tp_r32(TP_FE_ITEM(4) + 8u) == TP_FE_NEWGAME_HND) tp_opt_sync(&ws_opts[0]);
    tp_opt_sync(&ws_opts[1]);                                /* EXE data, signature-gated */
}

/* -------------------------------------------------------------- every frame -- */
void tp_widescreen_frame(void) {
    if (!psx_mod_game_started()) return;                     /* BIOS boot: RAM not ours yet */
    if (ws_applied < 0) tp_ws_apply(ws_on);                  /* first frame: before widescreen engages */
    static tp_edge f12;
    if (tp_key_pressed(TP_KEY_F12, &f12)) tp_widescreen_set(!ws_on);
    tp_options_sync();
    int32_t m = psx_mod_widescreen_x_margin();
    if (m < 0) m = 0;
    static int32_t last_m = -1;
    if (m != last_m) { tp_log_detail(TPL_WIDE, "margin %d", (int)m); last_m = m; }
    tp_ws_debugtext(m);
    tp_ws_prompts(m);
    if (tp_r32(TP_LEVEL_CUR) == TP_SLOT_TITLE) tp_title_widescreen(m);
    tp_hud_frame(m);
}
