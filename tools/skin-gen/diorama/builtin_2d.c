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

/* builtin_2d.c: writes "Diorama", a 2D-only WinBolo skin whose map sprites
 * are the 3D view's built-in look seen from straight above, so the classic
 * view and the 3D view show the same world.
 *
 *   builtin_2d <skin folder> [--pills=A|B|AB|0] [--facing=1|0] [--look=1|0]
 *
 * (README.md says what the options do; the skin in use is --pills=AB.)
 * --look=1 (the default) draws the map for reading at a glance rather than
 * as the 3D view's colours: near-black roads and paving only a little
 * lighter, dark rubble, every wall square the same roof with a dark edge,
 * half walls as broken stumps of wall, woods as a canopy that runs on from
 * square to square, and a wide gun on the tanks; --look=0 keeps the 3D view's colours for them all. The 3D view is not
 * changed by any of it.
 * writes every map sprite the 2D view draws (not the interface art) at its
 * native size and at @2x, @3x and @4x, and skin.ini with [Skin] and
 * [MapPalette], and a [Scene3d] section that only darkens the deep sea.
 * The 3d/ folder has one model, base.glb: the built-in base with a square
 * pad in place of its round one. The 3D view otherwise keeps its built-in
 * look with this skin active, but for the gulls and ducks, which a skin with
 * 3D parts has only if it gives their models.
 *
 * Things that stand on the map (tanks, pillboxes, bases, boats, the mine,
 * the builder, shells, explosions, trees, rubble) are the game's own
 * built-in meshes from libscene3d.a (scene3dModel*), drawn from straight
 * above by the small rasteriser below at 24 canvas pixels to one sprite
 * pixel and averaged down. They are lit as the game's 3D view lights them
 * (scene3d_view.c viewFrameLight: the sun in the south west, ambient 0.5 and
 * sun 0.6), shaded by the fragment shader's rules (scene3d.frag.hlsl), cast
 * shadows to the north east at the view's strength (0.75), and the finishing
 * pass's fold above 0.72 (scene3d_final.frag.hlsl) is applied last.
 *
 * The ground is drawn by rule from the ground builder's own colours
 * (scene3dGroundColoursBuiltIn) and sizes (scene3d_ground.c: road verge
 * 0.18, centre line, kerb 0.07, bridge deck and rails, wall caps, roof
 * parapet 0.12), with the shader's surface patterns (mottle, tufts, swamp
 * mud and reeds, paving slabs, asphalt grain, see-through water over its bed,
 * foam) reproduced in C on noise that repeats every map square, so each
 * piece meets its neighbours. Each edge or join piece is the neighbours it
 * stands for, read back from the game's own screencalc.c (linked in).
 *
 * Canvas space: u right (east), v down (south), 0..1 across one map square.
 * A model's x is east and its z south, so north (-z) is up. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "global.h"
#include "screencalc.h"
#include "scene3d_gltf.h"
#include "scene3d_mesh.h"
#include "scene3d_models.h"
#include "scene3d_ground.h"
#include "scene3d_types.h"
#include "stb_image_write.h"
#include "tilemap.h"

/* Also builds on Windows with MSVC (WINBOLO_BUILD_SKINS): the Windows
 * headers define far and near as empty macros, and the one-argument _mkdir
 * stands in for POSIX mkdir. */
#ifdef _WIN32
#undef far
#undef near
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#define PI 3.14159265358979f
#define DEG (PI / 180.0f)
#define K2 24            /* canvas pixels to one sprite pixel */
#define TS (16 * K2)     /* the canvas of a 16 x 16 sprite: one map square */

static int gFailures;
static char gOut[1024];
static int gWrote;

/* ------------------------------------------------------------------ */
/* Numbers and noise                                                   */
/* ------------------------------------------------------------------ */

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float mixf(float a, float b, float t) { return a + (b - a) * t; }
static float smooth01(float e0, float e1, float x) {
  float t = clampf((x - e0) / (e1 - e0), 0, 1);
  return t * t * (3 - 2 * t);
}

static uint32_t hashu(int x, int y, int s) {
  uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)s * 2246822519u;
  n = (n ^ (n >> 13)) * 1274126177u;
  return n ^ (n >> 16);
}
static float hashf(int x, int y, int s) { return (float)(hashu(x, y, s) & 0xFFFF) / 65535.0f; }

/* Value noise that repeats every `period` cells, smoothed as the shader's
 * valueNoise is. */
static float pnoise(float x, float y, int period, int seed) {
  int ix = (int)floorf(x), iy = (int)floorf(y);
  float fx = x - ix, fy = y - iy;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  int x0 = ((ix % period) + period) % period, y0 = ((iy % period) + period) % period;
  int x1 = (x0 + 1) % period, y1 = (y0 + 1) % period;
  float a = hashf(x0, y0, seed), b = hashf(x1, y0, seed);
  float c = hashf(x0, y1, seed), d = hashf(x1, y1, seed);
  return mixf(mixf(a, b, fx), mixf(c, d, fx), fy);
}

/* The shader's noise at `cells` lumps to a square, made to repeat every
 * square: the shader's own frequencies (1.9, 4.3, 11 ...) rounded to whole
 * numbers. */
static float sqn(float u, float v, int cells, int seed) { return pnoise(u * cells, v * cells, cells, seed); }

/* The ground builder's own hash (scene3d_ground.c hashSquare / hashUnit), so
 * a square's rubble and broken stumps are the ones the 3D view puts on that
 * square. */
static uint32_t hashSquare(int mx, int my, uint32_t salt) {
  uint32_t h = (uint32_t)mx * 0x9E3779B1u;
  h ^= (uint32_t)my * 0x85EBCA77u;
  h ^= salt * 0xC2B2AE3Du;
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 12;
  h *= 0x297A2D39u;
  h ^= h >> 15;
  return h;
}
static float hashUnit(uint32_t h) { return (float)(h & 0xFFFFu) / 65535.0f; }

/* ------------------------------------------------------------------ */
/* Colours and light                                                   */
/* ------------------------------------------------------------------ */

typedef struct Rgb { float r, g, b; } Rgb;
static Rgb rgb(float r, float g, float b) { Rgb c = {r, g, b}; return c; }
static Rgb rgbMix(Rgb a, Rgb b, float t) { return rgb(mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)); }
static Rgb rgbScale(Rgb a, float k) { return rgb(a.r * k, a.g * k, a.b * k); }
static Rgb rgbMul(Rgb a, Rgb b) { return rgb(a.r * b.r, a.g * b.g, a.b * b.b); }
static Rgb rgbOf(const uint8_t c[3]) { return rgb(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f); }
static Rgb rgbSat(Rgb a) { return rgb(clampf(a.r, 0, 1), clampf(a.g, 0, 1), clampf(a.b, 0, 1)); }

static Scene3dGroundColours G;  /* the built-in ground colours */

/* The sides as the game's 3D view colours them: an ally green and an enemy
 * red (scene3d_entities.c kScene3dColourAlly/Enemy, and the ground's own
 * kFriendly/kHostile for pillboxes and bases), the player's own tank the
 * pale colour scene3d_view.c gives it when no team colours are set, a base
 * nobody holds yellow, and the builder plain. */
static const uint8_t kSideSelf[4] = {226, 222, 204, 255};
static const uint8_t kSideGood[4] = {40, 184, 96, 255};
static const uint8_t kSideEvil[4] = {214, 50, 40, 255};
static const uint8_t kSideNeutral[4] = {236, 200, 56, 255};
static const uint8_t kBuilderPlain[4] = {214, 206, 186, 255};

/* The game's light (scene3d_view.c viewFrameLight): it travels east, down
 * and north, so the sun is in the south west; ambient 0.5 and sun 0.6, and
 * shadows take 0.75 of the sun (VIEW_SHADOW_STRENGTH). */
static float gToSun[3];
static const float kAmbient = 0.50f, kSun = 0.60f, kShadow = 0.75f;
/* Where a shadow falls, per unit of height, in squares east and north. */
static float gShadowEast, gShadowNorth;

/* The shader's light: ambient times a sky term plus the sun's share.
 * *sunPart is the share of it that the sun gives, which a shadow takes 0.75
 * of. */
static float lightOf(const float n[3], float *sunPart) {
  float f = n[0] * gToSun[0] + n[1] * gToSun[1] + n[2] * gToSun[2];
  if (f < 0) f = 0;
  float sky = 0.86f + 0.14f * n[1] + 0.05f * (0.6f * n[0] - 0.8f * n[2]);
  float a = kAmbient * sky, s = kSun * f;
  if (sunPart) *sunPart = (a + s) > 0 ? s / (a + s) : 0;
  return a + s;
}

static float gFlatLight, gFlatSun; /* a level face: its light and the sun's share */

/* The finishing pass: up to 0.72 a colour is left as drawn, and above it the
 * rest of the way to white is approached and never passed. */
static float knee(float c) {
  const float k = 0.72f;
  if (c <= k) return c;
  return k + (1 - k) * (1 - expf(-(c - k) / (1 - k)));
}

/* How much of a square one screen pixel covers in the 3D view the patterns
 * are matched to: about 56 pixels to a square, between the 2D view's @3x and
 * @4x. Patterns finer than a pixel there fade to their average, as the
 * shader's do. */
#define PIX (1.0f / 56.0f)

/* ------------------------------------------------------------------ */
/* The shader's surface patterns, repeating every square               */
/* ------------------------------------------------------------------ */

/* Ground: a soft mottle and a finer grain, and close to, tufts on grass
 * (scene3d.frag.hlsl, ground and swamp). */
static Rgb groundPattern(Rgb c, float u, float v) {
  float broad = sqn(u, v, 2, 11);
  float fine = mixf(0.5f, sqn(u, v, 11, 13), clampf(1 - PIX * 14, 0, 1));
  Rgb o = rgbScale(c, 0.90f + 0.13f * broad + 0.09f * fine);
  float closeBy = clampf(1 - PIX * 45, 0, 1);
  if (closeBy > 0 && o.g > o.r * 1.15f && o.g > o.b * 1.25f) {
    float gx = u * 7, gy = v * 7;
    int cx = (int)floorf(gx), cy = (int)floorf(gy);
    int wx = ((cx % 7) + 7) % 7, wy = ((cy % 7) + 7) % 7;
    float pick = hashf(wx, wy, 17);
    float ax = hashf(wx, wy, 19) * 0.6f + 0.2f, ay = hashf(wx, wy, 23) * 0.6f + 0.2f;
    float fx = gx - cx - ax, fy = (gy - cy - ay) * 1.8f;
    float tuft = 1 - smooth01(0.06f, 0.17f, hypotf(fx, fy));
    float tone = pick > 0.65f ? 1.17f : 0.82f;
    if (pick >= 0.30f) o = rgbScale(o, mixf(1, tone, tuft * closeBy));
  }
  return o;
}

/* Swamp: dark mud with a dull purple cast, tussocks of reed and small dull
 * puddles the colour of the mud (the shader's swamp, wet all through). */
static Rgb swampPattern(Rgb bare, float u, float v) {
  float lie = sqn(u, v, 2, 31) * 0.7f + sqn(u, v, 4, 37) * 0.3f;
  float pool = smooth01(0.735f, 0.765f, lie);
  float mudFine = mixf(0.5f, sqn(u, v, 11, 41), clampf(1 - PIX * 14, 0, 1));
  float mudBroad = sqn(u, v, 2, 43);
  float bright = 0.30f * bare.r + 0.50f * bare.g + 0.20f * bare.b;
  Rgb muddy = rgbMix(bare, rgbScale(rgb(1.12f, 0.76f, 1.16f), bright), 0.75f);
  Rgb mud = rgbScale(muddy, 0.80f + 0.20f * mudFine + 0.16f * mudBroad);
  float gx = u * 4, gy = v * 4;
  int cx = (int)floorf(gx), cy = (int)floorf(gy);
  int wx = ((cx % 4) + 4) % 4, wy = ((cy % 4) + 4) % 4;
  float pick = hashf(wx, wy, 71);
  float ax = hashf(wx, wy, 5) * 0.5f + 0.25f, ay = hashf(wx, wy, 23) * 0.5f + 0.25f;
  float clump = 1 - smooth01(0.13f, 0.26f, hypotf(gx - cx - ax, gy - cy - ay));
  if (pick < 0.30f) clump = 0;
  float sharp = clampf(1 - PIX * 9, 0, 1);
  Rgb reed = rgbScale(rgbMul(bare, rgb(0.66f, 1.06f, 0.50f)), 0.85f + 0.3f * pick);
  mud = rgbMix(mud, reed, mixf(0.16f, clump, sharp) * (1 - pool));
  float ripple = sqn(u, v, 5, 47);
  Rgb puddle = rgbScale(rgbMul(muddy, rgb(0.50f, 0.60f, 0.62f)), 0.9f + 0.2f * ripple);
  float rim = smooth01(0.68f, 0.735f, lie) * (1 - pool);
  return rgbMix(rgbScale(mud, 1 - 0.18f * rim), puddle, pool);
}

/* Masonry seen from above (asphalt, a roof, a wall's cap): a fine grain. */
static Rgb masonryTop(Rgb c, float u, float v, int seed) {
  float fine = sqn(u, v, 9, seed);
  return rgbScale(c, 0.94f + 0.10f * mixf(0.5f, fine, clampf(1 - PIX * 12, 0, 1)));
}

/* Masonry on an upright face: courses of bricks, every other course half a
 * brick along. `along` runs along the face and `up` up it, in squares. */
static float brickOf(float along, float up) {
  float bx = along * 5, by = up * 10;
  bx += 0.5f * fmodf(floorf(by) + 64, 2);
  float cx = floorf(bx), cy = floorf(by);
  float wx = bx - cx, wy = by - cy;
  float ex = fminf(wx, 1 - wx), ey = fminf(wy, 1 - wy);
  float sx = smooth01(0.045f - 0.02f, 0.045f + 0.02f, ex), sy = smooth01(0.085f - 0.03f, 0.085f + 0.03f, ey);
  float face = 0.93f + 0.14f * hashf((int)cx & 1023, (int)cy & 1023, 61);
  return mixf(0.70f, face, sx * sy);
}

/* Paving: two rows of slabs to a square, every other row half a slab along,
 * each a little paler or darker, with a dark joint. */
static Rgb pavingPattern(Rgb c, float u, float v) {
  float sx = u * 2, sy = v * 2;
  sx += 0.5f * fmodf(floorf(sy) + 64, 2);
  float cx = floorf(sx), cy = floorf(sy);
  float wx = sx - cx, wy = sy - cy;
  float ex = fminf(wx, 1 - wx), ey = fminf(wy, 1 - wy);
  float w = 2.0f / TS * 2;
  float solid = smooth01(0.03f - w, 0.03f + w, ex) * smooth01(0.03f - w, 0.03f + w, ey);
  int ix = ((int)cx % 2 + 2) % 2, iy = ((int)cy % 2 + 2) % 2;
  float tone = 0.95f + 0.10f * hashf(ix + ((int)floorf(sy) & 1) * 7, iy, 67);
  float pattern = mixf(0.76f, tone, solid);
  float show = clampf(1 - PIX * 2 * 2.2f, 0, 1);
  float fine = sqn(u, v, 9, 69);
  return rgbScale(c, mixf(0.972f, pattern, show) * (0.97f + 0.06f * mixf(0.5f, fine, clampf(1 - PIX * 12, 0, 1))));
}

/* The middle of a forest, its crowns: leaves in clumps. */
static Rgb canopyPattern(Rgb c, float u, float v) {
  float clump = sqn(u, v, 2, 73);
  float leaf = mixf(0.5f, sqn(u, v, 5, 79), clampf(1 - PIX * 7, 0, 1));
  return rgbScale(c, 0.80f + 0.40f * (clump * 0.6f + leaf * 0.4f));
}

/* See-through water over its bed (the shader's water, from straight above):
 * `col` the water's colour, `depth` how deep it is in squares, `bed` the
 * bed's colour already lit. Shallow water is pale and clear, deep water
 * keeps its colour, foam lies where it is nearly nothing deep. Returns the
 * colour lit. */
static Rgb waterOver(Rgb col, float depth, Rgb bed, float u, float v) {
  float slow = sqn(u, v, 4, 83);
  float fineness = clampf(1 - PIX * 6, 0, 1);
  float quick = mixf(0.5f, sqn(u, v, 9, 89), fineness);
  float ripple = slow * 0.6f + quick * 0.4f;
  float glint = smooth01(0.72f, 0.80f, ripple) * clampf(1 - PIX * 4, 0, 1);
  float deep = clampf(depth / 0.36f, 0, 1);
  Rgb pale = rgbSat(rgbMul(col, rgb(1.75f, 1.42f, 1.12f)));
  Rgb c = rgbMix(pale, col, deep);
  c = rgbScale(c, 0.90f + 0.20f * ripple);
  c = rgb(c.r + 0.07f * glint * deep, c.g + 0.07f * glint * deep, c.b + 0.07f * glint * deep);
  float wash = sqn(u, v, 3, 97);
  float reach = 0.035f + 0.045f * wash;
  float foam = (1 - smooth01(reach * 0.5f, reach, depth)) * (0.55f + 0.45f * sqn(u, v, 13, 101));
  float bright = 0.3f * col.r + 0.5f * col.g + 0.2f * col.b;
  float white = clampf(0.45f + 1.1f * bright, 0, 1);
  c = rgbMix(c, rgb(white, white, white), foam * 0.85f);
  float a = fmaxf(mixf(0.34f, 0.93f, sqrtf(deep)), foam * 0.9f);
  c = rgbScale(c, gFlatLight);
  return rgbMix(bed, c, a);
}

/* ------------------------------------------------------------------ */
/* Canvas                                                              */
/* ------------------------------------------------------------------ */

/* Premultiplied RGBA before the finishing fold, the height of what was drawn
 * there, and the share of its light the sun gives (what a shadow takes 0.75
 * of). */
