/* test_cull.c - widescreen culling at the live screen edges. game.toml's margin sites, vxrange
 * sites and patches go on the EXE's own code (disc/SCUS_946.47, skipped without it), and each
 * culling block runs in a small MIPS interpreter for every screen x (-1024..1023):
 *   - at margin 0 every block gives what the disc's code gives; at 85 (16:9) both edges move out 85;
 *   - the view cones reach 341/256 as far as at 4:3, and a vxrange test passes -85..596 at 16:9;
 *   - every site is run by some block, and no patch turns a side bit off. */
#include "tp_test.h"
#include <stdlib.h>
#include <string.h>

#define EXE_BASE  0x80010000u
#define EXE_OFF   0x800u
#define WIDE      85            /* psx_ws_x_margin at 16:9 on the game's 512-wide display */
/* CHECK, and leave the function when it fails */
#define REQUIRE(cond, ...) do { const int ok_ = (cond); CHECK(ok_, __VA_ARGS__); if (!ok_) return; } while (0)

typedef struct { uint32_t addr, expected; int32_t add, half; int ran; } margin_site;
typedef struct { uint32_t addr, expected, replacement; char id[64]; } word_patch;

static margin_site ms[64];
static int nms;
static word_patch wp[160];
static int nwp;
static uint32_t vx[32];
static int nvx;
static uint8_t *exe;
static size_t exe_len;

static uint8_t *bin;              /* a level's own code, 0x800D8DA4 on, while its routines are run */
static size_t bin_len;
#define BIN_BASE 0x800D8DA4u

static uint32_t disc_word(uint32_t a) {
    if (bin && a >= BIN_BASE && a - BIN_BASE + 4u <= bin_len) { uint32_t w; memcpy(&w, bin + (a - BIN_BASE), 4); return w; }
    const size_t o = (size_t)(a - EXE_BASE) + EXE_OFF;
    if (a < EXE_BASE || o + 4u > exe_len) return 0xFFFFFFFFu;
    return (uint32_t)exe[o] | (uint32_t)exe[o + 1] << 8 | (uint32_t)exe[o + 2] << 16 | (uint32_t)exe[o + 3] << 24;
}

/* ------------------------------------------------------------------ game.toml -- */
/* the drawing routines written in C: slti (right edge), bgez and bltz (left edge) sites */
static uint32_t sl[48], bg[32], bl[32];
static int nsl, nbg, nbl;
static int in_list(const uint32_t *v, int n, uint32_t a) { for (int i = 0; i < n; ++i) if (v[i] == a) return 1; return 0; }

static int load_toml(void) {
    char path[1024], line[512];
    snprintf(path, sizeof path, "%s/game.toml", tt_root);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    enum { NONE, MARGIN, PATCH, CULL } in = NONE;
    struct { const char *key; uint32_t *to; int *n, cap; } lists[4] = {
        { "vxrange_sites", vx, &nvx, 32 }, { "slti_sites", sl, &nsl, 48 }, { "bgez_sites", bg, &nbg, 32 }, { "bltz_sites", bl, &nbl, 32 } };
    int in_ls = 0;                          /* inside one of those lists (its number + 1), which may span lines */
    nms = nwp = nvx = nsl = nbg = nbl = 0;
    while (fgets(line, sizeof line, f)) {
        char v[256];
        long long n;
        if (line[0] == '[') {
            in = NONE;
            if (!strncmp(line, "[[widescreen.cull.margin]]", 26) && nms < 64) { in = MARGIN; memset(&ms[nms++], 0, sizeof ms[0]); }
            else if (!strncmp(line, "[[recompiler.patch]]", 20) && nwp < 160) { in = PATCH; memset(&wp[nwp++], 0, sizeof wp[0]); }
            else if (!strncmp(line, "[widescreen.cull]", 17)) in = CULL;
            continue;
        }
        if (in == MARGIN) {
            margin_site *s = &ms[nms - 1];
            if (sscanf(line, " address = \"%255[^\"]\"", v) == 1) s->addr = (uint32_t)strtoul(v, NULL, 16);
            else if (sscanf(line, " expected = \"%255[^\"]\"", v) == 1) s->expected = (uint32_t)strtoul(v, NULL, 16);
            else if (sscanf(line, " add = %lld", &n) == 1) s->add = (int32_t)n;
            else if (sscanf(line, " half_width = %lld", &n) == 1) s->half = (int32_t)n;
        } else if (in == PATCH) {
            word_patch *p = &wp[nwp - 1];
            if (sscanf(line, " id = \"%63[^\"]\"", p->id) == 1) continue;
            if (sscanf(line, " address = \"%255[^\"]\"", v) == 1) p->addr = (uint32_t)strtoul(v, NULL, 16);
            else if (sscanf(line, " expected = \"%255[^\"]\"", v) == 1) p->expected = (uint32_t)strtoul(v, NULL, 16);
            else if (sscanf(line, " replacement = \"%255[^\"]\"", v) == 1) p->replacement = (uint32_t)strtoul(v, NULL, 16);
        } else if (in == CULL) {
            char *hash = strchr(line, '#');
            if (hash) *hash = 0;                /* the comment */
            const char *q = in_ls ? line : NULL;
            for (int k = 0; !in_ls && k < 4; ++k) if (!strncmp(line, lists[k].key, strlen(lists[k].key))) { in_ls = k + 1; q = strchr(line, '['); }
            if (!in_ls) continue;
            const int k = in_ls - 1;
            if (!q || strchr(q, ']')) in_ls = 0;
            while (q && (q = strstr(q, "\"0x")) != NULL && *lists[k].n < lists[k].cap) { lists[k].to[(*lists[k].n)++] = (uint32_t)strtoul(q + 1, NULL, 16); q += 3; }
        }
    }
    fclose(f);
    return 1;
}

