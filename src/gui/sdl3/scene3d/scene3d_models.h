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
 *Name:          Scene3D Models
 *Filename:      scene3d_models.h
 *Purpose:
 *  Low-poly models of the things on the map, made in code:
 *  untextured, coloured by vertex, sized in map squares.
 *
 *  Every builder appends to the mesh it is given and leaves
 *  what is already there alone. A model stands on y = 0 at
 *  the origin and faces north (-Z); the caller places it
 *  with a model matrix or scene3dMeshAppendAt. The shell and
 *  the explosion are centred on the origin instead, since
 *  they are placed in the air.
 *********************************************************/

#ifndef SCENE3D_MODELS_H
#define SCENE3D_MODELS_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum Scene3dModelKind {
  SCENE3D_MODEL_TANK = 0,      /* param: 0 level, or a lean from
                                  scene3dModelTankLeanParam */
  SCENE3D_MODEL_TANK_BOAT,     /* a tank riding a boat; y = 0 is the waterline */
  SCENE3D_MODEL_BOAT,          /* an empty boat; y = 0 is the waterline */
  SCENE3D_MODEL_BUILDER,
  SCENE3D_MODEL_BUILDER_CHUTE, /* the builder under a parachute */
  SCENE3D_MODEL_PILL,          /* param: damage 0 (whole) .. 15 (dead) */
  SCENE3D_MODEL_BASE,
  SCENE3D_MODEL_TREE,          /* param: variant, any value */
  SCENE3D_MODEL_MINE,
  SCENE3D_MODEL_SHELL,
  SCENE3D_MODEL_EXPLOSION,     /* param: stage 0 (first) .. 7 (last) */
  SCENE3D_MODEL_PUFF,          /* smoke, dust or spray in the colour given.
                                  param: stage 0 (new) ..
                                  SCENE3D_PUFF_STAGES - 1 (nearly gone) */
  SCENE3D_MODEL_MUZZLE_FLASH,  /* param: stage 0 (just fired) ..
                                  SCENE3D_MUZZLE_FLASH_STAGES - 1 */
  SCENE3D_MODEL_SPLASH,        /* a shell landing in water; y = 0 is the
                                  surface. param: stage as an explosion's */
  SCENE3D_MODEL_COUNT
} Scene3dModelKind;

#define SCENE3D_TANK_LENGTH        0.8f  /* hull, front to back */
#define SCENE3D_TANK_WIDTH         0.62f
#define SCENE3D_TANK_HEIGHT        0.40f /* to the turret roof */
#define SCENE3D_TANK_MUZZLE_HEIGHT 0.34f /* the barrel's centre line */
#define SCENE3D_BOAT_DECK_HEIGHT   0.12f /* where a tank stands on a boat */
#define SCENE3D_PILL_HEIGHT        0.5f  /* an undamaged pillbox's wall */
#define SCENE3D_PILL_DAMAGE_MAX    15
#define SCENE3D_TREE_VARIANTS      4
#define SCENE3D_EXPLOSION_STAGES   8
#define SCENE3D_PUFF_STAGES        6
#define SCENE3D_MUZZLE_FLASH_STAGES 3
/* A tank model can be built already leaning, for a drawer that places models
 * by position and heading alone: SCENE3D_TANK_LEAN_LEVELS steps of
 * SCENE3D_TANK_LEAN_STEP radians each way of level, in pitch and in roll. */
#define SCENE3D_TANK_LEAN_LEVELS   5
#define SCENE3D_TANK_LEAN_STEP     0.17f

/* Hull, two tracks with guards over them, an engine deck, a turret with a
 * hatch and a fixed barrel pointing the way the tank faces. team colours the
 * hull and turret, and the track guards are a paler shade of it so the tank
 * stands out from above. */
bool scene3dModelTank(Scene3dMesh *out, const uint8_t team[4]);

