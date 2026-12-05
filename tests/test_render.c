/* test_render.c - the larger render space (tp_render.c). The two buffers move into the GPU
 * DMA aperture one at a time - only the struct not being built - and the limit rises only
 * when both are ours; what the game rewrites (its level teardown) comes back the same way;
 * nothing is touched before the game has set its buffers up, or without the aperture, or on the
 * title; a swap racing a move gets its old base back. The render structs and buffers are where
 * the Test Room snapshot has them; the tests run in a level slot (5), the title being slot 0. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_render.h"
#include "tp_log.h"
#include "tp_guest.h"
#include <string.h>

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, fake_ram() + (a - 0x80000000u), 4); return v; }

#define SA 0x800EFD48u          /* render struct A */
#define SB 0x800EFDD4u          /* render struct B */
#define BASE_A 0x801C83D0u      /* the game's own buffers */
#define BASE_B (BASE_A + TP_RENDER_STOCK)

static void stock(uint32_t cur) {          /* the game's own layout, `cur` being built */
    w32(TP_GP + TP_GP_RENDER_A, SA); w32(TP_GP + TP_GP_RENDER_B, SB); w32(TP_GP + TP_GP_RENDER_CUR, cur);
    w32(SA + TP_RB_BASE, BASE_A); w32(SB + TP_RB_BASE, BASE_B); w32(TP_RENDER_LIMIT, TP_RENDER_STOCK);
    w32(TP_GP + TP_GP_RENDER_ALLOC, r32(cur + TP_RB_BASE) + 4000u);
}
static void swap(void) {                   /* the game's buffer swap (0x8001A194) */
    const uint32_t next = r32(TP_GP + TP_GP_RENDER_CUR) == SA ? SB : SA;
    w32(TP_GP + TP_GP_RENDER_CUR, next);
    w32(TP_GP + TP_GP_RENDER_ALLOC, r32(next + TP_RB_BASE));
}
static int in_aperture(uint32_t a) { return a >= 0x80800000u && a + TP_RENDER_SPACE <= 0x81000000u; }

