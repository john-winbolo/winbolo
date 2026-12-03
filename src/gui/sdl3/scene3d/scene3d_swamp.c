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
 *Name:          Scene3D Swamp Water
 *Filename:      scene3d_swamp.c
 *Purpose:
 *  Where a swamp square shows standing water: the ground's
 *  shader's own sums (shaders/scene3d.frag.hlsl) done again
 *  on the CPU with the numbers of scene3d_swamp_pool.h. See
 *  scene3d_swamp.h.
 *********************************************************/

#include "scene3d_swamp.h"

#include <math.h>
#include <stdint.h>

#include "scene3d_swamp_pool.h"

#define F(x) ((float)(x))

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

static float smooth(float from, float to, float v) {
  float t = clamp01((v - from) / (to - from));
  return t * t * (3.0f - 2.0f * t);
}

/* hash21 in the shader: a hash of the whole numbers of the cell, done in
 * 32-bit integers as the GPU does it. */
static float hash21(float x, float z) {
  uint32_t qx = (uint32_t)(int32_t)floorf(x) * 1597334673u;
  uint32_t qz = (uint32_t)(int32_t)floorf(z) * 3812015801u;
  uint32_t n = (qx ^ qz) * 1597334673u;
  return (float)(n >> 8) * (1.0f / 16777216.0f);
}

float scene3dSwampNoise(float x, float z) {
  float ix = floorf(x), iz = floorf(z);
  float fx = x - ix, fz = z - iz;
  float a, b, c, d;
  fx = fx * fx * (3.0f - 2.0f * fx);
  fz = fz * fz * (3.0f - 2.0f * fz);
  a = hash21(ix, iz);
  b = hash21(ix + 1.0f, iz);
  c = hash21(ix, iz + 1.0f);
  d = hash21(ix + 1.0f, iz + 1.0f);
  return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fz;
}

/* ultraLayer in the shader: a noise `scale` lumps to a square, going over to
 * its average where the lumps would be finer than a pixel. */
static float layer(float x, float z, float scale, float seed, float pixel) {
  float show = clamp01(1.0f - pixel * scale * 1.4f);
  if (show <= 0.0f) return 0.5f;
  return 0.5f + (scene3dSwampNoise(x * scale + seed, z * scale + seed) - 0.5f) *
                    show;
}

float scene3dSwampPuddle(float x, float z) {
  float lie =
      scene3dSwampNoise(x * F(SCENE3D_SWAMP_PUDDLE_A_SCALE) +
                            F(SCENE3D_SWAMP_PUDDLE_A_SEED),
                        z * F(SCENE3D_SWAMP_PUDDLE_A_SCALE) +
                            F(SCENE3D_SWAMP_PUDDLE_A_SEED)) *
          F(SCENE3D_SWAMP_PUDDLE_A_SHARE) +
      scene3dSwampNoise(x * F(SCENE3D_SWAMP_PUDDLE_B_SCALE),
                        z * F(SCENE3D_SWAMP_PUDDLE_B_SCALE)) *
          F(SCENE3D_SWAMP_PUDDLE_B_SHARE);
  return smooth(F(SCENE3D_SWAMP_PUDDLE_FROM), F(SCENE3D_SWAMP_PUDDLE_TO), lie);
}

float scene3dSwampPool(float x, float z, float edge, float pixel) {
  float lie =
      scene3dSwampNoise(x * F(SCENE3D_SWAMP_POOL_A_SCALE) +
                            F(SCENE3D_SWAMP_POOL_A_SEED),
                        z * F(SCENE3D_SWAMP_POOL_A_SCALE) +
                            F(SCENE3D_SWAMP_POOL_A_SEED)) *
          F(SCENE3D_SWAMP_POOL_A_SHARE) +
      scene3dSwampNoise(x * F(SCENE3D_SWAMP_POOL_B_SCALE) +
                            F(SCENE3D_SWAMP_POOL_B_SEED),
                        z * F(SCENE3D_SWAMP_POOL_B_SCALE) +
                            F(SCENE3D_SWAMP_POOL_B_SEED)) *
          F(SCENE3D_SWAMP_POOL_B_SHARE);
  float level = F(SCENE3D_SWAMP_POOL_LEVEL) +
                F(SCENE3D_SWAMP_POOL_EDGE_RISE) * edge;
  return smooth(level,
                level + F(SCENE3D_SWAMP_POOL_SOFT) +
                    pixel * F(SCENE3D_SWAMP_POOL_PIXEL_SOFT),
                lie);
}

