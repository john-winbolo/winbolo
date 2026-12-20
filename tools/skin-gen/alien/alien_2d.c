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

/* alien_2d.c: the alien skin's 2D sprites. Included by alien_skin.c after
 * everything the 3D half writes, so it draws from the same meshes, images
 * and [Scene3d] colours:
 *
 *   write2d(<skin folder>)
 *
 * writes every map sprite the 2D view draws (not the interface art) beside
 * skin.ini, at its native size and at @2x, @3x and @4x, and adds a
 * [MapPalette] section to skin.ini.
 *
 * Things that stand on the map (tanks, pillboxes, bases, boats, the mine,
 * the builder, explosions) are the generator's own meshes seen from straight
 * above, drawn by the small rasteriser below at 24 canvas pixels to one
 * sprite pixel and averaged down. The ground is drawn by rule: each edge or
 * join piece is the neighbours it stands for (read back from the game's own
 * screencalc.c, linked in), so a piece's edge meets its neighbour's.
 *
 * Canvas space: u right (east), v down (south), 0..1 across one map square.
 * The model's x is east and its z south, so north (-z) is up. */
#include "global.h"
#include "screencalc.h"
#include "stb_image.h"
#include "tilemap.h"

#define K2 24            /* canvas pixels to one sprite pixel */
#define TS (16 * K2)     /* the canvas of a 16 x 16 sprite */

static char gOut2d[1024];  /* the skin folder */
static int gWrote2d;       /* files written */

/* ------------------------------------------------------------------ */
/* Colours                                                             */
/* ------------------------------------------------------------------ */

typedef struct Rgb { float r, g, b; } Rgb;

static Rgb rgb(float r, float g, float b) { Rgb c = {r, g, b}; return c; }
static Rgb rgbMix(Rgb a, Rgb b, float t) { return rgb(mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)); }
static Rgb rgbScale(Rgb a, float k) { return rgb(a.r * k, a.g * k, a.b * k); }
static Rgb rgbMul(Rgb a, Rgb b) { return rgb(a.r * b.r, a.g * b.g, a.b * b.b); }
static Rgb rgbOf(const uint8_t c[4]) { return rgb(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f); }

/* A colour from the skin's own [Scene3d] section (kIni), so 2D and 3D are
 * read from one place. */
static Rgb iniColour(const char *key) {
  char pat[64];
  snprintf(pat, sizeof pat, "\n%s=#", key);
  const char *p = strstr(kIni, pat);
  unsigned v = 0;
  if (!p || sscanf(p + strlen(pat), "%6x", &v) != 1) {
    printf("2d: no colour %s in the [Scene3d] section\n", key);
    gFailures++;
    return rgb(1, 0, 1);
  }
  return rgb(((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f);
}

static Rgb cGrass, cSwamp, cRubble, cCrater, cCraterFloor, cCraterRim, cRoadLines, cForestFloor, cForestShade;
static Rgb cRiver, cDeepSea, cFoam, cShore, cWall, cWallFoot, cWallTop, cRoof, cHalfWall, cHalfWallTop;
static Rgb cBridgeRail, cBasePad, cKerbGlow;

/* The sides' colours, as the 3D view gives them (scene3d_entities.c and
 * scene3d_ground.c), and the builder's plain colour. */
static const uint8_t kSideSelf[4] = {104, 110, 126, 255};
static const uint8_t kSideGood[4] = {40, 184, 96, 255};
static const uint8_t kSideEvil[4] = {214, 50, 40, 255};
static const uint8_t kSideNeutral[4] = {236, 200, 56, 255};
static const uint8_t kBuilderPlain[4] = {214, 206, 186, 255};

/* ------------------------------------------------------------------ */
/* The ground images, read back from 3d/                               */
/* ------------------------------------------------------------------ */

typedef struct GImg { int n; float *p; } GImg;
static GImg gGrass, gSwampI, gRubbleI, gCraterI, gForestI, gShoreI, gWallTopI, gRoofI, gHalfWallI, gHalfTopI;
static GImg gPadI, gRoadI;

static GImg gimgLoad(const char *name) {
  GImg g = {0, NULL};
  char path[1200];
  snprintf(path, sizeof path, "%s/ground_%s.png", gDir, name);
  int w, h, c;
  uint8_t *d = stbi_load(path, &w, &h, &c, 3);
  if (!d || w != h) {
    printf("2d: %s did not read\n", path);
    gFailures++;
    g.n = 1;
    g.p = calloc(3, sizeof(float));
    g.p[0] = g.p[1] = g.p[2] = 1;
    return g;
  }
  g.n = w;
  g.p = malloc(sizeof(float) * 3 * w * h);
  for (int i = 0; i < w * h * 3; i++) g.p[i] = d[i] / 255.0f;
  stbi_image_free(d);
  return g;
}

/* One copy of the image over one map square, so the sprite repeats with
 * the squares; bilinear and wrapping. */
static Rgb gimgAt(const GImg *g, float u, float v) {
  float x = u * g->n - 0.5f, y = v * g->n - 0.5f;
  int x0 = (int)floorf(x), y0 = (int)floorf(y);
  float fx = x - x0, fy = y - y0;
  Rgb o = {0, 0, 0};
  for (int k = 0; k < 4; k++) {
    int xx = ((x0 + (k & 1)) % g->n + g->n) % g->n, yy = ((y0 + (k >> 1)) % g->n + g->n) % g->n;
    float w = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
    const float *q = &g->p[(yy * g->n + xx) * 3];
    o.r += q[0] * w; o.g += q[1] * w; o.b += q[2] * w;
  }
  return o;
}

/* Noise that repeats every map square: `cells` cells across one. */
static float tnoise(float u, float v, int cells, int seed) { return pnoise(u * cells, v * cells, cells, seed); }
static float tfbm(float u, float v, int cells, int octaves, int seed) {
  float s = 0, a = 0.5f, n = 0;
  for (int o = 0; o < octaves; o++) {
    s += a * tnoise(u, v, cells << o, seed + o * 13);
    n += a;
    a *= 0.5f;
  }
  return s / n;
}

/* ------------------------------------------------------------------ */
/* Canvas                                                              */
/* ------------------------------------------------------------------ */

/* Premultiplied RGBA, 0..1, and the height of what was drawn there. */
typedef struct Canvas { int w, h; float *p; float *z; } Canvas;

static Canvas cvNew(int w, int h) {
  Canvas c;
  c.w = w;
  c.h = h;
  c.p = calloc((size_t)w * h * 4, sizeof(float));
  c.z = malloc((size_t)w * h * sizeof(float));
  for (int i = 0; i < w * h; i++) c.z[i] = -1e30f;
  return c;
}
static void cvFree(Canvas *c) { free(c->p); free(c->z); c->p = NULL; c->z = NULL; }

/* src over dst, both premultiplied. */
static void cvOver(Canvas *dst, const Canvas *src) {
  for (int i = 0; i < dst->w * dst->h; i++) {
    const float *s = &src->p[i * 4];
    float *d = &dst->p[i * 4];
    float k = 1 - s[3];
    for (int c = 0; c < 4; c++) d[c] = s[c] + d[c] * k;
  }
}

typedef Rgb (*GroundFn)(const void *ctx, float u, float v);

/* The buildings drawn from their 3D pieces (alien_hive.c). */
static void hive2dBuilding(Canvas *cv, const BYTE n[8]);
static void hive2dWreck(Canvas *cv);

static void cvGround(Canvas *cv, GroundFn f, const void *ctx) {
  for (int y = 0; y < cv->h; y++)
    for (int x = 0; x < cv->w; x++) {
      Rgb c = f(ctx, (x + 0.5f) / cv->w, (y + 0.5f) / cv->h);
      float *q = &cv->p[(y * cv->w + x) * 4];
      q[0] = clampf(c.r, 0, 1); q[1] = clampf(c.g, 0, 1); q[2] = clampf(c.b, 0, 1); q[3] = 1;
    }
}

/* Darkens the ground under where `obj` stands, a little to the south-east
 * and soft, as the 3D view's sun casts it. */
static void cvShadow(Canvas *ground, const Canvas *obj, float strength) {
  int w = ground->w, h = ground->h, dx = w / 28, dy = w / 22, r = w / 40;
  float *a = calloc((size_t)w * h, sizeof(float)), *b = calloc((size_t)w * h, sizeof(float));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int sx = x - dx, sy = y - dy;
      a[y * w + x] = (sx >= 0 && sy >= 0) ? obj->p[(sy * w + sx) * 4 + 3] : 0;
    }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float s = 0;
      for (int k = -r; k <= r; k++) s += a[y * w + (x + k < 0 ? 0 : x + k >= w ? w - 1 : x + k)];
      b[y * w + x] = s / (2 * r + 1);
    }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float s = 0;
      for (int k = -r; k <= r; k++) s += b[(y + k < 0 ? 0 : y + k >= h ? h - 1 : y + k) * w + x];
      float m = 1 - strength * s / (2 * r + 1);
      for (int c = 0; c < 3; c++) ground->p[(y * w + x) * 4 + c] *= m;
    }
  free(a);
  free(b);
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
 * average of the canvas pixels under it, and checks the size against the
 * game's own sprite table. */
