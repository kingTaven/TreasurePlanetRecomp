/* test_scene.c - a level whose scenery is in a file of its own (tp_scene.c). A small one is made here, seen by a camera at
 * EYE that looks along y. Drawing: every corner is where that camera puts it; a floor that goes under the camera and a wall
 * larger than the screen come out in pieces the PlayStation's chip takes, and these cover what the whole would; what is
 * behind the camera, behind the wall or beside the picture is left out; see-through ones are drawn after the others; the
 * game's own packets stay in their buckets; Smooth Motion and the wobble fix are told the same places. Solid: the faces near
 * each question are in the game's tables, whole and joined to their neighbors, also when the tables are too small for
 * all of them and after a save state. Files that aren't right are left alone, and so is every other level. */
#include "tp_test.h"
#include "tp_customlevels.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_scene.h"
#include "fake_motion.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- the file, as tools/levels/tp_crashscene.py writes it ---- */
typedef struct { float p[3]; uint8_t color[4]; } vertex;
typedef struct { uint16_t v[3], texture; } triangle;
typedef struct { uint8_t command, mask, period, phase; uint32_t frame; } texture;
typedef struct { uint16_t uv[3], clut, page, zero; } frame;
typedef struct { float p[3], radius; uint32_t vertex, vertices, triangle, triangles; } cluster;
typedef struct { float lo[3], hi[3]; uint8_t color[3], sky; } room;
typedef struct { int16_t p[3], zero; } place;
typedef struct { uint16_t v[3], normal, beside[3], surface; } face;
#define SIDE 24                                              /* the solid floor: SIDE x SIDE squares of 150 units, two faces each */
#define FACES (2 * SIDE * SIDE)
enum { PIPE = FACES, STEP, HIGH, OVER, SOLIDS };             /* and by its edge at x 3500 a pipe's side that ends level with it, a step of 6, a wall, a pipe at Jim's chest */
#define POINTS ((SIDE + 1) * (SIDE + 1))
static vertex   mv[64];
static triangle mt[32];
static cluster  mc[8];
static uint32_t nv, nt, nc;
static const texture mx[4] = { { 0xB4, 1, 2, 0, 0 }, { 0xB0, 0, 0, 0, 0 }, { 0x36, 0, 0, 0, 2 }, { 0x34, 0, 0, 0, 2 } };    /* moving, plain, see-through, with holes */
static const frame   mf[3] = { { { 0x0101, 0x0120, 0x2001 }, 0x7A01, 0x0095, 0 }, { { 0x0141, 0x0160, 0x2041 }, 0x7A01, 0x0095, 0 },
                               { { 0x0000, 0x001F, 0x1F00 }, 0x7A02, 0x0015, 0 } };
static const room    mr[1] = { { { 0, 0, 0 }, { 2000, 2000, 2000 }, { 10, 20, 30 }, 1 } };
static place mp[POINTS + 12], mn[3];
static face  ms[SOLIDS];
static uint8_t file[1 << 17];
static uint32_t size;

