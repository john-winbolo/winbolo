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
 *Name:          Scene3D glTF
 *Filename:      scene3d_gltf.c
 *Purpose:
 *  Writes a Scene3dMesh as a glTF 2.0 binary file. See
 *  scene3d_gltf.h for what the file holds.
 *
 *  The file is a 12-byte header (magic "glTF", version 2,
 *  total length), a JSON chunk padded with spaces to four
 *  bytes, and a BIN chunk padded with zeroes to four bytes.
 *  Every attribute and index list of every part is its own
 *  buffer view, each starting on four bytes. Numbers are
 *  written little-endian as the machine holds them, which
 *  every platform the game builds for does.
 *********************************************************/

#include "scene3d_gltf.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scene3d_mesh.h"

const uint8_t kScene3dGltfTeamColour[4] = { 214, 50, 40, 255 };

/* glTF's numbers for what it stores. */
#define GLTF_FLOAT          5126
#define GLTF_UNSIGNED_BYTE  5121
#define GLTF_UNSIGNED_INT   5125
#define GLTF_ARRAY_BUFFER   34962
#define GLTF_ELEMENT_BUFFER 34963
#define GLTF_TRIANGLES      4

/* Room for a part's name. */
#define GLTF_NAME_SIZE 128

#define GLB_MAGIC     0x46546C67u /* "glTF" */
#define GLB_VERSION   2u
#define GLB_CHUNK_JSON 0x4E4F534Au /* "JSON" */
#define GLB_CHUNK_BIN  0x004E4942u /* "BIN\0" */

void scene3dGltfBufferInit(Scene3dGltfBuffer *b) {
  b->data = NULL;
  b->size = 0;
  b->cap = 0;
}

void scene3dGltfBufferFree(Scene3dGltfBuffer *b) {
  free(b->data);
  scene3dGltfBufferInit(b);
}

static bool bufferRoom(Scene3dGltfBuffer *b, size_t extra) {
  size_t want = b->size + extra, cap;
  uint8_t *grown;
  if (want <= b->cap) return true;
  cap = b->cap < 1024 ? 1024 : b->cap;
  while (cap < want) cap *= 2;
  grown = (uint8_t *)realloc(b->data, cap);
  if (grown == NULL) return false;
  b->data = grown;
  b->cap = cap;
  return true;
}

static bool bufferAdd(Scene3dGltfBuffer *b, const void *bytes, size_t n) {
  if (!bufferRoom(b, n)) return false;
  if (n > 0) memcpy(b->data + b->size, bytes, n);
  b->size += n;
  return true;
}

static bool bufferAddU32(Scene3dGltfBuffer *b, uint32_t v) {
  uint8_t le[4];
  le[0] = (uint8_t)(v & 0xFFu);
  le[1] = (uint8_t)((v >> 8) & 0xFFu);
  le[2] = (uint8_t)((v >> 16) & 0xFFu);
  le[3] = (uint8_t)((v >> 24) & 0xFFu);
  return bufferAdd(b, le, 4);
}

static bool bufferPad(Scene3dGltfBuffer *b, uint8_t fill) {
  while (b->size % 4 != 0) {
    if (!bufferAdd(b, &fill, 1)) return false;
  }
  return true;
}

/* ---- shades of the team colour ---- */

void scene3dGltfShadeApply(const Scene3dGltfShade *shade,
                           const uint8_t team[4], uint8_t out[4]) {
  float to;
  int c;
  if (shade->kind == SCENE3D_GLTF_SHADE_SAME) {
    out[0] = team[0];
    out[1] = team[1];
    out[2] = team[2];
    return;
  }
  to = shade->kind == SCENE3D_GLTF_SHADE_LIGHT ? 255.0f : 0.0f;
  /* As scene3d_models.c mixes a colour towards white or black. */
  for (c = 0; c < 3; c++) {
    out[c] = (uint8_t)((float)team[c] + (to - (float)team[c]) * shade->amount +
                       0.5f);
  }
}

void scene3dGltfTeamFree(Scene3dGltfTeam *team) {
  free(team->vertShade);
  memset(team, 0, sizeof(*team));
}

/* Colours the team colour is tried in: the darkest and lightest there are,
 * and some with their channels far apart, so that no two shades give the
 * same colours for all of them. */
static const uint8_t kTryColours[][4] = {
  { 0, 0, 0, 255 },      { 255, 255, 255, 255 }, { 200, 40, 90, 255 },
  { 17, 230, 123, 255 }, { 90, 90, 250, 255 },   { 128, 128, 128, 255 },
  { 1, 254, 77, 255 },   { 61, 7, 179, 255 }
};
#define TRY_COLOURS ((int)(sizeof(kTryColours) / sizeof(kTryColours[0])))
/* All the builds the shade must match: kTryColours and the colour asked
 * for. */
