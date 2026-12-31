/* test_order.c - which polygon is drawn before which (tp_order.c). Boxes on a floor, none through another, are seen from many
 * places. What comes out is painted as the game's buckets are, each polygon over what is there: at every dot the nearest must
 * be on top, the game's own things in their own buckets too. What shows nowhere is left out unless it is to be kept, what is
 * seen through comes after what is behind it, and a thing that stands in a wall is in front of it. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_order.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define WIDE 256
#define H    320.0f                                          /* the camera's, in the screen's dots */
#define MOST 4096
typedef struct { float at[3][3], n[3], x[3], y[3]; int thing, clear, bucket, id; } poly;     /* in front of the camera, 1 / depth, on screen in dots */
static poly all[MOST];
static int n_all, painted[TP_ORDER_HIGH][WIDE], nearest[TP_ORDER_HIGH][WIDE];
static float near_n[TP_ORDER_HIGH][WIDE], cam[3], turn_c, turn_s;
static uint32_t rnd_state;
static float rnd(float a, float b) { rnd_state = rnd_state * 1664525u + 1013904223u; return a + (b - a) * (float)(rnd_state >> 8) / 16777216.0f; }

static void ahead(const float *p, float *o) {                /* the world is x, y and z up; the camera looks along y, turned, 0.5 as high as wide */
    const float x = p[0] - cam[0], y = p[1] - cam[1], z = p[2] - cam[2];
    o[0] = turn_c * x - turn_s * y; o[2] = turn_s * x + turn_c * y; o[1] = -0.5f * z;
}
static void view(float x, float y, float z, float turn) {
    cam[0] = x; cam[1] = y; cam[2] = z; turn_c = cosf(turn); turn_s = sinf(turn);
    n_all = 0;
    tp_order_start(WIDE, WIDE / 2.0f, TP_ORDER_HIGH / 2.0f, H / 2.0f);
}

/* One triangle, to the module (thing < 0) or as a part of a thing. Left out where it comes too near */
static int triangle(const float *a, const float *b, const float *c, int thing, uint32_t how) {
    poly *q = &all[n_all];
    const float *p[3] = { a, b, c };
    float on[3][2], depth[3];
    for (int k = 0; k < 3; ++k) {
        ahead(p[k], q->at[k]);
        if (q->at[k][2] < 16.0f) return -1;
        q->n[k] = 1.0f / q->at[k][2]; depth[k] = q->at[k][2];
        q->x[k] = WIDE / 2.0f + q->at[k][0] * H / 2.0f * q->n[k] - 0.5f; q->y[k] = TP_ORDER_HIGH / 2.0f + q->at[k][1] * H / 2.0f * q->n[k] - 0.5f;
        on[k][0] = 2.0f * q->x[k] + 1.0f; on[k][1] = 2.0f * q->y[k] + 1.0f;
    }
    q->thing = thing; q->clear = !(how & TP_ORDER_HIDES); q->id = -1;
    q->bucket = (int)(depth[0] + depth[1] + 2.0f * depth[2]) / 32;
    if (thing < 0) q->id = (int)tp_order_add((const float (*)[2])on, depth, (uint32_t)(depth[0] + depth[1] + depth[2]) / 24u, (uint32_t)n_all, how);
    return n_all++;
}
static void solid_box(float x, float y, float z, float half, float high, float turn, int thing) {
    static const uint8_t side[12][3] = { { 0, 1, 3 }, { 0, 3, 2 }, { 4, 6, 7 }, { 4, 7, 5 }, { 0, 4, 5 }, { 0, 5, 1 },
                                         { 2, 3, 7 }, { 2, 7, 6 }, { 0, 2, 6 }, { 0, 6, 4 }, { 1, 5, 7 }, { 1, 7, 3 } };
    float c[8][3];
    for (int k = 0; k < 8; ++k) {
        const float u = k & 1 ? half : -half, v = k & 2 ? half : -half;
        c[k][0] = x + cosf(turn) * u - sinf(turn) * v; c[k][1] = y + sinf(turn) * u + cosf(turn) * v; c[k][2] = z + (k & 4 ? high : 0.0f);
    }
    if (thing >= 0) {
        float o[8][3];
        for (int k = 0; k < 8; ++k) ahead(c[k], o[k]);
        tp_order_thing((const float (*)[3])o, 2.2f * half);
    }
    for (int k = 0; k < 12; ++k) (void)triangle(c[side[k][0]], c[side[k][1]], c[side[k][2]], thing, TP_ORDER_HIDES);
}
static void quad(const float (*c)[3], uint32_t how) { (void)triangle(c[0], c[1], c[2], -1, how); (void)triangle(c[0], c[2], c[3], -1, how); }