static void begin(void) { mc[nc].vertex = nv; mc[nc].triangle = nt; }
static void end(void) {                                      /* the ball around the cluster's vertices */
    cluster *c = &mc[nc++];
    c->vertices = nv - c->vertex; c->triangles = nt - c->triangle;
    for (int k = 0; k < 3; ++k) {
        float lo = 1e9f, hi = -1e9f;
        for (uint32_t i = c->vertex; i < nv; ++i) { lo = fminf(lo, mv[i].p[k]); hi = fmaxf(hi, mv[i].p[k]); }
        c->p[k] = (lo + hi) / 2.0f;
    }
    c->radius = 0.0f;
    for (uint32_t i = c->vertex; i < nv; ++i)
        c->radius = fmaxf(c->radius, sqrtf(powf(mv[i].p[0] - c->p[0], 2) + powf(mv[i].p[1] - c->p[1], 2) + powf(mv[i].p[2] - c->p[2], 2)));
}
static void tri(uint16_t t, float ax, float ay, float az, float bx, float by, float bz, float cx, float cy, float cz) {
    const float p[3][3] = { { ax, ay, az }, { bx, by, bz }, { cx, cy, cz } };
    for (uint32_t k = 0; k < 3u; ++k) {
        memcpy(mv[nv].p, p[k], sizeof p[k]);
        mv[nv].color[0] = (uint8_t)(8u * nt + 1u); mv[nv].color[1] = (uint8_t)(50u + 60u * k); mv[nv].color[2] = 7;      /* which one, which corner */
        mt[nt].v[k] = (uint16_t)(nv++ - mc[nc].vertex);
    }
    mt[nt++].texture = t;
}
enum { WALL, GLASS, FLOOR, BESIDE, LARGE, HIDDEN, BEHIND, BLACK, SKY, KINDS };
static void make(void) {
    nv = nt = nc = 0;
    begin();
    tri(0, 900, 1500, 920, 1100, 1500, 920, 1000, 1500, 1080);
    tri(2, 950, 1500, 950, 1050, 1500, 950, 1000, 1500, 1050);
    tri(1, 800, 900, 900, 1200, 900, 900, 1000, 1600, 900);
    tri(1, 684, 1400, 1000, 724, 1400, 1000, 704, 1400, 1030);
    end();
    begin(); tri(1, -3000, 1900, -2000, 5000, 1900, -2000, 1000, 1900, 6000); end();
    begin(); tri(1, 900, 4000, 900, 1100, 4000, 900, 1000, 4000, 1100); end();
    begin(); tri(1, 900, 500, 900, 1100, 500, 900, 1000, 500, 1100); end();
    begin(); tri(1, 900, 5000, 900, 1100, 5000, 900, 1000, 5000, 1100); end(); mc[nc - 1u].radius *= -1.0f;     /* black behind a doorway */
    begin(); tri(1, -500, 3000, 0, 500, 3000, 0, 0, 3000, 500); end();                /* the sky's places are from the camera */
    for (int y = 0; y <= SIDE; ++y) for (int x = 0; x <= SIDE; ++x) {
        const place p = { { (int16_t)(150 * x), (int16_t)(150 * y), 900 }, 0 };
        mp[y * (SIDE + 1) + x] = p;
    }
    for (int y = 0; y < SIDE; ++y) for (int x = 0; x < SIDE; ++x) {
#define CORNER(i, j) (uint16_t)((y + (j)) * (SIDE + 1) + x + (i))
#define FACE(i, j, half) (uint16_t)((x + (i)) < 0 || (y + (j)) < 0 || (x + (i)) >= SIDE || (y + (j)) >= SIDE ? 0xFFFF : 2 * ((y + (j)) * SIDE + x + (i)) + (half))
        const face low = { { CORNER(0, 0), CORNER(1, 0), CORNER(1, 1) }, 0, { FACE(0, -1, 1), FACE(1, 0, 1), FACE(0, 0, 1) }, 0xFFFF };
        const face high = { { CORNER(0, 0), CORNER(1, 1), CORNER(0, 1) }, 0, { FACE(0, 0, 0), FACE(0, 1, 0), FACE(-1, 0, 0) }, 0xFFFF };
        ms[FACE(0, 0, 0)] = low; ms[FACE(0, 0, 1)] = high;
    }
    static const int16_t beside[4][5] = { { 300, 900, 270, 848, 1 }, { 600, 906, 600, 850, 2 }, { 900, 960, 900, 850, 2 }, { 1200, 1040, 1200, 966, 2 } };     /* y, z above; below; normal */
    for (int k = 0; k < 4; ++k) {
        const uint16_t p = (uint16_t)(POINTS + 3 * k);
        const place a = { { 3400, beside[k][0], beside[k][1] }, 0 }, b = { { 3590, beside[k][0], beside[k][1] }, 0 }, c = { { 3490, beside[k][2], beside[k][3] }, 0 };
        const face one = { { p, (uint16_t)(p + 1), (uint16_t)(p + 2) }, (uint16_t)beside[k][4], { 0xFFFF, 0xFFFF, 0xFFFF }, 0xFFFF };
        mp[p] = a; mp[p + 1] = b; mp[p + 2] = c; ms[PIPE + k] = one;
    }
    mn[0].p[2] = 4096; mn[1].p[1] = -3548; mn[1].p[2] = 2047; mn[2].p[1] = -4096;
    const uint32_t head[12] = { 0x43535054u, 1u, nv, nt, 4u, 3u, nc, 2u, 1u, POINTS + 12, SOLIDS, 3u };
    size = 0;
#define PUT(what, bytes) memcpy(file + size, what, bytes); size += (uint32_t)(bytes)
    PUT(head, sizeof head); PUT(mv, nv * sizeof *mv); PUT(mt, nt * sizeof *mt); PUT(mx, sizeof mx); PUT(mf, sizeof mf);
    PUT(mc, nc * sizeof *mc); PUT(mr, sizeof mr); PUT(mp, sizeof mp); PUT(ms, sizeof ms); PUT(mn, sizeof mn);
}

/* ---- the game around it ---- */
static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static void w16(uint32_t a, uint16_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 2); }
static void w8(uint32_t a, uint8_t v) { fake_ram()[a - 0x80000000u] = v; }
static const int EYE[3] = { 1000, 1000, 1000 };
#define LENS 400                                             /* how far the screen is */
#define SA 0x800EFD48u                                       /* the render structs */
#define SB 0x800EFDD4u
#define VERTICES 0x80120000u                                 /* the world record's tables */
#define TABLES   0x80130000u
#define NORMALS  0x80138000u
#define LIST     0x8013C000u
#define ASK      0x80140000u                                 /* a question's places */
#define PACKET   0x80150000u                                 /* a packet of the game's own */
static uint32_t slots;
static CPUState cpu;

static void eye(int x, int y, int z) { w16(TP_VIEW_POS, (uint16_t)x); w16(TP_VIEW_POS + 2u, (uint16_t)y); w16(TP_VIEW_POS + 4u, (uint16_t)z); }
static void empty(void) { memset(fake_ram() + (TP_BUCKETS - 0x80000000u), 0, 8u * (TP_BUCKET_LAST + 1u)); }
static void enter_level(int which, uint32_t n) {             /* the level loaded, its tables for n faces empty */
    static const int16_t view[9] = { 4096, 0, 0, 0, 0, -4096, 0, 4096, 0 };           /* right, down, ahead */
    fake_reset();
    tp_custom_release();
    w32(TP_LEVEL_CUR, tp_custom_prepare(which));
    memcpy(fake_scratch() + (TP_VIEW_MATRIX & 0x3FFu), view, sizeof view);
    memset(&cpu, 0, sizeof cpu);
    cpu.gte_ctrl[24] = 256u << 16; cpu.gte_ctrl[25] = 120u << 16; cpu.gte_ctrl[26] = LENS;
    cpu.gpr[29] = ASK + 0x100u;
    eye(EYE[0], EYE[1], EYE[2]);
    w32(TP_VIEW_FAR, 32767u); w32(TP_SKY_ON, 1u); w32(TP_GAME_TICK, 4u);
    w32(TP_GP + TP_GP_RENDER_A, SA); w32(TP_GP + TP_GP_RENDER_B, SB); w32(TP_GP + TP_GP_RENDER_CUR, SA);
    slots = n;
    w32(TP_WORLD_VERTICES, VERTICES); w32(TP_WORLD_FACES, TABLES); w32(TP_WORLD_NORMALS, NORMALS); w32(TP_WORLD_CELL_LISTS, LIST);
    w16(TP_WORLD_N_VERTICES, (uint16_t)(3u * n)); w16(TP_WORLD_N_FACES, (uint16_t)n); w16(TP_WORLD_N_NORMALS, (uint16_t)n);
    for (uint32_t s = 0; s < n; ++s) {
        for (uint32_t k = 0; k < 3u; ++k) { w16(TABLES + 16u * s + 2u * k, (uint16_t)(3u * s + k)); w16(TABLES + 16u * s + 8u + 2u * k, 0xFFFFu); }
        w16(TABLES + 16u * s + 6u, (uint16_t)s); w16(TABLES + 16u * s + 14u, 0xFFFFu);
        w16(NORMALS + 8u * s + 4u, 4096u); w16(NORMALS + 8u * s + 6u, 0xFFFFu);
    }
}
static int same_ram(void (*what)(void)) {                    /* it changes nothing */
    static uint8_t before[0x200000];
    uint32_t first[1];
    memcpy(before, fake_ram(), sizeof before);
    what();
    return tt_ram_diff(before, first, 1) == 0u;
}