/* The kind of square (sx, sz), which is within a square of (mx, my). */
static Scene3dGroundKind kindNear(const Scene3dGroundKind kinds[3][3], int mx,
                                  int my, int sx, int sz) {
  int dx = sx - mx, dz = sz - my;
  if (dx < -1 || dx > 1 || dz < -1 || dz > 1) return SCENE3D_GROUND_UNSEEN;
  return kinds[dz + 1][dx + 1];
}

/* The miniature look's share of swamp at a point and how far the point is
 * towards the swamp's edge (ultraGroundLook): the kinds of the four squares
 * whose middles are round the point, read at a point that wanders, each
 * standing higher or lower by a noise, the highest taking the point. */
static float miniatureSwampShare(const Scene3dGroundKind kinds[3][3], int mx,
                                 int my, float x, float z, float pixel,
                                 float *edge) {
  static const float kRise[7] = {
    0.0f, F(SCENE3D_KINDS_RISE_GRASS), F(SCENE3D_KINDS_RISE_SWAMP),
    F(SCENE3D_KINDS_RISE_RUBBLE), F(SCENE3D_KINDS_RISE_BURNT),
    F(SCENE3D_KINDS_RISE_FOREST), F(SCENE3D_KINDS_RISE_SHORE)
  };
  float w[7] = {0.0f}, h[7], v[7];
  float wx, wz, gx, gz, cx, cz, fx, fz, na, nb, total = 0.0f, top, band;
  float sum = 0.0f, share[7];
  int k;

  wx = (scene3dSwampNoise(x * F(SCENE3D_KINDS_WARP_SCALE) +
                              F(SCENE3D_KINDS_WARP_SEED_X),
                          z * F(SCENE3D_KINDS_WARP_SCALE) +
                              F(SCENE3D_KINDS_WARP_SEED_X)) -
        0.5f) * F(SCENE3D_KINDS_WARP_AMOUNT) +
       (layer(x, z, F(SCENE3D_KINDS_WARP_FINE_SCALE),
              F(SCENE3D_KINDS_WARP_FINE_SEED_X), pixel) -
        0.5f) * F(SCENE3D_KINDS_WARP_FINE_AMOUNT);
  wz = (scene3dSwampNoise(x * F(SCENE3D_KINDS_WARP_SCALE) +
                              F(SCENE3D_KINDS_WARP_SEED_Z),
                          z * F(SCENE3D_KINDS_WARP_SCALE) +
                              F(SCENE3D_KINDS_WARP_SEED_Z)) -
        0.5f) * F(SCENE3D_KINDS_WARP_AMOUNT) +
       (layer(x, z, F(SCENE3D_KINDS_WARP_FINE_SCALE),
              F(SCENE3D_KINDS_WARP_FINE_SEED_Z), pixel) -
        0.5f) * F(SCENE3D_KINDS_WARP_FINE_AMOUNT);
  gx = x + wx - 0.5f;
  gz = z + wz - 0.5f;
  cx = floorf(gx);
  cz = floorf(gz);
  fx = gx - cx;
  fz = gz - cz;
  for (k = 0; k < 4; k++) {
    int sx = (int)cx + (k & 1), sz = (int)cz + (k >> 1);
    unsigned kind = scene3dGroundLookKind(kindNear(kinds, mx, my, sx, sz));
    float ax = (k & 1) != 0 ? fx : 1.0f - fx;
    float az = (k >> 1) != 0 ? fz : 1.0f - fz;
    if (kind == SCENE3D_LOOK_KIND_ROAD) kind = SCENE3D_LOOK_KIND_GRASS;
    if (kind >= 1u && kind <= 6u) w[kind] += ax * az;
  }
  for (k = 1; k < 7; k++) total += w[k];
  if (total <= 1e-4f) {
    /* The square's own kind, as the shader falls back to. */
    for (k = 0; k < 7; k++) w[k] = 0.0f;
    w[SCENE3D_LOOK_KIND_SWAMP] = 1.0f;
    total = 1.0f;
  }
  for (k = 0; k < 7; k++) w[k] /= total;

  na = scene3dSwampNoise(x * F(SCENE3D_KINDS_NA_SCALE) + F(SCENE3D_KINDS_NA_SEED),
                         z * F(SCENE3D_KINDS_NA_SCALE) + F(SCENE3D_KINDS_NA_SEED)) *
           F(SCENE3D_KINDS_NA_SHARE) +
       layer(x, z, F(SCENE3D_KINDS_NA_LAYER_SCALE), F(SCENE3D_KINDS_NA_LAYER_SEED),
             pixel) * F(SCENE3D_KINDS_NA_LAYER_SHARE);
  nb = scene3dSwampNoise(x * F(SCENE3D_KINDS_NB_SCALE) + F(SCENE3D_KINDS_NB_SEED),
                         z * F(SCENE3D_KINDS_NB_SCALE) + F(SCENE3D_KINDS_NB_SEED)) *
           F(SCENE3D_KINDS_NB_SHARE) +
       layer(x, z, F(SCENE3D_KINDS_NB_LAYER_SCALE), F(SCENE3D_KINDS_NB_LAYER_SEED),
             pixel) * F(SCENE3D_KINDS_NB_LAYER_SHARE);
  /* ha.yzw and hb.xyz in the shader. */
  v[0] = 0.5f;
  v[1] = na;
  v[2] = nb;
  v[3] = 1.0f - na;
  v[4] = 0.5f * (na + nb);
  v[5] = 1.0f - nb;
  v[6] = nb;
  top = -9.0f;
  for (k = 1; k < 7; k++) {
    h[k] = w[k] + kRise[k] * (v[k] - 0.5f) +
           (k == 5 ? F(SCENE3D_KINDS_FOREST_LIFT) : 0.0f);
    if (w[k] < 1e-6f) h[k] = -9.0f;
    if (h[k] > top) top = h[k];
  }
  band = F(SCENE3D_KINDS_BAND) + pixel * F(SCENE3D_KINDS_BAND_PIXEL);
  for (k = 1; k < 7; k++) {
    share[k] = clamp01((h[k] - top + band) / band);
    sum += share[k];
  }
  *edge = 1.0f - smooth(F(SCENE3D_KINDS_EDGE_FROM), F(SCENE3D_KINDS_EDGE_TO),
                        w[SCENE3D_LOOK_KIND_SWAMP]);
  return sum > 0.0f ? share[SCENE3D_LOOK_KIND_SWAMP] / sum : 0.0f;
}