static void cvWrite(const Canvas *cv, const char *name) {
  int nw = cv->w / K2, nh = cv->h / K2;
  const TileMapEntry *e = tileEntry(name);
  if (!e || e->width != nw || e->height != nh || cv->w != nw * K2 || cv->h != nh * K2) {
    printf("2d: %s is %dx%d, which the game's table does not have\n", name, nw, nh);
    gFailures++;
    return;
  }
  for (int d = 1; d <= 4; d++) {
    int f = K2 / d, ow = nw * d, oh = nh * d;
    uint8_t *out = calloc((size_t)ow * oh * 4, 1);
    for (int y = 0; y < oh; y++)
      for (int x = 0; x < ow; x++) {
        float s[4] = {0, 0, 0, 0};
        for (int yy = 0; yy < f; yy++)
          for (int xx = 0; xx < f; xx++) {
            const float *q = &cv->p[((y * f + yy) * cv->w + x * f + xx) * 4];
            for (int c = 0; c < 4; c++) s[c] += q[c];
          }
        for (int c = 0; c < 4; c++) s[c] /= (float)(f * f);
        uint8_t *o = &out[(y * ow + x) * 4];
        if (s[3] < 0.5f / 255) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
        for (int c = 0; c < 3; c++) o[c] = (uint8_t)(clampf(s[c] / s[3], 0, 1) * 255 + 0.5f);
        o[3] = (uint8_t)(clampf(s[3], 0, 1) * 255 + 0.5f);
      }
    char path[1200];
    if (d == 1) snprintf(path, sizeof path, "%s/%s.png", gOut2d, name);
    else snprintf(path, sizeof path, "%s/%s@%dx.png", gOut2d, name, d);
    if (!stbi_write_png(path, ow, oh, 4, out, ow * 4)) {
      printf("2d: %s: write failed\n", path);
      gFailures++;
    } else {
      gWrote2d++;
    }
    free(out);
  }
  if (gDoneCount < MAX_DONE) snprintf(gDone[gDoneCount++], 40, "%s", name);
}

/* ------------------------------------------------------------------ */
/* The rasteriser: a mesh seen from straight above                     */
/* ------------------------------------------------------------------ */

typedef struct Place {
  float ox, oy;   /* canvas pixel the model's origin lands on */
  float scale;    /* canvas pixels to one unit */
  float turn;     /* radians, clockwise seen from above */
  float lift;     /* added to the height, so a model put on another sorts */
} Place;

typedef struct RV { float x, y, depth, light, rgba[4], uv[2], at[3]; int mat; float carry; } RV;

/* The tank's band in the side's colour, drawn wider than the 3D model's
 * seam (polar angle kBand2d0..kBand2d1 down the dome, against the model's
 * 43..52 degrees) so the side still shows at 16 x 16. Set while a tank is
 * drawn: the side's colour and how far the dome is lifted. */
static const uint8_t *gBandSide;
static float gBandLift;
static const float kBand2d0 = 40.0f * DEG, kBand2d1 = 70.0f * DEG;

static int onBand(const float at[3]) {
  float ex = at[0] / kDomeR[0], ey = (at[1] - kDomeY - gBandLift) / kDomeR[1], ez = at[2] / kDomeR[2];
  float r = sqrtf(ex * ex + ey * ey + ez * ez);
  if (fabsf(r - 1) > 0.05f || ey <= 0) return 0;
  float t = acosf(clampf(ey / r, -1, 1));
  return t >= kBand2d0 && t <= kBand2d1;
}

static const float kGlow2d = 1.8f;  /* a glowing part, drawn brighter */

static int matOf(const Scene3dVertex *v) { return (int)floorf(v->tag[0] + 0.5f); }

/* The light: from the north-west and high, scaled so a flat top keeps its
 * colour. */
static float lightOf(const float n[3]) {
  const float L[3] = {-0.4f, 1.0f, -0.5f};
  const float len = sqrtf(0.16f + 1.0f + 0.25f);
  float d = (n[0] * L[0] + n[1] * L[1] + n[2] * L[2]) / len;
  float top = 1.0f / len;
  return clampf(0.55f + 0.45f * fmaxf(d, 0) / top, 0.3f, 1.15f);
}

static void texAt(const Img *im, float u, float v, float out[4]) {
  float x = u * im->w - 0.5f, y = v * im->h - 0.5f;
  int x0 = (int)floorf(x), y0 = (int)floorf(y);
  float fx = x - x0, fy = y - y0;
  out[0] = out[1] = out[2] = out[3] = 0;
  for (int k = 0; k < 4; k++) {
    int xx = ((x0 + (k & 1)) % im->w + im->w) % im->w, yy = ((y0 + (k >> 1)) % im->h + im->h) % im->h;
    float w = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
    const uint8_t *q = &im->p[(yy * im->w + xx) * 4];
    for (int c = 0; c < 4; c++) out[c] += q[c] / 255.0f * w;
  }
}

typedef struct TriKey { float depth; int i; } TriKey;
static int triKeyCmp(const void *a, const void *b) {
  float x = ((const TriKey *)a)->depth, y = ((const TriKey *)b)->depth;
  return x < y ? -1 : x > y;
}

/* Draws the mesh into the canvas. Solid models keep what is highest at each
 * pixel; `fx` draws every triangle see-through, lowest first, its alpha the
 * image's times the vertex colour's, as the 3D view's glowing effects are.
 * A part that faces the eye (`facing`) is laid flat to face up. */