/* ---- what was drawn, in the order the chip gets it ---- */
typedef struct { uint32_t at, command, color[3], uv[3]; int x[3], y[3], bucket, corners[3]; uint32_t spot[3]; } packet;
static packet pk[256];
static int npk, broken;
static void look(void) {
    npk = broken = 0;
    for (int b = (int)TP_BUCKET_LAST; b >= 0; --b) {
        const uint32_t last = tp_r32(TP_BUCKETS + 8u * (uint32_t)b + 4u);
        for (uint32_t a = tp_r32(TP_BUCKETS + 8u * (uint32_t)b), n = 0; a; a = (tp_r32(a) & 0xFFFFFFu) | 0x80000000u, ++n) {
            if (n > 200u || npk >= 256) { ++broken; break; }
            packet *p = &pk[npk++];
            memset(p, 0, sizeof *p);
            p->at = a; p->bucket = b;
            if (a != PACKET) {
                const uint32_t words = tp_r32(a) >> 24;
                p->command = tp_r32(a + 4u) >> 24;
                const uint32_t step = (p->command & 4u) ? 3u : 2u;
                if (words != 3u * step) ++broken;
                for (uint32_t k = 0; k < 3u; ++k) {
                    p->spot[k] = a + 4u * (2u + k * step);
                    p->color[k] = tp_r32(p->spot[k] - 4u) & 0xFFFFFFu;
                    p->x[k] = tp_s16(p->spot[k]); p->y[k] = tp_s16(p->spot[k] + 2u);
                    p->uv[k] = step == 3u ? tp_r32(p->spot[k] + 4u) : 0u;
                }
            }
            if (a == last) break;
            if (!(tp_r32(a) & 0xFFFFFFu)) { ++broken; break; }                       /* the chain ends before its last packet */
        }
    }
}
static int kind(const packet *p) { return p->at == PACKET ? KINDS : (int)(p->color[0] & 255u) / 8; }        /* by its red, the same at all corners */
static int count(int what) { int n = 0; for (int i = 0; i < npk; ++i) n += kind(&pk[i]) == what; return n; }
static const packet *one(int what) { for (int i = 0; i < npk; ++i) if (kind(&pk[i]) == what) return &pk[i]; return NULL; }
static int in(const int *x, const int *y, double px, double py) {
    int plus = 0, minus = 0;
    for (int k = 0; k < 3; ++k) {
        const double d = (x[(k + 1) % 3] - x[k]) * (py - y[k]) - (y[(k + 1) % 3] - y[k]) * (px - x[k]);
        plus |= d > 0.0; minus |= d < 0.0;
    }
    return !(plus && minus);
}
static int covered(int what, double px, double py) { for (int i = 0; i < npk; ++i) if (kind(&pk[i]) == what && in(pk[i].x, pk[i].y, px, py)) return 1; return 0; }
static int on_floor(double px, double py) {                  /* does the screen show FLOOR there? */
    const double down = (py - 120.0) / LENS, t = down > 0.0 ? 100.0 / down : 1e9, x = 1000.0 + (px - 256.0) / LENS * t, y = 1000.0 + t;
    return y < 1600.0 && fabs(x - 1000.0) < 200.0 * (1600.0 - y) / 700.0;
}
static int stray_corners(void) {                             /* corners the chip would not take, and sizes */
    int n = 0;
    for (int i = 0; i < npk; ++i) for (int k = 0; k < 3; ++k) {
        const int e = (k + 1) % 3;
        n += abs(pk[i].x[k]) >= 1024 || abs(pk[i].y[k]) >= 1024 || abs(pk[i].x[k] - pk[i].x[e]) >= 1023 || abs(pk[i].y[k] - pk[i].y[e]) >= 511;
    }
    return n;
}
static void draw(void) { tp_scene_draw(&cpu, TP_HOOK_WORLD); }

