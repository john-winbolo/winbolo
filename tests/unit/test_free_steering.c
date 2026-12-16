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

/*
 * The tank_free_steering rule: a tank drives along its exact facing instead
 * of the nearest of the 16 compass directions.
 *
 *   free_steering_classic_drive - with the rule off, 150 ticks of throttle
 *     on road from rest end on the classic headings: due north for any facing
 *     up to 11.25 degrees right of north, and along NNE at 12.7 degrees.
 *   free_steering_follows_facing - with the rule on, at facings from 0 to 45
 *     degrees and on swamp, grass and road, the tank's path over a long run
 *     points the way it faces, and it ends on the line its gunsight is on.
 *   free_steering_wall_slide - a tank angled a few degrees into a wall
 *     slides along it at nearly full speed and never into it.
 *   free_steering_gap - a tank a few degrees off north drives through a gap
 *     one square wide.
 *   free_steering_boat - a boat angled at a bank lands at speed and leaves
 *     its boat behind, is held at the bank when slow, and a tank driving
 *     back onto the boat boards it.
 *   free_steering_reaches_client - the rule travels on the rules event, so
 *     a client predicts its own tank under it.
 *   free_steering_mod_round - the shipped Free Steering mod turns it on.
 *   prediction_free_steering_no_corrections - over the real transport with
 *     80 ms of delay each way, a client driving curves under the rule is
 *     never corrected by a snapshot.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "types.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* lastProcessedInput */
#include "server_sim_lifecycle.h"  /* serverSimApplyInstanceConfig */
#include "server_sim_scenario.h"
#include "scenario_defs.h"
#include "scenario_host.h"
#include "client_sim.h"
#include "client_sim_internal.h"   /* MY_TANK, projectionPingMs */
#include "client_net.h"            /* clientBuildInputPacket */
#include "client_connect_state.h"
#include "client_enums.h"          /* tankButton */
#include "game_sim.h"
#include "bolo_map.h"
#include "tank.h"
#include "sim_rules.h"
#include "control_event.h"
#include "transport_control_codec.h"
#include "input_packet.h"
#include "everard_map.h"
#include "test_harness.h"
#include "loopback_harness.h"

/* server_sim_shared.h, which the tests' include path does not reach. */
void serverSimSetActive(ServerSim *sim);

#define FS_SLOT 0
#define FS_PI   3.14159265358979323846

/* Where 150 ticks of throttle on road from rest end with the rule off: due
 * north, and along NNE. */
#define FS_CLASSIC_NORTH      1872
#define FS_CLASSIC_NNE_EAST   704
#define FS_CLASSIC_NNE_NORTH  1745

/* Degrees right of north to bradians. */
static TURNTYPE fsBrad(double degrees) {
    double b = degrees * 256.0 / 360.0;
    if (b < 0.0) {
        b += 256.0;
    }
    return (TURNTYPE) b;
}

