/* tp_sixty.c - 60 pictures a second (Mods page: "60 FPS (Smooth Motion)", off by default).
 *
 * The game makes a picture every other vblank and shows each one twice. This shows another one the second
 * time: halfway between the picture on screen and the next, which the game has already sent to be drawn
 * behind it. So nothing is held back: every picture of the game's own appears when it always does.
 *
 * The framework's motion record (psx_motion.h) gives, for both pictures, the draw commands and where each
 * polygon corner came from: its point in front of the camera and the matrix it went through. The extra
 * picture is the next picture's draw commands with each corner moved back halfway:
 *   - scenery stands still in the world: only the camera is put halfway between its two places;
 *   - an object (a run of vertices with a matrix of its own) is found again in the older picture, by its
 *     routine, its vertex count and its place in the world, and each of its vertices put halfway;
 *   - what is not found again is treated as standing still;
 *   - what the GTE did not place (text, the HUD, menus, panels, bars, fades) is looked for in the older picture by
 *     what it shows: what slid, grew or got brighter is put halfway; what jumps (the cursor), changes (a digit) or
 *     is switched on or off is exactly the newer picture's;
 *   - what the camera has just turned away from is taken from the older picture.
 * The game's memory is never written, its picture memory is put back after each present, and a jump of the
 * camera (a cut, a respawn), a film or anything not recorded whole means no extra picture. */
#include "tp_sixty.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_widescreen.h"
#include "mod_plugins.h"
#include "psx_motion.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SX_CAMERA      0x1F8003E0u     /* scratchpad: the frame's camera, a Sony MATRIX (s16 m[3][3] 4.12, s32 t[3]) */
#define SX_CAMERA_XY   0x800B5B4Cu     /* the camera's place as the scenery renderer takes it: y << 16 | x, then z */
#define SX_CAMERA_Z    0x800B5B50u
#define SX_JUMP        2500.0f         /* a camera move of more in one picture is a cut */
#define SX_TURN_COS    0.77f           /* ...and a turn of more than about 40 degrees */
#define SX_FOLLOW      700.0f          /* an object found again at most this far away (beyond the camera's own move) */
#define SX_MAX_VERTEX  65536u
#define SX_MAX_BATCH   8192u
#define SX_MAX_FLAT    4096u
#define SX_MAX_EXTRA   2048u
#define SX_MAX_COMMAND 40000u          /* as many as the record holds */
#define SX_HASH        131072u
#define SX_SPLIT_RA    0xFFFF07FFu     /* the routines that split near scenery polygons keep a mask in the return address */
#define SX_ALIKE       300.0f          /* two pictures' vertices of one model are nearer than this, on average half of it */
#define SX_LOG_EVERY   600u            /* presents between two lines in the log */

enum { SX_DRAWN, SX_FIRST, SX_NO_PICTURES, SX_NOT_WHOLE, SX_NOT_LEVEL, SX_CUT, SX_BUSY, SX_NO_AREA, SX_WALL, SX_SLOW, SX_CHANGED, SX_WHY };
static const char *const sx_why[SX_WHY] = { "drawn", "first showing", "no two pictures", "a picture not recorded whole",
    "not in a level", "camera jump", "GPU busy", "no draw area", "through a wall", "resting, too slow", "pictures changed in VRAM" };
enum { SX_STATIC, SX_FOUND, SX_LOST };                 /* a batch: scenery; found in the older picture; not found */

typedef struct { float r[9], inv[9], c[3]; } sx_cam;   /* in front of the camera = r * (world - c) */
typedef struct { float p[3], scale; int32_t x, y, e[2]; uint8_t done; } sx_spot;     /* in front of the camera (at a scale), on screen, there exactly (16.16); done: 1, + 2: marked (the seams) */

static int sx_on, sx_quiet;
static uint32_t sx_since_drawn = 1000u;                 /* presents since the last extra picture */
static int sx_fine;                                    /* the wobble fix is on: corners at their exact places, not on whole pixels */
static int sx_again;                                   /* TP_SIXTY_FINE: research, exact places for polygons that did not move too */
static int sx_every;                                   /* a picture at every refresh of the screen (tp_sixty_every) */
static float sx_at = 0.5f;                             /* how far from the older picture to the newer */
static int sx_test = -1;                               /* TP_SIXTY_TEST: 0 or 1, compare with that picture */
static const PsxMotionPicture *sx_p0, *sx_p1;          /* the older (on screen), the newer */
static sx_cam sx_c0, sx_c1, sx_cm;
static uint8_t *sx_kind;                               /* p1's batches: SX_STATIC.. */
static uint8_t *sx_used;                               /* p0's batches */
static float *sx_scale0, *sx_scale1;                   /* their scales (sx_scales) */
static float *sx_unit0, *sx_unit1;                     /* and for the others, how many of the GTE's units make one of the world's: 1, in the races 2 */
static uint8_t *sx_near0, *sx_near1;                   /* the vertices made 32 times as large (sx_find_near) */
static uint32_t *sx_pair, *sx_back;                    /* 1 + the same vertex in the other picture (p1's, p0's), 0: none */
static uint32_t *sx_mate1, *sx_mate0;                  /* p1's and p0's batches: 1 + a vertex given the same in both pictures, 0: none */
static uint8_t *sx_lone;                               /* p1's vertices: what hangs on them (sx_match_dots) */
static uint32_t *sx_spun;                              /* p1's batches: 1 + a vertex both have, of a model that jumped round. 0: it did not */
static sx_spot *sx_mid;                                /* p1's vertices, worked out once */
static struct { uint32_t before, next, command, behind, mode, sxy[4], was[4]; } *sx_extra;  /* p0's polygons the camera turned away from; was: in the newer picture */
static uint32_t sx_extras;
static PsxMotionExact *sx_extra_exact;                 /* the same number: its corners' exact places */
static uint32_t sx_mode;                               /* the drawing mode at the end of p0's list (sx_mode_after) */
static uint32_t *sx_first;                             /* by p1's command: 1 + the first of them drawn before it (next: the one after) */
static uint32_t sx_hash[SX_HASH];                      /* p1's polygons by their vertices: 1 + the command */
static uint32_t *sx_twin;                              /* 1 + p0's polygon that is the same one, by p1's command. 0: none */
static uint32_t *sx_flat;                              /* 1 + p0's command that is the same flat thing, by p1's command. 0: not known */
static uint32_t *sx_slide;                             /* ...how far it slid (x, y as a packet's word), known by itself or by its line */
static int sx_grid_log;                                /* TP_SIXTY_WALL=1: how much of the screen is nearer or emptier than in both */
static int sx_show;                                    /* TP_SIXTY_SHOW: each polygon in the colour of what it counts as */
static unsigned long sx_turned, sx_cuts, sx_behind, sx_closed, sx_filled, sx_slid;
static unsigned long sx_n[SX_WHY], sx_exact, sx_derived, sx_plain, sx_kinds[3], sx_added, sx_shown;
static double sx_ms, sx_ms_max;
static FILE *sx_dump;
static unsigned long sx_same_n, sx_same_px, sx_same_all;

/* ---- the camera ---- */
static int sx_inverse(const float *m, float *o) {
    const float a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6];
    const float d = m[0] * a + m[1] * b + m[2] * c;
    if (fabsf(d) < 1e-4f) return 0;
    const float k = 1.0f / d;
    o[0] = a * k; o[1] = (m[2] * m[7] - m[1] * m[8]) * k; o[2] = (m[1] * m[5] - m[2] * m[4]) * k;
    o[3] = b * k; o[4] = (m[0] * m[8] - m[2] * m[6]) * k; o[5] = (m[2] * m[3] - m[0] * m[5]) * k;
    o[6] = c * k; o[7] = (m[1] * m[6] - m[0] * m[7]) * k; o[8] = (m[0] * m[4] - m[1] * m[3]) * k;
    return 1;
}

static void sx_turn(const float *m, const float *v, float *o) {
    for (int k = 0; k < 3; ++k) o[k] = m[3 * k] * v[0] + m[3 * k + 1] * v[1] + m[3 * k + 2] * v[2];
}

/* The camera of the picture whose vertices have just all been projected */
static void sx_flip(PsxMotionPicture *p) {
    for (int k = 0; k < 9; ++k) p->user[k] = (float)(int16_t)psx_mod_read_half(SX_CAMERA + 2u * (uint32_t)k) / 4096.0f;
    p->user[9] = (float)(int16_t)psx_mod_read_half(SX_CAMERA_XY);
    p->user[10] = (float)(int16_t)psx_mod_read_half(SX_CAMERA_XY + 2u);
    p->user[11] = (float)(int16_t)psx_mod_read_half(SX_CAMERA_Z);
    for (int k = 0; k < 3; ++k) p->user[12 + k] = (float)(int32_t)psx_mod_read_word(SX_CAMERA + 20u + 4u * (uint32_t)k);
    const uint32_t slot = tp_r32(TP_LEVEL_CUR);
    p->user[15] = (float)slot;
    p->user_ok = slot <= TP_SLOT_CREDITS;
}

static int sx_camera(const PsxMotionPicture *p, sx_cam *c) {
    memcpy(c->r, p->user, sizeof c->r);
    memcpy(c->c, p->user + 9, sizeof c->c);
    return sx_inverse(c->r, c->inv);
}

/* Between two cameras: the place in a straight line, the turn by its rows (each row's length kept: the
 * game scales them for its screen widths). The same camera twice gives exactly that camera. */
static int sx_between(const sx_cam *a, const sx_cam *b, float t, sx_cam *o) {
    float la[3], lb[3], u[3][3];
    float cosine = 0.0f;
    for (int k = 0; k < 3; ++k) o->c[k] = b->c[k] + (a->c[k] - b->c[k]) * (1.0f - t);
    if (t >= 1.0f || memcmp(a->r, b->r, sizeof a->r) == 0) memcpy(o->r, b->r, sizeof o->r);
    else if (t <= 0.0f) memcpy(o->r, a->r, sizeof o->r);
    for (int k = 0; k < 3; ++k) {
        const float *x = a->r + 3 * k, *y = b->r + 3 * k;
        la[k] = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        lb[k] = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
        if (la[k] < 0.01f || lb[k] < 0.01f) return 0;
        cosine += (x[0] * y[0] + x[1] * y[1] + x[2] * y[2]) / (la[k] * lb[k]);
        for (int j = 0; j < 3; ++j) u[k][j] = x[j] / la[k] * (1.0f - t) + y[j] / lb[k] * t;
    }
    if ((cosine - 1.0f) * 0.5f < SX_TURN_COS) return 0;
    const float dx = a->c[0] - b->c[0], dy = a->c[1] - b->c[1], dz = a->c[2] - b->c[2];
    if (dx * dx + dy * dy + dz * dz > SX_JUMP * SX_JUMP) return 0;
    if (t > 0.0f && t < 1.0f && memcmp(a->r, b->r, sizeof a->r) != 0) {
        for (int k = 2; k >= 0; --k) {                  /* the view direction first, the others square to it */
            for (int j = 2; j > k; --j) {
                const float d = u[k][0] * u[j][0] + u[k][1] * u[j][1] + u[k][2] * u[j][2];
                for (int i = 0; i < 3; ++i) u[k][i] -= d * u[j][i];
            }
            const float l = sqrtf(u[k][0] * u[k][0] + u[k][1] * u[k][1] + u[k][2] * u[k][2]);
            if (l < 0.01f) return 0;
            const float s = (la[k] * (1.0f - t) + lb[k] * t) / l;
            for (int i = 0; i < 3; ++i) { u[k][i] /= l; o->r[3 * k + i] = u[k][i] * s * 1.0f; }
        }
    }
    return sx_inverse(o->r, o->inv);
}

/* ---- where a point lands on screen, the way the GTE works it out (whole numbers in front of the camera) ---- */
static void sx_project(const PsxMotionBatch *b, const float *p, int32_t *x, int32_t *y) {
    const float z = floorf(p[2]), h = (float)b->h;
    const float q = z * 2.0f <= h ? 131071.0f / 65536.0f : h / z;
    float px = floorf(p[0]), py = floorf(p[1]);
    px = px < -32768.0f ? -32768.0f : px > 32767.0f ? 32767.0f : px;
    py = py < -32768.0f ? -32768.0f : py > 32767.0f ? 32767.0f : py;
    const float fx = floorf((float)b->ofx / 65536.0f + px * q), fy = floorf((float)b->ofy / 65536.0f + py * q);
    *x = (int32_t)(fx < -1024.0f ? -1024.0f : fx > 1023.0f ? 1023.0f : fx);      /* the GTE's limits: the game counts on them */
    *y = (int32_t)(fy < -1024.0f ? -1024.0f : fy > 1023.0f ? 1023.0f : fy);      /* for what is beside or behind the camera */
}

/* The same without its rounding and its limits, as the wobble fix places a corner (PGXP). For one in front of the camera */
static void sx_project_fine(const PsxMotionBatch *b, const float *p, double *x, double *y) {
    const double q = p[2] * 2.0f > (float)b->h ? (double)b->h / (double)p[2] : 2.0;
    *x = (double)b->ofx / 65536.0 + (double)p[0] * q;
    *y = (double)b->ofy / 65536.0 + (double)p[1] * q;
}

/* The exact place on screen, 16.16, of a corner that was at exact when its vertex goes from p to to. As far out as the fix itself keeps one */
#define SX_FAR_OUT (4096 * 65536 - 1)
static int32_t sx_fixed(double v) { return v > -4095.0 ? v < 4095.0 ? (int32_t)floor(v * 65536.0 + 0.5) : SX_FAR_OUT : -SX_FAR_OUT; }
static void sx_fine_place(const PsxMotionBatch *b, const float *p, const int32_t *exact, const float *to, int32_t *at) {
    double was[2], is[2];
    if (memcmp(p, to, 3u * sizeof *p) == 0) { at[0] = exact[0]; at[1] = exact[1]; return; }      /* it stays */
    sx_project_fine(b, to, &is[0], &is[1]);
    sx_project_fine(b, p, &was[0], &was[1]);
    const int known = p[2] * 2.0f > (float)b->h && abs(exact[0]) < SX_FAR_OUT - 65536 && abs(exact[1]) < SX_FAR_OUT - 65536;
    for (int k = 0; k < 2; ++k) at[k] = sx_fixed(known ? exact[k] / 65536.0 + (is[k] - was[k]) : is[k]);
}

/* ---- the objects: each of the newer picture's batches, found again in the older ---- */
/* A vertex from its camera, in the world's directions; returns the scale it was drawn at. The scenery's routines take
 * no place for the matrix and give the GTE "vertex minus camera" itself, whole: at the camera's scale or twice that
 * (the races), and 32 times as large when it is near and its polygon is being split. */
static float sx_from(const PsxMotionPicture *p, uint32_t i, const sx_cam *c, float *q) {
    const PsxMotionVertex *v = &p->vertex[i];
    const float scale = (p == sx_p1 ? sx_scale1 : sx_scale0)[v->batch];
    if (scale == 0.0f) {
        const float unit = (p == sx_p1 ? sx_unit1 : sx_unit0)[v->batch];
        sx_turn(c->inv, v->p, q);
        for (int k = 0; k < 3; ++k) q[k] /= unit;
        return unit;
    }
    for (int k = 0; k < 3; ++k) q[k] = (float)v->v[k];
    if (!(p == sx_p1 ? sx_near1 : sx_near0)[i]) return scale;
    for (int k = 0; k < 3; ++k) q[k] /= 32.0f;
    return scale * 32.0f;
}

/* Which vertices of a run the game made 32 times as large: whole multiples of 32 in its range, and one 32nd of it
 * lies nearer to the others of the run than it does itself (a far corner can be a multiple of 32 by chance) */
static int sx_by_32(const int16_t *v) {
    if ((v[0] | v[1] | v[2]) & 31) return 0;
    for (int k = 0; k < 3; ++k) if (v[k] < -8192 || v[k] >= 8192) return 0;
    return 1;
}

static void sx_find_near(const PsxMotionPicture *p, const PsxMotionBatch *b, uint8_t *near32) {
    const uint32_t end = b->first + b->count;
    for (uint32_t i = b->first; i < end; ++i) {
        const int16_t *v = p->vertex[i].v;
        if (!(near32[i] = (uint8_t)sx_by_32(v))) continue;
        float as_given = 1e30f, as_near = 1e30f;
        int seen = 0;
        for (uint32_t far = 1; far <= 16u && seen < 4; ++far) for (int side = 0; side < 2; ++side) {
            if (side ? i + far >= end : i < b->first + far) continue;
            const int16_t *n = p->vertex[side ? i + far : i - far].v;
            if (sx_by_32(n)) continue;
            float d = 0.0f, e = 0.0f;
            for (int k = 0; k < 3; ++k) { const float g = (float)(v[k] - n[k]), h = (float)v[k] / 32.0f - (float)n[k]; d += g * g; e += h * h; }
            if (d < as_given) as_given = d;
            if (e < as_near) as_near = e;
            ++seen;
        }
        if (seen && as_given < as_near) near32[i] = 0;
    }
}

/* Each batch's scale when it is the scenery's kind, 0 when not */
static void sx_scales(const PsxMotionPicture *p, const sx_cam *c, float *scale, uint8_t *near32) {
    float rr = 0.0f;
    for (int k = 0; k < 9; ++k) rr += c->r[k] * c->r[k];
    for (uint32_t i = 0; i < p->batches; ++i) {
        const PsxMotionBatch *b = &p->batch[i];
        float br = 0.0f, bb = 0.0f;
        scale[i] = 0.0f;
        if (b->tr[0] | b->tr[1] | b->tr[2]) continue;
        for (int k = 0; k < 9; ++k) { const float m = (float)b->rt[k] / 4096.0f; br += m * c->r[k]; bb += m * m; }
        if (!(br > 0.0f && bb * rr - br * br < bb * rr * 1e-4f)) continue;
        scale[i] = br / rr;                             /* the camera's own turn */
        if (b->ra == SX_SPLIT_RA) sx_find_near(p, b, near32); else memset(near32 + b->first, 0, b->count);
    }
}

/* The races draw everything twice as large, the scenery and the models that stand or drive in it; not the particles, which are given in the
 * world's own numbers: their matrix is the camera's and tells its scale itself */
static void sx_units(const PsxMotionPicture *p, const sx_cam *c, const float *scale, float *unit) {
    uint32_t twice = 0, once = 0;
    float rr = 0.0f;
    for (int k = 0; k < 9; ++k) rr += c->r[k] * c->r[k];
    for (uint32_t i = 0; i < p->batches; ++i) if (scale[i] != 0.0f) *(scale[i] > 1.5f && scale[i] < 2.5f ? &twice : &once) += p->batch[i].count;
    for (uint32_t i = 0; i < p->batches; ++i) {
        const PsxMotionBatch *b = &p->batch[i];
        float br = 0.0f, bb = 0.0f, from[3], off = 0.0f, size = 0.0f;
        unit[i] = twice > once ? 2.0f : 1.0f;
        if (scale[i] != 0.0f) continue;
        for (int k = 0; k < 9; ++k) { const float m = (float)b->rt[k] / 4096.0f; br += m * c->r[k]; bb += m * m; }
        if (!(br > 0.0f && bb * rr - br * br < bb * rr * 1e-4f)) continue;
        br /= rr;
        sx_turn(c->r, c->c, from);                      /* the world's origin, from the camera */
        for (int k = 0; k < 3; ++k) { const float d = (float)b->tr[k] + from[k] * br; off += d * d; size += (float)b->tr[k] * (float)b->tr[k]; }
        if (sqrtf(off) < 100.0f * br + 0.002f * sqrtf(size) && fabsf(br - (br > 1.5f ? 2.0f : 1.0f)) < 0.05f) unit[i] = br > 1.5f ? 2.0f : 1.0f;
    }
}

static void sx_world(const PsxMotionPicture *p, uint32_t i, const sx_cam *c, float *o) {
    sx_from(p, i, c, o);
    for (int k = 0; k < 3; ++k) o[k] += c->c[k];
}

static float sx_apart(const float *a, const float *b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

static void sx_join(uint32_t i1, uint32_t i0) { sx_pair[i1] = i0 + 1u; sx_back[i0] = i1 + 1u; }

/* Does every vertex of the run move a believable way, over the world or over the screen? */
static int sx_likely(const PsxMotionBatch *b, const PsxMotionBatch *a, float reach2) {
    uint32_t wild = 0;
    for (uint32_t k = 0; k < b->count; ++k) {
        float w1[3], w0[3];
        if (sx_apart(sx_p1->vertex[b->first + k].p, sx_p0->vertex[a->first + k].p) <= SX_FOLLOW * SX_FOLLOW) continue;
        sx_world(sx_p1, b->first + k, &sx_c1, w1);
        sx_world(sx_p0, a->first + k, &sx_c0, w0);
        wild += sx_apart(w1, w0) > reach2;
    }
    return wild * 50u <= b->count;
}

/* The scenery's kind of run that does not stand still: the sky (the same from the camera each time), or a piece that
 * moves a little. Another block of the scenery with as many vertices is neither. */
static int sx_rides(const PsxMotionBatch *b, const PsxMotionBatch *a) {
    const uint32_t at[3] = { 0, b->count / 2u, b->count - 1u };
    int same = 0, near_it = 0;
    for (int k = 0; k < 3; ++k) {
        const int16_t *v1 = sx_p1->vertex[b->first + at[k]].v, *v0 = sx_p0->vertex[a->first + at[k]].v;
        float w1[3], w0[3];
        same += abs(v1[0] - v0[0]) <= 1 && abs(v1[1] - v0[1]) <= 1 && abs(v1[2] - v0[2]) <= 1;
        sx_world(sx_p1, b->first + at[k], &sx_c1, w1);
        sx_world(sx_p0, a->first + at[k], &sx_c0, w0);
        near_it += sx_apart(w1, w0) < 150.0f * 150.0f;
    }
    return same == 3 || near_it == 3;
}

/* A block of the scenery in both pictures: its vertices paired by their place in the world. Polygons near the edge
 * of the view come and go, so the runs may be some vertices out of step for a while. */
static void sx_join_standing(const PsxMotionBatch *b, const PsxMotionBatch *a) {
    int out = 0, tries = 60000;
    for (uint32_t k = 0; k < b->count; ++k) {
        float w1[3], w0[3];
        sx_world(sx_p1, b->first + k, &sx_c1, w1);
        for (int t = 0; t <= (tries > 0 ? 128 : 0); ++t, --tries) {
            const int far = out + (t & 1 ? (t + 1) / 2 : -(t / 2)), j = (int)k + far;
            if (j < 0 || j >= (int)a->count || sx_back[a->first + (uint32_t)j]) continue;
            sx_world(sx_p0, a->first + (uint32_t)j, &sx_c0, w0);
            if (sx_apart(w1, w0) > 1.5f * 1.5f) continue;
            sx_join(b->first + k, a->first + (uint32_t)j);
            out = far;
            break;
        }
    }
}

/* Is a pair as far from the pair before it (or after it) in both pictures? Then the thing swung round as a whole */
static int sx_holds(uint32_t k) {
    for (int side = -1; side < 2; side += 2) {
        const uint32_t n = k + (uint32_t)side, j = sx_pair[k] - 1u;
        if (n >= sx_p1->vertices || sx_p1->vertex[n].batch != sx_p1->vertex[k].batch || sx_pair[n] != sx_pair[k] + (uint32_t)side) continue;
        const float d1 = sqrtf(sx_apart(sx_p1->vertex[k].p, sx_p1->vertex[n].p)), d0 = sqrtf(sx_apart(sx_p0->vertex[j].p, sx_p0->vertex[j + (uint32_t)side].p));
        if (fabsf(d1 - d0) <= 16.0f + 0.25f * fminf(d1, d0)) return 1;
    }
    return 0;
}

/* Two runs paired by counting along. In a thing whose vertices keep the numbers the game gave them (most are found again in the
 * older picture) one with other numbers is another vertex: some left at one place and as many came at another, so each is looked
 * up by its numbers (one given several times: in turn). In a thing that changes its shape counting is right, but one that
 * jumped too far for one picture is on its own, unless it swung along with the one beside it. A thing that changes its shape a
 * little (someone who stands and breathes) keeps most numbers too, but at their own places in the run, and the others' are found
 * nowhere. */
#define SX_SWAY 100                                     /* most go 1 to 4 in a picture, a few 64; another vertex is 500 away */
static uint32_t sx_number_hash(const int16_t *v) {
    const uint32_t h = ((uint32_t)(uint16_t)v[0] * 31u + (uint16_t)v[1]) * 31u + (uint16_t)v[2];
    return (h ^ (h >> 11)) & 4095u;
}

static void sx_mend(const PsxMotionBatch *b, const PsxMotionBatch *a, float reach2) {
    static uint32_t slot[4096], next[3000], found[SX_MAX_VERTEX];
    const uint32_t end = b->first + b->count, held = a->count < 3000u ? a->count : 3000u;
    uint32_t same = 0, in_step = 0;
    for (uint32_t k = b->first; k < end; ++k) {
        found[k] = sx_pair[k] && memcmp(sx_p1->vertex[k].v, sx_p0->vertex[sx_pair[k] - 1u].v, 6) == 0 ? sx_pair[k] : 0u;
        in_step += found[k] != 0u;
    }
    if (in_step == b->count) return;
    same = in_step;
    memset(slot, 0, sizeof slot);
    for (uint32_t k = held; k-- > 0;) {                 /* the first of several alike ends up in front */
        const PsxMotionVertex *v = &sx_p0->vertex[a->first + k];
        const uint32_t back = sx_back[a->first + k];
        if (back && found[back - 1u] == a->first + k + 1u) continue;
        uint32_t h = sx_number_hash(v->v);
        for (; slot[h] && memcmp(sx_p0->vertex[a->first + slot[h] - 1u].v, v->v, 6) != 0; h = (h + 1u) & 4095u) {}
        next[k] = slot[h];
        slot[h] = k + 1u;
    }
    for (uint32_t k = b->first; k < end; ++k) {
        const int16_t *v = sx_p1->vertex[k].v;
        if (found[k]) continue;
        uint32_t h = sx_number_hash(v);
        for (; slot[h] && memcmp(sx_p0->vertex[a->first + slot[h] - 1u].v, v, 6) != 0; h = (h + 1u) & 4095u) {}
        if (!slot[h]) continue;
        found[k] = a->first + slot[h];
        ++same;
        if (next[slot[h] - 1u]) slot[h] = next[slot[h] - 1u];
    }
    if (same * 2u >= b->count && (same - in_step) * 4u > b->count - in_step) {
        for (uint32_t k = b->first; k < end; ++k) if (sx_pair[k]) { sx_back[sx_pair[k] - 1u] = 0; sx_pair[k] = 0; }
        for (uint32_t k = b->first; k < end; ++k) if (found[k]) sx_join(k, found[k] - 1u);
        return;
    }
    const int stands = same * 2u >= b->count;
    for (uint32_t k = b->first; k < end; ++k) {
        float w1[3], w0[3];
        found[k] = 0;
        if (stands && sx_pair[k]) {                     /* it only breathes: one that jumps is another vertex */
            const int16_t *v = sx_p1->vertex[k].v, *u = sx_p0->vertex[sx_pair[k] - 1u].v;
            for (int j = 0; j < 3; ++j) found[k] |= (uint32_t)(abs(v[j] - u[j]) > SX_SWAY);
            if (found[k]) continue;
        }
        if (!sx_pair[k] || sx_apart(sx_p1->vertex[k].p, sx_p0->vertex[sx_pair[k] - 1u].p) <= SX_FOLLOW * SX_FOLLOW) continue;
        sx_world(sx_p1, k, &sx_c1, w1);
        sx_world(sx_p0, sx_pair[k] - 1u, &sx_c0, w0);
        found[k] = sx_apart(w1, w0) > reach2 && !sx_holds(k);
    }
    for (uint32_t k = b->first; k < end; ++k) if (found[k]) { sx_back[sx_pair[k] - 1u] = 0; sx_pair[k] = 0; }
}

static void sx_take(uint32_t i, uint32_t j, int kind, float reach2) {
    const PsxMotionBatch *b = &sx_p1->batch[i], *a = &sx_p0->batch[j];
    if (kind == SX_STATIC && sx_scale1[i] != 0.0f && sx_scale0[j] != 0.0f) sx_join_standing(b, a);
    else {
        for (uint32_t k = 0; k < b->count; ++k) sx_join(b->first + k, a->first + k);
        sx_mend(b, a, reach2);
    }
    sx_kind[i] = (uint8_t)kind;
    sx_used[j] = 1;
}

/* The same run standing still in the world: its first, middle and last vertex where they were */
static int sx_stands(const PsxMotionBatch *b, const PsxMotionBatch *a) {
    const uint32_t at[3] = { 0, b->count / 2u, b->count - 1u };
    for (int k = 0; k < 3; ++k) {
        float w1[3], w0[3];
        sx_world(sx_p1, b->first + at[k], &sx_c1, w1);
        sx_world(sx_p0, a->first + at[k], &sx_c0, w0);
        const float *p = sx_p1->vertex[b->first + at[k]].p;
        const float slack = sx_scale1[b - sx_p1->batch] != 0.0f ? 1.5f          /* whole numbers */
                          : 6.0f + (fabsf(p[0]) + fabsf(p[1]) + fabsf(p[2])) * 0.001f / sx_unit1[b - sx_p1->batch];     /* what the GTE's lose */
        if (sx_apart(w1, w0) > slack * slack) return 0;
    }
    return 1;
}

/* Is that further than a thing goes in one picture, over the world (squared) and over the screen? */
static int sx_too_far(uint32_t k1, uint32_t k0, float world2, float reach2) {
    return world2 > reach2 && sx_apart(sx_p1->vertex[k1].p, sx_p0->vertex[k0].p) > SX_FOLLOW * SX_FOLLOW;
}

/* ---- things of a single vertex, a flat picture round each: the sparkles, Morph's blobs ----
 * The routine that draws them goes through them in the same order every time. Counting along pairs them right as long as none came or went
 * (the nearest would not do: Morph's blobs follow each other). The sparkles are up to 256 in a ring, a new one in the next free place, and
 * in a stream one ends and one begins in every picture: counting along would pair each with its neighbour, always. But their order holds,
 * so the two rows are laid beside each other with the least way to go for all of them together. */
#define SX_IN_RING(ra) ((ra) - 0x80087528u < 0x290u)   /* particle_draw_sprite, _tile and _dot, plain and fogged */
#define SX_DOTS 256u
#define SX_DOT_KINDS 32u
#define SX_DOT_STEP 130.0f                              /* the fastest sparkles, a token's stars, go 116 in a picture; Morph's blobs under 100 */
static uint32_t sx_dot_ra[SX_DOT_KINDS], sx_dot_ras;    /* the routines that draw such things in the newer picture */
static uint32_t sx_own(const PsxMotionPicture *p, uint32_t tag);

static int sx_is_dot(uint32_t ra) {
    for (uint32_t k = 0; k < sx_dot_ras; ++k) if (sx_dot_ra[k] == ra) return 1;
    return 0;
}

static void sx_match_row(uint32_t ra) {
    static uint32_t own[2][SX_DOTS];
    static float at[2][SX_DOTS][3], cost[2][SX_DOTS + 1u];
    static uint8_t way[SX_DOTS + 1u][SX_DOTS + 1u];     /* 0: a pair, 1: a new one, 2: one that ended */
    uint32_t n[2] = { 0, 0 };
    int in_step = !SX_IN_RING(ra);
    for (int older = 0; older < 2; ++older) {
        const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
        for (uint32_t i = 0; i < p->batches; ++i) {
            const PsxMotionBatch *b = &p->batch[i];
            if (b->ra != ra) continue;
            if (older) sx_used[i] = 1;
            for (uint32_t k = b->first; k < b->first + b->count && n[older] < SX_DOTS; ++k) {
                sx_world(p, k, older ? &sx_c0 : &sx_c1, at[older][n[older]]);
                own[older][n[older]++] = k;
            }
        }
    }
    if (n[0] != n[1]) in_step = 0;
    for (uint32_t k = 0; k < n[0] && in_step; ++k) in_step = sx_apart(at[0][k], at[1][k]) < SX_DOT_STEP * SX_DOT_STEP;
    for (uint32_t j = 0; j <= n[1]; ++j) { cost[0][j] = (float)j * 0.5f; way[0][j] = 2; }
    for (uint32_t i = 1; i <= n[0] && !in_step; ++i) {
        float *row = cost[i & 1u], *before = cost[~i & 1u];
        row[0] = (float)i * 0.5f;
        way[i][0] = 1;
        for (uint32_t j = 1; j <= n[1]; ++j) {
            const float d = sqrtf(sx_apart(at[0][i - 1u], at[1][j - 1u]));
            float least = before[j - 1u] + (d < SX_DOT_STEP ? d / (d + 30.0f) : 2.0f);      /* one long way rather than many short ones */
            way[i][j] = 0;
            if (before[j] + 0.5f < least) { least = before[j] + 0.5f; way[i][j] = 1; }
            if (row[j - 1u] + 0.5f < least) { least = row[j - 1u] + 0.5f; way[i][j] = 2; }
            row[j] = least;
        }
    }
    for (uint32_t i = n[0], j = n[1]; i && j;) {
        const uint8_t w = in_step ? 0 : way[i][j];
        if (!w) { sx_join(own[0][i - 1u], own[1][j - 1u]); sx_kind[sx_p1->vertex[own[0][i - 1u]].batch] = SX_FOUND; }
        i -= w != 2u;
        j -= w != 1u;
    }
}

static void sx_match_dots(void) {
    memset(sx_lone, 0, sx_p1->vertices);
    for (uint32_t i = 0; i < sx_p1->commands; ++i) {    /* 1: something hangs on this vertex alone, 2: on it and others */
        const PsxMotionCommand *c = &sx_p1->command[i];
        uint32_t alone = 1;
        for (uint32_t k = 0; k < c->corners; ++k) alone &= !((c->tag[k] ^ c->tag[0]) & PSX_MOTION_NUMBER) && !(c->tag[k] & PSX_MOTION_BLENDED);
        for (uint32_t k = 0; k < c->corners; ++k) if (c->tag[k]) sx_lone[sx_own(sx_p1, c->tag[k])] |= alone ? 1 : 2;
    }
    sx_dot_ras = 0;
    for (int out = 0; out < 2; ++out) for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        uint8_t all = 0;
        for (uint32_t k = b->first; k < b->first + b->count; ++k) all |= sx_lone[k];
        if (!out && all == 1 && !sx_is_dot(b->ra) && sx_dot_ras < SX_DOT_KINDS) sx_dot_ra[sx_dot_ras++] = b->ra;
        if (out && (all & 2)) for (uint32_t k = 0; k < sx_dot_ras; ++k) if (sx_dot_ra[k] == b->ra) sx_dot_ra[k--] = sx_dot_ra[--sx_dot_ras];
    }
    for (uint32_t k = 0; k < sx_dot_ras; ++k) sx_match_row(sx_dot_ra[k]);
}

