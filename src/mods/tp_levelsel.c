/* tp_levelsel.c - "Level Select" in the pause menu, built from the game's own menu engine
 * (docs/RESEARCH.md, "The pause menu"). The entry is the pause page's never-used item 8, put back
 * each time the game rebuilds the pause menu. Our pages live in our own memory and borrow pool
 * items 9-19 (the Options pages' items) while one is up. Each level opens a "warp page" of its
 * own: the moment the engine opens one, the level is left the way the pause menu's exit item
 * does. The list is data (tp_ls_groups); custom levels follow in groups of their own.
 *
 * What the game's items held, and which page they show now, is kept in our guest memory and not here:
 * a save state made while one of our pages is open then brings them along, and the Options page gets
 * its own items back after loading it, in a game just started too. */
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
/* The number our borrowed items carry is 0x60 + their place, none of the game's: its menu engine plays the Sound page's
 * samples by an item's number, whatever page is open (10 the effect, 11 the music, 12 the speech; 0x8006BD40's last loop). */
#define LS_ITEM_ID      0x60u
#define LS_MAX_ITEMS    (TP_PM_POOL_ITEMS - LS_FIRST_ITEM)
#define LS_MAX_GROUPS   (LS_MAX_ITEMS - 2u)    /* the root page: back, Restart, the groups */
#define LS_MAX_LEVELS   (LS_MAX_ITEMS - 1u)
#define LS_MAX_ENTRIES  40u
#define LS_BORROWED     (LS_MAX_ITEMS * TP_PM_ITEM_SIZE)    /* bytes of items 9..19 */

/* A demo begins by laying a save of its own over the player's record (demo_start 0x800EAA80). That is meant for the title's
 * recordings, where no game is running; picked here in the middle of one it would take the player's medals, tokens and lives
 * along, onto the memory card too with the next save. So the record is kept, goes back in as soon as the demo has put in its
 * own, and once more when the demo is left: what is picked up in a demo does not count. */
#define LS_RECORD       0x800C4970u   /* save_record: what goes onto the memory card */
#define LS_RECORD_SIZE  164u
#define LS_REPLAY_FILE  0x800B60D4u   /* replay_file: the recording in use, the demo's own save 4 bytes into it */
#define LS_KEPT         0x54504431u   /* kept, on the way to the demo */
#define LS_IN_DEMO      0x54504432u   /* in it: the player's goes back in each time the demo's own save is there (a new try too) */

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
    uint32_t shown;                           /* a word: our page whose items are in 9..19, or 0 */
    uint32_t saved;                           /* a word: 1 while `stock` holds the game's items 9..19 */
    uint32_t stock;                           /* LS_BORROWED bytes */
    uint32_t record;                          /* a word (LS_KEPT ... or 0), then the player's record while a demo is on */
} G;

