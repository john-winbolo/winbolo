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
 * The 3D view's world standing still while the game is
 * paused (scene3d_world_clock.c): the clock it is drawn at,
 * a replay's pace, and the entity builder's effects given
 * no time, which stand as they are and then carry on as if
 * the pause had never been.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_flood.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_types.h"
#include "scene3d/scene3d_world_clock.h"

/* The world's clock stands still while it is held, carries on from where it
 * stood with no jump, and is the drawer's own clock exactly for a world that
 * has never stood still. A thing gliding towards where the lists have it is
 * held part way there while the world stands still. */
int run_scene3d_world_clock_pause(void) {
    Scene3dWorldClock c;
    const float dt = 1.0f / 60.0f;
    float drawn = 100.0f, t, last, held;
    int i;

    scene3dWorldClockReset(&c);
    /* Never held: the drawer's clock exactly, whatever the step. */
    for (i = 0; i < 120; i++) {
        drawn += dt * (i % 3 == 0 ? 2.0f : 1.0f);
        t = scene3dWorldClockFrame(&c, drawn, dt, dt, false);
        UT_ASSERT(t == drawn);
    }
    last = drawn;
    /* Held for 30 seconds of frames, the drawer's clock running on: at the
       time the last frame was drawn at. */
    held = scene3dWorldClockFrame(&c, drawn += dt, dt, 0.0f, true);
    UT_ASSERT(held == last);
    for (i = 0; i < 1800; i++) {
        drawn += dt;
        UT_ASSERT(scene3dWorldClockFrame(&c, drawn, dt, 0.0f, true) == held);
    }
    /* Going on: the first frame is the time held and one step, no jump, and
       each after it one step on from the one before. The 30 seconds and a
       frame are lost. */
    drawn += dt;
    t = scene3dWorldClockFrame(&c, drawn, dt, dt, false);
    UT_ASSERT_MSG(fabsf(t - (held + dt)) < 1e-4f, "resumed at %f, held %f",
                  (double)t, (double)held);
    UT_ASSERT(t < drawn - 29.0f);
    last = t;
    for (i = 0; i < 600; i++) {
        drawn += dt;
        t = scene3dWorldClockFrame(&c, drawn, dt, dt, false);
        UT_ASSERT_MSG(fabsf(t - last - dt) < 1e-3f, "step %d: %f after %f", i,
                      (double)t, (double)last);
        last = t;
    }
    /* Held and let go again, many times: still no jump. */
    for (i = 0; i < 50; i++) {
        int k;
        held = scene3dWorldClockFrame(&c, drawn += dt, dt, 0.0f, true);
        UT_ASSERT(fabsf(held - last) < 1e-3f);
        for (k = 0; k < 7; k++) {
            UT_ASSERT(scene3dWorldClockFrame(&c, drawn += dt, dt, 0.0f, true) ==
                      held);
        }
        t = scene3dWorldClockFrame(&c, drawn += dt, dt, dt, false);
        UT_ASSERT(fabsf(t - held - dt) < 1e-3f);
        last = t;
    }
    /* At another pace: twice as fast. */
    for (i = 0; i < 60; i++) {
        drawn += dt;
        t = scene3dWorldClockFrame(&c, drawn, dt, 2.0f * dt, false);
        UT_ASSERT(fabsf(t - last - 2.0f * dt) < 1e-3f);
        last = t;
    }
    /* Round the drawer's hour: the world comes round with it, and is never
       0, which the drawer reads as no time given. */
    scene3dWorldClockReset(&c);
    UT_ASSERT(scene3dWorldClockFrame(&c, 0.0f, dt, 0.0f, true) ==
              SCENE3D_WORLD_CLOCK_PERIOD);
    t = scene3dWorldClockFrame(&c, 0.5f, 0.5f, 0.25f, false);
    UT_ASSERT(fabsf(t - 0.25f) < 1e-4f);
    scene3dWorldClockReset(&c);
    held = scene3dWorldClockFrame(&c, 3599.9f, dt, 0.0f, true);
    t = scene3dWorldClockFrame(&c, 10.0f, dt, 0.2f, false);
    UT_ASSERT(fabsf(t - 0.1f) < 1e-3f);
    t = scene3dWorldClockFrame(&c, 10.5f, 0.5f, 0.5f, false);
    UT_ASSERT(fabsf(t - 0.6f) < 1e-3f);

    /* The glide of a thing towards where the lists have it: as before while
       the world moves, held where it was drawn while it stands still, and on
       from there after. */
    {
        const float rate = 30.0f;
        float straight = 0.0f, paused = 0.0f, at;
        UT_ASSERT(!scene3dWorldClockGlides(false, dt, false));
        UT_ASSERT(!scene3dWorldClockGlides(false, 0.0f, true));
        UT_ASSERT(scene3dWorldClockGlides(true, dt, false));
        UT_ASSERT(scene3dWorldClockGlides(true, 0.0f, true));
        UT_ASSERT(scene3dWorldClockGlides(true, dt, true));
        /* A frame of no time with the world moving draws it at the lists'
           place, as it always has. */
        UT_ASSERT(!scene3dWorldClockGlides(true, 0.0f, false));
        UT_ASSERT(scene3dWorldClockGlide(rate, dt, false) ==
                  1.0f - expf(-rate * dt));
        UT_ASSERT(scene3dWorldClockGlide(rate, dt, true) == 0.0f);
        UT_ASSERT(scene3dWorldClockGlide(rate, 0.0f, true) == 0.0f);
        /* One square to go: two frames in, the pause holds it part way
           there for 90 frames, and it then goes the way the straight glide
           did from the same place. */
        for (i = 0; i < 2; i++) {
            straight += (1.0f - straight) * scene3dWorldClockGlide(rate, dt, false);
            paused += (1.0f - paused) * scene3dWorldClockGlide(rate, dt, false);
        }
        UT_ASSERT(paused > 0.1f && paused < 0.9f);
        at = paused;
        for (i = 0; i < 90; i++) {
            paused += (1.0f - paused) * scene3dWorldClockGlide(rate, dt, true);
            UT_ASSERT(paused == at);
        }
        for (i = 0; i < 20; i++) {
            straight += (1.0f - straight) * scene3dWorldClockGlide(rate, dt, false);
            paused += (1.0f - paused) * scene3dWorldClockGlide(rate, dt, false);
            UT_ASSERT(paused == straight);
        }
        UT_ASSERT(paused > 0.99f);
    }
    return 0;
}

