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
 * A skin's images for the 3D view's painted ground: the
 * surfaces and their names (scene3d_ground.h), the repeats
 * in skin.ini (skin_scene3d.h, scene3d_look.h), how a chunk
 * marks its vertices for them, and how the skin reads and
 * fits them (scene3d_skin.h). No GPU.
 *********************************************************/

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_skin.h"
#include "stb_image_write.h"

/* The chunk the cases build, away from the map's edge. */
#define CX 2
#define CY 3
#define X0 (CX * SCENE3D_CHUNK_SQUARES)
#define Y0 (CY * SCENE3D_CHUNK_SQUARES)

#define LIVE (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)

#define ALL_SURFACES ((1u << SCENE3D_SURFACE_COUNT) - 1u)
#define BIT(s) (1u << (s))

/* ---- names and repeats ---- */

/* "forest_floor" as its [Scene3d] key's stem: "ForestFloor". */
static void camelOf(const char *name, char *out, size_t size) {
    size_t n = 0;
    bool up = true;
    for (; *name != '\0' && n + 1 < size; name++) {
        if (*name == '_') {
            up = true;
            continue;
        }
        out[n++] = up ? (char)toupper((unsigned char)*name) : *name;
        up = false;
    }
    out[n] = '\0';
}

/* Every surface has a name of its own, lower case with underscores, and a
 * built-in repeat; the blending ones come first; past the last is nothing.
 * Each name's <Name>Repeat key is one of [Scene3d]'s and sets that
 * surface's repeat and no other. */
int run_scene3d_ground_surface_names(void) {
    int s, t;
    UT_ASSERT(scene3dGroundSurfaceName(-1) == NULL);
    UT_ASSERT(scene3dGroundSurfaceName(SCENE3D_SURFACE_COUNT) == NULL);
    UT_ASSERT(scene3dGroundSurfaceRepeat(SCENE3D_SURFACE_COUNT) == 0.0f);
    UT_ASSERT(SCENE3D_SURFACE_BLENDS == 6);
    UT_ASSERT(SCENE3D_SURFACE_COUNT == SKIN_SCENE3D_REPEATS);
    UT_ASSERT(strcmp(scene3dGroundSurfaceName(SCENE3D_SURFACE_GRASS), "grass") ==
              0);
    UT_ASSERT(strcmp(scene3dGroundSurfaceName(SCENE3D_SURFACE_FOREST_FLOOR),
                     "forest_floor") == 0);
    UT_ASSERT(strcmp(scene3dGroundSurfaceName(SCENE3D_SURFACE_SHORE), "shore") ==
              0);
    UT_ASSERT(strcmp(scene3dGroundSurfaceName(SCENE3D_SURFACE_BRIDGE_PIER),
                     "bridge_pier") == 0);
    for (s = 0; s < SCENE3D_SURFACE_COUNT; s++) {
        const char *name = scene3dGroundSurfaceName(s);
        const char *c;
        char key[64];
        SkinScene3d skin;
        Scene3dLook look;
        float r = scene3dGroundSurfaceRepeat(s);
        UT_ASSERT(name != NULL && name[0] != '\0');
        for (c = name; *c != '\0'; c++) {
            UT_ASSERT((*c >= 'a' && *c <= 'z') || *c == '_');
        }
        for (t = 0; t < s; t++) {
            UT_ASSERT(strcmp(name, scene3dGroundSurfaceName(t)) != 0);
        }
        /* Two squares for what blends and for rock, half a square for a
         * half building, one for the rest. */
        if (s < SCENE3D_SURFACE_BLENDS || s == SCENE3D_SURFACE_ROCK) {
            UT_ASSERT(r == 2.0f);
        } else if (s == SCENE3D_SURFACE_HALF_WALL ||
                   s == SCENE3D_SURFACE_HALF_WALL_TOP) {
            UT_ASSERT(r == 0.5f);
        } else {
            UT_ASSERT(r == 1.0f);
        }
        camelOf(name, key, sizeof(key) - 8);
        strcat(key, "Repeat");
        skinScene3dClear(&skin);
        UT_ASSERT_MSG(skinScene3dApplyKey(&skin, key, "3"), "%s", key);
        scene3dLookFromSkin(&look, &skin);
        for (t = 0; t < SCENE3D_SURFACE_COUNT; t++) {
            UT_ASSERT_MSG(scene3dLookRepeat(&look, t) ==
                              (t == s ? 3.0f : scene3dGroundSurfaceRepeat(t)),
                          "%s sets %d", key, t);
        }
    }
    return 0;
}

/* The repeats as skin.ini gives them: held to their range, a value that
 * does not read leaves the built-in, and they make a look another look. */
int run_skin_scene3d_repeats(void) {
    static const char kIni[] =
        "[Scene3d]\n"
        "GrassRepeat = 3\n"
        "wallrepeat=0.01\n"
        "RoofRepeat=99\n"
        "ShoreRepeat=lots\n"
        "BridgeDeckRepeat=0.5\n"
        "[Other]\n"
        "SwampRepeat=4\n";
    SkinScene3d skin;
    Scene3dLook look, none;
    skinScene3dParseIni(kIni, sizeof(kIni) - 1, &skin);
    UT_ASSERT(skin.grassRepeat == 3.0f);
    UT_ASSERT(skin.wallRepeat == SKIN_SCENE3D_REPEAT_MIN);
    UT_ASSERT(skin.roofRepeat == SKIN_SCENE3D_REPEAT_MAX);
    UT_ASSERT(skin.shoreRepeat == SKIN_NUMBER_NONE);
    UT_ASSERT(skin.swampRepeat == SKIN_NUMBER_NONE);
    UT_ASSERT(skin.bridgeDeckRepeat == 0.5f);
    UT_ASSERT(skinScene3dCount(&skin) == 4);
    scene3dLookFromSkin(&look, &skin);
    scene3dLookBuiltIn(&none);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_GRASS) == 3.0f);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_WALL) ==
              SKIN_SCENE3D_REPEAT_MIN);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_ROOF) ==
              SKIN_SCENE3D_REPEAT_MAX);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_SHORE) == 2.0f);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_SWAMP) == 2.0f);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_BRIDGE_DECK) == 0.5f);
    UT_ASSERT(scene3dLookRepeat(NULL, SCENE3D_SURFACE_ROAD) == 1.0f);
    UT_ASSERT(scene3dLookRepeat(&look, -1) == 0.0f);
    /* Repeats alone change no colour, but the look is not the built-in. */
    UT_ASSERT(scene3dLookGround(&look) == NULL);
    UT_ASSERT(!scene3dLookIsBuiltIn(&look));
    UT_ASSERT(!scene3dLookSame(&look, &none));
    /* A section filled in by hand is held to the range as well. */
    skinScene3dClear(&skin);
    skin.halfWallRepeat = 1000.0f;
    skin.kerbRepeat = 0.0001f;
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_HALF_WALL) ==
              SKIN_SCENE3D_REPEAT_MAX);
    UT_ASSERT(scene3dLookRepeat(&look, SCENE3D_SURFACE_KERB) ==
              SKIN_SCENE3D_REPEAT_MIN);
    return 0;
}

