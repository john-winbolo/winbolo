/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The two rules that read ground height: height_slope_speed and
 * height_step_block.
 *
 *   height_rules_classic_inert - with both rules at their classic 0, a tank
 *     and a builder cross a hill and a cliff tick for tick as they cross
 *     flat ground.
 *   height_rule_slope_speed    - the percent table, and a tank that goes
 *     less far uphill and further downhill in the same ticks.
 *   height_rule_step_block     - a tank stops at a step taller than the
 *     rule from below and from above, and crosses one the rule allows.
 *   height_rule_builder        - the builder is slowed by a climb and
 *     stopped by a step too tall.
 *   height_rule_pathfinder     - the computer players' pathfinder goes
 *     round a step the rule blocks, and straight over it with the rule off.
 *   height_rule_reaches_client - the two rules reach a client over the
 *     rules event, so its own tank is predicted under them.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "types.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "client_sim.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "tank.h"
#include "lgm.h"
#include "gametype.h"
#include "sim_rules.h"
#include "control_event.h"
#include "transport_control_codec.h"
#include "brain_pathfinder.h"
#include "test_harness.h"

/* A strip of open sea well clear of the island, painted to whatever a case
 * drives over. Nothing stands there. */
#define HR_LEFT   40
#define HR_RIGHT  90
#define HR_TOP    38
#define HR_BOTTOM 50
#define HR_Y      44   /* the row the tank drives along */
#define HR_SLOT   0

#define HR_EAST ((TURNTYPE) 64)
#define HR_WEST ((TURNTYPE) 192)

static ServerSim *hrMakeSim(BYTE terrain) {
    ServerSim *sim = ut_make_running_sim("Hill");
    int x, y;

    if (sim == NULL || sim->sim.tanks[HR_SLOT] == NULL ||
        sim->sim.lgmen[HR_SLOT] == NULL) {
        fprintf(stderr, "  the test sim has no tank or builder in slot %d\n",
                HR_SLOT);
        if (sim != NULL) {
            serverSimDestroy(sim);
        }
        return NULL;
    }
    for (x = HR_LEFT; x <= HR_RIGHT; x++) {
        for (y = HR_TOP; y <= HR_BOTTOM; y++) {
            sim->sim.mp->mapItem[x][y] = terrain;
        }
    }
    return sim;
}

/* The same height down every column of the strip from fromX to toX. */
static void hrRaise(ServerSim *sim, int fromX, int toX, int height) {
    int x, y;

    for (x = fromX; x <= toX; x++) {
        for (y = HR_TOP; y <= HR_BOTTOM; y++) {
            mapSetHeight(&sim->sim.mp, (BYTE) x, (BYTE) y, (BYTE) height);
        }
    }
}

/* A slope along the strip: `rise` units a square from fromX to toX, starting
 * at `base`. A negative rise goes down. */
static void hrRamp(ServerSim *sim, int fromX, int toX, int base, int rise) {
    int x;

    for (x = fromX; x <= toX; x++) {
        hrRaise(sim, x, x, base + (x - fromX) * rise);
    }
}

