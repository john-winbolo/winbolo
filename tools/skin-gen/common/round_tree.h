/*
 * round_tree.h: the Round tree of Andrew's Classic skins (Classic (smooth)
 * Andrew and Classic (blocky) 2 Andrew), shared by both generators.
 *
 * One tree to a forest square (TreePlanting=Single), after the five bright
 * 2x2 blocks of the classic forest tile (tile.bmp, the 16x16 tile at 48,16):
 * five upright egg-shaped crowns, each on a short near-black stump. The big
 * crown stands in the middle of the square; the four smaller ones stand
 * RT_OUT_AT from the middle, each the way its bright block lies from the
 * middle block, out near the square's edge so that they meet the crowns of
 * the next squares. A crown is RT_TALL times as tall as it is across.
 *
 * The black lines of the 2D tile: each crown darkens to near black round
 * its widest part, so that from above every crown has a thick dark rim, and
 * the ground between the crowns is the skin's near-black forest floor.
 *
 * The generator gives the vertex and triangle writers (its own vtx and
 * triOut), and tags the vertices itself (leaves, sway, settle).
 */
#ifndef ROUND_TREE_H
#define ROUND_TREE_H

#include <math.h>
#include <stdint.h>

/* The crowns' sizes, Andrew's (Dec 9): a broad middle crown that fills
 * most of the square, the outer ones nearer it, and every crown a little
 * under as tall as it is across, so the tallest stands under the game's
 * height for a tree. A generator may keep its own by defining any of these
 * before it includes this file (Classic (smooth) Andrew keeps the first
 * ones: 0.56, 0.44, 0.40 and 1.45). */
/* Across the middle crown and an outer crown, in squares. */
#ifndef RT_MID_W
#define RT_MID_W 0.90f
#endif
#ifndef RT_OUT_W
#define RT_OUT_W 0.52f
#endif
/* How far each outer crown's middle is from the square's middle. */
#ifndef RT_OUT_AT
#define RT_OUT_AT 0.30f
#endif
/* A crown's height over its width. */
#ifndef RT_TALL
#define RT_TALL 0.98f
#endif
/* The stumps: their height, and their width over their crown's width. The
 * crown's foot is RT_STUMP_SHOW over the ground, so a little of each stump
 * goes up inside its crown. */
#define RT_STUMP_H 0.15f
#define RT_STUMP_SHOW 0.12f
#define RT_STUMP_W 0.2f
#define RT_STUMP_SIDES 4
#define RT_STUMP_RGB 0x16120cu
/* Faces round a crown and bands from bottom to top: the middle crown, the
 * outer ones, and each in the far crown (which has no stumps). Each crown
 * makes seg * (2 * stacks - 2) triangles: 64 + 4 * 36 + 5 stumps * 8 = 248
 * for the whole tree (at most 256), 24 + 4 * 20 = 104 for the far crown (at
 * most 128). */
#define RT_MID_SEG 8
#define RT_MID_STACKS 5
#define RT_OUT_SEG 6
#define RT_OUT_STACKS 4
#define RT_FAR_MID_SEG 6
#define RT_FAR_OUT_SEG 5
#define RT_FAR_STACKS 3
/* How far a crown's normals are tipped up (see rtCrown). */
#define RT_LIFT 0.6f
/* The far crown is a little inside the whole tree. */
#define RT_FAR_IN 0.96f

/* A vertex at (x, y, z) with normal n and colour rgb (0xrrggbb): its index. */
typedef uint32_t (*RtVtx)(float x, float y, float z, float nx, float ny, float nz, uint32_t rgb);
/* A triangle, which the writer winds to face the way its normals point. */
typedef void (*RtTri)(uint32_t a, uint32_t b, uint32_t c);

/* The ways the four outer bright blocks lie from the middle one, in the
 * tile's pixels (x east, y south): from (8,8) to (5,3), (13,5), (3,11) and
 * (11,13). */
static const float kRtWay[4][2] = {{-3, -5}, {5, -3}, {-5, 3}, {3, 5}};
/* The middle crown's green, darker so that the crowns read apart, and each
 * outer crown's, a little different from its neighbours'. */
static const uint32_t kRtMid = 0x1a8a2e;
static const uint32_t kRtGreen[4] = {0x26a832, 0x2aac36, 0x22a030, 0x2eb038};

static uint32_t rtShade(uint32_t rgb, float f) {
  uint32_t out = 0;
  for (int s = 16; s >= 0; s -= 8) {
    float c = (float)((rgb >> s) & 255) * f;
    if (c < 0) c = 0;
    if (c > 255) c = 255;
    out |= (uint32_t)(c + 0.5f) << s;
  }
  return out;
}

