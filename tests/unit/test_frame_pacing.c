/*
 * The rules of the Frame rate setting
 * (src/client_frontend/frame_pacing.c): the choice read from and written
 * to the preferences, which way each choice paces on a display of a given
 * refresh rate, the deadline the pacer waits to, the test for vsync that
 * is not holding frames back, and how many refreshes the menu's background
 * game lets pass per frame.
 */

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "frame_pacing.h"
#include "test_harness.h"

#define FP_MS(ms) ((uint64_t)(ms) * 1000000ull)

int run_frame_pacing_pref_parse(void) {
    static const int oldSlow[] = { 19, 23, 28, 37 };
    static const int oldOther[] = { 55, 82, 111, 0, 999 };
    static const FrameLimit all[] = { FRAME_LIMIT_DISPLAY, FRAME_LIMIT_60,
                                      FRAME_LIMIT_30, FRAME_LIMIT_UNLIMITED };
    size_t i;

    UT_ASSERT(frameLimitFromPref("display", 0) == FRAME_LIMIT_DISPLAY);
    UT_ASSERT(frameLimitFromPref("60", 0) == FRAME_LIMIT_60);
    UT_ASSERT(frameLimitFromPref("30", 0) == FRAME_LIMIT_30);
    UT_ASSERT(frameLimitFromPref("unlimited", 0) == FRAME_LIMIT_UNLIMITED);
    /* A stored new value wins over whatever the old key holds. */
    UT_ASSERT(frameLimitFromPref("60", 19) == FRAME_LIMIT_60);
    UT_ASSERT(frameLimitFromPref("display", 19) == FRAME_LIMIT_DISPLAY);

    /* A string that is not one of the four is Match display, and the old
     * value is not used in its place. */
    UT_ASSERT(frameLimitFromPref("fast", 0) == FRAME_LIMIT_DISPLAY);
    UT_ASSERT(frameLimitFromPref("fast", 19) == FRAME_LIMIT_DISPLAY);
    UT_ASSERT(frameLimitFromPref("Unlimited", 19) == FRAME_LIMIT_DISPLAY);
    UT_ASSERT(frameLimitFromPref("60 ", 19) == FRAME_LIMIT_DISPLAY);
    UT_ASSERT(frameLimitFromPref("120", 19) == FRAME_LIMIT_DISPLAY);

    /* No new value: the old labels 10, 12, 15 and 20 become 30. */
    for (i = 0; i < sizeof(oldSlow) / sizeof(oldSlow[0]); i++) {
        UT_ASSERT_MSG(frameLimitFromPref(NULL, oldSlow[i]) == FRAME_LIMIT_30,
                      "NULL, old %d", oldSlow[i]);
        UT_ASSERT_MSG(frameLimitFromPref("", oldSlow[i]) == FRAME_LIMIT_30,
                      "\"\", old %d", oldSlow[i]);
    }
    /* Every other old value, and none at all, becomes Match display. */
    for (i = 0; i < sizeof(oldOther) / sizeof(oldOther[0]); i++) {
        UT_ASSERT_MSG(frameLimitFromPref(NULL, oldOther[i]) == FRAME_LIMIT_DISPLAY,
                      "NULL, old %d", oldOther[i]);
        UT_ASSERT_MSG(frameLimitFromPref("", oldOther[i]) == FRAME_LIMIT_DISPLAY,
                      "\"\", old %d", oldOther[i]);
    }

    UT_ASSERT(strcmp(frameLimitToPref(FRAME_LIMIT_DISPLAY), "display") == 0);
    UT_ASSERT(strcmp(frameLimitToPref(FRAME_LIMIT_60), "60") == 0);
    UT_ASSERT(strcmp(frameLimitToPref(FRAME_LIMIT_30), "30") == 0);
    UT_ASSERT(strcmp(frameLimitToPref(FRAME_LIMIT_UNLIMITED), "unlimited") == 0);
    /* What is written reads back as the same choice, whatever the old key
     * holds. */
    for (i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        UT_ASSERT_MSG(frameLimitFromPref(frameLimitToPref(all[i]), 19) == all[i],
                      "choice %d", (int)all[i]);
    }
    /* A value outside the enum is written as Match display. */
    UT_ASSERT(strcmp(frameLimitToPref((FrameLimit)4), "display") == 0);
    UT_ASSERT(strcmp(frameLimitToPref((FrameLimit)-1), "display") == 0);
    UT_ASSERT(strcmp(frameLimitToPref((FrameLimit)55), "display") == 0);
    return 0;
}

