/*
 * Single-player frame queue and local map repair.
 *
 * Desktop single player ticks its ServerSim on a timer thread and polls the
 * passive local transport from the main thread. A snapshot carries only the
 * events of the frame it was built in, and serverSimTick clears them at the
 * top of every frame, so a poll that comes after two server frames never sees
 * the first frame's events. A tree cut down in that frame stayed standing on
 * the player's screen for the rest of the round: the map checksum noticed,
 * but only a UDP client answers a mismatch, with a resync.
 *
 * sp_frame_queue_keeps_skipped_frame — with the frame queue on, a change made
 *     in the first of two server frames reaches the client at its next poll.
 *     The same two frames with the queue off lose it, which is checked first
 *     so the case is known to reproduce the loss it guards against.
 * sp_local_map_repair — with the frame queue on, a client square that has
 *     drifted from the server's copy is put back at the next full sync,
 *     its mine with it: a mine the server still has is kept or added, one it
 *     no longer has goes. Under hidden mines the player's own mine is marked
 *     visible and nobody else's is.
 * sp_frame_queue_repairs_after_drop — a frame lost to a full queue brings
 *     the repair on at the next poll without a checksum mismatch, which a
 *     lost mine never causes.
 * sp_frame_queue_resets_on_lobby — an old tank snapshot cannot undo the
 *     lobby reset, and the next round still receives its frames.
 * sp_frame_queue_resets_on_map_change — old terrain events cannot alter
 *     a replacement map, even without a lobby-phase event.
 * sp_frame_queue_keeps_departed_player_gone — a queued frame that still
 *     carries a departed player's tank cannot put that player back on the
 *     client's roster.
 *
 * Single threaded: the test plays the timer thread's part itself, calling
 * serverInstanceTick and then clientSimNetCaptureLocalFrame under the threads
 * mutex, the way hostedServerTimerCb does, and polls with clientSimNetTick.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* scenarioTick, clientKnownMapObj */
#include "server_sim_lifecycle.h"
#include "server_lifecycle.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "mines.h"
#include "players.h"
#include "tank.h"
#include "server_sim_join.h"       /* serverSimLocalJoin */
#include "client_sim.h"
#include "client_sim_internal.h"   /* hasPredictedTank */
#include "client_net.h"
#include "threads.h"
#include "everard_map.h"
#include "test_harness.h"

/* Server frames that are sure to cross a full sync (FULL_SYNC_INTERVAL is
 * 250 sim ticks, two to a frame) with room to spare. */
#define FQ_FULL_SYNC_FRAMES 200

/* The square the staged change cuts down, and whether the next frame should
 * cut it. */
static BYTE fqX, fqY;
static bool fqArmed;

/* Cuts the armed tree inside a running frame, through the scenario hook, so
 * the change is recorded as a map event the way any change in a frame is. */
static void fq_scenario_tick(void *ctx) {
    ServerSim *sim = (ServerSim *)ctx;
    GameSim *gs;
    if (!fqArmed) return;
    fqArmed = false;
    gs = serverSimGetGameSim(sim);
    mapSetPos(gs, &gs->mp, fqX, fqY, GRASS, FALSE, FALSE);
}

/* The skip-th square, counting from the map's top-left, that is forest on
 * both the server's map and the client's. */
static bool fq_find_forest(ServerSim *sim, ClientSim *cs, int skip,
                           BYTE *outX, BYTE *outY) {
    GameSim *gs = serverSimGetGameSim(sim);
    GameSim *cg = clientSimGetGameSim(cs);
    int x, y;
    for (x = MAP_MINE_EDGE_LEFT + 1; x < MAP_MINE_EDGE_RIGHT; x++) {
        for (y = MAP_MINE_EDGE_TOP + 1; y < MAP_MINE_EDGE_BOTTOM; y++) {
            if ((*gs->mp).mapItem[x][y] != FOREST ||
                (*cg->mp).mapItem[x][y] != FOREST) {
                continue;
            }
            if (skip-- > 0) continue;
            *outX = (BYTE)x;
            *outY = (BYTE)y;
            return true;
        }
    }
    return false;
}

/* One server frame as the desktop host timer runs it. */
static void fq_server_frame(ServerSim *sim, ClientSim *cs) {
    threadsWaitForMutex();
    serverInstanceTick(sim);
    clientSimNetCaptureLocalFrame(cs);
    threadsReleaseMutex();
}

