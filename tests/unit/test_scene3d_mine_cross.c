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
 * A mine's yellow cross lies whole on the ground of its
 * square, whatever is round it: no part of it under the
 * ground, the water or anything else lying low over the
 * square (but trees in a forest), none of it standing
 * clear of what is under it, and its dark edge nowhere
 * through the yellow.
 * Mines on grass with river, deep sea, a moored boat,
 * road, a crater, a wall, a half building, forest, swamp,
 * rubble, a base, a pillbox or another mine beside them,
 * on one side, at one corner, along a whole side, round a
 * corner and all round, one square deep and two; and
 * mines on swamp, a crater, forest, rubble and road with
 * some of those beside them. Built painted and from a
 * tile sheet, in the plain and the miniature look, on a
 * flat map and on raised ground.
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
#include "scene3d/scene3d_types.h"

/* The cross's two colours, as scene3dModelMine and scene3dModelMineFull
 * give them (SCENE3D_PAL_MINE_CROSS and SCENE3D_PAL_MINE_CROSS_EDGE). */
static const uint8_t kCross[3] = { 255, 226, 40 };
static const uint8_t kEdge[3] = { 34, 28, 8 };

/* What lies beside a mined square. */
enum { NB_RIVER, NB_SEA, NB_BOAT, NB_ROAD, NB_CRATER, NB_WALL, NB_HALF,
       NB_FOREST, NB_SWAMP, NB_RUBBLE, NB_BASE, NB_PILL, NB_MINE, NB_KINDS };

static const uint8_t kNbTile[NB_KINDS] = {
    RIVER_SOLID, DEEP_SEA_SOLID, BOAT_0, ROAD_SOLID, CRATER, BUILDING,
    HALFBUILDING, FOREST, SWAMP, RUBBLE, BASE_NEUTRAL, PILL_EVIL_15, GRASS
};
static const char *const kNbName[NB_KINDS] = {
    "river", "deep sea", "boat", "road", "crater", "wall", "half building",
    "forest", "swamp", "rubble", "base", "pillbox", "mine"
};

/* The grounds a mine lies on. Grass meets every pattern; the rest meet
 * kShortPatterns. */
enum { ON_GRASS, ON_SWAMP, ON_CRATER, ON_FOREST, ON_RUBBLE, ON_ROAD, ON_KINDS };
static const uint8_t kOnTile[ON_KINDS] = { GRASS,  SWAMP,  CRATER,
                                           FOREST, RUBBLE, ROAD_SOLID };
static const char *const kOnName[ON_KINDS] = { "grass",  "swamp",  "crater",
                                               "forest", "rubble", "road" };

/* The squares round a mined one: north, south, east, west, then north west,
 * north east, south east, south west. */
