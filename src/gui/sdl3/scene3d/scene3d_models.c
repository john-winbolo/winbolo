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

#include <math.h>
#include <stddef.h>
#include <string.h>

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

/* A solid that comes to a point above and below a ring round (cx, cy, cz). */
static bool addGem(Scene3dMesh *out, float cx, float cy, float cz, float r,
                   float tall, int sides, float turn, const uint8_t rgba[4]) {
  return scene3dMeshAddFrustum(out, cx, cz, cy - tall, cy, 0.0f, r, sides, turn,
                               rgba, 0) &&
         scene3dMeshAddFrustum(out, cx, cz, cy, cy + tall, r, 0.0f, sides, turn,
                               rgba, 0);
}

/* The tank, lifted by baseY so the same parts stand on a boat's deck. */
static bool tankAt(Scene3dMesh *out, const uint8_t team[4], float baseY) {
  static const float track[8][2] = {
    { -0.40f, 0.06f }, { -0.35f, 0.00f }, { 0.35f, 0.00f }, { 0.40f, 0.06f },
    { 0.40f, 0.13f },  { 0.36f, 0.18f },  { -0.36f, 0.18f }, { -0.40f, 0.13f }
  };
  static const float hull[7][2] = {
    { -0.38f, 0.15f }, { -0.32f, 0.08f }, { 0.36f, 0.08f }, { 0.38f, 0.14f },
    { 0.38f, 0.26f },  { -0.14f, 0.28f }, { -0.38f, 0.20f }
  };
  static const float turret[6][2] = {
    { -0.19f, 0.30f }, { -0.15f, 0.27f }, { 0.20f, 0.27f }, { 0.23f, 0.31f },
    { 0.19f, 0.385f }, { -0.12f, 0.385f }
  };
  float trackAt[8][2], hullAt[7][2], turretAt[6][2];
  uint8_t trackCol[4], wheelCol[4], gunCol[4], turretCol[4], guardCol[4];
  uint8_t deckCol[4], hatchCol[4], grilleCol[4];
  const float muzzle = baseY + SCENE3D_TANK_MUZZLE_HEIGHT;
  bool ok = true;
  int i, side;

  if (team == NULL) team = kGrey;
  setRgb(trackCol, 40, 40, 44);
  setRgb(wheelCol, 86, 86, 92);
  setRgb(gunCol, 66, 68, 74);
  setRgb(grilleCol, 34, 34, 38);
  lighten(turretCol, team, 0.20f);
  lighten(guardCol, team, 0.34f);
  darken(deckCol, team, 0.16f);
  lighten(hatchCol, team, 0.55f);
  for (i = 0; i < 8; i++) {
    trackAt[i][0] = track[i][0];
    trackAt[i][1] = track[i][1] + baseY;
  }
  for (i = 0; i < 7; i++) {
    hullAt[i][0] = hull[i][0];
    hullAt[i][1] = hull[i][1] + baseY;
  }
  for (i = 0; i < 6; i++) {
    turretAt[i][0] = turret[i][0];
    turretAt[i][1] = turret[i][1] + baseY;
  }

  for (side = -1; side <= 1 && ok; side += 2) {
    float inner = (float)side * 0.17f, outer = (float)side * 0.31f;
    float x0 = inner < outer ? inner : outer, x1 = inner < outer ? outer : inner;
    /* The track, three wheels showing through its side, and a guard over it
       in a pale shade of the team colour, which is what marks the tank out
       from above. */
    ok = addProfileX(out, (const float (*)[2])trackAt, 8, x0, x1, trackCol);
    for (i = -1; i <= 1 && ok; i++) {
      float z = (float)i * 0.24f;
      float w0 = (float)side * 0.300f, w1 = (float)side * 0.316f;
      ok = addBox(out, w0 < w1 ? w0 : w1, baseY + 0.045f, z - 0.065f,
                  w0 < w1 ? w1 : w0, baseY + 0.135f, z + 0.065f, wheelCol);
    }
    ok = ok && addBox(out, x0, baseY + 0.18f, -0.39f, x1, baseY + 0.205f,
                      0.39f, guardCol);
  }
  ok = ok && addProfileX(out, (const float (*)[2])hullAt, 7, -0.19f, 0.19f,
                         team);
  /* The engine deck behind the turret, with a grille. */
  ok = ok && addBox(out, -0.16f, baseY + 0.26f, 0.22f, 0.16f, baseY + 0.295f,
                    0.37f, deckCol);
  ok = ok && addBox(out, -0.11f, baseY + 0.295f, 0.25f, 0.11f, baseY + 0.305f,
                    0.34f, grilleCol);
  ok = ok && addProfileX(out, (const float (*)[2])turretAt, 6, -0.15f, 0.15f,
                         turretCol);
  ok = ok && scene3dMeshAddFrustum(out, 0.045f, 0.06f, baseY + 0.385f,
                                   baseY + SCENE3D_TANK_HEIGHT, 0.065f, 0.055f,
                                   6, 0.0f, hatchCol, SCENE3D_CAP_END);
  /* The gun: a mantlet on the turret's face, the barrel and a thicker
     muzzle. */
  ok = ok && addBox(out, -0.06f, muzzle - 0.045f, -0.215f, 0.06f,
                    muzzle + 0.04f, -0.15f, gunCol);
  ok = ok && addBox(out, -0.022f, muzzle - 0.022f, -0.50f, 0.022f,
                    muzzle + 0.022f, -0.215f, gunCol);
  ok = ok && addBox(out, -0.032f, muzzle - 0.032f, -0.56f, 0.032f,
                    muzzle + 0.032f, -0.49f, gunCol);
  return ok;
}