#define BUILDS (TRY_COLOURS + 1)

/* Whether every build's vertex v is the shade of that build's colour. */
static bool shadeFits(const Scene3dGltfShade *shade, Scene3dMesh *const *mesh,
                      const uint8_t (*colour)[4], uint32_t v) {
  int b;
  for (b = 0; b < BUILDS; b++) {
    uint8_t want[4];
    const uint8_t *got = mesh[b]->verts[v].rgba;
    scene3dGltfShadeApply(shade, colour[b], want);
    if (want[0] != got[0] || want[1] != got[1] || want[2] != got[2]) {
      return false;
    }
  }
  return true;
}

/* The shade every build's vertex v is, or false for none. */
static bool findShade(Scene3dGltfShade *shade, Scene3dMesh *const *mesh,
                      const uint8_t (*colour)[4], uint32_t v) {
  int kind, k, round;
  shade->kind = SCENE3D_GLTF_SHADE_SAME;
  shade->thousandths = 0;
  shade->amount = 0.0f;
  if (shadeFits(shade, mesh, colour, v)) return true;
  /* Whole hundredths first, which is how the builders write them, then
     thousandths. The float k / 1000 is the nearest float to k thousandths,
     which is the float the literal is. */
  for (round = 0; round < 2; round++) {
    for (k = 1; k < 1000; k++) {
      if ((k % 10 == 0) != (round == 0)) continue;
      for (kind = SCENE3D_GLTF_SHADE_LIGHT; kind <= SCENE3D_GLTF_SHADE_DARK;
           kind++) {
        shade->kind = kind;
        shade->thousandths = k;
        shade->amount = (float)k / 1000.0f;
        if (shadeFits(shade, mesh, colour, v)) return true;
      }
    }
  }
  return false;
}

/* Everything of two vertices but their red, green and blue, bit for bit. */
static bool sameButColour(const Scene3dVertex *a, const Scene3dVertex *b) {
  return memcmp(a->pos, b->pos, sizeof(a->pos)) == 0 &&
         memcmp(a->normal, b->normal, sizeof(a->normal)) == 0 &&
         memcmp(a->uv, b->uv, sizeof(a->uv)) == 0 &&
         memcmp(a->tag, b->tag, sizeof(a->tag)) == 0 && a->rgba[3] == b->rgba[3];
}

bool scene3dGltfFindTeam(Scene3dGltfTeam *team, Scene3dMesh *out,
                         Scene3dGltfBuilder build, void *ctx,
                         const uint8_t colour[4]) {
  Scene3dMesh tries[TRY_COLOURS];
  Scene3dMesh *mesh[BUILDS];
  uint8_t colours[BUILDS][4];
  bool ok = true;
  uint32_t v;
  int b;

  memset(team, 0, sizeof(*team));
  if (colour == NULL) colour = kScene3dGltfTeamColour;
  memcpy(team->colour, colour, 4);
  scene3dMeshClear(out);
  if (!build(out, colour, ctx) || out->vertCount == 0) return false;
  mesh[0] = out;
  memcpy(colours[0], colour, 4);
  for (b = 0; b < TRY_COLOURS; b++) {
    scene3dMeshInit(&tries[b]);
    mesh[b + 1] = &tries[b];
    memcpy(colours[b + 1], kTryColours[b], 4);
  }
  for (b = 0; b < TRY_COLOURS && ok; b++) {
    ok = build(&tries[b], kTryColours[b], ctx) &&
         tries[b].vertCount == out->vertCount &&
         tries[b].indexCount == out->indexCount &&
         memcmp(tries[b].indices, out->indices,
                out->indexCount * sizeof(uint32_t)) == 0;
  }
  team->vertShade = ok ? (int8_t *)malloc(out->vertCount) : NULL;
  ok = ok && team->vertShade != NULL;
  if (ok) team->vertCount = out->vertCount;
  for (v = 0; ok && v < out->vertCount; v++) {
    bool varies = false;
    Scene3dGltfShade shade;
    int s;
    team->vertShade[v] = -1;
    for (b = 1; b < BUILDS && ok; b++) {
      ok = sameButColour(&mesh[b]->verts[v], &out->verts[v]);
      if (memcmp(mesh[b]->verts[v].rgba, out->verts[v].rgba, 3) != 0) {
        varies = true;
      }
    }
    if (!ok || !varies) continue;
    ok = findShade(&shade, mesh, (const uint8_t (*)[4])colours, v);
    for (s = 0; ok && s < team->shadeCount; s++) {
      if (team->shade[s].kind == shade.kind &&
          team->shade[s].thousandths == shade.thousandths) {
        break;
      }
    }
    if (ok && s == team->shadeCount) {
      ok = team->shadeCount < SCENE3D_GLTF_SHADES_MAX;
      if (ok) team->shade[team->shadeCount++] = shade;
    }
    if (ok) team->vertShade[v] = (int8_t)s;
  }
  for (b = 0; b < TRY_COLOURS; b++) scene3dMeshFree(&tries[b]);
  if (!ok) scene3dGltfTeamFree(team);
  return ok;
}

