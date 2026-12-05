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
 * The 3D ground's record for calls that name none: two
 * threads, each with a view's record of its own, made,
 * reset and synced at the same time, as the map preview
 * and the skin preview make their views on threads of
 * their own while the game's view draws. What each thread
 * reads with no record is the record it synced last itself.
 * And a chunk a builder's thread builds goes by the palette
 * its record had when the build was started.
 *********************************************************/

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_ground.h"

#define LAST_ROUNDS 400

/* One thread's view: its record, its map, and the square it puts a wall on
 * and takes it off again. */
typedef struct LastView {
    Scene3dGroundSeen *seen;
    OverviewMap       *om;
    int                mx, my;
    /* The squares of the other views, which never have a wall here. */
    int                otherX[2], otherY[2];
    SDL_AtomicInt     *go;
    int                wrong; /* rounds that read anything but its own */
} LastView;

static OverviewMap *lastMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(om->flags, OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT, sizeof(om->flags));
    return om;
}

/* Whether what a call with no record reads is v's record as it is now. */
static bool lastIsOwn(const LastView *v, uint8_t wallTop) {
    const uint8_t *tops = scene3dGroundTops();
    uint8_t want = v->om->tile[v->mx][v->my] == GRASS ? 0 : wallTop;
    int k;
    if (tops == NULL) return false;
    if (tops[v->mx * MAP_ARRAY_SIZE + v->my] != want) return false;
    for (k = 0; k < 2; k++) {
        if (tops[v->otherX[k] * MAP_ARRAY_SIZE + v->otherY[k]] != 0) {
            return false;
        }
    }
    return scene3dGroundTopsIn(v->seen) == v->seen->tops;
}

static int SDLCALL lastViewMain(void *data) {
    LastView *v = (LastView *)data;
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    uint8_t wallTop = scene3dGroundTopOfTile(BUILD_SINGLE);
    int round;
    while (SDL_GetAtomicInt(v->go) == 0) {
    }
    for (round = 0; round < LAST_ROUNDS; round++) {
        /* Now and then made again from nothing, as a view is when it is
           made or its map changes. */
        if (round % 50 == 0) {
            memset(v->seen, 0, sizeof(*v->seen));
            scene3dGroundSeenReset(v->seen);
        }
        v->om->tile[v->mx][v->my] =
            (uint8_t)(round % 2 == 0 ? BUILD_SINGLE : GRASS);
        memset(dirty, 0, sizeof(dirty));
        scene3dGroundSync(v->seen, v->om, dirty);
        if (!lastIsOwn(v, wallTop)) v->wrong++;
    }
    return 0;
}

int run_scene3d_ground_last_threads(void) {
    LastView view[3];
    SDL_Thread *thread[2];
    SDL_AtomicInt go;
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    uint8_t wallTop = scene3dGroundTopOfTile(BUILD_SINGLE);
    const int squares[3][2] = { { 40, 50 }, { 120, 130 }, { 200, 60 } };
    int i, k;

    /* A wall stands above its square, grass does not. */
    UT_ASSERT(wallTop != 0 && scene3dGroundTopOfTile(GRASS) == 0);
    SDL_SetAtomicInt(&go, 0);
    memset(view, 0, sizeof(view));
    for (i = 0; i < 3; i++) {
        int n = 0;
        view[i].seen = (Scene3dGroundSeen *)calloc(1, sizeof(Scene3dGroundSeen));
        view[i].om = lastMap();
        UT_ASSERT(view[i].seen != NULL && view[i].om != NULL);
        view[i].mx = squares[i][0];
        view[i].my = squares[i][1];
        for (k = 0; k < 3; k++) {
            if (k == i) continue;
            view[i].otherX[n] = squares[k][0];
            view[i].otherY[n] = squares[k][1];
            n++;
        }
        view[i].go = &go;
        scene3dGroundSeenReset(view[i].seen);
    }

    /* This thread's own view, synced with a wall on its square before the
       others start. */
    view[2].om->tile[view[2].mx][view[2].my] = BUILD_SINGLE;
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundSync(view[2].seen, view[2].om, dirty);
    UT_ASSERT(lastIsOwn(&view[2], wallTop));

    for (i = 0; i < 2; i++) {
        thread[i] = SDL_CreateThread(lastViewMain, "ground last", &view[i]);
        UT_ASSERT(thread[i] != NULL);
    }
    SDL_SetAtomicInt(&go, 1);
    for (i = 0; i < 2; i++) SDL_WaitThread(thread[i], NULL);

    /* Each thread read only its own record, every round. */
    UT_ASSERT_MSG(view[0].wrong == 0, "first thread read another's %d times",
                  view[0].wrong);
    UT_ASSERT_MSG(view[1].wrong == 0, "second thread read another's %d times",
                  view[1].wrong);
    /* And what this thread reads is still its own view's, whatever the
       others synced and reset meanwhile. */
    UT_ASSERT(lastIsOwn(&view[2], wallTop));

    /* Reset, its record is no longer what a call with no record reads. */
    scene3dGroundSeenReset(view[2].seen);
    UT_ASSERT(scene3dGroundTops() == NULL);

    for (i = 0; i < 3; i++) {
        free(view[i].seen);
        free(view[i].om);
    }
    return 0;
}