/* Times that are not finite, or far past the period, come back at once with
 * a time the drawer can use, and a world behind the drawer's clock goes on
 * smoothly as that clock comes round. */
int run_scene3d_world_clock_wrap(void) {
    Scene3dWorldClock c;
    const float dt = 1.0f / 60.0f;
    float t, before;

    scene3dWorldClockReset(&c);
    UT_ASSERT(scene3dWorldClockFrame(&c, 100.0f, dt, 0.0f, true) == 100.0f);
    /* Let go by a step of no finite size: at the period, 101 s behind. */
    t = scene3dWorldClockFrame(&c, 101.0f, dt, INFINITY, false);
    UT_ASSERT(t == SCENE3D_WORLD_CLOCK_PERIOD);
    /* The drawer's clock coming round: no jump in the world's. */
    before = scene3dWorldClockFrame(&c, SCENE3D_WORLD_CLOCK_PERIOD - 0.01f, dt,
                                    dt, false);
    t = scene3dWorldClockFrame(&c, 0.01f, dt, dt, false);
    UT_ASSERT_MSG(fabsf(t - before - 0.02f) < 1e-3f, "%f after %f", (double)t,
                  (double)before);
    /* A clock far past the period, and none that is finite. */
    t = scene3dWorldClockFrame(&c, 1e30f, dt, dt, false);
    UT_ASSERT(isfinite(t) && t > 0.0f && t <= SCENE3D_WORLD_CLOCK_PERIOD);
    t = scene3dWorldClockFrame(&c, -1e30f, dt, dt, false);
    UT_ASSERT(isfinite(t) && t > 0.0f && t <= SCENE3D_WORLD_CLOCK_PERIOD);
    t = scene3dWorldClockFrame(&c, -INFINITY, dt, dt, false);
    UT_ASSERT(t == SCENE3D_WORLD_CLOCK_PERIOD);
    t = scene3dWorldClockFrame(&c, NAN, dt, dt, false);
    UT_ASSERT(t == SCENE3D_WORLD_CLOCK_PERIOD);
    /* A step of no finite size puts the world back on the drawer's clock. */
    t = scene3dWorldClockFrame(&c, 50.0f, INFINITY, dt, false);
    UT_ASSERT(t == 50.0f);
    t = scene3dWorldClockFrame(&c, 60.0f, NAN, 0.0f, false);
    UT_ASSERT(t == 60.0f);
    return 0;
}

/* A replay's pace: still while paused, the time stepped for a step, dt times
 * the rate while it plays, and still again once a playing replay stops
 * moving. A jump other than a short step forward is forgotten. */
