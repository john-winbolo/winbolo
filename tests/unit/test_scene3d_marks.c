/*
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Scene3D marks tests
 *Filename:      test_scene3d_marks.c
 *Purpose:
 *  The marks the 3D view draws by the classic view's and
 *  the full screen map's rules: which build square is
 *  marked and when it is faint, which notice covers the
 *  picture, the respawn ring's clock and spotlight, the
 *  ground ring the ring is laid on, the item view's border
 *  and the voice glyph beside a name.
 *********************************************************/

#include <math.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "scene3d/scene3d_marks.h"
#include "overview_marks.h"
#include "tank_label.h"

int run_scene3d_marks_build_square(void) {
    Scene3dBuildSquare sq;

    /* Nothing chosen, nothing steering, nothing locked in: no mark. */
    memset(&sq, 0x55, sizeof(sq));
    UT_ASSERT(!scene3dMarksBuildSquare(false, 1, 2, false, 3, 4, false, 5, 6,
                                       &sq));

    /* The pointer's square on the picture, solid. */
    UT_ASSERT(scene3dMarksBuildSquare(true, 10, 11, false, 0, 0, true, 10, 11,
                                      &sq));
    UT_ASSERT(sq.x == 10 && sq.y == 11 && !sq.faint);

    /* Cursor mode on: the controller's square, solid, wherever the pointer
       rests and whatever is locked in. */
    UT_ASSERT(scene3dMarksBuildSquare(true, 10, 11, true, 40, 41, true, 40, 41,
                                      &sq));
    UT_ASSERT(sq.x == 40 && sq.y == 41 && !sq.faint);
    UT_ASSERT(scene3dMarksBuildSquare(false, 0, 0, true, 40, 41, true, 40, 41,
                                      &sq));
    UT_ASSERT(sq.x == 40 && sq.y == 41 && !sq.faint);

    /* The pointer off the picture with a target locked in: that target,
       faint, as the full screen map draws it with the pointer off the map. */
    UT_ASSERT(scene3dMarksBuildSquare(false, 0, 0, false, 0, 0, true, 77, 78,
                                      &sq));
    UT_ASSERT(sq.x == 77 && sq.y == 78 && sq.faint);

    /* No out: nothing written and nothing claimed. */
    UT_ASSERT(!scene3dMarksBuildSquare(true, 1, 1, false, 0, 0, false, 0, 0,
                                       NULL));
    return 0;
}

int run_scene3d_marks_notice(void) {
    /* The countdown while the start delay lasts, and nothing after it. */
    UT_ASSERT(scene3dMarksNotice(1) == SCENE3D_NOTICE_START_DELAY);
    UT_ASSERT(scene3dMarksNotice(10 * GAME_NUMGAMETICKS_SEC) ==
              SCENE3D_NOTICE_START_DELAY);
    UT_ASSERT(scene3dMarksNotice(0) == SCENE3D_NOTICE_NONE);
    UT_ASSERT(scene3dMarksNotice(-5) == SCENE3D_NOTICE_NONE);

    /* Whole seconds, counted down as the classic view counts them. */
    UT_ASSERT(scene3dMarksStartSeconds(10 * GAME_NUMGAMETICKS_SEC,
                                       GAME_NUMGAMETICKS_SEC) == 10);
    UT_ASSERT(scene3dMarksStartSeconds(10 * GAME_NUMGAMETICKS_SEC - 1,
                                       GAME_NUMGAMETICKS_SEC) == 9);
    UT_ASSERT(scene3dMarksStartSeconds(1, GAME_NUMGAMETICKS_SEC) == 0);
    UT_ASSERT(scene3dMarksStartSeconds(100, 0) == 0);
    return 0;
}

