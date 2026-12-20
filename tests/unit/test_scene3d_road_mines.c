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
 * A mine on a road square is drawn on the road, in every
 * arrangement of road, bridge, water and land round it:
 * on the deck of a road over water, where nothing the
 * ground builds lies over it, as on a road on land. Each
 * mined square's tile is the one screenCalcRoad gives it
 * among its neighbours, and then the other kind (a bridge
 * for a road on land and a road for a bridge), so that
 * every road tile and both kinds meet every neighbour.
 * Built painted and from a tile sheet, in the plain and
 * the miniature look, with and without small things on
 * the ground and a skin's images for the ground, with a
 * mine model in the chunk's mesh and one drawn with its
 * own image, on a flat map and on raised ground.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "screencalc.h"
#include "overview_types.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_types.h"

/* What lies on a side of a mined square: the tile the map memory shows
 * there and the terrain screenCalcRoad reads for it. */
typedef struct RoadSide {
    uint8_t tile;
    uint8_t terrain;
} RoadSide;

enum { SIDE_ROAD, SIDE_BRIDGE, SIDE_RIVER, SIDE_SEA, SIDE_GRASS, SIDE_BASE,
       SIDE_BOAT, SIDE_KINDS };

static const RoadSide kSide[SIDE_KINDS] = {
    { ROAD_SOLID, ROAD },     /* road on land */
    { ROAD_WATER11, ROAD },   /* road over water */
    { RIVER_SOLID, RIVER },
    { DEEP_SEA_SOLID, DEEP_SEA },
    { GRASS, GRASS },
    { BASE_NEUTRAL, ROAD },   /* a base reads as road */
    { BOAT_0, BOAT },
};

/* The sides north, south, east and west take each of these, and the four
 * corners together one of kCorner; then boats on the sides with river at the
 * corners. */
static const int kEdgeKinds[] = { SIDE_ROAD, SIDE_BRIDGE, SIDE_RIVER,
                                  SIDE_SEA, SIDE_GRASS, SIDE_BASE };
static const int kBoatKinds[] = { SIDE_ROAD, SIDE_BRIDGE, SIDE_BOAT,
                                  SIDE_GRASS };
static const int kCorner[] = { SIDE_ROAD, SIDE_RIVER, SIDE_GRASS };
#define EDGE_KINDS 6
#define BOAT_KINDS 4
#define CORNER_KINDS 3
#define ARRANGEMENTS (EDGE_KINDS * EDGE_KINDS * EDGE_KINDS * EDGE_KINDS * \
                          CORNER_KINDS +                                    \
                      BOAT_KINDS * BOAT_KINDS * BOAT_KINDS * BOAT_KINDS)

/* The mined squares lie ACROSS to a row, three squares apart, from (2, 2). */
#define ACROSS 84
#define SPACING 3
#define ROWS ((ARRANGEMENTS + ACROSS - 1) / ACROSS)

/* The mine model the skin's builder gives: a small box of a colour nothing
 * else on the ground has, its foot on the ground and its top MARK_TOP over
 * it. */
#define MARK_TOP 0.05f
static const uint8_t kMark[4] = { 3, 251, 7, 255 };

/* The image the skin's mine is drawn with, or 0 for none. */
static unsigned gMarkImage = 0;

static bool markModels(void *ctx, Scene3dMesh *out, int kind, int param,
                       const uint8_t colour[4], unsigned *image) {
    (void)ctx;
    if (image != NULL) *image = 0;
    if (kind == SCENE3D_MODEL_MINE) {
        static const float lo[3] = { -0.15f, 0.0f, -0.15f };
        static const float hi[3] = { 0.15f, MARK_TOP, 0.15f };
        if (image != NULL) *image = gMarkImage;
        return scene3dMeshAddBox(out, lo, hi, kMark, SCENE3D_FACE_ALL);
    }
    if (kind < 0 || kind >= (int)SCENE3D_MODEL_COUNT) return false;
    return scene3dModelBuild(out, (Scene3dModelKind)kind, param, colour);
}

/* Where arrangement k's mined square lies. */
static void placeOf(int k, int *mx, int *my) {
    *mx = 2 + SPACING * (k % ACROSS);
    *my = 2 + SPACING * (k / ACROSS);
}

/* The kinds round arrangement k: north, south, east, west, then the four
 * corners. */
