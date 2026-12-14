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
 * The 3D view's entity placements (scene3d_entities.c),
 * from hand-made tank, builder and shell lists.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"

#define PI_F 3.14159265359f

int run_scene3d_entities_heading(void) {
    int frame;

    /* A 0..255 angle is a turn clockwise from north. */
    UT_ASSERT(scene3dEntityHeadingFromAngle(BRADIANS_NORTH) == 0.0f);
    UT_ASSERT(fabsf(scene3dEntityHeadingFromAngle(BRADIANS_EAST) -
                    PI_F * 0.5f) < 1e-6f);
    UT_ASSERT(fabsf(scene3dEntityHeadingFromAngle(BRADIANS_SOUTH) - PI_F) <
              1e-6f);
    UT_ASSERT(fabsf(scene3dEntityHeadingFromAngle(BRADIANS_WEST) -
                    PI_F * 1.5f) < 1e-6f);

    /* A model is built facing north (-Z). Placed at each compass heading
     * it faces the way the 2D sprite of that heading does: north up the
     * map (-Z), east to +X, south to +Z, west to -X. */
    {
        static const struct { BYTE angle; float x, z; } kFacing[] = {
            { BRADIANS_NORTH, 0.0f, -1.0f }, { BRADIANS_EAST, 1.0f, 0.0f },
            { BRADIANS_SOUTH, 0.0f, 1.0f },  { BRADIANS_WEST, -1.0f, 0.0f },
            { BRADIANS_NEAST, 0.70711f, -0.70711f },
            { BRADIANS_SWEST, -0.70711f, 0.70711f }
        };
        size_t i;
        for (i = 0; i < sizeof(kFacing) / sizeof(kFacing[0]); i++) {
            float m[16], v[4];
            scene3dMatModel(m, 0.0f, 0.0f, 0.0f,
                            scene3dEntityHeadingFromAngle(kFacing[i].angle),
                            1.0f);
            scene3dMatTransform(v, m, 0.0f, 0.0f, -1.0f, 0.0f);
            UT_ASSERT_MSG(fabsf(v[0] - kFacing[i].x) < 1e-4f &&
                          fabsf(v[2] - kFacing[i].z) < 1e-4f,
                          "angle %d faces (%f, %f)", (int)kFacing[i].angle,
                          (double)v[0], (double)v[2]);
        }
    }

    /* The mesh helper that places a model agrees with the model matrix. */
    {
        Scene3dMesh one, viaAppend, viaMatrix;
        float lo[3] = { -0.1f, 0.0f, -0.4f }, hi[3] = { 0.2f, 0.3f, 0.1f };
        float m[16];
        uint32_t i;
        scene3dMeshInit(&one);
        scene3dMeshInit(&viaAppend);
        scene3dMeshInit(&viaMatrix);
        UT_ASSERT(scene3dMeshAddBox(&one, lo, hi, NULL, SCENE3D_FACE_ALL));
        UT_ASSERT(scene3dMeshAppendAt(&viaAppend, &one, 5.0f, 1.0f, 9.0f, 2.2f,
                                      1.5f, NULL));
        scene3dMatModel(m, 5.0f, 1.0f, 9.0f, 2.2f, 1.5f);
        UT_ASSERT(scene3dMeshAppend(&viaMatrix, &one, m, NULL));
        UT_ASSERT(viaAppend.vertCount == viaMatrix.vertCount);
        for (i = 0; i < viaAppend.vertCount; i++) {
            UT_ASSERT(fabsf(viaAppend.verts[i].pos[0] -
                            viaMatrix.verts[i].pos[0]) < 1e-5f);
            UT_ASSERT(fabsf(viaAppend.verts[i].pos[2] -
                            viaMatrix.verts[i].pos[2]) < 1e-5f);
        }
        scene3dMeshFree(&one);
        scene3dMeshFree(&viaAppend);
        scene3dMeshFree(&viaMatrix);
    }

    /* Tank frames: sixteen facings, then the same on a boat, for the
     * player's own tank, then allies, then enemies. Anything past that
     * draws nothing. */
    for (frame = 0; frame < 256; frame++) {
        int dir = -1;
        uint8_t flags = 0xFF;
        bool drawn = scene3dEntityTankFrame((uint8_t)frame, &dir, &flags);
        if (frame >= TANK_EVILBOAT_15 + 1) {
            UT_ASSERT(!drawn);
            continue;
        }
        UT_ASSERT(drawn);
        UT_ASSERT(dir == frame % 16);
        UT_ASSERT(((flags & SCENE3D_ENT_ON_BOAT) != 0) == ((frame / 16) % 2 == 1));
        UT_ASSERT(((flags & SCENE3D_ENT_SELF) != 0) == (frame < TANK_GOOD_0));
        UT_ASSERT(((flags & SCENE3D_ENT_ALLY) != 0) ==
                  (frame >= TANK_GOOD_0 && frame < TANK_EVIL_0));
        UT_ASSERT(((flags & SCENE3D_ENT_ENEMY) != 0) == (frame >= TANK_EVIL_0));
    }
    UT_ASSERT(!scene3dEntityTankFrame(TANK_TRANSPARENT, NULL, NULL));
    return 0;
}

static int entitiesEffects(void);

int run_scene3d_entities_lists(void) {
    screenTanks tanks;
    struct screenLgmObj walker, chute;
    struct screenBulletsObj shell, bang, lastBang, junk;
    screenLgm lgms;
    screenBullets bullets;
    Scene3dPlacement out[16];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    int count;

    UT_ASSERT(om != NULL && heights != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    om->tile[11][20] = FOREST_SINGLE;

    /* The three lists first, with nothing added to them. */
    scene3dEntitiesReset();
    scene3dEntitiesSetEffects(false);
    scene3dEntitiesLeanInMatrix(false);

    /* Nothing in, nothing out. */
    UT_ASSERT(scene3dEntitiesBuild(out, 16, NULL, NULL, NULL, NULL, NULL) == 0);

    /* Three tanks. The list holds each sprite's top left corner, half a
     * square before the tank's centre. */
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 4;
    /* The player's own, facing east, a quarter of a square into (30, 40). */
    tanks.pos[0].mx = 29;
    tanks.pos[0].my = 39;
    tanks.pos[0].wx = 192;
    tanks.pos[0].wy = 192;
    tanks.pos[0].angle = BRADIANS_EAST;
    tanks.pos[0].frame = TANK_SELF_4;
    tanks.pos[0].playerNum = 2;
    strcpy(tanks.pos[0].playerName, "Me");
    /* An enemy on a boat, facing just west of south, centred on the line
     * between squares 10 and 11 across and in the middle of row 20. */
    tanks.pos[1].mx = 10;
    tanks.pos[1].my = 20;
    tanks.pos[1].wx = 128;
    tanks.pos[1].wy = 0;
    tanks.pos[1].angle = 144;
    tanks.pos[1].frame = TANK_EVILBOAT_9;
    tanks.pos[1].playerNum = 7;
    strcpy(tanks.pos[1].playerName, "Them");
    /* An ally. */
    tanks.pos[2].mx = 50;
    tanks.pos[2].my = 60;
    tanks.pos[2].wx = 0;
    tanks.pos[2].wy = 64;
    tanks.pos[2].angle = 0;
    tanks.pos[2].frame = TANK_GOOD_0;
    tanks.pos[2].playerNum = 3;
    /* The player's own tank while dead: drawn as nothing. */
    tanks.pos[3].frame = TANK_TRANSPARENT;

    count = scene3dEntitiesBuild(out, 16, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(count == 3);

    UT_ASSERT(out[0].kind == SCENE3D_MODEL_TANK);
    UT_ASSERT(out[0].flags == SCENE3D_ENT_SELF);
    UT_ASSERT(out[0].playerNum == 2);
    UT_ASSERT(fabsf(out[0].pos[0] - 30.25f) < 1e-5f);
    UT_ASSERT(fabsf(out[0].pos[2] - 40.25f) < 1e-5f);
    UT_ASSERT(out[0].pos[1] == 0.0f);
    UT_ASSERT(fabsf(out[0].heading - PI_F * 0.5f) < 1e-6f);
    UT_ASSERT(strcmp(out[0].name, "Me") == 0);
    UT_ASSERT(memcmp(out[0].rgba, kScene3dColourSelf, 4) == 0);

    UT_ASSERT(out[1].kind == SCENE3D_MODEL_TANK_BOAT);
    UT_ASSERT(out[1].flags ==
              (SCENE3D_ENT_ENEMY | SCENE3D_ENT_ON_BOAT | SCENE3D_ENT_IN_TREES));
    UT_ASSERT(out[1].playerNum == 7);
    UT_ASSERT(fabsf(out[1].pos[0] - 11.0f) < 1e-5f);
    UT_ASSERT(fabsf(out[1].pos[2] - 20.5f) < 1e-5f);
    UT_ASSERT(fabsf(out[1].pos[1] - SCENE3D_RIVER_LEVEL) < 1e-6f);
    UT_ASSERT(fabsf(out[1].heading - 144.0f * 2.0f * PI_F / 256.0f) < 1e-5f);
    UT_ASSERT(strcmp(out[1].name, "Them") == 0);
    UT_ASSERT(memcmp(out[1].rgba, kScene3dColourEnemy, 4) == 0);

    UT_ASSERT(out[2].kind == SCENE3D_MODEL_TANK);
    UT_ASSERT(out[2].flags == SCENE3D_ENT_ALLY);
    UT_ASSERT(fabsf(out[2].pos[0] - 50.5f) < 1e-5f);
    UT_ASSERT(fabsf(out[2].pos[2] - 60.75f) < 1e-5f);
    UT_ASSERT(out[2].heading == 0.0f);
    UT_ASSERT(memcmp(out[2].rgba, kScene3dColourAlly, 4) == 0);

    /* Without the map the trees flag is never set. */
    count = scene3dEntitiesBuild(out, 16, &tanks, NULL, NULL, NULL, NULL);
    UT_ASSERT(count == 3 && (out[1].flags & SCENE3D_ENT_IN_TREES) == 0);

    /* Builders. On foot the list names a game pixel and the man is at its
     * middle; the parachute is a square-sized sprite from its corner. */
    memset(&walker, 0, sizeof(walker));
    memset(&chute, 0, sizeof(chute));
    walker.mx = 5;
    walker.my = 6;
    walker.wx = 32; /* game pixel 2 */
    walker.wy = 240; /* game pixel 15 */
    walker.frame = LGM1;
    walker.next = &chute;
    chute.mx = 8;
    chute.my = 9;
    chute.wx = 0;
    chute.wy = 128;
    chute.frame = LGM3;
    chute.next = NULL;
    lgms = &walker;

    count = scene3dEntitiesBuild(out, 16, NULL, &lgms, NULL, om, NULL);
    UT_ASSERT(count == 2);
    UT_ASSERT(out[0].kind == SCENE3D_MODEL_BUILDER);
    UT_ASSERT(out[0].playerNum == SCENE3D_NO_PLAYER && out[0].name[0] == '\0');
    UT_ASSERT(fabsf(out[0].pos[0] - (5.0f + 2.5f / 16.0f)) < 1e-5f);
    UT_ASSERT(fabsf(out[0].pos[2] - (6.0f + 15.5f / 16.0f)) < 1e-5f);
    UT_ASSERT(out[0].pos[1] == 0.0f);
    UT_ASSERT(out[1].kind == SCENE3D_MODEL_BUILDER_CHUTE);
    UT_ASSERT(fabsf(out[1].pos[0] - (8.5f + 0.5f / 16.0f)) < 1e-5f);
    UT_ASSERT(fabsf(out[1].pos[2] - (10.0f + 0.5f / 16.0f)) < 1e-5f);
    UT_ASSERT(out[1].pos[1] == SCENE3D_CHUTE_HEIGHT);
    /* Neither is marked as the player's own, and nothing says whose side
     * either is on. */
    UT_ASSERT(out[0].flags == 0 && out[1].flags == 0);
    /* The list marks the player's own: he alone is the player's, on foot
     * or under his parachute, and still never an ally's or an enemy's. */
    walker.own = TRUE;
    count = scene3dEntitiesBuild(out, 16, NULL, &lgms, NULL, om, NULL);
    UT_ASSERT(count == 2);
    UT_ASSERT(out[0].flags == SCENE3D_ENT_SELF && out[1].flags == 0);
    walker.own = FALSE;
    chute.own = TRUE;
    count = scene3dEntitiesBuild(out, 16, NULL, &lgms, NULL, om, NULL);
    UT_ASSERT(count == 2);
    UT_ASSERT(out[0].flags == 0 && out[1].flags == SCENE3D_ENT_SELF);
    chute.own = FALSE;

    /* More tanks and builders in view than there are clearings: the
     * player's own tank and builder keep theirs, though each comes last in
     * its list, and the other tanks take the rest in the lists' order. */
    {
        Scene3dEntityState *es = scene3dEntityStateCreate();
        screenTanks crowd;
        struct screenLgmObj men[3];
        Scene3dPlacement placed[MAX_TANKS + 3];
        float clear[SCENE3D_CLEARINGS_MAX][4];
        screenLgm many = &men[0];
        int k, ownTank = 0, ownMan = 0, others = 0;

        UT_ASSERT(es != NULL);
        memset(&crowd, 0, sizeof(crowd));
        crowd.numTanksScreen = MAX_TANKS;
        for (k = 0; k < MAX_TANKS; k++) {
            crowd.pos[k].mx = (BYTE)(100 + k);
            crowd.pos[k].my = 100;
            crowd.pos[k].frame =
                k == MAX_TANKS - 1 ? TANK_SELF_0 : TANK_EVIL_0;
            crowd.pos[k].playerNum = (BYTE)k;
        }
        memset(men, 0, sizeof(men));
        for (k = 0; k < 3; k++) {
            men[k].mx = (BYTE)(100 + k);
            men[k].my = 110;
            men[k].frame = LGM0;
            men[k].own = k == 2 ? TRUE : FALSE;
            men[k].next = k < 2 ? &men[k + 1] : NULL;
        }
        UT_ASSERT(scene3dEntitiesBuildIn(es, placed, MAX_TANKS + 3, &crowd,
                                         &many, NULL, om, NULL) >=
                  MAX_TANKS + 3);
        UT_ASSERT(scene3dEntitiesClearingsIn(es, clear,
                                             SCENE3D_CLEARINGS_MAX) ==
                  SCENE3D_CLEARINGS_MAX);
        for (k = 0; k < SCENE3D_CLEARINGS_MAX; k++) {
            if (clear[k][3] == SCENE3D_CLEARING_TANK && clear[k][0] > 115.0f &&
                clear[k][0] < 116.0f) {
                ownTank++;
            } else if (clear[k][3] == SCENE3D_CLEARING_BUILDER &&
                       clear[k][0] > 102.0f && clear[k][0] < 103.0f) {
                ownMan++;
            } else if (clear[k][3] == SCENE3D_CLEARING_TANK &&
                       clear[k][0] < (float)(100 + SCENE3D_CLEARINGS_MAX - 2)) {
                others++;
            }
        }
        UT_ASSERT(ownTank == 1 && ownMan == 1);
        UT_ASSERT(others == SCENE3D_CLEARINGS_MAX - 2);
        /* And the list says which is the player's own tank, the one the
         * trees between it and the eye are tinged over; not his builder. */
        k = scene3dEntitiesSelfClearingIn(es);
        UT_ASSERT(k >= 0 && k < SCENE3D_CLEARINGS_MAX);
        UT_ASSERT(clear[k][3] == SCENE3D_CLEARING_TANK &&
                  clear[k][0] > 115.0f && clear[k][0] < 116.0f);
        /* With no tank of the player's own, there is none, though his
         * builder still has a clearing. */
        crowd.pos[MAX_TANKS - 1].frame = TANK_EVIL_0;
        scene3dEntitiesBuildIn(es, placed, MAX_TANKS + 3, &crowd, &many, NULL,
                               om, NULL);
        UT_ASSERT(scene3dEntitiesSelfClearingIn(es) == -1);
        scene3dEntityStateDestroy(es);
        /* Nor before anything is built. */
        es = scene3dEntityStateCreate();
        UT_ASSERT(es != NULL);
        UT_ASSERT(scene3dEntitiesSelfClearingIn(es) == -1);
        scene3dEntityStateDestroy(es);
    }

    /* Shells and explosions share a list. A shell is at exactly its listed
     * point, facing a sixteenth of a turn for each frame; explosion frames
     * count down from 8, the first, to 1, the last. */
    memset(&shell, 0, sizeof(shell));
    memset(&bang, 0, sizeof(bang));
    memset(&lastBang, 0, sizeof(lastBang));
    memset(&junk, 0, sizeof(junk));
    shell.mx = 70;
    shell.my = 80;
    shell.wx = 64;
    shell.wy = 192;
    shell.frame = SHELL_DIR4; /* east */
    shell.next = &bang;
    bang.mx = 71;
    bang.my = 81;
    bang.wx = 16;
    bang.wy = 32;
    bang.frame = SHELL_EXPLOSION1;
    bang.next = &junk;
    junk.frame = 200; /* not a frame the painter draws */
    junk.next = &lastBang;
    lastBang.mx = 72;
    lastBang.my = 82;
    lastBang.frame = SHELL_EXPLOSION8;
    lastBang.next = NULL;
    bullets = &shell;

    count = scene3dEntitiesBuild(out, 16, NULL, NULL, &bullets, om, NULL);
    UT_ASSERT(count == 3);
    UT_ASSERT(out[0].kind == SCENE3D_MODEL_SHELL);
    UT_ASSERT(fabsf(out[0].pos[0] - 70.25f) < 1e-5f);
    UT_ASSERT(fabsf(out[0].pos[2] - 80.75f) < 1e-5f);
    UT_ASSERT(out[0].pos[1] == SCENE3D_SHELL_HEIGHT);
    UT_ASSERT(fabsf(out[0].heading - PI_F * 0.5f) < 1e-6f);
    UT_ASSERT(out[1].kind == SCENE3D_MODEL_EXPLOSION && out[1].param == 0);
    UT_ASSERT(fabsf(out[1].pos[0] - (71.5f + 1.0f / 16.0f)) < 1e-5f);
    UT_ASSERT(fabsf(out[1].pos[2] - (81.5f + 2.0f / 16.0f)) < 1e-5f);
    UT_ASSERT(out[1].pos[1] == SCENE3D_EXPLOSION_HEIGHT);
    UT_ASSERT(out[2].kind == SCENE3D_MODEL_EXPLOSION && out[2].param == 7);
    UT_ASSERT(out[2].param < SCENE3D_EXPLOSION_STAGES);

    /* With free steering a shell flies at any of 256 angles, and the frame
     * is only the nearest sixteenth of a turn. A shell listed with its full
     * angle faces that angle, anywhere in the frame's sixteenth (57..72 for
     * SHELL_DIR4, as utilGetDir rounds); an angle outside it is a list that
     * gave the frame alone, and the frame is used. */
    {
        static const struct { BYTE angle; BYTE facing; } kShell[] = {
            { BRADIANS_EAST + 7, BRADIANS_EAST + 7 },
            { BRADIANS_EAST - 7, BRADIANS_EAST - 7 },
            { BRADIANS_EAST + 8, BRADIANS_EAST + 8 },
            { BRADIANS_EAST - 8, BRADIANS_EAST },
            { BRADIANS_EAST + 9, BRADIANS_EAST },
            { 0, BRADIANS_EAST },
        };
        size_t i;
        for (i = 0; i < sizeof(kShell) / sizeof(kShell[0]); i++) {
            float want = scene3dEntityHeadingFromAngle(kShell[i].facing);
            shell.angle = kShell[i].angle;
            count = scene3dEntitiesBuild(out, 16, NULL, NULL, &bullets, om,
                                         NULL);
            UT_ASSERT(count == 3 && out[0].kind == SCENE3D_MODEL_SHELL);
            UT_ASSERT_MSG(fabsf(out[0].heading - want) < 1e-6f,
                          "a SHELL_DIR4 shell at angle %d faces %f, "
                          "expected %f", (int)kShell[i].angle,
                          (double)out[0].heading, (double)want);
        }
        shell.angle = 0;
    }

    /* All three lists together come out tanks, builders, shells; a short
     * array is filled and the full count still comes back. */
    count = scene3dEntitiesBuild(out, 16, &tanks, &lgms, &bullets, om, NULL);
    UT_ASSERT(count == 8);
    UT_ASSERT(out[0].kind == SCENE3D_MODEL_TANK &&
              out[3].kind == SCENE3D_MODEL_BUILDER &&
              out[5].kind == SCENE3D_MODEL_SHELL);
    memset(out, 0xEE, sizeof(out));
    count = scene3dEntitiesBuild(out, 4, &tanks, &lgms, &bullets, om, NULL);
    UT_ASSERT(count == 8);
    UT_ASSERT(out[3].kind == SCENE3D_MODEL_BUILDER);
    UT_ASSERT(out[4].kind == 0xEE);
    UT_ASSERT(scene3dEntitiesBuild(NULL, 0, &tanks, &lgms, &bullets, om,
                                   NULL) == 8);

    /* On a height field everything stands on the ground under it. */
    memset(heights, 8, (size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
    count = scene3dEntitiesBuild(out, 16, &tanks, &lgms, &bullets, om, heights);
    UT_ASSERT(count == 8);
    UT_ASSERT(out[0].pos[1] == 8.0f * SCENE3D_HEIGHT_STEP);
    UT_ASSERT(fabsf(out[1].pos[1] -
                    (8.0f * SCENE3D_HEIGHT_STEP + SCENE3D_RIVER_LEVEL)) < 1e-6f);
    UT_ASSERT(out[3].pos[1] == 8.0f * SCENE3D_HEIGHT_STEP);
    UT_ASSERT(out[5].pos[1] ==
              8.0f * SCENE3D_HEIGHT_STEP + SCENE3D_SHELL_HEIGHT);

    scene3dEntitiesSetEffects(true);
    free(heights);
    free(om);
    return entitiesEffects();
}

/* What the builder adds to the lists: leaning, and the effects. Run as the
 * second half of run_scene3d_entities_lists. */
static int entitiesEffects(void) {
    screenTanks tanks;
    struct screenBulletsObj shell, bang;
    screenBullets bullets;
    Scene3dPlacement out[32];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    int count, i, x, y;

    UT_ASSERT(om != NULL && heights != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    scene3dEntitiesReset();
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesLeanInMatrix(false);
    /* Low quality has no exhaust, so a tank's dust can be counted. */
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_LOW);

    /* Ground that climbs one unit a square going east. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)x;
        }
    }
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 30;
    tanks.pos[0].my = 40;
    tanks.pos[0].angle = BRADIANS_EAST;
    tanks.pos[0].frame = TANK_SELF_4;
    tanks.pos[0].playerNum = 2;

    /* Facing up the slope the tank is nose up and level across; its param
     * names a model built leaning, since the lean is not in the matrix. */
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, heights);
    UT_ASSERT(count == 1);
    UT_ASSERT(fabsf(out[0].pitch - atanf(SCENE3D_HEIGHT_STEP)) < 1e-3f);
    UT_ASSERT(fabsf(out[0].roll) < 1e-4f);
    UT_ASSERT(out[0].param ==
              scene3dModelTankLeanParam(out[0].pitch, out[0].roll));
    UT_ASSERT(out[0].param != 0);
    UT_ASSERT(fabsf(out[0].pos[1] -
                    scene3dGroundHeightAt(heights, 30.5f, 40.5f)) < 1e-4f);
    {
        float m[16], plain[16];
        scene3dEntityModelMatrix(&out[0], m);
        scene3dMatModel(plain, out[0].pos[0], out[0].pos[1], out[0].pos[2],
                        out[0].heading, 1.0f);
        UT_ASSERT(memcmp(m, plain, sizeof(m)) == 0);
    }
    /* Facing north, the high ground is on its right: right side up. */
    tanks.pos[0].angle = 0;
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, heights);
    UT_ASSERT(fabsf(out[0].pitch) < 1e-4f);
    UT_ASSERT(fabsf(out[0].roll + atanf(SCENE3D_HEIGHT_STEP)) < 1e-3f);
    /* With the lean in the matrix the param stays 0 and the matrix lifts
     * the nose of a tank facing up the slope. */
    scene3dEntitiesLeanInMatrix(true);
    tanks.pos[0].angle = BRADIANS_EAST;
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, heights);
    UT_ASSERT(count == 1 && out[0].param == 0 && out[0].pitch > 0.1f);
    {
        float m[16], nose[4];
        scene3dEntityModelMatrix(&out[0], m);
        scene3dMatTransform(nose, m, 0.0f, 0.0f, -1.0f, 0.0f);
        UT_ASSERT(nose[0] > 0.9f && nose[1] > 0.1f);
    }
    scene3dEntitiesLeanInMatrix(false);
    /* On flat ground and on a boat nothing leans. */
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(out[0].pitch == 0.0f && out[0].roll == 0.0f && out[0].param == 0);

    /* A shell just ahead of the tank and going its way: a flash at the
     * muzzle, after the lists, marked as an effect. */
    scene3dEntitiesReset();
    memset(&shell, 0, sizeof(shell));
    shell.mx = 31;
    shell.my = 40;
    shell.wx = 0;
    shell.wy = 128;
    shell.frame = SHELL_DIR4;
    bullets = &shell;
    /* The shell must be new: the build before had none. */
    UT_ASSERT(scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL) == 1);
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(count == 3);
    UT_ASSERT(out[1].kind == SCENE3D_MODEL_SHELL && out[1].flags == 0);
    UT_ASSERT(out[2].kind == SCENE3D_MODEL_MUZZLE_FLASH);
    UT_ASSERT(out[2].flags == SCENE3D_ENT_EFFECT);
    UT_ASSERT(out[2].pos[0] > 30.9f && out[2].pos[0] < 31.1f);
    UT_ASSERT(fabsf(out[2].pos[2] - 40.5f) < 1e-4f);
    UT_ASSERT(fabsf(out[2].pos[1] - SCENE3D_TANK_MUZZLE_HEIGHT) < 1e-4f);
    UT_ASSERT(fabsf(out[2].heading - out[0].heading) < 1e-6f);
    /* A shell going the other way, or one far ahead, is somebody else's. */
    shell.frame = SHELL_DIR12;
    UT_ASSERT(scene3dEntitiesBuild(out, 32, &tanks, NULL, &bullets, om, NULL) == 2);
    shell.frame = SHELL_DIR4;
    shell.mx = 34;
    UT_ASSERT(scene3dEntitiesBuild(out, 32, &tanks, NULL, &bullets, om, NULL) == 2);

    /* A tank that moves leaves dust behind it, which rises and is gone in
     * a couple of seconds. On a road it leaves none. */
    scene3dEntitiesReset();
    UT_ASSERT(scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL) == 1);
    tanks.pos[0].wx = 128; /* half a square east */
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(count > 1);
    for (i = 1; i < count; i++) {
        UT_ASSERT(out[i].kind == SCENE3D_MODEL_PUFF);
        UT_ASSERT(out[i].flags == SCENE3D_ENT_EFFECT);
        UT_ASSERT(out[i].pos[0] < out[0].pos[0]);
        UT_ASSERT(out[i].param == 0);
    }
    {
        float before = out[1].pos[1];
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL);
        UT_ASSERT(count > 1 && out[1].pos[1] > before && out[1].param > 0);
    }
    for (i = 0; i < 20; i++) {
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL);
    }
    UT_ASSERT(count == 1);
    om->tile[31][40] = ROAD_HORZ;
    tanks.pos[0].mx = 31;
    tanks.pos[0].wx = 0;
    UT_ASSERT(scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL) == 1);

    /* A tank in a river with no boat stands in the water, not on it. */
    scene3dEntitiesReset();
    om->tile[60][60] = RIVER_SOLID;
    tanks.pos[0].mx = 60;
    tanks.pos[0].my = 60;
    tanks.pos[0].wx = 0;
    count = scene3dEntitiesBuild(out, 32, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(count >= 1 && out[0].kind == SCENE3D_MODEL_TANK);
    UT_ASSERT(fabsf(out[0].pos[1] -
                    (SCENE3D_RIVER_LEVEL - SCENE3D_WADE_DEPTH)) < 1e-6f);

    /* An explosion over water is a splash at the water's level. */
    scene3dEntitiesReset();
    om->tile[71][81] = RIVER_SOLID;
    memset(&bang, 0, sizeof(bang));
    bang.mx = 71;
    bang.my = 81;
    bang.frame = SHELL_EXPLOSION7;
    bullets = &bang;
    count = scene3dEntitiesBuild(out, 32, NULL, NULL, &bullets, om, NULL);
    UT_ASSERT(count == 1 && out[0].kind == SCENE3D_MODEL_SPLASH);
    UT_ASSERT(out[0].param == 6);
    UT_ASSERT(fabsf(out[0].pos[1] - SCENE3D_RIVER_LEVEL) < 1e-6f);
    /* One over land that is dying leaves smoke hanging, once. */
    bang.mx = 90;
    count = scene3dEntitiesBuild(out, 32, NULL, NULL, &bullets, om, NULL);
    UT_ASSERT(count == 3 && out[0].kind == SCENE3D_MODEL_EXPLOSION);
    UT_ASSERT(out[1].kind == SCENE3D_MODEL_PUFF &&
              out[2].kind == SCENE3D_MODEL_PUFF);
    UT_ASSERT(scene3dEntitiesBuild(out, 32, NULL, NULL, &bullets, om, NULL) == 3);

    /* A live pillbox with little armour left smokes; a whole one, and one
     * that is only remembered, do not. */
    scene3dEntitiesReset();
    om->tile[120][130] = PILL_EVIL_0 - 2;
    om->tile[121][130] = PILL_EVIL_15;
    om->tile[122][130] = PILL_EVIL_0 - 2;
    om->flags[120][130] = OVERVIEW_F_LIVE;
    om->flags[121][130] = OVERVIEW_F_LIVE;
    om->generation++;
    /* At low quality it gives off no smoke, as a damaged tank does not; it
     * still burns. */
    count = scene3dEntitiesBuild(out, 32, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(count == 2);
    for (i = 0; i < count; i++) {
        UT_ASSERT(out[i].kind == SCENE3D_MODEL_FLAME);
    }
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_MEDIUM);
    count = scene3dEntitiesBuild(out, 32, NULL, NULL, NULL, om, NULL);
    /* With this little armour it burns as well: two tongues of fire. */
    UT_ASSERT(count == 6);
    for (i = 0; i < count; i++) {
        UT_ASSERT(out[i].kind == (i < 4 ? SCENE3D_MODEL_PUFF
                                        : SCENE3D_MODEL_FLAME));
        UT_ASSERT(out[i].flags == SCENE3D_ENT_EFFECT);
        UT_ASSERT(out[i].pos[0] > 120.0f && out[i].pos[0] < 121.2f);
        UT_ASSERT(out[i].pos[1] > (i < 4 ? 0.25f : 0.05f));
    }
    /* A dead one is burnt out: more smoke, and no fire. */
    om->tile[120][130] = PILL_EVIL_0;
    om->generation++;
    count = scene3dEntitiesBuild(out, 32, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(count == 7);
    for (i = 0; i < count; i++) {
        UT_ASSERT(out[i].kind == SCENE3D_MODEL_PUFF);
    }
    /* And at low quality it has nothing to show at all. */
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_LOW);
    UT_ASSERT(scene3dEntitiesBuild(out, 32, NULL, NULL, NULL, om, NULL) == 0);
    om->tile[120][130] = PILL_EVIL_0 - 2;
    om->generation++;

    /* With effects off there is none of it. */
    scene3dEntitiesSetEffects(false);
    UT_ASSERT(scene3dEntitiesBuild(out, 32, NULL, NULL, NULL, om, NULL) == 0);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();

    free(heights);
    free(om);
    return 0;
}

