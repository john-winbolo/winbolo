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
 *Name:          Scene3D Export
 *Filename:      scene3d_export.c
 *Purpose:
 *  Writes the 3D view's built-in models as glTF binary
 *  files (scene3d_gltf.h) laid out as a sample skin folder,
 *  with no GPU and no window:
 *
 *    <out>/3d/<name>.glb      the models a skin may replace
 *    <out>/3d-all/<name>.glb  with --all, every other model
 *                             and param, for testing
 *    <out>/3d-full/<name>.glb with --full, the fuller models
 *                             of the miniature look (the tank,
 *                             tank on a boat, wreck, boat,
 *                             builder, pillbox, base, mine and
 *                             shell), for an artist to start a
 *                             skin's models from
 *
 *  Models that take a team or owner colour are written in
 *  kScene3dGltfTeamColour, with the parts that take it named
 *  so that a reader can colour them for any team.
 *
 *  With --pieces it writes instead the miniature look's own
 *  buildings, walls and damage as a skin's building pieces
 *  (scene3d_pieces.h), <out>/3d/build_<name>.glb and its
 *  variants: each piece built by the ground builder on a
 *  small map of its own (scene3dGroundCapturePiece), once
 *  for each of the choices a lot or its place makes that
 *  changes it, and again on other squares for the variants,
 *  whose hash-picked details differ. A part the choices
 *  change is named for those it is there for; one coloured
 *  by its lot is named for its colour class; and each is
 *  named for the weathering it was built with. It writes
 *  the miniature look's ground cover too, as cover pieces,
 *  <out>/3d/cover_<name>.glb and its variants, each built
 *  at its foot (scene3dGroundCaptureCover), its parts named
 *  for the class of colour each takes where it stands. And
 *  it writes the miniature look's trees as a skin's tree
 *  files, <out>/3d/tree_<n>.glb and tree_<n>_far.glb for
 *  every variant, named for the palette colours each part
 *  takes, and the plain look's round trees, which no skin
 *  carries, into <out>/3d-plain-trees.
 *
 *  Usage: Scene3dExport [--all] [--full] <output directory>
 *         Scene3dExport --pieces <output directory>
 *********************************************************/

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define MAKE_DIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <sys/types.h>
#define MAKE_DIR(path) mkdir(path, 0777)
#endif

#include "global.h"
#include "overview_types.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette_names.h"
#include "scene3d/scene3d_pieces.h"

static bool makeDir(const char *path) {
  if (MAKE_DIR(path) == 0 || errno == EEXIST) return true;
  fprintf(stderr, "Scene3dExport: cannot make %s\n", path);
  return false;
}

static int s_written, s_failed;

/* Builds one model and writes it as dir/name.glb. */
static void writeOne(const char *dir, const Scene3dGltfModel *model) {
  const char *name = model->name;
  Scene3dMesh mesh;
  Scene3dGltfTeam team;
  Scene3dGltfBuffer bytes;
  char path[1024];
  FILE *f;
  bool ok;

  scene3dMeshInit(&mesh);
  scene3dGltfBufferInit(&bytes);
  snprintf(path, sizeof(path), "%s/%s.glb", dir, name);
  ok = scene3dGltfFindTeam(&team, &mesh, scene3dGltfModelBuilder,
                           (void *)model, kScene3dGltfTeamColour);
  if (!ok) {
    fprintf(stderr, "Scene3dExport: %s: the model does not build, or its "
                    "colours do not follow the team colour\n", name);
  }
  if (ok && !scene3dGltfWrite(&bytes, &mesh, &team, name)) {
    fprintf(stderr, "Scene3dExport: %s: the writer refused the mesh\n", name);
    ok = false;
  }
  if (ok) {
    f = fopen(path, "wb");
    ok = f != NULL;
    if (ok) {
      ok = fwrite(bytes.data, 1, bytes.size, f) == bytes.size;
      ok = fclose(f) == 0 && ok;
    }
    if (!ok) fprintf(stderr, "Scene3dExport: cannot write %s\n", path);
  }
  if (ok) {
    int s;
    printf("%-28s %6u verts %6u tris %8u bytes", path + strlen(dir) + 1,
           mesh.vertCount, mesh.indexCount / 3, (unsigned)bytes.size);
    for (s = 0; s < team.shadeCount; s++) {
      const Scene3dGltfShade *sh = &team.shade[s];
      printf("%s", s == 0 ? "  team:" : ",");
      if (sh->kind == SCENE3D_GLTF_SHADE_SAME) {
        printf(" same");
      } else {
        printf(" %s %.3f",
               sh->kind == SCENE3D_GLTF_SHADE_LIGHT ? "light" : "dark",
               (double)sh->amount);
      }
    }
    printf("\n");
    s_written++;
  } else {
    s_failed++;
  }
  scene3dGltfTeamFree(&team);
  scene3dGltfBufferFree(&bytes);
  scene3dMeshFree(&mesh);
}

/* ---- --pieces: the miniature look's buildings as building pieces ---- */

/* The colour classes the builder colours by its lot's look, and the
 * palette colour each is built in to find which vertices take it. */
#define EX_CLASSES 5
static const int kExClass[EX_CLASSES] = {
  SCENE3D_PIECE_CLASS_WALL, SCENE3D_PIECE_CLASS_STONE, SCENE3D_PIECE_CLASS_ROOF,
  SCENE3D_PIECE_CLASS_GLASS, SCENE3D_PIECE_CLASS_DOOR
};

/* One case of a piece: the choices it is built for, the map and what is
 * asked of the builder. */
typedef struct ExCase {
  uint32_t             choices;
  Scene3dGroundCapture want;
  OverviewMap         *om;
} ExCase;

/* A vertex of a piece as written: where it is, its colour (for a vertex of
 * a class, the colour its class's shade is multiplied by), its tag, and its
 * part's words (its class, how much lighter its shade is, its weathering
 * and its rim and parapet). */
typedef struct ExVert {
  float    pos[3];
  float    normal[3];
  uint8_t  rgba[4];
  float    tag[2];
  int8_t   cls;     /* SCENE3D_PIECE_CLASS_*, or -1 for none */
  int8_t   light;   /* the shade lighter, in twentieths */
  int8_t   weather; /* SCENE3D_PIECE_WEATHER_* */
  uint8_t  flags;   /* 1 rim, 2 parapet */
} ExVert;

/* A triangle of a piece and the cases it is in, as a bit each. */
typedef struct ExTri {
  ExVert   v[3];
  uint64_t cases;
} ExTri;

typedef struct ExTris {
  ExTri   *tri;
  uint32_t count, cap;
} ExTris;

static bool exSameVert(const ExVert *a, const ExVert *b) {
  return memcmp(a->pos, b->pos, sizeof(a->pos)) == 0 &&
         memcmp(a->normal, b->normal, sizeof(a->normal)) == 0 &&
         memcmp(a->rgba, b->rgba, 4) == 0 &&
         memcmp(a->tag, b->tag, sizeof(a->tag)) == 0 && a->cls == b->cls &&
         a->light == b->light && a->weather == b->weather &&
         a->flags == b->flags;
}

static uint32_t exHash(const void *data, size_t size, uint32_t h) {
  const uint8_t *b = (const uint8_t *)data;
  size_t i;
  for (i = 0; i < size; i++) h = (h ^ b[i]) * 16777619u;
  return h;
}

static uint32_t exVertHash(const ExVert *v, uint32_t h) {
  h = exHash(v->pos, sizeof(v->pos), h);
  h = exHash(v->normal, sizeof(v->normal), h);
  h = exHash(v->rgba, 4, h);
  h = exHash(v->tag, sizeof(v->tag), h);
  h = exHash(&v->cls, 1, h);
  h = exHash(&v->light, 1, h);
  h = exHash(&v->weather, 1, h);
  return exHash(&v->flags, 1, h);
}

