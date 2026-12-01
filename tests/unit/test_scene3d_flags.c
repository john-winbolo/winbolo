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
 * A base's flag coming down its pole and going back up
 * when the base changes hands in sight (scene3d_flags.c):
 * how far down it is over time, which changes start it and
 * which do not, the colour its base is held in while it
 * comes down, a base taken again while its flag moves, how
 * far a base model's flag comes down, and a dead base's
 * flag kept at the foot of its pole until the base comes
 * back.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_flags.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_look.h"
#include "skin_scene3d.h"

#define FRAME (1.0f / 60.0f)

static int about(float a, float b) { return fabsf(a - b) < 1e-4f; }

static Scene3dFlagBase flagBase(int mx, int my, uint8_t tile, bool live) {
    Scene3dFlagBase b;
    memset(&b, 0, sizeof(b));
    b.mx = (uint8_t)mx;
    b.my = (uint8_t)my;
    scene3dGroundBaseColour(tile, b.rgba);
    b.live = live;
    return b;
}

static void run(Scene3dFlags *f, float seconds) {
    float t = 0.0f;
    while (t < seconds) {
        scene3dFlagsStep(f, FRAME);
        t += FRAME;
    }
}

/* Down, waiting at the foot and back up, over SCENE3D_FLAG_SECONDS, easing
 * at each end; still before and after. */
int run_scene3d_flags_timing(void) {
    const float lower = SCENE3D_FLAG_LOWER_SECONDS;
    const float wait = SCENE3D_FLAG_WAIT_SECONDS;
    const float raise = SCENE3D_FLAG_RAISE_SECONDS;
    float prev = 0.0f;
    bool down = true, up = true;

    UT_ASSERT_MSG(SCENE3D_FLAG_SECONDS >= 1.5f && SCENE3D_FLAG_SECONDS <= 2.0f,
                "the whole of it takes 1.5 to 2 seconds");
    UT_ASSERT_MSG(about(scene3dFlagLowered(-1.0f), 0.0f), "up before it starts");
    UT_ASSERT_MSG(about(scene3dFlagLowered(0.0f), 0.0f), "up as it starts");
    UT_ASSERT_MSG(about(scene3dFlagLowered(lower * 0.5f), 0.5f),
                "half way down half way through coming down");
    UT_ASSERT_MSG(scene3dFlagLowered(lower * 0.1f) < 0.1f,
                "starts down slowly");
    UT_ASSERT_MSG(about(scene3dFlagLowered(lower), 1.0f), "at the foot");
    UT_ASSERT_MSG(about(scene3dFlagLowered(lower + wait * 0.5f), 1.0f),
                "waits at the foot");
    UT_ASSERT_MSG(about(scene3dFlagLowered(lower + wait + raise * 0.5f), 0.5f),
                "half way up half way through going up");
    UT_ASSERT_MSG(about(scene3dFlagLowered(SCENE3D_FLAG_SECONDS), 0.0f),
                "back up at the end");
    UT_ASSERT_MSG(about(scene3dFlagLowered(SCENE3D_FLAG_SECONDS + 5.0f), 0.0f),
                "and stays up");
    for (float t = 0.0f; t <= SCENE3D_FLAG_SECONDS; t += 0.01f) {
        float l = scene3dFlagLowered(t);
        if (t <= lower && l < prev - 1e-6f) down = false;
        if (t >= lower + wait && l > prev + 1e-6f) up = false;
        prev = l;
    }
    UT_ASSERT_MSG(down, "only ever comes down while coming down");
    UT_ASSERT_MSG(up, "only ever goes up while going up");
    return 0;
}

/* What starts a flag: a base in sight before and after, drawn in another
 * colour, however many change at once. Not the first list, a base coming
 * into sight or one out of sight. */
