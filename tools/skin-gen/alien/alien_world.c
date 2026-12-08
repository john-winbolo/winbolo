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

/* alien_world.c, included by alien_skin.c: the alien world the skin gives
 * the 3D view's miniature look in place of its own:
 *
 *   build_*.glb   the buildings as pieces (alien_hive.c):
 *                 grown shells of lobed sides under domes and tube halls,
 *                 ducts for walls, and broken shells for wrecks
 *   cover_*.glb   the fifteen kinds of ground cover as alien growths
 *   tree_4..9     six more trees and their far crowns, beside the four the
 *                 skin had (tree_0..3)
 *   skin.ini      [Scene3dPalette], [Scene3dBuildings] and [Scene3dCover]
 *
 * Every piece is read back as the game reads it and held to the piece rules
 * (scene3dPieceSizeCheckOf), so a file the game would refuse is reported
 * here first.
 *
 * Piece space (scene3d_pieces.h): one square, x east and z south 0..1, its
 * north west corner at the origin, y up from the square's height. Every
 * building piece faces north: a side is the square's north side seen from
 * the north. A wall is a building one square thick and full height. */

#include <stdarg.h>

#include "scene3d_pieces.h"

static char gRoot[1024];   /* the skin folder */
static char *gWords[512];
static int gWordCount;
static int gPieceFiles, gPieceTris;

/* The part word the vertices added from here on take: its class, shades
 * and the piece's own words ("wall_light_10_if_win2"); NULL for none. */
static void word(const char *fmt, ...) {
  char w[160];
  va_list ap;
  if (fmt == NULL) {
    gWord = -1;
    return;
  }
  va_start(ap, fmt);
  vsnprintf(w, sizeof w, fmt, ap);
  va_end(ap);
  for (int i = 0; i < gWordCount; i++) {
    if (strcmp(gWords[i], w) == 0) {
      gWord = i;
      return;
    }
  }
  gWords[gWordCount] = strdup(w);
  gWord = gWordCount++;
}

static void wordsReset(void) {
  while (gWordCount > 0) free(gWords[--gWordCount]);
  gWord = -1;
}

/* A colour as 0xrrggbb. */
static void hex(unsigned c) { col((c >> 16) & 255, (c >> 8) & 255, c & 255); }

/* How bright the buildings' lights are, as a part of their full colour. The
 * game draws a glowing part about 2.8 times its colour at High and Ultra, and
 * a colour past white glows round itself; at 0.5 the brightest light, lime
 * or a lit porthole, comes to a little over white (1.4): lit windows and bands at
 * night, not glare; at 1.0 they glare. */
static const float kLamp = 0.5f;

/* What a part is drawn as and its word, in one: plain or glow, and its
 * colour (a vertex colour; white under a class). A glowing part's colour is
 * kLamp of the colour given; only the buildings use part() to glow. */
static void part(float mat, unsigned colour, const char *w) {
  MAT = mat;
  if (mat == SCENE3D_MATERIAL_GLOW) {
    float r = ((colour >> 16) & 255) * kLamp, g = ((colour >> 8) & 255) * kLamp, b = (colour & 255) * kLamp;
    col((int)(r + 0.5f), (int)(g + 0.5f), (int)(b + 0.5f));
  } else {
    hex(colour);
  }
  if (w) word("%s", w);
  else word(NULL);
}

/* ------------------------------------------------------------------ */
/* Shapes                                                              */
/* ------------------------------------------------------------------ */

/* A point on a side of the square: side 0 north, 1 east, 2 south, 3 west,
 * u along it (west to east as seen from outside, 0..1), d out from it. */
static void sidePt(int side, float u, float y, float d, float p[3]) {
  p[1] = y;
  switch (side) {
    case 0: p[0] = u;        p[2] = -d;       break;
    case 1: p[0] = 1 + d;    p[2] = u;        break;
    case 2: p[0] = 1 - u;    p[2] = 1 + d;    break;
    default: p[0] = -d;      p[2] = 1 - u;    break;
  }
}
static void sideN(int side, float n[3]) {
  static const float k[4][3] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
  memcpy(n, k[side & 3], sizeof(float) * 3);
}

/* A flat upright quad on a side, u0..u1 by y0..y1, d out, facing out. */
static void sideQuad(int side, float u0, float u1, float y0, float y1, float d) {
  float a[3], b[3], c[3], e[3], n[3];
  sidePt(side, u0, y0, d, a);
  sidePt(side, u1, y0, d, b);
  sidePt(side, u1, y1, d, c);
  sidePt(side, u0, y1, d, e);
  sideN(side, n);
  quadN(a, b, c, e, n, NULL);
}

/* A level quad x0..x1, z0..z1 at height y, facing up (or down). */
static void flatQuad(float x0, float x1, float z0, float z1, float y, int down) {
  float a[3] = {x0, y, z0}, b[3] = {x1, y, z0}, c[3] = {x1, y, z1}, e[3] = {x0, y, z1};
  float n[3] = {0, down ? -1.0f : 1.0f, 0};
  quadN(a, b, c, e, n, NULL);
}

/* A box from eight corners, faces facing away from its middle. Corner i
 * has bit 0 for the second u, bit 1 for the top, bit 2 for the outer d. */
