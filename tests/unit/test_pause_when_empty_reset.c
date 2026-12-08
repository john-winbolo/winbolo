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
 * -autoclose and -maprotate with a bot on the server. Bots do not count as
 * players for either:
 *
 *  - autoclose_bots_quits_when_last_human_leaves: no -pausewhenempty. The
 *    server quits on the frame after the last human player leaves, with the
 *    bot still playing.
 *  - autoclose_bots_only_never_quits: no -pausewhenempty, and no human
 *    player ever joins. The bot plays on and the server stays up.
 *  - pause_when_empty_autoclose_waits: with -pausewhenempty the server runs
 *    on for the empty time and quits when it is up, not before.
 *  - pause_when_empty_autoclose_rejoin_cancels: a human player who joins in
 *    the empty time keeps the server up past the end of that time; when
 *    they leave again, the whole empty time is counted again.
 *  - pause_when_empty_autoclose_noemptyreset_quits: with -noemptyreset too,
 *    -autoclose still quits when the time is up rather than pausing.
 *  - pause_when_empty_maprotate_autoclose_rotates: -maprotate with
 *    -autoclose starts a new game on another map when the time is up, and
 *    does not quit.
 *  - pause_when_empty_maprotate_noemptyreset_pauses: -maprotate with
 *    -noemptyreset does not rotate when the time is up. The game is paused
 *    where it stands, on the same map, and a human player joining resumes
 *    it.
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

/* The server options a test starts with. */
typedef struct {
    const char *mapDir;         /* -mapdir with -maprotate, or NULL */
    bool        pauseWhenEmpty; /* -pausewhenempty */
    bool        newGame;        /* false for -noemptyreset */
    bool        autoClose;      /* -autoclose */
} PweOptions;

/* A no-lobby server with the empty time at one minute, started the way
 * servermain starts one (skipLobby), with no network, and a bot added after
 * the start as -bots adds them. Returns NULL on any failure. */