bool scene3dModelTank(Scene3dMesh *out, const uint8_t team[4]) {
  return tankAt(out, team, 0.0f);
}

bool scene3dModelBoat(Scene3dMesh *out) {
  static const float hull[7][2] = {
    { 0.00f, -0.52f }, { -0.29f, -0.24f }, { -0.34f, 0.30f }, { -0.25f, 0.48f },
    { 0.25f, 0.48f },  { 0.34f, 0.30f },   { 0.29f, -0.24f }
  };
  float deck[7][2];
  uint8_t hullCol[4], deckCol[4], rimCol[4], benchCol[4];
  bool ok;
  int i;

  setRgb(hullCol, 112, 72, 42);
  setRgb(deckCol, 176, 136, 84);
  setRgb(rimCol, 140, 94, 54);
  setRgb(benchCol, 126, 84, 50);
  for (i = 0; i < 7; i++) {
    deck[i][0] = hull[i][0] * 0.86f;
    deck[i][1] = hull[i][1] * 0.88f;
  }
  ok = addOutlineY(out, hull, 7, -0.06f, 0.09f, hullCol) &&
       addOutlineY(out, (const float (*)[2])deck, 7, 0.09f,
                   SCENE3D_BOAT_DECK_HEIGHT, deckCol);
  /* A gunwale: one low plank standing along each edge of the hull. */
  for (i = 0; i < 7 && ok; i++) {
    int j = (i + 1) % 7;
    float plank[4][2];
    plank[0][0] = hull[i][0];
    plank[0][1] = hull[i][1];
    plank[1][0] = hull[j][0];
    plank[1][1] = hull[j][1];
    plank[2][0] = deck[j][0];
    plank[2][1] = deck[j][1];
    plank[3][0] = deck[i][0];
    plank[3][1] = deck[i][1];
    ok = addOutlineY(out, (const float (*)[2])plank, 4, 0.09f, 0.165f, rimCol);
  }
  /* A bench across the stern. */
  ok = ok && addBox(out, -0.27f, SCENE3D_BOAT_DECK_HEIGHT, 0.36f, 0.27f, 0.15f,
                    0.42f, benchCol);
  return ok;
}

bool scene3dModelTankOnBoat(Scene3dMesh *out, const uint8_t team[4]) {
  return scene3dModelBoat(out) && tankAt(out, team, SCENE3D_BOAT_DECK_HEIGHT);
}

