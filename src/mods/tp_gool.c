/* tp_gool.c - runs the things of a Crash Bandicoot 1 level: crates, doors, robots, platforms, fruit.
 *
 * On Crash's disc every kind of thing is a little program for a machine of the game's own. This file is that machine, written
 * anew from watching what each instruction does; the programs come from the player's own disc (tools/crash/make_crash.py).
 * It knows nothing of Treasure Planet: what it needs from the game (the ground, sounds, what happens to the player) goes
 * through go_game, and Jim is its object 0. So it can be tried without the game: tests/test_gool.c.
 *
 * A number of a program that would be an address in Crash is one of these here:
 *   0x40oooRRR a number of object o (R: which, in bytes), 0x41000000 + n one of the eight lists, 0x50000000 + n a constant,
 *   0x60pp0000 + n a picture of program p, 0x78000000 + n a number from the instruction itself, 0x3ppp0000 + n code of program p */
#include "tp_gool.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define OBJECT  0x40000000
#define LIST    0x41000000
#define POOL    0x50000000
#define PICTURE 0x60000000
#define SPARE   0x78000000
#define CODE    0x30000000

#define FINE       (-0xFF)                   /* what running a program's code comes to */
#define UNANSWERED (-0x1A)
#define ENDED      (-0x19)
#define REFUSED    (-0xE)

#define DT      34                           /* a thirtieth of a second, in 1/1024 */
#define GRAVITY 4000
#define FALL    0x2EE000
#define LIMIT   20000                        /* instructions for one object in one go: more is a loop without end */
#define NEAR_ZONES 3                         /* so many zones around the player's are awake */

static const go_level *L;
static go_world *W;
static const go_game *G;
static int16_t g_program_of[256];            /* a kind's number -> its program */
static int32_t g_spare[2], g_nothing;
static int g_spare_at, g_deep, g_stepping, g_count, g_told;
int g_go_steps;

/* ---- numbers ---- */
int go_sine(int t) { return (int)floor(sin((t & 0xFFF) * (6.283185307179586 / 4096)) * 4096 + .5); }
static int cosine(int t) { return go_sine(t + 0x400); }
int go_turn_to(int x, int z) { return x || z ? (int)floor(atan2(x, z) * (4096 / 6.283185307179586) + .5) & 0xFFF : 0; }
static int magnitude(int v) { return v < 0 ? -v : v; }
static int root(int32_t v)                                             /* as rough as Crash's own: 8 bits of the number count */
{
    int zeros = 0, x;
    if (v <= 0) return 0;
    while (!(v >> (31 - zeros) & 1)) zeros++;
    zeros &= ~1;
    x = zeros < 24 ? v >> (24 - zeros) : v << (zeros - 24);
    return ((int)(4096 * sqrt(x / 64.)) << ((31 - zeros) >> 1)) >> 12;
}
static int between(int v, int low, int high) { return v < low ? low : v > high ? high : v; }
static int random_below(int n)
{
    W->seed = (int32_t)((uint32_t)W->seed * 0x41C64E6Du + 0x3039);
    return n ? (int)((uint32_t)W->seed / 15 % 0x7FFFFFF) % n : 0;
}

static int far_apart(const int32_t *a, const int32_t *b)               /* about the distance: the longest side and a quarter of the others */
{
    int x = magnitude(a[0] - b[0]), y = magnitude(a[1] - b[1]), z = magnitude(a[2] - b[2]);
    if (x >= y && x >= z) return x + (y + z) / 4;
    if (y >= x && y >= z) return y + (x + z) / 4;
    return z + (x + y) / 4;
}
static int distance(const int32_t *a, const int32_t *b, int flat)
{
    int64_t x = (a[0] - b[0]) >> 8, y = flat ? 0 : (a[1] - b[1]) >> 8, z = (a[2] - b[2]) >> 8, sum = x * x + y * y + z * z;
    return root(sum > INT32_MAX ? INT32_MAX : (int32_t)sum) * 256;
}

/* from one direction to another, the short way */
static int turn_between(int now, int aim)
{
    int d = (aim & 0xFFF) - (now & 0xFFF);
    return d > 0x800 ? d - 0x1000 : d < -0x800 ? d + 0x1000 : d;
}
static int turn(int now, int aim, int speed, int32_t *r)               /* r: whose turn it is, or 0 */
{
    int step = speed * DT / 1024, d = turn_between(now, aim), left = magnitude(d);
    if (r && r[GO_B] & 0x20000000 && left < step * 4)
        step = left < step ? step / 8 : left < step * 2 ? step / 4 : left < step * 3 ? step / 2 : step * 3 / 4;
    if (left < step) { if (r) r[GO_A] |= 0x800; return aim & 0xFFF; }
    if (left == 0x800 && (aim & 0xFFF) >= 0x800) d = -d;
    if (r) r[GO_A] = d < 0 ? r[GO_A] | 8 : r[GO_A] & ~8;
    return (d < 0 ? now - step : now + step) & 0xFFF;
}
static int turn_one_way(int now, int aim, int speed, int32_t *r)
{
    int step = speed * DT / 1024, d = turn_between(now, aim);
    if (d && (magnitude(step) <= magnitude(d) || (step ^ d) < 0)) return ((now & 0xFFF) + step) & 0xFFF;
    r[GO_A] |= 0x800;
    return aim & 0xFFF;
}

/* off: from `at`, sized and turned like an object */
static void turned(const int32_t off[3], const int32_t at[3], const int32_t t[3], const int32_t *size, int32_t out[3])
{
    double v[3], a, b; int k;
    for (k = 0; k < 3; k++) v[k] = (double)off[k] * (size ? size[k] / 4096. : 1);
    a = go_sine(t[1] - t[2]) / 4096., b = cosine(t[1] - t[2]) / 4096.;
    { double x = v[0] * b + v[2] * a, z = v[2] * b - v[0] * a; v[0] = x; v[2] = z; }
    a = go_sine(t[0]) / 4096., b = cosine(t[0]) / 4096.;
    { double y = v[1] * b - v[2] * a, z = v[1] * a + v[2] * b; v[1] = y; v[2] = z; }
    a = go_sine(t[2]) / 4096., b = cosine(t[2]) / 4096.;
    { double x = v[0] * b + v[2] * a, z = v[2] * b - v[0] * a; v[0] = x; v[2] = z; }
    for (k = 0; k < 3; k++) out[k] = at[k] + (int32_t)floor(v[k] + .5);
}

/* ---- objects ---- */
static void trouble(const char *what, int i, int a, int b) { if (g_told++ < 40 && G->trouble) G->trouble(what, i, a, b); }
static int32_t link_to(int i) { return OBJECT | i << 12; }
int go_link(int32_t v)
{
    int i = v >> 12 & 0xFF;
    return (uint32_t)v >> 24 == 0x40 && !(v & 0xFFF) && i < GO_OBJECTS && W->o[i].alive ? i : -1;
}
static int32_t *word_at(int32_t v, int more)                           /* what a number of a program points to */
{
    int kind = (int)((uint32_t)v >> 24), at = v & 0xFFFFFF;
    if (kind == 0x40) {
        int i = at >> 12, n = (at & 0xFFF) / 4 + more;
        return i < GO_OBJECTS && n >= 0 && n < GO_WORDS ? &W->o[i].r[n] : 0;
    }
    if (kind == 0x50) return (uint32_t)(at + more) < L->words ? (int32_t *)&L->word[at + more] : 0;
    if (kind == 0x78 && !more) return &g_spare[at & 1];
    return 0;
}
static int32_t pointer(const int32_t *p)                               /* ...and the number for a place */
{
    size_t at;
    if (!p) return 0;
    at = (size_t)((const char *)p - (const char *)W->o);
    if ((uintptr_t)p >= (uintptr_t)W->o && at < sizeof W->o) {
        int i = (int)(at / sizeof W->o[0]);
        return link_to(i) | (int32_t)((const char *)p - (const char *)W->o[i].r);
    }
    if (p >= L->word && p < L->word + L->words) return POOL | (int32_t)(p - L->word);
    return SPARE | (int32_t)(p == &g_spare[1]);
}
static const go_program *program_of(int i) { return &L->program[W->o[i].program]; }
static int32_t code_at(int i, int n) { return n == 0x3FFF ? 0 : CODE | W->o[i].other << 16 | n; }

