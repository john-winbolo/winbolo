/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 * The 3D view's first preparation as numbers
 * (scene3d_prep.c): the steps in order, the weights, which
 * presentation each way of asking gets (none, the bar over
 * the 2D view, the loading screen), when work may be done,
 * the ground step's ends, taking the switch back under the
 * bar and asking again, letting go of it, and the debug
 * slow-down.
 *********************************************************/

#include <math.h>

#include "test_harness.h"
#include "scene3d/scene3d_prep.h"

static int closeTo(float a, float b) {
    return fabsf(a - b) <= 1e-5f;
}

/* The weights add up to one, each step has some, and nothing else has
 * any. */
int run_scene3d_prep_weights(void) {
    float sum = 0.0f;
    int step;
    for (step = SCENE3D_PREP_FIRST;
         step < SCENE3D_PREP_FIRST + SCENE3D_PREP_STEPS; step++) {
        UT_ASSERT(scene3dPrepWeight(step) > 0.0f);
        sum += scene3dPrepWeight(step);
    }
    UT_ASSERT(closeTo(sum, 1.0f));
    UT_ASSERT(scene3dPrepWeight(SCENE3D_PREP_IDLE) == 0.0f);
    UT_ASSERT(scene3dPrepWeight(SCENE3D_PREP_DONE) == 0.0f);
    UT_ASSERT(scene3dPrepWeight(-1) == 0.0f);
    /* The pipelines and the models are the most of it. */
    UT_ASSERT(scene3dPrepWeight(SCENE3D_PREP_PIPELINES) +
                  scene3dPrepWeight(SCENE3D_PREP_MODELS) > 0.8f);
    return 0;
}

/* Every step in order, the bar moving forward only, and DONE at the end. */
int run_scene3d_prep_steps(void) {
    Scene3dPrep p = {0};
    float last;
    UT_ASSERT(!scene3dPrepRunning(&p));
    UT_ASSERT(scene3dPrepProgress(&p) == 0.0f);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    UT_ASSERT(scene3dPrepRunning(&p));
    UT_ASSERT(p.step == SCENE3D_PREP_PIPELINES);
    UT_ASSERT(scene3dPrepProgress(&p) == 0.0f);

    /* Nothing that blocks before the screen has been drawn once. */
    UT_ASSERT(!scene3dPrepMayWork(&p));
    scene3dPrepShown(&p);
    UT_ASSERT(scene3dPrepMayWork(&p));

    /* Half the pipelines: half their weight. */
    scene3dPrepSetWithin(&p, 0.5f);
    UT_ASSERT(closeTo(scene3dPrepProgress(&p),
                   0.5f * scene3dPrepWeight(SCENE3D_PREP_PIPELINES)));
    /* Never back. */
    last = scene3dPrepProgress(&p);
    scene3dPrepSetWithin(&p, 0.25f);
    UT_ASSERT(closeTo(scene3dPrepProgress(&p), last));
    /* Held to 0 to 1. */
    scene3dPrepSetWithin(&p, 7.0f);
    UT_ASSERT(closeTo(scene3dPrepProgress(&p),
                   scene3dPrepWeight(SCENE3D_PREP_PIPELINES)));

    scene3dPrepNext(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_MODELS);
    UT_ASSERT(closeTo(scene3dPrepProgress(&p),
                   scene3dPrepWeight(SCENE3D_PREP_PIPELINES)));
    scene3dPrepNext(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_IMAGES);
    scene3dPrepNext(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_GROUND);
    last = scene3dPrepProgress(&p);
    UT_ASSERT(closeTo(last, 1.0f - scene3dPrepWeight(SCENE3D_PREP_GROUND)));
    scene3dPrepNext(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE);
    UT_ASSERT(!scene3dPrepRunning(&p));
    UT_ASSERT(!p.failed);
    UT_ASSERT(scene3dPrepProgress(&p) == 1.0f);
    /* Nothing moves it once done. */
    scene3dPrepNext(&p);
    scene3dPrepSetWithin(&p, 0.5f);
    scene3dPrepShown(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE);
    UT_ASSERT(!scene3dPrepMayWork(&p));
    return 0;
}

/* The screen is not put up when the pipelines and the models are both held;
 * with one of them to make it is, and a step with nothing to do is passed
 * over, the bar counting only the steps with work. */
