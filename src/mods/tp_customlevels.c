/* tp_customlevels.c - custom levels from packages.
 * Picking one makes a spare "host" slot's level-table record (0x54 bytes, tp_game.h TP_LR_*) the
 * donor level's, with the level's own WAD, INF, name and placement file; the menus then go to the
 * host slot. Once the level has been reached and left, the host's own record goes back, so the
 * stock demo is unchanged. Any number can be installed; one is loaded at a time.
 * What a pick needs, and what undoes it, lies in guest memory, so all of it travels with a save state: one made in a
 * level works in a game just started. That memory is set aside at the start, not at the first pick, because a state
 * fits only a game that has the same memory in use. */
#include "tp_customlevels.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CL_MAX        32
#define CL_NAME_MAX   24u          /* the title's "Warp to ..." button */
#define CL_PATH_MAX   40u
#define CL_HOST       (TP_SLOT_DEMO1 + 2u)
/* a level's block in guest memory: its name, then */
#define CL_LPF        12u          /* its placement file */
#define CL_WAD        28u
#define CL_INF        (CL_WAD + CL_PATH_MAX)
#define CL_OWN        (CL_INF + CL_PATH_MAX)       /* the host slot's own record, while the level is in it */
#define CL_REACHED    (CL_OWN + TP_LR_SIZE)        /* 1 once the level has been reached */
#define CL_BLOCK      (CL_REACHED + 4u)
#define CL_RECORD     (0x800C4970u + 0x14u)        /* save_record's levels, eight bytes each; a level's number there is its slot - 1 */

typedef struct {
    char name[CL_NAME_MAX + 1u];
    char id[12], lpf[16];          /* the WAD's base name ("TESTROOM"), its placement file */
    char wad[CL_PATH_MAX], inf[CL_PATH_MAX];
    char scenery[CL_PATH_MAX];     /* "": the scenery is in the WAD, as in the game's own levels */
    uint32_t donor, host;
    int own_music;                 /* the scenery file has songs of its own: the donor's track stays off */
    uint32_t guest;                /* its block */
} cl_level;

static struct {
    int seen, n;                   /* records seen (read again if that changes), valid levels */
    cl_level lv[CL_MAX];
} C = { -1, 0, {{{0}}} };

static int cl_field(int i, const char *key, char *out, uint32_t n) {
    return psx_mod_record_field("level", i, key, out, n) && out[0];
}

static int cl_path_ok(const char *p) {
    const size_t n = strlen(p);
    return n > 4u && n < CL_PATH_MAX && p[0] == '\\' && strcmp(p + n - 2u, ";1") == 0;
}

/* A package declares a level as a record (manifest format 7):
 *   [[record]]
 *   kind  = "level"
 *   name  = "mylevel"                 the menus' label (24 characters at most)
 *   wad   = "\\D1\\MYLEVEL.WAD;1"      its own files, added to the disc with [[disc_file]]
 *   inf   = "\\D1\\MYLEVEL.INF;1"
 *   donor = 6                         the level slot whose code runs it (5-18, Level 1-14)
 *   host  = 4                         optional: the spare slot it loads through (2-4, an
 *                                     attract demo's; default 4, the Montressor 2 demo)
 *   scenery = "\\D1\\MYLEVEL.GEO;1"   optional: its scenery in a file of its own (tp_scene.c)
 *   music = "own"                     optional: the scenery file has its music too (tp_tunes.c); without this
 *                                     the donor's plays */