typedef struct ModelBuild {
  Scene3dModelKind kind;
  int              param;
} ModelBuild;

static bool buildModel(Scene3dMesh *out, const uint8_t colour[4], void *ctx) {
  const ModelBuild *m = (const ModelBuild *)ctx;
  return scene3dModelBuild(out, m->kind, m->param, colour);
}

bool scene3dGltfFindTeamOfModel(Scene3dGltfTeam *team, Scene3dMesh *out,
                                Scene3dModelKind kind, int param,
                                const uint8_t colour[4]) {
  ModelBuild m;
  m.kind = kind;
  m.param = param;
  return scene3dGltfFindTeam(team, out, buildModel, &m, colour);
}

/* ---- parts ---- */

/* What a vertex is, which picks its part. Two vertices are in one part when
 * every field is the same. */
typedef struct PartKey {
  int  material;   /* SCENE3D_MATERIAL_* */
  int  side;       /* a track's: 0 not a track, 1 left, 2 right */
  int  shade;      /* index into the team's shades, or -1 */
  bool byTag;      /* the material is named in tag[0] */
  bool hasTag;     /* the tag is anything but SCENE3D_TAG_NONE, 0 */
  bool noNormal;   /* a tagged vertex with the zero normal */
  bool textured;
} PartKey;

typedef struct Part {
  PartKey  key;
  uint32_t vertCount;
  uint32_t triCount;
  uint32_t firstVert; /* where its vertices start in the grouped order */
  uint32_t material;  /* index into the file's materials */
  bool     seeThrough;
} Part;

/* What a mesh is cut into: its parts in order, each vertex's part and place
 * in it, and the materials the parts name. */
typedef struct Cut {
  Part     *part;
  uint32_t  partCount;
  uint32_t *partOf;  /* by vertex */
  uint32_t *localOf; /* by vertex: its index within its part */
  uint32_t *order;   /* the mesh's vertex at each place in the grouped order */
  char    (*matName)[GLTF_NAME_SIZE];
  uint32_t *matPart; /* a part that names each material */
  uint32_t  matCount;
} Cut;

static void cutFree(Cut *c) {
  free(c->part);
  free(c->partOf);
  free(c->localOf);
  free(c->order);
  free(c->matName);
  free(c->matPart);
  memset(c, 0, sizeof(*c));
}

static bool sameBits(float a, float b) { return memcmp(&a, &b, sizeof(a)) == 0; }

static float normalLength(const Scene3dVertex *v) {
  return sqrtf(v->normal[0] * v->normal[0] + v->normal[1] * v->normal[1] +
               v->normal[2] * v->normal[2]);
}

static void keyOf(PartKey *k, const Scene3dVertex *v, int shade) {
  memset(k, 0, sizeof(*k));
  k->byTag = SCENE3D_VERTEX_NAMED(v);
  k->hasTag = !sameBits(v->tag[0], SCENE3D_TAG_NONE) || !sameBits(v->tag[1], 0.0f);
  if (k->byTag) {
    /* As the drawer reads it, with any leaf anchor taken off. */
    float named = floorf(v->tag[0] + 0.5f);
    k->material = (int)(named - SCENE3D_LEAF_ANCHOR_STEP *
                                    floorf(named / SCENE3D_LEAF_ANCHOR_STEP));
    k->noNormal = v->normal[0] == 0.0f && v->normal[1] == 0.0f &&
                  v->normal[2] == 0.0f;
  } else {
    k->material = (int)floorf(normalLength(v) + 0.5f);
  }
  if (k->byTag && k->material == (int)SCENE3D_MATERIAL_TRACK) {
    /* The drawer runs a track by the left track's motion where x < 0. */
    k->side = v->pos[0] < 0.0f ? 1 : 2;
  }
  k->shade = shade;
  k->textured = !(sameBits(v->uv[0], SCENE3D_UV_NONE) &&
                  sameBits(v->uv[1], SCENE3D_UV_NONE));
}

static bool keySame(const PartKey *a, const PartKey *b) {
  return a->material == b->material && a->side == b->side &&
         a->shade == b->shade && a->byTag == b->byTag &&
         a->hasTag == b->hasTag && a->noNormal == b->noNormal &&
         a->textured == b->textured;
}