/* A wooden hull with its bow to the north, a gunwale and a stern bench. */
bool scene3dModelBoat(Scene3dMesh *out);

/* The boat with the tank standing on its deck. */
bool scene3dModelTankOnBoat(Scene3dMesh *out, const uint8_t team[4]);

/* A small standing figure in a yellow hard hat, its body in the team colour.
 * With parachute it hangs under a canopy, feet still at y = 0. */
bool scene3dModelBuilder(Scene3dMesh *out, const uint8_t team[4],
                         bool parachute);

/* An eight-sided pillbox with a firing slit in each compass face, on a wide
 * footing in the owner's colour and under a cap in it. damage runs 0 to
 * SCENE3D_PILL_DAMAGE_MAX: each step lowers the wall unevenly, scorches it
 * and shrinks the cap, and both the footing and the cap are there at every
 * step, so the owner can be read from straight above. */
bool scene3dModelPill(Scene3dMesh *out, const uint8_t colour[4], int damage);

/* A base: a kerb round the square, four corner posts topped in the owner's
 * colour, a wide flat disc in that colour with a pale middle, and a flag.
 * Everything a tank drives over is under 0.05 high. */
bool scene3dModelBase(Scene3dMesh *out, const uint8_t colour[4]);

/* One tree. variant picks the shape (round crown, fir, wide low crown, tall
 * narrow crown) and wraps past SCENE3D_TREE_VARIANTS. A tree is under a
 * wall's height and its crown starts about where a tank's turret roof is, so
 * a forest covers a tank from above and still shows it from behind. */
bool scene3dModelTree(Scene3dMesh *out, unsigned variant);

bool scene3dModelMine(Scene3dMesh *out);

/* A shell pointing north, centred on the origin, with a bright glow at its
 * tail and a see-through trail of smoke a square long behind it. */
bool scene3dModelShell(Scene3dMesh *out);

/* A burst centred on the origin, a quarter of a square above the ground.
 * stage 0 is the small bright first frame; the fire and its spikes, which
 * glow whatever the light, are biggest at 2 and 3; a ring of light runs out
 * along the ground and bits are thrown up and fall back; by 7 only thinning
 * smoke is left. */
bool scene3dModelExplosion(Scene3dMesh *out, int stage);

/* A small see-through cloud centred on the origin in `colour`, which grows
 * and thins with its stage: smoke, dust, a boat's wake. */
bool scene3dModelPuff(Scene3dMesh *out, const uint8_t colour[4], int stage);

/* The flash at a gun's muzzle: at the origin, pointing north, glowing. It
 * shrinks and fades with its stage. */
bool scene3dModelMuzzleFlash(Scene3dMesh *out, int stage);

/* A shell landing in water: a column of spray, drops and a spreading ring,
 * with y = 0 at the surface. Stages as an explosion's. */
bool scene3dModelSplash(Scene3dMesh *out, int stage);

/* The tank turned nose up by `pitch` radians and right side down by `roll`,
 * about the middle of the ground under it. */
bool scene3dModelTankLeaning(Scene3dMesh *out, const uint8_t team[4],
                             float pitch, float roll);
/* The param that builds SCENE3D_MODEL_TANK leaning nearest to this, 0 for
 * level, and the lean a param stands for. */
int scene3dModelTankLeanParam(float pitch, float roll);
void scene3dModelTankLeanOfParam(int param, float *pitch, float *roll);
/* The turn that leans a model facing north: nose up by pitch, right side
 * down by roll. Column-major. */
void scene3dModelLeanMatrix(float out[16], float pitch, float roll);

/* Any of the above by kind, for a drawer that keeps a table of built
 * models. param is the kind's argument where it has one; colour is the team
 * or owner colour where it takes one, and NULL is mid grey. */
bool scene3dModelBuild(Scene3dMesh *out, Scene3dModelKind kind, int param,
                       const uint8_t colour[4]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_MODELS_H */
