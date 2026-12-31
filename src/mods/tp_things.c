/* tp_things.c - Crash Bandicoot's own crates, doors, robots and platforms in a custom level, and how Jim meets them.
 *
 * The level's scenery file brings their programs, models and places along (tools/levels/tp_crashthings.py); tp_gool.c runs
 * them, tp_goolview.c turns them into triangles, tp_scene.c draws those and makes the boxes solid. Here is the part between
 * them and the game: Jim takes Crash's place. Falling on a thing is Crash's jump on it, a slash is Crash's spin (as is his own,
 * F11), a hit costs Jim health, fruit is counted as drubloons, a checkpoint crate moves the place Jim comes back to.
 *
 * All that changes is kept a second time in the game's memory, so a save state holds it. */
#include "tp_things.h"
#include "tp_customlevels.h"
#include "tp_flycam.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_pictures.h"
#include "tp_scene.h"
#include "tp_spin.h"
#include "tp_tunes.h"
#include "mod_plugins.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* the game's routines */
#define FN_HIT            0x8007D024u        /* player_hit: one health less, or a death */
#define FN_DEATH          0x8007CF60u        /* death_start */
#define FN_DRUBLOONS      0x8007ADBCu        /* pickup_add_drubloons (how many) */
#define FN_PANEL          0x8005333Cu        /* hud_panel_tell (panel, 0xFF, 0, 0) */
#define FN_RESPAWN_POINT  0x8005ACE0u        /* respawn_point_save (place, facing, region: 100 to 199, any other stops the game with a text) */
#define FN_JUMP_START     0x80042A54u        /* jim_air_jump_start */
#define FN_JUMP_SPEED     0x800429A4u        /* jump_speed_for_height (height) */
#define FN_SET_STATE      0x8003D9FCu        /* jim_set_state (state, camera) */
#define FN_CAMERA_AIR     0x80042948u        /* ...the camera's part in the air */
#define FN_EXIT           0x8001D418u        /* exit_request (what kind) */
#define EXIT_TITLE        7u                 /* as Exit Game in the pause menu */
#define SAFE         5                       /* what three masks make of him, */
#define SAFE_STEPS   602                     /* ...for twenty seconds, as long as their song plays */
#define JIM_VELOCITY      0x800C765Cu        /* s32 x, y, z, 1/4096 a tick: what the last move left of it, and what jim_update starts from */
#define JIM_DOUBLE_JUMP   0x800C42F8u
#define JIM_ALIVE         0x800C766Cu        /* u8: 2 alive, 1 dying, 0 dead */
#define JIM_LIVES         0x800C766Du
#define JIM_HEALTH        0x800C766Eu        /* u8, 3 full */
#define JIM_REST          0x800C7672u        /* u8: ticks after a hit or a death */
#define HUD_JIM           0x800C48A4u        /* -> the panel with health and lives */
#define PADS              0x800B5E4Cu

#define PLAYING           0x1C0u             /* the game's state */
#define FEET              (-32.0f)           /* Jim's from the place the game keeps, as tp_scene.c has them */
#define TALL              130.0f
#define HALF              36.0f              /* a little more than the ball Jim's moves are worked out with: a thing Jim leans against is touched */
#define REACH             70.0f              /* a slash, beyond that */
#define JUMPED            (4200 << 8)        /* how fast Crash bounces off a crate, in 1/256 units a second */
#define FALLS             31875.0f           /* twice what Crash's gravity adds to the speed in a second */
#define MOST_LIVES        9                  /* the game gives no more either */
#define FRUIT             0                  /* in the player's colors, which nothing shows: fruit toward the next life */
#define TOLD              38                 /* the player's number the mask answers in */
#define SLIME             3                  /* a floor's kind (tp_crashscene.py) */
#define WARPED            60                 /* steps from the warp to the way out */

