/* tp_char.c - playing as another character on foot (see tp_char.h). In order: 1. loading
 * crash_tp*.bin (TPCR, docs/FORMATS.md) into the blob arena, 2. swap in, 3. restore Jim,
 * 4. every frame: notice the game rebuilding Jim, 5. keys (F11 swap, F7 reload). */
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_mem.h"
#include "tp_platform.h"
#include "tp_research.h"
#include "tp_ride.h"
#include "tp_spin.h"
#include "tp_watch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TP_CR_DEFAULT_FILE "crash_tp.bin"   /* Level 1's coat Jim */
#define TP_CR_MAX_SLOTS    128u
#define TP_CR_MIN_SLOTS    22u
#define TP_CR_MAX_REFS     32u

static tp_char_state cr;
static uint32_t cr_jim_slots[TP_CR_MAX_SLOTS];
static uint16_t cr_jim_nv, cr_jim_radius;
static struct { uint32_t addr, old_value, new_value; } cr_ref[TP_CR_MAX_REFS];
static unsigned cr_nref = 0;
static int cr_wish, cr_wish_force;                                     /* F11 was pressed, and he hasn't come or gone yet */

const tp_char_state *tp_char(void) { return &cr; }
int tp_char_owns(uint32_t addr) { return cr.base && addr >= cr.base && addr < cr.buf; }

void tp_char_activate(void) {
    (void)tp_mem_reserve_all();
    tp_mem_note(&cr, sizeof cr);
    tp_mem_note(cr_jim_slots, sizeof cr_jim_slots);
    tp_mem_note(&cr_jim_nv, sizeof cr_jim_nv); tp_mem_note(&cr_jim_radius, sizeof cr_jim_radius);
    tp_mem_note(cr_ref, sizeof cr_ref); tp_mem_note(&cr_nref, sizeof cr_nref);
    tp_spin_notes(); tp_att_notes(); tp_ride_notes();
}

/* ------------------------------------------------------------------- 1. the blob --
 * TPCR header: 12 u32 in the order below (docs/FORMATS.md). The relocation list holds
 * the offsets of words that are file offsets and become addresses here. */
typedef struct {
    uint32_t magic, version, nv, model, nanim, atab, smap, nreloc, reloc, radius, nslotmap, spin;
} tp_tpcr_header;

static void tp_char_unload(void) {
    memset(&cr, 0, sizeof cr);
    tp_spin_forget();
    tp_mem_reset(&tp_mem_blob);
}

/* Load the blob built for a Jim with want_nv vertices: crash_tp_<n>.bin, or the default.
 * Must not be called while the character is swapped in (the arena is reused). */