/* ---- what a chunk marks ---- */

/* One chunk with every surface on it, and a hill with a cliff:
 *   row 0      grass, a base at 2, a swamp square at 6 by a rubble one at 7
 *   rows 2-4   a building two by two at 2..3 with a wall west of it at 1,
 *              half buildings at 6, a crater at 9
 *   row 6      a road east to west, 0..15, and from it a road north to south
 *              down column 12 to row 11
 *   rows 8-10  a paved field 2..4 (all road), forest 7..9
 *   row 13     a river east to west with a bridge at 4, the road's end
 *   columns 14-15 from row 8 down: ground 2.5 squares higher, a cliff. */
#define ROAD_ROW   6
#define ROAD_COL   12
#define RIVER_ROW  13
#define BRIDGE_COL 4
static OverviewMap *surfaceMap(uint8_t **heightsOut) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    int x, y;
    if (om == NULL || heights == NULL) {
        free(om);
        free(heights);
        return NULL;
    }
    scene3dGroundSetDetail(false);
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = X0 - 4; x < X0 + SCENE3D_CHUNK_SQUARES + 4; x++) {
        for (y = Y0 - 4; y < Y0 + SCENE3D_CHUNK_SQUARES + 4; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = LIVE;
            if (x >= X0 + 14 && y >= Y0 + 8) {
                SCENE3D_HEIGHT_AT(heights, x, y) = 20;
            }
        }
    }
#define AT(dx, dy) om->tile[X0 + (dx)][Y0 + (dy)]
    AT(2, 0) = BASE_GOOD;
    AT(6, 0) = SWAMP;
    AT(7, 0) = RUBBLE;
    AT(2, 2) = BUILDING;
    AT(3, 2) = BUILDING;
    AT(2, 3) = BUILDING;
    AT(3, 3) = BUILDING;
    AT(1, 2) = BUILDING;
    AT(6, 2) = HALFBUILDING;
    AT(6, 3) = HALFBUILDING;
    AT(9, 3) = CRATER;
    /* A road square by itself, which the 2D view draws as one block of
     * asphalt with no centre line: it wears the line-less road_solid. */
    AT(0, 10) = ROAD;
    for (x = 0; x < SCENE3D_CHUNK_SQUARES; x++) AT(x, ROAD_ROW) = ROAD;
    for (y = ROAD_ROW + 1; y <= 11; y++) AT(ROAD_COL, y) = ROAD;
    for (x = 2; x <= 4; x++) {
        for (y = 8; y <= 10; y++) AT(x, y) = ROAD;
    }
    for (x = 7; x <= 9; x++) {
        for (y = 8; y <= 10; y++) AT(x, y) = FOREST;
    }
    for (x = -4; x < SCENE3D_CHUNK_SQUARES + 4; x++) AT(x, RIVER_ROW) = RIVER;
    AT(BRIDGE_COL, RIVER_ROW) = ROAD_WATER1;
    AT(BRIDGE_COL, RIVER_ROW - 1) = ROAD;
    AT(BRIDGE_COL, RIVER_ROW + 1) = ROAD;
#undef AT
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

/* A marked vertex's one surface, or -1 for one that is not marked so, and
 * whether its image is turned and where its top edge is. */
static int oneSurface(const Scene3dVertex *v, bool *turned, float *top) {
    int code;
    if (!SCENE3D_GROUND_IS_ONE(v)) return -1;
    code = (int)(-v->uv[0] - 2.0f + 0.5f);
    if (turned != NULL) *turned = code >= 32;
    if (top != NULL) *top = -v->uv[1] - 2.0f - SCENE3D_GROUND_TOP_BIAS;
    return code & 31;
}

/* The blend slots a vertex carries, or false for none. */
static bool blendSlots(const Scene3dVertex *v, uint32_t *slots) {
    if (!SCENE3D_GROUND_MARKED(v) || SCENE3D_GROUND_IS_ONE(v)) return false;
    *slots = (uint32_t)(-v->uv[0] - 2.0f + 0.5f) |
             ((uint32_t)(v->uv[1] + 0.5f) << 15);
    return true;
}

/* What the slots hold for square (x, z): its blending surface plus one, or
 * 0 for none. */
static int slotOf(uint32_t slots, int x, int z) {
    return (int)((slots >> (SCENE3D_GROUND_SLOT_BITS * SCENE3D_GROUND_SLOT(x, z))) &
                 7u);
}

/* Whether point p lies within square (dx, dy) of the chunk, edges included. */
static bool inSquare(const float *p, int dx, int dy) {
    return p[0] >= (float)(X0 + dx) - 1e-4f && p[0] <= (float)(X0 + dx + 1) + 1e-4f &&
           p[2] >= (float)(Y0 + dy) - 1e-4f && p[2] <= (float)(Y0 + dy + 1) + 1e-4f;
}

/* With no images every chunk is built as it was before there were any: the
 * same mesh with a record told nothing, a record told none, one told some and
 * then none, and the process's own; and from a tile sheet the images make no
 * difference at all. */
