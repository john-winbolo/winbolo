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
 * The bot-name catalogue leaves the join burst.
 *
 * A joiner used to be sent the server's whole catalogue in its lobby sync, up
 * to 78 control chunks, whether or not it already held the same pools. Now
 * the sync carries one CTRL_LOBBY_BOT_POOL_INFO naming the catalogue by id,
 * and a client whose own pools have another id fetches the blob on
 * CHANNEL_BULK (PACKET_LOBBY_BOT_POOL_REQ, BULK_KIND_BOT_POOL).
 *
 *   lobby_bot_pool_join_sends_only_the_id — a registering subscriber gets one
 *       info event naming the server's catalogue and no chunks, and the
 *       spectator ring's control snapshot gets neither.
 *
 *   loopback_bot_pool_fetch — over the real UDP transport under loss, a
 *       client holding other pools than the server's fetches the server's
 *       and installs them.
 *
 *   loopback_bot_pool_same_not_fetched — a client already holding the
 *       server's pools, the usual case, asks for nothing.
 *
 *   bot_pool_refresh_retakes_catalogue — a sim made before other pools are
 *       loaded keeps its first copy until serverSimRefreshBotPools, and then
 *       names and hands out the new pools. WinBoloDS depends on this: it
 *       makes the sim before it loads -botnames or the shipped file.
 *
 *   loopback_bot_pool_survives_bulk_rebase — the server re-bases the
 *       client's bulk channel while the catalogue answer is part way in; the
 *       client asks again at once, not after a timeout, and installs the
 *       server's pools. The server sends the answer over several ticks, so
 *       stepping the client and the server separately and re-basing as soon
 *       as the client has read part of it cuts the rest off without relying
 *       on loss. The path is clean for that reason: a lost request would
 *       also end in a timeout and make the test fail for the wrong cause.
 *       If the answer is never seen part way in, the test fails rather than
 *       passing without having re-based anything.
 *
 * In the loopback cases the server and the client share this process, and
 * with it the process-global pool table. The server takes its copy of the
 * catalogue when the sim is made; the fetch case then installs other pools
 * in the table, which is the client's view, and has the server name its own
 * catalogue again.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "everard_map.h"
#include "client_sim.h"
#include "client_sim_internal.h"   /* lobbyPoolState */
#include "client_net.h"            /* clientSimGetConnectState */
#include "client_connect_state.h"
#include "control_event.h"
#include "lobby_bot_pools.h"
#include "log_internal.h"          /* serverSimSerializeControlSnapshot,
                                    * LOG_CONTROL_SNAPSHOT_MAX */
#include "server_sim.h"
#include "server_sim_internal.h"   /* botPoolId / botPoolBlobLen */
#include "server_sim_lifecycle.h"  /* serverSimSetLobbyEnabled, serverSimDrawStartBotNames */
#include "bolo_rand.h"             /* bolo_srand / save, for the -bots name draws */
#include "start_sides.h"           /* START_SIDE_ANY */
#include "server_lifecycle.h"      /* serverInstanceTick */
#include "transport_udp.h"         /* transportUdpClientTestBotPoolArriving */
#include "transport_udp_server_internal.h" /* serverRebaseBulkAndRearmDownload */
#include "threads.h"
#include "test_harness.h"
#include "loopback_harness.h"

#define CONNECT_MAX  2000
#define SETTLE_MAX   2000
#define FETCH_MAX    4000   /* re-asks + bulk resends under loss */

/* ── The join sync ──────────────────────────────────────────────────── */

typedef struct {
    int      infos;
    int      chunks;
    uint32_t id;
    uint32_t len;
} BpSink;

static void bpDeliver(void *ctx, const ControlEvent *evt) {
    BpSink *s = (BpSink *)ctx;
    if (evt->type == CTRL_LOBBY_BOT_POOL_CHUNK) s->chunks++;
    if (evt->type != CTRL_LOBBY_BOT_POOL_INFO) return;
    s->infos++;
    s->id  = evt->u.lobbyBotPoolInfo.id;
    s->len = evt->u.lobbyBotPoolInfo.len;
}

int run_lobby_bot_pool_join_sends_only_the_id(void) {
    BYTE       emap[6000] = E_MAP;
    ServerSim *sim;
    BpSink     sink;
    SubscriberHandle h;
    uint8_t   *snap;
    int        snapLen, pos;
    int        infoRecords = 0, chunkRecords = 0;

    if (!threadsCreate(TRUE)) UT_FAIL("threadsCreate failed");
    lobbyBotPoolsReset();
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", gameOpen,
                                    false, 0, -1);
    UT_ASSERT(sim != NULL);
    serverSimSetLobbyEnabled(sim, true);
    serverSimAddPlayer(sim, 0, "Host", false);

    UT_ASSERT_MSG(sim->botPoolId != 0 && sim->botPoolBlobLen > 0,
                  "the server holds no catalogue of the built-in pools");
    UT_ASSERT_MSG(sim->botPoolId == lobbyBotPoolsCatalogId(),
                  "the server's catalogue id is not the id of the pools it "
                  "was made from");

    memset(&sink, 0, sizeof(sink));
    h = serverSimRegisterSubscriber(sim, bpDeliver, &sink);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    serverSimUnregisterSubscriber(sim, h);
    UT_ASSERT_MSG(sink.chunks == 0,
                  "the joiner was sent %d retired catalogue chunk(s)",
                  sink.chunks);
    UT_ASSERT_MSG(sink.infos == 1, "the joiner was sent %d catalogue info "
                  "events, expected 1", sink.infos);
    UT_ASSERT(sink.id == sim->botPoolId && sink.len == sim->botPoolBlobLen);

    /* The ring's snapshot carries neither. */
    snap = (uint8_t *)malloc(LOG_CONTROL_SNAPSHOT_MAX);
    UT_ASSERT(snap != NULL);
    snapLen = serverSimSerializeControlSnapshot(sim, snap,
                                                LOG_CONTROL_SNAPSHOT_MAX);
    UT_ASSERT(snapLen >= 0);
    for (pos = 0; pos + 4 <= snapLen;) {
        uint16_t type    = (uint16_t)((snap[pos] << 8) | snap[pos + 1]);
        uint16_t bodyLen = (uint16_t)((snap[pos + 2] << 8) | snap[pos + 3]);
        if (type == (uint16_t)CTRL_LOBBY_BOT_POOL_INFO) infoRecords++;
        if (type == (uint16_t)CTRL_LOBBY_BOT_POOL_CHUNK) chunkRecords++;
        pos += 4 + bodyLen;
    }
    UT_ASSERT_MSG(pos == snapLen, "the snapshot's framing did not add up");
    UT_ASSERT_MSG(infoRecords == 0 && chunkRecords == 0,
                  "the control snapshot carries %d info and %d chunk "
                  "records for the catalogue", infoRecords, chunkRecords);

    free(snap);
    serverSimDestroy(sim);
    threadsDestroy();
    return 0;
}

