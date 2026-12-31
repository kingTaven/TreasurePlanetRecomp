/* tp_widescreen.c - the widescreen setting and every adjustment that follows it.
 * The window is always 16:9 (switching never squeezes it); the setting picks 16:9 or 4:3
 * pillarboxed inside it. Each frame every adjustment writes stock + f(m), m the live margin
 * (psx_mod_widescreen_x_margin: 85 at 16:9, 0 at 4:3), so m = 0 restores stock and the mode can
 * change while the game runs. What a value is set for is read from the game's memory, never kept here:
 * a save state (or a rewind) brings values set for the shape it was saved in.
 * Culling, letterbox and dims are mode-neutral patches in game.toml. */
#include "tp_widescreen.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_hud.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "ws_feedback_rect.h"
#include "gpu_render.h"
#include "host_osd.h"
#include <stdio.h>

/* Framework (main.cpp): live display-aspect switch. */
int psx_debug_display_aspect(int num, int den, int adaptive);

static int tp_world_scene(void) { return psx_mod_game_started(); }

/* -------------------------------------------------------------------- setting -- */
#define TP_SETTINGS_FILE "tp_settings.ini"
static int ws_on = 0;            /* the setting */
enum { SHAPE_4_3, SHAPE_16_9, SHAPE_16_10, SHAPE_21_9, SHAPES };
/* 16:10: Steam Deck, many laptops. 21:9 is 64:27, the shape such a screen of 2560 x 1080 has */
static const struct { int wide, high; const char *name; } shapes[SHAPES] = {{4, 3, "4:3"}, {16, 9, "16:9"}, {16, 10, "16:10"}, {64, 27, "21:9"}};
static int ws_shape = SHAPE_16_9; /* its shape when it is on */
static int shape(int on) { return on ? ws_shape : SHAPE_4_3; }
static int ws_applied = -1;      /* what the display is set to; -1 = not yet */
#define MENU_HINTS 3
static int autosave = 1;         /* the start of every level is kept by itself (tp_autosave.c) */
static int exact_speed = 0;      /* the PlayStation's own speed on a 60 Hz screen too */
static int menu_hints = 0;       /* how often the title told about the settings menu */

static void tp_settings_path(char *out, size_t n) { snprintf(out, n, "%s%s", tp_exe_dir(), TP_SETTINGS_FILE); }

static void tp_settings_load(void) {
    char path[1024], line[128];
    tp_settings_path(path, sizeof path);
    FILE *f = tp_fopen(path, "r");
    if (!f) return;                                   /* no file yet: defaults */
    while (fgets(line, sizeof line, f)) {
        int v, high;
        if (sscanf(line, " widescreen = %d", &v) == 1) ws_on = v ? 1 : 0;
        if (sscanf(line, " widescreen_shape = %d:%d", &v, &high) == 2) ws_shape = v == 21 ? SHAPE_21_9 : high == 10 ? SHAPE_16_10 : SHAPE_16_9;
        if (sscanf(line, " exact_speed = %d", &v) == 1) exact_speed = v ? 1 : 0;
        if (sscanf(line, " autosave = %d", &v) == 1) autosave = v ? 1 : 0;
        if (sscanf(line, " menu_hints = %d", &v) == 1) menu_hints = v;
    }
    fclose(f);
}
/* Written to a .tmp file, then swapped in whole: a crash or a full drive mid-write can't leave
 * an empty file. 1 if saved. */
static int tp_settings_save(void) {
    char path[1024], tmp[1040];
    tp_settings_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = tp_fopen(tmp, "w");
    if (!f) { tp_log(TPL_WIDE, "could not write %s", tmp); return 0; }
    fprintf(f, "# Treasure Planet Recompiled settings (written by the game)\n");
    fprintf(f, "widescreen = %d\n", ws_on);
    fprintf(f, "widescreen_shape = %s\n", shapes[ws_shape].name);
    fprintf(f, "exact_speed = %d\n", exact_speed);
    fprintf(f, "autosave = %d\n", autosave);
    fprintf(f, "menu_hints = %d\n", menu_hints);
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
    if (!psx_debug_display_aspect(shapes[shape(on)].wide, shapes[shape(on)].high, 0)) { tp_log(TPL_WIDE, "aspect switch rejected"); return; }
    ws_applied = on;
    tp_log(TPL_WIDE, "display %s", shapes[shape(on)].name);
}