/* How far a model itself (not its corners: it may turn) went in the world. Nothing goes further than SX_GOES in one picture, 237 is the most
 * seen (and the level map's 291): further off is another one of the same make, one that just left the view, say. What rides with the camera is
 * no such thing: it stays about where it was before it, and goes no further than the camera does, or the camera turned and it did not move at
 * all. A racer's trail is given in the world's own numbers, so it lies where they say. -1: too far */
#define SX_GOES 300.0f
static float sx_went(const PsxMotionBatch *b, const PsxMotionBatch *a) {
    static const float origin[3] = { 0.0f, 0.0f, 0.0f };
    float v1[3] = { (float)b->tr[0], (float)b->tr[1], (float)b->tr[2] }, v0[3] = { (float)a->tr[0], (float)a->tr[1], (float)a->tr[2] };
    float w1[3], w0[3];
    const float unit1 = sx_unit1[b - sx_p1->batch], unit0 = sx_unit0[a - sx_p0->batch];
    if (sx_scale1[b - sx_p1->batch] != 0.0f || sx_scale0[a - sx_p0->batch] != 0.0f) return 0.0f;
    if (unit1 != unit0) return -1.0f;
    for (int k = 0; k < 3; ++k) { v1[k] /= unit1; v0[k] /= unit0; }
    sx_turn(sx_c1.inv, v1, w1);
    sx_turn(sx_c0.inv, v0, w0);
    for (int k = 0; k < 3; ++k) { w1[k] += sx_c1.c[k]; w0[k] += sx_c0.c[k]; }
    if (sx_apart(w1, origin) < 120.0f * 120.0f && sx_apart(w0, origin) < 120.0f * 120.0f) {
        for (int k = 0; k < 3; ++k) { v1[k] = sx_p1->vertex[b->first].p[k] / unit1; v0[k] = sx_p0->vertex[a->first].p[k] / unit0; }
        sx_world(sx_p1, b->first, &sx_c1, w1);
        sx_world(sx_p0, a->first, &sx_c0, w0);
    }
    const float far = sqrtf(sx_apart(w1, w0));
    const float before = sqrtf(sx_apart(v1, v0)), own = sqrtf(sx_apart(sx_c1.c, sx_c0.c));
    return far > SX_GOES && (before > SX_GOES || (before > 60.0f && far > SX_GOES + own)) ? -1.0f : far;
}

/* Did the game give both the same numbers? Then it is one model, not two of the same make */
static int sx_alike(const PsxMotionBatch *b, const PsxMotionBatch *a) {
    const PsxMotionVertex *v = &sx_p1->vertex[b->first], *u = &sx_p0->vertex[a->first];
    for (uint32_t k = 0; k < b->count; ++k) if (memcmp(v[k].v, u[k].v, sizeof v->v) != 0) return 0;
    return 1;
}

/* Of a row of things that stay where they are one may end and another begin at the same picture. Taken for each other they would put a piece in
 * the middle between them. So in a row of things that change their shape one that went much further than half of the others did is a new one.
 * The pairs come in order, the nearest first. Where a row is too short to tell, it is what such a row did last, for a few pictures */
#define SX_TRAILS 64u
#define SX_ROW 24u
#define SX_LAST 8u
static struct { uint32_t ra, count, pairs; float went[SX_ROW]; } sx_row[SX_TRAILS];      /* went: the shortest ones, in order */
static uint32_t sx_rows, sx_rows_of;                    /* and the newer picture they are of */
static struct { uint32_t ra, count, picture; float went; } sx_way[SX_TRAILS];

static void sx_new_rows(void) {
    for (uint32_t k = 0; k < sx_rows; ++k) {
        uint32_t at = 0;
        if (sx_row[k].pairs < 3u) continue;
        for (uint32_t j = 0; j < SX_TRAILS; ++j) {
            if (sx_way[j].ra == sx_row[k].ra && sx_way[j].count == sx_row[k].count) { at = j; break; }
            if (sx_way[j].picture < sx_way[at].picture) at = j;
        }
        sx_way[at].ra = sx_row[k].ra; sx_way[at].count = sx_row[k].count; sx_way[at].picture = sx_rows_of;
        sx_way[at].went = sx_row[k].went[sx_row[k].pairs / 2u];
    }
    sx_rows = 0;
    sx_rows_of = sx_p1->serial;
}

static int sx_is_new(const PsxMotionBatch *b, const PsxMotionBatch *a, float went, int take) {
    uint32_t k = 0, j = 0;
    float usual;
    while (k < sx_rows && (sx_row[k].ra != b->ra || sx_row[k].count != b->count)) ++k;
    if (take) {
        if (k == SX_TRAILS) return 0;
        if (k == sx_rows) { sx_row[sx_rows].ra = b->ra; sx_row[sx_rows].count = b->count; sx_row[sx_rows++].pairs = 0; }
        if (sx_row[k].pairs == SX_ROW) return 0;
        uint32_t at = sx_row[k].pairs++;
        for (; at && sx_row[k].went[at - 1u] > went; --at) sx_row[k].went[at] = sx_row[k].went[at - 1u];
        sx_row[k].went[at] = went;
        return 0;
    }
    if (k < sx_rows && sx_row[k].pairs >= 3u) usual = sx_row[k].went[sx_row[k].pairs / 2u];
    else {
        while (j < SX_TRAILS && (sx_way[j].ra != b->ra || sx_way[j].count != b->count)) ++j;
        if (j == SX_TRAILS || sx_p1->serial - sx_way[j].picture > SX_LAST) return 0;
        usual = sx_way[j].went;
    }
    return went > 60.0f + 3.0f * usual && !sx_alike(b, a);
}

/* A model or a trail whose run is a little longer or shorter in one picture: in step from the front up to one place
 * and from the back up to it. Returns how far apart the vertices then are on average; join: pair them. Small models have small numbers,
 * so two different ones look alike: one that left the view and another that came into it. Those are too far apart in the world */
static float sx_step_by_step(uint32_t i, uint32_t j, float reach2, int join) {
    static float front[SX_MAX_VERTEX > 8192u ? 8193 : SX_MAX_VERTEX + 1u];
    static uint32_t far1[SX_MAX_VERTEX > 8192u ? 8193 : SX_MAX_VERTEX + 1u];
    const PsxMotionBatch *b = &sx_p1->batch[i], *a = &sx_p0->batch[j];
    const uint32_t n = b->count < a->count ? b->count : a->count;
    const uint32_t up1 = b->count - n, up0 = a->count - n;
    const float cap = SX_ALIKE * SX_ALIKE;
    if (n > 8192u) return 1e9f;
    front[0] = 0.0f;
    far1[0] = 0;
    float back = 0.0f, best = 1e30f;
    uint32_t split = n, far_back = 0, too_far = 0;
    for (int from_back = 0; from_back < 2; ++from_back) for (uint32_t m = 0; m < n; ++m) {
        const uint32_t k = from_back ? n - 1u - m : m;
        const uint32_t k1 = b->first + k + (from_back ? up1 : 0u), k0 = a->first + k + (from_back ? up0 : 0u);
        const int16_t *v1 = sx_p1->vertex[k1].v, *v0 = sx_p0->vertex[k0].v;
        const float g[3] = { (float)v1[0], (float)v1[1], (float)v1[2] }, h[3] = { (float)v0[0], (float)v0[1], (float)v0[2] };
        float w1[3], w0[3], d = sx_apart(g, h);
        sx_world(sx_p1, k1, &sx_c1, w1);
        sx_world(sx_p0, k0, &sx_c0, w0);
        const float w = sx_apart(w1, w0);
        const uint32_t gone = (uint32_t)sx_too_far(k1, k0, w, reach2);
        if (w < d) d = w;
        if (d > cap) d = cap;
        if (!from_back) { front[k + 1u] = front[k] + d; far1[k + 1u] = far1[k] + gone; }
        else {
            if (m == 0 && front[n] < best) { best = front[n]; too_far = far1[n]; }
            back += d;
            far_back += gone;
            if (front[k] + back < best) { best = front[k] + back; split = k; too_far = far1[k] + far_back; }
        }
    }
    if (too_far * 2u > n) return 1e9f;
    if (join) for (uint32_t k = 0; k < n; ++k) sx_join(b->first + k + (k >= split ? up1 : 0u), a->first + k + (k >= split ? up0 : 0u));
    return sqrtf(best / (float)n);
}

static float sx_first_went(const PsxMotionBatch *b, const PsxMotionBatch *a) {
    float w1[3], w0[3];
    sx_world(sx_p1, b->first, &sx_c1, w1);
    sx_world(sx_p0, a->first, &sx_c0, w0);
    return sqrtf(sx_apart(w1, w0));
}

#define SX_CHOICES 16384u
static struct { float d; uint32_t i, j; } sx_choice[SX_CHOICES];
static int sx_nearer(const void *x, const void *y) {
    const float a = *(const float *)x, b = *(const float *)y;
    const uint32_t *p = (const uint32_t *)x + 1, *q = (const uint32_t *)y + 1;
    return a != b ? (a < b ? -1 : 1) : p[0] != q[0] ? (p[0] < q[0] ? -1 : 1) : p[1] < q[1] ? -1 : p[1] > q[1];
}

/* What is left, of about the same length: the likest first, and of two alike the one that is nearer */
static void sx_match_uneven(float reach2) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        if (sx_kind[i] != SX_LOST || b->count < 4u || sx_scale1[i] != 0.0f || sx_is_dot(b->ra)) continue;
        for (uint32_t j = 0; j < sx_p0->batches && n < SX_CHOICES; ++j) {
            const PsxMotionBatch *a = &sx_p0->batch[j];
            const uint32_t d = a->count > b->count ? a->count - b->count : b->count - a->count;
            if (sx_used[j] || d * 4u > b->count || (a->ra != b->ra && (b->count < 24u || d > 4u))) continue;
            const float went = sx_went(b, a);
            if (went < 0.0f || (!d && a->ra == b->ra && sx_is_new(b, a, sx_first_went(b, a), 0))) continue;
            const float apart = sx_step_by_step(i, j, reach2, 0);
            if (apart < SX_ALIKE * 0.5f) { sx_choice[n].d = apart + went * 0.25f; sx_choice[n].i = i; sx_choice[n++].j = j; }
        }
    }
    qsort(sx_choice, n, sizeof *sx_choice, sx_nearer);
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t i = sx_choice[k].i, j = sx_choice[k].j;
        if (sx_kind[i] != SX_LOST || sx_used[j]) continue;
        sx_step_by_step(i, j, reach2, 1);
        sx_mend(&sx_p1->batch[i], &sx_p0->batch[j], reach2);
        sx_kind[i] = SX_FOUND;
        sx_used[j] = 1;
    }
}

/* A run of another length (part of it left out, as with the sky): vertex by vertex, by what the game gave */
static void sx_pick(uint32_t i, float reach2) {
    static uint32_t slot[4096];
    const PsxMotionBatch *b = &sx_p1->batch[i];
    uint32_t got = 0, too_far = 0;
    memset(slot, 0, sizeof slot);
    for (uint32_t j = 0; j < sx_p0->batches; ++j) {
        const PsxMotionBatch *a = &sx_p0->batch[j];
        if (a->ra != b->ra || sx_used[j] || sx_went(b, a) < 0.0f) continue;
        for (uint32_t k = a->first; k < a->first + a->count; ++k) {
            const int16_t *v = sx_p0->vertex[k].v;
            uint32_t h = ((uint32_t)(uint16_t)v[0] * 31u + (uint16_t)v[1]) * 31u + (uint16_t)v[2];
            for (h = (h ^ (h >> 11)) & 4095u; slot[h]; h = (h + 1u) & 4095u)
                if (memcmp(sx_p0->vertex[slot[h] - 1u].v, v, 6) == 0) break;
            if (!slot[h] && k - a->first < 3000u) slot[h] = k + 1u;
        }
        sx_used[j] = 1;
        break;                                          /* one run of that routine is taken for the same thing */
    }
    for (uint32_t k = b->first; k < b->first + b->count; ++k) {
        const int16_t *v = sx_p1->vertex[k].v;
        uint32_t h = ((uint32_t)(uint16_t)v[0] * 31u + (uint16_t)v[1]) * 31u + (uint16_t)v[2];
        for (h = (h ^ (h >> 11)) & 4095u; slot[h]; h = (h + 1u) & 4095u)
            if (memcmp(sx_p0->vertex[slot[h] - 1u].v, v, 6) == 0) {
                float w1[3], w0[3];
                sx_world(sx_p1, k, &sx_c1, w1);
                sx_world(sx_p0, slot[h] - 1u, &sx_c0, w0);
                too_far += (uint32_t)sx_too_far(k, slot[h] - 1u, sx_apart(w1, w0), reach2);
                sx_join(k, slot[h] - 1u);
                ++got;
                break;
            }
    }
    if (got * 2u >= b->count && too_far * 2u <= got) sx_kind[i] = SX_FOUND;
    else for (uint32_t k = b->first; k < b->first + b->count; ++k)
        if (sx_pair[k]) { sx_back[sx_pair[k] - 1u] = 0; sx_pair[k] = 0; }
}

/* A model that turned by more than SX_SPUN from one picture to the next was put down another way round (nothing in the game turns faster
 * than 60 degrees). So is Jim's shadow whenever it turns: it lies along an edge of the floor triangle he stands on and jumps round, often
 * by half a turn, where he steps on the next one. On its way through such a turn it would be folded flat. */
#define SX_SPUN 2.0f                                    /* 1 + twice the cosine of 60 degrees */
#define SX_SHADOW_RA 0x8001E3CCu                        /* in shadow_model_draw, 0x8001E2F8 */

static void sx_find_spun(void) {
    memset(sx_spun, 0, sx_p1->batches * sizeof *sx_spun);
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        uint32_t k = b->first;
        float n1 = 0.0f, n0 = 0.0f, both = 0.0f;
        if (sx_kind[i] != SX_FOUND || sx_scale1[i] != 0.0f) continue;
        while (k < b->first + b->count && !sx_pair[k]) ++k;
        if (k == b->first + b->count) continue;
        const uint32_t j = sx_p0->vertex[sx_pair[k] - 1u].batch;
        if (sx_scale0[j] != 0.0f) continue;
        for (int axis = 0; axis < 3; ++axis) {          /* the model's three axes in the world, now and a picture before */
            const int16_t *m1 = b->rt + axis, *m0 = sx_p0->batch[j].rt + axis;
            const float v1[3] = { (float)m1[0], (float)m1[3], (float)m1[6] }, v0[3] = { (float)m0[0], (float)m0[3], (float)m0[6] };
            float w1[3], w0[3];
            sx_turn(sx_c1.inv, v1, w1);
            sx_turn(sx_c0.inv, v0, w0);
            for (int c = 0; c < 3; ++c) { n1 += w1[c] * w1[c]; n0 += w0[c] * w0[c]; both += w1[c] * w0[c]; }
        }
        if (b->ra == SX_SHADOW_RA || 3.0f * both < SX_SPUN * sqrtf(n1 * n0)) sx_spun[i] = k + 1u;
    }
}

/* Where a place of such a model (q1: from the newer camera) would have been a picture before, had it been turned as it is now. 0: it did not jump round */
static int sx_unspun(uint32_t batch, const float *q1, float *q0, float *p0) {
    if (!sx_spun[batch]) return 0;
    const uint32_t was = sx_p0->vertex[sx_pair[sx_spun[batch] - 1u] - 1u].batch;
    const int32_t *o1 = sx_p1->batch[batch].tr, *o0 = sx_p0->batch[was].tr;
    const float unit1 = sx_unit1[batch], unit0 = sx_unit0[was];
    const float v1[3] = { (float)o1[0] / unit1, (float)o1[1] / unit1, (float)o1[2] / unit1 };
    const float v0[3] = { (float)o0[0] / unit0, (float)o0[1] / unit0, (float)o0[2] / unit0 };
    float w1[3], w0[3];
    sx_turn(sx_c1.inv, v1, w1);                         /* the model's own place, from each camera */
    sx_turn(sx_c0.inv, v0, w0);
    for (int k = 0; k < 3; ++k) q0[k] = q1[k] - w1[k] + w0[k];
    sx_turn(sx_c0.r, q0, p0);
    for (int k = 0; k < 3; ++k) p0[k] *= unit0;
    return 1;
}

/* Several things alike that move together, as many in both pictures: the flames at a racer's jets lie 15 from each other and go 140 in a
 * picture, so the nearest one is often a neighbour's. The game draws them in the same order each time. That holds when all of them went the
 * same way like that. But a row of coins of which the first left the view and one more came in would shift by one place: there most have
 * something much nearer */
static void sx_match_in_order(float reach2) {
    enum { MANY = 32 };
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        uint32_t own[2][MANY], n[2] = { 0, 0 }, nearer = 0, k;
        float at[2][MANY][3], mean[3] = { 0.0f, 0.0f, 0.0f };
        if (sx_kind[i] != SX_LOST || b->count < 2u || sx_scale1[i] != 0.0f || sx_is_dot(b->ra)) continue;
        for (k = 0; k < i && !(sx_kind[k] == SX_LOST && sx_p1->batch[k].ra == b->ra && sx_p1->batch[k].count == b->count); ++k) {}
        if (k < i) continue;                            /* seen to with the first of them */
        for (int older = 0; older < 2; ++older) {
            const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
            for (k = older ? 0u : i; k < p->batches; ++k) {
                if (p->batch[k].ra != b->ra || p->batch[k].count != b->count || (older ? sx_used[k] : sx_kind[k] != SX_LOST)) continue;
                if (n[older] < MANY) { own[older][n[older]] = k; sx_world(p, p->batch[k].first, older ? &sx_c0 : &sx_c1, at[older][n[older]]); }
                ++n[older];
            }
        }
        if (n[0] != n[1] || n[0] < 2u || n[0] > MANY) continue;
        for (k = 0; k < n[0]; ++k) for (int c = 0; c < 3; ++c) mean[c] += (at[0][k][c] - at[1][k][c]) / (float)n[0];
        const float all = sqrtf(mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2]), slack = 30.0f + 0.1f * all;
        if (sx_is_new(b, &sx_p0->batch[own[1][0]], all, 0)) continue;
        for (k = 0; k < n[0]; ++k) {
            const PsxMotionBatch *b1 = &sx_p1->batch[own[0][k]], *a = &sx_p0->batch[own[1][k]];
            const float went[3] = { at[0][k][0] - at[1][k][0], at[0][k][1] - at[1][k][1], at[0][k][2] - at[1][k][2] };
            const float half = 0.5f * sqrtf(sx_apart(at[0][k], at[1][k])) - 10.0f;
            uint32_t j = 0;
            if (sx_apart(went, mean) > slack * slack || sx_went(b1, a) < 0.0f || !sx_likely(b1, a, reach2)) break;
            while (half > 0.0f && j < n[1] && sx_apart(at[0][k], at[1][j]) >= half * half) ++j;
            nearer += half > 0.0f && j < n[1];
        }
        if (k < n[0] || nearer * 3u > n[0]) continue;
        for (k = 0; k < n[0]; ++k) {
            sx_take(own[0][k], own[1][k], SX_FOUND, reach2);
            sx_is_new(&sx_p1->batch[own[0][k]], &sx_p0->batch[own[1][k]], sqrtf(sx_apart(at[0][k], at[1][k])), 1);
        }
    }
}

/* Is a run given in the world's own numbers? (Its matrix takes the world's origin to where it is before the camera) */
static int sx_in_world(const PsxMotionBatch *b, const sx_cam *c, float unit) {
    float from[3], off = 0.0f, size = 0.0f;
    sx_turn(c->r, c->c, from);
    for (int k = 0; k < 3; ++k) { const float d = (float)b->tr[k] + from[k] * unit; off += d * d; size += (float)b->tr[k] * (float)b->tr[k]; }
    return sqrtf(off) < 100.0f * unit + 0.002f * sqrtf(size);
}

/* The trail of Jim's board: strips through the last four places of its jets, the newest first, drawn anew each time. Each strip lies where the
 * one before it in the row lay a picture ago, and yet it is the one with its own number in the row that it goes with: so the trail slides
 * along with the board and keeps to its jets. Left where they lie, the newest one would stick out in front of the board, which is only
 * halfway there. (Things that lie still keep their numbers. A strip sinks and widens as it gets older) */
static void sx_match_strips(float reach2) {
    enum { MANY = 32 };
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        uint32_t own[2][MANY], n[2] = { 0, 0 }, along = 0, k;
        float at[2][MANY][3];
        if (sx_kind[i] != SX_LOST || b->count < 2u || sx_scale1[i] != 0.0f || sx_is_dot(b->ra) || !sx_in_world(b, &sx_c1, sx_unit1[i])) continue;
        for (k = 0; k < i && !(sx_kind[k] == SX_LOST && sx_p1->batch[k].ra == b->ra && sx_p1->batch[k].count == b->count); ++k) {}
        if (k < i) continue;                            /* seen to with the first of them */
        for (int older = 0; older < 2; ++older) {
            const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
            for (k = older ? 0u : i; k < p->batches; ++k) {
                if (p->batch[k].ra != b->ra || p->batch[k].count != b->count || (older ? sx_used[k] : sx_kind[k] != SX_LOST)) continue;
                if (n[older] < MANY) { own[older][n[older]] = k; sx_world(p, p->batch[k].first, older ? &sx_c0 : &sx_c1, at[older][n[older]]); }
                ++n[older];
            }
        }
        if (n[0] != n[1] || n[0] < 4u || n[0] > MANY) continue;
        for (k = 0; k < n[0]; ++k) {
            const PsxMotionBatch *b1 = &sx_p1->batch[own[0][k]];
            const float d = sx_apart(at[0][k], at[1][k]);
            uint32_t near_by = k;
            if (sx_went(b1, &sx_p0->batch[own[1][k]]) < 0.0f || !sx_likely(b1, &sx_p0->batch[own[1][k]], reach2)) break;
            for (uint32_t j = 0; j < n[1]; ++j) if (sx_apart(at[0][k], at[1][j]) < sx_apart(at[0][k], at[1][near_by])) near_by = j;
            along += near_by != k && sx_apart(at[0][k], at[1][near_by]) * 4.0f < d && !sx_alike(b1, &sx_p0->batch[own[1][near_by]]);
        }
        if (k < n[0] || along * 2u < n[0]) continue;
        for (k = 0; k < n[0]; ++k) {
            sx_take(own[0][k], own[1][k], SX_FOUND, reach2);
            sx_is_new(&sx_p1->batch[own[0][k]], &sx_p0->batch[own[1][k]], sqrtf(sx_apart(at[0][k], at[1][k])), 1);
        }
    }
}