/* ---------------------------------------------------------- a tiny MIPS CPU -- */
static int16_t stack[64];         /* the halfwords from sp on */
typedef struct { uint32_t r[32]; } cpu_t;
enum { STOCK = 0, SITES = 1 };    /* the disc's code, or with game.toml's patches and sites */

static uint32_t code_word(uint32_t a, int mode) {
    if (mode == SITES)
        for (int i = 0; i < nwp; ++i) if (wp[i].addr == a) return wp[i].replacement;
    return disc_word(a);
}
static const margin_site *site_at(uint32_t a) {
    for (int i = 0; i < nms; ++i) if (ms[i].addr == a) return &ms[i];
    return NULL;
}
static int is_vx(uint32_t a) { for (int i = 0; i < nvx; ++i) if (vx[i] == a) return 1; return 0; }

/* Executes one non-branch word; 0 if it is not one this CPU knows. */
static int alu(cpu_t *c, uint32_t a, uint32_t w, int mode, int32_t m) {
    const uint32_t op = w >> 26, rs = (w >> 21) & 31u, rt = (w >> 16) & 31u, rd = (w >> 11) & 31u, sa = (w >> 6) & 31u;
    const uint32_t imm = w & 0xFFFFu, simm = (uint32_t)(int32_t)(int16_t)imm;
    uint32_t *R = c->r, d = 0, dv = 0;
    int writes = 1;
    if (op == 0) {
        switch (w & 0x3Fu) {
            case 0x00: d = rd; dv = R[rt] << sa; break;
            case 0x02: d = rd; dv = R[rt] >> sa; break;
            case 0x03: d = rd; dv = (uint32_t)((int32_t)R[rt] >> sa); break;
            case 0x20: case 0x21: d = rd; dv = R[rs] + R[rt]; break;
            case 0x22: case 0x23: d = rd; dv = R[rs] - R[rt]; break;
            case 0x24: d = rd; dv = R[rs] & R[rt]; break;
            case 0x25: d = rd; dv = R[rs] | R[rt]; break;
            case 0x2A: d = rd; dv = (int32_t)R[rs] < (int32_t)R[rt]; break;
            case 0x2B: d = rd; dv = R[rs] < R[rt]; break;
            default: return 0;
        }
    } else switch (op) {
        case 0x08: case 0x09: d = rt; dv = R[rs] + simm; break;
        case 0x0A: d = rt; dv = (int32_t)R[rs] < (int32_t)simm + (mode == SITES && in_list(sl, nsl, a) ? m : 0); break;   /* slti_sites */
        case 0x21: case 0x25:                                   /* a corner on the stack */
            if (rs != 29u || (imm >> 1) >= 64u) return 0;
            d = rt; dv = op == 0x21 ? (uint32_t)(int32_t)stack[imm >> 1] : (uint32_t)(uint16_t)stack[imm >> 1]; break;
        case 0x0B:
            d = rt;
            if (mode == SITES && is_vx(a))      /* framework psx_ws_cull_vxrange */
                dv = (((R[rs] + (uint32_t)m) & 0xFFFFu) < simm + 2u * (uint32_t)m);
            else dv = R[rs] < simm;
            break;
        case 0x0C: d = rt; dv = R[rs] & imm; break;
        case 0x0D: d = rt; dv = R[rs] | imm; break;
        case 0x0F: d = rt; dv = imm << 16; break;
        case 0x28: case 0x29: case 0x2B: writes = 0; break;     /* stores: not followed */
        default: return 0;
    }
    if (writes && d) R[d] = dv;
    const margin_site *s = mode == SITES ? site_at(a) : NULL;
    if (s && d) {                                               /* framework [[widescreen.cull.margin]] */
        if (s->add) R[d] += (uint32_t)((int64_t)s->add * m);
        else if (m > 0) R[d] = (uint32_t)(int32_t)(((int64_t)(int32_t)R[d] * s->half) / (s->half + m));
    }
    return 1;
}
/* Branch: 1 and *taken, or 0 if not a branch. */
static int branch(const cpu_t *c, uint32_t w, int *taken) {
    const uint32_t op = w >> 26, rs = (w >> 21) & 31u, rt = (w >> 16) & 31u;
    const int32_t v = (int32_t)c->r[rs];
    switch (op) {
        case 0x01: *taken = (rt & 1u) ? v >= 0 : v < 0; return 1;
        case 0x04: *taken = c->r[rs] == c->r[rt]; return 1;
        case 0x05: *taken = c->r[rs] != c->r[rt]; return 1;
        case 0x06: *taken = v <= 0; return 1;
        case 0x07: *taken = v > 0; return 1;
    }
    return 0;
}
/* Runs from pc until it reaches end; 0 if it met a word it does not know or ran away. */
static int run(cpu_t *c, uint32_t pc, uint32_t end, int mode, int32_t m) {
    for (int steps = 0; pc != end; ++steps) {
        if (steps > 64) return 0;
        const uint32_t w = code_word(pc, mode);
        int taken = 0;
        if (branch(c, w, &taken)) {
            const uint32_t target = pc + 4u + ((uint32_t)(int32_t)(int16_t)(w & 0xFFFFu) << 2);
            if (!alu(c, pc + 4u, code_word(pc + 4u, mode), mode, m)) return 0;   /* the delay slot */
            pc = taken ? target : pc + 8u;
        } else {
            if (!alu(c, pc, w, mode, m)) return 0;
            pc += 4u;
        }
    }
    return 1;
}