int run_scene3d_world_clock_replay(void) {
    Scene3dReplayPace p;
    Scene3dReplayFrame f;
    const float dt = 1.0f / 60.0f;
    uint32_t ms = 50000, seek = 7;
    int i;

    scene3dReplayPaceReset(&p);
    /* The first frame: the count of jumps is not the one before. */
    f = scene3dReplayPaceFrame(&p, ms, seek, 0.0f, 0.0f);
    UT_ASSERT(f.forget && f.still && f.world == 0.0f);
    /* Paused: nothing moves, frame after frame. */
    for (i = 0; i < 200; i++) {
        f = scene3dReplayPaceFrame(&p, ms, seek, 0.0f, dt);
        UT_ASSERT(f.still && !f.forget && f.world == 0.0f);
    }
    /* A step of one tick forward, which the viewer makes as a jump: the
       world moves on by the tick and remembers its effects. */
    ms += 20;
    f = scene3dReplayPaceFrame(&p, ms, ++seek, 0.0f, dt);
    UT_ASSERT(!f.still && !f.forget && fabsf(f.world - 0.02f) < 1e-6f);
    f = scene3dReplayPaceFrame(&p, ms, seek, 0.0f, dt);
    UT_ASSERT(f.still && f.world == 0.0f);
    /* Steps of several ticks with no jump (a clip stepping the replay). */
    ms += 60;
    f = scene3dReplayPaceFrame(&p, ms, seek, 0.0f, dt);
    UT_ASSERT(!f.still && !f.forget && fabsf(f.world - 0.06f) < 1e-6f);
    /* A step back, and a jump forward of a second: forgotten, still. */
    ms -= 20;
    f = scene3dReplayPaceFrame(&p, ms, ++seek, 0.0f, dt);
    UT_ASSERT(f.forget && f.still);
    ms += 1000;
    f = scene3dReplayPaceFrame(&p, ms, ++seek, 0.0f, dt);
    UT_ASSERT(f.forget && f.still);
    /* Playing at each rate: dt times it, at most a step's worth. */
    {
        static const float kRates[] = { 1.0f, 2.0f, 0.5f, 0.25f, 0.1f, 20.0f };
        size_t r;
        for (r = 0; r < sizeof kRates / sizeof kRates[0]; r++) {
            float want = dt * kRates[r];
            if (want > SCENE3D_REPLAY_STEP_MOST) want = SCENE3D_REPLAY_STEP_MOST;
            ms += 20;
            f = scene3dReplayPaceFrame(&p, ms, seek, kRates[r], dt);
            UT_ASSERT_MSG(!f.still && fabsf(f.world - want) < 1e-6f,
                          "rate %f gave %f", (double)kRates[r], (double)f.world);
            f = scene3dReplayPaceFrame(&p, ms, seek, kRates[r], 0.25f);
            UT_ASSERT(f.world <= SCENE3D_REPLAY_STEP_MOST);
            UT_ASSERT(f.world < 0.25f);
        }
    }
    /* Playing, the moment not moving (a live feed the server has paused):
       the world goes on a moment, then stands still until it moves. */
    {
        float moved = 0.0f;
        ms += 20;
        f = scene3dReplayPaceFrame(&p, ms, seek, 1.0f, dt);
        for (i = 0; i < 120; i++) {
            f = scene3dReplayPaceFrame(&p, ms, seek, 1.0f, dt);
            moved += f.world;
        }
        UT_ASSERT(f.still);
        UT_ASSERT(moved > SCENE3D_REPLAY_STILL - 0.05f &&
                  moved < SCENE3D_REPLAY_STILL + 0.05f);
        ms += 20;
        f = scene3dReplayPaceFrame(&p, ms, seek, 1.0f, dt);
        UT_ASSERT(!f.still && fabsf(f.world - dt) < 1e-6f);
    }
    /* A jump while playing is forgotten too, unless a short step forward. */
    ms += 5000;
    f = scene3dReplayPaceFrame(&p, ms, ++seek, 1.0f, dt);
    UT_ASSERT(f.forget);
    ms += 100;
    f = scene3dReplayPaceFrame(&p, ms, ++seek, 1.0f, dt);
    UT_ASSERT(!f.forget && fabsf(f.world - 0.1f) < 1e-6f);
    return 0;
}

/* ---- the effects of the entity builder, given no time ---- */

#define PAUSE_OUT    160
#define PAUSE_FRAMES 48
#define PAUSE_STEP   0.05f

typedef struct PauseWorld {
    OverviewMap *om;
    screenTanks  tanks;
    struct screenBulletsObj bang;
    screenBullets bullets;
    int          scene;
} PauseWorld;

enum { PAUSE_EXPLOSION, PAUSE_TREE, PAUSE_FLOOD, PAUSE_WRECK, PAUSE_DRIVE,
       PAUSE_SPLASH };

/* The map as it stands before the play: grass all in sight, a tank, and the
 * scene's forest or crater beside a river. */