int run_scene3d_flags_changes(void) {
    Scene3dFlags f;
    Scene3dFlagBase b[3];
    uint8_t sq[SCENE3D_FLAGS_MOVING][2], rgba[SCENE3D_FLAGS_MOVING][4];
    uint8_t enemy[4], own[4];
    float down[SCENE3D_FLAGS_MOVING][4];
    scene3dGroundBaseColour(BASE_EVIL, enemy);
    scene3dGroundBaseColour(BASE_GOOD, own);

    scene3dFlagsReset(&f);
    b[0] = flagBase(10, 20, BASE_EVIL, true);
    b[1] = flagBase(30, 40, BASE_NEUTRAL, true);
    b[2] = flagBase(50, 60, BASE_EVIL, false);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, b, 3) == 0, "nothing from the first list");
    b[0] = flagBase(10, 20, BASE_GOOD, true);
    b[1] = flagBase(30, 40, BASE_GOOD, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, b, 3) == 2 && f.moveCount == 2,
                "two bases changed at once, as an alliance does: both flags");

    scene3dFlagsReset(&f);
    b[0] = flagBase(10, 20, BASE_EVIL, true);
    b[1] = flagBase(30, 40, BASE_NEUTRAL, true);
    b[2] = flagBase(50, 60, BASE_EVIL, false);
    scene3dFlagsSee(&f, b, 2);
    b[2] = flagBase(50, 60, BASE_GOOD, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, b, 3) == 0,
                "a base that comes into sight in another colour: no flag");
    b[2] = flagBase(50, 60, BASE_EVIL, false);
    scene3dFlagsSee(&f, b, 3);
    b[2] = flagBase(50, 60, BASE_GOOD, false);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, b, 3) == 0,
                "a remembered base that changes: no flag");

    b[0] = flagBase(10, 20, BASE_GOOD, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, b, 3) == 1 && scene3dFlagsMoving(&f),
                "a base in sight taken: its flag starts down");
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_MOVING) == 1 &&
                    sq[0][0] == 10 && sq[0][1] == 20 &&
                    memcmp(rgba[0], enemy, 4) == 0,
                "the base is held in the colour it had");
    UT_ASSERT_MSG(scene3dFlagsSee(&f, b, 3) == 0, "the same list again: nothing");
    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.5f);
    UT_ASSERT_MSG(scene3dFlagsDownIn(&f, 0.4f, down, SCENE3D_FLAGS_MOVING) == 1 &&
                    about(down[0][0], 10.0f) && about(down[0][1], 20.0f) &&
                    down[0][2] > 0.1f && down[0][2] < 0.3f,
                "half way down, lowered by about half the drop");
    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.5f + SCENE3D_FLAG_WAIT_SECONDS * 0.3f);
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_MOVING) == 0,
                "at the foot of the pole it is held no longer");
    UT_ASSERT_MSG(scene3dFlagsDownIn(&f, 0.4f, down, SCENE3D_FLAGS_MOVING) == 1 &&
                    about(down[0][2], 0.4f),
                "and lowered the whole drop");
    UT_ASSERT_MSG(scene3dFlagsDownIn(&f, 0.0f, down, SCENE3D_FLAGS_MOVING) == 0,
                "a model with no cloth lowers nothing");
    run(&f, SCENE3D_FLAG_SECONDS);
    UT_ASSERT_MSG(!scene3dFlagsMoving(&f), "back up, it stops");

    /* A base going out of sight stops its flag. */
    b[0] = flagBase(10, 20, BASE_EVIL, true);
    scene3dFlagsSee(&f, b, 3);
    UT_ASSERT_MSG(scene3dFlagsMoving(&f), "taken back: down again");
    b[0].live = false;
    scene3dFlagsSee(&f, b, 3);
    UT_ASSERT_MSG(!scene3dFlagsMoving(&f), "out of sight: stopped");

    /* More than SCENE3D_FLAGS_MOVING at once, one at a time: the rest only
       change colour. */
    {
        Scene3dFlagBase many[SCENE3D_FLAGS_MOVING + 2];
        int started = 0;
        scene3dFlagsReset(&f);
        for (int i = 0; i < SCENE3D_FLAGS_MOVING + 2; i++) {
            many[i] = flagBase(i, 0, BASE_NEUTRAL, true);
        }
        scene3dFlagsSee(&f, many, SCENE3D_FLAGS_MOVING + 2);
        for (int i = 0; i < SCENE3D_FLAGS_MOVING + 2; i++) {
            many[i] = flagBase(i, 0, BASE_GOOD, true);
            started += scene3dFlagsSee(&f, many, SCENE3D_FLAGS_MOVING + 2);
            scene3dFlagsStep(&f, FRAME);
        }
        UT_ASSERT_MSG(started == SCENE3D_FLAGS_MOVING,
                    "no more flags move than the drawer lowers");
    }
    (void)own;
    return 0;
}