static int tp_char_load(unsigned want_nv) {
    if (cr.base && cr.src_nv == want_nv) return 1;                     /* already loaded */
    tp_char_unload();
    char name[48], path[1024];
    long size = 0;
    snprintf(name, sizeof name, "crash_tp_%u.bin", want_nv);
    uint8_t *data = tp_read_exe_file(name, &size, path, sizeof path);
    if (!data) data = tp_read_exe_file(TP_CR_DEFAULT_FILE, &size, path, sizeof path);
    if (!data) { tp_note(2500, "Crash: %s not found next to the exe", TP_CR_DEFAULT_FILE); return 0; }

    tp_tpcr_header h;
    memset(&h, 0, sizeof h);
    if (size >= (long)sizeof h) memcpy(&h, data, sizeof h);
    if (size < (long)sizeof h || memcmp(data, "TPCR", 4) != 0 || h.version < 1u || h.version > 5u ||
        h.nv == 0u || h.nv > 512u || (uint64_t)h.reloc + 4u * (uint64_t)h.nreloc > (uint64_t)size) {
        free(data);
        tp_note(2500, "Crash: %s has an unexpected header", path);
        return 0;
    }
    /* room in the vertex buffer for the spin model's vertices too (version 5) */
    uint32_t nvbuf = h.nv;
    if (h.version >= 5u && h.spin && h.spin + 28u <= (uint32_t)size) {
        uint32_t n = 0, nvs = 0;
        memcpy(&n, data + h.spin + 20u, 4);
        if (n <= 16u && h.spin + 28u + 8u * n <= (uint32_t)size) memcpy(&nvs, data + h.spin + 24u + 8u * n, 4);
        if (nvs > nvbuf && nvs <= 512u) nvbuf = nvs;
    }
    const uint32_t bytes = ((uint32_t)size + 3u) & ~3u;
    const uint32_t base = tp_mem_alloc(&tp_mem_blob, bytes);
    const uint32_t hdr  = base ? tp_mem_alloc(&tp_mem_blob, 8u + nvbuf * 8u) : 0u;    /* buffer header + buffer */
    if (!base || !hdr) { free(data); tp_mem_reset(&tp_mem_blob); tp_note(2500, "Crash: not enough guest memory (see log)"); return 0; }

    for (uint32_t o = 0; o < bytes; o += 4u) {                         /* copy (data is padded to 4) */
        uint32_t w;
        memcpy(&w, data + o, 4);
        tp_w32(base + o, w);
    }
    for (uint32_t i = 0; i < h.nreloc; ++i) {                          /* relocate: offsets -> addresses */
        uint32_t r;
        memcpy(&r, data + h.reloc + 4u * i, 4);
        if (r + 4u > bytes) { tp_log(TPL_CHAR, "bad relocation %u (entry %u) skipped", r, i); continue; }
        tp_w32(base + r, tp_r32(base + r) + base);
    }
    free(data);
    const uint32_t buf = hdr + 8u;
    tp_fill_words(buf, 0u, nvbuf * 8u);

    cr.base = base; cr.buf = buf; cr.nv = h.nv; cr.nvbuf = nvbuf; cr.model = base + h.model;
    cr.nanim = h.nanim; cr.atab = base + h.atab; cr.smap = base + h.smap; cr.radius = h.radius;
    cr.version = h.version;
    cr.nslotmap = (h.version >= 2u && h.nslotmap <= TP_CR_MAX_SLOTS) ? h.nslotmap : TP_CR_MIN_SLOTS;
    cr.src_nv = h.nv - 1u;                                             /* built for a Jim with one vertex less (the spare) */
    tp_spin_parse(base, bytes, h.spin, nvbuf, h.version);
    tp_log(TPL_CHAR, "loaded %s (%ld bytes) at %08X: %u verts, %u animations, %u relocations, radius %u, vertex buffer %08X",
           path, size, base, h.nv, h.nanim, h.nreloc, h.radius, buf);
    return 1;
}

/* Frame 0 of one of his records -> his buffer (raw keyframe: x bits 0-10, y 11-21,
 * z 22-31, each x2; the frame starts after a 12-byte layout header). */
void tp_char_write_key(uint32_t rec) {
    const uint32_t f0 = tp_r32(rec + 4u) + 12u;
    for (uint32_t v = 0; v < cr.nv; ++v) {
        const uint32_t wd = tp_r32(f0 + 4u * v);
        tp_w16(cr.buf + 8u * v,      (uint16_t)(((int32_t)(wd << 21) >> 21) * 2));
        tp_w16(cr.buf + 8u * v + 2u, (uint16_t)(((int32_t)(wd << 10) >> 21) * 2));
        tp_w16(cr.buf + 8u * v + 4u, (uint16_t)(((int32_t)wd >> 22) * 2));
    }
}

