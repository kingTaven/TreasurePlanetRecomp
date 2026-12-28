/* test_report.c - crash reports (tp_report.c): the user's and the PC's names come out of every file,
 * the zip opens in any unzip tool, a run that ended on an error is reported at the next start (one
 * that just stopped is not), and the kernel watch puts the BIOS call vectors back. The files are
 * real, in build-tests/report_test. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_report.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <wchar.h>
#include <sys/utime.h>
#else
#include <utime.h>
#endif

#define RT "report_test/"

static void put(const char *rel, const char *text) {
    char p[256];
    snprintf(p, sizeof p, RT "%s", rel);
    FILE *f = fopen(p, "wb");
    if (f) { fputs(text, f); fclose(f); }
    /* Stamped with this program's "now": the report takes only files newer than the run's start, and WSL
     * writing to a Windows drive gets Windows' file times, which can run behind its own clock. */
    struct utimbuf t;
    t.actime = t.modtime = time(NULL);
    utime(p, &t);
}

static uint8_t *get(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc((size_t)len + 1u);
    *n = b ? fread(b, 1, (size_t)len, f) : 0u;
    if (b) b[*n] = 0;
    fclose(f);
    return b;
}

static void rm_each(const char *name, void *ctx) {
    char p[300];
    snprintf(p, sizeof p, "%s%s", (const char *)ctx, name);
    remove(p);
}
static void wipe(void) {
    tp_list_dir(RT "logs/", "", rm_each, (void *)RT "logs/");
    tp_list_dir(RT "crash-reports/", "", rm_each, (void *)RT "crash-reports/");
    tp_list_dir(RT, "", rm_each, (void *)RT);
}

typedef struct { char names[24][64]; int n; } zips;
static void zip_seen(const char *name, void *ctx) {
    zips *z = (zips *)ctx;
    if (z->n < 24) snprintf(z->names[z->n++], 64, "%s", name);
}
static int count_zips(zips *z) {
    z->n = 0;
    tp_list_dir(RT "crash-reports/", "crash-", zip_seen, z);
    return z->n;
}

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

typedef struct { char name[96]; const uint8_t *data; uint32_t n; int ok; } zent;
static int unzip(const uint8_t *z, size_t n, zent *out, int max) {   /* stored entries; -1 if malformed */
    if (n < 22u || rd32(z + n - 22u) != 0x06054B50u) return -1;
    const uint8_t *e = z + n - 22u;
    const unsigned count = rd16(e + 10);
    const uint8_t *d = z + rd32(e + 16);
    int k = 0;
    for (unsigned i = 0; i < count && k < max; ++i) {
        if (rd32(d) != 0x02014B50u) return -1;
        const unsigned method = rd16(d + 10), nl = rd16(d + 28), xl = rd16(d + 30), cl = rd16(d + 32);
        const uint32_t crc = rd32(d + 16), cs = rd32(d + 20), us = rd32(d + 24), off = rd32(d + 42);
        const uint8_t *h = z + off;
        if (rd32(h) != 0x04034B50u) return -1;
        zent *o = &out[k++];
        snprintf(o->name, sizeof o->name, "%.*s", (int)nl, (const char *)(d + 46));
        o->data = h + 30u + rd16(h + 26) + rd16(h + 28);
        o->n = us;
        o->ok = method == 0u && cs == us && tp_crc32(o->data, us) == crc;
        d += 46u + nl + xl + cl;
    }
    return k;
}
static const zent *entry(const zent *e, int n, const char *name) {
    for (int i = 0; i < n; ++i) if (strcmp(e[i].name, name) == 0) return &e[i];
    return NULL;
}
static int has(const zent *e, const char *text) {          /* entries are NUL-free text */
    char *s = (char *)malloc(e->n + 1u);
    if (!s) return 0;
    memcpy(s, e->data, e->n);
    s[e->n] = 0;
    const int found = strstr(s, text) != NULL;
    free(s);
    return found;
}
static int logged(const char *text) {
    for (unsigned i = 0; i < 12u && tp_log_recent(i); ++i) if (strstr(tp_log_recent(i), text)) return 1;
    return 0;
}