static void test_drawing(void) {
    tt_section("scenery file: drawn as the camera sees it");
    enter_level(0, 64u);
    CHECK(tp_custom_scenery() != NULL, "the level loaded has a scenery file");
    w32(TP_BUCKETS + 8u * 62u, PACKET); w32(TP_BUCKETS + 8u * 62u + 4u, PACKET); w32(PACKET, 0x04000000u);     /* Jim, say */
    draw(); look();
    CHECK(!broken && npk > 6, "%d packets, %d chains broken", npk, broken);
    CHECK(count(WALL) == 1 && count(GLASS) == 1 && count(SKY) == 1 && count(KINDS) == 1, "each once, and the game's own packet still there");
    CHECK(!count(BEHIND) && !count(HIDDEN) && !count(BESIDE), "not what is behind the camera, behind the large wall or beside the picture");
    CHECK(count(LARGE) > 1 && count(FLOOR) > 0, "the large wall in %d pieces, the floor under the camera in %d", count(LARGE), count(FLOOR));
    CHECK(stray_corners() == 0, "%d corners or edges the chip would not take", stray_corners());
    const packet *w = one(WALL), *g = one(GLASS), *s = one(SKY), *b = one(BLACK);
    if (w && g && s) {
        static const int at[3][2] = { { 176, 184 }, { 336, 184 }, { 256, 56 } };          /* 500 ahead, 400 to the screen */
        int right = 0, uv = 0;
        for (int k = 0; k < 3; ++k) for (int c = 0; c < 3; ++c) if ((w->color[k] >> 8 & 255u) == 50u + 60u * (unsigned)c) {
            right += w->x[k] == at[c][0] && w->y[k] == at[c][1];
            uv += (w->uv[k] & 0xFFFFu) == mf[1].uv[c];                                    /* tick 4, a picture lasts 4: the second one */
        }
        CHECK(right == 3 && uv == 3, "the wall's corners where they belong (%d of 3), its moving texture at the right picture (%d of 3)", right, uv);
        CHECK(w->uv[0] >> 16 == 0x7A01u && w->uv[1] >> 16 == 0x0095u, "its palette and page");
        CHECK(w->command == 0x34u && g->command == 0x36u && s->command == 0x30u, "the commands: %02X %02X %02X", w->command, g->command, s->command);
        CHECK(w->bucket == 62 && g->bucket == 62 && w < g && s->bucket == (int)TP_BUCKET_LAST && s == pk, "the glass after the wall it is on, the sky before all");
        CHECK(b == pk + 1 && b->bucket == (int)TP_BUCKET_LAST && b->x[0] >= 246 && b->x[0] <= 266 && b->y[0] >= 110 && b->y[0] <= 130, "a doorway's black is over the sky, where it stands in the level");
    }
    CHECK(tp_r32(TP_BUCKETS + 8u * 62u + 4u) == PACKET, "a bucket the game had filled keeps its last packet");
    int floor_wrong = 0, wall_wrong = 0;
    for (int y = 2; y < 240; y += 4) for (int x = 2; x < 512; x += 4) {
        const int here = on_floor(x, y);
        wall_wrong += !covered(LARGE, x, y);
        if (here == on_floor(x - 2, y) && here == on_floor(x + 2, y) && here == on_floor(x, y - 2) && here == on_floor(x, y + 2)) floor_wrong += covered(FLOOR, x, y) != here;
    }
    CHECK(floor_wrong == 0 && wall_wrong == 0, "the pieces cover what the whole would: floor wrong at %d places, wall at %d", floor_wrong, wall_wrong);
    CHECK(tp_r8(SA + TP_RB_BACK) == 10u && tp_r8(SB + TP_RB_BACK + 2u) == 30u && tp_r32(TP_SKY_ON) == 0u, "the room's color behind, the donor level's sky off");
    CHECK(pk[0].at >= 0x80800000u && fake_ranges[0].start && fake_ranges[0].bytes, "the packets are in the GPU DMA aperture, and the framework knows");
    CHECK(same_ram(draw), "asked again before the picture is shown: nothing is linked twice");

    tt_section("scenery file: the other buffer, widescreen, other rooms, the scenery off");
    const uint32_t a = pk[0].at;
    empty(); w32(TP_GP + TP_GP_RENDER_CUR, SB); fake_set_margin(85); draw(); look();
    CHECK(!broken && pk[0].at != a && fake_ranges[1].start != fake_ranges[0].start, "the next picture's packets lie in a buffer of their own");
    CHECK(count(BESIDE) == 1 && stray_corners() == 0, "at 16:9 what is beside the 4:3 picture is drawn too");
    empty(); w32(TP_GP + TP_GP_RENDER_CUR, SA); fake_set_margin(0); eye(1000, 1000, 2100); draw(); look();
    CHECK(!count(SKY) && !count(BLACK) && tp_r8(SA + TP_RB_BACK) == 0u, "outside every room: black, no sky");
    eye(EYE[0], EYE[1], EYE[2]); empty(); w32(TP_GP + TP_GP_RENDER_CUR, SB); w32(TP_WORLD_HIDDEN, 1u); draw(); look();
    CHECK(npk == 0, "the game hides its world: nothing drawn");
    w32(TP_WORLD_HIDDEN, 0u);

    tt_section("scenery file: Smooth Motion and the wobble fix get the same places");
    memset(&ft, 0, sizeof ft); fake_corners.on = 1; fake_corners.n = fake_corners.wrong = 0; g_psx_motion_on = 1; g_psx_motion_ra = 0x1234u;
    empty(); w32(TP_GP + TP_GP_RENDER_CUR, SA); draw(); look();
    int told = 0;
    for (int i = 0; i < npk; ++i) for (int k = 0; k < 3; ++k)
        for (int n = 0; n < ft.words; ++n) if (ft.addr[n] == pk[i].spot[k] && ft.sxy[n] == tp_r32(pk[i].spot[k])) { ++told; break; }
    CHECK(told == 3 * npk && npk > 4, "Smooth Motion: %d of %d corners", told, 3 * npk);
    CHECK(fake_corners.n == 3u * (uint32_t)npk && !fake_corners.wrong, "the wobble fix: %u of %d corners, %u that don't fit their packet", fake_corners.n, 3 * npk, fake_corners.wrong);
    CHECK(g_psx_motion_ra == 0x1234u, "the game's own return address is back for Smooth Motion");
    fake_corners.on = 0; g_psx_motion_on = 0;
    CHECK(fake_stray_writes() == 0u, "no writes outside RAM and our memory");
}