static const char *materialName(int material, int side) {
  static const char *const kNames[] = {
    "unlit",  "plain",      "water",  "ground", "masonry", "swamp",
    "rock",   "glow",       "track",  "leaves", "flag",    "gun",
    "bow_wave", "leaves_far", "facing", "canopy", "tuft",  "paving",
    "foam"
  };
  if (material == (int)SCENE3D_MATERIAL_TRACK && side != 0) {
    return side == 1 ? "track_left" : "track_right";
  }
  if (material >= 0 &&
      material < (int)(sizeof(kNames) / sizeof(kNames[0]))) {
    return kNames[material];
  }
  return NULL;
}

/* The colour part of a name: "team", "team_light_34", "team_dark_16_5". */
static void shadeName(char *out, size_t size, const Scene3dGltfShade *s) {
  const char *way;
  if (s->kind == SCENE3D_GLTF_SHADE_SAME) {
    snprintf(out, size, "team");
    return;
  }
  way = s->kind == SCENE3D_GLTF_SHADE_LIGHT ? "light" : "dark";
  if (s->thousandths % 10 == 0) {
    snprintf(out, size, "team_%s_%02u", way, (unsigned)(s->thousandths / 10) % 100u);
  } else {
    snprintf(out, size, "team_%s_%02u_%u", way,
             (unsigned)(s->thousandths / 10) % 100u,
             (unsigned)(s->thousandths % 10));
  }
}

static void partName(char out[GLTF_NAME_SIZE], const PartKey *k,
                     const Scene3dGltfTeam *team) {
  char base[GLTF_NAME_SIZE / 4], colour[GLTF_NAME_SIZE / 2];
  const char *named = materialName(k->material, k->side);
  if (named != NULL) {
    snprintf(base, sizeof(base), "%s", named);
  } else {
    snprintf(base, sizeof(base), "material_%d", k->material);
  }
  colour[0] = '\0';
  if (k->shade >= 0) shadeName(colour, sizeof(colour), &team->shade[k->shade]);
  if (colour[0] != '\0' && k->material == (int)SCENE3D_MATERIAL_PLAIN &&
      k->side == 0) {
    snprintf(out, GLTF_NAME_SIZE, "%s", colour);
  } else if (colour[0] != '\0') {
    snprintf(out, GLTF_NAME_SIZE, "%s_%s", base, colour);
  } else {
    snprintf(out, GLTF_NAME_SIZE, "%s", base);
  }
  if (k->noNormal) {
    size_t at = strlen(out);
    snprintf(out + at, GLTF_NAME_SIZE - at, "_no_normal");
  }
}