int run_scene3d_prep_not_shown(void) {
    Scene3dPrep p = {0};
    float rest;
    UT_ASSERT(!scene3dPrepWorthShowing(true, true));
    UT_ASSERT(scene3dPrepWorthShowing(false, true));
    UT_ASSERT(scene3dPrepWorthShowing(true, false));
    UT_ASSERT(scene3dPrepWorthShowing(false, false));

    /* The pipelines held (a map preview made them): the models first. */
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, false, true);
    UT_ASSERT(p.step == SCENE3D_PREP_MODELS);
    rest = scene3dPrepWeight(SCENE3D_PREP_MODELS) +
           scene3dPrepWeight(SCENE3D_PREP_IMAGES) +
           scene3dPrepWeight(SCENE3D_PREP_GROUND);
    scene3dPrepSetWithin(&p, 0.5f);
    UT_ASSERT(closeTo(scene3dPrepProgress(&p),
                   0.5f * scene3dPrepWeight(SCENE3D_PREP_MODELS) / rest));

    /* The models held (the built-in skin): the images straight after the
       pipelines. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, false);
    UT_ASSERT(p.step == SCENE3D_PREP_PIPELINES);
    scene3dPrepNext(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_IMAGES);

    /* A second start while it runs changes nothing. */
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    UT_ASSERT(p.step == SCENE3D_PREP_IMAGES);
    return 0;
}

/* Let go of part way (the window closing): idle, nothing may block, and a
 * start after begins again from the first step with the screen not yet
 * drawn. A failure ends it, marked. */
int run_scene3d_prep_cancel(void) {
    Scene3dPrep p = {0};
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    scene3dPrepShown(&p);
    scene3dPrepSetWithin(&p, 0.6f);
    scene3dPrepNext(&p);
    scene3dPrepCancel(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_IDLE);
    UT_ASSERT(!scene3dPrepRunning(&p));
    UT_ASSERT(!scene3dPrepMayWork(&p));
    UT_ASSERT(scene3dPrepProgress(&p) == 0.0f);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    UT_ASSERT(p.step == SCENE3D_PREP_PIPELINES);
    UT_ASSERT(p.framesShown == 0 && !scene3dPrepMayWork(&p));
    UT_ASSERT(scene3dPrepProgress(&p) == 0.0f);

    scene3dPrepFail(&p);
    UT_ASSERT(!scene3dPrepRunning(&p));
    UT_ASSERT(p.failed && p.step == SCENE3D_PREP_DONE);
    /* A failure is not undone by a later fail or next. */
    scene3dPrepNext(&p);
    UT_ASSERT(p.failed && p.step == SCENE3D_PREP_DONE);
    return 0;
}

/* The ground step ends when the view's ground is all built, when no view
 * draws, when there is nothing to build, or when it has gone on too long;
 * the bar follows what is built. */
int run_scene3d_prep_ground(void) {
    Scene3dPrep p = {0};
    uint64_t ms = 1000;
    int i;

    /* All built. */
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    while (p.step != SCENE3D_PREP_GROUND) scene3dPrepNext(&p);
    scene3dPrepGroundTick(&p, ms);
    scene3dPrepGroundFrame(&p, 10, 30);
    UT_ASSERT(p.step == SCENE3D_PREP_GROUND);
    UT_ASSERT(closeTo(p.within, 0.25f));
    /* More waiting later does not take the bar back. */
    scene3dPrepGroundFrame(&p, 10, 90);
    UT_ASSERT(closeTo(p.within, 0.25f));
    scene3dPrepGroundTick(&p, ms += 16);
    scene3dPrepGroundFrame(&p, 40, 0);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE && !p.failed);

    /* No view drawing: ends after the quiet frames. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    while (p.step != SCENE3D_PREP_GROUND) scene3dPrepNext(&p);
    for (i = 0; i < SCENE3D_PREP_GROUND_QUIET_FRAMES - 1; i++) {
        scene3dPrepGroundTick(&p, ms += 16);
        UT_ASSERT(p.step == SCENE3D_PREP_GROUND);
    }
    scene3dPrepGroundTick(&p, ms += 16);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE);

    /* A view that draws every frame keeps it waiting, until the longest. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    while (p.step != SCENE3D_PREP_GROUND) scene3dPrepNext(&p);
    scene3dPrepGroundTick(&p, ms);
    for (i = 0; i < 100; i++) {
        scene3dPrepGroundFrame(&p, i, 5);
        scene3dPrepGroundTick(&p, ms + (uint64_t)i * 20u);
        UT_ASSERT(p.step == SCENE3D_PREP_GROUND);
    }
    scene3dPrepGroundTick(&p, ms + SCENE3D_PREP_GROUND_MAX_MS);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE);

    /* Nothing in reach to build. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    while (p.step != SCENE3D_PREP_GROUND) scene3dPrepNext(&p);
    for (i = 0; i < SCENE3D_PREP_GROUND_EMPTY_FRAMES - 1; i++) {
        scene3dPrepGroundFrame(&p, 0, 0);
        UT_ASSERT(p.step == SCENE3D_PREP_GROUND);
    }
    scene3dPrepGroundFrame(&p, 0, 0);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE);

    /* Outside the ground step the ground's calls do nothing. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    scene3dPrepGroundFrame(&p, 5, 0);
    scene3dPrepGroundTick(&p, ms + 100000u);
    UT_ASSERT(p.step == SCENE3D_PREP_PIPELINES);
    return 0;
}

/* Which presentation each way of asking for the view gets: nothing when the
 * pipelines and the models are both held (later switches in a run are
 * instant), the bar for a press of the switch, and the loading screen for a
 * view asked for with no press (the setting already on when the menu or a
 * game opened). */
