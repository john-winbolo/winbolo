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
 *Filename:      scene3d_flags.c
 *Purpose:
 *  The time and the colours of a base's flag coming down
 *  its pole and going back up: see scene3d_flags.h.
 *********************************************************/

#include "scene3d_flags.h"

#include <math.h>
#include <string.h>

/* How far from the end of the cloth at the pole the pole itself is looked
 * for, in squares, across the level. */
#define FLAG_POLE_REACH 0.03f
/* How close to the end at the pole a cloth vertex is to count as on it. */
#define FLAG_POLE_END   0.005f
/* How far above the foot of the pole the flag stops. */
#define FLAG_FOOT_GAP   0.01f

void scene3dFlagsReset(Scene3dFlags *f) {
  if (f != NULL) memset(f, 0, sizeof *f);
}

void scene3dFlagsStop(Scene3dFlags *f) {
  if (f != NULL) f->moveCount = 0;
}

/* 0 at or below 0, 1 at or above 1, and an S-curve between. */
static float ease(float t) {
  if (t <= 0.0f) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

float scene3dFlagLowered(float age) {
  if (!(age > 0.0f)) return 0.0f;
  if (age < SCENE3D_FLAG_LOWER_SECONDS) {
    return ease(age / SCENE3D_FLAG_LOWER_SECONDS);
  }
  age -= SCENE3D_FLAG_LOWER_SECONDS;
  if (age < SCENE3D_FLAG_WAIT_SECONDS) return 1.0f;
  age -= SCENE3D_FLAG_WAIT_SECONDS;
  return 1.0f - ease(age / SCENE3D_FLAG_RAISE_SECONDS);
}

/* Where, 0..1, ease is `v`. */
static float easeTo(float v) {
  float lo = 0.0f, hi = 1.0f;
  if (v <= 0.0f) return 0.0f;
  if (v >= 1.0f) return 1.0f;
  for (int i = 0; i < 24; i++) {
    float mid = 0.5f * (lo + hi);
    if (ease(mid) < v) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return 0.5f * (lo + hi);
}

/* The age at which a flag coming down is `lowered` down its pole. */
static float ageLowered(float lowered) {
  return easeTo(lowered) * SCENE3D_FLAG_LOWER_SECONDS;
}

/* The age at which a flag going up is `lowered` down its pole. */
static float ageRaised(float lowered) {
  return SCENE3D_FLAG_LOWER_SECONDS + SCENE3D_FLAG_WAIT_SECONDS +
         easeTo(1.0f - lowered) * SCENE3D_FLAG_RAISE_SECONDS;
}

static int findBase(const Scene3dFlagBase *list, int count, int mx, int my) {
  for (int i = 0; i < count; i++) {
    if (list[i].mx == mx && list[i].my == my) return i;
  }
  return -1;
}

static int findMove(const Scene3dFlags *f, int mx, int my) {
  for (int i = 0; i < f->moveCount; i++) {
    if (f->move[i].mx == mx && f->move[i].my == my) return i;
  }
  return -1;
}

static void dropMove(Scene3dFlags *f, int i) {
  f->move[i] = f->move[--f->moveCount];
}

/* How many flags are kept, or are not. */
static int countKept(const Scene3dFlags *f, bool kept) {
  int n = 0;
  for (int i = 0; i < f->moveCount; i++) {
    if (f->move[i].kept == kept) n++;
  }
  return n;
}

/* Starts the flag of the base on (mx, my) down, drawn in `was` until it is
 * at the foot of its pole. */
static bool startMove(Scene3dFlags *f, int mx, int my, const uint8_t was[4]) {
  int i = findMove(f, mx, my);
  if (i >= 0) {
    Scene3dFlagMove *m = &f->move[i];
    if (m->age < SCENE3D_FLAG_LOWER_SECONDS) {
      /* Still coming down in the colour it had: on down it goes, and up in
         the latest. */
      return true;
    }
    /* Waiting or going up in the colour now replaced: down again in that
       colour from where it is. */
    memcpy(m->was, was, 4);
    m->age = ageLowered(scene3dFlagLowered(m->age));
    return true;
  }
  if (countKept(f, false) >= SCENE3D_FLAGS_MOVING) return false;
  Scene3dFlagMove *m = &f->move[f->moveCount++];
  memset(m, 0, sizeof *m);
  m->mx = (uint8_t)mx;
  m->my = (uint8_t)my;
  memcpy(m->was, was, 4);
  m->age = 0.0f;
  return true;
}

/* Keeps the flag of the dead base on (mx, my) down: from where it is, drawn
 * in `was` while it comes down, when `seen` (the base was in sight before
 * and is now), else at the foot at once. Returns whether a flag started
 * down. */
static bool keepMove(Scene3dFlags *f, int mx, int my, const uint8_t was[4],
                     bool seen) {
  int i = findMove(f, mx, my);
  Scene3dFlagMove *m;
  if (i >= 0) {
    m = &f->move[i];
    if (m->kept) return false;
    m->kept = true;
    if (!seen) {
      m->age = SCENE3D_FLAG_LOWER_SECONDS;
      return false;
    }
    if (m->age >= SCENE3D_FLAG_LOWER_SECONDS) {
      /* Waiting or going up: down again from where it is, in the colour the
         base is drawn in now. */
      memcpy(m->was, was, 4);
      m->age = ageLowered(scene3dFlagLowered(m->age));
    }
    return true;
  }
  if (countKept(f, true) >= SCENE3D_FLAGS_KEPT) return false;
  m = &f->move[f->moveCount++];
  memset(m, 0, sizeof *m);
  m->mx = (uint8_t)mx;
  m->my = (uint8_t)my;
  memcpy(m->was, was, 4);
  m->kept = true;
  m->age = seen ? 0.0f : SCENE3D_FLAG_LOWER_SECONDS;
  return seen;
}

/* Lets the kept flag move i go: back up from where it is when its base is
 * in sight (`seen`) and a moving flag is free, else up at once. */
static void releaseMove(Scene3dFlags *f, int i, bool seen) {
  Scene3dFlagMove *m = &f->move[i];
  if (!seen || countKept(f, false) >= SCENE3D_FLAGS_MOVING) {
    dropMove(f, i);
    return;
  }
  m->kept = false;
  m->age = ageRaised(scene3dFlagLowered(m->age));
}

int scene3dFlagsSee(Scene3dFlags *f, const Scene3dFlagBase *bases, int count) {
  int started = 0;
  if (f == NULL) return 0;
  if (bases == NULL || count < 0) count = 0;
  if (count > SCENE3D_FLAGS_BASES) count = SCENE3D_FLAGS_BASES;

  /* A flag whose base is gone stops; one whose base is out of sight stops
     too, unless the base is dead, when it is at the foot at once. */
  for (int i = f->moveCount - 1; i >= 0; i--) {
    int at = findBase(bases, count, f->move[i].mx, f->move[i].my);
    if (at < 0 || (!bases[at].live && !bases[at].dead)) {
      dropMove(f, i);
    } else if (!bases[at].live && f->move[i].kept) {
      f->move[i].age = SCENE3D_FLAG_LOWER_SECONDS;
    }
  }
  for (int i = 0; i < count; i++) {
    const Scene3dFlagBase *b = &bases[i];
    int was = f->primed ? findBase(f->base, f->baseCount, b->mx, b->my) : -1;
    bool seen = was >= 0 && f->base[was].live && b->live;
    int moving = findMove(f, b->mx, b->my);
    if (b->dead) {
      /* The colour it is drawn in as its flag comes down: the one it had. */
      const uint8_t *in = seen ? f->base[was].rgba : b->rgba;
      if (keepMove(f, b->mx, b->my, in, seen && !f->base[was].dead)) {
        started++;
      }
      continue;
    }
    if (moving >= 0 && f->move[moving].kept) {
      releaseMove(f, moving, seen);
      continue;
    }
    if (!seen) continue;
    if (memcmp(f->base[was].rgba, b->rgba, 4) == 0) continue;
    if (startMove(f, b->mx, b->my, f->base[was].rgba)) {
      started++;
    }
  }
  if (count > 0) memcpy(f->base, bases, sizeof(*bases) * (size_t)count);
  f->baseCount = count;
  f->primed = true;
  return started;
}

void scene3dFlagsStep(Scene3dFlags *f, float dt) {
  if (f == NULL || !(dt > 0.0f)) return;
  for (int i = f->moveCount - 1; i >= 0; i--) {
    f->move[i].age += dt;
    if (f->move[i].kept) {
      if (f->move[i].age > SCENE3D_FLAG_LOWER_SECONDS) {
        f->move[i].age = SCENE3D_FLAG_LOWER_SECONDS;
      }
    } else if (f->move[i].age >= SCENE3D_FLAG_SECONDS) {
      dropMove(f, i);
    }
  }
}

bool scene3dFlagsMoving(const Scene3dFlags *f) {
  return f != NULL && f->moveCount > 0;
}

int scene3dFlagsHeldIn(const Scene3dFlags *f, uint8_t (*squares)[2],
                       uint8_t (*rgba)[4], int max) {
  int n = 0;
  if (f == NULL) return 0;
  for (int i = 0; i < f->moveCount && n < max; i++) {
    const Scene3dFlagMove *m = &f->move[i];
    if (m->age >= SCENE3D_FLAG_LOWER_SECONDS) continue;
    squares[n][0] = m->mx;
    squares[n][1] = m->my;
    memcpy(rgba[n], m->was, 4);
    n++;
  }
  return n;
}

int scene3dFlagsDownIn(const Scene3dFlags *f, float drop, float (*out)[4],
                       int max) {
  int n = 0;
  if (f == NULL || !(drop > 0.0f)) return 0;
  for (int i = 0; i < f->moveCount && n < max; i++) {
    const Scene3dFlagMove *m = &f->move[i];
    out[n][0] = (float)m->mx;
    out[n][1] = (float)m->my;
    out[n][2] = drop * scene3dFlagLowered(m->age);
    out[n][3] = 0.0f;
    n++;
  }
  return n;
}

int scene3dFlagsKeptIn(const Scene3dFlagBase *bases, int count, float drop,
                       float (*out)[4], int max) {
  int n = 0;
  if (bases == NULL || !(drop > 0.0f)) return 0;
  for (int i = 0; i < count && n < max; i++) {
    if (!bases[i].dead) continue;
    out[n][0] = (float)bases[i].mx;
    out[n][1] = (float)bases[i].my;
    out[n][2] = drop;
    out[n][3] = 0.0f;
    n++;
  }
  return n;
}

static bool isCloth(const Scene3dVertex *v) {
  return SCENE3D_VERTEX_NAMED(v) &&
         floorf(v->tag[0] + 0.5f) == SCENE3D_MATERIAL_CLOTH;
}

float scene3dFlagDropOf(const Scene3dMesh *m) {
  float foot = 0.0f, low = 0.0f, nearest = 0.0f;
  float pole[2] = {0.0f, 0.0f};
  uint32_t cloth = 0, atPole = 0, i;
  bool haveFoot = false;
  if (m == NULL || m->verts == NULL) return 0.0f;
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    if (!isCloth(v)) continue;
    if (cloth == 0 || v->pos[1] < low) low = v->pos[1];
    if (cloth == 0 || v->tag[1] < nearest) nearest = v->tag[1];
    cloth++;
  }
  if (cloth == 0) return 0.0f;
  /* The end of the cloth at the pole: where it carries least. */
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    if (!isCloth(v) || v->tag[1] > nearest + FLAG_POLE_END) continue;
    pole[0] += v->pos[0];
    pole[1] += v->pos[2];
    atPole++;
  }
  pole[0] /= (float)atPole;
  pole[1] /= (float)atPole;
  /* The pole: the triangles of the rest of the model that lie wholly close
     round that end, under the cloth's foot. A kerb or a post the pole stands
     on reaches further out and is not part of it. */
  for (i = 0; m->indices != NULL && i + 2 < m->indexCount; i += 3) {
    float lowest = 0.0f;
    bool pole3 = true;
    for (int k = 0; k < 3 && pole3; k++) {
      uint32_t at = m->indices[i + (uint32_t)k];
      const Scene3dVertex *v;
      float dx, dz;
      if (at >= m->vertCount) {
        pole3 = false;
        break;
      }
      v = &m->verts[at];
      dx = v->pos[0] - pole[0];
      dz = v->pos[2] - pole[1];
      if (isCloth(v) || dx * dx + dz * dz > FLAG_POLE_REACH * FLAG_POLE_REACH) {
        pole3 = false;
      }
      if (k == 0 || v->pos[1] < lowest) lowest = v->pos[1];
    }
    if (!pole3 || lowest >= low) continue;
    if (!haveFoot || lowest < foot) foot = lowest;
    haveFoot = true;
  }
  if (!haveFoot || foot < 0.0f) foot = 0.0f;
  float drop = low - foot - FLAG_FOOT_GAP;
  return drop > 0.0f ? drop : 0.0f;
}
