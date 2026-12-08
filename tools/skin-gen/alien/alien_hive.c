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

/* alien_hive.c, included by alien_world.c: the alien skin's buildings as
 * grown shells, in place of alien_world.c's ceramic blocks.
 *
 * A building is a cluster of pods. Each square's side is a lobe that bulges
 * out a little at its waist and is pinched into a groove where it meets the
 * next square's, a ribbed vein running up every groove, so a street front
 * is a row of swollen pods. The roof of each square is a low dome, so a
 * block is a cluster of linked domes, their meeting with the walls rolled
 * into a lip along the open edges. The lots with what the game calls a
 * pitched roof carry a segmented tube along their run instead, pinched at
 * every square like a larva, capped with a round iris at each end. The
 * building's outside corners are fat ribbed stalks, its inside corners
 * thinner ones. Walls (buildings one square thick) are fat segmented ducts,
 * a bulb where they turn, branch or end, and a lone bulb for a post.
 *
 * Openings are not doors and windows in rows: one iris hatch at an odd
 * height, a cluster of glassy blisters, or a membrane with gill slits; the
 * doors are low oval mouths with a lip and a tongue down to the ground. The
 * glow is the rest of the skin's: lime, teal, magenta and amber at kLamp, a
 * glowing seam round every building at the tank's seam height, a lime
 * line along the roof lips and on top of the ducts, magenta lights at the
 * lip corners.
 *
 * Every piece keeps to the piece rules: it lies within -0.08..1.08 of its
 * square, the lobes bulge at most LOBE_OUT and what stands on them at most
 * 0.025 more. A house square's roof piece (dome or tube) hangs a dark skirt
 * inside its square at SKIRT_IN on all four sides, from the ground to the
 * eaves, so that wherever a side is left open by the game (a house beside a
 * duct, whose round section does not fill the side) the gap shows a shadowed
 * recess and not the inside of the building, over a dark floor. A wall
 * square has the same floor beside its duct. */

/* ------------------------------------------------------------------ */
/* Surfaces with worked-out normals                                    */
/* ------------------------------------------------------------------ */

typedef void (*PosFn)(void *ctx, float s, float t, float p[3]);

enum { FACE_POINT, FACE_XAXIS, FACE_YAXIS, FACE_DIR };
typedef struct PSurf {
  PosFn f;
  void *ctx;
  int mode;     /* how the normal is turned: away from ref (a point), from
                   an axis along x through ref's y and z, from an upright
                   axis through ref's x and z, or along ref (a direction) */
  float ref[3];
} PSurf;

static void sub3(const float a[3], const float b[3], float o[3]) {
  o[0] = a[0] - b[0];
  o[1] = a[1] - b[1];
  o[2] = a[2] - b[2];
}
static void cross3(const float a[3], const float b[3], float o[3]) {
  o[0] = a[1] * b[2] - a[2] * b[1];
  o[1] = a[2] * b[0] - a[0] * b[2];
  o[2] = a[0] * b[1] - a[1] * b[0];
}
static float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float norm3(float v[3]) {
  float l = sqrtf(dot3(v, v));
  if (l > 1e-12f) {
    v[0] /= l;
    v[1] /= l;
    v[2] /= l;
  }
  return l;
}

static void psurfNormal(PSurf *g, float s, float t, const float p[3], float n[3]) {
  const float e = 2e-3f;
  float a[3], b[3], c[3], d[3], ds[3], dt[3];
  for (int tries = 0; tries < 3; tries++) {
    float ts = tries == 0 ? t : (t < 0.5f ? t + 0.01f * tries : t - 0.01f * tries);
    float ss = tries == 0 ? s : (s < 0.5f ? s + 0.01f * tries : s - 0.01f * tries);
    g->f(g->ctx, fminf(s + e, 1), ts, a);
    g->f(g->ctx, fmaxf(s - e, 0), ts, b);
    g->f(g->ctx, ss, fminf(t + e, 1), c);
    g->f(g->ctx, ss, fmaxf(t - e, 0), d);
    sub3(a, b, ds);
    sub3(c, d, dt);
    cross3(ds, dt, n);
    if (norm3(n) > 1e-10f) break;
    n[0] = 0;
    n[1] = 1;
    n[2] = 0;
  }
  float out[3];
  switch (g->mode) {
    case FACE_POINT: sub3(p, g->ref, out); break;
    case FACE_XAXIS: out[0] = 0; out[1] = p[1] - g->ref[1]; out[2] = p[2] - g->ref[2]; break;
    case FACE_YAXIS: out[0] = p[0] - g->ref[0]; out[1] = 0.2f; out[2] = p[2] - g->ref[2]; break;
    default: memcpy(out, g->ref, sizeof out); break;
  }
  if (dot3(n, out) < 0) {
    n[0] = -n[0];
    n[1] = -n[1];
    n[2] = -n[2];
  }
}

static void psurfAt(void *ctx, float s, float t, float p[3], float n[3], float uv[2]) {
  PSurf *g = ctx;
  (void)uv;
  g->f(g->ctx, s, t, p);
  psurfNormal(g, s, t, p, n);
}

static void psurf(int ns, int nt, PosFn f, void *ctx, int mode, float r0, float r1, float r2) {
  PSurf g = {f, ctx, mode, {r0, r1, r2}};
  grid(ns, nt, psurfAt, &g);
}

/* A round tube along a path of n points, radius rad[i] at each, its rings
 * carried along without twisting; caps closes its ends (bit 0 the first,
 * bit 1 the last). */
static void sweep(const float (*pts)[3], const float *rad, int n, int sides, int caps) {
  float b1[3] = {0, 0, 0}, b2[3];
  uint32_t first = M->vertCount;
  for (int i = 0; i < n; i++) {
    float t[3];
    const float *pa = pts[i > 0 ? i - 1 : 0], *pb = pts[i < n - 1 ? i + 1 : n - 1];
    sub3(pb, pa, t);
    norm3(t);
    if (i == 0) {
      float up[3] = {0, 1, 0};
      if (fabsf(t[1]) > 0.9f) { up[0] = 1; up[1] = 0; }
      cross3(t, up, b1);
      norm3(b1);
    } else {
      float k = dot3(b1, t);
      for (int c = 0; c < 3; c++) b1[c] -= t[c] * k;
      norm3(b1);
    }
    cross3(t, b1, b2);
    for (int j = 0; j <= sides; j++) {
      float a = 2 * PI * j / sides, d[3];
      for (int c = 0; c < 3; c++) d[c] = b1[c] * cosf(a) + b2[c] * sinf(a);
      vtx(pts[i][0] + d[0] * rad[i], pts[i][1] + d[1] * rad[i], pts[i][2] + d[2] * rad[i], d[0], d[1], d[2], NOUV,
          NOUV);
    }
  }
  for (int i = 0; i + 1 < n; i++)
    for (int j = 0; j < sides; j++) {
      uint32_t a = first + i * (sides + 1) + j, b = a + 1, c = a + sides + 1, d = c + 1;
      triOut(a, b, d);
      triOut(a, d, c);
    }
  for (int e = 0; e < 2; e++) {
    if (!(caps & (1 << e)) || rad[e ? n - 1 : 0] <= 0) continue;
    int i = e ? n - 1 : 0;
    float t[3];
    sub3(pts[e ? n - 1 : 1], pts[e ? n - 2 : 0], t);
    norm3(t);
    if (!e) { t[0] = -t[0]; t[1] = -t[1]; t[2] = -t[2]; }
    uint32_t mid = vtx(pts[i][0], pts[i][1], pts[i][2], t[0], t[1], t[2], NOUV, NOUV), ring = M->vertCount;
    for (int j = 0; j <= sides; j++) {
      const Scene3dVertex *v = &M->verts[first + i * (sides + 1) + j];
      vtx(v->pos[0], v->pos[1], v->pos[2], t[0], t[1], t[2], NOUV, NOUV);
    }
    for (int j = 0; j < sides; j++) triOut(mid, ring + j, ring + j + 1);
  }
}

/* A flat fan over a closed ring of points, facing n. */
static void fanN(const float (*pts)[3], int n, const float c[3], const float nn[3]) {
  uint32_t mid = vtx(c[0], c[1], c[2], nn[0], nn[1], nn[2], NOUV, NOUV), ring = M->vertCount;
  for (int i = 0; i < n; i++) vtx(pts[i][0], pts[i][1], pts[i][2], nn[0], nn[1], nn[2], NOUV, NOUV);
  for (int i = 0; i < n; i++) triOut(mid, ring + i, ring + (i + 1) % n);
}

/* Turns the vertices from `first` on by q quarter turns about the square's
 * middle, as the game turns a piece (turn 1 takes north to east). */
static void quarter(uint32_t first, int q) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    float *p = M->verts[i].pos, *n = M->verts[i].normal;
    for (int k = 0; k < (q & 3); k++) {
      float x = p[0], z = p[2], nx = n[0], nz = n[2];
      p[0] = 1.0f - z;
      p[2] = x;
      n[0] = -nz;
      n[2] = nx;
    }
  }
}

/* ------------------------------------------------------------------ */
/* Glow                                                                */
/* ------------------------------------------------------------------ */

#define GLOW_LIME 0x9cff6a
#define GLOW_TEAL 0x5cf0e0
#define GLOW_MAGENTA 0xff5ad8
#define GLOW_AMBER 0xffc860
#define GLOW_VIOLET 0xb070ff

/* ------------------------------------------------------------------ */
/* The lobe: a square's side                                           */
/* ------------------------------------------------------------------ */

#define LOBE_OUT 0.052f   /* how far a side bulges out at its waist */
#define LOBE_IN 0.11f     /* how deep the groove between two sides is there */
#define LOBE_WAIST 0.34f  /* the height it bulges most at */
#define EAVE 0.85f        /* where a side meets its roof */
#define GARLAND_Y 0.60f   /* the glowing seam round the building, which */
#define GARLAND_DIP 0.11f /* dips this much into each groove */
#define SKIRT_IN 0.125f   /* the dark skirt inside a house square */

#define ARCH 0.10f        /* how far a side's top arches up in its middle */
/* How far the top of a side arches over the eaves at u along it. */
static float archE(float u) { return ARCH * powf(fmaxf(0, sinf(PI * clampf(u, 0, 1))), 0.8f); }
/* The height of a side's top at u. */
static float topY(float u) { return EAVE + archE(u); }
/* The height roofs stand on at (x, z): every side's arch, carried across
 * the square, so that two roofs side by side meet along the same arch
 * whatever each is. */
static float baseY(float x, float z) { return EAVE + archE(x) + archE(z); }

