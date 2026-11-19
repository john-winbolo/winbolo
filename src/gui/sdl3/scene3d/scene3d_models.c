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
 *Name:          Scene3D Models
 *Filename:      scene3d_models.c
 *Purpose:
 *  Low-poly models of the things on the map, made in code.
 *  See scene3d_models.h.
 *********************************************************/

#include "scene3d_models.h"

#include <stddef.h>

#include "scene3d_mesh.h"

#define PI_F 3.14159265359f

static const uint8_t kGrey[4] = { 128, 128, 128, 255 };

static void setRgb(uint8_t out[4], int r, int g, int b) {
  out[0] = (uint8_t)r;
  out[1] = (uint8_t)g;
  out[2] = (uint8_t)b;
  out[3] = 255;
}

/* a moved a fraction t of the way to b. */
static void mixRgb(uint8_t out[4], const uint8_t a[4], const uint8_t b[4],
                   float t) {
  int c;
  for (c = 0; c < 3; c++) {
    out[c] = (uint8_t)((float)a[c] + ((float)b[c] - (float)a[c]) * t + 0.5f);
  }
  out[3] = 255;
}

static void lighten(uint8_t out[4], const uint8_t in[4], float t) {
  static const uint8_t white[4] = { 255, 255, 255, 255 };
  mixRgb(out, in, white, t);
}

static void darken(uint8_t out[4], const uint8_t in[4], float t) {
  static const uint8_t black[4] = { 0, 0, 0, 255 };
  mixRgb(out, in, black, t);
}

static bool addBox(Scene3dMesh *out, float x0, float y0, float z0, float x1,
                   float y1, float z1, const uint8_t rgba[4]) {
  float lo[3], hi[3];
  lo[0] = x0;
  lo[1] = y0;
  lo[2] = z0;
  hi[0] = x1;
  hi[1] = y1;
  hi[2] = z1;
  return scene3dMeshAddBox(out, lo, hi, rgba, SCENE3D_FACE_ALL);
}

/* A side view pushed across the model from x0 to x1. The outline is (z, y)
 * pairs, counter-clockwise as drawn with z to the right and y up, which is
 * the model seen from its west side with its front (north) on the left. */
static bool addProfileX(Scene3dMesh *out, const float (*zy)[2], int n,
                        float x0, float x1, const uint8_t rgba[4]) {
  float uv[SCENE3D_MAX_RING][2];
  int i;
  if (n > SCENE3D_MAX_RING) return false;
  /* The prism reads (y, z) pairs, which is this picture mirrored, so the
     order turns round to stay counter-clockwise. */
  for (i = 0; i < n; i++) {
    uv[i][0] = zy[n - 1 - i][1];
    uv[i][1] = zy[n - 1 - i][0];
  }
  return scene3dMeshAddPrism(out, (const float (*)[2])uv, n, SCENE3D_AXIS_X,
                             x0, x1, rgba, SCENE3D_CAP_BOTH);
}

/* A view from above pushed up from y0 to y1. The outline is (x, z) pairs,
 * counter-clockwise as drawn on the map with north up. */
static bool addOutlineY(Scene3dMesh *out, const float (*xz)[2], int n, float y0,
                     float y1, const uint8_t rgba[4]) {
  float uv[SCENE3D_MAX_RING][2];
  int i;
  if (n > SCENE3D_MAX_RING) return false;
  for (i = 0; i < n; i++) {
    uv[i][0] = xz[i][1];
    uv[i][1] = xz[i][0];
  }
  return scene3dMeshAddPrism(out, (const float (*)[2])uv, n, SCENE3D_AXIS_Y,
                             y0, y1, rgba, SCENE3D_CAP_BOTH);
}

/* A triangle wound whichever way faces it away from `inside`. */
static bool addTriAwayFrom(Scene3dMesh *out, const float p0[3],
                           const float p1[3], const float p2[3],
                           const float inside[3], const uint8_t rgba[4]) {
  float e1[3], e2[3], n[3], to[3];
  int c;
  for (c = 0; c < 3; c++) {
    e1[c] = p1[c] - p0[c];
    e2[c] = p2[c] - p0[c];
    to[c] = p0[c] - inside[c];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0.0f) {
    return scene3dMeshAddTri(out, p0, p2, p1, NULL, rgba);
  }
  return scene3dMeshAddTri(out, p0, p1, p2, NULL, rgba);
}