static int countKind(const Scene3dPlacement *out, int count, int kind) {
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (out[i].kind == kind) n++;
    }
    return n;
}

/* Builds with empty lists for long enough that every square in sight has
 * been looked at often enough for a change to it to count. Returns how many
 * placements the last build made. */
static int settle(const OverviewMap *om) {
    static Scene3dPlacement out[64];
    int i, count = 0;
    for (i = 0; i < 8; i++) {
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 64, NULL, NULL, NULL, om, NULL);
    }
    return count;
}

/* What the entity builder works out from the lists and the map changing
 * between one build and the next. */
int run_scene3d_entities_motion(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    static Scene3dPlacement out[128];
    screenTanks tanks;
    struct screenBulletsObj bang;
    struct screenLgmObj man;
    screenBullets bullets;
    screenLgm lgms;
    float anim[SCENE3D_ANIM_COUNT], m[16], pos[3], age = -1.0f, left, right;
    uint32_t revision = 0, before;
    const Scene3dMesh *marks;
    int count, i, x, y;

    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    scene3dEntitiesReset();
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesLeanInMatrix(true);

    /* The motion a matrix carries comes back out and leaves it a plain
     * placing matrix. */
    scene3dMatModel(m, 1.0f, 2.0f, 3.0f, 0.5f, 1.0f);
    anim[0] = scene3dAnimTrack(-3.25f, 0.5f);
    anim[1] = 0.25f;
    anim[2] = 1.0f;
    anim[3] = 0.5f;
    scene3dMatSetAnim(m, anim);
    memset(anim, 0, sizeof(anim));
    scene3dMatTakeAnim(m, anim);
    UT_ASSERT(fabsf(anim[0] - 8.75f) < 1e-5f && anim[1] == 0.25f);
    UT_ASSERT(anim[2] == 1.0f && fabsf(anim[3] - 0.5f) < 1e-6f);
    UT_ASSERT(m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f && m[15] == 1.0f);
    UT_ASSERT(m[12] == 1.0f && m[13] == 2.0f && m[14] == 3.0f);

    /* A tank driving north: both tracks run, the same way and as far, and
     * it leaves track marks behind it on grass. */
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_SELF_0;
    tanks.pos[0].playerNum = 3;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(out[0].anim[SCENE3D_ANIM_TRACK_LEFT] == 0.0f);
    UT_ASSERT(scene3dEntitiesMarks(&revision) == NULL);
    before = revision;
    for (i = 1; i <= 20; i++) {
        tanks.pos[0].my = (BYTE)(100 - i / 8);
        tanks.pos[0].wy = (BYTE)(255 - (i % 8) * 32);
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    }
    left = out[0].anim[SCENE3D_ANIM_TRACK_LEFT];
    right = out[0].anim[SCENE3D_ANIM_TRACK_RIGHT];
    UT_ASSERT(left != 0.0f && fabsf(left - right) < 1e-4f);
    marks = scene3dEntitiesMarks(&revision);
    UT_ASSERT(marks != NULL && revision != before);
    /* Two strips to a piece, every vertex see-through and just over the
     * ground. */
    UT_ASSERT(marks->indexCount >= 12 && marks->indexCount % 12 == 0);
    for (i = 0; i < (int)marks->vertCount; i++) {
        UT_ASSERT(marks->verts[i].rgba[3] < 255);
        UT_ASSERT(marks->verts[i].pos[1] > 0.0f && marks->verts[i].pos[1] < 0.05f);
        UT_ASSERT(fabsf(marks->verts[i].pos[0] - 100.5f) < 0.35f);
    }
    /* It also smokes from its exhaust, which low quality leaves out. */
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_PUFF) > 0);
    /* Turning on the spot, the two tracks run opposite ways. */
    {
        float l0 = left, r0 = right;
        for (i = 0; i < 4; i++) {
            tanks.pos[0].angle = (BYTE)(tanks.pos[0].angle + 6);
            scene3dEntitiesAdvance(0.05f);
            scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        }
        /* The numbers wrap each link, so compare the placement's own eased
         * speeds through how its matrix carries them: both changed. */
        UT_ASSERT(out[0].anim[SCENE3D_ANIM_TRACK_LEFT] != l0 ||
                  out[0].anim[SCENE3D_ANIM_TRACK_RIGHT] != r0);
        UT_ASSERT(fabsf(out[0].anim[SCENE3D_ANIM_TRACK_LEFT] -
                        out[0].anim[SCENE3D_ANIM_TRACK_RIGHT]) > 1e-3f);
    }
    /* On a road it leaves no marks. */
    scene3dEntitiesReset();
    for (y = 0; y < MAP_ARRAY_SIZE; y++) om->tile[100][y] = ROAD_VERT;
    tanks.pos[0].angle = 0;
    for (i = 0; i <= 20; i++) {
        tanks.pos[0].my = (BYTE)(100 - i / 8);
        tanks.pos[0].wy = (BYTE)(255 - (i % 8) * 32);
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    }
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);
    for (y = 0; y < MAP_ARRAY_SIZE; y++) om->tile[100][y] = GRASS;

    /* Another player's tank that leaves the lists with no explosion by it
     * has only gone out of sight: nothing is left. */
    scene3dEntitiesReset();
    tanks.pos[0].my = 100;
    tanks.pos[0].wy = 0;
    tanks.pos[0].frame = TANK_EVIL_0;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    UT_ASSERT(!scene3dEntitiesSelfWreck(pos, &age));
    tanks.pos[0].frame = TANK_SELF_0;

    /* One that leaves beside an explosion blew up: a wreck where it stood,
     * burning, a scorch mark under it, and the camera is told to stay. */
    scene3dEntitiesReset();
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    memset(&bang, 0, sizeof(bang));
    bang.mx = 100;
    bang.my = 100;
    bang.frame = SHELL_EXPLOSION1;
    bullets = &bang;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(scene3dEntitiesTakeShake() == 1.0f);
    UT_ASSERT(scene3dEntitiesTakeShake() == 0.0f);
    tanks.pos[0].frame = 255; /* the player's own tank, dead */
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_FLAME) == 2);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_TANK) == 0);
    for (i = 0; i < count; i++) {
        if (out[i].kind != SCENE3D_MODEL_WRECK) continue;
        UT_ASSERT(out[i].flags == SCENE3D_ENT_EFFECT);
        UT_ASSERT(fabsf(out[i].pos[0] - 100.5f) < 1e-4f);
        UT_ASSERT(fabsf(out[i].pos[2] - 100.5f) < 1e-4f);
    }
    UT_ASSERT(scene3dEntitiesSelfWreck(pos, &age));
    UT_ASSERT(fabsf(pos[0] - 100.5f) < 1e-4f && age >= 0.0f && age < 0.2f);
    marks = scene3dEntitiesMarks(NULL);
    UT_ASSERT(marks != NULL && marks->indexCount == 24);
    /* The explosion is the other way round too: seen after the tank went. */
    scene3dEntitiesReset();
    tanks.pos[0].frame = TANK_EVIL_0;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    /* An enemy's wreck does not hold the camera. */
    UT_ASSERT(!scene3dEntitiesSelfWreck(pos, &age));
    /* It is gone after a few seconds. */
    for (i = 0; i < 40; i++) {
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    }
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    /* One far from where the tank was is somebody else's. */
    scene3dEntitiesReset();
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    bang.mx = 104;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);

    /* A forest square in view that becomes grass drops its trees; one that
     * was only remembered, or changes while out of view, drops none. */
    scene3dEntitiesReset();
    om->tile[50][50] = FOREST;
    om->tile[60][50] = FOREST;
    om->flags[60][50] = 0;
    om->generation++;
    count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(count == 0);
    UT_ASSERT(settle(om) == 0);
    om->tile[50][50] = GRASS;
    om->tile[60][50] = GRASS;
    om->generation++;
    scene3dEntitiesAdvance(0.2f);
    count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    {
        Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
        int trees = scene3dGroundTreesAt(50, 50, tree);
        UT_ASSERT(trees >= 2 && count == trees);
        for (i = 0; i < count; i++) {
            UT_ASSERT(out[i].kind == SCENE3D_MODEL_TREE);
            UT_ASSERT(out[i].flags == SCENE3D_ENT_EFFECT);
            UT_ASSERT(out[i].pos[0] > 50.0f && out[i].pos[0] < 51.0f);
            UT_ASSERT(out[i].param == tree[i].variant);
            UT_ASSERT(out[i].scale == tree[i].scale);
        }
        /* They start upright; soon after the first is part of the way
         * over, and then they are all gone. */
        UT_ASSERT(out[0].pitch == 0.0f);
        scene3dEntitiesAdvance(0.2f);
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        UT_ASSERT(count == trees);
        UT_ASSERT(out[0].pitch < -0.1f && out[0].pitch > -1.5f);
    }
    /* In a forest's middle a square is drawn with three crowns larger than
     * the trees at its edge, and those are what fall. */
    {
        Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
        int trees, bx, by;
        scene3dEntitiesReset();
        for (bx = 68; bx <= 72; bx++) {
            for (by = 48; by <= 52; by++) om->tile[bx][by] = FOREST;
        }
        om->generation++;
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        UT_ASSERT(settle(om) == 0);
        UT_ASSERT(scene3dGroundForestIsRoofed(om, 70, 50));
        om->tile[70][50] = GRASS;
        om->generation++;
        UT_ASSERT(!scene3dGroundForestIsRoofed(om, 70, 50));
        UT_ASSERT(scene3dGroundForestWasRoofed(om, 70, 50));
        UT_ASSERT(!scene3dGroundForestWasRoofed(om, 69, 50));
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        trees = scene3dGroundRoofTreesAt(70, 50, tree);
        UT_ASSERT(trees == 3 && count == 3);
        for (i = 0; i < count; i++) {
            UT_ASSERT(out[i].kind == SCENE3D_MODEL_TREE);
            UT_ASSERT(out[i].param == tree[i].variant);
            UT_ASSERT(out[i].scale == tree[i].scale);
            UT_ASSERT(out[i].scale > 0.78f * 1.04f);
        }
        for (bx = 68; bx <= 72; bx++) {
            for (by = 48; by <= 52; by++) om->tile[bx][by] = GRASS;
        }
        om->generation++;
        scene3dEntitiesReset();
    }
    for (i = 0; i < 12; i++) {
        scene3dEntitiesAdvance(0.2f);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    }
    UT_ASSERT(count == 0);

    /* A wall in view knocked down to rubble throws bits and dust. */
    scene3dEntitiesReset();
    om->tile[70][70] = BUILD_SINGLE;
    om->generation++;
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);
    UT_ASSERT(settle(om) == 0);
    om->tile[70][70] = RUBBLE;
    om->generation++;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_DEBRIS) == 1);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_PUFF) == 3);
    /* Grass turning to road, which a builder does, throws nothing. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(settle(om) == 0);
    om->tile[80][80] = ROAD_HORZ;
    om->generation++;
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);

    /* A builder faces the way it moves, strides as it goes and works once
     * it has stopped. */
    scene3dEntitiesReset();
    memset(&man, 0, sizeof(man));
    man.mx = 90;
    man.my = 90;
    man.frame = LGM0;
    lgms = &man;
    count = scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    UT_ASSERT(count == 1 && out[0].heading == 0.0f);
    {
        bool sawA = false, sawB = false;
        for (i = 1; i <= 12; i++) {
            man.wx = (BYTE)(i * 16); /* east, a game pixel a step */
            scene3dEntitiesAdvance(0.05f);
            scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
            sawA = sawA || out[0].param == SCENE3D_BUILDER_WALK_A;
            sawB = sawB || out[0].param == SCENE3D_BUILDER_WALK_B;
        }
        UT_ASSERT(sawA && sawB);
        UT_ASSERT(fabsf(out[0].heading - 1.5707963f) < 1e-3f);
    }
    for (i = 0; i < 12; i++) {
        man.wy = (BYTE)(i * 16 + 16); /* then south */
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    }
    UT_ASSERT(fabsf(out[0].heading - 3.1415927f) < 1e-3f);
    for (i = 0; i < 12; i++) {
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    }
    UT_ASSERT(out[0].param == SCENE3D_BUILDER_WORK_A ||
              out[0].param == SCENE3D_BUILDER_WORK_B);
    /* It still faces the way it came. */
    UT_ASSERT(fabsf(out[0].heading - 3.1415927f) < 1e-3f);

    /* An explosion in a river leaves rings on the water after it. */
    scene3dEntitiesReset();
    om->tile[110][110] = RIVER_SOLID;
    bang.mx = 110;
    bang.my = 110;
    bang.frame = SHELL_EXPLOSION1;
    count = scene3dEntitiesBuild(out, 128, NULL, NULL, &bullets, om, NULL);
    UT_ASSERT(count == 1 && out[0].kind == SCENE3D_MODEL_SPLASH);
    scene3dEntitiesAdvance(0.25f);
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    scene3dEntitiesAdvance(0.25f);
    count = scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(count == 1 && out[0].kind == SCENE3D_MODEL_RIPPLE);
    /* Water takes no scorch mark. */
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);

    /* A state of its own keeps its own memory: marks laid in one are not
     * in another or in the process's, each has its own shake to take and
     * its own setting for the lean, and a camera asks the one it is given. */
    {
        Scene3dEntityState *a = scene3dEntityStateCreate();
        Scene3dEntityState *b = scene3dEntityStateCreate();
        Scene3dGroundSeen *seen = calloc(1, sizeof(*seen));
        Scene3dCamera cam;
        uint8_t *heights = calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
        float clear[SCENE3D_CLEARINGS_MAX][4];

        UT_ASSERT(a != NULL && b != NULL && seen != NULL && heights != NULL);
        scene3dEntitiesReset();
        om->tile[110][110] = GRASS;
        memset(&tanks, 0, sizeof(tanks));
        tanks.numTanksScreen = 1;
        tanks.pos[0].mx = 100;
        tanks.pos[0].my = 100;
        tanks.pos[0].frame = TANK_SELF_0;
        tanks.pos[0].playerNum = 3;
        scene3dEntitiesBuildIn(a, out, 128, &tanks, NULL, NULL, om, NULL);
        for (i = 1; i <= 20; i++) {
            tanks.pos[0].my = (BYTE)(100 - i / 8);
            tanks.pos[0].wy = (BYTE)(255 - (i % 8) * 32);
            scene3dEntitiesAdvanceIn(a, 0.05f);
            scene3dEntitiesBuildIn(a, out, 128, &tanks, NULL, NULL, om, NULL);
        }
        UT_ASSERT(scene3dEntitiesMarksIn(a, NULL) != NULL);
        UT_ASSERT(scene3dEntitiesMarksIn(b, NULL) == NULL);
        UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);
        UT_ASSERT(scene3dEntitiesClearingsIn(a, clear, SCENE3D_CLEARINGS_MAX) == 1);
        /* A tank's clearing is where the tank stands, with the trees
         * thinned all the way out to a tank's reach. */
        UT_ASSERT(clear[0][3] == SCENE3D_CLEARING_TANK);
        UT_ASSERT(fabsf(clear[0][0] - 100.5f) < 1e-4f &&
                  fabsf(clear[0][2] - 99.0f) < 0.01f);
        UT_ASSERT(scene3dEntitiesClearingsIn(b, clear, SCENE3D_CLEARINGS_MAX) == 0);
        UT_ASSERT(scene3dEntitiesTakeBuiltIn(a) && !scene3dEntitiesTakeBuiltIn(a));
        UT_ASSERT(!scene3dEntitiesTakeBuiltIn(b) && !scene3dEntitiesTakeBuilt());
        /* The player's tank blows up in a: a's camera shakes, b's does not. */
        bang.mx = tanks.pos[0].mx;
        bang.my = tanks.pos[0].my;
        bang.frame = SHELL_EXPLOSION1;
        scene3dEntitiesAdvanceIn(a, 0.05f);
        scene3dEntitiesBuildIn(a, out, 128, &tanks, NULL, &bullets, om, NULL);
        scene3dCameraInit(&cam);
        UT_ASSERT(cam.entities == NULL);
        cam.entities = b;
        scene3dCameraUpdate(&cam, 100.5f, 0.0f, 98.0f, 0.0f, 0.0f);
        scene3dCameraUpdate(&cam, 100.5f, 0.0f, 98.0f, 0.0f, 0.02f);
        UT_ASSERT(cam.shake == 0.0f);
        cam.entities = a;
        scene3dCameraUpdate(&cam, 100.5f, 0.0f, 98.0f, 0.0f, 0.02f);
        UT_ASSERT(cam.shake > 0.0f);
        UT_ASSERT(scene3dEntitiesTakeShakeIn(a) == 0.0f);
        /* The lean is in the matrix for one and not for the other. */
        scene3dEntitiesLeanInMatrixIn(a, true);
        scene3dEntitiesLeanInMatrixIn(b, false);
        for (x = 0; x < MAP_ARRAY_SIZE; x++) {
            for (y = 0; y < MAP_ARRAY_SIZE; y++) {
                SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)x;
            }
        }
        tanks.pos[0].angle = BRADIANS_EAST;
        tanks.pos[0].mx = 30;
        scene3dEntitiesBuildIn(a, out, 128, &tanks, NULL, NULL, om, heights);
        UT_ASSERT(out[0].param == 0 && out[0].pitch > 0.05f);
        {
            /* The matrix that places it without its motion is the other
             * with the motion taken out. */
            float with[16], without[16], taken[SCENE3D_ANIM_COUNT];
            out[0].anim[SCENE3D_ANIM_RECOIL] = 0.5f;
            scene3dEntityModelMatrixIn(a, &out[0], with);
            scene3dEntityPlaceMatrixIn(a, &out[0], without);
            UT_ASSERT(with[11] == 0.5f && without[11] == 0.0f);
            UT_ASSERT(without[15] == 1.0f);
            scene3dMatTakeAnim(with, taken);
            UT_ASSERT(memcmp(with, without, sizeof(with)) == 0);
        }
        scene3dEntitiesBuildIn(b, out, 128, &tanks, NULL, NULL, om, heights);
        UT_ASSERT(out[0].param != 0);
        /* A state given its view's record of the ground stands its tanks on
         * that map: in a river there, the tank wades, whatever the process's
         * table holds. */
        scene3dGroundSeenReset(seen);
        memset(seen->tile, GRASS, sizeof(seen->tile));
        for (x = 60; x < 70; x++) {
            for (y = 60; y < 70; y++) seen->tile[x][y] = RIVER_SOLID;
        }
        UT_ASSERT(scene3dGroundHeightAtIn(seen, NULL, 80.5f, 80.5f) == 0.0f);
        UT_ASSERT(scene3dGroundHeightAtIn(seen, heights, 64.5f, 64.5f) ==
                  64.0f * SCENE3D_HEIGHT_STEP);
        /* Beside the river the bank keeps its own level in that map, where
         * with no river the ground slopes on through. */
        UT_ASSERT(fabsf(scene3dGroundHeightAtIn(seen, heights, 59.95f, 64.5f) -
                        scene3dGroundHeightAtIn(NULL, heights, 59.95f, 64.5f)) >
                  0.02f);
        scene3dEntityStateSetGround(a, seen);
        scene3dEntitiesResetIn(a);
        scene3dEntitiesResetIn(b);
        scene3dEntitiesLeanInMatrixIn(b, true);
        {
            /* A shell flies at a set height over the ground under it. */
            struct screenBulletsObj over;
            screenBullets flying = &over;
            float inA, inB;
            memset(&over, 0, sizeof(over));
            over.mx = 59;
            over.my = 64;
            over.wx = 243; /* 59.95 */
            over.wy = 128;
            over.frame = SHELL_DIR0;
            scene3dEntitiesBuildIn(a, out, 128, NULL, NULL, &flying, om, heights);
            inA = out[0].pos[1];
            scene3dEntitiesBuildIn(b, out, 128, NULL, NULL, &flying, om, heights);
            inB = out[0].pos[1];
            UT_ASSERT(fabsf(inA - inB) > 0.02f);
        }
        /* Two records of the ground, on different maps and drawn in
         * different styles, as a game and a replay in one process keep them:
         * each reads its own walls, its own heights and its own style,
         * whichever was synced or built last. */
        {
            Scene3dGroundSeen *one = malloc(sizeof(*one));
            Scene3dGroundSeen *two = malloc(sizeof(*two));
            OverviewMap *mapOne = calloc(1, sizeof(*mapOne));
            OverviewMap *mapTwo = calloc(1, sizeof(*mapTwo));
            uint8_t *bump = calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
            uint8_t *dirty = calloc(SCENE3D_CHUNK_COUNT, 1);
            Scene3dMesh mesh;
            Scene3dAtlas atlas;
            Scene3dCamera pick;
            float sx, sy, world[3], inOne, inTwo;
            int mx = -1, my = -1;

            UT_ASSERT(one != NULL && two != NULL && mapOne != NULL &&
                      mapTwo != NULL && bump != NULL && dirty != NULL);
            scene3dMeshInit(&mesh);
            memset(&atlas, 0, sizeof(atlas));
            atlas.tile[GRASS].u1 = 0.0625f;
            atlas.tile[GRASS].v1 = 0.0625f;
            atlas.tile[BUILD_SINGLE] = atlas.tile[GRASS];
            memset(mapOne->tile, GRASS, sizeof(mapOne->tile));
            memset(mapTwo->tile, GRASS, sizeof(mapTwo->tile));
            mapOne->tile[40][68] = BUILD_SINGLE;
            mapTwo->tile[41][68] = BUILD_SINGLE;
            /* One square stands four units over the rest: half a square high
             * at its middle on painted ground, and an eighth where the
             * ground is flat faces between corners shared with three level
             * neighbours. */
            SCENE3D_HEIGHT_AT(bump, 30, 30) = 4;
            scene3dGroundSeenReset(one);
            scene3dGroundSeenReset(two);
            UT_ASSERT(scene3dGroundTopsIn(one) == NULL);
            scene3dGroundSync(one, mapOne, dirty);
            UT_ASSERT(scene3dGroundTopsIn(two) == NULL);
            scene3dGroundSync(two, mapTwo, dirty);
            UT_ASSERT(scene3dGroundTopsIn(one)[40 * 256 + 68] == 8);
            UT_ASSERT(scene3dGroundTopsIn(one)[41 * 256 + 68] == 0);
            UT_ASSERT(scene3dGroundTopsIn(two)[40 * 256 + 68] == 0);
            UT_ASSERT(scene3dGroundTopsIn(two)[41 * 256 + 68] == 8);
            /* With no record named it is the one synced last, whole, and a
             * sync that finds nothing changed still makes it that one's. */
            UT_ASSERT(scene3dGroundTops()[41 * 256 + 68] == 8);
            UT_ASSERT(scene3dGroundTops()[40 * 256 + 68] == 0);
            UT_ASSERT(scene3dGroundSync(one, mapOne, dirty) == 0);
            UT_ASSERT(scene3dGroundTops()[40 * 256 + 68] == 8);
            UT_ASSERT(scene3dGroundTops()[41 * 256 + 68] == 0);
            UT_ASSERT(scene3dGroundTopsIn(NULL) == scene3dGroundTops());

            /* One is built painted and two from a tile sheet. */
            UT_ASSERT(scene3dGroundBuildChunkIn(one, &mesh, mapOne, NULL, bump,
                                                1, 1,
                                                SCENE3D_GROUND_STYLE_PAINTED));
            UT_ASSERT(scene3dGroundBuildChunkIn(two, &mesh, mapTwo, &atlas,
                                                bump, 1, 1,
                                                SCENE3D_GROUND_STYLE_TILES));
            for (i = 0; i < 2; i++) {
                inOne = scene3dGroundHeightAtIn(one, bump, 30.5f, 30.5f);
                inTwo = scene3dGroundHeightAtIn(two, bump, 30.5f, 30.5f);
                UT_ASSERT_MSG(fabsf(inOne - 0.5f) < 0.01f, "painted: %f",
                              (double)inOne);
                UT_ASSERT_MSG(fabsf(inTwo - 0.125f) < 0.01f, "tiles: %f",
                              (double)inTwo);
                /* With no record it is the style built last. */
                UT_ASSERT(fabsf(scene3dGroundHeightAt(bump, 30.5f, 30.5f) -
                                (i == 0 ? inTwo : inOne)) < 1e-5f);
                /* And the other way round: one builds last. */
                UT_ASSERT(scene3dGroundBuildChunkIn(
                    one, &mesh, mapOne, NULL, bump, 1, 1,
                    SCENE3D_GROUND_STYLE_PAINTED));
            }
            /* Asked for tiles with no sheet, a chunk is painted, and the
             * record is told so. */
            UT_ASSERT(scene3dGroundBuildChunkIn(two, &mesh, mapTwo, NULL, bump,
                                                1, 1,
                                                SCENE3D_GROUND_STYLE_TILES));
            UT_ASSERT(fabsf(scene3dGroundHeightAtIn(two, bump, 30.5f, 30.5f) -
                            0.5f) < 0.01f);
            scene3dGroundSeenSetStyle(two, SCENE3D_GROUND_STYLE_TILES);

            /* An entity state stands its tank on its own view's ground. */
            scene3dEntityStateSetGround(a, one);
            scene3dEntityStateSetGround(b, two);
            scene3dEntitiesResetIn(a);
            scene3dEntitiesResetIn(b);
            tanks.pos[0].mx = 30;
            tanks.pos[0].my = 30;
            tanks.pos[0].wx = 0;
            tanks.pos[0].wy = 0;
            scene3dEntitiesBuildIn(a, out, 128, &tanks, NULL, NULL, mapOne,
                                   bump);
            inOne = out[0].pos[1];
            scene3dEntitiesBuildIn(b, out, 128, &tanks, NULL, NULL, mapTwo,
                                   bump);
            inTwo = out[0].pos[1];
            UT_ASSERT_MSG(inOne - inTwo > 0.1f, "tank at %f and %f",
                          (double)inOne, (double)inTwo);
            scene3dEntityStateSetGround(a, NULL);
            scene3dEntityStateSetGround(b, NULL);

            /* A camera picks against its own view's walls. */
            scene3dCameraInit(&pick);
            UT_ASSERT(pick.ground == NULL);
            scene3dCameraSetViewport(&pick, 1024.0f, 768.0f);
            scene3dCameraSetSlide(&pick, 0.0f);
            pick.shakeOff = true;
            scene3dCameraUpdate(&pick, 40.5f, 0.0f, 70.5f, 0.0f, 0.0f);
            world[0] = 40.5f;
            world[1] = 0.5f;
            world[2] = 69.0f;
            UT_ASSERT(scene3dCameraWorldToScreen(&pick, world, &sx, &sy));
            pick.ground = one;
            UT_ASSERT(scene3dCameraPickGround(&pick, sx, sy, NULL, NULL, &mx,
                                              &my));
            UT_ASSERT(mx == 40 && my == 68);
            pick.ground = two;
            UT_ASSERT(scene3dCameraPickGround(&pick, sx, sy, NULL, NULL, &mx,
                                              &my));
            UT_ASSERT(mx == 40 && my < 68);

            /* Forgetting one leaves the other, and the process's copy when
             * it is the other's. */
            scene3dGroundSync(two, mapTwo, dirty);
            scene3dGroundSeenReset(one);
            UT_ASSERT(scene3dGroundTopsIn(one) == NULL);
            UT_ASSERT(scene3dGroundTopsIn(two) != NULL);
            UT_ASSERT(scene3dGroundTops() != NULL);
            UT_ASSERT(scene3dGroundTops()[41 * 256 + 68] == 8);
            scene3dGroundSeenReset(two);
            UT_ASSERT(scene3dGroundTops() == NULL);
            /* Left painted for whatever is built next with no record. */
            UT_ASSERT(scene3dGroundBuildChunk(&mesh, mapOne, NULL, NULL, 1, 1));
            scene3dMeshFree(&mesh);
            free(dirty);
            free(bump);
            free(mapTwo);
            free(mapOne);
            free(two);
            free(one);
        }
        scene3dEntityStateSetGround(a, NULL);
        scene3dEntityStateDestroy(a);
        scene3dEntityStateDestroy(b);
        scene3dEntityStateDestroy(NULL);
        free(seen);
        free(heights);
    }

    scene3dEntitiesLeanInMatrix(false);
    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* Changes in the lists and the map that look like something happening and
 * are not: each must start nothing. */
