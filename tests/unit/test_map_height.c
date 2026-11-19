/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Ground heights: the array on the map, the chunk a map file carries them
 * in, the compressed map a client is sent, and the readers a frontend has.
 *
 *   map_height_chunk_round_trip    - heights written by mapWrite come back
 *     from mapRead, and move with the terrain when the read centres the map.
 *   map_height_chunk_beside_scenario - the height chunk and a scenario
 *     container on one file, in either order: both are found.
 *   map_height_absent_reads_flat   - a map with no chunk reads flat, a flat
 *     map writes no chunk, and a flat compressed map is the size it was.
 *   map_height_blob_round_trip     - heights through mapSaveCompressedMap
 *     and mapLoadCompressedMap, and the streams that are refused.
 *   map_height_local_join          - a client joining in process holds the
 *     server's heights, and the overview snapshot hands them on.
 *   map_height_udp_join            - the same over UDP.
 *   map_height_mapgen              - the generator's hills: off unless asked
 *     for, the same for a seed, water flat, roads and items on gentle ground.
 *   map_height_fixture             - the committed map with hills reads with
 *     them.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "global.h"
#include "types.h"
#include "bolo_map.h"
#include "bolo_map_validate.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "client_sim.h"
#include "client_net.h"
#include "game_sim.h"
#include "mapgen.h"
#include "scenario_package.h"
#include "loopback_harness.h"
#include "test_harness.h"

/* A patch of grass whose bounding box is centred where mapCenter puts one,
 * so a read leaves it where it was written. */
#define MH_LEFT   100
#define MH_RIGHT  152
#define MH_TOP    100
#define MH_BOTTOM 152

typedef struct {
    map       mp;
    pillboxes pb;
    bases     bs;
    starts    ss;
} MhWorld;

static void mhCreate(MhWorld *w) {
    mapCreate(&w->mp);
    pillsCreate(&w->pb);
    basesCreate(&w->bs);
    startsCreate(&w->ss);
}

static void mhDestroy(MhWorld *w) {
    startsDestroy(&w->ss);
    basesDestroy(&w->bs);
    pillsDestroy(&w->pb);
    mapDestroy(&w->mp);
}

/* The height the tests give a square of the patch: a function of where the
 * square is inside the patch, so a patch that has been moved can be checked
 * without knowing where to. Never 0 inside the patch. */
static BYTE mhHeightAt(int dx, int dy) {
    return (BYTE) (1 + ((dx * 7 + dy * 13) % 200));
}

/* Grass from (left, top), MH_RIGHT - MH_LEFT + 1 squares each way, with the
 * heights above. */
static void mhPaint(MhWorld *w, int left, int top) {
    int dx, dy;
    const int size = MH_RIGHT - MH_LEFT + 1;

    for (dx = 0; dx < size; dx++) {
        for (dy = 0; dy < size; dy++) {
            w->mp->mapItem[left + dx][top + dy] = GRASS;
            mapSetHeight(&w->mp, (BYTE) (left + dx), (BYTE) (top + dy),
                         mhHeightAt(dx, dy));
        }
    }
}

/* Whether the patch stands at (left, top) with its heights, and everything
 * outside it is flat. */
static int mhCheckPatch(MhWorld *w, int left, int top, const char *what) {
    int x, y;
    const int size = MH_RIGHT - MH_LEFT + 1;

    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            bool inside = x >= left && x < left + size &&
                          y >= top && y < top + size;
            BYTE want = inside ? mhHeightAt(x - left, y - top) : 0;
            BYTE got = mapGetHeight(&w->mp, (BYTE) x, (BYTE) y);

            UT_ASSERT_MSG(got == want,
                          "%s: square (%d,%d) is at height %u, not %u", what,
                          x, y, (unsigned) got, (unsigned) want);
            UT_ASSERT_MSG((w->mp->mapItem[x][y] == GRASS) == inside,
                          "%s: square (%d,%d) holds terrain %u", what, x, y,
                          (unsigned) w->mp->mapItem[x][y]);
        }
    }
    return 0;
}

/* The whole of a file. The caller frees it. */
static uint8_t *mhReadFile(const char *path, size_t *outLen) {
    FILE    *f = fopen(path, "rb");
    long     size;
    uint8_t *buf;

    *outLen = 0;
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *) malloc((size_t) size + 1);
    if (buf != NULL && fread(buf, 1, (size_t) size, f) == (size_t) size) {
        *outLen = (size_t) size;
    } else {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    return buf;
}