bool scene3dModelBuilder(Scene3dMesh *out, const uint8_t team[4],
                         bool parachute) {
  uint8_t legCol[4], skinCol[4], armCol[4], canopyCol[4], cordCol[4];
  uint8_t hatCol[4], packCol[4], bootCol[4];
  bool ok = true;
  int i;

  if (team == NULL) team = kGrey;
  setRgb(legCol, 58, 62, 84);
  setRgb(bootCol, 40, 36, 34);
  setRgb(skinCol, 226, 190, 150);
  setRgb(hatCol, 236, 196, 52);
  setRgb(packCol, 112, 92, 62);
  darken(armCol, team, 0.25f);

  for (i = -1; i <= 1 && ok; i += 2) {
    float x0 = i < 0 ? -0.058f : 0.008f;
    ok = addBox(out, x0, 0.00f, -0.034f, x0 + 0.05f, 0.03f, 0.026f, bootCol) &&
         addBox(out, x0, 0.03f, -0.024f, x0 + 0.05f, 0.12f, 0.024f, legCol);
  }
  ok = ok && addBox(out, -0.064f, 0.12f, -0.036f, 0.064f, 0.235f, 0.036f, team);
  ok = ok && addBox(out, -0.045f, 0.13f, 0.036f, 0.045f, 0.22f, 0.07f, packCol);
  ok = ok && addBox(out, -0.092f, 0.13f, -0.024f, -0.064f, 0.23f, 0.024f,
                    armCol);
  ok = ok && addBox(out, 0.064f, 0.13f, -0.024f, 0.092f, 0.23f, 0.024f,
                    armCol);
  ok = ok && addBox(out, -0.036f, 0.235f, -0.036f, 0.036f, 0.295f, 0.036f,
                    skinCol);
  /* A hard hat, so the man can be picked out from above. */
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.285f, 0.30f, 0.068f,
                                   0.066f, 6, 0.0f, hatCol, SCENE3D_CAP_BOTH);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.30f, 0.335f, 0.05f,
                                   0.03f, 6, 0.0f, hatCol, SCENE3D_CAP_END);

  if (parachute) {
    static const float kCord[4][2] = {
      { -0.19f, -0.19f }, { 0.19f, -0.19f }, { 0.19f, 0.19f }, { -0.19f, 0.19f }
    };
    uint8_t stripeCol[4];
    setRgb(canopyCol, 244, 242, 232);
    setRgb(stripeCol, 226, 92, 50);
    setRgb(cordCol, 84, 80, 76);
    for (i = 0; i < 4 && ok; i++) {
      ok = addBox(out, kCord[i][0] - 0.005f, 0.24f, kCord[i][1] - 0.005f,
                  kCord[i][0] + 0.005f, 0.63f, kCord[i][1] + 0.005f, cordCol);
    }
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.60f, 0.67f, 0.31f,
                                     0.29f, 8, PI_F / 8.0f, stripeCol,
                                     SCENE3D_CAP_START);
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.67f, 0.76f, 0.29f,
                                     0.19f, 8, PI_F / 8.0f, canopyCol, 0);
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.76f, 0.81f, 0.19f,
                                     0.06f, 8, PI_F / 8.0f, stripeCol,
                                     SCENE3D_CAP_END);
  }
  return ok;
}

bool scene3dModelPill(Scene3dMesh *out, const uint8_t colour[4], int damage) {
  /* How much of its height each of the eight wall pieces loses by the time
     the pillbox is dead. Uneven on purpose: that is the broken look. */
  static const float kLoss[8] = { 0.78f, 0.36f, 0.90f, 0.52f,
                                  0.82f, 0.30f, 0.66f, 0.46f };
  static const uint8_t concrete[4] = { 162, 160, 152, 255 };
  static const uint8_t slit[4] = { 30, 30, 34, 255 };
  const float radius = 0.37f;
  uint8_t wallCol[4], skirtCol[4], capCol[4], scorchCol[4];
  float cornerX[9], cornerZ[9];
  float hurt, capTop;
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  if (damage < 0) damage = 0;
  if (damage > SCENE3D_PILL_DAMAGE_MAX) damage = SCENE3D_PILL_DAMAGE_MAX;
  hurt = (float)damage / (float)SCENE3D_PILL_DAMAGE_MAX;
  /* Damage scorches the concrete. The owner's colour is on a wide footing
     and on a cap, both of which last as long as the pillbox does, so whose
     it is can be read from straight above at any damage. */
  setRgb(scorchCol, 92, 86, 80);
  mixRgb(wallCol, concrete, scorchCol, hurt * 0.55f);
  wallCol[3] = 255;
  darken(skirtCol, colour, 0.06f);
  lighten(capCol, colour, 0.14f);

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

  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.08f, 0.50f, 0.46f,
                                   8, PI_F / 8.0f, skirtCol, SCENE3D_CAP_END);
  for (i = 0; i < 8 && ok; i++) {
    float wedge[3][2];
    float top = SCENE3D_PILL_HEIGHT * (1.0f - hurt * kLoss[i]);
    uint8_t col[4];
    /* Alternate pieces a shade apart so the breaks read from a distance. */
    if (i & 1) {
      darken(col, wallCol, 0.10f * hurt + 0.04f);
    } else {
      memcpy(col, wallCol, 4);
    }
    wedge[0][0] = 0.0f;
    wedge[0][1] = 0.0f;
    wedge[1][0] = cornerX[i + 1];
    wedge[1][1] = cornerZ[i + 1];
    wedge[2][0] = cornerX[i];
    wedge[2][1] = cornerZ[i];
    ok = addOutlineY(out, (const float (*)[2])wedge, 3, 0.0f, top, col);
  }
  /* A firing slit in each compass face while the wall there still stands
     above it. The faces are pieces 1, 3, 5 and 7's outer sides. */
  for (i = 0; i < 4 && ok; i++) {
    static const int kPiece[4] = { 7, 1, 3, 5 }; /* east, south, west, north */
    static const float kOut[4][2] = {
      { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f }
    };
    float top = SCENE3D_PILL_HEIGHT * (1.0f - hurt * kLoss[kPiece[i]]);
    float reach = radius * 0.92388f;
    float cx = kOut[i][0] * reach, cz = kOut[i][1] * reach;
    float hx = kOut[i][0] != 0.0f ? 0.012f : 0.10f;
    float hz = kOut[i][1] != 0.0f ? 0.012f : 0.10f;
    if (top < 0.36f) continue;
    ok = addBox(out, cx - hx, 0.25f, cz - hz, cx + hx, 0.32f, cz + hz, slit);
  }
  capTop = (SCENE3D_PILL_HEIGHT + 0.10f) * (1.0f - 0.78f * hurt);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, capTop * 0.35f, capTop,
                                   0.24f - 0.07f * hurt, 0.19f - 0.07f * hurt,
                                   8, PI_F / 8.0f, capCol, SCENE3D_CAP_BOTH);
  return ok;
}