/* True when limit at refreshHz gives this mode and pacer rate. */
static bool fpPlanIs(FrameLimit limit, double refreshHz, FramePaceMode mode,
                     int pacerHz) {
    FramePacingPlan plan = framePacingPlan(limit, refreshHz);
    return plan.mode == mode && plan.pacerHz == pacerHz;
}

int run_frame_pacing_plan(void) {
    static const double rates[] = { 60.0, 75.0, 120.0, 144.0 };
    static const double faster[] = { 75.0, 120.0, 144.0 };
    size_t i;

    /* Match display is vsync on any display. */
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        UT_ASSERT_MSG(fpPlanIs(FRAME_LIMIT_DISPLAY, rates[i], FRAME_PACE_VSYNC, 0),
                      "display at %.2f", rates[i]);
    }

    /* 60 on a display that shows 60 or fewer is one frame per refresh. */
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_60, 60.0, FRAME_PACE_VSYNC, 0));
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_60, 59.94, FRAME_PACE_VSYNC, 0));
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_60, 50.0, FRAME_PACE_VSYNC, 0));
    /* 60 on a faster display needs the pacer. */
    for (i = 0; i < sizeof(faster) / sizeof(faster[0]); i++) {
        UT_ASSERT_MSG(fpPlanIs(FRAME_LIMIT_60, faster[i], FRAME_PACE_PACER, 60),
                      "60 at %.2f", faster[i]);
    }

    /* 30 needs the pacer on every usual display. */
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        UT_ASSERT_MSG(fpPlanIs(FRAME_LIMIT_30, rates[i], FRAME_PACE_PACER, 30),
                      "30 at %.2f", rates[i]);
    }
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_30, 30.0, FRAME_PACE_VSYNC, 0));

    /* Unlimited never waits. */
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        UT_ASSERT_MSG(fpPlanIs(FRAME_LIMIT_UNLIMITED, rates[i], FRAME_PACE_NONE, 0),
                      "unlimited at %.2f", rates[i]);
    }
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_UNLIMITED, 0.0, FRAME_PACE_NONE, 0));

    /* A display that reports no rate counts as 60 Hz. */
    UT_ASSERT(framePacingRefreshHz(0.0) == 60.0);
    UT_ASSERT(framePacingRefreshHz(-1.0) == 60.0);
    UT_ASSERT(framePacingRefreshHz(19.9) == 60.0);
    UT_ASSERT(framePacingRefreshHz(20.0) == 20.0);
    UT_ASSERT(framePacingRefreshHz(144.0) == 144.0);
    UT_ASSERT(framePacingRefreshHz(NAN) == 60.0);
    /* Known from 20 Hz up; under that, and NaN, not known. */
    UT_ASSERT(!framePacingRefreshKnown(0.0));
    UT_ASSERT(!framePacingRefreshKnown(-1.0));
    UT_ASSERT(!framePacingRefreshKnown(19.9));
    UT_ASSERT(framePacingRefreshKnown(20.0));
    UT_ASSERT(framePacingRefreshKnown(144.0));
    UT_ASSERT(!framePacingRefreshKnown(NAN));
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_30, 0.0, FRAME_PACE_PACER, 30));
    UT_ASSERT(fpPlanIs(FRAME_LIMIT_60, 0.0, FRAME_PACE_VSYNC, 0));

    /* A value outside the enum paces as Match display. */
    UT_ASSERT(fpPlanIs((FrameLimit)55, 144.0, FRAME_PACE_VSYNC, 0));
    return 0;
}

int run_frame_pacing_deadline(void) {
    const uint64_t period = framePacingPeriodNs(60.0);
    const uint64_t start = FP_MS(5000);
    uint64_t prev, now, deadline;
    int i;

    UT_ASSERT_MSG(period == 16666666ull, "period %llu", (unsigned long long)period);
    UT_ASSERT(framePacingPeriodNs(30.0) == 33333333ull);
    UT_ASSERT(framePacingPeriodNs(0.0) == 0);
    UT_ASSERT(framePacingPeriodNs(-60.0) == 0);

    /* On time: the next deadline is one period after the last, not one
     * period after now. */
    prev = start;
    UT_ASSERT(framePacingNextDeadline(prev, prev, period) == prev + period);
    UT_ASSERT(framePacingNextDeadline(prev, prev + FP_MS(3), period) == prev + period);
    /* Late, but by no more than a period past the deadline: the deadline
     * has gone by and the frame after it is still on the old count. */
    UT_ASSERT(framePacingNextDeadline(prev, prev + 2 * period, period) ==
              prev + period);

    /* Three periods past the last deadline: start again from now. */
    now = prev + 3 * period;
    UT_ASSERT(framePacingNextDeadline(prev, now, period) == now + period);

    /* A last deadline that is after now (it was left by a longer period,
     * or the clock was set up again): start again from now. */
    UT_ASSERT(framePacingNextDeadline(start + FP_MS(500), start, period) ==
              start + period);

    /* The first call has no last deadline. */
    UT_ASSERT(framePacingNextDeadline(0, start, period) == start + period);

    /* 1000 frames, each reaching the pacer a little after its deadline, by
     * amounts that change from frame to frame and stay under one period.
     * The lateness of one frame must not be carried into the next. */
    deadline = 0;
    now = start;
    for (i = 0; i < 1000; i++) {
        deadline = framePacingNextDeadline(deadline, now, period);
        UT_ASSERT_MSG(deadline > now && deadline - now <= period,
                      "frame %d waits %llu", i,
                      (unsigned long long)(deadline - now));
        now = deadline + (uint64_t)((i * 7919) % 15000) * 1000ull;
    }
    {
        const uint64_t want = start + 1000 * period;
        const uint64_t off = (deadline > want) ? deadline - want : want - deadline;
        UT_ASSERT_MSG(off < FP_MS(1), "off by %llu ns", (unsigned long long)off);
    }
    return 0;
}

