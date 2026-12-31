/* tp_order.c - which polygons of a picture show, and which is drawn before which.
 *
 * The PlayStation has no depth buffer: what is drawn later covers what is there. The game sorts its polygons by their
 * depth, one number each. That does for small ones that lie well apart. Where large ones meet at an angle, or stand in
 * front of each other at nearly the same depth, some come in the wrong order and leave shards.
 *
 * Here the order comes from the picture itself. A buffer (one dot for 2 x 2 of the screen's) holds the nearest polygon at
 * every dot. All others there are drawn before that one: pairs of what comes first and what comes then, and the order that
 * keeps them all. Where polygons go through each other there is none; the pairs that spoil the fewest dots are given up.
 * What shows nowhere is left out: of the 9,000 triangles ahead of the camera in a Crash Bandicoot level, 2,000 stay.
 *
 * Jim and the objects are the game's, in depth buckets it gives them. The scenery is fitted around those: each is a box
 * here, and what is behind the box gets a bucket behind all of its own, what is in front one before them. */
#include "tp_order.h"
#include "tp_game.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define OR_FRONT  16u                        /* the nearest bucket: text and panels are in the ones before it */
#define OR_BACK   0xFFFu                     /* the furthest the game uses */
#define OR_PAIRS  32768u
#define OR_THINGS 96u
#define OR_SAME   0.9995f                    /* 1 / depth this near to another's: the same surface */
#define OR_CORE   0.8f                       /* of a thing: a wall that cuts this part of it stands in it, others only touch it */

typedef struct {
    float x[3], y[3];                        /* its corners in dots, a whole number in the middle of one */
    float n, across, down;                   /* 1 / its depth: at the first corner; what a dot to the right adds, a dot down */
    uint32_t file, pair, wait;               /* its number in the file; 1 + the first pair it comes first in; dots at which one not drawn yet is behind it */
    uint16_t bucket, low, high;              /* the one it has by its depth, later the one it gets; the nearest and the furthest it may get */
    uint16_t before, next, place;            /* how many must come before it; 1 + the next that is ready; its place in the order */
    uint8_t how, thin, shows, done;          /* thin: seen from the side, it covers no dots */
} or_polygon;
typedef struct { uint16_t first, then; uint32_t dots, next; } or_pair;       /* next: 1 + the next one with the same first */
typedef struct { float core[8][3], reach; uint16_t near_to, far_to; uint32_t in_front, close, behind; } or_thing;

static struct {
    or_polygon *polygon;
    uint32_t polygons, room, pairs, things, drawn;
    uint16_t *order;
    or_pair *pair;
    or_thing thing[OR_THINGS];
    int wide;
    float cx, cy, h;
    float depth[TP_ORDER_HIGH][TP_ORDER_WIDE];                 /* 1 / the depth of the nearest one that hides, 0: none */
    float clear_depth[TP_ORDER_HIGH][TP_ORDER_WIDE];           /* ...of the nearest one in front of it that is seen through */
    float thing_depth[TP_ORDER_HIGH][TP_ORDER_WIDE];           /* ...of the nearest thing */
    uint16_t front[TP_ORDER_HIGH][TP_ORDER_WIDE], clear[TP_ORDER_HIGH][TP_ORDER_WIDE], thing_at[TP_ORDER_HIGH][TP_ORDER_WIDE];     /* which */
} O;

static float or_least(float a, float b) { return a < b ? a : b; }
static float or_most(float a, float b) { return a > b ? a : b; }

int tp_order_room(uint32_t polygons) {
    if (O.room >= polygons) return 1;
    free(O.polygon); free(O.order); free(O.pair);
    O.polygon = malloc(polygons * sizeof *O.polygon);
    O.order = malloc(polygons * sizeof *O.order);
    O.pair = malloc(OR_PAIRS * sizeof *O.pair);
    O.room = O.polygon && O.order && O.pair && polygons < 0xFFFFu ? polygons : 0u;
    return O.room != 0u;
}

void tp_order_start(int wide, float cx, float cy, float h) {
    O.wide = wide < TP_ORDER_WIDE ? wide : TP_ORDER_WIDE;
    O.cx = cx; O.cy = cy; O.h = h;
    O.polygons = O.pairs = O.things = O.drawn = 0;
    memset(O.depth, 0, sizeof O.depth);
    memset(O.clear_depth, 0, sizeof O.clear_depth);
    memset(O.thing_depth, 0, sizeof O.thing_depth);
}