static struct {
    go_level l;
    go_world w;
    int open, on;                            /* the file has things; they run */
    uint32_t guest, serial, tick;            /* their copy in the game's memory; its number; the last step's tick */
    float *radius, low;                      /* by a model's frame: how far its points reach; the level's lowest zone */
    int32_t feet;                            /* the last step's height, for the speed */
    int bounces, dying, warp, ridden;        /* in a row; Jim died; steps until the way out; the thing Jim stands on */
    int lo[GO_OBJECTS][3], hi[GO_OBJECTS][3], how[GO_OBJECTS], born[GO_OBJECTS];
    float at[GO_OBJECTS][3], rest[3];        /* their places after the last step; what Jim still has to go along with one */
    CPUState *cpu;
    uint32_t events[64], steps, slowest;
} T;

static uint32_t call(uint32_t f, uint32_t a, uint32_t b, uint32_t c) { return psx_mod_call_guest(T.cpu, f, TP_HOOK_LOGIC, a, b, c, 0u); }

/* ---- what the programs want of the game ---- */
static uint32_t type_of(int i) { return T.l.program[T.w.o[i].program].type; }
static void to_game(const int32_t *c, float at[3]) { const float p[3] = { (float)c[0], (float)c[1], (float)c[2] }; go_to_game(&T.l, p, at); }

static void bounce(int height)
{
    const uint32_t x = tp_r32(JIM_VELOCITY), y = tp_r32(JIM_VELOCITY + 4u);
    (void)call(FN_JUMP_START, 0u, 0u, 0u);
    tp_w32(JIM_VELOCITY, x); tp_w32(JIM_VELOCITY + 4u, y);
    tp_w32(JIM_VELOCITY + 8u, call(FN_JUMP_SPEED, (uint32_t)height, 0u, 0u));
    tp_w16(JIM_DOUBLE_JUMP, 1u);
    (void)call(FN_SET_STATE, TP_JIM_IN_AIR, FN_CAMERA_AIR, 0u);
}

static int bounce_of(int32_t speed) { const float v = (float)speed / 256.0f; return (int)(v * v / FALLS * T.l.scale); }

static void lives(int more)
{
    if (more <= 0) return;
    tp_w8(JIM_LIVES, (uint8_t)((int8_t)tp_r8(JIM_LIVES) + more > MOST_LIVES ? MOST_LIVES : (int8_t)tp_r8(JIM_LIVES) + more));
    if (tp_r32(HUD_JIM)) (void)call(FN_PANEL, tp_r32(HUD_JIM), 0xFFu, 0u);
}

static void fruit(int more)                                  /* a drubloon each, and a life for a hundred, as in Crash */
{
    if (more <= 0) return;
    (void)call(FN_DRUBLOONS, (uint32_t)more, 0u, 0u);
    T.w.o[0].color[FRUIT] += more;
    lives(T.w.o[0].color[FRUIT] / 100);
    T.w.o[0].color[FRUIT] %= 100;
}

static int masks(void)                                       /* how many Crash would wear: its own program counts them */
{
    static const int32_t how_many = 4 << 8;
    const int mask = go_link(T.w.o[0].r[GO_CREATOR]);
    T.w.o[0].r[TOLD] = 0;
    if (mask > 0) (void)go_event(0, mask, 0xF00, 1, &how_many);
    return T.w.o[0].r[TOLD] >> 8;
}

static int32_t mask_waits(void)                              /* its program, there from the start: it waits for the first mask */
{
    static const int32_t none = 0;
    const int i = go_new(0, 5, 0, 1, &none);
    return i > 0 ? T.w.o[i].r[GO_SELF] : 0;
}

static int hit(int32_t arg, int for_the_mask)                /* 1: it counts */
{
    const uint32_t health = tp_r8(JIM_HEALTH);
    const int worn = for_the_mask ? masks() : 0;
    if (tp_r8(JIM_REST) || worn >= 3) return 0;
    if (worn && go_event(0, go_link(T.w.o[0].r[GO_CREATOR]), 0x300, 1, &arg)) tp_w8(JIM_HEALTH, (uint8_t)(health + 1u));   /* the mask took it */
    (void)call(FN_HIT, 0u, 0u, 0u);
    return 1;
}

/* for tests of a level: with TP_THINGS_TRACE set the log gets a line about Jim each step, and what the things tell him the first time */
static int traced(void) { static int on = -1; if (on < 0) on = getenv("TP_THINGS_TRACE") != NULL; return on; }

