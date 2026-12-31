/* test_sixty.c - Smooth Motion (tp_sixty.c): two made-up pictures go in as the motion record would have kept them, and the
 * picture in between is checked corner by corner. A small GTE stands in for the console's. */
#include "tp_test.h"
#include "tp_game.h"
#include "fake_motion.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

extern void tp_sixty_activate(void);
#define SCREEN_H 320                                    /* the view distance */
#define RA_SCENERY 0x80100000u
#define RA_MODEL   0x80045000u
#define RA_SHADOW  0x8001E3CCu                          /* in shadow_model_draw */
#define RA_SPARKLE 0x800875F4u                          /* one vertex each: particle_draw_sprite */
#define RA_SPECK   0x80087754u                          /* another kind of them, in the same row: particle_draw_tile_fogged */
#define RA_FLAME   0x800EB924u                          /* a piece of a racer's trail, 16 corners */
#define RA_BLOB    0x800E2A74u                          /* Morph's: one vertex each too, see-through ones (the next) in between */

/* ---- pictures: the older one (0) is on screen at 0,0, the newer one (1) behind it at 0,256 ---- */
static float turned;                                    /* the camera's turn to the right, in radians, for what begins next */
static int doubled;                                     /* everything drawn twice as large, as the game does in its races: on the screen the same */

static void begin(int which, float camera_x, float camera_y, float camera_z, int slot) {
    PsxMotionPicture *p = &fm.p[which];
    const uint32_t top = which ? 256u : 0u;
    const uint32_t area[3] = { 0xE3000000u | top << 10, 0xE4000000u | 511u | (top + 239u) << 10, 0xE5000000u | top << 11 };
    p->serial = fm.serial + (uint32_t)which;
    p->vertices = p->batches = p->commands = p->blends = 0;
    for (int k = 0; k < 9; ++k) p->user[k] = k % 4 ? 0.0f : 1.0f;             /* the camera looks along z */
    p->user[0] = p->user[8] = floorf(cosf(turned) * 4096.0f) / 4096.0f;
    p->user[6] = floorf(sinf(turned) * 4096.0f) / 4096.0f; p->user[2] = -p->user[6];
    p->user[9] = camera_x; p->user[10] = camera_y; p->user[11] = camera_z;
    p->user[15] = (float)slot;
    p->user_ok = 1;
    for (int k = 0; k < 3; ++k) {
        PsxMotionCommand *c = &p->command[p->commands++];
        memset(c, 0, sizeof *c);
        c->words = 1; c->w[0] = area[k];
    }
}

static void run(int which, int x, int y, int z, uint32_t ra) {               /* a run of vertices; x, y, z: 0 for the scenery */
    PsxMotionPicture *p = &fm.p[which];
    PsxMotionBatch *b = &p->batch[p->batches++];
    memset(b, 0, sizeof *b);
    for (int k = 0; k < 9; ++k) b->rt[k] = ra != RA_SCENERY ? (int16_t)(k % 4 ? 0 : 4096) : (int16_t)(p->user[k] * 4096.0f);
    b->h = SCREEN_H; b->tr[0] = x; b->tr[1] = y; b->tr[2] = z;
    if (doubled) { for (int k = 0; k < 9; ++k) b->rt[k] = (int16_t)(b->rt[k] * 2); for (int k = 0; k < 3; ++k) b->tr[k] *= 2; }
    b->ofx = 256 << 16; b->ofy = 120 << 16; b->first = p->vertices; b->ra = ra;
}

static uint32_t vertex(int which, int x, int y, int z) {                     /* as the game gives it; its tag */
    PsxMotionPicture *p = &fm.p[which];
    PsxMotionBatch *b = &p->batch[p->batches - 1u];
    PsxMotionVertex *v = &p->vertex[p->vertices++];
    v->v[0] = (int16_t)x; v->v[1] = (int16_t)y; v->v[2] = (int16_t)z;
    for (int k = 0; k < 3; ++k) v->p[k] = (float)b->tr[k] + (float)(b->rt[3 * k] * x + b->rt[3 * k + 1] * y + b->rt[3 * k + 2] * z) / 4096.0f;
    v->batch = p->batches - 1u;
    const float q = v->p[2] * 2.0f <= SCREEN_H ? 131071.0f / 65536.0f : SCREEN_H / v->p[2];
    float sx = floorf(256.0f + v->p[0] * q), sy = floorf(120.0f + v->p[1] * q);
    sx = sx < -1024.0f ? -1024.0f : sx > 1023.0f ? 1023.0f : sx; sy = sy < -1024.0f ? -1024.0f : sy > 1023.0f ? 1023.0f : sy;
    v->sxy = ((uint32_t)(int32_t)sx & 0xFFFFu) | ((uint32_t)(int32_t)sy & 0xFFFFu) << 16;
    v->sz = (uint16_t)(v->p[2] < 0.0f ? 0.0f : v->p[2]);
    v->exact[0] = v->exact[1] = PSX_MOTION_NOWHERE;
    if (v->p[2] * 2.0f > SCREEN_H) {
        v->exact[0] = (int32_t)floor((256.0 + (double)v->p[0] * SCREEN_H / v->p[2]) * 65536.0);
        v->exact[1] = (int32_t)floor((120.0 + (double)v->p[1] * SCREEN_H / v->p[2]) * 65536.0);
    }
    ++b->count;
    return p->vertices;
}

static void place_exactly(int which) {                  /* the wobble fix: the last polygon's corners where their vertices are, exactly */
    PsxMotionPicture *p = &fm.p[which];
    const PsxMotionCommand *m = &p->command[p->commands - 1u];
    if (!p->exact) return;
    PsxMotionExact *e = &p->exact[p->commands - 1u];
    e->known = e->left_out = 0;
    for (uint32_t k = 0; k < m->corners; ++k) {
        const uint32_t t = m->tag[k];
        if (!t) continue;
        const PsxMotionVertex *v = &p->vertex[(t & PSX_MOTION_BLENDED ? p->blend[(t & PSX_MOTION_NUMBER) - 1u].own & PSX_MOTION_NUMBER : t & PSX_MOTION_NUMBER) - 1u];
        if (v->exact[0] == PSX_MOTION_NOWHERE) continue;
        e->known |= (uint16_t)(1u << k);
        for (int j = 0; j < 2; ++j) e->at[k][j] = v->exact[j];
        e->depth[k] = v->p[2];
    }
}

static void triangle(int which, uint32_t colour, uint32_t a, uint32_t b, uint32_t c) {
    PsxMotionPicture *p = &fm.p[which];
    PsxMotionCommand *m = &p->command[p->commands++];
    const uint32_t t[3] = { a, b, c };
    memset(m, 0, sizeof *m);
    m->addr = 0x1000u * p->commands; m->words = 4; m->corners = 3; m->w[0] = 0x20000000u | colour;
    for (int k = 0; k < 3; ++k) { m->at[k] = (uint8_t)(1 + k); m->tag[k] = t[k]; m->w[1 + k] = p->vertex[t[k] - 1u].sxy; }
    place_exactly(which);
}

static void letter(int which, uint32_t colour, int x, int y) {               /* a flat thing: a textured square with no vertices */
    PsxMotionPicture *p = &fm.p[which];
    PsxMotionCommand *m = &p->command[p->commands++];
    memset(m, 0, sizeof *m);
    m->addr = 0x1000u * p->commands; m->words = 9; m->corners = 4; m->w[0] = 0x2C000000u | 0x808080u;
    for (int k = 0; k < 4; ++k) {
        m->at[k] = (uint8_t)(1 + 2 * k);
        m->w[1 + 2 * k] = ((uint32_t)(x + (k & 1) * 16) & 0xFFFFu) | (uint32_t)(y + (k >> 1) * 16) << 16;
        m->w[2 + 2 * k] = colour << 4 | (k == 0 ? 0x7F000000u : k == 1 ? 0x001F0000u : 0u);
    }
}

static void mode(int which, uint32_t word) {                                 /* the game's drawing mode (E1) */
    PsxMotionPicture *p = &fm.p[which];
    PsxMotionCommand *m = &p->command[p->commands++];
    memset(m, 0, sizeof *m);
    m->addr = 0x1000u * p->commands; m->words = 1; m->w[0] = word;
}

static void far_off(int which) {                        /* some scenery that nothing is drawn with: it tells the scale */
    PsxMotionPicture *p = &fm.p[which];
    if (p->batches && p->batch[p->batches - 1u].ra == 0x800FFF00u) return;
    run(which, 0, 0, 0, RA_SCENERY);
    p->batch[p->batches - 1u].ra = 0x800FFF00u;
    for (int k = 0; k < 400; ++k) vertex(which, 10 * k - 2000 - (int)p->user[9], -9000 - (int)p->user[10], 20000 + 7 * k - (int)p->user[11]);
}

static int show(void) { if (doubled) { far_off(0); far_off(1); } fm.drawn = fm.thins = 0; fake_advance(1.0 / 60.0); return fm.present ? fm.present(0, 0, 512, 240) : -1; }

/* the drawn polygon of that colour: its corner k; 0 when it wasn't drawn */
static int corner(uint32_t colour, int k, int *x, int *y) {
    for (int i = 0; i < fm.drawn; ++i) {
        const uint32_t *w = fm.draw[i];
        if (w[0] >> 24 != 0x20u || (w[0] & 0xFFFFFFu) != colour) continue;
        *x = (int16_t)(w[1 + k] & 0xFFFFu); *y = (int16_t)(w[1 + k] >> 16);
        return 1;
    }
    return 0;
}

/* the same with the wobble fix: exactly where, in pixels, and how deep; 0: it wasn't drawn, or not exactly */
static int exactly(uint32_t colour, int k, double at[3]) {
    for (int i = 0; i < fm.drawn; ++i) {
        if (fm.draw[i][0] >> 24 != 0x20u || (fm.draw[i][0] & 0xFFFFFFu) != colour) continue;
        for (int j = 0; j < 2; ++j) at[j] = fm.exact[i].at[k][j] / 65536.0;
        at[2] = fm.exact[i].depth[k];
        return fm.exact[i].known >> k & 1;
    }
    return 0;
}

static int project(float x, float z, int centre) { return (int)floorf((float)centre + x * SCREEN_H / z); }

/* ---- a model of n corners in one run: corner k of the older and of the newer picture ---- */
typedef struct { int p[2][3]; } spot;

static int worst_of_model(const spot *s, int n, int from[2]) {               /* the furthest a drawn corner is from halfway, in pixels */
    int worst = 0;
    fake_motion_reset();
    for (int which = 0; which < 2; ++which) {
        begin(which, 0, 0, 0, TP_SLOT_LEVEL1);
        run(which, 0, 0, 1, RA_MODEL);
        const uint32_t first = fm.p[which].vertices + 1u;
        for (int k = from[which]; k < n; ++k) vertex(which, s[k].p[which][0], s[k].p[which][1], s[k].p[which][2] - 1);
        for (int k = from[which]; k + 2 < n; ++k) triangle(which, 0x100u + (uint32_t)k, first + (uint32_t)(k - from[which]), first + (uint32_t)(k + 1 - from[which]), first + (uint32_t)(k + 2 - from[which]));
    }
    if (show() != 1) return 9999;
    for (int k = from[1] > from[0] ? from[1] : from[0]; k + 2 < n; ++k) {
        int want[3][2], near_by[3], left_out = 0, x, y;
        for (int c = 0; c < 3; ++c) {
            const spot *o = &s[k + c];
            const float z = (float)(o->p[0][2] + o->p[1][2]) * 0.5f;
            /* nearer than half the view distance the console draws a corner as if it were there, and the mod what passes the camera as it should look */
            if (z * (doubled ? 2.0f : 1.0f) < 0.5f * SCREEN_H + 20.0f) { left_out = 1; break; }
            want[c][0] = project((float)(o->p[0][0] + o->p[1][0]) * 0.5f, z, 256); want[c][1] = project((float)(o->p[0][1] + o->p[1][1]) * 0.5f, z, 120);
            const int dx = abs(want[c][0] - 256), dy = abs(want[c][1] - 120), out = dx > dy ? dx : dy;
            left_out |= out > 511;                      /* the console draws nothing wider than 1023: it comes in pieces */
            near_by[c] = (int)((float)out / z + 0.5f);  /* close by, a unit of depth is more than a pixel out there */
        }
        for (int c = 0; c < 3 && !left_out; ++c) {
            if (!corner(0x100u + (uint32_t)k, c, &x, &y)) continue;             /* it may have turned away */
            const int dx = abs(x - want[c][0]) - near_by[c], dy = abs(y - want[c][1]) - near_by[c];
            if (dx > worst) worst = dx;
            if (dy > worst) worst = dy;
        }
    }
    return worst;
}