/* A set of triangles that finds one already in it by a table of hashes. */
typedef struct ExSet {
  ExTris   tris;
  uint32_t *slot; /* index + 1, 0 for empty */
  uint32_t  slots;
} ExSet;

static void exSetFree(ExSet *set) {
  free(set->tris.tri);
  free(set->slot);
  memset(set, 0, sizeof(*set));
}

static uint32_t exTriHash(const ExTri *t) {
  uint32_t h = 2166136261u;
  int k;
  for (k = 0; k < 3; k++) h = exVertHash(&t->v[k], h);
  return h;
}

static bool exSetGrow(ExSet *set) {
  uint32_t slots = set->slots == 0 ? 4096u : set->slots * 2u, i;
  uint32_t *slot = (uint32_t *)calloc(slots, sizeof(uint32_t));
  if (slot == NULL) return false;
  for (i = 0; i < set->tris.count; i++) {
    uint32_t at = exTriHash(&set->tris.tri[i]) & (slots - 1u);
    while (slot[at] != 0) at = (at + 1u) & (slots - 1u);
    slot[at] = i + 1u;
  }
  free(set->slot);
  set->slot = slot;
  set->slots = slots;
  return true;
}

/* Adds t to the set, or its cases to the same triangle there. */
static bool exSetAdd(ExSet *set, const ExTri *t) {
  uint32_t at, i;
  if (set->tris.count * 2u >= set->slots && !exSetGrow(set)) return false;
  at = exTriHash(t) & (set->slots - 1u);
  while (set->slot[at] != 0) {
    ExTri *was = &set->tris.tri[set->slot[at] - 1u];
    bool same = true;
    for (i = 0; i < 3 && same; i++) same = exSameVert(&was->v[i], &t->v[i]);
    if (same) {
      was->cases |= t->cases;
      return true;
    }
    at = (at + 1u) & (set->slots - 1u);
  }
  if (set->tris.count == set->tris.cap) {
    uint32_t cap = set->tris.cap == 0 ? 1024u : set->tris.cap * 2u;
    ExTri *grown = (ExTri *)realloc(set->tris.tri, cap * sizeof(ExTri));
    if (grown == NULL) return false;
    set->tris.tri = grown;
    set->tris.cap = cap;
  }
  set->tris.tri[set->tris.count] = *t;
  set->slot[at] = ++set->tris.count;
  return true;
}

static int exFind(int *parent, int i) {
  while (parent[i] != i) {
    parent[i] = parent[parent[i]];
    i = parent[i];
  }
  return i;
}

/* The weathering word of the building part a vertex carries. */
static int exWeatherOf(const Scene3dVertex *v) {
  int part, w;
  if (v->tag[0] >= 0.0f || v->tag[1] < 1000.0f) return SCENE3D_PIECE_WEATHER_NONE;
  part = (int)floorf(v->tag[1] - 1024.0f + 0.5f) % 32;
  if (part >= 16) part = 16;
  for (w = 1; w < SCENE3D_PIECE_WEATHERS; w++) {
    if (scene3dPieceWeatherPart(w) == part) return w;
  }
  return SCENE3D_PIECE_WEATHER_NONE;
}

/* The builder's base colour of each class. */
static void exBaseColours(Scene3dGroundPieceLook *look, bool pitched) {
  const Scene3dPalette *p = &kScene3dPaletteBuiltIn;
  memcpy(look->brick, p->colour[SCENE3D_PALI_BRICK], 3);
  memcpy(look->stone, p->colour[SCENE3D_PALI_STONE_LIGHT], 3);
  memcpy(look->roof, p->colour[pitched ? SCENE3D_PALI_ROOF_TERRACOTTA
                                       : SCENE3D_PALI_ROOF_FELT], 3);
  memcpy(look->glass, p->colour[SCENE3D_PALI_GLASS], 3);
  memcpy(look->door, p->colour[SCENE3D_PALI_DOOR_RED], 3);
}

static uint8_t *exClassColour(Scene3dGroundPieceLook *look, int k) {
  switch (k) {
    case 0: return look->brick;
    case 1: return look->stone;
    case 2: return look->roof;
    case 3: return look->glass;
    default: return look->door;
  }
}

static int s_exWarnings;

/* Builds one case, in its colours and again with each class's halved to
 * find which vertices take it, and adds its triangles to set as case bit
 * `bit`, with `flags` on every vertex. False where it builds nothing. */