/* A base taken again while its flag moves: coming down, it goes on down
 * and is held in the colour it first had; waiting or going up, it starts
 * down again from where it is, held in the colour that was going up. Reset
 * stops everything and the next list starts nothing. */
int run_scene3d_flags_again(void) {
    Scene3dFlags f;
    Scene3dFlagBase b;
    uint8_t sq[SCENE3D_FLAGS_MOVING][2], rgba[SCENE3D_FLAGS_MOVING][4];
    uint8_t enemy[4], neutral[4], own[4];
    float down[SCENE3D_FLAGS_MOVING][4];
    scene3dGroundBaseColour(BASE_EVIL, enemy);
    scene3dGroundBaseColour(BASE_NEUTRAL, neutral);
    scene3dGroundBaseColour(BASE_GOOD, own);

    scene3dFlagsReset(&f);
    b = flagBase(5, 5, BASE_NEUTRAL, true);
    scene3dFlagsSee(&f, &b, 1);
    b = flagBase(5, 5, BASE_EVIL, true);
    scene3dFlagsSee(&f, &b, 1);
    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.3f);
    b = flagBase(5, 5, BASE_GOOD, true);
    scene3dFlagsSee(&f, &b, 1);
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_MOVING) == 1 &&
                    memcmp(rgba[0], neutral, 4) == 0,
                "taken again coming down: still held in its first colour");
    UT_ASSERT_MSG(f.moveCount == 1 && f.move[0].age > 0.1f,
                "and goes on down from where it was");

    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.7f + SCENE3D_FLAG_WAIT_SECONDS +
                SCENE3D_FLAG_RAISE_SECONDS * 0.5f);
    scene3dFlagsDownIn(&f, 1.0f, down, SCENE3D_FLAGS_MOVING);
    float was = down[0][2];
    UT_ASSERT_MSG(was > 0.2f && was < 0.8f, "half way up");
    b = flagBase(5, 5, BASE_EVIL, true);
    scene3dFlagsSee(&f, &b, 1);
    scene3dFlagsDownIn(&f, 1.0f, down, SCENE3D_FLAGS_MOVING);
    UT_ASSERT_MSG(fabsf(down[0][2] - was) < 1e-3f,
                "taken again going up: down again from where it is");
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_MOVING) == 1 &&
                    memcmp(rgba[0], own, 4) == 0,
                "held in the colour that was going up");
    run(&f, SCENE3D_FLAG_SECONDS);
    UT_ASSERT_MSG(!scene3dFlagsMoving(&f), "and then back up and stopped");

    b = flagBase(5, 5, BASE_GOOD, true);
    scene3dFlagsSee(&f, &b, 1);
    UT_ASSERT_MSG(scene3dFlagsMoving(&f), "taken once more");
    scene3dFlagsReset(&f);
    UT_ASSERT_MSG(!scene3dFlagsMoving(&f), "a reset stops it");
    b = flagBase(5, 5, BASE_EVIL, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 0,
                "and the first list after it starts nothing");
    (void)enemy;
    return 0;
}

/* How far a base model's flag comes down: the built-in's and the fuller
 * one's to just above the foot of the pole, nothing for a model with no
 * cloth, and the ground for cloth with no pole. */