int run_scene3d_ground_surfaces_none(void) {
    uint8_t *heights = NULL;
    OverviewMap *om = surfaceMap(&heights);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh plain, again;
    Scene3dAtlas atlas;
    uint32_t i;
    int k;

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dMeshInit(&plain);
    scene3dMeshInit(&again);
    scene3dGroundSeenReset(seen);
    scene3dGroundSetSurfaces(0);
    UT_ASSERT(scene3dGroundBuildChunkStyled(&plain, om, NULL, heights, CX, CY,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(plain.vertCount > 0);
    for (i = 0; i < plain.vertCount; i++) {
        UT_ASSERT(!SCENE3D_GROUND_MARKED(&plain.verts[i]));
    }
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &again, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(sameMesh(&plain, &again));
    UT_ASSERT(!scene3dGroundSeenSetSurfaces(seen, 0));
    UT_ASSERT(scene3dGroundSeenSetSurfaces(seen, ALL_SURFACES));
    UT_ASSERT(!scene3dGroundSeenSetSurfaces(seen, ALL_SURFACES));
    UT_ASSERT(seen->surfaces == ALL_SURFACES);
    /* A reset keeps them; bits past the last surface are not kept. */
    scene3dGroundSeenReset(seen);
    UT_ASSERT(seen->surfaces == ALL_SURFACES);
    UT_ASSERT(!scene3dGroundSeenSetSurfaces(seen, 0xFFFFFFFFu));
    UT_ASSERT(scene3dGroundSeenSetSurfaces(seen, 0));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &again, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(sameMesh(&plain, &again));
    UT_ASSERT(!scene3dGroundSeenSetSurfaces(NULL, ALL_SURFACES));

    /* From a tile sheet: nothing is marked whatever the images. */
    memset(&atlas, 0, sizeof(atlas));
    for (k = 0; k < 256; k++) {
        atlas.tile[k].u0 = 0.125f;
        atlas.tile[k].v0 = 0.25f;
        atlas.tile[k].u1 = 0.1875f;
        atlas.tile[k].v1 = 0.3125f;
    }
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &plain, om, &atlas, heights, CX,
                                        CY, SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(scene3dGroundSeenSetSurfaces(seen, ALL_SURFACES));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &again, om, &atlas, heights, CX,
                                        CY, SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(sameMesh(&plain, &again));
    scene3dGroundSetSurfaces(ALL_SURFACES);
    UT_ASSERT(scene3dGroundBuildChunkStyled(&again, om, &atlas, heights, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(sameMesh(&plain, &again));
    scene3dGroundSetSurfaces(0);

    scene3dMeshFree(&plain);
    scene3dMeshFree(&again);
    free(seen);
    free(om);
    free(heights);
    return 0;
}

/* With every surface given an image, each vertex is marked for the right
 * one: the ground of every square blends with its eight neighbours', named
 * in their slots, a wall or nothing seen in none; roads, paving, a base's
 * pad, kerbs, walls and their tops, roofs, half buildings, a bridge's deck,
 * rails and pier, and rock each its own, a road running north to south
 * turned, and an upright face's top edge where its wall's top is. */
int run_scene3d_ground_surfaces_marks(void) {
    uint8_t *heights = NULL;
    OverviewMap *om = surfaceMap(&heights);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundColours colours;
    Scene3dMesh m;
    int count[SCENE3D_SURFACE_COUNT];
    int blended = 0, unmarked = 0, s;
    bool sawSwampSlot = false, sawWallSlot = false, sawRoadTurned = false;
    bool sawRoadLevel = false;
    uint32_t i;

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dMeshInit(&m);
    scene3dGroundSeenReset(seen);
    scene3dGroundColoursBuiltIn(&colours);
    memset(count, 0, sizeof(count));
    UT_ASSERT(scene3dGroundSeenSetSurfaces(seen, ALL_SURFACES));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &m, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(m.vertCount > 0);

    /* Every triangle's corners say the same. */
    for (i = 0; i + 2 < m.indexCount; i += 3) {
        const Scene3dVertex *a = &m.verts[m.indices[i]];
        const Scene3dVertex *b = &m.verts[m.indices[i + 1]];
        const Scene3dVertex *c = &m.verts[m.indices[i + 2]];
        UT_ASSERT(a->uv[0] == b->uv[0] && a->uv[0] == c->uv[0]);
        UT_ASSERT(a->uv[1] == b->uv[1] && a->uv[1] == c->uv[1]);
    }

    for (i = 0; i < m.vertCount; i++) {
        const Scene3dVertex *v = &m.verts[i];
        bool turned = false;
        float top = 0.0f;
        uint32_t slots;
        int one = oneSurface(v, &turned, &top);
        int mx = (int)floorf(v->pos[0]), my = (int)floorf(v->pos[2]);
        if (one >= 0) {
            UT_ASSERT(one < SCENE3D_SURFACE_COUNT);
            UT_ASSERT_MSG(one >= SCENE3D_SURFACE_BLENDS, "blending one %d", one);
            count[one]++;
        } else if (blendSlots(v, &slots)) {
            int own;
            blended++;
            /* The square the vertex lies in, or one beside it on its edge:
             * its own slot holds a blending surface. */
            own = slotOf(slots, mx, my);
            if (own == 0) own = slotOf(slots, mx - 1, my);
            if (own == 0) own = slotOf(slots, mx, my - 1);
            if (own == 0) own = slotOf(slots, mx - 1, my - 1);
            UT_ASSERT(own >= 1 && own <= SCENE3D_SURFACE_BLENDS);
            UT_ASSERT((slots >> 27) == 0);
            if (inSquare(v->pos, 5, 0) && v->pos[0] < (float)(X0 + 5) + 0.9f) {
                /* Grass beside the swamp: its own slot grass, the swamp
                 * east of it swamp. */
                if (slotOf(slots, X0 + 5, Y0) == SCENE3D_SURFACE_GRASS + 1 &&
                    slotOf(slots, X0 + 6, Y0) == SCENE3D_SURFACE_SWAMP + 1) {
                    sawSwampSlot = true;
                }
            }
            if (inSquare(v->pos, 0, 2) &&
                slotOf(slots, X0 + 0, Y0 + 2) == SCENE3D_SURFACE_GRASS + 1 &&
                slotOf(slots, X0 + 1, Y0 + 2) == 0) {
                sawWallSlot = true;
            }
        } else {
            unmarked++;
        }

        /* What each square's vertices are marked for. */
        if (one == SCENE3D_SURFACE_ROAD) {
            if (inSquare(v->pos, ROAD_COL, 9)) {
                UT_ASSERT(turned);
                sawRoadTurned = true;
            } else if (inSquare(v->pos, 9, ROAD_ROW) &&
                       v->pos[2] > (float)(Y0 + ROAD_ROW) + 0.01f &&
                       v->pos[2] < (float)(Y0 + ROAD_ROW + 1) - 0.01f) {
                UT_ASSERT(!turned);
                sawRoadLevel = true;
            }
            UT_ASSERT(memcmp(v->rgba, colours.road, 3) == 0);
        }
        if (one == SCENE3D_SURFACE_PAVING) {
            UT_ASSERT(memcmp(v->rgba, colours.paving, 3) == 0);
            UT_ASSERT(v->pos[0] >= (float)(X0 + 2) && v->pos[0] <= (float)(X0 + 5));
        }
        if (one == SCENE3D_SURFACE_BASE_PAD) {
            UT_ASSERT(inSquare(v->pos, 2, 0));
            UT_ASSERT(memcmp(v->rgba, colours.basePad, 3) == 0);
        }
        if (one == SCENE3D_SURFACE_WALL || one == SCENE3D_SURFACE_ROOF) {
            UT_ASSERT(v->pos[0] >= (float)(X0 + 1) - 1e-4f &&
                      v->pos[0] <= (float)(X0 + 4) + 1e-4f);
        }
        if (one == SCENE3D_SURFACE_WALL) {
            /* Upright, its image hanging from the top of the parapet or,
             * for the wall one square thick, of the wall. */
            UT_ASSERT(fabsf(v->normal[1]) < 1e-3f);
            UT_ASSERT_MSG(fabsf(top - (SCENE3D_WALL_HEIGHT + 0.07f)) < 1e-4f ||
                              fabsf(top - SCENE3D_WALL_HEIGHT) < 1e-4f,
                          "top %f", top);
            UT_ASSERT(v->pos[1] <= top + 1e-4f);
        }
        if (one == SCENE3D_SURFACE_HALF_WALL ||
            one == SCENE3D_SURFACE_HALF_WALL_TOP) {
            UT_ASSERT(inSquare(v->pos, 6, 2) || inSquare(v->pos, 6, 3));
        }
        if (one == SCENE3D_SURFACE_HALF_WALL) {
            UT_ASSERT(fabsf(top - SCENE3D_HALF_WALL_HEIGHT) < 1e-4f);
        }
        if (one == SCENE3D_SURFACE_BRIDGE_DECK ||
            one == SCENE3D_SURFACE_BRIDGE_RAIL ||
            one == SCENE3D_SURFACE_BRIDGE_PIER) {
            UT_ASSERT(inSquare(v->pos, BRIDGE_COL, RIVER_ROW));
        }
        if (one == SCENE3D_SURFACE_BRIDGE_DECK) {
            /* The bridge runs north to south between its roads. */
            UT_ASSERT(turned);
        }
        if (one == SCENE3D_SURFACE_ROCK) {
            UT_ASSERT(SCENE3D_VERTEX_NAMED(v) &&
                      v->tag[0] == SCENE3D_MATERIAL_ROCK);
            UT_ASSERT(v->pos[0] >= (float)(X0 + 13));
        }
        /* Rock and nothing else names rock. */
        if (SCENE3D_VERTEX_NAMED(v) && v->tag[0] == SCENE3D_MATERIAL_ROCK) {
            UT_ASSERT(one == SCENE3D_SURFACE_ROCK);
        }
    }
    UT_ASSERT(blended > 0);
    UT_ASSERT(sawSwampSlot);
    UT_ASSERT(sawWallSlot);
    UT_ASSERT(sawRoadTurned);
    UT_ASSERT(sawRoadLevel);
    for (s = SCENE3D_SURFACE_BLENDS; s < SCENE3D_SURFACE_COUNT; s++) {
        UT_ASSERT_MSG(count[s] > 0, "no vertex of %s",
                      scene3dGroundSurfaceName(s));
    }
    /* What is left unmarked: water, the road's line, roof furniture, the
     * rubble's blocks, trees and the like. */
    UT_ASSERT(unmarked > 0);

    scene3dMeshFree(&m);
    free(seen);
    free(om);
    free(heights);
    return 0;
}

/* Images for some surfaces: those alone are marked, and everything else is
 * built exactly as with none, vertex for vertex. Where swamp has an image the
 * ground round it is no longer swamp to the drawer's own look; where it has
 * none, it still is. The blending ground of a square is marked where any of
 * its nine squares has an image, and only there. */
int run_scene3d_ground_surfaces_some(void) {
    uint8_t *heights = NULL;
    OverviewMap *om = surfaceMap(&heights);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh none, walls, swamp;
    float swampWet = 0.0f;
    int marked = 0;
    uint32_t i;

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dMeshInit(&none);
    scene3dMeshInit(&walls);
    scene3dMeshInit(&swamp);
    scene3dGroundSeenReset(seen);
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &none, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(scene3dGroundSeenSetSurfaces(
        seen, BIT(SCENE3D_SURFACE_WALL) | BIT(SCENE3D_SURFACE_BRIDGE_RAIL)));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &walls, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(walls.vertCount == none.vertCount);
    UT_ASSERT(walls.indexCount == none.indexCount);
    UT_ASSERT(memcmp(walls.indices, none.indices,
                     sizeof(uint32_t) * none.indexCount) == 0);
    for (i = 0; i < walls.vertCount; i++) {
        const Scene3dVertex *a = &walls.verts[i], *b = &none.verts[i];
        int one = oneSurface(a, NULL, NULL);
        UT_ASSERT(memcmp(a->pos, b->pos, sizeof(a->pos)) == 0);
        UT_ASSERT(memcmp(a->normal, b->normal, sizeof(a->normal)) == 0);
        UT_ASSERT(memcmp(a->tag, b->tag, sizeof(a->tag)) == 0);
        UT_ASSERT(memcmp(a->rgba, b->rgba, sizeof(a->rgba)) == 0);
        if (SCENE3D_GROUND_MARKED(a)) {
            UT_ASSERT(one == SCENE3D_SURFACE_WALL ||
                      one == SCENE3D_SURFACE_BRIDGE_RAIL);
            marked++;
        } else {
            UT_ASSERT(memcmp(a->uv, b->uv, sizeof(a->uv)) == 0);
        }
    }
    UT_ASSERT(marked > 0);

    /* Swamp alone: the blending ground near the swamp square is marked, the
     * ground far from it is not, and nothing is swamp to the built-in look. */
    UT_ASSERT(scene3dGroundSeenSetSurfaces(seen, BIT(SCENE3D_SURFACE_SWAMP)));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &swamp, om, NULL, heights, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    for (i = 0; i < swamp.vertCount; i++) {
        const Scene3dVertex *v = &swamp.verts[i];
        uint32_t slots;
        bool beside = v->pos[0] > (float)(X0 + 5) + 0.01f &&
                    v->pos[0] < (float)(X0 + 8) - 0.01f &&
                    v->pos[2] < (float)(Y0 + 1) - 0.01f;
        bool away = v->pos[0] < (float)(X0 + 4) || v->pos[0] > (float)(X0 + 9) ||
                    v->pos[2] > (float)(Y0 + 2);
        UT_ASSERT(oneSurface(v, NULL, NULL) < 0);
        if (blendSlots(v, &slots)) {
            UT_ASSERT(!away);
        } else if (beside && SCENE3D_VERTEX_NAMED(v) &&
                   (v->tag[0] == SCENE3D_MATERIAL_GROUND ||
                    v->tag[0] == SCENE3D_MATERIAL_SWAMP)) {
            UT_FAIL("ground at %f,%f by the swamp not marked", v->pos[0],
                    v->pos[2]);
        }
        if (SCENE3D_VERTEX_NAMED(v) && (v->tag[0] == SCENE3D_MATERIAL_GROUND ||
                                       v->tag[0] == SCENE3D_MATERIAL_SWAMP)) {
            float n = sqrtf(v->normal[0] * v->normal[0] +
                            v->normal[1] * v->normal[1] +
                            v->normal[2] * v->normal[2]);
            UT_ASSERT(n < 1.001f);
        }
    }
    /* With no image the swamp is swamp to the built-in look. */
    for (i = 0; i < none.vertCount; i++) {
        const Scene3dVertex *v = &none.verts[i];
        if (inSquare(v->pos, 6, 0) && SCENE3D_VERTEX_NAMED(v) &&
            v->tag[0] == SCENE3D_MATERIAL_SWAMP) {
            float n = sqrtf(v->normal[0] * v->normal[0] +
                            v->normal[1] * v->normal[1] +
                            v->normal[2] * v->normal[2]);
            if (n > swampWet) swampWet = n;
        }
    }
    UT_ASSERT(swampWet > 1.9f);

    scene3dMeshFree(&none);
    scene3dMeshFree(&walls);
    scene3dMeshFree(&swamp);
    free(seen);
    free(om);
    free(heights);
    return 0;
}

/* ---- reading and fitting the images ---- */

/* A square image `side` across in one colour. */
static uint8_t *solidImage(int side, uint8_t r, uint8_t g, uint8_t b,
                           uint8_t a) {
    uint8_t *p = (uint8_t *)malloc((size_t)side * (size_t)side * 4u);
    int i;
    if (p == NULL) return NULL;
    for (i = 0; i < side * side; i++) {
        p[i * 4] = r;
        p[i * 4 + 1] = g;
        p[i * 4 + 2] = b;
        p[i * 4 + 3] = a;
    }
    return p;
}

/* What may be an image, the sizes they are fitted to, what fitting does to
 * them, and the cap on their memory. */
int run_scene3d_skin_ground_fit(void) {
    const uint8_t *images[SCENE3D_SURFACE_COUNT];
    int side[SCENE3D_SURFACE_COUNT];
    Scene3dSkinGround g;
    uint8_t *a, *b, *c, *checker;
    int i, x, y;

    UT_ASSERT(scene3dSkinGroundRefusal(64, 64) == NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(16, 16) == NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(SCENE3D_GLTF_IMAGE_SIDE_MAX,
                                       SCENE3D_GLTF_IMAGE_SIDE_MAX) == NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(64, 32) != NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(8, 8) != NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(96, 96) != NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(2048, 2048) != NULL);
    UT_ASSERT(scene3dSkinGroundRefusal(0, 0) != NULL);

    for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
        images[i] = NULL;
        side[i] = 0;
    }
    /* None: nothing. */
    UT_ASSERT(scene3dSkinGroundFit(images, side, SCENE3D_SKIN_GROUND_BYTES_MAX,
                                   &g));
    UT_ASSERT(g.count == 0 && g.rgba == NULL);
    for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) UT_ASSERT(g.layer[i] == -1);

    /* Three of different sizes: drawn at the largest, each in its place. */
    a = solidImage(32, 200, 100, 50, 0);   /* see-through: made solid */
    b = solidImage(64, 10, 20, 30, 255);
    c = solidImage(16, 0, 255, 0, 255);
    checker = (uint8_t *)malloc(64u * 64u * 4u);
    UT_ASSERT(a != NULL && b != NULL && c != NULL && checker != NULL);
    images[SCENE3D_SURFACE_SWAMP] = a;
    side[SCENE3D_SURFACE_SWAMP] = 32;
    images[SCENE3D_SURFACE_WALL] = b;
    side[SCENE3D_SURFACE_WALL] = 64;
    images[SCENE3D_SURFACE_BRIDGE_PIER] = c;
    side[SCENE3D_SURFACE_BRIDGE_PIER] = 16;
    /* One the refusal would refuse is left out. */
    images[SCENE3D_SURFACE_ROOF] = b;
    side[SCENE3D_SURFACE_ROOF] = 48;
    UT_ASSERT(scene3dSkinGroundFit(images, side, SCENE3D_SKIN_GROUND_BYTES_MAX,
                                   &g));
    UT_ASSERT(g.count == 3 && g.side == 64 && g.rgba != NULL);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_SWAMP] == 0);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_WALL] == 1);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_BRIDGE_PIER] == 2);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_ROOF] == -1);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_GRASS] == -1);
    /* One colour spread over more pixels is still that colour, and solid. */
    for (i = 0; i < 64 * 64; i++) {
        const uint8_t *p0 = &g.rgba[i * 4];
        const uint8_t *p2 = &g.rgba[(size_t)2 * 64 * 64 * 4 + (size_t)i * 4];
        UT_ASSERT(p0[0] == 200 && p0[1] == 100 && p0[2] == 50 && p0[3] == 255);
        UT_ASSERT(p2[0] == 0 && p2[1] == 255 && p2[2] == 0 && p2[3] == 255);
    }
    scene3dSkinGroundFree(&g);
    UT_ASSERT(g.count == 0 && g.rgba == NULL && g.layer[0] == -1);

    /* A cap that holds two at 64 but not three: all three at 32, the larger
     * halved by two by two averages. A checker of single pixels halves to
     * its mean. */
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) {
            uint8_t v = ((x + y) & 1) ? 200 : 100;
            checker[(y * 64 + x) * 4] = v;
            checker[(y * 64 + x) * 4 + 1] = v;
            checker[(y * 64 + x) * 4 + 2] = v;
            checker[(y * 64 + x) * 4 + 3] = 255;
        }
    }
    images[SCENE3D_SURFACE_WALL] = checker;
    UT_ASSERT(scene3dSkinGroundFit(images, side, 2u * 64u * 64u * 4u, &g));
    UT_ASSERT(g.count == 3 && g.side == 32);
    for (i = 0; i < 32 * 32; i++) {
        const uint8_t *p = &g.rgba[(size_t)32 * 32 * 4 + (size_t)i * 4];
        UT_ASSERT(p[0] == 150 && p[3] == 255);
    }
    scene3dSkinGroundFree(&g);

    /* A cap too small for them at the least size takes none. */
    UT_ASSERT(scene3dSkinGroundFit(images, side, 100u, &g));
    UT_ASSERT(g.count == 0 && g.rgba == NULL);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_WALL] == -1);

    /* Larger than SCENE3D_SKIN_GROUND_SIDE_MAX is brought down to it. */
    {
        int big = SCENE3D_SKIN_GROUND_SIDE_MAX * 2;
        uint8_t *huge = solidImage(big, 1, 2, 3, 255);
        const uint8_t *one[SCENE3D_SURFACE_COUNT];
        int oneSide[SCENE3D_SURFACE_COUNT];
        UT_ASSERT(huge != NULL);
        for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
            one[i] = NULL;
            oneSide[i] = 0;
        }
        one[SCENE3D_SURFACE_ROCK] = huge;
        oneSide[SCENE3D_SURFACE_ROCK] = big;
        UT_ASSERT(scene3dSkinGroundFit(one, oneSide,
                                       SCENE3D_SKIN_GROUND_BYTES_MAX, &g));
        UT_ASSERT(g.count == 1 && g.side == SCENE3D_SKIN_GROUND_SIDE_MAX);
        UT_ASSERT(g.rgba[0] == 1 && g.rgba[1] == 2 && g.rgba[2] == 3);
        scene3dSkinGroundFree(&g);
        free(huge);
    }

    /* A cap that holds one only at the least size halves a larger image
     * three and four times, each pixel the mean of the block it covers. */
    {
        static const int kSides[2] = { 128, 256 };
        int s;
        for (s = 0; s < 2; s++) {
            int big = kSides[s];
            int block = big / SCENE3D_SKIN_GROUND_SIDE_LEAST;
            uint8_t *blocks = (uint8_t *)malloc((size_t)big * (size_t)big * 4u);
            const uint8_t *one[SCENE3D_SURFACE_COUNT];
            int oneSide[SCENE3D_SURFACE_COUNT];
            UT_ASSERT(blocks != NULL);
            for (y = 0; y < big; y++) {
                for (x = 0; x < big; x++) {
                    uint8_t *p = &blocks[((size_t)y * (size_t)big + (size_t)x) * 4u];
                    p[0] = (uint8_t)(x / block);
                    p[1] = (uint8_t)(y / block);
                    p[2] = (uint8_t)((x / block) * 16 + (y / block));
                    p[3] = 255;
                }
            }
            for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
                one[i] = NULL;
                oneSide[i] = 0;
            }
            one[SCENE3D_SURFACE_GRASS] = blocks;
            oneSide[SCENE3D_SURFACE_GRASS] = big;
            UT_ASSERT(scene3dSkinGroundFit(
                one, oneSide,
                (size_t)SCENE3D_SKIN_GROUND_SIDE_LEAST *
                    SCENE3D_SKIN_GROUND_SIDE_LEAST * 4u,
                &g));
            UT_ASSERT(g.count == 1 && g.side == SCENE3D_SKIN_GROUND_SIDE_LEAST);
            for (y = 0; y < SCENE3D_SKIN_GROUND_SIDE_LEAST; y++) {
                for (x = 0; x < SCENE3D_SKIN_GROUND_SIDE_LEAST; x++) {
                    const uint8_t *p =
                        &g.rgba[((size_t)y * SCENE3D_SKIN_GROUND_SIDE_LEAST +
                                 (size_t)x) * 4u];
                    UT_ASSERT(p[0] == x && p[1] == y &&
                              p[2] == (uint8_t)(x * 16 + y) && p[3] == 255);
                }
            }
            scene3dSkinGroundFree(&g);
            free(blocks);
        }
    }

    /* Every surface at the largest size there may be is over the cap, and
     * drawn at half that. */
    UT_ASSERT((size_t)SCENE3D_SURFACE_COUNT * SCENE3D_SKIN_GROUND_SIDE_MAX *
                  SCENE3D_SKIN_GROUND_SIDE_MAX * 4u >
              SCENE3D_SKIN_GROUND_BYTES_MAX);
    UT_ASSERT((size_t)SCENE3D_SURFACE_COUNT * SCENE3D_SKIN_GROUND_SIDE_MAX *
                  SCENE3D_SKIN_GROUND_SIDE_MAX >
              SCENE3D_SKIN_GROUND_BYTES_MAX / 4u);

    free(a);
    free(b);
    free(c);
    free(checker);
    return 0;
}

