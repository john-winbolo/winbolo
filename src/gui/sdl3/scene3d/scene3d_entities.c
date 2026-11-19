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
 *Filename:      scene3d_entities.c
 *Purpose:
 *  Turns the overview snapshot's entity lists into
 *  placements. See scene3d_entities.h.
 *********************************************************/

#include "scene3d_entities.h"

#include <math.h>
#include <string.h>

#include "tilenum.h"

#include "scene3d_ground.h"

#define TWO_PI_F 6.28318530718f

/* World units to a map square, and to a game pixel. */
#define WORLD_PER_SQUARE 256.0f
#define WORLD_PER_PIXEL  16.0f
/* A tank is listed by its sprite's corner, this far before its centre. */
#define TANK_CENTRE_OFFSET 128.0f

const uint8_t kScene3dColourSelf[4] = { 58, 62, 74, 255 };
const uint8_t kScene3dColourAlly[4] = { 62, 158, 74, 255 };
const uint8_t kScene3dColourEnemy[4] = { 192, 58, 46, 255 };
const uint8_t kScene3dColourPlain[4] = { 214, 206, 186, 255 };

float scene3dEntityHeadingFromAngle(uint8_t angle) {
  return (float)angle * (TWO_PI_F / 256.0f);
}

bool scene3dEntityTankFrame(uint8_t frame, int *dir, uint8_t *flags) {
  uint8_t f = 0;

  if (frame >= TANK_EVIL_ADD + 2 * TANK_BOAT_ADD) return false;
  if (frame >= TANK_EVIL_ADD) {
    f |= SCENE3D_ENT_ENEMY;
  } else if (frame >= TANK_GOOD_ADD) {
    f |= SCENE3D_ENT_ALLY;
  } else {
    f |= SCENE3D_ENT_SELF;
  }
  if (frame & TANK_BOAT_ADD) f |= SCENE3D_ENT_ON_BOAT;
  if (dir != NULL) *dir = frame & (TANK_BOAT_ADD - 1);
  if (flags != NULL) *flags = f;
  return true;
}

static void setColour(Scene3dPlacement *p, const uint8_t rgba[4]) {
  memcpy(p->rgba, rgba, 4);
}

/* Starts a placement in the next free slot, or in `spare` once the caller's
 * array is full, so the count keeps running either way. */
static Scene3dPlacement *nextSlot(Scene3dPlacement *out, int maxOut, int count,
                                  Scene3dPlacement *spare) {
  Scene3dPlacement *p = (out != NULL && count < maxOut) ? &out[count] : spare;
  memset(p, 0, sizeof(*p));
  p->playerNum = SCENE3D_NO_PLAYER;
  return p;
}

static bool onForest(const OverviewMap *om, float x, float z) {
  int mx = (int)floorf(x), my = (int)floorf(z);
  if (om == NULL || mx < 0 || mx >= MAP_ARRAY_SIZE || my < 0 ||
      my >= MAP_ARRAY_SIZE) {
    return false;
  }
  return scene3dGroundKindOfTile(om->tile[mx][my]) == SCENE3D_GROUND_FOREST;
}

