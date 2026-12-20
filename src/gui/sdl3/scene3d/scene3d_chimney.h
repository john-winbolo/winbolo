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
 *Name:          Scene3D chimney smoke
 *Filename:      scene3d_chimney.h
 *Purpose:
 *  A thin drift of pale smoke from some of the chimneys of
 *  the miniature look's buildings, at ultra quality.
 *
 *  Which chimneys smoke. The ground builder builds a
 *  chimney on some pitched roofs (Scene3dBuildings'
 *  chimneys); of those, the ones on squares whose hash
 *  falls under the skin's share (chimneySmoke, built in a
 *  quarter) smoke, the same ones every time the chunk is
 *  built (scene3dChimneySmokes). The builder lists where
 *  each one's smoke comes from beside the chunk it builds
 *  (Scene3dGroundImages' smoke): the top of the 3D view's
 *  own chimney, or of a skin's roof_chimney piece
 *  (scene3d_pieces.h, _smoke). A building knocked down has
 *  no roof and so no chimney, and its smoke stops.
 *
 *  How it looks. One small billow of smoke
 *  (SCENE3D_PUFF_BILLOW, in FxSmokeChimney) leaves the
 *  chimney every SCENE3D_CHIMNEY_EVERY seconds, rises
 *  slowly, is carried downwind, the way the clouds drift,
 *  and grows and thins until it is gone a square or two
 *  away, SCENE3D_CHIMNEY_LIFE seconds on. Every puff is
 *  faint, so the smoke never hides anything behind it.
 *  Where each puff is is worked out from the clock alone,
 *  so a picture at a given time always comes out the same.
 *
 *  What it costs. Only the SCENE3D_CHIMNEY_DRAWN chimneys
 *  nearest the eye in the drawn area smoke, each with at
 *  most SCENE3D_CHIMNEY_PUFFS puffs, so a frame places no
 *  more than their product, whatever the map.
 *
 *  It is drawn only, from what the view has built: nothing
 *  of it reaches the game.
 *********************************************************/

#ifndef SCENE3D_CHIMNEY_H
#define SCENE3D_CHIMNEY_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_entities.h"
#include "scene3d_ground.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The chimneys whose smoke is drawn in one frame at most, the nearest the
 * eye, and the puffs of one chimney's smoke in the air at once at most. */
#define SCENE3D_CHIMNEY_DRAWN 12
#define SCENE3D_CHIMNEY_PUFFS 9
/* The chimneys kept at once, smoking or with their last smoke still in the
 * air. A map with more smokes from the first this many. */
#define SCENE3D_CHIMNEY_KEPT  512

/* Seconds between one puff and the next, and how long each lasts. */
#define SCENE3D_CHIMNEY_EVERY 0.6f
#define SCENE3D_CHIMNEY_LIFE  5.0f
/* How far a puff rises over its life and how far downwind it is carried,
 * in squares; how big it is drawn as it leaves the chimney and at the end
 * (a billow's radius is about 1). */
#define SCENE3D_CHIMNEY_RISE   0.55f
#define SCENE3D_CHIMNEY_DRIFT  1.5f
#define SCENE3D_CHIMNEY_BORN   0.12f
#define SCENE3D_CHIMNEY_GROWN  0.55f
/* The billow's stages a puff is drawn through, the thinnest ones: from
 * SCENE3D_CHIMNEY_STAGE_FIRST at its birth to the last. */
#define SCENE3D_CHIMNEY_STAGE_FIRST 3
/* The wind, the way the clouds drift: west and a little north (FX_WIND_X
 * and FX_WIND_Z of scene3d_entities.c, and the gusts of scene3d.vert.hlsl). */
#define SCENE3D_CHIMNEY_WIND_X (-0.95f)
#define SCENE3D_CHIMNEY_WIND_Z (-0.32f)

/* A chimney's until while it smokes. */
#define SCENE3D_CHIMNEY_SMOKING 1.0e30f

/* Whether the chimney on square (mx, my) smokes where the share of the
 * chimneys that do is `share`, 0 none to 1 every one: the same every time
 * for the same square and share, and of more squares the bigger the share,
 * every square that smokes at one share smoking at any bigger one. */
bool scene3dChimneySmokes(int mx, int my, float share);

/* One chimney: where its smoke comes from, the clock when it began to
 * smoke and when it stopped (SCENE3D_CHIMNEY_SMOKING while it smokes), a
 * seed for its puffs and its chunk. */
typedef struct Scene3dChimney {
  float    pos[3];
  float    from;
  float    until;
  uint32_t seed;
  int      chunk;
} Scene3dChimney;

/* A view's chimneys and its own clock. Readied by scene3dChimneySmokeReset
 * (one that is all zeroes is ready too). */
typedef struct Scene3dChimneySmoke {
  Scene3dChimney at[SCENE3D_CHIMNEY_KEPT];
  int            count;
  float          clock;
  /* Whether each chunk has been given its chimneys since the reset. */
  uint8_t        chunkSeen[SCENE3D_CHUNK_COUNT];
} Scene3dChimneySmoke;

/* Forgets every chimney: for a new map, or ground built again from
 * nothing. */
void scene3dChimneySmokeReset(Scene3dChimneySmoke *s);

/* Moves the clock on by dt seconds (held to 0..0.25) and forgets the
 * chimneys whose last smoke has gone. */
void scene3dChimneySmokeAdvance(Scene3dChimneySmoke *s, float dt);

/* The chimneys that smoke in chunk `chunk` as it was just built, `count` of
 * them at pos (the chunk build's smoke list). One already kept smokes on as
 * it was; one that is not listed again stops, its last smoke drifting off;
 * a new one starts. The first time a chunk is given its chimneys they smoke
 * as if they always had. */
void scene3dChimneySmokeSetChunk(Scene3dChimneySmoke *s, int chunk,
                                 const float (*pos)[3], int count);

/* The chimneys whose smoke is drawn: those with smoke in the air within
 * `reach` squares of target across the ground, not behind the eye (forward
 * is the way it looks), up to `most` of them, the nearest the eye first.
 * Writes their places in s->at to out and gives how many. */
int scene3dChimneySmokePick(const Scene3dChimneySmoke *s, const float eye[3],
                            const float target[3], const float forward[3],
                            float reach, int *out, int most);

/* The puffs of one chimney's smoke at clock `clock`, as placements of
 * SCENE3D_MODEL_PUFF in rgba, up to `max` of them (at most
 * SCENE3D_CHIMNEY_PUFFS): written to out, and how many. */
int scene3dChimneyPuffs(const Scene3dChimney *c, float clock,
                        const uint8_t rgba[4], Scene3dPlacement *out,
                        int max);

/* scene3dChimneySmokePick with SCENE3D_CHIMNEY_DRAWN, and the puffs of each
 * chimney it picks at s's clock, up to `max` placements in all. */
int scene3dChimneySmokePlace(const Scene3dChimneySmoke *s, const float eye[3],
                             const float target[3], const float forward[3],
                             float reach, const uint8_t rgba[4],
                             Scene3dPlacement *out, int max);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_CHIMNEY_H */