int tp_widescreen_get(void) { return ws_on; }
int tp_widescreen_put(int on) {                       /* without a message, for the settings menu; 0: it could not be saved */
    on = on ? 1 : 0;
    if (on == ws_on) return 1;
    ws_on = on;
    const int saved = tp_settings_save();
    if (ws_applied >= 0) tp_ws_apply(on);             /* before game start the boot check applies it */
    return saved;
}
int tp_wide_shape_get(void) { return shape(ws_on); }
int tp_wide_shape_put(int to) {
    if (to == shape(ws_on)) return 1;
    if (to > SHAPE_4_3 && to < SHAPES) ws_shape = to; /* off keeps the shape for the next time */
    ws_on = to ? 1 : 0;
    if (ws_applied >= 0) tp_ws_apply(ws_on);
    return tp_settings_save();
}
void tp_widescreen_set(int on) {
    on = on ? 1 : 0;
    if (on == ws_on) return;
    if (tp_widescreen_put(on)) host_osd_push(on ? "Widescreen: On" : "Widescreen: Off", 1500);
    else host_osd_push(on ? "Widescreen: On (could not be saved)" : "Widescreen: Off (could not be saved)", 3000);
}

/* On a 60 Hz screen the game keeps step with the screen, 0.3% faster than a PlayStation; with this on it runs at 59.82 there too. */
void psx_host_exact_speed(int on);                    /* framework (main.cpp) */
int tp_exact_speed_get(void) { return exact_speed; }
int tp_exact_speed_put(int on) {                      /* 0: it could not be saved */
    on = on ? 1 : 0;
    if (on == exact_speed) return 1;
    exact_speed = on;
    psx_host_exact_speed(on);
    return tp_settings_save();
}

int tp_autosave_get(void) { return autosave; }
int tp_autosave_put(int on) {                         /* 0: it could not be saved */
    if ((on != 0) == autosave) return 1;
    autosave = on != 0;
    return tp_settings_save();
}

/* The title menu tells about the settings menu on the first three starts, and not again once that menu was opened. */
void tp_menu_hint(void) {
    static int told;
    if (told || menu_hints >= MENU_HINTS) return;
    told = 1;
    ++menu_hints;
    (void)tp_settings_save();
    host_osd_push("F10, or Select + L3: Settings", 6000);
}
void tp_menu_hint_over(void) {
    if (menu_hints >= MENU_HINTS) return;
    menu_hints = MENU_HINTS;
    (void)tp_settings_save();
}

void tp_widescreen_activate(void) {
    tp_settings_load();
    psx_host_exact_speed(exact_speed);
    (void)psx_mod_set_fixed_display_aspect((unsigned)shapes[ws_shape].wide, (unsigned)shapes[ws_shape].high);    /* window shape only */
    psx_mod_set_world_scene_predicate(tp_world_scene);
    ws_same_place_copies(1);       /* the teleporter's flight and Level 14's ending lay the last picture over the new one: the sides too */
    tp_log(TPL_WIDE, "setting widescreen = %d", ws_on);
}

/* ---------------------------------------------------------------- the values --
 * The margins there are: 0 at 4:3; at 16:9 a sixth of the PS1's picture width: 43 at 256, 53 at 320 (movies),
 * 61 at 368, 85 at 512 (all play), 107 at 640; at 16:10 a tenth: 26, 32, 37, 51 and 64; at 21:9 seven eighteenths: 100,
 * 124, 143, 199 and 249. A value that fits none of them belongs to the game and is left alone. */
static int tp_ws_is_margin(int m) {
    static const int16_t all[] = { 0, 43, 53, 61, 85, 107, 26, 32, 37, 51, 64, 100, 124, 143, 199, 249 };
    for (unsigned k = 0; k < sizeof all / sizeof *all; ++k) if (all[k] == m) return 1;
    return 0;
}