/* The tank, lifted by baseY so the same parts stand on a boat's deck. */
static bool tankAt(Scene3dMesh *out, const uint8_t team[4], float baseY) {
  static const float track[8][2] = {
    { -0.40f, 0.05f }, { -0.36f, 0.00f }, { 0.36f, 0.00f }, { 0.40f, 0.05f },
    { 0.40f, 0.13f },  { 0.36f, 0.17f },  { -0.36f, 0.17f }, { -0.40f, 0.13f }
  };
  static const float hull[8][2] = {
    { -0.38f, 0.13f }, { -0.30f, 0.08f }, { 0.36f, 0.08f }, { 0.38f, 0.14f },
    { 0.38f, 0.25f },  { 0.30f, 0.28f },  { -0.18f, 0.28f }, { -0.38f, 0.19f }
  };
  float trackAt[8][2], hullAt[8][2];
  uint8_t trackCol[4], barrelCol[4], turretCol[4], deckCol[4];
  bool ok = true;
  int i;

  if (team == NULL) team = kGrey;
  setRgb(trackCol, 46, 46, 50);
  setRgb(barrelCol, 72, 72, 78);
  lighten(turretCol, team, 0.22f);
  darken(deckCol, team, 0.18f);
  for (i = 0; i < 8; i++) {
    trackAt[i][0] = track[i][0];
    trackAt[i][1] = track[i][1] + baseY;
    hullAt[i][0] = hull[i][0];
    hullAt[i][1] = hull[i][1] + baseY;
  }

  ok = ok && addProfileX(out, (const float (*)[2])trackAt, 8, -0.31f, -0.18f,
                         trackCol);
  ok = ok && addProfileX(out, (const float (*)[2])trackAt, 8, 0.18f, 0.31f,
                         trackCol);
  ok = ok && addProfileX(out, (const float (*)[2])hullAt, 8, -0.20f, 0.20f,
                         team);
  /* The deck over the tracks. */
  ok = ok && addBox(out, -0.30f, baseY + 0.17f, -0.31f, 0.30f, baseY + 0.22f,
                    0.35f, deckCol);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.04f, baseY + 0.28f,
                                   baseY + SCENE3D_TANK_HEIGHT, 0.16f, 0.125f,
                                   8, PI_F / 8.0f, turretCol,
                                   SCENE3D_CAP_BOTH);
  ok = ok && addBox(out, -0.024f, baseY + SCENE3D_TANK_MUZZLE_HEIGHT - 0.024f,
                    -0.54f, 0.024f,
                    baseY + SCENE3D_TANK_MUZZLE_HEIGHT + 0.024f, -0.08f,
                    barrelCol);
  return ok;
}

bool scene3dModelTank(Scene3dMesh *out, const uint8_t team[4]) {
  return tankAt(out, team, 0.0f);
}

bool scene3dModelBoat(Scene3dMesh *out) {
  static const float hull[7][2] = {
    { 0.00f, -0.48f }, { -0.23f, -0.24f }, { -0.27f, 0.30f }, { -0.19f, 0.45f },
    { 0.19f, 0.45f },  { 0.27f, 0.30f },   { 0.23f, -0.24f }
  };
  float deck[7][2];
  uint8_t hullCol[4], deckCol[4];
  int i;

  setRgb(hullCol, 118, 78, 44);
  setRgb(deckCol, 168, 126, 76);
  for (i = 0; i < 7; i++) {
    deck[i][0] = hull[i][0] * 0.84f;
    deck[i][1] = hull[i][1] * 0.88f;
  }
  return addOutlineY(out, hull, 7, -0.05f, 0.09f, hullCol) &&
         addOutlineY(out, (const float (*)[2])deck, 7, 0.09f,
                  SCENE3D_BOAT_DECK_HEIGHT, deckCol);
}

bool scene3dModelTankOnBoat(Scene3dMesh *out, const uint8_t team[4]) {
  return scene3dModelBoat(out) && tankAt(out, team, SCENE3D_BOAT_DECK_HEIGHT);
}

