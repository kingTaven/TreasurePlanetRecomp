/* tp_spin.c - Crash's spin.
 *
 * Triangle is only READ, never changed, so talking to people and cancelling prompts
 * work exactly as for Jim. A press starts a spin only if the game is in normal play
 * (state 448) with Crash in a ground animation (the blob lists them: idle, fidget,
 * walk, run), and still is two ticks later - a conversation switches to state 465
 * within one tick, and a prompt is already state 34 when you press.
 *
 * While he spins:
 *   - his instance draws the spin model (Crash 1's own, full detail) with its own
 *     vertex count, and every frame the spin pose for the current game tick is
 *     written into his vertex buffer;
 *   - the ground slots point at "hold" records (no movement, so the game's own
 *     decoding changes nothing);
 *   - his weapons stay hidden;
 *   - everything within reach gets the game's hit bits once (see tp_spin_hits).
 * It ends after the blob's tick count, or early when he leaves the ground animations
 * or normal play. The spin's stripe textures and palettes live in free VRAM under the
 * screen buffers; the frame hook writes them through the GPU port once Crash is in,
 * and again at each spin start in case anything cleared them.
 *
 * Spin block in the blob (version 4+, header word 11 -> "SPIN"):
 *   +4 model, +8 frames (s16 x,y,z,pad per vertex), +12 frame count, +16 ticks,
 *   +20 n, then n x {slot, hold record}; version 5 adds the vertex count and up to
 *   4 VRAM images {x | y << 16, w | h << 16, pixels}. */
#include "tp_spin.h"
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include <math.h>

const tp_action tp_spin_action = {
    "spin",
    TP_BTN_TRIANGLE,
    2,
    /* everything a sword swing, strong swing, jump attack or plasma shot can hurt or break */
    TP_HIT_PROJECTILE | TP_HIT_SWORD | TP_HIT_JUMP_ATTACK | TP_HIT_STRONG,
    330,
};

#define TP_SPIN_MAGIC    0x4E495053u      /* "SPIN" */
#define TP_SPIN_SLOTS    16u
#define TP_SPIN_IMAGES   4u
#define TP_SPIN_MAX_HITS 64u

static struct {
    /* from the blob */
    uint32_t model, frames, nframes, ticks, nv;
    uint32_t nslots, slot[TP_SPIN_SLOTS], hold[TP_SPIN_SLOTS];
    uint32_t nimg, img_xy[TP_SPIN_IMAGES], img_wh[TP_SPIN_IMAGES], img_px[TP_SPIN_IMAGES];
    /* playing */
    int on, pending;
    uint32_t t0, pend_t, saved[TP_SPIN_SLOTS];
    unsigned prev_button;
    uint32_t hit[TP_SPIN_MAX_HITS], nhit;
    /* VRAM */
    int upload_req, vram_ok;
} sp;

uint32_t tp_spin_model(void) { return sp.model; }
int tp_spin_active(void) { return sp.on; }

void tp_spin_forget(void) {
    sp.model = 0; sp.nslots = 0; sp.nimg = 0; sp.on = 0; sp.pending = 0; sp.vram_ok = 0; sp.upload_req = 0;
}

void tp_spin_parse(uint32_t base, uint32_t bytes, uint32_t block_off, uint32_t nvbuf, uint32_t version) {
    tp_spin_forget();
    if (version < 4u || !block_off || block_off + 24u > bytes || tp_r32(base + block_off) != TP_SPIN_MAGIC) return;
    const uint32_t e = base + block_off;
    sp.model = tp_r32(e + 4u);  sp.frames = tp_r32(e + 8u);
    sp.nframes = tp_r32(e + 12u); sp.ticks = tp_r32(e + 16u);
    sp.nslots = tp_r32(e + 20u);
    if (sp.nslots > TP_SPIN_SLOTS) sp.nslots = TP_SPIN_SLOTS;
    for (uint32_t i = 0; i < sp.nslots; ++i) {
        sp.slot[i] = tp_r32(e + 24u + 8u * i);
        sp.hold[i] = tp_r32(e + 28u + 8u * i);
    }
    const uint32_t q = e + 24u + 8u * sp.nslots;           /* version 5: vertex count and VRAM images */
    if (version >= 5u && q + 8u <= base + bytes) {
        sp.nv = tp_r32(q);
        sp.nimg = tp_r32(q + 4u);
        if (sp.nimg > TP_SPIN_IMAGES) sp.nimg = TP_SPIN_IMAGES;
        for (uint32_t i = 0; i < sp.nimg; ++i) {
            sp.img_xy[i] = tp_r32(q + 8u + 12u * i);
            sp.img_wh[i] = tp_r32(q + 12u + 12u * i);
            sp.img_px[i] = tp_r32(q + 16u + 12u * i);
        }
    }
    if (sp.nv > nvbuf || !sp.nframes || sp.model < base || sp.model >= base + bytes) {
        tp_log(TPL_SPIN, "spin block unusable (%u vertices, buffer %u, %u frames) - no spin", sp.nv, nvbuf, sp.nframes);
        sp.model = 0;
        return;
    }
    tp_log(TPL_CHAR, "spin model %08X, %u frames, %u ticks, %u ground slots", sp.model, sp.nframes, sp.ticks, sp.nslots);
}

