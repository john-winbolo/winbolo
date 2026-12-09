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
 * Ground heights and the height rules over the real transport.
 *
 *   height_round_change_udp - one client stays connected to a lobby server
 *     through three rounds: a map with hills and the Height Rules mod, then a
 *     flat map with no mod, then the hills and the mod again. In each round
 *     the client must hold the server's heights byte for byte and run the
 *     server's three height rules: none of either in the flat round.
 *   height_round_change_udp_lossy - the same over a path that delays,
 *     reorders and drops packets.
 *   height_hill_prediction_udp - a client 80ms each way from the server
 *     drives up a steep hill, into the cliff at the top of it and round
 *     along the cliff, under harsh height rules. Slope speed and the blocked
 *     step are both worked out by the client for its own tank, so no
 *     snapshot may move the tank off where the client predicted it.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "types.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"  /* serverSimReturnToLobby, ReloadCompressedInMemory */
#include "client_sim.h"
#include "client_net.h"
#include "client_sim_internal.h"   /* clientState.hasPredictedTank */
#include "client_connect_state.h"
#include "everard_map.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "starts.h"
#include "pillbox.h"
#include "tank.h"
#include "client_enums.h"          /* tankButton */
#include "input_packet.h"
#include "threads.h"
#include "scenario_host.h"
#include "loopback_harness.h"
#include "test_harness.h"

#define HN_CONNECT_MAX 2000
#define HN_MAP_MAX     4000
#define HN_START_MAX   3000

