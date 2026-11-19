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
 *Name:          Scene3D Entities
 *Filename:      scene3d_entities.h
 *Purpose:
 *  Turns the overview snapshot's tank, builder and shell
 *  lists into placements: which model, where in world
 *  space, facing which way, in what colour.
 *
 *  The lists are read as plain data (the tank array and the
 *  two linked lists), so nothing here calls into the sim.
 *  Positions use the lists' 0..255 world offsets, so things
 *  move as finely as the sim reports them.
 *
 *  What the lists hold and how it is read:
 *    Tank     mx/my + wx/wy is the sprite's top left corner,
 *             half a square before the tank's centre. angle
 *             is the heading, 256 to a turn clockwise from
 *             north. frame is 0..15 for the facing, +16 on a
 *             boat, +32 for an ally, +64 for an enemy, and
 *             TANK_TRANSPARENT for the player's own tank
 *             while it is dead, which is left out.
 *    Builder  frames LGM0..LGM2 are the man on foot, at the
 *             middle of the game pixel the list names. Any
 *             other frame is the parachute, a whole-square
 *             sprite drawn from its corner.
 *    Shell    frames SHELL_DIR0..SHELL_DIR15 are a shell in
 *             flight at exactly the listed point, facing
 *             frame * 1/16 turn. Frames SHELL_EXPLOSION1
 *             (8, drawn first) down to SHELL_EXPLOSION8 (1)
 *             are an explosion, a whole-square sprite drawn
 *             from its corner.
 *********************************************************/

#ifndef SCENE3D_ENTITIES_H
#define SCENE3D_ENTITIES_H

#include <stdbool.h>
#include <stdint.h>

#include "global.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"

#include "scene3d_models.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCENE3D_ENT_SELF     0x01 /* the player's own tank */
#define SCENE3D_ENT_ALLY     0x02
#define SCENE3D_ENT_ENEMY    0x04
#define SCENE3D_ENT_ON_BOAT  0x08
#define SCENE3D_ENT_IN_TREES 0x10 /* its centre is on a forest square */

#define SCENE3D_NO_PLAYER 0xFF

/* How high things without a height of their own are drawn. */
#define SCENE3D_SHELL_HEIGHT     0.34f /* a shell in flight: muzzle height */
#define SCENE3D_EXPLOSION_HEIGHT 0.25f /* an explosion's centre */
#define SCENE3D_CHUTE_HEIGHT     0.90f /* a parachuting builder's feet */

typedef struct Scene3dPlacement {
  uint8_t kind;      /* Scene3dModelKind */
  uint8_t param;     /* an explosion's stage 0..7; otherwise 0 */
  uint8_t flags;     /* SCENE3D_ENT_* */
  uint8_t playerNum; /* a tank's player, or SCENE3D_NO_PLAYER */
  float   pos[3];    /* world space */
  float   heading;   /* radians clockwise from north seen from above */
  uint8_t rgba[4];   /* the colour to build or tint the model with */
  char    name[PLAYER_NAME_LEN]; /* a tank's label; empty otherwise */
} Scene3dPlacement;

/* The colours placements are given, so a drawer can build its models in the
 * same ones. */
extern const uint8_t kScene3dColourSelf[4];
extern const uint8_t kScene3dColourAlly[4];
extern const uint8_t kScene3dColourEnemy[4];
extern const uint8_t kScene3dColourPlain[4];

/* A 0..255 angle as a heading in radians. */
float scene3dEntityHeadingFromAngle(uint8_t angle);

/* Reads a tank frame. False for a frame that draws nothing (a dead tank).
 * dir is 0..15 and flags is the SCENE3D_ENT_* relation and boat bits. */
bool scene3dEntityTankFrame(uint8_t frame, int *dir, uint8_t *flags);

/* Fills `out` with up to maxOut placements and returns how many there were
 * to write (which can be more than maxOut). Any list may be NULL. om is used
 * only to set SCENE3D_ENT_IN_TREES and may be NULL. heights is as in
 * scene3d_ground.h and may be NULL. Tanks come first, then builders, then
 * shells and explosions. */
int scene3dEntitiesBuild(Scene3dPlacement *out, int maxOut,
                         const screenTanks *tanks, const screenLgm *lgms,
                         const screenBullets *bullets, const OverviewMap *om,
                         const uint8_t *heights);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_ENTITIES_H */