int tp_spin_is_ground_slot(unsigned slot) {
    for (uint32_t i = 0; i < sp.nslots; ++i) if (sp.slot[i] == slot) return 1;
    return 0;
}

static uint32_t tp_spin_nverts(void) { return sp.nv ? sp.nv : tp_char()->nv; }

static void tp_spin_write_frame(uint32_t f) {        /* spin frame f (s16 x, y, z, pad) -> his buffer */
    const uint32_t nv = tp_spin_nverts(), src = sp.frames + f * nv * 8u, buf = tp_char()->buf;
    for (uint32_t v = 0; v < nv; ++v) {
        tp_w32(buf + 8u * v, tp_r32(src + 8u * v));
        tp_w16(buf + 8u * v + 4u, tp_r16(src + 8u * v + 4u));
    }
}

/* The hits: the spin sets the game's own hit bits (tp_game.h, ENTITIES) on every enemy
 * and breakable within reach, once per spin; the targets' own code then does whatever a
 * sword swing or plasma shot would do to them. Reach is measured from his centre (his
 * position + 60 up, where Jim's sword sphere sits) to the target's edge. */
static void tp_spin_hits(void) {
    const tp_action *a = &tp_spin_action;
    const int cx = tp_s16(TP_PLAYER_POS), cy = tp_s16(TP_PLAYER_POS + 2u), cz = tp_s16(TP_PLAYER_POS + 4u) + TP_SWORD_CENTRE_UP;
    static const uint32_t heads[2] = { TP_ENTITY_HEAD, TP_BREAKABLE_HEAD };
    for (unsigned l = 0; l < 2u; ++l) {
        uint32_t guard = 0;
        for (uint32_t p = tp_r32(heads[l]); tp_is_ram(p) && guard < 512u; p = tp_r32(p + TP_ENT_NEXT), ++guard) {
            if (p == TP_PLAYER) continue;
            if (l == 0u && (!tp_r32(p + TP_ENT_BRAIN) || (int8_t)tp_r8(p + TP_ENT_DYING) != 0)) continue;   /* inactive, or dying */
            uint32_t k = 0;
            while (k < sp.nhit && sp.hit[k] != p) ++k;
            if (k < sp.nhit) continue;                                          /* once per spin */
            const int64_t dx = tp_s16(p + TP_ENT_POS) - cx, dy = tp_s16(p + TP_ENT_POS + 2u) - cy,
                          dz = tp_s16(p + TP_ENT_POS + 4u) - cz;
            const int64_t r = a->hit_reach + (int64_t)tp_r16(p + TP_ENT_RADIUS);
            if (dx * dx + dy * dy + dz * dz > r * r) continue;
            tp_w16(p + TP_ENT_FLAGS, (uint16_t)(tp_r16(p + TP_ENT_FLAGS) | a->hit_bits));
            if (sp.nhit < TP_SPIN_MAX_HITS) sp.hit[sp.nhit++] = p;
            tp_log(TPL_SPIN, "spin hits %s %08X (%d away)", l ? "breakable" : "enemy", p,
                   (int)sqrt((double)(dx * dx + dy * dy + dz * dz)));
        }
    }
}