/* ---- dots ---- */
/* c: a corner's x and y in dots, 1 / its depth. 0: seen from the side */
static int or_shape(or_polygon *p, const float (*c)[3]) {
    for (int k = 0; k < 3; ++k) { p->x[k] = c[k][0]; p->y[k] = c[k][1]; }
    const float ax = p->x[1] - p->x[0], ay = p->y[1] - p->y[0], bx = p->x[2] - p->x[0], by = p->y[2] - p->y[0], area = ax * by - bx * ay;
    if (fabsf(area) < 0.01f) return 0;
    p->n = c[0][2];
    p->across = ((c[1][2] - c[0][2]) * by - (c[2][2] - c[0][2]) * ay) / area;
    p->down = ((c[2][2] - c[0][2]) * ax - (c[1][2] - c[0][2]) * bx) / area;
    return 1;
}

static float or_depth(const or_polygon *p, float x, float y) { return p->n + (x - p->x[0]) * p->across + (y - p->y[0]) * p->down; }

static int or_from(float x) { return (int)ceilf(or_most(x, 0.0f)); }
static int or_to(float x) { return (int)floorf(or_least(x, (float)(O.wide - 1))); }

/* Its rows, from *row to the one given back; `more` further on both sides */
static int or_rows(const or_polygon *p, float more, int *row) {
    *row = (int)ceilf(or_most(or_least(p->y[0], or_least(p->y[1], p->y[2])) - more, 0.0f));
    return (int)floorf(or_least(or_most(p->y[0], or_most(p->y[1], p->y[2])) + more, (float)(TP_ORDER_HIGH - 1)));
}

/* From where to where it reaches between two heights. 0: nowhere */
static int or_reach(const or_polygon *p, float top, float bottom, float *a, float *b) {
    *a = 1e6f; *b = -1e6f;
    for (int k = 0; k < 3; ++k) {
        const int e = k == 2 ? 0 : k + 1, up = p->y[k] <= p->y[e] ? k : e, lo = up == k ? e : k;
        const float y0 = p->y[up], y1 = p->y[lo];
        if (y1 < top || y0 > bottom) continue;
        const float lean = y1 > y0 ? (p->x[lo] - p->x[up]) / (y1 - y0) : 0.0f;
        const float x0 = y0 < top ? p->x[up] + (top - y0) * lean : p->x[up], x1 = y1 > bottom ? p->x[up] + (bottom - y0) * lean : p->x[lo];
        *a = or_least(*a, or_least(x0, x1)); *b = or_most(*b, or_most(x0, x1));
    }
    return *a <= *b;
}

static void or_cover(const or_polygon *p, uint32_t which, float (*depth)[TP_ORDER_WIDE], uint16_t (*at)[TP_ORDER_WIDE]) {
    int row;
    for (const int last = or_rows(p, 0.0f, &row); row <= last; ++row) {
        float a, b;
        if (!or_reach(p, (float)row, (float)row, &a, &b)) continue;
        const int to = or_to(b);
        int x = or_from(a);
        for (float n = or_depth(p, (float)x, (float)row); x <= to; ++x, n += p->across)
            if (n > depth[row][x]) { depth[row][x] = n; at[row][x] = (uint16_t)which; }
    }
}

/* A corner of a box on screen: x and y in dots, 1 / its depth */
static void or_seen(const float *c, float *o) { o[0] = O.cx + c[0] * O.h / c[2] - 0.5f; o[1] = O.cy + c[1] * O.h / c[2] - 0.5f; o[2] = 1.0f / c[2]; }

int tp_order_covered(const float (*corner)[3]) {
    float lo[2] = { 1e6f, 1e6f }, hi[2] = { -1e6f, -1e6f }, n = 0.0f;
    for (int k = 0; k < 8; ++k) {
        float o[3];
        if (corner[k][2] < 1.0f) return 0;
        or_seen(corner[k], o);
        for (int j = 0; j < 2; ++j) { lo[j] = or_least(lo[j], o[j]); hi[j] = or_most(hi[j], o[j]); }
        n = or_most(n, o[2]);
    }
    const int x0 = or_from(lo[0] - 1.0f), x1 = or_to(hi[0] + 1.0f), y0 = (int)ceilf(or_most(lo[1] - 1.0f, 0.0f));
    const int y1 = (int)floorf(or_least(hi[1] + 1.0f, (float)(TP_ORDER_HIGH - 1)));
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) if (O.depth[y][x] * OR_SAME <= n) return 0;
    return 1;
}

