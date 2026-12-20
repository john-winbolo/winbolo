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
 * The flag a tank flies its player's picture on in place
 * of its pennant: the flag's model and the bare top piece
 * of the aerial it hangs from (scene3d_models.c), where it
 * is hung and how big (scene3dEntityAerialFlag in
 * scene3d_entities.c), and the picture made for it from a
 * country's flag or a bot's chip
 * (scene3dTankPictureCompose).
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette.h"

static const uint8_t kTeam[4] = { 214, 50, 40, 255 };
static const uint8_t kCloth[4] = { SCENE3D_PAL_TANK_FLAG_CLOTH, 255 };

static int about(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

/* Whether any vertex of m is in rgba. */
static int hasColour(const Scene3dMesh *m, const uint8_t rgba[4]) {
    uint32_t v;
    for (v = 0; v < m->vertCount; v++) {
        if (memcmp(m->verts[v].rgba, rgba, 3) == 0) return 1;
    }
    return 0;
}

/* The flag's model, plain and miniature: a rectangle of cloth in the
 * picture's shape hanging from its top edge at the whip, every vertex white
 * cloth that waves by how far it is from the whip and carries the picture's
 * coordinates half a pixel in from its edges. The top piece of an aerial
 * with SCENE3D_AERIAL_BARE added is the whip alone; no other piece takes
 * it. */
int run_scene3d_models_tank_flag(void) {
    const float inU = 0.5f / (float)SCENE3D_TANK_PICTURE_W;
    const float inV = 0.5f / (float)SCENE3D_TANK_PICTURE_H;
    Scene3dMesh m;
    float lo[3], hi[3];
    int full;
    scene3dMeshInit(&m);

    UT_ASSERT(SCENE3D_TANK_PICTURE_W * 3 == SCENE3D_TANK_PICTURE_H * 4);
    for (full = 0; full < 2; full++) {
        const float longest = full ? SCENE3D_AERIAL_FLAG_FULL_LONG
                                   : SCENE3D_AERIAL_FLAG_LONG;
        const float tall = longest * 0.75f;
        int param = SCENE3D_AERIAL_FLAG + (full ? SCENE3D_MODEL_FULL : 0);
        float uLo = 2.0f, uHi = -1.0f, vLo = 2.0f, vHi = -1.0f;
        uint32_t v;
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL, param, kTeam));
        UT_ASSERT(m.vertCount > 0 && m.indexCount > 0);
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        /* It streams back from the whip, as long as the look's flag and 3
         * high for every 4 long, thin across. */
        UT_ASSERT(about(lo[2], 0.0f, 1e-5f));
        UT_ASSERT(about(hi[2], longest, 1e-4f));
        UT_ASSERT(about(hi[1] - lo[1], tall, 1e-4f));
        UT_ASSERT(hi[0] - lo[0] < 0.02f);
        /* Its top edge on y = 0, or in the miniature look a little under, below
         * the tip's ball. */
        if (full) {
            UT_ASSERT(hi[1] < 0.0f && hi[1] > -0.01f);
        } else {
            UT_ASSERT(about(hi[1], 0.0f, 1e-5f));
        }
        UT_ASSERT(!hasColour(&m, kTeam));
        for (v = 0; v < m.vertCount; v++) {
            const Scene3dVertex *x = &m.verts[v];
            UT_ASSERT(memcmp(x->rgba, kCloth, 4) == 0);
            UT_ASSERT(x->tag[0] == SCENE3D_MATERIAL_CLOTH);
            UT_ASSERT(about(x->tag[1], x->pos[2] > 0.0f ? x->pos[2] : 0.0f,
                            1e-5f));
            /* u runs along it from the whip and v down it from the top. */
            UT_ASSERT(about(x->uv[0],
                            inU + (1.0f - 2.0f * inU) * x->tag[1] / longest,
                            1e-4f));
            UT_ASSERT(about(x->uv[1],
                            inV + (1.0f - 2.0f * inV) * (hi[1] - x->pos[1]) / tall,
                            1e-4f));
            if (x->uv[0] < uLo) uLo = x->uv[0];
            if (x->uv[0] > uHi) uHi = x->uv[0];
            if (x->uv[1] < vLo) vLo = x->uv[1];
            if (x->uv[1] > vHi) vHi = x->uv[1];
        }
        UT_ASSERT(about(uLo, inU, 1e-5f) && about(uHi, 1.0f - inU, 1e-5f));
        UT_ASSERT(about(vLo, inV, 1e-5f) && about(vHi, 1.0f - inV, 1e-5f));
        /* It is in strips, so that it waves along its length: its vertices
         * stand at several distances from the whip. */
        {
            int strips = 0;
            float seen = -1.0f;
            for (v = 0; v < m.vertCount; v++) {
                if (m.verts[v].tag[1] > seen + 1e-4f) {
                    seen = m.verts[v].tag[1];
                    strips++;
                }
            }
            UT_ASSERT(strips >= 3);
        }
    }
    /* The miniature flag is the smaller. */
    UT_ASSERT(SCENE3D_AERIAL_FLAG_FULL_LONG < SCENE3D_AERIAL_FLAG_LONG);

    /* The bare top piece: the whip, as tall as the top piece with its
     * pennant, in no team colour; the plain and the own aerial's, in both
     * looks. */
    for (full = 0; full < 2; full++) {
        int own;
        for (own = 0; own < 2; own++) {
            int top = SCENE3D_AERIAL_PIECES - 1 + (own ? SCENE3D_AERIAL_PIECES : 0);
            int add = full ? SCENE3D_MODEL_FULL : 0;
            float withHi[3];
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL, top + add,
                                        kTeam));
            UT_ASSERT(hasColour(&m, kTeam));
            UT_ASSERT(scene3dMeshBounds(&m, lo, withHi));
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL,
                                        top + SCENE3D_AERIAL_BARE + add, kTeam));
            UT_ASSERT(!hasColour(&m, kTeam));
            UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
            UT_ASSERT(hi[1] >= scene3dModelAerialPieceLength(own != 0) - 1e-4f);
            /* No cloth streams back from it. */
            UT_ASSERT(hi[2] < 0.05f);
            UT_ASSERT(withHi[2] > 0.05f);
        }
    }
    /* Only the top piece has a bare one, and nothing past the flag is an
     * aerial's. */
    UT_ASSERT(!scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL,
                                 SCENE3D_AERIAL_BARE, kTeam));
    UT_ASSERT(!scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL,
                                 SCENE3D_AERIAL_BARE + SCENE3D_AERIAL_PIECES,
                                 kTeam));
    UT_ASSERT(!scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL,
                                 SCENE3D_AERIAL_FLAG + 1, kTeam));
    UT_ASSERT(!scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL,
                                 SCENE3D_AERIAL_PARAMS, kTeam));
    /* Every param fits the byte a placement and a drawer's table keep it
     * in, in the miniature look too. */
    UT_ASSERT(SCENE3D_AERIAL_FLAG < SCENE3D_MODEL_FULL);
    UT_ASSERT(SCENE3D_AERIAL_BARE + SCENE3D_AERIAL_PARAMS <= SCENE3D_AERIAL_FLAG);
    scene3dMeshFree(&m);
    return 0;
}