static void pauseBegin(PauseWorld *w, int scene) {
    int x, y;
    memset(w->om, 0, sizeof *w->om);
    memset(w->om->tile, GRASS, sizeof w->om->tile);
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            w->om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    memset(&w->tanks, 0, sizeof w->tanks);
    w->tanks.numTanksScreen = 1;
    w->tanks.pos[0].mx = 100;
    w->tanks.pos[0].my = 100;
    w->tanks.pos[0].angle = BRADIANS_EAST;
    w->tanks.pos[0].frame = TANK_SELF_4;
    w->tanks.pos[0].playerNum = 0;
    w->bullets = NULL;
    w->scene = scene;
    if (scene == PAUSE_TREE) {
        for (x = 102; x <= 104; x++) {
            for (y = 98; y <= 102; y++) w->om->tile[x][y] = FOREST;
        }
    } else if (scene == PAUSE_FLOOD) {
        for (x = 0; x < MAP_ARRAY_SIZE; x++) w->om->tile[x][95] = RIVER;
        w->om->tile[100][96] = CRATER;
        w->om->tile[101][96] = CRATER;
    } else if (scene == PAUSE_SPLASH) {
        for (x = 96; x <= 110; x++) {
            for (y = 102; y <= 106; y++) w->om->tile[x][y] = DEEP_SEA;
        }
    }
    w->om->generation = 1;
}

/* The lists and the map at frame p of the play, each frame on its own: an
 * explosion that bursts at frame 3 and runs down its frames (in the sea for
 * the splash), a square of forest felled at frame 2, two craters becoming
 * river at frame 1, the player's tank blowing up at frame 3, and it driving
 * east a tenth of a square a frame until frame 9 and stopping there. */
static void pauseAt(PauseWorld *w, int p) {
    w->bullets = NULL;
    if (w->scene == PAUSE_WRECK) {
        if (p >= 3) w->tanks.pos[0].frame = TANK_TRANSPARENT;
    } else if (w->scene == PAUSE_DRIVE) {
        int at = 100 * 256 + 26 * (p < 9 ? p : 9);
        w->tanks.pos[0].mx = (BYTE)(at / 256);
        w->tanks.pos[0].wx = (BYTE)(at % 256);
        w->tanks.pos[0].px = (BYTE)(w->tanks.pos[0].wx >> 4);
    } else if (w->scene == PAUSE_EXPLOSION || w->scene == PAUSE_SPLASH) {
        if (p >= 3 && p < 3 + SHELL_EXPLOSION1) {
            memset(&w->bang, 0, sizeof w->bang);
            w->bang.mx = 103;
            w->bang.my = w->scene == PAUSE_SPLASH ? 104 : 100;
            w->bang.wx = 128;
            w->bang.wy = 128;
            w->bang.frame = (BYTE)(SHELL_EXPLOSION8 + (p - 3));
            w->bullets = &w->bang;
        }
    } else if (w->scene == PAUSE_TREE) {
        if (p == 2) {
            w->om->tile[103][100] = GRASS;
            w->om->generation++;
        }
    } else if (w->scene == PAUSE_FLOOD) {
        if (p == 1) {
            w->om->tile[100][96] = RIVER;
            w->om->tile[101][96] = RIVER;
            w->om->generation++;
        }
    }
}

static bool samePlacement(const Scene3dPlacement *a, const Scene3dPlacement *b) {
    return a->kind == b->kind && a->param == b->param && a->flags == b->flags &&
           a->playerNum == b->playerNum &&
           memcmp(a->pos, b->pos, sizeof a->pos) == 0 &&
           a->heading == b->heading && memcmp(a->rgba, b->rgba, 4) == 0 &&
           strncmp(a->name, b->name, sizeof a->name) == 0 &&
           a->pitch == b->pitch && a->roll == b->roll && a->scale == b->scale &&
           memcmp(a->anim, b->anim, sizeof a->anim) == 0 &&
           memcmp(a->aerial, b->aerial, sizeof a->aerial) == 0 &&
           memcmp(a->trackLinks, b->trackLinks, sizeof a->trackLinks) == 0 &&
           memcmp(a->swell, b->swell, sizeof a->swell) == 0;
}

/* One frame as the builder made it: its placements and the craters it plays
 * filling. */
typedef struct PauseFrame {
    int   count;
    Scene3dPlacement out[PAUSE_OUT];
    int   floods;
    float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
} PauseFrame;

static bool sameFrame(const PauseFrame *a, const PauseFrame *b) {
    int i;
    if (a->count != b->count || a->floods != b->floods) return false;
    for (i = 0; i < a->count && i < PAUSE_OUT; i++) {
        if (!samePlacement(&a->out[i], &b->out[i])) return false;
    }
    return memcmp(a->rows, b->rows,
                  sizeof(a->rows[0]) * (size_t)a->floods * SCENE3D_FLOOD_ROWS) == 0;
}