int scene3dEntitiesBuild(Scene3dPlacement *out, int maxOut,
                         const screenTanks *tanks, const screenLgm *lgms,
                         const screenBullets *bullets, const OverviewMap *om,
                         const uint8_t *heights) {
  Scene3dPlacement spare;
  int count = 0;

  if (tanks != NULL) {
    int i;
    for (i = 0; i < tanks->numTanksScreen && i < MAX_TANKS; i++) {
      const screenPosTank *t = &tanks->pos[i];
      Scene3dPlacement *p;
      uint8_t flags = 0;
      float x, z;

      if (!scene3dEntityTankFrame(t->frame, NULL, &flags)) continue;
      x = (float)t->mx + ((float)t->wx + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
      z = (float)t->my + ((float)t->wy + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
      if (onForest(om, x, z)) flags |= SCENE3D_ENT_IN_TREES;

      p = nextSlot(out, maxOut, count, &spare);
      count++;
      p->flags = flags;
      p->playerNum = t->playerNum;
      p->heading = scene3dEntityHeadingFromAngle(t->angle);
      p->pos[0] = x;
      p->pos[2] = z;
      if (flags & SCENE3D_ENT_ON_BOAT) {
        p->kind = SCENE3D_MODEL_TANK_BOAT;
        p->pos[1] = scene3dGroundHeightAt(heights, x, z) + SCENE3D_RIVER_LEVEL;
      } else {
        p->kind = SCENE3D_MODEL_TANK;
        p->pos[1] = scene3dGroundHeightAt(heights, x, z);
      }
      setColour(p, (flags & SCENE3D_ENT_ENEMY)  ? kScene3dColourEnemy
                   : (flags & SCENE3D_ENT_ALLY) ? kScene3dColourAlly
                                                : kScene3dColourSelf);
      memcpy(p->name, t->playerName, sizeof(p->name));
      p->name[sizeof(p->name) - 1] = '\0';
    }
  }

  if (lgms != NULL) {
    screenLgm q;
    for (q = *lgms; q != NULL; q = q->next) {
      Scene3dPlacement *p = nextSlot(out, maxOut, count, &spare);
      /* The list rounds down to a game pixel, so the man is taken to be at
         the middle of it, as the 2D painter does. */
      float x = (float)q->mx +
                ((float)q->wx + WORLD_PER_PIXEL * 0.5f) / WORLD_PER_SQUARE;
      float z = (float)q->my +
                ((float)q->wy + WORLD_PER_PIXEL * 0.5f) / WORLD_PER_SQUARE;
      count++;
      setColour(p, kScene3dColourPlain);
      if (q->frame == LGM0 || q->frame == LGM1 || q->frame == LGM2) {
        p->kind = SCENE3D_MODEL_BUILDER;
        p->pos[1] = scene3dGroundHeightAt(heights, x, z);
      } else {
        /* A whole-square sprite drawn from its corner. */
        x += 0.5f;
        z += 0.5f;
        p->kind = SCENE3D_MODEL_BUILDER_CHUTE;
        p->pos[1] = scene3dGroundHeightAt(heights, x, z) + SCENE3D_CHUTE_HEIGHT;
      }
      p->pos[0] = x;
      p->pos[2] = z;
    }
  }

  if (bullets != NULL) {
    screenBullets q;
    for (q = *bullets; q != NULL; q = q->next) {
      Scene3dPlacement *p;
      float x = (float)q->mx + (float)q->wx / WORLD_PER_SQUARE;
      float z = (float)q->my + (float)q->wy / WORLD_PER_SQUARE;

      if (q->frame >= SHELL_DIR0 && q->frame <= SHELL_DIR15) {
        p = nextSlot(out, maxOut, count, &spare);
        count++;
        p->kind = SCENE3D_MODEL_SHELL;
        p->heading = (float)(q->frame - SHELL_DIR0) * (TWO_PI_F / 16.0f);
        p->pos[1] = scene3dGroundHeightAt(heights, x, z) + SCENE3D_SHELL_HEIGHT;
      } else if (q->frame >= SHELL_EXPLOSION8 && q->frame <= SHELL_EXPLOSION1) {
        /* A whole-square sprite drawn from its corner. */
        x += 0.5f;
        z += 0.5f;
        p = nextSlot(out, maxOut, count, &spare);
        count++;
        p->kind = SCENE3D_MODEL_EXPLOSION;
        p->param = (uint8_t)(SHELL_EXPLOSION1 - q->frame);
        p->pos[1] =
            scene3dGroundHeightAt(heights, x, z) + SCENE3D_EXPLOSION_HEIGHT;
      } else {
        continue;
      }
      setColour(p, kScene3dColourPlain);
      p->pos[0] = x;
      p->pos[2] = z;
    }
  }
  return count;
}
