/* tp_levelsel.c - "Level Select" in the pause menu.
 *
 * Pause, pick "Level Select", pick a world, pick a level (or "Restart this level"): the
 * game goes there straight away. Built from the game's own menu engine (docs/RESEARCH.md, "The pause menu"), so
 * it looks, sounds and navigates like the game's pages (back items, the page slide):
 *
 *   * "Level Select" is a submenu item in the pause page's never-used item 8, the page
 *     extended to end there. The builder rebuilds the pause menu each time the game
 *     pauses; the entry goes back in each time.
 *   * Our pages - the group list, each group's levels - are page objects in our own
 *     memory. Their items borrow pool items 9-19 (the Options pages' items, not shown
 *     while ours are), written in when one of our pages comes up and the stock items put
 *     back as soon as the menu moves to a page that isn't ours.
 *   * Each level is a submenu item whose page is a "warp page" of its own. The moment the
 *     engine opens one, it is the level that was picked: the menu is closed and the level
 *     left the way the pause menu's own exit item does (TP_PM_EXIT_HND), with exit type 4
 *     to the chosen slot (tp_game.h, pause menu).
 *
 * All of it runs at the entry of the menu engine (TP_HOOK_MENU), before it reads input
 * or draws, so a page never shows another page's items; with Start down (the menu about
 * to close, possibly reading the Options items) the stock items go back first. The
 * vblank part only notices the menu closing and keeps a picked attract demo playable (as
 * the title's Warp does).
 *
 * The list is data (tp_ls_groups): adding a group or a level is a line here. Custom levels
 * from packages (tp_customlevels.c) follow in groups of their own, "Custom Levels". Limits from the pool: a page holds at most 11 items (back item included),
 * so up to 9 groups (the root page also has Restart), and up to 10 levels in a group. */
#include "tp_levelsel.h"
#include "tp_customlevels.h"
#include "cpu_state.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_mem.h"
#include <stdio.h>
#include <string.h>

void func_8001D418(CPUState *cpu);   /* request a level exit (a0 = exit type) */
void func_8005955C(CPUState *cpu);   /* set the game state (a0 state, a1 callback, a2) */

#define LS_FIRST_ITEM   9u            /* items 9..19 are ours while our pages are up */
#define LS_MAX_ITEMS    (TP_PM_POOL_ITEMS - LS_FIRST_ITEM)
#define LS_MAX_GROUPS   (LS_MAX_ITEMS - 2u)    /* the root page: back, Restart, the groups */
#define LS_MAX_LEVELS   (LS_MAX_ITEMS - 1u)
#define LS_MAX_ENTRIES  40u

typedef struct { const char *label; uint32_t slot; } tp_ls_level;
typedef struct { const char *title; const tp_ls_level *levels; unsigned n; } tp_ls_group;

/* The game's own names (its language text, 0x800F0EFC by slot) and its own grouping by
 * world (the second list, 0x800F10E1): each world's two levels, its boss, its race. */
static const tp_ls_level ls_montressor[] = {
    { "Montressor 1", 5 }, { "Montressor 2", 6 }, { "Montressor Race", 15 },
};
static const tp_ls_level ls_spaceport[] = {
    { "Spaceport 1", 7 }, { "Spaceport 2", 8 }, { "Scroop Boss", 16 }, { "Spaceport Race", 13 },
};
static const tp_ls_level ls_legacy[] = {
    { "The Legacy 1", 9 }, { "The Legacy 2", 10 }, { "Legacy Race", 14 },
};
static const tp_ls_level ls_treasure[] = {
    { "Treasure Planet 1", 11 }, { "Treasure Planet 2", 12 }, { "Silver Boss", 17 }, { "Treasure Planet Race", 18 },
};
static const tp_ls_level ls_extras[] = {   /* the attract demos are playable when picked here */
    { "Hub", 1 }, { "Demo: Montressor 1", 2 }, { "Demo: Montressor Race", 3 }, { "Demo: Montressor 2", 4 }, { "Credits", 19 },
};
#define LS_GROUP(t, a) { t, a, (unsigned)(sizeof a / sizeof a[0]) }
static const tp_ls_group tp_ls_groups[] = {
    LS_GROUP("Montressor", ls_montressor),
    LS_GROUP("Spaceport", ls_spaceport),
    LS_GROUP("The Legacy", ls_legacy),
    LS_GROUP("Treasure Planet", ls_treasure),
    LS_GROUP("Hub and extras", ls_extras),
};
#define LS_RESTART 0xFFFFFFFEu        /* "Restart this level": the level we are in */
#define LS_CUSTOM  0xC0000000u        /* | i: custom level i (tp_customlevels.c) */
#define LS_NGROUPS ((unsigned)(sizeof tp_ls_groups / sizeof tp_ls_groups[0]))

