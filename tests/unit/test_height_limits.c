/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Two edges of a map's ground heights.
 *
 *   height_map_unsendable_refused - heights too close to noise to fit the
 *     compressed map a client is sent: the map is not written, a file that
 *     carries them is not read, and every map that does read serialises.
 *   height_map_identity           - the bytes two ends compare to tell
 *     whether they hold the same map take in the height chunk, so a hilly
 *     map and its flat copy differ, while a flat map's bytes are its body
 *     as they always were; and the server's read of a map file hands back
 *     those same bytes.
 *   height_lobby_file_then_flat_random - a generated flat map picked after
 *     a file map with hills keeps none of them, anywhere on the map.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "types.h"
#include "bolo_map.h"
#include "bolo_map_validate.h"
#include "byte_order.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "mapgen.h"
#include "everard_map.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "test_harness.h"

typedef struct {
    map       mp;
    pillboxes pb;
    bases     bs;
    starts    ss;
} HlWorld;

static void hlCreate(HlWorld *w) {
    mapCreate(&w->mp);
    pillsCreate(&w->pb);
    basesCreate(&w->bs);
    startsCreate(&w->ss);
}

static void hlDestroy(HlWorld *w) {
    mapDestroy(&w->mp);
    pillsDestroy(&w->pb);
    basesDestroy(&w->bs);
    startsDestroy(&w->ss);
}

static uint8_t *hlReadFile(const char *path, size_t *outLen) {
    FILE    *f = fopen(path, "rb");
    uint8_t *buf;
    long     size;

    *outLen = 0;
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *) malloc(size > 0 ? (size_t) size : 1);
    if (buf != NULL && size > 0 && fread(buf, 1, (size_t) size, f) == (size_t) size) {
        *outLen = (size_t) size;
    }
    fclose(f);
    return buf;
}

static bool hlWriteFile(const char *path, const uint8_t *a, size_t aLen,
                        const uint8_t *b, size_t bLen) {
    FILE *f = fopen(path, "wb");
    bool  ok;

    if (f == NULL) return false;
    ok = fwrite(a, 1, aLen, f) == aLen && (bLen == 0 || fwrite(b, 1, bLen, f) == bLen);
    fclose(f);
    return ok;
}

/* Heights no deflate can pack, on every square of the map. */
static void hlNoise(HlWorld *w) {
    uint32_t rng = 0xBADC0DEu;
    int      x, y;

    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            rng = rng * 1664525u + 1013904223u;
            w->mp->height[x][y] = (BYTE) (rng >> 24);
        }
    }
}

