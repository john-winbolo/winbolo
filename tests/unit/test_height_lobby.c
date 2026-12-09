/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Ground heights from the lobby: the seed string a generated map travels
 * in, and the three ways a lobby changes its map.
 *
 *   height_seed_round_trip   - hills ride a seed string as "Y" and a digit,
 *     for every generator and beside a Size; a flat config writes the seed
 *     it always did, and a seed with no "Y" reads as flat.
 *   height_lobby_random_map  - a random map previewed in the lobby with
 *     hills has them, and a flat one after it has none.
 *   height_lobby_map_file    - a map file with hills picked in the lobby has
 *     them, and a flat file after it has none.
 *   height_lobby_map_upload  - the same file uploaded by a client over UDP.
 *   height_rules_mod_round   - the Height Rules mod (tests/fixtures/mods),
 *     picked for a round, turns the three height rules on at its own
 *     defaults.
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
#include "client_sim.h"
#include "client_net.h"
#include "mapgen.h"
#include "everard_map.h"
#include "threads.h"
#include "loopback_harness.h"
#include "client_connect_state.h"
#include "client_sim_internal.h"   /* ClientSim::transport */
#include "transport_udp.h"         /* transportUdpClientStartLobbyMapUploadFromBytes */
#include "server_sim_lifecycle.h"  /* serverSimSetOpenHost */
#include "scenario_host.h"
#include "server_sim_lifecycle.h"  /* serverSimApplyInstanceConfig */
#include "test_harness.h"

int run_height_seed_round_trip(void) {
    /* The last entry is the Map Maker again, with a style lever set, which
     * writes the longer 'S' seed. */
    static const int kTypes[] = { MAPGEN_TOURNAMENT, MAPGEN_NATURAL,
                                  MAPGEN_MAZE, MAPGEN_FRACTAL, MAPGEN_MAKER,
                                  MAPGEN_MAKER };
    int t, hills, sized;

    for (t = 0; t < (int) (sizeof(kTypes) / sizeof(kTypes[0])); t++) {
        for (sized = 0; sized < 2; sized++) {
            MapGenConfig flat = mapGenDefaultConfig(kTypes[t]);
            char         flatSeed[64];

            flat.seed = 0xC0FFEE01u + (uint32_t) t;
            if (t == 5) {
                int lever;
                for (lever = 0; lever < MAPGEN_KSTYLE_COUNT; lever++) {
                    flat.params.maker.style[lever] = 1;
                }
                mapGenClampConfig(&flat);
            }
            if (sized) flat.size = 96;
            mapGenConfigToSeed(&flat, flatSeed, sizeof(flatSeed));
            UT_ASSERT_MSG(flatSeed[0] != '\0' && strchr(flatSeed, 'Y') == NULL,
                          "a flat config wrote the seed '%s'", flatSeed);

            for (hills = 1; hills <= MAPGEN_HILLS_MAX; hills++) {
                MapGenConfig cfg = flat;
                MapGenConfig back = mapGenDefaultConfig(MAPGEN_TOURNAMENT);
                char         seed[64], again[64];

                cfg.hills = hills;
                mapGenConfigToSeed(&cfg, seed, sizeof(seed));
                /* A seed reaches the players as the map name "rand_<seed>",
                 * which has room for 30 characters of it. */
                UT_ASSERT_MSG(seed[0] != '\0' && strlen(seed) <= 30 &&
                                  strcmp(seed, flatSeed) != 0,
                              "hills %d turned the seed '%s' into '%s'", hills,
                              flatSeed, seed);
                UT_ASSERT_MSG(mapGenSeedToConfig(seed, &back),
                              "the seed '%s' did not read", seed);
                UT_ASSERT_MSG(back.hills == hills && back.seed == cfg.seed &&
                                  back.genType == cfg.genType &&
                                  back.size == cfg.size,
                              "'%s' read as hills %d, type %d, size %d", seed,
                              back.hills, back.genType, back.size);
                mapGenConfigToSeed(&back, again, sizeof(again));
                UT_ASSERT_MSG(strcmp(seed, again) == 0,
                              "'%s' wrote back as '%s'", seed, again);

                /* The flat seed over a config that had hills: flat again. */
                UT_ASSERT(mapGenSeedToConfig(flatSeed, &back));
                UT_ASSERT_MSG(back.hills == 0,
                              "the flat seed '%s' kept hills %d", flatSeed,
                              back.hills);
            }
        }
    }

    /* A plain number only changes the seed, and bad hills are refused. */
    {
        MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_FRACTAL);
        char         seed[64];

        cfg.hills = 4;
        UT_ASSERT(mapGenSeedToConfig("12345", &cfg));
        UT_ASSERT(cfg.hills == 4 && cfg.seed == 12345u);
        /* With a hills suffix it takes the hills too. */
        UT_ASSERT_MSG(mapGenSeedToConfig("123Y5", &cfg) && cfg.hills == 5 &&
                          cfg.seed == 123u,
                      "'123Y5' read as hills %d, seed %u", cfg.hills,
                      (unsigned) cfg.seed);
        cfg.hills = 0;
        mapGenConfigToSeed(&cfg, seed, sizeof(seed));
        strcat(seed, "Y0");
        UT_ASSERT_MSG(!mapGenSeedToConfig(seed, &cfg), "'%s' was read", seed);
        seed[strlen(seed) - 1] = 'B';
        UT_ASSERT_MSG(!mapGenSeedToConfig(seed, &cfg), "'%s' was read", seed);
        seed[strlen(seed) - 1] = 'a';
        UT_ASSERT_MSG(mapGenSeedToConfig(seed, &cfg) && cfg.hills == 10,
                      "'%s' did not read as hills 10", seed);
    }
    return 0;
}