/* ------------------------------------------------------------------- 2. swap in -- */
static int tp_char_swap_in(int force) {
    const uint32_t inst = tp_r32(TP_ANIM_INST);
    const uint32_t t = tp_is_ram(inst) ? tp_r32(inst + TP_INST_TABLE) : 0u;
    if (!tp_is_ram(t)) {
        tp_note(1500, "Crash: no Jim here");
        tp_log(TPL_CHAR, "no Jim here (player pointer %08X)", inst);
        tp_ride_log_riders();                                          /* a rider without a set? log it */
        return 0;
    }
    /* A Jim with no blob built for him is refused; Shift+F11 forces the loaded one onto him. */
    const unsigned nv = tp_r16(inst + TP_INST_NV);
    if (!tp_char_load(nv)) return 0;
    if (cr.src_nv != nv && !force) {
        tp_note(3000, "Crash: his files are missing (crash_tp_%u.bin). Run Add-Crash-Bandicoot in the game's folder", nv);
        tp_log(TPL_CHAR, "F11 refused: player model %08X has %u vertices (loaded blob is for %u)", tp_r32(inst + TP_INST_MODEL), nv, cr.src_nv);
        return 0;
    }
    if (cr.src_nv != nv) tp_log(TPL_CHAR, "F11 forced: %u-vertex blob on a %u-vertex player model", cr.src_nv, nv);

    /* save Jim */
    cr.inst = inst; cr.table = t;
    cr.jim_model  = tp_r32(inst + TP_INST_MODEL);
    cr_jim_nv     = tp_r16(inst + TP_INST_NV);
    cr_jim_radius = tp_r16(inst + TP_INST_RADIUS);
    cr.jim_buf    = tp_r32(TP_ANIM_BUF);
    {   /* Jim's table runs up to the pointer at instance +0x18; bosses have none */
        const uint32_t end = tp_r32(inst + TP_INST_TABLE_END);
        cr.nslots = (tp_is_ram(end) && end > t) ? (end - t) / 4u : cr.nslotmap;
        if (cr.nslots > TP_CR_MAX_SLOTS) cr.nslots = TP_CR_MAX_SLOTS;
        if (cr.nslots < TP_CR_MIN_SLOTS) cr.nslots = TP_CR_MIN_SLOTS;
    }
    for (uint32_t s = 0; s < cr.nslots; ++s) cr_jim_slots[s] = tp_r32(t + 4u * s);

    /* his model, vertex count and radius */
    tp_w16(inst + TP_INST_NV, (uint16_t)cr.nv);
    tp_w16(inst + TP_INST_RADIUS, (uint16_t)(cr.radius > 0xFFFFu ? 0xFFFFu : cr.radius));
    tp_w32(inst + TP_INST_MODEL, cr.model);

    /* Every slot must point at his data: mapped slots take their record from the slot map;
     * any other non-empty slot (more of Jim's moves) falls back to the idle record. */
    unsigned mapped = 0, fallback = 0;
    const uint8_t idle = tp_r8(cr.smap);
    for (uint32_t s = 0; s < cr.nslots; ++s) {
        const uint32_t jim = cr_jim_slots[s];
        const uint8_t idx = s < cr.nslotmap ? tp_r8(cr.smap + s) : 0xFFu;
        if (idx != 0xFFu && idx < cr.nanim) {
            tp_w32(t + 4u * s, tp_r32(cr.atab + 4u * idx));
            ++mapped;
        } else if (tp_is_ram(jim) && idle < cr.nanim) {
            tp_w32(t + 4u * s, tp_r32(cr.atab + 4u * idle));
            ++fallback;
            if (tp_research_on()) tp_log(TPL_CHAR, "slot %u (Jim %u frames, flags %u) -> fallback idle", s, tp_rec_frames(jim), tp_rec_flags(jim));
        }
    }
    tp_log(TPL_CHAR, "table has %u slots: %u mapped, %u fallback", cr.nslots, mapped, fallback);

    /* Jim's records with flag bit 0 (e.g. the ledge climb-up) carry a root-motion table, one
     * word per frame after the frame pointers. His records have padding there, which the
     * game would read as huge motion: copy Jim's table into his record. */
    for (uint32_t s = 0; s < cr.nslots; ++s) {
        const uint32_t jr = cr_jim_slots[s], hr = tp_r32(t + 4u * s);
        if (!tp_is_ram(jr) || !tp_char_owns(hr)) continue;
        const uint32_t jh = tp_r32(jr), hh = tp_r32(hr);
        if (!((jh >> 24) & 1u)) continue;
        const uint32_t m = jh & 0xFFFFu;
        if ((hh & 0xFFFFu) != m || m > 64u) { tp_log(TPL_CHAR, "slot %u root motion NOT copied (Jim %u frames, Crash %u)", s, m, hh & 0xFFFFu); continue; }
        tp_copy_words(hr + 4u + 4u * m, jr + 4u + 4u * m, 4u * m);
        tp_log(TPL_CHAR, "slot %u: copied Jim's root motion (%u frames)", s, m);
    }

    if (idle < cr.nanim) tp_char_write_key(tp_r32(cr.atab + 4u * idle));   /* start on his first pose */

    /* Jim's seam table into the room the blob reserves after his lists (version 3+);
     * the spin model reads the same table */
    if (cr.version >= 3u) {
        tp_w32(cr.model + TP_MODEL_SEAMS, tp_r32(cr.jim_model + TP_MODEL_SEAMS));
        const uint32_t jt = tp_model_seam_ptr(cr.jim_model), ct = tp_model_seam_ptr(cr.model);
        const uint32_t n = tp_model_seam_words(cr.jim_model);
        if (tp_is_ram(jt) && ct >= cr.base && ct + 4u * n <= cr.buf) {
            tp_copy_words(ct, jt, 4u * n);
            tp_log(TPL_CHAR, "copied Jim's seam table (%u entries)", n);
            const uint32_t sm = tp_spin_model();
            if (sm) {
                tp_w32(sm + TP_MODEL_SEAMS, tp_r32(cr.jim_model + TP_MODEL_SEAMS));
                const uint32_t st = tp_model_seam_ptr(sm);
                if (st >= cr.base && st + 4u * n <= cr.buf) tp_copy_words(st, jt, 4u * n);
            }
        } else tp_log(TPL_CHAR, "seam table NOT copied (Jim %08X, Crash %08X)", jt, ct);
    } else tp_log(TPL_CHAR, "old blob without seam-table room - make it again with tools/crash/make_crash.py");

    /* His vertex buffer. Every other reference to Jim's buffer (and to its 8-byte header,
     * which instance +0x18 points at) must see his too: a second draw pass (glide) and
     * respawn read it through their own pointers. Scan main RAM for both addresses. The
     * allocator's own marks can stand at the same place: they are not pointers to him. */
    tp_w32(TP_ANIM_BUF, cr.buf);
    {
        const uint32_t old_buf = cr.jim_buf, old_hdr = cr.jim_buf - 8u;
        tp_copy_words(cr.buf - 8u, old_hdr, 8u);
        cr_nref = 0;
        for (uint32_t a = 0x80000000u; a < 0x80200000u && cr_nref < TP_CR_MAX_REFS; a += 4u) {
            if (a >= TP_HEAP_MARKS && a < TP_HEAP_MARKS_END) continue;
            const uint32_t v = tp_r32(a);
            uint32_t nv2;
            if (v == old_buf) nv2 = cr.buf;
            else if (v == old_hdr) nv2 = cr.buf - 8u;
            else continue;
            tp_w32(a, nv2);
            cr_ref[cr_nref].addr = a; cr_ref[cr_nref].old_value = v; cr_ref[cr_nref].new_value = nv2;
            ++cr_nref;
            tp_log(TPL_CHAR, "redirected %08X: %08X -> %08X", a, v, nv2);
        }
    }
    tp_w8(TP_ANIM_FRAME2, 0u);                                         /* restart on a keyframe */
    cr.on = 1;
    tp_att_begin();
    tp_att_scan();
    tp_att_update(0);
    tp_note(2500, "Whoa! Crash is here");
    tp_log(TPL_CHAR, "swapped in Crash (model %08X, %u slots mapped, %u attachments, Jim had %u verts, radius %u)",
           cr.model, mapped, tp_att_count(), cr_jim_nv, cr_jim_radius);
    return 1;
}

