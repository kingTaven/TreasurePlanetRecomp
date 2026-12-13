/* tp_report.c - crash reports a player can send (always on).
 *
 * A player's build has no console and no debug server: when the game stops on an error its window
 * just closes, and what it printed went nowhere. So, from the start of every run:
 *   * what the game and the framework print goes to logs/last_run.log in the game folder (the working
 *     directory, where the framework writes its own reports): its first 4 MB there, then the newest
 *     4 MB in turn in logs/last_run.2.log. The run before stays as logs/previous_run(.2).log. Only when
 *     nothing else reads the output (a start from the launcher or Explorer): a console, or a test
 *     harness reading stdout, keeps it.
 *   * logs/session.txt says a run is going; a normal exit deletes it.
 * At the next start, a session.txt still there means that run did not end normally. If the framework
 * recorded why - a crash report newer than the run's start, a fatal stop in the freeze watch's file, a
 * freeze dump - everything about it goes into one zip, crash-reports/crash-<when>.zip: how it ended,
 * the version, the system (Windows or Linux), CPU, memory, graphics card, the settings and mods, the run's log, the
 * framework's crash and freeze files. No saves and none of the game's files; the framework's files hold the
 * emulated CPU's registers and small pieces of the game's memory (the 1 KB scratchpad and a few hundred bytes
 * around where it stopped, freeze_heartbeat.c and crash_trace.c), not the whole RAM (crash_ram.bin stays out). The
 * user and PC names are taken out of everything (C:\Users\<name>, /home/<name>). A message says where the zip is, gives the
 * issues page's address and three steps to report it and, if the player wants, opens the report form
 * and the folder. "HOW TO REPORT.txt" beside the zips has the same steps, for a player who finds the
 * folder later. A run that ended without a word and without a
 * sign of trouble (the launcher relaunching itself after a rebuild, Windows shutting down, a healthy
 * game ended from Task Manager) gets a line in the next log, no zip. A fatal stop in a player's build
 * exits at once (no debug server to wait for): the zip is made then, before the window goes. So is one
 * the framework doesn't call fatal: the program ending by itself while the game ran (the framework's
 * exit report says "atexit" with no exit origin: no window close, Quit to Desktop or debug-port quit;
 * 2026-12-06, Start New Game after Load Game jumped to empty memory and the run just ended, code 0).
 *
 * The kernel watch: from the title menu on, the exception vector and the BIOS's A0, B0 and C0 call
 * vectors (kernel RAM 0x80-0xCF) are compared every vblank with how they were. The game never writes
 * them; when something did (the quit-to-menu crash, 2026-12-06: a triangle linked over B0) the game
 * hung at its next BIOS call. So a change is logged and put back, and reported once (a zip and a note
 * on screen). */
#include "tp_report.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <time.h>

#define RP_LOG_CAP   (4LL << 20)            /* bytes a log file holds */
#define RP_FILE_CAP  (16L << 20)            /* a file bigger than this is named in the report, not put in it */
#define RP_KEEP      20                     /* crash zips kept; older ones go */
#define RP_ISSUES    "https://github.com/kingTaven/TreasurePlanetRecomp/issues/new?template=crash_report.yml"
#define RP_PAGE      "https://github.com/kingTaven/TreasurePlanetRecomp/issues"   /* the address players see */
#define RP_HOWTO     "HOW TO REPORT.txt"    /* the steps, beside the zips */
/* On screen after a kernel repair: the framework's notes hold 63 characters (host_osd.c, OSD_MAX_CHARS). */
#define RP_KV_NOTE   "Game memory was damaged and repaired: see crash-reports"
#define KV_LO        0x80u                  /* the exception vector ... */
#define KV_HI        0xD0u                  /* ... and the A0, B0 and C0 vectors */
#define KV_WORDS     ((KV_HI - KV_LO) / 4u)

#define RP_NAMES     6                      /* forms of the user's name taken out (rp_names) */

static char rp_root[512] = "";             /* "" = the working directory, else ending in '/' */
static char rp_user[RP_NAMES][128], rp_pc[128];
static int rp_nuser, rp_names_set, rp_logging, rp_marked, rp_exit_hooked;
static long long rp_start;                 /* this run's start, seconds since 1970 */
static unsigned rp_vblanks, rp_rolls;
static unsigned rp_ran;                    /* vblanks the game has run this run */
static const char *rp_test_crash;          /* TP_TEST_CRASH: a crash on purpose 10 seconds in (tp_test_crash) */
static uint32_t kv_boot[KV_WORDS];
static int kv_armed, kv_reported;
static unsigned kv_repairs;

static const char *rp_path(const char *rel, char *out, size_t cap) {
    snprintf(out, cap, "%s%s", rp_root, rel);
    return out;
}

void tp_report_set_root(const char *dir) { snprintf(rp_root, sizeof rp_root, "%s", dir ? dir : ""); }

void tp_report_add_name(const char *user) {
    if (!user || !user[0] || rp_nuser >= RP_NAMES) return;
    for (int i = 0; i < rp_nuser; ++i) if (strcmp(rp_user[i], user) == 0) return;
    snprintf(rp_user[rp_nuser++], sizeof rp_user[0], "%s", user);
}

void tp_report_set_names(const char *user, const char *pc) {
    rp_nuser = 0;
    tp_report_add_name(user);
    snprintf(rp_pc, sizeof rp_pc, "%s", pc ? pc : "");
    rp_names_set = 1;
}

