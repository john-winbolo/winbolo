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
 *Name:          Scene3D swell
 *Filename:      scene3d_swell.c
 *Purpose:
 *  A boat riding the water's swell at ultra quality
 *  (scene3d_swell.h).
 *********************************************************/

#include "scene3d_swell.h"

#include <math.h>
#include <stdint.h>

#include "scene3d_models.h"
#include "scene3d_types.h"

/* hash21 in scene3d.frag.hlsl: 0..1 from a whole-numbered corner, by the
 * same unsigned arithmetic. */
static float swellHash(float x, float y) {
  uint32_t qx = (uint32_t)(int32_t)floorf(x) * 1597334673u;
  uint32_t qy = (uint32_t)(int32_t)floorf(y) * 3812015801u;
  uint32_t n = (qx ^ qy) * 1597334673u;
  return (float)(n >> 8) * (1.0f / 16777216.0f);
}

/* noiseSlope in scene3d.frag.hlsl: smooth noise and how it changes along x
 * and along y. */
static void swellNoise(float px, float py, float out[3]) {
  float ix = floorf(px), iy = floorf(py);
  float fx = px - ix, fy = py - iy;
  float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy);
  float dux = 6.0f * fx * (1.0f - fx), duy = 6.0f * fy * (1.0f - fy);
  float a = swellHash(ix, iy);
  float b = swellHash(ix + 1.0f, iy);
  float c = swellHash(ix, iy + 1.0f);
  float d = swellHash(ix + 1.0f, iy + 1.0f);
  float k = a - b - c + d;
  out[0] = a + (b - a) * ux + (c - a) * uy + k * ux * uy;
  out[1] = dux * (b - a + k * uy);
  out[2] = duy * (c - a + k * ux);
}

/* One of waterSlope's layers: noise f lumps to a square, turned by
 * (turnX, turnY) and drifting by (driftX, driftY) lumps a second, its slope
 * weighed by weight. Its height is the noise less a half over f, so that
 * the slope is how that height changes. Adds both to out. */
static void swellLayer(float x, float z, float time, float f, float turnX,
                       float turnY, float driftX, float driftY, float weight,
                       float out[3]) {
  float qx = x * turnX - z * turnY, qy = x * turnY + z * turnX;
  float n[3];
  swellNoise(qx * f + driftX * time, qy * f + driftY * time, n);
  out[0] += weight / f * (n[0] - 0.5f);
  out[1] += (n[1] * turnX + n[2] * turnY) * weight;
  out[2] += (-n[1] * turnY + n[2] * turnX) * weight;
}

void scene3dSwellAt(float x, float z, float time, float open, float sea,
                    float out[3]) {
  /* waterSlope's evening out for a river, on water deep enough that the
   * shallows' calm does not reach it. */
  float calm = 0.65f + 0.35f * sea;
  out[0] = out[1] = out[2] = 0.0f;
  swellLayer(x, z, time, 0.31f, 0.80f, 0.60f, 0.12f, 0.20f, 0.075f * open,
             out);
  swellLayer(x, z, time, 0.83f, -0.47f, 0.88f, -0.28f, 0.22f,
             0.070f * (0.30f + 0.70f * open), out);
  out[0] *= calm;
  out[1] *= calm;
  out[2] *= calm;
}

void scene3dSwellTilt(float x, float z, float time, float open, float sea,
                      float out[3]) {
  float s[3], lift, lean2;
  scene3dSwellAt(x, z, time, open, sea, s);
  /* Each held under its limit smoothly: small motion passes as it is, and
   * the most is only ever approached. */
  lift = s[0] * SCENE3D_SWELL_HEAVE_SHARE / SCENE3D_SWELL_HEAVE_MOST;
  out[0] = SCENE3D_SWELL_HEAVE_MOST * lift / sqrtf(1.0f + lift * lift);
  lean2 = (s[1] * s[1] + s[2] * s[2]) /
          (SCENE3D_SWELL_TILT_MOST * SCENE3D_SWELL_TILT_MOST);
  out[1] = s[1] / sqrtf(1.0f + lean2);
  out[2] = s[2] / sqrtf(1.0f + lean2);
}