static BYTE fq_client_tile(ClientSim *cs, BYTE x, BYTE y) {
    return (*clientSimGetGameSim(cs)->mp).mapItem[x][y];
}

/* A running single-player server with a passive local client in its slot,
 * the scenario hook armed and a few frames run. */
static bool fq_setup(ServerSim **outSim, ClientSim **outCs) {
    ServerInstanceConfig cfg;
    ServerSim *sim;
    ClientSim *cs;
    int i;

    if (!threadsCreate(TRUE)) return false;
    sim = ut_make_running_sim("Viewer");
    if (sim == NULL) return false;
    memset(&cfg, 0, sizeof(cfg));
    cfg.udpPort             = 0;
    cfg.bindAddr            = "";
    cfg.password            = "";
    cfg.maxPlayers          = MAX_TANKS;
    cfg.acceptRemoteClients = false;
    cfg.compTanks           = aiNone;
    cfg.trackerAddr         = "";
    if (!serverInstanceStartup(sim, &cfg)) return false;
    cs = clientSimAlloc();
    clientSimCreate(cs);
    if (!clientSimConnectLocalPassive(cs, sim, "Viewer", "", 0, 0)) return false;
    sim->scenarioTick = fq_scenario_tick;
    sim->scenarioTickCtx = sim;
    fqArmed = false;
    for (i = 0; i < 10; i++) {
        fq_server_frame(sim, cs);
        clientSimNetTick(cs);
    }
    *outSim = sim;
    *outCs = cs;
    return true;
}

static void fq_teardown(ServerSim *sim, ClientSim *cs) {
    clientSimDisconnect(cs);
    clientSimDestroy(cs);
    serverInstanceShutdown(sim);
    serverSimDestroy(sim);
    threadsDestroy();
}

static void fq_set_queue(ClientSim *cs, bool on) {
    threadsWaitForMutex();
    clientSimNetSetLocalFrameQueue(cs, on);
    threadsReleaseMutex();
}

int run_sp_frame_queue_keeps_skipped_frame(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    BYTE lostX, lostY, keptX, keptY;

    UT_ASSERT(fq_setup(&sim, &cs));

    /* Queue off: the tree is cut in the first of two frames and the client
     * polls after the second. */
    UT_ASSERT(fq_find_forest(sim, cs, 0, &lostX, &lostY));
    fqX = lostX;
    fqY = lostY;
    fqArmed = true;
    fq_server_frame(sim, cs);
    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT((*serverSimGetGameSim(sim)->mp).mapItem[lostX][lostY] == GRASS);
    UT_ASSERT_MSG(fq_client_tile(cs, lostX, lostY) == FOREST,
                  "without the queue the skipped frame's change should be lost");

    /* Queue on: the same two frames, and the change arrives. */
    fq_set_queue(cs, true);
    UT_ASSERT(fq_find_forest(sim, cs, 40, &keptX, &keptY));
    fqX = keptX;
    fqY = keptY;
    fqArmed = true;
    fq_server_frame(sim, cs);
    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT_MSG(fq_client_tile(cs, keptX, keptY) == GRASS, "client holds %d",
                  (int)fq_client_tile(cs, keptX, keptY));

    /* A poll with nothing captured since the last one applies nothing and
     * leaves the client where it was. */
    clientSimNetTick(cs);
    UT_ASSERT_MSG(fq_client_tile(cs, keptX, keptY) == GRASS, "client holds %d",
                  (int)fq_client_tile(cs, keptX, keptY));

    fq_teardown(sim, cs);
    return 0;
}