static void sx_find_twins(void) {
    const float reach = SX_FOLLOW + sqrtf(sx_apart(sx_c1.c, sx_c0.c)), reach2 = reach * reach;
    sx_scales(sx_p0, &sx_c0, sx_scale0, sx_near0);
    sx_scales(sx_p1, &sx_c1, sx_scale1, sx_near1);
    sx_units(sx_p0, &sx_c0, sx_scale0, sx_unit0);
    sx_units(sx_p1, &sx_c1, sx_scale1, sx_unit1);
    memset(sx_used, 0, sx_p0->batches);
    memset(sx_pair, 0, sx_p1->vertices * sizeof *sx_pair);
    memset(sx_back, 0, sx_p0->vertices * sizeof *sx_back);
    memset(sx_kind, SX_LOST, sx_p1->batches);
    sx_new_rows();
    sx_match_dots();
    sx_match_strips(reach2);
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {     /* what stands still: the scenery; and models, but those still sway, breathe or wave: halfway like all others */
        const PsxMotionBatch *b = &sx_p1->batch[i];
        if (!b->count || sx_is_dot(b->ra)) continue;
        for (uint32_t j = 0; j < sx_p0->batches; ++j) {
            const PsxMotionBatch *a = &sx_p0->batch[j];
            if (a->count != b->count || sx_used[j] || !sx_stands(b, a)) continue;
            sx_take(i, j, sx_scale1[i] != 0.0f ? SX_STATIC : SX_FOUND, reach2);
            if (sx_scale1[i] == 0.0f) sx_is_new(b, a, sx_first_went(b, a), 1);
            break;
        }
    }
    sx_match_in_order(reach2);
    for (int pass = 0; pass < 2; ++pass) {              /* then, for a model, the same routine called from another place */
        uint32_t n = 0;
        for (uint32_t i = 0; i < sx_p1->batches; ++i) {
            const PsxMotionBatch *b = &sx_p1->batch[i];
            float at[3];
            if (sx_kind[i] != SX_LOST || b->count < (pass ? 12u : 1u) || sx_is_dot(b->ra)) continue;
            sx_world(sx_p1, b->first, &sx_c1, at);
            for (uint32_t j = 0; j < sx_p0->batches && n < SX_CHOICES; ++j) {
                const PsxMotionBatch *a = &sx_p0->batch[j];
                if ((pass ? a->ra - b->ra + 0x400u > 0x800u : a->ra != b->ra) || a->count != b->count || sx_used[j]) continue;
                if (sx_scale1[i] != 0.0f && !sx_rides(b, a)) continue;
                float o[3];
                sx_world(sx_p0, a->first, &sx_c0, o);
                const float d = sx_apart(o, at);
                if (d < reach2) { sx_choice[n].d = sx_alike(b, a) ? d * 0.6f : d; sx_choice[n].i = i; sx_choice[n++].j = j; }
            }
        }
        /* The two nearest to each other first. One by one a coin that just came into view would take its neighbour's older place,
         * that one the next, and so on down the row. Of two about as near the one of the same numbers: the level map's numbers lie side by
         * side, and as the map slides the neighbour's place can be the nearer one. (No more than that: two guards may walk in step) */
        qsort(sx_choice, n, sizeof *sx_choice, sx_nearer);
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t i = sx_choice[k].i, j = sx_choice[k].j;
            const PsxMotionBatch *b = &sx_p1->batch[i], *a = &sx_p0->batch[j];
            const float went = sx_first_went(b, a);
            if (sx_kind[i] != SX_LOST || sx_used[j] || sx_went(b, a) < 0.0f || sx_is_new(b, a, went, 0) || !sx_likely(b, a, reach2)) continue;
            sx_take(i, j, SX_FOUND, reach2);
            sx_is_new(b, a, went, 1);
        }
    }
    sx_match_uneven(reach2);
    /* A camera that only turns (the scenes): the scenery is given the same numbers again, as the sky always is. It is known by its place all the
     * same, and better: a corner given once more in one of the pictures would have no twin, and its polygon would be drawn twice */
    const int turns = sx_apart(sx_c1.c, sx_c0.c) < 1.0f;
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        if (sx_kind[i] == SX_LOST && b->count >= 24u && !sx_is_dot(b->ra) && !(turns && sx_scale1[i] != 0.0f)) sx_pick(i, reach2);
        if (sx_kind[i] == SX_LOST && sx_scale1[i] != 0.0f) sx_kind[i] = SX_STATIC;
        ++sx_kinds[sx_kind[i]];
    }
    memset(sx_mate1, 0, sx_p1->batches * sizeof *sx_mate1);
    memset(sx_mate0, 0, sx_p0->batches * sizeof *sx_mate0);
    for (uint32_t i = 0; i < sx_p1->vertices; ++i) {
        const PsxMotionVertex *v = &sx_p1->vertex[i], *u = &sx_p0->vertex[sx_pair[i] ? sx_pair[i] - 1u : 0u];
        if (!sx_pair[i] || sx_kind[v->batch] != SX_FOUND || memcmp(v->v, u->v, sizeof v->v) != 0) continue;
        sx_mate1[v->batch] = i + 1u;
        sx_mate0[u->batch] = sx_pair[i];
    }
    sx_find_spun();
}

/* ---- a vertex that only one of the pictures has, of a model or the sky that both have ---- */
/* The nearest in its run that both have (up to 8 away), else any that was given the same in both; 0: none. A sparkle has nothing to do
 * with the one beside it */
static uint32_t sx_beside(const PsxMotionPicture *p, uint32_t i) {
    const uint32_t *paired = p == sx_p1 ? sx_pair : sx_back, *mate = p == sx_p1 ? sx_mate1 : sx_mate0;
    const PsxMotionBatch *b = &p->batch[p->vertex[i].batch];
    if (sx_is_dot(b->ra)) return 0;
    for (uint32_t far = 1; far < 8u; ++far) {
        if (i >= b->first + far && paired[i - far]) return i - far + 1u;
        if (i + far < b->first + b->count && paired[i + far]) return i + far + 1u;
    }
    return mate[p->vertex[i].batch];
}

/* Where the other picture would have had it: at. beside: the vertex that shows which model it is there. 0: not known */
static int sx_there(const PsxMotionPicture *p, uint32_t i, uint32_t beside, float *at, float *q, float *scale) {
    const PsxMotionPicture *o = p == sx_p1 ? sx_p0 : sx_p1;
    const PsxMotionVertex *v = &p->vertex[i], *u = &o->vertex[(p == sx_p1 ? sx_pair : sx_back)[beside] - 1u];
    const PsxMotionBatch *b = &o->batch[u->batch];
    const float s = (o == sx_p1 ? sx_scale1 : sx_scale0)[u->batch];
    if (memcmp(p->vertex[beside].v, u->v, sizeof u->v) != 0) return 0;      /* its corners move by themselves too */
    if (s != 0.0f && ((p == sx_p1 ? sx_near1 : sx_near0)[i] || (o == sx_p1 ? sx_near1 : sx_near0)[u - o->vertex])) return 0;
    for (int k = 0; k < 3; ++k) at[k] = (float)b->tr[k] + ((float)b->rt[3 * k] * (float)v->v[0] + (float)b->rt[3 * k + 1] * (float)v->v[1] +
                                                           (float)b->rt[3 * k + 2] * (float)v->v[2]) / 4096.0f;
    const float unit = (o == sx_p1 ? sx_unit1 : sx_unit0)[u->batch];
    if (s == 0.0f) sx_turn((o == sx_p1 ? &sx_c1 : &sx_c0)->inv, at, q); else for (int k = 0; k < 3; ++k) q[k] = (float)v->v[k];
    if (s == 0.0f) for (int k = 0; k < 3; ++k) q[k] /= unit;
    *scale = s == 0.0f ? unit : s;
    return 1;
}

/* A vertex halfway: from its place in front of the newer picture's camera (p1, at a scale) and of the older one's, and the
 * same in the world's directions (q1, q0). NULL for the older: it stands still in the world */
static void sx_halfway(const float *p1, const float *q1, float scale, const float *p0, const float *q0, float scale0, float *p) {
    float q[3];
    int still = 1;
    if (p0) {
        float world = 0.0f, view = 0.0f;
        for (int j = 0; j < 3; ++j) {
            const float w = q1[j] + sx_c1.c[j] - q0[j] - sx_c0.c[j], e = p1[j] - p0[j];
            world += w * w;
            view += e * e;
            q[j] = q1[j] + (q0[j] - q1[j]) * (1.0f - sx_at);             /* nothing moved, or at the newer one: exactly q1 */
        }
        if (view * 16.0f < world * scale * scale && scale0 == scale) {   /* it moves with the camera */
            for (int j = 0; j < 3; ++j) p[j] = p1[j] + (p0[j] - p1[j]) * (1.0f - sx_at);
            return;
        }
        still = world > SX_JUMP * SX_JUMP;
    }
    if (still) for (int k = 0; k < 3; ++k) q[k] = q1[k] + sx_c1.c[k] - sx_cm.c[k];
    for (int k = 0; k < 3; ++k) {                      /* in double: pieces that meet must agree to a small part of a pixel */
        const float *m = sx_cm.r + 3 * k, *n = sx_c1.r + 3 * k;
        const double is = (double)m[0] * q[0] + (double)m[1] * q[1] + (double)m[2] * q[2], was = (double)n[0] * q1[0] + (double)n[1] * q1[1] + (double)n[2] * q1[2];
        p[k] = (float)(p1[k] + (is - was) * scale);     /* nothing moved: exactly the game's */
    }
}

/* How far a model's screen centre moved between the two pictures (the level map's icons slide that way), as a packet's word;
 * j: a vertex of it that both have. 0: not at all, or a jump */
#define SX_SLIDE 64                                     /* a longer step over the screen is a jump */

static uint32_t sx_word(int32_t x, int32_t y) { return ((uint32_t)x & 0xFFFFu) | (((uint32_t)y & 0xFFFFu) << 16); }

static uint32_t sx_centre(uint32_t j) {
    const PsxMotionBatch *b = &sx_p1->batch[sx_p1->vertex[j].batch], *a = &sx_p0->batch[sx_p0->vertex[sx_pair[j] - 1u].batch];
    const int32_t x = (b->ofx >> 16) - (a->ofx >> 16), y = (b->ofy >> 16) - (a->ofy >> 16);
    return x > SX_SLIDE || x < -SX_SLIDE || y > SX_SLIDE || y < -SX_SLIDE ? 0u : sx_word(x, y);
}

/* What of a step over the screen is still to come in the extra picture */
static int32_t sx_rest(uint32_t step, int up) {
    const int32_t d = up ? (int16_t)(step >> 16) : (int16_t)(step & 0xFFFFu);
    return d - (int32_t)floorf((float)d * sx_at);
}

/* ---- one vertex of the newer picture, in the extra one ---- */
static const sx_spot *sx_vertex(uint32_t i) {
    sx_spot *s = &sx_mid[i];
    if (s->done) return s;
    s->done = 1;
    const PsxMotionVertex *v = &sx_p1->vertex[i];
    const PsxMotionBatch *b = &sx_p1->batch[v->batch];
    float q1[3], q0[3], at[3], scale0, *p = s->p;
    const float scale = s->scale = sx_from(sx_p1, i, &sx_c1, q1);
    uint32_t slide = 0;
    if (sx_unspun(v->batch, q1, q0, at)) {
        sx_halfway(v->p, q1, scale, at, q0, scale, p);
        slide = sx_centre(sx_spun[v->batch] - 1u);
    } else if (sx_kind[v->batch] == SX_FOUND && sx_pair[i]) {
        const PsxMotionVertex *u = &sx_p0->vertex[sx_pair[i] - 1u];
        scale0 = sx_from(sx_p0, sx_pair[i] - 1u, &sx_c0, q0);
        sx_halfway(v->p, q1, scale, u->p, q0, scale0, p);
        slide = sx_centre(i);
    } else {
        const uint32_t k = sx_kind[v->batch] == SX_FOUND ? sx_beside(sx_p1, i) : 0u;      /* new in its run */
        if (k) slide = sx_centre(k - 1u);
        if (!k) sx_halfway(v->p, q1, scale, NULL, NULL, 0.0f, p);
        else if (sx_there(sx_p1, i, k - 1u, at, q0, &scale0)) sx_halfway(v->p, q1, scale, at, q0, scale0, p);
        else {
            const float *to = sx_vertex(k - 1u)->p, *from = sx_p1->vertex[k - 1u].p;
            for (int j = 0; j < 3; ++j) p[j] = v->p[j] + to[j] - from[j];
        }
    }
    int32_t x0, y0, x1, y1;
    sx_project(b, v->p, &x0, &y0);
    sx_project(b, p, &x1, &y1);
    s->x = (int16_t)(v->sxy & 0xFFFFu) + x1 - x0 - sx_rest(slide, 0);
    s->y = (int16_t)(v->sxy >> 16) + y1 - y0 - sx_rest(slide, 1);
    if (sx_fine && v->exact[0] != PSX_MOTION_NOWHERE) {
        sx_fine_place(b, v->p, v->exact, p, s->e);
        for (int k = 0; k < 2; ++k) s->e[k] -= sx_rest(slide, k) * 65536;
    } else s->e[0] = s->e[1] = PSX_MOTION_NOWHERE;
    return s;
}

static int32_t sx_clamp(int32_t v) { return v < -1024 ? -1024 : v > 1023 ? 1023 : v; }      /* what a packet holds */
static int32_t sx_int(float v) { return v > -32768.0f ? v < 32767.0f ? (int32_t)v : 32767 : v < 0.0f ? -32768 : 0; }     /* far beyond any screen it no longer matters; not a number: 0 */
/* The vertex a corner stands for (a blended one: its own) */
static uint32_t sx_own(const PsxMotionPicture *p, uint32_t tag) {
    while (tag & PSX_MOTION_BLENDED) tag = p->blend[(tag & PSX_MOTION_NUMBER) - 1u].own;     /* each names earlier ones only */
    return (tag & PSX_MOTION_NUMBER) - 1u;
}

/* A corner on screen: in its own picture, in the newer one and in the extra one, each worked out the way the game does */
typedef struct {
    float at[3][2];
    float p[3], q[3];                                   /* its place in front of the camera: in the extra picture, in its own */
    const PsxMotionBatch *b;
    int behind, gone;                                   /* the camera has passed it: in the extra picture, in the newer one */
    int fine;                                           /* with the wobble fix: these are known, and at[2] is not rounded */
    int32_t from[2], by[2];                             /* its exact place in its own picture and the way to the one in the extra picture, 16.16 */
    float far;                                          /* its depth there, as a part of the one in its own picture */
} sx_point;

static float sx_carry(uint32_t i, float *there, float *half);

static void sx_corner(int older, uint32_t tag, sx_point *o, int depth) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    if (!(tag & PSX_MOTION_BLENDED) || depth > 8) {
        const uint32_t i = sx_own(p, tag), twin = older ? sx_back[i] : i + 1u, sxy = p->vertex[i].sxy;
        o->at[0][0] = (float)(int16_t)(sxy & 0xFFFFu);
        o->at[0][1] = (float)(int16_t)(sxy >> 16);
        o->b = &p->batch[p->vertex[i].batch];
        const float limit = (float)o->b->h * 0.5f;
        const int32_t *exact = p->vertex[i].exact;
        o->fine = 0;
        float from[3];
        const float own = older ? sx_from(sx_p0, i, &sx_c0, from) : sx_vertex(i)->scale;
        for (int k = 0; k < 3; ++k) o->q[k] = p->vertex[i].p[k] / own;
        if (twin) {
            const sx_spot *s = sx_vertex(twin - 1u);
            o->behind = p->vertex[i].p[2] > limit && s->p[2] <= limit;
            o->gone = p->vertex[i].p[2] > limit && sx_p1->vertex[twin - 1u].p[2] <= limit;
            o->at[1][0] = (float)(int16_t)(sx_p1->vertex[twin - 1u].sxy & 0xFFFFu);
            o->at[1][1] = (float)(int16_t)(sx_p1->vertex[twin - 1u].sxy >> 16);
            o->at[2][0] = (float)s->x;
            o->at[2][1] = (float)s->y;
            for (int k = 0; k < 3; ++k) o->p[k] = s->p[k] / s->scale;
            if (sx_fine && exact[0] != PSX_MOTION_NOWHERE && s->e[0] != PSX_MOTION_NOWHERE) {
                o->fine = 1;
                for (int k = 0; k < 2; ++k) o->by[k] = s->e[k] - exact[k];
            }
        } else {
            const PsxMotionBatch *b = &p->batch[p->vertex[i].batch];
            float there[3], half[3];
            int32_t x, y;
            const float scale = sx_carry(i, there, half);
            for (int k = 0; k < 3; ++k) o->p[k] = half[k] / scale;
            o->behind = p->vertex[i].p[2] > limit && half[2] <= limit;
            o->gone = p->vertex[i].p[2] > limit && there[2] <= limit;
            sx_project(b, there, &x, &y);
            o->at[1][0] = (float)x; o->at[1][1] = (float)y;
            sx_project(b, half, &x, &y);
            o->at[2][0] = (float)x; o->at[2][1] = (float)y;
            if (sx_fine && exact[0] != PSX_MOTION_NOWHERE) {
                o->fine = 1;
                sx_fine_place(b, p->vertex[i].p, exact, half, o->by);
                for (int k = 0; k < 2; ++k) o->by[k] -= exact[k];
            }
        }
        if (o->fine) {
            o->far = o->q[2] > 0.0f ? o->p[2] / o->q[2] : 1.0f;
            for (int k = 0; k < 2; ++k) { o->from[k] = exact[k]; o->at[2][k] = (float)(exact[k] + o->by[k]) / 65536.0f; }
        }
        return;
    }
    const PsxMotionBlend *m = &p->blend[(tag & PSX_MOTION_NUMBER) - 1u];
    sx_point a, b, c;
    sx_corner(older, m->a, &a, depth + 1);
    sx_corner(older, m->b, &b, depth + 1);
    if (m->share > 0.0f || sx_fine) sx_corner(older, m->own, &c, depth + 1); else c = a;
    for (int j = 0; j < 3; ++j) for (int k = 0; k < 2; ++k)                 /* rounded down each time, like the game's: a seam stays shut */
        o->at[j][k] = floorf(c.at[j][k] * m->share + (a.at[j][k] + b.at[j][k]) * 0.5f * (1.0f - m->share) + 1.0f / 512.0f);
    if ((o->fine = sx_fine && c.fine) != 0) {                               /* the wobble fix has it at its own place (pgxp_set_split_corners) */
        for (int k = 0; k < 2; ++k) { o->from[k] = c.from[k]; o->by[k] = c.by[k]; o->at[2][k] = c.at[2][k]; }
        o->far = c.far;
    }
    for (int k = 0; k < 3; ++k) { o->p[k] = (a.p[k] + b.p[k]) * 0.5f; o->q[k] = (a.q[k] + b.q[k]) * 0.5f; }
    o->b = a.b;
    o->behind = a.behind | b.behind;
    o->gone = a.gone | b.gone;
}

/* The corner's word in the packet, moved */
static void sx_put(uint32_t *w, const sx_point *o) {
    if (o->fine) {                                      /* as many whole pixels as its exact place passed */
        *w = sx_word(sx_clamp((int16_t)(*w & 0xFFFFu) + ((o->from[0] + o->by[0]) >> 16) - (o->from[0] >> 16)),
                     sx_clamp((int16_t)(*w >> 16) + ((o->from[1] + o->by[1]) >> 16) - (o->from[1] >> 16)));
        return;
    }
    const int32_t dx = sx_int(floorf(o->at[2][0] - o->at[0][0] + 0.5f)), dy = sx_int(floorf(o->at[2][1] - o->at[0][1] + 0.5f));
    *w = sx_word(sx_clamp((int16_t)(*w & 0xFFFFu) + dx), sx_clamp((int16_t)(*w >> 16) + dy));
}

/* The exact places of a command's corners in the extra picture. w: its words there; o: its corners, NULL: only the words count.
 * Returns whether any corner is somewhere else than in its own picture */
static int sx_exact_corners(int older, const PsxMotionCommand *c, const uint32_t *w, const sx_point *o, PsxMotionExact *e) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    const PsxMotionExact *own = &p->exact[c - p->command];
    int moved = 0;
    e->known = own->known;
    e->left_out = 0;
    for (uint32_t k = 0; k < c->corners; ++k) if (own->known >> k & 1u) {
        const uint32_t is = w[c->at[k]], was = c->w[c->at[k]];
        int32_t by[2] = { ((int16_t)(is & 0xFFFFu) - (int16_t)(was & 0xFFFFu)) * 65536, ((int16_t)(is >> 16) - (int16_t)(was >> 16)) * 65536 };
        e->depth[k] = own->depth[k];
        if (o && c->tag[k] && o[k].fine) { by[0] = o[k].by[0]; by[1] = o[k].by[1]; e->depth[k] *= o[k].far; }
        for (int j = 0; j < 2; ++j) {
            const int64_t at = (int64_t)own->at[k][j] + by[j];
            e->at[k][j] = at < -SX_FAR_OUT ? -SX_FAR_OUT : at > SX_FAR_OUT ? SX_FAR_OUT : (int32_t)at;
        }
        moved |= by[0] | by[1];
    }
    return moved;
}

/* c with these words, to the GPU. exact, moved: what sx_exact_corners gave. addr: its own place in the list, when it is to be treated as the first time */
static void sx_send(const PsxMotionCommand *c, const uint32_t *w, const PsxMotionExact *exact, int moved, uint32_t addr) {
    if (exact && exact->known && (moved || sx_again || addr == 0xFFFFFFFFu)) psx_motion_draw_exact(w, c->words, addr, c->at, c->corners, exact);
    else psx_motion_draw(w, c->words, addr);
}

/* #define SX_SPY 1 */
#ifdef SX_SPY                                           /* research: what is drawn over one place of one picture, in order */
static float sx_carry(uint32_t i, float *there, float *half);
static int spy[3] = { -1 }, spy_near = 1;               /* TP_SIXTY_SPY=picture,x,y[,pictures before and after: 1]; or the holes found (TP_SIXTY_HOLES) */
static void sx_spy(const char *what, uint32_t at, const uint32_t *w, const PsxMotionCommand *c) {
    if (spy[0] < 0) { const char *e = getenv("TP_SIXTY_SPY"); if (!e || sscanf(e, "%d,%d,%d,%d", spy, spy + 1, spy + 2, &spy_near) < 3) spy[0] = 0; }
    if (!spy[0] || abs((int)sx_p1->serial - spy[0]) > spy_near || c->corners < 3u) return;
    char t[400]; int n = 0, l = 9999, r = -9999, u = 9999, d = -9999;
    for (uint32_t k = 0; k < c->corners; ++k) {
        const int x = (int16_t)(w[c->at[k]] & 0xFFFFu), y = (int16_t)(w[c->at[k]] >> 16);
        n += snprintf(t + n, sizeof t - (size_t)n, " %d,%d%s", x, y, !c->tag[k] ? "-" : c->tag[k] & PSX_MOTION_BLENDED ? "b" : "");
#ifdef PSX_MOTION_WHY
        if (!c->tag[k]) n += snprintf(t + n, sizeof t - (size_t)n, "(%08X)", (unsigned)c->why[k]);
#endif
        if (c->tag[k] && what[0] == 'n') {              /* was; its depth then and now; its batch's kind, scale; how far the older one is */
            const uint32_t i = sx_own(sx_p1, c->tag[k]), g = sx_p1->vertex[i].batch;
            float w1[3], w0[3] = { 0 };
            sx_world(sx_p1, i, &sx_c1, w1);
            if (sx_pair[i]) sx_world(sx_p0, sx_pair[i] - 1u, &sx_c0, w0);
            n += snprintf(t + n, sizeof t - (size_t)n, "[%d,%d z%.0f>%.0f k%u s%.0f n%u o%.0f]", (int16_t)(c->w[c->at[k]] & 0xFFFFu), (int16_t)(c->w[c->at[k]] >> 16),
                          sx_p1->vertex[i].p[2], sx_vertex(i)->p[2], sx_kind[g], sx_scale1[g], sx_p1->batch[g].count, sx_pair[i] ? sqrtf(sx_apart(w1, w0)) : -1.0f);
        } else if (c->tag[k]) {
            const uint32_t i = sx_own(sx_p0, c->tag[k]), g = sx_p0->vertex[i].batch;
            float there[3], half[3], scale = sx_carry(i, there, half);
            n += snprintf(t + n, sizeof t - (size_t)n, "[%d,%d z%.0f>%.0f>%.0f s%.0f n%u%s]", (int16_t)(c->w[c->at[k]] & 0xFFFFu), (int16_t)(c->w[c->at[k]] >> 16),
                          sx_p0->vertex[i].p[2], half[2], there[2], scale, sx_p0->batch[g].count, sx_back[i] ? " paired" : "");
        }
        if (x < l) l = x;
        if (x > r) r = x;
        if (y < u) u = y;
        if (y > d) d = y;
    }
    int l2 = 9999, r2 = -9999, u2 = 9999, d2 = -9999;
    for (uint32_t k = 0; k < c->corners; ++k) {
        const int x = (int16_t)(c->w[c->at[k]] & 0xFFFFu), y = (int16_t)(c->w[c->at[k]] >> 16);
        if (x < l2) l2 = x;
        if (x > r2) r2 = x;
        if (y < u2) u2 = y;
        if (y > d2) d2 = y;
    }
    if ((l <= spy[1] && r >= spy[1] && u <= spy[2] && d >= spy[2]) || (l2 <= spy[1] && r2 >= spy[1] && u2 <= spy[2] && d2 >= spy[2])) tp_log(TPL_SIXTY, "spy %u %s %u: %02X%s", (unsigned)sx_p1->serial, what, at, w[0] >> 24, t);
}
/* and what became of each polygon the older picture had there */
static void sx_spy_old(const char *why, uint32_t at, const PsxMotionCommand *c) {
    if (spy[0] < 0) { const char *e = getenv("TP_SIXTY_SPY"); if (!e || sscanf(e, "%d,%d,%d,%d", spy, spy + 1, spy + 2, &spy_near) < 3) spy[0] = 0; }
    if (!spy[0] || (int)sx_p1->serial != spy[0]) return;
    char t[900]; int n = 0, l = 9999, r = -9999, u = 9999, d = -9999;
    for (uint32_t k = 0; k < c->corners; ++k) {
        const int x = (int16_t)(c->w[c->at[k]] & 0xFFFFu), y = (int16_t)(c->w[c->at[k]] >> 16);
        const uint32_t i = sx_own(sx_p0, c->tag[k]);
        sx_point o;
        sx_corner(1, c->tag[k], &o, 0);
        n += snprintf(t + n, sizeof t - (size_t)n, " %d,%d%s>%.0f,%.0f>%.0f,%.0f(z%.0f own%.0f%s%s)", x, y, c->tag[k] & PSX_MOTION_BLENDED ? "b" : "", o.at[2][0], o.at[2][1], o.at[1][0], o.at[1][1],
                      o.p[2], sx_p0->vertex[i].p[2], o.behind ? " behind" : "", o.gone ? " gone" : "");
        float w0[3], w1[3];
        sx_world(sx_p0, i, &sx_c0, w0);
        n += snprintf(t + n, sizeof t - (size_t)n, " world %.2f,%.2f,%.2f half %.3f,%.3f,%.3f own %.3f,%.3f,%.3f h%u of %.2f,%.2f", w0[0], w0[1], w0[2], o.p[0], o.p[1], o.p[2], o.q[0], o.q[1], o.q[2],
                      sx_p0->batch[sx_p0->vertex[i].batch].h, sx_p0->batch[sx_p0->vertex[i].batch].ofx / 65536.0, sx_p0->batch[sx_p0->vertex[i].batch].ofy / 65536.0);
        if (sx_back[i]) {
            const uint32_t j = sx_back[i] - 1u;
            sx_world(sx_p1, j, &sx_c1, w1);
            n += snprintf(t + n, sizeof t - (size_t)n, " twin %.2f,%.2f,%.2f k%u", w1[0], w1[1], w1[2], sx_kind[sx_p1->vertex[j].batch]);
        }
        const int hx = (int)o.at[2][0], hy = (int)o.at[2][1];           /* where it would be halfway */
        if (hx < l) l = hx;
        if (hx > r) r = hx;
        if (hy < u) u = hy;
        if (hy > d) d = hy;
    }
    if (at == 0) tp_log(TPL_SIXTY, "spy cameras %.3f %.3f %.3f, %.3f %.3f %.3f, between %.3f %.3f %.3f", sx_c0.c[0], sx_c0.c[1], sx_c0.c[2], sx_c1.c[0], sx_c1.c[1], sx_c1.c[2], sx_cm.c[0], sx_cm.c[1], sx_cm.c[2]);
    if (l <= spy[1] && r >= spy[1] && u <= spy[2] && d >= spy[2]) tp_log(TPL_SIXTY, "spy old %s %u:%s", why, at, t);
}
static void sx_spy_bare(uint32_t at, const PsxMotionCommand *c) {
    if (!spy[0] || (int)sx_p1->serial != spy[0]) return;
    tp_log(TPL_SIXTY, "spy old without a vertex %u: %02X %08X %08X %08X", at, c->w[0] >> 24, c->w[c->at[0]], c->w[c->at[1]], c->corners > 2 ? c->w[c->at[2]] : 0u);
}
#else
#define sx_spy_bare(at, c) ((void)0)
#define sx_spy(what, at, w, c) ((void)0)
#define sx_spy_old(why, at, c) ((void)0)
#endif
/* ---- the drawing area: the newer picture's commands, moved to where the older one is ---- */
typedef struct { int32_t l, t, r, b, ox, oy, side; int have; } sx_area;    /* side: seen beside it in widescreen */