typedef struct Canvas { int w, h; float *p; float *z; float *sun; } Canvas;

#define NO_Z (-1e30f)

static Canvas cvNew(int w, int h) {
  Canvas c;
  c.w = w;
  c.h = h;
  c.p = calloc((size_t)w * h * 4, sizeof(float));
  c.z = malloc((size_t)w * h * sizeof(float));
  c.sun = calloc((size_t)w * h, sizeof(float));
  for (int i = 0; i < w * h; i++) c.z[i] = NO_Z;
  return c;
}
static void cvFree(Canvas *c) { free(c->p); free(c->z); free(c->sun); c->p = NULL; c->z = NULL; c->sun = NULL; }

/* src over dst, both premultiplied; heights and sun shares from src where
 * it is solid. */
static void cvOver(Canvas *dst, const Canvas *src) {
  for (int i = 0; i < dst->w * dst->h; i++) {
    const float *s = &src->p[i * 4];
    float *d = &dst->p[i * 4];
    float k = 1 - s[3];
    for (int c = 0; c < 4; c++) d[c] = s[c] + d[c] * k;
    if (s[3] > 0.5f) {
      dst->z[i] = src->z[i];
      dst->sun[i] = src->sun[i];
    }
  }
}

/* A piece of ground: its lit colour and its height at (u, v). */
typedef Rgb (*GroundFn)(const void *ctx, float u, float v, float *height);

static void cvGround(Canvas *cv, GroundFn f, const void *ctx) {
  for (int y = 0; y < cv->h; y++)
    for (int x = 0; x < cv->w; x++) {
      float hgt = 0;
      Rgb c = f(ctx, (x + 0.5f) / cv->w, (y + 0.5f) / cv->h, &hgt);
      int i = y * cv->w + x;
      float *q = &cv->p[i * 4];
      q[0] = c.r; q[1] = c.g; q[2] = c.b; q[3] = 1;
      cv->z[i] = hgt;
      cv->sun[i] = gFlatSun;
    }
}

/* Shadows. Every solid pixel casts along the light until its ray reaches
 * something as high: the ground, a roof, a wall. The mask is softened as the
 * view's shadow map is, and fades out near the north and east edges of the
 * square so that a shadow that would run on into the next square ends
 * softly and not in a straight line at the edge. `top` holds the heights of
 * what is drawn (ground and objects together). Returns a mask, 0..1. */
static float *castShadows(const Canvas *top, float edgeFade) {
  int w = top->w, h = top->h;
  float *m = calloc((size_t)w * h, sizeof(float));
  float ex = gShadowEast * TS, ny = gShadowNorth * TS; /* canvas pixels per unit of height */
  float stepT = 1.0f / fmaxf(ex, ny);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float hz = top->z[y * w + x];
      if (hz <= NO_Z * 0.5f) continue;
      for (float t = stepT; t < 2.0f; t += stepT) {
        int tx = (int)floorf(x + 0.5f + ex * t), ty = (int)floorf(y + 0.5f - ny * t);
        if (tx < 0 || ty < 0 || tx >= w || ty >= h) break;
        float rayZ = hz - t, there = top->z[ty * w + tx];
        if (there >= rayZ) break;
        m[ty * w + tx] = 1;
        if (rayZ < -0.6f) break;
      }
    }
  /* soften: two box blurs */
  float *b = malloc(sizeof(float) * w * h);
  int r = TS / 90 + 1;
  for (int pass = 0; pass < 2; pass++) {
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        float s = 0;
        for (int k = -r; k <= r; k++) s += m[y * w + (x + k < 0 ? 0 : x + k >= w ? w - 1 : x + k)];
        b[y * w + x] = s / (2 * r + 1);
      }
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        float s = 0;
        for (int k = -r; k <= r; k++) s += b[(y + k < 0 ? 0 : y + k >= h ? h - 1 : y + k) * w + x];
        m[y * w + x] = s / (2 * r + 1);
      }
  }
  free(b);
  if (edgeFade > 0) {
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        float toNorth = (y + 0.5f) / h, toEast = 1 - (x + 0.5f) / w;
        m[y * w + x] *= smooth01(0, edgeFade, toNorth) * smooth01(0, edgeFade, toEast);
      }
  }
  return m;
}

/* Darkens what is drawn by the mask: each pixel loses 0.75 of the sun's
 * share of its light. Where nothing is drawn (a tank's sprite, round the
 * tank) the shadow is drawn itself, see-through black, as dark as a shadow
 * makes level ground. */
static void applyShadows(Canvas *cv, const float *m, int drawEmpty) {
  for (int i = 0; i < cv->w * cv->h; i++) {
    if (m[i] <= 0) continue;
    float *q = &cv->p[i * 4];
    float a = q[3];
    float keep = 1 - kShadow * cv->sun[i] * m[i];
    for (int c = 0; c < 3; c++) q[c] *= a > 0.5f ? keep : 1;
    if (drawEmpty && a < 1) {
      float sa = kShadow * gFlatSun * m[i] * (1 - a);
      q[3] = a + sa;
    }
  }
}

/* ------------------------------------------------------------------ */
/* Writing                                                             */
/* ------------------------------------------------------------------ */

#define MAX_DONE 400
static char gDone[MAX_DONE][40];
static int gDoneCount;

static const TileMapEntry *tileEntry(const char *name) {
  for (int i = 0; gTileMap[i].name; i++)
    if (strcmp(gTileMap[i].name, name) == 0) return &gTileMap[i];
  return NULL;
}

/* Writes the canvas as <name>.png and <name>@2x/@3x/@4x.png, each the
 * average of the canvas pixels under it after the finishing fold, and holds
 * the size to the game's own sprite table. */
/* Something drawn over a sprite after the fold at each density on its own
 * (the tanks' bold gun, which must be a pixel or more wide at every size):
 * called with the folded, premultiplied canvas copy and the density. */
typedef void (*DensityFn)(float *f, int w, int h, int d, const void *ctx);
static DensityFn gDensityFn;
static const void *gDensityCtx;

static void cvWrite(const Canvas *cv, const char *name) {
  int nw = cv->w / K2, nh = cv->h / K2;
  const TileMapEntry *e = tileEntry(name);
  if (!e || e->width != nw || e->height != nh || cv->w != nw * K2 || cv->h != nh * K2) {
    printf("2d: %s is %dx%d, which the game's table does not have\n", name, nw, nh);
    gFailures++;
    return;
  }
  /* the fold, on each canvas pixel's own colour */
  float *f = malloc(sizeof(float) * 4 * cv->w * cv->h);
  for (int i = 0; i < cv->w * cv->h; i++) {
    const float *q = &cv->p[i * 4];
    float a = q[3];
    f[i * 4 + 3] = a;
    for (int c = 0; c < 3; c++) f[i * 4 + c] = a > 1e-6f ? knee(q[c] / a) * a : 0;
  }
  float *base = f;
  float *own = gDensityFn ? malloc(sizeof(float) * 4 * cv->w * cv->h) : NULL;
  for (int d = 1; d <= 4; d++) {
    int k = K2 / d, ow = nw * d, oh = nh * d;
    if (own) {
      memcpy(own, base, sizeof(float) * 4 * cv->w * cv->h);
      gDensityFn(own, cv->w, cv->h, d, gDensityCtx);
      f = own;
    }
    uint8_t *out = calloc((size_t)ow * oh * 4, 1);
    for (int y = 0; y < oh; y++)
      for (int x = 0; x < ow; x++) {
        float s[4] = {0, 0, 0, 0};
        for (int yy = 0; yy < k; yy++)
          for (int xx = 0; xx < k; xx++) {
            const float *q = &f[((y * k + yy) * cv->w + x * k + xx) * 4];
            for (int c = 0; c < 4; c++) s[c] += q[c];
          }
        for (int c = 0; c < 4; c++) s[c] /= (float)(k * k);
        uint8_t *o = &out[(y * ow + x) * 4];
        if (s[3] < 0.5f / 255) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
        for (int c = 0; c < 3; c++) o[c] = (uint8_t)(clampf(s[c] / s[3], 0, 1) * 255 + 0.5f);
        o[3] = (uint8_t)(clampf(s[3], 0, 1) * 255 + 0.5f);
      }
    char path[1200];
    if (d == 1) snprintf(path, sizeof path, "%s/%s.png", gOut, name);
    else snprintf(path, sizeof path, "%s/%s@%dx.png", gOut, name, d);
    if (!stbi_write_png(path, ow, oh, 4, out, ow * 4)) {
      printf("2d: %s: write failed\n", path);
      gFailures++;
    } else {
      gWrote++;
    }
    free(out);
  }
  free(base);
  free(own);
  if (gDoneCount < MAX_DONE) snprintf(gDone[gDoneCount++], 40, "%s", name);
}

/* Counts by group, for the summary. */
static int gGroupCount[16];
static const char *kGroupName[16] = {"tanks", "tanks on boats", "pillboxes", "bases", "boats", "mine",
                                     "builder", "shells", "explosions", "plain ground", "forest", "river",
                                     "deep sea", "road", "buildings", ""};
enum { G_TANK, G_TANKBOAT, G_PILL, G_BASE, G_BOAT, G_MINE, G_LGM, G_SHELL, G_EXPL, G_PLAIN, G_FOREST, G_RIVER,
       G_SEA, G_ROAD, G_BUILD };

static void put(const Canvas *cv, const char *name, int group) {
  int before = gDoneCount;
  cvWrite(cv, name);
  if (gDoneCount > before) gGroupCount[group]++;
}

/* Averages of the written ground after the fold, for [MapPalette]. */
typedef struct Mean { const char *key; Rgb c; } Mean;
static Mean gMeans[16];
static int gMeanCount;
static void noteMean(const char *key, const Canvas *cv) {
  double s[3] = {0, 0, 0}, a = 0;
  for (int i = 0; i < cv->w * cv->h; i++) {
    float al = cv->p[i * 4 + 3];
    if (al < 1e-6f) continue;
    for (int c = 0; c < 3; c++) s[c] += knee(cv->p[i * 4 + c] / al) * al;
    a += al;
  }
  if (a <= 0 || gMeanCount >= 16) return;
  gMeans[gMeanCount].key = key;
  gMeans[gMeanCount].c = rgb((float)(s[0] / a), (float)(s[1] / a), (float)(s[2] / a));
  gMeanCount++;
}

/* ------------------------------------------------------------------ */
/* The rasteriser: a mesh seen from straight above                     */
/* ------------------------------------------------------------------ */

typedef struct Place {
  float ox, oy;   /* canvas pixel the model's origin lands on */
  float scale;    /* canvas pixels to one unit */
  float turn;     /* radians, clockwise seen from above */
  float lift;     /* added to the height */
} Place;

static Place placeAt(float u, float v, float scale, float turn) {
  Place p = {u * TS, v * TS, scale * TS, turn, 0};
  return p;
}

typedef struct RV { float x, y, depth, rgba[4], n[3], h; int mat; int lit; } RV;

static int matOf(const Scene3dVertex *v) {
  if (v->tag[0] >= 0) return (int)floorf(SCENE3D_VERTEX_MATERIAL(v->tag[0]) + 0.5f);
  float len = sqrtf(v->normal[0] * v->normal[0] + v->normal[1] * v->normal[1] + v->normal[2] * v->normal[2]);
  return (int)floorf(len + 0.5f);
}

typedef struct TriKey { float depth; int i; } TriKey;
static int triKeyCmp(const void *a, const void *b) {
  float x = ((const TriKey *)a)->depth, y = ((const TriKey *)b)->depth;
  return x < y ? -1 : x > y;
}

/* What the shader makes of one pixel of a model: its colour lit, and the
 * sun's share of its light. (wu, wv) is where it is in squares, for the
 * patterns; up its height. */
static Rgb shadePixel(int mat, const float rgba[4], const float nIn[3], int haveNormal, float wu, float wv, float up,
                      float *sunPart) {
  Rgb c = rgb(rgba[0], rgba[1], rgba[2]);
  float n[3] = {0, 1, 0};
  if (haveNormal) {
    float len = sqrtf(nIn[0] * nIn[0] + nIn[1] * nIn[1] + nIn[2] * nIn[2]);
    if (len > 1e-4f) for (int k = 0; k < 3; k++) n[k] = nIn[k] / len;
  }
  *sunPart = 0;
  if (mat == (int)SCENE3D_MATERIAL_GLOW) return rgbScale(c, 2.8f);
  if (mat == (int)SCENE3D_MATERIAL_UNLIT || !haveNormal) return c;
  if (mat == (int)SCENE3D_MATERIAL_TRACK) c = rgbScale(c, 1.45f); /* the links' average, lighter and darker */
  else if (mat == (int)SCENE3D_MATERIAL_GROUND) c = groundPattern(c, wu, wv);
  else if (mat == (int)SCENE3D_MATERIAL_CANOPY) c = canopyPattern(c, wu, wv);
  else if (mat == (int)SCENE3D_MATERIAL_PAVING && n[1] > 0.5f) c = pavingPattern(c, wu, wv);
  else if (mat == (int)SCENE3D_MATERIAL_MASONRY) {
    if (fabsf(n[1]) < 0.5f) c = rgbScale(c, brickOf(fabsf(n[0]) > 0.5f ? wv : wu, up));
    else c = masonryTop(c, wu, wv, 53);
  }
  float ln[3] = {n[0], n[1], n[2]};
  if (mat == (int)SCENE3D_MATERIAL_GROUND) {
    ln[0] *= 1.7f; ln[2] *= 1.7f;
    float l = sqrtf(ln[0] * ln[0] + ln[1] * ln[1] + ln[2] * ln[2]);
    for (int k = 0; k < 3; k++) ln[k] /= l;
  }
  return rgbScale(c, lightOf(ln, sunPart));
}

/* Draws the mesh into the canvas. Solid triangles keep what is highest at
 * each pixel; see-through ones (alpha under 255) are drawn after, lowest
 * first, blended. Foam and a boat's bow wave (which shows only under way)
 * are left out. A part that faces the eye is laid flat. `skipMat` leaves
 * one more material out (-1 for none). */
static void raster(Canvas *cv, const Scene3dMesh *m, Place pl, int skipMat) {
  uint32_t n = m->vertCount;
  RV *rv = malloc(sizeof(RV) * (n ? n : 1));
  float *faceY = malloc(sizeof(float) * (n ? n : 1));
  for (uint32_t i = 0; i < n;) {
    if (matOf(&m->verts[i]) != (int)SCENE3D_MATERIAL_FACING) { faceY[i++] = 0; continue; }
    uint32_t j = i;
    while (j < n && matOf(&m->verts[j]) == (int)SCENE3D_MATERIAL_FACING) j++;
    float cy = 0;
    for (uint32_t k = i; k < j; k++) cy += m->verts[k].pos[1] / (float)(j - i);
    for (uint32_t k = i; k < j; k++) faceY[k] = cy;
    i = j;
  }
  float c = cosf(pl.turn), s = sinf(pl.turn);
  for (uint32_t i = 0; i < n; i++) {
    const Scene3dVertex *v = &m->verts[i];
    float p[3] = {v->pos[0], v->pos[1], v->pos[2]}, nn[3] = {v->normal[0], v->normal[1], v->normal[2]};
    int mat = matOf(v);
    RV *r = &rv[i];
    if (mat == (int)SCENE3D_MATERIAL_FACING) {
      float cy = faceY[i];
      p[2] = -(p[1] - cy);
      p[1] = cy;
      nn[0] = 0; nn[1] = 1; nn[2] = 0;
    }
    float X = p[0] * c - p[2] * s, Z = p[0] * s + p[2] * c;
    r->x = pl.ox + X * pl.scale;
    r->y = pl.oy + Z * pl.scale;
    r->depth = p[1] * pl.scale / TS + pl.lift;
    r->h = r->depth;
    r->mat = mat;
    r->n[0] = nn[0] * c - nn[2] * s;
    r->n[1] = nn[1];
    r->n[2] = nn[0] * s + nn[2] * c;
    r->lit = (nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]) > 1e-6f;
    for (int k = 0; k < 4; k++) r->rgba[k] = v->rgba[k] / 255.0f;
  }
  uint32_t nt = m->indexCount / 3;
  TriKey *order = malloc(sizeof(TriKey) * (nt ? nt : 1));
  int nsolid = 0, nfx = 0;
  for (uint32_t t = 0; t < nt; t++) {
    const uint32_t *ix = &m->indices[t * 3];
    int see = rv[ix[0]].rgba[3] < 0.999f || rv[ix[1]].rgba[3] < 0.999f || rv[ix[2]].rgba[3] < 0.999f;
    int mt = rv[ix[0]].mat;
    if (mt == (int)SCENE3D_MATERIAL_BOW_WAVE || mt == (int)SCENE3D_MATERIAL_FOAM || mt == skipMat) continue;
    order[see ? nt - 1 - nfx : nsolid].depth = (rv[ix[0]].depth + rv[ix[1]].depth + rv[ix[2]].depth) / 3;
    order[see ? nt - 1 - nfx : nsolid].i = (int)t;
    if (see) nfx++; else nsolid++;
  }
  /* the see-through ones lowest first, after the solid */
  qsort(order + nt - nfx, (size_t)nfx, sizeof(TriKey), triKeyCmp);
  for (int pass = 0; pass < 2; pass++) {
    int from = pass ? (int)nt - nfx : 0, to = pass ? (int)nt : nsolid;
    for (int o = from; o < to; o++) {
      const uint32_t *ix = &m->indices[order[o].i * 3];
      const RV *A = &rv[ix[0]], *B = &rv[ix[1]], *Cc = &rv[ix[2]];
      float area = (B->x - A->x) * (Cc->y - A->y) - (B->y - A->y) * (Cc->x - A->x);
      if (fabsf(area) < 1e-6f) continue;
      int x0 = (int)floorf(fminf(A->x, fminf(B->x, Cc->x))), x1 = (int)ceilf(fmaxf(A->x, fmaxf(B->x, Cc->x)));
      int y0 = (int)floorf(fminf(A->y, fminf(B->y, Cc->y))), y1 = (int)ceilf(fmaxf(A->y, fmaxf(B->y, Cc->y)));
      if (x0 < 0) x0 = 0;
      if (y0 < 0) y0 = 0;
      if (x1 > cv->w) x1 = cv->w;
      if (y1 > cv->h) y1 = cv->h;
      for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
          float px = x + 0.5f, py = y + 0.5f;
          float w0 = ((B->x - px) * (Cc->y - py) - (B->y - py) * (Cc->x - px)) / area;
          float w1 = ((Cc->x - px) * (A->y - py) - (Cc->y - py) * (A->x - px)) / area;
          float w2 = 1 - w0 - w1;
          if (w0 < 0 || w1 < 0 || w2 < 0) continue;
          int pi = y * cv->w + x;
          float depth = A->depth * w0 + B->depth * w1 + Cc->depth * w2;
          if (!pass && depth <= cv->z[pi]) continue;
          if (pass && depth < cv->z[pi] - 1e-4f) continue;
          float col[4], nrm[3];
          for (int k = 0; k < 4; k++) col[k] = A->rgba[k] * w0 + B->rgba[k] * w1 + Cc->rgba[k] * w2;
          for (int k = 0; k < 3; k++) nrm[k] = A->n[k] * w0 + B->n[k] * w1 + Cc->n[k] * w2;
          float sunPart;
          Rgb lit = shadePixel(A->mat, col, nrm, A->lit, px / TS, py / TS, depth, &sunPart);
          float *q = &cv->p[pi * 4];
          if (!pass) {
            q[0] = lit.r; q[1] = lit.g; q[2] = lit.b; q[3] = 1;
            cv->z[pi] = depth;
            cv->sun[pi] = sunPart;
          } else {
            float a = clampf(col[3], 0, 1);
            q[0] = lit.r * a + q[0] * (1 - a);
            q[1] = lit.g * a + q[1] * (1 - a);
            q[2] = lit.b * a + q[2] * (1 - a);
            q[3] = a + q[3] * (1 - a);
          }
        }
    }
  }
  free(order);
  free(faceY);
  free(rv);
}