uint32_t tp_order_add(const float (*at)[2], const float *depth, uint32_t bucket, uint32_t file, uint32_t how) {
    if (O.polygons >= O.room) return O.room;
    or_polygon *p = &O.polygon[O.polygons];
    float c[3][3];
    for (int k = 0; k < 3; ++k) {
        c[k][0] = at[k][0] / (float)TP_ORDER_DOT - 0.5f; c[k][1] = at[k][1] / (float)TP_ORDER_DOT - 0.5f; c[k][2] = 1.0f / depth[k];
    }
    memset(p, 0, sizeof *p);
    p->file = file; p->how = (uint8_t)how;
    p->bucket = (uint16_t)(how & TP_ORDER_SKY ? TP_BUCKET_LAST : bucket < OR_FRONT ? OR_FRONT : bucket > OR_BACK ? OR_BACK : bucket);
    p->low = OR_FRONT; p->high = OR_BACK;
    p->thin = (uint8_t)!or_shape(p, (const float (*)[3])c);
    if (!p->thin && (how & (TP_ORDER_HIDES | TP_ORDER_SKY)) == TP_ORDER_HIDES) or_cover(p, O.polygons, O.depth, O.front);
    return O.polygons++;
}

/* ---- what the game draws ---- */
void tp_order_thing(const float (*corner)[3], float reach) {
    static const uint8_t side[12][3] = { { 0, 1, 3 }, { 0, 3, 2 }, { 4, 6, 7 }, { 4, 7, 5 }, { 0, 4, 5 }, { 0, 5, 1 },
                                         { 2, 3, 7 }, { 2, 7, 6 }, { 0, 2, 6 }, { 0, 6, 4 }, { 1, 5, 7 }, { 1, 7, 3 } };
    float mid[3] = { 0.0f, 0.0f, 0.0f }, seen[8][3], near_to = 1e9f, far_to = 0.0f;
    if (O.things >= OR_THINGS) return;
    or_thing *t = &O.thing[O.things];
    for (int k = 0; k < 8; ++k) {
        if (corner[k][2] < 1.0f) return;
        or_seen(corner[k], seen[k]);
        for (int j = 0; j < 3; ++j) mid[j] += corner[k][j] / 8.0f;
        near_to = or_least(near_to, corner[k][2]); far_to = or_most(far_to, corner[k][2]);
    }
    for (int k = 0; k < 8; ++k) {
        float c[3];
        for (int j = 0; j < 3; ++j) c[j] = mid[j] + (corner[k][j] - mid[j]) * OR_CORE;
        or_seen(c, t->core[k]);
    }
    t->reach = reach;                        /* its polygons are sorted by the middle of their corners, a little nearer or further */
    t->near_to = (uint16_t)or_most(near_to / 8.0f - 2.0f, (float)OR_FRONT);
    t->far_to = (uint16_t)or_least(far_to / 8.0f + 2.0f, (float)OR_BACK - 1.0f);
    t->in_front = t->close = t->behind = 0;
    for (int k = 0; k < 12; ++k) {
        const float c[3][3] = { { seen[side[k][0]][0], seen[side[k][0]][1], seen[side[k][0]][2] },
                                { seen[side[k][1]][0], seen[side[k][1]][1], seen[side[k][1]][2] },
                                { seen[side[k][2]][0], seen[side[k][2]][1], seen[side[k][2]][2] } };
        or_polygon p;
        if (or_shape(&p, c)) or_cover(&p, O.things, O.thing_depth, O.thing_at);
    }
    ++O.things;
}

/* Does the plane it lies in go through the middle part of a thing? */
static int or_cuts(const or_polygon *p, const or_thing *t) {
    int n = 0;
    for (int k = 0; k < 8; ++k) n += or_depth(p, t->core[k][0], t->core[k][1]) < t->core[k][2];
    return n > 0 && n < 8;
}

/* ---- the order ---- */
static void or_put(uint32_t from, uint32_t first, uint32_t then) {     /* from: where the pairs of the one being compared begin */
    for (uint32_t k = O.pairs; k > from; --k) if (O.pair[k - 1u].first == first && O.pair[k - 1u].then == then) { ++O.pair[k - 1u].dots; return; }
    if (O.pairs < OR_PAIRS) O.pair[O.pairs++] = (or_pair){ (uint16_t)first, (uint16_t)then, 1u, 0u };
}

/* The furthest dot in each square of the finished buffer (0: one with nothing), and with it a quick answer: is all of a polygon behind what is
 * there, also a dot further on each side, as or_compare looks? 1 only when that is certain. In a Crash level it is three out of four */