static void trace(uint32_t tick, uint32_t state, int riding)
{
    int at[3], v[3];
    for (uint32_t k = 0; k < 3u; ++k) { at[k] = tp_s16(TP_PLAYER_POS + 2u * k); v[k] = (int32_t)tp_r32(JIM_VELOCITY + 4u * k) >> 12; }
    tp_log(TPL_LEVELSEL, "T %u st %X at %d %d %d v %d %d %d hp %d rest %d ride %d b %d", tick, state, at[0], at[1], at[2], v[0], v[1], v[2], tp_r8(JIM_HEALTH), tp_r8(JIM_REST), riding, T.bounces);
    if (tick % 30u == 0u) {
        uint32_t most, cells, missing;
        tp_pictures_report(&most, &cells, &missing);
        tp_log(TPL_LEVELSEL, "pictures: at most %u of %u places, %u did not fit", most, cells, missing);
    }
}

static int on_event(int from, int event, const int32_t *args, int n)
{
    static const int16_t prize[5] = { 0, 76, 94, 92, 97 };   /* what a beaten enemy leaves behind: fruit, ... */
    const int32_t arg = n && args ? args[0] : 0;
    if (from < 0) return 0;
    if (event >= 0 && event < 64 && traced() && !T.events[event]++)
        tp_log(TPL_LEVELSEL, "things: %d tells Jim %d for the first time (type %d:%d, %d)", from, event, (int)T.l.program[T.w.o[from].program].type, (int)T.w.o[from].r[GO_SUBTYPE], (int)arg);
    if (tp_r8(JIM_ALIVE) != 2u || T.warp) return 0;
    switch (event) {
    case 2: case 36: case 42: fruit(arg >> 8); return 1;
    case 5: case 17: lives(arg >> 8); return 1;
    case 6: case 40:                                         /* a mask: the third makes safe for a while */
        if (masks() >= 3) { T.w.o[0].r[GO_SAFE] = SAFE; T.w.o[0].r[GO_SAFE_SINCE] = T.w.now; }
        return 1;
    case 16:
        if (arg >= 1 << 8 && arg < 5 << 8) {
            const int32_t what[2] = { prize[arg >> 8] * 256, 0 };
            const int i = go_new(0, 3, 13, 2, what);
            if (i > 0) memcpy(&T.w.o[i].r[GO_X], &T.w.o[from].r[GO_X], 3 * sizeof(int32_t));
        }
        return 1;
    case 21: ++T.bounces; bounce(bounce_of(arg)); return 1;  /* a crate with a spring */
    case 3: case 7: case 14: case 24: case 25: case 30: case 31: case 35: case 44: return hit(arg, 1);
    case 12: case 20: case 33: case 37: case 38: return hit(arg, 0);
    case 22:
        T.warp = WARPED;
        tp_log(TPL_LEVELSEL, "the end of the level: thing %d", from);
        return 1;
    default: return 0;
    }
}

static int on_floor(const int32_t at[3], int32_t *high)
{
    float p[3], z;
    int32_t c[3];
    int kind;
    to_game(at, p);
    p[2] += 2.0f;
    if (!tp_scene_floor(p, &z, &kind)) return 0;
    p[2] = z;
    go_to_crash(&T.l, p, c);
    *high = c[1];
    return 1;
}

static int on_sound(int from, int sound, int volume) { return tp_tunes_play(from, &T.w.o[from].r[GO_X], T.w.o[from].r[GO_B] & GO_B_SCREEN, sound, volume); }
static void on_sound_set(int from, int what, int value, int voice) { tp_tunes_set(from, what, value, &T.w.o[from].r[GO_X], voice); }
static void on_quiet(int from) { tp_tunes_quiet(from); }
static void on_song(int number) { tp_tunes_song(number < 0 ? -1 : number >= 3); }       /* three masks have a song of their own */

