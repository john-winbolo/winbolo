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
 * The 3D view's ground builder (scene3d_ground.c), driven
 * with hand-made map memories and no sim.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_pieces.h"

/* The chunk the cases build, away from the map's edge. */
#define CX 2
#define CY 3
#define X0 (CX * SCENE3D_CHUNK_SQUARES)
#define Y0 (CY * SCENE3D_CHUNK_SQUARES)

#define LIVE (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)

/* A map memory with nothing seen but one chunk of live grass. */
static OverviewMap *makeMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    /* The counts below are of the ground itself. */
    scene3dGroundSetDetail(false);
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = Y0; y < Y0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = LIVE;
        }
    }
    return om;
}

/* The geometric normal of triangle t, not normalised. */
static void triNormal(const Scene3dMesh *m, uint32_t t, float n[3]) {
    const float *a = m->verts[m->indices[t * 3]].pos;
    const float *b = m->verts[m->indices[t * 3 + 1]].pos;
    const float *c = m->verts[m->indices[t * 3 + 2]].pos;
    float e1[3], e2[3];
    int k;
    for (k = 0; k < 3; k++) {
        e1[k] = b[k] - a[k];
        e2[k] = c[k] - a[k];
    }
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
}

/* How many triangles have a stored normal that disagrees with the way their
 * corners turn. Rounded ground stores the way the surface faces at each
 * vertex, which may lean a long way from its triangle's own direction, so
 * only a normal on the wrong side is counted. */
static int badNormals(const Scene3dMesh *m) {
    uint32_t t;
    int bad = 0;
    for (t = 0; t < m->indexCount / 3; t++) {
        const float *vn = m->verts[m->indices[t * 3]].normal;
        float n[3], len;
        triNormal(m, t, n);
        len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-9f) continue;
        /* No normal at all is the unlit material: a mine's cross. */
        if (vn[0] == 0.0f && vn[1] == 0.0f && vn[2] == 0.0f) continue;
        if ((n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2]) / len < 0.15f) bad++;
    }
    return bad;
}

/* How many triangles stand upright: a wall, a bank or a cliff. */
static int uprightTriangles(const Scene3dMesh *m) {
    uint32_t t;
    int count = 0;
    for (t = 0; t < m->indexCount / 3; t++) {
        float n[3], len;
        triNormal(m, t, n);
        len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len > 1e-9f && fabsf(n[1]) / len < 1e-4f) count++;
    }
    return count;
}