/* 1 / its depth at a dot, 0: it does not cover it */
static float depth_at(const poly *q, float x, float y) {
    const float d = (q->y[1] - q->y[2]) * (q->x[0] - q->x[2]) + (q->x[2] - q->x[1]) * (q->y[0] - q->y[2]);
    if (fabsf(d) < 0.02f) return 0.0f;
    const float a = ((q->y[1] - q->y[2]) * (x - q->x[2]) + (q->x[2] - q->x[1]) * (y - q->y[2])) / d;
    const float b = ((q->y[2] - q->y[0]) * (x - q->x[2]) + (q->x[0] - q->x[2]) * (y - q->y[2])) / d;
    return a < 1e-3f || b < 1e-3f || a + b > 0.999f ? 0.0f : a * q->n[0] + b * q->n[1] + (1.0f - a - b) * q->n[2];
}
typedef struct { int bucket, turn, i; } step;
static int earlier(const void *a, const void *b) {
    const step *p = a, *q = b;
    return p->bucket != q->bucket ? q->bucket - p->bucket : p->turn - q->turn;
}
/* As the buckets are drawn: from the furthest on, the game's own first, then ours in the order given. Wrong dots come back;
 * *things: those where one of the game's things and the scenery are the wrong way round */
static int paint(int *things, int *drawn) {
    static step s[MOST];
    int n = 0, wrong = 0;
    *things = 0;
    for (int i = 0; i < n_all; ++i) if (all[i].thing >= 0) s[n++] = (step){ all[i].bucket, -1, i };
    const uint32_t made = tp_order_make();
    *drawn = (int)made;
    for (uint32_t k = 0; k < made; ++k) {
        const uint32_t id = tp_order_at(k);
        for (int i = 0; i < n_all; ++i) if (all[i].id == (int)id) s[n++] = (step){ (int)tp_order_bucket(id), (int)k, i };
    }
    qsort(s, (size_t)n, sizeof *s, earlier);
    memset(painted, 0xFF, sizeof painted); memset(nearest, 0xFF, sizeof nearest); memset(near_n, 0, sizeof near_n);
    for (int pass = 0; pass < 2; ++pass) for (int k = 0; k < (pass ? n : n_all); ++k) {
        const int i = pass ? s[k].i : k;
        const poly *q = &all[i];
        if (q->clear) continue;
        const int y0 = (int)fmaxf(0.0f, fminf(q->y[0], fminf(q->y[1], q->y[2]))), y1 = (int)fminf(TP_ORDER_HIGH - 1.0f, fmaxf(q->y[0], fmaxf(q->y[1], q->y[2])) + 1.0f);
        const int x0 = (int)fmaxf(0.0f, fminf(q->x[0], fminf(q->x[1], q->x[2]))), x1 = (int)fminf(WIDE - 1.0f, fmaxf(q->x[0], fmaxf(q->x[1], q->x[2])) + 1.0f);
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const float d = depth_at(q, (float)x, (float)y);
            if (d <= 0.0f) continue;
            if (pass) painted[y][x] = i;
            else if (d > near_n[y][x]) { near_n[y][x] = d; nearest[y][x] = i; }
        }
    }
    for (int y = 0; y < TP_ORDER_HIGH; ++y) for (int x = 0; x < WIDE; ++x) {
        const int a = painted[y][x], b = nearest[y][x];
        if (a == b || b < 0) continue;
        if (a >= 0 && depth_at(&all[a], (float)x, (float)y) > near_n[y][x] * 0.998f) continue;       /* side by side */
        if (a >= 0 && all[a].thing >= 0 && all[b].thing >= 0) continue;                              /* its own sides: the game's business */
        ++wrong;
        *things += (a >= 0 && all[a].thing >= 0) != (all[b].thing >= 0);
    }
    return wrong;
}