/* How far a point is from the nearest crater square round it: the
 * miniature look scorches and throws earth over the ground round a crater
 * (ultraCraters), out to a little under SWAMP_CRATER_CLEAR. */
#define SWAMP_CRATER_CLEAR 0.7f
static float craterClear(const Scene3dGroundKind kinds[3][3], int mx, int my,
                         float x, float z) {
  float best = 9.0f;
  int dx, dz;
  for (dz = -1; dz <= 1; dz++) {
    for (dx = -1; dx <= 1; dx++) {
      float ox, oz, d;
      if (kinds[dz + 1][dx + 1] != SCENE3D_GROUND_CRATER) continue;
      ox = fmaxf(fmaxf((float)(mx + dx) - x, x - (float)(mx + dx + 1)), 0.0f);
      oz = fmaxf(fmaxf((float)(my + dz) - z, z - (float)(my + dz + 1)), 0.0f);
      d = sqrtf(ox * ox + oz * oz);
      if (d < best) best = d;
    }
  }
  return best;
}

/* The share of the four squares whose middles are round the point that are
 * drawn with a skin's image (groundBlend in the shader), and of those the
 * share that is swamp's: a square that lends no ground weighs nothing. */
static void imageShares(const Scene3dSwampLook *look,
                        const Scene3dGroundKind kinds[3][3], int mx, int my,
                        float x, float z, float *builtIn, float *swamp) {
  float gx = x - 0.5f, gz = z - 0.5f;
  float cx = floorf(gx), cz = floorf(gz), fx = gx - cx, fz = gz - cz;
  float total = 0.0f, plain = 0.0f, wet = 0.0f;
  int k;
  for (k = 0; k < 4; k++) {
    int sx = (int)cx + (k & 1), sz = (int)cz + (k >> 1);
    Scene3dGroundKind kind = kindNear(kinds, mx, my, sx, sz);
    int surface = scene3dGroundBlendSurface(kind);
    float weight = ((k & 1) != 0 ? fx : 1.0f - fx) *
                   ((k >> 1) != 0 ? fz : 1.0f - fz);
    if (surface < 0) continue;
    total += weight;
    if ((look->images & (1u << surface)) == 0) plain += weight;
    if (surface == SCENE3D_SURFACE_SWAMP) wet += weight;
  }
  *builtIn = total > 0.0f ? plain / total : 1.0f;
  *swamp = total > 0.0f ? wet / total : 0.0f;
}

