/* tp_goolview.c - how the things of a Crash Bandicoot 1 level look: an object's picture (tp_gool.c) as triangles in
 * Treasure Planet's places, turned, sized and lit as Crash does it. */
#include "tp_gool.h"
#include <math.h>

static void by_turn(float m[9], int axis, int turn)                    /* m = turn around x or y, times m */
{
    const float s = go_sine(turn) / 4096.f, c = go_sine(turn + 0x400) / 4096.f;
    int k;
    for (k = 0; k < 3; k++) {
        const float x = m[k], y = m[3 + k], z = m[6 + k];
        if (axis) { m[k] = x * c + z * s; m[6 + k] = z * c - x * s; }
        else { m[3 + k] = y * c - z * s; m[6 + k] = y * s + z * c; }
    }
}

static void object_turn(const int32_t *r, float m[9])
{
    int k;
    for (k = 0; k < 9; k++) m[k] = k % 4 ? 0.f : 1.f;
    by_turn(m, 1, r[GO_HEADING] - r[GO_ROLL]); by_turn(m, 0, r[GO_PITCH]); by_turn(m, 1, r[GO_ROLL]);
}

/* A place in Crash (1/256 units) in Treasure Planet, and back */
void go_to_game(const go_level *l, const float c[3], float at[3])
{
    at[0] = l->at[0] - (c[0] / 256.f - l->from[0]) * l->scale;
    at[1] = l->at[1] - (c[2] / 256.f - l->from[2]) * l->scale;
    at[2] = l->at[2] + (c[1] / 256.f - l->from[1]) * l->scale;
}
void go_to_crash(const go_level *l, const float at[3], int32_t c[3])
{
    c[0] = (int32_t)lrintf((l->from[0] + (l->at[0] - at[0]) / l->scale) * 256.f);
    c[2] = (int32_t)lrintf((l->from[2] + (l->at[1] - at[1]) / l->scale) * 256.f);
    c[1] = (int32_t)lrintf((l->from[1] + (at[2] - l->at[2]) / l->scale) * 256.f);
}

static uint32_t channel(float v) { return v <= 0.f ? 0u : v >= 255.f ? 255u : (uint32_t)v; }

/* The colors of a triangle's corners. A model has a normal in each corner, for the light, or a color there and a tint for the triangle */
static void colors(const go_frame *f, const go_point *p, const go_polygon *q, const float way[3][3], const int32_t *light, uint32_t out[3])
{
    int i, k, n;
    for (i = 0; i < 3; i++) {
        const go_point *c = &p[q->v[i]];
        out[i] = 0;
        for (k = 0; k < 3; k++) {
            float v = q->color[k];
            if (f->colored) {
                const float own = (uint8_t)c->way[k];
                v = v < 128.f ? own * (1.f + v) / 128.f : own + (255.f - own) * (v - 128.f) / 128.f;
            } else if (!(q->how & 1)) {
                float lit = (float)(light[9 + k] * light[21 + k] / 256);
                for (n = 0; n < 3; n++) {
                    const float on = (way[n][0] * c->way[0] + way[n][1] * c->way[1] + way[n][2] * c->way[2]) / 16.f;
                    if (on > 0.f) lit += on * (float)light[12 + 3 * n + k] / 4096.f;
                }
                v *= lit / 4096.f;
            }
            out[i] |= channel(v) << 8 * k;
        }
    }
}

int go_mesh(const go_level *l, const go_world *w, int i, const go_view *view, float (*place)[3], int places, go_triangle *t, int triangles, int *corners)
{
    const go_object *o = &w->o[i];
    const int32_t *r = o->r;
    const go_picture *q;
    uint32_t frame, n; int k, j;
    float m[9];
    *corners = 0;
    if (o->alive != 1 || (r[GO_B] & GO_B_HIDDEN) || !(q = go_shows(i, &frame))) return 0;
    if (q->kind == 1) {
        const go_frame *f = &l->frame[q->first + frame];
        const go_model *g; const go_point *p; float way[3][3];
        if (f->model >= l->models || f->points > (uint32_t)places) return 0;
        g = &l->model[f->model]; p = &l->point[f->point];
        if (g->polygons > (uint32_t)triangles) return 0;
        object_turn(r, m);
        for (n = 0; n < f->points; n++) {
            float v[3], c[3];
            for (k = 0; k < 3; k++) v[k] = (float)(p[n].at[k] - 128 + f->off[k]) * ((float)r[GO_SIZE + k] * (float)g->scale[k] / 4096.f) / 4.f;
            for (k = 0; k < 3; k++) c[k] = (float)r[GO_X + k] + m[3 * k] * v[0] + m[3 * k + 1] * v[1] + m[3 * k + 2] * v[2];
            go_to_game(l, c, place[n]);
        }
        for (k = 0; k < 3; k++) for (j = 0; j < 3; j++)      /* the lights' ways as the object sees them */
            way[k][j] = ((float)o->color[3 * k] * m[j] + (float)o->color[3 * k + 1] * m[3 + j] + (float)o->color[3 * k + 2] * m[6 + j]) * (!j && r[GO_SIZE] < 0 ? -1.f : 1.f);
        for (n = 0; n < g->polygons; n++) {
            const go_polygon *s = &l->polygon[g->polygon + n];
            const float *a = place[s->v[0]], *b = place[s->v[1]], *c = place[s->v[2]];
            const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            const float side = (u[1] * e[2] - u[2] * e[1]) * (view->eye[0] - a[0]) + (u[2] * e[0] - u[0] * e[2]) * (view->eye[1] - a[1]) +
                               (u[0] * e[1] - u[1] * e[0]) * (view->eye[2] - a[2]);
            for (k = 0; k < 3; k++) t[n].v[k] = s->v[k];
            t[n].texture = s->texture; t[n].half = 0;
            t[n].away = !(s->how & 2) && (r[GO_SIZE] < 0 ? side > 0.f : side < 0.f);
            if (!t[n].away) colors(f, p, s, (const float (*)[3])way, o->color, t[n].color);
        }
        *corners = (int)f->points;
        return (int)g->polygons;
    }
    if (q->kind == 2 && places >= 4 && triangles >= 2) {     /* a square, always towards the camera */
        const go_sprite *s = &l->sprite[q->first + frame];
        const float c[3] = { (float)r[GO_X], (float)r[GO_Y], (float)r[GO_Z] }, sn = go_sine(r[GO_ROLL]) / 4096.f, cs = go_sine(r[GO_ROLL] + 0x400) / 4096.f;
        const float wide = 200.f * l->scale * (float)r[GO_SIZE] / 4096.f, high = 200.f * l->scale * (float)r[GO_SIZE + 1] / 4096.f;
        float mid[3];
        go_to_game(l, c, mid);
        for (n = 0; n < 4; n++) {
            const float x = n & 1 ? wide : -wide, y = n & 2 ? -high : high, x2 = x * cs - y * sn, y2 = x * sn + y * cs;
            for (k = 0; k < 3; k++) place[n][k] = mid[k] + view->right[k] * x2 + view->up[k] * y2;
        }
        for (n = 0; n < 2; n++) {
            for (k = 0; k < 3; k++) { t[n].v[k] = (uint16_t)(n + k); t[n].color[k] = s->color[0] | (uint32_t)s->color[1] << 8 | (uint32_t)s->color[2] << 16; }
            t[n].texture = (uint16_t)s->texture; t[n].half = (uint8_t)n; t[n].away = 0;
        }
        *corners = 4;
        return 2;
    }
    return 0;
}