/* A skin's files as a test provides them: name and bytes. */
typedef struct FakeFile {
    const char *name;
    uint8_t    *data;
    size_t      size;
} FakeFile;

typedef struct FakeSkin {
    FakeFile files[8];
    int      count;
    int      asked;
    char     used[8][64];
    int      usedCount;
    char     refused[8][64];
    int      refusedCount;
    char     remarked[8][64];
    int      remarkCount;
} FakeSkin;

static bool fakeFetch(void *ctx, const char *name, uint8_t **data,
                      size_t *size) {
    FakeSkin *f = (FakeSkin *)ctx;
    int i;
    f->asked++;
    for (i = 0; i < f->count; i++) {
        if (strcmp(f->files[i].name, name) != 0) continue;
        *data = (uint8_t *)malloc(f->files[i].size);
        if (*data == NULL) return false;
        memcpy(*data, f->files[i].data, f->files[i].size);
        *size = f->files[i].size;
        return true;
    }
    return false;
}

static void fakeImage(void *ctx, const char *name, const char *reason) {
    FakeSkin *f = (FakeSkin *)ctx;
    if (reason == NULL) {
        if (f->usedCount < 8) snprintf(f->used[f->usedCount++], 64, "%s", name);
    } else if (f->refusedCount < 8) {
        snprintf(f->refused[f->refusedCount++], 64, "%s", name);
    }
}