/* The finished build of the chunk started last, waited for. */
static Scene3dGroundBuilt *paletteBuilt(Scene3dGroundBuilder *builder) {
    Scene3dGroundBuilt *built;
    while ((built = scene3dGroundBuilderTake(builder)) == NULL) {
        if (scene3dGroundBuilderBusy(builder) == 0) return NULL;
        SDL_Delay(1);
    }
    return built;
}

/* A chunk built on the builder's thread with the palette its record had
 * when the build was started, while the record is given another palette on
 * the caller's thread before the build is done, as a view is when its look
 * changes: what comes back is built in the first palette throughout. */
int run_scene3d_ground_palette_threads(void) {
    Scene3dGroundSeen *seen =
        (Scene3dGroundSeen *)calloc(1, sizeof(Scene3dGroundSeen));
    OverviewMap *om = lastMap();
    Scene3dGroundBuilder *builder = scene3dGroundBuilderCreate(1);
    Scene3dPalette pal[2];
    uint64_t want[2];
    int p, c, k, round, wrong = 0;

    UT_ASSERT(seen != NULL && om != NULL && builder != NULL);
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, true);
    /* The built-in palette, and every colour of it changed. */
    scene3dPaletteBuiltIn(&pal[0]);
    pal[1] = pal[0];
    for (c = 0; c < SCENE3D_PAL_COLOURS; c++) {
        for (k = 0; k < 3; k++) pal[1].colour[c][k] ^= 0x55;
    }
    /* Each palette's chunk, built with the record left alone. */
    for (p = 0; p < 2; p++) {
        Scene3dGroundBuilt *built;
        scene3dGroundSeenSetPalette(seen, &pal[p]);
        UT_ASSERT(scene3dGroundBuilderStart(builder, seen, om, NULL, NULL, 2, 3,
                                            SCENE3D_GROUND_STYLE_PAINTED,
                                            false));
        built = paletteBuilt(builder);
        UT_ASSERT(built != NULL && built->ok && built->mesh.vertCount > 0);
        want[p] = scene3dGroundMeshHash(&built->mesh);
        scene3dGroundBuilderGive(builder, built);
    }
    UT_ASSERT(want[0] != want[1]);

    for (round = 0; round < 24; round++) {
        Scene3dGroundBuilt *built;
        p = round % 2;
        scene3dGroundSeenSetPalette(seen, &pal[p]);
        UT_ASSERT(scene3dGroundBuilderStart(builder, seen, om, NULL, NULL, 2, 3,
                                            SCENE3D_GROUND_STYLE_PAINTED,
                                            false));
        /* The look changes before the build has begun, and, every other
           pair of rounds, once the builder's thread is at it. */
        if (round % 4 >= 2) SDL_Delay(2);
        scene3dGroundSeenSetPalette(seen, &pal[1 - p]);
        built = paletteBuilt(builder);
        UT_ASSERT(built != NULL && built->ok);
        if (scene3dGroundMeshHash(&built->mesh) != want[p]) wrong++;
        scene3dGroundBuilderGive(builder, built);
    }
    UT_ASSERT_MSG(wrong == 0, "%d builds took the palette given after them",
                  wrong);

    scene3dGroundBuilderDestroy(builder);
    free(seen);
    free(om);
    return 0;
}