#define OR_TILE 8
int tp_order_plain;                          /* the tests: without the quick answer */
static float or_far[(TP_ORDER_HIGH + OR_TILE - 1) / OR_TILE][(TP_ORDER_WIDE + OR_TILE - 1) / OR_TILE];
static void or_tiles(void) {
    for (int v = 0; v < TP_ORDER_HIGH; v += OR_TILE) for (int u = 0; u < O.wide; u += OR_TILE) {
        float far_one = 1e6f;
        for (int y = v; y < v + OR_TILE && y < TP_ORDER_HIGH; ++y) for (int x = u; x < u + OR_TILE && x < O.wide; ++x) far_one = or_least(far_one, O.depth[y][x]);
        or_far[v / OR_TILE][u / OR_TILE] = far_one * OR_SAME;
    }
}
static int or_is_hidden(const or_polygon *p) {
    int y0;
    const int y1 = or_rows(p, 1.0f, &y0);
    const int x0 = or_from(or_least(p->x[0], or_least(p->x[1], p->x[2])) - 1.0f), x1 = or_to(or_most(p->x[0], or_most(p->x[1], p->x[2])) + 1.0f);
    if (y0 > y1 || x0 > x1) return 0;
    for (int v = y0 / OR_TILE; v <= y1 / OR_TILE; ++v) {
        const int top = v * OR_TILE, y = p->down > 0.0f ? (top + OR_TILE - 1 < y1 ? top + OR_TILE - 1 : y1) : (top > y0 ? top : y0);
        for (int u = x0 / OR_TILE; u <= x1 / OR_TILE; ++u) {
            const int left = u * OR_TILE, x = p->across > 0.0f ? (left + OR_TILE - 1 < x1 ? left + OR_TILE - 1 : x1) : (left > x0 ? left : x0);
            if (or_depth(p, (float)x, (float)y) * 1.0001f >= or_far[v][u]) return 0;      /* its nearest dot in this square; a little nearer for the rounding */
        }
    }
    return 1;
}

/* One polygon at each of its dots: does it show (a dot further on each side: a sliver may cover the middle of none), what
 * comes before it or after it, on which side of a thing is it */
static void or_compare(uint32_t i) {
    or_polygon *p = &O.polygon[i];
    const uint32_t from = O.pairs;
    const int hides = p->how & TP_ORDER_HIDES;
    uint16_t asked[OR_THINGS];
    uint32_t n_asked = 0;
    int row;
    for (const int last = or_rows(p, 1.0f, &row); row <= last; ++row) {
        const float y = (float)row;
        float a, b, c, d;
        if (!or_reach(p, y - 1.0f, y + 1.0f, &a, &b)) continue;
        const int in = or_reach(p, y, y, &c, &d), first = in ? or_from(c) : 1, last_in = in ? or_to(d) : 0, to = or_to(b + 1.0f);
        int x = or_from(a - 1.0f);
        for (float n = or_depth(p, (float)x, y); x <= to; ++x, n += p->across) {
            const float by = O.depth[row][x];
            const int behind = n < by * OR_SAME;
            if (!behind) p->shows = 1;
            if (x < first || x > last_in) continue;
            const uint32_t f = O.front[row][x];
            if (by > 0.0f && f != i) {                       /* on the same surface: the see-through one, else the file's first is on top */
                const int under = behind || (hides && p->file > O.polygon[f].file);
                or_put(from, under ? i : f, under ? f : i);
            }
            if (!hides && !behind) {
                const float other = O.clear_depth[row][x];
                const uint32_t g = O.clear[row][x];
                if (other > 0.0f && g != i) or_put(from, n < other ? i : g, n < other ? g : i);
                if (n >= other) { O.clear_depth[row][x] = n; O.clear[row][x] = (uint16_t)i; }
            }
            const float box = O.thing_depth[row][x];
            if (box > 0.0f) {
                or_thing *t = &O.thing[O.thing_at[row][x]];
                if (!(t->in_front | t->close | t->behind)) asked[n_asked++] = O.thing_at[row][x];
                if (n <= box) ++t->behind;
                else if (n - box < t->reach * n * box) ++t->close;       /* 1 / box - 1 / n: how far it is in front */
                else ++t->in_front;
            }
        }
    }
    for (uint32_t k = 0; k < n_asked; ++k) {                 /* by the most dots; one that stands in it is behind it: a crate against a wall is seen whole */
        or_thing *t = &O.thing[asked[k]];
        if (or_cuts(p, t)) t->behind += t->close; else t->in_front += t->close;
        if (t->in_front <= t->behind) { if (p->low <= t->far_to) p->low = (uint16_t)(t->far_to + 1u); }
        else if (p->high >= t->near_to) p->high = (uint16_t)(t->near_to - 1u);
        t->in_front = t->close = t->behind = 0;
    }
    if (!p->shows && !(p->how & TP_ORDER_KEEP)) O.pairs = from;
}

