/* tp_char_attach.c - Jim's attachments while another character is swapped in.
 *
 * Jim is a body plus attachment instances listed at the player object +0x84 (0x28-byte
 * entries, +0 = instance): his head (textured) and his weapon arms (pistol arm, sword
 * arm; the boss fights add a throwing arm and a grenade). They position themselves from
 * Jim's vertices, so on Crash they would draw as long spikes. While Crash is in:
 *   - the head and anything textured get a HIDDEN copy of their model: same header, so
 *     whatever the game reads stays valid, but every polygon list empty;
 *   - a weapon arm gets a WEAPON copy while its weapon is in action, a hidden copy
 *     otherwise. The weapon copy keeps only what Jim holds - the character's own hand
 *     grips it - so it works for any character and any Jim:
 *       1. triangles with a skin-coloured corner are his hand or forearm: dropped;
 *       2. the rest splits into connected pieces; the piece reaching the attachment's
 *          origin (the elbow) is his sleeve: dropped;
 *       3. pieces clear of the elbow are the weapon or prop: kept, own colours.
 *     Measured on the coat, shirt and boss Jims: sleeves reach to 6-9 units of the
 *     elbow, weapons start 59+ units out (hence TP_ELBOW_CLEAR).
 *   - "in action" = the attachment plays its longest animation record (the swing, the
 *     shot); drawing, putting away and rest are shorter.
 * Copies come from the level arena, which is reset at every swap-in, so a copy never
 * outlives the level whose model it copied. The game swaps some attachment models
 * during play; each new original gets its own copies, and is remembered for restoring. */
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_mem.h"

#define TP_COPY_MAX      24u
#define TP_ELBOW_CLEAR   30         /* units: pieces closer to the elbow are sleeve */

static struct {
    uint32_t inst, model, entry;    /* the attachment's instance, Jim's model on it, its list entry */
    uint8_t  longest;               /* frames in its longest animation record = its action */
} tp_att[TP_ATT_MAX];
static unsigned tp_natt = 0;

static struct { uint32_t orig, copy; int weapon; } tp_copy[TP_COPY_MAX];
static unsigned tp_ncopy = 0;

unsigned tp_att_count(void) { return tp_natt; }

void tp_att_begin(void) {
    tp_natt = 0;
    tp_ncopy = 0;
    tp_mem_reset(&tp_mem_level);
}
void tp_att_forget(void) { tp_natt = 0; }

/* Frame count of animation record `rec` of an attachment instance; 0 if none. */
static uint32_t tp_att_frames(uint32_t inst, unsigned rec) {
    const uint32_t tab = tp_r32(inst + TP_INST_TABLE);
    if (!tp_is_ram(tab) || rec >= 8u) return 0;
    const uint32_t r = tp_r32(tab + 4u * rec);
    return tp_is_record(r) ? tp_rec_frames(r) : 0u;
}

void tp_att_scan(void) {
    const uint32_t list = tp_r32(TP_PLAYER_ATT_LIST);
    if (!tp_is_ram(list)) return;
    for (unsigned k = 0; k < TP_ATT_MAX; ++k) {
        const uint32_t entry = list + TP_ATT_ENTRY_SIZE * k, ai = tp_r32(entry);
        if (!tp_is_ram(ai)) continue;
        const uint32_t am = tp_r32(ai + TP_INST_MODEL);
        if (!tp_is_model(am)) continue;
        unsigned i = 0;
        while (i < tp_natt && tp_att[i].inst != ai) ++i;
        if (i < tp_natt || tp_natt >= TP_ATT_MAX) continue;   /* known (or full) */
        unsigned longest = 0;
        for (unsigned r = 0; r < 8u; ++r) { const uint32_t fc = tp_att_frames(ai, r); if (fc > longest) longest = fc; }
        tp_att[tp_natt].inst = ai;
        tp_att[tp_natt].model = am;
        tp_att[tp_natt].entry = entry;
        tp_att[tp_natt].longest = (uint8_t)(longest > 255u ? 255u : longest);
        ++tp_natt;
        tp_log(TPL_CHAR, "attachment %u: instance %08X (list entry %u, model %08X), action %u frames",
               tp_natt, ai, k, am, longest);
    }
}

