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
 * The colours of the 3D view's world from a skin's
 * [Scene3d] section (scene3d_look.c) and the ground
 * builder's colours (scene3d_ground.c), with no GPU: what a
 * look puts in a frame, and what the ground builder builds
 * with a skin's colours and with none.
 *********************************************************/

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

/* The chunk the cases build, away from the map's edge. */
#define CX 2
#define CY 3
#define X0 (CX * SCENE3D_CHUNK_SQUARES)
#define Y0 (CY * SCENE3D_CHUNK_SQUARES)

#define LIVE (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)

/* A frame filled in as a caller fills one before a look goes in. */
static void sampleFrame(Scene3dGpuFrame *f) {
    int i;
    memset(f, 0, sizeof(*f));
    for (i = 0; i < 3; i++) {
        f->lightColour[i] = 0.6f;
        f->ambient[i] = 0.5f;
        f->fogColour[i] = 0.7f;
        f->clearColour[i] = 0.7f;
    }
    f->clearColour[3] = 1.0f;
    f->fogStart = 20.0f;
    f->fogEnd = 40.0f;
    f->shadowStrength = 0.75f;
    f->shadowRadius = 16.0f;
    f->flags = SCENE3D_FRAME_GRID;
}

/* The water's entries of a frame, which a look always sets (its built-in
 * values with no key): copied from src so the rest can be compared. */
static void takeLookWater(Scene3dGpuFrame *dst, const Scene3dGpuFrame *src) {
    dst->waterOpacity = src->waterOpacity;
    dst->waterAbsorption = src->waterAbsorption;
    dst->waterLevel = src->waterLevel;
    dst->seaDrop = src->seaDrop;
    memcpy(dst->waterAbyss, src->waterAbyss, sizeof dst->waterAbyss);
    dst->riverDirt = src->riverDirt;
    dst->riverAbsorption = src->riverAbsorption;
    dst->riverBedDepth = src->riverBedDepth;
    dst->riverOpacity = src->riverOpacity;
    dst->waterFlat = src->waterFlat;
    dst->waterUnblotched = src->waterUnblotched;
    dst->riverEdge = src->riverEdge;
    dst->riverBankDry = src->riverBankDry;
    dst->riverBankSteps = src->riverBankSteps;
    memcpy(dst->riverDirtDark, src->riverDirtDark, sizeof dst->riverDirtDark);
    memcpy(dst->riverDirtSpeck, src->riverDirtSpeck,
           sizeof dst->riverDirtSpeck);
    memcpy(dst->riverDirtBed, src->riverDirtBed, sizeof dst->riverDirtBed);
    memcpy(dst->riverDirtSeaBed, src->riverDirtSeaBed,
           sizeof dst->riverDirtSeaBed);
}

/* Whether a look gives a frame the sea of a skin that says nothing of it:
 * the drawer's own opacity, no darkening and no ground marked for it. */
static bool lookSeaPlain(const Scene3dLook *look) {
    Scene3dGpuFrame f;
    sampleFrame(&f);
    scene3dLookFrame(look, &f, 10.0f);
    return f.waterOpacity == 0.0f && f.waterAbsorption == 0.0f &&
           look->ground.seaBedMark == 0;
}

/* The built-in look's deep sea: three quarters of what lies under the
 * deepest water hidden, and what does darkening by 4 a square towards navy,
 * with the ground marked for it. A skin with no [Scene3d] section, or one
 * that changes nothing, has it; one whose section changes the look has it
 * only where it gives the keys. */