static bool exCapture(ExSet *set, const ExCase *c, int bit, uint8_t flags) {
  Scene3dMesh base, other;
  Scene3dGroundCapture want = c->want;
  int8_t *cls = NULL;
  int *parent = NULL, *groupCls = NULL;
  float *groupLight = NULL, *share = NULL, *groupShare = NULL;
  uint32_t i, n;
  bool ok;
  int k;

  scene3dMeshInit(&base);
  scene3dMeshInit(&other);
  exBaseColours(&want.look, want.look.roofKind == 2);
  want.haveLook = true;
  ok = scene3dGroundCapturePiece(&base, c->om, NULL, &want);
  n = base.vertCount;
  if (ok && n == 0) {
    /* Nothing in this case: it adds no triangle. */
    scene3dMeshFree(&base);
    return true;
  }
  if (ok) {
    cls = (int8_t *)malloc(n);
    parent = (int *)malloc(n * sizeof(int));
    groupCls = (int *)malloc(n * sizeof(int));
    groupLight = (float *)malloc(n * sizeof(float));
    share = (float *)calloc(n, sizeof(float));
    groupShare = (float *)calloc(n, sizeof(float));
    ok = cls != NULL && parent != NULL && groupCls != NULL &&
         groupLight != NULL && share != NULL && groupShare != NULL;
  }
  if (ok) {
    float *best = (float *)calloc(n, sizeof(float));
    ok = best != NULL;
    for (i = 0; i < n; i++) cls[i] = -1;
    for (k = 0; k < EX_CLASSES && ok; k++) {
      Scene3dGroundCapture halved = want;
      uint8_t *col = exClassColour(&halved.look, k);
      int c3;
      for (c3 = 0; c3 < 3; c3++) col[c3] = (uint8_t)(col[c3] / 2);
      ok = scene3dGroundCapturePiece(&other, c->om, NULL, &halved) &&
           other.vertCount == n;
      for (i = 0; ok && i < n; i++) {
        float d = 0.0f;
        for (c3 = 0; c3 < 3; c3++) {
          d += fabsf((float)base.verts[i].rgba[c3] -
                     (float)other.verts[i].rgba[c3]);
        }
        if (d > 4.0f && d > best[i]) {
          float sum = (float)base.verts[i].rgba[0] +
                      (float)base.verts[i].rgba[1] +
                      (float)base.verts[i].rgba[2];
          best[i] = d;
          cls[i] = (int8_t)k;
          /* How much of its colour is the class's: 1 for a shade of it,
             less for a mix with a colour of its own. */
          share[i] = sum > 0.0f ? 2.0f * d / sum : 1.0f;
        }
      }
    }
    if (!ok) {
      fprintf(stderr, "Scene3dExport: a piece builds differently in other "
                      "colours\n");
    }
    free(best);
  }
  if (ok) {
    /* The vertices that share triangles share a part: its class, the
       commonest among them, and a shade light enough for the lightest. */
    for (i = 0; i < n; i++) parent[i] = (int)i;
    for (i = 0; i + 2 < base.indexCount; i += 3) {
      int a = exFind(parent, (int)base.indices[i]);
      int b = exFind(parent, (int)base.indices[i + 1]);
      int d = exFind(parent, (int)base.indices[i + 2]);
      parent[b] = a;
      parent[exFind(parent, d)] = a;
    }
    {
      int (*votes)[EX_CLASSES + 1] =
          (int (*)[EX_CLASSES + 1])calloc(n, sizeof(*votes));
      ok = votes != NULL;
      for (i = 0; ok && i < n; i++) {
        votes[exFind(parent, (int)i)][cls[i] + 1]++;
      }
      for (i = 0; ok && i < n; i++) {
        int g = exFind(parent, (int)i), most = 0, kk;
        if (g != (int)i) continue;
        for (kk = 1; kk <= EX_CLASSES; kk++) {
          if (votes[g][kk] > votes[g][most] || (most == 0 && votes[g][kk] > 0)) {
            most = kk;
          }
        }
        groupCls[g] = most - 1;
        groupLight[g] = 0.0f;
      }
      free(votes);
    }
    /* A group whose colour is mostly a colour of its own (the broken core
       of a wall, with a little of the brick in it) keeps that colour. */
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i);
      if (groupCls[g] >= 0 && cls[i] == groupCls[g]) {
        groupShare[g] += share[i];
        groupLight[g] += 1.0f;
      }
    }
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i);
      if (g != (int)i || groupCls[g] < 0) continue;
      if (groupLight[g] > 0.0f && groupShare[g] / groupLight[g] < 0.6f) {
        groupCls[g] = -1;
      }
      groupLight[g] = 0.0f;
    }
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i), c3;
      const uint8_t *col;
      if (groupCls[g] < 0) continue;
      col = exClassColour(&want.look, groupCls[g]);
      for (c3 = 0; c3 < 3; c3++) {
        float t = (float)base.verts[i].rgba[c3], cc = (float)col[c3];
        if (t > cc && cc < 255.0f) {
          float need = (t - cc) / (255.0f - cc);
          if (need > groupLight[g]) groupLight[g] = need;
        }
      }
    }
  }
  for (i = 0; ok && i + 2 < base.indexCount; i += 3) {
    ExTri t;
    int q;
    memset(&t, 0, sizeof(t));
    t.cases = (uint64_t)1 << bit;
    for (q = 0; q < 3; q++) {
      const Scene3dVertex *v = &base.verts[base.indices[i + q]];
      ExVert *e = &t.v[q];
      int g = exFind(parent, (int)base.indices[i + q]), c3;
      memcpy(e->pos, v->pos, sizeof(e->pos));
      memcpy(e->normal, v->normal, sizeof(e->normal));
      if (v->tag[0] < 0.0f) {
        /* The material in its length, carried exactly: each part a float
           times the material, as the writer needs it. */
        float len = sqrtf(e->normal[0] * e->normal[0] +
                          e->normal[1] * e->normal[1] +
                          e->normal[2] * e->normal[2]);
        float mat = floorf(len + 0.5f);
        if (mat >= 1.0f) {
          for (c3 = 0; c3 < 3; c3++) {
            float u = e->normal[c3] / len;
            e->normal[c3] = u * mat;
          }
        }
      }
      memcpy(e->rgba, v->rgba, 4);
      e->weather = (int8_t)exWeatherOf(v);
      if (v->tag[0] >= 0.0f) {
        memcpy(e->tag, v->tag, sizeof(e->tag));
      } else {
        e->tag[0] = SCENE3D_TAG_NONE;
        e->tag[1] = 0.0f;
      }
      e->flags = flags;
      e->cls = -1;
      if (groupCls[g] >= 0) {
        const uint8_t *col = exClassColour(&want.look, groupCls[g]);
        int light = (int)ceilf(groupLight[g] * 20.0f - 1e-4f);
        float p;
        if (light > 19) light = 19;
        p = (float)light / 20.0f;
        e->cls = (int8_t)kExClass[groupCls[g]];
        e->light = (int8_t)light;
        {
          /* The shade as the reader makes it, and the grey that multiplies
             it, so that a lot of another colour keeps its own hue. */
          float shadeSum = 0.0f, want = 0.0f, m;
          for (c3 = 0; c3 < 3; c3++) {
            shadeSum += (float)(uint8_t)((float)col[c3] +
                                         (255.0f - (float)col[c3]) * p + 0.5f);
            want += (float)v->rgba[c3];
          }
          m = shadeSum > 0.0f ? 255.0f * want / shadeSum : 255.0f;
          for (c3 = 0; c3 < 3; c3++) {
            e->rgba[c3] = (uint8_t)(m > 255.0f ? 255.0f : m + 0.5f);
          }
        }
      }
    }
    ok = exSetAdd(set, &t);
  }
  free(cls);
  free(parent);
  free(groupCls);
  free(groupLight);
  free(share);
  free(groupShare);
  scene3dMeshFree(&base);
  scene3dMeshFree(&other);
  return ok;
}

/* The words of a part: its colour, its choices, its weathering and its
 * rim and parapet, into out. */
static void exWords(char *out, size_t size, const ExVert *v, uint32_t ifMask,
                    uint32_t notMask) {
  size_t at = 0;
  int c;
  out[0] = '\0';
#define EX_ADD(...)                                                   \
  do {                                                                \
    int w = snprintf(out + at, size - at, __VA_ARGS__);               \
    if (w > 0 && (size_t)w < size - at) at += (size_t)w;              \
  } while (0)
  if (v->cls >= 0) {
    EX_ADD("%s", scene3dPieceClassName(v->cls));
    if (v->light > 0) EX_ADD("_light_%02d", v->light * 5);
  }
  for (c = 0; c < SCENE3D_PIECE_CHOICES; c++) {
    if ((ifMask >> c) & 1u) {
      EX_ADD("_if_%s", scene3dPieceChoiceName(c));
    }
    if ((notMask >> c) & 1u) EX_ADD("_not_%s", scene3dPieceChoiceName(c));
  }
  if (v->weather > 0) {
    EX_ADD("_weather_%s", scene3dPieceWeatherName(v->weather));
  }
  if (v->flags & 1u) EX_ADD("_rim");
  if (v->flags & 2u) EX_ADD("_parapet");
#undef EX_ADD
  /* With no colour, the words start at their first "_". */
  if (out[0] == '_') memmove(out, out + 1, strlen(out));
}

/* The choices of the cases a triangle is in, as sets of cases each of which
 * one part's _if_ and _not_ words pick out among the piece's cases:
 * written to ifs[] and nots[], returning how many. */
static int exCover(const ExCase *cases, int caseCount, uint32_t bits,
                   uint64_t in, uint32_t *ifs, uint32_t *nots, int most) {
  uint32_t all = bits, any = 0u, ifMask, notMask;
  uint64_t picked = 0;
  int i, b;
  if (in == 0 || most <= 0) return 0;
  for (i = 0; i < caseCount; i++) {
    if (((in >> i) & 1u) == 0u) continue;
    all &= cases[i].choices;
    any |= cases[i].choices;
  }
  ifMask = all & bits;
  notMask = ~any & bits;
  for (i = 0; i < caseCount; i++) {
    if ((cases[i].choices & ifMask) == ifMask &&
        (cases[i].choices & notMask) == 0u) {
      picked |= (uint64_t)1 << i;
    }
  }
  if (picked == in) {
    ifs[0] = ifMask;
    nots[0] = notMask;
    return 1;
  }
  /* Split on a choice that differs among them. */
  for (b = 0; b < 32; b++) {
    uint32_t bit = 1u << b;
    uint64_t with = 0, without = 0;
    int got;
    if ((bits & bit) == 0u || (all & bit) != 0u || (any & bit) == 0u) continue;
    for (i = 0; i < caseCount; i++) {
      if (((in >> i) & 1u) == 0u) continue;
      if (cases[i].choices & bit) {
        with |= (uint64_t)1 << i;
      } else {
        without |= (uint64_t)1 << i;
      }
    }
    got = exCover(cases, caseCount, bits, with, ifs, nots, most);
    return got + exCover(cases, caseCount, bits, without, ifs + got,
                         nots + got, most - got);
  }
  ifs[0] = ifMask;
  nots[0] = notMask;
  return 1;
}

#define EX_WORDS_MAX 512

/* While a tree is written by exWrite: its file's name, less ".glb", and
 * the model it is checked against for its size. */