/* our guest-side objects, made at activation in the menu arena */
static struct {
    int ready;
    uint32_t root, group_page[LS_MAX_GROUPS], warp_page[LS_MAX_ENTRIES];
    uint32_t warp_slot[LS_MAX_ENTRIES], warp_label[LS_MAX_ENTRIES];
    unsigned nwarp, group_first_warp[LS_MAX_GROUPS], ngroups;
    uint32_t label_entry, label_back, label_group[LS_MAX_GROUPS];
    unsigned restart;                         /* the Restart entry's warp index */
} G;

/* live state of one pause session */
static struct {
    uint32_t shown;                           /* our page whose items are in 9..19, or 0 */
    int saved;                                /* the stock items 9..19 are in `stock` */
    uint8_t stock[LS_MAX_ITEMS * TP_PM_ITEM_SIZE];
    uint32_t back_label;                      /* the game's own "back" label, from item 13 */
    uint32_t demo_slot;                       /* a picked attract demo, kept playable */
    int demo_reached;
    unsigned warps;
} S;

static uint32_t ls_string(const char *s) {
    const uint32_t n = (uint32_t)strlen(s) + 1u;
    const uint32_t a = tp_mem_alloc(&tp_mem_menu, (n + 3u) & ~3u);
    if (a) tp_write_string(a, s, (n + 3u) & ~3u);
    return a;
}

void tp_levelsel_activate(void) {
    if (G.ready) return;
    if (!tp_mem_reserve(&tp_mem_menu)) return;
    G.ngroups = LS_NGROUPS > LS_MAX_GROUPS ? LS_MAX_GROUPS : LS_NGROUPS;
    G.label_entry = ls_string("Level Select");
    G.label_back = ls_string("Back");
    G.root = tp_mem_alloc(&tp_mem_menu, TP_PM_PAGE_SIZE);
    G.restart = G.nwarp++;                                       /* warp 0: Restart */
    G.warp_slot[G.restart] = LS_RESTART;
    G.warp_label[G.restart] = ls_string("Restart this level");
    G.warp_page[G.restart] = tp_mem_alloc(&tp_mem_menu, TP_PM_PAGE_SIZE);
    for (unsigned g = 0; g < G.ngroups; ++g) {
        G.label_group[g] = ls_string(tp_ls_groups[g].title);
        G.group_page[g] = tp_mem_alloc(&tp_mem_menu, TP_PM_PAGE_SIZE);
        G.group_first_warp[g] = G.nwarp;
        const unsigned n = tp_ls_groups[g].n > LS_MAX_LEVELS ? LS_MAX_LEVELS : tp_ls_groups[g].n;
        for (unsigned i = 0; i < n && G.nwarp < LS_MAX_ENTRIES; ++i, ++G.nwarp) {
            G.warp_slot[G.nwarp] = tp_ls_groups[g].levels[i].slot;
            G.warp_label[G.nwarp] = ls_string(tp_ls_groups[g].levels[i].label);
            G.warp_page[G.nwarp] = tp_mem_alloc(&tp_mem_menu, TP_PM_PAGE_SIZE);
        }
    }
    const int ncustom = tp_custom_count();                       /* custom levels: groups of their own */
    for (int c = 0; c < ncustom && G.ngroups < LS_MAX_GROUPS;) {
        const unsigned g = G.ngroups++;
        char title[32];
        if (c) snprintf(title, sizeof title, "Custom Levels %d", c / (int)LS_MAX_LEVELS + 1);
        else snprintf(title, sizeof title, "Custom Levels");
        G.label_group[g] = ls_string(title);
        G.group_page[g] = tp_mem_alloc(&tp_mem_menu, TP_PM_PAGE_SIZE);
        G.group_first_warp[g] = G.nwarp;
        for (unsigned i = 0; i < LS_MAX_LEVELS && c < ncustom && G.nwarp < LS_MAX_ENTRIES; ++i, ++c, ++G.nwarp) {
            G.warp_slot[G.nwarp] = LS_CUSTOM | (uint32_t)c;
            G.warp_label[G.nwarp] = ls_string(tp_custom_label(c));
            G.warp_page[G.nwarp] = tp_mem_alloc(&tp_mem_menu, TP_PM_PAGE_SIZE);
        }
    }
    int ok = G.label_entry && G.label_back && G.root;
    for (unsigned w = 0; w < G.nwarp; ++w) ok = ok && G.warp_page[w] && G.warp_label[w];
    for (unsigned g = 0; g < G.ngroups; ++g) ok = ok && G.group_page[g] && G.label_group[g];
    G.ready = ok;
    tp_log(TPL_LEVELSEL, ok ? "ready: %u groups, %u levels (%u bytes)" : "could not set up (%u groups, %u levels, %u bytes)",
           G.ngroups, G.nwarp - 1u, tp_mem_menu.used);
}