/* How much of its bulge a side has at height y: 1 at its waist, 0 at the
 * eaves, 0.65 at the ground and on down its footing. */
static float lobeB(float y) {
  if (y < 0) y = 0;
  if (y > EAVE) y = EAVE;
  if (y >= LOBE_WAIST) {
    float t = (y - LOBE_WAIST) / (EAVE - LOBE_WAIST);
    return 1 - t * t;
  }
  float t = (LOBE_WAIST - y) / LOBE_WAIST;
  return 1 - 0.35f * t * t;
}
/* How far along a side it bulges: 0 at its ends, 1 in the middle. */
static float lobeL(float u) { return sqrtf(fmaxf(0, sinf(PI * clampf(u, 0, 1)))); }
/* How far out of the square's side the face is at (u, y): out is +. */
static float lobeD(float u, float y) {
  float L = lobeL(u);
  return lobeB(y) * (LOBE_OUT * L - LOBE_IN * (1 - L));
}

/* The north face's point at (u, t), off out along its normal, and the
 * normal. t is height on a side whose top is at EAVE, stretched up to the
 * side's arch: the footing (t below 0) is not. */
static void lobeRaw(float u, float t, float p[3]) {
  p[0] = u;
  p[1] = t <= 0 ? t : t * topY(u) / EAVE;
  p[2] = -lobeD(u, t);
}
/* The t on a side at u that stands y high. */
static float sideT(float u, float y) { return y <= 0 ? y : y * EAVE / topY(u); }
static void facePt(float u, float y, float off, float p[3], float n[3]) {
  const float e = 2e-3f;
  float a[3], b[3], c[3], d[3], du[3], dy[3];
  lobeRaw(u, y, p);
  lobeRaw(u + e, y, a);
  lobeRaw(u - e, y, b);
  lobeRaw(u, y + e, c);
  lobeRaw(u, y - e, d);
  sub3(a, b, du);
  sub3(c, d, dy);
  cross3(dy, du, n); /* (0,1,0) x (1,0,0) = (0,0,-1): out */
  norm3(n);
  for (int k = 0; k < 3; k++) p[k] += n[k] * off;
}

typedef struct LobeCtx { float u0, u1, y0, y1, off; } LobeCtx;
static void lobePos(void *ctx, float s, float t, float p[3]) {
  LobeCtx *c = ctx;
  float n[3];
  facePt(mixf(c->u0, c->u1, s), mixf(c->y0, c->y1, t), c->off, p, n);
}
static void lobePatch(float u0, float u1, float y0, float y1, float off, int nu, int ny) {
  LobeCtx c = {u0, u1, y0, y1, off};
  psurf(nu, ny, lobePos, &c, FACE_DIR, 0, 0, -1);
}

/* An oval patch on the face round (cu, cy), radii ru by ry, standing off
 * from it; lift > 0 swells it into a blister that high in the middle. */
typedef struct OvalCtx { float cu, cy, ru, ry, off, lift, yMin; } OvalCtx;
static void ovalPos(void *ctx, float s, float t, float p[3]) {
  OvalCtx *c = ctx;
  float a = 2 * PI * s, r = t;
  float u = c->cu + c->ru * r * cosf(a), y = c->cy + c->ry * r * sinf(a);
  if (y < c->yMin) y = c->yMin;
  float n[3];
  facePt(u, y, c->off + c->lift * sqrtf(fmaxf(0, 1 - r * r)), p, n);
}
static void faceOval(float cu, float cy, float ru, float ry, float off, float lift) {
  OvalCtx c = {cu, cy, ru, ry, off, lift, -1};
  psurf(16, lift > 0 ? 4 : 1, ovalPos, &c, FACE_DIR, 0, 0, -1);
}
/* A raised lip round an oval: from `in` out to `in`+w, highest on its
 * inner edge. */
typedef struct LipCtx { float cu, cy, ru, ry, w, hi, lo, yMin; } LipCtx;
static void lipPos(void *ctx, float s, float t, float p[3]) {
  LipCtx *c = ctx;
  float a = 2 * PI * s;
  float k = 1 + t * c->w / fminf(c->ru, c->ry);
  float u = c->cu + c->ru * k * cosf(a), y = c->cy + c->ry * k * sinf(a);
  if (y < c->yMin) y = c->yMin;
  float n[3], h = mixf(c->hi, c->lo, t * t);
  facePt(u, y, h, p, n);
}
static void faceLip(float cu, float cy, float ru, float ry, float w, float hi, float lo) {
  LipCtx c = {cu, cy, ru, ry, w, hi, lo, -1};
  psurf(18, 2, lipPos, &c, FACE_DIR, 0, 0, -1);
}

/* The seam's height at u along a side. */
static float garlandY(float u) { return GARLAND_Y + 0.04f - GARLAND_DIP * (1 - sinf(PI * clampf(u, 0, 1))); }
typedef struct GarlandCtx { float half, off; } GarlandCtx;
static void garlandPos(void *ctx, float s, float t, float p[3]) {
  GarlandCtx *c = ctx;
  float n[3];
  facePt(s, garlandY(s) + (t * 2 - 1) * c->half, c->off, p, n);
}

/* A side of a house: the lobe from its footing to the eaves, its foot
 * darker, the glowing seam round it, and a vein up the groove at its west
 * end (the next square's west end has the next). */
static void lobeSide(unsigned seamGlow) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_10");
  lobePatch(0, 1, -1.0f, 0.0f, 0, 14, 1);
  lobePatch(0, 1, 0.0f, 0.07f, 0, 14, 1);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall");
  lobePatch(0, 1, 0.07f, EAVE, 0, 14, 10);
  /* the seam: a dark welt with a glowing thread along it, dipping into the
     grooves */
  {
    GarlandCtx g = {0.016f, 0.003f};
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_dark_15");
    psurf(20, 1, garlandPos, &g, FACE_DIR, 0, 0, -1);
    GarlandCtx t = {0.0065f, 0.006f};
    part(SCENE3D_MATERIAL_GLOW, seamGlow, NULL);
    psurf(20, 1, garlandPos, &t, FACE_DIR, 0, 0, -1);
  }
  /* the vein up the groove: a ribbed stalk */
  {
    float pts[14][3], rad[14];
    for (int i = 0; i < 14; i++) {
      float y = -0.3f + (EAVE + 0.29f) * i / 13.0f;
      pts[i][0] = 0;
      pts[i][1] = y;
      pts[i][2] = LOBE_IN * lobeB(y) * 0.75f;
      rad[i] = (0.024f - 0.009f * clampf(y / EAVE, 0, 1)) * (1 + 0.18f * cosf(y * 2 * PI * 5));
    }
    rad[13] = 0.008f;
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_dark_08");
    sweep((const float(*)[3])pts, rad, 14, 7, 0);
  }
}

/* An iris hatch on the face: a lip, a membrane with its leaves drawn on it
 * and a glowing pupil. */
static void hatch(float cu, float cy, float r, unsigned pupil, int lit, const char *cond) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
  word("stone_light_10%s", cond);
  faceLip(cu, cy, r, r, 0.03f, 0.016f, 0.002f);
  word("glass_dark_20%s", cond);
  faceOval(cu, cy, r, r, 0.006f, 0);
  word("glass_light_15%s", cond);
  for (int k = 0; k < 5; k++) {
    float a0 = 2 * PI * k / 5 + 0.3f, a1 = a0 + 0.9f;
    float p0[3], p1[3], p2[3], n[3];
    facePt(cu + 0.03f * cosf(a0), cy + 0.03f * sinf(a0), 0.008f, p0, n);
    facePt(cu + r * 0.95f * cosf(a1), cy + r * 0.95f * sinf(a1), 0.008f, p1, n);
    facePt(cu + r * 0.95f * cosf(a1 + 0.18f), cy + r * 0.95f * sinf(a1 + 0.18f), 0.008f, p2, n);
    float in[3] = {p0[0] - n[0], p0[1] - n[1], p0[2] - n[2]};
    triAway(p0, p1, p2, in);
  }
  if (lit) {
    part(SCENE3D_MATERIAL_GLOW, pupil, NULL);
    word("%s", cond[0] ? cond + 1 : "");
    if (!cond[0]) word(NULL);
  } else {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
    word("glass_dark_40%s", cond);
  }
  faceOval(cu, cy, r * 0.24f, r * 0.24f, 0.010f, 0.006f);
}

/* A glassy blister swelling out of the face, lit or dark. */
static void blister(float cu, float cy, float r, float h, unsigned glow, const char *cond) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
  word("stone_light_06%s", cond);
  faceLip(cu, cy, r, r, 0.014f, 0.006f, 0.001f);
  if (glow) {
    part(SCENE3D_MATERIAL_GLOW, glow, NULL);
    if (cond[0]) word("%s", cond + 1);
  } else {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
    word("glass_light_20%s", cond);
  }
  faceOval(cu, cy, r, r, 0.003f, h);
}

/* A pore: a small glowing dot on the face. */
static void pore(float cu, float cy, float r, unsigned glow) {
  part(SCENE3D_MATERIAL_GLOW, glow, NULL);
  faceOval(cu, cy, r, r, 0.004f, 0.004f);
}

/* facade_bay: three faces. 0 an iris hatch high up, 1 a membrane with gill
 * slits, 2 a cluster of blisters; each laid out one way where the lot has
 * two windows to a side (win2) and another where it has one. */