static struct {
  const char *name;
  int         what, slot;
} s_exTree;

/* Writes the triangles of set, each in the parts its cases call for, as
 * dir/build_<name>[_<variant + 1>].glb. */
static bool exWrite(const char *dir, int piece, int variant,
                    const ExCase *cases, int caseCount, uint32_t bits,
                    const ExSet *set) {
  Scene3dMesh m;
  Scene3dGltfTeam team;
  Scene3dGltfBuffer bytes;
  char *words[EX_WORDS_MAX];
  int32_t *vertWord = NULL;
  int wordCount = 0;
  uint32_t i, cap = 0;
  char path[1024], file[96];
  bool ok = true;
  const char *why = NULL;

  scene3dMeshInit(&m);
  scene3dGltfBufferInit(&bytes);
  memset(&team, 0, sizeof(team));
  for (i = 0; i < set->tris.count && ok; i++) {
    const ExTri *t = &set->tris.tri[i];
    uint32_t ifs[64], nots[64];
    int cubes = exCover(cases, caseCount, bits, t->cases, ifs, nots, 64), q;
    for (q = 0; q < cubes && ok; q++) {
      int k;
      if (!scene3dMeshReserve(&m, 3, 3)) {
        ok = false;
        break;
      }
      if (m.vertCount + 3 > cap) {
        uint32_t grown = cap == 0 ? 4096u : cap * 2u;
        int32_t *more = (int32_t *)realloc(vertWord, grown * sizeof(int32_t));
        if (more == NULL) {
          ok = false;
          break;
        }
        vertWord = more;
        cap = grown;
      }
      for (k = 0; k < 3; k++) {
        const ExVert *e = &t->v[k];
        Scene3dVertex *v = &m.verts[m.vertCount];
        char w[160];
        int found;
        memset(v, 0, sizeof(*v));
        memcpy(v->pos, e->pos, sizeof(v->pos));
        memcpy(v->normal, e->normal, sizeof(v->normal));
        memcpy(v->rgba, e->rgba, 4);
        memcpy(v->tag, e->tag, sizeof(v->tag));
        v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
        exWords(w, sizeof(w), e, ifs[q], nots[q]);
        for (found = 0; found < wordCount; found++) {
          if (strcmp(words[found], w) == 0) break;
        }
        if (found == wordCount) {
          if (wordCount == EX_WORDS_MAX) {
            ok = false;
            break;
          }
          words[wordCount] = strdup(w);
          if (words[wordCount] == NULL) {
            ok = false;
            break;
          }
          wordCount++;
        }
        vertWord[m.vertCount] = found;
        m.indices[m.indexCount++] = m.vertCount++;
      }
    }
  }
  if (ok) {
    team.vertShade = (int8_t *)malloc(m.vertCount > 0 ? m.vertCount : 1);
    ok = team.vertShade != NULL && m.vertCount > 0;
    if (ok) memset(team.vertShade, -1, m.vertCount);
    team.vertCount = m.vertCount;
    team.vertWord = vertWord;
    team.words = (const char *const *)words;
  }
  if (ok) {
    /* A vertex shared by triangles of the same part is written once. */
    Scene3dMesh merged;
    int32_t *mergedWord = (int32_t *)malloc(m.vertCount * sizeof(int32_t));
    uint32_t slots = 1u, *slot;
    while (slots < m.vertCount * 2u) slots *= 2u;
    slot = (uint32_t *)calloc(slots, sizeof(uint32_t));
    scene3dMeshInit(&merged);
    ok = mergedWord != NULL && slot != NULL &&
         scene3dMeshReserve(&merged, m.vertCount, m.indexCount);
    for (i = 0; ok && i < m.vertCount; i++) {
      uint32_t h = exHash(&m.verts[i], sizeof(Scene3dVertex), 2166136261u);
      uint32_t at;
      h = exHash(&vertWord[i], sizeof(int32_t), h);
      at = h & (slots - 1u);
      while (slot[at] != 0 &&
             !(memcmp(&merged.verts[slot[at] - 1u], &m.verts[i],
                      sizeof(Scene3dVertex)) == 0 &&
               mergedWord[slot[at] - 1u] == vertWord[i])) {
        at = (at + 1u) & (slots - 1u);
      }
      if (slot[at] == 0) {
        mergedWord[merged.vertCount] = vertWord[i];
        merged.verts[merged.vertCount++] = m.verts[i];
        slot[at] = merged.vertCount;
      }
      merged.indices[merged.indexCount++] = slot[at] - 1u;
    }
    if (ok) {
      team.vertCount = merged.vertCount;
      team.vertWord = mergedWord;
      ok = s_exTree.name != NULL
               ? scene3dGltfSizeCheck(&merged, s_exTree.what, s_exTree.slot,
                                      &why)
               : scene3dPieceSizeCheckOf(piece, &merged, &why);
      if (!ok) {
        float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
        uint32_t j;
        int a;
        for (j = 0; j < merged.vertCount; j++) {
          for (a = 0; a < 3; a++) {
            if (merged.verts[j].pos[a] < lo[a]) lo[a] = merged.verts[j].pos[a];
            if (merged.verts[j].pos[a] > hi[a]) hi[a] = merged.verts[j].pos[a];
          }
        }
        fprintf(stderr, "Scene3dExport: %s %d: %s (%.3f..%.3f, %.3f..%.3f, "
                        "%.3f..%.3f)\n",
                scene3dPieceName(piece), variant + 1, why, lo[0], hi[0], lo[1],
                hi[1], lo[2], hi[2]);
      }
    }
    ok = ok && scene3dGltfWrite(&bytes, &merged, &team,
                                s_exTree.name != NULL ? s_exTree.name
                                                      : scene3dPieceName(piece));
    if (ok) {
      FILE *f;
      const char *kind = scene3dPieceIsCover(piece) ? "cover" : "build";
      if (s_exTree.name != NULL) {
        snprintf(file, sizeof(file), "%s.glb", s_exTree.name);
      } else if (variant == 0) {
        snprintf(file, sizeof(file), "%s_%s.glb", kind, scene3dPieceName(piece));
      } else {
        snprintf(file, sizeof(file), "%s_%s_%d.glb", kind,
                 scene3dPieceName(piece), variant + 1);
      }
      snprintf(path, sizeof(path), "%s/%s", dir, file);
      f = fopen(path, "wb");
      ok = f != NULL && fwrite(bytes.data, 1, bytes.size, f) == bytes.size;
      if (f != NULL) ok = fclose(f) == 0 && ok;
      if (ok) {
        printf("%-30s %6u verts %6u tris %4d parts %8u bytes\n", file,
               merged.vertCount, merged.indexCount / 3, wordCount,
               (unsigned)bytes.size);
      } else {
        fprintf(stderr, "Scene3dExport: cannot write %s\n", path);
      }
    } else if (why == NULL) {
      fprintf(stderr, "Scene3dExport: %s %d: the writer refused it\n",
              scene3dPieceName(piece), variant + 1);
    }
    free(slot);
    free(mergedWord);
    scene3dMeshFree(&merged);
  }
  free(team.vertShade);
  free(vertWord);
  while (wordCount > 0) free(words[--wordCount]);
  scene3dGltfBufferFree(&bytes);
  scene3dMeshFree(&m);
  return ok;
}

/* ---- the maps ---- */

static void exClear(OverviewMap *om) {
  memset(om->tile, GRASS, sizeof(om->tile));
}

static OverviewMap *exMap(void) {
  OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
  int x, y;
  if (om == NULL) return NULL;
  memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
  exClear(om);
  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    }
  }
  return om;
}

static void exRow(OverviewMap *om, int x0, int x1, int y, uint8_t tile) {
  int x;
  for (x = x0; x <= x1; x++) om->tile[x][y] = tile;
}