static const int kAt[8][2] = { { 0, -1 }, { 0, 1 }, { 1, 0 }, { -1, 0 },
                               { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };

/* Which of those the other ground takes: bit i for kAt[i]. */
#define BIT(i) (1u << (i))
static const unsigned kPatterns[] = {
    BIT(2), BIT(0), BIT(1), BIT(3),                    /* one side */
    BIT(5), BIT(4), BIT(6), BIT(7),                    /* one corner */
    BIT(2) | BIT(5) | BIT(6), BIT(0) | BIT(4) | BIT(5), /* a whole side */
    BIT(1) | BIT(6) | BIT(7), BIT(3) | BIT(4) | BIT(7),
    BIT(0) | BIT(2) | BIT(5), BIT(1) | BIT(2) | BIT(6), /* round a corner */
    BIT(1) | BIT(3) | BIT(7), BIT(0) | BIT(3) | BIT(4),
    0xFFu                                               /* all round */
};
#define PATTERNS ((int)(sizeof(kPatterns) / sizeof(kPatterns[0])))
static const unsigned kShortPatterns[] = { BIT(2), BIT(6),
                                           BIT(2) | BIT(5) | BIT(6), 0xFFu };
#define SHORT_PATTERNS \
    ((int)(sizeof(kShortPatterns) / sizeof(kShortPatterns[0])))

/* One mined square and what is round it. */
typedef struct Arrangement {
    int      on;      /* ON_* */
    int      beside;  /* NB_* */
    unsigned pattern;
    bool     deep;    /* the other ground goes on a second square out */
    int      mx, my;
} Arrangement;

#define SPACING 6
#define ACROSS 40
#define MAX_ARRANGEMENTS \
    (NB_KINDS * PATTERNS * 2 + (ON_KINDS - 1) * NB_KINDS * SHORT_PATTERNS)

static Arrangement gArr[MAX_ARRANGEMENTS];
static int gCount = 0;

static void addArrangement(int on, int beside, unsigned pattern, bool deep) {
    Arrangement *a = &gArr[gCount];
    a->on = on;
    a->beside = beside;
    a->pattern = pattern;
    a->deep = deep;
    a->mx = 3 + SPACING * (gCount % ACROSS);
    a->my = 3 + SPACING * (gCount / ACROSS);
    gCount++;
}

static void listArrangements(void) {
    int on, nb, p;
    gCount = 0;
    for (nb = 0; nb < NB_KINDS; nb++) {
        for (p = 0; p < PATTERNS; p++) {
            addArrangement(ON_GRASS, nb, kPatterns[p], false);
            addArrangement(ON_GRASS, nb, kPatterns[p], true);
        }
    }
    for (on = 1; on < ON_KINDS; on++) {
        for (nb = 0; nb < NB_KINDS; nb++) {
            for (p = 0; p < SHORT_PATTERNS; p++) {
                addArrangement(on, nb, kShortPatterns[p], false);
            }
        }
    }
}

/* The map with every arrangement on it, grass round them. */
static OverviewMap *mineCrossMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int k, i, x, y, rows;

    if (om == NULL) return NULL;
    rows = (gCount + ACROSS - 1) / ACROSS;
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
    for (x = 0; x < SPACING * ACROSS + 1; x++) {
        for (y = 0; y < SPACING * rows + 1; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    for (k = 0; k < gCount; k++) {
        const Arrangement *a = &gArr[k];
        uint8_t tile = kNbTile[a->beside];
        for (i = 0; i < 8; i++) {
            int reach, r;
            if ((a->pattern & BIT(i)) == 0) continue;
            reach = a->deep ? 2 : 1;
            for (r = 1; r <= reach; r++) {
                int px = a->mx + kAt[i][0] * r, py = a->my + kAt[i][1] * r;
                om->tile[px][py] = tile;
                if (a->beside == NB_MINE) om->flags[px][py] |= OVERVIEW_F_MINE;
                if (r == 2) {
                    /* Two deep: the squares between as well. */
                    if (kAt[i][0] != 0) om->tile[px][a->my + kAt[i][1]] = tile;
                    if (kAt[i][1] != 0) om->tile[a->mx + kAt[i][0]][py] = tile;
                }
            }
        }
        om->tile[a->mx][a->my] = kOnTile[a->on];
        om->flags[a->mx][a->my] |= OVERVIEW_F_MINE;
    }
    return om;
}

/* The arrangement whose mined square is (mx, my), or -1. */
static int arrangementAt(int mx, int my) {
    int k;
    if (mx < 3 || my < 3 || (mx - 3) % SPACING != 0 ||
        (my - 3) % SPACING != 0) {
        return -1;
    }
    if ((mx - 3) / SPACING >= ACROSS) return -1;
    k = (my - 3) / SPACING * ACROSS + (mx - 3) / SPACING;
    return k < gCount ? k : -1;
}

static bool isCross(const Scene3dVertex *v) {
    return (v->rgba[0] == kCross[0] && v->rgba[1] == kCross[1] &&
            v->rgba[2] == kCross[2]) ||
           (v->rgba[0] == kEdge[0] && v->rgba[1] == kEdge[1] &&
            v->rgba[2] == kEdge[2]);
}

/* A cross vertex far enough out from the mine's middle that only the
 * ground and what lies on it can be over it or under it, not the mine. */
#define OUT_FROM_MIDDLE 0.27f
/* Anything over a cross vertex by less than this is lying on the ground
 * over it; higher up is a roof, a tree's crown or the like. */
#define LOW_COVER 0.15f
/* How far over the ground under it a cross vertex may lie: its height over
 * a level floor in the model, raised on steep ground as laySign raises
 * it. */
#define MOST_LIFT 0.05f

typedef struct CrossSeen {
    uint32_t verts;   /* cross vertices out from the middle */
    float    worstUnder; /* the most a vertex lies under what covers it */
    float    worstOver;  /* the most a vertex lies over the ground */
    float    worstEdge;  /* the most the dark edge comes up through the
                            yellow lying on it */
} CrossSeen;

/* The cross vertices out from the middle of the mined squares in a chunk.
 * Each is eight numbers: where it is, then the highest of anything that is
 * not the cross lying over it within LOW_COVER, the highest surface under
 * it, the highest of the cross in its own colour over it, where it is laid
 * on what lies over the ground as well as on the ground, whether it is the
 * dark edge (1) or the yellow (0), and the highest of the cross in the
 * other colour at that place. */
#define CROSS_NUMBERS 8
typedef struct CrossList {
    float   *pos;
    int      count, cap;
} CrossList;

static bool listAdd(CrossList *l, const float p[3], bool edge) {
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 1024;
        float *grown = (float *)realloc(
            l->pos, (size_t)cap * CROSS_NUMBERS * sizeof(float));
        if (grown == NULL) return false;
        l->pos = grown;
        l->cap = cap;
    }
    float *to = &l->pos[l->count * CROSS_NUMBERS];
    to[0] = p[0];
    to[1] = p[1];
    to[2] = p[2];
    to[3] = -1000.0f;
    to[4] = -1000.0f;
    to[5] = -1000.0f;
    to[6] = edge ? 1.0f : 0.0f;
    to[7] = -1000.0f;
    l->count++;
    return true;
}

static void collectCross(const Scene3dMesh *m, CrossList *l) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        int mx = (int)floorf(v->pos[0]), my = (int)floorf(v->pos[2]);
        float dx = v->pos[0] - ((float)mx + 0.5f);
        float dz = v->pos[2] - ((float)my + 0.5f);
        if (!isCross(v)) continue;
        if (arrangementAt(mx, my) < 0) continue;
        if (dx * dx + dz * dz < OUT_FROM_MIDDLE * OUT_FROM_MIDDLE) continue;
        listAdd(l, v->pos, v->rgba[0] == kEdge[0]);
    }
}