/* Says on stderr where two frames first differ, for a failure. */
static void pauseSayDiff(const PauseFrame *a, const PauseFrame *b) {
    int i;
    if (a->count != b->count || a->floods != b->floods) {
        fprintf(stderr, "  %d placements and %d floods against %d and %d\n",
                a->count, a->floods, b->count, b->floods);
    }
    for (i = 0; i < a->count && i < b->count && i < PAUSE_OUT; i++) {
        const Scene3dPlacement *x = &a->out[i], *y = &b->out[i];
        if (samePlacement(x, y)) continue;
        fprintf(stderr,
                "  placement %d: kind %d/%d param %d/%d pos %g,%g,%g / %g,%g,%g "
                "heading %g/%g scale %g/%g pitch %g/%g anim %g,%g,%g,%g / "
                "%g,%g,%g,%g aerial %g,%g / %g,%g rgba %d/%d\n",
                i, x->kind, y->kind, x->param, y->param, (double)x->pos[0],
                (double)x->pos[1], (double)x->pos[2], (double)y->pos[0],
                (double)y->pos[1], (double)y->pos[2], (double)x->heading,
                (double)y->heading, (double)x->scale, (double)y->scale,
                (double)x->pitch, (double)y->pitch, (double)x->anim[0],
                (double)x->anim[1], (double)x->anim[2], (double)x->anim[3],
                (double)y->anim[0], (double)y->anim[1], (double)y->anim[2],
                (double)y->anim[3], (double)x->aerial[0], (double)x->aerial[1],
                (double)y->aerial[0], (double)y->aerial[1], x->rgba[3], y->rgba[3]);
    }
}

static void pauseBuild(Scene3dEntityState *es, PauseWorld *w, float dt,
                       PauseFrame *f) {
    scene3dEntitiesAdvanceIn(es, dt);
    scene3dEntitiesSetSwellTimeIn(es, 10.0f);
    memset(f, 0, sizeof *f);
    f->count = scene3dEntitiesBuildIn(es, f->out, PAUSE_OUT, &w->tanks, NULL,
                                      &w->bullets, w->om, NULL);
    if (f->count > PAUSE_OUT) f->count = PAUSE_OUT;
    f->floods = scene3dEntitiesFloodingIn(es, f->rows, SCENE3D_FLOODING_MAX);
}

/* Before the play: long enough for every square in sight to have been
 * looked at often enough for a change to it to count. */
static void pauseSettle(Scene3dEntityState *es, PauseWorld *w) {
    static PauseFrame scratch;
    int i;
    for (i = 0; i < 8; i++) pauseBuild(es, w, 0.2f, &scratch);
}

static PauseFrame gPauseRef[PAUSE_FRAMES];

/* Plays the scene twice from the same start: once straight through, once
 * with `pauseFor` frames from frame pauseFrom given no time and the lists as
 * they were. Every frame of the paused stretch is the frame before it, and
 * every frame after it the straight play's of the same play frame. delayMs
 * spaces the paused frames by the clock on the wall, with it read. Returns
 * the number of failures (0) and how many play frames after the pause still
 * changed in *movedAfter. */
static int pausePlay(int scene, uint32_t quality, int pauseFrom, int pauseFor,
                     bool wallClock, Uint32 delayMs, int *movedAfter) {
    static PauseFrame f;
    PauseWorld w;
    Scene3dEntityState *es[2];
    int k, p, run;

    memset(&w, 0, sizeof w);
    w.om = calloc(1, sizeof *w.om);
    UT_ASSERT(w.om != NULL);
    *movedAfter = 0;
    for (run = 0; run < 2; run++) {
        es[run] = scene3dEntityStateCreate();
        UT_ASSERT(es[run] != NULL);
        scene3dEntitiesSetWallClockIn(es[run], wallClock);
        scene3dEntitiesSetEffectsIn(es[run], true);
        scene3dEntitiesSetQualityIn(es[run], quality);
    }
    /* Straight through. */
    pauseBegin(&w, scene);
    pauseSettle(es[0], &w);
    for (p = 0; p < PAUSE_FRAMES; p++) {
        pauseAt(&w, p);
        pauseBuild(es[0], &w, p == 0 ? 0.0f : PAUSE_STEP, &gPauseRef[p]);
    }
    for (p = pauseFrom; p < PAUSE_FRAMES; p++) {
        if (!sameFrame(&gPauseRef[p], &gPauseRef[pauseFrom - 1])) (*movedAfter)++;
    }
    /* With the pause. */
    pauseBegin(&w, scene);
    pauseSettle(es[1], &w);
    for (k = 0; k < PAUSE_FRAMES + pauseFor; k++) {
        bool still = k >= pauseFrom && k < pauseFrom + pauseFor;
        p = still ? pauseFrom - 1 : (k >= pauseFrom + pauseFor ? k - pauseFor : k);
        if (still && delayMs > 0) SDL_Delay(delayMs);
        if (!still) pauseAt(&w, p);
        pauseBuild(es[1], &w, (k == 0 || still) ? 0.0f : PAUSE_STEP, &f);
        if (!sameFrame(&f, &gPauseRef[p])) pauseSayDiff(&f, &gPauseRef[p]);
        UT_ASSERT_MSG(sameFrame(&f, &gPauseRef[p]),
                      "scene %d frame %d (play frame %d%s): %d placements, "
                      "straight through %d", scene, k, p,
                      still ? ", standing still" : "", f.count,
                      gPauseRef[p].count);
    }
    for (run = 0; run < 2; run++) scene3dEntityStateDestroy(es[run]);
    free(w.om);
    return 0;
}