void test_report(void) {
    tt_section("crash reports: the user's and the PC's names come out of every path");
    const char *in = "C:\\Users\\Zoe Q\\Downloads\\TPR and C:\\\\Users\\\\zoe q\\\\x and C:/Users/ZOE Q/y; "
                     "D:\\Games\\TPR on ZOEPC; Zoeppritz, Zoe Q.";
    size_t n;
    char *out = tp_report_scrub(in, strlen(in), "Zoe Q", "ZOEPC", &n);
    const char *want = "C:\\Users\\<user>\\Downloads\\TPR and C:\\\\Users\\\\<user>\\\\x and C:/Users/<user>/y; "
                       "D:\\Games\\TPR on <pc>; Zoeppritz, <user>.";
    CHECK(out && strcmp(out, want) == 0 && n == strlen(want), "scrubbed: %s", out ? out : "(null)");
    free(out);
    in = "C:\\Users\\Al\\TPR, Also Al";
    out = tp_report_scrub(in, strlen(in), "Al", "", &n);
    CHECK(out && strcmp(out, "C:\\Users\\<user>\\TPR, Also Al") == 0, "a short name only in paths: %s", out ? out : "(null)");
    free(out);
    in = "C:\\Users\\kim\\TPR and C:\\\\Users\\\\Bob Smith\\\\x and \"C:/Users/Chlo\xC3\xAB\" and C:/Users/Public/y and "
         "C:\\Users\\Default\\z";
    out = tp_report_scrub(in, strlen(in), "kimberly", "", &n);
    want = "C:\\Users\\<user>\\TPR and C:\\\\Users\\\\<user>\\\\x and \"C:/Users/<user>\" and C:/Users/Public/y and "
           "C:\\Users\\Default\\z";
    CHECK(out && strcmp(out, want) == 0, "any folder under \\Users\\ (a renamed account's, another encoding), "
          "not Windows' shared ones: %s", out ? out : "(null)");
    free(out);
    in = "/home/zoe/Games/TPR and /var/home/Zoe Q/x and \"/home/deck/.local/share\" and /homebrew/y and /home/";
    out = tp_report_scrub(in, strlen(in), "zoe", "", &n);
    want = "/home/<user>/Games/TPR and /var/home/<user>/x and \"/home/<user>/.local/share\" and /homebrew/y and /home/";
    CHECK(out && strcmp(out, want) == 0, "Linux: any folder under /home/ (Bazzite's /var/home/ too): %s", out ? out : "(null)");
    free(out);
    in = "disc /run/media/jo/TP DISC/tp.cue and /media/al/usb/x and /mediafiles/y";
    out = tp_report_scrub(in, strlen(in), "jo", "", &n);
    want = "disc /run/media/<user>/TP DISC/tp.cue and /media/<user>/usb/x and /mediafiles/y";
    CHECK(out && strcmp(out, want) == 0, "Linux: removable drives under /media/<name> and /run/media/<name>: %s", out ? out : "(null)");
    free(out);

    tt_section("crash reports: files in a folder named outside plain ASCII (C:\\Users\\Chlo\xC3\xAB)");
    tp_make_dir("report_test");
    const char *dir = "report_test/Chlo\xC3\xAB";               /* UTF-8, as tp_exe_dir() gives it */
    CHECK(tp_make_dir(dir), "the folder made");
    char fp[300];
    snprintf(fp, sizeof fp, "%s/a.txt", dir);
    FILE *uf = tp_fopen(fp, "wb");
    if (uf) { fputs("hello", uf); fclose(uf); }
    long long fsz = 0;
    CHECK(uf && tp_file_info(fp, NULL, &fsz) && fsz == 5, "written and found (%lld bytes)", fsz);
#ifdef _WIN32
    FILE *wf = _wfopen(L"report_test\\Chlo\u00EB\\a.txt", L"rb");    /* the name on disk is the real one */
    CHECK(wf != NULL, "under its real name, not the UTF-8 bytes read as ANSI");
    if (wf) fclose(wf);
#endif
    zips found = { .n = 0 };
    char sub[300];
    snprintf(sub, sizeof sub, "%s/", dir);
    tp_list_dir(sub, "", zip_seen, &found);
    char fp2[300], full[600] = "";
    snprintf(fp2, sizeof fp2, "%s/b.txt", dir);
    CHECK(found.n == 1 && strcmp(found.names[0], "a.txt") == 0, "listed");
    CHECK(tp_rename(fp, fp2) && tp_full_path(fp2, full, sizeof full) && strstr(full, "Chlo\xC3\xAB") != NULL,
          "renamed, its full path in UTF-8 (%s)", full);
    /* A settings file put in place over an older one (tp_replace_file), in the same non-ASCII folder. */
    char fp3[300];
    snprintf(fp3, sizeof fp3, "%s/c.ini", dir);
    FILE *of = tp_fopen(fp2, "wb");
    if (of) { fputs("old settings", of); fclose(of); }
    FILE *nf = tp_fopen(fp3, "wb");
    if (nf) { fputs("new", nf); fclose(nf); }
    long long rsz = 0;
    CHECK(tp_replace_file(fp3, fp2) && tp_file_info(fp2, NULL, &rsz) && rsz == 3 && !tp_file_info(fp3, NULL, NULL),
          "a file put in place over an existing one replaces it whole (%lld bytes)", rsz);
    CHECK(!tp_replace_file(fp3, fp2) && tp_file_info(fp2, NULL, &rsz) && rsz == 3,
          "a missing source fails and leaves the file there as it was");
    CHECK(tp_remove(fp2) && !tp_file_info(fp2, NULL, NULL), "removed");
#ifdef _WIN32
    _wrmdir(L"report_test\\Chlo\u00EB");
#endif

    tt_section("crash reports: a zip any unzip tool opens");
    tp_make_dir("report_test");
    tp_make_dir(RT "logs");
    wipe();
    tp_zip z;
    memset(&z, 0, sizeof z);
    char big[3000];
    for (int i = 0; i < 2999; ++i) big[i] = (char)('a' + i % 26);
    big[2999] = 0;
    tp_zip_add(&z, "a.txt", "hello", 5, (long long)time(NULL));
    tp_zip_add(&z, "dir/b.txt", big, 2999, (long long)time(NULL));
    CHECK(tp_zip_save(&z, RT "t.zip"), "written");
    uint8_t *zb = get(RT "t.zip", &n);
    zent e[16];
    int ne = zb ? unzip(zb, n, e, 16) : -1;
    CHECK(ne == 2 && strcmp(e[0].name, "a.txt") == 0 && e[0].ok && e[0].n == 5 && memcmp(e[0].data, "hello", 5) == 0
          && strcmp(e[1].name, "dir/b.txt") == 0 && e[1].ok && e[1].n == 2999 && memcmp(e[1].data, big, 2999) == 0,
          "two entries read back, CRCs right (%d)", ne);
    free(zb);
    remove(RT "t.zip");

    tt_section("crash reports: a run that ended on an error is reported at the next start, names taken out");
    wipe();
    tp_report_set_root(RT);
    tp_report_set_names("Zoe", "ZOEPC");
    tp_report_add_name("Chlo\xC3\xAB");                      /* another user's name in UTF-8 ... */
    tp_report_add_name("Chlo\xEB");                          /* ... and in the ANSI code page */
    tp_report_reset();
    fake_set_exe_dir(RT);
    char mark[64];
    snprintf(mark, sizeof mark, "pid 999\nstart %lld\n", (long long)time(NULL) - 100);
    put("logs/session.txt", mark);
    put("logs/last_run.log", "tpgame: hello from C:\\Users\\Zoe\\TPR\nChlo\xC3\xAB and Chlo\xEB were here\n");
    put("psx_last_run_report.json", "{\n  \"reason\": \"DISPATCH FATAL: misaligned target 0x00B267E3  aligned form: 0x00B267E0\",\n"
                                     "  \"module\": \"C:\\\\Users\\\\Zoe\\\\TPR\\\\x.exe\"\n}\n");
    put("psx_game_version.txt", "0.1.2\n");
    put("settings.toml", "[disc]\npath = \"C:/Users/Zoe/Games/tp.cue\"\n");
    const char *asked = NULL;
    const int asks0 = fake_report_asks(NULL);
    fake_report_wanted(1);
    fake_alive_pid(0);
    tp_report_start();
    fake_report_wanted(0);
    const int asks1 = fake_report_asks(&asked);
    CHECK(asks1 == asks0 + 1 && strstr(asked, "did not close normally") && strstr(asked, "DISPATCH FATAL: misaligned target 0x00B267E3 aligned form"),
          "the player is asked once, with the reason: %s", asked ? asked : "(none)");
    zips zl;
    CHECK(count_zips(&zl) == 1, "one zip in crash-reports (%d)", zl.n);
    CHECK(asked && strstr(asked, "https://github.com/kingTaven/TreasurePlanetRecomp/issues\n") && strstr(asked, "1. Press Yes")
          && strstr(asked, "Drag the zip") && strstr(asked, "Press No to report it later"),
          "the message gives the issues page and the steps: %s", asked ? asked : "(none)");
    size_t hn = 0;
    uint8_t *how = get(RT "crash-reports/HOW TO REPORT.txt", &hn);
    CHECK(how && strstr((char *)how, "1. Open https://github.com/kingTaven/TreasurePlanetRecomp/issues\r\n")
          && strstr((char *)how, "Drag the zip") && !strstr((char *)how, "Zoe"),
          "HOW TO REPORT.txt beside the zip, with the address and the steps");
    free(how);
    char zp[300];
    snprintf(zp, sizeof zp, RT "crash-reports/%s", zl.n ? zl.names[0] : "?");
    zb = get(zp, &n);
    ne = zb ? unzip(zb, n, e, 16) : -1;
    const zent *about = ne > 0 ? entry(e, ne, "about.txt") : NULL, *lg = ne > 0 ? entry(e, ne, "last_run.log") : NULL;
    const zent *rep = ne > 0 ? entry(e, ne, "framework/psx_last_run_report.json") : NULL;
    const zent *set = ne > 0 ? entry(e, ne, "settings/settings.toml") : NULL;
    CHECK(about && lg && rep && set && about->ok && lg->ok && rep->ok && set->ok, "about, the log, the framework's report, the settings (%d entries)", ne);
    CHECK(about && has(about, "DISPATCH FATAL") && has(about, "0.1.2") && has(about, "Test GPU"), "about.txt: what happened, the version, the PC");
    CHECK(lg && has(lg, "C:\\Users\\<user>\\TPR") && !has(lg, "Zoe"), "the user name is out of the log");
    CHECK(lg && has(lg, "<user> and <user> were here") && !has(lg, "Chlo"), "in each of its forms");
    CHECK(rep && has(rep, "C:\\\\Users\\\\<user>\\\\TPR") && !has(rep, "Zoe"), "and out of the framework's report");
    CHECK(set && has(set, "C:/Users/<user>/Games") && !has(set, "Zoe"), "and out of the settings");
    free(zb);
    uint8_t *prev = get(RT "logs/previous_run.log", &n), *now = get(RT "logs/session.txt", &n);
    CHECK(prev && strstr((char *)prev, "hello from") && now && strstr((char *)now, "pid 4242"), "the old log kept as previous_run.log, this run marked");
    free(prev);
    free(now);

    tt_section("crash reports: a run that just stopped (nothing went wrong in it) is not reported");
    remove(RT "psx_last_run_report.json");
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();                       /* the marker above is this test's own id: not running any more */
    fake_report_wanted(0);
    CHECK(fake_report_asks(NULL) == asks1 && count_zips(&zl) == 1, "no message, no zip");
    CHECK(logged("nothing went wrong in it"), "a line in the log instead");

    tt_section("crash reports: another copy still running keeps its files");
    snprintf(mark, sizeof mark, "pid 777\nstart %lld\n", (long long)time(NULL) - 50);
    put("logs/session.txt", mark);
    put("psx_last_run_report.json", "{ \"reason\": \"DISPATCH FATAL: x\" }\n");
    tp_report_reset();
    fake_alive_pid(777);
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    fake_alive_pid(0);
    now = get(RT "logs/session.txt", &n);
    CHECK(now && strstr((char *)now, "pid 777") && fake_report_asks(NULL) == asks1 && count_zips(&zl) == 1,
          "its marker stays, nothing reported");
    free(now);
    remove(RT "psx_last_run_report.json");

    tt_section("crash reports: a Linux signal is said in words, a stack overflow by name");
    {
        static const char *const sig_reason[2] = { "signal_11", "signal_11_stack_overflow" };
        static const char *const sig_words[2] = { "a memory access fault in the program: signal 11",
                                                  "a stack overflow in the program: signal 11" };
        for (int c = 0; c < 2; ++c) {
            zips before, after;
            count_zips(&before);
            snprintf(mark, sizeof mark, "pid 999\nstart %lld\n", (long long)time(NULL) - 100);
            put("logs/session.txt", mark);
            char js[160];
            snprintf(js, sizeof js, "{\n  \"reason\": \"%s\"\n}\n", sig_reason[c]);
            put("psx_last_run_report.json", js);
            const int asks_before = fake_report_asks(NULL);
            tp_report_reset();
            fake_report_wanted(1);
            tp_report_start();
            fake_report_wanted(0);
            CHECK(fake_report_asks(&asked) == asks_before + 1 && asked && strstr(asked, sig_words[c]),
                  "%s: %s", sig_reason[c], asked ? asked : "(none)");
            remove(RT "psx_last_run_report.json");
            count_zips(&after);                  /* the zips made here go, so the counts below stay as they were */
            for (int i = 0; i < after.n; ++i) {
                int old = 0;
                for (int j = 0; j < before.n; ++j) old |= strcmp(after.names[i], before.names[j]) == 0;
                if (!old) {
                    char zp[160];
                    snprintf(zp, sizeof zp, RT "crash-reports/%s", after.names[i]);
                    remove(zp);
                }
            }
        }
    }

    tt_section("crash reports: the kernel watch puts the BIOS call vectors back, reported once");
    fake_reset();
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();                       /* marks this run (the old marker's copy is not running now) */
    fake_report_wanted(0);
    for (uint32_t a = 0x80u; a < 0xD0u; a += 4u) tp_w32(0x80000000u + a, 0x3C080000u + a);
    tp_w32(TP_LEVEL_CUR, TP_SLOT_TITLE);
    tp_w32(TP_MENU_PAGE, TP_FE_MENU_MAIN);
    tp_report_frame();                       /* the title menu: armed */
    tp_report_frame();
    CHECK(count_zips(&zl) == 1 && !logged("MEMORY DAMAGE"), "nothing changed, nothing done");
    tp_w32(0x800000B4u, 0x801D1234u);        /* a triangle linked over the B0 vector */
    tp_report_frame();
    CHECK(tp_r32(0x800000B4u) == 0x3C0800B4u, "put back (%08X)", tp_r32(0x800000B4u));
    CHECK(logged("MEMORY DAMAGE") && logged("0xB4 3C0800B4 -> 801D1234"), "logged with the word and the values");
    CHECK(count_zips(&zl) == 2, "a report made (%d zips)", zl.n);
    tp_w32(0x800000B4u, 0x801D9999u);
    tp_report_frame();
    CHECK(tp_r32(0x800000B4u) == 0x3C0800B4u && count_zips(&zl) == 2, "again: put back, no second report");

    tt_section("crash reports: the program ending by itself while the game ran is reported at its exit");
    const char *by_itself = "{\n  \"reason\": \"atexit\",\n  \"exit_origin\": \"unknown\"\n}\n";
    int asks = fake_report_asks(NULL);
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 10; ++i) tp_report_frame();
    put("psx_last_run_report.json", by_itself);
    tp_report_exit();                        /* a launcher closed before the game ran */
    CHECK(fake_report_asks(NULL) == asks && count_zips(&zl) == 2, "10 vblanks: not counted");
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 200; ++i) tp_report_frame();
    put("psx_last_run_report.json", by_itself);
    tp_report_exit();
    CHECK(fake_report_asks(&asked) == asks + 1 && strstr(asked, "closed by itself") && count_zips(&zl) == 3,
          "asked once, a zip made: %s", asked ? asked : "(none)");
    now = get(RT "logs/session.txt", &n);
    CHECK(!now, "the marker gone (a normal exit as far as the next start goes)");
    free(now);
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 200; ++i) tp_report_frame();
    put("psx_last_run_report.json", "{\n  \"reason\": \"atexit\",\n  \"exit_origin\": \"sdl_window_close\"\n}\n");
    tp_report_exit();                        /* the close button, Alt+F4 or Quit to Desktop */
    CHECK(fake_report_asks(NULL) == asks + 1 && count_zips(&zl) == 3, "a window close: nothing reported");
    remove(RT "psx_last_run_report.json");

    tt_section("crash reports: a frozen game closed by a signal (Steam's Stop, Ctrl+C) is reported at its exit");
    const char *by_term = "{\n  \"reason\": \"atexit\",\n  \"exit_origin\": \"signal_sigterm\"\n}\n";
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 200; ++i) tp_report_frame();
    put("psx_last_run_report.json", by_term);
    put("psx_freeze_heartbeat.json", "{\n  \"frame_count\":200,\n  \"automatic_freeze_dumps\":0,\n  \"fatal\":null\n}\n");
    tp_report_exit();
    CHECK(fake_report_asks(NULL) == asks + 1 && count_zips(&zl) == 3, "closed by a signal, no freeze: nothing");
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 200; ++i) tp_report_frame();
    put("psx_last_run_report.json", by_term);
    put("psx_freeze_heartbeat.json", "{\n  \"frame_count\":200,\n  \"automatic_freeze_dumps\":1,\n  \"fatal\":null\n}\n");
    tp_report_exit();
    CHECK(fake_report_asks(&asked) == asks + 2 && asked && strstr(asked, "froze") && count_zips(&zl) == 4,
          "the freeze watch dumped, then a signal: asked, a zip made: %s", asked ? asked : "(none)");
    now = get(RT "logs/session.txt", &n);
    CHECK(!now, "the marker gone (not reported again at the next start)");
    free(now);
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 200; ++i) tp_report_frame();
    put("psx_last_run_report.json", "{\n  \"reason\": \"atexit\",\n  \"exit_origin\": \"sdl_window_close\"\n}\n");
    put("psx_freeze_heartbeat.json", "{\n  \"frame_count\":200,\n  \"automatic_freeze_dumps\":1,\n  \"fatal\":null\n}\n");
    tp_report_exit();
    CHECK(fake_report_asks(NULL) == asks + 2 && count_zips(&zl) == 4, "a window close after a freeze dump: nothing");
    /* the file's last wedge_kind is how the run stood, a dump alone may be a stall that passed (2026-12-27) */
    static const struct { int kind; const char *dump; int asked; const char *what; } seen[] = {
        { 0, "hard_freeze", 0, "it stood still and went on again (a slow start): nothing" },
        { 1, "hard_freeze", 1, "it stands still when the signal comes: asked" },
        { 5, "spin_freeze", 1, "stuck in a loop while screens go by: asked" },
        { 3, "slow_frames", 0, "only very slow: nothing" },
        { 0, "requested",   0, "a dump somebody asked for: nothing" },
    };
    const char *dump_name = "psx_freeze_dump_psx-runtime_1_0.json";
    int zips = 4, asked_n = asks + 2;
    char text[200];
    for (size_t i = 0; i < sizeof seen / sizeof seen[0]; ++i) {
        tp_report_reset();
        fake_report_wanted(1);
        tp_report_start();
        fake_report_wanted(0);
        for (int k = 0; k < 200; ++k) tp_report_frame();
        put("psx_last_run_report.json", by_term);
        snprintf(text, sizeof text, "{\n  \"wedge_kind\":%d,\n  \"automatic_freeze_dumps\":1,\n  \"fatal\":null\n}\n", seen[i].kind);
        put("psx_freeze_heartbeat.json", text);
        snprintf(text, sizeof text, "{\n  \"wedge_kind_name\": \"%s\"\n}\n", seen[i].dump);
        put(dump_name, text);
        tp_report_exit();
        zips += seen[i].asked;
        asked_n += seen[i].asked;
        CHECK(fake_report_asks(&asked) == asked_n && count_zips(&zl) == zips && (!seen[i].asked || strstr(asked, "froze")), "%s", seen[i].what);
    }
    remove(RT "psx_last_run_report.json");
    /* ended from outside (Task Manager), so the next start says how it stood */
    static const struct { int kind; const char *dump, *says, *what; } next[] = {
        { 0, "hard_freeze", NULL, "a stall that passed, then ended from outside: nothing" },
        { 1, "hard_freeze", "it froze", "frozen, then ended: said" },
        { 3, "slow_frames", "ran very slowly", "very slow, then ended: said, not called frozen" },
        { -1, "hard_freeze", "it froze", "the dump alone (ended while the other file was written): said" },
        { -1, "slow_frames", "ran very slowly", "the same, very slow" },
        { -1, "requested", NULL, "the same, asked for: nothing" },
    };
    for (size_t i = 0; i < sizeof next / sizeof next[0]; ++i) {
        char tag[64];
        tp_report_reset();
        snprintf(tag, sizeof tag, "pid 999\nstart %lld\n", (long long)time(NULL) - 100);
        put("logs/session.txt", tag);
        remove(RT "psx_freeze_heartbeat.json");
        if (next[i].kind >= 0) {
            snprintf(text, sizeof text, "{\n  \"wedge_kind\":%d,\n  \"automatic_freeze_dumps\":1,\n  \"fatal\":null\n}\n", next[i].kind);
            put("psx_freeze_heartbeat.json", text);
        }
        snprintf(text, sizeof text, "{\n  \"wedge_kind_name\": \"%s\"\n}\n", next[i].dump);
        put(dump_name, text);
        fake_report_wanted(1);
        tp_report_start();
        fake_report_wanted(0);
        zips += next[i].says != NULL;
        asked_n += next[i].says != NULL;
        CHECK(fake_report_asks(&asked) == asked_n && count_zips(&zl) == zips && (!next[i].says || strstr(asked, next[i].says)), "%s", next[i].what);
        remove(RT "psx_freeze_heartbeat.json");
        tp_report_exit();
    }
    {
        char gone[80];
        snprintf(gone, sizeof gone, RT "%s", dump_name);
        remove(gone);
    }

    tt_section("crash reports: TP_TEST_CRASH crashes on purpose 10 seconds in, only when asked");
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 700; ++i) tp_report_frame();
    tp_report_exit();
    CHECK(fake_test_crash()[0] == '\0', "not asked: nothing");
#ifdef _WIN32
    _putenv("TP_TEST_CRASH=freeze");
#else
    setenv("TP_TEST_CRASH", "freeze", 1);
#endif
    tp_report_reset();
    fake_report_wanted(1);
    tp_report_start();
    fake_report_wanted(0);
    for (int i = 0; i < 599; ++i) tp_report_frame();
    CHECK(fake_test_crash()[0] == '\0', "599 vblanks: not yet");
    tp_report_frame();
    CHECK(strcmp(fake_test_crash(), "freeze") == 0 && logged("TP_TEST_CRASH=freeze: crashing on purpose"),
          "the 600th: asked for, and logged (%s)", fake_test_crash());
    tp_report_exit();
    tp_report_reset();
#ifdef _WIN32
    _putenv("TP_TEST_CRASH=");
#else
    unsetenv("TP_TEST_CRASH");
#endif

    tp_report_reset();                       /* nothing left for the exit handler */
    tp_report_set_root("");
    char exe[1100];
    snprintf(exe, sizeof exe, "%s/build-release/", tt_root);
    fake_set_exe_dir(exe);
    fake_reset();
}