int run_scene3d_entities_false(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    static Scene3dPlacement out[128];
    screenTanks tanks;
    struct screenBulletsObj bang, shell;
    struct screenLgmObj man;
    screenBullets bullets;
    screenLgm lgms;
    float pos[3], age;
    int count, i, x, y;

    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesLeanInMatrix(true);
    memset(&tanks, 0, sizeof(tanks));
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_EVIL_0;
    tanks.pos[0].playerNum = 5;
    memset(&bang, 0, sizeof(bang));
    bang.mx = 100;
    bang.my = 100;
    bang.frame = SHELL_EXPLOSION1;
    bullets = &bang;

    /* What every case below is a spoiled copy of: an enemy in the open, in
     * plain sight, goes from the lists as an explosion goes off on it. */
#define GONE_WITH_BANG(wrecks)                                               \
    do {                                                                     \
        tanks.numTanksScreen = 1;                                            \
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);        \
        tanks.numTanksScreen = 0;                                            \
        scene3dEntitiesAdvance(0.05f);                                       \
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om,   \
                                     NULL);                                  \
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == (wrecks));   \
    } while (0)

    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    GONE_WITH_BANG(1);

    /* Beside a forest it may have driven in among the trees. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    om->tile[101][101] = FOREST;
    GONE_WITH_BANG(0);
    om->tile[101][101] = GRASS;

    /* At the edge of the ground the player is shown it may have driven out. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    om->flags[99][100] = 0;
    GONE_WITH_BANG(0);
    /* Shown but without sight of what moves there, the same. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    om->flags[99][100] = OVERVIEW_F_LIVE;
    GONE_WITH_BANG(0);
    /* Behind a wall from where the player looks, the same. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    om->flags[99][100] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT | OVERVIEW_F_HIDDEN;
    GONE_WITH_BANG(0);
    om->flags[99][100] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* A tank waiting to come back is listed at the map's far corner or its
     * origin: nothing stands there, and going there from where it was is the
     * tank leaving, not a drive across the map, so no dust and no marks. */
    {
        uint32_t before = 0, after = 0;
        static const int kAway[2] = { 255, 0 };
        int a;
        for (a = 0; a < 2; a++) {
            scene3dEntitiesReset();
            scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
            tanks.numTanksScreen = 1;
            scene3dEntitiesAdvance(0.05f);
            count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
            UT_ASSERT(countKind(out, count, SCENE3D_MODEL_TANK) == 1);
            scene3dEntitiesMarks(&before);
            tanks.pos[0].mx = (BYTE)kAway[a];
            tanks.pos[0].my = (BYTE)kAway[a];
            for (i = 0; i < 4; i++) {
                scene3dEntitiesAdvance(0.05f);
                count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om,
                                             NULL);
                UT_ASSERT(count == 0);
            }
            scene3dEntitiesMarks(&after);
            UT_ASSERT(after == before);
            tanks.pos[0].mx = 100;
            tanks.pos[0].my = 100;
        }
        /* A builder and a shell listed there are left out the same way. */
        memset(&man, 0, sizeof(man));
        man.mx = 255;
        man.my = 255;
        man.frame = LGM0;
        lgms = &man;
        memset(&shell, 0, sizeof(shell));
        shell.frame = SHELL_DIR0;
        {
            screenBullets away = &shell;
            tanks.numTanksScreen = 0;
            scene3dEntitiesReset();
            count = scene3dEntitiesBuild(out, 128, &tanks, &lgms, &away, om,
                                         NULL);
            UT_ASSERT(count == 0);
        }
        tanks.numTanksScreen = 1;
    }

    /* Builds were missed between the tank being listed and its being gone:
     * the caller said so, or the time step it gave is as long as a pause,
     * clamped or not. Whatever happened in between, nothing is made of it. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteGap();
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.25f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    /* An explosion that was already going before the pause is not new after
     * it, and neither is a shell: no wreck from a tank that leaves next. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    scene3dEntitiesNoteGap();
    scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    tanks.numTanksScreen = 1;

    /* An explosion in the very first build is not new in the second: the
     * camera does not shake for it then. */
    scene3dEntitiesReset();
    tanks.pos[0].frame = TANK_SELF_0;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    scene3dEntitiesTakeShake();
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(scene3dEntitiesTakeShake() == 0.0f);

    /* The player's own tank leaving the lists is not its death by itself:
     * while the player watches a pillbox, a base or an ally the ground round
     * their living tank may not be shown, and the tank is then in no list.
     * With nothing said about it and no explosion on its place: nothing. */
    om->tile[101][101] = FOREST;
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    for (i = 0; i < 20; i++) {
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
        UT_ASSERT(!scene3dEntitiesSelfWreck(pos, &age));
    }
    /* The ground round it going dark with it, as it does on the way into an
     * item view, changes nothing. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    for (x = 93; x <= 107; x++) {
        for (y = 93; y <= 107; y++) om->flags[x][y] = 0;
    }
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    UT_ASSERT(!scene3dEntitiesSelfWreck(pos, &age));
    for (x = 93; x <= 107; x++) {
        for (y = 93; y <= 107; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    /* Said to be alive, it leaves nothing even with an explosion on its
     * place, which is then a shell landing where it stands unseen. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesNoteSelfAlive(true);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(true);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    UT_ASSERT(!scene3dEntitiesSelfWreck(pos, &age));
    /* Said to be dead, its going is its death, forest beside it or not and
     * with no explosion listed. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesNoteSelfAlive(true);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    UT_ASSERT(scene3dEntitiesSelfWreck(pos, &age));
    /* With nothing said, an explosion on its place is enough, forest beside
     * it or not, whichever of the two comes first. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    UT_ASSERT(scene3dEntitiesSelfWreck(pos, &age));
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    /* Lost on the water, it leaves a hull that goes under within a few
     * seconds, lower at each build, and spray, where on land the wreck
     * burns for longer. */
    om->tile[100][100] = RIVER_SOLID;
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_FLAME) == 0);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_PUFF) >= 8);
    {
        float last = 1000.0f;
        for (i = 0; i < 40; i++) {
            int k;
            scene3dEntitiesAdvance(0.05f);
            count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om,
                                         NULL);
            for (k = 0; k < count; k++) {
                if (out[k].kind != SCENE3D_MODEL_WRECK) continue;
                UT_ASSERT(out[k].pos[1] < last && out[k].pitch > 0.0f);
                last = out[k].pos[1];
            }
        }
        for (i = 0; i < 4; i++) {
            scene3dEntitiesAdvance(0.2f);
            count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om,
                                         NULL);
        }
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
        UT_ASSERT(last < 1000.0f);
    }
    /* Lost on a boat, the boat's hull goes down with it; a tank that was
     * not on one leaves no boat. */
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_BOAT) == 0);
    {
        BYTE was = tanks.pos[0].frame;
        scene3dEntitiesReset();
        scene3dEntitiesNoteSelfAlive(true);
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        tanks.pos[0].frame = TANK_SELFBOAT_0;
        tanks.numTanksScreen = 1;
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        tanks.numTanksScreen = 0;
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesNoteSelfAlive(false);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_BOAT) == 1);
        for (i = 0; i < 14; i++) {
            scene3dEntitiesAdvance(0.2f);
            count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om,
                                         NULL);
        }
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_BOAT) == 0);
        tanks.pos[0].frame = was;
    }
    om->tile[100][100] = GRASS;
    /* After a pause nothing is made of it, said dead or not: the player may
     * have died and come back long ago. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesNoteGap();
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    UT_ASSERT(!scene3dEntitiesSelfWreck(pos, &age));
    /* Said alive at the last build and dead at this one, it has died, and
     * leaves its wreck however long the step and whether or not builds were
     * missed between the two. */
    for (i = 0; i < 2; i++) {
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        tanks.numTanksScreen = 1;
        scene3dEntitiesNoteSelfAlive(true);
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        tanks.numTanksScreen = 0;
        if (i == 0) {
            scene3dEntitiesAdvance(0.25f);
        } else {
            scene3dEntitiesNoteGap();
        }
        scene3dEntitiesNoteSelfAlive(false);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
        UT_ASSERT(scene3dEntitiesSelfWreck(pos, &age));
    }
    /* Dead and said dead across a pause, it makes nothing new: not when it
     * is in no list on the build after, not when it is listed with the frame
     * that draws nothing, and not when it shows in the lists for one build,
     * as it may on the way back, and is gone again. One death, one wreck. */
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    scene3dEntitiesNoteGap();
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    tanks.numTanksScreen = 1;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    {
        BYTE was = tanks.pos[0].frame;
        tanks.pos[0].frame = TANK_TRANSPARENT;
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesNoteSelfAlive(false);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
        tanks.pos[0].frame = was;
    }
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    /* Alive again and then dead again is a second death. */
    tanks.numTanksScreen = 1;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(true);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 2);
    /* Not reading the clock on the wall changes none of that, and a reset
     * keeps the choice. */
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesNoteGap();
    scene3dEntitiesNoteSelfAlive(false);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    scene3dEntitiesSetWallClock(true);
    /* Said alive, or said nothing, on such a step: nothing. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.25f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    om->tile[101][101] = GRASS;
    tanks.pos[0].frame = TANK_EVIL_0;
    tanks.numTanksScreen = 1;

    /* A shell's explosion is listed at the corner of a square round it and
     * drawn half a square on, whether or not a tank has just gone from under
     * it. A tank's fireball is listed at its middle and carries its place
     * more finely than a sixteenth of a square, which nothing else does: it
     * is drawn as listed, and so is the trail it leaves, which is listed
     * like a shell's explosion a step behind it. */
    {
        struct screenBulletsObj ball, trail;
        screenBullets one = &ball;
        memset(&ball, 0, sizeof(ball));
        ball.mx = 100;
        ball.my = 100;
        ball.wx = 128;
        ball.wy = 128;
        ball.frame = SHELL_EXPLOSION1;
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        UT_ASSERT(count >= 1);
        for (i = 0; i < count; i++) {
            if (out[i].kind == SCENE3D_MODEL_EXPLOSION) {
                UT_ASSERT(fabsf(out[i].pos[0] - 101.0f) < 0.02f);
            }
        }
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        tanks.numTanksScreen = 0;
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &one, om, NULL);
        x = 0;
        for (i = 0; i < count; i++) {
            if (out[i].kind == SCENE3D_MODEL_EXPLOSION) {
                UT_ASSERT(fabsf(out[i].pos[0] - 101.0f) < 0.02f);
                UT_ASSERT(fabsf(out[i].pos[2] - 101.0f) < 0.02f);
                x++;
            }
        }
        UT_ASSERT(x == 1);
        /* The fireball, a step on from its trail, which comes first in the
         * list, and a shell's explosion two squares off. */
        memset(&trail, 0, sizeof(trail));
        trail.mx = 100;
        trail.my = 100;
        trail.wx = 128;
        trail.wy = 96;
        trail.frame = SHELL_EXPLOSION1;
        trail.next = &ball;
        ball.wx = 131;
        ball.wy = 120;
        ball.next = &bang;
        bang.mx = 102;
        one = &trail;
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        x = 0;
        for (i = 0; i < count; i++) {
            if (out[i].kind != SCENE3D_MODEL_EXPLOSION) continue;
            if (x == 0) {
                UT_ASSERT(fabsf(out[i].pos[0] - 100.5f) < 0.01f);
                UT_ASSERT(fabsf(out[i].pos[2] - 100.375f) < 0.01f);
            } else if (x == 1) {
                UT_ASSERT(fabsf(out[i].pos[0] - (100.0f + 131.0f / 256.0f)) <
                          0.01f);
                UT_ASSERT(fabsf(out[i].pos[2] - (100.0f + 120.0f / 256.0f)) <
                          0.01f);
            } else {
                UT_ASSERT(fabsf(out[i].pos[0] - 102.5f) < 0.01f);
                UT_ASSERT(fabsf(out[i].pos[2] - 100.5f) < 0.01f);
            }
            x++;
        }
        UT_ASSERT(x == 3);
        /* With no memory kept the fireball is still told by its own entry. */
        scene3dEntitiesSetEffects(false);
        one = &ball;
        ball.next = NULL;
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        UT_ASSERT(count == 1 &&
                  fabsf(out[0].pos[0] - (100.0f + 131.0f / 256.0f)) < 0.01f);
        scene3dEntitiesSetEffects(true);
        /* A fireball from a tank that died on a sixteenth of a square
         * facing east stays on sixteenths, so its entry alone does not tell
         * it. From its first step on it is told by the trail one step
         * behind it and by having moved, and it and its trail are drawn as
         * listed, at every step of its flight. */
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        ball.wx = 128;
        ball.wy = 128;
        ball.next = NULL;
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        trail.wy = 128;
        trail.next = &ball;
        one = &trail;
        for (y = 1; y <= 3; y++) {
            float ballAt = 100.0f + (float)(128 + 48 * y - (y > 2 ? 256 : 0)) /
                                        256.0f + (y > 2 ? 1.0f : 0.0f);
            trail.mx = ball.mx;
            trail.wx = ball.wx;
            ball.wx = (BYTE)(ball.wx + 48);
            if (ball.wx < 48) ball.mx++;
            scene3dEntitiesAdvance(0.05f);
            count = scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
            x = 0;
            for (i = 0; i < count; i++) {
                if (out[i].kind != SCENE3D_MODEL_EXPLOSION) continue;
                UT_ASSERT(fabsf(out[i].pos[2] - 100.5f) < 0.01f);
                UT_ASSERT(fabsf(out[i].pos[0] -
                                (ballAt - (x == 0 ? 48.0f / 256.0f : 0.0f))) <
                          0.01f);
                x++;
            }
            UT_ASSERT(x == 2);
        }
        /* Two fireballs in flight at once, forty steps each: the places
         * each has been are all still known at the end, so an explosion of
         * either trail's, wherever along it, is drawn as listed. */
        {
            struct screenBulletsObj other, late;
            screenBullets both = &ball;
            int step;
            scene3dEntitiesReset();
            scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
            memset(&other, 0, sizeof(other));
            other.frame = SHELL_EXPLOSION1;
            ball.next = &other;
            for (step = 0; step < 40; step++) {
                int along = 8 + step * 47; /* never on a sixteenth both ways */
                ball.mx = (BYTE)(100 + along / 256);
                ball.wx = (BYTE)(along % 256);
                ball.my = 100;
                ball.wy = 131;
                other.mx = 96;
                other.wx = 131;
                other.my = (BYTE)(100 + along / 256);
                other.wy = (BYTE)(along % 256);
                scene3dEntitiesAdvance(0.02f);
                scene3dEntitiesBuild(out, 128, NULL, NULL, &both, om, NULL);
            }
            /* The first place of each, listed alone as a trail's explosion
             * on a sixteenth. */
            memset(&late, 0, sizeof(late));
            late.frame = SHELL_EXPLOSION5;
            late.mx = 100;
            late.wx = 16;
            late.my = 100;
            late.wy = 128;
            both = &late;
            scene3dEntitiesAdvance(0.02f);
            count = scene3dEntitiesBuild(out, 128, NULL, NULL, &both, om, NULL);
            UT_ASSERT(count >= 1 && out[0].kind == SCENE3D_MODEL_EXPLOSION);
            UT_ASSERT(fabsf(out[0].pos[0] - (100.0f + 16.0f / 256.0f)) < 0.01f);
            late.mx = 96;
            late.wx = 128;
            late.wy = 16;
            scene3dEntitiesAdvance(0.02f);
            count = scene3dEntitiesBuild(out, 128, NULL, NULL, &both, om, NULL);
            UT_ASSERT(count >= 1 && out[0].kind == SCENE3D_MODEL_EXPLOSION);
            UT_ASSERT(fabsf(out[0].pos[2] - (100.0f + 16.0f / 256.0f)) < 0.01f);
            ball.mx = 101;
            ball.my = 100;
            ball.wx = 16;
            ball.wy = 128;
            ball.next = NULL;
        }
        /* With no memory kept, the trail alone tells it. */
        scene3dEntitiesSetEffects(false);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        UT_ASSERT(count == 2 && fabsf(out[1].pos[2] - 100.5f) < 0.01f);
        scene3dEntitiesSetEffects(true);
        /* An explosion in its first frame that stays where it was listed is
         * no fireball, another a step along the row from it or not. */
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        ball.mx = 100;
        ball.wx = 128;
        ball.next = NULL;
        one = &ball;
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        trail.mx = 100;
        trail.wx = 80;
        trail.frame = SHELL_EXPLOSION3;
        trail.next = &ball;
        one = &trail;
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, NULL, NULL, &one, om, NULL);
        for (i = 0; i < count; i++) {
            if (out[i].kind != SCENE3D_MODEL_EXPLOSION) continue;
            UT_ASSERT(fabsf(out[i].pos[2] - 101.0f) < 0.01f);
        }
        bang.mx = 100;
        bang.next = NULL;
        tanks.numTanksScreen = 1;
    }

    /* The ground it stood on has gone out of sight since. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    om->flags[100][100] = 0;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    om->flags[100][100] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* An explosion a square away is somebody else's trouble. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    bang.mx = 101;
    GONE_WITH_BANG(0);
    bang.mx = 100;

    /* One already half burnt when it is first listed did not just go off:
     * no wreck, and no shake for the player beside it. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    bang.frame = SHELL_EXPLOSION5;
    tanks.pos[1] = tanks.pos[0];
    tanks.pos[1].mx = 101;
    tanks.pos[1].my = 103;
    tanks.pos[1].frame = TANK_SELF_0;
    tanks.pos[1].playerNum = 1;
    tanks.numTanksScreen = 2;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    scene3dEntitiesTakeShake();
    tanks.pos[0] = tanks.pos[1]; /* the enemy goes, the player stays */
    tanks.numTanksScreen = 1;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    UT_ASSERT(scene3dEntitiesTakeShake() == 0.0f);
    bang.frame = SHELL_EXPLOSION1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_EVIL_0;
    tanks.pos[0].playerNum = 5;

    /* After a long gap with no build, what changed changed unseen: no wreck
     * and no shake. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(2.0f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 0);
    /* An explosion in the lists on both sides of a long step is one
     * explosion: one mark on the ground, and no shake from it afterwards. */
    {
        const Scene3dMesh *soot;
        uint32_t marked;
        scene3dEntitiesReset();
        scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, NULL, &bullets, om, NULL);
        soot = scene3dEntitiesMarks(NULL);
        UT_ASSERT(soot != NULL && soot->indexCount > 0);
        marked = soot->indexCount;
        scene3dEntitiesTakeShake();
        bang.frame = SHELL_EXPLOSION3;
        scene3dEntitiesAdvance(0.25f);
        scene3dEntitiesBuild(out, 128, NULL, NULL, &bullets, om, NULL);
        soot = scene3dEntitiesMarks(NULL);
        UT_ASSERT(soot != NULL && soot->indexCount == marked);
        UT_ASSERT(scene3dEntitiesTakeShake() == 0.0f);
        bang.frame = SHELL_EXPLOSION1;
    }
    /* Nor does the very first build compare with anything. */
    scene3dEntitiesReset();
    tanks.pos[0].frame = TANK_SELF_0;
    tanks.numTanksScreen = 1;
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(scene3dEntitiesTakeShake() == 0.0f);

    /* The player's own tank is listed dead with a frame of its own, which
     * needs no explosion to be believed, even beside a forest. */
    scene3dEntitiesReset();
    om->tile[101][101] = FOREST;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].frame = TANK_TRANSPARENT;
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_WRECK) == 1);
    UT_ASSERT(scene3dEntitiesSelfWreck(pos, &age));
    /* Listed dead from the start, it was never seen whole: nothing. */
    scene3dEntitiesReset();
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    scene3dEntitiesAdvance(0.05f);
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(count == 0 && !scene3dEntitiesSelfWreck(pos, &age));
    om->tile[101][101] = GRASS;
    tanks.pos[0].frame = TANK_EVIL_0;

    /* A forest that comes into sight and is put right a moment later was
     * felled while nobody was looking: no trees fall. */
    scene3dEntitiesReset();
    om->tile[50][50] = FOREST;
    om->flags[50][50] = 0;
    om->generation++;
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(settle(om) == 0);
    om->flags[50][50] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    om->generation++;
    scene3dEntitiesAdvance(0.05f);
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);
    om->tile[50][50] = GRASS;
    om->generation++;
    scene3dEntitiesAdvance(0.1f);
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);
    /* Live ground the player has no sight of is not watched either. */
    scene3dEntitiesReset();
    om->tile[50][50] = FOREST;
    om->flags[50][50] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT | OVERVIEW_F_HIDDEN;
    om->generation++;
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(settle(om) == 0);
    om->tile[50][50] = GRASS;
    om->generation++;
    scene3dEntitiesAdvance(0.1f);
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);
    om->flags[50][50] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    /* A great many squares changing at once is the map being replaced. */
    scene3dEntitiesReset();
    for (x = 40; x < 60; x++) om->tile[x][50] = FOREST;
    om->generation++;
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(settle(om) == 0);
    for (x = 40; x < 60; x++) om->tile[x][50] = GRASS;
    om->generation++;
    scene3dEntitiesAdvance(0.1f);
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);
    /* And a change found after a gap is not seen happening. */
    scene3dEntitiesReset();
    om->tile[70][70] = BUILD_SINGLE;
    om->generation++;
    scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL);
    UT_ASSERT(settle(om) == 0);
    om->tile[70][70] = RUBBLE;
    om->generation++;
    scene3dEntitiesAdvance(3.0f);
    UT_ASSERT(scene3dEntitiesBuild(out, 128, NULL, NULL, NULL, om, NULL) == 0);
    om->tile[70][70] = GRASS;

    /* A shell that comes past a tank from behind, going its way, is not the
     * tank's: no flash and no recoil. Nor is one already in the air ahead of
     * it in the first build. */
    scene3dEntitiesReset();
    tanks.numTanksScreen = 1;
    tanks.pos[0].angle = 0; /* facing north */
    memset(&shell, 0, sizeof(shell));
    shell.mx = 100;
    shell.my = 101;
    shell.wx = 128;
    shell.wy = 128; /* a square behind the tank's middle */
    shell.frame = SHELL_DIR0;
    bullets = &shell;
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_MUZZLE_FLASH) == 0);
    for (i = 1; i <= 12; i++) {
        int at = 101 * 256 + 128 - i * 40; /* north, 0.16 squares a build */
        shell.my = (BYTE)(at / 256);
        shell.wy = (BYTE)(at % 256);
        scene3dEntitiesAdvance(0.02f);
        count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_MUZZLE_FLASH) == 0);
        UT_ASSERT(out[0].anim[SCENE3D_ANIM_RECOIL] == 0.0f);
    }
    scene3dEntitiesReset();
    shell.my = 99;
    shell.wy = 200;
    count = scene3dEntitiesBuild(out, 128, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_MUZZLE_FLASH) == 0);

    /* A tank put somewhere else between two builds lays no track mark
     * across the ground between, and neither does one that was out of the
     * lists while it moved. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].wx = 40;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].mx = 102;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].wx = 80;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);
    scene3dEntitiesReset();
    tanks.pos[0].mx = 100;
    tanks.pos[0].wx = 0;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].wx = 40;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 1;
    tanks.pos[0].wx = 140;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].wx = 160;
    scene3dEntitiesAdvance(0.05f);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);

    /* A builder found standing was not seen to walk there, and one that has
     * stood a long while is waiting, not working: neither hammers. */
    scene3dEntitiesReset();
    memset(&man, 0, sizeof(man));
    man.mx = 90;
    man.my = 90;
    man.frame = LGM0;
    lgms = &man;
    for (i = 0; i < 10; i++) {
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    }
    UT_ASSERT(count == 1 && out[0].param == SCENE3D_BUILDER_STAND);
    for (i = 1; i <= 6; i++) {
        man.wx = (BYTE)(i * 16);
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    }
    for (i = 0; i < 8; i++) {
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    }
    UT_ASSERT(out[0].param == SCENE3D_BUILDER_WORK_A ||
              out[0].param == SCENE3D_BUILDER_WORK_B);
    for (i = 0; i < 40; i++) {
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, NULL, &lgms, NULL, om, NULL);
    }
    UT_ASSERT(out[0].param == SCENE3D_BUILDER_STAND);