static void on_save(int from)                                /* a checkpoint: Jim comes back where the crate stood */
{
    float at[3];
    int16_t p[4] = { 0, 0, 0, 0 };
    to_game(&T.w.o[from].r[GO_X], at);
    p[0] = (int16_t)lrintf(at[0]); p[1] = (int16_t)lrintf(at[1]); p[2] = (int16_t)lrintf(at[2] - FEET + 2.0f);
    (void)psx_mod_write_gpu_draw_memory(T.guest + 16u, p, sizeof p);
    (void)call(FN_RESPAWN_POINT, T.guest + 16u, TP_PLAYER_FACE, tp_r32(TP_REGION));
    tp_log(TPL_LEVELSEL, "checkpoint at %d %d %d", p[0], p[1], p[2]);
}

static void on_restart(void) {}
static void on_leave(int level) { tp_log(TPL_LEVELSEL, "the level leads to Crash's level %d", level); if (!T.warp) T.warp = 1; }
static void on_trouble(const char *what, int i, int a, int b)
{
    tp_log(TPL_LEVELSEL, "things: %s (%d, type %d; %X, %X)", what, i, i >= 0 && i < GO_OBJECTS ? (int)T.l.program[T.w.o[i].program].type : -1, (unsigned)a, (unsigned)b);
}
static const go_game GAME = { on_event, on_floor, on_sound, on_sound_set, on_quiet, on_song, on_save, on_restart, on_leave, on_trouble };

/* ---- the file ---- */
void tp_things_activate(void)
{
    if (T.guest || !tp_custom_has_scenery()) return;
    uint32_t tunes;
    (void)tp_tunes_state(&tunes);
    T.guest = psx_mod_alloc_gpu_dma_memory(sizeof T.w + 64u + tunes, 64u);  /* a head of 64 bytes: the number of the copy, a place; the things; the sounds */
    if (!T.guest) tp_log(TPL_MEM, "no room for a level's crates and robots: they stay away");
    else tp_log(TPL_MEM, "a level's crates and robots: their copy at %08X, %u KB", T.guest, (uint32_t)(sizeof T.w >> 10));
}

void tp_things_close(void)
{
    tp_tunes_close();
    free(T.radius);
    T.radius = NULL; T.open = T.on = 0;
}

int tp_things_open(const void *block, uint32_t bytes, uint32_t textures)
{
    tp_things_close();
    if (!T.guest || !go_open(&T.l, block, bytes, textures) || !(T.radius = calloc(T.l.frames ? T.l.frames : 1u, sizeof *T.radius))) return 0;
    for (uint32_t i = 0; i < T.l.frames; ++i) {
        const go_frame *f = &T.l.frame[i];
        if (f->model >= T.l.models) continue;
        for (uint32_t k = 0; k < f->points; ++k) {
            float sum = 0.0f;
            for (int j = 0; j < 3; ++j) {
                const float d = (float)(T.l.point[f->point + k].at[j] - 128 + f->off[j]) * (float)T.l.model[f->model].scale[j] / 4.0f;
                sum += d * d;
            }
            if (sum > T.radius[i]) T.radius[i] = sum;
        }
        T.radius[i] = sqrtf(T.radius[i]) / 256.0f * T.l.scale;
    }
    T.low = 1e9f;
    for (uint32_t i = 0; i < T.l.zones; ++i) {
        const int32_t c[3] = { 0, T.l.zone[i].at[1] * 256, 0 };
        float at[3];
        to_game(c, at);
        if (at[2] < T.low) T.low = at[2];
    }
    T.open = 1;
    (void)tp_tunes_open(&T.l);
    tp_log(TPL_LEVELSEL, "things: %u in %u zones, %u kinds, %u sounds", T.l.things, T.l.zones, T.l.programs, T.l.sounds);
    return 1;
}

void tp_things_left(void)
{
    if (T.on) tp_log(TPL_LEVELSEL, "things: %u steps, at most %u instructions in one", T.steps, T.slowest);
    T.on = 0;
    tp_tunes_start();                                        /* all is silent */
}

/* ---- Jim among them ---- */
static int near_enough(const int32_t a[6], const int32_t b[6]) { return a[0] <= b[3] && b[0] <= a[3] && a[1] <= b[4] && b[1] <= a[4] && a[2] <= b[5] && b[2] <= a[5]; }

