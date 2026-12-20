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
 *Name:          Scene3D death hold tests
 *Filename:      test_scene3d_death_hold.c
 *Purpose:
 *  The 3D view keeps its picture after the player's own
 *  tank dies by deep sea, a shell or a mine until
 *  SCENE3D_DEATH_HOLD_TICKS of the wait are left, 3 seconds
 *  after the death with the stock wait, then fades its
 *  black in over a scene still drawn. A death by a script
 *  keeps the game's blackout, as does a wait too short to
 *  hold, and the respawn comes no later for any of it.
 *********************************************************/

#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "overview_map.h"
#include "scene3d/scene3d_death_hold.h"

/* The ticks of a stock death wait (TANK_DEATH_WAIT). */
#define HOLD_WAIT 255

/* What one death looks like in the 3D view, as ticks after the death. */
typedef struct HoldRun {
    int shownFrom, shownTo;   /* the picture shown with the game black;
                                 -1 for never */
    int blackFrom;            /* the 3D view's black first over the picture */
    int fadeTo;               /* the last tick the scene is drawn under it */
    int offFrom;              /* the scene first left undrawn */
    int clearAt;              /* the black first gone again */
    bool flip;                /* the picture came back once black */
} HoldRun;

/* Steps a death through a wait of `wait` ticks, the cause `lastDeath`
 * throughout but `lateDeath` from tick `lateAt` on, and the 3D view having
 * seen the tank sink with `sank`. */
static HoldRun holdRun(int wait, int lastDeath, bool sank, int lateDeath,
                       int lateAt) {
    Scene3dDeathHold h;
    HoldRun r;
    bool wasBlack = false;
    int t;
    memset(&h, 0, sizeof(h));
    r.shownFrom = r.shownTo = r.blackFrom = r.fadeTo = r.offFrom = -1;
    r.clearAt = -1;
    r.flip = false;
    for (t = 0; t <= wait + 2; t++) {
        int left = wait - t < 0 ? 0 : wait - t;
        int cause = t >= lateAt ? lateDeath : lastDeath;
        bool game = overviewMapDeathBlackout(left, cause);
        bool black, off;
        scene3dDeathHoldStep(&h, game, cause, sank && game, left,
                             GAME_NUMGAMETICKS_SEC);
        black = scene3dDeathHoldBlack(&h, game);
        off = scene3dDeathHoldSceneOff(&h, game);
        if (game && h.shown) {
            if (r.shownFrom < 0) r.shownFrom = t;
            r.shownTo = t;
        }
        if (black && r.blackFrom < 0) r.blackFrom = t;
        if (black && !off) r.fadeTo = t;
        if (off && r.offFrom < 0) r.offFrom = t;
        if (!black && wasBlack) {
            if (left > 0) r.flip = true;
            else if (r.clearAt < 0) r.clearAt = t;
        }
        wasBlack = black;
    }
    return r;
}