static const char *rp_last_part(const char *path) {         /* C:\Users\name -> name */
    const char *c = path;
    for (const char *p = path; *p; ++p) if (*p == '\\' || *p == '/') c = p + 1;
    return c;
}

/* The user's name as Windows has it (USERNAME) and as their profile folder is called (USERPROFILE: a renamed
 * account keeps its old folder), each in UTF-8 (SDL's and the mods' paths) and in the ANSI code page (the C
 * library's getenv, the framework's ANSI calls): a name like José is a different byte string in each. */
static char *rp_read(const char *path, size_t *n, long cap);

#ifndef _WIN32
static void rp_add_linux_name(const char *n) {
    /* Every Steam Deck's account is "deck": no one's name, and taking it out turned the summary's "Steam Deck"
     * into "Steam <user>". Its home folder still goes (the /home/ rule takes out any folder there). */
    if (strcmp(n, "deck") != 0) tp_report_add_name(n);
}
#endif

static void rp_names(void) {
    if (rp_names_set) return;
    char v[512];
    const char *a;
    rp_nuser = 0;
#ifdef _WIN32
    if (tp_env_utf8("USERNAME", v, sizeof v)) tp_report_add_name(v);
    if ((a = getenv("USERNAME")) != NULL) tp_report_add_name(a);
    if (tp_env_utf8("USERPROFILE", v, sizeof v)) tp_report_add_name(rp_last_part(v));
    if ((a = getenv("USERPROFILE")) != NULL) tp_report_add_name(rp_last_part(a));
    if (!tp_env_utf8("COMPUTERNAME", v, sizeof v)) snprintf(v, sizeof v, "%s", (a = getenv("COMPUTERNAME")) != NULL ? a : "");
#else
    /* Linux: the login name and the home folder's (/home/<name>, /var/home/<name> on Fedora Atomic and Bazzite;
     * the scrub takes out any folder under /home/ anyway), and the machine's name. */
    if ((a = getenv("USER")) != NULL) rp_add_linux_name(a);
    if ((a = getenv("LOGNAME")) != NULL) rp_add_linux_name(a);
    if ((a = getenv("HOME")) != NULL) rp_add_linux_name(rp_last_part(a));
    /* The machine's name from gethostname(), not /proc/sys/kernel/hostname: a /proc file says its size is 0,
     * so reading it by its size gave "" and the PC's name was never taken out of a report. */
    v[0] = '\0';
    if (gethostname(v, sizeof v - 1u) != 0) v[0] = '\0';
    v[sizeof v - 1u] = '\0';
    if (!v[0] && (a = getenv("HOSTNAME")) != NULL) snprintf(v, sizeof v, "%s", a);
    v[strcspn(v, "\r\n")] = '\0';
#endif
    snprintf(rp_pc, sizeof rp_pc, "%s", v);
    rp_names_set = 1;
}

void tp_report_reset(void) {
    rp_logging = rp_marked = 0;
    rp_vblanks = rp_rolls = rp_ran = 0;
    rp_test_crash = NULL;
    kv_armed = kv_reported = 0;
    kv_repairs = 0;
}

/* ---- files ---------------------------------------------------------------------------------- */
static long long rp_mtime(const char *path) {
    long long t;
    tp_file_info(path, &t, NULL);
    return t;
}

static long rp_size(const char *path) {
    long long n;
    tp_file_info(path, NULL, &n);
    return n > 0x7FFFFFFFLL ? 0x7FFFFFFFL : (long)n;
}

static char *rp_read(const char *path, size_t *n, long cap) {   /* the whole file and a NUL; NULL if missing or too big */
    FILE *f = tp_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len > cap) { fclose(f); return NULL; }
    char *b = (char *)malloc((size_t)len + 1u);
    if (!b) { fclose(f); return NULL; }
    const size_t got = fread(b, 1, (size_t)len, f);
    fclose(f);
    b[got] = '\0';
    *n = got;
    return b;
}

/* ---- the user's names out ------------------------------------------------------------------- */
static int rp_word(int c) { return isalnum((unsigned char)c) || c == '_'; }

static int rp_match(const char *s, size_t left, const char *w) {   /* case-insensitive prefix; its length or 0 */
    const size_t n = strlen(w);
    if (!n || n > left) return 0;
    for (size_t i = 0; i < n; ++i)
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)w[i])) return 0;
    return (int)n;
}

/* Where a folder's name after \Users\ ends: a separator, a quote or bracket a log puts around a path, or a
 * character no file name has. Spaces and other letters stay in (C:\Users\Zoe Q\). */
static int rp_name_end(int c) {
    return (unsigned char)c < 0x20u || strchr("\\/\"<>|*?:;,()[]{}=", c) != NULL;
}

static int rp_shared(const char *s, size_t n) {              /* Windows' own folders under \Users\: kept */
    static const char *const shared[] = { "Public", "Default", "Default User", "All Users" };
    for (size_t i = 0; i < sizeof shared / sizeof shared[0]; ++i)
        if (strlen(shared[i]) == n && rp_match(s, n, shared[i]) == (int)n) return 1;
    return 0;
}