/* ------------------------------------------------------------------ */
/* Edges: the shape a piece's neighbours give it                       */
/* ------------------------------------------------------------------ */

enum { S_TOP, S_LEFT, S_RIGHT, S_BOTTOM };
enum { OPEN = 0, EDGE = 1, WATER = 2 };

typedef struct Edges {
  int side[4];   /* OPEN, EDGE or WATER, for top, left, right, bottom */
} Edges;

/* How far (u, v) is inside the piece's shape: the square less a band of
 * `inset` along each side of `kind`, its outer corners rounded by `round`.
 * `wob` moves each side's band by a wobble that repeats every square, so a
 * shore runs on unbroken into the next square along. */
static float edgeDist(const Edges *e, int kind, float u, float v, float inset, float wob, float round) {
  float in[4];
  in[S_TOP] = inset + wob * (sqn(u, 0.13f, 5, 41) - 0.5f);
  in[S_BOTTOM] = inset + wob * (sqn(u, 0.61f, 5, 43) - 0.5f);
  in[S_LEFT] = inset + wob * (sqn(0.37f, v, 5, 47) - 0.5f);
  in[S_RIGHT] = inset + wob * (sqn(0.83f, v, 5, 53) - 0.5f);
  int has[4];
  for (int s = 0; s < 4; s++) has[s] = e->side[s] == kind;
  float d = 1e3f;
  if (has[S_TOP]) d = fminf(d, v - in[S_TOP]);
  if (has[S_BOTTOM]) d = fminf(d, 1 - v - in[S_BOTTOM]);
  if (has[S_LEFT]) d = fminf(d, u - in[S_LEFT]);
  if (has[S_RIGHT]) d = fminf(d, 1 - u - in[S_RIGHT]);
  if (round > 0) {
    static const int cs[4][2] = {{S_TOP, S_LEFT}, {S_TOP, S_RIGHT}, {S_BOTTOM, S_LEFT}, {S_BOTTOM, S_RIGHT}};
    for (int k = 0; k < 4; k++) {
      if (!has[cs[k][0]] || !has[cs[k][1]]) continue;
      int rightSide = k & 1, low = k >> 1;
      float cx = rightSide ? 1 - in[S_RIGHT] - round : in[S_LEFT] + round;
      float cy = low ? 1 - in[S_BOTTOM] - round : in[S_TOP] + round;
      int inQ = (rightSide ? u > cx : u < cx) && (low ? v > cy : v < cy);
      if (inQ) d = fminf(d, round - hypotf(u - cx, v - cy));
    }
  }
  return d;
}

/* Neighbours in screencalc's order: above-left, above, above-right, left,
 * right, below-left, below, below-right. */
typedef BYTE (*CalcFn)(BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE);

/* Holds a piece to the game's choice: the neighbours given must make the
 * game draw this very piece. */