static WORLD fsMiddle(int square) {
    return (WORLD) ((square << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE);
}

/* A test sim with nothing on the map but what a case paints: the pillboxes
 * and bases are taken off, so no square the tank drives over holds one. */
static ServerSim *fsMakeSim(void) {
    ServerSim *sim = ut_make_running_sim("Steer");

    if (sim == NULL || sim->sim.tanks[FS_SLOT] == NULL) {
        fprintf(stderr, "  the test sim has no tank in slot %d\n", FS_SLOT);
        if (sim != NULL) {
            serverSimDestroy(sim);
        }
        return NULL;
    }
    sim->sim.pb->numPills = 0;
    sim->sim.bs->numBases = 0;
    return sim;
}

static void fsPaint(ServerSim *sim, int x0, int y0, int x1, int y1,
                    BYTE terrain) {
    int x, y;

    for (x = x0; x <= x1; x++) {
        for (y = y0; y <= y1; y++) {
            sim->sim.mp->mapItem[x][y] = terrain;
        }
    }
}

/* Tank 0 at rest at (wx, wy) facing `angle`, on land or afloat, with no
 * auto slowdown, so a released key keeps its speed. */
static void fsPlace(ServerSim *sim, WORLD wx, WORLD wy, TURNTYPE angle,
                    bool inBoat) {
    tank *t = &sim->sim.tanks[FS_SLOT];

    tankSetWorld(&sim->sim, t, wx, wy, angle, FALSE);
    tankSetSpeed(t, 0);
    tankSetOnBoat(t, inBoat);
    tankClearBoatTrail(t);
    tankClearResidualSpeed(t);
    (*t)->autoSlowdown = FALSE;
}

static void fsDrive(ServerSim *sim, tankButton tb, int ticks) {
    int i;

    for (i = 0; i < ticks; i++) {
        tankUpdate(&sim->sim, &sim->sim.tanks[FS_SLOT], tb, FALSE, FALSE);
    }
}

/* ── 1. Off: the classic drive ────────────────────────────────────────── */

/* 150 ticks of throttle on road from rest at `degrees`; how far east and
 * north the tank got, in world units. */
static int fsClassicRun(ServerSim *sim, double degrees, int *east,
                        int *north) {
    WORLD x0 = fsMiddle(100), y0 = fsMiddle(200);
    WORLD x, y;

    fsPlace(sim, x0, y0, fsBrad(degrees), false);
    fsDrive(sim, TACCEL, 150);
    tankGetWorld(&sim->sim.tanks[FS_SLOT], &x, &y);
    *east = (int) x - (int) x0;
    *north = (int) y0 - (int) y;
    return 0;
}

int run_free_steering_classic_drive(void) {
    static const double kDue[] = { 0.0, 2.0, 5.0, 8.0, 11.2 };
    ServerSim *sim = fsMakeSim();
    int        east = 0, north = 0, i;
    int        northDue = 0;
    SimRules   classic;

    simRulesClassic(&classic);
    UT_ASSERT_MSG(classic.tank_free_steering == 0,
                  "the classic table turns tank_free_steering on");
    UT_ASSERT(sim != NULL);
    UT_ASSERT(sim->sim.rules.tank_free_steering == 0);
    fsPaint(sim, 90, 150, 140, 210, ROAD);

    for (i = 0; i < (int) (sizeof(kDue) / sizeof(kDue[0])); i++) {
        UT_ASSERT(fsClassicRun(sim, kDue[i], &east, &north) == 0);
        fprintf(stderr, "  off, %4.1f deg: %+d east, %+d north (%.2f, %.2f "
                "squares)\n", kDue[i], east, north, east / 256.0,
                north / 256.0);
        if (i == 0) {
            northDue = north;
        }
        UT_ASSERT_MSG(east == 0 && north == northDue,
                      "with the rule off a tank facing %.1f degrees ended "
                      "%+d east and %+d north, not due north like the one "
                      "facing north (%+d)", kDue[i], east, north, northDue);
    }
    /* 7.3 squares north. */
    UT_ASSERT_MSG(north == FS_CLASSIC_NORTH,
                  "150 ticks on road went %d north, not %d", north,
                  FS_CLASSIC_NORTH);

    UT_ASSERT(fsClassicRun(sim, 12.7, &east, &north) == 0);
    fprintf(stderr, "  off, 12.7 deg: %+d east, %+d north (%.2f, %.2f "
            "squares)\n", east, north, east / 256.0, north / 256.0);
    /* NNE: 2.75 squares east. */
    UT_ASSERT_MSG(east == FS_CLASSIC_NNE_EAST && north == FS_CLASSIC_NNE_NORTH,
                  "with the rule off a tank facing 12.7 degrees ended %+d "
                  "east and %+d north, not the %+d and %+d of NNE", east,
                  north, FS_CLASSIC_NNE_EAST, FS_CLASSIC_NNE_NORTH);

    /* The same drives with the rule on go the way they face. */
    sim->sim.rules.tank_free_steering = 1;
    for (i = 0; i < (int) (sizeof(kDue) / sizeof(kDue[0])); i++) {
        double want;
        UT_ASSERT(fsClassicRun(sim, kDue[i], &east, &north) == 0);
        want = north * tan(kDue[i] * FS_PI / 180.0);
        fprintf(stderr, "  on,  %4.1f deg: %+d east, %+d north (%.2f, %.2f "
                "squares)\n", kDue[i], east, north, east / 256.0,
                north / 256.0);
        UT_ASSERT_MSG(fabs(east - want) <= 1.0,
                      "with the rule on a tank facing %.1f degrees ended %+d "
                      "east, not the %.1f its facing points to", kDue[i],
                      east, want);
    }
    serverSimDestroy(sim);
    return 0;
}

/* ── 2. On: the path follows the facing ───────────────────────────────── */

int run_free_steering_follows_facing(void) {
    static const struct {
        BYTE        terrain;
        int         ticks;
        const char *name;
    } kGround[] = {
        { SWAMP, 1500, "swamp" },
        { GRASS, 700,  "grass" },
        { ROAD,  600,  "road"  },
    };
    ServerSim *sim = fsMakeSim();
    int        g;

    UT_ASSERT(sim != NULL);
    sim->sim.rules.tank_free_steering = 1;
    for (g = 0; g < (int) (sizeof(kGround) / sizeof(kGround[0])); g++) {
        double worstAngle = 0.0, worstSide = 0.0, shortest = 1.0e9;
        int    tenths;

        fsPaint(sim, 30, 30, 225, 225, kGround[g].terrain);
        for (tenths = 0; tenths <= 450; tenths += 5) {
            double   degrees = tenths / 10.0;
            TURNTYPE angle = fsBrad(degrees);
            /* The way the gunsight points: the tank's own facing. */
            double   rad = (double) angle * 2.0 * FS_PI / 256.0;
            WORLD    x0 = fsMiddle(40), y0 = fsMiddle(220);
            WORLD    x, y;
            double   east, north, along, side, travelled;

            fsPlace(sim, x0, y0, angle, false);
            fsDrive(sim, TACCEL, kGround[g].ticks);
            UT_ASSERT_MSG(tankGetAngle(&sim->sim.tanks[FS_SLOT]) == angle,
                          "%s, %.1f deg: the tank turned from %f to %f while "
                          "driving straight", kGround[g].name, degrees,
                          (double) angle,
                          (double) tankGetAngle(&sim->sim.tanks[FS_SLOT]));
            tankGetWorld(&sim->sim.tanks[FS_SLOT], &x, &y);
            east = (double) x - (double) x0;
            north = (double) y0 - (double) y;
            travelled = sqrt(east * east + north * north);
            along = atan2(east, north) * 180.0 / FS_PI - (double) angle * 360.0 / 256.0;
            /* Distance off the gunsight's line, in world units. */
            side = east * cos(rad) - north * sin(rad);
            if (fabs(along) > fabs(worstAngle)) worstAngle = along;
            if (fabs(side) > fabs(worstSide)) worstSide = side;
            if (travelled < shortest) shortest = travelled;
            UT_ASSERT_MSG(travelled > 10.0 * 256.0,
                          "%s, %.1f deg: the tank only went %.0f units",
                          kGround[g].name, degrees, travelled);
            UT_ASSERT_MSG(fabs(along) < 0.02,
                          "%s, %.1f deg: the tank drove %.3f degrees off its "
                          "facing", kGround[g].name, degrees, along);
            UT_ASSERT_MSG(fabs(side) <= 2.0,
                          "%s, %.1f deg: the tank ended %.2f units off the "
                          "line of its gunsight", kGround[g].name, degrees,
                          side);
        }
        fprintf(stderr, "  on, %-5s: shortest run %.1f squares; worst %.4f "
                "deg off the facing, %.2f units off the gunsight line\n",
                kGround[g].name, shortest / 256.0, worstAngle, worstSide);
    }
    serverSimDestroy(sim);
    return 0;
}

/* ── 3. On: a wall, a gap and a boat ──────────────────────────────────── */

#define FS_WALL_X 120   /* the column of wall */

int run_free_steering_wall_slide(void) {
    static const double kDegrees[] = { 2.0, 5.0, 10.0, 20.0 };
    ServerSim *sim = fsMakeSim();
    int        i;
    int        openNorth = 0;
    WORLD      x, y;
    const int  wallLeft = FS_WALL_X << TANK_SHIFT_MAPSIZE;

    UT_ASSERT(sim != NULL);
    fsPaint(sim, 100, 100, 140, 230, GRASS);
    sim->sim.rules.tank_free_steering = 1;

    /* The same drive due north with no wall, for its distance. */
    fsPlace(sim, fsMiddle(FS_WALL_X - 1), fsMiddle(220), fsBrad(0.0), false);
    fsDrive(sim, TACCEL, 400);
    tankGetWorld(&sim->sim.tanks[FS_SLOT], &x, &y);
    openNorth = (int) fsMiddle(220) - (int) y;

    fsPaint(sim, FS_WALL_X, 100, FS_WALL_X, 230, BUILDING);
    for (i = 0; i < (int) (sizeof(kDegrees) / sizeof(kDegrees[0])); i++) {
        int north, gapToWall;
        int t;
        int nearest = 1 << 20;

        fsPlace(sim, fsMiddle(FS_WALL_X - 1), fsMiddle(220),
                fsBrad(kDegrees[i]), false);
        for (t = 0; t < 400; t++) {
            fsDrive(sim, TACCEL, 1);
            tankGetWorld(&sim->sim.tanks[FS_SLOT], &x, &y);
            if (wallLeft - (int) x < nearest) {
                nearest = wallLeft - (int) x;
            }
        }
        north = (int) fsMiddle(220) - (int) y;
        gapToWall = wallLeft - (int) x;
        fprintf(stderr, "  wall at %4.1f deg: %d north against %d in the "
                "open (%.0f%%), %d units from the wall at the end, %d at "
                "the nearest\n", kDegrees[i], north, openNorth,
                100.0 * north / openNorth, gapToWall, nearest);
        UT_ASSERT_MSG(nearest >= (int) sim->sim.rules.tank_hit_radius - 2,
                      "at %.1f deg the tank's centre came %d units from the "
                      "wall, inside its radius of %d", kDegrees[i], nearest,
                      (int) sim->sim.rules.tank_hit_radius);
        UT_ASSERT_MSG(gapToWall <= (int) sim->sim.rules.tank_hit_radius + 4,
                      "at %.1f deg the tank ended %d units from the wall, "
                      "not against it", kDegrees[i], gapToWall);
        UT_ASSERT_MSG(north * 10 >= openNorth * 9,
                      "at %.1f deg the tank slid only %d north along the "
                      "wall against %d in the open", kDegrees[i], north,
                      openNorth);
    }
    serverSimDestroy(sim);
    return 0;
}

#define FS_GAP_X  120   /* the open square in the wall */
#define FS_GAP_Y  150   /* the row of wall */

int run_free_steering_gap(void) {
    ServerSim *sim = fsMakeSim();
    int        tenths, from, rule;

    UT_ASSERT(sim != NULL);
    fsPaint(sim, 100, 120, 140, 180, GRASS);
    fsPaint(sim, 100, FS_GAP_Y, 140, FS_GAP_Y, BUILDING);
    sim->sim.mp->mapItem[FS_GAP_X][FS_GAP_Y] = GRASS;

    for (rule = 0; rule <= 1; rule++) {
        int passed = 0, runs = 0;
        sim->sim.rules.tank_free_steering = rule;
        /* From one to three squares short of the wall, from 6 degrees left
           of north to 6 right. */
        for (from = 1; from <= 3; from++) {
            for (tenths = -60; tenths <= 60; tenths += 10) {
                WORLD x, y;
                fsPlace(sim, fsMiddle(FS_GAP_X), fsMiddle(FS_GAP_Y + from),
                        fsBrad(tenths / 10.0), false);
                fsDrive(sim, TACCEL, 300);
                tankGetWorld(&sim->sim.tanks[FS_SLOT], &x, &y);
                runs++;
                if ((int) y < (FS_GAP_Y << TANK_SHIFT_MAPSIZE) - 256) {
                    passed++;
                } else {
                    fprintf(stderr, "  rule %d: from %d squares at %.1f deg "
                            "the tank stopped at (%u, %u)\n", rule, from,
                            tenths / 10.0, (unsigned) x, (unsigned) y);
                }
            }
        }
        fprintf(stderr, "  gap, rule %d: %d of %d runs through\n", rule,
                passed, runs);
        UT_ASSERT_MSG(passed == runs,
                      "with tank_free_steering %d only %d of %d runs got "
                      "through the gap", rule, passed, runs);
    }
    serverSimDestroy(sim);
    return 0;
}

#define FS_BANK_X 120   /* the last river column before the grass */
#define FS_LANE_Y 150

int run_free_steering_boat(void) {
    ServerSim *sim = fsMakeSim();
    tank      *t;
    WORLD      x, y;
    int        i;
    BYTE       boatX = 0, boatY = 0;
    bool       found = false;
    const double landDeg[] = { 70.0, 80.0, 85.0, 95.0, 100.0 };

    UT_ASSERT(sim != NULL);
    t = &sim->sim.tanks[FS_SLOT];
    sim->sim.rules.tank_free_steering = 1;

    for (i = 0; i < (int) (sizeof(landDeg) / sizeof(landDeg[0])); i++) {
        int bx, by;
        int ticks;

        fsPaint(sim, 90, FS_LANE_Y - 12, FS_BANK_X, FS_LANE_Y + 12, RIVER);
        fsPaint(sim, FS_BANK_X + 1, FS_LANE_Y - 12, 150, FS_LANE_Y + 12,
                GRASS);

        /* Fast: lands, and leaves its boat on the river behind it. */
        fsPlace(sim, fsMiddle(100), fsMiddle(FS_LANE_Y), fsBrad(landDeg[i]),
                true);
        for (ticks = 0; ticks < 600 && tankIsOnBoat(t); ticks++) {
            fsDrive(sim, TACCEL, 1);
        }
        fsDrive(sim, TDECEL, 60);
        tankGetWorld(t, &x, &y);
        found = false;
        for (bx = 90; bx <= FS_BANK_X && !found; bx++) {
            for (by = FS_LANE_Y - 12; by <= FS_LANE_Y + 12; by++) {
                if (sim->sim.mp->mapItem[bx][by] == BOAT) {
                    boatX = (BYTE) bx;
                    boatY = (BYTE) by;
                    found = true;
                    break;
                }
            }
        }
        fprintf(stderr, "  boat at %5.1f deg: ashore after %d ticks at "
                "square (%d, %d), boat left at (%d, %d)\n", landDeg[i],
                ticks, (int) (x >> TANK_SHIFT_MAPSIZE),
                (int) (y >> TANK_SHIFT_MAPSIZE), (int) boatX, (int) boatY);
        UT_ASSERT_MSG(!tankIsOnBoat(t) &&
                          (x >> TANK_SHIFT_MAPSIZE) > FS_BANK_X,
                      "at %.1f deg the boat never landed: square (%d, %d)",
                      landDeg[i], (int) (x >> TANK_SHIFT_MAPSIZE),
                      (int) (y >> TANK_SHIFT_MAPSIZE));
        UT_ASSERT_MSG(found && boatX == FS_BANK_X,
                      "at %.1f deg the boat was not left on the bank "
                      "square", landDeg[i]);
        /* It drove the way it faced the whole way: off due east by the
           tangent of the angle. */
        {
            double rad = (landDeg[i] - 90.0) * FS_PI / 180.0;
            double east = (double) x - (double) fsMiddle(100);
            double south = (double) y - (double) fsMiddle(FS_LANE_Y);
            UT_ASSERT_MSG(fabs(south - east * tan(rad)) < 24.0,
                          "at %.1f deg the tank went %.0f east and %.0f "
                          "south, off the line of its facing", landDeg[i],
                          east, south);
        }

        /* Back west onto the boat it left: boards it. */
        fsPlace(sim, fsMiddle(FS_BANK_X + 3), fsMiddle(boatY),
                fsBrad(270.0 + (landDeg[i] - 90.0) / 4.0), false);
        for (ticks = 0; ticks < 300 && !tankIsOnBoat(t); ticks++) {
            fsDrive(sim, TACCEL, 1);
        }
        UT_ASSERT_MSG(tankIsOnBoat(t),
                      "at %.1f deg the tank never boarded the boat at "
                      "(%d, %d)", landDeg[i], (int) boatX, (int) boatY);
    }

    /* Slow: held at the bank, still afloat. */
    fsPaint(sim, 90, FS_LANE_Y - 12, FS_BANK_X, FS_LANE_Y + 12, RIVER);
    fsPaint(sim, FS_BANK_X + 1, FS_LANE_Y - 12, 150, FS_LANE_Y + 12, GRASS);
    fsPlace(sim, fsMiddle(110), fsMiddle(FS_LANE_Y), fsBrad(80.0), true);
    for (i = 0; i < 600; i++) {
        fsDrive(sim, tankGetActualSpeed(t) >= 8 ? TNONE : TACCEL, 1);
    }
    tankGetWorld(t, &x, &y);
    fprintf(stderr, "  slow boat at 80 deg: held at square (%d, %d), "
            "afloat %d\n", (int) (x >> TANK_SHIFT_MAPSIZE),
            (int) (y >> TANK_SHIFT_MAPSIZE), (int) tankIsOnBoat(t));
    UT_ASSERT_MSG(tankIsOnBoat(t) && (x >> TANK_SHIFT_MAPSIZE) == FS_BANK_X,
                  "a slow boat at 80 deg ended on square %d, afloat %d",
                  (int) (x >> TANK_SHIFT_MAPSIZE), (int) tankIsOnBoat(t));
    serverSimDestroy(sim);
    return 0;
}

/* ── 4. The rule on the wire, and the mod ─────────────────────────────── */

int run_free_steering_reaches_client(void) {
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_SIM_RULES);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_SIM_RULES);
    ControlEvent evt;
    ControlEvent back;
    uint8_t      buf[1024];
    size_t       len = 0;
    SimRules     rules;

    UT_ASSERT(enc != NULL && dec != NULL);
    simRulesClassic(&rules);
    rules.tank_free_steering = 1;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_SIM_RULES;
