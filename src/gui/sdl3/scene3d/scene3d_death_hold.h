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
 *Name:          Scene3D Death Hold
 *Filename:      scene3d_death_hold.h
 *Purpose:
 *  When the player's own tank dies the game blacks out its
 *  view part way through the wait before it comes back
 *  (overviewMapDeathBlackout). The 3D view puts that black
 *  off until a set number of ticks of the wait are left, so
 *  the death is seen through: a tank that drowns going
 *  under, and one killed by a shell or a mine breaking in
 *  two, its fireball going off and the top half coming down.
 *  Then the black fades in over a scene still drawn. This
 *  is that timing with nothing drawn, counted on the wait
 *  left, so the tank comes back when it always did. The 2D
 *  view and its static are not changed by it.
 *********************************************************/

#ifndef SCENE3D_DEATH_HOLD_H
#define SCENE3D_DEATH_HOLD_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* How long the 3D view's black takes to fade in over its picture. */
#define SCENE3D_DEATH_FADE_MS 700

/* The ticks of the death wait left when the 3D view's black starts to fade
 * in: with the stock 255-tick wait that is 3 seconds after the death. A wait
 * that starts at or under this is black from the death, as the game's
 * blackout has it. */
#define SCENE3D_DEATH_HOLD_TICKS 105

/* What the 3D view does with the player's own death, stepped once a frame
 * by scene3dDeathHoldStep. All false outside a death that is held, where the
 * game's blackout is the 3D view's black. */
typedef struct Scene3dDeathHold {
  bool shown;    /* its picture is still shown with no black over it */
  bool fading;   /* the black is fading in over a scene still drawn */
  bool seen;     /* this death was shown before its black began, which is
                    what lets the scene be drawn under the fade */
  bool wasBlack; /* the game's blackout was on at the last step */
  bool held;     /* the death it is for is held: settled when the game's
                    blackout comes on, and kept until it goes off */
} Scene3dDeathHold;

/* The ticks of the wait left when the black is over the whole picture and
 * the scene stops being drawn: SCENE3D_DEATH_HOLD_TICKS less the fade, at
 * `ticksPerSecond` game ticks a second. */
int scene3dDeathHoldBlackTicks(int ticksPerSecond);

/* Steps h on a frame: `black` is the game's blackout for the player's own
 * death, `lastDeath` what the game says killed the tank (LAST_DEATH_BY_*),
 * `sank` whether the 3D view drew it going down in deep sea, and `wait` the
 * ticks of the death wait left. A death is held that was by deep sea, a
 * shell or a mine, or that the 3D view saw sink; one a script did is not.
 * Which it is is settled once, when the game's blackout comes on, and kept
 * until it goes off, so the picture never goes black and comes back. */
void scene3dDeathHoldStep(Scene3dDeathHold *h, bool black, int lastDeath,
                          bool sank, int wait, int ticksPerSecond);

/* Whether the 3D view's black is over its picture: the game's blackout, put
 * off while a held death is shown. */
bool scene3dDeathHoldBlack(const Scene3dDeathHold *h, bool black);

/* Whether the 3D scene is left undrawn for a death: once its black is over
 * the picture, except while that black is still fading in after a held
 * death. */
bool scene3dDeathHoldSceneOff(const Scene3dDeathHold *h, bool black);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_DEATH_HOLD_H */
