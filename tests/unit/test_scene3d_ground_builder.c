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

/*********************************************************
 * The 3D view's ground builder on threads of its own
 * (Scene3dGroundBuilder in scene3d_ground.c): a chunk it
 * builds is the chunk scene3dGroundBuildChunkImages builds
 * from the same map, byte for byte, through a series of
 * changes made while builds are under way, with a model
 * builder that gives some models images and fails others,
 * and that model builder is only ever called on the thread
 * that drives the builder. Forgetting lets go of the memory
 * the builds' meshes grew to, but not of a build the caller
 * holds, and the kept models are held to a cap by letting go
 * of those used longest ago.
 *
 *   - scene3d_ground_builder_threads: a builder told to build
 *     on more threads has eight more builds in hand for each,
 *     builds them as on its own threads, and told to go back
 *     has its own number in hand again once the builds past
 *     it are given back; a builder made with none keeps none.
 *********************************************************/

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_thread.h>
#include <SDL3/SDL_timer.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"

/* The block of chunks the case builds: three by three, away from the map's
 * edge, all of it seen and live. */
#define BX 2
#define BY 3
#define BLOCK 3
#define SX0 (BX * SCENE3D_CHUNK_SQUARES)
#define SY0 (BY * SCENE3D_CHUNK_SQUARES)
#define SIDE (BLOCK * SCENE3D_CHUNK_SQUARES)

/* How many rounds of changes, and how many squares each changes. */
#define ROUNDS 18
#define CHANGES 5

#define LIVE (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)

typedef struct FakeModels {
    SDL_ThreadID thread; /* the one it may be called on */
    int          calls;
    int          elsewhere; /* calls on any other thread */
} FakeModels;

/* A model builder in the manner of a skin's: pillboxes and bases with an
 * image of their own, trees of the even variants with one and the odd ones
 * left to the built-in forms, and the rest the built-in models. */
static bool fakeModel(void *ctx, Scene3dMesh *out, int kind, int param,
                      const uint8_t colour[4], unsigned *image) {
    FakeModels *f = (FakeModels *)ctx;
    f->calls++;
    if (SDL_GetCurrentThreadID() != f->thread) f->elsewhere++;
    if (image != NULL) *image = 0;
    if (kind == SCENE3D_MODEL_TREE || kind == SCENE3D_GLTF_TREE_FAR ||
        kind == SCENE3D_GLTF_TREE_FAR_TRUNK || kind == SCENE3D_GLTF_TREE_TOP) {
        unsigned variant = (unsigned)param;
        if (variant & 1u) return false;
        if (image != NULL) *image = 11;
        if (kind == SCENE3D_MODEL_TREE) return scene3dModelTree(out, variant);
        if (kind == SCENE3D_GLTF_TREE_FAR) {
            return scene3dModelTreeFar(out, variant);
        }
        if (kind == SCENE3D_GLTF_TREE_FAR_TRUNK) {
            return scene3dModelTreeFarTrunk(out, variant);
        }
        return scene3dModelTreeTop(out, variant);
    }
    if (kind == SCENE3D_MODEL_PILL && image != NULL) *image = 3;
    if (kind == SCENE3D_MODEL_BASE && image != NULL) *image = 5;
    return scene3dModelBuild(out, (Scene3dModelKind)kind, param, colour);
}

static uint32_t mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

/* A block of varied ground: grass with forest, buildings in rows, a road, a
 * river with a boat, swamp, rubble, craters, pillboxes, bases and mines, on
 * gentle slopes, and the sea along its south side, with a wandering shore. */