bool scene3dModelBuilder(Scene3dMesh *out, const uint8_t team[4],
                         bool parachute) {
  uint8_t legCol[4], skinCol[4], armCol[4], canopyCol[4], cordCol[4];
  bool ok = true;

  if (team == NULL) team = kGrey;
  setRgb(legCol, 52, 52, 60);
  setRgb(skinCol, 226, 190, 150);
  darken(armCol, team, 0.25f);

  ok = ok && addBox(out, -0.055f, 0.00f, -0.022f, -0.008f, 0.11f, 0.022f,
                    legCol);
  ok = ok && addBox(out, 0.008f, 0.00f, -0.022f, 0.055f, 0.11f, 0.022f,
                    legCol);
  ok = ok && addBox(out, -0.06f, 0.11f, -0.035f, 0.06f, 0.23f, 0.035f, team);
  ok = ok && addBox(out, -0.085f, 0.13f, -0.022f, -0.06f, 0.22f, 0.022f,
                    armCol);
  ok = ok && addBox(out, 0.06f, 0.13f, -0.022f, 0.085f, 0.22f, 0.022f,
                    armCol);
  ok = ok && addBox(out, -0.036f, 0.23f, -0.036f, 0.036f, 0.30f, 0.036f,
                    skinCol);

  if (parachute) {
    setRgb(canopyCol, 240, 240, 232);
    setRgb(cordCol, 70, 70, 70);
    ok = ok && addBox(out, -0.078f, 0.22f, -0.006f, -0.066f, 0.62f, 0.006f,
                      cordCol);
    ok = ok && addBox(out, 0.066f, 0.22f, -0.006f, 0.078f, 0.62f, 0.006f,
                      cordCol);
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.60f, 0.66f, 0.30f,
                                     0.27f, 8, PI_F / 8.0f, team,
                                     SCENE3D_CAP_START);
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.66f, 0.80f, 0.27f,
                                     0.09f, 8, PI_F / 8.0f, canopyCol,
                                     SCENE3D_CAP_END);
  }
  return ok;
}

bool scene3dModelPill(Scene3dMesh *out, const uint8_t colour[4], int damage) {
  /* How much of its height each of the eight wall pieces loses by the time
     the pillbox is dead. Uneven on purpose: that is the broken look. */
  static const float kLoss[8] = { 0.78f, 0.36f, 0.90f, 0.52f,
                                  0.82f, 0.30f, 0.66f, 0.46f };
  static const uint8_t concrete[4] = { 152, 152, 146, 255 };
  const float radius = 0.42f;
  uint8_t wallCol[4], skirtCol[4], roofCol[4];
  float cornerX[9], cornerZ[9];
  float hurt;
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  if (damage < 0) damage = 0;
  if (damage > SCENE3D_PILL_DAMAGE_MAX) damage = SCENE3D_PILL_DAMAGE_MAX;
  hurt = (float)damage / (float)SCENE3D_PILL_DAMAGE_MAX;
  mixRgb(wallCol, concrete, colour, 0.14f);
  /* The footing carries the owner's colour, since the roof piece that also
     does is the first thing damage takes away. */
  darken(skirtCol, colour, 0.12f);
  lighten(roofCol, colour, 0.10f);

  /* Flat sides face the four compass points. Corner i + 1 is clockwise of
     corner i seen from above. */
  {
    static const float kCos[8] = { 0.92388f,  0.38268f,  -0.38268f, -0.92388f,
                                   -0.92388f, -0.38268f, 0.38268f,  0.92388f };
    static const float kSin[8] = { 0.38268f,  0.92388f,  0.92388f,  0.38268f,
                                   -0.38268f, -0.92388f, -0.92388f, -0.38268f };
    for (i = 0; i <= 8; i++) {
      cornerX[i] = kCos[i % 8] * radius;
      cornerZ[i] = kSin[i % 8] * radius;
    }
  }

  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.07f, 0.48f,
                                   radius, 8, PI_F / 8.0f, skirtCol, 0);
  for (i = 0; i < 8 && ok; i++) {
    float wedge[3][2];
    float top = SCENE3D_PILL_HEIGHT * (1.0f - hurt * kLoss[i]);
    uint8_t col[4];
    /* Alternate pieces a shade apart so the breaks read from a distance. */
    if (i & 1) {
      darken(col, wallCol, 0.07f * hurt + 0.03f);
    } else {
      col[0] = wallCol[0];
      col[1] = wallCol[1];
      col[2] = wallCol[2];
      col[3] = 255;
    }
    wedge[0][0] = 0.0f;
    wedge[0][1] = 0.0f;
    wedge[1][0] = cornerX[i + 1];
    wedge[1][1] = cornerZ[i + 1];
    wedge[2][0] = cornerX[i];
    wedge[2][1] = cornerZ[i];
    ok = addOutlineY(out, (const float (*)[2])wedge, 3, 0.0f, top, col);
  }
  if (damage < 6) {
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f,
                                     SCENE3D_PILL_HEIGHT * 0.5f,
                                     SCENE3D_PILL_HEIGHT + 0.10f, 0.22f, 0.17f,
                                     8, PI_F / 8.0f, roofCol,
                                     SCENE3D_CAP_BOTH);
  }
  return ok;
}