const go_picture *go_shows(int i, uint32_t *frame)
{
    const go_object *o = &W->o[i];
    uint32_t v = (uint32_t)o->r[GO_SHOWN], n; const go_program *p; const go_picture *q;
    if (!o->alive || v >> 28 != 6 || (v >> 16 & 0xFF) >= L->programs) return 0;
    p = &L->program[v >> 16 & 0xFF];
    if ((v & 0xFFFF) >= p->shown_all || (n = L->half[p->shown + (v & 0xFFFF)]) == 0xFFFF) return 0;
    q = &L->picture[n]; *frame = (uint32_t)o->r[GO_FRAME] >> 8;
    return *frame < q->frames ? q : 0;
}
static void bounds(int i)
{
    go_object *o = &W->o[i]; uint32_t f, k; const go_picture *q = go_shows(i, &f);
    int32_t size[3] = { magnitude(o->r[GO_SIZE]), o->r[GO_SIZE + 1], o->r[GO_SIZE + 2] };
    if (!q) return;
    for (k = 0; k < 6; k++)
        o->box[k] = q->kind == 1 ? (int32_t)((int64_t)(L->frame[q->first + f].box[k] >> 8) * size[k % 3] >> 4) : (k < 3 ? -1 : 1) * (int32_t)((int64_t)size[k % 3] * 200 >> 4);
}
void go_box(int i, int32_t b[6])
{
    const go_object *o = &W->o[i]; const int32_t *p = o->box, *r = o->r; uint32_t f;
    const go_picture *q = go_shows(i, &f); int32_t at[3] = { r[GO_X], r[GO_Y], r[GO_Z] };
    int heading = r[GO_HEADING] & 0xFFF;
    if (q && q->kind == 1) turned(L->frame[q->first + f].center, &r[GO_X], &r[GO_PITCH], &r[GO_SIZE], at);
    else heading = 0;
    b[1] = at[1] + p[1]; b[4] = at[1] + p[4];
    if (heading >= 0x200 && heading < 0x600)      { b[0] = at[0] + p[2]; b[3] = at[0] + p[5]; b[2] = at[2] - p[3]; b[5] = at[2] - p[0]; }
    else if (heading >= 0x600 && heading < 0xA00) { b[0] = at[0] - p[3]; b[3] = at[0] - p[0]; b[2] = at[2] - p[5]; b[5] = at[2] - p[2]; }
    else if (heading >= 0xA00 && heading < 0xE00) { b[0] = at[0] - p[5]; b[3] = at[0] - p[2]; b[2] = at[2] + p[0]; b[5] = at[2] + p[3]; }
    else                                          { b[0] = at[0] + p[0]; b[3] = at[0] + p[3]; b[2] = at[2] + p[2]; b[5] = at[2] + p[5]; }
}
void go_stands_on(int i)                                     /* the player's place in whole numbers may be a hair above what he stands on: he touches it all the same */
{
    int32_t b[6], down;
    go_box(i, b); down = b[4] - W->o[0].r[GO_Y];
    if (down < W->o[0].box[1]) W->o[0].box[1] = down;
}
static int meet(const int32_t a[6], const int32_t b[6]) { return a[0] <= b[3] && b[0] <= a[3] && a[1] <= b[4] && b[1] <= a[4] && a[2] <= b[5] && b[2] <= a[5]; }
static int inside(const int32_t *p, const int32_t b[6]) { return p[0] >= b[0] && p[0] <= b[3] && p[1] >= b[1] && p[1] <= b[4] && p[2] >= b[2] && p[2] <= b[5]; }
static void plain_box(int i, int32_t b[6]) { int k; for (k = 0; k < 6; k++) b[k] = W->o[i].r[GO_X + k % 3] + W->o[i].box[k]; }

/* an object and its brothers hang on their parent or on a list, the newest first */
static int32_t *first_of(int32_t v) { int i = go_link(v); return i >= 0 ? &W->o[i].r[GO_CHILDREN] : (uint32_t)v >> 24 == 0x41 ? &W->list[v & 7] : 0; }
static void unhook(int i)
{
    int32_t *at = first_of(W->o[i].r[GO_PARENT]); int n = GO_OBJECTS, k;
    while (at && *at && n--) {
        if (*at == link_to(i)) { *at = W->o[i].r[GO_SIBLING]; return; }
        if ((k = go_link(*at)) < 0) return;
        at = &W->o[k].r[GO_SIBLING];
    }
}
static void hook(int i, int32_t to)
{
    int32_t *at = first_of(to);
    if (!at) return;
    W->o[i].r[GO_PARENT] = to; W->o[i].r[GO_SIBLING] = *at; *at = link_to(i);
}

int go_close(int i)
{
    int n = 8, z;
    while (i > 0 && W->o[i].zone < 0 && n--) i = go_link(W->o[i].r[GO_PARENT]);        /* what it has made is where it is */
    z = i > 0 ? W->o[i].zone : -1;
    return z < 0 || W->close[z >> 5] >> (z & 31) & 1;
}

static uint8_t *id_of(int id) { return (uint8_t *)W->id + (id & (GO_IDS - 1)); }
static int own_id(int32_t v) { return v >> 8 & (GO_IDS - 1); }

static void finish(int i, int tell)
{
    go_object *o = &W->o[i]; int born = o->born, n = GO_OBJECTS, k;
    if (i <= 0 || !o->alive) return;
    if (tell) { go_event(-1, i, 0x1A00, 0, 0); if (!o->alive || o->born != born) return; }
    while ((k = go_link(o->r[GO_CHILDREN])) >= 0 && n--) { finish(k, tell); if (go_link(o->r[GO_CHILDREN]) == k) break; }
    if (G->quiet) G->quiet(i);
    if (o->r[GO_THING]) *id_of(own_id(o->r[GO_ID])) &= ~1;
    unhook(i);
    o->alive = 0; W->ended++;
}

static int run(int i, int mode, int *answer);
static void frame(int i, int drops)                                    /* room for a piece of code to come back from */
{
    int32_t *r = W->o[i].r; int at = r[GO_SP];
    if (at < 0 || at > GO_WORDS - 24) { trouble("its stack is full", i, at, W->o[i].program); at = GO_WORDS - 24; }
    r[at] = 0xFFFF; r[at + 1] = r[GO_PC]; r[at + 2] = (at - drops) | r[GO_FP] << 16;
    r[GO_FP] = at; r[GO_SP] = at + 3;
}

static int state_to(int i, int n, int argc, const int32_t *args)
{
    go_object *o = &W->o[i]; int32_t *r = o->r, head = r[GO_FIRST], given[8]; int k, res = FINE;
    const go_program *p = program_of(i); const go_state *s;
    if (n == 0xFF || r[GO_B] & 0x10000000) return REFUSED;
    if ((uint32_t)n >= p->states) { trouble("no such state", i, n, o->program); return REFUSED; }
    s = &L->state[p->state + n];
    o->state = n; o->other = s->program < L->programs ? s->program : o->program;
    r[GO_FLAGS] = (int32_t)s->flags; r[GO_C] = (int32_t)s->blocks;
    r[GO_EACH] = code_at(i, s->each); r[GO_ANSWER] = code_at(i, s->event); r[GO_FIRST] = 0;
    r[GO_A] |= 0x20020;
    argc = between(argc, 0, 8);
    for (k = 0; k < argc; k++) given[k] = args[k];
    r[GO_FP] = 0; r[GO_SP] = (int32_t)p->stack;
    for (k = 0; k < argc; k++) r[r[GO_SP]++] = given[k];
    r[GO_PC] = code_at(i, s->main);
    frame(i, argc);
    if (!head) r[r[GO_SP]++] = 0;
    else { frame(i, 0); r[GO_PC] = head; res = run(i, 0x13, 0); if (res > FINE) return res; }
    r[GO_SINCE] = W->now;
    if (r[GO_EACH] && g_stepping == i) { frame(i, 0); r[GO_PC] = r[GO_EACH]; res = run(i, 3, 0); }
    return res;
}

static int able(int i, int event)                                      /* what its program's list says to an event */
{
    const go_program *p = program_of(i);
    return (uint32_t)event < p->events ? L->half[p->event + event] : 0xFF;
}