bool scene3dModelBase(Scene3dMesh *out, const uint8_t colour[4]) {
  static const float kPost[4][2] = {
    { -0.41f, -0.41f }, { 0.41f, -0.41f }, { -0.41f, 0.41f }, { 0.41f, 0.41f }
  };
  uint8_t rimCol[4], postCol[4], padCol[4], markCol[4], poleCol[4];
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  setRgb(rimCol, 104, 104, 112);
  setRgb(postCol, 84, 84, 92);
  setRgb(poleCol, 222, 222, 214);
  darken(padCol, colour, 0.10f);
  lighten(markCol, colour, 0.62f);

  /* A kerb round the square, low enough to drive over. */
  ok = ok && addBox(out, -0.48f, 0.0f, -0.48f, 0.48f, 0.05f, -0.42f, rimCol);
  ok = ok && addBox(out, -0.48f, 0.0f, 0.42f, 0.48f, 0.05f, 0.48f, rimCol);
  ok = ok && addBox(out, -0.48f, 0.0f, -0.42f, -0.42f, 0.05f, 0.42f, rimCol);
  ok = ok && addBox(out, 0.42f, 0.0f, -0.42f, 0.48f, 0.05f, 0.42f, rimCol);
  /* A corner post with a block of the owner's colour on it. */
  for (i = 0; i < 4 && ok; i++) {
    float x = kPost[i][0], z = kPost[i][1];
    ok = addBox(out, x - 0.055f, 0.05f, z - 0.055f, x + 0.055f, 0.20f,
                z + 0.055f, postCol) &&
         addBox(out, x - 0.08f, 0.20f, z - 0.08f, x + 0.08f, 0.28f, z + 0.08f,
                colour);
  }
  /* The pad: a wide disc in the owner's colour with a pale middle, which is
     what a base looks like from straight above. */
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.025f, 0.33f, 0.31f,
                                   12, 0.0f, padCol, SCENE3D_CAP_END);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.025f, 0.04f, 0.17f,
                                   0.16f, 12, 0.0f, markCol, SCENE3D_CAP_END);
  /* A flag on the north west post. */
  ok = ok && addBox(out, -0.42f, 0.28f, -0.42f, -0.40f, 0.78f, -0.40f, poleCol);
  ok = ok && addBox(out, -0.40f, 0.62f, -0.415f, -0.18f, 0.77f, -0.405f,
                    colour);
  return ok;
}

bool scene3dModelTree(Scene3dMesh *out, unsigned variant) {
  static const uint8_t kLeaf[SCENE3D_TREE_VARIANTS][4] = {
    { 66, 138, 60, 255 },
    { 44, 110, 68, 255 },
    { 92, 146, 56, 255 },
    { 56, 124, 52, 255 }
  };
  uint8_t trunkCol[4], lowCol[4], highCol[4];
  const uint8_t *leaf;
  bool ok;

  variant %= SCENE3D_TREE_VARIANTS;
  leaf = kLeaf[variant];
  setRgb(trunkCol, 104, 74, 46);
  darken(lowCol, leaf, 0.18f);
  lighten(highCol, leaf, 0.14f);

  /* Small enough that a tank among them still shows from behind, with the
     crown starting about where its turret roof is. A forest is thousands of
     these, so each is two or three rings of five or six faces and a square
     trunk with no ends, which the ground and the crown hide. A crown has no
     underside: the camera is never under one. */
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.40f, 0.045f, 0.03f, 4,
                             0.0f, trunkCol, 0);
  switch (variant) {
    case 0: /* a round crown */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.34f, 0.50f, 0.12f,
                                       0.25f, 5, 0.3f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.50f, 0.74f, 0.25f,
                                       0.08f, 5, 0.3f, leaf, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.74f, 0.75f, 0.08f,
                                       0.0f, 5, 0.3f, highCol, 0);
      break;
    case 1: /* a fir: two skirts */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.32f, 0.60f, 0.25f,
                                       0.07f, 5, 0.0f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.50f, 0.82f, 0.17f,
                                       0.0f, 5, 0.5f, leaf, 0);
      break;
    case 2: /* a wide low crown, flat on top */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.34f, 0.46f, 0.15f,
                                       0.28f, 6, 0.2f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.46f, 0.64f, 0.28f,
                                       0.13f, 6, 0.2f, leaf, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.64f, 0.65f, 0.13f,
                                       0.0f, 6, 0.2f, highCol, 0);
      break;
    default: /* a tall narrow crown */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.33f, 0.48f, 0.10f,
                                       0.19f, 5, 0.9f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.48f, 0.84f, 0.19f,
                                       0.0f, 5, 0.9f, leaf, 0);
      break;
  }
  return ok;
}

