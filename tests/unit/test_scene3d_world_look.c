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
 * The rest of a skin's world: the sky held to the palette
 * and the built-in trees a skin picks in its [Scene3d]
 * section, the effects coloured from the palette, and the
 * plain look's small things on the ground taking their
 * colours from it too.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette.h"

static const char kWorldIni[] =
    "[Scene3d]\n"
    "PaletteSky=on\n"
    "Trees=Firs\n";

/* PaletteSky and Trees read, into a look and its frames. */
int run_skin_scene3d_world(void) {
    SkinScene3d s;
    Scene3dLook look;
    Scene3dGpuFrame frame;
    int rc = 0;

    skinScene3dParseIni(kWorldIni, sizeof(kWorldIni) - 1, &s);
    UT_CHECK(s.paletteSky == SKIN_SWITCH_ON);
    UT_CHECK(s.trees == SKIN_TREES_FIRS);
    UT_CHECK(skinScene3dCount(&s) == 2);
    scene3dLookFromSkin(&look, &s);
    UT_CHECK(look.trees == SCENE3D_TREES_FIRS);
    memset(&frame, 0, sizeof(frame));
    scene3dLookFrame(&look, &frame, 10.0f);
    UT_CHECK((frame.flags & SCENE3D_FRAME_SKY_HELD) != 0u);
    UT_CHECK((frame.flags & SCENE3D_FRAME_SKY_FREE) == 0u);

    UT_CHECK(skinScene3dApplyKey(&s, "PaletteSky", "Off"));
    UT_CHECK(skinScene3dApplyKey(&s, "Trees", "plain"));
    /* A word that is neither leaves the entry as it was. */
    UT_CHECK(skinScene3dApplyKey(&s, "Trees", "Palms"));
    scene3dLookFromSkin(&look, &s);
    UT_CHECK(look.trees == SCENE3D_TREES_PLAIN);
    memset(&frame, 0, sizeof(frame));
    scene3dLookFrame(&look, &frame, 10.0f);
    UT_CHECK((frame.flags & SCENE3D_FRAME_SKY_FREE) != 0u);
    UT_CHECK((frame.flags & SCENE3D_FRAME_SKY_HELD) == 0u);

    /* Absent: the look's own, and a look that changes nothing. */
    skinScene3dClear(&s);
    scene3dLookFromSkin(&look, &s);
    UT_CHECK(look.trees == SCENE3D_TREES_OWN);
    UT_CHECK(scene3dLookIsBuiltIn(&look));

done:
    return rc;
}

static uint32_t countRgb(const Scene3dMesh *m, const uint8_t rgb[3]) {
    uint32_t i, n = 0;
    for (i = 0; i < m->vertCount; i++) {
        if (memcmp(m->verts[i].rgba, rgb, 3) == 0) n++;
    }
    return n;
}

static bool sameMesh(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(Scene3dVertex) * a->vertCount) ==
               0 &&
           memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) ==
               0;
}

/* An explosion's and a fire's colours from the palette given, and back to
 * the built-in ones exactly. */
int run_scene3d_effects_palette(void) {
    static const uint8_t kLoud[3] = { 1, 254, 3 };
    Scene3dPalette pal;
    Scene3dMesh builtIn, got;
    int rc = 0;

    scene3dMeshInit(&builtIn);
    scene3dMeshInit(&got);
    scene3dModelSetPalette(NULL);
    UT_CHECK(scene3dModelExplosion(&builtIn, 0));
    UT_CHECK(builtIn.vertCount > 0);
    UT_CHECK(countRgb(&builtIn, kLoud) == 0);

    scene3dPaletteBuiltIn(&pal);
    memcpy(pal.colour[SCENE3D_PALI_FX_FLASH], kLoud, 3);
    memcpy(pal.colour[SCENE3D_PALI_FX_FIRE], kLoud, 3);
    memcpy(pal.colour[SCENE3D_PALI_FX_SMOKE], kLoud, 3);
    scene3dModelSetPalette(&pal);
    UT_CHECK(scene3dModelExplosion(&got, 0));
    UT_CHECK_MSG(countRgb(&got, kLoud) > 0, "%u", countRgb(&got, kLoud));

    /* The built-in palette given is none given. */
    scene3dPaletteBuiltIn(&pal);
    scene3dModelSetPalette(&pal);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dModelExplosion(&got, 0));
    UT_CHECK(sameMesh(&got, &builtIn));
    scene3dModelSetPalette(NULL);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dModelExplosion(&got, 0));
    UT_CHECK(sameMesh(&got, &builtIn));

done:
    scene3dModelSetPalette(NULL);
    scene3dMeshFree(&builtIn);
    scene3dMeshFree(&got);
    return rc;
}