static void sx_read_area(const PsxMotionPicture *p, sx_area *a) {
    a->have = 0;
    a->side = psx_motion_margin();
    for (uint32_t i = 0; i < p->commands && a->have != 7; ++i) {
        const uint32_t w = p->command[i].w[0], op = w >> 24;
        if (op == 0xE3u && !(a->have & 1)) { a->l = (int32_t)(w & 0x3FFu); a->t = (int32_t)((w >> 10) & 0x3FFu); a->have |= 1; }
        if (op == 0xE4u && !(a->have & 2)) { a->r = (int32_t)(w & 0x3FFu); a->b = (int32_t)((w >> 10) & 0x3FFu); a->have |= 2; }
        if (op == 0xE5u && !(a->have & 4)) {
            a->ox = (int32_t)(w << 21) >> 21;
            a->oy = (int32_t)(w << 10) >> 21;
            a->have |= 4;
        }
    }
}

/* A bit for each side of the screen a corner is past */
static uint32_t sx_outside(const sx_area *a, const float *at) {
    return (at[0] < (float)(a->l - a->ox - a->side) ? 1u : 0u) | (at[0] > (float)(a->r - a->ox + a->side) ? 2u : 0u) |
           (at[1] < (float)(a->t - a->oy) ? 4u : 0u) | (at[1] > (float)(a->b - a->oy) ? 8u : 0u);
}

/* Which way a polygon faces in one of the three: 1, -1, or 0 for edge on or of two minds. The game draws one whose
 * first or second half faces the camera. */
static int sx_faces(const sx_point *o, int which, uint32_t corners) {
    int up = 0, down = 0;
    for (uint32_t t = 0; t + 3u <= corners; ++t) {
        const float *a = o[t].at[which], *b = o[t ? 3 : 1].at[which], *c = o[2].at[which];
        const float d = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
        if (d > 0.0f) ++up; else if (d < 0.0f) ++down;
    }
    return up && !down ? 1 : down && !up ? -1 : 0;
}

/* Seen from the edge: nowhere thicker than about a pixel. The game closes the seams between a large piece and the small ones
 * beside it with such slivers; which way one faces is down to rounding, and left out it is a black line on the ground */
static int sx_thin(const sx_point *o, int which, uint32_t corners) {
    for (uint32_t t = 0; t + 3u <= corners; ++t) {
        const float *v[3] = { o[t].at[which], o[t ? 3 : 1].at[which], o[2].at[which] };
        const float d = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1]);
        float side = 0.0f;
        for (int k = 0; k < 3; ++k) {
            const float dx = v[k][0] - v[(k + 1) % 3][0], dy = v[k][1] - v[(k + 1) % 3][1];
            if (dx * dx + dy * dy > side) side = dx * dx + dy * dy;
        }
        if (d * d > 1.5f * 1.5f * side) return 0;       /* d is the longest side times the height over it */
    }
    return 1;
}

/* Does one that its own picture shows face away in the extra one? With exact places that is known even of one seen from the edge. older: whose
 * command c it is. thin: with exact places, the halves of it that are not to be drawn although the rest is */
static int64_t sx_double_area(const sx_point *a, const sx_point *b, const sx_point *c, int there) {
    int64_t p[3][2];
    for (int k = 0; k < 2; ++k) { p[0][k] = a->from[k]; p[1][k] = b->from[k]; p[2][k] = c->from[k]; }
    if (there) for (int k = 0; k < 2; ++k) { p[0][k] += a->by[k]; p[1][k] += b->by[k]; p[2][k] += c->by[k]; }
    return (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]);
}

static int sx_turned_away(int older, const PsxMotionCommand *c, const sx_point *o, uint16_t *thin) {
    static const uint8_t half[2][3] = { { 0, 1, 2 }, { 2, 1, 3 } };
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    int all = sx_fine;
    uint32_t away = 0;
    if (thin) *thin = 0;
    for (uint32_t k = 0; k < c->corners; ++k) all &= o[k].fine;
    if (!all) return sx_faces(o, 0, c->corners) * sx_faces(o, 2, c->corners) < 0 && !sx_thin(o, 2, c->corners);
    for (uint32_t t = 0; t + 3u <= c->corners; ++t) {
        const sx_point *a = &o[half[t][0]], *b = &o[half[t][1]], *d = &o[half[t][2]];
        if (sx_double_area(a, b, d, 0) < 0 && !(p->exact[c - p->command].left_out >> t & 1u)) continue;       /* its own picture shows it from behind too */
        const double area = (double)sx_double_area(a, b, d, 1) / 4294967296.0;
        if (area >= 0.0) continue;
        away |= 1u << t;
        double side = 0.0;                              /* the longest, squared: is it thinner than a pixel? */
        const sx_point *v[4] = { a, b, d, a };
        for (int k = 0; k < 3; ++k) {
            const double x = (double)v[k]->at[2][0] - v[k + 1]->at[2][0], y = (double)v[k]->at[2][1] - v[k + 1]->at[2][1];
            if (x * x + y * y > side) side = x * x + y * y;
        }
        if (thin && area * area < side) *thin |= (uint16_t)(1u << t);
    }
    return away == (c->corners == 4u ? 3u : 1u);
}

/* The GPU leaves out a polygon more than 1023 wide or 511 high */
static int sx_too_big(const PsxMotionCommand *c, const uint32_t *w) {
    int32_t l = 9999, r = -9999, t = 9999, b = -9999;
    for (uint32_t k = 0; k < c->corners; ++k) {
        const int32_t x = (int16_t)(w[c->at[k]] & 0xFFFFu), y = (int16_t)(w[c->at[k]] >> 16);
        if (x < l) l = x;
        if (x > r) r = x;
        if (y < t) t = y;
        if (y > b) b = y;
    }
    return r - l > 1023 || b - t > 511;
}

/* Such a polygon: cut a little outside the screen's edges, its colours and texture places in proportion, as triangles */
typedef struct { float p[3], c[5]; int own; } sx_cutting;                   /* c: r g b, u v; own: 1 + the corner it is, 0: a new one */

/* turn: which way round it goes on screen (0: not on screen yet). A new corner is put on a whole pixel on the outer side of
 * its edge: the piece beside it has that edge uncut, and inside of it there would be a slit between the two. */
static int sx_cut(const sx_cutting *in, int n, const float *side, float turn, sx_cutting *out) {
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const sx_cutting *a = &in[i], *b = &in[(i + 1) % n];
        const float da = side[0] * a->p[0] + side[1] * a->p[1] + side[2] * a->p[2] + side[3],
                    db = side[0] * b->p[0] + side[1] * b->p[1] + side[2] * b->p[2] + side[3];
        if (da >= 0.0f) out[m++] = *a;
        if ((da >= 0.0f) != (db >= 0.0f)) {
            const float t = da / (da - db);
            for (int k = 0; k < 3; ++k) out[m].p[k] = a->p[k] + (b->p[k] - a->p[k]) * t;
            for (int k = 0; k < 5; ++k) out[m].c[k] = a->c[k] + (b->c[k] - a->c[k]) * t;
            out[m].own = 0;
            if (turn != 0.0f) {
                const int along = side[0] != 0.0f;      /* cut at the left or right: up or down is free */
                const float out_of = (along ? a->p[0] - b->p[0] : b->p[1] - a->p[1]) * turn, v = out[m].p[along];
                out[m].p[along] = fabsf(v - floorf(v + 0.5f)) < 0.01f ? floorf(v + 0.5f) : out_of > 0.0f ? ceilf(v) : floorf(v);
                out[m].p[!along] = floorf(out[m].p[!along] + 0.5f);
            }
            ++m;
        }
    }
    return m;
}

/* Has the camera gone through it, from its own picture to the extra one? By the places in front of the camera: on screen
 * a corner near the camera is cut off at 1023, and a piece split off beside it can face the wrong way */
static int sx_passed(const sx_point *o, uint32_t corners) {
    int same = 0, other = 0;
    for (uint32_t t = 0; t + 3u <= corners; ++t) {
        float d[2];
        for (int j = 0; j < 2; ++j) {
            const float *a = j ? o[t].q : o[t].p, *b = j ? o[t ? 3 : 1].q : o[t ? 3 : 1].p, *c = j ? o[2].q : o[2].p;
            d[j] = a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
        }
        if (d[0] * d[1] < 0.0f) ++other; else ++same;
    }
    return other && !same;
}

/* ---- how near things are, on a coarse grid, in each of the three pictures: where the camera goes through a wall or a railing,
 * halfway may show what neither of the game's own pictures does ---- */
#define SX_ACROSS 40
#define SX_DOWN   15
#define SX_FAR    1e6f                                  /* the sky */
#define SX_NONE   2e6f                                  /* nothing at all */
#define SX_CLOSE  200.0f                                /* nearer than that all is right beside the camera: as near as each other */
static float sx_deep[3][SX_ACROSS * SX_DOWN];           /* the older picture's, the newer one's (they take turns), the extra one's */
static uint32_t sx_deep_of[2];                          /* 1 + the picture each of the first two is of */
static uint16_t sx_deep_run[2][SX_ACROSS * SX_DOWN];    /* which of its batches is seen there (whether that is the sky shows only with the picture after it) */
#define SX_ROWS 120                                     /* down the screen's left and right edge the check is this fine: every */
static uint8_t sx_edge[3][2][SX_ROWS];                  /* second line. There a piece of the sky can be missing that neither needed */

/* The rows where a triangle crosses the grid's column e */
static void sx_cover_side(uint8_t *rows, const float *x, const float *y, float e) {
    float u = 1e9f, d = -1e9f;
    for (int k = 0; k < 3; ++k) {
        const int n = k == 2 ? 0 : k + 1;
        if ((x[k] < e && x[n] < e) || (x[k] > e && x[n] > e)) continue;
        const float a = x[k] == x[n] ? y[k] : y[k] + (y[n] - y[k]) * (e - x[k]) / (x[n] - x[k]), b = x[k] == x[n] ? y[n] : a;
        u = fminf(u, fminf(a, b)); d = fmaxf(d, fmaxf(a, b));
    }
    const float step = (float)(SX_ROWS - 1) / (float)(SX_DOWN - 1);
    const int from = u > 0.0f ? (int)ceilf(u * step) : 0, to = d < (float)(SX_DOWN - 1) ? (int)floorf(d * step) : SX_ROWS - 1;
    if (from <= to) memset(rows + from, 1, (size_t)(to - from + 1));
}

/* One triangle, over what was drawn before it: x, y on screen, z in front of the camera; run, b: its batch, kept too */
static void sx_cover(float *g, uint16_t *run, uint32_t b, const sx_area *a, const float *p0, const float *p1, const float *p2, float z0, float z1, float z2) {
    const float left = (float)(a->l - a->ox - a->side), top = (float)(a->t - a->oy);
    const float wide = (float)(SX_ACROSS - 1) / (float)(a->r - a->l + 2 * a->side), high = (float)(SX_DOWN - 1) / (float)(a->b - a->t);
    const float x[3] = { (p0[0] - left) * wide, (p1[0] - left) * wide, (p2[0] - left) * wide };       /* the first and the last */
    const float y[3] = { (p0[1] - top) * high, (p1[1] - top) * high, (p2[1] - top) * high };          /* point lie on the edges */
    const float l = fminf(x[0], fminf(x[1], x[2])), r = fmaxf(x[0], fmaxf(x[1], x[2])), u = fminf(y[0], fminf(y[1], y[2])), d = fmaxf(y[0], fmaxf(y[1], y[2]));
    if (r < 0.0f || d < 0.0f || l > (float)(SX_ACROSS - 1) || u > (float)(SX_DOWN - 1)) return;
    uint8_t (*const side)[SX_ROWS] = sx_edge[g == sx_deep[0] ? 0 : g == sx_deep[1] ? 1 : 2];
    if (l <= 0.0f) sx_cover_side(side[0], x, y, 0.0f);
    if (r >= (float)(SX_ACROSS - 1)) sx_cover_side(side[1], x, y, (float)(SX_ACROSS - 1));
    const int i0 = l > 0.0f ? (int)ceilf(l) : 0, i1 = r < (float)(SX_ACROSS - 1) ? (int)r : SX_ACROSS - 1;
    const int j0 = u > 0.0f ? (int)ceilf(u) : 0, j1 = d < (float)(SX_DOWN - 1) ? (int)d : SX_DOWN - 1;
    if (i0 > i1 || j0 > j1) return;                     /* most: between the grid's points */
    const float all = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (all == 0.0f) return;
    const float n0 = 1.0f / fmaxf(z0, 1.0f), n1 = 1.0f / fmaxf(z1, 1.0f), n2 = 1.0f / fmaxf(z2, 1.0f);
    for (int j = j0; j <= j1; ++j) for (int i = i0; i <= i1; ++i) {
        const float e1 = (((float)i - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * ((float)j - y[0])) / all;
        const float e2 = ((x[1] - x[0]) * ((float)j - y[0]) - ((float)i - x[0]) * (y[1] - y[0])) / all;
        if (e1 < 0.0f || e2 < 0.0f || e1 + e2 > 1.0f) continue;
        g[j * SX_ACROSS + i] = 1.0f / (n0 * (1.0f - e1 - e2) + n1 * e1 + n2 * e2);
        if (run) run[j * SX_ACROSS + i] = (uint16_t)b;
    }
}

/* Is that run the sky? It keeps its numbers while the camera moves on: it goes along with it */
static int sx_is_sky(int older, uint32_t b) {
    return older ? sx_scale0[b] != 0.0f && sx_mate0[b] != 0u : sx_scale1[b] != 0.0f && sx_kind[b] == SX_FOUND && sx_mate1[b] != 0u;
}

/* A corner's depth; nearer than half the view distance the GTE draws a corner as if it were there */
static float sx_depth(int older, uint32_t v, float z) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    const uint32_t b = p->vertex[v].batch;
    const float scale = (older ? sx_scale0 : sx_scale1)[b];
    return fmaxf(z, 0.5f * (float)p->batch[b].h / (scale == 0.0f ? 1.0f : scale * ((older ? sx_near0 : sx_near1)[v] ? 32.0f : 1.0f)));
}

/* One of the game's own pictures */
static void sx_cover_own(int older, float *g, const sx_area *a) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    const float *scale = older ? sx_scale0 : sx_scale1;
    for (int i = 0; i < SX_ACROSS * SX_DOWN; ++i) g[i] = SX_NONE;
    memset(sx_edge[g == sx_deep[1]], 0, sizeof sx_edge[0]);
    for (uint32_t i = 0; i < p->commands; ++i) {
        const PsxMotionCommand *c = &p->command[i];
        float at[4][2], z[4];
        uint32_t k = 0, run = 0;
        if ((c->w[0] >> 29) != 1u || ((c->w[0] >> 25) & 1u)) continue;       /* solid polygons */
        for (; k < c->corners && c->tag[k]; ++k) {
            const uint32_t v = sx_own(p, c->tag[k]), b = p->vertex[v].batch, w = c->w[c->at[k]];
            run = b;
            at[k][0] = (float)(int16_t)(w & 0xFFFFu);
            at[k][1] = (float)(int16_t)(w >> 16);
            z[k] = sx_depth(older, v, p->vertex[v].p[2] / (scale[b] != 0.0f ? scale[b] * ((older ? sx_near0 : sx_near1)[v] ? 32.0f : 1.0f) : 1.0f));
        }
        if (k < c->corners) continue;                   /* flat things: the same place in all three */
        sx_cover(g, sx_deep_run[g == sx_deep[1]], run, a, at[0], at[1], at[2], z[0], z[1], z[2]);
        if (k == 4u) sx_cover(g, sx_deep_run[g == sx_deep[1]], run, a, at[1], at[3], at[2], z[1], z[3], z[2]);
    }
}

/* A polygon of the extra picture with all of its corners in front of the camera */
static void sx_cover_extra(int older, const PsxMotionCommand *c, const uint32_t *w, const sx_point *o, const sx_area *a) {
    float at[4][2], z[4];
    if ((c->w[0] >> 25) & 1u) return;
    for (uint32_t k = 0; k < c->corners; ++k) {
        at[k][0] = (float)(int16_t)(w[c->at[k]] & 0xFFFFu);
        at[k][1] = (float)(int16_t)(w[c->at[k]] >> 16);
        const uint32_t v = sx_own(older ? sx_p0 : sx_p1, c->tag[k]);
        z[k] = sx_is_sky(older, (older ? sx_p0 : sx_p1)->vertex[v].batch) ? SX_FAR : sx_depth(older, v, o[k].p[2]);
    }
    sx_cover(sx_deep[2], NULL, 0u, a, at[0], at[1], at[2], z[0], z[1], z[2]);
    if (c->corners == 4u) sx_cover(sx_deep[2], NULL, 0u, a, at[1], at[3], at[2], z[1], z[3], z[2]);
}

/* Is that row of an edge, and the one after it, empty in the extra picture only? */
static int sx_notch(int right, int row) {
    for (int k = row; k < row + 2; ++k) if (k >= SX_ROWS || sx_edge[2][right][k] || !sx_edge[0][right][k] || !sx_edge[1][right][k]) return 0;
    return 1;
}

/* Does the extra picture show, over much of the screen, something far nearer than both of the game's own, or far emptier, or the
 * sky where both have something solid? hole: how much of it shows nothing at all where both have something */
static int sx_flashes(const sx_area *a, uint32_t *hole, int kept) {
    uint32_t nearer = 0, emptier = 0, bare = 0;
    *hole = 0;
    const uint32_t cells = SX_ACROSS * SX_DOWN;
    const uint32_t at0 = sx_p0->serial & 1u, at1 = sx_p1->serial & 1u;
    static float older[SX_ACROSS * SX_DOWN], newer[SX_ACROSS * SX_DOWN];
    if (sx_deep_of[at0] != sx_p0->serial + 1u) sx_cover_own(1, sx_deep[at0], a);
    if (!kept) sx_cover_own(0, sx_deep[at1], a);
    sx_deep_of[at0] = sx_p0->serial + 1u;
    sx_deep_of[at1] = sx_p1->serial + 1u;
    if (!kept) for (uint32_t i = 0; i < cells; ++i) {   /* what is the sky, by the same rule for all three */
        older[i] = sx_deep[at0][i] == SX_NONE || !sx_is_sky(1, sx_deep_run[at0][i]) ? sx_deep[at0][i] : SX_FAR;
        newer[i] = sx_deep[at1][i] == SX_NONE || !sx_is_sky(0, sx_deep_run[at1][i]) ? sx_deep[at1][i] : SX_FAR;
    }
    for (uint32_t i = 0; i < cells; ++i) {
        const float z = fmaxf(sx_deep[2][i], SX_CLOSE), z0 = fmaxf(older[i], SX_CLOSE), z1 = fmaxf(newer[i], SX_CLOSE);
        nearer += z * 2.0f < z0 && z * 2.0f < z1;
        emptier += z > z0 * 2.0f && z > z1 * 2.0f;
        if (older[i] == SX_NONE || newer[i] == SX_NONE) continue;
        *hole += z == SX_NONE;
        bare += z == SX_FAR && older[i] < SX_FAR && newer[i] < SX_FAR;
    }
    for (int k = 0; k < 2 * SX_ROWS; ++k) *hole += (uint32_t)sx_notch(k & 1, k >> 1);
    if (sx_grid_log && (nearer * 33u > cells || emptier * 33u > cells || bare > 3u || *hole))
        tp_log(TPL_SIXTY, "picture %u: %.1f%% of the screen nearer than in both, %.1f%% emptier, %.1f%% sky, %.1f%% nothing", sx_p1->serial, 100.0f * (float)nearer / (float)cells,
               100.0f * (float)emptier / (float)cells, 100.0f * (float)bare / (float)cells, 100.0f * (float)*hole / (float)cells);
#ifdef SX_SPY                                           /* research (TP_SIXTY_GRID=n): the first n pictures with that much sky or nothing, drawn in letters */
    static int grids;
    if (getenv("TP_SIXTY_GRID") && grids < atoi(getenv("TP_SIXTY_GRID")) && (bare > 3u || *hole || nearer * 5u > cells || emptier * 5u > cells)) {
        ++grids;
        for (int j = 0; j < SX_DOWN; ++j) {
            char s[3 * (SX_ACROSS + 2) + 1];
            int n = 0;
            for (int g = 0; g < 3; ++g) {
                const float *z = (g == 0 ? older : g == 1 ? sx_deep[2] : newer) + j * SX_ACROSS;
                for (int i = 0; i < SX_ACROSS; ++i) s[n++] = z[i] == SX_NONE ? ' ' : z[i] >= SX_FAR ? '~' : (char)('a' + (int)fminf(25.0f, fmaxf(0.0f, 2.0f * log2f(fmaxf(z[i], 1.0f) / 16.0f))));
                s[n++] = '|'; s[n++] = ' ';
            }
            s[n] = 0;
            tp_log(TPL_SIXTY, "grid %u: %s", sx_p1->serial, s);
        }
    }
#endif
    return nearer * 5u > cells || emptier * 5u > cells || bare * 66u > cells;
}

#define SX_NEAR 8.0f                                    /* as near as the game itself draws the scenery right */

/* moved: its corners on screen; with o, their places in front of the camera, it is cut at SX_NEAR first (a corner the GTE can
 * still place stays where the pieces beside it have it) */
static void sx_draw_cut(int older, const PsxMotionCommand *c, const uint32_t *moved, const sx_point *o, const sx_area *a) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    const int sky = o && sx_is_sky(older, p->vertex[sx_own(p, c->tag[0])].batch);
    const uint32_t op = c->w[0] >> 24, gouraud = (op >> 4) & 1u, textured = (op >> 2) & 1u, step = 1u + gouraud + textured;
    const float side[4][4] = { { 1.0f, 0.0f, 0.0f, (float)(a->ox - a->l + a->side + 8) }, { -1.0f, 0.0f, 0.0f, (float)(a->r - a->ox + a->side + 8) },
                               { 0.0f, 1.0f, 0.0f, (float)(a->oy - a->t + 8) }, { 0.0f, -1.0f, 0.0f, (float)(a->b - a->oy + 8) } };
    const float near_side[4] = { 0.0f, 0.0f, 1.0f, -SX_NEAR };
    sx_cutting all[4], v[2][12];
    for (uint32_t k = 0; k < c->corners; ++k) {
        const uint32_t rgb = c->w[gouraud ? k * step : 0u], uv = textured ? c->w[c->at[k] + 1u] : 0u, at = moved[c->at[k]];
        if (o) memcpy(all[k].p, o[k].p, sizeof all[k].p);
        else { all[k].p[0] = (float)(int16_t)(at & 0xFFFFu); all[k].p[1] = (float)(int16_t)(at >> 16); all[k].p[2] = 0.0f; }
        all[k].own = (int)k + 1;
        for (int j = 0; j < 3; ++j) all[k].c[j] = (float)((rgb >> (8 * j)) & 0xFFu);
        all[k].c[3] = (float)(uv & 0xFFu);
        all[k].c[4] = (float)((uv >> 8) & 0xFFu);
    }
    for (uint32_t t = 0; t + 3u <= c->corners; ++t) {
        int n = 3;
        v[0][0] = all[t]; v[0][1] = all[t ? 3 : 1]; v[0][2] = all[2];
        if (o) {
            n = sx_cut(v[0], n, near_side, 0.0f, v[1]);
            for (int k = 0; k < n; ++k) {
                if (!(v[1][k].p[2] > 0.0f && v[1][k].p[2] < 1e9f)) { n = 0; break; }
                const float q = (float)o[0].b->h / v[1][k].p[2];
                v[0][k] = v[1][k];
                v[0][k].p[0] = floorf((float)o[0].b->ofx / 65536.0f + v[1][k].p[0] * q);
                v[0][k].p[1] = floorf((float)o[0].b->ofy / 65536.0f + v[1][k].p[1] * q);
                v[0][k].p[2] = 1.0f / (sky ? SX_FAR : v[1][k].p[2]);         /* over the screen that is what changes evenly */
                if (!v[1][k].own || v[1][k].p[2] * 2.0f <= (float)o[0].b->h) continue;
                const uint32_t at = moved[c->at[v[1][k].own - 1]];
                v[0][k].p[0] = (float)(int16_t)(at & 0xFFFFu);
                v[0][k].p[1] = (float)(int16_t)(at >> 16);
            }
        }
        float turn = 0.0f;
        for (int i = 2; i < n; ++i) turn += (v[0][i - 1].p[0] - v[0][0].p[0]) * (v[0][i].p[1] - v[0][0].p[1]) - (v[0][i].p[0] - v[0][0].p[0]) * (v[0][i - 1].p[1] - v[0][0].p[1]);
        turn = turn < 0.0f ? -1.0f : 1.0f;
        for (int k = 0; k < 4 && n; ++k) n = sx_cut(v[k & 1], n, side[k], turn, v[(k + 1) & 1]);
        for (int i = 2; i < n; ++i) {
            const sx_cutting *f[3] = { &v[0][0], &v[0][i - 1], &v[0][i] };
            if (o && !(op & 2u)) sx_cover(sx_deep[2], NULL, 0u, a, f[0]->p, f[1]->p, f[2]->p, 1.0f / f[0]->p[2], 1.0f / f[1]->p[2], 1.0f / f[2]->p[2]);
            uint32_t w[12], m = 0;
            for (uint32_t k = 0; k < 3u; ++k) {
                uint32_t e[5];
                for (int j = 0; j < 5; ++j) { const float q = f[k]->c[j] + 0.5f; e[j] = q > 0.0f ? q < 255.0f ? (uint32_t)q : 255u : 0u; }
                if (!k) w[m++] = ((op & ~8u) << 24) | (gouraud ? e[0] | e[1] << 8 | e[2] << 16 : c->w[0] & 0xFFFFFFu);
                else if (gouraud) w[m++] = e[0] | e[1] << 8 | e[2] << 16;
                w[m++] = sx_word(sx_clamp(sx_int(floorf(f[k]->p[0] + 0.5f))), sx_clamp(sx_int(floorf(f[k]->p[1] + 0.5f))));
                if (textured) w[m++] = e[3] | e[4] << 8 | (k < 2u ? c->w[c->at[k] + 1u] & 0xFFFF0000u : 0u);
            }
            psx_motion_draw(w, (int)m, 0xFFFFFFFFu);
        }
    }
}

/* The same with exact corners: nothing is rounded, so the pieces meet as the whole ones do. A texture is cut by depth, the way the wobble
 * fix lays it on. near_too: some of it is behind the camera */
typedef struct { double x, y, q; float p[3], c[5]; int own; } sx_piece;     /* on screen, 1 / depth; in front of the camera; c: r g b, u v */

static int sx_cut_fine(const sx_piece *in, int n, const double *side, sx_piece *out) {
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const sx_piece *a = &in[i], *b = &in[(i + 1) % n];
        const double da = side[0] * a->x + side[1] * a->y + side[2], db = side[0] * b->x + side[1] * b->y + side[2];
        if (da >= 0.0) out[m++] = *a;
        if ((da >= 0.0) == (db >= 0.0)) continue;
        const double t = da / (da - db), q = a->q + (b->q - a->q) * t;
        sx_piece *o = &out[m++];
        o->x = a->x + (b->x - a->x) * t;
        o->y = a->y + (b->y - a->y) * t;
        o->q = q;
        o->own = 0;
        for (int k = 0; k < 5; ++k)
            o->c[k] = (float)(k < 3 || !(q > 0.0) ? a->c[k] + (b->c[k] - a->c[k]) * t : (a->c[k] * a->q * (1.0 - t) + b->c[k] * b->q * t) / q);
    }
    return m;
}