int run_scene3d_ground_counts(void) {
    OverviewMap *om = makeMap();
    Scene3dMesh m;
    Scene3dAtlas atlas;
    uint32_t i;

    UT_ASSERT(om != NULL);
    scene3dMeshInit(&m);
    memset(&atlas, 0, sizeof(atlas));
    atlas.tile[GRASS].u0 = 0.125f;
    atlas.tile[GRASS].v0 = 0.25f;
    atlas.tile[GRASS].u1 = 0.1875f;
    atlas.tile[GRASS].v1 = 0.3125f;
    /* The other tiles the cases below put down get a rect too; a tile the
     * sheet lacks is painted, which has its own geometry. */
    atlas.tile[BUILD_SINGLE] = atlas.tile[GRASS];
    atlas.tile[BUILD_HORZ] = atlas.tile[GRASS];
    atlas.tile[RIVER_SOLID] = atlas.tile[GRASS];
    atlas.tile[DEEP_SEA_SOLID] = atlas.tile[GRASS];

    /* A chunk nothing has been seen in is empty, and so is one off the
     * grid. */
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, 0, 0,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 0 && m.indexCount == 0);
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, 16, 0,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 0);

    /* 256 flat squares: a quad each, in world space, textured from the
     * grass rect and left white. */
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 256 * 4 && m.indexCount == 256 * 6);
    for (i = 0; i < m.vertCount; i++) {
        const Scene3dVertex *v = &m.verts[i];
        UT_ASSERT(v->pos[1] == 0.0f);
        UT_ASSERT(v->pos[0] >= (float)X0 && v->pos[0] <= (float)(X0 + 16));
        UT_ASSERT(v->pos[2] >= (float)Y0 && v->pos[2] <= (float)(Y0 + 16));
        UT_ASSERT(v->uv[0] >= 0.125f && v->uv[0] <= 0.1875f);
        UT_ASSERT(v->uv[1] >= 0.25f && v->uv[1] <= 0.3125f);
        UT_ASSERT(v->tag[0] == SCENE3D_TAG_NONE && v->tag[1] == 0.0f);
        UT_ASSERT(v->rgba[0] == 255 && v->rgba[1] == 255 && v->rgba[2] == 255);
    }
    /* The first square built is the chunk's north west one, and its first
     * corner is its north west, which takes the rect's top left. */
    UT_ASSERT(m.verts[0].pos[0] == (float)X0 && m.verts[0].pos[2] == (float)Y0);
    UT_ASSERT(m.verts[0].uv[0] == 0.125f && m.verts[0].uv[1] == 0.25f);
    UT_ASSERT(m.verts[2].pos[0] == (float)(X0 + 1) &&
              m.verts[2].pos[2] == (float)(Y0 + 1));
    UT_ASSERT(m.verts[2].uv[0] == 0.1875f && m.verts[2].uv[1] == 0.3125f);

    /* The plain builder paints whether or not it is handed an atlas. */
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, &atlas, NULL, CX, CY));
    UT_ASSERT(m.indexCount == 256 * 12);
    UT_ASSERT(m.verts[0].tag[0] == SCENE3D_MATERIAL_GROUND &&
              m.verts[0].tag[1] == 0.0f);
    UT_ASSERT(m.verts[0].uv[0] == SCENE3D_UV_NONE);

    /* No atlas: painted ground with no texture, each square four triangles
     * round its middle, marked as ground for the drawer in its tag with a
     * unit normal. */
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    UT_ASSERT(m.vertCount == 256 * 12 && m.indexCount == 256 * 12);
    UT_ASSERT(m.verts[0].tag[1] == 0.0f);
    UT_ASSERT(m.verts[0].tag[0] == SCENE3D_MATERIAL_GROUND);
    UT_ASSERT(m.verts[0].uv[0] == SCENE3D_UV_NONE &&
              m.verts[0].uv[1] == SCENE3D_UV_NONE);
    UT_ASSERT(m.verts[0].rgba[1] > m.verts[0].rgba[0]); /* green */
    UT_ASSERT(fabsf(m.verts[0].normal[1] - 1.0f) < 1e-4f);

    /* One building: its ground quad becomes a roof one wall height up and
     * four walls are added, each a base course and the wall above it. */
    om->tile[X0 + 5][Y0 + 5] = BUILD_SINGLE;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 256 * 4 + 32 && m.indexCount == 256 * 6 + 48);
    UT_ASSERT(uprightTriangles(&m) == 16);
    {
        float lo[3], hi[3];
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(lo[1] == 0.0f && hi[1] == SCENE3D_WALL_HEIGHT);
    }

    /* A second building beside it: the wall between the two is left out on
     * both sides. */
    om->tile[X0 + 6][Y0 + 5] = BUILD_HORZ;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 256 * 4 + 24 + 24);
    UT_ASSERT(uprightTriangles(&m) == 24);

    /* A river square in the grass sits lower, and each of its four
     * neighbours grows a bank down to it. */
    om->tile[X0 + 10][Y0 + 10] = RIVER_SOLID;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 256 * 4 + 48 + 16);
    UT_ASSERT(uprightTriangles(&m) == 24 + 8);
    {
        float lo[3], hi[3];
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(fabsf(lo[1] - SCENE3D_RIVER_LEVEL) < 1e-6f);
    }

    /* Deep sea beside the river is the same sheet of water: no step
     * between the two, and a bank from each of the six grass squares round
     * the pair. */
    om->tile[X0 + 11][Y0 + 10] = DEEP_SEA_SOLID;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(m.vertCount == 256 * 4 + 48 + 24);

    /* Painted, the same water is a see-through surface over a bed that
     * comes up through it at the land and goes down to the square's depth
     * in its middle. The shore is rounded, so the surface also covers the
     * corners of the land squares that the water cuts off. */
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    {
        uint32_t water = 0, clear = 0, atShore = 0;
        float lo[3], hi[3];
        for (i = 0; i < m.vertCount; i++) {
            const float *n = m.verts[i].normal;
            float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (m.verts[i].rgba[3] < 255) clear++;
            if (fabsf(len - SCENE3D_MATERIAL_WATER) < 1e-3f) {
                UT_ASSERT(fabsf(m.verts[i].pos[1] - SCENE3D_RIVER_LEVEL) < 1e-6f);
                UT_ASSERT(m.verts[i].rgba[3] < 255);
                if (m.verts[i].rgba[3] == 0) atShore++;
                water++;
            }
        }
        UT_ASSERT(water > 2 * 9);
        UT_ASSERT(clear == water);
        /* Some of it lies over a bed that stands clear of the water. */
        UT_ASSERT(atShore > 0 && atShore < water);
        UT_ASSERT(SCENE3D_WATER_ALPHA(-1.0f) == 0);
        UT_ASSERT(SCENE3D_WATER_ALPHA(0.0f) > 0);
        UT_ASSERT(SCENE3D_WATER_ALPHA(SCENE3D_SEA_DEPTH) >
                  SCENE3D_WATER_ALPHA(SCENE3D_RIVER_DEPTH));
        UT_ASSERT(SCENE3D_WATER_ALPHA(10.0f) == 254);
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(fabsf(lo[1] - (SCENE3D_RIVER_LEVEL - SCENE3D_SEA_DEPTH)) <
                  1e-6f);
    }
    /* Open water needs no fan: a square with water all round it is one flat
     * quad of bed and one of surface. */
    {
        OverviewMap *sea = makeMap();
        int x, y;
        UT_ASSERT(sea != NULL);
        /* Two squares of sea beyond the chunk all round: a square whose
         * neighbour is on the edge of what has been seen shares that
         * neighbour's extra vertices. */
        for (x = X0 - 2; x <= X0 + SCENE3D_CHUNK_SQUARES + 1; x++) {
            for (y = Y0 - 2; y <= Y0 + SCENE3D_CHUNK_SQUARES + 1; y++) {
                sea->tile[x][y] = DEEP_SEA_SOLID;
            }
        }
        /* All of it live: where live ground fades into remembered ground
         * the colour changes from square to square and nothing is merged. */
        memset(sea->flags, LIVE, sizeof(sea->flags));
        UT_ASSERT(scene3dGroundBuildChunk(&m, sea, NULL, NULL, CX, CY));
        /* And a whole chunk of it, all one depth and colour, is one
         * rectangle of bed and one of surface, each filled from the 64
         * points round its edge: 62 triangles. The bed's vertices are three
         * to a triangle and the surface's are shared. */
        UT_ASSERT_MSG(m.indexCount == 2 * 62 * 3, "%u indices %u vertices",
                      (unsigned)m.indexCount, (unsigned)m.vertCount);
        UT_ASSERT(m.vertCount == 62 * 3 + 64);
        {
            /* Every corner of every square along the chunk's edge is a
             * vertex, so the chunk next door meets it point for point. */
            uint32_t k;
            int onWest = 0;
            for (k = 62 * 3; k < m.vertCount; k++) {
                if (m.verts[k].pos[0] == (float)X0) onWest++;
            }
            UT_ASSERT(onWest == SCENE3D_CHUNK_SQUARES + 1);
        }
        free(sea);
        UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    }
    UT_ASSERT(badNormals(&m) == 0);
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));

    /* A mine adds a model on its square and nothing else moves. */
    {
        uint32_t before = m.vertCount;
        om->flags[X0 + 2][Y0 + 12] |= OVERVIEW_F_MINE;
        UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
        UT_ASSERT(m.vertCount > before);
    }

    UT_ASSERT(badNormals(&m) == 0);

    /* Painted, a field of road five squares each way is paving and a road
     * two squares wide is not; both are on one map here, apart. */
    {
        OverviewMap *town = makeMap();
        uint32_t paving = 0, onRoad = 0;
        int x, y;
        UT_ASSERT(town != NULL);
        for (x = X0 + 1; x < X0 + 6; x++) {
            for (y = Y0 + 1; y < Y0 + 6; y++) town->tile[x][y] = ROAD_SOLID;
        }
        for (y = Y0; y < Y0 + 16; y++) {
            town->tile[X0 + 10][y] = ROAD_VERT;
            town->tile[X0 + 11][y] = ROAD_VERT;
        }
        UT_ASSERT(scene3dGroundBuildChunk(&m, town, NULL, NULL, CX, CY));
        for (i = 0; i < m.vertCount; i++) {
            const Scene3dVertex *v = &m.verts[i];
            if (!SCENE3D_VERTEX_NAMED(v) ||
                SCENE3D_VERTEX_MATERIAL(v->tag[0]) != SCENE3D_MATERIAL_PAVING) {
                continue;
            }
            paving++;
            UT_ASSERT(v->pos[0] >= (float)(X0 + 1) && v->pos[0] <= (float)(X0 + 6));
            UT_ASSERT(v->pos[2] >= (float)(Y0 + 1) && v->pos[2] <= (float)(Y0 + 6));
            if (v->pos[0] >= (float)(X0 + 10)) onRoad++;
        }
        UT_ASSERT(paving >= 25 * 6);
        UT_ASSERT(onRoad == 0);
        UT_ASSERT(badNormals(&m) == 0);
        free(town);
    }

    /* Painted, a wall one square thick has a level top at the wall's height
     * and a block of building squares has a parapet a little over it, with
     * no face between two squares of the block. */
    {
        OverviewMap *town = makeMap();
        float lo[3], hi[3];
        int x, y, upright;
        UT_ASSERT(town != NULL);
        for (x = X0 + 2; x < X0 + 9; x++) town->tile[x][Y0 + 2] = BUILDING;
        UT_ASSERT(scene3dGroundBuildChunk(&m, town, NULL, NULL, CX, CY));
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(hi[1] == SCENE3D_WALL_HEIGHT);
        UT_ASSERT(badNormals(&m) == 0);
        for (x = X0 + 2; x < X0 + 9; x++) town->tile[x][Y0 + 2] = GRASS;
        for (x = X0 + 2; x < X0 + 7; x++) {
            for (y = Y0 + 6; y < Y0 + 11; y++) town->tile[x][y] = BUILDING;
        }
        UT_ASSERT(scene3dGroundBuildChunk(&m, town, NULL, NULL, CX, CY));
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(hi[1] > SCENE3D_WALL_HEIGHT &&
                  hi[1] < SCENE3D_WALL_HEIGHT + 0.15f);
        UT_ASSERT(badNormals(&m) == 0);
        upright = uprightTriangles(&m);
        /* The square in the middle has roof all round it: taking it away
         * opens four wall faces and adds parapet, never fewer faces. */
        town->tile[X0 + 4][Y0 + 8] = GRASS;
        UT_ASSERT(scene3dGroundBuildChunk(&m, town, NULL, NULL, CX, CY));
        UT_ASSERT(uprightTriangles(&m) > upright);
        free(town);
    }

    /* A forest's two outermost rows are whole trees. Further in a square has
     * no whole tree: its trees' crowns stand over the shade under them, out
     * of the shadow map except along the rim. And with the small things on,
     * open grass has tufts no taller than a fifth of a square, a road and a
     * square with a mine have none, and the budget holds. */
    {
        OverviewMap *wood = makeMap();
        uint32_t tufts = 0, roof = 0, leaves = 0, unshadowed = 0, farCount = 0;
        int x, y;
        UT_ASSERT(wood != NULL);
        for (x = X0 + 2; x < X0 + 9; x++) {
            for (y = Y0 + 2; y < Y0 + 9; y++) wood->tile[x][y] = FOREST;
        }
        for (y = Y0; y < Y0 + 16; y++) wood->tile[X0 + 12][y] = ROAD_VERT;
        wood->flags[X0 + 14][Y0 + 3] |= OVERVIEW_F_MINE;
        UT_ASSERT(!scene3dGroundForestIsDeep(wood, X0 + 2, Y0 + 2));
        UT_ASSERT(scene3dGroundForestIsDeep(wood, X0 + 3, Y0 + 3));
        UT_ASSERT(scene3dGroundForestIsDeep(wood, X0 + 7, Y0 + 7));
        UT_ASSERT(!scene3dGroundForestIsDeep(wood, X0 + 8, Y0 + 7));
        UT_ASSERT(!scene3dGroundForestIsRoofed(wood, X0 + 3, Y0 + 3));
        UT_ASSERT(scene3dGroundForestIsRoofed(wood, X0 + 4, Y0 + 4));
        UT_ASSERT(scene3dGroundForestIsRoofed(wood, X0 + 6, Y0 + 6));
        UT_ASSERT(!scene3dGroundForestIsRoofed(wood, X0 + 7, Y0 + 6));
        /* A record's own choice of the small things on the ground is what
         * its chunks are built by; one that has not been told, or has been
         * reset, goes by the process's. */
        {
            Scene3dGroundSeen *rec =
                (Scene3dGroundSeen *)calloc(1, sizeof(Scene3dGroundSeen));
            uint32_t bare, full;
            UT_ASSERT(rec != NULL);
            UT_ASSERT(scene3dGroundBuildChunkIn(rec, &m, wood, NULL, NULL, CX,
                                                CY,
                                                SCENE3D_GROUND_STYLE_PAINTED));
            bare = m.indexCount;
            scene3dGroundSeenSetDetail(rec, true);
            UT_ASSERT(scene3dGroundBuildChunkIn(rec, &m, wood, NULL, NULL, CX,
                                                CY,
                                                SCENE3D_GROUND_STYLE_PAINTED));
            full = m.indexCount;
            UT_ASSERT(full > bare);
            scene3dGroundSetDetail(true);
            scene3dGroundSeenSetDetail(rec, false);
            UT_ASSERT(scene3dGroundBuildChunkIn(rec, &m, wood, NULL, NULL, CX,
                                                CY,
                                                SCENE3D_GROUND_STYLE_PAINTED));
            UT_ASSERT(m.indexCount == bare);
            scene3dGroundSeenReset(rec);
            /* A reset keeps the style the record's chunks were built in,
             * which its heights are read in until the next is built, and
             * clears what is no style. */
            UT_ASSERT(rec->style == SCENE3D_GROUND_STYLE_PAINTED + 1);
            rec->style = 77;
            scene3dGroundSeenReset(rec);
            UT_ASSERT(rec->style == 0);
            UT_ASSERT(scene3dGroundBuildChunkIn(rec, &m, wood, NULL, NULL, CX,
                                                CY,
                                                SCENE3D_GROUND_STYLE_PAINTED));
            UT_ASSERT(m.indexCount == full);
            free(rec);
        }
        scene3dGroundSetDetail(true);
        UT_ASSERT(scene3dGroundBuildChunk(&m, wood, NULL, NULL, CX, CY));
        scene3dGroundSetDetail(false);
        for (i = 0; i < m.vertCount; i++) {
            const Scene3dVertex *v = &m.verts[i];
            int sx = (int)v->pos[0], sy = (int)v->pos[2];
            if (!SCENE3D_VERTEX_NAMED(v)) continue;
            if (SCENE3D_VERTEX_MATERIAL(v->tag[0]) == SCENE3D_MATERIAL_TUFT) {
                tufts++;
                UT_ASSERT(v->pos[1] <= 0.2f);
                UT_ASSERT(sx != X0 + 12);
                UT_ASSERT(!(sx == X0 + 14 && sy == Y0 + 3));
                UT_ASSERT(!(sx >= X0 + 2 && sx < X0 + 9 && sy >= Y0 + 2 &&
                            sy < Y0 + 9));
            } else if (SCENE3D_VERTEX_MATERIAL(v->tag[0]) ==
                       SCENE3D_MATERIAL_CANOPY) {
                bool noShadow =
                    v->tag[1] >= SCENE3D_CARRY_NO_SHADOW - 0.5f;
                roof++;
                /* A forest's middle carries nothing for the drawer to move
                 * it by but the wind: a crown says where its trunk is, for
                 * the wind's time, within its own width and never held at
                 * the most an offset can say; the shade under the crowns
                 * says nothing; and its normal is of one length. */
                float packed = (v->tag[0] - SCENE3D_MATERIAL_CANOPY) /
                               SCENE3D_LEAF_ANCHOR_STEP;
                UT_ASSERT(packed == floorf(packed));
                if (packed > 0.0f) {
                    float east = floorf(packed / 128.0f);
                    float south = packed - east * 128.0f;
                    UT_ASSERT(east > 1.0f && east < 127.0f &&
                              south > 1.0f && south < 127.0f);
                } else {
                    UT_ASSERT(v->tag[0] == SCENE3D_MATERIAL_CANOPY);
                }
                UT_ASSERT(fabsf(sqrtf(v->normal[0] * v->normal[0] +
                                      v->normal[1] * v->normal[1] +
                                      v->normal[2] * v->normal[2]) - 1.0f) <
                          1e-3f);
                UT_ASSERT(v->pos[0] > (float)(X0 + 3) &&
                          v->pos[0] < (float)(X0 + 8));
                if (noShadow) unshadowed++;
                /* A crown that is out of the shadow map stands on the one
                 * square with the shade at its full height all round. */
                if (noShadow && v->pos[1] > 0.4f) {
                    UT_ASSERT(v->pos[0] > (float)X0 + 4.6f &&
                              v->pos[0] < (float)X0 + 6.4f);
                }
            } else if (SCENE3D_VERTEX_MATERIAL(v->tag[0]) ==
                       SCENE3D_MATERIAL_LEAVES) {
                float len = sqrtf(v->normal[0] * v->normal[0] +
                                  v->normal[1] * v->normal[1] +
                                  v->normal[2] * v->normal[2]);
                float packed = (v->tag[0] - SCENE3D_MATERIAL_LEAVES) /
                               SCENE3D_LEAF_ANCHOR_STEP;
                /* The offset is beside the material, and the normal is left
                   as the model made it. */
                UT_ASSERT(fabsf(len - 1.0f) < 1e-3f);
                float east = floorf(packed / 128.0f);
                float south = packed - east * 128.0f;
                leaves++;
                /* No whole tree stands well inside the middle. */
                UT_ASSERT(!(v->pos[0] > (float)X0 + 4.4f &&
                            v->pos[0] < (float)X0 + 6.6f &&
                            v->pos[2] > (float)Y0 + 4.4f &&
                            v->pos[2] < (float)Y0 + 6.6f));
                /* Each of a whole tree's vertices says where its trunk is,
                 * within a tree's width of itself and inside its square. */
                UT_ASSERT(east >= 1.0f && east <= 127.0f && south >= 1.0f &&
                          south <= 127.0f);
                UT_ASSERT(fabsf((east - 64.0f) / 128.0f) < 0.35f &&
                          fabsf((south - 64.0f) / 128.0f) < 0.35f);
                {
                    float tx = v->pos[0] - (east - 64.0f) / 128.0f;
                    float tz = v->pos[2] - (south - 64.0f) / 128.0f;
                    UT_ASSERT(tx - floorf(tx) > 0.15f && tx - floorf(tx) < 0.86f);
                    UT_ASSERT(tz - floorf(tz) > 0.15f && tz - floorf(tz) < 0.86f);
                }
            } else if (SCENE3D_VERTEX_MATERIAL(v->tag[0]) ==
                       SCENE3D_MATERIAL_LEAVES_FAR) {
                /* A far crown says where its trunk is as the whole tree
                 * does, so the wind moves the two alike. */
                float packed = (v->tag[0] - SCENE3D_MATERIAL_LEAVES_FAR) /
                               SCENE3D_LEAF_ANCHOR_STEP;
                float east = floorf(packed / 128.0f);
                float south = packed - east * 128.0f;
                farCount++;
                UT_ASSERT(east > 1.0f && east < 127.0f && south > 1.0f &&
                          south < 127.0f);
                {
                    float tx = v->pos[0] - (east - 64.0f) / 128.0f;
                    float tz = v->pos[2] - (south - 64.0f) / 128.0f;
                    UT_ASSERT(tx - floorf(tx) > 0.15f && tx - floorf(tx) < 0.86f);
                    UT_ASSERT(tz - floorf(tz) > 0.15f && tz - floorf(tz) < 0.86f);
                }
            }
        }
        /* Nine squares of it, each the shade and three crowns of five
         * faces or ten. */
        UT_ASSERT(roof >= 9 * (4 + 3 * 15));
        UT_ASSERT(unshadowed >= 9 * 4 + 3 * 15 && unshadowed < roof);
        UT_ASSERT(leaves > 0);
        UT_ASSERT(farCount > 0);
        UT_ASSERT(tufts > 0 && tufts <= 256 * 21 * 3 / 4);
        free(wood);
    }
    /* Squares nobody has seen have a plain dark face within four squares of
     * ground that has been seen, in the chunk next door as well, and nothing
     * further out: a wall at the edge of what is known stands beside
     * something. */
    {
        OverviewMap *edge = makeMap();
        uint32_t faces = 0;
        int x, y;
        UT_ASSERT(edge != NULL);
        for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
            for (y = Y0; y < Y0 + 8; y++) {
                edge->tile[x][y] = OVERVIEW_UNSEEN;
                edge->flags[x][y] = 0;
            }
        }
        UT_ASSERT(scene3dGroundBuildChunk(&m, edge, NULL, NULL, CX, CY));
        for (i = 0; i < m.vertCount; i++) {
            const Scene3dVertex *v = &m.verts[i];
            if (v->pos[2] < (float)(Y0 + 8) - 0.01f) {
                UT_ASSERT(v->pos[2] >= (float)(Y0 + 4) - 0.01f);
                UT_ASSERT(v->pos[1] == 0.0f);
                faces++;
            }
        }
        UT_ASSERT(faces > 0);
        /* The chunk to the west has no ground at all, and its four columns
         * beside this one have the face. */
        UT_ASSERT(scene3dGroundBuildChunk(&m, edge, NULL, NULL, CX - 1, CY));
        UT_ASSERT(m.indexCount > 0);
        for (i = 0; i < m.vertCount; i++) {
            UT_ASSERT(m.verts[i].pos[0] >= (float)(X0 - 4) - 0.01f);
        }
        /* And one out of reach of any has nothing. */
        UT_ASSERT(scene3dGroundBuildChunk(&m, edge, NULL, NULL, CX - 2, CY));
        UT_ASSERT(m.indexCount == 0);
        free(edge);
    }
    scene3dMeshFree(&m);
    free(om);
    return 0;
}

