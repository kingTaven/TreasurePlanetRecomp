/* tp_scene.c - scenery too large for the game: a custom level drawn and made solid from a file of its own.
 *
 * A level's record may name a scenery file (tp_customlevels.c). tools/levels/tp_crashscene.py makes it from a whole
 * Crash Bandicoot level and describes it: 32,000 triangles, where the game's own levels have 3,000 to 8,000 polygons.
 * The world record in the level's WAD has no scenery then, only small tables of solid faces, all empty, so the game
 * itself draws nothing and finds no ground. Both are done here, from the file, which stays in the PC's memory:
 *
 *   drawing: when the game would draw its world (TP_HOOK_WORLD). The triangles in view go through the game's camera
 *     into its own depth buckets, so Jim, the objects and the scenery cover each other as in any level; which one is
 *     drawn before which is worked out dot by dot (tp_order.c). They are placed exactly (floats), seen from both sides
 *     as in Crash, and cut where the PlayStation's chip would not take them. The packets lie in memory of their own in
 *     the GPU DMA aperture, two buffers in turn like the game's, and cost the game no time.
 *   solid: the game asks four routines about the faces in one cell of its collision grid (TP_HOOK_*_CELL). Here a
 *     cell holds hundreds. So before each question the faces near it are put into the world record's tables, and
 *     their list where every cell's list is. A face keeps its number there as long as there is room: the game
 *     remembers the ones Jim touches by it. A Jim wedged between two of them is let out (sc_wedged).
 *
 * Which face each number holds is in the game's memory (the 4th number of its normal), so it survives a save state; a
 * running check beside the first two corners tells when a state was loaded, and everything is read again.
 *
 * A file of version 2 also brings its pictures along, more than video memory has room for: each is loaded when it is needed
 * (tp_pictures.c). And Crash's own crates, doors, robots and platforms (tp_things.c): they are drawn here among the scenery,
 * and what of them is solid is a box each, whose faces are numbered after the file's own.
 *
 * Nothing here runs unless an installed level names such a file, and nothing is drawn or written outside that level. */
#include "tp_scene.h"
#include "tp_customlevels.h"
#include "tp_flycam.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_order.h"
#include "tp_pictures.h"
#include "tp_things.h"
#include "mod_plugins.h"
#include "pgxp.h"
#include "psx_motion.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SC_MAGIC      0x43535054u           /* "TPSC" */
#define SC_PLAIN      1u                    /* version 1: the scenery alone, its pictures in the level's own */
#define SC_WHOLE      2u                    /* version 2: with its pictures and things */
#define SC_NONE       0xFFFFu
/* drawing */
#define SC_SPACE      (1024u * 1024u)       /* bytes of packets a picture: a whole level's from far above, nearly */
#define SC_PACKET     10u                   /* words of the largest: the tag and a textured triangle */
#define SC_POLYGONS   (SC_SPACE / (4u * SC_PACKET))
#define SC_NEAR       16.0f                 /* nothing nearer to the camera is drawn */
#define SC_BESIDE     64.0f                 /* a cut polygon goes on this far beside the screen */
#define SC_WIDE       1023                  /* the chip draws nothing this wide or high, and no corner further out */
#define SC_HIGH       511
#define SC_CORNERS    12                    /* a triangle cut on five sides has at most 8 */
#define SC_HIDES      0x80u                 /* in a texture's command: nothing behind it shows */
#define SC_JIM_HALF   22.0f                 /* Jim as the scenery is sorted around him: half as wide, */
#define SC_JIM_FEET   (-32.0f)              /* from here... */
#define SC_JIM_HEAD   98.0f                 /* ...to here, from the place the game keeps */
#define SC_SHADOW     45.0f                 /* half the shadow */
#define SC_PICKUP     40.0f                 /* half a pickup */
#define SC_LISTED     1024u                 /* no list of the game's is longer */
#define SC_MOTION_RA  0x8B000000u           /* Smooth Motion tells the clusters apart by it, as it does the game's routines */
#define SC_MOTION_CUT 0x8C000000u           /* ...and their cut triangles */
#define SC_MOTION_OWN 0x8D000000u           /* ...and Crash's things */
#define SC_PARTS      640u                  /* triangles and corners of a thing: at most */
#define SC_BOXES      GO_OBJECTS            /* their boxes, by the thing's number */
#define SC_SIDES      12u                   /* faces a box */
/* solid */
#define SC_SQUARE     8u                    /* the faces are looked up by squares of 256 units */
#define SC_SQUARES    (32768u >> SC_SQUARE)
#define SC_SLOTS      4096u                 /* faces in the world record's tables: at most */
#define SC_LIST       1024u                 /* numbers in its list, the end mark not counted (tp_crashscene.py) */
#define SC_MARGIN     32                    /* a straight way down asks this much around it, a cell of the grid around itself */
#define SC_SLACK      3                     /* the game counts in whole numbers: this much further for the others */
#define SC_FLAT       0.8f                  /* the height part of a normal: Jim stands on what is flatter and slides on the rest */
#define SC_TOUCH      2.0f                  /* past its edge a steep face counts when the ball gets this deep into it... */
#define SC_OVER       0.7f                  /* ...and the edge is not this much under it: Jim rolls over a step of 9 units */
#define SC_STRIDE     8.0f                  /* looked at this often along the way */
#define SC_WEDGED     15u                   /* Jim is wedged after so many pictures in which nothing helps, ... */
#define SC_STILL      40                    /* ...in a box this large: a jump rises 287 in 8 */
#define SC_CROWD      15u                   /* on the ground: when the moves meet so many faces (the game stops at 16) */
#define SC_LEAP       512                   /* further from one picture to the next: put there (a save state, a restart) */
#define SC_PLACES     32u                   /* where Jim stood last: so many places, ... */
#define SC_STEP       64                    /* ...this far apart */
#define SC_AWAY       128                   /* this near to a gap is no place to put Jim back: the next step leads in again */

typedef struct { float x, y, z; uint8_t color[4]; } sc_vertex;
typedef struct { uint16_t v[3], texture; } sc_triangle;
typedef struct { uint8_t command, mask, period, phase; uint32_t frame; } sc_texture;
typedef struct { uint16_t uv[3], clut, page, sheet; } sc_frame;       /* sheet: 0, it has its place in video memory; else 1 + which one, and uv from its corner */
typedef struct { float x, y, z, radius; uint32_t vertex, vertices, triangle, triangles; } sc_cluster;
typedef struct { float lo[3], hi[3]; uint8_t color[3], sky; } sc_room;
typedef struct { int16_t at[3], zero; } sc_place;
typedef struct { uint16_t v[3], normal, beside[3], surface; } sc_face;
typedef struct { uint32_t magic, version, vertices, triangles, textures, frames, clusters, skies, rooms, points, faces, normals; } sc_header;

typedef struct { float at[3]; int32_t x, y; uint32_t out; } sc_seen;      /* a vertex: from the camera, on screen (16.16), SC_OUT_* */
typedef struct { float at[3], rel[3], uv[2], color[3]; } sc_corner;      /* the same for a triangle that is cut; rel: in the world's directions */
typedef struct { int16_t lo[3], hi[3]; } sc_box;

enum { SC_OUT_LEFT = 1, SC_OUT_RIGHT = 2, SC_OUT_UP = 4, SC_OUT_DOWN = 8, SC_OUT_FAR = 16, SC_OUT_NEAR = 32, SC_OUT_CHIP = 64 };

static struct {
    uint32_t space;                          /* the two packet buffers, 0: no level needs them */
    const char *path;                        /* the file read last (tp_custom_scenery's own string) */
    uint8_t *data;                           /* that file, NULL: it is not usable */
    sc_header n;
    const sc_vertex *vertex;
    const sc_triangle *triangle;
    const sc_texture *texture;
    const sc_frame *frame;
    const sc_cluster *cluster;
    const sc_room *room;
    sc_place *point, *normal;                /* these three: longer than in the file, by the boxes' */
    sc_face *face;
    uint32_t sheets, faces;                  /* the file's sheets of pictures; its faces and the boxes' */
    /* drawing */
    uint8_t *flat;                           /* by triangle: a floor or a ceiling */
    float (*extent)[2][3];                   /* by cluster: the box around it */
    uint32_t *shown, *shown_in;              /* by triangle, by cluster: the last picture it could be seen in */
    struct { float near_to; uint32_t i; } *order;    /* the clusters in view, the nearest first */
    sc_seen *seen;                           /* a cluster's vertices */
    uint32_t *cut;                           /* a cluster's triangles to cut */
    uint32_t *out, words;                    /* a picture's packets */
    struct { uint32_t node, triangle, cluster, sheet; } polygon[SC_POLYGONS];        /* where its packet begins; which one it is, or a part of; its picture */
    uint32_t polygons, picture;
    uint32_t most_polygons, dropped;
    /* solid */
    uint32_t *square, *in_square;            /* by square: its first face; the faces */
    sc_box *box;                             /* by face */
    uint32_t *asked;                         /* by face: the last question it was near */
    uint16_t *slot_of;                       /* by face: its number in the game's tables, SC_NONE: not there */
    uint32_t slots;
    uint16_t face_in[SC_SLOTS], link[SC_SLOTS][3];   /* by number: the face; the numbers across its edges */
    uint32_t used[SC_SLOTS];                 /* the last question that needed it */
    uint32_t question, tables, check;        /* tables: where the vertices were when all this was read */
    uint32_t most_near, moved;
    int full;
    int ground_at[3], ground;                /* the place sc_stands was asked about last, and its answer */
    int stood[SC_PLACES][3], gap[3];         /* where Jim stood last, the latest at the end; where Jim hung last */
    uint32_t places, hung;
    int lo[3], hi[3], way[2];                /* the box Jim has not left; what the player pushed first in it */
    uint8_t solid[SC_BOXES];                 /* a thing's box: 0 none, 1 its top, 2 all of it */
    sc_box around[SC_BOXES];
} S;