/* ---- the ground ---- */

#define WCX 2
#define WCY 3
#define WX0 (WCX * SCENE3D_CHUNK_SQUARES)
#define WY0 (WCY * SCENE3D_CHUNK_SQUARES)

static OverviewMap *worldMap(uint8_t tile) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = WX0; x < WX0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = WY0; y < WY0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = tile;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    return om;
}

/* The built-in models, as a skin with no files gives them. */
static bool builtInModels(void *ctx, Scene3dMesh *out, int kind, int param,
                          const uint8_t colour[4], unsigned *image) {
    (void)ctx;
    if (image != NULL) *image = 0;
    if (kind < 0 || kind >= (int)SCENE3D_MODEL_COUNT) return false;
    return scene3dModelBuild(out, (Scene3dModelKind)kind, param, colour);
}

static bool buildWorld(Scene3dGroundSeen *seen, Scene3dMesh *out,
                       const OverviewMap *om) {
    return scene3dGroundBuildChunkIn(seen, out, om, NULL, NULL, WCX, WCY,
                                     SCENE3D_GROUND_STYLE_PAINTED);
}

/* The trees a skin picks: firs in the plain look and the round trees in the
 * miniature look build their forests otherwise, and naming the look's own
 * trees gives the same forest as naming none; and the plain look's tufts
 * take their colours from the palette. */
int run_scene3d_ground_world(void) {
    OverviewMap *forest = worldMap(FOREST), *grass = worldMap(GRASS);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh own, got;
    Scene3dPalette pal;
    int rc = 0, pass;

    scene3dMeshInit(&own);
    scene3dMeshInit(&got);
    UT_CHECK(forest != NULL && grass != NULL && seen != NULL);
    for (pass = 0; pass < 2; pass++) {
        bool miniature = pass == 1;
        int other = miniature ? SCENE3D_TREES_PLAIN : SCENE3D_TREES_FIRS;
        int same = miniature ? SCENE3D_TREES_FIRS : SCENE3D_TREES_PLAIN;
        scene3dGroundSeenReset(seen);
        scene3dGroundSeenSetDetail(seen, true);
        scene3dGroundSeenSetMiniature(seen, miniature);
        scene3dGroundSeenSetModels(seen, builtInModels, NULL);
        scene3dGroundSeenSetTrees(seen, SCENE3D_TREES_OWN,
                                  SCENE3D_TREE_VARIANTS);
        UT_CHECK(buildWorld(seen, &own, forest));
        /* The look's own trees, named. */
        UT_CHECK(
            scene3dGroundSeenSetTrees(seen, same, SCENE3D_TREE_VARIANTS));
        UT_CHECK(buildWorld(seen, &got, forest));
        UT_CHECK_MSG(sameMesh(&got, &own), "pass %d", pass);
        /* The other look's. */
        UT_CHECK(
            scene3dGroundSeenSetTrees(seen, other, SCENE3D_TREE_VARIANTS));
        UT_CHECK(buildWorld(seen, &got, forest));
        UT_CHECK_MSG(!sameMesh(&got, &own), "pass %d", pass);
        UT_CHECK(scene3dGroundSeenSetTrees(seen, SCENE3D_TREES_OWN,
                                           SCENE3D_TREE_VARIANTS));
        UT_CHECK(!scene3dGroundSeenSetTrees(seen, SCENE3D_TREES_OWN,
                                            SCENE3D_TREE_VARIANTS));
        UT_CHECK(buildWorld(seen, &got, forest));
        UT_CHECK(sameMesh(&got, &own));
    }

    /* The plain look's tufts in the palette's colours. */
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, true);
    scene3dGroundSeenSetMiniature(seen, false);
    UT_CHECK(buildWorld(seen, &own, grass));
    scene3dPaletteBuiltIn(&pal);
    UT_CHECK(!scene3dGroundSeenSetPalette(seen, &pal));
    UT_CHECK(buildWorld(seen, &got, grass));
    UT_CHECK(sameMesh(&got, &own));
    pal.colour[SCENE3D_PALI_PLAIN_TUFT_LOW][0] = 250;
    pal.colour[SCENE3D_PALI_PLAIN_TUFT_TIP][0] = 250;
    UT_CHECK(scene3dGroundSeenSetPalette(seen, &pal));
    UT_CHECK(buildWorld(seen, &got, grass));
    UT_CHECK(got.vertCount == own.vertCount);
    UT_CHECK(!sameMesh(&got, &own));

done:
    scene3dMeshFree(&own);
    scene3dMeshFree(&got);
    free(seen);
    free(forest);
    free(grass);
    return rc;
}