/* ---- Jim and the crates ---- */
#define CRATE 0x80160000u
static void jim(uint32_t state, uint32_t floor, int x, int y, int z) {
    w32(TP_JIM_STATE, state); w32(TP_JIM_FLOOR, floor);
    w16(TP_PLAYER_POS, (uint16_t)x); w16(TP_PLAYER_POS + 2u, (uint16_t)y); w16(TP_PLAYER_POS + 4u, (uint16_t)z);
}
static int jim_at(int x, int y, int z) { return tp_s16(TP_PLAYER_POS) == x && tp_s16(TP_PLAYER_POS + 2u) == y && tp_s16(TP_PLAYER_POS + 4u) == z; }
static void test_wedged(void) {
    tt_section("scenery file: a wedged Jim is let out, crates are as large as they look");
    enter_level(0, 64u);
    w32(TP_GAME_STATE, TP_STATE_PLAY); w16(TP_JIM_STICK, 0x8080u); w16(TP_PAD_RAW, 0xFFFFu);
    for (int k = 0; k <= 40; ++k) { jim(TP_JIM_ON_GROUND, 4u, 200 + 20 * k, 1000, 1032); draw(); }        /* a walk to 1000 */
    for (int again = 0; again < 3; ++again) {                /* the last places are at the gap's edge: the next step leads in again */
        int n = 0;
        jim(TP_JIM_SLIDING, 0x210u, 1060, 1000, 1000);
        while (n < 60 && jim_at(1060, 1000, 1000)) { ++n; draw(); }
        const int x = tp_s16(TP_PLAYER_POS);
        CHECK(n >= 15 && n < 20 && x <= 932 && x > 800 && jim_at(x, 1000, 1032), "hung in one place for %d pictures, then back where Jim stood: %d", n, x);
        CHECK((int)tp_r32(TP_JIM_POS_FX_1) == x * 4096 && tp_s16(TP_PLAYER_PREV_POS) == x, "in every copy of Jim's place");
        for (int k = x; k <= 1000; k += 20) { jim(TP_JIM_ON_GROUND, 4u, k, 1000, 1032); draw(); }
    }
    int moved = 0, n = 0;
    w16(TP_JIM_CONTACTS, 16u);
    for (int k = 0; k < 60; ++k) { jim(TP_JIM_ON_GROUND, 4u, 1060, 1000, 1020); draw(); moved += !jim_at(1060, 1000, 1020); }
    w8(TP_JIM_STICK, 0xFF); w16(TP_JIM_CONTACTS, 3u);
    for (int k = 0; k < 60; ++k) { jim(TP_JIM_ON_GROUND, 4u, 1060, 1000, 1020); draw(); moved += !jim_at(1060, 1000, 1020); }
    w16(TP_JIM_CONTACTS, 16u);
    for (int k = 0; k < 60; ++k) { jim(k & 1 ? TP_JIM_ON_GROUND : TP_JIM_SLIDING, 4u, 1060, 1000, 1020); draw(); moved += !jim_at(1060, 1000, 1020); }
    CHECK(!moved, "on the ground: not while the stick is let go, not at a wall or under a pipe Jim runs against (%d times)", moved);
    w8(TP_JIM_STICK, 0x80); w16(TP_PAD_RAW, (uint16_t)~TP_BTN_LEFT); jim(TP_JIM_ON_GROUND, 4u, 1060, 1000, 1020);
    while (n < 60 && jim_at(1060, 1000, 1020)) { ++n; draw(); }
    CHECK(n >= 15 && n < 20 && tp_s16(TP_PLAYER_POS) <= 932 && tp_s16(TP_PLAYER_POS + 4u) == 1032, "pushed back, and Jim stays: after %d pictures put back to %d", n, tp_s16(TP_PLAYER_POS));
    w16(TP_PAD_RAW, 0xFFFFu); w16(TP_JIM_CONTACTS, 3u); moved = 0;
    for (int k = 0; k < 60; ++k) {                           /* a jump: 72 up in the first tick, 9 less in each one after it */
        const int t = k % 17, z = 1032 + 72 * t - 9 * t * (t - 1) / 2;
        jim(t ? TP_JIM_IN_AIR : TP_JIM_ON_GROUND, t ? 0u : 4u, 1000 + k, 1000, z); draw();
        moved += !jim_at(1000 + k, 1000, z);
    }
    for (int k = 0; k < 60; ++k) { jim(TP_JIM_ON_GROUND, 4u, 1500, 1000, 1032); draw(); moved += !jim_at(1500, 1000, 1032); }
    w32(TP_GAME_STATE, TP_STATE_PROMPT);
    for (int k = 0; k < 60; ++k) { jim(TP_JIM_IN_AIR, 0u, 1500, 1000, 1200); draw(); moved += !jim_at(1500, 1000, 1200); }
    CHECK(!moved, "not in a jump, not on the ground, not in the pause menu: put elsewhere %d times", moved);
    w32(TP_GAME_STATE, TP_STATE_PLAY);
    int out = 0;
    for (int k = 0; k < 60; ++k) { jim(TP_JIM_IN_AIR, 0u, 9000, 1000, 1200); draw(); out += jim_at(9000, 1000, 1264); moved += !jim_at(9000, 1000, 1200) && !jim_at(9000, 1000, 1264); }
    CHECK(out && !moved, "a save state with a wedged Jim: over the gap (%d times), not to a place from before it (%d times)", out, moved);

    static const int16_t size[3] = { 4096, 2867, 0 };        /* facing x: as the game has it, smaller; the third is smaller and faces +y */
    for (uint32_t k = 0; k < 3u; ++k) {
        w8(CRATE + 0x80u * k + TP_ENT_KIND, 2u); w32(CRATE + 0x80u * k + TP_ENT_NEXT, k < 2u ? CRATE + 0x80u * (k + 1u) : 0u);
        w16(CRATE + 0x80u * k + TP_ENT_FACE, (uint16_t)size[k]); w16(CRATE + 0x80u * k + TP_ENT_FACE + 2u, k == 2u ? 2867u : 0u);
        w16(CRATE + 0x80u * k + TP_ENT_UP, k == 1u ? 2699u : 4096u);
    }
    w16(TP_BREAKABLE_KINDS + 24u, 90u); w16(TP_BREAKABLE_KINDS + 26u, 120u); w32(TP_BREAKABLE_HEAD, CRATE); draw();
    CHECK(tp_r16(CRATE + TP_ENT_RADIUS) == 90u && tp_r16(CRATE + TP_ENT_HEIGHT) == 120u, "a crate of the game's own size keeps its body");
    CHECK(tp_r16(CRATE + 0x80u + TP_ENT_RADIUS) == 63u && tp_r16(CRATE + 0x80u + TP_ENT_HEIGHT) == 79u, "a smaller one's is smaller");
    CHECK(tp_r16(CRATE + 0x100u + TP_ENT_RADIUS) == 63u && tp_r16(CRATE + 0x100u + TP_ENT_HEIGHT) == 120u, "whichever way it faces");
}