static void sidesOf(int k, int sides[8]) {
    int i, corner;
    const int plain = EDGE_KINDS * EDGE_KINDS * EDGE_KINDS * EDGE_KINDS *
                      CORNER_KINDS;
    if (k < plain) {
        for (i = 0; i < 4; i++) {
            sides[i] = kEdgeKinds[k % EDGE_KINDS];
            k /= EDGE_KINDS;
        }
        corner = kCorner[k];
    } else {
        k -= plain;
        for (i = 0; i < 4; i++) {
            sides[i] = kBoatKinds[k % BOAT_KINDS];
            k /= BOAT_KINDS;
        }
        corner = SIDE_RIVER;
    }
    for (i = 4; i < 8; i++) sides[i] = corner;
}

/* The road tile the game shows for a road square with these sides. */
static uint8_t roadTileOf(const int sides[8]) {
    /* screenCalcRoad: above left, above, above right, left, right, below
       left, below, below right. Corners: north west, north east, south
       east, south west. */
    return screenCalcRoad(kSide[sides[4]].terrain, kSide[sides[0]].terrain,
                          kSide[sides[5]].terrain, kSide[sides[3]].terrain,
                          kSide[sides[2]].terrain, kSide[sides[7]].terrain,
                          kSide[sides[1]].terrain, kSide[sides[6]].terrain);
}

/* A map with every arrangement laid out, each with a mine on its middle
 * square. otherKind gives each mined square the other kind of road from the
 * one the game shows: a bridge for a road on land, a road for a bridge. */
static OverviewMap *roadMineMap(bool otherKind, bool seen[256]) {
    static const int kAt[8][2] = { { 0, -1 }, { 0, 1 }, { 1, 0 }, { -1, 0 },
                                   { -1, -1 }, { 1, -1 }, { 1, 1 },
                                   { -1, 1 } };
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int k, i, x, y;

    if (om == NULL) return NULL;
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
    for (x = 1; x < 1 + SPACING * ACROSS; x++) {
        for (y = 1; y < 1 + SPACING * ROWS + SPACING; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    for (k = 0; k < ARRANGEMENTS; k++) {
        int sides[8], mx, my;
        uint8_t tile;
        placeOf(k, &mx, &my);
        sidesOf(k, sides);
        for (i = 0; i < 8; i++) {
            om->tile[mx + kAt[i][0]][my + kAt[i][1]] = kSide[sides[i]].tile;
        }
        tile = roadTileOf(sides);
        if (seen != NULL) seen[tile] = true;
        if (otherKind) {
            tile = scene3dGroundKindOfTile(tile) == SCENE3D_GROUND_BRIDGE
                       ? ROAD_SOLID
                       : ROAD_WATER11;
        }
        om->tile[mx][my] = tile;
        om->flags[mx][my] |= OVERVIEW_F_MINE;
    }
    return om;
}

/* What was found of each arrangement's mine. */
typedef struct MineSeen {
    uint32_t marks;   /* vertices of the mine model on the square */
    float    sum;     /* their heights added up */
    float    low;     /* the foot of the model at the square's middle,
                         worked out once they are all found */
    float    cover;   /* the highest of anything else over the square's
                         middle */
} MineSeen;

static bool isMark(const Scene3dVertex *v) {
    return v->rgba[0] == kMark[0] && v->rgba[1] == kMark[1] &&
           v->rgba[2] == kMark[2];
}

/* The arrangement whose mined square is (mx, my), or -1. */
static int arrangementAt(int mx, int my) {
    int k;
    if ((mx - 2) % SPACING != 0 || (my - 2) % SPACING != 0 || mx < 2 ||
        my < 2) {
        return -1;
    }
    k = (my - 2) / SPACING * ACROSS + (mx - 2) / SPACING;
    if ((mx - 2) / SPACING >= ACROSS || k >= ARRANGEMENTS) return -1;
    return k;
}

/* Notes the mine model's vertices in mesh m, and anything else in it over a
 * mined square's middle. */
static void lookAt(const Scene3dMesh *m, MineSeen *found) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        int k;
        if (!isMark(v)) continue;
        k = arrangementAt((int)floorf(v->pos[0]), (int)floorf(v->pos[2]));
        if (k < 0) continue;
        found[k].sum += v->pos[1];
        found[k].marks++;
    }
    for (i = 0; i + 2 < m->indexCount; i += 3) {
        const Scene3dVertex *a = &m->verts[m->indices[i]];
        const Scene3dVertex *b = &m->verts[m->indices[i + 1]];
        const Scene3dVertex *c = &m->verts[m->indices[i + 2]];
        float x0, x1, z0, z1, d, u, w, y, px, pz;
        int mx, my, k;
        if (isMark(a)) continue;
        x0 = fminf(a->pos[0], fminf(b->pos[0], c->pos[0]));
        x1 = fmaxf(a->pos[0], fmaxf(b->pos[0], c->pos[0]));
        z0 = fminf(a->pos[2], fminf(b->pos[2], c->pos[2]));
        z1 = fmaxf(a->pos[2], fmaxf(b->pos[2], c->pos[2]));
        mx = (int)floorf(x0);
        my = (int)floorf(z0);
        px = (float)mx + 0.5f;
        pz = (float)my + 0.5f;
        if (px < x0 || px > x1 || pz < z0 || pz > z1) continue;
        k = arrangementAt(mx, my);
        if (k < 0) continue;
        /* Where the middle lies in the triangle, and its height there. */
        d = (b->pos[2] - c->pos[2]) * (a->pos[0] - c->pos[0]) +
            (c->pos[0] - b->pos[0]) * (a->pos[2] - c->pos[2]);
        if (fabsf(d) < 1e-9f) continue;
        u = ((b->pos[2] - c->pos[2]) * (px - c->pos[0]) +
             (c->pos[0] - b->pos[0]) * (pz - c->pos[2])) / d;
        w = ((c->pos[2] - a->pos[2]) * (px - c->pos[0]) +
             (a->pos[0] - c->pos[0]) * (pz - c->pos[2])) / d;
        if (u < -1e-4f || w < -1e-4f || u + w > 1.0f + 1e-4f) continue;
        y = u * a->pos[1] + w * b->pos[1] + (1.0f - u - w) * c->pos[1];
        if (y > found[k].cover) found[k].cover = y;
    }
}