static bool cutMesh(Cut *c, const Scene3dMesh *m, const Scene3dGltfTeam *team) {
  uint32_t i, p, cap = 8, matCap = 8;
  uint32_t *fill = NULL;

  memset(c, 0, sizeof(*c));
  if (m->vertCount == 0 || m->indexCount == 0 || m->indexCount % 3 != 0) {
    return false;
  }
  if (team != NULL && (team->vertShade == NULL ||
                       team->vertCount != m->vertCount)) {
    return false;
  }
  c->part = (Part *)malloc(cap * sizeof(Part));
  c->partOf = (uint32_t *)malloc(m->vertCount * sizeof(uint32_t));
  c->localOf = (uint32_t *)malloc(m->vertCount * sizeof(uint32_t));
  c->order = (uint32_t *)malloc(m->vertCount * sizeof(uint32_t));
  c->matName = (char (*)[GLTF_NAME_SIZE])malloc(matCap * sizeof(*c->matName));
  c->matPart = (uint32_t *)malloc(matCap * sizeof(uint32_t));
  if (c->part == NULL || c->partOf == NULL || c->localOf == NULL ||
      c->order == NULL || c->matName == NULL || c->matPart == NULL) {
    cutFree(c);
    return false;
  }

  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    PartKey k;
    keyOf(&k, v, team != NULL ? team->vertShade[i] : -1);
    for (p = 0; p < c->partCount; p++) {
      if (keySame(&c->part[p].key, &k)) break;
    }
    if (p == c->partCount) {
      if (c->partCount == cap) {
        Part *grown = (Part *)realloc(c->part, cap * 2 * sizeof(Part));
        if (grown == NULL) {
          cutFree(c);
          return false;
        }
        c->part = grown;
        cap *= 2;
      }
      memset(&c->part[p], 0, sizeof(Part));
      c->part[p].key = k;
      c->partCount++;
    }
    c->partOf[i] = p;
    c->localOf[i] = c->part[p].vertCount++;
    if (v->rgba[3] < 255) c->part[p].seeThrough = true;
  }

  /* Every corner of a triangle must be in its first corner's part. */
  for (i = 0; i < m->indexCount; i += 3) {
    uint32_t a = m->indices[i], b = m->indices[i + 1], d = m->indices[i + 2];
    if (a >= m->vertCount || b >= m->vertCount || d >= m->vertCount ||
        c->partOf[a] != c->partOf[b] || c->partOf[a] != c->partOf[d]) {
      cutFree(c);
      return false;
    }
    c->part[c->partOf[a]].triCount++;
  }

  /* The grouped order. */
  fill = (uint32_t *)malloc(c->partCount * sizeof(uint32_t));
  if (fill == NULL) {
    cutFree(c);
    return false;
  }
  for (p = 0, i = 0; p < c->partCount; p++) {
    c->part[p].firstVert = i;
    fill[p] = i;
    i += c->part[p].vertCount;
  }
  for (i = 0; i < m->vertCount; i++) c->order[fill[c->partOf[i]]++] = i;
  free(fill);

  /* Materials by name, which parts that differ only in how their vertices
     are stored share. */
  for (p = 0; p < c->partCount; p++) {
    char name[GLTF_NAME_SIZE];
    uint32_t n;
    partName(name, &c->part[p].key, team);
    for (n = 0; n < c->matCount; n++) {
      if (strcmp(c->matName[n], name) == 0) break;
    }
    if (n == c->matCount) {
      if (c->matCount == matCap) {
        char (*grownName)[GLTF_NAME_SIZE] =
            (char (*)[GLTF_NAME_SIZE])realloc(c->matName, matCap * 2 * sizeof(*c->matName));
        uint32_t *grownPart;
        if (grownName == NULL) {
          cutFree(c);
          return false;
        }
        c->matName = grownName;
        grownPart = (uint32_t *)realloc(c->matPart, matCap * 2 * sizeof(uint32_t));
        if (grownPart == NULL) {
          cutFree(c);
          return false;
        }
        c->matPart = grownPart;
        matCap *= 2;
      }
      memcpy(c->matName[n], name, sizeof(name));
      c->matPart[n] = p;
      c->matCount++;
    }
    c->part[p].material = n;
  }
  return true;
}

/* ---- the normal each vertex is written with ---- */

/* A float u with u * k == want exactly, as close to want / k as there is
 * one; false where none is near. k is 1 or more. */
static bool scaledExactly(float want, float k, float *u) {
  float at = want / k, lo = at, hi = at;
  int i;
  if (at * k == want) {
    *u = at;
    return true;
  }
  for (i = 0; i < 8; i++) {
    lo = nextafterf(lo, -INFINITY);
    hi = nextafterf(hi, INFINITY);
    if (lo * k == want) {
      *u = lo;
      return true;
    }
    if (hi * k == want) {
      *u = hi;
      return true;
    }
  }
  return false;
}

/* The direction of triangle t of m, unit length, or false where it has
 * none. */
static bool triangleNormal(const Scene3dMesh *m, uint32_t t, float n[3]) {
  const float *p0 = m->verts[m->indices[t * 3]].pos;
  const float *p1 = m->verts[m->indices[t * 3 + 1]].pos;
  const float *p2 = m->verts[m->indices[t * 3 + 2]].pos;
  float e1[3], e2[3], len;
  int c;
  for (c = 0; c < 3; c++) {
    e1[c] = p1[c] - p0[c];
    e2[c] = p2[c] - p0[c];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (!(len > 1e-20f)) return false;
  for (c = 0; c < 3; c++) n[c] /= len;
  return true;
}

/* Fills out with the NORMAL of every vertex, three floats each, by the
 * mesh's own index. False where a normal cannot be carried exactly. */
static bool fileNormals(float *out, const Scene3dMesh *m, const Cut *c) {
  uint32_t i, t;
  /* Where a vertex has no normal of its own, the first triangle it is in
     gives it one, for a viewer; the reader puts the zero normal back. */
  for (i = 0; i < m->vertCount; i++) {
    out[i * 3] = 0.0f;
    out[i * 3 + 1] = 1.0f;
    out[i * 3 + 2] = 0.0f;
  }
  for (t = m->indexCount / 3; t-- > 0;) {
    float n[3];
    int k;
    if (!triangleNormal(m, t, n)) continue;
    for (k = 0; k < 3; k++) {
      uint32_t v = m->indices[t * 3 + (uint32_t)k];
      memcpy(&out[v * 3], n, sizeof(n));
    }
  }
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    const PartKey *k = &c->part[c->partOf[i]].key;
    float len = normalLength(v);
    int a;
    if (k->byTag) {
      if (!k->noNormal) memcpy(&out[i * 3], v->normal, sizeof(v->normal));
    } else if (k->material == 0) {
      /* Unlit: NORMAL times 0. A normal too short to be anything else but
         not zero keeps its own direction. */
      if (len > 1e-20f) {
        for (a = 0; a < 3; a++) out[i * 3 + (uint32_t)a] = v->normal[a] / len;
      }
    } else {
      for (a = 0; a < 3; a++) {
        if (!scaledExactly(v->normal[a], (float)k->material,
                           &out[i * 3 + (uint32_t)a])) {
          return false;
        }
      }
    }
  }
  return true;
}