static bool hnConnected(LoopbackHarness *h, void *user) {
    (void) user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

/* The client holds the heights the server does. user is the server's array. */
static bool hnHeightsAgree(LoopbackHarness *h, void *user) {
    const uint8_t *mine;

    if (clientSimGetConnectState(h->cs) != CLIENT_CONNECT_CONNECTED ||
        !clientSimIsMapDownloadComplete(h->cs)) {
        return false;
    }
    mine = clientSimGetMapHeights(h->cs);
    return mine != NULL && memcmp(mine, user, SERVER_SIM_HEIGHT_BYTES) == 0;
}

/* The round is running and the client has had its first snapshot of it,
 * which is what gives it a tank to predict. */
static bool hnRoundRunning(LoopbackHarness *h, void *user) {
    (void) user;
    return serverSimGetState(h->sim) == serverStateRunning &&
           clientSimGetNetStatus(h->cs) == netRunning &&
           h->cs->clientState.hasPredictedTank;
}

/* Plays one round and checks what the client holds once its tank is on the
 * map. hillyPath NULL is the flat round. Returns 0, or 1 having printed why. */
static int hnRound(LoopbackHarness *h, const char *tag, const char *hillyPath,
                   const char *modDir) {
    static BYTE   serverHeights[SERVER_SIM_HEIGHT_BYTES];
    BYTE          emap[6000] = E_MAP;
    ScenarioHost *mod = NULL;
    char          err[512];
    bool          loaded;
    bool          wantHills = (hillyPath != NULL);
    int           wantSlope = wantHills ? 10 : 0;
    int           wantStep = wantHills ? 6 : 0;
    int           failed = 0;

    threadsWaitForMutex();
    if (wantHills) {
        loaded = serverSimReloadMap(h->sim, hillyPath);
        if (loaded) serverSimCommitPreview(h->sim);
    } else {
        loaded = serverSimReloadCompressedInMemory(h->sim, emap, E_MAP_LEN,
                                                   "Everard Island");
    }
    if (loaded && wantHills) {
        err[0] = '\0';
        mod = scenarioHostAttachMod(h->sim, modDir, "HeightRules.scenario.lua",
                                    err, sizeof(err));
    }
    serverSimCopyMapHeights(h->sim, serverHeights, sizeof(serverHeights));
    threadsReleaseMutex();
    if (!loaded) {
        fprintf(stderr, "  %s: the map did not load\n", tag);
        return 1;
    }
    if (wantHills && mod == NULL) {
        fprintf(stderr, "  %s: the Height Rules mod was refused: %s\n", tag, err);
        return 1;
    }
    if (serverSimMapHasHeights(h->sim) != wantHills) {
        fprintf(stderr, "  %s: the server %s heights\n", tag,
                wantHills ? "has no" : "kept");
        failed = 1;
    }

    if (!failed &&
        loopbackHarnessPumpUntil(h, HN_MAP_MAX, hnHeightsAgree, serverHeights) < 0) {
        fprintf(stderr, "  %s: the client never held the server's heights "
                "(client has hills: %d)\n", tag,
                (int) clientSimMapHasHeights(h->cs));
        failed = 1;
    }
    if (!failed && !loopbackHarnessTriggerGameStart(h)) {
        fprintf(stderr, "  %s: the round could not be started\n", tag);
        failed = 1;
    }
    if (!failed &&
        loopbackHarnessPumpUntil(h, HN_START_MAX, hnRoundRunning, NULL) < 0) {
        fprintf(stderr, "  %s: the round never started for the client\n", tag);
        failed = 1;
    }
    if (!failed) {
        /* The tank is on the map: this is the first moment a rule could
         * matter to prediction. */
        int  slope = clientSimGetHeightSlopeSpeed(h->cs);
        int  step = clientSimGetHeightStepBlock(h->cs);
        bool sight = clientSimGetHeightSight(h->cs);
        const uint8_t *mine = clientSimGetMapHeights(h->cs);

        fprintf(stderr, "  %s: client slope=%d step=%d sight=%d hills=%d\n", tag,
                slope, step, (int) sight, (int) clientSimMapHasHeights(h->cs));
        if (h->sim->sim.rules.height_slope_speed != wantSlope ||
            h->sim->sim.rules.height_step_block != wantStep ||
            (h->sim->sim.rules.height_sight != 0) != wantHills) {
            fprintf(stderr, "  %s: the server runs slope %d step %d sight %d\n",
                    tag, (int) h->sim->sim.rules.height_slope_speed,
                    (int) h->sim->sim.rules.height_step_block,
                    (int) h->sim->sim.rules.height_sight);
            failed = 1;
        }
        if (slope != wantSlope || step != wantStep || sight != wantHills) {
            fprintf(stderr, "  %s: the client's rules are not the server's "
                    "when its tank appears\n", tag);
            failed = 1;
        }
        if (mine == NULL ||
            memcmp(mine, serverHeights, SERVER_SIM_HEIGHT_BYTES) != 0) {
            fprintf(stderr, "  %s: the client's heights are not the server's\n",
                    tag);
            failed = 1;
        }
    }

    threadsWaitForMutex();
    serverSimReturnToLobby(h->sim);
    scenarioHostDetach(mod);
    threadsReleaseMutex();
    loopbackHarnessPumpUntil(h, 50, NULL, NULL);
    return failed;
}

static int hnRoundChange(const char *impairSpec) {
    LoopbackHarness h;
    const char     *base = SDL_GetBasePath();
    char            hilly[1024];
    char            modDir[512];
    int             failed;

    UT_ASSERT_MSG(base != NULL, "SDL cannot say where the executable is");
    snprintf(modDir, sizeof(modDir), "%s", WB_MODS_FIXTURE_DIR);
    snprintf(hilly, sizeof(hilly), "%s/%s", WB_MAP_FIXTURE_DIR, "hills_small.map");

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "Rounds", /*lobbyMode*/ true,
                                       impairSpec, 0x4E7u),
                  "harness start failed");
    if (loopbackHarnessPumpUntil(&h, HN_CONNECT_MAX, hnConnected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never connected");
    }

    failed = hnRound(&h, "round 1 (hills, mod)", hilly, modDir);
    if (!failed) failed = hnRound(&h, "round 2 (flat, no mod)", NULL, modDir);
    if (!failed) failed = hnRound(&h, "round 3 (hills, mod)", hilly, modDir);

    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(!failed, "a round left the client with the wrong heights or rules");
    return 0;
}

int run_height_round_change_udp(void) {
    return hnRoundChange(NULL);
}

/* The same three rounds with packets late, out of order and lost, where the
 * rules event and the round's first snapshot can arrive in either order. */
int run_height_round_change_udp_lossy(void) {
    return hnRoundChange("delay=40,jitter=30,loss=15");
}

/* ── Driving a hill under delay ──────────────────────────────────────── */

#define HP_SPEC "delay=80"
#define HP_SEED 0x4117u
/* Squares from the start to the foot of the hill, and to the cliff. The ground
 * is level out to HP_FLAT, climbs HP_RISE a square from there, and stands
 * HP_CLIFF above the last climbing square from HP_WALL outwards. */
