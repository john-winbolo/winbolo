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
 *Name:          Director Pixels
 *Filename:      director_pixels.c
 *Purpose:
 *  See director_pixels.h.
 *********************************************************/

#include "director_pixels.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../gui/sdl3/overview_hud_layout.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* The src pixels one dst pixel along a row or a column covers: from `first`,
 * `count` of them, their shares at weight[at..]. */
typedef struct DirSpan {
  int first, count, at;
} DirSpan;

/* The spans of dst pixels outFirst.. (outCount of them) over a src line
 * srcLen long whose start is at origin, each src pixel scale dst pixels. The
 * shares are of a dst pixel, so they add up to 1 inside the picture and less
 * at its edges. NULL when out of memory. */
static float *dirSpans(int outFirst, int outCount, int srcLen, double origin, double scale,
                       DirSpan *spans) {
  int most = (int)ceil(1.0 / scale) + 2;
  float *weight = (float *)malloc(sizeof(float) * (size_t)outCount * (size_t)most);
  int o, n = 0;

  if (weight == NULL) return NULL;
  for (o = 0; o < outCount; o++) {
    double a = ((double)(outFirst + o) - origin) / scale;
    double b = ((double)(outFirst + o + 1) - origin) / scale;
    int i;
    if (a < 0.0) a = 0.0;
    if (b > (double)srcLen) b = (double)srcLen;
    spans[o].first = (int)floor(a);
    spans[o].count = 0;
    spans[o].at = n;
    if (b <= a) continue;
    for (i = spans[o].first; (double)i < b && spans[o].count < most; i++) {
      double lo = (a > (double)i) ? a : (double)i;
      double hi = (b < (double)(i + 1)) ? b : (double)(i + 1);
      weight[n++] = (float)((hi - lo) * scale);
      spans[o].count++;
    }
  }
  return weight;
}

static uint8_t dirByte(float v) {
  if (v <= 0.0f) return 0;
  if (v >= 255.0f) return 255;
  return (uint8_t)(v + 0.5f);
}