int run_scene3d_ground_winding(void) {
    /* One of every kind of square, repeated down the chunk. */
    static const BYTE kTiles[] = {
        GRASS, SWAMP, ROAD_HORZ, ROAD_WATER9, CRATER_SINGLE, RUBBLE,
        FOREST_SINGLE, RIVER_SOLID, DEEP_SEA_SOLID, BOAT_3, BUILD_SOLID,
        HALFBUILDING, PILL_EVIL_15, PILL_GOOD_3, BASE_NEUTRAL, PILL_EVIL_0
    };
    OverviewMap *om = makeMap();
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    Scene3dMesh m, flat;
    uint32_t t;
    int x, y, pass;

    UT_ASSERT(om != NULL && heights != NULL);
    scene3dMeshInit(&m);
    scene3dMeshInit(&flat);

    /* Flat ground: every triangle of grass, road and swamp faces straight
     * up. */
    for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = Y0; y < Y0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = (BYTE)((x + y) % 3 == 0 ? ROAD_CROSS
                                    : (x + y) % 3 == 1 ? SWAMP : GRASS);
        }
    }
    UT_ASSERT(scene3dGroundBuildChunk(&flat, om, NULL, NULL, CX, CY));
    UT_ASSERT(flat.indexCount >= 256 * 6);
    for (t = 0; t < flat.indexCount / 3; t++) {
        float n[3];
        triNormal(&flat, t, n);
        UT_ASSERT_MSG(n[1] > 0.0f && n[0] == 0.0f && n[2] == 0.0f,
                      "triangle %u does not face up", (unsigned)t);
        UT_ASSERT(flat.verts[flat.indices[t * 3]].normal[1] > 0.99f);
    }

    /* Everything at once, flat and then on rough ground: nothing is wound
     * against its own normal. */
    for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = Y0; y < Y0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = kTiles[(x * 5 + y * 3) % 16];
            if ((x + y) % 7 == 0) om->flags[x][y] |= OVERVIEW_F_MINE;
        }
    }
    for (pass = 0; pass < 2; pass++) {
        UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, pass ? heights : NULL,
                                          CX, CY));
        UT_ASSERT(m.vertCount > 256 * 4);
        UT_ASSERT_MSG(badNormals(&m) == 0, "pass %d: %d bad", pass,
                      badNormals(&m));
        for (t = 0; t < m.indexCount; t++) {
            UT_ASSERT(m.indices[t] < m.vertCount);
        }
        /* A height field with slopes and cliffs for the second pass. */
        for (x = 0; x < MAP_ARRAY_SIZE; x++) {
            for (y = 0; y < MAP_ARRAY_SIZE; y++) {
                SCENE3D_HEIGHT_AT(heights, x, y) =
                    (uint8_t)(((x * 7 + y * 13) % 5) + ((x / 4) % 2) * 14);
            }
        }
    }

    /* The same map builds the same mesh twice: the trees and mounds come
     * from the square, not from a counter. */
    UT_ASSERT(scene3dGroundBuildChunk(&flat, om, NULL, heights, CX, CY));
    UT_ASSERT(flat.vertCount == m.vertCount);
    UT_ASSERT(memcmp(flat.verts, m.verts,
                     m.vertCount * sizeof(Scene3dVertex)) == 0);

    /* Ultra quality's buildings, wrecks and rubble, with a block of
     * buildings and wrecks across the chunk as well, flat and on the rough
     * ground: nothing is wound against its own normal, and the same map
     * builds the same mesh twice. */
    for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = Y0 + 8; y < Y0 + 12; y++) {
            om->tile[x][y] = (BYTE)(x % 5 == 0 || y == Y0 + 11 ? HALFBUILDING
                                                              : BUILD_SOLID);
        }
    }
    scene3dGroundSetMiniature(true);
    for (pass = 0; pass < 2; pass++) {
        UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, pass ? heights : NULL,
                                          CX, CY));
        UT_ASSERT_MSG(badNormals(&m) == 0, "ultra pass %d: %d bad", pass,
                      badNormals(&m));
        for (t = 0; t < m.indexCount; t++) {
            UT_ASSERT(m.indices[t] < m.vertCount);
        }
    }
    UT_ASSERT(scene3dGroundBuildChunk(&flat, om, NULL, heights, CX, CY));
    UT_ASSERT(flat.vertCount == m.vertCount);
    UT_ASSERT(memcmp(flat.verts, m.verts,
                     m.vertCount * sizeof(Scene3dVertex)) == 0);
    scene3dGroundSetMiniature(false);

    scene3dMeshFree(&m);
    scene3dMeshFree(&flat);
    free(heights);
    free(om);
    return 0;
}

int run_scene3d_ground_remembered(void) {
    OverviewMap *om = makeMap();
    Scene3dMesh m;
    uint32_t i;
    int dimmed = 0, bright = 0;

    UT_ASSERT(om != NULL);
    scene3dMeshInit(&m);

    UT_ASSERT(!scene3dGroundIsRemembered(LIVE));
    UT_ASSERT(scene3dGroundIsRemembered(0));
    UT_ASSERT(scene3dGroundIsRemembered(OVERVIEW_F_MINE));
    UT_ASSERT(scene3dGroundIsRemembered(OVERVIEW_F_HIDDEN));
    UT_ASSERT(scene3dGroundIsRemembered(LIVE | OVERVIEW_F_HIDDEN));

    /* The west half of the chunk is remembered: one square by not being
     * live and the rest by being hidden. Its vertices carry the dimming and
     * the live half stays white. */
    {
        int x, y;
        for (x = X0; x < X0 + 8; x++) {
            for (y = Y0; y < Y0 + SCENE3D_CHUNK_SQUARES; y++) {
                om->flags[x][y] = OVERVIEW_F_HIDDEN;
            }
        }
        om->flags[X0][Y0] = 0;
    }
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    /* Painted grass is four triangles a square, the first vertex its
     * middle. Squares differ a little in shade, but far less than the
     * dimming. */
    UT_ASSERT(m.vertCount == 256 * 12);
    /* The dimming fades in over four squares either side of the line
     * between the halves, so that the live block has no outline: squares
     * well into the remembered half are dimmed in full, squares well into
     * the live half not at all, and between them each square going east is
     * no dimmer than the one before. */
    {
        const Scene3dVertex *lit = &m.verts[12 * (16 * 7 + 13)];
        int row[SCENE3D_CHUNK_SQUARES];
        int x;
        UT_ASSERT(lit->pos[0] == (float)(X0 + 13) + 0.5f);
        for (i = 0; i < m.vertCount; i += 12) {
            const Scene3dVertex *mid = &m.verts[i];
            UT_ASSERT(mid->rgba[3] == 255);
            if (mid->pos[0] < (float)(X0 + 3)) {
                UT_ASSERT(mid->rgba[0] < lit->rgba[0] - 15 &&
                          mid->rgba[1] < lit->rgba[1] - 15);
                dimmed++;
            } else if (mid->pos[0] > (float)(X0 + 12)) {
                UT_ASSERT(abs((int)mid->rgba[1] - (int)lit->rgba[1]) < 20);
                bright++;
            }
        }
        UT_ASSERT(dimmed == 48 && bright == 64);
        /* One row across the middle of the chunk: the middles of its
         * squares, which are each a shade of their own by up to an eighth. */
        for (x = 0; x < SCENE3D_CHUNK_SQUARES; x++) {
            row[x] = m.verts[12 * (16 * 7 + x)].rgba[1];
        }
        for (x = 4; x < 12; x++) {
            UT_ASSERT(row[x] > row[1] - 22 && row[x] < row[14] + 22);
        }
        UT_ASSERT(row[8] > row[1] + 6 && row[8] < row[14] - 6);
    }

    scene3dMeshFree(&m);
    free(om);
    return 0;
}

static int countDirty(const uint8_t *dirty) {
    int i, count = 0;
    for (i = 0; i < SCENE3D_CHUNK_COUNT; i++) count += dirty[i] ? 1 : 0;
    return count;
}

int run_scene3d_ground_dirty(void) {
    OverviewMap *om = makeMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)malloc(sizeof(*seen));
    uint8_t dirty[SCENE3D_CHUNK_COUNT];

    UT_ASSERT(om != NULL && seen != NULL);

    /* A square in the middle of a chunk dirties that chunk alone. */
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundMarkSquare(dirty, X0 + 7, Y0 + 7);
    UT_ASSERT(countDirty(dirty) == 1);
    UT_ASSERT(dirty[SCENE3D_CHUNK_INDEX(CX, CY)] == 1);

    /* On an edge, the chunk across it as well; in a corner, all four. */
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundMarkSquare(dirty, X0 + 15, Y0 + 7);
    UT_ASSERT(countDirty(dirty) == 2);
    UT_ASSERT(dirty[SCENE3D_CHUNK_INDEX(CX + 1, CY)] == 1);
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundMarkSquare(dirty, X0, Y0);
    UT_ASSERT(countDirty(dirty) == 4);
    UT_ASSERT(dirty[SCENE3D_CHUNK_INDEX(CX - 1, CY - 1)] == 1);

    /* The map's own corners and anything off the map. */
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundMarkSquare(dirty, 0, 0);
    scene3dGroundMarkSquare(dirty, 255, 255);
    UT_ASSERT(countDirty(dirty) == 2);
    UT_ASSERT(dirty[0] == 1 && dirty[SCENE3D_CHUNK_COUNT - 1] == 1);
    scene3dGroundMarkSquare(dirty, -1, 5);
    scene3dGroundMarkSquare(dirty, 5, 256);
    UT_ASSERT(countDirty(dirty) == 2);

    /* The first sync after a reset finds every seen square: the chunk and
     * the eight round it, whose edges read it. */
    scene3dGroundSeenReset(seen);
    memset(dirty, 0, sizeof(dirty));
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 256);
    UT_ASSERT(countDirty(dirty) == 9);

    /* Nothing changed, nothing dirty. */
    memset(dirty, 0, sizeof(dirty));
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 0);
    UT_ASSERT(countDirty(dirty) == 0);

    /* A tile change, a square going out of sight and a mine appearing are
     * each a change; the sight bit on its own is not. */
    om->tile[X0 + 4][Y0 + 4] = CRATER_SINGLE;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 1);
    om->flags[X0 + 4][Y0 + 4] = 0;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 1);
    om->flags[X0 + 4][Y0 + 4] = OVERVIEW_F_MINE;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 1);
    om->flags[X0 + 9][Y0 + 9] = OVERVIEW_F_LIVE;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 0);
    UT_ASSERT(countDirty(dirty) == 1);

    /* The colours a host gives its pillboxes and bases. */
    {
        static const Scene3dGroundItemColour blue = {X0 + 3, Y0 + 3,
                                                     {20, 40, 230, 255}};
        static const Scene3dGroundItemColour grass = {X0 + 9, Y0 + 9,
                                                      {20, 40, 230, 255}};
        Scene3dGroundItemColour items[2];
        Scene3dAtlas atlas;
        Scene3dMesh plain, coloured;
        uint8_t rgba[4];
        uint32_t i;
        int s;

        memset(&atlas, 0, sizeof(atlas));
        atlas.tile[GRASS].u0 = 0.125f;
        atlas.tile[GRASS].v0 = 0.25f;
        atlas.tile[GRASS].u1 = 0.1875f;
        atlas.tile[GRASS].v1 = 0.3125f;
        atlas.tile[BASE_EVIL] = atlas.tile[GRASS];
        scene3dMeshInit(&plain);
        scene3dMeshInit(&coloured);
        om->tile[X0 + 3][Y0 + 3] = PILL_EVIL_15;
        om->tile[X0 + 5][Y0 + 3] = BASE_EVIL;
        memset(dirty, 0, sizeof(dirty));
        scene3dGroundSync(seen, om, dirty);

        /* Given none, a record has none, and a square with none is not
         * found. (This record came from malloc: what a reset left in its
         * list is cleared first.) */
        scene3dGroundSeenSetItemColours(seen, NULL, 0, dirty);
        UT_ASSERT(seen->itemColourCount == 0);
        UT_ASSERT(!scene3dGroundItemColourIn(seen, X0 + 3, Y0 + 3, rgba));
        UT_ASSERT(!scene3dGroundItemColourIn(NULL, X0 + 3, Y0 + 3, rgba));

        for (s = 0; s < 2; s++) {
            const Scene3dAtlas *sheet = s == 0 ? NULL : &atlas;
            Scene3dGroundStyle style = s == 0 ? SCENE3D_GROUND_STYLE_PAINTED
                                              : SCENE3D_GROUND_STYLE_TILES;
            /* With none given, a record builds the chunk byte for byte as a
             * build with no record does. */
            UT_ASSERT(scene3dGroundBuildChunkStyled(&plain, om, sheet, NULL,
                                                    CX, CY, style));
            UT_ASSERT(scene3dGroundBuildChunkIn(seen, &coloured, om, sheet,
                                                NULL, CX, CY, style));
            UT_ASSERT(plain.vertCount > 0);
            UT_ASSERT(plain.vertCount == coloured.vertCount);
            UT_ASSERT(plain.indexCount == coloured.indexCount);
            UT_ASSERT(memcmp(plain.verts, coloured.verts,
                             plain.vertCount * sizeof(Scene3dVertex)) == 0);
            UT_ASSERT(memcmp(plain.indices, coloured.indices,
                             plain.indexCount * sizeof(uint32_t)) == 0);

            /* A colour on a square with no pillbox or base changes
             * nothing that is built. */
            UT_ASSERT(scene3dGroundSeenSetItemColours(seen, &grass, 1,
                                                      dirty) > 0);
            UT_ASSERT(scene3dGroundBuildChunkIn(seen, &coloured, om, sheet,
                                                NULL, CX, CY, style));
            UT_ASSERT(plain.vertCount == coloured.vertCount);
            UT_ASSERT(memcmp(plain.verts, coloured.verts,
                             plain.vertCount * sizeof(Scene3dVertex)) == 0);

            /* On the pillbox and the base, the same shapes in another
             * colour: every vertex where it was, and some of them in the
             * colour given, which none were before. */
            items[0] = blue;
            items[1] = blue;
            items[1].mx = X0 + 5;
            UT_ASSERT(scene3dGroundSeenSetItemColours(seen, items, 2,
                                                      dirty) > 0);
            UT_ASSERT(scene3dGroundItemColourIn(seen, X0 + 5, Y0 + 3, rgba));
            UT_ASSERT(memcmp(rgba, blue.rgba, 4) == 0);
            UT_ASSERT(scene3dGroundBuildChunkIn(seen, &coloured, om, sheet,
                                                NULL, CX, CY, style));
            UT_ASSERT(plain.vertCount == coloured.vertCount);
            UT_ASSERT(plain.indexCount == coloured.indexCount);
            {
                int moved = 0, wasBlue = 0, nowBlue = 0;
                for (i = 0; i < plain.vertCount; i++) {
                    const Scene3dVertex *a = &plain.verts[i];
                    const Scene3dVertex *b = &coloured.verts[i];
                    if (memcmp(a->pos, b->pos, sizeof(a->pos)) != 0) moved++;
                    if (memcmp(a->rgba, blue.rgba, 3) == 0) wasBlue++;
                    if (memcmp(b->rgba, blue.rgba, 3) == 0) nowBlue++;
                }
                UT_ASSERT(moved == 0);
                UT_ASSERT(wasBlue == 0);
                UT_ASSERT(nowBlue > 0);
            }

            /* Taken away again, the chunk is as it was. */
            UT_ASSERT(scene3dGroundSeenSetItemColours(seen, NULL, 0,
                                                      dirty) > 0);
            UT_ASSERT(scene3dGroundBuildChunkIn(seen, &coloured, om, sheet,
                                                NULL, CX, CY, style));
            UT_ASSERT(plain.vertCount == coloured.vertCount);
            UT_ASSERT(memcmp(plain.verts, coloured.verts,
                             plain.vertCount * sizeof(Scene3dVertex)) == 0);
        }

        /* A colour given marks the chunk its square is in and no other,
         * even on the chunk's edge; the same colours again mark nothing; a
         * colour changed, or taken away, marks it again. */
        memset(dirty, 0, sizeof(dirty));
        items[0] = blue;
        items[0].mx = X0 + 15;
        UT_ASSERT(scene3dGroundSeenSetItemColours(seen, items, 1, dirty) > 0);
        UT_ASSERT(countDirty(dirty) == 1);
        UT_ASSERT(dirty[SCENE3D_CHUNK_INDEX(CX, CY)] == 1);
        memset(dirty, 0, sizeof(dirty));
        UT_ASSERT(scene3dGroundSeenSetItemColours(seen, items, 1, dirty) == 0);
        UT_ASSERT(countDirty(dirty) == 0);
        items[0].rgba[0] = 21;
        UT_ASSERT(scene3dGroundSeenSetItemColours(seen, items, 1, dirty) > 0);
        UT_ASSERT(countDirty(dirty) == 1);
        /* The record keeps its colours through a reset. */
        scene3dGroundSeenReset(seen);
        UT_ASSERT(seen->itemColourCount == 1);
        memset(dirty, 0, sizeof(dirty));
        UT_ASSERT(scene3dGroundSeenSetItemColours(seen, NULL, 0, dirty) > 0);
        UT_ASSERT(countDirty(dirty) == 1);
        UT_ASSERT(seen->itemColourCount == 0);

        scene3dMeshFree(&plain);
        scene3dMeshFree(&coloured);
    }

    free(seen);
    free(om);
    return 0;
}

