/* tp_customlevels.c - custom levels from packages.
 *
 * A package declares a level as a record (manifest format 7):
 *   [[record]]
 *   kind  = "level"
 *   name  = "mylevel"                 the menus' label (24 characters at most)
 *   wad   = "\\D1\\MYLEVEL.WAD;1"      its own files, added to the disc with [[disc_file]]
 *   inf   = "\\D1\\MYLEVEL.INF;1"
 *   donor = 6                         the level slot whose code runs it (5-18, Level 1-14)
 *   host  = 4                         optional: the spare slot it loads through (2-4, an
 *                                     attract demo's; default 4, the Montressor 2 demo)
 *
 * The game finds a slot's files and code through its level-table record (0x54 bytes per
 * slot, tp_game.h TP_LR_*). Picking a custom level writes the host slot's record: the
 * donor's record - its BIN, entry point, loading screen and the rest - with the level's own
 * WAD, INF, name and placement file, and the cached disc positions cleared so the game looks
 * every file up again. The game finds the files inside a WAD by two names: <record name>.PAK
 * (pakfile.c, called with the record's name at 0x8005C17C) and the record's placement file,
 * and <WAD name>.VOF and .C00-.C03 (the opened WAD's own name with its extension swapped,
 * 0x80075460). So the name is the WAD's ("TESTROOM") and the placement file "TESTROOM.LPF",
 * as the level builder names the files in a level's WAD.
 * The record's intro movie is cleared: the donor's is the donor's own (the level start plays
 * the slot's movie, 0x8001B3B4; Levels 1 and 2 both have SEQ01, which every custom level
 * played before it).
 * The menus then go to the host slot as for any level (and keep it playable, as for a picked
 * demo). Once the level has been reached and left, the host's own record is written back,
 * so the stock demo is unchanged. Any number of custom levels can be installed; one is
 * loaded at a time. */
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
#define CL_WORDS      (TP_LR_SIZE / 4u)

typedef struct {
    char name[CL_NAME_MAX + 1u];
    char id[12], lpf[16];          /* the WAD's base name ("TESTROOM"), its placement file */
    char wad[CL_PATH_MAX], inf[CL_PATH_MAX];
    uint32_t donor, host;
    uint32_t guest;                /* guest copies of id, lpf, wad, inf (0 until first picked) */
} cl_level;

static struct {
    int seen, n;                   /* records seen (read again if that changes), valid levels */
    cl_level lv[CL_MAX];
    int active;                    /* the level in its host's record, -1 for none */
    uint32_t host;
    uint32_t saved[CL_WORDS];      /* the host's own record */
    int reached;
} C = { -1, 0, {{{0}}}, -1, 0, {0}, 0 };

static int cl_field(int i, const char *key, char *out, uint32_t n) {
    return psx_mod_record_field("level", i, key, out, n) && out[0];
}

static int cl_path_ok(const char *p) {
    const size_t n = strlen(p);
    return n > 4u && n < CL_PATH_MAX && p[0] == '\\' && strcmp(p + n - 2u, ";1") == 0;
}

static void cl_load(void) {
    const int count = psx_mod_record_count("level");
    if (count == C.seen || C.active >= 0) return;      /* records are fixed once the game runs */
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

static void cl_restore(void) {
    if (C.active < 0) return;
    const uint32_t rec = TP_LR(C.host);
    for (uint32_t k = 0; k < CL_WORDS; ++k) tp_w32(rec + 4u * k, C.saved[k]);
    tp_log(TPL_LEVELSEL, "slot %u loads its own level again", C.host);
    C.active = -1;
}

uint32_t tp_custom_prepare(int i) {
    cl_load();
    if (i < 0 || i >= C.n) return 0;
    cl_level *L = &C.lv[i];
    if (!L->guest) {                                    /* name, placement file, WAD and INF in guest RAM */
        L->guest = psx_mod_alloc_guest_memory(28u + 2u * CL_PATH_MAX, 4u);
        if (!L->guest) { tp_log(TPL_LEVELSEL, "custom level %s: no guest memory", L->name); return 0; }
        tp_write_string(L->guest, L->id, 12u);
        tp_write_string(L->guest + 12u, L->lpf, 16u);
        tp_write_string(L->guest + 28u, L->wad, CL_PATH_MAX);
        tp_write_string(L->guest + 28u + CL_PATH_MAX, L->inf, CL_PATH_MAX);
    }
    cl_restore();                                       /* an earlier pick goes back first */
    const uint32_t rec = TP_LR(L->host), donor = TP_LR(L->donor);
    for (uint32_t k = 0; k < CL_WORDS; ++k) C.saved[k] = tp_r32(rec + 4u * k);
    for (uint32_t k = 0; k < CL_WORDS; ++k) tp_w32(rec + 4u * k, tp_r32(donor + 4u * k));
    tp_w32(rec + TP_LR_NAME, L->guest);
    tp_w32(rec + TP_LR_LPF, L->guest + 12u);
    tp_w32(rec + TP_LR_WAD, L->guest + 28u);
    tp_w32(rec + TP_LR_INF, L->guest + 28u + CL_PATH_MAX);
    tp_w32(rec + TP_LR_MOVIE, 0u);                      /* no intro movie (above) */
    static const uint32_t files[3] = { TP_LR_WAD, TP_LR_INF, TP_LR_BIN };
    for (unsigned f = 0; f < 3u; ++f) {                 /* positions found again on loading */
        tp_w32(rec + files[f] + 4u, 0u);
        tp_w32(rec + files[f] + 8u, 0u);
    }
    C.active = i;
    C.host = L->host;
    C.reached = 0;
    tp_log(TPL_LEVELSEL, "slot %u now loads custom level %s (%s, code from slot %u)", L->host, L->name, L->wad, L->donor);
    return L->host;
}

void tp_custom_release(void) {
    if (C.active >= 0 && !C.reached) cl_restore();
}

const char *tp_custom_active(uint32_t slot) {
    return (C.active >= 0 && slot == C.host) ? C.lv[C.active].name : NULL;
}

void tp_custom_frame(void) {
    if (C.active < 0) return;
    const uint32_t cur = tp_r32(TP_LEVEL_CUR);
    if (cur == C.host) C.reached = 1;
    else if (C.reached && cur != TP_SLOT_NONE) cl_restore();
}