static void raster(Canvas *cv, const Scene3dMesh *m, const Img *tex, Place pl, int fx) {
  uint32_t n = m->vertCount;
  RV *rv = malloc(sizeof(RV) * (n ? n : 1));
  float *faceY = malloc(sizeof(float) * (n ? n : 1));
  /* fxQuad writes a facing square as four vertices in a row: each group's
     middle height, for laying it flat */
  for (uint32_t i = 0; i < n;) {
    if (matOf(&m->verts[i]) != (int)SCENE3D_MATERIAL_FACING) { faceY[i++] = 0; continue; }
    uint32_t j = i;
    while (j < n && matOf(&m->verts[j]) == (int)SCENE3D_MATERIAL_FACING) j++;
    for (uint32_t g = i; g < j; g += 4) {
      uint32_t e = g + 4 < j ? g + 4 : j;
      float cy = 0;
      for (uint32_t k = g; k < e; k++) cy += m->verts[k].pos[1] / (float)(e - g);
      for (uint32_t k = g; k < e; k++) faceY[k] = cy;
    }
    i = j;
  }
  float c = cosf(pl.turn), s = sinf(pl.turn);
  for (uint32_t i = 0; i < n; i++) {
    const Scene3dVertex *v = &m->verts[i];
    float p[3] = {v->pos[0], v->pos[1], v->pos[2]}, nn[3] = {v->normal[0], v->normal[1], v->normal[2]};
    int mat = matOf(v);
    if (mat == (int)SCENE3D_MATERIAL_FACING) {
      /* drawn in x and y: its y laid along -z, at its middle height */
      float cy = faceY[i];
      p[2] = -(p[1] - cy);
      p[1] = cy;
      nn[0] = 0; nn[1] = 1; nn[2] = 0;
    }
    RV *r = &rv[i];
    float X = p[0] * c - p[2] * s, Z = p[0] * s + p[2] * c;
    float NX = nn[0] * c - nn[2] * s, NZ = nn[0] * s + nn[2] * c;
    float N3[3] = {NX, nn[1], NZ};
    r->x = pl.ox + X * pl.scale;
    r->y = pl.oy + Z * pl.scale;
    r->depth = p[1] + pl.lift;
    r->mat = mat;
    r->carry = v->tag[1];
    if (mat == (int)SCENE3D_MATERIAL_GLOW) r->light = kGlow2d;
    else if (mat == (int)SCENE3D_MATERIAL_UNLIT) r->light = 1;
    else if (mat == (int)SCENE3D_MATERIAL_FACING) r->light = v->tag[1] >= SCENE3D_FACING_GLOW ? kGlow2d : 1;
    else r->light = lightOf(N3);
    for (int k = 0; k < 4; k++) r->rgba[k] = v->rgba[k] / 255.0f;
    r->uv[0] = v->uv[0];
    r->uv[1] = v->uv[1];
    for (int k = 0; k < 3; k++) r->at[k] = v->pos[k];
  }
  uint32_t nt = m->indexCount / 3;
  TriKey *order = malloc(sizeof(TriKey) * (nt ? nt : 1));
  for (uint32_t t = 0; t < nt; t++) {
    const uint32_t *ix = &m->indices[t * 3];
    order[t].depth = (rv[ix[0]].depth + rv[ix[1]].depth + rv[ix[2]].depth) / 3;
    order[t].i = (int)t;
  }
  if (fx) qsort(order, nt, sizeof(TriKey), triKeyCmp);
  for (uint32_t o = 0; o < nt; o++) {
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
    int cut = fx && A->carry >= SCENE3D_IMAGE_ALPHA_CUT && A->carry < SCENE3D_FACING_GLOW;
    float cutAt = cut ? A->carry - SCENE3D_IMAGE_ALPHA_CUT : 0;
    for (int y = y0; y < y1; y++) {
      for (int x = x0; x < x1; x++) {
        float px = x + 0.5f, py = y + 0.5f;
        float w0 = ((B->x - px) * (Cc->y - py) - (B->y - py) * (Cc->x - px)) / area;
        float w1 = ((Cc->x - px) * (A->y - py) - (Cc->y - py) * (A->x - px)) / area;
        float w2 = 1 - w0 - w1;
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        int pi = y * cv->w + x;
        float depth = A->depth * w0 + B->depth * w1 + Cc->depth * w2;
        if (!fx && depth <= cv->z[pi]) continue;
        if (fx && depth < cv->z[pi] - 1e-4f) continue;
        float col[4], light = A->light * w0 + B->light * w1 + Cc->light * w2;
        for (int k = 0; k < 4; k++) col[k] = A->rgba[k] * w0 + B->rgba[k] * w1 + Cc->rgba[k] * w2;
        if (tex && A->uv[0] > SCENE3D_UV_NONE + 0.5f) {
          float t[4], u = A->uv[0] * w0 + B->uv[0] * w1 + Cc->uv[0] * w2, v = A->uv[1] * w0 + B->uv[1] * w1 + Cc->uv[1] * w2;
          texAt(tex, u, v, t);
          for (int k = 0; k < 3; k++) col[k] *= t[k];
          if (fx) col[3] *= t[3];
        }
        if (gBandSide && A->mat == (int)SCENE3D_MATERIAL_PLAIN) {
          float at[3];
          for (int k = 0; k < 3; k++) at[k] = A->at[k] * w0 + B->at[k] * w1 + Cc->at[k] * w2;
          if (onBand(at))
            for (int k = 0; k < 3; k++) col[k] = gBandSide[k] / 255.0f;
        }
        for (int k = 0; k < 3; k++) col[k] = clampf(col[k] * light, 0, 1);
        float *q = &cv->p[pi * 4];
        if (!fx) {
          q[0] = col[0]; q[1] = col[1]; q[2] = col[2]; q[3] = 1;
          cv->z[pi] = depth;
        } else {
          float a = clampf(col[3], 0, 1);
          if (cut) a = a >= cutAt ? 1 : 0;
          for (int k = 0; k < 3; k++) q[k] = col[k] * a + q[k] * (1 - a);
          q[3] = a + q[3] * (1 - a);
        }
      }
    }
  }
  free(order);
  free(faceY);
  free(rv);
}

/* A mesh from one of the generator's builders, in a side's colour. */
static void buildMesh(Scene3dMesh *m, Builder b, void *ctx, const Img *image, float wu, float wv, const uint8_t team[4]) {
  Job j = {b, ctx, image != NULL, wu, wv};
  scene3dMeshInit(m);
  jobBuild(m, team, &j);
}

static Place placeAt(float u, float v, float scale, float turn) {
  Place p = {u * TS, v * TS, scale * TS, turn, 0};
  return p;
}

/* ------------------------------------------------------------------ */
/* Edges: the shape a piece's neighbours give it                       */
/* ------------------------------------------------------------------ */

enum { S_TOP, S_LEFT, S_RIGHT, S_BOTTOM };
enum { C_AL, C_AR, C_BL, C_BR };
enum { OPEN = 0, EDGE = 1, WATER = 2 };

typedef struct Edges {
  int side[4];   /* OPEN, EDGE or WATER, for top, left, right, bottom */
  int nub[4];    /* an inner corner: both sides beside it open, the corner
                    square itself not of this kind */
} Edges;

/* How far (u, v) is inside the piece's shape: the square less a band of
 * `inset` along each side of `kind`, its outer corners rounded by `round`,
 * less a quarter disc (or square) of `nubR` at each nub. `wob` moves each
 * side's band by a wobble that repeats every square, so a bank or a forest
 * edge runs on unbroken into the next square along. */
static float edgeDist(const Edges *e, int kind, float u, float v, float inset, float wob, float round, float nubR,
                      int square) {
  float in[4];
  in[S_TOP] = inset + wob * (tnoise(u, 0.13f, 5, 41) - 0.5f);
  in[S_BOTTOM] = inset + wob * (tnoise(u, 0.61f, 5, 43) - 0.5f);
  in[S_LEFT] = inset + wob * (tnoise(0.37f, v, 5, 47) - 0.5f);
  in[S_RIGHT] = inset + wob * (tnoise(0.83f, v, 5, 53) - 0.5f);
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
  for (int k = 0; k < 4; k++) {
    if (!e->nub[k] || kind != EDGE) continue;
    float cx = (k & 1) ? 1 : 0, cy = (k >> 1) ? 1 : 0;
    float dn = square ? fmaxf(fabsf(u - cx) - nubR, fabsf(v - cy) - nubR) : hypotf(u - cx, v - cy) - nubR;
    d = fminf(d, dn);
  }
  return d;
}

/* ------------------------------------------------------------------ */
/* Ground                                                              */
/* ------------------------------------------------------------------ */

static Rgb grassAt(float u, float v) { return rgbMul(cGrass, gimgAt(&gGrass, u, v)); }

/* Water, from the river's colour (t 0) to the deep sea's (t 1), with ripples
 * and glints that repeat every square. */
static Rgb waterAt(float u, float v, float t) {
  Rgb base = rgbMix(cRiver, cDeepSea, t);
  float r = tfbm(u + 0.07f * tnoise(u, v, 3, 61), v, 4, 3, 63);
  float band = sinf(2 * PI * (2 * v + 0.35f * tnoise(u, v, 4, 67) + 0.15f * u));
  Rgb c = rgbScale(base, 0.86f + 0.26f * r);
  float glint = smooth01(0.82f, 0.97f, band) * smooth01(0.55f, 0.8f, tnoise(u, v, 6, 71));
  return rgbMix(c, cFoam, 0.35f * glint * (1 - 0.6f * t));
}

typedef struct Plain { int kind; } Plain;
enum { P_GRASS, P_SWAMP, P_RUBBLE, P_CRATER, P_HALF, P_PAD };

/* Hard-edged blocks at points that repeat every square. */
static float blockAt(float u, float v, float cx, float cy, float half, float turn, float *shade) {
  float du = u - cx, dv = v - cy;
  du -= floorf(du + 0.5f);
  dv -= floorf(dv + 0.5f);
  float a = cosf(turn), b = sinf(turn);
  float x = du * a + dv * b, y = -du * b + dv * a;
  float d = fmaxf(fabsf(x), fabsf(y)) - half;
  /* lit on the north-west faces */
  *shade = (x < 0 ? 0.08f : -0.12f) * (fabsf(x) > fabsf(y)) + (y < 0 ? 0.08f : -0.12f) * (fabsf(y) >= fabsf(x));
  return d;
}

