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

#include "scene3d_camera.h"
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

static Scene3dGroundKind kindAt(const OverviewMap *om, float x, float z) {
  int mx = (int)floorf(x), my = (int)floorf(z);
  if (om == NULL || mx < 0 || mx >= MAP_ARRAY_SIZE || my < 0 ||
      my >= MAP_ARRAY_SIZE) {
    return SCENE3D_GROUND_UNSEEN;
  }
  return scene3dGroundKindOfTile(om->tile[mx][my]);
}

static bool isWaterKind(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_DEEP_SEA;
}

/* ---- leaning ---- */

/* How far a corner of the hull may be taken to stand above or below the
 * middle. A corner hanging over a cliff's edge is not resting on the ground
 * far below it. */
#define LEAN_CORNER_REACH 0.30f

/* The height a tank stands at and how it leans, from the ground under the
 * four corners of its hull. */
static float tankOnGround(const uint8_t *heights, float x, float z,
                          float heading, float *pitch, float *roll) {
  const float halfLong = SCENE3D_TANK_LENGTH * 0.5f;
  const float halfWide = SCENE3D_TANK_WIDTH * 0.5f;
  float fx = sinf(heading), fz = -cosf(heading); /* forward */
  float rx = cosf(heading), rz = sinf(heading);  /* to its right */
  float centre = scene3dGroundHeightAt(heights, x, z);
  float h[4], mean, p, r;
  int i;

  *pitch = *roll = 0.0f;
  if (heights == NULL) return centre;
  for (i = 0; i < 4; i++) {
    float along = (i < 2) ? halfLong : -halfLong;   /* front pair first */
    float across = (i & 1) ? halfWide : -halfWide;  /* left, then right */
    h[i] = scene3dGroundHeightAt(heights, x + fx * along + rx * across,
                                 z + fz * along + rz * across);
    if (h[i] > centre + LEAN_CORNER_REACH) h[i] = centre + LEAN_CORNER_REACH;
    if (h[i] < centre - LEAN_CORNER_REACH) h[i] = centre - LEAN_CORNER_REACH;
  }
  p = atan2f((h[0] + h[1] - h[2] - h[3]) * 0.5f, 2.0f * halfLong);
  r = atan2f((h[0] + h[2] - h[1] - h[3]) * 0.5f, 2.0f * halfWide);
  if (p > SCENE3D_TANK_LEAN_MAX) p = SCENE3D_TANK_LEAN_MAX;
  if (p < -SCENE3D_TANK_LEAN_MAX) p = -SCENE3D_TANK_LEAN_MAX;
  if (r > SCENE3D_TANK_LEAN_MAX) r = SCENE3D_TANK_LEAN_MAX;
  if (r < -SCENE3D_TANK_LEAN_MAX) r = -SCENE3D_TANK_LEAN_MAX;
  *pitch = p;
  *roll = r;
  /* On a crest it rests on its middle; across a dip, on its corners. */
  mean = (h[0] + h[1] + h[2] + h[3]) * 0.25f;
  return mean > centre ? mean : centre;
}

/* ---- effects ---- */

#define FX_PUFFS         96
#define FX_BANGS         24
#define FX_PILLS         32
#define FX_DEFAULT_DT    (1.0f / 60.0f)
#define FX_DUST_EVERY    0.16f /* squares a tank moves for each puff of dust */
#define FX_DUST_LIFE     0.85f /* seconds */
#define FX_WAKE_LIFE     1.20f
#define FX_HANG_LIFE     1.70f /* smoke left by an explosion */
#define FX_JUMP          3.0f  /* a tank that moved further was put there */
#define FX_SMOKE_ARMOUR  5     /* a pillbox with this much or less smokes */
#define FX_FLASH_REACH   1.30f /* how far ahead of a tank a shell still
                                  counts as just fired */
#define FX_MUZZLE_AHEAD  0.50f /* the muzzle, ahead of the tank's middle */