/* Goes through the triangles of m and notes, for each cross vertex they lie
 * over or under, the highest of those that are not the cross over it within
 * LOW_COVER and under it, and the highest of the cross over it. */
static void measure(const Scene3dMesh *m, CrossList *l) {
    uint32_t i;
    int j;
    for (i = 0; i + 2 < m->indexCount; i += 3) {
        const Scene3dVertex *a = &m->verts[m->indices[i]];
        const Scene3dVertex *b = &m->verts[m->indices[i + 1]];
        const Scene3dVertex *c = &m->verts[m->indices[i + 2]];
        float x0, x1, z0, z1, d;
        bool cross = isCross(a) && isCross(b) && isCross(c);
        bool edgeColour = cross && a->rgba[0] == kEdge[0];
        x0 = fminf(a->pos[0], fminf(b->pos[0], c->pos[0]));
        x1 = fmaxf(a->pos[0], fmaxf(b->pos[0], c->pos[0]));
        z0 = fminf(a->pos[2], fminf(b->pos[2], c->pos[2]));
        z1 = fmaxf(a->pos[2], fmaxf(b->pos[2], c->pos[2]));
        d = (b->pos[2] - c->pos[2]) * (a->pos[0] - c->pos[0]) +
            (c->pos[0] - b->pos[0]) * (a->pos[2] - c->pos[2]);
        if (fabsf(d) < 1e-9f) continue;
        for (j = 0; j < l->count; j++) {
            float *p = &l->pos[j * CROSS_NUMBERS];
            float u, w, y;
            /* A vertex on the edge of the cross is on the edge of the cross
               laid over what covers it too, so that is looked for a little
               past its edges. */
            float slack = cross ? 1e-2f : 1e-5f, edge = cross ? 1e-3f : 0.0f;
            if (p[0] < x0 - edge || p[0] > x1 + edge || p[2] < z0 - edge ||
                p[2] > z1 + edge) {
                continue;
            }
            u = ((b->pos[2] - c->pos[2]) * (p[0] - c->pos[0]) +
                 (c->pos[0] - b->pos[0]) * (p[2] - c->pos[2])) / d;
            w = ((c->pos[2] - a->pos[2]) * (p[0] - c->pos[0]) +
                 (a->pos[0] - c->pos[0]) * (p[2] - c->pos[2])) / d;
            if (u < -slack || w < -slack || u + w > 1.0f + slack) continue;
            y = u * a->pos[1] + w * b->pos[1] + (1.0f - u - w) * c->pos[1];
            if (cross) {
                bool same = edgeColour == (p[6] > 0.5f);
                if (same && y > p[1] + 1e-4f && y > p[5]) p[5] = y;
                if (!same && y > p[7]) p[7] = y;
            } else if (y >= p[1]) {
                if (y < p[1] + LOW_COVER && y > p[3]) p[3] = y;
            } else if (y > p[4]) {
                p[4] = y;
            }
        }
    }
}

