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
 * A skin's ground cover (scene3d_pieces.h): the ways of
 * its [Scene3dCover] section, read and held to their
 * ranges; its cover pieces taken by the ground in place of
 * its own small things, never taller than ground cover may
 * stand; its ways changing how much grows and where; and
 * the built-in cover built as pieces for Scene3dExport.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_pieces.h"

/* ---- the section ---- */

static const char kCoverIni[] =
    "[Scene3d]\n"
    "ReedDensity=9\n"
    "\n"
    "[Scene3dCover]\n"
    "ReedDensity = 2.5\n"
    "reedsize=7\n"
    "StoneSpread=-1\n"
    "ReedGrounds = Swamp, grass Road\n"
    "MossGrounds=None\n"
    "LogGrounds=Swamp, Lava\n"
    "FernDensity=lots\n"
    "Daisies=3\n";

int run_skin_scene3d_cover(void) {
    SkinScene3dCover c;
    Scene3dLook look;
    const Scene3dCover *got;
    int rc = 0, k;

    skinScene3dCoverParseIni(kCoverIni, sizeof(kCoverIni) - 1, &c);
    UT_CHECK(c.kind[SCENE3D_COVER_REED].density == 2.5f);
    /* Held to its range. */
    UT_CHECK(c.kind[SCENE3D_COVER_REED].size == SCENE3D_COVER_SIZE_MAX);
    UT_CHECK(c.kind[SCENE3D_COVER_STONE].spread == SCENE3D_COVER_SPREAD_MIN);
    UT_CHECK(c.kind[SCENE3D_COVER_REED].grounds ==
             (int32_t)(SCENE3D_COVER_ON(SWAMP) | SCENE3D_COVER_ON(GRASS) |
                       SCENE3D_COVER_ON(ROAD)));
    UT_CHECK(c.kind[SCENE3D_COVER_MOSS].grounds == 0);
    /* A list with a word that is no ground, and a number that does not
       read, leave their entries absent. */
    UT_CHECK(c.kind[SCENE3D_COVER_LOG].grounds == SKIN_CHOICE_NONE);
    UT_CHECK(!SKIN_NUMBER_SET(c.kind[SCENE3D_COVER_FERN].density));
    UT_CHECK(!SKIN_NUMBER_SET(c.kind[SCENE3D_COVER_GRASS].density));
    UT_CHECK_MSG(skinScene3dCoverCount(&c) == 5, "%d set",
                 skinScene3dCoverCount(&c));
    UT_CHECK(!skinScene3dCoverApplyKey(&c, "Daisies", "3"));
    UT_CHECK(skinScene3dCoverApplyKey(&c, "TussockSpread", "x"));

    /* Into a look: the entries named, the rest built in. */
    scene3dLookBuiltIn(&look);
    UT_CHECK(scene3dLookCover(&look) == NULL);
    scene3dLookSetCover(&look, &c);
    got = scene3dLookCover(&look);
    UT_CHECK(got != NULL);
    UT_CHECK(got->kind[SCENE3D_COVER_REED].density == 2.5f);
    UT_CHECK(got->kind[SCENE3D_COVER_GRASS].density == 1.0f);
    UT_CHECK(got->kind[SCENE3D_COVER_MOSS].grounds == 0u);
    UT_CHECK(got->kind[SCENE3D_COVER_LOG].grounds ==
             scene3dCoverGroundsBuiltIn(SCENE3D_COVER_LOG));

    /* A section that names only the built-in values changes nothing. */
    skinScene3dCoverClear(&c);
    for (k = 0; k < SCENE3D_COVERS; k++) {
        c.kind[k].density = 1.0f;
        c.kind[k].grounds = (int32_t)scene3dCoverGroundsBuiltIn(k);
    }
    scene3dLookSetCover(&look, &c);
    UT_CHECK(scene3dLookCover(&look) == NULL);
    UT_CHECK(scene3dLookIsBuiltIn(&look));
    UT_CHECK(scene3dCoverIsBuiltIn(&kScene3dCoverBuiltIn));

done:
    return rc;
}

/* ---- the ground taking cover pieces ---- */

