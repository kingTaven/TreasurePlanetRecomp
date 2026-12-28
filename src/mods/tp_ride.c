/* tp_ride.c - see tp_ride.h. crash_ride.bin is TPRD (docs/FORMATS.md): "TPRD", u32 version 1,
 * u32 set count, u32 -, then one u32 offset per set. A set (u16s): +0 model vertices, +2 anchors,
 * +4 first Jim vertex, +6 Jim's vertex count, +8 records, +10 colours, +12 triangles, +16 char[16]
 * label, +32 frame count per record (padded to 4); then colours (u32, with the GPU command byte),
 * triangles (8 bytes, block-relative) and frames (u32 per Jim vertex, every record in order). */
#include "tp_ride.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TP_RD_FILE   "crash_ride.bin"
#define TP_RD_MAXREC 64u

static struct { uint8_t *blob; long size; } rf;     /* the file, on the host */
static struct {
    int on;
    uint32_t inst, orig_model, model, table, nrec;
    uint32_t orig_rec[TP_RD_MAXREC], new_rec[TP_RD_MAXREC];
} rd;

void tp_ride_notes(void) { tp_mem_note(&rd, sizeof rd); }
int tp_ride_sane(void) { return rd.nrec <= TP_RD_MAXREC; }
void tp_ride_none(void) { memset(&rd, 0, sizeof rd); tp_mem_reset(&tp_mem_ride); }
int tp_ride_on(void) { return rd.on; }

static uint32_t rd16(long o) { return (o >= 0 && o + 2 <= rf.size) ? (uint32_t)(rf.blob[o] | (rf.blob[o + 1] << 8)) : 0u; }
static uint32_t rd32(long o) { return rd16(o) | (rd16(o + 2) << 16); }

static int tp_ride_load(int quiet) {
    if (rf.blob) return 1;
    char path[1024];
    rf.blob = tp_read_exe_file(TP_RD_FILE, &rf.size, path, sizeof path);
    if (!rf.blob) {
        if (!quiet) tp_note(3000, "Crash: his file %s is missing. Run Add-Crash-Bandicoot in the game's folder", TP_RD_FILE);
        return 0;
    }
    if (rf.size < 16 || memcmp(rf.blob, "TPRD", 4) != 0 || rd32(4) != 1u) {
        free(rf.blob); rf.blob = NULL; rf.size = 0;
        if (!quiet) tp_note(3000, "Crash: %s is not a version 1 riding file", TP_RD_FILE);
        return 0;
    }
    tp_log(TPL_RIDE, "loaded %s (%ld bytes, %u riding sets)", path, rf.size, rd32(8));
    return 1;
}

static int tp_raw_record(uint32_t r) {
    if (!tp_is_ram(r) || !tp_is_record(r)) return 0;
    const uint32_t fl = tp_rec_flags(r);
    return fl == 4u || fl == 5u;
}
static uint32_t tp_raw_records(uint32_t t, uint32_t max) {
    uint32_t n = 0;
    while (n < max && tp_raw_record(tp_r32(t + 4u * n))) ++n;
    return n;
}

/* The set for rider instance p, or -1; *nrec_out = its record count. */
static long tp_ride_match(uint32_t p, uint32_t *nrec_out) {
    const uint32_t m = tp_r32(p + TP_INST_MODEL), t = tp_r32(p + TP_INST_TABLE);
    if (!tp_is_ram(m) || tp_r32(m) != TP_MODEL_TAG || !tp_is_ram(t)) return -1;
    const uint32_t n = tp_raw_records(t, TP_RD_MAXREC);
    if (n < TP_RIDER_MIN_RECORDS) return -1;
    const uint32_t nv = (tp_r32(m + TP_MODEL_FRAME_BYTES) & 0xFFFFu) / 4u, anchors = tp_r32(m + TP_MODEL_SEAMS) & 0xFFFFu;
    const uint32_t nsets = rd32(8);
    for (uint32_t s = 0; s < nsets; ++s) {
        const long so = (long)rd32(16 + 4 * (long)s);
        if (rd16(so) != nv || rd16(so + 2) != anchors || rd16(so + 8) != n) continue;
        uint32_t k = 0;
        while (k < n && rd16(so + 32 + 2 * (long)k) == tp_rec_frames(tp_r32(t + 4u * k))) ++k;
        if (k == n) { *nrec_out = n; return so; }
    }
    return -1;
}