typedef struct BuildWay {
    bool tiles;     /* from the tile sheet */
    bool miniature;
    bool raised;    /* the map stands at RAISED height units */
} BuildWay;

#define RAISED 6

/* The models as the game's view builds them: the miniature look's fuller
 * ones in it. */
static bool gFullModels = false;

static bool viewModels(void *ctx, Scene3dMesh *out, int kind, int param,
                       const uint8_t colour[4], unsigned *image) {
    (void)ctx;
    if (image != NULL) *image = 0;
    if (kind < 0 || kind >= (int)SCENE3D_MODEL_COUNT) return false;
    return scene3dModelBuild(
        out, (Scene3dModelKind)kind,
        scene3dModelFullParam((Scene3dModelKind)kind, param, gFullModels),
        colour);
}

static int checkWay(const OverviewMap *om, const BuildWay *w,
                    const Scene3dAtlas *atlas, const uint8_t *heights,
                    Scene3dGroundSeen *seen, Scene3dMesh *out,
                    CrossSeen *found) {
    char name[64];
    CrossList list;
    int cx, cy, k, j, bad = 0, rows = (gCount + ACROSS - 1) / ACROSS;

    snprintf(name, sizeof(name), "%s%s%s", w->tiles ? "tiles" : "painted",
             w->miniature ? " miniature" : "", w->raised ? " raised" : "");
    memset(&list, 0, sizeof(list));
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    scene3dGroundSeenSetMiniature(seen, w->miniature);
    scene3dGroundSeenSetSurfaces(seen, 0u);
    gFullModels = w->miniature && !w->tiles;
    scene3dGroundSeenSetModels(seen, viewModels, NULL);
    for (k = 0; k < gCount; k++) {
        found[k].verts = 0;
        found[k].worstUnder = 0.0f;
        found[k].worstOver = 0.0f;
        found[k].worstEdge = 0.0f;
    }
    for (cy = 0; cy <= (SPACING * rows) / SCENE3D_CHUNK_SQUARES; cy++) {
        for (cx = 0; cx <= (SPACING * ACROSS) / SCENE3D_CHUNK_SQUARES; cx++) {
            if (!scene3dGroundBuildChunkImages(
                    seen, out, NULL, om, w->tiles ? atlas : NULL, heights, cx,
                    cy,
                    w->tiles ? SCENE3D_GROUND_STYLE_TILES
                             : SCENE3D_GROUND_STYLE_PAINTED)) {
                UT_FAIL("%s: chunk %d,%d not built", name, cx, cy);
            }
            list.count = 0;
            collectCross(out, &list);
            measure(out, &list);
            for (j = 0; j < list.count; j++) {
                const float *p = &list.pos[j * CROSS_NUMBERS];
                int a = arrangementAt((int)floorf(p[0]), (int)floorf(p[2]));
                /* Where the cross is laid twice, on the ground and on what
                   lies over it, only the copy on top is seen. Trees stand
                   where they stand in a forest, as a tank would, and are not
                   counted. */
                float under = p[3] > -999.0f ? p[3] - p[1] : 0.0f;
                float over = p[4] > -999.0f ? p[1] - p[4] : 1000.0f;
                if (a < 0) continue;
                /* Under a copy of itself laid over what covers it, it is
                   not seen. Seen, the dark edge must lie under the top of
                   the yellow lying on it, and the yellow over the top of
                   the edge under it. */
                if (p[5] > -999.0f) continue;
                if (p[7] > -999.0f) {
                    float through = p[6] > 0.5f ? p[1] - p[7] : p[7] - p[1];
                    if (through > found[a].worstEdge) {
                        found[a].worstEdge = through;
                    }
                }
                if (gArr[a].on == ON_FOREST) under = 0.0f;
                found[a].verts++;
                if (under > found[a].worstUnder) found[a].worstUnder = under;
                if (over > found[a].worstOver) found[a].worstOver = over;
            }
        }
    }
    free(list.pos);
    for (k = 0; k < gCount; k++) {
        const Arrangement *a = &gArr[k];
        const char *why = NULL;
        if (found[k].verts == 0) {
            why = "no cross";
        } else if (found[k].worstUnder > 0.0f) {
            why = "cross under the ground";
        } else if (found[k].worstEdge > 1e-4f) {
            why = "edge through the yellow";
        } else if (found[k].worstOver > MOST_LIFT) {
            why = "cross off the ground";
        }
        if (why != NULL) {
            if (bad < 12) {
                printf("    %s: mine on %s at %d,%d, %s%s at 0x%02x: %s "
                       "(under by %.3f, over by %.3f, edge %.4f)\n",
                       name, kOnName[a->on], a->mx, a->my, kNbName[a->beside],
                       a->deep ? " two deep" : "", a->pattern, why,
                       found[k].worstUnder, found[k].worstOver,
                       found[k].worstEdge);
            }
            bad++;
        }
    }
    UT_ASSERT_MSG(bad == 0, "%s: %d of %d mines' crosses not whole on the "
                  "ground", name, bad, gCount);
    return 0;
}

