/* test_rate.c - more pictures than one in between (psx_motion_rate.h): on any screen every refresh gets one picture, each
 * shows the moment its refresh falls on, all are ready in time, and it finds its feet again after a pause. */
#include "tp_test.h"
#include "psx_motion_rate.h"
#include <math.h>
#include <stdlib.h>

#define MS 1.0e6
static unsigned seed;
static double any(double from, double to) { seed = seed * 1103515245u + 12345u; return from + (to - from) * (double)(seed >> 8 & 0xFFFFu) / 65535.0; }

typedef struct { int pictures, late, twice, none, uneven, order; double delay, lag; } seen;

/* `rows` pictures of the game on a screen of `hz`: the next one is known 3 to 7 ms after a picture came on screen */
static seen play(PsxMotionRate *r, double hz, int every, int known, int rows, double *clock) {
    const double refresh = 1.0e9 / hz, span = 2.0 * 16.7176 * MS, phase = 1.23 * MS;
    double at[PSX_MOTION_ROW], last_at = 0.0, last_what = 0.0, delay = 0.0;
    float share[PSX_MOTION_ROW];
    seen s = { 0 };
    for (int k = 0; k < rows; ++k) {
        const double shown = *clock, now = shown + any(3.0, 7.0) * MS;
        const double refresh_at = known ? floor((now - phase) / refresh) * refresh + phase : 0.0;
        const int n = psx_motion_rate_row(r, now, shown, span, refresh, every, refresh_at, at, share);
        double t = now;
        for (int i = 0; i < n; ++i) {
            const double what = shown + share[i] * span;
            t += (i ? 1.0 : 2.0) * MS;                  /* made one after the other */
            if (k >= 60) {                              /* it has settled */
                ++s.pictures;
                s.late += t > at[i];
                s.order += share[i] < 0.0f || share[i] >= 1.0f || at[i] <= last_at;
                const double step = (at[i] - last_at) / (refresh * every), went = (what - last_what) / (refresh * every);
                s.uneven += fabs(went - 1.0) > 0.2;
                if (known) {
                    const double slots = floor((at[i] - phase) / refresh) - floor((last_at - phase) / refresh);
                    s.twice += slots < every;
                    s.none += slots > every;
                } else { s.twice += step < 0.95; s.none += step > 1.05; }
            }
            last_at = at[i]; last_what = what;
        }
        psx_motion_rate_cost(r, 2.0 * MS, 1);
        psx_motion_rate_cost(r, 1.0 * MS, 0);
        if (r->delay > delay) delay = r->delay;
        *clock += span;
    }
    s.delay = delay / MS;
    return s;
}

/* A screen of 165 Hz: the game's own work takes 12 ms of 33.4, a picture in between `cost` ms. As in main.cpp a row may end about 10 ms after
 * the clock, and what would come later than that is left out */
typedef struct { int changes, half; double missed; } load_seen;
static load_seen load_play(PsxMotionLoad *l, double cost, double wobble, int rows) {
    const double span = 2.0 * 16.7176 * MS, own = 12.0 * MS;
    load_seen s = { 0 };
    double behind = 0.0, over = 0.0, left_out = 0.0, all = 0.0;
    for (int k = 0; k < rows; ++k) {
        const double c = (cost + any(-wobble, wobble)) * MS, every = 1.0e9 / 165.0 * (1 + l->slower);
        const int n = (int)((over + span) / every), room = (int)((span - own + 10.0 * MS - behind) / c), fit = room < n ? room : n;
        over += span - n * every;
        const double left = span - own - behind - fit * c;
        behind = left < 0.0 ? -left : 0.0;
        left_out += n - fit; all += n; s.half += l->slower;
        s.changes += psx_motion_load(l, left, (double)(n - fit) / n, l->slower ? c * span / (every / (1 + l->slower)) * (1.0 / l->slower - 1.0 / (1 + l->slower)) : 0.0, 1);
    }
    s.missed = 100.0 * left_out / all;
    return s;
}