/* numbers at random, the same on every system (rand() isn't: Linux made up other menus than Windows). TP_SEED=<n> tries others */
static uint32_t seed;
static void seeded(uint32_t n) { const char *e = getenv("TP_SEED"); seed = e ? n + 1000u * (uint32_t)atoi(e) : n; }
static int some(int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) & 0x7FFFu) % n; }

static void pictures(void) {
    int x = 0, y = 0;
    static spot s[300];
    uint32_t first = 0;
    tt_section(doubled ? "smooth motion: the picture in between, drawn twice as large (the races)" : "smooth motion: the picture in between");
    fake_reset();
    fake_motion_reset();
    tp_sixty_activate();
    CHECK(fm.present != NULL, "it is on");
    if (!fm.present) return;

    /* the scenery stands, the camera moves 100 to the right; a model runs 40 to the right; a life counter stays */
    for (int w = 0; w < 2; ++w) {
        begin(w, 100.0f * (float)w, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        const uint32_t a = vertex(w, 200 - 100 * w, 50, 2000), b = vertex(w, 600 - 100 * w, 50, 2000), c = vertex(w, 200 - 100 * w, 450, 2000);
        run(w, 40 * w - 100 * w, 0, 1000, RA_MODEL);
        const uint32_t d = vertex(w, 0, 0, 0), e = vertex(w, 50, 0, 0), f = vertex(w, 0, 50, 0);
        triangle(w, 1, a, b, c); triangle(w, 2, d, e, f);
        letter(w, 3, 20, 20);
    }
    CHECK(show() == 1, "a new picture is drawn");
    CHECK(corner(1, 0, &x, &y) && x == 256 + 24 && y == 128, "the scenery is halfway: %d,%d", x, y);
    CHECK(corner(2, 0, &x, &y) && abs(x - project(-30.0f, 1000.0f, 256)) <= 1 && y == 120, "the model is halfway: %d,%d", x, y);
    CHECK(fm.drawn >= 6 && memcmp(fm.draw[5], fm.p[1].command[5].w, 36) == 0, "the counter stays where it is");
    CHECK((fm.draw[0][0] >> 10 & 0x3FFu) == 0u, "it is drawn over the picture on screen, not over the next one");

    CHECK(fm.kept == 0, "its textures lie elsewhere");
    for (int w = 0; w < 2; ++w) {                       /* the flight between Levels 7 and 8: the last picture as a texture over the new one */
        PsxMotionPicture *p = &fm.p[w];
        letter(w, 0, 0, 32);
        uint32_t *page = &p->command[p->commands - 1u].w[4];
        *page = (*page & 0xFFFFu) | (0x120u | (w ? 0u : 0x10u)) << 16;
    }
    CHECK(show() == 1 && fm.kept == 1, "a picture laid over the next one is read as it was, not half drawn over");
    fm.p[1].command[fm.p[1].commands - 1u].w[4] |= 0x10u << 16;
    CHECK(show() == 1 && fm.kept == 1, "...and from its own place nothing needs keeping");
    fm.presents = 1;
    CHECK(show() == 0 && !fm.drawn, "the first showing of a picture is the game's own");
    fm.presents = 2;
    fm.p[1].user[9] = 9000.0f;
    CHECK(show() == 0 && !fm.drawn, "a cut of the camera: nothing in between");

    /* a corner that the game itself put in the middle of an edge, and one weighted so that it lies far beyond the screen: 8 pixels
     * times 30,000 times 30,000 is more than a whole number holds. It must still go out on the side it lies on */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        const uint32_t a = vertex(w, 200, 50, 2000), b = vertex(w, 200, 450, 2000);
        run(w, -50 * w, 0, 1000, RA_MODEL);
        const uint32_t d = vertex(w, 0, 0, 0), e = vertex(w, 50, 0, 0), f = vertex(w, 0, 50, 0);
        PsxMotionPicture *p = &fm.p[w];
        p->blend[p->blends++] = (PsxMotionBlend){ d, d, a, 0.0f };
        p->blend[p->blends++] = (PsxMotionBlend){ d, a, b, 30000.0f };
        p->blend[p->blends++] = (PsxMotionBlend){ 2u | PSX_MOTION_BLENDED, a, b, 30000.0f };
        triangle(w, 7, d, e, f); triangle(w, 8, a, d, b); triangle(w, 9, a, d, b);
        p->command[4].tag[1] = 1u | PSX_MOTION_BLENDED | PSX_MOTION_DERIVED;
        p->command[4].w[2] = (uint32_t)(272 - 8 * w) | 124u << 16;
        p->command[5].tag[1] = 3u | PSX_MOTION_BLENDED | PSX_MOTION_DERIVED;
    }
    double at[3];
    CHECK(show() == 1, "corners the game put there itself: a picture in between");
    if (fm.fine) {                                      /* the wobble fix leaves a split corner at its own vertex's place, which goes from 256 to 240 */
        CHECK(exactly(8, 1, at) && fabs(at[0] - 248.0) < 0.001 && fabs(at[1] - 120.0) < 0.001, "a corner in the middle of an edge, with the fix: at %f,%f", at[0], at[1]);
    } else {
        CHECK(corner(8, 1, &x, &y) && abs(x - 268) <= 1 && y == 124, "a corner in the middle of an edge is halfway too: %d,%d", x, y);
        CHECK(corner(9, 1, &x, &y) && x == 1023, "a corner far beyond the right side is not turned to the left one: %d,%d", x, y);
    }

    /* Jim's shadow: a flat model on the floor that runs 40 to the right and is turned another way round in the next picture. By half a
     * turn its corners would all meet in the middle: it stays as large as it is, halfway along. By a little: a model turns, a shadow of
     * the game's own shadow routine never does (it jumps round with the floor) */
    for (int turn = 0; turn < 4; ++turn) {
        static const int cosine[4] = { -4096, 0, 4056, 4056 }, sine[4] = { 0, 4096, 572, 572 };       /* half a turn, a quarter of one (just over), 8 degrees */
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            run(w, -100 + 40 * w, 100, 800, turn == 3 ? RA_SHADOW : RA_MODEL);
            if (w) {
                int16_t *m = fm.p[w].batch[fm.p[w].batches - 1u].rt;
                m[0] = m[8] = (int16_t)(cosine[turn] - (turn == 1 ? 40 : 0)); m[2] = (int16_t)sine[turn]; m[6] = (int16_t)-sine[turn];
            }
            const uint32_t a = vertex(w, -60, 0, -60), b = vertex(w, 60, 0, -60), c = vertex(w, 0, 0, 60);
            triangle(w, 0xA, a, b, c);
        }
        CHECK(show() == 1, "a shadow that turns: a picture in between");
        for (int k = 0; k < 3; ++k) {
            const PsxMotionVertex *v = &fm.p[1].vertex[k], *u = &fm.p[0].vertex[k];
            const float px = turn != 2 ? v->p[0] - (doubled ? 40.0f : 20.0f) : (v->p[0] + u->p[0]) * 0.5f, pz = turn != 2 ? v->p[2] : (v->p[2] + u->p[2]) * 0.5f;
            CHECK(corner(0xA, k, &x, &y) && abs(x - project(px, pz, 256)) <= 1 && abs(y - project(v->p[1], pz, 120)) <= 1,
                  "%s: corner %d at %d,%d, not %d,%d", turn == 0 ? "half a turn at once" : turn == 1 ? "a quarter of a turn at once" : turn == 2 ? "a small turn" : "the game's own shadow, a small turn", k, x, y, project(px, pz, 256), project(v->p[1], pz, 120));
        }
    }

    /* sparkles, two kinds of them in one row: some end, some begin, wherever in the row; the others go halfway between their own two places */
    seeded(7);
    int swapped = 0;
    for (int round = 0; round < 300; ++round) {
        enum { MOST = 60 };
        static int at[2][MOST][3], there[2][MOST], kind[MOST];
        const int n = 1 + some(MOST), stream = round % 3 == 0;            /* a stream: the first ends and one comes behind the last */
        const int burst = round % 3 == 1 ? 1 + round / 3 % 3 : 0;         /* a token's stars, from one point: the first pictures of that */
        for (int k = 0; k < n; ++k) {
            float to[3], far = 0.0f;
            for (int j = 0; j < 3; ++j) { to[j] = (float)(some(2001) - 1000) + 0.5f; far += to[j] * to[j]; }
            kind[k] = stream || burst ? 0 : some(5) == 0;
            for (int j = 0; j < 3; ++j) {
                at[0][k][j] = some(801) - 400 + (j == 2 ? 1200 : 0);
                at[1][k][j] = at[0][k][j] + some(17) - 8;
                if (burst) for (int w = 0; w < 2; ++w) at[w][k][j] = (j == 2 ? 1200 : 0) + (int)(to[j] / sqrtf(far) * 116.0f * (float)(burst - 1 + w));
            }
            there[0][k] = stream ? k < n - 1 : burst || some(8) != 0;
            there[1][k] = stream ? k > 0 : burst || some(8) != 0;
        }
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            run(w, 0, 0, 1, RA_MODEL);                  /* something else, so that there is always a vertex */
            const uint32_t a = vertex(w, 0, 0, 999), b = vertex(w, 90, 0, 999), c = vertex(w, 0, 90, 999);
            triangle(w, 7, a, b, c);
            for (int k = 0, last = -1; k < n; ++k) if (there[w][k]) {
                if (kind[k] != last) run(w, 0, 0, 1, kind[k] ? RA_SPECK : RA_SPARKLE);
                last = kind[k];
                const uint32_t v = vertex(w, at[w][k][0], at[w][k][1], at[w][k][2] - 1);
                triangle(w, 0x100u + (uint32_t)k, v, v, v);
            }
        }
        CHECK(show() == 1, "round %d: sparkles: a picture in between", round);
        int wrong = 0, own = 0;
        for (int k = 0; k < n; ++k) if (there[1][k] && (there[0][k] || stream)) {
            const int *p1 = at[1][k], *p0 = there[0][k] ? at[0][k] : p1;                    /* a new one: where it begins (if none ended right beside it) */
            const float z = (float)(p0[2] + p1[2]) * 0.5f;
            ++own;
            wrong += !corner(0x100u + (uint32_t)k, 0, &x, &y) || abs(x - project((float)(p0[0] + p1[0]) * 0.5f, z, 256)) > 1 || abs(y - project((float)(p0[1] + p1[1]) * 0.5f, z, 120)) > 1;
        }
        swapped += wrong;                               /* two of them close together may change places */
        CHECK(wrong <= 1, "round %d%s: %d of %d sparkles are not halfway between their own two places", round, stream ? " (a stream)" : burst ? " (a burst)" : "", wrong, own);
    }
    CHECK(swapped <= 3, "%d sparkles in 300 rounds are not halfway between their own two places", swapped);
    if (getenv("TP_SEED")) fprintf(stderr, "    seed %s: sparkles %d\n", getenv("TP_SEED"), swapped);

    /* Morph stretched, flying: each of his blobs is now where the one before it (or behind it) was a picture ago, see-through ones in between */
    for (int speed = -85; speed <= 85; speed += 17) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            for (int k = 1; k < 11; ++k) for (int see = 0; see < 1 + (k > 1 && k < 9); ++see) {
                if (see || k == 1 || (k > 2 && k < 10)) run(w, 0, 0, 1, RA_BLOB + (see ? 132u : 0u));       /* runs of 2, of 1 and of 2 */
                const uint32_t v = vertex(w, speed * w - abs(speed) * k + (see ? abs(speed) / 2 : 0) + 200, 20 * (k & 1), 899);
                triangle(w, 0x100u + (uint32_t)(2 * k + see), v, v, v);
            }
        }
        CHECK(show() == 1, "Morph: a picture in between");
        int off = 0;
        for (int k = 1; k < 11; ++k) for (int see = 0; see < 1 + (k > 1 && k < 9); ++see) {
            const float middle = (float)speed * 0.5f - (float)(abs(speed) * k) + (float)(see ? abs(speed) / 2 : 0) + 200.0f;
            off += !corner(0x100u + (uint32_t)(2 * k + see), 0, &x, &y) || abs(x - project(middle, 900.0f, 256)) > 1;
        }
        CHECK(off == 0, "Morph at %d a picture: %d of 17 blobs are not halfway between their own two places", speed, off);
    }

    /* a row of coins that turn, 150 from one to the next; another one, first in the row, has just come into view (and the last one left it) */
    for (int gone = 0; gone < 2; ++gone) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            for (int coin = 1 - w; coin < 7 - (w && gone); ++coin) {
                const float angle = (float)w * 0.2f + (float)coin;
                run(w, 150 * coin - 500, 0, 1200, RA_MODEL);
                int16_t *m = fm.p[w].batch[fm.p[w].batches - 1u].rt;
                m[0] = m[8] = (int16_t)(cosf(angle) * 4096.0f); m[2] = (int16_t)(sinf(angle) * 4096.0f); m[6] = (int16_t)-m[2];
                const uint32_t a = vertex(w, -50, -50, 0), b = vertex(w, 50, -50, 0), c = vertex(w, 0, 50, 0);
                triangle(w, 0x20u + (uint32_t)coin, a, b, c);
            }
        }
        CHECK(show() == 1, "coins: a picture in between");
        for (int coin = 1; coin < 7 - gone; ++coin) for (int k = 0; k < 2; ++k) {
            const PsxMotionVertex *v = &fm.p[1].vertex[3 * coin + k], *u = &fm.p[0].vertex[3 * (coin - 1) + k];
            const int want = project((v->p[0] + u->p[0]) * 0.5f, (v->p[2] + u->p[2]) * 0.5f, 256);
            CHECK(corner(0x20u + (uint32_t)coin, k, &x, &y) && abs(x - want) <= 1, "coin %d stays by itself: corner %d at %d, not %d", coin, k, x, want);
        }
    }

    /* a crate beside the camera leaves the view; far away another crate, or another small model, comes into it, drawn by the same routine:
     * not the same thing */
    for (int more = 0; more < 24; more += 3) {
        const int near_by = more >= 12, count = 15 + more % 12, other = more % 12 == 9;     /* 1,700 away, or 6,500 */
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            run(w, !w ? 240 : near_by ? -900 : -2447, !w ? 100 : near_by ? -200 : -798, !w ? 300 : near_by ? 1500 : 6233, RA_MODEL);
            const int n = w ? count : 15, large = w && other ? 60 : 80;
            for (int k = 0; k < n; ++k) vertex(w, k & 1 ? large : -large, k & 2 ? large : -large, k & 4 ? large : -large);
            for (int k = 0; k + 2 < n; k += 3) triangle(w, (w ? 0x40u : 0x60u) + (uint32_t)k, (uint32_t)k + 1u, (uint32_t)k + 2u, (uint32_t)k + 3u);
        }
        CHECK(show() == 1, "a crate goes, something else comes: a picture in between");
        int moved = 0;
        for (int i = 0; i < fm.drawn; ++i) for (int k = 0; k < 3 && fm.draw[i][0] >> 24 == 0x20u; ++k) {
            const uint32_t colour = fm.draw[i][0] & 0xFFFFFFu, at = (colour >= 0x60u ? colour - 0x60u : colour - 0x40u) + (uint32_t)k;
            moved += fm.draw[i][1 + k] != fm.p[colour >= 0x60u ? 0 : 1].vertex[at].sxy;
        }
        CHECK(moved == 0, "%s, %d corners, %s: %d corners went on the way to the other thing", other ? "a smaller one" : "a crate", count, near_by ? "1,700 away" : "6,500 away", moved);
    }

    /* a wall right beside the camera, which the newer picture leaves out. The scenery's run is another one there (a block more), so nothing
     * in it is paired. The wall still goes over what it stood before (the hill, a glow) and under what lay over it (another glow, a leaf).
     * And each glow, see-through and without a texture, is mixed as the game mixes it, whatever is drawn before it */
    for (int kind = 0; kind < 3; ++kind) {              /* the wall: right over the hill; over a glow too; see-through without a texture, and mixed its own way */
        const int glass = kind == 2;
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            PsxMotionPicture *p = &fm.p[w];
            const int to = 120 * w;                     /* the camera goes to the left */
            begin(w, (float)-to, 0, 0, TP_SLOT_LEVEL1);
            run(w, 0, 0, 0, RA_SCENERY);
            uint32_t more = 0;
            if (w) { more = vertex(w, -900 + to, 0, 3000); vertex(w, -600 + to, 0, 3000); vertex(w, -900 + to, 300, 3000); }
            const uint32_t hill = vertex(w, -3000 + to, -1200, 3000), h1 = vertex(w, 8000 + to, -1200, 3000), h2 = vertex(w, 3000 + to, 4000, 3000);
            const uint32_t wall = vertex(w, 230 + to, -90, 400), w1 = vertex(w, 830 + to, -90, 400), w2 = vertex(w, 230 + to, 200, 400);
            run(w, to, 0, 1, RA_MODEL);
            const uint32_t m = vertex(w, -300, 0, 2500), m1 = vertex(w, -200, 0, 2500), m2 = vertex(w, -300, 90, 2500);
            const uint32_t a = vertex(w, 200, -40, 390), a1 = vertex(w, 500, -40, 390), a2 = vertex(w, 200, 90, 390);
            triangle(w, 1, m, m1, m2);
            if (w) triangle(w, 2, more, more + 1u, more + 2u);
            triangle(w, 3, hill, h1, h2);
            for (int turn = 0; turn < 2; ++turn) {
                if (turn == (kind == 0)) { mode(w, 0xE1000620u); triangle(w, 4, a, a1, a2); p->command[p->commands - 1u].w[0] |= 0x02000000u; }
                else if (!w) {
                    if (glass) mode(w, 0xE1000640u);
                    triangle(w, 5, wall, w1, w2);
                    PsxMotionCommand *c = &p->command[p->commands - 1u];
                    c->w[0] |= glass ? 0x02000000u : 0x04000000u;
                    if (!glass) {
                        c->words = 7; c->w[5] = c->w[3]; c->w[3] = c->w[2]; c->w[2] = 0x7F000000u; c->w[4] = 0x001F0010u; c->w[6] = 0u;
                        for (int k = 0; k < 3; ++k) c->at[k] = (uint8_t)(1 + 2 * k);
                    }
                }
            }
            triangle(w, 6, a, a1, a2); p->command[p->commands - 1u].w[0] |= 0x02000000u;
            triangle(w, 7, a, a1, a2);
        }
        CHECK(show() == 1, "a wall beside the camera: a picture in between");
        uint32_t set = 0;
        char order[40] = "";
        size_t many = 0;
        for (int i = 0; i < fm.drawn; ++i) {
            const uint32_t word = fm.draw[i][0], op = word >> 24, which = word & 0xFFFFFFu;
            if (op == 0xE1u) set = word;
            if ((op & 0xE4u) == 0x24u) set = (set & ~0x9FFu) | (fm.draw[i][4] >> 16 & 0x9FFu);
            if (op < 0x20u || op >= 0x40u) continue;
            if (many < sizeof order - 1u) order[many++] = (char)('0' + which);
            if (which == 4u || which == 6u) CHECK(set == 0xE1000620u, "glow %u is mixed as %08X", which, set);
            if (which == 5u && glass) CHECK(set == 0xE1000640u, "the glass wall is mixed as %08X", set);
        }
        CHECK(strcmp(order, kind ? "1234567" : "1235467") == 0, "drawn one over the other as it was: %s", order);
    }

    /* a racer's trail: 12 pieces in a ring that stay where they were made and grow; one begins at the board, the oldest one has ended */
    for (int speed = 10; speed <= 70; speed += 10) {
        const int grow = speed < 40 ? 3 : 5;            /* 3: that counts as standing still */
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1 + 8);
            for (int slot = 0; slot < 12; ++slot) {
                const int born = slot <= w ? slot : slot - 12, size = 10 + grow * (w - born);       /* in the ring the new one takes the oldest one's place */
                run(w, -40, 100 + (speed == 50 ? 50 * w : 0), 1000 + speed * born, RA_FLAME);      /* at 50 all of it sinks too */
                uint32_t v[4];
                for (int k = 0; k < 4; ++k) v[k] = vertex(w, (k & 1 ? size : -size), (k & 2 ? size : -size), 0);
                triangle(w, 0x100u + (uint32_t)(born + 12), v[0], v[1], v[2]);
                triangle(w, 0x200u + (uint32_t)(born + 12), v[1], v[2], v[3]);
            }
        }
        CHECK(show() == 1, "a racer's trail: a picture in between");
        int off = 0;
        for (int born = -10; born <= 1; ++born) {
            const float size = born == 1 ? 10.0f : 10.0f + (float)grow * (0.5f - (float)born);
            off += !corner(0x100u + (uint32_t)(born + 12), 0, &x, &y) || abs(x - project(-40.0f - size, (float)(1000 + speed * born), 256)) > 1 ||
                   abs(y - project((speed != 50 ? 100.0f : born == 1 ? 150.0f : 125.0f) - size, (float)(1000 + speed * born), 120)) > 1;
        }
        CHECK(off == 0, "a racer's trail at %d a picture: %d of 12 pieces are not where they were made", speed, off);
    }

    /* the camera drives 200 on; a coin that has just come into view stands where it is, however large everything is drawn */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 200.0f * (float)w, TP_SLOT_LEVEL1 + 8);
        if (!w) continue;
        run(w, 150, 60, 800, RA_MODEL);
        const uint32_t a = vertex(w, 0, 0, 0), b = vertex(w, 50, 0, 0), c = vertex(w, 0, 50, 0);
        triangle(w, 0xB0u, a, b, c);
    }
    CHECK(show() == 1, "a new coin: a picture in between");
    CHECK(corner(0xB0, 0, &x, &y) && abs(x - project(150.0f, 900.0f, 256)) <= 1 && abs(y - project(60.0f, 900.0f, 120)) <= 1,
          "a new coin stands where it is: at %d,%d, not %d,%d", x, y, project(150.0f, 900.0f, 256), project(60.0f, 900.0f, 120));

    /* the trail of Jim's board: two jets, three strips each through the last four places, the newest first, sinking and widening. The board goes
     * 100 on: in between the trail begins where the board is then, and each strip goes along by half a place */
    for (int curve = 0; curve < 2; ++curve) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 500, 0, 0, TP_SLOT_LEVEL1 + 10);
            for (int k = 0; k < 6; ++k) {
                const int jet = k / 3, age = k % 3, tick = w - age;         /* from the place at that tick to the one before */
                const int x1 = 480 + 60 * jet + curve * 8 * tick * tick, x0 = 480 + 60 * jet + curve * 8 * (tick - 1) * (tick - 1);
                run(w, -500, 0, 0, RA_FLAME + 0x80u);
                const uint32_t a = vertex(w, x1 - 5 - 4 * age, 80 + 7 * age, 900 + 100 * tick), b = vertex(w, x1 + 5 + 4 * age, 80 + 7 * age, 900 + 100 * tick);
                const uint32_t c = vertex(w, x0 - 9 - 4 * age, 87 + 7 * age, 800 + 100 * tick), d = vertex(w, x0 + 9 + 4 * age, 87 + 7 * age, 800 + 100 * tick);
                triangle(w, 0xC0u + (uint32_t)k, a, b, c);
                triangle(w, 0xD0u + (uint32_t)k, b, c, d);
            }
        }
        CHECK(show() == 1, "the board's trail: a picture in between");
        for (int k = 0; k < 6; ++k) for (int c = 0; c < 3; ++c) {
            const PsxMotionVertex *v = &fm.p[1].vertex[4 * k + c], *u = &fm.p[0].vertex[4 * k + c];
            const float px = (v->p[0] + u->p[0]) * 0.5f, py = (v->p[1] + u->p[1]) * 0.5f, pz = (v->p[2] + u->p[2]) * 0.5f;
            CHECK(corner(0xC0u + (uint32_t)k, c, &x, &y) && abs(x - project(px, pz, 256)) <= 1 && abs(y - project(py, pz, 120)) <= 1,
                  "the board's trail, strip %d, corner %d: at %d,%d, not %d,%d", k, c, x, y, project(px, pz, 256), project(py, pz, 120));
        }
    }

    /* twelve pieces that lie still and grow. Then others are in view, four of them, and in the next picture another four, 250 further on: the
     * row is too short to tell, but such pieces lay still a moment ago, so none of these was another one before */
    fake_motion_reset();
    first = fm.serial;
    for (int round = 0; round < 3; ++round) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            const int now = round + w;
            begin(w, 500, 0, 0, TP_SLOT_LEVEL1 + 10);
            fm.p[w].serial = first + (uint32_t)now;
            for (int k = 0; k < (now < 2 ? 12 : 4); ++k) {
                run(w, -500, 0, 0, RA_FLAME + 0x40u);                      /* given in the world's own numbers */
                const int z = (now < 2 ? 1200 : now == 2 ? 1900 : 2150) + 40 * k;
                const uint32_t a = vertex(w, 400 - now, 100, z), b = vertex(w, 460 + 3 * now, 100, z + 40), c = vertex(w, 400, 180 + now, z);
                triangle(w, 0xA0u + (uint32_t)k, a, b, c);
            }
        }
        CHECK(show() == 1, "strips: a picture in between");
        for (int k = 0; k < (round == 0 ? 12 : 4); ++k) {
            const PsxMotionVertex *v = &fm.p[1].vertex[3 * k];             /* they grow by one; the camera stands */
            const int want = project(v->p[0], v->p[2], 256);
            CHECK(corner(0xA0u + (uint32_t)k, 0, &x, &y) && abs(x - want) <= 1, "strips, picture %d: %d stays where it is: at %d, not %d", round, k, x, want);
        }
    }

    /* the camera turns on the spot, as in the scenes. Two pieces far off share a corner, given twice in the older picture and once in the newer
     * one; a wall before them at the edge leaves the view: each piece is drawn once, and the wall over them as it was */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        turned = w ? 0.1f : 0.0f;
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        for (int k = 0; k < 24; ++k) vertex(w, 300 * k - 3000, 900, 5000 + 50 * k);
        const uint32_t c = vertex(w, -400, 0, 2000), a = vertex(w, -2400, -700, 2000), b = vertex(w, -2400, 700, 2000);
        const uint32_t again = w ? c : vertex(w, -400, 0, 2000), d = vertex(w, -2000, 1100, 2000);
        triangle(w, 0xD0u, c, a, b);
        triangle(w, 0xD1u, again, b, d);
        if (w) continue;
        const uint32_t e = vertex(w, -405, -200, 600), f = vertex(w, -405, 200, 600), g = vertex(w, -900, 0, 600);
        triangle(w, 0xD2u, e, f, g);
    }
    turned = 0.0f;
    CHECK(show() == 1, "a camera that only turns: a picture in between");
    {
        char order[9] = "";
        for (int i = 0, n = 0; i < fm.drawn && n < 8; ++i)
            if (fm.draw[i][0] >> 24 == 0x20u && (fm.draw[i][0] & 0xFFFFFCu) == 0xD0u) order[n++] = (char)('0' + (fm.draw[i][0] & 3u));
        CHECK(strcmp(order, "012") == 0, "a camera that only turns: each piece once, the wall over them, not %s", order);
        for (uint32_t k = 0; k < 2; ++k)
            CHECK(corner(0xD0u + k, 0, &x, &y) && abs(x - 175) <= 1 && y == 120, "a camera that only turns: half the turn, at %d,%d", x, y);
    }

    /* two pickups 490 apart, far off. The camera turns; one leaves the view, the other one comes in about where the first was on the screen */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        turned = w ? 0.13f : 0.0f;
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, w ? 0 : -100, 0, 3000, RA_MODEL);
        const uint32_t a = vertex(w, 0, 0, 0), b = vertex(w, 80, 0, 0), c = vertex(w, 0, 80, 0);
        triangle(w, 0x90u, a, b, c);
    }
    turned = 0.0f;
    CHECK(show() == 1, "pickups: a picture in between");
    CHECK(corner(0x90, 0, &x, &y) && abs(x - 277) <= 1, "pickups: the one that came in at %d, not 277", x);

    /* two numbers side by side on the level map, which slides away: the neighbour's older place is a little nearer than one's own */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_HUB);
        for (int k = 0; k < 2; ++k) {
            run(w, k ? 163 : 129, k ? 23 : 40, (k ? 1683 : 1691) - 192 * w, RA_MODEL);
            const uint32_t a = vertex(w, -40 - 5 * k, -40, 0), b = vertex(w, 40 + 5 * k, -40, 0), c = vertex(w, 0, 40 + 5 * k, 0);
            triangle(w, 0x80u + (uint32_t)k, a, b, c);
            vertex(w, 20 + k, 0, 0); vertex(w, 0, 20 + k, 0); vertex(w, 20 - k, 20, 0);
        }
        run(w, w ? 656 : -348, -134, w ? 3929 : 3640, RA_MODEL);        /* and one goes while another comes */
        for (int k = 0; k < 6; ++k) vertex(w, 10 * k, 7 * k * k, w);
    }
    CHECK(show() == 1, "numbers: a picture in between");
    for (int k = 0; k < 2; ++k) {
        const int want = project((k ? 163.0f : 129.0f) - 40.0f - 5.0f * (float)k, (k ? 1683.0f : 1691.0f) - 96.0f, 256);
        CHECK(corner(0x80u + (uint32_t)k, 0, &x, &y) && abs(x - want) <= 1, "number %d stays itself: at %d, not %d", k, x, want);
    }

    /* the six flames at a board's jets, 15 from each other, all go 140 away in one picture: each stays itself */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        static const int jet[6][3] = { { 15, 2, -2 }, { 4, 7, 3 }, { -12, 4, 5 }, { -15, -2, 2 }, { -5, -7, -4 }, { 11, -4, -5 } };
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1 + 8);
        for (int k = 0; k < 6; ++k) {
            run(w, jet[k][0] - 40, jet[k][1] + 10 * w, jet[k][2] + 200 + 140 * w, RA_FLAME);
            const uint32_t a = vertex(w, -3, -3, 0), b = vertex(w, 3 + w, -3, 0), c = vertex(w, 0, 3 + 4 * w, 0);
            triangle(w, 0x70u + (uint32_t)k, a, b, c);
        }
    }
    CHECK(show() == 1, "flames: a picture in between");
    for (int k = 0; k < 6; ++k) {
        const PsxMotionVertex *v = &fm.p[1].vertex[3 * k], *u = &fm.p[0].vertex[3 * k];
        const int wx = project((v->p[0] + u->p[0]) * 0.5f, (v->p[2] + u->p[2]) * 0.5f, 256), wy = project((v->p[1] + u->p[1]) * 0.5f, (v->p[2] + u->p[2]) * 0.5f, 120);
        CHECK(corner(0x70u + (uint32_t)k, 0, &x, &y) && abs(x - wx) <= 1 && abs(y - wy) <= 1, "flame %d stays itself: at %d,%d, not %d,%d", k, x, y, wx, wy);
    }

    /* two red orbs fly towards the camera, 114 a picture and 150 beside each other. One is gone in the newer picture, and the other one has a corner
     * less than before: it is still itself, not the one that is gone. And one that appears while another far away goes was not there before */
    for (int kind = 0; kind < 3; ++kind) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            for (int orb = kind == 2; orb < 2 - (kind == 2 && w); ++orb) {
                if (w && !orb) continue;                /* the first in the list is the one that goes */
                run(w, orb ? 80 : -70, 0, 900 - 114 * w, RA_MODEL);
                for (int k = 0; k < 54 - (w && kind); ++k) vertex(w, (k * 7) % 31 - 15, (k * 11) % 29 - 14, (k * 5) % 23 - 11);
                const uint32_t f = fm.p[w].batch[fm.p[w].batches - 1u].first + 1u;
                triangle(w, orb ? 0x30u : 0x31u, f, f + 1u, f + 2u);
            }
            if (kind == 2 && w) {
                run(w, 380, 0, 1300, RA_MODEL);
                for (int k = 0; k < 53; ++k) vertex(w, (k * 7) % 31 - 15, (k * 11) % 29 - 14, (k * 5) % 23 - 11);
                const uint32_t f = fm.p[w].batch[fm.p[w].batches - 1u].first + 1u;
                triangle(w, 0x30u, f, f + 1u, f + 2u);
            }
        }
        CHECK(show() == 1, "orbs: a picture in between");
        const int want = kind == 2 ? project(380.0f - 15.0f, 1300.0f - 11.0f, 256) : project(80.0f - 15.0f, 900.0f - 57.0f - 11.0f, 256);
        CHECK(corner(0x30, 0, &x, &y) && abs(x - want) <= 1, "orbs, %s: at %d, not %d", kind == 2 ? "a new one far off" : kind ? "one with a corner less" : "one gone", x, want);
    }

    /* models that bend: every corner has other numbers in each picture */
    seeded(7);
    for (int round = 0; round < 40; ++round) {
        const int n = 60 + some(200), arm = n - 6;
        int from[2] = { 0, 0 };
        int at[3] = { 0, 0, 900 };
        for (int k = 0; k < n; ++k) {
            for (int j = 0; j < 3; ++j) at[j] += some(61) - 30;
            for (int j = 0; j < 3; ++j) { s[k].p[0][j] = at[j]; s[k].p[1][j] = at[j] + some(9) - 4 + 20; }
        }
        int worst = worst_of_model(s, n, from);
        CHECK(worst <= 1, "round %d: a model that bends is halfway, corner by corner (%d pixels off)", round, worst);
        /* the head of a hammer it swings past the camera: far more in one picture than a thing can run */
        for (int k = arm; k < n; ++k) for (int j = 0; j < 3; ++j) {
            const int part = some(41) - 20 + 60 * (k - arm) * (j == 1);
            s[k].p[0][j] = (j == 0 ? -500 : j == 1 ? -300 : 500) + part;
            s[k].p[1][j] = (j == 0 ? 520 : j == 1 ? 250 : 900) + part;
        }
        worst = worst_of_model(s, n, from);
        CHECK(worst <= 1, "round %d: the hammer it swings stays whole (%d pixels off)", round, worst);
    }

    /* pieces of a block that keep their numbers: some at the front left, as many came at the end */
    int unknown = 0;
    for (int round = 0; round < 20; ++round) {
        const int n = 120, left = 1 + some(6);
        int at[3] = { 0, 0, 2500 };
        fake_motion_reset();
        for (int k = 0; k < n; ++k) for (int j = 0; j < 3; ++j) s[k].p[0][j] = at[j] += some(161) - 80;           /* each near the last one */
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            run(w, 30 * w, 0, 1, RA_MODEL);
            for (int k = 0; k < n; ++k) { const spot *o = &s[(k + left * w) % n]; vertex(w, o->p[0][0], o->p[0][1], o->p[0][2]); }
            for (int k = 0; k + left + 2 < n; k += 3) {
                const uint32_t a = 1u + (uint32_t)(k + left * (1 - w));
                triangle(w, 0x200u + (uint32_t)k, a, a + 1u, a + 2u);
            }
        }
        int worst = show() == 1 ? 0 : 9999;
        for (int k = 0; k + left + 2 < n; k += 3) for (int c = 0; c < 3; ++c) {
            const spot *o = &s[k + left + c];
            if (!corner(0x200u + (uint32_t)k, c, &x, &y)) continue;
            const int d = abs(x - project((float)o->p[0][0] + 15.0f, (float)o->p[0][2] + 1.0f, 256));
            if (d > worst) worst = d;
        }
        /* or it isn't known again (it stays where the newer picture has it) or is taken for one that bends: a few pixels */
        unknown += worst > 1;
        CHECK(worst <= 8, "round %d: %d corners left at the front, others came at the end: the rest is matched by its numbers (%d pixels off)", round, left, worst);
    }
    CHECK(unknown <= 4, "%d of 20 blocks whose front went aren't known again", unknown);
    if (getenv("TP_SEED")) fprintf(stderr, "    seed %s: unknown %d\n", getenv("TP_SEED"), unknown);

    /* a wall right beside the camera, one of its corners behind it: the check for flashes must not stop the picture */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 20.0f * (float)w, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        const uint32_t a = vertex(w, -300, -3000, 4000 - 20 * w), b = vertex(w, -300, 3000, 4000 - 20 * w), c = vertex(w, -300, 0, -200 - 20 * w);
        const uint32_t d = vertex(w, -4000, -3000, 4100 - 20 * w), e = vertex(w, 4000, -3000, 4100 - 20 * w), f = vertex(w, 0, 6000, 4100 - 20 * w);
        triangle(w, 5, d, e, f); triangle(w, 6, a, b, c);
    }
    CHECK(show() == 1, "a wall right beside the camera: the picture in between is shown");

    /* the camera turns on the spot: the sky goes along with it, its big pieces pass beside and behind the camera */
    for (int round = 0; round < 24; ++round) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            turned = (float)round * 0.26f + 0.17f * (float)w;
            begin(w, 500.0f * (float)w, 0, 0, TP_SLOT_LEVEL1);
            run(w, 0, 0, 0, RA_SCENERY);
            for (int k = 0; k < 6; ++k) {
                uint32_t t[4];
                int front = 0;
                for (int c = 0; c < 4; ++c) {
                    const float at = (float)(k + (c & 1)) * 1.0471976f;
                    t[c] = vertex(w, (int)(3000.0f * sinf(at)), c & 2 ? 6000 : -6000, (int)(3000.0f * cosf(at)));
                    front |= fm.p[w].vertex[t[c] - 1u].p[2] > 1.0f;
                }
                if (front) { triangle(w, 0x300u + 2u * (uint32_t)k, t[0], t[1], t[2]); triangle(w, 0x301u + 2u * (uint32_t)k, t[1], t[3], t[2]); }
            }
        }
        CHECK(show() == 1, "round %d: a turn under the open sky has its picture in between", round);
    }
    turned = 0.0f;

    /* at the left edge of the screen something is there in both pictures, but halfway there would be a gap 20 across and 16 high */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        for (int k = 0; k < 2; ++k) {
            const int top = k ? -12 : -600, bottom = k ? 600 : -62;          /* the rows 116 on, and those up to 100 */
            const uint32_t a = vertex(w, -1000, top, 1000), b = vertex(w, 1000, top, 1000), c = vertex(w, -1000, bottom, 1000), d = vertex(w, 1000, bottom, 1000);
            triangle(w, 0x400u + 2u * (uint32_t)k, a, b, c); triangle(w, 0x401u + 2u * (uint32_t)k, b, d, c);
        }
        run(w, w ? -862 : -612, 0, 999, RA_MODEL);      /* a strip between them: from 60 on, then from -20 on */
        const uint32_t a = vertex(w, 0, -70, 0), b = vertex(w, 2000, -70, 1), c = vertex(w, 0, -5, 0), d = vertex(w, 2000, -5, 1);
        triangle(w, 0x410u, a, b, c); triangle(w, 0x411u, b, d, c);
        if (!w) {                                       /* and what filled the rest of it in the older picture */
            run(w, 0, 0, 1000, RA_MODEL + 0x4000u);
            const uint32_t e = vertex(w, -800, -80, 0), f = vertex(w, -500, -80, 0), g = vertex(w, -500, 5, 0);
            triangle(w, 0x420u, e, f, g);
            const uint32_t h = vertex(w, -800, 5, 0);
            triangle(w, 0x421u, e, g, h);
        }
    }
    CHECK(show() == 1 && fm.agains == 1, "a gap at the screen's edge that neither picture has is noticed (%d)", fm.agains);
    int kept = 0;
    for (int row = 104; row < 112; row += 7) {          /* what is cleared before the second try leaves the older picture's there */
        int cleared = 0;
        for (int i = 0; i < fm.drawn; ++i) {
            const uint32_t *w = fm.draw[i];
            if (w[0] >> 24 == 0x28u) cleared |= (int16_t)(w[1] & 0xFFFFu) <= 5 && (int16_t)(w[2] & 0xFFFFu) > 5 && (int16_t)(w[1] >> 16) <= row && (int16_t)(w[3] >> 16) > row;
        }
        kept += !cleared;
    }
    CHECK(kept == 2, "...and filled from the older picture");

    /* a camera that runs past a post right in front of it: only halfway it would fill the screen, for one picture */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        const int at = w ? 1200 : -1200;
        begin(w, (float)at, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        const uint32_t d = vertex(w, -9000 - at, -9000, 9000), e = vertex(w, 9000 - at, -9000, 9000), f = vertex(w, -at, 18000, 9000);
        const uint32_t a = vertex(w, -250 - at, -300, 300), b = vertex(w, 250 - at, -300, 300), c = vertex(w, -250 - at, 300, 300), g = vertex(w, 250 - at, 300, 300);
        triangle(w, 5, d, e, f); triangle(w, 6, a, b, c); triangle(w, 7, b, g, c);
    }
    CHECK(show() == 0, "a post over the whole screen that neither picture has: the game's own picture stays");

    /* the level map: its numbers and names slide over the screen; a menu's lines over a level do the same */
    for (int level = 0; level < 2; ++level) for (int round = 0; round < 3; ++round) {
        fake_motion_reset();
        if (!round) first = fm.serial;
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, level ? TP_SLOT_LEVEL1 : TP_SLOT_HUB);
            fm.p[w].serial = first + (uint32_t)(round + w);       /* three pictures of the same slide, one after the other */
            run(w, 0, 0, 1, RA_MODEL);
            const uint32_t a = vertex(w, 0, 0, 1000), b = vertex(w, 100, 0, 1000), c = vertex(w, 0, 100, 1000);
            triangle(w, 7, a, b, c);
            for (int k = 0; k < 12; ++k) letter(w, 0x30u + (uint32_t)k, 100 + 20 * k - 12 * (w + round), 60);        /* a name: slides 12 to the left */
            for (int k = 0; k < 12; ++k) letter(w, 0x50u + (uint32_t)k, 100 + 20 * k, 200);                          /* a line below: stands */
        }
        CHECK(show() == 1, "a picture of %s", level ? "a level" : "the map");
        int slid = 0, stood = 0;
        for (int i = 0; i < fm.drawn; ++i) if (fm.draw[i][0] >> 24 == 0x2Cu) {
            const int k = (int)(fm.draw[i][2] >> 4 & 0xFFu), at = (int16_t)(fm.draw[i][1] & 0xFFFFu);
            if (k < 0x50) slid += at == 100 + 20 * (k - 0x30) - 12 * round - 6; else stood += at == 100 + 20 * (k - 0x50);
        }
        CHECK(slid == 12 && stood == 12, "%s: the name is halfway, the line below stands: %d and %d of 12", level ? "a level" : "the map", slid, stood);
    }
}