static void exColumn(OverviewMap *om, int x, int y0, int y1, uint8_t tile) {
  int y;
  for (y = y0; y <= y1; y++) om->tile[x][y] = tile;
}

/* The squares the variants are built on: each a different hash. */
static void exSquare(int variant, int tries, int *mx, int *my) {
  int k = variant * 37 + tries;
  *mx = 40 + (k * 7) % 160;
  *my = 40 + (k * 11 + k / 160) % 160;
}

/* How each piece is exported: how many variants, and which choices make it
 * differ. */
typedef struct ExPiece {
  int      piece;
  int      variants;
  uint32_t bits;
} ExPiece;

#define CH(key) SCENE3D_PIECE_CHOICE(key)

static const ExPiece kExPieces[] = {
  { SCENE3D_PIECE_FACADE_BAY, 6,
    CH(WIN2) | CH(COURSE) | CH(LINTELS) | CH(PITCHED) | CH(STAINS) },
  { SCENE3D_PIECE_FACADE_DOOR, 4,
    CH(WIN2) | CH(COURSE) | CH(LINTELS) | CH(PITCHED) | CH(STAINS) },
  { SCENE3D_PIECE_CORNER_OUTER, 3, CH(QUOINS) | CH(COURSE) | CH(PITCHED) },
  { SCENE3D_PIECE_ROOF_FLAT_MID, 4, 0u },
  { SCENE3D_PIECE_PARAPET_SIDE, 2, 0u },
  { SCENE3D_PIECE_PARAPET_CORNER, 2, 0u },
  { SCENE3D_PIECE_ROOF_PROP, 8, CH(TANKS) | CH(HUTS) },
  { SCENE3D_PIECE_ROOF_PITCH_MID, 1, 0u },
  { SCENE3D_PIECE_ROOF_GABLE, 1, 0u },
  { SCENE3D_PIECE_ROOF_CHIMNEY, 4, 0u },
  { SCENE3D_PIECE_WALL_POST, 2, 0u },
  { SCENE3D_PIECE_WALL_END, 3, 0u },
  { SCENE3D_PIECE_WALL_STRAIGHT, 4, 0u },
  { SCENE3D_PIECE_WALL_CORNER, 3, 0u },
  { SCENE3D_PIECE_WALL_T, 2, 0u },
  { SCENE3D_PIECE_WALL_CROSS, 2, 0u },
  { SCENE3D_PIECE_WALL_BREACH, 4,
    CH(WEST_WHOLE) | CH(WEST_END) | CH(EAST_WHOLE) | CH(EAST_END) },
  { SCENE3D_PIECE_WRECK_FLOOR, 3, 0u },
  { SCENE3D_PIECE_WRECK_WALL, 8, CH(WIN2) | CH(WEST_END) | CH(EAST_END) },
  { SCENE3D_PIECE_WRECK_INSIDE, 6, 0u },
  { SCENE3D_PIECE_SPILL_STRIP, 6, CH(BREACH) },
  { SCENE3D_PIECE_RUBBLE_HEAP, 6, 0u },
  { SCENE3D_PIECE_RUBBLE_WALL, 4, 0u },
};

/* The height of a wreck's rim at its corners the wreck pieces are built
 * with: about the mean of ultraRimAt's, so that what the _rim parts move by
 * to meet their neighbours is as little as it can be. */
#define EX_WRECK_RIM 0.37f

/* Sets up case c's map and want for a piece's choices on square (mx, my). */
static void exSetUp(ExCase *c, int piece, uint32_t ch, int mx, int my,
                    int variant) {
  OverviewMap *om = c->om;
  Scene3dGroundCapture *w = &c->want;
  Scene3dGroundPieceLook *look = &w->look;
  memset(w, 0, sizeof(*w));
  c->choices = ch;
  exClear(om);
  w->piece = piece;
  w->mx = mx;
  w->my = my;
  w->turn = 0;
  w->door = -1;
  look->windows = (ch & CH(WIN2)) ? 2 : 1;
  look->winWide = look->windows == 1 ? 0.28f : 0.175f;
  look->course = (ch & CH(COURSE)) != 0u;
  look->lintels = (ch & CH(LINTELS)) != 0u;
  look->quoins = (ch & CH(QUOINS)) != 0u;
  look->roofKind = (ch & CH(PITCHED)) ? 2 : (ch & CH(TANKS)) ? 1
                   : (ch & CH(HUTS))  ? 3 : 0;
  look->grime = (ch & CH(STAINS)) ? 0.75f : 0.37f;
  look->parapet = SCENE3D_PIECE_PARAPET;
  switch (piece) {
    case SCENE3D_PIECE_FACADE_BAY:
    case SCENE3D_PIECE_FACADE_DOOR:
      om->tile[mx][my] = BUILDING;
      w->noCorners = true;
      w->door = piece == SCENE3D_PIECE_FACADE_DOOR ? 1 : 0;
      break;
    case SCENE3D_PIECE_ROOF_FLAT_MID:
      om->tile[mx][my] = BUILDING;
      w->bareRoof = true;
      w->turn = -1;
      break;
    case SCENE3D_PIECE_PARAPET_SIDE:
    case SCENE3D_PIECE_PARAPET_CORNER:
      om->tile[mx][my] = BUILDING;
      w->wholeParapet = true;
      break;
    case SCENE3D_PIECE_CORNER_OUTER:
    case SCENE3D_PIECE_ROOF_PROP:
      om->tile[mx][my] = BUILDING;
      w->turn = piece == SCENE3D_PIECE_ROOF_PROP ? -1 : 0;
      break;
    case SCENE3D_PIECE_ROOF_PITCH_MID:
    case SCENE3D_PIECE_ROOF_GABLE:
    case SCENE3D_PIECE_ROOF_CHIMNEY:
      om->tile[mx][my] = BUILDING;
      look->roofKind = 2;
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_POST:
      exRow(om, mx - 4, mx + 4, my, BUILDING);
      om->tile[mx - 1][my] = RUBBLE;
      om->tile[mx + 1][my] = RUBBLE;
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_END:
      exRow(om, mx, mx + 6, my, BUILDING);
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_STRAIGHT:
      exRow(om, mx - 4, mx + 4, my, BUILDING);
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_CORNER:
      exRow(om, mx, mx + 5, my, BUILDING);
      exColumn(om, mx, my, my + 5, BUILDING);
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_T:
      exRow(om, mx - 4, mx + 4, my, BUILDING);
      exColumn(om, mx, my, my + 5, BUILDING);
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_CROSS:
      exRow(om, mx - 4, mx + 4, my, BUILDING);
      exColumn(om, mx, my - 4, my + 4, BUILDING);
      w->turn = -1;
      break;
    case SCENE3D_PIECE_WALL_BREACH:
      exRow(om, mx - 4, mx + 4, my, BUILDING);
      om->tile[mx][my] = HALFBUILDING;
      om->tile[mx - 1][my] = (ch & CH(WEST_WHOLE)) ? BUILDING
                             : (ch & CH(WEST_END)) ? RUBBLE
                                                   : HALFBUILDING;
      om->tile[mx + 1][my] = (ch & CH(EAST_WHOLE)) ? BUILDING
                             : (ch & CH(EAST_END)) ? RUBBLE
                                                   : HALFBUILDING;
      break;
    case SCENE3D_PIECE_WRECK_FLOOR:
    case SCENE3D_PIECE_WRECK_INSIDE:
      om->tile[mx][my] = HALFBUILDING;
      w->turn = -1;
      w->wreckRim = EX_WRECK_RIM;
      /* A roof come down in one wreck in three, leaning on a wall of the
         rim's mean height, where the 3D view has one in about two leaning
         on its highest wall: the piece is turned any way, and may lean on
         a lower one. */
      w->noFallenRoof = variant % 3 != 0;
      break;
    case SCENE3D_PIECE_WRECK_WALL:
      om->tile[mx][my] = HALFBUILDING;
      w->wreckRim = EX_WRECK_RIM;
      if (ch & CH(WEST_END)) om->tile[mx - 1][my] = BUILDING;
      if (ch & CH(EAST_END)) om->tile[mx + 1][my] = BUILDING;
      break;
    case SCENE3D_PIECE_SPILL_STRIP:
      if (ch & CH(BREACH)) {
        exRow(om, mx - 4, mx + 4, my, BUILDING);
      }
      om->tile[mx][my] = HALFBUILDING;
      break;
    case SCENE3D_PIECE_RUBBLE_HEAP:
      om->tile[mx][my] = RUBBLE;
      w->turn = -1;
      break;
    case SCENE3D_PIECE_RUBBLE_WALL:
      exRow(om, mx - 4, mx + 4, my, BUILDING);
      om->tile[mx][my] = RUBBLE;
      w->turn = -1;
      break;
    default:
      break;
  }
}