/* A value that is `stock` at 4:3 and goes with the left (dir -1) or the right (+1) edge. */
static int16_t tp_ws_moved(int16_t v, int16_t stock, int dir, int32_t m) {
    return tp_ws_is_margin((v - stock) * dir) ? (int16_t)(stock + dir * m) : v;
}
static void tp_ws_field(uint32_t addr, int16_t stock, int dir, int32_t m) {
    const int16_t v = tp_s16(addr), want = tp_ws_moved(v, stock, dir, m);
    if (v != want) tp_w16(addr, (uint16_t)want);
}
/* A clip rect {x, y, w, h}, {x0, w0} at 4:3, widened on both sides. x and w must agree: the game
 * moves x alone while it draws a sliding menu, and is left to finish. */
static void tp_ws_clip(uint32_t addr, int16_t x0, int16_t w0, int32_t m) {
    const int was = x0 - tp_s16(addr);
    if (was == m || !tp_ws_is_margin(was) || tp_s16(addr + 4u) != w0 + 2 * was) return;
    tp_w16(addr, (uint16_t)(x0 - m));
    tp_w16(addr + 4u, (uint16_t)(w0 + 2 * m));
}

/* ----------------------------------------------------------------- debug text -- */
static void tp_ws_debugtext(int32_t m) {
    tp_ws_clip(TP_CLIP2D, 0, 512, m);
    const uint32_t h = tp_r32(TP_OPT_DEBUG_INFO);
    const int on = tp_is_ram(h) && tp_r32(h + TP_OPT_VALUE) == 1u;
    tp_ws_field(TP_DBG_FONT_X, 20, -1, on ? m : 0);
}

/* --------------------------------------------------------------- title menus --
 * Menu draw 0x800DB4EC places boxes, labels and Silver's laser from the active menu's anchor
 * (8 anchors of 0x1C bytes; the 9th slot is the label clip). The anchor initializer 0x800E0968
 * runs at each menu build and stores words, with h = max(width, 150) / 2: +0 x (slides between
 * the rests), +4 width, +8 -h, +0x0C h + 512 off-screen right, +0x10 h + 50 left rest,
 * +0x14 462 - h right rest, +0x18 state. The code writes fix menus built from then on;
 * tp_title_anchors moves menus built under another margin (open at a mode change, or at boot). */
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
    tp_ws_clip(TP_FE_LABEL_CLIP, 0, 512, m);
    for (int i = 0; i < WS_FE_IMM_N; ++i) {
        const uint32_t w = tp_r32(ws_fe_imm[i].addr);
        if ((w >> 16) != ws_fe_imm[i].op) continue;               /* not this code */
        const int16_t cur = (int16_t)(w & 0xFFFFu), want = tp_ws_moved(cur, ws_fe_imm[i].stock, ws_fe_imm[i].dir, m);
        if (cur != want) psx_mod_write_code_word(ws_fe_imm[i].addr, (w & 0xFFFF0000u) | (uint16_t)want);   /* only on change: it invalidates native code */
    }
    tp_title_anchors(m);
}

/* ------------------------------------------------------------ in-game prompts --
 * Two drawers place "X : Select" / "Triangle : Cancel": the menu renderer 0x8006CC2C and the
 * confirm dialog 0x8006E15C from the menu clip rect (game.toml ws-mprompt-* / ws-cprompt-*),
 * which is widened; the option-page callback 0x8006E944 at margins A/B (made signed by
 * ws-prompt-*). Both draw through the in-game text clip, which culls characters outside it: it is
 * widened in both its forms, the full screen's {0, 512} and a menu panel's {30, 452} (builder
 * 0x8006B530). */
