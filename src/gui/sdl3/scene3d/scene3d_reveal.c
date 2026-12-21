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
 *Filename:      scene3d_reveal.c
 *Purpose:
 *  How lit each square is drawn, moving over time. See
 *  scene3d_reveal.h.
 *********************************************************/

#include "scene3d_reveal.h"

#include <math.h>
#include <string.h>

/* Bits of Scene3dReveal.state. */
#define REVEAL_WANT  0x01 /* in sight: the amount is heading for 1 */
#define REVEAL_KNOWN 0x02 /* seen at all: the tile is not OVERVIEW_UNSEEN */
#define REVEAL_SEED  0x04 /* a square a live block is looked out of */
#define REVEAL_NEW   0x08 /* came into sight at this aim: for the aim alone */

/* How finely the line from a block's square to a square coming into sight is
 * walked, in squares, and how lit a square on it must be to count as lit. */
#define REVEAL_WALK      0.25f
#define REVEAL_LIT_ENOUGH 0.5f

static bool inMap(int mx, int my) {
  return mx >= 0 && mx < MAP_ARRAY_SIZE && my >= 0 && my < MAP_ARRAY_SIZE;
}

/* Grows the inclusive rectangle *x0..*y1 to take in (x, y). */
static void growRect(int *x0, int *y0, int *x1, int *y1, int x, int y) {
  if (*x1 < *x0) {
    *x0 = *x1 = x;
    *y0 = *y1 = y;
    return;
  }
  if (x < *x0) *x0 = x;
  if (x > *x1) *x1 = x;
  if (y < *y0) *y0 = y;
  if (y > *y1) *y1 = y;
}

static void growDirty(Scene3dReveal *r, int x, int y) {
  growRect(&r->dirtyX0, &r->dirtyY0, &r->dirtyX1, &r->dirtyY1, x, y);
}

void scene3dRevealReset(Scene3dReveal *r) {
  if (r == NULL) return;
  memset(r->lit, 0, sizeof r->lit);
  memset(r->wait, 0, sizeof r->wait);
  memset(r->front, 0, sizeof r->front);
  memset(r->state, 0, sizeof r->state);
  r->seedCount = 0;
  r->moveX0 = r->moveY0 = 0;
  r->moveX1 = r->moveY1 = -1;
  /* The whole map, so the first texels written after a reset are all of
   * them. */
  r->dirtyX0 = r->dirtyY0 = 0;
  r->dirtyX1 = r->dirtyY1 = MAP_ARRAY_SIZE - 1;
  r->aimed = false;
}

/* Dark ground past which a square waits the longest and has the strongest
 * front, with room for rounding: how much more there is changes nothing. */
#define REVEAL_DARK_ENOUGH                                                \
  ((SCENE3D_REVEAL_WAIT_SECS * SCENE3D_REVEAL_SPREAD >                    \
            SCENE3D_REVEAL_FRONT_SQUARES                                  \
        ? SCENE3D_REVEAL_WAIT_SECS * SCENE3D_REVEAL_SPREAD                \
        : SCENE3D_REVEAL_FRONT_SQUARES) * 1.01f + 1.0f)

/* How far, in squares, the light crosses ground that is not lit on the
 * straight line from the middle of (fromX, fromY) to the middle of (x, y):
 * the ground it must cross at SCENE3D_REVEAL_SPREAD. The square it starts
 * from gives the light and is not counted. The walk stops once the dark
 * reaches `enough`, giving what it has counted so far, at or above it. */
static float darkBetween(const Scene3dReveal *r, int fromX, int fromY, int x,
                         int y, float enough) {
  float dx = (float)(x - fromX), dy = (float)(y - fromY);
  float length = sqrtf(dx * dx + dy * dy);
  float dark = 0.0f;
  int steps = (int)ceilf(length / REVEAL_WALK), k;
  for (k = 1; k <= steps; k++) {
    float along = (float)k / (float)steps;
    int sx = (int)floorf((float)fromX + 0.5f + dx * along);
    int sy = (int)floorf((float)fromY + 0.5f + dy * along);
    if ((sx == fromX && sy == fromY) || !inMap(sx, sy)) continue;
    if (r->lit[sx][sy] < REVEAL_LIT_ENOUGH) {
      dark += length / (float)steps;
      if (dark >= enough) break;
    }
  }
  return dark;
}

