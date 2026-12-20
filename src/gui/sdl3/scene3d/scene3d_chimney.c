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
 *Filename:      scene3d_chimney.c
 *Purpose:
 *  Which chimneys smoke and where their puffs are: see
 *  scene3d_chimney.h.
 *********************************************************/

#include "scene3d_chimney.h"

#include <math.h>
#include <string.h>

#include "scene3d_models.h"

#define CHIMNEY_TWO_PI 6.28318530718f
/* Two places closer than this across are the same chimney's. */
#define CHIMNEY_SAME   0.02f
/* The clock is taken back by CHIMNEY_WRAP_BY once it passes
 * CHIMNEY_WRAP_AT, so that it stays fine enough to place a puff: a whole
 * number of puffs, CHIMNEY_WRAP_PUFFS, which is also how often each
 * chimney's puffs take the same turns again, so the smoke goes on as it
 * was. */
#define CHIMNEY_WRAP_AT    3600.0f
#define CHIMNEY_WRAP_PUFFS 3000
#define CHIMNEY_WRAP_BY    ((float)CHIMNEY_WRAP_PUFFS * SCENE3D_CHIMNEY_EVERY)

static uint32_t chimneyHash(uint32_t a, uint32_t b, uint32_t c) {
  uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^
               (c + 0x165667B1u) * 0xC2B2AE3Du;
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 12;
  h *= 0x297A2D39u;
  h ^= h >> 15;
  return h;
}

/* 0 to just under 1, from 16 bits of h. */
static float chimneyUnit(uint32_t h, int shift) {
  return (float)((h >> shift) & 0xFFFFu) / 65536.0f;
}

bool scene3dChimneySmokes(int mx, int my, float share) {
  if (!(share > 0.0f)) return false;
  if (share >= 1.0f) return true;
  return chimneyUnit(chimneyHash((uint32_t)mx, (uint32_t)my, 7451u), 8) <
         share;
}

void scene3dChimneySmokeReset(Scene3dChimneySmoke *s) {
  if (s != NULL) memset(s, 0, sizeof *s);
}

/* Whether a chimney's last puff has gone at clock `clock`. */
static bool chimneyGone(const Scene3dChimney *c, float clock) {
  return c->until != SCENE3D_CHIMNEY_SMOKING &&
         clock - c->until > SCENE3D_CHIMNEY_LIFE;
}

/* Forgets the chimneys whose smoke has gone. */
static void chimneyForgetGone(Scene3dChimneySmoke *s) {
  int kept = 0;
  for (int i = 0; i < s->count; i++) {
    if (!chimneyGone(&s->at[i], s->clock)) s->at[kept++] = s->at[i];
  }
  s->count = kept;
}

void scene3dChimneySmokeAdvance(Scene3dChimneySmoke *s, float dt) {
  if (s == NULL) return;
  if (!(dt > 0.0f)) dt = 0.0f;
  if (dt > 0.25f) dt = 0.25f;
  s->clock += dt;
  if (s->clock > CHIMNEY_WRAP_AT) {
    s->clock -= CHIMNEY_WRAP_BY;
    for (int i = 0; i < s->count; i++) {
      s->at[i].from -= CHIMNEY_WRAP_BY;
      if (s->at[i].until != SCENE3D_CHIMNEY_SMOKING) {
        s->at[i].until -= CHIMNEY_WRAP_BY;
      }
    }
  }
  chimneyForgetGone(s);
}