bool lvDirPixPlace(LvDirPic *dst, const uint8_t *src, int sw, int sh, int spitch, int bytes,
                   double x0, double y0, double scale, float alpha) {
  int ox0, ox1, oy0, oy1, cols, rows, j0, j1, x, y, j;
  DirSpan *colSpan = NULL, *rowSpan = NULL;
  float *colW = NULL, *rowW = NULL, *tmp = NULL;
  bool ok = false;

  if (sw < 1 || sh < 1 || !(scale > 0.0) || !(alpha > 0.0f)) return true;
  /* Smaller than a ten thousandth of its size nothing of it shows, and
     dirSpans' shares are counted in an int. */
  if (scale < 1e-4) return true;
  if ((bytes != 3 && bytes != 4) || spitch < sw * bytes) return false;
  ox0 = (int)floor(x0);
  oy0 = (int)floor(y0);
  ox1 = (int)ceil(x0 + (double)sw * scale);
  oy1 = (int)ceil(y0 + (double)sh * scale);
  if (ox0 < 0) ox0 = 0;
  if (oy0 < 0) oy0 = 0;
  if (ox1 > dst->w) ox1 = dst->w;
  if (oy1 > dst->h) oy1 = dst->h;
  cols = ox1 - ox0;
  rows = oy1 - oy0;
  if (cols <= 0 || rows <= 0) return true;

  colSpan = (DirSpan *)malloc(sizeof(DirSpan) * (size_t)cols);
  rowSpan = (DirSpan *)malloc(sizeof(DirSpan) * (size_t)rows);
  if (colSpan == NULL || rowSpan == NULL) goto done;
  colW = dirSpans(ox0, cols, sw, x0, scale, colSpan);
  rowW = dirSpans(oy0, rows, sh, y0, scale, rowSpan);
  if (colW == NULL || rowW == NULL) goto done;

  /* The src rows the dst rows cover. */
  j0 = sh;
  j1 = 0;
  for (y = 0; y < rows; y++) {
    if (rowSpan[y].count == 0) continue;
    if (rowSpan[y].first < j0) j0 = rowSpan[y].first;
    if (rowSpan[y].first + rowSpan[y].count > j1) j1 = rowSpan[y].first + rowSpan[y].count;
  }
  if (j1 <= j0) {
    ok = true;
    goto done;
  }
  /* Along each src row first: the colour by its own transparency, and the
     transparency, for each dst column. */
  tmp = (float *)malloc(sizeof(float) * 4u * (size_t)cols * (size_t)(j1 - j0));
  if (tmp == NULL) goto done;
  for (j = j0; j < j1; j++) {
    const uint8_t *row = src + (size_t)j * (size_t)spitch;
    float *t = tmp + (size_t)(j - j0) * (size_t)cols * 4u;
    for (x = 0; x < cols; x++) {
      const DirSpan *sp = &colSpan[x];
      const float *w = colW + sp->at;
      float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
      int i;
      for (i = 0; i < sp->count; i++) {
        const uint8_t *p = row + (size_t)(sp->first + i) * (size_t)bytes;
        float cover = w[i];
        if (bytes == 4) {
          float pa = (float)p[3] * (1.0f / 255.0f) * cover;
          r += (float)p[0] * pa;
          g += (float)p[1] * pa;
          b += (float)p[2] * pa;
          a += pa;
        } else {
          r += (float)p[0] * cover;
          g += (float)p[1] * cover;
          b += (float)p[2] * cover;
          a += cover;
        }
      }
      t[x * 4 + 0] = r;
      t[x * 4 + 1] = g;
      t[x * 4 + 2] = b;
      t[x * 4 + 3] = a;
    }
  }
  /* Then down each column, laid over dst. */
  for (y = 0; y < rows; y++) {
    const DirSpan *sp = &rowSpan[y];
    const float *w = rowW + sp->at;
    uint8_t *out = dst->px + (size_t)(oy0 + y) * (size_t)dst->pitch + (size_t)ox0 * 3u;
    if (sp->count == 0) continue;
    for (x = 0; x < cols; x++) {
      float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f, keep;
      int i;
      for (i = 0; i < sp->count; i++) {
        const float *t = tmp + ((size_t)(sp->first + i - j0) * (size_t)cols + (size_t)x) * 4u;
        r += t[0] * w[i];
        g += t[1] * w[i];
        b += t[2] * w[i];
        a += t[3] * w[i];
      }
      a *= alpha;
      if (a <= 0.0f) continue;
      keep = 1.0f - a;
      if (keep < 0.0f) keep = 0.0f;
      out[x * 3 + 0] = dirByte((float)out[x * 3 + 0] * keep + r * alpha);
      out[x * 3 + 1] = dirByte((float)out[x * 3 + 1] * keep + g * alpha);
      out[x * 3 + 2] = dirByte((float)out[x * 3 + 2] * keep + b * alpha);
    }
  }
  ok = true;
done:
  free(tmp);
  free(colW);
  free(rowW);
  free(colSpan);
  free(rowSpan);
  return ok;
}

void lvDirPixMask(LvDirPic *dst, const float *mask, int mw, int mh, int left, int top,
                  const uint8_t colour[3], float opacity) {
  int x, y;

  for (y = 0; y < mh; y++) {
    int dy = top + y;
    uint8_t *row;
    if (dy < 0 || dy >= dst->h) continue;
    row = dst->px + (size_t)dy * (size_t)dst->pitch;
    for (x = 0; x < mw; x++) {
      int dx = left + x;
      float a = mask[(size_t)y * (size_t)mw + (size_t)x] * opacity;
      uint8_t *p;
      int c;
      if (a <= 0.0f || dx < 0 || dx >= dst->w) continue;
      if (a > 1.0f) a = 1.0f;
      p = row + (size_t)dx * 3u;
      for (c = 0; c < 3; c++) {
        p[c] = dirByte((float)p[c] + ((float)colour[c] - (float)p[c]) * a);
      }
    }
  }
}