static ServerSim *hlLobbySim(void) {
    BYTE       emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island", gameOpen,
                                               false, 0, -1);

    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, true);
    serverSimAddPlayer(sim, 0, "Host", false);
    serverSimSetState(sim, serverStateLobby);
    return sim;
}

int run_height_lobby_random_map(void) {
    ServerSim   *sim = hlLobbySim();
    MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_NATURAL);
    MapGenConfig back = mapGenDefaultConfig(MAPGEN_TOURNAMENT);
    char         seed[64];

    UT_ASSERT(sim != NULL);
    UT_ASSERT(!serverSimMapHasHeights(sim));

    /* Through the seed string, as the chooser's pick travels. */
    cfg.seed = 777;
    cfg.hills = 5;
    mapGenConfigToSeed(&cfg, seed, sizeof(seed));
    UT_ASSERT(mapGenSeedToConfig(seed, &back));
    back.x1 = cfg.x1; back.y1 = cfg.y1; back.x2 = cfg.x2; back.y2 = cfg.y2;
    UT_ASSERT(serverSimReloadRandomMap(sim, &back));
    UT_ASSERT_MSG(serverSimMapHasHeights(sim),
                  "a random map asked for with hills 5 is flat");

    /* A flat one over it leaves none of the first map's hills behind. */
    cfg.hills = 0;
    cfg.seed = 778;
    UT_ASSERT(serverSimReloadRandomMap(sim, &cfg));
    UT_ASSERT_MSG(!serverSimMapHasHeights(sim),
                  "a flat random map kept the hills of the map before it");

    /* The map's name is how the seed reaches a player, who copies it from
     * the Game Info panel. The longest seed there is, a sized Natural map,
     * must come back out of the name with its hills. */
    {
        MapGenConfig named = mapGenDefaultConfig(MAPGEN_TOURNAMENT);

        cfg.hills = 10;
        cfg.size = 96;
        cfg.seed = 779;
        /* A server started on a random map is the one that names it so. */
        sim->randomMapEnabled = true;
        sim->randomMapFixedSeed = true;
        sim->randomMapConfig = cfg;
        UT_ASSERT(serverSimRandomMapRegenerate(sim));
        UT_ASSERT_MSG(strncmp(sim->mapName, "rand_", 5) == 0 &&
                          mapGenSeedToConfig(sim->mapName + 5, &named) &&
                          named.hills == 10 && named.size == 96 &&
                          named.seed == 779u &&
                          named.genType == MAPGEN_NATURAL,
                      "the map name '%s' does not hold the seed of a sized "
                      "Natural map with hills 10", sim->mapName);
    }

    serverSimDestroy(sim);
    return 0;
}

static bool hlFixturePath(char *out, size_t cap, const char *leaf) {
    return snprintf(out, cap, "%s/%s", WB_MAP_FIXTURE_DIR, leaf) < (int) cap;
}

int run_height_lobby_map_file(void) {
    ServerSim *sim = hlLobbySim();
    char       hilly[1024];
    char       flat[1024];

    UT_ASSERT(sim != NULL);
    UT_ASSERT(hlFixturePath(hilly, sizeof(hilly), "hills_small.map"));
    snprintf(flat, sizeof(flat), "%s/Everard Island.map", WB_DATA_MAPS_DIR);

    UT_ASSERT_MSG(serverSimReloadMap(sim, hilly), "%s did not load", hilly);
    UT_ASSERT_MSG(serverSimMapHasHeights(sim),
                  "a map file with hills picked in the lobby plays flat");
    /* The copy a joining client is sent is made from the sim's map. */
    serverSimCommitPreview(sim);
    UT_ASSERT(serverSimMapHasHeights(sim));

    UT_ASSERT_MSG(serverSimReloadMap(sim, flat), "%s did not load", flat);
    UT_ASSERT_MSG(!serverSimMapHasHeights(sim),
                  "a flat map file kept the hills of the map before it");

    serverSimDestroy(sim);
    return 0;
}