int run_scene3d_prep_presentation(void) {
    UT_ASSERT(scene3dPrepPresentation(true, true, true) ==
              SCENE3D_PREP_SHOW_NONE);
    UT_ASSERT(scene3dPrepPresentation(true, true, false) ==
              SCENE3D_PREP_SHOW_NONE);
    UT_ASSERT(scene3dPrepPresentation(false, false, true) ==
              SCENE3D_PREP_SHOW_BAR);
    UT_ASSERT(scene3dPrepPresentation(false, true, true) ==
              SCENE3D_PREP_SHOW_BAR);
    UT_ASSERT(scene3dPrepPresentation(true, false, true) ==
              SCENE3D_PREP_SHOW_BAR);
    UT_ASSERT(scene3dPrepPresentation(false, false, false) ==
              SCENE3D_PREP_SHOW_SCREEN);
    UT_ASSERT(scene3dPrepPresentation(false, true, false) ==
              SCENE3D_PREP_SHOW_SCREEN);
    UT_ASSERT(scene3dPrepPresentation(true, false, false) ==
              SCENE3D_PREP_SHOW_SCREEN);
    return 0;
}

/* Under the bar: work starts at once (the 2D view is drawn meanwhile), there
 * is no ground step, the bar only moves forward through the steps, and it
 * ends full. Behind the screen the ground step is there and work waits for
 * the screen to be drawn once. */
int run_scene3d_prep_bar(void) {
    Scene3dPrep p = {0};
    float last = 0.0f, now;
    int steps = 0;
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_NONE);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_BAR, true, true);
    UT_ASSERT(p.show == SCENE3D_PREP_SHOW_BAR && p.wanted);
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_BAR);
    UT_ASSERT(scene3dPrepMayWork(&p));
    UT_ASSERT(p.step == SCENE3D_PREP_PIPELINES);
    UT_ASSERT(!p.needed[SCENE3D_PREP_GROUND - SCENE3D_PREP_FIRST]);
    while (scene3dPrepRunning(&p)) {
        int i;
        UT_ASSERT(p.step != SCENE3D_PREP_GROUND);
        for (i = 1; i <= 4; i++) {
            scene3dPrepSetWithin(&p, (float)i / 4.0f);
            now = scene3dPrepProgress(&p);
            UT_ASSERT(now >= last);
            last = now;
        }
        scene3dPrepNext(&p);
        now = scene3dPrepProgress(&p);
        UT_ASSERT(now >= last - 1e-6f);
        last = now;
        steps++;
    }
    UT_ASSERT(steps == 3);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE && !p.failed);
    UT_ASSERT(scene3dPrepProgress(&p) == 1.0f);
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_NONE);

    /* The screen: the ground is there, and nothing is done before it has
       been drawn. Anything but the bar is the screen. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, 7, true, false);
    UT_ASSERT(p.show == SCENE3D_PREP_SHOW_SCREEN);
    UT_ASSERT(p.needed[SCENE3D_PREP_GROUND - SCENE3D_PREP_FIRST]);
    UT_ASSERT(!scene3dPrepMayWork(&p));
    scene3dPrepShown(&p);
    UT_ASSERT(scene3dPrepMayWork(&p));
    return 0;
}

/* Taking the switch back under the bar: still under way and moving on, but
 * nothing shown; asked for again, the bar comes back where it had got to;
 * finished quietly, nothing is shown and it is done, so the next ask is
 * instant. Behind the screen the switch cannot be taken back, so the screen
 * stays. Let go of (the window closing), a start after begins afresh and
 * wanted. */