bool scene3dModelBase(Scene3dMesh *out, const uint8_t colour[4]) {
  static const float kPost[4][2] = {
    { -0.41f, -0.41f }, { 0.41f, -0.41f }, { -0.41f, 0.41f }, { 0.41f, 0.41f }
  };
  uint8_t rimCol[4], postCol[4], depotCol[4];
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  setRgb(rimCol, 118, 118, 124);
  setRgb(postCol, 92, 92, 98);
  darken(depotCol, colour, 0.20f);

  ok = ok && addBox(out, -0.47f, 0.0f, -0.47f, 0.47f, 0.06f, -0.41f, rimCol);
  ok = ok && addBox(out, -0.47f, 0.0f, 0.41f, 0.47f, 0.06f, 0.47f, rimCol);
  ok = ok && addBox(out, -0.47f, 0.0f, -0.41f, -0.41f, 0.06f, 0.41f, rimCol);
  ok = ok && addBox(out, 0.41f, 0.0f, -0.41f, 0.47f, 0.06f, 0.41f, rimCol);
  for (i = 0; i < 4 && ok; i++) {
    float x = kPost[i][0], z = kPost[i][1];
    ok = addBox(out, x - 0.05f, 0.06f, z - 0.05f, x + 0.05f, 0.26f, z + 0.05f,
                postCol) &&
         addBox(out, x - 0.065f, 0.26f, z - 0.065f, x + 0.065f, 0.32f,
                z + 0.065f, colour);
  }
  ok = ok && addBox(out, -0.13f, 0.0f, -0.13f, 0.13f, 0.15f, 0.13f, depotCol);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.15f, 0.27f, 0.21f, 0.0f,
                                   4, PI_F / 4.0f, colour, SCENE3D_CAP_START);
  return ok;
}

bool scene3dModelTree(Scene3dMesh *out, unsigned variant) {
  static const uint8_t kLeaf[SCENE3D_TREE_VARIANTS][4] = {
    { 42, 112, 52, 255 },
    { 52, 126, 58, 255 },
    { 36, 98, 48, 255 },
    { 64, 132, 54, 255 }
  };
  uint8_t trunkCol[4], lowCol[4];
  const uint8_t *leaf;
  bool ok;

  variant %= SCENE3D_TREE_VARIANTS;
  leaf = kLeaf[variant];
  setRgb(trunkCol, 96, 66, 40);
  darken(lowCol, leaf, 0.15f);

  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.26f, 0.055f, 0.04f, 5,
                             0.0f, trunkCol, 0);
  switch (variant) {
    case 0: /* one cone */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.20f, 0.86f, 0.29f,
                                       0.0f, 6, 0.3f, leaf, SCENE3D_CAP_START);
      break;
    case 1: /* two cones */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.18f, 0.58f, 0.31f,
                                       0.0f, 6, 0.0f, lowCol,
                                       SCENE3D_CAP_START);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.42f, 0.90f, 0.22f,
                                       0.0f, 6, 0.5f, leaf, SCENE3D_CAP_START);
      break;
    case 2: /* a blob */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.22f, 0.44f, 0.13f,
                                       0.28f, 6, 0.2f, lowCol,
                                       SCENE3D_CAP_START);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.44f, 0.64f, 0.28f,
                                       0.23f, 6, 0.2f, leaf, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.64f, 0.80f, 0.23f,
                                       0.0f, 6, 0.2f, leaf, 0);
      break;
    default: /* a tall narrow cone */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.16f, 1.02f, 0.21f,
                                       0.0f, 5, 0.9f, leaf, SCENE3D_CAP_START);
      break;
  }
  return ok;
}

