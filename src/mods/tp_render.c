/* tp_render.c - a larger render space, always on.
 *
 * The game draws each frame into one of two buffers (TP_RENDER_STOCK bytes each) and stops with its
 * render-overflow report past TP_RENDER_LIMIT. Every vblank the buffer not being built moves to the GPU
 * DMA aperture (TP_RENDER_SPACE bytes; the game's swap moves onto it). The limit rises only when both
 * buffers are moved: a frame is never checked against more than the buffer it is in. The title and
 * credits reset the layout when they start (FRONTEND 0x800E0C54, CREDITS 0x800D9504), so nothing is
 * moved there. TP_STOCK_RENDER keeps the stock buffers. This runs on the game's thread, so a move can't
 * land inside the swap (frame_flip 0x8001A194).
 *
 * The big-polygon list (TP_BIGPOLY_LIST) is the aperture's first allocation: game.toml's bigpoly-*
 * patches need that address, so the game stops if it lands elsewhere. Each level's peaks are logged
 * when it is left. */
#include "tp_render.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_watch.h"
#include "mod_plugins.h"
#include <stdio.h>
#include <stdlib.h>

#define SPLIT_WORDS ((TP_SPLIT_TABLES_END - TP_SPLIT_TABLES) / 4u)

static uint32_t rs_buf[2];               /* struct A's and B's buffers in the aperture, 0 = none */
static int rs_on, rs_announced;
static uint32_t rs_used, rs_peak, rs_limit, rs_slot = 0xFFFFFFFFu;   /* rs_limit: the most this visit */
static uint32_t rq_near, rq_clip, rq_near_peak, rq_clip_peak;   /* the near-camera queues (TP_NEAR_QUEUE) */
static int bp_placed, bp_overflow, bp_split_copied, bp_split_damaged;   /* the big-polygon list */
static uint32_t bp_most;                 /* the furthest entry in use: the most any batch has listed */
static uint32_t bp_split[SPLIT_WORDS];   /* the split tables as the first level found them */

static uint32_t tp_render_queue(uint32_t base, uint32_t most) {      /* entries up to the zero word */
    uint32_t n = 0;
    while (n < most && tp_r32(base + TP_QUEUE_ENTRY * n) != 0u) ++n;
    return n;
}

static void tp_render_place_bigpoly(void) {
    if (bp_placed) return;
    const uint32_t a = psx_mod_alloc_gpu_dma_memory(TP_BIGPOLY_BYTES, 4096u);
    if (a != TP_BIGPOLY_LIST) {
        tp_log(TPL_MEM, "BIG-POLYGON LIST MISPLACED at %08X, game.toml's bigpoly-* patches need %08X: stopping, "
               "the renderer would write over the kernel", a, TP_BIGPOLY_LIST);
        tp_request_quit();
        return;
    }
    bp_placed = 1;
    tp_log(TPL_MEM, "big-polygon list at %08X, %u entries (the game's own: 256)", TP_BIGPOLY_LIST, TP_BIGPOLY_SIZE);
}

/* Each batch fills the list from its first entry without gaps; the list starts zeroed and is never
 * cleared, so the furthest entry in use is the most any batch has listed. Only the part past bp_most
 * is read. */
static void tp_render_measure_bigpoly(void) {
    if (!bp_placed) return;
    while (bp_most < TP_BIGPOLY_SIZE && tp_r32(TP_BIGPOLY_LIST + TP_BIGPOLY_ENTRY * bp_most) != 0u) ++bp_most;
    const int past = tp_r32(TP_BIGPOLY_LIST + TP_BIGPOLY_SIZE * TP_BIGPOLY_ENTRY) != 0u;
    if ((past || bp_most >= TP_BIGPOLY_SIZE) && !bp_overflow) {
        char lvl[48];
        bp_overflow = 1;
        tp_log(TPL_MEM, "BIG-POLYGON LIST OVERFLOW in %s: %u entries used%s", tp_level_label(tp_r32(TP_LEVEL_CUR), lvl, sizeof lvl),
               bp_most, past ? ", the guard written" : "");
    }
}