static uint32_t or_ready[TP_BUCKET_LAST + 1u];               /* by bucket: 1 + a polygon that nothing left is behind */
static uint32_t or_ready_now(uint32_t i, uint32_t b) {
    or_polygon *p = &O.polygon[i];
    p->next = (uint16_t)or_ready[p->bucket];
    or_ready[p->bucket] = i + 1u;
    return p->bucket > b ? p->bucket : b;
}

/* Those still to draw, side by side: what each waits for, and which it is. A ring makes the whole of it be searched, some hundred times a picture */
static uint32_t or_waits[65536];
static uint16_t or_who[65536];

uint32_t tp_order_make(void) {
    uint32_t b = 0, n = 0, all = 0;
    for (uint32_t i = O.polygons; i-- > 0;) {                /* the sky first, the file's first on top */
        or_polygon *p = &O.polygon[i];
        if (!(p->how & TP_ORDER_SKY)) continue;
        p->done = p->shows = 1;
        O.order[n++] = (uint16_t)i;
    }
    const uint32_t skies = n;
    or_tiles();
    for (uint32_t i = 0; i < O.polygons; ++i) {
        or_polygon *p = &O.polygon[i];
        if (p->done) continue;
        if (p->thin) p->shows = 1; else if (tp_order_plain || p->how & TP_ORDER_KEEP || !or_is_hidden(p)) or_compare(i);
        if (p->shows || (p->how & TP_ORDER_KEEP)) ++all; else p->done = 1;
    }
    for (uint32_t k = 0; k < O.pairs; ++k) {
        or_pair *q = &O.pair[k];
        q->next = O.polygon[q->first].pair; O.polygon[q->first].pair = k + 1u;
        ++O.polygon[q->then].before; O.polygon[q->then].wait += q->dots;
    }
    memset(or_ready, 0, sizeof or_ready);
    uint32_t left = 0;
    for (uint32_t i = 0; i < O.polygons; ++i) if (!O.polygon[i].done) {
        O.polygon[i].place = (uint16_t)left; or_who[left] = (uint16_t)i; or_waits[left++] = O.polygon[i].wait;       /* its place in that list until it is drawn */
        if (!O.polygon[i].before) b = or_ready_now(i, b);
    }
    /* the furthest of the ready ones, one after the other. None ready: they go round in a ring, and the one that spoils the fewest dots is next */
    while (n < skies + all) {
        while (b > 0u && !or_ready[b]) --b;
        uint32_t i = or_ready[b];
        if (i) or_ready[b] = O.polygon[--i].next;
        else {
            uint32_t least = UINT32_MAX, k = 0;
            for (uint32_t j = 0; j < left; ++j) least = or_waits[j] < least ? or_waits[j] : least;
            while (or_waits[k] != least) ++k;
            i = or_who[k];
        }
        or_polygon *p = &O.polygon[i];
        or_waits[p->place] = UINT32_MAX;
        p->done = 1; p->place = (uint16_t)n;
        O.order[n++] = (uint16_t)i;
        for (uint32_t k = p->pair; k; k = O.pair[k - 1u].next) {
            or_polygon *q = &O.polygon[O.pair[k - 1u].then];
            q->wait -= O.pair[k - 1u].dots;
            if (!q->done) or_waits[q->place] = q->wait;
            if (!--q->before && !q->done) b = or_ready_now(O.pair[k - 1u].then, b);
        }
    }
    /* the buckets: none further than what is drawn before it may be, none nearer than what is drawn after it is */
#define OR_LATER(p, q) for (uint32_t k_ = (p)->pair; k_; k_ = O.pair[k_ - 1u].next) if ((q = &O.polygon[O.pair[k_ - 1u].then])->place > (p)->place)
    for (uint32_t k = skies; k < n; ++k) {
        const or_polygon *p = &O.polygon[O.order[k]];
        or_polygon *q;
        OR_LATER(p, q) if (q->high > p->high) q->high = p->high;
    }
    for (uint32_t k = n; k-- > skies;) {
        or_polygon *p = &O.polygon[O.order[k]], *q;
        if (p->bucket < p->low) p->bucket = p->low;
        if (p->bucket > p->high) p->bucket = p->high;
        OR_LATER(p, q) if (p->bucket < q->bucket) p->bucket = q->bucket;
    }
#undef OR_LATER
    return O.drawn = n;
}

uint32_t tp_order_at(uint32_t place) { return O.order[place]; }
uint32_t tp_order_bucket(uint32_t polygon) { return O.polygon[polygon].bucket; }
int tp_order_shows(uint32_t polygon) { return O.polygon[polygon].shows; }