static int tp_is_copy(uint32_t m) {
    for (unsigned i = 0; i < tp_ncopy; ++i) if (tp_copy[i].copy == m) return 1;
    return 0;
}
static uint32_t tp_cached(uint32_t orig, int weapon) {
    for (unsigned i = 0; i < tp_ncopy; ++i) if (tp_copy[i].orig == orig && tp_copy[i].weapon == weapon) return tp_copy[i].copy;
    return 0;
}
static void tp_remember(uint32_t orig, uint32_t copy, int weapon) {
    if (tp_ncopy >= TP_COPY_MAX) return;
    tp_copy[tp_ncopy].orig = orig; tp_copy[tp_ncopy].copy = copy; tp_copy[tp_ncopy].weapon = weapon;
    ++tp_ncopy;
}

/* The seam table goes after the copy's lists; the last part's third list points
 * (empty) at it, as in the original. */
static void tp_copy_seams(uint32_t copy, uint32_t orig, uint32_t at) {
    const uint32_t st = tp_model_seam_ptr(orig), n = tp_model_seam_words(orig);
    const uint32_t parts = tp_r8(copy + TP_MODEL_PARTS), last = copy + 48u * (parts ? parts - 1u : 0u) + 0x30u;
    if (tp_is_ram(st) || tp_is_mod_mem(st)) tp_copy_words(at, st, 4u * n);
    tp_w32(last, at);
    tp_w32(last + 4u, at);
}

static uint32_t tp_hidden_copy(uint32_t orig) {
    uint32_t m = tp_cached(orig, 0);
    if (m || tp_ncopy >= TP_COPY_MAX || !tp_is_model(orig)) return m;
    m = tp_mem_alloc(&tp_mem_level, TP_MODEL_HEADER + 4u * 64u);
    if (!m) return 0;
    tp_copy_words(m, orig, 0x20u);                               /* header as-is */
    const uint32_t empty = m + TP_MODEL_HEADER;                  /* every list empty, at the seam table */
    for (uint32_t k = 0; k < 48u; ++k) tp_w32(m + TP_MODEL_LISTS + 4u * k, empty);
    tp_copy_seams(m, orig, empty);
    tp_remember(orig, m, 0);
    tp_log(TPL_CHAR, "hidden copy of attachment model %08X at %08X", orig, m);
    return m;
}

static int tp_skin_colour(uint32_t c) {                          /* 0x00BBGGRR: light, warm */
    const int r = (int)(c & 0xFFu), g = (int)((c >> 8) & 0xFFu), b = (int)((c >> 16) & 0xFFu);
    return r >= 170 && r > g && g > b && r - b >= 50;
}
static int tp_skin_triangle(uint32_t cw, uint32_t pal, uint32_t npal) {
    for (uint32_t j = 0; j < 3u; ++j) {
        const uint32_t ci = (cw >> (7u * j)) & 0x7Fu;
        if (ci < npal && tp_skin_colour(tp_r32(pal + 4u * ci))) return 1;
    }
    return 0;
}

/* Frame 0 (keyframe) of one of the game's compressed records (flag 2): per-frame
 * header [Lx, Ly, Ry, Lz, Rz, bits/vertex], field = ((w << L) >>a (R - 1)) & ~1, the
 * vertices a bit stream (tools/crash/jim_extract.py reads the same format). */