int run_scene3d_prep_want(void) {
    Scene3dPrep p = {0};
    float at;
    /* Nothing under way: nothing to want. */
    scene3dPrepSetWanted(&p, true);
    UT_ASSERT(!p.wanted && scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_NONE);

    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_BAR, true, true);
    scene3dPrepSetWithin(&p, 0.5f);
    at = scene3dPrepProgress(&p);
    scene3dPrepSetWanted(&p, false);
    UT_ASSERT(scene3dPrepRunning(&p));
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_NONE);
    UT_ASSERT(scene3dPrepMayWork(&p));
    /* The quiet preparing moves on. */
    scene3dPrepSetWithin(&p, 0.75f);
    UT_ASSERT(scene3dPrepProgress(&p) > at);
    at = scene3dPrepProgress(&p);
    /* Asked for again: the bar is back, no further back than it was. */
    scene3dPrepSetWanted(&p, true);
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_BAR);
    UT_ASSERT(closeTo(scene3dPrepProgress(&p), at));
    /* Taken back again and finished quietly. */
    scene3dPrepSetWanted(&p, false);
    while (scene3dPrepRunning(&p)) scene3dPrepNext(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_DONE && !p.failed);
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_NONE);
    /* Once done, wanting changes nothing. */
    scene3dPrepSetWanted(&p, true);
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_NONE);

    /* The screen stays whatever is wanted. */
    scene3dPrepCancel(&p);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_SCREEN, true, true);
    scene3dPrepSetWanted(&p, false);
    UT_ASSERT(scene3dPrepShowNow(&p) == SCENE3D_PREP_SHOW_SCREEN);

    /* Let go of and started again: from the first step, wanted. */
    scene3dPrepCancel(&p);
    UT_ASSERT(p.step == SCENE3D_PREP_IDLE && !p.wanted);
    scene3dPrepStart(&p, SCENE3D_PREP_SHOW_BAR, true, true);
    UT_ASSERT(p.step == SCENE3D_PREP_PIPELINES && p.wanted);
    UT_ASSERT(scene3dPrepProgress(&p) == 0.0f);
    return 0;
}

/* WINBOLO_DEBUG_3D_PREP_SLOW: read as whole milliseconds above 0, capped;
 * anything else leaves the steps as they are. Stretched, a step shows no
 * further than its share of the time and may end only once that has gone. */
int run_scene3d_prep_slow(void) {
    UT_ASSERT(scene3dPrepSlowParse(NULL) == 0u);
    UT_ASSERT(scene3dPrepSlowParse("") == 0u);
    UT_ASSERT(scene3dPrepSlowParse("slow") == 0u);
    UT_ASSERT(scene3dPrepSlowParse("0") == 0u);
    UT_ASSERT(scene3dPrepSlowParse("-250") == 0u);
    UT_ASSERT(scene3dPrepSlowParse("250") == 250u);
    UT_ASSERT(scene3dPrepSlowParse("1500ms") == 1500u);
    UT_ASSERT(scene3dPrepSlowParse("99999999") == SCENE3D_PREP_SLOW_MAX_MS);

    /* Unset: no effect at all. */
    UT_ASSERT(closeTo(scene3dPrepSlowWithin(0.7f, 0u, 0u), 0.7f));
    UT_ASSERT(closeTo(scene3dPrepSlowWithin(1.0f, 5u, 0u), 1.0f));
    UT_ASSERT(scene3dPrepSlowDone(0u, 0u));

    /* 1000 ms a step: work done at once shows a quarter at 250 ms, and the
       step may end at 1000 ms and not before. */
    UT_ASSERT(closeTo(scene3dPrepSlowWithin(1.0f, 250u, 1000u), 0.25f));
    UT_ASSERT(closeTo(scene3dPrepSlowWithin(0.1f, 900u, 1000u), 0.1f));
    UT_ASSERT(closeTo(scene3dPrepSlowWithin(1.0f, 5000u, 1000u), 1.0f));
    UT_ASSERT(!scene3dPrepSlowDone(999u, 1000u));
    UT_ASSERT(scene3dPrepSlowDone(1000u, 1000u));
    return 0;
}