/* One pass of a box blur `r` pixels each way along a line of n values `stride`
 * apart, outside the line taken as 0. */
static void dirBoxLine(float *v, int n, int stride, int r, float *line) {
  float sum = 0.0f, scale = 1.0f / (float)(2 * r + 1);
  int i;

  for (i = 0; i < n; i++) line[i] = v[(size_t)i * (size_t)stride];
  for (i = 0; i < r && i < n; i++) sum += line[i];
  for (i = 0; i < n; i++) {
    if (i + r < n) sum += line[i + r];
    if (i - r - 1 >= 0) sum -= line[i - r - 1];
    v[(size_t)i * (size_t)stride] = sum * scale;
  }
}

void lvDirPixHalo(const float *mask, int w, int h, float radius, float soft, float *out) {
  int reach, x, y, dx, dy, pass, r;
  float *line;

  if (radius > LV_DIR_HALO_PX_MAX) radius = LV_DIR_HALO_PX_MAX;
  if (soft > LV_DIR_HALO_PX_MAX) soft = LV_DIR_HALO_PX_MAX;
  reach = (int)ceil(radius + 0.5f);

  /* Grown: each pixel the most of the mask within the radius, a pixel at
     the circle's edge by how far it is inside, for smooth round ends. */
  for (y = 0; y < h; y++) {
    for (x = 0; x < w; x++) {
      float most = 0.0f;
      for (dy = -reach; dy <= reach; dy++) {
        int sy = y + dy;
        if (sy < 0 || sy >= h) continue;
        for (dx = -reach; dx <= reach; dx++) {
          int sx = x + dx;
          float inside, v;
          if (sx < 0 || sx >= w) continue;
          inside = radius + 0.5f - sqrtf((float)(dx * dx + dy * dy));
          if (inside <= 0.0f) continue;
          if (inside > 1.0f) inside = 1.0f;
          v = mask[(size_t)sy * (size_t)w + (size_t)sx] * inside;
          if (v > most) most = v;
        }
      }
      out[(size_t)y * (size_t)w + (size_t)x] = most;
    }
  }
  /* Blurred: three box passes each way, about a Gaussian of soft pixels. */
  r = (int)floor(soft + 0.5f);
  if (r < 1) return;
  line = (float *)malloc(sizeof(float) * (size_t)((w > h) ? w : h));
  if (line == NULL) return;
  for (pass = 0; pass < 3; pass++) {
    for (y = 0; y < h; y++) dirBoxLine(out + (size_t)y * (size_t)w, w, 1, r, line);
    for (x = 0; x < w; x++) dirBoxLine(out + x, h, w, r, line);
  }
  free(line);
}

void lvDirPixFill(LvDirPic *dst, int left, int top, int w, int h, const uint8_t colour[3],
                  float opacity) {
  int x, y, c;

  if (left < 0) {
    w += left;
    left = 0;
  }
  if (top < 0) {
    h += top;
    top = 0;
  }
  if (left + w > dst->w) w = dst->w - left;
  if (top + h > dst->h) h = dst->h - top;
  if (opacity > 1.0f) opacity = 1.0f;
  if (w <= 0 || h <= 0 || opacity <= 0.0f) return;
  for (y = top; y < top + h; y++) {
    uint8_t *p = dst->px + (size_t)y * (size_t)dst->pitch + (size_t)left * 3u;
    for (x = 0; x < w; x++, p += 3) {
      for (c = 0; c < 3; c++) {
        p[c] = dirByte((float)p[c] + ((float)colour[c] - (float)p[c]) * opacity);
      }
    }
  }
}