/* Works out how long a square that has just come into sight waits for the
 * light, and how strong its front is: from whichever block's square the
 * light reaches it soonest. */
static void startWaiting(Scene3dReveal *r, int x, int y) {
  float dark = 0.0f, wait;
  int i;
  if ((r->state[x][y] & REVEAL_SEED) == 0 && r->seedCount > 0) {
    /* A block's walk stops once it is no nearer than the best so far, or
     * past the dark that changes nothing more, and none is walked once one
     * has crossed none: the least found is the same. */
    dark = -1.0f;
    for (i = 0; i < r->seedCount && dark != 0.0f; i++) {
      float enough = dark < 0.0f || dark > REVEAL_DARK_ENOUGH
                         ? REVEAL_DARK_ENOUGH
                         : dark;
      float d = darkBetween(r, r->seedX[i], r->seedY[i], x, y, enough);
      if (dark < 0.0f || d < dark) dark = d;
    }
  }
  wait = dark / SCENE3D_REVEAL_SPREAD;
  r->wait[x][y] = wait < SCENE3D_REVEAL_WAIT_SECS ? wait
                                                  : SCENE3D_REVEAL_WAIT_SECS;
  dark /= SCENE3D_REVEAL_FRONT_SQUARES;
  r->front[x][y] = (uint8_t)(dark >= 1.0f ? 255 : (int)(dark * 255.0f + 0.5f));
}

void scene3dRevealAim(Scene3dReveal *r, const OverviewMap *om) {
  int x, y, i;
  int newX0 = 0, newY0 = 0, newX1 = -1, newY1 = -1;

  if (r == NULL || om == NULL) return;

  /* The squares looked out of: last aim's are cleared and this one's set. */
  for (i = 0; i < r->seedCount; i++) {
    r->state[r->seedX[i]][r->seedY[i]] &= (uint8_t)~REVEAL_SEED;
  }
  r->seedCount = 0;
  for (i = 0; i < om->liveCount && i < OVERVIEW_MAX_REGIONS; i++) {
    const OverviewRect *rect = &om->live[i];
    if (rect->alpha == 0) continue;
    r->seedX[r->seedCount] = rect->originX;
    r->seedY[r->seedCount] = rect->originY;
    r->seedCount++;
    r->state[rect->originX][rect->originY] |= REVEAL_SEED;
  }

  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      uint8_t flags = om->flags[x][y];
      uint8_t was = r->state[x][y];
      uint8_t now = (uint8_t)(was & REVEAL_SEED);
      float lit = r->lit[x][y];
      if (om->tile[x][y] != OVERVIEW_UNSEEN) {
        now |= REVEAL_KNOWN;
        /* As scene3dGroundIsRemembered: live and not hidden. */
        if ((flags & OVERVIEW_F_LIVE) != 0 && (flags & OVERVIEW_F_HIDDEN) == 0) {
          now |= REVEAL_WANT;
        }
      }
      if (r->aimed && (now & REVEAL_WANT) && !(was & REVEAL_WANT) &&
          lit < 1.0f) {
        now |= REVEAL_NEW;
        growRect(&newX0, &newY0, &newX1, &newY1, x, y);
      }
      r->state[x][y] = now;
      if ((now & REVEAL_KNOWN) != (was & REVEAL_KNOWN)) growDirty(r, x, y);
      if (!r->aimed) {
        /* Straight there. */
        r->lit[x][y] = (now & REVEAL_WANT) ? 1.0f : 0.0f;
        r->wait[x][y] = 0.0f;
        r->front[x][y] = 0;
        continue;
      }
      if ((now & REVEAL_WANT) ? lit < 1.0f : lit > 0.0f) {
        growRect(&r->moveX0, &r->moveY0, &r->moveX1, &r->moveY1, x, y);
      }
    }
  }
  /* What came into sight waits for the light, read from the amounts as
   * they stand, before any of it has moved. */
  for (x = newX0; x <= newX1; x++) {
    for (y = newY0; y <= newY1; y++) {
      if ((r->state[x][y] & REVEAL_NEW) == 0) continue;
      r->state[x][y] &= (uint8_t)~REVEAL_NEW;
      startWaiting(r, x, y);
    }
  }
  if (!r->aimed) {
    r->aimed = true;
    r->dirtyX0 = r->dirtyY0 = 0;
    r->dirtyX1 = r->dirtyY1 = MAP_ARRAY_SIZE - 1;
  }
}