/* ---- the file ---- */
static uint32_t sc_measure(const sc_header *h, uint32_t size) {       /* where the tables end: in version 1 they fill the file exactly */
    const uint64_t n = sizeof *h + (uint64_t)h->vertices * sizeof(sc_vertex) + (uint64_t)h->triangles * sizeof(sc_triangle) +
        (uint64_t)h->textures * sizeof(sc_texture) + (uint64_t)h->frames * sizeof(sc_frame) + (uint64_t)h->clusters * sizeof(sc_cluster) +
        (uint64_t)h->rooms * sizeof(sc_room) + ((uint64_t)h->points + h->normals) * sizeof(sc_place) + (uint64_t)h->faces * sizeof(sc_face);
    return h->magic == SC_MAGIC && (h->version == SC_PLAIN ? n == size : h->version == SC_WHOLE && n < size) && h->skies <= h->clusters && h->faces &&
        h->faces < SC_NONE - SC_BOXES * SC_SIDES && h->points < SC_NONE - SC_BOXES * 8u && h->normals < SC_NONE - 6u ? (uint32_t)n : 0u;
}

static int sc_sound(void) {                                           /* every number in it points inside its table */
    for (uint32_t i = 0; i < S.n.clusters; ++i) {
        const sc_cluster *c = &S.cluster[i];
        if (c->vertex > S.n.vertices || c->vertices > S.n.vertices - c->vertex ||
            c->triangle > S.n.triangles || c->triangles > S.n.triangles - c->triangle) return 0;
        for (uint32_t k = c->triangle; k < c->triangle + c->triangles; ++k) {
            const sc_triangle *t = &S.triangle[k];
            if (t->v[0] >= c->vertices || t->v[1] >= c->vertices || t->v[2] >= c->vertices || t->texture >= S.n.textures) return 0;
        }
    }
    for (uint32_t i = 0; i < S.n.textures; ++i) {
        const sc_texture *t = &S.texture[i];
        if ((t->command & 4u) && (t->frame >= S.n.frames || t->mask >= S.n.frames - t->frame || t->period > 31u)) return 0;
    }
    for (uint32_t i = 0; i < S.n.frames; ++i) if (S.frame[i].sheet > S.sheets) return 0;
    for (uint32_t i = 0; i < S.n.faces; ++i) {
        const sc_face *f = &S.face[i];
        if (f->normal >= S.n.normals) return 0;
        for (int k = 0; k < 3; ++k) if (f->v[k] >= S.n.points || (f->beside[k] != SC_NONE && f->beside[k] >= S.n.faces)) return 0;
    }
    return 1;
}

static void *sc_room_for(size_t n, size_t size) { return calloc(n ? n : 1u, size); }
static void *sc_longer(const void *from, size_t n, size_t more, size_t size) {
    void *to = sc_room_for(n + more, size);
    if (to) memcpy(to, from, n * size);
    return to;
}

/* The boxes' faces: the top's two first, the bottom's last; a corner's number has a bit each for x, y, z. Where they are comes later (tp_scene_box) */
static void sc_boxes(void) {
    static const uint8_t side[6][4] = { { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 1, 3, 7, 5 }, { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 0, 2, 3, 1 } };
    static const int16_t out[6][3] = { { 0, 0, 4096 }, { 0, -4096, 0 }, { 4096, 0, 0 }, { 0, 4096, 0 }, { -4096, 0, 0 }, { 0, 0, -4096 } };
    for (uint32_t k = 0; k < 6u; ++k) memcpy(S.normal[S.n.normals + k].at, out[k], sizeof out[k]);
    for (uint32_t b = 0; b < SC_BOXES; ++b) {
        sc_face *f = &S.face[S.n.faces + b * SC_SIDES];
        for (uint32_t k = 0; k < SC_SIDES; ++k) {
            const uint8_t *c = side[k / 2u];
            f[k].v[0] = (uint16_t)(S.n.points + 8u * b + c[0]);
            f[k].v[1] = (uint16_t)(S.n.points + 8u * b + c[1u + (k & 1u)]);
            f[k].v[2] = (uint16_t)(S.n.points + 8u * b + c[2u + (k & 1u)]);
            f[k].normal = (uint16_t)(S.n.normals + k / 2u);
            f[k].surface = SC_NONE;
        }
        for (uint32_t k = 0; k < SC_SIDES; ++k) for (uint32_t e = 0; e < 3u; ++e)
            for (uint32_t o = 0; o < SC_SIDES; ++o) for (uint32_t g = 0; g < 3u; ++g)
                if (f[o].v[g] == f[k].v[(e + 1u) % 3u] && f[o].v[(g + 1u) % 3u] == f[k].v[e]) f[k].beside[e] = (uint16_t)(S.n.faces + b * SC_SIDES + o);
    }
}

static int sc_prepare(void) {
    const uint32_t own = S.n.version == SC_WHOLE ? GO_OBJECTS : 0u, faces = S.n.faces + own * SC_SIDES;       /* room for its things */
    uint32_t most = 1;
    for (uint32_t i = 0; i < S.n.clusters; ++i) if (S.cluster[i].vertices > most) most = S.cluster[i].vertices;
    S.faces = faces;
    S.flat = sc_room_for(S.n.triangles + own * SC_PARTS, 1);
    S.extent = sc_room_for(S.n.clusters, sizeof *S.extent);
    S.shown = sc_room_for(S.n.triangles + own * SC_PARTS, sizeof *S.shown);
    S.shown_in = sc_room_for(S.n.clusters + own, sizeof *S.shown_in);
    S.order = sc_room_for(S.n.clusters, sizeof *S.order);
    S.seen = sc_room_for(most, sizeof *S.seen);
    S.cut = sc_room_for(S.n.triangles, sizeof *S.cut);
    S.square = sc_room_for(SC_SQUARES * SC_SQUARES + 1u, sizeof *S.square);
    S.box = sc_room_for(faces, sizeof *S.box);
    S.asked = sc_room_for(S.n.faces, sizeof *S.asked);
    S.slot_of = sc_room_for(faces, sizeof *S.slot_of);
    if (!S.flat || !S.extent || !S.shown || !S.shown_in || !S.order || !S.seen || !S.cut || !S.square || !S.box || !S.asked || !S.slot_of) return 0;
    for (uint32_t i = 0; i < S.n.clusters; ++i) {
        const sc_vertex *v = S.vertex + S.cluster[i].vertex;
        for (int j = 0; j < 3; ++j) { S.extent[i][0][j] = 1e9f; S.extent[i][1][j] = -1e9f; }
        for (uint32_t k = 0; k < S.cluster[i].vertices; ++k) {
            const float p[3] = { v[k].x, v[k].y, v[k].z };
            for (int j = 0; j < 3; ++j) { S.extent[i][0][j] = fminf(S.extent[i][0][j], p[j]); S.extent[i][1][j] = fmaxf(S.extent[i][1][j], p[j]); }
        }
        for (uint32_t k = S.cluster[i].triangle; k < S.cluster[i].triangle + S.cluster[i].triangles; ++k) {
            const sc_vertex *a = v + S.triangle[k].v[0], *b = v + S.triangle[k].v[1], *c = v + S.triangle[k].v[2];
            const float u[3] = { b->x - a->x, b->y - a->y, b->z - a->z }, w[3] = { c->x - a->x, c->y - a->y, c->z - a->z };
            const float x = u[1] * w[2] - u[2] * w[1], y = u[2] * w[0] - u[0] * w[2], z = u[0] * w[1] - u[1] * w[0];
            S.flat[k] = z * z > x * x + y * y;
        }
    }
    /* the faces by the squares they touch: counted, then put down from the back */
    for (int put = 0; put < 2; ++put) {
        for (uint32_t i = S.n.faces; i-- > 0;) {
            sc_box *b = &S.box[i];
            for (int k = 0; k < 3; ++k) {
                const int p0 = S.point[S.face[i].v[0]].at[k], p1 = S.point[S.face[i].v[1]].at[k], p2 = S.point[S.face[i].v[2]].at[k];
                b->lo[k] = (int16_t)(p0 < p1 ? p0 < p2 ? p0 : p2 : p1 < p2 ? p1 : p2);
                b->hi[k] = (int16_t)(p0 > p1 ? p0 > p2 ? p0 : p2 : p1 > p2 ? p1 : p2);
            }
            if (b->hi[0] < 0 || b->hi[1] < 0) continue;
            for (int y = b->lo[1] < 0 ? 0 : b->lo[1] >> SC_SQUARE; y <= b->hi[1] >> SC_SQUARE; ++y)
                for (int x = b->lo[0] < 0 ? 0 : b->lo[0] >> SC_SQUARE; x <= b->hi[0] >> SC_SQUARE; ++x) {
                    uint32_t *at = &S.square[(uint32_t)y * SC_SQUARES + (uint32_t)x];
                    if (put) S.in_square[--*at] = i; else ++*at;
                }
        }
        if (put) break;
        for (uint32_t i = 1; i <= SC_SQUARES * SC_SQUARES; ++i) S.square[i] += S.square[i - 1u];
        S.in_square = sc_room_for(S.square[SC_SQUARES * SC_SQUARES], sizeof *S.in_square);
        if (!S.in_square) return 0;
    }
    return 1;
}

static void sc_drop(void) {
    tp_pictures_close(); tp_things_close();
    memset(S.solid, 0, sizeof S.solid);
    free(S.point); free(S.normal); free(S.face);
    S.point = S.normal = NULL; S.face = NULL; S.sheets = 0;
    free(S.data); free(S.flat); free(S.extent); free(S.shown); free(S.shown_in); free(S.order); free(S.seen); free(S.cut); free(S.square); free(S.in_square); free(S.box); free(S.asked); free(S.slot_of);
    S.data = S.flat = NULL; S.extent = NULL; S.shown = S.shown_in = NULL; S.order = NULL; S.seen = NULL; S.cut = S.square = S.in_square = S.asked = NULL; S.box = NULL; S.slot_of = NULL;
    S.tables = 0;
}