void lvDirPixFade(LvDirPic *dst, const uint8_t colour[3], int num, int den) {
  int x, y, c;

  if (den <= 0 || num >= den) return;
  if (num < 0) num = 0;
  for (y = 0; y < dst->h; y++) {
    uint8_t *p = dst->px + (size_t)y * (size_t)dst->pitch;
    for (x = 0; x < dst->w; x++, p += 3) {
      for (c = 0; c < 3; c++) {
        p[c] = (uint8_t)(((int)p[c] * num + (int)colour[c] * (den - num) + den / 2) / den);
      }
    }
  }
}

void lvDirPixCross(LvDirPic *a, const LvDirPic *b, int num, int den) {
  int x, y;

  if (den <= 0 || num <= 0) return;
  if (num > den) num = den;
  for (y = 0; y < a->h && y < b->h; y++) {
    uint8_t *p = a->px + (size_t)y * (size_t)a->pitch;
    const uint8_t *q = b->px + (size_t)y * (size_t)b->pitch;
    for (x = 0; x < a->w * 3 && x < b->w * 3; x++) {
      p[x] = (uint8_t)(((int)p[x] * (den - num) + (int)q[x] * num + den / 2) / den);
    }
  }
}

/* ------------------------------------------------------------------ */
/* The game's panels round its full screen map                        */
/* ------------------------------------------------------------------ */

/* The panels are made in a layer of RGBA pixels, each colour with its own
 * transparency (not multiplied by it), one box of dst at a time: a box takes
 * every panel that reaches into it, and boxes that would overlap are one box,
 * so each pixel is made once, in the order the panels go. */
typedef struct DirHudLayer {
  uint8_t *px;            /* w x h, four bytes a pixel */
  int      x0, y0, w, h;  /* the part of dst it covers */
} DirHudLayer;

/* A piece of the classic window made the size it is laid at: RGB, w x h,
 * its top left corner at x y in dst, laid at alpha (255 solid). */
typedef struct DirHudPiece {
  uint8_t *px;
  int      x, y, w, h;
  uint8_t  alpha;
} DirHudPiece;

/* A box of dst, x1 and y1 the last pixel in it. */
typedef struct DirHudBox {
  int x0, y0, x1, y1;
} DirHudBox;

#define DIR_HUD_BOXES_MAX (OVERVIEW_HUD_COUNT + 4)

/* To the nearest whole number, a half to the even one. */
static int dirHudRound(double v) {
  return (int)lrint(v);
}

/* Lanczos with three lobes. */
static double dirHudLanczos(double x) {
  double a, b;
  if (x <= -3.0 || x >= 3.0) return 0.0;
  if (x == 0.0) return 1.0;
  a = x * M_PI;
  b = a / 3.0;
  return (sin(a) / a) * (sin(b) / b);
}

/* The weights an out line of outLen pixels takes from an in line of inLen:
 * out pixel o takes count[o] pixels from first[o] at weights from
 * w[o * *taps]. Made wider when the line is made smaller, so every in pixel
 * counts. NULL when out of memory. */
static double *dirHudWeights(int inLen, int outLen, int *first, int *count, int *taps) {
  double scale = (double)inLen / (double)outLen;
  double spread = (scale < 1.0) ? 1.0 : scale;
  double support = 3.0 * spread;
  int k = (int)ceil(support) * 2 + 1;
  double *w = (double *)calloc((size_t)outLen * (size_t)k, sizeof(double));
  int o;

  if (w == NULL) return NULL;
  for (o = 0; o < outLen; o++) {
    double centre = ((double)o + 0.5) * scale;
    double sum = 0.0;
    double *wo = w + (size_t)o * (size_t)k;
    int lo = (int)(centre - support + 0.5);
    int hi = (int)(centre + support + 0.5);
    int i;
    if (lo < 0) lo = 0;
    if (hi > inLen) hi = inLen;
    if (hi - lo > k) hi = lo + k;
    first[o] = lo;
    count[o] = hi - lo;
    for (i = 0; i < hi - lo; i++) {
      wo[i] = dirHudLanczos(((double)(lo + i) - centre + 0.5) / spread);
      sum += wo[i];
    }
    if (sum != 0.0) {
      for (i = 0; i < hi - lo; i++) wo[i] /= sum;
    }
  }
  *taps = k;
  return w;
}