int run_scene3d_look_built_in_sea(void) {
    static const char *const kOther[] = {
        "[Scene3d]\nLook=Miniature\n",
        "[Scene3d]\nGrass=#102030\n",
        "[Scene3d]\nSkyTop=#102030\n",
        "[Scene3d]\nGrid=Light\n",
    };
    static const char kKeys[] =
        "[Scene3d]\nWaterAbsorption=4\nWaterOpacity=0.75\n";
    static const char kOpacity[] = "[Scene3d]\nWaterOpacity=0.93\n";
    Scene3dGroundColours ground;
    Scene3dGpuFrame f;
    Scene3dLook look, given;
    SkinScene3d skin;
    size_t i;

    UT_ASSERT(SCENE3D_LOOK_WATER_OPACITY == 0.75f);
    UT_ASSERT(SCENE3D_LOOK_WATER_ABSORPTION == 4.0f);
    scene3dLookBuiltIn(&look);
    sampleFrame(&f);
    scene3dLookFrame(&look, &f, 10.0f);
    UT_ASSERT(f.waterOpacity == 0.75f && f.waterAbsorption == 4.0f);
    UT_ASSERT(f.waterAbyss[0] == 0.0f && f.waterAbyss[1] == 0.06f &&
              f.waterAbyss[2] == 0.13f);
    /* The ground is the built-in one with what lies under the sea marked. */
    UT_ASSERT(scene3dLookGround(&look) != NULL);
    scene3dGroundColoursBuiltIn(&ground);
    UT_ASSERT(ground.seaBedMark == 0);
    ground.seaBedMark = 1;
    UT_ASSERT(memcmp(scene3dLookGround(&look), &ground, sizeof ground) == 0);

    /* A skin of 2D art alone. */
    skinScene3dClear(&skin);
    scene3dLookFromSkin(&given, &skin);
    UT_ASSERT(scene3dLookSame(&given, &look));
    /* A skin that gives the same values is the built-in look. */
    skinScene3dParseIni(kKeys, sizeof kKeys - 1, &skin);
    UT_ASSERT(skinScene3dCount(&skin) == 2);
    scene3dLookFromSkin(&given, &skin);
    UT_ASSERT(scene3dLookIsBuiltIn(&given));

    for (i = 0; i < sizeof kOther / sizeof kOther[0]; i++) {
        skinScene3dParseIni(kOther[i], strlen(kOther[i]), &skin);
        UT_ASSERT(skinScene3dCount(&skin) == 1);
        scene3dLookFromSkin(&given, &skin);
        UT_ASSERT_MSG(lookSeaPlain(&given), "%s", kOther[i]);
    }
    /* One of the keys does not bring the other. */
    skinScene3dParseIni(kOpacity, sizeof kOpacity - 1, &skin);
    scene3dLookFromSkin(&given, &skin);
    UT_ASSERT(given.waterOpacity == 0.93f && given.waterAbsorption == 0.0f);
    return 0;
}