/* ---- the JSON ---- */

typedef struct Text {
  char  *s;
  size_t len, cap;
  bool   ok;
} Text;

static void textf(Text *t, const char *fmt, ...) {
  va_list ap;
  int need;
  if (!t->ok) return;
  va_start(ap, fmt);
  need = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (need < 0) {
    t->ok = false;
    return;
  }
  if (t->len + (size_t)need + 1 > t->cap) {
    size_t cap = t->cap < 4096 ? 4096 : t->cap;
    char *grown;
    while (cap < t->len + (size_t)need + 1) cap *= 2;
    grown = (char *)realloc(t->s, cap);
    if (grown == NULL) {
      t->ok = false;
      return;
    }
    t->s = grown;
    t->cap = cap;
  }
  va_start(ap, fmt);
  vsnprintf(t->s + t->len, (size_t)need + 1, fmt, ap);
  va_end(ap);
  t->len += (size_t)need;
}

/* The shortest text that reads back as f exactly. */
static void floatText(Text *t, float f) {
  char s[40];
  int digits;
  if (!isfinite(f)) {
    t->ok = false;
    return;
  }
  for (digits = 6; digits <= 9; digits++) {
    snprintf(s, sizeof(s), "%.*g", digits, (double)f);
    if (strtof(s, NULL) == f) break;
  }
  /* JSON takes a point whatever the C locale prints. */
  {
    char *comma = strchr(s, ',');
    if (comma != NULL) *comma = '.';
  }
  textf(t, "%s", s);
}

/* A name as a JSON string. Names are the writer's own or the caller's. */
static void stringText(Text *t, const char *s) {
  textf(t, "\"");
  for (; *s != '\0'; s++) {
    unsigned char ch = (unsigned char)*s;
    if (ch == '"' || ch == '\\') {
      textf(t, "\\%c", ch);
    } else if (ch < 0x20) {
      textf(t, "\\u%04x", ch);
    } else {
      textf(t, "%c", ch);
    }
  }
  textf(t, "\"");
}

/* What one accessor is, written into the JSON once the BIN is laid out. */
typedef struct View {
  uint32_t offset, length, count;
  int      componentType;
  const char *type;
  bool     normalized;
  bool     indices;
  bool     bounds;
  float    lo[3], hi[3];
} View;