static void pieceFacade(int v) {
  lobeSide(v == 1 ? GLOW_TEAL : GLOW_LIME);
  if (v == 0) {
    hatch(0.36f, 0.39f, 0.10f, GLOW_LIME, 1, "_if_win2");
    hatch(0.63f, 0.36f, 0.085f, GLOW_MAGENTA, 1, "_not_win2");
    hatch(0.31f, 0.70f, 0.045f, GLOW_TEAL, 0, "_not_win2");
    pore(0.70f, 0.20f, 0.014f, GLOW_TEAL);
    pore(0.75f, 0.27f, 0.010f, GLOW_TEAL);
    pore(0.79f, 0.22f, 0.008f, GLOW_TEAL);
  } else if (v == 1) {
    static const float sl[2][3][3] = {{{0.43f, 0.24f, 0.48f}, {0.50f, 0.17f, 0.54f}, {0.57f, 0.27f, 0.46f}},
                                      {{0.40f, 0.30f, 0.50f}, {0.47f, 0.22f, 0.55f}, {0.54f, 0.33f, 0.47f}}};
    for (int w = 0; w < 2; w++) {
      const char *cond = w ? "_not_win2" : "_if_win2";
      float cu = w ? 0.47f : 0.50f, cy = w ? 0.39f : 0.36f;
      part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
      word("stone_light_08%s", cond);
      faceLip(cu, cy, 0.14f, 0.23f, 0.03f, 0.014f, 0.002f);
      word("glass_dark_10%s", cond);
      faceOval(cu, cy, 0.14f, 0.23f, 0.005f, 0);
      part(SCENE3D_MATERIAL_GLOW, GLOW_TEAL, NULL);
      word("%s", cond + 1);
      for (int k = 0; k < 3; k++) {
        float u = sl[w][k][0], y0 = sl[w][k][1], y1 = sl[w][k][2];
        lobePatch(u - 0.009f, u + 0.009f, y0, y1, 0.009f, 1, 6);
      }
    }
    pore(0.22f, 0.26f, 0.012f, GLOW_LIME);
  } else {
    blister(0.30f, 0.44f, 0.075f, 0.022f, 0, "_if_win2");
    blister(0.46f, 0.70f, 0.045f, 0.016f, GLOW_LIME, "_if_win2");
    blister(0.64f, 0.30f, 0.062f, 0.02f, GLOW_TEAL, "_if_win2");
    blister(0.74f, 0.46f, 0.036f, 0.013f, 0, "_if_win2");
    blister(0.58f, 0.42f, 0.08f, 0.022f, GLOW_LIME, "_not_win2");
    blister(0.38f, 0.26f, 0.05f, 0.017f, 0, "_not_win2");
    blister(0.30f, 0.70f, 0.034f, 0.012f, GLOW_MAGENTA, "_not_win2");
  }
}

/* facade_door: a low oval mouth with a lip and a glowing rim, its iris
 * leaves, and a tongue down to the ground. */
static void pieceDoor(int v) {
  lobeSide(GLOW_LIME);
  const float cu = 0.5f, cy = 0.20f, ru = 0.14f, ry = 0.26f;
  /* the lip */
  {
    LipCtx c = {cu, cy, ru, ry, 0.035f, 0.018f, 0.002f, 0.0f};
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_12");
    psurf(20, 2, lipPos, &c, FACE_DIR, 0, 0, -1);
  }
  /* the membrane */
  {
    OvalCtx c = {cu, cy, ru, ry, 0.006f, 0, 0.0f};
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "door");
    psurf(20, 2, ovalPos, &c, FACE_DIR, 0, 0, -1);
  }
  /* its glowing rim, just inside the lip */
  {
    LipCtx c = {cu, cy, ru * 0.9f, ry * 0.93f, 0.014f, 0.011f, 0.011f, 0.0f};
    part(SCENE3D_MATERIAL_GLOW, v == 1 ? GLOW_MAGENTA : GLOW_LIME, NULL);
    psurf(20, 1, lipPos, &c, FACE_DIR, 0, 0, -1);
  }
  /* the iris: five leaves curling in to the middle */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "door_dark_30");
  for (int k = 0; k < 5; k++) {
    float a0 = 2 * PI * k / 5 + 1.2f;
    float p0[3], p1[3], p2[3], n[3];
    facePt(cu + 0.015f * cosf(a0), cy + 0.03f + 0.02f * sinf(a0), 0.009f, p0, n);
    facePt(cu + ru * 0.85f * cosf(a0 + 0.8f), fmaxf(0.01f, cy + ry * 0.85f * sinf(a0 + 0.8f)), 0.009f, p1, n);
    facePt(cu + ru * 0.85f * cosf(a0 + 1.0f), fmaxf(0.01f, cy + ry * 0.85f * sinf(a0 + 1.0f)), 0.009f, p2, n);
    float in[3] = {p0[0] - n[0], p0[1] - n[1], p0[2] - n[2]};
    triAway(p0, p1, p2, in);
  }
  /* the tongue: a low swelling from the mouth to the ground */
  {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_06");
    Ell e = {{0.5f, -0.012f, -0.036f}, {0.15f, 0.042f, 0.04f}, 0, PI / 2, -PI, PI, 1, 0, NULL};
    ell(e, 14, 3);
  }
  /* a blister high to one side */
  blister(0.76f, 0.40f, 0.055f, 0.018f, v == 1 ? GLOW_MAGENTA : GLOW_TEAL, "");
  pore(0.24f, 0.44f, 0.012f, GLOW_TEAL);
  pore(0.27f, 0.50f, 0.009f, GLOW_TEAL);
}

/* ------------------------------------------------------------------ */
/* Corners                                                             */
/* ------------------------------------------------------------------ */

/* A ribbed stalk standing from the footing to the eaves at (x, z), radius
 * r at the waist, ringed, with a glowing ring at the seam and a rounded
 * knuckle on top. */
static void stalk2(float x, float z, float r, float top, unsigned glow, int orb) {
  float pts[24][3], rad[24];
  int n = 0;
  for (int i = 0; i < 16; i++) {
    float y = -0.2f + (top + 0.2f) * i / 15.0f;
    pts[n][0] = x;
    pts[n][1] = y;
    pts[n][2] = z;
    rad[n] = r * (0.80f + 0.20f * lobeB(y)) * (1 + 0.08f * cosf(clampf(y, 0, 1) * 2 * PI * 7));
    n++;
  }
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone");
  sweep((const float(*)[3])pts, rad, n, 10, 0);
  /* the knuckle */
  float rt = rad[n - 1];
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_08");
  {
    Ell e = {{x, top, z}, {rt, rt * 0.75f, rt}, 0, PI / 2, -PI, PI, 1, 0, NULL};
    ell(e, 12, 3);
  }
  /* the ring at the seam */
  part(SCENE3D_MATERIAL_GLOW, glow, NULL);
  {
    float y = GARLAND_Y + 0.04f - GARLAND_DIP, r1 = r * (0.80f + 0.20f * lobeB(y)) * 1.1f;
    tubeY(x, z, y - 0.007f, y + 0.007f, r1, r1, 12, 0);
  }
  if (orb) {
    part(SCENE3D_MATERIAL_GLOW, GLOW_MAGENTA, NULL);
    sphere(x, top + rt * 0.75f + 0.008f, z, 0.018f, 0.018f, 0.018f, 6, 4);
  }
}

static void pieceCornerOuter(int v) { stalk2(0.06f, 0.06f, 0.088f, EAVE, GLOW_LIME, v == 0); }
static void pieceCornerInner(int v) {
  (void)v;
  stalk2(0.05f, 0.05f, 0.088f, EAVE, GLOW_TEAL, 0);
}

/* ------------------------------------------------------------------ */
/* Roofs                                                               */
/* ------------------------------------------------------------------ */

#define DOME_H 0.27f
#define DOME_M 2.4f /* how square its foot is: 2 a circle */
/* How far out from the square's middle (x, z) is, 1 at the dome's foot,
 * which touches the square's sides at their middles. */
static float domeR(float x, float z) {
  float dx = fabsf(x - 0.5f) / 0.5f, dz = fabsf(z - 0.5f) / 0.5f;
  return powf(powf(dx, DOME_M) + powf(dz, DOME_M), 1 / DOME_M);
}
/* The height of a square's dome at (x, z): the eaves outside its foot. */
static float domeY(float x, float z) {
  float r = domeR(x, z);
  if (r >= 1) return baseY(x, z);
  return baseY(x, z) + DOME_H * powf(1 - powf(r, 2.2f), 0.6f);
}
static void domeN(float x, float z, float n[3]) {
  const float e = 2e-3f;
  float dx = (domeY(fminf(x + e, 1), z) - domeY(fmaxf(x - e, 0), z)) / (fminf(x + e, 1) - fmaxf(x - e, 0));
  float dz = (domeY(x, fminf(z + e, 1)) - domeY(x, fmaxf(z - e, 0))) / (fminf(z + e, 1) - fmaxf(z - e, 0));
  n[0] = -dx;
  n[1] = 1;
  n[2] = -dz;
  norm3(n);
}
/* A point on the dome, off along its normal. */
static void domePt(float x, float z, float off, float p[3]) {
  float n[3];
  domeN(x, z, n);
  p[0] = x + n[0] * off;
  p[1] = domeY(x, z) + n[1] * off;
  p[2] = z + n[2] * off;
}

typedef struct DomeCtx { float x0, x1, z0, z1, off; } DomeCtx;
static void domePos(void *ctx, float s, float t, float p[3]) {
  DomeCtx *c = ctx;
  domePt(mixf(c->x0, c->x1, s), mixf(c->z0, c->z1, t), c->off, p);
}

/* A disc or a ring lying on the dome round (cx, cz), r0 to r1 out. */
typedef struct DiscCtx { float cx, cz, r0, r1, off, lift; } DiscCtx;
static void discPos(void *ctx, float s, float t, float p[3]) {
  DiscCtx *c = ctx;
  float a = 2 * PI * s, r = mixf(c->r0, c->r1, t);
  float k = c->r1 > 0 ? r / c->r1 : 0;
  domePt(c->cx + r * cosf(a), c->cz + r * sinf(a), c->off + c->lift * sqrtf(fmaxf(0, 1 - k * k)), p);
}
static void domeDisc(float cx, float cz, float r0, float r1, float off, float lift, int rings) {
  DiscCtx c = {cx, cz, r0, r1, off, lift};
  psurf(16, rings, discPos, &c, FACE_DIR, 0, 1, 0);
}

/* A strip lying on the dome along a path of (x, z) points, w wide. */
static void domeStrip(const float (*xz)[2], int n, float w, float off) {
  uint32_t first = M->vertCount;
  for (int i = 0; i < n; i++) {
    const float *a = xz[i > 0 ? i - 1 : 0], *b = xz[i < n - 1 ? i + 1 : n - 1];
    float tx = b[0] - a[0], tz = b[1] - a[1], l = sqrtf(tx * tx + tz * tz);
    if (l < 1e-9f) l = 1;
    float sx = -tz / l * w / 2, sz = tx / l * w / 2, p[3], nn[3];
    domePt(xz[i][0] + sx, xz[i][1] + sz, off, p);
    domeN(xz[i][0], xz[i][1], nn);
    vtx(p[0], p[1], p[2], nn[0], nn[1], nn[2], NOUV, NOUV);
    domePt(xz[i][0] - sx, xz[i][1] - sz, off, p);
    vtx(p[0], p[1], p[2], nn[0], nn[1], nn[2], NOUV, NOUV);
  }
  for (int i = 0; i + 1 < n; i++) {
    uint32_t a = first + 2 * i;
    triOut(a, a + 1, a + 3);
    triOut(a, a + 3, a + 2);
  }
}

/* The dark skirt inside a house square, SKIRT_IN in from each side, from
 * the footing to the eaves. */