int run_scene3d_look_frame(void) {
    Scene3dGpuFrame before, after;
    Scene3dLook look;
    SkinScene3d skin;

    /* Nothing given: a frame comes out byte for byte as it went in, but for
     * the water's entries (run_scene3d_look_built_in_sea). */
    scene3dLookBuiltIn(&look);
    UT_ASSERT(scene3dLookIsBuiltIn(&look));
    sampleFrame(&before);
    after = before;
    scene3dLookFrame(&look, &after, 10.0f);
    UT_ASSERT(after.waterLevel == SCENE3D_SEA_LEVEL && after.seaDrop == 0.0f);
    takeLookWater(&before, &after);
    UT_ASSERT(memcmp(&before, &after, sizeof(before)) == 0);
    scene3dLookFrame(NULL, &after, 10.0f);
    UT_ASSERT(memcmp(&before, &after, sizeof(before)) == 0);

    /* A skin with no section is the same look. */
    skinScene3dClear(&skin);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookIsBuiltIn(&look));
    scene3dLookFromSkin(&look, NULL);
    UT_ASSERT(scene3dLookIsBuiltIn(&look));

    /* The skin's look of the world goes into the frame; Plain is the
     * built-in. */
    skin.look = SKIN_LOOK_PLAIN;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookIsBuiltIn(&look));
    skin.look = SKIN_LOOK_MINIATURE;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(!scene3dLookIsBuiltIn(&look));
    UT_ASSERT(look.style == SCENE3D_STYLE_MINIATURE);
    after = before;
    scene3dLookFrame(&look, &after, 10.0f);
    UT_ASSERT(after.style == SCENE3D_STYLE_MINIATURE);
    skin.look = SKIN_LOOK_NONE;

    /* The frame's own colours. */
    skin.sun = 0xff0000;
    skin.skyLight = 0x00ff00;
    skin.haze = 0x0000ff;
    skin.hazeDistance = 0.5f;
    skin.shadow = 0.25f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(!scene3dLookIsBuiltIn(&look));
    UT_ASSERT(scene3dLookGround(&look) == NULL);
    after = before;
    scene3dLookFrame(&look, &after, 10.0f);
    UT_ASSERT(after.lightColour[0] == 1.0f && after.lightColour[1] == 0.0f &&
              after.lightColour[2] == 0.0f);
    UT_ASSERT(after.ambient[0] == 0.0f && after.ambient[1] == 1.0f &&
              after.ambient[2] == 0.0f);
    UT_ASSERT(after.fogColour[2] == 1.0f && after.clearColour[2] == 1.0f &&
              after.clearColour[0] == 0.0f);
    UT_ASSERT(after.clearColour[3] == 1.0f);
    /* Haze half as far past the eye's distance. */
    UT_ASSERT(after.fogStart == 15.0f && after.fogEnd == 25.0f);
    UT_ASSERT(after.shadowStrength == 0.25f);
    UT_ASSERT(after.flags == SCENE3D_FRAME_GRID);

    /* Grid: On draws it whatever the setting, and light on dark ground;
     * Off never; Light leaves it to the setting and draws it light. */
    skinScene3dClear(&skin);
    UT_ASSERT(scene3dLookGrid(NULL, true) && !scene3dLookGrid(NULL, false));
    skin.grid = SKIN_SWITCH_ON;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookGrid(&look, false));
    UT_ASSERT(look.frameFlags & SCENE3D_FRAME_GRID_LIGHT);
    skin.grid = SKIN_SWITCH_OFF;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(!scene3dLookGrid(&look, true));
    UT_ASSERT(!(look.frameFlags & SCENE3D_FRAME_GRID_LIGHT));
    skin.grid = SKIN_GRID_LIGHT;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookGrid(&look, true) && !scene3dLookGrid(&look, false));
    UT_ASSERT(look.frameFlags & SCENE3D_FRAME_GRID_LIGHT);

    /* No shadow at all is no shadows, not the drawer's own strength. */
    skinScene3dClear(&skin);
    skin.shadow = 0.0f;
    scene3dLookFromSkin(&look, &skin);
    after = before;
    scene3dLookFrame(&look, &after, 10.0f);
    UT_ASSERT(after.flags & SCENE3D_FRAME_NO_SHADOWS);

    /* The colours the drawer works out for itself, each with its flag. */
    skinScene3dClear(&skin);
    skin.skyTop = 0x336699;
    skin.skyHorizon = 0x00ff00;
    skin.clouds = 0xffff00;
    skin.farSea = 0x000080;
    skin.foam = 0xff00ff;
    skin.remembered = 0x808080;
    scene3dLookFromSkin(&look, &skin);
    after = before;
    scene3dLookFrame(&look, &after, 10.0f);
    UT_ASSERT(after.flags ==
              (SCENE3D_FRAME_GRID | SCENE3D_FRAME_SKY_TOP |
               SCENE3D_FRAME_SKY_HORIZON | SCENE3D_FRAME_CLOUD_COLOUR |
               SCENE3D_FRAME_FAR_SEA | SCENE3D_FRAME_FOAM_COLOUR |
               SCENE3D_FRAME_REMEMBERED));
    UT_ASSERT(after.skyTop[0] == 0x33 / 255.0f &&
              after.skyTop[2] == 0x99 / 255.0f);
    UT_ASSERT(after.skyHorizon[1] == 1.0f && after.cloudColour[2] == 0.0f);
    UT_ASSERT(after.farSea[2] == 0x80 / 255.0f && after.foamColour[1] == 0.0f);
    UT_ASSERT(after.rememberedTint[0] == 0x80 / 255.0f);
    /* Remembered ground's tint is the ground builder's too. */
    UT_ASSERT(scene3dLookGround(&look) != NULL);
    UT_ASSERT(look.ground.remembered[0] == 0x80);
    /* The frame's own light is left alone. */
    UT_ASSERT(after.lightColour[0] == 0.6f && after.fogStart == 20.0f);

    /* Two looks from the same section are the same. */
    {
        Scene3dLook again;
        scene3dLookFromSkin(&again, &skin);
        UT_ASSERT(scene3dLookSame(&look, &again));
        skin.grass = 0x123456;
        scene3dLookFromSkin(&again, &skin);
        UT_ASSERT(!scene3dLookSame(&look, &again));
        UT_ASSERT(again.ground.grass[0] == 0x12 &&
                  again.ground.grass[1] == 0x34 &&
                  again.ground.grass[2] == 0x56);
    }
    return 0;
}