static Rgb plainAt(const void *ctx, float u, float v) {
  int kind = ((const Plain *)ctx)->kind;
  switch (kind) {
    case P_GRASS: return grassAt(u, v);
    case P_SWAMP: {
      Rgb c = rgbMul(cSwamp, gimgAt(&gSwampI, u, v));
      c = rgbMix(c, rgb(0.42f, 0.30f, 0.50f), 0.18f); /* the 3D view's dull purple cast */
      static const float pud[4][4] = {{0.22f, 0.30f, 0.13f, 0.08f}, {0.70f, 0.18f, 0.10f, 0.07f},
                                      {0.62f, 0.70f, 0.15f, 0.09f}, {0.18f, 0.80f, 0.08f, 0.06f}};
      for (int k = 0; k < 4; k++) {
        float du = u - pud[k][0], dv = v - pud[k][1];
        du -= floorf(du + 0.5f);
        dv -= floorf(dv + 0.5f);
        float r = sqrtf(du * du / (pud[k][2] * pud[k][2]) + dv * dv / (pud[k][3] * pud[k][3]));
        r += 0.25f * (tnoise(u, v, 8, 73 + k) - 0.5f);
        if (r < 1) c = rgbMix(c, rgbScale(waterAt(u, v, 0.6f), 0.75f), smooth01(1.0f, 0.8f, r));
      }
      /* reeds */
      if (hashf((int)(u * 32), (int)(v * 32), 75) > 0.9f && fmodf(u * 32, 1) < 0.25f) c = rgbScale(rgb(0.45f, 0.55f, 0.30f), 0.8f);
      return c;
    }
    case P_RUBBLE: {
      Rgb c = rgbMul(cRubble, gimgAt(&gRubbleI, u, v));
      static const float bl[6][4] = {{0.22f, 0.25f, 0.09f, 0.4f}, {0.68f, 0.20f, 0.07f, 1.1f}, {0.48f, 0.55f, 0.11f, 0.2f},
                                     {0.20f, 0.74f, 0.07f, 0.9f}, {0.80f, 0.70f, 0.09f, 0.6f}, {0.45f, 0.90f, 0.05f, 0.3f}};
      for (int k = 0; k < 6; k++) {
        float sh;
        float d = blockAt(u, v, bl[k][0], bl[k][1], bl[k][2], bl[k][3], &sh);
        if (d < 0) c = rgbScale(cWall, 0.85f + sh + 0.1f * tnoise(u, v, 16, 77));
        else if (d < 0.02f) c = rgbScale(c, 0.6f);
      }
      return c;
    }
    case P_CRATER: {
      Rgb g = gimgAt(&gCraterI, u, v);
      Rgb c = rgbMul(cCrater, g);
      float du = u - 0.5f, dv = v - 0.5f, r = sqrtf(du * du + dv * dv);
      r *= 1 + 0.08f * (tnoise(u, v, 6, 79) - 0.5f);
      float facing = r > 1e-4f ? (-du * -0.62f + -dv * -0.78f) / r : 0; /* toward the light */
      if (r < 0.27f) {
        c = rgbMul(cCraterFloor, g);
        c = rgbScale(c, 1.0f + 0.35f * facing * smooth01(0.1f, 0.27f, r) * -1);
      } else if (r < 0.43f) {
        float k = smooth01(0.27f, 0.33f, r) * smooth01(0.43f, 0.37f, r);
        c = rgbMix(rgbMul(cCraterFloor, g), rgbMul(cCraterRim, g), smooth01(0.27f, 0.33f, r));
        c = rgbMix(c, rgbMul(cCrater, g), smooth01(0.37f, 0.43f, r));
        c = rgbScale(c, 1.0f - 0.25f * facing * (1 - k) + 0.15f * k);
      }
      return c;
    }
    case P_HALF: {
      /* a shot building: four broken stumps on rubble ground */
      Rgb c = rgbMul(cRubble, gimgAt(&gRubbleI, u, v));
      float qx = u < 0.5f ? u : u - 0.5f, qy = v < 0.5f ? v : v - 0.5f;
      int q = (u >= 0.5f) + 2 * (v >= 0.5f);
      float jag = 0.06f * (tnoise(u, v, 12, 81 + q) - 0.5f);
      float d = fmaxf(fabsf(qx - 0.25f), fabsf(qy - 0.25f)) - (0.19f + jag);
      if (d < 0) {
        c = rgbMul(cHalfWallTop, gimgAt(&gHalfTopI, u, v));
        if (d > -0.03f) c = rgbScale(rgbMul(cHalfWall, gimgAt(&gHalfWallI, u, v)), 0.85f);
        if (hashf((int)(u * 40), (int)(v * 40), 83) > 0.93f) c = rgbScale(c, 0.6f);
      } else if (d < 0.025f) {
        c = rgbScale(cWallFoot, 0.55f);
      }
      return c;
    }
    case P_PAD:
    default: return rgbMul(cBasePad, gimgAt(&gPadI, u, v));
  }
}

/* --- river and deep sea --- */

typedef struct WaterPiece { Edges e; int shallow[4]; int deep; } WaterPiece;

static Rgb riverAt(const void *ctx, float u, float v) {
  const WaterPiece *w = ctx;
  if (w->deep) {
    /* deep sea, shading to the river's colour towards the sides that are
       not deep */
    float d = 1e3f;
    if (w->shallow[S_TOP]) d = fminf(d, v);
    if (w->shallow[S_BOTTOM]) d = fminf(d, 1 - v);
    if (w->shallow[S_LEFT]) d = fminf(d, u);
    if (w->shallow[S_RIGHT]) d = fminf(d, 1 - u);
    /* The sea falls away at its edge: the river's colour stops at the
       square's side and the deep sea starts part way deep, so a corner the
       game has no piece for leaves only a small step. */
    return waterAt(u, v, d > 1 ? 1 : 0.55f + 0.45f * smooth01(0.0f, 0.3f, d));
  }
  float d = edgeDist(&w->e, EDGE, u, v, 0.19f, 0.06f, 0.30f, 0, 0);
  Rgb water = waterAt(u, v, 0);
  if (d >= 0.025f) return rgbMix(water, rgbMul(cShore, gimgAt(&gShoreI, u, v)), 0.22f * smooth01(0.10f, 0.025f, d));
  if (d >= -0.025f) return rgbMix(cFoam, water, 0.25f);
  Rgb sand = rgbMul(cShore, gimgAt(&gShoreI, u, v));
  return rgbScale(sand, 0.9f + 0.15f * smooth01(-0.025f, -0.12f, d));
}

/* --- roads --- */

#define LANE_U 1
#define LANE_L 2
#define LANE_R 4
#define LANE_D 8

typedef struct RoadPiece { Edges e; int lanes; } RoadPiece;

static Rgb roadSurface(float u, float v) {
  /* the road image's dark metal plates, without its painted lines */
  float n = tfbm(u, v, 16, 2, 85);
  Rgb c = rgb((46 + 16 * n) / 255.0f, (46 + 16 * n) / 255.0f, (58 + 16 * n) / 255.0f);
  if (fmodf(u * 4, 1) < 0.035f || fmodf(v * 4, 1) < 0.035f) c = rgbScale(c, 0.65f);
  return c;
}

static Rgb roadAt(const void *ctx, float u, float v) {
  const RoadPiece *r = ctx;
  const float kerb = 3.5f / 16, line = 0.5f / 16, rail = 2.5f / 16;
  float dk = edgeDist(&r->e, EDGE, u, v, kerb, 0, 0.30f, kerb, 0);
  float dw = edgeDist(&r->e, WATER, u, v, rail, 0, 0.30f, 0, 0);
  if (dw < dk) {
    if (dw < -line) return waterAt(u, v, 0);
    if (dw < line) return rgbScale(cBridgeRail, 0.95f - 0.25f * (fmodf(fabsf(u - v) * 8, 1) < 0.15f));
  }
  Rgb c = roadSurface(u, v);
  if (dk < -line) return rgbScale(c, 0.85f);
  if (dk < line) return cKerbGlow;
  c = rgbMix(c, rgbScale(cKerbGlow, 0.6f), 0.35f * expf(-(dk - line) / 0.03f));
  /* the line down the middle, a dash to each side the road goes on to */
  float d = fminf(dk, dw);
  if (d > line * 2) {
    const float half = 1.0f / 16;
    int on = 0;
    if ((r->lanes & LANE_R) && fabsf(v - 0.5f) < half && u > 0.5625f && u < 0.9375f) on = 1;
    if ((r->lanes & LANE_L) && fabsf(v - 0.5f) < half && u > 0.0625f && u < 0.4375f) on = 1;
    if ((r->lanes & LANE_D) && fabsf(u - 0.5f) < half && v > 0.5625f && v < 0.9375f) on = 1;
    if ((r->lanes & LANE_U) && fabsf(u - 0.5f) < half && v > 0.0625f && v < 0.4375f) on = 1;
    if (on) c = cRoadLines;
  }
  return c;
}

/* --- buildings --- */

static Rgb buildingAt(const void *ctx, float u, float v) {
  const Edges *e = ctx;
  const float wall = 2.0f / 16, foot = 0.6f / 16;
  float d = edgeDist(e, EDGE, u, v, wall, 0, 0, wall, 1);
  if (d < 0) {
    /* the cap along the wall's top; its outer rim dark, a wall seen from
       straight above */
    float edgeOut = 1e3f;
    if (e->side[S_TOP]) edgeOut = fminf(edgeOut, v);
    if (e->side[S_BOTTOM]) edgeOut = fminf(edgeOut, 1 - v);
    if (e->side[S_LEFT]) edgeOut = fminf(edgeOut, u);
    if (e->side[S_RIGHT]) edgeOut = fminf(edgeOut, 1 - u);
    if (edgeOut < foot) return rgbScale(cWallFoot, 0.75f);
    return rgbMul(cWallTop, gimgAt(&gWallTopI, u, v));
  }
  /* a little brighter than the colour, as the 3D view's sun leaves a roof */
  Rgb c = rgbScale(rgbMul(cRoof, gimgAt(&gRoofI, u, v)), 1.15f);
  if (d < 0.4f / 16) return rgbScale(cWallFoot, 0.8f);
  /* the parapet's shadow on the roof */
  return rgbScale(c, 0.8f + 0.2f * smooth01(0.03f, 0.12f, d));
}

