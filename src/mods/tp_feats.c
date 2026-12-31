/* tp_feats.c - see tp_feats.h.
 * The game keeps a full record for its memory card (save_record, 0x800C4970): for every level eight bytes, 0 visited,
 * 1 the race medals (1 to 3) or the boss beaten, 3 to 7 the drubloons, tokens, movie clips, pages and crystals found.
 * Each achievement is a rule over that record, looked at twice a second while a level or the hub runs: it doesn't
 * matter when something was found, and a memory card from an older version counts as well. While Invulnerability,
 * Ammo or No Clock is on nothing is given. Kept in achievements.ini beside the program, one line each with the day. */
#include "tp_feats.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_live.h"
#include "tp_log.h"
#include "tp_platform.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

int psx_mod_feature_active(const char *package_id, const char *feature_id);

#define FILE_NAME "achievements.ini"
#define RECORD_LEVELS (0x800C4970u + 0x14u)             /* a level's number there is its slot - 1 (the game's table 0x8001810C) */
enum { MEDALS = 1, DRUBLOONS = 3, TOKENS, CLIPS };
enum { FIND, MEDAL, ANY_MEDAL, WORLD, PERCENT, THE_END };
enum { MONTRESSOR_RACE = 15, SPACEPORT_RACE = 13, LEGACY_RACE = 14, PLANET_RACE = 18, SCROOP = 16, SILVER = 17 };

/* the four worlds: their levels, and all the drubloons there are in them; 8 tokens and 9 movie clips each (hub_unlocks, 0x800AE938) */
static const struct { uint8_t slot[3]; int drubloons; } worlds[4] = {
    { { 5, 6, MONTRESSOR_RACE }, 450 }, { { 7, 8, SPACEPORT_RACE }, 500 }, { { 9, 10, LEGACY_RACE }, 500 }, { { 11, 12, PLANET_RACE }, 550 } };
enum { WORLD_TOKENS = 8, WORLD_CLIPS = 9 };

static const struct { const char *id, *name, *how; int kind, what, need; } feats[TP_FEATS] = {
    { "first-token",        "A Good Start",          "Earn your first token.",                          FIND, TOKENS, 1 },
    { "tokens-16",          "Halfway There",         "Earn 16 of the 32 tokens.",                       FIND, TOKENS, 16 },
    { "tokens-32",          "Every Last Token",      "Earn all 32 tokens.",                             FIND, TOKENS, 32 },
    { "drubloons-1000",     "Deep Pockets",          "Find 1,000 drubloons.",                           FIND, DRUBLOONS, 1000 },
    { "drubloons-2000",     "Nothing Left to Loot",  "Find all 2,000 drubloons.",                       FIND, DRUBLOONS, 2000 },
    { "clips-18",          "Lights, Camera",        "Find 18 of the 36 movie clips.",                FIND, CLIPS, 18 },
    { "clips-36",          "That's a Wrap",         "Find all 36 movie clips.",                      FIND, CLIPS, 36 },
    { "first-medal",        "On the Podium",         "Win a medal in any race.",                        ANY_MEDAL, 0, 1 },
    { "gold-montressor",    "Montressor Gold",       "Win the gold medal in the Montressor Race.",      MEDAL, MONTRESSOR_RACE, 3 },
    { "gold-spaceport",     "Spaceport Gold",        "Win the gold medal in the Spaceport Race.",       MEDAL, SPACEPORT_RACE, 3 },
    { "gold-legacy",        "Legacy Gold",           "Win the gold medal in the Legacy Race.",          MEDAL, LEGACY_RACE, 3 },
    { "gold-planet",        "Treasure Planet Gold",  "Win the gold medal in the Treasure Planet Race.", MEDAL, PLANET_RACE, 3 },
    { "scroop",             "Goodbye, Scroop",       "Beat Scroop.",                                    MEDAL, SCROOP, 1 },
    { "silver",             "Outfoxed Silver",       "Beat Silver.",                                    MEDAL, SILVER, 1 },
    { "all-montressor",     "Montressor Complete",   "Find every token, drubloon and movie clip on Montressor.",      WORLD, 0, 100 },
    { "all-spaceport",      "Spaceport Complete",    "Find every token, drubloon and movie clip at the Spaceport.",   WORLD, 1, 100 },
    { "all-legacy",         "Legacy Complete",       "Find every token, drubloon and movie clip on the Legacy.",      WORLD, 2, 100 },
    { "all-planet",         "Treasure Planet Complete", "Find every token, drubloon and movie clip on Treasure Planet.", WORLD, 3, 100 },
    { "the-end",            "The End",               "Win the last race and see the credits.",          THE_END, 0, 1 },
    { "percent-100",        "The Whole Treasure",    "Reach 100% in one game.",                         PERCENT, 0, 100 },
};