int go_event(int from, int to, int event, int n, const int32_t *args)
{
    go_object *o; int32_t *r, *said = from >= 0 ? &W->o[from].r[GO_RESULT] : &g_nothing;
    int answer[2] = { 0xFF, 0 }, res = UNANSWERED, entry, k, born;
    if (to < 0 || to >= GO_OBJECTS || !W->o[to].alive) return 0;
    if (!to) { W->o[0].r[GO_INTERRUPTER] = from >= 0 ? link_to(from) : 0; return *said = G->event ? G->event(from, event >> 8, args, n) : 0; }
    if (g_deep > 12) { trouble("events without end", to, event, from); return 0; }
    o = &W->o[to]; r = o->r; born = o->born; n = between(n, 0, 8);
    if (n && args && pointer(args) >> 24 != 0x40) {                    /* the game's own: put where a program can read them */
        int32_t *room = &W->o[0].r[100 + (g_count++ & 7) * 8];
        for (k = 0; k < n; k++) room[k] = args[k];
        args = room;
    }
    *said = 1; r[GO_INTERRUPTER] = from >= 0 ? link_to(from) : 0;
    if (r[GO_ANSWER]) {
        r[r[GO_SP]++] = event; r[r[GO_SP]++] = n ? pointer(args) : 0;
        frame(to, 2); r[GO_PC] = r[GO_ANSWER];
        res = run(to, 8, answer);
        if (!o->alive || o->born != born) return *said;
        if (res > FINE && res != UNANSWERED) { finish(to, 0); return *said; }
    }
    if (res == UNANSWERED) {
        entry = able(to, event >> 8);
        *said = entry != 0xFF;
        if (entry == 0xFF) return 0;
        if (entry & 0x8000) {
            for (k = 0; k < n; k++) r[r[GO_SP]++] = args[k];
            frame(to, n); r[GO_PC] = code_at(to, entry & 0x3FFF); r[GO_LAST_EVENT] = event;
            res = run(to, 3, 0);
            if (o->alive && o->born == born && res > FINE) finish(to, 0);
            return *said;
        }
        answer[0] = entry;
        if (answer[0] != 0xFF && (uint32_t)answer[0] < program_of(to)->states) {
            int block = r[GO_C];
            if (event == 0x1800 || event == 0x1900 || event == 0x2500) block &= ~2;
            if (block & (int)L->state[program_of(to)->state + answer[0]].flags) { *said = 0; return 0; }
        }
    } else *said = answer[1];
    if (answer[0] == 0xFF) return *said;
    r[GO_LAST_EVENT] = event;
    if (event == 0x1800 || event == 0x1900) r[GO_A] |= 0x10000;
    k = *said;
    res = state_to(to, answer[0], n, args);
    if (from >= 0 && W->o[from].alive) *said = k;
    if (o->alive && o->born == born && res > FINE && res != REFUSED) finish(to, 0);
    return k;
}

/* an event to many: which of them, by `kind` */
static void event_if(int from, int to, int event, int kind, int n, const int32_t *args, int *sent)
{
    int32_t a[6], b[6]; int klass = to ? (int)program_of(to)->klass : 0x100, k;
    if (!W->o[to].alive) return;
    if (kind >= 3 && kind <= 5 && klass != 0x300 && klass != 0x400) return;
    if (kind && from >= 0) {
        plain_box(to, a); plain_box(from, b);
        if (kind == 5) for (k = 0; k < 3; k++) { b[k] = W->o[from].r[GO_X + k] - W->o[from].r[GO_TURN_BY + k]; b[k + 3] = W->o[from].r[GO_X + k] + W->o[from].r[GO_TURN_BY + k]; }
        if (kind == 2 || kind == 3 ? !inside(&W->o[to].r[GO_X], b) : !meet(a, b)) return;
        if (kind == 5 && *sent > 2 && *sent % 5) { ++*sent; return; }
    }
    ++*sent;
    go_event(from, to, event, n, args);
}
static void event_below(int from, int32_t v, int event, int kind, int n, const int32_t *args, int *sent, int deep)
{
    int left = GO_OBJECTS, i, born; int32_t next;
    while ((i = go_link(v)) >= 0 && left--) {
        next = W->o[i].r[GO_SIBLING]; born = W->o[i].born;
        if (deep) event_below(from, W->o[i].r[GO_CHILDREN], event, kind, n, args, sent, deep - 1);
        if (W->o[i].alive && W->o[i].born == born) event_if(from, i, event, kind, n, args, sent);
        v = next;
    }
}
static void event_all(int from, int event, int kind, int n, const int32_t *args)
{
    int32_t given[8]; int k, sent = 0;
    for (k = 0; k < n && k < 8; k++) given[k] = args[k];
    for (k = 0; k < 8; k++) event_below(from, W->list[k], event, kind, n, given, &sent, 4);
}

/* ---- new objects ---- */
static void light(int i)
{
    int z = W->o[i].zone >= 0 ? W->o[i].zone : W->zone, k;
    if (z >= 0) for (k = 0; k < 24; k++) W->o[i].color[k] = L->zone[z].light[i ? 0 : 1][k];
}
static int make(int32_t into, int type, int subtype, int argc, const int32_t *args)
{
    int from = go_link(into), i, p = type >= 0 && type < 256 ? g_program_of[type] : -1, state; go_object *o; int32_t given[8];
    if (p < 0) return -1;                                              /* a kind that is left out */
    for (i = 1; i < GO_OBJECTS && W->o[i].alive; i++) {}
    if (i == GO_OBJECTS) { trouble("too many objects", from, type, subtype); return -1; }
    state = (uint32_t)(L->program[p].events + subtype) < L->program[p].event_all ? L->half[L->program[p].event + L->program[p].events + subtype] : 0xFF;
    if (state == 0xFF) { trouble("no start for this one", from, type, subtype); return -1; }
    argc = between(argc, 0, 8);
    memcpy(given, args, (size_t)argc * 4);
    o = &W->o[i]; memset(o, 0, sizeof *o);
    o->alive = 1; o->born = ++W->born; o->program = o->other = p; o->zone = -1;
    hook(i, into);
    if (from >= 0) { memcpy(&o->r[GO_X], &W->o[from].r[GO_X], 9 * 4); o->zone = W->o[from].zone; }
    else o->r[GO_SIZE] = o->r[GO_SIZE + 1] = o->r[GO_SIZE + 2] = 0x1000;
    if (type == 4 || type == 5 || type == 0x1D) o->zone = -1;
    o->r[GO_SELF] = link_to(i); o->r[GO_PLAYER] = link_to(0); o->r[GO_SUBTYPE] = subtype; o->r[GO_VOICE] = -2; o->r[62] = 0xFFFF;
    light(i);
    if (state_to(i, state, argc, given) > FINE) { finish(i, 0); return -1; }
    return i;
}

static int path_place(int i, int progress, int32_t out[3])
{
    int32_t *r = W->o[i].r, *side = &r[GO_MISC + 1]; const go_thing *t; const go_place *a, *b; int q, k, f, d[3], n, was;
    if (!r[GO_THING]) return 0;
    t = &L->thing[r[GO_THING] - 1];
    if (!t->length) return 0;
    q = magnitude(progress); k = q >> 8; f = q & 0xFF;
    if (k >= t->length) { k = t->length - 1; f = 0; }
    if (k && k == t->length - 1) { k--; f += 0x100; }
    a = &L->place[t->place + k]; b = a + 1;
    for (n = 0; n < 3; n++) out[n] = a->at[n] * 256;
    if (t->length == 1) return 1;
    for (n = 0; n < 3; n++) d[n] = (b->at[n] - a->at[n]) * 256;
    if (r[GO_B] & 0x8000) {                                            /* where on the path is it? */
        int x = d[0] >> 8, z = d[2] >> 8, len = root(x * x + z * z), dx, dz; int64_t along;
        if (!len) len = 1;
        along = ((int64_t)((r[GO_X] - out[0]) >> 4) * (d[0] >> 4) + (int64_t)((r[GO_Z] - out[2]) >> 4) * (d[2] >> 4)) / len;
        f = (int)(along / len);
        if (f > 0xFF && progress >> 8 < t->length - 1) return path_place(i, (k + 1) * 0x100, out);
        dx = magnitude((int)((along >> 4) * (d[0] >> 4) / len) + out[0] - r[GO_X]);
        dz = magnitude((int)((along >> 4) * (d[2] >> 4) / len) + out[2] - r[GO_Z]);
        *side = dz < dx ? dx + dz / 2 : dz + dx / 2;
        if (r[GO_PATH_WIDE] < *side || (f < 0 && !k) || f > 0xFF) r[GO_A] |= 0x200;
        if ((int64_t)d[2] * ((r[GO_X] - out[0]) >> 8) - (int64_t)d[0] * ((r[GO_Z] - out[2]) >> 8) < 0) *side = -*side;
    }
    was = r[GO_A];
    r[GO_A] = r[GO_ON_PATH] < 0 || t->length - 1 <= progress >> 8 ? was | 4 : was & ~4;
    r[GO_A] = ((r[GO_A] ^ was) & 4) && !(was & 0x10) ? r[GO_A] | 0x10 : r[GO_A] & ~0x10;
    n = magnitude(d[0]) > magnitude(d[2]) ? magnitude(d[0]) + magnitude(d[2]) / 2 : magnitude(d[2]) + magnitude(d[0]) / 2;
    if (r[GO_B] & 4) {
        int back = r[GO_B] & 2 && r[GO_A] & 4 ? -1 : 1;
        r[GO_AIM] = go_turn_to(d[0] * back, d[2] * back);
        if (r[GO_B] & 0x800) { r[GO_ROLL] = go_turn_to(d[0], d[2]); r[GO_AIM_PITCH] = -go_turn_to(d[1], n); }
    } else if (r[GO_B] & 0x800) { r[GO_AIM_PITCH] = go_turn_to(d[1], n); r[GO_ROLL] = go_turn_to(-d[0], -d[2]); }
    for (n = 0; n < 3; n++) out[n] += (int32_t)((int64_t)d[n] * f >> 8);
    return 1;
}