static ServerSim *pweStartWith(const PweOptions *opt) {
    BYTE emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim *sim;
    const char *mapDir = opt->mapDir;

    if (!threadsCreate(TRUE)) {
        return NULL;
    }
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    if (sim == NULL) {
        return NULL;
    }
    serverSimSetPauseWhenEmpty(sim, opt->pauseWhenEmpty);
    serverSimSetPauseWhenEmptyNewGame(sim, opt->newGame);
    serverSimSetEmptyResetMinutes(sim, 1);
    serverSimSetAutoCloseOnEmpty(sim, opt->autoClose);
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

/* -pausewhenempty with a new game when the empty time is up. mapDir, when
 * not NULL, is a -mapdir for -maprotate. */
static ServerSim *pweStart(const char *mapDir) {
    PweOptions opt = { mapDir, true, true, false };
    return pweStartWith(&opt);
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

/* -- -autoclose and -maprotate with a bot on the server ------------------ */

/* True when the server has entered the game over that shuts it down. */
static bool pweQuit(ServerSim *sim) {
    return serverSimIsTerminalGameOver(sim);
}

/* Without -pausewhenempty the game starts at once with the bot playing. A
 * human joins, plays, and leaves; -autoclose quits the server on the next
 * frame, though the bot is still connected. */
int run_autoclose_bots_quits_when_last_human_leaves(void) {
    PweOptions opt = { NULL, false, true, true };
    ServerSim *sim = pweStartWith(&opt);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    pweFrames(sim, 10);
    bool ranAlone = !serverSimIsGamePaused(sim) && serverSimGetTick(sim) > 0 &&
                    !pweQuit(sim);
    serverSimAddPlayer(sim, PWE_HUMAN, "Human", false);
    pweFrames(sim, 100);
    bool upWithHuman = !pweQuit(sim) &&
                       serverSimGetState(sim) == serverStateRunning;
    serverSimRemovePlayer(sim, PWE_HUMAN);
    bool botStays = serverSimIsPlayerConnected(sim, PWE_BOT) &&
                    serverSimGetNumHumans(sim) == 0;
    pweFrames(sim, 1);
    bool quit = pweQuit(sim);
    pweStop(sim);

    UT_ASSERT_MSG(ranAlone, "without -pausewhenempty the bot must play from "
                  "the start and the server must stay up");
    UT_ASSERT_MSG(upWithHuman, "the server must stay up with a human in it");
    UT_ASSERT_MSG(botStays, "setup: the bot must stay when the human leaves");
    UT_ASSERT_MSG(quit, "-autoclose must quit the server on the frame after "
                  "the last human player leaves, with the bot still on it");
    return 0;
}

/* Without -pausewhenempty, a server that only ever had a bot never quits for
 * being empty: nobody has left it. */
int run_autoclose_bots_only_never_quits(void) {
    PweOptions opt = { NULL, false, true, true };
    ServerSim *sim = pweStartWith(&opt);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    pweFrames(sim, PWE_EMPTY_FRAMES + 100);
    bool quit = pweQuit(sim);
    ServerState st = serverSimGetState(sim);
    uint32_t tick = serverSimGetTick(sim);
    pweStop(sim);

    UT_ASSERT_MSG(!quit && st == serverStateRunning,
                  "a server with only a bot on it must not quit (state %d)",
                  (int)st);
    UT_ASSERT_MSG(tick > 0, "the bot's game must run");
    return 0;
}

/* With -pausewhenempty, -autoclose waits for the empty time: the game runs
 * on with the bot to one frame before the end, and the server quits on the
 * last frame. */
int run_pause_when_empty_autoclose_waits(void) {
    char why[192] = "";
    PweOptions opt = { NULL, true, true, true };
    ServerSim *sim = pweStartWith(&opt);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    if (!pweWaitThenPlay(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    serverSimRemovePlayer(sim, PWE_HUMAN);
    pweFrames(sim, 1);
    bool quitAtOnce = pweQuit(sim);
    pweFrames(sim, PWE_EMPTY_FRAMES - 2);
    bool quitEarly = pweQuit(sim);
    bool running = serverSimGetState(sim) == serverStateRunning &&
                   !serverSimIsGamePaused(sim);
    pweFrames(sim, 1);
    bool quit = pweQuit(sim);
    pweStop(sim);

    UT_ASSERT_MSG(!quitAtOnce, "with -pausewhenempty, -autoclose must not "
                  "quit as soon as the last human player leaves");
    UT_ASSERT_MSG(!quitEarly && running, "the game must run on with the bot "
                  "until the empty time is up");
    UT_ASSERT_MSG(quit, "-autoclose must quit the server when the empty time "
                  "is up");
    return 0;
}

/* A human who joins in the empty time keeps the server up past the end of
 * the first count. When they leave again, the empty time starts again. */
int run_pause_when_empty_autoclose_rejoin_cancels(void) {
    char why[192] = "";
    PweOptions opt = { NULL, true, true, true };
    ServerSim *sim = pweStartWith(&opt);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    if (!pweWaitThenPlay(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    serverSimRemovePlayer(sim, PWE_HUMAN);
    pweFrames(sim, PWE_EMPTY_FRAMES / 2);
    uint32_t tickRejoin = serverSimGetTick(sim);
    serverSimAddPlayer(sim, PWE_HUMAN, "Human", false);
    /* Past the end of the first count, with the human in the game. */
    pweFrames(sim, PWE_EMPTY_FRAMES);
    bool upWithHuman = !pweQuit(sim) &&
                       serverSimGetState(sim) == serverStateRunning &&
                       serverSimGetTick(sim) > tickRejoin;
    /* They leave again: the whole empty time is counted again. */
    serverSimRemovePlayer(sim, PWE_HUMAN);
    pweFrames(sim, PWE_EMPTY_FRAMES - 1);
    bool quitEarly = pweQuit(sim);
    pweFrames(sim, 1);
    bool quit = pweQuit(sim);
    pweStop(sim);

    UT_ASSERT_MSG(upWithHuman, "a human rejoining in the empty time must "
                  "keep the server up and the same game running");
    UT_ASSERT_MSG(!quitEarly, "the empty time must start again when the "
                  "human leaves again");
    UT_ASSERT_MSG(quit, "-autoclose must quit when the second empty time is "
                  "up");
    return 0;
}

/* -noemptyreset with -autoclose: the server quits when the empty time is up,
 * rather than pausing the game with nobody to resume it. */
int run_pause_when_empty_autoclose_noemptyreset_quits(void) {
    char why[192] = "";
    PweOptions opt = { NULL, true, false, true };
    ServerSim *sim = pweStartWith(&opt);
    if (sim == NULL) {
        pweStop(NULL);
        UT_FAIL("the server could not be started");
    }
    if (!pweWaitThenPlay(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    uint32_t tickLeft = pweLeaveAndRunOn(sim, why, sizeof(why));
    bool quitEarly = pweQuit(sim);
    pweFrames(sim, 1);
    bool quit = pweQuit(sim);
    bool pausedForEmpty = serverSimIsPausedForEmpty(sim);
    pweStop(sim);

    UT_ASSERT_MSG(tickLeft != 0, "%s", why);
    UT_ASSERT_MSG(!quitEarly, "the server must not quit before the empty time "
                  "is up");
    UT_ASSERT_MSG(quit && !pausedForEmpty, "with -noemptyreset, -autoclose "
                  "must quit when the empty time is up, not pause the game "
                  "(quit %d, paused for empty %d)", (int)quit,
                  (int)pausedForEmpty);
    return 0;
}

/* -maprotate with -autoclose and a bot: the empty time runs, then a new game
 * starts on another map and waits. The server does not quit. */
int run_pause_when_empty_maprotate_autoclose_rotates(void) {
    char why[192] = "";
    char mapDir[512];
    UT_ASSERT_MSG(pweMakeMapDir(mapDir, sizeof(mapDir)),
                  "the map directory could not be made");
    PweOptions opt = { mapDir, true, true, true };
    ServerSim *sim = pweStartWith(&opt);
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
    bool sameMapInTime = strcmp(serverSimGetMapName(sim), firstMap) == 0;
    if (!pweNewGameWaits(sim, why, sizeof(why))) {
        pweStop(sim);
        UT_FAIL("%s", why);
    }
    char newMap[64];
    SDL_strlcpy(newMap, serverSimGetMapName(sim), sizeof(newMap));
    bool quit = serverSimGetState(sim) == serverStateGameOver;
    pweStop(sim);

    UT_ASSERT_MSG(sameMapInTime, "the map must not change before the empty "
                  "time is up");
    UT_ASSERT_MSG(!quit, "-maprotate must not quit the server");
    UT_ASSERT_MSG(strcmp(newMap, firstMap) != 0,
                  "the new game must be on another map (was \"%s\", is \"%s\")",
                  firstMap, newMap);
    return 0;
}

/* -maprotate with -noemptyreset and a bot: when the empty time is up there
 * is no rotation. The game is paused where it stands, on the same map, and a
 * human player joining resumes the same game. */
int run_pause_when_empty_maprotate_noemptyreset_pauses(void) {
    char why[192] = "";
    char mapDir[512];
    UT_ASSERT_MSG(pweMakeMapDir(mapDir, sizeof(mapDir)),
                  "the map directory could not be made");
    PweOptions opt = { mapDir, true, false, false };
    ServerSim *sim = pweStartWith(&opt);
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
    /* The last frame of the empty time, and some more. */
    pweFrames(sim, 50);
    bool sameMap = strcmp(serverSimGetMapName(sim), firstMap) == 0;
    bool paused = serverSimGetState(sim) == serverStateRunning &&
                  serverSimIsGamePaused(sim) && serverSimIsPausedForEmpty(sim);
    uint32_t tickPaused = serverSimGetTick(sim);
    serverSimAddPlayer(sim, PWE_HUMAN, "Human", false);
    pweFrames(sim, 10);
    bool resumed = !serverSimIsGamePaused(sim) &&
                   serverSimGetTick(sim) > tickPaused &&
                   strcmp(serverSimGetMapName(sim), firstMap) == 0;
    pweStop(sim);

    UT_ASSERT_MSG(sameMap, "with -noemptyreset, -maprotate must not change "
                  "the map for an empty server");
    UT_ASSERT_MSG(paused && tickPaused >= tickLeft, "the game must be paused "
                  "where it stands when the empty time is up (paused %d, tick "
                  "%u, left at %u)", (int)paused, (unsigned)tickPaused,
                  (unsigned)tickLeft);
    UT_ASSERT_MSG(resumed, "a human joining must resume the same game on the "
                  "same map");
    return 0;
}
