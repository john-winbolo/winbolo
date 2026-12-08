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

/* alien_waterbirds.c, included by alien_skin.c: the gull
 * and the duck of the alien world, gull.glb, duck.glb and duck_sitting.glb,
 * beside the flyer that is its forest bird (buildFlyer). The game draws
 * gulls and ducks in a skin only where the skin gives these files.
 *
 * The same family as the flyer: pale ceramic and lilac bodies, glowing eyes
 * and wing edges, wings named wing (wing_glow where they glow) so the game
 * beats them. Each reads at a glance as what it stands for:
 *   - the sky skate (gull.glb): a long slim pale body with a needle nose,
 *     two trailing tail streamers, and very long, narrow, swept wings with a
 *     faint cyan edge, about half as wide again as the flyer: something that
 *     wheels and glides high over the sea;
 *   - the float pod (duck.glb, duck_sitting.glb): a plump dusky-lilac pod
 *     with a rounded head a shade darker and two small dim teal eyes; on the
 *     water a low shell with its two wing cases folded along its back, the
 *     head up on a short neck stalk, waterline at y = 0; flying, short
 *     rounded wings that beat fast. Its colours are kept to the one lilac
 *     and the faint eyes, with no loud second colour.
 * All fly north (-z), centred on the origin, wings level. */

/* The sky skate's wing: from WS_ROOT out WS_SPAN past it, swept back. */
#define WS_ROOT 0.020f
#define WS_SPAN 0.265f
static float wsLead(float t) { return -0.030f + 0.060f * t; }
static float wsTrail(float t) { return 0.026f + 0.012f * t; }
typedef struct SkateWing {
  float side; /* +1 east, -1 west */
  int part;   /* 0 top, 1 underside, 2 and 3 the glowing edge's top and
                 underside */
} SkateWing;
static void skateWingSurf(void *ctx, float u, float t, float p[3], float n[3],
                          float uv[2]) {
  const SkateWing *w = ctx;
  float h = 0.004f * (1.0f - 0.75f * t);
  float up = w->part == 0 || w->part == 2 ? 1.0f : -1.0f;
  (void)uv;
  p[0] = w->side * (WS_ROOT + WS_SPAN * t);
  if (w->part < 2) {
    p[2] = mixf(wsLead(t), wsTrail(t), u);
    p[1] = up * ((w->part == 0 ? h : 0.5f * h) * sinf(PI * u) + 0.001f);
  } else {
    /* A thin strip along the trailing edge. */
    p[2] = wsTrail(t) - 0.002f + 0.008f * u * (1.0f - 0.5f * t);
    p[1] = up * 0.0011f;
  }
  n[0] = 0;
  n[1] = up;
  n[2] = 0;
}

static bool buildSkate(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  uint32_t first;
  /* The body, long and slim, and its needle nose. */
  col(226, 228, 242);
  sphere(0, 0, -0.008f, 0.020f, 0.015f, 0.070f, 10, 6);
  col(206, 204, 230);
  {
    float a[3] = {0, 0.002f, -0.070f}, b[3] = {0, 0.0f, -0.108f};
    tube(a, b, 0.008f, 0.0015f, 6, 0, 0);
  }
  /* Two tail streamers. */
  col(188, 184, 222);
  for (int k = 0; k < 2; k++) {
    float s = k == 0 ? 1.0f : -1.0f;
    float a[3] = {s * 0.004f, 0.001f, 0.055f}, b[3] = {s * 0.018f, 0.004f, 0.124f};
    tube(a, b, 0.0035f, 0.001f, 5, 0, 0);
  }
  /* Its eye: one faint cyan glow on the nose. */
  first = M->vertCount;
  col(120, 226, 236);
  sphere(0, 0.010f, -0.068f, 0.006f, 0.005f, 0.008f, 6, 4);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* The wings, and their faint cyan trailing edge. */
  for (int k = 0; k < 2; k++) {
    float side = k == 0 ? 1.0f : -1.0f;
    first = M->vertCount;
    col(220, 222, 240);
    for (int part = 0; part < 2; part++) {
      SkateWing w = {side, part};
      grid(3, 8, skateWingSurf, &w);
    }
    setMat(first, SCENE3D_MATERIAL_WING, SCENE3D_MATERIAL_PLAIN);
    first = M->vertCount;
    col(110, 200, 214);
    for (int part = 2; part < 4; part++) {
      SkateWing w = {side, part};
      grid(1, 8, skateWingSurf, &w);
    }
    setMat(first, SCENE3D_MATERIAL_WING, SCENE3D_MATERIAL_GLOW);
  }
  return true;
}