/* ---- the zones: those around the player are awake, their things are there ---- */
static int in_zone(int z, const int32_t *p)
{
    int k;
    for (k = 0; k < 3; k++) if (p[k] >> 8 < L->zone[z].at[k] || p[k] >> 8 >= L->zone[z].at[k] + L->zone[z].size[k]) return 0;
    return 1;
}
static int zone_at(const int32_t *p, int from)
{
    uint32_t k;
    if (from >= 0) {
        if (in_zone(from, p)) return from;
        for (k = 0; k < L->zone[from].besides; k++) if (in_zone(L->beside[L->zone[from].beside + k], p)) return L->beside[L->zone[from].beside + k];
    }
    for (k = 0; k < L->zones; k++) if (in_zone((int)k, p)) return (int)k;
    return -1;
}
static void fill(int z)
{
    const go_zone *q = &L->zone[z]; uint32_t k;
    for (k = 0; k < q->things; k++) {
        const go_thing *t = &L->thing[q->thing + k]; const int32_t *p = L->place[t->place].at; int32_t *r, under = 0; int i, n;
        uint8_t *id = id_of(t->id);
        if (t->type == 0x22) {                                         /* a crate: maybe on top of the last one */
            const int32_t *l = W->pile_thing ? L->place[L->thing[W->pile_thing - 1].place].at : 0;
            if (l && magnitude(p[0] - l[0]) <= 36 && magnitude(p[2] - l[2]) <= 36 && magnitude(p[1] - l[1] - 400) <= 36) under = W->pile_top;
            else W->pile_high = 0x19000;
            W->pile_thing = (int32_t)(q->thing + k) + 1; W->pile_top = under;
            if (*id & 3) W->pile_high += 0x19000;                      /* gone: the ones above it sit lower */
        }
        if (*id & 3 || t->group != 3 || !t->type) continue;
        i = make(LIST | (g_program_of[t->type] >= 0 && L->program[g_program_of[t->type]].klass == 0x300 ? 4 : 3), t->type, t->subtype, 0, &g_nothing);
        if (i < 0) continue;
        *id |= 1; r = W->o[i].r; W->o[i].zone = z;
        r[GO_ID] = t->id << 8; r[GO_THING] = (int32_t)(q->thing + k) + 1; r[GO_PATH] = t->length << 8;
        for (n = 0; n < 3; n++) { if (!(t->flags & 1)) r[GO_PITCH + n] = t->turn[n]; r[GO_MISC + n] = t->turn[n] * 256; }
        light(i);
        path_place(i, 0, &r[GO_X]);
        if (t->type != 0x22) continue;
        if (go_link(under) >= 0) { r[GO_SPEED] = under; W->o[go_link(under)].r[GO_SPEED + 1] = link_to(i); }
        r[GO_Y] += 0x19000 - W->pile_high;
        W->pile_top = link_to(i);
        if (!(q->flags >> 16 & 4)) { r[GO_WAIT] = ((p[2] / 4 >> 4) ^ (p[0] / 4)) & 7; if (r[GO_WAIT]) r[GO_B] |= 0x10000000; }
    }
}
static void zones(void)
{
    uint8_t steps[128]; uint32_t k, z; int s, n; int32_t was[4];
    n = zone_at(&W->o[0].r[GO_X], W->zone);
    if (n >= 0) W->zone = W->o[0].zone = n;
    if (W->zone < 0) return;
    memset(steps, 99, sizeof steps); steps[W->zone] = 0;
    for (s = 0; s <= NEAR_ZONES; s++) for (z = 0; z < L->zones; z++)
        if (steps[z] == s) for (k = 0; k < L->zone[z].besides; k++) { n = L->beside[L->zone[z].beside + k]; if (steps[n] > s + 1) steps[n] = (uint8_t)(s + 1); }
    memcpy(was, W->awake, sizeof was); memset(W->close, 0, sizeof W->close);
    for (z = 0; z < L->zones; z++) if (steps[z] < 2) W->close[z >> 5] |= (int32_t)(1u << (z & 31));
    for (z = 0; z < L->zones; z++) {
        int awake = was[z >> 5] >> (z & 31) & 1, i;
        if (awake && steps[z] > NEAR_ZONES + 1) {
            W->awake[z >> 5] &= ~(1 << (z & 31));
            for (i = 1; i < GO_OBJECTS; i++)
                if (W->o[i].alive && W->o[i].zone == (int)z && !(W->o[i].r[GO_B] & 0x1000000) && !(W->o[i].r[GO_FLAGS] & 0x40000)) finish(i, 1);
        } else if (!awake && steps[z] <= NEAR_ZONES) { W->awake[z >> 5] |= (int32_t)(1u << (z & 31)); fill((int)z); }
    }
}

/* the ground under a place, the tops of things too */
static int floor_under(int i, const int32_t *at, int32_t *high)
{
    int found = G->floor && G->floor(at, high), k; int32_t best = found ? *high : INT32_MIN, b[6];
    for (k = 1; k < GO_OBJECTS; k++) {
        if (k == i || !W->o[k].alive || !(W->o[k].r[GO_B] & GO_B_TOP) || W->o[i].r[GO_CREATOR] == link_to(k) || W->o[i].r[GO_PARENT] == link_to(k)) continue;
        go_box(k, b);
        if (at[0] < b[0] - 20000 || at[0] > b[3] + 20000 || at[2] < b[2] - 20000 || at[2] > b[5] + 20000) continue;
        if (at[1] >= b[1] && at[1] <= b[4]) { *high = b[4]; return 1; }
        if (b[4] <= at[1] && b[4] > best) { best = b[4]; found = 1; }
    }
    *high = best;
    return found;
}

/* ---- the machine ---- */
static int32_t *operand(int i, uint32_t n)                             /* the number an instruction means; one it takes comes off the stack */
{
    go_object *o = &W->o[i]; int32_t *r = o->r;
    if (n < 0x800) {
        const go_program *p = &L->program[n < 0x400 ? o->program : o->other];
        return (n & 0x3FF) < p->pools ? (int32_t *)&L->word[p->pool + (n & 0x3FF)] : 0;
    }
    if (n < 0xB00) {
        g_spare_at ^= 1;
        g_spare[g_spare_at] = n < 0xA00 ? (int32_t)((n & 0x1FF) ^ 0x100) * 256 - 0x10000 : (int32_t)((n & 0xFF) ^ 0x80) * 16 - 0x800;
        return &g_spare[g_spare_at];
    }
    if (n < 0xB80) { int k = r[GO_FP] + (int)((n & 0x7F) ^ 0x40) - 0x40; return k > 0 && k < GO_WORDS ? &r[k] : 0; }
    if (n < 0xC00) return 0;
    if (n < 0xE00) { int k = go_link(r[n >> 6 & 7]); return k >= 0 ? &W->o[k].r[n & 63] : 0; }
    if (n == 0xE1F) return r[GO_SP] > 63 && r[GO_SP] <= GO_WORDS ? &r[--r[GO_SP]] : 0;
    return (n & 0x1FF) < GO_WORDS ? &r[n & 0x1FF] : 0;
}
static int32_t *target(int i, uint32_t n)                              /* ...or puts */
{
    int32_t *r = W->o[i].r;
    if (n < 0xB00) { if (n < 0x800) trouble("a constant is written", i, (int)n, 0); return &g_nothing; }
    if (n == 0xE1F) return r[GO_SP] >= 0 && r[GO_SP] < GO_WORDS ? &r[r[GO_SP]++] : &g_nothing;
    r = operand(i, n);
    return r ? r : &g_nothing;
}
static int32_t value(int i, uint32_t n) { const int32_t *p = operand(i, n); return p ? *p : 0; }
static int holds(int i, uint32_t w) { int kind = w >> 20 & 3; int32_t v = kind ? value(i, 0xE00 | (w >> 14 & 63)) : 1; return kind == 2 ? !v : v != 0; }