static WORLD hrSquareMiddle(int square) {
    return (WORLD) ((square << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE);
}

/* Put the tank in the middle of (startX, HR_Y) facing `angle`, hold the
 * accelerator for `ticks` ticks and return where it got to. */
static WORLD hrDrive(ServerSim *sim, int startX, TURNTYPE angle, int ticks) {
    GameSim *gs = &sim->sim;
    WORLD    x = 0;
    WORLD    y = 0;
    int      t;

    tankSetWorld(gs, &gs->tanks[HR_SLOT], hrSquareMiddle(startX),
                 hrSquareMiddle(HR_Y), angle, FALSE);
    for (t = 0; t < ticks; t++) {
        tankUpdate(gs, &gs->tanks[HR_SLOT], TACCEL, FALSE, FALSE);
    }
    tankGetWorld(&gs->tanks[HR_SLOT], &x, &y);
    return x;
}

/* One drive on a fresh sim. shape: 0 flat, 1 a rise of 2 a square to the
 * east, 2 a fall of 2 a square to the east, 3 a step up of 20 at square 60,
 * 4 a step up of 6 at square 60. */
static int hrDriveOn(int shape, int slopeRule, int stepRule, int startX,
                     TURNTYPE angle, int ticks, WORLD *outX) {
    ServerSim *sim = hrMakeSim(ROAD);

    UT_ASSERT(sim != NULL);
    switch (shape) {
    case 1: hrRamp(sim, HR_LEFT, HR_RIGHT, 0, 2); break;
    case 2: hrRamp(sim, HR_LEFT, HR_RIGHT, 110, -2); break;
    case 3: hrRaise(sim, 60, HR_RIGHT, 20); break;
    case 4: hrRaise(sim, 60, HR_RIGHT, 6); break;
    default: break;
    }
    sim->sim.rules.height_slope_speed = slopeRule;
    sim->sim.rules.height_step_block = stepRule;
    *outX = hrDrive(sim, startX, angle, ticks);
    serverSimDestroy(sim);
    return 0;
}

/* Send the builder from a tank at (50, HR_Y) to build a road at (58, HR_Y).
 * *ticks is how long he took to get there, or -1 when he gave up, and
 * *reachedX the furthest east he got. */
static int hrWalk(int shape, int slopeRule, int stepRule, int *ticks,
                  WORLD *reachedX) {
    ServerSim *sim = hrMakeSim(GRASS);
    GameSim   *gs;
    lgm       *man;
    int        t;

    *ticks = -1;
    *reachedX = 0;
    UT_ASSERT(sim != NULL);
    gs = &sim->sim;
    switch (shape) {
    case 1: hrRamp(sim, 50, HR_RIGHT, 0, 2); break;
    case 3: hrRaise(sim, 55, HR_RIGHT, 20); break;
    default: break;
    }
    gs->rules.height_slope_speed = slopeRule;
    gs->rules.height_step_block = stepRule;

    tankSetWorld(gs, &gs->tanks[HR_SLOT], hrSquareMiddle(50),
                 hrSquareMiddle(HR_Y), (TURNTYPE) 0, FALSE);
    tankSetTrees(gs, &gs->tanks[HR_SLOT], (BYTE) TANK_FULL_TREES);
    man = &gs->lgmen[HR_SLOT];
    lgmAddRequest(gs, man, &gs->tanks[HR_SLOT], 58, HR_Y, LGM_ROAD_REQUEST);
    if ((*man)->inTank == TRUE || (*man)->state != LGM_STATE_GOING) {
        fprintf(stderr, "  FAIL: the order never sent the builder out "
                "(state %u)\n", (unsigned) (*man)->state);
        serverSimDestroy(sim);
        return 1;
    }
    for (t = 1; t <= 3000; t++) {
        lgmUpdate(gs, man, &gs->tanks[HR_SLOT]);
        if ((*man)->state == LGM_STATE_GOING && (*man)->x > *reachedX) {
            *reachedX = (*man)->x;
        }
        if ((*man)->state != LGM_STATE_GOING) {
            if ((*man)->waitTime > 0) {
                *ticks = t;
            }
            break;
        }
    }
    serverSimDestroy(sim);
    return 0;
}

int run_height_rules_classic_inert(void) {
    WORLD flat = 0, hill = 0, cliff = 0;
    int   flatTicks = 0, hillTicks = 0, cliffTicks = 0;
    WORLD reached = 0;
    SimRules classic;

    simRulesClassic(&classic);
    UT_ASSERT_MSG(classic.height_slope_speed == 0 &&
                      classic.height_step_block == 0,
                  "the classic table turns a height rule on");

    UT_ASSERT(hrDriveOn(0, 0, 0, 50, HR_EAST, 300, &flat) == 0);
    UT_ASSERT(hrDriveOn(1, 0, 0, 50, HR_EAST, 300, &hill) == 0);
    UT_ASSERT(hrDriveOn(3, 0, 0, 50, HR_EAST, 300, &cliff) == 0);
    UT_ASSERT_MSG(flat > hrSquareMiddle(61),
                  "the tank only got to %u on flat road", (unsigned) flat);
    UT_ASSERT_MSG(hill == flat && cliff == flat,
                  "under the classic rules a tank reached %u on a slope and "
                  "%u over a cliff, not the %u it reaches on the flat",
                  (unsigned) hill, (unsigned) cliff, (unsigned) flat);

    UT_ASSERT(hrWalk(0, 0, 0, &flatTicks, &reached) == 0);
    UT_ASSERT(hrWalk(1, 0, 0, &hillTicks, &reached) == 0);
    UT_ASSERT(hrWalk(3, 0, 0, &cliffTicks, &reached) == 0);
    UT_ASSERT_MSG(flatTicks > 0, "the builder never arrived on flat ground");
    UT_ASSERT_MSG(hillTicks == flatTicks && cliffTicks == flatTicks,
                  "under the classic rules the builder took %d ticks on a "
                  "slope and %d over a cliff, not the %d he takes on the "
                  "flat", hillTicks, cliffTicks, flatTicks);
    return 0;
}

int run_height_rule_slope_speed(void) {
    ServerSim *sim = hrMakeSim(ROAD);
    GameSim   *gs;
    WORLD      flat = 0, up = 0, down = 0;

    UT_ASSERT(sim != NULL);
    gs = &sim->sim;
    mapSetHeight(&gs->mp, 60, 40, 10);
    mapSetHeight(&gs->mp, 61, 40, 13);
    mapSetHeight(&gs->mp, 62, 40, 33);
    mapSetHeight(&gs->mp, 63, 40, 29);

    /* Off: level whatever the ground does. */
    UT_ASSERT(mapHeightSlopePct(gs, &gs->mp, 60, 40, 61, 40) == 100);
    gs->rules.height_slope_speed = 10;
    /* Up 3 at 10 percent a unit. */
    UT_ASSERT(mapHeightSlopePct(gs, &gs->mp, 60, 40, 61, 40) == 70);
    /* Up 20: held at the least. */
    UT_ASSERT(mapHeightSlopePct(gs, &gs->mp, 61, 40, 62, 40) ==
              MAP_SLOPE_PCT_MIN);
    /* Down 4: half the rate, so 20 percent more. */
    UT_ASSERT(mapHeightSlopePct(gs, &gs->mp, 62, 40, 63, 40) == 120);
    /* Down 20: held at the most. */
    UT_ASSERT(mapHeightSlopePct(gs, &gs->mp, 62, 40, 61, 40) ==
              MAP_SLOPE_PCT_MAX);
    /* Level. */
    UT_ASSERT(mapHeightSlopePct(gs, &gs->mp, 70, 40, 71, 40) == 100);
    serverSimDestroy(sim);

    /* The same 200 ticks of full throttle on the flat, up a slope of 2 a
       square and down one. */
    UT_ASSERT(hrDriveOn(0, 10, 0, 50, HR_EAST, 200, &flat) == 0);
    UT_ASSERT(hrDriveOn(1, 10, 0, 50, HR_EAST, 200, &up) == 0);
    UT_ASSERT(hrDriveOn(2, 10, 0, 50, HR_EAST, 200, &down) == 0);
    UT_ASSERT_MSG(up < flat && flat < down,
                  "with height_slope_speed 10 a tank reached %u uphill, %u "
                  "on the flat and %u downhill", (unsigned) up,
                  (unsigned) flat, (unsigned) down);
    UT_ASSERT_MSG(up > hrSquareMiddle(52),
                  "the slope stopped the tank at %u", (unsigned) up);
    return 0;
}

int run_height_rule_step_block(void) {
    const WORLD edge = (WORLD) (60 << TANK_SHIFT_MAPSIZE);
    WORLD       x = 0;

    /* A step of 20 with the rule at 6: stopped below it going east... */
    UT_ASSERT(hrDriveOn(3, 0, 6, 54, HR_EAST, 300, &x) == 0);
    UT_ASSERT_MSG(x < edge && x > hrSquareMiddle(58),
                  "a tank driving at a step of 20 with height_step_block 6 "
                  "ended at %u; the step is at %u", (unsigned) x,
                  (unsigned) edge);
    /* ...and above it going west. */
    UT_ASSERT(hrDriveOn(3, 0, 6, 66, HR_WEST, 300, &x) == 0);
    UT_ASSERT_MSG(x >= edge && x < hrSquareMiddle(62),
                  "a tank driving off a step of 20 with height_step_block 6 "
                  "ended at %u; the step is at %u", (unsigned) x,
                  (unsigned) edge);
    /* A step the rule allows is crossed: 20 under a rule of 20, and 6 under
       a rule of 6. */
    UT_ASSERT(hrDriveOn(3, 0, 20, 54, HR_EAST, 300, &x) == 0);
    UT_ASSERT_MSG(x > hrSquareMiddle(62),
                  "a step of 20 stopped a tank at %u with height_step_block "
                  "20", (unsigned) x);
    UT_ASSERT(hrDriveOn(4, 0, 6, 54, HR_EAST, 300, &x) == 0);
    UT_ASSERT_MSG(x > hrSquareMiddle(62),
                  "a step of 6 stopped a tank at %u with height_step_block 6",
                  (unsigned) x);
    return 0;
}

int run_height_rule_builder(void) {
    int   flatTicks = 0, upTicks = 0, cliffTicks = 0;
    WORLD reached = 0;

    UT_ASSERT(hrWalk(0, 10, 0, &flatTicks, &reached) == 0);
    UT_ASSERT(hrWalk(1, 10, 0, &upTicks, &reached) == 0);
    UT_ASSERT_MSG(flatTicks > 0 && upTicks > flatTicks,
                  "with height_slope_speed 10 the builder took %d ticks up "
                  "a slope and %d on the flat", upTicks, flatTicks);

    UT_ASSERT(hrWalk(3, 0, 6, &cliffTicks, &reached) == 0);
    UT_ASSERT_MSG(cliffTicks < 0,
                  "the builder walked up a step of 20 with height_step_block "
                  "6, in %d ticks", cliffTicks);
    UT_ASSERT_MSG(reached < (WORLD) (55 << TANK_SHIFT_MAPSIZE),
                  "the builder got to %u, past the step at square 55",
                  (unsigned) reached);
    return 0;
}

/* The pathfinder's own terrain numbers (brain_pathfinder.c). */
#define HR_TT_ROAD    4
#define HR_TT_DEEPSEA 10

int run_height_rule_pathfinder(void) {
    static BYTE      map[65536];      /* [(y * 256) + x] */
    static BYTE      heights[65536];  /* [(x * 256) + y] */
    BrainPathfinder *pf = brainPathfinderCreate();
    float            flat, ridgeOff, ridgeOn;
    int              x, y;

    UT_ASSERT(pf != NULL);
    memset(map, HR_TT_DEEPSEA, sizeof(map));
    memset(heights, 0, sizeof(heights));
    for (x = 40; x <= 80; x++) {
        for (y = 30; y <= 60; y++) {
            map[(y * 256) + x] = HR_TT_ROAD;
        }
    }
    brainPathfinderSetMap(pf, map);
    flat = brainPathfinderCostToEx(pf, 55, 45, 65, 45, 0, 40, 40, 40, 40,
                                   200000, 0);
    UT_ASSERT_MSG(flat > 0.0f && flat < 1.0e6f,
                  "no path across flat road (cost %f)", (double) flat);

    /* A ridge one square wide across the straight line, open at both ends. */
    for (y = 35; y <= 55; y++) {
        heights[(60 * 256) + y] = 20;
    }
    brainPathfinderSetHeights(pf, heights, 0);
    ridgeOff = brainPathfinderCostToEx(pf, 55, 45, 65, 45, 0, 40, 40, 40, 40,
                                       200000, 0);
    UT_ASSERT_MSG(ridgeOff == flat,
                  "with the rule off the ridge changed the path's cost from "
                  "%f to %f", (double) flat, (double) ridgeOff);

    brainPathfinderSetHeights(pf, heights, 6);
    ridgeOn = brainPathfinderCostToEx(pf, 55, 45, 65, 45, 0, 40, 40, 40, 40,
                                      200000, 0);
    UT_ASSERT_MSG(ridgeOn > flat * 1.5f && ridgeOn < 1.0e6f,
                  "with height_step_block 6 the path past the ridge costs %f "
                  "against %f straight across", (double) ridgeOn,
                  (double) flat);

    /* Off again: straight across. */
    brainPathfinderSetHeights(pf, heights, 0);
    ridgeOff = brainPathfinderCostToEx(pf, 55, 45, 65, 45, 0, 40, 40, 40, 40,
                                       200000, 0);
    UT_ASSERT(ridgeOff == flat);
    brainPathfinderDestroy(pf);
    return 0;
}

int run_height_rule_reaches_client(void) {
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_SIM_RULES);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_SIM_RULES);
    ControlEvent evt;
    ControlEvent back;
    uint8_t      buf[1024];
    size_t       len = 0;
    size_t       classicLen = 0;
    SimRules     rules;

    /* A classic table still goes out as the base body alone. */
    simRulesClassic(&rules);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_SIM_RULES;