/* Where the point (x, y, z) of a model goes under the column-major m. */
static void place(const float m[16], float x, float y, float z, float out[3]) {
    int r;
    for (r = 0; r < 3; r++) {
        out[r] = m[r] * x + m[4 + r] * y + m[8 + r] * z + m[12 + r];
    }
}

/* An aerial as scene3dEntityAerial gives one, each piece standing on the
 * last, on a tank at (x, z) facing heading. */
static void aerialOn(Scene3dAerialPiece pieces[SCENE3D_AERIAL_PIECES],
                     float x, float z, float heading, int own) {
    float m[16], up[16];
    int k;
    scene3dMatModel(m, x, SCENE3D_AERIAL_FOOT, z, heading, 1.0f);
    for (k = 0; k < SCENE3D_AERIAL_PIECES; k++) {
        pieces[k].param = (uint8_t)(k + (own ? SCENE3D_AERIAL_PIECES : 0));
        memcpy(pieces[k].rgba,
               k == SCENE3D_AERIAL_PIECES - 1 ? kTeam : kScene3dColourPlain, 4);
        memcpy(pieces[k].model, m, sizeof m);
        scene3dMatModel(up, 0.0f, scene3dModelAerialPieceLength(own != 0),
                        0.0f, 0.0f, 1.0f);
        scene3dMatMul(m, m, up);
    }
}

/* Hanging the flag: the top piece goes bare and plain, so no team colour is
 * left on the aerial; the flag hangs from where the pennant met the whip,
 * its end turned out to the tank's left whichever way the tank faces, and
 * as big as the points' flagScale says, about the corner it hangs from. */