/* A wild scene: walls, slivers, panes, some to be kept, boxes of the game's; twice the same, with the quick answer for the hidden ones and without */
extern int tp_order_plain;
static int differs(uint32_t seed, int *left_out) {
    static uint32_t at[2][MOST], bucket[2][MOST];
    static int shows[2][MOST];
    uint32_t n[2] = { 0u, 0u };
    int differ = 0;
    for (tp_order_plain = 0; tp_order_plain < 2; ++tp_order_plain) {
        const int w = tp_order_plain;
        rnd_state = seed;
        view(rnd(-200.0f, 200.0f), -300.0f, rnd(0.0f, 300.0f), rnd(-0.5f, 0.5f));
        for (int k = 0; k < 420; ++k) {
            const float x = rnd(-700.0f, 700.0f), y = rnd(0.0f, 1800.0f), z = rnd(-300.0f, 500.0f), size = rnd(0.0f, 1.0f) < 0.15f ? 420.0f : 70.0f, what = rnd(0.0f, 1.0f);
            float t[3][3];
            for (int j = 0; j < 3; ++j) { t[j][0] = x + rnd(-size, size); t[j][1] = y + rnd(-size, size) * 0.4f; t[j][2] = z + rnd(-size, size); }
            (void)triangle(t[0], t[1], t[2], -1, what < 0.75f ? TP_ORDER_HIDES : what < 0.9f ? 0u : TP_ORDER_HIDES | TP_ORDER_KEEP);
            if (k % 90 == 7) solid_box(x, y, z, 40.0f, 80.0f, 0.4f, k / 90);
        }
        n[w] = tp_order_make();
        for (uint32_t k = 0; k < n[w]; ++k) { at[w][k] = tp_order_at(k); bucket[w][k] = tp_order_bucket(at[w][k]); }
        for (int i = 0; i < n_all; ++i) if (all[i].id >= 0) { shows[w][i] = tp_order_shows((uint32_t)all[i].id); *left_out += !w && !shows[w][i]; }
    }
    tp_order_plain = 0;
    for (int i = 0; i < n_all; ++i) differ += all[i].id >= 0 && shows[0][i] != shows[1][i];
    return differ + (n[0] != n[1] || memcmp(at[0], at[1], n[0] * sizeof at[0][0]) != 0 || memcmp(bucket[0], bucket[1], n[0] * sizeof bucket[0][0]) != 0);
}