/* ── Over the wire ──────────────────────────────────────────────────── */

static bool pred_connected(LoopbackHarness *h, void *u) {
    (void)u;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

static bool pred_settled(LoopbackHarness *h, void *u) {
    (void)u;
    return h->cs->lobbySyncSettled;
}

static bool pred_pool_settled(LoopbackHarness *h, void *u) {
    (void)u;
    return h->cs->lobbyPoolState == CLIENT_BOT_POOL_S_HAVE ||
           h->cs->lobbyPoolState == CLIENT_BOT_POOL_S_FAILED;
}

static void publishCb(ServerSim *sim, const ControlEvent *evt) {
    serverSimPublishControl(sim, evt);
}

/* Pools other than the built-in ones, as a client that last joined another
 * server might hold. */
static bool installOtherPools(void) {
    static const char *names[] = { "Alpha", "Bravo", "Charlie", "Delta" };
    LobbyBotPoolDef def;
    def.label     = "Other Server";
    def.names     = names;
    def.nameCount = 4;
    return lobbyBotPoolsInstall(&def, 1, NULL) == 1;
}

int run_loopback_bot_pool_fetch(void) {
    LoopbackHarness h;
    ControlEvent    evt;
    uint32_t        serverId;
    char            label0[64];
    int             at;
    uint8_t         st;

    lobbyBotPoolsReset();
    SDL_strlcpy(label0, lobbyBotPoolLabel(0), sizeof(label0));

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "PoolReader", /*lobbyMode*/ true,
                                       "loss=5,burst=2", /*seed*/ 0xB0A7u),
                  "harness start failed");
    at = loopbackHarnessPumpUntil(&h, CONNECT_MAX, pred_connected, NULL);
    if (at < 0) {
        loopbackHarnessStop(&h);
        lobbyBotPoolsReset();
        UT_FAIL("client never reached CONNECTED within %d pumps", CONNECT_MAX);
    }
    serverId = h.sim->botPoolId;
    UT_ASSERT(serverId != 0);

    /* The client's table changes under it; the server keeps its copy. */
    UT_ASSERT(installOtherPools());
    UT_ASSERT(lobbyBotPoolsCatalogId() != serverId);

    /* The join already told the client the server's id, when its table was
       still the server's, so it settled on HAVE. Forget that, so the wait
       below is for the answer to the info sent now. */
    h.cs->lobbyPoolState = CLIENT_BOT_POOL_S_NONE;
    threadsWaitForMutex();
    serverSimFillBotPoolInfoEvent(h.sim, &evt);
    publishCb(h.sim, &evt);
    threadsReleaseMutex();

    at = loopbackHarnessPumpUntil(&h, FETCH_MAX, pred_pool_settled, NULL);
    st = h.cs->lobbyPoolState;
    fprintf(stderr, "  bot pool (loss=5,burst=2): settled@%d state=%u "
                    "tries=%u\n", at, (unsigned)st,
            (unsigned)h.cs->lobbyPoolTries);
    if (at < 0 || st != CLIENT_BOT_POOL_S_HAVE) {
        loopbackHarnessStop(&h);
        lobbyBotPoolsReset();
        UT_FAIL("the server's catalogue did not arrive within %d pumps "
                "(state %u)", FETCH_MAX, (unsigned)st);
    }
    UT_ASSERT_MSG(h.cs->lobbyPoolTries >= 1,
                  "the catalogue settled without being asked for");
    UT_ASSERT_MSG(lobbyBotPoolsCatalogId() == serverId,
                  "the client installed a catalogue whose id is %08x, the "
                  "server's is %08x", (unsigned)lobbyBotPoolsCatalogId(),
                  (unsigned)serverId);
    UT_ASSERT_MSG(strcmp(lobbyBotPoolLabel(0), label0) == 0,
                  "pool 0 reads '%s' after the fetch, the server's is '%s'",
                  lobbyBotPoolLabel(0), label0);

    loopbackHarnessStop(&h);
    lobbyBotPoolsReset();
    return 0;
}

