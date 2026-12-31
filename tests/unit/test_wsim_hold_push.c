/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The brain's c-sim (brain_worldsim.c) hold-keys mode against the engine
 * (test_wsim_hold_push.c).
 *
 * While our builder is out, GoalHunter's dodge (C.BUILDER_OUT_DODGE) runs
 * our tank in the c-sim with fixed keys held (brainWorldSimSetHoldKeys)
 * and with the shell hits the brain predicts on it
 * (brainWorldSimAddPush). Each hit pushes the tank as the engine does:
 * tank.c tankShellKnockback (tank_slide_step along the shell angle; the
 * magnitude loses (m >> tank_bump_decay_shift) + 1 each tick; a new hit
 * replaces the push), and tankMoveUnified's building nudge stops it. These
 * cases put the same tank, keys and hit into the engine (tankIsTankHit,
 * then tankUpdate a tick at a time) and into the c-sim, and compare the
 * tank's place tick by tick.
 *
 *   run_wsim_hold_push_still     - a still tank, no keys, an oblique hit
 *   run_wsim_hold_push_driving   - a tank driving east, accelerate held, a
 *       hit from the south (the push across its drive)
 *   run_wsim_hold_push_brake     - a tank driving south, brake held, a hit
 *       from behind
 *   run_wsim_hold_push_building  - a still tank pushed east into a
 *       building: the nudge stops it on the same tick in both
 *   run_wsim_hold_push_two_hits  - a second hit replaces the first push
 *
 * The engine's hit is dealt before tick 1 (the c-sim's push tick 0): the
 * engine applies it from its next tankUpdate, the c-sim from run tick 1.
 * Turning is not compared here: the game turns a held key twice a tick
 * (the keys tick and the game tick), and a bare tankUpdate turns once.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "server_sim.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "tank.h"
#include "brain_worldsim.h"
#include "test_harness.h"

#define WHP_TICKS 16
#define WHP_MX    128
#define WHP_MY    128
#define WHP_CLEAR 4

/* The brain map: grass, with the engine's building squares copied in. */
static BYTE whp_map[256 * 256];

static void whp_ground(GameSim *gs, int building_dx) {
  int dx, dy;
  memset(whp_map, 7 /* BGRASS */, sizeof(whp_map));
  for (dy = -WHP_CLEAR; dy <= WHP_CLEAR; dy++) {
    for (dx = -WHP_CLEAR; dx <= WHP_CLEAR; dx++) {
      BYTE t = (building_dx != 0 && dx == building_dx && dy == 0) ? BUILDING : GRASS;
      mapSetPos(gs, &gs->mp, (BYTE)(WHP_MX + dx), (BYTE)(WHP_MY + dy), t, FALSE, FALSE);
      if (t == BUILDING) whp_map[((WHP_MY + dy) << 8) | (WHP_MX + dx)] = 0;
    }
  }
}

static void whp_place(GameSim *gs, WORLD wx, WORLD wy, TURNTYPE angle, int speed) {
  tank *value = &gs->tanks[0];
  tankSetWorld(gs, value, wx, wy, angle, FALSE);
  tankSetDestroyed(value, FALSE);
  tankSetArmour(value, TANK_FULL_ARMOUR);
  tankSetDeathWait(value, 0);
  tankSetOnBoat(value, FALSE);
  tankSetSpeed(value, speed);
  tankClearResidualSpeed(value);
  gs->inStartFind = FALSE;
}

static int whp_hit(GameSim *gs, TURNTYPE angle) {
  WORLD x, y;
  tankGetWorld(&gs->tanks[0], &x, &y);
  UT_ASSERT_MSG(tankIsTankHit(gs, &gs->tanks[0], x, y, angle, 1, DMG_NO_PILL) == TH_HIT,
                "the hit at brad %d did not land", (int)angle);
  return 0;
}

/* One case: the engine from (wx, wy) on heading `dir` at `speed` with
 * button tb, hits at the given engine ticks (0 = before tick 1) and
 * angles; the c-sim with the same, keys (turn 0, accel). Compares every
 * tick. */