bool scene3dGltfWrite(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team, const char *name) {
  Scene3dGltfBuffer bin;
  Cut c;
  Text json;
  View *view = NULL;
  float *normals = NULL;
  uint32_t viewCount = 0, p, i, n;
  bool ok;

  if (out == NULL || m == NULL) return false;
  out->size = 0;
  if (name == NULL) name = "model";
  if (!cutMesh(&c, m, team)) return false;
  scene3dGltfBufferInit(&bin);
  memset(&json, 0, sizeof(json));
  json.ok = true;
  /* At most POSITION, NORMAL, COLOR_0, TEXCOORD_0, _TAG and indices. */
  view = (View *)calloc((size_t)c.partCount * 6u, sizeof(View));
  normals = (float *)malloc((size_t)m->vertCount * 3u * sizeof(float));
  ok = view != NULL && normals != NULL && fileNormals(normals, m, &c);

  /* The BIN chunk: each part's attributes and then its indices. */
  for (p = 0; ok && p < c.partCount; p++) {
    const Part *part = &c.part[p];
    const uint32_t *order = c.order + part->firstVert;
    int attr;
    for (attr = 0; attr < 5 && ok; attr++) {
      View *w;
      if (attr == 3 && !part->key.textured) continue;
      if (attr == 4 && !part->key.hasTag) continue;
      w = &view[viewCount++];
      w->offset = (uint32_t)bin.size;
      w->count = part->vertCount;
      w->componentType = attr == 2 ? GLTF_UNSIGNED_BYTE : GLTF_FLOAT;
      w->type = attr <= 1 ? "VEC3" : attr == 2 ? "VEC4" : "VEC2";
      w->normalized = attr == 2;
      w->bounds = attr == 0;
      for (i = 0; i < part->vertCount && ok; i++) {
        const Scene3dVertex *v = &m->verts[order[i]];
        switch (attr) {
          case 0:
            ok = bufferAdd(&bin, v->pos, sizeof(v->pos));
            for (n = 0; n < 3; n++) {
              if (!isfinite(v->pos[n])) ok = false;
              if (i == 0 || v->pos[n] < w->lo[n]) w->lo[n] = v->pos[n];
              if (i == 0 || v->pos[n] > w->hi[n]) w->hi[n] = v->pos[n];
            }
            break;
          case 1:
            ok = bufferAdd(&bin, &normals[order[i] * 3], 3 * sizeof(float));
            break;
          case 2:
            ok = bufferAdd(&bin, v->rgba, 4);
            break;
          case 3:
            ok = bufferAdd(&bin, v->uv, sizeof(v->uv));
            break;
          default:
            ok = bufferAdd(&bin, v->tag, sizeof(v->tag));
            break;
        }
      }
      w->length = (uint32_t)bin.size - w->offset;
      ok = ok && bufferPad(&bin, 0);
    }
    if (ok) {
      View *w = &view[viewCount++];
      w->offset = (uint32_t)bin.size;
      w->count = part->triCount * 3u;
      w->componentType = GLTF_UNSIGNED_INT;
      w->type = "SCALAR";
      w->indices = true;
      for (i = 0; i < m->indexCount && ok; i += 3) {
        if (c.partOf[m->indices[i]] != p) continue;
        for (n = 0; n < 3 && ok; n++) {
          ok = bufferAddU32(&bin, c.localOf[m->indices[i + n]]);
        }
      }
      w->length = (uint32_t)bin.size - w->offset;
    }
  }

  /* The JSON chunk. */
  textf(&json, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"WinBolo "
               "scene3d_gltf\",\"extras\":{\"winbolo_model\":1,\"units\":\"map "
               "squares\",\"up\":\"+y\",\"front\":\"-z\"");
  if (team != NULL) {
    textf(&json, ",\"team\":[%d,%d,%d]", team->colour[0], team->colour[1],
          team->colour[2]);
  }
  textf(&json, "}}");
  for (n = 0; n < c.matCount; n++) {
    if (c.part[c.matPart[n]].key.material == 0) {
      textf(&json, ",\"extensionsUsed\":[\"KHR_materials_unlit\"]");
      break;
    }
  }
  textf(&json, ",\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":");
  stringText(&json, name);
  textf(&json, ",\"mesh\":0}],\"meshes\":[{\"name\":");
  stringText(&json, name);
  textf(&json, ",\"primitives\":[");
  for (p = 0, i = 0; p < c.partCount; p++) {
    const Part *part = &c.part[p];
    uint32_t a = i;
    textf(&json, "%s{\"attributes\":{\"POSITION\":%u,\"NORMAL\":%u,"
                 "\"COLOR_0\":%u",
          p == 0 ? "" : ",", a, a + 1, a + 2);
    a += 3;
    if (part->key.textured) textf(&json, ",\"TEXCOORD_0\":%u", a++);
    if (part->key.hasTag) textf(&json, ",\"_TAG\":%u", a++);
    textf(&json, "},\"indices\":%u,\"material\":%u,\"mode\":%d}", a,
          part->material, GLTF_TRIANGLES);
    i = a + 1;
  }
  textf(&json, "]}],\"materials\":[");
  for (n = 0; n < c.matCount; n++) {
    const Part *part = &c.part[c.matPart[n]];
    bool see = false, unlit = part->key.material == 0;
    for (p = 0; p < c.partCount; p++) {
      if (c.part[p].material == n && c.part[p].seeThrough) see = true;
    }
    textf(&json, "%s{\"name\":", n == 0 ? "" : ",");
    stringText(&json, c.matName[n]);
    textf(&json, ",\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1],"
                 "\"metallicFactor\":0,\"roughnessFactor\":1}");
    if (see) textf(&json, ",\"alphaMode\":\"BLEND\"");
    if (unlit) textf(&json, ",\"extensions\":{\"KHR_materials_unlit\":{}}");
    textf(&json, ",\"extras\":{\"material_id\":%d", part->key.material);
    if (part->key.shade >= 0) {
      const Scene3dGltfShade *s = &team->shade[part->key.shade];
      char colour[GLTF_NAME_SIZE / 2];
      int to = s->kind == SCENE3D_GLTF_SHADE_LIGHT ? 255 : 0;
      shadeName(colour, sizeof(colour), s);
      textf(&json, ",\"colour\":");
      stringText(&json, colour);
      textf(&json, ",\"team\":[%d,%d,%d]", team->colour[0], team->colour[1],
            team->colour[2]);
      textf(&json, ",\"mix_to\":[%d,%d,%d],\"amount\":", to, to, to);
      floatText(&json, s->amount);
    } else {
      textf(&json, ",\"colour\":\"vertex\"");
    }
    textf(&json, "}}");
  }
  textf(&json, "],\"accessors\":[");
  for (i = 0; i < viewCount; i++) {
    const View *w = &view[i];
    textf(&json, "%s{\"bufferView\":%u,\"componentType\":%d,\"count\":%u,"
                 "\"type\":\"%s\"",
          i == 0 ? "" : ",", i, w->componentType, w->count, w->type);
    if (w->normalized) textf(&json, ",\"normalized\":true");
    if (w->bounds) {
      textf(&json, ",\"min\":[");
      for (n = 0; n < 3; n++) {
        if (n > 0) textf(&json, ",");
        floatText(&json, w->lo[n]);
      }
      textf(&json, "],\"max\":[");
      for (n = 0; n < 3; n++) {
        if (n > 0) textf(&json, ",");
        floatText(&json, w->hi[n]);
      }
      textf(&json, "]");
    }
    textf(&json, "}");
  }
  textf(&json, "],\"bufferViews\":[");
  for (i = 0; i < viewCount; i++) {
    const View *w = &view[i];
    textf(&json, "%s{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,"
                 "\"target\":%d}",
          i == 0 ? "" : ",", w->offset, w->length,
          w->indices ? GLTF_ELEMENT_BUFFER : GLTF_ARRAY_BUFFER);
  }
  textf(&json, "],\"buffers\":[{\"byteLength\":%u}]}", (unsigned)bin.size);
  ok = ok && json.ok && bufferPad(&bin, 0);

  /* The container. */
  if (ok) {
    size_t jsonPadded = (json.len + 3u) & ~(size_t)3u;
    size_t total = 12u + 8u + jsonPadded + 8u + bin.size;
    ok = total <= 0xFFFFFFFFu && bufferRoom(out, total) &&
         bufferAddU32(out, GLB_MAGIC) && bufferAddU32(out, GLB_VERSION) &&
         bufferAddU32(out, (uint32_t)total) &&
         bufferAddU32(out, (uint32_t)jsonPadded) &&
         bufferAddU32(out, GLB_CHUNK_JSON) && bufferAdd(out, json.s, json.len) &&
         bufferPad(out, ' ') && bufferAddU32(out, (uint32_t)bin.size) &&
         bufferAddU32(out, GLB_CHUNK_BIN) && bufferAdd(out, bin.data, bin.size);
  }
  if (!ok) out->size = 0;
  free(json.s);
  free(view);
  free(normals);
  scene3dGltfBufferFree(&bin);
  cutFree(&c);
  return ok;
}

bool scene3dGltfWriteFile(const char *path, const Scene3dMesh *m,
                          const Scene3dGltfTeam *team, const char *name) {
  Scene3dGltfBuffer b;
  FILE *f;
  bool ok;
  scene3dGltfBufferInit(&b);
  ok = scene3dGltfWrite(&b, m, team, name);
  if (ok) {
    f = fopen(path, "wb");
    ok = f != NULL;
    if (ok) {
      ok = fwrite(b.data, 1, b.size, f) == b.size;
      ok = fclose(f) == 0 && ok;
    }
  }
  scene3dGltfBufferFree(&b);
  return ok;
}

bool scene3dGltfGroup(Scene3dMesh *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team) {
  Cut c;
  uint32_t first, p, i, n;
  float *normals;
  bool ok;
  if (!cutMesh(&c, m, team)) return false;
  /* Fails where scene3dGltfWrite would. */
  normals = (float *)malloc((size_t)m->vertCount * 3u * sizeof(float));
  ok = normals != NULL && fileNormals(normals, m, &c) &&
       scene3dMeshReserve(out, m->vertCount, m->indexCount);
  free(normals);
  if (!ok) {
    cutFree(&c);
    return false;
  }
  first = out->vertCount;
  for (i = 0; i < m->vertCount; i++) {
    out->verts[out->vertCount++] = m->verts[c.order[i]];
  }
  for (p = 0; p < c.partCount; p++) {
    uint32_t base = first + c.part[p].firstVert;
    for (i = 0; i < m->indexCount; i += 3) {
      if (c.partOf[m->indices[i]] != p) continue;
      for (n = 0; n < 3; n++) {
        out->indices[out->indexCount++] = base + c.localOf[m->indices[i + n]];
      }
    }
  }
  cutFree(&c);
  return true;
}