/* ---- pages ---------------------------------------------------------------------- */
static unsigned ls_group_size(unsigned g) {
    const unsigned w_end = g + 1u < G.ngroups ? G.group_first_warp[g + 1u] : G.nwarp;
    return w_end - G.group_first_warp[g];
}

/* A page of ours: a copy of the live Options page (its engine fields), our title, our
 * item range starting at LS_FIRST_ITEM. */
static void ls_make_page(uint32_t page, uint32_t title, unsigned items) {
    tp_copy_words(page, TP_PM_PAGE_OPTIONS, TP_PM_PAGE_SIZE);
    tp_w32(page + TP_PG_TITLE, title);
    tp_w8(page + TP_PG_FIRST, (uint8_t)LS_FIRST_ITEM);
    tp_w8(page + TP_PG_LAST, (uint8_t)(LS_FIRST_ITEM + items - 1u));
    tp_w8(page + TP_PG_SEL, (uint8_t)LS_FIRST_ITEM);
    tp_w16(page + TP_PG_FLAGS, 0u);
    tp_w16(page + TP_PG_FLAGS + 2u, 0u);
    tp_w32(page + TP_PG_POOL, TP_PM_POOL);
}

static void ls_item(unsigned index, uint16_t flags, uint32_t label, uint32_t opens) {
    const uint32_t it = TP_PM_ITEM(index);
    tp_fill_words(it, 0u, TP_PM_ITEM_SIZE);
    tp_w32(it, ((uint32_t)flags << 16) | index);
    tp_w32(it + TP_MI_LABEL, label);
    tp_w32(it + TP_MI_PAGE, opens);
}

/* The pages are rebuilt from the live Options page every pause (it is a fresh build). */
static void ls_build_pages(void) {
    ls_make_page(G.root, G.label_entry, 2u + G.ngroups);
    ls_make_page(G.warp_page[G.restart], G.warp_label[G.restart], 1u);
    for (unsigned g = 0; g < G.ngroups; ++g) {
        ls_make_page(G.group_page[g], G.label_group[g], 1u + ls_group_size(g));
        for (unsigned i = 0; i < ls_group_size(g); ++i)            /* the warp page shows the group's back item */
            ls_make_page(G.warp_page[G.group_first_warp[g] + i], G.warp_label[G.group_first_warp[g] + i], 1u);
    }
}

