/*
 * The fallback wait of the desktop menu, dialog and tool loops
 * (src/common/frame_fallback.c): when a frame is held, for how long, and
 * that a frame some other wait held back is never held again.
 */

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../../src/common/frame_fallback.h"
#include "test_harness.h"

#define FF_US(us) ((uint64_t)(us) * 1000ull)
#define FF_MS(ms) ((uint64_t)(ms) * 1000000ull)
#define FF_PERIOD(hz) ((uint64_t)(1e9 / (hz)))
/* The shortest frame that is not short at hz: 0.6 of a period, rounded up
 * (framePacingFrameShort). */
#define FF_NOT_SHORT(hz) ((FF_PERIOD(hz) * 3 + 4) / 5)

/* One pass of a loop: the loop's own work and present take workNs, then the
 * rule is asked. Returns how long the frame was held (0 for not held) and
 * moves *clock to the frame's end. */
static uint64_t ffStep(FrameFallback *f, uint64_t *clock, uint64_t workNs,
                       double fastestHz, bool shown, bool freeWhenShown) {
    uint64_t until;
    uint64_t held = 0;
    *clock += workNs;
    until = frameFallbackDeadline(f, *clock, fastestHz, shown, freeWhenShown);
    if (until != 0) {
        held = until - *clock;
        *clock = until;
    }
    frameFallbackEnded(f, *clock);
    return held;
}

/* A loop held by vsync is never held again, at any refresh rate, with the
 * fastest display at that rate or faster. */
int run_frame_fallback_vsync_untouched(void) {
    static const double rates[] = { 30.0, 50.0, 59.94, 60.0, 75.0, 120.0,
                                    144.0, 240.0, 360.0, 500.0 };
    size_t r;
    for (r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        FrameFallback f;
        uint64_t clock = FF_MS(1000);
        int i;
        memset(&f, 0, sizeof f);
        for (i = 0; i < 1000; i++) {
            /* A held frame lasts one period, give or take a little. */
            uint64_t len = FF_PERIOD(rates[r]) - (i % 2 ? FF_US(200) : 0);
            UT_ASSERT_MSG(ffStep(&f, &clock, len, rates[r], true, false) == 0,
                          "%.2f Hz frame %d", rates[r], i);
        }
        /* With a faster display elsewhere, still never held. */
        memset(&f, 0, sizeof f);
        for (i = 0; i < 1000; i++) {
            UT_ASSERT_MSG(ffStep(&f, &clock, FF_PERIOD(rates[r]), 500.0, true,
                                 false) == 0,
                          "%.2f Hz under a 500 Hz display, frame %d",
                          rates[r], i);
        }
    }
    /* A few quick frames after a stall (frames in flight filling up), then
     * held ones: never held. */
    {
        FrameFallback f;
        uint64_t clock = FF_MS(1000);
        int round, i;
        memset(&f, 0, sizeof f);
        for (round = 0; round < 50; round++) {
            for (i = 0; i < FRAME_FALLBACK_SHORT_RUN - 1; i++) {
                UT_ASSERT(ffStep(&f, &clock, FF_US(300), 60.0, true, false) == 0);
            }
            UT_ASSERT(ffStep(&f, &clock, FF_MS(40), 60.0, true, false) == 0);
            for (i = 0; i < 10; i++) {
                UT_ASSERT(ffStep(&f, &clock, FF_PERIOD(60.0), 60.0, true, false) == 0);
            }
        }
    }
    return 0;
}

/* Frames shorter than 0.6 of a period: the first FRAME_FALLBACK_SHORT_RUN - 1
 * go unheld, then each is made to last one period of the fastest display. */