#define CCX 2
#define CCY 3
#define CX0 (CCX * SCENE3D_CHUNK_SQUARES)
#define CY0 (CCY * SCENE3D_CHUNK_SQUARES)

/* A chunk of live ground all of one tile. */
static OverviewMap *coverMap(uint8_t tile) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = CX0; x < CX0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = CY0; y < CY0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = tile;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    return om;
}

/* What the fake model builder gives for any cover piece: a thin upright
 * blade in its own colour (kCoverMark), `tall` high, the same read for its
 * shades so that it keeps that colour. */
static const uint8_t kCoverMark[4] = { 3, 5, 7, 255 };

typedef struct CoverModels {
    float tall;
    int   pieces; /* cover pieces asked for */
} CoverModels;

static bool coverModelFn(void *ctx, Scene3dMesh *out, int kind, int param,
                         const uint8_t colour[4], unsigned *image) {
    CoverModels *cm = (CoverModels *)ctx;
    int piece = param / SCENE3D_PIECE_VARIANTS;
    bool isRef = kind == SCENE3D_GLTF_PIECE_REF;
    const float pos[3][3] = { { -0.03f, 0.0f, 0.0f }, { 0.03f, 0.0f, 0.0f },
                              { 0.0f, cm->tall, 0.0f } };
    uint32_t i;
    (void)colour;
    if (image != NULL) *image = 0;
    if ((kind != SCENE3D_GLTF_PIECE && !isRef) || !scene3dPieceIsCover(piece)) {
        return false;
    }
    cm->pieces++;
    if (!scene3dMeshReserve(out, 3, 3)) return false;
    for (i = 0; i < 3; i++) {
        Scene3dVertex *v = &out->verts[out->vertCount];
        memset(v, 0, sizeof(*v));
        memcpy(v->pos, pos[i], sizeof(v->pos));
        v->normal[2] = -1.0f;
        memcpy(v->rgba, kCoverMark, 4);
        v->uv[0] = isRef ? 0.0f : SCENE3D_UV_NONE;
        v->uv[1] = isRef ? 0.0f : SCENE3D_UV_NONE;
        v->tag[0] = isRef ? SCENE3D_TAG_NONE : SCENE3D_MATERIAL_TUFT;
        out->indices[out->indexCount++] = out->vertCount++;
    }
    return true;
}

static bool coverSame(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(Scene3dVertex) * a->vertCount) ==
               0 &&
           memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) ==
               0;
}

/* The vertices in the cover's material, and those of them in the mark. */
static void coverCounts(const Scene3dMesh *m, uint32_t *tufts,
                        uint32_t *marked) {
    uint32_t i;
    *tufts = *marked = 0;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        if (!SCENE3D_VERTEX_NAMED(v) ||
            SCENE3D_VERTEX_MATERIAL(v->tag[0]) != SCENE3D_MATERIAL_TUFT) {
            continue;
        }
        (*tufts)++;
        if (memcmp(v->rgba, kCoverMark, 3) == 0) (*marked)++;
    }
}

static bool buildCover(Scene3dGroundSeen *seen, Scene3dMesh *out,
                       const OverviewMap *om) {
    return scene3dGroundBuildChunkIn(seen, out, om, NULL, NULL, CCX, CCY,
                                     SCENE3D_GROUND_STYLE_PAINTED);
}

/* In each look: a swamp built exactly as before with the built-in ways given
 * and with every cover piece given but none built; the reeds taken from a
 * skin's piece, in its colour, in the tuft material, and never taller than
 * SCENE3D_COVER_TALLEST however tall the piece; none with the density 0;
 * and reeds on grass only where the skin says they grow there. */