static void skirt(void) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_45");
  for (int s = 0; s < 4; s++) sideQuad(s, SKIRT_IN, 1 - SKIRT_IN, -1.0f, EAVE, -SKIRT_IN);
  /* and the ground in the grooves between the sides and the skirt */
  flatQuad(0, 1, 0, 1, 0.006f, 0);
}

/* roof_flat_mid: the square's dome in the shell of the walls, standing on
 * the arches of its sides. 0 swollen in eight lobes under a cap in the
 * roof's colour with a glowing eye, 1 with a glass lens at its crown, 2
 * with a cap and a spiral of glowing pores. */
/* The dome itself, in rings out from its crown to its foot. */
typedef struct PolarCtx { float off, lobes, deep; } PolarCtx;
static void domePolarPos(void *ctx, float s, float t, float p[3]) {
  PolarCtx *pc = ctx;
  float a = 2 * PI * s, r = sinf(t * PI / 2);
  float c = cosf(a), sn = sinf(a);
  float ux = (c < 0 ? -1 : 1) * powf(fabsf(c), 2 / DOME_M), uz = (sn < 0 ? -1 : 1) * powf(fabsf(sn), 2 / DOME_M);
  float x = 0.5f + 0.5f * r * ux, z = 0.5f + 0.5f * r * uz;
  float off = pc->off;
  if (pc->lobes > 0) off += pc->deep * r * (1 - r) * 4 * (0.5f + 0.5f * cosf(pc->lobes * a));
  if (t >= 1) {
    p[0] = x;
    p[1] = baseY(x, z) + pc->off;
    p[2] = z;
    return;
  }
  domePt(x, z, off, p);
}
/* The roofs' base, the arches carried across the square. */
static void basePos(void *ctx, float s, float t, float p[3]) {
  (void)ctx;
  p[0] = s;
  p[1] = baseY(s, t);
  p[2] = t;
}
static void pieceRoofFlat(int v) {
  skirt();
  /* the shell round its foot, where four domes leave a hollow */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_dark_06");
  psurf(10, 10, basePos, NULL, FACE_DIR, 0, 1, 0);
  /* the dome, in the wall's shell; the first swollen in eight lobes */
  PolarCtx pc = {0, v == 0 ? 8.0f : 0.0f, 0.022f};
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_light_08");
  psurf(32, 9, domePolarPos, &pc, FACE_DIR, 0, 1, 0);
  if (v == 0) {
    /* a cap in the roof's colour over the lobes, a glowing eye in it */
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof");
    domeDisc(0.5f, 0.5f, 0, 0.13f, 0.018f, 0.008f, 3);
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof_dark_25");
    domeDisc(0.5f, 0.5f, 0, 0.06f, 0.028f, 0, 1);
    part(SCENE3D_MATERIAL_GLOW, GLOW_TEAL, NULL);
    domeDisc(0.5f, 0.5f, 0.04f, 0.055f, 0.03f, 0, 1);
  } else if (v == 1) {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_10");
    domeDisc(0.5f, 0.5f, 0.12f, 0.155f, 0.004f, 0.012f, 2);
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "glass_light_25");
    domeDisc(0.5f, 0.5f, 0, 0.125f, 0.004f, 0.05f, 4);
  } else {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof_dark_12");
    domeDisc(0.5f, 0.5f, 0, 0.10f, 0.004f, 0.01f, 2);
    part(SCENE3D_MATERIAL_GLOW, GLOW_AMBER, NULL);
    for (int k = 0; k < 8; k++) {
      float a = 2.4f * k, r = 0.13f + 0.035f * k;
      domeDisc(0.5f + r * cosf(a), 0.5f + r * sinf(a), 0, 0.016f + 0.002f * (k & 1), 0.003f, 0.005f, 1);
    }
  }
}

/* parapet_side: the lip where a dome meets an open side or another lot's
 * roof: a rolled bead riding the dome's foot, a lime line along its top. */
static void lipPath(float pts[][3], float rad[], int n, float z, float off) {
  for (int i = 0; i < n; i++) {
    float x = (float)i / (n - 1);
    pts[i][0] = x;
    pts[i][1] = topY(x) + off;
    pts[i][2] = z;
    rad[i] = 0.026f;
  }
}
static void pieceParapetSide(int v) {
  (void)v;
  float pts[11][3], rad[11];
  lipPath(pts, rad, 11, 0.026f, 0.012f);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_06");
  sweep((const float(*)[3])pts, rad, 11, 6, 0);
  part(SCENE3D_MATERIAL_GLOW, GLOW_LIME, NULL);
  for (int i = 0; i < 11; i++) {
    pts[i][1] += 0.024f;
    rad[i] = 0.0085f;
  }
  sweep((const float(*)[3])pts, rad, 11, 4, 0);
}

/* parapet_corner: a knob where two lips meet, a magenta light on it. */
static void pieceParapetCorner(int v) {
  (void)v;
  float y = EAVE + 0.014f;
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_06");
  sphere(0.026f, y, 0.026f, 0.038f, 0.034f, 0.038f, 10, 6);
  part(SCENE3D_MATERIAL_GLOW, GLOW_MAGENTA, NULL);
  sphere(0.026f, y + 0.036f, 0.026f, 0.016f, 0.016f, 0.016f, 6, 4);
}

/* roof_prop: what grows on a dome's crown. Tanks (if_tanks): a clutch of
 * storage bulbs; huts (if_huts): a hatch pod; and otherwise, by variant, a
 * glass eye, two feelers with glowing bulbs, a pod of violet crystals or
 * three vent worms. Each is sunk into the dome, whatever its height. */
static void bulb(float x, float z, float r, float sink, const char *w) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, w);
  sphere(x, domeY(x, z) + r * (1 - sink), z, r, r * 0.92f, r, 12, 8);
}
static void feeler(float x, float z, float dx, float dz, float h, unsigned glow, const char *cond) {
  float pts[10][3], rad[10], y0 = domeY(x, z) - 0.03f;
  for (int i = 0; i < 10; i++) {
    float t = (float)i / 9;
    pts[i][0] = x + dx * t * t;
    pts[i][1] = y0 + h * t;
    pts[i][2] = z + dz * t * t;
    rad[i] = 0.018f - 0.011f * t;
  }
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
  word("stone_dark_10%s", cond);
  sweep((const float(*)[3])pts, rad, 10, 6, 0);
  part(SCENE3D_MATERIAL_GLOW, glow, NULL);
  word("%s", cond + 1);
  sphere(pts[9][0], pts[9][1] + 0.012f, pts[9][2], 0.024f, 0.024f, 0.024f, 8, 5);
}
static void pieceRoofProp(int v) {
  /* tanks: storage bulbs */
  bulb(0.40f, 0.44f, 0.10f, 0.35f, "stone_light_10_if_tanks");
  bulb(0.63f, 0.52f, 0.075f, 0.3f, "stone_light_10_if_tanks");
  bulb(0.50f, 0.67f, 0.055f, 0.3f, "wall_light_10_if_tanks");
  part(SCENE3D_MATERIAL_GLOW, GLOW_TEAL, "if_tanks");
  {
    float y = domeY(0.40f, 0.44f) + 0.065f;
    tubeY(0.40f, 0.44f, y, y + 0.012f, 0.096f, 0.096f, 12, 0);
  }
  /* huts: a hatch pod */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_light_08_if_huts_not_tanks");
  {
    float y = domeY(0.5f, 0.5f) - 0.04f;
    Ell e = {{0.5f, y, 0.52f}, {0.17f, 0.15f, 0.15f}, 0, PI / 2, -PI, PI, 1, 0, NULL};
    ell(e, 14, 5);
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_10_if_huts_not_tanks");
    sphere(0.5f, y + 0.07f, 0.375f, 0.05f, 0.045f, 0.012f, 10, 4);
    part(SCENE3D_MATERIAL_GLOW, GLOW_LIME, "if_huts_not_tanks");
    sphere(0.5f, y + 0.07f, 0.366f, 0.032f, 0.028f, 0.006f, 10, 4);
  }
  const char *rest = "_not_tanks_not_huts";
  switch (v) {
    case 0: { /* a glass eye */
      float y = domeY(0.5f, 0.5f);
      part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
      word("stone%s", rest);
      tubeY(0.5f, 0.5f, y - 0.03f, y + 0.02f, 0.15f, 0.14f, 14, 2);
      word("glass_light_20%s", rest);
      dome(0.5f, y + 0.02f, 0.5f, 0.125f, 0.09f, 14, 4);
      part(SCENE3D_MATERIAL_GLOW, GLOW_TEAL, NULL);
      word("%s", rest + 1);
      tubeY(0.5f, 0.5f, y + 0.012f, y + 0.026f, 0.142f, 0.142f, 14, 0);
      break;
    }
    case 1: /* two feelers */
      feeler(0.46f, 0.50f, -0.06f, -0.04f, 0.17f, GLOW_LIME, rest);
      feeler(0.56f, 0.54f, 0.05f, 0.03f, 0.12f, GLOW_MAGENTA, rest);
      break;
    case 2: { /* a pod of violet crystals */
      float y = domeY(0.5f, 0.5f) - 0.01f;
      part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
      word("stone_dark_10%s", rest);
      tubeY(0.5f, 0.5f, y - 0.03f, y + 0.02f, 0.12f, 0.10f, 10, 2);
      part(SCENE3D_MATERIAL_GLOW, GLOW_VIOLET, NULL);
      word("%s", rest + 1);
      crystal(0.5f, y + 0.01f, 0.5f, 0.17f, 0.04f, 0.03f, -0.02f, 5, 0.2f, 0, 0);
      crystal(0.56f, y + 0.01f, 0.47f, 0.09f, 0.03f, 0.4f, -0.2f, 4, 0.5f, 0, 0);
      crystal(0.45f, y + 0.01f, 0.55f, 0.08f, 0.03f, -0.4f, 0.3f, 4, 0.1f, 0, 0);
      break;
    }
    default: /* three vent worms */
      for (int k = 0; k < 3; k++) {
        float a = 2 * PI * k / 3 + 0.4f, x = 0.5f + 0.07f * cosf(a), z = 0.5f + 0.07f * sinf(a);
        float h = 0.09f + 0.035f * k, y0 = domeY(x, z) - 0.03f, pts[6][3], rad[6];
        for (int i = 0; i < 6; i++) {
          float t = (float)i / 5;
          pts[i][0] = x + 0.03f * cosf(a) * t;
          pts[i][1] = y0 + (h + 0.03f) * t;
          pts[i][2] = z + 0.03f * sinf(a) * t;
          rad[i] = 0.038f * (1 - 0.25f * t) * (1 + 0.12f * cosf(t * 12));
        }
        part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
        word("roof_light_20%s", rest);
        sweep((const float(*)[3])pts, rad, 6, 10, 0);
        part(SCENE3D_MATERIAL_GLOW, GLOW_AMBER, NULL);
        word("%s", rest + 1);
        sphere(pts[5][0], pts[5][1] - 0.004f, pts[5][2], rad[5] * 0.85f, 0.008f, rad[5] * 0.85f, 10, 2);
      }
      break;
  }
}