void scene3dSwellPose(float x, float z, float time, float heading, float open,
                      float sea, float pose[3]) {
  float t[3];
  float c = cosf(heading), s = sinf(heading);
  scene3dSwellTilt(x, z, time, open, sea, t);
  pose[0] = t[0];
  /* Forward is (sin, -cos) and right (cos, sin) on the map: water rising
   * ahead lifts the nose, and water rising to the right lifts that side. */
  pose[1] = atanf(t[1] * s - t[2] * c);
  pose[2] = -atanf(t[1] * c + t[2] * s);
}

float scene3dSwellSeaOf(int deep, int boat, int seaBeside, int waterBeside) {
  if (deep) return 1.0f;
  if (!boat || waterBeside <= 0) return 0.0f;
  return (float)seaBeside / (float)waterBeside;
}

/* smoothstep in the shaders. */
static float swellStep(float from, float to, float v) {
  float t = (v - from) / (to - from);
  t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
  return t * t * (3.0f - 2.0f * t);
}

float scene3dSwellOpenOf(float sea, float shore, float depth) {
  /* The water at ultra quality in scene3d.frag.hlsl: open water is
   * sea * openWater there, from how far the shallows reach out (further
   * over the sea) where the water is told how far land is, and from how
   * deep it is where it is not. */
  float offShore, reach;
  if (shore < 0.0f) return sea * swellStep(0.10f, 0.24f, depth);
  reach = 1.4f + (3.4f - 1.4f) * sea;
  offShore = shore / reach;
  offShore = offShore > 1.0f ? 1.0f : offShore;
  return sea * swellStep(0.25f, 0.9f, offShore);
}

/* A share 0..1 to the nearest SCENE3D_SWELL_SHARE_STEPS-th, as a step. */
static int swellShareStep(float share) {
  int step = (int)floorf(share * (float)SCENE3D_SWELL_SHARE_STEPS + 0.5f);
  return step < 0 ? 0 : step > SCENE3D_SWELL_SHARE_STEPS
                             ? SCENE3D_SWELL_SHARE_STEPS : step;
}

float scene3dSwellMark(float tag0, float x, float z, int mx, int my,
                       float open, float sea) {
  int dx = mx - (int)floorf(x), dz = my - (int)floorf(z);
  int code;
  float material = floorf(tag0 + 0.5f);
  if (dx < -1 || dx > 1 || dz < -1 || dz > 1 || tag0 != material) {
    return tag0;
  }
  /* Materials whose number is compared as it is, or that the vertex
   * shader places by a point of their own. */
  if (material >= 0.0f) {
    float named = SCENE3D_VERTEX_MATERIAL(material);
    if (named == SCENE3D_MATERIAL_GROUND || named == SCENE3D_MATERIAL_SWAMP ||
        named == SCENE3D_MATERIAL_LEAVES ||
        (named >= SCENE3D_MATERIAL_BOW_WAVE &&
         named <= SCENE3D_MATERIAL_TUFT) ||
        named >= SCENE3D_MATERIAL_FOAM) {
      return tag0;
    }
  }
  code = (swellShareStep(sea) * (SCENE3D_SWELL_SHARE_STEPS + 1) +
          swellShareStep(open)) * 9 +
         (dx + 1) * 3 + (dz + 1);
  return tag0 + (float)(code + 1) / SCENE3D_SWELL_MARK_STEPS;
}

int scene3dSwellMarked(float tag0, float x, float z, int *mx, int *my,
                       float *open, float *sea) {
  const int shares = SCENE3D_SWELL_SHARE_STEPS + 1;
  float part = tag0 - floorf(tag0 + 0.5f);
  int code = (int)floorf(part * SCENE3D_SWELL_MARK_STEPS + 0.5f) - 1;
  int place, water;
  if (code < 0 || code >= shares * shares * 9) return 0;
  place = code % 9;
  water = code / 9;
  *mx = (int)floorf(x) + place / 3 - 1;
  *my = (int)floorf(z) + place % 3 - 1;
  *open = (float)(water % shares) / (float)SCENE3D_SWELL_SHARE_STEPS;
  *sea = (float)(water / shares) / (float)SCENE3D_SWELL_SHARE_STEPS;
  return 1;
}