/* Is triangle word w0 entirely inside Jim's block? */
static int tp_in_block(uint32_t w0, uint32_t j0, uint32_t jn) {
    const uint32_t a = (w0 >> 4) & 0x1FFu, b = (w0 >> 13) & 0x1FFu, c = (w0 >> 22) & 0x1FFu;
    return a >= j0 && a < j0 + jn && b >= j0 && b < j0 + jn && c >= j0 && c < j0 + jn;
}
static uint32_t tp_take(uint32_t *cur, uint32_t bytes) { const uint32_t a = (*cur + 15u) & ~15u; *cur = a + bytes; return a; }

/* Build the rider copy in the ride arena:
 *   the model - header (0x50 bytes: 0x20 + six list pointers), the race's colours then
 *     the character's, list 0 (board and sail triangles kept, then the character's),
 *     list 2 (the race's textured triangles outside Jim's block);
 *   every record - the game's frames with Jim's block replaced by the character's. */
static int tp_ride_build(uint32_t p, long so, uint32_t nrec) {
    const uint32_t m = tp_r32(p + TP_INST_MODEL), t = tp_r32(p + TP_INST_TABLE);
    const uint32_t nv = rd16(so), j0 = rd16(so + 4), jn = rd16(so + 6);
    const uint32_t npc = rd16(so + 10), ntri = rd16(so + 12);
    const long pal_o = so + 32 + ((2 * (long)nrec + 3) & ~3L), tri_o = pal_o + 4 * (long)npc, frm_o = tri_o + 8 * (long)ntri;
    const uint32_t npg = tp_r32(m + TP_MODEL_COUNTS) >> 16, ntex = tp_r32(m + TP_MODEL_COUNTS) & 0xFFFFu;
    if (npg + npc > TP_MODEL_MAX_COLOURS) { tp_log(TPL_RIDE, "%u + %u colours - over %u", npg, npc, TP_MODEL_MAX_COLOURS); return 0; }
    const uint32_t l0s = tp_r32(m + 0x20u), l0e = tp_r32(m + 0x24u);
    const uint32_t l2s = tp_r32(m + 0x30u), l2e = tp_r32(m + 0x34u);
    if (!tp_is_ram(l0s) || l0e < l0s || !tp_is_ram(l2s) || l2e < l2s) return 0;
    uint32_t k0 = 0, k2 = 0;
    for (uint32_t a = l0s; a < l0e; a += 8u) k0 += !tp_in_block(tp_r32(a), j0, jn);
    for (uint32_t a = l2s; a < l2e; a += 8u) k2 += !tp_in_block(tp_r32(a), j0, jn);
    const uint32_t msize = 0x50u + 4u * (npg + npc) + 8u * (k0 + ntri + k2) + 16u;
    uint32_t need = msize + 32u;
    for (uint32_t i = 0; i < nrec; ++i) {
        const uint32_t n = tp_rec_frames(tp_r32(t + 4u * i));
        need += 8u + 4u * n + 4u * n * nv + 16u;
    }
    tp_mem_reset(&tp_mem_ride);
    uint32_t cur = tp_mem_alloc(&tp_mem_ride, need);
    if (!cur) { tp_log(TPL_RIDE, "rider copy needs %u bytes - the ride arena has %u", need, tp_mem_ride.size); return 0; }

    const uint32_t M = tp_take(&cur, msize);
    tp_copy_words(M, m, 0x50u);
    const uint32_t pal = M + 0x50u, gpal = tp_r32(m + TP_MODEL_COLOURS);
    for (uint32_t i = 0; i < npg; ++i) tp_w32(pal + 4u * i, tp_r32(gpal + 4u * i));
    for (uint32_t i = 0; i < npc; ++i) tp_w32(pal + 4u * (npg + i), rd32(pal_o + 4 * (long)i));
    tp_w32(M + TP_MODEL_COUNTS, ((npg + npc) << 16) | ntex);
    tp_w32(M + TP_MODEL_COLOURS, pal);
    uint32_t out = pal + 4u * (npg + npc);
    const uint32_t L0 = out;
    for (uint32_t a = l0s; a < l0e; a += 8u) {
        const uint32_t w0 = tp_r32(a);
        if (tp_in_block(w0, j0, jn)) continue;
        tp_w32(out, w0); tp_w32(out + 4u, tp_r32(a + 4u)); out += 8u;
    }
    for (uint32_t i = 0; i < ntri; ++i) {                       /* the character: block-relative indices and colours */
        const uint32_t w0 = rd32(tri_o + 8 * (long)i), w1 = rd32(tri_o + 8 * (long)i + 4);
        tp_w32(out, w0 + (j0 << 4) + (j0 << 13) + (j0 << 22));
        tp_w32(out + 4u, (( w1        & 0x7Fu) + npg) | ((((w1 >> 7) & 0x7Fu) + npg) << 7) |
                         ((((w1 >> 14) & 0x7Fu) + npg) << 14));
        out += 8u;
    }
    const uint32_t L0e = out;
    for (uint32_t a = l2s; a < l2e; a += 8u) {
        const uint32_t w0 = tp_r32(a);
        if (tp_in_block(w0, j0, jn)) continue;
        tp_w32(out, w0); tp_w32(out + 4u, tp_r32(a + 4u)); out += 8u;
    }
    const uint32_t L2e = out;
    const uint32_t lists[6][2] = {{L0, L0e}, {L0e, L0e}, {L0e, L2e}, {L0, L0}, {L0, L0}, {L0, L0}};
    for (uint32_t k = 0; k < 6u; ++k) { tp_w32(M + 0x20u + 8u * k, lists[k][0]); tp_w32(M + 0x24u + 8u * k, lists[k][1]); }

    uint32_t fi = 0;
    for (uint32_t i = 0; i < nrec; ++i) {
        const uint32_t r = tp_r32(t + 4u * i), n = tp_rec_frames(r);
        const uint32_t base = tp_take(&cur, 8u + 4u * n + 4u * n * nv);
        tp_w32(base, tp_r32(r - 4u));                            /* tag */
        const uint32_t R = base + 4u, F = R + 4u + 4u * n;
        tp_w32(R, tp_r32(r));                                    /* header */
        for (uint32_t k = 0; k < n; ++k, ++fi) {
            const uint32_t dst = F + 4u * nv * k, src = tp_r32(r + 4u + 4u * k);
            tp_w32(R + 4u + 4u * k, dst);
            tp_copy_words(dst, src, 4u * nv);
            for (uint32_t j = 0; j < jn; ++j)
                tp_w32(dst + 4u * (j0 + j), rd32(frm_o + 4 * ((long)fi * jn + j)));
        }
        rd.orig_rec[i] = r; rd.new_rec[i] = R;
    }
    rd.inst = p; rd.orig_model = m; rd.model = M; rd.table = t; rd.nrec = nrec;
    char lbl[17];
    memcpy(lbl, rf.blob + so + 16, 16); lbl[16] = 0;
    tp_log(TPL_RIDE, "built rider copy for set %s: model %08X (%u+%u colours, %u+%u+%u triangles), %u records, %u frames, %u bytes",
           lbl, M, npg, npc, k0, ntri, k2, nrec, fi, need);
    return 1;
}

