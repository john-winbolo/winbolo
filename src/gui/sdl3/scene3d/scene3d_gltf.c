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
 *  Writes a Scene3dMesh as a glTF 2.0 binary file and reads
 *  one back, and lists the built-in models. See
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

#include "cJSON.h"
#include "scene3d_ground.h"
#include "scene3d_mesh.h"
#include "scene3d_pieces.h"
#include "stb_image.h"
#include "stb_image_write.h"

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
  float said;      /* what tag[1] says of its image's alpha and of a facing
                      part's glow (Image alpha in scene3d_types.h), 0 where
                      its material carries something else there */
  bool wingGlow;   /* a wing that is drawn glowing */
  int  word;       /* a piece's words (Scene3dGltfTeam), or -1 */
  bool turret;     /* it turns with a tank's turret (SCENE3D_TURRET_MARK),
                      written in the node named "turret" */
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

static void keyOf(PartKey *k, const Scene3dVertex *marked, int shade,
                  int word) {
  /* A part that turns with a turret is written as it was before it was
     marked, in the node that says it turns. */
  Scene3dVertex plain;
  const Scene3dVertex *v = &plain;
  scene3dVertexUnmarked(marked, &plain);
  memset(k, 0, sizeof(*k));
  k->word = word;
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
  k->said = 0.0f;
  if (!k->byTag || k->material < (int)SCENE3D_MATERIAL_TRACK ||
      k->material == (int)SCENE3D_MATERIAL_FACING ||
      k->material == (int)SCENE3D_MATERIAL_PAVING) {
    k->said = v->tag[1];
  }
  k->wingGlow = k->byTag && k->material == (int)SCENE3D_MATERIAL_WING &&
                v->tag[1] >= SCENE3D_MATERIAL_GLOW - 0.5f;
  k->turret = scene3dVertexTurretOf(marked, NULL, NULL);
}

static bool keySame(const PartKey *a, const PartKey *b) {
  return a->material == b->material && a->side == b->side &&
         a->shade == b->shade && a->byTag == b->byTag &&
         a->hasTag == b->hasTag && a->noNormal == b->noNormal &&
         a->textured == b->textured && sameBits(a->said, b->said) &&
         a->wingGlow == b->wingGlow && a->word == b->word &&
         a->turret == b->turret;
}

/* Whether a part is a facing one that glows, and what its image's alpha
 * does: 0, SCENE3D_IMAGE_ALPHA_BLEND or SCENE3D_IMAGE_ALPHA_CUT plus the cut.
 * Only a textured part's image alpha is written. */
static bool keyGlows(const PartKey *k) {
  return k->byTag && k->material == (int)SCENE3D_MATERIAL_FACING &&
         k->said >= SCENE3D_FACING_GLOW - 0.5f;
}

static float keyImageAlpha(const PartKey *k) {
  float said = k->said;
  if (!k->textured) return 0.0f;
  if (said >= SCENE3D_FACING_GLOW - 0.5f) said -= SCENE3D_FACING_GLOW;
  return said > 0.0f ? said : 0.0f;
}