static void cl_load(void) {
    const int count = psx_mod_record_count("level");
    if (count == C.seen) return;                       /* records are fixed once the game runs */
    C.seen = count;
    C.n = 0;
    for (int i = 0; i < count && C.n < CL_MAX; ++i) {
        cl_level L;
        char donor[12], host[12], pkg[64];
        memset(&L, 0, sizeof L);
        if (!cl_field(i, "@package", pkg, sizeof pkg)) strcpy(pkg, "?");
        if (!cl_field(i, "name", L.name, sizeof L.name) || !cl_field(i, "wad", L.wad, sizeof L.wad) ||
            !cl_field(i, "inf", L.inf, sizeof L.inf) || !cl_field(i, "donor", donor, sizeof donor)) {
            tp_log(TPL_LEVELSEL, "custom level %d (%s): needs name, wad, inf and donor; left out", i, pkg);
            continue;
        }
        L.donor = (uint32_t)strtoul(donor, NULL, 10);
        L.host = cl_field(i, "host", host, sizeof host) ? (uint32_t)strtoul(host, NULL, 10) : CL_HOST;
        if (L.donor < TP_SLOT_LEVEL1 || L.donor > TP_SLOT_LEVEL14 || L.host < TP_SLOT_DEMO1 ||
            L.host >= TP_SLOT_LEVEL1 || !cl_path_ok(L.wad) || !cl_path_ok(L.inf)) {
            tp_log(TPL_LEVELSEL, "custom level %s (%s): donor must be 5-18, host 2-4, wad and inf "
                   "\\DIR\\NAME.EXT;1; left out", L.name, pkg);
            continue;
        }
        if (cl_field(i, "scenery", L.scenery, sizeof L.scenery) && !cl_path_ok(L.scenery)) {
            tp_log(TPL_LEVELSEL, "custom level %s (%s): scenery must be \\DIR\\NAME.EXT;1; left out", L.name, pkg);
            continue;
        }
        char music[8];
        L.own_music = L.scenery[0] && cl_field(i, "music", music, sizeof music) && !strcmp(music, "own");
        const char *base = strrchr(L.wad, '\\') + 1;
        size_t k = 0;
        while (base[k] && base[k] != '.' && k < 8u) { L.id[k] = base[k]; ++k; }
        snprintf(L.lpf, sizeof L.lpf, "%s.LPF", L.id);
        C.lv[C.n++] = L;
        tp_log(TPL_LEVELSEL, "custom level %s (%s): %s, code from slot %u, through slot %u",
               L.name, pkg, L.wad, L.donor, L.host);
    }
}

int tp_custom_count(void) { cl_load(); return C.n; }

const char *tp_custom_label(int i) {
    cl_load();
    return (i >= 0 && i < C.n) ? C.lv[i].name : "";
}

static int cl_room(cl_level *L) {
    if (!L->guest) L->guest = psx_mod_alloc_guest_memory(CL_BLOCK, 4u);
    if (!L->guest) tp_log(TPL_LEVELSEL, "custom level %s: no guest memory", L->name);
    return L->guest != 0u;
}

void tp_custom_activate(void) {
    cl_load();
    for (int i = 0; i < C.n; ++i) cl_room(&C.lv[i]);
}

/* The level a slot loads, -1 for the game's own: by the WAD its record names, whichever way that came into memory */
static int cl_in(uint32_t slot) {
    if (slot < TP_SLOT_DEMO1 || slot >= TP_SLOT_LEVEL1) return -1;
    const uint32_t wad = tp_r32(TP_LR(slot) + TP_LR_WAD);
    for (int i = 0; i < C.n && tp_is_mod_mem(wad) && !(wad & 3u); ++i) {
        uint32_t word, k = 0;
        for (; k < CL_PATH_MAX; k += 4u) {
            memcpy(&word, C.lv[i].wad + k, 4);
            if (tp_r32(wad + k) != word) break;
        }
        if (k == CL_PATH_MAX) return i;
    }
    return -1;
}
static uint32_t cl_block(uint32_t slot) { return tp_r32(TP_LR(slot) + TP_LR_WAD) - CL_WAD; }

static void cl_restore(uint32_t slot) {
    const uint32_t rec = TP_LR(slot), own = cl_block(slot) + CL_OWN;
    for (uint32_t k = 0; k < TP_LR_SIZE; k += 4u) tp_w32(rec + k, tp_r32(own + k));
    tp_log(TPL_LEVELSEL, "slot %u loads its own level again", slot);
}

/* The host's record becomes the donor's (BIN, entry point, loading screen and the rest) with the
 * level's own files, and the cached disc positions cleared so every file is looked up again.
 * Inside a WAD the game looks for <record name>.PAK (pakfile.c, called at 0x8005C17C), the
 * record's placement file, and <WAD name>.VOF and .C00-.C03 (0x80075460), so the name is the
 * WAD's ("TESTROOM") and the placement file "TESTROOM.LPF". The intro movie is cleared: the level
 * start plays the slot's movie (0x8001B3B4), which is the donor's own. */