char *tp_report_scrub(const char *t, size_t len, const char *user, const char *pc, size_t *out_len) {
    const size_t ul = user ? strlen(user) : 0u, pl = pc ? strlen(pc) : 0u;
    size_t cap = len + 64u, o = 0;
    char *out = (char *)malloc(cap + 1u);
    if (!out) { *out_len = 0; return NULL; }
    for (size_t i = 0; i < len; ) {
        const char *rep = NULL;
        size_t skip = 0, keep = 0;
        const int edge = i == 0 || !rp_word(t[i - 1]);
        int m;
        if (((t[i] == '\\' || t[i] == '/') && (m = rp_match(t + i + 1, len - i - 1, "users")) > 0) ||
            (t[i] == '/' && ((m = rp_match(t + i + 1, len - i - 1, "home")) > 0 ||       /* Linux: /home/<name>, */
                             (m = rp_match(t + i + 1, len - i - 1, "media")) > 0))) {   /* /media/<name>, /run/media/<name> */
            size_t k = i + 1 + (size_t)m;                  /* \Users then separators, then the folder's name: */
            while (k < len && (t[k] == '\\' || t[k] == '/')) ++k;
            size_t e = k;                                  /* all of it, whoever's it is and however written */
            while (e < len && e - k < 80u && !rp_name_end(t[e])) ++e;
            if (k > i + 1 + (size_t)m && e > k && t[k] != ' ' && !rp_shared(t + k, e - k))
                { keep = k - i; skip = e - i; rep = "<user>"; }
        }
        if (!rep && edge && ul >= 4u && rp_match(t + i, len - i, user) && (i + ul == len || !rp_word(t[i + ul])))
            { skip = ul; rep = "<user>"; }
        if (!rep && edge && pl >= 3u && rp_match(t + i, len - i, pc) && (i + pl == len || !rp_word(t[i + pl])))
            { skip = pl; rep = "<pc>"; }
        if (!rep) { keep = 1; skip = 1; }
        const size_t add = keep + (rep ? strlen(rep) : 0u);
        if (o + add > cap) {
            cap = (o + add) * 2u;
            char *g = (char *)realloc(out, cap + 1u);
            if (!g) { free(out); *out_len = 0; return NULL; }
            out = g;
        }
        memcpy(out + o, t + i, keep);
        o += keep;
        if (rep) { memcpy(out + o, rep, strlen(rep)); o += strlen(rep); }
        i += skip;
    }
    out[o] = '\0';
    *out_len = o;
    return out;
}

static char *rp_scrub(const char *t, size_t n, size_t *out_len) {   /* every form of the user's name, and the PC's */
    char *s = tp_report_scrub(t, n, rp_nuser ? rp_user[0] : "", rp_pc, out_len);
    for (int i = 1; s && i < rp_nuser; ++i) {
        size_t m = 0;
        char *next = tp_report_scrub(s, *out_len, rp_user[i], "", &m);
        free(s);
        s = next;
        *out_len = s ? m : 0u;
    }
    return s;
}