static void heavy_views(void) {
    tt_section("a heavy view: fewer pictures while it lasts, and no longer");
    PsxMotionLoad l = { 0 };
    load_seen s = load_play(&l, 3.1, 0.2, 300);
    CHECK(!s.changes && s.missed == 0.0, "3.1 ms each fit: %d changes, %.1f %% missing", s.changes, s.missed);
    s = load_play(&l, 6.4, 0.3, 300);
    CHECK(s.changes == 1 && l.slower == 1 && s.missed <= 3.0, "6.4 ms don't: %d changes, slower %d, %.1f %% missing in ten seconds", s.changes, l.slower, s.missed);
    s = load_play(&l, 3.1, 0.2, 90);
    CHECK(s.changes == 1 && !l.slower && s.half <= 40 && s.missed == 0.0, "light again: back after %d rows (30 a second), %.1f %% missing", s.half, s.missed);
    s = load_play(&l, 3.75, 0.25, 1800);
    CHECK(!s.changes && s.missed < 1.0, "just fitting, a minute long: %d changes, %.1f %% missing", s.changes, s.missed);
    s = load_play(&l, 4.1, 0.25, 1800);
    CHECK(!s.changes && s.missed > 2.0 && s.missed < 10.0, "a twentieth too much: %d changes, %.1f %% missing", s.changes, s.missed);
    s = load_play(&l, 5.0, 0.25, 1800);
    CHECK(s.changes == 1 && s.half > 1700, "a quarter too much: half the pictures, and it stays there: %d changes, %d rows", s.changes, s.half);
    l = (PsxMotionLoad){ 0 };
    int one = 0;
    for (int k = 0; k < 300; ++k) one += psx_motion_load(&l, (k % 60 == 59 ? -40.0 : 8.0) * MS, k % 60 == 59 ? 0.8 : 0.0, 0.0, 2);
    CHECK(!one, "a hiccup every two seconds changes nothing: %d changes", one);
    l.slower = 1;
    CHECK(psx_motion_load(&l, 5.0 * MS, 0.0, 0.0, 0) && !l.slower, "another screen, where half would be too few");
}