/* The items of our page `page` into 9..19. */
static void ls_show(uint32_t page) {
    const uint32_t back = S.back_label ? S.back_label : G.label_back;
    if (page == G.root) {
        ls_item(LS_FIRST_ITEM, TP_MI_BACK, back, 0u);
        ls_item(LS_FIRST_ITEM + 1u, TP_MI_SUBMENU, G.warp_label[G.restart], G.warp_page[G.restart]);
        for (unsigned g = 0; g < G.ngroups; ++g) ls_item(LS_FIRST_ITEM + 2u + g, TP_MI_SUBMENU, G.label_group[g], G.group_page[g]);
    } else {
        for (unsigned g = 0; g < G.ngroups; ++g) {
            if (page != G.group_page[g]) continue;
            ls_item(LS_FIRST_ITEM, TP_MI_BACK, back, 0u);
            for (unsigned i = 0; i < ls_group_size(g); ++i) {
                const unsigned w = G.group_first_warp[g] + i;
                ls_item(LS_FIRST_ITEM + 1u + i, TP_MI_SUBMENU, G.warp_label[w], G.warp_page[w]);
            }
        }
    }
    S.shown = page;
}

static void ls_save_stock(void) {
    for (unsigned k = 0; k < sizeof S.stock; ++k) S.stock[k] = tp_r8(TP_PM_ITEM(LS_FIRST_ITEM) + k);
    S.saved = 1;
}
static void ls_restore_stock(void) {
    if (S.saved) for (unsigned k = 0; k < sizeof S.stock; ++k) tp_w8(TP_PM_ITEM(LS_FIRST_ITEM) + k, S.stock[k]);
    S.saved = 0;
    S.shown = 0;
}

static int ls_is_group(uint32_t page) {
    for (unsigned g = 0; g < G.ngroups; ++g) if (page == G.group_page[g]) return 1;
    return 0;
}
static int ls_warp_index(uint32_t page) {
    for (unsigned w = 0; w < G.nwarp; ++w) if (page == G.warp_page[w]) return (int)w;
    return -1;
}

/* The pause page as the builder makes it (and as we leave it): ours to extend? */
static int ls_pause_page_ok(void) {
    const uint32_t p = TP_PM_PAGE0;
    if (tp_r32(p + TP_PG_POOL) != TP_PM_POOL || tp_r8(p + TP_PG_FIRST) != 0u) return 0;
    if (tp_r32(TP_PM_ITEM(TP_PM_EXIT_ITEM) + TP_MI_HANDLER) != TP_PM_EXIT_HND) return 0;
    const uint8_t last = tp_r8(p + TP_PG_LAST);
    return last == TP_PM_EXIT_ITEM || last == TP_PM_FREE_ITEM;
}

static void ls_install_entry(void) {
    const uint32_t it = TP_PM_ITEM(TP_PM_FREE_ITEM);
    const uint32_t w0 = tp_r32(it);
    if ((w0 & 0xFFFFu) == TP_PM_FREE_ITEM && tp_r32(it + TP_MI_PAGE) == G.root
        && tp_r8(TP_PM_PAGE0 + TP_PG_LAST) == TP_PM_FREE_ITEM) return;          /* already in */
    if (w0 != 0u && (w0 & 0xFFFFu) != TP_PM_FREE_ITEM) return;                  /* item 8 used by someone else */
    S.back_label = tp_r32(TP_PM_ITEM(TP_PM_BACK_ITEM) + TP_MI_LABEL);           /* the game's own "back" */
    if (!tp_is_ram(S.back_label)) S.back_label = 0;
    ls_build_pages();
    ls_item(TP_PM_FREE_ITEM, TP_MI_SUBMENU, G.label_entry, G.root);
    tp_w8(TP_PM_PAGE0 + TP_PG_LAST, (uint8_t)TP_PM_FREE_ITEM);
    tp_log(TPL_LEVELSEL, "entry added to the pause menu");
}