static int whp_case(const char *name, int building_dx, WORLD wx, WORLD wy,
                    TURNTYPE dir, int speed, tankButton tb, int accel,
                    int nhits, const int *hit_tick, const TURNTYPE *hit_ang) {
  ServerSim *ss = ut_make_running_sim("P0");
  GameSim *gs;
  BrainWorldSim *ws;
  int32_t ex[WHP_TICKS], ey[WHP_TICKS], cx[WHP_TICKS], cy[WHP_TICKS];
  int t, k, n;

  UT_ASSERT_MSG(ss != NULL, "ut_make_running_sim returned NULL");
  gs = serverSimGetGameSim(ss);
  UT_ASSERT_MSG(gs != NULL && gs->tanks[0] != NULL, "no slot-0 tank");
  gs->rules.tank_slide_mac = 0;
  whp_ground(gs, building_dx);
  whp_place(gs, wx, wy, dir, speed);

  /* The engine. */
  for (t = 0; t < WHP_TICKS; t++) {
    WORLD x, y;
    for (k = 0; k < nhits; k++) {
      if (hit_tick[k] == t && whp_hit(gs, hit_ang[k]) != 0) return 1;
    }
    tankUpdate(gs, &gs->tanks[0], tb, FALSE, TRUE);
    tankGetWorld(&gs->tanks[0], &x, &y);
    ex[t] = (int32_t)x;
    ey[t] = (int32_t)y;
  }

  /* The c-sim: the same tank (BrainInfo speed is WU/tick * 4). */
  wsim_init_tables();
  ws = brainWorldSimCreate();
  UT_ASSERT_MSG(ws != NULL, "brainWorldSimCreate returned NULL");
  brainWorldSimClear(ws);
  brainWorldSimSetMap(ws, whp_map);
  brainWorldSimAddTank(ws, (int)wx, (int)wy, (int)dir, speed * 4, 1, 0, TANK_FULL_ARMOUR);
  brainWorldSimSetRealSpeed(ws, 1, 0.0f, 0.0f, 0);
  brainWorldSimSetRealTurn(ws, 1, NULL, 100);
  brainWorldSimSetEnginePush(ws, 1, 0, 0);
  brainWorldSimSetHoldKeys(ws, 1, 0, accel, 0.0f);
  for (k = 0; k < nhits; k++) brainWorldSimAddPush(ws, hit_tick[k], (float)hit_ang[k]);
  brainWorldSimRun(ws, WHP_TICKS);
  n = brainWorldSimOurTrack(ws, WHP_TICKS, cx, cy);
  brainWorldSimDestroy(ws);
  serverSimDestroy(ss);

  UT_ASSERT_MSG(n == WHP_TICKS, "%s: the c-sim track has %d ticks, not %d",
                name, n, WHP_TICKS);
  for (t = 0; t < WHP_TICKS; t++) {
    UT_ASSERT_MSG(ex[t] == cx[t] && ey[t] == cy[t],
                  "%s: tick %d the engine has (%d,%d), the c-sim (%d,%d)",
                  name, t + 1, (int)ex[t], (int)ey[t], (int)cx[t], (int)cy[t]);
  }
  /* The tank moved: the case tests something. */
  UT_ASSERT_MSG(ex[WHP_TICKS - 1] != (int32_t)wx || ey[WHP_TICKS - 1] != (int32_t)wy,
                "%s: the tank did not move", name);
  return 0;
}

#define WHP_C(v) ((WORLD)(((v) << 8) + 128))

int run_wsim_hold_push_still(void) {
  const int tk[] = { 0 };
  const TURNTYPE an[] = { 37 };
  return whp_case("still", 0, WHP_C(WHP_MX), WHP_C(WHP_MY), TANK_EAST, 0, TNONE, 0,
                  1, tk, an);
}

int run_wsim_hold_push_driving(void) {
  const int tk[] = { 3 };
  const TURNTYPE an[] = { 0 };    /* the shell flies north: pushes north */
  return whp_case("driving", 0, WHP_C(WHP_MX - 3), WHP_C(WHP_MY), TANK_EAST, 8, TACCEL, 1,
                  1, tk, an);
}

int run_wsim_hold_push_brake(void) {
  const int tk[] = { 1 };
  const TURNTYPE an[] = { 128 };  /* flies south, from behind */
  return whp_case("brake", 0, WHP_C(WHP_MX), WHP_C(WHP_MY - 3), 128, 16, TDECEL, -1,
                  1, tk, an);
}

int run_wsim_hold_push_building(void) {
  const int tk[] = { 0 };
  const TURNTYPE an[] = { TANK_EAST };
  /* 40 WU west of the nudge's stop: the building is the next square east. */
  return whp_case("building", 1, (WORLD)(WHP_C(WHP_MX) + 128 - 112 - 40), WHP_C(WHP_MY),
                  TANK_NORTH, 0, TNONE, 0, 1, tk, an);
}

int run_wsim_hold_push_two_hits(void) {
  const int tk[] = { 0, 4 };
  const TURNTYPE an[] = { 0, 192 };
  return whp_case("two_hits", 0, WHP_C(WHP_MX), WHP_C(WHP_MY), TANK_EAST, 0, TNONE, 0,
                  2, tk, an);
}