int run_frame_pacing_vsync_broken(void) {
    const uint64_t refresh = framePacingPeriodNs(60.0);

    /* Frames every 4 ms on a 60 Hz display: vsync is not holding them. */
    UT_ASSERT(framePacingVsyncBroken(FP_MS(4), refresh));
    UT_ASSERT(framePacingVsyncBroken(0, refresh));
    /* Frames every 16 ms: it is. */
    UT_ASSERT(!framePacingVsyncBroken(FP_MS(16), refresh));
    UT_ASSERT(!framePacingVsyncBroken(refresh, refresh));
    /* Either side of 0.6 of the period (10 ms at 60 Hz). */
    UT_ASSERT(framePacingVsyncBroken(FP_MS(9), refresh));
    UT_ASSERT(!framePacingVsyncBroken(FP_MS(11), refresh));
    /* One frame by the same share. */
    UT_ASSERT(framePacingFrameShort(FP_MS(9), refresh));
    UT_ASSERT(!framePacingFrameShort(FP_MS(11), refresh));
    UT_ASSERT(!framePacingFrameShort(FP_MS(4), 0));
    /* A slow frame is not a broken vsync. */
    UT_ASSERT(!framePacingVsyncBroken(FP_MS(50), refresh));
    /* No refresh period known: nothing to compare with. */
    UT_ASSERT(!framePacingVsyncBroken(FP_MS(4), 0));
    UT_ASSERT(!framePacingVsyncBroken(0, 0));

    /* Trying vsync again after the pacer took over. A window never seen
     * covered never asks for it. */
    {
        bool wasCovered = false;
        int i;
        for (i = 0; i < 5; i++) {
            UT_ASSERT(!framePacingVsyncRetry(false, &wasCovered));
        }
        UT_ASSERT(!wasCovered);
        /* Covered: nothing is tried while it stays covered. */
        UT_ASSERT(!framePacingVsyncRetry(true, &wasCovered));
        UT_ASSERT(wasCovered);
        UT_ASSERT(!framePacingVsyncRetry(true, &wasCovered));
        /* Shown again: tried once, on that frame only. */
        UT_ASSERT(framePacingVsyncRetry(false, &wasCovered));
        UT_ASSERT(!wasCovered);
        UT_ASSERT(!framePacingVsyncRetry(false, &wasCovered));
        /* Covered and shown a second time: tried again. */
        UT_ASSERT(!framePacingVsyncRetry(true, &wasCovered));
        UT_ASSERT(framePacingVsyncRetry(false, &wasCovered));
    }
    return 0;
}

int run_frame_pacing_bg_every_n(void) {
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_30, 60.0) == 2);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_30, 120.0) == 4);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_60, 60.0) == 1);
    /* Never fewer than one refresh per frame. */
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_60, 50.0) == 1);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_30, 20.0) == 1);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_60, 120.0) == 2);
    /* Rounded to the nearest whole count. */
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_60, 144.0) == 2);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_30, 144.0) == 5);
    /* A display that reports no rate counts as 60 Hz. */
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_30, 0.0) == 2);

    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_DISPLAY, 60.0) == 1);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_DISPLAY, 144.0) == 1);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_UNLIMITED, 60.0) == 1);
    UT_ASSERT(framePacingBgEveryN(FRAME_LIMIT_UNLIMITED, 144.0) == 1);
    UT_ASSERT(framePacingBgEveryN((FrameLimit)55, 144.0) == 1);
    return 0;
}