int run_sp_local_map_repair(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    GameSim *gs;
    GameSim *cg;
    BYTE slot;
    BYTE staleX, staleY, minedX, minedY, hiddenX, hiddenY, blownX, blownY;
    int i;

    UT_ASSERT(fq_setup(&sim, &cs));
    fq_set_queue(cs, true);
    gs = serverSimGetGameSim(sim);
    cg = clientSimGetGameSim(cs);
    slot = clientSimGetMyPlayerNum(cs);
    UT_ASSERT(slot < MAX_TANKS);

    UT_ASSERT(fq_find_forest(sim, cs, 0, &staleX, &staleY));
    UT_ASSERT(fq_find_forest(sim, cs, 40, &minedX, &minedY));
    UT_ASSERT(fq_find_forest(sim, cs, 80, &hiddenX, &hiddenY));
    UT_ASSERT(fq_find_forest(sim, cs, 120, &blownX, &blownY));

    threadsWaitForMutex();
    /* A tree the server cut down without the client hearing of it: the
     * server's map and this slot's copy say grass, the client a tree. */
    (*gs->mp).mapItem[staleX][staleY] = GRASS;
    sim->clientKnownMapObj[slot].mapItem[staleX][staleY] = GRASS;
    /* The same, under a mine this player laid. */
    (*gs->mp).mapItem[minedX][minedY] = MINE_GRASS;
    sim->clientKnownMapObj[slot].mapItem[minedX][minedY] = MINE_GRASS;
    minesSetOwner(&gs->mns, minedX, minedY, slot);
    (*cg->mp).mapItem[minedX][minedY] = MINE_FOREST;
    /* A mine nobody on this player's side laid, on ground the client has
     * right: the byte is the client's to have, the sight of it is not. */
    (*gs->mp).mapItem[hiddenX][hiddenY] = MINE_FOREST;
    sim->clientKnownMapObj[slot].mapItem[hiddenX][hiddenY] = MINE_FOREST;
    (*cg->mns).minesHiddenMines = TRUE;
    /* A mine the client knows of that blew up without the client hearing of
     * it: the server holds the crater and no mine. */
    (*gs->mp).mapItem[blownX][blownY] = CRATER;
    sim->clientKnownMapObj[slot].mapItem[blownX][blownY] = CRATER;
    (*cg->mp).mapItem[blownX][blownY] = MINE_FOREST;
    threadsReleaseMutex();

    for (i = 0; i < FQ_FULL_SYNC_FRAMES; i++) {
        fq_server_frame(sim, cs);
        clientSimNetTick(cs);
        if (fq_client_tile(cs, staleX, staleY) == GRASS) break;
    }
    fprintf(stderr, "  repaired after %d frame(s)\n", i + 1);

    UT_ASSERT_MSG(fq_client_tile(cs, staleX, staleY) == GRASS,
                  "the stale tree was not repaired within %d frames",
                  FQ_FULL_SYNC_FRAMES);
    UT_ASSERT_MSG(fq_client_tile(cs, minedX, minedY) == MINE_GRASS, "client holds %d",
                  (int)fq_client_tile(cs, minedX, minedY));
    UT_ASSERT_MSG(fq_client_tile(cs, hiddenX, hiddenY) == MINE_FOREST, "client holds %d",
                  (int)fq_client_tile(cs, hiddenX, hiddenY));
    UT_ASSERT_MSG((*cg->mns).pos[minedX][minedY],
                  "the player's own mine was not marked visible");
    UT_ASSERT_MSG(!(*cg->mns).pos[hiddenX][hiddenY],
                  "a mine laid by nobody on the player's side was revealed");
    UT_ASSERT_MSG(fq_client_tile(cs, blownX, blownY) == CRATER, "client holds %d",
                  (int)fq_client_tile(cs, blownX, blownY));

    fq_teardown(sim, cs);
    return 0;
}

int run_sp_frame_queue_repairs_after_drop(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    GameSim *gs;
    BYTE slot;
    BYTE mx, my;
    int i;

    UT_ASSERT(fq_setup(&sim, &cs));
    fq_set_queue(cs, true);
    gs = serverSimGetGameSim(sim);
    slot = clientSimGetMyPlayerNum(cs);
    UT_ASSERT(slot < MAX_TANKS);
    UT_ASSERT(fq_find_forest(sim, cs, 0, &mx, &my));

    /* A mine laid in a frame the client never got: the terrain under it is
     * the same on both sides, so no checksum will ever notice. */
    threadsWaitForMutex();
    (*gs->mp).mapItem[mx][my] = MINE_FOREST;
    sim->clientKnownMapObj[slot].mapItem[mx][my] = MINE_FOREST;
    threadsReleaseMutex();

    /* Without a drop nothing repairs it, full sync or no. */
    for (i = 0; i < FQ_FULL_SYNC_FRAMES; i++) {
        fq_server_frame(sim, cs);
        clientSimNetTick(cs);
    }
    UT_ASSERT_MSG(fq_client_tile(cs, mx, my) == FOREST, "client holds %d",
                  (int)fq_client_tile(cs, mx, my));

    /* More frames than the queue holds, unpolled, and then one poll. */
    for (i = 0; i < 80; i++) {
        fq_server_frame(sim, cs);
    }
    clientSimNetTick(cs);
    UT_ASSERT_MSG(fq_client_tile(cs, mx, my) == MINE_FOREST, "client holds %d",
                  (int)fq_client_tile(cs, mx, my));

    fq_teardown(sim, cs);
    return 0;
}