/* A chunk with every kind of square in it, on uneven ground, some of it
 * remembered: rows of each kind across the chunk, a river and a sea, a
 * building block, a bridge, a base, pillboxes and a boat. */
static OverviewMap *mixedMap(uint8_t **heightsOut) {
    static const uint8_t kRows[] = {
        GRASS, SWAMP, RUBBLE, CRATER, ROAD, FOREST, HALFBUILDING, BUILDING,
        RIVER, DEEP_SEA_SOLID, GRASS, BUILDING, FOREST, FOREST, ROAD, GRASS
    };
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    int x, y;
    if (om == NULL || heights == NULL) {
        free(om);
        free(heights);
        return NULL;
    }
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = X0 - 4; x < X0 + SCENE3D_CHUNK_SQUARES + 4; x++) {
        for (y = Y0 - 4; y < Y0 + SCENE3D_CHUNK_SQUARES + 4; y++) {
            int row = y - Y0;
            uint8_t tile = row >= 0 && row < SCENE3D_CHUNK_SQUARES
                               ? kRows[row]
                               : GRASS;
            om->tile[x][y] = tile;
            /* Six of the chunk's sixteen columns remembered, in a band down
             * it. */
            om->flags[x][y] = x >= X0 + 10 ? 0 : LIVE;
            /* A hill and a cliff on the grass. */
            if (tile == GRASS && x > X0 + 4 && x < X0 + 9) {
                SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)(x - X0) * 2;
            }
            if (tile == GRASS && x >= X0 + 12) {
                SCENE3D_HEIGHT_AT(heights, x, y) = 16;
            }
        }
    }
    om->tile[X0 + 2][Y0 + 8] = ROAD_WATER1;
    om->tile[X0 + 3][Y0 + 8] = ROAD_WATER1;
    om->tile[X0 + 5][Y0 + 8] = BOAT;
    om->tile[X0 + 2][Y0 + 0] = BASE_GOOD;
    om->tile[X0 + 4][Y0 + 0] = PILL_GOOD_15;
    om->tile[X0 + 6][Y0 + 10] = PILL_EVIL_15;
    om->flags[X0 + 7][Y0 + 0] |= OVERVIEW_F_MINE;
    *heightsOut = heights;
    return om;
}

static bool sameMesh(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(Scene3dVertex) * a->vertCount) ==
               0 &&
           memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) ==
               0;
}

/* Every chunk is built the same with no colours given, with the record
 * given the built-in set or given nothing, and with the process given the
 * built-in set, in both styles. */