bool scene3dModelMine(Scene3dMesh *out) {
  static const float kProng[4][2] = {
    { 0.10f, 0.0f }, { -0.10f, 0.0f }, { 0.0f, 0.10f }, { 0.0f, -0.10f }
  };
  uint8_t bodyCol[4], rimCol[4], buttonCol[4], prongCol[4];
  bool ok;
  int i;

  setRgb(bodyCol, 54, 54, 58);
  setRgb(rimCol, 96, 96, 100);
  setRgb(buttonCol, 222, 48, 36);
  setRgb(prongCol, 190, 190, 184);
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.03f, 0.17f, 0.16f, 8,
                             0.0f, rimCol, SCENE3D_CAP_END) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.03f, 0.065f, 0.13f, 0.10f, 8,
                             0.0f, bodyCol, SCENE3D_CAP_END) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.065f, 0.095f, 0.05f, 0.035f,
                             6, 0.0f, buttonCol, SCENE3D_CAP_END);
  for (i = 0; i < 4 && ok; i++) {
    ok = addBox(out, kProng[i][0] - 0.012f, 0.045f, kProng[i][1] - 0.012f,
                kProng[i][0] + 0.012f, 0.085f, kProng[i][1] + 0.012f,
                prongCol);
  }
  return ok;
}

/* A four-sided spike from a square of half-width `half` round `from` to a
 * point at `tip`. The square lies across the x axis when the spike runs
 * along z, and otherwise across whichever way is level. */
static bool addSpike(Scene3dMesh *out, const float from[3], const float tip[3],
                     float half, const uint8_t rgba[4]) {
  float dir[3], side[3], up[3], ring[4][3], len;
  bool ok = true;
  int i, k;

  for (k = 0; k < 3; k++) dir[k] = tip[k] - from[k];
  len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
  if (len < 1e-6f) return true;
  for (k = 0; k < 3; k++) dir[k] /= len;
  /* A direction square to the spike: level unless the spike is upright. */
  if (fabsf(dir[1]) > 0.9f) {
    side[0] = 1.0f;
    side[1] = 0.0f;
    side[2] = 0.0f;
  } else {
    float flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
    side[0] = dir[2] / flat;
    side[1] = 0.0f;
    side[2] = -dir[0] / flat;
  }
  up[0] = dir[1] * side[2] - dir[2] * side[1];
  up[1] = dir[2] * side[0] - dir[0] * side[2];
  up[2] = dir[0] * side[1] - dir[1] * side[0];
  for (i = 0; i < 4; i++) {
    float s = (i == 0 || i == 3) ? -half : half;
    float u = i < 2 ? half : -half;
    for (k = 0; k < 3; k++) ring[i][k] = from[k] + side[k] * s + up[k] * u;
  }
  for (i = 0; i < 4 && ok; i++) {
    ok = addTriAwayFrom(out, tip, ring[i], ring[(i + 1) % 4], from, rgba);
  }
  /* The blunt end, facing back along the spike. */
  ok = ok && addTriAwayFrom(out, ring[0], ring[1], ring[2], tip, rgba) &&
       addTriAwayFrom(out, ring[0], ring[2], ring[3], tip, rgba);
  return ok;
}

/* Gives every vertex from firstVert on the same alpha. */
static void setAlpha(Scene3dMesh *m, uint32_t firstVert, int alpha) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) m->verts[i].rgba[3] = (uint8_t)alpha;
}

/* Makes every vertex from firstVert on glow: drawn brighter than its own
 * colour whatever the light and the shadows, which the drawer turns into a
 * glow round it. */
static void setGlow(Scene3dMesh *m, uint32_t firstVert) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) {
    m->verts[i].uv[0] = SCENE3D_UV_MATERIAL;
    m->verts[i].uv[1] = SCENE3D_MATERIAL_GLOW;
  }
}

/* Makes every vertex from firstVert on unlit: drawn in its own colour
 * whatever the light and the shadows. */
static void setUnlit(Scene3dMesh *m, uint32_t firstVert) {
  scene3dMeshSetMaterial(m, firstVert, SCENE3D_MATERIAL_UNLIT);
}

