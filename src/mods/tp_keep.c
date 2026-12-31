/* tp_keep.c - see tp_keep.h.
 * The copies: when the game starts, a memory card with saves on it that differs from its newest copy is copied into the folder
 * backup beside it, named by the day and time; the newest ten of each card stay. So a save that went wrong is never the only one,
 * and nothing is written while somebody plays.
 * The picture: what the window shows, as a PNG in the folder screenshots. The renderer writes it with its next picture. */
#include "tp_keep.h"
#include "tp_log.h"
#include "tp_platform.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CARD_BYTES 0x20000
#define COPIES 10
extern const char *memcard_file(int card);          /* the framework's: the file behind a slot, "" if there is none */
extern int present_shot_request(const char *path), present_shot_seq(void), present_shot_ok(void);

static char root[600];
void tp_keep_set_root(const char *dir) { snprintf(root, sizeof root, "%s", dir ? dir : ""); }

static void stamp(char *out, size_t cap) {
    const time_t now = time(NULL);
    const struct tm *t = localtime(&now);
    if (!t || !strftime(out, cap, "%Y-%m-%d %H-%M-%S", t)) snprintf(out, cap, "%lld", (long long)now);
}

/* ---------------------------------------------------------------------------- the memory cards -- */

typedef struct { int n; char oldest[80], newest[80]; } copies;      /* the names sort by their day and time */
static void seen(const char *name, void *ctx) {
    copies *c = ctx;
    const size_t n = strlen(name);
    if (n < 5 || n >= sizeof c->oldest || strcmp(name + n - 4, ".mcd") != 0) return;
    if (!c->n || strcmp(name, c->oldest) < 0) snprintf(c->oldest, sizeof c->oldest, "%s", name);
    if (!c->n || strcmp(name, c->newest) > 0) snprintf(c->newest, sizeof c->newest, "%s", name);
    ++c->n;
}

static uint8_t *read_card(const char *path) {
    long long when = 0, size = 0;
    uint8_t *data = NULL;
    FILE *f;
    if (!tp_file_info(path, &when, &size) || size != CARD_BYTES || !(f = tp_fopen(path, "rb"))) return NULL;
    if ((data = malloc(CARD_BYTES)) != NULL && fread(data, 1, CARD_BYTES, f) != CARD_BYTES) { free(data); data = NULL; }
    fclose(f);
    return data;
}

static int has_saves(const uint8_t *card) {         /* the card's directory: 15 entries of 128 bytes, 0x51 = a save begins here */
    if (card[0] != 'M' || card[1] != 'C') return 0;
    for (int i = 1; i <= 15; ++i) if (card[128 * i] == 0x51) return 1;
    return 0;
}

static void keep_card(int slot) {
    const char *file = memcard_file(slot);
    char dir[700], path[800], tmp[810], name[16], when[40];
    copies c = { 0 };
    uint8_t *now, *last;
    if (!file || !file[0] || !(now = read_card(file))) return;
    snprintf(dir, sizeof dir, "%s", file);
    char *cut = strrchr(dir, '/'), *cut2 = strrchr(dir, '\\');
    if (cut2 && (!cut || cut2 > cut)) cut = cut2;
    snprintf(cut ? cut + 1 : dir, sizeof dir - (size_t)(cut ? cut + 1 - dir : 0), "backup/");
    snprintf(name, sizeof name, "card%d ", slot + 1);
    if (has_saves(now)) {
        tp_list_dir(dir, name, seen, &c);
        snprintf(path, sizeof path, "%s%s", dir, c.newest);
        last = c.n ? read_card(path) : NULL;
        if (!last || memcmp(now, last, CARD_BYTES) != 0) {
            stamp(when, sizeof when);
            snprintf(path, sizeof path, "%s%s%s.mcd", dir, name, when);
            snprintf(tmp, sizeof tmp, "%s.tmp", path);
            FILE *f = tp_make_dir(dir) ? tp_fopen(tmp, "wb") : NULL;
            int ok = f && fwrite(now, 1, CARD_BYTES, f) == CARD_BYTES;
            if (f && fclose(f) != 0) ok = 0;
            if (ok && tp_replace_file(tmp, path)) {
                tp_log(TPL_WATCH, "memory card %d copied: backup/%s%s.mcd", slot + 1, name, when);
                for (int guard = 0; guard < 100; ++guard) {         /* the oldest go, ten stay */
                    memset(&c, 0, sizeof c);
                    tp_list_dir(dir, name, seen, &c);
                    if (c.n <= COPIES) break;
                    snprintf(path, sizeof path, "%s%s", dir, c.oldest);
                    if (!tp_remove(path)) break;
                }
            } else {
                tp_remove(tmp);
                tp_log(TPL_WATCH, "memory card %d could not be copied to %s", slot + 1, dir);
            }
        }
        free(last);
    }
    free(now);
}

void tp_keep_cards(void) { keep_card(0); keep_card(1); }

/* --------------------------------------------------------------------------------- the picture -- */

void tp_keep_frame(void) {
    static tp_edge f9;
    static int started, waits, before;
    if (!started) { started = 1; tp_keep_cards(); }     /* the cards are in by now, and nothing has written to them yet */
    if (waits && present_shot_seq() != before) {
        waits = 0;
        if (present_shot_ok()) tp_note(2500, "Picture saved in the screenshots folder");
        else tp_note(4000, "The picture could not be saved");
    }
    if (!tp_key_pressed(TP_KEY_F9, &f9) || waits) return;
    char dir[640], path[760], when[40];
    long long t, n;
    snprintf(dir, sizeof dir, "%sscreenshots/", root);
    stamp(when, sizeof when);
    snprintf(path, sizeof path, "%sTreasure Planet %s.png", dir, when);
    for (int i = 2; i < 10 && tp_file_info(path, &t, &n); ++i) snprintf(path, sizeof path, "%sTreasure Planet %s (%d).png", dir, when, i);
    before = present_shot_seq();
    waits = tp_make_dir(dir) && present_shot_request(path);
    if (!waits) tp_note(4000, "The picture could not be saved");
}