int run_scene3d_flags_drop(void) {
    Scene3dMesh m;
    uint8_t rgba[4];
    float drop;
    scene3dGroundBaseColour(BASE_GOOD, rgba);

    scene3dMeshInit(&m);
    UT_ASSERT_MSG(scene3dModelBase(&m, rgba), "the built-in base builds");
    drop = scene3dFlagDropOf(&m);
    /* Its cloth's foot is 0.18 under the pole's top, and its pole stands on
       a post 0.28 up. */
    UT_ASSERT_MSG(about(drop, SCENE3D_BASE_POLE_TOP - 0.18f - 0.28f - 0.01f),
                "the built-in base's flag comes down to the post");
    scene3dMeshFree(&m);

    scene3dMeshInit(&m);
    UT_ASSERT_MSG(scene3dModelBaseFull(&m, rgba, false), "the fuller base builds");
    drop = scene3dFlagDropOf(&m);
    UT_ASSERT_MSG(drop > 0.5f && drop < SCENE3D_BASE_POLE_TOP,
                "the fuller base's flag comes most of the way down");
    for (uint32_t i = 0; i < m.vertCount; i++) {
        if (SCENE3D_VERTEX_NAMED(&m.verts[i]) &&
            m.verts[i].tag[0] == SCENE3D_MATERIAL_CLOTH) {
            UT_ASSERT_MSG(m.verts[i].pos[1] - drop > 0.06f,
                        "and stays above its footing");
        }
    }
    scene3dMeshFree(&m);

    /* Cloth with nothing else: down to the ground. Plain boxes: none. */
    scene3dMeshInit(&m);
    {
        const float lo[3] = {0.0f, 0.5f, 0.0f}, hi[3] = {0.2f, 0.7f, 0.01f};
        UT_ASSERT_MSG(scene3dMeshAddBox(&m, lo, hi, rgba, SCENE3D_FACE_ALL),
                      "a box builds");
    }
    UT_ASSERT_MSG(about(scene3dFlagDropOf(&m), 0.0f),
                "no cloth: no drop");
    for (uint32_t i = 0; i < m.vertCount; i++) {
        m.verts[i].tag[0] = SCENE3D_MATERIAL_CLOTH;
        m.verts[i].tag[1] = m.verts[i].pos[0];
    }
    UT_ASSERT_MSG(about(scene3dFlagDropOf(&m), 0.5f - 0.01f),
                "cloth with no pole comes down to the ground");
    scene3dMeshFree(&m);
    UT_ASSERT_MSG(about(scene3dFlagDropOf(NULL), 0.0f), "nothing: no drop");
    return 0;
}

static Scene3dFlagBase deadBase(int mx, int my, uint8_t tile, bool live,
                                bool dead) {
    Scene3dFlagBase b = flagBase(mx, my, tile, live);
    b.dead = dead;
    return b;
}

/* How far down the one flag on (mx, my) is, for a drop of 1; 0 for none. */
static float loweredAt(const Scene3dFlags *f, int mx, int my) {
    float down[SCENE3D_FLAGS_DOWN][4];
    int n = scene3dFlagsDownIn(f, 1.0f, down, SCENE3D_FLAGS_DOWN);
    for (int i = 0; i < n; i++) {
        if (about(down[i][0], (float)mx) && about(down[i][1], (float)my)) {
            return down[i][2];
        }
    }
    return 0.0f;
}

/* A dead base keeps its flag at the foot of its pole, in its own colour,
 * for as long as it is dead, and raises it when it comes back: in sight it
 * comes down and goes up, otherwise it is down or up at once. A dead base
 * taken stays down in its new owner's colour. */