/* The split tables are part of the game's code file: copied once the first level is in play (the code
 * loaded long before), then checked against that copy. */
static void tp_render_check_split(uint32_t slot) {
    if (bp_split_damaged || slot == TP_SLOT_TITLE || slot > 24u || tp_r32(TP_GAME_STATE) != TP_STATE_PLAY) return;
    if (!bp_split_copied) {
        for (uint32_t k = 0; k < SPLIT_WORDS; ++k) bp_split[k] = tp_r32(TP_SPLIT_TABLES + 4u * k);
        bp_split_copied = 1;
        return;
    }
    for (uint32_t k = 0; k < SPLIT_WORDS; ++k)
        if (tp_r32(TP_SPLIT_TABLES + 4u * k) != bp_split[k]) {
            char lvl[48];
            bp_split_damaged = 1;
            tp_log(TPL_MEM, "SPLIT TABLES DAMAGED in %s: %08X was %08X, now %08X (big polygons will draw as garbage)",
                   tp_level_label(slot, lvl, sizeof lvl), TP_SPLIT_TABLES + 4u * k, bp_split[k], tp_r32(TP_SPLIT_TABLES + 4u * k));
            return;
        }
}

void tp_render_activate(void) {
    tp_render_place_bigpoly();                               /* first: its address is fixed */
    if (rs_buf[0]) return;
    if (getenv("TP_STOCK_RENDER")) {                         /* the escape hatch, for diagnosing */
        tp_log(TPL_MEM, "TP_STOCK_RENDER is set: the game's own render space stays (%u bytes a frame)", TP_RENDER_STOCK);
        return;
    }
    const uint32_t a = psx_mod_alloc_gpu_dma_memory(2u * TP_RENDER_SPACE, 64u);
    if (!a) {
        tp_log(TPL_MEM, "no GPU DMA memory: the game's own render space stays (%u bytes a frame)", TP_RENDER_STOCK);
        return;
    }
    rs_buf[0] = a;
    rs_buf[1] = a + TP_RENDER_SPACE;
    tp_log(TPL_MEM, "render space: %u KB a frame (the game's own: %u KB), buffers at %08X and %08X",
           TP_RENDER_SPACE / 1024u, TP_RENDER_STOCK / 1024u, rs_buf[0], rs_buf[1]);
}

int tp_render_active(void) { return rs_on; }

static void tp_render_measure(void) {
    const uint32_t slot = tp_r32(TP_LEVEL_CUR);
    if (slot != rs_slot) {                                   /* a level left: its peak, for tuning */
        if (rs_peak && rs_slot != 0xFFFFFFFFu) {
            char lvl[48];
            tp_log(TPL_MEM, "%s drew at most %u KB a frame (render space %u KB)",
                   tp_level_label(rs_slot, lvl, sizeof lvl), (rs_peak + 1023u) / 1024u, rs_limit / 1024u);
        }
        if ((rq_near_peak || rq_clip_peak) && rs_slot != 0xFFFFFFFFu) {
            char lvl[48];
            tp_log(TPL_MEM, "%s: near-camera queue at most %u of %u%s, clip queue %u", tp_level_label(rs_slot, lvl, sizeof lvl),
                   rq_near_peak, TP_QUEUE_SIZE, rq_near_peak >= TP_QUEUE_SIZE ? " (FULL: shards)" : "", rq_clip_peak);
        }
        if (bp_placed && rs_slot != 0xFFFFFFFFu) {
            char lvl[48];
            tp_log(TPL_MEM, "%s left: big-polygon list at most %u of %u since the game started (the game's own: 256)",
                   tp_level_label(rs_slot, lvl, sizeof lvl), bp_most, TP_BIGPOLY_SIZE);
        }
        rs_slot = slot;
        rs_peak = rs_limit = rq_near_peak = rq_clip_peak = 0;
    }
    if (tp_r32(TP_RENDER_LIMIT) > rs_limit) rs_limit = tp_r32(TP_RENDER_LIMIT);
    rq_near = tp_render_queue(TP_NEAR_QUEUE, 2u * TP_QUEUE_SIZE);   /* a full near queue runs into the clip queue */
    rq_clip = tp_render_queue(TP_CLIP_QUEUE, TP_QUEUE_SIZE);
    if (rq_near > rq_near_peak) rq_near_peak = rq_near;
    if (rq_clip > rq_clip_peak) rq_clip_peak = rq_clip;
    tp_render_measure_bigpoly();
    tp_render_check_split(slot);
    rs_used = tp_r32(TP_GP + TP_GP_RENDER_USED);             /* the game's own count, last render function */
    if (rs_used <= tp_r32(TP_RENDER_LIMIT) && rs_used > rs_peak) rs_peak = rs_used;
}