/* --- forest --- */

typedef struct ForestPiece { Edges e; Canvas canopy; } ForestPiece;

/* ------------------------------------------------------------------ */
/* The pieces and the neighbours each stands for                       */
/* ------------------------------------------------------------------ */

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

/* A neighbourhood from a picture: 8 characters, one a neighbour. */
static void hood(const char *s, BYTE out[8]) {
  for (int i = 0; i < 8; i++) {
    switch (s[i]) {
      case 'R': out[i] = ROAD; break;
      case 'W': out[i] = RIVER; break;
      case 'D': out[i] = DEEP_SEA; break;
      case 'F': out[i] = FOREST; break;
      case 'X': out[i] = BUILDING; break;
      default: out[i] = GRASS; break;
    }
  }
}

/* Edges from a neighbourhood: a side is EDGE where its neighbour is not
 * `same`, WATER where it is river; a nub where both sides beside a corner
 * are `same` and the corner is not. */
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
  const int cornerAt[4][3] = {{0, 1, 3}, {2, 1, 4}, {5, 6, 3}, {7, 6, 4}};
  for (int k = 0; k < 4; k++)
    e.nub[k] = n[cornerAt[k][1]] == same && n[cornerAt[k][2]] == same && n[cornerAt[k][0]] != same;
  return e;
}

typedef struct RoadDef { const char *name; int tile; const char *hood; int lanes; } RoadDef;

static const RoadDef kRoads[] = {
    {"road_horizontal", ROAD_HORZ, "...RR...", LANE_L | LANE_R},
    {"road_vertical", ROAD_VERT, ".R....R.", LANE_U | LANE_D},
    {"road_corner1", ROAD_CORNER1, "....R.R.", LANE_R | LANE_D},
    {"road_corner2", ROAD_CORNER2, "...R..R.", LANE_L | LANE_D},
    {"road_corner3", ROAD_CORNER3, ".R.R....", LANE_U | LANE_L},
    {"road_corner4", ROAD_CORNER4, ".R..R...", LANE_U | LANE_R},
    {"road_corner5_solid", ROAD_CORNER5, "....R.RR", 0},
    {"road_corner6_solid", ROAD_CORNER6, "...R.RR.", 0},
    {"road_corner7_solid", ROAD_CORNER7, "RR.R....", 0},
    {"road_corner8_solid", ROAD_CORNER8, ".RR.R...", 0},
    {"road_solid", ROAD_SOLID, "RRRRRRRR", 0},
    {"road_crossroads", ROAD_CROSS, ".R.RR.R.", LANE_U | LANE_L | LANE_R | LANE_D},
    {"road_t1", ROAD_T1, "...RR.R.", LANE_L | LANE_R | LANE_D},
    {"road_t2", ROAD_T2, ".R.R..R.", LANE_U | LANE_L | LANE_D},
    {"road_t3", ROAD_T3, ".R.RR...", LANE_U | LANE_L | LANE_R},
    {"road_t4", ROAD_T4, ".R..R.R.", LANE_U | LANE_R | LANE_D},
    {"road_side1", ROAD_SIDE1, ".RR.R.RR", 0},
    {"road_side2", ROAD_SIDE2, "...RRRRR", 0},
    {"road_side3", ROAD_SIDE3, "RR.R.RR.", 0},
    {"road_side4", ROAD_SIDE4, "RRRRR...", 0},
    /* road beside water; the sides that are neither water nor the road's
       own way on are left open, as the game draws the same piece whatever
       is there */
    {"road_water1", ROAD_WATER1, ".W....R.", LANE_U | LANE_D},
    {"road_water2", ROAD_WATER2, "...RW...", LANE_L | LANE_R},
    {"road_water3", ROAD_WATER3, ".R....W.", LANE_U | LANE_D},
    {"road_water4", ROAD_WATER4, "...WR...", LANE_L | LANE_R},
    {"road_water5_corner", ROAD_WATER5, ".W.WR.R.", LANE_R | LANE_D},
    {"road_water6_corner", ROAD_WATER6, ".W.RW.R.", LANE_L | LANE_D},
    {"road_water7_corner", ROAD_WATER7, ".R.RW.W.", LANE_U | LANE_L},
    {"road_water8_corner", ROAD_WATER8, ".R.WR.W.", LANE_U | LANE_R},
    {"road_water_horizontal", ROAD_WATER9, ".W.RR.W.", LANE_L | LANE_R},
    {"road_water_vertical", ROAD_WATER10, ".R.WW.R.", LANE_U | LANE_D},
    {"road_water_lone", ROAD_WATER11, ".W.WW.W.", 0},
};

typedef struct NamedTile { const char *name; int tile; const char *hood; } NamedTile;

static const NamedTile kRivers[] = {
    {"river_surround", RIVER_SURROUND, "........"},
    {"river_end1", RIVER_END1, "....W..."},
    {"river_end2", RIVER_END2, "...W...."},
    {"river_end3", RIVER_END3, "......W."},
    {"river_end4", RIVER_END4, ".W......"},
    {"river_corner1", RIVER_CORN1, "....W.WW"},
    {"river_corner2", RIVER_CORN2, "...W.WW."},
    {"river_corner3", RIVER_CORN3, ".WW.W..."},
    {"river_corner4", RIVER_CORN4, "WW.W...."},
    {"river_side1", RIVER_SIDE1, "...WW..."},
    {"river_side2", RIVER_SIDE2, ".W....W."},
    {"river_oneside1", RIVER_ONESIDE1, ".WW.W.WW"},
    {"river_oneside2", RIVER_ONESIDE2, "WWWWW..."},
    {"river_oneside3", RIVER_ONESIDE3, "WW.W.WW."},
    {"river_oneside4", RIVER_ONESIDE4, "...WWWWW"},
    {"river_solid", RIVER_SOLID, "WWWWWWWW"},
};

static const NamedTile kSeas[] = {
    {"deep_sea", DEEP_SEA_SOLID, "DDDDDDDD"},
    {"deep_sea_corner1", DEEP_SEA_CORN1, "WWWWDWDD"},
    {"deep_sea_corner2", DEEP_SEA_CORN2, "WWWDWDDW"},
    {"deep_sea_corner3", DEEP_SEA_CORN3, "WDDWDWWW"},
    {"deep_sea_corner4", DEEP_SEA_CORN4, "DDWDWWWW"},
    {"deep_sea_side1", DEEP_SEA_SIDE1, "DDDWDDDD"},
    {"deep_sea_side2", DEEP_SEA_SIDE2, "DDDDDDWD"},
    {"deep_sea_side3", DEEP_SEA_SIDE3, "DWDDDDDD"},
    {"deep_sea_side4", DEEP_SEA_SIDE4, "DDDDWDDD"},
};