bool scene3dModelShell(Scene3dMesh *out) {
  static const float kNose[3] = { 0.0f, 0.0f, -0.17f };
  static const float kShoulder[3] = { 0.0f, 0.0f, -0.07f };
  static const float kTail[3] = { 0.0f, 0.0f, 0.07f };
  static const float kTrailEnd[3] = { 0.0f, 0.0f, 1.05f };
  static const float kGlowEnd[3] = { 0.0f, 0.0f, 0.30f };
  uint8_t caseCol[4], tipCol[4], trailCol[4], glowCol[4];
  float lo[3] = { -0.035f, -0.035f, -0.07f };
  float hi[3] = { 0.035f, 0.035f, 0.07f };
  uint32_t first, i;

  setRgb(caseCol, 232, 198, 84);
  setRgb(tipCol, 80, 78, 80);
  setRgb(trailCol, 236, 232, 222);
  setRgb(glowCol, 255, 226, 150);
  /* The case and a dark nose; behind them a short bright glow and a long
     trail of smoke that thins out to nothing. */
  if (!scene3dMeshAddBox(out, lo, hi, caseCol, SCENE3D_FACE_ALL) ||
      !addSpike(out, kShoulder, kNose, 0.035f, tipCol)) {
    return false;
  }
  first = out->vertCount;
  if (!addSpike(out, kTail, kGlowEnd, 0.030f, glowCol)) return false;
  setGlow(out, first);
  first = out->vertCount;
  if (!addSpike(out, kTail, kTrailEnd, 0.045f, trailCol)) return false;
  setUnlit(out, first);
  for (i = first; i < out->vertCount; i++) {
    float along = (out->verts[i].pos[2] - kTail[2]) / (kTrailEnd[2] - kTail[2]);
    out->verts[i].rgba[3] = (uint8_t)(150.0f * (1.0f - along));
  }
  return true;
}

bool scene3dModelExplosion(Scene3dMesh *out, int stage) {
  static const uint8_t kFlash[4] = { 255, 250, 214, 255 };
  static const uint8_t kFire[4] = { 255, 164, 48, 255 };
  static const uint8_t kEmber[4] = { 206, 76, 30, 255 };
  static const uint8_t kSmoke[4] = { 150, 144, 138, 255 };
  static const uint8_t kSoot[4] = { 74, 70, 70, 255 };
  static const uint8_t kDebris[4] = { 58, 50, 44, 255 };
  static const uint8_t kRing[4] = { 255, 236, 190, 255 };
  /* Where the spikes point and where the smoke goes: spread round the
     compass and tipped up, the same every time. */
  static const float kRay[7][3] = {
    { 0.93f, 0.36f, 0.10f },   { -0.80f, 0.42f, 0.42f }, { 0.20f, 0.30f, 0.93f },
    { -0.30f, 0.34f, -0.89f }, { 0.62f, 0.60f, -0.50f }, { -0.55f, 0.70f, -0.45f },
    { 0.05f, 1.00f, 0.08f }
  };
  static const float kOrigin[3] = { 0.0f, 0.0f, 0.0f };
  /* The ground is this far under the burst's centre: where the entity
     builder puts an explosion. */
  const float ground = -0.24f;
  uint8_t fireCol[4], coreCol[4], smokeCol[4];
  float t, fire, reach, puff;
  uint32_t first;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);

  /* The fire swells until just before the middle stage and then dies; its
     spikes are longest early; the smoke starts late and keeps growing. */
  fire = t < 0.43f ? 0.13f + 0.36f * t : 0.28f * (1.0f - t) / 0.57f;
  reach = t < 0.3f ? 0.28f + 1.0f * t : 0.58f * (1.0f - t) / 0.7f;
  puff = t < 0.28f ? 0.0f : 0.12f + 0.14f * (t - 0.28f) / 0.72f;
  if (t < 0.3f) {
    mixRgb(fireCol, kFlash, kFire, t / 0.3f);
  } else {
    mixRgb(fireCol, kFire, kEmber, (t - 0.3f) / 0.7f);
  }
  lighten(coreCol, fireCol, 0.45f);
  mixRgb(smokeCol, kSmoke, kSoot, t);

  /* The fire and its spikes glow. */
  first = out->vertCount;
  if (fire > 0.02f) {
    ok = addGem(out, 0.0f, 0.0f, 0.0f, fire, fire * 0.9f, 6, 0.0f, fireCol) &&
         addGem(out, 0.0f, 0.02f, 0.0f, fire * 0.62f, fire * 1.2f, 5, 0.6f,
                coreCol);
  }
  for (i = 0; i < 7 && ok && reach > 0.06f; i++) {
    float tip[3];
    /* Alternate spikes are shorter, which keeps the outline ragged. */
    float len = reach * ((i & 1) ? 0.72f : 1.0f);
    tip[0] = kRay[i][0] * len;
    tip[1] = kRay[i][1] * len;
    tip[2] = kRay[i][2] * len;
    ok = addSpike(out, kOrigin, tip, 0.03f + fire * 0.22f,
                  (i & 1) ? fireCol : coreCol);
  }
  if (ok) setGlow(out, first);

  /* A ring of light that runs out along the ground and fades. */
  if (ok && t < 0.75f) {
    float r = 0.18f + 0.95f * t;
    first = out->vertCount;
    ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, ground + 0.02f, ground + 0.035f,
                               r, r * 0.72f, 12, 0.0f, kRing, 0);
    if (ok) {
      setUnlit(out, first);
      setAlpha(out, first, (int)(150.0f * (1.0f - t / 0.75f)));
    }
  }

  /* Bits thrown out and up, which fall back as the fire dies. */
  for (i = 0; i < 6 && ok && t > 0.05f && t < 0.9f; i++) {
    float away = 0.16f + 0.62f * t;
    float x = kRay[i][0] * away, z = kRay[i][2] * away;
    float y = (0.5f + kRay[i][1]) * 1.5f * t * (1.0f - t) - 0.06f;
    float half = 0.022f + 0.008f * (float)(i % 3);
    uint8_t col[4];
    darken(col, kDebris, 0.12f * (float)(i % 2));
    ok = addBox(out, x - half, y - half, z - half, x + half, y + half,
                z + half, col);
  }

  /* Smoke: close enough together to overlap into one cloud that lifts and
     thins as it spreads. */
  first = out->vertCount;
  for (i = 0; i < 5 && ok && puff > 0.0f; i++) {
    float out2 = 0.07f + 0.16f * t;
    uint8_t col[4];
    darken(col, smokeCol, 0.07f * (float)(i % 3));
    ok = addGem(out, kRay[i][0] * out2, 0.04f + 0.24f * t + kRay[i][1] * out2,
                kRay[i][2] * out2, puff * (1.0f + 0.15f * (float)(i % 2)),
                puff * 0.8f, 6, 0.4f * (float)i, col);
  }
  if (ok) setAlpha(out, first, (int)(215.0f - 120.0f * t));
  return ok;
}