#define HP_FLAT  2
#define HP_WALL  6
#define HP_RISE  2
#define HP_CLIFF 14
#define HP_ARENA 10   /* Half the side of the grass square, in map squares */
#define HP_SLOPE_RULE 30
#define HP_STEP_RULE  3

typedef struct {
    bool ok;
    BYTE startX, startY;
} HpArena;

static uint32_t hpClientTick;

/* How far (x, y) is from the start, in squares, counting a diagonal as one. */
static int hpRing(const HpArena *a, int x, int y) {
    int dx = x - (int) a->startX;
    int dy = y - (int) a->startY;

    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    return dx > dy ? dx : dy;
}

/* A square of grass round one start, with a hill rising away from the start
 * on every side and a cliff round the top of it. No pillbox is left to shoot
 * at the tank and every slot is sent to that start. */
static void hpBuildArena(LoopbackHarness *h, void *user) {
    HpArena *a = (HpArena *) user;
    GameSim *gs = &h->sim->sim;
    BYTE     n = startsGetNumStarts(&gs->ss);
    BYTE     i;
    int      x, y;

    a->ok = false;
    for (i = 1; i <= n; i++) {
        start s;

        memset(&s, 0, sizeof(s));
        startsGetStartStruct(&gs->ss, &s, i);
        if ((int) s.x - HP_ARENA < 20 || (int) s.x + HP_ARENA > 235 ||
            (int) s.y - HP_ARENA < 20 || (int) s.y + HP_ARENA > 235) {
            continue;
        }
        a->startX = s.x;
        a->startY = s.y;
        a->ok = true;
        break;
    }
    if (!a->ok) {
        return;
    }
    for (x = 0; x < MAX_TANKS; x++) {
        gs->scenarioStartIdx[x] = (BYTE) (i - 1);
    }
    for (x = (int) a->startX - HP_ARENA; x <= (int) a->startX + HP_ARENA; x++) {
        for (y = (int) a->startY - HP_ARENA; y <= (int) a->startY + HP_ARENA; y++) {
            int ring = hpRing(a, x, y);
            int height = 0;

            if (ring > HP_FLAT) {
                height = (ring < HP_WALL ? ring - HP_FLAT : HP_WALL - 1 - HP_FLAT) * HP_RISE;
            }
            if (ring >= HP_WALL) {
                height += HP_CLIFF;
            }
            mapSetPos(gs, &gs->mp, (BYTE) x, (BYTE) y, GRASS, FALSE, TRUE);
            mapSetHeight(&gs->mp, (BYTE) x, (BYTE) y, (BYTE) height);
        }
    }
    /* What a joiner is sent is each client's copy of the map, which takes the
     * heights when a map loads; take them again now they have changed. */
    serverSimShadowSeedAll(h->sim);
    gs->pb->numPills = 0;
    gs->rules.height_slope_speed = HP_SLOPE_RULE;
    gs->rules.height_step_block = HP_STEP_RULE;
}

static bool hpHaveTank(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void) user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED &&
           clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE;
}

/* One frame the way a frontend runs it: the keys half then the game half. */
static void hpFeedFrame(LoopbackHarness *h, tankButton tb) {
    int half;

    for (half = 0; half < 2; half++) {
        InputPacket pkt;
        bool isGameTick = (half == 1);

        clientBuildInputPacket(h->cs, &pkt, tb, false, false, false, isGameTick,
                               clientSimGetMyPlayerNum(h->cs), hpClientTick);
        if (isGameTick) {
            clientSimGameTick(h->cs, &pkt, false);
        } else {
            clientSimKeysTick(h->cs, &pkt);
        }
        clientSimNetSendInput(h->cs, &pkt);
        hpClientTick++;
    }
}