/* ---- solid ---- */
static int listed[1024], nlisted;                            /* a question's answer: the numbers in the game's list */
static void ask(uint32_t hook, int x, int y, int z, int tx, int ty, int tz, int radius) {
    const int from[3] = { x, y, z }, to[3] = { tx, ty, tz };
    for (uint32_t k = 0; k < 3u; ++k) {
        w16(ASK + 2u * k, (uint16_t)from[k]); w16(ASK + 8u + 2u * k, (uint16_t)to[k]);
        w16(ASK + 16u + 2u * k, (uint16_t)(from[k] >> (k == 2u ? 11 : 10)));
    }
    memcpy(fake_scratch() + (TP_SWEEP_RADIUS & 0x3FFu), &radius, 4);
    if (hook == TP_HOOK_SWEEP_CELL)      { cpu.gpr[4] = ASK; cpu.gpr[5] = ASK + 8u; cpu.gpr[6] = ASK + 16u; }
    else if (hook == TP_HOOK_RAY_CELL)   { cpu.gpr[4] = ASK; cpu.gpr[5] = (uint32_t)(tz - z); cpu.gpr[6] = ASK + 16u; w32(cpu.gpr[29] + 0x14u, (uint32_t)radius); }
    else if (hook == TP_HOOK_PROBE_CELL) { cpu.gpr[4] = ASK + 16u; cpu.gpr[7] = ASK; w32(cpu.gpr[29] + 0x10u, (uint32_t)radius); }
    else                                 { cpu.gpr[4] = ASK; cpu.gpr[6] = (uint32_t)radius; }
    tp_scene_solid(&cpu, hook);
    for (nlisted = 0; nlisted < 1024 && tp_r16(LIST + 2u * (uint32_t)nlisted) != 0xFFFFu; ++nlisted) listed[nlisted] = tp_r16(LIST + 2u * (uint32_t)nlisted);
}
static int face_in(uint32_t s) { return tp_r16(NORMALS + 8u * s + 6u); }
static int tables_wrong(void) {                              /* numbers whose face is not the file's, or joined to another than the file says */
    int wrong = 0;
    for (uint32_t s = 0; s < slots; ++s) {
        const int f = face_in(s);
        int bad = 0;
        if (f == 0xFFFF) continue;
        for (uint32_t k = 0; k < 3u; ++k) {
            const uint32_t v = VERTICES + 8u * tp_r16(TABLES + 16u * s + 2u * k), to = tp_r16(TABLES + 16u * s + 8u + 2u * k);
            for (uint32_t j = 0; j < 3u; ++j) bad |= tp_s16(v + 2u * j) != mp[ms[f].v[k]].p[j];
            bad |= to != 0xFFFFu && (to >= slots || face_in(to) != ms[f].beside[k]);
        }
        wrong += bad;
    }
    return wrong;
}
static int is_listed(int f) { for (int i = 0; i < nlisted; ++i) if (face_in((uint32_t)listed[i]) == f) return 1; return 0; }
static double off(int f, double x, double y) {               /* how far a place on the floor is from a face of it */
    double most = 1e9;
    int left = 0, right = 0;
    for (int k = 0; k < 3; ++k) {
        const int16_t *a = mp[ms[f].v[k]].p, *b = mp[ms[f].v[(k + 1) % 3]].p;
        const double ex = b[0] - a[0], ey = b[1] - a[1], s = fmax(0.0, fmin(1.0, ((x - a[0]) * ex + (y - a[1]) * ey) / (ex * ex + ey * ey)));
        most = fmin(most, hypot(a[0] + s * ex - x, a[1] + s * ey - y));
        if (ex * (y - a[1]) - ey * (x - a[0]) >= 0.0) ++left;
        if (ex * (y - a[1]) - ey * (x - a[0]) <= 0.0) ++right;
    }
    return left == 3 || right == 3 ? 0.0 : most;
}
static int missed(double x, double y, double radius) {       /* faces of the floor within the radius of a place that are not in the list, and ones not joined */
    int n = 0;
    for (int f = 0; f < FACES; ++f) n += off(f, x, y) < radius + 0.01 && !is_listed(f);
    for (int i = 0; i < nlisted; ++i) for (uint32_t k = 0; k < 3u; ++k) {
        const int b = ms[face_in((uint32_t)listed[i])].beside[k];
        if (b != 0xFFFF && is_listed(b) && tp_r16(TABLES + 16u * (uint32_t)listed[i] + 8u + 2u * k) == 0xFFFFu) ++n;
    }
    return n;
}

