/* test_render.c - the larger render space (tp_render.c). The two buffers move into the GPU
 * DMA aperture one at a time - only the struct not being built - and the limit rises only
 * when both are ours; what the game rewrites (its level teardown) comes back the same way;
 * nothing is touched before the game has set its buffers up, or without the aperture, or on the
 * title or in the credits (both put the game's layout back when they start); a swap racing a move gets its old base back. The renderer's big-polygon list is the
 * aperture's first allocation, where game.toml's bigpoly-* patches point (checked here), or the game
 * stops; the most it has held is kept, and a run to its end, or any change to the split tables after
 * the game's own list, logged once. The render structs and buffers are where the Test Room snapshot
 * has them; the tests run in a level slot (5), the title being slot 0. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_render.h"
#include "tp_log.h"
#include "tp_guest.h"
#include <stdlib.h>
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
static unsigned logged(const char *text) {      /* how many of the last few log lines have it */
    unsigned n = 0;
    for (unsigned i = 0; i < 8u && tp_log_recent(i); ++i) if (strstr(tp_log_recent(i), text)) ++n;
    return n;
}

/* game.toml's bigpoly-* patches: each lui and the addiu after it on the same register load the list's
 * address. Paired by register, not by place: the split pass has a load between its two. Each pair
 * must have loaded the game's own list (expected) and now load ours. The Spaceport Race garbage came
 * from having none while the old widescreen patches (no side culling) let far more big polygons
 * through; the game now culls at the live edges (test_cull.c), and 16:9 still draws more than 4:3. */
static uint32_t base_of(uint32_t lui, uint32_t addiu) {
    return ((lui & 0xFFFFu) << 16) + (uint32_t)(int32_t)(int16_t)(addiu & 0xFFFFu);
}
static int is_lui(uint32_t w) { return (w >> 26) == 0x0Fu; }
static int is_addiu_on(uint32_t w, uint32_t reg) { return (w >> 26) == 0x09u && ((w >> 21) & 31u) == reg && ((w >> 16) & 31u) == reg; }
static void test_bigpoly_patches(void) {
    tt_section("big-polygon list: game.toml's patches point at it");
    CHECK(TP_BIGPOLY_STOCK + 256u * TP_BIGPOLY_ENTRY == TP_SPLIT_TABLES, "the game's own list (256) ends where the split tables start");
    CHECK(TP_BIGPOLY_LIST == 0x80800000u && TP_BIGPOLY_LIST + TP_BIGPOLY_BYTES <= 0x81000000u, "ours at the start of the GPU DMA aperture");
    char path[1024], line[512];
    snprintf(path, sizeof path, "%s/game.toml", tt_root);
    FILE *f = fopen(path, "r");
    if (!f) { tt_skip("game.toml"); return; }
    struct { uint32_t addr, expected, replacement; int used; } p[16];
    int n = 0, is_big = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') { is_big = 0; continue; }
        char v[64];
        if (sscanf(line, " id = \"%63[^\"]\"", v) == 1) is_big = strncmp(v, "bigpoly-", 8) == 0;
        if (!is_big || n >= 16) continue;
        if (sscanf(line, " address = \"%63[^\"]\"", v) == 1) p[n].addr = (uint32_t)strtoul(v, NULL, 16);
        else if (sscanf(line, " expected = \"%63[^\"]\"", v) == 1) p[n].expected = (uint32_t)strtoul(v, NULL, 16);
        else if (sscanf(line, " replacement = \"%63[^\"]\"", v) == 1) { p[n].replacement = (uint32_t)strtoul(v, NULL, 16); p[n++].used = 0; }
    }
    fclose(f);
    CHECK(n == 8, "8 bigpoly-* patches (4 lui/addiu pairs), found %d", n);
    int pairs = 0;
    for (int i = 0; i < n; ++i) {
        if (!is_lui(p[i].expected)) continue;
        const uint32_t reg = (p[i].expected >> 16) & 31u;
        int j = -1;
        for (int k = 0; k < n; ++k)
            if (k != i && p[k].addr > p[i].addr && p[k].addr <= p[i].addr + 16u && is_addiu_on(p[k].expected, reg)) { j = k; break; }
        if (j < 0) { CHECK(0, "%08X: a lui with no addiu on the same register after it", p[i].addr); continue; }
        p[i].used = p[j].used = 1;
        ++pairs;
        const uint32_t was = base_of(p[i].expected, p[j].expected), now = base_of(p[i].replacement, p[j].replacement);
        CHECK(was == TP_BIGPOLY_STOCK, "%08X: the game's code there loads %08X, not its big-polygon list", p[i].addr, was);
        CHECK(now == TP_BIGPOLY_LIST && is_lui(p[i].replacement) && is_addiu_on(p[j].replacement, reg),
              "%08X/%08X: the list goes to %08X, not %08X", p[i].addr, p[j].addr, TP_BIGPOLY_LIST, now);
    }
    for (int i = 0; i < n; ++i) CHECK(p[i].used, "%08X: a bigpoly-* patch in no lui/addiu pair", p[i].addr);
    CHECK(pairs == 4, "all 4 of the list's references move (found %d): 16:9 draws more than 4:3, and the game's 256 "
          "entries have no bounds check", pairs);
}