/* ---- flat things: text, panels, counters, bars, fades ---- */
static uint32_t at_xy(int x, int y) { return ((uint32_t)x & 0xFFFFu) | (uint32_t)y << 16; }
static uint32_t glyph(char c) { return (uint32_t)(c & 15) * 10u | (uint32_t)((c >> 4) & 7) * 16u << 8; }

static uint32_t *flat(int which, int corners, int words, uint32_t first) {
    PsxMotionPicture *p = &fm.p[which];
    PsxMotionCommand *m = &p->command[p->commands++];
    memset(m, 0, sizeof *m);
    m->addr = 0x1000u * p->commands; m->words = (uint8_t)words; m->corners = (uint8_t)corners; m->w[0] = first;
    for (int k = 0; k < corners; ++k) m->at[k] = (uint8_t)(1 + k * (first >> 28 == 5u ? 2 : 1));
    return m->w;
}

/* a line of text as the game writes it: from the last letter to the first, 10 wide and 12 high; cut: rows cut off above */
static void line(int which, const char *text, int x, int y, int cut, uint32_t colour) {
    for (int k = (int)strlen(text) - 1; k >= 0; --k) {
        letter(which, 0, 0, 0);
        PsxMotionCommand *m = &fm.p[which].command[fm.p[which].commands - 1u];
        m->w[0] = 0x2C000000u | colour;
        for (int c = 0; c < 4; ++c) {
            m->w[1 + 2 * c] = at_xy(x + 10 * k + 10 * (c & 1), c < 2 ? y + cut : y + 12);
            m->w[2 + 2 * c] = (c == 0 ? 0x1E3C0000u : c == 1 ? 0x002F0000u : 0x12340000u * (uint32_t)(k + which)) | (glyph(text[k]) + (uint32_t)(10 * (c & 1)) + ((uint32_t)(c < 2 ? cut : 12) << 8));
        }
    }
}