int run_scene3d_ground_cover(void) {
    OverviewMap *swamp = coverMap(SWAMP), *grass = coverMap(GRASS);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh builtIn, got;
    Scene3dPieceSet set;
    Scene3dCover ways;
    CoverModels models;
    uint32_t tufts, marked, builtTufts, i;
    int rc = 0, pass;

    scene3dMeshInit(&builtIn);
    scene3dMeshInit(&got);
    UT_CHECK(swamp != NULL && grass != NULL && seen != NULL);
    memset(&models, 0, sizeof(models));
    models.tall = 0.2f;
    for (pass = 0; pass < 2; pass++) {
        bool miniature = pass == 1;
        scene3dGroundSeenReset(seen);
        scene3dGroundSeenSetDetail(seen, true);
        scene3dGroundSeenSetMiniature(seen, miniature);
        scene3dGroundSeenSetModels(seen, coverModelFn, &models);
        scene3dGroundSeenSetPieces(seen, NULL);
        scene3dGroundSeenSetCover(seen, NULL);
        UT_CHECK(buildCover(seen, &builtIn, swamp));
        coverCounts(&builtIn, &builtTufts, &marked);
        UT_CHECK_MSG(builtTufts > 0 && marked == 0, "pass %d", pass);

        /* The built-in ways given are none given. */
        scene3dCoverBuiltIn(&ways);
        UT_CHECK(!scene3dGroundSeenSetCover(seen, &ways));
        UT_CHECK(buildCover(seen, &got, swamp));
        UT_CHECK_MSG(coverSame(&got, &builtIn), "pass %d", pass);

        /* The reed given: taken in its place, in the piece's colour. */
        memset(&set, 0, sizeof(set));
        set.variants[SCENE3D_COVER_PIECE(SCENE3D_COVER_REED)] = 1;
        UT_CHECK(scene3dGroundSeenSetPieces(seen, &set));
        models.pieces = 0;
        UT_CHECK(buildCover(seen, &got, swamp));
        coverCounts(&got, &tufts, &marked);
        UT_CHECK_MSG(marked > 0 && models.pieces > 0, "pass %d: %u marked",
                     pass, marked);
        /* Read once for the build, and its shades once. */
        UT_CHECK_MSG(models.pieces == 2, "pass %d: %d reads", pass,
                     models.pieces);
        for (i = 0; i < got.vertCount; i++) {
            const Scene3dVertex *v = &got.verts[i];
            if (memcmp(v->rgba, kCoverMark, 3) != 0) continue;
            UT_CHECK(v->pos[0] >= (float)CX0 - 0.5f &&
                     v->pos[0] <= (float)(CX0 + SCENE3D_CHUNK_SQUARES) + 0.5f);
            UT_CHECK(v->pos[1] <= SCENE3D_COVER_TALLEST + 1e-4f);
        }

        /* A piece far too tall is drawn no taller than cover may stand. */
        models.tall = 0.9f;
        scene3dGroundSeenSetPieces(seen, NULL);
        scene3dGroundSeenSetPieces(seen, &set);
        UT_CHECK(buildCover(seen, &got, swamp));
        coverCounts(&got, &tufts, &marked);
        UT_CHECK(marked > 0);
        for (i = 0; i < got.vertCount; i++) {
            const Scene3dVertex *v = &got.verts[i];
            if (memcmp(v->rgba, kCoverMark, 3) != 0) continue;
            UT_CHECK_MSG(v->pos[1] <= SCENE3D_COVER_TALLEST + 1e-4f, "%f",
                         v->pos[1]);
        }
        models.tall = 0.2f;

        /* Nothing grows in the swamp with its kinds' density 0. */
        scene3dCoverBuiltIn(&ways);
        ways.kind[SCENE3D_COVER_REED].density = 0.0f;
        ways.kind[SCENE3D_COVER_TUSSOCK].density = 0.0f;
        ways.kind[SCENE3D_COVER_LOG].density = 0.0f;
        UT_CHECK(scene3dGroundSeenSetCover(seen, &ways));
        UT_CHECK(buildCover(seen, &got, swamp));
        coverCounts(&got, &tufts, &marked);
        UT_CHECK_MSG(tufts == 0, "pass %d: %u", pass, tufts);

        /* Twice the reeds: more of them. */
        scene3dCoverBuiltIn(&ways);
        ways.kind[SCENE3D_COVER_REED].density = 2.0f;
        scene3dGroundSeenSetCover(seen, &ways);
        UT_CHECK(buildCover(seen, &got, swamp));
        {
            uint32_t twice;
            coverCounts(&got, &tufts, &twice);
            scene3dGroundSeenSetCover(seen, NULL);
            UT_CHECK(buildCover(seen, &got, swamp));
            coverCounts(&got, &tufts, &marked);
            UT_CHECK_MSG(twice > marked + marked / 2, "pass %d: %u and %u", pass,
                         twice, marked);
        }

        /* Reeds on grass only where the skin says. */
        UT_CHECK(buildCover(seen, &got, grass));
        coverCounts(&got, &tufts, &marked);
        UT_CHECK(marked == 0);
        scene3dCoverBuiltIn(&ways);
        ways.kind[SCENE3D_COVER_REED].grounds |= SCENE3D_COVER_ON(GRASS);
        UT_CHECK(scene3dGroundSeenSetCover(seen, &ways));
        UT_CHECK(buildCover(seen, &got, grass));
        coverCounts(&got, &tufts, &marked);
        UT_CHECK_MSG(marked > 0, "pass %d", pass);
        /* And where it has no piece, the built-in reeds stand there. */
        scene3dGroundSeenSetPieces(seen, NULL);
        UT_CHECK(buildCover(seen, &builtIn, grass));
        scene3dGroundSeenSetCover(seen, NULL);
        UT_CHECK(buildCover(seen, &got, grass));
        UT_CHECK(builtIn.vertCount > got.vertCount);
    }

done:
    scene3dMeshFree(&builtIn);
    scene3dMeshFree(&got);
    free(seen);
    free(swamp);
    free(grass);
    return rc;
}