static void fillBlock(OverviewMap *om, uint8_t *heights) {
    int x, y;
    memset(om, 0, sizeof(*om));
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = SX0; x < SX0 + SIDE; x++) {
        for (y = SY0; y < SY0 + SIDE; y++) {
            int lx = x - SX0, ly = y - SY0;
            uint32_t h = mix((uint32_t)(x * 977 + y * 131));
            uint8_t tile = GRASS;
            if (lx >= 4 && lx < 14 && ly >= 6 && ly < 18) tile = FOREST;
            if (lx >= 20 && lx < 30 && (ly == 8 || ly == 9 || ly == 30)) {
                tile = BUILDING;
            }
            if (lx >= 36 && lx < 42 && ly >= 20 && ly < 26) tile = FOREST;
            if (ly == 24 && lx >= 14 && lx < 40) tile = ROAD;
            if (lx == 33 || lx == 34) tile = RIVER;
            if (lx == 33 && ly == 12) tile = BOAT;
            if (lx == 33 && ly == 24) tile = ROAD_WATER1;
            if (lx >= 2 && lx < 6 && ly >= 36 && ly < 42) tile = SWAMP;
            if (ly >= 43 + (int)((x / 3) % 3) && lx != 33 && lx != 34) {
                tile = DEEP_SEA_SOLID;
            }
            if (h % 41 == 0 && tile == GRASS) tile = RUBBLE;
            if (h % 53 == 0 && tile == GRASS) tile = CRATER;
            om->tile[x][y] = tile;
            om->flags[x][y] = LIVE;
            if (h % 61 == 0 && tile == GRASS) om->flags[x][y] |= OVERVIEW_F_MINE;
            SCENE3D_HEIGHT_AT(heights, x, y) =
                (uint8_t)(8 + (lx / 6) % 3 + (ly / 9) % 2);
        }
    }
    om->tile[SX0 + 18][SY0 + 18] = PILL_EVIL_15;
    om->tile[SX0 + 15][SY0 + 31] = PILL_GOOD_15;
    om->tile[SX0 + 26][SY0 + 40] = BASE_EVIL;
    om->tile[SX0 + 40][SY0 + 6] = BASE_NEUTRAL;
}

/* Changes a square the way a shell landing on it might, picked by n. */
static void changeOne(OverviewMap *om, int n) {
    uint32_t h = mix((uint32_t)n * 2654435761u + 17u);
    int x = SX0 + (int)(h % SIDE), y = SY0 + (int)((h >> 8) % SIDE);
    uint8_t *tile = &om->tile[x][y];
    switch (*tile) {
        case BUILDING: *tile = HALFBUILDING; break;
        case HALFBUILDING: *tile = RUBBLE; break;
        case FOREST: *tile = GRASS; break;
        case GRASS: *tile = (h >> 20) % 3 == 0 ? FOREST : CRATER; break;
        case RUBBLE:
        case ROAD: *tile = CRATER; break;
        default:
            /* A pillbox loses armour, a base changes hands, anything else
             * has a mine laid on it or taken off. */
            if (*tile == PILL_EVIL_15) {
                *tile = PILL_EVIL_14;
            } else if (*tile >= PILL_EVIL_14 && *tile < PILL_EVIL_0) {
                (*tile)++;
            } else if (*tile == BASE_EVIL) {
                *tile = BASE_GOOD;
            } else {
                om->flags[x][y] ^= OVERVIEW_F_MINE;
            }
            break;
    }
}

static bool meshSame(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           (a->vertCount == 0 ||
            memcmp(a->verts, b->verts,
                   a->vertCount * sizeof(Scene3dVertex)) == 0) &&
           (a->indexCount == 0 ||
            memcmp(a->indices, b->indices,
                   a->indexCount * sizeof(uint32_t)) == 0);
}

/* Whether a build equals the chunk built from scratch from om. */
static bool builtSame(Scene3dGroundSeen *seen, const Scene3dGroundBuilt *built,
                      const OverviewMap *om, const uint8_t *heights,
                      Scene3dMesh *scratch, Scene3dGroundImages *images) {
    int i;
    if (!scene3dGroundBuildChunkImages(seen, scratch, images, om, NULL,
                                       heights, built->chunkX, built->chunkY,
                                       SCENE3D_GROUND_STYLE_PAINTED)) {
        return false;
    }
    if (!meshSame(scratch, &built->mesh)) return false;
    if (built->meshHash != scene3dGroundMeshHash(scratch)) return false;
    if (images->count != built->images.count) return false;
    for (i = 0; i < images->count; i++) {
        if (images->image[i] != built->images.image[i]) return false;
        if (!meshSame(&images->mesh[i], &built->images.mesh[i])) return false;
        if (built->imageHash[i] != scene3dGroundMeshHash(&images->mesh[i])) {
            return false;
        }
    }
    return true;
}

