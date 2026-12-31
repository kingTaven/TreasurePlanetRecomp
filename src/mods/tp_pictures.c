/* tp_pictures.c - more pictures than video memory has room for.
 *
 * A scenery file of version 2 keeps its pictures (tools/levels/tp_crashscene.py, class Pictures), cut to sheets of 1 or 2
 * by 1 or 2 cells; a cell is 16 x 32 halfwords of video memory. The file names the cells that are free in the level. A
 * sheet is loaded into free ones when a polygon needs it, by packets that go ahead of the picture's own; the one that was
 * needed longest ago makes room. Only the palettes keep a place. */
#include "tp_pictures.h"
#include <stdlib.h>
#include <string.h>

#define WIDE 16u                             /* a cell, in halfwords */
#define HIGH 32u
#define COLUMNS (1024u / WIDE)
#define ROWS (512u / HIGH)
#define HALF (3u + WIDE * HIGH / 4u)         /* words that load half a cell: a packet holds at most 255 */
#define NONE 0xFFFFu

typedef struct { uint16_t x, y; } pc_cell;
typedef struct { uint16_t wide, high; uint32_t at; } pc_sheet;
typedef struct { uint16_t x, y, colors, zero; } pc_palette;

static struct {
    const pc_cell *cell; const pc_sheet *sheet; const pc_palette *palette; const uint16_t *color, *half;
    uint32_t cells, sheets, palettes;
    uint16_t at[ROWS][COLUMNS];              /* a cell's number, NONE: not free */
    uint16_t *holds;                         /* by cell: 1 + its sheet */
    uint32_t *used;                          /* by cell: the last picture that needed it */
    uint16_t *where;                         /* by sheet: 1 + its first cell */
    uint32_t *fresh, n_fresh;                /* sheets to load for this picture */
    uint32_t now, room, words, all, in_use, most, missing;
} P;

void tp_pictures_close(void)
{
    free(P.holds); free(P.used); free(P.where); free(P.fresh);
    memset(&P, 0, sizeof P);
}

int tp_pictures_open(const void *block, uint32_t bytes)
{
    const uint32_t *h = block;
    uint32_t k, colors = 0;
    uint64_t size;
    tp_pictures_close();
    if (bytes < 28u || memcmp(block, "TPPC", 4) || h[1] != bytes || !h[2] || h[2] > ROWS * COLUMNS || !h[3] || h[3] >= NONE || h[4] > 1024u) return 0;
    size = 28u + (uint64_t)h[2] * 4u + (uint64_t)h[3] * 8u + (uint64_t)h[4] * 8u + ((uint64_t)h[5] + h[6]) * 2u;
    if (size > bytes) return 0;
    P.cells = h[2]; P.sheets = h[3]; P.palettes = h[4];
    P.cell = (const void *)(h + 7); P.sheet = (const void *)(P.cell + P.cells); P.palette = (const void *)(P.sheet + P.sheets);
    P.color = (const void *)(P.palette + P.palettes); P.half = P.color + h[5];
    memset(P.at, 0xFF, sizeof P.at);
    for (k = 0; k < P.cells; k++) {
        if (P.cell[k].x % WIDE || P.cell[k].y % HIGH || P.cell[k].x >= 1024u || P.cell[k].y >= 512u) goto bad;
        P.at[P.cell[k].y / HIGH][P.cell[k].x / WIDE] = (uint16_t)k;
    }
    for (k = 0; k < P.sheets; k++) {
        const pc_sheet *s = &P.sheet[k];
        if (!s->wide || s->wide > 2u || !s->high || s->high > 2u || (uint64_t)s->at + s->wide * s->high * WIDE * HIGH > h[6]) goto bad;
    }
    for (k = 0; k < P.palettes; colors += P.palette[k++].colors)
        if ((P.palette[k].colors != 16u && P.palette[k].colors != 256u) || P.palette[k].x + P.palette[k].colors > 1024u || P.palette[k].y >= 512u) goto bad;
    if (colors > h[5]) goto bad;
    P.holds = calloc(P.cells, sizeof *P.holds); P.used = calloc(P.cells, sizeof *P.used);
    P.where = calloc(P.sheets, sizeof *P.where); P.fresh = calloc(P.cells, sizeof *P.fresh);
    if (!P.holds || !P.used || !P.where || !P.fresh) goto bad;
    P.now = 1u; P.all = 1u;
    return (int)P.sheets;
bad:
    tp_pictures_close();
    return 0;
}

void tp_pictures_again(void)
{
    if (!P.sheets) return;
    memset(P.holds, 0, P.cells * sizeof *P.holds); memset(P.used, 0, P.cells * sizeof *P.used); memset(P.where, 0, P.sheets * sizeof *P.where);
    P.all = 1u; P.n_fresh = 0u;
}

void tp_pictures_begin(uint32_t words)
{
    uint32_t k;
    if (!++P.now) { P.now = 1u; if (P.used) memset(P.used, 0, P.cells * sizeof *P.used); }
    P.n_fresh = P.in_use = P.words = 0u; P.room = words;
    if (P.all) for (k = 0; k < P.palettes; k++) P.words += 4u + P.palette[k].colors / 2u;
}