static struct {
    uint32_t demo_slot;                       /* a picked attract demo, kept playable */
    int demo_reached, record_said;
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
    G.shown = tp_mem_alloc(&tp_mem_menu, 8u + LS_BORROWED);      /* last: the rest stays where older states have it */
    G.saved = G.shown + 4u;
    G.record = tp_mem_alloc(&tp_mem_menu, 4u + LS_RECORD_SIZE);  /* newer than the others, so behind them; 0: no room */
    G.stock = G.shown + 8u;
    int ok = G.label_entry && G.label_back && G.root && G.shown;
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
    tp_w32(it, ((uint32_t)flags << 16) | (index < LS_FIRST_ITEM ? index : LS_ITEM_ID + index));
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

/* The items of our page `page` into 9..19 (the game's own are in `stock`: its "back" label is item 13's). */
static void ls_show(uint32_t page) {
    uint32_t back = tp_r32(G.stock + (TP_PM_BACK_ITEM - LS_FIRST_ITEM) * TP_PM_ITEM_SIZE + TP_MI_LABEL);
    if (!tp_is_ram(back)) back = G.label_back;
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
    tp_w32(G.shown, page);
}

static void ls_save_stock(void) {
    tp_copy_words(G.stock, TP_PM_ITEM(LS_FIRST_ITEM), LS_BORROWED);
    tp_w32(G.saved, 1u);
}
static void ls_forget_stock(void) {
    if (tp_r32(G.saved)) tp_w32(G.saved, 0u);
    if (tp_r32(G.shown)) tp_w32(G.shown, 0u);
}
static void ls_restore_stock(void) {
    if (tp_r32(G.saved)) tp_copy_words(TP_PM_ITEM(LS_FIRST_ITEM), G.stock, LS_BORROWED);
    ls_forget_stock();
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
    ls_build_pages();
    ls_item(TP_PM_FREE_ITEM, TP_MI_SUBMENU, G.label_entry, G.root);
    tp_w8(TP_PM_PAGE0 + TP_PG_LAST, (uint8_t)TP_PM_FREE_ITEM);
    tp_log(TPL_LEVELSEL, "entry added to the pause menu");
}

static void ls_record_copy(uint32_t to, uint32_t from) {
    for (uint32_t i = 0; i < LS_RECORD_SIZE; i += 4u) tp_w32(to + i, tp_r32(from + i));
}
static void ls_record_keep(void) {                              /* a demo picked inside a demo: the player's stays */
    if (!G.record || tp_r32(G.record)) return;
    ls_record_copy(G.record + 4u, LS_RECORD);
    tp_w32(G.record, LS_KEPT);
    S.record_said = 0;
}
static void ls_record_frame(void) {
    const uint32_t state = G.record ? tp_r32(G.record) : 0u, cur = tp_r32(TP_LEVEL_CUR);
    if (state != LS_KEPT && state != LS_IN_DEMO) return;
    const int demo = cur >= TP_SLOT_DEMO1 && cur < TP_SLOT_LEVEL1;
    if (state == LS_KEPT) {
        if (demo) tp_w32(G.record, LS_IN_DEMO);
    } else if (!demo) {
        ls_record_copy(LS_RECORD, G.record + 4u);
        tp_w32(G.record, 0u);
        tp_log(TPL_LEVELSEL, "demo left: the player's record is back");
    } else {
        const uint32_t file = tp_r32(LS_REPLAY_FILE);
        if (file < 0x80010000u || file >= 0x80800000u - 256u) return;
        unsigned other = 0;                                     /* the level may have marked itself as visited already */
        for (uint32_t i = 0; i < LS_RECORD_SIZE; ++i) other += tp_r8(LS_RECORD + i) != tp_r8(file + 4u + i);
        if (other > 8u) return;
        ls_record_copy(LS_RECORD, G.record + 4u);
        if (!S.record_said) tp_log(TPL_LEVELSEL, "the demo's own save (%u bytes other) made way for the player's", other);
        S.record_said = 1;
    }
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
    if (S.demo_slot && (G.warp_slot[w] & 0xFFFF0000u) != LS_CUSTOM && G.warp_slot[w] != LS_RESTART) ls_record_keep();
    ++S.warps;
    char name[48];
    tp_guest_string(G.warp_label[w], name, sizeof name);
    tp_log(TPL_LEVELSEL, "going to %s (slot %u)", name, slot);
}

/* At the menu engine's entry, before it reads input or draws: a page never shows another
 * page's items. */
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
        if (tp_r32(G.shown) != page) { if (!tp_r32(G.saved)) ls_save_stock(); ls_show(page); }
    } else if (tp_r32(G.saved)) {
        ls_restore_stock();                                        /* back to the game's pages */
    }
}

void tp_levelsel_frame(void) {
    if (G.ready && !tp_r32(TP_MENU_PAGE)) ls_forget_stock();       /* menu closed: the next pause rebuilds */
    if (S.demo_slot) {                                             /* until the demo has been left */
        const uint32_t cur = tp_r32(TP_LEVEL_CUR);
        if (cur == S.demo_slot) { S.demo_reached = 1; if (tp_r32(TP_DEMO_ACTIVE)) tp_w32(TP_DEMO_ACTIVE, 0u); }
        else if (S.demo_reached) S.demo_slot = 0;
    }
    if (G.ready) ls_record_frame();
}