/* An upright egg-shaped crown about (cx, cy, cz): radius r across, ry up;
 * seg faces round, stacks bands from pole to pole, smooth normals. Its
 * colour h is lighter on top and darkens to near black round its widest
 * part and under it: the dark rim. */
static void rtCrown(RtVtx vtx, RtTri tri, float cx, float cy, float cz, float r, float ry, int seg, int stacks,
                    uint32_t h) {
  uint32_t id[8][12];
  const float pi = 3.14159265f;
  for (int j = 0; j <= stacks; j++) {
    float a = pi * j / stacks; /* 0 at the top */
    float ny = cosf(a), ring = sinf(a);
    /* bright on top, near black from just above the widest part down */
    float up = ny < 0 ? 0 : ny;
    float lit = 0.15f + 0.95f * sqrtf(up > 0.8f ? 1 : up / 0.8f);
    uint32_t c = rtShade(h, lit);
    for (int i = 0; i <= seg; i++) {
      float b = 2 * pi * i / seg + pi / seg;
      float nx = ring * cosf(b), nz = ring * sinf(b);
      /* the sphere's normal tipped up by RT_LIFT, so that the sun lights
       * the crown out to near its rim and from above it reads as wide as
       * it is (an upright crown's own normals face the side and go dark) */
      id[j][i] = vtx(cx + r * nx, cy + ry * ny, cz + r * nz, nx, ny + RT_LIFT, nz, c);
    }
  }
  for (int j = 0; j < stacks; j++)
    for (int i = 0; i < seg; i++) {
      if (j > 0) tri(id[j][i], id[j][i + 1], id[j + 1][i + 1]);          /* none at the top pole */
      if (j < stacks - 1) tri(id[j][i], id[j + 1][i + 1], id[j + 1][i]); /* nor the bottom */
    }
}

/* A stump of RT_STUMP_SIDES sides about (cx, cz), w across: sides only (its
 * foot is on the ground and its top inside the crown). */
static void rtStump(RtVtx vtx, RtTri tri, float cx, float cz, float w) {
  const float pi = 3.14159265f;
  float r = w / 2;
  for (int i = 0; i < RT_STUMP_SIDES; i++) {
    float a0 = 2 * pi * i / RT_STUMP_SIDES + pi / 4, a1 = 2 * pi * (i + 1) / RT_STUMP_SIDES + pi / 4;
    float am = (a0 + a1) / 2;
    float nx = cosf(am), nz = sinf(am);
    uint32_t p = vtx(cx + r * cosf(a0), 0, cz + r * sinf(a0), nx, 0, nz, RT_STUMP_RGB);
    uint32_t q = vtx(cx + r * cosf(a1), 0, cz + r * sinf(a1), nx, 0, nz, RT_STUMP_RGB);
    uint32_t s = vtx(cx + r * cosf(a1), RT_STUMP_H, cz + r * sinf(a1), nx, 0, nz, RT_STUMP_RGB);
    uint32_t t = vtx(cx + r * cosf(a0), RT_STUMP_H, cz + r * sinf(a0), nx, 0, nz, RT_STUMP_RGB);
    tri(p, q, s);
    tri(p, s, t);
  }
}

/* The whole tree, or (distant: "far" is a Windows macro) its far crown: the
 * same crowns with fewer faces, a little inside them, and no stumps. */
static void roundTreeBuild(int distant, RtVtx vtx, RtTri tri) {
  float in = distant ? RT_FAR_IN : 1.0f;
  float mh = RT_MID_W * RT_TALL, oh = RT_OUT_W * RT_TALL;
  rtCrown(vtx, tri, 0, RT_STUMP_SHOW + mh / 2, 0, RT_MID_W / 2 * in, mh / 2 * in, distant ? RT_FAR_MID_SEG : RT_MID_SEG,
          distant ? RT_FAR_STACKS : RT_MID_STACKS, kRtMid);
  if (!distant) rtStump(vtx, tri, 0, 0, RT_MID_W * RT_STUMP_W);
  for (int k = 0; k < 4; k++) {
    float l = sqrtf(kRtWay[k][0] * kRtWay[k][0] + kRtWay[k][1] * kRtWay[k][1]);
    float x = RT_OUT_AT * kRtWay[k][0] / l, z = RT_OUT_AT * kRtWay[k][1] / l;
    rtCrown(vtx, tri, x, RT_STUMP_SHOW + oh / 2, z, RT_OUT_W / 2 * in, oh / 2 * in, distant ? RT_FAR_OUT_SEG : RT_OUT_SEG,
            distant ? RT_FAR_STACKS : RT_OUT_STACKS, kRtGreen[k]);
    if (!distant) rtStump(vtx, tri, x, z, RT_OUT_W * RT_STUMP_W);
  }
}

#endif