static const NamedTile kForests[] = {
    {"forest", FOREST, "FFFFFFFF"},
    {"forest_bottomright", FOREST_BR, "....F.F."},
    {"forest_bottomleft", FOREST_BL, "...F..F."},
    {"forest_aboveleft", FOREST_AL, ".F.F...."},
    {"forest_aboveright", FOREST_AR, ".F..F..."},
    {"forest_above", FOREST_ABOVE, ".F......"},
    {"forest_below", FOREST_BELOW, "......F."},
    {"forest_left", FOREST_LEFT, "...F...."},
    {"forest_right", FOREST_RIGHT, "....F..."},
    {"forest_single", FOREST_SINGLE, "........"},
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

/* Averages of the written ground, for [MapPalette]. */
typedef struct Mean { const char *key; Rgb c; } Mean;
static Mean gMeans[16];
static int gMeanCount;
static void noteMean(const char *key, const Canvas *cv) {
  double s[3] = {0, 0, 0}, a = 0;
  for (int i = 0; i < cv->w * cv->h; i++) {
    for (int c = 0; c < 3; c++) s[c] += cv->p[i * 4 + c];
    a += cv->p[i * 4 + 3];
  }
  if (a <= 0) return;
  gMeans[gMeanCount].key = key;
  gMeans[gMeanCount].c = rgb((float)(s[0] / a), (float)(s[1] / a), (float)(s[2] / a));
  gMeanCount++;
}

/* ------------------------------------------------------------------ */
/* Things that stand on the map                                        */
/* ------------------------------------------------------------------ */

/* The tank, its gun twice as thick as the model's so it shows which way
 * the tank faces at 16 x 16. */
static void meshTank(Scene3dMesh *m, const uint8_t side[4], float lift) {
  buildMesh(m, buildTank, lift > 0 ? &lift : NULL, &gTankImg, 0.65f, 0.65f, side);
  for (uint32_t i = 0; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    if (matOf(v) != (int)SCENE3D_MATERIAL_GUN) continue;
    v->pos[0] *= 2.0f;
    v->pos[1] = kGunY + lift + (v->pos[1] - kGunY - lift) * 2.0f;
  }
}

/* The boat's size in a square: the saucer is longer than a square, so it and
 * the tank on it are drawn smaller to fit. */
static const float kBoatFit = 0.75f;

static void writeTanks(void) {
  static const char *kSet[3] = {"self", "good", "evil"};
  const uint8_t *side[3] = {kSideSelf, kSideGood, kSideEvil};
  Scene3dMesh boat;
  buildMesh(&boat, buildBoat, NULL, NULL, 0, 0, kSideSelf);
  for (int s = 0; s < 3; s++) {
    Scene3dMesh tank, tankUp;
    meshTank(&tank, side[s], 0);
    meshTank(&tankUp, side[s], 0.10f); /* BoatDeckHeight */
    for (int f = 0; f < 16; f++) {
      float turn = f * 22.5f * DEG;
      char name[40];
      Canvas cv = cvNew(TS, TS);
      gBandSide = side[s];
      gBandLift = 0;
      raster(&cv, &tank, &gTankImg, placeAt(0.5f, 0.5f, 1.0f, turn), 0);
      snprintf(name, sizeof name, "tank_%s_%02d", kSet[s], f);
      put(&cv, name, G_TANK);
      cvFree(&cv);
      cv = cvNew(TS, TS);
      gBandSide = NULL;
      raster(&cv, &boat, NULL, placeAt(0.5f, 0.5f, kBoatFit, turn), 0);
      gBandSide = side[s];
      gBandLift = 0.10f;
      raster(&cv, &tankUp, &gTankImg, placeAt(0.5f, 0.5f, kBoatFit, turn), 0);
      gBandSide = NULL;
      snprintf(name, sizeof name, "tank_%sboat_%02d", kSet[s], f);
      put(&cv, name, G_TANKBOAT);
      cvFree(&cv);
    }
    scene3dMeshFree(&tank);
    scene3dMeshFree(&tankUp);
  }
  scene3dMeshFree(&boat);
}

/* The 3D stages the pillbox is drawn at: whole (0) to dead (15). */
static PillStage gPillStages[6] = {
    {0, {0, 0, 0, 0, 0, 0, 0, 0}, 0.0f, 0, 0},
    {3, {0, 0.35f, 0, 0, 0, 0.25f, 0, 0}, 0.2f, 0, 0},
    {6, {0, -1, 0.6f, 0, 0, -1, 0.3f, 0}, 0.4f, 1, 0},
    {9, {-1, -1, 0.85f, 0.35f, -1, -1, -1, 0.5f}, 0.6f, 1, 0},
    {12, {-1, -1, -1, 0.45f, -1, -1, -1, -1}, 0.8f, 2, 0},
    {15, {-1, -1, -1, -1, -1, -1, -1, -1}, 0.9f, 2, 1},
};

/* The eight lights round the pillbox's platform show its armour: the first
 * `lit` of them, clockwise from north, stay lit and the rest go dark. */
static void pillLights(Scene3dMesh *m, int lit) {
  for (uint32_t i = 0; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    if (matOf(v) != (int)SCENE3D_MATERIAL_GLOW) continue;
    float r = hypotf(v->pos[0], v->pos[2]);
    if (r < 0.36f || r > 0.44f || v->pos[1] > 0.1f) continue;
    float a = atan2f(v->pos[0], -v->pos[2]);
    if (a < 0) a += 2 * PI;
    int k = (int)floorf(a / (PI / 4));
    if (k >= lit) {
      v->tag[0] = SCENE3D_MATERIAL_PLAIN;
      v->rgba[0] = 40; v->rgba[1] = 40; v->rgba[2] = 48;
    }
  }
}

static void writePills(void) {
  Plain grass = {P_GRASS};
  for (int s = 0; s < 2; s++) {
    const uint8_t *side = s ? kSideEvil : kSideGood;
    for (int armour = 0; armour < 16; armour++) {
      int stage = 15 - armour, pick = 0;
      for (int k = 0; k < 6; k++)
        if (gPillStages[k].stage <= stage) pick = k;
      Scene3dMesh m;
      buildMesh(&m, buildPill, &gPillStages[pick], NULL, 0, 0, side);
      pillLights(&m, (armour * 8 + 14) / 15);
      Canvas obj = cvNew(TS, TS), cv = cvNew(TS, TS);
      raster(&obj, &m, NULL, placeAt(0.5f, 0.5f, 1.0f, 0), 0);
      cvGround(&cv, plainAt, &grass);
      cvShadow(&cv, &obj, 0.45f);
      cvOver(&cv, &obj);
      char name[40];
      snprintf(name, sizeof name, "pillbox_%s_%02d", s ? "evil" : "good", armour);
      put(&cv, name, G_PILL);
      if (s && armour == 15) put(&cv, "pillbox_evil15", G_PILL);
      cvFree(&obj);
      cvFree(&cv);
      scene3dMeshFree(&m);
    }
  }
}

static void writeBases(void) {
  static const char *kName[3] = {"base_good", "base_evil", "base_neutral"};
  const uint8_t *side[3] = {kSideGood, kSideEvil, kSideNeutral};
  Plain pad = {P_PAD};
  for (int s = 0; s < 3; s++) {
    Scene3dMesh m;
    buildMesh(&m, buildBase, NULL, NULL, 0, 0, side[s]);
    Canvas obj = cvNew(TS, TS), cv = cvNew(TS, TS);
    raster(&obj, &m, NULL, placeAt(0.5f, 0.5f, 1.0f, 0), 0);
    cvGround(&cv, plainAt, &pad);
    cvShadow(&cv, &obj, 0.4f);
    cvOver(&cv, &obj);
    put(&cv, kName[s], G_BASE);
    cvFree(&obj);
    cvFree(&cv);
    scene3dMeshFree(&m);
  }
}

static Rgb riverPlain(const void *ctx, float u, float v) { (void)ctx; return waterAt(u, v, 0); }

/* boat0..7: the bow points away from the land the game found beside it
 * (screenCalcBoat): north, south, east, west, then north-east, south-east,
 * south-west and north-west. */
static void writeBoats(void) {
  static const float kBow[8] = {0, 180, 90, 270, 45, 135, 225, 315};
  static const char *kHood[8] = {"WWWWW...", "...WWWWW", "WWW.WWWW", "WWWW.WWW",
                                 "WWW.WW..", "....WWWW", "...W.WWW", "WWWW.W.."};
  Scene3dMesh m;
  buildMesh(&m, buildBoat, NULL, NULL, 0, 0, kSideSelf);
  for (int k = 0; k < 8; k++) {
    BYTE n[8];
    for (int i = 0; i < 8; i++) n[i] = kHood[k][i] == 'W' ? RIVER : GRASS;
    char name[16];
    snprintf(name, sizeof name, "boat%d", k);
    expectPiece(name, screenCalcBoat, n, BOAT_0 + k);
    Canvas obj = cvNew(TS, TS), cv = cvNew(TS, TS);
    raster(&obj, &m, NULL, placeAt(0.5f, 0.5f, kBoatFit, kBow[k] * DEG), 0);
    cvGround(&cv, riverPlain, NULL);
    cvShadow(&cv, &obj, 0.35f);
    cvOver(&cv, &obj);
    put(&cv, name, G_BOAT);
    if (k == 0) noteMean("Boat", &obj);
    cvFree(&obj);
    cvFree(&cv);
  }
  scene3dMeshFree(&m);
}

static void writeMine(void) {
  Scene3dMesh m;
  buildMesh(&m, buildMine, NULL, NULL, 0, 0, kSideSelf);
  Canvas cv = cvNew(TS, TS);
  /* Bigger than the model, so that its yellow cross reaches nearly to the
     sprite's corners and its bars are two pixels wide, as the other skins'
     mines are; the orb and spikes are then not a speck at 16 x 16. */
  raster(&cv, &m, NULL, placeAt(0.5f, 0.5f, 1.35f, 0), 0);
  put(&cv, "mine", G_MINE);
  cvFree(&cv);
  scene3dMeshFree(&m);
}

/* The builder: three walking frames, 3 x 4 pixels, and under his hover disc
 * (the helicopter) a whole square. Each is fitted to its sprite. */
static void writeBuilder(void) {
  static const int kPoses[3] = {SCENE3D_BUILDER_STAND, SCENE3D_BUILDER_WALK_A, SCENE3D_BUILDER_WALK_B};
  Scene3dMesh m[3];
  float ex = 0, ez = 0;
  for (int i = 0; i < 3; i++) {
    Pose p = {kPoses[i], 0};
    buildMesh(&m[i], buildBuilder, &p, NULL, 0, 0, kBuilderPlain);
    for (uint32_t k = 0; k < m[i].vertCount; k++) {
      ex = fmaxf(ex, fabsf(m[i].verts[k].pos[0]));
      ez = fmaxf(ez, fabsf(m[i].verts[k].pos[2]));
    }
  }
  int w = LGM_WIDTH * K2, h = LGM_HEIGHT * K2;
  float sc = fminf(w / (2 * ex), h / (2 * ez)) * 0.97f;
  for (int i = 0; i < 3; i++) {
    Canvas cv = cvNew(w, h);
    Place pl = {w / 2.0f, h / 2.0f, sc, 0, 0};
    raster(&cv, &m[i], NULL, pl, 0);
    char name[16];
    snprintf(name, sizeof name, "lgm_frame%d", i);
    put(&cv, name, G_LGM);
    cvFree(&cv);
    scene3dMeshFree(&m[i]);
  }
  Scene3dMesh chute;
  Pose p = {0, 1};
  buildMesh(&chute, buildBuilder, &p, NULL, 0, 0, kBuilderPlain);
  float r = 0;
  for (uint32_t k = 0; k < chute.vertCount; k++)
    r = fmaxf(r, hypotf(chute.verts[k].pos[0], chute.verts[k].pos[2]));
  Canvas cv = cvNew(TS, TS);
  raster(&cv, &chute, NULL, placeAt(0.5f, 0.5f, 0.47f / r, 0), 0);
  put(&cv, "lgm_helicopter", G_LGM);
  cvFree(&cv);
  scene3dMeshFree(&chute);
}

/* A shell in flight is a few pixels: the 3D shell's glowing bolt, its halo
 * and the start of its lime-to-cyan tail, drawn straight into each
 * direction's own box (3 x 4 north, 4 x 3 east, 4 x 4 diagonal). */
static void writeShells(void) {
  for (int d = 0; d < 16; d++) {
    char name[16];
    snprintf(name, sizeof name, "shell_%02d", d);
    const TileMapEntry *e = tileEntry(name);
    int w = e->width * K2, h = e->height * K2;
    Canvas cv = cvNew(w, h);
    float a = d * 22.5f * DEG, dx = sinf(a), dy = -cosf(a);
    float reach = 0.5f * (fabsf(dx) * w + fabsf(dy) * h);  /* centre to box edge along the way */
    float hx = w / 2.0f + dx * reach * 0.42f, hy = h / 2.0f + dy * reach * 0.42f; /* the bolt */
    float boltR = 0.55f * K2, tail = reach * 1.5f;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        float px = x + 0.5f - hx, py = y + 0.5f - hy;
        float along = -(px * dx + py * dy), across = fabsf(px * dy - py * dx);
        float bolt = smooth01(boltR * 1.25f, boltR * 0.6f, hypotf(px, py));
        float halo = clampf(1 - hypotf(px, py) / (boltR * 2.2f), 0, 1);
        float tl = (along > 0 && along < tail) ? (1 - along / tail) : 0;
        float tw = smooth01(boltR * (0.9f - 0.4f * (1 - tl)), 0.2f * boltR, across) * tl;
        Rgb cb = rgb(200 / 255.0f, 1, 150 / 255.0f), ch = rgb(0.45f, 1, 0.3f);
        Rgb ct = rgbMix(rgb(0.25f, 0.9f, 0.95f), rgb(0.35f, 1, 0.4f), tl);
        float ab = bolt, ah = 0.55f * halo * halo, at = 0.9f * tw;
        float aSum = 1 - (1 - ab) * (1 - ah) * (1 - at);
        Rgb c = rgbScale(ct, at);
        c = rgbMix(c, ch, ah);
        c = rgbMix(c, rgbMix(cb, rgb(1, 1, 1), 0.4f), ab);
        float *q = &cv.p[(y * w + x) * 4];
        q[0] = c.r * aSum; q[1] = c.g * aSum; q[2] = c.b * aSum; q[3] = aSum;
      }
    put(&cv, name, G_SHELL);
    cvFree(&cv);
  }
}