static void hexa(float p[8][3]) {
  static const int f[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
  float mid[3] = {0, 0, 0};
  for (int i = 0; i < 8; i++)
    for (int k = 0; k < 3; k++) mid[k] += p[i][k] / 8;
  for (int i = 0; i < 6; i++) {
    triAway(p[f[i][0]], p[f[i][1]], p[f[i][2]], mid);
    triAway(p[f[i][0]], p[f[i][2]], p[f[i][3]], mid);
  }
}

/* A box standing out from a side: u0..u1, y0..y1, d0..d1. */
static void sideBox(int side, float u0, float u1, float y0, float y1, float d0, float d1) {
  float p[8][3];
  for (int i = 0; i < 8; i++)
    sidePt(side, (i & 1) ? u1 : u0, (i & 2) ? y1 : y0, (i & 4) ? d1 : d0, p[i]);
  hexa(p);
}

/* An oval in the plane of a side, d out, facing out: a fan of `sides`. */
static void sideOval(int side, float cu, float cy, float ru, float ry, float d, int sides) {
  float n[3], c[3];
  sideN(side, n);
  sidePt(side, cu, cy, d, c);
  uint32_t mid = vtx(c[0], c[1], c[2], n[0], n[1], n[2], NOUV, NOUV), ring = M->vertCount;
  for (int i = 0; i <= sides; i++) {
    float a = 2 * PI * i / sides, p[3];
    sidePt(side, cu + ru * cosf(a), cy + ry * sinf(a), d, p);
    vtx(p[0], p[1], p[2], n[0], n[1], n[2], NOUV, NOUV);
  }
  for (int i = 0; i < sides; i++) triOut(mid, ring + i, ring + i + 1);
}

/* A ring in the plane of a side between two ovals, facing out. */
static void sideRing(int side, float cu, float cy, float ru, float ry, float w, float d, int sides) {
  float n[3];
  sideN(side, n);
  uint32_t base = M->vertCount;
  for (int i = 0; i <= sides; i++) {
    float a = 2 * PI * i / sides, p[3], q[3];
    sidePt(side, cu + ru * cosf(a), cy + ry * sinf(a), d, p);
    sidePt(side, cu + (ru + w) * cosf(a), cy + (ry + w) * sinf(a), d, q);
    vtx(p[0], p[1], p[2], n[0], n[1], n[2], NOUV, NOUV);
    vtx(q[0], q[1], q[2], n[0], n[1], n[2], NOUV, NOUV);
  }
  for (int i = 0; i < sides; i++) {
    uint32_t a = base + 2 * i, b = a + 1, c = a + 2, e = a + 3;
    triOut(a, c, e);
    triOut(a, e, b);
  }
}

/* A porthole on a side: a frame and its glass, the glass lit or dark. */
static void porthole(int side, float cu, float cy, float ru, float ry, int lit, const char *cond) {
  part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
  word("stone_light_10%s", cond);
  sideRing(side, cu, cy, ru, ry, 0.022f, 0.014f, 12);
  if (lit) {
    part(SCENE3D_MATERIAL_GLOW, 0xffffff, NULL);
    word("glass_light_25%s", cond);
  } else {
    part(SCENE3D_MATERIAL_PLAIN, 0xffffff, NULL);
    word("glass%s", cond);
  }
  sideOval(side, cu, cy, ru, ry, 0.009f, 12);
}

/* A hexagon lying level, facing up. */
static void hexFlat(float cx, float cz, float r, float y, float turn) {
  uint32_t mid = vtx(cx, y, cz, 0, 1, 0, NOUV, NOUV), ring = M->vertCount;
  for (int i = 0; i <= 6; i++) {
    float a = turn + 2 * PI * i / 6;
    vtx(cx + r * cosf(a), y, cz + r * sinf(a), 0, 1, 0, NOUV, NOUV);
  }
  for (int i = 0; i < 6; i++) triOut(mid, ring + i, ring + i + 1);
}

/* A dome: the top half of an ellipsoid standing on y. */
static void dome(float x, float y, float z, float r, float h, int na, int nt) {
  Ell e = {{x, y, z}, {r, h, r}, 0, PI / 2, -PI, PI, 1, 0, NULL};
  ell(e, na, nt);
}

/* A shard: a thin flat sliver of shell lying tilted, a few triangles. */
static void shard(float x, float y, float z, float len, float wid, float turn, float tilt, int seed) {
  float c = cosf(turn), s = sinf(turn), lift = sinf(tilt) * len;
  float k = 0.6f + 0.4f * hashf(seed, 1, 7);
  float pts[4][3] = {{-len / 2, 0, -wid / 2}, {len / 2, lift, -wid * k / 2}, {len / 2 * 0.8f, lift, wid / 2},
                     {-len / 2 * 0.9f, 0, wid * k / 2}};
  float w[4][3];
  for (int i = 0; i < 4; i++) {
    w[i][0] = x + pts[i][0] * c - pts[i][2] * s;
    w[i][1] = y + pts[i][1];
    w[i][2] = z + pts[i][0] * s + pts[i][2] * c;
  }
  float below[3] = {x, y - 1, z};
  triAway(w[0], w[1], w[2], below);
  triAway(w[0], w[2], w[3], below);
}

/* ------------------------------------------------------------------ */
/* Writing a piece                                                     */
/* ------------------------------------------------------------------ */

typedef void (*PieceFn)(int variant);

static void writePiece(int piece, int variant, PieceFn fn) {
  Scene3dMesh m, back;
  Scene3dGltfTeam team;
  char rel[128], path[1300];
  const char *why = NULL;
  scene3dMeshInit(&m);
  M = &m;
  TEX = 0;
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
  col(255, 255, 255);
  wordsReset();
  gVWOn = 1;
  fn(variant);
  gVWOn = 0;
  memset(&team, 0, sizeof team);
  team.vertShade = malloc(m.vertCount ? m.vertCount : 1);
  memset(team.vertShade, -1, m.vertCount ? m.vertCount : 1);
  team.vertCount = m.vertCount;
  team.vertWord = gVW;
  team.words = (const char *const *)gWords;
  memcpy(team.colour, kScene3dGltfTeamColour, 4);
  scene3dPieceFile(piece, variant, rel, sizeof rel);
  snprintf(path, sizeof path, "%s/%s", gRoot, rel);
  bool ok = scene3dGltfWriteFile(path, &m, &team, scene3dPieceName(piece));
  free(team.vertShade);
  scene3dMeshInit(&back);
  size_t n = 0;
  if (ok) {
    FILE *f = fopen(path, "rb");
    n = f ? fread(gFile, 1, sizeof gFile, f) : 0;
    if (f) fclose(f);
    ok = scene3dGltfRead(&back, gFile, n, NULL, &why) && scene3dPieceSizeCheckOf(piece, &back, &why);
  }
  float lo[3] = {0}, hi[3] = {0};
  scene3dMeshBounds(&back, lo, hi);
  printf("%-26s %6zu bytes %5u tris %3d parts  x %6.3f..%6.3f y %6.3f..%6.3f z %6.3f..%6.3f%s%s\n", rel + 3, n,
         back.indexCount / 3, gWordCount, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], ok ? "" : "  REFUSED: ",
         ok ? "" : (why ? why : "write failed"));
  if (!ok) gFailures++;
  gPieceFiles++;
  gPieceTris += (int)(back.indexCount / 3);
  scene3dMeshFree(&back);
  scene3dMeshFree(&m);
  wordsReset();
}

#include "alien_hive.c"

/* ------------------------------------------------------------------ */
/* Ground cover                                                        */
/* ------------------------------------------------------------------ */

/* Cover is made at the size the 3D view's own is (scene3dCoverNominal),
 * foot at the origin, and drawn in its vertex colours: tuft parts sway,
 * plain ones stand still; rise, low, tip and inner take the colours of the
 * place it stands. */

/* A blade: a thin tapered strip from (0,0,0) bending out along `turn`. */
static void blade(float x, float z, float h, float w, float turn, float bend, int segs) {
  uint32_t base = M->vertCount;
  float c = cosf(turn), s = sinf(turn);
  for (int j = 0; j <= segs; j++) {
    float t = (float)j / segs, out = bend * t * t, y = h * t * (1 - 0.15f * bend * t);
    float ww = w * (1 - t * 0.9f);
    float px = x + c * out, pz = z + s * out;
    float nx = -s, nz = c;
    vtx(px - nx * ww, y, pz - nz * ww, c, 0.5f, s, NOUV, NOUV);
    vtx(px + nx * ww, y, pz + nz * ww, c, 0.5f, s, NOUV, NOUV);
  }
  for (int j = 0; j < segs; j++) {
    uint32_t a = base + 2 * j;
    idx3(a, a + 1, a + 3);
    idx3(a, a + 3, a + 2);
    idx3(a, a + 3, a + 1); /* both sides */
    idx3(a, a + 2, a + 3);
  }
}

/* A bead: a small octahedron. */
static void bead(float x, float y, float z, float r) {
  float p[6][3] = {{x + r, y, z}, {x - r, y, z}, {x, y + r, z}, {x, y - r, z}, {x, y, z + r}, {x, y, z - r}};
  static const int f[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {0, 4, 3}, {4, 1, 3}, {1, 5, 3}, {5, 0, 3}};
  float mid[3] = {x, y, z};
  for (int i = 0; i < 8; i++) triAway(p[f[i][0]], p[f[i][1]], p[f[i][2]], mid);
}

static const unsigned kBeadColours[4] = {0x8ff8ff, 0xc4ff7a, 0xff9ae6, 0xfff2a0};

/* grass: a clump of glass filaments, each with a bright bead at its tip. */
static void coverGrass(int v) {
  int n = 5 + v % 2;
  for (int i = 0; i < n; i++) {
    float a = 2 * PI * (i + 0.3f * hashf(i, v, 1)) / n, r = 0.012f + 0.01f * hashf(i, v, 2);
    float h = 0.145f * (0.65f + 0.35f * hashf(i, v, 3));
    MAT = SCENE3D_MATERIAL_TUFT;
    hex(0xffffff);
    word("rise");
    blade(r * cosf(a), r * sinf(a), h, 0.006f, a, 0.03f + 0.03f * hashf(i, v, 4), 2);
    if (i % 2 == 0) {
      hex(kBeadColours[v % 4]);
      word(NULL);
      bead(r * cosf(a) + cosf(a) * 0.05f, h * 0.97f, r * sinf(a) + sinf(a) * 0.05f, 0.008f);
    }
  }
}