static void expectPiece(const char *name, CalcFn f, const BYTE n[8], int want) {
  int got = f(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
  if (got != want) {
    printf("2d: %s: the neighbours given make the game draw tile %d, not %d\n", name, got, want);
    gFailures++;
  }
}

static void hood(const char *s, BYTE out[8]) {
  for (int i = 0; i < 8; i++) {
    switch (s[i]) {
      case 'R': out[i] = ROAD; break;
      case 'W': out[i] = RIVER; break;
      case 'D': out[i] = DEEP_SEA; break;
      case 'F': out[i] = FOREST; break;
      case 'X': out[i] = BUILDING; break;
      case 'C': out[i] = CRATER; break;
      default: out[i] = GRASS; break;
    }
  }
}

/* A side is EDGE where its neighbour is not `same`, WATER where it is water
 * and waterSides is set. */
static Edges edgesOf(const BYTE n[8], BYTE same, int waterSides) {
  Edges e;
  memset(&e, 0, sizeof e);
  const int sideAt[4] = {1, 3, 4, 6};
  for (int s = 0; s < 4; s++) {
    BYTE t = n[sideAt[s]];
    if (t == same) e.side[s] = OPEN;
    else if (waterSides && (t == RIVER || t == DEEP_SEA || t == BOAT)) e.side[s] = WATER;
    else e.side[s] = EDGE;
  }
  return e;
}

/* ------------------------------------------------------------------ */
/* Ground                                                              */
/* ------------------------------------------------------------------ */

static Rgb litFlat(Rgb c) { return rgbScale(c, gFlatLight); }
static Rgb grassAt(float u, float v) { return litFlat(groundPattern(rgbOf(G.grass), u, v)); }

/* The map for reading at a glance (--look=1): the classic view's own rule
 * that a road is black, so roads, crossings, bridges' decks and paving are
 * near black and dark grey (no longer the 3D view's asphalt and slabs);
 * rubble a dark broken ground under lighter lumps; walls edged in near
 * black; a half wall as stumps of the wall's own stone, broken and edged.
 * What blocks a tank is light and edged, what it drives on is dark or
 * grass. */
static int gLook = 1;
static const uint8_t kRoad2D[3] = {24, 25, 28};      /* asphalt */
static const uint8_t kPave2D[3] = {35, 35, 36};      /* paving slabs, a little lighter than the asphalt */
static const uint8_t kRubble2D[3] = {76, 66, 56};    /* the ground under rubble */
static const uint8_t kEdge2D[3] = {20, 18, 16};      /* a wall's edge */
#define EDGE_LINE 0.05f /* a wall's dark edge along an open side */

typedef struct Plain { int kind; } Plain;
enum { P_GRASS, P_SWAMP, P_RUBBLE, P_PAD };

static Rgb plainAt(const void *ctx, float u, float v, float *h) {
  *h = 0;
  switch (((const Plain *)ctx)->kind) {
    case P_GRASS: return grassAt(u, v);
    case P_SWAMP: return litFlat(swampPattern(rgbOf(G.swamp), u, v));
    case P_RUBBLE:
      if (gLook) {
        /* broken ground: the mottle twice as strong, with dark gaps */
        Rgb c = groundPattern(rgbOf(kRubble2D), u, v);
        float gap = smooth01(0.30f, 0.18f, sqn(u, v, 7, 113));
        return litFlat(rgbScale(c, (0.85f + 0.30f * sqn(u, v, 5, 109)) * (1 - 0.45f * gap)));
      }
      return litFlat(groundPattern(rgbOf(G.rubble), u, v));
    case P_PAD:
    default: return litFlat(groundPattern(rgbOf(G.basePad), u, v));
  }
}

/* --- water --- */

#define RIVER_DEPTH 0.20f
#define SEA_DEPTH 0.27f
/* How far into a water square from a land side the shore lies. The 3D
 * view's shore is a short steep bank whose waterline is a little into the
 * land square, with sand lent to the land's corners; here the land square is
 * plain grass, so the sand and the waterline are drawn this far into the
 * water square instead. */
#define SHORE_IN 0.10f

/* The water's depth at distance x past the waterline: the bank's quick fall
 * and then the bed. */
static float bankDepth(float x, float full) { return full * (1 - expf(-x / 0.11f)); }

/* The bed under water, lit: the sand of the shore under the shallows going
 * to the river's or the sea's bed with depth, as softSolidColour does. */
static Rgb bedAt(float depth, float sea, float u, float v) {
  Rgb deepBed = rgbMix(rgbOf(G.riverBed), rgbOf(G.seaBed), sea);
  Rgb c = rgbMix(rgbMix(rgbOf(G.grass), rgbOf(G.shore), 0.75f), deepBed, clampf(depth / 0.26f, 0, 1));
  return litFlat(groundPattern(c, u, v));
}

/* The land along a shore, between the square's side and the waterline:
 * grass going to the shore's sand. */
static Rgb shoreLand(float e, float u, float v) {
  Rgb c = rgbMix(rgbOf(G.grass), rgbOf(G.shore), 0.85f * smooth01(0.0f, SHORE_IN, e));
  return litFlat(groundPattern(c, u, v));
}

typedef struct WaterPiece { Edges e; int deep; int river[4]; int roundAll; } WaterPiece;

static Rgb riverAt(const void *ctx, float u, float v, float *h) {
  const WaterPiece *w = ctx;
  *h = -0.10f;
  if (w->deep) {
    /* deep sea, going to the river's colour and depth towards the sides
       that are river */
    Edges e;
    memset(&e, 0, sizeof e);
    for (int s = 0; s < 4; s++) e.side[s] = w->river[s] ? EDGE : OPEN;
    float d = edgeDist(&e, EDGE, u, v, 0, 0, 0.30f);
    float t = d > 5 ? 1 : smooth01(0.0f, 0.45f, d);
    Rgb col = rgbMix(rgbOf(G.river), rgbOf(G.deepSea), t);
    float depth = mixf(RIVER_DEPTH, SEA_DEPTH, t);
    return waterOver(col, depth, bedAt(depth, t, u, v), u, v);
  }
  float e = edgeDist(&w->e, EDGE, u, v, 0, 0.025f, 0.28f);
  if (e < SHORE_IN) {
    *h = 0;
    return shoreLand(e, u, v);
  }
  float depth = e > 5 ? RIVER_DEPTH : bankDepth(e - SHORE_IN, RIVER_DEPTH);
  return waterOver(rgbOf(G.river), depth, bedAt(depth, 0, u, v), u, v);
}

/* --- roads --- */

#define ROAD_EDGE 0.18f  /* verge each side of a road */
#define ROAD_LINE 0.03f  /* half the centre line's width */
#define KERB_WIDTH 0.07f /* a paved field's kerb */
#define DECK_EDGE 0.10f  /* water showing each side of a bridge */
#define RAIL_WIDE 0.05f
#define RAIL_HIGH 0.14f

#define LANE_U 1
#define LANE_L 2
#define LANE_R 4
#define LANE_D 8

typedef struct RoadPiece {
  int road[4];   /* top, left, right, bottom: the road runs on that way */
  int diag[4];   /* above-left, above-right, below-left, below-right road */
  int water[4];  /* that side is water */
  int paved;     /* a paved field */
  int bridge;    /* a bridge: water with a deck */
} RoadPiece;

static Rgb asphaltAt(float u, float v) { return litFlat(masonryTop(rgbOf(gLook ? kRoad2D : G.road), u, v, 59)); }

/* The centre line's dash along the square, as addRoadLine lays it: from a
 * quarter to three quarters along, ROAD_LINE each side of the middle. */
static int onDash(float u, float v, int alongX) {
  float a = alongX ? u : v, b = alongX ? v : u;
  return a > 0.25f && a < 0.75f && fabsf(b - 0.5f) < ROAD_LINE;
}

static Rgb roadAt(const void *ctx, float u, float v, float *h) {
  const RoadPiece *r = ctx;
  *h = 0;
  int north = r->road[S_TOP], south = r->road[S_BOTTOM], east = r->road[S_RIGHT], west = r->road[S_LEFT];
  if (r->bridge) {
    /* addBridge: past water the deck stops DECK_EDGE short with a kerb and
       a rail; past anything else it runs to the edge. */
    int rail[4];
    for (int s = 0; s < 4; s++) rail[s] = r->water[s];
    float z0 = rail[S_TOP] ? DECK_EDGE : 0, z1 = rail[S_BOTTOM] ? 1 - DECK_EDGE : 1;
    float x0 = rail[S_LEFT] ? DECK_EDGE : 0, x1 = rail[S_RIGHT] ? 1 - DECK_EDGE : 1;
    if (u < x0 || u > x1 || v < z0 || v > z1) {
      *h = -0.10f;
      return waterOver(rgbOf(G.river), RIVER_DEPTH, bedAt(RIVER_DEPTH, 0, u, v), u, v);
    }
    /* the rails */
    if ((rail[S_TOP] && v < z0 + RAIL_WIDE) || (rail[S_BOTTOM] && v > z1 - RAIL_WIDE) ||
        (rail[S_LEFT] && u < x0 + RAIL_WIDE) || (rail[S_RIGHT] && u > x1 - RAIL_WIDE)) {
      *h = RAIL_HIGH;
      return litFlat(rgbOf(G.bridgeRail));
    }
    int roadX = rail[S_TOP] && rail[S_BOTTOM] && !rail[S_LEFT] && !rail[S_RIGHT];
    int roadZ = rail[S_LEFT] && rail[S_RIGHT] && !rail[S_TOP] && !rail[S_BOTTOM];
    int kerb;
    if (roadX || roadZ) {
      float b = roadX ? v : u;
      kerb = b < ROAD_EDGE || b > 1 - ROAD_EDGE;
      if (!kerb && onDash(u, v, roadX)) return litFlat(rgbOf(G.roadLines));
    } else {
      float cx0 = rail[S_LEFT] ? ROAD_EDGE : x0, cx1 = rail[S_RIGHT] ? 1 - ROAD_EDGE : x1;
      float cz0 = rail[S_TOP] ? ROAD_EDGE : z0, cz1 = rail[S_BOTTOM] ? 1 - ROAD_EDGE : z1;
      kerb = !(u >= cx0 && u <= cx1 && v >= cz0 && v <= cz1);
    }
    return kerb ? litFlat(rgbOf(G.bridgeEdge)) : asphaltAt(u, v);
  }
  if (r->paved) {
    /* paving out to every side, with a kerb along the open ones: the north
       and south kerbs the whole side, the east and west between them */
    int kN = !r->road[S_TOP] && !r->water[S_TOP], kS = !r->road[S_BOTTOM] && !r->water[S_BOTTOM];
    int kE = !r->road[S_RIGHT] && !r->water[S_RIGHT], kW = !r->road[S_LEFT] && !r->water[S_LEFT];
    int kerb = (kN && v < KERB_WIDTH) || (kS && v > 1 - KERB_WIDTH) || (kW && u < KERB_WIDTH) ||
               (kE && u > 1 - KERB_WIDTH);
    if (kerb) {
      *h = 0.008f;
      return litFlat(masonryTop(rgbOf(G.kerb), u, v, 61));
    }
    return litFlat(pavingPattern(rgbOf(gLook ? kPave2D : G.paving), u, v));
  }
  /* A middle with an arm to each side the road goes on to, verge in what is
     left, and a corner road only inside a field of road. */
  int i = u < ROAD_EDGE ? 0 : u > 1 - ROAD_EDGE ? 2 : 1;
  int j = v < ROAD_EDGE ? 0 : v > 1 - ROAD_EDGE ? 2 : 1;
  int straightZ = !east && !west, straightX = !north && !south;
  int isRoad;
  if (straightZ) isRoad = i == 1;
  else if (straightX) isRoad = j == 1;
  else if (i == 1 && j == 1) isRoad = 1;
  else if (i == 1) isRoad = j == 0 ? north : south;
  else if (j == 1) isRoad = i == 0 ? west : east;
  else {
    int dg = (j == 0 ? 0 : 2) + (i == 0 ? 0 : 1);
    isRoad = (i == 0 ? west : east) && (j == 0 ? north : south) && r->diag[dg];
  }
  if (!isRoad) return grassAt(u, v);
  if ((straightZ || straightX) && onDash(u, v, straightX)) {
    *h = 0.006f;
    return litFlat(rgbOf(G.roadLines));
  }
  return asphaltAt(u, v);
}

/* --- buildings --- */

#define WALL_FACE 0.025f /* the strip of wall face shown along an open side */
#define ROOF_RIM 0.12f
#define ROOF_PARAPET 0.07f

typedef struct BuildPiece { int b[3][3]; } BuildPiece; /* [column][row], building or not */

static int bAt(const BuildPiece *p, int i, int j) {
  if (i < 0 || j < 0 || i > 2 || j > 2) return 0;
  return p->b[i][j];
}

/* buildingIsWall: in no block of two by two that is all building. */
static int pieceIsWall(const BuildPiece *p) {
  for (int by = 0; by <= 1; by++)
    for (int bx = 0; bx <= 1; bx++)
      if (bAt(p, bx, by) && bAt(p, bx + 1, by) && bAt(p, bx, by + 1) && bAt(p, bx + 1, by + 1)) return 0;
  return 1;
}

static Rgb buildingAt(const void *ctx, float u, float v, float *h) {
  const BuildPiece *p = ctx;
  int open[4] = {!p->b[1][0], !p->b[0][1], !p->b[2][1], !p->b[1][2]};
  int wall = pieceIsWall(p);
  /* the wall's face along an open side, as from a little off straight
     above: brick, lit as the face that way is */
  float best = 1e3f;
  int side = -1;
  if (open[S_TOP] && v < best) { best = v; side = S_TOP; }
  if (open[S_BOTTOM] && 1 - v < best) { best = 1 - v; side = S_BOTTOM; }
  if (open[S_LEFT] && u < best) { best = u; side = S_LEFT; }
  if (open[S_RIGHT] && 1 - u < best) { best = 1 - u; side = S_RIGHT; }
  if (gLook) {
    /* the dark edge along every open side, and round an inside corner where
       the square across the corner is not building; the face inside it */
    int cornerOpen = (u < EDGE_LINE && v < EDGE_LINE && !bAt(p, 0, 0)) ||
                     (u > 1 - EDGE_LINE && v < EDGE_LINE && !bAt(p, 2, 0)) ||
                     (u < EDGE_LINE && v > 1 - EDGE_LINE && !bAt(p, 0, 2)) ||
                     (u > 1 - EDGE_LINE && v > 1 - EDGE_LINE && !bAt(p, 2, 2));
    if ((side >= 0 && best < EDGE_LINE) || cornerOpen) {
      *h = 1.0f;
      return rgbOf(kEdge2D);
    }
    best -= EDGE_LINE;
  }
  if (side >= 0 && best < WALL_FACE) {
    static const float kN[4][3] = {{0, 0, -1}, {-1, 0, 0}, {1, 0, 0}, {0, 0, 1}};
    float up = 1.0f - best / WALL_FACE * 0.86f; /* the top of the face at the outside */
    float along = (side == S_TOP || side == S_BOTTOM) ? u : v;
    int foot = up < 0.14f + 0.05f;
    Rgb c = rgbScale(rgbOf(foot ? G.wallFoot : G.wall), brickOf(along, up));
    *h = 1.0f;
    return rgbScale(c, lightOf(kN[side], NULL));
  }
  /* --look: every square of wall has the same roof and parapet, whatever
     its neighbours, so a line of wall reads as the same wall as a block */
  if (wall && !gLook) {
    *h = 1.0f;
    return litFlat(masonryTop(rgbScale(rgbOf(G.wallTop), 0.93f), u, v, 63));
  }
  /* the parapet along every open side, turning an inside corner whole */
  int i = u < ROOF_RIM ? 0 : u > 1 - ROOF_RIM ? 2 : 1;
  int j = v < ROOF_RIM ? 0 : v > 1 - ROOF_RIM ? 2 : 1;
  int we = i == 0 ? open[S_LEFT] : open[S_RIGHT];
  int ns = j == 0 ? open[S_TOP] : open[S_BOTTOM];
  int raised;
  if (i == 1 && j == 1) raised = 0;
  else if (i == 1) raised = ns;
  else if (j == 1) raised = we;
  else raised = we || ns || !bAt(p, i, j);
  if (raised) {
    *h = 1.0f + ROOF_PARAPET;
    return litFlat(rgbOf(G.wallTop));
  }
  *h = 1.0f;
  return litFlat(masonryTop(rgbOf(G.roof), u, v, 65));
}

/* ------------------------------------------------------------------ */
/* The pieces and the neighbours each stands for                       */
/* ------------------------------------------------------------------ */

typedef struct RoadDef { const char *name; int tile; const char *hood; } RoadDef;

/* The hood says what the piece is drawn for: where a piece stands for
 * several neighbourhoods (a diagonal the game does not look at), the
 * commonest. */
static const RoadDef kRoads[] = {
    {"road_horizontal", ROAD_HORZ, "...RR..."},
    {"road_vertical", ROAD_VERT, ".R....R."},
    {"road_corner1", ROAD_CORNER1, "....R.R."},
    {"road_corner2", ROAD_CORNER2, "...R..R."},
    {"road_corner3", ROAD_CORNER3, ".R.R...."},
    {"road_corner4", ROAD_CORNER4, ".R..R..."},
    {"road_corner5_solid", ROAD_CORNER5, "....R.RR"},
    {"road_corner6_solid", ROAD_CORNER6, "...R.RR."},
    {"road_corner7_solid", ROAD_CORNER7, "RR.R...."},
    {"road_corner8_solid", ROAD_CORNER8, ".RR.R..."},
    {"road_solid", ROAD_SOLID, "RRRRRRRR"},
    {"road_crossroads", ROAD_CROSS, ".R.RR.R."},
    {"road_t1", ROAD_T1, "...RR.R."},
    {"road_t2", ROAD_T2, ".R.R..R."},
    {"road_t3", ROAD_T3, ".R.RR..."},
    {"road_t4", ROAD_T4, ".R..R.R."},
    {"road_side1", ROAD_SIDE1, ".RR.R.RR"},
    {"road_side2", ROAD_SIDE2, "...RRRRR"},
    {"road_side3", ROAD_SIDE3, "RR.R.RR."},
    {"road_side4", ROAD_SIDE4, "RRRRR..."},
    {"road_water1", ROAD_WATER1, ".W....R."},
    {"road_water2", ROAD_WATER2, "...RW..."},
    {"road_water3", ROAD_WATER3, ".R....W."},
    {"road_water4", ROAD_WATER4, "...WR..."},
    {"road_water5_corner", ROAD_WATER5, ".W.WR.R."},
    {"road_water6_corner", ROAD_WATER6, ".W.RW.R."},
    {"road_water7_corner", ROAD_WATER7, ".R.RW.W."},
    {"road_water8_corner", ROAD_WATER8, ".R.WR.W."},
    {"road_water_horizontal", ROAD_WATER9, ".W.RR.W."},
    {"road_water_vertical", ROAD_WATER10, ".R.WW.R."},
    {"road_water_lone", ROAD_WATER11, ".W.WW.W."},
};

typedef struct NamedTile { const char *name; int tile; const char *hood; } NamedTile;

static const NamedTile kRivers[] = {
    {"river_surround", RIVER_SURROUND, "........"}, {"river_end1", RIVER_END1, "....W..."},
    {"river_end2", RIVER_END2, "...W...."},       {"river_end3", RIVER_END3, "......W."},
    {"river_end4", RIVER_END4, ".W......"},       {"river_corner1", RIVER_CORN1, "....W.WW"},
    {"river_corner2", RIVER_CORN2, "...W.WW."},   {"river_corner3", RIVER_CORN3, ".WW.W..."},
    {"river_corner4", RIVER_CORN4, "WW.W...."},   {"river_side1", RIVER_SIDE1, "...WW..."},
    {"river_side2", RIVER_SIDE2, ".W....W."},     {"river_oneside1", RIVER_ONESIDE1, ".WW.W.WW"},
    {"river_oneside2", RIVER_ONESIDE2, "WWWWW..."}, {"river_oneside3", RIVER_ONESIDE3, "WW.W.WW."},
    {"river_oneside4", RIVER_ONESIDE4, "...WWWWW"}, {"river_solid", RIVER_SOLID, "WWWWWWWW"},
};

static const NamedTile kSeas[] = {
    {"deep_sea", DEEP_SEA_SOLID, "DDDDDDDD"},         {"deep_sea_corner1", DEEP_SEA_CORN1, "WWWWDWDD"},
    {"deep_sea_corner2", DEEP_SEA_CORN2, "WWWDWDDW"}, {"deep_sea_corner3", DEEP_SEA_CORN3, "WDDWDWWW"},
    {"deep_sea_corner4", DEEP_SEA_CORN4, "DDWDWWWW"}, {"deep_sea_side1", DEEP_SEA_SIDE1, "DDDWDDDD"},
    {"deep_sea_side2", DEEP_SEA_SIDE2, "DDDDDDWD"},   {"deep_sea_side3", DEEP_SEA_SIDE3, "DWDDDDDD"},
    {"deep_sea_side4", DEEP_SEA_SIDE4, "DDDDWDDD"},
};

static const NamedTile kForests[] = {
    {"forest", FOREST, "FFFFFFFF"},          {"forest_bottomright", FOREST_BR, "....F.F."},
    {"forest_bottomleft", FOREST_BL, "...F..F."}, {"forest_aboveleft", FOREST_AL, ".F.F...."},
    {"forest_aboveright", FOREST_AR, ".F..F..."}, {"forest_above", FOREST_ABOVE, ".F......"},
    {"forest_below", FOREST_BELOW, "......F."}, {"forest_left", FOREST_LEFT, "...F...."},
    {"forest_right", FOREST_RIGHT, "....F..."}, {"forest_single", FOREST_SINGLE, "........"},
};

/* The pieces craters join with, each named for the sides it opens onto
 * another crater (screencalc.c's screenCalcCrater, which looks at the four
 * sides only): `open` is its sides, 1 above, 2 below, 4 left, 8 right. The
 * hood gives the diagonals the commonest place each piece has (a block's
 * for the pieces on its sides and in its middle). */
typedef struct CraterDef { const char *name; int tile; const char *hood; int open; } CraterDef;
static const CraterDef kCraters[] = {
    {"crater_above", CRATER_ABOVE, ".C......", 1},
    {"crater_below", CRATER_BELOW, "......C.", 2},
    {"crater_left", CRATER_LEFT, "...C....", 4},
    {"crater_right", CRATER_RIGHT, "....C...", 8},
    {"crater_aboveleft", CRATER_AL, ".C.C....", 1 | 4},
    {"crater_aboveright", CRATER_AR, ".C..C...", 1 | 8},
    {"crater_bottomleft", CRATER_BL, "...C..C.", 2 | 4},
    {"crater_bottomright", CRATER_BR, "....C.C.", 2 | 8},
    {"crater_horizontal", CRATER_HORZ, "...CC...", 4 | 8},
    {"crater_vertical", CRATER_VERT, ".C....C.", 1 | 2},
    {"crater_edge_above", CRATER_EDGE_ABOVE, "...CCCCC", 2 | 4 | 8},
    {"crater_edge_below", CRATER_EDGE_BELOW, "CCCCC...", 1 | 4 | 8},
    {"crater_edge_left", CRATER_EDGE_LEFT, ".CC.C.CC", 1 | 2 | 8},
    {"crater_edge_right", CRATER_EDGE_RIGHT, "CC.C.CC.", 1 | 2 | 4},
    {"crater_middle", CRATER_MIDDLE, "CCCCCCCC", 1 | 2 | 4 | 8},
};

typedef struct BuildName { const char *name; int tile; } BuildName;
static const BuildName kBuildings[] = {
    {"building_single", BUILD_SINGLE}, {"building_horizontal", BUILD_HORZ}, {"building_vertical", BUILD_VERT},
    {"building_horzend1", BUILD_HORZEND1}, {"building_horzend2", BUILD_HORZEND2},
    {"building_vertend1", BUILD_VERTEND1}, {"building_vertend2", BUILD_VERTEND2}, {"building_solid", BUILD_SOLID},
    {"building_corner1", BUILD_CORNER1}, {"building_corner2", BUILD_CORNER2}, {"building_corner3", BUILD_CORNER3},
    {"building_corner4", BUILD_CORNER4}, {"building_l1", BUILD_L1}, {"building_l2", BUILD_L2}, {"building_l3", BUILD_L3},
    {"building_l4", BUILD_L4}, {"building_t1", BUILD_T1}, {"building_t2", BUILD_T2}, {"building_t3", BUILD_T3},
    {"building_t4", BUILD_T4}, {"building_cross", BUILD_CROSS}, {"building_side1", BUILD_SIDE1},
    {"building_side2", BUILD_SIDE2}, {"building_side3", BUILD_SIDE3}, {"building_side4", BUILD_SIDE4},
    {"building_sidecorn1", BUILD_SIDECORN1}, {"building_sidecorn2", BUILD_SIDECORN2},
    {"building_sidecorn3", BUILD_SIDECORN3}, {"building_sidecorn4", BUILD_SIDECORN4},
    {"building_sidecorn5", BUILD_SIDECORN5}, {"building_sidecorn6", BUILD_SIDECORN6},
    {"building_sidecorn7", BUILD_SIDECORN7}, {"building_sidecorn8", BUILD_SIDECORN8},
    {"building_sidecorn9", BUILD_SIDECORN9}, {"building_sidecorn10", BUILD_SIDECORN10},
    {"building_sidecorn11", BUILD_SIDECORN11}, {"building_sidecorn12", BUILD_SIDECORN12},
    {"building_sidecorn13", BUILD_SIDECORN13}, {"building_sidecorn14", BUILD_SIDECORN14},
    {"building_sidecorn15", BUILD_SIDECORN15}, {"building_sidecorn16", BUILD_SIDECORN16},
    {"building_twist1", BUILD_TWIST1}, {"building_twist2", BUILD_TWIST2}, {"building_most1", BUILD_MOST1},
    {"building_most2", BUILD_MOST2}, {"building_most3", BUILD_MOST3}, {"building_most4", BUILD_MOST4},
};

/* ------------------------------------------------------------------ */
/* Composing a sprite: ground, things on it, shadows                    */
/* ------------------------------------------------------------------ */

/* Puts the objects over the ground, with the shadows of both cast over
 * both, and writes it. */
static void finishGroundS(Canvas *cv, Canvas *obj, const char *name, int group, const char *meanKey, float shadowScale) {
  Canvas top = cvNew(cv->w, cv->h);
  memcpy(top.z, cv->z, sizeof(float) * cv->w * cv->h);
  if (obj)
    for (int i = 0; i < cv->w * cv->h; i++)
      if (obj->p[i * 4 + 3] > 0.5f && obj->z[i] > top.z[i]) top.z[i] = obj->z[i];
  for (int i = 0; i < cv->w * cv->h; i++) top.z[i] *= shadowScale;
  float *m = castShadows(&top, 0.06f);
  if (obj) cvOver(cv, obj);
  applyShadows(cv, m, 0);
  free(m);
  cvFree(&top);
  put(cv, name, group);
  if (meanKey) noteMean(meanKey, cv);
}

static void finishGround(Canvas *cv, Canvas *obj, const char *name, int group, const char *meanKey) {
  finishGroundS(cv, obj, name, group, meanKey, 1.0f);
}

/* ------------------------------------------------------------------ */
/* Things that stand on the map                                        */
/* ------------------------------------------------------------------ */

/* The tank and the tank on its boat are drawn this much under their 3D
 * size, so the muzzle (0.56 ahead of the middle) stays inside the sprite on
 * the straight facings and the hull's corners on the slanting ones. */
static const float kTankFit = 0.88f;

/* The tanks' facing. From straight above the built-in tank is near enough
 * the same shape front and back, and its gun is narrower than a pixel of the
 * smaller sprites, so at native size a tank could be read either way round.
 * The sprites make the front plain, as the Miniature skin's do: a lighter
 * front, a darker engine deck with its exhaust along the back, and a bold
 * gun with a wider muzzle drawn at each density on its own. Every heading
 * gets the same treatment, measured along the way the tank faces against
 * the hull's own length; colours keep their hue. */
static int gFacing = 1;                /* 0: the tanks as they were */
static const float kGlacisLift = 0.28f; /* the front's light, added towards white */
static const float kDeckDark = 0.52f;   /* what multiplies the rear deck */
static const float kExhaustDark = 0.32f; /* and the exhaust along the back edge */
static const float kGun = 0.14f, kMuzzle = 0.08f;
static float gHullFront = 0.35f, gHullBack = -0.35f; /* along, in squares */

/* How far canvas pixel (x, y) lies along the heading `turn` from the
 * sprite's middle, and how far across it, in squares. */
static void tankAxes(int x, int y, int w, int h, float turn, float *along, float *across) {
  float px = (x + 0.5f) / w - 0.5f, py = (y + 0.5f) / h - 0.5f;
  float ax = sinf(turn), ay = -cosf(turn);
  *along = px * ax + py * ay;
  *across = fabsf(px * ay - py * ax);
}

/* The hull's two ends, from the tank drawn facing north: the rows at least
 * half as wide as the widest (so the thin gun does not count). */
static void measureHull(const Canvas *cv) {
  int widest = 0, first = -1, last = -1;
  int *count = calloc((size_t)cv->h, sizeof(int));
  for (int y = 0; y < cv->h; y++) {
    for (int x = 0; x < cv->w; x++) count[y] += cv->p[(y * cv->w + x) * 4 + 3] > 0.5f;
    if (count[y] > widest) widest = count[y];
  }
  for (int y = 0; y < cv->h; y++)
    if (count[y] * 2 >= widest) {
      if (first < 0) first = y;
      last = y;
    }
  free(count);
  gHullFront = 0.5f - (first + 0.5f) / cv->h;
  gHullBack = 0.5f - (last + 0.5f) / cv->h;
}

/* The hull lighter at the front and darker at the back, on the pixels where
 * `mask` (the tank alone, or NULL for all) is solid. */
static void shadeFacing(Canvas *cv, const Canvas *mask, float turn) {
  for (int y = 0; y < cv->h; y++)
    for (int x = 0; x < cv->w; x++) {
      int i = y * cv->w + x;
      float *q = &cv->p[i * 4];
      if (q[3] <= 0) continue;
      if (mask && mask->p[i * 4 + 3] <= 0.5f) continue;
      float along, across;
      tankAxes(x, y, cv->w, cv->h, turn, &along, &across);
      float t = (along - gHullBack) / (gHullFront - gHullBack); /* 0 back, 1 front */
      float lift = kGlacisLift * smooth01(0.55f, 0.80f, t);
      float deck = 1 - (1 - kDeckDark) * (1 - smooth01(0.22f, 0.46f, t));
      float exhaust = 1 - (1 - kExhaustDark / kDeckDark) * (1 - smooth01(0.05f, 0.12f, t));
      for (int c = 0; c < 3; c++) q[c] = (q[c] + (q[3] - q[c]) * lift) * deck * exhaust;
    }
}

/* The gun at density d: from the turret out to the sprite's edge, at least
 * about a pixel and a half wide, with a wider muzzle at its end. */
/* --look: the gun as wide against the hull as the classic tank's (two
 * pixels of a ten pixel hull at native size), pale with a near-black edge so
 * that it shows on the hull, on grass and on a black road alike, from the
 * turret's middle out past the front to the sprite's edge. The pale core is
 * a whole number of pixels wide at every density; the edge is half a pixel
 * at native size (it shades the pixels beside the core) and a pixel or more
 * above it. */
static const float kGunCore[4] = {0.0625f, 0.03125f, 0.03125f, 0.03125f};   /* half, in squares */
static const float kGunEdge[4] = {0.03125f, 0.03125f, 0.0208f, 0.0234f};
static const float kGunPale[3] = {0.78f, 0.79f, 0.80f};
static const float kGunDark = 0.06f;
#define GUN_FROM 0.0f
#define GUN_TO 0.495f

static void drawWideGun(float *f, int w, int h, int d, const void *ctx) {
  float turn = *(const float *)ctx;
  float core = kGunCore[d - 1], edge = kGunEdge[d - 1];
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float along, across;
      tankAxes(x, y, w, h, turn, &along, &across);
      /* over the hull the edge is a whole pixel at native size too, as the
         classic tank's turret is dark either side of its gun */
      float e = along < gHullFront && d == 1 ? 0.0625f : edge;
      if (along < GUN_FROM - e || along > GUN_TO || across > core + e) continue;
      float *q = &f[(y * w + x) * 4];
      int pale = across < core && along > GUN_FROM && along < GUN_TO - edge;
      for (int c = 0; c < 3; c++) q[c] = pale ? kGunPale[c] : kGunDark;
      q[3] = 1;
    }
}