int run_sp_frame_queue_resets_on_lobby(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    ControlEvent evt;

    UT_ASSERT(fq_setup(&sim, &cs));
    fq_set_queue(cs, true);
    UT_ASSERT(cs->clientState.hasPredictedTank);
    /* Leave a tank-bearing frame waiting when the synchronous lobby
     * control events reset the client. */
    fq_server_frame(sim, cs);
    threadsWaitForMutex();
    /* Isolate the phase event so a preceding map-change invalidation
     * cannot hide a missing invalidation on lobby entry itself. */
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_GAME_PHASE_LOBBY;
    serverSimPublishControl(sim, &evt);
    threadsReleaseMutex();
    UT_ASSERT(clientSimIsInLobby(cs));
    UT_ASSERT(!cs->clientState.hasPredictedTank);
    clientSimNetTick(cs);
    UT_ASSERT_MSG(!cs->clientState.hasPredictedTank,
                  "a queued old-round tank undid the lobby reset");

    /* Exercise the complete server transition too, including a lobby
     * snapshot captured after the world was reset. */
    fq_server_frame(sim, cs);
    threadsWaitForMutex();
    serverSimSetLobbyEnabled(sim, true);
    serverSimReturnToLobby(sim);
    serverSimLocalOnReturnToLobby(sim);
    threadsReleaseMutex();
    UT_ASSERT(clientSimIsInLobby(cs));
    UT_ASSERT(!cs->clientState.hasPredictedTank);

    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT_MSG(!cs->clientState.hasPredictedTank,
                  "a queued old-round tank undid the lobby reset");

    /* Starting again must still deliver the first tank and subsequent
     * map events through the same queue. */
    threadsWaitForMutex();
    serverSimStartGame(sim);
    serverSimLocalOnGameStart(sim);
    threadsReleaseMutex();
    UT_ASSERT(!clientSimIsInLobby(cs));
    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT(cs->clientState.hasPredictedTank);
    UT_ASSERT(fq_find_forest(sim, cs, 0, &fqX, &fqY));
    fqArmed = true;
    fq_server_frame(sim, cs);
    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT(fq_client_tile(cs, fqX, fqY) == GRASS);

    fq_teardown(sim, cs);
    return 0;
}

/* ── The single player lobby's start ───────────────────────────── */

/* What one lobby start looked like from the client: the server frames from
 * the ready-up to the running phase, and each seconds-left value shown. */
typedef struct {
    int frames;
    int seconds[8];
    int secondsCount;
} FqStart;

/* A single player server sitting in its lobby with the player's client in
 * slot 0, set up the way gameFrontSetDlgState sets up a single player game:
 * the lobby enabled, no remote clients, a passive local client and the
 * client's lobby flags set by hand after the connect. */
static bool fq_setup_lobby(ServerSim **outSim, ClientSim **outCs) {
    BYTE emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim *sim;
    ClientSim *cs;

    if (!threadsCreate(TRUE)) return false;
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    if (sim == NULL) return false;
    memset(&cfg, 0, sizeof(cfg));
    cfg.udpPort             = 0;
    cfg.bindAddr            = "";
    cfg.password            = "";
    cfg.maxPlayers          = MAX_TANKS;
    cfg.acceptRemoteClients = false;
    cfg.compTanks           = aiNone;
    cfg.trackerAddr         = "";
    cfg.lobbyEnabled        = true;
    if (!serverInstanceStartup(sim, &cfg)) return false;
    cs = clientSimAlloc();
    clientSimCreate(cs);
    if (!clientSimConnectLocalPassive(cs, sim, "Player", "", 0, 0)) return false;
    clientSimSetIsSinglePlayer(cs, true);
    clientSimSetInLobby(cs, true);
    clientSimSetNetStatus(cs, netLobby);
    clientSimSetMapDownloadComplete(cs, true);
    fq_set_queue(cs, true);
    *outSim = sim;
    *outCs = cs;
    return true;
}

/* Readies the player and runs the host timer's frames until the client reads
 * running, recording what the client was shown on the way. Then checks the
 * client left the lobby and was handed its tank. */