/* ---- the tube halls (the game's pitched roofs) ---- */

#define TUBE_H 0.27f   /* how high the tube stands over its base */
#define TUBE_SEAM 0.62f /* its size where two squares meet, of its size between */
static float tubeS(float x) { return TUBE_SEAM + (1 - TUBE_SEAM) * powf(fmaxf(0, sinf(PI * clampf(x, 0, 1))), 0.8f); }
/* A point of a round section of half width a and height b over y0, at
 * angle t (0 at +z, pi at -z) round it; `n` squares it off. */
static void sectionAt(float t, float a, float b, float n, float *zc, float *y) {
  float c = cosf(t), s = sinf(t);
  float cc = powf(fabsf(c), 2 / n), ss = powf(fabsf(s), 2 / n);
  *zc = a * (c < 0 ? -cc : cc);
  *y = b * ss;
}
typedef struct TubeCtx { float x0, x1, grow; } TubeCtx;
static void tubePos(void *ctx, float s, float t, float p[3]) {
  TubeCtx *c = ctx;
  float x = mixf(c->x0, c->x1, s), k = tubeS(x), zc, y;
  sectionAt(PI * t, 0.5f * k + c->grow, TUBE_H * k + c->grow, 2.4f, &zc, &y);
  p[0] = x;
  p[1] = baseY(x, 0.5f + zc) + y;
  p[2] = 0.5f + zc;
}
/* A rib round the tube's section at x. */
static void tubeRib(float x, float r, float grow) {
  float pts[17][3], rad[17], k = tubeS(x);
  for (int i = 0; i < 17; i++) {
    float zc, y;
    sectionAt(PI * i / 16, 0.5f * k + grow, TUBE_H * k + grow, 2.4f, &zc, &y);
    pts[i][0] = x;
    pts[i][1] = baseY(x, 0.5f + zc) + y;
    pts[i][2] = 0.5f + zc;
    rad[i] = r;
  }
  sweep((const float(*)[3])pts, rad, 17, 6, 0);
}

/* roof_pitch_mid: one segment of a tube hall over the square, its run east
 * to west, pinched at both ends where it meets the next, a rib there, a
 * row of glowing pores along its top, on a dark deck. */
static void pieceRoofPitch(int v) {
  skirt();
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof_dark_30");
  psurf(10, 10, basePos, NULL, FACE_DIR, 0, 1, 0);
  TubeCtx c = {0, 1, 0};
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof");
  psurf(12, 12, tubePos, &c, FACE_XAXIS, 0, EAVE - 0.1f, 0.5f);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_06");
  tubeRib(0.018f, 0.02f, 0.004f);
  tubeRib(0.982f, 0.02f, 0.004f);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof_light_12");
  tubeRib(0.5f, 0.012f, 0.0f);
  part(SCENE3D_MATERIAL_GLOW, GLOW_TEAL, NULL);
  for (int k = 0; k < 3; k++) {
    float x = 0.28f + 0.22f * k + (v ? 0.05f : 0), y = baseY(x, 0.5f) + TUBE_H * tubeS(x);
    sphere(x, y, 0.5f, 0.022f, 0.008f, 0.022f, 8, 3);
  }
}

/* roof_gable: the round cap on the north end of a tube running north to
 * south, an iris glowing in it. */
typedef struct CapCtx { float a, b, depth; } CapCtx;
static void capPos(void *ctx, float s, float t, float p[3]) {
  CapCtx *c = ctx;
  float zc, y;
  sectionAt(PI * s, c->a * t, c->b * t, 2.4f, &zc, &y);
  p[0] = 0.5f + zc;
  p[1] = baseY(0.5f + zc, 0) + y;
  p[2] = -c->depth * sqrtf(fmaxf(0, 1 - t * t));
}
static void pieceRoofGable(int v) {
  (void)v;
  float k = tubeS(0);
  CapCtx c = {0.5f * k, TUBE_H * k, 0.062f};
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "roof_light_08");
  psurf(16, 6, capPos, &c, FACE_POINT, 0.5f, EAVE, 0.4f);
  /* a rib round its rim */
  {
    float pts[17][3], rad[17];
    for (int i = 0; i < 17; i++) {
      float zc, y;
      sectionAt(PI * i / 16, 0.5f * k + 0.004f, TUBE_H * k + 0.004f, 2.4f, &zc, &y);
      pts[i][0] = 0.5f + zc;
      pts[i][1] = baseY(0.5f + zc, 0) + y;
      pts[i][2] = 0.004f;
      rad[i] = 0.02f;
    }
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_06");
    sweep((const float(*)[3])pts, rad, 17, 6, 0);
  }
  /* the iris: a dark eye in a glowing ring */
  float cy = baseY(0.5f, 0) + TUBE_H * k * 0.40f;
  part(SCENE3D_MATERIAL_GLOW, GLOW_LIME, NULL);
  sphere(0.5f, cy, -0.05f, 0.062f, 0.050f, 0.016f, 14, 4);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "glass_dark_40");
  sphere(0.5f, cy, -0.058f, 0.044f, 0.034f, 0.014f, 14, 4);
}

/* roof_chimney: a breathing horn curling up out of the tube's flank, its
 * mouth glowing. */
static void pieceRoofChimney(int v) {
  float pts[12][3], rad[12];
  for (int i = 0; i < 12; i++) {
    float t = (float)i / 11;
    pts[i][0] = 0.56f + 0.05f * t;
    pts[i][1] = 1.10f + 0.32f * sinf(t * PI / 2);
    pts[i][2] = 0.66f + 0.13f * t * t;
    rad[i] = (0.05f - 0.022f * t) * (1 + 0.1f * cosf(t * 28));
  }
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_dark_10");
  sweep((const float(*)[3])pts, rad, 12, 10, 0);
  part(SCENE3D_MATERIAL_GLOW, v == 1 ? GLOW_LIME : GLOW_MAGENTA, NULL);
  {
    float t[3];
    sub3(pts[11], pts[10], t);
    norm3(t);
    float c[3] = {pts[11][0] - t[0] * 0.004f, pts[11][1] - t[1] * 0.004f, pts[11][2] - t[2] * 0.004f};
    float ring[12][3], b1[3], b2[3], up[3] = {1, 0, 0};
    cross3(t, up, b1);
    norm3(b1);
    cross3(t, b1, b2);
    for (int i = 0; i < 12; i++) {
      float a = 2 * PI * i / 12;
      for (int k = 0; k < 3; k++) ring[i][k] = c[k] + (b1[k] * cosf(a) + b2[k] * sinf(a)) * rad[11] * 0.95f;
    }
    fanN((const float(*)[3])ring, 12, c, t);
  }
}

/* ------------------------------------------------------------------ */
/* Walls: ducts                                                        */
/* ------------------------------------------------------------------ */

#define DUCT_W 0.47f    /* half the duct's width at its middle */
#define DUCT_SEAM 0.86f /* its width where two squares meet, of that */
#define DUCT_N 2.6f     /* how square its section is */
#define NODE_W 0.485f   /* the bulb where ducts turn, branch or end */
#define NODE_H 1.07f
static float ductS(float x) { return DUCT_SEAM + (1 - DUCT_SEAM) * powf(fmaxf(0, sinf(PI * clampf(x, 0, 1))), 0.8f); }
/* The duct's half width at height y over its foot, at x. */
static float ductHalfAt(float x, float y) {
  if (y >= 1.0f) return 0;
  return DUCT_W * ductS(x) * powf(fmaxf(0, 1 - powf(fmaxf(y, 0), DUCT_N)), 1 / DUCT_N);
}

/* A duct running along x from x0 to x1, its section the full height and
 * ductS(x) of its width; ribs at its ends where they meet the square's
 * sides, and a cap there; a glowing line along its crest. */
typedef struct DuctCtx { float x0, x1; } DuctCtx;
static void ductPos(void *ctx, float s, float t, float p[3]) {
  DuctCtx *c = ctx;
  float x = mixf(c->x0, c->x1, s), zc, y;
  sectionAt(PI * t, DUCT_W * ductS(x), 1.0f, DUCT_N, &zc, &y);
  p[0] = x;
  p[1] = y;
  p[2] = 0.5f + zc;
}
static void ductSectionPts(float x, float grow, float pts[][3], int n) {
  for (int i = 0; i < n; i++) {
    float zc, y;
    sectionAt(PI * i / (n - 1), DUCT_W * ductS(x) + grow, 1.0f + grow, DUCT_N, &zc, &y);
    pts[i][0] = x;
    pts[i][1] = y;
    pts[i][2] = 0.5f + zc;
  }
}
static void duct(float x0, float x1) {
  DuctCtx c = {x0, x1};
  int ns = (int)(fabsf(x1 - x0) * 12 + 0.5f);
  if (ns < 2) ns = 2;
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall");
  psurf(ns, 14, ductPos, &c, FACE_XAXIS, 0, 0.0f, 0.5f);
  /* the footing, down both sides */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_10");
  for (int side = 0; side < 2; side++) {
    for (int i = 0; i < ns; i++) {
      float xa = mixf(x0, x1, (float)i / ns), xb = mixf(x0, x1, (float)(i + 1) / ns);
      float sg = side ? 1.0f : -1.0f;
      float a[3] = {xa, -1, 0.5f + sg * DUCT_W * ductS(xa)}, b[3] = {xb, -1, 0.5f + sg * DUCT_W * ductS(xb)};
      float cc[3] = {xb, 0.01f, b[2]}, d[3] = {xa, 0.01f, a[2]}, in[3] = {(xa + xb) / 2, 0, 0.5f};
      triAway(a, b, cc, in);
      triAway(a, cc, d, in);
    }
  }
  /* knobs along its crest, and gills low down its sides */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_10");
  for (int k = 0; k < 4; k++) {
    float x = 0.125f + 0.25f * k;
    if (x < x0 + 0.03f || x > x1 - 0.03f) continue;
    sphere(x, 1.0f, 0.5f, 0.045f, 0.03f, 0.035f, 10, 4);
  }
  part(SCENE3D_MATERIAL_GLOW, GLOW_TEAL, NULL);
  for (int side = 0; side < 2; side++) {
    for (int k = 0; k < 3; k++) {
      float x = (side ? 0.56f : 0.36f) + 0.055f * k;
      if (x < x0 + 0.02f || x > x1 - 0.02f) continue;
      float sg = side ? 1.0f : -1.0f, ya = 0.20f + 0.02f * k, yb = ya + 0.16f;
      float a[3] = {x - 0.009f, ya, 0.5f + sg * (ductHalfAt(x - 0.009f, ya) + 0.004f)};
      float b[3] = {x + 0.009f, ya, 0.5f + sg * (ductHalfAt(x + 0.009f, ya) + 0.004f)};
      float c2[3] = {x + 0.03f, yb, 0.5f + sg * (ductHalfAt(x + 0.03f, yb) + 0.004f)};
      float d[3] = {x + 0.012f, yb, 0.5f + sg * (ductHalfAt(x + 0.012f, yb) + 0.004f)};
      float n[3] = {0, 0.3f, sg};
      quadN(a, b, c2, d, n, NULL);
    }
  }
  /* the crest line */
  part(SCENE3D_MATERIAL_GLOW, GLOW_LIME, NULL);
  {
    float a[3] = {x0, 1.004f, 0.485f}, b[3] = {x1, 1.004f, 0.485f}, cc[3] = {x1, 1.004f, 0.515f},
          d[3] = {x0, 1.004f, 0.515f}, n[3] = {0, 1, 0};
    quadN(a, b, cc, d, n, NULL);
  }
}
/* The rib and the cap at a duct's end on the square's side at x (0 or 1). */
static void ductEnd(float x) {
  float pts[19][3], rad[19], xi = x < 0.5f ? 0.02f : 0.98f;
  ductSectionPts(xi, 0.004f, pts, 19);
  for (int i = 0; i < 19; i++) rad[i] = 0.022f;
  pts[0][1] = pts[18][1] = 0.0f;
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_dark_08");
  sweep((const float(*)[3])pts, rad, 19, 6, 0);
  /* the cap: unseen where a duct goes on, a dark end where it meets a
     house */
  float c[3] = {x, 0.4f, 0.5f}, n[3] = {x < 0.5f ? -1.0f : 1.0f, 0, 0}, ring[20][3];
  ductSectionPts(x, -0.002f, ring, 19);
  ring[19][0] = x;
  ring[19][1] = 0;
  ring[19][2] = 0.5f;
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_30");
  fanN((const float(*)[3])ring, 20, c, n);
}
/* A duct from the square's west side to its middle, turned q quarter turns
 * (1 north, 2 east, 3 south). */