static void sc_read(const char *path) {
    char file[64];
    uint32_t size = 0;
    sc_drop();
    S.path = path;                                                    /* once, whatever comes of it */
    snprintf(file, sizeof file, "%.*s", (int)strcspn(path, ";"), path);        /* this reader takes no ";1" */
    if (!psx_mod_read_disc_file(file, NULL, 0u, &size) || size < sizeof S.n || !(S.data = malloc(size)) ||
        !psx_mod_read_disc_file(file, S.data, size, &size)) {
        tp_log(TPL_LEVELSEL, "scenery file %s: can't be read", path);
        sc_drop();
        return;
    }
    memcpy(&S.n, S.data, sizeof S.n);
    const uint32_t end = sc_measure(&S.n, size), more = S.n.version == SC_WHOLE ? SC_BOXES : 0u;
    if (end) {
        const uint8_t *at = S.data + sizeof S.n;
        S.vertex = (const void *)at;   at += S.n.vertices * sizeof *S.vertex;
        S.triangle = (const void *)at; at += S.n.triangles * sizeof *S.triangle;
        S.texture = (const void *)at;  at += S.n.textures * sizeof *S.texture;
        S.frame = (const void *)at;    at += S.n.frames * sizeof *S.frame;
        S.cluster = (const void *)at;  at += S.n.clusters * sizeof *S.cluster;
        S.room = (const void *)at;     at += S.n.rooms * sizeof *S.room;
        S.point = sc_longer(at, S.n.points, more * 8u, sizeof *S.point);   at += S.n.points * sizeof *S.point;
        S.face = sc_longer(at, S.n.faces, more * SC_SIDES, sizeof *S.face); at += S.n.faces * sizeof *S.face;
        S.normal = sc_longer(at, S.n.normals, more ? 6u : 0u, sizeof *S.normal);
        at = S.data + end;
        if (more) {                                          /* two blocks, each with a name, its size, its tables */
            const uint32_t left = size - end, first = left >= 8u ? ((const uint32_t *)at)[1] : 0u;
            if (first >= 8u && !(first & 3u) && first < left && (S.sheets = (uint32_t)tp_pictures_open(at, first)) != 0u &&
                !tp_things_open(at + first, left - first, S.n.textures)) S.sheets = 0;
        }
        if (S.point && S.face && S.normal && (!more || S.sheets) && sc_sound() && sc_prepare()) {
            if (more) sc_boxes();
            tp_log(TPL_LEVELSEL, "scenery file %s: %u triangles, %u solid faces%s", path, S.n.triangles, S.n.faces, more ? ", with pictures and things" : "");
            return;
        }
    }
    tp_log(TPL_LEVELSEL, "scenery file %s: not one this version can use (%u bytes)", path, size);
    sc_drop();
}

/* A level with a scenery file is loaded, and its world record is in memory: tables of their own for each face (three
 * vertices, a normal), no scenery */
static int sc_here(void) {
    if (!S.space) return 0;
    const char *path = tp_custom_scenery();
    if (!path) {
        if (S.most_polygons) tp_log(TPL_MEM, "scenery file %s: at most %u polygons a picture (%u dropped), %u solid faces near a question, %u put in place%s",
                                    S.path, S.most_polygons, S.dropped, S.most_near, S.moved, S.full ? ", more than fit" : "");
        if (S.sheets && S.most_polygons) {
            uint32_t most, cells, missing;
            tp_pictures_report(&most, &cells, &missing);
            tp_log(TPL_MEM, "scenery file %s: at most %u of %u places for pictures at once%s", S.path, most, cells, missing ? ", more than fit" : "");
        }
        if (S.most_polygons) { tp_pictures_again(); tp_things_left(); }
        S.most_polygons = S.dropped = S.most_near = S.moved = 0;
        S.full = 0;
        return 0;
    }
    if (path != S.path) sc_read(path);
    S.slots = tp_r16(TP_WORLD_N_FACES);
    return S.data && S.slots && S.slots <= SC_SLOTS && tp_r16(TP_WORLD_N_REGIONS) == 0u &&
           tp_r16(TP_WORLD_N_VERTICES) == 3u * S.slots && tp_r16(TP_WORLD_N_NORMALS) == S.slots;
}

void tp_scene_activate(void) {
    if (S.space || !tp_custom_has_scenery()) return;
    S.out = malloc(SC_SPACE);
    if (S.out && tp_order_room(SC_POLYGONS)) S.space = psx_mod_alloc_gpu_dma_memory(2u * SC_SPACE + 64u, 64u);       /* and a mark: the picture drawn last */
    if (!S.space) { tp_log(TPL_MEM, "no room for the packets of a level's scenery file: it stays empty"); return; }
    tp_log(TPL_MEM, "a level has a scenery file: its packets at %08X, 2 x %u KB", S.space, SC_SPACE / 1024u);
}

/* ---- drawing ---- */
static struct {                              /* the view of the picture being drawn */
    float m[9], from[3];                     /* the camera: right, down, ahead of it = m * (place - from) */
    float cx, cy, h;                         /* the middle of the screen, how far it is */
    float left, right, up, down, far;        /* the screen's edges, the draw distance */
    int32_t ofx, ofy;
    int16_t rt[9];
    uint32_t base;                           /* the buffer its packets go to */
    uint32_t cluster;                        /* the one being drawn */
    int sky;                                 /* it is part of the sky */
    int exact, motion;                       /* the wobble fix, Smooth Motion */
    PGXPNativeWord corner[3];
} V;

static void sc_view(const CPUState *cpu) {
    const float margin = (float)psx_mod_widescreen_x_margin();
    for (uint32_t k = 0; k < 9u; ++k) { V.rt[k] = tp_s16(TP_VIEW_MATRIX + 2u * k); V.m[k] = (float)V.rt[k] / 4096.0f; }
    for (uint32_t k = 0; k < 3u; ++k) V.from[k] = (float)tp_s16(TP_VIEW_POS + 2u * k);
    V.ofx = (int32_t)cpu->gte_ctrl[24]; V.ofy = (int32_t)cpu->gte_ctrl[25];
    V.cx = (float)V.ofx / 65536.0f; V.cy = (float)V.ofy / 65536.0f;
    V.h = (float)(cpu->gte_ctrl[26] & 0xFFFFu);
    V.left = -margin; V.right = 512.0f + margin; V.up = 0.0f; V.down = 240.0f;
    V.far = (float)tp_r32(TP_VIEW_FAR);
    V.sky = 0;
    V.motion = g_psx_motion_on;
    V.exact = 0;
    if (pgxp_active()) {                                     /* a word's record, as the framework makes it for this picture */
        const uint32_t word = tp_r32(V.base);
        V.exact = pgxp_native_capture_words(&V.base, &word, V.corner, 1u);
        V.corner[1] = V.corner[2] = V.corner[0];
    }
}

static void sc_turn(const float *p, float *o) {
    for (int k = 0; k < 3; ++k) o[k] = V.m[3 * k] * p[0] + V.m[3 * k + 1] * p[1] + V.m[3 * k + 2] * p[2];
}

/* Is any of a ball in view? */
static int sc_in_view(const float *c, float r) {
    const float edge[4][3] = { { 1.0f, 0.0f, V.cx - V.left }, { -1.0f, 0.0f, V.right - V.cx },
                               { 0.0f, 1.0f, V.cy - V.up }, { 0.0f, -1.0f, V.down - V.cy } };
    if (c[2] + r < SC_NEAR || c[2] - r > V.far) return 0;
    for (int k = 0; k < 4; ++k) {
        const float *e = edge[k];
        if ((e[0] * c[0] + e[1] * c[1]) * V.h + e[2] * c[2] < -r * sqrtf(V.h * V.h + e[2] * e[2])) return 0;
    }
    return 1;
}

static int32_t sc_fixed(float v) { return (int32_t)floorf(v * 65536.0f); }
static uint32_t sc_word(int32_t x, int32_t y) { return ((uint32_t)(x >> 16) & 0xFFFFu) | (uint32_t)(y >> 16) << 16; }

static void sc_see(sc_seen *s, const float *rel) {
    sc_turn(rel, s->at);
    const float x = s->at[0] * V.h, y = s->at[1] * V.h, z = s->at[2];
    s->x = s->y = 0;
    s->out = (x < (V.left - V.cx) * z ? SC_OUT_LEFT : 0u) | (x > (V.right - V.cx) * z ? SC_OUT_RIGHT : 0u) |
             (y < (V.up - V.cy) * z ? SC_OUT_UP : 0u) | (y > (V.down - V.cy) * z ? SC_OUT_DOWN : 0u) | (z > V.far ? SC_OUT_FAR : 0u);
    if (z < SC_NEAR) { s->out |= SC_OUT_NEAR; return; }
    const float sx = V.cx + x / z, sy = V.cy + y / z;
    if (fabsf(sx) >= (float)SC_WIDE || fabsf(sy) >= (float)SC_WIDE) { s->out |= SC_OUT_CHIP; return; }
    s->x = sc_fixed(sx); s->y = sc_fixed(sy);
}

/* The corners of a box in front of the camera. from: its middle in the world's directions, from the camera's place */
static void sc_box_ahead(const float lo[3], const float hi[3], float o[8][3]) {
    for (int k = 0; k < 8; ++k) {
        const float p[3] = { (k & 1 ? hi : lo)[0], (k & 2 ? hi : lo)[1], (k & 4 ? hi : lo)[2] };
        sc_turn(p, o[k]);
    }
}

/* The clusters are drawn from the nearest on, and one whose box is behind what there is by then is left out: from the level's
 * start 30,800 of its triangles are ahead of the camera, and 3,000 can be seen. Not one seen in the last picture: Smooth
 * Motion's is halfway back to it */
static int sc_hidden(uint32_t i) {
    float lo[3], hi[3], box[8][3];
    if (S.shown_in[i] == S.picture - 1u) return 0;
    for (int k = 0; k < 3; ++k) { lo[k] = S.extent[i][0][k] - V.from[k]; hi[k] = S.extent[i][1][k] - V.from[k]; }
    sc_box_ahead(lo, hi, box);
    return tp_order_covered((const float (*)[3])box);
}

/* What the game draws itself, for the order: Jim and the shadow, the crates, the creatures, the pickups */
static void sc_thing(uint32_t at, float half, float from, float to) {
    const float p[3] = { (float)tp_s16(at) - V.from[0], (float)tp_s16(at + 2u) - V.from[1], (float)tp_s16(at + 4u) - V.from[2] };
    const float lo[3] = { p[0] - half, p[1] - half, p[2] + from }, hi[3] = { p[0] + half, p[1] + half, p[2] + to };
    const float mid[3] = { p[0], p[1], p[2] + (from + to) / 2.0f };
    float ball[3], box[8][3];
    sc_turn(mid, ball);
    if (!sc_in_view(ball, 1.5f * half + (to - from) / 2.0f)) return;
    sc_box_ahead(lo, hi, box);
    tp_order_thing((const float (*)[3])box, 2.2f * half);
}