bool scene3dModelPuff(Scene3dMesh *out, const uint8_t colour[4], int stage) {
  uint8_t col[4], low[4];
  uint32_t first = out->vertCount;
  float t, r;
  bool ok;

  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_PUFF_STAGES) stage = SCENE3D_PUFF_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_PUFF_STAGES - 1);
  r = 0.09f + 0.21f * t;
  memcpy(col, colour, 4);
  darken(low, colour, 0.14f);
  /* Two lumps, one a little up and to one side of the other. */
  ok = addGem(out, 0.0f, 0.0f, 0.0f, r, r * 0.8f, 6, 0.3f, low) &&
       addGem(out, r * 0.45f, r * 0.4f, r * 0.2f, r * 0.72f, r * 0.62f, 5,
              1.1f, col);
  /* It thins as it grows, to nothing just after its last stage. */
  if (ok) setAlpha(out, first, (int)(195.0f * (1.0f - t * t * 0.80f)));
  return ok;
}

bool scene3dModelMuzzleFlash(Scene3dMesh *out, int stage) {
  static const uint8_t kHot[4] = { 255, 252, 224, 255 };
  static const uint8_t kWarm[4] = { 255, 190, 70, 255 };
  /* Forward, and four ways out to the sides. */
  static const float kRay[5][3] = {
    { 0.0f, 0.0f, -1.0f },   { 0.55f, 0.20f, -0.55f }, { -0.55f, 0.20f, -0.55f },
    { 0.0f, 0.60f, -0.45f }, { 0.0f, -0.45f, -0.50f }
  };
  static const float kOrigin[3] = { 0.0f, 0.0f, 0.0f };
  uint32_t first = out->vertCount;
  float size;
  bool ok;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) {
    stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
  }
  size = 0.46f - 0.14f * (float)stage;
  ok = addGem(out, 0.0f, 0.0f, -size * 0.18f, size * 0.20f, size * 0.20f, 5,
              0.0f, kHot);
  for (i = 0; i < 5 && ok; i++) {
    float len = size * (i == 0 ? 1.0f : 0.55f);
    float tip[3];
    tip[0] = kRay[i][0] * len;
    tip[1] = kRay[i][1] * len;
    tip[2] = kRay[i][2] * len;
    ok = addSpike(out, kOrigin, tip, size * 0.12f, i == 0 ? kHot : kWarm);
  }
  if (ok) {
    setGlow(out, first);
    setAlpha(out, first, 235 - 55 * stage);
  }
  return ok;
}