/* scene3dGroundMarkRect marks what marking each of its squares would, clips
 * to the map and marks nothing for an empty rectangle. */
int run_scene3d_ground_dirty_rect(void) {
    static const int rects[][4] = {
        {X0 + 7, Y0 + 7, X0 + 7, Y0 + 7},   /* one square, mid chunk */
        {X0 + 3, Y0 + 5, X0 + 11, Y0 + 9},  /* a brush inside one chunk */
        {X0 + 10, Y0 + 2, X0 + 18, Y0 + 6}, /* across a chunk edge */
        {X0 - 2, Y0 - 2, X0 + 2, Y0 + 2},   /* round a chunk corner */
        {0, 0, 8, 8},                       /* the map's corner */
        {250, 3, 255, 40},                  /* the map's east edge */
        {-6, -6, 3, 3},                     /* partly off the map */
        {0, 0, 255, 255},                   /* the whole map */
    };
    uint8_t want[SCENE3D_CHUNK_COUNT], got[SCENE3D_CHUNK_COUNT];
    size_t r;
    int x, y;

    for (r = 0; r < sizeof(rects) / sizeof(rects[0]); r++) {
        memset(want, 0, sizeof(want));
        memset(got, 0, sizeof(got));
        for (x = rects[r][0]; x <= rects[r][2]; x++) {
            for (y = rects[r][1]; y <= rects[r][3]; y++) {
                scene3dGroundMarkSquare(want, x, y);
            }
        }
        scene3dGroundMarkRect(got, rects[r][0], rects[r][1], rects[r][2],
                              rects[r][3]);
        UT_ASSERT(memcmp(want, got, sizeof(want)) == 0);
    }

    /* A brush in the middle of a chunk is that chunk alone; one over a
     * corner is the four round it. */
    memset(got, 0, sizeof(got));
    scene3dGroundMarkRect(got, X0 + 4, Y0 + 4, X0 + 11, Y0 + 11);
    UT_ASSERT(countDirty(got) == 1);
    memset(got, 0, sizeof(got));
    scene3dGroundMarkRect(got, X0 - 1, Y0 - 1, X0, Y0);
    UT_ASSERT(countDirty(got) == 4);

    /* Empty, or wholly off the map: nothing. */
    memset(got, 0, sizeof(got));
    scene3dGroundMarkRect(got, X0 + 5, Y0, X0 + 4, Y0 + 3);
    scene3dGroundMarkRect(got, X0, Y0 + 5, X0 + 3, Y0 + 4);
    scene3dGroundMarkRect(got, 256, 0, 300, 10);
    scene3dGroundMarkRect(got, -9, -9, -1, -1);
    UT_ASSERT(countDirty(got) == 0);
    return 0;
}

/* A skin's wall run reaches further along a row or a column than the four
 * squares a change marks round it: a line of building that stops being a
 * wall when a square at its end is cleared changes in the chunk across the
 * edge too, six squares off, and the sync marks that chunk. */
int run_scene3d_ground_dirty_wall_run(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    uint8_t *dirty = (uint8_t *)calloc(SCENE3D_CHUNK_COUNT, 1);
    Scene3dBuildings rules;
    Scene3dMesh before, after;
    const int edge = SCENE3D_CHUNK_SQUARES; /* the next chunk's first square */
    int way, k, rc = 0;

    UT_ASSERT(om != NULL && seen != NULL && dirty != NULL);
    scene3dMeshInit(&before);
    scene3dMeshInit(&after);
    for (way = 0; way < 2 && rc == 0; way++) {
        /* A line of nine building squares, the last three in the next
           chunk, as long as the skin's wall run: a wall. */
        int cx = way == 0 ? CX + 1 : CX, cy = way == 0 ? CY : CY + 1;
        memset(om->tile, GRASS, sizeof(om->tile));
        memset(om->flags, LIVE, sizeof(om->flags));
        for (k = -6; k <= 2; k++) {
            if (way == 0) om->tile[X0 + edge + k][Y0 + 8] = BUILDING;
            else om->tile[X0 + 8][Y0 + edge + k] = BUILDING;
        }
        scene3dGroundSeenReset(seen);
        scene3dGroundSeenSetDetail(seen, true);
        scene3dGroundSeenSetMiniature(seen, true);
        scene3dBuildingsBuiltIn(&rules);
        rules.wallRun = 9;
        scene3dGroundSeenSetBuildings(seen, &rules);
        scene3dGroundSync(seen, om, dirty);
        if (!scene3dGroundBuildChunkIn(seen, &before, om, NULL, NULL, cx, cy,
                                       SCENE3D_GROUND_STYLE_PAINTED)) {
            rc = 1;
            break;
        }
        /* Its first square cleared: eight are left, not a wall. */
        if (way == 0) om->tile[X0 + edge - 6][Y0 + 8] = GRASS;
        else om->tile[X0 + 8][Y0 + edge - 6] = GRASS;
        memset(dirty, 0, SCENE3D_CHUNK_COUNT);
        UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 1);
        if (!scene3dGroundBuildChunkIn(seen, &after, om, NULL, NULL, cx, cy,
                                       SCENE3D_GROUND_STYLE_PAINTED)) {
            rc = 1;
            break;
        }
        /* The chunk across the edge is built differently now ... */
        if (before.vertCount == after.vertCount &&
            memcmp(before.verts, after.verts,
                   sizeof(Scene3dVertex) * before.vertCount) == 0) {
            fprintf(stderr, "way %d: chunk %d,%d built the same\n", way, cx,
                    cy);
            rc = 1;
            break;
        }
        /* ... and so is marked to be built again. */
        if (!dirty[SCENE3D_CHUNK_INDEX(cx, cy)]) {
            fprintf(stderr, "way %d: chunk %d,%d not marked\n", way, cx, cy);
            rc = 1;
            break;
        }
    }
    scene3dMeshFree(&before);
    scene3dMeshFree(&after);
    free(dirty);
    free(seen);
    free(om);
    return rc;
}