static void tp_ws_prompts(int32_t m) {
    /* A and B are numbers in the game's data, which it only reads: set whatever they hold */
    if (tp_s16(TP_PROMPT_MARGIN_A) != 25 - m) tp_w16(TP_PROMPT_MARGIN_A, (uint16_t)(25 - m));
    if (tp_s16(TP_PROMPT_MARGIN_B) != 45 - m) tp_w16(TP_PROMPT_MARGIN_B, (uint16_t)(45 - m));
    tp_ws_clip(TP_INGAME_CLIP,  0, 512, m);
    tp_ws_clip(TP_INGAME_CLIP, 30, 452, m);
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
static void tp_opt_sync(tp_opt_t *o, int loaded) {
    const uint32_t w0 = tp_r32(o->item);
    if ((w0 & 0xFFFFu) != o->index) { o->last = -1; return; }   /* not this record: what it last said is void */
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
    if ((flags & 0xFF0Fu) != 0x0008u || hnd != 0u) { o->last = -1; return; }   /* not our toggle */
    const uint32_t v14 = tp_r32(o->item + 0x14u);
    int on = ((v14 >> 8) & 0xFFu) ? 1 : 0;
    if (o->invert) on = !on;
    if (o->last < 0 || loaded) o->last = on;                 /* a loaded state's On/Off is no press of the player's */
    if (on != o->last) {                                     /* the player flipped it */
        o->last = on;
        tp_log(TPL_WIDE, "option toggled at %08X -> %s", o->item, on ? "On" : "Off");
        tp_widescreen_set(on);
    } else if (on != ws_on) {                                /* changed elsewhere */
        tp_w32(o->item + 0x14u, (v14 & 0xFFFF00FFu) | (tp_opt_encode(o, ws_on) << 8));
        o->last = ws_on;
    }
}
static void tp_options_sync(int loaded) {
    if (tp_r32(TP_LEVEL_CUR) == TP_SLOT_TITLE && tp_r32(TP_FE_ITEM(4) + 8u) == TP_FE_NEWGAME_HND) tp_opt_sync(&ws_opts[0], loaded);
    tp_opt_sync(&ws_opts[1], loaded);                             /* EXE data, signature-gated */
}

/* ------------------------------------------------------------- the level map --
 * A picture of its own size in a frame, black beside it at 16:9. The counters beside a planet slide out past the frame
 * while the globe turns, and on the PS1 the screen's edge hides that. So the strips beside the picture are kept black
 * there, and what stands at the screen's edges stands where it does at 4:3.
 * A level change sets the new number while the old scene still shows: the loading screen's first frame, or the game's
 * tick running on (a save state was loaded), says the new one is up. */
static int ws_map;
static int tp_ws_on_map(void) {
    static uint32_t slot = TP_SLOT_NONE, tick, loading;
    static int changing;
    const uint32_t now = tp_r32(TP_LEVEL_CUR), t = tp_r32(TP_GAME_TICK), l = tp_r32(TP_LOADSCREEN_FRAMES);
    if (now != slot) { slot = now; tick = t; loading = l; changing = 1; }
    if (changing && t == tick && l == loading) return ws_map;
    changing = 0;
    return slot == TP_SLOT_HUB;
}
void tp_widescreen_map_sides(void) {
    if (ws_map && psx_mod_widescreen_x_margin() > 0) gr_wide_clear_margins(0, 0, 512, 0, 3);    /* both pictures, both sides */
}

/* -------------------------------------------------------------- every frame -- */
void tp_widescreen_frame(void) {
    if (!psx_mod_game_started()) return;                     /* BIOS boot: RAM not ours yet */
    if (ws_applied < 0) tp_ws_apply(ws_on);                  /* first frame: before widescreen engages */
    static tp_edge f12;
    if (tp_key_pressed(TP_KEY_F12, &f12)) tp_widescreen_set(!ws_on);
    /* The 2D clip's x isn't as we left it: a save state or a rewind from the other shape came between, or the
     * game started a level or put Jim back (level_reinit 0x80082C28 clears it). Then the menu's On/Off is no
     * press of the player's either. */
    static int16_t left_x = 0;
    tp_options_sync(tp_s16(TP_CLIP2D) != left_x);
    int32_t m = psx_mod_widescreen_x_margin();
    if (m < 0) m = 0;
    static int32_t last_m = -1;
    if (m != last_m) { tp_log_detail(TPL_WIDE, "margin %d", (int)m); last_m = m; }
    ws_map = tp_ws_on_map();
    tp_widescreen_map_sides();
    if (ws_map) m = 0;
    tp_ws_debugtext(m);
    tp_ws_prompts(m);
    if (tp_r32(TP_LEVEL_CUR) == TP_SLOT_TITLE) tp_title_widescreen(m);
    tp_hud_frame(m);
    left_x = tp_s16(TP_CLIP2D);
}