static void ductArm(int q) {
  uint32_t first = M->vertCount;
  duct(0.0f, 0.56f);
  ductEnd(0.0f);
  quarter(first, q);
}

/* The bulb in the middle where ducts meet. */
typedef struct NodeCtx { float w, h; } NodeCtx;
static void nodePos(void *ctx, float s, float t, float p[3]) {
  NodeCtx *c = ctx;
  float a = 2 * PI * s, y = c->h * t;
  float r = c->w * powf(fmaxf(0, 1 - powf(t, 2.4f)), 1 / 2.4f);
  p[0] = 0.5f + r * cosf(a);
  p[1] = y;
  p[2] = 0.5f + r * sinf(a);
}
static void node(int crown) {
  NodeCtx c = {NODE_W, NODE_H};
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_light_06");
  psurf(18, 9, nodePos, &c, FACE_YAXIS, 0.5f, 0, 0.5f);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_10");
  tubeY(0.5f, 0.5f, -1.0f, 0.01f, NODE_W, NODE_W, 18, 0);
  /* a ring of ribs round its shoulder, and a glowing ring and pore on top */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_dark_08");
  {
    float pts[19][3], rad[19];
    float y = 0.78f * NODE_H, r = NODE_W * powf(1 - powf(0.78f, 2.4f), 1 / 2.4f) + 0.004f;
    for (int i = 0; i < 19; i++) {
      float a = 2 * PI * i / 18;
      pts[i][0] = 0.5f + r * cosf(a);
      pts[i][1] = y;
      pts[i][2] = 0.5f + r * sinf(a);
      rad[i] = 0.02f;
    }
    sweep((const float(*)[3])pts, rad, 19, 5, 0);
  }
  part(SCENE3D_MATERIAL_GLOW, GLOW_LIME, NULL);
  {
    float y = 0.93f * NODE_H, r = NODE_W * powf(1 - powf(0.93f, 2.4f), 1 / 2.4f) + 0.003f;
    tubeY(0.5f, 0.5f, y, y + 0.02f, r, r * 0.97f, 18, 0);
  }
  if (crown) {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_08");
    tubeY(0.5f, 0.5f, NODE_H - 0.03f, NODE_H + 0.05f, 0.07f, 0.05f, 12, 0);
    part(SCENE3D_MATERIAL_GLOW, GLOW_MAGENTA, NULL);
    sphere(0.5f, NODE_H + 0.06f, 0.5f, 0.035f, 0.03f, 0.035f, 10, 5);
  }
}

/* The ground under a wall square, which a duct's round section does not
 * cover to its sides: dark, so that no gap shows through to the sky. */
static void wallFloor(void) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_35");
  flatQuad(0, 1, 0, 1, 0.006f, 0);
}

static void pieceWallPost(int v) { (void)v; wallFloor(); node(1); }
static void pieceWallEnd(int v) { (void)v; wallFloor(); ductArm(3); node(0); }              /* joins the south */
static void pieceWallStraight(int v) {                                          /* joins east and west */
  (void)v;
  wallFloor();
  duct(0.0f, 1.0f);
  ductEnd(0.0f);
  ductEnd(1.0f);
}
static void pieceWallCorner(int v) { (void)v; wallFloor(); ductArm(3); ductArm(2); node(0); } /* joins south and east */
static void pieceWallT(int v) {                                                 /* joins east, west, south */
  (void)v;
  pieceWallStraight(0);
  ductArm(3);
  node(0);
}
static void pieceWallCross(int v) {
  (void)v;
  pieceWallStraight(0);
  ductArm(1);
  ductArm(3);
  node(0);
}

/* ------------------------------------------------------------------ */
/* Damage                                                              */
/* ------------------------------------------------------------------ */

/* A broken top along x: n points from x 0 to 1, the ends whole. */
static const float kBreachX[8] = {0, 0.14f, 0.29f, 0.43f, 0.57f, 0.71f, 0.86f, 1};
static float breachH(const float h[8], float x) {
  for (int i = 0; i < 7; i++)
    if (x <= kBreachX[i + 1]) return mixf(h[i], h[i + 1], (x - kBreachX[i]) / (kBreachX[i + 1] - kBreachX[i]));
  return h[7];
}

/* wall_breach: a duct running east to west broken open: its shell cut off
 * at a ragged height, the dark core showing along the cut, its ends meeting
 * its neighbours'. */
typedef struct BreachCtx { const float *h; } BreachCtx;
static void breachPos(void *ctx, float s, float t, float p[3]) {
  BreachCtx *c = ctx;
  float zc, y, x = s, top = breachH(c->h, x);
  sectionAt(PI * t, DUCT_W * ductS(x), 1.0f, DUCT_N, &zc, &y);
  if (y > top) y = top;
  p[0] = x;
  p[1] = y;
  p[2] = 0.5f + zc;
}
static void pieceBreach(int v) {
  float h[8] = {1.0f, 0.74f, 0.46f, 0.30f, 0.36f, 0.55f, 0.80f, 1.0f};
  if (v == 1) {
    static const float h2[8] = {1.0f, 0.62f, 0.40f, 0.42f, 0.28f, 0.44f, 0.70f, 1.0f};
    memcpy(h, h2, sizeof h);
  }
  BreachCtx c = {h};
  wallFloor();
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_rim");
  psurf(24, 14, breachPos, &c, FACE_XAXIS, 0, 0.0f, 0.5f);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_10_rim");
  for (int side = 0; side < 2; side++) {
    float sg = side ? 1.0f : -1.0f;
    for (int i = 0; i < 16; i++) {
      float xa = i / 16.0f, xb = (i + 1) / 16.0f;
      float a[3] = {xa, -1, 0.5f + sg * DUCT_W * ductS(xa)}, b[3] = {xb, -1, 0.5f + sg * DUCT_W * ductS(xb)};
      float cc[3] = {xb, 0.01f, b[2]}, d[3] = {xa, 0.01f, a[2]}, in[3] = {(xa + xb) / 2, 0, 0.5f};
      triAway(a, b, cc, in);
      triAway(a, cc, d, in);
    }
  }
  /* the core along the cut */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_30_rim");
  {
    uint32_t first = M->vertCount;
    const int n = 28;
    for (int i = 0; i <= n; i++) {
      float x = (float)i / n, y = breachH(h, x), w = ductHalfAt(x, y - 0.002f);
      vtx(x, y + 0.004f, 0.5f - w, 0, 1, 0, NOUV, NOUV);
      vtx(x, y + 0.004f, 0.5f + w, 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < n; i++) {
      uint32_t a = first + 2 * i;
      triOut(a, a + 1, a + 3);
      triOut(a, a + 3, a + 2);
    }
  }
  /* a glowing broken conduit in the core */
  part(SCENE3D_MATERIAL_GLOW, GLOW_LIME, "rim");
  {
    float x = kBreachX[3], y = h[3];
    float pts[2][3] = {{x - 0.03f, y + 0.006f, 0.5f}, {x + 0.03f, y + 0.006f, 0.5f}}, rad[2] = {0.01f, 0.01f};
    sweep((const float(*)[3])pts, rad, 2, 5, 3);
  }
  /* the ends, where the wall goes on as rubble or stops */
  for (int e = 0; e < 2; e++) {
    float x = e ? 1.0f : 0.0f, ring[20][3], cpt[3] = {x, 0.4f, 0.5f}, n[3] = {e ? 1.0f : -1.0f, 0, 0};
    ductSectionPts(x, 0, ring, 19);
    for (int i = 0; i < 19; i++) ring[i][1] = fminf(ring[i][1], h[e ? 7 : 0]);
    ring[19][0] = x;
    ring[19][1] = 0;
    ring[19][2] = 0.5f;
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, e ? "wall_rim_if_east_end" : "wall_rim_if_west_end");
    fanN((const float(*)[3])ring, 20, cpt, n);
  }
  /* shell shards and a crystal or two at the foot of each side */
  for (int k = 0; k < 6; k++) {
    float x = 0.12f + 0.76f * hashf(k, v, 31), side = (k & 1) ? 1.02f : -0.02f;
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, k % 3 ? "wall_light_10" : "ruin_dark_20");
    shard(x, 0.005f, side, 0.07f, 0.035f, hashf(k, v, 32) * PI, 0.25f, k);
  }
  part(SCENE3D_MATERIAL_GLOW, GLOW_VIOLET, NULL);
  crystal(0.40f, 0.0f, -0.035f, 0.07f, 0.018f, 0.2f, -0.3f, 4, 0.3f, 0, 0);
  crystal(0.62f, 0.0f, 1.035f, 0.06f, 0.016f, -0.2f, 0.3f, 4, 0.1f, 0, 0);
}