static int half_of_it(const char *text, const char *old) {                      /* are half of its letters in the older line, in the same places? */
    const int n = (int)strlen(text), m = (int)strlen(old);
    for (int from = -n; from < m; ++from) {
        int same = 0;
        for (int k = 0; k < n; ++k) same += k + from >= 0 && k + from < m && text[k] == old[k + from];
        if (same * 2 >= n) return 1;
    }
    return 0;
}

static int says(const char *text, int x, int y) {       /* how many letters of the line are drawn just there */
    int n = 0;
    for (int k = 0; text[k]; ++k) for (int i = 0; i < fm.drawn; ++i) {
        const uint32_t *w = fm.draw[i];
        if (w[0] >> 24 != 0x2Cu || (w[2] & 0xFFFFu) != glyph(text[k]) || w[1] != at_xy(x + 10 * k, y)) continue;
        ++n;
        break;
    }
    return n;
}
static const uint32_t *drawn(uint32_t op, int nth) {    /* the drawn command of that kind */
    for (int i = 0; i < fm.drawn; ++i) if (fm.draw[i][0] >> 24 == op && !nth--) return fm.draw[i];
    return NULL;
}

static uint32_t follow;                                 /* not 0: the older picture of the next pair is the newer one of the last */
static void menu(int slot) {                            /* two pictures with a model that stands; what is flat comes after it */
    const uint32_t serial = fm.p[1].serial;
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, slot);
        if (follow) fm.p[w].serial = serial + (uint32_t)w;
        run(w, 0, 0, 1, RA_MODEL);
        const uint32_t a = vertex(w, 0, 0, 1000), b = vertex(w, 100, 0, 1000), c = vertex(w, 0, 100, 1000);
        triangle(w, 7, a, b, c);
    }
}