static void tp_ride_apply(void) {
    tp_w32(rd.inst + TP_INST_MODEL, rd.model);
    for (uint32_t i = 0; i < rd.nrec; ++i) tp_w32(rd.table + 4u * i, rd.new_rec[i]);
}
static void tp_ride_restore(void) {
    if (tp_r32(rd.inst + TP_INST_MODEL) == rd.model) tp_w32(rd.inst + TP_INST_MODEL, rd.orig_model);
    for (uint32_t i = 0; i < rd.nrec; ++i)
        if (tp_r32(rd.table + 4u * i) == rd.new_rec[i]) tp_w32(rd.table + 4u * i, rd.orig_rec[i]);
}

/* The next instance at or after `from` that looks like a rider: a model and 8+ raw-frame records. */
static uint32_t tp_ride_next_rider(uint32_t from) {
    for (uint32_t p = from; p < 0x801FFFE0u; p += 4u) {
        const uint32_t m = tp_r32(p + TP_INST_MODEL), t = tp_r32(p + TP_INST_TABLE);
        if ((m & 0xFFE00003u) != 0x80000000u || tp_r32(m) != TP_MODEL_TAG || !tp_is_ram(t)) continue;
        if (tp_raw_records(t, TP_RIDER_MIN_RECORDS) == TP_RIDER_MIN_RECORDS) return p;
    }
    return 0;
}
static uint32_t tp_ride_find(long *so, uint32_t *nrec) {
    for (uint32_t p = tp_ride_next_rider(0x80010000u); p; p = tp_ride_next_rider(p + 4u)) {
        *so = tp_ride_match(p, nrec);
        if (*so >= 0) return p;
    }
    return 0;
}