static void sx_draw_cut_fine(int older, const PsxMotionCommand *c, const uint32_t *moved, const PsxMotionExact *e, const sx_point *o, const sx_area *a, int near_too) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    const int sky = sx_is_sky(older, p->vertex[sx_own(p, c->tag[0])].batch);
    const uint32_t op = c->w[0] >> 24, gouraud = (op >> 4) & 1u, textured = (op >> 2) & 1u, step = 1u + gouraud + textured;
    const double side[4][3] = { { 1.0, 0.0, a->ox - a->l + a->side + 8 }, { -1.0, 0.0, a->r - a->ox + a->side + 8 }, { 0.0, 1.0, a->oy - a->t + 8 }, { 0.0, -1.0, a->b - a->oy + 8 } };
    static const uint8_t at3[3][4] = { { 1, 2, 3 }, { 1, 3, 5 }, { 1, 4, 7 } };
    sx_piece all[4], v[2][12];
    int deep = 1;
    for (uint32_t k = 0; k < c->corners; ++k) {
        const uint32_t rgb = c->w[gouraud ? k * step : 0u], uv = textured ? c->w[c->at[k] + 1u] : 0u, at = moved[c->at[k]];
        const int known = e->known >> k & 1u;
        memcpy(all[k].p, o[k].p, sizeof all[k].p);
        all[k].x = known ? e->at[k][0] / 65536.0 : (double)(int16_t)(at & 0xFFFFu);
        all[k].y = known ? e->at[k][1] / 65536.0 : (double)(int16_t)(at >> 16);
        all[k].q = o[k].p[2] > 0.0f ? 1.0 / (double)o[k].p[2] : 0.0;
        deep &= all[k].q > 0.0;
        all[k].own = (int)k + 1;
        for (int j = 0; j < 3; ++j) all[k].c[j] = (float)((rgb >> (8 * j)) & 0xFFu);
        all[k].c[3] = (float)(uv & 0xFFu);
        all[k].c[4] = (float)((uv >> 8) & 0xFFu);
    }
    if (!near_too && !deep) for (uint32_t k = 0; k < c->corners; ++k) all[k].q = 0.0;
    for (uint32_t t = 0; t + 3u <= c->corners; ++t) {
        int n = 3;
        v[0][0] = all[t]; v[0][1] = all[t ? 3 : 1]; v[0][2] = all[2];
        if (near_too) {
            int m = 0;
            for (int i = 0; i < n; ++i) {               /* at SX_NEAR, in front of the camera */
                const sx_piece *f = &v[0][i], *g = &v[0][(i + 1) % n];
                const float df = f->p[2] - SX_NEAR, dg = g->p[2] - SX_NEAR;
                if (df >= 0.0f) v[1][m++] = *f;
                if ((df >= 0.0f) == (dg >= 0.0f)) continue;
                const float u = df / (df - dg);
                sx_piece *h = &v[1][m++];
                for (int k = 0; k < 3; ++k) h->p[k] = f->p[k] + (g->p[k] - f->p[k]) * u;
                for (int k = 0; k < 5; ++k) h->c[k] = f->c[k] + (g->c[k] - f->c[k]) * u;
                h->own = 0;
            }
            n = m;
            for (int k = 0; k < n; ++k) {
                sx_piece *h = &v[0][k];
                *h = v[1][k];
                if (!(h->p[2] > 0.0f && h->p[2] < 1e9f)) { n = 0; break; }
                h->q = 1.0 / (double)h->p[2];
                if (h->own && h->p[2] * 2.0f > (float)o[0].b->h) continue;       /* a corner the GTE can still place: where the pieces beside it have it */
                h->x = (double)o[0].b->ofx / 65536.0 + (double)h->p[0] * (double)o[0].b->h * h->q;
                h->y = (double)o[0].b->ofy / 65536.0 + (double)h->p[1] * (double)o[0].b->h * h->q;
            }
        }
        for (int k = 0; k < 4 && n; ++k) n = sx_cut_fine(v[k & 1], n, side[k], v[(k + 1) & 1]);
        for (int i = 2; i < n; ++i) {
            const sx_piece *f[3] = { &v[0][0], &v[0][i - 1], &v[0][i] };
            uint32_t w[12], m = 0;
            PsxMotionExact x = { .known = 7u };
            float on[3][2];
            for (uint32_t k = 0; k < 3u; ++k) {
                uint32_t d[5];
                for (int j = 0; j < 5; ++j) { const float q = f[k]->c[j] + 0.5f; d[j] = q > 0.0f ? q < 255.0f ? (uint32_t)q : 255u : 0u; }
                if (!k) w[m++] = ((op & ~8u) << 24) | (gouraud ? d[0] | d[1] << 8 | d[2] << 16 : c->w[0] & 0xFFFFFFu);
                else if (gouraud) w[m++] = d[0] | d[1] << 8 | d[2] << 16;
                x.at[k][0] = sx_fixed(f[k]->x); x.at[k][1] = sx_fixed(f[k]->y);
                x.depth[k] = f[k]->q > 0.0 ? (float)(1.0 / f[k]->q) : 0.0f;
                on[k][0] = (float)f[k]->x; on[k][1] = (float)f[k]->y;
                w[m++] = sx_word(sx_clamp(x.at[k][0] >> 16), sx_clamp(x.at[k][1] >> 16));
                if (textured) w[m++] = d[3] | d[4] << 8 | (k < 2u ? c->w[c->at[k] + 1u] & 0xFFFF0000u : 0u);
            }
            if (near_too && !(op & 2u)) sx_cover(sx_deep[2], NULL, 0u, a, on[0], on[1], on[2], sky ? SX_FAR : x.depth[0], sky ? SX_FAR : x.depth[1], sky ? SX_FAR : x.depth[2]);
            psx_motion_draw_exact(w, (int)m, 0xFFFFFFFFu, at3[gouraud + textured], 3u, &x);
        }
    }
}

/* One that the camera passes on the way: what is left of it in front, if anything */
static void sx_draw_near(int older, const PsxMotionCommand *c, const uint32_t *moved, const PsxMotionExact *exact, const sx_point *o, const sx_area *a, int there) {
    if (there && exact) sx_draw_cut_fine(older, c, moved, exact, o, a, 1); else if (there) sx_draw_cut(older, c, moved, o, a);
    ++sx_behind;
}

static uint32_t sx_class(const PsxMotionCommand *c);
static int sx_paint(const PsxMotionCommand *c, uint32_t *w, uint32_t bgr);

/* ---- the seams: the level is large pieces far off and small ones near by, and where they meet, a corner of a small one lies
 * exactly in the middle of a large one's edge. On whole pixels it may lie beside that line, and a dark slit opens. The game
 * closes it with a sliver in the pictures that have one; the extra picture rounds its own way, so it has slits of its own ---- */
#define SX_MARKS 16384u
typedef struct { int32_t w[3]; uint32_t was, is, round; int32_t at[2]; } sx_mark;     /* a corner of the scenery: in the world (1/256), its words in the newer and in the extra picture, there exactly */
static sx_mark sx_marks[SX_MARKS];                                          /* by their place in the world */
static uint32_t sx_marked;
static uint32_t sx_mark_round;                                              /* which extra picture the entries are of: there may be several between the same two */

/* A corner's place in the world, whole numbers for the scenery and halves of halves where the game split it. 0: something else */
static int sx_place(int older, uint32_t tag, int32_t *o, int depth) {
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    const uint32_t i = (tag & PSX_MOTION_NUMBER) - 1u;
    if (tag & PSX_MOTION_BLENDED) {
        int32_t b[3];
        if (depth > 8 || !sx_place(older, p->blend[i].a, o, depth + 1) || !sx_place(older, p->blend[i].b, b, depth + 1)) return 0;
        for (int k = 0; k < 3; ++k) o[k] = (o[k] + b[k]) / 2;
        return 1;
    }
    const PsxMotionVertex *v = &p->vertex[i];
    if ((older ? sx_scale0 : sx_scale1)[v->batch] == 0.0f) return 0;
    const int32_t unit = (older ? sx_near0 : sx_near1)[i] ? 8 : 256;
    for (int k = 0; k < 3; ++k) o[k] = v->v[k] * unit + (int32_t)(older ? sx_c0 : sx_c1).c[k] * 256;
    return 1;
}

static uint32_t sx_mark_key(const int32_t *w) {
    uint32_t h = (((uint32_t)w[0] * 0x9E3779B1u ^ (uint32_t)w[1]) * 0x85EBCA6Bu ^ (uint32_t)w[2]) * 0xC2B2AE35u;
    return (h ^ (h >> 16)) & (SX_MARKS - 1u);
}

static const int32_t sx_nowhere[2] = { PSX_MOTION_NOWHERE, PSX_MOTION_NOWHERE };
static void sx_mark_corner(const int32_t *w, uint32_t was, uint32_t is, const int32_t *at) {
    uint32_t h = sx_mark_key(w);
    for (; sx_marks[h].round == sx_mark_round; h = (h + 1u) & (SX_MARKS - 1u))
        if (memcmp(sx_marks[h].w, w, sizeof sx_marks[h].w) == 0 && sx_marks[h].is == is && sx_marks[h].was == was) return;
    if (sx_marked >= SX_MARKS / 2u) return;
    ++sx_marked;
    memcpy(sx_marks[h].w, w, sizeof sx_marks[h].w);
    sx_marks[h].was = was;
    sx_marks[h].is = is;
    sx_marks[h].at[0] = at[0]; sx_marks[h].at[1] = at[1];
    sx_marks[h].round = sx_mark_round;
}

static void sx_new_marks(void) {
    sx_marked = 0;                                      /* empty again: half full at most, so every search in it ends */
    if (!++sx_mark_round) { memset(sx_marks, 0, sizeof sx_marks); sx_mark_round = 1u; }
}

/* ---- between the same two pictures there may be several extra ones (a fast screen), and only the moment differs: which polygons the newer
 * one lacks, and which of its corners lie where one of theirs does, is found for the first of them and kept for the others ---- */
static struct { uint32_t command, mode, last; } sx_missing[SX_MAX_COMMAND];     /* of the older picture; the drawing mode before it; what it comes after */
static uint32_t sx_missing_n;
static uint32_t sx_wanted[SX_MAX_COMMAND * 4u], sx_wanted_n;                    /* the newer one's: command * 4 + corner */
static uint32_t sx_kept_for;                                                    /* the newer picture's number + 1: all that is of these two; 0: nothing */

static void sx_find_wanted(void) {
    int32_t w[3];
    sx_wanted_n = 0;
    if (sx_fine && !sx_missing_n) return;
    sx_new_marks();
    for (uint32_t m = 0; m < sx_missing_n; ++m) {       /* their places alone */
        const PsxMotionCommand *c = &sx_p0->command[sx_missing[m].command];
        for (uint32_t k = 0; k < c->corners; ++k) if (sx_place(1, c->tag[k], w, 0)) sx_mark_corner(w, 0u, 0u, sx_nowhere);
    }
    const int all = !sx_fine || sx_marked >= SX_MARKS / 2u;                     /* on whole pixels the seams ask for any of them */
    for (uint32_t i = 0; i < sx_p1->commands; ++i) {
        const PsxMotionCommand *c = &sx_p1->command[i];
        if ((c->w[0] >> 29) != 1u) continue;
        for (uint32_t k = 0; k < c->corners; ++k) {
            if (!c->tag[k] || !sx_place(0, c->tag[k], w, 0)) continue;
            uint32_t h = sx_mark_key(w);
            while (!all && sx_marks[h].round == sx_mark_round && memcmp(sx_marks[h].w, w, sizeof w) != 0) h = (h + 1u) & (SX_MARKS - 1u);
            if (all || sx_marks[h].round == sx_mark_round) sx_wanted[sx_wanted_n++] = i * 4u + k;
        }
    }
}

/* The corners of the scenery that are asked for, where the extra picture has them */
static void sx_mark_corners(void) {
    int32_t w[3];
    sx_new_marks();
    for (uint32_t n = 0; n < sx_wanted_n; ++n) {
        const PsxMotionCommand *c = &sx_p1->command[sx_wanted[n] >> 2];
        const uint32_t k = sx_wanted[n] & 3u, tag = c->tag[k], v = tag - 1u, was = c->w[c->at[k]];
        uint32_t is = was;
        int32_t at[2] = { PSX_MOTION_NOWHERE, PSX_MOTION_NOWHERE };
        if (!(tag & ~PSX_MOTION_NUMBER)) {                                      /* most: a vertex as it is, once is enough */
            if ((sx_mid[v].done & 2u) || !sx_place(0, tag, w, 0)) continue;
            const sx_spot *s = sx_vertex(v);
            is = sx_word(sx_clamp(s->x), sx_clamp(s->y));
            at[0] = s->e[0]; at[1] = s->e[1];
            sx_mid[v].done |= 2u;
        } else {
            sx_point o;
            if (!sx_place(0, tag, w, 0)) continue;
            sx_corner(0, tag, &o, 0);
            sx_put(&is, &o);
            if (o.fine) { at[0] = o.from[0] + o.by[0]; at[1] = o.from[1] + o.by[1]; }
        }
        sx_mark_corner(w, was, is, at);
    }
}

/* The newer list's corner at the same place in the world as one of the older's, the nearest on screen. NULL: it has none there */
static const sx_mark *sx_same_corner(uint32_t tag, const sx_point *o) {
    const uint32_t twin = sx_back[sx_own(sx_p0, tag)];
    const sx_mark *best = NULL;
    float least = 0.0f;
    int32_t w[3];
    if ((twin && sx_kind[sx_p1->vertex[twin - 1u].batch] == SX_FOUND) || !sx_place(1, tag, w, 0)) return NULL;
    for (uint32_t h = sx_mark_key(w); sx_marks[h].round == sx_mark_round; h = (h + 1u) & (SX_MARKS - 1u)) {
        if (memcmp(sx_marks[h].w, w, sizeof w) != 0) continue;
        const float d = fabsf((float)(int16_t)(sx_marks[h].is & 0xFFFFu) - o->at[2][0]) + fabsf((float)(int16_t)(sx_marks[h].is >> 16) - o->at[2][1]);
        if (!best || d < least) { best = &sx_marks[h]; least = d; }
    }
    return best;
}

typedef struct { int32_t w[3]; uint32_t was, is, rgb, uv; } sx_end;         /* an edge's end: place in the world, words, colour, texture place */

/* Twice the area of three corners (their words), by its sign which side of a-b the third lies on */
static int32_t sx_side(uint32_t a, uint32_t b, uint32_t c) {
    const int32_t x = (int16_t)(a & 0xFFFFu), y = (int16_t)(a >> 16);
    return ((int16_t)(b & 0xFFFFu) - x) * ((int16_t)(c >> 16) - y) - ((int16_t)(c & 0xFFFFu) - x) * ((int16_t)(b >> 16) - y);
}

/* The slit between a polygon's edge a-b and the corner in the middle of it, if there is one: a triangle in the polygon's own colours.
 * in: the side the polygon lies on, in the newer picture and in the extra one. Where the newer picture has a slit too it stays as
 * the game has it (closed by its own sliver, or open): a line that comes and goes every other picture is worse */
static void sx_close_slit(const PsxMotionCommand *c, const sx_end *a, const sx_end *b, const int32_t *in, const sx_area *area, int depth) {
    sx_end m;
    for (int k = 0; k < 3; ++k) {
        m.w[k] = a->w[k] + b->w[k];
        if (m.w[k] & 1) return;
        m.w[k] /= 2;
    }
    for (uint32_t h = sx_mark_key(m.w); sx_marks[h].round == sx_mark_round; h = (h + 1u) & (SX_MARKS - 1u)) {
        if (memcmp(sx_marks[h].w, m.w, sizeof m.w) != 0) continue;
        m.was = sx_marks[h].was;
        m.is = sx_marks[h].is;
        m.rgb = (a->rgb & b->rgb) + (((a->rgb ^ b->rgb) & 0xFEFEFEu) >> 1);
        m.uv = (a->uv & b->uv) + (((a->uv ^ b->uv) & 0xFEFEu) >> 1);
        const int32_t now = sx_side(a->is, b->is, m.is), then = sx_side(a->was, b->was, m.was);
        if ((in[1] > 0 ? now < 0 : now > 0) && !(in[0] > 0 ? then < 0 : then > 0)) {
            const sx_end *e[3] = { a, &m, b };
            const uint32_t op = c->w[0] >> 24, gouraud = (op >> 4) & 1u, textured = (op >> 2) & 1u;
            PsxMotionCommand t = { .addr = 0xFFFFFFFFu, .corners = 3 };
            for (uint32_t k = 0; k < 3u; ++k) {
                if (!k) t.w[t.words++] = (op & ~8u) << 24 | e[k]->rgb;
                else if (gouraud) t.w[t.words++] = e[k]->rgb;
                t.at[k] = t.words;
                t.w[t.words++] = e[k]->is;
                if (textured) t.w[t.words++] = e[k]->uv | (k < 2u ? c->w[c->at[k] + 1u] & 0xFFFF0000u : 0u);
            }
            if (sx_too_big(&t, t.w)) sx_draw_cut(0, &t, t.w, NULL, area); else psx_motion_draw(t.w, t.words, t.addr);
            ++sx_closed;
        }
        if (depth < 4) {
            sx_close_slit(c, a, &m, in, area, depth + 1);
            sx_close_slit(c, &m, b, in, area, depth + 1);
        }
    }
}

/* All the slits along a polygon's outer edges, before the polygon itself. was, is: its corners' words */
static void sx_close_slits(int older, const PsxMotionCommand *c, const uint32_t *was, const uint32_t *is, const sx_area *area) {
    static const uint8_t edge[2][4][3] = { { { 0, 1, 2 }, { 1, 2, 0 }, { 2, 0, 1 } }, { { 0, 1, 2 }, { 1, 3, 2 }, { 3, 2, 1 }, { 2, 0, 1 } } };   /* two ends, a corner inside */
    const uint32_t op = c->w[0] >> 24, step = 1u + ((op >> 4) & 1u) + ((op >> 2) & 1u);
    sx_end e[4];
    if (sx_fine || (op >> 5) != 1u || (op & 2u)) return;                    /* exact corners leave none; see-through: twice would show */
    for (uint32_t k = 0; k < c->corners; ++k) {
        if (!sx_place(older, c->tag[k], e[k].w, 0)) return;
        e[k].was = was[k];
        e[k].is = is[k];
        e[k].rgb = c->w[op & 16u ? k * step : 0u] & 0xFFFFFFu;
        e[k].uv = op & 4u ? c->w[c->at[k] + 1u] & 0xFFFFu : 0u;
    }
    for (uint32_t k = 0; k < c->corners; ++k) {
        const uint8_t *i = edge[c->corners == 4u][k];
        const int32_t then = sx_side(was[i[0]], was[i[1]], was[i[2]]), now = sx_side(is[i[0]], is[i[1]], is[i[2]]), in[2] = { then ? then : now, now };
        if (now) sx_close_slit(c, &e[i[0]], &e[i[1]], in, area, 0);
    }
}

/* A polygon that has turned away since the newer picture, or that the camera went through: does the older one show it from the
 * side the extra picture does? (Seen nearly from the edge, which way it faces in one picture is down to rounding) */
static int sx_older_shows(const PsxMotionCommand *c) {
    const uint32_t i = sx_twin[c - sx_p1->command];
    sx_point o[4];
    int behind = 0;
    if (!i) return 0;
    c = &sx_p0->command[i - 1u];
    for (uint32_t k = 0; k < c->corners; ++k) { sx_corner(1, c->tag[k], &o[k], 0); behind |= o[k].behind; }
    return behind ? !sx_passed(o, c->corners) : o[0].fine ? !sx_turned_away(1, c, o, NULL) : sx_faces(o, 0, c->corners) * sx_faces(o, 2, c->corners) >= 0;
}

/* ---- flat things: text, panels, counters, dots on a map, the light that runs over the title's menu, fades. They have no vertex, so each
 * is looked for in the older picture by what it is: its kind, its piece of which texture, its palette ----
 * A line of text is a picture a letter, one touching the next. All its letters go the same way, so the line is asked, not the letter: each
 * letter votes for the steps from its likenesses in the older picture, and the step at least half of them share is the line's. A letter
 * without a likeness (a digit that changed, one that comes in at the edge) goes with its line.
 * A thing on its own is the likeness in the same turn when as many of its kind are there in both pictures, else the nearest, if that has
 * none nearer either. Its corners go each their own way (a bar grows, a light spreads). It may be a jump: the cursor goes a whole line at
 * once, and that stays a jump. So its first step must be short, or one that a line of text takes too; after that it may go on as before.
 * What is a little brighter or darker than before gets the brightness in between. ---- */
#define SX_TEXT_GAP    8                                /* letters of a line are no further apart */
#define SX_SHORT       7                                /* the cursor jumps 17, a digit is 8 wide */
#define SX_SPREAD      24                               /* ...and one corner of a thing that changes its shape */
#define SX_BRIGHTER    64                               /* more in one picture: switched, not faded */
#define SX_STEPS       64u
#define SX_KINDS       8192u
typedef struct {
    uint32_t n, at[SX_MAX_FLAT], kind[SX_MAX_FLAT], next[SX_MAX_FLAT];      /* the command, what it is, the next one that is the same */
} sx_flats;
typedef struct { uint32_t round, what, n[2], head[2], tail[2], turn, given; } sx_likes;
typedef struct { uint32_t step, votes; } sx_vote;
static sx_flats sx_list[2];                             /* the older picture's, the newer one's */
static sx_likes sx_like[SX_KINDS];
static uint32_t sx_round;                               /* which pair of pictures the entries of sx_like are of */

/* 1: no corner has a vertex, 2: some have (the beam from Silver's eye to the menu) */
static int sx_is_flat(const PsxMotionCommand *c) {
    const uint32_t op = c->w[0] >> 24;
    uint32_t known = 0;
    if (op < 0x20u || op >= 0x80u || !c->corners) return 0;
    for (uint32_t k = 0; k < c->corners; ++k) known += c->tag[k] != 0u;
    return known == c->corners ? 0 : known ? 2 : 1;
}

static int sx_is_bar(uint32_t op) { return op >= 0x60u && op < 0x80u && !(op & 0x1Cu); }     /* a plain rectangle, its size the last word */

/* A word of a command that says what it is: not its place, nor how bright it is (but a text's shadow is black, and the same letters as the
 * text), nor how long a plain bar is, nor the half of the third and fourth corner's texture words that holds leftovers. Of a square's place in
 * the texture only the columns: a line that slides out behind an edge is cut there, row by row (sx_same_thing looks at the rows) */
static int sx_is_square(const PsxMotionCommand *c) { return c->corners == 4u && (c->w[0] >> 26 & 1u) && c->w[0] >> 24 < 0x40u; }
static uint32_t sx_what(const PsxMotionCommand *c, uint32_t i) {
    const uint32_t op = c->w[0] >> 24;
    uint32_t k = 0;
    if (!i) return op | ((op & 0x14u) == 4u && !(c->w[0] & 0xFFFFFFu) ? 0x100u : 0u);
    if (sx_is_bar(op)) return 0u;
    while (k < c->corners && c->at[k] < i) ++k;
    if (k < c->corners && (c->at[k] == i || ((c->w[0] >> 28) & 1u && c->at[k] == i + 1u))) return 0u;
    if (sx_is_square(c)) return c->w[i] & (k > 2u ? 0xFFu : 0xFFFF00FFu);
    return c->corners > 2u && k > 2u ? c->w[i] & 0xFFFFu : c->w[i];
}

static uint32_t sx_likeness(const PsxMotionCommand *c) {
    uint32_t h = c->words * 31u + c->corners;
    for (uint32_t k = 0; k < c->corners; ++k) h = h * 2u + (c->tag[k] != 0u);
    for (uint32_t i = 0; i < c->words; ++i) h = (h ^ sx_what(c, i)) * 0x9E3779B1u, h ^= h >> 15;
    return h;
}

/* How much further down in the texture a square's corner is than it was */
static int32_t sx_row_of(const PsxMotionCommand *b, const PsxMotionCommand *a, uint32_t k) {
    return (int32_t)(b->w[b->at[k] + 1u] >> 8 & 0xFFu) - (int32_t)(a->w[a->at[k] + 1u] >> 8 & 0xFFu);
}

static int sx_same_thing(const PsxMotionCommand *b, const PsxMotionCommand *a) {
    if (a->words != b->words || a->corners != b->corners) return 0;
    for (uint32_t i = 0; i < b->words; ++i) if (sx_what(a, i) != sx_what(b, i)) return 0;
    if (!sx_is_square(b)) return 1;
    return (!sx_row_of(b, a, 0) && !sx_row_of(b, a, 1)) || (!sx_row_of(b, a, 2) && !sx_row_of(b, a, 3));
}

static int32_t sx_at_x(const PsxMotionCommand *c, uint32_t k) { return (int16_t)(c->w[c->at[k]] & 0xFFFFu); }
static int32_t sx_at_y(const PsxMotionCommand *c, uint32_t k) { return (int16_t)(c->w[c->at[k]] >> 16); }

/* The step from a thing of the older picture to one of the newer, the same for all its corners (x, y as a packet's word).
 * 0: they are not alike, or it is too long, or it changed its shape. What is cut off at an edge did not move */
static int sx_step(const PsxMotionCommand *b, const PsxMotionCommand *a, uint32_t *step) {
    if (!sx_same_thing(b, a)) return 0;
    const int square = sx_is_square(b);
    const int32_t x = sx_at_x(b, 0) - sx_at_x(a, 0), y = sx_at_y(b, 0) - sx_at_y(a, 0) - (square ? sx_row_of(b, a, 0) : 0);
    for (uint32_t k = 1; k < b->corners; ++k)
        if (sx_at_x(b, k) - sx_at_x(a, k) != x || sx_at_y(b, k) - sx_at_y(a, k) - (square ? sx_row_of(b, a, k) : 0) != y) return 0;
    if (x > SX_SLIDE || x < -SX_SLIDE || y > SX_SLIDE || y < -SX_SLIDE) return 0;
    *step = sx_word(x, y);
    return 1;
}

/* The same for a thing that may change its shape: the step of its middle, and the longest of a corner's. One that is only partly flat (the
 * beam's end) goes from its corner that has a vertex */
static int32_t sx_spread(const PsxMotionCommand *b, const PsxMotionCommand *a, uint32_t *step) {
    int32_t sum_x = 0, sum_y = 0, most = 0, n = 0, from_x = 0, from_y = 0;
    for (uint32_t k = 0; k < b->corners; ++k) if (b->tag[k]) { from_x = sx_at_x(b, k) - sx_at_x(a, k); from_y = sx_at_y(b, k) - sx_at_y(a, k); break; }
    for (uint32_t k = 0; k <= b->corners; ++k) {
        int32_t x, y;
        if (k < b->corners) {
            if (b->tag[k]) continue;
            x = sx_at_x(b, k) - sx_at_x(a, k) - from_x; y = sx_at_y(b, k) - sx_at_y(a, k) - from_y;
        } else if (sx_is_bar(b->w[0] >> 24)) {          /* its other end */
            const uint32_t to = b->w[b->words - 1u], was = a->w[a->words - 1u];
            x = sum_x + (int32_t)(to & 0x3FFu) - (int32_t)(was & 0x3FFu); y = sum_y + (int32_t)(to >> 16 & 0x1FFu) - (int32_t)(was >> 16 & 0x1FFu);
        } else break;
        sum_x += x; sum_y += y; ++n;
        if (abs(x) > most) most = abs(x);
        if (abs(y) > most) most = abs(y);
    }
    *step = n ? sx_word(sum_x / n, sum_y / n) : 0u;
    return most;
}

static int sx_same_way(uint32_t s, uint32_t r) {
    return (int16_t)(s & 0xFFFFu) * (int16_t)(r & 0xFFFFu) + (int16_t)(s >> 16) * (int16_t)(r >> 16) > 0;
}
static int32_t sx_length(uint32_t s) { return abs((int16_t)(s & 0xFFFFu)) + abs((int16_t)(s >> 16)); }
static int sx_is_short(uint32_t s) { return abs((int16_t)(s & 0xFFFFu)) <= SX_SHORT && abs((int16_t)(s >> 16)) <= SX_SHORT; }

/* Does it go on as in the picture before: the same way, and about as far? */
static int sx_as_before(uint32_t s, uint32_t was) {
    const int32_t x = (int16_t)(s & 0xFFFFu) - (int16_t)(was & 0xFFFFu), y = (int16_t)(s >> 16) - (int16_t)(was >> 16);
    return sx_same_way(s, was) && 2 * (abs(x) + abs(y)) <= sx_length(s) + sx_length(was) / 2 + 8;
}

static void sx_list_flats(int newer) {
    const PsxMotionPicture *p = newer ? sx_p1 : sx_p0;
    sx_flats *l = &sx_list[newer];
    l->n = 0;
    for (uint32_t k = 0; k < p->commands && l->n < SX_MAX_FLAT; ++k) {
        const PsxMotionCommand *c = &p->command[k];
        if (!sx_is_flat(c)) continue;
        const uint32_t what = sx_likeness(c), i = l->n++;
        uint32_t s = what & (SX_KINDS - 1u);
        while (sx_like[s].round == sx_round && sx_like[s].what != what) s = (s + 1u) & (SX_KINDS - 1u);
        sx_likes *t = &sx_like[s];
        if (t->round != sx_round) { memset(t, 0, sizeof *t); t->round = sx_round; t->what = what; }
        l->at[i] = k; l->kind[i] = s; l->next[i] = 0;
        if (t->n[newer]++) l->next[t->tail[newer] - 1u] = i + 1u; else t->head[newer] = i + 1u;
        t->tail[newer] = i + 1u;
    }
}

/* Does the line of text go on with the next thing in the list? */
static int sx_goes_on(const PsxMotionCommand *a, const PsxMotionCommand *b) {
    const uint32_t op = a->w[0] >> 24;
    if (b->w[0] >> 24 != op || !(op & 4u) || op >= 0x80u || op < 0x20u || a->tag[0] || b->tag[0]) return 0;
    if ((a->w[a->at[0] + 1u] ^ b->w[b->at[0] + 1u]) >> 16 || !(a->w[0] & 0xFFFFFFu) != !(b->w[0] & 0xFFFFFFu) || sx_at_y(a, 0) != sx_at_y(b, 0)) return 0;
    int32_t wide_a = 16, wide_b = 16;
    if (a->corners == 4u) {
        if (sx_at_y(a, 2) != sx_at_y(b, 2)) return 0;
        wide_a = sx_at_x(a, 1) - sx_at_x(a, 0); wide_b = sx_at_x(b, 1) - sx_at_x(b, 0);
    } else if (a->corners != 1u) return 0;
    else if (!(op & 0x18u)) {
        if ((a->w[a->words - 1u] ^ b->w[b->words - 1u]) >> 16) return 0;
        wide_a = (int32_t)(a->w[a->words - 1u] & 0x3FFu); wide_b = (int32_t)(b->w[b->words - 1u] & 0x3FFu);
    } else if ((op & 0x18u) == 0x10u) wide_a = wide_b = 8;
    const int32_t xa = sx_at_x(a, 0), xb = sx_at_x(b, 0);
    return wide_a > 0 && wide_b > 0 && xb <= xa + wide_a + SX_TEXT_GAP && xb + wide_b >= xa - SX_TEXT_GAP;
}