static bool mhWriteParts(const char *path, const uint8_t *a, size_t aLen,
                         const uint8_t *b, size_t bLen, const uint8_t *c,
                         size_t cLen) {
    FILE *f = fopen(path, "wb");
    bool  ok;

    if (f == NULL) {
        return false;
    }
    ok = fwrite(a, 1, aLen, f) == aLen && fwrite(b, 1, bLen, f) == bLen &&
         fwrite(c, 1, cLen, f) == cLen;
    fclose(f);
    return ok;
}

int run_map_height_chunk_round_trip(void) {
    MhWorld w, r;
    char    path[1024];
    int     rc;

    UT_ASSERT(utScratchPath(path, sizeof(path), "heights.map"));

    /* Centred already: the read leaves it alone. */
    mhCreate(&w);
    mhPaint(&w, MH_LEFT, MH_TOP);
    UT_ASSERT(mapHasHeights(&w.mp) == TRUE);
    UT_ASSERT_MSG(mapWrite(path, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE,
                  "mapWrite failed");
    mhDestroy(&w);

    mhCreate(&r);
    UT_ASSERT_MSG(mapRead(path, &r.mp, &r.pb, &r.bs, &r.ss) == TRUE,
                  "mapRead failed on a map with heights");
    rc = mhCheckPatch(&r, MH_LEFT, MH_TOP, "centred map");
    mhDestroy(&r);
    if (rc != 0) {
        return rc;
    }

    /* Off centre both ways: the read moves the terrain to the middle and the
       heights have to go with it. */
    mhCreate(&w);
    mhPaint(&w, 30, 40);
    UT_ASSERT(mapWrite(path, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
    mhDestroy(&w);

    mhCreate(&r);
    UT_ASSERT(mapRead(path, &r.mp, &r.pb, &r.bs, &r.ss) == TRUE);
    rc = mhCheckPatch(&r, MH_LEFT, MH_TOP, "moved map");

    /* The same file from memory. */
    if (rc == 0) {
        size_t   len = 0;
        uint8_t *bytes = mhReadFile(path, &len);
        MhWorld  m;

        UT_ASSERT(bytes != NULL);
        mhCreate(&m);
        UT_ASSERT(mapReadFromMemory(bytes, (int) len, &m.mp, &m.pb, &m.bs,
                                    &m.ss) == TRUE);
        rc = mhCheckPatch(&m, MH_LEFT, MH_TOP, "map read from memory");
        mhDestroy(&m);
        free(bytes);
    }
    mhDestroy(&r);
    return rc;
}

int run_map_height_chunk_beside_scenario(void) {
    static const char kManifest[] = "{\"manifest\":1}";
    MhWorld          w;
    char             path[1024];
    char             err[256];
    uint8_t         *file;
    size_t           fileLen = 0;
    size_t           body = 0;
    size_t           heightAt = 0;
    size_t           heightLen = 0;
    uint8_t         *container = NULL;
    size_t           containerLen = 0;
    ScnPackageEntry  e;
    int              order;

    UT_ASSERT(utScratchPath(path, sizeof(path), "both.map"));
    mhCreate(&w);
    mhPaint(&w, MH_LEFT, MH_TOP);
    UT_ASSERT(mapWrite(path, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
    mhDestroy(&w);

    file = mhReadFile(path, &fileLen);
    UT_ASSERT(file != NULL);
    UT_ASSERT(boloMapBodyLength(file, fileLen, &body));
    UT_ASSERT_MSG(body < fileLen, "mapWrite put nothing after the map body");
    UT_ASSERT(boloMapFindChunk(file, fileLen, BOLO_MAP_HEIGHT_CHUNK_MAGIC,
                               &heightAt, &heightLen));
    UT_ASSERT_MSG(heightAt == body && heightLen == fileLen - body,
                  "the height chunk is at %lu for %lu, not at the body's end "
                  "%lu for %lu", (unsigned long) heightAt,
                  (unsigned long) heightLen, (unsigned long) body,
                  (unsigned long) (fileLen - body));

    memset(&e, 0, sizeof(e));
    e.name = "manifest.json";
    e.bytes = (const uint8_t *) kManifest;
    e.len = sizeof(kManifest) - 1;
    UT_ASSERT(scnPackageWrite(&e, 1, &container, &containerLen, err,
                              sizeof(err)));

    /* 0: the container, then the heights. 1: the heights, then the
       container. */
    for (order = 0; order < 2; order++) {
        MhWorld        r;
        uint8_t       *both;
        size_t         bothLen = 0;
        const uint8_t *chunk = NULL;
        size_t         chunkLen = 0;
        ScnPackage    *p;
        int            rc;

        if (order == 0) {
            UT_ASSERT(mhWriteParts(path, file, body, container, containerLen,
                                   file + body, heightLen));
        } else {
            UT_ASSERT(mhWriteParts(path, file, body, file + body, heightLen,
                                   container, containerLen));
        }

        mhCreate(&r);
        UT_ASSERT_MSG(mapRead(path, &r.mp, &r.pb, &r.bs, &r.ss) == TRUE,
                      "order %d: mapRead failed", order);
        rc = mhCheckPatch(&r, MH_LEFT, MH_TOP,
                          order == 0 ? "container first" : "heights first");
        mhDestroy(&r);
        if (rc != 0) {
            return rc;
        }

        both = mhReadFile(path, &bothLen);
        UT_ASSERT(both != NULL);
        UT_ASSERT_MSG(scnPackageFindInMap(both, bothLen, &chunk, &chunkLen),
                      "order %d: the scenario container was not found", order);
        UT_ASSERT_MSG(chunkLen == containerLen,
                      "order %d: the container is %lu bytes, not %lu", order,
                      (unsigned long) chunkLen, (unsigned long) containerLen);
        p = scnPackageOpen(chunk, chunkLen, err, sizeof(err));
        UT_ASSERT_MSG(p != NULL, "order %d: the container did not open: %s",
                      order, err);
        UT_ASSERT(scnPackageHasEntry(p, "manifest.json"));
        scnPackageClose(p);
        free(both);
    }

    free(container);
    free(file);
    return 0;
}

int run_map_height_absent_reads_flat(void) {
    MhWorld  w;
    char     path[1024];
    char     shipped[1024];
    uint8_t *file;
    size_t   fileLen = 0;
    size_t   body = 0;
    size_t   at = 0;
    size_t   len = 0;
    BYTE    *blob;
    BYTE    *raw;
    uLongf   rawLen;
    int      blobLen;

    /* A map from before heights. The heights are dirtied first, so flat is
       what the read made them and not what they started as. */
    snprintf(shipped, sizeof(shipped), "%s/Everard Island.map",
             WB_BASELINE_MAPS_DIR);
    mhCreate(&w);
    memset(w.mp->height, 9, sizeof(w.mp->height));
    UT_ASSERT_MSG(mapRead(shipped, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE,
                  "mapRead failed on %s", shipped);
    UT_ASSERT_MSG(mapHasHeights(&w.mp) == FALSE,
                  "a map with no height chunk read with heights");

    /* Written back, it carries no chunk. */
    UT_ASSERT(utScratchPath(path, sizeof(path), "flat.map"));
    UT_ASSERT(mapWrite(path, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE);
    file = mhReadFile(path, &fileLen);
    UT_ASSERT(file != NULL);
    UT_ASSERT(boloMapBodyLength(file, fileLen, &body));
    UT_ASSERT_MSG(body == fileLen,
                  "a flat map wrote %lu bytes after its body",
                  (unsigned long) (fileLen - body));
    UT_ASSERT(!boloMapFindChunk(file, fileLen, BOLO_MAP_HEIGHT_CHUNK_MAGIC,
                                &at, &len));
    free(file);

    /* And its compressed form is the structs and the terrain, nothing more. */
    blob = (BYTE *) malloc(MAP_COMPRESSED_MAX_SIZE);
    raw = (BYTE *) malloc(MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN);
    UT_ASSERT(blob != NULL && raw != NULL);
    blobLen = mapSaveCompressedMap(&w.mp, &w.pb, &w.bs, &w.ss, blob,
                                   MAP_COMPRESSED_MAX_SIZE);
    UT_ASSERT(blobLen > 0);
    rawLen = MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN;
    UT_ASSERT(uncompress(raw, &rawLen, blob, (uLong) blobLen) == Z_OK);
    UT_ASSERT_MSG(rawLen == MAP_UNCOMPRESSED_SIZE,
                  "a flat map's compressed form unpacks to %lu bytes, not %d",
                  (unsigned long) rawLen, (int) MAP_UNCOMPRESSED_SIZE);

    memset(w.mp->height, 9, sizeof(w.mp->height));
    UT_ASSERT(mapLoadCompressedMap(&w.mp, &w.pb, &w.bs, &w.ss, blob,
                                   blobLen) == TRUE);
    UT_ASSERT_MSG(mapHasHeights(&w.mp) == FALSE,
                  "a flat compressed map loaded with heights");
    free(raw);
    free(blob);
    mhDestroy(&w);
    return 0;
}

int run_map_height_blob_round_trip(void) {
    MhWorld w, r;
    BYTE   *blob;
    BYTE   *raw;
    BYTE   *bent;
    uLongf  rawLen;
    uLongf  bentLen;
    int     blobLen;
    int     rc;

    blob = (BYTE *) malloc(MAP_COMPRESSED_MAX_SIZE);
    raw = (BYTE *) malloc(MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN);
    bent = (BYTE *) malloc(MAP_COMPRESSED_MAX_SIZE);
    UT_ASSERT(blob != NULL && raw != NULL && bent != NULL);

    mhCreate(&w);
    mhPaint(&w, MH_LEFT, MH_TOP);
    blobLen = mapSaveCompressedMap(&w.mp, &w.pb, &w.bs, &w.ss, blob,
                                   MAP_COMPRESSED_MAX_SIZE);
    UT_ASSERT_MSG(blobLen > 0, "a map with heights did not compress");
    mhDestroy(&w);

    mhCreate(&r);
    UT_ASSERT_MSG(mapLoadCompressedMap(&r.mp, &r.pb, &r.bs, &r.ss, blob,
                                       blobLen) == TRUE,
                  "a compressed map with heights did not load");
    rc = mhCheckPatch(&r, MH_LEFT, MH_TOP, "compressed map");
    if (rc != 0) {
        return rc;
    }

    /* A stream one byte short of the whole height array, and one a byte
       over, are neither a flat map nor one with heights. */
    rawLen = MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN;
    UT_ASSERT(uncompress(raw, &rawLen, blob, (uLong) blobLen) == Z_OK);
    UT_ASSERT(rawLen == MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN);

    bentLen = MAP_COMPRESSED_MAX_SIZE;
    UT_ASSERT(compress(bent, &bentLen, raw, rawLen - 1) == Z_OK);
    UT_ASSERT_MSG(mapLoadCompressedMap(&r.mp, &r.pb, &r.bs, &r.ss, bent,
                                       (int) bentLen) == FALSE,
                  "a height array one byte short was accepted");
    UT_ASSERT_MSG(mapHasHeights(&r.mp) == FALSE,
                  "a refused stream left heights behind");

    bentLen = MAP_COMPRESSED_MAX_SIZE;
    UT_ASSERT(compress(bent, &bentLen, raw, MAP_UNCOMPRESSED_SIZE + 1) ==
              Z_OK);
    UT_ASSERT_MSG(mapLoadCompressedMap(&r.mp, &r.pb, &r.bs, &r.ss, bent,
                                       (int) bentLen) == FALSE,
                  "one byte past the terrain was accepted");

    mhDestroy(&r);
    free(bent);
    free(raw);
    free(blob);
    return 0;
}

/* Heights for a sim that is already up: a ramp over the middle of the map,
 * and the per-client copies taken again as a map load takes them. */
static void mhRaiseSim(ServerSim *sim) {
    int x, y;

    for (x = 60; x < 200; x++) {
        for (y = 60; y < 200; y++) {
            mapSetHeight(&sim->sim.mp, (BYTE) x, (BYTE) y,
                         (BYTE) (1 + ((x + 2 * y) % 97)));
        }
    }
    serverSimShadowSeedAll(sim);
}

/* Whether the client holds exactly the server's heights. */
static bool mhClientMatches(ServerSim *sim, ClientSim *cs) {
    const uint8_t *client = clientSimGetMapHeights(cs);

    return client != NULL &&
           memcmp(client, mapGetHeights(&sim->sim.mp),
                  CLIENT_SIM_HEIGHT_BYTES) == 0;
}

int run_map_height_local_join(void) {
    ServerSim        *sim = ut_make_running_sim("Hill");
    ClientSim        *cs;
    OverviewSnapshot *snap;
    const uint8_t    *heights;
    uint8_t          *copy;
    BYTE              serverCopy[4];
    int               i;

    UT_ASSERT(sim != NULL);
    UT_ASSERT_MSG(!serverSimMapHasHeights(sim),
                  "the test's own map is not flat to start with");

    /* Flat first: the snapshot of a flat map hands back no heights. */
    cs = clientSimAlloc();
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    snap = overviewSnapshotCreate();
    UT_ASSERT(snap != NULL);

    mhRaiseSim(sim);
    UT_ASSERT(serverSimMapHasHeights(sim));
    UT_ASSERT(serverSimGetMapHeight(sim, 100, 100) ==
              (BYTE) (1 + ((100 + 200) % 97)));
    UT_ASSERT(!serverSimCopyMapHeights(sim, serverCopy, sizeof(serverCopy)));

    UT_ASSERT(clientSimConnectLocal(cs, sim, "Hill", "", 0, 0));
    for (i = 0; i < 20 && !mhClientMatches(sim, cs); i++) {
        clientSimNetTick(cs);
    }
    UT_ASSERT_MSG(mhClientMatches(sim, cs),
                  "a client that joined in process does not hold the "
                  "server's heights (its (100,100) is %u)",
                  (unsigned) clientSimGetMapHeight(cs, 100, 100));
    UT_ASSERT(clientSimMapHasHeights(cs));

    copy = (uint8_t *) malloc(CLIENT_SIM_HEIGHT_BYTES);
    UT_ASSERT(copy != NULL);
    UT_ASSERT(!clientSimCopyMapHeights(cs, copy, CLIENT_SIM_HEIGHT_BYTES - 1));
    UT_ASSERT(clientSimCopyMapHeights(cs, copy, CLIENT_SIM_HEIGHT_BYTES));
    UT_ASSERT_MSG(copy[(100 * MAP_ARRAY_SIZE) + 120] ==
                      clientSimGetMapHeight(cs, 100, 120),
                  "the copied array is not indexed [x][y]");

    clientSimFillOverviewSnapshot(cs, snap);
    heights = overviewSnapshotHeights(snap);
    UT_ASSERT_MSG(heights != NULL,
                  "the overview snapshot has no heights on a map with hills");
    UT_ASSERT(memcmp(heights, copy, CLIENT_SIM_HEIGHT_BYTES) == 0);

    /* The map goes flat under the same snapshot: the next fill has none. */
    mapClearHeights(&clientSimGetGameSim(cs)->mp);
    clientSimFillOverviewSnapshot(cs, snap);
    UT_ASSERT_MSG(overviewSnapshotHeights(snap) == NULL,
                  "the overview snapshot still has heights on a flat map");
    UT_ASSERT(overviewSnapshotHeights(NULL) == NULL);

    free(copy);
    overviewSnapshotDestroy(snap);
    clientSimDestroy(cs);
    serverSimDestroy(sim);
    return 0;
}

static void mhLoopbackSetup(LoopbackHarness *h, void *user) {
    (void) user;
    mhRaiseSim(h->sim);
}

static bool mhLoopbackHasHeights(LoopbackHarness *h, void *user) {
    (void) user;
    return mhClientMatches(h->sim, h->cs);
}

int run_map_height_udp_join(void) {
    LoopbackHarness h;
    int             pumps;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartPrepared(&h, "Hill", false, NULL, 7,
                                      mhLoopbackSetup, NULL)) {
        loopbackHarnessStop(&h);
        fprintf(stderr, "  FAIL: the loopback harness did not start\n");
        return 1;
    }
    pumps = loopbackHarnessPumpUntil(&h, 1500, mhLoopbackHasHeights, NULL);
    if (!mhClientMatches(h.sim, h.cs)) {
        fprintf(stderr, "  FAIL: after %d pumps a client that joined over "
                "UDP does not hold the server's heights (its (100,100) is "
                "%u)\n", pumps,
                (unsigned) clientSimGetMapHeight(h.cs, 100, 100));
        loopbackHarnessStop(&h);
        return 1;
    }
    loopbackHarnessStop(&h);
    return 0;
}

/* ── The generator's hills ───────────────────────────────────────────── */

static void mhGenerate(MhWorld *w, int hills) {
    MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_NATURAL);

    cfg.seed = 12345;
    cfg.hills = hills;
    mhCreate(w);
    mapGenRun(w->mp, w->bs, w->pb, w->ss, &cfg);
}

/* Whether (x, y) stands no more than `step` above its lowest neighbour. */
static bool mhGentle(MhWorld *w, int x, int y, int step) {
    int dx, dy;
    int lowest = 255;

    for (dx = -1; dx <= 1; dx++) {
        for (dy = -1; dy <= 1; dy++) {
            int h = mapGetHeight(&w->mp, (BYTE) (x + dx), (BYTE) (y + dy));
            if (h < lowest) {
                lowest = h;
            }
        }
    }
    return mapGetHeight(&w->mp, (BYTE) x, (BYTE) y) <= lowest + step;
}

int run_map_height_mapgen(void) {
    MhWorld flat, a, b;
    int     x, y, i;
    int     land = 0;
    int     raised = 0;
    int     tallest = 0;

    /* No hills asked for: a flat map, as every generated map was. */
    mhGenerate(&flat, 0);
    UT_ASSERT_MSG(mapHasHeights(&flat.mp) == FALSE,
                  "a config with hills 0 generated heights");

    /* Hills leave the terrain and the items exactly where they were, and
       the same seed gives the same heights twice. */
    mhGenerate(&a, 5);
    mhGenerate(&b, 5);
    UT_ASSERT(mapHasHeights(&a.mp) == TRUE);
    UT_ASSERT_MSG(memcmp(a.mp->mapItem, flat.mp->mapItem,
                         sizeof(a.mp->mapItem)) == 0,
                  "asking for hills changed the terrain");
    UT_ASSERT(a.pb->numPills == flat.pb->numPills &&
              a.bs->numBases == flat.bs->numBases &&
              a.ss->numStarts == flat.ss->numStarts);
    UT_ASSERT_MSG(memcmp(a.mp->height, b.mp->height,
                         sizeof(a.mp->height)) == 0,
                  "one seed gave two different sets of heights");

    for (x = 1; x < MAP_ARRAY_SIZE - 1; x++) {
        for (y = 1; y < MAP_ARRAY_SIZE - 1; y++) {
            BYTE t = a.mp->mapItem[x][y];
            int  h = mapGetHeight(&a.mp, (BYTE) x, (BYTE) y);

            if (t == DEEP_SEA || t == RIVER || t == BOAT) {
                UT_ASSERT_MSG(h == 0, "water at (%d,%d) is at height %d", x,
                              y, h);
                continue;
            }
            land++;
            if (h > 0) {
                raised++;
            }
            if (h > tallest) {
                tallest = h;
            }
            if (t == ROAD || t == BUILDING || t == HALFBUILDING) {
                UT_ASSERT_MSG(mhGentle(&a, x, y, 1),
                              "the road or building at (%d,%d) stands more "
                              "than 1 above the ground beside it", x, y);
            }
        }
    }
    UT_ASSERT_MSG(land > 0 && raised * 2 > land,
                  "only %d of %d land squares were raised", raised, land);
    UT_ASSERT_MSG(tallest >= 3 * MAP_HEIGHT_PER_WALL,
                  "the tallest hill is %d, under three walls", tallest);

    for (i = 0; i < a.bs->numBases; i++) {
        UT_ASSERT_MSG(mhGentle(&a, a.bs->item[i].x, a.bs->item[i].y, 1),
                      "base %d is on steep ground", i);
    }
    for (i = 0; i < a.pb->numPills; i++) {
        UT_ASSERT_MSG(mhGentle(&a, a.pb->item[i].x, a.pb->item[i].y, 1),
                      "pillbox %d is on steep ground", i);
    }
    for (i = 0; i < a.ss->numStarts; i++) {
        UT_ASSERT_MSG(mhGentle(&a, a.ss->item[i].x, a.ss->item[i].y, 1),
                      "start %d is on steep ground", i);
    }

    mhDestroy(&b);
    mhDestroy(&a);
    mhDestroy(&flat);
    return 0;
}

/* The committed map with hills reads with them, and its water is flat. */
int run_map_height_fixture(void) {
    MhWorld w;
    char    path[1024];
    int     x, y;
    int     tallest = 0;

    snprintf(path, sizeof(path), "%s/hills_small.map", WB_MAP_FIXTURE_DIR);
    mhCreate(&w);
    UT_ASSERT_MSG(mapRead(path, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE,
                  "mapRead failed on %s", path);
    UT_ASSERT_MSG(mapHasHeights(&w.mp) == TRUE, "%s read flat", path);
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            BYTE t = w.mp->mapItem[x][y];
            int  h = mapGetHeight(&w.mp, (BYTE) x, (BYTE) y);

            if (t == DEEP_SEA || t == RIVER || t == BOAT) {
                UT_ASSERT_MSG(h == 0, "water at (%d,%d) is at height %d", x,
                              y, h);
            }
            if (h > tallest) {
                tallest = h;
            }
        }
    }
    UT_ASSERT_MSG(tallest >= MAP_HEIGHT_PER_WALL,
                  "the fixture's tallest hill is %d, under one wall", tallest);
    mhDestroy(&w);
    return 0;
}