static void sc_things(void) {
    uint32_t n = 0;
    sc_thing(TP_PLAYER_POS, SC_JIM_HALF, SC_JIM_FEET, SC_JIM_HEAD);
    if (tp_r32(TP_JIM_SHADOW_ON)) sc_thing(TP_JIM_SHADOW, SC_SHADOW, -8.0f, 2.0f);
    for (uint32_t list = 0; list < 2u; ++list)
        for (uint32_t c = tp_r32(list ? TP_ENTITY_HEAD : TP_BREAKABLE_HEAD); c && n < SC_LISTED; c = tp_r32(c + TP_ENT_NEXT), ++n) {
            const float half = 0.9f * (float)tp_r16(c + TP_ENT_RADIUS), high = (float)tp_r16(c + TP_ENT_HEIGHT);
            sc_thing(c, half, 0.0f, high > 2.0f * half ? high : 2.0f * half);
        }
    for (uint32_t kind = 0; kind < tp_r32(TP_PICKUP_KINDS_N) && kind < 64u; ++kind)
        for (uint32_t c = tp_r32(TP_PICKUP_LISTS + 4u * kind); c && n < SC_LISTED; c = tp_r32(c + TP_ENT_NEXT), ++n) sc_thing(c, SC_PICKUP, -SC_PICKUP, SC_PICKUP);
}

/* A vertex for Smooth Motion's record, as the GTE would have worked it out: the scenery's are whole numbers from the camera's place */
static void sc_moving(const float *rel, uint32_t word, const int32_t *exact) {
    static const int32_t still[3] = { 0, 0, 0 };
    int16_t v[3];
    int64_t mac[3];
    for (int k = 0; k < 3; ++k) v[k] = (int16_t)floorf(rel[k] + 0.5f);
    for (int k = 0; k < 3; ++k) mac[k] = (int64_t)V.rt[3 * k] * v[0] + (int64_t)V.rt[3 * k + 1] * v[1] + (int64_t)V.rt[3 * k + 2] * v[2];
    const int64_t z = mac[2] >> 12;
    psx_motion_vertex(v, mac[0], mac[1], mac[2], V.rt, still, V.ofx, V.ofy, (uint16_t)V.h, (uint16_t)(z < 0 ? 0 : z > 65535 ? 65535 : z), word,
                      V.exact ? exact : NULL);
}

/* Its bucket by the middle of its corners, as the game sorts. A floor's by its furthest: what stands on it is in front of it */
static uint32_t sc_bucket(const float *z, int flat) {
    float depth = (z[0] + z[1] + z[2]) / 3.0f;
    if (flat) depth = z[0] > z[1] ? z[0] > z[2] ? z[0] : z[2] : z[1] > z[2] ? z[1] : z[2];
    return depth > 0.0f ? (uint32_t)depth / 8u : 0u;
}

/* One triangle into the picture. at: 16.16 on screen; the last three vertices of Smooth Motion's record are its corners */
static void sc_put(const sc_texture *t, const sc_frame *f, uint32_t triangle, const int32_t at[3][2], const float *depth, const uint32_t *color,
                   const uint32_t *uv) {
    const uint32_t textured = t->command & 4u, step = textured ? 3u : 2u, most = 3u * step + 1u;
    if (S.polygons >= SC_POLYGONS || S.words + most > SC_SPACE / 4u) { ++S.dropped; return; }
    const int64_t round = (int64_t)(at[1][0] - at[0][0]) * (at[2][1] - at[0][1]) - (int64_t)(at[1][1] - at[0][1]) * (at[2][0] - at[0][0]);
    uint32_t *w = S.out + S.words, place[3];
    w[0] = (most - 1u) << 24;
    for (uint32_t k = 0; k < 3u; ++k) {
        const uint32_t i = round < 0 && k ? 3u - k : k;      /* the way round the game's own faces are: the wobble fix goes by it */
        uint32_t *c = w + 1u + k * step;
        c[0] = color[i] | (k ? 0u : (uint32_t)(t->command & 0x7Fu) << 24);
        c[1] = sc_word(at[i][0], at[i][1]);
        if (textured) c[2] = uv[i] | (uint32_t)(k == 0u ? f->clut : k == 1u ? f->page : 0u) << 16;
        place[k] = V.base + 4u * (S.words + 2u + k * step);
        if (V.motion) psx_motion_swc2(place[k], 12u + i);
        if (V.exact) {                                       /* depth: in full, as for one beyond the GTE's numbers */
            PGXPWordShadow *x = &V.corner[k].word;
            x->address = place[k] & 0x1FFFFFFFu; x->value = c[1]; x->valid = 1u;
            x->x16 = at[i][0]; x->y16 = at[i][1]; x->z = 65535u; x->projection.z = depth[i];
            x->flags = PGXP_F_VXY | PGXP_F_VZ | PGXP_F_UNCLAMPED;
        }
    }
    if (V.exact) (void)pgxp_native_publish_words(place, V.corner, 3u);
    float spot[3][2];
    for (int k = 0; k < 3; ++k) { spot[k][0] = (float)at[k][0] / 65536.0f - V.left; spot[k][1] = (float)at[k][1] / 65536.0f - V.up; }
    (void)tp_order_add((const float (*)[2])spot, depth, sc_bucket(depth, S.flat[triangle]), triangle, V.sky ? TP_ORDER_SKY :
                       (t->command & SC_HIDES ? TP_ORDER_HIDES : 0u) | (S.shown[triangle] == S.picture - 1u ? TP_ORDER_KEEP : 0u));
    S.polygon[S.polygons].sheet = f ? f->sheet : 0u;
    S.polygon[S.polygons].node = S.words;
    S.polygon[S.polygons].triangle = triangle;
    S.polygon[S.polygons++].cluster = V.cluster;
    S.words += most;
}

/* The part of a polygon on the inner side of a plane (e: right, down, ahead; at least d). A new corner is put where the
 * texture's dots are whole, a little further out, or in at the plane in front of the camera: a packet holds whole dots, and
 * a rounded one would make the texture swim */
static int sc_cut(const sc_corner *in, int n, sc_corner *out, const float *e, float d, int whole, int inward) {
    int m = 0;
    for (int i = 0; i < n && m < SC_CORNERS - 1; ++i) {      /* a turn adds two at most */
        const sc_corner *a = &in[i], *b = &in[(i + 1) % n];
        const float da = e[0] * a->at[0] + e[1] * a->at[1] + e[2] * a->at[2] - d, db = e[0] * b->at[0] + e[1] * b->at[1] + e[2] * b->at[2] - d;
        if (da >= 0.0f) out[m++] = *a;
        if ((da >= 0.0f) == (db >= 0.0f)) continue;
        if (da < 0.0f) { const sc_corner *was = a; a = b; b = was; }      /* from the inside out: the same for the triangle beside it */
        float t = da >= 0.0f ? da / (da - db) : db / (db - da);
        const float du = fabsf(b->uv[0] - a->uv[0]), dv = fabsf(b->uv[1] - a->uv[1]), dots = du > dv ? du : dv;
        if (whole && dots >= 1.0f) t = (inward ? floorf(t * dots) : ceilf(t * dots - 0.001f)) / dots;
        sc_corner *o = &out[m++];
        for (int k = 0; k < 3; ++k) {
            o->at[k] = a->at[k] + (b->at[k] - a->at[k]) * t;
            o->rel[k] = a->rel[k] + (b->rel[k] - a->rel[k]) * t;
            o->color[k] = a->color[k] + (b->color[k] - a->color[k]) * t;
            if (k < 2) o->uv[k] = a->uv[k] + (b->uv[k] - a->uv[k]) * t;
        }
    }
    return m;
}

/* A triangle the chip would not take, too near, too far beside the screen or too large: cut, and drawn as a fan */
static void sc_draw_cut(const sc_corner *tri, const sc_texture *t, const sc_frame *f, uint32_t triangle) {
    const float ahead[3] = { 0.0f, 0.0f, 1.0f };
    const float side[4][3] = { { V.h, 0.0f, V.cx - (V.left - SC_BESIDE) }, { -V.h, 0.0f, V.right + SC_BESIDE - V.cx },
                               { 0.0f, V.h, V.cy - (V.up - SC_BESIDE) }, { 0.0f, -V.h, V.down + SC_BESIDE - V.cy } };
    sc_corner a[SC_CORNERS], b[SC_CORNERS], *in, *out;
    int32_t at[SC_CORNERS][2];
    int n;
    for (int whole = f != NULL; ; whole = 0) {
        int ok = 1, lo[2] = { SC_WIDE, SC_WIDE }, hi[2] = { -SC_WIDE, -SC_WIDE };
        in = a; out = b;
        n = sc_cut(tri, 3, in, ahead, SC_NEAR, whole, 1);
        for (int k = 0; k < 4 && n >= 3; ++k) { sc_corner *was = in; n = sc_cut(in, n, out, side[k], 0.0f, whole, 0); in = out; out = was; }
        if (n < 3) return;
        for (int k = 0; k < n; ++k) for (int j = 0; j < 2; ++j) {
            float s = (j ? V.cy : V.cx) + in[k].at[j] * V.h / in[k].at[2];
            if (fabsf(s) >= (float)SC_WIDE) { ok = 0; s = s < 0.0f ? -(float)SC_WIDE : (float)SC_WIDE - 1.0f; }
            at[k][j] = sc_fixed(s);
            if (at[k][j] >> 16 < lo[j]) lo[j] = at[k][j] >> 16;
            if (at[k][j] >> 16 > hi[j]) hi[j] = at[k][j] >> 16;
        }
        if (!whole || (ok && hi[0] - lo[0] < SC_WIDE && hi[1] - lo[1] < SC_HIGH)) break;
    }
    for (int k = 1; k + 1 < n; ++k) {
        const int c[3] = { 0, k, k + 1 };
        int32_t spot[3][2];
        float depth[3];
        uint32_t color[3], uv[3];
        for (int j = 0; j < 3; ++j) {
            const sc_corner *p = &in[c[j]];
            memcpy(spot[j], at[c[j]], sizeof spot[j]);
            depth[j] = p->at[2];
            color[j] = (uint32_t)(p->color[0] + 0.5f) | (uint32_t)(p->color[1] + 0.5f) << 8 | (uint32_t)(p->color[2] + 0.5f) << 16;
            uv[j] = (uint32_t)(p->uv[0] + 0.5f) | (uint32_t)(p->uv[1] + 0.5f) << 8;
            if (V.motion) sc_moving(p->rel, sc_word(spot[j][0], spot[j][1]), spot[j]);
        }
        sc_put(t, f, triangle, spot, depth, color, uv);
    }
}