/* tuft: spiky crystalline blades leaning out. */
static void coverTuft(int v) {
  for (int i = 0; i < 5; i++) {
    float a = 2 * PI * i / 5 + v, l = 0.25f + 0.2f * hashf(i, v, 9);
    float tip[3] = {sinf(l) * cosf(a) * 0.0775f, 0.0775f * (0.7f + 0.3f * hashf(i, v, 8)), sinf(l) * sinf(a) * 0.0775f};
    float b0[3] = {0.012f * cosf(a + 1.2f), 0, 0.012f * sinf(a + 1.2f)};
    float b1[3] = {0.012f * cosf(a - 1.2f), 0, 0.012f * sinf(a - 1.2f)};
    float b2[3] = {-0.006f * cosf(a), 0, -0.006f * sinf(a)};
    float mid[3] = {tip[0] * 0.3f, 0.02f, tip[2] * 0.3f};
    MAT = SCENE3D_MATERIAL_TUFT;
    hex(0xffffff);
    word(i % 2 ? "rise" : "tip_light_20");
    triAway(b0, b1, tip, mid);
    triAway(b1, b2, tip, mid);
    triAway(b2, b0, tip, mid);
  }
}

/* flower: glowing bulbs on stalks, each colour its own. */
static void coverFlower(int v) {
  static const unsigned petal[4] = {0xff70e0, 0x70f0ff, 0xfff070, 0xb890ff};
  for (int i = 0; i < 3; i++) {
    float a = 2 * PI * i / 3 + v, r = 0.018f * (i > 0);
    float h = 0.075f * (0.75f + 0.25f * hashf(i, v, 11));
    float x = r * cosf(a), z = r * sinf(a);
    MAT = SCENE3D_MATERIAL_TUFT;
    hex(0xffffff);
    word("low");
    blade(x, z, h * 0.85f, 0.003f, a, 0.008f, 1);
    hex(petal[(v + i) % 4]);
    word(NULL);
    Ell e = {{x + cosf(a) * 0.008f, h * 0.9f, z + sinf(a) * 0.008f}, {0.014f, 0.017f, 0.014f}, 0, PI, -PI, PI, 1, 0, NULL};
    ell(e, 6, 3);
    hex(0xffffff);
    word("inner_light_40");
    bead(x + cosf(a) * 0.008f, h * 0.9f + 0.017f, z + sinf(a) * 0.008f, 0.005f);
  }
}

/* seed: a tall stalk with an orb at the top and two smaller up its side. */
static void coverSeed(int v) {
  float lean = 0.02f * (hashf(v, 0, 3) - 0.5f);
  MAT = SCENE3D_MATERIAL_TUFT;
  hex(0xffffff);
  word("rise");
  blade(0, 0, 0.215f, 0.004f, v * 1.3f, 0.02f + lean, 3);
  float tx = cosf(v * 1.3f) * (0.02f + lean), tz = sinf(v * 1.3f) * (0.02f + lean);
  hex(kBeadColours[(v + 1) % 4]);
  word(NULL);
  Ell e = {{tx, 0.215f, tz}, {0.018f, 0.02f, 0.018f}, 0, PI, -PI, PI, 1, 0, NULL};
  ell(e, 6, 3);
  hex(0xffffff);
  word("inner");
  bead(tx * 0.4f + 0.008f, 0.12f, tz * 0.4f, 0.007f);
  bead(tx * 0.6f - 0.007f, 0.16f, tz * 0.6f + 0.004f, 0.006f);
}

/* dock: a star rosette lying almost flat, its leaves curling up at the tip. */
static void coverDock(int v) {
  int n = 5 + (v & 1);
  for (int i = 0; i < n; i++) {
    float a = 2 * PI * (i + 0.5f * v) / n;
    float l = 0.065f * (0.8f + 0.2f * hashf(i, v, 4)), w = 0.016f;
    float c = cosf(a), s = sinf(a);
    float p0[3] = {0, 0.004f, 0}, p1[3] = {c * l * 0.45f - s * w, 0.01f, s * l * 0.45f + c * w};
    float p2[3] = {c * l, 0.022f, s * l}, p3[3] = {c * l * 0.45f + s * w, 0.01f, s * l * 0.45f - c * w};
    float below[3] = {c * l * 0.4f, -0.2f, s * l * 0.4f};
    MAT = SCENE3D_MATERIAL_PLAIN;
    hex(i % 2 ? 0xd8b0ff : 0xffffff);
    word("low_light_10");
    triAway(p0, p1, p2, below);
    word("tip");
    triAway(p0, p2, p3, below);
  }
}

/* weed: curling tendrils, each a thin tube coiling at its tip. */
static void coverWeed(int v) {
  for (int i = 0; i < 3; i++) {
    float a = 2 * PI * i / 3 + 0.7f * v;
    float prev[3] = {0.006f * cosf(a), 0, 0.006f * sinf(a)};
    for (int j = 1; j <= 4; j++) {
      float t = j / 4.0f, curl = t * t * 2.6f;
      float out = 0.03f * sinf(curl) + 0.012f * t;
      float p[3] = {prev[0] * 0 + cosf(a) * out, 0.075f * sinf(t * 1.4f) * (0.8f + 0.2f * hashf(i, v, 6)),
                    sinf(a) * out};
      MAT = SCENE3D_MATERIAL_TUFT;
      hex(j == 4 ? kBeadColours[(v + i) % 4] : 0xffffff);
      word(j == 4 ? NULL : "rise");
      tube(prev, p, 0.005f * (1.2f - t * 0.6f), 0.005f * (1.2f - t * 0.8f), 3, 0, j == 4);
      memcpy(prev, p, sizeof p);
    }
  }
}

/* stone: a faceted crystal shard, half buried. */
static void coverStone(int v) {
  static const unsigned tint[5] = {0xffffff, 0xd8c8ff, 0xc0fff4, 0xffffff, 0x9cf0ff};
  float r = 0.0455f;
  int sides = 5 + (v & 1);
  float top[3] = {r * 0.2f * (hashf(v, 1, 2) - 0.5f), r * (0.9f + 0.5f * hashf(v, 2, 2)), 0};
  float bot[3] = {0, -r * 0.3f, 0};
  float mid[3] = {0, r * 0.2f, 0};
  MAT = SCENE3D_MATERIAL_PLAIN;
  for (int i = 0; i < sides; i++) {
    float a0 = 2 * PI * i / sides + v, a1 = 2 * PI * (i + 1) / sides + v;
    float k0 = r * (0.8f + 0.3f * hashf(i, v, 3)), k1 = r * (0.8f + 0.3f * hashf((i + 1) % sides, v, 3));
    float p0[3] = {k0 * cosf(a0), r * 0.25f, k0 * sinf(a0)}, p1[3] = {k1 * cosf(a1), r * 0.25f, k1 * sinf(a1)};
    hex(tint[v % 5]);
    word(i % 2 ? "tip" : "tip_light_15");
    triAway(p0, p1, top, mid);
    hex(0xffffff);
    word("low");
    triAway(p0, p1, bot, mid);
  }
}

/* bush: a branching coral clump, its tips swollen and bright. */
static void coverBush(int v) {
  static const unsigned coral[4] = {0xff7ab8, 0xffa060, 0x60e8d8, 0xc080ff};
  float r = 0.07f;
  for (int i = 0; i < 6; i++) {
    float a = 2 * PI * i / 6 + v, up = 0.6f + 0.6f * hashf(i, v, 2), len = r * (0.8f + 0.5f * hashf(i, v, 3));
    float p0[3] = {0.01f * cosf(a), 0, 0.01f * sinf(a)};
    float p1[3] = {cosf(a) * len * 0.5f, len * 0.6f * up, sinf(a) * len * 0.5f};
    float p2[3] = {cosf(a + 0.4f) * len, len * up, sinf(a + 0.4f) * len};
    MAT = SCENE3D_MATERIAL_PLAIN;
    hex(coral[v % 4]);
    word("rise_light_20");
    tube(p0, p1, 0.011f, 0.008f, 4, 0, 0);
    tube(p1, p2, 0.008f, 0.006f, 4, 0, 0);
    hex(coral[v % 4]);
    word(NULL);
    bead(p2[0], p2[1], p2[2], 0.011f);
  }
}