static int tp_keyframe(uint32_t rec, uint32_t nv, int16_t *out) {
    if (!tp_is_record(rec)) return 0;
    const uint32_t fa = tp_r32(rec + 4u);
    if (!tp_is_ram(fa)) return 0;
    uint32_t H[6];
    for (uint32_t i = 0; i < 6u; ++i) H[i] = tp_r16(fa + 2u * i);
    for (uint32_t i = 0; i < 5u; ++i) if (H[i] < 1u || H[i] > 31u) return 0;
    const uint32_t bits = H[5];
    if (bits < 1u || bits > 32u) return 0;
    uint32_t wp = fa + 12u, s0 = tp_r32(wp), used = 0;
    wp += 4u;
    for (uint32_t v = 0; v < nv; ++v) {
        out[3u * v]      = (int16_t)(((int32_t)(s0 << H[0]) >> (H[0] - 1u)) & ~1);
        out[3u * v + 1u] = (int16_t)(((int32_t)(s0 << H[1]) >> (H[2] - 1u)) & ~1);
        out[3u * v + 2u] = (int16_t)(((int32_t)(s0 << H[3]) >> (H[4] - 1u)) & ~1);
        used += bits;
        if ((used & 31u) == 0u) { s0 = tp_r32(wp); wp += 4u; }
        else s0 >>= bits;
    }
    return 1;
}
static uint32_t tp_uf_find(uint16_t *par, uint32_t x) {
    while (par[x] != x) { par[x] = par[par[x]]; x = par[x]; }
    return x;
}

static uint32_t tp_weapon_copy(uint32_t orig, uint32_t inst) {
    uint32_t m = tp_cached(orig, 1);
    if (m || tp_ncopy >= TP_COPY_MAX || !tp_is_model(orig)) return m;
    const uint32_t pal = tp_r32(orig + TP_MODEL_COLOURS), npal = tp_r32(orig + TP_MODEL_COUNTS) >> 16;
    const uint32_t nv = tp_r16(inst + TP_INST_NV), table = tp_r32(inst + TP_INST_TABLE);
    if (!tp_is_ram(pal) || npal > TP_MODEL_MAX_COLOURS || nv < 3u || nv > 512u || !tp_is_ram(table)) return 0;
    static int16_t pos[3u * 512u];
    int have = 0;
    for (uint32_t s = 0; s < 32u && !have; ++s) have = tp_keyframe(tp_r32(table + 4u * s), nv, pos);
    if (!have) return 0;
    /* pass 1: skin triangles out; the rest joined into connected pieces */
    static uint16_t par[512];
    static int32_t near2[512];
    for (uint32_t v = 0; v < nv; ++v) { par[v] = (uint16_t)v; near2[v] = 0x7FFFFFFF; }
    uint32_t total = 0;
    for (uint32_t k = 0; k < 24u; k += 3u) {                     /* each part's plain list */
        const uint32_t s = tp_r32(orig + TP_MODEL_LISTS + 8u * k), e = tp_r32(orig + TP_MODEL_LISTS + 4u + 8u * k);
        if (!tp_is_ram(s) || e < s || e - s > 0x4000u) continue;
        for (uint32_t a = s; a < e; a += 8u) {
            const uint32_t w0 = tp_r32(a), cw = tp_r32(a + 4u);
            const uint32_t v0 = (w0 >> 4) & 0x1FFu, v1 = (w0 >> 13) & 0x1FFu, v2 = (w0 >> 22) & 0x1FFu;
            ++total;
            if (v0 >= nv || v1 >= nv || v2 >= nv || tp_skin_triangle(cw, pal, npal)) continue;
            par[tp_uf_find(par, v0)] = (uint16_t)tp_uf_find(par, v1);
            par[tp_uf_find(par, v1)] = (uint16_t)tp_uf_find(par, v2);
        }
    }
    for (uint32_t v = 0; v < nv; ++v) {                         /* each piece: its vertex nearest the elbow */
        const int32_t x = pos[3u * v], y = pos[3u * v + 1u], z = pos[3u * v + 2u], d2 = x * x + y * y + z * z;
        const uint32_t r = tp_uf_find(par, v);
        if (d2 < near2[r]) near2[r] = d2;
    }
    /* pass 2: copy the kept triangles, with their own colours */
    m = tp_mem_alloc(&tp_mem_level, TP_MODEL_HEADER + 8u * total + 8u + 4u * 64u);
    if (!m) return 0;
    tp_copy_words(m, orig, 0x20u);                               /* header as-is: counts, colour and texture tables */
    uint32_t out = m + TP_MODEL_HEADER, kept = 0;
    for (uint32_t k = 0; k < 24u; ++k) {
        tp_w32(m + TP_MODEL_LISTS + 8u * k, out);
        const uint32_t s = tp_r32(orig + TP_MODEL_LISTS + 8u * k), e = tp_r32(orig + TP_MODEL_LISTS + 4u + 8u * k);
        if (k % 3u == 0u && tp_is_ram(s) && e >= s && e - s <= 0x4000u)
            for (uint32_t a = s; a < e; a += 8u) {
                const uint32_t w0 = tp_r32(a), cw = tp_r32(a + 4u);
                const uint32_t v0 = (w0 >> 4) & 0x1FFu, v1 = (w0 >> 13) & 0x1FFu, v2 = (w0 >> 22) & 0x1FFu;
                if (v0 >= nv || v1 >= nv || v2 >= nv || tp_skin_triangle(cw, pal, npal)) continue;
                if (near2[tp_uf_find(par, v0)] < TP_ELBOW_CLEAR * TP_ELBOW_CLEAR) continue;   /* sleeve */
                tp_w32(out, w0);
                tp_w32(out + 4u, cw);
                out += 8u; ++kept;
            }
        tp_w32(m + TP_MODEL_LISTS + 4u + 8u * k, out);
    }
    tp_copy_seams(m, orig, out);
    tp_remember(orig, m, 1);
    tp_log(TPL_CHAR, "weapon copy of attachment model %08X at %08X: %u of %u triangles kept (hand and sleeve dropped)",
           orig, m, kept, total);
    return m;
}