void scene3dRevealSettle(Scene3dReveal *r) {
  int x, y;
  if (r == NULL || !scene3dRevealMoving(r)) return;
  for (x = r->moveX0; x <= r->moveX1; x++) {
    for (y = r->moveY0; y <= r->moveY1; y++) {
      float end = (r->state[x][y] & REVEAL_WANT) ? 1.0f : 0.0f;
      r->wait[x][y] = 0.0f;
      if (r->lit[x][y] == end) continue;
      r->lit[x][y] = end;
      growDirty(r, x, y);
    }
  }
  r->moveX0 = r->moveY0 = 0;
  r->moveX1 = r->moveY1 = -1;
}

void scene3dRevealSettleOutside(Scene3dReveal *r, int x0, int y0, int x1,
                                int y1) {
  int fromX0, fromY0, fromX1, fromY1, x, y;
  if (r == NULL || !scene3dRevealMoving(r)) return;
  fromX0 = r->moveX0;
  fromY0 = r->moveY0;
  fromX1 = r->moveX1;
  fromY1 = r->moveY1;
  r->moveX0 = r->moveY0 = 0;
  r->moveX1 = r->moveY1 = -1;
  for (x = fromX0; x <= fromX1; x++) {
    for (y = fromY0; y <= fromY1; y++) {
      bool want = (r->state[x][y] & REVEAL_WANT) != 0;
      float end = want ? 1.0f : 0.0f;
      if (x >= x0 && x <= x1 && y >= y0 && y <= y1) {
        /* Inside: still on its way if it was. */
        if (r->lit[x][y] != end) {
          growRect(&r->moveX0, &r->moveY0, &r->moveX1, &r->moveY1, x, y);
        }
        continue;
      }
      r->wait[x][y] = 0.0f;
      if (r->lit[x][y] == end) continue;
      r->lit[x][y] = end;
      growDirty(r, x, y);
    }
  }
}

bool scene3dRevealMoving(const Scene3dReveal *r) {
  return r != NULL && r->moveX1 >= r->moveX0;
}

float scene3dRevealLitAt(const Scene3dReveal *r, int mx, int my) {
  if (r == NULL || !inMap(mx, my)) return 1.0f;
  return r->lit[mx][my];
}

bool scene3dRevealStep(Scene3dReveal *r, float dt) {
  return scene3dRevealStepAt(r, dt, 1.0f);
}

bool scene3dRevealStepAt(Scene3dReveal *r, float dt, float speed) {
  int x0, y0, x1, y1, x, y;
  float up, down;
  bool changed = false;

  if (r == NULL || !scene3dRevealMoving(r) || !(dt > 0.0f)) return false;
  if (dt > SCENE3D_REVEAL_STEP_MAX) dt = SCENE3D_REVEAL_STEP_MAX;
  if (speed > 0.0f) dt *= speed;
  up = dt / SCENE3D_REVEAL_IN_SECS;
  down = dt / SCENE3D_REVEAL_OUT_SECS;

  x0 = r->moveX0;
  y0 = r->moveY0;
  x1 = r->moveX1;
  y1 = r->moveY1;
  r->moveX0 = r->moveY0 = 0;
  r->moveX1 = r->moveY1 = -1;
  for (x = x0; x <= x1; x++) {
    for (y = y0; y <= y1; y++) {
      uint8_t st = r->state[x][y];
      float a = r->lit[x][y], next = a;
      if ((st & REVEAL_WANT) == 0) {
        r->wait[x][y] = 0.0f;
        if (a > 0.0f) {
          next = a - down;
          if (next < 0.0f) next = 0.0f;
        }
      } else if (a < 1.0f) {
        if (r->wait[x][y] > 0.0f) {
          /* The light has not reached it yet; once it does, the rest of the
             step brightens it. */
          float left = dt - r->wait[x][y];
          r->wait[x][y] -= dt;
          if (left > 0.0f) {
            r->wait[x][y] = 0.0f;
            next = a + up * (left / dt);
          }
        } else {
          next = a + up;
        }
        if (next >= 1.0f) next = 1.0f;
      } else {
        r->wait[x][y] = 0.0f;
      }
      if (next != a) {
        r->lit[x][y] = next;
        growDirty(r, x, y);
        changed = true;
      }
      if ((st & REVEAL_WANT) ? next < 1.0f : next > 0.0f) {
        growRect(&r->moveX0, &r->moveY0, &r->moveX1, &r->moveY1, x, y);
      }
    }
  }
  return changed;
}