#undef GONE_WITH_BANG

    scene3dEntitiesLeanInMatrix(false);
    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* One build of the building tests, `dt` after the one before. */
static int buildAfter(Scene3dPlacement *out, int max, screenLgm *lgms,
                     const OverviewMap *om, const uint8_t *heights, float dt) {
    scene3dEntitiesAdvance(dt);
    return scene3dEntitiesBuild(out, max, NULL, lgms, NULL, om, heights);
}

/* The builder's placement among `count`, or NULL. */
static const Scene3dPlacement *builderOf(const Scene3dPlacement *out,
                                         int count) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_BUILDER) return &out[i];
    }
    return NULL;
}

/* Whether a builder is drawn where the list puts him, inside square
 * (60, 60), on the ground: never on top of what stands on it. */
static bool insideIt(const Scene3dPlacement *b, const uint8_t *heights) {
    bool in = b->pos[0] > 60.0f && b->pos[0] < 61.0f && b->pos[2] > 60.0f &&
              b->pos[2] < 61.0f;
    return in &&
           fabsf(b->pos[1] - scene3dGroundHeightAt(heights, b->pos[0],
                                                   b->pos[2])) < 1e-4f;
}

/* The lowest course of boarding placed, or 100 for none. */
static float lowestCourse(const Scene3dPlacement *out, int count) {
    float low = 100.0f;
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_SCAFFOLD &&
            !(out[i].param & SCENE3D_SCAFFOLD_TOP) && out[i].pos[1] < low) {
            low = out[i].pos[1];
        }
    }
    return low;
}

/* A man on foot standing on the middle of square (60, 60) for a few builds,
 * so that what is under him is known. */
static void standOn(struct screenLgmObj *man, Scene3dPlacement *out, int max,
                    screenLgm *lgms, const OverviewMap *om,
                    const uint8_t *heights) {
    int i;
    memset(man, 0, sizeof(*man));
    man->mx = 60;
    man->my = 60;
    man->wx = 120; /* the middle of the square */
    man->wy = 120;
    man->frame = LGM0;
    *lgms = man;
    for (i = 0; i < 4; i++) buildAfter(out, max, lgms, om, heights, 0.05f);
}

/* What the entity builder makes of a builder's square changing under him:
 * the work starting, going on, ending, and being cut short. */
int run_scene3d_entities_building(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    uint8_t *heights = calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    static Scene3dPlacement out[160];
    struct screenLgmObj man;
    screenLgm lgms = NULL;
    const Scene3dPlacement *b;
    float lastLow = -1.0f;
    int count, i, x, y;
    bool sparks = false;

    UT_ASSERT(om != NULL && heights != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);

    /* A man standing on grass makes nothing, and nor does one on a wall
     * that was there before him. */
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(count == 1);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    b = builderOf(out, count);
    /* He stands inside it, on the ground, as the 2D view has him. */
    UT_ASSERT(b != NULL && insideIt(b, NULL));

    /* The square becomes a wall under him: it stands boarded up from the
     * ground to just over its top, with him inside it at work. */
    om->tile[60][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    /* Nine courses of SCENE3D_SCAFFOLD_COURSE from the ground to 1.005, and
       the boarded top. */
    UT_ASSERT_MSG(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 10, "%d",
                  countKind(out, count, SCENE3D_MODEL_SCAFFOLD));
    UT_ASSERT(lowestCourse(out, count) < 0.0f);
    for (i = 0; i < count; i++) {
        if (out[i].kind != SCENE3D_MODEL_SCAFFOLD) continue;
        UT_ASSERT(!(out[i].param & SCENE3D_SCAFFOLD_SMALL));
        UT_ASSERT(out[i].pos[0] == 60.5f && out[i].pos[2] == 60.5f);
        if (out[i].param & SCENE3D_SCAFFOLD_TOP) {
            UT_ASSERT(fabsf(out[i].pos[1] - 1.005f) < 1e-4f);
        }
    }
    b = builderOf(out, count);
    UT_ASSERT(b != NULL);
    UT_ASSERT(insideIt(b, NULL));
    UT_ASSERT(b->param == SCENE3D_BUILDER_WORK_A);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_PUFF) == 4);
    /* The boards come off from the foot up while he hammers, with sparks
     * off his hammer, and the top stays on to the end. */
    for (i = 0; i < 9; i++) {
        float low;
        count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
        sparks = sparks || countKind(out, count, SCENE3D_MODEL_SPARKS) > 0;
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) >= 1);
        low = lowestCourse(out, count);
        UT_ASSERT(low >= lastLow);
        lastLow = low;
        b = builderOf(out, count);
        UT_ASSERT(b != NULL && (b->param == SCENE3D_BUILDER_WORK_A ||
                                b->param == SCENE3D_BUILDER_WORK_B));
        UT_ASSERT(insideIt(b, NULL));
    }
    UT_ASSERT(sparks);
    UT_ASSERT(lastLow > 0.5f);
    /* Done: the boards are gone, with a last puff of dust and bits of
     * timber, and he stands inside the wall itself. */
    for (i = 0; i < 3; i++) count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_DEBRIS) == 1);
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && insideIt(b, NULL));
    /* And nothing is left once the dust has settled. */
    for (i = 0; i < 30; i++) count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(count == 1);

    /* The man shot off the wall while it is boarded: the boards come off at
     * once, and after their dust nothing is left. */
    om->tile[60][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 10);
    count = buildAfter(out, 160, NULL, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_BUILDER) == 0);
    for (i = 0; i < 40; i++) count = buildAfter(out, 160, NULL, om, NULL, 0.05f);
    UT_ASSERT(count == 0);

    /* The wall shot down to half a wall before it is done: the boards go at
     * once, with nothing of their own, and he is on the ground again. */
    om->tile[60][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 10);
    om->tile[60][60] = HALFBUILDING;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    for (i = 0; i < count; i++) {
        /* Brick off the wall, if anything, and no timber off the boards. */
        UT_ASSERT(out[i].kind != SCENE3D_MODEL_DEBRIS || out[i].rgba[0] == 150);
    }
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && insideIt(b, NULL));
    /* Mending that half wall is building a wall again. */
    for (i = 0; i < 4; i++) buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 10);

    /* With the effects off there is no work to see, and none is left to go
     * on when they come back. */
    scene3dEntitiesSetEffects(false);
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && insideIt(b, NULL));
    scene3dEntitiesSetEffects(true);
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    om->tile[60][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    scene3dEntitiesSetEffects(false);
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(count == 1);
    scene3dEntitiesSetEffects(true);

    /* A square that changes as he steps onto it was not seen to change
     * under him, and one out of the player's sight is not watched. */
    om->tile[60][60] = GRASS;
    om->tile[61][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[61][60] = BUILD_SINGLE;
    om->generation++;
    man.mx = 61;
    man.wx = 8;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    om->tile[61][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->flags[60][60] = OVERVIEW_F_LIVE;
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* A pillbox put down is boarded the smaller size, up to just over its
     * cap; given armour, it is worked on with no boards; losing armour is
     * nothing of his. */
    om->tile[60][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[60][60] = PILL_GOOD_15 + 9; /* armour 6 */
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    /* Five courses from the ground to 0.62, and the top. */
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 6);
    for (i = 0; i < count; i++) {
        if (out[i].kind != SCENE3D_MODEL_SCAFFOLD) continue;
        UT_ASSERT(out[i].param & SCENE3D_SCAFFOLD_SMALL);
        if (out[i].param & SCENE3D_SCAFFOLD_TOP) {
            UT_ASSERT(out[i].pos[1] > 0.6f && out[i].pos[1] < 0.7f);
        }
    }
    for (i = 0; i < 14; i++) count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && insideIt(b, NULL));
    om->tile[60][60] = PILL_GOOD_15 + 4; /* armour 11 */
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && b->param == SCENE3D_BUILDER_WORK_A);
    sparks = false;
    for (i = 0; i < 6; i++) {
        count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
        sparks = sparks || countKind(out, count, SCENE3D_MODEL_SPARKS) > 0;
    }
    UT_ASSERT(sparks);
    for (i = 0; i < 40; i++) count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(count == 1);
    om->tile[60][60] = PILL_GOOD_15 + 8; /* armour 7: shot */
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    /* Not mended: no work. What is knocked off its wall falls
     * (test_scene3d_ground_events.c), and nothing else. */
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && b->param != SCENE3D_BUILDER_WORK_A);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SPARKS) == 0);

    /* Trees cut down: chips fly at his blows, with no boards and no sparks;
     * a road throws grit. */
    om->tile[60][60] = FOREST;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, NULL);
    om->tile[60][60] = GRASS;
    om->generation++;
    sparks = false;
    {
        bool chips = false;
        for (i = 0; i < 6; i++) {
            count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
            sparks = sparks || countKind(out, count, SCENE3D_MODEL_SPARKS) > 0;
            chips = chips || countKind(out, count, SCENE3D_MODEL_DEBRIS) > 0;
            UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
        }
        UT_ASSERT(chips && !sparks);
    }
    for (i = 0; i < 50; i++) count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    UT_ASSERT(count == 1);
    om->tile[60][60] = ROAD_HORZ;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, NULL, 0.05f);
    b = builderOf(out, count);
    UT_ASSERT(b != NULL && b->param == SCENE3D_BUILDER_WORK_A);
    /* Three puffs of grit where he works, and six more rolling off the new
     * surface's edges as it settles (test_scene3d_alive_road.c). */
    UT_ASSERT(countKind(out, count, SCENE3D_MODEL_PUFF) == 9);

    /* On a slope the boards run from the square's lowest corner, below the
     * ground the wall stands on, to just over the wall's top, which is its
     * square's own height up. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)(x / 4 + y / 8);
        }
    }
    om->tile[60][60] = GRASS;
    om->generation++;
    scene3dEntitiesReset();
    standOn(&man, out, 160, &lgms, om, heights);
    om->tile[60][60] = BUILD_SINGLE;
    om->generation++;
    count = buildAfter(out, 160, &lgms, om, heights, 0.05f);
    {
        float corner[4], low;
        scene3dGroundCornerHeights(heights, 60, 60, corner);
        low = corner[0];
        for (i = 1; i < 4; i++) {
            if (corner[i] < low) low = corner[i];
        }
        UT_ASSERT(lowestCourse(out, count) <= low);
        b = builderOf(out, count);
        UT_ASSERT(b != NULL && insideIt(b, heights));
        for (i = 0; i < 16; i++) {
            count = buildAfter(out, 160, &lgms, om, heights, 0.05f);
        }
        UT_ASSERT(countKind(out, count, SCENE3D_MODEL_SCAFFOLD) == 0);
        b = builderOf(out, count);
        UT_ASSERT(b != NULL && insideIt(b, heights));
    }

    scene3dEntitiesSetWallClock(true);
    scene3dEntitiesReset();
    free(heights);
    free(om);
    return 0;
}

/* ---- a tank's aerial ---- */