int run_loopback_bot_pool_same_not_fetched(void) {
    LoopbackHarness h;
    int             at;
    uint8_t         st, tries;

    lobbyBotPoolsReset();
    UT_ASSERT_MSG(loopbackHarnessStart(&h, "PoolHolder", /*lobbyMode*/ true,
                                       NULL, /*seed*/ 0xB0A8u),
                  "harness start failed");
    at = loopbackHarnessPumpUntil(&h, CONNECT_MAX, pred_connected, NULL);
    if (at >= 0) {
        at = loopbackHarnessPumpUntil(&h, SETTLE_MAX, pred_settled, NULL);
    }
    st    = h.cs->lobbyPoolState;
    tries = h.cs->lobbyPoolTries;
    loopbackHarnessStop(&h);
    lobbyBotPoolsReset();

    UT_ASSERT_MSG(at >= 0, "the client never settled its lobby sync");
    UT_ASSERT_MSG(st == CLIENT_BOT_POOL_S_HAVE,
                  "a client holding the server's pools is in state %u, not "
                  "HAVE", (unsigned)st);
    UT_ASSERT_MSG(tries == 0,
                  "a client holding the server's pools asked for them %u "
                  "time(s)", (unsigned)tries);
    return 0;
}

/* ── Taking the catalogue again after the sim exists ────────────────── */

int run_bot_pool_refresh_retakes_catalogue(void) {
    BYTE           emap[6000] = E_MAP;
    ServerSim     *sim;
    ControlEvent   evt;
    const uint8_t *blob = NULL;
    uint32_t       blobLen = 0, blobId = 0;
    uint32_t       firstId, newId;

    if (!threadsCreate(TRUE)) UT_FAIL("threadsCreate failed");
    lobbyBotPoolsReset();
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", gameOpen,
                                    false, 0, -1);
    UT_ASSERT(sim != NULL);
    firstId = sim->botPoolId;
    UT_ASSERT_MSG(firstId != 0, "the sim took no catalogue of the built-in "
                  "pools");

    /* Pools loaded after the sim was made, as WinBoloDS loads them. */
    UT_ASSERT(installOtherPools());
    newId = lobbyBotPoolsCatalogId();
    UT_ASSERT_MSG(sim->botPoolId == firstId,
                  "loading pools changed the sim's catalogue without a "
                  "refresh");
    UT_ASSERT_MSG(sim->botPoolId != newId,
                  "the new pools have the built-in pools' id");

    serverSimRefreshBotPools(sim);
    UT_ASSERT_MSG(sim->botPoolId == newId,
                  "after the refresh the sim holds id %08x, the loaded pools' "
                  "is %08x", (unsigned)sim->botPoolId, (unsigned)newId);

    serverSimFillBotPoolInfoEvent(sim, &evt);
    UT_ASSERT(evt.type == CTRL_LOBBY_BOT_POOL_INFO);
    UT_ASSERT_MSG(evt.u.lobbyBotPoolInfo.id == newId &&
                  evt.u.lobbyBotPoolInfo.len == sim->botPoolBlobLen,
                  "the info event names id %08x length %u, the sim holds "
                  "%08x length %u", (unsigned)evt.u.lobbyBotPoolInfo.id,
                  (unsigned)evt.u.lobbyBotPoolInfo.len, (unsigned)newId,
                  (unsigned)sim->botPoolBlobLen);

    UT_ASSERT(serverSimGetBotPoolBlob(sim, &blob, &blobLen, &blobId));
    UT_ASSERT(blob != NULL && blobLen > 0 && blobId == newId);

    /* The blob handed out is the new pools: installed over the built-in
     * ones, it comes out with the same id. */
    lobbyBotPoolsReset();
    UT_ASSERT(lobbyBotPoolsCatalogId() != newId);
    UT_ASSERT_MSG(lobbyBotPoolsDeserializeInstall(blob, (int)blobLen, NULL) > 0,
                  "the refreshed blob did not install");
    UT_ASSERT_MSG(lobbyBotPoolsCatalogId() == newId,
                  "the refreshed blob installs as id %08x, want %08x",
                  (unsigned)lobbyBotPoolsCatalogId(), (unsigned)newId);

    serverSimDestroy(sim);
    threadsDestroy();
    lobbyBotPoolsReset();
    return 0;
}

/* ── A bulk re-base while the catalogue is arriving ─────────────────── */

#define NOISY_POOLS  8
#define NOISY_NAMES  200
#define NOISY_LEN    20

static char        s_noisyNames[NOISY_POOLS][NOISY_NAMES][NOISY_LEN + 1];
static const char *s_noisyPtrs[NOISY_POOLS][NOISY_NAMES];

/* Pools of random names, which compress far less than the built-in ones, so
 * the server's catalogue spans many bulk segments and takes the server more
 * than one tick to send. */