static int nearest(int i, int classes, int event)                      /* of the robots and animals: the one closest to an object, able to take an event */
{
    int k, best = -1, far = INT32_MAX, d;
    for (k = 1; k < GO_OBJECTS; k++) {
        if (k == i || !W->o[k].alive || !(1 << (program_of(k)->klass >> 8) & classes) || (event != 0xFF00 && able(k, event >> 8) == 0xFF)) continue;
        d = far_apart(&W->o[i].r[GO_X], &W->o[k].r[GO_X]);
        if (d < far) { far = d; best = k; }
    }
    return best;
}

static void many(int i, uint32_t w)                                    /* 1C, the instruction for everything else */
{
    int32_t *r = W->o[i].r, *b = operand(i, w & 0xFFF), *q; int what = w >> 20 & 15, how = (int)((w >> 15 & 31) ^ 16) - 16, l = go_link(r[w >> 12 & 7]), k;
    int32_t none[3] = { 0, 0, 0 }, *at = b ? b : none, *of = l >= 0 ? &W->o[l].r[GO_X] : none, box[6]; uint8_t *id;
#define PUSH(v) do { int32_t v_ = (v); if (r[GO_SP] >= 0 && r[GO_SP] < GO_WORDS) r[r[GO_SP]++] = v_; } while (0)
    switch (what) {
    case 0: q = b && *b ? word_at(*b, how) : 0; if (b) PUSH(q ? *q : 0); break;
    case 1: case 6: q = what == 6 ? at : &r[GO_X];
        if (how & 1) PUSH(distance(q, of, how & 2));
        else if (how & 2) { int32_t x[3] = { q[0], 0, q[2] }, y[3] = { of[0], 0, of[2] }; PUSH(far_apart(x, y)); }
        else PUSH(far_apart(q, of));
        break;
    case 2: PUSH(r[GO_B] & 0x200200 ? go_turn_to(at[0] - of[0], at[1] - of[1]) : go_turn_to(at[0] - of[0], at[2] - of[2])); break;
    case 3: k = at[0] >> 8; PUSH(l >= 0 && k >= 0 && k < GO_WORDS ? W->o[l].r[k] : 0); break;
    case 4: k = at[0] >> 8; { int32_t v = value(i, 0xE1F); if (l >= 0 && k >= 0 && k < GO_WORDS) W->o[l].r[k] = v; } break;
    case 5: k = go_turn_to(of[0] - r[GO_X], of[2] - r[GO_Z]) - (r[GO_HEADING] & 0xFFF); PUSH(magnitude(k) > 0x7FF ? -k & 0xFFF : k); break;
    case 7:
        if (!b) break;
        for (k = 1; k < GO_OBJECTS && !(W->o[k].alive && W->o[k].r[GO_THING] && W->o[k].r[GO_ID] == *b); k++) {}
        PUSH(*b && k < GO_OBJECTS ? link_to(k) : 0); break;
    case 8: if (b) { id = id_of(own_id(*b)); if (how) *id &= ~2; else *id |= 2; } break;
    case 9: k = b ? zone_at(b, W->zone) : W->zone; if (k >= 0 && l >= 0) W->o[l].zone = k; break;
    case 10:
        if (!b) break;
        id = id_of(own_id(*b));
        switch (how) { case 0: *id &= ~4; break; case 1: *id |= 4; break; case 2: case 4: *id &= ~8; break; case 3: case 5: *id |= 8; break; case 8: *id &= ~1; break; case 9: *id |= 1; break; }
        break;
    case 11: k = b ? *id_of(own_id(*b)) : -1; if (how >= 1 && how <= 3) PUSH(k < 0 ? 0 : how == 1 ? !(k & 2) : how == 2 ? k & 4 : k & 8); break;
    case 12:
        if (how == 0) { memcpy(W->id_saved, W->id, sizeof W->id); W->saves++; if (G->save) G->save(i); }
        else if (how == 1) { if (G->restart) G->restart(); }
        else if (how == 2) { unhook(i); hook(i, LIST | (at[0] >> 8 & 7)); }
        else if (how == 4) { k = go_link(at[0]); if (k >= 0) W->o[k].zone = W->zone; }
        else if (how == 5) { if (G->song) G->song(-1); }
        else if (how == 6) { if (G->song) G->song(at[0] >> 8); }
        else if (how == 7) { for (k = 1; k < GO_OBJECTS; k++) if (k != i && W->o[k].alive && W->o[k].zone >= 0) finish(k, 1); }
        else if (how == -8) PUSH(go_turn_to(of[1] - at[1], distance(of, at, 1)));
        else if (how == 9 && G->leave) G->leave(at[0] >> 8);
        break;
    case 13: k = nearest(l >= 0 ? l : i, w >> 15 & 31, at[0]); PUSH(k >= 0 ? link_to(k) : 0); break;
    case 14: k = 0; if (l >= 0) { plain_box(l, box); k = inside(at, box); } PUSH(k); break;
    case 15: r[GO_RESULT] = 0; break;
    }
}

static void vector(int i, uint32_t w)                                  /* 85 */
{
    int32_t *r = W->o[i].r, *x = &r[GO_X + (w >> 12 & 7) * 3], *y = &r[GO_X + (w >> 15 & 7) * 3], *b = operand(i, w & 0xFFF), v = b ? *b : 0, off[3]; int k, l; uint32_t f;
    switch (w >> 18 & 7) {
    case 0: if (path_place(i, v, off)) { memcpy(x, off, 12); r[GO_FLOOR] = x[1]; } break;
    case 1: W->o[i].alive = 2; x[0] = x[1] = x[2] = 0; break;          /* from now on it is on the screen: the way to a counter, not shown here */
    case 2: k = r[GO_AIM]; x[0] = (int32_t)((int64_t)(go_sine(k) >> 4) * v >> 8); x[r[GO_B] & 0x200200 ? 1 : 2] = (int32_t)((int64_t)(cosine(k) >> 4) * v >> 8); r[GO_PACE] = v; break;
    case 4: case 5:
        off[2] = v; off[1] = value(i, 0xE1F); off[0] = value(i, 0xE1F);
        if ((w >> 18 & 7) == 4) turned(off, x, &r[GO_PITCH], &r[GO_SIZE], y);
        else { int32_t t[3] = { r[GO_TURN_BY], r[GO_AIM], r[GO_AIM_PITCH] }; turned(off, x, t, 0, y); }
        break;
    case 6: {
        const go_picture *q; l = go_link(r[w >> 21 & 7]); k = v >> 8;
        if (l < 0) break;
        q = go_shows(l, &f); memcpy(x, &W->o[l].r[GO_X], 12);
        if (q && q->kind == 1) {
            const go_frame *g = &L->frame[q->first + f]; const go_model *m = g->model < L->models ? &L->model[g->model] : 0; int n;
            if (!m || (uint32_t)k >= g->points) break;
            for (n = 0; n < 3; n++) off[n] = (L->point[g->point + k].at[n] - 128 + g->off[n]) * (int32_t)(0x400 * (int64_t)m->scale[n] >> 12);
            turned(off, &W->o[l].r[GO_X], &W->o[l].r[GO_PITCH], &W->o[l].r[GO_SIZE], x);
        } else if (!l) x[1] += (W->o[0].box[4] + W->o[0].box[1]) / 2;
        break; }
    case 7: memcpy(off, x, 12); memcpy(y, off, 12); break;
    }
}

static int show(int i, uint32_t w)                                     /* the picture and how long */
{
    int32_t *r = W->o[i].r; int flip = w >> 22 & 3;
    r[r[GO_SP]++] = (int32_t)((w >> 16 & 63) << 24) | (W->now & 0xFFFFFF);
    if (flip != 3) r[GO_SIZE] = flip == 0 ? magnitude(r[GO_SIZE]) : flip == 1 ? -magnitude(r[GO_SIZE]) : -r[GO_SIZE];
    bounds(i);
    return FINE;
}