static int fq_ready_and_start(ServerSim *sim, ClientSim *cs, FqStart *out) {
    int last = -1;
    int i;

    memset(out, 0, sizeof(*out));
    UT_ASSERT(serverSimGetState(sim) == serverStateLobby);
    UT_ASSERT(clientSimIsInLobby(cs));
    UT_ASSERT(clientSimGetNetStatus(cs) == netLobby);

    clientSimNetSendReady(cs, true);
    UT_ASSERT_MSG(serverSimGetState(sim) == serverStateCountdown,
                  "the ready-up left the server in state %d, expected the "
                  "countdown", (int)serverSimGetState(sim));
    UT_ASSERT_MSG(clientSimGetNetStatus(cs) == netLobbyCountdown,
                  "the client was not told the countdown had begun");

    for (i = 0; i < 2 * LOBBY_COUNTDOWN_TICKS; i++) {
        int secs = clientSimGetCountdownSeconds(cs);
        if (clientSimGetNetStatus(cs) == netRunning) break;
        if (secs != last && out->secondsCount < 8) {
            out->seconds[out->secondsCount++] = secs;
            last = secs;
        }
        fq_server_frame(sim, cs);
        clientSimNetTick(cs);
        out->frames++;
    }
    UT_ASSERT_MSG(clientSimGetNetStatus(cs) == netRunning,
                  "the client never read running after %d frames", out->frames);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    UT_ASSERT_MSG(!clientSimIsInLobby(cs),
                  "the client is still in the lobby in a running game");

    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT_MSG(cs->clientState.hasPredictedTank,
                  "the client was not handed its tank after the start");
    UT_ASSERT_MSG(sim->sim.tanks[clientSimGetMyPlayerNum(cs)] != NULL,
                  "the server built no tank for the player");
    return 0;
}

/* The first game from a single player lobby starts the same way as the
 * second: the same short countdown, of the same length, ending
 * with the client out of the lobby and holding its tank. The two used to
 * differ, with the first game starting on the ready-up itself, and code that
 * was right for one was wrong for the other. */
int run_sp_lobby_first_start_matches_second(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    FqStart first, second;
    int i;

    UT_ASSERT(fq_setup_lobby(&sim, &cs));

    if (fq_ready_and_start(sim, cs, &first) != 0) return 1;
    /* The short countdown, not the five seconds a server with remote
     * clients counts. */
    UT_ASSERT_MSG(first.frames == LOBBY_COUNTDOWN_TICKS_LOCAL,
                  "the first game started %d frames after the ready-up, "
                  "expected %d", first.frames, LOBBY_COUNTDOWN_TICKS_LOCAL);
    UT_ASSERT_MSG(first.secondsCount == 1 && first.seconds[0] == 1,
                  "the client was shown %d countdown values, the first %d; "
                  "expected the single value 1",
                  first.secondsCount, first.seconds[0]);

    /* Back to the lobby, as the end of a game does it. */
    threadsWaitForMutex();
    serverSimReturnToLobby(sim);
    serverSimLocalOnReturnToLobby(sim);
    threadsReleaseMutex();
    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT(clientSimIsInLobby(cs));
    UT_ASSERT(!cs->clientState.hasPredictedTank);

    if (fq_ready_and_start(sim, cs, &second) != 0) return 1;
    UT_ASSERT_MSG(second.frames == first.frames,
                  "the second game took %d frames to start and the first %d",
                  second.frames, first.frames);
    UT_ASSERT_MSG(second.secondsCount == first.secondsCount,
                  "the second countdown showed %d values and the first %d",
                  second.secondsCount, first.secondsCount);
    for (i = 0; i < first.secondsCount; i++) {
        UT_ASSERT(second.seconds[i] == first.seconds[i]);
    }

    fq_teardown(sim, cs);
    return 0;
}

/* A single player game starts without the lobby's game-start sound, as it
 * has no countdown sound either; a game that is not single player plays it
 * once the round is running, and no lobby plays it before then. */
int run_sp_lobby_start_is_silent(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    FqStart start;

    UT_ASSERT(fq_setup_lobby(&sim, &cs));

    /* In the lobby: no sound, single player or not. */
    UT_ASSERT_MSG(!clientSimWantsLobbyStartCue(cs),
                  "the single player lobby wants the start sound before the "
                  "game is running");
    clientSimSetIsSinglePlayer(cs, false);
    UT_ASSERT_MSG(!clientSimWantsLobbyStartCue(cs),
                  "a lobby wants the start sound before the game is running");
    clientSimSetIsSinglePlayer(cs, true);

    if (fq_ready_and_start(sim, cs, &start) != 0) return 1;
    UT_ASSERT(clientSimGetNetStatus(cs) == netRunning);
    UT_ASSERT_MSG(!clientSimWantsLobbyStartCue(cs),
                  "a running single player game wants the start sound");

    clientSimSetIsSinglePlayer(cs, false);
    UT_ASSERT_MSG(clientSimWantsLobbyStartCue(cs),
                  "a running game that is not single player does not want "
                  "the start sound");
    clientSimSetIsSinglePlayer(cs, true);

    fq_teardown(sim, cs);
    return 0;
}