static void jim_box(float half, int32_t b[6])                /* around Jim, in Crash's units */
{
    const int32_t *r = T.w.o[0].r;
    const int32_t wide = (int32_t)(half / T.l.scale * 256.0f), tall = (int32_t)(TALL / T.l.scale * 256.0f);
    b[0] = r[GO_X] - wide; b[3] = r[GO_X] + wide; b[2] = r[GO_Z] - wide; b[5] = r[GO_Z] + wide; b[1] = r[GO_Y]; b[4] = r[GO_Y] + tall;
}

static int slashing(uint32_t state) { return state == TP_JIM_AIR_SLASH || state == TP_JIM_GROUND_SLASH || tp_spin_active(); }     /* or Crash's own spin (F11) */
static void player(uint32_t state)                           /* Jim as Crash's things see the player */
{
    go_object *o = &T.w.o[0];
    int32_t *r = o->r, c[3], b[6];
    const float at[3] = { (float)tp_s16(TP_PLAYER_POS), (float)tp_s16(TP_PLAYER_POS + 2u), (float)tp_s16(TP_PLAYER_POS + 4u) + FEET };
    const int air = state == TP_JIM_IN_AIR || state == TP_JIM_GLIDING || state == TP_JIM_AIR_SLASH, slash = slashing(state);
    const float up = 30.0f * 256.0f / 4096.0f / T.l.scale;
    go_to_crash(&T.l, at, c);
    for (int k = 0; k < 3; ++k) r[GO_X + k] = c[k];
    r[GO_SPEED] = (int32_t)(-(float)(int32_t)tp_r32(JIM_VELOCITY) * up);
    r[GO_SPEED + 1] = air ? (int32_t)((float)(int32_t)tp_r32(JIM_VELOCITY + 8u) * up) : 0;
    r[GO_SPEED + 2] = (int32_t)(-(float)(int32_t)tp_r32(JIM_VELOCITY + 4u) * up);
    r[GO_HEADING] = r[GO_AIM] = go_turn_to(-tp_s16(TP_PLAYER_FACE), -tp_s16(TP_PLAYER_FACE + 2u));
    r[GO_A] = air ? 0 : 1;
    r[GO_C] = slash ? 2 : 0;
    r[GO_FLAGS] = tp_r8(JIM_ALIVE) != 2u ? 0x20 : (air ? 8 : 4) | (slash ? 0x90 : 1);
    if (r[GO_SAFE] == SAFE && ((T.w.now - r[GO_SAFE_SINCE]) & 0xFFFFFF) > SAFE_STEPS) r[GO_SAFE] = 0;
    jim_box(HALF, b);
    for (int k = 0; k < 6; ++k) o->box[k] = b[k] - r[GO_X + k % 3];
    T.w.global[15] = go_turn_to(-tp_s16(TP_VIEW_MATRIX + 12u), -tp_s16(TP_VIEW_MATRIX + 14u));       /* which way the camera looks */
}

/* A thing's box in whole units of the game. A crate's stays as it is while the crate flies apart */
static void whole_box(int i, int lo[3], int hi[3])
{
    static const int32_t crate[6] = { -(200 << 8), 0, -(200 << 8), 200 << 8, 400 << 8, 200 << 8 };
    int32_t c[6];
    float a[3], b[3];
    if (type_of(i) == 34u) for (int k = 0; k < 6; ++k) c[k] = T.w.o[i].r[GO_X + k % 3] + crate[k];
    else go_box(i, c);
    to_game(&c[0], a); to_game(&c[3], b);
    for (int k = 0; k < 3; ++k) { lo[k] = (int)lrintf(a[k] < b[k] ? a[k] : b[k]); hi[k] = (int)lrintf(a[k] > b[k] ? a[k] : b[k]); }
}