static const char *materialName(int material, int side) {
  static const char *const kNames[] = {
    "unlit",  "plain",      "water",  "ground", "masonry", "swamp",
    "rock",   "glow",       "track",  "leaves", "flag",    "gun",
    "bow_wave", "leaves_far", "facing", "canopy", "tuft",  "paving",
    "foam",   "wing"
  };
  if (material == (int)SCENE3D_MATERIAL_TRACK && side != 0) {
    return side == 1 ? "track_left" : "track_right";
  }
  if (material == (int)SCENE3D_MATERIAL_SEAM) return "seam";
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
  if (keyGlows(k)) named = "facing_glow";
  if (k->wingGlow) named = "wing_glow";
  if (named != NULL) {
    snprintf(base, sizeof(base), "%s", named);
  } else {
    snprintf(base, sizeof(base), "material_%d", k->material);
  }
  colour[0] = '\0';
  if (k->shade >= 0) shadeName(colour, sizeof(colour), &team->shade[k->shade]);
  if (k->word >= 0) {
    snprintf(out, GLTF_NAME_SIZE, "%s_%s", base, team->words[k->word]);
  } else if (colour[0] != '\0' && k->material == (int)SCENE3D_MATERIAL_PLAIN &&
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

/* Cuts m into parts. With splitTextured, a textured part and one with no
 * texture coordinates never share a material, so that the textured ones
 * alone name the image. */
static bool cutMesh(Cut *c, const Scene3dMesh *m, const Scene3dGltfTeam *team,
                    bool splitTextured) {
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

  /* The parts that turn with a turret after all the others, as the reader
     reads them from the node named "turret". */
  for (i = 0; i < 2u * m->vertCount; i++) {
    uint32_t at = i % m->vertCount;
    const Scene3dVertex *v = &m->verts[at];
    PartKey k;
    keyOf(&k, v, team != NULL ? team->vertShade[at] : -1,
          team != NULL && team->vertWord != NULL ? team->vertWord[at] : -1);
    if (k.turret != (i >= m->vertCount)) continue;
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
    c->partOf[at] = p;
    c->localOf[at] = c->part[p].vertCount++;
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
      if (strcmp(c->matName[n], name) == 0 &&
          (!splitTextured ||
           c->part[c->matPart[n]].key.textured == c->part[p].key.textured) &&
          sameBits(keyImageAlpha(&c->part[c->matPart[n]].key),
                   keyImageAlpha(&c->part[p].key))) {
        break;
      }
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

/* glTF's numbers for a texture's sampler: linear filtering between pixels
 * and between sizes, and repeating. */
#define GLTF_LINEAR               9729
#define GLTF_LINEAR_MIPMAP_LINEAR 9987
#define GLTF_REPEAT               10497

/* The PNGs a file carries: the image, then the normal map and the finish
 * map (Maps in scene3d_gltf.h), each NULL for none. */
#define PNG_IMAGE  0
#define PNG_NORMAL 1
#define PNG_FINISH 2
#define PNG_COUNT  3

/* Writes m as a .glb, with png[PNG_IMAGE] (pngSize bytes of it) as the
 * texture of its textured parts where it is not NULL, and the maps beside it
 * where they are not NULL, the normal map at normalScale. */
static bool writeGlb(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                     const Scene3dGltfTeam *team, const char *name,
                     const uint8_t *const png[PNG_COUNT],
                     const size_t pngSize[PNG_COUNT], float normalScale) {
  Scene3dGltfBuffer bin;
  Cut c;
  Text json;
  View *view = NULL;
  float *normals = NULL;
  uint32_t viewCount = 0, p, i, n, turretFrom;
  uint32_t imageOffset[PNG_COUNT] = { 0 }, imageLength[PNG_COUNT] = { 0 };
  /* Each PNG's number among the file's images and textures, -1 for none. */
  int imageIndex[PNG_COUNT] = { -1, -1, -1 }, imageCount = 0, k;
  bool ok, withImage = false;

  if (out == NULL || m == NULL) return false;
  out->size = 0;
  if (name == NULL) name = "model";
  if (!cutMesh(&c, m, team, png[PNG_IMAGE] != NULL)) return false;
  /* The image goes in only where a part has texture coordinates to read
     it by, and the maps only with it. */
  for (p = 0; png[PNG_IMAGE] != NULL && p < c.partCount; p++) {
    if (c.part[p].key.textured) withImage = true;
  }
  for (k = 0; withImage && k < PNG_COUNT; k++) {
    if (png[k] != NULL) imageIndex[k] = imageCount++;
  }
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
            if (part->key.turret) {
              /* The node says it turns; the tag is as it was before. */
              Scene3dVertex plain;
              scene3dVertexUnmarked(v, &plain);
              ok = bufferAdd(&bin, plain.tag, sizeof(plain.tag));
            } else {
              ok = bufferAdd(&bin, v->tag, sizeof(v->tag));
            }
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
  for (k = 0; ok && k < PNG_COUNT; k++) {
    /* The image, after every part, in a buffer view of its own, then each
       map in one of its own. */
    if (imageIndex[k] < 0) continue;
    ok = bufferPad(&bin, 0) && pngSize[k] <= 0xFFFFFFFFu - bin.size;
    imageOffset[k] = (uint32_t)bin.size;
    imageLength[k] = (uint32_t)pngSize[k];
    ok = ok && bufferAdd(&bin, png[k], pngSize[k]);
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
  /* The parts that turn with a turret, which cutMesh put last, go in a mesh
     of their own under a node named "turret" whose origin is the point they
     turn about; a child of it moves them back by as much, so that every
     point is read back where it was. */
  for (turretFrom = 0; turretFrom < c.partCount; turretFrom++) {
    if (c.part[turretFrom].key.turret) break;
  }
  textf(&json, ",\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":");
  stringText(&json, name);
  if (turretFrom > 0) textf(&json, ",\"mesh\":0");
  if (turretFrom < c.partCount) {
    float pivot[2] = { 0.0f, 0.0f };
    scene3dMeshTurret(m, pivot);
    textf(&json, ",\"children\":[1]},{\"name\":\"turret\",\"translation\":[");
    floatText(&json, pivot[0]);
    textf(&json, ",0,");
    floatText(&json, pivot[1]);
    textf(&json, "],\"children\":[2]},{\"name\":\"turret_parts\","
                 "\"translation\":[");
    floatText(&json, -pivot[0]);
    textf(&json, ",0,");
    floatText(&json, -pivot[1]);
    textf(&json, "],\"mesh\":%d", turretFrom > 0 ? 1 : 0);
  }
  textf(&json, "}],\"meshes\":[");
  for (p = 0, i = 0; p < c.partCount; p++) {
    const Part *part = &c.part[p];
    uint32_t a = i;
    if (p == 0 || p == turretFrom) {
      textf(&json, "%s{\"name\":", p == 0 ? "" : "]},");
      stringText(&json, p == turretFrom ? "turret" : name);
      textf(&json, ",\"primitives\":[");
    }
    textf(&json, "%s{\"attributes\":{\"POSITION\":%u,\"NORMAL\":%u,"
                 "\"COLOR_0\":%u",
          p == 0 || p == turretFrom ? "" : ",", a, a + 1, a + 2);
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
    if (withImage && part->key.textured && imageIndex[PNG_FINISH] >= 0) {
      /* The finish map's pixels are the finish as they are. */
      textf(&json, ",\"pbrMetallicRoughness\":{\"baseColorFactor\":"
                   "[1,1,1,1],\"metallicFactor\":1,\"roughnessFactor\":1");
    } else {
      textf(&json, ",\"pbrMetallicRoughness\":{\"baseColorFactor\":"
                   "[1,1,1,1],\"metallicFactor\":0,\"roughnessFactor\":1");
    }
    if (withImage && part->key.textured) {
      textf(&json, ",\"baseColorTexture\":{\"index\":0}");
      if (imageIndex[PNG_FINISH] >= 0) {
        textf(&json, ",\"metallicRoughnessTexture\":{\"index\":%d}",
              imageIndex[PNG_FINISH]);
      }
    }
    textf(&json, "}");
    if (withImage && part->key.textured && imageIndex[PNG_NORMAL] >= 0) {
      textf(&json, ",\"normalTexture\":{\"index\":%d",
            imageIndex[PNG_NORMAL]);
      if (normalScale != 1.0f) {
        textf(&json, ",\"scale\":");
        floatText(&json, normalScale);
      }
      textf(&json, "}");
    }
    {
      /* A textured part's image alpha; a cut is written as the reader takes
         it, from a solid vertex. */
      float said = withImage ? keyImageAlpha(&part->key) : 0.0f;
      if (said >= SCENE3D_IMAGE_ALPHA_CUT - 0.5f) {
        textf(&json, ",\"alphaMode\":\"MASK\",\"alphaCutoff\":");
        floatText(&json, said - SCENE3D_IMAGE_ALPHA_CUT);
      } else if (see || said > 0.5f) {
        textf(&json, ",\"alphaMode\":\"BLEND\"");
      }
    }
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
  if (withImage) {
    textf(&json, "],\"textures\":[{\"sampler\":0,\"source\":0}");
    for (k = 1; k < imageCount; k++) {
      textf(&json, ",{\"sampler\":0,\"source\":%d}", k);
    }
    textf(&json, "],\"samplers\":[{\"magFilter\":%d,\"minFilter\":%d,"
                 "\"wrapS\":%d,\"wrapT\":%d}],"
                 "\"images\":[{\"bufferView\":%u,\"mimeType\":\"image/png\"}",
          GLTF_LINEAR, GLTF_LINEAR_MIPMAP_LINEAR, GLTF_REPEAT, GLTF_REPEAT,
          viewCount);
    for (k = 1; k < imageCount; k++) {
      textf(&json, ",{\"bufferView\":%u,\"mimeType\":\"image/png\"}",
            viewCount + (uint32_t)k);
    }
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
  for (k = 0; k < PNG_COUNT; k++) {
    if (imageIndex[k] < 0) continue;
    textf(&json, "%s{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u}",
          viewCount == 0 && imageIndex[k] == 0 ? "" : ",", imageOffset[k],
          imageLength[k]);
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

bool scene3dGltfWrite(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team, const char *name) {
  static const uint8_t *const kNone[PNG_COUNT] = { NULL, NULL, NULL };
  static const size_t kNoSize[PNG_COUNT] = { 0, 0, 0 };
  return writeGlb(out, m, team, name, kNone, kNoSize, 1.0f);
}

static bool writeBufferToFile(const char *path, const Scene3dGltfBuffer *b) {
  FILE *f = fopen(path, "wb");
  bool ok = f != NULL;
  if (ok) {
    ok = fwrite(b->data, 1, b->size, f) == b->size;
    ok = fclose(f) == 0 && ok;
  }
  return ok;
}

bool scene3dGltfWriteFile(const char *path, const Scene3dMesh *m,
                          const Scene3dGltfTeam *team, const char *name) {
  Scene3dGltfBuffer b;
  bool ok;
  scene3dGltfBufferInit(&b);
  ok = scene3dGltfWrite(&b, m, team, name) && writeBufferToFile(path, &b);
  scene3dGltfBufferFree(&b);
  return ok;
}

void scene3dGltfImageFree(Scene3dGltfImage *image) {
  if (image == NULL) return;
  free(image->rgba);
  image->rgba = NULL;
  image->width = image->height = 0;
}

/* What stb_image_write hands the PNG to, a piece at a time. */
typedef struct PngOut {
  Scene3dGltfBuffer b;
  bool              ok;
} PngOut;

static void pngPiece(void *ctx, void *data, int size) {
  PngOut *o = (PngOut *)ctx;
  if (o->ok && size > 0) o->ok = bufferAdd(&o->b, data, (size_t)size);
}

void scene3dGltfMapsFree(Scene3dGltfMaps *maps) {
  if (maps == NULL) return;
  scene3dGltfImageFree(&maps->normal);
  scene3dGltfImageFree(&maps->finish);
  maps->normalScale = 1.0f;
}

/* Whether an image to be written has pixels, and whether they are of a size
 * the reader takes. */
static bool imageHas(const Scene3dGltfImage *image) {
  return image != NULL && image->rgba != NULL;
}

static bool imageSizeFits(const Scene3dGltfImage *image) {
  return image->width > 0 && image->height > 0 &&
         image->width <= SCENE3D_GLTF_IMAGE_SIDE_MAX &&
         image->height <= SCENE3D_GLTF_IMAGE_SIDE_MAX;
}

bool scene3dGltfWriteMaps(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                          const Scene3dGltfTeam *team, const char *name,
                          const Scene3dGltfImage *image,
                          const Scene3dGltfMaps *maps) {
  const Scene3dGltfImage *source[PNG_COUNT];
  const uint8_t *data[PNG_COUNT] = { NULL, NULL, NULL };
  size_t size[PNG_COUNT] = { 0, 0, 0 };
  PngOut png[PNG_COUNT];
  float normalScale = maps != NULL ? maps->normalScale : 1.0f;
  bool ok = true;
  int k;

  source[PNG_IMAGE] = image;
  source[PNG_NORMAL] = maps != NULL ? &maps->normal : NULL;
  source[PNG_FINISH] = maps != NULL ? &maps->finish : NULL;
  if (out != NULL) out->size = 0;
  if (!imageHas(image)) {
    /* Maps with no image have no coordinates to be read by. */
    if (imageHas(source[PNG_NORMAL]) || imageHas(source[PNG_FINISH])) {
      return false;
    }
    return writeGlb(out, m, team, name, data, size, 1.0f);
  }
  for (k = 0; k < PNG_COUNT; k++) {
    if (!imageHas(source[k])) continue;
    if (!imageSizeFits(source[k]) || source[k]->width != image->width ||
        source[k]->height != image->height) {
      return false;
    }
  }
  if (!isfinite(normalScale)) return false;
  for (k = 0; k < PNG_COUNT; k++) {
    scene3dGltfBufferInit(&png[k].b);
    png[k].ok = true;
  }
  for (k = 0; ok && k < PNG_COUNT; k++) {
    const Scene3dGltfImage *from = source[k];
    if (!imageHas(from)) continue;
    ok = stbi_write_png_to_func(pngPiece, &png[k], from->width, from->height,
                                4, from->rgba, from->width * 4) != 0 &&
         png[k].ok && png[k].b.size > 0;
    data[k] = png[k].b.data;
    size[k] = png[k].b.size;
  }
  ok = ok && writeGlb(out, m, team, name, data, size, normalScale);
  for (k = 0; k < PNG_COUNT; k++) scene3dGltfBufferFree(&png[k].b);
  return ok;
}

bool scene3dGltfWriteMapsFile(const char *path, const Scene3dMesh *m,
                              const Scene3dGltfTeam *team, const char *name,
                              const Scene3dGltfImage *image,
                              const Scene3dGltfMaps *maps) {
  Scene3dGltfBuffer b;
  bool ok;
  scene3dGltfBufferInit(&b);
  ok = scene3dGltfWriteMaps(&b, m, team, name, image, maps) &&
       writeBufferToFile(path, &b);
  scene3dGltfBufferFree(&b);
  return ok;
}

bool scene3dGltfWriteImage(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                           const Scene3dGltfTeam *team, const char *name,
                           const Scene3dGltfImage *image) {
  if (imageHas(image) && !imageSizeFits(image)) {
    if (out != NULL) out->size = 0;
    return false;
  }
  return scene3dGltfWriteMaps(out, m, team, name, image, NULL);
}

bool scene3dGltfWriteImageFile(const char *path, const Scene3dMesh *m,
                               const Scene3dGltfTeam *team, const char *name,
                               const Scene3dGltfImage *image) {
  Scene3dGltfBuffer b;
  bool ok;
  scene3dGltfBufferInit(&b);
  ok = scene3dGltfWriteImage(&b, m, team, name, image) &&
       writeBufferToFile(path, &b);
  scene3dGltfBufferFree(&b);
  return ok;
}

bool scene3dGltfGroup(Scene3dMesh *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team) {
  Cut c;
  uint32_t first, p, i, n;
  float *normals;
  bool ok;
  if (!cutMesh(&c, m, team, false)) return false;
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

/* ---- the built-in models ---- */

bool scene3dGltfModelBuild(Scene3dMesh *out, int what, int param,
                           const uint8_t colour[4]) {
  switch (what) {
    case SCENE3D_GLTF_TREE_FAR:
      return scene3dModelTreeFar(out, (unsigned)param);
    case SCENE3D_GLTF_TREE_FAR_TRUNK:
      return scene3dModelTreeFarTrunk(out, (unsigned)param);
    case SCENE3D_GLTF_TREE_TOP:
      return scene3dModelTreeTop(out, (unsigned)param);
    case SCENE3D_GLTF_BEAM:
      return scene3dModelBeam(out, colour,
                              (float)param / (float)SCENE3D_BEAM_STEPS);
    default:
      if (what < 0 || what >= (int)SCENE3D_MODEL_COUNT) return false;
      return scene3dModelBuild(out, (Scene3dModelKind)what, param, colour);
  }
}

bool scene3dGltfModelBuilder(Scene3dMesh *out, const uint8_t colour[4],
                             void *ctx) {
  const Scene3dGltfModel *m = (const Scene3dGltfModel *)ctx;
  return scene3dGltfModelBuild(out, m->what, m->param, colour);
}

typedef struct ModelList {
  Scene3dGltfModel *out;
  int               max, count;
} ModelList;

static void listAdd(ModelList *l, bool all, int what, int param,
                    const char *fmt, ...) {
  if (l->count < l->max) {
    Scene3dGltfModel *m = &l->out[l->count];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m->name, sizeof(m->name), fmt, ap);
    va_end(ap);
    m->what = what;
    m->param = param;
    m->all = all;
  }
  l->count++;
}

int scene3dGltfModels(Scene3dGltfModel *out, int max) {
  static const char *const kPose[SCENE3D_BUILDER_POSES] = {
    "builder_stand", "builder_walk_a", "builder_walk_b", "builder_work_a",
    "builder_work_b"
  };
  ModelList l;
  int i;

  l.out = out;
  l.max = out != NULL && max > 0 ? max : 0;
  l.count = 0;
  /* The skin folder: the models a skin may replace. */
  listAdd(&l, false, SCENE3D_MODEL_TANK, 0, "tank");
  listAdd(&l, false, SCENE3D_MODEL_TANK_BOAT, 0, "tank_boat");
  listAdd(&l, false, SCENE3D_MODEL_BOAT, 0, "boat");
  for (i = 0; i < SCENE3D_BUILDER_POSES; i++) {
    listAdd(&l, false, SCENE3D_MODEL_BUILDER, i, "%s", kPose[i]);
  }
  listAdd(&l, false, SCENE3D_MODEL_BUILDER_CHUTE, 0, "builder_chute");
  listAdd(&l, false, SCENE3D_MODEL_BUILDER_CHUTE, SCENE3D_LANDER,
          "builder_lander");
  for (i = 0; i <= SCENE3D_PILL_DAMAGE_MAX; i++) {
    listAdd(&l, false, SCENE3D_MODEL_PILL, i, "pill_%02d", i);
  }
  listAdd(&l, false, SCENE3D_MODEL_BASE, 0, "base");
  listAdd(&l, false, SCENE3D_MODEL_MINE, 0, "mine");
  listAdd(&l, false, SCENE3D_MODEL_WRECK, 0, "wreck");
  listAdd(&l, false, SCENE3D_MODEL_SHELL, 0, "shell");
  for (i = 0; i < SCENE3D_EXPLOSION_STAGES; i++) {
    listAdd(&l, false, SCENE3D_MODEL_EXPLOSION, i, "explosion_%d", i);
  }
  listAdd(&l, false, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST, "bird");
  listAdd(&l, false, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST, "gull");
  listAdd(&l, false, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST, "duck");
  listAdd(&l, false, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING,
          "duck_sitting");
  for (i = 0; i < SCENE3D_TREE_VARIANTS; i++) {
    listAdd(&l, false, SCENE3D_MODEL_TREE, i, "tree_%d", i);
    listAdd(&l, false, SCENE3D_GLTF_TREE_FAR, i, "tree_%d_far", i);
  }

  /* Every other model and param, for testing. Every lean of the tank but
     level, which the skin folder has. */
  for (i = 1; i <= SCENE3D_TANK_LEAN_LEVELS * SCENE3D_TANK_LEAN_LEVELS; i++) {
    listAdd(&l, true, SCENE3D_MODEL_TANK, i, "tank_lean_%02d", i);
  }
  for (i = 0; i < SCENE3D_TREE_VARIANTS; i++) {
    listAdd(&l, true, SCENE3D_GLTF_TREE_FAR_TRUNK, i, "tree_%d_far_trunk", i);
    listAdd(&l, true, SCENE3D_GLTF_TREE_TOP, i, "tree_%d_top", i);
  }
  for (i = 0; i < SCENE3D_PUFF_STAGES; i++) {
    listAdd(&l, true, SCENE3D_MODEL_PUFF, i, "puff_%d", i);
  }
  for (i = 0; i < SCENE3D_MUZZLE_FLASH_STAGES; i++) {
    listAdd(&l, true, SCENE3D_MODEL_MUZZLE_FLASH, i, "muzzle_flash_%d", i);
  }
  for (i = 0; i < SCENE3D_EXPLOSION_STAGES; i++) {
    listAdd(&l, true, SCENE3D_MODEL_SPLASH, i, "splash_%d", i);
  }
  for (i = 0; i < SCENE3D_FLAME_STAGES; i++) {
    listAdd(&l, true, SCENE3D_MODEL_FLAME, i, "flame_%d", i);
  }
  for (i = 0; i < SCENE3D_DEBRIS_STAGES; i++) {
    listAdd(&l, true, SCENE3D_MODEL_DEBRIS, i, "debris_%d", i);
  }
  for (i = 0; i < SCENE3D_RIPPLE_PARAMS; i++) {
    listAdd(&l, true, SCENE3D_MODEL_RIPPLE, i, "ripple_%s%02d",
            i >= SCENE3D_RIPPLE_GENTLE ? "gentle_" : "",
            i % SCENE3D_RIPPLE_STAGES);
  }
  for (i = 0; i < SCENE3D_SCAFFOLD_PARAMS; i++) {
    listAdd(&l, true, SCENE3D_MODEL_SCAFFOLD, i, "scaffold%s%s%s",
            (i & SCENE3D_SCAFFOLD_SMALL) ? "_small" : "",
            (i & SCENE3D_SCAFFOLD_TOP) ? "_top" : "_course",
            (i & SCENE3D_SCAFFOLD_SHADE) ? "_shade" : "");
  }
  for (i = 0; i < SCENE3D_SPARK_STAGES; i++) {
    listAdd(&l, true, SCENE3D_MODEL_SPARKS, i, "sparks_%d", i);
  }
  for (i = 0; i < SCENE3D_AERIAL_PARAMS; i++) {
    listAdd(&l, true, SCENE3D_MODEL_AERIAL, i, "aerial_%s%d",
            i >= SCENE3D_AERIAL_PIECES ? "own_" : "",
            i % SCENE3D_AERIAL_PIECES);
  }
  for (i = 0; i < SCENE3D_BIRD_PARAMS; i++) {
    listAdd(&l, true, SCENE3D_MODEL_BIRD, i, "bird_flap_%d_fade_%d",
            i % SCENE3D_BIRD_FLAPS, i / SCENE3D_BIRD_FLAPS);
  }
  for (i = 1; i <= SCENE3D_BEAM_STEPS; i++) {
    listAdd(&l, true, SCENE3D_GLTF_BEAM, i, "beam_%d", i);
  }
  return l.count;
}

/* ---- reading ---- */

#define GLTF_BYTE           5120
#define GLTF_SHORT          5122
#define GLTF_UNSIGNED_SHORT 5123

/* Links to a square round a track, as scene3d_models.c and the shader have
 * it. */
#define TRACK_LINKS_PER_SQUARE 12.0f
/* What a vertex's tag is worked out as: none, or its material. */
#define WORK_NONE 0xFFu
/* How a vertex was said to turn with a tank's turret (Reader.turret): by its
 * material's name, or, which counts for more, by the node it is in. */
#define READ_TURRET_NAMED 1u
#define READ_TURRET_NODE  2u

static const uint8_t kReadGrey[4] = { 128, 128, 128, 255 };

/* A material's alphaMode. */
#define READ_ALPHA_OPAQUE 0
#define READ_ALPHA_BLEND  1
#define READ_ALPHA_MASK   2
/* The alphaCutoff glTF has where a MASK material names none. */
#define READ_CUTOFF_DEFAULT 0.5

/* What a primitive's material says it is. */
typedef struct ReadMat {
  int              material;  /* SCENE3D_MATERIAL_* */
  int              side;      /* a track's: 0 by x, 1 left, 2 right */
  bool             noNormal;
  bool             team;      /* coloured by shade of the team colour */
  Scene3dGltfShade shade;
  bool             glow;      /* "facing_glow": a facing part that glows */
  bool             turret;    /* "turret": plain, and turns with the turret */
  /* What a building piece's part names (scene3d_pieces.h): its colour class,
     SCENE3D_PIECE_CLASS_TEAM for "team" or none, whose shade multiplies the
     vertex colour where it is a class; and its rim and the rest. */
  int              cls;
  Scene3dPiecePart piece;
  float            factor[4]; /* baseColorFactor */
  int              alphaMode; /* READ_ALPHA_* */
  float            cutoff;    /* alphaCutoff, for READ_ALPHA_MASK */
  /* Read for a texture only (scene3dGltfReadImage): the image its
     baseColorTexture shows, an index into the file's images or -1 for none,
     and where its KHR_texture_transform puts each coordinate: u' = uv[0] u +
     uv[1] v + uv[2], v' = uv[3] u + uv[4] v + uv[5]. */
  int              image;
  bool             uvMoved;
  double           uv[6];
  /* Its maps (Maps in scene3d_gltf.h), read for a texture only: the images
     its normalTexture and metallicRoughnessTexture show, -1 for none, the
     normal map's scale and the finish map's factors. */
  int              normalImage;
  int              finishImage;
  float            normalScale;
  float            metal, rough;
} ReadMat;

/* An accessor, checked against the bytes it reads. */
typedef struct Acc {
  const uint8_t *at;      /* its first element */
  uint32_t       count;
  uint32_t       stride;
  int            comp;    /* componentType */
  int            width;   /* components to an element */
  bool           normalized;
} Acc;

/* What a building piece's vertex's part names, kept for
   scene3dGltfReadRims. */
typedef struct ReadPieceVert {
  uint32_t ifMask, notMask;
  uint8_t  flags;   /* 1 rim, 2 parapet, 4 smoke */
  uint8_t  cls;     /* SCENE3D_PIECE_CLASSES for a part of no class */
  uint8_t  weather;
} ReadPieceVert;

typedef struct Reader {
  const uint8_t *bin;
  uint32_t       binLength; /* the buffer's byteLength */
  const cJSON  **acc, **view, **mesh, **node;
  uint32_t       accCount, viewCount, meshCount, nodeCount;
  ReadMat       *mat;
  uint32_t       matCount;
  ReadMat        plain;
  uint8_t        team[4];
  uint8_t       *visited; /* by node */
  uint8_t       *work;    /* by vertex: the material to work its tag out for,
                             or WORK_NONE */
  uint8_t       *side;    /* by vertex: its material's side */
  /* By vertex: READ_TURRET_NODE where it is in a node named "turret" or one
     of its children, READ_TURRET_NAMED where it is only of a material named
     so, 0 for the rest (markTurret). How many turret nodes the node being
     read is in, and the first such node's place in the model, x and z, the
     point the turret turns about. */
  uint8_t       *turret;
  uint32_t       inTurret;
  bool           turretNode;
  double         turretAt[2];
  ReadPieceVert *pieceVert; /* by vertex: what its part names of a piece,
                               read for scene3dGltfReadRims alone; NULL
                               otherwise */
  uint32_t       prims;
  Scene3dMesh   *out;
  const char    *why;
  /* Reading for a texture (scene3dGltfReadImage): the file's textures and
     images, and the image the textured primitives drawn so far name, -1 for
     none yet, with its buffer view. */
  bool           textured;
  const cJSON  **tex, **img;
  uint32_t       texCount, imgCount;
  int            image;
  uint32_t       imageView;
  Scene3dGltfImage *imageOut; /* where the image's size and pixels go */
  bool           pixels;      /* whether its pixels are decoded */
  /* The maps the textured primitives drawn so far name, as the image, -1
     for none yet, with the scale and factors they are named with, and where
     the maps' sizes and pixels go (NULL for nowhere). */
  int            normalImg, finishImg;
  uint32_t       normalView, finishView;
  float          normalScale, metal, rough;
  Scene3dGltfMaps *mapsOut;
} Reader;

static bool fail(Reader *r, const char *why) {
  if (r->why == NULL) r->why = why;
  return false;
}

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static const cJSON *member(const cJSON *obj, const char *key) {
  return cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive(obj, key)
                             : NULL;
}

/* A finite number. */
static bool numberOf(const cJSON *item, double *out) {
  if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble)) return false;
  *out = item->valuedouble;
  return true;
}

/* A whole number 0 .. max under key: fallback where it is not there and not
 * required. */
static bool wholeOf(Reader *r, const cJSON *obj, const char *key,
                    uint32_t max, bool required, uint32_t fallback,
                    uint32_t *out, const char *why) {
  const cJSON *item = member(obj, key);
  double v;
  if (item == NULL) {
    if (required) return fail(r, why);
    *out = fallback;
    return true;
  }
  if (!numberOf(item, &v) || v < 0.0 || v > (double)max || v != floor(v)) {
    return fail(r, why);
  }
  *out = (uint32_t)v;
  return true;
}

/* n finite numbers in an array under key; false where it is there and is
 * not that. *there says whether it is there. */
static bool numbersOf(Reader *r, const cJSON *obj, const char *key, int n,
                      double *out, bool *there, const char *why) {
  const cJSON *arr = member(obj, key), *item;
  int i = 0;
  *there = arr != NULL;
  if (arr == NULL) return true;
  if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != n) {
    return fail(r, why);
  }
  cJSON_ArrayForEach(item, arr) {
    if (!numberOf(item, &out[i++])) {
      return fail(r, "a number in the file is not finite");
    }
  }
  return true;
}

/* An array of the root's as a table, with no more than max entries. */
static bool tableOf(Reader *r, const cJSON *root, const char *key,
                    uint32_t max, const cJSON ***out, uint32_t *count) {
  const cJSON *arr = member(root, key), *item;
  uint32_t n = 0;
  *out = NULL;
  *count = 0;
  if (arr == NULL) return true;
  if (!cJSON_IsArray(arr)) return fail(r, "a top-level list is not a list");
  cJSON_ArrayForEach(item, arr) {
    if (++n > max) return fail(r, "too many entries in a top-level list");
  }
  if (n == 0) return true;
  *out = (const cJSON **)malloc(n * sizeof(**out));
  if (*out == NULL) return fail(r, "out of memory");
  n = 0;
  cJSON_ArrayForEach(item, arr) (*out)[n++] = item;
  *count = n;
  return true;
}

static uint32_t compSize(int comp) {
  switch (comp) {
    case GLTF_BYTE:
    case GLTF_UNSIGNED_BYTE:
      return 1;
    case GLTF_SHORT:
    case GLTF_UNSIGNED_SHORT:
      return 2;
    case GLTF_UNSIGNED_INT:
    case GLTF_FLOAT:
      return 4;
    default:
      return 0;
  }
}

/* Accessor `index`, every byte it reads checked to be in the buffer. */
static bool accessorOf(Reader *r, uint32_t index, Acc *a) {
  const cJSON *acc, *view, *type, *norm;
  uint32_t viewIndex, comp, count, offset, buffer, viewOffset, viewLength;
  uint32_t stride, size;
  uint64_t end;

  if (index >= r->accCount) return fail(r, "an accessor that is not there");
  acc = r->acc[index];
  if (!cJSON_IsObject(acc)) return fail(r, "an accessor is not an object");
  if (member(acc, "sparse") != NULL) {
    return fail(r, "a sparse accessor, which is not read");
  }
  if (!wholeOf(r, acc, "bufferView", 0xFFFFFFFFu, true, 0, &viewIndex,
               "an accessor with no buffer view") ||
      !wholeOf(r, acc, "componentType", 0xFFFFu, true, 0, &comp,
               "an accessor with no component type") ||
      !wholeOf(r, acc, "count", 3u * SCENE3D_GLTF_READ_TRIS_MAX, true, 0,
               &count, "an accessor's count is missing or too big") ||
      !wholeOf(r, acc, "byteOffset", 0xFFFFFFFFu, false, 0, &offset,
               "an accessor's byte offset is not a whole number")) {
    return false;
  }
  if (count == 0) return fail(r, "an accessor with no elements");
  if (viewIndex >= r->viewCount) {
    return fail(r, "an accessor's buffer view is not there");
  }
  a->comp = (int)comp;
  if (compSize(a->comp) == 0) {
    return fail(r, "an accessor's component type is not one glTF has");
  }
  type = member(acc, "type");
  if (!cJSON_IsString(type)) return fail(r, "an accessor with no type");
  if (strcmp(type->valuestring, "SCALAR") == 0) {
    a->width = 1;
  } else if (strcmp(type->valuestring, "VEC2") == 0) {
    a->width = 2;
  } else if (strcmp(type->valuestring, "VEC3") == 0) {
    a->width = 3;
  } else if (strcmp(type->valuestring, "VEC4") == 0) {
    a->width = 4;
  } else {
    return fail(r, "an accessor of a type that is not read");
  }
  norm = member(acc, "normalized");
  if (norm != NULL && !cJSON_IsBool(norm)) {
    return fail(r, "an accessor's normalized is not true or false");
  }
  a->normalized = cJSON_IsTrue(norm);

  view = r->view[viewIndex];
  if (!cJSON_IsObject(view)) return fail(r, "a buffer view is not an object");
  if (member(view, "byteStride") != NULL) {
    if (!wholeOf(r, view, "byteStride", 252u, true, 0, &stride,
                 "a buffer view's stride is not 4 to 252")) {
      return false;
    }
    if (stride < 4) return fail(r, "a buffer view's stride is not 4 to 252");
  } else {
    stride = 0;
  }
  if (!wholeOf(r, view, "buffer", 0xFFFFFFFFu, true, 0, &buffer,
               "a buffer view with no buffer") ||
      !wholeOf(r, view, "byteOffset", 0xFFFFFFFFu, false, 0, &viewOffset,
               "a buffer view's byte offset is not a whole number") ||
      !wholeOf(r, view, "byteLength", 0xFFFFFFFFu, true, 0, &viewLength,
               "a buffer view with no byte length")) {
    return false;
  }
  if (buffer != 0) return fail(r, "a buffer view's buffer is not there");
  if ((uint64_t)viewOffset + viewLength > r->binLength) {
    return fail(r, "a buffer view runs past the end of the buffer");
  }
  size = compSize(a->comp) * (uint32_t)a->width;
  if (stride == 0) stride = size;
  if (stride < size) {
    return fail(r, "a buffer view's stride is shorter than its elements");
  }
  /* count is at most 3 * SCENE3D_GLTF_READ_TRIS_MAX and stride 252, so
     none of this comes near 64 bits. */
  end = (uint64_t)offset + (uint64_t)(count - 1u) * stride + size;
  if (end > viewLength) {
    return fail(r, "an accessor runs past the end of its buffer view");
  }
  a->at = r->bin + viewOffset + offset;
  a->count = count;
  a->stride = stride;
  return true;
}

/* Component k of element i as a number, normalised where the accessor
 * is. */
static double compAt(const Acc *a, uint32_t i, int k) {
  const uint8_t *p = a->at + (size_t)i * a->stride +
                     (size_t)k * compSize(a->comp);
  switch (a->comp) {
    case GLTF_FLOAT: {
      float f;
      memcpy(&f, p, sizeof(f));
      return (double)f;
    }
    case GLTF_UNSIGNED_BYTE:
      return a->normalized ? (double)p[0] / 255.0 : (double)p[0];
    case GLTF_UNSIGNED_SHORT: {
      unsigned v = (unsigned)p[0] | ((unsigned)p[1] << 8);
      return a->normalized ? (double)v / 65535.0 : (double)v;
    }
    case GLTF_UNSIGNED_INT:
      return (double)le32(p);
    case GLTF_BYTE: {
      double v = (double)(int8_t)p[0];
      return a->normalized ? (v / 127.0 < -1.0 ? -1.0 : v / 127.0) : v;
    }
    default: {
      double v = (double)(int16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
      return a->normalized ? (v / 32767.0 < -1.0 ? -1.0 : v / 32767.0) : v;
    }
  }
}

/* Component k of float element i, as it is stored. */
static float floatAt(const Acc *a, uint32_t i, int k) {
  float f;
  memcpy(&f, a->at + (size_t)i * a->stride + (size_t)k * 4u, sizeof(f));
  return f;
}

/* One colour component as a byte. */
static uint8_t colourAt(const Acc *a, uint32_t i, int k) {
  const uint8_t *p = a->at + (size_t)i * a->stride +
                     (size_t)k * compSize(a->comp);
  if (a->comp == GLTF_UNSIGNED_BYTE) return p[0];
  if (a->comp == GLTF_UNSIGNED_SHORT) {
    unsigned v = (unsigned)p[0] | ((unsigned)p[1] << 8);
    return (uint8_t)((v * 255u + 32767u) / 65535u);
  }
  {
    float f = floatAt(a, i, k);
    if (!(f > 0.0f)) return 0;
    if (f >= 1.0f) return 255;
    return (uint8_t)(f * 255.0f + 0.5f);
  }
}

/* ---- material names ---- */

/* The materials by the names the writer gives them. */
static int materialOfName(const char *s, int *side) {
  static const char *const kNames[] = {
    "unlit",  "plain",      "water",  "ground", "masonry", "swamp",
    "rock",   "glow",       "track",  "leaves", "flag",    "gun",
    "bow_wave", "leaves_far", "facing", "canopy", "tuft",  "paving",
    "foam",   "wing"
  };
  int i;
  *side = 0;
  if (s[0] == '\0') return (int)SCENE3D_MATERIAL_PLAIN;
  if (strcmp(s, "track_left") == 0) {
    *side = 1;
    return (int)SCENE3D_MATERIAL_TRACK;
  }
  if (strcmp(s, "track_right") == 0) {
    *side = 2;
    return (int)SCENE3D_MATERIAL_TRACK;
  }
  if (strcmp(s, "seam") == 0) return (int)SCENE3D_MATERIAL_SEAM;
  for (i = 0; i < (int)(sizeof(kNames) / sizeof(kNames[0])); i++) {
    if (strcmp(s, kNames[i]) == 0) return i;
  }
  if (strncmp(s, "material_", 9) == 0) {
    const char *d = s + 9;
    int n = 0, digits = 0;
    while (*d >= '0' && *d <= '9' && digits < 3) {
      n = n * 10 + (*d - '0');
      d++;
      digits++;
    }
    /* A tag names at most SCENE3D_LEAF_ANCHOR_STEP - 1. */
    if (digits > 0 && *d == '\0' && n < (int)SCENE3D_LEAF_ANCHOR_STEP) {
      return n;
    }
  }
  return -1;
}

static bool twoDigits(const char *s, int *out) {
  if (s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9') return false;
  *out = (s[0] - '0') * 10 + (s[1] - '0');
  return true;
}

/* "team", "team_light_34" or "team_dark_06_5", or the same with a building
   piece's colour class in place of "team" ("stone_dark_10"), whose class
   goes in *cls (SCENE3D_PIECE_CLASS_TEAM for "team"). */
static bool shadeOfName(const char *s, Scene3dGltfShade *shade, int *cls) {
  size_t word = 0;
  int p, d = 0;
  shade->kind = SCENE3D_GLTF_SHADE_SAME;
  shade->thousandths = 0;
  shade->amount = 0.0f;
  while (s[word] != '\0' && s[word] != '_') word++;
  *cls = scene3dPieceClassOfWord(s, word);
  if (*cls < 0) return false;
  s += word;
  if (s[0] == '\0') return true;
  if (strncmp(s, "_light_", 7) == 0) {
    shade->kind = SCENE3D_GLTF_SHADE_LIGHT;
    s += 7;
  } else if (strncmp(s, "_dark_", 6) == 0) {
    shade->kind = SCENE3D_GLTF_SHADE_DARK;
    s += 6;
  } else {
    return false;
  }
  if (!twoDigits(s, &p)) return false;
  s += 2;
  if (s[0] == '_' && s[1] >= '0' && s[1] <= '9' && s[2] == '\0') {
    d = s[1] - '0';
  } else if (s[0] != '\0') {
    return false;
  }
  shade->thousandths = p * 10 + d;
  /* The float the writer names, as scene3dGltfFindTeam makes it. */
  shade->amount = (float)shade->thousandths / 1000.0f;
  return true;
}

/* What a material's name says, as the writer's names have it; plain for a
 * name that is not one. */
static void parseName(ReadMat *m, const char *name) {
  char s[GLTF_NAME_SIZE];
  const char *colour = NULL;
  size_t n, i;
  int material, side, cls = SCENE3D_PIECE_CLASS_TEAM;

  m->material = (int)SCENE3D_MATERIAL_PLAIN;
  m->side = 0;
  m->noNormal = false;
  m->team = false;
  m->glow = false;
  m->turret = false;
  m->cls = SCENE3D_PIECE_CLASS_TEAM;
  memset(&m->piece, 0, sizeof(m->piece));
  n = strlen(name);
  if (n >= sizeof(s)) return;
  for (i = 0; i <= n; i++) {
    char c = name[i];
    s[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
  }
  /* Blender's ".001" on a name it has seen twice. */
  i = n;
  while (i > 0 && s[i - 1] >= '0' && s[i - 1] <= '9') i--;
  if (i > 0 && i < n && s[i - 1] == '.') {
    n = i - 1;
    s[n] = '\0';
  }
  if (n >= 10 && strcmp(s + n - 10, "_no_normal") == 0) {
    n -= 10;
    s[n] = '\0';
    m->noNormal = true;
  }
  /* What a building piece's part says after its colour: its rims and the
     rest (scene3d_pieces.h). */
  scene3dPiecePartWords(s, &m->piece);
  n = strlen(s);
  /* The colour is the part from "team", or a piece's colour class, on: the
     first word that starts a colour. */
  if (shadeOfName(s, &m->shade, &cls)) {
    colour = s;
  } else {
    char *at;
    for (at = strchr(s, '_'); at != NULL; at = strchr(at + 1, '_')) {
      if (shadeOfName(at + 1, &m->shade, &cls)) {
        *at = '\0';
        colour = at + 1;
        break;
      }
    }
  }
  if (colour == NULL &&
      (strncmp(s, "team", 4) == 0 || strstr(s, "_team") != NULL)) {
    /* "team" with a shade that does not read: plain. */
    m->noNormal = false;
    return;
  }
  if (colour != s && strcmp(s, "facing_glow") == 0) {
    /* A shape that faces the eye and glows. */
    material = (int)SCENE3D_MATERIAL_FACING;
    side = 0;
    m->glow = true;
  } else if (colour != s && strcmp(s, "wing_glow") == 0) {
    /* A bird's wing that glows. */
    material = (int)SCENE3D_MATERIAL_WING;
    side = 0;
    m->glow = true;
  } else if (colour != s && strcmp(s, "turret") == 0) {
    /* A tank's turret, plain, that turns to where the tank aims. */
    material = (int)SCENE3D_MATERIAL_PLAIN;
    side = 0;
    m->turret = true;
  } else {
    material = materialOfName(colour == s ? "" : s, &side);
  }
  if (material < 0) {
    m->noNormal = false;
    return;
  }
  m->material = material;
  m->side = side;
  m->team = colour != NULL;
  if (m->team) {
    m->cls = cls;
    m->piece.colourClass = cls;
  }
}

/* The image a material's baseColorTexture (info) shows, and the transform
 * of its coordinates. Refused: a texture or image that is not there, one
 * that reads a set of coordinates other than the first, a texture with no
 * image of its own (one only an extension names), and an image that is not
 * kept in the file or is not a PNG or a JPEG. */
static bool readTexture(Reader *r, ReadMat *m, const cJSON *info) {
  const cJSON *tex, *img, *mime, *xform;
  uint32_t index, coords, source, view;
  double offset[2] = { 0.0, 0.0 }, scale[2] = { 1.0, 1.0 }, turn = 0.0;
  bool there;

  if (!cJSON_IsObject(info)) return fail(r, "a material's texture is not an object");
  if (!wholeOf(r, info, "index", 0xFFFFFFFFu, true, 0, &index,
               "a material's texture is not a whole number") ||
      !wholeOf(r, info, "texCoord", 0xFFFFFFFFu, false, 0, &coords,
               "a texture's set of coordinates is not a whole number")) {
    return false;
  }
  if (coords != 0) {
    return fail(r, "a texture reads coordinates other than TEXCOORD_0");
  }
  if (index >= r->texCount) return fail(r, "a material's texture is not there");
  tex = r->tex[index];
  if (!cJSON_IsObject(tex)) return fail(r, "a texture is not an object");
  if (member(tex, "source") == NULL) {
    return fail(r, "a texture has no image of a kind this reader takes");
  }
  if (!wholeOf(r, tex, "source", 0xFFFFFFFFu, true, 0, &source,
               "a texture's image is not a whole number")) {
    return false;
  }
  if (source >= r->imgCount) return fail(r, "a texture's image is not there");
  img = r->img[source];
  if (!cJSON_IsObject(img)) return fail(r, "an image is not an object");
  if (member(img, "uri") != NULL) {
    return fail(r, "an image is not kept in the file (it has a uri)");
  }
  if (!wholeOf(r, img, "bufferView", 0xFFFFFFFFu, true, 0, &view,
               "an image has no buffer view")) {
    return false;
  }
  if (view >= r->viewCount) return fail(r, "an image's buffer view is not there");
  mime = member(img, "mimeType");
  if (mime != NULL &&
      (!cJSON_IsString(mime) || (strcmp(mime->valuestring, "image/png") != 0 &&
                                 strcmp(mime->valuestring, "image/jpeg") != 0))) {
    return fail(r, "an image is not a PNG or a JPEG");
  }
  m->image = (int)source;

  /* KHR_texture_transform: scale, then turn, then offset, as glTF has it. */
  xform = member(member(info, "extensions"), "KHR_texture_transform");
  m->uvMoved = false;
  if (xform != NULL) {
    const cJSON *rot;
    if (!cJSON_IsObject(xform)) {
      return fail(r, "a texture's transform is not an object");
    }
    if (!wholeOf(r, xform, "texCoord", 0xFFFFFFFFu, false, 0, &coords,
                 "a texture's set of coordinates is not a whole number")) {
      return false;
    }
    if (coords != 0) {
      return fail(r, "a texture reads coordinates other than TEXCOORD_0");
    }
    if (!numbersOf(r, xform, "offset", 2, offset, &there,
                   "a texture's offset is not two numbers") ||
        !numbersOf(r, xform, "scale", 2, scale, &there,
                   "a texture's scale is not two numbers")) {
      return false;
    }
    rot = member(xform, "rotation");
    if (rot != NULL && !numberOf(rot, &turn)) {
      return fail(r, "a texture's rotation is not a number");
    }
    m->uv[0] = cos(turn) * scale[0];
    m->uv[1] = sin(turn) * scale[1];
    m->uv[2] = offset[0];
    m->uv[3] = -sin(turn) * scale[0];
    m->uv[4] = cos(turn) * scale[1];
    m->uv[5] = offset[1];
    m->uvMoved = m->uv[0] != 1.0 || m->uv[1] != 0.0 || m->uv[2] != 0.0 ||
                 m->uv[3] != 0.0 || m->uv[4] != 1.0 || m->uv[5] != 0.0;
  }
  return true;
}

/* One of a material's maps (info, a normalTexture or a
 * metallicRoughnessTexture), checked as its baseColorTexture is: the image
 * it shows, in *image. A material with a baseColorTexture must lay the map
 * by the same transform, as both are read by one set of coordinates. */
static bool readMap(Reader *r, const ReadMat *m, const cJSON *info,
                    int *image) {
  ReadMat laid = *m;
  if (!readTexture(r, &laid, info)) return false;
  if (m->image >= 0 &&
      (laid.uvMoved != m->uvMoved ||
       (m->uvMoved && memcmp(laid.uv, m->uv, sizeof(m->uv)) != 0))) {
    return fail(r, "a material's map is not laid as its base colour image "
                   "is (KHR_texture_transform)");
  }
  *image = laid.image;
  return true;
}

/* A factor of a material with a finish map: 1 where it names none, kept to
 * 0..1. Refused: one that is not a number. */
static bool readFactor(Reader *r, const cJSON *pbr, const char *key,
                       float *out) {
  const cJSON *item = member(pbr, key);
  double v = 1.0;
  if (item != NULL && !numberOf(item, &v)) {
    return fail(r, "a material's metallicFactor or roughnessFactor is not a "
                   "number");
  }
  *out = v < 0.0 ? 0.0f : v > 1.0 ? 1.0f : (float)v;
  return true;
}

/* A material's normal map and finish map (Maps in scene3d_gltf.h), with the
 * normal map's scale and the finish map's factors. The factors are read only
 * with a finish map: without one they say nothing the drawer uses. */
static bool readMaps(Reader *r, ReadMat *m, const cJSON *mat,
                     const cJSON *pbr) {
  const cJSON *normal = member(mat, "normalTexture");
  const cJSON *finish = member(pbr, "metallicRoughnessTexture");
  if (normal != NULL) {
    const cJSON *scale;
    double v = 1.0;
    if (!readMap(r, m, normal, &m->normalImage)) return false;
    scale = member(normal, "scale");
    if (scale != NULL && !numberOf(scale, &v)) {
      return fail(r, "a normal map's scale is not a number");
    }
    /* Past 8 a normal lies flat along the face, and says no more. */
    m->normalScale = v < -8.0 ? -8.0f : v > 8.0 ? 8.0f : (float)v;
  }
  if (finish != NULL) {
    if (!readMap(r, m, finish, &m->finishImage) ||
        !readFactor(r, pbr, "metallicFactor", &m->metal) ||
        !readFactor(r, pbr, "roughnessFactor", &m->rough)) {
      return false;
    }
  }
  return true;
}

/* A material's alphaMode and alphaCutoff, as glTF has them: OPAQUE where it
 * names no mode, and READ_CUTOFF_DEFAULT where it names no cutoff. Refused: a
 * mode glTF does not have, and a cutoff that is not a number of 0 or more. */
static bool readAlphaMode(Reader *r, const cJSON *mat, ReadMat *m) {
  const cJSON *mode = member(mat, "alphaMode");
  const cJSON *cut = member(mat, "alphaCutoff");
  double cutoff = READ_CUTOFF_DEFAULT;
  m->alphaMode = READ_ALPHA_OPAQUE;
  if (mode != NULL) {
    if (!cJSON_IsString(mode)) {
      return fail(r, "a material's alphaMode is not a string");
    }
    if (strcmp(mode->valuestring, "BLEND") == 0) {
      m->alphaMode = READ_ALPHA_BLEND;
    } else if (strcmp(mode->valuestring, "MASK") == 0) {
      m->alphaMode = READ_ALPHA_MASK;
    } else if (strcmp(mode->valuestring, "OPAQUE") != 0) {
      return fail(r, "a material's alphaMode is not one glTF has");
    }
  }
  if (cut != NULL && (!numberOf(cut, &cutoff) || !(cutoff >= 0.0))) {
    return fail(r, "a material's alphaCutoff is not a number of 0 or more");
  }
  /* Past 1 nothing is drawn, and a number that large says no more. */
  m->cutoff = cutoff > 2.0 ? 2.0f : (float)cutoff;
  return true;
}

static bool readMaterials(Reader *r, const cJSON *root) {
  const cJSON **mats;
  uint32_t i;
  int c;

  r->plain.material = (int)SCENE3D_MATERIAL_PLAIN;
  r->plain.image = -1;
  r->plain.normalImage = -1;
  r->plain.finishImage = -1;
  r->plain.normalScale = 1.0f;
  r->plain.metal = r->plain.rough = 1.0f;
  r->plain.alphaMode = READ_ALPHA_OPAQUE;
  r->plain.cutoff = (float)READ_CUTOFF_DEFAULT;
  for (c = 0; c < 4; c++) r->plain.factor[c] = 1.0f;
  if (!tableOf(r, root, "materials", SCENE3D_GLTF_READ_MATERIALS_MAX, &mats,
               &r->matCount)) {
    return false;
  }
  if (r->matCount == 0) return true;
  r->mat = (ReadMat *)calloc(r->matCount, sizeof(ReadMat));
  if (r->mat == NULL) {
    free((void *)mats);
    return fail(r, "out of memory");
  }
  for (i = 0; i < r->matCount; i++) {
    ReadMat *m = &r->mat[i];
    const cJSON *name = member(mats[i], "name");
    const cJSON *pbr = member(mats[i], "pbrMetallicRoughness");
    const cJSON *amount = member(member(mats[i], "extras"), "amount");
    double f[4];
    bool there;
    *m = r->plain;
    if (cJSON_IsString(name)) parseName(m, name->valuestring);
    for (c = 0; c < 4; c++) m->factor[c] = 1.0f;
    if (!numbersOf(r, pbr, "baseColorFactor", 4, f, &there,
                   "a material's base colour is not four numbers")) {
      free((void *)mats);
      return false;
    }
    for (c = 0; there && c < 4; c++) {
      m->factor[c] = f[c] < 0.0 ? 0.0f : f[c] > 1.0 ? 1.0f : (float)f[c];
    }
    if (!readAlphaMode(r, mats[i], m)) {
      free((void *)mats);
      return false;
    }
    if (r->textured && member(pbr, "baseColorTexture") != NULL &&
        !readTexture(r, m, member(pbr, "baseColorTexture"))) {
      free((void *)mats);
      return false;
    }
    if (r->textured && !readMaps(r, m, mats[i], pbr)) {
      free((void *)mats);
      return false;
    }
    /* The extras' amount, where it is one, is the shade's. */
    if (m->team && m->shade.kind != SCENE3D_GLTF_SHADE_SAME &&
        numberOf(amount, &f[0]) && f[0] >= 0.0 && f[0] <= 1.0) {
      m->shade.amount = (float)f[0];
    }
  }
  free((void *)mats);
  return true;
}

/* ---- transforms ---- */

/* out = a * b, column-major. out may not be a or b. */
static void matMul(double out[16], const double a[16], const double b[16]) {
  int row, col, k;
  for (col = 0; col < 4; col++) {
    for (row = 0; row < 4; row++) {
      double sum = 0.0;
      for (k = 0; k < 4; k++) sum += a[k * 4 + row] * b[col * 4 + k];
      out[col * 4 + row] = sum;
    }
  }
}

static void matIdentity(double m[16]) {
  int i;
  for (i = 0; i < 16; i++) m[i] = (i % 5 == 0) ? 1.0 : 0.0;
}

static bool matIsIdentity(const double m[16]) {
  int i;
  for (i = 0; i < 16; i++) {
    if (m[i] != ((i % 5 == 0) ? 1.0 : 0.0)) return false;
  }
  return true;
}

/* A node's own transform. */
static bool nodeMatrix(Reader *r, const cJSON *node, double m[16]) {
  double t[3], q[4], s[3], len, x, y, z, w;
  bool there;
  int i;
  if (!numbersOf(r, node, "matrix", 16, m, &there,
                 "a node's matrix is not sixteen numbers")) {
    return false;
  }
  if (there) {
    if (m[3] != 0.0 || m[7] != 0.0 || m[11] != 0.0 || m[15] != 1.0) {
      return fail(r, "a node's matrix is not a move, turn and scale");
    }
    return true;
  }
  t[0] = t[1] = t[2] = 0.0;
  q[0] = q[1] = q[2] = 0.0;
  q[3] = 1.0;
  s[0] = s[1] = s[2] = 1.0;
  if (!numbersOf(r, node, "translation", 3, t, &there,
                 "a node's translation is not three numbers") ||
      !numbersOf(r, node, "rotation", 4, q, &there,
                 "a node's rotation is not four numbers") ||
      !numbersOf(r, node, "scale", 3, s, &there,
                 "a node's scale is not three numbers")) {
    return false;
  }
  len = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  if (!(len > 1e-9) || !isfinite(len)) {
    return fail(r, "a node's rotation is not a turn");
  }
  if (len != 1.0) {
    for (i = 0; i < 4; i++) q[i] /= len;
  }
  x = q[0];
  y = q[1];
  z = q[2];
  w = q[3];
  m[0] = (1.0 - 2.0 * (y * y + z * z)) * s[0];
  m[1] = (2.0 * (x * y + z * w)) * s[0];
  m[2] = (2.0 * (x * z - y * w)) * s[0];
  m[3] = 0.0;
  m[4] = (2.0 * (x * y - z * w)) * s[1];
  m[5] = (1.0 - 2.0 * (x * x + z * z)) * s[1];
  m[6] = (2.0 * (y * z + x * w)) * s[1];
  m[7] = 0.0;
  m[8] = (2.0 * (x * z + y * w)) * s[2];
  m[9] = (2.0 * (y * z - x * w)) * s[2];
  m[10] = (1.0 - 2.0 * (x * x + y * y)) * s[2];
  m[11] = 0.0;
  m[12] = t[0];
  m[13] = t[1];
  m[14] = t[2];
  m[15] = 1.0;
  return true;
}

/* ---- primitives ---- */

static bool isFiniteVec(const float *v, int n) {
  int i;
  for (i = 0; i < n; i++) {
    if (!isfinite(v[i])) return false;
  }
  return true;
}

/* Whether a material is named in the tag when the file does not say: the
 * ones that move, and paving's is in its normal. */
static bool movedMaterial(int material) {
  return material >= (int)SCENE3D_MATERIAL_TRACK &&
         material != (int)SCENE3D_MATERIAL_PAVING;
}

/* An attribute's accessor where the primitive has it: false where it has it
 * and it is not `width` components of a type `types` allows (bits: 1 float,
 * 2 normalised byte, 4 normalised short, 8 any of the index types), or not
 * `count` long where count is not 0. */
#define TYPES_FLOAT 1
#define TYPES_UNORM8 2
#define TYPES_UNORM16 4
#define TYPES_INDEX 8
static bool attributeOf(Reader *r, const cJSON *attrs, const char *key,
                        int widthLo, int widthHi, int types, uint32_t count,
                        Acc *a, bool *there) {
  uint32_t index;
  bool ok;
  *there = member(attrs, key) != NULL;
  if (!*there) return true;
  if (!wholeOf(r, attrs, key, 0xFFFFFFFFu, true, 0, &index,
               "an attribute's accessor is not a whole number") ||
      !accessorOf(r, index, a)) {
    return false;
  }
  if (a->width < widthLo || a->width > widthHi) {
    return fail(r, "an attribute has the wrong number of components");
  }
  ok = ((types & TYPES_FLOAT) && a->comp == GLTF_FLOAT) ||
       ((types & TYPES_UNORM8) && a->comp == GLTF_UNSIGNED_BYTE &&
        a->normalized) ||
       ((types & TYPES_UNORM16) && a->comp == GLTF_UNSIGNED_SHORT &&
        a->normalized) ||
       ((types & TYPES_INDEX) && !a->normalized &&
        (a->comp == GLTF_UNSIGNED_BYTE || a->comp == GLTF_UNSIGNED_SHORT ||
         a->comp == GLTF_UNSIGNED_INT));
  if (!ok) return fail(r, "an attribute is stored in a type that is not read");
  if (count != 0 && a->count != count) {
    return fail(r, "a primitive's attributes are not all one length");
  }
  return true;
}

/* Whether a vertex's material carries nothing in tag[1], where what its
 * image's alpha does is kept (Image alpha in scene3d_types.h). */
static bool carriesNothing(const Scene3dVertex *v) {
  float material;
  if (!SCENE3D_VERTEX_NAMED(v)) return true;
  material = SCENE3D_VERTEX_MATERIAL(v->tag[0]);
  return material < SCENE3D_MATERIAL_TRACK ||
         material == SCENE3D_MATERIAL_FACING ||
         material == SCENE3D_MATERIAL_PAVING;
}

/* Puts in a vertex of a part whose material is mat what its image's alpha
 * does, where the vertex's material carries nothing else, as the material's
 * alphaMode says for a part drawn with the image (textured), and whether a
 * facing part glows. In a MASK part the vertex's own alpha counts in the cut,
 * as glTF has it, and the vertex is made solid. Any other vertex is left as
 * it is. */
static void imageAlphaOf(Scene3dVertex *v, const ReadMat *mat, bool textured) {
  float said = 0.0f;
  if (!carriesNothing(v)) return;
  if (textured && mat->alphaMode == READ_ALPHA_BLEND) {
    said = SCENE3D_IMAGE_ALPHA_BLEND;
  } else if (textured && mat->alphaMode == READ_ALPHA_MASK) {
    float cut = SCENE3D_IMAGE_ALPHA_CUT_MOST;
    if (v->rgba[3] > 0) cut = mat->cutoff * 255.0f / (float)v->rgba[3];
    if (!(cut <= SCENE3D_IMAGE_ALPHA_CUT_MOST)) {
      cut = SCENE3D_IMAGE_ALPHA_CUT_MOST;
    }
    said = SCENE3D_IMAGE_ALPHA_CUT + cut;
    v->rgba[3] = 255;
  }
  if (mat->glow && SCENE3D_VERTEX_NAMED(v) &&
      SCENE3D_VERTEX_MATERIAL(v->tag[0]) == SCENE3D_MATERIAL_FACING) {
    said += SCENE3D_FACING_GLOW;
  }
  v->tag[1] = said;
}

/* A textured primitive's map, image (-1 for none): the file's, in *have and
 * its buffer view in *view, where it is the first; otherwise the same one. */
static bool mapOfPrimitive(Reader *r, int image, int *have, uint32_t *view,
                           const char *twoOfThem) {
  uint32_t at = 0;
  if (image < 0) return true;
  /* readTexture found the image's buffer view is a whole number. */
  wholeOf(r, r->img[image], "bufferView", 0xFFFFFFFFu, true, 0, &at,
          "an image has no buffer view");
  if (*have < 0) {
    *have = image;
    *view = at;
  } else if (*have != image && *view != at) {
    return fail(r, twoOfThem);
  }
  return true;
}

static bool readPrimitive(Reader *r, const cJSON *prim, const double m[16]) {
  const cJSON *attrs = member(prim, "attributes");
  Acc pos, nor, col, uv, tag, idx;
  bool hasNor, hasCol, hasUv, hasTag, hasIdx, there, identity, mirror;
  const ReadMat *mat = &r->plain;
  uint32_t mode, n, i, tris, first, matIndex;
  double nm[9], det;
  Scene3dMesh *out = r->out;
  int k;

  if (!wholeOf(r, prim, "mode", 6u, false, GLTF_TRIANGLES, &mode,
               "a primitive's mode is not one glTF has")) {
    return false;
  }
  if (mode != GLTF_TRIANGLES) return fail(r, "a primitive that is not triangles");
  if (!cJSON_IsObject(attrs)) return fail(r, "a primitive with no attributes");
  if (member(attrs, "POSITION") == NULL) {
    return fail(r, "a primitive with no positions");
  }
  if (!attributeOf(r, attrs, "POSITION", 3, 3, TYPES_FLOAT, 0, &pos, &there)) {
    return false;
  }
  n = pos.count;
  if (!attributeOf(r, attrs, "NORMAL", 3, 3, TYPES_FLOAT, n, &nor, &hasNor) ||
      !attributeOf(r, attrs, "COLOR_0", 3, 4,
                   TYPES_FLOAT | TYPES_UNORM8 | TYPES_UNORM16, n, &col,
                   &hasCol) ||
      !attributeOf(r, attrs, "TEXCOORD_0", 2, 2,
                   TYPES_FLOAT | TYPES_UNORM8 | TYPES_UNORM16, n, &uv,
                   &hasUv) ||
      !attributeOf(r, attrs, "_TAG", 2, 2, TYPES_FLOAT, n, &tag, &hasTag) ||
      !attributeOf(r, prim, "indices", 1, 1, TYPES_INDEX, 0, &idx, &hasIdx)) {
    return false;
  }
  tris = hasIdx ? idx.count : n;
  if (tris % 3 != 0) {
    return fail(r, "a primitive's corners are not a whole number of triangles");
  }
  tris /= 3;
  if (n > SCENE3D_GLTF_READ_VERTS_MAX - out->vertCount) {
    return fail(r, "too many vertices");
  }
  if (tris > SCENE3D_GLTF_READ_TRIS_MAX - out->indexCount / 3u) {
    return fail(r, "too many triangles");
  }
  if (member(prim, "material") != NULL) {
    if (!wholeOf(r, prim, "material", 0xFFFFFFFFu, true, 0, &matIndex,
                 "a primitive's material is not a whole number")) {
      return false;
    }
    if (matIndex >= r->matCount) {
      return fail(r, "a primitive's material is not there");
    }
    mat = &r->mat[matIndex];
  }
  if (r->textured) {
    /* Read for a texture: only a textured part keeps its coordinates, and
       white water is drawn as the built-in models draw it. */
    if (mat->image < 0 || mat->material == (int)SCENE3D_MATERIAL_BOW_WAVE ||
        mat->material == (int)SCENE3D_MATERIAL_FOAM) {
      hasUv = false;
    }
    if (hasUv) {
      uint32_t view = 0;
      /* readTexture found the image's buffer view is a whole number. */
      wholeOf(r, r->img[mat->image], "bufferView", 0xFFFFFFFFu, true, 0,
              &view, "an image has no buffer view");
      if (r->image < 0) {
        r->image = mat->image;
        r->imageView = view;
      } else if (r->image != mat->image && r->imageView != view) {
        return fail(r, "the file has two different images; a model takes one");
      }
      /* The first to name a map gives its scale or factors; every other
         must name the same. */
      bool firstNormal = r->normalImg < 0, firstFinish = r->finishImg < 0;
      if (!mapOfPrimitive(r, mat->normalImage, &r->normalImg, &r->normalView,
                          "the file has two different normal maps; a model "
                          "takes one") ||
          !mapOfPrimitive(r, mat->finishImage, &r->finishImg, &r->finishView,
                          "the file has two different finish maps; a model "
                          "takes one")) {
        return false;
      }
      if (mat->normalImage >= 0) {
        if (firstNormal) {
          r->normalScale = mat->normalScale;
        } else if (r->normalScale != mat->normalScale) {
          return fail(r, "the normal map is named with two different scales");
        }
      }
      if (mat->finishImage >= 0) {
        if (firstFinish) {
          r->metal = mat->metal;
          r->rough = mat->rough;
        } else if (r->metal != mat->metal || r->rough != mat->rough) {
          return fail(r, "the finish map is named with two different "
                         "metallicFactor or roughnessFactor");
        }
      }
    }
  }

  /* The normals' turn: the inverse of the transform's transpose, which is
     its cofactors over its determinant; the determinant's sign is all that
     is kept of it, since the normals are made unit length again. */
  identity = matIsIdentity(m);
  det = m[0] * (m[5] * m[10] - m[9] * m[6]) -
        m[4] * (m[1] * m[10] - m[9] * m[2]) +
        m[8] * (m[1] * m[6] - m[5] * m[2]);
  if (!(fabs(det) > 1e-12) || !isfinite(det)) {
    return fail(r, "a node's transform flattens the model");
  }
  mirror = det < 0.0;
  {
    double sign = mirror ? -1.0 : 1.0;
    /* Row by row, nm[row * 3 + col] the cofactor of the transform's entry
       at that row and column (the transform is column-major). */
    nm[0] = sign * (m[5] * m[10] - m[9] * m[6]);
    nm[1] = sign * (m[9] * m[2] - m[1] * m[10]);
    nm[2] = sign * (m[1] * m[6] - m[5] * m[2]);
    nm[3] = sign * (m[8] * m[6] - m[4] * m[10]);
    nm[4] = sign * (m[0] * m[10] - m[8] * m[2]);
    nm[5] = sign * (m[4] * m[2] - m[0] * m[6]);
    nm[6] = sign * (m[4] * m[9] - m[8] * m[5]);
    nm[7] = sign * (m[8] * m[1] - m[0] * m[9]);
    nm[8] = sign * (m[0] * m[5] - m[4] * m[1]);
  }

  if (!scene3dMeshReserve(out, n, tris * 3u)) return fail(r, "out of memory");
  first = out->vertCount;
  for (i = 0; i < n; i++) {
    Scene3dVertex *v = &out->verts[first + i];
    for (k = 0; k < 3; k++) v->pos[k] = floatAt(&pos, i, k);
    if (!isFiniteVec(v->pos, 3)) return fail(r, "a position is not finite");
    if (!identity) {
      double p[3];
      for (k = 0; k < 3; k++) {
        p[k] = m[k] * v->pos[0] + m[4 + k] * v->pos[1] +
               m[8 + k] * v->pos[2] + m[12 + k];
        /* Checked before it is made a float, which it might not fit. */
        if (!(fabs(p[k]) <= (double)SCENE3D_GLTF_READ_COORD_MAX)) {
          return fail(r, "a vertex is too far from the model's origin");
        }
      }
      for (k = 0; k < 3; k++) v->pos[k] = (float)p[k];
    }
    for (k = 0; k < 3; k++) {
      if (!(fabsf(v->pos[k]) <= SCENE3D_GLTF_READ_COORD_MAX)) {
        return fail(r, "a vertex is too far from the model's origin");
      }
    }
    v->normal[0] = v->normal[1] = v->normal[2] = 0.0f;
    if (hasNor) {
      for (k = 0; k < 3; k++) v->normal[k] = floatAt(&nor, i, k);
      if (!isFiniteVec(v->normal, 3)) return fail(r, "a normal is not finite");
      {
        /* NORMAL is unit length. One far from it is made so (a writer's
           file is within a rounding of it and is left exactly as it is), so
           that the material's number times it is the length that names the
           material. */
        double len = sqrt((double)v->normal[0] * v->normal[0] +
                          (double)v->normal[1] * v->normal[1] +
                          (double)v->normal[2] * v->normal[2]);
        if (!(len >= 0.5 && len <= 2.0)) {
          for (k = 0; k < 3; k++) {
            v->normal[k] = len > 1e-30 ? (float)(v->normal[k] / len) : 0.0f;
          }
        }
      }
      if (!identity) {
        double q[3], len;
        for (k = 0; k < 3; k++) {
          q[k] = nm[k * 3] * v->normal[0] + nm[k * 3 + 1] * v->normal[1] +
                 nm[k * 3 + 2] * v->normal[2];
        }
        len = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        if (!isfinite(len)) {
          return fail(r, "a node's transform turns a normal to nothing");
        }
        for (k = 0; k < 3; k++) {
          v->normal[k] = len > 1e-30 ? (float)(q[k] / len) : 0.0f;
        }
      }
    }
    v->rgba[0] = v->rgba[1] = v->rgba[2] = v->rgba[3] = 255;
    if (hasCol) {
      if (col.comp == GLTF_FLOAT) {
        for (k = 0; k < col.width; k++) {
          if (!isfinite(floatAt(&col, i, k))) {
            return fail(r, "a colour is not finite");
          }
        }
      }
      for (k = 0; k < col.width; k++) v->rgba[k] = colourAt(&col, i, k);
    }
    for (k = 0; k < 4; k++) {
      if (mat->factor[k] != 1.0f) {
        v->rgba[k] = (uint8_t)((float)v->rgba[k] * mat->factor[k] + 0.5f);
      }
    }
    if (mat->team && mat->cls != SCENE3D_PIECE_CLASS_TEAM) {
      /* A piece's colour class: the shade times the vertex's own colour. */
      uint8_t shade[4] = { 0, 0, 0, 255 };
      scene3dGltfShadeApply(&mat->shade, r->team, shade);
      for (k = 0; k < 3; k++) {
        v->rgba[k] = (uint8_t)(((unsigned)shade[k] * v->rgba[k] + 127u) / 255u);
      }
    } else if (mat->team) {
      scene3dGltfShadeApply(&mat->shade, r->team, v->rgba);
    }
    v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
    if (hasUv) {
      for (k = 0; k < 2; k++) {
        v->uv[k] = uv.comp == GLTF_FLOAT ? floatAt(&uv, i, k)
                                         : (float)compAt(&uv, i, k);
      }
      if (!isFiniteVec(v->uv, 2)) {
        return fail(r, "a texture coordinate is not finite");
      }
      if (r->textured && mat->uvMoved) {
        double u = v->uv[0], w = v->uv[1];
        double mu = mat->uv[0] * u + mat->uv[1] * w + mat->uv[2];
        double mv = mat->uv[3] * u + mat->uv[4] * w + mat->uv[5];
        if (!(fabs(mu) <= (double)SCENE3D_GLTF_READ_UV_MAX) ||
            !(fabs(mv) <= (double)SCENE3D_GLTF_READ_UV_MAX)) {
          return fail(r, "a texture coordinate is too far from 0");
        }
        v->uv[0] = (float)mu;
        v->uv[1] = (float)mv;
      }
      if (r->textured && (!(fabsf(v->uv[0]) <= SCENE3D_GLTF_READ_UV_MAX) ||
                          !(fabsf(v->uv[1]) <= SCENE3D_GLTF_READ_UV_MAX))) {
        return fail(r, "a texture coordinate is too far from 0");
      }
    }
    r->work[first + i] = WORK_NONE;
    if (r->pieceVert != NULL) {
      ReadPieceVert *pv = &r->pieceVert[first + i];
      pv->ifMask = mat->piece.ifMask;
      pv->notMask = mat->piece.notMask;
      pv->flags = (uint8_t)((mat->piece.rim ? 1u : 0u) |
                            (mat->piece.parapet ? 2u : 0u) |
                            (mat->piece.smoke ? 4u : 0u));
      pv->cls = (uint8_t)(mat->team ? mat->cls : SCENE3D_PIECE_CLASSES);
      pv->weather = (uint8_t)mat->piece.weather;
    }
    /* A track's side: by its name, or as the drawer has it by x. */
    r->side[first + i] = (uint8_t)(mat->side != 0 ? mat->side
                                   : v->pos[0] < 0.0f ? 1 : 2);
    if (hasTag) {
      v->tag[0] = floatAt(&tag, i, 0);
      v->tag[1] = floatAt(&tag, i, 1);
      if (!isFiniteVec(v->tag, 2)) return fail(r, "a tag is not finite");
      /* tag[0] is taken apart as a whole number of SCENE3D_LEAF_ANCHOR_STEP
         and a material, which holds only for values a float keeps whole;
         one past that is refused with the others that cannot be read. */
      if (!(fabsf(v->tag[0]) < 16777216.0f)) {
        return fail(r, "a tag is too large");
      }
    } else if (mat->noNormal || movedMaterial(mat->material)) {
      v->tag[0] = (float)mat->material;
      v->tag[1] = 0.0f;
      r->work[first + i] = (uint8_t)mat->material;
    } else {
      v->tag[0] = SCENE3D_TAG_NONE;
      v->tag[1] = 0.0f;
    }
    /* A wing carries the material it is drawn as, which its part's name
       says, whatever _TAG says. */
    if (SCENE3D_VERTEX_NAMED(v) &&
        SCENE3D_VERTEX_MATERIAL(v->tag[0]) == SCENE3D_MATERIAL_WING) {
      v->tag[1] = mat->glow ? SCENE3D_MATERIAL_GLOW : SCENE3D_MATERIAL_PLAIN;
    }
  }
  if (r->textured && hasUv) {
    /* The drawer takes a coordinate below 0 for none: the primitive is moved
       by whole repeats of the image, which change nothing drawn, until none
       is. One of 0 or more is left exactly as it is. */
    float least[2];
    least[0] = least[1] = 0.0f;
    for (i = 0; i < n; i++) {
      for (k = 0; k < 2; k++) {
        if (out->verts[first + i].uv[k] < least[k]) {
          least[k] = out->verts[first + i].uv[k];
        }
      }
    }
    for (k = 0; k < 2; k++) {
      if (least[k] < 0.0f) {
        float whole = ceilf(-least[k]);
        for (i = 0; i < n; i++) out->verts[first + i].uv[k] += whole;
      }
    }
  }
  for (i = first; i < first + n; i++) {
    imageAlphaOf(&out->verts[i], mat, r->textured && hasUv);
  }
  for (i = 0; i < tris * 3u; i++) {
    uint32_t at = hasIdx ? (uint32_t)compAt(&idx, i, 0) : i;
    if (at >= n) return fail(r, "an index past the primitive's vertices");
    out->indices[out->indexCount + i] = first + at;
  }
  if (mirror) {
    /* A mirrored triangle faces in: wound the other way it faces out. */
    for (i = 0; i < tris * 3u; i += 3) {
      uint32_t *t = &out->indices[out->indexCount + i];
      uint32_t swap = t[1];
      t[1] = t[2];
      t[2] = swap;
    }
  }
  if (!hasNor) {
    /* Each vertex the average of its faces' directions, by their area. */
    for (i = 0; i < tris * 3u; i += 3) {
      const uint32_t *t = &out->indices[out->indexCount + i];
      const float *p0 = out->verts[t[0]].pos, *p1 = out->verts[t[1]].pos;
      const float *p2 = out->verts[t[2]].pos;
      float e1[3], e2[3], c[3];
      int corner;
      for (k = 0; k < 3; k++) {
        e1[k] = p1[k] - p0[k];
        e2[k] = p2[k] - p0[k];
      }
      c[0] = e1[1] * e2[2] - e1[2] * e2[1];
      c[1] = e1[2] * e2[0] - e1[0] * e2[2];
      c[2] = e1[0] * e2[1] - e1[1] * e2[0];
      for (corner = 0; corner < 3; corner++) {
        for (k = 0; k < 3; k++) out->verts[t[corner]].normal[k] += c[k];
      }
    }
    for (i = first; i < first + n; i++) {
      float *q = out->verts[i].normal;
      float len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
      for (k = 0; k < 3; k++) q[k] = len > 1e-30f ? q[k] / len : 0.0f;
    }
  }
  /* The material in the normal's length, or the normal left free where
     the tag names it. Whether it turns with the turret is noted, for the
     mark it is given once the model is read (markTurret). */
  for (i = first; i < first + n; i++) {
    Scene3dVertex *v = &out->verts[i];
    r->turret[i] = (uint8_t)(r->inTurret > 0 ? READ_TURRET_NODE
                             : mat->turret   ? READ_TURRET_NAMED
                                             : 0);
    if (SCENE3D_VERTEX_NAMED(v)) {
      if (mat->noNormal) v->normal[0] = v->normal[1] = v->normal[2] = 0.0f;
    } else {
      float len = (float)mat->material;
      for (k = 0; k < 3; k++) v->normal[k] *= len;
    }
  }
  out->vertCount += n;
  out->indexCount += tris * 3u;
  return true;
}

static bool readMeshOf(Reader *r, uint32_t index, const double m[16]) {
  const cJSON *prims, *prim;
  if (index >= r->meshCount) return fail(r, "a node's mesh is not there");
  prims = member(r->mesh[index], "primitives");
  if (!cJSON_IsArray(prims)) return fail(r, "a mesh with no primitives");
  cJSON_ArrayForEach(prim, prims) {
    if (++r->prims > SCENE3D_GLTF_READ_PRIMS_MAX) {
      return fail(r, "too many primitives");
    }
    if (!cJSON_IsObject(prim)) return fail(r, "a primitive is not an object");
    if (!readPrimitive(r, prim, m)) return false;
  }
  return true;
}

/* Whether a node's name is "turret", read as a material's name is: in any
 * case, and with Blender's ".001" on a name it has seen twice. */
static bool isTurretName(const cJSON *name) {
  static const char kTurret[] = "turret";
  const char *s;
  size_t i;
  if (!cJSON_IsString(name)) return false;
  s = name->valuestring;
  for (i = 0; kTurret[i] != '\0'; i++) {
    char c = s[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (c != kTurret[i]) return false;
  }
  if (s[i] == '\0') return true;
  if (s[i] != '.' || s[i + 1] == '\0') return false;
  for (i++; s[i] != '\0'; i++) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

static bool visitNode(Reader *r, uint32_t index, const double parent[16],
                      uint32_t depth) {
  const cJSON *node, *children, *child;
  double local[16], world[16];
  uint32_t meshIndex, childIndex;
  bool turret;

  if (index >= r->nodeCount) return fail(r, "a node that is not there");
  if (depth >= SCENE3D_GLTF_READ_DEPTH_MAX) {
    return fail(r, "nodes are nested too deep");
  }
  if (r->visited[index]) {
    return fail(r, "a node is reached twice, or nodes are in a loop");
  }
  r->visited[index] = 1;
  node = r->node[index];
  if (!cJSON_IsObject(node)) return fail(r, "a node is not an object");
  if (!nodeMatrix(r, node, local)) return false;
  matMul(world, parent, local);
  turret = isTurretName(member(node, "name"));
  if (turret) {
    /* The first turret node's origin is the point the turret turns about. */
    if (!r->turretNode) {
      r->turretNode = true;
      r->turretAt[0] = world[12];
      r->turretAt[1] = world[14];
    }
    r->inTurret++;
  }
  if (member(node, "mesh") != NULL) {
    if (!wholeOf(r, node, "mesh", 0xFFFFFFFFu, true, 0, &meshIndex,
                 "a node's mesh is not a whole number") ||
        !readMeshOf(r, meshIndex, world)) {
      return false;
    }
  }
  children = member(node, "children");
  if (children != NULL && !cJSON_IsArray(children)) {
    return fail(r, "a node's children are not a list");
  }
  cJSON_ArrayForEach(child, children) {
    double v;
    if (!numberOf(child, &v) || v < 0.0 || v != floor(v) ||
        v >= (double)r->nodeCount) {
      return fail(r, "a node's child is not there");
    }
    childIndex = (uint32_t)v;
    if (!visitNode(r, childIndex, world, depth + 1u)) return false;
  }
  if (turret) r->inTurret--;
  return true;
}

/* The nodes the default scene draws. */
static bool readScene(Reader *r, const cJSON *root) {
  const cJSON **scenes = NULL;
  uint32_t sceneCount = 0, sceneIndex, i;
  double identity[16];
  bool ok = true;

  matIdentity(identity);
  if (!tableOf(r, root, "scenes", SCENE3D_GLTF_READ_ARRAYS_MAX, &scenes,
               &sceneCount) ||
      !wholeOf(r, root, "scene", 0xFFFFFFFFu, false, 0, &sceneIndex,
               "the scene is not a whole number")) {
    free((void *)scenes);
    return false;
  }
  if (sceneCount > 0) {
    const cJSON *nodes, *item;
    if (sceneIndex >= sceneCount) {
      free((void *)scenes);
      return fail(r, "the scene is not there");
    }
    nodes = member(scenes[sceneIndex], "nodes");
    if (nodes != NULL && !cJSON_IsArray(nodes)) {
      ok = fail(r, "a scene's nodes are not a list");
    }
    cJSON_ArrayForEach(item, nodes) {
      double v;
      if (!ok) break;
      if (!numberOf(item, &v) || v < 0.0 || v != floor(v) ||
          v >= (double)r->nodeCount) {
        ok = fail(r, "a scene's node is not there");
      } else {
        ok = visitNode(r, (uint32_t)v, identity, 0);
      }
    }
    free((void *)scenes);
    return ok;
  } else if (member(root, "scene") != NULL) {
    return fail(r, "the scene is not there");
  }
  /* No scene: every node that is no node's child. */
  {
    uint8_t *child = (uint8_t *)calloc(r->nodeCount + 1u, 1);
    if (child == NULL) return fail(r, "out of memory");
    for (i = 0; i < r->nodeCount; i++) {
      const cJSON *item;
      cJSON_ArrayForEach(item, member(r->node[i], "children")) {
        double v;
        if (numberOf(item, &v) && v >= 0.0 && v < (double)r->nodeCount &&
            v == floor(v)) {
          child[(uint32_t)v] = 1;
        }
      }
    }
    for (i = 0; ok && i < r->nodeCount; i++) {
      if (!child[i]) ok = visitNode(r, i, identity, 0);
    }
    free(child);
  }
  return ok;
}

/* ---- tags worked out from the shape ---- */

typedef struct ZY {
  float z, y;
} ZY;

/* A corner of a track's outline and its place round it. */
typedef struct Corner {
  ZY       at;
  uint32_t index;
} Corner;

static int compareZY(const void *a, const void *b) {
  const ZY *p = (const ZY *)a, *q = (const ZY *)b;
  if (p->z != q->z) return p->z < q->z ? -1 : 1;
  if (p->y != q->y) return p->y < q->y ? -1 : 1;
  return 0;
}

static int compareCorner(const void *a, const void *b) {
  return compareZY(&((const Corner *)a)->at, &((const Corner *)b)->at);
}

static double turnZY(ZY o, ZY a, ZY b) {
  return ((double)a.z - o.z) * ((double)b.y - o.y) -
         ((double)a.y - o.y) * ((double)b.z - o.z);
}

/* One side's track: how far round its loop each vertex is, as addTrack in
 * scene3d_models.c puts it. The loop is the outline of the track seen from
 * the side, (z, y), counter-clockwise from its frontmost point (the lower
 * where two are as far forward), stretched to a whole number of links;
 * for a built-in track that is the loop it was made round, so a vertex on
 * it carries exactly what the built-in's does. A vertex inside the outline
 * carries what the nearest vertex on it that shares a triangle with it
 * carries, as the inner edge of a built-in track's band does; with none, it
 * takes the place on the outline that a line from the outline's middle
 * through the vertex meets. A vertex whose every triangle runs from the
 * loop's end back to its start carries the loop's end in place of its
 * start. */
static bool workTrack(Reader *r, int side) {
  Scene3dMesh *m = r->out;
  uint32_t n = 0, h = 0, i, k, t;
  ZY *pts = NULL, *hull = NULL, mid;
  float *at = NULL, *arc = NULL, *nearest = NULL, round, links, fit, whole;
  uint32_t *local = NULL, *tris = NULL, *lifts = NULL;
  uint8_t *onLoop = NULL;
  Corner *corners = NULL;
  double *turn = NULL;
  const double kRound = 6.283185307179586;
  bool ok = false;

  for (i = 0; i < m->vertCount; i++) {
    if (r->work[i] == (uint8_t)SCENE3D_MATERIAL_TRACK && r->side[i] == side) n++;
  }
  if (n == 0) return true;
  pts = (ZY *)malloc(n * sizeof(ZY));
  hull = (ZY *)malloc((2u * n + 1u) * sizeof(ZY));
  at = (float *)malloc((2u * n + 2u) * sizeof(float));
  arc = (float *)malloc(n * sizeof(float));
  nearest = (float *)malloc(n * sizeof(float));
  local = (uint32_t *)malloc(m->vertCount * sizeof(uint32_t));
  tris = (uint32_t *)calloc(n, sizeof(uint32_t));
  lifts = (uint32_t *)calloc(n, sizeof(uint32_t));
  onLoop = (uint8_t *)calloc(n, 1);
  if (pts == NULL || hull == NULL || at == NULL || arc == NULL ||
      nearest == NULL || local == NULL || tris == NULL || lifts == NULL ||
      onLoop == NULL) {
    goto done;
  }
  for (i = 0, k = 0; i < m->vertCount; i++) {
    local[i] = 0xFFFFFFFFu;
    if (r->work[i] == (uint8_t)SCENE3D_MATERIAL_TRACK && r->side[i] == side) {
      pts[k].z = m->verts[i].pos[2];
      pts[k].y = m->verts[i].pos[1];
      local[i] = k++;
    }
  }
  /* The outline: a convex hull, lower run first, which is counter-clockwise
     seen with z to the right and y up. */
  {
    ZY *sorted = (ZY *)malloc(n * sizeof(ZY));
    uint32_t lower;
    if (sorted == NULL) goto done;
    memcpy(sorted, pts, n * sizeof(ZY));
    qsort(sorted, n, sizeof(ZY), compareZY);
    for (i = 0; i < n; i++) {
      while (h >= 2 && turnZY(hull[h - 2], hull[h - 1], sorted[i]) <= 0.0) h--;
      hull[h++] = sorted[i];
    }
    lower = h + 1u;
    for (i = n - 1u; i-- > 0;) {
      while (h >= lower && turnZY(hull[h - 2], hull[h - 1], sorted[i]) <= 0.0) {
        h--;
      }
      hull[h++] = sorted[i];
    }
    free(sorted);
    if (h > 1) h--; /* the first point again */
  }
  if (h < 3) {
    for (i = 0; i < m->vertCount; i++) {
      if (local[i] != 0xFFFFFFFFu) m->verts[i].tag[1] = 0.0f;
    }
    ok = true;
    goto done;
  }
  corners = (Corner *)malloc(h * sizeof(Corner));
  turn = (double *)malloc((h + 1u) * sizeof(double));
  if (corners == NULL || turn == NULL) goto done;
  /* How far round each corner is, summed as addTrack sums it. */
  round = 0.0f;
  mid.z = mid.y = 0.0f;
  for (k = 0; k < h; k++) {
    uint32_t j = (k + 1u) % h;
    float dz = hull[j].z - hull[k].z, dy = hull[j].y - hull[k].y;
    at[k] = round;
    round += sqrtf(dz * dz + dy * dy);
    mid.z += hull[k].z / (float)h;
    mid.y += hull[k].y / (float)h;
  }
  at[h] = round;
  links = round * TRACK_LINKS_PER_SQUARE;
  fit = links > 0.0f ? floorf(links + 0.5f) / links : 0.0f;
  whole = round * fit;
  /* The corners in order of place, to find a vertex among them, and the
     way each lies from the middle, which turns one way all round the
     outline: unwound, it rises from the first corner to the last. */
  for (k = 0; k < h; k++) {
    corners[k].at = hull[k];
    corners[k].index = k;
    turn[k] = atan2((double)hull[k].y - mid.y, (double)hull[k].z - mid.z);
    if (k > 0 && turn[k] < turn[k - 1]) turn[k] += kRound;
  }
  turn[h] = turn[0] + kRound;
  qsort(corners, h, sizeof(Corner), compareCorner);

  for (i = 0; i < n; i++) {
    ZY p = pts[i];
    float a = 0.0f;
    bool found = false;
    {
      Corner key, *hit;
      key.at = p;
      key.index = 0;
      hit = (Corner *)bsearch(&key, corners, h, sizeof(Corner), compareCorner);
      if (hit != NULL) {
        a = at[hit->index];
        found = true;
        onLoop[i] = 1;
      }
    }
    if (!found && (p.z != mid.z || p.y != mid.y)) {
      double dz = (double)p.z - mid.z, dy = (double)p.y - mid.y;
      double way = atan2(dy, dz);
      uint32_t lo = 0, hi = h, tries;
      while (way < turn[0]) way += kRound;
      while (way >= turn[h]) way -= kRound;
      /* The edge whose corners lie either side of the vertex's way, then
         the ones beside it should rounding put the line on one of them. */
      while (hi - lo > 1u) {
        uint32_t half = (lo + hi) / 2u;
        if (turn[half] <= way) {
          lo = half;
        } else {
          hi = half;
        }
      }
      for (tries = 0; tries < 3u && !found; tries++) {
        /* lo, then the edge before it, then the edge after it. */
        uint32_t e = (lo + h + (tries == 1 ? h - 1u : tries == 2 ? 1u : 0u)) % h;
        uint32_t j = (e + 1u) % h;
        double ez = (double)hull[j].z - hull[e].z;
        double ey = (double)hull[j].y - hull[e].y;
        double wz = (double)hull[e].z - mid.z, wy = (double)hull[e].y - mid.y;
        double across = dz * ey - dy * ez, s, u;
        if (fabs(across) < 1e-18) continue;
        s = (wz * ey - wy * ez) / across;
        u = (wz * dy - wy * dz) / across;
        if (s > 0.0 && u >= -1e-9 && u <= 1.0 + 1e-9) {
          if (u < 0.0) u = 0.0;
          if (u > 1.0) u = 1.0;
          a = at[e] + (float)(u * (double)(at[e + 1u] - at[e]));
          found = true;
          /* On an edge of the outline where the line meets it there. */
          if (fabs(s - 1.0) < 1e-6) onLoop[i] = 1;
        }
      }
    }
    arc[i] = a * fit;
    nearest[i] = -1.0f;
  }
  /* A vertex inside the outline takes its nearest neighbour's on it. */
  for (t = 0; t + 2u < m->indexCount; t += 3) {
    uint32_t c[3], v[3];
    int a, b;
    bool all = true;
    for (a = 0; a < 3; a++) {
      v[a] = m->indices[t + (uint32_t)a];
      c[a] = local[v[a]];
      if (c[a] == 0xFFFFFFFFu) all = false;
    }
    if (!all) continue;
    for (a = 0; a < 3; a++) {
      const float *p = m->verts[v[a]].pos;
      if (onLoop[c[a]]) continue;
      for (b = 0; b < 3; b++) {
        const float *q = m->verts[v[b]].pos;
        float d;
        if (!onLoop[c[b]]) continue;
        d = (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) +
            (p[2] - q[2]) * (p[2] - q[2]);
        if (nearest[c[a]] < 0.0f || d < nearest[c[a]]) {
          nearest[c[a]] = d;
          arc[c[a]] = arc[c[b]];
        }
      }
    }
  }
  /* Where the loop meets itself. */
  for (t = 0; t + 2u < m->indexCount; t += 3) {
    uint32_t c[3];
    int a, b;
    bool all = true;
    for (a = 0; a < 3; a++) {
      c[a] = local[m->indices[t + (uint32_t)a]];
      if (c[a] == 0xFFFFFFFFu) all = false;
    }
    if (!all) continue;
    for (a = 0; a < 3; a++) {
      bool lift = false;
      for (b = 0; b < 3; b++) {
        if (arc[c[b]] - arc[c[a]] > whole * 0.5f) lift = true;
      }
      tris[c[a]]++;
      if (lift) lifts[c[a]]++;
    }
  }
  for (i = 0; i < m->vertCount; i++) {
    uint32_t q = local[i];
    if (q == 0xFFFFFFFFu) continue;
    m->verts[i].tag[1] = arc[q] + (tris[q] > 0 && lifts[q] == tris[q] ? whole
                                                                       : 0.0f);
  }
  ok = true;
done:
  free(pts);
  free(hull);
  free(at);
  free(arc);
  free(nearest);
  free(local);
  free(tris);
  free(lifts);
  free(onLoop);
  free(corners);
  free(turn);
  return ok;
}

/* A flag: how far each vertex is from the pole, along the flag's longer
 * level axis from the end the pole is at, as the base's flag and the
 * aerial's pennant carry it. The pole is the nearest other vertex at or
 * above the flag's foot; with none, it is at the end where the flag is
 * taller. */
static void workFlag(Reader *r) {
  Scene3dMesh *m = r->out;
  float lo[3] = { 0.0f, 0.0f, 0.0f }, hi[3] = { 0.0f, 0.0f, 0.0f };
  float end[2], best[2];
  uint32_t i, n = 0;
  int axis, cross, pick;

  for (i = 0; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    int k;
    if (r->work[i] != (uint8_t)SCENE3D_MATERIAL_CLOTH) continue;
    for (k = 0; k < 3; k++) {
      if (n == 0 || p[k] < lo[k]) lo[k] = p[k];
      if (n == 0 || p[k] > hi[k]) hi[k] = p[k];
    }
    n++;
  }
  if (n == 0) return;
  axis = hi[0] - lo[0] >= hi[2] - lo[2] ? 0 : 2;
  cross = 2 - axis;
  end[0] = lo[axis];
  end[1] = hi[axis];
  best[0] = best[1] = -1.0f;
  for (i = 0; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    float midCross = (lo[cross] + hi[cross]) * 0.5f, dc = p[cross] - midCross;
    int e;
    if (r->work[i] == (uint8_t)SCENE3D_MATERIAL_CLOTH || p[1] < lo[1]) {
      continue;
    }
    for (e = 0; e < 2; e++) {
      float da = p[axis] - end[e], d = da * da + dc * dc;
      if (best[e] < 0.0f || d < best[e]) best[e] = d;
    }
  }
  if (best[0] >= 0.0f) {
    pick = best[0] <= best[1] ? 0 : 1;
  } else {
    /* How tall the flag is at each end, a tenth of its length in. */
    float tall[2][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0f } }, reach = (hi[axis] - lo[axis]) * 0.1f;
    bool seen[2] = { false, false };
    int e;
    for (i = 0; i < m->vertCount; i++) {
      const float *p = m->verts[i].pos;
      if (r->work[i] != (uint8_t)SCENE3D_MATERIAL_CLOTH) continue;
      for (e = 0; e < 2; e++) {
        if (fabsf(p[axis] - end[e]) > reach) continue;
        if (!seen[e] || p[1] < tall[e][0]) tall[e][0] = p[1];
        if (!seen[e] || p[1] > tall[e][1]) tall[e][1] = p[1];
        seen[e] = true;
      }
    }
    pick = seen[1] && tall[1][1] - tall[1][0] > tall[0][1] - tall[0][0] ? 1 : 0;
  }
  for (i = 0; i < m->vertCount; i++) {
    float along;
    if (r->work[i] != (uint8_t)SCENE3D_MATERIAL_CLOTH) continue;
    along = pick == 0 ? m->verts[i].pos[axis] - end[0]
                      : end[1] - m->verts[i].pos[axis];
    m->verts[i].tag[1] = along > 0.0f ? along : 0.0f;
  }
}

/* How far the wind moves a tree's vertex at height y: as scene3dModelTree
 * has it, and as a forest's middle has it (scene3d_ground.c). */
static float leafSway(float y) {
  float up = (y - 0.08f) / 0.72f;
  if (up < 0.0f) up = 0.0f;
  if (up > 1.0f) up = 1.0f;
  return up * sqrtf(up);
}

static float canopySway(float y) {
  float t = (y - 0.10f) / (0.97f * 0.72f);
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  return t * sqrtf(t);
}

static bool workTags(Reader *r) {
  Scene3dMesh *m = r->out;
  uint32_t i;
  if (!workTrack(r, 1) || !workTrack(r, 2)) {
    return fail(r, "out of memory");
  }
  workFlag(r);
  for (i = 0; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    int work = r->work[i];
    if (work == (int)SCENE3D_MATERIAL_LEAVES ||
        work == (int)SCENE3D_MATERIAL_LEAVES_FAR) {
      v->tag[1] = leafSway(v->pos[1]);
    } else if (work == (int)SCENE3D_MATERIAL_CANOPY) {
      v->tag[1] = canopySway(v->pos[1]);
    } else if (work == (int)SCENE3D_MATERIAL_TUFT) {
      v->tag[0] = SCENE3D_MATERIAL_TUFT +
                  SCENE3D_LEAF_ANCHOR(v->pos[0], v->pos[2]);
      v->tag[1] = v->pos[1] + 0.02f;
      if (v->tag[1] < 0.0f) v->tag[1] = 0.0f;
    } else if (work == (int)SCENE3D_MATERIAL_GUN) {
      v->tag[1] = 1.0f;
    } else if (work == (int)SCENE3D_MATERIAL_BOW_WAVE ||
               work == (int)SCENE3D_MATERIAL_FOAM) {
      v->tag[1] = 0.30f;
    }
  }
  return true;
}

/* A double as a pivot's x or z: held to a square either way of the origin,
 * which is past what a mark keeps (scene3dVertexMarkTurret), so that a node
 * put anywhere at all is a number a float holds. */
static float turretPivot(double at) {
  if (!(at > -1.0)) return -1.0f;
  if (at > 1.0) return 1.0f;
  return (float)at;
}

/* Marks the vertices that turn with the turret (SCENE3D_TURRET_MARK). Where
 * any vertex is in a turret node, those turn and no others, about the first
 * turret node's origin. Otherwise the parts named "turret" turn: about the
 * first turret node's origin where the model has such a node with nothing
 * in it, and with no turret node about the middle of those parts, x and z
 * each halfway between the furthest of them either way. A mark the file's
 * own tags gave any other vertex is taken off. */
static void markTurret(Reader *r) {
  Scene3dMesh *m = r->out;
  float lo[2] = { 0.0f, 0.0f }, hi[2] = { 0.0f, 0.0f }, at[2];
  uint8_t least = READ_TURRET_NAMED;
  bool any = false;
  uint32_t i;
  for (i = 0; i < m->vertCount; i++) {
    if (r->turret[i] == READ_TURRET_NODE) {
      least = READ_TURRET_NODE;
      break;
    }
  }
  for (i = 0; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    if (r->turret[i] < least) {
      scene3dVertexUnmarked(&m->verts[i], &m->verts[i]);
      continue;
    }
    if (!any || p[0] < lo[0]) lo[0] = p[0];
    if (!any || p[0] > hi[0]) hi[0] = p[0];
    if (!any || p[2] < lo[1]) lo[1] = p[2];
    if (!any || p[2] > hi[1]) hi[1] = p[2];
    any = true;
  }
  if (!any) return;
  if (r->turretNode) {
    at[0] = turretPivot(r->turretAt[0]);
    at[1] = turretPivot(r->turretAt[1]);
  } else {
    at[0] = (lo[0] + hi[0]) * 0.5f;
    at[1] = (lo[1] + hi[1]) * 0.5f;
  }
  for (i = 0; i < m->vertCount; i++) {
    if (r->turret[i] >= least) {
      scene3dVertexMarkTurret(&m->verts[i], at[0], at[1]);
    }
  }
}

/* ---- the image ---- */

static const uint8_t kPngSignature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A,
                                          0x1A, 0x0A };

/* The bytes a PNG's pixel data inflates to by its header: a filter byte and
 * the packed pixels of each row, of each of Adam7's seven passes where it is
 * interlaced. 0 for a header this cannot be, which stb_image refuses too. */
static size_t pngInflatedSize(uint32_t w, uint32_t h, int depth, int colour,
                              int interlaced) {
  static const int kStartX[7] = { 0, 4, 0, 2, 0, 1, 0 };
  static const int kStartY[7] = { 0, 0, 4, 0, 2, 0, 1 };
  static const int kStepX[7] = { 8, 8, 4, 4, 2, 2, 1 };
  static const int kStepY[7] = { 8, 8, 8, 4, 4, 2, 2 };
  int channels, pass;
  size_t total = 0;
  switch (colour) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: return 0;
  }
  if (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) {
    return 0;
  }
  if (!interlaced) {
    return (size_t)h * (1u + ((size_t)w * (size_t)channels * (size_t)depth + 7u) / 8u);
  }
  for (pass = 0; pass < 7; pass++) {
    size_t cols = w > (uint32_t)kStartX[pass]
                      ? (w - (uint32_t)kStartX[pass] + (uint32_t)kStepX[pass] - 1u) /
                            (uint32_t)kStepX[pass]
                      : 0;
    size_t rows = h > (uint32_t)kStartY[pass]
                      ? (h - (uint32_t)kStartY[pass] + (uint32_t)kStepY[pass] - 1u) /
                            (uint32_t)kStepY[pass]
                      : 0;
    if (cols == 0 || rows == 0) continue;
    total += rows * (1u + (cols * (size_t)channels * (size_t)depth + 7u) / 8u);
  }
  return total;
}

/* Whether a PNG's pixel data inflates to no more than its header says it
 * should. stb_image grows its buffer for as much as the data inflates to, so
 * a few megabytes of a file made to inflate without end would ask for
 * gigabytes; inflated here first into a buffer of the size the header
 * gives, which stb_image's inflater will not grow, such a file is refused
 * with nothing more allocated. Its chunks are walked here too: one that
 * runs past the end, or no end chunk, is a PNG cut short, and a PNG made for
 * Apple's tools (a CgBI chunk, raw deflate), which nothing needs, is
 * refused. */
static bool pngInflateFits(Reader *r, const uint8_t *p, size_t len) {
  size_t at = 8, idat = 0, want = 0;
  uint8_t *packed = NULL, *inflated = NULL;
  bool header = false, end = false, ok;

  while (at + 12u <= len) {
    uint32_t chunk = le32(p + at) , type;
    /* PNG's numbers are big-endian. */
    chunk = ((chunk & 0xFFu) << 24) | ((chunk & 0xFF00u) << 8) |
            ((chunk >> 8) & 0xFF00u) | (chunk >> 24);
    type = le32(p + at + 4u);
    if ((size_t)chunk > len - at - 12u) {
      return fail(r, "the image's PNG data is cut short");
    }
    if (type == 0x52444849u /* "IHDR" */ && chunk >= 13u && !header) {
      const uint8_t *d = p + at + 8u;
      uint32_t w = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) |
                   ((uint32_t)d[2] << 8) | d[3];
      uint32_t h = ((uint32_t)d[4] << 24) | ((uint32_t)d[5] << 16) |
                   ((uint32_t)d[6] << 8) | d[7];
      if (w == 0 || h == 0 || w > (uint32_t)SCENE3D_GLTF_IMAGE_SIDE_MAX ||
          h > (uint32_t)SCENE3D_GLTF_IMAGE_SIDE_MAX) {
        return fail(r, "the image is over the size limit in pixels");
      }
      want = pngInflatedSize(w, h, d[8], d[9], d[12]);
      header = true;
    } else if (type == 0x49424743u /* "CgBI" */) {
      return fail(r, "the image is a PNG of a kind this reader does not take");
    } else if (type == 0x54414449u /* "IDAT" */) {
      idat += chunk;
    } else if (type == 0x444E4549u /* "IEND" */) {
      end = true;
      break;
    }
    at += 12u + (size_t)chunk;
  }
  if (!end) return fail(r, "the image's PNG data is cut short");
  if (!header || want == 0 || idat == 0) {
    return fail(r, "the image's PNG data does not read");
  }
  packed = (uint8_t *)malloc(idat);
  inflated = (uint8_t *)malloc(want);
  ok = packed != NULL && inflated != NULL;
  if (!ok) {
    free(packed);
    free(inflated);
    return fail(r, "out of memory");
  }
  for (at = 8, idat = 0; at + 12u <= len;) {
    uint32_t chunk = le32(p + at), type;
    chunk = ((chunk & 0xFFu) << 24) | ((chunk & 0xFF00u) << 8) |
            ((chunk >> 8) & 0xFF00u) | (chunk >> 24);
    type = le32(p + at + 4u);
    if (type == 0x54414449u) {
      memcpy(packed + idat, p + at + 8u, chunk);
      idat += chunk;
    } else if (type == 0x444E4549u) {
      break;
    }
    at += 12u + (size_t)chunk;
  }
  /* Both sizes are far under INT_MAX: the file is at most a few megabytes
     and the image at most SCENE3D_GLTF_IMAGE_SIDE_MAX square. */
  ok = stbi_zlib_decode_buffer((char *)inflated, (int)want,
                               (const char *)packed, (int)idat) >= 0;
  free(packed);
  free(inflated);
  if (!ok) return fail(r, "the image's PNG data does not inflate to its size");
  return true;
}

/* The image the textured primitives name: its bytes found and checked, its
 * size read from its header and checked, and where pixels are wanted, the
 * image decoded into out. */
static bool readImageBytes(Reader *r, const uint8_t *p, uint32_t length,
                           const char *mime, Scene3dGltfImage *out,
                           bool pixels);

static bool readImageOf(Reader *r, int image, uint32_t imageView,
                        Scene3dGltfImage *out, bool pixels) {
  const cJSON *view = r->view[imageView];
  const cJSON *mime = member(r->img[image], "mimeType");
  uint32_t buffer, offset, length;

  if (!cJSON_IsObject(view)) return fail(r, "a buffer view is not an object");
  if (!wholeOf(r, view, "buffer", 0xFFFFFFFFu, true, 0, &buffer,
               "a buffer view with no buffer") ||
      !wholeOf(r, view, "byteOffset", 0xFFFFFFFFu, false, 0, &offset,
               "a buffer view's byte offset is not a whole number") ||
      !wholeOf(r, view, "byteLength", 0xFFFFFFFFu, true, 0, &length,
               "a buffer view with no byte length")) {
    return false;
  }
  if (buffer != 0) return fail(r, "a buffer view's buffer is not there");
  if ((uint64_t)offset + length > r->binLength) {
    return fail(r, "a buffer view runs past the end of the buffer");
  }
  return readImageBytes(r, r->bin + offset, length,
                        cJSON_IsString(mime) ? mime->valuestring : NULL, out,
                        pixels);
}

uint32_t scene3dGltfJpegScans(const uint8_t *p, size_t length) {
  uint32_t scans = 0;
  if (p == NULL) return 0;
  for (size_t i = 1; i < length; i++) {
    if (p[i] == 0xDA && p[i - 1] == 0xFF) scans++;
  }
  return scans;
}

/* An image's PNG or JPEG bytes, length of them at p: checked against the
 * limits, and, where they read, its size put in out and, where pixels is
 * true, its pixels decoded into it. mime, where not NULL, is the kind the
 * bytes must be. */
static bool readImageBytes(Reader *r, const uint8_t *p, uint32_t length,
                           const char *mime, Scene3dGltfImage *out,
                           bool pixels) {
  bool png, jpeg;
  int w = 0, h = 0, comp = 0;

  if (length > SCENE3D_GLTF_IMAGE_BYTES_MAX) {
    return fail(r, "the image is over the size limit");
  }
  png = length >= 8u && memcmp(p, kPngSignature, 8) == 0;
  jpeg = length >= 3u && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF;
  if (!png && !jpeg) return fail(r, "the image is not a PNG or a JPEG");
  if (mime != NULL && strcmp(mime, png ? "image/png" : "image/jpeg") != 0) {
    return fail(r, "the image is not the kind its mimeType says");
  }
  /* A PNG's own header and chunks first, so its size is checked against
     the limit here before stb_image reads anything of it. */
  if (png && !pngInflateFits(r, p, length)) return false;
  /* A JPEG's scans counted before stb_image reads anything of it: each is
     another pass over the whole picture. */
  if (jpeg && scene3dGltfJpegScans(p, length) > SCENE3D_GLTF_JPEG_SCANS_MAX) {
    return fail(r, "the JPEG has too many scans");
  }
  if (!stbi_info_from_memory(p, (int)length, &w, &h, &comp)) {
    return fail(r, "the image's header does not read");
  }
  if (w <= 0 || h <= 0 || w > SCENE3D_GLTF_IMAGE_SIDE_MAX ||
      h > SCENE3D_GLTF_IMAGE_SIDE_MAX) {
    return fail(r, "the image is over the size limit in pixels");
  }
  if (out != NULL) {
    out->width = w;
    out->height = h;
  }
  if (out != NULL && pixels) {
    int dw = 0, dh = 0, dc = 0;
    size_t bytes = (size_t)w * (size_t)h * 4u;
    uint8_t *decoded = stbi_load_from_memory(p, (int)length, &dw, &dh, &dc, 4);
    if (decoded == NULL || dw != w || dh != h) {
      stbi_image_free(decoded);
      out->width = out->height = 0;
      return fail(r, "the image does not decode");
    }
    /* Kept in memory of the caller's malloc, whatever stb_image frees
       with. */
    out->rgba = (uint8_t *)malloc(bytes);
    if (out->rgba != NULL) memcpy(out->rgba, decoded, bytes);
    stbi_image_free(decoded);
    if (out->rgba == NULL) {
      out->width = out->height = 0;
      return fail(r, "out of memory");
    }
  }
  return true;
}

/* A finish map's factors put in its pixels, and both maps made solid. */
static void finishFactors(Scene3dGltfImage *finish, float metal, float rough) {
  size_t i, count = (size_t)finish->width * (size_t)finish->height;
  for (i = 0; i < count; i++) {
    uint8_t *p = &finish->rgba[i * 4u];
    p[1] = (uint8_t)((float)p[1] * rough + 0.5f);
    p[2] = (uint8_t)((float)p[2] * metal + 0.5f);
    p[3] = 255;
  }
}

static void mapSolid(Scene3dGltfImage *map) {
  size_t i, count = (size_t)map->width * (size_t)map->height;
  for (i = 0; i < count; i++) map->rgba[i * 4u + 3u] = 255;
}

/* The image the textured primitives name, and their maps: each found,
 * checked and, where pixels are wanted and there is somewhere to put them,
 * decoded. Each map must be the image's width and height. */
static bool readImages(Reader *r) {
  Scene3dGltfImage image = { NULL, 0, 0 }, normal = { NULL, 0, 0 };
  Scene3dGltfImage finish = { NULL, 0, 0 };
  Scene3dGltfImage *imageAt = r->imageOut != NULL ? r->imageOut : &image;
  Scene3dGltfImage *normalAt =
      r->mapsOut != NULL ? &r->mapsOut->normal : &normal;
  Scene3dGltfImage *finishAt =
      r->mapsOut != NULL ? &r->mapsOut->finish : &finish;
  bool mapPixels = r->pixels && r->mapsOut != NULL;
  bool ok;

  if (r->image < 0) return true;
  ok = readImageOf(r, r->image, r->imageView, imageAt,
                   r->pixels && r->imageOut != NULL);
  if (ok && r->normalImg >= 0) {
    ok = readImageOf(r, r->normalImg, r->normalView, normalAt, mapPixels);
    if (ok && (normalAt->width != imageAt->width ||
               normalAt->height != imageAt->height)) {
      ok = fail(r, "the normal map is not the width and height of the image");
    }
    if (ok && normalAt->rgba != NULL) mapSolid(normalAt);
  }
  if (ok && r->finishImg >= 0) {
    ok = readImageOf(r, r->finishImg, r->finishView, finishAt, mapPixels);
    if (ok && (finishAt->width != imageAt->width ||
               finishAt->height != imageAt->height)) {
      ok = fail(r, "the finish map is not the width and height of the image");
    }
    if (ok && finishAt->rgba != NULL) {
      finishFactors(finishAt, r->metal, r->rough);
    }
  }
  if (ok && r->mapsOut != NULL && r->normalImg >= 0) {
    r->mapsOut->normalScale = r->normalScale;
  }
  /* What was only read for its size. */
  scene3dGltfImageFree(&image);
  scene3dGltfImageFree(&normal);
  scene3dGltfImageFree(&finish);
  return ok;
}

/* ---- the file ---- */

static bool readRoot(Reader *r, const cJSON *root) {
  const cJSON *asset = member(root, "asset"), *version, *buffers, *buffer;
  const cJSON *item;
  uint32_t length;

  if (!cJSON_IsObject(root)) return fail(r, "the JSON chunk is not an object");
  version = member(asset, "version");
  if (!cJSON_IsString(version) || strncmp(version->valuestring, "2.", 2) != 0) {
    return fail(r, "the file is not glTF 2");
  }
  version = member(asset, "minVersion");
  if (version != NULL && (!cJSON_IsString(version) ||
                          strcmp(version->valuestring, "2.0") != 0)) {
    return fail(r, "the file needs a later glTF than 2.0");
  }
  cJSON_ArrayForEach(item, member(root, "extensionsRequired")) {
    if (!cJSON_IsString(item) ||
        (strcmp(item->valuestring, "KHR_materials_unlit") != 0 &&
         strcmp(item->valuestring, "KHR_texture_transform") != 0)) {
      return fail(r, "the file needs an extension that is not read");
    }
  }
  buffers = member(root, "buffers");
  if (!cJSON_IsArray(buffers) || cJSON_GetArraySize(buffers) != 1) {
    return fail(r, "the file does not have one buffer");
  }
  buffer = cJSON_GetArrayItem(buffers, 0);
  if (!cJSON_IsObject(buffer)) return fail(r, "the buffer is not an object");
  if (member(buffer, "uri") != NULL) {
    return fail(r, "the buffer is not the file's own BIN chunk");
  }
  if (!wholeOf(r, buffer, "byteLength", r->binLength, true, 0, &length,
               "the buffer is longer than the BIN chunk")) {
    return false;
  }
  r->binLength = length;
  if (!tableOf(r, root, "accessors", SCENE3D_GLTF_READ_ARRAYS_MAX, &r->acc,
               &r->accCount) ||
      !tableOf(r, root, "bufferViews", SCENE3D_GLTF_READ_ARRAYS_MAX, &r->view,
               &r->viewCount) ||
      !tableOf(r, root, "meshes", SCENE3D_GLTF_READ_ARRAYS_MAX, &r->mesh,
               &r->meshCount) ||
      !tableOf(r, root, "nodes", SCENE3D_GLTF_READ_NODES_MAX, &r->node,
               &r->nodeCount) ||
      (r->textured &&
       (!tableOf(r, root, "textures", SCENE3D_GLTF_READ_ARRAYS_MAX, &r->tex,
                 &r->texCount) ||
        !tableOf(r, root, "images", SCENE3D_GLTF_READ_ARRAYS_MAX, &r->img,
                 &r->imgCount))) ||
      !readMaterials(r, root)) {
    return false;
  }
  r->visited = (uint8_t *)calloc(r->nodeCount + 1u, 1);
  r->work = (uint8_t *)malloc(SCENE3D_GLTF_READ_VERTS_MAX);
  r->side = (uint8_t *)malloc(SCENE3D_GLTF_READ_VERTS_MAX);
  r->turret = (uint8_t *)malloc(SCENE3D_GLTF_READ_VERTS_MAX);
  if (r->visited == NULL || r->work == NULL || r->side == NULL ||
      r->turret == NULL) {
    return fail(r, "out of memory");
  }
  if (!readScene(r, root)) return false;
  if (r->out->indexCount == 0) return fail(r, "the scene draws no triangles");
  if (!workTags(r)) return false;
  markTurret(r);
  return readImages(r);
}

/* Reads the .glb in data, for a texture where textured is true
 * (scene3dGltfReadImage), into image where it is not NULL. */
static bool readGlb(Scene3dMesh *out, const uint8_t *data, size_t size,
                    const uint8_t team[4], const char **reason, bool textured,
                    Scene3dGltfImage *image, Scene3dGltfMaps *maps,
                    bool pixels, bool rims) {
  Reader r;
  cJSON *root = NULL;
  const char *unused;
  uint32_t jsonLength = 0, binLength;
  size_t at;
  bool ok = false;

  if (reason == NULL) reason = &unused;
  *reason = NULL;
  if (out == NULL) {
    *reason = "no mesh to read into";
    return false;
  }
  scene3dMeshClear(out);
  memset(&r, 0, sizeof(r));
  r.out = out;
  memcpy(r.team, team != NULL ? team : kReadGrey, 4);
  r.textured = textured;
  r.image = -1;
  r.imageOut = image;
  r.pixels = pixels;
  r.normalImg = r.finishImg = -1;
  r.normalScale = r.metal = r.rough = 1.0f;
  r.mapsOut = maps;
  if (rims) {
    r.pieceVert = (ReadPieceVert *)calloc(SCENE3D_GLTF_READ_VERTS_MAX,
                                          sizeof(ReadPieceVert));
    if (r.pieceVert == NULL) fail(&r, "out of memory");
  }
  if (image != NULL) {
    image->rgba = NULL;
    image->width = image->height = 0;
  }
  if (maps != NULL) {
    memset(maps, 0, sizeof(*maps));
    maps->normalScale = 1.0f;
  }

  if (rims && r.pieceVert == NULL) {
    /* Out of memory, said above. */
  } else if (data == NULL || size < 12) {
    fail(&r, "too short for a glTF binary file");
  } else if (size > SCENE3D_GLTF_READ_FILE_MAX) {
    fail(&r, "the file is over the size limit");
  } else if (le32(data) != GLB_MAGIC) {
    fail(&r, "not a glTF binary file");
  } else if (le32(data + 4) != GLB_VERSION) {
    fail(&r, "not version 2 of the glTF binary file");
  } else if (le32(data + 8) != size) {
    fail(&r, "the length in the header is not the file's");
  } else if (size < 20) {
    fail(&r, "the file has no JSON chunk");
  } else if (le32(data + 16) != GLB_CHUNK_JSON) {
    fail(&r, "the first chunk is not JSON");
  } else if ((jsonLength = le32(data + 12)) > size - 20u) {
    fail(&r, "the JSON chunk runs past the end of the file");
  } else if (jsonLength > SCENE3D_GLTF_READ_JSON_MAX) {
    fail(&r, "the JSON chunk is over the size limit");
  } else if (size - 20u - jsonLength < 8u) {
    fail(&r, "the file has no BIN chunk");
  } else {
    at = 20u + jsonLength;
    binLength = le32(data + at);
    if (le32(data + at + 4u) != GLB_CHUNK_BIN) {
      fail(&r, "the second chunk is not BIN");
    } else if (binLength > size - at - 8u) {
      fail(&r, "the BIN chunk runs past the end of the file");
    } else if (binLength != size - at - 8u) {
      fail(&r, "the file goes on after its BIN chunk");
    } else {
      r.bin = data + at + 8u;
      r.binLength = binLength;
      root = cJSON_ParseWithLength((const char *)data + 20, jsonLength);
      if (root == NULL) {
        fail(&r, "the JSON chunk does not parse");
      } else {
        ok = readRoot(&r, root);
      }
    }
  }
  cJSON_Delete(root);
  if (ok && r.pieceVert != NULL) {
    /* What each vertex's part names, where its coordinates and tag were,
       which the caller never draws (scene3dGltfReadRims). */
    uint32_t i;
    for (i = 0; i < out->vertCount; i++) {
      const ReadPieceVert *pv = &r.pieceVert[i];
      out->verts[i].uv[0] = (float)pv->flags;
      out->verts[i].uv[1] = (float)pv->cls + 32.0f * (float)pv->weather;
      if (pv->ifMask != 0u || pv->notMask != 0u) {
        out->verts[i].tag[0] = (float)pv->ifMask;
        out->verts[i].tag[1] = (float)pv->notMask;
      } else {
        out->verts[i].tag[0] = SCENE3D_TAG_NONE;
        out->verts[i].tag[1] = 0.0f;
      }
    }
  }
  free(r.pieceVert);
  free((void *)r.acc);
  free((void *)r.view);
  free((void *)r.mesh);
  free((void *)r.node);
  free(r.mat);
  free(r.visited);
  free(r.work);
  free(r.side);
  free(r.turret);
  free((void *)r.tex);
  free((void *)r.img);
  if (!ok) {
    scene3dMeshClear(out);
    scene3dGltfImageFree(image);
    scene3dGltfMapsFree(maps);
    *reason = r.why != NULL ? r.why : "the file could not be read";
  }
  return ok;
}

bool scene3dGltfRead(Scene3dMesh *out, const uint8_t *data, size_t size,
                     const uint8_t team[4], const char **reason) {
  return readGlb(out, data, size, team, reason, false, NULL, NULL, false,
                 false);
}

bool scene3dGltfReadRims(Scene3dMesh *out, const uint8_t *data, size_t size,
                         const uint8_t team[4], const char **reason) {
  return readGlb(out, data, size, team, reason, true, NULL, NULL, false,
                 true);
}

bool scene3dGltfReadImage(Scene3dMesh *out, Scene3dGltfImage *image,
                          bool pixels, const uint8_t *data, size_t size,
                          const uint8_t team[4], const char **reason) {
  return readGlb(out, data, size, team, reason, true, image, NULL, pixels,
                 false);
}

bool scene3dGltfReadMaps(Scene3dMesh *out, Scene3dGltfImage *image,
                         Scene3dGltfMaps *maps, bool pixels,
                         const uint8_t *data, size_t size,
                         const uint8_t team[4], const char **reason) {
  return readGlb(out, data, size, team, reason, true, image, maps, pixels,
                 false);
}

bool scene3dGltfDecodeImage(const uint8_t *data, size_t size,
                            Scene3dGltfImage *image, bool pixels,
                            const char **reason) {
  const char *unused;
  Reader r;
  bool ok;

  if (reason == NULL) reason = &unused;
  memset(&r, 0, sizeof(r));
  if (image != NULL) {
    image->rgba = NULL;
    image->width = image->height = 0;
  }
  if (data == NULL || size == 0) {
    *reason = "the image is empty";
    return false;
  }
  /* Compared before it is held in 32 bits. */
  ok = size <= SCENE3D_GLTF_IMAGE_BYTES_MAX
           ? readImageBytes(&r, data, (uint32_t)size, NULL, image, pixels)
           : fail(&r, "the image is over the size limit");
  if (!ok) {
    scene3dGltfImageFree(image);
    *reason = r.why != NULL ? r.why : "the image could not be read";
  }
  return ok;
}

bool scene3dGltfReadFile(Scene3dMesh *out, const char *path,
                         const uint8_t team[4], const char **reason) {
  const char *unused;
  uint8_t *data = NULL;
  size_t size = 0;
  FILE *f;
  bool ok;

  if (reason == NULL) reason = &unused;
  if (out != NULL) scene3dMeshClear(out);
  f = path != NULL ? fopen(path, "rb") : NULL;
  if (f == NULL) {
    *reason = "the file does not open";
    return false;
  }
  /* Read at most one byte over the limit, so a longer file is refused by
     its length without reading it all. */
  data = (uint8_t *)malloc(SCENE3D_GLTF_READ_FILE_MAX + 1u);
  if (data == NULL) {
    fclose(f);
    *reason = "out of memory";
    return false;
  }
  size = fread(data, 1, SCENE3D_GLTF_READ_FILE_MAX + 1u, f);
  ok = !ferror(f);
  fclose(f);
  if (!ok) {
    *reason = "the file does not read";
  } else if (size > SCENE3D_GLTF_READ_FILE_MAX) {
    *reason = "the file is over the size limit";
    ok = false;
  } else {
    ok = scene3dGltfRead(out, data, size, team, reason);
  }
  free(data);
  return ok;
}

/* ---- whether a model stands in for a built-in ---- */

/* The box round m's vertices. A vertex of a shape that faces the eye
 * (SCENE3D_MATERIAL_FACING) is turned to the eye round the model's origin,
 * so it counts as everywhere it goes as a level eye goes round the model:
 * the ring at its height as far out from the up axis as it is. */
static bool boxOf(const Scene3dMesh *m, float lo[3], float hi[3]) {
  uint32_t i;
  int k;
  if (m == NULL || m->vertCount == 0) return false;
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    float at[2][3];
    int ends = 1, e;
    for (k = 0; k < 3; k++) {
      if (!isfinite(v->pos[k])) return false;
      at[0][k] = v->pos[k];
    }
    if (SCENE3D_VERTEX_NAMED(v) &&
        SCENE3D_VERTEX_MATERIAL(v->tag[0]) == SCENE3D_MATERIAL_FACING) {
      float out = sqrtf(v->pos[0] * v->pos[0] + v->pos[2] * v->pos[2]);
      at[0][0] = at[0][2] = -out;
      at[1][0] = at[1][2] = out;
      at[1][1] = v->pos[1];
      ends = 2;
    }
    for (e = 0; e < ends; e++) {
      for (k = 0; k < 3; k++) {
        if ((i == 0 && e == 0) || at[e][k] < lo[k]) lo[k] = at[e][k];
        if ((i == 0 && e == 0) || at[e][k] > hi[k]) hi[k] = at[e][k];
      }
    }
  }
  return true;
}

bool scene3dGltfSizeCheck(const Scene3dMesh *m, int what, int param,
                          const char **reason) {
  static const char *const kOut[3] = {
    "it reaches further east or west than the built-in model allows",
    "it stands taller than the built-in model allows",
    "it reaches further north or south than the built-in model allows"
  };
  static const char *const kLess[3] = {
    "it is under half as wide as the built-in model",
    "it is under half as tall as the built-in model",
    "it is under half as long as the built-in model"
  };
  static const char *const kLessEffect[3] = {
    "it is under a quarter as wide as the built-in model",
    "it is under a quarter as tall as the built-in model",
    "it is under a quarter as long as the built-in model"
  };
  Scene3dMesh built;
  float lo[3], hi[3], blo[3], bhi[3], growBy, least;
  float llo[3] = { 0.0f, 0.0f, 0.0f }, lhi[3] = { 0.0f, 0.0f, 0.0f };
  const char *unused;
  bool ok, have, effect;
  int k;

  if (reason == NULL) reason = &unused;
  *reason = NULL;
  scene3dMeshInit(&built);
  ok = scene3dGltfModelBuild(&built, what, param, NULL);
  if (ok && what == (int)SCENE3D_MODEL_BIRD) {
    /* A bird is at least a share of the built-in as a skin's file has it,
       its wings level, and within the room the built-in fills over its
       whole wing beat: the forest's bird, the gull or the flying duck, by
       the run of params param is in. The sitting duck does not beat, and
       is held to its own box. */
    int rest = SCENE3D_BIRD_REST, first = 0, beats = SCENE3D_BIRD_FLAPS;
    if (param == SCENE3D_BIRD_GULL_REST ||
        (param >= SCENE3D_BIRD_GULL && param < SCENE3D_BIRD_DUCK)) {
      rest = SCENE3D_BIRD_GULL_REST;
      first = SCENE3D_BIRD_GULL;
    } else if (param == SCENE3D_BIRD_DUCK_REST ||
               (param >= SCENE3D_BIRD_DUCK && param < SCENE3D_BIRD_SITTING)) {
      rest = SCENE3D_BIRD_DUCK_REST;
      first = SCENE3D_BIRD_DUCK;
    } else if (param == SCENE3D_BIRD_SITTING) {
      rest = SCENE3D_BIRD_SITTING;
      beats = 0;
    }
    scene3dMeshClear(&built);
    ok = scene3dModelBird(&built, rest) && boxOf(&built, llo, lhi);
    for (k = 0; ok && k < beats; k++) {
      ok = scene3dModelBird(&built, first + k);
    }
  }
  have = ok && boxOf(&built, blo, bhi);
  if (have && what != (int)SCENE3D_MODEL_BIRD) {
    /* At least a share of the built-in, the round tree for a tree. */
    for (k = 0; k < 3; k++) {
      llo[k] = blo[k];
      lhi[k] = bhi[k];
    }
  }
  if (have && (what == (int)SCENE3D_MODEL_TREE ||
               what == SCENE3D_GLTF_TREE_FAR) &&
      param >= 0 && param < SCENE3D_TREE_SLOTS) {
    /* A tree may stand as big as either built-in tree of its variant: the
       plain look's round one or the miniature look's fir
       (scene3dGroundFirTree). */
    float flo[3], fhi[3];
    scene3dMeshClear(&built);
    if (scene3dGroundFirTree(&built, param,
                             what == (int)SCENE3D_MODEL_TREE ? 0 : 1, NULL) &&
        boxOf(&built, flo, fhi)) {
      for (k = 0; k < 3; k++) {
        if (flo[k] < blo[k]) blo[k] = flo[k];
        if (fhi[k] > bhi[k]) bhi[k] = fhi[k];
      }
    }
    /* And it may fill its square from side to side, as one tree to a
       square (TreePlanting Single) does. */
    for (k = 0; k < 3; k += 2) {
      if (blo[k] > -0.5f) blo[k] = -0.5f;
      if (bhi[k] < 0.5f) bhi[k] = 0.5f;
    }
  }
  scene3dMeshFree(&built);
  if (!have) {
    *reason = "there is no such built-in model";
    return false;
  }
  if (!boxOf(m, lo, hi)) {
    *reason = "the model is empty or not finite";
    return false;
  }
  /* A shell, an explosion and a bird are placed in the air and are a matter
     of style: their rule is looser. */
  effect = what == (int)SCENE3D_MODEL_SHELL ||
           what == (int)SCENE3D_MODEL_EXPLOSION ||
           what == (int)SCENE3D_MODEL_BIRD;
  growBy = effect ? SCENE3D_GLTF_SIZE_EFFECT_GROW : SCENE3D_GLTF_SIZE_GROW;
  least = effect ? SCENE3D_GLTF_SIZE_EFFECT_LEAST : SCENE3D_GLTF_SIZE_LEAST;
  for (k = 0; k < 3; k++) {
    float size = bhi[k] - blo[k];
    float grow = size * growBy;
    if (grow < SCENE3D_GLTF_SIZE_SLACK) grow = SCENE3D_GLTF_SIZE_SLACK;
    if (lo[k] < blo[k] - grow) {
      *reason = k != 1  ? kOut[k]
                : effect ? "it reaches further down than the built-in model "
                           "allows"
                         : "it goes further below the ground than the "
                           "built-in model allows";
      return false;
    }
    if (hi[k] > bhi[k] + grow) {
      *reason = kOut[k];
      return false;
    }
    /* A base lies flat on its square, and may be as low as a skin likes:
       its height is held only to what is over it. */
    if (k == 1 && what == (int)SCENE3D_MODEL_BASE) continue;
    /* So may a tree that fills its square from side to side (one tree to a
       square, TreePlanting Single): a bush covers its square however low. */
    if (k == 1 &&
        (what == (int)SCENE3D_MODEL_TREE || what == SCENE3D_GLTF_TREE_FAR) &&
        hi[0] - lo[0] >= SCENE3D_GLTF_TREE_FILLS &&
        hi[2] - lo[2] >= SCENE3D_GLTF_TREE_FILLS) {
      continue;
    }
    if (hi[k] - lo[k] < (lhi[k] - llo[k]) * least) {
      *reason = effect ? kLessEffect[k] : kLess[k];
      return false;
    }
  }
  return true;
}

/* ---- how a textured track's coordinates run round its loop ---- */

/* One triangle's change in u or v per square round the loop, and how much
 * it counts. */
typedef struct Rate {
  float value, weight;
} Rate;

static int compareRate(const void *a, const void *b) {
  float p = ((const Rate *)a)->value, q = ((const Rate *)b)->value;
  return p < q ? -1 : p > q ? 1 : 0;
}

/* The value at which half the weight lies each side. */
static float weightedMedian(Rate *rate, uint32_t n) {
  double total = 0.0, run = 0.0;
  uint32_t i;
  qsort(rate, n, sizeof(Rate), compareRate);
  for (i = 0; i < n; i++) total += rate[i].weight;
  for (i = 0; i < n; i++) {
    run += rate[i].weight;
    if (run >= total * 0.5) return rate[i].value;
  }
  return n > 0 ? rate[n - 1].value : 0.0f;
}

static bool isTextured(const Scene3dVertex *v) {
  return !(v->uv[0] == SCENE3D_UV_NONE && v->uv[1] == SCENE3D_UV_NONE);
}

static bool isTrack(const Scene3dVertex *v) {
  return SCENE3D_VERTEX_NAMED(v) &&
         (int)floorf(v->tag[0] + 0.5f) == (int)SCENE3D_MATERIAL_TRACK;
}

int scene3dGltfTrackAdvance(const Scene3dMesh *m, float advance[2][2]) {
  Rate *rate[2][2] = { { NULL, NULL }, { NULL, NULL } };
  uint32_t count[2] = { 0, 0 }, tris, t;
  int found = 0, side, k;

  for (side = 0; side < 2; side++) advance[side][0] = advance[side][1] = 0.0f;
  if (m == NULL || m->indexCount < 3) return 0;
  tris = m->indexCount / 3u;
  for (side = 0; side < 2; side++) {
    for (k = 0; k < 2; k++) {
      rate[side][k] = (Rate *)malloc(tris * sizeof(Rate));
      if (rate[side][k] == NULL) goto done;
    }
  }
  for (t = 0; t < tris; t++) {
    const Scene3dVertex *v[3];
    double e1[3], e2[3], g11 = 0.0, g12 = 0.0, g22 = 0.0, det, dc1, dc2;
    double ac, bc, along, area;
    int c;
    bool ok = true;
    for (c = 0; c < 3; c++) {
      uint32_t at = m->indices[t * 3u + (uint32_t)c];
      if (at >= m->vertCount) {
        ok = false;
        break;
      }
      v[c] = &m->verts[at];
      if (!isTrack(v[c]) || !isTextured(v[c])) ok = false;
    }
    if (!ok) continue;
    for (c = 0; c < 3; c++) {
      e1[c] = (double)v[1]->pos[c] - v[0]->pos[c];
      e2[c] = (double)v[2]->pos[c] - v[0]->pos[c];
      g11 += e1[c] * e1[c];
      g12 += e1[c] * e2[c];
      g22 += e2[c] * e2[c];
    }
    det = g11 * g22 - g12 * g12;
    if (!(det > 1e-18)) continue;
    /* The way round the loop grows fastest in the triangle's plane is
       a e1 + b e2 with the Gram matrix times (a, b) the change in tag[1]
       along each edge. A coordinate's change along that way, per square
       of it, is its own gradient dotted with that one over that one's
       length squared, which is its changes along the edges dotted with
       (a, b) over the changes in tag[1] dotted with (a, b). */
    dc1 = (double)v[1]->tag[1] - v[0]->tag[1];
    dc2 = (double)v[2]->tag[1] - v[0]->tag[1];
    ac = (g22 * dc1 - g12 * dc2) / det;
    bc = (g11 * dc2 - g12 * dc1) / det;
    along = ac * dc1 + bc * dc2;
    if (!(along > 1e-9) || !isfinite(along)) continue;
    area = sqrt(det) * 0.5;
    side = v[0]->pos[0] < 0.0f ? 0 : 1;
    for (k = 0; k < 2; k++) {
      double du1 = (double)v[1]->uv[k] - v[0]->uv[k];
      double du2 = (double)v[2]->uv[k] - v[0]->uv[k];
      double per = (ac * du1 + bc * du2) / along;
      if (!isfinite(per)) per = 0.0;
      rate[side][k][count[side]].value = (float)per;
      rate[side][k][count[side]].weight = (float)area;
    }
    count[side]++;
  }
  for (side = 0; side < 2; side++) {
    if (count[side] == 0) continue;
    for (k = 0; k < 2; k++) {
      advance[side][k] = weightedMedian(rate[side][k], count[side]);
    }
    found |= 1 << side;
  }
done:
  for (side = 0; side < 2; side++) {
    for (k = 0; k < 2; k++) free(rate[side][k]);
  }
  return found;
}