/* The float pod's colours: its shell, its head a shade darker, its wings
 * and wing cases a shade lighter, and its dim eyes. */
static void podShell(void) { col(150, 140, 170); }
static void podHead(void) { col(130, 122, 150); }
static void podWing(void) { col(162, 154, 182); }
static void podEyes(float x, float y, float z) {
  uint32_t first = M->vertCount;
  col(96, 176, 164);
  sphere(x, y, z, 0.0035f, 0.0035f, 0.0035f, 6, 3);
  sphere(-x, y, z, 0.0035f, 0.0035f, 0.0035f, 6, 3);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
}

/* Its short rounded wing, from PW_ROOT out PW_SPAN past it. */
#define PW_ROOT 0.022f
#define PW_SPAN 0.092f
typedef struct PodWing {
  float side;
  int part; /* 0 top, 1 underside */
} PodWing;
static void podWingSurf(void *ctx, float u, float t, float p[3], float n[3],
                        float uv[2]) {
  const PodWing *w = ctx;
  float up = w->part == 0 ? 1.0f : -1.0f;
  /* Rounded: the chord narrows towards the tip as a quarter ellipse. */
  float chord = 0.050f * sqrtf(1.0f - 0.85f * t * t);
  float mid = -0.004f + 0.010f * t;
  (void)uv;
  p[0] = w->side * (PW_ROOT + PW_SPAN * t);
  p[2] = mid + (u - 0.5f) * chord;
  p[1] = up * ((w->part == 0 ? 0.005f : 0.0025f) * sinf(PI * u) * (1.0f - 0.6f * t) +
               0.001f);
  n[0] = 0;
  n[1] = up;
  n[2] = 0;
}

static bool buildPodFlying(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  uint32_t first;
  podShell();
  sphere(0, 0, 0.004f, 0.026f, 0.020f, 0.056f, 10, 6);
  podHead();
  sphere(0, 0.004f, -0.064f, 0.015f, 0.013f, 0.018f, 8, 5);
  podEyes(0.009f, 0.010f, -0.074f);
  for (int k = 0; k < 2; k++) {
    float side = k == 0 ? 1.0f : -1.0f;
    first = M->vertCount;
    podWing();
    for (int part = 0; part < 2; part++) {
      PodWing w = {side, part};
      grid(3, 6, podWingSurf, &w);
    }
    setMat(first, SCENE3D_MATERIAL_WING, SCENE3D_MATERIAL_PLAIN);
  }
  return true;
}

/* On the water: y = 0 the waterline. A low shell riding in it, its two wing
 * cases folded along its back, the head up on a short neck stalk. Nothing on
 * it is named wing: the game does not beat a sitting duck. */
static bool buildPodSitting(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  podShell();
  sphere(0, 0.004f, 0.004f, 0.026f, 0.020f, 0.050f, 10, 6);
  podWing();
  for (int k = 0; k < 2; k++) {
    float s = k == 0 ? 1.0f : -1.0f;
    sphere(s * 0.011f, 0.019f, 0.012f, 0.012f, 0.0055f, 0.036f, 8, 4);
  }
  podHead();
  {
    float a[3] = {0, 0.014f, -0.034f}, b[3] = {0, 0.040f, -0.050f};
    tube(a, b, 0.008f, 0.006f, 6, 0, 0);
  }
  sphere(0, 0.046f, -0.058f, 0.013f, 0.011f, 0.015f, 8, 5);
  podEyes(0.008f, 0.050f, -0.067f);
  return true;
}

/* Writes the three files; called last, so nothing before them changes. */
static void writeWaterBirds(void) {
  writeModel("gull", SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST, buildSkate, NULL, NULL, 0, 0);
  writeModel("duck", SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST, buildPodFlying, NULL, NULL, 0, 0);
  writeModel("duck_sitting", SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING, buildPodSitting, NULL, NULL, 0, 0);
}