static void test_solid(void) {
    tt_section("scenery file: the solid faces near a question are in the game's tables");
    enter_level(0, 64u);
    ask(TP_HOOK_SWEEP_CELL, 500, 500, 940, 530, 500, 930, 32);
    CHECK(nlisted > 0 && nlisted <= 12 && missed(524, 500, 32) == 0 && tables_wrong() == 0, "a step that meets the floor at 524, 500: %d faces near it, %d missed, %d wrong", nlisted, missed(524, 500, 32), tables_wrong());
    int n = nlisted, was[1024], kept = 1;
    memcpy(was, listed, sizeof was);
    for (int k = 0; k < n; ++k) was[k] = face_in((uint32_t)listed[k]);
    ask(TP_HOOK_RAY_CELL, 700, 500, 1200, 700, 500, 700, 0);
    CHECK(nlisted > 0 && missed(700, 500, 0) == 0 && tables_wrong() == 0, "straight down: %d faces", nlisted);
    ask(TP_HOOK_PROBE_CELL, 800, 800, 930, 0, 0, 0, 60);
    CHECK(nlisted > 0 && missed(800, 800, 60) == 0 && tables_wrong() == 0, "the camera's sphere: %d faces", nlisted);
    ask(TP_HOOK_TOUCH_CELL, 850, 800, 930, 0, 0, 0, 60);
    CHECK(nlisted > 0 && missed(850, 800, 60) == 0 && tables_wrong() == 0, "its other question: %d faces", nlisted);
    ask(TP_HOOK_SWEEP_CELL, 500, 500, 940, 530, 500, 930, 32);
    for (int k = 0; k < n; ++k) kept = kept && k < nlisted && face_in((uint32_t)listed[k]) == was[k];
    CHECK(kept && nlisted == n, "asked again: the same faces under the same numbers");
    ask(TP_HOOK_SWEEP_CELL, 500, 500, 1400, 530, 500, 1400, 32);
    CHECK(nlisted == 0, "high above: none (%d)", nlisted);
    ask(TP_HOOK_SWEEP_CELL, 500, 500, 930, 530, 500, 930, 32);
    n = nlisted;
    ask(TP_HOOK_SWEEP_CELL, 500, 500, 930, 530, 500, 940, 32);
    CHECK(!n && !nlisted, "along the floor and up from it: none, as in the game's own test (%d, %d)", n, nlisted);
    ask(TP_HOOK_SWEEP_CELL, 500, 500, 880, 530, 500, 850, 32);
    CHECK(nlisted == 0, "under it, seen from behind: none (%d)", nlisted);
    ask(TP_HOOK_SWEEP_CELL, 440, 500, 940, 440, 500, 860, 32);
    CHECK(nlisted > 0 && nlisted < 7 && missed(440, 500, 32) == 0, "through it: only what lies within the radius of where it meets the floor (%d)", nlisted);

    tt_section("scenery file: past the edge of a steep face");
    for (int jim_moves = 0; jim_moves < 2; ++jim_moves) {
        w32(TP_MOVE_FLAGS, jim_moves ? TP_MOVE_JIM : 0u);
        ask(TP_HOOK_SWEEP_CELL, 3490, 280, 932, 3490, 308, 923, 32);
        const int pipe = is_listed(PIPE), ground = missed(3490, 280, 32) == 0;
        ask(TP_HOOK_SWEEP_CELL, 3490, 572, 932, 3490, 600, 923, 32);
        const int step = is_listed(STEP);
        ask(TP_HOOK_SWEEP_CELL, 3490, 870, 932, 3490, 898, 923, 32);
        const int high = is_listed(HIGH);
        ask(TP_HOOK_SWEEP_CELL, 3490, 280, 950, 3490, 300, 905, 32);
        const int falling = is_listed(PIPE);
        if (jim_moves) CHECK(!pipe && !step && ground && high && falling, "Jim walks over a pipe's side level with the ground and a step of 6, not through a wall, and in a fall nothing changes (%d %d %d %d %d)", pipe, step, ground, high, falling);
        else           CHECK(pipe && step && ground && high && falling, "anything else meets them as in the game (%d %d %d %d %d)", pipe, step, ground, high, falling);
    }
    ask(TP_HOOK_SWEEP_CELL, 3490, 595, 934, 3490, 560, 925, 32);
    CHECK(!is_listed(STEP), "down the step again: seen from behind");
    ask(TP_HOOK_SWEEP_CELL, 3490, 1170, 932, 3490, 1198, 923, 32);
    CHECK(is_listed(OVER), "a pipe at Jim's chest, over the ball: not through it");
    ask(TP_HOOK_SWEEP_CELL, 3490, 868, 988, 3490, 896, 979, 32);
    CHECK(is_listed(HIGH), "over the wall, but not on ground: as in the game");
    w32(TP_MOVE_FLAGS, 0u);

    tt_section("scenery file: a walk over more faces than the tables hold, and a save state in between");
    int bad = 0, most = 0;
    static uint8_t state[0x200000];
    int state_n = 0, state_list[1024];
    for (int k = 0; k < 400; ++k) {
        const int x = 100 + k * 8, y = 1750 + (int)(1500.0 * sin(k * 0.05));
        ask(k & 1 ? TP_HOOK_PROBE_CELL : TP_HOOK_SWEEP_CELL, x, y, 930, x + 8, y, 929, 32);
        for (int q = 0; q < nlisted; ++q) bad += face_in((uint32_t)listed[q]) == 0xFFFF;
        if ((x >> 10) == ((x + 8) >> 10)) bad += missed(x, y, 0);
        bad += tables_wrong();
        if (nlisted > most) most = nlisted;
        if (k == 150) { memcpy(state, fake_ram(), sizeof state); state_n = nlisted; memcpy(state_list, listed, sizeof state_list); }
    }
    CHECK(bad == 0, "400 steps, at most %d faces near one: %d wrong", most, bad);
    memcpy(fake_ram(), state, sizeof state);                 /* the state is loaded: other faces under the same numbers */
    const int x = 100 + 150 * 8, y = 1750 + (int)(1500.0 * sin(150 * 0.05));
    ask(TP_HOOK_SWEEP_CELL, x, y, 930, x + 8, y, 929, 32);
    CHECK(tables_wrong() == 0 && missed(x, y, 0) == 0, "a save state loaded: %d wrong, %d missed", tables_wrong(), missed(x, y, 0));
    int same = nlisted == state_n;
    for (int k = 0; same && k < state_n; ++k) same = listed[k] == state_list[k];
    CHECK(same, "and the faces the game remembers keep their numbers");

    tt_section("scenery file: a question near more faces than fit");
    ask(TP_HOOK_TOUCH_CELL, 1750, 1750, 930, 0, 0, 0, 1000);
    CHECK(nlisted == 64 && tables_wrong() == 0, "as many as there are numbers (%d), all whole (%d wrong)", nlisted, tables_wrong());
    CHECK(fake_stray_writes() == 0u, "no writes outside RAM and our memory");
}