static bool hlConnected(LoopbackHarness *h, void *user) {
    (void) user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

static bool hlUploadSettled(LoopbackHarness *h, void *user) {
    uint8_t st = clientSimGetLobbyMapUploadStatus(h->cs);

    (void) user;
    return st == 3 || st == 4;
}

static bool hlClientHasHeights(LoopbackHarness *h, void *user) {
    (void) user;
    return clientSimMapHasHeights(h->cs);
}

int run_height_lobby_map_upload(void) {
    LoopbackHarness h;
    char            path[1024];
    char            mapRoot[1024];
    FILE           *f;
    static uint8_t  bytes[65536];
    size_t          len;
    bool            serverHas;

    UT_ASSERT(hlFixturePath(path, sizeof(path), "hills_small.map"));
    f = fopen(path, "rb");
    UT_ASSERT_MSG(f != NULL, "%s could not be opened", path);
    len = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    UT_ASSERT(len > 0 && len < sizeof(bytes));
    /* The server writes an uploaded map to a file under its map folder
     * before it reads it; give it a folder of the test's own, so the test
     * runs from any working folder and leaves nothing in it. */
    UT_ASSERT(utScratchPath(mapRoot, sizeof(mapRoot), "maps"));
    UT_ASSERT_MSG(SDL_CreateDirectory(mapRoot), "%s could not be made",
                  mapRoot);

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "Uploader", true, NULL, 0xB111u),
                  "the loopback harness did not start");
    if (loopbackHarnessPumpUntil(&h, 2000, hlConnected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never connected");
    }
    threadsWaitForMutex();
    serverSimSetOpenHost(h.sim, true);
    serverSimInstallMapDirList(h.sim, h.sim->mapDirFiles, h.sim->mapDirCount,
                               mapRoot);
    threadsReleaseMutex();

    if (!transportUdpClientStartLobbyMapUploadFromBytes(&h.cs->transport, bytes,
                                                        len, "hilly.map")) {
        loopbackHarnessStop(&h);
        UT_FAIL("the upload was not started");
    }
    if (loopbackHarnessPumpUntil(&h, 4000, hlUploadSettled, NULL) < 0 ||
        clientSimGetLobbyMapUploadStatus(h.cs) != 3 ||
        clientSimGetLobbyMapUploadRejectCode(h.cs) != 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the upload did not finish (status %d, reject %d)",
                (int) clientSimGetLobbyMapUploadStatus(h.cs),
                (int) clientSimGetLobbyMapUploadRejectCode(h.cs));
    }
    threadsWaitForMutex();
    serverHas = serverSimMapHasHeights(h.sim);
    threadsReleaseMutex();
    if (!serverHas) {
        loopbackHarnessStop(&h);
        UT_FAIL("an uploaded map file with hills is flat on the server");
    }
    /* The server sends the new map to the lobby's clients; the uploader's
       own copy has the hills too once it arrives. */
    (void) loopbackHarnessPumpUntil(&h, 4000, hlClientHasHeights, NULL);
    if (!clientSimMapHasHeights(h.cs)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client's copy of the uploaded map is flat");
    }
    loopbackHarnessStop(&h);
    return 0;
}

int run_height_rules_mod_round(void) {
    BYTE                 emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim           *sim;
    ScenarioHost        *h;
    const char          *base = SDL_GetBasePath();
    char                 dir[512];
    char                 err[512];

    UT_ASSERT_MSG(base != NULL, "SDL cannot say where the executable is");
    snprintf(dir, sizeof(dir), "%s", WB_MODS_FIXTURE_DIR);

    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    serverSimSetActive(sim);
    memset(&cfg, 0, sizeof(cfg));
    cfg.botAiType = (BYTE) aiNone;
    serverSimApplyInstanceConfig(sim, &cfg);
    UT_ASSERT(sim->sim.rules.height_slope_speed == 0 &&
              sim->sim.rules.height_step_block == 0 &&
              sim->sim.rules.height_sight == 0);

    err[0] = '\0';
    h = scenarioHostAttachMod(sim, dir, "HeightRules.scenario.lua", err,
                              sizeof(err));
    UT_ASSERT_MSG(h != NULL, "HeightRules.scenario.lua under \"%s\" was "
                  "refused: %s", dir, err);
    serverSimAddPlayer(sim, 0, "A", false);
    serverSimStartGame(sim);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    serverSimTick(sim);
    UT_ASSERT_MSG(sim->sim.rules.height_slope_speed == 10 &&
                      sim->sim.rules.height_step_block == 6 &&
                      sim->sim.rules.height_sight == 1,
                  "with the Height Rules mod on the round runs slope %d, "
                  "step %d, sight %d",
                  (int) sim->sim.rules.height_slope_speed,
                  (int) sim->sim.rules.height_step_block,
                  (int) sim->sim.rules.height_sight);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    return 0;
}