static uint8_t sx_taken[SX_MAX_FLAT];                   /* the older things that a newer one was already */

/* The likeness of a newer thing at that step, 1 + its place in the older list; 0: none */
static uint32_t sx_from_there(uint32_t i, uint32_t step) {
    const PsxMotionCommand *c = &sx_p1->command[sx_list[1].at[i]];
    uint32_t tries = 256u, s;
    for (uint32_t j = sx_like[sx_list[1].kind[i]].head[0]; j && tries; j = sx_list[0].next[j - 1u], --tries)
        if (!sx_taken[j - 1u] && sx_step(c, &sx_p0->command[sx_list[0].at[j - 1u]], &s) && s == step) return j;
    return 0;
}

/* The likeness a thing on its own was: 1 + its place in the older list; 0: not known. turn: the one in the same turn */
static uint32_t sx_from_where(uint32_t i, uint32_t turn) {
    const sx_likes *t = &sx_like[sx_list[1].kind[i]];
    const PsxMotionCommand *c = &sx_p1->command[sx_list[1].at[i]];
    int32_t least = 9999, other = 9999, own = 9999;
    uint32_t best = 0, step;
    if (turn && (sx_taken[turn - 1u] || !sx_same_thing(c, &sx_p0->command[sx_list[0].at[turn - 1u]]))) return 0;
    if (turn && (own = sx_spread(c, &sx_p0->command[sx_list[0].at[turn - 1u]], &step)) == 0) return turn;
    if (t->n[0] > 64u || t->n[1] > 64u) return 0;
    for (uint32_t j = t->head[0]; j; j = sx_list[0].next[j - 1u]) {
        const PsxMotionCommand *a = &sx_p0->command[sx_list[0].at[j - 1u]];
        if (sx_taken[j - 1u] || !sx_same_thing(c, a)) continue;
        const int32_t d = sx_spread(c, a, &step);
        if (d < least) { other = least; least = d; best = j; } else if (d < other) other = d;
    }
    if (turn) return least * 3 < own ? 0u : turn;        /* another is far nearer: one went and one came */
    if (!best || other <= least * 2) return 0;
    for (uint32_t j = t->head[1]; j; j = sx_list[1].next[j - 1u])
        if (j != i + 1u && sx_spread(&sx_p1->command[sx_list[1].at[j - 1u]], &sx_p0->command[sx_list[0].at[best - 1u]], &step) <= least * 2) return 0;
    return best;
}

static void sx_find_slides(void) {
    static uint32_t turn[SX_MAX_FLAT], step[SX_MAX_FLAT], left[SX_MAX_FLAT], own[SX_MAX_FLAT];
    static uint32_t was[SX_MAX_FLAT], was_picture, was_n;       /* the steps of the older picture's things, */
    static uint32_t is[SX_MAX_FLAT], is_picture, is_n;          /* ...of the newer one's: the next pair's older ones */
    static uint8_t known[SX_MAX_FLAT];                  /* 1: where it was is known */
    const PsxMotionCommand *c1 = sx_p1->command, *c0 = sx_p0->command;
    const float slot = sx_p1->user[15];
    sx_vote way[SX_STEPS];                              /* the steps the lines of text took, and how many letters */
    uint32_t ways = 0, open = 0;
#ifdef SX_SPY
    uint32_t from1, to1;                                /* TP_SIXTY_FLATS=a-b: every flat thing of those pictures */
    if (getenv("TP_SIXTY_FLATS") && sscanf(getenv("TP_SIXTY_FLATS"), "%u-%u", &from1, &to1) == 2 && sx_p1->serial >= from1 && sx_p1->serial <= to1)
        for (uint32_t k = 0; k < sx_p1->commands; ++k) {
            const PsxMotionCommand *c = &c1[k];
            char s[200] = "";
            for (uint32_t i = 0, n = 0; i < c->words && i < 12u && n < 180u; ++i) n += (uint32_t)snprintf(s + n, sizeof s - n, " %08X", c->w[i]);
            if (sx_is_flat(c) || (c->w[0] >> 24) >= 0xE1u || (c->w[0] >> 24) < 0x20u) tp_log(TPL_SIXTY, "flats %u %u at %08X ra%s", sx_p1->serial, k, c->addr, s);
        }
#endif
    memset(sx_flat, 0, sx_p1->commands * sizeof *sx_flat);
    memset(sx_slide, 0, sx_p1->commands * sizeof *sx_slide);
    if (!++sx_round) { memset(sx_like, 0, sizeof sx_like); sx_round = 1u; }
    sx_list_flats(0);
    sx_list_flats(1);
    const uint32_t n1 = sx_list[1].n, n0 = sx_list[0].n;
    if (is_picture == sx_p0->serial) { memcpy(was, is, is_n * sizeof *was); was_picture = is_picture; was_n = is_n; }      /* not when a picture is held and these two come again */
    if (was_picture != sx_p0->serial || was_n != n0) memset(was, 0, n0 * sizeof *was);
    for (uint32_t i = 0; i < n1; ++i) {                 /* the likeness in the same turn */
        sx_likes *t = &sx_like[sx_list[1].kind[i]];
        if (!t->given++) t->turn = t->head[0]; else if (t->turn) t->turn = sx_list[0].next[t->turn - 1u];
        turn[i] = t->n[0] == t->n[1] ? t->turn : 0u;
        step[i] = 0u;
        known[i] = 0u;
    }
    memset(sx_taken, 0, n0);
    /* lines of text: first those that stand, then those whose step is plain, then those with two that are as good (a row of the same tile) */
    for (int pass = 0; pass < 3; ++pass) for (uint32_t i = 0, e; i < n1; i = e) {
        sx_vote v[SX_STEPS];
        uint32_t votes = 0, s, best = 0;
        for (e = i + 1u; e < n1 && sx_goes_on(&c1[sx_list[1].at[e - 1u]], &c1[sx_list[1].at[e]]); ++e) {}
        const uint32_t n = e - i;
        if (n < 2u) { if (!pass) left[open++] = i; continue; }
        if (known[i] == 2u) continue;
        uint32_t all = 0;                               /* every letter in its turn, and all by the same step */
        while (all < n && turn[i + all] && !sx_taken[turn[i + all] - 1u] && sx_step(&c1[sx_list[1].at[i + all]], &c0[sx_list[0].at[turn[i + all] - 1u]], &s) && (!all || s == v[0].step)) { v[0].step = s; ++all; }
        if (!pass) {
            uint32_t here = 0;
            if (all == n && !v[0].step) here = n;
            else while (here < n && sx_from_there(i + here, 0u)) ++here;
            if (here < n) continue;
            v[0] = (sx_vote){ 0u, n };
            if (all < n) all = 0u;                      /* all in their turn by one step: they keep those (equal lines, scrolled by one of them) */
            votes = 1u;
        } else if (all == n) { v[0].votes = n; votes = 1u; }
        else for (uint32_t k = i; k < e; ++k) {
            uint32_t tries = 64u;
            for (uint32_t j = sx_like[sx_list[1].kind[k]].head[0]; j && tries; j = sx_list[0].next[j - 1u], --tries) {
                if (sx_taken[j - 1u] || !sx_step(&c1[sx_list[1].at[k]], &c0[sx_list[0].at[j - 1u]], &s)) continue;
                uint32_t m = 0;
                while (m < votes && v[m].step != s) ++m;
                if (m == votes) { if (votes == SX_STEPS) continue; v[votes++] = (sx_vote){ s, 0 }; }
                ++v[m].votes;
            }
        }
        for (uint32_t m = 1; m < votes; ++m) if (v[m].votes > v[best].votes) best = m;
        if (!votes || v[best].votes * 2u < n || v[best].votes < (n < 3u ? 2u : 3u)) continue;
        uint32_t as_good = 0;
        for (uint32_t m = 0; m < votes; ++m) as_good += v[m].votes == v[best].votes;
        if (as_good > 1u && pass < 2) continue;
        if (as_good > 1u) {                             /* the one other lines took, or it went on as before, or the shortest */
            int32_t most = -1;
            for (uint32_t m = 0; m < votes; ++m) {
                if (v[m].votes != v[best].votes) continue;
                int32_t good = 200 - sx_length(v[m].step);
                for (uint32_t w = 0; w < ways; ++w) if (way[w].step == v[m].step) good += 1000 + (int32_t)way[w].votes;
                const uint32_t j = sx_from_there(i, v[m].step);
                if (j && v[m].step && sx_same_way(v[m].step, was[j - 1u])) good += 500;
                if (good > most) { most = good; best = m; }
            }
        }
        s = v[best].step;
        uint32_t w = 0, before = 0;
        while (w < ways && way[w].step != s) ++w;
        for (uint32_t k = i; k < e; ++k) {
            const uint32_t j = own[k] = all == n ? turn[k] : sx_from_there(k, s);
            step[k] = s;
            known[k] = 2u;
            if (!j) continue;
            sx_flat[sx_list[1].at[k]] = sx_list[0].at[j - 1u] + 1u;
            before += (uint32_t)sx_as_before(s, was[j - 1u]);
        }
        const int two = n < 3u && w == ways && !before && !sx_is_short(s);        /* two letters by themselves: may be a jump */
        for (uint32_t k = i; k < e; ++k) if (two) { sx_flat[sx_list[1].at[k]] = 0u; } else if (s) { sx_slide[sx_list[1].at[k]] = s; ++sx_slid; }
        if (two) continue;
        for (uint32_t k = i; k < e; ++k) if (own[k]) sx_taken[own[k] - 1u] = 1u;
        if (w < ways) way[w].votes += n; else if (ways < SX_STEPS) way[ways++] = (sx_vote){ s, n };
    }
    for (uint32_t o = 0; o < open; ++o) {               /* things on their own */
        const uint32_t i = left[o], k = sx_list[1].at[i], j = sx_from_where(i, turn[i]);
        uint32_t s, w = 0;
        if (!j) continue;
        const PsxMotionCommand *b = &c1[k], *a = &c0[sx_list[0].at[j - 1u]];
        const int32_t most = sx_spread(b, a, &s);
        if (most > SX_SLIDE) continue;
        step[i] = s;
        known[i] = 1u;
        while (w < ways && !(way[w].step == s && way[w].votes > 2u)) ++w;
        if (!(sx_is_short(s) && most <= SX_SPREAD) && !(w < ways && sx_step(b, a, &s)) && !sx_as_before(step[i], was[j - 1u])) continue;
        sx_flat[k] = sx_list[0].at[j - 1u] + 1u;
        sx_taken[j - 1u] = 1u;
        if (most) { sx_slide[k] = step[i]; ++sx_slid; }
    }
    /* The title's menus and the level map: a frame's tile or a letter that comes in at the edge goes with its neighbours in the list */
    if (slot <= (float)TP_SLOT_HUB || slot == (float)TP_SLOT_CREDITS) for (uint32_t i = 0; i < n1; ++i) {
        if (known[i] || sx_is_flat(&c1[sx_list[1].at[i]]) != 1) continue;
        for (uint32_t far = 1; far <= 24u && !known[i]; ++far) for (int down = 0; down < 2 && !known[i]; ++down) {
            if (down ? i + far >= n1 : i < far) continue;
            const uint32_t by = down ? i + far : i - far;
            if (!known[by] || known[by] == 3u) continue;
            known[i] = 3u;
            if ((step[i] = sx_slide[sx_list[1].at[by]]) != 0u) { sx_slide[sx_list[1].at[i]] = step[i]; ++sx_slid; }
        }
    }
#ifdef SX_SPY
    static int lists;                                   /* TP_SIXTY_FLAT=n: what moved in the first n pictures in which something did */
    if (getenv("TP_SIXTY_FLAT") && lists < atoi(getenv("TP_SIXTY_FLAT"))) {
        uint32_t shown = 0;
        for (uint32_t i = 0, e; i < n1; i = e) {
            const uint32_t k = sx_list[1].at[i], how = known[i];
            const PsxMotionCommand *c = &c1[k];
            for (e = i + 1u; e < n1 && step[e] == step[i] && known[e] == how && c1[sx_list[1].at[e]].w[0] >> 24 == c->w[0] >> 24 && !sx_slide[k] == !sx_slide[sx_list[1].at[e]]; ++e) {}
            const int dim = sx_flat[k] && (c->w[0] ^ c0[sx_flat[k] - 1u].w[0]) & 0xFFFFFFu;
            if (!step[i] && !sx_slide[k] && !dim) continue;
            ++shown;
            tp_log(TPL_SIXTY, "flat: picture %u, %u things from %u: %08X at %d,%d, %s, step %d,%d%s%s%s", sx_p1->serial, e - i, k, c->w[0], sx_at_x(c, 0), sx_at_y(c, 0), how == 2u ? "text" : how == 3u ? "beside" : how ? "alone" : "unknown",
                   (int16_t)(step[i] & 0xFFFFu), (int16_t)(step[i] >> 16), sx_slide[k] ? ": halfway" : ": as it is", dim ? ", light" : "", sx_is_flat(c) == 2 ? ", one end" : "");
        }
        lists += shown != 0u;
    }
#endif
    memcpy(is, step, n1 * sizeof *is);
    is_picture = sx_p1->serial;
    is_n = n1;
}

/* The brightness between two: each of the three colours that didn't change by more than that */
static uint32_t sx_dimmer(uint32_t now, uint32_t then, int32_t most) {
    uint32_t c = now & 0xFF000000u;
    for (int s = 0; s < 24; s += 8) {
        const int32_t is = (int32_t)(now >> s & 0xFFu), was = (int32_t)(then >> s & 0xFFu);
        if (abs(is - was) > most) return now;
        c |= (uint32_t)(was + (int32_t)floorf((float)(is - was) * sx_at)) << s;
    }
    return c;
}

/* ...of the same polygon or flat thing in both: a flash, a fade, a lamp, a line of text that pulses. A see-through one without a texture
 * says by its colour how much light it adds or takes away: halfway is right however fast it goes (the black bars of a scene, 128 a picture) */
static void sx_light_between(uint32_t *w, const PsxMotionCommand *c, const PsxMotionCommand *a) {
    const uint32_t op = c->w[0] >> 24;
    const int32_t most = (op & 6u) == 2u ? 255 : SX_BRIGHTER;
    if (a->w[0] >> 24 != op) return;
    if ((op & 5u) != 5u && c->w[0] != a->w[0]) w[0] = sx_dimmer(c->w[0], a->w[0], most);   /* 5: a texture as it is, without a colour */
    if (op < 0x60u && (op & 0x10u)) for (uint32_t k = 1; k < c->corners; ++k)
        if (c->w[c->at[k] - 1u] != a->w[a->at[k] - 1u]) w[c->at[k] - 1u] = sx_dimmer(c->w[c->at[k] - 1u], a->w[a->at[k] - 1u], most);
}

/* A flat thing halfway: w is the newer picture's command c, a the same thing in the older one. dx, dy: how far the corners that have a
 * vertex are moved back (a thing that is only partly flat) */
static void sx_flat_between(uint32_t *w, const PsxMotionCommand *c, const PsxMotionCommand *a, int32_t dx, int32_t dy) {
    const uint32_t op = c->w[0] >> 24;
    int32_t from_x = 0, from_y = 0;
    for (uint32_t k = 0; k < c->corners; ++k) if (c->tag[k]) { from_x = sx_at_x(c, k) - sx_at_x(a, k); from_y = sx_at_y(c, k) - sx_at_y(a, k); break; }
    for (uint32_t k = 0; k < c->corners; ++k) {
        if (c->tag[k]) continue;
        const uint32_t s = sx_word(sx_at_x(c, k) - sx_at_x(a, k) - from_x, sx_at_y(c, k) - sx_at_y(a, k) - from_y);
        w[c->at[k]] = sx_word(sx_clamp(sx_at_x(c, k) - sx_rest(s, 0) + dx), sx_clamp(sx_at_y(c, k) - sx_rest(s, 1) + dy));
        if (!sx_is_square(c)) continue;
        const int32_t rows = sx_row_of(c, a, k);        /* what an edge cuts off */
        if (rows) w[c->at[k] + 1u] -= (uint32_t)sx_rest(sx_word(rows, 0), 0) << 8;
    }
    if (sx_is_bar(op)) {
        const uint32_t to = c->w[c->words - 1u], was = a->w[a->words - 1u];
        const uint32_t s = sx_word((int32_t)(to & 0x3FFu) - (int32_t)(was & 0x3FFu), (int32_t)(to >> 16 & 0x1FFu) - (int32_t)(was >> 16 & 0x1FFu));
        w[c->words - 1u] = sx_word((int32_t)(to & 0x3FFu) - sx_rest(s, 0), (int32_t)(to >> 16 & 0x1FFu) - sx_rest(s, 1));
    }
    sx_light_between(w, c, a);
}

#ifdef SX_SPY                                           /* research (TP_SIXTY_GROWN=1): a piece that covers far more of the screen than in its own picture */
static float sx_on_screen(const PsxMotionCommand *c, const uint32_t *w, const sx_area *a) {
    int l = 9999, r = -9999, u = 9999, d = -9999;
    for (uint32_t k = 0; k < c->corners; ++k) {
        const int x = (int16_t)(w[c->at[k]] & 0xFFFFu) + a->ox, y = (int16_t)(w[c->at[k]] >> 16) + a->oy;
        if (x < l) l = x;
        if (x > r) r = x;
        if (y < u) u = y;
        if (y > d) d = y;
    }
    if (l < a->l - a->side) l = a->l - a->side;
    if (r > a->r + a->side) r = a->r + a->side;
    if (u < a->t) u = a->t;
    if (d > a->b) d = a->b;
    return r < l || d < u ? 0.0f : (float)((r - l + 1) * (d - u + 1));
}
static void sx_spy_grown(int older, const PsxMotionCommand *c, const uint32_t *w, const sx_point *o, const sx_area *a) {
    static int on = -1;
    if (on < 0) on = getenv("TP_SIXTY_GROWN") != NULL;
    if (!on || c->corners < 3u) return;
    const float own = sx_on_screen(c, c->w, a), now = sx_on_screen(c, w, a);
    if (now < own * 3.0f + 16000.0f) return;
    const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
    tp_log(TPL_SIXTY, "grown: picture %u, %s command %u, %08X, %.0f -> %.0f", sx_p1->serial, older ? "older" : "newer", (uint32_t)(c - p->command), c->w[0], own, now);
    for (uint32_t k = 0; k < c->corners; ++k) {
        const uint32_t i = sx_own(p, c->tag[k]), b = p->vertex[i].batch, twin = older ? sx_back[i] : sx_pair[i];
        const PsxMotionVertex *v = &p->vertex[i], *u = twin ? &(older ? sx_p1 : sx_p0)->vertex[twin - 1u] : NULL;
        tp_log(TPL_SIXTY, "grown:   %d,%d -> %d,%d%s; depth own %.0f, halfway %.0f, other %.0f; given %d %d %d (other %d %d %d); run %u of %u, at %08X, kind %d, scale %.2f", (int16_t)(c->w[c->at[k]] & 0xFFFFu), (int16_t)(c->w[c->at[k]] >> 16),
               (int16_t)(w[c->at[k]] & 0xFFFFu), (int16_t)(w[c->at[k]] >> 16), c->tag[k] & PSX_MOTION_BLENDED ? " blended" : "", o[k].q[2], o[k].p[2], u ? u->p[2] : -1.0f, v->v[0], v->v[1], v->v[2], u ? u->v[0] : 0, u ? u->v[1] : 0, u ? u->v[2] : 0,
               b, p->batch[b].count, p->batch[b].ra, older ? -1 : sx_kind[b], (older ? sx_scale0 : sx_scale1)[b]);
    }
}
#else
#define sx_spy_grown(older, c, w, o, a) ((void)0)
#endif

/* A command of the newer picture with its corners moved, drawn */
static void sx_move(const PsxMotionCommand *c, const sx_area *a) {
    uint32_t w[12], plain = 0;
    int32_t sum_x = 0, sum_y = 0, known = 0;
    int behind = 0, moved = 0;
    sx_point o[4];
    PsxMotionExact fine, *exact = NULL;
    memcpy(w, c->w, 4u * c->words);
    for (uint32_t k = 0; k < c->corners; ++k) {
        if (!c->tag[k]) { plain |= 1u << k; ++sx_plain; continue; }
        sx_corner(0, c->tag[k], &o[k], 0);
        sx_put(&w[c->at[k]], &o[k]);
        behind |= o[k].behind;
        sum_x += sx_int(o[k].at[2][0] - o[k].at[0][0]);
        sum_y += sx_int(o[k].at[2][1] - o[k].at[0][1]);
        ++known;
        if (c->tag[k] & PSX_MOTION_DERIVED) ++sx_derived; else ++sx_exact;
    }
    const uint32_t with = sx_flat[c - sx_p1->command], back = known ? 0u : sx_slide[c - sx_p1->command];
    if (with) sx_flat_between(w, c, &sx_p0->command[with - 1u], known ? sum_x / known : 0, known ? sum_y / known : 0);
    else if (back) for (uint32_t k = 0; k < c->corners; ++k)
        w[c->at[k]] = sx_word((int16_t)(w[c->at[k]] & 0xFFFFu) - sx_rest(back, 0), (int16_t)(w[c->at[k]] >> 16) - sx_rest(back, 1));
    if (known && plain && !with) for (uint32_t k = 0; k < c->corners; ++k)   /* a corner placed beside one that is known goes with it */
        if (plain & (1u << k)) w[c->at[k]] = sx_word(sx_clamp((int16_t)(w[c->at[k]] & 0xFFFFu) + sum_x / known),
                                                     sx_clamp((int16_t)(w[c->at[k]] >> 16) + sum_y / known));
    if (known && !plain && sx_twin[c - sx_p1->command]) sx_light_between(w, c, &sx_p0->command[sx_twin[c - sx_p1->command] - 1u]);
    if (sx_fine && c->corners) { exact = &fine; moved = sx_exact_corners(0, c, w, o, exact); }
    if (behind && c->corners >= 3u && !plain && !sx_show) {                 /* what is left of it in front of the camera */
        const int passed = sx_passed(o, c->corners) && !sx_older_shows(c);
        sx_spy(passed ? "near, passed" : "near", (uint32_t)(c - sx_p1->command), w, c);
        sx_draw_near(0, c, w, exact, o, a, !passed);
        return;
    }
    uint16_t thin = 0;
    const int away = c->corners >= 3u && !plain && sx_turned_away(0, c, o, &thin);
    if (away && !sx_older_shows(c)) {
        sx_spy("turned", (uint32_t)(c - sx_p1->command), w, c);             /* still facing away */
        ++sx_turned;
        return;
    }
    if (exact) exact->left_out = away ? 0u : thin;
    sx_spy("newer", (uint32_t)(c - sx_p1->command), w, c);
    if (sx_show && (c->w[0] >> 29) == 1u) { psx_motion_draw(w, sx_paint(c, w, sx_class(c)), 0xFFFFFFFFu); return; }
    if (c->corners >= 3u && !plain) {
        uint32_t was[4], is[4];
        sx_spy_grown(0, c, w, o, a);
        sx_cover_extra(0, c, w, o, a);
        for (uint32_t k = 0; k < c->corners; ++k) { was[k] = c->w[c->at[k]]; is[k] = w[c->at[k]]; }
        sx_close_slits(0, c, was, is, a);
    }
    if (c->corners >= 3u && sx_too_big(c, w) && !sx_too_big(c, c->w)) {
        if (exact && !plain) sx_draw_cut_fine(0, c, w, exact, o, a, 0); else sx_draw_cut(0, c, w, NULL, a);
        ++sx_cuts;
        return;
    }
    /* The scenery where the game drew it (the camera stands): all its corners are known exactly, so there is nothing to look up by its address */
    const int still = exact && c->corners && known == (int32_t)c->corners && exact->known == (1u << c->corners) - 1u && sx_scale1[o[0].b - sx_p1->batch] != 0.0f;
    sx_send(c, w, exact, moved, known && (moved || still || memcmp(w, c->w, 4u * c->words)) ? 0xFFFFFFFFu : c->addr);
}

/* ---- the edges: what the newer picture left out because the camera has turned away from it ---- */
static uint32_t sx_hash_last;                           /* as much of the table as these pictures need, - 1: a small one stays in the fast memory */
static uint32_t sx_names[SX_MAX_COMMAND][4];            /* p1's polygons by their vertices, each as sx_name has it */
static uint32_t sx_key(const uint32_t *name, uint32_t corners) {
    uint32_t h = corners;
    for (uint32_t k = 0; k < corners; ++k) h = (h ^ name[k]) * 0x9E3779B1u, h ^= h >> 15;
    return h & sx_hash_last;
}

/* A polygon's name: each corner's place in the world for the scenery that stands (its runs grow and shrink as blocks come and
 * go), else its vertex in the newer picture + 1, or a mix of them. 0: not a polygon known whole there */
static uint32_t sx_corner_name(const PsxMotionPicture *p, uint32_t tag, int depth) {
    const uint32_t i = (tag & PSX_MOTION_NUMBER) - 1u;
    if (depth > 8) return 0;
    if (!(tag & PSX_MOTION_BLENDED)) {
        const uint32_t twin = p == sx_p1 ? i + 1u : sx_back[i];
        int32_t w[3];
        if ((twin && sx_kind[sx_p1->vertex[twin - 1u].batch] == SX_FOUND) || !sx_place(p != sx_p1, tag, w, 0)) return twin;
        return (((uint32_t)w[0] * 0x9E3779B1u + (uint32_t)w[1]) * 0x85EBCA6Bu + (uint32_t)w[2]) * 0xC2B2AE35u | 0x40000000u;
    }
    const uint32_t a = sx_corner_name(p, p->blend[i].a, depth + 1), b = sx_corner_name(p, p->blend[i].b, depth + 1);
    return !a || !b ? 0u : ((a < b ? a * 0x9E3779B1u ^ b : b * 0x9E3779B1u ^ a) | 0x80000000u);
}

/* Is each vertex of an older corner found again in the newer picture? */
static int sx_paired(uint32_t tag, int depth) {
    const uint32_t i = (tag & PSX_MOTION_NUMBER) - 1u;
    if (!(tag & PSX_MOTION_BLENDED)) return sx_back[i] != 0u;
    return depth <= 8 && sx_paired(sx_p0->blend[i].a, depth + 1) && sx_paired(sx_p0->blend[i].b, depth + 1);
}

static int sx_name(const PsxMotionPicture *p, const PsxMotionCommand *c, uint32_t *name) {
    for (uint32_t k = 0; k < c->corners; ++k) if (!c->tag[k] || !(name[k] = sx_corner_name(p, c->tag[k], 0))) return 0;
    return c->corners && (c->w[0] >> 29) == 1u;
}

/* A vertex of the older picture, in front of the newer picture's camera (there) and of the extra one's (half) */
static float sx_carry(uint32_t i, float *there, float *half) {
    const PsxMotionVertex *u = &sx_p0->vertex[i];
    float q0[3], q[3];
    if (sx_back[i]) {
        const sx_spot *s = sx_vertex(sx_back[i] - 1u);
        const float to = sx_from(sx_p0, i, &sx_c0, q0) / s->scale;          /* at this picture's scale */
        for (int j = 0; j < 3; ++j) { there[j] = sx_p1->vertex[sx_back[i] - 1u].p[j] * to; half[j] = s->p[j] * to; }
        return to * s->scale;
    }
    const float scale = sx_from(sx_p0, i, &sx_c0, q0);
    const uint32_t beside = sx_beside(sx_p0, i);        /* 0: the newer picture has nothing of that run */
    float was[3], scale1;
    if (beside && sx_kind[sx_p1->vertex[sx_back[beside - 1u] - 1u].batch] == SX_FOUND) {
        const uint32_t twin = sx_back[beside - 1u] - 1u;
        if (sx_there(sx_p0, i, beside - 1u, there, q, &scale1) && scale1 == scale) {
            const int spun = sx_unspun(sx_p1->vertex[twin].batch, q, q0, was);
            sx_halfway(there, q, scale, spun ? was : u->p, q0, scale, half);
            return scale;
        }
        const sx_spot *s = sx_vertex(twin);
        if (s->scale == scale) {
            for (int j = 0; j < 3; ++j) { const float o = u->p[j] - sx_p0->vertex[beside - 1u].p[j]; there[j] = sx_p1->vertex[twin].p[j] + o; half[j] = s->p[j] + o; }
            return scale;
        }
    }
    sx_turn(sx_c0.r, q0, was);
    for (int j = 0; j < 3; ++j) q[j] = q0[j] + sx_c0.c[j] - sx_c1.c[j];
    sx_turn(sx_c1.r, q, there);
    for (int j = 0; j < 3; ++j) q[j] = q0[j] + sx_c0.c[j] - sx_cm.c[j];
    sx_turn(sx_cm.r, q, half);
    for (int j = 0; j < 3; ++j) { there[j] = u->p[j] + (there[j] - was[j]) * scale; half[j] = u->p[j] + (half[j] - was[j]) * scale; }
    return scale;
}

