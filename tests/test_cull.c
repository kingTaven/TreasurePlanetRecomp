/* test_cull.c - widescreen culling at the live screen edges (game.toml, 2026-12-06).
 *
 * game.toml's [[widescreen.cull.margin]] sites (framework: the instruction runs as the game wrote
 * it, then its register gets add * m, or * half_width / (half_width + m) when m > 0), its
 * vxrange_sites (sltiu: ((x + m) & 0xFFFF) < imm + 2m) and its [[recompiler.patch]] words are put
 * on the EXE's own code (disc/SCUS_946.47, skipped without it), and each culling block is run here
 * by a small MIPS interpreter, delay slots included, for every screen x the GTE gives (-1024..1023):
 *   - at margin 0 every block gives exactly what the disc's code gives (4:3 is the game's own);
 *   - at margin 85 (16:9) the left edge has moved out by 85 and the right edge by 85;
 *   - the sector and object cones keep |x| out to 341/256 of their 4:3 reach;
 *   - a vertex x-range test (vxrange) passes -85..596 at 16:9;
 *   - every site is run by some block, and no patch turns a side bit off (the 0.1.0-0.1.2 way). */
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
static uint32_t vx[16];
static int nvx;
static uint8_t *exe;
static size_t exe_len;

static uint32_t disc_word(uint32_t a) {
    const size_t o = (size_t)(a - EXE_BASE) + EXE_OFF;
    if (a < EXE_BASE || o + 4u > exe_len) return 0xFFFFFFFFu;
    return (uint32_t)exe[o] | (uint32_t)exe[o + 1] << 8 | (uint32_t)exe[o + 2] << 16 | (uint32_t)exe[o + 3] << 24;
}

/* ------------------------------------------------------------------ game.toml -- */
static int load_toml(void) {
    char path[1024], line[512];
    snprintf(path, sizeof path, "%s/game.toml", tt_root);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    enum { NONE, MARGIN, PATCH, CULL } in = NONE;
    int in_vx = 0;                          /* inside vxrange_sites = [ ... ], which may span lines */
    nms = nwp = nvx = 0;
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
        } else if (in == CULL && (in_vx || strstr(line, "vxrange_sites"))) {
            char *hash = strchr(line, '#');
            if (hash) *hash = 0;                /* the comment */
            const char *q = in_vx ? line : strchr(line, '[');
            in_vx = q && !strchr(q, ']');
            while (q && (q = strstr(q, "\"0x")) != NULL && nvx < 16) { vx[nvx++] = (uint32_t)strtoul(q + 1, NULL, 16); q += 3; }
        }
    }
    fclose(f);
    return 1;
}

/* ---------------------------------------------------------- a tiny MIPS CPU -- */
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
        case 0x0A: d = rt; dv = (int32_t)R[rs] < (int32_t)simm; break;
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
    CHECK(nms == 25 && bad == 0, "25 margin sites, each word as on the disc (%d sites, %d differ)", nms, bad);
    CHECK(nvx == 7, "7 vxrange sites (%d)", nvx);
    for (int i = 0; i < nwp; ++i) {
        uint32_t reg;
        if (wp[i].replacement == 0 && (is_ori_on(wp[i].expected, 2u, &reg) || is_ori_on(wp[i].expected, 4u, &reg) ||
                                       is_ori_on(wp[i].expected, 8u, &reg) || is_ori_on(wp[i].expected, 0xCu, &reg))) ++nops;
        if (wp[i].addr == 0x8001A584u || wp[i].addr == 0x8001A728u) ++nops;
    }
    CHECK(nops == 0, "no patch turns side culling off (%d do)", nops);

    for (int i = 0; i < nms; ++i) if (ms[i].add == 65536) outcode_block(&ms[i]);
    for (int i = 0; i < nms; ++i) if (ms[i].half) cone_block(&ms[i]);
    for (int i = 0; i < nvx; ++i) far_block(vx[i]);
    int unrun = 0;
    for (int i = 0; i < nms; ++i) if (!ms[i].ran) { ++unrun; fprintf(stderr, "    %08X: no block ran it\n", ms[i].addr); }
    CHECK(unrun == 0, "every margin site is in a block that was run (%d not)", unrun);
    free(exe); exe = NULL;
}