static char day[TP_FEATS][12];                          /* when, "" = not yet */
static int have[TP_FEATS], messages = 1, loaded, known; /* have: how far each is in the game that runs; known: that was read once */
static struct { int feat, count; } news[4];             /* a new one, or how many came at once */
static unsigned news_n;

static char others[24][48];                             /* earned in a newer version, unknown here: written back as they are */
static unsigned others_n;

static void path_of(char *out, size_t n) { snprintf(out, n, "%s%s", tp_exe_dir(), FILE_NAME); }

static void feats_load(void) {
    char path[1024], line[96], id[32], when[12];
    path_of(path, sizeof path);
    FILE *f = tp_fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        int v;
        if (sscanf(line, " messages = %d", &v) == 1) messages = v != 0;
        if (sscanf(line, " %31[a-z0-9-] = %11[0-9-]", id, when) == 2) {
            int k = 0;
            while (k < TP_FEATS && strcmp(feats[k].id, id)) ++k;
            if (k < TP_FEATS) memcpy(day[k], when, sizeof when);
            else if (others_n < sizeof others / sizeof *others && strcmp(id, "messages"))
                snprintf(others[others_n++], sizeof *others, "%s = %s\n", id, when);
        }
    }
    fclose(f);
}
static int feats_save(void) {
    char path[1024], tmp[1040];
    path_of(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = tp_fopen(tmp, "w");
    if (!f) { tp_log(TPL_DEBUG, "could not write %s", tmp); return 0; }
    fprintf(f, "# Treasure Planet Recompiled achievements (written by the game)\nmessages = %d\n", messages);
    for (int k = 0; k < TP_FEATS; ++k) if (day[k][0]) fprintf(f, "%s = %s\n", feats[k].id, day[k]);
    for (unsigned k = 0; k < others_n; ++k) fputs(others[k], f);
    int ok = !ferror(f) && fflush(f) == 0;
    ok = fclose(f) == 0 && ok;
    ok = ok && tp_replace_file(tmp, path);
    if (!ok) { tp_remove(tmp); tp_log(TPL_DEBUG, "could not save %s", path); }
    return ok;
}
static void ready(void) { if (!loaded) { loaded = 1; feats_load(); } }

static int found(unsigned slot, int what) { return tp_r8(RECORD_LEVELS + (slot - 1u) * 8u + (uint32_t)what); }
static int all(int what) {                              /* the 14 levels: a custom level sits in a demo's place, before them */
    int n = 0;
    for (unsigned s = TP_SLOT_LEVEL1; s <= TP_SLOT_LEVEL14; ++s) n += found(s, what);
    return n;
}
static int least(int a, int b) { return a < b ? a : b; }

static int how_far(int k) {
    const int what = feats[k].what;
    switch (feats[k].kind) {
    case FIND: return all(what);
    case MEDAL: return found((unsigned)what, MEDALS);
    case ANY_MEDAL: return found(MONTRESSOR_RACE, MEDALS) | found(SPACEPORT_RACE, MEDALS) | found(LEGACY_RACE, MEDALS) | found(PLANET_RACE, MEDALS) ? 1 : 0;
    case WORLD: {
        int n[3] = { 0, 0, 0 };
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) n[j] += found(worlds[what].slot[i], DRUBLOONS + j);
        const int d = least(n[0], worlds[what].drubloons), t = least(n[1], WORLD_TOKENS), b = least(n[2], WORLD_CLIPS);
        if (d == worlds[what].drubloons && t == WORLD_TOKENS && b == WORLD_CLIPS) return 100;
        return least(99, 100 * (d / 10 + t + b) / (worlds[what].drubloons / 10 + WORLD_TOKENS + WORLD_CLIPS)); }
    case PERCENT:                                       /* the game's own sum (record_percent, 0x80071F78) */
        return least(100, all(DRUBLOONS) / 100 + all(TOKENS) + all(CLIPS) + (found(SCROOP, MEDALS) ? 6 : 0) + (found(SILVER, MEDALS) ? 6 : 0));
    default: return 0;
    }
}