/* Whether a set of choices is one a piece can be built for. */
static bool exPossible(uint32_t ch) {
  if ((ch & CH(WEST_WHOLE)) && (ch & CH(WEST_END))) return false;
  if ((ch & CH(EAST_WHOLE)) && (ch & CH(EAST_END))) return false;
  if ((ch & CH(TANKS)) && (ch & CH(HUTS))) return false;
  return true;
}

/* ---- --pieces: the miniature look's ground cover as cover pieces ---- */

/* How many variants of each kind. */
static const int kExCoverVariants[SCENE3D_COVERS] = {
  6, 4, 4, 3, 3, 4, 6, 4, 4, 4, 4, 4, 3, 3, 4
};

/* The colour a vertex of a part of class cls takes where its kind's colours
 * are `colours`, t of the way up the piece. */
static void exCoverWant(const uint8_t colours[3][3], int cls, float t,
                        float want[3]) {
  int c3;
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  for (c3 = 0; c3 < 3; c3++) {
    float lo = (float)colours[0][c3], hi = (float)colours[1][c3];
    want[c3] = cls == SCENE3D_PIECE_CLASS_LOW     ? lo
               : cls == SCENE3D_PIECE_CLASS_TIP   ? hi
               : cls == SCENE3D_PIECE_CLASS_INNER ? (float)colours[2][c3]
                                                  : (float)(uint8_t)(lo + (hi - lo) * t + 0.5f);
  }
}

/* Builds variant v of a kind in its own colours and again with each class's
 * halved, finds which class each part takes, and adds its triangles to set
 * as the one case. False where it builds nothing or memory ran out. */
static bool exCaptureCover(ExSet *set, int kind, int variant) {
  static const int kClass[3] = { SCENE3D_PIECE_CLASS_LOW, SCENE3D_PIECE_CLASS_TIP,
                                 SCENE3D_PIECE_CLASS_INNER };
  Scene3dMesh base, other;
  uint8_t colours[3][3];
  uint8_t *took = NULL;
  int *parent = NULL, *groupCls = NULL;
  float *groupLight = NULL;
  uint32_t i, n;
  bool ok;
  int k, c3;

  scene3dMeshInit(&base);
  scene3dMeshInit(&other);
  float top = 0.0f;
  scene3dGroundCoverColours(kind, colours);
  ok = scene3dGroundCaptureCover(&base, kind, variant, colours) &&
       base.vertCount > 0;
  n = base.vertCount;
  for (i = 0; ok && i < n; i++) {
    if (base.verts[i].pos[1] > top) top = base.verts[i].pos[1];
  }
  if (top < 0.001f) top = 0.001f;
  if (ok) {
    took = (uint8_t *)calloc(n, 1);
    parent = (int *)malloc(n * sizeof(int));
    groupCls = (int *)malloc(n * sizeof(int));
    groupLight = (float *)calloc(n, sizeof(float));
    ok = took != NULL && parent != NULL && groupCls != NULL &&
         groupLight != NULL;
  }
  for (k = 0; k < 3 && ok; k++) {
    uint8_t halved[3][3];
    memcpy(halved, colours, sizeof(halved));
    for (c3 = 0; c3 < 3; c3++) halved[k][c3] = (uint8_t)(colours[k][c3] / 2);
    ok = scene3dGroundCaptureCover(&other, kind, variant, halved) &&
         other.vertCount == n;
    for (i = 0; ok && i < n; i++) {
      float d = 0.0f;
      for (c3 = 0; c3 < 3; c3++) {
        d += fabsf((float)base.verts[i].rgba[c3] - (float)other.verts[i].rgba[c3]);
      }
      if (d > 4.0f) took[i] |= (uint8_t)(1u << k);
    }
  }
  if (!ok) {
    fprintf(stderr, "Scene3dExport: cover %s %d does not build alike in "
                    "other colours\n", scene3dCoverWord(kind), variant + 1);
  }
  if (ok) {
    /* The vertices that share triangles share a part: rise where it has both
       a low and a tip colour, and otherwise the commonest class in it. */
    int (*votes)[4] = (int (*)[4])calloc(n, sizeof(*votes));
    ok = votes != NULL;
    for (i = 0; i < n; i++) parent[i] = (int)i;
    for (i = 0; ok && i + 2 < base.indexCount; i += 3) {
      int a = exFind(parent, (int)base.indices[i]);
      int b = exFind(parent, (int)base.indices[i + 1]);
      int d = exFind(parent, (int)base.indices[i + 2]);
      parent[b] = a;
      parent[exFind(parent, d)] = a;
    }
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i);
      for (k = 0; k < 3; k++) {
        if (took[i] & (1u << k)) votes[g][k]++;
      }
      if ((took[i] & 3u) == 3u) votes[g][3]++;
    }
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i), most = -1;
      if (g != (int)i) continue;
      if (votes[g][3] > 0 || (votes[g][0] > 0 && votes[g][1] > 0)) {
        groupCls[g] = SCENE3D_PIECE_CLASS_RISE;
        continue;
      }
      for (k = 0; k < 3; k++) {
        if (votes[g][k] > 0 && (most < 0 || votes[g][k] > votes[g][most])) {
          most = k;
        }
      }
      groupCls[g] = most < 0 ? -1 : kClass[most];
    }
    free(votes);
    /* A shade light enough for the lightest of each part. */
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i);
      float want[3];
      if (groupCls[g] < 0) continue;
      exCoverWant(colours, groupCls[g], base.verts[i].pos[1] / top, want);
      for (c3 = 0; c3 < 3; c3++) {
        float t = (float)base.verts[i].rgba[c3], cc = want[c3];
        if (t > cc) {
          float need = (t - cc) / (255.0f - cc);
          if (need > groupLight[g]) groupLight[g] = need;
        }
      }
    }
  }
  for (i = 0; ok && i + 2 < base.indexCount; i += 3) {
    ExTri t;
    int q;
    memset(&t, 0, sizeof(t));
    t.cases = 1u;
    for (q = 0; q < 3; q++) {
      const Scene3dVertex *v = &base.verts[base.indices[i + q]];
      ExVert *e = &t.v[q];
      int g = exFind(parent, (int)base.indices[i + q]);
      memcpy(e->pos, v->pos, sizeof(e->pos));
      memcpy(e->normal, v->normal, sizeof(e->normal));
      memcpy(e->rgba, v->rgba, 4);
      memcpy(e->tag, v->tag, sizeof(e->tag));
      e->weather = 0;
      e->flags = 0;
      e->cls = -1;
      if (groupCls[g] >= 0) {
        int light = (int)ceilf(groupLight[g] * 20.0f - 1e-4f);
        float want[3];
        if (light > 19) light = 19;
        exCoverWant(colours, groupCls[g], v->pos[1] / top, want);
        e->cls = (int8_t)groupCls[g];
        e->light = (int8_t)light;
        for (c3 = 0; c3 < 3; c3++) {
          float lit = want[c3] + (255.0f - want[c3]) * (float)light / 20.0f;
          float m = lit > 0.0f ? 255.0f * (float)v->rgba[c3] / lit : 255.0f;
          e->rgba[c3] = (uint8_t)(m > 255.0f ? 255.0f : m + 0.5f);
        }
      }
    }
    ok = exSetAdd(set, &t);
  }
  free(took);
  free(parent);
  free(groupCls);
  free(groupLight);
  scene3dMeshFree(&base);
  scene3dMeshFree(&other);
  return ok;
}