/* ------------------------------------------------------- the outcode blocks -- */
static int is_ori_on(uint32_t w, uint32_t bits, uint32_t *reg) {
    if ((w >> 26) != 0x0Du || (w & 0xFFFFu) != bits || ((w >> 21) & 31u) != ((w >> 16) & 31u)) return 0;
    if (reg) *reg = (w >> 16) & 31u;
    return 1;
}
/* The block from a left site (sll src,16) through the right edge's `ori out,8`. */
static void outcode_block(margin_site *left) {
    const uint32_t a = left->addr, w = disc_word(a);
    REQUIRE((w & 0xFFE007FFu) == 0x00000400u, "%08X: a left site is `sll rd,rt,16` (found %08X)", a, w);
    const uint32_t src = (w >> 16) & 31u;
    margin_site *right = NULL;
    for (int i = 0; i < nms; ++i) if (ms[i].add == -131072 && ms[i].addr > a && ms[i].addr <= a + 16u) right = &ms[i];
    REQUIRE(right != NULL, "%08X: a right site (add -131072) follows within 4 words", a);
    const uint32_t rw = disc_word(right->addr), edge_reg = (rw >> 16) & 31u;
    CHECK((rw >> 26) == 0 && ((rw & 0x3Fu) == 0x22u || (rw & 0x3Fu) == 0x23u), "%08X: the right site is a sub (found %08X)", right->addr, rw);
    uint32_t out = 0, end = 0;
    for (uint32_t p = a; p < a + 40u && !end; p += 4u) {
        const uint32_t pw = disc_word(p);
        if (!out) is_ori_on(pw, 4u, &out);
        else if (is_ori_on(pw, 8u, NULL) && ((pw >> 16) & 31u) == out) end = p + 4u;
    }
    REQUIRE(out && end, "%08X: an `ori r,r,4` and `ori r,r,8` close the block", a);
    int32_t edge = 0;                       /* the right edge register's lui before the block */
    for (uint32_t p = a; p > a - 0x400u && !edge; p -= 4u) {
        const uint32_t pw = disc_word(p);
        if ((pw >> 26) == 0x0Fu && ((pw >> 16) & 31u) == edge_reg) edge = (int32_t)(pw & 0xFFFFu);
    }
    CHECK(edge == 512, "%08X: the right edge register is loaded with 512 << 16 (found %d)", a, (int)edge);
    unsigned same0 = 0, moved = 0, total = 0, fail = 0;
    for (int32_t x = -1024; x <= 1023; ++x) {
        unsigned bits[3];
        const int mode[3] = { STOCK, SITES, SITES }, m[3] = { 0, 0, WIDE };
        for (int k = 0; k < 3; ++k) {
            cpu_t c; memset(&c, 0, sizeof c);
            c.r[src] = (100u << 16) | ((uint32_t)x & 0xFFFFu);
            c.r[edge_reg] = 512u << 16;
            if (!run(&c, a, end, mode[k], m[k])) { ++fail; bits[k] = 0; continue; }
            bits[k] = c.r[out] & 0xCu;
        }
        ++total;
        if (bits[1] == bits[0]) ++same0;
        /* at 16:9: left as the disc's code at x + 85, right as at x - 85 */
        cpu_t l, r; memset(&l, 0, sizeof l); memset(&r, 0, sizeof r);
        l.r[src] = (100u << 16) | ((uint32_t)(x + WIDE) & 0xFFFFu); l.r[edge_reg] = 512u << 16;
        r.r[src] = (100u << 16) | ((uint32_t)(x - WIDE) & 0xFFFFu); r.r[edge_reg] = 512u << 16;
        run(&l, a, end, STOCK, 0); run(&r, a, end, STOCK, 0);
        if (bits[2] == ((l.r[out] & 4u) | (r.r[out] & 8u))) ++moved;
    }
    left->ran = right->ran = 1;
    CHECK(fail == 0, "%08X: the block runs (%u runs met an unknown word)", a, fail);
    CHECK(same0 == total, "%08X: at 4:3 the side bits are the disc's for every x (%u of %u)", a, same0, total);
    CHECK(moved == total, "%08X: at 16:9 both edges are 85 further out for every x (%u of %u)", a, moved, total);
}