int run_scene3d_marks_respawn(void) {
    OverviewRespawnClock c;
    Uint64 elapsed = 0;
    Uint8 alpha = 0;
    float hole = 0.0f, feather = 0.0f;

    /* A view that first sees a tank alive starts nothing; nor does one that
       first sees it dead and then sees it come back only after a first
       look. */
    memset(&c, 0, sizeof(c));
    UT_ASSERT(!overviewRespawnClockStep(&c, true, 1000));
    UT_ASSERT(!overviewRespawnClockElapsed(&c, 1000, &elapsed));
    UT_ASSERT(!overviewRespawnClockStep(&c, true, 1016));

    /* Death, then the respawn: the ring starts on the frame it is back. */
    UT_ASSERT(!overviewRespawnClockStep(&c, false, 2000));
    UT_ASSERT(overviewRespawnClockStep(&c, true, 3000));
    UT_ASSERT(overviewRespawnClockElapsed(&c, 3100, &elapsed) &&
              elapsed == 100);
    /* Running on while alive, over at the end of the ring's two stages. */
    UT_ASSERT(!overviewRespawnClockStep(&c, true, 3200));
    UT_ASSERT(overviewRespawnClockElapsed(&c, 3000 + OVERVIEW_RESPAWN_TOTAL_MS - 1,
                                          &elapsed));
    UT_ASSERT(!overviewRespawnClockElapsed(&c, 3000 + OVERVIEW_RESPAWN_TOTAL_MS,
                                           &elapsed));
    UT_ASSERT(!overviewRespawnClockElapsed(&c, 3000 + 10, &elapsed));

    /* Dying again ends a ring still running. */
    memset(&c, 0, sizeof(c));
    overviewRespawnClockStep(&c, false, 10);
    UT_ASSERT(overviewRespawnClockStep(&c, true, 20));
    UT_ASSERT(!overviewRespawnClockStep(&c, false, 30));
    UT_ASSERT(!overviewRespawnClockElapsed(&c, 40, &elapsed));

    /* A respawn at tick 0 still runs. */
    memset(&c, 0, sizeof(c));
    overviewRespawnClockStep(&c, false, 0);
    UT_ASSERT(overviewRespawnClockStep(&c, true, 0));
    UT_ASSERT(overviewRespawnClockElapsed(&c, 5, &elapsed));

    /* The spotlight: darkest at the cut, the disc at its starting size,
       opening as the dark goes, and gone by its time. */
    UT_ASSERT(overviewRespawnDimAt(0, &alpha, &hole, &feather));
    UT_ASSERT(alpha == OVERVIEW_RESPAWN_DIM_ALPHA);
    UT_ASSERT(fabsf(hole - OVERVIEW_RESPAWN_DIM_HOLE_SQ) < 1e-4f);
    UT_ASSERT(fabsf(feather - OVERVIEW_RESPAWN_DIM_FEATHER_SQ) < 1e-4f);
    UT_ASSERT(overviewRespawnDimAt(OVERVIEW_RESPAWN_DIM_MS / 2, &alpha, &hole,
                                   &feather));
    UT_ASSERT(alpha < OVERVIEW_RESPAWN_DIM_ALPHA / 3);
    UT_ASSERT(hole > OVERVIEW_RESPAWN_DIM_HOLE_SQ &&
              hole < OVERVIEW_RESPAWN_DIM_OPEN_SQ);
    UT_ASSERT(!overviewRespawnDimAt(OVERVIEW_RESPAWN_DIM_MS, &alpha, &hole,
                                    &feather));

    /* The ring closes from seven squares across onto the tank and is gone
       when the clock is. */
    {
        RingAnim ring = overviewRespawnRingAnim();
        float radius = 0.0f, fade = 0.0f;
        UT_ASSERT(ringAnimAt(&ring, 0, &radius, &fade));
        UT_ASSERT(fabsf(radius - OVERVIEW_RESPAWN_RING_START_SQ) < 1e-3f);
        UT_ASSERT(ringAnimAt(&ring, OVERVIEW_RESPAWN_RING_MS, &radius, &fade));
        UT_ASSERT(fabsf(radius - OVERVIEW_RESPAWN_RING_END_SQ) < 1e-2f);
        UT_ASSERT(!ringAnimAt(&ring, OVERVIEW_RESPAWN_TOTAL_MS, &radius, &fade));
    }
    return 0;
}

/* A camera looking straight down: 10 pixels a square, the map's (50, 50) at
 * the picture's (200, 150). */
static bool projectDown(const void *ctx, float mapX, float mapY, float *sx,
                        float *sy) {
    (void)ctx;
    *sx = 200.0f + (mapX - 50.0f) * 10.0f;
    *sy = 150.0f + (mapY - 50.0f) * 10.0f;
    return true;
}

/* The same, with everything south of map y 52 behind the camera. */
static bool projectHalf(const void *ctx, float mapX, float mapY, float *sx,
                        float *sy) {
    if (mapY > 52.0f) return false;
    return projectDown(ctx, mapX, mapY, sx, sy);
}

static bool projectNone(const void *ctx, float mapX, float mapY, float *sx,
                        float *sy) {
    (void)ctx; (void)mapX; (void)mapY; (void)sx; (void)sy;
    return false;
}