/* Writes every kind's cover pieces into dir. */
static bool writeCover(const char *dir, int *written, int *failed) {
  int kind;
  for (kind = 0; kind < SCENE3D_COVERS; kind++) {
    int variant;
    for (variant = 0; variant < kExCoverVariants[kind]; variant++) {
      ExCase one;
      ExSet set;
      bool ok;
      memset(&one, 0, sizeof(one));
      memset(&set, 0, sizeof(set));
      ok = exCaptureCover(&set, kind, variant) &&
           exWrite(dir, SCENE3D_COVER_PIECE(kind), variant, &one, 1, 0u, &set);
      exSetFree(&set);
      if (ok) {
        (*written)++;
      } else {
        (*failed)++;
        break;
      }
    }
  }
  return true;
}

/* ---- --pieces: the miniature look's trees as a skin's tree files ---- */

/* The tree colour classes and the palette colour each is built in. */
#define EX_TREE_CLASSES 5
static const int kExTreeClass[EX_TREE_CLASSES][2] = {
  { SCENE3D_PIECE_CLASS_LEAFDARK, SCENE3D_PALI_LEAF_DARK },
  { SCENE3D_PIECE_CLASS_LEAF, SCENE3D_PALI_LEAF },
  { SCENE3D_PIECE_CLASS_LEAFLIGHT, SCENE3D_PALI_LEAF_LIGHT },
  { SCENE3D_PIECE_CLASS_WOOD, SCENE3D_PALI_WOOD },
  { SCENE3D_PIECE_CLASS_WOODPALE, SCENE3D_PALI_WOOD_PALE }
};

/* Builds a slot's tree in a form with the built-in palette and again with
 * each class's colour halved, finds which class each part takes (the
 * commonest among its vertices), and adds its triangles to set. */
static bool exCaptureTree(ExSet *set, int slot, int form) {
  const Scene3dPalette *pal = &kScene3dPaletteBuiltIn;
  Scene3dMesh base, other;
  int8_t *cls = NULL;
  int *parent = NULL, *groupCls = NULL;
  float *groupLight = NULL;
  uint32_t i, n;
  bool ok;
  int k, c3;

  scene3dMeshInit(&base);
  scene3dMeshInit(&other);
  ok = scene3dGroundFirTree(&base, slot, form, pal) && base.vertCount > 0;
  n = base.vertCount;
  if (ok) {
    cls = (int8_t *)malloc(n);
    parent = (int *)malloc(n * sizeof(int));
    groupCls = (int *)malloc(n * sizeof(int));
    groupLight = (float *)calloc(n, sizeof(float));
    ok = cls != NULL && parent != NULL && groupCls != NULL &&
         groupLight != NULL;
  }
  for (i = 0; ok && i < n; i++) cls[i] = -1;
  for (k = 0; ok && k < EX_TREE_CLASSES; k++) {
    Scene3dPalette halved = *pal;
    for (c3 = 0; c3 < 3; c3++) {
      halved.colour[kExTreeClass[k][1]][c3] =
          (uint8_t)(halved.colour[kExTreeClass[k][1]][c3] / 2);
    }
    scene3dMeshClear(&other);
    ok = scene3dGroundFirTree(&other, slot, form, &halved) &&
         other.vertCount == n;
    for (i = 0; ok && i < n; i++) {
      float d = 0.0f;
      for (c3 = 0; c3 < 3; c3++) {
        d += fabsf((float)base.verts[i].rgba[c3] - (float)other.verts[i].rgba[c3]);
      }
      if (d > 4.0f) cls[i] = (int8_t)k;
    }
  }
  if (ok) {
    int (*votes)[EX_TREE_CLASSES + 1] =
        (int (*)[EX_TREE_CLASSES + 1])calloc(n, sizeof(*votes));
    ok = votes != NULL;
    for (i = 0; i < n; i++) parent[i] = (int)i;
    for (i = 0; ok && i + 2 < base.indexCount; i += 3) {
      int a = exFind(parent, (int)base.indices[i]);
      int b = exFind(parent, (int)base.indices[i + 1]);
      int d = exFind(parent, (int)base.indices[i + 2]);
      parent[b] = a;
      parent[exFind(parent, d)] = a;
    }
    for (i = 0; ok && i < n; i++) votes[exFind(parent, (int)i)][cls[i] + 1]++;
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i), most = 0, kk;
      if (g != (int)i) continue;
      for (kk = 1; kk <= EX_TREE_CLASSES; kk++) {
        if (votes[g][kk] > votes[g][most] || (most == 0 && votes[g][kk] > 0)) {
          most = kk;
        }
      }
      groupCls[g] = most - 1;
    }
    free(votes);
    /* A shade light enough for the lightest of each part. */
    for (i = 0; ok && i < n; i++) {
      int g = exFind(parent, (int)i);
      if (groupCls[g] < 0) continue;
      for (c3 = 0; c3 < 3; c3++) {
        float t = (float)base.verts[i].rgba[c3];
        float cc = (float)pal->colour[kExTreeClass[groupCls[g]][1]][c3];
        if (t > cc && cc < 255.0f) {
          float need = (t - cc) / (255.0f - cc);
          if (need > groupLight[g]) groupLight[g] = need;
        }
      }
    }
  }
  for (i = 0; ok && i + 2 < base.indexCount; i += 3) {
    ExTri t;
    int q;
    memset(&t, 0, sizeof(t));
    t.cases = 1u;
    for (q = 0; q < 3; q++) {
      const Scene3dVertex *v = &base.verts[base.indices[i + q]];
      ExVert *e = &t.v[q];
      int g = exFind(parent, (int)base.indices[i + q]);
      memcpy(e->pos, v->pos, sizeof(e->pos));
      memcpy(e->normal, v->normal, sizeof(e->normal));
      memcpy(e->rgba, v->rgba, 4);
      e->tag[0] = SCENE3D_VERTEX_MATERIAL(v->tag[0]);
      /* How far it sways, as the built-in tree's own vertex has it, which
         also says where the drawer shrinks it to; a whole fir or broadleaf
         carries SCENE3D_CARRY_SETTLE too. */
      e->tag[1] = v->tag[1];
      e->cls = -1;
      if (groupCls[g] >= 0) {
        int light = (int)ceilf(groupLight[g] * 20.0f - 1e-4f);
        const uint8_t *col = pal->colour[kExTreeClass[groupCls[g]][1]];
        if (light > 19) light = 19;
        e->cls = (int8_t)kExTreeClass[groupCls[g]][0];
        e->light = (int8_t)light;
        for (c3 = 0; c3 < 3; c3++) {
          float lit = (float)col[c3] +
                      (255.0f - (float)col[c3]) * (float)light / 20.0f;
          float m = lit > 0.0f ? 255.0f * (float)v->rgba[c3] / lit : 255.0f;
          e->rgba[c3] = (uint8_t)(m > 255.0f ? 255.0f : m + 0.5f);
        }
      }
    }
    ok = exSetAdd(set, &t);
  }
  free(cls);
  free(parent);
  free(groupCls);
  free(groupLight);
  scene3dMeshFree(&base);
  scene3dMeshFree(&other);
  return ok;
}

/* Writes the miniature look's trees as a skin's tree files into dir,
 * tree_<n>.glb and tree_<n>_far.glb for every variant, and the plain look's
 * round trees, which a skin may start from too, into plainDir. */