static void drawGun(float *f, int w, int h, int d, const void *ctx) {
  if (gLook) {
    drawWideGun(f, w, h, d, ctx);
    return;
  }
  float turn = *(const float *)ctx;
  float half = d == 1 ? 0.052f : d == 2 ? 0.036f : 0.026f;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float along, across;
      tankAxes(x, y, w, h, turn, &along, &across);
      int line = along > 0.10f && along < 0.495f && across < half;
      int tip = along > 0.42f && along < 0.495f && across < half * 1.6f;
      if (!line && !tip) continue;
      float *q = &f[(y * w + x) * 4];
      float g = tip ? kMuzzle : kGun;
      q[0] = q[1] = q[2] = g;
      q[3] = 1;
    }
}

/* A transparent sprite: the model, and its shadow on whatever it stands on
 * drawn see-through. With a tank mask (the tank alone at the same place),
 * the tank's facing is drawn on it. */
static void writeStandingT(const Scene3dMesh *m, int w, int h, Place pl, float shadowScale, const char *name,
                           int group, const Canvas *tankMask, int isTank) {
  Canvas cv = cvNew(w, h);
  raster(&cv, m, pl, -1);
  if (isTank && gFacing) shadeFacing(&cv, tankMask, pl.turn);
  if (shadowScale > 0) {
    /* heights for the shadow, the ground at 0 where nothing is drawn */
    Canvas top = cvNew(w, h);
    for (int i = 0; i < w * h; i++) top.z[i] = cv.p[i * 4 + 3] > 0.5f ? cv.z[i] * shadowScale : 0;
    float *mask = castShadows(&top, 0.10f);
    applyShadows(&cv, mask, 1);
    free(mask);
    cvFree(&top);
  }
  if (isTank && gFacing) {
    gDensityFn = drawGun;
    gDensityCtx = &pl.turn;
  }
  put(&cv, name, group);
  gDensityFn = NULL;
  gDensityCtx = NULL;
  cvFree(&cv);
}

static void writeStanding(const Scene3dMesh *m, int w, int h, Place pl, float shadowScale, const char *name,
                          int group) {
  writeStandingT(m, w, h, pl, shadowScale, name, group, NULL, 0);
}

static void writeTanks(void) {
  static const char *kSet[3] = {"self", "good", "evil"};
  const uint8_t *side[3] = {kSideSelf, kSideGood, kSideEvil};
  for (int s = 0; s < 3; s++) {
    Scene3dMesh tank, onBoat;
    scene3dMeshInit(&tank);
    scene3dMeshInit(&onBoat);
    if (!scene3dModelTank(&tank, side[s]) || !scene3dModelTankOnBoat(&onBoat, side[s])) {
      printf("2d: the tank models did not build\n");
      gFailures++;
    }
    if (s == 0) {
      Canvas north = cvNew(TS, TS);
      raster(&north, &tank, placeAt(0.5f, 0.5f, kTankFit, 0), -1);
      measureHull(&north);
      cvFree(&north);
    }
    for (int f = 0; f < 16; f++) {
      float turn = f * 22.5f * DEG;
      char name[40];
      snprintf(name, sizeof name, "tank_%s_%02d", kSet[s], f);
      /* shadows cast as by something half as tall, so they stay inside
         the sprite */
      writeStandingT(&tank, TS, TS, placeAt(0.5f, 0.5f, kTankFit, turn), 0.5f, name, G_TANK, NULL, 1);
      snprintf(name, sizeof name, "tank_%sboat_%02d", kSet[s], f);
      Place pb = placeAt(0.5f, 0.5f, kTankFit, turn);
      /* on its boat only the tank takes the facing: the tank alone, drawn
         at the same place, says which pixels are the tank's */
      Canvas alone = cvNew(TS, TS);
      raster(&alone, &tank, pb, -1);
      writeStandingT(&onBoat, TS, TS, pb, 0.5f, name, G_TANKBOAT, &alone, 1);
      cvFree(&alone);
    }
    scene3dMeshFree(&tank);
    scene3dMeshFree(&onBoat);
  }
}

/* A pillbox's sixteen pictures, armour 0 (dead) to 15 (whole), must each
 * look plainly different at native size. The built-in model's own damage
 * (a wall piece sinking to a stump every two steps or so, the concrete
 * scorching, the cap shrinking) changes too little from one to the next
 * seen from straight above, so the sprites add to it, one of two ways
 * (--pills), as the Miniature skin's do:
 *   A  the damage made bold: the wall's eight pieces broken one by one in
 *      the order the 3D view drops them, each first cracked (darker, split
 *      by a black crack) and then gone (a burnt-out hole, nearly black,
 *      with a few lumps of rubble), the concrete darker the weaker the
 *      pillbox is. The team-coloured footing and cap stay.
 *   B  a gauge on the team-coloured footing that empties as the armour
 *      goes: clockwise from north, the share of the ring still bright is
 *      the armour left; the rest is dark. The model's own damage is
 *      underneath, unchanged.
 *   AB both: A's damage first, then B's gauge on the footing (A stops at
 *      the wall, so the footing it leaves is the gauge's to draw on).
 *   0  the pillboxes as they were.
 * gPills holds 'A', 'B', '0', or 'C' for AB. */
static char gPills = 'A';

/* The model's measures (scene3d_models.c scene3dModelPill): the wall's
 * corners 0.37 out, the footing 0.50 out at the ground and 0.46 at its top,
 * the cap 0.24 out at its foot less 0.07 for full damage; flat sides face
 * the compass points, so a radius r has its flat sides r cos 22.5 out. */
#define OCT_FLAT 0.92388f
static const float kWallR = 0.37f * OCT_FLAT;
/* the 3D view's order (scene3dModelPillWallTop kTurn): piece p goes
   kTurn[p]th; kGoes is the inverse, the piece that goes nth */
static const int kGoes[8] = {2, 6, 0, 5, 3, 7, 1, 4};

/* How far out (px, py) is on an octagon with flat sides to the compass. */
static float octDist(float px, float py) {
  float ax = fabsf(px), ay = fabsf(py);
  float d = ax > ay ? ax : ay;
  float g = (ax + ay) * 0.70711f;
  return d > g ? d : g;
}

/* The wall piece (px, py) is over: piece i runs between corners i and i + 1,
 * which are at 22.5 + 45 i degrees clockwise from east (seen from above,
 * v down), and its middle angle off that piece's middle. */
static int wallPiece(float px, float py, float *off) {
  float ang = atan2f(py, px) / DEG; /* clockwise from east */
  float k = (ang - 22.5f) / 45.0f;
  int i = ((int)floorf(k) % 8 + 8) % 8;
  if (off) *off = (k - floorf(k) - 0.5f) * 45.0f * DEG;
  return i;
}

#ifndef CAP_BITE
#define CAP_BITE 0.025f
#endif
#ifndef CRACK_K
#define CRACK_K 0.58f
#endif
static void pillDamageA(Canvas *cv, const Canvas *whole, int armour) {
  int hits = 15 - armour;
  int gone = armour == 0 ? 8 : hits / 2, cracked = armour == 0 ? 0 : hits % 2;
  float hurt = hits / 15.0f;
  float capR = (0.24f - 0.07f * hurt) * OCT_FLAT + 0.004f;
  int goneMask = 0, crackPiece = -1;
  for (int n = 0; n < gone; n++) goneMask |= 1 << kGoes[n];
  if (cracked) crackPiece = kGoes[gone];
  for (int y = 0; y < cv->h; y++)
    for (int x = 0; x < cv->w; x++) {
      int i = y * cv->w + x;
      float *q = &cv->p[i * 4];
      if (q[3] <= 0) continue;
      float u = (x + 0.5f) / cv->w, v = (y + 0.5f) / cv->h, px = u - 0.5f, py = v - 0.5f;
      float od = octDist(px, py);
      if (od >= kWallR || od < capR - CAP_BITE) continue;
      float off;
      int piece = wallPiece(px, py, &off);
      /* a piece gone takes the cap's foot beside it too */
      if (od < capR && !(goneMask & (1 << piece))) continue;
      if (!(goneMask & (1 << piece))) {
        /* a piece still standing is the whole pillbox's, whatever the
           model has sunk by now (it sinks them a step or so sooner) */
        memcpy(q, &whole->p[i * 4], sizeof(float) * 4);
        cv->z[i] = whole->z[i];
        cv->sun[i] = whole->sun[i];
      }
      float k = 1 - 0.30f * hurt; /* darker the weaker */
      if (goneMask & (1 << piece)) {
        /* gone: a burnt-out hole, nearly black, a few dull lumps in it */
        float lump = sqn(u, v, 11, 97 + piece);
        k = 0.10f + 0.06f * sqn(u, v, 23, 91);
        if (lump > 0.78f) k = 0.26f;
      } else if (piece == crackPiece) {
        /* cracked: scorched dark, split by a black crack that wanders */
        float r = sqrtf(px * px + py * py);
        float wander = 0.06f * sinf(r * 47.0f + piece);
        float split = smooth01(0.13f, 0.07f, fabsf(off + wander));
        k = CRACK_K * (1 - 0.80f * split);
      }
      for (int c = 0; c < 3; c++) q[c] *= k;
    }
}

static void pillGaugeB(Canvas *cv, int armour) {
  float share = armour / 15.0f;
  /* soft over about a canvas pixel along the ring */
  float edge = 0.8f / (2 * PI * 0.42f * cv->w);
  for (int y = 0; y < cv->h; y++)
    for (int x = 0; x < cv->w; x++) {
      float *q = &cv->p[(y * cv->w + x) * 4];
      if (q[3] <= 0.02f) continue;
      float px = (x + 0.5f) / cv->w - 0.5f, py = (y + 0.5f) / cv->h - 0.5f;
      float od = octDist(px, py);
      float ring = smooth01(kWallR - 0.004f, kWallR + 0.010f, od);
      if (ring <= 0) continue;
      float t = atan2f(px, -py) / (2 * PI); /* 0 north, clockwise */
      if (t < 0) t += 1;
      float lit = armour >= 15 ? 1 : armour <= 0 ? 0 : smooth01(share + edge, share - edge, t);
      for (int c = 0; c < 3; c++) {
        float bright = fminf(q[c] * 1.18f + 0.04f * q[3], q[3]);
        float dark = q[c] * 0.30f;
        float g = mixf(dark, bright, lit);
        q[c] = mixf(q[c], g, ring);
      }
    }
}