/* src (sw x sh RGB, rows spitch apart) made ow x oh into out (RGB, packed):
 * along the rows first, to whole values, then down the columns. False when
 * out of memory. */
static bool dirHudResize(const uint8_t *src, int sw, int sh, int spitch, uint8_t *out, int ow,
                         int oh) {
  int *xf = (int *)malloc(sizeof(int) * (size_t)ow * 2u);
  int *yf = (int *)malloc(sizeof(int) * (size_t)oh * 2u);
  uint8_t *mid = (uint8_t *)malloc((size_t)ow * (size_t)sh * 3u);
  double *xw = NULL, *yw = NULL;
  int xk = 0, yk = 0, x, y, c, i;
  bool ok = false;

  if (xf == NULL || yf == NULL || mid == NULL) goto done;
  xw = dirHudWeights(sw, ow, xf, xf + ow, &xk);
  yw = dirHudWeights(sh, oh, yf, yf + oh, &yk);
  if (xw == NULL || yw == NULL) goto done;
  for (y = 0; y < sh; y++) {
    const uint8_t *row = src + (size_t)y * (size_t)spitch;
    uint8_t *m = mid + (size_t)y * (size_t)ow * 3u;
    for (x = 0; x < ow; x++) {
      const double *w = xw + (size_t)x * (size_t)xk;
      for (c = 0; c < 3; c++) {
        double v = 0.0;
        for (i = 0; i < xf[ow + x]; i++) v += (double)row[(size_t)(xf[x] + i) * 3u + c] * w[i];
        m[x * 3 + c] = dirByte((float)v);
      }
    }
  }
  for (y = 0; y < oh; y++) {
    const double *w = yw + (size_t)y * (size_t)yk;
    uint8_t *o = out + (size_t)y * (size_t)ow * 3u;
    for (x = 0; x < ow * 3; x++) {
      double v = 0.0;
      for (i = 0; i < yf[oh + y]; i++) {
        v += (double)mid[(size_t)(yf[y] + i) * (size_t)ow * 3u + (size_t)x] * w[i];
      }
      o[x] = dirByte((float)v);
    }
  }
  ok = true;
done:
  free(xf);
  free(yf);
  free(mid);
  free(xw);
  free(yw);
  return ok;
}

/* Pixels x0..x1, y0..y1 of the layer (in dst's numbers, cut to the layer)
 * become colour rgba. */
static void dirHudSet(DirHudLayer *l, int x0, int y0, int x1, int y1, const uint8_t rgba[4]) {
  int x, y;

  if (x0 < l->x0) x0 = l->x0;
  if (y0 < l->y0) y0 = l->y0;
  if (x1 > l->x0 + l->w - 1) x1 = l->x0 + l->w - 1;
  if (y1 > l->y0 + l->h - 1) y1 = l->y0 + l->h - 1;
  for (y = y0; y <= y1; y++) {
    uint8_t *p = l->px + ((size_t)(y - l->y0) * (size_t)l->w + (size_t)(x0 - l->x0)) * 4u;
    for (x = x0; x <= x1; x++, p += 4) memcpy(p, rgba, 4);
  }
}

/* The edge of the box x0..x1, y0..y1, one pixel wide, becomes rgba. */
static void dirHudEdge(DirHudLayer *l, int x0, int y0, int x1, int y1, const uint8_t rgba[4]) {
  dirHudSet(l, x0, y0, x1, y0, rgba);
  dirHudSet(l, x0, y1, x1, y1, rgba);
  dirHudSet(l, x0, y0, x0, y1, rgba);
  dirHudSet(l, x1, y0, x1, y1, rgba);
}

/* The rings of a panel's frame round x y w h: the dark one against it, the
 * light one outside, the grey of the classic window's bevel between, as many
 * as sdl3DrawOverviewHudFrame draws at scale. */