int run_scene3d_death_hold(void) {
    static const int kHeld[3] = { LAST_DEATH_BY_SHELL, LAST_DEATH_BY_MINES,
                                  LAST_DEATH_BY_DEEPSEA };
    const int hold = HOLD_WAIT - SCENE3D_DEATH_HOLD_TICKS;
    const int fade = SCENE3D_DEATH_FADE_MS * GAME_NUMGAMETICKS_SEC / 1000;
    HoldRun r;
    int i;

    /* The black fades in 3 seconds after the death with the stock wait, and
       is over the whole picture 0.7 seconds on, well before the respawn. */
    UT_ASSERT(hold == 3 * GAME_NUMGAMETICKS_SEC);
    UT_ASSERT(scene3dDeathHoldBlackTicks(GAME_NUMGAMETICKS_SEC) ==
              SCENE3D_DEATH_HOLD_TICKS - fade);
    UT_ASSERT(scene3dDeathHoldBlackTicks(GAME_NUMGAMETICKS_SEC) > 0);

    /* A shell, a mine and the deep sea: the picture is kept from the game's
       blackout to the hold, then the black fades in over the scene, and it
       is gone when the tank comes back. */
    for (i = 0; i < 3; i++) {
        int start = HOLD_WAIT - (kHeld[i] == LAST_DEATH_BY_DEEPSEA
                                     ? STATIC_ON_TICKS_DEEPSEA
                                     : STATIC_ON_TICKS);
        r = holdRun(HOLD_WAIT, kHeld[i], false, kHeld[i], HOLD_WAIT + 10);
        UT_ASSERT_MSG(r.shownFrom == start && r.shownTo == hold - 1,
                      "cause %d: shown %d to %d", kHeld[i], r.shownFrom,
                      r.shownTo);
        UT_ASSERT_MSG(r.blackFrom == hold, "cause %d: black at %d", kHeld[i],
                      r.blackFrom);
        UT_ASSERT(r.fadeTo == hold + fade - 1);
        UT_ASSERT(r.offFrom == hold + fade);
        UT_ASSERT(r.clearAt == HOLD_WAIT);
        UT_ASSERT(!r.flip);
    }

    /* Killed by a script: the game's blackout, from its start. */
    r = holdRun(HOLD_WAIT, LAST_DEATH_BY_SCRIPT, false, LAST_DEATH_BY_SCRIPT,
                HOLD_WAIT + 10);
    UT_ASSERT(r.shownFrom < 0);
    UT_ASSERT(r.blackFrom == HOLD_WAIT - STATIC_ON_TICKS);
    UT_ASSERT(r.offFrom == r.blackFrom && r.fadeTo < 0);
    UT_ASSERT(r.clearAt == HOLD_WAIT && !r.flip);

    /* Seen to sink in the 3D view, whatever the game says killed it: held,
       with the deep sea's blackout or not. */
    r = holdRun(HOLD_WAIT, LAST_DEATH_BY_SCRIPT, true, LAST_DEATH_BY_SCRIPT,
                HOLD_WAIT + 10);
    UT_ASSERT(r.shownFrom == HOLD_WAIT - STATIC_ON_TICKS &&
              r.blackFrom == hold);

    /* Settled when the blackout comes on: a cause learnt later changes
       nothing, either way, and the picture never comes back once black. */
    r = holdRun(HOLD_WAIT, LAST_DEATH_BY_SCRIPT, false, LAST_DEATH_BY_SHELL,
                HOLD_WAIT - STATIC_ON_TICKS + 5);
    UT_ASSERT(r.shownFrom < 0 && !r.flip);
    UT_ASSERT(r.blackFrom == HOLD_WAIT - STATIC_ON_TICKS);
    r = holdRun(HOLD_WAIT, LAST_DEATH_BY_SHELL, false, LAST_DEATH_BY_SCRIPT,
                HOLD_WAIT - STATIC_ON_TICKS + 5);
    UT_ASSERT(r.blackFrom == hold && !r.flip);

    /* A wait that starts at or under the hold is black from the death, as
       the game's blackout has it. */
    r = holdRun(SCENE3D_DEATH_HOLD_TICKS, LAST_DEATH_BY_SHELL, false,
                LAST_DEATH_BY_SHELL, HOLD_WAIT + 10);
    UT_ASSERT(r.shownFrom < 0 && r.blackFrom == 0 && r.offFrom == 0);
    UT_ASSERT(r.clearAt == SCENE3D_DEATH_HOLD_TICKS && !r.flip);

    /* No hold at all, and NULL: the game's blackout as it is. */
    UT_ASSERT(scene3dDeathHoldBlack(NULL, true));
    UT_ASSERT(scene3dDeathHoldSceneOff(NULL, true));
    UT_ASSERT(!scene3dDeathHoldBlack(NULL, false));
    scene3dDeathHoldStep(NULL, true, LAST_DEATH_BY_SHELL, false, 100,
                         GAME_NUMGAMETICKS_SEC);
    return 0;
}