typedef struct BuildWay {
    bool tiles;       /* from the tile sheet */
    bool miniature;
    bool detail;
    bool surfaces;    /* a skin's images for every ground surface */
    bool ownImage;    /* the mine drawn with an image of its own */
    bool raised;      /* the map stands at RAISED height units */
} BuildWay;

#define RAISED 6

static const char *wayName(const BuildWay *w, char *buf, size_t size) {
    snprintf(buf, size, "%s%s%s%s%s%s", w->tiles ? "tiles" : "painted",
             w->miniature ? " miniature" : "", w->detail ? " detail" : "",
             w->surfaces ? " surfaces" : "", w->ownImage ? " image" : "",
             w->raised ? " raised" : "");
    return buf;
}

/* Builds every chunk with an arrangement in it and checks each mine. */
static int checkWay(const OverviewMap *om, const BuildWay *w,
                    const Scene3dAtlas *atlas, const uint8_t *heights,
                    Scene3dGroundSeen *seen, Scene3dMesh *out,
                    Scene3dGroundImages *images, MineSeen *found,
                    const char *pass) {
    char name[96];
    int cx, cy, k, i, bad = 0;
    int badOf[256];
    float ground = w->raised ? RAISED * SCENE3D_HEIGHT_STEP : 0.0f;
    int lastX, lastY;

    placeOf(ARRANGEMENTS - 1, &lastX, &lastY);
    wayName(w, name, sizeof(name));
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, w->detail);
    scene3dGroundSeenSetMiniature(seen, w->miniature);
    scene3dGroundSeenSetSurfaces(
        seen, w->surfaces ? (1u << SCENE3D_SURFACE_COUNT) - 1u : 0u);
    scene3dGroundSeenSetModels(seen, markModels, NULL);
    gMarkImage = w->ownImage ? 1u : 0u;
    for (k = 0; k < ARRANGEMENTS; k++) {
        found[k].marks = 0;
        found[k].sum = 0.0f;
        found[k].low = 0.0f;
        found[k].cover = -1000.0f;
    }
    for (cy = 0; cy <= (lastY + 1) / SCENE3D_CHUNK_SQUARES; cy++) {
        for (cx = 0; cx <= (2 + SPACING * ACROSS) / SCENE3D_CHUNK_SQUARES;
             cx++) {
            if (!scene3dGroundBuildChunkImages(
                    seen, out, w->ownImage ? images : NULL, om,
                    w->tiles ? atlas : NULL, heights, cx, cy,
                    w->tiles ? SCENE3D_GROUND_STYLE_TILES
                             : SCENE3D_GROUND_STYLE_PAINTED)) {
                UT_FAIL("%s %s: chunk %d,%d not built", pass, name, cx,
                            cy);
            }
            lookAt(out, found);
            if (w->ownImage) {
                UT_ASSERT_MSG(images->count > 0, "%s %s: no images", pass,
                              name);
                for (i = 0; i < images->count; i++) {
                    lookAt(&images->mesh[i], found);
                }
            }
        }
    }
    memset(badOf, 0, sizeof(badOf));
    for (k = 0; k < ARRANGEMENTS; k++) {
        int mx, my;
        const char *why = NULL;
        placeOf(k, &mx, &my);
        /* The box leans with the ground but stays even about the middle, so
           its vertices' mean height is half its height over its foot
           there. */
        if (found[k].marks > 0) {
            found[k].low = found[k].sum / (float)found[k].marks -
                           MARK_TOP * 0.5f;
        }
        if (found[k].marks == 0) {
            why = "no mine";
        } else if (fabsf(found[k].low - ground) > 0.01f) {
            why = "mine not on the road";
        } else if (found[k].cover > found[k].low + 0.01f) {
            why = "mine covered";
        }
        if (why != NULL) {
            if (bad < 8) {
                printf("    %s %s: square %d,%d tile %d: %s (foot %.3f, "
                       "ground %.3f, over it %.3f)\n",
                       pass, name, mx, my, om->tile[mx][my], why,
                       found[k].low, ground, found[k].cover);
            }
            bad++;
            badOf[om->tile[mx][my]]++;
        }
    }
    if (bad > 0) {
        /* How many failed with each tile. */
        printf("    %s %s: by tile:", pass, name);
        for (i = 0; i < 256; i++) {
            if (badOf[i] > 0) printf(" %d (%d)", i, badOf[i]);
        }
        printf("\n");
    }
    UT_ASSERT_MSG(bad == 0, "%s %s: %d of %d mines not shown on the road",
                  pass, name, bad, ARRANGEMENTS);
    return 0;
}