static int dirHudRings(float scale) {
  int body = (int)ceilf(2.0f * scale);
  if (body < 2) body = 2;
  return body + 2;
}

static void dirHudFrame(DirHudLayer *l, float x, float y, float w, float h, float scale,
                        uint8_t alpha) {
  int rings = dirHudRings(scale), i;

  for (i = 1; i <= rings; i++) {
    uint8_t grey = (i == 1) ? 49 : (i == rings) ? 165 : 107;
    uint8_t rgba[4];
    rgba[0] = rgba[1] = rgba[2] = grey;
    rgba[3] = alpha;
    dirHudEdge(l, dirHudRound((double)x - i), dirHudRound((double)y - i),
               dirHudRound((double)x + w + i) - 1, dirHudRound((double)y + h + i) - 1, rgba);
  }
}

static void dirHudFill(DirHudLayer *l, float x, float y, float w, float h, const uint8_t rgba[4]) {
  dirHudSet(l, dirHudRound(x), dirHudRound(y), dirHudRound((double)x + w) - 1,
            dirHudRound((double)y + h) - 1, rgba);
}

/* A piece laid over the layer, its pixels at the piece's alpha over what is
 * there, the result keeping both transparencies. */
static void dirHudLay(DirHudLayer *l, const DirHudPiece *pc) {
  int x0 = pc->x, y0 = pc->y, x1 = pc->x + pc->w - 1, y1 = pc->y + pc->h - 1, x, y;
  float sa = (float)pc->alpha;

  if (x0 < l->x0) x0 = l->x0;
  if (y0 < l->y0) y0 = l->y0;
  if (x1 > l->x0 + l->w - 1) x1 = l->x0 + l->w - 1;
  if (y1 > l->y0 + l->h - 1) y1 = l->y0 + l->h - 1;
  for (y = y0; y <= y1; y++) {
    const uint8_t *s = pc->px + ((size_t)(y - pc->y) * (size_t)pc->w + (size_t)(x0 - pc->x)) * 3u;
    uint8_t *p = l->px + ((size_t)(y - l->y0) * (size_t)l->w + (size_t)(x0 - l->x0)) * 4u;
    for (x = x0; x <= x1; x++, s += 3, p += 4) {
      float under, out;
      int c;
      if (pc->alpha == 255) {
        p[0] = s[0];
        p[1] = s[1];
        p[2] = s[2];
        p[3] = 255;
        continue;
      }
      under = (float)p[3] * (255.0f - sa) / 255.0f;
      out = sa + under;
      if (out <= 0.0f) {
        memset(p, 0, 4);
        continue;
      }
      for (c = 0; c < 3; c++) p[c] = dirByte(((float)s[c] * sa + (float)p[c] * under) / out);
      p[3] = dirByte(out);
    }
  }
}

/* Whether two boxes share a pixel. */
static bool dirHudMeet(const DirHudBox *a, const DirHudBox *b) {
  return a->x0 <= b->x1 && b->x0 <= a->x1 && a->y0 <= b->y1 && b->y0 <= a->y1;
}

static void dirHudBoxOf(DirHudBox *b, float x, float y, float w, float h, int out) {
  b->x0 = dirHudRound((double)x - out);
  b->y0 = dirHudRound((double)y - out);
  b->x1 = dirHudRound((double)x + w + out) - 1;
  b->y1 = dirHudRound((double)y + h + out) - 1;
}

