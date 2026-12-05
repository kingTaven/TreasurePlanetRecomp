/* test_log.c - the log ring keeps the newest lines in order. */
#include "tp_test.h"
#include "tp_log.h"
#include <string.h>

void test_log(void) {
    tt_section("log ring");
    for (int i = 0; i < TP_LOG_RING + 5; ++i) tp_log(TPL_DEBUG, "line %d", i);
    const char *newest = tp_log_recent(0), *oldest = tp_log_recent(TP_LOG_RING - 1);
    char want[64];
    snprintf(want, sizeof want, "tpdebug: line %d", TP_LOG_RING + 4);
    CHECK(newest && strcmp(newest, want) == 0, "newest line is \"%s\"", newest ? newest : "(none)");
    snprintf(want, sizeof want, "tpdebug: line %d", 5);
    CHECK(oldest && strcmp(oldest, want) == 0, "oldest line is \"%s\"", oldest ? oldest : "(none)");
    CHECK(tp_log_recent(TP_LOG_RING) == NULL, "ring has more than %d lines", TP_LOG_RING);
}
