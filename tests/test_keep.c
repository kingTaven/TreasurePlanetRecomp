/* test_keep.c - copies of the memory cards and the picture key (tp_keep.c): when a card is copied and when not, that ten copies
 * stay, what F9 asks the renderer for and what it says after. The framework's part is faked; the files are real ones. */
#include "tp_test.h"
#include "tp_keep.h"
#include "tp_platform.h"
#include <stdio.h>
#include <string.h>

#define DIR "keep_test/"
#define CARD DIR "card1.mcd"
static const char *fake_card[2];
const char *memcard_file(int card) { return fake_card[card]; }
static char fake_shot[800];
static int fake_shots, fake_shot_ok = 1, fake_no_shot;
int present_shot_request(const char *path) { if (fake_no_shot) return 0; snprintf(fake_shot, sizeof fake_shot, "%s", path); return 1; }
int present_shot_seq(void) { return fake_shots; }
int present_shot_ok(void) { return fake_shot_ok; }

static void write_card(int saves, int mark) {
    static unsigned char b[0x20000];
    memset(b, 0, sizeof b);
    b[0] = 'M'; b[1] = 'C';
    for (int i = 1; i <= 15; ++i) b[128 * i] = i <= saves ? 0x51 : 0xA0;
    b[0x2000] = (unsigned char)mark;
    FILE *f = fopen(CARD, "wb");
    if (f) { fwrite(b, 1, sizeof b, f); fclose(f); }
}
static void rm(const char *name, void *n) { char p[300]; snprintf(p, sizeof p, DIR "backup/%s", name); tp_remove(p); ++*(int *)n; }
static void count(const char *name, void *n) { (void)name; ++*(int *)n; }
static int copies_now(void) { int n = 0; tp_list_dir(DIR "backup/", "card1 ", count, &n); return n; }
static void old_copy(int day) { char p[200]; snprintf(p, sizeof p, DIR "backup/card1 2020-01-%02d 10-00-00.mcd", day); FILE *f = fopen(p, "wb"); if (f) { fputs("old", f); fclose(f); } }
static int there(const char *p) { long long t, n; return tp_file_info(p, &t, &n); }
static void press(void) { fake_key(TP_KEY_F9, 1); tp_keep_frame(); fake_key(TP_KEY_F9, 0); tp_keep_frame(); }

void test_keep(void) {
    int n = 0;
    tp_make_dir(DIR);
    tp_list_dir(DIR "backup/", "", rm, &n);
    tp_remove(CARD);
    fake_card[0] = CARD; fake_card[1] = "";

    tp_keep_cards();
    CHECK(copies_now() == 0, "no card: nothing");
    write_card(0, 1); tp_keep_cards();
    CHECK(copies_now() == 0, "a card without saves isn't copied");
    write_card(1, 1); tp_keep_cards();
    CHECK(copies_now() == 1, "a card with a save is");
    tp_keep_cards();
    CHECK(copies_now() == 1, "...once, as long as nothing changes");
    n = 0; tp_list_dir(DIR "backup/", "", rm, &n);
    for (int d = 1; d <= 12; ++d) old_copy(d);
    write_card(2, 2); tp_keep_cards();
    CHECK(copies_now() == 10, "ten copies stay (%d)", copies_now());
    CHECK(!there(DIR "backup/card1 2020-01-03 10-00-00.mcd") && there(DIR "backup/card1 2020-01-04 10-00-00.mcd"), "...the newest ones");
    tp_keep_cards();
    CHECK(copies_now() == 10 && there(DIR "backup/card1 2020-01-04 10-00-00.mcd"), "the same card again: nothing changes");

    tp_keep_set_root(DIR);
    press();
    CHECK(strstr(fake_shot, DIR "screenshots/Treasure Planet 2") == fake_shot && strstr(fake_shot, ".png") != NULL, "F9 asks for a picture (%s)", fake_shot);
    fake_shot[0] = '\0'; press();
    CHECK(!fake_shot[0], "a second press waits for the first picture");
    ++fake_shots; tp_keep_frame(); press();
    CHECK(fake_shot[0] != '\0', "after that it takes the next one");
    ++fake_shots; tp_keep_frame();
    fake_no_shot = 1; press(); fake_no_shot = 0; fake_shot[0] = '\0'; press();
    CHECK(fake_shot[0] != '\0', "a renderer that can't doesn't block the key");
    ++fake_shots; fake_shot_ok = 0; tp_keep_frame(); fake_shot_ok = 1;
    tp_keep_set_root("");
}