bool lvDirPixHud(LvDirPic *dst, const LvDirPic *classic, int zoom,
                 const struct OverviewHudLayout *lay, float alpha) {
  static const uint8_t ridge[4] = {107, 107, 107, 255};
  static const uint8_t light[4] = {165, 165, 165, 255};
  static const uint8_t dark[4] = {49, 49, 49, 255};
  const uint8_t newsAlpha = (uint8_t)(255 * (100 - LV_DIR_HUD_NEWS_TRANSPARENCY) / 100);
  const uint8_t back[4] = {0, 0, 0, LV_DIR_HUD_BACK_ALPHA};
  const uint8_t newsBack[4] = {0, 0, 0,
                               (uint8_t)(LV_DIR_HUD_BACK_ALPHA *
                                         (100 - LV_DIR_HUD_NEWS_TRANSPARENCY) / 100)};
  DirHudPiece pieces[OVERVIEW_HUD_COUNT];
  DirHudBox boxes[DIR_HUD_BOXES_MAX];
  int pieceCount = 0, boxCount = 0, rings, i, j;
  bool ok = false, merged;

  if (alpha <= 0.0f || zoom < 1) return true;
  if (alpha > 1.0f) alpha = 1.0f;
  rings = dirHudRings(lay->scale);
  memset(pieces, 0, sizeof(pieces));

  /* Each piece cut from the classic window and made its size on screen. */
  for (i = 0; i < OVERVIEW_HUD_COUNT; i++) {
    const OverviewHudElement *e = &lay->el[i];
    DirHudPiece *pc = &pieces[pieceCount];
    int cw = e->srcW * zoom, ch = e->srcH * zoom, cx = e->srcX * zoom, cy = e->srcY * zoom;
    uint8_t *cut;
    int y;
    if (i == OVERVIEW_HUD_VOICE || e->srcW <= 0 || e->srcH <= 0) continue;
    pc->x = dirHudRound(e->dstX);
    pc->y = dirHudRound(e->dstY);
    pc->w = dirHudRound((double)e->dstX + e->dstW) - pc->x;
    pc->h = dirHudRound((double)e->dstY + e->dstH) - pc->y;
    if (pc->w < 1) pc->w = 1;
    if (pc->h < 1) pc->h = 1;
    pc->alpha = (i == OVERVIEW_HUD_NEWSWIRE) ? newsAlpha : 255;
    /* Black where the cut is past the classic window's edge. */
    cut = (uint8_t *)calloc((size_t)cw * (size_t)ch, 3u);
    pc->px = (uint8_t *)malloc((size_t)pc->w * (size_t)pc->h * 3u);
    if (cut == NULL || pc->px == NULL) {
      free(cut);
      pieceCount++;
      goto done;
    }
    for (y = 0; y < ch; y++) {
      int sy = cy + y, x0 = cx, x1 = cx + cw;
      if (sy < 0 || sy >= classic->h) continue;
      if (x0 < 0) x0 = 0;
      if (x1 > classic->w) x1 = classic->w;
      if (x1 > x0) {
        memcpy(cut + ((size_t)y * (size_t)cw + (size_t)(x0 - cx)) * 3u,
               classic->px + (size_t)sy * (size_t)classic->pitch + (size_t)x0 * 3u,
               (size_t)(x1 - x0) * 3u);
      }
    }
    ok = dirHudResize(cut, cw, ch, cw * 3, pc->px, pc->w, pc->h);
    free(cut);
    pieceCount++;
    if (!ok) goto done;
    ok = false;
  }

  /* The boxes the panels reach: each frame's with its rings, the ridge and
     every piece; those that meet made one. */
  dirHudBoxOf(&boxes[boxCount++], lay->columnX, lay->columnY, lay->columnW, lay->columnH, rings);
  dirHudBoxOf(&boxes[boxCount++], lay->buildX, lay->buildY, lay->buildW, lay->buildH, rings);
  dirHudBoxOf(&boxes[boxCount++], lay->newswireX, lay->newswireY, lay->newswireW,
              lay->newswireH, rings);
  dirHudBoxOf(&boxes[boxCount++], lay->dividerX, lay->dividerY, lay->dividerW, lay->dividerH, 0);
  for (i = 0; i < pieceCount; i++) {
    boxes[boxCount].x0 = pieces[i].x;
    boxes[boxCount].y0 = pieces[i].y;
    boxes[boxCount].x1 = pieces[i].x + pieces[i].w - 1;
    boxes[boxCount].y1 = pieces[i].y + pieces[i].h - 1;
    boxCount++;
  }
  do {
    merged = false;
    for (i = 0; i < boxCount && !merged; i++) {
      for (j = i + 1; j < boxCount && !merged; j++) {
        if (!dirHudMeet(&boxes[i], &boxes[j])) continue;
        if (boxes[j].x0 < boxes[i].x0) boxes[i].x0 = boxes[j].x0;
        if (boxes[j].y0 < boxes[i].y0) boxes[i].y0 = boxes[j].y0;
        if (boxes[j].x1 > boxes[i].x1) boxes[i].x1 = boxes[j].x1;
        if (boxes[j].y1 > boxes[i].y1) boxes[i].y1 = boxes[j].y1;
        boxes[j] = boxes[--boxCount];
        merged = true;
      }
    }
  } while (merged);

  for (i = 0; i < boxCount; i++) {
    DirHudBox b = boxes[i];
    DirHudLayer l;
    int x, y, k;
    if (b.x0 < 0) b.x0 = 0;
    if (b.y0 < 0) b.y0 = 0;
    if (b.x1 > dst->w - 1) b.x1 = dst->w - 1;
    if (b.y1 > dst->h - 1) b.y1 = dst->h - 1;
    if (b.x1 < b.x0 || b.y1 < b.y0) continue;
    l.x0 = b.x0;
    l.y0 = b.y0;
    l.w = b.x1 - b.x0 + 1;
    l.h = b.y1 - b.y0 + 1;
    l.px = (uint8_t *)calloc((size_t)l.w * (size_t)l.h, 4u);
    if (l.px == NULL) goto done;
    /* The backings, the frames, the ridge, then the pieces. */
    dirHudFill(&l, lay->columnX, lay->columnY, lay->columnW, lay->columnH, back);
    dirHudFill(&l, lay->newswireX, lay->newswireY, lay->newswireW, lay->newswireH, newsBack);
    dirHudFrame(&l, lay->columnX, lay->columnY, lay->columnW, lay->columnH, lay->scale, 255);
    dirHudFrame(&l, lay->buildX, lay->buildY, lay->buildW, lay->buildH, lay->scale, 255);
    dirHudFrame(&l, lay->newswireX, lay->newswireY, lay->newswireW, lay->newswireH, lay->scale,
                newsAlpha);
    dirHudFill(&l, lay->dividerX, lay->dividerY, lay->dividerW, lay->dividerH, ridge);
    y = dirHudRound(lay->dividerY);
    dirHudSet(&l, dirHudRound(lay->dividerX), y,
              dirHudRound((double)lay->dividerX + lay->dividerW) - 1, y, light);
    y = dirHudRound((double)lay->dividerY + lay->dividerH) - 1;
    dirHudSet(&l, dirHudRound(lay->dividerX), y,
              dirHudRound((double)lay->dividerX + lay->dividerW) - 1, y, dark);
    for (k = 0; k < pieceCount; k++) dirHudLay(&l, &pieces[k]);
    /* The layer over dst at alpha. */
    for (y = 0; y < l.h; y++) {
      const uint8_t *s = l.px + (size_t)y * (size_t)l.w * 4u;
      uint8_t *p = dst->px + (size_t)(l.y0 + y) * (size_t)dst->pitch + (size_t)l.x0 * 3u;
      for (x = 0; x < l.w; x++, s += 4, p += 3) {
        int a = s[3], c;
        if (alpha < 1.0f) a = (int)((float)a * alpha + 0.5f);
        if (a <= 0) continue;
        for (c = 0; c < 3; c++) {
          p[c] = (uint8_t)(((int)s[c] * a + (int)p[c] * (255 - a) + 127) / 255);
        }
      }
    }
    free(l.px);
  }
  ok = true;
done:
  for (i = 0; i < pieceCount; i++) free(pieces[i].px);
  return ok;
}