int run_scene3d_ground_heights(void) {
    OverviewMap *om = makeMap();
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    Scene3dMesh m;
    float c[4], d[4];
    uint32_t i;
    int x, y;

    UT_ASSERT(om != NULL && heights != NULL);
    scene3dMeshInit(&m);

    /* No heights: flat everywhere. */
    scene3dGroundCornerHeights(NULL, 40, 50, c);
    UT_ASSERT(c[0] == 0.0f && c[1] == 0.0f && c[2] == 0.0f && c[3] == 0.0f);
    UT_ASSERT(scene3dGroundHeightAt(NULL, 40.5f, 50.5f) == 0.0f);

    /* A level field is level at its own height and adds no geometry. */
    memset(heights, 4, (size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, heights, CX, CY));
    UT_ASSERT(m.vertCount == 256 * 12);
    for (i = 0; i < m.vertCount; i++) {
        UT_ASSERT(m.verts[i].pos[1] == 4.0f * SCENE3D_HEIGHT_STEP);
    }
    UT_ASSERT(scene3dGroundHeightAt(heights, 40.5f, 50.5f) ==
              4.0f * SCENE3D_HEIGHT_STEP);
    UT_ASSERT(scene3dGroundHeightAt(heights, -3.0f, 50.5f) == 0.0f);

    /* The layer is the sim's: square (mx, my) is at mx * 256 + my. A lone
     * raised square far over the cliff threshold stays a level block. */
    heights[(X0 + 5) * 256 + (Y0 + 9)] = 40;
    UT_ASSERT(scene3dGroundHeightAt(heights, (float)X0 + 5.5f,
                                    (float)Y0 + 9.5f) ==
              40.0f * SCENE3D_HEIGHT_STEP);
    UT_ASSERT(scene3dGroundHeightAt(heights, (float)X0 + 9.5f,
                                    (float)Y0 + 5.5f) ==
              4.0f * SCENE3D_HEIGHT_STEP);

    /* A gentle slope, one unit a square going east: corners are shared, so
     * the surface has no gaps and needs no upright faces. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)(x / 2 + (x % 2));
        }
    }
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, heights, CX, CY));
    UT_ASSERT(m.vertCount >= 256 * 12);
    UT_ASSERT(uprightTriangles(&m) == 0);
    for (x = X0; x < X0 + 15; x++) {
        scene3dGroundCornerHeights(heights, x, Y0 + 3, c);
        scene3dGroundCornerHeights(heights, x + 1, Y0 + 3, d);
        /* This square's east corners are the next one's west corners. */
        UT_ASSERT(c[3] == d[0] && c[2] == d[1]);
    }
    /* The height under a square's corner is the corner, and under its
     * middle the square's own height. */
    scene3dGroundCornerHeights(heights, X0 + 3, Y0 + 3, c);
    UT_ASSERT(fabsf(scene3dGroundHeightAt(heights, (float)(X0 + 3),
                                          (float)(Y0 + 3)) - c[0]) < 1e-5f);
    {
        float mid = scene3dGroundHeightAt(heights, (float)X0 + 3.5f,
                                          (float)Y0 + 3.5f);
        UT_ASSERT(fabsf(mid - (float)SCENE3D_HEIGHT_AT(heights, X0 + 3, Y0 + 3) *
                                  SCENE3D_HEIGHT_STEP) < 1e-5f);
    }

    /* A step of ten units down the middle of the chunk is over the cliff
     * threshold: each side stays level and the change between them is a
     * short steep band of rock along the step, with no upright face and
     * nothing see-through. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)(x < X0 + 8 ? 2 : 12);
        }
    }
    UT_ASSERT(SCENE3D_CLIFF_STEP < 10);
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, heights, CX, CY));
    UT_ASSERT(uprightTriangles(&m) == 0);
    UT_ASSERT(scene3dGroundHeightAt(heights, (float)X0 + 7.5f,
                                    (float)Y0 + 3.5f) ==
              2.0f * SCENE3D_HEIGHT_STEP);
    UT_ASSERT(scene3dGroundHeightAt(heights, (float)X0 + 8.5f,
                                    (float)Y0 + 3.5f) ==
              12.0f * SCENE3D_HEIGHT_STEP);
    UT_ASSERT(fabsf(scene3dGroundHeightAt(heights, (float)X0 + 8.0f,
                                          (float)Y0 + 3.5f) -
                    7.0f * SCENE3D_HEIGHT_STEP) < 1e-4f);
    /* Most of each side is still level: a quarter of a square from the
     * step the ground is within a twentieth of a square of its own height. */
    UT_ASSERT(fabsf(scene3dGroundHeightAt(heights, (float)X0 + 7.75f,
                                          (float)Y0 + 3.5f) -
                    2.0f * SCENE3D_HEIGHT_STEP) < 0.05f);
    UT_ASSERT(fabsf(scene3dGroundHeightAt(heights, (float)X0 + 8.25f,
                                          (float)Y0 + 3.5f) -
                    12.0f * SCENE3D_HEIGHT_STEP) < 0.05f);
    /* The band is rock, it looks west towards the low ground, and it lies
     * within a fifth of a square of the step. */
    {
        uint32_t rock = 0, clear = 0;
        for (i = 0; i < m.vertCount; i++) {
            const Scene3dVertex *v = &m.verts[i];
            if (v->rgba[3] < 255) clear++;
            if (v->tag[1] != 0.0f || v->tag[0] != SCENE3D_MATERIAL_ROCK) {
                continue;
            }
            rock++;
            UT_ASSERT(v->normal[0] < -0.5f);
            UT_ASSERT(v->pos[0] > (float)(X0 + 8) - 0.2f &&
                      v->pos[0] < (float)(X0 + 8) + 0.2f);
        }
        UT_ASSERT(rock >= 16 * 4 * 3);
        UT_ASSERT(clear == 0);
    }

    /* A building on raised ground stands on it. */
    om->tile[X0 + 12][Y0 + 12] = BUILD_SINGLE;
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, heights, CX, CY));
    {
        float lo[3], hi[3];
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(hi[1] == 12.0f * SCENE3D_HEIGHT_STEP + SCENE3D_WALL_HEIGHT);
    }

    /* A bridge over a river one square wide, from grass to grass: the land
     * at each end keeps its height right up to the deck, across the whole
     * width of the square, so a tank drives on without dipping. Along the
     * rest of the river the bank still falls to the water. */
    {
        Scene3dGroundSeen *seen = (Scene3dGroundSeen *)malloc(sizeof(*seen));
        uint8_t dirty[SCENE3D_CHUNK_COUNT];
        OverviewMap *river = makeMap();
        float z, across;

        UT_ASSERT(seen != NULL && river != NULL);
        for (x = 0; x < SCENE3D_CHUNK_SQUARES; x++) {
            river->tile[X0 + x][Y0 + 6] = RIVER;
        }
        river->tile[X0 + 8][Y0 + 6] = ROAD_WATER10;
        memset(seen, 0, sizeof(*seen));
        memset(dirty, 0, sizeof(dirty));
        scene3dGroundSeenReset(seen);
        scene3dGroundSeenSetStyle(seen, SCENE3D_GROUND_STYLE_PAINTED);
        scene3dGroundSync(seen, river, dirty);
        for (across = 0.02f; across < 1.0f; across += 0.12f) {
            for (z = 5.5f; z <= 7.5f; z += 0.05f) {
                UT_ASSERT(fabsf(scene3dGroundHeightAtIn(
                              seen, NULL, (float)X0 + 8.0f + across,
                              (float)Y0 + z)) < 1e-4f);
            }
        }
        UT_ASSERT(scene3dGroundHeightAtIn(seen, NULL, (float)X0 + 3.5f,
                                          (float)Y0 + 5.99f) < -0.05f);
        UT_ASSERT(scene3dGroundHeightAtIn(seen, NULL, (float)X0 + 3.5f,
                                          (float)Y0 + 7.01f) < -0.05f);
        /* With ShoreTile On the land keeps its height right up to its
         * square's edge, and the bank falls inside the river's square
         * (the height here stops at the water's surface), so the land
         * beside the river stays level where it dipped above. */
        {
            Scene3dGroundColours shore;
            scene3dGroundColoursBuiltIn(&shore);
            shore.shoreTile = 1;
            UT_ASSERT(scene3dGroundSeenSetColours(seen, &shore));
            for (z = 5.0f; z <= 5.991f; z += 0.049f) {
                UT_ASSERT(fabsf(scene3dGroundHeightAtIn(
                              seen, NULL, (float)X0 + 3.5f,
                              (float)Y0 + z)) < 1e-4f);
                UT_ASSERT(fabsf(scene3dGroundHeightAtIn(
                              seen, NULL, (float)X0 + 3.5f,
                              (float)Y0 + 13.0f - z)) < 1e-4f);
            }
            UT_ASSERT(scene3dGroundSeenSetColours(seen, NULL));
            UT_ASSERT(scene3dGroundHeightAtIn(seen, NULL, (float)X0 + 3.5f,
                                              (float)Y0 + 5.99f) < -0.05f);
        }
        /* A step in height between the land and the bridge is left as it
         * was: the land there is not held to the deck. */
        memset(heights, 0, (size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
        SCENE3D_HEIGHT_AT(heights, X0 + 8, Y0 + 5) = 2;
        UT_ASSERT(scene3dGroundHeightAtIn(seen, heights, (float)X0 + 8.5f,
                                          (float)Y0 + 5.99f) <
                  2.0f * SCENE3D_HEIGHT_STEP - 0.05f);
        free(river);
        free(seen);
    }

    scene3dMeshFree(&m);
    free(heights);
    free(om);
    return 0;
}

/* The lowest of a bridge's posts (BridgePosts On) in one square, found by
 * their colour, and whether any of them has a face looking straight down.
 * `side` picks the posts by where they stand: -1 the west half of the
 * square, 1 the east half, 0 both. */
static float postFoot(const Scene3dMesh *m, int mx, int side, bool *down) {
    float low = 1e9f;
    uint32_t t;
    int k;
    for (t = 0; t < m->indexCount / 3; t++) {
        bool post = true;
        float n[3];
        for (k = 0; k < 3 && post; k++) {
            const Scene3dVertex *v = &m->verts[m->indices[t * 3 + k]];
            float fx = v->pos[0] - (float)mx;
            post = v->rgba[0] > 200 && v->rgba[1] < 40 && v->rgba[2] > 200 &&
                   fx >= -1e-4f && fx <= 1.0001f &&
                   (side == 0 || (side < 0 ? fx < 0.5f : fx > 0.5f));
        }
        if (!post) continue;
        triNormal(m, t, n);
        if (n[1] < 0.0f && fabsf(n[1]) > fabsf(n[0]) + fabsf(n[2])) {
            *down = true;
        }
        for (k = 0; k < 3; k++) {
            float y = m->verts[m->indices[t * 3 + k]].pos[1];
            if (y < low) low = y;
        }
    }
    return low;
}

/* BridgePosts On: each post goes down through the water into the bed under
 * it, the river's or, beside the deep sea, the sea's deeper one, with no
 * bottom face. A post that stops at the slab under the deck is the fault this
 * catches. */
int run_scene3d_ground_bridge_posts(void) {
    OverviewMap *om = makeMap();
    Scene3dGroundColours posts;
    const float surface = SCENE3D_RIVER_LEVEL;
    const float riverBed = surface - SCENE3D_RIVER_DEPTH;
    Scene3dMesh m;
    float west, east;
    bool down = false;
    int x;

    UT_ASSERT(om != NULL);
    scene3dMeshInit(&m);
    scene3dGroundColoursBuiltIn(&posts);
    posts.bridgePosts = 1;
    posts.shoreTile = 1;
    posts.bridgeRail[0] = 255;
    posts.bridgeRail[1] = 0;
    posts.bridgeRail[2] = 255;
    scene3dGroundSetColours(&posts);

    /* A bridge across a river running east and west: its posts stand on its
     * east and west sides, over the river. */
    for (x = 0; x < SCENE3D_CHUNK_SQUARES; x++) {
        om->tile[X0 + x][Y0 + 6] = RIVER;
    }
    om->tile[X0 + 8][Y0 + 6] = ROAD_WATER10;
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    west = postFoot(&m, X0 + 8, -1, &down);
    east = postFoot(&m, X0 + 8, 1, &down);
    UT_ASSERT_MSG(west < 1e8f && east < 1e8f, "no posts found");
    UT_ASSERT_MSG(!down, "a post has a bottom face");
    UT_ASSERT_MSG(west <= riverBed && west > riverBed - 0.1f,
                  "west posts' foot %.3f, river bed %.3f", (double)west,
                  (double)riverBed);
    UT_ASSERT_MSG(east <= riverBed && east > riverBed - 0.1f,
                  "east posts' foot %.3f, river bed %.3f", (double)east,
                  (double)riverBed);

    /* Deep sea east of it: the posts on that side go deeper, into the
     * sea's bed, and those on the river's side stay as they were. */
    for (x = 9; x < SCENE3D_CHUNK_SQUARES; x++) {
        om->tile[X0 + x][Y0 + 6] = DEEP_SEA_SOLID;
    }
    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    down = false;
    {
        float w = postFoot(&m, X0 + 8, -1, &down);
        float e = postFoot(&m, X0 + 8, 1, &down);
        UT_ASSERT_MSG(!down, "a post has a bottom face");
        UT_ASSERT_MSG(fabsf(w - west) < 0.02f, "river side %.3f, was %.3f",
                      (double)w, (double)west);
        UT_ASSERT_MSG(e < east - 0.02f &&
                          e > surface - SCENE3D_SEA_DEPTH - 0.1f,
                      "sea side %.3f, river side %.3f", (double)e,
                      (double)west);
    }

    scene3dGroundSetColours(NULL);
    scene3dMeshFree(&m);
    free(om);
    return 0;
}

int run_scene3d_ground_tiles(void) {
    int armour = -1;
    bool friendly = false;
    int tile;

    UT_ASSERT(scene3dGroundKindOfTile(OVERVIEW_UNSEEN) == SCENE3D_GROUND_UNSEEN);
    UT_ASSERT(scene3dGroundKindOfTile(GRASS) == SCENE3D_GROUND_GRASS);
    UT_ASSERT(scene3dGroundKindOfTile(SWAMP) == SCENE3D_GROUND_SWAMP);
    UT_ASSERT(scene3dGroundKindOfTile(RUBBLE) == SCENE3D_GROUND_RUBBLE);
    UT_ASSERT(scene3dGroundKindOfTile(HALFBUILDING) ==
              SCENE3D_GROUND_HALF_BUILDING);
    UT_ASSERT(scene3dGroundKindOfTile(ROAD_HORZ) == SCENE3D_GROUND_ROAD);
    UT_ASSERT(scene3dGroundKindOfTile(ROAD_T4) == SCENE3D_GROUND_ROAD);
    UT_ASSERT(scene3dGroundKindOfTile(ROAD_SIDE4) == SCENE3D_GROUND_ROAD);
    UT_ASSERT(scene3dGroundKindOfTile(ROAD_WATER1) == SCENE3D_GROUND_BRIDGE);
    UT_ASSERT(scene3dGroundKindOfTile(ROAD_WATER11) == SCENE3D_GROUND_BRIDGE);
    UT_ASSERT(scene3dGroundKindOfTile(BUILD_SINGLE) == SCENE3D_GROUND_BUILDING);
    UT_ASSERT(scene3dGroundKindOfTile(BUILD_MOST4) == SCENE3D_GROUND_BUILDING);
    UT_ASSERT(scene3dGroundKindOfTile(RIVER_END1) == SCENE3D_GROUND_RIVER);
    UT_ASSERT(scene3dGroundKindOfTile(RIVER_CORN4) == SCENE3D_GROUND_RIVER);
    UT_ASSERT(scene3dGroundKindOfTile(DEEP_SEA_SOLID) == SCENE3D_GROUND_DEEP_SEA);
    UT_ASSERT(scene3dGroundKindOfTile(DEEP_SEA_SIDE4) == SCENE3D_GROUND_DEEP_SEA);
    UT_ASSERT(scene3dGroundKindOfTile(BOAT_0) == SCENE3D_GROUND_BOAT);
    UT_ASSERT(scene3dGroundKindOfTile(BOAT_7) == SCENE3D_GROUND_BOAT);
    UT_ASSERT(scene3dGroundKindOfTile(FOREST_SINGLE) == SCENE3D_GROUND_FOREST);
    UT_ASSERT(scene3dGroundKindOfTile(FOREST_RIGHT) == SCENE3D_GROUND_FOREST);
    UT_ASSERT(scene3dGroundKindOfTile(CRATER_SINGLE) == SCENE3D_GROUND_CRATER);
    UT_ASSERT(scene3dGroundKindOfTile(CRATER_RIGHT) == SCENE3D_GROUND_CRATER);
    /* Every piece craters join with is a crater too. */
    for (tile = CRATER_SINGLE; tile <= CRATER_MIDDLE; tile++) {
        UT_ASSERT(scene3dGroundKindOfTile((uint8_t)tile) == SCENE3D_GROUND_CRATER);
    }
    UT_ASSERT(scene3dGroundKindOfTile(BASE_GOOD) == SCENE3D_GROUND_BASE);
    UT_ASSERT(scene3dGroundKindOfTile(BASE_NEUTRAL) == SCENE3D_GROUND_BASE);
    UT_ASSERT(scene3dGroundKindOfTile(BASE_EVIL) == SCENE3D_GROUND_BASE);

    /* Every pillbox tile reads back as the armour and side in its name. */
    UT_ASSERT(scene3dGroundPillOfTile(PILL_EVIL_15, &armour, &friendly));
    UT_ASSERT(armour == 15 && !friendly);
    UT_ASSERT(scene3dGroundPillOfTile(PILL_EVIL_14, &armour, &friendly));
    UT_ASSERT(armour == 14 && !friendly);
    UT_ASSERT(scene3dGroundPillOfTile(PILL_EVIL_0, &armour, &friendly));
    UT_ASSERT(armour == 0 && !friendly);
    UT_ASSERT(scene3dGroundPillOfTile(PILL_GOOD_15, &armour, &friendly));
    UT_ASSERT(armour == 15 && friendly);
    UT_ASSERT(scene3dGroundPillOfTile(PILL_GOOD_7, &armour, &friendly));
    UT_ASSERT(armour == 7 && friendly);
    UT_ASSERT(scene3dGroundPillOfTile(PILL_GOOD_0, NULL, NULL));
    UT_ASSERT(!scene3dGroundPillOfTile(BASE_GOOD, &armour, &friendly));
    UT_ASSERT(!scene3dGroundPillOfTile(GRASS, &armour, &friendly));
    for (tile = 0; tile < 256; tile++) {
        bool isPill = scene3dGroundKindOfTile((uint8_t)tile) ==
                      SCENE3D_GROUND_PILL;
        UT_ASSERT(isPill == scene3dGroundPillOfTile((uint8_t)tile, NULL, NULL));
    }

    /* A base's owner colour is the tile's: three different colours, and
     * none for a tile that is not a base. */
    {
        uint8_t good[4], neutral[4], evil[4];
        UT_ASSERT(scene3dGroundBaseColour(BASE_GOOD, good));
        UT_ASSERT(scene3dGroundBaseColour(BASE_NEUTRAL, neutral));
        UT_ASSERT(scene3dGroundBaseColour(BASE_EVIL, evil));
        UT_ASSERT(good[1] > good[0] && evil[0] > evil[1] &&
                  neutral[0] > neutral[2] && neutral[1] > neutral[2]);
        UT_ASSERT(memcmp(good, neutral, 4) != 0 && memcmp(good, evil, 4) != 0 &&
                  memcmp(neutral, evil, 4) != 0);
        for (tile = 0; tile < 256; tile++) {
            bool isBase = scene3dGroundKindOfTile((uint8_t)tile) ==
                          SCENE3D_GROUND_BASE;
            UT_ASSERT(isBase == scene3dGroundBaseColour((uint8_t)tile, NULL));
        }
    }
    return 0;
}

/* ---- no two level surfaces in one plane over the same ground ---- */

/* Whether two triangles overlap seen from above, by more than a sliver:
 * no side of either has the whole of the other outside it. Triangles that
 * only share a side or a corner do not overlap. */
static bool trianglesOverlapXZ(const float a[3][2], const float b[3][2]) {
    const float (*tri[2])[2] = { a, b };
    const float eps = 1e-3f;
    int t, e, k;
    for (t = 0; t < 2; t++) {
        const float (*p)[2] = tri[t];
        const float (*q)[2] = tri[1 - t];
        float turn = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) -
                     (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]);
        for (e = 0; e < 3; e++) {
            const float *from = p[e], *to = p[(e + 1) % 3];
            float nx = to[1] - from[1], nz = from[0] - to[0];
            float len = sqrtf(nx * nx + nz * nz);
            bool outside = true;
            if (len < 1e-9f) continue;
            /* The normal points away from the triangle's third corner. */
            if (turn < 0.0f) { nx = -nx; nz = -nz; }
            for (k = 0; k < 3; k++) {
                float d = ((q[k][0] - from[0]) * nx + (q[k][1] - from[1]) * nz) / len;
                if (d < -eps) outside = false;
            }
            if (outside) return false;
        }
    }
    return true;
}

