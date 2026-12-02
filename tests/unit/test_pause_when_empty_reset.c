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

/* -pausewhenempty on a no-lobby server, through serverInstanceTick: the
 * empty time after the last human player leaves ends in a new game, which
 * waits for the next human player.
 *
 *  - pause_when_empty_new_game: no -maprotate. The new game is the same
 *    map loaded again: the tick is 0, a square changed in the first game is
 *    back to its starting terrain, and the bot is still in the game with a
 *    tank and a fresh brain. A human joining starts it.
 *  - pause_when_empty_new_game_maprotate: -maprotate with a map directory
 *    of two maps. The new game is on a map from the directory, not the one
 *    the first game was played on, and it waits.
 *
 * Single threaded, with no network: the test runs serverInstanceTick itself
 * with acceptRemoteClients off, and a human player is a slot added with
 * serverSimAddPlayer. The bot runs the fixture brain from test_stubs.c. The
 * sim-level rules of the count are in test_sim_pause.c. */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "bot_manager.h"            /* botManagerIsBot */
#include "server_sim.h"
#include "server_sim_internal.h"    /* sim->sim.tanks */
#include "server_sim_lifecycle.h"
#include "server_lifecycle.h"       /* serverInstanceStartup / Tick / Shutdown */
#include "threads.h"
#include "everard_map.h"
#include "test_harness.h"

/* Frames of the empty time with -emptyresetmins 1: 50 frames a second. */
#define PWE_EMPTY_FRAMES (60u * 50u)
#define PWE_BOT   2
#define PWE_HUMAN 1

static void pweFrames(ServerSim *sim, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        serverInstanceTick(sim);
    }
}

/* A no-lobby server with -pausewhenempty and the empty time at one minute,
 * started the way servermain starts one (skipLobby), with no network, and a
 * bot added after the start as -bots adds them. mapDir, when not NULL, is a
 * -mapdir for -maprotate. Returns NULL on any failure. */
static ServerSim *pweStart(const char *mapDir) {
    BYTE emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim *sim;

    if (!threadsCreate(TRUE)) {
        return NULL;
    }
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    if (sim == NULL) {
        return NULL;
    }
    serverSimSetPauseWhenEmpty(sim, true);
    serverSimSetPauseWhenEmptyNewGame(sim, true);
    serverSimSetEmptyResetMinutes(sim, 1);
    if (mapDir != NULL) {
        serverSimSetMapRotate(sim, true);
        if (!serverSimMapDirBuild(sim, mapDir)) {
            serverSimDestroy(sim);
            return NULL;
        }
    }
    memset(&cfg, 0, sizeof(cfg));
    cfg.udpPort             = 0;
    cfg.bindAddr            = "";
    cfg.password            = "";
    cfg.maxPlayers          = MAX_TANKS;
    cfg.acceptRemoteClients = false;
    cfg.compTanks           = aiNone;
    cfg.trackerAddr         = "";
    cfg.skipLobby           = true;
    cfg.botAiType           = (BYTE)aiNone;
    if (!serverInstanceStartup(sim, &cfg)) {
        serverSimDestroy(sim);
        return NULL;
    }
    ut_brain_stub_arm(true);
    ut_brain_stub_tick_ok(true);
    if (!serverSimCreateBot(sim, PWE_BOT, "brains/GoalHunter/init.lua", "BotA",
                            aiNone, gameOpen, false, 0, NULL)) {
        serverInstanceShutdown(sim);
        serverSimDestroy(sim);
        return NULL;
    }
    return sim;
}

static void pweStop(ServerSim *sim) {
    if (sim != NULL) {
        serverInstanceShutdown(sim);
        serverSimDestroy(sim);
    }
    ut_brain_stub_tick_ok(false);
    ut_brain_stub_arm(false);
    threadsDestroy();
}

/* The first forest square inside the mine edge. */
static bool pweFindForest(ServerSim *sim, BYTE *outX, BYTE *outY) {
    GameSim *gs = serverSimGetGameSim(sim);
    for (int x = MAP_MINE_EDGE_LEFT + 1; x < MAP_MINE_EDGE_RIGHT; x++) {
        for (int y = MAP_MINE_EDGE_TOP + 1; y < MAP_MINE_EDGE_BOTTOM; y++) {
            if (mapGetPos(&gs->mp, (BYTE)x, (BYTE)y) == FOREST) {
                *outX = (BYTE)x;
                *outY = (BYTE)y;
                return true;
            }
        }
    }
    return false;
}