/* ------------------------------------------------------------------- 3. restore -- */
static void tp_char_restore(void) {
    tp_spin_stop();
    tp_att_restore();
    if (tp_r32(TP_ANIM_INST) == cr.inst) {                             /* same level: put everything back */
        tp_w32(cr.inst + TP_INST_MODEL, cr.jim_model);
        tp_w16(cr.inst + TP_INST_NV, cr_jim_nv);
        tp_w16(cr.inst + TP_INST_RADIUS, cr_jim_radius);
        for (uint32_t s = 0; s < cr.nslots; ++s) tp_w32(cr.table + 4u * s, cr_jim_slots[s]);
        tp_w32(TP_ANIM_BUF, cr.jim_buf);
        for (unsigned i = 0; i < cr_nref; ++i)
            if (tp_r32(cr_ref[i].addr) == cr_ref[i].new_value) tp_w32(cr_ref[i].addr, cr_ref[i].old_value);
        tp_w8(TP_ANIM_FRAME2, 0u);
    }
    cr_nref = 0;
    cr.on = 0;
    tp_note(2000, "Jim is back");
    tp_log(TPL_CHAR, "restored Jim");
}

/* ----------------------------------------------------------------- 4. every frame -- */
static void tp_char_watch(void) {
    if (!cr.on) return;
    /* death or level change: the game rebuilds Jim (a new instance, or his own model back
     * in place). Stop managing the old one - never write into rebuilt data. */
    const uint32_t want = tp_spin_active() ? tp_spin_model() : cr.model;
    if (tp_r32(TP_ANIM_INST) != cr.inst || tp_r32(cr.inst + TP_INST_MODEL) != want) {
        cr.on = 0;
        cr_nref = 0;
        tp_att_forget();
        tp_spin_cancel();
        tp_note(3000, "Crash: the game reset Jim - press F11 to swap again");
        tp_log(TPL_CHAR, "game reset Jim (death or level change); swap cleared");
        return;
    }
    tp_att_scan();
    tp_att_update(tp_spin_active());
    if (tp_research_on()) {                                            /* which slot plays, and whose data it is */
        static unsigned last_slot = 0xFFFFu;
        const unsigned slot = tp_r8(TP_ANIM_SLOT);
        if (slot != last_slot) {
            const uint32_t rec = slot < cr.nslots ? tp_r32(cr.table + 4u * slot) : 0u;
            tp_log(TPL_CHAR, "now slot %u -> %08X (%s)", slot, rec, tp_char_owns(rec) ? "Crash" : "NOT Crash: Jim's data or empty");
            last_slot = slot;
        }
    }
}

