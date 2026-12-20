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
 * A road just laid in the 3D view (scene3d_entities.c):
 * the square a builder on foot is seen to turn into road
 * under him shows dark and settles over a few seconds.
 * Only at the moment the square changes, only for a road,
 * only with the builder there and in sight; six squares at
 * once at most; none at low quality or with a skin's
 * RoadSettle off; and it stands still while time does.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette.h"
#include "skin_scene3d.h"

#define ROAD_OUT 512

static Scene3dPlacement gRoadOut[ROAD_OUT];
static int gRoadMade;

static OverviewMap *roadMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    return om;
}

/* One build `dt` on with a builder on foot on the middle of (mx, my), or
 * with a negative mx no builder. */
static void roadBuild(const OverviewMap *om, int mx, int my, float dt) {
    struct screenLgmObj man;
    screenLgm lgms = NULL;
    if (mx >= 0) {
        memset(&man, 0, sizeof(man));
        man.mx = (BYTE)mx;
        man.my = (BYTE)my;
        man.wx = 7 * 16;
        man.wy = 7 * 16;
        man.frame = LGM0;
        lgms = &man;
    }
    scene3dEntitiesAdvance(dt);
    gRoadMade = scene3dEntitiesBuild(gRoadOut, ROAD_OUT, NULL, &lgms, NULL, om,
                                     NULL);
}

static void roadRun(const OverviewMap *om, int mx, int my, float seconds) {
    for (; seconds > 0.001f; seconds -= 0.05f) roadBuild(om, mx, my, 0.05f);
}

static void roadAgain(OverviewMap *om, uint32_t quality) {
    memset(om->tile, GRASS, sizeof(om->tile));
    om->generation++;
    scene3dEntitiesSetQuality(quality);
    scene3dEntitiesReset();
    roadRun(om, -1, 0, 1.0f);
}

/* The builder stands on (mx, my) for a moment, it turns into `tile` under
 * him, and he stands there a moment more. */
static void roadLay(OverviewMap *om, int mx, int my, BYTE tile) {
    roadRun(om, mx, my, 0.15f);
    om->tile[mx][my] = tile;
    om->generation++;
    roadRun(om, mx, my, 0.15f);
}

static int roadFresh(void) { return scene3dEntitiesFreshRoadsIn(NULL); }

/* How dark the darkest of the new surface is in the marks' mesh: the most
 * alpha any of its vertices has, 0 with none. */
static int roadDark(void) {
    static const uint8_t kFresh[3] = { SCENE3D_PAL_FX_ROAD_FRESH };
    const Scene3dMesh *mesh = scene3dEntitiesMarks(NULL);
    uint32_t i;
    int most = 0;
    if (mesh == NULL) return 0;
    for (i = 0; i < mesh->vertCount; i++) {
        if (memcmp(mesh->verts[i].rgba, kFresh, 3) == 0 &&
            mesh->verts[i].rgba[3] > most) {
            most = mesh->verts[i].rgba[3];
        }
    }
    return most;
}

/* The puffs of grit the last build placed. */
static int roadGrit(void) {
    static const uint8_t kGrit[3] = { SCENE3D_PAL_FX_GRIT };
    int i, n = 0;
    for (i = 0; i < gRoadMade && i < ROAD_OUT; i++) {
        if (gRoadOut[i].kind == SCENE3D_MODEL_PUFF &&
            memcmp(gRoadOut[i].rgba, kGrit, 3) == 0) {
            n++;
        }
    }
    return n;
}