void scene3dChimneySmokeSetChunk(Scene3dChimneySmoke *s, int chunk,
                                 const float (*pos)[3], int count) {
  bool listed[SCENE3D_CHIMNEY_KEPT];
  bool first;
  if (s == NULL || chunk < 0 || chunk >= SCENE3D_CHUNK_COUNT) return;
  if (pos == NULL || count < 0) count = 0;
  first = !s->chunkSeen[chunk];
  s->chunkSeen[chunk] = 1;
  chimneyForgetGone(s);
  memset(listed, 0, sizeof listed);
  for (int k = 0; k < count; k++) {
    int found = -1;
    for (int i = 0; i < s->count && found < 0; i++) {
      const Scene3dChimney *c = &s->at[i];
      if (c->chunk == chunk && c->until == SCENE3D_CHIMNEY_SMOKING &&
          !listed[i] && fabsf(c->pos[0] - pos[k][0]) < CHIMNEY_SAME &&
          fabsf(c->pos[2] - pos[k][2]) < CHIMNEY_SAME) {
        found = i;
      }
    }
    if (found < 0) {
      Scene3dChimney *c;
      if (s->count >= SCENE3D_CHIMNEY_KEPT) continue;
      found = s->count++;
      c = &s->at[found];
      /* As if it had always smoked, its smoke in the air already. */
      c->from = first ? s->clock - SCENE3D_CHIMNEY_LIFE - SCENE3D_CHIMNEY_EVERY
                      : s->clock;
      c->until = SCENE3D_CHIMNEY_SMOKING;
      c->chunk = chunk;
      c->seed = chimneyHash((uint32_t)(int32_t)floorf(pos[k][0] * 64.0f),
                            (uint32_t)(int32_t)floorf(pos[k][2] * 64.0f),
                            131u);
    }
    memcpy(s->at[found].pos, pos[k], sizeof s->at[found].pos);
    listed[found] = true;
  }
  /* The chimneys that are not there any more stop. */
  for (int i = 0; i < s->count; i++) {
    Scene3dChimney *c = &s->at[i];
    if (c->chunk == chunk && !listed[i] &&
        c->until == SCENE3D_CHIMNEY_SMOKING) {
      c->until = s->clock;
    }
  }
}

int scene3dChimneySmokePick(const Scene3dChimneySmoke *s, const float eye[3],
                            const float target[3], const float forward[3],
                            float reach, int *out, int most) {
  float dist[SCENE3D_CHIMNEY_KEPT];
  int n = 0;
  if (s == NULL || eye == NULL || target == NULL || forward == NULL ||
      out == NULL || most <= 0) {
    return 0;
  }
  if (most > SCENE3D_CHIMNEY_KEPT) most = SCENE3D_CHIMNEY_KEPT;
  for (int i = 0; i < s->count; i++) {
    const Scene3dChimney *c = &s->at[i];
    float dx = c->pos[0] - target[0], dz = c->pos[2] - target[2];
    float along, d;
    int at;
    if (chimneyGone(c, s->clock) || dx * dx + dz * dz > reach * reach) {
      continue;
    }
    /* Behind the eye by more than a square: none of its smoke shows. */
    along = (c->pos[0] - eye[0]) * forward[0] +
            (c->pos[1] - eye[1]) * forward[1] +
            (c->pos[2] - eye[2]) * forward[2];
    if (along < -1.0f) continue;
    dx = c->pos[0] - eye[0];
    dz = c->pos[2] - eye[2];
    d = dx * dx + (c->pos[1] - eye[1]) * (c->pos[1] - eye[1]) + dz * dz;
    at = n;
    while (at > 0 && dist[at - 1] > d) at--;
    if (at >= most) continue;
    if (n < most) n++;
    for (int k = n - 1; k > at; k--) {
      out[k] = out[k - 1];
      dist[k] = dist[k - 1];
    }
    out[at] = i;
    dist[at] = d;
  }
  return n;
}

