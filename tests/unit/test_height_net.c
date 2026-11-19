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
 * map. hillyPath NULL is the flat round. Returns 0, or 1 having said why. */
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
    snprintf(modDir, sizeof(modDir), "%sdata/mods", base);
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