static uint32_t cell_beside(uint32_t c, uint32_t x, uint32_t y) { return P.at[P.cell[c].y / HIGH + y][P.cell[c].x / WIDE + x]; }

/* The cells for a sheet: free ones, or those needed longest ago, never one this picture needs. A corner of a picture is
 * counted in 8 bits from its page's: 2 wide ones begin in the first three columns of a page, 2 high ones not in its last row */
static uint32_t cells_for(const pc_sheet *s)
{
    uint32_t c, x, y, best = NONE, best_age = P.now;
    for (c = 0; c < P.cells && best_age; c++) {
        uint32_t age = 0;
        if ((s->wide == 2u && P.cell[c].x % 64u == 64u - WIDE) || (s->high == 2u && P.cell[c].y % 256u == 256u - HIGH)) continue;
        for (y = 0; y < s->high; y++) for (x = 0; x < s->wide; x++) {
            const uint32_t n = cell_beside(c, x, y);
            if (n == NONE) age = P.now; else if (P.used[n] > age) age = P.used[n];
        }
        if (age < best_age) { best_age = age; best = c; }
    }
    return best;
}

int tp_pictures_need(uint32_t sheet, uint32_t eight, uint32_t *uv, uint32_t *page)
{
    const pc_sheet *s;
    uint32_t c, x, y;
    if (sheet >= P.sheets) return 0;
    s = &P.sheet[sheet];
    if (!P.where[sheet]) {
        const uint32_t words = s->wide * s->high * 2u * (HALF + 1u);
        if (P.words + words > P.room || (c = cells_for(s)) == NONE) { P.missing++; return 0; }
        for (y = 0; y < s->high; y++) for (x = 0; x < s->wide; x++) {
            const uint32_t n = cell_beside(c, x, y), was = P.holds[n];
            uint32_t k;
            if (was) for (P.where[was - 1u] = 0, k = 0; k < P.cells; k++) if (P.holds[k] == was) { P.holds[k] = 0; P.used[k] = 0; }
        }
        for (y = 0; y < s->high; y++) for (x = 0; x < s->wide; x++) P.holds[cell_beside(c, x, y)] = (uint16_t)(sheet + 1u);
        P.where[sheet] = (uint16_t)(c + 1u);
        P.words += words;
        P.fresh[P.n_fresh++] = sheet;
    }
    c = P.where[sheet] - 1u;
    if (P.used[c] != P.now) {
        for (y = 0; y < s->high; y++) for (x = 0; x < s->wide; x++) P.used[cell_beside(c, x, y)] = P.now;
        P.in_use += s->wide * s->high;
        if (P.in_use > P.most) P.most = P.in_use;
    }
    *uv = P.cell[c].x % 64u * (eight ? 2u : 4u) | P.cell[c].y % 256u << 8;
    *page = P.cell[c].x / 64u | P.cell[c].y / 256u << 4;
    return 1;
}

/* One packet: loads a rectangle of halfwords, `row` apart in the file */
static uint32_t load(uint32_t *out, uint32_t base, uint32_t at, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *from, uint32_t row)
{
    uint32_t j, words = 3u + w * h / 2u;
    out[at] = words << 24 | ((base + 4u * (at + words + 1u)) & 0xFFFFFFu);
    out[at + 1u] = 0xA0000000u; out[at + 2u] = x | y << 16; out[at + 3u] = w | h << 16;
    for (j = 0; j < h; j++) memcpy((uint16_t *)&out[at + 4u] + j * w, from + j * row, w * sizeof *from);
    return at + words + 1u;
}

uint32_t tp_pictures_load(uint32_t *out, uint32_t base, uint32_t *last)
{
    uint32_t at = 0, k, x, y, h;
    const uint16_t *c = P.color;
    *last = 0;
    if (P.all) for (k = 0; k < P.palettes; c += P.palette[k++].colors) {
        *last = at; at = load(out, base, at, P.palette[k].x, P.palette[k].y, P.palette[k].colors, 1u, c, 0u);
    }
    P.all = 0u;
    for (k = 0; k < P.n_fresh; k++) {
        const pc_sheet *s = &P.sheet[P.fresh[k]];
        const pc_cell *to = &P.cell[P.where[P.fresh[k]] - 1u];
        for (y = 0; y < s->high; y++) for (x = 0; x < s->wide; x++) for (h = 0; h < 2u; h++) {
            const uint32_t line = y * HIGH + h * HIGH / 2u;
            *last = at;
            at = load(out, base, at, to->x + x * WIDE, to->y + line, WIDE, HIGH / 2u, P.half + s->at + line * s->wide * WIDE + x * WIDE, s->wide * WIDE);
        }
    }
    P.n_fresh = 0u;
    if (at) out[*last] &= 0xFF000000u;
    return at;
}

void tp_pictures_report(uint32_t *most, uint32_t *cells, uint32_t *missing) { *most = P.most; *cells = P.cells; *missing = P.missing; P.most = P.missing = 0u; }