static void fall_on(void)                                    /* Jim comes down on a thing in this step: Crash's jump on it */
{
    const int x = tp_s16(TP_PLAYER_POS), y = tp_s16(TP_PLAYER_POS + 2u), down = (int32_t)tp_r32(JIM_VELOCITY + 8u) / 4096;
    const int feet = tp_s16(TP_PLAYER_POS + 4u) + (int)FEET;
    int best = 0, near_by = 1 << 30, lo[3], hi[3];
    for (int i = 1; i < GO_OBJECTS; ++i) {
        const go_object *o = &T.w.o[i];
        if (o->alive != 1 || !(o->r[GO_B] & GO_B_TOUCH)) continue;
        whole_box(i, lo, hi);
        const int dx = x < lo[0] ? lo[0] - x : x > hi[0] ? x - hi[0] : 0, dy = y < lo[1] ? lo[1] - y : y > hi[1] ? y - hi[1] : 0;
        if (dx > 24 || dy > 24 || feet < hi[2] - 11 || feet + down > hi[2] + 4) continue;
        const int d = abs(x - (lo[0] + hi[0]) / 2) + abs(y - (lo[1] + hi[1]) / 2);
        if (d < near_by) { near_by = d; best = i; }
    }
    if (!best) return;
    int32_t arg = T.bounces;
    T.w.o[0].r[GO_COLLIDER] = T.w.o[best].r[GO_SELF];
    if (!go_event(0, best, 0, 1, &arg)) return;
    ++T.bounces;
    bounce(bounce_of(JUMPED));
}

static void bump(void)                                       /* Jim's head meets a crate from below: it breaks as under Crash's, and he comes down */
{
    static const int32_t arg = 100 << 8;
    const int32_t rise = (int32_t)tp_r32(JIM_VELOCITY + 8u) / 4096;
    const int x = tp_s16(TP_PLAYER_POS), y = tp_s16(TP_PLAYER_POS + 2u), feet = tp_s16(TP_PLAYER_POS + 4u) + (int)FEET;
    int best = 0, low = 1 << 30, lo[3], hi[3];
    for (int i = 1; i < GO_OBJECTS; ++i) {
        const go_object *o = &T.w.o[i];
        if (o->alive != 1 || (o->r[GO_B] & (GO_B_TOUCH | GO_B_BUMP)) != (GO_B_TOUCH | GO_B_BUMP)) continue;
        whole_box(i, lo, hi);
        if (x < lo[0] - 21 || x > hi[0] + 21 || y < lo[1] - 21 || y > hi[1] + 21 || lo[2] > feet + (int)TALL + rise || lo[2] < feet + 40 || lo[2] >= low) continue;
        low = lo[2]; best = i;
    }
    if (!best) return;
    T.w.o[best].r[GO_A] |= 0x80;
    (void)go_event(0, best, 0x1700, 1, &arg);
    tp_w32(JIM_VELOCITY + 8u, 0u);
}

static void slash(void)
{
    static const int32_t none = 0;
    int32_t a[6], b[6];
    jim_box(HALF + REACH, a);
    for (int i = 1; i < GO_OBJECTS; ++i) {
        const go_object *o = &T.w.o[i];
        if (o->alive != 1 || !(o->r[GO_B] & GO_B_TOUCH)) continue;
        go_box(i, b);
        if (near_enough(a, b)) (void)go_event(0, i, 0x400, 1, &none);
    }
}

/* What of them is solid now, and where: Jim goes along with the one stood on. As in Crash only what can be touched is */
static void boxes(int riding)
{
    float moved[3] = { 0.0f, 0.0f, 0.0f };
    for (int i = 1; i < GO_OBJECTS; ++i) {
        const go_object *o = &T.w.o[i];
        const int how = o->alive == 1 && (o->r[GO_B] & GO_B_TOUCH) && (o->r[GO_B] & (GO_B_SIDES | GO_B_TOP | GO_B_STAND)) ? 2 : 0;
        int lo[3] = { 0, 0, 0 }, hi[3] = { 0, 0, 0 };
        float at[3] = { 0.0f, 0.0f, 0.0f };
        if (how) { whole_box(i, lo, hi); to_game(&o->r[GO_X], at); }
        if (i == riding && how && T.how[i] && T.born[i] == o->born) for (int k = 0; k < 3; ++k) moved[k] = at[k] - T.at[i][k];
        if (how || T.how[i]) tp_scene_box((uint32_t)i, lo, hi, how);
        memcpy(T.lo[i], lo, sizeof lo); memcpy(T.hi[i], hi, sizeof hi); memcpy(T.at[i], at, sizeof at); T.how[i] = how; T.born[i] = o->born;
    }
    for (int k = 0; k < 3; ++k) {                            /* whole units; the rest goes along with the next step */
        T.rest[k] = riding ? T.rest[k] + moved[k] : 0.0f;
        moved[k] = floorf(T.rest[k] + 0.5f);
        T.rest[k] -= moved[k];
    }
    if (moved[0] != 0.0f || moved[1] != 0.0f || moved[2] != 0.0f)
        tp_jim_place(tp_s16(TP_PLAYER_POS) + (int)moved[0], tp_s16(TP_PLAYER_POS + 2u) + (int)moved[1], tp_s16(TP_PLAYER_POS + 4u) + (int)moved[2]);
}