/* How much of a swamp the built-in look makes the point (softGroundWet in
 * scene3d_ground.c, and its easing in the shader): the corners' shares of
 * swamp among the squares round them that are ground, run together, the
 * middle all swamp. */
static float builtInWet(const Scene3dGroundKind kinds[3][3], int mx, int my,
                        float x, float z) {
  static const int kCorner[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
  float corner[4], fx = x - (float)mx, fz = z - (float)my, ax, az, edge, wet;
  int c;
  for (c = 0; c < 4; c++) {
    int dx = kCorner[c][0], dz = kCorner[c][1];
    const Scene3dGroundKind share[3] = {kinds[1][1 + dx], kinds[1 + dz][1],
                                        kinds[1 + dz][1 + dx]};
    float swamp = 1.0f, count = 1.0f;
    int i;
    for (i = 0; i < 3; i++) {
      if (scene3dGroundBlendSurface(share[i]) < 0) continue;
      count += 1.0f;
      if (share[i] == SCENE3D_GROUND_SWAMP) swamp += 1.0f;
    }
    corner[c] = swamp / count;
  }
  ax = 1.0f - fabsf(2.0f * fx - 1.0f);
  az = 1.0f - fabsf(2.0f * fz - 1.0f);
  edge = corner[0] * (1.0f - fx) * (1.0f - fz) + corner[1] * fx * (1.0f - fz) +
         corner[2] * (1.0f - fx) * fz + corner[3] * fx * fz;
  wet = clamp01(edge + (1.0f - edge) * ax * az);
  return wet * wet * (3.0f - 2.0f * wet);
}

float scene3dSwampWaterAt(const Scene3dSwampLook *look,
                          const Scene3dGroundKind kinds[3][3], int mx, int my,
                          float x, float z, float pixel) {
  float builtIn, swamp;
  if (look == NULL || kinds[1][1] != SCENE3D_GROUND_SWAMP) return 0.0f;
  imageShares(look, kinds, mx, my, x, z, &builtIn, &swamp);
  if (look->images & (1u << SCENE3D_SURFACE_SWAMP)) {
    /* The skin's image is drawn in place of the view's pools: its water is
       where its mask says, as the image is laid, by the world position. */
    float u, v;
    int ix, iz;
    if (look->water == NULL || look->side <= 0 || !(look->repeat > 0.0f)) {
      return 0.0f;
    }
    u = x / look->repeat;
    v = z / look->repeat;
    u -= floorf(u);
    v -= floorf(v);
    ix = (int)(u * (float)look->side);
    iz = (int)(v * (float)look->side);
    if (ix >= look->side) ix = look->side - 1;
    if (iz >= look->side) iz = look->side - 1;
    return swamp * (float)look->water[iz * look->side + ix] / 255.0f;
  }
  {
    /* The miniature look draws its own ground only where none of the nine
       squares has a skin's image (blendSlots in scene3d_ground.c); round one
       that has, the built-in look's swamp is drawn for the share left. */
    bool anyImage = false;
    int dx, dz;
    for (dz = 0; dz < 3; dz++) {
      for (dx = 0; dx < 3; dx++) {
        int surface = scene3dGroundBlendSurface(kinds[dz][dx]);
        if (surface >= 0 && (look->images & (1u << surface)) != 0) {
          anyImage = true;
        }
      }
    }
    if (look->miniature && !anyImage) {
      float edge, share;
      if (craterClear(kinds, mx, my, x, z) < SWAMP_CRATER_CLEAR) return 0.0f;
      share = miniatureSwampShare(kinds, mx, my, x, z, pixel, &edge);
      return share * scene3dSwampPool(x, z, edge, pixel);
    }
  }
  return builtIn * builtInWet(kinds, mx, my, x, z) * scene3dSwampPuddle(x, z);
}

bool scene3dSwampWaterRound(const Scene3dSwampLook *look,
                            const Scene3dGroundKind kinds[3][3], int mx,
                            int my, float x, float z, float reach,
                            float water) {
  static const float kPixel[2] = {0.0f, SCENE3D_SWAMP_OPEN_PIXEL};
  int p, k;
  for (p = 0; p < 2; p++) {
    /* The point itself first, then round it. */
    for (k = 0; k < 9; k++) {
      float a = (float)(k - 1) * 0.78539816f;
      float r = k == 0 ? 0.0f : reach;
      float px = x + r * cosf(a), pz = z + r * sinf(a);
      int sx = (int)floorf(px), sz = (int)floorf(pz);
      /* Water that runs over into the next square is not counted: a bubble
         stays on its own square. */
      if (sx != mx || sz != my) return false;
      if (scene3dSwampWaterAt(look, kinds, mx, my, px, pz, kPixel[p]) < water) {
        return false;
      }
    }
  }
  return true;
}

bool scene3dSwampOpenWater(const Scene3dSwampLook *look,
                           const Scene3dGroundKind kinds[3][3], int mx, int my,
                           float x, float z) {
  return scene3dSwampWaterRound(look, kinds, mx, my, x, z,
                                SCENE3D_SWAMP_OPEN_REACH,
                                SCENE3D_SWAMP_OPEN_WATER);
}

/* The rings looked for, widest first, and the water each is held to: full
 * water first, then a fainter puddle. */
#define SWAMP_RINGS 4
static const float kSwampRing[SWAMP_RINGS] = {
  SCENE3D_SWAMP_OPEN_REACH, 0.06f, 0.045f, SCENE3D_SWAMP_RING_LEAST
};
static const float kSwampWater[2] = {SCENE3D_SWAMP_OPEN_WATER,
                                     SCENE3D_SWAMP_FAINT_WATER};

/* As much water as the point (x, z) can show, or more, found more quickly
 * than scene3dSwampWaterAt finds it: the view's own looks draw none where
 * both the built-in puddle and the miniature pool, at its fullest (inside the
 * swamp), are dry. A skin's mask is quick to read as it is. */
static float waterMost(const Scene3dSwampLook *look, float x, float z) {
  float pool, puddle;
  if (look->images & (1u << SCENE3D_SURFACE_SWAMP)) return 1.0f;
  pool = scene3dSwampPool(x, z, 0.0f, 0.0f);
  puddle = scene3dSwampPuddle(x, z);
  return pool > puddle ? pool : puddle;
}

/* One look over square (mx, my) on a grid of n points a side, from `from`
 * to from + span across it, for the widest ring on the fullest water: each
 * ring and water in turn, best first, the points tried in an order that
 * leaps about the square, and up to `most` of those that take it kept in
 * spots[]. Returns how many, and *tier the ring and water, as an index into
 * kSwampRing and kSwampWater. `water` holds what each point shows, worked
 * out once. */
#define SWAMP_LEAP 619 /* points on in the grid each try: neither 2 nor 5
                          goes into it, so it comes to every point once */
static int swampScan(const Scene3dSwampLook *look,
                     const Scene3dGroundKind kinds[3][3], int mx, int my,
                     int n, float from, float span, int waters, float *water,
                     float (*spots)[2], int most, int *tier) {
  const int points = n * n;
  int k, t, wet = 0, kept = 0;
  for (k = 0; k < points; k++) {
    float px = (float)mx + from + span * ((float)(k % n) + 0.5f) / (float)n;
    float pz = (float)my + from + span * ((float)(k / n) + 0.5f) / (float)n;
    /* Most of a swamp is mud: a quick look at the point, then a full one,
       sees most points off. */
    water[k] = waterMost(look, px, pz) < kSwampWater[waters - 1]
                   ? 0.0f
                   : scene3dSwampWaterAt(look, kinds, mx, my, px, pz, 0.0f);
    wet += water[k] >= kSwampWater[waters - 1];
  }
  if (wet == 0) return 0;
  for (t = 0; t < waters * SWAMP_RINGS && kept == 0; t++) {
    float least = kSwampWater[t / SWAMP_RINGS];
    int at = 0;
    for (k = 0; k < points && kept < most; k++, at = (at + SWAMP_LEAP) % points) {
      float px, pz;
      if (water[at] < least) continue;
      px = (float)mx + from + span * ((float)(at % n) + 0.5f) / (float)n;
      pz = (float)my + from + span * ((float)(at / n) + 0.5f) / (float)n;
      if (scene3dSwampWaterRound(look, kinds, mx, my, px, pz,
                                 kSwampRing[t % SWAMP_RINGS], least)) {
        spots[kept][0] = px;
        spots[kept][1] = pz;
        kept++;
        *tier = t;
      }
    }
  }
  return kept;
}

int scene3dSwampFindWater(const Scene3dSwampLook *look,
                          const Scene3dGroundKind kinds[3][3], int mx, int my,
                          float (*spots)[2], int most, float *reach) {
  float water[SCENE3D_SWAMP_SCAN_FINE * SCENE3D_SWAMP_SCAN_FINE];
  int kept, tier = 0, waters;
  if (look == NULL || kinds[1][1] != SCENE3D_GROUND_SWAMP || most <= 0) {
    return 0;
  }
  /* A skin's mask says only where its painter drew full water. */
  waters = (look->images & (1u << SCENE3D_SURFACE_SWAMP)) != 0 ? 1 : 2;
  kept = swampScan(look, kinds, mx, my, SCENE3D_SWAMP_SCAN, 0.03f, 0.94f,
                   waters, water, spots, most, &tier);
  if (kept == 0) {
    /* Water too small for the grid to have found room on, if any: once
       more, more finely, over the whole square. */
    kept = swampScan(look, kinds, mx, my, SCENE3D_SWAMP_SCAN_FINE, 0.0f, 1.0f,
                     waters, water, spots, most, &tier);
  }
  if (kept > 0) *reach = kSwampRing[tier % SWAMP_RINGS];
  return kept;
}