/* The server waits; a human joins and plays 100 frames. Returns false with
 * why filled when a step fails. */
static bool pweWaitThenPlay(ServerSim *sim, char *why, size_t whyLen) {
    pweFrames(sim, 10);
    if (!serverSimIsPausedForEmpty(sim) || serverSimGetTick(sim) != 0) {
        snprintf(why, whyLen, "the server must wait at tick 0 before a human "
                 "joins (waiting %d, tick %u)", (int)serverSimIsPausedForEmpty(sim),
                 (unsigned)serverSimGetTick(sim));
        return false;
    }
    serverSimAddPlayer(sim, PWE_HUMAN, "Human", false);
    pweFrames(sim, 100);
    if (serverSimIsGamePaused(sim) || serverSimGetTick(sim) == 0) {
        snprintf(why, whyLen, "the game must run with a human in it");
        return false;
    }
    return true;
}

/* The human leaves and the game runs on for one frame short of the empty
 * time. Returns the game tick at that point, or 0 with why filled when a
 * step fails. */
static uint32_t pweLeaveAndRunOn(ServerSim *sim, char *why, size_t whyLen) {
    serverSimRemovePlayer(sim, PWE_HUMAN);
    pweFrames(sim, PWE_EMPTY_FRAMES - 1);
    if (serverSimIsGamePaused(sim) || serverSimGetTick(sim) == 0) {
        snprintf(why, whyLen, "the game must run on for the empty time "
                 "(paused %d, tick %u)", (int)serverSimIsGamePaused(sim),
                 (unsigned)serverSimGetTick(sim));
        return 0;
    }
    return serverSimGetTick(sim);
}

/* After the last frame of the empty time a new game is at tick 0, and the
 * next frame makes it wait. A human joining then starts it. Returns false
 * with why filled when a step fails. */
static bool pweNewGameWaits(ServerSim *sim, char *why, size_t whyLen) {
    pweFrames(sim, 1);
    if (serverSimGetState(sim) != serverStateRunning || serverSimGetTick(sim) != 0) {
        snprintf(why, whyLen, "the empty time must end in a new game at tick 0 "
                 "(state %d, tick %u)", (int)serverSimGetState(sim),
                 (unsigned)serverSimGetTick(sim));
        return false;
    }
    pweFrames(sim, 50);
    if (!serverSimIsGamePaused(sim) || !serverSimIsPausedForEmpty(sim) ||
        serverSimGetTick(sim) != 0) {
        snprintf(why, whyLen, "the new game must wait for a human at tick 0 "
                 "(paused %d, waiting %d, tick %u)", (int)serverSimIsGamePaused(sim),
                 (int)serverSimIsPausedForEmpty(sim), (unsigned)serverSimGetTick(sim));
        return false;
    }
    return true;
}

static bool pweHumanStartsGame(ServerSim *sim, char *why, size_t whyLen) {
    serverSimAddPlayer(sim, PWE_HUMAN, "Human", false);
    pweFrames(sim, 1);
    if (serverSimIsGamePaused(sim) || serverSimIsPausedForEmpty(sim)) {
        snprintf(why, whyLen, "a human joining must start the new game");
        return false;
    }
    pweFrames(sim, 10);
    if (serverSimGetTick(sim) == 0) {
        snprintf(why, whyLen, "the new game's clock must move once a human joins");
        return false;
    }
    return true;
}