int tp_feats_helped(void) {
    static const char *const practice[] = { "invuln", "ammo", "no-race-clock" };        /* what wins things for a player */
    for (size_t i = 0; i < sizeof practice / sizeof *practice; ++i) {
        const int live = tp_live_get("treasureplanet.debug", practice[i]);
        if (live >= 0 ? live : psx_mod_feature_active("treasureplanet.debug", practice[i])) return 1;
    }
    return 0;
}

static void give(const int *now, int n) {
    char today[12] = "0000-00-00";
    const time_t t = time(NULL);
    const struct tm *tm = localtime(&t);
    if (tm) strftime(today, sizeof today, "%Y-%m-%d", tm);
    for (int i = 0; i < n; ++i) {
        memcpy(day[now[i]], today, sizeof today);
        tp_log(TPL_DEBUG, "achievement: %s", feats[now[i]].name);
    }
    (void)feats_save();
    if (!messages) return;
    for (int i = 0; i < (n > 2 ? 1 : n) && news_n < 4u; ++i) { news[news_n].feat = now[i]; news[news_n++].count = n > 2 ? n : 1; }
}

void tp_feats_frame(void) {
    static uint32_t frames, slot_was = TP_SLOT_NONE, tick_was, last_level;
    static int steady;
    if (++frames % 32u) return;
    ready();
    const uint32_t slot = tp_r32(TP_LEVEL_CUR), tick = tp_r32(TP_GAME_TICK);
    const int runs = slot == slot_was && tick != tick_was, plays = slot == TP_SLOT_HUB || (slot >= TP_SLOT_LEVEL1 && slot <= TP_SLOT_LEVEL14);
    steady = runs ? steady + 1 : 0;
    slot_was = slot;
    tick_was = tick;
    const int ends = slot == TP_SLOT_CREDITS && last_level == TP_SLOT_LEVEL14 && found(PLANET_RACE, MEDALS);
    if (steady < 2 || (!plays && !ends)) return;        /* a second into it: the record is whole */
    if (plays) last_level = slot;
    if (tp_feats_helped()) return;
    int now[TP_FEATS], n = 0;
    for (int k = 0; k < TP_FEATS; ++k) {
        if (feats[k].kind == THE_END) have[k] = ends;
        else if (plays) have[k] = how_far(k);
        if (!day[k][0] && have[k] >= feats[k].need) now[n++] = k;
    }
    known = 1;
    if (n) give(now, n);
}

const char *tp_feat_name(int n) { return n >= 0 && n < TP_FEATS ? feats[n].name : ""; }
void tp_feat_how(int n, char *out, size_t cap) {
    ready();
    if (n < 0 || n >= TP_FEATS) { snprintf(out, cap, "%s", ""); return; }
    snprintf(out, cap, "%s%s%s%s", feats[n].how, day[n][0] ? " Earned on " : "", day[n], day[n][0] ? "." : "");
}
int tp_feat_state(int n, char *out, size_t cap) {
    ready();
    if (n < 0 || n >= TP_FEATS) { snprintf(out, cap, "%s", ""); return 0; }
    const int kind = feats[n].kind, need = feats[n].need, at = least(have[n], need);
    if (day[n][0]) { snprintf(out, cap, "Done"); return 1; }
    if (!known || need == 1 || kind == MEDAL) snprintf(out, cap, "-");
    else if (kind == WORLD || kind == PERCENT) snprintf(out, cap, "%d%%", at);
    else snprintf(out, cap, "%d of %d", at, need);
    return 0;
}
int tp_feats_done(void) { int n = 0; ready(); for (int k = 0; k < TP_FEATS; ++k) n += day[k][0] != 0; return n; }

int tp_feats_news(char *head, size_t head_cap, char *text, size_t text_cap) {
    if (!news_n) return 0;
    if (news[0].count > 1) {
        snprintf(head, head_cap, "%d achievements", news[0].count);
        snprintf(text, text_cap, "from what this game has done so far");
    } else {
        snprintf(head, head_cap, "Achievement: %s", feats[news[0].feat].name);
        snprintf(text, text_cap, "%s", feats[news[0].feat].how);
    }
    memmove(news, news + 1, sizeof news - sizeof *news);
    --news_n;
    return 1;
}
int tp_feats_messages_get(void) { ready(); return messages; }
int tp_feats_messages_put(int on) {
    ready();
    if ((on != 0) == messages) return 1;
    messages = on != 0;
    return feats_save();
}