/* An explosion part way through, a tree part way down and a crater part
 * filled stand as they are through a pause of many frames, and then carry
 * on exactly as they would have with no pause at all. */
int run_scene3d_pause_effects(void) {
    int moved = 0;
    /* The burst stands still at its third frame, mid-burst, at each quality
       that draws it differently. */
    UT_ASSERT(pausePlay(PAUSE_EXPLOSION, SCENE3D_QUALITY_ULTRA, 6, 40, false,
                        0, &moved) == 0);
    UT_ASSERT_MSG(moved > 5, "the explosion moved on in only %d frames", moved);
    UT_ASSERT(pausePlay(PAUSE_EXPLOSION, SCENE3D_QUALITY_MEDIUM, 6, 40, false,
                        0, &moved) == 0);
    UT_ASSERT(moved > 3);
    /* The tree stands part way over. */
    UT_ASSERT(pausePlay(PAUSE_TREE, SCENE3D_QUALITY_HIGH, 5, 40, false, 0,
                        &moved) == 0);
    UT_ASSERT_MSG(moved > 3, "the trees moved on in only %d frames", moved);
    /* The flood front stands where it reached. */
    UT_ASSERT(pausePlay(PAUSE_FLOOD, SCENE3D_QUALITY_ULTRA, 8, 40, false, 0,
                        &moved) == 0);
    UT_ASSERT_MSG(moved > 3, "the flood moved on in only %d frames", moved);
    /* The player's own wreck burns and smokes on, at ultra and medium. */
    UT_ASSERT(pausePlay(PAUSE_WRECK, SCENE3D_QUALITY_ULTRA, 6, 40, false, 0,
                        &moved) == 0);
    UT_ASSERT_MSG(moved > 3, "the wreck moved on in only %d frames", moved);
    UT_ASSERT(pausePlay(PAUSE_WRECK, SCENE3D_QUALITY_MEDIUM, 6, 40, false, 0,
                        &moved) == 0);
    /* A tank stopped part way across the grass: its dust, exhaust, tracks
       and aerial stand as they are. */
    UT_ASSERT(pausePlay(PAUSE_DRIVE, SCENE3D_QUALITY_ULTRA, 6, 40, false, 0,
                        &moved) == 0);
    UT_ASSERT_MSG(moved > 3, "the drive moved on in only %d frames", moved);
    /* A splash in the sea and its rings. */
    UT_ASSERT(pausePlay(PAUSE_SPLASH, SCENE3D_QUALITY_ULTRA, 6, 40, false, 0,
                        &moved) == 0);
    UT_ASSERT_MSG(moved > 3, "the splash moved on in only %d frames", moved);
    return 0;
}

/* ---- life about the water, given no time ---- */

/* Grass with a swamp by the tank, a river beyond it, a strip of grass and
 * then the sea, all in sight but for x < 92, never seen: the entity tests'
 * coast (test_scene3d_entities.c run_scene3d_entities_ambient). */
#define AMB_TX 100.5f
#define AMB_TZ 126.5f

static void ambientCoast(OverviewMap *om) {
    int x, y;
    memset(om, 0, sizeof *om);
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            uint8_t tile = GRASS;
            if (y >= 135) tile = DEEP_SEA_SOLID;
            else if (y >= 128 && y < 132 && x >= 60 && x < 140) tile = RIVER;
            else if (y >= 116 && y < 124 && x >= 92 && x < 112) tile = SWAMP;
            om->tile[x][y] = x < 92 ? OVERVIEW_UNSEEN : tile;
            om->flags[x][y] = x < 92 ? 0 : OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    om->generation = 1;
}

/* Which life about the water a placement is: 1 a gull, 2 a duck flying, 3 a
 * duck on the water, 4 a bubble or its ring; 0 for anything else. */
static int ambientKindOf(const Scene3dPlacement *p) {
    if (p->kind == SCENE3D_MODEL_BIRD && p->param >= SCENE3D_BIRD_GULL) {
        if (p->param == SCENE3D_BIRD_SITTING) return 3;
        return p->param < SCENE3D_BIRD_DUCK ? 1 : 2;
    }
    if (p->kind == SCENE3D_MODEL_RIPPLE &&
        (p->param >= SCENE3D_RIPPLE_BUBBLE || p->scale < 0.2f)) {
        return 4;
    }
    return 0;
}

static int ambientCountOf(const PauseFrame *f, int kind) {
    int i, n = 0;
    for (i = 0; i < f->count; i++) n += ambientKindOf(&f->out[i]) == kind;
    return n;
}

/* How a play on the coast goes: from the clock `start`, with the player's
 * tank listed or not, a shell bursting at (shotX, shotZ) at frame shotAt
 * (none for shotAt < 0), and the eye over the coast, moving each frame. */