/* How many pairs of level triangles that face up lie in one plane, or within
 * less than the lift a road's centre line and a kerb are given, and overlap.
 * Which of such a pair is drawn is up to the graphics card. Prints the first
 * few. */
static int levelOverlaps(const Scene3dMesh *m) {
    uint32_t count = m->indexCount / 3, t, u, n = 0;
    uint32_t *level = (uint32_t *)malloc(sizeof(uint32_t) * (count + 1));
    int pairs = 0, k;

    if (level == NULL) return -1;
    for (t = 0; t < count; t++) {
        float nrm[3], len;
        const float *a = m->verts[m->indices[t * 3]].pos;
        const float *b = m->verts[m->indices[t * 3 + 1]].pos;
        const float *c = m->verts[m->indices[t * 3 + 2]].pos;
        triNormal(m, t, nrm);
        len = sqrtf(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
        if (len < 1e-7f || nrm[1] / len < 0.999f) continue;
        if (fabsf(a[1] - b[1]) > 1e-3f || fabsf(a[1] - c[1]) > 1e-3f) continue;
        level[n++] = t;
    }
    for (t = 0; t < n; t++) {
        float a[3][2], ya = m->verts[m->indices[level[t] * 3]].pos[1];
        for (k = 0; k < 3; k++) {
            a[k][0] = m->verts[m->indices[level[t] * 3 + k]].pos[0];
            a[k][1] = m->verts[m->indices[level[t] * 3 + k]].pos[2];
        }
        for (u = t + 1; u < n; u++) {
            float b[3][2], yb = m->verts[m->indices[level[u] * 3]].pos[1];
            if (fabsf(ya - yb) > 0.002f) continue;
            for (k = 0; k < 3; k++) {
                b[k][0] = m->verts[m->indices[level[u] * 3 + k]].pos[0];
                b[k][1] = m->verts[m->indices[level[u] * 3 + k]].pos[2];
            }
            if (!trianglesOverlapXZ((const float (*)[2])a, (const float (*)[2])b)) {
                continue;
            }
            if (pairs < 12) {
                printf("  overlap at height %.4f and %.4f: (%.2f,%.2f) (%.2f,%.2f) "
                       "(%.2f,%.2f) with (%.2f,%.2f) (%.2f,%.2f) (%.2f,%.2f)\n",
                       (double)ya, (double)yb, (double)a[0][0] - X0,
                       (double)a[0][1] - Y0, (double)a[1][0] - X0,
                       (double)a[1][1] - Y0, (double)a[2][0] - X0,
                       (double)a[2][1] - Y0, (double)b[0][0] - X0,
                       (double)b[0][1] - Y0, (double)b[1][0] - X0,
                       (double)b[1][1] - Y0, (double)b[2][0] - X0,
                       (double)b[2][1] - Y0);
            }
            pairs++;
        }
    }
    free(level);
    return pairs;
}

/* Roads, paving and bridges on flat ground: a corner, a T junction, a
 * crossing, a road's end, a paved field with a pillbox in it and open ground
 * round it, a road leading out of the field, and bridges over a river, one
 * of them leading on to the paving, a bridge that is a corner between
 * buildings and one along a bank. Nothing level lies over anything else level
 * at the same height. */
int run_scene3d_ground_overlap(void) {
    OverviewMap *om = makeMap();
    Scene3dMesh m;
    int x, y, pairs;

    UT_ASSERT(om != NULL);
    scene3dMeshInit(&m);

    /* A road along row 2 with a crossing at column 3, a T junction at column
       7 and a corner at column 11, where it turns south. */
    for (x = 1; x <= 11; x++) om->tile[X0 + x][Y0 + 2] = ROAD_HORZ;
    for (y = 0; y <= 4; y++) om->tile[X0 + 3][Y0 + y] = ROAD_VERT;
    om->tile[X0 + 7][Y0 + 3] = ROAD_VERT;
    for (y = 3; y <= 5; y++) om->tile[X0 + 11][Y0 + y] = ROAD_VERT;
    /* Buildings in the corners of the crossing and round the T junction, as
       a road through a town has them. */
    om->tile[X0 + 2][Y0 + 1] = om->tile[X0 + 4][Y0 + 1] = BUILDING;
    om->tile[X0 + 2][Y0 + 3] = om->tile[X0 + 4][Y0 + 3] = BUILDING;
    for (x = 6; x <= 8; x++) om->tile[X0 + x][Y0 + 1] = BUILDING;
    om->tile[X0 + 6][Y0 + 3] = om->tile[X0 + 8][Y0 + 3] = BUILDING;
    /* A river along row 6, bridged where the corner's road would cross it,
       and once more out in the open. */
    for (x = 0; x < SCENE3D_CHUNK_SQUARES; x++) om->tile[X0 + x][Y0 + 6] = RIVER;
    om->tile[X0 + 11][Y0 + 6] = ROAD_WATER10;
    om->tile[X0 + 14][Y0 + 6] = ROAD_WATER10;
    om->tile[X0 + 11][Y0 + 7] = ROAD_VERT;
    /* A paved field five squares by four with a pillbox in it, the road from
       the bridge running into its top side. */
    for (x = 9; x <= 13; x++) {
        for (y = 8; y <= 11; y++) om->tile[X0 + x][Y0 + y] = ROAD_SOLID;
    }
    om->tile[X0 + 10][Y0 + 9] = PILL_EVIL_15;
    /* A road out of the field's west side, and a bridge straight off its
       south side. */
    for (x = 5; x <= 8; x++) om->tile[X0 + x][Y0 + 10] = ROAD_HORZ;
    for (x = 0; x < SCENE3D_CHUNK_SQUARES; x++) om->tile[X0 + x][Y0 + 12] = RIVER;
    om->tile[X0 + 12][Y0 + 12] = ROAD_WATER10;
    om->tile[X0 + 12][Y0 + 13] = ROAD_VERT;

    /* A bridge that is a corner, with a road to its west and north, a
       building east of it and across its corners, and water to the south;
       and a bridge that runs along a bank, land north of it and water
       south. */
    om->tile[X0 + 1][Y0 + 8] = om->tile[X0 + 3][Y0 + 8] = BUILDING;
    om->tile[X0 + 2][Y0 + 8] = ROAD_VERT;
    om->tile[X0 + 1][Y0 + 9] = ROAD_HORZ;
    om->tile[X0 + 2][Y0 + 9] = ROAD_WATER5;
    om->tile[X0 + 3][Y0 + 9] = BUILDING;
    for (x = 0; x <= 4; x++) om->tile[X0 + x][Y0 + 10] = RIVER;
    om->tile[X0 + 5][Y0 + 14] = om->tile[X0 + 7][Y0 + 14] = ROAD_HORZ;
    om->tile[X0 + 6][Y0 + 14] = ROAD_WATER9;
    for (x = 5; x <= 7; x++) om->tile[X0 + x][Y0 + 15] = RIVER;

    UT_ASSERT(scene3dGroundBuildChunk(&m, om, NULL, NULL, CX, CY));
    UT_ASSERT(m.indexCount > 0);
    pairs = levelOverlaps(&m);
    UT_ASSERT_MSG(pairs == 0, "%d pairs of level triangles overlap",
                  pairs);

    scene3dMeshFree(&m);
    free(om);
    return 0;
}

/* A record whose drawer colours remembered ground itself: chunks built with
 * it are coloured as if every square were live, a record without it still
 * dims, and a square going out of sight is not a change to sync. */
int run_scene3d_ground_lit_by_drawer(void) {
    OverviewMap *om = makeMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)malloc(sizeof(*seen));
    Scene3dMesh live, drawer, baked;
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    uint32_t i;
    int x, y, darker = 0;

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dMeshInit(&live);
    scene3dMeshInit(&drawer);
    scene3dMeshInit(&baked);
    memset(seen, 0, sizeof(*seen));
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    scene3dGroundSeenSetLitByDrawer(seen, true);

    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &live, om, NULL, NULL, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    memset(dirty, 0, sizeof(dirty));
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 256);

    /* Half the chunk goes out of sight. */
    for (x = X0; x < X0 + 8; x++) {
        for (y = Y0; y < Y0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->flags[x][y] = (x & 1) ? 0 : (LIVE | OVERVIEW_F_HIDDEN);
        }
    }
    memset(dirty, 0, sizeof(dirty));
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 0);
    for (i = 0; i < SCENE3D_CHUNK_COUNT; i++) UT_ASSERT(dirty[i] == 0);

    /* Built with the record it is the live chunk, colour for colour. */
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &drawer, om, NULL, NULL, CX, CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(drawer.vertCount == live.vertCount);
    UT_ASSERT(drawer.vertCount > 0);
    for (i = 0; i < drawer.vertCount; i++) {
        UT_ASSERT(memcmp(drawer.verts[i].rgba, live.verts[i].rgba, 4) == 0);
    }

    /* Built without it, and with the record told otherwise, the remembered
     * half is dimmed and the sync sees it. */
    UT_ASSERT(scene3dGroundBuildChunkStyled(&baked, om, NULL, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(baked.vertCount == live.vertCount);
    for (i = 0; i < baked.vertCount; i++) {
        if (baked.verts[i].rgba[1] + 10 < live.verts[i].rgba[1]) darker++;
    }
    UT_ASSERT(darker > 0);
    scene3dGroundSeenSetLitByDrawer(seen, false);
    memset(dirty, 0, sizeof(dirty));
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 128);
    UT_ASSERT(dirty[SCENE3D_CHUNK_INDEX(CX, CY)] == 1);

    /* A reset keeps the record's choice. */
    scene3dGroundSeenSetLitByDrawer(seen, true);
    scene3dGroundSeenReset(seen);
    UT_ASSERT(seen->litByDrawer == 1);

    scene3dMeshFree(&live);
    scene3dMeshFree(&drawer);
    scene3dMeshFree(&baked);
    free(seen);
    free(om);
    return 0;
}