/* explosion1..8 are the 3D view's explosion_0..7, seen from above, a little
 * smaller so the shock ring stays inside the square. */
static void writeExplosions(void) {
  for (int k = 0; k < 8; k++) {
    Burst b = {k};
    Scene3dMesh m;
    buildMesh(&m, buildBurst, &b, &gFxImg, 0.625f, 0.75f, kSideSelf);
    Canvas cv = cvNew(TS, TS);
    raster(&cv, &m, &gFxImg, placeAt(0.5f, 0.5f, 0.56f, 0), 1);
    for (int y = 0; y < TS; y++)
      for (int x = 0; x < TS; x++) {
        float r = hypotf(x + 0.5f - TS / 2.0f, y + 0.5f - TS / 2.0f) / TS;
        float f = smooth01(0.5f, 0.43f, r);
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

static void writePlainGround(void) {
  static const struct { const char *name; int kind; const char *key; } kP[] = {
      {"grass", P_GRASS, "Grass"}, {"swamp", P_SWAMP, "Swamp"}, {"rubble", P_RUBBLE, "Rubble"},
      {"crater", P_CRATER, "Crater"}, {"crater_single", P_CRATER, NULL}, {"shot_building", P_HALF, "HalfBuilding"}};
  for (unsigned i = 0; i < sizeof kP / sizeof kP[0]; i++) {
    Plain p = {kP[i].kind};
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, plainAt, &p);
    if (kP[i].kind == P_HALF) hive2dWreck(&cv);
    put(&cv, kP[i].name, G_PLAIN);
    if (kP[i].key) noteMean(kP[i].key, &cv);
    cvFree(&cv);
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
    /* a road counts as water to a river's banks; the pictures have none */
    for (int k = 0; k < 4; k++) w.e.nub[k] = 0;
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, riverAt, &w);
    put(&cv, kRivers[i].name, G_RIVER);
    if (kRivers[i].tile == RIVER_SOLID) noteMean("River", &cv);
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
    /* The corner pieces stand for the two sides and the corner between them
       not being deep; the side pieces for one side of river. */
    for (int s = 0; s < 4; s++) w.shallow[s] = n[sideAt[s]] != DEEP_SEA;
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, riverAt, &w);
    put(&cv, kSeas[i].name, G_SEA);
    if (kSeas[i].tile == DEEP_SEA_SOLID) noteMean("DeepSea", &cv);
    cvFree(&cv);
  }
}

static void writeRoads(void) {
  for (unsigned i = 0; i < sizeof kRoads / sizeof kRoads[0]; i++) {
    BYTE n[8];
    hood(kRoads[i].hood, n);
    expectPiece(kRoads[i].name, screenCalcRoad, n, kRoads[i].tile);
    RoadPiece r;
    r.e = edgesOf(n, ROAD, 1);
    r.lanes = kRoads[i].lanes;
    /* Beside water the game shows the same piece whatever the other sides
       are, so those are drawn open. */
    if (kRoads[i].tile >= ROAD_WATER1 && kRoads[i].tile <= ROAD_WATER11) {
      for (int s = 0; s < 4; s++)
        if (r.e.side[s] == EDGE) r.e.side[s] = OPEN;
      for (int k = 0; k < 4; k++) r.e.nub[k] = 0;
    }
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, roadAt, &r);
    put(&cv, kRoads[i].name, G_ROAD);
    if (kRoads[i].tile == ROAD_HORZ) noteMean("Road", &cv);
    cvFree(&cv);
  }
}

/* The building pieces are the 47 ways a square's eight neighbours can be
 * building, once a corner square is only counted where both sides beside it
 * are building. Each piece's neighbours are read back from the game: every
 * one of the 256 neighbourhoods is put to screenCalcBuilding, and a piece
 * must come back from exactly one of the 47. */