/* ---- the zip -------------------------------------------------------------------------------- */
uint32_t tp_crc32(const void *data, size_t n) {
    static uint32_t table[256];
    static int ready;
    if (!ready) {
        for (uint32_t i = 0; i < 256u; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static int rp_grow(uint8_t **b, size_t *cap, size_t need) {
    if (need <= *cap) return 1;
    size_t c = *cap ? *cap : 65536u;
    while (c < need) c *= 2u;
    uint8_t *g = (uint8_t *)realloc(*b, c);
    if (!g) return 0;
    *b = g;
    *cap = c;
    return 1;
}

static void rp_le(uint8_t *p, uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) p[i] = (uint8_t)(v >> (8 * i)); }

void tp_zip_free(tp_zip *z) { free(z->data); free(z->dir); memset(z, 0, sizeof *z); }

void tp_zip_add(tp_zip *z, const char *name, const void *data, size_t n, long long when) {
    if (z->failed) return;
    const size_t nl = strlen(name);
    const uint32_t crc = tp_crc32(data, n);
    uint8_t *packed = (uint8_t *)malloc(n + n / 8u + 1024u);
    size_t pn = packed ? tp_deflate(data, n, packed, n + n / 8u + 1024u) : 0u;
    const int deflated = pn > 0u && pn < n;
    const void *body = deflated ? (const void *)packed : data;
    const size_t bn = deflated ? pn : n;
    time_t tt = (time_t)when;
    struct tm *lt = localtime(&tt);
    uint32_t dtime = 0, ddate = (1u << 5) | 1u;                     /* 1980-01-01 if unknown */
    if (lt && lt->tm_year >= 80) {
        dtime = ((uint32_t)lt->tm_hour << 11) | ((uint32_t)lt->tm_min << 5) | ((uint32_t)lt->tm_sec / 2u);
        ddate = ((uint32_t)(lt->tm_year - 80) << 9) | ((uint32_t)(lt->tm_mon + 1) << 5) | (uint32_t)lt->tm_mday;
    }
    const size_t off = z->len;
    if (!rp_grow(&z->data, &z->cap, z->len + 30u + nl + bn) || !rp_grow(&z->dir, &z->dir_cap, z->dir_len + 46u + nl)) {
        z->failed = 1;
        free(packed);
        return;
    }
    uint8_t *h = z->data + z->len;                                  /* local file header */
    rp_le(h, 0x04034B50u, 4); rp_le(h + 4, 20, 2); rp_le(h + 6, 0x0800, 2); rp_le(h + 8, deflated ? 8u : 0u, 2);
    rp_le(h + 10, dtime, 2); rp_le(h + 12, ddate, 2); rp_le(h + 14, crc, 4); rp_le(h + 18, (uint32_t)bn, 4);
    rp_le(h + 22, (uint32_t)n, 4); rp_le(h + 26, (uint32_t)nl, 2); rp_le(h + 28, 0, 2);
    memcpy(h + 30, name, nl);
    memcpy(h + 30 + nl, body, bn);
    z->len += 30u + nl + bn;
    uint8_t *d = z->dir + z->dir_len;                               /* its central directory entry */
    rp_le(d, 0x02014B50u, 4); rp_le(d + 4, 20, 2); rp_le(d + 6, 20, 2); rp_le(d + 8, 0x0800, 2);
    rp_le(d + 10, deflated ? 8u : 0u, 2); rp_le(d + 12, dtime, 2); rp_le(d + 14, ddate, 2); rp_le(d + 16, crc, 4);
    rp_le(d + 20, (uint32_t)bn, 4); rp_le(d + 24, (uint32_t)n, 4); rp_le(d + 28, (uint32_t)nl, 2);
    rp_le(d + 30, 0, 2); rp_le(d + 32, 0, 2); rp_le(d + 34, 0, 2); rp_le(d + 36, 0, 2); rp_le(d + 38, 0, 4);
    rp_le(d + 42, (uint32_t)off, 4);
    memcpy(d + 46, name, nl);
    z->dir_len += 46u + nl;
    ++z->count;
    free(packed);
}

int tp_zip_save(tp_zip *z, const char *path) {
    int ok = !z->failed && z->count && rp_grow(&z->data, &z->cap, z->len + z->dir_len + 22u);
    if (ok) {
        const size_t at = z->len;
        memcpy(z->data + z->len, z->dir, z->dir_len);
        z->len += z->dir_len;
        uint8_t *e = z->data + z->len;                              /* end of central directory */
        rp_le(e, 0x06054B50u, 4); rp_le(e + 4, 0, 2); rp_le(e + 6, 0, 2); rp_le(e + 8, z->count, 2);
        rp_le(e + 10, z->count, 2); rp_le(e + 12, (uint32_t)z->dir_len, 4); rp_le(e + 16, (uint32_t)at, 4);
        rp_le(e + 20, 0, 2);
        z->len += 22u;
        FILE *f = tp_fopen(path, "wb");
        ok = f && fwrite(z->data, 1, z->len, f) == z->len;
        if (f && fclose(f) != 0) ok = 0;
        if (!ok) tp_remove(path);
    }
    tp_zip_free(z);
    return ok;
}

/* ---- why the last run ended ----------------------------------------------------------------- */
static int rp_json_str(const char *json, const char *key, char *out, size_t cap) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p || !cap) return 0;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t') ++p;
    if (*p++ != ':') return 0;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p++ != '"') return 0;
    size_t n = 0;
    while (*p && *p != '"' && n + 1u < cap) {
        if (*p == '\\' && p[1]) { ++p; out[n++] = (*p == 'n' || *p == 't' || *p == 'r') ? ' ' : *p; ++p; continue; }
        out[n++] = *p++;
    }
    out[n] = '\0';
    return 1;
}

static long long rp_json_num(const char *json, const char *key) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    return p ? strtoll(p + 1, NULL, 10) : 0;
}

static void rp_squeeze(char *s) {                   /* runs of spaces to one, ends trimmed */
    char *o = s;
    for (const char *i = s; *i; ++i)
        if (!(isspace((unsigned char)*i) && (o == s || o[-1] == ' '))) *o++ = isspace((unsigned char)*i) ? ' ' : *i;
    while (o > s && o[-1] == ' ') --o;
    *o = '\0';
}

typedef struct { long long since; int newer; } rp_dumps;
static void rp_dump_seen(const char *name, void *ctx) {
    rp_dumps *d = (rp_dumps *)ctx;
    char path[600];
    const size_t n = strlen(name);
    if (n > 5u && strcmp(name + n - 5u, ".json") == 0 && rp_mtime(rp_path(name, path, sizeof path)) >= d->since) ++d->newer;
}

/* The framework's reason for a stop, in words (starting lower case): "seh" is a Windows exception, "signal_<n>"
 * a Linux signal (crash_trace.c; "signal_<n>_stack_overflow" when the fault was in a stack's guard), anything
 * else its own fatal message. */
static void rp_crash_words(const char *reason, char *out, size_t cap) {
    if (strcmp(reason, "seh") == 0) { snprintf(out, cap, "the game crashed (a Windows exception in the program)"); return; }
    if (strncmp(reason, "signal_", 7) == 0) {
        const int sig = atoi(reason + 7);
        const char *what = strstr(reason, "_stack_overflow") ? "a stack overflow"
                         : sig == 11 ? "a memory access fault" : sig == 7 ? "a bus error" : sig == 4 ? "an illegal instruction"
                         : sig == 8 ? "an arithmetic fault" : sig == 6 ? "an abort" : "a fatal signal";
        snprintf(out, cap, "the game crashed (%s in the program: signal %d)", what, sig);
        return;
    }
    snprintf(out, cap, "the game stopped on an error: %s", reason);
}

/* How the run that started at `start` ended, from the framework's files: 1 and a sentence if something went
 * wrong in it, 0 if nothing shows. */