/* ---- models with images of their own ---- */

/* A model builder in the shape of Scene3dGroundModelFn: the built-in model,
 * and where an image is asked for, texture coordinates that run past 1 and
 * an id for the kind and param. */
typedef struct ImageModels {
    bool     give;    /* give images at all */
    bool     unique;  /* a new id for every pillbox built, not one a stage */
    unsigned next;
    int      calls;
} ImageModels;

static float imageU(uint32_t k) { return 0.25f * (float)k; }
static float imageV(uint32_t k) { return 2.0f + (float)(k % 4u); }

static bool imageModelFn(void *ctx, Scene3dMesh *out, int kind, int param,
                         const uint8_t colour[4], unsigned *image) {
    ImageModels *m = (ImageModels *)ctx;
    uint32_t first = out->vertCount, i;
    m->calls++;
    if (!scene3dModelBuild(out, (Scene3dModelKind)kind, param, colour)) {
        return false;
    }
    for (i = first; i < out->vertCount; i++) {
        /* The built-in has none, which the chunk keeps where none is asked
           for. */
        if (out->verts[i].uv[0] != SCENE3D_UV_NONE) return false;
    }
    if (image == NULL || !m->give) return true;
    for (i = first; i < out->vertCount; i++) {
        out->verts[i].uv[0] = imageU(i - first);
        out->verts[i].uv[1] = imageV(i - first);
    }
    if (m->unique && kind == (int)SCENE3D_MODEL_PILL) {
        *image = 5000u + m->next++;
    } else {
        *image = 1000u + (unsigned)kind * 32u + (unsigned)param;
    }
    return true;
}

typedef struct GroundTri {
    Scene3dVertex v[3];
} GroundTri;

static int triCompare(const void *a, const void *b) {
    return memcmp(a, b, sizeof(GroundTri));
}

/* Adds m's triangles to list from *count on, with their texture
 * coordinates left out. */
static void addTris(GroundTri *list, uint32_t *count, const Scene3dMesh *m) {
    uint32_t t;
    int k;
    for (t = 0; t + 2 < m->indexCount; t += 3) {
        GroundTri *tri = &list[(*count)++];
        for (k = 0; k < 3; k++) {
            tri->v[k] = m->verts[m->indices[t + (uint32_t)k]];
            tri->v[k].uv[0] = tri->v[k].uv[1] = 0.0f;
        }
    }
}

/* Whether the chunk's own mesh and its images' meshes hold, between them,
 * exactly the triangles of want, the same in all but texture
 * coordinates. */
static bool sameTriangles(const Scene3dMesh *own,
                          const Scene3dGroundImages *images,
                          const Scene3dMesh *want) {
    uint32_t got = 0, wanted = 0, total = own->indexCount / 3;
    GroundTri *a, *b;
    bool same;
    int i;
    for (i = 0; i < images->count; i++) total += images->mesh[i].indexCount / 3;
    if (total != want->indexCount / 3) return false;
    a = (GroundTri *)malloc(sizeof(GroundTri) * (total > 0 ? total : 1));
    b = (GroundTri *)malloc(sizeof(GroundTri) * (total > 0 ? total : 1));
    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        return false;
    }
    addTris(a, &got, own);
    for (i = 0; i < images->count; i++) addTris(a, &got, &images->mesh[i]);
    addTris(b, &wanted, want);
    qsort(a, got, sizeof(GroundTri), triCompare);
    qsort(b, wanted, sizeof(GroundTri), triCompare);
    same = got == wanted && memcmp(a, b, sizeof(GroundTri) * got) == 0;
    free(a);
    free(b);
    return same;
}

static bool meshesEqual(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(Scene3dVertex) * a->vertCount) ==
               0 &&
           memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) ==
               0;
}

static bool noUv(const Scene3dMesh *m) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        if (m->verts[i].uv[0] != SCENE3D_UV_NONE ||
            m->verts[i].uv[1] != SCENE3D_UV_NONE) {
            return false;
        }
    }
    return true;
}

/* The mesh in images for id, or NULL. */
static const Scene3dMesh *imageMeshOf(const Scene3dGroundImages *images,
                                      unsigned id) {
    int i;
    for (i = 0; i < images->count; i++) {
        if (images->image[i] == id) return &images->mesh[i];
    }
    return NULL;
}

/* Whether every vertex of mesh is a copy of a model of `verts` vertices,
 * placed, with the coordinates imageModelFn gave each. */
static bool imageUvs(const Scene3dMesh *mesh, uint32_t verts) {
    uint32_t i;
    if (verts == 0 || mesh->vertCount % verts != 0) return false;
    for (i = 0; i < mesh->vertCount; i++) {
        if (mesh->verts[i].uv[0] != imageU(i % verts) ||
            mesh->verts[i].uv[1] != imageV(i % verts)) {
            return false;
        }
    }
    return true;
}

/* Whether any vertex of m has no image coordinates. */
static bool anyNoUv(const Scene3dMesh *m) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        if (m->verts[i].uv[0] == SCENE3D_UV_NONE ||
            m->verts[i].uv[1] == SCENE3D_UV_NONE) {
            return true;
        }
    }
    return false;
}

static uint32_t modelVerts(Scene3dModelKind kind, int param) {
    Scene3dMesh m;
    uint32_t n;
    scene3dMeshInit(&m);
    n = scene3dModelBuild(&m, kind, param, NULL) ? m.vertCount : 0;
    scene3dMeshFree(&m);
    return n;
}

/* A chunk on sloping ground with a pillbox in sight and one remembered, a
 * base in sight and one remembered, a pillbox in a team colour, a moored
 * boat and a field of mines, built by a model builder that gives each an
 * image: each model goes into its image's mesh, one mesh for all the mines,
 * with its coordinates as built and nothing else changed (but a mine's sign
 * where it lies over a bend in the ground, cut along it), so that the
 * chunk's mesh and the images' together are the chunk built with every
 * model in it (and that is the chunk the built-in models make). Past
 * SCENE3D_GROUND_IMAGES_MAX images the rest stay in the chunk's mesh with no
 * coordinates. Painted and from a tile sheet. */
int run_scene3d_ground_images_place(void) {
    static const uint8_t kTeam[4] = { 30, 90, 210, 255 };
    OverviewMap *om = makeMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)malloc(sizeof(*seen));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    Scene3dGroundImages images;
    Scene3dGroundItemColour team;
    Scene3dMesh own, all, builtIn;
    Scene3dAtlas atlas;
    ImageModels models;
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    const Scene3dMesh *mesh;
    int rc = 0, x, y, mines = 0, pass, i;

    scene3dMeshInit(&own);
    scene3dMeshInit(&all);
    scene3dMeshInit(&builtIn);
    scene3dGroundImagesInit(&images);
    memset(&models, 0, sizeof(models));
    UT_CHECK(om != NULL && seen != NULL && heights != NULL);
    memset(&atlas, 0, sizeof(atlas));
    atlas.tile[GRASS].u0 = 0.125f;
    atlas.tile[GRASS].v0 = 0.25f;
    atlas.tile[GRASS].u1 = 0.1875f;
    atlas.tile[GRASS].v1 = 0.3125f;
    atlas.tile[RIVER_SOLID] = atlas.tile[GRASS];
    atlas.tile[BASE_NEUTRAL] = atlas.tile[GRASS];
    atlas.tile[BASE_EVIL] = atlas.tile[GRASS];
    /* A slope rising to the east and south, a unit a square. */
    for (x = X0 - 2; x < X0 + SCENE3D_CHUNK_SQUARES + 2; x++) {
        for (y = Y0 - 2; y < Y0 + SCENE3D_CHUNK_SQUARES + 2; y++) {
            SCENE3D_HEIGHT_AT(heights, x, y) =
                (uint8_t)(8 + (x - X0) + (y - Y0) / 2);
        }
    }
    om->tile[X0 + 3][Y0 + 3] = PILL_EVIL_15;
    om->tile[X0 + 5][Y0 + 3] = PILL_GOOD_7;
    om->flags[X0 + 5][Y0 + 3] = 0; /* remembered */
    om->tile[X0 + 7][Y0 + 3] = BASE_NEUTRAL;
    om->tile[X0 + 9][Y0 + 3] = BASE_EVIL;
    om->flags[X0 + 9][Y0 + 3] = 0;
    om->tile[X0 + 11][Y0 + 3] = PILL_EVIL_15;
    for (x = X0 + 2; x <= X0 + 6; x++) {
        for (y = Y0 + 7; y <= Y0 + 9; y++) om->tile[x][y] = RIVER_SOLID;
    }
    om->tile[X0 + 4][Y0 + 8] = BOAT_3;
    for (x = X0 + 1; x < X0 + 15; x++) {
        for (y = Y0 + 12; y <= Y0 + 14; y++) {
            om->flags[x][y] |= OVERVIEW_F_MINE;
            if (x % 3 == 0) om->flags[x][y] &= (uint8_t)~OVERVIEW_F_LIVE;
            mines++;
        }
    }
    /* One mine in the river. */
    om->flags[X0 + 3][Y0 + 9] |= OVERVIEW_F_MINE;
    mines++;

    memset(seen, 0, sizeof(*seen));
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    team.mx = (uint8_t)(X0 + 11);
    team.my = (uint8_t)(Y0 + 3);
    memcpy(team.rgba, kTeam, 4);
    memset(dirty, 0, sizeof(dirty));
    UT_CHECK(scene3dGroundSeenSetItemColours(seen, &team, 1, dirty) != 0);

    for (pass = 0; pass < 2; pass++) {
        const Scene3dAtlas *sheet = pass == 0 ? NULL : &atlas;
        Scene3dGroundStyle style = pass == 0 ? SCENE3D_GROUND_STYLE_PAINTED
                                             : SCENE3D_GROUND_STYLE_TILES;
        /* The built-in models, and the chunk with every model in it. */
        scene3dGroundSeenSetModels(seen, NULL, NULL);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &builtIn, om, sheet, heights,
                                           CX, CY, style));
        models.give = true;
        models.unique = false;
        scene3dGroundSeenSetModels(seen, imageModelFn, &models);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &all, om, sheet, heights, CX,
                                           CY, style));
        UT_CHECK_MSG(meshesEqual(&all, &builtIn), "pass %d", pass);

        UT_CHECK(scene3dGroundBuildChunkImages(seen, &own, &images, om, sheet,
                                               heights, CX, CY, style));
        /* Stage 0 twice (one of them in the team's colour) and stage 8, two
           bases, the boat and the mines. */
        UT_CHECK_MSG(images.count == 5, "%d images in pass %d", images.count,
                     pass);
        UT_CHECK_MSG(sameTriangles(&own, &images, &all), "pass %d", pass);
        UT_CHECK(own.indexCount < all.indexCount);
        if (pass == 0) UT_CHECK(noUv(&own));
        mesh = imageMeshOf(&images, 1000u + SCENE3D_MODEL_MINE * 32u);
        UT_CHECK(mesh != NULL);
        /* A mine whose sign lies over a bend in the ground has the sign cut
           into more pieces than the model's, with coordinates from the
           model's. */
        UT_CHECK(mesh->vertCount >=
                 (uint32_t)mines * modelVerts(SCENE3D_MODEL_MINE, 0));
        UT_CHECK(!anyNoUv(mesh));
        mesh = imageMeshOf(&images, 1000u + SCENE3D_MODEL_PILL * 32u);
        UT_CHECK(mesh != NULL);
        UT_CHECK(mesh->vertCount == 2u * modelVerts(SCENE3D_MODEL_PILL, 0));
        UT_CHECK(imageUvs(mesh, modelVerts(SCENE3D_MODEL_PILL, 0)));
        mesh = imageMeshOf(&images, 1000u + SCENE3D_MODEL_PILL * 32u + 8u);
        UT_CHECK(mesh != NULL && imageUvs(mesh, modelVerts(SCENE3D_MODEL_PILL,
                                                           8)));
        mesh = imageMeshOf(&images, 1000u + SCENE3D_MODEL_BASE * 32u);
        UT_CHECK(mesh != NULL);
        UT_CHECK(mesh->vertCount == 2u * modelVerts(SCENE3D_MODEL_BASE, 0));
        UT_CHECK(imageUvs(mesh, modelVerts(SCENE3D_MODEL_BASE, 0)));
        mesh = imageMeshOf(&images, 1000u + SCENE3D_MODEL_BOAT * 32u);
        UT_CHECK(mesh != NULL && imageUvs(mesh, modelVerts(SCENE3D_MODEL_BOAT,
                                                           0)));

        /* Twice the mines are still one mesh. */
        for (x = X0 + 1; x < X0 + 15; x++) {
            for (y = Y0 + 4; y <= Y0 + 6; y++) {
                om->flags[x][y] |= OVERVIEW_F_MINE;
            }
        }
        UT_CHECK(scene3dGroundBuildChunkImages(seen, &own, &images, om, sheet,
                                               heights, CX, CY, style));
        UT_CHECK(images.count == 5);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &all, om, sheet, heights, CX,
                                           CY, style));
        UT_CHECK(sameTriangles(&own, &images, &all));
        for (x = X0 + 1; x < X0 + 15; x++) {
            for (y = Y0 + 4; y <= Y0 + 6; y++) {
                om->flags[x][y] &= (uint8_t)~OVERVIEW_F_MINE;
            }
        }

        /* More images than there is room for: a row of pillboxes each with
           its own. */
        for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
            om->tile[x][Y0 + 1] = PILL_EVIL_15;
            om->tile[x][Y0 + 5] = PILL_EVIL_15;
        }
        models.unique = true;
        UT_CHECK(scene3dGroundBuildChunkImages(seen, &own, &images, om, sheet,
                                               heights, CX, CY, style));
        UT_CHECK(images.count == SCENE3D_GROUND_IMAGES_MAX);
        for (i = 0; i < images.count; i++) {
            UT_CHECK(images.mesh[i].vertCount > 0);
        }
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &all, om, sheet, heights, CX,
                                           CY, style));
        UT_CHECK(sameTriangles(&own, &images, &all));
        if (pass == 0) UT_CHECK(noUv(&own));
        for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
            om->tile[x][Y0 + 1] = GRASS;
            om->tile[x][Y0 + 5] = GRASS;
        }
    }
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dGroundImagesFree(&images);
    scene3dMeshFree(&own);
    scene3dMeshFree(&all);
    scene3dMeshFree(&builtIn);
    free(heights);
    free(seen);
    free(om);
    return rc;
}