/* One tank, its middle at (x, z) facing `heading` radians. */
static void aerialTank(screenTanks *tanks, float x, float z, float heading,
                       uint8_t frame) {
    float cx = x - 0.5f, cz = z - 0.5f;
    int angle = (int)floorf(heading * 256.0f / (2.0f * PI_F) + 0.5f);
    memset(tanks, 0, sizeof(*tanks));
    tanks->numTanksScreen = 1;
    tanks->pos[0].mx = (BYTE)floorf(cx);
    tanks->pos[0].my = (BYTE)floorf(cz);
    tanks->pos[0].wx = (BYTE)((cx - floorf(cx)) * 256.0f);
    tanks->pos[0].wy = (BYTE)((cz - floorf(cz)) * 256.0f);
    tanks->pos[0].angle = (BYTE)(angle & 255);
    tanks->pos[0].frame = frame;
    tanks->pos[0].playerNum = 3;
}

/* Builds once dt after the last build, and gives back the tank's
 * placement, or NULL when it was not placed. */
static const Scene3dPlacement *aerialBuild(Scene3dEntityState *es,
                                           Scene3dPlacement *out, int max,
                                           const screenTanks *tanks,
                                           const screenBullets *bullets,
                                           const OverviewMap *om, float dt) {
    int count, i;
    scene3dEntitiesAdvanceIn(es, dt);
    count = scene3dEntitiesBuildIn(es, out, max, tanks, NULL, bullets, om,
                                   NULL);
    for (i = 0; i < count && i < max; i++) {
        if (out[i].kind == SCENE3D_MODEL_TANK &&
            !(out[i].flags & SCENE3D_ENT_EFFECT)) {
            return &out[i];
        }
    }
    return NULL;
}

/* Where the tip of an aerial is: the top of its last piece. */
static void aerialTip(const Scene3dAerialPiece *piece, bool own, float tip[3]) {
    float v[4];
    scene3dMatTransform(v, piece[SCENE3D_AERIAL_PIECES - 1].model, 0.0f,
                        scene3dModelAerialPieceLength(own), 0.0f, 1.0f);
    tip[0] = v[0];
    tip[1] = v[1];
    tip[2] = v[2];
}

/* A drive east along z = 40 from x = 20: the tank's place at time t, as the
 * lists give it, a game tick (a fiftieth of a second) at a time. It stands
 * still until 0.5 s, gains speed at 2.4 squares a second a second up to 2.4,
 * keeps it to 2.5 s, and stops dead there. */
static float aerialDriveX(float t) {
    float tick = floorf(t * 50.0f) / 50.0f;
    float s = tick - 0.5f;
    if (s <= 0.0f) return 20.0f;
    if (s > 2.0f) s = 2.0f;
    return 20.0f + (s < 1.0f ? 1.2f * s * s : 1.2f + 2.4f * (s - 1.0f));
}

int run_scene3d_entities_aerial(void) {
    static const uint8_t kTeam[4] = { 200, 30, 20, 255 };
    Scene3dEntityState *es = scene3dEntityStateCreate();
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dPlacement out[64];
    Scene3dAerialPiece piece[SCENE3D_AERIAL_PIECES];
    screenTanks tanks;
    const Scene3dPlacement *p;
    Scene3dMesh m;
    float lo[3], hi[3], tip[3];
    int i, k;

    UT_ASSERT(es != NULL && om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesLeanInMatrixIn(es, true);
    scene3dMeshInit(&m);

    /* The model: the pieces stack to the tip's height, the foot one has the
     * mount and the top one the pennant, which alone is in the team colour
     * and streams back (south) from the whip. */
    for (i = 0; i < SCENE3D_AERIAL_PARAMS; i++) {
        bool own = i >= SCENE3D_AERIAL_PIECES, team = false;
        uint32_t v;
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL, i, kTeam));
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(fabsf(lo[1]) < 1e-5f);
        UT_ASSERT(hi[1] >= scene3dModelAerialPieceLength(own) - 1e-4f);
        for (v = 0; v < m.vertCount; v++) {
            if (memcmp(m.verts[v].rgba, kTeam, 3) == 0) team = true;
        }
        UT_ASSERT(team == (i % SCENE3D_AERIAL_PIECES == SCENE3D_AERIAL_PIECES - 1));
        if (team) {
            UT_ASSERT(hi[2] >= SCENE3D_AERIAL_PENNANT_LONG - 1e-4f);
            UT_ASSERT(lo[2] > -0.05f);
        }
    }
    UT_ASSERT(fabsf(SCENE3D_AERIAL_FOOT + SCENE3D_AERIAL_PIECES *
                    scene3dModelAerialPieceLength(false) - SCENE3D_AERIAL_TOP) < 1e-5f);
    UT_ASSERT(!scene3dModelBuild(&m, SCENE3D_MODEL_AERIAL, SCENE3D_AERIAL_PARAMS,
                                 kTeam));

    /* Placed on a level tank: the tip stands SCENE3D_AERIAL_TOP over the
     * ground for an enemy, over the wall's height, and SCENE3D_AERIAL_TOP_OWN
     * for the player's own; the foot is on the back of the hull. Only a tank
     * has one. */
    aerialTank(&tanks, 20.5f, 40.5f, 0.0f, TANK_EVIL_0);
    p = aerialBuild(es, out, 64, &tanks, NULL, om, 0.0f);
    UT_ASSERT(p != NULL);
    UT_ASSERT(scene3dEntityAerialIn(es, p, piece) == SCENE3D_AERIAL_PIECES);
    aerialTip(piece, false, tip);
    UT_ASSERT(fabsf(tip[1] - SCENE3D_AERIAL_TOP) < 0.06f);
    UT_ASSERT(tip[1] > SCENE3D_WALL_HEIGHT + SCENE3D_AERIAL_PENNANT_TALL);
    UT_ASSERT(tip[2] > 40.5f && tip[0] < 20.5f);
    UT_ASSERT(memcmp(piece[SCENE3D_AERIAL_PIECES - 1].rgba, p->rgba, 4) == 0);
    UT_ASSERT(memcmp(piece[0].rgba, kScene3dColourPlain, 4) == 0);
    UT_ASSERT(piece[0].param == 0);
    {
        Scene3dPlacement shell = *p;
        shell.kind = SCENE3D_MODEL_SHELL;
        UT_ASSERT(scene3dEntityAerialIn(es, &shell, piece) == 0);
        shell = *p;
        shell.flags |= SCENE3D_ENT_SELF;
        UT_ASSERT(scene3dEntityAerialIn(es, &shell, piece) == SCENE3D_AERIAL_PIECES);
        UT_ASSERT(piece[0].param == SCENE3D_AERIAL_PIECES);
        aerialTip(piece, true, tip);
        UT_ASSERT(fabsf(tip[1] - SCENE3D_AERIAL_TOP_OWN) < 0.04f);
        /* Nose up, the foot at the back goes down and the tip back. */
        shell = *p;
        shell.flags = SCENE3D_ENT_ENEMY;
        shell.pitch = 0.3f;
        scene3dEntityAerialIn(es, &shell, piece);
        aerialTip(piece, false, tip);
        UT_ASSERT(tip[2] > 40.5f + 0.4f && tip[1] < SCENE3D_AERIAL_TOP);
        /* On a boat it stands on the deck. */
        shell.pitch = 0.0f;
        shell.kind = SCENE3D_MODEL_TANK_BOAT;
        scene3dEntityAerialIn(es, &shell, piece);
        aerialTip(piece, false, tip);
        UT_ASSERT(fabsf(tip[1] - SCENE3D_AERIAL_TOP - SCENE3D_BOAT_DECK_HEIGHT) <
                  0.06f);
    }

    /* Standing still it only sways, a little. */
    for (k = 0; k < 120; k++) {
        p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        UT_ASSERT(p != NULL && fabsf(p->aerial[0]) < 0.05f &&
                  fabsf(p->aerial[1]) < 0.05f);
    }

    /* The drive east, at an even 60 frames a second and at an uneven rate
     * from 240 a second down to 4: it leans back while it gathers speed and
     * keeps leaning back at speed; it swings forward when it stops; and two
     * seconds later it has settled. It is never bent past what is drawn and
     * never comes out other than a number. */
    for (i = 0; i < 2; i++) {
        float t = 0.0f, most = 0.0f, forward = 0.0f, gathering = 0.0f;
        uint32_t seed = 12345u;
        scene3dEntitiesResetIn(es);
        aerialTank(&tanks, aerialDriveX(0.0f), 40.5f, PI_F * 0.5f, TANK_EVIL_0);
        aerialBuild(es, out, 64, &tanks, NULL, om, 0.0f);
        while (t < 4.5f) {
            float dt = 1.0f / 60.0f;
            if (i == 1) {
                seed = seed * 1664525u + 1013904223u;
                dt = 1.0f / 240.0f + (float)((seed >> 8) & 0xFFFFu) / 65535.0f *
                                         (0.25f - 1.0f / 240.0f);
            }
            t += dt;
            aerialTank(&tanks, aerialDriveX(t), 40.5f, PI_F * 0.5f, TANK_EVIL_0);
            p = aerialBuild(es, out, 64, &tanks, NULL, om, dt);
            UT_ASSERT(p != NULL);
            UT_ASSERT(p->aerial[0] == p->aerial[0] && p->aerial[1] == p->aerial[1]);
            UT_ASSERT(fabsf(p->aerial[0]) <= 0.56f && fabsf(p->aerial[1]) <= 0.56f);
            if (t > 0.8f && t < 1.5f && p->aerial[0] < gathering) {
                gathering = p->aerial[0];
            }
            if (t > 2.2f && t < 2.5f && p->aerial[0] < most) most = p->aerial[0];
            if (t > 2.5f && t < 3.3f && p->aerial[0] > forward) {
                forward = p->aerial[0];
            }
        }
        UT_ASSERT_MSG(gathering < -0.12f, "rate %d leans %f gathering speed", i,
                      (double)gathering);
        UT_ASSERT_MSG(most < -0.08f, "rate %d leans %f at speed", i, (double)most);
        UT_ASSERT_MSG(forward > 0.08f, "rate %d swings %f forward", i,
                      (double)forward);
        UT_ASSERT_MSG(fabsf(p->aerial[0]) < 0.05f && fabsf(p->aerial[1]) < 0.05f,
                      "rate %d still bent %f %f", i, (double)p->aerial[0],
                      (double)p->aerial[1]);
    }

    /* A turn to the right at speed leans it out of the turn: to the left. */
    {
        float x = 60.5f, z = 60.5f, heading = PI_F * 0.5f, left = 0.0f;
        scene3dEntitiesResetIn(es);
        for (k = 0; k < 150; k++) {
            float dt = 1.0f / 60.0f;
            if (k > 30) heading += 1.6f * dt;
            x += sinf(heading) * 2.2f * dt;
            z -= cosf(heading) * 2.2f * dt;
            aerialTank(&tanks, x, z, heading, TANK_EVIL_0);
            p = aerialBuild(es, out, 64, &tanks, NULL, om, k == 0 ? 0.0f : dt);
            UT_ASSERT(p != NULL);
            if (k > 60 && p->aerial[1] < left) left = p->aerial[1];
        }
        UT_ASSERT_MSG(left < -0.12f, "leans %f out of the turn", (double)left);

        /* Put somewhere else, it stands straight at once; so it does after
         * it has left the lists and come back, and with the effects off. */
        aerialTank(&tanks, x + 10.0f, z, heading, TANK_EVIL_0);
        p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        UT_ASSERT(p != NULL && p->aerial[0] == 0.0f && p->aerial[1] == 0.0f);
        for (k = 0; k < 30; k++) {
            x += 0.04f;
            aerialTank(&tanks, x + 10.0f, z, heading + 0.05f * (float)k, TANK_EVIL_0);
            p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        }
        UT_ASSERT(p != NULL && (p->aerial[0] != 0.0f || p->aerial[1] != 0.0f));
        tanks.numTanksScreen = 0;
        aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        aerialTank(&tanks, x + 10.0f, z, heading, TANK_EVIL_0);
        p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        UT_ASSERT(p != NULL && p->aerial[0] == 0.0f && p->aerial[1] == 0.0f);
        scene3dEntitiesSetEffectsIn(es, false);
        aerialTank(&tanks, x + 10.5f, z, heading + 1.0f, TANK_EVIL_0);
        p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        UT_ASSERT(p != NULL && p->aerial[0] == 0.0f && p->aerial[1] == 0.0f);
        scene3dEntitiesSetEffectsIn(es, true);
        /* At low quality it stands straight however the tank moves. */
        scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_LOW);
        for (k = 0; k < 30; k++) {
            aerialTank(&tanks, x + 10.0f + 0.05f * (float)k, z, heading,
                       TANK_EVIL_0);
            p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
            UT_ASSERT(p != NULL && p->aerial[0] == 0.0f && p->aerial[1] == 0.0f);
        }
        scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_DEFAULT);
    }

    /* An explosion going off on the tank's left throws the tip to its
     * right. */
    {
        struct screenBulletsObj bang;
        screenBullets bullets = &bang;
        float most = 0.0f;
        scene3dEntitiesResetIn(es);
        aerialTank(&tanks, 80.5f, 80.5f, 0.0f, TANK_EVIL_0);
        for (k = 0; k < 60; k++) {
            aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
        }
        memset(&bang, 0, sizeof(bang));
        /* Listed by its square's corner: the middle is half a square on,
         * at (80.25, 80.5), a quarter of a square west of the tank. */
        bang.mx = 79;
        bang.my = 80;
        bang.wx = 192;
        bang.wy = 0;
        bang.frame = SHELL_EXPLOSION1;
        aerialBuild(es, out, 64, &tanks, &bullets, om, 1.0f / 60.0f);
        for (k = 0; k < 20; k++) {
            p = aerialBuild(es, out, 64, &tanks, NULL, om, 1.0f / 60.0f);
            if (p != NULL && p->aerial[1] > most) most = p->aerial[1];
        }
        UT_ASSERT_MSG(most > 0.1f, "thrown %f to the right", (double)most);
    }

    /* The gun going off rocks the hull back, nose up, a little, and it
     * settles to level within 0.6 s; on a boat less. At low quality the gun
     * still runs back and the hull does not rock. */
    {
        static const uint8_t kFrames[2] = { TANK_EVIL_0, TANK_EVILBOAT_0 };
        float most[2][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0f } };
        int q, b;
        for (q = 0; q < 2; q++) {
            scene3dEntitiesSetQualityIn(es, q == 0 ? SCENE3D_QUALITY_MEDIUM
                                                   : SCENE3D_QUALITY_LOW);
            for (b = 0; b < 2; b++) {
                struct screenBulletsObj shot;
                screenBullets bullets = &shot;
                float recoil = 0.0f, last = 1.0f;
                scene3dEntitiesResetIn(es);
                aerialTank(&tanks, 90.5f, 90.5f, 0.0f, kFrames[b]);
                memset(&shot, 0, sizeof(shot));
                /* Just ahead of the muzzle, going north. */
                shot.mx = 90;
                shot.my = 89;
                shot.wx = 128;
                shot.wy = 102;
                shot.frame = SHELL_DIR0;
                for (k = 0; k < 70; k++) {
                    int count, j;
                    const Scene3dPlacement *hull = NULL;
                    scene3dEntitiesAdvanceIn(es, k == 0 ? 0.0f : 1.0f / 60.0f);
                    count = scene3dEntitiesBuildIn(es, out, 64, &tanks, NULL,
                                                   k == 20 ? &bullets : NULL, om,
                                                   NULL);
                    for (j = 0; j < count && j < 64; j++) {
                        if ((out[j].kind == SCENE3D_MODEL_TANK ||
                             out[j].kind == SCENE3D_MODEL_TANK_BOAT) &&
                            !(out[j].flags & SCENE3D_ENT_EFFECT)) {
                            hull = &out[j];
                        }
                    }
                    UT_ASSERT(hull != NULL);
                    UT_ASSERT(hull->kind == (b == 0 ? SCENE3D_MODEL_TANK
                                                    : SCENE3D_MODEL_TANK_BOAT));
                    if (hull->pitch > most[q][b]) most[q][b] = hull->pitch;
                    if (hull->anim[SCENE3D_ANIM_RECOIL] > recoil) {
                        recoil = hull->anim[SCENE3D_ANIM_RECOIL];
                    }
                    /* Level before it fires, and level again 0.6 s after. */
                    if (k < 20 || k >= 20 + 38) {
                        UT_ASSERT_MSG(hull->pitch == 0.0f, "build %d pitch %f", k,
                                      (double)hull->pitch);
                    }
                    last = hull->pitch;
                }
                UT_ASSERT(last == 0.0f);
                UT_ASSERT_MSG(recoil > 0.9f, "quality %d boat %d recoil %f", q, b,
                              (double)recoil);
            }
        }
        UT_ASSERT_MSG(most[0][0] > 0.025f && most[0][0] < 0.06f,
                      "the hull rocks %f", (double)most[0][0]);
        UT_ASSERT_MSG(most[0][1] > 0.01f && most[0][1] < most[0][0],
                      "the boat rocks %f", (double)most[0][1]);
        UT_ASSERT(most[1][0] == 0.0f && most[1][1] == 0.0f);
        /* The boat's aerial leans with it. */
        {
            Scene3dPlacement boat;
            float level[3], rocked[3];
            memset(&boat, 0, sizeof(boat));
            boat.kind = SCENE3D_MODEL_TANK_BOAT;
            boat.flags = SCENE3D_ENT_ENEMY;
            boat.pos[0] = 90.5f;
            boat.pos[2] = 90.5f;
            scene3dEntityAerialIn(es, &boat, piece);
            aerialTip(piece, false, level);
            boat.pitch = 0.05f;
            scene3dEntityAerialIn(es, &boat, piece);
            aerialTip(piece, false, rocked);
            UT_ASSERT(rocked[2] > level[2] + 0.02f);
        }
        scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_DEFAULT);
    }

    /* A tank wading with no boat makes gentle rings on the water round it
     * while it stands, and leaves a small wake of white water behind it as
     * it goes, with no rings. Neither at low quality, and neither for a tank
     * on the grass. A boat makes no rings, and leaves its wake at every
     * quality. */
    {
        int q, x, y;
        for (x = 100; x < 120; x++) {
            for (y = 100; y < 104; y++) om->tile[x][y] = RIVER_SOLID;
        }
        for (q = 0; q < 2; q++) {
            int f;
            scene3dEntitiesSetQualityIn(es, q == 0 ? SCENE3D_QUALITY_MEDIUM
                                                   : SCENE3D_QUALITY_LOW);
            for (f = 0; f < 3; f++) {
                static const uint8_t kFrame[3] = { TANK_EVIL_4, TANK_EVILBOAT_4,
                                                   TANK_EVIL_4 };
                float z = f == 2 ? 98.5f : 102.0f;
                int standing = 0, going = 0, was = 0, behind = 0, wakes = 0;
                scene3dEntitiesResetIn(es);
                for (k = 0; k < 240; k++) {
                    /* It stands for two seconds and then drives east. */
                    float x0 = 102.5f + (k < 120 ? 0.0f : 0.02f * (float)(k - 120));
                    const Scene3dMesh *wake;
                    int count, j, now = 0;
                    aerialTank(&tanks, x0, z, PI_F * 0.5f, kFrame[f]);
                    scene3dEntitiesAdvanceIn(es, k == 0 ? 0.0f : 1.0f / 60.0f);
                    count = scene3dEntitiesBuildIn(es, out, 64, &tanks, NULL,
                                                   NULL, om, NULL);
                    for (j = 0; j < count && j < 64; j++) {
                        if (out[j].kind != SCENE3D_MODEL_RIPPLE) continue;
                        UT_ASSERT(f == 0 && q == 0);
                        UT_ASSERT(out[j].param >= SCENE3D_RIPPLE_GENTLE &&
                                  out[j].param < SCENE3D_RIPPLE_PARAMS);
                        UT_ASSERT(out[j].scale > 0.1f && out[j].scale < 1.0f);
                        UT_ASSERT(fabsf(out[j].pos[1] - SCENE3D_RIVER_LEVEL) < 0.01f);
                        now++;
                    }
                    /* A new ring each time there are more than before. */
                    if (now > was) {
                        if (k < 120) standing++;
                        if (k >= 150) going++;
                    }
                    was = now;
                    wake = scene3dEntitiesWakesIn(es);
                    if (wake != NULL) {
                        uint32_t v;
                        UT_ASSERT(f != 2 && !(f == 0 && q == 1));
                        UT_ASSERT(wake->indexCount % 3 == 0);
                        wakes++;
                        for (v = 0; v < wake->vertCount; v++) {
                            UT_ASSERT(wake->verts[v].rgba[3] < 255);
                            if (k > 200 && wake->verts[v].rgba[3] > 40 &&
                                wake->verts[v].pos[0] < x0 - 0.6f) {
                                behind++;
                            }
                        }
                    }
                }
                if (f == 0 && q == 0) {
                    /* The ring as it wades in and one more standing; none
                       going. */
                    UT_ASSERT_MSG(standing >= 2, "%d rings standing", standing);
                    UT_ASSERT_MSG(going == 0, "%d rings going", going);
                }
                if (f == 1 || (f == 0 && q == 0)) {
                    UT_ASSERT_MSG(wakes > 60 && behind > 0,
                                  "frame %d quality %d: %d wakes, %d behind",
                                  f, q, wakes, behind);
                } else {
                    UT_ASSERT(wakes == 0);
                }
            }
        }
        scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_DEFAULT);
    }

    scene3dMeshFree(&m);
    scene3dEntityStateDestroy(es);
    free(om);
    return 0;
}

/* ---- birds in the forest ---- */

#define BIRD_STATES 3

/* One build of each state, all with the same time step so that their clocks
 * stay equal, each with its own lists (NULL for none). birds[] is how many
 * birds each placed. */
static void birdsStep(Scene3dEntityState *es[BIRD_STATES],
                      const screenTanks *tanks[BIRD_STATES],
                      const screenBullets *bullets[BIRD_STATES],
                      const OverviewMap *om, float dt, Scene3dPlacement *out,
                      int max, int birds[BIRD_STATES]) {
    int i;
    for (i = 0; i < BIRD_STATES; i++) {
        int count;
        scene3dEntitiesAdvanceIn(es[i], dt);
        count = scene3dEntitiesBuildIn(es[i], out, max,
                                       tanks != NULL ? tanks[i] : NULL, NULL,
                                       bullets != NULL ? bullets[i] : NULL, om,
                                       NULL);
        birds[i] = countKind(out, count < max ? count : max, SCENE3D_MODEL_BIRD);
    }
}

/* A shell bursting in the middle of square (mx, my) for each state whose
 * bit is set in `to`, then `seconds` of nothing: the most birds each state
 * had in the air at once. */
static void birdsBang(Scene3dEntityState *es[BIRD_STATES], unsigned to, int mx,
                      int my, float seconds, const OverviewMap *om,
                      Scene3dPlacement *out, int max, int most[BIRD_STATES]) {
    struct screenBulletsObj bang;
    screenBullets list = &bang;
    const screenBullets *bullets[BIRD_STATES];
    int birds[BIRD_STATES], i, k;
    memset(&bang, 0, sizeof(bang));
    /* Listed by its square's corner: the middle is half a square on. */
    bang.mx = (BYTE)mx;
    bang.my = (BYTE)my;
    bang.frame = SHELL_EXPLOSION1;
    for (i = 0; i < BIRD_STATES; i++) {
        most[i] = 0;
        bullets[i] = (to & (1u << i)) ? &list : NULL;
    }
    for (k = 0; (float)k < seconds * 60.0f; k++) {
        birdsStep(es, NULL, k == 0 ? bullets : NULL, om, 1.0f / 60.0f, out, max,
                  birds);
        for (i = 0; i < BIRD_STATES; i++) {
            if (birds[i] > most[i]) most[i] = birds[i];
        }
    }
}