int run_scene3d_flags_dead(void) {
    Scene3dFlags f;
    Scene3dFlagBase b;
    uint8_t sq[SCENE3D_FLAGS_DOWN][2], rgba[SCENE3D_FLAGS_DOWN][4];
    uint8_t own[4], enemy[4];
    scene3dGroundBaseColour(BASE_GOOD, own);
    scene3dGroundBaseColour(BASE_EVIL, enemy);

    /* Dead in the first list: down at once, and nothing started. */
    scene3dFlagsReset(&f);
    b = deadBase(5, 6, BASE_GOOD, true, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 0,
                  "a base dead in the first list starts nothing");
    UT_ASSERT_MSG(scene3dFlagsMoving(&f) && about(loweredAt(&f, 5, 6), 1.0f),
                  "but its flag is at the foot of its pole");
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_DOWN) == 0,
                  "and the base is drawn in its own colour");
    run(&f, SCENE3D_FLAG_SECONDS * 3.0f);
    UT_ASSERT_MSG(about(loweredAt(&f, 5, 6), 1.0f),
                  "it stays there while the base is dead");

    /* Comes back in sight: straight back up. */
    b = deadBase(5, 6, BASE_GOOD, true, false);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 0, "coming back starts none");
    run(&f, SCENE3D_FLAG_RAISE_SECONDS * 0.5f);
    {
        float half = loweredAt(&f, 5, 6);
        UT_ASSERT_MSG(half > 0.3f && half < 0.7f,
                      "half way through going up, half way up (%.3f)", half);
    }
    run(&f, SCENE3D_FLAG_RAISE_SECONDS * 0.6f);
    UT_ASSERT_MSG(!scene3dFlagsMoving(&f), "back up, it stops");

    /* Dies in sight: down, and kept there. */
    b = deadBase(5, 6, BASE_GOOD, true, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 1,
                  "a base in sight dying starts its flag down");
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_DOWN) == 1 &&
                      memcmp(rgba[0], own, 4) == 0,
                  "in the owner's colour");
    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.5f);
    {
        float half = loweredAt(&f, 5, 6);
        UT_ASSERT_MSG(half > 0.3f && half < 0.7f,
                      "half way through coming down, half way down (%.3f)",
                      half);
    }
    run(&f, SCENE3D_FLAG_SECONDS * 3.0f);
    UT_ASSERT_MSG(about(loweredAt(&f, 5, 6), 1.0f),
                  "and it waits at the foot, not going back up");
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 0, "the same list: nothing");

    /* Taken while dead: still down, now in the new owner's colour. */
    b = deadBase(5, 6, BASE_EVIL, true, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 0,
                  "a dead base taken starts nothing");
    UT_ASSERT_MSG(about(loweredAt(&f, 5, 6), 1.0f) &&
                      scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_DOWN) == 0,
                  "its flag stays down and the base takes the new colour");

    /* Out of sight while dead: still down. Back while out of sight: up at
       once. */
    b = deadBase(5, 6, BASE_EVIL, false, true);
    scene3dFlagsSee(&f, &b, 1);
    UT_ASSERT_MSG(about(loweredAt(&f, 5, 6), 1.0f),
                  "a dead base out of sight keeps its flag down");
    b = deadBase(5, 6, BASE_EVIL, false, false);
    scene3dFlagsSee(&f, &b, 1);
    UT_ASSERT_MSG(!scene3dFlagsMoving(&f),
                  "come back out of sight: its flag is up at once");
    b = deadBase(5, 6, BASE_EVIL, false, true);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 0 &&
                      about(loweredAt(&f, 5, 6), 1.0f),
                  "dying out of sight: down at once, nothing started");
    b = deadBase(5, 6, BASE_EVIL, true, true);
    scene3dFlagsSee(&f, &b, 1);
    UT_ASSERT_MSG(about(loweredAt(&f, 5, 6), 1.0f),
                  "coming into sight dead: still down");

    /* Back while still coming down: up again from where it is. */
    b = deadBase(5, 6, BASE_EVIL, true, false);
    scene3dFlagsSee(&f, &b, 1);
    run(&f, SCENE3D_FLAG_SECONDS);
    b = deadBase(5, 6, BASE_EVIL, true, true);
    scene3dFlagsSee(&f, &b, 1);
    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.4f);
    {
        float was = loweredAt(&f, 5, 6);
        b = deadBase(5, 6, BASE_EVIL, true, false);
        scene3dFlagsSee(&f, &b, 1);
        UT_ASSERT_MSG(fabsf(loweredAt(&f, 5, 6) - was) < 1e-3f,
                      "back while coming down: from where it is");
        scene3dFlagsStep(&f, FRAME);
        UT_ASSERT_MSG(loweredAt(&f, 5, 6) < was, "and going up");
    }

    /* Taken while its flag came down for a capture, then dead: it stays
       down, and in the old colour only while still coming down. */
    scene3dFlagsReset(&f);
    b = deadBase(7, 7, BASE_EVIL, true, false);
    scene3dFlagsSee(&f, &b, 1);
    b = deadBase(7, 7, BASE_GOOD, true, false);
    UT_ASSERT_MSG(scene3dFlagsSee(&f, &b, 1) == 1, "taken: down it comes");
    run(&f, SCENE3D_FLAG_LOWER_SECONDS * 0.3f);
    b = deadBase(7, 7, BASE_GOOD, true, true);
    scene3dFlagsSee(&f, &b, 1);
    UT_ASSERT_MSG(scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_DOWN) == 1 &&
                      memcmp(rgba[0], enemy, 4) == 0,
                  "dead as it comes down: still held in the colour it had");
    run(&f, SCENE3D_FLAG_SECONDS * 2.0f);
    UT_ASSERT_MSG(about(loweredAt(&f, 7, 7), 1.0f) &&
                      scene3dFlagsHeldIn(&f, sq, rgba, SCENE3D_FLAGS_DOWN) == 0,
                  "then kept at the foot in its new colour");

    /* No more kept than the drawer lowers. */
    {
        Scene3dFlagBase many[SCENE3D_FLAGS_KEPT + 2];
        scene3dFlagsReset(&f);
        for (int i = 0; i < SCENE3D_FLAGS_KEPT + 2; i++) {
            many[i] = deadBase(i, 1, BASE_GOOD, true, true);
        }
        scene3dFlagsSee(&f, many, SCENE3D_FLAGS_KEPT + 2);
        UT_ASSERT_MSG(f.moveCount == SCENE3D_FLAGS_KEPT,
                      "%d flags kept for %d dead bases", f.moveCount,
                      SCENE3D_FLAGS_KEPT + 2);
        scene3dFlagsReset(&f);
        UT_ASSERT_MSG(!scene3dFlagsMoving(&f), "a reset puts them all up");
    }
    return 0;
}