uint32_t tp_custom_prepare(int i) {
    cl_load();
    if (i < 0 || i >= C.n) return 0;
    cl_level *L = &C.lv[i];
    if (!cl_room(L)) return 0;
    for (uint32_t slot = TP_SLOT_DEMO1; slot < TP_SLOT_LEVEL1; ++slot) if (cl_in(slot) >= 0) cl_restore(slot);   /* an earlier pick goes back first */
    const uint32_t rec = TP_LR(L->host), donor = TP_LR(L->donor);
    tp_write_string(L->guest, L->id, CL_LPF);
    tp_write_string(L->guest + CL_LPF, L->lpf, CL_WAD - CL_LPF);
    tp_write_string(L->guest + CL_WAD, L->wad, CL_PATH_MAX);
    tp_write_string(L->guest + CL_INF, L->inf, CL_PATH_MAX);
    for (uint32_t k = 0; k < TP_LR_SIZE; k += 4u) {
        tp_w32(L->guest + CL_OWN + k, tp_r32(rec + k));
        tp_w32(rec + k, tp_r32(donor + k));
    }
    tp_w32(L->guest + CL_REACHED, 0u);
    tp_w32(rec + TP_LR_NAME, L->guest);
    tp_w32(rec + TP_LR_LPF, L->guest + CL_LPF);
    tp_w32(rec + TP_LR_WAD, L->guest + CL_WAD);
    tp_w32(rec + TP_LR_INF, L->guest + CL_INF);
    tp_w32(rec + TP_LR_MOVIE, 0u);                      /* no intro movie (above) */
    if (L->own_music) tp_w32(rec + TP_LR_TRACK, 0u);    /* its scenery file has songs of its own (tp_tunes.c) */
    static const uint32_t files[3] = { TP_LR_WAD, TP_LR_INF, TP_LR_BIN };
    for (unsigned f = 0; f < 3u; ++f) {                 /* positions found again on loading */
        tp_w32(rec + files[f] + 4u, 0u);
        tp_w32(rec + files[f] + 8u, 0u);
    }
    tp_log(TPL_LEVELSEL, "slot %u now loads custom level %s (%s, code from slot %u)", L->host, L->name, L->wad, L->donor);
    return L->host;
}

void tp_custom_release(void) {
    for (uint32_t slot = TP_SLOT_DEMO1; slot < TP_SLOT_LEVEL1; ++slot)
        if (cl_in(slot) >= 0 && !tp_r32(cl_block(slot) + CL_REACHED)) cl_restore(slot);
}

int tp_custom_has_scenery(void) {
    cl_load();
    for (int i = 0; i < C.n; ++i) if (C.lv[i].scenery[0]) return 1;
    return 0;
}

const char *tp_custom_scenery(void) {
    const int i = cl_in(tp_r32(TP_LEVEL_CUR));
    return i >= 0 && C.lv[i].scenery[0] ? C.lv[i].scenery : NULL;
}

const char *tp_custom_active(uint32_t slot) {
    const int i = cl_in(slot);
    return i >= 0 ? C.lv[i].name : NULL;
}

/* What is found in a custom level isn't the game's own. The save record has eight bytes a level (what is found there,
 * medals), and the game's percentage and its count of tokens, which opens the hub's doors, add up all 18 entries, the
 * spare slots' too. So those are emptied once the level is left. A card saved in such a level by an older version is
 * put right the same way: it loads into the hub. Not while a demo runs: it plays with a save of its own. */
static void cl_record_frame(uint32_t cur) {
    if (cur != TP_SLOT_HUB && (cur < TP_SLOT_LEVEL1 || cur > TP_SLOT_LEVEL14)) return;
    for (uint32_t slot = TP_SLOT_DEMO1; slot < TP_SLOT_LEVEL1; ++slot) {
        const uint32_t entry = CL_RECORD + 8u * (slot - 1u);
        if (!tp_r32(entry) && !tp_r32(entry + 4u)) continue;
        tp_w32(entry, 0u);
        tp_w32(entry + 4u, 0u);
        tp_log(TPL_LEVELSEL, "slot %u's entry in the save record emptied: a custom level's finds don't count", slot);
    }
}

void tp_custom_frame(void) {
    const uint32_t cur = tp_r32(TP_LEVEL_CUR);
    if (C.n) cl_record_frame(cur);
    for (uint32_t slot = TP_SLOT_DEMO1; C.n && slot < TP_SLOT_LEVEL1; ++slot) {
        if (cl_in(slot) < 0) continue;
        const uint32_t reached = cl_block(slot) + CL_REACHED;
        if (cur == slot) tp_w32(reached, 1u);
        else if (cur != TP_SLOT_NONE && tp_r32(reached)) cl_restore(slot);
    }
}