/* Nothing for `seconds`, in long steps. */
static void birdsWait(Scene3dEntityState *es[BIRD_STATES], float seconds,
                      const OverviewMap *om, Scene3dPlacement *out, int max) {
    int birds[BIRD_STATES], k;
    for (k = 0; (float)k < seconds * 10.0f; k++) {
        birdsStep(es, NULL, NULL, om, 0.1f, out, max, birds);
    }
}

static void birdsReset(Scene3dEntityState *es[BIRD_STATES],
                       const OverviewMap *om, Scene3dPlacement *out, int max) {
    int i;
    for (i = 0; i < BIRD_STATES; i++) scene3dEntitiesResetIn(es[i]);
    /* Long enough for every square to have been looked at in sight. */
    birdsWait(es, 1.5f, om, out, max);
}

int run_scene3d_entities_birds(void) {
    static Scene3dPlacement out[256];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dEntityState *es[BIRD_STATES];
    int most[BIRD_STATES], birds[BIRD_STATES];
    int i, x, y, k, area, found;
    /* Forest areas are 4 squares across; these are the middles of a row of
     * them, along y = 130. */
#define AREA_X(a) (4 * (a) + 2)

    UT_ASSERT(om != NULL);
    for (i = 0; i < BIRD_STATES; i++) {
        es[i] = scene3dEntityStateCreate();
        UT_ASSERT(es[i] != NULL);
        scene3dEntitiesSetWallClockIn(es[i], false);
        scene3dEntitiesSetQualityIn(es[i], SCENE3D_QUALITY_HIGH);
    }
    /* Forest everywhere but a strip of grass along y = 120..127, all in
     * sight. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->tile[x][y] = (y >= 120 && y < 128) ? GRASS : FOREST;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }

    /* The model: every wing beat and fade builds, and a faded bird is
     * see-through. */
    {
        Scene3dMesh m;
        scene3dMeshInit(&m);
        for (i = 0; i < SCENE3D_BIRD_PARAMS; i++) {
            float lo[3], hi[3];
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_BIRD, i, NULL));
            UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
            UT_ASSERT(hi[0] - lo[0] > 0.12f && hi[0] - lo[0] < 0.4f);
            UT_ASSERT((m.verts[0].rgba[3] == 255) == (i < SCENE3D_BIRD_FLAPS));
        }
        scene3dMeshFree(&m);
    }

    /* Only some areas hold birds: along a row, a shell in each area at High
     * puts up a flock of four to six in some and in none in others, and in
     * the same area at the same moment at Medium and Low, never any. */
    scene3dEntitiesSetQualityIn(es[1], SCENE3D_QUALITY_MEDIUM);
    scene3dEntitiesSetQualityIn(es[2], SCENE3D_QUALITY_LOW);
    birdsReset(es, om, out, 256);
    found = 0;
    {
        int empty = 0;
        for (area = 0; area < 24; area++) {
            birdsBang(es, 7u, AREA_X(area), 130, 1.2f, om, out, 256, most);
            UT_ASSERT(most[1] == 0 && most[2] == 0);
            if (most[0] > 0) {
                UT_ASSERT_MSG(most[0] >= 4 && most[0] <= 6, "%d birds", most[0]);
                found++;
            } else {
                empty++;
            }
            /* Gone again within four seconds. */
            birdsWait(es, 3.0f, om, out, 256);
            birdsStep(es, NULL, NULL, om, 1.0f / 60.0f, out, 256, birds);
            UT_ASSERT(birds[0] == 0);
        }
        UT_ASSERT_MSG(found >= 4 && empty >= 4, "%d areas with birds, %d without",
                      found, empty);
    }

    /* Ultra has all that High has: the same areas put up flocks. */
    scene3dEntitiesSetQualityIn(es[1], SCENE3D_QUALITY_ULTRA);
    scene3dEntitiesSetQualityIn(es[2], SCENE3D_QUALITY_HIGH);
    birdsReset(es, om, out, 256);
    found = 0;
    for (area = 0; area < 24; area++) {
        birdsBang(es, 3u, AREA_X(area), 130, 1.2f, om, out, 256, most);
        UT_ASSERT_MSG((most[1] > 0) == (most[0] > 0),
                      "area %d: %d birds at Ultra, %d at High", area, most[1],
                      most[0]);
        if (most[1] > 0) {
            UT_ASSERT_MSG(most[1] >= 4 && most[1] <= 6, "%d birds", most[1]);
            found++;
        }
        birdsWait(es, 3.0f, om, out, 256);
    }
    UT_ASSERT_MSG(found >= 4, "%d areas with birds at Ultra", found);
    scene3dEntitiesSetQualityIn(es[1], SCENE3D_QUALITY_HIGH);
    scene3dEntitiesSetQualityIn(es[2], SCENE3D_QUALITY_HIGH);

    /* An area a flock has left holds none for a minute, and then may again.
     * es[1] and es[2] keep the same clock and see nothing until the moment
     * each is asked whether the area holds birds then: an area whose answer
     * is yes at both moments is the test. */
    found = 0;
    for (area = 0; area < 40 && !found; area++) {
        int later[2], again[2];
        birdsReset(es, om, out, 256);
        birdsBang(es, 1u, AREA_X(area), 134, 1.2f, om, out, 256, most);
        if (most[0] == 0) continue;
        birdsWait(es, 30.0f, om, out, 256);
        birdsBang(es, 3u, AREA_X(area) + 1, 133, 1.2f, om, out, 256, most);
        later[0] = most[0];
        later[1] = most[1];
        birdsWait(es, 30.0f, om, out, 256);
        birdsBang(es, 5u, AREA_X(area) - 1, 135, 1.2f, om, out, 256, most);
        again[0] = most[0];
        again[1] = most[2];
        if (later[1] == 0 || again[1] == 0) continue;
        found = 1;
        UT_ASSERT_MSG(later[0] == 0, "%d birds 30 s after", later[0]);
        UT_ASSERT_MSG(again[0] > 0, "no birds a minute after");
    }
    UT_ASSERT(found);

    /* A tank seen to drive from the grass into the trees puts birds up; one
     * that comes into the lists already among the trees, from out of sight,
     * puts up none. es[1] has a shell burst there at the same moment, to say
     * whether the area holds birds. */
    found = 0;
    for (area = 0; area < 40 && !found; area++) {
        screenTanks seen, hidden;
        const screenTanks *tanks[BIRD_STATES];
        struct screenBulletsObj bang;
        screenBullets list = &bang;
        const screenBullets *bullets[BIRD_STATES];
        int first[BIRD_STATES] = { 0, 0, 0 };
        float tx = (float)AREA_X(area) + 0.5f;
        birdsReset(es, om, out, 256);
        memset(&bang, 0, sizeof(bang));
        bang.mx = (BYTE)AREA_X(area);
        bang.my = 128;
        bang.frame = SHELL_EXPLOSION1;
        tanks[0] = &seen;
        tanks[1] = NULL;
        tanks[2] = &hidden;
        bullets[0] = bullets[2] = NULL;
        for (k = 0; k < 60; k++) {
            /* South at 1.2 squares a second from z = 127.6: into the
             * forest at z = 128 a third of a second in. */
            aerialTank(&seen, tx, 127.6f + 0.02f * (float)k, PI_F, TANK_EVIL_8);
            aerialTank(&hidden, tx, 128.6f + 0.02f * (float)k, PI_F, TANK_EVIL_8);
            if (k < 30) hidden.numTanksScreen = 0;
            bullets[1] = k == 20 ? &list : NULL;
            birdsStep(es, tanks, bullets, om, 1.0f / 60.0f, out, 256, birds);
            for (i = 0; i < BIRD_STATES; i++) {
                if (birds[i] > first[i]) first[i] = birds[i];
            }
        }
        UT_ASSERT(first[2] == 0);
        if (first[1] == 0) continue;
        found = 1;
        UT_ASSERT_MSG(first[0] > 0, "no birds for a tank seen driving in");
    }
    UT_ASSERT(found);

    /* A tree felled in sight puts birds up too. */
    found = 0;
    for (area = 0; area < 40 && !found; area++) {
        birdsReset(es, om, out, 256);
        /* es[1] asks whether the area holds birds; es[0] sees the tree go
         * a moment later. */
        birdsBang(es, 2u, AREA_X(area), 138, 0.2f, om, out, 256, most);
        if (most[1] == 0) continue;
        found = 1;
        om->tile[AREA_X(area) + 1][137] = GRASS;
        om->generation++;
        birdsBang(es, 0u, 0, 0, 1.0f, om, out, 256, most);
        om->tile[AREA_X(area) + 1][137] = FOREST;
        om->generation++;
        UT_ASSERT_MSG(most[0] > 0, "no birds for a felled tree");
    }
    UT_ASSERT(found);

    /* At most three flocks in the air at once: shells in twenty areas at
     * the same moment. */
    birdsReset(es, om, out, 256);
    {
        struct screenBulletsObj bang[20];
        screenBullets list = &bang[0];
        const screenBullets *bullets[BIRD_STATES];
        bullets[0] = &list;
        bullets[1] = bullets[2] = NULL;
        memset(bang, 0, sizeof(bang));
        for (i = 0; i < 20; i++) {
            bang[i].mx = (BYTE)AREA_X(i);
            bang[i].my = 142;
            bang[i].frame = SHELL_EXPLOSION1;
            bang[i].next = i < 19 ? &bang[i + 1] : NULL;
        }
        most[0] = 0;
        for (k = 0; k < 60; k++) {
            birdsStep(es, NULL, k == 0 ? bullets : NULL, om, 1.0f / 60.0f, out,
                      256, birds);
            if (birds[0] > most[0]) most[0] = birds[0];
        }
        UT_ASSERT_MSG(most[0] >= 12 && most[0] <= 18, "%d birds", most[0]);
    }

    /* A pause, the effects going off, and a reset (a jump in a recording)
     * each end the flocks in the air; a host that has no birds gets none. */
    for (i = 0; i < 4; i++) {
        int any = 0;
        found = 0;
        for (area = 0; area < 40 && !found; area++) {
            birdsReset(es, om, out, 256);
            if (i == 3) scene3dEntitiesSetBirdsIn(es[0], false);
            birdsBang(es, 3u, AREA_X(area), 146, 0.5f, om, out, 256, most);
            if (most[1] == 0) continue;
            found = 1;
            any = most[0];
            if (i == 0) scene3dEntitiesNoteGapIn(es[0]);
            if (i == 1) scene3dEntitiesSetEffectsIn(es[0], false);
            if (i == 2) scene3dEntitiesResetIn(es[0]);
            birdsStep(es, NULL, NULL, om, 1.0f / 60.0f, out, 256, birds);
            UT_ASSERT_MSG(birds[0] == 0, "case %d: %d birds", i, birds[0]);
            UT_ASSERT(birds[1] > 0);
            scene3dEntitiesSetEffectsIn(es[0], true);
            birdsStep(es, NULL, NULL, om, 1.0f / 60.0f, out, 256, birds);
            UT_ASSERT_MSG(birds[0] == 0, "case %d: %d birds after", i, birds[0]);
            scene3dEntitiesSetBirdsIn(es[0], true);
        }
        UT_ASSERT(found);
        UT_ASSERT((any > 0) == (i != 3));
    }

#undef AREA_X
    for (i = 0; i < BIRD_STATES; i++) scene3dEntityStateDestroy(es[i]);
    free(om);
    return 0;
}

/* ---- smoke from a damaged tank ---- */

/* Tanks standing still at the middles of squares, each with its frame and
 * player. */
static void smokeTanks(screenTanks *tanks, int count, const float (*at)[2],
                       const uint8_t *frame, const uint8_t *player) {
    int i;
    memset(tanks, 0, sizeof(*tanks));
    tanks->numTanksScreen = (BYTE)count;
    for (i = 0; i < count; i++) {
        float cx = at[i][0] - 0.5f, cz = at[i][1] - 0.5f;
        tanks->pos[i].mx = (BYTE)floorf(cx);
        tanks->pos[i].my = (BYTE)floorf(cz);
        tanks->pos[i].wx = (BYTE)((cx - floorf(cx)) * 256.0f);
        tanks->pos[i].wy = (BYTE)((cz - floorf(cz)) * 256.0f);
        tanks->pos[i].frame = frame[i];
        tanks->pos[i].playerNum = player[i];
    }
}

/* What smoke from damage there is in one build: how many puffs, how many
 * within a square and a half of (nearX, nearZ) across the ground, the
 * lowest one's height, and their mean brightness. A standing tank's only
 * other puffs are its exhaust, which is told by its colour. */
typedef struct SmokeCount {
    int   puffs, beside;
    float lowest, shade;
} SmokeCount;

static SmokeCount smokeCount(const Scene3dPlacement *out, int count,
                             float nearX, float nearZ) {
    static const uint8_t kExhaust[3] = { 62, 60, 60 };
    SmokeCount c;
    int i;
    memset(&c, 0, sizeof(c));
    c.lowest = 100.0f;
    for (i = 0; i < count; i++) {
        const Scene3dPlacement *p = &out[i];
        float dx = p->pos[0] - nearX, dz = p->pos[2] - nearZ;
        if (p->kind != SCENE3D_MODEL_PUFF || memcmp(p->rgba, kExhaust, 3) == 0) {
            continue;
        }
        c.puffs++;
        if (dx * dx + dz * dz < 1.5f * 1.5f) c.beside++;
        if (p->pos[1] < c.lowest) c.lowest = p->pos[1];
        c.shade += (float)(p->rgba[0] + p->rgba[1] + p->rgba[2]) / 3.0f;
    }
    if (c.puffs > 0) c.shade /= (float)c.puffs;
    return c;
}

/* `seconds` of builds a sixtieth of a second apart, and what smoke there is
 * at the end, near (nearX, nearZ). */
static SmokeCount smokeRun(Scene3dEntityState *es, const screenTanks *tanks,
                           const OverviewMap *om, float seconds, float nearX,
                           float nearZ, Scene3dPlacement *out, int max) {
    int count = 0, k;
    for (k = 0; (float)k < seconds * 60.0f; k++) {
        scene3dEntitiesAdvanceIn(es, 1.0f / 60.0f);
        count = scene3dEntitiesBuildIn(es, out, max, tanks, NULL, NULL, om, NULL);
    }
    return smokeCount(out, count < max ? count : max, nearX, nearZ);
}

int run_scene3d_entities_smoke(void) {
    static const float kAt[2][2] = { { 20.5f, 40.5f }, { 30.5f, 40.5f } };
    static const uint8_t kFrame[2] = { TANK_EVIL_0, TANK_GOOD_0 };
    static const uint8_t kPlayer[2] = { 3, 5 };
    static const float kLevels[4] = { 0.30f, 0.50f, 0.75f, 0.95f };
    Scene3dEntityState *es = scene3dEntityStateCreate();
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dPlacement out[400];
    float damage[MAX_TANKS];
    screenTanks tanks;
    SmokeCount c, last;
    int i;

    UT_ASSERT(es != NULL && om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    scene3dEntitiesSetWallClockIn(es, false);
    smokeTanks(&tanks, 1, kAt, kFrame, kPlayer);
    for (i = 0; i < MAX_TANKS; i++) damage[i] = SCENE3D_DAMAGE_UNKNOWN;

    /* Nothing said, unknown, whole or only scratched: no smoke. */
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs with nothing said", c.puffs);
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs for unknown", c.puffs);
    damage[3] = 0.0f;
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs for a whole tank", c.puffs);
    damage[3] = SCENE3D_SMOKE_FROM - 0.02f;
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs below the start", c.puffs);
    /* A count that leaves the player out says nothing of it. */
    damage[3] = 0.9f;
    scene3dEntitiesSetDamageIn(es, damage, 3);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs for a player past the count",
                  c.puffs);

    /* Hurt: smoke, more of it and darker the worse, from over the hull. */
    memset(&last, 0, sizeof(last));
    last.shade = 1000.0f;
    for (i = 0; i < 4; i++) {
        damage[3] = kLevels[i];
        scene3dEntitiesResetIn(es);
        scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
        c = smokeRun(es, &tanks, om, 3.0f, kAt[0][0], kAt[0][1], out, 400);
        UT_ASSERT_MSG(c.puffs > last.puffs, "damage %.2f: %d puffs, %d before",
                      kLevels[i], c.puffs, last.puffs);
        UT_ASSERT_MSG(c.shade <= last.shade + 0.5f, "damage %.2f: shade %.0f, %.0f before",
                      kLevels[i], c.shade, last.shade);
        UT_ASSERT(c.beside == c.puffs);
        UT_ASSERT_MSG(c.lowest > 0.25f, "lowest puff at %.2f", c.lowest);
        last = c;
    }
    UT_ASSERT(last.shade < 100.0f);

    /* None at low quality, even what was in the air already. */
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_LOW);
    c = smokeRun(es, &tanks, om, 1.0f / 60.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs at low quality", c.puffs);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs at low quality", c.puffs);
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_DEFAULT);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT(c.puffs > 5);

    /* A pause takes what is in the air away: the build after it has at most
     * the one puff it starts again with. So do the effects going off. */
    scene3dEntitiesNoteGapIn(es);
    c = smokeRun(es, &tanks, om, 1.0f / 60.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs <= 1, "%d puffs after a pause", c.puffs);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT(c.puffs > 5);
    scene3dEntitiesSetEffectsIn(es, false);
    c = smokeRun(es, &tanks, om, 1.0f / 60.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs with the effects off", c.puffs);
    scene3dEntitiesSetEffectsIn(es, true);
    c = smokeRun(es, &tanks, om, 1.0f / 60.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs <= 1, "%d puffs with the effects back", c.puffs);

    /* A reset forgets what was said, and so does saying NULL. */
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT(c.puffs > 5);
    scene3dEntitiesResetIn(es);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs after a reset", c.puffs);
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT(c.puffs > 5);
    scene3dEntitiesSetDamageIn(es, NULL, 0);
    c = smokeRun(es, &tanks, om, 2.5f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs after NULL", c.puffs);

    /* A tank that leaves the lists, as a dead one does, makes no more, and
     * what it left blows away. */
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT(c.puffs > 5);
    c = smokeRun(es, NULL, om, 2.5f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs for a tank gone", c.puffs);

    /* The list a game gives (scene3dDamageOwnTank): the player's own entry
     * alone, from its own armour; nothing for anyone else, and nothing at
     * all for no player or no full armour. */
    scene3dDamageOwnTank(damage, 3, 4, 40);
    for (i = 0; i < MAX_TANKS; i++) {
        UT_ASSERT(i == 3 ? fabsf(damage[i] - 0.9f) < 1e-6f
                         : damage[i] == SCENE3D_DAMAGE_UNKNOWN);
    }
    scene3dDamageOwnTank(damage, 3, 60, 40);
    UT_ASSERT(damage[3] == 0.0f);
    scene3dDamageOwnTank(damage, 3, 35, 40);
    UT_ASSERT(damage[3] < SCENE3D_SMOKE_FROM); /* one shell: no smoke */
    scene3dDamageOwnTank(damage, 3, 30, 40);
    UT_ASSERT(damage[3] >= SCENE3D_SMOKE_FROM); /* two: smoke */
    scene3dDamageOwnTank(damage, -1, 4, 40);
    for (i = 0; i < MAX_TANKS; i++) UT_ASSERT(damage[i] == SCENE3D_DAMAGE_UNKNOWN);
    scene3dDamageOwnTank(damage, MAX_TANKS, 4, 40);
    for (i = 0; i < MAX_TANKS; i++) UT_ASSERT(damage[i] == SCENE3D_DAMAGE_UNKNOWN);
    scene3dDamageOwnTank(damage, 3, 4, 0);
    for (i = 0; i < MAX_TANKS; i++) UT_ASSERT(damage[i] == SCENE3D_DAMAGE_UNKNOWN);

    /* Two tanks, as hurt as each other, with a game's list for player 3:
     * only player 3's tank smokes, nothing round the other. */
    smokeTanks(&tanks, 2, kAt, kFrame, kPlayer);
    scene3dEntitiesResetIn(es);
    scene3dDamageOwnTank(damage, 3, 4, 40);
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.0f, kAt[1][0], kAt[1][1], out, 400);
    UT_ASSERT_MSG(c.puffs > 5 && c.beside == 0, "%d puffs, %d by the other",
                  c.puffs, c.beside);
    c = smokeRun(es, &tanks, om, 1.0f / 60.0f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT(c.beside == c.puffs);
    /* The setting off: the game gives no player, and the smoke stops. */
    scene3dDamageOwnTank(damage, -1, 4, 40);
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    c = smokeRun(es, &tanks, om, 2.5f, kAt[0][0], kAt[0][1], out, 400);
    UT_ASSERT_MSG(c.puffs == 0, "%d puffs with the setting off", c.puffs);
    scene3dDamageOwnTank(damage, 3, 4, 40);

    /* On a boat: from over the deck. */
    {
        static const uint8_t kBoat[1] = { TANK_EVILBOAT_0 };
        memset(om->tile, RIVER_SOLID, sizeof(om->tile));
        smokeTanks(&tanks, 1, kAt, kBoat, kPlayer);
        scene3dEntitiesResetIn(es);
        scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
        c = smokeRun(es, &tanks, om, 2.0f, kAt[0][0], kAt[0][1], out, 400);
        UT_ASSERT(c.puffs > 5 && c.beside == c.puffs);
        UT_ASSERT_MSG(c.lowest > SCENE3D_RIVER_LEVEL + SCENE3D_BOAT_DECK_HEIGHT +
                                     0.25f,
                      "lowest puff at %.2f", c.lowest);
    }

    scene3dEntityStateDestroy(es);
    free(om);
    return 0;
}

/* ---- where things go on the models ----
 *
 * A skin's [Scene3d] section may say where on its own tank, boat and base the
 * view puts things (Scene3dFixedPoints). Each placement that reads them is
 * built twice, once with the built-in points and once with others, and must
 * move by exactly the difference; where the game has a thing on the map must
 * not move at all. */

/* Points far from the built-in ones in every way. */
static void oddPoints(Scene3dFixedPoints *p) {
    scene3dFixedPointsBuiltIn(p);
    p->muzzleHeight = 0.52f;
    p->muzzleAhead = 0.70f;
    p->aerialX = 0.20f;
    p->aerialZ = -0.10f;
    p->aerialFoot = 0.45f;
    p->exhaustX = 0.25f;
    p->exhaustZ = 0.10f;
    p->exhaustHeight = 0.05f;
    p->smokeZ = -0.20f;
    p->smokeHeight = 0.55f;
    p->boatDeck = 0.25f;
    p->beamFoot = 0.40f;
}

/* A shell fired by the one tank in the list, standing facing east at the
 * middle of square (30, 40), on a boat or not: the build with the shell, as
 * entitiesEffects makes it. */
static int pointsShot(Scene3dEntityState *es, const OverviewMap *om,
                      bool boat, Scene3dPlacement *out, int max) {
    screenTanks tanks;
    struct screenBulletsObj shell;
    screenBullets bullets = &shell;
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 30;
    tanks.pos[0].my = 40;
    tanks.pos[0].angle = BRADIANS_EAST;
    tanks.pos[0].frame = (BYTE)(TANK_SELF_4 + (boat ? TANK_BOAT_ADD : 0));
    tanks.pos[0].playerNum = 2;
    memset(&shell, 0, sizeof(shell));
    shell.mx = 31;
    shell.my = 40;
    shell.wy = 128;
    shell.frame = SHELL_DIR4;
    scene3dEntitiesResetIn(es);
    scene3dEntitiesBuildIn(es, out, max, &tanks, NULL, NULL, om, NULL);
    return scene3dEntitiesBuildIn(es, out, max, &tanks, NULL, &bullets, om,
                                  NULL);
}

static const Scene3dPlacement *findKind(const Scene3dPlacement *out, int count,
                                        int kind) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == kind) return &out[i];
    }
    return NULL;
}