bool scene3dModelMine(Scene3dMesh *out) {
  uint8_t bodyCol[4], buttonCol[4];
  setRgb(bodyCol, 58, 58, 60);
  setRgb(buttonCol, 204, 44, 34);
  return scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.05f, 0.15f, 0.11f, 8,
                               0.0f, bodyCol, SCENE3D_CAP_END) &&
         scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.05f, 0.075f, 0.04f, 0.03f,
                               6, 0.0f, buttonCol, SCENE3D_CAP_END);
}

bool scene3dModelShell(Scene3dMesh *out) {
  static const float kInside[3] = { 0.0f, 0.0f, -0.06f };
  static const float kTip[3] = { 0.0f, 0.0f, -0.14f };
  static const float kRing[4][3] = { { -0.03f, 0.03f, -0.05f },
                                     { 0.03f, 0.03f, -0.05f },
                                     { 0.03f, -0.03f, -0.05f },
                                     { -0.03f, -0.03f, -0.05f } };
  uint8_t caseCol[4], tipCol[4];
  float lo[3] = { -0.03f, -0.03f, -0.05f };
  float hi[3] = { 0.03f, 0.03f, 0.10f };
  bool ok;
  int i;

  setRgb(caseCol, 226, 196, 92);
  setRgb(tipCol, 250, 236, 170);
  /* The front face is left off: the tip covers it. */
  ok = scene3dMeshAddBox(out, lo, hi, caseCol,
                         SCENE3D_FACE_ALL & ~SCENE3D_FACE_NORTH);
  for (i = 0; i < 4 && ok; i++) {
    ok = addTriAwayFrom(out, kTip, kRing[i], kRing[(i + 1) % 4], kInside,
                        tipCol);
  }
  return ok;
}

bool scene3dModelExplosion(Scene3dMesh *out, int stage) {
  static const uint8_t kFlash[4] = { 255, 244, 180, 255 };
  static const uint8_t kFire[4] = { 250, 150, 48, 255 };
  static const uint8_t kSmoke[4] = { 92, 86, 82, 255 };
  uint8_t outer[4], inner[4];
  float t, r;
  bool ok;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);
  r = 0.14f + 0.30f * t;
  if (t < 0.4f) {
    mixRgb(outer, kFlash, kFire, t / 0.4f);
  } else {
    mixRgb(outer, kFire, kSmoke, (t - 0.4f) / 0.6f);
  }
  lighten(inner, outer, 0.35f);

  /* Two six-sided gems, one inside and turned against the other, so the
     outline is ragged from every side. */
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, -r, 0.0f, 0.0f, r, 6, 0.0f,
                             outer, 0) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, r, r, 0.0f, 6, 0.0f, outer,
                             0);
  ok = ok &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, -r * 1.25f, 0.0f, 0.0f, r * 0.62f,
                             5, 0.6f, inner, 0) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, r * 1.25f, r * 0.62f, 0.0f,
                             5, 0.6f, inner, 0);
  return ok;
}

bool scene3dModelBuild(Scene3dMesh *out, Scene3dModelKind kind, int param,
                       const uint8_t colour[4]) {
  switch (kind) {
    case SCENE3D_MODEL_TANK:
      return scene3dModelTank(out, colour);
    case SCENE3D_MODEL_TANK_BOAT:
      return scene3dModelTankOnBoat(out, colour);
    case SCENE3D_MODEL_BOAT:
      return scene3dModelBoat(out);
    case SCENE3D_MODEL_BUILDER:
      return scene3dModelBuilder(out, colour, false);
    case SCENE3D_MODEL_BUILDER_CHUTE:
      return scene3dModelBuilder(out, colour, true);
    case SCENE3D_MODEL_PILL:
      return scene3dModelPill(out, colour, param);
    case SCENE3D_MODEL_BASE:
      return scene3dModelBase(out, colour);
    case SCENE3D_MODEL_TREE:
      return scene3dModelTree(out, (unsigned)param);
    case SCENE3D_MODEL_MINE:
      return scene3dModelMine(out);
    case SCENE3D_MODEL_SHELL:
      return scene3dModelShell(out);
    case SCENE3D_MODEL_EXPLOSION:
      return scene3dModelExplosion(out, param);
    default:
      return false;
  }
}