/* What a prepare function makes: a count of the vertices, to see it is
 * called for each mesh and given back. */
static SDL_AtomicInt gPrepared;

static void *countPrepare(void *ctx, const Scene3dMesh *mesh) {
    uint32_t *n = (uint32_t *)malloc(sizeof(*n));
    (void)ctx;
    if (n != NULL) {
        *n = mesh->vertCount;
        SDL_AddAtomicInt(&gPrepared, 1);
    }
    return n;
}

static void countUnprepare(void *ctx, void *prepared) {
    (void)ctx;
    if (prepared != NULL) SDL_AddAtomicInt(&gPrepared, -1);
    free(prepared);
}

/* One run of the case with a builder of `threads` threads. */
static int runBuilder(int threads) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    OverviewMap *started = (OverviewMap *)calloc(SCENE3D_CHUNK_COUNT,
                                                 sizeof(*started));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundBuilder *builder = scene3dGroundBuilderCreate(threads);
    uint8_t dirty[SCENE3D_CHUNK_COUNT], building[SCENE3D_CHUNK_COUNT];
    Scene3dMesh scratch;
    Scene3dGroundImages images;
    FakeModels fake;
    int round, n = 0, i, built = 0, wanted = 0, left;

    UT_ASSERT(om != NULL && started != NULL && heights != NULL &&
              seen != NULL && builder != NULL);
    UT_ASSERT(scene3dGroundBuilderThreads(builder) == threads);
    scene3dMeshInit(&scratch);
    scene3dGroundImagesInit(&images);
    SDL_SetAtomicInt(&gPrepared, 0);
    scene3dGroundBuilderSetPrepare(builder, countPrepare, countUnprepare,
                                   NULL);
    fake.thread = SDL_GetCurrentThreadID();
    fake.calls = 0;
    fake.elsewhere = 0;

    /* A record as the game's view sets it up, at ultra quality with the
     * small things on the ground, a skin's surfaces and a team colour. */
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetLitByDrawer(seen, true);
    scene3dGroundSeenSetModels(seen, fakeModel, &fake);
    scene3dGroundSeenSetMiniature(seen, true);
    scene3dGroundSeenSetSurfaces(seen, (1u << SCENE3D_SURFACE_ROAD) |
                                           (1u << SCENE3D_SURFACE_ROOF));
    fillBlock(om, heights);
    memset(dirty, 0, sizeof(dirty));
    memset(building, 0, sizeof(building));
    scene3dGroundSync(seen, om, dirty);
    scene3dGroundSeenSetDetail(seen, true);
    {
        Scene3dGroundItemColour team = {SX0 + 26, SY0 + 40, {30, 60, 220, 255}};
        scene3dGroundSeenSetItemColours(seen, &team, 1, dirty);
    }

    /* The first build of every chunk on this thread, which keeps the models
     * it makes; it is the chunk built from scratch. */
    for (i = 0; i < SCENE3D_CHUNK_COUNT; i++) {
        Scene3dMesh now;
        Scene3dGroundImages nowImages;
        int k;
        if (!dirty[i]) continue;
        scene3dMeshInit(&now);
        scene3dGroundImagesInit(&nowImages);
        UT_ASSERT(scene3dGroundBuilderBuildNow(
            builder, seen, &now, &nowImages, om, NULL, heights,
            i % SCENE3D_CHUNKS_ACROSS, i / SCENE3D_CHUNKS_ACROSS,
            SCENE3D_GROUND_STYLE_PAINTED));
        UT_ASSERT(scene3dGroundBuildChunkImages(
            seen, &scratch, &images, om, NULL, heights,
            i % SCENE3D_CHUNKS_ACROSS, i / SCENE3D_CHUNKS_ACROSS,
            SCENE3D_GROUND_STYLE_PAINTED));
        UT_ASSERT(meshSame(&now, &scratch));
        UT_ASSERT(nowImages.count == images.count);
        for (k = 0; k < images.count; k++) {
            UT_ASSERT(nowImages.image[k] == images.image[k]);
            UT_ASSERT(meshSame(&nowImages.mesh[k], &images.mesh[k]));
        }
        scene3dMeshFree(&now);
        scene3dGroundImagesFree(&nowImages);
        dirty[i] = 0;
    }

    /* Rounds of changes. Each round the map changes, the record is synced,
     * every chunk it marks is started and the map changes again before any
     * build is taken, so a build is checked against the map as it was when
     * it was started. */
    for (round = 0; round <= ROUNDS; round++) {
        int k;
        if (round < ROUNDS) {
            for (k = 0; k < CHANGES; k++) changeOne(om, n++);
        }
        if (round == ROUNDS / 2) {
            /* A pillbox whose armour no build has had yet, and a new team
             * colour: models the builder must make before it can build. */
            om->tile[SX0 + 18][SY0 + 18] = PILL_EVIL_14 + 8;
            Scene3dGroundItemColour team = {SX0 + 26, SY0 + 40,
                                            {200, 60, 20, 255}};
            scene3dGroundSeenSetItemColours(seen, &team, 1, dirty);
        }
        scene3dGroundSync(seen, om, dirty);
        for (i = 0; i < SCENE3D_CHUNK_COUNT; i++) {
            if (!dirty[i] || building[i]) continue;
            if (!scene3dGroundBuilderStart(builder, seen, om, NULL, heights,
                                           i % SCENE3D_CHUNKS_ACROSS,
                                           i / SCENE3D_CHUNKS_ACROSS,
                                           SCENE3D_GROUND_STYLE_PAINTED,
                                           true)) {
                break;
            }
            memcpy(&started[i], om, sizeof(*om));
            building[i] = 1;
            dirty[i] = 0;
        }
        if (round < ROUNDS) changeOne(om, n++);
        /* Takes what is finished, waiting for all of it on the last round
         * and before the round that changes the record, since the builds
         * are checked against the record as it is. */
        bool drain = round == ROUNDS || round + 1 == ROUNDS / 2;
        do {
            Scene3dGroundBuilt *b;
            while ((b = scene3dGroundBuilderTake(builder)) != NULL) {
                int index = SCENE3D_CHUNK_INDEX(b->chunkX, b->chunkY);
                UT_ASSERT(building[index]);
                building[index] = 0;
                if (b->ok) {
                    UT_ASSERT(builtSame(seen, b, &started[index], heights,
                                        &scratch, &images));
                    UT_ASSERT(b->meshPrepared != NULL);
                    UT_ASSERT(*(uint32_t *)b->meshPrepared == b->mesh.vertCount);
                    built++;
                } else {
                    /* Wanted a model: it has been made, and the chunk is
                     * built again. */
                    UT_ASSERT(b->wanted);
                    UT_ASSERT(threads > 0);
                    dirty[index] = 1;
                    wanted++;
                }
                scene3dGroundBuilderGive(builder, b);
            }
            left = 0;
            for (i = 0; i < SCENE3D_CHUNK_COUNT; i++) left += building[i];
            if (left > 0 && drain) SDL_Delay(1);
        } while (left > 0 && drain);
    }
    /* What came back wanting a model is built once more, from the map as it
     * is now. */
    scene3dGroundSync(seen, om, dirty);
    for (i = 0; i < SCENE3D_CHUNK_COUNT; i++) {
        bool done = !dirty[i];
        while (!done) {
            Scene3dGroundBuilt *b;
            UT_ASSERT(scene3dGroundBuilderStart(
                builder, seen, om, NULL, heights, i % SCENE3D_CHUNKS_ACROSS,
                i / SCENE3D_CHUNKS_ACROSS, SCENE3D_GROUND_STYLE_PAINTED,
                true));
            while ((b = scene3dGroundBuilderTake(builder)) == NULL) {
                SDL_Delay(1);
            }
            if (b->ok) {
                UT_ASSERT(builtSame(seen, b, om, heights, &scratch, &images));
                built++;
                done = true;
            } else {
                /* A model no build had yet, made now: once more. */
                UT_ASSERT(b->wanted && threads > 0);
                wanted++;
            }
            scene3dGroundBuilderGive(builder, b);
        }
        dirty[i] = 0;
    }

    /* Every chunk of the block was built through the builder at least
     * once, the model builder never ran on another thread, the new pillbox
     * and colour were wanted on threads, and what was prepared was all
     * taken back. */
    UT_ASSERT(built >= BLOCK * BLOCK);
    UT_ASSERT(fake.calls > 0);
    UT_ASSERT(fake.elsewhere == 0);
    UT_ASSERT(threads == 0 || wanted > 0);
    UT_ASSERT(SDL_GetAtomicInt(&gPrepared) == 0);

    /* The builds' meshes hold the memory they grew to. A build the caller
     * holds keeps its meshes through a forget; once given back, a forget
     * lets them go with the rest. */
    UT_ASSERT(scene3dGroundBuilderBuildBytes(builder) > 0);
    {
        Scene3dGroundBuilt *b;
        uint32_t verts;
        uint64_t hash;
        UT_ASSERT(scene3dGroundBuilderStart(builder, seen, om, NULL, heights,
                                            BX, BY,
                                            SCENE3D_GROUND_STYLE_PAINTED, true));
        while ((b = scene3dGroundBuilderTake(builder)) == NULL) SDL_Delay(1);
        verts = b->mesh.vertCount;
        hash = scene3dGroundMeshHash(&b->mesh);
        scene3dGroundBuilderForget(builder);
        UT_ASSERT(b->mesh.verts != NULL && b->mesh.vertCount == verts);
        UT_ASSERT(scene3dGroundMeshHash(&b->mesh) == hash);
        UT_ASSERT(scene3dGroundBuilderBuildBytes(builder) > 0);
        scene3dGroundBuilderGive(builder, b);
        scene3dGroundBuilderForget(builder);
        UT_ASSERT(scene3dGroundBuilderBuildBytes(builder) == 0);
    }

    /* A builder started and forgotten leaves nothing in hand, and its
     * meshes hold no memory. */
    UT_ASSERT(scene3dGroundBuilderStart(builder, seen, om, NULL, heights, BX,
                                        BY, SCENE3D_GROUND_STYLE_PAINTED,
                                        true));
    scene3dGroundBuilderForget(builder);
    UT_ASSERT(scene3dGroundBuilderTake(builder) == NULL);
    UT_ASSERT(scene3dGroundBuilderBusy(builder) == 0);
    UT_ASSERT(SDL_GetAtomicInt(&gPrepared) == 0);
    UT_ASSERT(scene3dGroundBuilderBuildBytes(builder) == 0);
    {
        size_t keptBytes = 1;
        UT_ASSERT(scene3dGroundBuilderModels(builder, &keptBytes) == 0);
        UT_ASSERT(keptBytes == 0);
    }

    /* A forgotten builder builds as before. */
    {
        Scene3dGroundBuilt *b;
        UT_ASSERT(scene3dGroundBuilderStart(builder, seen, om, NULL, heights,
                                            BX + 1, BY + 1,
                                            SCENE3D_GROUND_STYLE_PAINTED, true));
        while ((b = scene3dGroundBuilderTake(builder)) == NULL) SDL_Delay(1);
        if (b->ok) {
            UT_ASSERT(builtSame(seen, b, om, heights, &scratch, &images));
        } else {
            UT_ASSERT(b->wanted && threads > 0);
        }
        scene3dGroundBuilderGive(builder, b);
    }

    scene3dGroundBuilderDestroy(builder);
    scene3dMeshFree(&scratch);
    scene3dGroundImagesFree(&images);
    free(seen);
    free(heights);
    free(started);
    free(om);
    return 0;
}