static int run(int i, int mode, int *answer)
{
    go_object *o = &W->o[i]; int32_t *r = o->r; int born = o->born, left = LIMIT, res = FINE;
    if (++g_deep > 24) { trouble("too deep", i, o->program, o->state); g_deep--; return FINE; }
    for (;;) {
        uint32_t pc = (uint32_t)r[GO_PC], at = pc & 0xFFFF, w; int32_t a, b, *p; int k, n;
        const go_program *own = &L->program[(pc >> 16 & 0xFF) < L->programs ? pc >> 16 & 0xFF : 0];
        if (pc >> 28 != 3 || at >= own->codes || r[GO_SP] < 64 || r[GO_SP] > GO_WORDS - 12 || !left--) {
            trouble(pc >> 28 != 3 || at >= own->codes ? "it ran out of its program" : left < 0 ? "it does not come to an end" : "its stack is broken", i, o->program << 8 | o->state, (int)pc);
            res = ENDED; break;
        }
        w = (uint32_t)L->word[own->code + at]; r[GO_PC] = (int32_t)(pc + 1); g_go_steps++;
        k = w >> 24;
        if (k <= 0x0F || k == 0x15 || k == 0x1B || k == 0x1D || k == 0x1E || k == 0x21) {
            a = value(i, w >> 12 & 0xFFF); b = value(i, w & 0xFFF);
            switch (k) {
            case 0x00: b = (int32_t)((uint32_t)b + (uint32_t)a); break;
            case 0x01: b = (int32_t)((uint32_t)b - (uint32_t)a); break;
            case 0x02: b = (int32_t)((uint32_t)b * (uint32_t)a); break;
            case 0x03: b = a ? (int32_t)((int64_t)b / a) : 0; break;
            case 0x04: b = b == a; break;
            case 0x05: b = b && a; break;
            case 0x06: b = b || a; break;
            case 0x07: b &= a; break;
            case 0x08: b |= a; break;
            case 0x09: b = b < a; break;
            case 0x0A: b = b <= a; break;
            case 0x0B: b = b > a; break;
            case 0x0C: b = b >= a; break;
            case 0x0D: b = a ? (int32_t)((int64_t)b % a) : 0; break;
            case 0x0E: b ^= a; break;
            case 0x0F: b = (a & b) == a; break;
            case 0x15: b = a < 0 ? b >> (-a & 31) : (int32_t)((uint32_t)b << (a & 31)); break;
            case 0x1B: b += (int32_t)((int64_t)a * DT / 1024); break;
            case 0x1D: n = a > 0xFFFF; b = a ? (int32_t)((int64_t)((go_sine((int32_t)((uint32_t)b << 11) / a - 0x400) + 0x1000) >> (n ? 2 : 0)) * a >> (n ? 11 : 13)) : 0; break;
            case 0x1E: b = b ? (int32_t)(((int64_t)a + W->time) % b) : 0; break;
            case 0x21: default: b = turn_between(b, a);
            }
            r[r[GO_SP]++] = b;
            continue;
        }
        switch (k) {
        case 0x10: a = value(i, w >> 12 & 0xFFF); b = value(i, w & 0xFFF); PUSH(random_below(a - b) + b); break;
        case 0x11: a = value(i, w >> 12 & 0xFFF); *target(i, w & 0xFFF) = a; break;
        case 0x12: a = value(i, w >> 12 & 0xFFF); *target(i, w & 0xFFF) = !a; break;
        case 0x14: a = pointer(operand(i, w >> 12 & 0xFFF)); *target(i, w & 0xFFF) = a; break;
        case 0x17: a = value(i, w >> 12 & 0xFFF); *target(i, w & 0xFFF) = ~a; break;
        case 0x19: a = value(i, w >> 12 & 0xFFF); *target(i, w & 0xFFF) = magnitude(a); break;
        case 0x13: case 0x22: case 0x25:
            n = 0x100;
            if ((w >> 12 & 0xFFF) == 0xBF0) { n = value(i, 0xE1F); a = value(i, 0xE1F); } else a = value(i, w >> 12 & 0xFFF);
            p = operand(i, w & 0xFFF); b = p ? *p : 0;
            if (k == 0x25) { PUSH(turn(b, a, n, 0)); break; }
            if (k == 0x22) { n = magnitude(n); PUSH(magnitude(a - b) < n ? a : a > b ? b + n : b - n); break; }
            if (!p) break;                                             /* to and fro between nothing and a limit */
            if (a < 0) { b -= n; if (b <= a) b = -2 * n - a; } else { b += n; if (b >= a) b = 2 * n - a; }
            if ((w & 0xFFF) == 0xE1F) p = target(i, 0xE1F);
            *p = b; PUSH(a < 0 ? -magnitude(b) : magnitude(b)); break;
        case 0x16: case 0x26:                                          /* one or two; the second is taken first */
            n = (w >> 12 & 0xFFF) != 0xBE0; p = n ? operand(i, w >> 12 & 0xFFF) : 0; a = k == 0x26 ? pointer(p) : p ? *p : 0;
            p = operand(i, w & 0xFFF); b = k == 0x26 ? pointer(p) : p ? *p : 0;
            PUSH(b); if (n) PUSH(a);
            break;
        case 0x18: r[w >> 14 & 63] = code_at(i, w & 0x3FFF); break;
        case 0x1A: PUSH(0); break;                                     /* a button of the pad */
        case 0x1C: many(i, w); break;
        case 0x1F: a = value(i, w & 0xFFF) >> 8; PUSH(a >= 0 && a < GO_GLOBALS ? W->global[a] : 0); break;
        case 0x20: b = value(i, w >> 12 & 0xFFF); a = value(i, w & 0xFFF) >> 8; if (a >= 0 && a < GO_GLOBALS) W->global[a] = b; break;
        case 0x23: n = go_link(r[w >> 12 & 7]); a = w >> 15 & 63; PUSH(n >= 0 && a < 24 ? (int32_t)(uint16_t)W->o[n].color[a] : 0); break;
        case 0x24: n = go_link(r[w >> 12 & 7]); a = w >> 15 & 63; b = value(i, w & 0xFFF); if (n >= 0 && a < 24) W->o[n].color[a] = (int16_t)b; break;
        case 0x27: a = value(i, w >> 12 & 0xFFF) >> 8; *target(i, w & 0xFFF) = PICTURE | o->program << 16 | (a & 0xFFFF); break;
        case 0x80: case 0x81: break;

        case 0x82:                                                     /* go on elsewhere, to another state, or back */
            if (!holds(i, w)) break;
            if (!(w >> 22 & 3)) { r[GO_PC] += (int)((w & 0x3FF) ^ 0x200) - 0x200; r[GO_SP] -= w >> 10 & 15; break; }
            if ((w >> 22 & 3) == 1) {
                n = w & 0x3FFF; a = r[GO_C] | (r[GO_SAFE] >= 2 && r[GO_SAFE] <= 4 ? 0x1002 : 0);
                if ((uint32_t)n < program_of(i)->states && a & (int)L->state[program_of(i)->state + n].flags) break;
                res = state_to(i, n, 0, 0);
                if (!o->alive || o->born != born) { res = ENDED; goto done; }
                if (mode & 2 || (res > FINE && res != REFUSED)) goto done;
                if (res == REFUSED) { res = FINE; break; }
                r[GO_SP]--; break;
            }
        back:
            n = r[GO_FP]; a = r[n + 2] >> 16;
            if (!a) { res = ENDED; goto done; }
            r[GO_PC] = r[n + 1]; b = r[n] & 0xFFFF; r[GO_SP] = r[n + 2] & 0xFFFF; r[GO_FP] = a; res = FINE;
            if (mode & 8) {
                if (!(mode & 0x20)) { res = UNANSWERED; goto done; }
                if ((w >> 24) == 0x82 && answer) answer[0] = 0xFF;
                goto done;
            }
            if (mode & 1) { if (mode & 0x10) PUSH(0); goto done; }
            if (b != 0xFFFF) mode = b;
            break;
        case 0x83: r[GO_FRAME] = (w & 0x7F) << 8; r[GO_SHOWN] = PICTURE | o->program << 16 | (w >> 7 & 0x1FF); show(i, w); if (mode & 4) goto done; break;
        case 0x84: r[GO_FRAME] = value(i, w & 0xFFF); show(i, w); if (mode & 4) goto done; break;
        case 0x85: vector(i, w); break;
        case 0x86:
            n = r[GO_SP]; r[n] = mode; r[n + 1] = r[GO_PC]; r[n + 2] = (n - (int)(w >> 20 & 15)) | r[GO_FP] << 16;
            r[GO_FP] = n; r[GO_SP] = n + 3; r[GO_PC] = code_at(i, w & 0x3FFF); mode &= ~9; break;
        case 0x87: case 0x8F: case 0x90:                               /* tell another one, all, or its children */
            n = w >> 18 & 7; p = operand(i, w & 0xFFF); b = p ? *p : 0;
            a = value(i, 0xE00 | (w >> 12 & 63));
            r[GO_A] &= ~0x20000;
            { const int32_t *args = &r[r[GO_SP] - n]; int l = go_link(r[w >> 21 & 7]), sent = 0;
              if (!p || !a || (k != 0x8F && l < 0)) r[GO_RESULT] = 0;
              else if (k == 0x87) go_event(i, l, b, n, args);
              else if (k == 0x8F) event_all(i, b, w >> 21 & 7, n, args);
              else { int32_t given[8]; memcpy(given, args, (size_t)n * 4); event_below(i, W->o[l].r[GO_CHILDREN], b, w >> 21 & 7, n, given, &sent, 1); } }
            if (!o->alive || o->born != born) { res = ENDED; goto done; }
            if (!(r[GO_A] & 0x20000)) r[GO_SP] -= n;
            else if (mode & 2) goto done;
            else r[GO_SP]--;
            break;
        case 0x88: case 0x89:                                          /* the answer to an event: no, yes */
            if (!(mode & 8)) break;
            if (!holds(i, w)) { if (!(w >> 22 & 3)) { r[GO_PC] += (int)((w & 0x3FF) ^ 0x200) - 0x200; r[GO_SP] -= w >> 10 & 15; } break; }
            mode |= 0x20;
            if (answer) answer[1] = k == 0x89;
            if ((w >> 22 & 3) == 1) { if (answer) answer[0] = w & 0x3FFF; goto back; }
            if ((w >> 22 & 3) == 2) { if (answer) answer[0] = 0xFF; goto back; }
            break;
        case 0x8A: case 0x91:                                          /* new ones, its children */
            n = w >> 20 & 15; a = w & 63;
            if (!a) a = value(i, 0xE1F) >> 8;
            r[GO_SP] -= n;
            { int32_t given[16]; int c = -1; memcpy(given, &r[r[GO_SP]], (size_t)n * 4);
              for (a = between(a, 0, 32); a; a--) { c = make(link_to(i), w >> 12 & 255, w >> 6 & 63, n, given); if (c >= 0) W->o[c].r[GO_CREATOR] = link_to(i); }
              r[GO_RESULT] = c >= 0 ? link_to(c) : 0; }
            break;
        case 0x8C:
            a = value(i, w >> 12 & 0xFFF); b = value(i, w & 0xFFF);
            if (b >> 24 == 0x50) { p = word_at(b, 0); b = p ? *p : 0; }
            r[GO_VOICE] = (uint32_t)b >> 24 == 0xE1 && G->sound ? G->sound(i, b & 0xFFFF, a) : -1; break;
        case 0x8D: a = value(i, w & 0xFFF); b = w >> 12 & 63 ? value(i, 0xE00 | (w >> 12 & 63)) : 0; if (G->sound_set) G->sound_set(i, w >> 18 & 63, a, b); break;
        case 0x8E: {                                                   /* the ground */
            int32_t *x = &r[GO_X + (w >> 12 & 7) * 3], *y = &r[GO_X + (w >> 15 & 7) * 3], high = 0, from[3] = { x[0], x[1], x[2] };
            n = w >> 18 & 7;
            if (n && n < 6) { r[GO_RESULT] = floor_under(i, from, &high); if (r[GO_RESULT]) from[1] = high; y[0] = from[0]; y[1] = from[1]; y[2] = from[2]; }
            else if (!n) r[GO_RESULT] = 0;
            break; }
        case 0x8B: PUSH(0); break;
        default: trouble("an instruction nobody knows", i, (int)w, o->program << 8 | o->state); res = ENDED; goto done;
        }
        if (o->alive && o->born == born) continue;
        res = ENDED;
    done:
        break;
    }
    g_deep--;
    return res;
}