static bool writeTrees(const char *dir, const char *plainDir, int *written,
                       int *failed) {
  int slot, form;
  for (slot = 0; slot < SCENE3D_TREE_SLOTS; slot++) {
    for (form = 0; form < 2; form++) {
      char name[32];
      ExCase one;
      ExSet set;
      bool ok;
      snprintf(name, sizeof(name), form == 0 ? "tree_%d" : "tree_%d_far", slot);
      memset(&one, 0, sizeof(one));
      memset(&set, 0, sizeof(set));
      s_exTree.name = name;
      s_exTree.what = form == 0 ? (int)SCENE3D_MODEL_TREE : SCENE3D_GLTF_TREE_FAR;
      s_exTree.slot = slot;
      ok = exCaptureTree(&set, slot, form) &&
           exWrite(dir, 0, 0, &one, 1, 0u, &set);
      s_exTree.name = NULL;
      exSetFree(&set);
      if (ok) {
        (*written)++;
      } else {
        fprintf(stderr, "Scene3dExport: %s does not write\n", name);
        (*failed)++;
      }
    }
  }
  if (!makeDir(plainDir)) return false;
  for (slot = 0; slot < SCENE3D_TREE_VARIANTS; slot++) {
    for (form = 0; form < 2; form++) {
      Scene3dGltfModel m;
      int before = s_failed;
      memset(&m, 0, sizeof(m));
      snprintf(m.name, sizeof(m.name), form == 0 ? "tree_%d" : "tree_%d_far",
               slot);
      m.what = form == 0 ? (int)SCENE3D_MODEL_TREE : SCENE3D_GLTF_TREE_FAR;
      m.param = slot;
      writeOne(plainDir, &m);
      if (s_failed != before) {
        (*failed)++;
      } else {
        (*written)++;
      }
    }
  }
  return true;
}

static bool writePieces(const char *out) {
  char dir[1024];
  OverviewMap *om = exMap();
  size_t p;
  int written = 0, failed = 0;
  if (om == NULL || !makeDir(out)) {
    free(om);
    return false;
  }
  snprintf(dir, sizeof(dir), "%s/3d", out);
  if (!makeDir(dir)) {
    free(om);
    return false;
  }
  for (p = 0; p < sizeof(kExPieces) / sizeof(kExPieces[0]); p++) {
    const ExPiece *ep = &kExPieces[p];
    int variant, tries = 0;
    for (variant = 0; variant < ep->variants; variant++) {
      ExCase cases[64];
      int caseCount = 0, bitCount = 0, b, i;
      uint32_t bitList[32], combo;
      ExSet set;
      bool ok = true, any = false;
      memset(&set, 0, sizeof(set));
      for (b = 0; b < 32; b++) {
        if (ep->bits & (1u << b)) bitList[bitCount++] = 1u << b;
      }
      for (combo = 0; combo < (1u << bitCount) && caseCount < 64; combo++) {
        uint32_t ch = 0u;
        for (b = 0; b < bitCount; b++) {
          if (combo & (1u << b)) ch |= bitList[b];
        }
        if (!exPossible(ch)) continue;
        cases[caseCount].om = om;
        cases[caseCount].choices = ch;
        caseCount++;
      }
      /* A square where every case builds the piece. */
      for (; tries < 400; tries++) {
        int mx, my;
        exSquare(variant, tries, &mx, &my);
        exSetFree(&set);
        any = true;
        for (i = 0; i < caseCount && any; i++) {
          exSetUp(&cases[i], ep->piece, cases[i].choices, mx, my, variant);
          any = exCapture(&set, &cases[i], i,
                          (uint8_t)((ep->piece == SCENE3D_PIECE_WRECK_WALL ||
                                     ep->piece == SCENE3D_PIECE_WALL_BREACH)
                                        ? 1u
                                    : (ep->piece == SCENE3D_PIECE_FACADE_BAY ||
                                       ep->piece == SCENE3D_PIECE_FACADE_DOOR ||
                                       ep->piece == SCENE3D_PIECE_CORNER_OUTER ||
                                       ep->piece == SCENE3D_PIECE_PARAPET_SIDE ||
                                       ep->piece ==
                                           SCENE3D_PIECE_PARAPET_CORNER)
                                        ? 2u
                                        : 0u));
        }
        if (any) {
          tries++;
          break;
        }
      }
      if (!any) {
        fprintf(stderr, "Scene3dExport: %s %d: no square builds it\n",
                scene3dPieceName(ep->piece), variant + 1);
        ok = false;
      }
      ok = ok && exWrite(dir, ep->piece, variant, cases, caseCount, ep->bits,
                         &set);
      exSetFree(&set);
      if (ok) {
        written++;
      } else {
        failed++;
        break;
      }
    }
  }
  free(om);
  if (!writeCover(dir, &written, &failed)) failed++;
  {
    char plainDir[1024];
    snprintf(plainDir, sizeof(plainDir), "%s/3d-plain-trees", out);
    if (!writeTrees(dir, plainDir, &written, &failed)) failed++;
  }
  printf("%d pieces written, %d failed, %d warnings\n", written, failed,
         s_exWarnings);
  return failed == 0;
}

#undef CH

int main(int argc, char **argv) {
  static Scene3dGltfModel models[SCENE3D_GLTF_MODELS_MAX];
  const char *out = NULL;
  bool all = false, full = false, pieces = false;
  char dir[1024], dirAll[1024];
  int i, count;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--all") == 0) {
      all = true;
    } else if (strcmp(argv[i], "--full") == 0) {
      full = true;
    } else if (strcmp(argv[i], "--pieces") == 0) {
      pieces = true;
    } else if (argv[i][0] == '-' || out != NULL) {
      out = NULL;
      break;
    } else {
      out = argv[i];
    }
  }
  if (out == NULL) {
    fprintf(stderr,
            "Usage: Scene3dExport [--all] [--full] <output directory>\n"
            "       Scene3dExport --pieces <output directory>\n");
    return 2;
  }
  if (pieces) return writePieces(out) ? 0 : 1;
  printf("Team colour %d %d %d\n", kScene3dGltfTeamColour[0],
         kScene3dGltfTeamColour[1], kScene3dGltfTeamColour[2]);
  if (!makeDir(out)) return 1;
  count = scene3dGltfModels(models, SCENE3D_GLTF_MODELS_MAX);
  if (count > SCENE3D_GLTF_MODELS_MAX) {
    fprintf(stderr, "Scene3dExport: more models than SCENE3D_GLTF_MODELS_MAX\n");
    return 1;
  }
  snprintf(dir, sizeof(dir), "%s/3d", out);
  if (!makeDir(dir)) return 1;
  snprintf(dirAll, sizeof(dirAll), "%s/3d-all", out);
  if (all && !makeDir(dirAll)) return 1;
  for (i = 0; i < count; i++) {
    if (!models[i].all) {
      writeOne(dir, &models[i]);
    } else if (all) {
      writeOne(dirAll, &models[i]);
    }
  }
  if (full) {
    /* Every model of the skin folder that has a fuller one, under the same
     * name. */
    char dirFull[1024];
    snprintf(dirFull, sizeof(dirFull), "%s/3d-full", out);
    if (!makeDir(dirFull)) return 1;
    for (i = 0; i < count; i++) {
      Scene3dGltfModel model;
      if (models[i].all || models[i].what < 0 ||
          models[i].what >= (int)SCENE3D_MODEL_COUNT ||
          !scene3dModelHasFull((Scene3dModelKind)models[i].what)) {
        continue;
      }
      model = models[i];
      /* With no camouflage and with the parts in the team colour in one
       * shade each, which is what a skin's file can hold. */
      model.param = scene3dModelFullParam((Scene3dModelKind)model.what,
                                          model.param, true) +
                    SCENE3D_MODEL_FULL_ONE_SHADE;
      writeOne(dirFull, &model);
    }
  }
  printf("%d written, %d failed\n", s_written, s_failed);
  return s_failed == 0 ? 0 : 1;
}