static int rp_why(long long start, char *what, size_t cap) {
    char path[600], reason[400];
    size_t n;
    char *t;
    int found = 0;
    if (rp_mtime(rp_path("psx_last_run_report.json", path, sizeof path)) >= start && (t = rp_read(path, &n, RP_FILE_CAP))) {
        if (rp_json_str(t, "reason", reason, sizeof reason) && strcmp(reason, "atexit") != 0) {
            rp_squeeze(reason);
            rp_crash_words(reason, what, cap);
            found = 1;
        }
        free(t);
    }
    if (!found && rp_mtime(rp_path("psx_freeze_heartbeat.json", path, sizeof path)) >= start && (t = rp_read(path, &n, RP_FILE_CAP))) {
        if (rp_json_str(t, "fatal", reason, sizeof reason) && reason[0]) {
            rp_squeeze(reason);
            snprintf(what, cap, "the game stopped on an error: %s", reason);
            found = 1;
        } else if (rp_json_num(t, "automatic_freeze_dumps") > 0) {
            snprintf(what, cap, "the game stopped responding (it froze)");
            found = 1;
        }
        free(t);
    }
    if (!found) {
        rp_dumps d = { start, 0 };
        tp_list_dir(rp_root, "psx_freeze_dump_", rp_dump_seen, &d);
        if (d.newer) { snprintf(what, cap, "the game stopped responding (it froze)"); found = 1; }
    }
    return found;
}

/* ---- the report ----------------------------------------------------------------------------- */
typedef struct {
    tp_zip z;
    long long since;
    char files[2048], left[1024];
} rp_bundle;

static void rp_note(char *list, size_t cap, const char *fmt, const char *a, long b) {
    const size_t n = strlen(list);
    if (n < cap) snprintf(list + n, cap - n, fmt, a, b);
}

/* One file into the zip as `as`, if it is there and not older than `since` (0: any age). */
static void rp_add(rp_bundle *b, const char *path, const char *as, long long since) {
    const long long mt = rp_mtime(path);
    if (mt < 0 || mt < since) return;
    const long sz = rp_size(path);
    if (sz > RP_FILE_CAP) { rp_note(b->left, sizeof b->left, "  %s (%ld MB, too big: it is still in the game folder)\n", as, sz >> 20); return; }
    size_t n, sn;
    char *t = rp_read(path, &n, RP_FILE_CAP);
    if (!t) return;
    char *s = rp_scrub(t, n, &sn);
    free(t);
    if (!s) return;
    tp_zip_add(&b->z, as, s, sn, mt);
    free(s);
    rp_note(b->files, sizeof b->files, "  %s (%ld bytes)\n", as, (long)sn);
}

static void rp_add_here(rp_bundle *b, const char *rel, const char *as, long long since) {   /* the game folder */
    char path[600];
    rp_add(b, rp_path(rel, path, sizeof path), as, since);
}

static void rp_add_both(rp_bundle *b, const char *rel, const char *as, long long since) {   /* or beside the exe */
    char path[1100];
    snprintf(path, sizeof path, "%s%s", tp_exe_dir(), rel);
    if (rp_mtime(path) >= 0) rp_add(b, path, as, since);
    else rp_add_here(b, rel, as, since);
}

static void rp_dump_add(const char *name, void *ctx) {
    rp_bundle *b = (rp_bundle *)ctx;
    char as[300];
    snprintf(as, sizeof as, "framework/%s", name);
    rp_add_here(b, name, as, b->since);
}

typedef struct { char names[RP_KEEP * 2][64]; int n; } rp_zips;
static void rp_zip_seen(const char *name, void *ctx) {
    rp_zips *z = (rp_zips *)ctx;
    const size_t n = strlen(name);
    if (n > 4u && n < 64u && strcmp(name + n - 4u, ".zip") == 0 && z->n < RP_KEEP * 2) snprintf(z->names[z->n++], 64, "%s", name);
}
static int rp_name_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

static void rp_prune(void) {                       /* the newest RP_KEEP stay */
    rp_zips z;
    char dir[600], path[700];
    z.n = 0;
    tp_list_dir(rp_path("crash-reports/", dir, sizeof dir), "crash-", rp_zip_seen, &z);
    qsort(z.names, (size_t)z.n, sizeof z.names[0], rp_name_cmp);
    for (int i = 0; i + RP_KEEP < z.n; ++i) { snprintf(path, sizeof path, "%s%s", dir, z.names[i]); tp_remove(path); }
}

static void rp_stamp(long long when, char *out, size_t cap, const char *fmt) {
    time_t tt = (time_t)when;
    struct tm *lt = localtime(&tt);
    if (!lt || !strftime(out, cap, fmt, lt)) snprintf(out, cap, "%lld", when);
}

/* The steps, for a player who opens the crash-reports folder later (Notepad: Windows line ends). */
static void rp_write_howto(void) {
    char path[600];
    FILE *f = tp_fopen(rp_path("crash-reports/" RP_HOWTO, path, sizeof path), "wb");
    if (!f) return;
    fputs("Treasure Planet Recompiled: how to report a crash\r\n\r\n"
          "Each crash-<date>.zip in this folder is a report of one crash, freeze or unexpected exit. It holds\r\n"
          "the game's logs and settings, your PC's specs (system, CPU, memory, graphics card) and, for a\r\n"
          "crash or freeze, a few small pieces of the game's memory from that moment: no saves, none of the\r\n"
          "game's files, and your user and PC names are taken out.\r\n\r\n"
          "To report one (you need a free GitHub account):\r\n"
          "1. Open " RP_PAGE "\r\n"
          "   and press New issue, then \"Crash, freeze or error\".\r\n"
          "2. Sign in, then say what you were doing when it happened and which version you play.\r\n"
          "3. Drag the zip from this folder into the \"Crash report\" box, wait until it has uploaded,\r\n"
          "   then submit the issue.\r\n\r\n"
          "The newest zip is the latest crash. The game keeps the last 20.\r\n", f);
    fclose(f);
}