void test_rate(void) {
    heavy_views();
    static const double hz[] = { 50.0, 72.0, 75.0, 90.0, 100.0, 119.88, 144.0, 164.997, 180.0, 240.0 };
    tt_section("a picture at every refresh");
    for (unsigned k = 0; k < sizeof hz / sizeof *hz; ++k) for (int known = 0; known < 2; ++known) {
        PsxMotionRate r = { 0 };
        double clock = 5.0e14;                          /* six days of a running PC */
        seed = 7u + k;
        const seen s = play(&r, hz[k], 1, known, 1200, &clock);
        const double want = (1200 - 60) * 2.0 * 16.7176 * hz[k] / 1000.0;
        CHECK(fabs(s.pictures - want) <= 3.0, "%.0f Hz: %d pictures of %.0f", hz[k], s.pictures, want);
        CHECK(!s.twice && !s.none, "%.0f Hz: %d refreshes with two pictures, %d with none", hz[k], s.twice, s.none);
        CHECK(!s.late, "%.0f Hz: %d of %d pictures were not ready", hz[k], s.late, s.pictures);
        CHECK(!s.order, "%.0f Hz: %d out of order", hz[k], s.order);
        CHECK(s.uneven <= s.pictures / 500, "%.0f Hz: %d of %d steps were uneven", hz[k], s.uneven, s.pictures);
        CHECK(s.delay > 5.0 && s.delay < 10.0, "%.0f Hz: shown %.1f ms later", hz[k], s.delay);
    }
    tt_section("a very fast screen: at every second refresh");
    {
        PsxMotionRate r = { 0 };
        double clock = 1.0e12;
        const seen s = play(&r, 360.0, 2, 1, 600, &clock);
        CHECK(!s.twice && !s.none && !s.late, "%d, %d, %d late", s.twice, s.none, s.late);
        CHECK(fabs(r.period - 1.0e9 / 180.0) < 1.0, "180 a second");
    }
    tt_section("a pause, another screen, a slow PC");
    {
        PsxMotionRate r = { 0 };
        double clock = 1.0e12;
        seen s = play(&r, 165.0, 1, 1, 300, &clock);
        clock += 2.0e9;                                 /* a loading screen: it begins again at once, not where it was */
        const double was = clock;
        double at[PSX_MOTION_ROW];
        float share[PSX_MOTION_ROW];
        int n = psx_motion_rate_row(&r, was + 5.0 * MS, was, 33.4352 * MS, 1.0e9 / 165.0, 1, 0.0, at, share);
        CHECK(n >= 5 && at[0] >= was + 5.0 * MS && at[0] < was + 12.0 * MS && share[0] == 0.0f, "after a pause: %d pictures, the first after %.1f ms", n, (at[0] - was) / MS);
        s = play(&r, 60.0, 1, 1, 200, &clock);          /* the window went to the other screen */
        CHECK(!s.twice && !s.none, "another screen");
        PsxMotionRate slow = { 0 };
        n = psx_motion_rate_row(&slow, was + 30.0 * MS, was, 33.4352 * MS, 1.0e9 / 165.0, 1, 0.0, at, share);
        CHECK(n >= 5 && slow.delay <= 0.4 * 33.4352 * MS + 1.0, "never later than two fifths of a picture's time (%.1f ms)", slow.delay / MS);
        CHECK(!psx_motion_rate_row(&slow, 0.0, 0.0, 0.0, 1.0, 1, 0.0, at, share) && !psx_motion_rate_row(&slow, 0.0, 0.0, 1.0, 0.0, 1, 0.0, at, share), "nothing without a time");
        n = psx_motion_rate_row(&slow, 1.0e12, 1.0e12, 33.4352 * MS, 1.0e9 / 2000.0, 1, 0.0, at, share);
        CHECK(n == PSX_MOTION_ROW, "no more than a row holds");
    }
    tt_section("a PC that can't keep up: fewer for a while, seldom tried again, and all of them once it can");
    for (int needs = 1; needs <= 3; ++needs) {                                      /* steps down it takes until it keeps up */
        PsxMotionRest r = { 0 };
        int full = 0, full_late = 0, most = 0;
        CHECK(!psx_motion_rest_judge(&r, 100, 200) && !psx_motion_rest_judge(&r, 0, 200) && !r.slower, "one bad moment alone changes nothing");
        for (int k = 0; k < 4000; ++k) {
            full += !r.slower; if (k >= 1000) full_late += !r.slower;
            (void)psx_motion_rest_judge(&r, r.slower < needs ? 60u : 3u, 200u);
            if (r.slower > most) most = r.slower;
        }
        CHECK(most == needs, "%d steps needed, %d taken", needs, most);
        CHECK(full_late <= 60, "needs %d: %d of the last 3000 judgements at the full number again (all: %d)", needs, full_late, full);
        int back = 0;
        while (r.slower && back < 1000) { (void)psx_motion_rest_judge(&r, 0u, 200u); ++back; }
        CHECK(!r.slower && back <= 160 + needs * PSX_MOTION_REST, "needs %d: the full number is back after %d judgements", needs, back);
        for (int k = 0; k < PSX_MOTION_FINE + 1; ++k) (void)psx_motion_rest_judge(&r, 0u, 200u);
        CHECK(r.next_rest == PSX_MOTION_REST && !r.slower, "a good while makes the next rest a short one again (%d)", r.next_rest);
        CHECK(!psx_motion_rest_judge(&r, 9u, 10u) && !psx_motion_rest_judge(&r, 9u, 10u) && !r.slower, "too few pictures to judge by");
    }
}