static void writePills(void) {
  Plain grass = {P_GRASS};
  /* the order the pieces go in is the 3D view's own */
  for (int n = 0; n < 8; n++)
    if (scene3dModelPillWallTop(kGoes[n], n / 8.0f) < SCENE3D_PILL_HEIGHT ||
        scene3dModelPillWallTop(kGoes[n], (n + 1) / 8.0f) > 0.15f) {
      printf("2d: pillbox piece %d is not the %dth to go in the 3D view\n", kGoes[n], n);
      gFailures++;
    }
  for (int s = 0; s < 2; s++) {
    const uint8_t *side = s ? kSideEvil : kSideGood;
    Scene3dMesh wm;
    scene3dMeshInit(&wm);
    scene3dModelPill(&wm, side, 0);
    Canvas whole = cvNew(TS, TS);
    raster(&whole, &wm, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
    scene3dMeshFree(&wm);
    for (int armour = 0; armour < 16; armour++) {
      Scene3dMesh m;
      scene3dMeshInit(&m);
      scene3dModelPill(&m, side, SCENE3D_PILL_DAMAGE_MAX - armour);
      Canvas obj = cvNew(TS, TS), cv = cvNew(TS, TS);
      raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
      if (gPills == 'A' || gPills == 'C') pillDamageA(&obj, &whole, armour);
      if (gPills == 'B' || gPills == 'C') pillGaugeB(&obj, armour);
      cvGround(&cv, plainAt, &grass);
      char name[40];
      snprintf(name, sizeof name, "pillbox_%s_%02d", s ? "evil" : "good", armour);
      finishGround(&cv, &obj, name, G_PILL, NULL);
      if (s && armour == 15) put(&cv, "pillbox_evil15", G_PILL);
      cvFree(&obj);
      cvFree(&cv);
      scene3dMeshFree(&m);
    }
    cvFree(&whole);
  }
}

/* The base with a square pad and a square middle where the built-in base has
 * round ones, so that it is not taken for a pillbox of the same colour. A
 * Scene3dGltfBuilder, for writeBaseModel. */
static bool squareBase(Scene3dMesh *m, const uint8_t colour[4], void *ctx) {
  static const Scene3dGltfShade kPad = {SCENE3D_GLTF_SHADE_DARK, 100, 0.10f};
  static const Scene3dGltfShade kMiddle = {SCENE3D_GLTF_SHADE_LIGHT, 620, 0.62f};
  const float r2 = 1.41421356f, turn = 0.78539816f; /* a four-sided round one is a square on its corner */
  uint8_t pad[4] = {0, 0, 0, 255}, middle[4] = {0, 0, 0, 255};
  uint32_t keep = 0;
  (void)ctx;
  if (!scene3dModelBase(m, colour)) return false;
  /* the built-in base without its round pad: what is low and inside the kerb */
  for (uint32_t i = 0; i + 2 < m->indexCount; i += 3) {
    int round = 1;
    for (int k = 0; k < 3; k++) {
      const float *p = m->verts[m->indices[i + k]].pos;
      if (fabsf(p[0]) > 0.40f || fabsf(p[2]) > 0.40f || p[1] > 0.0401f) round = 0;
    }
    if (round) continue;
    for (int k = 0; k < 3; k++) m->indices[keep++] = m->indices[i + k];
  }
  m->indexCount = keep;
  /* and without the corners nothing is drawn from any more */
  uint32_t kept = 0;
  for (uint32_t v = 0; v < m->vertCount; v++) {
    int used = 0;
    for (uint32_t i = 0; i < keep; i++)
      if (m->indices[i] == v) {
        m->indices[i] = kept;
        used = 1;
      }
    if (used) m->verts[kept++] = m->verts[v];
  }
  m->vertCount = kept;
  scene3dGltfShadeApply(&kPad, colour, pad);
  scene3dGltfShadeApply(&kMiddle, colour, middle);
  /* The squares are a hair off the middle, or the rasteriser below misses the
     point where the corners of their triangles meet on it. */
  return scene3dMeshAddFrustum(m, 0.0007f, 0.0004f, 0.0f, 0.025f, 0.35f * r2, 0.335f * r2, 4, turn, pad,
                               SCENE3D_CAP_END) &&
         scene3dMeshAddFrustum(m, 0.0007f, 0.0004f, 0.025f, 0.04f, 0.15f * r2, 0.14f * r2, 4, turn, middle,
                               SCENE3D_CAP_END);
}

/* 3d/base.glb, the skin's one 3D model: the same base for the 3D view. */
static void writeBaseModel(const char *skin) {
  char path[1200];
  Scene3dGltfTeam team;
  Scene3dMesh m;
  memset(&team, 0, sizeof team);
  scene3dMeshInit(&m);
  snprintf(path, sizeof path, "%s/3d", skin);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/3d/base.glb", skin);
  if (!scene3dGltfFindTeam(&team, &m, squareBase, NULL, kScene3dGltfTeamColour) ||
      !scene3dGltfWriteFile(path, &m, &team, "base")) {
    printf("2d: could not write %s\n", path);
    gFailures++;
  }
  scene3dGltfTeamFree(&team);
  scene3dMeshFree(&m);
}

static void writeBases(void) {
  static const char *kName[3] = {"base_good", "base_evil", "base_neutral"};
  const uint8_t *side[3] = {kSideGood, kSideEvil, kSideNeutral};
  Plain pad = {P_PAD};
  for (int s = 0; s < 3; s++) {
    Scene3dMesh m;
    scene3dMeshInit(&m);
    if (!squareBase(&m, side[s], NULL)) gFailures++;
    Canvas obj = cvNew(TS, TS), cv = cvNew(TS, TS);
    raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
    cvGround(&cv, plainAt, &pad);
    finishGround(&cv, &obj, kName[s], G_BASE, NULL);
    cvFree(&obj);
    cvFree(&cv);
    scene3dMeshFree(&m);
  }
}

/* boat0..7: the bow points away from the land the game found beside it,
 * turned as the ground builder turns a moored boat (boatHeading). The boat
 * is a square long, so it is drawn a little under its size to fit. */
static const float kBoatFit = 0.92f;

static void writeBoats(void) {
  static const float kHeading[8] = {0, 180, 90, 270, 45, 135, 225, 315};
  static const char *kHood[8] = {"WWWWW...", "...WWWWW", "WWW.WWWW", "WWWW.WWW",
                                 "WWW.WW..", "....WWWW", "...W.WWW", "WWWW.W.."};
  static const int kTile[8] = {BOAT_0, BOAT_1, BOAT_2, BOAT_3, BOAT_4, BOAT_5, BOAT_6, BOAT_7};
  Scene3dMesh m;
  scene3dMeshInit(&m);
  scene3dModelBoat(&m);
  for (int k = 0; k < 8; k++) {
    BYTE n[8];
    for (int i = 0; i < 8; i++) n[i] = kHood[k][i] == 'W' ? RIVER : GRASS;
    char name[16];
    snprintf(name, sizeof name, "boat%d", k);
    expectPiece(name, screenCalcBoat, n, kTile[k]);
    Canvas obj = cvNew(TS, TS), cv = cvNew(TS, TS);
    Place pl = placeAt(0.5f, 0.5f, kBoatFit, kHeading[k] * DEG);
    pl.lift = -0.10f; /* moored at the water's level */
    raster(&obj, &m, pl, -1);
    /* the bank along the land the game found beside it; boat1 also stands
       for a boat in open water, so it has none */
    WaterPiece wp;
    memset(&wp, 0, sizeof wp);
    if (k != 1) wp.e = edgesOf(n, RIVER, 0);
    cvGround(&cv, riverAt, &wp);
    if (k == 0) noteMean("Boat", &obj); /* the boat alone, not the water */
    finishGround(&cv, &obj, name, G_BOAT, NULL);
    cvFree(&obj);
    cvFree(&cv);
  }
  scene3dMeshFree(&m);
}

static void writeMine(void) {
  Scene3dMesh m;
  scene3dMeshInit(&m);
  scene3dModelMine(&m);
  writeStanding(&m, TS, TS, placeAt(0.5f, 0.5f, 1.0f, 0), 1.0f, "mine", G_MINE);
  scene3dMeshFree(&m);
}

/* The builder's walk: the model's stride (a leg 0.045 ahead and the other
 * 0.04 behind) is a pixel's width at 3 x 4, so the two walking frames would
 * be the same; it is drawn longer, the legs and the arms that swing against
 * them moved this much further. */
static const float kStride = 0.050f;

static void strideOut(Scene3dMesh *m, int pose) {
  if (pose != SCENE3D_BUILDER_WALK_A && pose != SCENE3D_BUILDER_WALK_B) return;
  for (uint32_t i = 0; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    const uint8_t *c = v->rgba;
    int leg = (c[0] == 40 && c[1] == 36 && c[2] == 34) || (c[0] == 62 && c[1] == 96 && c[2] == 44);
    int arm = c[0] == 78 && c[1] == 118 && c[2] == 52;
    if (!leg && !arm) continue;
    int left = v->pos[0] < 0;
    int ahead = (pose == SCENE3D_BUILDER_WALK_A) == left;
    float move = ahead ? -kStride : kStride;
    v->pos[2] += leg ? move : -move * 0.8f;
  }
}

/* --look: the builder drawn by hand, pixel by pixel at each size, filling the
 * whole 3 x 4 box the game gives him as the classic skin's builder does (the
 * model seen from straight above is a red cap and two arms under two pixels
 * across). A standing figure, front on: the model's red cap, a cream jacket
 * and green trousers, ringed in near black so he reads on grass, road,
 * paving, rubble, forest and water alike. The three frames are the classic
 * skin's walk: legs apart, then the left leg out, then the right.
 *   K outline  H cap  h cap shade  F face, hands  J jacket  L jacket lit
 *   j jacket shade  P trousers */
static const struct { char key; uint8_t c[3]; } kBuilderPal[] = {
  {'K', {16, 16, 16}},    {'H', {222, 44, 34}},   {'h', {158, 26, 20}},   {'F', {250, 204, 164}},
  {'J', {242, 236, 218}}, {'L', {255, 255, 248}}, {'j', {192, 182, 156}}, {'P', {86, 140, 58}},
};
#define B4_TOP                                                                                              \
  "....KKKK....", "...KHHHHK...", "..KHHHHHhK..", "..KKFFFFKK..", "...KFFFFK...", ".KKJJJJJJKK.",          \
      "KLLJJJJJJjjK", "KLJJJJJJJJjK", "KFKJJJJJJKFK", "KKKJJJJJjKKK", "..KPPPPPPK..", "..KPPKKPPK.."
#define B3_TOP                                                                                              \
  "...KKK...", "..KHHhK..", ".KHHHHhK.", "..KFFFK..", ".KKJJJKK.", "KLJJJJJjK", "KLJJJJJjK", "KFKJJJKFK", \
      ".KKPPPKK.", ".KPPKPPK."
#define B2_TOP ".KHHK.", ".KFFK.", "KLJJjK", "KJJJJK", "KJJJjK", ".KPPK."
static const char *const kBuilder1[3][4] = {
  {".H.", "JJJ", ".P.", "P.P"}, {".H.", "JJJ", "PP.", "..P"}, {".H.", "JJJ", ".PP", "P.."}};
static const char *const kBuilder2[3][8] = {{B2_TOP, "KPKKPK", "KK..KK"},
                                            {B2_TOP, "KPKPK.", "KK.KK."},
                                            {B2_TOP, ".KPKPK", ".KK.KK"}};
static const char *const kBuilder3[3][12] = {{B3_TOP, "KPPK.KPPK", "KKKK.KKKK"},
                                             {B3_TOP, "KPPKKPPK.", "KKK..KKK."},
                                             {B3_TOP, ".KPPKKPPK", ".KKK..KKK"}};
static const char *const kBuilder4[3][16] = {
  {B4_TOP, ".KPPK..KPPK.", ".KPPK..KPPK.", "KKKKK..KKKKK", "KKKKK..KKKKK"},
  {B4_TOP, ".KPPK.KPPK..", ".KPPK.KPPK..", "KKKKKKKKKK..", "KKKKKKKKKK.."},
  {B4_TOP, "..KPPK.KPPK.", "..KPPK.KPPK.", "..KKKKKKKKKK", "..KKKKKKKKKK"}};

static void writeBuilderPixels(int frame) {
  char name[16];
  snprintf(name, sizeof name, "lgm_frame%d", frame);
  for (int d = 1; d <= 4; d++) {
    int w = LGM_WIDTH * d, h = LGM_HEIGHT * d;
    const char *const *rows = d == 1 ? kBuilder1[frame] : d == 2 ? kBuilder2[frame]
                            : d == 3 ? kBuilder3[frame] : kBuilder4[frame];
    uint8_t *out = calloc((size_t)w * h * 4, 1);
    for (int y = 0; y < h; y++) {
      if ((int)strlen(rows[y]) != w) {
        printf("2d: %s row %d at %dx is not %d wide\n", name, y, d, w);
        gFailures++;
        continue;
      }
      for (int x = 0; x < w; x++) {
        char ch = rows[y][x];
        if (ch == '.') continue;
        for (size_t k = 0; k < sizeof kBuilderPal / sizeof kBuilderPal[0]; k++)
          if (kBuilderPal[k].key == ch) {
            memcpy(&out[(y * w + x) * 4], kBuilderPal[k].c, 3);
            out[(y * w + x) * 4 + 3] = 255;
          }
      }
    }
    char path[1200];
    if (d == 1) snprintf(path, sizeof path, "%s/%s.png", gOut, name);
    else snprintf(path, sizeof path, "%s/%s@%dx.png", gOut, name, d);
    if (!stbi_write_png(path, w, h, 4, out, w * 4)) {
      printf("2d: %s: write failed\n", path);
      gFailures++;
    } else {
      gWrote++;
    }
    free(out);
  }
  if (gDoneCount < MAX_DONE) snprintf(gDone[gDoneCount++], 40, "%s", name);
  gGroupCount[G_LGM]++;
}

/* --look: the parachute as wide as the classic skin's (14 pixels of 16), and
 * ringed in near black a pixel wide at every size: chuteDist holds each
 * canvas pixel's distance from the canopy, out to 2 K2. */
static const float kChuteFit = 1.45f;
static float *chuteDist;

static void drawChuteRing(float *f, int w, int h, int d, const void *ctx) {
  (void)ctx;
  float r = 1.5f * K2 / d; /* a whole pixel or more, wherever the edge falls */
  for (int i = 0; i < w * h; i++) {
    if (chuteDist[i] <= 0 || chuteDist[i] > r) continue;
    float *q = &f[i * 4];
    q[0] = q[1] = q[2] = 16 / 255.0f;
    q[3] = 1;
  }
}

static void writeChuteLook(const Scene3dMesh *m) {
  Canvas cv = cvNew(TS, TS);
  raster(&cv, m, placeAt(0.5f, 0.5f, kChuteFit, 0), -1);
  chuteDist = malloc(sizeof(float) * TS * TS);
  for (int y = 0; y < TS; y++)
    for (int x = 0; x < TS; x++) {
      float best = cv.p[(y * TS + x) * 4 + 3] > 0.5f ? 0 : 1e9f;
      for (int dy = -2 * K2; dy <= 2 * K2 && best > 0; dy++)
        for (int dx = -2 * K2; dx <= 2 * K2; dx++) {
          int xx = x + dx, yy = y + dy;
          if (xx < 0 || yy < 0 || xx >= TS || yy >= TS || cv.p[(yy * TS + xx) * 4 + 3] <= 0.5f) continue;
          float e = sqrtf((float)(dx * dx + dy * dy));
          if (e < best) best = e;
        }
      chuteDist[y * TS + x] = best;
    }
  /* a lower shadow than the small chute's, so it stays inside the square */
  Canvas top = cvNew(TS, TS);
  for (int i = 0; i < TS * TS; i++) top.z[i] = cv.p[i * 4 + 3] > 0.5f ? cv.z[i] * 0.25f : 0;
  float *mask = castShadows(&top, 0.10f);
  applyShadows(&cv, mask, 1);
  free(mask);
  cvFree(&top);
  gDensityFn = drawChuteRing;
  gDensityCtx = NULL;
  put(&cv, "lgm_helicopter", G_LGM);
  gDensityFn = NULL;
  free(chuteDist);
  chuteDist = NULL;
  cvFree(&cv);
}

static void writeBuilder(void) {
  static const int kPoses[3] = {SCENE3D_BUILDER_STAND, SCENE3D_BUILDER_WALK_A, SCENE3D_BUILDER_WALK_B};
  if (gLook) {
    for (int i = 0; i < 3; i++) writeBuilderPixels(i);
    Scene3dMesh chute;
    scene3dMeshInit(&chute);
    scene3dModelBuilderPose(&chute, kBuilderPlain, true, SCENE3D_BUILDER_STAND);
    writeChuteLook(&chute);
    scene3dMeshFree(&chute);
    return;
  }
  int w = LGM_WIDTH * K2, h = LGM_HEIGHT * K2;
  for (int i = 0; i < 3; i++) {
    Scene3dMesh m;
    scene3dMeshInit(&m);
    scene3dModelBuilderPose(&m, kBuilderPlain, false, kPoses[i]);
    strideOut(&m, kPoses[i]);
    /* his own size: the 3 x 4 sprite is 0.19 by 0.25 of a square */
    Place pl = {w / 2.0f, h / 2.0f, (float)TS, 0, 0};
    char name[16];
    snprintf(name, sizeof name, "lgm_frame%d", i);
    writeStanding(&m, w, h, pl, 0, name, G_LGM);
    scene3dMeshFree(&m);
  }
  Scene3dMesh chute;
  scene3dMeshInit(&chute);
  scene3dModelBuilderPose(&chute, kBuilderPlain, true, SCENE3D_BUILDER_STAND);
  writeStanding(&chute, TS, TS, placeAt(0.5f, 0.5f, 1.0f, 0), 0.5f, "lgm_helicopter", G_LGM);
  scene3dMeshFree(&chute);
}

/* A shell in flight: the 3D shell (its case, dark nose, glowing tail and
 * the start of its trail of smoke) turned each of the sixteen ways and drawn
 * into that direction's own box, its nose at the front of the box. */
static void writeShells(void) {
  Scene3dMesh m;
  scene3dMeshInit(&m);
  scene3dModelShell(&m);
  for (int d = 0; d < 16; d++) {
    char name[16];
    snprintf(name, sizeof name, "shell_%02d", d);
    const TileMapEntry *e = tileEntry(name);
    int w = e->width * K2, h = e->height * K2;
    float a = d * 22.5f * DEG, dx = sinf(a), dy = -cosf(a);
    float reach = 0.5f * (fabsf(dx) * w + fabsf(dy) * h) / TS; /* centre to box edge, squares */
    const float scale = 0.85f;
    /* the nose (0.17 ahead of the model's middle) just inside the front */
    float shift = reach - 0.17f * scale - 0.01f;
    Place pl = {w / 2.0f + dx * shift * TS, h / 2.0f + dy * shift * TS, scale * TS, a, 0};
    writeStanding(&m, w, h, pl, 0, name, G_SHELL);
  }
  scene3dMeshFree(&m);
}

/* explosion1..8 are the 3D view's explosion stages 0..7 seen from above,
 * drawn at 0.6 of their size and faded out towards the sprite's edge, since
 * the burst's ring runs out to nearly a square from its middle. */
static void writeExplosions(void) {
  for (int k = 0; k < 8; k++) {
    Scene3dMesh m;
    scene3dMeshInit(&m);
    scene3dModelExplosion(&m, k);
    Canvas cv = cvNew(TS, TS);
    raster(&cv, &m, placeAt(0.5f, 0.5f, 0.60f, 0), -1);
    for (int y = 0; y < TS; y++)
      for (int x = 0; x < TS; x++) {
        float r = hypotf(x + 0.5f - TS / 2.0f, y + 0.5f - TS / 2.0f) / TS;
        float f = smooth01(0.5f, 0.42f, r);
        for (int c = 0; c < 4; c++) cv.p[(y * TS + x) * 4 + c] *= f;
      }
    char name[16];
    snprintf(name, sizeof name, "explosion%d", k + 1);
    put(&cv, name, G_EXPL);
    cvFree(&cv);
    scene3dMeshFree(&m);
  }
}

/* ------------------------------------------------------------------ */
/* Ground pieces                                                       */
/* ------------------------------------------------------------------ */

/* The square whose hashed rubble and stumps the 3D view would draw. */
#define SAMPLE_MX 37
#define SAMPLE_MY 52

/* addRubbleBlocks: seven small blocks of broken wall, turned and sized by
 * the square. */
static void rubbleBlocks(Scene3dMesh *out) {
  static const uint8_t kBlock[3][3] = {{150, 104, 80}, {156, 150, 142}, {118, 100, 88}};
  /* --look: twice as many, so the square reads as rough at its smallest */
  int blocks = gLook ? 14 : 7;
  for (int b = 0; b < blocks; b++) {
    uint32_t hb = hashSquare(SAMPLE_MX, SAMPLE_MY, 211u + (uint32_t)b);
    float fx = 0.14f + 0.72f * hashUnit(hb), fz = 0.14f + 0.72f * hashUnit(hb >> 7);
    float half = 0.05f + 0.07f * hashUnit(hb >> 13), tall = 0.05f + 0.11f * hashUnit(hb >> 3);
    float shade = 0.9f + 0.2f * hashUnit(hb >> 17);
    uint8_t col[4] = {(uint8_t)fminf(255, kBlock[b % 3][0] * shade), (uint8_t)fminf(255, kBlock[b % 3][1] * shade),
                      (uint8_t)fminf(255, kBlock[b % 3][2] * shade), 255};
    float lo[3] = {-half, 0, -half * 0.7f}, hi[3] = {half, tall, half * 0.7f};
    Scene3dMesh one;
    scene3dMeshInit(&one);
    scene3dMeshAddBox(&one, lo, hi, col, SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
    scene3dMeshAppendAt(out, &one, fx - 0.5f, 0, fz - 0.5f, hashUnit(hb >> 9) * PI, 1.0f, NULL);
    scene3dMeshFree(&one);
  }
}

/* The painted crater (addSoftFull with paint.crater): the square's grid of
 * five places each way at 0, 0.18, 0.5, 0.82 and 1; the inner ring's corners
 * the lip, level, its sides falling to the middle, the deepest; coloured as
 * softSolidColour colours it, a ring of thrown-up earth round a dish that
 * darkens to its middle; ground, lit by its slopes.
 *
 * `open` is the sides another crater joins this one on (1 above, 2 below,
 * 4 left, 8 right, as screencalc.c's crater pieces): towards each of them
 * the dish runs on at its full depth to the square's side, as craters side
 * by side are one hollow in the 3D view, and the earth's colour runs on with
 * it, so the next piece carries on the same dish. A side's places and
 * colours depend only on the place along that side and on the openings
 * either side of it, so pieces that meet on an open side meet exactly.
 * With nothing open it is the lone crater. */
static void craterMeshOpen(Scene3dMesh *out, int open) {
  static const float kAt[5] = {0.0f, 0.18f, 0.5f, 0.82f, 1.0f};
  /* How far into the dish each place is along one way: 0 the square's side,
     1 the lip's slope, 2 the bottom; a way open at that end is the bottom
     out to the side. */
  int lvX[5], lvZ[5];
  int openL = (open & 4) != 0, openR = (open & 8) != 0, openA = (open & 1) != 0, openB = (open & 2) != 0;
  for (int k = 0; k < 5; k++) {
    lvX[k] = lvZ[k] = k == 2 ? 2 : (k == 1 || k == 3) ? 1 : 0;
    if ((k < 2 && openL) || (k > 2 && openR)) lvX[k] = 2;
    if ((k < 2 && openA) || (k > 2 && openB)) lvZ[k] = 2;
  }
  float pos[5][5][3];
  uint8_t col[5][5][4];
  for (int i = 0; i < 5; i++)
    for (int j = 0; j < 5; j++) {
      float fx = kAt[i], fz = kAt[j], y = 0;
      int a = lvX[i], b = lvZ[j];
      if (a > 0 && b > 0) {
        /* the lone crater's places inside the square have their own small
           depth; a joined piece's have none, so that the hollow's floor
           runs on level from one piece to the next */
        float own = (open == 0 && i > 0 && i < 4 && j > 0 && j < 4)
                        ? 0.03f * hashUnit(hashSquare(SAMPLE_MX, SAMPLE_MY, 103u + (uint32_t)(i * 7 + j)))
                        : 0.0f;
        y = a == 2 && b == 2 ? -0.20f - own : a == 2 || b == 2 ? -0.11f - own : -0.01f - own;
      }
      pos[i][j][0] = fx - 0.5f;
      pos[i][j][1] = y;
      pos[i][j][2] = fz - 0.5f;
      int insideX = (fx > 0.01f && fx < 0.99f) || (fx <= 0.01f && openL) || (fx >= 0.99f && openR);
      int insideZ = (fz > 0.01f && fz < 0.99f) || (fz <= 0.01f && openA) || (fz >= 0.99f && openB);
      /* the distance from the dish's middle counts only across the ways
         the dish is closed in */
      float ex = ((fx < 0.5f && openL) || (fx > 0.5f && openR)) ? 0.0f : fx - 0.5f;
      float ez = ((fz < 0.5f && openA) || (fz > 0.5f && openB)) ? 0.0f : fz - 0.5f;
      for (int k = 0; k < 3; k++) {
        /* a square's corners take the average of the four squares round
           them: a crater among grass is mostly grass at its edge */
        float c = 0.25f * G.crater[k] + 0.75f * G.grass[k];
        if (insideX && insideZ) {
          float o = sqrtf(ex * ex + ez * ez) / 0.45f;
          float in = o >= 1 ? 0 : 1 - o;
          float earth = G.craterRim[k] + (G.craterFloor[k] - G.craterRim[k]) * sqrtf(in);
          c += (earth - c) * 0.92f;
        }
        col[i][j][k] = (uint8_t)(c + 0.5f);
      }
      col[i][j][3] = 255;
    }
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      /* two triangles, each lit by its own face */
      int tri[2][3][2] = {{{i, j}, {i, j + 1}, {i + 1, j + 1}}, {{i, j}, {i + 1, j + 1}, {i + 1, j}}};
      for (int t = 0; t < 2; t++) {
        const float *a = pos[tri[t][0][0]][tri[t][0][1]], *b = pos[tri[t][1][0]][tri[t][1][1]],
                    *c = pos[tri[t][2][0]][tri[t][2][1]];
        float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float nrm[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        float len = sqrtf(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
        if (nrm[1] < 0) len = -len;
        scene3dMeshReserve(out, 3, 3);
        for (int k = 0; k < 3; k++) {
          Scene3dVertex *v = &out->verts[out->vertCount];
          const float *p = pos[tri[t][k][0]][tri[t][k][1]];
          memcpy(v->pos, p, sizeof v->pos);
          for (int q = 0; q < 3; q++) v->normal[q] = nrm[q] / len;
          v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
          v->tag[0] = SCENE3D_MATERIAL_GROUND;
          v->tag[1] = 0;
          memcpy(v->rgba, col[tri[t][k][0]][tri[t][k][1]], 4);
          out->indices[out->indexCount++] = out->vertCount++;
        }
      }
    }
}

static void craterMesh(Scene3dMesh *out) { craterMeshOpen(out, 0); }

/* addHalfBuilding: four stumps of wall, each a quarter of the square, of
 * different heights, one down to a heap; their tops are ground in the half
 * wall's top colour. */
static void halfBuildingMesh(Scene3dMesh *out) {
  int fallen = (int)(hashSquare(SAMPLE_MX, SAMPLE_MY, 31u) & 3u);
  for (int q = 0; q < 4; q++) {
    uint32_t hq = hashSquare(SAMPLE_MX, SAMPLE_MY, 37u + (uint32_t)q);
    float fx0 = (q & 1) ? 0.5f : 0.0f, fz0 = (q & 2) ? 0.5f : 0.0f;
    float top = q == fallen ? 0.07f + 0.06f * hashUnit(hq) : SCENE3D_HALF_WALL_HEIGHT - 0.20f + 0.40f * hashUnit(hq);
    float shade = 0.90f + 0.16f * hashUnit(hq >> 8);
    uint8_t side[4], cap[4];
    for (int k = 0; k < 3; k++) {
      side[k] = (uint8_t)fminf(255, (gLook ? G.wall[k] : G.halfWall[k]) * shade);
      /* --look: the stumps are the wall's own stone, a little darker */
      cap[k] = (uint8_t)fminf(255, (gLook ? G.wallTop[k] * 0.80f : G.halfWallTop[k]) * shade);
    }
    side[3] = cap[3] = 255;
    float lo[3] = {fx0 - 0.5f, 0, fz0 - 0.5f}, hi[3] = {fx0, top, fz0};
    if (gLook) {
      /* apart from each other, with rubble between and round them */
      float in = 0.045f + 0.03f * hashUnit(hq >> 4), out = 0.07f;
      lo[0] += (q & 1) ? in : out;
      hi[0] -= (q & 1) ? out : in;
      lo[2] += (q & 2) ? in : out;
      hi[2] -= (q & 2) ? out : in;
    }
    uint32_t first = out->vertCount;
    scene3dMeshAddBox(out, lo, hi, side, SCENE3D_FACE_SIDES);
    scene3dMeshSetMaterial(out, first, SCENE3D_MATERIAL_MASONRY);
    first = out->vertCount;
    scene3dMeshAddBox(out, lo, hi, cap, SCENE3D_FACE_UP);
    scene3dMeshSetMaterial(out, first, SCENE3D_MATERIAL_GROUND);
  }
}

/* --look: the half wall's stumps broken. Their sides bitten into by a
 * ragged amount, a crack across their tops, and a dark edge round each, so
 * that from above they read as wall knocked down and not as a paler wall. */
static void breakStumps(Canvas *obj) {
  int w = obj->w, h = obj->h;
  unsigned char *solid = calloc((size_t)w * h, 1);
  for (int i = 0; i < w * h; i++) solid[i] = obj->p[i * 4 + 3] > 0.5f && obj->z[i] > 0.03f;
  int R = (int)(0.10f * TS);
  float *dist = malloc(sizeof(float) * w * h);
  /* how far each pixel is from the other kind (solid or not), up to R */
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int me = solid[y * w + x];
      float best = (float)R;
      for (int dy = -R; dy <= R; dy++) {
        int yy = y + dy;
        if (yy < 0 || yy >= h) continue;
        for (int dx = -R; dx <= R; dx++) {
          int xx = x + dx;
          if (xx < 0 || xx >= w) continue;
          if (solid[yy * w + xx] == me) continue;
          float d = sqrtf((float)(dx * dx + dy * dy));
          if (d < best) best = d;
        }
      }
      dist[y * w + x] = best / TS;
    }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int i = y * w + x;
      float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
      float *q = &obj->p[i * 4];
      if (solid[i]) {
        float bite = 0.075f * powf(sqn(u, v, 7, 127), 1.3f) + 0.02f * sqn(u, v, 23, 131);
        if (dist[i] < bite) {
          q[0] = q[1] = q[2] = q[3] = 0;
          obj->z[i] = NO_Z;
          continue;
        }
        float crack = fabsf(sqn(u, v, 4, 137) - 0.5f);
        if (crack < 0.022f) for (int c = 0; c < 3; c++) q[c] *= 0.30f;
      }
    }
  /* the edge round what is left */
  for (int i = 0; i < w * h; i++) solid[i] = obj->p[i * 4 + 3] > 0.5f && obj->z[i] > 0.03f;
  int E = (int)(0.024f * TS + 0.5f);
  Rgb edge = rgbOf(kEdge2D);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int i = y * w + x;
      if (solid[i]) continue;
      int near = 0;
      for (int dy = -E; dy <= E && !near; dy++)
        for (int dx = -E; dx <= E && !near; dx++) {
          int xx = x + dx, yy = y + dy;
          if (xx < 0 || yy < 0 || xx >= w || yy >= h || dx * dx + dy * dy > E * E) continue;
          near = solid[yy * w + xx];
        }
      if (!near) continue;
      float *q = &obj->p[i * 4];
      q[0] = edge.r; q[1] = edge.g; q[2] = edge.b; q[3] = 1;
      obj->z[i] = 0.02f;
      obj->sun[i] = 0;
    }
  free(dist);
  free(solid);
}