static void flat_things(void) {
    int x = 0, y = 0;
    tt_section("smooth motion: menus, text, bars and fades");
    fake_reset();
    fake_motion_reset();
    tp_sixty_activate();
    if (!fm.present) return;

    /* the pause menu opens: its lines come from both sides, 32 a picture, from the first picture on */
    menu(TP_SLOT_LEVEL1);
    for (int w = 0; w < 2; ++w) {
        line(w, "Options", 300 - 32 * w, 66, 0, 0); line(w, "Options", 298 - 32 * w, 65, 0, 0x6E6E6E);     /* each with its shadow */
        line(w, "Continue", 100 + 32 * w, 51, 0, 0); line(w, "Continue", 98 + 32 * w, 50, 0, 0x6E6E6E);
        line(w, "Pause Menu", 160, 20, 0, 0x6E6E6E);
    }
    CHECK(show() == 1 && says("Options", 284, 66) == 7 && says("Options", 282, 65) == 7, "a line that slides to the left is halfway, and its shadow");
    CHECK(says("Continue", 116, 51) == 8 && says("Continue", 114, 50) == 8, "a line that slides to the right too");
    CHECK(says("Pause Menu", 160, 20) == 10, "the title stands");

    /* a counter: the digit that changed is there at once, the others stay; the same while the line slides */
    for (int slide = 0; slide < 2; ++slide) {
        menu(TP_SLOT_LEVEL1);
        line(0, "Coins 119", 100, 60, 0, 0x808080); line(1, "Coins 121", 100 + 10 * slide, 60, 0, 0x808080);
        CHECK(show() == 1 && says("Coins 121", 100 + 5 * slide, 60) == 9, "a counter that goes on%s: %d of 9 letters where they belong", slide ? " while it slides" : "", says("Coins 121", 100 + 5 * slide, 60));
    }

    /* the same word twice, and one of them goes: the other has not moved */
    menu(TP_SLOT_LEVEL1);
    line(0, "Off", 200, 50, 0, 0x808080); line(0, "Off", 200, 67, 0, 0x808080); line(1, "Off", 200, 67, 0, 0x808080);
    CHECK(show() == 1 && says("Off", 200, 67) == 3 && says("Off", 200, 58) == 0, "the first of two equal words goes: the second stands");
    menu(TP_SLOT_LEVEL1);                               /* ...or both stand and one more comes above them */
    for (int w = 0; w < 2; ++w) { if (w) line(w, "Off", 200, 33, 0, 0x808080); line(w, "Off", 200, 50, 0, 0x808080); line(w, "Off", 200, 67, 0, 0x808080); }
    CHECK(show() == 1 && says("Off", 200, 33) == 3 && says("Off", 200, 50) == 3 && says("Off", 200, 67) == 3, "one more equal word comes: all three are where they are");

    menu(TP_SLOT_LEVEL1);                               /* a list of equal lines that scrolls by just one of them: each goes along, though the place it comes to had its likeness */
    for (int w = 0; w < 2; ++w) for (int k = 0; k < 3; ++k) line(w, "EMPTY", 200, 50 + 16 * (k + w), 0, 0x808080);
    CHECK(show() == 1 && says("EMPTY", 200, 58) == 5 && says("EMPTY", 200, 74) == 5 && says("EMPTY", 200, 90) == 5, "equal lines that scroll by one line are halfway");

    /* the cursor: a whole line further at once, that is a jump; 5 is a move. Something that flies in is known from its second step on */
    menu(TP_SLOT_LEVEL1);
    line(0, ">", 180, 50, 0, 0x808080); line(1, ">", 180, 67, 0, 0x808080);
    CHECK(show() == 1 && says(">", 180, 67) == 1, "the cursor jumps, as in the game");
    menu(TP_SLOT_LEVEL1);
    line(0, ">", 180, 50, 0, 0x808080); line(1, ">", 176, 50, 0, 0x808080);
    CHECK(show() == 1 && says(">", 178, 50) == 1, "a cursor that sways is halfway");
    for (int round = 0; round < 3; ++round) {
        follow = (uint32_t)round;
        menu(TP_SLOT_LEVEL1);
        for (int w = 0; w < 2; ++w) line(w, "*", 100 + 20 * (round + w), 50, 0, 0x808080);
        for (int again = 0; again < 2; ++again)
            CHECK(show() == 1 && says("*", 100 + 20 * round + (round ? 10 : 20), 50) == 1, "a thing on its own that flies in, step %d%s", round + 1, again ? ", when the game holds the picture for one more screen" : "");
    }
    for (int round = 0; round < 3; ++round) {
        follow = (uint32_t)round;
        menu(TP_SLOT_LEVEL1);
        for (int w = 0; w < 2; ++w) line(w, "*", 40 + 110 * (round + w), 50, 0, 0x808080);
        CHECK(show() == 1 && says("*", 40 + 110 * (round + 1), 50) == 1, "a thing on its own that is 110 further each time: that is no slide, step %d", round + 1);
    }
    follow = 0;
    menu(TP_SLOT_LEVEL1);
    line(0, "No", 180, 50, 0, 0x808080); line(1, "No", 180, 67, 0, 0x808080);
    CHECK(show() == 1 && says("No", 180, 67) == 2, "two letters by themselves a line further: a jump too");

    /* equal dots in a row, close to each other: when the first goes and one comes at the end, the others are not taken for their neighbours */
    menu(TP_SLOT_LEVEL1);
    for (int w = 0; w < 2; ++w) for (int k = 0; k < 6; ++k) { uint32_t *r = flat(w, 1, 2, 0x70808080u); r[1] = at_xy(100 + 7 * (k + w), 50 + 6 * (k + w) + w); }
    CHECK(show() == 1 && drawn(0x70u, 0) && drawn(0x70u, 0)[1] == at_xy(107, 57), "a row of dots goes on by one: %d,%d", drawn(0x70u, 0) ? (int)(drawn(0x70u, 0)[1] & 0xFFFFu) : 0, drawn(0x70u, 0) ? (int)(drawn(0x70u, 0)[1] >> 16) : 0);
    menu(TP_SLOT_LEVEL1);
    for (int k = 0; k < 2; ++k) { uint32_t *r = flat(0, 1, 2, 0x70808080u); r[1] = at_xy(100 + 6 * k, 50); }
    { uint32_t *r = flat(1, 1, 2, 0x70808080u); r[1] = at_xy(103, 50); }
    CHECK(show() == 1 && drawn(0x70u, 0) && drawn(0x70u, 0)[1] == at_xy(103, 50), "one dot between two: from which of them it came is not known, so it is where it is");

    /* the level map: a tile of the frame that comes in at the edge goes with what is listed beside it; in a level nothing does */
    for (int level = 0; level < 2; ++level) {
        menu(level ? TP_SLOT_LEVEL1 : TP_SLOT_HUB);
        for (int w = 0; w < 2; ++w) { line(w, "Montressor", 100 - 12 * w, 100, 0, 0x808080); if (w) line(1, "#", 300, 140, 0, 0x808080); }
        CHECK(show() == 1 && says("Montressor", 94, 100) == 10 && says("#", level ? 300 : 306, 140) == 1, level ? "a level: a new thing is where it is" : "the map: a new tile slides with its neighbours");
    }

    /* the title goes up behind the edge at y = 20: its letters are cut there, a row less of the texture for each */
    menu(TP_SLOT_LEVEL1);
    line(0, "Pause Menu", 160, 16, 4, 0x6E6E6E); line(1, "Pause Menu", 160, 12, 8, 0x6E6E6E);
    CHECK(show() == 1, "a line that is cut off at an edge");
    const uint32_t *d = drawn(0x2Cu, 0);
    CHECK(d && d[1] >> 16 == 20u && d[5] >> 16 == 26u, "it still begins at the edge, and ends halfway: %u to %u", d ? d[1] >> 16 : 0u, d ? d[5] >> 16 : 0u);
    CHECK(d && (d[2] & 0xFFFFu) == glyph('u') + (6u << 8) && (d[6] & 0xFFFFu) == glyph('u') + (12u << 8), "six of its rows are cut off");

    /* light: a fade, a line that pulses, a switch */
    menu(TP_SLOT_LEVEL1);
    for (int w = 0; w < 2; ++w) {
        uint32_t *r = flat(w, 1, 3, 0x62000000u | (w ? 0x303030u : 0x101010u));
        r[1] = 0u; r[2] = 0x00F00200u;
        line(w, "Continue", 100, 60, 0, w ? 0x808080u : 0x6E6E6Eu); line(w, "Options", 100, 80, 0, w ? 0x20u : 0xFFu);
    }
    CHECK(show() == 1 && drawn(0x62u, 0) && (drawn(0x62u, 0)[0] & 0xFFFFFFu) == 0x202020u, "a fade is halfway");
    CHECK(drawn(0x2Cu, 0) && (drawn(0x2Cu, 0)[0] & 0xFFFFFFu) == 0x777777u && says("Continue", 100, 60) == 8, "so is the light of a line that pulses");
    CHECK(drawn(0x2Cu, 8) && (drawn(0x2Cu, 8)[0] & 0xFFFFFFu) == 0x20u, "what is switched is switched at once");

    /* the black bars of a scene, 128 a picture; an area that isn't see-through and changes just as much is switched */
    menu(TP_SLOT_LEVEL1);
    for (int w = 0; w < 2; ++w) for (int k = 0; k < 2; ++k) {
        uint32_t *r = flat(w, 1, 3, (k ? 0x60000000u : 0x62000000u) | (w ? 0x909090u : 0x101010u));
        r[1] = at_xy(0, 208 * k); r[2] = 0x00200200u;
    }
    CHECK(show() == 1 && drawn(0x62u, 0) && (drawn(0x62u, 0)[0] & 0xFFFFFFu) == 0x505050u, "what takes light off the picture is halfway however fast it goes");
    CHECK(drawn(0x60u, 0) && (drawn(0x60u, 0)[0] & 0xFFFFFFu) == 0x909090u, "...what covers it is switched on");

    /* a bar that grows; a panel that opens to both sides, darker at its far end */
    menu(TP_SLOT_LEVEL1);
    for (int w = 0; w < 2; ++w) {
        uint32_t *r = flat(w, 1, 3, 0x60C0C000u);
        r[1] = at_xy(40, 200); r[2] = at_xy(w ? 60 : 50, 8);
        r = flat(w, 4, 5, 0x2A101010u);
        for (int k = 0; k < 4; ++k) r[1 + k] = at_xy(250 + (k & 1 ? 1 : -1) * (w ? 30 : 20), k < 2 ? 100 : 120);
    }
    CHECK(show() == 1 && drawn(0x60u, 0) && drawn(0x60u, 0)[1] == at_xy(40, 200) && drawn(0x60u, 0)[2] == at_xy(55, 8), "a bar is half grown");
    CHECK(drawn(0x2Au, 0) && drawn(0x2Au, 0)[1] == at_xy(225, 100) && drawn(0x2Au, 0)[4] == at_xy(275, 120), "a panel is half open");
    menu(TP_SLOT_LEVEL1);
    for (int w = 0; w < 2; ++w) {
        uint32_t *r = flat(w, 4, 5, 0x2A101010u);
        for (int k = 0; k < 4; ++k) r[1 + k] = at_xy(250 + (k & 1 ? 1 : -1) * (w ? 60 : 20), k < 2 ? 100 : 120);
    }
    CHECK(show() == 1 && drawn(0x2Au, 0) && drawn(0x2Au, 0)[1] == at_xy(190, 100) && drawn(0x2Au, 0)[4] == at_xy(310, 120), "one that is much larger at once is another one: as it is");

    /* the beam: it begins at a vertex of Silver, who sways, and ends at a place on the screen that runs along on its own */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 40 * w, 0, 1000, RA_MODEL);
        const uint32_t a = vertex(w, -300, 0, 0), b = vertex(w, 100, 0, 0), c = vertex(w, 0, 100, 0);
        triangle(w, 7, a, b, c);
        uint32_t *r = flat(w, 2, 4, 0x50000080u);
        r[1] = fm.p[w].vertex[a - 1u].sxy; r[3] = at_xy(400 + 6 * w, 50);
        fm.p[w].command[fm.p[w].commands - 1u].tag[0] = a;
    }
    CHECK(show() == 1 && drawn(0x50u, 0), "a beam");
    d = drawn(0x50u, 0);
    CHECK(d && abs((int16_t)(d[1] & 0xFFFFu) - project(-280.0f, 1000.0f, 256)) <= 1 && abs((int16_t)(d[3] & 0xFFFFu) - 403) <= 1 && d[3] >> 16 == 50u, "both ends of it are halfway: %d and %d",
          d ? (int16_t)(d[1] & 0xFFFFu) : 0, d ? (int16_t)(d[3] & 0xFFFFu) : 0);

    /* a polygon that gets brighter: a flash, a lamp. The same corners twice: a wall and the light on it, each with its own */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        const uint32_t a = vertex(w, 0, 0, 1000), b = vertex(w, 100, 0, 1000), c = vertex(w, 0, 100, 1000);
        triangle(w, w ? 0x404040u : 0x202020u, a, b, c);
        triangle(w, w ? 0x101010u : 0x303030u, a, b, c);
        fm.p[w].command[fm.p[w].commands - 1u].w[0] |= 0x02000000u;
    }
    CHECK(show() == 1 && drawn(0x20u, 0) && (drawn(0x20u, 0)[0] & 0xFFFFFFu) == 0x303030u, "a polygon's light is halfway");
    CHECK(drawn(0x22u, 0) && (drawn(0x22u, 0)[0] & 0xFFFFFFu) == 0x202020u, "...and that of the one on the same corners");

    /* the camera turns where it stands: by 30 degrees there is a picture in between, by 50 it is a cut */
    for (int far = 0; far < 2; ++far) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            turned = !w ? 0.0f : far ? 0.87f : 0.52f;
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            run(w, 0, 0, 1, RA_MODEL);
            const uint32_t a = vertex(w, 0, 0, 1000), b = vertex(w, 100, 0, 1000), c = vertex(w, 0, 100, 1000);
            triangle(w, 7, a, b, c);
        }
        turned = 0.0f;
        CHECK(show() == !far, "a camera that turns by %d degrees at once: %s", far ? 50 : 30, far ? "a cut" : "a picture in between");
    }

    /* a cloth whose corners the game works out anew each time: they move by 10, but one of the 60 is 1500 further: that is another corner */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 1, RA_MODEL);
        uint32_t v[60];
        for (int k = 0; k < 60; ++k) v[k] = vertex(w, -600 + 20 * k + 10 * w + (k == 59 && w ? 1500 : 0), k % 3 * 100 + 3 * w, 3000);
        for (int k = 0; k < 60; k += 3) triangle(w, 0x400u + (uint32_t)k, v[k], v[k + 1], v[k + 2]);
    }
    CHECK(show() == 1 && corner(0x400u, 0, &x, &y) && abs(x - project(-595, 3000, 256)) <= 1, "cloth: its corners are halfway: %d", x);
    CHECK(corner(0x400u + 57u, 2, &x, &y) && abs(x - project(-600 + 1180 + 10 + 1500, 3000, 256)) <= 2, "cloth: the corner that is another one is where the newer picture has it: %d, not %d", x, project(2090, 3000, 256));

    /* the results begin: the whole track is gone at once, the camera is where it was: a cut. So is a scene that is there at once. But
     * a single piece that left at the edge is still there, a little that goes is no cut, and neither is the deep below a level, where every
     * piece lies somewhere else in every picture */
    for (int how = 0; how < 5; ++how) {                 /* all of it stays, is gone, has come; a little is gone; all of it is another one */
        const int far = how == 3 ? 90 : 360;
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
            run(w, 0, 0, 1, RA_MODEL);
            const uint32_t a = vertex(w, 0, 0, 1000), b = vertex(w, 100, 0, 1000), c = vertex(w, 0, 100, 1000);
            triangle(w, 7, a, b, c);
            if (how == 2 ? !w : w && how && how < 4) continue;
            run(w, 0, 0, 0, RA_SCENERY);
            uint32_t first = 0;
            for (int k = 0; k < far; ++k) { const uint32_t t = vertex(w, -900 + 5 * k, (k % 3 ? 300 : 500) + (how == 4 ? 2 * w : 0), 1000); if (!k) first = t; }
            for (int k = 3; k + 2 < far; k += 3) triangle(w, 0x200u + (uint32_t)k, first + (uint32_t)k, first + (uint32_t)k + 1u, first + (uint32_t)k + 2u);
            if (!w) triangle(w, 0x9999u, first, first + 1u, first + 80u);        /* from beyond the left edge into the view */
        }
        const int got = show();
        if (how == 0) CHECK(got == 1 && corner(0x9999u, 0, &x, &y), "a piece at the edge is kept for the picture in between");
        else if (how > 2) CHECK(got == 1, how == 3 ? "the little there was of the scenery is gone: no cut" : "as much scenery, none of it where it was: no cut");
        else CHECK(got == 0 && !fm.drawn, "all of the scenery has %s at once: the game's own picture stays", how == 1 ? "gone" : "come");
    }

    /* the pause on the level map: nothing but flat things in both pictures. In one of them only: it has just begun or ended */
    for (int only = 0; only < 2; ++only) {
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            begin(w, 0, 0, 0, TP_SLOT_HUB);
            if (only && !w) { run(w, 0, 0, 1, RA_MODEL); vertex(w, 0, 0, 1000); }
            line(w, "Continue", 100 + 32 * w, 51, 0, 0x6E6E6Eu);
        }
        const int got = show();
        CHECK(only ? got == 0 && !fm.drawn : got == 1 && says("Continue", 116, 51) == 8, only ? "the map has just gone: the game's own picture stays" : "a menu without any model behind it");
    }

    /* someone who stands and breathes: most of the vertices keep their numbers, some move a little, one is another vertex */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_TITLE);
        run(w, 0, 0, 300, RA_MODEL);
        const uint32_t first = fm.p[w].vertices + 1u;
        for (int k = 0; k < 60; ++k) vertex(w, -100 + 3 * k, k % 2 ? 40 : -40, k == 21 && w ? 400 : (k > 19 && k < 30 && k != 21 ? 8 * w : 0) + k % 5);
        for (int k = 0; k + 2 < 60; ++k) triangle(w, 0x100u + (uint32_t)k, first + (uint32_t)k, first + (uint32_t)k + 1u, first + (uint32_t)k + 2u);
    }
    CHECK(show() == 1 && corner(0x100u + 24u, 0, &x, &y) && x == project(-28.0f, 308.0f, 256) && y == project(-40.0f, 308.0f, 120), "a figure that breathes is halfway: %d,%d, not %d,%d", x, y,
          project(-28.0f, 308.0f, 256), project(-40.0f, 308.0f, 120));
    CHECK(corner(0x100u + 40u, 0, &x, &y) && x == project(20.0f, 300.0f, 256), "the rest of it stands");
    CHECK(corner(0x100u + 21u, 0, &x, &y) && abs(x - project(-37.0f, 700.0f, 256)) <= 1, "another vertex in the same turn: where the newer picture has it, %d, not %d", x, project(-37.0f, 700.0f, 256));

    /* ...and one that is given the same vertices each time and only sways by a few units (Jim's hat on the beach) */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 4 * w, 0, 300, RA_MODEL);
        const uint32_t first = fm.p[w].vertices + 1u;
        for (int k = 0; k < 12; ++k) vertex(w, -40 + 7 * k, k % 2 ? 40 : -40, 0);
        for (int k = 0; k + 2 < 12; ++k) triangle(w, 0x100u + (uint32_t)k, first + (uint32_t)k, first + (uint32_t)k + 1u, first + (uint32_t)k + 2u);
    }
    CHECK(show() == 1 && corner(0x100u + 4u, 0, &x, &y) && x == project(-10.0f, 300.0f, 256) && project(-10.0f, 300.0f, 256) != project(-8.0f, 300.0f, 256),
          "a model that sways by 4 is halfway: %d, not %d", x, project(-10.0f, 300.0f, 256));

    /* menus made up at random: lines that go, come and slide, none on top of another (no menu has that: on one row they count as one line).
     * What is drawn is halfway or where the newer picture has it, never elsewhere. Only a line that has half its letters just where an older
     * one had them may be taken for that one with another text: 04:00 for 04:30, but Options for Vibration too */
    static const char *const words[] = { "Continue", "Save Game", "Options", "Exit to Hub", "Quit Game", "Sound Setup", "Vibration", "Camera", "Widescreen", "Done", "Music", "Effects", "Speech",
                                         "Level 1", "Level 11", "Race Time", "Silver Time", "Bronze Time", "04:30", "04:00", "00:00", "Tokens 0/5", "Crystals 0/300", "Yes" };
    enum { WORDS = sizeof words / sizeof *words };
    int lines = 0, both = 0, half = 0, wrong = 0, taken = 0, left = 0;
    seeded(11);
    for (int round = 0; round < 400; ++round) {
        int there[WORDS], at[2][WORDS][2];
        menu(TP_SLOT_LEVEL1);
        for (int k = 0; k < WORDS; ++k) {
            there[k] = some(3) ? (some(6) ? 3 : 1 + some(2)) : 0;
            for (int go = 0, free = 0; there[k] && !free; ++go) {
                if (go == 200) { there[k] = 0; break; }
                const int across = some(2), step = some(3) ? some(129) - 64 : 0;
                at[0][k][0] = some(400); at[0][k][1] = 20 + some(180);
                at[1][k][0] = at[0][k][0] + (across ? step : 0); at[1][k][1] = at[0][k][1] + (across ? 0 : step);
                free = 1;
                for (int j = 0; j < k; ++j) for (int w = 0; w < 2; ++w)
                    if (there[j] & there[k] & (1 << w) && abs(at[w][j][1] - at[w][k][1]) < 14 && at[w][j][0] < at[w][k][0] + 10 * (int)strlen(words[k]) + 20
                        && at[w][k][0] < at[w][j][0] + 10 * (int)strlen(words[j]) + 20) free = 0;
            }
            for (int w = 0; w < 2; ++w) if (there[k] & (1 << w)) line(w, words[k], at[w][k][0], at[w][k][1], 0, 0x808080);
        }
        if (show() != 1) { ++left; continue; }              /* nothing in common with the menu before: the game's own picture stays */
        for (int k = 0; k < WORDS; ++k) if (there[k] & 2) {
            const int n = (int)strlen(words[k]), *p0 = at[0][k], *p1 = at[1][k];
            const int halfway = there[k] == 3 && says(words[k], p0[0] + (int)floorf((float)(p1[0] - p0[0]) * 0.5f), p0[1] + (int)floorf((float)(p1[1] - p0[1]) * 0.5f)) == n;
            ++lines;
            both += there[k] == 3;
            half += halfway;
            if (halfway || says(words[k], p1[0], p1[1]) == n) continue;
            int like = 0;
            for (int j = 0; j < WORDS; ++j) like |= j != k && (there[j] & 1) && half_of_it(words[k], words[j]);
            if (like) ++taken; else ++wrong;
        }
    }
    CHECK(wrong == 0, "menus at random: %d of %d lines are neither halfway nor where they are", wrong, lines);
    CHECK(half * 100 >= both * 98, "menus at random: %d of %d lines are halfway", half, both);
    CHECK(taken * 100 <= lines, "menus at random: %d of %d lines were taken for one like them", taken, lines);
    CHECK(left <= 4, "menus at random: %d of 400 pictures left to the game", left);
    if (getenv("TP_SEED")) fprintf(stderr, "    seed %s: %d lines, %d of %d halfway, %d wrong, %d taken, %d left\n", getenv("TP_SEED"), lines, half, both, wrong, taken, left);
}