int run_scene3d_marks_ground_ring(void) {
    float pts[SCENE3D_MARKS_RING_MAX][2];
    int i;

    /* Seen from straight above, the ground's circle is a circle round the
       middle at its radius in squares times the square's size. */
    UT_ASSERT(scene3dMarksGroundRing(projectDown, NULL, 50.0f, 50.0f, 3.0f, 32,
                                     pts));
    for (i = 0; i < 32; i++) {
        float dx = pts[i][0] - 200.0f, dy = pts[i][1] - 150.0f;
        UT_ASSERT_MSG(fabsf(sqrtf(dx * dx + dy * dy) - 30.0f) < 0.01f,
                      "point %d at %.2f %.2f", i, pts[i][0], pts[i][1]);
    }
    /* The first point is due east and they go round towards the south. */
    UT_ASSERT(fabsf(pts[0][0] - 230.0f) < 0.01f && fabsf(pts[0][1] - 150.0f) < 0.01f);
    UT_ASSERT(pts[8][1] > 175.0f);

    /* Where the circle passes behind the camera its points are pulled in to
       the edge of what is in front, along their own radius. */
    UT_ASSERT(scene3dMarksGroundRing(projectHalf, NULL, 50.0f, 50.0f, 4.0f, 32,
                                     pts));
    for (i = 0; i < 32; i++) {
        float dx = pts[i][0] - 200.0f, dy = pts[i][1] - 150.0f;
        float r = sqrtf(dx * dx + dy * dy);
        UT_ASSERT(pts[i][1] <= 170.0f + 0.01f);
        UT_ASSERT(r <= 40.0f + 0.01f);
    }
    /* Due south: pulled in to two squares, the edge. */
    UT_ASSERT(fabsf(pts[8][1] - 170.0f) < 0.2f && fabsf(pts[8][0] - 200.0f) < 0.01f);
    /* Due north is in front and left where it is. */
    UT_ASSERT(fabsf(pts[24][1] - 110.0f) < 0.01f);

    /* The middle behind the camera: no ring. */
    UT_ASSERT(!scene3dMarksGroundRing(projectNone, NULL, 50.0f, 50.0f, 1.0f, 16,
                                      pts));
    UT_ASSERT(!scene3dMarksGroundRing(NULL, NULL, 50.0f, 50.0f, 1.0f, 16, pts));
    return 0;
}

int run_scene3d_marks_item_border(void) {
    SDL_FRect runs[4];
    int n;

    /* A 1280 by 720 picture placed at (0, 30): a 3 px frame, 2 px in from
       its edge, closed at the corners. */
    n = overviewItemBorderRuns(0.0f, 30.0f, 1280, 720, runs);
    UT_ASSERT(n == 4);
    UT_ASSERT(runs[0].x == 2.0f && runs[0].y == 32.0f && runs[0].w == 1276.0f &&
              runs[0].h == 3.0f);
    UT_ASSERT(runs[1].y == 30.0f + 720.0f - 2.0f - 3.0f);
    UT_ASSERT(runs[2].x == 2.0f && runs[2].y == 35.0f && runs[2].w == 3.0f &&
              runs[2].h == 716.0f - 6.0f);
    UT_ASSERT(runs[3].x == 2.0f + 1276.0f - 3.0f);

    /* The weight follows the height, between its floor and its cap. */
    n = overviewItemBorderRuns(0.0f, 0.0f, 300, 200, runs);
    UT_ASSERT(n == 4 && runs[0].h == (float)OVERVIEW_ITEM_BORDER_MIN);
    n = overviewItemBorderRuns(0.0f, 0.0f, 4000, 2160, runs);
    UT_ASSERT(n == 4 && runs[0].h == (float)OVERVIEW_ITEM_BORDER_MAX);

    /* No room at all: nothing. */
    UT_ASSERT(overviewItemBorderRuns(0.0f, 0.0f, 4, 4, runs) == 0);
    return 0;
}

int run_scene3d_marks_voice_glyph(void) {
    TankLabelFacts f;

    memset(&f, 0, sizeof(f));
    UT_ASSERT(!tankLabelVoiceShown(NULL));
    UT_ASSERT(!tankLabelVoiceShown(&f));

    /* Talking, with glyphs on, over someone else's tank. */
    f.showMicIcons = true;
    f.voice = TANK_LABEL_VOICE_TALKING;
    UT_ASSERT(tankLabelVoiceShown(&f));
    f.voice = TANK_LABEL_VOICE_SELF_MUTED;
    UT_ASSERT(tankLabelVoiceShown(&f));

    /* Never over the viewer's own tank, never with glyphs off, and not for a
       state with no glyph. */
    f.isSelf = true;
    UT_ASSERT(!tankLabelVoiceShown(&f));
    f.isSelf = false;
    f.showMicIcons = false;
    UT_ASSERT(!tankLabelVoiceShown(&f));
    f.showMicIcons = true;
    f.voice = TANK_LABEL_VOICE_NONE;
    UT_ASSERT(!tankLabelVoiceShown(&f));

    /* The bot, ally and length facts do not change it. */
    f.voice = TANK_LABEL_VOICE_TALKING;
    f.isBot = true;
    f.isAlly = true;
    f.longLabels = true;
    UT_ASSERT(tankLabelVoiceShown(&f));
    return 0;
}
