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
 *Name:          Scene3D Reveal
 *Filename:      scene3d_reveal.h
 *Purpose:
 *  How lit the 3D view draws each square of the map, from 0,
 *  remembered, to 1, in sight, and how that moves over time.
 *  The map memory says which squares are in sight now; a
 *  square that comes into sight brightens over
 *  SCENE3D_REVEAL_IN_SECS and one that goes out of it dims
 *  over SCENE3D_REVEAL_OUT_SECS. A square that comes into
 *  sight first waits for the light to reach it from the
 *  square its block is looked out of (the tank's, a
 *  pillbox's): the light crosses ground already lit at once
 *  and ground that is not at SCENE3D_REVEAL_SPREAD squares a
 *  second, along the straight line from that square. So
 *  ground that opens up round a corner lights from the tank
 *  outwards, and a strip that comes into sight at the edge of
 *  what is lit starts almost at once.
 *
 *  Where the light is on its way into such ground, the
 *  squares just reached are drawn a little brighter than in
 *  sight (the front: see scene3dRevealTexels), which fades as
 *  they brighten, so the light is seen running out across the
 *  ground. Ground going out of sight has none.
 *
 *  Only how the ground is coloured moves. Which tanks, shells
 *  and builders are drawn is not touched: they come and go
 *  with the map memory.
 *
 *  scene3dRevealTexels hands the amounts to the drawer as a
 *  picture of the map, one texel to a square: see
 *  SCENE3D_DRAW_LIT in scene3d_gpu.h. Plain C with no
 *  renderer, so the unit tests run it directly.
 *********************************************************/

#ifndef SCENE3D_REVEAL_H
#define SCENE3D_REVEAL_H

#include <stdbool.h>
#include <stdint.h>

#include "overview_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Seconds a square takes to brighten from remembered to in sight, and to dim
 * back again. */
#define SCENE3D_REVEAL_IN_SECS  0.7f
#define SCENE3D_REVEAL_OUT_SECS 0.6f
/* How fast light runs into ground that has just come into sight, in squares a
 * second: a square starts to brighten once the light has crossed the ground
 * between it and the square its block is looked out of that was not lit
 * already, at this speed. */
#define SCENE3D_REVEAL_SPREAD   10.0f
/* The longest a square in sight waits for the light: ground a long way into
 * the dark, or cut off by ground out of sight, starts by itself then. */
#define SCENE3D_REVEAL_WAIT_SECS 1.6f
/* The front: how much brighter than in sight the squares the light has just
 * reached are drawn at most (the drawer's own scale, see SCENE3D_DRAW_LIT),
 * and how many squares of dark ground the light must have crossed to a
 * square for its front there to be drawn at full strength. A strip that
 * comes into sight beside lit ground has a faint one; a sweep round a
 * corner brightens to full as it runs out. */
#define SCENE3D_REVEAL_FRONT_GLOW    0.6f
#define SCENE3D_REVEAL_FRONT_SQUARES 3.0f
/* The longest step taken at once. A longer frame moves the amounts by this
 * much, so that one slow frame does not light a whole block at once. */
#define SCENE3D_REVEAL_STEP_MAX 0.1f

/* How far the drawer's spread of a square's light reaches, in squares either
 * side: the same reach the ground builder fades remembered ground over
 * (scene3d_ground.h, "Remembered ground"). */
#define SCENE3D_REVEAL_SOFT_SQUARES 3

/* One view's amounts. Made by the caller (about 640 KB) and readied by
 * scene3dRevealReset. */
typedef struct Scene3dReveal {
  float   lit[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];  /* [x][y], 0..1 */
  float   wait[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE]; /* seconds before a square
                                                   that came into sight starts
                                                   to brighten */
  uint8_t front[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE]; /* how strong the front is on
                                                    a square, 0..255: see
                                                    SCENE3D_REVEAL_FRONT_SQUARES */
  uint8_t state[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE]; /* REVEAL_* bits in the .c */
  /* The squares a live block is looked out of, set by the last aim. */
  uint8_t seedX[OVERVIEW_MAX_REGIONS], seedY[OVERVIEW_MAX_REGIONS];
  int     seedCount;
  /* The squares still on their way, inclusive; empty when x1 < x0. */
  int     moveX0, moveY0, moveX1, moveY1;
  /* The squares whose amount or whose being known changed since the last
   * scene3dRevealTexels, inclusive; empty when x1 < x0. */
  int     dirtyX0, dirtyY0, dirtyX1, dirtyY1;
  bool    aimed; /* aimed since the last reset */
} Scene3dReveal;

/* Forgets everything: the next aim puts every square straight where the map
 * says it is, with no fade. For a new map, a jump in a recording, or a view
 * that has not been drawn for a while. */
void scene3dRevealReset(Scene3dReveal *r);

/* Reads which squares are in sight (live, not hidden, and seen at all: what
 * scene3dGroundIsRemembered says is not remembered) and which square each
 * live block is looked out of. The first aim after a reset sets the amounts
 * outright; after that they move towards it as steps are taken. */
void scene3dRevealAim(Scene3dReveal *r, const OverviewMap *om);

/* Moves the amounts on by dt seconds (at most SCENE3D_REVEAL_STEP_MAX).
 * Returns whether any amount changed. A square that reaches its end is put
 * there exactly, 0 or 1, and once every square has, steps do nothing until
 * the next aim changes something. */
bool scene3dRevealStep(Scene3dReveal *r, float dt);
/* The same, with the clock run `speed` times as fast after dt is held to
 * SCENE3D_REVEAL_STEP_MAX (a skin's RevealSpeed); 0 or less is 1. */
bool scene3dRevealStepAt(Scene3dReveal *r, float dt, float speed);

/* Puts every square still on its way at its end at once: for a view that
 * has not been drawn for a while, which should show the ground as it is now
 * and not fade into it. */
void scene3dRevealSettle(Scene3dReveal *r);

/* The same for every square outside the squares x0..x1 and y0..y1, both
 * ends in; those inside go on as they are. With x1 < x0 or y1 < y0 no square
 * is inside. For a view drawn from a part of the map that has moved: the
 * squares that part has just taken in were dark because the view had left
 * them out, not because the player could not see them, so they do not fade
 * in, and the squares in the part both before and after still do. */
void scene3dRevealSettleOutside(Scene3dReveal *r, int x0, int y0, int x1,
                                int y1);

/* Whether any square is still on its way. */
bool scene3dRevealMoving(const Scene3dReveal *r);

/* How lit a square is, 0..1; 1 off the map. */
float scene3dRevealLitAt(const Scene3dReveal *r, int mx, int my);

/* Writes the texels that changed since the last call into `rgba`, the whole
 * map's picture: MAP_ARRAY_SIZE rows of MAP_ARRAY_SIZE texels of R, G, B, A,
 * row y holding squares (0, y) to (255, y). Returns false, writing nothing,
 * when none changed. The first call after a reset writes every texel.
 *
 * R is the share of the ground round a square that is lit, each known square
 * within SCENE3D_REVEAL_SOFT_SQUARES weighed less the further off it is, as
 * the painted ground fades between live and remembered; squares never seen
 * count for nothing, and a square with none known round it reads 255. G is
 * the square's own amount (255 for one never seen), for ground drawn from a
 * tile sheet. B is 255 less the front's brightness on the square: 255 for
 * none, which is every square not on its way into sight, every square never
 * seen and every square of a view that marks all ground in sight; it rises
 * as the light reaches a square and fades as the square brightens. A is 255.
 * A drawer with no lit map reads white: all in sight, with no front. */
bool scene3dRevealTexels(Scene3dReveal *r, uint8_t *rgba);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_REVEAL_H */