#define HR_FILL(name) evt.u.simRules.name = rules.name;
    CTRL_SIM_RULES_ALL_FIELDS(HR_FILL)
    UT_ASSERT(enc != NULL && dec != NULL);
    UT_ASSERT(enc(&evt, NULL, buf, sizeof(buf), &classicLen) == ENCODE_OK);
    UT_ASSERT_MSG(classicLen == CTRL_SIM_RULES_BASE_BODY_LEN,
                  "a classic rules event is %lu bytes, not the base %lu",
                  (unsigned long) classicLen,
                  (unsigned long) CTRL_SIM_RULES_BASE_BODY_LEN);

    rules.height_slope_speed = 10;
    rules.height_step_block = 6;
    CTRL_SIM_RULES_ALL_FIELDS(HR_FILL)
#undef HR_FILL
    UT_ASSERT(enc(&evt, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    /* The tail stops at the last rule that is not classic: height_sight
       and tank_free_steering, after these two, are left off. */
    UT_ASSERT(len == CTRL_SIM_RULES_EXT4_BODY_LEN - 2);
    UT_ASSERT(dec(buf, len, &back));
    UT_ASSERT(back.u.simRules.height_sight == 0);
    UT_ASSERT_MSG(back.u.simRules.height_slope_speed == 10 &&
                      back.u.simRules.height_step_block == 6,
                  "the rules event carried slope %d and step %d",
                  (int) back.u.simRules.height_slope_speed,
                  (int) back.u.simRules.height_step_block);
    UT_ASSERT_MSG(back.u.simRules.building_life == rules.building_life,
                  "building_life came back as %d",
                  (int) back.u.simRules.building_life);
    return 0;
}
