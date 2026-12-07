/* tp_render.c - a larger render space, always on.
 *
 * The game builds each frame's primitives in one of two buffers (its "renderspace"), each
 * TP_RENDER_STOCK bytes, at the top of the 2 MB of RAM. Two render structs describe them
 * (TP_GP + TP_GP_RENDER_A / _B, the buffer base at TP_RB_BASE); TP_GP_RENDER_CUR is the one
 * being built and TP_GP_RENDER_ALLOC its bump pointer. After each render function the game
 * adds up what the frame used (bump pointer - base) and stops with its render-overflow
 * report (tp_crash.c) past TP_RENDER_LIMIT. Primitives are written without bounds checks;
 * only those totals are checked.
 *
 * The runtime's GPU DMA aperture holds memory that both the recompiled code and the GPU's
 * 24-bit linked-list tags reach (psx_mod_alloc_gpu_dma_memory, "for enhanced primitive
 * arenas"), so the two buffers move there, TP_RENDER_SPACE bytes each. The game itself
 * changes the same three values: its render setup (MAXIMIZE RENDERSPACE) and its level
 * teardown rewrite both bases and the limit, and its buffer swap loads the bump pointer
 * from the next struct's base.
 *
 * So every vblank, the struct NOT being built gets its new buffer (the game's swap then
 * moves onto it by itself), and the limit rises only when both are ours: a frame is never
 * checked against more than the buffer it is in. Whatever the game rewrites (teardown,
 * maximize) comes back the same way over the next frames. Without the aperture nothing
 * changes, and neither does it when the environment variable TP_STOCK_RENDER is set (for
 * diagnosing). Each level's peak goes in the log when it is left, for tuning custom levels,
 * with the most render space the level had (by then the game's teardown has put its own back).
 *
 * The renderer's near-camera queues are counted too (TP_NEAR_QUEUE: 256 entries, unchecked), each
 * level's peak logged with its render peak and both shown in Debug Info, since a level that fills
 * the near queue draws shards. The count is taken at the vblank, not in step with the renderer, so
 * one reading can be part of a frame; the peaks show what a level asks of it. The queues stay where
 * the game keeps them: moved to 0x801D0000 for custom levels (game.toml patches, removed 2026-12-06)
 * they sat in the game's own render space, which the title uses after a level, and the triangles
 * drawn there overwrote them: the quit-to-main-menu crash (fixed in 0.1.2).
 *
 * The renderer's big-polygon list lives here instead (tp_game.h, TP_BIGPOLY_LIST; game.toml's bigpoly-*
 * patches point the renderer at it): the aperture's first allocation, so its address is fixed, made
 * before anything else asks for aperture memory. If it can't be placed there the game is stopped with a
 * message, as the patched renderer would write over the kernel. How full it gets is measured from
 * memory, not sampled: each batch fills it from the first entry without gaps, entries are never
 * cleared and the allocation starts zeroed, so the furthest entry in use is the most any batch has
 * listed since the game started. Each level's exit logs it. Two alarms, each logged once: anything
 * written into the guard after the list, and any change to the split pass's constant tables after the
 * game's own list (TP_SPLIT_TABLES), copied when the first level starts: whatever overran them, the
 * game would draw garbage from then on.
 *
 * The vblank this runs in is not in step with the game's frame, but this hook runs on the game's
 * own thread, between two of its steps (gpu_vblank_tick, from the framework's interrupt check or a
 * GPUSTAT poll), and only frame_flip (0x8001A194) loads the bump pointer from a base, setting the
 * current struct first: a move of the idle struct can't land between the two.
 *
 * Two levels put the game's own layout back when they start: the title's and the credits'
 * level_start_fn (FRONTEND 0x800E0C54, CREDITS 0x800D9504) set B's base to A's + 117760 and the
 * limit to 117760, whichever struct is being built. If that is B, already moved here, its bump
 * pointer is still in our buffer while its base now says A's, and the frame's size comes out wrong:
 * in the credits on the software renderer, "RENDERSPACE OVERFLOW 930816 bytes" (the bump pointer
 * at B's buffer, the base at A's + 117760: exactly that difference, crash memory of 2026-12-06).
 * Leaving a level for the title the game twice stopped on a "negative" size (-6519856 bytes) the
 * same way, before the title was left alone. So in both nothing moves: they keep whatever buffers
 * they have, and the game's own sums stay right. Neither needs more than the stock space: the
 * title draws at most about 100 KB, and the credits set the stock limit themselves. The check after a move below (the game swapped onto the moved
 * buffer meanwhile) can only fire if the framework ever runs vblank hooks on another thread; the
 * test drives it that way. */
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
static uint32_t rq_near, rq_clip, rq_near_peak, rq_clip_peak;   /* the near-camera queues (above) */
static int bp_placed, bp_overflow, bp_split_copied, bp_split_damaged;   /* the big-polygon list (above) */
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

/* Each batch lists from the first entry on without gaps, so anything in use past bp_most joins on at it:
 * only the new part is read. */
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
        if (tp_r32(TP_GP + TP_GP_RENDER_CUR) == idle) {          /* the game swapped onto it meanwhile */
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