static void tp_spin_start(uint32_t tick) {
    const tp_char_state *c = tp_char();
    for (uint32_t i = 0; i < sp.nslots; ++i) {
        sp.saved[i] = tp_r32(c->table + 4u * sp.slot[i]);
        tp_w32(c->table + 4u * sp.slot[i], sp.hold[i]);
    }
    tp_w16(c->inst + TP_INST_NV, (uint16_t)tp_spin_nverts());
    tp_w32(c->inst + TP_INST_MODEL, sp.model);
    tp_spin_write_frame(0);
    sp.upload_req = 1;                                           /* refresh the textures */
    sp.on = 1;
    sp.t0 = tick;
    sp.nhit = 0;
    tp_log(TPL_SPIN, "spin starts (tick %u, slot %u)", tick, tp_r8(TP_ANIM_SLOT));
}

void tp_spin_cancel(void) { sp.on = 0; sp.pending = 0; }

void tp_spin_stop(void) {
    sp.pending = 0;
    if (!sp.on) return;
    sp.on = 0;
    const tp_char_state *c = tp_char();
    if (tp_r32(TP_ANIM_INST) != c->inst) return;                 /* the game rebuilt Jim meanwhile */
    for (uint32_t i = 0; i < sp.nslots; ++i)
        if (tp_r32(c->table + 4u * sp.slot[i]) == sp.hold[i])
            tp_w32(c->table + 4u * sp.slot[i], sp.saved[i]);
    tp_w16(c->inst + TP_INST_NV, (uint16_t)c->nv);
    tp_w32(c->inst + TP_INST_MODEL, c->model);
    const unsigned slot = tp_r8(TP_ANIM_SLOT);
    const uint32_t rec = slot < c->nslots ? tp_r32(c->table + 4u * slot) : 0u;
    if (tp_char_owns(rec)) tp_char_write_key(rec);               /* his own pose back at once, */
    tp_w8(TP_ANIM_FRAME2, 0u);                                   /* and the game restarts on a keyframe */
    tp_log(TPL_SPIN, "spin ends (slot %u, %u hit)", slot, sp.nhit);
}

void tp_spin_frame(void) {
    if (!sp.model || !tp_char()->on) { sp.prev_button = 1; return; }   /* 1: a press from before never counts */
    if (!sp.vram_ok) sp.upload_req = 1;                          /* first time in: textures into VRAM */
    const unsigned held = (tp_r16(TP_PAD_RAW) & tp_spin_action.button) ? 0u : 1u;   /* active-low */
    const int edge = held && !sp.prev_button;
    sp.prev_button = held;
    const uint32_t tick = tp_r32(TP_GAME_TICK);
    const int play = tp_r32(TP_GAME_STATE) == TP_STATE_PLAY;
    const unsigned slot = tp_r8(TP_ANIM_SLOT);
    if (sp.on) {
        const uint32_t el = tick - sp.t0;
        if (el >= sp.ticks || !play || !tp_spin_is_ground_slot(slot)) { tp_spin_stop(); return; }
        tp_spin_hits();
        tp_spin_write_frame(el % sp.nframes);
        return;
    }
    if (sp.pending) {
        if (!play || !tp_spin_is_ground_slot(slot)) { sp.pending = 0; return; }   /* a conversation or prompt took it */
        if (tick - sp.pend_t >= tp_spin_action.delay_ticks) { sp.pending = 0; tp_spin_start(tick); }
        return;
    }
    if (edge && play && tp_spin_is_ground_slot(slot)) { sp.pending = 1; sp.pend_t = tick; }
}

/* From the frame hook: copy the spin's VRAM images (stripe textures, palettes) into
 * video memory with GP0 "copy CPU to VRAM" transfers through the GPU data port. */
void tp_spin_vram_service(void) {
    if (!sp.upload_req || !sp.model) return;
    sp.upload_req = 0;
    for (uint32_t i = 0; i < sp.nimg; ++i) {
        const uint32_t x = sp.img_xy[i] & 0xFFFFu, y = sp.img_xy[i] >> 16;
        const uint32_t w = sp.img_wh[i] & 0xFFFFu, h = sp.img_wh[i] >> 16;
        tp_w32(TP_GPU_GP0, TP_GP0_COPY_TO_VRAM);
        tp_w32(TP_GPU_GP0, (y << 16) | x);
        tp_w32(TP_GPU_GP0, (h << 16) | w);
        for (uint32_t k = 0; k < (w * h + 1u) / 2u; ++k) tp_w32(TP_GPU_GP0, tp_r32(sp.img_px[i] + 4u * k));
    }
    if (!sp.vram_ok) tp_log(TPL_SPIN, "spin textures written to VRAM (%u images)", sp.nimg);
    sp.vram_ok = 1;
}