/* Everything about the run that started at `since` into crash-reports/crash-<now>.zip. */
static int rp_make_zip(const char *why, long long since, char *zip_path, size_t cap) {
    rp_names();
    rp_bundle *b = (rp_bundle *)calloc(1, sizeof *b);
    if (!b) return 0;
    b->since = since;
    rp_add_here(b, "logs/last_run.log", "last_run.log", 0);
    rp_add_here(b, "logs/last_run.2.log", "last_run.2.log", since);
    rp_add_here(b, "psx_last_run_report.json", "framework/psx_last_run_report.json", since);
    rp_add_here(b, "psx_crash.txt", "framework/psx_crash.txt", since);
    rp_add_here(b, "psx_freeze_heartbeat.json", "framework/psx_freeze_heartbeat.json", since);
    tp_list_dir(rp_root, "psx_freeze_dump_", rp_dump_add, b);
    rp_add_both(b, "crash_report.txt", "crash_report.txt", since);
    rp_add_both(b, "settings.toml", "settings/settings.toml", 0);
    rp_add_both(b, "game_options.toml", "settings/game_options.toml", 0);
    rp_add_both(b, "mods/state.toml", "settings/mods_state.toml", 0);
    rp_add_both(b, "disc.cfg", "settings/disc.cfg", 0);
    rp_add_both(b, "bios.cfg", "settings/bios.cfg", 0);
    rp_add_both(b, "keybinds.ini", "settings/keybinds.ini", 0);

    char version[64] = "?", started[64], made[64], system[1024], path[600];
    size_t n;
    char *v = rp_read(rp_path("psx_game_version.txt", path, sizeof path), &n, 4096);
    if (!v) {
        char p2[1100];
        snprintf(p2, sizeof p2, "%spsx_game_version.txt", tp_exe_dir());
        v = rp_read(p2, &n, 4096);
    }
    if (v) { snprintf(version, sizeof version, "%s", v); rp_squeeze(version); free(v); }
    const long long now = (long long)time(NULL);
    rp_stamp(since, started, sizeof started, "%Y-%m-%d %H:%M:%S");
    rp_stamp(now, made, sizeof made, "%Y-%m-%d %H:%M:%S");
    tp_system_summary(system, sizeof system);
    size_t an = 0, acap = 8192;
    char *about = (char *)malloc(acap);
    if (about) {
        an += (size_t)snprintf(about + an, acap - an,
            "Treasure Planet Recompiled - crash report\n\n"
            "What happened: %s\n"
            "The run started %s; this report was made %s (the PC's local time).\n"
            "Game version: %s\n\n%s\n"
            "Files in this report:\n%s%s%s\n"
            "No saves and none of the game's files are in here. The framework's crash and freeze files hold the\n"
            "emulated CPU's registers and small pieces of the game's memory from that moment (its 1 KB scratch\n"
            "memory and a few hundred bytes around where it stopped). Your user name and the PC's name are\n"
            "replaced by <user> and <pc>.\n",
            why, started, made, version, system, b->files, b->left[0] ? "Left out:\n" : "", b->left);
        size_t sn;
        char *s = rp_scrub(about, strlen(about), &sn);
        if (s) { tp_zip_add(&b->z, "about.txt", s, sn, now); free(s); }
        free(about);
    }
    char stamp[64], rel[128];
    rp_stamp(now, stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S");
    tp_make_dir(rp_path("crash-reports", path, sizeof path));
    rp_write_howto();
    snprintf(rel, sizeof rel, "crash-reports/crash-%s.zip", stamp);
    rp_path(rel, path, sizeof path);
    for (int k = 2; rp_mtime(path) >= 0 && k < 100; ++k) {     /* two in one second keep their own names */
        snprintf(rel, sizeof rel, "crash-reports/crash-%s-%d.zip", stamp, k);
        rp_path(rel, path, sizeof path);
    }
    const int ok = tp_zip_save(&b->z, path);
    free(b);
    if (!ok) { tp_log(TPL_REPORT, "could not write the crash report %s", path); return 0; }
    if (!tp_full_path(path, zip_path, (unsigned)cap)) snprintf(zip_path, cap, "%s", path);
    tp_log(TPL_REPORT, "crash report saved: %s", zip_path);
    rp_prune();
    return 1;
}

int tp_report_bundle(const char *why, char *zip_path, size_t cap) { return rp_make_zip(why, rp_start, zip_path, cap); }

static void rp_ask(const char *lead, const char *why_full, const char *zip) {
    char text[3072], why[200];
    snprintf(why, sizeof why, "%s", why_full);          /* the message keeps it short; about.txt has it all */
    if (strlen(why_full) >= sizeof why) memcpy(why + sizeof why - 4u, "...", 4u);
    snprintf(text, sizeof text,
        "%s\n%s.\n\n"
        "A crash report was saved:\n%s\n\n"
        "It holds the game's logs and settings, your PC's specs and, for a crash or freeze, a few small pieces of "
        "the game's memory from that moment: no saves, none of the game's files, and your user name is taken out.\n\n"
        "Please report it on GitHub (you need a free account):\n"
        "1. Press Yes. The report page opens in your browser, and a folder with the zip selected.\n"
        "2. Sign in, then say what you were doing when it happened.\n"
        "3. Drag the zip from the folder into the \"Crash report\" box, wait until it has uploaded, then "
        "submit the issue.\n\n"
        "Press No to report it later: the zip stays in the crash-reports folder, with these steps in "
        RP_HOWTO ". The address is\n" RP_PAGE "\n\n"
        "Report it now?",
        lead, why, zip);
    if (tp_ask_report(text, RP_ISSUES, zip)) tp_log(TPL_REPORT, "the player chose to report it");
}

/* ---- this run ------------------------------------------------------------------------------- */
/* The framework's exit report, written by its own exit hook just before ours (it was registered later), says
 * the program ended by itself while the game ran: reason "atexit" and no exit origin. A player's way out (the
 * close button, Alt+F4, Quit to Desktop) says "sdl_window_close", the debug port "tcp_quit", a console or a
 * signal its own; a launcher closed before the game ran doesn't count (rp_ran). */
static int rp_ended_by_itself(void) {
    char path[600], reason[64], origin[64];
    size_t n;
    char *t;
    if (rp_ran < 120u) return 0;
    if (rp_mtime(rp_path("psx_last_run_report.json", path, sizeof path)) < rp_start) return 0;
    if (!(t = rp_read(path, &n, RP_FILE_CAP))) return 0;
    const int yes = rp_json_str(t, "reason", reason, sizeof reason) && strcmp(reason, "atexit") == 0 &&
                    rp_json_str(t, "exit_origin", origin, sizeof origin) && strcmp(origin, "unknown") == 0;
    free(t);
    return yes;
}

/* A frozen game closed by a signal (Linux: Steam's Stop, Ctrl+C, kill; a console's close on Windows) runs the
 * normal exit, so the next start would see a clean end and say nothing. On Windows a frozen game is ended from
 * Task Manager, which runs no exit and is reported at the next start. So: closed that way after the freeze
 * watch dumped a freeze this run, it is reported now, as a freeze. (Not "no frame for a while": the rewind
 * filmstrip and the frame pacer stop frames on purpose; the watch is told about those, a timer isn't.) */
static int rp_closed_while_frozen(void) {
    char path[600], origin[64];
    size_t n;
    char *t;
    if (rp_ran < 120u) return 0;
    if (rp_mtime(rp_path("psx_last_run_report.json", path, sizeof path)) < rp_start) return 0;
    if (!(t = rp_read(path, &n, RP_FILE_CAP))) return 0;
    const int by_signal = rp_json_str(t, "exit_origin", origin, sizeof origin) &&
                          (strncmp(origin, "signal_", 7) == 0 || strncmp(origin, "console_", 8) == 0);
    free(t);
    if (!by_signal) return 0;
    int dumped = 0;
    if (rp_mtime(rp_path("psx_freeze_heartbeat.json", path, sizeof path)) >= rp_start && (t = rp_read(path, &n, RP_FILE_CAP))) {
        dumped = rp_json_num(t, "automatic_freeze_dumps") > 0;
        free(t);
    }
    return dumped;
}

static void rp_at_exit(void) {
    if (!rp_marked) return;
    const char *fatal = tp_fatal_reason();
    char why[512], zip[700];
    if (fatal) {                                   /* a fatal stop: the zip now, before the window goes */
        char reason[400];
        snprintf(reason, sizeof reason, "%s", fatal);
        rp_squeeze(reason);
        rp_crash_words(reason, why, sizeof why);
        why[0] = (char)toupper((unsigned char)why[0]);
        if (rp_make_zip(why, rp_start, zip, sizeof zip)) rp_ask("Treasure Planet Recompiled has to close.", why, zip);
    } else if (rp_ended_by_itself()) {
        snprintf(why, sizeof why, "The game closed by itself while it was running (its program ended; no error was caught)");
        tp_log(TPL_REPORT, "%s", why);
        if (rp_make_zip(why, rp_start, zip, sizeof zip)) rp_ask("Treasure Planet Recompiled closed unexpectedly.", why, zip);
    } else if (rp_closed_while_frozen()) {
        snprintf(why, sizeof why, "The game stopped responding (it froze), then it was closed");
        tp_log(TPL_REPORT, "%s", why);
        if (rp_make_zip(why, rp_start, zip, sizeof zip)) rp_ask("Treasure Planet Recompiled stopped responding.", why, zip);
    }
    char path[600];
    tp_remove(rp_path("logs/session.txt", path, sizeof path));
    rp_marked = 0;
}

static void rp_rotate(void) {
    char a[600], b[600];
    tp_remove(rp_path("logs/previous_run.log", b, sizeof b));
    tp_rename(rp_path("logs/last_run.log", a, sizeof a), b);
    tp_remove(rp_path("logs/previous_run.2.log", b, sizeof b));
    tp_rename(rp_path("logs/last_run.2.log", a, sizeof a), b);
}

void tp_report_start(void) {
    if (!tp_report_wanted()) return;
    rp_test_crash = getenv("TP_TEST_CRASH");
    char path[600], line[512] = "";
    tp_make_dir(rp_path("logs", path, sizeof path));
    rp_start = (long long)time(NULL);
    size_t n;
    char *m = rp_read(rp_path("logs/session.txt", path, sizeof path), &n, 4096);
    if (m) {                                       /* the last run did not end normally */
        unsigned pid = 0;
        long long started = 0;
        const char *p = strstr(m, "pid ");
        if (p) pid = (unsigned)strtoul(p + 4, NULL, 10);
        p = strstr(m, "start ");
        if (p) started = strtoll(p + 6, NULL, 10);
        free(m);
        if (pid && pid != tp_process_id() && tp_process_alive(pid)) {
            tp_log(TPL_REPORT, "another copy of the game is running (process %u): its log and crash watch stay its own", pid);
            return;
        }
        char why[400], zip[700];
        if (rp_why(started, why, sizeof why)) {
            char lead[480];
            snprintf(lead, sizeof lead, "%c%s", toupper((unsigned char)why[0]), why + 1);
            if (rp_make_zip(lead, started, zip, sizeof zip))
                rp_ask("Treasure Planet Recompiled did not close normally last time.", lead, zip);
            snprintf(line, sizeof line, "the last run ended badly (%s): reported", why);
        } else {
            snprintf(line, sizeof line, "the last run ended without its normal exit, and nothing went wrong in it that the "
                                        "framework saw (a relaunch, a shutdown, or ended from outside): no report");
        }
    }
    rp_rotate();
    if (tp_output_is_free() && tp_output_to(rp_path("logs/last_run.log", path, sizeof path))) rp_logging = 1;
    FILE *f = tp_fopen(rp_path("logs/session.txt", path, sizeof path), "w");
    if (f) {
        fprintf(f, "pid %u\nstart %lld\n", tp_process_id(), rp_start);
        fclose(f);
        rp_marked = 1;
        if (!rp_exit_hooked) { rp_exit_hooked = 1; atexit(rp_at_exit); }
    }
    tp_log(TPL_REPORT, "crash reports on: %s, crash reports go in crash-reports", rp_logging ? "this run's output goes to logs/last_run.log" : "the output stays where it was");
    if (line[0]) tp_log(TPL_REPORT, "%s", line);
}

static void rp_cap_log(void) {
    if (tp_output_size() < RP_LOG_CAP) return;
    char path[600];
    FILE *f = tp_fopen(rp_path("logs/last_run.2.log", path, sizeof path), "w");
    if (f) {
        fprintf(f, "(this run's log goes on from %s; this file keeps its newest lines, older ones were dropped)\n",
                rp_rolls ? "an earlier part of this file" : "last_run.log");
        fclose(f);
    }
    if (!tp_output_to(path)) { rp_logging = 0; return; }
    ++rp_rolls;
}

static void rp_kernel_watch(void) {
    if (!kv_armed) {                               /* from the title menu, or a level in play, on */
        const uint32_t slot = tp_r32(TP_LEVEL_CUR);
        if ((slot == TP_SLOT_TITLE && tp_r32(TP_MENU_PAGE) == TP_FE_MENU_MAIN) ||
            (slot >= 1u && slot <= 19u && tp_r32(TP_GAME_STATE) == TP_STATE_PLAY)) {
            for (unsigned i = 0; i < KV_WORDS; ++i) kv_boot[i] = tp_r32(0x80000000u + KV_LO + 4u * i);
            kv_armed = 1;
        }
        return;
    }
    char what[160] = "";
    size_t wn = 0;
    unsigned changed = 0;
    for (unsigned i = 0; i < KV_WORDS; ++i) {
        const uint32_t a = 0x80000000u + KV_LO + 4u * i, now = tp_r32(a);
        if (now == kv_boot[i]) continue;
        if (changed < 3u && wn < sizeof what)
            wn += (size_t)snprintf(what + wn, sizeof what - wn, "%s0x%02X %08X -> %08X", changed ? ", " : "", KV_LO + 4u * i, kv_boot[i], now);
        tp_w32(a, kv_boot[i]);
        ++changed;
    }
    if (!changed) return;
    ++kv_repairs;
    if (kv_repairs <= 5u || kv_repairs % 600u == 0u)
        tp_log(TPL_GERR, "MEMORY DAMAGE: %u word%s of the BIOS call vectors in kernel memory overwritten (%s); put back (%u time%s this run)",
               changed, changed == 1u ? "" : "s", what, kv_repairs, kv_repairs == 1u ? "" : "s");
    if (!kv_reported && rp_marked) {
        kv_reported = 1;
        char why[320], zip[700];
        snprintf(why, sizeof why, "The game's memory was damaged while it ran (the BIOS call vectors in kernel memory: %s); "
                                  "it was put back and the game went on", what);
        if (rp_make_zip(why, rp_start, zip, sizeof zip))
            tp_note(8000, "%s", RP_KV_NOTE);
    }
}

void tp_report_exit(void) { rp_at_exit(); }

void tp_report_frame(void) {
    if (rp_ran < 0xFFFFFFFFu) ++rp_ran;
    if (rp_test_crash && rp_ran == 600u) {
        tp_log(TPL_REPORT, "TP_TEST_CRASH=%s: crashing on purpose, for a test", rp_test_crash);
        tp_test_crash(rp_test_crash);
    }
    if (rp_logging && ++rp_vblanks % 60u == 0u) rp_cap_log();
    rp_kernel_watch();
}

_Static_assert(sizeof RP_KV_NOTE <= 64u, "the note must fit the framework's on-screen line (63 characters)");