/* wreck_floor: the floor of a broken pod, its growth rings showing and
 * glowing in its cracks. */
static void pieceWreckFloor(int v) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_35");
  flatQuad(0, 1, 0, 1, 0.02f, 0);
  for (int s = 0; s < 4; s++) {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "foot_dark_20");
    sideQuad(s, 0, 1, -1.0f, 0.02f, 0);
  }
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_15");
  for (int r = 0; r < 3; r++) {
    float r0 = 0.12f + 0.11f * r, r1 = r0 + 0.035f;
    uint32_t first = M->vertCount;
    for (int i = 0; i <= 20; i++) {
      float a = 2 * PI * i / 20;
      vtx(0.5f + r0 * cosf(a), 0.024f + 0.001f * r, 0.5f + r0 * sinf(a), 0, 1, 0, NOUV, NOUV);
      vtx(0.5f + r1 * cosf(a), 0.024f + 0.001f * r, 0.5f + r1 * sinf(a), 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 20; i++) {
      uint32_t a = first + 2 * i;
      triOut(a, a + 1, a + 3);
      triOut(a, a + 3, a + 2);
    }
  }
  part(SCENE3D_MATERIAL_GLOW, v ? GLOW_MAGENTA : GLOW_TEAL, NULL);
  for (int k = 0; k < 5; k++) {
    float a = 2 * PI * k / 5 + v, r0 = 0.08f, r1 = 0.30f + 0.12f * hashf(k, v, 5);
    float cx = 0.5f, cz = 0.5f, w = 0.008f;
    float p0[3] = {cx + r0 * cosf(a) - w * sinf(a), 0.031f, cz + r0 * sinf(a) + w * cosf(a)};
    float p1[3] = {cx + r1 * cosf(a), 0.031f, cz + r1 * sinf(a)};
    float p2[3] = {cx + r0 * cosf(a) + w * sinf(a), 0.031f, cz + r0 * sinf(a) - w * cosf(a)};
    float below[3] = {cx, -1, cz};
    triAway(p0, p1, p2, below);
  }
}

/* wreck_wall: the lower shell of a side, broken off along a ragged top that
 * meets the neighbours' at each end, its dark inside face showing. */
typedef struct WreckCtx { const float *h; float in; } WreckCtx;
static void wreckPos(void *ctx, float s, float t, float p[3]) {
  WreckCtx *c = ctx;
  float u = s, y = mixf(-1.0f, breachH(c->h, u), t);
  lobeRaw(u, sideT(u, y), p);
  p[2] += c->in;
}
static void pieceWreckWall(int v) {
  float h[8] = {0.42f, 0.30f, 0.36f, 0.18f, 0.26f, 0.40f, 0.33f, 0.42f};
  if (v == 1) {
    static const float h2[8] = {0.40f, 0.44f, 0.24f, 0.16f, 0.30f, 0.22f, 0.36f, 0.40f};
    memcpy(h, h2, sizeof h);
  }
  const float thick = 0.05f;
  WreckCtx out = {h, 0}, inner = {h, thick};
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_rim");
  psurf(14, 8, wreckPos, &out, FACE_DIR, 0, 0, -1);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_25_rim");
  psurf(14, 8, wreckPos, &inner, FACE_DIR, 0, 0, 1);
  /* the broken top */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_10_rim");
  {
    uint32_t first = M->vertCount;
    for (int i = 0; i <= 20; i++) {
      float u = i / 20.0f, y = breachH(h, u), p[3];
      lobeRaw(u, sideT(u, y), p);
      vtx(p[0], p[1], p[2], 0, 1, 0, NOUV, NOUV);
      vtx(p[0], p[1], p[2] + thick, 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 20; i++) {
      uint32_t a = first + 2 * i;
      triOut(a, a + 1, a + 3);
      triOut(a, a + 3, a + 2);
    }
  }
  /* the ends, where the neighbour along is no wreck */
  for (int e = 0; e < 2; e++) {
    float u = e ? 1.0f : 0.0f, y = h[e ? 7 : 0], p[3];
    lobeRaw(u, 0, p);
    float a[3] = {u, -1, p[2]}, b[3] = {u, -1, p[2] + thick}, cc[3] = {u, y, p[2] + thick}, d[3] = {u, y, p[2]};
    float n[3] = {e ? 1.0f : -1.0f, 0, 0};
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, e ? "wall_rim_if_east_end" : "wall_rim_if_west_end");
    quadN(a, b, cc, d, n, NULL);
  }
}

/* wreck_inside: what lies inside a broken pod: curved pieces of its dome,
 * two of its ribs still standing, broken, and violet crystal grown up
 * through it. */
static void pieceWreckInside(int v) {
  for (int k = 0; k < 3; k++) {
    uint32_t first = M->vertCount;
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, k == 1 ? "roof_light_10" : "roof");
    Ell e = {{0, 0, 0}, {0.20f, 0.12f, 0.20f}, 0.25f, 1.15f, -0.9f, 0.6f, 1, 0, NULL};
    ell(e, 6, 3);
    float R[9], piv[3] = {0, 0, 0};
    rotAxis(R, hashf(k, v, 1) - 0.5f, 0.3f, hashf(k, v, 2) - 0.5f, 0.9f + hashf(k, v, 3));
    xform(first, R, piv, 0.32f + 0.36f * hashf(k, v, 4), 0.02f, 0.32f + 0.36f * hashf(k, v, 5));
    for (uint32_t i = first; i < M->vertCount; i++) {
      float *p = M->verts[i].pos;
      p[0] = clampf(p[0], 0.18f, 0.82f);
      p[2] = clampf(p[2], 0.16f, 0.84f);
      p[1] = clampf(p[1], 0.0f, 0.28f);
    }
  }
  /* two ribs, curving up from the floor and snapped off */
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_light_08");
  for (int k = 0; k < 2; k++) {
    float pts[9][3], rad[9];
    float x0 = k ? 0.78f : 0.20f, z0 = k ? 0.30f : 0.62f, dx = k ? -0.30f : 0.26f, dz = k ? 0.14f : -0.18f;
    float top = (k ? 0.40f : 0.34f) + 0.04f * v;
    for (int i = 0; i < 9; i++) {
      float t = (float)i / 8;
      pts[i][0] = x0 + dx * t;
      pts[i][1] = 0.01f + top * sinf(t * PI * 0.55f);
      pts[i][2] = z0 + dz * t;
      rad[i] = 0.028f - 0.01f * t;
    }
    sweep((const float(*)[3])pts, rad, 9, 7, 2);
  }
  part(SCENE3D_MATERIAL_GLOW, v ? GLOW_MAGENTA : GLOW_VIOLET, NULL);
  crystal(0.55f, 0.0f, 0.38f, 0.16f, 0.035f, 0.15f, -0.1f, 5, 0.2f, 0, 0);
  crystal(0.62f, 0.0f, 0.42f, 0.09f, 0.03f, 0.5f, 0.2f, 4, 0.6f, 0, 0);
  crystal(0.40f, 0.0f, 0.60f, 0.07f, 0.025f, -0.4f, 0.3f, 4, 0.1f, 0, 0);
}

/* Shards and crystal bits strewn over x0..x1, z0..z1, lying on the ground. */
static void strew(int count, float x0, float x1, float z0, float z1, int seed, float big) {
  for (int k = 0; k < count; k++) {
    float x = mixf(x0, x1, hashf(k, seed, 41)), z = mixf(z0, z1, hashf(k, seed, 42));
    float r = hashf(k, seed, 43);
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, r < 0.45f ? "ruin_light_15" : r < 0.8f ? "wall_dark_10" : "stone");
    shard(x, 0.004f + 0.01f * hashf(k, seed, 44), z, big * (0.05f + 0.05f * hashf(k, seed, 45)),
          big * (0.03f + 0.03f * hashf(k, seed, 46)), hashf(k, seed, 47) * PI, 0.1f + 0.4f * hashf(k, seed, 48), k);
  }
}

/* spill_strip: broken shell and crystal spilled past a wreck's open side,
 * drawn squeezed into its strip. */
static void pieceSpill(int v) {
  strew(16, 0.06f, 0.94f, 0.05f, 0.95f, 60 + v, 1.0f);
  part(SCENE3D_MATERIAL_GLOW, GLOW_VIOLET, NULL);
  crystal(0.3f + 0.4f * v, 0.0f, 0.5f, 0.05f, 0.014f, 0.3f, 0.1f, 4, 0.2f, 0, 0);
}

/* rubble_heap: a low mound of shell fragments with crystal grown through. */
static void pieceRubbleHeap(int v) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_30");
  uint32_t first = M->vertCount;
  dome(0.5f, -0.04f, 0.5f, 0.40f, 0.11f, 9, 3);
  for (uint32_t i = first; i < M->vertCount; i++) {
    float *p = M->verts[i].pos;
    p[1] += 0.02f * (hashf((int)(p[0] * 97), (int)(p[2] * 89), 3 + v) - 0.5f);
  }
  strew(14, 0.14f, 0.86f, 0.14f, 0.86f, 80 + v, 1.3f);
  part(SCENE3D_MATERIAL_GLOW, v == 1 ? GLOW_MAGENTA : GLOW_VIOLET, NULL);
  crystal(0.45f, 0.0f, 0.48f, 0.08f, 0.02f, 0.3f, -0.2f, 4, 0.2f, 0, 0);
  crystal(0.62f, 0.0f, 0.58f, 0.06f, 0.018f, -0.2f, 0.3f, 4, 0.5f, 0, 0);
}

/* rubble_wall: a duct's remains in the line of a wall running east to west:
 * a low mound with a length of its shell and a rib lying in it. */