static bool installNoisyPools(uint32_t seed) {
    static const char chars[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    static char       labels[NOISY_POOLS][16];
    LobbyBotPoolDef   defs[NOISY_POOLS];
    int               p, n, k;

    for (p = 0; p < NOISY_POOLS; p++) {
        for (n = 0; n < NOISY_NAMES; n++) {
            for (k = 0; k < NOISY_LEN; k++) {
                seed = seed * 1103515245u + 12345u;
                s_noisyNames[p][n][k] =
                    chars[(seed >> 16) % (sizeof(chars) - 1)];
            }
            s_noisyNames[p][n][NOISY_LEN] = '\0';
            s_noisyPtrs[p][n] = s_noisyNames[p][n];
        }
        SDL_snprintf(labels[p], sizeof(labels[p]), "Noisy %d", p);
        defs[p].label     = labels[p];
        defs[p].names     = s_noisyPtrs[p];
        defs[p].nameCount = NOISY_NAMES;
    }
    return lobbyBotPoolsInstall(defs, NOISY_POOLS, NULL) == NOISY_POOLS;
}

int run_loopback_bot_pool_survives_bulk_rebase(void) {
    LoopbackHarness h;
    ControlEvent    evt;
    uint32_t        serverId;
    BYTE            slot;
    int             at, i;
    uint8_t         st;
    bool            caught = false;

    /* The server takes its copy of these when the harness makes the sim. */
    lobbyBotPoolsReset();
    UT_ASSERT(installNoisyPools(7u));

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "PoolRebase", /*lobbyMode*/ true,
                                       NULL, /*seed*/ 0xB0A9u),
                  "harness start failed");
    at = loopbackHarnessPumpUntil(&h, CONNECT_MAX, pred_connected, NULL);
    if (at < 0) {
        loopbackHarnessStop(&h);
        lobbyBotPoolsReset();
        UT_FAIL("client never reached CONNECTED within %d pumps", CONNECT_MAX);
    }
    serverId = h.sim->botPoolId;
    UT_ASSERT(serverId != 0 && serverId == lobbyBotPoolsCatalogId());
    fprintf(stderr, "  bot pool catalogue: %u bytes on the wire\n",
            (unsigned)h.sim->botPoolBlobLen);
    /* The server's clients[] slot for this player is its player number. */
    slot = clientSimGetMyPlayerNum(h.cs);
    if (slot >= MAX_TANKS) {
        loopbackHarnessStop(&h);
        lobbyBotPoolsReset();
        UT_FAIL("the client holds no player slot");
    }

    /* The client's table changes under it, as in loopback_bot_pool_fetch. */
    UT_ASSERT(installOtherPools());
    UT_ASSERT(lobbyBotPoolsCatalogId() != serverId);
    h.cs->lobbyPoolState = CLIENT_BOT_POOL_S_NONE;
    threadsWaitForMutex();
    serverSimFillBotPoolInfoEvent(h.sim, &evt);
    publishCb(h.sim, &evt);
    threadsReleaseMutex();

    /* Step the client and the server one at a time, the order
     * loopbackHarnessPump uses, and look between the two: the first time the
     * client has read part of the answer, the server has not yet ticked
     * again, so the rest is not on the wire yet and the re-base below cuts it
     * off. */
    for (i = 0; i < FETCH_MAX; i++) {
        loopbackHarnessPumpClientOnly(&h, 1);
        if (transportUdpClientTestBotPoolArriving(&h.cs->transport)) {
            caught = true;
            break;
        }
        if (h.cs->lobbyPoolState == CLIENT_BOT_POOL_S_HAVE ||
            h.cs->lobbyPoolState == CLIENT_BOT_POOL_S_FAILED) {
            break;
        }
        SDL_Delay(1);   /* let the server's recv thread queue the request */
        serverInstanceTick(h.sim);
    }
    if (!caught) {
        st = h.cs->lobbyPoolState;
        loopbackHarnessStop(&h);
        lobbyBotPoolsReset();
        UT_FAIL("the catalogue answer was never seen part way in (state %u "
                "after %d pumps)", (unsigned)st, i);
    }
    UT_ASSERT(h.cs->lobbyPoolState == CLIENT_BOT_POOL_S_ASKED);

    /* The server re-bases this player's bulk channel, as a lobby map change
     * does: the rest of the catalogue answer is never sent. */
    threadsWaitForMutex();
    serverRebaseBulkAndRearmDownload((int)slot);
    threadsReleaseMutex();

    /* The client drops the cut-off answer when the channel reset reaches it
     * and sends the request again in the same tick. */
    at = loopbackHarnessPumpUntil(&h, FETCH_MAX, pred_pool_settled, NULL);
    st = h.cs->lobbyPoolState;
    fprintf(stderr, "  bot pool after bulk rebase: caught@%d settled@%d "
            "state=%u tries=%u\n", i, at, (unsigned)st,
            (unsigned)h.cs->lobbyPoolTries);
    if (at < 0 || st != CLIENT_BOT_POOL_S_HAVE) {
        loopbackHarnessStop(&h);
        lobbyBotPoolsReset();
        UT_FAIL("the catalogue did not arrive within %d pumps of the bulk "
                "rebase (state %u)", FETCH_MAX, (unsigned)st);
    }
    UT_ASSERT_MSG(lobbyBotPoolsCatalogId() == serverId,
                  "the client installed a catalogue whose id is %08x, the "
                  "server's is %08x", (unsigned)lobbyBotPoolsCatalogId(),
                  (unsigned)serverId);
    /* Without the re-base handling the client still arrives here, but only
     * after the request times out and is sent a second time. With it, the
     * re-base clears the tries and the request goes out again at once. */
    UT_ASSERT_MSG(h.cs->lobbyPoolTries == 1 &&
                  at < CLIENT_BOT_POOL_TIMEOUT_TICKS,
                  "the catalogue was asked for again only after a timeout "
                  "(tries %u, settled %d pumps after the re-base)",
                  (unsigned)h.cs->lobbyPoolTries, at);

    loopbackHarnessStop(&h);
    lobbyBotPoolsReset();
    return 0;
}

/* ── Team pools after -botnames labels ──────────────────────────────── */