bool scene3dModelSplash(Scene3dMesh *out, int stage) {
  static const uint8_t kSpray[4] = { 238, 246, 252, 255 };
  static const uint8_t kFoam[4] = { 214, 232, 244, 255 };
  static const float kDrop[6][2] = {
    { 0.95f, 0.20f }, { -0.70f, 0.60f }, { 0.25f, 0.95f },
    { -0.40f, -0.90f }, { 0.70f, -0.65f }, { -0.95f, -0.15f }
  };
  uint32_t first = out->vertCount;
  float t, tall, wide, ring;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);

  /* A column of spray that jumps up and falls back, drops thrown out round
     it, and a ring that spreads over the water. y = 0 is the surface. */
  tall = 0.75f * sinf(PI_F * (0.12f + 0.88f * t));
  wide = 0.10f + 0.14f * t;
  if (tall > 0.05f) {
    ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, tall * 0.6f, wide,
                               wide * 0.75f, 7, 0.0f, kSpray, 0) &&
         scene3dMeshAddFrustum(out, 0.0f, 0.0f, tall * 0.6f, tall, wide * 0.75f,
                               0.0f, 7, 0.0f, kSpray, 0);
  }
  for (i = 0; i < 6 && ok && t < 0.9f; i++) {
    float away = 0.10f + 0.50f * t;
    float y = 0.05f + 2.0f * t * (1.0f - t) * (0.5f + 0.1f * (float)(i % 3));
    ok = addGem(out, kDrop[i][0] * away, y, kDrop[i][1] * away, 0.03f, 0.04f, 4,
                0.0f, kSpray);
  }
  if (ok) setAlpha(out, first, (int)(225.0f - 110.0f * t));
  first = out->vertCount;
  ring = 0.15f + 0.55f * t;
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.005f, 0.02f, ring,
                                   ring * 0.78f, 12, 0.0f, kFoam, 0);
  if (ok) setAlpha(out, first, (int)(190.0f * (1.0f - t)));
  return ok;
}

int scene3dModelTankLeanParam(float pitch, float roll) {
  const int half = SCENE3D_TANK_LEAN_LEVELS / 2;
  int p = (int)floorf(pitch / SCENE3D_TANK_LEAN_STEP + 0.5f);
  int r = (int)floorf(roll / SCENE3D_TANK_LEAN_STEP + 0.5f);
  if (p < -half) p = -half;
  if (p > half) p = half;
  if (r < -half) r = -half;
  if (r > half) r = half;
  if (p == 0 && r == 0) return 0;
  return (p + half) * SCENE3D_TANK_LEAN_LEVELS + (r + half) + 1;
}

void scene3dModelTankLeanOfParam(int param, float *pitch, float *roll) {
  const int half = SCENE3D_TANK_LEAN_LEVELS / 2;
  int p = 0, r = 0;
  if (param > 0 &&
      param <= SCENE3D_TANK_LEAN_LEVELS * SCENE3D_TANK_LEAN_LEVELS) {
    p = (param - 1) / SCENE3D_TANK_LEAN_LEVELS - half;
    r = (param - 1) % SCENE3D_TANK_LEAN_LEVELS - half;
  }
  if (pitch != NULL) *pitch = (float)p * SCENE3D_TANK_LEAN_STEP;
  if (roll != NULL) *roll = (float)r * SCENE3D_TANK_LEAN_STEP;
}

void scene3dModelLeanMatrix(float out[16], float pitch, float roll) {
  float cp = cosf(pitch), sp = sinf(pitch);
  float cr = cosf(-roll), sr = sinf(-roll);
  /* Nose up about the x axis, times right side down about the z axis. */
  memset(out, 0, 16 * sizeof(float));
  out[0] = cr;
  out[1] = cp * sr;
  out[2] = sp * sr;
  out[4] = -sr;
  out[5] = cp * cr;
  out[6] = sp * cr;
  out[9] = -sp;
  out[10] = cp;
  out[15] = 1.0f;
}

bool scene3dModelTankLeaning(Scene3dMesh *out, const uint8_t team[4],
                             float pitch, float roll) {
  Scene3dMesh level;
  float m[16];
  bool ok;

  if (pitch == 0.0f && roll == 0.0f) return scene3dModelTank(out, team);
  scene3dMeshInit(&level);
  scene3dModelLeanMatrix(m, pitch, roll);
  ok = scene3dModelTank(&level, team) &&
       scene3dMeshAppend(out, &level, m, NULL);
  scene3dMeshFree(&level);
  return ok;
}

bool scene3dModelBuild(Scene3dMesh *out, Scene3dModelKind kind, int param,
                       const uint8_t colour[4]) {
  switch (kind) {
    case SCENE3D_MODEL_TANK: {
      float pitch, roll;
      scene3dModelTankLeanOfParam(param, &pitch, &roll);
      return scene3dModelTankLeaning(out, colour, pitch, roll);
    }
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
    case SCENE3D_MODEL_PUFF:
      return scene3dModelPuff(out, colour, param);
    case SCENE3D_MODEL_MUZZLE_FLASH:
      return scene3dModelMuzzleFlash(out, param);
    case SCENE3D_MODEL_SPLASH:
      return scene3dModelSplash(out, param);
    default:
      return false;
  }
}