/* ---- the wobble fix: corners at their exact places ---- */
static double doubled_area(const double a[2], const double b[2], const double c[2]) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }

static int covered(double x, double y, int *twice) {    /* how many of the drawn polygons have this place in them; twice: well inside two */
    int n = 0, inside = 0;
    for (int i = 0; i < fm.drawn; ++i) {
        if (fm.draw[i][0] >> 29 != 1u) continue;
        double p[3][2];
        for (int k = 0; k < 3; ++k) for (int j = 0; j < 2; ++j)
            p[k][j] = fm.exact[i].known >> k & 1 ? fm.exact[i].at[k][j] / 65536.0 : (double)(int16_t)(fm.draw[i][1 + k] >> (16 * j));
        double least = 1e9;
        const double at[2] = { x, y };
        const double turn = doubled_area(p[0], p[1], p[2]) < 0.0 ? -1.0 : 1.0;
        for (int k = 0; k < 3; ++k) {
            const double *a = p[k], *b = p[(k + 1) % 3], length = hypot(b[0] - a[0], b[1] - a[1]);
            const double off = length > 0.0 ? turn * doubled_area(a, b, at) / length : 0.0;
            if (off < least) least = off;
        }
        n += least >= -0.001;
        inside += least > 0.01;
    }
    if (inside > 1) ++*twice;
    return n;
}