int run_height_map_unsendable_refused(void) {
    HlWorld  w, back;
    char     flatPath[512], noisyPath[512], refusedPath[512], goodPath[512];
    uint8_t *flat;
    size_t   flatLen = 0;
    static BYTE blob[MAP_COMPRESSED_MAX_SIZE];
    int      x, y;

    UT_ASSERT(utScratchPath(flatPath, sizeof(flatPath), "hl_flat.map"));
    UT_ASSERT(utScratchPath(noisyPath, sizeof(noisyPath), "hl_noisy.map"));
    UT_ASSERT(utScratchPath(refusedPath, sizeof(refusedPath), "hl_refused.map"));
    UT_ASSERT(utScratchPath(goodPath, sizeof(goodPath), "hl_good.map"));

    /* Hills as a generator makes them go through every door. */
    {
        MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_FRACTAL);

        cfg.seed = 31337;
        cfg.hills = MAPGEN_HILLS_MAX;
        hlCreate(&w);
        mapGenRun(w.mp, w.bs, w.pb, w.ss, &cfg);
        UT_ASSERT(mapHasHeights(&w.mp) == TRUE);
        UT_ASSERT_MSG(mapHeightsCanBeSent(&w.mp, &w.pb, &w.bs, &w.ss) == TRUE,
                      "the tallest generated hills cannot be sent");
        UT_ASSERT(mapWrite(flatPath, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
        hlCreate(&back);
        UT_ASSERT(mapRead(flatPath, &back.mp, &back.pb, &back.bs, &back.ss) == TRUE);
        UT_ASSERT_MSG(mapSaveCompressedMap(&back.mp, &back.pb, &back.bs, &back.ss,
                                           blob, sizeof(blob)) > 0,
                      "a map that read does not serialise");
        hlDestroy(&back);
        hlDestroy(&w);
    }

    /* Noise: the flat map itself is fine... */
    hlCreate(&w);
    for (x = 30; x < 226; x++) {
        for (y = 30; y < 226; y++) w.mp->mapItem[x][y] = GRASS;
    }
    UT_ASSERT(mapHeightsCanBeSent(&w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
    UT_ASSERT(mapWrite(flatPath, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
    /* One hill on it is fine too, and makes a file the flat body alone
       would not match. */
    mapSetHeight(&w.mp, 100, 100, 5);
    UT_ASSERT(mapWrite(goodPath, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
    /* ...and with the heights on it the map cannot be sent, so it is not
       written. */
    hlNoise(&w);
    UT_ASSERT_MSG(mapSaveCompressedMap(&w.mp, &w.pb, &w.bs, &w.ss, blob,
                                       sizeof(blob)) == 0 ||
                      mapHeightsCanBeSent(&w.mp, &w.pb, &w.bs, &w.ss) == FALSE,
                  "the case's heights pack after all, so it tests nothing");
    UT_ASSERT(mapHeightsCanBeSent(&w.mp, &w.pb, &w.bs, &w.ss) == FALSE);
    UT_ASSERT_MSG(mapWrite(refusedPath, &w.mp, &w.pb, &w.bs, &w.ss) == FALSE,
                  "a map whose heights cannot be sent was written");
    /* Refused over a file that is already there, the good file is left as
       it was: a save that fails must not cost the last save that worked. */
    {
        size_t   beforeLen = 0, afterLen = 0;
        uint8_t *before = hlReadFile(goodPath, &beforeLen);
        uint8_t *after;
        bool     refused;
        bool     same;

        UT_ASSERT(before != NULL && beforeLen > 0);
        refused = mapWrite(goodPath, &w.mp, &w.pb, &w.bs, &w.ss) == FALSE;
        after = hlReadFile(goodPath, &afterLen);
        same = after != NULL && afterLen == beforeLen &&
               memcmp(before, after, beforeLen) == 0;
        free(before);
        free(after);
        UT_ASSERT_MSG(refused, "the unsendable map was written over a good file");
        UT_ASSERT_MSG(same, "a refused save left %u bytes of a %u byte file",
                      (unsigned) afterLen, (unsigned) beforeLen);
    }

    /* A file that carries them anyway, made by hand: the flat file and a
       height chunk of the same noise. It is refused, not read flat. */
    {
        static BYTE deltas[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
        static BYTE chunk[BOLO_MAP_CHUNK_HEADER_LEN + MAP_ARRAY_SIZE * MAP_ARRAY_SIZE + 4096];
        uLongf      packed = sizeof(chunk) - BOLO_MAP_CHUNK_HEADER_LEN;
        BYTE        prev = 0;
        int         i = 0;

        for (x = 0; x < MAP_ARRAY_SIZE; x++) {
            for (y = 0; y < MAP_ARRAY_SIZE; y++) {
                deltas[i++] = (BYTE) (w.mp->height[x][y] - prev);
                prev = w.mp->height[x][y];
            }
        }
        UT_ASSERT(compress2(chunk + BOLO_MAP_CHUNK_HEADER_LEN, &packed, deltas,
                            sizeof(deltas), Z_BEST_COMPRESSION) == Z_OK);
        memcpy(chunk, BOLO_MAP_HEIGHT_CHUNK_MAGIC, 4);
        byteOrderPutLe16(chunk + 4, BOLO_MAP_HEIGHT_CHUNK_VERSION);
        byteOrderPutLe32(chunk + 6, (uint32_t) packed);
        flat = hlReadFile(flatPath, &flatLen);
        UT_ASSERT(flat != NULL && flatLen > 0);
        UT_ASSERT(hlWriteFile(noisyPath, flat, flatLen, chunk,
                              BOLO_MAP_CHUNK_HEADER_LEN + (size_t) packed));
        free(flat);
    }
    hlCreate(&back);
    UT_ASSERT_MSG(mapRead(noisyPath, &back.mp, &back.pb, &back.bs, &back.ss) == FALSE,
                  "a map whose heights cannot be sent to a client was read");
    hlDestroy(&back);
    /* The flat file beside it still reads. */
    hlCreate(&back);
    UT_ASSERT(mapRead(flatPath, &back.mp, &back.pb, &back.bs, &back.ss) == TRUE);
    hlDestroy(&back);

    /* And a server offered the file as its map does not come up on it. */
    {
        ServerSim *sim = serverSimCreate(noisyPath, gameOpen, false, 0, -1);

        UT_ASSERT_MSG(sim == NULL, "a server started on a map nobody could join");
    }
    hlDestroy(&w);
    return 0;
}

int run_height_map_identity(void) {
    char     hilly[1024];
    uint8_t *file, *id = NULL, *flatId = NULL;
    size_t   fileLen = 0, idLen = 0, flatIdLen = 0, body = 0, at = 0, chunkLen = 0;

    snprintf(hilly, sizeof(hilly), "%s/hills_small.map", WB_MAP_FIXTURE_DIR);
    file = hlReadFile(hilly, &fileLen);
    UT_ASSERT_MSG(file != NULL && fileLen > 0, "%s could not be read", hilly);
    UT_ASSERT(boloMapBodyLength(file, fileLen, &body));
    UT_ASSERT(boloMapFindChunk(file, fileLen, BOLO_MAP_HEIGHT_CHUNK_MAGIC, &at,
                               &chunkLen));

    /* The hilly file: body, then the chunk. */
    UT_ASSERT(boloMapIdentityBytes(file, fileLen, &id, &idLen));
    UT_ASSERT_MSG(idLen == body + chunkLen && memcmp(id, file, body) == 0 &&
                      memcmp(id + body, file + at, chunkLen) == 0,
                  "the bytes are %lu long, not the body's %lu and the chunk's %lu",
                  (unsigned long) idLen, (unsigned long) body,
                  (unsigned long) chunkLen);

    /* Its flat copy: the body alone, which is not the same map. */
    UT_ASSERT(boloMapIdentityBytes(file, body, &flatId, &flatIdLen));
    UT_ASSERT(flatIdLen == body && memcmp(flatId, file, body) == 0);
    UT_ASSERT_MSG(flatIdLen != idLen, "a hilly map and its flat copy compare "
                  "as the same map");

    /* A chunk the buffer cuts short is left out rather than half used. */
    {
        uint8_t *cutId = NULL;
        size_t   cutLen = 0;

        UT_ASSERT(boloMapIdentityBytes(file, at + chunkLen - 5, &cutId, &cutLen));
        UT_ASSERT(cutLen == body);
        free(cutId);
    }
    /* Not a map at all. */
    {
        uint8_t *none = (uint8_t *) 1;
        size_t   noneLen = 9;
        static const unsigned char junk[] = "this is not a map file";

        UT_ASSERT(!boloMapIdentityBytes(junk, sizeof(junk), &none, &noneLen));
        UT_ASSERT(none == NULL && noneLen == 0);
    }

    /* The server's read of a map file hands back the same bytes, for the
       hilly file and for its flat copy. */
    {
        BYTE       emap[6000] = E_MAP;
        ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                                   gameOpen, false, 0, -1);
        char       dir[512], path[768];
        uint8_t   *got = NULL;
        size_t     gotLen = 0;

        UT_ASSERT(sim != NULL);
        UT_ASSERT(utScratchPath(dir, sizeof(dir), "hl_maps"));
        SDL_CreateDirectory(dir);
        snprintf(path, sizeof(path), "%s/hilly.map", dir);
        UT_ASSERT(hlWriteFile(path, file, fileLen, NULL, 0));
        snprintf(path, sizeof(path), "%s/flat.map", dir);
        UT_ASSERT(hlWriteFile(path, file, body, NULL, 0));
        UT_ASSERT(serverSimMapDirBuild(sim, dir));

        UT_ASSERT(serverSimReadMapFile(sim, "hilly.map", &got, &gotLen));
        UT_ASSERT_MSG(gotLen == idLen && memcmp(got, id, idLen) == 0,
                      "the server reads the hilly file as %lu bytes, not the "
                      "%lu a client hashes", (unsigned long) gotLen,
                      (unsigned long) idLen);
        free(got);
        got = NULL;
        UT_ASSERT(serverSimReadMapFile(sim, "flat.map", &got, &gotLen));
        UT_ASSERT(gotLen == body && memcmp(got, file, body) == 0);
        free(got);
        serverSimDestroy(sim);
    }

    free(flatId);
    free(id);
    free(file);
    return 0;
}

int run_height_lobby_file_then_flat_random(void) {
    BYTE         emap[6000] = E_MAP;
    ServerSim   *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                                 gameOpen, false, 0, -1);
    MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_NATURAL);
    char         hilly[1024];
    int          x, y;

    UT_ASSERT(sim != NULL);
    serverSimSetLobbyEnabled(sim, true);
    serverSimAddPlayer(sim, 0, "Host", false);
    serverSimSetState(sim, serverStateLobby);
    snprintf(hilly, sizeof(hilly), "%s/hills_small.map", WB_MAP_FIXTURE_DIR);
    UT_ASSERT(serverSimReloadMap(sim, hilly));
    UT_ASSERT(serverSimMapHasHeights(sim));
    /* Heights outside anything a generator writes, as a file may hold. */
    mapSetHeight(&sim->sim.mp, 3, 3, 40);
    mapSetHeight(&sim->sim.mp, 250, 250, 40);

    /* A small generated map in the middle: its region is not the whole map. */
    cfg.seed = 99;
    cfg.size = 64;
    UT_ASSERT(serverSimReloadRandomMap(sim, &cfg));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            UT_ASSERT_MSG(serverSimGetMapHeight(sim, (BYTE) x, (BYTE) y) == 0,
                          "(%d,%d) kept height %d from the file map", x, y,
                          (int) serverSimGetMapHeight(sim, (BYTE) x, (BYTE) y));
        }
    }
    serverSimDestroy(sim);
    return 0;
}