int run_scene3d_entities_tank_flag(void) {
    Scene3dAerialPiece pieces[SCENE3D_AERIAL_PIECES], flag;
    Scene3dEntityState *es = scene3dEntityStateCreate();
    Scene3dFixedPoints points;
    float tip[3], hang[3], end[3], left[3];
    int own;
    UT_ASSERT(es != NULL);

    for (own = 0; own < 2; own++) {
        const float length = scene3dModelAerialPieceLength(own != 0);
        const float drop = length - SCENE3D_AERIAL_PENNANT_DROP;
        int lower = SCENE3D_AERIAL_PIECES - 2;
        Scene3dAerialPiece before[SCENE3D_AERIAL_PIECES];
        /* A tank facing north: its left is west, -x. */
        aerialOn(pieces, 10.5f, 20.5f, 0.0f, own);
        memcpy(before, pieces, sizeof before);
        scene3dEntityAerialFlagIn(es, pieces, &flag);
        UT_ASSERT(pieces[SCENE3D_AERIAL_PIECES - 1].param ==
                  before[SCENE3D_AERIAL_PIECES - 1].param + SCENE3D_AERIAL_BARE);
        UT_ASSERT(memcmp(pieces[SCENE3D_AERIAL_PIECES - 1].rgba,
                         kScene3dColourPlain, 4) == 0);
        UT_ASSERT(memcmp(pieces[SCENE3D_AERIAL_PIECES - 1].model,
                         before[SCENE3D_AERIAL_PIECES - 1].model,
                         sizeof flag.model) == 0);
        /* The pieces under it are as they were. */
        UT_ASSERT(memcmp(&pieces[lower], &before[lower], sizeof pieces[0]) == 0);
        UT_ASSERT(flag.param == SCENE3D_AERIAL_FLAG);
        UT_ASSERT(memcmp(flag.rgba, kScene3dColourPlain, 4) == 0);
        /* Its corner at the whip is where the pennant's was. */
        place(pieces[SCENE3D_AERIAL_PIECES - 1].model, 0.0f, drop, 0.0f, tip);
        place(flag.model, 0.0f, 0.0f, 0.0f, hang);
        UT_ASSERT(about(hang[0], tip[0], 1e-5f) && about(hang[1], tip[1], 1e-5f) &&
                  about(hang[2], tip[2], 1e-5f));
        /* Its end streams back (south, +z) and out to the left (west, -x). */
        place(flag.model, 0.0f, 0.0f, SCENE3D_AERIAL_FLAG_LONG, end);
        UT_ASSERT(end[2] > hang[2] + 0.5f * SCENE3D_AERIAL_FLAG_LONG);
        UT_ASSERT(end[0] < hang[0] - 0.25f * SCENE3D_AERIAL_FLAG_LONG);
        UT_ASSERT(about(end[1], hang[1], 1e-5f));
        UT_ASSERT(about(sqrtf((end[0] - hang[0]) * (end[0] - hang[0]) +
                              (end[2] - hang[2]) * (end[2] - hang[2])),
                        SCENE3D_AERIAL_FLAG_LONG, 1e-4f));
        UT_ASSERT(about(atan2f(hang[0] - end[0], end[2] - hang[2]),
                        SCENE3D_AERIAL_FLAG_TURN, 1e-4f));
    }

    /* Facing east, its left is north (-z): the end goes west and north. */
    aerialOn(pieces, 10.5f, 20.5f, 1.5707963f, 0);
    scene3dEntityAerialFlagIn(es, pieces, &flag);
    place(flag.model, 0.0f, 0.0f, 0.0f, hang);
    place(flag.model, 0.0f, 0.0f, 1.0f, left);
    UT_ASSERT(left[0] < hang[0] - 0.5f && left[2] < hang[2] - 0.3f);

    /* Twice the size where the points say so, about the corner it hangs
     * from; nothing, or less than nothing, is its own size. */
    scene3dFixedPointsBuiltIn(&points);
    UT_ASSERT(points.flagScale == 1.0f);
    points.flagScale = 2.0f;
    scene3dEntitiesSetPointsIn(es, &points);
    aerialOn(pieces, 10.5f, 20.5f, 0.0f, 0);
    scene3dEntityAerialFlagIn(es, pieces, &flag);
    place(flag.model, 0.0f, 0.0f, 0.0f, hang);
    place(flag.model, 0.0f, -1.0f, 0.0f, end);
    UT_ASSERT(about(hang[1] - end[1], 2.0f, 1e-4f));
    UT_ASSERT(about(hang[1], SCENE3D_AERIAL_FOOT +
                                 3.0f * scene3dModelAerialPieceLength(false) -
                                 SCENE3D_AERIAL_PENNANT_DROP,
                    1e-4f));
    points.flagScale = 0.0f;
    scene3dEntitiesSetPointsIn(es, &points);
    aerialOn(pieces, 10.5f, 20.5f, 0.0f, 0);
    scene3dEntityAerialFlagIn(es, pieces, &flag);
    place(flag.model, 0.0f, 0.0f, 0.0f, hang);
    place(flag.model, 0.0f, -1.0f, 0.0f, end);
    UT_ASSERT(about(hang[1] - end[1], 1.0f, 1e-4f));

    /* Hanging it twice changes nothing more: the top piece is bare once. */
    {
        uint8_t was = pieces[SCENE3D_AERIAL_PIECES - 1].param;
        scene3dEntityAerialFlagIn(es, pieces, &flag);
        UT_ASSERT(pieces[SCENE3D_AERIAL_PIECES - 1].param == was);
    }
    scene3dEntityStateDestroy(es);
    return 0;
}