static bool installThreeLabelPools(void) {
    static const char *const a[] = { "HAL", "Skynet" };
    static const char *const b[] = { "Monet", "Dali" };
    static const char *const c[] = { "Spitfire", "Mustang" };
    LobbyBotPoolDef defs[3];
    defs[0].label = "Classic AI";      defs[0].names = a; defs[0].nameCount = 2;
    defs[1].label = "Famous Painters"; defs[1].names = b; defs[1].nameCount = 2;
    defs[2].label = "Planes";          defs[2].names = c; defs[2].nameCount = 2;
    return lobbyBotPoolsInstall(defs, 3, NULL) == 3;
}

/* A team draws its pool only from the pools -botnames named, and is never
 * moved onto the generated "Numbered Bots" pool. With every pool kept the
 * draw is over every themed pool, and it never lands on that pool either;
 * lobbyBotPoolDrawCount still counts it for the client's Add Bot draw. */
int run_bot_pool_label_team_picks_only_chosen(void) {
    BYTE       emap[6000] = E_MAP;
    ServerSim *sim;
    uint32_t   choice;

    if (!threadsCreate(TRUE)) UT_FAIL("threadsCreate failed");

    /* All pools (no -botnames): team 1 is never given the numbered pool. */
    lobbyBotPoolsReset();
    UT_ASSERT(installThreeLabelPools());
    UT_ASSERT(lobbyBotPoolDrawCount() == 4);
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", gameOpen,
                                    false, 0, -1);
    UT_ASSERT(sim != NULL);
    /* Team 2 holds pool 0, so team 1's free themed pools are 1 and 2;
     * choice 2 names the first of them. Pool 3 (numbered) is not offered. */
    UT_ASSERT_MSG(serverSimPickTeamNamingPool(sim, 1, 2) == 1,
                  "without labels team 1 should take free themed pool 1");
    serverSimDestroy(sim);

    /* One label: every team gets it. */
    lobbyBotPoolsReset();
    UT_ASSERT(installThreeLabelPools());
    UT_ASSERT(lobbyBotPoolsFilterByLabels("planes", NULL) == 1);
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", gameOpen,
                                    false, 0, -1);
    UT_ASSERT(sim != NULL);
    for (choice = 0; choice < 8; choice++) {
        BYTE team = (BYTE)(1 + choice % 4);
        uint8_t got = serverSimPickTeamNamingPool(sim, team, choice);
        UT_ASSERT_MSG(got == 0, "team %u got pool %u, want 0 (Planes)",
                      (unsigned)team, (unsigned)got);
    }
    UT_ASSERT(strcmp(lobbyBotPoolLabel(0), "Planes") == 0);
    serverSimDestroy(sim);

    /* Two labels: teams spread over them and never reach pool 2. */
    lobbyBotPoolsReset();
    UT_ASSERT(installThreeLabelPools());
    UT_ASSERT(lobbyBotPoolsFilterByLabels("Classic AI, Planes", NULL) == 2);
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", gameOpen,
                                    false, 0, -1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT_MSG(serverSimPickTeamNamingPool(sim, 1, 2) == 1,
                  "team 1 should take the free chosen pool");
    for (choice = 0; choice < 8; choice++) {
        BYTE team = (BYTE)(2 + choice % 3);
        uint8_t got = serverSimPickTeamNamingPool(sim, team, choice);
        UT_ASSERT_MSG(got < 2, "team %u got pool %u, outside the chosen two",
                      (unsigned)team, (unsigned)got);
    }
    serverSimDestroy(sim);

    threadsDestroy();
    lobbyBotPoolsReset();
    return 0;
}

/* ── -bots teams never draw "Numbered Bots" ─────────────────────────
 *
 * Players reported a -bots 6 -teams 2 server where one team's bots had
 * names from the pool file and the other team's were all "Bot-NN". The
 * -bots team draw picked from every pool, the generated "Numbered Bots"
 * pool included, and teams 1 and 2 both open on pool 0, so team 1 could
 * not take pool 0. With one pool in the file team 1 always got
 * "Numbered Bots"; with two pools it got it half the time; with the 14
 * shipped pools about one game in seven had a numbered team. */

/* Write text as a pool file, load it, and remove it. The file goes in the
 * calling test's own scratch folder (utScratchPath). It used to be one fixed
 * name in the working directory, shared by every test here, and in a parallel
 * ctest run one test truncated or removed the file while another was reading
 * it: "invalid JSON" and a failed setup. */
static bool loadDsPoolText(const char *leaf, const char *text) {
    char path[1024];
    FILE *f;
    size_t n;
    bool ok;

    if (!utScratchPath(path, sizeof(path), leaf)) return false;
    f = fopen(path, "wb");
    if (f == NULL) return false;
    n = fwrite(text, 1, strlen(text), f);
    fclose(f);
    ok = n == strlen(text) && lobbyBotPoolsLoadFromFile(path, NULL);
    remove(path);
    return ok;
}

static bool loadDsOnePoolFile(void) {
    return loadDsPoolText("bot_names_one.json",
        "{ \"pools\": [ { \"label\": \"Solo\", \"names\": "
        "[\"Alpha\", \"Bravo\", \"Charlie\", \"Delta\", \"Echo\", "
        "\"Foxtrot\", \"Golf\", \"Hotel\"] } ] }\n");
}

static bool loadDsTwoPoolFile(void) {
    return loadDsPoolText("bot_names_two.json",
        "{ \"pools\": [\n"
        "  { \"label\": \"Solo\", \"names\": [\"Alpha\", \"Bravo\", \"Charlie\", "
        "\"Delta\", \"Echo\", \"Foxtrot\"] },\n"
        "  { \"label\": \"Duo\", \"names\": [\"Uno\", \"Dos\", \"Tres\", "
        "\"Cuatro\", \"Cinco\", \"Seis\"] }\n"
        "] }\n");
}