static void fakeRemark(void *ctx, const char *name, const char *what) {
    FakeSkin *f = (FakeSkin *)ctx;
    (void)what;
    if (f->remarkCount < 8) snprintf(f->remarked[f->remarkCount++], 64, "%s", name);
}

typedef struct Encoded {
    uint8_t *data;
    size_t   size;
} Encoded;

static void encodedPiece(void *ctx, void *data, int size) {
    Encoded *e = (Encoded *)ctx;
    uint8_t *grown = (uint8_t *)realloc(e->data, e->size + (size_t)size);
    if (grown == NULL) return;
    memcpy(grown + e->size, data, (size_t)size);
    e->data = grown;
    e->size += (size_t)size;
}

/* An image of side by side pixels, written as a PNG, or a JPEG. */
static Encoded encodeImage(int width, int height, bool jpeg) {
    Encoded e = { NULL, 0 };
    uint8_t *pixels = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    int i;
    if (pixels == NULL) return e;
    for (i = 0; i < width * height; i++) {
        pixels[i * 4] = (uint8_t)(i * 7);
        pixels[i * 4 + 1] = (uint8_t)(i * 3);
        pixels[i * 4 + 2] = 128;
        pixels[i * 4 + 3] = 255;
    }
    if (jpeg) {
        stbi_write_jpg_to_func(encodedPiece, &e, width, height, 4, pixels, 90);
    } else {
        stbi_write_png_to_func(encodedPiece, &e, width, height, 4, pixels,
                               width * 4);
    }
    free(pixels);
    return e;
}