/* Leave the level for `w`, the way the pause menu's own exit item does. */
static void ls_warp(CPUState *cpu, unsigned w) {
    uint32_t slot = G.warp_slot[w] == LS_RESTART ? tp_r32(TP_LEVEL_CUR) : G.warp_slot[w];
    if ((slot & 0xFFFF0000u) == LS_CUSTOM) {                     /* its host slot, now loading it */
        slot = tp_custom_prepare((int)(slot & 0xFFFFu));
        if (!slot) { tp_log(TPL_LEVELSEL, "custom level unavailable; restarting this level"); slot = tp_r32(TP_LEVEL_CUR); }
    } else if (G.warp_slot[w] != LS_RESTART) {
        tp_custom_release();                                     /* a stock pick: the host is stock */
    }
    uint32_t gpr[32];
    const uint32_t pc = cpu->pc, hi = cpu->hi, lo = cpu->lo;
    memcpy(gpr, cpu->gpr, sizeof gpr);
    ls_restore_stock();
    tp_w16(TP_PM_STACK_DEPTH, 0u);                                /* as if from the pause page */
    tp_w32(TP_MENU_PAGE, TP_PM_PAGE0);
    tp_w16(TP_PM_PAGE0 + TP_PG_FLAGS, (uint16_t)((tp_r16(TP_PM_PAGE0 + TP_PG_FLAGS) & 0xFDFFu) | 3u));
    cpu->gpr[4] = tp_r32(TP_PREPAUSE_STATE); cpu->gpr[5] = TP_UNPAUSE_CB; cpu->gpr[6] = 0u;
    func_8005955C(cpu);
    tp_w32(TP_LEVEL_NEXT, slot);
    cpu->gpr[4] = TP_EXIT_GOTO_LEVEL; cpu->gpr[5] = 0u; cpu->gpr[6] = 0u;
    func_8001D418(cpu);
    memcpy(cpu->gpr, gpr, sizeof gpr);
    cpu->pc = pc; cpu->hi = hi; cpu->lo = lo;
    S.demo_slot = (slot >= TP_SLOT_DEMO1 && slot < TP_SLOT_LEVEL1) ? slot : 0u;
    S.demo_reached = 0;
    ++S.warps;
    char name[48];
    tp_guest_string(G.warp_label[w], name, sizeof name);
    tp_log(TPL_LEVELSEL, "going to %s (slot %u)", name, slot);
}

void tp_levelsel_menu_hook(CPUState *cpu, uint32_t address) {
    (void)address;
    if (!G.ready) return;
    const uint32_t page = tp_r32(TP_MENU_PAGE);
    if (page == TP_PM_PAGE0 && ls_pause_page_ok()) ls_install_entry();
    const int w = ls_warp_index(page);
    if (w >= 0) { ls_warp(cpu, (unsigned)w); return; }
    if (page == G.root || ls_is_group(page)) {
        const uint16_t pad = tp_r16(TP_PAD_RAW);                   /* active low; 0 = no pad data */
        if (pad && !(pad & TP_BTN_START)) {                         /* Start: the menu is closing */
            ls_restore_stock();                                     /* the close may read the Options items */
            return;
        }
        if (S.shown != page) { if (!S.saved) ls_save_stock(); ls_show(page); }
    } else if (S.saved) {
        ls_restore_stock();                                        /* back to the game's pages */
    }
}

void tp_levelsel_frame(void) {
    if (!tp_r32(TP_MENU_PAGE)) { S.saved = 0; S.shown = 0; }      /* menu closed: the next pause rebuilds */
    if (S.demo_slot) {                                             /* until the demo has been left */
        const uint32_t cur = tp_r32(TP_LEVEL_CUR);
        if (cur == S.demo_slot) { S.demo_reached = 1; if (tp_r32(TP_DEMO_ACTIVE)) tp_w32(TP_DEMO_ACTIVE, 0u); }
        else if (S.demo_reached) S.demo_slot = 0;
    }
}