static void sc_draw_cluster(uint32_t i, uint32_t ticks) {
    const sc_cluster *c = &S.cluster[i];
    const sc_vertex *v = S.vertex + c->vertex;
    const float *from = V.from, none[3] = { 0.0f, 0.0f, 0.0f };
    if (V.sky && c->radius >= 0.0f) from = none;             /* the sky's places are from the camera, the black behind a doorway is in the level */
    uint32_t cuts = 0;
    V.cluster = i;
#define REL(p) { (p)->x - from[0], (p)->y - from[1], (p)->z - from[2] }
    for (uint32_t k = 0; k < c->vertices; ++k) { const float rel[3] = REL(&v[k]); sc_see(&S.seen[k], rel); }
    g_psx_motion_ra = SC_MOTION_RA + i;
    for (uint32_t k = c->triangle; k < c->triangle + c->triangles; ++k) {
        const sc_triangle *tri = &S.triangle[k];
        const sc_texture *t = &S.texture[tri->texture];
        const sc_seen *s[3] = { &S.seen[tri->v[0]], &S.seen[tri->v[1]], &S.seen[tri->v[2]] };
        const uint32_t in_none = s[0]->out & s[1]->out & s[2]->out, any = s[0]->out | s[1]->out | s[2]->out;
        int32_t at[3][2];
        for (int j = 0; j < 3; ++j) {
            at[j][0] = s[j]->x; at[j][1] = s[j]->y;
            if (V.motion) { const float rel[3] = REL(&v[tri->v[j]]); sc_moving(rel, sc_word(at[j][0], at[j][1]), at[j]); }   /* all of them, so a cluster's keep their order */
        }
        if (in_none & ~(uint32_t)SC_OUT_CHIP) continue;
        int large = (any & (SC_OUT_NEAR | SC_OUT_CHIP)) != 0;
        for (int j = 0; j < 3; ++j) {
            const int e = (j + 1) % 3;
            large |= abs((at[j][0] >> 16) - (at[e][0] >> 16)) >= SC_WIDE || abs((at[j][1] >> 16) - (at[e][1] >> 16)) >= SC_HIGH;
        }
        if (large) { S.cut[cuts++] = k; continue; }
        const sc_frame *f = (t->command & 4u) ? &S.frame[t->frame + ((t->phase + (ticks >> t->period)) & t->mask)] : NULL;
        const float depth[3] = { s[0]->at[2], s[1]->at[2], s[2]->at[2] };
        uint32_t color[3], uv[3] = { 0, 0, 0 };
        for (int j = 0; j < 3; ++j) {
            const uint8_t *q = v[tri->v[j]].color;
            color[j] = q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16;
            if (f) uv[j] = f->uv[j];
        }
        sc_put(t, f, k, (const int32_t (*)[2])at, depth, color, uv);
    }
    g_psx_motion_ra = SC_MOTION_CUT + i;
    for (uint32_t n = 0; n < cuts; ++n) {
        const sc_triangle *tri = &S.triangle[S.cut[n]];
        const sc_texture *t = &S.texture[tri->texture];
        const sc_frame *f = (t->command & 4u) ? &S.frame[t->frame + ((t->phase + (ticks >> t->period)) & t->mask)] : NULL;
        sc_corner corner[3];
        for (int j = 0; j < 3; ++j) {
            const sc_vertex *p = &v[tri->v[j]];
            const float rel[3] = REL(p);
            memcpy(corner[j].at, S.seen[tri->v[j]].at, sizeof corner[j].at);
            memcpy(corner[j].rel, rel, sizeof rel);
            for (int q = 0; q < 3; ++q) corner[j].color[q] = p->color[q];
            corner[j].uv[0] = f ? (float)(f->uv[j] & 255u) : 0.0f;
            corner[j].uv[1] = f ? (float)(f->uv[j] >> 8) : 0.0f;
        }
        sc_draw_cut(corner, t, f, S.cut[n]);
    }
#undef REL
}

/* The packets into the game's buckets, from the last to be drawn to the first: one that goes into a bucket later is drawn
 * earlier. So is what the game puts into them after this (Jim, the objects), as in its own levels */
static void sc_hand_over(uint32_t which) {
    static uint32_t first[TP_BUCKET_LAST + 1u], last[TP_BUCKET_LAST + 1u];       /* 1 + the packet's word, 0: none */
    memset(first, 0, sizeof first);
    const uint32_t drawn = tp_order_make();
    if (drawn > S.most_polygons) S.most_polygons = drawn;
    if (S.sheets) tp_pictures_begin(SC_SPACE / 4u - S.words);
    for (uint32_t k = drawn; k-- > 0;) {
        const uint32_t i = tp_order_at(k), b = tp_order_bucket(i), node = S.polygon[i].node;
        if (S.polygon[i].sheet) {                            /* where its picture is, or will be before it is drawn */
            uint32_t *w = S.out + node, uv, page;
            if (!tp_pictures_need(S.polygon[i].sheet - 1u, w[6] >> 23 & 1u, &uv, &page)) continue;
            w[3] += uv; w[6] += uv | page << 16; w[9] += uv;
        }
        if (first[b]) S.out[node] |= (V.base + 4u * (first[b] - 1u)) & 0xFFFFFFu; else last[b] = node + 1u;
        first[b] = node + 1u;
        if (tp_order_shows(i)) S.shown[S.polygon[i].triangle] = S.shown_in[S.polygon[i].cluster] = S.picture;
    }
    if (S.sheets) {                                          /* the new ones are loaded before anything is drawn */
        uint32_t end;
        const uint32_t at = S.words, words = tp_pictures_load(S.out + at, V.base + 4u * at, &end), b = TP_BUCKET_LAST;
        if (words) {
            if (first[b]) S.out[at + end] |= (V.base + 4u * (first[b] - 1u)) & 0xFFFFFFu; else last[b] = at + end + 1u;
            first[b] = at + 1u;
            S.words += words;
        }
    }
    for (uint32_t b = 0; b <= TP_BUCKET_LAST; ++b) {
        const uint32_t was = first[b] ? tp_r32(TP_BUCKETS + 8u * b) : 0u;
        if (was) S.out[last[b] - 1u] |= was & 0xFFFFFFu;
    }
    if (!S.words || !psx_mod_write_gpu_draw_memory(V.base, S.out, 4u * S.words)) return;
    (void)psx_mod_set_host_gpu_draw_range(which, V.base, 4u * S.words);
    for (uint32_t b = 0; b <= TP_BUCKET_LAST; ++b) {
        if (!first[b]) continue;
        if (!tp_r32(TP_BUCKETS + 8u * b)) tp_w32(TP_BUCKETS + 8u * b + 4u, V.base + 4u * (last[b] - 1u));
        tp_w32(TP_BUCKETS + 8u * b, V.base + 4u * (first[b] - 1u));
    }
}

/* The game draws once more before the last picture was shown: its packets are still linked, and in use */
static int sc_drawn_already(void) {
    for (uint32_t b = 0; b <= TP_BUCKET_LAST; ++b) if (tp_r32(TP_BUCKETS + 8u * b) - V.base < SC_SPACE) return 1;
    return 0;
}

/* Crash's own things: each like a cluster, its triangles numbered after the file's */
static void sc_draw_own(void) {
    static float place[SC_PARTS][3];
    static go_triangle part[SC_PARTS];
    static sc_seen seen[SC_PARTS];
    go_view view;
    for (int k = 0; k < 3; ++k) { view.eye[k] = V.from[k]; view.right[k] = V.m[k]; view.up[k] = -V.m[3 + k]; }
    for (int i = 1; i < GO_OBJECTS; ++i) {
        float mid[3], ball[3], radius;
        int corners;
        uint32_t which, cuts = 0;
        if (!tp_things_ball(i, mid, &radius)) continue;
        for (int k = 0; k < 3; ++k) mid[k] -= V.from[k];
        sc_turn(mid, ball);
        if (!sc_in_view(ball, radius)) continue;
        V.cluster = S.n.clusters + (uint32_t)i;
        if (S.shown_in[V.cluster] != S.picture - 1u) {
            float lo[3], hi[3], box[8][3];
            for (int k = 0; k < 3; ++k) { lo[k] = mid[k] - radius; hi[k] = mid[k] + radius; }
            sc_box_ahead(lo, hi, box);
            if (tp_order_covered((const float (*)[3])box)) continue;
        }
        const int n = tp_things_mesh(i, &view, place, (int)SC_PARTS, part, (int)SC_PARTS, &corners, &which);
        const uint32_t first = S.n.triangles + (uint32_t)i * SC_PARTS;
        for (int k = 0; k < corners; ++k) {
            for (int j = 0; j < 3; ++j) place[k][j] -= V.from[j];
            sc_see(&seen[k], place[k]);
        }
        for (int cut = 0; cut < 2 && (!cut || cuts); ++cut) {        /* those to cut after the others, as the clusters' */
            g_psx_motion_ra = SC_MOTION_OWN + 2u * which + (uint32_t)cut;
            for (int t = 0; t < n; ++t) {
                const go_triangle *p = &part[t];
                const sc_texture *x = &S.texture[p->texture];
                const sc_frame *f = (x->command & 4u) ? &S.frame[x->frame] : NULL;
                const sc_seen *s[3] = { &seen[p->v[0]], &seen[p->v[1]], &seen[p->v[2]] };
                const uint32_t any = s[0]->out | s[1]->out | s[2]->out;
                const float *a = place[p->v[0]], *b = place[p->v[1]], *c = place[p->v[2]];
                int32_t at[3][2];
                uint32_t uv[3] = { 0, 0, 0 };
                int large = (any & (SC_OUT_NEAR | SC_OUT_CHIP)) != 0;
                for (int j = 0; j < 3; ++j) {
                    at[j][0] = s[j]->x; at[j][1] = s[j]->y;
                    if (V.motion && !cut) sc_moving(place[p->v[j]], sc_word(at[j][0], at[j][1]), at[j]);
                }
                if (p->away || (s[0]->out & s[1]->out & s[2]->out & ~(uint32_t)SC_OUT_CHIP)) continue;
                for (int j = 0; j < 3; ++j) {
                    const int e = (j + 1) % 3;
                    large |= abs((at[j][0] >> 16) - (at[e][0] >> 16)) >= SC_WIDE || abs((at[j][1] >> 16) - (at[e][1] >> 16)) >= SC_HIGH;
                }
                cuts += (uint32_t)large;
                if (large != cut) continue;
                const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
                const float nx = u[1] * w[2] - u[2] * w[1], ny = u[2] * w[0] - u[0] * w[2], nz = u[0] * w[1] - u[1] * w[0];
                S.flat[first + (uint32_t)t] = nz * nz > nx * nx + ny * ny;
                if (f) for (int j = 0; j < 3; ++j)           /* a square's lower half: its 4th corner is across the first */
                    uv[j] = !p->half ? f->uv[j] : j < 2 ? f->uv[j + 1] : (uint32_t)f->uv[1] + f->uv[2] - f->uv[0];
                if (cut) {
                    sc_corner corner[3];
                    for (int j = 0; j < 3; ++j) {
                        memcpy(corner[j].at, s[j]->at, sizeof corner[j].at);
                        memcpy(corner[j].rel, place[p->v[j]], sizeof corner[j].rel);
                        for (int q = 0; q < 3; ++q) corner[j].color[q] = (float)(p->color[j] >> 8 * q & 255u);
                        corner[j].uv[0] = (float)(uv[j] & 255u); corner[j].uv[1] = (float)(uv[j] >> 8);
                    }
                    sc_draw_cut(corner, x, f, first + (uint32_t)t);
                    continue;
                }
                const float depth[3] = { s[0]->at[2], s[1]->at[2], s[2]->at[2] };
                sc_put(x, f, first + (uint32_t)t, (const int32_t (*)[2])at, depth, p->color, uv);
            }
        }
    }
}