/* A vertex x-range test (vxrange site, sltiu): x in -m..511+m sets no x bit, outside sets it.
 * world_polys_draw's far vertex: sltiu; bnez; ori r,r,0xC (both side bits).
 * FUN_80066844 / FUN_80066CA4: the sltiu is the delay slot of the y test's `beqz at` (run from
 * there with y on screen); then bnez; ori r,r,2 (one x bit). */
static void far_block(uint32_t a) {
    const uint32_t sw = code_word(a, SITES), before = disc_word(a - 4u);
    REQUIRE((sw >> 26) == 0x0Bu, "%08X: a vxrange site is sltiu after the patches (found %08X)", a, sw);
    const uint32_t src = (sw >> 21) & 31u;
    const int in_slot = (before >> 26) == 0x04u && ((before >> 21) & 31u) == 1u && ((before >> 16) & 31u) == 0u;
    const uint32_t bit = in_slot ? 2u : 0xCu, start = in_slot ? a - 4u : a;
    uint32_t out = 0, end = 0;
    for (uint32_t p = a; p < a + 24u && !end; p += 4u) if (is_ori_on(code_word(p, SITES), bit, &out)) end = p + 4u;
    REQUIRE(end != 0, "%08X: an `ori r,r,0x%X` closes the x test", a, bit);
    unsigned same0 = 0, wide = 0, total = 0;
    for (int32_t x = -1024; x <= 1023; ++x) {
        unsigned bits[3];
        const int mode[3] = { STOCK, SITES, SITES }, m[3] = { 0, 0, WIDE };
        for (int k = 0; k < 3; ++k) {
            cpu_t c; memset(&c, 0, sizeof c);
            c.r[src] = (100u << 16) | ((uint32_t)x & 0xFFFFu);      /* the vertex's SXY */
            c.r[13] = 256u << 16;                                    /* t5 = world_polys_draw's bottom edge */
            bits[k] = run(&c, start, end, mode[k], m[k]) ? (c.r[out] & bit) : 0xFFu;
        }
        ++total;
        if (bits[1] == bits[0]) ++same0;
        if (bits[2] == ((x < -WIDE || x > 511 + WIDE) ? bit : 0u)) ++wide;
    }
    CHECK(same0 == total, "%08X: at 4:3 the x test is the disc's for every x (%u of %u)", a, same0, total);
    CHECK(wide == total, "%08X: at 16:9 the x test passes -85..596 and nothing else (%u of %u)", a, wide, total);
}