typedef struct AmbientPlay {
    float start;
    bool  tank;
    int   shotAt;
    float shotX, shotZ;
} AmbientPlay;

/* The eye at frame k: drifting along the coast as the play goes, and, while
 * the world stands still, swung far about it as a free camera may be. */
static void ambientEye(int k, bool still, float eye[3]) {
    eye[0] = AMB_TX + 0.2f * (float)k + (still ? 18.0f * sinf((float)k) : 0.0f);
    eye[1] = 6.0f;
    eye[2] = AMB_TZ + 6.0f + (still ? 9.0f * cosf((float)k) : 0.0f);
}

static void ambientBuildAt(Scene3dEntityState *es, const OverviewMap *om,
                           const AmbientPlay *a, int p, int k, bool still,
                           float dt, PauseFrame *f) {
    static screenTanks tanks;
    struct screenBulletsObj bang;
    screenBullets bullets = NULL;
    float eye[3];
    memset(&tanks, 0, sizeof tanks);
    if (a->tank) {
        tanks.numTanksScreen = 1;
        tanks.pos[0].mx = (BYTE)AMB_TX;
        tanks.pos[0].my = (BYTE)AMB_TZ;
        tanks.pos[0].wx = 128;
        tanks.pos[0].wy = 128;
        tanks.pos[0].frame = TANK_SELF_0;
        tanks.pos[0].playerNum = 0;
    }
    if (p == a->shotAt) {
        memset(&bang, 0, sizeof bang);
        bang.mx = (BYTE)a->shotX;
        bang.my = (BYTE)a->shotZ;
        bang.frame = SHELL_EXPLOSION1;
        bullets = &bang;
    }
    ambientEye(k, still, eye);
    scene3dEntitiesSetEyeIn(es, eye);
    scene3dEntitiesAdvanceIn(es, dt);
    memset(f, 0, sizeof *f);
    f->count = scene3dEntitiesBuildIn(es, f->out, PAUSE_OUT, &tanks, NULL,
                                      &bullets, om, NULL);
    if (f->count > PAUSE_OUT) f->count = PAUSE_OUT;
    f->floods = scene3dEntitiesFloodingIn(es, f->rows, SCENE3D_FLOODING_MAX);
}

/* Plays the coast straight through into gPauseRef, from a state of its own. */
static void ambientStraight(const OverviewMap *om, const AmbientPlay *a) {
    Scene3dEntityState *es = scene3dEntityStateCreate();
    int p;
    if (es == NULL) return;
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesSetEffectsIn(es, true);
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_ULTRA);
    scene3dEntitiesSetClockIn(es, a->start);
    for (p = 0; p < PAUSE_FRAMES; p++) {
        ambientBuildAt(es, om, a, p, p, false, p == 0 ? 0.0f : PAUSE_STEP,
                       &gPauseRef[p]);
    }
    scene3dEntityStateDestroy(es);
}

/* The same play with pauseFor frames from pauseFrom given no time and the
 * lists as they were, the eye swinging about: each frame of the pause is the
 * straight play's frame before it, and each after it the straight play's
 * frame of the same play frame. gPauseRef holds the straight play. */
static int ambientPaused(const OverviewMap *om, const AmbientPlay *a,
                         int pauseFrom, int pauseFor) {
    static PauseFrame f;
    Scene3dEntityState *es = scene3dEntityStateCreate();
    int k, p;
    UT_ASSERT(es != NULL);
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesSetEffectsIn(es, true);
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_ULTRA);
    scene3dEntitiesSetClockIn(es, a->start);
    for (k = 0; k < PAUSE_FRAMES + pauseFor; k++) {
        bool still = k >= pauseFrom && k < pauseFrom + pauseFor;
        p = still ? pauseFrom - 1 : (k >= pauseFrom + pauseFor ? k - pauseFor : k);
        ambientBuildAt(es, om, a, p, still ? k : p, still,
                       (k == 0 || still) ? 0.0f : PAUSE_STEP, &f);
        if (!sameFrame(&f, &gPauseRef[p])) pauseSayDiff(&f, &gPauseRef[p]);
        UT_ASSERT_MSG(sameFrame(&f, &gPauseRef[p]),
                      "life from clock %.2f%s: frame %d (play frame %d%s)",
                      (double)a->start, a->tank ? "" : " with no tank", k, p,
                      still ? ", standing still" : "");
    }
    scene3dEntityStateDestroy(es);
    return 0;
}

/* Looks for a start on the coast at which life of `kind` is there in the
 * frame before the pause and goes on moving after it, and plays it paused.
 * *found is whether one was found. Returns the number of failures (0). */