int run_sp_frame_queue_keeps_departed_player_gone(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    GameSim *gs;
    GameSim *cg;
    BYTE slot;
    BYTE guest = 0xFF;
    WORLD wx = 0, wy = 0;
    WORLD gx = 0, gy = 0;
    int i;

    UT_ASSERT(fq_setup(&sim, &cs));
    fq_set_queue(cs, true);
    gs = serverSimGetGameSim(sim);
    cg = clientSimGetGameSim(cs);
    slot = clientSimGetMyPlayerNum(cs);
    UT_ASSERT(slot < MAX_TANKS);

    threadsWaitForMutex();
    UT_ASSERT(serverSimLocalJoin(sim, "Guest", "", CLIENT_TYPE_UNKNOWN, 0,
                                 &guest) == LOCAL_JOIN_OK);
    threadsReleaseMutex();
    UT_ASSERT(guest < MAX_TANKS && guest != slot);
    for (i = 0; i < 10; i++) {
        fq_server_frame(sim, cs);
        clientSimNetTick(cs);
    }

    /* Beside the viewer, so the guest's tank goes out in full rather than as
     * a hidden stub, which registers nobody. */
    threadsWaitForMutex();
    UT_ASSERT(serverSimGetTankState(sim, slot, &wx, &wy));
    UT_ASSERT(serverSimGetTankState(sim, guest, &gx, &gy));
    tankSetWorld(gs, &gs->tanks[guest], wx, wy, 0, FALSE);
    threadsReleaseMutex();
    fq_server_frame(sim, cs);
    clientSimNetTick(cs);
    UT_ASSERT(playersIsInUse(&cg->plyrs, guest));

    /* What the case guards against, shown first so it is known to bite: a
     * frame's tank record registers a player the client does not hold. */
    fq_server_frame(sim, cs);
    playersLeaveGame(cs, cg, &cg->plyrs, slot, guest, FALSE, FALSE);
    UT_ASSERT(!playersIsInUse(&cg->plyrs, guest));
    clientSimNetTick(cs);
    UT_ASSERT_MSG(playersIsInUse(&cg->plyrs, guest),
                  "the guest's tank is not reaching the client in full");

    /* The guest leaves with a frame carrying its tank still queued. */
    fq_server_frame(sim, cs);
    threadsWaitForMutex();
    serverSimRemovePlayer(sim, guest);
    threadsReleaseMutex();
    UT_ASSERT(!playersIsInUse(&cg->plyrs, guest));
    clientSimNetTick(cs);
    UT_ASSERT_MSG(!playersIsInUse(&cg->plyrs, guest),
                  "a queued frame put a departed player back on the roster");

    fq_teardown(sim, cs);
    return 0;
}

int run_sp_frame_queue_resets_on_map_change(void) {
    ServerSim *sim = NULL;
    ClientSim *cs = NULL;
    ControlEvent evt;

    UT_ASSERT(fq_setup(&sim, &cs));
    fq_set_queue(cs, true);
    UT_ASSERT(fq_find_forest(sim, cs, 0, &fqX, &fqY));
    fqArmed = true;
    fq_server_frame(sim, cs);
    UT_ASSERT((*serverSimGetGameSim(sim)->mp).mapItem[fqX][fqY] == GRASS);

    /* Reinstall the pristine map without a lobby-phase event: map
     * replacement must invalidate the queue in its own right. */
    threadsWaitForMutex();
    serverSimResetGameWorld(sim);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_LOBBY_MAP_CHANGE;
    serverSimPublishControl(sim, &evt);
    threadsReleaseMutex();
    UT_ASSERT(fq_client_tile(cs, fqX, fqY) == FOREST);
    clientSimNetTick(cs);
    UT_ASSERT_MSG(fq_client_tile(cs, fqX, fqY) == FOREST,
                  "an old map event was applied to the replacement map");

    fq_teardown(sim, cs);
    return 0;
}