/* ---- the built-in cover as pieces ---- */

/* Every kind built as a piece, in every colour given, lies inside what a
 * cover piece may be, sways only where the 3D view's own does, and builds
 * alike from one call to the next. */
int run_scene3d_cover_capture(void) {
    Scene3dMesh a, b;
    uint8_t colours[3][3];
    int rc = 0, kind, v;

    scene3dMeshInit(&a);
    scene3dMeshInit(&b);
    for (kind = 0; kind < SCENE3D_COVERS; kind++) {
        scene3dGroundCoverColours(kind, colours);
        for (v = 0; v < 3; v++) {
            const char *why = NULL;
            uint32_t i, sways = 0;
            UT_CHECK_MSG(scene3dGroundCaptureCover(&a, kind, v, colours),
                         "%s", scene3dCoverWord(kind));
            UT_CHECK(a.vertCount > 0 && a.indexCount > 0);
            UT_CHECK_MSG(scene3dPieceSizeCheckOf(SCENE3D_COVER_PIECE(kind), &a,
                                                 &why),
                         "%s %d: %s", scene3dCoverWord(kind), v, why);
            for (i = 0; i < a.vertCount; i++) {
                if (SCENE3D_VERTEX_NAMED(&a.verts[i])) sways++;
            }
            if (kind == SCENE3D_COVER_STONE || kind == SCENE3D_COVER_TUSSOCK ||
                kind == SCENE3D_COVER_MOSS || kind == SCENE3D_COVER_LOG ||
                kind == SCENE3D_COVER_STICK || kind == SCENE3D_COVER_CLOD) {
                UT_CHECK_MSG(sways == 0, "%s sways", scene3dCoverWord(kind));
            } else {
                UT_CHECK_MSG(sways == a.vertCount, "%s stands still",
                             scene3dCoverWord(kind));
            }
            UT_CHECK(scene3dGroundCaptureCover(&b, kind, v, colours));
            UT_CHECK(coverSame(&a, &b));
        }
        UT_CHECK(scene3dCoverNominal(kind) > 0.0f &&
                 scene3dCoverNominal(kind) <= SCENE3D_COVER_TALLEST);
    }
    /* A kind there is none of builds nothing. */
    UT_CHECK(!scene3dGroundCaptureCover(&a, SCENE3D_COVERS, 0, colours));

done:
    scene3dMeshFree(&a);
    scene3dMeshFree(&b);
    return rc;
}

/* ---- swamps built as marsh ---- */

/* The cover's vertices whose foot square is (mx, my)'s column x, counted
 * over the rows y0..y1, and of them how many sway (U_TUFT_SWAY added). */
