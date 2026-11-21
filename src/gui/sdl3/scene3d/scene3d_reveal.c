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

#include <string.h>

/* Bits of Scene3dReveal.state. */
#define REVEAL_WANT  0x01 /* in sight: the amount is heading for 1 */
#define REVEAL_KNOWN 0x02 /* seen at all: the tile is not OVERVIEW_UNSEEN */
#define REVEAL_SEED  0x04 /* a square a live block is looked out of */

#define REVEAL_SQRT2 1.41421356f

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

void scene3dRevealAim(Scene3dReveal *r, const OverviewMap *om) {
  int x, y, i;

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
      r->state[x][y] = now;
      if ((now & REVEAL_KNOWN) != (was & REVEAL_KNOWN)) growDirty(r, x, y);
      if (!r->aimed) {
        /* Straight there. */
        r->lit[x][y] = (now & REVEAL_WANT) ? 1.0f : 0.0f;
        r->wait[x][y] = 0.0f;
        continue;
      }
      if ((now & REVEAL_WANT) ? lit < 1.0f : lit > 0.0f) {
        growRect(&r->moveX0, &r->moveY0, &r->moveX1, &r->moveY1, x, y);
      }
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

bool scene3dRevealMoving(const Scene3dReveal *r) {
  return r != NULL && r->moveX1 >= r->moveX0;
}

float scene3dRevealLitAt(const Scene3dReveal *r, int mx, int my) {
  if (r == NULL || !inMap(mx, my)) return 1.0f;
  return r->lit[mx][my];
}

/* How lit a square in sight may be by now, from the light its neighbours had
 * before this step: as lit as the brightest of them once that one is `lag`
 * on its way, rising as it does and reaching 1 when it does. */
static float lightFromNeighbours(const Scene3dReveal *r, int x, int y,
                                 float lag, float lagCorner) {
  float most = 0.0f;
  int dx, dy;
  for (dx = -1; dx <= 1; dx++) {
    for (dy = -1; dy <= 1; dy++) {
      float l, v;
      if (dx == 0 && dy == 0) continue;
      if (!inMap(x + dx, y + dy)) continue;
      l = (dx != 0 && dy != 0) ? lagCorner : lag;
      v = (r->prev[x + dx][y + dy] - l) / (1.0f - l);
      if (v > most) most = v;
    }
  }
  return most > 1.0f ? 1.0f : most;
}

bool scene3dRevealStep(Scene3dReveal *r, float dt) {
  int x0, y0, x1, y1, x, y;
  float up, down, lag, lagCorner;
  bool changed = false;

  if (r == NULL || !scene3dRevealMoving(r) || !(dt > 0.0f)) return false;
  if (dt > SCENE3D_REVEAL_STEP_MAX) dt = SCENE3D_REVEAL_STEP_MAX;
  up = dt / SCENE3D_REVEAL_IN_SECS;
  down = dt / SCENE3D_REVEAL_OUT_SECS;
  lag = 1.0f / (SCENE3D_REVEAL_SPREAD * SCENE3D_REVEAL_IN_SECS);
  if (lag > 0.5f) lag = 0.5f;
  lagCorner = lag * REVEAL_SQRT2;
  if (lagCorner > 0.75f) lagCorner = 0.75f;

  x0 = r->moveX0;
  y0 = r->moveY0;
  x1 = r->moveX1;
  y1 = r->moveY1;
  /* Every square reads its neighbours as they were before the step, so light
   * moves one square a step at most whatever order they are visited in. */
  for (x = x0 > 0 ? x0 - 1 : 0; x <= x1 + 1 && x < MAP_ARRAY_SIZE; x++) {
    int ya = y0 > 0 ? y0 - 1 : 0;
    int yb = y1 + 1 < MAP_ARRAY_SIZE ? y1 + 1 : MAP_ARRAY_SIZE - 1;
    memcpy(&r->prev[x][ya], &r->lit[x][ya], sizeof(float) * (size_t)(yb - ya + 1));
  }

  r->moveX0 = r->moveY0 = 0;
  r->moveX1 = r->moveY1 = -1;
  for (x = x0; x <= x1; x++) {
    for (y = y0; y <= y1; y++) {
      uint8_t st = r->state[x][y];
      float a = r->prev[x][y], next = a;
      if ((st & REVEAL_WANT) == 0) {
        r->wait[x][y] = 0.0f;
        if (a > 0.0f) {
          next = a - down;
          if (next < 0.0f) next = 0.0f;
        }
      } else if (a < 1.0f) {
        float most = 1.0f;
        if ((st & REVEAL_SEED) == 0 &&
            r->wait[x][y] < SCENE3D_REVEAL_WAIT_SECS) {
          most = lightFromNeighbours(r, x, y, lag, lagCorner);
        }
        next = a + up;
        if (next > most) next = most > a ? most : a;
        if (next >= 1.0f) {
          next = 1.0f;
          r->wait[x][y] = 0.0f;
        } else if (next <= a) {
          r->wait[x][y] += dt;
        }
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
      t[2] = 255;
      t[3] = 255;
    }
  }
  r->dirtyX0 = r->dirtyY0 = 0;
  r->dirtyX1 = r->dirtyY1 = -1;
  return true;
}