/* A drawing routine written in C: from its first x test to where it draws (keep) or leaves the picture out (gone).
 * The corners' x lie on the stack (y two bytes on), or one x and a half width in a register, or one x alone (vxrange); n = 0:
 * x is in that register. last: the last corner's right edge stays where it was (LEVEL13). file: a level's own code. */
typedef struct { const char *name; uint32_t start, keep, gone; int n; uint8_t at[4]; int half; int32_t w; const char *file; int last; } chain;
static int chain_run(const chain *c, const int32_t *x, int mode, int32_t m) {       /* 1 drawn, 0 left out, -1 lost */
    cpu_t r; memset(&r, 0, sizeof r);
    for (int i = 0; i < 64; ++i) stack[i] = 100;
    for (int i = 0; i < c->n; ++i) stack[c->at[i] / 2] = (int16_t)x[i];
    if (c->half) r.r[c->half] = c->n ? 20u : (uint32_t)x[0] & 0xFFFFu;
    uint32_t pc = c->start;
    for (int steps = 0; steps < 96; ++steps) {
        if (pc == c->keep) return 1;
        if (pc == c->gone) return 0;
        const uint32_t w = code_word(pc, mode), op = w >> 26, rs = (w >> 21) & 31u;
        int taken = 0;
        if (!branch(&r, w, &taken)) { if (!alu(&r, pc, w, mode, m)) return -1; pc += 4u; continue; }
        if (mode == SITES && op == 1u && in_list(bg, nbg, pc)) taken = (int32_t)r.r[rs] >= -m;      /* bgez_sites */
        if (mode == SITES && op == 1u && in_list(bl, nbl, pc)) taken = (int32_t)r.r[rs] < -m;       /* bltz_sites */
        if (!alu(&r, pc + 4u, code_word(pc + 4u, mode), mode, m)) return -1;
        pc = taken ? pc + 4u + ((uint32_t)(int32_t)(int16_t)(w & 0xFFFFu) << 2) : pc + 8u;
    }
    return -1;
}
static void chain_block(const chain *c) {
    unsigned same = 0, wide = 0, total = 0;
    const int32_t h = c->half && c->n ? 20 : 0, others[3] = { 0, -900, 900 };
    for (int32_t X = -1000; X <= 1000; ++X) for (int o = 0; o < (c->n > 1 ? 3 : 1); ++o) for (int i = 0; i < (o ? c->n : 1); ++i) {
        int32_t x[4], lo = X, hi = X;                        /* all corners at X; or corner i there and the others far off to one side */
        for (int k = 0; k < 4; ++k) x[k] = o && k != i ? others[o] : X;
        if (o == 1) lo = -900 < X ? -900 : X, hi = X > -900 ? X : -900;
        if (o == 2) hi = 900 > X ? 900 : X, lo = X < 900 ? X : 900;
        const int stock = chain_run(c, x, STOCK, 0), at0 = chain_run(c, x, SITES, 0), at85 = chain_run(c, x, SITES, WIDE);
        ++total;
        same += stock >= 0 && at0 == stock && stock == (hi + h >= 0 && lo - h <= c->w);
        int right = lo - h <= c->w + WIDE;
        if (c->last) { right = x[c->n - 1] <= c->w; for (int k = 0; k < c->n - 1; ++k) right = right || x[k] <= c->w + WIDE; }
        wide += at85 == (hi + h >= -WIDE && right);
    }
    CHECK(same == total, "%s at %08X: at 4:3 what the disc's code does (%u of %u)", c->name, c->start, same, total);
    CHECK(wide == total, "%s at %08X: at 16:9 left out only with all of it beyond -85 or %d (%u of %u)", c->name, c->start, c->w + WIDE, wide, total);
}
static const chain chains[] = {
    { "shadow_quad_draw", 0x80021644u, 0x8002175Cu, 0x80021828u, 4, { 0x08, 0x10, 0x20, 0x18 }, 0, 512 },
    { "ground_sprite_draw, 1st piece", 0x800219B0u, 0x80021A88u, 0x80021A84u, 3, { 0x08, 0x10, 0x28 }, 0, 512 },
    { "ground_sprite_draw, 2nd piece", 0x80021C10u, 0x80021CE8u, 0x80021CE0u, 3, { 0x10, 0x20, 0x28 }, 0, 512 },
    { "ground_sprite_draw, 3rd piece", 0x80021E38u, 0x80021F10u, 0x80021F08u, 3, { 0x20, 0x18, 0x28 }, 0, 512 },
    { "ground_sprite_draw, 4th piece", 0x80022024u, 0x800220FCu, 0x800220F4u, 3, { 0x18, 0x08, 0x28 }, 0, 512 },
    { "pickup_glow_draw", 0x800781C4u, 0x800781E4u, 0x800783C0u, 1, { 0 }, 9, 512 },
    { "pickup_dot_draw", 0x80078DC4u, 0x80078DD8u, 0x80078E9Cu, 1, { 0 }, 0, 512 },
    { "particle_prim_tile_fogged", 0x80085868u, 0x8008587Cu, 0x800859E4u, 1, { 0 }, 0, 511 },
    { "particle_prim_dot_fogged", 0x80085A6Cu, 0x80085A80u, 0x80085BE8u, 1, { 0 }, 0, 511 },
    { "particle_prim_tile", 0x80087C0Cu, 0x80087C20u, 0x80087D2Cu, 1, { 0 }, 0, 511 },
    { "particle_prim_dot", 0x80087D8Cu, 0x80087DA0u, 0x80087EACu, 1, { 0 }, 0, 511 },
    { "particle_draw_ray", 0x80085CE4u, 0x80085D20u, 0x80085E90u, 2, { 0, 8 }, 0, 512 },
    { "particle_draw_water_ring", 0x80085FB4u, 0x800860ECu, 0x800861E8u, 4, { 0, 4, 8, 12 }, 0, 512 },
    { "particle_draw_water_wake", 0x80086428u, 0x80086560u, 0x800866ACu, 4, { 0, 4, 8, 12 }, 0, 512 },
    { "particle_draw_ring_growing", 0x800867CCu, 0x80086908u, 0x80086A10u, 4, { 0, 4, 8, 12 }, 0, 512 },
    { "particle_draw_ray_ring", 0x80086D64u, 0x80086DA4u, 0x80086E68u, 2, { 0x28, 0x30 }, 0, 512 },
    { "sprite_draw", 0x80093ED8u, 0x80093EF8u, 0x80094034u, 1, { 0x20 }, 7, 512 },
    { "sprite_draw_fogged", 0x80094238u, 0x80094258u, 0x80094394u, 1, { 0x20 }, 7, 512 },
    { "sprite_draw_mirrored", 0x800E6994u, 0x800E69B4u, 0x800E6BB4u, 1, { 0x10 }, 10, 512, "D2/LEVEL1" },
    { "sprite_draw_mirrored", 0x800E69FCu, 0x800E6A1Cu, 0x800E6C1Cu, 1, { 0x10 }, 10, 512, "D1/DEMO1" },
    { "specks_draw", 0x800ED1D0u, 0x800ED1E4u, 0x800ED3ACu, 1, { 0x10 }, 0, 512, "D2/LEVEL5" },
    { "sneak_light_draw_triangle, 1st corner", 0x800EB260u, 0x800EB274u, 0x800EB288u, 1, { 0x50 }, 0, 512, "D3/LEVEL7" },
    { "sneak_light_draw_triangle, 2nd corner", 0x800EB29Cu, 0x800EB2B0u, 0x800EB2C4u, 1, { 0x58 }, 0, 512, "D3/LEVEL7" },
    { "sneak_light_draw_triangle, 3rd corner", 0x800EB2D8u, 0x800EB2ECu, 0x800EB300u, 1, { 0x60 }, 0, 512, "D3/LEVEL7" },
    { "flint_spark_path_draw, one end", 0x800E8204u, 0x800E8218u, 0x800E822Cu, 1, { 0x30 }, 0, 512, "D3/LEVEL8" },
    { "flint_spark_path_draw, the other", 0x800E8240u, 0x800E8254u, 0x800E8268u, 1, { 0x38 }, 0, 512, "D3/LEVEL8" },
    { "flint_spark_path_draw_piece, one end", 0x800E86ACu, 0x800E86B8u, 0x800E86CCu, 0, { 0 }, 2, 512, "D3/LEVEL8" },
    { "flint_spark_path_draw_piece, the other", 0x800E86F0u, 0x800E86FCu, 0x800E8710u, 0, { 0 }, 2, 512, "D3/LEVEL8" },
    { "glow_quad_draw", 0x800E63E0u, 0x800E64F8u, 0x800E65BCu, 4, { 0x08, 0x10, 0x20, 0x18 }, 0, 512, "D3/LEVEL13", 1 },
};