#define FS_FILL(name) evt.u.simRules.name = rules.name;
    CTRL_SIM_RULES_ALL_FIELDS(FS_FILL)
#undef FS_FILL
    UT_ASSERT(enc(&evt, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    /* The tail stops at it: the three ground height bytes, after it, are
       left off. */
    UT_ASSERT_MSG(len == CTRL_SIM_RULES_EXT4_BODY_LEN - 3,
                  "a rules event with tank_free_steering on is %lu bytes, "
                  "not %lu", (unsigned long) len,
                  (unsigned long) (CTRL_SIM_RULES_EXT4_BODY_LEN - 3));
    UT_ASSERT(dec(buf, len, &back));
    UT_ASSERT(back.u.simRules.tank_free_steering == 1);
    UT_ASSERT(back.u.simRules.height_sight == 0);
    UT_ASSERT(back.u.simRules.building_life == rules.building_life);
    return 0;
}

int run_free_steering_mod_round(void) {
    BYTE                 emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim           *sim;
    ScenarioHost        *h;
    const char          *base = SDL_GetBasePath();
    char                 dir[512];
    char                 err[512];

    UT_ASSERT_MSG(base != NULL, "SDL cannot say where the executable is");
    snprintf(dir, sizeof(dir), "%sdata/mods", base);

    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    serverSimSetActive(sim);
    memset(&cfg, 0, sizeof(cfg));
    cfg.botAiType = (BYTE) aiNone;
    serverSimApplyInstanceConfig(sim, &cfg);
    UT_ASSERT(sim->sim.rules.tank_free_steering == 0);

    err[0] = '\0';
    h = scenarioHostAttachMod(sim, dir, "FreeSteering.scenario.lua", err,
                              sizeof(err));
    UT_ASSERT_MSG(h != NULL, "FreeSteering.scenario.lua under \"%s\" was "
                  "refused: %s", dir, err);
    serverSimAddPlayer(sim, 0, "A", false);
    serverSimStartGame(sim);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    serverSimTick(sim);
    UT_ASSERT_MSG(sim->sim.rules.tank_free_steering == 1,
                  "with the Free Steering mod on the round runs "
                  "tank_free_steering %d",
                  (int) sim->sim.rules.tank_free_steering);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    return 0;
}

/* ── 5. Prediction over the real transport ────────────────────────────── */

#define FSP_SPEC "delay=80"
#define FSP_SEED 0x57EEu
#define FSP_CONNECT_MAX 4000
#define FSP_ESTABLISH_MAX 600
#define FSP_SETTLE 80
#define FSP_RULE_MAX 400
#define FSP_AREA 40      /* squares of ground painted round the tank */

static uint32_t fspClientTick;

static bool fspConnected(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

static bool fspHaveTank(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE;
}

/* One frame the way a frontend runs it: the keys half then the game half,
 * each built by clientBuildInputPacket, predicted, and sent. */
static void fspFeedFrame(LoopbackHarness *h, tankButton tb) {
    int half;
    for (half = 0; half < 2; half++) {
        InputPacket pkt;
        bool isGameTick = (half == 1);
        clientBuildInputPacket(h->cs, &pkt, tb, /*isShoot*/ false,
                               /*isMine*/ false, /*isBrain*/ false, isGameTick,
                               clientSimGetMyPlayerNum(h->cs), fspClientTick);
        if (isGameTick) {
            clientSimGameTick(h->cs, &pkt, /*isBrain*/ false);
        } else {
            clientSimKeysTick(h->cs, &pkt);
        }
        clientSimNetSendInput(h->cs, &pkt);
        fspClientTick++;
    }
}

static ScnOpResult fspSetRule(ServerSim *sim, uint16_t rule, double value) {
    ScenarioOp op;
    memset(&op, 0, sizeof(op));
    op.type = SCN_OP_SET_RULE;
    op.u.setRule.rule  = rule;
    op.u.setRule.value = value;
    return serverSimApplyScenarioOp(sim, &op, NULL);
}

static bool fspClientHasRule(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetGameSim(h->cs)->rules.tank_free_steering == 1;
}

/* The same open ground on the server's map and the client's, round square
 * (cx, cy): river for a tank in a boat, so it stays afloat, and grass for
 * one on land. Nothing stands in its way, and the pillboxes are taken off
 * so no shell knocks it about. */
static void fspClearWater(LoopbackHarness *h, int cx, int cy) {
    GameSim *sims[2];
    BYTE     ground = tankIsOnBoat(&MY_TANK(h->cs)) ? RIVER : GRASS;
    int      s, x, y;

    sims[0] = &h->sim->sim;
    sims[1] = clientSimGetGameSim(h->cs);
    for (s = 0; s < 2; s++) {
        for (x = cx - FSP_AREA; x <= cx + FSP_AREA; x++) {
            for (y = cy - FSP_AREA; y <= cy + FSP_AREA; y++) {
                if (x < 1 || y < 1 || x > 254 || y > 254) continue;
                sims[s]->mp->mapItem[x][y] = ground;
            }
        }
        sims[s]->pb->numPills = 0;
        sims[s]->bs->numBases = 0;
    }
}

int run_prediction_free_steering_no_corrections(void) {
    /* Curves both ways, a straight, a hard turn on the spot and a brake,
       so the tank's facing sweeps through every angle at every speed. */
    static const struct {
        tankButton tb;
        int        frames;
    } kRoute[] = {
        { TACCEL, 20 },     { TRIGHTACCEL, 45 }, { TACCEL, 15 },
        { TLEFTACCEL, 60 }, { TLEFT, 10 },       { TRIGHTACCEL, 30 },
        { TNONE, 20 },      { TRIGHT, 25 },      { TLEFTACCEL, 40 },
        { TRIGHTDECEL, 20 }, { TACCEL, 25 },     { TLEFTDECEL, 30 },
        { TRIGHTACCEL, 50 }, { TDECEL, 40 },
    };
    LoopbackHarness h;
    BYTE slot;
    int at, i, leg, lap;
    uint32_t before, after;
    WORLD x0, y0, x1, y1;
    WORLD predX, predY, postX, postY;
    BYTE  mx = 0, my = 0;
    int16_t fx = 0, fy = 0;
    int   heldFrac = 0;

    fspClientTick = 1;
    if (!loopbackHarnessStart(&h, "Steer", /*lobbyMode*/ false, FSP_SPEC,
                              FSP_SEED)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    loopbackHarnessUseVirtualClock(&h, true);

    at = loopbackHarnessPumpUntil(&h, FSP_CONNECT_MAX, fspConnected, NULL);
    if (at < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never reached CONNECTED");
    }
    at = loopbackHarnessPumpUntil(&h, FSP_ESTABLISH_MAX, fspHaveTank, NULL);
    if (at < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never got a tank");
    }
    slot = clientSimGetMyPlayerNum(h.cs);

    if (fspSetRule(h.sim, SCN_RULE_tank_free_steering, 1.0) != SCN_OP_OK) {
        loopbackHarnessStop(&h);
        UT_FAIL("the server refused tank_free_steering 1");
    }

    at = -1;
    for (i = 1; i <= FSP_ESTABLISH_MAX; i++) {
        fspFeedFrame(&h, TNONE);
        loopbackHarnessPump(&h);
        if (h.cs->projectionPingMs != 0 && h.sim->lastProcessedInput[slot] > 0 &&
            fspClientHasRule(&h, NULL)) {
            at = i;
            break;
        }
    }
    if (at < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("no established input stream with the rule on the client "
                "within %d pumps", FSP_ESTABLISH_MAX);
    }
    for (i = 0; i < FSP_SETTLE; i++) {
        fspFeedFrame(&h, TNONE);
        loopbackHarnessPump(&h);
    }
    if (MY_TANK(h.cs) == NULL ||
        clientSimGetMyTankMapPos(h.cs, &mx, &my) != TRUE) {
        loopbackHarnessStop(&h);
        UT_FAIL("own tank missing after the stream established");
    }
    UT_ASSERT(h.sim->sim.rules.tank_free_steering == 1);
    fspClearWater(&h, mx, my);

    before = clientSimGetPredictionCorrections(h.cs, NULL, NULL, NULL, NULL);
    tankGetWorld(&MY_TANK(h.cs), &x0, &y0);

    for (lap = 0; lap < 2; lap++) {
        for (leg = 0; leg < (int) (sizeof(kRoute) / sizeof(kRoute[0])); leg++) {
            for (i = 0; i < kRoute[leg].frames; i++) {
                fspFeedFrame(&h, kRoute[leg].tb);
                loopbackHarnessPump(&h);
                tankGetTravelFrac(&MY_TANK(h.cs), &fx, &fy);
                if (fx != 0 || fy != 0) {
                    heldFrac++;
                }
            }
        }
    }
    /* Long enough for every input above to be acknowledged. */
    for (i = 0; i < FSP_SETTLE; i++) {
        fspFeedFrame(&h, TNONE);
        loopbackHarnessPump(&h);
    }

    after = clientSimGetPredictionCorrections(h.cs, &predX, &predY, &postX, &postY);
    tankGetWorld(&MY_TANK(h.cs), &x1, &y1);
    fprintf(stderr, "  free steering: moved (%u,%u) -> (%u,%u), part of a "
            "unit held on %d frames, %u correction(s)\n",
            (unsigned)x0, (unsigned)y0, (unsigned)x1, (unsigned)y1, heldFrac,
            (unsigned)(after - before));

    if (x0 == x1 && y0 == y1) {
        loopbackHarnessStop(&h);
        UT_FAIL("the tank never moved, so nothing was predicted");
    }
    if (heldFrac == 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the tank never held part of a unit, so the replay of it "
                "was never tried");
    }
    if (after != before) {
        loopbackHarnessStop(&h);
        UT_FAIL("%u snapshot(s) moved the tank off its predicted position; "
                "the last from (%u,%u) to (%u,%u)",
                (unsigned)(after - before), (unsigned)predX, (unsigned)predY,
                (unsigned)postX, (unsigned)postY);
    }

    /* Now one correction on purpose: halfway round a curve the server's
       tank is pushed a few units, as a bump from another tank would push
       it. The snapshot that shows it puts the client's tank back and
       replays the inputs after it, starting from the part of a unit this
       client held after the acknowledged input. Started from anything else
       the replayed tank would move its odd units on other ticks than the
       server's, and the snapshots after would correct it again. */
    before = after;
    for (leg = 0; leg < 3; leg++) {
        static const tankButton kCurve[3] = { TRIGHTACCEL, TLEFTACCEL,
                                              TRIGHTDECEL };
        for (i = 0; i < 40; i++) {
            if (leg == 0 && i == 20) {
                tank *st = &h.sim->sim.tanks[slot];
                (*st)->x = (WORLD) ((*st)->x + 5);
                (*st)->y = (WORLD) ((*st)->y - 3);
            }
            fspFeedFrame(&h, kCurve[leg]);
            loopbackHarnessPump(&h);
        }
    }
    for (i = 0; i < FSP_SETTLE; i++) {
        fspFeedFrame(&h, TNONE);
        loopbackHarnessPump(&h);
    }
    after = clientSimGetPredictionCorrections(h.cs, &predX, &predY, &postX, &postY);
    fprintf(stderr, "  free steering: a push on the server's tank gave %u "
            "correction(s)\n", (unsigned)(after - before));
    if (after - before != 1) {
        loopbackHarnessStop(&h);
        UT_FAIL("a single push on the server's tank gave %u corrections, "
                "not 1; the last from (%u,%u) to (%u,%u)",
                (unsigned)(after - before), (unsigned)predX, (unsigned)predY,
                (unsigned)postX, (unsigned)postY);
    }

    loopbackHarnessStop(&h);
    return 0;
}