static int ambientPauseKind(const OverviewMap *om, AmbientPlay *a, int kind,
                            int pauseFrom, int pauseFor, bool *found) {
    int j, p;
    *found = false;
    for (j = 0; j < 600; j++) {
        int moved = 0;
        a->start = 2.0f + (float)j * 7.3f;
        ambientStraight(om, a);
        if (ambientCountOf(&gPauseRef[pauseFrom - 1], kind) == 0) continue;
        for (p = pauseFrom; p < PAUSE_FRAMES; p++) {
            if (!sameFrame(&gPauseRef[p], &gPauseRef[pauseFrom - 1])) moved++;
        }
        if (moved < 3) continue;
        *found = true;
        UT_ASSERT(ambientPaused(om, a, pauseFrom, pauseFor) == 0);
        return 0;
    }
    return 0;
}

/* Life about the water stands as it is while the world stands still and
 * carries on after as if there had been no pause: a bubble coming up in the
 * swamp, gulls circling over the sea, ducks sitting on the river, and ducks
 * taking off from a shell bursting by them. With no tank of the player's
 * listed, life is looked for round the eye; a camera swung round the paused
 * world changes none of it. */
int run_scene3d_pause_ambient(void) {
    static const int kKinds[] = { 4, 1, 3 };
    static const char *const kNames[] = { "a bubble", "gulls", "ducks" };
    OverviewMap *om = calloc(1, sizeof *om);
    AmbientPlay a;
    size_t i;
    int t;
    bool found;

    UT_ASSERT(om != NULL);
    ambientCoast(om);
    for (t = 0; t < 2; t++) {
        for (i = 0; i < sizeof kKinds / sizeof kKinds[0]; i++) {
            memset(&a, 0, sizeof a);
            a.tank = t == 0;
            a.shotAt = -1;
            UT_ASSERT(ambientPauseKind(om, &a, kKinds[i], 20, 40, &found) ==
                      0);
            UT_ASSERT_MSG(found, "no start found with %s in sight%s", kNames[i],
                          t == 0 ? "" : " and no tank");
        }
    }
    /* Ducks on the water, then a shell bursting by them three frames before
       the pause: they stand still part way up, and fly on after. */
    memset(&a, 0, sizeof a);
    a.tank = true;
    a.shotAt = -1;
    UT_ASSERT(ambientPauseKind(om, &a, 3, 20, 40, &found) == 0);
    UT_ASSERT(found);
    {
        const PauseFrame *f = &gPauseRef[16];
        float dx, dz;
        for (i = 0; i < (size_t)f->count; i++) {
            if (ambientKindOf(&f->out[i]) != 3) continue;
            dx = f->out[i].pos[0] - AMB_TX;
            dz = f->out[i].pos[2] - AMB_TZ;
            if (dx * dx + dz * dz < 2.6f * 2.6f) continue;
            a.shotX = f->out[i].pos[0] - 0.5f;
            a.shotZ = f->out[i].pos[2] - 1.5f;
            break;
        }
        UT_ASSERT_MSG(i < (size_t)f->count, "no duck far enough from the tank");
    }
    a.shotAt = 17;
    ambientStraight(om, &a);
    UT_ASSERT_MSG(ambientCountOf(&gPauseRef[19], 2) > 0,
                  "no duck flying as the pause starts");
    UT_ASSERT(!sameFrame(&gPauseRef[19], &gPauseRef[20]));
    UT_ASSERT(ambientPaused(om, &a, 20, 40) == 0);
    free(om);
    return 0;
}

/* A pause longer than every gap the builder knows, its frames still drawn
 * and given no time, is no gap: with the clock on the wall read, 2.4
 * seconds of standing still forget nothing, and the play carries on as if
 * there had been no pause. A stretch with no frame at all as long is a gap
 * still: the explosion standing still is forgotten. */
int run_scene3d_pause_no_gap(void) {
    static PauseFrame f, before;
    PauseWorld w;
    Scene3dEntityState *es;
    int moved = 0, k;

    UT_ASSERT(pausePlay(PAUSE_EXPLOSION, SCENE3D_QUALITY_ULTRA, 6, 48, true,
                        50, &moved) == 0);
    UT_ASSERT(moved > 5);

    memset(&w, 0, sizeof w);
    w.om = calloc(1, sizeof *w.om);
    UT_ASSERT(w.om != NULL);
    es = scene3dEntityStateCreate();
    UT_ASSERT(es != NULL);
    scene3dEntitiesSetWallClockIn(es, true);
    scene3dEntitiesSetEffectsIn(es, true);
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_ULTRA);
    pauseBegin(&w, PAUSE_EXPLOSION);
    pauseSettle(es, &w);
    for (k = 0; k < 6; k++) {
        pauseAt(&w, k);
        pauseBuild(es, &w, k == 0 ? 0.0f : PAUSE_STEP, &before);
    }
    UT_ASSERT(before.count > 1);
    SDL_Delay(2600);
    pauseBuild(es, &w, 0.0f, &f);
    UT_ASSERT_MSG(!sameFrame(&f, &before),
                  "a stretch with no frame was not taken for a gap");
    scene3dEntityStateDestroy(es);
    free(w.om);
    return 0;
}