/* fern: fiddleheads, tight spirals on short stalks. */
static void coverFern(int v) {
  for (int i = 0; i < 3; i++) {
    float a = 2 * PI * i / 3 + v, ox = 0.02f * cosf(a), oz = 0.02f * sinf(a);
    float h = 0.06f * (0.8f + 0.2f * hashf(i, v, 1));
    float prev[3] = {ox, 0, oz};
    MAT = SCENE3D_MATERIAL_TUFT;
    hex(0xffffff);
    word("rise");
    float stalk[3] = {ox * 1.4f, h, oz * 1.4f};
    tube(prev, stalk, 0.005f, 0.004f, 3, 0, 0);
    memcpy(prev, stalk, sizeof prev);
    /* the coil, in the plane facing out */
    for (int j = 1; j <= 6; j++) {
      float t = j / 6.0f, ang = t * 1.7f * PI, rad = 0.022f * (1 - 0.7f * t);
      float p[3] = {stalk[0] + cosf(a) * rad * sinf(ang), h + rad * (1 - cosf(ang)) * 0.9f,
                    stalk[2] + sinf(a) * rad * sinf(ang)};
      hex(j > 4 ? 0xd0ffb0 : 0xffffff);
      word(j > 4 ? "tip_light_30" : "rise");
      tube(prev, p, 0.004f * (1 - 0.5f * t), 0.004f * (1 - 0.6f * t), 3, 0, 0);
      memcpy(prev, p, sizeof p);
    }
  }
}

/* reed: tube worms, pale stalks with a bright plume ring at the top. */
static void coverReed(int v) {
  static const unsigned plume[4] = {0xff4a7a, 0xff60d0, 0x60ffd0, 0xffb040};
  for (int i = 0; i < 4; i++) {
    float a = 2 * PI * i / 4 + 0.6f * v, r = 0.018f * (i > 0);
    float h = 0.20f * (0.6f + 0.4f * hashf(i, v, 3));
    float p0[3] = {r * cosf(a), 0, r * sinf(a)};
    float p1[3] = {r * cosf(a) * 1.4f + 0.01f * (hashf(i, v, 4) - 0.5f), h, r * sinf(a) * 1.4f};
    MAT = SCENE3D_MATERIAL_TUFT;
    hex(0xf4f0ff);
    word("low_light_40");
    tube(p0, p1, 0.007f, 0.006f, 4, 0, 0);
    hex(plume[(v + i) % 4]);
    word(NULL);
    float q[3] = {p1[0], h + 0.012f, p1[2]};
    tube(p1, q, 0.006f, 0.016f, 6, 0, 1);
  }
}

/* tussock: a cluster of puffball pods. */
static void coverTussock(int v) {
  for (int i = 0; i < 5; i++) {
    float a = 2 * PI * i / 5 + v, r = i ? 0.042f : 0;
    float s = 0.024f * (i ? 0.8f + 0.3f * hashf(i, v, 1) : 1.3f);
    MAT = SCENE3D_MATERIAL_PLAIN;
    hex(i % 2 ? 0xe8d8ff : 0xffffff);
    word(i % 2 ? "tip_light_20" : "tip");
    Ell e = {{r * cosf(a), s * 0.85f, r * sinf(a)}, {s, s, s}, 0, PI, -PI, PI, 1, 0, NULL};
    ell(e, 6, 3);
    hex(kBeadColours[(v + i) % 4]);
    word(NULL);
    bead(r * cosf(a), s * 1.85f, r * sinf(a), 0.004f);
  }
}

/* moss: glowing-pale lichen discs lying on the ground. */
static void coverMoss(int v) {
  static const unsigned lichen[4] = {0x7ff0d0, 0xb8ff80, 0x80d0ff, 0xe0a0ff};
  for (int i = 0; i < 3; i++) {
    float a = 2 * PI * i / 3 + v, r = i ? 0.05f : 0;
    float rad = 0.09f * (i ? 0.45f : 0.7f);
    float cx = r * cosf(a), cz = r * sinf(a), y = 0.004f + 0.002f * i;
    MAT = SCENE3D_MATERIAL_PLAIN;
    hex(lichen[(v + i) % 4]);
    word(NULL);
    uint32_t mid = vtx(cx, y + 0.004f, cz, 0, 1, 0, NOUV, NOUV), ring = M->vertCount;
    int k = 7;
    for (int j = 0; j <= k; j++) {
      float b = 2 * PI * j / k, rr = rad * (0.75f + 0.25f * hashf(j % k, i + v, 9));
      vtx(cx + rr * cosf(b), y, cz + rr * sinf(b), 0, 1, 0, NOUV, NOUV);
    }
    for (int j = 0; j < k; j++) triOut(mid, ring + j, ring + j + 1);
  }
}

/* log: a fallen crystal column lying along x, broken at both ends. */
static void coverLog(int v) {
  static const unsigned ice[3] = {0xd8f4ff, 0xe8d8ff, 0xc8fff0};
  float l = 0.18f, r = 0.038f;
  float p0[3] = {-l, r * 0.8f, 0}, p1[3] = {l, r * 0.8f + 0.01f * v, 0.01f};
  MAT = SCENE3D_MATERIAL_PLAIN;
  hex(ice[v % 3]);
  word("tip_light_30");
  tube(p0, p1, r, r * 0.9f, 6, 1, 1);
  hex(0xffffff);
  word("inner_light_50");
  float q0[3] = {l, r * 0.8f + 0.01f * v, 0.01f}, q1[3] = {l + 0.03f, r * 0.8f + 0.01f * v, 0.012f};
  tube(q0, q1, r * 0.6f, 0.002f, 6, 0, 0);
}

/* stick: a thin pale rod, a shed spine, lying on the ground. */
static void coverStick(int v) {
  float l = 0.08f;
  float p0[3] = {-l, 0.006f, 0}, p1[3] = {l, 0.012f, 0.008f * (v - 1)};
  MAT = SCENE3D_MATERIAL_PLAIN;
  hex(0xf0ecff);
  word("tip_light_40");
  tube(p0, p1, 0.007f, 0.002f, 4, 1, 0);
}

/* clod: a lump of dark glassy slag. */
static void coverClod(int v) {
  float r = 0.0345f;
  float p[6][3] = {{r, 0.005f, 0}, {-r * 0.8f, 0.005f, 0.1f * r}, {0.1f * r, r * (0.7f + 0.3f * hashf(v, 1, 1)), 0},
                   {0, -r * 0.3f, 0}, {0, 0.006f, r * 0.9f}, {0.1f * r, 0.004f, -r}};
  static const int f[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {0, 4, 3}, {4, 1, 3}, {1, 5, 3}, {5, 0, 3}};
  float mid[3] = {0, r * 0.2f, 0};
  MAT = SCENE3D_MATERIAL_PLAIN;
  for (int i = 0; i < 8; i++) {
    hex(i & 1 ? 0x403058 : 0x584078);
    word(i & 1 ? "low_dark_30" : "low");
    triAway(p[f[i][0]], p[f[i][1]], p[f[i][2]], mid);
  }
}

/* ------------------------------------------------------------------ */
/* More trees                                                          */
/* ------------------------------------------------------------------ */

/* The tree image's rows 2 and 3, eight more cells of 64 (rows 0 and 1 are
 * the first four trees', and cell (3,1) their white). */