void test_render(void) {
    tt_section("render space: without the GPU DMA aperture the game's own stays");
    fake_reset(); fake_gpu_dma(0); w32(TP_LEVEL_CUR, 5u);
    tp_render_activate();
    stock(SA); tp_render_frame(); swap(); tp_render_frame(); swap(); tp_render_frame();
    CHECK(r32(SA + TP_RB_BASE) == BASE_A && r32(SB + TP_RB_BASE) == BASE_B, "both bases untouched");
    CHECK(r32(TP_RENDER_LIMIT) == TP_RENDER_STOCK && !tp_render_active(), "the limit untouched, not active");

    tt_section("render space: the buffers move one at a time, the limit once both have");
    fake_reset(); fake_gpu_dma(1); w32(TP_LEVEL_CUR, 5u);
    tp_render_activate();
    stock(SA); tp_render_frame();
    const uint32_t nb = r32(SB + TP_RB_BASE);
    CHECK(r32(SA + TP_RB_BASE) == BASE_A, "the buffer being built keeps its base");
    CHECK(in_aperture(nb), "the idle one moved into the aperture (%08X)", nb);
    CHECK(r32(TP_RENDER_LIMIT) == TP_RENDER_STOCK && !tp_render_active(), "the limit waits while one buffer is the game's");
    swap();
    CHECK(r32(TP_GP + TP_GP_RENDER_ALLOC) == nb, "the game's own swap moves onto it");
    tp_render_frame();
    const uint32_t na = r32(SA + TP_RB_BASE);
    CHECK(in_aperture(na) && (na + TP_RENDER_SPACE <= nb || nb + TP_RENDER_SPACE <= na), "then A's, apart from B's (%08X)", na);
    CHECK(r32(TP_RENDER_LIMIT) == TP_RENDER_SPACE && tp_render_active(), "both ours: the limit is %u", TP_RENDER_SPACE);
    swap(); tp_render_frame();
    CHECK(r32(TP_GP + TP_GP_RENDER_ALLOC) == na && r32(SB + TP_RB_BASE) == nb, "and they stay");
    CHECK(fake_stray_writes() == 0, "no writes outside guest memory");

    tt_section("render space: what the game's level teardown rewrites comes back the same way");
    w32(SA + TP_RB_BASE, BASE_A); w32(SB + TP_RB_BASE, BASE_A + TP_RENDER_STOCK); w32(TP_RENDER_LIMIT, TP_RENDER_STOCK);
    swap();                                 /* the teardown ends with a swap: B is built, in the game's buffer */
    tp_render_frame();
    CHECK(r32(SA + TP_RB_BASE) == na && r32(SB + TP_RB_BASE) == BASE_A + TP_RENDER_STOCK, "only the idle buffer moves back");
    CHECK(r32(TP_RENDER_LIMIT) == TP_RENDER_STOCK && !tp_render_active(), "the limit waits again");
    swap(); tp_render_frame();
    CHECK(r32(SB + TP_RB_BASE) == nb && r32(TP_RENDER_LIMIT) == TP_RENDER_SPACE && tp_render_active(), "both back, and the limit");

    tt_section("render space: nothing touched before the game has set its buffers up");
    fake_reset(); w32(TP_LEVEL_CUR, 5u);
    tp_render_frame();
    CHECK(r32(TP_RENDER_LIMIT) == 0 && !tp_render_active() && fake_stray_writes() == 0, "no writes");
    w32(TP_GP + TP_GP_RENDER_A, SA); w32(TP_GP + TP_GP_RENDER_B, SB); w32(TP_GP + TP_GP_RENDER_CUR, 0x80123456u);
    tp_render_frame();
    CHECK(r32(SA + TP_RB_BASE) == 0 && r32(SB + TP_RB_BASE) == 0, "not while the current struct is neither");

    tt_section("render space: on the title nothing moves");
    fake_reset(); stock(SA);                                /* slot 0: the title */
    tp_render_frame(); swap(); tp_render_frame(); swap(); tp_render_frame();
    CHECK(r32(SA + TP_RB_BASE) == BASE_A && r32(SB + TP_RB_BASE) == BASE_B, "the game's own buffers stay");
    CHECK(r32(TP_RENDER_LIMIT) == TP_RENDER_STOCK && !tp_render_active(), "and its limit");
    w32(TP_LEVEL_CUR, 5u); tp_render_frame(); swap(); tp_render_frame();
    const uint32_t ta = r32(SA + TP_RB_BASE), tb = r32(SB + TP_RB_BASE);
    CHECK(in_aperture(ta) && in_aperture(tb) && tp_render_active(), "in a level they move as before");
    w32(TP_LEVEL_CUR, 0u); swap(); tp_render_frame(); swap(); tp_render_frame();
    CHECK(r32(SA + TP_RB_BASE) == ta && r32(SB + TP_RB_BASE) == tb && tp_render_active(), "back on the title, ours stay as they are");

    tt_section("render space: a swap racing a move gets its old base back");
    fake_reset(); stock(SA); w32(TP_LEVEL_CUR, 5u);
    fake_before_write(SB + TP_RB_BASE, swap);               /* the game swaps onto B between our read and our write */
    tp_render_frame();
    CHECK(r32(TP_GP + TP_GP_RENDER_CUR) == SB && r32(TP_GP + TP_GP_RENDER_ALLOC) == BASE_B, "the game took B's old base");
    CHECK(r32(SB + TP_RB_BASE) == BASE_B && !tp_render_active(), "so B keeps it: the frame's size stays right");
    tp_render_frame(); swap(); tp_render_frame();
    CHECK(in_aperture(r32(SA + TP_RB_BASE)) && in_aperture(r32(SB + TP_RB_BASE)) && tp_render_active(), "then both move as usual");

    tt_section("render space: the near-camera queues counted, each level's peak logged");
    fake_reset(); w32(TP_LEVEL_CUR, 5u);
    for (uint32_t k = 0; k < 40u; ++k) w32(TP_NEAR_QUEUE + TP_QUEUE_ENTRY * k, 0x80123450u + k);
    for (uint32_t k = 0; k < 12u; ++k) w32(TP_CLIP_QUEUE + TP_QUEUE_ENTRY * k, 0x80124560u + k);
    tp_render_frame();
    char rq[96];
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Near 40/256 (peak 40)") != NULL && strstr(rq, "Clip 12 (peak 12)") != NULL, "counted: %s", rq);
    for (uint32_t k = 0; k < 300u; ++k) w32(TP_NEAR_QUEUE + TP_QUEUE_ENTRY * k, 0x80123450u + k);   /* runs into the clip queue */
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Near FULL/256 (peak 300)") != NULL, "full: %s", rq);
    w32(TP_LEVEL_CUR, 6u); tp_render_frame();
    int logged = 0;
    for (unsigned i = 0; i < 6u && tp_log_recent(i); ++i)
        if (strstr(tp_log_recent(i), "near-camera queue at most 300 of 256 (FULL: shards)")) logged = 1;
    CHECK(logged, "the level's queue peak is logged when it is left");

    tt_section("render space: the big queues once the renderer is patched to use them");
    fake_reset(); w32(TP_LEVEL_CUR, 5u);
    for (uint32_t k = 0; k < 300u; ++k) tp_w32(TP_NEAR_QUEUE_BIG + TP_QUEUE_ENTRY * k, 0x80123450u + k);
    for (uint32_t k = 0; k < 20u; ++k) tp_w32(TP_CLIP_QUEUE_BIG + TP_QUEUE_ENTRY * k, 0x80124560u + k);
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Near 300/4096") != NULL && strstr(rq, "Clip 20") != NULL, "300 near the camera fit: %s", rq);
    for (uint32_t k = 0; k < 300u; ++k) tp_w32(TP_NEAR_QUEUE_BIG + TP_QUEUE_ENTRY * k, 0u);
    for (uint32_t k = 0; k < 20u; ++k) tp_w32(TP_CLIP_QUEUE_BIG + TP_QUEUE_ENTRY * k, 0u);

    tt_section("render space: each level's peak");
    fake_reset(); stock(SA); w32(TP_LEVEL_CUR, 5u);
    swap(); tp_render_frame(); swap(); tp_render_frame();
    const uint32_t used[] = { 30000u, 260000u, 90000u, 0xF0000000u };   /* the last: mid-rewrite nonsense */
    for (unsigned k = 0; k < 4u; ++k) { w32(TP_GP + TP_GP_RENDER_USED, used[k]); tp_render_frame(); }
    char s[96];
    tp_render_summary(s, sizeof s);
    CHECK(strstr(s, "peak 254K") != NULL && strstr(s, "of 1024K") != NULL, "the peak, not the nonsense (%s)", s);
    w32(TP_RENDER_LIMIT, TP_RENDER_STOCK);                  /* the game's teardown puts its own limit back */
    w32(TP_LEVEL_CUR, 6u); tp_render_frame();               /* ...before the slot changes */
    int had = 0;
    for (unsigned i = 0; i < 6u && tp_log_recent(i); ++i)
        if (strstr(tp_log_recent(i), "Level 1 (Montressor 1) drew at most 254 KB a frame (render space 1024 KB)")) had = 1;
    CHECK(had, "the render space the level had, not the one put back as it was left: \"%s\"", tp_log_recent(0));
}