/* ---- a thirtieth of a second for one object ---- */
static void touch(int i)
{
    int32_t *r = W->o[i].r, *j = W->o[0].r, a[6], b[6], c[6]; int k, other;
    go_box(i, a); plain_box(0, b);
    if (!meet(a, b)) { r[GO_COLLIDER] = 0; return; }
    other = go_link(j[GO_COLLIDER]);
    if (j[GO_COLLIDER] && other > 0 && other != i && far_apart(&j[GO_X], &r[GO_X]) >= far_apart(&j[GO_X], &W->o[other].r[GO_X])) r[GO_COLLIDER] = link_to(0);
    else { r[GO_COLLIDER] = link_to(0); j[GO_COLLIDER] = link_to(i); }
    for (k = 0; k < 6; k++) c[k] = a[k] + (k % 3 == 1 ? 0 : k < 3 ? r[GO_CORE] : -r[GO_CORE]);
    if (r[GO_CORE] && meet(c, b)) r[GO_A] |= 0x1000;
}
static void movement(int i)
{
    int32_t *r = W->o[i].r; int k;
    r[GO_A] &= (int32_t)0xFFCAA07E;
    if (r[GO_B] & 1) r[GO_HEADING] = turn(r[GO_HEADING], r[GO_AIM], r[GO_TURN_BY], r);
    if (r[GO_B] & 0x80000) r[GO_HEADING] = turn_one_way(r[GO_HEADING], r[GO_AIM], r[GO_TURN_BY], r);
    if (r[GO_B] & 0x2000) r[GO_PITCH] = turn(r[GO_PITCH], r[GO_AIM_PITCH], r[GO_PITCH_BY], 0);
    if (program_of(i)->type != 5) r[GO_COLLIDER] = 0;
    if (r[GO_B] & 0x40) {
        int32_t was[3] = { r[GO_X], r[GO_Y], r[GO_Z] }, on[3] = { 0, 0, 0 };
        for (k = 0; k < 3; k++) r[GO_X + k] += (int32_t)((int64_t)r[GO_SPEED + k] * DT / 1024);
        if (r[GO_B] & 8 && r[GO_SPEED + 1] <= 0) {                     /* not through the ground */
            int32_t from[3] = { r[GO_X], was[1] + 100 * 256, r[GO_Z] }, high;
            r[GO_LAST_EVENT] = 0xFF;
            if (floor_under(i, from, &high) && r[GO_Y] <= high) { r[GO_Y] = high; r[GO_A] |= 1; r[GO_LANDED] = W->now; r[GO_LANDED_AT] = r[GO_SPEED + 1]; r[GO_SPEED + 1] = 0; }
        }
        if (r[GO_B] & 0x8000) { path_place(i, 0, on); r[GO_FLOOR] = on[1]; if (r[GO_A] & 0x200) memcpy(&r[GO_X], was, 12); }
        if (r[GO_B] & 0x1000) for (k = 0; k < 3; k++) r[GO_SPEED + k] = r[GO_SPEED + k] >= r[GO_AIM_PITCH] ? r[GO_AIM_PITCH] : r[GO_SPEED + k] < -r[GO_AIM_PITCH] ? -r[GO_AIM_PITCH] : r[GO_SPEED + k];
        if (r[GO_B] & 0x4000 && r[GO_Y] <= r[GO_FLOOR]) {
            r[GO_Y] = r[GO_FLOOR]; r[GO_A] |= 1; r[GO_LANDED] = W->now;
            if (r[GO_SPEED + 1] < 0) { r[GO_LANDED_AT] = r[GO_SPEED + 1]; r[GO_SPEED + 1] = 0; }
        }
    }
    if (r[GO_B] & 0x20) { r[GO_SPEED + 1] -= DT * GRAVITY; if (r[GO_SPEED + 1] < -FALL) r[GO_SPEED + 1] = -FALL; }
}
static void step(int i)
{
    go_object *o = &W->o[i]; int32_t *r = o->r; int born = o->born, res = FINE; uint32_t w;
    if (!i || !o->alive) return;
    if (r[GO_B] & 0x10000000 && r[GO_WAIT]) { if (!--r[GO_WAIT]) r[GO_B] &= ~0x10000000; return; }
    r[GO_SEEN] = W->now; g_stepping = i;
    if (r[GO_B] & GO_B_TOUCH) touch(i);
    if (r[GO_EACH]) { frame(i, 0); r[GO_PC] = r[GO_EACH]; res = run(i, 3, 0); }
    if (res <= FINE && o->alive && o->born == born && r[GO_SP] > 0 && r[GO_SP] <= GO_WORDS) {
        w = (uint32_t)r[r[GO_SP] - 1];
        if (w >> 24 <= (uint32_t)W->now - (w & 0xFFFFFF)) { r[GO_SP]--; res = run(i, 4, 0); }
    }
    g_stepping = -1;
    if (!o->alive || o->born != born) return;
    if (res > FINE && res != REFUSED) { finish(i, 0); return; }
    movement(i);
    r[GO_A] &= ~0x20;
    if (r[GO_B] & 0x100000) light(i);
}
static void walk(int32_t v)
{
    int left = GO_OBJECTS, i, born; int32_t next;
    while ((i = go_link(v)) >= 0 && left--) {
        next = W->o[i].r[GO_SIBLING]; born = W->o[i].born;
        step(i);
        if (W->o[i].alive && W->o[i].born == born) walk(W->o[i].r[GO_CHILDREN]);
        v = next;
    }
}