static void writePlainGround(void) {
  static const struct { const char *name; int kind; const char *key; } kP[] = {
      {"grass", P_GRASS, "Grass"}, {"swamp", P_SWAMP, "Swamp"}, {"rubble", P_RUBBLE, "Rubble"}};
  for (unsigned i = 0; i < sizeof kP / sizeof kP[0]; i++) {
    Plain p = {kP[i].kind};
    Canvas cv = cvNew(TS, TS), obj = cvNew(TS, TS);
    cvGround(&cv, plainAt, &p);
    if (kP[i].kind == P_RUBBLE) {
      Scene3dMesh m;
      scene3dMeshInit(&m);
      rubbleBlocks(&m);
      raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
      scene3dMeshFree(&m);
    }
    finishGround(&cv, &obj, kP[i].name, G_PLAIN, kP[i].key);
    cvFree(&cv);
    cvFree(&obj);
  }
  /* craters: the dish is the whole square */
  for (int k = 0; k < 2; k++) {
    Scene3dMesh m;
    scene3dMeshInit(&m);
    craterMesh(&m);
    Canvas cv = cvNew(TS, TS);
    Plain p = {P_GRASS};
    cvGround(&cv, plainAt, &p);
    Canvas obj = cvNew(TS, TS);
    raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
    finishGround(&cv, &obj, k ? "crater_single" : "crater", G_PLAIN, k ? NULL : "Crater");
    cvFree(&cv);
    cvFree(&obj);
    scene3dMeshFree(&m);
  }
  /* the pieces craters join with: the same dish, open towards each crater
     beside it */
  for (unsigned i = 0; i < sizeof kCraters / sizeof kCraters[0]; i++) {
    BYTE n[8];
    hood(kCraters[i].hood, n);
    expectPiece(kCraters[i].name, screenCalcCrater, n, kCraters[i].tile);
    Scene3dMesh m;
    scene3dMeshInit(&m);
    craterMeshOpen(&m, kCraters[i].open);
    Canvas cv = cvNew(TS, TS);
    Plain p = {P_GRASS};
    cvGround(&cv, plainAt, &p);
    Canvas obj = cvNew(TS, TS);
    raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
    finishGround(&cv, &obj, kCraters[i].name, G_PLAIN, NULL);
    cvFree(&cv);
    cvFree(&obj);
    scene3dMeshFree(&m);
  }
  {
    Scene3dMesh m;
    scene3dMeshInit(&m);
    halfBuildingMesh(&m);
    Canvas cv = cvNew(TS, TS), obj = cvNew(TS, TS);
    Plain p = {P_RUBBLE};
    cvGround(&cv, plainAt, &p);
    raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
    if (gLook) breakStumps(&obj);
    finishGround(&cv, &obj, "shot_building", G_PLAIN, "HalfBuilding");
    cvFree(&cv);
    cvFree(&obj);
    scene3dMeshFree(&m);
  }
}

static void writeRivers(void) {
  for (unsigned i = 0; i < sizeof kRivers / sizeof kRivers[0]; i++) {
    BYTE n[8];
    hood(kRivers[i].hood, n);
    expectPiece(kRivers[i].name, screenCalcRiver, n, kRivers[i].tile);
    WaterPiece w;
    memset(&w, 0, sizeof w);
    w.e = edgesOf(n, RIVER, 0);
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, riverAt, &w);
    finishGround(&cv, NULL, kRivers[i].name, G_RIVER, kRivers[i].tile == RIVER_SOLID ? "River" : NULL);
    cvFree(&cv);
  }
  for (unsigned i = 0; i < sizeof kSeas / sizeof kSeas[0]; i++) {
    BYTE n[8];
    hood(kSeas[i].hood, n);
    expectPiece(kSeas[i].name, screenCalcDeepSea, n, kSeas[i].tile);
    WaterPiece w;
    memset(&w, 0, sizeof w);
    w.deep = 1;
    const int sideAt[4] = {1, 3, 4, 6};
    for (int s = 0; s < 4; s++) w.river[s] = n[sideAt[s]] != DEEP_SEA;
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, riverAt, &w);
    finishGround(&cv, NULL, kSeas[i].name, G_SEA, kSeas[i].tile == DEEP_SEA_SOLID ? "DeepSea" : NULL);
    cvFree(&cv);
  }
}

static void writeRoads(void) {
  for (unsigned i = 0; i < sizeof kRoads / sizeof kRoads[0]; i++) {
    BYTE n[8];
    hood(kRoads[i].hood, n);
    expectPiece(kRoads[i].name, screenCalcRoad, n, kRoads[i].tile);
    RoadPiece r;
    memset(&r, 0, sizeof r);
    const int sideAt[4] = {1, 3, 4, 6};
    for (int s = 0; s < 4; s++) {
      r.road[s] = n[sideAt[s]] == ROAD;
      r.water[s] = n[sideAt[s]] == RIVER;
    }
    r.diag[0] = n[0] == ROAD;
    r.diag[1] = n[2] == ROAD;
    r.diag[2] = n[5] == ROAD;
    r.diag[3] = n[7] == ROAD;
    int t = kRoads[i].tile;
    r.bridge = t >= ROAD_WATER1 && t <= ROAD_WATER11;
    r.paved = t == ROAD_SOLID || (t >= ROAD_SIDE1 && t <= ROAD_SIDE4) || (t >= ROAD_CORNER5 && t <= ROAD_CORNER8);
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, roadAt, &r);
    /* the road's own colour is its asphalt, not the verge beside it */
    finishGround(&cv, NULL, kRoads[i].name, G_ROAD, NULL);
    cvFree(&cv);
  }
}

/* The building pieces are the 47 ways a square's eight neighbours can be
 * building, once a corner square is only counted where both sides beside it
 * are building. Each piece's neighbours are read back from the game: every
 * one of the 256 neighbourhoods is put to screenCalcBuilding, and a piece
 * must come back from exactly one of the 47. */
static void writeBuildings(void) {
  int rep[256];
  for (int t = 0; t < 256; t++) rep[t] = -1;
  for (int m = 0; m < 256; m++) {
    BYTE n[8];
    for (int i = 0; i < 8; i++) n[i] = (m >> i & 1) ? BUILDING : GRASS;
    int canon = m & 0x5a;
    if ((m & 1) && (m & 2) && (m & 8)) canon |= 1;
    if ((m & 4) && (m & 2) && (m & 16)) canon |= 4;
    if ((m & 32) && (m & 64) && (m & 8)) canon |= 32;
    if ((m & 128) && (m & 64) && (m & 16)) canon |= 128;
    int t = screenCalcBuilding(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
    if (rep[t] >= 0 && rep[t] != canon) {
      printf("2d: building tile %d stands for two shapes\n", t);
      gFailures++;
    }
    rep[t] = canon;
  }
  static const int kAt[8][2] = {{0, 0}, {1, 0}, {2, 0}, {0, 1}, {2, 1}, {0, 2}, {1, 2}, {2, 2}};
  for (unsigned i = 0; i < sizeof kBuildings / sizeof kBuildings[0]; i++) {
    int t = kBuildings[i].tile;
    if (rep[t] < 0) {
      printf("2d: %s never drawn by the game\n", kBuildings[i].name);
      gFailures++;
      continue;
    }
    BuildPiece p;
    memset(&p, 0, sizeof p);
    p.b[1][1] = 1;
    for (int k = 0; k < 8; k++) p.b[kAt[k][0]][kAt[k][1]] = rep[t] >> k & 1;
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, buildingAt, &p);
    finishGround(&cv, NULL, kBuildings[i].name, G_BUILD, t == BUILD_SOLID ? "Building" : NULL);
    cvFree(&cv);
  }
}

/* --- forest --- */

typedef struct ForestPiece { Edges e; } ForestPiece;

/* The forest floor where the forest goes on: the ground builder's forest
 * floor a little towards the shade under a forest's roof of crowns, since a
 * 2D forest piece may stand anywhere in a forest. */
static Rgb forestFloorColour(void) { return rgbMix(rgbOf(G.forestFloor), rgbOf(G.forestShade), 0.30f); }

static Rgb forestAt(const void *ctx, float u, float v, float *h) {
  const ForestPiece *f = ctx;
  *h = 0;
  float d = edgeDist(&f->e, EDGE, u, v, 0, 0, 0.35f);
  float w = d > 5 ? 1 : smooth01(0.0f, 0.40f, d);
  return litFlat(groundPattern(rgbMix(rgbOf(G.grass), forestFloorColour(), w), u, v));
}