static void marshCount(const Scene3dMesh *m, int x, int y0, int y1,
                       uint32_t *tufts, uint32_t *sway) {
    uint32_t i;
    *tufts = *sway = 0;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        if (!SCENE3D_VERTEX_NAMED(v) ||
            SCENE3D_VERTEX_MATERIAL(v->tag[0]) != SCENE3D_MATERIAL_TUFT ||
            (int)floorf(v->pos[0]) != x || (int)floorf(v->pos[2]) < y0 ||
            (int)floorf(v->pos[2]) > y1) {
            continue;
        }
        (*tufts)++;
        if (v->tag[1] >= 7.5f) (*sway)++;
    }
}

/* In each look, swamps built as marsh: the same every time; ground with no
 * swamp exactly as before; reeds thicker in the swamp's squares beside water
 * than before and thinner inside it; and in the plain look, swaying. */
int run_scene3d_ground_marsh(void) {
    OverviewMap *om = coverMap(SWAMP), *grass = coverMap(GRASS);
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh before, marsh, again;
    int rc = 0, pass, x, y, inside0 = CX0 + 2, inside1 = CX0 + 5;
    const int edge = CX0 + 7;

    scene3dMeshInit(&before);
    scene3dMeshInit(&marsh);
    scene3dMeshInit(&again);
    UT_CHECK(om != NULL && grass != NULL && seen != NULL);
    /* Swamp on the chunk's west half, river on its east. */
    for (x = CX0 + 8; x < CX0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = CY0; y < CY0 + SCENE3D_CHUNK_SQUARES; y++) om->tile[x][y] = RIVER;
    }
    for (pass = 0; pass < 2; pass++) {
        uint32_t t0, s0, t1, s1, i0, i1, k;
        bool miniature = pass == 1;
        scene3dGroundSeenReset(seen);
        scene3dGroundSeenSetDetail(seen, true);
        scene3dGroundSeenSetMiniature(seen, miniature);
        scene3dGroundSeenSetMarsh(seen, false);
        UT_CHECK(buildCover(seen, &before, om));
        UT_CHECK(buildCover(seen, &again, grass));
        UT_CHECK(scene3dGroundSeenSetMarsh(seen, true));
        UT_CHECK(!scene3dGroundSeenSetMarsh(seen, true));
        UT_CHECK(buildCover(seen, &marsh, grass));
        UT_CHECK_MSG(coverSame(&marsh, &again), "pass %d: grass changed", pass);
        UT_CHECK(buildCover(seen, &marsh, om));
        UT_CHECK(buildCover(seen, &again, om));
        UT_CHECK_MSG(coverSame(&marsh, &again), "pass %d: not the same twice",
                     pass);
        UT_CHECK_MSG(!coverSame(&marsh, &before), "pass %d: no change", pass);

        /* Beside the river: more than before. */
        marshCount(&before, edge, CY0 + 1, CY0 + 14, &t0, &s0);
        marshCount(&marsh, edge, CY0 + 1, CY0 + 14, &t1, &s1);
        UT_CHECK_MSG(t1 > t0 + t0 / 2, "pass %d: %u by the water, %u before",
                     pass, t1, t0);
        if (!miniature) {
            UT_CHECK_MSG(s0 == 0 && s1 == t1, "pass %d: %u of %u sway", pass,
                         s1, t1);
        }
        /* Inside: fewer than before. */
        i0 = i1 = 0;
        for (k = (uint32_t)inside0; k <= (uint32_t)inside1; k++) {
            marshCount(&before, (int)k, CY0 + 2, CY0 + 13, &t0, &s0);
            marshCount(&marsh, (int)k, CY0 + 2, CY0 + 13, &t1, &s1);
            i0 += t0;
            i1 += t1;
        }
        UT_CHECK_MSG(i1 < i0 && i1 > 0, "pass %d: %u inside, %u before", pass,
                     i1, i0);
    }

done:
    scene3dMeshFree(&before);
    scene3dMeshFree(&marsh);
    scene3dMeshFree(&again);
    free(seen);
    free(om);
    free(grass);
    return rc;
}