static void all_hooks(void) {
    static const uint32_t hooks[4] = { TP_HOOK_SWEEP_CELL, TP_HOOK_RAY_CELL, TP_HOOK_PROBE_CELL, TP_HOOK_TOUCH_CELL };
    draw();
    for (int k = 0; k < 4; ++k) tp_scene_solid(&cpu, hooks[k]);
}
static int refused(void (*spoil)(void)) {                    /* the other level's file, spoiled: read, and nothing of it used */
    make(); spoil();
    fake_disc_file("\\D1\\OTHER.GEO", file, size);
    enter_level(1, 64u);
    const int still = same_ram(all_hooks);
    const int said = tp_log_recent(0) && strstr(tp_log_recent(0), "scenery file \\D1\\OTHER.GEO;1") != NULL;
    make();
    fake_disc_file("\\D1\\SCENE.GEO", file, size);           /* the good one again, so that the next one is read anew */
    enter_level(0, 64u); draw();
    return still && said;
}
static void a_word(uint32_t at, uint32_t v) { memcpy(file + at, &v, 4); }
static void spoil_name(void) { file[0] = 'X'; }
static void spoil_version(void) { a_word(4, 2u); }
static void spoil_end(void) { size -= 8u; }
static void spoil_count(void) { a_word(8, 0x40000000u); }
static void spoil_corner(void) { const uint16_t v = 999; memcpy(file + 48u + nv * sizeof *mv, &v, 2); }
static void spoil_face(void) { const uint16_t v = 0x7000; memcpy(file + size - sizeof mn - sizeof ms, &v, 2); }
static void spoil_frame(void) { a_word(48u + nv * (uint32_t)sizeof *mv + nt * (uint32_t)sizeof *mt + 4u, 77u); }

void test_scene(void) {
    static const char *const levels[3][7] = {
        { "scene", "\\D1\\SCENE.WAD;1", "\\D1\\SCENE.INF;1", "6", NULL, "treasureplanet.levels", "\\D1\\SCENE.GEO;1" },
        { "other", "\\D1\\OTHER.WAD;1", "\\D1\\OTHER.INF;1", "6", NULL, "treasureplanet.levels", "\\D1\\OTHER.GEO;1" },
        { "plain", "\\D1\\PLAIN.WAD;1", "\\D1\\PLAIN.INF;1", "6", NULL, "treasureplanet.levels" },
    };
    tt_section("scenery file: no level that has one");
    fake_reset(); fake_gpu_dma(1); fake_set_margin(0);
    fake_set_level_records(levels + 2, 1);
    CHECK(tp_custom_count() == 1 && !tp_custom_has_scenery(), "one level, without");
    tp_scene_activate();
    enter_level(0, 64u);
    CHECK(tp_custom_scenery() == NULL && same_ram(all_hooks), "in it nothing changes");
    w32(TP_LEVEL_CUR, 5u); tp_custom_release();
    fake_set_level_records(levels, 3);
    CHECK(tp_custom_count() == 3 && tp_custom_has_scenery(), "three levels, two with a scenery file");
    make();
    fake_disc_file("\\D1\\SCENE.GEO", file, size);
    tp_scene_activate(); tp_scene_activate();                /* the framework may activate again */
    test_drawing();
    test_wedged();
    test_solid();

    tt_section("scenery file: other levels stay as they are, and files that aren't right are left alone");
    enter_level(0, 64u); w32(TP_LEVEL_CUR, 5u);
    CHECK(tp_custom_scenery() == NULL && same_ram(all_hooks), "one of the game's own levels: nothing changes");
    enter_level(2, 64u);
    CHECK(tp_custom_scenery() == NULL && same_ram(all_hooks), "a custom level without a file: nothing changes");
    enter_level(0, 64u); w16(TP_WORLD_N_REGIONS, 3u);
    CHECK(same_ram(all_hooks), "a world record with scenery of its own: nothing changes");
    CHECK(refused(spoil_name) && refused(spoil_version) && refused(spoil_end) && refused(spoil_count), "another kind of file, a later version, cut short, a count too high");
    CHECK(refused(spoil_corner) && refused(spoil_face) && refused(spoil_frame), "numbers that point outside their tables");
    enter_level(0, 64u); draw(); look();
    CHECK(count(WALL) == 1, "the good one still works");
    CHECK(fake_stray_writes() == 0u, "no writes outside RAM and our memory");
    tp_custom_release();
    fake_disc_file(NULL, NULL, 0u);
    fake_reset();
}