int run_scene3d_ground_colours_same(void) {
    uint8_t *heights = NULL;
    OverviewMap *om = mixedMap(&heights);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundColours builtIn;
    Scene3dMesh plain, viaSeen, viaProcess;
    int style, rc = 0;

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dMeshInit(&plain);
    scene3dMeshInit(&viaSeen);
    scene3dMeshInit(&viaProcess);
    scene3dGroundSeenReset(seen);
    scene3dGroundSetDetail(true);
    scene3dGroundColoursBuiltIn(&builtIn);

    /* Giving a fresh record the built-in set, or nothing, is no change. */
    UT_ASSERT(!scene3dGroundSeenSetColours(seen, &builtIn));
    UT_ASSERT(!scene3dGroundSeenSetColours(seen, NULL));

    for (style = 0; style < 2 && rc == 0; style++) {
        Scene3dGroundStyle st = style == 0 ? SCENE3D_GROUND_STYLE_PAINTED
                                           : SCENE3D_GROUND_STYLE_TILES;
        /* A tile sheet that lacks every tile: the tiles style's own walls
         * and models, and its ground painted. */
        Scene3dAtlas *atlas = (Scene3dAtlas *)calloc(1, sizeof(*atlas));
        UT_ASSERT(atlas != NULL);
        scene3dGroundSetColours(NULL);
        UT_ASSERT(scene3dGroundBuildChunkStyled(&plain, om, atlas, heights, CX,
                                                CY, st));
        UT_ASSERT(plain.vertCount > 1000);
        seen->haveColours = 1;
        seen->colours = builtIn;
        UT_ASSERT(scene3dGroundBuildChunkImages(seen, &viaSeen, NULL, om,
                                                atlas, heights, CX, CY, st));
        scene3dGroundSetColours(&builtIn);
        UT_ASSERT(scene3dGroundBuildChunkStyled(&viaProcess, om, atlas,
                                                heights, CX, CY, st));
        scene3dGroundSetColours(NULL);
        seen->haveColours = 0;
        free(atlas);
        UT_ASSERT_MSG(sameMesh(&plain, &viaSeen),
                      "style %d: the record's built-in set built another chunk",
                      style);
        UT_ASSERT_MSG(sameMesh(&plain, &viaProcess),
                      "style %d: the process's built-in set built another "
                      "chunk",
                      style);
    }

    scene3dGroundSetDetail(true);
    scene3dMeshFree(&plain);
    scene3dMeshFree(&viaSeen);
    scene3dMeshFree(&viaProcess);
    free(seen);
    free(heights);
    free(om);
    return rc;
}

/* Built with a skin's colours, the chunk has the same shape and those
 * colours where the built-in ones were. */
