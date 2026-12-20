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
 * The splashes the 3D view makes of what it sees happen on
 * the water (scene3d_entities.c): a tank taking a moored
 * boat and leaving one, each only when the square is seen
 * to change with the tank's boat flag, and a tank with no
 * boat that goes from the lists while standing in deep
 * sea, which sinks. None at low quality or with a skin's
 * BoatSplash off, and nothing moves while time stands
 * still. And the player's own tank lost in deep sea with
 * no boat, which the entity state reports as sunk at every
 * quality (scene3dEntitiesSelfSankIn) until it is back.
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
#include "scene3d/scene3d_models.h"
#include "skin_scene3d.h"

#define SPLASH_OUT 512
#define SPLASH_ROW 50  /* the tank drives east along this row */
#define SPLASH_RIVER 40 /* the river's two columns begin here */
#define SPLASH_SEA 150  /* a block of deep sea begins here, both ways */

static Scene3dPlacement gSplashOut[SPLASH_OUT];
static int gSplashMade;

/* Grass, a river two squares wide running north to south with a boat
 * moored on its west column, and a block of deep sea with river round it,
 * all in sight. */
static void splashGround(OverviewMap *om) {
    int x, y;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
        om->tile[SPLASH_RIVER][y] = RIVER_SOLID;
        om->tile[SPLASH_RIVER + 1][y] = RIVER_SOLID;
    }
    om->tile[SPLASH_RIVER][SPLASH_ROW] = BOAT_0;
    for (x = SPLASH_SEA - 2; x < SPLASH_SEA + 12; x++) {
        for (y = SPLASH_SEA - 2; y < SPLASH_SEA + 12; y++) {
            bool deep = x >= SPLASH_SEA && x < SPLASH_SEA + 10 &&
                        y >= SPLASH_SEA && y < SPLASH_SEA + 10;
            om->tile[x][y] = deep ? DEEP_SEA_SOLID : RIVER_SOLID;
        }
    }
    om->generation++;
}

static OverviewMap *splashMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    splashGround(om);
    return om;
}

/* One build `dt` on, with another player's tank at (x, z) or, with a
 * negative x, no tank at all. */
static void splashBuild(const OverviewMap *om, float x, float z, bool boat,
                        float dt) {
    screenTanks tanks;
    memset(&tanks, 0, sizeof(tanks));
    if (x >= 0.0f) {
        float sx = x - 0.5f, sz = z - 0.5f;
        tanks.pos[0].mx = (BYTE)floorf(sx);
        tanks.pos[0].my = (BYTE)floorf(sz);
        tanks.pos[0].wx = (BYTE)((sx - floorf(sx)) * 256.0f);
        tanks.pos[0].wy = (BYTE)((sz - floorf(sz)) * 256.0f);
        tanks.pos[0].frame = (BYTE)(TANK_EVIL_0 + 4 + (boat ? TANK_BOAT_ADD : 0));
        tanks.pos[0].playerNum = 1;
        tanks.numTanksScreen = 1;
    }
    scene3dEntitiesAdvance(dt);
    gSplashMade = scene3dEntitiesBuild(gSplashOut, SPLASH_OUT, &tanks, NULL,
                                       NULL, om, NULL);
}

static void splashRun(const OverviewMap *om, float x, float z, bool boat,
                      float seconds) {
    for (; seconds > 0.001f; seconds -= 0.05f) {
        splashBuild(om, x, z, boat, 0.05f);
    }
}

/* Starts again at `quality` on the ground as it began, looked at long
 * enough for a change to it to count. */
static void splashAgain(OverviewMap *om, uint32_t quality) {
    splashGround(om);
    scene3dEntitiesSetQuality(quality);
    scene3dEntitiesReset();
    splashRun(om, -1.0f, 0.0f, false, 2.0f);
}

/* How many rings the last build placed within a square and a half of
 * (x, z). */
static int splashRings(float x, float z) {
    int i, n = 0;
    for (i = 0; i < gSplashMade && i < SPLASH_OUT; i++) {
        const Scene3dPlacement *p = &gSplashOut[i];
        if (p->kind == SCENE3D_MODEL_RIPPLE && fabsf(p->pos[0] - x) < 1.5f &&
            fabsf(p->pos[2] - z) < 1.5f) {
            n++;
        }
    }
    return n;
}

static void splashCounts(uint32_t *taken, uint32_t *left) {
    scene3dEntitiesBoatSplashesIn(NULL, taken, left);
}

/* The tank drives east along the row from the grass, takes the boat where
 * it is moored (with `takes`, the square turns to river as it does), sails
 * over the river and runs ashore on the east bank (with `leaves`, the boat
 * is left on the river's east column). Returns the most rings seen at once
 * round the mooring and round where the boat was left. */