static const uint8_t kDust[4] = { 176, 156, 118, 255 };
static const uint8_t kMud[4] = { 96, 90, 62, 255 };
static const uint8_t kGrit[4] = { 146, 136, 124, 255 };
static const uint8_t kWake[4] = { 232, 240, 246, 255 };
static const uint8_t kHangSmoke[4] = { 76, 72, 70, 255 };
static const uint8_t kPillSmoke[4] = { 104, 100, 98, 255 };
static const uint8_t kPillSmokeDead[4] = { 44, 42, 42, 255 };

typedef struct FxPuff {
  bool    used;
  float   pos[3];
  float   drift[3]; /* squares a second */
  float   heading;
  float   age, life;
  uint8_t rgba[4];
} FxPuff;

static struct {
  bool     leanInMatrix;
  bool     effectsOff;
  bool     haveDt;
  float    dt;
  float    clock;
  uint32_t random;
  struct {
    bool  seen;
    float x, z;
    float owed; /* distance moved that has not made a puff yet */
  } tank[MAX_TANKS];
  FxPuff puff[FX_PUFFS];
  struct {
    float x, z;
    float until; /* clock time before which it makes no more smoke */
  } bang[FX_BANGS];
  /* The pillboxes with little armour, found again when the map changes. */
  struct {
    uint8_t mx, my, armour;
  } pill[FX_PILLS];
  int      pillCount;
  unsigned pillGeneration;
  const OverviewMap *pillMap;
  int      pillAge;
} gFx;

void scene3dEntitiesLeanInMatrix(bool on) { gFx.leanInMatrix = on; }

void scene3dEntitiesSetEffects(bool on) { gFx.effectsOff = !on; }

void scene3dEntitiesAdvance(float dt) {
  gFx.haveDt = true;
  gFx.dt = dt > 0.0f ? (dt < 0.25f ? dt : 0.25f) : 0.0f;
}

void scene3dEntitiesReset(void) {
  bool lean = gFx.leanInMatrix, off = gFx.effectsOff;
  memset(&gFx, 0, sizeof(gFx));
  gFx.leanInMatrix = lean;
  gFx.effectsOff = off;
}

void scene3dEntityModelMatrix(const Scene3dPlacement *p, float out[16]) {
  float lean[16];
  scene3dMatModel(out, p->pos[0], p->pos[1], p->pos[2], p->heading, 1.0f);
  if (!gFx.leanInMatrix || (p->pitch == 0.0f && p->roll == 0.0f)) return;
  scene3dModelLeanMatrix(lean, p->pitch, p->roll);
  scene3dMatMul(out, out, lean);
}

/* 0..1, the same run of numbers every time. */
static float fxRandom(void) {
  gFx.random = gFx.random * 1664525u + 1013904223u;
  return (float)((gFx.random >> 8) & 0xFFFFu) / 65535.0f;
}

static void fxAddPuff(float x, float y, float z, float rise, float spread,
                      float life, const uint8_t rgba[4]) {
  FxPuff *p = NULL;
  int i;
  for (i = 0; i < FX_PUFFS; i++) {
    if (!gFx.puff[i].used) {
      p = &gFx.puff[i];
      break;
    }
    /* None free: the oldest goes. */
    if (p == NULL || gFx.puff[i].age / gFx.puff[i].life > p->age / p->life) {
      p = &gFx.puff[i];
    }
  }
  p->used = true;
  p->pos[0] = x;
  p->pos[1] = y;
  p->pos[2] = z;
  p->drift[0] = (fxRandom() - 0.5f) * spread;
  p->drift[1] = rise * (0.8f + 0.4f * fxRandom());
  p->drift[2] = (fxRandom() - 0.5f) * spread;
  p->heading = fxRandom() * TWO_PI_F;
  p->age = 0.0f;
  p->life = life * (0.85f + 0.3f * fxRandom());
  memcpy(p->rgba, rgba, 4);
}