int run_scene3d_alive_road_settle(void) {
    static const uint32_t kShown[3] = { SCENE3D_QUALITY_MEDIUM,
                                        SCENE3D_QUALITY_HIGH,
                                        SCENE3D_QUALITY_ULTRA };
    int i, first, later, plain, settled;
    OverviewMap *om = roadMap();

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetAliveOff(0);

    /* What a road laid at low quality has: a few puffs of grit and no dark
     * surface. */
    roadAgain(om, SCENE3D_QUALITY_LOW);
    roadRun(om, 60, 60, 0.15f);
    om->tile[60][60] = ROAD_HORZ;
    om->generation++;
    roadBuild(om, 60, 60, 0.05f);
    plain = roadGrit();
    UT_ASSERT(plain > 0);
    UT_ASSERT(roadFresh() == 0 && roadDark() == 0);

    /* At medium and up: nothing until the square changes, then the dark
     * surface and more grit than before, fading and gone in a few
     * seconds. */
    for (i = 0; i < 3; i++) {
        roadAgain(om, kShown[i]);
        roadRun(om, 60, 60, 1.0f);
        UT_ASSERT_MSG(roadFresh() == 0 && roadDark() == 0 && roadGrit() == 0,
                      "quality %d: nothing before the square changes", i);
        om->tile[60][60] = ROAD_HORZ;
        om->generation++;
        roadBuild(om, 60, 60, 0.05f);
        UT_ASSERT_MSG(roadFresh() == 1, "quality %d: %d settling", i,
                      roadFresh());
        UT_ASSERT_MSG(roadGrit() > plain, "quality %d: %d puffs of grit", i,
                      roadGrit());
        roadRun(om, -1, 0, 0.2f);
        first = roadDark();
        roadRun(om, -1, 0, 1.5f);
        later = roadDark();
        UT_ASSERT_MSG(first > 60 && later > 0 && later < first,
                      "quality %d: dark %d then %d", i, first, later);
        roadRun(om, -1, 0, 2.5f);
        UT_ASSERT_MSG(roadFresh() == 0 && roadDark() == 0,
                      "quality %d: settled", i);
    }

    /* The skin's switch off: as at low quality. */
    scene3dEntitiesSetAliveOff(SCENE3D_ALIVE_ROAD_SETTLE);
    roadAgain(om, SCENE3D_QUALITY_HIGH);
    roadLay(om, 60, 60, ROAD_HORZ);
    UT_ASSERT(roadFresh() == 0 && roadDark() == 0);
    scene3dEntitiesSetAliveOff(0);

    /* A square that turns into road with no builder on it, one out of
     * sight, and a builder first seen standing on a road: nothing. */
    roadAgain(om, SCENE3D_QUALITY_HIGH);
    om->tile[60][60] = ROAD_HORZ;
    om->generation++;
    roadRun(om, 70, 70, 0.3f);
    UT_ASSERT(roadFresh() == 0);
    roadRun(om, 60, 60, 0.3f);
    UT_ASSERT(roadFresh() == 0);
    roadAgain(om, SCENE3D_QUALITY_HIGH);
    om->flags[60][60] = 0;
    roadLay(om, 60, 60, ROAD_HORZ);
    UT_ASSERT(roadFresh() == 0);
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* A wall built is not a road laid. */
    roadAgain(om, SCENE3D_QUALITY_HIGH);
    roadLay(om, 60, 60, BUILD_SINGLE);
    UT_ASSERT(roadFresh() == 0 && roadDark() == 0);

    /* Eight squares laid one after another: six settle at once, and the
     * newest is among them. */
    roadAgain(om, SCENE3D_QUALITY_HIGH);
    for (i = 0; i < 8; i++) roadLay(om, 60 + 2 * i, 60, ROAD_HORZ);
    UT_ASSERT_MSG(roadFresh() == 6, "%d settling", roadFresh());
    {
        const Scene3dMesh *mesh = scene3dEntitiesMarks(NULL);
        static const uint8_t kFresh[3] = { SCENE3D_PAL_FX_ROAD_FRESH };
        bool newest = false, oldest = false;
        uint32_t v;
        UT_ASSERT(mesh != NULL);
        for (v = 0; v < mesh->vertCount; v++) {
            if (memcmp(mesh->verts[v].rgba, kFresh, 3) != 0) continue;
            if (fabsf(mesh->verts[v].pos[0] - 74.5f) < 0.01f) newest = true;
            if (fabsf(mesh->verts[v].pos[0] - 60.5f) < 0.01f) oldest = true;
        }
        UT_ASSERT(newest && !oldest);
    }

    /* While time stands still it does not settle: the mesh is not made
     * again and nothing placed moves. Then it goes on. */
    roadAgain(om, SCENE3D_QUALITY_HIGH);
    roadLay(om, 60, 60, ROAD_HORZ);
    roadRun(om, 60, 60, 0.5f);
    {
        static Scene3dPlacement held[ROAD_OUT];
        uint32_t revision = 0, now = 0;
        int made = gRoadMade;
        settled = roadDark();
        scene3dEntitiesMarks(&revision);
        memcpy(held, gRoadOut, sizeof(held));
        for (i = 0; i < 5; i++) {
            roadBuild(om, 60, 60, 0.0f);
            scene3dEntitiesMarks(&now);
            UT_ASSERT(now == revision && roadDark() == settled);
            UT_ASSERT(gRoadMade == made &&
                      memcmp(held, gRoadOut,
                             (size_t)made * sizeof(held[0])) == 0);
        }
        roadRun(om, 60, 60, 0.5f);
        UT_ASSERT(roadDark() < settled);
    }

    /* RoadSettle in a skin's [Scene3d]. */
    {
        static const char kOff[] = "[Scene3d]\nRoadSettle=Off\n";
        SkinScene3d skin;
        Scene3dLook look;
        skinScene3dParseIni(kOff, sizeof(kOff) - 1, &skin);
        UT_ASSERT(skin.roadSettle == SKIN_SWITCH_OFF);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT(look.aliveOff == SCENE3D_ALIVE_ROAD_SETTLE);
        skinScene3dClear(&skin);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT(look.aliveOff == 0);
    }

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}