/* Jim's untextured attachments are his weapon arms (the head is textured). */
static int tp_is_weapon(uint32_t model) {
    return tp_is_model(model) && (tp_r32(model + TP_MODEL_COUNTS) & 0xFFFFu) == 0u;
}
static int tp_in_action(unsigned i) {
    return tp_att[i].longest &&
           tp_att_frames(tp_att[i].inst, tp_r8(tp_att[i].entry + 4u)) == tp_att[i].longest;
}

void tp_att_update(int spinning) {
    for (unsigned i = 0; i < tp_natt; ++i) {
        const uint32_t cur = tp_r32(tp_att[i].inst + TP_INST_MODEL);
        if (!tp_is_copy(cur) && cur != tp_att[i].model) {       /* the game put a different model on it */
            tp_log(TPL_CHAR, "attachment %u model %08X -> %08X (slot %u)", i + 1u, tp_att[i].model, cur, tp_r8(TP_ANIM_SLOT));
            tp_att[i].model = cur;                               /* remember it for restoring */
        }
        const uint32_t orig = tp_att[i].model;
        const int show_weapon = tp_is_weapon(orig) && !spinning && tp_in_action(i);
        const uint32_t want = show_weapon ? tp_weapon_copy(orig, tp_att[i].inst) : tp_hidden_copy(orig);
        if (want && cur != want) tp_w32(tp_att[i].inst + TP_INST_MODEL, want);
    }
}

void tp_att_restore(void) {
    if (tp_r32(TP_ANIM_INST) == tp_char()->inst)                 /* same level only */
        for (unsigned i = 0; i < tp_natt; ++i)
            if (tp_is_copy(tp_r32(tp_att[i].inst + TP_INST_MODEL)))
                tp_w32(tp_att[i].inst + TP_INST_MODEL, tp_att[i].model);
    tp_natt = 0;
}