static bool named(char list[][64], int count, const char *name) {
    int i;
    for (i = 0; i < count; i++) {
        if (strcmp(list[i], name) == 0) return true;
    }
    return false;
}

/* The images through a provider: a PNG and a JPEG taken, a PNG before a
 * JPEG of the same name, and refused, each with the provider told: one not
 * square, one too small, one that is not an image, one over the byte limit.
 * A skin with no provider has none, and the decoder refuses what the
 * model reader's images refuse. */
int run_scene3d_skin_ground_read(void) {
    Scene3dSkin *skin = scene3dSkinCreate();
    Scene3dSkinProvider p;
    Scene3dSkinGround g;
    Scene3dGltfImage image;
    FakeSkin fake;
    Encoded grass = encodeImage(64, 64, false);
    Encoded grassJpeg = encodeImage(64, 64, true);
    Encoded swamp = encodeImage(32, 32, true);
    Encoded wide = encodeImage(64, 32, false);
    Encoded tiny = encodeImage(8, 8, false);
    static uint8_t junk[64] = { 1, 2, 3 };
    uint8_t *over = (uint8_t *)calloc(SCENE3D_GLTF_IMAGE_BYTES_MAX + 16u, 1);
    const char *why = NULL;
    int i;

    UT_ASSERT(skin != NULL && over != NULL);
    UT_ASSERT(grass.data != NULL && grassJpeg.data != NULL && swamp.data != NULL);
    UT_ASSERT(wide.data != NULL && tiny.data != NULL);
    memcpy(over, grass.data, grass.size);

    /* No provider: none, and nothing asked. */
    UT_ASSERT(scene3dSkinGround(skin, &g));
    UT_ASSERT(g.count == 0 && g.rgba == NULL);
    UT_ASSERT(scene3dSkinGround(NULL, &g) && g.count == 0);

    memset(&fake, 0, sizeof(fake));
    fake.files[0].name = "3d/ground_grass.png";
    fake.files[0].data = grass.data;
    fake.files[0].size = grass.size;
    fake.files[1].name = "3d/ground_grass.jpg";
    fake.files[1].data = grassJpeg.data;
    fake.files[1].size = grassJpeg.size;
    fake.files[2].name = "3d/ground_swamp.jpg";
    fake.files[2].data = swamp.data;
    fake.files[2].size = swamp.size;
    fake.files[3].name = "3d/ground_wall.png";
    fake.files[3].data = wide.data;
    fake.files[3].size = wide.size;
    fake.files[4].name = "3d/ground_roof.png";
    fake.files[4].data = tiny.data;
    fake.files[4].size = tiny.size;
    fake.files[5].name = "3d/ground_road.png";
    fake.files[5].data = junk;
    fake.files[5].size = sizeof(junk);
    fake.files[6].name = "3d/ground_rock.png";
    fake.files[6].data = over;
    fake.files[6].size = SCENE3D_GLTF_IMAGE_BYTES_MAX + 16u;
    fake.count = 7;
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.image = fakeImage;
    p.remark = fakeRemark;
    p.ctx = &fake;
    scene3dSkinSetProvider(skin, &p);

    UT_ASSERT(scene3dSkinGround(skin, &g));
    UT_ASSERT(g.count == 2 && g.side == 64);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_GRASS] == 0);
    UT_ASSERT(g.layer[SCENE3D_SURFACE_SWAMP] == 1);
    for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
        if (i != SCENE3D_SURFACE_GRASS && i != SCENE3D_SURFACE_SWAMP) {
            UT_ASSERT(g.layer[i] == -1);
        }
    }
    /* The PNG's own pixels, not the JPEG's. */
    UT_ASSERT(g.rgba[0] == 0 && g.rgba[4] == 7 && g.rgba[5] == 3 &&
              g.rgba[6] == 128 && g.rgba[7] == 255);
    UT_ASSERT(fake.usedCount == 2);
    UT_ASSERT(named(fake.used, fake.usedCount, "3d/ground_grass.png"));
    UT_ASSERT(named(fake.used, fake.usedCount, "3d/ground_swamp.jpg"));
    UT_ASSERT(fake.refusedCount == 4);
    UT_ASSERT(named(fake.refused, fake.refusedCount, "3d/ground_wall.png"));
    UT_ASSERT(named(fake.refused, fake.refusedCount, "3d/ground_roof.png"));
    UT_ASSERT(named(fake.refused, fake.refusedCount, "3d/ground_road.png"));
    UT_ASSERT(named(fake.refused, fake.refusedCount, "3d/ground_rock.png"));
    /* The swamp was spread to the grass's size, and the provider told. */
    UT_ASSERT(fake.remarkCount == 1);
    UT_ASSERT(named(fake.remarked, fake.remarkCount, "3d/ground_swamp.jpg"));
    /* Every surface asked for, a PNG and then a JPEG where there is none:
     * five have a PNG. */
    UT_ASSERT(fake.asked == 2 * SCENE3D_SURFACE_COUNT - 5);
    scene3dSkinGroundFree(&g);

    /* The decoder on its own. */
    UT_ASSERT(scene3dGltfDecodeImage(grass.data, grass.size, &image, true,
                                     &why));
    UT_ASSERT(image.width == 64 && image.height == 64 && image.rgba != NULL);
    scene3dGltfImageFree(&image);
    UT_ASSERT(scene3dGltfDecodeImage(grass.data, grass.size, &image, false,
                                     &why));
    UT_ASSERT(image.width == 64 && image.rgba == NULL);
    UT_ASSERT(!scene3dGltfDecodeImage(junk, sizeof(junk), &image, true, &why));
    UT_ASSERT(why != NULL && image.rgba == NULL && image.width == 0);
    UT_ASSERT(!scene3dGltfDecodeImage(grass.data, grass.size / 2, &image, true,
                                      &why));
    UT_ASSERT(!scene3dGltfDecodeImage(over, SCENE3D_GLTF_IMAGE_BYTES_MAX + 16u,
                                      &image, true, &why));
    UT_ASSERT(!scene3dGltfDecodeImage(NULL, 0, &image, true, NULL));

    scene3dSkinDestroy(skin);
    free(grass.data);
    free(grassJpeg.data);
    free(swamp.data);
    free(wide.data);
    free(tiny.data);
    free(over);
    return 0;
}