void tp_ride_log_riders(void) {
    if (!tp_ride_load(1)) return;
    for (uint32_t p = tp_ride_next_rider(0x80010000u); p; p = tp_ride_next_rider(p + 4u)) {
        const uint32_t m = tp_r32(p + TP_INST_MODEL), t = tp_r32(p + TP_INST_TABLE);
        const uint32_t n = tp_raw_records(t, TP_RD_MAXREC);
        char counts[300]; size_t k = 0; counts[0] = 0;
        for (uint32_t i = 0; i < n && k + 8 < sizeof counts; ++i) {
            const int w = snprintf(counts + k, sizeof counts - k, " %u", tp_rec_frames(tp_r32(t + 4u * i)));
            if (w > 0) k += (size_t)w;
        }
        tp_log(TPL_RIDE, "rider-like %08X model %08X: %u vertices, %u anchors, %u records, frames%s - no set matches",
               p, m, (tp_r32(m + TP_MODEL_FRAME_BYTES) & 0xFFFFu) / 4u, tp_r32(m + TP_MODEL_SEAMS) & 0xFFFFu, n, counts);
    }
    tp_log(TPL_RIDE, "no rider with a matching set (%u sets in %s, player pointer %08X)", rd32(8), TP_RD_FILE, tp_r32(TP_ANIM_INST));
}

int tp_ride_available(void) {
    long so; uint32_t nr;
    return rd.on || (tp_ride_load(1) && tp_ride_find(&so, &nr) != 0u);
}

void tp_ride_toggle(void) {
    if (rd.on) {
        tp_ride_restore(); rd.on = 0;
        tp_note(2000, "Jim is back");
        tp_log(TPL_RIDE, "restored Jim on the rider");
        return;
    }
    if (!tp_ride_load(0)) return;
    uint32_t nrec = 0; long so = -1;
    const uint32_t found = tp_ride_find(&so, &nrec);
    if (!found) {
        tp_ride_log_riders();
        tp_note(3000, "Crash: no riding set for this rider in %s (see log)", TP_RD_FILE);
        return;
    }
    const int copy_still_good = found == rd.inst && tp_r32(found + TP_INST_MODEL) == rd.orig_model &&
                                tp_r32(rd.table) == rd.orig_rec[0] && rd.model;
    if (!copy_still_good && !tp_ride_build(found, so, nrec)) {
        tp_note(2500, "Crash: couldn't build the rider (see log)");
        return;
    }
    tp_ride_apply(); rd.on = 1;
    tp_note(2000, "Whoa! Crash is riding");
    tp_log(TPL_RIDE, "Crash on the rider (instance %08X)", rd.inst);
}

void tp_ride_frame(void) {
    if (!rd.on) return;
    const uint32_t cur = tp_r32(rd.inst + TP_INST_MODEL);
    if (cur == rd.model) return;
    if (cur == rd.orig_model) {
        tp_ride_apply();
        tp_log(TPL_RIDE, "rider reset by the game - Crash put back");
        return;
    }
    rd.on = 0; rd.inst = 0; rd.model = 0;
    tp_log(TPL_RIDE, "rider gone (level change); swap cleared");
}

void tp_ride_forget(void) {
    if (rd.on) { tp_ride_restore(); rd.on = 0; }
    free(rf.blob);
    rf.blob = NULL; rf.size = 0; rd.inst = 0; rd.model = 0;
    tp_mem_reset(&tp_mem_ride);
}