/* On one sim, pick a pool for teams 1..numTeams with this choice, as the
 * -bots start-up does, and fail if a team gets "Numbered Bots". The
 * caller creates and frees the sim. */
static int dsTeamsNeverNumberedOnSim(ServerSim *sim, int numTeams,
                                     uint32_t choice, const char *what) {
    int numbered = lobbyBotPoolCount() - 1;
    for (int team = 1; team <= numTeams; team++) {
        uint8_t got = serverSimPickTeamNamingPool(
            sim, (BYTE)team, choice * 7u + (uint32_t)team * 3u);
        UT_ASSERT_MSG((int)got != numbered,
                      "%s, %d teams: team %d got the Numbered Bots pool "
                      "(choice %u)", what, numTeams, team, (unsigned)choice);
        UT_ASSERT_MSG((int)got < numbered, "%s: team %d got pool %u",
                      what, team, (unsigned)got);
    }
    return 0;
}

/* For many choices, run dsTeamsNeverNumberedOnSim on a fresh sim. */
static int dsTeamsNeverNumbered(int numTeams, const char *what) {
    BYTE emap[6000] = E_MAP;
    for (uint32_t choice = 0; choice < 40; choice++) {
        ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                                   gameOpen, false, 0, -1);
        int rc;
        UT_ASSERT(sim != NULL);
        rc = dsTeamsNeverNumberedOnSim(sim, numTeams, choice, what);
        serverSimDestroy(sim);
        if (rc != 0) return rc;
    }
    return 0;
}

/* Run body between threadsCreate and threadsDestroy, with the pools reset
 * before and after. A failing body still gets the clean-up. */
static int dsRunWithPools(int (*body)(void)) {
    int rc;
    if (!threadsCreate(TRUE)) UT_FAIL("threadsCreate failed");
    lobbyBotPoolsReset();
    rc = body();
    threadsDestroy();
    lobbyBotPoolsReset();
    return rc;
}

static int dsSkipNumberedCustomBody(void) {
    UT_ASSERT_MSG(loadDsOnePoolFile(), "setup: the one-pool file must load");
    UT_ASSERT(lobbyBotPoolCount() == 2);
    if (dsTeamsNeverNumbered(2, "one-pool file") != 0) return 1;
    if (dsTeamsNeverNumbered(4, "one-pool file") != 0) return 1;
    lobbyBotPoolsReset();
    UT_ASSERT_MSG(loadDsTwoPoolFile(), "setup: the two-pool file must load");
    UT_ASSERT(lobbyBotPoolCount() == 3);
    if (dsTeamsNeverNumbered(2, "two-pool file") != 0) return 1;
    if (dsTeamsNeverNumbered(3, "two-pool file") != 0) return 1;
    return 0;
}

int run_bot_pool_ds_teams_skip_numbered_custom(void) {
    return dsRunWithPools(dsSkipNumberedCustomBody);
}

static int dsSkipNumberedDefaultBody(void) {
    LobbyBotPoolLoadStats st;
    UT_ASSERT_MSG(lobbyBotPoolsLoadDefault(&st),
                  "setup: the shipped data/bot_names.json must load");
    UT_ASSERT_MSG(st.poolsKept >= 8, "setup: shipped file kept %d pools",
                  st.poolsKept);
    if (dsTeamsNeverNumbered(2, "shipped file") != 0) return 1;
    if (dsTeamsNeverNumbered(4, "shipped file") != 0) return 1;
    if (dsTeamsNeverNumbered(8, "shipped file") != 0) return 1;
    /* The built-in pools (no file) the same. */
    lobbyBotPoolsReset();
    if (dsTeamsNeverNumbered(2, "built-in pools") != 0) return 1;
    if (dsTeamsNeverNumbered(4, "built-in pools") != 0) return 1;
    return 0;
}

int run_bot_pool_ds_teams_skip_numbered_default(void) {
    return dsRunWithPools(dsSkipNumberedDefaultBody);
}

/* Whether name is in themed pool `pool`. */
static bool dsNameInPool(const char *name, int pool) {
    int n = lobbyBotPoolNameCount(pool);
    for (int k = 0; k < n; k++) {
        const char *c = lobbyBotPoolName(pool, k);
        if (c != NULL && strcmp(c, name) == 0) return true;
    }
    return false;
}

/* On one sim and one seed, name numBots bots split round-robin into
 * numTeams teams, as "-bots numBots -teams numTeams" does, and check that
 * every bot has a name from its team's themed pool, that the names are
 * unique, and that the game's random stream is not moved. numTeams 0 is
 * "-bots numBots" with no -teams: every bot is on team 0, and all the
 * names must come from one themed pool. The caller creates and frees the
 * sim. */