/* The muzzle flash and a shell in flight. */
static int pointsFlash(Scene3dEntityState *es, const OverviewMap *om) {
    Scene3dFixedPoints odd;
    Scene3dPlacement a[32], b[32];
    const Scene3dPlacement *flashA, *flashB, *shellA, *shellB, *tankA;
    int countA, countB, boat;

    oddPoints(&odd);
    for (boat = 0; boat < 2; boat++) {
        float deckA = boat ? SCENE3D_BOAT_DECK_HEIGHT : 0.0f;
        float deckB = boat ? odd.boatDeck : 0.0f;
        scene3dEntitiesSetPointsIn(es, NULL);
        countA = pointsShot(es, om, boat != 0, a, 32);
        scene3dEntitiesSetPointsIn(es, &odd);
        countB = pointsShot(es, om, boat != 0, b, 32);
        UT_ASSERT(countA == countB);
        tankA = &a[0];
        UT_ASSERT(tankA->kind == (boat ? SCENE3D_MODEL_TANK_BOAT
                                       : SCENE3D_MODEL_TANK));
        flashA = findKind(a, countA, SCENE3D_MODEL_MUZZLE_FLASH);
        flashB = findKind(b, countB, SCENE3D_MODEL_MUZZLE_FLASH);
        shellA = findKind(a, countA, SCENE3D_MODEL_SHELL);
        shellB = findKind(b, countB, SCENE3D_MODEL_SHELL);
        UT_ASSERT(flashA != NULL && flashB != NULL);
        UT_ASSERT(shellA != NULL && shellB != NULL);
        /* Facing east, the muzzle is the tank's middle plus how far ahead,
         * up by the deck and the muzzle's height. */
        UT_ASSERT(fabsf(flashA->pos[0] - (tankA->pos[0] + SCENE3D_MUZZLE_AHEAD)) <
                  1e-4f);
        UT_ASSERT(fabsf(flashB->pos[0] - (tankA->pos[0] + odd.muzzleAhead)) <
                  1e-4f);
        UT_ASSERT(fabsf(flashA->pos[1] - (tankA->pos[1] + deckA +
                                          SCENE3D_TANK_MUZZLE_HEIGHT)) < 1e-4f);
        UT_ASSERT(fabsf(flashB->pos[1] - (tankA->pos[1] + deckB +
                                          odd.muzzleHeight)) < 1e-4f);
        UT_ASSERT(fabsf(flashA->pos[2] - flashB->pos[2]) < 1e-6f);
        /* The shell is where the game lists it, drawn at the muzzle's
         * height. */
        UT_ASSERT(shellA->pos[0] == shellB->pos[0]);
        UT_ASSERT(shellA->pos[2] == shellB->pos[2]);
        UT_ASSERT(shellA->pos[0] == 31.0f && shellA->pos[2] == 40.5f);
        UT_ASSERT(shellA->pos[1] == SCENE3D_SHELL_HEIGHT);
        UT_ASSERT(shellB->pos[1] == odd.muzzleHeight);
        /* Nothing else moves: every tank is where it was. */
        UT_ASSERT(memcmp(a[0].pos, b[0].pos, sizeof(a[0].pos)) == 0);
    }
    return 0;
}

/* The aerial: where its foot is, on a boat or not, and none at all. */
static int pointsAerial(Scene3dEntityState *es, const OverviewMap *om) {
    Scene3dFixedPoints odd;
    Scene3dPlacement out[32];
    Scene3dAerialPiece piece[SCENE3D_AERIAL_PIECES];
    float foot[4];
    int boat;

    oddPoints(&odd);
    for (boat = 0; boat < 2; boat++) {
        const Scene3dPlacement *p;
        float deck = boat ? odd.boatDeck : 0.0f;
        int count;
        scene3dEntitiesSetPointsIn(es, &odd);
        count = pointsShot(es, om, boat != 0, out, 32);
        /* Stood straight, as a tank's aerial is on its first build. */
        p = findKind(out, count, boat ? SCENE3D_MODEL_TANK_BOAT
                                      : SCENE3D_MODEL_TANK);
        UT_ASSERT(p != NULL);
        {
            Scene3dPlacement still = *p;
            still.aerial[0] = still.aerial[1] = 0.0f;
            still.pitch = still.roll = 0.0f;
            UT_ASSERT(scene3dEntityAerialIn(es, &still, piece) ==
                      SCENE3D_AERIAL_PIECES);
            scene3dMatTransform(foot, piece[0].model, 0.0f, 0.0f, 0.0f, 1.0f);
            /* Facing east: the model's x (its right) is south, +z, and its z
             * (behind it) is west, -x. */
            UT_ASSERT(fabsf(foot[0] - (still.pos[0] - odd.aerialZ)) < 1e-4f);
            UT_ASSERT(fabsf(foot[2] - (still.pos[2] + odd.aerialX)) < 1e-4f);
            UT_ASSERT(fabsf(foot[1] - (still.pos[1] + deck + odd.aerialFoot)) <
                      1e-4f);
        }
        /* With no aerial there is nothing to draw. */
        odd.aerial = false;
        scene3dEntitiesSetPointsIn(es, &odd);
        UT_ASSERT(scene3dEntityAerialIn(es, p, piece) == 0);
        odd.aerial = true;
    }
    /* NULL puts the built-in points back: the aerial on the engine deck. */
    scene3dEntitiesSetPointsIn(es, NULL);
    pointsShot(es, om, false, out, 32);
    {
        Scene3dPlacement still = out[0];
        still.aerial[0] = still.aerial[1] = 0.0f;
        still.pitch = still.roll = 0.0f;
        UT_ASSERT(scene3dEntityAerialIn(es, &still, piece) ==
                  SCENE3D_AERIAL_PIECES);
        scene3dMatTransform(foot, piece[0].model, 0.0f, 0.0f, 0.0f, 1.0f);
        UT_ASSERT(fabsf(foot[0] - (still.pos[0] - SCENE3D_AERIAL_Z)) < 1e-4f);
        UT_ASSERT(fabsf(foot[1] - (still.pos[1] + SCENE3D_AERIAL_FOOT)) < 1e-4f);
    }
    return 0;
}

/* A hurt tank standing still facing north at the middle of (30, 40) for a
 * second and a half of builds, at high quality, so that it puffs exhaust and
 * smokes. Returns the last build's count. */
static int pointsPuffs(Scene3dEntityState *es, const OverviewMap *om,
                       bool boat, Scene3dPlacement *out, int max) {
    screenTanks tanks;
    float damage[MAX_TANKS];
    int i, count = 0;
    for (i = 0; i < MAX_TANKS; i++) damage[i] = SCENE3D_DAMAGE_UNKNOWN;
    damage[2] = 1.0f;
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 30;
    tanks.pos[0].my = 40;
    tanks.pos[0].angle = 0;
    tanks.pos[0].frame = (BYTE)(TANK_SELF_0 + (boat ? TANK_BOAT_ADD : 0));
    tanks.pos[0].playerNum = 2;
    scene3dEntitiesResetIn(es);
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_HIGH);
    scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
    for (i = 0; i < 90; i++) {
        scene3dEntitiesAdvanceIn(es, 1.0f / 60.0f);
        count = scene3dEntitiesBuildIn(es, out, max, &tanks, NULL, NULL, om,
                                       NULL);
    }
    return count;
}

static bool isExhaust(const Scene3dPlacement *p) {
    return p->kind == SCENE3D_MODEL_PUFF && p->rgba[0] == 62 &&
           p->rgba[1] == 60 && p->rgba[2] == 60;
}

static bool isHurtSmoke(const Scene3dPlacement *p) {
    return p->kind == SCENE3D_MODEL_PUFF && p->rgba[0] == 46 &&
           p->rgba[1] == 44 && p->rgba[2] == 43;
}

/* Exhaust and a damaged tank's smoke: the same puffs, made by the same
 * random draws, moved by the difference in the points. */
static int pointsSmoke(Scene3dEntityState *es, const OverviewMap *om) {
    Scene3dFixedPoints odd, builtIn;
    Scene3dPlacement *a = (Scene3dPlacement *)calloc(256, sizeof(*a));
    Scene3dPlacement *b = (Scene3dPlacement *)calloc(256, sizeof(*b));
    int countA, countB, i, exhaust = 0, smoke = 0, boat;

    UT_ASSERT(a != NULL && b != NULL);
    oddPoints(&odd);
    scene3dFixedPointsBuiltIn(&builtIn);
    for (boat = 0; boat < 2; boat++) {
        float deckA = boat ? builtIn.boatDeck : 0.0f;
        float deckB = boat ? odd.boatDeck : 0.0f;
        scene3dEntitiesSetPointsIn(es, NULL);
        countA = pointsPuffs(es, om, boat != 0, a, 256);
        scene3dEntitiesSetPointsIn(es, &odd);
        countB = pointsPuffs(es, om, boat != 0, b, 256);
        UT_ASSERT(countA == countB && countA < 256);
        for (i = 0; i < countA; i++) {
            UT_ASSERT(a[i].kind == b[i].kind);
            if (isExhaust(&a[i])) {
                /* Facing north: the pipes are either side in x, behind the
                 * middle is +z. Which side is the same random draw. */
                float side = a[i].pos[0] < a[0].pos[0] ? -1.0f : 1.0f;
                UT_ASSERT(!boat);
                UT_ASSERT(isExhaust(&b[i]));
                UT_ASSERT(fabsf((b[i].pos[0] - a[i].pos[0]) -
                                side * (odd.exhaustX - builtIn.exhaustX)) <
                          1e-3f);
                UT_ASSERT(fabsf((b[i].pos[2] - a[i].pos[2]) -
                                (odd.exhaustZ - builtIn.exhaustZ)) < 1e-3f);
                UT_ASSERT(fabsf((b[i].pos[1] - a[i].pos[1]) -
                                (odd.exhaustHeight - builtIn.exhaustHeight)) <
                          1e-3f);
                exhaust++;
            } else if (isHurtSmoke(&a[i])) {
                UT_ASSERT(isHurtSmoke(&b[i]));
                UT_ASSERT(fabsf(b[i].pos[0] - a[i].pos[0]) < 1e-3f);
                UT_ASSERT(fabsf((b[i].pos[2] - a[i].pos[2]) -
                                (odd.smokeZ - builtIn.smokeZ)) < 1e-3f);
                UT_ASSERT(fabsf((b[i].pos[1] - a[i].pos[1]) -
                                (deckB + odd.smokeHeight - deckA -
                                 builtIn.smokeHeight)) < 1e-3f);
                smoke++;
            }
        }
    }
    UT_ASSERT(exhaust > 0);
    UT_ASSERT(smoke > 0);

    /* A tank with no exhaust puffs none, and still smokes. */
    odd.exhaust = false;
    scene3dEntitiesSetPointsIn(es, &odd);
    countB = pointsPuffs(es, om, false, b, 256);
    exhaust = smoke = 0;
    for (i = 0; i < countB; i++) {
        if (isExhaust(&b[i])) exhaust++;
        if (isHurtSmoke(&b[i])) smoke++;
    }
    UT_ASSERT(exhaust == 0 && smoke > 0);
    free(a);
    free(b);
    return 0;
}

