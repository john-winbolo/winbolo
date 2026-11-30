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
 *Name:          Scene3D base flags
 *Filename:      scene3d_flags.h
 *Purpose:
 *  A base's flag coming down its pole and going back up
 *  when the base changes hands in sight, at ultra quality.
 *  The flag comes down in the colour the base had, waits at
 *  the foot of the pole, and goes up in the new one.
 *
 *  This file keeps the time and the colours: which bases
 *  are lowering their flags, how far down each is, and the
 *  colour each base is still to be built in while its flag
 *  comes down. The drawer moves the flag itself: the cloth
 *  of a base's model (SCENE3D_MATERIAL_CLOTH), whatever
 *  model that is, is lowered in the vertex shader on the
 *  squares the frame names (scene3dGpuSetFlagsDown). No
 *  mesh is built for the motion.
 *
 *  Plain C over the C library, with no GPU, so the unit
 *  tests run it directly.
 *********************************************************/

#ifndef SCENE3D_FLAGS_H
#define SCENE3D_FLAGS_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* How long the flag takes to come down, waits at the foot of the pole and
 * takes to go back up, in seconds. */
#define SCENE3D_FLAG_LOWER_SECONDS 0.70f
#define SCENE3D_FLAG_WAIT_SECONDS  0.35f
#define SCENE3D_FLAG_RAISE_SECONDS 0.75f
#define SCENE3D_FLAG_SECONDS                                       \
  (SCENE3D_FLAG_LOWER_SECONDS + SCENE3D_FLAG_WAIT_SECONDS +        \
   SCENE3D_FLAG_RAISE_SECONDS)

/* The most flags on their way down or up at once; scene3d.vert.hlsl has as
 * many. A base that changes hands while that many are moving changes colour
 * at once. */
#define SCENE3D_FLAGS_MOVING 8
/* The most bases followed. */
#define SCENE3D_FLAGS_BASES 32

/* A base as the view shows it: its square, the colour it is drawn in, and
 * whether its square is in sight (not remembered). */
typedef struct Scene3dFlagBase {
  uint8_t mx, my;
  uint8_t rgba[4];
  bool    live;
} Scene3dFlagBase;

/* A flag on its way down or up: its base's square, the colour it is coming
 * down in, and how long ago it started. */
typedef struct Scene3dFlagMove {
  uint8_t mx, my;
  uint8_t was[4];
  float   age;
} Scene3dFlagMove;

/* The bases seen last and the flags moving. One that is all zeroes is ready,
 * and has seen nothing yet. */
typedef struct Scene3dFlags {
  Scene3dFlagBase base[SCENE3D_FLAGS_BASES];
  int             baseCount;
  bool            primed; /* a list of bases has been seen since the reset */
  Scene3dFlagMove move[SCENE3D_FLAGS_MOVING];
  int             moveCount;
} Scene3dFlags;

/* Forgets every base and stops every flag: for a new map, a new game, a view
 * whose ground is built again or a quality without the flags. The next list
 * seen starts nothing. */
void scene3dFlagsReset(Scene3dFlags *f);

/* Stops every flag where it is, leaving it up, and keeps the bases seen. */
void scene3dFlagsStop(Scene3dFlags *f);

/* The bases the view shows now, count of them (any past SCENE3D_FLAGS_BASES
 * are left out). A base whose square was in sight in the list before and is
 * in sight now, drawn in another colour, starts its flag down. None start
 * from the first list after a reset or for a base that comes into sight. A
 * base taken and an alliance made or broken that recolours several bases at
 * once are alike: each base in sight whose colour changed starts its flag,
 * up to SCENE3D_FLAGS_MOVING moving at once. A base that changes hands again while its flag is coming
 * down goes on down and comes up in the latest colour; one whose flag is
 * waiting or going up starts down again from where the flag is. A flag whose
 * base is gone from the list, or out of sight, stops. Returns how many flags
 * started. */
int scene3dFlagsSee(Scene3dFlags *f, const Scene3dFlagBase *bases, int count);

/* Moves the flags on by dt seconds; one that is back up stops. */
void scene3dFlagsStep(Scene3dFlags *f, float dt);

/* Whether any flag is moving. */
bool scene3dFlagsMoving(const Scene3dFlags *f);

/* How far down its pole a flag is `age` seconds after it started, 0 at the
 * top to 1 at the foot: it eases down, waits, and eases up. */
float scene3dFlagLowered(float age);

/* The bases still to be drawn in the colour they had, whose flags are coming
 * down: square in squares[i], colour in rgba[i], up to max of them. A flag at
 * the foot of its pole is not on the list, so its base is drawn in its new
 * colour while it waits there. Returns how many. */
int scene3dFlagsHeldIn(const Scene3dFlags *f, uint8_t (*squares)[2],
                       uint8_t (*rgba)[4], int max);

/* What the drawer lowers the flags by: for each one moving, x and y its
 * base's square, z how far its cloth is lowered, `drop` times how far down
 * the pole it is (scene3dFlagLowered), and w 0; up to max of them. Returns
 * how many. */
int scene3dFlagsDownIn(const Scene3dFlags *f, float drop, float (*out)[4],
                       int max);

/* How far a base model's flag comes down: from the foot of its cloth
 * (SCENE3D_MATERIAL_CLOTH) to just above the foot of its pole. The pole is
 * the rest of the model's triangles that lie wholly within a few hundredths
 * of a square, across the level, of the end of the cloth that carries 0 (the
 * end at the pole); with none, the flag comes down to the ground. 0 for a
 * model with no cloth, whose base only changes colour. */
float scene3dFlagDropOf(const Scene3dMesh *m);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_FLAGS_H */