/* The trees: the 3D view's built-in trees from above, at the four places it
 * plants them in a square (scene3dGroundTreesAt's slots), each its own
 * variant, size and turn. A tree whose crown would come within 0.05 of a
 * side that is not forest is left out, and no crown crosses the square's
 * edge, so nothing is cut off where the next square has no tree. */
#define NTREE 5
static const float kTreeAt[NTREE][2] = {{0.28f, 0.26f}, {0.73f, 0.31f}, {0.69f, 0.74f}, {0.27f, 0.71f}, {0.50f, 0.50f}};
static const int kTreeVariant[NTREE] = {0, 1, 2, 3, 1};
static const float kTreeTurn[NTREE] = {0.4f, 2.1f, 4.0f, 5.3f, 1.2f};
static const float kTreeScale[NTREE] = {0.86f, 0.80f, 0.84f, 0.88f, 0.70f};
/* the widest each variant's crown is, at scale 1 */
static const float kCrown[4] = {0.25f, 0.25f, 0.28f, 0.19f};

/* --look: a wood as a mass of canopy. The game has only ten forest pieces
 * and draws the full forest piece wherever a square has forest on three
 * sides or on two opposite ones, so that piece makes most of a wood's
 * outline as well as its middle. Its trees stand at uneven places scattered
 * over a square that repeats, so the canopy runs on from square to square
 * with no gap of floor along the sides between them; a crown may lie over a
 * side by no more than WOOD_CROSS of its width and only away from the
 * corners, so that along an open side the wood ends in crowns barely cut,
 * and a piece can always tell whether the square a crown comes from is
 * forest. The end and corner pieces leave out the trees near their open
 * sides, over a floor going to grass. Shadows are cast on a canvas half a
 * square wider each way, with the trees of the squares beside that are
 * forest, so that a wood's shade also runs on across those sides. */
#define WOOD_MAX 32
#define WOOD_CROSS 0.22f
#define WOOD_CORNER 0.12f
typedef struct WoodTree { float u, v, scale, turn; int variant; } WoodTree;
static WoodTree gWood[WOOD_MAX];
static int gWoodCount;

static float woodRadius(const WoodTree *t) { return kCrown[t->variant] * t->scale; }

static int woodFits(float u, float v, float r) {
  float sides[4][2] = {{u, v}, {1 - u, v}, {v, u}, {1 - v, u}};
  int over = 0;
  for (int s = 0; s < 4; s++) {
    float d = sides[s][0], along = sides[s][1];
    if (d >= r + 0.01f) continue;
    if (r - d > WOOD_CROSS * 2 * r || along < r + WOOD_CORNER || along > 1 - r - WOOD_CORNER) return 0;
    over++;
  }
  return over <= 1;
}

static void woodLayout(void) {
  uint32_t seed = 0x5EED0431u;
  gWoodCount = 0;
  /* the crowns over the sides first, then the bigger crowns, then smaller
     ones in the gaps left */
  static const struct { float scale; int tries; int seam; } kPass[] = {
      {0.66f, 300, 1}, {0.74f, 500, 0}, {0.64f, 800, 0}, {0.54f, 1000, 0}, {0.46f, 1200, 0}};
  for (unsigned p = 0; p < sizeof kPass / sizeof kPass[0]; p++)
    for (int t = 0; t < kPass[p].tries && gWoodCount < WOOD_MAX; t++) {
      WoodTree w;
      /* not variant 2, whose pale flat top stood out as the same spot in
         every square */
      static const int kWoodVariant[3] = {0, 1, 3};
      w.variant = kWoodVariant[(int)(hashUnit(seed = seed * 1664525u + 1013904223u) * 2.999f)];
      w.scale = kPass[p].scale * (0.92f + 0.16f * hashUnit(seed = seed * 1664525u + 1013904223u));
      w.turn = 6.2832f * hashUnit(seed = seed * 1664525u + 1013904223u);
      w.u = hashUnit(seed = seed * 1664525u + 1013904223u);
      w.v = hashUnit(seed = seed * 1664525u + 1013904223u);
      float r = woodRadius(&w);
      if (kPass[p].seam) {
        float d = r - WOOD_CROSS * 2 * r * hashUnit(seed = seed * 1664525u + 1013904223u);
        if (hashUnit(seed = seed * 1664525u + 1013904223u) < 0.5f) d = 1 - d;
        if (hashUnit(seed = seed * 1664525u + 1013904223u) < 0.5f) w.u = d;
        else w.v = d;
      }
      if (!woodFits(w.u, w.v, r)) continue;
      int ok = 1;
      for (int k = 0; k < gWoodCount && ok; k++) {
        float du = fabsf(w.u - gWood[k].u), dv = fabsf(w.v - gWood[k].v);
        du = fminf(du, 1 - du);
        dv = fminf(dv, 1 - dv);
        if (hypotf(du, dv) < 0.80f * (r + woodRadius(&gWood[k]))) ok = 0;
      }
      if (ok) gWood[gWoodCount++] = w;
    }
}

/* a tree into the mesh, its middle at (u, v) of the square whose top left
   corner the mesh's (-0.5, -0.5) is */
static void woodTree(Scene3dMesh *m, const WoodTree *w, float u, float v) {
  Scene3dMesh t;
  scene3dMeshInit(&t);
  scene3dModelTree(&t, (unsigned)w->variant);
  scene3dMeshAppendAt(m, &t, u - 0.5f, 0, v - 0.5f, w->turn, w->scale, NULL);
  scene3dMeshFree(&t);
}

static void writeWoods(void) {
  woodLayout();
  const int pad = TS / 2, W = TS + 2 * pad;
  for (unsigned i = 0; i < sizeof kForests / sizeof kForests[0]; i++) {
    BYTE n[8];
    hood(kForests[i].hood, n);
    expectPiece(kForests[i].name, screenCalcForest, n, kForests[i].tile);
    ForestPiece fp;
    fp.e = edgesOf(n, FOREST, 0);
    int full = kForests[i].tile == FOREST;
    int forest[4];
    for (int s = 0; s < 4; s++) forest[s] = fp.e.side[s] == OPEN;
    /* the square's own trees and the crowns over its sides that are forest */
    Scene3dMesh own, near;
    scene3dMeshInit(&own);
    scene3dMeshInit(&near);
    static const int kStep[4][2] = {{0, -1}, {-1, 0}, {1, 0}, {0, 1}};
    for (int k = 0; k < gWoodCount; k++) {
      const WoodTree *w = &gWood[k];
      float r = woodRadius(w);
      if (full || edgeDist(&fp.e, EDGE, w->u, w->v, 0.02f, 0.06f, 0.40f) >= r + 0.04f) woodTree(&own, w, w->u, w->v);
      for (int s = 0; s < 4; s++) {
        float cu = w->u + kStep[s][0], cv0 = w->v + kStep[s][1];
        if (cu + r <= 0 || cu - r >= 1 || cv0 + r <= 0 || cv0 - r >= 1) continue;
        if (forest[s]) woodTree(&own, w, cu, cv0);
      }
      /* the trees whose shadows fall in from the squares to the south, west
         and south west that are forest, taken as the full piece's */
      for (int dx = -1; dx <= 0; dx++)
        for (int dy = 0; dy <= 1; dy++) {
          if (dx == 0 && dy == 0) continue;
          int there = (dx == 0 || forest[S_LEFT]) && (dy == 0 || forest[S_BOTTOM]);
          if (there) woodTree(&near, w, w->u + dx, w->v + dy);
        }
    }
    Canvas obj = cvNew(W, W), around = cvNew(W, W);
    Place pl = {pad + 0.5f * TS, pad + 0.5f * TS, (float)TS, 0, 0};
    raster(&obj, &own, pl, -1);
    raster(&around, &near, pl, -1);
    scene3dMeshFree(&own);
    scene3dMeshFree(&near);
    /* heights for the shadows: level ground, then the trees */
    Canvas top = cvNew(W, W);
    for (int p = 0; p < W * W; p++) {
      top.z[p] = 0;
      if (around.p[p * 4 + 3] > 0.5f) top.z[p] = fmaxf(top.z[p], around.z[p]);
      if (obj.p[p * 4 + 3] > 0.5f) top.z[p] = fmaxf(top.z[p], obj.z[p]);
      top.z[p] *= 0.6f; /* as finishGroundS is given for the forest */
    }
    float *mask = castShadows(&top, 0);
    cvFree(&top);
    cvFree(&around);
    /* the square itself */
    Canvas cv = cvNew(TS, TS), mine = cvNew(TS, TS);
    cvGround(&cv, forestAt, &fp);
    float *m = malloc(sizeof(float) * TS * TS);
    for (int y = 0; y < TS; y++)
      for (int x = 0; x < TS; x++) {
        int a = (y + pad) * W + x + pad, b = y * TS + x;
        memcpy(&mine.p[b * 4], &obj.p[a * 4], 4 * sizeof(float));
        mine.z[b] = obj.z[a];
        mine.sun[b] = obj.sun[a];
        /* faded out towards an open side, where the grass beyond has none */
        float u = (x + 0.5f) / TS, v = (y + 0.5f) / TS;
        float d = full ? 1e3f : edgeDist(&fp.e, EDGE, u, v, 0, 0, 0);
        m[b] = mask[a] * (d > 5 ? 1 : smooth01(0.0f, 0.10f, d));
      }
    free(mask);
    cvFree(&obj);
    cvOver(&cv, &mine);
    applyShadows(&cv, m, 0);
    free(m);
    put(&cv, kForests[i].name, G_FOREST);
    if (full) noteMean("Forest", &cv);
    cvFree(&cv);
    cvFree(&mine);
  }
}

static void writeForests(void) {
  if (gLook) {
    writeWoods();
    return;
  }
  for (unsigned i = 0; i < sizeof kForests / sizeof kForests[0]; i++) {
    BYTE n[8];
    hood(kForests[i].hood, n);
    expectPiece(kForests[i].name, screenCalcForest, n, kForests[i].tile);
    ForestPiece fp;
    fp.e = edgesOf(n, FOREST, 0);
    Canvas cv = cvNew(TS, TS), obj = cvNew(TS, TS);
    cvGround(&cv, forestAt, &fp);
    Scene3dMesh m;
    scene3dMeshInit(&m);
    for (int k = 0; k < NTREE; k++) {
      /* the middle tree only in the forest's middle */
      if (k == 4 && kForests[i].tile != FOREST) continue;
      float r = kCrown[kTreeVariant[k]] * kTreeScale[k];
      float cu = kTreeAt[k][0], cv0 = kTreeAt[k][1];
      if (cu - r < 0.01f || cu + r > 0.99f || cv0 - r < 0.01f || cv0 + r > 0.99f) continue;
      if (edgeDist(&fp.e, EDGE, cu, cv0, 0, 0, 0) < r + 0.05f) continue;
      Scene3dMesh t;
      scene3dMeshInit(&t);
      scene3dModelTree(&t, (unsigned)kTreeVariant[k]);
      scene3dMeshAppendAt(&m, &t, cu - 0.5f, 0, cv0 - 0.5f, kTreeTurn[k], kTreeScale[k], NULL);
      scene3dMeshFree(&t);
    }
    raster(&obj, &m, placeAt(0.5f, 0.5f, 1.0f, 0), -1);
    scene3dMeshFree(&m);
    /* shadows cast as by trees 0.6 as tall: at full length one crown's
       shadow covered the next crown whole, and the forest read as rows of
       dark smears */
    finishGroundS(&cv, &obj, kForests[i].name, G_FOREST, kForests[i].tile == FOREST ? "Forest" : NULL, 0.6f);
    cvFree(&cv);
    cvFree(&obj);
  }
}

/* ------------------------------------------------------------------ */
/* skin.ini                                                            */
/* ------------------------------------------------------------------ */

static void hexOf(Rgb c, char out[8]) {
  snprintf(out, 8, "#%02x%02x%02x", (int)(clampf(c.r, 0, 1) * 255 + 0.5f), (int)(clampf(c.g, 0, 1) * 255 + 0.5f),
           (int)(clampf(c.b, 0, 1) * 255 + 0.5f));
}

static void writeIni(const char *skin) {
  char path[1200], hx[8];
  snprintf(path, sizeof path, "%s/skin.ini", skin);
  FILE *f = fopen(path, "w");
  if (!f) { perror(path); gFailures++; return; }
  fprintf(f, "[Skin]\n"
        "Name=%s\n"
        "Author=WinBolo\n"
        "Notes=The classic view drawn as the 3D view's own world seen from straight above: its models, ground, "
        "water, roads and buildings, lit by the same sun. The 3D view keeps its built-in look, with a darker deep sea and square bases.%s\n",
        gPills == 'B' ? "Diorama (health marker)" : "Diorama",
        gPills == 'B' || gPills == 'C' ? " A pillbox's team-coloured rim is a gauge of the armour it has left: bright clockwise from "
                        "north for what is left, dark for what is gone." : "");
  fputs("RecommendedFilter=linear\n"
        "\n"
        "; The 2D map at a glance: each ground colour is the average of that\n"
        "; ground's own sprite, and the markers are the colours the 3D view\n"
        "; gives the player's own tank, allies, enemies and a base nobody holds.\n"
        "[MapPalette]\n", f);
  static const char *kOrder[] = {"Grass", "Swamp", "Rubble", "Crater", "Forest", "Road", "River",
                                 "DeepSea", "Boat", "Building", "HalfBuilding"};
  for (unsigned i = 0; i < sizeof kOrder / sizeof kOrder[0]; i++)
    for (int k = 0; k < gMeanCount; k++)
      if (strcmp(gMeans[k].key, kOrder[i]) == 0) {
        hexOf(gMeans[k].c, hx);
        fprintf(f, "%s=%s\n", kOrder[i], hx);
      }
  hexOf(rgbOf(kSideSelf), hx);
  fprintf(f, "MarkerSelf=%s\n", hx);
  hexOf(rgbOf(kSideGood), hx);
  fprintf(f, "MarkerGood=%s\n", hx);
  hexOf(rgbOf(kSideEvil), hx);
  fprintf(f, "MarkerEvil=%s\n", hx);
  hexOf(rgbOf(kSideNeutral), hx);
  fprintf(f, "MarkerNeutral=%s\n", hx);
  fputs("; The seventeen team colours stay the built-in ones: a team's tank is\n"
        "; drawn from the game's own tanks.bmp, which a skin does not replace.\n"
        "TeamGrey=#6f6f6f\nTeamKhaki=#c8df00\nTeamGreen=#18b510\nTeamPink=#fd77ff\n"
        "TeamYellow=#ffff31\nTeamLightBlue=#008f9f\nTeamOrange=#ffce00\nTeamLightPurple=#bf00bf\n"
        "TeamAqua=#00ffff\nTeamLightGreen=#31ce31\nTeamLightGrey=#a5a5a5\nTeamRed=#bf0000\n"
        "TeamBlue=#0000bd\nTeamBrown=#808000\nTeamLightPink=#ffc0c0\nTeamPaleGreen=#96ff96\n"
        "TeamPurple=#60127a\n", f);
  fputs("\n"
        "; Deep water: the sea is a little clearer than the built-in water, and\n"
        "; what lies under the deep sea darkens towards navy with depth.\n"
        "[Scene3d]\n"
        "WaterAbsorption=4\n"
        "WaterOpacity=0.75\n", f);
  fclose(f);
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: builtin_2d <skin folder> [--pills=A|B|AB|0] [--facing=1|0] [--look=1|0]\n");
    return 2;
  }
  for (int i = 2; i < argc; i++) {
    if (strcmp(argv[i], "--pills=AB") == 0) gPills = 'C';
    else if (strncmp(argv[i], "--pills=", 8) == 0) gPills = argv[i][8];
    else if (strncmp(argv[i], "--facing=", 9) == 0) gFacing = argv[i][9] == '1';
    else if (strncmp(argv[i], "--look=", 7) == 0) gLook = argv[i][7] == '1';
    else { fprintf(stderr, "builtin_2d: unknown option %s\n", argv[i]); return 2; }
  }
  snprintf(gOut, sizeof gOut, "%s", argv[1]);
  mkdir(gOut, 0755);
  scene3dGroundColoursBuiltIn(&G);
  {
    const float L[3] = {0.35f, -0.8f, -0.5f};
    float len = sqrtf(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
    for (int k = 0; k < 3; k++) gToSun[k] = -L[k] / len;
    /* a point at height h throws its shadow h * (0.35 / 0.8) east and
       h * (0.5 / 0.8) north */
    gShadowEast = 0.35f / 0.8f;
    gShadowNorth = 0.5f / 0.8f;
    const float up[3] = {0, 1, 0};
    gFlatLight = lightOf(up, &gFlatSun);
  }

  writeTanks();
  writePills();
  writeBases();
  writeBoats();
  writeMine();
  writeBuilder();
  writeShells();
  writeExplosions();
  writePlainGround();
  writeForests();
  writeRivers();
  writeRoads();
  if (gMeanCount < 16) {
    Rgb a = litFlat(rgbOf(gLook ? kRoad2D : G.road));
    gMeans[gMeanCount].key = "Road";
    gMeans[gMeanCount++].c = rgb(knee(a.r), knee(a.g), knee(a.b));
  }
  writeBuildings();
  writeIni(gOut);
  writeBaseModel(gOut);

  printf("2d: %d files for %d sprites:", gWrote, gDoneCount);
  for (int g = 0; kGroupName[g][0]; g++) printf(" %s %d,", kGroupName[g], gGroupCount[g]);
  printf("\n2d: left built in:");
  int total = 0, left = 0;
  for (int i = 0; gTileMap[i].name; i++) {
    total++;
    int done = 0;
    for (int k = 0; k < gDoneCount; k++)
      if (strcmp(gDone[k], gTileMap[i].name) == 0) done = 1;
    if (!done) { printf(" %s", gTileMap[i].name); left++; }
  }
  printf("\n2d: %d of the game's %d sprites written, %d left built in; %d failures\n", total - left, total, left,
         gFailures);
  return gFailures ? 1 : 0;
}