int run_scene3d_ground_road_mines(void) {
    static const BuildWay kWays[] = {
        /* tiles miniature detail surfaces ownImage raised */
        { false, false, false, false, false, false },
        { false, false, true, false, false, false },
        { false, false, true, true, true, false },
        { false, true, false, false, false, false },
        { false, true, true, false, false, true },
        { false, true, true, true, true, false },
        { true, false, false, false, false, false },
        { true, false, true, false, true, true },
    };
    bool tileSeen[256];
    OverviewMap *om = NULL;
    uint8_t *heights = NULL;
    Scene3dGroundSeen *seen = NULL;
    Scene3dGroundImages images;
    Scene3dMesh out;
    Scene3dAtlas atlas;
    MineSeen *found = NULL;
    int pass, way, t, rc = 0;

    scene3dMeshInit(&out);
    scene3dGroundImagesInit(&images);
    memset(tileSeen, 0, sizeof(tileSeen));
    seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    found = (MineSeen *)calloc(ARRANGEMENTS, sizeof(*found));
    heights = (uint8_t *)malloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
    UT_CHECK(seen != NULL && found != NULL && heights != NULL);
    memset(heights, RAISED, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);

    /* Every tile has a rect in the sheet, the road tiles among them. */
    memset(&atlas, 0, sizeof(atlas));
    for (t = 0; t < 256; t++) {
        atlas.tile[t].u0 = 0.125f;
        atlas.tile[t].v0 = 0.25f;
        atlas.tile[t].u1 = 0.1875f;
        atlas.tile[t].v1 = 0.3125f;
    }

    for (pass = 0; pass < 2; pass++) {
        const char *passName = pass == 0 ? "as shown" : "other kind";
        om = roadMineMap(pass == 1, pass == 0 ? tileSeen : NULL);
        UT_CHECK(om != NULL);
        if (pass == 0) {
            /* Every road tile the game can show is among them. */
            for (t = ROAD_HORZ; t <= ROAD_SIDE4; t++) {
                UT_CHECK_MSG(tileSeen[t], "road tile %d never shown", t);
            }
        }
        for (way = 0; way < (int)(sizeof(kWays) / sizeof(kWays[0])); way++) {
            if (checkWay(om, &kWays[way], &atlas,
                         kWays[way].raised ? heights : NULL, seen, &out,
                         &images, found, passName) != 0) {
                rc = 1;
            }
        }
        free(om);
        om = NULL;
    }

done:
    gMarkImage = 0;
    free(om);
    free(found);
    free(heights);
    free(seen);
    scene3dGroundImagesFree(&images);
    scene3dMeshFree(&out);
    return rc;
}