void test_order(void) {
    tt_section("the order: the quick answer for the hidden ones changes nothing");
    if (tp_order_room(MOST)) {
        int wild = 0, left_out = 0;
        for (uint32_t k = 0; k < 60u; ++k) wild += differs(1000u + 77u * k, &left_out) != 0;
        CHECK(!wild, "%d of 60 wild scenes come out otherwise", wild);
        CHECK(left_out > 60 * 60, "%d triangles show nowhere", left_out);
    }
    tt_section("the order: at every dot the nearest polygon is on top");
    CHECK(tp_order_room(MOST), "memory for it");
    int wrong = 0, things = 0, most = 0, drawn = 0, given = 0, w, d;
    rnd_state = 7u;
    for (int scene = 0; scene < 24; ++scene) {               /* 9 x 9 squares, a box in most, a thing of the game's in some, one through none */
        view(rnd(-300.0f, 300.0f), -500.0f, rnd(150.0f, 600.0f), rnd(-0.4f, 0.4f));
        for (int j = 0; j < 9; ++j) for (int i = -5; i < 6; ++i) {
            const float x = 200.0f * i, y = 200.0f * j;
            const float tile[4][3] = { { x - 100.0f, y - 100.0f, 0.0f }, { x + 100.0f, y - 100.0f, 0.0f }, { x + 100.0f, y + 100.0f, 0.0f }, { x - 100.0f, y + 100.0f, 0.0f } };
            const float what = rnd(0.0f, 1.0f);
            quad(tile, TP_ORDER_HIDES);
            if (what < 0.6f) solid_box(x, y, 1.0f, rnd(15.0f, 70.0f), rnd(20.0f, 260.0f), rnd(0.0f, 1.5f), -1);
            else if (what < 0.7f) solid_box(x, y, 1.0f, 40.0f, 80.0f, 0.0f, i + 5);
        }
        w = paint(&things, &d);
        wrong += w; drawn += d; given += n_all;
        if (w > most) most = w;
        CHECK(!things, "view %d: %d dots where a thing and the scenery are the wrong way round", scene, things);
    }
    CHECK(wrong < 24 * 10 && most < 40, "%d dots wrong in 24 views of %d, at most %d in one", wrong, WIDE * TP_ORDER_HIGH, most);
    CHECK(drawn > 24 * 200 && drawn < given * 3 / 4, "%d of %d triangles are drawn, the others show nowhere", drawn, given);

    tt_section("the order: hidden ones, see-through ones, a thing in a wall, a ring");
    static const float wall[4][3] = { { -300.0f, 400.0f, -200.0f }, { 300.0f, 400.0f, -200.0f }, { 300.0f, 400.0f, 300.0f }, { -300.0f, 400.0f, 300.0f } };
    static const float behind[4][3] = { { -50.0f, 600.0f, 0.0f }, { 50.0f, 600.0f, 0.0f }, { 50.0f, 600.0f, 80.0f }, { -50.0f, 600.0f, 80.0f } };
    static const float glass[4][3] = { { -80.0f, 396.0f, -40.0f }, { 80.0f, 396.0f, -40.0f }, { 80.0f, 396.0f, 60.0f }, { -80.0f, 396.0f, 60.0f } };
    view(0.0f, 0.0f, 0.0f, 0.0f);
    quad(behind, TP_ORDER_HIDES); quad(wall, TP_ORDER_HIDES);
    CHECK(tp_order_make() == 2u && !tp_order_shows(0) && tp_order_shows(2), "behind a wall: left out");
    view(0.0f, 0.0f, 0.0f, 0.0f);
    quad(behind, TP_ORDER_HIDES | TP_ORDER_KEEP); quad(wall, TP_ORDER_HIDES);
    CHECK(tp_order_make() == 4u && !tp_order_shows(0) && tp_order_at(0) < 2u && tp_order_at(1) < 2u, "unless it is to be kept: drawn before the wall");
    view(0.0f, 0.0f, 0.0f, 0.0f);
    quad(glass, 0u); quad(behind, 0u); quad(wall, TP_ORDER_HIDES);
    CHECK(tp_order_make() == 4u && tp_order_at(2) < 2u && tp_order_at(3) < 2u && tp_order_bucket(0) <= tp_order_bucket(2), "a pane right in front of the wall is drawn after it, one behind it not at all");
    view(0.0f, 0.0f, 0.0f, 0.0f);
    solid_box(0.0f, 398.0f, -20.0f, 40.0f, 80.0f, 0.3f, 1); quad(wall, TP_ORDER_HIDES);
    (void)tp_order_make();
    CHECK(tp_order_bucket(0) >= 54u && tp_order_bucket(1) >= 54u, "a box that stands half in the wall is seen whole: the wall in bucket %u, %u", tp_order_bucket(0), tp_order_bucket(1));
    view(0.0f, 0.0f, 0.0f, 0.0f);
    solid_box(0.0f, 700.0f, -20.0f, 40.0f, 80.0f, 0.3f, 1); quad(wall, TP_ORDER_HIDES);
    (void)tp_order_make();
    CHECK(tp_order_bucket(0) < 82u && tp_order_bucket(1) < 82u, "one behind it is not");
    static const float ring[3][3][3] = { { { -100.0f, 300.0f, 0.0f }, { 100.0f, 340.0f, 0.0f }, { 100.0f, 340.0f, 20.0f } },    /* each in front of the next one at one end */
                                         { { 80.0f, 300.0f, -20.0f }, { 80.0f, 300.0f, 60.0f }, { -20.0f, 360.0f, 60.0f } },
                                         { { -100.0f, 330.0f, -30.0f }, { 20.0f, 310.0f, 60.0f }, { -100.0f, 330.0f, 60.0f } } };
    view(0.0f, 0.0f, 0.0f, 0.0f);
    for (int k = 0; k < 3; ++k) (void)triangle(ring[k][0], ring[k][1], ring[k][2], -1, TP_ORDER_HIDES);
    CHECK(tp_order_make() == 3u, "three that may go round in a ring are all drawn");
    view(0.0f, 0.0f, 0.0f, 0.0f);
    quad(wall, TP_ORDER_SKY); quad(behind, TP_ORDER_HIDES);
    CHECK(tp_order_make() == 4u && tp_order_at(0) < 2u && tp_order_at(1) < 2u && tp_order_bucket(0) == TP_BUCKET_LAST, "the sky is behind everything, however near its places are");
}