static void splashCrossing(OverviewMap *om, bool takes, bool leaves,
                           int *ringsTaken, int *ringsLeft) {
    const float z = (float)SPLASH_ROW + 0.5f;
    float x;
    bool boat = false;
    *ringsTaken = *ringsLeft = 0;
    for (x = (float)SPLASH_RIVER - 1.5f; x < (float)SPLASH_RIVER + 3.5f;
         x += 0.08f) {
        if (!boat && x >= (float)SPLASH_RIVER + 0.2f &&
            x < (float)SPLASH_RIVER + 1.0f) {
            boat = true;
            if (takes) {
                om->tile[SPLASH_RIVER][SPLASH_ROW] = RIVER_SOLID;
                om->generation++;
            }
        }
        if (boat && x >= (float)SPLASH_RIVER + 2.1f) {
            boat = false;
            if (leaves) {
                om->tile[SPLASH_RIVER + 1][SPLASH_ROW] = BOAT_0;
                om->generation++;
            }
        }
        splashBuild(om, x, z, boat, 0.05f);
        if (x < (float)SPLASH_RIVER + 1.6f) {
            int n = splashRings((float)SPLASH_RIVER + 0.5f, z);
            if (n > *ringsTaken) *ringsTaken = n;
        } else if (x > (float)SPLASH_RIVER + 2.1f) {
            int n = splashRings((float)SPLASH_RIVER + 1.5f, z);
            if (n > *ringsLeft) *ringsLeft = n;
        }
    }
    for (x = 0.0f; x < 0.6f; x += 0.05f) {
        int n;
        splashBuild(om, (float)SPLASH_RIVER + 3.5f, z, false, 0.05f);
        n = splashRings((float)SPLASH_RIVER + 1.5f, z);
        if (n > *ringsLeft) *ringsLeft = n;
    }
}

/* A tank stands at (x, z) for a second and is then listed no more; returns
 * in how many of the builds of the two seconds after its hull is drawn
 * going down where it was. (Rings would not tell: a tank standing in water
 * sends out rings of its own, which last a while after it.) */
static int splashGone(const OverviewMap *om, float x, float z, bool boat) {
    float t;
    int sinking = 0, i;
    splashRun(om, x, z, boat, 1.0f);
    for (t = 0.0f; t < 2.0f; t += 0.05f) {
        splashBuild(om, -1.0f, 0.0f, false, 0.05f);
        for (i = 0; i < gSplashMade && i < SPLASH_OUT; i++) {
            const Scene3dPlacement *p = &gSplashOut[i];
            if (p->kind == SCENE3D_MODEL_WRECK && fabsf(p->pos[0] - x) < 1.0f &&
                fabsf(p->pos[2] - z) < 1.0f) {
                sinking++;
                break;
            }
        }
    }
    return sinking;
}

/* One build `dt` on, told whether the player's own tank is alive: alive, it
 * is listed at (x, z), on a boat or not; dead, it is listed there with the
 * frame that draws nothing, as the game lists it while it waits. */
static void ownBuild(const OverviewMap *om, float x, float z, bool boat,
                     bool alive, float dt) {
    screenTanks tanks;
    float sx = x - 0.5f, sz = z - 0.5f;
    memset(&tanks, 0, sizeof(tanks));
    tanks.pos[0].mx = (BYTE)floorf(sx);
    tanks.pos[0].my = (BYTE)floorf(sz);
    tanks.pos[0].wx = (BYTE)((sx - floorf(sx)) * 256.0f);
    tanks.pos[0].wy = (BYTE)((sz - floorf(sz)) * 256.0f);
    tanks.pos[0].frame = alive ? (BYTE)(TANK_SELF_4 + (boat ? TANK_BOAT_ADD : 0))
                               : (BYTE)TANK_TRANSPARENT;
    tanks.pos[0].playerNum = 0;
    tanks.numTanksScreen = 1;
    scene3dEntitiesNoteSelfAlive(alive);
    scene3dEntitiesAdvance(dt);
    gSplashMade = scene3dEntitiesBuild(gSplashOut, SPLASH_OUT, &tanks, NULL,
                                       NULL, om, NULL);
}

/* The player's own tank stands alive at (x, z) for a second, then dies there
 * and waits for three seconds, as long as the 3D view holds its picture.
 * Returns 1 when the entity state says it sank from the build of its death
 * on, with its hull drawn going down where it was in the build after, 0 when
 * it never says so, and -1 for anything else: said while the tank lived,
 * said without the hull going down, or changing its mind while it waits. */
