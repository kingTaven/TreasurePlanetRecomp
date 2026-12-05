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
 * The near-camera queues hold 4096 entries each once game.toml's "queue-*" patches move them to free
 * RAM above the heap (TP_NEAR_QUEUE_BIG). Unpatched, the game keeps its own (TP_NEAR_QUEUE: 256
 * entries, unchecked); the counter reads whichever is in use.
 * The renderer's near-camera queues are counted too (TP_NEAR_QUEUE: 256 entries, unchecked), each
 * level's peak logged with its render peak and both shown in Debug Info, since a level that fills
 * the near queue draws shards. The count is taken at the vblank, not in step with the renderer, so
 * one reading can be part of a frame; the peaks show what a level asks of it.
 *
 * The vblank this runs in is not in step with the game: twice, leaving a level for the title, a
 * base moved after the game's swap had read the old one, so the frame drew in the game's buffer
 * while its base said ours, and the game stopped on a "negative" size (RENDERSPACE OVERFLOW,
 * -6519856 bytes). The title swaps every vblank and draws at most about 100 KB, so on the title
 * nothing moves: it keeps whatever buffers it has. And when the game has swapped onto the buffer
 * just moved, its old base goes back at once. (The full fix is to move bases inside the game's
 * frame, from a hook the framework runs on the game's own thread.) */
#include "tp_render.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_watch.h"
#include "mod_plugins.h"
#include <stdio.h>
#include <stdlib.h>

static uint32_t rs_buf[2];               /* struct A's and B's buffers in the aperture, 0 = none */
static int rs_on, rs_announced;
static uint32_t rs_used, rs_peak, rs_limit, rs_slot = 0xFFFFFFFFu;   /* rs_limit: the most this visit */
static uint32_t rq_near, rq_clip, rq_near_peak, rq_clip_peak;   /* the near-camera queues (above) */
static uint32_t rq_cap = TP_QUEUE_SIZE;                           /* the size of the queues in use */

static uint32_t tp_render_queue(uint32_t base, uint32_t most) {      /* entries up to the zero word */
    uint32_t n = 0;
    while (n < most && tp_r32(base + TP_QUEUE_ENTRY * n) != 0u) ++n;
    return n;
}

void tp_render_activate(void) {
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
                   rq_near_peak, rq_cap, rq_near_peak >= rq_cap ? " (FULL: shards)" : "", rq_clip_peak);
        }
        rs_slot = slot;
        rs_peak = rs_limit = rq_near_peak = rq_clip_peak = 0;
    }
    if (tp_r32(TP_RENDER_LIMIT) > rs_limit) rs_limit = tp_r32(TP_RENDER_LIMIT);
    if (rq_cap == TP_QUEUE_SIZE && tp_r32(TP_NEAR_QUEUE_BIG)) {
        rq_cap = TP_QUEUE_BIG;                                  /* the patched renderer queues there */
        tp_log(TPL_MEM, "near-camera queues: %u entries each at %08X and %08X (game.toml's queue patches)",
               TP_QUEUE_BIG, TP_NEAR_QUEUE_BIG, TP_CLIP_QUEUE_BIG);
    }
    if (rq_cap == TP_QUEUE_BIG) {
        rq_near = tp_render_queue(TP_NEAR_QUEUE_BIG, TP_QUEUE_BIG);
        rq_clip = tp_render_queue(TP_CLIP_QUEUE_BIG, TP_QUEUE_BIG);
    } else {
        rq_near = tp_render_queue(TP_NEAR_QUEUE, 2u * TP_QUEUE_SIZE);
        rq_clip = tp_render_queue(TP_CLIP_QUEUE, TP_QUEUE_SIZE);
    }
    if (rq_near > rq_near_peak) rq_near_peak = rq_near;
    if (rq_clip > rq_clip_peak) rq_clip_peak = rq_clip;
    rs_used = tp_r32(TP_GP + TP_GP_RENDER_USED);             /* the game's own count, last render function */
    if (rs_used <= tp_r32(TP_RENDER_LIMIT) && rs_used > rs_peak) rs_peak = rs_used;
}

void tp_render_frame(void) {
    tp_render_measure();
    if (!rs_buf[0]) return;
    const uint32_t A = tp_r32(TP_GP + TP_GP_RENDER_A), B = tp_r32(TP_GP + TP_GP_RENDER_B);
    const uint32_t cur = tp_r32(TP_GP + TP_GP_RENDER_CUR);
    if (!tp_is_ram(A) || !tp_is_ram(B) || A == B || (cur != A && cur != B)) { rs_on = 0; return; }   /* not set up */
    if (tp_r32(TP_LEVEL_CUR) == TP_SLOT_TITLE) {                  /* the title: nothing moves (above) */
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
    if (rq_near >= rq_cap) snprintf(now, sizeof now, "FULL");
    else snprintf(now, sizeof now, "%u", rq_near);
    snprintf(out, cap, "Near %s/%u (peak %u)  Clip %u (peak %u)", now, rq_cap, rq_near_peak, rq_clip, rq_clip_peak);
}

void tp_render_summary(char *out, size_t cap) {
    snprintf(out, cap, "Render %uK of %uK, peak %uK%s", (rs_used + 1023u) / 1024u, tp_r32(TP_RENDER_LIMIT) / 1024u,
             (rs_peak + 1023u) / 1024u, rs_on ? "" : " (game's)");
}