void go_step(void)
{
    int k;
    W->now = (W->now + 1) & 0xFFFFFF; W->time++; g_go_steps = 0; g_deep = 0; g_stepping = -1;
    zones();
    W->o[0].r[GO_SEEN] = W->now; W->o[0].r[GO_COLLIDER] = 0;
    walk(W->o[0].r[GO_CHILDREN]);
    for (k = 0; k < 8; k++) walk(W->list[k]);
}

int go_new(int parent, int type, int subtype, int n, const int32_t *args)
{
    const int i = make(link_to(parent), type, subtype, n, args);
    if (i >= 0) W->o[i].r[GO_CREATOR] = link_to(parent);
    return i;
}

void go_restart(void)
{
    int i;
    event_all(-1, 0x1300, 0, 0, 0);
    for (i = 1; i < GO_OBJECTS; i++) finish(i, 0);
    for (i = 0; i < GO_IDS / 4; i++) W->id[i] = W->id_saved[i] & (int32_t)0xFEFEFEFE;
    memset(W->awake, 0, sizeof W->awake); memset(W->list, 0, sizeof W->list);
    W->time = 0; W->zone = -1; W->pile_top = W->pile_thing = 0; W->global[2] = W->global[4] = 0xFFFF;
}

void go_resume(const go_level *l, go_world *w, const go_game *g)
{
    uint32_t k;
    L = l; W = w; G = g; g_told = 0;
    memset(g_program_of, -1, sizeof g_program_of);
    for (k = 0; k < l->programs; k++) if (l->program[k].type < 256) g_program_of[l->program[k].type] = (int16_t)k;
}
void go_start(const go_level *l, go_world *w, const go_game *g)
{
    go_resume(l, w, g);
    memset(w, 0, sizeof *w);
    w->zone = -1; w->seed = 1; w->now = 1000; w->pile_high = 0x19000;
    w->o[0].alive = 1; w->o[0].r[GO_SELF] = w->o[0].r[GO_PLAYER] = link_to(0); w->o[0].zone = -1;
    w->o[0].r[GO_SIZE] = w->o[0].r[GO_SIZE + 1] = w->o[0].r[GO_SIZE + 2] = 0x1000;
    w->global[0] = (int32_t)l->level << 8; w->global[2] = w->global[4] = 0xFFFF; w->global[9] = -1;       /* as Crash has them at a level's start */
    w->global[17] = 0x100; w->global[19] = -1; w->global[20] = 99; w->global[43] = 17; w->global[46] = w->global[47] = w->global[67] = 1;
}

/* ---- the block from the disc: every number in it checked once, so the machine above need not ---- */
int go_open(go_level *l, const void *block, uint32_t bytes, uint32_t textures)
{
    static const uint16_t size[] = { 64, 4, 2, 16, 16, 64, 6, 24, 12, 8, 16, 144, 24, 12, 2, 8, 1, 1, 1 };
    const uint8_t *b = block; const uint32_t *h = block, *t = h + 11; const void *at[19]; uint32_t n[19], k, j;
    memset(l, 0, sizeof *l);
    if (bytes < 44 + sizeof at / sizeof at[0] * 8 || memcmp(b, "TPTH", 4) || h[1] != 1 || h[2] > bytes) return 0;
    memcpy(l->at, h + 3, 28); l->level = h[10];
    for (k = 0; k < 19; k++) {
        n[k] = t[2 * k + 1]; at[k] = b + t[2 * k];
        if (t[2 * k] & 3 || t[2 * k] > h[2] || n[k] > (h[2] - t[2 * k]) / size[k]) return 0;
    }
    l->program = at[0]; l->programs = n[0]; l->word = at[1]; l->words = n[1]; l->half = at[2]; l->halves = n[2]; l->state = at[3]; l->states = n[3];
    l->picture = at[4]; l->pictures = n[4]; l->frame = at[5]; l->frames = n[5]; l->point = at[6]; l->points = n[6]; l->model = at[7]; l->models = n[7];
    l->polygon = at[8]; l->polygons = n[8]; l->sprite = at[9]; l->sprites = n[9]; l->part = at[10]; l->parts = n[10]; l->zone = at[11]; l->zones = n[11];
    l->thing = at[12]; l->things = n[12]; l->place = at[13]; l->places = n[13]; l->beside = at[14]; l->besides = n[14]; l->sound = at[15]; l->sounds = n[15];
    l->sample = at[16]; l->samples = n[16]; l->voices = at[17]; l->voices_bytes = n[17]; l->notes = at[18]; l->notes_bytes = n[18];
#define RANGE(first, count, all) ((count) <= (all) && (first) <= (all) - (count))
    if (l->programs > 255 || l->zones > 128 || !l->zones) return 0;
    for (k = 0; k < l->programs; k++) {
        const go_program *p = &l->program[k];
        if (p->stack < 64 || p->stack > 100 || !RANGE(p->code, p->codes, l->words) || !RANGE(p->pool, p->pools, l->words) || !RANGE(p->event, p->event_all, l->halves)
            || p->events > p->event_all || !RANGE(p->state, p->states, l->states) || !RANGE(p->shown, p->shown_all, l->halves)) return 0;
        for (j = 0; j < p->shown_all; j++) if (l->half[p->shown + j] != 0xFFFF && l->half[p->shown + j] >= l->pictures) return 0;
    }
    for (k = 0; k < l->pictures; k++) {
        const go_picture *p = &l->picture[k];
        if (p->kind == 1 ? !RANGE(p->first, p->frames, l->frames) : p->kind == 2 ? !RANGE(p->first, p->frames, l->sprites)
            : p->kind != 5 || p->parts > 256 || p->frames > 256 || !RANGE(p->first, p->frames * p->parts, l->parts)) return 0;
    }
    for (k = 0; k < l->frames; k++) {
        const go_frame *f = &l->frame[k]; const go_model *m = f->model < l->models ? &l->model[f->model] : 0;
        if (f->points > 4096 || !RANGE(f->point, f->points, l->points)) return 0;
        if (m) for (j = 0; j < m->polygons && RANGE(m->polygon, m->polygons, l->polygons); j++) {
            const go_polygon *q = &l->polygon[m->polygon + j];
            if (q->v[0] >= f->points || q->v[1] >= f->points || q->v[2] >= f->points) return 0;
        }
    }
    for (k = 0; k < l->models; k++) if (!RANGE(l->model[k].polygon, l->model[k].polygons, l->polygons)) return 0;
    for (k = 0; k < l->polygons; k++) if (l->polygon[k].texture >= textures) return 0;
    for (k = 0; k < l->sprites; k++) if (l->sprite[k].texture >= textures) return 0;
    for (k = 0; k < l->parts; k++) if (l->part[k].texture >= textures) return 0;
    for (k = 0; k < l->zones; k++) if (!RANGE(l->zone[k].thing, l->zone[k].things, l->things) || !RANGE(l->zone[k].beside, l->zone[k].besides, l->besides)) return 0;
    for (k = 0; k < l->besides; k++) if (l->beside[k] >= l->zones) return 0;
    for (k = 0; k < l->things; k++) if (!l->thing[k].length || !RANGE(l->thing[k].place, l->thing[k].length, l->places) || l->thing[k].id >= GO_IDS) return 0;
    for (k = 0; k < l->sounds; k++) if (!RANGE(l->sound[k].at, l->sound[k].bytes, l->samples)) return 0;
    return 1;
}