/* The weight a square `d` squares off along one side has in another's soft
 * share: as the ground builder weighs the squares round a square's middle. */
static const float kSoftWeight[SCENE3D_REVEAL_SOFT_SQUARES + 1] = {
    1.0f, 0.75f, 0.5f, 0.25f};

static uint8_t toByte(float v) {
  if (v <= 0.0f) return 0;
  if (v >= 1.0f) return 255;
  return (uint8_t)(v * 255.0f + 0.5f);
}

/* How bright the front is on a square on its way into sight, 0..1, from how
 * lit it is: up quickly as the light reaches it, then fading as it
 * brightens, gone once it is lit. Nothing on a square not reached yet, or
 * one going out of sight. */
static float frontOf(const Scene3dReveal *r, int x, int y) {
  float a = r->lit[x][y], rise, fall;
  if ((r->state[x][y] & REVEAL_WANT) == 0 || r->front[x][y] == 0 ||
      a <= 0.0f || a >= 1.0f) {
    return 0.0f;
  }
  rise = a < 0.08f ? a / 0.08f : 1.0f;
  rise = rise * rise * (3.0f - 2.0f * rise);
  fall = 1.0f - a;
  return rise * fall * fall * fall * ((float)r->front[x][y] / 255.0f);
}

bool scene3dRevealTexels(Scene3dReveal *r, uint8_t *rgba) {
  const int reach = SCENE3D_REVEAL_SOFT_SQUARES;
  int x0, y0, x1, y1, x, y;

  if (r == NULL || rgba == NULL || r->dirtyX1 < r->dirtyX0) return false;
  /* A square's share reads the squares round it, so the ring round what
   * changed is written as well. */
  x0 = r->dirtyX0 - reach < 0 ? 0 : r->dirtyX0 - reach;
  y0 = r->dirtyY0 - reach < 0 ? 0 : r->dirtyY0 - reach;
  x1 = r->dirtyX1 + reach > MAP_ARRAY_SIZE - 1 ? MAP_ARRAY_SIZE - 1
                                                 : r->dirtyX1 + reach;
  y1 = r->dirtyY1 + reach > MAP_ARRAY_SIZE - 1 ? MAP_ARRAY_SIZE - 1
                                                 : r->dirtyY1 + reach;
  for (y = y0; y <= y1; y++) {
    for (x = x0; x <= x1; x++) {
      uint8_t *t = rgba + ((size_t)y * MAP_ARRAY_SIZE + (size_t)x) * 4;
      float lit = 0.0f, all = 0.0f;
      int dx, dy;
      for (dx = -reach; dx <= reach; dx++) {
        float wx = kSoftWeight[dx < 0 ? -dx : dx];
        if (x + dx < 0 || x + dx >= MAP_ARRAY_SIZE) continue;
        for (dy = -reach; dy <= reach; dy++) {
          float w;
          if (y + dy < 0 || y + dy >= MAP_ARRAY_SIZE) continue;
          if ((r->state[x + dx][y + dy] & REVEAL_KNOWN) == 0) continue;
          w = wx * kSoftWeight[dy < 0 ? -dy : dy];
          all += w;
          lit += w * r->lit[x + dx][y + dy];
        }
      }
      t[0] = all > 0.0f ? toByte(lit / all) : 255;
      t[1] = (r->state[x][y] & REVEAL_KNOWN) ? toByte(r->lit[x][y]) : 255;
      t[2] = (uint8_t)(255 - toByte(frontOf(r, x, y)));
      t[3] = 255;
    }
  }
  r->dirtyX0 = r->dirtyY0 = 0;
  r->dirtyX1 = r->dirtyY1 = -1;
  return true;
}