static void paintTreesMore(void) {
  Img *im = &gTreeImg;
  for (int y = 128; y < TREE_IMG; y++) {
    for (int x = 0; x < TREE_IMG; x++) {
      int cx = x / 64, cy = y / 64;
      float u = (x % 64 + 0.5f) / 64.0f, v = (y % 64 + 0.5f) / 64.0f;
      float dx = u - 0.5f, dy = v - 0.5f, r = sqrtf(dx * dx + dy * dy) * 2;
      float n = fbm(x, y, TREE_IMG, 8, 3, 33);
      float R = 255, G = 255, B = 255;
      if (cy == 2 && cx == 0) {
        /* coral pads, from above: magenta to pink at the rim, pores */
        float k = smooth01(0.3f, 1.0f, r);
        R = mixf(210, 255, k); G = mixf(70, 150, k); B = mixf(170, 210, k);
        R *= 0.9f + 0.2f * n; G *= 0.9f + 0.2f * n; B *= 0.9f + 0.2f * n;
        if (hashf(x, y, 9) > 0.93f) { R *= 0.7f; G *= 0.6f; B *= 0.75f; }
      } else if (cy == 2 && cx == 1) {
        /* violet bark, twisted lines */
        float line = fabsf(sinf((u * 6 + v * 3) * PI));
        float g = 0.75f + 0.25f * line + 0.1f * n;
        R = 120 * g; G = 80 * g; B = 170 * g;
      } else if (cy == 2 && cx == 2) {
        /* fronds: teal with a pale rib down the middle and veins */
        float rib = smooth01(0.06f, 0.0f, fabsf(u - 0.5f));
        float vein = 0.85f + 0.15f * fabsf(sinf((v * 10 + fabsf(u - 0.5f) * 6) * PI));
        R = mixf(40, 200, rib) * vein; G = mixf(190, 255, rib) * vein; B = mixf(170, 230, rib) * vein;
      } else if (cy == 2 && cx == 3) {
        /* a pod: hot amber in the middle to red at the rim */
        float k = smooth01(0.0f, 1.0f, r);
        R = 255; G = mixf(235, 90, k); B = mixf(150, 40, k);
      } else if (cy == 3 && cx == 0) {
        /* a blue sphere with pale spots in rows */
        R = 70 + 30 * n; G = 120 + 40 * n; B = 230;
        float sx = fmodf(u * 5 + 10, 1) - 0.5f, sy = fmodf(v * 4 + 10, 1) - 0.5f;
        if (sx * sx + sy * sy < 0.04f) { R = 200; G = 240; B = 255; }
      } else if (cy == 3 && cx == 1) {
        /* a lilac puffball, mottled, with dark specks */
        R = 200 + 30 * n; G = 170 + 30 * n; B = 235;
        if (hashf(x, y, 12) > 0.96f) { R = 90; G = 60; B = 120; }
      } else if (cy == 3 && cx == 2) {
        /* magenta crystal: light at the tip, deep at the foot, bright edge */
        R = mixf(255, 160, v); G = mixf(200, 30, v); B = mixf(255, 150, v);
        float e = fminf(u, 1 - u);
        if (e < 0.07f) { R = mixf(R, 255, 0.7f); G = mixf(G, 255, 0.7f); B = mixf(B, 255, 0.7f); }
      } else {
        /* a pale bone stalk with rings */
        float g = 225 - 25 * n - 30 * (fmodf(v * 9, 1) < 0.15f);
        R = g * 0.97f; G = g * 0.95f; B = g;
      }
      iset(im, x, y, R, G, B, 255);
    }
  }
}

/* A tube laid with cell (cx, cy): u along it, v round it. */
static float gCellRect[4];
static void tubeCell(const float p0[3], const float p1[3], float r0, float r1, int sides, int cx, int cy, int caps) {
  float a[2], b[2];
  cellUvOf(cx, cy, 0, 0, a);
  cellUvOf(cx, cy, 1, 1, b);
  gCellRect[0] = a[0]; gCellRect[1] = a[1]; gCellRect[2] = b[0]; gCellRect[3] = b[1];
  gTubeUv = gCellRect;
  tube(p0, p1, r0, r1, sides, caps & 1, caps & 2);
  gTubeUv = NULL;
}

/* An ellipsoid's patch laid with cell (cx, cy) as seen from above. */
static int gEllCell[2];
static float gEllR;
static void ellCellUv(float t, float a, float uv[2]) {
  float rr = sinf(t) * 0.5f;
  (void)gEllR;
  cellUvOf(gEllCell[0], gEllCell[1], 0.5f + rr * sinf(a), 0.5f - rr * cosf(a), uv);
}
static void ellCell(float x, float y, float z, float rx, float ry, float rz, float t0, float t1, int na, int nt,
                    int cx, int cy) {
  gEllCell[0] = cx;
  gEllCell[1] = cy;
  Ell e = {{x, y, z}, {rx, ry, rz}, t0, t1, -PI, PI, 1, 0, ellCellUv};
  ell(e, na, nt);
}

/* A frond: a strip from the crown out and drooping, both faces, laid with
 * the frond cell. */
static void frond(float cx, float cy, float cz, float a, float len, float w, float droop, int segs) {
  float c = cosf(a), s = sinf(a);
  uint32_t base = M->vertCount;
  for (int j = 0; j <= segs; j++) {
    float t = (float)j / segs, out = len * t, y = cy + 0.05f * len * t - droop * t * t;
    float ww = w * sinf(PI * (0.15f + 0.85f * t)) * (1 - 0.3f * t);
    float uvA[2], uvB[2];
    cellUvOf(2, 2, 0.5f - 0.45f, t, uvA);
    cellUvOf(2, 2, 0.5f + 0.45f, t, uvB);
    float px = cx + c * out, pz = cz + s * out;
    vtx(px + s * ww, y, pz - c * ww, 0, 1, 0, uvA[0], uvA[1]);
    vtx(px - s * ww, y, pz + c * ww, 0, 1, 0, uvB[0], uvB[1]);
  }
  for (int j = 0; j < segs; j++) {
    uint32_t q = base + 2 * j;
    triOut(q, q + 1, q + 3);
    triOut(q, q + 3, q + 2);
  }
  /* the underside */
  uint32_t under = M->vertCount;
  for (uint32_t i = base; i < under; i++) {
    Scene3dVertex vv = M->verts[i];
    uint32_t k = vtx(vv.pos[0], vv.pos[1] - 0.004f, vv.pos[2], 0, -1, 0, vv.uv[0], vv.uv[1]);
    (void)k;
  }
  for (int j = 0; j < segs; j++) {
    uint32_t q = under + 2 * j;
    triOut(q, q + 1, q + 3);
    triOut(q, q + 3, q + 2);
  }
}

/* trees 4 to 9: 4 a coral tree with three magenta pads, 5 a frond tree
 * hung with glowing pods, 6 a stack of lilac puffballs, 7 a blue sphere
 * on a pale stalk with a glowing ring, 8 magenta crystals, 9 a tall frond
 * palm. Trunks are named wood or woodpale and the crowns leaf, so the
 * palette's colours multiply them. */