/* The flags of dead bases at a quality that does not move them: each dead
 * base's all the way down, nothing for a live one or for a model with no
 * cloth. And BaseFlagDeadLowered in a skin's [Scene3d]. */
int run_scene3d_flags_kept(void) {
    Scene3dFlagBase b[3];
    float down[SCENE3D_FLAGS_DOWN][4];
    SkinScene3d skin;
    Scene3dLook look;
    static const char kOff[] = "[Scene3d]\nBaseFlagDeadLowered=Off\n";
    static const char kOn[] = "[Scene3d]\nBaseFlagDeadLowered=on\n";

    b[0] = deadBase(1, 2, BASE_GOOD, true, false);
    b[1] = deadBase(3, 4, BASE_EVIL, false, true);
    b[2] = deadBase(5, 6, BASE_GOOD, true, true);
    UT_ASSERT_MSG(scene3dFlagsKeptIn(b, 3, 0.4f, down, SCENE3D_FLAGS_DOWN) == 2,
                  "the two dead bases' flags");
    UT_ASSERT_MSG(about(down[0][0], 3.0f) && about(down[0][1], 4.0f) &&
                      about(down[0][2], 0.4f) && about(down[1][0], 5.0f) &&
                      about(down[1][2], 0.4f),
                  "each on its square, all the way down");
    UT_ASSERT_MSG(scene3dFlagsKeptIn(b, 3, 0.4f, down, 1) == 1,
                  "no more than asked for");
    UT_ASSERT_MSG(scene3dFlagsKeptIn(b, 3, 0.0f, down, SCENE3D_FLAGS_DOWN) == 0,
                  "a model with no cloth lowers nothing");
    UT_ASSERT_MSG(scene3dFlagsKeptIn(NULL, 3, 0.4f, down, SCENE3D_FLAGS_DOWN) ==
                      0,
                  "no bases, nothing");

    scene3dLookBuiltIn(&look);
    UT_ASSERT_MSG(!look.deadFlagsUp, "the built-in look lowers them");
    skinScene3dParseIni(kOff, sizeof(kOff) - 1, &skin);
    UT_ASSERT_MSG(skin.baseFlagDeadLowered == SKIN_SWITCH_OFF, "Off reads");
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT_MSG(look.deadFlagsUp, "and leaves dead bases' flags up");
    skinScene3dParseIni(kOn, sizeof(kOn) - 1, &skin);
    UT_ASSERT_MSG(skin.baseFlagDeadLowered == SKIN_SWITCH_ON, "on reads");
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT_MSG(!look.deadFlagsUp, "and lowers them");
    skinScene3dClear(&skin);
    UT_ASSERT_MSG(skin.baseFlagDeadLowered == SKIN_CHOICE_NONE,
                  "absent is no choice");
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT_MSG(!look.deadFlagsUp, "which lowers them");
    UT_ASSERT_MSG(skinScene3dApplyKey(&skin, "BaseFlagDeadLowered", "Half") &&
                      skin.baseFlagDeadLowered == SKIN_CHOICE_NONE,
                  "a word that is neither leaves it as it was");
    return 0;
}