int run_frame_fallback_short_run(void) {
    FrameFallback f;
    uint64_t clock = FF_MS(5000);
    int i;
    memset(&f, 0, sizeof f);

    /* The first frame has nothing to measure from. */
    UT_ASSERT(ffStep(&f, &clock, FF_US(100), 144.0, true, false) == 0);
    for (i = 1; i < FRAME_FALLBACK_SHORT_RUN; i++) {
        UT_ASSERT_MSG(ffStep(&f, &clock, FF_US(100), 144.0, true, false) == 0,
                      "frame %d", i);
    }
    /* Held so that work and wait make one 144 Hz period. */
    UT_ASSERT(ffStep(&f, &clock, FF_US(100), 144.0, true, false) ==
              FF_PERIOD(144.0) - FF_US(100));
    UT_ASSERT(ffStep(&f, &clock, FF_MS(2), 144.0, true, false) ==
              FF_PERIOD(144.0) - FF_MS(2));

    /* One frame of 0.6 of a period or more ends the run at once. */
    UT_ASSERT(ffStep(&f, &clock, FF_NOT_SHORT(144.0), 144.0, true, false) == 0);
    for (i = 0; i < FRAME_FALLBACK_SHORT_RUN - 1; i++) {
        UT_ASSERT(ffStep(&f, &clock, FF_US(100), 144.0, true, false) == 0);
    }
    UT_ASSERT(ffStep(&f, &clock, FF_US(100), 144.0, true, false) != 0);

    /* Just under 0.6 of a period counts as short. */
    memset(&f, 0, sizeof f);
    UT_ASSERT(ffStep(&f, &clock, FF_MS(1), 60.0, true, false) == 0);
    for (i = 0; i < FRAME_FALLBACK_SHORT_RUN - 1; i++) {
        UT_ASSERT(ffStep(&f, &clock, FF_NOT_SHORT(60.0) - 1, 60.0, true, false) == 0);
    }
    UT_ASSERT(ffStep(&f, &clock, FF_NOT_SHORT(60.0) - 1, 60.0, true, false) ==
              FF_PERIOD(60.0) - (FF_NOT_SHORT(60.0) - 1));
    return 0;
}

/* While held, every FRAME_FALLBACK_RETEST held frames the run starts again,
 * so the next frames are measured unheld; a present that waits again then
 * ends the holding for good. */
int run_frame_fallback_retest(void) {
    FrameFallback f;
    uint64_t clock = FF_MS(5000);
    int i, held = 0, unheld = 0;
    memset(&f, 0, sizeof f);

    /* Into holding. */
    for (i = 0; i < FRAME_FALLBACK_SHORT_RUN + 1; i++) {
        (void)ffStep(&f, &clock, FF_US(500), 60.0, true, false);
    }
    /* Over ten retest cycles a spinning loop is held for all but the short
     * run each time. */
    for (i = 0; i < 10 * (FRAME_FALLBACK_RETEST + FRAME_FALLBACK_SHORT_RUN - 1);
         i++) {
        if (ffStep(&f, &clock, FF_US(500), 60.0, true, false) != 0) held++;
        else unheld++;
    }
    UT_ASSERT_MSG(held == 10 * FRAME_FALLBACK_RETEST, "held %d", held);
    UT_ASSERT_MSG(unheld == 10 * (FRAME_FALLBACK_SHORT_RUN - 1), "unheld %d", unheld);

    /* Vsync comes back: the frames measured unheld last a period, and no
     * frame is held from then on. */
    for (i = 0; i < FRAME_FALLBACK_RETEST; i++) {
        (void)ffStep(&f, &clock, FF_US(500), 60.0, true, false);
    }
    for (i = 0; i < FRAME_FALLBACK_RETEST + FRAME_FALLBACK_SHORT_RUN; i++) {
        if (ffStep(&f, &clock, FF_PERIOD(60.0), 60.0, true, false) != 0) {
            break;
        }
    }
    UT_ASSERT(i == FRAME_FALLBACK_RETEST + FRAME_FALLBACK_SHORT_RUN);
    return 0;
}

/* No window shown: every frame after the first lasts at least 1/60 s,
 * whatever the displays, and a frame already that long is not held. */
int run_frame_fallback_hidden(void) {
    FrameFallback f;
    uint64_t clock = FF_MS(5000);
    uint64_t hiddenPeriod = FF_PERIOD(FRAME_FALLBACK_HIDDEN_HZ);
    int i;
    memset(&f, 0, sizeof f);

    UT_ASSERT(ffStep(&f, &clock, FF_US(100), 240.0, false, false) == 0);
    for (i = 0; i < 20; i++) {
        UT_ASSERT(ffStep(&f, &clock, FF_US(100), 240.0, false, false) ==
                  hiddenPeriod - FF_US(100));
    }
    /* A present that waited a while on its own is held only for the rest. */
    UT_ASSERT(ffStep(&f, &clock, FF_MS(10), 240.0, false, false) ==
              hiddenPeriod - FF_MS(10));
    UT_ASSERT(ffStep(&f, &clock, FF_MS(20), 240.0, false, false) == 0);

    /* Shown again: the count starts from nothing, so frames held by vsync
     * are never held, and spinning ones only after a run. */
    for (i = 0; i < FRAME_FALLBACK_SHORT_RUN * 3; i++) {
        UT_ASSERT(ffStep(&f, &clock, FF_PERIOD(240.0), 240.0, true, false) == 0);
    }
    for (i = 0; i < FRAME_FALLBACK_SHORT_RUN - 1; i++) {
        UT_ASSERT(ffStep(&f, &clock, FF_US(100), 240.0, true, false) == 0);
    }
    UT_ASSERT(ffStep(&f, &clock, FF_US(100), 240.0, true, false) != 0);
    return 0;
}