void tp_render_frame(void) {
    tp_render_measure();
    if (!rs_buf[0]) return;
    const uint32_t A = tp_r32(TP_GP + TP_GP_RENDER_A), B = tp_r32(TP_GP + TP_GP_RENDER_B);
    const uint32_t cur = tp_r32(TP_GP + TP_GP_RENDER_CUR);
    if (!tp_is_ram(A) || !tp_is_ram(B) || A == B || (cur != A && cur != B)) { rs_on = 0; return; }   /* not set up */
    const uint32_t slot = tp_r32(TP_LEVEL_CUR);
    if (slot == TP_SLOT_TITLE || slot == TP_SLOT_CREDITS) {      /* they reset the layout: nothing moves (above) */
        rs_on = tp_r32(A + TP_RB_BASE) == rs_buf[0] && tp_r32(B + TP_RB_BASE) == rs_buf[1];
        return;
    }
    const uint32_t idle = cur == A ? B : A, buf = cur == A ? rs_buf[1] : rs_buf[0];
    const uint32_t old = tp_r32(idle + TP_RB_BASE);
    if (old != buf) {
        tp_w32(idle + TP_RB_BASE, buf);                          /* the swap moves onto it */
        if (tp_r32(TP_GP + TP_GP_RENDER_CUR) == idle) {          /* the game swapped onto it meanwhile (another thread) */
            const uint32_t alloc = tp_r32(TP_GP + TP_GP_RENDER_ALLOC);
            if (alloc - buf >= TP_RENDER_SPACE && alloc - old < TP_RENDER_SPACE) {   /* from the old base */
                tp_w32(idle + TP_RB_BASE, old);
                rs_on = 0;
                return;
            }
        }
    }
    const int ours = tp_r32(A + TP_RB_BASE) == rs_buf[0] && tp_r32(B + TP_RB_BASE) == rs_buf[1];
    if (ours && tp_r32(TP_RENDER_LIMIT) != TP_RENDER_SPACE) tp_w32(TP_RENDER_LIMIT, TP_RENDER_SPACE);
    rs_on = ours;
    if (rs_on && !rs_announced) {
        rs_announced = 1;
        tp_log(TPL_MEM, "render space in use: frames may draw %u KB", TP_RENDER_SPACE / 1024u);
    }
}

void tp_render_queues(char *out, size_t cap) {
    char now[16];
    if (rq_near >= TP_QUEUE_SIZE) snprintf(now, sizeof now, "FULL");
    else snprintf(now, sizeof now, "%u", rq_near);
    char big[32];
    if (bp_placed) snprintf(big, sizeof big, "  Big %u%s", bp_most, bp_overflow || bp_split_damaged ? " BAD" : "");
    else snprintf(big, sizeof big, "  Big not placed");
    snprintf(out, cap, "Near %s/%u (peak %u)  Clip %u (peak %u)%s", now, TP_QUEUE_SIZE, rq_near_peak, rq_clip, rq_clip_peak, big);
}

void tp_render_summary(char *out, size_t cap) {
    snprintf(out, cap, "Render %uK of %uK, peak %uK%s", (rs_used + 1023u) / 1024u, tp_r32(TP_RENDER_LIMIT) / 1024u,
             (rs_peak + 1023u) / 1024u, rs_on ? "" : " (game's)");
}