/* Dust or wake behind a tank that has moved since the last build. */
static void fxTankMoved(const Scene3dPlacement *p, const OverviewMap *om) {
  const uint8_t *colour;
  float dx, dz, moved, life, rise;
  int made = 0;

  if (p->playerNum >= MAX_TANKS) return;
  dx = p->pos[0] - gFx.tank[p->playerNum].x;
  dz = p->pos[2] - gFx.tank[p->playerNum].z;
  moved = sqrtf(dx * dx + dz * dz);
  if (!gFx.tank[p->playerNum].seen || moved > FX_JUMP) {
    moved = 0.0f;
    gFx.tank[p->playerNum].owed = 0.0f;
  }
  gFx.tank[p->playerNum].seen = true;
  gFx.tank[p->playerNum].x = p->pos[0];
  gFx.tank[p->playerNum].z = p->pos[2];
  gFx.tank[p->playerNum].owed += moved;

  if (p->flags & SCENE3D_ENT_ON_BOAT) {
    colour = kWake;
    life = FX_WAKE_LIFE;
    rise = 0.02f;
  } else {
    switch (kindAt(om, p->pos[0], p->pos[2])) {
      case SCENE3D_GROUND_ROAD:
      case SCENE3D_GROUND_BRIDGE:
      case SCENE3D_GROUND_BASE:
        /* Nothing to kick up. */
        gFx.tank[p->playerNum].owed = 0.0f;
        return;
      case SCENE3D_GROUND_SWAMP:
        colour = kMud;
        break;
      case SCENE3D_GROUND_CRATER:
      case SCENE3D_GROUND_RUBBLE:
        colour = kGrit;
        break;
      default:
        colour = kDust;
        break;
    }
    life = FX_DUST_LIFE;
    rise = 0.22f;
  }
  while (gFx.tank[p->playerNum].owed >= FX_DUST_EVERY && made < 2) {
    float back = 0.36f + 0.10f * fxRandom();
    float side = (fxRandom() - 0.5f) * 0.44f;
    float fx = sinf(p->heading), fz = -cosf(p->heading);
    gFx.tank[p->playerNum].owed -= FX_DUST_EVERY;
    fxAddPuff(p->pos[0] - fx * back - fz * side, p->pos[1] + 0.07f,
              p->pos[2] - fz * back + fx * side, rise, 0.25f, life, colour);
    made++;
  }
  if (gFx.tank[p->playerNum].owed > FX_DUST_EVERY) {
    gFx.tank[p->playerNum].owed = FX_DUST_EVERY;
  }
}

/* Smoke left hanging where an explosion is dying, once for each explosion. */
static void fxBang(float x, float y, float z) {
  int i, slot = 0;
  for (i = 0; i < FX_BANGS; i++) {
    float dx = gFx.bang[i].x - x, dz = gFx.bang[i].z - z;
    if (gFx.bang[i].until > gFx.clock && dx * dx + dz * dz < 0.04f) return;
    if (gFx.bang[i].until < gFx.bang[slot].until) slot = i;
  }
  gFx.bang[slot].x = x;
  gFx.bang[slot].z = z;
  gFx.bang[slot].until = gFx.clock + 1.0f;
  fxAddPuff(x, y + 0.10f, z, 0.42f, 0.16f, FX_HANG_LIFE, kHangSmoke);
  fxAddPuff(x + 0.08f, y + 0.22f, z - 0.05f, 0.52f, 0.16f, FX_HANG_LIFE,
            kHangSmoke);
}

/* Finds the live pillboxes that are damaged enough to smoke. */
static void fxFindPills(const OverviewMap *om) {
  int x, y;
  gFx.pillCount = 0;
  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      int armour = 15;
      if (!scene3dGroundPillOfTile(om->tile[x][y], &armour, NULL)) continue;
      if (armour > FX_SMOKE_ARMOUR) continue;
      if (scene3dGroundIsRemembered(om->flags[x][y])) continue;
      if (gFx.pillCount >= FX_PILLS) return;
      gFx.pill[gFx.pillCount].mx = (uint8_t)x;
      gFx.pill[gFx.pillCount].my = (uint8_t)y;
      gFx.pill[gFx.pillCount].armour = (uint8_t)armour;
      gFx.pillCount++;
    }
  }
}

static Scene3dPlacement *fxPlace(Scene3dPlacement *out, int maxOut, int *count,
                                 Scene3dPlacement *spare, uint8_t kind,
                                 int param, const uint8_t rgba[4]) {
  Scene3dPlacement *p = nextSlot(out, maxOut, *count, spare);
  (*count)++;
  p->kind = kind;
  p->param = (uint8_t)param;
  p->flags = SCENE3D_ENT_EFFECT;
  setColour(p, rgba);
  return p;
}