/* ---- the place of such a polygon in the drawing order: over what it lay over in its own picture, under what lay over it ---- */
typedef struct { int16_t l, t, r, b; uint32_t from, to; } sx_layer;     /* an older polygon on its own screen; drawn before command to, not before from */
static sx_layer *sx_layers;                             /* by p0's command; from 0: the newer picture does not have it */

/* Is there a side of triangle a with all of b beyond it? Sharing an edge, or a pixel's width, is no lying over */
static int sx_beyond(const int32_t (*a)[2], const int32_t (*b)[2]) {
    for (int k = 0; k < 3; ++k) {
        const int32_t *p = a[k], *q = a[(k + 1) % 3], *o = a[(k + 2) % 3];
        const int64_t x = q[0] - p[0], y = q[1] - p[1], side = x * (o[1] - p[1]) - y * (o[0] - p[0]);
        const int64_t width = (x < 0 ? -x : x) + (y < 0 ? -y : y);
        int out = 1;
        if (!side) return 1;                            /* a line covers nothing */
        for (int j = 0; j < 3 && out; ++j) {
            const int64_t d = x * (b[j][1] - p[1]) - y * (b[j][0] - p[0]);
            out = (side < 0 ? -d : d) <= width;
        }
        if (out) return 1;
    }
    return 0;
}

static int sx_lies_over(const PsxMotionCommand *c, const PsxMotionCommand *d) {
    int32_t p[4][2], q[4][2];
    for (uint32_t k = 0; k < c->corners; ++k) { p[k][0] = (int16_t)(c->w[c->at[k]] & 0xFFFFu); p[k][1] = (int16_t)(c->w[c->at[k]] >> 16); }
    for (uint32_t k = 0; k < d->corners; ++k) { q[k][0] = (int16_t)(d->w[d->at[k]] & 0xFFFFu); q[k][1] = (int16_t)(d->w[d->at[k]] >> 16); }
    for (uint32_t i = 0; i + 3u <= c->corners; ++i) for (uint32_t j = 0; j + 3u <= d->corners; ++j)
        if (!sx_beyond(p + i, q + j) && !sx_beyond(q + j, p + i)) return 1;
    return 0;
}

static int sx_boxed;                                    /* the older polygons' boxes are known: they are the same at every moment */
static void sx_order_extras(void) {
    uint32_t e = 0;
    if (!sx_extras) return;
    for (uint32_t i = sx_boxed ? sx_p0->commands : 0u; i < sx_p0->commands; ++i) {
        const PsxMotionCommand *c = &sx_p0->command[i];
        sx_layer *y = &sx_layers[i];
        if ((c->w[0] >> 29) != 1u) continue;
        y->l = y->t = 32767; y->r = y->b = -32768;
        for (uint32_t k = 0; k < c->corners; ++k) {
            const int16_t x = (int16_t)(c->w[c->at[k]] & 0xFFFFu), v = (int16_t)(c->w[c->at[k]] >> 16);
            if (x < y->l) y->l = x;
            if (x > y->r) y->r = x;
            if (v < y->t) y->t = v;
            if (v > y->b) y->b = v;
        }
    }
    sx_boxed = 1;
    for (; e < sx_extras; ++e) {
        const uint32_t i = sx_extra[e].command;
        const sx_layer own = sx_layers[i];
        uint32_t low = 0, high = sx_p1->commands;
        for (uint32_t j = 0; j < sx_p0->commands; ++j) {
            const sx_layer *y = &sx_layers[j];
            if (!y->from || y->l >= own.r || y->r <= own.l || y->t >= own.b || y->b <= own.t || j == i) continue;
            if (j < i ? y->from <= low : y->to >= high) continue;        /* says nothing new */
            if (j > i && y->to == ~0u) continue;                          /* another one of these: it comes after this one */
            if (!sx_lies_over(&sx_p0->command[i], &sx_p0->command[j])) continue;
            if (j < i) low = y->from; else high = y->to;
        }
        uint32_t at = sx_extra[e].before;
        if (at > high) at = high;
        if (at < low) at = low;
        sx_extra[e].before = at;
        sx_layers[i].from = at;
    }
}

/* A see-through piece without a texture is mixed the way the last drawing mode says: the game's E1 command, or the texture page of
 * the polygon drawn before it. So what is put in between, or left out, must not change that (the sword's trail had dark pieces) */
static uint32_t sx_mode_after(uint32_t mode, const PsxMotionCommand *c) {
    const uint32_t op = c->w[0] >> 24;
    if (op == 0xE1u) return c->w[0];
    if (!mode || (op & 0xE4u) != 0x24u) return mode;    /* 0: not known yet */
    return (mode & ~0x9FFu) | ((c->w[op & 0x10u ? 5 : 4] >> 16) & 0x9FFu);
}
static int sx_by_mode(uint32_t op) { return op >= 0x60u ? (op & 6u) != 0u : op >= 0x40u ? (op & 2u) != 0u : (op & 6u) == 2u; }

static uint32_t sx_seen0, sx_seen1;                     /* polygons of the scenery in the older and in the newer picture */

/* All of the scenery gone at once, or there at once, the camera where it was: a cut like any other. The race track goes when the results
 * begin, a level when the teleporter's flight does: 295 to 501 polygons in one picture, none in the other. (While the game is played at least
 * a seventh of them stays. In the deep below a level there are up to 114, in both pictures, and they travel with the camera) */
static int sx_other_scene(void) {
    return (sx_seen0 >= 100u && sx_seen1 * 20u < sx_seen0) || (sx_seen1 >= 100u && sx_seen0 * 20u < sx_seen1);
}

static void sx_find_missing(void) {
    uint32_t name[4], last = 0;
    sx_missing_n = sx_seen0 = sx_seen1 = 0;
    sx_mode = 0;
    sx_boxed = 0;
    for (sx_hash_last = 1023u; sx_hash_last < sx_p1->commands * 4u && sx_hash_last < SX_HASH - 1u;) sx_hash_last = sx_hash_last * 2u + 1u;
    memset(sx_hash, 0, (sx_hash_last + 1u) * sizeof *sx_hash);
    memset(sx_twin, 0, sx_p1->commands * sizeof *sx_twin);
    memset(sx_layers, 0, sx_p0->commands * sizeof *sx_layers);
    for (uint32_t i = 0; i < sx_p1->commands; ++i) {
        const PsxMotionCommand *c = &sx_p1->command[i];
        if ((c->w[0] >> 29) != 1u) continue;
        if (!last) last = i + 1u;
        if (!sx_name(sx_p1, c, sx_names[i])) continue;
        const uint32_t run = sx_p1->vertex[sx_own(sx_p1, c->tag[0])].batch;
        sx_seen1 += sx_scale1[run] != 0.0f && !sx_is_sky(0, run);
        uint32_t h = sx_key(sx_names[i], c->corners);
        for (int tries = 0; sx_hash[h] && tries < 64; ++tries) h = (h + 1u) & sx_hash_last;
        if (!sx_hash[h]) sx_hash[h] = i + 1u;
    }
    if (!last) return;
    --last;                                             /* the first polygon of all */
    for (uint32_t i = 0; i < sx_p0->commands; ++i) {
        const PsxMotionCommand *c = &sx_p0->command[i];
        const uint32_t mode = sx_mode;
        sx_mode = sx_mode_after(mode, c);
        uint32_t all = 1;
        if ((c->w[0] >> 29) != 1u) continue;
        for (uint32_t k = 0; k < c->corners; ++k) all &= c->tag[k] != 0u;
        if (!all || !c->corners) { sx_spy_bare(i, c); continue; }
        if (sx_name(sx_p0, c, name)) {
            uint32_t h = sx_key(name, c->corners), at = 0;
            const uint32_t run = sx_p0->vertex[sx_own(sx_p0, c->tag[0])].batch;
            sx_seen0 += sx_scale0[run] != 0.0f && !sx_is_sky(1, run);
            for (int tries = 0; sx_hash[h] && tries < 64; ++tries, h = (h + 1u) & sx_hash_last) {
                const PsxMotionCommand *d = &sx_p1->command[sx_hash[h] - 1u];
                if (d->corners != c->corners || memcmp(sx_names[sx_hash[h] - 1u], name, 4u * c->corners) != 0) continue;
                if (!at) at = sx_hash[h];
                if (sx_twin[sx_hash[h] - 1u] || (d->w[0] ^ c->w[0]) >> 24) continue;       /* two on the same corners: a wall and the light on it */
                at = sx_hash[h];
                break;
            }
            if (at) {                                   /* the newer picture has it */
                uint32_t paired = 1;
                sx_spy_old("named", i, c);
                sx_twin[at - 1u] = i + 1u;
                sx_layers[i].from = at;                 /* what lay over this comes after it, */
                sx_layers[i].to = at - 1u;              /* what lay under it before it */
                for (uint32_t k = 0; k < c->corners; ++k) paired &= (uint32_t)sx_paired(c->tag[k], 0);
                if (paired) last = at;                  /* a first guess; one whose run changed has often changed its place in the order too */
                continue;
            }
        }
        sx_missing[sx_missing_n].command = i; sx_missing[sx_missing_n].mode = mode; sx_missing[sx_missing_n++].last = last;
    }
}

/* Which of them this extra picture shows, and where */
static void sx_find_extras(const sx_area *a) {
    sx_extras = 0;
    for (uint32_t m = 0; m < sx_missing_n; ++m) sx_layers[sx_missing[m].command].from = sx_layers[sx_missing[m].command].to = 0u;
    for (uint32_t m = 0; m < sx_missing_n; ++m) {
        const uint32_t i = sx_missing[m].command, mode = sx_missing[m].mode, last = sx_missing[m].last;
        const PsxMotionCommand *c = &sx_p0->command[i];
        uint32_t out1 = ~0u, outm = ~0u, past = 0, behind = 0;
        sx_point o[4];
        const sx_mark *same[4];
        for (uint32_t k = 0; k < c->corners; ++k) {
            sx_corner(1, c->tag[k], &o[k], 0);
            if ((same[k] = sx_same_corner(c->tag[k], &o[k])) != NULL) for (int j = 1; j < 3; ++j) {     /* it fits the pieces that are there */
                const uint32_t at = j == 1 ? same[k]->was : same[k]->is;
                const int exact = j == 2 && sx_fine && same[k]->at[0] != PSX_MOTION_NOWHERE;
                o[k].at[j][0] = exact ? (float)same[k]->at[0] / 65536.0f : (float)(int16_t)(at & 0xFFFFu);
                o[k].at[j][1] = exact ? (float)same[k]->at[1] / 65536.0f : (float)(int16_t)(at >> 16);
            }
            out1 &= sx_outside(a, o[k].at[1]);
            outm &= sx_outside(a, o[k].at[2]);
            past |= sx_outside(a, o[k].at[1]) | (o[k].gone ? 16u : 0u);
            behind |= (uint32_t)o[k].behind;
        }
        if ((c->w[0] >> 25) & 1u) past = 0;             /* see-through: twice would show */
        if ((outm && !behind) || sx_extras >= SX_MAX_EXTRA) { sx_spy_old("outside", i, c); continue; }       /* cut in front of the camera it may reach in */
        const int face = sx_faces(o, 0, c->corners);
        if (!out1 && !past && face * sx_faces(o, 1, c->corners) >= 0) { sx_spy_old("in view", i, c); continue; }     /* all of it is in view: it left for a reason
                                                                                      * of the game's own. Past the edge it may be
                                                                                      * there split up, without the pieces outside */
        uint16_t thin = 0;
        if (behind ? sx_passed(o, c->corners) : sx_turned_away(1, c, o, &thin)) { sx_spy_old("turned", i, c); continue; }
        sx_spy_old("taken", i, c);
        for (uint32_t k = 0; k < c->corners; ++k) {
            sx_extra[sx_extras].sxy[k] = c->w[c->at[k]];
            if (same[k]) sx_extra[sx_extras].sxy[k] = same[k]->is; else sx_put(&sx_extra[sx_extras].sxy[k], &o[k]);
            sx_extra[sx_extras].was[k] = sx_word(sx_clamp(sx_int(o[k].at[1][0])), sx_clamp(sx_int(o[k].at[1][1])));
        }
        PsxMotionExact *exact = &sx_extra_exact[sx_extras];
        exact->known = exact->left_out = 0;
        if (sx_fine) {
            uint32_t v[12];
            memcpy(v, c->w, 4u * c->words);
            for (uint32_t k = 0; k < c->corners; ++k) v[c->at[k]] = sx_extra[sx_extras].sxy[k];
            (void)sx_exact_corners(1, c, v, o, exact);
            exact->left_out = thin;
            for (uint32_t k = 0; k < c->corners; ++k)                       /* bit for bit where the pieces beside it are */
                if (same[k] && (exact->known >> k & 1u) && same[k]->at[0] != PSX_MOTION_NOWHERE) { exact->at[k][0] = same[k]->at[0]; exact->at[k][1] = same[k]->at[1]; }
        }
        for (uint32_t k = 0; k < c->corners; ++k) {
            int32_t w[3];
            if (!same[k] && sx_place(1, c->tag[k], w, 0))
                sx_mark_corner(w, sx_extra[sx_extras].was[k], sx_extra[sx_extras].sxy[k], exact->known >> k & 1u ? exact->at[k] : sx_nowhere);
        }
        sx_extra[sx_extras].command = i;
        sx_extra[sx_extras].behind = behind;
        sx_extra[sx_extras].mode = sx_by_mode(c->w[0] >> 24) ? mode : 0u;
        sx_extra[sx_extras++].before = last;
        sx_layers[i].from = 1u;                         /* sx_order_extras puts it right */
        sx_layers[i].to = ~0u;
    }
    sx_order_extras();
    memset(sx_first, 0, (sx_p1->commands + 1u) * sizeof *sx_first);
    for (uint32_t e = sx_extras; e-- > 0;) { sx_extra[e].next = sx_first[sx_extra[e].before]; sx_first[sx_extra[e].before] = e + 1u; }
}

/* ---- research: the presented pictures to a file, the comparison ---- */
static int sx_read(int x, int y, int w, int h, uint16_t *out) {
    extern int gl_renderer_fbo_peek(int x, int y, int w, int h, uint16_t *out);
    extern int gr_backend(void);
    extern uint16_t gpu_vram_peek(int x, int y);
    if (gr_backend() == 1) return gl_renderer_fbo_peek(x, y, w, h, out);
    for (int r = 0; r < h; ++r) for (int c = 0; c < w; ++c) out[r * w + c] = gpu_vram_peek(x + c, y + r);
    return 1;
}

static int sx_whole(int x, int y, int w, int h, uint16_t *px) {        /* a picture with its sides: its width, 0 when it cannot be read */
    extern int gr_scale(void);
    extern int gr_render_wide_display(uint32_t *out, int pitch, int base_x, int disp_y, int disp_h);
    const int full = w + 2 * psx_motion_margin(), S = gr_scale();
    if (full > 1024 || h > 512) return 0;
    if (full == w) return sx_read(x, y, w, h, px) ? w : 0;
    (void)sx_read(x, y, 1, 1, px);                      /* draws what still waits in the renderer: the read below does not */
    uint32_t *all = (uint32_t *)malloc((size_t)full * (size_t)h * (size_t)S * (size_t)S * 4u);      /* native widescreen: a surface of its own */
    if (!all) return 0;
    const int ok = gr_render_wide_display(all, full * S * 4, x, y, h);
    if (ok) for (int r = 0; r < h; ++r) for (int c = 0; c < full; ++c) {
        const uint32_t q = all[(size_t)(r * S) * (size_t)(full * S) + (size_t)(c * S)];
        px[r * full + c] = (uint16_t)(((q >> 19) & 31u) | ((q >> 11) & 31u) << 5 | ((q >> 3) & 31u) << 10);
    }
    free(all);
    return ok ? full : 0;
}

static void sx_dump_picture(int x, int y, int w, int h, int extra) {
    static uint16_t px[1024 * 512];
    if (!sx_dump || !(w = sx_whole(x, y, w, h, px))) return;
    const uint32_t head[4] = { 0x58495354u, (uint32_t)w | (uint32_t)h << 16, sx_p1 ? sx_p1->serial : 0u, (uint32_t)extra };
    fwrite(head, 4, 4, sx_dump);
    fwrite(px, 2, (size_t)w * (size_t)h, sx_dump);
}

#ifdef SX_SPY
/* TP_SIXTY_HOLES=<pixels>: where the extra picture is black and both of the game's own are not, and what should be there */
static uint16_t sx_px[3][1024 * 512];                   /* the older picture, the newer one, the extra one */
static void sx_hole(int w, int h, const sx_area *a) {
    static int least = -1, shown;
    if (least < 0) least = getenv("TP_SIXTY_HOLES") ? atoi(getenv("TP_SIXTY_HOLES")) : 0;
    if (!least || shown >= 60) return;
    int all = 0, best = 0, bx = 0, by = 0;
    static uint16_t deep[1024 * 512];                   /* how far into the hole, from the top left */
    static uint8_t near_black[1024 * 512], across[1024 * 512];
    memset(across, 0, sizeof across);
    memset(near_black, 0, sizeof near_black);
    for (int r = 0; r < h; ++r) for (int c = 0; c < w; ++c) {           /* within 5 of something black in either of the game's own: it moved */
        const int i = r * w + c;
        if ((sx_px[0][i] & 0x7FFFu) && (sx_px[1][i] & 0x7FFFu)) continue;
        for (int k = c < 5 ? -c : -5; k <= 5 && c + k < w; ++k) across[i + k] = 1;
    }
    for (int r = 0; r < h; ++r) for (int c = 0; c < w; ++c)
        if (across[r * w + c]) for (int k = r < 5 ? -r : -5; k <= 5 && r + k < h; ++k) near_black[(r + k) * w + c] = 1;
    for (int r = 0; r < h; ++r) for (int c = 0; c < w; ++c) {
        const int i = r * w + c, in = !(sx_px[2][i] & 0x7FFFu) && !near_black[i];
        const int up = r ? deep[i - w] : 0, left = c ? deep[i - 1] : 0, both = r && c ? deep[i - w - 1] : 0;
        deep[i] = (uint16_t)(in ? 1 + (up < left ? (up < both ? up : both) : (left < both ? left : both)) : 0);
        all += in;
        if (deep[i] > best) { best = deep[i]; bx = c - best / 2; by = r - best / 2; }
    }
    if (all < least || best < 4 || fabsf(sx_c1.c[0]) + fabsf(sx_c1.c[1]) < 1000.0f) return;     /* the last: outside the level */
    ++shown;
    spy[0] = (int)sx_p1->serial; spy[1] = bx - a->side; spy[2] = by; spy_near = 0;
    tp_log(TPL_SIXTY, "hole: picture %u, %d pixels, a square of %d around %d,%d; cameras %.0f %.0f %.0f, %.0f %.0f %.0f", sx_p1->serial, all, best, spy[1], spy[2],
           sx_c0.c[0], sx_c0.c[1], sx_c0.c[2], sx_c1.c[0], sx_c1.c[1], sx_c1.c[2]);
    const uint32_t extras = sx_extras;
    sx_find_extras(a);                                  /* once more, telling */
    if (extras != sx_extras) tp_log(TPL_SIXTY, "hole: %u extras, now %u", extras, sx_extras);
    for (uint32_t i = 0; i < sx_p1->commands; ++i) {
        const PsxMotionCommand *c = &sx_p1->command[i];
        uint32_t v[12];
        sx_point o;
        if ((c->w[0] >> 29) != 1u) continue;
        memcpy(v, c->w, 4u * c->words);
        for (uint32_t k = 0; k < c->corners; ++k) if (c->tag[k]) { sx_corner(0, c->tag[k], &o, 0); sx_put(&v[c->at[k]], &o); }
        sx_spy("newer", i, v, c);
    }
    static int lists;
    if (all > 1000 && lists++ < 4) for (int older = 0; older < 2; ++older) {     /* both lists whole */
        const PsxMotionPicture *p = older ? sx_p0 : sx_p1;
        for (uint32_t i = 0; i < p->commands; ++i) {
            const PsxMotionCommand *c = &p->command[i];
            char s[400]; int n = 0;
            for (uint32_t k = 0; k < c->corners; ++k) {
                sx_point o;
                n += snprintf(s + n, sizeof s - (size_t)n, " %d,%d", (int16_t)(c->w[c->at[k]] & 0xFFFFu), (int16_t)(c->w[c->at[k]] >> 16));
                if (!c->tag[k]) { n += snprintf(s + n, sizeof s - (size_t)n, ">-"); continue; }
                sx_corner(older, c->tag[k], &o, 0);
                const uint32_t j = sx_own(p, c->tag[k]);
                n += snprintf(s + n, sizeof s - (size_t)n, ">%.0f,%.0f:%u:%u%s", o.at[2][0], o.at[2][1], j, older ? sx_back[j] : sx_pair[j], c->tag[k] & PSX_MOTION_BLENDED ? "b" : "");
            }
            tp_log(TPL_SIXTY, "list %u %s %u %08X at %08X%s", sx_p1->serial, older ? "old" : "new", i, c->w[0], c->addr, s);
        }
    }
    spy[0] = 0; spy_near = 1;
}
#endif

static void sx_compare(int ax, int ay, int bx, int by, int w, int h) {
    static uint16_t a[1024 * 512], b[1024 * 512];
    if (w > 1024 || h > 512 || !sx_read(ax, ay, w, h, a) || !sx_read(bx, by, w, h, b)) return;
    uint32_t differ = 0;
    for (int i = 0; i < w * h; ++i) differ += (a[i] & 0x7FFFu) != (b[i] & 0x7FFFu);
    ++sx_same_n;
    sx_same_px += differ;
    sx_same_all += (unsigned long)w * (unsigned long)h;
    if (sx_same_n <= 5u || sx_same_n % 100u == 0u)
        tp_log(TPL_SIXTY, "test %d: %u of %d pixels differ from the game's own (all so far %.3f%%)", sx_test, differ, w * h,
               100.0 * (double)sx_same_px / (double)sx_same_all);
}

/* Research (TP_SIXTY_LOG=1): which routines projected the newer picture's vertices, and what they gave */
static void sx_report(void) {
    struct { uint32_t ra, batches, vertices, corners, derived, found, lost; } t[48];
    uint32_t n = 0, bare[256] = {0};
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        uint32_t k = 0;
        while (k < n && t[k].ra != b->ra) ++k;
        if (k == n) { if (n == 48u) continue; memset(&t[n], 0, sizeof t[0]); t[n++].ra = b->ra; }
        ++t[k].batches;
        t[k].vertices += b->count;
        t[k].found += sx_kind[i] == SX_FOUND;
        t[k].lost += sx_kind[i] == SX_LOST;
    }
    for (uint32_t i = 0; i < sx_p1->commands; ++i) {
        const PsxMotionCommand *c = &sx_p1->command[i];
        for (uint32_t j = 0; j < c->corners; ++j) {
            if (!c->tag[j]) { ++bare[c->w[0] >> 24]; continue; }
            const uint32_t ra = sx_p1->batch[sx_p1->vertex[sx_own(sx_p1, c->tag[j])].batch].ra;
            for (uint32_t k = 0; k < n; ++k) if (t[k].ra == ra) { ++t[k].corners; t[k].derived += (c->tag[j] & PSX_MOTION_DERIVED) != 0u; break; }
        }
    }
    float back[3], q[3];
    for (int k = 0; k < 3; ++k) q[k] = -sx_p1->user[12 + k];
    sx_turn(sx_c1.inv, q, back);
    tp_log(TPL_SIXTY, "picture %u: %u commands, %u vertices, %u batches; camera %.0f %.0f %.0f (from its matrix %.1f %.1f %.1f)", sx_p1->serial,
           sx_p1->commands, sx_p1->vertices, sx_p1->batches, sx_c1.c[0], sx_c1.c[1], sx_c1.c[2], back[0], back[1], back[2]);
    for (uint32_t k = 0; k < n; ++k)
        tp_log(TPL_SIXTY, "  from %08X: %u batches (%u found, %u lost), %u vertices, %u corners, %u of them derived", t[k].ra, t[k].batches,
               t[k].found, t[k].lost, t[k].vertices, t[k].corners, t[k].derived);
    for (uint32_t k = 0; k < 256u; ++k) if (bare[k]) tp_log(TPL_SIXTY, "  no origin: %u corners in commands %02X", bare[k], k);
#ifdef SX_SPY                                           /* research: each batch, its pairs and how far they went on screen */
    for (uint32_t i = 0; i < sx_p1->batches; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        uint32_t pairs = 0, other = 0, went = 0;
        for (uint32_t k = b->first; k < b->first + b->count; ++k) if (sx_pair[k]) {
            const PsxMotionVertex *v = &sx_p1->vertex[k], *u = &sx_p0->vertex[sx_pair[k] - 1u];
            const uint32_t d = (uint32_t)(abs((int16_t)(v->sxy & 0xFFFFu) - (int16_t)(u->sxy & 0xFFFFu)) + abs((int16_t)(v->sxy >> 16) - (int16_t)(u->sxy >> 16)));
            ++pairs; other += memcmp(v->v, u->v, sizeof v->v) != 0; if (d > went) went = d;
        }
        tp_log(TPL_SIXTY, "  batch %u from %08X: %u vertices, kind %u, scale %.2f, at %d %d %d: %u pairs, %u with other numbers, furthest %u", i, b->ra, b->count, sx_kind[i], sx_scale1[i], b->tr[0], b->tr[1], b->tr[2], pairs, other, went);
    }
#endif
#ifdef PSX_MOTION_WHY
    for (uint32_t i = 0, shown = 0; i < sx_p1->batches && shown < 6u; ++i) {
        const PsxMotionBatch *b = &sx_p1->batch[i];
        char line[300];
        int at = 0;
        uint32_t bare = 0;
        for (uint32_t k = b->first; k < b->first + b->count; ++k) bare += !sx_pair[k];
        if (sx_kind[i] == SX_STATIC || !bare) continue;
        ++shown;
        tp_log(TPL_SIXTY, "  %u of %u without a pair, matrix %d %d %d / %d %d %d / %d %d %d, %d %d %d", bare, b->count, b->rt[0], b->rt[1], b->rt[2],
               b->rt[3], b->rt[4], b->rt[5], b->rt[6], b->rt[7], b->rt[8], b->tr[0], b->tr[1], b->tr[2]);
        for (uint32_t j = 0; j < sx_p0->batches && at < 220; ++j) {
            const PsxMotionBatch *a = &sx_p0->batch[j];
            if (a->ra != b->ra) continue;
            float w1[3], w0[3];
            sx_world(sx_p1, b->first, &sx_c1, w1);
            sx_world(sx_p0, a->first, &sx_c0, w0);
            at += snprintf(line + at, sizeof line - (size_t)at, " %u%s %.0f/%.0f", a->count, sx_used[j] ? "u" : "", sqrtf(sx_apart(w1, w0)),
                           sqrtf(sx_apart(sx_p1->vertex[b->first].p, sx_p0->vertex[a->first].p)));
        }
        tp_log(TPL_SIXTY, "  not found: %08X, %u vertices, at %.0f %.0f %.0f; the older picture's (count, world/view distance):%s", b->ra, b->count,
               sx_p1->vertex[b->first].p[0], sx_p1->vertex[b->first].p[1], sx_p1->vertex[b->first].p[2], at ? line : " none");
    }
    struct { uint32_t why, op, corners, beside; } l[24];
    n = 0;
    for (uint32_t i = 0; i < sx_p1->commands; ++i) {
        const PsxMotionCommand *c = &sx_p1->command[i];
        uint32_t known = 0, k;
        for (uint32_t j = 0; j < c->corners; ++j) known += c->tag[j] != 0u;
        for (uint32_t j = 0; j < c->corners; ++j) {
            if (c->tag[j]) continue;
            for (k = 0; k < n && (l[k].why != c->why[j] || l[k].op != c->w[0] >> 24); ++k) {}
            if (k == n) { if (n == 24u) continue; l[n].why = c->why[j]; l[n].op = c->w[0] >> 24; l[n].corners = l[n].beside = 0; ++n; }
            ++l[k].corners;
            l[k].beside += known != 0u;
        }
    }
    for (uint32_t k = 0; k < n; ++k) tp_log(TPL_SIXTY, "  lost by %08X: %u corners in %02X, %u of them beside a known one", l[k].why, l[k].corners, l[k].op, l[k].beside);
#endif
}