int scene3dChimneyPuffs(const Scene3dChimney *c, float clock,
                        const uint8_t rgba[4], Scene3dPlacement *out,
                        int max) {
  const float every = SCENE3D_CHIMNEY_EVERY, life = SCENE3D_CHIMNEY_LIFE;
  /* A puff rises quickly at first and slows; the higher it is, the more
     the wind carries it. */
  const float slow = 1.6f;
  const float top = 1.0f - expf(-life / slow);
  /* Across the wind, for the puffs' wander. */
  const float acrossX = -SCENE3D_CHIMNEY_WIND_Z, acrossZ = SCENE3D_CHIMNEY_WIND_X;
  float phase;
  int first, last, n = 0;
  if (c == NULL || out == NULL || max <= 0) return 0;
  if (max > SCENE3D_CHIMNEY_PUFFS) max = SCENE3D_CHIMNEY_PUFFS;
  phase = chimneyUnit(c->seed, 0) * every;
  first = (int)floorf((clock - life - phase) / every) + 1;
  last = (int)floorf((clock - phase) / every);
  /* The youngest first, so that where there is room for fewer the ones
     left out are those nearly gone. */
  for (int k = last; k >= first && n < max; k--) {
    float born = phase + (float)k * every;
    float age = clock - born, part, rise, lean, wander, size;
    uint32_t h;
    int stage;
    Scene3dPlacement *p;
    if (age < 0.0f || age >= life) continue;
    if (born < c->from || born >= c->until) continue;
    part = age / life;
    h = chimneyHash(c->seed,
                    (uint32_t)(((k % CHIMNEY_WRAP_PUFFS) + CHIMNEY_WRAP_PUFFS) %
                               CHIMNEY_WRAP_PUFFS),
                    3307u);
    rise = SCENE3D_CHIMNEY_RISE * (1.0f - expf(-age / slow)) / top;
    lean = SCENE3D_CHIMNEY_DRIFT * (0.3f * part + 0.7f * part * part);
    wander = (chimneyUnit(h, 0) - 0.5f) * 0.30f * part;
    size = SCENE3D_CHIMNEY_BORN +
           (SCENE3D_CHIMNEY_GROWN - SCENE3D_CHIMNEY_BORN) * powf(part, 0.8f);
    stage = SCENE3D_CHIMNEY_STAGE_FIRST +
            (int)(part * (float)(SCENE3D_BILLOW_STAGES -
                                 SCENE3D_CHIMNEY_STAGE_FIRST));
    if (stage >= SCENE3D_BILLOW_STAGES) stage = SCENE3D_BILLOW_STAGES - 1;
    p = &out[n++];
    memset(p, 0, sizeof *p);
    p->kind = SCENE3D_MODEL_PUFF;
    p->param = (uint8_t)(SCENE3D_PUFF_BILLOW + stage);
    p->flags = SCENE3D_ENT_EFFECT;
    p->playerNum = SCENE3D_NO_PLAYER;
    memcpy(p->rgba, rgba, 4);
    p->pos[0] = c->pos[0] + SCENE3D_CHIMNEY_WIND_X * lean + acrossX * wander;
    p->pos[1] = c->pos[1] + rise + (chimneyUnit(h, 16) - 0.5f) * 0.06f * part;
    p->pos[2] = c->pos[2] + SCENE3D_CHIMNEY_WIND_Z * lean + acrossZ * wander;
    p->heading = chimneyUnit(h, 8) * CHIMNEY_TWO_PI;
    p->scale = size * (0.9f + 0.2f * chimneyUnit(h, 4));
  }
  return n;
}

int scene3dChimneySmokePlace(const Scene3dChimneySmoke *s, const float eye[3],
                             const float target[3], const float forward[3],
                             float reach, const uint8_t rgba[4],
                             Scene3dPlacement *out, int max) {
  int picked[SCENE3D_CHIMNEY_DRAWN];
  int count, n = 0;
  if (s == NULL || rgba == NULL || out == NULL || max <= 0) return 0;
  count = scene3dChimneySmokePick(s, eye, target, forward, reach, picked,
                                  SCENE3D_CHIMNEY_DRAWN);
  for (int i = 0; i < count && n < max; i++) {
    n += scene3dChimneyPuffs(&s->at[picked[i]], s->clock, rgba, out + n,
                             max - n);
  }
  return n;
}