/* A view cone (the site: sra d,v,16 of |x| << 16; subu t,d,r; then addu z2,z,r or z2 made
 * earlier; slt cull,z2,t): the widest |x| it keeps at 16:9 is 341/256 of the widest at 4:3. */
static void cone_block(margin_site *s) {
    const uint32_t w1 = disc_word(s->addr), w2 = disc_word(s->addr + 4u), w3 = disc_word(s->addr + 8u),
                   w4 = disc_word(s->addr + 12u);
    const int has_add = (w3 >> 26) == 0 && (w3 & 0x3Fu) == 0x21u;
    const uint32_t ws = has_add ? w4 : w3;
    const int shape = (w1 & 0xFFE007FFu) == 0x00000403u &&
                      (w2 >> 26) == 0 && (w2 & 0x3Fu) == 0x23u && ((w2 >> 21) & 31u) == ((w1 >> 11) & 31u) &&
                      (ws >> 26) == 0 && (ws & 0x3Fu) == 0x2Au && ((ws >> 16) & 31u) == ((w2 >> 11) & 31u);
    REQUIRE(shape, "%08X: sra (the site); subu; [addu;] slt", s->addr);
    const uint32_t v = (w1 >> 16) & 31u, r = (w2 >> 16) & 31u, cull = (ws >> 11) & 31u, z2 = (ws >> 21) & 31u;
    const uint32_t end = s->addr + (has_add ? 16u : 12u);
    uint32_t z = z2;
    if (has_add) { z = (w3 >> 21) & 31u; if (z == r) z = (w3 >> 16) & 31u; }
    int ok = 1;
    for (int32_t depth = 200; depth <= 6000 && ok; depth += 900) {
        int32_t reach[3] = { -1, -1, -1 };
        const int mode[3] = { STOCK, SITES, SITES }, m[3] = { 0, 0, WIDE };
        for (int k = 0; k < 3; ++k)
            for (int32_t x = 0; x < 32000; ++x) {
                cpu_t c; memset(&c, 0, sizeof c);
                c.r[v] = (uint32_t)x << 16; c.r[r] = 100u;
                c.r[z] = (uint32_t)depth + (has_add ? 0u : 100u);    /* z, or z + r made earlier */
                if (!run(&c, s->addr, end, mode[k], m[k])) { ok = 0; break; }
                if (c.r[cull]) break;
                reach[k] = x;
            }
        const int32_t want = (int32_t)(((int64_t)(reach[0] + 1) * (256 + WIDE)) / 256) - 1;
        ok = ok && reach[1] == reach[0] && reach[2] >= want - 2 && reach[2] <= want + 2;
        if (!ok) fprintf(stderr, "    depth %d: reach %d (disc), %d (4:3), %d (16:9, want about %d)\n",
                         (int)depth, (int)reach[0], (int)reach[1], (int)reach[2], (int)want);
    }
    s->ran = 1;
    CHECK(ok, "%08X: the cone is the disc's at 4:3 and 341/256 as wide at 16:9", s->addr);
}