/* A tank lost on a boat: the wreck on the sinking boat's deck. */
static int pointsSinking(Scene3dEntityState *es, const OverviewMap *om) {
    Scene3dFixedPoints odd;
    Scene3dPlacement out[64];
    screenTanks tanks;
    const Scene3dPlacement *wreck, *hull;
    int count;

    oddPoints(&odd);
    scene3dEntitiesSetPointsIn(es, &odd);
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 30;
    tanks.pos[0].my = 40;
    tanks.pos[0].frame = (BYTE)(TANK_SELF_0 + TANK_BOAT_ADD);
    tanks.pos[0].playerNum = 2;
    scene3dEntitiesResetIn(es);
    scene3dEntitiesBuildIn(es, out, 64, NULL, NULL, NULL, om, NULL);
    scene3dEntitiesNoteSelfAliveIn(es, true);
    scene3dEntitiesBuildIn(es, out, 64, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    scene3dEntitiesAdvanceIn(es, 0.05f);
    scene3dEntitiesNoteSelfAliveIn(es, false);
    count = scene3dEntitiesBuildIn(es, out, 64, &tanks, NULL, NULL, om, NULL);
    wreck = findKind(out, count, SCENE3D_MODEL_WRECK);
    hull = findKind(out, count, SCENE3D_MODEL_BOAT);
    UT_ASSERT(wreck != NULL && hull != NULL);
    UT_ASSERT(fabsf(wreck->pos[1] - hull->pos[1] -
                    odd.boatDeck * cosf(wreck->pitch)) < 1e-4f);
    return 0;
}

int run_scene3d_entities_points(void) {
    Scene3dEntityState *es = scene3dEntityStateCreate();
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dFixedPoints builtIn;
    int rc;

    UT_ASSERT(es != NULL && om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesLeanInMatrixIn(es, true);

    /* The built-in points are the constants the built-in models are made
     * round. */
    scene3dFixedPointsBuiltIn(&builtIn);
    UT_ASSERT(builtIn.muzzleHeight == SCENE3D_TANK_MUZZLE_HEIGHT);
    UT_ASSERT(builtIn.muzzleAhead == SCENE3D_MUZZLE_AHEAD);
    UT_ASSERT(builtIn.aerialX == SCENE3D_AERIAL_X);
    UT_ASSERT(builtIn.aerialZ == SCENE3D_AERIAL_Z);
    UT_ASSERT(builtIn.aerialFoot == SCENE3D_AERIAL_FOOT);
    UT_ASSERT(builtIn.boatDeck == SCENE3D_BOAT_DECK_HEIGHT);
    UT_ASSERT(builtIn.beamFoot == SCENE3D_BEAM_FOOT);
    UT_ASSERT(builtIn.flagScale == 1.0f);
    UT_ASSERT(builtIn.aerial && builtIn.exhaust);

    rc = pointsFlash(es, om);
    if (rc == 0) rc = pointsAerial(es, om);
    if (rc == 0) rc = pointsSmoke(es, om);
    if (rc == 0) rc = pointsSinking(es, om);

    /* A reset keeps what the host said. */
    if (rc == 0) {
        Scene3dFixedPoints odd;
        Scene3dPlacement out[32];
        const Scene3dPlacement *flash;
        int count;
        oddPoints(&odd);
        scene3dEntitiesSetPointsIn(es, &odd);
        count = pointsShot(es, om, false, out, 32); /* resets first */
        flash = findKind(out, count, SCENE3D_MODEL_MUZZLE_FLASH);
        if (flash == NULL ||
            fabsf(flash->pos[1] - (out[0].pos[1] + odd.muzzleHeight)) > 1e-4f) {
            rc = -1;
        }
    }
    scene3dEntityStateDestroy(es);
    free(om);
    UT_ASSERT_MSG(rc == 0, "a placement did not follow the points");
    return 0;
}

/* The thinning of the player's own damage smoke with the eye close to the
 * tank (scene3dOwnSmokeCut): none from the clear distance out, whatever the
 * damage, the most from the thinnest distance in, growing steadily between,
 * and more for a worse hurt tank. */
int run_scene3d_entities_own_smoke(void) {
    static const float kShares[3] = { 0.0f, 0.5f, 1.0f };
    float last = 2.0f, d;
    int i;

    for (i = 0; i < 3; i++) {
        float s = kShares[i];
        float most = SCENE3D_OWN_SMOKE_CUT_LEAST +
                     (SCENE3D_OWN_SMOKE_CUT_MOST - SCENE3D_OWN_SMOKE_CUT_LEAST) * s;
        UT_ASSERT_MSG(scene3dOwnSmokeCut(SCENE3D_OWN_SMOKE_CLEAR_FROM, s) == 0.0f,
                      "thinned at the clear distance, share %.2f", s);
        /* Every step further out than the rig's own distance. */
        UT_ASSERT(scene3dOwnSmokeCut(6.7f, s) == 0.0f);
        UT_ASSERT(scene3dOwnSmokeCut(11.0f, s) == 0.0f);
        UT_ASSERT(scene3dOwnSmokeCut(1000.0f, s) == 0.0f);
        UT_ASSERT(scene3dOwnSmokeCut(NAN, s) == 0.0f);
        /* The rig's own distance, the two nearer steps, and the eye on top
           of the tank. */
        UT_ASSERT(fabsf(scene3dOwnSmokeCut(SCENE3D_OWN_SMOKE_THINNEST, s) -
                        most) < 1e-5f);
        UT_ASSERT(fabsf(scene3dOwnSmokeCut(4.4f, s) - most) < 1e-5f);
        UT_ASSERT(fabsf(scene3dOwnSmokeCut(1.4f, s) - most) < 1e-5f);
        UT_ASSERT(fabsf(scene3dOwnSmokeCut(0.0f, s) - most) < 1e-5f);
    }
    /* Eased in steadily as the eye comes in, never more than the most. */
    for (d = SCENE3D_OWN_SMOKE_CLEAR_FROM; d >= SCENE3D_OWN_SMOKE_THINNEST - 0.2f;
         d -= 0.05f) {
        float c = scene3dOwnSmokeCut(d, 1.0f);
        UT_ASSERT_MSG(c >= 0.0f && c <= SCENE3D_OWN_SMOKE_CUT_MOST + 1e-6f,
                      "%.3f thinned by %.3f", d, c);
        UT_ASSERT_MSG(last > 1.5f || c >= last, "%.3f thinned less", d);
        last = c;
    }
    /* Halfway in, partly thinned. */
    d = 0.5f * (SCENE3D_OWN_SMOKE_THINNEST + SCENE3D_OWN_SMOKE_CLEAR_FROM);
    UT_ASSERT(scene3dOwnSmokeCut(d, 1.0f) > 0.2f &&
              scene3dOwnSmokeCut(d, 1.0f) < 0.45f);
    /* Darker smoke is thinned more; a share out of range is held to 0..1. */
    UT_ASSERT(scene3dOwnSmokeCut(2.0f, 1.0f) > scene3dOwnSmokeCut(2.0f, 0.0f));
    UT_ASSERT(scene3dOwnSmokeCut(2.0f, -1.0f) == scene3dOwnSmokeCut(2.0f, 0.0f));
    UT_ASSERT(scene3dOwnSmokeCut(2.0f, 3.0f) == scene3dOwnSmokeCut(2.0f, 1.0f));
    return 0;
}

/* A point given from a tank at `tank` facing `heading`: `ahead` squares the
 * way it faces, `side` to its right and `up` over it. */
static float *ownSmokeAt(float p[3], const float tank[3], float heading,
                         float ahead, float side, float up) {
    float fx = sinf(heading), fz = -cosf(heading);
    p[0] = tank[0] + fx * ahead - fz * side;
    p[1] = tank[1] + up;
    p[2] = tank[2] + fz * ahead + fx * side;
    return p;
}

/* How the player's own damage smoke is cleared from where the gun points
 * (scene3dOwnSmokeAimCut), with the eye where the chase camera has it,
 * behind and over a tank facing each of several ways: smoke on the engine
 * deck, beside the tank, trailing behind it, high against the sky or behind
 * the eye is left; smoke risen over the tank or lying on the ground ahead of
 * the gun is cleared; the band's edges ease, and a bigger puff is cleared
 * from further off the line. Then a hurt tank's smoke in builds: none of the
 * player's own is drawn over the band, some of it is still drawn, and
 * another tank's smoke seen the same way is not cleared. */
int run_scene3d_entities_own_smoke_aim(void) {
    static const float kHeadings[4] = { 0.0f, 1.2f, PI_F, -2.0f };
    float p[3];
    int h, i;

    for (h = 0; h < 4; h++) {
        float hd = kHeadings[h];
        float tank[3] = { 20.5f, 0.3f, 40.5f }, eye[3];
        float a;
        ownSmokeAt(eye, tank, hd, -3.4f, 0.0f, 2.85f);
#define AIM_CUT(ahead, side, up, r) \
    scene3dOwnSmokeAimCut(eye, tank, hd, ownSmokeAt(p, tank, hd, ahead, side, up), r)
        UT_ASSERT_MSG(AIM_CUT(-0.3f, 0.0f, 0.35f, 0.3f) == 0.0f,
                      "heading %.2f: deck smoke cleared", hd);
        UT_ASSERT_MSG(AIM_CUT(-0.3f, 0.0f, 1.5f, 0.3f) > 0.99f,
                      "heading %.2f: smoke risen over the tank left", hd);
        UT_ASSERT(AIM_CUT(-0.3f, 0.2f, 1.1f, 0.3f) > 0.99f);
        UT_ASSERT(AIM_CUT(4.0f, 0.0f, 0.3f, 0.0f) > 0.99f);
        UT_ASSERT(AIM_CUT(7.5f, 0.5f, 0.3f, 0.0f) > 0.99f);
        /* Beside, behind, against the sky, past the band, behind the eye. */
        UT_ASSERT(AIM_CUT(0.0f, 2.5f, 0.6f, 0.3f) == 0.0f);
        UT_ASSERT(AIM_CUT(3.0f, -3.0f, 0.3f, 0.3f) == 0.0f);
        UT_ASSERT(AIM_CUT(-1.5f, 0.0f, 0.6f, 0.3f) == 0.0f);
        UT_ASSERT(AIM_CUT(-0.3f, 0.0f, 3.5f, 0.3f) == 0.0f);
        UT_ASSERT(AIM_CUT(14.0f, 0.0f, 0.3f, 0.3f) == 0.0f);
        UT_ASSERT(AIM_CUT(-5.0f, 0.0f, 1.0f, 0.3f) == 0.0f);
        /* Halfway across the soft edge, partly cleared. */
        a = AIM_CUT(4.0f, SCENE3D_OWN_AIM_HALF + 0.5f * SCENE3D_OWN_AIM_SOFT,
                    SCENE3D_OWN_AIM_UP, 0.0f);
        UT_ASSERT_MSG(a > 0.3f && a < 0.7f, "heading %.2f: edge %.3f", hd, a);
        /* A bigger puff reaches the band from further off the line. */
        UT_ASSERT(AIM_CUT(4.0f, SCENE3D_OWN_AIM_HALF + SCENE3D_OWN_AIM_SOFT + 0.2f,
                          SCENE3D_OWN_AIM_UP, 0.0f) == 0.0f);
        UT_ASSERT(AIM_CUT(4.0f, SCENE3D_OWN_AIM_HALF + SCENE3D_OWN_AIM_SOFT + 0.2f,
                          SCENE3D_OWN_AIM_UP, 0.5f) > 0.2f);
        /* Never outside 0..1 anywhere round the tank. */
        for (i = 0; i < 400; i++) {
            float c = AIM_CUT(-6.0f + 0.05f * (float)i, 0.37f * (float)(i % 9) - 1.5f,
                              0.02f * (float)(i % 170), 0.4f);
            UT_ASSERT(c >= 0.0f && c <= 1.0f);
        }
        /* An eye no higher than a tank, or a point not a number. */
        eye[1] = tank[1] + SCENE3D_OWN_AIM_UP;
        UT_ASSERT(AIM_CUT(4.0f, 0.0f, 0.0f, 0.3f) == 0.0f);
#undef AIM_CUT
        ownSmokeAt(eye, tank, hd, -3.4f, 0.0f, 2.85f);
        ownSmokeAt(p, tank, hd, 4.0f, 0.0f, 0.3f);
        p[0] = NAN;
        UT_ASSERT(scene3dOwnSmokeAimCut(eye, tank, hd, p, 0.3f) == 0.0f);
        p[0] = tank[0];
        UT_ASSERT(scene3dOwnSmokeAimCut(eye, tank, NAN, p, 0.3f) == 0.0f);
        UT_ASSERT(scene3dOwnSmokeAimCut(NULL, tank, hd, p, 0.3f) == 0.0f);
    }

    {
        /* Builds: the player's own tank, then an enemy, standing at the same
           place facing north with no armour left, the eye behind and over
           it as the chase camera has it, a quarter of a turn of the
           camera's distance further out than the rig's own so the smoke is
           not thinned for the eye's nearness, at medium and ultra quality. */
        static const float kAt[1][2] = { { 20.5f, 40.5f } };
        static const uint8_t kExhaust[3] = { 62, 60, 60 };
        Scene3dEntityState *es = scene3dEntityStateCreate();
        OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
        Scene3dPlacement *out = (Scene3dPlacement *)calloc(600, sizeof(*out));
        float damage[MAX_TANKS];
        screenTanks tanks;
        int q, who, k;

        UT_ASSERT(es != NULL && om != NULL && out != NULL);
        memset(om->tile, GRASS, sizeof(om->tile));
        scene3dEntitiesSetWallClockIn(es, false);
        for (i = 0; i < MAX_TANKS; i++) damage[i] = SCENE3D_DAMAGE_UNKNOWN;
        for (q = 0; q < 2; q++) {
            for (who = 0; who < 2; who++) {
                const uint8_t frame = who == 0 ? TANK_SELF_0 : TANK_EVIL_0;
                const uint8_t player = who == 0 ? 2 : 3;
                float tank[3] = { kAt[0][0], 0.0f, kAt[0][1] }, eye[3];
                int count = 0, drawn = 0, over = 0;
                scene3dEntitiesResetIn(es);
                scene3dEntitiesSetQualityIn(es, q == 0 ? SCENE3D_QUALITY_MEDIUM
                                                       : SCENE3D_QUALITY_ULTRA);
                damage[2] = damage[3] = SCENE3D_DAMAGE_UNKNOWN;
                damage[player] = 1.0f;
                scene3dEntitiesSetDamageIn(es, damage, MAX_TANKS);
                smokeTanks(&tanks, 1, kAt, &frame, &player);
                for (k = 0; k < 4 * 60; k++) {
                    int j;
                    for (j = 0; j < count && j < 600; j++) {
                        if (out[j].kind == SCENE3D_MODEL_TANK) tank[1] = out[j].pos[1];
                    }
                    ownSmokeAt(eye, tank, 0.0f, -3.4f * 1.5f, 0.0f, 2.85f * 1.5f);
                    scene3dEntitiesSetEyeIn(es, eye);
                    scene3dEntitiesAdvanceIn(es, 1.0f / 60.0f);
                    count = scene3dEntitiesBuildIn(es, out, 600, &tanks, NULL,
                                                   NULL, om, NULL);
                }
                for (k = 0; k < count && k < 600; k++) {
                    if (out[k].kind != SCENE3D_MODEL_PUFF ||
                        memcmp(out[k].rgba, kExhaust, 3) == 0) {
                        continue;
                    }
                    drawn++;
                    if (scene3dOwnSmokeAimCut(eye, tank, 0.0f, out[k].pos, 0.0f) >=
                        0.97f) {
                        over++;
                    }
                }
                UT_ASSERT_MSG(drawn > 0, "quality %d, %s: no smoke", q,
                              who == 0 ? "own" : "enemy");
                if (who == 0) {
                    UT_ASSERT_MSG(over == 0, "quality %d: %d of %d own puffs over "
                                  "the band", q, over, drawn);
                } else {
                    UT_ASSERT_MSG(over > 0, "quality %d: none of %d enemy puffs "
                                  "over the band", q, drawn);
                }
            }
        }
        free(out);
        free(om);
        scene3dEntityStateDestroy(es);
    }
    return 0;
}

/* ---- life about the water ---- */

/* Whether a placement is life about the water: a gull, a duck, or a bubble
 * coming up in a swamp or its ring. Bubbles' rings are told from a shell's by
 * their size. */
static int ambientKind(const Scene3dPlacement *p) {
    if (p->kind == SCENE3D_MODEL_BIRD && p->param >= SCENE3D_BIRD_GULL) {
        if (p->param == SCENE3D_BIRD_SITTING) return 3;
        return p->param < SCENE3D_BIRD_DUCK ? 1 : 2;
    }
    if (p->kind == SCENE3D_MODEL_RIPPLE &&
        (p->param >= SCENE3D_RIPPLE_BUBBLE || p->scale < 0.2f)) {
        return 4;
    }
    return 0;
}

/* How many placements of each kind of life (ambientKind) one build at
 * `clock` makes, with the player's tank at (tx, tz) and the lists given. */
static int ambientBuild(Scene3dEntityState *es, const OverviewMap *om,
                        float clock, float dt, float tx, float tz,
                        const screenTanks *more, const screenBullets *bullets,
                        Scene3dPlacement *out, int max, int kinds[5]) {
    static screenTanks tanks;
    int count, i;
    if (more != NULL) {
        tanks = *more;
    } else {
        memset(&tanks, 0, sizeof(tanks));
    }
    tanks.pos[tanks.numTanksScreen].mx = (BYTE)tx;
    tanks.pos[tanks.numTanksScreen].my = (BYTE)tz;
    tanks.pos[tanks.numTanksScreen].frame = TANK_SELF_0;
    tanks.pos[tanks.numTanksScreen].playerNum = 0;
    tanks.numTanksScreen++;
    if (clock > 0.0f) scene3dEntitiesSetClockIn(es, clock);
    scene3dEntitiesAdvanceIn(es, dt);
    count = scene3dEntitiesBuildIn(es, out, max, &tanks, NULL, bullets, om,
                                   NULL);
    if (count > max) count = max;
    memset(kinds, 0, 5 * sizeof(kinds[0]));
    for (i = 0; i < count; i++) kinds[ambientKind(&out[i])]++;
    return count;
}

int run_scene3d_entities_ambient(void) {
    static Scene3dPlacement out[256], again[256];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dEntityState *es = scene3dEntityStateCreate();
    Scene3dEntityState *other = scene3dEntityStateCreate();
    const float tx = 100.5f, tz = 126.5f;
    int kinds[5], kinds2[5], seen[5] = {0, 0, 0, 0, 0};
    int x, y, j, count, count2, i;
    float duckClock = 0.0f, duckX = 0.0f, duckZ = 0.0f;

    UT_ASSERT(om != NULL && es != NULL && other != NULL);
    /* Grass with a swamp by the tank, a river beyond it, a strip of grass
     * and then the sea, all in sight but for x < 92, never seen. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            uint8_t tile = GRASS;
            if (y >= 135) tile = DEEP_SEA_SOLID;
            else if (y >= 128 && y < 132 && x >= 60 && x < 140) tile = RIVER;
            else if (y >= 116 && y < 124 && x >= 92 && x < 112) tile = SWAMP;
            om->tile[x][y] = tile;
            om->flags[x][y] = x < 92 ? 0 : OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
            if (x < 92) om->tile[x][y] = OVERVIEW_UNSEEN;
        }
    }
    for (i = 0; i < 2; i++) {
        Scene3dEntityState *s = i == 0 ? es : other;
        scene3dEntitiesSetWallClockIn(s, false);
        scene3dEntitiesSetQualityIn(s, SCENE3D_QUALITY_HIGH);
    }

    /* The models: the gull's and duck's beats and fades, the duck sitting
     * and the bubble's stages all build. */
    {
        Scene3dMesh m;
        scene3dMeshInit(&m);
        for (i = SCENE3D_BIRD_GULL; i < SCENE3D_BIRD_ALL_PARAMS; i++) {
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_BIRD, i, NULL));
            UT_ASSERT(m.indexCount > 0 && m.indexCount < 600);
            if (i == SCENE3D_BIRD_GULL || i == SCENE3D_BIRD_DUCK ||
                i == SCENE3D_BIRD_SITTING) {
                printf("  %s: %u triangles\n",
                       i == SCENE3D_BIRD_GULL   ? "gull"
                       : i == SCENE3D_BIRD_DUCK ? "duck flying"
                                                : "duck sitting",
                       (unsigned)(m.indexCount / 3));
            }
        }
        for (i = 0; i < SCENE3D_BUBBLE_STAGES; i++) {
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_RIPPLE,
                                        SCENE3D_RIPPLE_BUBBLE + i, NULL));
            UT_ASSERT(m.indexCount > 0);
        }
        printf("  bubble: %u triangles\n", (unsigned)(m.indexCount / 3));
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelBuild(&m, SCENE3D_MODEL_RIPPLE,
                                    SCENE3D_RIPPLE_GENTLE, NULL));
        printf("  bubble's ring: %u triangles\n", (unsigned)(m.indexCount / 3));
        scene3dMeshFree(&m);
    }

    /* Over many moments: what one state builds another builds the same at
     * the same clock, nothing is on a square out of sight, and no more than
     * the caps at once. */
    for (j = 0; j < 400; j++) {
        float clock = 2.0f + (float)j * 7.3f;
        count = ambientBuild(es, om, clock, 0.0f, tx, tz, NULL, NULL, out, 256,
                             kinds);
        count2 = ambientBuild(other, om, clock, 0.0f, tx, tz, NULL, NULL,
                              again, 256, kinds2);
        UT_ASSERT(count == count2);
        for (i = 0; i < count; i++) {
            if (ambientKind(&out[i]) == 0) continue;
            UT_ASSERT(out[i].kind == again[i].kind &&
                      out[i].param == again[i].param &&
                      out[i].pos[0] == again[i].pos[0] &&
                      out[i].pos[2] == again[i].pos[2]);
            UT_ASSERT_MSG(out[i].pos[0] >= 92.0f, "life at %.2f out of sight",
                          out[i].pos[0]);
            if (ambientKind(&out[i]) == 4) {
                UT_ASSERT(om->tile[(int)out[i].pos[0]][(int)out[i].pos[2]] ==
                          SWAMP);
            }
            if (ambientKind(&out[i]) == 3) {
                UT_ASSERT(om->tile[(int)out[i].pos[0]][(int)out[i].pos[2]] ==
                          RIVER);
            }
            if (ambientKind(&out[i]) == 1) {
                float dx = out[i].pos[0] - tx, dz = out[i].pos[2] - tz;
                UT_ASSERT(dx * dx + dz * dz >= 16.0f);
                UT_ASSERT(out[i].pos[1] > 2.0f);
            }
        }
        UT_ASSERT_MSG(kinds[4] <= 3, "%d bubbles", kinds[4]);
        UT_ASSERT_MSG(kinds[1] <= 6, "%d gulls", kinds[1]);
        UT_ASSERT_MSG(kinds[2] + kinds[3] <= 8, "%d ducks", kinds[2] + kinds[3]);
        for (i = 1; i < 5; i++) seen[i] += kinds[i] > 0 ? 1 : 0;
        if (duckClock == 0.0f && kinds[3] > 0) {
            for (i = 0; i < count; i++) {
                if (ambientKind(&out[i]) == 3) {
                    float dx = out[i].pos[0] - tx, dz = out[i].pos[2] - tz;
                    if (dx * dx + dz * dz < 2.6f * 2.6f) continue;
                    duckClock = clock;
                    duckX = out[i].pos[0];
                    duckZ = out[i].pos[2];
                    break;
                }
            }
        }
    }
    /* Each kind turns up, and none is there most of the time. */
    UT_ASSERT_MSG(seen[1] > 10 && seen[1] < 300, "gulls in %d of 400", seen[1]);
    UT_ASSERT_MSG(seen[3] > 10 && seen[3] < 300, "ducks in %d of 400", seen[3]);
    UT_ASSERT_MSG(seen[4] > 10, "bubbles in %d of 400", seen[4]);
    UT_ASSERT(duckClock > 0.0f);

    /* None at medium or low, nor gulls and ducks with the birds off. */
    for (i = 0; i < 3; i++) {
        int none = 0;
        scene3dEntitiesSetQualityIn(es, i == 0   ? SCENE3D_QUALITY_MEDIUM
                                        : i == 1 ? SCENE3D_QUALITY_LOW
                                                 : SCENE3D_QUALITY_HIGH);
        scene3dEntitiesSetBirdsIn(es, i != 2);
        for (j = 0; j < 400; j++) {
            ambientBuild(es, om, 2.0f + (float)j * 7.3f, 0.0f, tx, tz, NULL,
                         NULL, out, 256, kinds);
            none += kinds[1] + kinds[2] + kinds[3] + (i < 2 ? kinds[4] : 0);
        }
        UT_ASSERT_MSG(none == 0, "%d at quality step %d", none, i);
    }
    scene3dEntitiesSetBirdsIn(es, true);

    /* The ambient life value alone decides it: none with High's values but
     * ambient life off, and gulls, ducks and bubbles with Low's values but
     * ambient life on. */
    for (i = 0; i < 2; i++) {
        Scene3dDetail detail;
        int life[5] = {0, 0, 0, 0, 0};
        scene3dDetailPreset(i == 0 ? SCENE3D_PRESET_HIGH : SCENE3D_PRESET_LOW,
                            &detail);
        detail.ambient = i == 0 ? 0 : 1;
        scene3dEntitiesSetDetailIn(es, &detail);
        for (j = 0; j < 400; j++) {
            int k;
            ambientBuild(es, om, 2.0f + (float)j * 7.3f, 0.0f, tx, tz, NULL,
                         NULL, out, 256, kinds);
            for (k = 1; k < 5; k++) life[k] += kinds[k];
        }
        if (i == 0) {
            UT_ASSERT_MSG(life[1] + life[2] + life[3] + life[4] == 0,
                          "%d with ambient life off",
                          life[1] + life[2] + life[3] + life[4]);
        } else {
            UT_ASSERT_MSG(life[1] > 0 && life[3] > 0 && life[4] > 0,
                          "gulls %d, ducks %d, bubbles %d at Low with ambient "
                          "life on", life[1], life[3], life[4]);
        }
    }
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_HIGH);

    /* A shell bursting a square and a half from the ducks sends them off:
     * flying at once, gone within four seconds, and none back on that spot
     * a minute later. */
    {
        struct screenBulletsObj bang;
        screenBullets list = &bang;
        int flying = 0, sitting = 0, later = 0;
        memset(&bang, 0, sizeof(bang));
        bang.mx = (BYTE)(duckX - 0.5f);
        bang.my = (BYTE)(duckZ - 2.0f);
        bang.frame = SHELL_EXPLOSION1;
        scene3dEntitiesResetIn(es);
        scene3dEntitiesSetWallClockIn(es, false);
        ambientBuild(es, om, duckClock, 0.0f, tx, tz, NULL, NULL, out, 256,
                     kinds);
        UT_ASSERT(kinds[3] > 0);
        for (j = 0; j < 60; j++) {
            ambientBuild(es, om, 0.0f, 1.0f / 30.0f, tx, tz, NULL,
                         j == 0 ? &list : NULL, out, 256, kinds);
            if (j > 0 && j < 20) {
                flying += kinds[2];
                sitting += kinds[3];
            }
        }
        UT_ASSERT_MSG(flying > 0 && sitting == 0, "%d flying, %d sitting",
                      flying, sitting);
        for (j = 0; j < 20; j++) {
            ambientBuild(es, om, 0.0f, 0.25f, tx, tz, NULL, NULL, out, 256,
                         kinds);
        }
        UT_ASSERT(kinds[2] == 0);
        for (j = 0; j < 240; j++) {
            ambientBuild(es, om, 0.0f, 0.25f, tx, tz, NULL, NULL, out, 256,
                         kinds);
            for (i = 0; i < 256 && i < 64; i++) {
                if (ambientKind(&out[i]) == 3 &&
                    fabsf(out[i].pos[0] - duckX) < 1.0f &&
                    fabsf(out[i].pos[2] - duckZ) < 1.0f) {
                    later++;
                }
            }
        }
        UT_ASSERT_MSG(later == 0, "%d ducks back within a minute", later);
    }

    /* And so does a tank coming within two squares of them. */
    {
        screenTanks visitor;
        int flying = 0, sitting = 0;
        memset(&visitor, 0, sizeof(visitor));
        visitor.numTanksScreen = 1;
        visitor.pos[0].mx = (BYTE)(duckX - 0.5f);
        visitor.pos[0].my = (BYTE)(duckZ - 2.0f);
        visitor.pos[0].frame = TANK_EVIL_0;
        visitor.pos[0].playerNum = 3;
        scene3dEntitiesResetIn(es);
        scene3dEntitiesSetWallClockIn(es, false);
        ambientBuild(es, om, duckClock, 0.0f, tx, tz, NULL, NULL, out, 256,
                     kinds);
        UT_ASSERT(kinds[3] > 0);
        for (j = 0; j < 30; j++) {
            ambientBuild(es, om, 0.0f, 1.0f / 30.0f, tx, tz, &visitor, NULL, out,
                         256, kinds);
            if (j > 1) {
                flying += kinds[2];
                sitting += kinds[3];
            }
        }
        UT_ASSERT_MSG(flying > 0 && sitting == 0, "%d flying, %d sitting",
                      flying, sitting);
    }

    scene3dEntityStateDestroy(es);
    scene3dEntityStateDestroy(other);
    free(om);
    return 0;
}

/* The gulls and ducks the skin hides (scene3dEntitiesSetWaterBirdsIn): on
 * the ambient test's coast, with the gulls hidden no gull is ever placed and
 * the ducks still come and go, and the other way round; a reset keeps what
 * is hidden; both shown, both turn up; and the birds setting off still
 * leaves none. Bubbles are not touched. */
int run_scene3d_entities_water_birds_hidden(void) {
    static Scene3dPlacement out[256];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dEntityState *es = scene3dEntityStateCreate();
    const float tx = 100.5f, tz = 126.5f;
    int kinds[5], seen[5], x, y, j, step, i;

    UT_ASSERT(om != NULL && es != NULL);
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            uint8_t tile = GRASS;
            if (y >= 135) tile = DEEP_SEA_SOLID;
            else if (y >= 128 && y < 132 && x >= 60 && x < 140) tile = RIVER;
            else if (y >= 116 && y < 124 && x >= 92 && x < 112) tile = SWAMP;
            om->tile[x][y] = tile;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_HIGH);
    /* 0: gulls hidden; 1: ducks hidden; 2: the same after a reset; 3: both
       shown; 4: both shown with the birds off. */
    for (step = 0; step < 5; step++) {
        bool gulls = step != 0 && step != 2 ? true : false;
        bool ducks = step != 1;
        if (step == 2) {
            scene3dEntitiesSetWaterBirdsIn(es, false, true);
            scene3dEntitiesResetIn(es);
            scene3dEntitiesSetWallClockIn(es, false);
        } else {
            scene3dEntitiesSetWaterBirdsIn(es, gulls, ducks);
        }
        scene3dEntitiesSetBirdsIn(es, step != 4);
        memset(seen, 0, sizeof(seen));
        for (j = 0; j < 400; j++) {
            ambientBuild(es, om, 2.0f + (float)j * 7.3f, 0.0f, tx, tz, NULL,
                         NULL, out, 256, kinds);
            for (i = 1; i < 5; i++) seen[i] += kinds[i];
        }
        printf("  step %d: %d gulls, %d ducks flying, %d sitting, %d bubbles\n",
               step, seen[1], seen[2], seen[3], seen[4]);
        UT_ASSERT(seen[4] > 0);
        if (step == 4) {
            UT_ASSERT(seen[1] + seen[2] + seen[3] == 0);
            continue;
        }
        if (gulls) {
            UT_ASSERT(seen[1] > 0);
        } else {
            UT_ASSERT(seen[1] == 0);
        }
        if (ducks) {
            UT_ASSERT(seen[3] > 0);
        } else {
            UT_ASSERT(seen[2] + seen[3] == 0);
        }
    }
    scene3dEntityStateDestroy(es);
    free(om);
    return 0;
}

/* Counts the puff models among keys made in the colour rgb. */
static int puffKeysIn(const Scene3dModelKey *keys, int n,
                      const uint8_t rgb[3]) {
    int i, found = 0;
    for (i = 0; i < n; i++) {
        if (keys[i].kind == SCENE3D_MODEL_PUFF &&
            memcmp(keys[i].rgba, rgb, 3) == 0) {
            found++;
        }
    }
    return found;
}

/* Two states given different palettes, as a game's view and a preview of
 * another skin are, and moved on one after the other: each keeps its own
 * dust and smoke colours, whichever moved last. */
int run_scene3d_entities_palette_per_state(void) {
    static Scene3dModelKey keys[SCENE3D_EFFECT_MODELS_MAX];
    static const uint8_t dustA[3] = { 10, 20, 30 };
    static const uint8_t dustB[3] = { 200, 100, 50 };
    static const uint8_t smokeA[3] = { 11, 21, 31 };
    static const uint8_t smokeB[3] = { 201, 101, 51 };
    Scene3dPalette pa, pb;
    Scene3dEntityState *a = scene3dEntityStateCreate();
    Scene3dEntityState *b = scene3dEntityStateCreate();
    int round, n;

    UT_ASSERT(a != NULL && b != NULL);
    scene3dPaletteBuiltIn(&pa);
    scene3dPaletteBuiltIn(&pb);
    memcpy(pa.colour[SCENE3D_PALI_FX_DUST], dustA, 3);
    memcpy(pb.colour[SCENE3D_PALI_FX_DUST], dustB, 3);
    memcpy(pa.colour[SCENE3D_PALI_FX_SMOKE_PILL], smokeA, 3);
    memcpy(pb.colour[SCENE3D_PALI_FX_SMOKE_PILL], smokeB, 3);
    scene3dEntitiesSetPaletteIn(a, &pa);
    scene3dEntitiesSetPaletteIn(b, &pb);
    for (round = 0; round < 4; round++) {
        Scene3dEntityState *last = (round & 1) ? a : b;
        Scene3dEntityState *other = (round & 1) ? b : a;
        scene3dEntitiesAdvanceIn(other, 0.05f);
        scene3dEntitiesAdvanceIn(last, 0.05f);
        n = scene3dEntitiesEffectModelsIn(a, SCENE3D_QUALITY_DEFAULT, keys,
                                          SCENE3D_EFFECT_MODELS_MAX);
        UT_ASSERT_MSG(puffKeysIn(keys, n, dustA) > 0 &&
                          puffKeysIn(keys, n, smokeA) > 0,
                      "round %d: first state's dust %d smoke %d", round,
                      puffKeysIn(keys, n, dustA), puffKeysIn(keys, n, smokeA));
        UT_ASSERT(puffKeysIn(keys, n, dustB) == 0);
        n = scene3dEntitiesEffectModelsIn(b, SCENE3D_QUALITY_DEFAULT, keys,
                                          SCENE3D_EFFECT_MODELS_MAX);
        UT_ASSERT_MSG(puffKeysIn(keys, n, dustB) > 0 &&
                          puffKeysIn(keys, n, smokeB) > 0,
                      "round %d: second state's dust %d smoke %d", round,
                      puffKeysIn(keys, n, dustB), puffKeysIn(keys, n, smokeB));
        UT_ASSERT(puffKeysIn(keys, n, dustA) == 0);
    }
    scene3dEntityStateDestroy(a);
    scene3dEntityStateDestroy(b);
    return 0;
}