static Rgb grassGround(const void *ctx, float u, float v) {
  (void)ctx;
  return grassAt(u, v);
}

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
  for (unsigned i = 0; i < sizeof kBuildings / sizeof kBuildings[0]; i++) {
    int t = kBuildings[i].tile;
    if (rep[t] < 0) {
      printf("2d: %s never drawn by the game\n", kBuildings[i].name);
      gFailures++;
      continue;
    }
    BYTE n[8];
    for (int k = 0; k < 8; k++) n[k] = (rep[t] >> k & 1) ? BUILDING : GRASS;
    Canvas cv = cvNew(TS, TS);
    cvGround(&cv, grassGround, NULL);
    hive2dBuilding(&cv, n);
    put(&cv, kBuildings[i].name, G_BUILD);
    if (t == BUILD_SOLID) noteMean("Building", &cv);
    cvFree(&cv);
  }
}

/* The forest: the 3D view's trees seen from above, four to a square at the
 * places the 3D view plants them, over the forest floor. The pattern
 * repeats every square. A side that is not forest keeps a strip of grass:
 * a tree whose middle is in it is left out, and what is left of the
 * canopy stops at the strip. */
static void writeForests(void) {
#define NTREE 7
  static const float kSlot[NTREE][2] = {{0.16f, 0.17f}, {0.53f, 0.09f}, {0.86f, 0.33f}, {0.36f, 0.47f},
                                        {0.70f, 0.66f}, {0.13f, 0.76f}, {0.46f, 0.88f}};
  static const int kVariant[NTREE] = {0, 2, 1, 3, 2, 0, 1};
  static const float kTurn[NTREE] = {0.4f, 2.1f, 4.0f, 5.3f, 1.2f, 3.3f, 0.9f};
  static const float kScale[NTREE] = {0.72f, 0.64f, 0.70f, 0.76f, 0.66f, 0.68f, 0.70f};
  Scene3dMesh trees[4];
  for (int k = 0; k < 4; k++) {
    TreeJob t = {k, 0};
    buildMesh(&trees[k], buildTree, &t, &gTreeImg, 0.875f, 0.375f, kSideSelf);
  }
  for (unsigned i = 0; i < sizeof kForests / sizeof kForests[0]; i++) {
    BYTE n[8];
    hood(kForests[i].hood, n);
    expectPiece(kForests[i].name, screenCalcForest, n, kForests[i].tile);
    Edges e = edgesOf(n, FOREST, 0);
    for (int k = 0; k < 4; k++) e.nub[k] = 0;
    const float inset = 0.07f, wob = 0.05f, round = 0.32f;
    Canvas canopy = cvNew(TS, TS);
    for (int k = 0; k < NTREE; k++)
      for (int oy = -1; oy <= 1; oy++)
        for (int ox = -1; ox <= 1; ox++) {
          float cu = kSlot[k][0] + ox, cv0 = kSlot[k][1] + oy;
          /* the tree's middle must be inside the forest's side of every
             edge, which runs on past the square on its open sides */
          if (edgeDist(&e, EDGE, cu, cv0, inset, wob, round, 0, 0) < 0.06f) continue;
          raster(&canopy, &trees[kVariant[k]], &gTreeImg, placeAt(cu, cv0, kScale[k], kTurn[k]), 0);
        }
    Canvas cv = cvNew(TS, TS);
    for (int y = 0; y < TS; y++)
      for (int x = 0; x < TS; x++) {
        float u = (x + 0.5f) / TS, v = (y + 0.5f) / TS;
        float d = edgeDist(&e, EDGE, u, v, inset, wob, round, 0, 0);
        Rgb floorC = rgbMul(cForestFloor, gimgAt(&gForestI, u, v));
        floorC = rgbMix(floorC, cForestShade, 0.35f * smooth01(0.0f, 0.2f, d));
        Rgb c = rgbMix(grassAt(u, v), floorC, smooth01(-0.015f, 0.015f, d));
        const float *q = &canopy.p[(y * TS + x) * 4];
        float a = q[3] * smooth01(-0.01f, 0.02f, d);
        float *o = &cv.p[(y * TS + x) * 4];
        float k2 = a > 0 ? smooth01(-0.01f, 0.02f, d) : 0;
        o[0] = q[0] * k2 + c.r * (1 - a);
        o[1] = q[1] * k2 + c.g * (1 - a);
        o[2] = q[2] * k2 + c.b * (1 - a);
        o[3] = 1;
      }
    put(&cv, kForests[i].name, G_FOREST);
    if (kForests[i].tile == FOREST) noteMean("Forest", &cv);
    cvFree(&cv);
    cvFree(&canopy);
  }
  for (int k = 0; k < 4; k++) scene3dMeshFree(&trees[k]);
}

/* ------------------------------------------------------------------ */
/* [MapPalette]                                                        */
/* ------------------------------------------------------------------ */

static void hexOf(Rgb c, char out[8]) {
  snprintf(out, 8, "#%02x%02x%02x", (int)(clampf(c.r, 0, 1) * 255 + 0.5f), (int)(clampf(c.g, 0, 1) * 255 + 0.5f),
           (int)(clampf(c.b, 0, 1) * 255 + 0.5f));
}

static void writeMapPalette(const char *skin) {
  char path[1200], hx[8];
  snprintf(path, sizeof path, "%s/skin.ini", skin);
  FILE *f = fopen(path, "a");
  if (!f) { perror(path); gFailures++; return; }
  fputs("\n; The 2D map at a glance: each ground colour is the average of that\n"
        "; ground's own sprite, and the markers are the sides' colours the tanks,\n"
        "; pillboxes and bases are drawn in (the 3D view's own).\n"
        "[MapPalette]\n", f);
  static const char *kOrder[] = {"Grass", "Swamp", "Rubble", "Crater", "Forest", "Road", "River",
                                 "DeepSea", "Boat", "Building", "HalfBuilding"};
  for (unsigned i = 0; i < sizeof kOrder / sizeof kOrder[0]; i++) {
    for (int k = 0; k < gMeanCount; k++)
      if (strcmp(gMeans[k].key, kOrder[i]) == 0) {
        hexOf(gMeans[k].c, hx);
        fprintf(f, "%s=%s\n", kOrder[i], hx);
      }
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
        "; drawn from the game's own tanks.bmp, which a skin does not replace,\n"
        "; so these keep each marker the colour of its team's tank.\n"
        "TeamGrey=#6f6f6f\nTeamKhaki=#c8df00\nTeamGreen=#18b510\nTeamPink=#fd77ff\n"
        "TeamYellow=#ffff31\nTeamLightBlue=#008f9f\nTeamOrange=#ffce00\nTeamLightPurple=#bf00bf\n"
        "TeamAqua=#00ffff\nTeamLightGreen=#31ce31\nTeamLightGrey=#a5a5a5\nTeamRed=#bf0000\n"
        "TeamBlue=#0000bd\nTeamBrown=#808000\nTeamLightPink=#ffc0c0\nTeamPaleGreen=#96ff96\n"
        "TeamPurple=#60127a\n", f);
  fclose(f);
}

/* ------------------------------------------------------------------ */

static void write2d(const char *skin) {
  snprintf(gOut2d, sizeof gOut2d, "%s", skin);
  cGrass = iniColour("Grass");
  cSwamp = iniColour("Swamp");
  cRubble = iniColour("Rubble");
  cCrater = iniColour("Crater");
  cCraterFloor = iniColour("CraterFloor");
  cCraterRim = iniColour("CraterRim");
  cRoadLines = iniColour("RoadLines");
  cForestFloor = iniColour("ForestFloor");
  cForestShade = iniColour("ForestShade");
  cRiver = iniColour("River");
  cDeepSea = iniColour("DeepSea");
  cFoam = iniColour("Foam");
  cShore = iniColour("Shore");
  cWall = iniColour("Wall");
  cWallFoot = iniColour("WallFoot");
  cWallTop = iniColour("WallTop");
  cRoof = iniColour("Roof");
  cHalfWall = iniColour("HalfWall");
  cHalfWallTop = iniColour("HalfWallTop");
  cBridgeRail = iniColour("BridgeRail");
  cBasePad = iniColour("BasePad");
  cKerbGlow = rgb(90 / 255.0f, 1, 235 / 255.0f); /* the road image's glowing edge */
  gGrass = gimgLoad("grass");
  gSwampI = gimgLoad("swamp");
  gRubbleI = gimgLoad("rubble");
  gCraterI = gimgLoad("crater");
  gForestI = gimgLoad("forest_floor");
  gShoreI = gimgLoad("shore");
  gWallTopI = gimgLoad("wall_top");
  gRoofI = gimgLoad("roof");
  gHalfWallI = gimgLoad("half_wall");
  gHalfTopI = gimgLoad("half_wall_top");
  gPadI = gimgLoad("base_pad");
  gRoadI = gimgLoad("road");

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
  writeBuildings();
  writeMapPalette(skin);

  printf("2d: %d files for %d sprites:", gWrote2d, gDoneCount);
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
  printf("\n2d: %d of the game's %d sprites written, %d left built in\n", total - left, total, left);
}