/* Without -maprotate the new game is the same map at its start. */
int run_pause_when_empty_new_game(void) {
    char why[192] = "";
    BYTE fx = 0, fy = 0;
    ServerSim *sim = pweStart(NULL);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    if (!pweFindForest(sim, &fx, &fy)) {
        pweStop(sim);
        UT_FAIL("no forest square on the map");
    }
    GameSim *gs = serverSimGetGameSim(sim);
    BYTE startTerrain = mapGetPos(&gs->mp, fx, fy);
    int brainsBefore = ut_brain_stub_creates(PWE_BOT);

    if (!pweWaitThenPlay(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    /* The first game changes the square while the human plays. */
    mapSetPos(gs, &gs->mp, fx, fy, GRASS, FALSE, FALSE);
    pweFrames(sim, 5);
    if (mapGetPos(&gs->mp, fx, fy) != GRASS) {
        pweStop(sim);
        UT_FAIL("the square was not changed in the first game");
    }
    uint32_t tickLeft = pweLeaveAndRunOn(sim, why, sizeof(why));
    if (tickLeft == 0) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    if (!pweNewGameWaits(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }

    gs = serverSimGetGameSim(sim);
    BYTE nowTerrain = mapGetPos(&gs->mp, fx, fy);
    bool botIn   = botManagerIsBot(sim, PWE_BOT) &&
                   serverSimIsPlayerConnected(sim, PWE_BOT);
    bool botTank = sim->sim.tanks[PWE_BOT] != NULL;
    int brainsAfter = ut_brain_stub_creates(PWE_BOT);
    bool started = pweHumanStartsGame(sim, why, sizeof(why));
    pweStop(sim);

    UT_ASSERT_MSG(nowTerrain == startTerrain,
                  "the square at (%u,%u) must be back to its starting terrain "
                  "%u in the new game (is %u)", (unsigned)fx, (unsigned)fy,
                  (unsigned)startTerrain, (unsigned)nowTerrain);
    UT_ASSERT_MSG(botIn, "the bot must still be in the new game");
    UT_ASSERT_MSG(botTank, "the bot must have a tank in the new game");
    UT_ASSERT_MSG(brainsAfter == brainsBefore + 1,
                  "the bot must have a fresh brain for the new game "
                  "(brains made %d before, %d after)", brainsBefore, brainsAfter);
    UT_ASSERT_MSG(started, "%s", why);
    return 0;
}

/* Two maps copied out of data/maps into this test's scratch directory. */
static bool pweMakeMapDir(char *dir, size_t dirSz) {
    static const char *const kFrom[2] = { "Everard Island.map",
                                          "Gothic Industrial.map" };
    static const char *const kTo[2]   = { "rot_a.map", "rot_b.map" };
    if (!utScratchPath(dir, dirSz, "maps")) {
        return false;
    }
    SDL_CreateDirectory(dir);
    for (int i = 0; i < 2; i++) {
        char from[768], to[768];
        size_t len = 0;
        void *data;
        snprintf(from, sizeof(from), "%s/%s", WB_DATA_MAPS_DIR, kFrom[i]);
        snprintf(to, sizeof(to), "%s/%s", dir, kTo[i]);
        data = SDL_LoadFile(from, &len);
        if (data == NULL) {
            return false;
        }
        bool ok = SDL_SaveFile(to, data, len);
        SDL_free(data);
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* With -maprotate the new game is on a map from the directory, not the map
 * the first game was played on, and it waits. */
int run_pause_when_empty_new_game_maprotate(void) {
    char why[192] = "";
    char mapDir[512];
    UT_ASSERT_MSG(pweMakeMapDir(mapDir, sizeof(mapDir)),
                  "the map directory could not be made");
    ServerSim *sim = pweStart(mapDir);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    char firstMap[64];
    SDL_strlcpy(firstMap, serverSimGetMapName(sim), sizeof(firstMap));

    if (!pweWaitThenPlay(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    uint32_t tickLeft = pweLeaveAndRunOn(sim, why, sizeof(why));
    if (tickLeft == 0) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    if (strcmp(serverSimGetMapName(sim), firstMap) != 0) {
        pweStop(sim);
        UT_FAIL("the map changed before the empty time was up");
    }
    if (!pweNewGameWaits(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    char newMap[64];
    SDL_strlcpy(newMap, serverSimGetMapName(sim), sizeof(newMap));
    bool botTank = botManagerIsBot(sim, PWE_BOT) && sim->sim.tanks[PWE_BOT] != NULL;
    bool started = pweHumanStartsGame(sim, why, sizeof(why));
    pweStop(sim);

    UT_ASSERT_MSG(strcmp(newMap, firstMap) != 0,
                  "the new game must be on another map (was \"%s\", is \"%s\")",
                  firstMap, newMap);
    UT_ASSERT_MSG(strcmp(newMap, "rot_a") == 0 || strcmp(newMap, "rot_b") == 0,
                  "the new game must be on a map from the directory (is \"%s\")",
                  newMap);
    UT_ASSERT_MSG(botTank, "the bot must have a tank in the new game");
    UT_ASSERT_MSG(started, "%s", why);
    return 0;
}