int run_height_hill_prediction_udp(void) {
    /* What the tank is told to do, in frames: up the hill and into the cliff,
     * round along the cliff both ways, back down and up again. */
    static const struct { tankButton tb; int frames; } plan[] = {
        { TACCEL, 300 }, { TRIGHTACCEL, 200 }, { TACCEL, 200 },
        { TLEFTACCEL, 260 }, { TACCEL, 200 }, { TDECEL, 60 },
        { TRIGHT, 40 }, { TACCEL, 300 }, { TNONE, 80 },
    };
    LoopbackHarness h;
    HpArena  a;
    uint32_t before, after;
    WORLD    predX = 0, predY = 0, postX = 0, postY = 0;
    int      farthest = 0;
    size_t   step;
    int      i;
    BYTE     slot;

    memset(&h, 0, sizeof(h));
    memset(&a, 0, sizeof(a));
    hpClientTick = 1;
    if (!loopbackHarnessStartPrepared(&h, "Climber", false, HP_SPEC, HP_SEED,
                                      hpBuildArena, &a) || !a.ok) {
        loopbackHarnessStop(&h);
        UT_FAIL("the harness did not start, or no start had room for the hill");
    }
    loopbackHarnessUseVirtualClock(&h, true);
    if (loopbackHarnessPumpUntil(&h, 4000, hpHaveTank, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never got a tank");
    }
    slot = clientSimGetMyPlayerNum(h.cs);
    if (slot >= MAX_TANKS || h.sim->sim.tanks[slot] == NULL) {
        loopbackHarnessStop(&h);
        UT_FAIL("no tank for the joined slot");
    }
    /* A tank comes up on water beside its start, which the grass has pushed
     * out of the arena; put it on the start itself, on land, facing east. */
    threadsWaitForMutex();
    tankSetWorld(&h.sim->sim, &h.sim->sim.tanks[slot],
                 (WORLD) (((int) a.startX << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE),
                 (WORLD) (((int) a.startY << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE),
                 (TURNTYPE) BRADIANS_EAST, false);
    tankSetOnBoat(&h.sim->sim.tanks[slot], FALSE);
    threadsReleaseMutex();
    for (i = 0; i < 600; i++) {
        hpFeedFrame(&h, TNONE);
        loopbackHarnessPump(&h);
        if (h.cs->projectionPingMs != 0 && h.sim->lastProcessedInput[slot] > 0) {
            break;
        }
    }
    for (i = 0; i < 80; i++) {
        hpFeedFrame(&h, TNONE);
        loopbackHarnessPump(&h);
    }
    if (clientSimGetHeightSlopeSpeed(h.cs) != HP_SLOPE_RULE ||
        clientSimGetHeightStepBlock(h.cs) != HP_STEP_RULE ||
        clientSimGetMapHeight(h.cs, (BYTE) (a.startX + HP_WALL), a.startY) !=
            (HP_WALL - 1 - HP_FLAT) * HP_RISE + HP_CLIFF) {
        int slope = clientSimGetHeightSlopeSpeed(h.cs);
        int stepRule = clientSimGetHeightStepBlock(h.cs);
        int wall = (int) clientSimGetMapHeight(h.cs, (BYTE) (a.startX + HP_WALL), a.startY);
        int srvSlope = (int) h.sim->sim.rules.height_slope_speed;

        loopbackHarnessStop(&h);
        UT_FAIL("the client joined with slope %d, step %d and a cliff of %d; "
                "the server runs slope %d", slope, stepRule, wall, srvSlope);
    }

    before = clientSimGetPredictionCorrections(h.cs, NULL, NULL, NULL, NULL);
    for (step = 0; step < sizeof(plan) / sizeof(plan[0]); step++) {
        for (i = 0; i < plan[step].frames; i++) {
            BYTE mx = 0, my = 0;
            int  ring;

            hpFeedFrame(&h, plan[step].tb);
            loopbackHarnessPump(&h);
            if (clientSimGetMyTankMapPos(h.cs, &mx, &my) == TRUE) {
                ring = hpRing(&a, (int) mx, (int) my);
                if (ring > farthest) farthest = ring;
            }
        }
    }
    after = clientSimGetPredictionCorrections(h.cs, &predX, &predY, &postX, &postY);
    fprintf(stderr, "  hill: the tank got %d square(s) from the start, %u "
            "correction(s)\n", farthest, (unsigned) (after - before));

    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(farthest == HP_WALL - 1,
                  "the tank got %d squares from the start; the top of the hill "
                  "is %d away and the cliff stands at %d", farthest,
                  HP_WALL - 1, HP_WALL);
    UT_ASSERT_MSG(after == before,
                  "%u snapshot(s) moved the tank off its predicted position; "
                  "the last from (%u,%u) to (%u,%u)",
                  (unsigned) (after - before), (unsigned) predX,
                  (unsigned) predY, (unsigned) postX, (unsigned) postY);
    return 0;
}