static void exact_places(void) {
    double at[3];
    tt_section("smooth motion with the wobble fix: exact corners");
    fm.fine = 1;

    /* a model that goes 30 to the right and 100 away, by odd amounts: halfway to a thousandth of a pixel, as deep as it is there */
    fake_motion_reset();
    static const int corner_at[4][3] = { { -51, -40, 0 }, { 61, -33, 7 }, { 3, 77, -5 }, { 90, 71, 31 } };
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 7 + 30 * w, 3, 901 + 100 * w, RA_MODEL);
        uint32_t t[4];
        for (int k = 0; k < 4; ++k) t[k] = vertex(w, corner_at[k][0], corner_at[k][1], corner_at[k][2]);
        triangle(w, 0x11u, t[0], t[1], t[2]); triangle(w, 0x12u, t[2], t[1], t[3]);
        run(w, -200, 3, 901, RA_MODEL + 0x100u);        /* and one that stands */
        for (int k = 0; k < 3; ++k) t[k] = vertex(w, corner_at[k][0], corner_at[k][1], corner_at[k][2]);
        triangle(w, 0x13u, t[0], t[1], t[2]);
    }
    CHECK(show() == 1, "exact corners: a picture in between");
    for (int k = 0; k < 6; ++k) {
        const int *c = corner_at[k < 3 ? k : k == 3 ? 2 : k == 4 ? 1 : 3];
        const double z = 951.0 + c[2], wx = 256.0 + (22.0 + c[0]) * SCREEN_H / z, wy = 120.0 + (3.0 + c[1]) * SCREEN_H / z;
        CHECK(exactly(k < 3 ? 0x11u : 0x12u, k % 3, at) && fabs(at[0] - wx) < 0.001 && fabs(at[1] - wy) < 0.001 && fabs(at[2] - z) < 0.01,
              "corner %d is at %.4f,%.4f deep %.3f, not %.4f,%.4f deep %.0f", k, at[0], at[1], at[2], wx, wy, z);
    }
    for (int i = 0; i < fm.drawn; ++i) if ((fm.draw[i][0] & 0xFFFFFFu) == 0x13u)
        CHECK(fm.addr[i] != 0xFFFFFFFFu && !fm.exact[i].known, "what stands is drawn from its own place in the list, as the first time");

    /* the older picture's corners are rounded, its places are not: a model that creeps by a tenth of a pixel is halfway, not a whole pixel off */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, w, 0, 3000, RA_MODEL);
        const uint32_t a = vertex(w, 0, 0, 0), b = vertex(w, 300, 0, 0), c = vertex(w, 0, 300, 0);
        triangle(w, 0x14u, a, b, c);
    }
    CHECK(show() == 1 && exactly(0x14u, 0, at) && fabs(at[0] - (256.0 + 0.5 * SCREEN_H / 3000.0)) < 0.001, "a creeping model is at %.4f, not %.4f", at[0], 256.0 + 0.5 * SCREEN_H / 3000.0);

    /* a face whose exact corners turn away: as wide as this it is left out; a sliver keeps its place and is marked, and the thin faces the game let
     * through or left out by their rounded corners are told where their corners are now */
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 1000, RA_MODEL);
        uint32_t t[12];
        t[0] = vertex(w, 0, 0, 0); t[1] = vertex(w, 300, 0, 0); t[2] = vertex(w, 150, w ? 10 : -80, 0);        /* 3 below the edge, then 25 above it: 11 above */
        t[3] = vertex(w, 0, 200, 0); t[4] = vertex(w, 300, 200, 0); t[5] = vertex(w, 150, w ? 202 : 180, 0);    /* 0.6 below, then 6 above: 3 above */
        t[6] = vertex(w, 0, 300, 0); t[7] = vertex(w, 300, 300, 0); t[8] = vertex(w, 150, w ? 380 : 390, 0);    /* one the game shows from behind */
        t[9] = vertex(w, -300, 300, 0); t[10] = vertex(w, -100, 300, 0); t[11] = vertex(w, -200, w ? 299 : 301, 0);
        if (w) { triangle(w, 0x21u, t[0], t[1], t[2]); triangle(w, 0x22u, t[3], t[4], t[5]); }          /* the game shows these only from the front */
        triangle(w, 0x23u, t[6], t[8], t[7]);
        fm.p[w].thins = 1;
        for (int k = 0; k < 3; ++k) fm.p[w].thin[0][k] = t[9 + k];
    }
    CHECK(show() == 1, "faces: a picture in between");
    CHECK(!exactly(0x21u, 0, at) && !exactly(0x22u, 0, at), "one that faces away halfway is not drawn");
    int left_out = -1;
    for (int i = 0; i < fm.drawn; ++i) if ((fm.draw[i][0] & 0xFFFFFFu) == 0x23u) left_out = fm.exact[i].left_out;
    CHECK(exactly(0x23u, 0, at) && left_out == 0, "one that the game shows from behind too is drawn whichever way it faces (%d)", left_out);
    CHECK(fm.thins == 1 && fabs(fm.thin[0][2][0] / 65536.0 - (256.0 - 200.0 * 0.32)) < 0.001 && fabs(fm.thin[0][2][1] / 65536.0 - (120.0 + 300.0 * 0.32)) < 0.001,
          "%d thin faces told of, a corner at %.4f,%.4f", fm.thins, fm.thin[0][2][0] / 65536.0, fm.thin[0][2][1] / 65536.0);

    /* a floor of small squares, the camera runs over it and turns: pieces pass it, come in and leave the view, and there is no gap between any two */
    seeded(5);
    int gaps = 0, twice = 0, wrong_way = 0, looked = 0, pictures_made = 0, whole = 0, in_pieces = 0;
    for (int round = 0; round < 40; ++round) {
        enum { ACROSS = 14, ALONG = 14 };
        const int step = 220 + some(150), dx = some(300) - 150, dz = 40 + some(200), deep = 150 + some(150), shift = some(200) - 100;
        const float turn = (float)(some(100) - 50) * 0.001f;
        fake_motion_reset();
        for (int w = 0; w < 2; ++w) {
            turned = w ? turn : 0.0f;
            begin(w, (float)(shift + dx * w), 0, (float)(dz * w), TP_SLOT_LEVEL1);
            run(w, 0, 0, 0, RA_SCENERY);
            uint32_t t[ALONG + 1][ACROSS + 1];
            for (int j = 0; j <= ALONG; ++j) for (int i = 0; i <= ACROSS; ++i)
                t[j][i] = vertex(w, (i - ACROSS / 2) * step - shift - dx * w, deep, (j - 2) * step - dz * w);
            for (int j = 0; j < ALONG; ++j) for (int i = 0; i < ACROSS; ++i) for (int h = 0; h < 2; ++h) {
                const uint32_t v[3] = { h ? t[j + 1][i] : t[j][i], h ? t[j + 1][i + 1] : t[j + 1][i], t[j][i + 1] };     /* seen from above */
                int in_front = 1;
                for (int k = 0; k < 3; ++k) in_front &= fm.p[w].vertex[v[k] - 1u].p[2] * 2.0f > SCREEN_H;
                if (!in_front) continue;                /* the game splits these; here they are left out of its own pictures */
                triangle(w, 0x1000u + (uint32_t)(2 * (j * ACROSS + i) + h), v[0], v[1], v[2]);
                if (doubled_area((double[2]){ fm.p[w].vertex[v[0] - 1u].exact[0], fm.p[w].vertex[v[0] - 1u].exact[1] }, (double[2]){ fm.p[w].vertex[v[1] - 1u].exact[0], fm.p[w].vertex[v[1] - 1u].exact[1] },
                                 (double[2]){ fm.p[w].vertex[v[2] - 1u].exact[0], fm.p[w].vertex[v[2] - 1u].exact[1] }) < 0.0) ++wrong_way;
            }
        }
        turned = 0.0f;
        if (show() != 1) continue;
        ++pictures_made;
        for (int i = 0; i < fm.drawn; ++i) if (fm.draw[i][0] >> 29 == 1u) { if (fm.exact[i].known == 7u) ++whole; else ++in_pieces; }
        /* from the first row that both pictures have whole to the far end: what lies on the floor there, on the screen */
        const float c = cosf(turn * 0.5f), s = sinf(turn * 0.5f), cx = (float)shift + (float)dx * 0.5f, cz = (float)dz * 0.5f;
        for (int k = 0; k < 400; ++k) {
            const double sx = some(5120) * 0.1 + 0.037, sy = 121.0 + some(1180) * 0.1 + 0.041;
            const double z = (double)deep * SCREEN_H / (sy - 120.0), x = (sx - 256.0) * z / SCREEN_H;       /* before the camera halfway */
            const double wx = cx + c * x + s * z, wz = cz - s * x + c * z;                               /* in the world */
            if (z < SCREEN_H * 0.5 + dz + step * 1.5 || fabs(wx) > step * (ACROSS / 2 - 1.0) || wz > step * (ALONG - 3.0) || wz < -step) continue;
            ++looked;
            gaps += !covered(sx, sy, &twice);
        }
    }
    CHECK(pictures_made == 40 && looked > 4000, "floors: %d pictures in between, %d places looked at", pictures_made, looked);
    CHECK(gaps == 0, "floors: %d of %d places have no floor", gaps, looked);
    CHECK(twice == 0 && wrong_way == 0, "floors: %d places have two pieces over one another (%d the wrong way round)", twice, wrong_way);
    CHECK(whole > 1000 && in_pieces * 100 <= whole, "floors: %d pieces drawn exactly, %d not", whole, in_pieces);
    fm.fine = 0;
}