/* The picture: a country's flag, the picture's shape, fills it; a bot's
 * square chip lies in the middle with the backing either side; see-through
 * parts show the backing and every pixel is solid. */
int run_scene3d_models_tank_picture(void) {
    enum { W = SCENE3D_TANK_PICTURE_W, H = SCENE3D_TANK_PICTURE_H };
    static const uint8_t backing[3] = { SCENE3D_PAL_TANK_FLAG_BACKING };
    uint8_t *out = malloc((size_t)W * H * 4);
    uint8_t *flag = malloc(40 * 30 * 4);
    uint8_t chip[16 * 16 * 4];
    int x, y;
    UT_ASSERT(out != NULL && flag != NULL);

    /* A 40 by 30 flag: its left half blue, its right half red, solid. */
    for (y = 0; y < 30; y++) {
        for (x = 0; x < 40; x++) {
            uint8_t *p = flag + (y * 40 + x) * 4;
            p[0] = x < 20 ? 0 : 200;
            p[1] = 0;
            p[2] = x < 20 ? 200 : 0;
            p[3] = 255;
        }
    }
    UT_ASSERT(scene3dTankPictureCompose(flag, 40, 30, 40 * 4, backing, out));
    /* Its corners are the flag's own colours: nothing of the backing. */
    UT_ASSERT(out[0] == 0 && out[2] == 200 && out[3] == 255);
    UT_ASSERT(out[((H - 1) * W + W - 1) * 4] == 200 &&
              out[((H - 1) * W + W - 1) * 4 + 2] == 0);
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            UT_ASSERT(out[(y * W + x) * 4 + 3] == 255);
            UT_ASSERT(out[(y * W + x) * 4 + 1] == 0);
        }
    }
    /* A row given its pitch with room to spare reads the same. */
    {
        uint8_t *wide = calloc(30, 48 * 4);
        uint8_t *again = malloc((size_t)W * H * 4);
        UT_ASSERT(wide != NULL && again != NULL);
        for (y = 0; y < 30; y++) memcpy(wide + y * 48 * 4, flag + y * 40 * 4, 40 * 4);
        UT_ASSERT(scene3dTankPictureCompose(wide, 40, 30, 48 * 4, backing, again));
        UT_ASSERT(memcmp(again, out, (size_t)W * H * 4) == 0);
        free(wide);
        free(again);
    }

    /* A square chip, see-through round a solid black middle. */
    memset(chip, 0, sizeof chip);
    for (y = 4; y < 12; y++) {
        for (x = 4; x < 12; x++) {
            chip[(y * 16 + x) * 4 + 3] = 255;
        }
    }
    UT_ASSERT(scene3dTankPictureCompose(chip, 16, 16, 16 * 4, backing, out));
    /* The backing either side of it and where it is see-through ... */
    for (y = 0; y < H; y++) {
        UT_ASSERT(memcmp(out + (y * W) * 4, backing, 3) == 0);
        UT_ASSERT(memcmp(out + (y * W + W - 1) * 4, backing, 3) == 0);
    }
    UT_ASSERT(memcmp(out + (2 * W + W / 2) * 4, backing, 3) == 0);
    /* ... and its middle black, as tall as the picture. */
    UT_ASSERT(out[(H / 2 * W + W / 2) * 4] == 0 &&
              out[(H / 2 * W + W / 2) * 4 + 1] == 0 &&
              out[(H / 2 * W + W / 2) * 4 + 2] == 0);
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            UT_ASSERT(out[(y * W + x) * 4 + 3] == 255);
        }
    }

    /* Nothing to make it from. */
    memset(out, 7, (size_t)W * H * 4);
    UT_ASSERT(!scene3dTankPictureCompose(NULL, 16, 16, 64, backing, out));
    UT_ASSERT(!scene3dTankPictureCompose(chip, 0, 16, 64, backing, out));
    UT_ASSERT(!scene3dTankPictureCompose(chip, 16, 16, 8, backing, out));
    UT_ASSERT(out[0] == 7 && out[(size_t)W * H * 4 - 1] == 7);
    free(out);
    free(flag);
    return 0;
}