int run_scene3d_ground_mine_cross(void) {
    static const BuildWay kWays[] = {
        /* tiles miniature raised */
        { false, false, false },
        { false, true, false },
        { false, false, true },
        { false, true, true },
        { true, false, false },
        { true, false, true },
    };
    OverviewMap *om = NULL;
    uint8_t *heights = NULL;
    Scene3dGroundSeen *seen = NULL;
    Scene3dMesh out;
    Scene3dAtlas atlas;
    CrossSeen *found = NULL;
    int way, t, rc = 0;

    scene3dMeshInit(&out);
    listArrangements();
    seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    found = (CrossSeen *)calloc((size_t)gCount, sizeof(*found));
    heights = (uint8_t *)malloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
    UT_CHECK(seen != NULL && found != NULL && heights != NULL);
    memset(heights, RAISED, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
    UT_CHECK(3 + SPACING * ((gCount + ACROSS - 1) / ACROSS) < MAP_ARRAY_SIZE);

    memset(&atlas, 0, sizeof(atlas));
    for (t = 0; t < 256; t++) {
        atlas.tile[t].u0 = 0.125f;
        atlas.tile[t].v0 = 0.25f;
        atlas.tile[t].u1 = 0.1875f;
        atlas.tile[t].v1 = 0.3125f;
    }
    om = mineCrossMap();
    UT_CHECK(om != NULL);
    for (way = 0; way < (int)(sizeof(kWays) / sizeof(kWays[0])); way++) {
        if (checkWay(om, &kWays[way], &atlas,
                     kWays[way].raised ? heights : NULL, seen, &out,
                     found) != 0) {
            rc = 1;
        }
    }

done:
    if (seen != NULL) scene3dGroundSeenSetModels(seen, NULL, NULL);
    free(om);
    free(found);
    free(heights);
    free(seen);
    scene3dMeshFree(&out);
    return rc;
}