static void ears(void)                                       /* the sounds, as the camera hears them */
{
    tunes_ear e;
    for (uint32_t k = 0; k < 3; ++k) {
        e.eye[k] = (float)tp_s16(TP_CAMERA_POS + 2u * k);
        e.right[k] = (float)tp_s16(TP_VIEW_MATRIX + 2u * k) / 4096.0f;
        e.ahead[k] = (float)tp_s16(TP_VIEW_MATRIX + 12u + 2u * k) / 4096.0f;
    }
    tp_tunes_step(&e, &T.w);
}

static int stood_on(void)                                    /* the thing under Jim's feet */
{
    const int x = tp_s16(TP_PLAYER_POS), y = tp_s16(TP_PLAYER_POS + 2u), feet = tp_s16(TP_PLAYER_POS + 4u) + (int)FEET;
    for (int i = 1; i < GO_OBJECTS; ++i)
        if (T.how[i] && x >= T.lo[i][0] - 16 && x <= T.hi[i][0] + 16 && y >= T.lo[i][1] - 16 && y <= T.hi[i][1] + 16 && abs(feet - T.hi[i][2]) <= 8) return i;
    return 0;
}

static void keep(void)                                       /* the copy a save state holds */
{
    T.serial = T.serial * 31u + (uint32_t)T.w.o[0].r[GO_X] + 1u;
    if (!T.serial) T.serial = 1u;
    uint32_t tunes;
    const void *state = tp_tunes_state(&tunes);
    (void)psx_mod_write_gpu_draw_memory(T.guest + 64u, &T.w, sizeof T.w);
    (void)psx_mod_write_gpu_draw_memory(T.guest + 64u + (uint32_t)sizeof T.w, state, tunes);
    (void)psx_mod_write_gpu_draw_memory(T.guest, &T.serial, sizeof T.serial);
}

static void begin(uint32_t mark)                             /* a fresh level, or a save state was loaded */
{
    if (!tp_r16(mark) || !tp_r32(T.guest)) {
        tp_tunes_start();
        go_start(&T.l, &T.w, &GAME);
        T.w.global[63] = 1 << 21;                            /* the gem of another level, two platforms wait for it: here everybody has it */
        tp_w16(mark, 1u);
        T.warp = T.dying = T.bounces = 0;
        tp_log(TPL_LEVELSEL, "things: a fresh start");
    } else {
        uint32_t *to = (uint32_t *)&T.w;
        for (uint32_t k = 0; k < sizeof T.w / 4u; ++k) to[k] = tp_r32(T.guest + 64u + 4u * k);
        uint32_t tunes, *state = tp_tunes_state(&tunes);
        for (uint32_t k = 0; k < tunes / 4u; ++k) state[k] = tp_r32(T.guest + 64u + (uint32_t)sizeof T.w + 4u * k);
        T.serial = tp_r32(T.guest);
        go_resume(&T.l, &T.w, &GAME);
        T.warp = T.dying = T.bounces = 0;
        tp_log(TPL_LEVELSEL, "things: as the save state has them");
    }
    for (int i = 0; i < GO_OBJECTS; ++i) { T.how[i] = 1; T.born[i] = -1; }     /* all of the boxes anew */
    T.on = 1;
}