static int dsStartNamesOnSim(ServerSim *sim, int numBots, int numTeams,
                             uint64_t seed, const char *what) {
    int  themed = lobbyBotPoolThemedCount();
    int  botTeam[MAX_TANKS];
    char names[MAX_TANKS][SERVER_START_BOT_NAME_LEN];
    BoloRandState before, after;
    serverSimStartBotTeams(numBots, 0, NULL, 0, numTeams, botTeam);
    bolo_srand(seed);
    bolo_rand_save(&before);
    serverSimDrawStartBotNames(sim, numBots, botTeam, names);
    bolo_rand_save(&after);
    UT_ASSERT_MSG(memcmp(&before, &after, sizeof(before)) == 0,
                  "%s: the name draw moved the game's random stream", what);
    for (int i = 0; i < numBots; i++) {
        int team = botTeam[i];
        if (numTeams == 0) {
            UT_ASSERT_MSG(team == 0, "%s, no -teams: bot %d on team %d",
                          what, i, team);
        } else {
            int pool;
            /* Range-check the team before it indexes sim->teams. */
            UT_ASSERT_MSG(team >= 1 && team <= numTeams && team < MAX_TANKS,
                          "%s: bot %d on team %d", what, i, team);
            pool = (int)sim->teams[team].namingPool;
            UT_ASSERT_MSG(pool < themed && dsNameInPool(names[i], pool),
                          "%s, -bots %d -teams %d, seed %u: bot %d (team %d) "
                          "is '%s', not a name from a themed pool (team pool "
                          "%d of %d themed)", what, numBots, numTeams,
                          (unsigned)seed, i, team, names[i], pool, themed);
        }
        for (int j = 0; j < i; j++) {
            UT_ASSERT_MSG(strcmp(names[i], names[j]) != 0,
                          "%s: bots %d and %d are both '%s'", what, j, i,
                          names[i]);
        }
    }
    if (numTeams == 0) {
        /* One themed pool must hold every name: none from "Numbered
         * Bots", and no mix of pools. */
        bool found = false;
        for (int p = 0; p < themed && !found; p++) {
            bool all = true;
            for (int i = 0; i < numBots && all; i++) {
                all = dsNameInPool(names[i], p);
            }
            found = all;
        }
        UT_ASSERT_MSG(found, "%s, -bots %d with no -teams, seed %u: the names "
                      "('%s', '%s', ...) are not all from one themed pool",
                      what, numBots, (unsigned)seed, names[0],
                      numBots > 1 ? names[1] : "");
    }
    return 0;
}

/* For seeds 1-20, run dsStartNamesOnSim on a fresh sim. */
static int dsStartNamesFromPools(int numBots, int numTeams, const char *what) {
    BYTE emap[6000] = E_MAP;
    for (uint64_t seed = 1; seed <= 20; seed++) {
        ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                                   gameOpen, false, 0, -1);
        int rc;
        UT_ASSERT(sim != NULL);
        rc = dsStartNamesOnSim(sim, numBots, numTeams, seed, what);
        serverSimDestroy(sim);
        if (rc != 0) return rc;
    }
    return 0;
}

/* A pool with two names and six bots on two teams: the two real names go
 * first, then "<label> N", never "Bot-NN". The caller frees the sim. */
static int dsTinyPoolOnSim(ServerSim *sim) {
    int  botTeam[MAX_TANKS];
    char names[MAX_TANKS][SERVER_START_BOT_NAME_LEN];
    int  real = 0, overflow = 0;
    serverSimStartBotTeams(6, 0, NULL, 0, 2, botTeam);
    serverSimDrawStartBotNames(sim, 6, botTeam, names);
    for (int i = 0; i < 6; i++) {
        if (strcmp(names[i], "Ant") == 0 || strcmp(names[i], "Bee") == 0) {
            real++;
        } else {
            UT_ASSERT_MSG(strncmp(names[i], "Tiny ", 5) == 0,
                          "bot %d is '%s', want a 'Tiny N' name", i, names[i]);
            overflow++;
        }
        for (int j = 0; j < i; j++) {
            UT_ASSERT(strcmp(names[i], names[j]) != 0);
        }
    }
    UT_ASSERT_MSG(real == 2 && overflow == 4, "real %d overflow %d",
                  real, overflow);
    return 0;
}

static int dsStartNamesBody(void) {
    LobbyBotPoolLoadStats st;
    BYTE emap[6000] = E_MAP;

    /* The shipped pools. */
    UT_ASSERT_MSG(lobbyBotPoolsLoadDefault(&st),
                  "setup: the shipped data/bot_names.json must load");
    if (dsStartNamesFromPools(6, 2, "shipped file") != 0) return 1;
    if (dsStartNamesFromPools(8, 4, "shipped file") != 0) return 1;
    if (dsStartNamesFromPools(12, 6, "shipped file") != 0) return 1;

    /* A custom file with one pool: both teams share it. */
    lobbyBotPoolsReset();
    UT_ASSERT(loadDsOnePoolFile());
    if (dsStartNamesFromPools(6, 2, "one-pool file") != 0) return 1;

    /* A custom file with two pools. */
    lobbyBotPoolsReset();
    UT_ASSERT(loadDsTwoPoolFile());
    if (dsStartNamesFromPools(6, 2, "two-pool file") != 0) return 1;
    if (dsStartNamesFromPools(9, 3, "two-pool file") != 0) return 1;

    /* A pool that runs out. */
    {
        static const char *const tiny[] = { "Ant", "Bee" };
        LobbyBotPoolDef def;
        ServerSim *sim;
        int rc;
        def.label = "Tiny"; def.names = tiny; def.nameCount = 2;
        lobbyBotPoolsReset();
        UT_ASSERT(lobbyBotPoolsInstall(&def, 1, NULL) == 1);
        sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                        gameOpen, false, 0, -1);
        UT_ASSERT(sim != NULL);
        rc = dsTinyPoolOnSim(sim);
        serverSimDestroy(sim);
        if (rc != 0) return rc;
    }
    return 0;
}

int run_bot_pool_ds_start_names_from_pools(void) {
    return dsRunWithPools(dsStartNamesBody);
}