static int ownLost(const OverviewMap *om, float x, float z, bool boat) {
    float t;
    bool sank, drawn = false;
    int i;
    for (t = 0.0f; t < 1.0f; t += 0.05f) {
        ownBuild(om, x, z, boat, true, 0.05f);
        if (scene3dEntitiesSelfSankIn(NULL)) return -1;
    }
    ownBuild(om, x, z, boat, false, 0.05f);
    sank = scene3dEntitiesSelfSankIn(NULL);
    ownBuild(om, x, z, boat, false, 0.05f);
    for (i = 0; i < gSplashMade && i < SPLASH_OUT; i++) {
        const Scene3dPlacement *p = &gSplashOut[i];
        if (p->kind == SCENE3D_MODEL_WRECK && fabsf(p->pos[0] - x) < 1.0f &&
            fabsf(p->pos[2] - z) < 1.0f && p->pitch > 0.0f) {
            drawn = true;
        }
    }
    if (sank && !drawn) return -1;
    for (t = 0.0f; t < 3.0f; t += 0.05f) {
        ownBuild(om, x, z, boat, false, 0.05f);
        if (scene3dEntitiesSelfSankIn(NULL) != sank) return -1;
    }
    return sank ? 1 : 0;
}

int run_scene3d_alive_splashes(void) {
    static const uint32_t kShown[3] = { SCENE3D_QUALITY_MEDIUM,
                                        SCENE3D_QUALITY_HIGH,
                                        SCENE3D_QUALITY_ULTRA };
    const float sea = (float)SPLASH_SEA + 5.5f;
    const float river = (float)SPLASH_RIVER + 0.5f;
    uint32_t taken, left;
    int ringsTaken, ringsLeft, i;
    OverviewMap *om = splashMap();

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetAliveOff(0);

    /* A boat taken and a boat left, each with its rings, at medium quality
     * and up. */
    for (i = 0; i < 3; i++) {
        splashAgain(om, kShown[i]);
        splashCrossing(om, true, true, &ringsTaken, &ringsLeft);
        splashCounts(&taken, &left);
        UT_ASSERT_MSG(taken == 1 && left == 1,
                      "quality %d: %u taken, %u left", i, taken, left);
        UT_ASSERT_MSG(ringsTaken >= 1 && ringsLeft >= 1,
                      "quality %d: rings %d and %d", i, ringsTaken, ringsLeft);
        /* A set of rings where the water's rings are shown, one below. */
        UT_ASSERT_MSG((ringsTaken > 1) == (i > 0), "quality %d: %d rings", i,
                      ringsTaken);
    }

    /* None at low quality. */
    splashAgain(om, SCENE3D_QUALITY_LOW);
    splashCrossing(om, true, true, &ringsTaken, &ringsLeft);
    splashCounts(&taken, &left);
    UT_ASSERT(taken == 0 && left == 0 && ringsTaken == 0 && ringsLeft == 0);

    /* None with the skin's switch off, and again with it back on. */
    scene3dEntitiesSetAliveOff(SCENE3D_ALIVE_SPLASHES);
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    splashCrossing(om, true, true, &ringsTaken, &ringsLeft);
    splashCounts(&taken, &left);
    UT_ASSERT(taken == 0 && left == 0 && ringsTaken == 0 && ringsLeft == 0);
    UT_ASSERT(splashGone(om, sea, sea, false) == 0);
    scene3dEntitiesSetAliveOff(0);

    /* The boat flag alone is not a boat taken or left: with no square seen
     * to change there is no splash. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    splashCrossing(om, false, false, &ringsTaken, &ringsLeft);
    splashCounts(&taken, &left);
    UT_ASSERT(taken == 0 && left == 0 && ringsTaken == 0 && ringsLeft == 0);

    /* Nor is a square changing with no tank there. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    om->tile[SPLASH_RIVER][SPLASH_ROW] = RIVER_SOLID;
    om->generation++;
    splashRun(om, -1.0f, 0.0f, false, 1.0f);
    splashCounts(&taken, &left);
    UT_ASSERT(taken == 0 && left == 0);
    UT_ASSERT(splashRings(river, (float)SPLASH_ROW + 0.5f) == 0);

    /* A tank first seen already aboard has not just taken its boat. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    om->tile[SPLASH_RIVER][SPLASH_ROW] = RIVER_SOLID;
    om->generation++;
    splashRun(om, river, (float)SPLASH_ROW + 0.5f, true, 1.0f);
    splashCounts(&taken, &left);
    UT_ASSERT(taken == 0 && left == 0);

    /* A tank with no boat that goes from the lists in deep sea sinks: at
     * medium and up. */
    for (i = 0; i < 3; i++) {
        splashAgain(om, kShown[i]);
        UT_ASSERT_MSG(splashGone(om, sea, sea, false) >= 1,
                      "quality %d: a tank gone in deep sea", i);
    }
    splashAgain(om, SCENE3D_QUALITY_LOW);
    UT_ASSERT(splashGone(om, sea, sea, false) == 0);
    /* On a boat there it has not gone down, and with no explosion on it
     * nothing is known of where it went. The same on a river, where a tank
     * may wade, and on grass. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(splashGone(om, sea, sea, true) == 0);
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(splashGone(om, river + 1.0f, 20.5f, false) == 0);
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(splashGone(om, 80.5f, 80.5f, false) == 0);
    /* And in deep sea that is not in sight. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    {
        int x, y;
        for (x = SPLASH_SEA; x < SPLASH_SEA + 10; x++) {
            for (y = SPLASH_SEA; y < SPLASH_SEA + 10; y++) om->flags[x][y] = 0;
        }
        UT_ASSERT(splashGone(om, sea, sea, false) == 0);
        for (x = SPLASH_SEA; x < SPLASH_SEA + 10; x++) {
            for (y = SPLASH_SEA; y < SPLASH_SEA + 10; y++) {
                om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
            }
        }
    }

    /* The player's own tank lost in deep sea with no boat is said to have
     * sunk, at every quality: its hull goes down at low quality too, with no
     * bubbles. The same with the skin's splashes off. */
    {
        static const uint32_t kAll[4] = { SCENE3D_QUALITY_LOW,
                                          SCENE3D_QUALITY_MEDIUM,
                                          SCENE3D_QUALITY_HIGH,
                                          SCENE3D_QUALITY_ULTRA };
        for (i = 0; i < 4; i++) {
            splashAgain(om, kAll[i]);
            UT_ASSERT_MSG(ownLost(om, sea, sea, false) == 1,
                          "quality %d: own tank lost in deep sea", i);
        }
    }
    scene3dEntitiesSetAliveOff(SCENE3D_ALIVE_SPLASHES);
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, sea, sea, false) == 1);
    scene3dEntitiesSetAliveOff(0);
    /* Not on a boat in deep sea, wading in a river, or on grass. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, sea, sea, true) == 0);
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, river + 1.0f, 20.5f, false) == 0);
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, 80.5f, 80.5f, false) == 0);
    /* Back again, seen or only told alive, it is not; and a reset or a
     * stretch forgotten without the death in it clears it. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, sea, sea, false) == 1);
    ownBuild(om, 80.5f, 80.5f, false, true, 0.05f);
    UT_ASSERT(!scene3dEntitiesSelfSankIn(NULL));
    UT_ASSERT(ownLost(om, sea, sea, false) == 1);
    scene3dEntitiesNoteSelfAlive(true);
    splashBuild(om, -1.0f, 0.0f, false, 0.05f);
    UT_ASSERT(!scene3dEntitiesSelfSankIn(NULL));
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, sea, sea, false) == 1);
    scene3dEntitiesReset();
    UT_ASSERT(!scene3dEntitiesSelfSankIn(NULL));
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(ownLost(om, sea, sea, false) == 1);
    scene3dEntitiesNoteGap();
    ownBuild(om, sea, sea, false, false, 0.05f);
    UT_ASSERT(!scene3dEntitiesSelfSankIn(NULL));
    /* A gap on the build that tells of the death still sinks it. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    for (i = 0; i < 20; i++) ownBuild(om, sea, sea, false, true, 0.05f);
    scene3dEntitiesNoteGap();
    ownBuild(om, sea, sea, false, false, 0.05f);
    UT_ASSERT(scene3dEntitiesSelfSankIn(NULL));

    /* While time stands still nothing moves: a build that moves no time on
     * places everything where the one before did, and then it goes on. */
    splashAgain(om, SCENE3D_QUALITY_HIGH);
    splashRun(om, sea, sea, false, 1.0f);
    for (i = 0; i < 8; i++) splashBuild(om, -1.0f, 0.0f, false, 0.05f);
    {
        static Scene3dPlacement held[SPLASH_OUT];
        int made = gSplashMade;
        memcpy(held, gSplashOut, sizeof(held));
        for (i = 0; i < 5; i++) {
            splashBuild(om, -1.0f, 0.0f, false, 0.0f);
            UT_ASSERT(gSplashMade == made);
            UT_ASSERT(memcmp(held, gSplashOut,
                             (size_t)made * sizeof(held[0])) == 0);
        }
        splashBuild(om, -1.0f, 0.0f, false, 0.05f);
        UT_ASSERT(gSplashMade != made ||
                  memcmp(held, gSplashOut,
                         (size_t)made * sizeof(held[0])) != 0);
    }

    /* BoatSplash in a skin's [Scene3d]. */
    {
        static const char kOff[] = "[Scene3d]\nBoatSplash=Off\n";
        SkinScene3d skin;
        Scene3dLook look;
        skinScene3dParseIni(kOff, sizeof(kOff) - 1, &skin);
        UT_ASSERT(skin.boatSplash == SKIN_SWITCH_OFF);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT(look.aliveOff == SCENE3D_ALIVE_SPLASHES);
        skinScene3dClear(&skin);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT(look.aliveOff == 0);
    }

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}