static int puffStage(float part) {
  int stage = (int)(part * (float)SCENE3D_PUFF_STAGES);
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_PUFF_STAGES) stage = SCENE3D_PUFF_STAGES - 1;
  return stage;
}

int scene3dEntitiesBuild(Scene3dPlacement *out, int maxOut,
                         const screenTanks *tanks, const screenLgm *lgms,
                         const screenBullets *bullets, const OverviewMap *om,
                         const uint8_t *heights) {
  /* What a muzzle flash needs to know of each tank. */
  struct {
    float pos[3], heading, pitch;
    int   flash; /* stage, or -1 for none */
  } gun[MAX_TANKS];
  Scene3dPlacement spare;
  bool effects = !gFx.effectsOff;
  float dt = gFx.haveDt ? gFx.dt : FX_DEFAULT_DT;
  int guns = 0;
  int count = 0;
  int i;

  gFx.haveDt = false;
  if (effects) gFx.clock += dt;

  if (tanks != NULL) {
    for (i = 0; i < tanks->numTanksScreen && i < MAX_TANKS; i++) {
      const screenPosTank *t = &tanks->pos[i];
      Scene3dPlacement *p;
      uint8_t flags = 0;
      float x, z;

      if (!scene3dEntityTankFrame(t->frame, NULL, &flags)) continue;
      x = (float)t->mx + ((float)t->wx + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
      z = (float)t->my + ((float)t->wy + TANK_CENTRE_OFFSET) / WORLD_PER_SQUARE;
      if (kindAt(om, x, z) == SCENE3D_GROUND_FOREST) {
        flags |= SCENE3D_ENT_IN_TREES;
      }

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
        p->pos[1] = tankOnGround(heights, x, z, p->heading, &p->pitch,
                                 &p->roll);
        if (isWaterKind(kindAt(om, x, z))) {
          /* Wading: its tracks are under the water, on the bed's slope. */
          p->pos[1] += SCENE3D_RIVER_LEVEL - SCENE3D_WADE_DEPTH;
        }
        if (!gFx.leanInMatrix) {
          p->param = (uint8_t)scene3dModelTankLeanParam(p->pitch, p->roll);
        }
      }
      setColour(p, (flags & SCENE3D_ENT_ENEMY)  ? kScene3dColourEnemy
                   : (flags & SCENE3D_ENT_ALLY) ? kScene3dColourAlly
                                                : kScene3dColourSelf);
      memcpy(p->name, t->playerName, sizeof(p->name));
      p->name[sizeof(p->name) - 1] = '\0';

      if (effects) fxTankMoved(p, om);
      memcpy(gun[guns].pos, p->pos, sizeof(gun[guns].pos));
      if (flags & SCENE3D_ENT_ON_BOAT) {
        gun[guns].pos[1] += SCENE3D_BOAT_DECK_HEIGHT;
      }
      gun[guns].heading = p->heading;
      gun[guns].pitch = p->pitch;
      gun[guns].flash = -1;
      guns++;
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
        /* A shell just ahead of a tank and going the way it faces was fired
           by it a moment ago. */
        for (i = 0; i < guns; i++) {
          float fx = sinf(gun[i].heading), fz = -cosf(gun[i].heading);
          float dx = x - gun[i].pos[0], dz = z - gun[i].pos[2];
          float ahead = dx * fx + dz * fz;
          float aside = fabsf(dx * fz - dz * fx);
          float turn = fabsf(remainderf(p->heading - gun[i].heading, TWO_PI_F));
          int stage;
          if (ahead < 0.05f || ahead > FX_FLASH_REACH || aside > 0.25f ||
              turn > 0.30f) {
            continue;
          }
          stage = (int)(ahead / FX_FLASH_REACH *
                        (float)SCENE3D_MUZZLE_FLASH_STAGES);
          if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) {
            stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
          }
          if (gun[i].flash < 0 || stage < gun[i].flash) gun[i].flash = stage;
        }
      } else if (q->frame >= SHELL_EXPLOSION8 && q->frame <= SHELL_EXPLOSION1) {
        int stage = SHELL_EXPLOSION1 - q->frame;
        /* A whole-square sprite drawn from its corner. */
        x += 0.5f;
        z += 0.5f;
        p = nextSlot(out, maxOut, count, &spare);
        count++;
        p->param = (uint8_t)stage;
        if (effects && isWaterKind(kindAt(om, x, z))) {
          p->kind = SCENE3D_MODEL_SPLASH;
          p->pos[1] = scene3dGroundHeightAt(heights, x, z) + SCENE3D_RIVER_LEVEL;
        } else {
          p->kind = SCENE3D_MODEL_EXPLOSION;
          p->pos[1] =
              scene3dGroundHeightAt(heights, x, z) + SCENE3D_EXPLOSION_HEIGHT;
          if (effects && stage >= 5) fxBang(x, p->pos[1], z);
        }
      } else {
        continue;
      }
      setColour(p, kScene3dColourPlain);
      p->pos[0] = x;
      p->pos[2] = z;
    }
  }

  if (!effects) return count;

  for (i = 0; i < guns; i++) {
    Scene3dPlacement *p;
    float reach = FX_MUZZLE_AHEAD;
    if (gun[i].flash < 0) continue;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_MUZZLE_FLASH,
                gun[i].flash, kScene3dColourPlain);
    p->heading = gun[i].heading;
    p->pos[0] = gun[i].pos[0] + sinf(gun[i].heading) * reach;
    p->pos[1] = gun[i].pos[1] + SCENE3D_TANK_MUZZLE_HEIGHT +
                sinf(gun[i].pitch) * reach;
    p->pos[2] = gun[i].pos[2] - cosf(gun[i].heading) * reach;
  }

  for (i = 0; i < FX_PUFFS; i++) {
    FxPuff *f = &gFx.puff[i];
    Scene3dPlacement *p;
    if (!f->used) continue;
    f->age += dt;
    if (f->age >= f->life) {
      f->used = false;
      continue;
    }
    f->pos[0] += f->drift[0] * dt;
    f->pos[1] += f->drift[1] * dt;
    f->pos[2] += f->drift[2] * dt;
    p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_PUFF,
                puffStage(f->age / f->life), f->rgba);
    memcpy(p->pos, f->pos, sizeof(p->pos));
    p->heading = f->heading;
  }

  if (om != NULL) {
    gFx.pillAge++;
    if (om != gFx.pillMap || om->generation != gFx.pillGeneration ||
        gFx.pillAge > 120) {
      fxFindPills(om);
      gFx.pillMap = om;
      gFx.pillGeneration = om->generation;
      gFx.pillAge = 0;
    }
    for (i = 0; i < gFx.pillCount; i++) {
      float cx = (float)gFx.pill[i].mx + 0.5f, cz = (float)gFx.pill[i].my + 0.5f;
      float base = scene3dGroundHeightAt(heights, cx, cz) + 0.30f;
      bool dead = gFx.pill[i].armour <= 1;
      int puffs = dead ? 5 : 4;
      int k;
      for (k = 0; k < puffs; k++) {
        /* Each puff climbs from the pillbox and starts again, the puffs of
           one pillbox evenly apart and no two pillboxes in step. */
        float start = (float)((gFx.pill[i].mx * 7 + gFx.pill[i].my * 13) % 16) /
                      16.0f;
        float part = gFx.clock * 0.36f + start + (float)k / (float)puffs;
        Scene3dPlacement *p;
        part -= floorf(part);
        p = fxPlace(out, maxOut, &count, &spare, SCENE3D_MODEL_PUFF,
                    puffStage(part), dead ? kPillSmokeDead : kPillSmoke);
        p->pos[0] = cx + 0.10f * sinf(part * 5.0f + (float)k) + 0.25f * part;
        p->pos[1] = base + 1.25f * part;
        p->pos[2] = cz + 0.08f * cosf(part * 4.0f + (float)k * 2.0f);
        p->heading = (float)k * 1.7f;
      }
    }
  }
  return count;
}