static bool buildTreeMore(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  TreeJob *t = ctx;
  (void)out; (void)team;
  col(255, 255, 255);
  switch (t->variant) {
    case 4:
      if (!t->far) {
        word("wood");
        float b[3] = {0, 0, 0}, m[3] = {0.0f, 0.34f, 0.02f};
        tubeCell(b, m, 0.07f, 0.05f, 6, 1, 2, 0);
        static const float tips[3][3] = {{0.18f, 0.58f, -0.06f}, {-0.16f, 0.66f, -0.08f}, {0.0f, 0.74f, 0.16f}};
        for (int k = 0; k < 3; k++) {
          word("wood");
          tubeCell(m, tips[k], 0.045f, 0.03f, 5, 1, 2, 0);
          word(NULL);
          ellCell(tips[k][0], tips[k][1], tips[k][2], 0.20f, 0.06f, 0.20f, 0, PI, 8, 3, 0, 2);
        }
      } else {
        static const float tips[3][3] = {{0.18f, 0.58f, -0.06f}, {-0.16f, 0.66f, -0.08f}, {0.0f, 0.74f, 0.16f}};
        word(NULL);
        for (int k = 0; k < 3; k++) ellCell(tips[k][0], tips[k][1], tips[k][2], 0.20f, 0.06f, 0.20f, 0, PI, 5, 2, 0, 2);
      }
      tagTree(t->far, 0.35f);
      break;
    case 5:
      if (!t->far) {
        word("woodpale");
        float b[3] = {0, 0, 0}, m[3] = {0.02f, 0.62f, 0};
        tubeCell(b, m, 0.05f, 0.035f, 6, 3, 3, 0);
        word("leaf");
        for (int k = 0; k < 7; k++) frond(0.02f, 0.62f, 0, 2 * PI * k / 7, 0.34f, 0.07f, 0.16f, 3);
        word(NULL);
        for (int k = 0; k < 4; k++) {
          float a = 2 * PI * k / 4 + 0.4f;
          ellCell(0.02f + 0.1f * cosf(a), 0.52f, 0.1f * sinf(a), 0.045f, 0.06f, 0.045f, 0, PI, 6, 3, 3, 2);
        }
      } else {
        word("leaf");
        ellCell(0.02f, 0.50f, 0, 0.33f, 0.14f, 0.33f, 0, PI * 0.55f, 8, 2, 2, 2);
        word(NULL);
        ellCell(0.02f, 0.46f, 0, 0.12f, 0.08f, 0.12f, PI * 0.4f, PI, 6, 2, 3, 2);
      }
      tagTree(t->far, 0.45f);
      break;
    case 6:
      if (!t->far) {
        word("woodpale");
        float b[3] = {0, 0, 0}, m[3] = {0, 0.2f, 0};
        tubeCell(b, m, 0.06f, 0.05f, 6, 3, 3, 0);
        word("leaflight");
        ellCell(0, 0.30f, 0, 0.30f, 0.16f, 0.30f, 0, PI, 10, 5, 1, 3);
        ellCell(0.02f, 0.52f, -0.01f, 0.21f, 0.13f, 0.21f, 0, PI, 8, 4, 1, 3);
        ellCell(0.03f, 0.70f, 0.0f, 0.12f, 0.09f, 0.12f, 0, PI, 8, 3, 1, 3);
      } else {
        word("leaflight");
        ellCell(0, 0.33f, 0, 0.30f, 0.17f, 0.30f, 0, PI, 8, 3, 1, 3);
        ellCell(0.02f, 0.56f, 0, 0.18f, 0.12f, 0.18f, 0, PI * 0.5f, 8, 1, 1, 3);
      }
      tagTree(t->far, 0.2f);
      break;
    case 7:
      if (!t->far) {
        word("woodpale");
        float b[3] = {0, 0, 0}, m[3] = {0.01f, 0.48f, 0};
        tubeCell(b, m, 0.04f, 0.03f, 6, 3, 3, 0);
        word(NULL);
        ellCell(0.01f, 0.56f, 0, 0.30f, 0.24f, 0.30f, 0, PI, 12, 7, 0, 3);
        word(NULL);
        float r0[3] = {0.01f, 0.555f, 0}, r1[3] = {0.01f, 0.575f, 0};
        tubeCell(r0, r1, 0.318f, 0.318f, 12, 3, 2, 0);
      } else {
        word(NULL);
        ellCell(0.01f, 0.56f, 0, 0.30f, 0.24f, 0.30f, 0, PI, 8, 4, 0, 3);
      }
      tagTree(t->far, 0.25f);
      break;
    case 8:
      if (!t->far) {
        rockMound(0.26f, 0.08f, 5);
        uint32_t rock = M->vertCount;
        crystal(0.0f, 0.04f, 0.0f, 0.58f, 0.09f, 0.0f, 0.02f, 6, 0.1f, 2, 0);
        crystal(0.12f, 0.03f, -0.05f, 0.34f, 0.065f, 0.4f, -0.2f, 5, 0.5f, 2, 0);
        crystal(-0.12f, 0.03f, 0.06f, 0.30f, 0.06f, -0.35f, 0.25f, 5, 0.1f, 2, 0);
        crystal(0.03f, 0.03f, 0.12f, 0.22f, 0.05f, 0.1f, 0.45f, 4, 0.3f, 2, 0);
        crystal(-0.05f, 0.03f, -0.12f, 0.20f, 0.05f, -0.15f, -0.45f, 4, 0.7f, 2, 0);
        /* the crystal cells are row 1's; these are row 3's */
        for (uint32_t i = rock; i < M->vertCount; i++) {
          float *uv = M->verts[i].uv;
          if (uv[1] >= 0.25f && uv[1] < 0.5f && uv[0] >= 0.5f && uv[0] < 0.75f) {
            uv[1] += 0.5f;
          }
        }
      } else {
        gTipK = 0.9f;
        crystal(0.0f, 0.30f, 0.0f, 0.32f, 0.22f, 0.0f, 0.0f, 6, 0.1f, 2, 1);
        gTipK = 1.8f;
        for (uint32_t i = 0; i < M->vertCount; i++) {
          float *uv = M->verts[i].uv;
          if (uv[1] >= 0.25f && uv[1] < 0.5f) uv[1] += 0.5f;
        }
      }
      tagTree(t->far, 0.0f);
      break;
    default: /* 9 */
      if (!t->far) {
        word("wood");
        float b[3] = {0, 0, 0}, m1[3] = {0.05f, 0.40f, 0.02f}, m2[3] = {0.02f, 0.80f, -0.02f};
        tubeCell(b, m1, 0.055f, 0.045f, 6, 1, 2, 0);
        tubeCell(m1, m2, 0.045f, 0.03f, 6, 1, 2, 0);
        word("leafdark");
        for (int k = 0; k < 8; k++) frond(0.02f, 0.80f, -0.02f, 2 * PI * k / 8 + 0.2f, 0.36f, 0.075f, 0.24f, 4);
        word("leaflight");
        ellCell(0.02f, 0.79f, -0.02f, 0.07f, 0.05f, 0.07f, 0, PI, 6, 3, 3, 2);
      } else {
        word("leafdark");
        ellCell(0.02f, 0.56f, -0.02f, 0.33f, 0.26f, 0.33f, 0, PI * 0.6f, 9, 3, 2, 2);
      }
      tagTree(t->far, 0.5f);
      break;
  }
  return true;
}

/* Writes tree_<v> and tree_<v>_far for v 4..9 with their part words. */
static void writeTreesMore(void) {
  for (int v = 4; v < 10; v++) {
    for (int far = 0; far < 2; far++) {
      TreeJob t = {v, far};
      char name[32], path[1300];
      Scene3dMesh m;
      Scene3dGltfTeam team;
      Scene3dGltfImage gi;
      snprintf(name, sizeof name, "tree_%d%s", v, far ? "_far" : "");
      scene3dMeshInit(&m);
      M = &m;
      TEX = 1;
      WU = 0.875f;
      WV = 0.375f;
      MAT = SCENE3D_MATERIAL_PLAIN;
      CARRY = 0;
      wordsReset();
      gVWOn = 1;
      buildTreeMore(&m, NULL, &t);
      gVWOn = 0;
      /* A far crown wider than its variant's built-in allows is drawn in
         towards the trunk until it fits. */
      for (int k = 0; k < 30; k++) {
        const char *why = NULL;
        if (scene3dGltfSizeCheck(&m, far ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE, v, &why)) break;
        if (k == 0) printf("%s: %s; drawn in\n", name, why);
        for (uint32_t i = 0; i < m.vertCount; i++) {
          m.verts[i].pos[0] *= 0.97f;
          m.verts[i].pos[2] *= 0.97f;
        }
      }
      memset(&team, 0, sizeof team);
      team.vertShade = malloc(m.vertCount);
      memset(team.vertShade, -1, m.vertCount);
      team.vertCount = m.vertCount;
      team.vertWord = gVW;
      team.words = (const char *const *)gWords;
      memcpy(team.colour, kScene3dGltfTeamColour, 4);
      gi.rgba = gTreeImg.p;
      gi.width = gTreeImg.w;
      gi.height = gTreeImg.h;
      snprintf(path, sizeof path, "%s/%s.glb", gDir, name);
      if (!scene3dGltfWriteImageFile(path, &m, &team, name, &gi)) {
        printf("%s: write failed\n", name);
        gFailures++;
      } else {
        check(name, far ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE, v, 1);
      }
      free(team.vertShade);
      scene3dMeshFree(&m);
      wordsReset();
    }
  }
}

