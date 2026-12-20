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

/* The alien skin's two sky marks, included by alien_skin.c: twin suns for
 * the north (3d/sky_north.png) and a ringed planet for the south
 * (3d/sky_south.png). Each is a square image with alpha; the game draws it
 * upright on the sky, facing the viewer. The outer edge is left clear, as
 * the game does not draw an image's outermost few percent. */

#define SKY_N 256

static uint8_t gSky[SKY_N * SKY_N * 4];

static float skyClamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/* 1 inside `edge0`, 0 beyond `edge1`, smooth between. */
static float skyFall(float edge0, float edge1, float v) {
  float t = skyClamp01((v - edge0) / (edge1 - edge0));
  return 1.0f - t * t * (3.0f - 2.0f * t);
}

/* Lays colour (r, g, b) with cover `a` over the pixel at index i. */
static void skyOver(float *px, float r, float g, float b, float a) {
  float keep = 1.0f - a;
  px[0] = px[0] * keep + r * a;
  px[1] = px[1] * keep + g * a;
  px[2] = px[2] * keep + b * a;
  px[3] = px[3] * keep + a;
}

static void skyStore(int x, int y, const float *px) {
  uint8_t *o = &gSky[(y * SKY_N + x) * 4];
  float a = skyClamp01(px[3]);
  /* The colour was laid premultiplied; the file holds it straight. */
  for (int k = 0; k < 3; k++) {
    float c = a > 0.001f ? px[k] / a : 0.0f;
    o[k] = (uint8_t)(skyClamp01(c) * 255.0f + 0.5f);
  }
  o[3] = (uint8_t)(a * 255.0f + 0.5f);
}

static void skyWrite(const char *name) {
  char path[1100];
  snprintf(path, sizeof path, "%s/%s.png", gDir, name);
  if (!stbi_write_png(path, SKY_N, SKY_N, 4, gSky, SKY_N * 4)) {
    fprintf(stderr, "could not write %s\n", path);
    gFailures++;
    return;
  }
  printf("%-22s %dx%d sky image\n", name, SKY_N, SKY_N);
}

/* One sun: a hot white core going out to its own colour, then a halo. */
static void skySun(float *px, float u, float v, float cx, float cy, float r,
                   float cr, float cg, float cb) {
  float d = sqrtf((u - cx) * (u - cx) + (v - cy) * (v - cy)) / r;
  float halo = 0.35f * skyFall(1.0f, 1.9f, d);
  float disc = skyFall(0.92f, 1.0f, d);
  float core = skyFall(0.0f, 0.85f, d);
  skyOver(px, cr * halo, cg * halo, cb * halo, halo);
  skyOver(px, (cr + (1.0f - cr) * core) * disc, (cg + (1.0f - cg) * core) * disc,
          (cb + (1.0f - cb) * core) * disc, disc);
}

static void makeSky(void) {
  /* North: a large pale teal sun with a small magenta companion low to its
     right. */
  for (int y = 0; y < SKY_N; y++) {
    for (int x = 0; x < SKY_N; x++) {
      float u = ((float)x + 0.5f) / SKY_N * 2.0f - 1.0f;
      float v = ((float)y + 0.5f) / SKY_N * 2.0f - 1.0f;
      float px[4] = {0, 0, 0, 0};
      skySun(px, u, v, -0.14f, -0.06f, 0.40f, 0.62f, 1.0f, 0.90f);
      skySun(px, u, v, 0.50f, 0.30f, 0.17f, 1.0f, 0.45f, 0.85f);
      skyStore(x, y, px);
    }
  }
  skyWrite("sky_north");

  /* South: a violet planet lit from the upper left, with a pale green ring
     tipped across it: the ring's far half behind the planet, its near half
     in front. */
  for (int y = 0; y < SKY_N; y++) {
    for (int x = 0; x < SKY_N; x++) {
      float u = ((float)x + 0.5f) / SKY_N * 2.0f - 1.0f;
      float v = ((float)y + 0.5f) / SKY_N * 2.0f - 1.0f;
      float px[4] = {0, 0, 0, 0};
      const float pr = 0.46f;
      const float tip = -0.32f; /* the ring's lean, radians */
      float cs = cosf(tip), sn = sinf(tip);
      float ru = u * cs + v * sn;
      float rv = (-u * sn + v * cs) / 0.26f; /* the ring seen nearly edge on */
      float rd = sqrtf(ru * ru + rv * rv);
      float ring = skyFall(0.86f, 0.90f, rd) * (1.0f - skyFall(0.62f, 0.66f, rd));
      float d = sqrtf(u * u + v * v) / pr;
      float disc = skyFall(0.96f, 1.0f, d);
      float ringA = ring * 0.85f;
      bool nearHalf = rv > 0.0f;

      if (!nearHalf) skyOver(px, 0.74f * ringA, 0.96f * ringA, 0.80f * ringA, ringA);
      if (disc > 0.0f) {
        /* A ball's shading: brightest towards the upper left. */
        float z = sqrtf(skyClamp01(1.0f - d * d));
        float lit = skyClamp01((-u * 0.55f - v * 0.60f) / pr * 0.75f + z * 0.55f);
        float band = 0.5f + 0.5f * sinf((v * cs - u * sn) * 26.0f);
        float sh = 0.22f + 0.78f * lit;
        float r = (0.56f + 0.10f * band) * sh;
        float g = (0.34f + 0.06f * band) * sh;
        float b = (0.78f + 0.08f * band) * sh;
        skyOver(px, r * disc, g * disc, b * disc, disc);
      }
      if (nearHalf) skyOver(px, 0.74f * ringA, 0.96f * ringA, 0.80f * ringA, ringA);
      skyStore(x, y, px);
    }
  }
  skyWrite("sky_south");
}