/* With no image to give, scene3dGroundBuildChunkImages gives none and builds,
 * byte for byte, the chunk scene3dGroundBuildChunkStyled builds with no model
 * builder set: models built in, a builder that gives none, and a builder that
 * gives them to a caller that asks for none. A chunk off the map has none
 * either. */
int run_scene3d_ground_images_none(void) {
    OverviewMap *om = makeMap();
    Scene3dGroundImages images;
    Scene3dMesh got, want;
    Scene3dAtlas atlas;
    ImageModels models;
    int rc = 0, pass, x;

    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    scene3dGroundImagesInit(&images);
    memset(&models, 0, sizeof(models));
    UT_CHECK(om != NULL);
    memset(&atlas, 0, sizeof(atlas));
    atlas.tile[GRASS].u0 = 0.125f;
    atlas.tile[GRASS].v0 = 0.25f;
    atlas.tile[GRASS].u1 = 0.1875f;
    atlas.tile[GRASS].v1 = 0.3125f;
    om->tile[X0 + 3][Y0 + 3] = PILL_EVIL_15;
    om->tile[X0 + 5][Y0 + 3] = PILL_GOOD_7;
    om->tile[X0 + 7][Y0 + 3] = BASE_NEUTRAL;
    om->tile[X0 + 4][Y0 + 8] = BOAT_3;
    om->tile[X0 + 5][Y0 + 8] = RIVER_SOLID;
    for (x = X0 + 1; x < X0 + 15; x++) om->flags[x][Y0 + 12] |= OVERVIEW_F_MINE;
    om->flags[X0 + 5][Y0 + 3] = 0;

    for (pass = 0; pass < 2; pass++) {
        const Scene3dAtlas *sheet = pass == 0 ? NULL : &atlas;
        Scene3dGroundStyle style = pass == 0 ? SCENE3D_GROUND_STYLE_PAINTED
                                             : SCENE3D_GROUND_STYLE_TILES;
        /* The chunk built with nothing set. */
        scene3dGroundSetModels(NULL, NULL);
        UT_CHECK(scene3dGroundBuildChunkStyled(&want, om, sheet, NULL, CX, CY,
                                               style));
        UT_CHECK(want.indexCount > 0);

        images.count = 7;
        UT_CHECK(scene3dGroundBuildChunkImages(NULL, &got, &images, om, sheet,
                                               NULL, CX, CY, style));
        UT_CHECK_MSG(images.count == 0 && meshesEqual(&got, &want),
                     "built in, pass %d", pass);

        models.give = false;
        scene3dGroundSetModels(imageModelFn, &models);
        UT_CHECK(scene3dGroundBuildChunkImages(NULL, &got, &images, om, sheet,
                                               NULL, CX, CY, style));
        UT_CHECK_MSG(images.count == 0 && meshesEqual(&got, &want),
                     "no images given, pass %d", pass);

        models.give = true;
        UT_CHECK(scene3dGroundBuildChunkStyled(&got, om, sheet, NULL, CX, CY,
                                               style));
        UT_CHECK_MSG(meshesEqual(&got, &want), "none asked for, pass %d",
                     pass);
        UT_CHECK(scene3dGroundBuildChunkImages(NULL, &got, NULL, om, sheet,
                                               NULL, CX, CY, style));
        UT_CHECK(meshesEqual(&got, &want));
        UT_CHECK(scene3dGroundBuildChunkImages(NULL, &got, &images, om, sheet,
                                               NULL, CX, CY, style));
        UT_CHECK(images.count > 0);

        UT_CHECK(scene3dGroundBuildChunkImages(NULL, &got, &images, om, sheet,
                                               NULL, SCENE3D_CHUNKS_ACROSS, 0,
                                               style));
        UT_CHECK(images.count == 0 && got.indexCount == 0);
    }
done:
    scene3dGroundSetModels(NULL, NULL);
    scene3dGroundImagesFree(&images);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    free(om);
    return rc;
}

/* Whether the mesh has a triangle lying on square (mx, my), its middle
 * inside the square, whose texture coordinates lie inside rect. */
static bool squareHasUv(const Scene3dMesh *m, int mx, int my,
                        const Scene3dUvRect *rect) {
    uint32_t t;
    for (t = 0; t < m->indexCount / 3; t++) {
        const Scene3dVertex *a = &m->verts[m->indices[t * 3]];
        const Scene3dVertex *b = &m->verts[m->indices[t * 3 + 1]];
        const Scene3dVertex *c = &m->verts[m->indices[t * 3 + 2]];
        float cx = (a->pos[0] + b->pos[0] + c->pos[0]) / 3.0f;
        float cz = (a->pos[2] + b->pos[2] + c->pos[2]) / 3.0f;
        if (cx < (float)mx || cx > (float)(mx + 1) || cz < (float)my ||
            cz > (float)(my + 1)) {
            continue;
        }
        if (a->uv[0] >= rect->u0 && a->uv[0] <= rect->u1 &&
            a->uv[1] >= rect->v0 && a->uv[1] <= rect->v1) {
            return true;
        }
    }
    return false;
}

/* The highest point of anything built over the middle of square (mx, my),
 * which on a pillbox's square is the top of its cap. */
static float squareTop(const Scene3dMesh *m, int mx, int my) {
    float top = -1000.0f;
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        if (v->pos[0] < (float)mx + 0.3f || v->pos[0] > (float)mx + 0.7f ||
            v->pos[2] < (float)my + 0.3f || v->pos[2] > (float)my + 0.7f) {
            continue;
        }
        if (v->pos[1] > top) top = v->pos[1];
    }
    return top;
}

/* The ground under a pillbox: which of what the map memory holds there is
 * taken as the ground (scene3dGroundTileBeneath), that the ground is drawn
 * as that ground with the pillbox over it, that a pillbox nothing is known
 * to stand on is drawn on grass, that a pillbox in water stands down in it,
 * and that a change to the ground under a pillbox alone is a change the
 * record finds. */
int run_scene3d_ground_pill_under(void) {
    OverviewMap *om = makeMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    Scene3dMesh m, plain;
    Scene3dAtlas atlas;
    const int px = X0 + 7, py = Y0 + 7;
    float onGrass, inWater;
    int x, y;

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dMeshInit(&m);
    scene3dMeshInit(&plain);

    /* Ground a pillbox can be put down on is taken; nothing known, a wall, a
     * boat, another pillbox or a base is not, and the pillbox's own tile is
     * kept. A square with no pillbox keeps its tile whatever under holds. */
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, ROAD_HORZ) == ROAD_HORZ);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_GOOD_0, SWAMP) == SWAMP);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_3, RUBBLE) == RUBBLE);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, CRATER_SINGLE) ==
              CRATER_SINGLE);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, FOREST_SINGLE) ==
              FOREST_SINGLE);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, GRASS) == GRASS);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, RIVER_SOLID) ==
              RIVER_SOLID);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, DEEP_SEA_SOLID) ==
              DEEP_SEA_SOLID);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, ROAD_WATER9) ==
              ROAD_WATER9);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, OVERVIEW_UNSEEN) ==
              PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, BUILDING) == PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, BUILD_SINGLE) ==
              PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, HALFBUILDING) ==
              PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, BOAT_0) == PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, PILL_GOOD_15) ==
              PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(PILL_EVIL_15, BASE_NEUTRAL) ==
              PILL_EVIL_15);
    UT_ASSERT(scene3dGroundTileBeneath(GRASS, ROAD_HORZ) == GRASS);
    UT_ASSERT(scene3dGroundTileBeneath(BASE_GOOD, ROAD_HORZ) == BASE_GOOD);
    UT_ASSERT(scene3dGroundTileBeneath(OVERVIEW_UNSEEN, ROAD_HORZ) ==
              OVERVIEW_UNSEEN);

    /* From the tile sheet: the ground under the pillbox is the road's tile
     * once it is known, and grass's while it is not. */
    memset(&atlas, 0, sizeof(atlas));
    atlas.tile[GRASS].u0 = 0.125f;
    atlas.tile[GRASS].v0 = 0.25f;
    atlas.tile[GRASS].u1 = 0.1875f;
    atlas.tile[GRASS].v1 = 0.3125f;
    atlas.tile[ROAD_HORZ].u0 = 0.5f;
    atlas.tile[ROAD_HORZ].v0 = 0.5f;
    atlas.tile[ROAD_HORZ].u1 = 0.5625f;
    atlas.tile[ROAD_HORZ].v1 = 0.5625f;
    om->tile[px][py] = PILL_EVIL_15;
    om->under[px][py] = OVERVIEW_UNSEEN;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(squareHasUv(&m, px, py, &atlas.tile[GRASS]));
    UT_ASSERT(!squareHasUv(&m, px, py, &atlas.tile[ROAD_HORZ]));
    om->under[px][py] = ROAD_HORZ;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, &atlas, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_TILES));
    UT_ASSERT(squareHasUv(&m, px, py, &atlas.tile[ROAD_HORZ]));
    UT_ASSERT(!squareHasUv(&m, px, py, &atlas.tile[GRASS]));
    /* A byte that is no ground a pillbox stands on, as a zeroed memory
     * holds, builds just as nothing known does. */
    om->under[px][py] = OVERVIEW_UNSEEN;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&plain, om, NULL, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    om->under[px][py] = 0;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, NULL, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(meshesEqual(&m, &plain));
    onGrass = squareTop(&m, px, py);
    UT_ASSERT_MSG(onGrass > 0.4f, "a pillbox on grass stands %.3f high",
                  (double)onGrass);

    /* In the middle of a river it stands down in the water: its top is as
     * far below where it is on grass as the river's surface is under the
     * ground or more, whether or not it has a footing. */
    for (x = px - 3; x <= px + 3; x++) {
        for (y = py - 3; y <= py + 3; y++) om->tile[x][y] = RIVER_SOLID;
    }
    om->tile[px][py] = PILL_EVIL_15;
    om->under[px][py] = RIVER_SOLID;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, NULL, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    inWater = squareTop(&m, px, py);
    UT_ASSERT_MSG(inWater > 0.0f &&
                      inWater < onGrass + SCENE3D_RIVER_LEVEL + 0.05f,
                  "a pillbox in a river stands %.3f high, on grass %.3f",
                  (double)inWater, (double)onGrass);
    /* The same river with no pillbox has nothing standing over the square. */
    om->tile[px][py] = RIVER_SOLID;
    UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, NULL, NULL, CX, CY,
                                            SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(squareTop(&m, px, py) < 0.0f);

    /* The record: the ground under a pillbox changing is a change, on that
     * square alone; under on a square with no pillbox is no change at all. */
    om->tile[px][py] = PILL_EVIL_15;
    om->under[px][py] = RIVER_SOLID;
    scene3dGroundSeenReset(seen);
    memset(dirty, 0, sizeof(dirty));
    (void)scene3dGroundSync(seen, om, dirty);
    memset(dirty, 0, sizeof(dirty));
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 0);
    om->under[px][py] = DEEP_SEA_SOLID;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 1);
    UT_ASSERT(countDirty(dirty) == 1);
    UT_ASSERT(seen->under[px][py] == DEEP_SEA_SOLID);
    memset(dirty, 0, sizeof(dirty));
    om->under[px + 1][py] = ROAD_HORZ;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 0);
    UT_ASSERT(countDirty(dirty) == 0);
    UT_ASSERT(seen->under[px + 1][py] == OVERVIEW_UNSEEN);
    /* The pillbox going takes what was under it out of the record too. */
    om->tile[px][py] = DEEP_SEA_SOLID;
    UT_ASSERT(scene3dGroundSync(seen, om, dirty) == 1);
    UT_ASSERT(seen->under[px][py] == OVERVIEW_UNSEEN);

    scene3dMeshFree(&m);
    scene3dMeshFree(&plain);
    free(seen);
    free(om);
    return 0;
}