void tp_things_step(CPUState *cpu, uint32_t address)
{
    (void)address;
    if (!T.open || !tp_scene_ready() || tp_r32(TP_GAME_STATE) != PLAYING) return;
    const uint32_t mark = tp_r32(TP_WORLD_VERTICES) + 22u, tick = tp_r32(TP_GAME_TICK);      /* a number of the level's tables nothing uses: 0 in a level just loaded */
    if (T.on && tick == T.tick) return;
    T.tick = tick; T.cpu = cpu;
    if (!T.on || !tp_r16(mark) || tp_r32(T.guest) != T.serial) begin(mark);
    const uint32_t state = tp_r32(TP_JIM_STATE), alive = tp_r8(JIM_ALIVE);
    if (alive != 2u) { if (!T.dying) tp_tunes_song(-1); T.dying = 1; }
    else if (T.dying) { T.dying = 0; T.warp = 0; go_restart(); tp_tunes_song(0); }           /* Jim is back at the last checkpoint: so are they */
    player(state);
    if (alive == 2u && !T.warp) {
        const int air = state == TP_JIM_IN_AIR || state == TP_JIM_GLIDING || state == TP_JIM_AIR_SLASH;
        if (slashing(state)) slash();
        if (air && (int32_t)tp_r32(JIM_VELOCITY + 8u) <= 0) fall_on();
        else if (air) bump();
        if (!air) T.bounces = 0;
    }
    const int riding = stood_on();
    if (riding) go_stands_on(riding);
    go_step();
    ++T.steps;
    if ((uint32_t)g_go_steps > T.slowest) T.slowest = (uint32_t)g_go_steps;
    if (go_link(T.w.o[0].r[GO_CREATOR]) <= 0 && T.w.zone >= 0) T.w.o[0].r[GO_CREATOR] = mask_waits();
    boxes(riding);
    ears();
    if (alive == 2u && !T.warp) {                            /* the slime, and a fall out of the level */
        float at[3] = { (float)tp_s16(TP_PLAYER_POS), (float)tp_s16(TP_PLAYER_POS + 2u), (float)tp_s16(TP_PLAYER_POS + 4u) }, z;
        int kind;
        if (at[2] < T.low || (tp_scene_floor(at, &z, &kind) && kind == SLIME && at[2] + FEET - z < 8.0f && !riding)) (void)call(FN_DEATH, 0u, 0u, 0u);
    }
    if (T.warp && !--T.warp) (void)call(FN_EXIT, EXIT_TITLE, 0u, 0u);
    if (traced()) trace(tick, state, riding);
    keep();
}

/* ---- for the drawing ---- */
int tp_things_ball(int i, float mid[3], float *radius)
{
    const go_object *o = &T.w.o[i];
    const go_picture *q;
    uint32_t frame;
    float size;
    if (!T.on || o->alive != 1 || (o->r[GO_B] & (GO_B_HIDDEN | GO_B_SCREEN)) || !(q = go_shows(i, &frame))) return 0;
    size = (float)abs(o->r[GO_SIZE]);
    for (int k = 1; k < 3; ++k) if ((float)abs(o->r[GO_SIZE + k]) > size) size = (float)abs(o->r[GO_SIZE + k]);
    *radius = size / 4096.0f * (q->kind == 1 ? T.radius[q->first + frame] / 4096.0f : 283.0f * T.l.scale);
    to_game(&o->r[GO_X], mid);
    return *radius > 0.0f;
}

int tp_things_mesh(int i, const go_view *view, float (*place)[3], int places, go_triangle *t, int triangles, int *corners, uint32_t *which)
{
    uint32_t frame = 0;
    const go_picture *q = go_shows(i, &frame);
    const uint32_t model = q && q->kind == 1 ? T.l.frame[q->first + frame].model : 0u;
    *which = (uint32_t)i << 16 | (((uint32_t)T.w.o[i].born << 6 ^ model) & 0xFFFFu);
    return go_mesh(&T.l, &T.w, i, view, place, places, t, triangles, corners);
}