/* What is behind everything: the color and the sky of the room the camera is in; black outside all of them. The donor level's own sky stays off */
static int sc_behind(void) {
    const sc_room *in = NULL;
    for (uint32_t i = 0; i < S.n.rooms && !in; ++i) {
        const sc_room *r = &S.room[i];
        if (V.from[0] >= r->lo[0] && V.from[0] < r->hi[0] && V.from[1] >= r->lo[1] && V.from[1] < r->hi[1] &&
            V.from[2] >= r->lo[2] && V.from[2] < r->hi[2]) in = r;
    }
    for (uint32_t k = 0; k < 3u; ++k) {
        tp_w8(tp_r32(TP_GP + TP_GP_RENDER_A) + TP_RB_BACK + k, in ? in->color[k] : 0u);
        tp_w8(tp_r32(TP_GP + TP_GP_RENDER_B) + TP_RB_BACK + k, in ? in->color[k] : 0u);
    }
    tp_w32(TP_SKY_ON, 0u);
    return in && in->sky;
}

static int sc_nearer(const void *a, const void *b) {
    const float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static void sc_at(uint32_t a, int *o) { for (uint32_t k = 0; k < 3u; ++k) o[k] = tp_s16(a + 2u * k); }

static int sc_apart(const int *a, const int *b, int by) { return abs(a[0] - b[0]) > by || abs(a[1] - b[1]) > by || abs(a[2] - b[2]) > by; }

/* where the player wants Jim to go, right and down: the stick, else the buttons */
static void sc_pushed(int *way) {
    const uint16_t pad = tp_r16(TP_PAD_RAW), held = pad ? (uint16_t)~pad : 0u;                /* active low; 0: no pad */
    for (uint32_t k = 0; k < 2u; ++k) {
        way[k] = tp_r8(TP_JIM_STICK + k) - 0x80;
        if (abs(way[k]) <= 0x2C) way[k] = 0;
    }
    if (way[0] || way[1]) return;
    way[0] = ((held & TP_BTN_RIGHT) != 0) - ((held & TP_BTN_LEFT) != 0);
    way[1] = ((held & TP_BTN_DOWN) != 0) - ((held & TP_BTN_UP) != 0);
}

/* Pipes and machines lie closer together here than in the game's own levels. In a gap narrower than Jim both sides touch
 * at once, and a move that meets 16 faces ends where it began (level_move_collide 0x80091774): Jim would hang there for
 * good, and not even a jump helps. Then Jim is put back to the last place to stand that is away from the gap.
 * A Jim who is only pushed against something can hang as well, until the player lets go. So the pictures count in which
 * Jim stays although nothing is pushed (in the air), or another way than at first */
static void sc_wedged(void) {
    const uint32_t state = tp_r32(TP_JIM_STATE);
    const int air = state == TP_JIM_IN_AIR || state == TP_JIM_SLIDING || state == TP_JIM_AIR_SLASH || state == TP_JIM_GLIDING;
    int at[3], way[2], still = tp_r32(TP_GAME_STATE) == TP_STATE_PLAY && (air || state == TP_JIM_ON_GROUND);
    sc_at(TP_PLAYER_POS, at);
    sc_pushed(way);
    for (int k = 0; k < 3; ++k) {
        if (at[k] < S.lo[k] - SC_LEAP || at[k] > S.hi[k] + SC_LEAP) S.places = 0;
        if (at[k] < S.lo[k]) S.lo[k] = at[k];
        if (at[k] > S.hi[k]) S.hi[k] = at[k];
        still = still && S.hi[k] - S.lo[k] < SC_STILL;
    }
    if (still) {
        if (!way[0] && !way[1]) S.hung += air;
        else if (!S.way[0] && !S.way[1]) memcpy(S.way, way, sizeof way);
        else if (way[0] * S.way[0] + way[1] * S.way[1] < 0) S.hung += air || tp_r16(TP_JIM_CONTACTS) >= SC_CROWD;
        if (S.hung < SC_WEDGED) return;
    }
    if (still) {
        memcpy(S.gap, at, sizeof at);
        while (S.places && !sc_apart(S.stood[S.places - 1u], at, SC_AWAY)) --S.places;
        const int up[3] = { at[0], at[1], at[2] + SC_STEP }, *to = S.places ? S.stood[S.places - 1u] : up;       /* none known: over it */
        tp_log(TPL_LEVELSEL, "scenery file: Jim was wedged at %d %d %d, put to %d %d %d", at[0], at[1], at[2], to[0], to[1], to[2]);
        tp_jim_place(to[0], to[1], to[2]);
    } else if (state == TP_JIM_ON_GROUND && (tp_r32(TP_JIM_FLOOR) & 4u) && sc_apart(at, S.gap, SC_AWAY) &&
               (!S.places || sc_apart(at, S.stood[S.places - 1u], SC_STEP))) {
        if (S.places == SC_PLACES) memmove(S.stood[0], S.stood[1], --S.places * sizeof S.stood[0]);
        memcpy(S.stood[S.places++], at, sizeof at);
    }
    S.hung = 0;
    S.way[0] = S.way[1] = 0;
    memcpy(S.lo, at, sizeof at);
    memcpy(S.hi, at, sizeof at);
}

/* The crates are drawn at Crash's size (tp_crashlevel.py, placements): what Jim and the sword meet gets it too */
static void sc_crates(void) {
    uint32_t n = 0;
    for (uint32_t c = tp_r32(TP_BREAKABLE_HEAD); c && n < 1024u; c = tp_r32(c + TP_ENT_NEXT), ++n) {
        const uint32_t kind = TP_BREAKABLE_KINDS + 12u * tp_r8(c + TP_ENT_KIND);
        const float x = tp_s16(c + TP_ENT_FACE), y = tp_s16(c + TP_ENT_FACE + 2u), up = tp_s16(c + TP_ENT_UP);
        tp_w16(c + TP_ENT_RADIUS, (uint16_t)(tp_r16(kind) * sqrtf(x * x + y * y) / 4096.0f + 0.5f));
        tp_w16(c + TP_ENT_HEIGHT, (uint16_t)(tp_r16(kind + 2u) * (up > 0.0f ? up : 4096.0f) / 4096.0f + 0.5f));
    }
}

void tp_scene_draw(CPUState *cpu, uint32_t address) {
    (void)address;
    if (!sc_here()) return;
    sc_wedged();
    sc_crates();
    const uint32_t which = tp_r32(TP_GP + TP_GP_RENDER_CUR) == tp_r32(TP_GP + TP_GP_RENDER_B), ticks = tp_r32(TP_GAME_TICK);
    V.base = S.space + which * SC_SPACE;
    sc_view(cpu);
    const int sky = sc_behind();
    if (tp_r32(TP_WORLD_HIDDEN) || sc_drawn_already()) return;
    if (S.sheets && tp_r32(S.space + 2u * SC_SPACE) != S.picture) tp_pictures_again();       /* a save state: video memory is another's */
    const uint32_t ra = g_psx_motion_ra, ground = S.n.clusters - S.n.skies;
    uint32_t n = 0;
    S.polygons = S.words = 0;
    S.picture += S.picture ? 1u : 2u;                        /* 0: never seen */
    tp_order_start((int)(V.right - V.left) / TP_ORDER_DOT, (V.cx - V.left) / (float)TP_ORDER_DOT, (V.cy - V.up) / (float)TP_ORDER_DOT, V.h / (float)TP_ORDER_DOT);
    sc_things();
    for (uint32_t i = 0; i < ground; ++i) {
        const sc_cluster *c = &S.cluster[i];
        const float mid[3] = { c->x - V.from[0], c->y - V.from[1], c->z - V.from[2] };
        float ball[3];
        sc_turn(mid, ball);
        if (sc_in_view(ball, c->radius)) { S.order[n].near_to = ball[2] - c->radius; S.order[n++].i = i; }
    }
    qsort(S.order, n, sizeof *S.order, sc_nearer);
    for (uint32_t k = 0; k < n; ++k) if (!sc_hidden(S.order[k].i)) sc_draw_cluster(S.order[k].i, ticks);
    if (S.sheets) sc_draw_own();
    V.far = 1e9f;                                            /* the sky is beyond any draw distance */
    V.sky = 1;
    for (uint32_t i = ground; sky && i < S.n.clusters; ++i) sc_draw_cluster(i, ticks);
    g_psx_motion_ra = ra;
    sc_hand_over(which);
    if (S.sheets) (void)psx_mod_write_gpu_draw_memory(S.space + 2u * SC_SPACE, &S.picture, sizeof S.picture);
}

/* ---- solid ---- */
/* Every change of the tables moves the check: two that agree hold the same */
static void sc_changed(uint32_t what) {
    S.check = (S.check << 5 | S.check >> 27) ^ (what * 0x9E3779B1u);
    if (!S.check) S.check = 1u;
}

/* What the tables hold, from the tables themselves: after a level's start or a save state */
static void sc_reread(uint32_t vertices, uint32_t check) {
    const uint32_t faces = tp_r32(TP_WORLD_FACES), normals = tp_r32(TP_WORLD_NORMALS);
    memset(S.slot_of, 0xFF, S.faces * sizeof *S.slot_of);
    tp_pictures_again();
    memset(S.used, 0, sizeof S.used);
    for (uint32_t s = 0; s < S.slots; ++s) {
        const uint16_t f = tp_r16(normals + 8u * s + 6u);
        S.face_in[s] = f < S.faces ? f : SC_NONE;
        if (f < S.faces) S.slot_of[f] = (uint16_t)s;
        for (uint32_t k = 0; k < 3u; ++k) S.link[s][k] = tp_r16(faces + 16u * s + 8u + 2u * k);
    }
    S.tables = vertices;
    S.check = check;
}

static void sc_link(uint32_t faces, uint32_t slot, uint32_t edge, uint16_t to) {
    if (S.link[slot][edge] == to) return;
    S.link[slot][edge] = to;
    tp_w16(faces + 16u * slot + 8u + 2u * edge, to);
    sc_changed(slot << 18 | edge << 16 | to);
}

static void sc_corners(uint32_t f, uint32_t s, uint32_t vertices) {
    for (uint32_t k = 0; k < 3u; ++k) for (uint32_t j = 0; j < 3u; ++j)
        tp_w16(vertices + 8u * (3u * s + k) + 2u * j, (uint16_t)S.point[S.face[f].v[k]].at[j]);
}

/* A face's number in the tables. A new one takes the number that was needed longest ago */
static uint32_t sc_place_face(uint32_t f, uint32_t faces, uint32_t vertices, uint32_t normals) {
    uint32_t s = S.slot_of[f];
    if (s != SC_NONE) return s;
    s = 0;
    for (uint32_t k = 0; k < S.slots; ++k) {
        if (S.face_in[k] == SC_NONE) { s = k; break; }
        if (S.used[k] < S.used[s]) s = k;
    }
    const uint16_t was = S.face_in[s];
    if (was != SC_NONE) {                                    /* whatever was joined to it loses it */
        for (uint32_t b = 0; b < S.slots; ++b) for (uint32_t k = 0; k < 3u; ++k) if (S.link[b][k] == s) sc_link(faces, b, k, SC_NONE);
        S.slot_of[was] = SC_NONE;
    }
    const sc_face *face = &S.face[f];
    sc_corners(f, s, vertices);
    for (uint32_t k = 0; k < 3u; ++k) sc_link(faces, s, k, SC_NONE);
    for (uint32_t j = 0; j < 3u; ++j) tp_w16(normals + 8u * s + 2u * j, (uint16_t)S.normal[face->normal].at[j]);
    tp_w16(normals + 8u * s + 6u, (uint16_t)f);
    tp_w8(TP_FACES_SEEN + (s >> 3), (uint8_t)(tp_r8(TP_FACES_SEEN + (s >> 3)) & ~(1u << (s & 7u))));       /* this one was not tested yet */
    S.face_in[s] = (uint16_t)f;
    S.slot_of[f] = (uint16_t)s;
    sc_changed(s << 16 | f);
    ++S.moved;
    return s;
}

/* Does the way of the question's middle come within reach of the box? */
static int sc_near_box(const sc_box *b, const int *from, const int *to, int reach) {
    float t0 = 0.0f, t1 = 1.0f;
    for (int k = 0; k < 3; ++k) {
        const float lo = (float)(b->lo[k] - reach - from[k]), hi = (float)(b->hi[k] + reach - from[k]), way = (float)(to[k] - from[k]);
        if (way == 0.0f) { if (lo > 0.0f || hi < 0.0f) return 0; continue; }
        const float a = lo / way, c = hi / way, in = a < c ? a : c, out = a < c ? c : a;
        if (in > t0) t0 = in;
        if (out < t1) t1 = out;
        if (t0 > t1) return 0;
    }
    return 1;
}

static float sc_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/* From the point of a face that is nearest to p, to p. 1: that point is not on the face's edge */
static int sc_off(const float v[3][3], const float *n, const float *p, float *off) {
    float least = 1e30f, high = 0.0f;
    int inside = 1;
    for (int k = 0; k < 3; ++k) {
        const float *a = v[k], *b = v[(k + 1) % 3], *c = v[(k + 2) % 3];
        const float e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, third[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        const float here[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
        const float out[3] = { e[1] * n[2] - e[2] * n[1], e[2] * n[0] - e[0] * n[2], e[0] * n[1] - e[1] * n[0] };
        const float past = sc_dot(out, third) > 0.0f ? -sc_dot(out, here) : sc_dot(out, here), long2 = sc_dot(e, e);
        const float t = long2 > 0.0f ? fmaxf(0.0f, fminf(1.0f, sc_dot(here, e) / long2)) : 0.0f;
        const float q[3] = { here[0] - t * e[0], here[1] - t * e[1], here[2] - t * e[2] };
        if (past > 0.0f) inside = 0;
        if (sc_dot(q, q) < least) { least = sc_dot(q, q); memcpy(off, q, sizeof q); }
        high = sc_dot(n, here);
    }
    if (inside) for (int k = 0; k < 3; ++k) off[k] = n[k] * high;
    return inside;
}

/* Does a ball on its way touch a face whose edge it is past? Not when it rolls over that edge */
static int sc_touches(const float v[3][3], const float *n, const float *at, const float *way, float radius) {
    const int steps = 1 + (int)(sqrtf(sc_dot(way, way)) / SC_STRIDE);
    for (int i = 0; i <= steps; ++i) {
        const float t = (float)i / (float)steps, p[3] = { at[0] + t * way[0], at[1] + t * way[1], at[2] + t * way[2] };
        float off[3];
        const int inside = sc_off(v, n, p, off);
        const float far = sqrtf(sc_dot(off, off));
        if (far < radius - SC_TOUCH) return inside || off[2] < SC_OVER * far;
    }
    return 0;
}

/* Can the game's own test find anything at this face? Each one it is given costs it time, up to 16 rounds of them a move,
 * and a pipe has a hundred within Jim's reach. The camera's sphere: its plane has to be within the radius
 * (sphere_touches_poly 0x80037918). A move: seen from the front and moved against, the plane within reach
 * (trigger_wall_test 0x8008FAE0), and where the ball meets it no further from the face than the radius (collision_sweep_faces).
 * level: Jim stands, and goes there along the ground. Then a steep face that lies lower than the ball's middle does not
 * reach past its edge: else the side of every pipe that ends level with the ground stops Jim, and here the ground is full
 * of them. One that begins higher does, as in the game: it is at Jim's chest, and the ball is not as high as Jim */
static int sc_meets(const sc_face *f, const int *from, const int *to, int radius, int move, const int *level) {
    const int16_t *q = S.normal[f->normal].at, *first = S.point[f->v[0]].at;
    const float n[3] = { q[0] / 4096.0f, q[1] / 4096.0f, q[2] / 4096.0f }, reach = (float)(radius + SC_SLACK);
    float v[3][3], at[3], way[3], foot[3], off[3];           /* the corners and the ball, from the first corner */
    for (int k = 0; k < 3; ++k) {
        for (int j = 0; j < 3; ++j) v[j][k] = (float)(S.point[f->v[j]].at[k] - first[k]);
        at[k] = (float)(from[k] - first[k]);
        way[k] = (float)(to[k] - from[k]);
    }
    const float high = sc_dot(n, at), down = sc_dot(n, way);
    if (!move) return fabsf(high) <= reach;
    if (down >= 0.0f || high < -(float)SC_SLACK || high + down > reach) return 0;
    const float t = high > (float)radius ? fminf(((float)radius - high) / down, 1.0f) : 0.0f;
    for (int k = 0; k < 3; ++k) foot[k] = at[k] + t * way[k] - n[k] * (high + t * down);     /* where it meets the plane */
    if (sc_off((const float (*)[3])v, n, foot, off)) return 1;
    if (sc_dot(off, off) > reach * reach) return 0;
    if (!level || n[2] >= SC_FLAT || fmaxf(v[0][2], fmaxf(v[1][2], v[2][2])) > at[2]) return 1;
    for (int k = 0; k < 3; ++k) way[k] = (float)(level[k] - from[k]);
    return sc_touches((const float (*)[3])v, n, at, way, (float)radius);
}

/* Is there ground to stand on right under a ball? */
static int sc_stands(const int *at, int radius) {
    if (!memcmp(at, S.ground_at, sizeof S.ground_at)) return S.ground;
    memcpy(S.ground_at, at, sizeof S.ground_at);
    S.ground = 0;
    if (at[0] < 0 || at[1] < 0) return 0;
    const int under[3] = { at[0], at[1], at[2] - 2 * SC_SLACK };
    const uint32_t q = ((uint32_t)at[1] >> SC_SQUARE) * SC_SQUARES + ((uint32_t)at[0] >> SC_SQUARE);
    for (uint32_t k = S.square[q]; k < S.square[q + 1u] && !S.ground; ++k) {
        const uint32_t f = S.in_square[k];
        S.ground = S.normal[S.face[f].normal].at[2] >= (int)(SC_FLAT * 4096.0f) && sc_near_box(&S.box[f], at, under, radius + SC_SLACK) &&
                   sc_meets(&S.face[f], at, under, radius, 1, NULL);
    }
    for (uint32_t b = 0; b < SC_BOXES && !S.ground; ++b)
        S.ground = S.solid[b] && sc_near_box(&S.box[S.n.faces + b * SC_SIDES], at, under, radius + SC_SLACK);
    return S.ground;
}

/* The faces a question needs */
typedef struct { const int *from, *to; int radius, reach, move, ray, lo[3], hi[3]; const int *level; uint32_t n, list[SC_LIST]; } sc_question;

static int sc_beyond(const sc_box *b, const sc_question *q) {
    return b->lo[0] > q->hi[0] || b->hi[0] < q->lo[0] || b->lo[1] > q->hi[1] || b->hi[1] < q->lo[1] || b->lo[2] > q->hi[2] || b->hi[2] < q->lo[2];
}

static void sc_need(sc_question *q, uint32_t f) {
    if (sc_beyond(&S.box[f], q) || !sc_near_box(&S.box[f], q->from, q->to, q->reach) ||
        !(q->ray || sc_meets(&S.face[f], q->from, q->to, q->radius, q->move, q->level))) return;
    if (q->n >= SC_LIST || q->n >= S.slots) { S.full = 1; return; }
    q->list[q->n++] = f;
    if (S.slot_of[f] != SC_NONE) S.used[S.slot_of[f]] = S.question;          /* these stay */
}

/* The faces near a ball's way from one place to another go into the tables and their list; cell: only those of this
 * cell of the grid, as its own list would have them (the game asks for the cells beside it too) */
static void sc_ask(uint32_t question, const int *from, const int *to, int radius, const int *cell) {
    static sc_question q;
    static const int bits[3] = { 10, 10, 11 };               /* a cell is 1024 x 1024 x 2048 units */
    const uint32_t faces = tp_r32(TP_WORLD_FACES), vertices = tp_r32(TP_WORLD_VERTICES), normals = tp_r32(TP_WORLD_NORMALS);
    const uint32_t list = tp_r32(TP_WORLD_CELL_LISTS), check = tp_r16(vertices + 6u) | (uint32_t)tp_r16(vertices + 14u) << 16;
    const int level[3] = { to[0], to[1], to[2] > from[2] ? to[2] : from[2] };
    q.from = from; q.to = to; q.n = 0;
    q.move = question == TP_HOOK_SWEEP_CELL; q.ray = question == TP_HOOK_RAY_CELL;
    q.radius = radius < 0 ? 0 : radius;
    /* where a ball meets a plane is up to one radius from its middle, and the face up to one more from there, across */
    q.reach = q.radius + (q.ray ? SC_MARGIN : SC_SLACK + (q.move ? q.radius / 2 : 0));
    if (vertices != S.tables || check != S.check) sc_reread(vertices, check);
    q.level = q.move && (tp_r32(TP_MOVE_FLAGS) & TP_MOVE_JIM) && sc_stands(from, q.radius) ? level : NULL;
    if (!++S.question) { memset(S.asked, 0, S.n.faces * sizeof *S.asked); memset(S.used, 0, sizeof S.used); S.question = 1u; }
    for (int k = 0; k < 3; ++k) {
        q.lo[k] = (from[k] < to[k] ? from[k] : to[k]) - q.reach;
        q.hi[k] = (from[k] > to[k] ? from[k] : to[k]) + q.reach;
        if (!cell) continue;
        const int c0 = cell[k] * (1 << bits[k]) - SC_MARGIN, c1 = (cell[k] + 1) * (1 << bits[k]) + SC_MARGIN;
        if (q.lo[k] < c0) q.lo[k] = c0;
        if (q.hi[k] > c1) q.hi[k] = c1;
    }
    const int x0 = q.lo[0] < 0 ? 0 : q.lo[0] >> SC_SQUARE, x1 = q.hi[0] > 32767 ? (int)SC_SQUARES - 1 : q.hi[0] >> SC_SQUARE;
    const int y0 = q.lo[1] < 0 ? 0 : q.lo[1] >> SC_SQUARE, y1 = q.hi[1] > 32767 ? (int)SC_SQUARES - 1 : q.hi[1] >> SC_SQUARE;
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const uint32_t at = (uint32_t)y * SC_SQUARES + (uint32_t)x;
        for (uint32_t k = S.square[at]; k < S.square[at + 1u]; ++k) {
            const uint32_t f = S.in_square[k];
            if (S.asked[f] == S.question) continue;
            S.asked[f] = S.question;
            sc_need(&q, f);
        }
    }
    for (uint32_t b = 0; b < SC_BOXES; ++b) {
        if (!S.solid[b] || sc_beyond(&S.around[b], &q)) continue;
        for (uint32_t k = 0; k < (S.solid[b] == 1u ? 2u : SC_SIDES); ++k) sc_need(&q, S.n.faces + b * SC_SIDES + k);
    }
    for (uint32_t k = 0; k < q.n; ++k) {
        const uint32_t s = sc_place_face(q.list[k], faces, vertices, normals);
        S.used[s] = S.question;
        tp_w16(list + 2u * k, (uint16_t)s);
    }
    tp_w16(list + 2u * q.n, SC_NONE);
    for (uint32_t k = 0; k < q.n; ++k) for (uint32_t j = 0; j < 3u; ++j) {
        const uint16_t b = S.face[q.list[k]].beside[j];
        sc_link(faces, S.slot_of[q.list[k]], j, b == SC_NONE ? SC_NONE : S.slot_of[b]);
    }
    tp_w16(vertices + 6u, (uint16_t)S.check);
    tp_w16(vertices + 14u, (uint16_t)(S.check >> 16));
    if (q.n > S.most_near) S.most_near = q.n;
}

int tp_scene_ready(void) { return sc_here() && S.sheets; }

/* The highest floor of the scenery at a place or under it; its kind: 0, or 3 Crash's slime */
int tp_scene_floor(const float at[3], float *high, int *kind) {
    int found = 0;
    if (!S.data || at[0] < 0.0f || at[1] < 0.0f || at[0] > 32767.0f || at[1] > 32767.0f) return 0;
    const uint32_t q = ((uint32_t)at[1] >> SC_SQUARE) * SC_SQUARES + ((uint32_t)at[0] >> SC_SQUARE);
    for (uint32_t k = S.square[q]; k < S.square[q + 1u]; ++k) {
        const uint32_t f = S.in_square[k];
        const int16_t *n = S.normal[S.face[f].normal].at;
        if (n[2] < 2048 || (float)S.box[f].lo[2] > at[2] || (found && (float)S.box[f].hi[2] <= *high)) continue;
        const int16_t *v[3] = { S.point[S.face[f].v[0]].at, S.point[S.face[f].v[1]].at, S.point[S.face[f].v[2]].at };
        int in = 1;
        for (int j = 0; j < 3 && in; ++j) {
            const int16_t *a = v[j], *b = v[(j + 1) % 3];
            in = ((float)b[0] - a[0]) * (at[1] - a[1]) - ((float)b[1] - a[1]) * (at[0] - a[0]) >= -0.5f;
        }
        const float z = (float)v[0][2] - ((float)n[0] * (at[0] - v[0][0]) + (float)n[1] * (at[1] - v[0][1])) / (float)n[2];
        if (!in || z > at[2] || (found && z <= *high)) continue;
        *high = z; *kind = S.face[f].surface == SC_NONE ? 0 : S.face[f].surface;
        found = 1;
    }
    return found;
}

/* A thing's box, in whole units: where it is now. how: 0 it is gone, 1 only its top is solid, 2 all of it. The game may go on
 * asking about a face it knows by its number, so what the tables hold of the box moves with it */
void tp_scene_box(uint32_t b, const int *lo, const int *hi, int how) {
    if (b >= SC_BOXES || !S.data || S.n.version != SC_WHOLE) return;
    sc_box *a = &S.around[b];
    const int low[3] = { how ? lo[0] : 0, how ? lo[1] : 0, how ? lo[2] : -32000 }, high[3] = { how ? hi[0] : 0, how ? hi[1] : 0, how ? hi[2] : -32000 };
    if (S.solid[b] == how && (!how || (a->lo[0] == lo[0] && a->lo[1] == lo[1] && a->lo[2] == lo[2] &&
                                       a->hi[0] == hi[0] && a->hi[1] == hi[1] && a->hi[2] == hi[2]))) return;
    S.solid[b] = (uint8_t)how;
    for (int k = 0; k < 3; ++k) { a->lo[k] = (int16_t)low[k]; a->hi[k] = (int16_t)high[k]; }
    for (uint32_t c = 0; c < 8u; ++c) for (int k = 0; k < 3; ++k) S.point[S.n.points + 8u * b + c].at[k] = c >> k & 1u ? a->hi[k] : a->lo[k];
    const uint32_t vertices = tp_r32(TP_WORLD_VERTICES);
    const int ours = vertices == S.tables && S.check == (tp_r16(vertices + 6u) | (uint32_t)tp_r16(vertices + 14u) << 16);
    for (uint32_t k = 0; k < SC_SIDES; ++k) {
        const uint32_t f = S.n.faces + b * SC_SIDES + k;
        const sc_place *p[3] = { &S.point[S.face[f].v[0]], &S.point[S.face[f].v[1]], &S.point[S.face[f].v[2]] };
        for (int j = 0; j < 3; ++j) {
            S.box[f].lo[j] = p[0]->at[j] < p[1]->at[j] ? p[0]->at[j] < p[2]->at[j] ? p[0]->at[j] : p[2]->at[j] : p[1]->at[j] < p[2]->at[j] ? p[1]->at[j] : p[2]->at[j];
            S.box[f].hi[j] = p[0]->at[j] > p[1]->at[j] ? p[0]->at[j] > p[2]->at[j] ? p[0]->at[j] : p[2]->at[j] : p[1]->at[j] > p[2]->at[j] ? p[1]->at[j] : p[2]->at[j];
        }
        if (!ours || S.slot_of[f] == SC_NONE) continue;
        sc_corners(f, S.slot_of[f], vertices);
        sc_changed((uint32_t)S.slot_of[f] << 16 | f);
    }
    S.ground_at[0] = -1;                                     /* sc_stands asks again */
    if (!ours) return;
    tp_w16(vertices + 6u, (uint16_t)S.check);
    tp_w16(vertices + 14u, (uint16_t)(S.check >> 16));
}

void tp_scene_solid(CPUState *cpu, uint32_t address) {
    const uint32_t *r = cpu->gpr, more = r[29] + 0x10u;      /* a0-a3 are r[4] to r[7]; the fifth on */
    int from[3], to[3], cell[3];
    if (!sc_here()) return;
    switch (address) {
    case TP_HOOK_SWEEP_CELL:
        sc_at(r[4], from); sc_at(r[5], to); sc_at(r[6], cell);
        sc_ask(address, from, to, (int)tp_r32(TP_SWEEP_RADIUS), cell);
        break;
    case TP_HOOK_RAY_CELL:
        sc_at(r[4], from); sc_at(r[4], to); sc_at(r[6], cell);
        to[2] += (int)r[5];
        sc_ask(address, from, to, tp_s16(more + 4u), cell);
        break;
    case TP_HOOK_PROBE_CELL:
        sc_at(r[7], from); sc_at(r[4], cell);
        sc_ask(address, from, from, (int)tp_r32(more), cell);
        break;
    case TP_HOOK_TOUCH_CELL:
        sc_at(r[4], from);
        sc_ask(address, from, from, (int)r[6], NULL);
        break;
    default: break;
    }
}