/* freeWhenShown: a shown window is never held, a hidden one still is. */
int run_frame_fallback_free_when_shown(void) {
    FrameFallback f;
    uint64_t clock = FF_MS(5000);
    int i;
    memset(&f, 0, sizeof f);

    for (i = 0; i < 500; i++) {
        UT_ASSERT(ffStep(&f, &clock, FF_US(50), 60.0, true, true) == 0);
    }
    UT_ASSERT(ffStep(&f, &clock, FF_US(50), 60.0, false, true) ==
              FF_PERIOD(FRAME_FALLBACK_HIDDEN_HZ) - FF_US(50));
    UT_ASSERT(ffStep(&f, &clock, FF_US(50), 60.0, true, true) == 0);
    return 0;
}

/* A display that gives no rate, or one under 20: a short frame is one
 * under 1 ms and a held frame lasts 1/60 s, so a vsync at any rate up to
 * 500 Hz is never taken for a loop that does not wait. A clock that goes
 * back starts again without a wait. */
int run_frame_fallback_rates(void) {
    static const double unknown[] = { 0.0, -1.0, 10.0, 19.9 };
    size_t r;
    int i;
    for (r = 0; r < sizeof(unknown) / sizeof(unknown[0]) + 1; r++) {
        double hz = r < sizeof(unknown) / sizeof(unknown[0]) ? unknown[r] : NAN;
        FrameFallback f;
        uint64_t clock = FF_MS(5000);
        memset(&f, 0, sizeof f);
        /* Held by a 500 Hz vsync, or one of 240 Hz: never held again. */
        for (i = 0; i < 200; i++) {
            UT_ASSERT_MSG(ffStep(&f, &clock, FF_PERIOD(500.0), hz, true, false) == 0,
                          "%g Hz, frame %d", hz, i);
            UT_ASSERT_MSG(ffStep(&f, &clock, FF_PERIOD(240.0), hz, true, false) == 0,
                          "%g Hz, frame %d", hz, i);
        }
        for (i = 0; i < FRAME_FALLBACK_SHORT_RUN; i++) {
            (void)ffStep(&f, &clock, FF_US(900), hz, true, false);
        }
        UT_ASSERT(ffStep(&f, &clock, FF_US(900), hz, true, false) ==
                  FF_PERIOD(60.0) - FF_US(900));
        UT_ASSERT(ffStep(&f, &clock, FF_US(999), hz, true, false) != 0);
        UT_ASSERT(ffStep(&f, &clock, FF_MS(1), hz, true, false) == 0);
        /* Hidden: held to 1/60 s as with a known rate. */
        UT_ASSERT(ffStep(&f, &clock, FF_MS(1), hz, false, false) ==
                  FF_PERIOD(FRAME_FALLBACK_HIDDEN_HZ) - FF_MS(1));
    }
    /* A known rate: 9 ms is short at 60 Hz, 10 ms is not. */
    {
        FrameFallback f;
        uint64_t clock = FF_MS(5000);
        memset(&f, 0, sizeof f);
        for (i = 0; i < FRAME_FALLBACK_SHORT_RUN; i++) {
            (void)ffStep(&f, &clock, FF_MS(9), 60.0, true, false);
        }
        UT_ASSERT(ffStep(&f, &clock, FF_MS(9), 60.0, true, false) ==
                  FF_PERIOD(60.0) - FF_MS(9));
        UT_ASSERT(ffStep(&f, &clock, FF_MS(10), 60.0, true, false) == 0);
    }
    {
        FrameFallback f;
        memset(&f, 0, sizeof f);
        frameFallbackEnded(&f, FF_MS(5000));
        UT_ASSERT(frameFallbackDeadline(&f, FF_MS(4000), 60.0, false, false) == 0);
        UT_ASSERT(frameFallbackDeadline(&f, FF_MS(4000), 60.0, true, false) == 0);
    }
    return 0;
}
