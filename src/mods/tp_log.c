/* tp_log.c - see tp_log.h */
#include "tp_log.h"
#include "tp_platform.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "host_osd.h"

static const char *const tp_prefix[TPL_COUNT] = {
    "tpcr", "tpsp", "tprd", "tphud", "tpws", "tplv", "tpin", "tphit", "tpfly", "tpdebug", "tpmem", "tprs",
    "tpgame", "tpsys", "tperr", "tpwatch", "tpcon", "tplvl", "tprep", "tpsixty",
};

static tp_log_entry tp_ring[TP_LOG_RING];
static unsigned tp_ring_next = 0, tp_ring_count = 0;
static unsigned long tp_changes = 0;
static uint64_t tp_t0 = 0;

const char *tp_log_prefix(tp_log_cat cat) { return (unsigned)cat < TPL_COUNT ? tp_prefix[cat] : "tp"; }

static tp_log_entry *tp_newest(void) {
    return tp_ring_count ? &tp_ring[(tp_ring_next + TP_LOG_RING - 1u) % TP_LOG_RING] : NULL;
}

static void tp_log_line_d(tp_log_cat cat, const char *msg, int detail) {
    const uint64_t now = tp_time_now();
    if (!tp_t0) tp_t0 = now;
    const double t = (double)(now - tp_t0) / tp_time_freq();
    tp_log_entry *last = tp_newest();
    ++tp_changes;
    if (last && last->cat == cat && last->detail == detail && strncmp(last->text, msg, TP_LOG_LINE - 1u) == 0) {
        ++last->repeat;                               /* the same line again: count it */
        last->t = t;
        return;
    }
    if (last && last->repeat > 1u) {                  /* close the count on stdout */
        fprintf(stdout, "%s: (the line above came %u times)\n", tp_log_prefix(last->cat), last->repeat);
    }
    fprintf(stdout, "%s: %s\n", tp_log_prefix(cat), msg);
    fflush(stdout);
    tp_log_entry *e = &tp_ring[tp_ring_next];
    e->cat = cat; e->repeat = 1u; e->t = t; e->detail = detail;
    snprintf(e->text, sizeof e->text, "%s", msg);
    tp_ring_next = (tp_ring_next + 1u) % TP_LOG_RING;
    if (tp_ring_count < TP_LOG_RING) ++tp_ring_count;
}

static void tp_log_line(tp_log_cat cat, const char *msg) { tp_log_line_d(cat, msg, 0); }

void tp_log_detail(tp_log_cat cat, const char *fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    tp_log_line_d(cat, msg, 1);
}

void tp_log(tp_log_cat cat, const char *fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    tp_log_line(cat, msg);
}

void tp_note(int ms, const char *fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    host_osd_push(msg, ms);
    tp_log_line(TPL_DEBUG, msg);
}

const tp_log_entry *tp_log_at(unsigned index) {
    if (index >= tp_ring_count) return NULL;
    return &tp_ring[(tp_ring_next + TP_LOG_RING - 1u - index) % TP_LOG_RING];
}

const char *tp_log_recent(unsigned index) {
    static char buf[4][TP_LOG_LINE + 16];
    static unsigned k = 0;
    const tp_log_entry *e = tp_log_at(index);
    if (!e) return NULL;
    char *out = buf[k++ & 3u];
    snprintf(out, sizeof buf[0], "%s: %s", tp_log_prefix(e->cat), e->text);
    return out;
}

unsigned long tp_log_changes(void) { return tp_changes; }