/* "-bots N" with no -teams: every bot is on team 0 and draws from one
 * pool picked for team 0. Every name must come from a themed pool, never
 * from "Numbered Bots". */
static int dsStartNamesNoTeamBody(void) {
    LobbyBotPoolLoadStats st;
    UT_ASSERT_MSG(loadDsOnePoolFile(), "setup: the one-pool file must load");
    if (dsStartNamesFromPools(6, 0, "one-pool file") != 0) return 1;
    lobbyBotPoolsReset();
    UT_ASSERT_MSG(loadDsTwoPoolFile(), "setup: the two-pool file must load");
    if (dsStartNamesFromPools(6, 0, "two-pool file") != 0) return 1;
    lobbyBotPoolsReset();
    UT_ASSERT_MSG(lobbyBotPoolsLoadDefault(&st),
                  "setup: the shipped data/bot_names.json must load");
    if (dsStartNamesFromPools(6, 0, "shipped file") != 0) return 1;
    lobbyBotPoolsReset();
    if (dsStartNamesFromPools(6, 0, "built-in pools") != 0) return 1;
    return 0;
}

int run_bot_pool_ds_start_names_no_team(void) {
    return dsRunWithPools(dsStartNamesNoTeamBody);
}

/* ── Lobby edits keep the pool they ask for ──────────────────────────
 *
 * serverSimSetTeamMeta moves a team off a pool another team holds, and
 * lobby edits use it too. The move tries only the themed pools, so when
 * every themed pool is held the team keeps the pool it asked for; it is
 * not moved onto "Numbered Bots" (main did that). A host who picks
 * "Numbered Bots" by hand keeps it. The caller frees the sim. */
static int dsTeamMetaKeepsPoolOneFile(ServerSim *sim) {
    int numbered = lobbyBotPoolThemedCount();   /* 1: Numbered Bots */
    UT_ASSERT(numbered == 1);
    UT_ASSERT_MSG(sim->teams[1].in_use && sim->teams[2].in_use &&
                  sim->teams[1].namingPool == 0 && sim->teams[2].namingPool == 0,
                  "setup: teams 1 and 2 must open in use on pool 0");
    /* The host renames team 1. Its pool 0 is held by team 2 and no other
     * themed pool is free, so team 1 keeps pool 0. */
    serverSimSetTeamMeta(sim, 1, sim->teams[1].color, 0, sim->teams[1].startSide,
                         (const uint8_t *)"Reds", 4);
    UT_ASSERT_MSG(sim->teams[1].namingPool == 0,
                  "one-pool file: renamed team 1 moved to pool %u, want 0 "
                  "(the pool it asked for)", (unsigned)sim->teams[1].namingPool);
    /* The host picks "Numbered Bots" for team 1 by hand: it keeps it. */
    serverSimSetTeamMeta(sim, 1, sim->teams[1].color, (uint8_t)numbered,
                         sim->teams[1].startSide, (const uint8_t *)"Reds", 4);
    UT_ASSERT_MSG((int)sim->teams[1].namingPool == numbered,
                  "one-pool file: team 1 picked Numbered Bots (%d) by hand "
                  "but has pool %u", numbered, (unsigned)sim->teams[1].namingPool);
    return 0;
}

static int dsTeamMetaKeepsPoolTwoFile(ServerSim *sim) {
    int numbered = lobbyBotPoolThemedCount();   /* 2: Numbered Bots */
    UT_ASSERT(numbered == 2);
    /* Team 1 takes the free pool 1; team 2 keeps pool 0. */
    serverSimSetTeamMeta(sim, 1, sim->teams[1].color, 1, sim->teams[1].startSide,
                         (const uint8_t *)"Reds", 4);
    UT_ASSERT(sim->teams[1].namingPool == 1);
    UT_ASSERT(sim->teams[2].namingPool == 0);
    /* Team 3 asks for pool 0. Both themed pools are held, so it keeps 0. */
    serverSimSetTeamMeta(sim, 3, 2, 0, START_SIDE_ANY,
                         (const uint8_t *)"Greens", 6);
    UT_ASSERT_MSG(sim->teams[3].namingPool == 0,
                  "two-pool file: team 3 moved to pool %u, want 0 (the pool "
                  "it asked for)", (unsigned)sim->teams[3].namingPool);
    /* The host picks "Numbered Bots" for team 3 by hand: it keeps it. */
    serverSimSetTeamMeta(sim, 3, 2, (uint8_t)numbered, START_SIDE_ANY,
                         (const uint8_t *)"Greens", 6);
    UT_ASSERT_MSG((int)sim->teams[3].namingPool == numbered,
                  "two-pool file: team 3 picked Numbered Bots (%d) by hand "
                  "but has pool %u", numbered, (unsigned)sim->teams[3].namingPool);
    return 0;
}

static int dsTeamMetaKeepsPoolBody(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim;
    int rc;
    UT_ASSERT_MSG(loadDsOnePoolFile(), "setup: the one-pool file must load");
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    rc = dsTeamMetaKeepsPoolOneFile(sim);
    serverSimDestroy(sim);
    if (rc != 0) return rc;

    lobbyBotPoolsReset();
    UT_ASSERT_MSG(loadDsTwoPoolFile(), "setup: the two-pool file must load");
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    rc = dsTeamMetaKeepsPoolTwoFile(sim);
    serverSimDestroy(sim);
    return rc;
}

int run_bot_pool_lobby_team_meta_keeps_pool(void) {
    return dsRunWithPools(dsTeamMetaKeepsPoolBody);
}