/* ------------------------------------------------------------------ */
/* skin.ini: the palette, the buildings' rules and the cover's         */
/* ------------------------------------------------------------------ */

static const char kIniWorld[] =
    "\n"
    "; The palette the miniature look paints the world in, as alien: pearl\n"
    "; and lilac ceramic habitats, violet ground, mint water, teal and\n"
    "; magenta growths, plasma fire and violet smoke. The hold on scenery is\n"
    "; opened (Ceiling, ValueTop, GreenKeep) so that the glowing colours keep\n"
    "; their strength, and the finish is glossier than the tabletop's.\n"
    "[Scene3dPalette]\n"
    "Ceiling=0.80\n"
    "ValueTop=0.97\n"
    "ValueFloor=0.04\n"
    "GreenKeep=1.0\n"
    "FinishRough=0.45\n"
    "FinishMetal=0.35\n"
    "FinishShine=0.90\n"
    "DustModel=0.12\n"
    "DustWall=0.10\n"
    "SkyColour=1.0\n"
    "GradeColour=0.10\n"
    "LightKey=0.92, 1.04, 1.06\n"
    "LightFill=1.02, 0.94, 1.10\n"
    "LightShadow=0.22\n"
    "; the ground\n"
    "Grass=#5a3a78\n"
    "GrassLight=#7a58a0\n"
    "GrassShade=#3a2454\n"
    "GrassDry=#8a6ab0\n"
    "Soil=#4a3450\n"
    "SoilDark=#2e2038\n"
    "Litter=#5a4070\n"
    "Dust=#8a78a8\n"
    "Sand=#9a7aa0\n"
    "Reed=#5a8a6a\n"
    "SwampMud=#3a4a3a\n"
    "SwampWater=#1a4a3a\n"
    "Burnt=#2e2440\n"
    "Char=#140c20\n"
    "Moss=#4ab89a\n"
    "Ash=#9a90b0\n"
    "; the habitats: walls (seven lots' colours), stone, roofs, glass, doors\n"
    "Brick=#d8dce8\n"
    "BrickDark=#a8acc4\n"
    "BrickBuff=#e8e0f0\n"
    "BrickBurnt=#8a8aa8\n"
    "Render=#f0f2f6\n"
    "Stone=#c4b8dc\n"
    "RoofTerracotta=#b8c8d8\n"
    "StoneLight=#eef0f8\n"
    "Concrete=#c8cce0\n"
    "RoofSlate=#7a86a8\n"
    "RoofFelt=#6a6888\n"
    "Rubble=#8a84a0\n"
    "Glass=#1a5a6a\n"
    "GlassGrey=#2a4a7a\n"
    "GlassDark=#3a2a6a\n"
    "DoorRed=#6a3a8a\n"
    "DoorGreen=#2a7a6a\n"
    "DoorBlue=#3a5a9a\n"
    "Wood=#7a58a8\n"
    "WoodPale=#e8e4f0\n"
    "BarkPale=#d8d0e8\n"
    "Steel=#8890a8\n"
    "Rust=#7a4a8a\n"
    "Leaf=#40c8b0\n"
    "LeafDark=#2a9a90\n"
    "LeafLight=#d0b8f0\n"
    "LeafAutumn=#e070b8\n"
    "LeafRust=#c060d0\n"
    "FlowerPale=#e8f8ff\n"
    "FlowerYellow=#d0ff80\n"
    "FlowerRed=#ff60c0\n"
    "; the water: mint, glassy\n"
    "River=#1e9a78\n"
    "RiverShallow=#3ac8a0\n"
    "Sea=#0e6a58\n"
    "SeaShallow=#2aa88a\n"
    "SeaFar=#145a48\n"
    "Foam=#d0fff0\n"
    "WaterSky=0.30\n"
    "WaterSkyColour=0.80\n"
    "WaterGlint=1.0\n"
    "RockFoam=#c8fff0\n"
    "ShoreRock=#9a88b8\n"
    "ShoreRockCool=#6a5a8a\n"
    "CliffLip=#c8b8e8\n"
    "; the effects: plasma fire, violet smoke, lilac dust, mint spray\n"
    "FxFlash=#f0fff8\n"
    "FxFire=#ff50d0\n"
    "FxEmber=#a040ff\n"
    "FxSmoke=#8a78a8\n"
    "FxSoot=#3a2a50\n"
    "FxDebris=#4a3a60\n"
    "FxRing=#c0fff0\n"
    "FxMuzzleHot=#f0fff0\n"
    "FxMuzzleWarm=#80ff90\n"
    "FxSpray=#d8fff4\n"
    "FxSplashFoam=#d0fff0\n"
    "FxFlameCore=#f0e0ff\n"
    "FxFlame=#e050ff\n"
    "FxFlameTip=#7a30ff\n"
    "FxRipple=#d0fff4\n"
    "FxRippleTrough=#0a4a3c\n"
    "FxChuteCloth=#eef2ff\n"
    "FxChuteStripe=#5ae8d8\n"
    "FxSparkHot=#f0fff0\n"
    "FxSparkWarm=#90ff60\n"
    "FxHeat0=#30105a\n"
    "FxHeat1=#6a20b0\n"
    "FxHeat2=#b040f0\n"
    "FxHeat3=#ff60e0\n"
    "FxHeat4=#ffb0f0\n"
    "FxHeat5=#fff4ff\n"
    "FxBlastDust=#8a78a8\n"
    "FxBlastDustOld=#7a7090\n"
    "FxBlastSmokeNew=#5a4a78\n"
    "FxBlastSmokeOld=#7a7098\n"
    "FxBlastSootDark=#2a2040\n"
    "FxBlastHalo=#d0a0ff\n"
    "FxBlastRingHot=#ffa0f0\n"
    "FxBlastRingDust=#a898c8\n"
    "FxFlashCore=#f8f0ff\n"
    "FxFlashSheath=#ff70e0\n"
    "FxFlashBurst=#c050ff\n"
    "FxFlashJet=#ffb0f8\n"
    "FxFlashWhite=#fcf8ff\n"
    "FxFlashGlow=#e080ff\n"
    "FxFlashKicked=#9a88b8\n"
    "FxSplashSpray=#d8fff4\n"
    "FxSplashMist=#c8f0e8\n"
    "FxFireOuter=#8a30ff\n"
    "FxFireMiddle=#e050ff\n"
    "FxFireCore=#fff0ff\n"
    "FxFireHalo=#c050ff\n"
    "FxBillowPale=#a8a0c0\n"
    "FxStreamer=#a8a0c0\n"
    "FxSmokeHang=#8a80a8\n"
    "FxSmokePill=#5a4a78\n"
    "FxSmokePillDead=#100818\n"
    "FxSmokeHurtPale=#c8c0e0\n"
    "FxSmokeHurtGrey=#5a5078\n"
    "FxSmokeHurtBlack=#201830\n"
    "FxBlastSmoke=#6a5a88\n"
    "FxBlastSoot=#241a34\n"
    "FxGunSmoke=#c0f0d8\n"
    "FxBurnSmoke=#4a3a68\n"
    "FxChar=#1a1028\n"
    "FxExhaust=#5a7a8a\n"
    "FxDust=#a090c0\n"
    "FxMud=#4a3a5a\n"
    "FxGrit=#9888b0\n"
    "FxWake=#d8fff4\n"
    "FxWakeFoam=#e0fff8\n"
    "FxDustRoad=#c0b8d8\n"
    "FxDustEarth=#a898c0\n"
    "FxDustFloor=#7a6890\n"
    "FxLeafGreen=#40d0b0\n"
    "FxLeafAutumn=#e070c0\n"
    "FxBitsBrick=#d8dce8\n"
    "FxBitsTimber=#a080d0\n"
    "FxBitsChips=#c0a0e0\n"
    "FxBitsEarth=#5a4070\n"
    "FxBitsConcrete=#b8b8d0\n"
    "FxBitsMetal=#6a7088\n"
    "TrackGrass=#241834\n"
    "TrackSwamp=#16241a\n"
    "TrackRubble=#3a3448\n"
    "Tread=#1e1430\n"
    "TreadFloor=#181028\n"
    "TreadGrit=#3a3248\n"
    "TreadWet=#0a1814\n"
    "Scorch=#1e2a34\n"
    "ScorchRich=#181e2c\n"
    "\n"
    "; The habitats are grown shells laid out in lots of two to five squares:\n"
    "; half of them clusters of domes, one to a square, the other half tube\n"
    "; halls (the game's pitched roofs) with breathing horns for chimneys,\n"
    "; and something growing on some of the domes. The pieces,\n"
    "; 3d/build_*.glb, are kept clean: PieceWeathering is off.\n"
    "[Scene3dBuildings]\n"
    "LotSizeMin=2\n"
    "LotSizeMax=5\n"
    "LotSplit=4\n"
    "FlatRoofs=3\n"
    "TankRoofs=2\n"
    "PitchedRoofs=6\n"
    "HutRoofs=2\n"
    "WallRun=4\n"
    "Storeys=2\n"
    "Doors=2\n"
    "Chimneys=2\n"
    "ChimneySmoke=0\n"
    "RoofProps=4\n"
    "RubbleSpill=0.25\n"
    "RubbleAmount=1.6\n"
    "PieceWeathering=Off\n"
    "PieceWeatheringAmount=0\n"
    "\n"
    "; The ground cover, 3d/cover_*.glb: glass filaments for grass, crystal\n"
    "; tufts, glowing bulbs, coral, fiddleheads, tube worms in the swamp,\n"
    "; puffballs, lichen, fallen crystal columns, spines and slag. Each grows\n"
    "; where the 3D view's own would, some thicker, and a few on new ground:\n"
    "; crystal shards and lichen along roads, coral in the swamp, tube worms\n"
    "; along the forests' edges.\n"
    "[Scene3dCover]\n"
    "GrassDensity=1.4\n"
    "GrassSize=1.1\n"
    "TuftDensity=1.2\n"
    "FlowerDensity=2.2\n"
    "FlowerSize=1.4\n"
    "SeedDensity=1.5\n"
    "DockDensity=1\n"
    "WeedDensity=1.3\n"
    "StoneDensity=1.5\n"
    "StoneSize=1.3\n"
    "BushDensity=1.2\n"
    "BushGrounds=Grass, Forest, Swamp\n"
    "FernDensity=1.6\n"
    "ReedDensity=1.8\n"
    "ReedGrounds=Swamp, Forest\n"
    "TussockDensity=1.4\n"
    "MossDensity=1.1\n"
    "MossGrounds=Forest, Paving, Road\n"
    "LogDensity=0.8\n"
    "StickDensity=1\n"
    "ClodDensity=1.5\n"
    "ClodGrounds=Crater, Rubble\n";