/* It rests where it makes the game slow, and only there: a slow loading screen before it draws is not its doing. */
static void too_slow(void) {
    int drawn = 0, k;
    tt_section("smooth motion rests when it is too slow");
    fm.fine = 0;
    fake_motion_reset();
    for (int w = 0; w < 2; ++w) {
        begin(w, 0, 0, 0, TP_SLOT_LEVEL1);
        run(w, 40 * w, 0, 1000, RA_MODEL);
        const uint32_t a = vertex(w, 0, 0, 0), b = vertex(w, 50, 0, 0), c = vertex(w, 0, 50, 0);
        triangle(w, 1, a, b, c);
    }
    fm.presents = 1;                                    /* nothing to draw, and slow */
    for (k = 0; k < 600; ++k) { fake_advance(0.008); drawn += show(); }
    CHECK(drawn == 0, "a slow loading screen: nothing drawn");
    fm.presents = 2;
    for (k = 0; k < 100; ++k) drawn += show();
    CHECK(drawn == 100, "it draws right after it: %d of 100", drawn);
    for (k = 0; k < 140 && show(); ++k) { }             /* to the end of that stretch of 120, whatever came before */
    CHECK(k == 140, "still drawing");
    for (int n = drawn = 0; n < 5; ++n)                 /* a level that just came up: a few late pictures, then none */
        for (k = 0; k < 240; ++k) { if (k < 5) fake_advance(0.030); drawn += show(); }
    CHECK(drawn == 5 * 240, "late pictures in one stretch only, five times: it goes on, %d of %d", drawn, 5 * 240);
    for (k = 0; k < 1000 && show(); ++k) fake_advance(0.008);
    CHECK(k > 120 && k <= 360, "slow all the time while it draws: it rests after %d", k);
    for (k = 0; k < 2000 && !show(); ++k) { }
    CHECK(k == 600, "10 seconds later it tries again: after %d", k);
    for (k = 0; k < 1000 && show(); ++k) fake_advance(0.008);
    CHECK(k > 0 && k <= 120, "still slow: it rests again after %d", k);
    for (k = 0; k < 4000 && !show(); ++k) { }
    CHECK(k == 1200, "and twice as long: %d", k);
}

/* 2026-12-29: Taven's game froze in Cortex Power 1 at 165 Hz. A fast screen asks for several pictures between the same two, and the list of the
 * scenery's corners was only emptied for a new game picture: with a large scene it was full at the third, and the search in it never ended. */
static void many_between(void) {
    enum { ACROSS = 50, DOWN = 26 };
#define WEST(i) ((i) % ACROSS * 20 - 440 + (i) * 31 % 11)      /* no even grid: a corner must not look like its neighbour */
#define PAST(i) ((float)(WEST(i) - 120 + 9) * SCREEN_H / 600.0f < -260.0f)
    int x = 0, y = 0, wrong = 0, shown = 0;
    tt_section("smooth motion: seven pictures between the same two, in a large scene");
    fake_reset();
    fake_motion_reset();
    tp_sixty_activate();
    if (!fm.present) { CHECK(0, "it is on"); return; }
    for (int w = 0; w < 2; ++w) {                       /* 3,900 corners, each somewhere else; the camera moves 120 to the right */
        begin(w, 120.0f * (float)w, 0, 0, TP_SLOT_LEVEL1);
        run(w, 0, 0, 0, RA_SCENERY);
        for (int i = 0; i < ACROSS * DOWN; ++i) {
            const int px = WEST(i) - 120 * w, py = i / ACROSS * 16 - 208 + i * 17 % 7;
            if (w && PAST(i)) continue;                 /* the game leaves out what is past the edge: the mod puts it back while it can be seen */
            const uint32_t a = vertex(w, px, py, 600), b = vertex(w, px + 9, py, 600), c = vertex(w, px, py + 9, 600);
            triangle(w, (uint32_t)i + 1u, a, b, c);
        }
    }
    for (int k = 1; k <= 7; ++k) {
        fm.share = (float)k / 8.0f;
        shown += show() == 1;
        for (int i = 0; i < ACROSS * DOWN; i += 97) if (!PAST(i))
            wrong += !corner((uint32_t)i + 1u, 0, &x, &y) || abs(x - project((float)WEST(i) - 120.0f * fm.share, 600.0f, 256)) > 1;
    }
    /* what is found once for the pair and kept: the same pictures, word for word, as when each is made from the beginning */
    static uint32_t kept[7][FAKE_COMMANDS][12];
    static PsxMotionExact kept_at[7][FAKE_COMMANDS];
    static int kept_n[7];
    int other = 0, more = 0;
    for (int fresh = 0; fresh < 2; ++fresh) for (int k = 0; k < 7; ++k) {
        fm.share = (float)(k + 1) / 8.0f;
        fm.same = !fresh && k;
        CHECK(show() == 1, "drawn, %s", fresh ? "from the beginning" : "with what was kept");
        if (!fresh) { kept_n[k] = fm.drawn; memcpy(kept[k], fm.draw, (size_t)fm.drawn * sizeof kept[k][0]); memcpy(kept_at[k], fm.exact, (size_t)fm.drawn * sizeof kept_at[k][0]); continue; }
        more += fm.drawn - fm.p[1].commands > 0;
        other += fm.drawn != kept_n[k] || memcmp(kept[k], fm.draw, (size_t)fm.drawn * sizeof kept[k][0]) != 0 || memcmp(kept_at[k], fm.exact, (size_t)fm.drawn * sizeof kept_at[k][0]) != 0;
    }
    fm.same = 0;
    CHECK(!other, "%d of 7 pictures differ from those made from the beginning", other);
    CHECK(more >= 3, "something was put back at the edge in %d of them", more);
    fm.share = 0.0f;
    CHECK(shown == 7, "%d of 7 are drawn", shown);
    CHECK(!wrong, "%d corners aren't where they belong at their moment", wrong);
}

void test_sixty(void) {
    for (fm.fine = 0; fm.fine < 2; ++fm.fine)            /* without and with the wobble fix */
        for (doubled = 0; doubled < 2; ++doubled) pictures();
    doubled = 0;
    many_between();
    exact_places();
    tt_section("smooth motion follows a picture while it is drawn");
    const int rests = fm.rests;
    fake_enter(TP_HOOK_FRAME);
    CHECK(fm.rests == rests, "the level's own drawing is still to come");
    fake_enter(TP_HOOK_LOGIC);
    CHECK(fm.rests == rests + 1, "the next frame's logic begins: at rest");
    flat_things();
    too_slow();
}