#ifdef PSX_MOTION_WHY
/* TP_SIXTY_AT=<picture>: its polygons with a worked-out corner that is no blend */
static void sx_look(void) {
    static uint32_t at = 0xFFFFFFFFu;
    if (at == 0xFFFFFFFFu) at = getenv("TP_SIXTY_AT") ? (uint32_t)atoi(getenv("TP_SIXTY_AT")) : 0u;
    if (!at || sx_p1->serial != at) return;
    for (uint32_t i = 0, shown = 0; i < sx_p1->commands && shown < 6u; ++i) {
        const PsxMotionCommand *c = &sx_p1->command[i];
        uint32_t odd = 0;
        if ((c->w[0] >> 29) != 1u) continue;
        for (uint32_t k = 0; k < c->corners; ++k) odd += (c->tag[k] >> 30) == 2u;
        if (!odd) continue;
        ++shown;
        tp_log(TPL_SIXTY, "look: command %u of %u, %08X from %08X", i, sx_p1->commands, c->w[0], c->addr);
        for (uint32_t k = 0; k < c->corners; ++k) {
            const uint32_t j = c->tag[k] ? sx_own(sx_p1, c->tag[k]) : 0u;
            const PsxMotionVertex *v = &sx_p1->vertex[j];
            tp_log(TPL_SIXTY, "look:   corner %d,%d tag %08X vertex %d,%d given %d %d %d in front %.0f %.0f %.0f ra %08X", (int16_t)(c->w[c->at[k]] & 0xFFFFu), (int16_t)(c->w[c->at[k]] >> 16), c->tag[k],
                   (int16_t)(v->sxy & 0xFFFFu), (int16_t)(v->sxy >> 16), v->v[0], v->v[1], v->v[2], v->p[0], v->p[1], v->p[2], sx_p1->batch[v->batch].ra);
        }
    }
}
#endif

/* Research (TP_SIXTY_SHOW=1): a polygon in one flat colour, by what it counts as */
static uint32_t sx_class(const PsxMotionCommand *c) {   /* BGR */
    uint32_t bare = 0, derived = 0, kind = SX_STATIC;
    for (uint32_t k = 0; k < c->corners; ++k) {
        if (!c->tag[k]) { ++bare; continue; }
        derived += (c->tag[k] & (PSX_MOTION_DERIVED | PSX_MOTION_BLENDED)) == PSX_MOTION_DERIVED;
        const uint32_t i = sx_own(sx_p1, c->tag[k]), b = sx_p1->vertex[i].batch;
        if (sx_kind[b] == SX_LOST || (sx_kind[b] == SX_FOUND && !sx_pair[i])) kind = SX_LOST;
        else if (sx_kind[b] == SX_FOUND && kind == SX_STATIC) kind = SX_FOUND;
    }
    if (bare == c->corners) return 0xFF4040u;           /* blue: no origin, stays where it is */
    if (bare || derived) return 0x00A0FFu;              /* orange: part of it worked out */
    return kind == SX_STATIC ? 0x909090u : kind == SX_FOUND ? 0x20C020u : 0x2020FFu;      /* grey stands, green moves, red not found */
}

static int sx_paint(const PsxMotionCommand *c, uint32_t *w, uint32_t bgr) {
    const uint32_t dim = 8u + (((uint32_t)(uintptr_t)c >> 4) * 0x9E3779B1u >> 29);        /* so that neighbours differ */
    uint32_t o[5] = { c->corners == 4u ? 0x28000000u : 0x20000000u };
    for (int k = 0; k < 3; ++k) o[0] |= (((bgr >> (8 * k)) & 0xFFu) * dim / 15u) << (8 * k);
    for (uint32_t k = 0; k < c->corners; ++k) o[1u + k] = w[c->at[k]];
    memcpy(w, o, 4u * (1u + c->corners));
    return (int)(1u + c->corners);
}

/* ---- the extra picture ---- */
/* Where the extra picture had nothing at all although both of the game's own have something there (a sliver beside a wall that
 * almost touches the camera, a corner of the sky that neither of them needed): not black, but what the older picture had. Black everywhere else, in the clearing's place */
static void sx_clear_but(const uint8_t *keep, uint32_t bgr, const sx_area *a) {
    const float wide = (float)(a->r - a->l + 2 * a->side) / (float)(SX_ACROSS - 1), high = (float)(a->b - a->t) / (float)(SX_DOWN - 1);
    for (int j = 0; j < SX_DOWN; ++j) for (int i = 0; i < SX_ACROSS; ++i) {
        const int from = i;
        while (i < SX_ACROSS && !keep[j * SX_ACROSS + i]) ++i;
        if (i == from) continue;
        const int32_t l = (int32_t)floorf(((float)from - 0.5f) * wide) - a->side + a->l - a->ox, r = (int32_t)floorf(((float)i - 0.5f) * wide) - a->side + a->l - a->ox;
        const int32_t u = (int32_t)floorf(((float)j - 0.5f) * high) + a->t - a->oy, d = (int32_t)floorf(((float)j + 0.5f) * high) + a->t - a->oy;
        const uint32_t w[5] = { 0x28000000u | bgr, sx_word(l, u), sx_word(r, u), sx_word(l, d), sx_word(r, d) };
        psx_motion_draw(w, 5, 0xFFFFFFFFu);
    }
}

/* The extra picture. dx, dy: from the newer picture's area to the older one's; keep: the grid's cells that are not cleared, or NULL */
static void sx_draw_all(const sx_area *a1, int32_t dx, int32_t dy, const uint8_t *keep) {
    uint32_t mode = sx_mode, now = 0u;                  /* the drawing mode the game's own list has here, and the one that is set */
    uint32_t clear = keep ? 0x01000000u : 0u;           /* its colour, and that it is still to do */
    for (int i = 0; i < SX_ACROSS * SX_DOWN; ++i) sx_deep[2][i] = SX_NONE;
    memset(sx_edge[2], 0, sizeof sx_edge[2]);
    uint32_t v[12];
    if (sx_fine) for (uint32_t i = 0; i < sx_p1->thins; ++i) {               /* where its neighbours will be, so that they close it */
        int32_t at[3][2];
        int known = 1;
        uint32_t out = 15u;                             /* all three beyond the same side: so is the edge its neighbour would close */
        for (int k = 0; k < 3; ++k) {
            const sx_spot *s = sx_vertex(sx_p1->thin[i][k] - 1u);
            at[k][0] = s->e[0]; at[k][1] = s->e[1];
            known &= s->e[0] != PSX_MOTION_NOWHERE && s->p[2] > 0.0f;
            const int32_t px = at[k][0] >> 16, py = at[k][1] >> 16;
            out &= (uint32_t)(px < a1->l - a1->ox - a1->side - 40) | (uint32_t)(px > a1->r - a1->ox + a1->side + 40) << 1 |
                   (uint32_t)(py < a1->t - a1->oy - 8) << 2 | (uint32_t)(py > a1->b - a1->oy + 8) << 3;
        }
        if (known && !out) psx_motion_thin_face((const int32_t (*)[2])at);
    }
    for (uint32_t i = 0; i <= sx_p1->commands; ++i) {
        for (uint32_t n = sx_extras ? sx_first[i] : 0u; n; n = sx_extra[n - 1u].next) {
            const uint32_t e = n - 1u;
            const PsxMotionCommand *c = &sx_p0->command[sx_extra[e].command];
            if (clear) { sx_clear_but(keep, clear & 0xFFFFFFu, a1); clear = 0u; }
            memcpy(v, c->w, 4u * c->words);
            for (uint32_t k = 0; k < c->corners; ++k) v[c->at[k]] = sx_extra[e].sxy[k];
            sx_spy("OLDER, before", i, v, c);
            if (sx_extra[e].mode) psx_motion_draw(&sx_extra[e].mode, 1, 0xFFFFFFFFu);
            now = 0u;
            sx_point o[4];
            for (uint32_t k = 0; k < c->corners; ++k) sx_corner(1, c->tag[k], &o[k], 0);
            const PsxMotionExact *exact = sx_fine ? &sx_extra_exact[e] : NULL;
            if (!sx_show && sx_extra[e].behind) { sx_draw_near(1, c, v, exact, o, a1, 1); continue; }
            sx_spy_grown(1, c, v, o, a1);
            sx_cover_extra(1, c, v, o, a1);
            if (!sx_show) sx_close_slits(1, c, sx_extra[e].was, sx_extra[e].sxy, a1);
            if (!sx_show && sx_too_big(c, v)) {
                if (exact) sx_draw_cut_fine(1, c, v, exact, o, a1, 0); else sx_draw_cut(1, c, v, NULL, a1);
                continue;
            }
            if (sx_show) psx_motion_draw(v, sx_paint(c, v, 0x00FFFFu), 0xFFFFFFFFu); else sx_send(c, v, exact, 1, 0xFFFFFFFFu);
        }
        if (i == sx_p1->commands) break;
        const PsxMotionCommand *c = &sx_p1->command[i];
        const uint32_t op = c->w[0] >> 24, before = mode;
        mode = sx_mode_after(mode, c);
        if (op >= 0x20u && op < 0x80u) {
            if (clear) { sx_clear_but(keep, clear & 0xFFFFFFu, a1); clear = 0u; }
            if (now != before && before && sx_by_mode(op)) { psx_motion_draw(&before, 1, 0xFFFFFFFFu); now = before; }
            sx_move(c, a1);
            if (mode != before) now = 0u;               /* it may have been left out */
            continue;
        } else {
            if (op == 0xE1u) now = mode;
            memcpy(v, c->w, 4u * c->words);
            if (op == 0xE3u || op == 0xE4u) {
                const int32_t ex = (int32_t)(v[0] & 0x3FFu) + dx, ey = (int32_t)((v[0] >> 10) & 0x3FFu) + dy;
                v[0] = (v[0] & 0xFF000000u) | ((uint32_t)ex & 0x3FFu) | (((uint32_t)ey & 0x3FFu) << 10);
            } else if (op == 0xE5u) {
                const int32_t ex = ((int32_t)(v[0] << 21) >> 21) + dx, ey = ((int32_t)(v[0] << 10) >> 21) + dy;
                v[0] = 0xE5000000u | ((uint32_t)ex & 0x7FFu) | (((uint32_t)ey & 0x7FFu) << 11);
            } else if (op == 0x02u) {
                const int32_t ex = (int32_t)(v[1] & 0xFFFFu), ey = (int32_t)(v[1] >> 16);
                if (ex < a1->l || ey < a1->t || ex > a1->r || ey > a1->b) continue;      /* a fill somewhere else: done once is enough */
                if (keep) { if (clear) clear = 0x01000000u | (c->w[0] & 0xFFFFFFu); continue; }
                v[1] = sx_word(ex + dx, ey + dy);
            }
        }
        psx_motion_draw(v, c->words, memcmp(v, c->w, 4u * c->words) ? 0xFFFFFFFFu : c->addr);
    }
}

/* In two places the game lays its last picture over the new one, in four pieces and two thirds as bright: the flight between Levels
 * 7 and 8, and the show behind Level 14's results (screen_trail_draw_piece). That is the one the extra picture is drawn over */
static int sx_reads_screen(const PsxMotionPicture *p, const sx_area *a) {
    for (uint32_t i = 0; i < p->commands; ++i) {
        const PsxMotionCommand *c = &p->command[i];
        if ((c->w[0] >> 29) != 1u || !((c->w[0] >> 26) & 1u)) continue;         /* polygons with a texture */
        const uint32_t page = c->w[c->at[1] + 1u] >> 16;
        const int32_t l = (int32_t)(page & 15u) * 64, t = (int32_t)(page >> 4 & 1u) * 256;
        if ((page >> 7 & 3u) >= 2u && l <= a->r && l + 255 >= a->l && t <= a->b && t + 255 >= a->t) return 1;       /* one of 32768 colours */
    }
    return 0;
}

static int sx_make(int x, int y, int w, int h) {
    sx_p0 = psx_motion_shown();
    sx_p1 = psx_motion_next();
    if (psx_motion_presents() < 2u) return SX_FIRST;
    if (!sx_p0 || !sx_p1 || !sx_p0->commands || !sx_p1->commands || sx_p1->serial != sx_p0->serial + 1u) return SX_NO_PICTURES;
    if (sx_p0->full || sx_p1->full || (sx_p0->odd & 6) || (sx_p1->odd & 6)) return SX_NOT_WHOLE;
    if (!sx_p0->user_ok || !sx_p1->user_ok || sx_p0->user[15] != sx_p1->user[15]) return SX_NOT_LEVEL;
    const int menus = sx_p1->user[15] <= (float)TP_SLOT_HUB || sx_p1->user[15] == (float)TP_SLOT_CREDITS;
    if (!sx_p1->vertices != !sx_p0->vertices && (!sx_p1->vertices || menus)) return SX_NOT_LEVEL;      /* the map's pause has none, before and after it there are */
    if ((sx_p1->odd & 8) && menus) return SX_CHANGED;
    if (!sx_camera(sx_p0, &sx_c0) || !sx_camera(sx_p1, &sx_c1) || !sx_between(&sx_c0, &sx_c1, sx_at, &sx_cm)) return SX_CUT;
    if (!psx_motion_can_draw()) return SX_BUSY;
    sx_area a0, a1;
    sx_read_area(sx_p0, &a0);
    sx_read_area(sx_p1, &a1);
    if (a0.have != 7 || a1.have != 7) return SX_NO_AREA;
    const int32_t dx = a0.l - a1.l, dy = a0.t - a1.t;    /* from the newer picture's area to the older one's */
    if (a0.r - a1.r != dx || a0.b - a1.b != dy || a0.ox - a1.ox != dx || a0.oy - a1.oy != dy) return SX_NO_AREA;
    if (x < a0.l || y < a0.t || x > a0.r || y > a0.b) return SX_NO_AREA;   /* what is on screen is not the older picture */
    memset(sx_mid, 0, sx_p1->vertices * sizeof *sx_mid);
    sx_fine = sx_p0->exact != NULL && sx_p1->exact != NULL;
#ifdef SX_SPY
    const int seen = getenv("TP_SIXTY_HOLES") && sx_whole(x, y, w, h, sx_px[0]) && sx_whole(x - dx, y - dy, w, h, sx_px[1]);
#endif
    const int kept = psx_motion_same_two() && sx_kept_for == sx_p1->serial + 1u;           /* all that doesn't depend on the moment */
    if (!kept) { sx_kept_for = 0u; sx_find_twins(); sx_find_missing(); sx_find_wanted(); }
    sx_mark_corners();
    sx_find_extras(&a1);
#ifdef SX_SPY
    if (getenv("TP_SIXTY_KEPT")) tp_log(TPL_SIXTY, "scenery %u: %u and %u, taken over %u", (unsigned)sx_p1->serial, (unsigned)sx_seen0, (unsigned)sx_seen1, (unsigned)sx_extras);
#endif
    if (sx_other_scene()) return SX_CUT;
    if (!kept) sx_find_slides();
    sx_added += sx_extras;
#ifdef PSX_MOTION_WHY
    sx_look();
#endif
    psx_motion_area(a0.l, a0.t, a0.r - a0.l + 1, a0.b - a0.t + 1);
    const int trails = sx_reads_screen(sx_p1, &a0);
    if (trails) psx_motion_keep_textures();             /* the same light as in the newer picture, from the same source */
    sx_draw_all(&a1, dx, dy, NULL);
    /* The camera went through a wall or a railing: halfway there would be a hole, or the railing over half of the screen for one
     * picture. The game's own picture stays (returning 0 puts it back) */
    uint32_t hole;
    const int flashes = sx_flashes(&a1, &hole, kept);
    sx_kept_for = sx_p1->serial + 1u;
    if (flashes) return SX_WALL;
    if (hole && !trails && psx_motion_again()) {        /* the last picture lies over all of it: it would be there twice */
        uint8_t keep[SX_ACROSS * SX_DOWN] = { 0 };
        const float *older = sx_deep[sx_p0->serial & 1u], *newer = sx_deep[sx_p1->serial & 1u];
        for (int j = 0; j < SX_DOWN; ++j) for (int i = 0; i < SX_ACROSS; ++i) {
            const int at = j * SX_ACROSS + i;
            if (sx_deep[2][at] != SX_NONE || older[at] == SX_NONE || newer[at] == SX_NONE) continue;
            for (int v = j ? j - 1 : 0; v <= j + 1 && v < SX_DOWN; ++v) for (int u = i ? i - 1 : 0; u <= i + 1 && u < SX_ACROSS; ++u) keep[v * SX_ACROSS + u] = 1;
        }
        for (int k = 0; k < 2 * SX_ROWS; ++k) {
            const int right = k & 1, j = ((k >> 1) * (SX_DOWN - 1) + (SX_ROWS - 1) / 2) / (SX_ROWS - 1);
            if (!sx_notch(right, k >> 1)) continue;
            for (int v = j ? j - 1 : 0; v <= j + 1 && v < SX_DOWN; ++v) for (int u = 0; u < 2; ++u) keep[v * SX_ACROSS + (right ? SX_ACROSS - 1 - u : u)] = 1;
        }
        sx_draw_all(&a1, dx, dy, keep);
        ++sx_filled;
    }
#ifdef SX_SPY
    const int full = seen ? sx_whole(x, y, w, h, sx_px[2]) : 0;
    if (full) sx_hole(full, h, &a1);
#endif
    tp_widescreen_map_sides();
    if (sx_test >= 0) sx_compare(x, y, x - (sx_test ? dx : 0), y - (sx_test ? dy : 0), w, h);
    return SX_DRAWN;
}

/* The game must never run slower for this. When pictures come late while it draws (a high resolution on a slow
 * graphics card), it rests for 10 seconds, then tries again; each time it was still too slow it rests twice as long.
 * Only time it draws in counts: a loading screen or the start of the game can be slow without it. And one slow stretch
 * of 2 seconds alone doesn't count: a level or the title that just came up has a few late pictures without any fault of
 * this. Two in a row do, and after a rest the first one. */
static int sx_too_slow(void) {
    static double last, sum;
    static uint32_t seen, late, rest, next_rest = 600u;
    static int warned;
    const double now = (double)tp_time_now() * 1000.0 / (double)tp_time_freq(), ms = now - last;
    last = now;
    if (psx_motion_in_row()) { seen = late = 0u; sum = 0.0; return 0; }     /* several for one of the game's: who shows them watches the time */
    if (rest) { --rest; return 1; }
    if (sx_since_drawn > 3u) return 0;                  /* at 30 pictures a second it draws at every other one */
    if (ms > 250.0) return 0;                           /* a load, a pause, the window being moved */
    ++seen;
    if (ms > 25.0) ++late; else sum += ms;
    if (seen < 120u) return 0;
    const int slow = late >= 4u || sum > 17.1 * (double)(seen - late);       /* 16.68 is on time */
    const uint32_t missed = late;
    seen = late = 0u;
    sum = 0.0;
    if (!slow) { next_rest = 600u; warned = 0; return 0; }
    if (!warned) { warned = 1; return 0; }
    rest = next_rest;
    if (next_rest < 9600u) next_rest *= 2u;
    tp_log(TPL_SIXTY, "too slow for extra pictures here (%u of 120 late): resting for %u seconds", missed, rest / 60u);
    return 1;
}

static int sx_present(int x, int y, int w, int h) {
    static uint16_t shown[1024 * 512];
    const double t0 = (double)tp_time_now();
    if (sx_test < 0) sx_at = psx_motion_share();
    if (sx_test == 0 && w <= 1024 && h <= 512) (void)sx_read(x, y, w, h, shown);
    const int slow = !sx_dump && sx_test < 0 && sx_too_slow();
    const int why = sx_quiet ? SX_FIRST : slow ? SX_SLOW : sx_make(x, y, w, h);
    const double ms = ((double)tp_time_now() - t0) * 1000.0 / (double)tp_time_freq();
    ++sx_n[why];
    sx_since_drawn = why == SX_DRAWN ? 0u : sx_since_drawn + 1u;
    if (why == SX_DRAWN) {
        sx_ms += ms;
        if (ms > sx_ms_max) sx_ms_max = ms;
        if (sx_test == 0) {                             /* against the picture that was there */
            static uint16_t now[1024 * 512];
            if (sx_read(x, y, w, h, now)) {
                uint32_t differ = 0;
                for (int i = 0; i < w * h; ++i) differ += (now[i] & 0x7FFFu) != (shown[i] & 0x7FFFu);
                ++sx_same_n; sx_same_px += differ; sx_same_all += (unsigned long)w * (unsigned long)h;
                if (sx_same_n <= 5u || sx_same_n % 100u == 0u)
                    tp_log(TPL_SIXTY, "test 0: %u of %d pixels differ from the picture on screen (all so far %.3f%%)", differ, w * h,
                           100.0 * (double)sx_same_px / (double)sx_same_all);
            }
        }
        static unsigned reports;
        if (getenv("TP_SIXTY_LOG") && sx_n[SX_DRAWN] % (unsigned long)(atoi(getenv("TP_SIXTY_LOG")) > 1 ? atoi(getenv("TP_SIXTY_LOG")) : 300) == 30u && reports < 12u) { ++reports; sx_report(); }
    }
    sx_dump_picture(x, y, w, h, (why == SX_DRAWN) | why << 8);
    if (++sx_shown % SX_LOG_EVERY == 0u) {
        char line[320];
        int n = snprintf(line, sizeof line, "%lu extra pictures (%.2f ms each, at most %.2f)", sx_n[SX_DRAWN],
                         sx_n[SX_DRAWN] ? sx_ms / (double)sx_n[SX_DRAWN] : 0.0, sx_ms_max);
        for (int k = SX_NO_PICTURES; k < SX_WHY; ++k)
            if (sx_n[k]) n += snprintf(line + n, sizeof line - (size_t)n, ", %lu %s", sx_n[k], sx_why[k]);
        tp_log(TPL_SIXTY, "%s; corners: %lu exact, %lu derived, %lu as they are; batches: %lu scenery, %lu found, %lu lost; %lu polygons from the edge, %lu cut, %lu turned away, %lu passing the camera, %lu slits closed, %lu pictures with a hole filled, %lu flat things halfway",
               line, sx_exact, sx_derived, sx_plain, sx_kinds[0], sx_kinds[1], sx_kinds[2], sx_added, sx_cuts, sx_turned, sx_behind, sx_closed, sx_filled, sx_slid);
        memset(sx_n, 0, sizeof sx_n);
        memset(sx_kinds, 0, sizeof sx_kinds);
        sx_exact = sx_derived = sx_plain = sx_added = sx_cuts = sx_turned = sx_behind = sx_closed = sx_filled = sx_slid = 0;
        sx_ms = sx_ms_max = 0.0;
    }
    return why == SX_DRAWN;
}

/* ---- research: is the game the same with this on and off? TP_RAMLOG=<file> writes, at each game tick (with the
 * feature off too), the vblank count, the tick and a fingerprint of each 64 KB of the game's memory and of the
 * scratchpad; tools/sixty/ramlog_cmp.py compares two runs. TP_RAMLOG_BLOCK=800D0000 also keeps that block whole, in
 * <file>.block, so the comparison can name the addresses. ---- */
static uint32_t sx_print(const uint8_t *p, size_t n) {
    uint64_t h = 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i + 8u <= n; i += 8u) {
        uint64_t w;
        memcpy(&w, p + i, 8u);
        h = (h ^ w) * 0xD6E8FEB86659FD93ull;
        h ^= h >> 32;
    }
    return (uint32_t)(h ^ (h >> 29));
}

void tp_sixty_ramlog(void) {
    extern uint8_t *g_psx_ram;
    extern uint8_t *memory_get_scratchpad_ptr(void);
    static FILE *f;
    static uint32_t last = 0xFFFFFFFFu;
    static int tried;
    static FILE *whole;
    static uint32_t block;
    if (!tried) {
        const char *e = getenv("TP_RAMLOG"), *b = getenv("TP_RAMLOG_BLOCK");
        tried = 1;
        if (e && *e) f = fopen(e, "wb");
        if (f && b && *b) {
            char name[600];
            block = (uint32_t)strtoul(b, NULL, 16) & 0x1F0000u;
            snprintf(name, sizeof name, "%s.block", e);
            whole = fopen(name, "wb");
        }
    }
    if (!f) return;
    uint32_t r[35] = { tp_r32(0x800B03C8u), tp_r32(TP_GAME_TICK) };
    if (r[1] == last) return;
    last = r[1];
    for (uint32_t k = 0; k < 32u; ++k) r[2 + k] = sx_print(g_psx_ram + k * 0x10000u, 0x10000u);
    r[34] = sx_print(memory_get_scratchpad_ptr(), 0x400u);
    fwrite(r, 4, 35, f);
    fflush(f);
    if (whole) { fwrite(&r[1], 4, 1, whole); fwrite(g_psx_ram + block, 1, 0x10000u, whole); fflush(whole); }
}

/* The next frame's logic begins (TP_HOOK_LOGIC): all of the picture is projected */
void tp_sixty_projected(struct CPUState *cpu, uint32_t address) {
    static int never = -1;                               /* TP_SIXTY_NOREST: research, follow it all the time */
    (void)cpu; (void)address;
    if (never < 0) never = getenv("TP_SIXTY_NOREST") != NULL;
    if (!never && sx_on) psx_motion_rest();
}

void tp_sixty_activate(void) {
    if (sx_on) return;
    if (!sx_kind) {                                      /* the first time only: it can go off and on again */
        sx_kind = (uint8_t *)malloc(SX_MAX_BATCH);
        sx_used = (uint8_t *)malloc(SX_MAX_BATCH);
        sx_scale0 = (float *)malloc(SX_MAX_BATCH * sizeof *sx_scale0);
        sx_scale1 = (float *)malloc(SX_MAX_BATCH * sizeof *sx_scale1);
        sx_unit0 = (float *)malloc(SX_MAX_BATCH * sizeof *sx_unit0);
        sx_unit1 = (float *)malloc(SX_MAX_BATCH * sizeof *sx_unit1);
        sx_pair = (uint32_t *)malloc(SX_MAX_VERTEX * sizeof *sx_pair);
        sx_back = (uint32_t *)malloc(SX_MAX_VERTEX * sizeof *sx_back);
        sx_mate1 = (uint32_t *)malloc(SX_MAX_BATCH * sizeof *sx_mate1);
        sx_mate0 = (uint32_t *)malloc(SX_MAX_BATCH * sizeof *sx_mate0);
        sx_spun = (uint32_t *)malloc(SX_MAX_BATCH * sizeof *sx_spun);
        sx_lone = (uint8_t *)malloc(SX_MAX_VERTEX);
        sx_flat = (uint32_t *)malloc(SX_MAX_COMMAND * sizeof *sx_flat);
        sx_slide = (uint32_t *)malloc(SX_MAX_COMMAND * sizeof *sx_slide);
        sx_near0 = (uint8_t *)malloc(SX_MAX_VERTEX);
        sx_near1 = (uint8_t *)malloc(SX_MAX_VERTEX);
        sx_mid = (sx_spot *)malloc(SX_MAX_VERTEX * sizeof *sx_mid);
        sx_extra = malloc(SX_MAX_EXTRA * sizeof *sx_extra);
        sx_extra_exact = (PsxMotionExact *)malloc(SX_MAX_EXTRA * sizeof *sx_extra_exact);
        sx_twin = (uint32_t *)malloc(SX_MAX_COMMAND * sizeof *sx_twin);
        sx_first = (uint32_t *)malloc((SX_MAX_COMMAND + 1u) * sizeof *sx_first);
        sx_layers = (sx_layer *)malloc(SX_MAX_COMMAND * sizeof *sx_layers);
    }
    if (!sx_kind || !sx_used || !sx_scale0 || !sx_scale1 || !sx_unit0 || !sx_unit1 || !sx_pair || !sx_back || !sx_mate1 || !sx_mate0 || !sx_spun || !sx_lone || !sx_layers || !sx_flat || !sx_slide || !sx_extra_exact || !sx_near0 || !sx_near1 || !sx_mid || !sx_extra || !sx_twin || !sx_first || !psx_motion_set_enabled(1)) {
        tp_log(TPL_SIXTY, "no memory: stays off");
        return;
    }
    sx_grid_log = getenv("TP_SIXTY_WALL") != NULL;
    const char *e = getenv("TP_SIXTY_TEST");            /* research: 1 draws the next picture again, 0 the shown one */
    if (e && (*e == '0' || *e == '1')) { sx_test = *e - '0'; sx_at = (float)sx_test; }
    sx_show = getenv("TP_SIXTY_SHOW") != NULL;
    sx_again = getenv("TP_SIXTY_FINE") != NULL;
    sx_quiet = getenv("TP_SIXTY_QUIET") != NULL;        /* research: record, draw nothing */
    if ((e = getenv("TP_SIXTY_DUMP")) != NULL && *e) sx_dump = fopen(e, "wb");
    psx_motion_set_callbacks(sx_flip, sx_present);
    psx_motion_set_rate(sx_every && sx_test < 0 && !sx_dump);
    sx_on = 1;
    tp_log(TPL_SIXTY, "smooth motion is on: a picture in between every two of the game's%s", sx_test >= 0 ? " (TEST)" : "");
}

/* A faster screen: the picture at every place between the two that a refresh falls on, instead of the one in the middle. When each is
 * shown, and what happens on a 60 Hz screen or a slow PC, is the present's matter (psx_motion_rate.h, many_row in main.cpp) */
void tp_sixty_every(void)     { sx_every = 1; if (sx_on) psx_motion_set_rate(sx_test < 0 && !sx_dump); }
void tp_sixty_every_off(void) { sx_every = 0; psx_motion_set_rate(0); }

/* The settings menu: back to the game's own 30 pictures. */
void tp_sixty_off(void) {
    if (!sx_on) return;
    sx_on = 0;
    psx_motion_set_callbacks(NULL, NULL);
    psx_motion_set_rate(0);
    (void)psx_motion_set_enabled(0);                     /* nothing is recorded any more */
    tp_log(TPL_SIXTY, "smooth motion is off");
}