static void iniWorld(const char *skinIni) {
  FILE *f = fopen(skinIni, "a");
  if (!f) { perror(skinIni); gFailures++; return; }
  fputs(kIniWorld, f);
  fclose(f);
}

/* ------------------------------------------------------------------ */

static void makeWorld(const char *skin) {
  snprintf(gRoot, sizeof gRoot, "%s", skin);
  static const struct { int piece, variants; PieceFn fn; } kBuild[] = {
    {SCENE3D_PIECE_FACADE_BAY, 3, pieceFacade},
    {SCENE3D_PIECE_FACADE_DOOR, 2, pieceDoor},
    {SCENE3D_PIECE_CORNER_OUTER, 2, pieceCornerOuter},
    {SCENE3D_PIECE_CORNER_INNER, 1, pieceCornerInner},
    {SCENE3D_PIECE_ROOF_FLAT_MID, 3, pieceRoofFlat},
    {SCENE3D_PIECE_PARAPET_SIDE, 1, pieceParapetSide},
    {SCENE3D_PIECE_PARAPET_CORNER, 1, pieceParapetCorner},
    {SCENE3D_PIECE_ROOF_PROP, 4, pieceRoofProp},
    {SCENE3D_PIECE_ROOF_PITCH_MID, 1, pieceRoofPitch},
    {SCENE3D_PIECE_ROOF_GABLE, 1, pieceRoofGable},
    {SCENE3D_PIECE_ROOF_CHIMNEY, 2, pieceRoofChimney},
    {SCENE3D_PIECE_WALL_POST, 1, pieceWallPost},
    {SCENE3D_PIECE_WALL_END, 1, pieceWallEnd},
    {SCENE3D_PIECE_WALL_STRAIGHT, 1, pieceWallStraight},
    {SCENE3D_PIECE_WALL_CORNER, 1, pieceWallCorner},
    {SCENE3D_PIECE_WALL_T, 1, pieceWallT},
    {SCENE3D_PIECE_WALL_CROSS, 1, pieceWallCross},
    {SCENE3D_PIECE_WALL_BREACH, 2, pieceBreach},
    {SCENE3D_PIECE_WRECK_FLOOR, 2, pieceWreckFloor},
    {SCENE3D_PIECE_WRECK_WALL, 2, pieceWreckWall},
    {SCENE3D_PIECE_WRECK_INSIDE, 2, pieceWreckInside},
    {SCENE3D_PIECE_SPILL_STRIP, 2, pieceSpill},
    {SCENE3D_PIECE_RUBBLE_HEAP, 2, pieceRubbleHeap},
    {SCENE3D_PIECE_RUBBLE_WALL, 2, pieceRubbleWall},
  };
  static const struct { int kind, variants; PieceFn fn; } kCover[] = {
    {SCENE3D_COVER_GRASS, 4, coverGrass},     {SCENE3D_COVER_TUFT, 3, coverTuft},
    {SCENE3D_COVER_FLOWER, 4, coverFlower},   {SCENE3D_COVER_SEED, 3, coverSeed},
    {SCENE3D_COVER_DOCK, 2, coverDock},       {SCENE3D_COVER_WEED, 3, coverWeed},
    {SCENE3D_COVER_STONE, 5, coverStone},     {SCENE3D_COVER_BUSH, 4, coverBush},
    {SCENE3D_COVER_FERN, 3, coverFern},       {SCENE3D_COVER_REED, 4, coverReed},
    {SCENE3D_COVER_TUSSOCK, 3, coverTussock}, {SCENE3D_COVER_MOSS, 4, coverMoss},
    {SCENE3D_COVER_LOG, 3, coverLog},         {SCENE3D_COVER_STICK, 3, coverStick},
    {SCENE3D_COVER_CLOD, 3, coverClod},
  };
  gPieceFiles = gPieceTris = 0;
  for (size_t i = 0; i < sizeof kBuild / sizeof kBuild[0]; i++)
    for (int v = 0; v < kBuild[i].variants; v++) writePiece(kBuild[i].piece, v, kBuild[i].fn);
  printf("building pieces: %d files, %d triangles\n", gPieceFiles, gPieceTris);
  gPieceFiles = gPieceTris = 0;
  for (size_t i = 0; i < sizeof kCover / sizeof kCover[0]; i++)
    for (int v = 0; v < kCover[i].variants; v++)
      writePiece(SCENE3D_COVER_PIECE(kCover[i].kind), v, kCover[i].fn);
  printf("cover pieces: %d files, %d triangles\n", gPieceFiles, gPieceTris);
  writeTreesMore();
  char path[1100];
  snprintf(path, sizeof path, "%s/skin.ini", skin);
  iniWorld(path);
}