int run_scene3d_ground_colours_skin(void) {
    uint8_t *heights = NULL;
    OverviewMap *om = mixedMap(&heights);
    OverviewMap *grass = (OverviewMap *)calloc(1, sizeof(*grass));
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundColours builtIn, skin;
    Scene3dMesh before, after;
    uint32_t i;
    int changed = 0, x, y;
    uint8_t *raw;

    UT_ASSERT(om != NULL && grass != NULL && seen != NULL);
    scene3dMeshInit(&before);
    scene3dMeshInit(&after);
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, true);
    scene3dGroundColoursBuiltIn(&builtIn);

    /* Every colour another. */
    skin = builtIn;
    raw = (uint8_t *)&skin;
    for (i = 0; i < sizeof(skin); i++) raw[i] = (uint8_t)(255 - raw[i] / 2);

    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &before, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(scene3dGroundSeenSetColours(seen, &skin));
    UT_ASSERT(!scene3dGroundSeenSetColours(seen, &skin));
    /* A reset keeps them. */
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, true);
    UT_ASSERT(seen->haveColours == 1);
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &after, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    /* Even ground is joined into larger faces where neighbouring squares'
     * colours match, so the count of vertices may move a little with the
     * colours; what must not happen is the built-in colours surviving. Of
     * the vertices built with the skin's colours, those in a colour the
     * built-in chunk also has are only the models', whose colours are their
     * own. */
    UT_ASSERT(after.vertCount > before.vertCount * 9 / 10 &&
              after.vertCount < before.vertCount * 11 / 10);
    {
        uint8_t *seenRgb = (uint8_t *)calloc(1u << 21, 1);
        UT_ASSERT(seenRgb != NULL);
        for (i = 0; i < before.vertCount; i++) {
            const uint8_t *c = before.verts[i].rgba;
            uint32_t key = ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2];
            seenRgb[key >> 3] |= (uint8_t)(1u << (key & 7u));
        }
        for (i = 0; i < after.vertCount; i++) {
            const uint8_t *c = after.verts[i].rgba;
            uint32_t key = ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2];
            if (!(seenRgb[key >> 3] & (1u << (key & 7u)))) changed++;
        }
        free(seenRgb);
    }
    UT_ASSERT_MSG(changed > (int)after.vertCount * 3 / 4,
                  "only %d of %u vertices are in colours the built-in chunk "
                  "lacks", changed, after.vertCount);
    /* Back to the built-in set, the chunk is as it was. */
    UT_ASSERT(scene3dGroundSeenSetColours(seen, NULL));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &after, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(sameMesh(&before, &after));

    /* Live grass alone, with no small things on it: grass given as pure
     * green has no red or blue left anywhere, where the built-in grass has
     * both everywhere. */
    memset(grass->tile, OVERVIEW_UNSEEN, sizeof(grass->tile));
    for (x = X0 - 4; x < X0 + SCENE3D_CHUNK_SQUARES + 4; x++) {
        for (y = Y0 - 4; y < Y0 + SCENE3D_CHUNK_SQUARES + 4; y++) {
            grass->tile[x][y] = GRASS;
            grass->flags[x][y] = LIVE;
        }
    }
    scene3dGroundSeenSetDetail(seen, false);
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &before, grass, NULL, NULL, CX,
                                        CY, SCENE3D_GROUND_STYLE_PAINTED));
    skin = builtIn;
    skin.grass[0] = 0;
    skin.grass[1] = 200;
    skin.grass[2] = 0;
    UT_ASSERT(scene3dGroundSeenSetColours(seen, &skin));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &after, grass, NULL, NULL, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(before.vertCount > 0 && after.vertCount == before.vertCount);
    for (i = 0; i < after.vertCount; i++) {
        const uint8_t *was = before.verts[i].rgba, *now = after.verts[i].rgba;
        UT_ASSERT_MSG(was[0] > 0 && was[2] > 0, "built-in grass %u: %d %d %d",
                      i, was[0], was[1], was[2]);
        UT_ASSERT_MSG(now[0] == 0 && now[2] == 0 && now[1] > 150,
                      "green grass %u: %d %d %d", i, now[0], now[1], now[2]);
    }

    /* Remembered grass with a tint that darkens nothing is built as live
     * grass, colour for colour: neither dimmed nor greyed. */
    for (x = X0 - 4; x < X0 + SCENE3D_CHUNK_SQUARES + 4; x++) {
        for (y = Y0 - 4; y < Y0 + SCENE3D_CHUNK_SQUARES + 4; y++) {
            grass->flags[x][y] = 0;
        }
    }
    skin = builtIn;
    skin.remembered[0] = skin.remembered[1] = skin.remembered[2] = 255;
    UT_ASSERT(scene3dGroundSeenSetColours(seen, &skin));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &after, grass, NULL, NULL, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(sameMesh(&before, &after));
    /* And with a tint whose furthest channel is blue, it is dimmed by that
     * channel: everywhere less blue than live grass. */
    skin.remembered[2] = 100;
    UT_ASSERT(scene3dGroundSeenSetColours(seen, &skin));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &after, grass, NULL, NULL, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(after.vertCount == before.vertCount);
    for (i = 0; i < after.vertCount; i++) {
        const uint8_t *was = before.verts[i].rgba, *now = after.verts[i].rgba;
        UT_ASSERT_MSG(now[2] < was[2], "remembered blue %u: %d, live %d", i,
                      now[2], was[2]);
    }

    scene3dGroundSetDetail(true);
    scene3dMeshFree(&before);
    scene3dMeshFree(&after);
    free(seen);
    free(grass);
    free(heights);
    free(om);
    return 0;
}

/* Where things go on a skin's models: the points a look hands the view, the
 * built-in models' until the section names one, each key standing on its
 * own, an Ahead turned into the model's z, and the switches. */