/* ------------------------------------------------------------------------ 5. keys --
 * F11: in a race, the rider; otherwise swap Crash in or out (Shift: force the blob).
 * F7: put Jim back, forget the loaded files, and swap in again next frame with the files
 * read fresh from disk. Both only while a level runs; F11 while one loads is remembered. */

/* From the moment the level's slot or its data changes until the game's own steps count on, its memory is being laid out.
 * A swap in between followed the allocator's marks, which stood where Jim's buffer was about to be, and the game stopped
 * with "TRIED TO SET TOP OF HEAP OUT OF RANGE" (F11 in the black before a loading screen, 2026-12-30). */
#define LV_STILL 8u                                                    /* VBlanks without a step: nothing in play is that slow */
static int lv_wait = 2;                                                /* 0 the level runs, 1 it is being left, 2 another one comes */
static unsigned lv_still;                                              /* VBlanks since the game's last step */
static int tp_char_level_runs(void) {
    static uint32_t tick_last, slot_last;
    static unsigned loads;
    const uint32_t tick = tp_r32(TP_GAME_TICK), slot = tp_r32(TP_LEVEL_CUR), ran = tick - tick_last;
    tick_last = tick;
    lv_still = ran ? 0u : lv_still + 1u;
    if (slot != slot_last || tp_watch_loads() != loads) { slot_last = slot; loads = tp_watch_loads(); lv_wait = 2; }
    else if (tp_r32(TP_EXIT_TYPE)) { if (!lv_wait) lv_wait = 1; }      /* also the same level once more: its number never changes */
    else if (ran && ran < 64u) lv_wait = 0;
    return !lv_wait && lv_still < LV_STILL;
}
/* While it fades out its steps go on, and he stays Crash to the end. The game clears the type when it lets go of the level. */
static int tp_char_level_fades(void) { return lv_wait == 1 && tp_r32(TP_EXIT_TYPE) && lv_still < LV_STILL; }

static void tp_char_toggle(int force) {
    if (!cr.on && tp_ride_available()) { tp_ride_toggle(); return; }
    if (cr.on) tp_char_restore();
    else (void)tp_char_swap_in(force);
}

static void tp_char_run(void) {
    static tp_edge f11, f7;
    static int reload_pending = 0;
    const int runs = tp_char_level_runs();
    if (runs || tp_char_level_fades()) { tp_char_watch(); tp_spin_frame(); tp_ride_frame(); }
    if (reload_pending && runs) {
        reload_pending = 0;
        tp_log(TPL_CHAR, "F7 reload");
        tp_char_toggle(0);
        return;
    }
    if (tp_key_pressed(TP_KEY_F7, &f7) && runs) {
        if (cr.on) tp_char_restore();
        tp_ride_forget();
        tp_char_unload();
        reload_pending = 1;
        return;
    }
    if (tp_key_pressed(TP_KEY_F11, &f11)) { cr_wish = !cr_wish; cr_wish_force = tp_shift_held(); }
    if (cr_wish && runs) { cr_wish = 0; tp_char_toggle(cr_wish_force); }
}

void tp_char_frame(void) { tp_char_run(); tp_mem_notes_keep(); }

/* Notes out of a damaged file must not lead anywhere outside our tables. */
static int tp_char_sane(void) {
    return cr.nslots <= TP_CR_MAX_SLOTS && cr_nref <= TP_CR_MAX_REFS && cr.nvbuf <= 0xFFFFu && cr.nv <= cr.nvbuf
        && tp_spin_sane() && tp_att_sane() && tp_ride_sane();
}

/* Before the notes (0.2.0 and older) F11 went by what was loaded and swapped in before the state came: Jim's own data over the
 * wrong Jim, or a Crash whose memory the state had emptied. */
void tp_char_state_loaded(void) {
    cr_wish = 0;                                                       /* pressed in another place */
    lv_wait = 2;                                                       /* the state may be from the middle of a load */
    if (!tp_mem_notes_load() || !tp_char_sane()) {               /* made before our first frame: nothing of his is in it */
        tp_char_unload();
        cr_nref = 0;
        tp_spin_none(); tp_att_begin(); tp_ride_none();
    }
    tp_log(TPL_CHAR, "save state loaded: %s", cr.on ? "Crash is in" : tp_ride_on() ? "Crash is riding" : "Jim");
}