/* A skin's mask of its swamp image's water (scene3dSkinSwampWater): read as
 * the mean of each pixel's colours, the provider told; none where the skin
 * has no such file, and refused, with the provider told, where it is not
 * square. */
int run_scene3d_skin_swamp_water(void) {
    Scene3dSkin *skin = scene3dSkinCreate();
    Scene3dSkinProvider p;
    FakeSkin fake;
    Encoded mask = encodeImage(32, 32, false);
    Encoded wide = encodeImage(64, 32, false);
    uint8_t *water = NULL;
    int side = -1;

    UT_ASSERT(skin != NULL && mask.data != NULL && wide.data != NULL);
    /* No provider, and a provider with no mask: none. */
    UT_ASSERT(!scene3dSkinSwampWater(skin, &water, &side));
    UT_ASSERT(water == NULL && side == 0);
    memset(&fake, 0, sizeof(fake));
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.image = fakeImage;
    p.ctx = &fake;
    scene3dSkinSetProvider(skin, &p);
    UT_ASSERT(!scene3dSkinSwampWater(skin, &water, &side));
    UT_ASSERT(water == NULL && side == 0 && fake.asked == 1);

    fake.files[0].name = "3d/ground_swamp_water.png";
    fake.files[0].data = mask.data;
    fake.files[0].size = mask.size;
    fake.count = 1;
    UT_ASSERT(scene3dSkinSwampWater(skin, &water, &side));
    UT_ASSERT(water != NULL && side == 32);
    /* encodeImage's pixel i is (i * 7, i * 3, 128). */
    UT_ASSERT(water[0] == (0 + 0 + 128) / 3);
    UT_ASSERT(water[5] == (35 + 15 + 128) / 3);
    UT_ASSERT(water[40] == ((40 * 7) % 256 + 120 + 128) / 3);
    UT_ASSERT(named(fake.used, fake.usedCount, "3d/ground_swamp_water.png"));
    free(water);

    fake.files[0].data = wide.data;
    fake.files[0].size = wide.size;
    UT_ASSERT(!scene3dSkinSwampWater(skin, &water, &side));
    UT_ASSERT(water == NULL && side == 0);
    UT_ASSERT(named(fake.refused, fake.refusedCount,
                    "3d/ground_swamp_water.png"));

    scene3dSkinDestroy(skin);
    free(mask.data);
    free(wide.data);
    return 0;
}