int run_scene3d_look_points(void) {
    Scene3dLook look;
    Scene3dFixedPoints builtIn;
    SkinScene3d skin;

    scene3dFixedPointsBuiltIn(&builtIn);
    scene3dLookBuiltIn(&look);
    UT_ASSERT(look.points.muzzleHeight == builtIn.muzzleHeight);
    UT_ASSERT(look.points.muzzleAhead == builtIn.muzzleAhead);
    UT_ASSERT(look.points.aerialX == builtIn.aerialX);
    UT_ASSERT(look.points.aerialZ == builtIn.aerialZ);
    UT_ASSERT(look.points.aerialFoot == builtIn.aerialFoot);
    UT_ASSERT(look.points.exhaustX == builtIn.exhaustX);
    UT_ASSERT(look.points.exhaustZ == builtIn.exhaustZ);
    UT_ASSERT(look.points.exhaustHeight == builtIn.exhaustHeight);
    UT_ASSERT(look.points.smokeZ == builtIn.smokeZ);
    UT_ASSERT(look.points.smokeHeight == builtIn.smokeHeight);
    UT_ASSERT(look.points.boatDeck == SCENE3D_BOAT_DECK_HEIGHT);
    UT_ASSERT(look.points.beamFoot == SCENE3D_BEAM_FOOT);
    UT_ASSERT(look.points.flagScale == 1.0f);
    UT_ASSERT(look.points.aerial && look.points.exhaust);

    /* One key changes its point alone, and makes the look the skin's. */
    skinScene3dClear(&skin);
    skin.boatDeckHeight = 0.2f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(!scene3dLookIsBuiltIn(&look));
    UT_ASSERT(look.points.boatDeck == 0.2f);
    UT_ASSERT(look.points.muzzleHeight == builtIn.muzzleHeight);
    UT_ASSERT(look.points.aerialZ == builtIn.aerialZ);
    UT_ASSERT(scene3dLookGround(&look) == NULL);

    /* Every key: Ahead is minus the model's z, Right is its x. */
    skinScene3dClear(&skin);
    skin.tankMuzzleHeight = 0.2f;
    skin.tankMuzzleAhead = 0.6f;
    skin.tankAerial = 1.0f;
    skin.tankAerialRight = 0.1f;
    skin.tankAerialAhead = 0.3f;
    skin.tankAerialFoot = 0.45f;
    skin.tankExhaust = 1.0f;
    skin.tankExhaustRight = -0.15f;   /* how far out either way */
    skin.tankExhaustAhead = -0.25f;
    skin.tankExhaustHeight = 0.1f;
    skin.tankSmokeAhead = 0.05f;
    skin.tankSmokeHeight = 0.4f;
    skin.boatDeckHeight = 0.0f;       /* 0 is a height, not "absent" */
    skin.baseBeamFoot = 0.5f;
    skin.tankFlagScale = 2.0f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.points.muzzleHeight == 0.2f);
    UT_ASSERT(look.points.muzzleAhead == 0.6f);
    UT_ASSERT(look.points.aerial);
    UT_ASSERT(look.points.aerialX == 0.1f);
    UT_ASSERT(look.points.aerialZ == -0.3f);
    UT_ASSERT(look.points.aerialFoot == 0.45f);
    UT_ASSERT(look.points.exhaust);
    UT_ASSERT(look.points.exhaustX == 0.15f);
    UT_ASSERT(look.points.exhaustZ == 0.25f);
    UT_ASSERT(look.points.exhaustHeight == 0.1f);
    UT_ASSERT(look.points.smokeZ == -0.05f);
    UT_ASSERT(look.points.smokeHeight == 0.4f);
    UT_ASSERT(look.points.boatDeck == 0.0f);
    UT_ASSERT(look.points.beamFoot == 0.5f);
    UT_ASSERT(look.points.flagScale == 2.0f);
    /* A flag's size filled in by hand past its range is held to it. */
    skin.tankFlagScale = 9.0f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.points.flagScale == SKIN_SCENE3D_FLAG_SCALE_MAX);
    skin.tankFlagScale = 0.0f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.points.flagScale == SKIN_SCENE3D_FLAG_SCALE_MIN);
    skin.tankFlagScale = 2.0f;

    /* The switches: off under a half, on from a half. */
    skin.tankAerial = 0.0f;
    skin.tankExhaust = 0.49f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(!look.points.aerial && !look.points.exhaust);
    skin.tankAerial = 0.5f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.points.aerial);

    /* A section filled in by hand, past the ranges the parser holds to, is
     * held to them here. */
    skinScene3dClear(&skin);
    skin.tankMuzzleHeight = 9.0f;
    skin.tankAerialAhead = -0.95f;
    skin.boatDeckHeight = 2.0f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.points.muzzleHeight == SKIN_SCENE3D_TANK_HEIGHT_MAX);
    UT_ASSERT(look.points.aerialZ == -SKIN_SCENE3D_TANK_AHEAD_MIN);
    UT_ASSERT(look.points.boatDeck == SKIN_SCENE3D_BOAT_DECK_MAX);
    return 0;
}