void test_render(void) {
    test_bigpoly_patches();

    tt_section("render space: without the GPU DMA aperture the game's own stays, and the game stops");
    fake_reset(); fake_gpu_dma(0); w32(TP_LEVEL_CUR, 5u);
    const int quits = fake_quit_requests();
    tp_render_activate();
    CHECK(fake_quit_requests() == quits + 1 && logged("BIG-POLYGON LIST MISPLACED"), "no big-polygon list where the patches point: stop, with a message");
    stock(SA); tp_render_frame(); swap(); tp_render_frame(); swap(); tp_render_frame();
    CHECK(r32(SA + TP_RB_BASE) == BASE_A && r32(SB + TP_RB_BASE) == BASE_B, "both bases untouched");
    CHECK(r32(TP_RENDER_LIMIT) == TP_RENDER_STOCK && !tp_render_active(), "the limit untouched, not active");
    char rq[96];
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Big not placed") != NULL && fake_stray_writes() == 0, "the list not read: %s", rq);

    tt_section("render space: the buffers move one at a time, the limit once both have");
    fake_reset(); fake_gpu_dma(1); w32(TP_LEVEL_CUR, 5u);
    tp_render_activate();
    CHECK(logged("big-polygon list at 80800000, 32768 entries") && fake_quit_requests() == quits + 1, "the big-polygon list placed first");
    tp_render_activate();                                   /* the framework may activate again */
    tp_render_queues(rq, sizeof rq);
    CHECK(fake_quit_requests() == quits + 1 && strstr(rq, "Big 0") != NULL, "and only once: %s", rq);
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
    CHECK(na >= TP_BIGPOLY_LIST + TP_BIGPOLY_BYTES && nb >= TP_BIGPOLY_LIST + TP_BIGPOLY_BYTES, "both after the big-polygon list");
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

    tt_section("render space: in the credits nothing moves, so their start leaves the frame's size right");
    fake_reset(); stock(SA); w32(TP_LEVEL_CUR, TP_SLOT_CREDITS);
    tp_render_frame(); swap(); tp_render_frame();          /* B is being built */
    w32(SB + TP_RB_BASE, r32(SA + TP_RB_BASE) + TP_RENDER_STOCK); w32(TP_RENDER_LIMIT, TP_RENDER_STOCK);   /* CREDITS 0x800D9504 */
    const uint32_t cr_used = r32(TP_GP + TP_GP_RENDER_ALLOC) - r32(SB + TP_RB_BASE);
    CHECK(cr_used <= TP_RENDER_STOCK, "the frame's size: %u bytes (the 2026-12-06 stop: 930816)", cr_used);
    CHECK(r32(SA + TP_RB_BASE) == BASE_A && !tp_render_active(), "the game's own buffers stay");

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
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Near 40/256 (peak 40)") != NULL && strstr(rq, "Clip 12 (peak 12)") != NULL, "counted: %s", rq);
    for (uint32_t k = 0; k < 300u; ++k) w32(TP_NEAR_QUEUE + TP_QUEUE_ENTRY * k, 0x80123450u + k);   /* runs into the clip queue */
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Near FULL/256 (peak 300)") != NULL, "full: %s", rq);
    w32(TP_LEVEL_CUR, 6u); tp_render_frame();
    CHECK(logged("near-camera queue at most 300 of 256 (FULL: shards)"), "the level's queue peak is logged when it is left");

    tt_section("render space: the game's own triangles at 0x801D0000 are never taken for queue entries");
    fake_reset(); w32(TP_LEVEL_CUR, 5u);                   /* the quit-to-menu crash: queues moved there overlapped */
    for (uint32_t k = 0; k < 300u; ++k) tp_w32(0x801D0000u + TP_QUEUE_ENTRY * k, 0x3C282830u + k);   /* its render space */
    w32(TP_NEAR_QUEUE, 0x80123450u);
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Near 1/256") != NULL && strstr(rq, "Clip 0") != NULL, "only the game's own queues count: %s", rq);
    for (uint32_t k = 0; k < 300u; ++k) tp_w32(0x801D0000u + TP_QUEUE_ENTRY * k, 0u);
    w32(TP_NEAR_QUEUE, 0u);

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

    tt_section("big-polygon list: the most it has held is kept, and logged when a level is left");
    fake_reset(); w32(TP_LEVEL_CUR, 5u); tp_render_frame();
    for (uint32_t k = 0; k < 30u; ++k) {                    /* an entry: the polygon's packet, its bucket */
        tp_w32(TP_BIGPOLY_LIST + TP_BIGPOLY_ENTRY * k, 0x801C9F40u + 40u * k);
        tp_w32(TP_BIGPOLY_LIST + TP_BIGPOLY_ENTRY * k + 4u, 0x80140000u + 4u * k);
    }
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Big 30") != NULL && strstr(rq, "BAD") == NULL, "counted: %s", rq);
    for (uint32_t k = 0; k < 10u; ++k) tp_w32(TP_BIGPOLY_LIST + TP_BIGPOLY_ENTRY * k, 0x801D9F40u + 40u * k);   /* a shorter batch */
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(strstr(rq, "Big 30") != NULL, "the most stays: %s", rq);
    for (uint32_t k = 30u; k < 45u; ++k) tp_w32(TP_BIGPOLY_LIST + TP_BIGPOLY_ENTRY * k, 0x801C9F40u + 40u * k);
    tp_render_frame();
    w32(TP_LEVEL_CUR, 6u); tp_render_frame();
    CHECK(logged("Level 1 (Montressor 1) left: big-polygon list at most 45 of 32768"), "logged when the level is left: \"%s\"", tp_log_recent(0));

    tt_section("big-polygon list: a run past its end logged once");
    w32(TP_LEVEL_CUR, 5u); tp_render_frame();
    tp_w32(TP_BIGPOLY_LIST + TP_BIGPOLY_SIZE * TP_BIGPOLY_ENTRY, 0x801C9F40u);   /* the guard */
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(logged("BIG-POLYGON LIST OVERFLOW in Level 1 (Montressor 1): 45 entries used, the guard written") == 1 && strstr(rq, "Big 45 BAD"),
          "the guard written: \"%s\", %s", tp_log_recent(0), rq);
    for (uint32_t k = 45u; k < TP_BIGPOLY_SIZE; ++k) tp_w32(TP_BIGPOLY_LIST + TP_BIGPOLY_ENTRY * k, 0x801C9F40u);
    tp_render_frame(); tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(logged("BIG-POLYGON LIST OVERFLOW") == 1 && strstr(rq, "Big 32768 BAD"), "the list full too: logged once, %s", rq);
    CHECK(fake_stray_writes() == 0, "no reads or writes outside guest memory");

    tt_section("split tables: copied once a level is in play, a change logged once");
    fake_reset();
    for (uint32_t k = 0; k < (TP_SPLIT_TABLES_END - TP_SPLIT_TABLES) / 4u; ++k) w32(TP_SPLIT_TABLES + 4u * k, 0x11110000u + k);
    w32(TP_SPLIT_TABLES, 0x22220000u); w32(TP_GAME_STATE, TP_STATE_PLAY);
    tp_render_frame();                                      /* the title (slot 0): not copied */
    w32(TP_SPLIT_TABLES, 0x33330000u); w32(TP_LEVEL_CUR, 5u); w32(TP_GAME_STATE, 0u);
    tp_render_frame();                                      /* a level, not in play yet: not copied */
    w32(TP_SPLIT_TABLES, 0x11110000u); w32(TP_GAME_STATE, TP_STATE_PLAY);
    tp_render_frame(); tp_render_frame();
    CHECK(!logged("SPLIT TABLES DAMAGED"), "copied in play, not before: \"%s\"", tp_log_recent(0));
    w32(TP_SPLIT_TABLES + 0x40u, 0x801C9F40u);              /* the race's overflow: an entry's packet pointer */
    tp_render_frame();
    tp_render_queues(rq, sizeof rq);
    CHECK(logged("SPLIT TABLES DAMAGED in Level 1 (Montressor 1): 80012864 was 11110010, now 801C9F40") == 1 && strstr(rq, "BAD"),
          "the change: \"%s\", %s", tp_log_recent(0), rq);
    w32(TP_SPLIT_TABLES + 0x44u, 0x80140000u); tp_render_frame();
    CHECK(logged("SPLIT TABLES DAMAGED") == 1, "logged once");
}