static void pieceRubbleWall(int v) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "ruin_dark_30");
  uint32_t first = M->vertCount;
  Ell e = {{0.5f, -0.03f, 0.5f}, {0.56f, 0.20f, 0.40f}, 0, PI / 2, -PI, PI, 1, 0, NULL};
  ell(e, 10, 3);
  for (uint32_t i = first; i < M->vertCount; i++) {
    float *p = M->verts[i].pos;
    p[0] = clampf(p[0], -0.04f, 1.04f);
  }
  strew(16, 0.0f, 1.0f, 0.15f, 0.85f, 90 + v, 1.4f);
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "wall_light_06");
  {
    first = M->vertCount;
    Ell s = {{0, 0, 0}, {0.16f, 0.10f, 0.22f}, 0.2f, 1.2f, -1.2f, 1.2f, 1, 0, NULL};
    ell(s, 6, 3);
    float R[9], piv[3] = {0, 0, 0};
    rotAxis(R, 0.2f, 1, 0.1f, 0.6f + v);
    xform(first, R, piv, 0.36f, 0.10f, 0.50f);
  }
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, "stone_dark_08");
  {
    float pts[7][3], rad[7];
    for (int i = 0; i < 7; i++) {
      float t = (float)i / 6;
      pts[i][0] = 0.56f + 0.30f * t;
      pts[i][1] = 0.10f + 0.10f * sinf(t * PI);
      pts[i][2] = 0.36f + 0.22f * t;
      rad[i] = 0.022f;
    }
    sweep((const float(*)[3])pts, rad, 7, 6, 3);
  }
  part(SCENE3D_MATERIAL_GLOW, GLOW_VIOLET, NULL);
  crystal(0.78f, 0.05f, 0.42f, 0.09f, 0.022f, 0.2f, -0.3f, 4, 0.2f, 0, 0);
}

/* ------------------------------------------------------------------ */
/* The buildings in 2D                                                 */
/* ------------------------------------------------------------------ */

/* The 2D sprites draw the same pieces from straight above, put together as
 * the 3D view puts them together for a square with those neighbours, the
 * parts coloured by their class from the skin's [Scene3d] colours (the
 * 3D view's lots vary them; the 2D view has one of each). A square in no
 * block of two by two that joins on to another is drawn as a duct; one on
 * its own, a house (the 3D view makes lines shorter than WallRun houses
 * too, which the 2D view, seeing only the eight neighbours, cannot tell). */
static Rgb hiveClass2d(int cls) {
  switch (cls) {
    case SCENE3D_PIECE_CLASS_WALL: return cWall;
    case SCENE3D_PIECE_CLASS_STONE: return cWallTop;
    case SCENE3D_PIECE_CLASS_ROOF: return cRoof;
    case SCENE3D_PIECE_CLASS_GLASS: return rgb(0x1a / 255.0f, 0x5a / 255.0f, 0x6a / 255.0f);
    case SCENE3D_PIECE_CLASS_DOOR: return rgb(0x3a / 255.0f, 0x5a / 255.0f, 0x9a / 255.0f);
    case SCENE3D_PIECE_CLASS_FOOT: return cWallFoot;
    case SCENE3D_PIECE_CLASS_RUIN: return cHalfWall;
    default: return cWall;
  }
}

/* Builds piece fn's variant v, turned as the game turns it, into dst, its
 * parts coloured and left out as `choices` say. */
static void hive2dPiece(Scene3dMesh *dst, PieceFn fn, int v, int turn, uint32_t choices) {
  Scene3dMesh m, *was = M;
  scene3dMeshInit(&m);
  M = &m;
  TEX = 0;
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
  col(255, 255, 255);
  wordsReset();
  gVWOn = 1;
  fn(v);
  gVWOn = 0;
  uint32_t *map = malloc(sizeof(uint32_t) * (m.vertCount ? m.vertCount : 1));
  for (uint32_t i = 0; i < m.vertCount; i++) {
    Scene3dVertex vv = m.verts[i];
    int w = gVW[i], cls = -1;
    Scene3dPiecePart pp;
    memset(&pp, 0, sizeof pp);
    float shade = 0;
    int kind = 0;
    if (w >= 0) {
      char name[160];
      snprintf(name, sizeof name, "%s", gWords[w]);
      scene3dPiecePartWords(name, &pp);
      size_t len = strcspn(name, "_");
      cls = len ? scene3dPieceClassOfWord(name, len) : -1;
      if (cls == SCENE3D_PIECE_CLASS_TEAM) cls = SCENE3D_PIECE_CLASS_WALL;
      const char *rest = name + len;
      if (strncmp(rest, "_light_", 7) == 0) { kind = 1; shade = atoi(rest + 7) / 100.0f; }
      if (strncmp(rest, "_dark_", 6) == 0) { kind = 2; shade = atoi(rest + 6) / 100.0f; }
    }
    if (!scene3dPieceShows(pp.ifMask, pp.notMask, choices)) {
      map[i] = UINT32_MAX;
      continue;
    }
    if (cls > 0) {
      Rgb c = hiveClass2d(cls);
      if (kind == 1) c = rgbMix(c, rgb(1, 1, 1), shade);
      if (kind == 2) c = rgbMix(c, rgb(0, 0, 0), shade);
      vv.rgba[0] = (uint8_t)clampf(c.r * vv.rgba[0], 0, 255);
      vv.rgba[1] = (uint8_t)clampf(c.g * vv.rgba[1], 0, 255);
      vv.rgba[2] = (uint8_t)clampf(c.b * vv.rgba[2], 0, 255);
    }
    float x = vv.pos[0], z = vv.pos[2], nx = vv.normal[0], nz = vv.normal[2];
    switch (turn & 3) {
      case 1: vv.pos[0] = 1 - z; vv.pos[2] = x; vv.normal[0] = -nz; vv.normal[2] = nx; break;
      case 2: vv.pos[0] = 1 - x; vv.pos[2] = 1 - z; vv.normal[0] = -nx; vv.normal[2] = -nz; break;
      case 3: vv.pos[0] = z; vv.pos[2] = 1 - x; vv.normal[0] = nz; vv.normal[2] = -nx; break;
      default: break;
    }
    scene3dMeshReserve(dst, 1, 0);
    map[i] = dst->vertCount;
    dst->verts[dst->vertCount++] = vv;
  }
  for (uint32_t i = 0; i + 2 < m.indexCount; i += 3) {
    uint32_t a = map[m.indices[i]], b = map[m.indices[i + 1]], c = map[m.indices[i + 2]];
    if (a == UINT32_MAX || b == UINT32_MAX || c == UINT32_MAX) continue;
    scene3dMeshReserve(dst, 0, 3);
    dst->indices[dst->indexCount++] = a;
    dst->indices[dst->indexCount++] = b;
    dst->indices[dst->indexCount++] = c;
  }
  free(map);
  scene3dMeshFree(&m);
  wordsReset();
  M = was;
}

static void hive2dDraw(Canvas *cv, Scene3dMesh *m) {
  Place pl = {0, 0, (float)TS, 0, 0};
  raster(cv, m, NULL, pl, 0);
  scene3dMeshFree(m);
}

/* A building square with neighbours n (screencalc's order: above-left,
 * above, above-right, left, right, below-left, below, below-right). */
static void hive2dBuilding(Canvas *cv, const BYTE n[8]) {
  /* kEdges order: north, south, east, west; then NW, NE, SE, SW */
  int b[8] = {n[1] == BUILDING, n[6] == BUILDING, n[4] == BUILDING, n[3] == BUILDING,
              n[0] == BUILDING, n[2] == BUILDING, n[7] == BUILDING, n[5] == BUILDING};
  int open[8];
  for (int i = 0; i < 8; i++) open[i] = !b[i];
  int block = (b[0] && b[3] && b[4]) || (b[0] && b[2] && b[5]) || (b[1] && b[2] && b[6]) ||
              (b[1] && b[3] && b[7]);
  int joined = b[0] + b[1] + b[2] + b[3];
  Scene3dMesh m;
  scene3dMeshInit(&m);
  if (!block && joined > 0) {
    /* a duct, as pieceOfWall picks it */
    static const int kClockwise[4] = {0, 2, 1, 3};
    static const struct { PieceFn fn; unsigned sides; } kShapes[6] = {
        {pieceWallPost, 0x0u}, {pieceWallEnd, 0x4u}, {pieceWallStraight, 0xAu},
        {pieceWallCorner, 0x6u}, {pieceWallT, 0xEu}, {pieceWallCross, 0xFu}};
    unsigned have = 0;
    for (int k = 0; k < 4; k++)
      if (b[kClockwise[k]]) have |= 1u << k;
    for (int k = 0; k < 6; k++)
      for (int t = 0; t < 4; t++) {
        unsigned turned = ((kShapes[k].sides << t) | (kShapes[k].sides >> (4 - t))) & 0xFu;
        if (turned == have) {
          hive2dPiece(&m, kShapes[k].fn, 0, t, 0);
          hive2dDraw(cv, &m);
          return;
        }
      }
  }
  static const int kSideTurn2d[4] = {0, 2, 1, 3};
  for (int i = 0; i < 4; i++)
    if (open[i]) hive2dPiece(&m, pieceFacade, i % 3, kSideTurn2d[i], 0);
  static const int kCornerSide2d[4][2] = {{0, 3}, {0, 2}, {1, 2}, {1, 3}};
  for (int c = 0; c < 4; c++) {
    int a = open[kCornerSide2d[c][0]], bb = open[kCornerSide2d[c][1]];
    if (a && bb) hive2dPiece(&m, pieceCornerOuter, 0, c, 0);
    else if (!a && !bb && open[4 + c]) hive2dPiece(&m, pieceCornerInner, 0, c, 0);
  }
  hive2dPiece(&m, pieceRoofFlat, 0, 0, 0);
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) {
      int we = i == 0 ? open[3] : open[2], ns = j == 0 ? open[0] : open[1];
      int diag = i == 0 ? (j == 0 ? 4 : 7) : (j == 0 ? 5 : 6), raised;
      if (i == 1 && j == 1) raised = 0;
      else if (i == 1) raised = ns;
      else if (j == 1) raised = we;
      else raised = we || ns || open[diag];
      if (!raised) continue;
      int turn;
      if (i == 1) {
        turn = j == 0 ? 0 : 2;
        hive2dPiece(&m, pieceParapetSide, 0, turn, 0);
      } else if (j == 1) {
        turn = i == 0 ? 3 : 1;
        hive2dPiece(&m, pieceParapetSide, 0, turn, 0);
      } else {
        turn = i == 0 ? (j == 0 ? 0 : 3) : (j == 0 ? 1 : 2);
        hive2dPiece(&m, pieceParapetCorner, 0, turn, 0);
      }
    }
  hive2dDraw(cv, &m);
}

/* A half building on its own: its floor, what lies in it and its broken
 * shell along all four sides. */
static void hive2dWreck(Canvas *cv) {
  Scene3dMesh m;
  scene3dMeshInit(&m);
  hive2dPiece(&m, pieceWreckFloor, 0, 0, 0);
  hive2dPiece(&m, pieceWreckInside, 0, 0, 0);
  for (int s = 0; s < 4; s++) hive2dPiece(&m, pieceWreckWall, s & 1, s, 0);
  hive2dDraw(cv, &m);
}