/* Builds a chunk on this thread with the builder's kept models and checks
 * it is the chunk built from scratch. *made is how many models the builder
 * had made for it. */
static int buildNowSame(Scene3dGroundBuilder *builder, Scene3dGroundSeen *seen,
                        const OverviewMap *om, const uint8_t *heights, int cx,
                        int cy, Scene3dMesh *scratch,
                        Scene3dGroundImages *images, const FakeModels *fake,
                        int *made) {
    Scene3dMesh now;
    Scene3dGroundImages nowImages;
    int k, before = fake->calls;
    scene3dMeshInit(&now);
    scene3dGroundImagesInit(&nowImages);
    UT_ASSERT(scene3dGroundBuilderBuildNow(builder, seen, &now, &nowImages, om,
                                           NULL, heights, cx, cy,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    *made = fake->calls - before;
    UT_ASSERT(scene3dGroundBuildChunkImages(seen, scratch, images, om, NULL,
                                            heights, cx, cy,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(meshSame(&now, scratch));
    UT_ASSERT(nowImages.count == images->count);
    for (k = 0; k < images->count; k++) {
        UT_ASSERT(nowImages.image[k] == images->image[k]);
        UT_ASSERT(meshSame(&nowImages.mesh[k], &images->mesh[k]));
    }
    scene3dMeshFree(&now);
    scene3dGroundImagesFree(&nowImages);
    return 0;
}

/* The cap on the kept models' bytes: those used longest ago are let go, a
 * chunk that wants one let go has it made again, on this thread, and comes
 * out the same. P is the chunk with the evil pillbox, Q the one with the
 * neutral base and the boat. */
static int runModelCap(int threads) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundBuilder *builder = scene3dGroundBuilderCreate(threads);
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    const int px = BX + 1, py = BY + 1, qx = BX + 2, qy = BY;
    Scene3dMesh scratch;
    Scene3dGroundImages images;
    FakeModels fake;
    size_t bytesP = 0, bytesPQ = 0, bytes = 0;
    int countPQ, count, calls, tries, made = 0;

    UT_ASSERT(om != NULL && heights != NULL && seen != NULL && builder != NULL);
    scene3dMeshInit(&scratch);
    scene3dGroundImagesInit(&images);
    fake.thread = SDL_GetCurrentThreadID();
    fake.calls = 0;
    fake.elsewhere = 0;
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetLitByDrawer(seen, true);
    scene3dGroundSeenSetModels(seen, fakeModel, &fake);
    scene3dGroundSeenSetMiniature(seen, true);
    fillBlock(om, heights);
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundSync(seen, om, dirty);

    /* P, then Q: Q keeps models P has not. */
    UT_ASSERT(buildNowSame(builder, seen, om, heights, px, py, &scratch,
                           &images, &fake, &made) == 0);
    scene3dGroundBuilderModels(builder, &bytesP);
    UT_ASSERT(buildNowSame(builder, seen, om, heights, qx, qy, &scratch,
                           &images, &fake, &made) == 0);
    countPQ = scene3dGroundBuilderModels(builder, &bytesPQ);
    UT_ASSERT(bytesP > 0 && bytesPQ > bytesP);

    /* P again, from its kept models alone, which are then the ones used
     * last. */
    UT_ASSERT(buildNowSame(builder, seen, om, heights, px, py, &scratch,
                           &images, &fake, &made) == 0);
    UT_ASSERT(made == 0);

    /* A cap below what is kept lets go of Q's own models first, and only as
     * many as take the kept models under it. */
    scene3dGroundBuilderSetModelBytes(builder, bytesPQ - 1);
    count = scene3dGroundBuilderModels(builder, &bytes);
    UT_ASSERT(bytes <= bytesPQ - 1);
    UT_ASSERT(bytes >= bytesP);
    UT_ASSERT(count < countPQ);
    UT_ASSERT(buildNowSame(builder, seen, om, heights, px, py, &scratch,
                           &images, &fake, &made) == 0);
    UT_ASSERT(made == 0);

    /* Q on the builder: on threads it comes back wanting what was let go,
     * which is made on this thread, and is then built as from scratch;
     * without threads it is made as the chunk is built. */
    calls = 0;
    for (tries = 0; tries < 8; tries++) {
        Scene3dGroundBuilt *b;
        bool ok;
        int before = fake.calls;
        UT_ASSERT(scene3dGroundBuilderStart(builder, seen, om, NULL, heights,
                                            qx, qy,
                                            SCENE3D_GROUND_STYLE_PAINTED, true));
        while ((b = scene3dGroundBuilderTake(builder)) == NULL) SDL_Delay(1);
        calls += fake.calls - before;
        ok = b->ok;
        if (ok) {
            UT_ASSERT(builtSame(seen, b, om, heights, &scratch, &images));
        } else {
            UT_ASSERT(b->wanted && threads > 0);
        }
        scene3dGroundBuilderGive(builder, b);
        if (ok) break;
    }
    UT_ASSERT(tries < 8);
    UT_ASSERT(threads == 0 || tries > 0);
    UT_ASSERT(calls > 0);
    UT_ASSERT(fake.elsewhere == 0);

    /* Held to the cap all along, but for a single model larger than it. */
    count = scene3dGroundBuilderModels(builder, &bytes);
    UT_ASSERT(bytes <= bytesPQ - 1 || count == 1);

    /* The builder's own cap again keeps everything. */
    scene3dGroundBuilderSetModelBytes(builder, 0);
    UT_ASSERT(buildNowSame(builder, seen, om, heights, px, py, &scratch,
                           &images, &fake, &made) == 0);
    UT_ASSERT(buildNowSame(builder, seen, om, heights, qx, qy, &scratch,
                           &images, &fake, &made) == 0);
    count = scene3dGroundBuilderModels(builder, &bytes);
    UT_ASSERT(count == countPQ && bytes == bytesPQ);

    scene3dGroundBuilderDestroy(builder);
    scene3dMeshFree(&scratch);
    scene3dGroundImagesFree(&images);
    free(seen);
    free(heights);
    free(om);
    return 0;
}

int run_scene3d_ground_builder(void) {
    int threads[3] = {2, 1, 0};
    int i;
    for (i = 0; i < 3; i++) {
        int rc = runBuilder(threads[i]);
        if (rc != 0) return rc;
        rc = runModelCap(threads[i]);
        if (rc != 0) return rc;
    }
    return 0;
}

/* Starts builds of the block's chunks in turn until the builder has no room,
 * or most have been started; how many were. */
static int startUntilFull(Scene3dGroundBuilder *builder, Scene3dGroundSeen *seen,
                          const OverviewMap *om, const uint8_t *heights,
                          int most) {
    int n = 0;
    while (n < most) {
        int c = n % (BLOCK * BLOCK);
        if (!scene3dGroundBuilderStart(builder, seen, om, NULL, heights,
                                       BX + c % BLOCK, BY + c / BLOCK,
                                       SCENE3D_GROUND_STYLE_PAINTED, true)) {
            break;
        }
        n++;
    }
    return n;
}

/* Waits for every build to finish, then takes count of them, the first
 * started first, checks each against the chunk built from scratch, and gives
 * back all but the first keepCount, which go in keep. */
static int takeBuilt(Scene3dGroundBuilder *builder, Scene3dGroundSeen *seen,
                     const OverviewMap *om, const uint8_t *heights, int count,
                     Scene3dGroundBuilt **keep, int keepCount,
                     Scene3dMesh *scratch, Scene3dGroundImages *images) {
    int i;
    while (scene3dGroundBuilderBusy(builder) > 0) SDL_Delay(1);
    for (i = 0; i < count; i++) {
        Scene3dGroundBuilt *b = scene3dGroundBuilderTake(builder);
        UT_ASSERT(b != NULL);
        if (b->ok) {
            UT_ASSERT(builtSame(seen, b, om, heights, scratch, images));
        } else {
            UT_ASSERT(b->wanted);
        }
        if (i < keepCount) {
            keep[i] = b;
        } else {
            scene3dGroundBuilderGive(builder, b);
        }
    }
    return 0;
}

int run_scene3d_ground_builder_threads(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundBuilder *builder = scene3dGroundBuilderCreate(2);
    Scene3dGroundBuilder *none = scene3dGroundBuilderCreate(0);
    Scene3dGroundBuilt *kept[16];
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    Scene3dMesh scratch;
    Scene3dGroundImages images;
    FakeModels fake;
    int i, most;

    UT_ASSERT(om != NULL && heights != NULL && seen != NULL &&
              builder != NULL && none != NULL);
    UT_ASSERT(scene3dGroundBuilderThreads(builder) == 2);
    scene3dMeshInit(&scratch);
    scene3dGroundImagesInit(&images);
    SDL_SetAtomicInt(&gPrepared, 0);
    scene3dGroundBuilderSetPrepare(builder, countPrepare, countUnprepare,
                                   NULL);
    fake.thread = SDL_GetCurrentThreadID();
    fake.calls = 0;
    fake.elsewhere = 0;
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetLitByDrawer(seen, true);
    scene3dGroundSeenSetModels(seen, fakeModel, &fake);
    scene3dGroundSeenSetMiniature(seen, true);
    fillBlock(om, heights);
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundSync(seen, om, dirty);

    /* A builder made with no threads keeps none, whatever it is told. */
    scene3dGroundBuilderSetThreads(none, 4);
    UT_ASSERT(scene3dGroundBuilderThreads(none) == 0);
    scene3dGroundBuilderDestroy(none);

    /* Its own number: eight builds in hand. */
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 8);
    UT_ASSERT(takeBuilt(builder, seen, om, heights, 8, NULL, 0, &scratch,
                        &images) == 0);

    /* Five threads: eight more in hand for each of the three more. */
    scene3dGroundBuilderSetThreads(builder, 5);
    UT_ASSERT(scene3dGroundBuilderThreads(builder) == 5);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 32);
    UT_ASSERT(takeBuilt(builder, seen, om, heights, 32, NULL, 0, &scratch,
                        &images) == 0);
    UT_ASSERT(scene3dGroundBuilderBusy(builder) == 0);

    /* Back to its own number with twelve builds held and twenty finished:
     * the eight it starts in are all held, so none can be started until they
     * come back; the rest go as they come back. */
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 32);
    UT_ASSERT(takeBuilt(builder, seen, om, heights, 12, kept, 12, &scratch,
                        &images) == 0);
    scene3dGroundBuilderSetThreads(builder, 0);
    UT_ASSERT(scene3dGroundBuilderThreads(builder) == 2);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 0);
    for (i = 0; i < 20; i++) {
        Scene3dGroundBuilt *b = scene3dGroundBuilderTake(builder);
        UT_ASSERT(b != NULL);
        UT_ASSERT(!b->ok || builtSame(seen, b, om, heights, &scratch, &images));
        scene3dGroundBuilderGive(builder, b);
    }
    UT_ASSERT(scene3dGroundBuilderTake(builder) == NULL);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 0);
    for (i = 0; i < 12; i++) scene3dGroundBuilderGive(builder, kept[i]);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 8);
    UT_ASSERT(takeBuilt(builder, seen, om, heights, 8, NULL, 0, &scratch,
                        &images) == 0);

    /* As many as it may have, forgotten while they build: nothing is left
     * in hand, and going back lets go of the memory of the builds past its
     * own number. */
    scene3dGroundBuilderSetThreads(builder, 100);
    UT_ASSERT(scene3dGroundBuilderThreads(builder) ==
              SCENE3D_GROUND_THREADS_MAX);
    most = 8 + 8 * (SCENE3D_GROUND_THREADS_MAX - 2);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 1000) == most);
    scene3dGroundBuilderForget(builder);
    UT_ASSERT(scene3dGroundBuilderBusy(builder) == 0);
    UT_ASSERT(scene3dGroundBuilderTake(builder) == NULL);
    UT_ASSERT(scene3dGroundBuilderBuildBytes(builder) == 0);
    scene3dGroundBuilderSetThreads(builder, 1);
    UT_ASSERT(scene3dGroundBuilderThreads(builder) == 2);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 8);
    UT_ASSERT(takeBuilt(builder, seen, om, heights, 8, NULL, 0, &scratch,
                        &images) == 0);

    /* Raised once more and destroyed with builds under way. */
    scene3dGroundBuilderSetThreads(builder, 6);
    UT_ASSERT(startUntilFull(builder, seen, om, heights, 100) == 40);
    scene3dGroundBuilderDestroy(builder);

    /* The model builder ran on this thread alone, and everything prepared
     * was given back. */
    UT_ASSERT(fake.elsewhere == 0);
    UT_ASSERT(SDL_GetAtomicInt(&gPrepared) == 0);
    scene3dMeshFree(&scratch);
    scene3dGroundImagesFree(&images);
    free(seen);
    free(heights);
    free(om);
    return 0;
}