void test_cull(void) {
    tt_section("widescreen culling: game.toml's sites on the EXE's own code");
    if (!load_toml()) { tt_skip("game.toml"); return; }
    char path[1100];
    FILE *f = NULL;
    const char *where[] = { "disc/SCUS_946.47", "../../TPData/disc/SCUS_946.47" };
    for (int i = 0; i < 2 && !f; ++i) { snprintf(path, sizeof path, "%s/%s", tt_root, where[i]); f = fopen(path, "rb"); }
    if (!f) { tt_skip("SCUS_946.47 (disc/ or ../../TPData/disc/)"); return; }
    fseek(f, 0, SEEK_END); exe_len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    exe = malloc(exe_len);
    if (!exe || fread(exe, 1, exe_len, f) != exe_len) { fclose(f); free(exe); exe = NULL; tt_skip("SCUS_946.47 (read)"); return; }
    fclose(f);

    int bad = 0, nops = 0;
    for (int i = 0; i < nms; ++i)
        if (disc_word(ms[i].addr) != ms[i].expected) { ++bad; fprintf(stderr, "    %08X: expected %08X, the EXE has %08X\n", ms[i].addr, ms[i].expected, disc_word(ms[i].addr)); }
    CHECK(nms == 28 && bad == 0, "28 margin sites, each word as on the disc (%d sites, %d differ)", nms, bad);
    CHECK(nvx == 20 && nsl == 41 && nbg == 22 && nbl == 16, "20 vxrange sites, 41 slti, 22 bgez, 16 bltz (%d, %d, %d, %d)", nvx, nsl, nbg, nbl);
    for (int i = 0; i < nwp; ++i) {
        uint32_t reg;
        if (wp[i].replacement == 0 && (is_ori_on(wp[i].expected, 2u, &reg) || is_ori_on(wp[i].expected, 4u, &reg) ||
                                       is_ori_on(wp[i].expected, 8u, &reg) || is_ori_on(wp[i].expected, 0xCu, &reg))) ++nops;
        if (wp[i].addr == 0x8001A584u || wp[i].addr == 0x8001A728u) ++nops;
    }
    CHECK(nops == 0, "no patch turns side culling off (%d do)", nops);

    int no_level = 0;
    for (unsigned i = 0; i < sizeof chains / sizeof chains[0]; ++i) {
        if (chains[i].file) {                                /* a level's code: disc/, the folder beside the project, or TP_DISC_FILES (the disc's files unpacked) */
            const char *at[] = { "disc", "../../TPData/disc" }, *given = getenv("TP_DISC_FILES");
            f = NULL;
            if (given) { snprintf(path, sizeof path, "%s/%s.BIN", given, chains[i].file); f = fopen(path, "rb"); }
            for (int k = 0; k < 2 && !f; ++k) { snprintf(path, sizeof path, "%s/%s/%s.BIN", tt_root, at[k], chains[i].file); f = fopen(path, "rb"); }
            if (!f) { ++no_level; continue; }
            fseek(f, 0, SEEK_END); bin_len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
            bin = malloc(bin_len);
            const size_t got = bin ? fread(bin, 1, bin_len, f) : 0u;
            fclose(f);
            REQUIRE(got == bin_len, "%s read", path);
        }
        chain_block(&chains[i]);
        free(bin); bin = NULL;
        for (int k = 0; k < nms; ++k) if (ms[k].expected == 0x00021400u && ms[k].addr >= chains[i].start && ms[k].addr < chains[i].gone) ms[k].ran = 1;
    }
    if (no_level) fprintf(stderr, "    %d routines of the levels' own code not run: no level files here (TP_DISC_FILES)\n", no_level);
    for (int i = 0; i < nms; ++i) if (ms[i].add == 65536 && ms[i].expected != 0x00021400u) outcode_block(&ms[i]);
    for (int i = 0; i < nms; ++i) if (ms[i].half) cone_block(&ms[i]);
    for (int i = 0; i < nvx; ++i) if (vx[i] < 0x80067000u) far_block(vx[i]);        /* the others are in chains[] */
    int unrun = 0;
    for (int i = 0; i < nms; ++i) if (!ms[i].ran) { ++unrun; fprintf(stderr, "    %08X: no block ran it\n", ms[i].addr); }
    CHECK(unrun == 0, "every margin site is in a block that was run (%d not)", unrun);
    free(exe); exe = NULL;
}
