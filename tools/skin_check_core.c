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
 *Name:          Skin check
 *Filename:      skin_check_core.c
 *Purpose:
 *  The checks behind tools/skin_check.c (see skin_check.h).
 *  Every verdict comes from the game's own code where the
 *  game has one: the skin index and skin.ini parser
 *  (skin_source.c, skin_scene3d.c), the 2D sheet builder
 *  (tileloader.c) and the 3D view's skin (scene3d_skin.c),
 *  which is exercised the way the 3D view exercises it.
 *  What this file adds is the reading of the answers: why a
 *  file was not used, what a model is made of, and which
 *  files nothing asked for.
 *********************************************************/

#include "skin_check.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "nanosvg.h"
#include "stb_image.h"

#include "skin_scene3d.h"
#include "skin_source.h"
#include "sound_variants.h"
#include "tileloader.h"
#include "tilemap.h"

#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_pieces.h"
#include "scene3d/scene3d_skin.h"
#include "scene3d/scene3d_swamp.h"

/* ------------------------------------------------------------------ */
/* Tables                                                              */
/* ------------------------------------------------------------------ */

/* The sound names, as sound.c's soundFiles[] has them. CMakeLists.txt
 * compares the two lists when it configures, so they cannot drift apart
 * unnoticed: keep each name on a line of its own, in quotes. */
static const char *const kSoundNames[] = {
    "tank_sinking_near.wav",
    "tank_sinking_far.wav",
    "shot_tree_near.wav",
    "shot_tree_far.wav",
    "shot_building_near.wav",
    "shot_building_far.wav",
    "shooting_self.wav",
    "shooting_near.wav",
    "shooting_far.wav",
    "mine_explosion_near.wav",
    "mine_explosion_far.wav",
    "big_explosion_far.wav",
    "man_dying_near.wav",
    "man_dying_far.wav",
    "man_building_near.wav",
    "man_building_far.wav",
    "hit_tank_self.wav",
    "hit_tank_near.wav",
    "hit_tank_far.wav",
    "farming_tree_near.wav",
    "farming_tree_far.wav",
    "bubbles.wav",
    "big_explosion_near.wav",
    "man_lay_mine_near.wav",
    "lobby_chat.wav",
    "lobby_ready.wav",
    "lobby_unready.wav",
    "lobby_countdown.wav",
    "lobby_game_start.wav",
    "lobby_player_join.wav",
    "lobby_player_leave.wav",
    "ping_default.wav",
    "ping_standard.wav",
    "ping_caution.wav",
    "ping_assist.wav",
    "ping_attack.wav",
    "ping_onmyway.wav",
    "ping_botcommand.wav",
};
#define SOUND_COUNT ((int)(sizeof(kSoundNames) / sizeof(kSoundNames[0])))

/* The words the glTF writer names each material's parts with, by
 * SCENE3D_MATERIAL_* (scene3d_gltf.h, Parts). The unit test
 * skin_check_material_words holds this to the writer. */
static const char *const kMaterialWords[] = {
    "unlit",  "plain",  "water",    "ground",     "masonry", "swamp",
    "rock",   "glow",   "track",    "leaves",     "flag",    "gun",
    "bow_wave", "leaves_far", "facing", "canopy", "tuft",    "paving",
    "foam",   "wing",
};
#define MATERIAL_WORDS ((int)(sizeof(kMaterialWords) / sizeof(kMaterialWords[0])))

/* The parts a model's moving or team-coloured pieces are, which a skin's
 * model that lacks them loses, and what is lost. TEAM_PART is not a
 * material: the parts that take the team colour. */
#define TEAM_PART 31
static const struct {
  int         part;
  const char *what;
  const char *lost;
} kFunctionalParts[] = {
    { 8,  "track",    "the tracks do not run as the tank moves" },
    { 11, "gun",      "nothing slides back when the gun fires" },
    { 10, "flag",     "no flag waves on it" },
    { 12, "bow_wave", "no white water shows at its bow while it is under way" },
    { 19, "wing",     "its wings do not beat: it is drawn as it is" },
};
#define FUNCTIONAL_PARTS \
  ((int)(sizeof(kFunctionalParts) / sizeof(kFunctionalParts[0])))

/* The [Skin] keys, for naming the one a misspelt key was meant to be. Which
 * keys are known is the game parser's answer, not this list's; the unit test
 * skin_check_key_names holds each of these to the parser. */
static const char *const kSkinKeys[] = {
    "Name", "Author", "Notes", "WorkshopId", "WorkshopAuthor",
    "MaxPixelDensity", "InGameRotate", "RecommendedFilter",
};
#define SKIN_KEYS ((int)(sizeof(kSkinKeys) / sizeof(kSkinKeys[0])))

/* The parts of a [Scene3dCover] key after its kind's word. */
static const char *const kCoverParts[] = {"Density", "Size", "Spread",
                                          "Grounds"};

static const char *const kAreaNames[SKIN_CHECK_AREAS] = {
    "skin",            "skin.ini",        "2D art",
    "craters",         "background",      "sounds",
    "3D look",         "3D models",       "trees",
    "gulls and ducks", "building pieces", "ground cover",
    "ground images",   "sky images",      "team colour",
    "files never read",
};

/* The colours models are read in to tell their team parts: two that no
 * model's own colours are. */
static const uint8_t kTeamA[4] = {220, 30, 40, 255};
static const uint8_t kTeamB[4] = {30, 60, 210, 255};

const char *skinCheckMaterialWord(int material) {
  if (material < 0 || material >= MATERIAL_WORDS) return NULL;
  return kMaterialWords[material];
}

const char *skinCheckAreaName(int area) {
  if (area < 0 || area >= SKIN_CHECK_AREAS) return "?";
  return kAreaNames[area];
}

const char *skinCheckStatusWord(SkinCheckStatus status) {
  switch (status) {
    case SKIN_CHECK_SUPPLIED: return "SUPPLIED";
    case SKIN_CHECK_MISSING:  return "MISSING";
    case SKIN_CHECK_WARNING:  return "WARNING";
    case SKIN_CHECK_PROBLEM:  return "PROBLEM";
    default:                  return "NOTE";
  }
}

/* ------------------------------------------------------------------ */
/* The report                                                          */
/* ------------------------------------------------------------------ */

static char *dupString(const char *s) {
  size_t n = strlen(s ? s : "");
  char *d = (char *)malloc(n + 1);
  if (d != NULL) memcpy(d, s ? s : "", n + 1);
  return d;
}

static void addLine(SkinCheckReport *r, int area, const char *name,
                    SkinCheckStatus status, int weight, const char *fmt,
                    ...) {
  char text[2048];
  va_list ap;
  SkinCheckLine *l;
  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  if (r->count == r->cap) {
    int cap = r->cap ? r->cap * 2 : 128;
    SkinCheckLine *grown =
        (SkinCheckLine *)realloc(r->lines, (size_t)cap * sizeof *grown);
    if (grown == NULL) return;
    r->lines = grown;
    r->cap = cap;
  }
  l = &r->lines[r->count];
  l->area = area;
  l->name = dupString(name);
  l->status = status;
  l->weight = weight;
  l->text = dupString(text);
  l->seq = r->count;
  r->count++;
}

static int compareLines(const void *a, const void *b) {
  const SkinCheckLine *x = (const SkinCheckLine *)a;
  const SkinCheckLine *y = (const SkinCheckLine *)b;
  int c;
  if (x->area != y->area) return x->area < y->area ? -1 : 1;
  c = strcmp(x->name, y->name);
  if (c != 0) return c;
  return x->seq < y->seq ? -1 : x->seq > y->seq;
}

void skinCheckFree(SkinCheckReport *r) {
  int i;
  if (r == NULL) return;
  for (i = 0; i < r->count; i++) {
    free(r->lines[i].name);
    free(r->lines[i].text);
  }
  free(r->lines);
  free(r->sprites);
  free(r->path);
  memset(r, 0, sizeof *r);
}

const SkinCheckLine *skinCheckFind(const SkinCheckReport *r, int area,
                                   const char *name) {
  int i;
  if (r == NULL || name == NULL) return NULL;
  for (i = 0; i < r->count; i++) {
    if (r->lines[i].area == area && strcmp(r->lines[i].name, name) == 0) {
      return &r->lines[i];
    }
  }
  return NULL;
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* A growing list of names, looked up by straight comparison: a skin has a
 * few thousand files at most. */
typedef struct Names {
  char **item;
  int    count, cap;
} Names;

static bool namesHas(const Names *n, const char *s) {
  int i;
  for (i = 0; i < n->count; i++) {
    if (strcmp(n->item[i], s) == 0) return true;
  }
  return false;
}

static void namesAdd(Names *n, const char *s) {
  if (namesHas(n, s)) return;
  if (n->count == n->cap) {
    int cap = n->cap ? n->cap * 2 : 64;
    char **grown = (char **)realloc(n->item, (size_t)cap * sizeof *grown);
    if (grown == NULL) return;
    n->item = grown;
    n->cap = cap;
  }
  n->item[n->count++] = dupString(s);
}

static void namesFree(Names *n) {
  int i;
  for (i = 0; i < n->count; i++) free(n->item[i]);
  free(n->item);
  memset(n, 0, sizeof *n);
}

static int lowerChar(int c) {
  return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

/* The edit distance between a and b, letters compared without case, for
 * names under 128 letters. */
static int editDistance(const char *a, const char *b) {
  int la = (int)strlen(a), lb = (int)strlen(b);
  int row[129], prev[129];
  int i, j;
  if (la > 128 || lb > 128) return 1000;
  for (j = 0; j <= lb; j++) prev[j] = j;
  for (i = 1; i <= la; i++) {
    row[0] = i;
    for (j = 1; j <= lb; j++) {
      int cost = lowerChar((unsigned char)a[i - 1]) ==
                         lowerChar((unsigned char)b[j - 1])
                     ? 0
                     : 1;
      int best = prev[j] + 1;
      if (row[j - 1] + 1 < best) best = row[j - 1] + 1;
      if (prev[j - 1] + cost < best) best = prev[j - 1] + cost;
      row[j] = best;
    }
    memcpy(prev, row, sizeof(int) * (size_t)(lb + 1));
  }
  return prev[lb];
}

/* The nearest of candidates to name, close enough to be the one meant
 * (about a third of its letters wrong at most), or NULL. */
static const char *nearestName(const char *name, const char *const *cand,
                               int count) {
  const char *best = NULL;
  int bestD = 1000, i;
  int limit = (int)strlen(name) / 3;
  if (limit < 2) limit = 2;
  for (i = 0; i < count; i++) {
    int d;
    if (cand[i] == NULL) continue;
    d = editDistance(name, cand[i]);
    if (d < bestD) {
      bestD = d;
      best = cand[i];
    }
  }
  return bestD <= limit ? best : NULL;
}

static bool endsWith(const char *s, const char *tail) {
  size_t n = strlen(s), t = strlen(tail);
  return n >= t && SDL_strcasecmp(s + n - t, tail) == 0;
}

/* A skin file's bytes, NUL-terminated and SDL_free'd by the caller. */
static bool readFile(SkinSource *src, const char *name, void **buf,
                     size_t *len) {
  *buf = NULL;
  *len = 0;
  return skinSourceRead(src, name, buf, len);
}

/* Width and height of a PNG or JPEG from its header; false where stb_image
 * cannot read it. */
static bool imageSize(SkinSource *src, const char *name, int *w, int *h) {
  void *buf;
  size_t len;
  int comp = 0;
  bool ok;
  if (!readFile(src, name, &buf, &len)) return false;
  ok = len > 0 && len < (size_t)INT32_MAX &&
       stbi_info_from_memory((const unsigned char *)buf, (int)len, w, h,
                             &comp) != 0;
  if (ok) {
    /* stb_image reads the header alone; a file it cannot decode whole is
       refused by the game, so decode it as the game does. */
    int dw, dh, dc;
    unsigned char *px = stbi_load_from_memory((const unsigned char *)buf,
                                              (int)len, &dw, &dh, &dc, 4);
    ok = px != NULL;
    if (px) stbi_image_free(px);
  }
  SDL_free(buf);
  return ok;
}

static bool svgReads(SkinSource *src, const char *name) {
  void *buf;
  size_t len;
  NSVGimage *img;
  bool ok;
  if (!readFile(src, name, &buf, &len)) return false;
  img = nsvgParse((char *)buf, "px", 96.0f);
  ok = img != NULL && img->width >= 1.0f && img->height >= 1.0f;
  if (img) nsvgDelete(img);
  SDL_free(buf);
  return ok;
}

static bool bmpSize(SkinSource *src, const char *name, int *w, int *h) {
  void *buf;
  size_t len;
  SDL_Surface *s = NULL;
  if (!readFile(src, name, &buf, &len)) return false;
  if (len > 0) {
    SDL_IOStream *io = SDL_IOFromMem(buf, len);
    if (io) s = SDL_LoadBMP_IO(io, true);
  }
  SDL_free(buf);
  if (s == NULL) return false;
  *w = s->w;
  *h = s->h;
  SDL_DestroySurface(s);
  return true;
}

/* A list of names joined for a line, cut after `most` with how many more. */
static void joinNames(char *out, size_t size, const Names *n, int most) {
  int i;
  size_t at = 0;
  out[0] = '\0';
  for (i = 0; i < n->count && i < most; i++) {
    int w = snprintf(out + at, size - at, "%s%s", i ? ", " : "", n->item[i]);
    if (w < 0 || (size_t)w >= size - at) return;
    at += (size_t)w;
  }
  if (n->count > most) {
    snprintf(out + at, size - at, " and %d more", n->count - most);
  }
}

static int compareStrings(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void namesSort(Names *n) {
  if (n->count > 1) qsort(n->item, (size_t)n->count, sizeof(char *),
                          compareStrings);
}

/* ------------------------------------------------------------------ */
/* The provider: what the 3D skin asked for and was told              */
/* ------------------------------------------------------------------ */

typedef struct Told {
  char *name;
  bool  asked;      /* fetched, whether or not it was there */
  bool  given;      /* handed over */
  bool  over;       /* there, but over the size limit, so not handed over */
  bool  noted;      /* note: used or refused */
  bool  used;
  char *reason;     /* why refused */
  char *unused;     /* why its texture is not drawn */
  char *remarks;    /* how it was changed as it was read */
  bool  imaged;     /* image: used or refused */
  bool  imageUsed;
  char *imageWhy;
} Told;

typedef struct Provider {
  SkinSource *src;
  Told       *told;
  int         count, cap;
} Provider;

static Told *toldOf(Provider *p, const char *name, bool add) {
  int i;
  for (i = 0; i < p->count; i++) {
    if (strcmp(p->told[i].name, name) == 0) return &p->told[i];
  }
  if (!add) return NULL;
  if (p->count == p->cap) {
    int cap = p->cap ? p->cap * 2 : 128;
    Told *grown = (Told *)realloc(p->told, (size_t)cap * sizeof *grown);
    if (grown == NULL) return NULL;
    p->told = grown;
    p->cap = cap;
  }
  memset(&p->told[p->count], 0, sizeof(Told));
  p->told[p->count].name = dupString(name);
  return &p->told[p->count++];
}

static void appendText(char **to, const char *text) {
  size_t a = *to ? strlen(*to) : 0, b = strlen(text);
  char *grown = (char *)realloc(*to, a + b + 3);
  if (grown == NULL) return;
  if (a > 0) {
    memcpy(grown + a, "; ", 2);
    a += 2;
  }
  memcpy(grown + a, text, b + 1);
  *to = grown;
}

/* As scene3d_skin_host.c's hostFetch, the file named or nothing, and a file
 * over the reader's limit refused before it is copied. */
static bool providerFetch(void *ctx, const char *name, uint8_t **data,
                          size_t *size) {
  Provider *p = (Provider *)ctx;
  Told *t = toldOf(p, name, true);
  void *buf = NULL;
  size_t len = 0;
  if (t) t->asked = true;
  if (!skinSourceRead(p->src, name, &buf, &len)) return false;
  if (len > SCENE3D_GLTF_READ_FILE_MAX) {
    if (t) t->over = true;
    SDL_free(buf);
    return false;
  }
  *data = (uint8_t *)malloc(len > 0 ? len : 1);
  if (*data == NULL) {
    SDL_free(buf);
    return false;
  }
  memcpy(*data, buf, len);
  *size = len;
  SDL_free(buf);
  if (t) t->given = true;
  return true;
}

static void providerNote(void *ctx, const char *name, const char *reason) {
  Told *t = toldOf((Provider *)ctx, name, true);
  if (t == NULL || t->noted) return;
  t->noted = true;
  t->used = reason == NULL;
  if (reason) t->reason = dupString(reason);
}

static void providerUnused(void *ctx, const char *name, const char *reason) {
  Told *t = toldOf((Provider *)ctx, name, true);
  if (t) appendText(&t->unused, reason ? reason : "");
}

static void providerRemark(void *ctx, const char *name, const char *what) {
  Told *t = toldOf((Provider *)ctx, name, true);
  if (t == NULL || what == NULL) return;
  /* Said once each, though the images are read more than once. */
  if (t->remarks && strstr(t->remarks, what) != NULL) return;
  appendText(&t->remarks, what);
}

static void providerImage(void *ctx, const char *name, const char *reason) {
  Told *t = toldOf((Provider *)ctx, name, true);
  if (t == NULL) return;
  t->imaged = true;
  t->imageUsed = reason == NULL;
  free(t->imageWhy);
  t->imageWhy = reason ? dupString(reason) : NULL;
}

static void providerFree(Provider *p) {
  int i;
  for (i = 0; i < p->count; i++) {
    free(p->told[i].name);
    free(p->told[i].reason);
    free(p->told[i].unused);
    free(p->told[i].remarks);
    free(p->told[i].imageWhy);
  }
  free(p->told);
  memset(p, 0, sizeof *p);
}

/* ------------------------------------------------------------------ */
/* What a model file is made of                                        */
/* ------------------------------------------------------------------ */

typedef struct ModelFacts {
  bool     reads;
  char     why[256];
  uint32_t tris, verts;
  uint32_t parts;   /* a bit for each material, TEAM_PART for team parts */
  int      imageW, imageH;
  bool     normalMap, finishMap;
  float    lo[3], hi[3];
} ModelFacts;

static int vertexMaterial(const Scene3dVertex *v) {
  float m;
  if (SCENE3D_VERTEX_NAMED(v)) {
    m = SCENE3D_VERTEX_MATERIAL(v->tag[0]);
  } else {
    m = sqrtf(v->normal[0] * v->normal[0] + v->normal[1] * v->normal[1] +
              v->normal[2] * v->normal[2]);
  }
  return (int)lroundf(m);
}

static void meshFacts(const Scene3dMesh *m, ModelFacts *f) {
  uint32_t i;
  f->tris = m->indexCount / 3;
  f->verts = m->vertCount;
  for (i = 0; i < 3; i++) {
    f->lo[i] = m->vertCount ? 1e9f : 0.0f;
    f->hi[i] = m->vertCount ? -1e9f : 0.0f;
  }
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    int mat = vertexMaterial(v), k;
    if (mat >= 0 && mat < 31) f->parts |= 1u << mat;
    for (k = 0; k < 3; k++) {
      if (v->pos[k] < f->lo[k]) f->lo[k] = v->pos[k];
      if (v->pos[k] > f->hi[k]) f->hi[k] = v->pos[k];
    }
  }
}

/* Whether two readings of one model in different team colours differ in
 * colour anywhere: the model has parts in the team colour. */
static bool meshesDiffer(const Scene3dMesh *a, const Scene3dMesh *b) {
  uint32_t i;
  if (a->vertCount != b->vertCount) return true;
  for (i = 0; i < a->vertCount; i++) {
    if (memcmp(a->verts[i].rgba, b->verts[i].rgba, 3) != 0) return true;
  }
  return false;
}

/* A skin's model file, read as the game reads it but for its pixels. */
static void fileFacts(SkinSource *src, const char *name, ModelFacts *f) {
  void *buf;
  size_t len;
  Scene3dMesh a, b;
  Scene3dGltfImage image;
  Scene3dGltfMaps maps;
  const char *why = NULL;
  memset(f, 0, sizeof *f);
  if (!readFile(src, name, &buf, &len)) {
    snprintf(f->why, sizeof f->why, "the file cannot be read");
    return;
  }
  if (len > SCENE3D_GLTF_READ_FILE_MAX) {
    snprintf(f->why, sizeof f->why,
             "the file is %.1f MB, over the %u MB limit",
             (double)len / (1024.0 * 1024.0),
             SCENE3D_GLTF_READ_FILE_MAX / (1024u * 1024u));
    SDL_free(buf);
    return;
  }
  scene3dMeshInit(&a);
  scene3dMeshInit(&b);
  memset(&image, 0, sizeof image);
  memset(&maps, 0, sizeof maps);
  if (scene3dGltfReadMaps(&a, &image, &maps, false, (const uint8_t *)buf, len,
                          kTeamA, &why)) {
    f->reads = true;
    meshFacts(&a, f);
    f->imageW = image.width;
    f->imageH = image.height;
    f->normalMap = maps.normal.width > 0;
    f->finishMap = maps.finish.width > 0;
    if (scene3dGltfRead(&b, (const uint8_t *)buf, len, kTeamB, NULL) &&
        meshesDiffer(&a, &b)) {
      f->parts |= 1u << TEAM_PART;
    }
  } else {
    snprintf(f->why, sizeof f->why, "%s", why ? why : "it does not read");
  }
  scene3dGltfImageFree(&image);
  scene3dGltfMapsFree(&maps);
  scene3dMeshFree(&a);
  scene3dMeshFree(&b);
  SDL_free(buf);
}

/* The built-in model a file stands in for, made as the game makes it. */
static bool builtInFacts(int what, int param, ModelFacts *f) {
  Scene3dMesh a, b;
  bool ok;
  memset(f, 0, sizeof *f);
  scene3dMeshInit(&a);
  scene3dMeshInit(&b);
  ok = scene3dGltfModelBuild(&a, what, param, kTeamA) &&
       scene3dGltfModelBuild(&b, what, param, kTeamB);
  if (ok) {
    f->reads = true;
    meshFacts(&a, f);
    if (meshesDiffer(&a, &b)) f->parts |= 1u << TEAM_PART;
  }
  scene3dMeshFree(&a);
  scene3dMeshFree(&b);
  return ok;
}

static void partsText(char *out, size_t size, uint32_t parts) {
  int m;
  size_t at = 0;
  out[0] = '\0';
  if (parts & (1u << TEAM_PART)) {
    at += (size_t)snprintf(out, size, "team");
  }
  for (m = 0; m < MATERIAL_WORDS && at < size; m++) {
    if (parts & (1u << m)) {
      at += (size_t)snprintf(out + at, size - at, "%s%s", at ? ", " : "",
                             kMaterialWords[m]);
    }
  }
  if (out[0] == '\0') snprintf(out, size, "none");
}

static void factsText(char *out, size_t size, const ModelFacts *f,
                      const ModelFacts *builtIn) {
  char parts[256];
  char image[96] = "";
  size_t at;
  partsText(parts, sizeof parts, f->parts);
  if (f->imageW > 0) {
    snprintf(image, sizeof image, "; image %dx%d%s%s", f->imageW, f->imageH,
             f->normalMap ? ", normal map" : "",
             f->finishMap ? ", finish map" : "");
  }
  at = (size_t)snprintf(out, size, "%u triangles; parts: %s%s; %.2f x %.2f x "
                        "%.2f squares",
                        f->tris, parts, image, f->hi[0] - f->lo[0],
                        f->hi[1] - f->lo[1], f->hi[2] - f->lo[2]);
  if (builtIn && builtIn->reads && at < size) {
    snprintf(out + at, size - at, " (built-in %.2f x %.2f x %.2f)",
             builtIn->hi[0] - builtIn->lo[0], builtIn->hi[1] - builtIn->lo[1],
             builtIn->hi[2] - builtIn->lo[2]);
  }
}

/* ------------------------------------------------------------------ */
/* skin.ini                                                            */
/* ------------------------------------------------------------------ */

enum {
  SEC_OTHER = 0,
  SEC_SKIN,
  SEC_MAP,
  SEC_WINDOW,
  SEC_S3D,
  SEC_S3D_PALETTE,
  SEC_S3D_BUILDINGS,
  SEC_S3D_COVER,
  SECTIONS
};
static const char *const kSectionNames[SECTIONS] = {
    "", "Skin", "MapPalette", "WindowPalette", "Scene3d", "Scene3dPalette", "Scene3dBuildings",
    "Scene3dCover"};

/* The game's parser on text: what it makes of it. */
static void parseText(const char *text, SkinInfo *out) {
  size_t n = strlen(text);
  char *copy = (char *)malloc(n + 1);
  if (copy == NULL) {
    skinSourceParseIniText(NULL, out);
    return;
  }
  memcpy(copy, text, n + 1);
  skinSourceParseIniText(copy, out);
  free(copy);
}

/* Which section the game reads the lines under header as, asked of the
 * game's parser with a key only that section has. */
static int sectionOf(const char *header) {
  static const char *const trial[SECTIONS] = {
      NULL, "Name=trial", "MarkerSelf=#010203", "Panels=#010203",
      "Look=Miniature", NULL,
      "LotSizeMin=3", "GrassDensity=2"};
  char text[512];
  int s;
  for (s = SEC_SKIN; s < SECTIONS; s++) {
    SkinInfo info;
    char line[128];
    if (s == SEC_S3D_PALETTE) {
      snprintf(line, sizeof line, "%s=#010203", skinScene3dPaletteKeyName(0));
    } else {
      snprintf(line, sizeof line, "%s", trial[s]);
    }
    snprintf(text, sizeof text, "%s\n%s\n", header, line);
    parseText(text, &info);
    switch (s) {
      case SEC_SKIN:
        if (info.name[0] != '\0') return s;
        break;
      case SEC_MAP: {
        SkinInfo clear;
        parseText("", &clear);
        if (memcmp(&clear.mapPalette, &info.mapPalette,
                   sizeof info.mapPalette) != 0) {
          return s;
        }
        break;
      }
      case SEC_WINDOW: {
        SkinInfo clear;
        parseText("", &clear);
        if (memcmp(&clear.windowPalette, &info.windowPalette,
                   sizeof info.windowPalette) != 0) {
          return s;
        }
        break;
      }
      case SEC_S3D:
        if (skinScene3dCount(&info.scene3d) > 0) return s;
        break;
      case SEC_S3D_PALETTE:
        if (skinScene3dPaletteCount(&info.scene3dPalette) > 0) return s;
        break;
      case SEC_S3D_BUILDINGS:
        if (skinScene3dBuildingsCount(&info.scene3dBuildings) > 0) return s;
        break;
      case SEC_S3D_COVER:
        if (skinScene3dCoverCount(&info.scene3dCover) > 0) return s;
        break;
      default:
        break;
    }
  }
  return SEC_OTHER;
}

/* Every key name a section knows, for suggestions: owned by the caller as a
 * Names list. */
static void sectionKeys(int section, Names *out) {
  int i, k;
  switch (section) {
    case SEC_SKIN:
      for (i = 0; i < SKIN_KEYS; i++) namesAdd(out, kSkinKeys[i]);
      break;
    case SEC_MAP:
      for (i = 0; skinMapPaletteKeyName(i) != NULL; i++) {
        namesAdd(out, skinMapPaletteKeyName(i));
      }
      break;
    case SEC_WINDOW:
      for (i = 0; skinWindowPaletteKeyName(i) != NULL; i++) {
        namesAdd(out, skinWindowPaletteKeyName(i));
      }
      break;
    case SEC_S3D:
      for (i = 0; skinScene3dKeyName(i) != NULL; i++) {
        namesAdd(out, skinScene3dKeyName(i));
      }
      break;
    case SEC_S3D_PALETTE:
      for (i = 0; skinScene3dPaletteKeyName(i) != NULL; i++) {
        namesAdd(out, skinScene3dPaletteKeyName(i));
      }
      break;
    case SEC_S3D_BUILDINGS:
      for (i = 0; skinScene3dBuildingsKeyName(i) != NULL; i++) {
        namesAdd(out, skinScene3dBuildingsKeyName(i));
      }
      break;
    case SEC_S3D_COVER:
      for (k = 0; skinScene3dCoverWord(k) != NULL; k++) {
        for (i = 0; i < 4; i++) {
          char key[64];
          snprintf(key, sizeof key, "%s%s", skinScene3dCoverWord(k),
                   kCoverParts[i]);
          namesAdd(out, key);
        }
      }
      break;
    default:
      break;
  }
}

/* The first four-byte word two structs differ in, -1 for none. */
static int changedWord(const void *a, const void *b, size_t size) {
  const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;
  size_t i;
  for (i = 0; i < size / 4; i++) {
    if (x[i] != y[i]) return (int)i;
  }
  return -1;
}

/* A number as skin.ini's numbers read: all of the value, nothing after. */
static bool plainNumber(const char *v, double *out) {
  char *end = NULL;
  double d;
  if (v[0] == '\0') return false;
  d = strtod(v, &end);
  if (end == v) return false;
  while (*end == ' ' || *end == '\t') end++;
  if (*end != '\0') return false;
  *out = d;
  return true;
}

/* One [Scene3d], [Scene3dBuildings] or [Scene3dCover] key, applied to an
 * empty struct by the game's own function for that section
 * (skinScene3dApplyKey, skinScene3dBuildingsApplyKey or
 * skinScene3dCoverApplyKey): whether the key is known, whether the value
 * read, and where it was changed on the way in. */
typedef bool (*ApplyFn)(void *out, const char *key, const char *value);

static bool applyS3d(void *o, const char *k, const char *v) {
  return skinScene3dApplyKey((SkinScene3d *)o, k, v);
}
static bool applyBuildings(void *o, const char *k, const char *v) {
  return skinScene3dBuildingsApplyKey((SkinScene3dBuildings *)o, k, v);
}
static bool applyCover(void *o, const char *k, const char *v) {
  return skinScene3dCoverApplyKey((SkinScene3dCover *)o, k, v);
}

typedef struct KeyVerdict {
  bool  known;
  bool  reads;
  bool  number;   /* the key takes a number */
  bool  colour;   /* the key takes a colour */
  bool  changed;  /* the number read is not the one written */
  float stored, lo, hi;
} KeyVerdict;

static void judgeKey(ApplyFn apply, const void *empty, size_t size,
                     const char *key, const char *value, KeyVerdict *v) {
  unsigned char a[4096], b[4096];
  int at;
  memset(v, 0, sizeof *v);
  if (size > sizeof a) return;
  memcpy(a, empty, size);
  v->known = apply(a, key, value);
  if (!v->known) return;
  at = changedWord(empty, a, size);
  v->reads = at >= 0;
  /* What the key takes, by what it reads. */
  memcpy(b, empty, size);
  apply(b, key, "0");
  v->number = changedWord(empty, b, size) >= 0;
  memcpy(b, empty, size);
  apply(b, key, "#000000");
  v->colour = !v->number && changedWord(empty, b, size) >= 0;
  if (v->reads && v->number) {
    double want;
    float lo, hi;
    memcpy(&v->stored, a + at * 4, 4);
    memcpy(b, empty, size);
    apply(b, key, "-1e29");
    memcpy(&lo, b + at * 4, 4);
    memcpy(b, empty, size);
    apply(b, key, "1e29");
    memcpy(&hi, b + at * 4, 4);
    v->lo = lo;
    v->hi = hi;
    if (plainNumber(value, &want) &&
        fabs(want - (double)v->stored) > 1e-4 * (fabs(want) > 1 ? fabs(want)
                                                                 : 1.0)) {
      v->changed = true;
    }
  }
}

static const char *otherSectionOf(const char *key, int notThis) {
  int s;
  for (s = SEC_SKIN; s < SECTIONS; s++) {
    Names keys = {0};
    bool hit;
    int i;
    if (s == notThis) continue;
    sectionKeys(s, &keys);
    hit = false;
    for (i = 0; i < keys.count && !hit; i++) {
      hit = SDL_strcasecmp(keys.item[i], key) == 0;
    }
    namesFree(&keys);
    if (hit) return kSectionNames[s];
  }
  return NULL;
}

static void unknownKey(SkinCheckReport *r, int section, const char *key,
                       int lineNo) {
  char name[160];
  Names keys = {0};
  const char *closest;
  const char *other = otherSectionOf(key, section);
  snprintf(name, sizeof name, "[%s] %s", kSectionNames[section], key);
  sectionKeys(section, &keys);
  closest = nearestName(key, (const char *const *)keys.item, keys.count);
  if (other != NULL) {
    addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
            "line %d: %s is a [%s] key, not a [%s] one; the game ignores it "
            "here",
            lineNo, key, other, kSectionNames[section]);
  } else if (closest != NULL) {
    addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
            "line %d: not a key the game knows (did you mean %s?); the line "
            "is ignored",
            lineNo, closest);
  } else {
    addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
            "line %d: not a key the game knows in [%s]; the line is ignored",
            lineNo, kSectionNames[section]);
  }
  namesFree(&keys);
}

/* Whether the game's parser takes key in [Skin] with any of a few values. */
static bool skinKeyKnown(const char *key, const char *value) {
  static const char *const tries[] = {"trial", "1", "nearest", "12345"};
  SkinInfo clear, info;
  char text[1024];
  int i;
  parseText("", &clear);
  for (i = -1; i < 4; i++) {
    snprintf(text, sizeof text, "[Skin]\n%s=%s\n", key,
             i < 0 ? value : tries[i]);
    parseText(text, &info);
    if (memcmp(&clear, &info, sizeof info) != 0) return true;
  }
  return false;
}

static void checkSkinKey(SkinCheckReport *r, const char *key,
                         const char *value, int lineNo) {
  char name[160];
  snprintf(name, sizeof name, "[Skin] %s", key);
  if (!skinKeyKnown(key, value)) {
    unknownKey(r, SEC_SKIN, key, lineNo);
    return;
  }
  if (SDL_strcasecmp(key, "MaxPixelDensity") == 0) {
    double d;
    if (!plainNumber(value, &d) || d != floor(d)) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
              "line %d: '%s' is not a whole number; the game reads it as %d",
              lineNo, value, SDL_atoi(value));
    } else if (d < 0 || d > SKIN_DENSITY_MAX) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
              "line %d: %s is outside 0 (no limit) to %d, the finest the game "
              "draws",
              lineNo, value, SKIN_DENSITY_MAX);
    } else {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_SUPPLIED, 1,
              "%s: SVG art is drawn at most %sx", value,
              d == 0 ? "any " : value);
    }
  } else if (SDL_strcasecmp(key, "InGameRotate") == 0) {
    if (strcmp(value, "0") != 0 && strcmp(value, "1") != 0) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
              "line %d: '%s' is not 0 or 1; the game reads it as %s", lineNo,
              value, SDL_atoi(value) ? "1 (on)" : "0 (off)");
    } else {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_SUPPLIED, 1,
              "%s: %s", value,
              value[0] == '1'
                  ? "the north-facing tank sprites are turned into the other "
                    "fifteen facings"
                  : "every facing is drawn as given");
    }
  } else if (SDL_strcasecmp(key, "RecommendedFilter") == 0) {
    SkinInfo info;
    char text[512];
    snprintf(text, sizeof text, "[Skin]\nRecommendedFilter=%s\n", value);
    parseText(text, &info);
    if (info.recommendedFilter == SKIN_FILTER_NONE && value[0] != '\0') {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
              "line %d: '%s' is not a filter the game knows (nearest, linear "
              "or pixelart); no filter is recommended",
              lineNo, value);
    } else {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_SUPPLIED, 1, "%s",
              value[0] ? value : "(none)");
    }
  } else if (SDL_strcasecmp(key, "WorkshopId") == 0 ||
             SDL_strcasecmp(key, "WorkshopAuthor") == 0) {
    const char *c = value;
    bool digits = value[0] != '\0';
    for (; *c; c++) digits = digits && *c >= '0' && *c <= '9';
    addLine(r, SKIN_CHECK_AREA_INI, name,
            digits || value[0] == '\0' ? SKIN_CHECK_NOTE : SKIN_CHECK_WARNING,
            1, "%s%s", value[0] ? value : "(empty)",
            digits || value[0] == '\0'
                ? ": written by the game when the skin is published"
                : ": not a number; the game reads the digits at its start");
  } else {
    /* Name, Author, Notes: text, cut at what the game keeps. */
    size_t keep = SDL_strcasecmp(key, "Notes") == 0 ? SKIN_NOTES_MAX
                                                    : SKIN_NAME_MAX;
    if (strlen(value) >= keep) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
              "line %d: %u characters; the game keeps the first %u", lineNo,
              (unsigned)strlen(value), (unsigned)(keep - 1));
    } else {
      char shown[72];
      snprintf(shown, sizeof shown, "%.71s", value);
      if (strlen(value) >= sizeof shown) {
        memcpy(shown + sizeof shown - 4, "...", 4);
      }
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_SUPPLIED, 1, "%s",
              shown);
    }
  }
}

/* The keys read in each section, for its summary line. */
typedef struct SectionTally {
  bool  seen;
  int   lineNo;
  Names read;
  Names keys;     /* lower case, for repeats */
  int   keyLine[512];
} SectionTally;

static void checkKeyValue(SkinCheckReport *r, int section, const char *key,
                          const char *value, int lineNo, SectionTally *t) {
  char name[160];
  snprintf(name, sizeof name, "[%s] %s", kSectionNames[section], key);

  /* The same key twice: the game reads both, so the later wins. */
  {
    char lower[128];
    size_t i;
    for (i = 0; i + 1 < sizeof lower && key[i]; i++) {
      lower[i] = (char)lowerChar((unsigned char)key[i]);
    }
    lower[i] = '\0';
    if (namesHas(&t->keys, lower)) {
      int k, first = 0;
      for (k = 0; k < t->keys.count; k++) {
        if (strcmp(t->keys.item[k], lower) == 0 && k < 512) {
          first = t->keyLine[k];
        }
      }
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
              "set on line %d and again on line %d; the game takes line %d's "
              "value",
              first, lineNo, lineNo);
    } else if (t->keys.count < 512) {
      t->keyLine[t->keys.count] = lineNo;
      namesAdd(&t->keys, lower);
    }
  }

  if (section == SEC_SKIN) {
    checkSkinKey(r, key, value, lineNo);
    return;
  }
  if (section == SEC_MAP || section == SEC_WINDOW) {
    SkinInfo clear, info;
    char text[512];
    bool known = false;
    bool same;
    int i;
    const char *(*keyName)(int) = section == SEC_MAP
                                      ? skinMapPaletteKeyName
                                      : skinWindowPaletteKeyName;
    for (i = 0; keyName(i) != NULL && !known; i++) {
      known = SDL_strcasecmp(keyName(i), key) == 0;
    }
    if (!known) {
      unknownKey(r, section, key, lineNo);
      return;
    }
    parseText("", &clear);
    snprintf(text, sizeof text, "[%s]\n%s=%s\n", kSectionNames[section], key,
             value);
    parseText(text, &info);
    same = section == SEC_MAP
               ? memcmp(&clear.mapPalette, &info.mapPalette,
                        sizeof clear.mapPalette) == 0
               : memcmp(&clear.windowPalette, &info.windowPalette,
                        sizeof clear.windowPalette) == 0;
    if (same) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
              "line %d: '%s' is not a colour (#rrggbb); the built-in colour "
              "is kept",
              lineNo, value);
    } else {
      namesAdd(&t->read, key);
    }
    return;
  }
  if (section == SEC_S3D_PALETTE) {
    SkinScene3dPalette empty, got;
    skinScene3dPaletteClear(&empty);
    got = empty;
    if (!skinScene3dPaletteApplyKey(&got, key, value)) {
      unknownKey(r, section, key, lineNo);
      return;
    }
    if (skinScene3dPaletteCount(&got) == 0) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
              "line %d: '%s' does not read (a colour is #rrggbb; LightKey and "
              "LightFill take three numbers); the built-in is kept",
              lineNo, value);
    } else {
      namesAdd(&t->read, key);
    }
    return;
  }
  {
    KeyVerdict v;
    union {
      SkinScene3d          s;
      SkinScene3dBuildings b;
      SkinScene3dCover     c;
    } empty;
    ApplyFn apply;
    size_t size;
    const char *const *words = NULL;
    memset(&empty, 0, sizeof empty);
    if (section == SEC_S3D) {
      int i;
      skinScene3dClear(&empty.s);
      apply = applyS3d;
      size = sizeof empty.s;
      for (i = 0; skinScene3dKeyName(i) != NULL; i++) {
        if (SDL_strcasecmp(skinScene3dKeyName(i), key) == 0) {
          words = skinScene3dKeyWords(i);
        }
      }
    } else if (section == SEC_S3D_BUILDINGS) {
      skinScene3dBuildingsClear(&empty.b);
      apply = applyBuildings;
      size = sizeof empty.b;
    } else {
      skinScene3dCoverClear(&empty.c);
      apply = applyCover;
      size = sizeof empty.c;
    }
    judgeKey(apply, &empty, size, key, value, &v);
    if (!v.known) {
      unknownKey(r, section, key, lineNo);
      return;
    }
    if (!v.reads) {
      char want[512];
      if (words != NULL) {
        size_t at = (size_t)snprintf(want, sizeof want, "one of ");
        int w;
        for (w = 0; words[w] != NULL && at < sizeof want; w++) {
          at += (size_t)snprintf(want + at, sizeof want - at, "%s%s",
                                 w ? ", " : "", words[w]);
        }
      } else if (v.number) {
        snprintf(want, sizeof want, "a number");
      } else if (v.colour) {
        snprintf(want, sizeof want, "a colour, #rrggbb");
      } else if (section == SEC_S3D_COVER && endsWith(key, "Grounds")) {
        size_t at = (size_t)snprintf(want, sizeof want, "None, or grounds of ");
        int g;
        for (g = 0; skinScene3dCoverGroundWord(g) != NULL && at < sizeof want;
             g++) {
          at += (size_t)snprintf(want + at, sizeof want - at, "%s%s",
                                 g ? ", " : "", skinScene3dCoverGroundWord(g));
        }
      } else {
        snprintf(want, sizeof want, "a value the game reads");
      }
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
              "line %d: '%s' is not %s; the entry keeps the built-in", lineNo,
              value, want);
      return;
    }
    namesAdd(&t->read, key);
    if (v.changed) {
      if (v.stored <= v.lo || v.stored >= v.hi) {
        addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
                "line %d: %s is outside %g to %g; the game holds it to %g",
                lineNo, value, (double)v.lo, (double)v.hi, (double)v.stored);
      } else {
        addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_WARNING, 1,
                "line %d: %s is read as %g, a whole number", lineNo, value,
                (double)v.stored);
      }
    }
  }
}

static void checkIni(SkinCheckReport *r, SkinSource *src, SkinInfo *info) {
  void *buf;
  size_t len;
  char *text, *p;
  int lineNo = 0, section = -1, s;
  SectionTally tally[SECTIONS];
  memset(tally, 0, sizeof tally);
  skinSourceReadIni(src, info);
  if (!readFile(src, "skin.ini", &buf, &len)) {
    addLine(r, SKIN_CHECK_AREA_INI, "skin.ini", SKIN_CHECK_MISSING, 1,
            "no skin.ini: the skin is listed under its folder or file name, "
            "and every setting is the built-in one");
    return;
  }
  text = (char *)buf;
  p = text;
  while (p != NULL && *p != '\0') {
    char *line = p, *nl = strchr(p, '\n'), *eq, *k, *kend, *v, *vend;
    size_t n;
    lineNo++;
    if (nl) {
      *nl = '\0';
      p = nl + 1;
    } else {
      p = NULL;
    }
    /* Trimmed as the game trims a line. */
    n = strlen(line);
    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == ' ' ||
                     line[n - 1] == '\t')) {
      line[--n] = '\0';
    }
    while (*line == ' ' || *line == '\t') line++;
    if (line[0] == '\0' || line[0] == ';' || line[0] == '#') continue;
    if (line[0] == '[') {
      section = sectionOf(line);
      if (section == SEC_OTHER) {
        /* Close to one of the game's own: likely meant to be it. */
        char inner[128];
        const char *names[SECTIONS];
        const char *closest;
        size_t m;
        snprintf(inner, sizeof inner, "%s", line + 1);
        m = strlen(inner);
        if (m > 0 && inner[m - 1] == ']') inner[m - 1] = '\0';
        for (s = 0; s < SECTIONS; s++) names[s] = s ? kSectionNames[s] : NULL;
        closest = nearestName(inner, names, SECTIONS);
        if (closest == NULL) {
          /* "Scene3D Palette" and the like: the same without spaces. */
          char squeezed[128];
          size_t a = 0, b;
          for (b = 0; inner[b] && a + 1 < sizeof squeezed; b++) {
            if (inner[b] != ' ' && inner[b] != '_') squeezed[a++] = inner[b];
          }
          squeezed[a] = '\0';
          closest = nearestName(squeezed, names, SECTIONS);
        }
        if (closest != NULL) {
          addLine(r, SKIN_CHECK_AREA_INI, line, SKIN_CHECK_PROBLEM, 1,
                  "line %d: not a section the game reads (did you mean [%s]?); "
                  "every key under it is ignored",
                  lineNo, closest);
        } else {
          addLine(r, SKIN_CHECK_AREA_INI, line, SKIN_CHECK_NOTE, 1,
                  "line %d: not one of the game's sections; it is skipped "
                  "whole, as a section for something else may be",
                  lineNo);
        }
      } else if (!tally[section].seen) {
        tally[section].seen = true;
        tally[section].lineNo = lineNo;
      }
      continue;
    }
    if (section < 0) {
      addLine(r, SKIN_CHECK_AREA_INI, "(before any section)",
              SKIN_CHECK_PROBLEM, 1,
              "line %d: '%s' comes before any [section]; the game ignores it",
              lineNo, line);
      continue;
    }
    if (section == SEC_OTHER) continue;
    eq = strchr(line, '=');
    if (eq == NULL) {
      char name[160];
      snprintf(name, sizeof name, "[%s] %s", kSectionNames[section], line);
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_PROBLEM, 1,
              "line %d: not a key=value line; the game ignores it", lineNo);
      continue;
    }
    *eq = '\0';
    k = line;
    kend = eq - 1;
    while (kend > k && (*kend == ' ' || *kend == '\t')) *kend-- = '\0';
    v = eq + 1;
    while (*v == ' ' || *v == '\t') v++;
    vend = v + strlen(v);
    while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t')) *--vend = '\0';
    checkKeyValue(r, section, k, v, lineNo, &tally[section]);
  }
  SDL_free(buf);

  for (s = SEC_MAP; s < SECTIONS; s++) {
    char name[64], list[1024];
    snprintf(name, sizeof name, "[%s]", kSectionNames[s]);
    if (tally[s].read.count > 0) {
      joinNames(list, sizeof list, &tally[s].read, 12);
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_SUPPLIED,
              tally[s].read.count, "%d key%s read: %s", tally[s].read.count,
              tally[s].read.count == 1 ? "" : "s", list);
    } else if (s == SEC_MAP) {
      addLine(r, SKIN_CHECK_AREA_INI, name, SKIN_CHECK_MISSING, 1,
              "%s: the 2D map's flat colours are the built-in ones",
              tally[s].seen ? "no key reads" : "none");
    }
    namesFree(&tally[s].read);
    namesFree(&tally[s].keys);
  }
  namesFree(&tally[SEC_SKIN].read);
  namesFree(&tally[SEC_SKIN].keys);
  if (info->name[0] == '\0') {
    addLine(r, SKIN_CHECK_AREA_INI, "[Skin] Name", SKIN_CHECK_MISSING, 1,
            "none: the skin is listed under its folder or file name");
  }
}

/* ------------------------------------------------------------------ */
/* 2D art                                                              */
/* ------------------------------------------------------------------ */

typedef struct TwoD {
  bool  any;            /* the skin draws any of its own 2D art */
  char  sheet[16];      /* the sheet sprites are cut from, "" for none */
  Names shadowed;       /* names the game finds but never reads */
} TwoD;

static bool isCraterPiece(const char *name) {
  return strncmp(name, "crater_", 7) == 0;
}

static void checkSheet(SkinCheckReport *r, SkinSource *src, TwoD *d) {
  static const char *const names[] = {"tiles.bmp", "skin.bmp", "skin32.bmp"};
  int i;
  for (i = 0; i < 3; i++) {
    int w = 0, h = 0, n;
    if (!skinSourceExists(src, names[i])) continue;
    if (d->sheet[0] != '\0') {
      namesAdd(&d->shadowed, names[i]);
      addLine(r, SKIN_CHECK_AREA_2D, names[i], SKIN_CHECK_WARNING, 1,
              "never read: %s comes first", d->sheet);
      continue;
    }
    if (!bmpSize(src, names[i], &w, &h)) {
      addLine(r, SKIN_CHECK_AREA_2D, names[i], SKIN_CHECK_PROBLEM, 1,
              "not a BMP the game can read; the game tries the next sheet "
              "name, then its own art");
      continue;
    }
    snprintf(d->sheet, sizeof d->sheet, "%s", names[i]);
    n = w / TILE_FILE_X;
    if (n >= 1 && n <= SKIN_DENSITY_MAX && w == TILE_FILE_X * n &&
        h == TILE_FILE_Y * n) {
      addLine(r, SKIN_CHECK_AREA_2D, names[i], SKIN_CHECK_SUPPLIED, 1,
              "the whole sheet, %dx%d, read as %dx: every sprite the skin "
              "has no file for is cut from it",
              w, h, n);
    } else {
      addLine(r, SKIN_CHECK_AREA_2D, names[i], SKIN_CHECK_PROBLEM, 1,
              "%dx%d is not a whole multiple of %dx%d (1x) on both sides; the "
              "game uses it as 1x, so the sprites cut from it come from the "
              "wrong places",
              w, h, TILE_FILE_X, TILE_FILE_Y);
    }
  }
}

static void checkTwoD(SkinCheckReport *r, SkinSource *src, TwoD *d) {
  TileLoaderOrigin origin;
  SDL_Surface *sheet;
  Names missing = {0}, craterMissing = {0}, craterGiven = {0};
  int fromSvg = 0, fromPng = 0, fromSheet = 0, turned = 0, total = 0;
  int density[SKIN_DENSITY_MAX + 1];
  int i, n;
  char list[4096];
  int craterIdx = -1;
  bool craterFromSkin = false;

  memset(density, 0, sizeof density);
  checkSheet(r, src, d);
  /* The game's own sheet builder says which slots came from the skin. */
  sheet = tileLoaderBuildSheetForWithOrigin(src, TILE_SIZE_X, 0, &origin);
  if (sheet) SDL_DestroySurface(sheet);

  r->sprites = (SkinCheckSprite *)calloc(TILE_MAP_COUNT + 1,
                                         sizeof(SkinCheckSprite));
  for (i = 0; gTileMap[i].name != NULL; i++) {
    const TileMapEntry *e = &gTileMap[i];
    char svg[160], png[160];
    bool svgThere, pngThere, svgOk = false, pngOk = false, fromSkin;
    int pw = 0, ph = 0;
    const char *from;
    SkinCheckSprite *sp = r->sprites ? &r->sprites[r->spriteCount++] : NULL;

    snprintf(svg, sizeof svg, "%s.svg", e->name);
    snprintf(png, sizeof png, "%s.png", e->name);
    svgThere = skinSourceExists(src, svg);
    pngThere = skinSourceExists(src, png);
    if (svgThere) svgOk = svgReads(src, svg);
    if (pngThere) pngOk = imageSize(src, png, &pw, &ph);
    fromSkin = i < SKIN_DENSITY_MAX_SPRITES && origin.fromSkin[i];

    if (!fromSkin) {
      from = "built-in";
    } else if (svgOk) {
      from = "svg";
    } else if (pngOk) {
      from = "png";
    } else if (d->sheet[0] != '\0' && !isCraterPiece(e->name)) {
      from = "sheet";
    } else {
      from = "turned";
    }
    if (sp) {
      sp->name = e->name;
      sp->width = e->width;
      sp->height = e->height;
      snprintf(sp->from, sizeof sp->from, "%s", from);
    }

    if (svgThere && !svgOk) {
      addLine(r, SKIN_CHECK_AREA_2D, svg, SKIN_CHECK_PROBLEM, 1,
              "does not read as an SVG; %s is drawn",
              pngOk ? "the .png" : "the built-in art");
    }
    if (pngThere && !pngOk) {
      addLine(r, SKIN_CHECK_AREA_2D, png, SKIN_CHECK_PROBLEM, 1,
              "does not read as a PNG; %s is drawn",
              svgOk ? "the .svg" : "the built-in art");
    } else if (pngThere && svgOk) {
      namesAdd(&d->shadowed, png);
      addLine(r, SKIN_CHECK_AREA_2D, png, SKIN_CHECK_WARNING, 1,
              "never read: %s comes first", svg);
    } else if (pngOk && (pw != e->width || ph != e->height)) {
      addLine(r, SKIN_CHECK_AREA_2D, png, SKIN_CHECK_WARNING, 1,
              "%dx%d, but the sprite is %dx%d: the game point-samples it to "
              "fit",
              pw, ph, e->width, e->height);
    }
    /* The sheet keeps this slot for 1.x sheets, but nothing draws from it. */
    if (strcmp(e->name, "gunsight") == 0 && (svgThere || pngThere)) {
      addLine(r, SKIN_CHECK_AREA_2D, svgThere ? svg : png, SKIN_CHECK_WARNING,
              1, "never drawn: the 2D gunsight comes from %s",
              SKIN_CROSSHAIR_FILE);
    }
    /* The sharper art, read only when the game draws above 1x. */
    for (n = 2; n <= SKIN_DENSITY_MAX; n++) {
      char at[160];
      int w = 0, h = 0;
      snprintf(at, sizeof at, "%s@%dx.png", e->name, n);
      if (!skinSourceExists(src, at)) continue;
      if (strcmp(e->name, "gunsight") == 0) {
        addLine(r, SKIN_CHECK_AREA_2D, at, SKIN_CHECK_WARNING, 1,
                "never drawn: the 2D gunsight comes from %s",
                SKIN_CROSSHAIR_FILE);
      }
      if (!imageSize(src, at, &w, &h)) {
        addLine(r, SKIN_CHECK_AREA_2D, at, SKIN_CHECK_PROBLEM, 1,
                "does not read as a PNG; the game falls to the next art in "
                "line");
        continue;
      }
      density[n]++;
      if (sp) sp->densities |= 1 << n;
      if (w != e->width * n || h != e->height * n) {
        addLine(r, SKIN_CHECK_AREA_2D, at, SKIN_CHECK_WARNING, 1,
                "%dx%d, but %dx of the sprite is %dx%d: the game "
                "point-samples it to fit",
                w, h, n, e->width * n, e->height * n);
      }
    }

    /* Two names for one place on the sheet: the later is drawn over the
       earlier, so the earlier is never seen. */
    {
      int j, later = -1;
      for (j = i + 1; gTileMap[j].name != NULL && later < 0; j++) {
        if (gTileMap[j].sheetX == e->sheetX &&
            gTileMap[j].sheetY == e->sheetY &&
            gTileMap[j].width == e->width &&
            gTileMap[j].height == e->height) {
          later = j;
        }
      }
      if (later >= 0) {
        bool laterFromSkin = later < SKIN_DENSITY_MAX_SPRITES &&
                             origin.fromSkin[later];
        if (fromSkin && strcmp(from, "sheet") != 0) {
          if (laterFromSkin) {
            addLine(r, SKIN_CHECK_AREA_2D, e->name, SKIN_CHECK_NOTE, 1,
                    "%s is drawn in the same place on the sheet after it, so "
                    "this file is never seen",
                    gTileMap[later].name);
          } else {
            addLine(r, SKIN_CHECK_AREA_2D, e->name, SKIN_CHECK_WARNING, 1,
                    "never seen: %s takes the same place on the sheet and is "
                    "drawn after it, as the built-in art; name the file %s",
                    gTileMap[later].name, gTileMap[later].name);
          }
        }
        continue;
      }
    }
    if (strcmp(e->name, "crater") == 0) {
      craterIdx = i;
      craterFromSkin = fromSkin;
      continue;
    }
    if (isCraterPiece(e->name)) {
      namesAdd(fromSkin ? &craterGiven : &craterMissing, e->name);
      continue;
    }
    total++;
    if (!fromSkin) {
      namesAdd(&missing, e->name);
    } else if (strcmp(from, "svg") == 0) {
      fromSvg++;
    } else if (strcmp(from, "png") == 0) {
      fromPng++;
    } else if (strcmp(from, "sheet") == 0) {
      fromSheet++;
    } else {
      turned++;
    }
  }

  {
    int given = fromSvg + fromPng + fromSheet + turned;
    d->any = given > 0 || craterFromSkin || craterGiven.count > 0;
    if (given > 0) {
      char how[256];
      size_t at = 0;
      how[0] = '\0';
      if (fromSvg) at += (size_t)snprintf(how + at, sizeof how - at,
                                          "%d from SVG", fromSvg);
      if (fromPng) at += (size_t)snprintf(how + at, sizeof how - at,
                                          "%s%d from PNG", at ? ", " : "",
                                          fromPng);
      if (fromSheet) at += (size_t)snprintf(how + at, sizeof how - at,
                                            "%s%d cut from %s",
                                            at ? ", " : "", fromSheet,
                                            d->sheet);
      if (turned) snprintf(how + at, sizeof how - at,
                           "%s%d turned from the skin's north-facing sprite "
                           "(InGameRotate)",
                           at ? ", " : "", turned);
      addLine(r, SKIN_CHECK_AREA_2D, "sprites", SKIN_CHECK_SUPPLIED, given,
              "%d of %d sprites are the skin's: %s", given, total, how);
    }
    if (missing.count > 0 && given > 0) {
      joinNames(list, sizeof list, &missing, 40);
      addLine(r, SKIN_CHECK_AREA_2D, "sprites", SKIN_CHECK_MISSING,
              missing.count, "%d sprites keep the built-in art: %s",
              missing.count, list);
    } else if (given == 0) {
      addLine(r, SKIN_CHECK_AREA_2D, "sprites", SKIN_CHECK_MISSING, 1,
              "the tile sheet uses only built-in sprites");
    }
    {
      char dens[256];
      size_t at = 0;
      dens[0] = '\0';
      for (n = 2; n <= SKIN_DENSITY_MAX; n++) {
        if (density[n] == 0) continue;
        at += (size_t)snprintf(dens + at, sizeof dens - at, "%s@%dx %d", at ? ", " : "",
                               n, density[n]);
      }
      if (dens[0] != '\0') {
        addLine(r, SKIN_CHECK_AREA_2D, "sharper art", SKIN_CHECK_SUPPLIED, 1,
                "sprites with finer art, drawn when the game draws above 1x "
                "(Tile Detail Match Zoom or High): %s",
                dens);
      }
    }
  }

  /* Craters and the pieces they join with. */
  if (!craterFromSkin && craterGiven.count == 0) {
    addLine(r, SKIN_CHECK_AREA_CRATERS, "crater", SKIN_CHECK_MISSING,
            1 + craterMissing.count,
            "no crater art: the built-in crater and the %d pieces "
            "neighbouring craters join with are drawn",
            craterMissing.count);
    namesFree(&missing);
    namesFree(&craterGiven);
    namesFree(&craterMissing);
    return;
  }
  if (craterIdx >= 0) {
    addLine(r, SKIN_CHECK_AREA_CRATERS, "crater",
            craterFromSkin ? SKIN_CHECK_SUPPLIED : SKIN_CHECK_MISSING, 1,
            craterFromSkin ? "the skin's crater" : "the built-in crater");
  }
  if (craterGiven.count > 0) {
    joinNames(list, sizeof list, &craterGiven, 20);
    addLine(r, SKIN_CHECK_AREA_CRATERS, "crater pieces", SKIN_CHECK_SUPPLIED,
            craterGiven.count, "%d of %d pieces neighbouring craters join "
            "with: %s",
            craterGiven.count, craterGiven.count + craterMissing.count, list);
  }
  if (craterMissing.count > 0) {
    joinNames(list, sizeof list, &craterMissing, 20);
    if (craterFromSkin) {
      addLine(r, SKIN_CHECK_AREA_CRATERS, "crater pieces", SKIN_CHECK_MISSING,
              craterMissing.count,
              "%d pieces are the skin's crater copied in, so craters there "
              "do not join up: %s%s",
              craterMissing.count, list,
              d->sheet[0] ? " (pieces are never cut from a sheet: give "
                            "crater_<piece>.png files)"
                          : "");
    } else {
      addLine(r, SKIN_CHECK_AREA_CRATERS, "crater pieces", SKIN_CHECK_MISSING,
              craterMissing.count, "%d pieces keep the built-in art: %s",
              craterMissing.count, list);
    }
  }
  namesFree(&missing);
  namesFree(&craterGiven);
  namesFree(&craterMissing);
}

static void checkCrosshair(SkinCheckReport *r, SkinSource *src, TwoD *d) {
  if (!skinSourceExists(src, SKIN_CROSSHAIR_FILE)) return;
  bool supplied;
  SDL_Surface *surface = tileLoaderLoadCrosshair(src, &supplied);
  if (surface) SDL_DestroySurface(surface);
  if (supplied) {
    d->any = true;
    addLine(r, SKIN_CHECK_AREA_2D, SKIN_CROSSHAIR_FILE, SKIN_CHECK_SUPPLIED,
            1, "the gunsight in the 2D view and map overview");
  } else {
    addLine(r, SKIN_CHECK_AREA_2D, SKIN_CROSSHAIR_FILE, SKIN_CHECK_PROBLEM,
            1, "expected a readable 17x17 PNG. The built-in gunsight is used");
  }
}

static bool checkBackground(SkinCheckReport *r, SkinSource *src, TwoD *d) {
  static const char *const names[] = {"background.bmp", "screen.bmp"};
  const char *used = NULL;
  int i;
  for (i = 0; i < 2; i++) {
    int w, h;
    if (!skinSourceExists(src, names[i])) continue;
    if (used != NULL) {
      namesAdd(&d->shadowed, names[i]);
      addLine(r, SKIN_CHECK_AREA_BACKGROUND, names[i], SKIN_CHECK_WARNING, 1,
              "never read: %s comes first", used);
      continue;
    }
    if (!bmpSize(src, names[i], &w, &h)) {
      addLine(r, SKIN_CHECK_AREA_BACKGROUND, names[i], SKIN_CHECK_PROBLEM, 1,
              "not a BMP the game can read; %s",
              i == 0 ? "screen.bmp, then the built-in background, is tried"
                     : "the built-in background is drawn");
      continue;
    }
    used = names[i];
    if ((long)w * 325 != (long)h * 515) {
      addLine(r, SKIN_CHECK_AREA_BACKGROUND, names[i], SKIN_CHECK_WARNING, 1,
              "%dx%d is not the shape of the stock 515x325: it is scaled to "
              "515x325 times the zoom, out of proportion",
              w, h);
    } else {
      addLine(r, SKIN_CHECK_AREA_BACKGROUND, names[i], SKIN_CHECK_SUPPLIED, 1,
              "%dx%d (the stock one is 515x325)", w, h);
    }
  }
  if (used == NULL) {
    addLine(r, SKIN_CHECK_AREA_BACKGROUND, "background.bmp",
            SKIN_CHECK_MISSING, 1, "none: the built-in background is drawn");
  }
  return used != NULL;
}

/* ------------------------------------------------------------------ */
/* Sounds                                                              */
/* ------------------------------------------------------------------ */

static bool soundExists(void *ctx, const char *rel) {
  SkinSource *src = (SkinSource *)ctx;
  char full[256];
  snprintf(full, sizeof full, "sounds/%s", rel);
  return skinSourceExists(src, full) || skinSourceExists(src, rel);
}

static bool wavDecodes(SkinSource *src, const char *name) {
  void *buf;
  size_t len;
  SDL_AudioSpec spec;
  Uint8 *data = NULL;
  Uint32 dataLen = 0;
  bool ok;
  if (!readFile(src, name, &buf, &len)) return false;
  ok = SDL_LoadWAV_IO(SDL_IOFromMem(buf, len), true, &spec, &data, &dataLen);
  if (data) SDL_free(data);
  SDL_free(buf);
  return ok;
}

static int checkSounds(SkinCheckReport *r, SkinSource *src, TwoD *d,
                       Names *read) {
  Names missing = {0};
  int i, given = 0;
  char list[4096];
  for (i = 0; i < SOUND_COUNT; i++) {
    char pool[SOUND_VARIANT_MAX][SOUND_VARIANT_NAME];
    int n = soundVariantPool(kSoundNames[i], soundExists, src, pool);
    int good = 0, m;
    for (m = 0; m < n; m++) {
      char in[256];
      bool ok;
      snprintf(in, sizeof in, "sounds/%.63s", pool[m]);
      /* sounds/<name> first, then the top level, as the game reads. */
      if (skinSourceExists(src, in)) {
        namesAdd(read, in);
        ok = wavDecodes(src, in);
        if (ok && skinSourceExists(src, pool[m])) {
          namesAdd(&d->shadowed, pool[m]);
          addLine(r, SKIN_CHECK_AREA_SOUNDS, pool[m], SKIN_CHECK_WARNING, 1,
                  "never read: sounds/%s comes first", pool[m]);
        }
        if (!ok && skinSourceExists(src, pool[m])) {
          namesAdd(read, pool[m]);
          ok = wavDecodes(src, pool[m]);
        }
      } else {
        namesAdd(read, pool[m]);
        ok = wavDecodes(src, pool[m]);
      }
      if (ok) {
        good++;
      } else {
        addLine(r, SKIN_CHECK_AREA_SOUNDS, pool[m], SKIN_CHECK_PROBLEM, 1,
                "not a WAV the game can read; it is left out of %s's sounds",
                kSoundNames[i]);
      }
    }
    if (n == 0) {
      namesAdd(&missing, kSoundNames[i]);
    } else if (good == 0) {
      addLine(r, SKIN_CHECK_AREA_SOUNDS, kSoundNames[i], SKIN_CHECK_PROBLEM, 1,
              "none of the skin's files reads; the built-in sound is played");
    } else {
      given++;
      if (good == 1) {
        addLine(r, SKIN_CHECK_AREA_SOUNDS, kSoundNames[i],
                SKIN_CHECK_SUPPLIED, 1, "one file");
      } else {
        addLine(r, SKIN_CHECK_AREA_SOUNDS, kSoundNames[i],
                SKIN_CHECK_SUPPLIED, 1,
                "%d variants, one picked at random each time it plays", good);
      }
    }
  }
  if (given == 0) {
    addLine(r, SKIN_CHECK_AREA_SOUNDS, "sounds", SKIN_CHECK_MISSING, 1,
            "no sounds: the game's own are played");
  } else if (missing.count > 0) {
    joinNames(list, sizeof list, &missing, 40);
    addLine(r, SKIN_CHECK_AREA_SOUNDS, "sounds", SKIN_CHECK_MISSING,
            missing.count, "%d sounds are the game's own: %s", missing.count,
            list);
  }
  namesFree(&missing);
  return given;
}

/* ------------------------------------------------------------------ */
/* 3D                                                                  */
/* ------------------------------------------------------------------ */

typedef struct ThreeD {
  Provider     p;
  Scene3dSkin *skin;
  Scene3dLook  look;
  bool         lookOwn;
  bool         holds3d;
  int          used;       /* files of the skin the 3D view draws */
  Names        explained;  /* 3d/ files a line already speaks for */
  /* For the team colour area: models the skin gives, with and without. */
  Names        teamKept, teamLost;
} ThreeD;

static bool isGround(int what) {
  return what == SCENE3D_MODEL_TANK || what == SCENE3D_MODEL_TANK_BOAT ||
         what == SCENE3D_MODEL_BOAT || what == SCENE3D_MODEL_BUILDER ||
         what == SCENE3D_MODEL_PILL || what == SCENE3D_MODEL_BASE ||
         what == SCENE3D_MODEL_MINE || what == SCENE3D_MODEL_WRECK;
}

/* The lines for one skin model file that was used. */
static void usedModelLines(SkinCheckReport *r, ThreeD *t, int area,
                           const char *file, const char *shortName, int what,
                           int param) {
  ModelFacts f, b;
  char text[1024];
  const Told *told = toldOf(&t->p, file, false);
  int i;
  fileFacts(t->p.src, file, &f);
  builtInFacts(what, param, &b);
  factsText(text, sizeof text, &f, &b);
  addLine(r, area, file, SKIN_CHECK_SUPPLIED, 1, "used: %s", text);
  t->used++;
  for (i = 0; i < FUNCTIONAL_PARTS; i++) {
    uint32_t bit = 1u << kFunctionalParts[i].part;
    if ((b.parts & bit) && !(f.parts & bit)) {
      addLine(r, area, file, SKIN_CHECK_WARNING, 1,
              "no %s part: %s (the built-in has one)",
              kFunctionalParts[i].what, kFunctionalParts[i].lost);
    }
  }
  if (b.parts & (1u << TEAM_PART)) {
    namesAdd((f.parts & (1u << TEAM_PART)) ? &t->teamKept : &t->teamLost,
             shortName);
  }
  if (isGround(what) && f.reads && b.reads) {
    float rise = f.lo[1] - b.lo[1];
    float dx = (f.lo[0] + f.hi[0]) / 2 - (b.lo[0] + b.hi[0]) / 2;
    float dz = (f.lo[2] + f.hi[2]) / 2 - (b.lo[2] + b.hi[2]) / 2;
    if (rise > 0.05f) {
      addLine(r, area, file, SKIN_CHECK_WARNING, 1,
              "its lowest point is %.2f squares above the built-in's: it "
              "floats (the model stands on y = 0)",
              (double)rise);
    }
    if (fabsf(dx) > 0.15f || fabsf(dz) > 0.15f) {
      addLine(r, area, file, SKIN_CHECK_WARNING, 1,
              "its middle is %.2f squares %s and %.2f %s of the built-in's: "
              "it sits off the centre of its square (the origin)",
              (double)fabsf(dx), dx >= 0 ? "east" : "west", (double)fabsf(dz),
              dz >= 0 ? "south" : "north");
    }
  }
  if (told && told->unused) {
    addLine(r, area, file, SKIN_CHECK_WARNING, 1,
            "its texture is not drawn: %s", told->unused);
  }
  if (told && told->remarks) {
    addLine(r, area, file, SKIN_CHECK_WARNING, 1, "changed as it was read: %s",
            told->remarks);
  }
}

/* The line for a skin file the 3D view did not use: refused, too big, or
 * never asked for, with `never` saying why where it was never asked for. */
static void unusedFileLine(SkinCheckReport *r, ThreeD *t, int area,
                           const char *file, const char *never) {
  const Told *told = toldOf(&t->p, file, false);
  ModelFacts f;
  namesAdd(&t->explained, file);
  if (told && told->over) {
    addLine(r, area, file, SKIN_CHECK_PROBLEM, 1,
            "refused: the file is over the %u MB limit; the built-in is drawn",
            SCENE3D_GLTF_READ_FILE_MAX / (1024u * 1024u));
  } else if (told && told->noted && !told->used) {
    addLine(r, area, file, SKIN_CHECK_PROBLEM, 1, "refused: %s",
            told->reason ? told->reason : "no reason given");
  } else if (told && told->asked) {
    fileFacts(t->p.src, file, &f);
    if (!f.reads) {
      addLine(r, area, file, SKIN_CHECK_PROBLEM, 1, "refused: %s", f.why);
    } else {
      addLine(r, area, file, SKIN_CHECK_PROBLEM, 1,
              "read but not drawn%s%s", never ? ": " : "", never ? never : "");
    }
  } else {
    addLine(r, area, file, SKIN_CHECK_PROBLEM, 1, "never read%s%s",
            never ? ": " : "", never ? never : "");
  }
}

static bool toldUsed(ThreeD *t, const char *file) {
  const Told *told = toldOf(&t->p, file, false);
  return told && told->noted && told->used;
}

static void checkModels(SkinCheckReport *r, SkinSource *src, ThreeD *t) {
  Scene3dGltfModel models[SCENE3D_GLTF_MODELS_MAX];
  int count = scene3dGltfModels(models, SCENE3D_GLTF_MODELS_MAX), i;
  int present = 0, listed = 0;
  Names missing = {0};
  bool pill0 = false, burst0 = false;

  if (count > SCENE3D_GLTF_MODELS_MAX) count = SCENE3D_GLTF_MODELS_MAX;
  /* Every model built as the view builds it, so the skin reads, checks and
   * notes each file. */
  for (i = 0; i < count; i++) {
    Scene3dMesh mesh;
    Scene3dSkinImage image;
    if (models[i].all) continue;
    scene3dMeshInit(&mesh);
    scene3dSkinBuildImage(t->skin, &mesh, (Scene3dModelKind)models[i].what,
                          models[i].param, kTeamA, &image);
    scene3dMeshFree(&mesh);
  }
  scene3dSkinBursts(t->skin);

  for (i = 0; i < count; i++) {
    char file[96];
    const Scene3dGltfModel *m = &models[i];
    if (m->all || strncmp(m->name, "tree_", 5) == 0 ||
        strcmp(m->name, "gull") == 0 || strcmp(m->name, "duck") == 0 ||
        strcmp(m->name, "duck_sitting") == 0) {
      continue;
    }
    listed++;
    snprintf(file, sizeof file, "3d/%.60s.glb", m->name);
    if (skinSourceExists(src, file)) present++;
  }
  pill0 = toldUsed(t, "3d/pill_00.glb");
  burst0 = scene3dSkinBursts(t->skin);

  for (i = 0; i < count; i++) {
    char file[96];
    const Scene3dGltfModel *m = &models[i];
    if (m->all || strncmp(m->name, "tree_", 5) == 0 ||
        strcmp(m->name, "gull") == 0 || strcmp(m->name, "duck") == 0 ||
        strcmp(m->name, "duck_sitting") == 0) {
      continue;
    }
    snprintf(file, sizeof file, "3d/%.60s.glb", m->name);
    if (skinSourceExists(src, file)) {
      if (toldUsed(t, file)) {
        namesAdd(&t->explained, file);
        usedModelLines(r, t, SKIN_CHECK_AREA_MODELS, file, m->name, m->what,
                       m->param);
      } else {
        const char *never = NULL;
        if (m->what == SCENE3D_MODEL_PILL && m->param > 0 && !pill0) {
          never = "a pillbox is the skin's only where it has a usable "
                  "pill_00.glb";
        } else if (m->what == SCENE3D_MODEL_EXPLOSION) {
          never = skinSourceExists(src, "3d/explosion_0.glb")
                      ? "another stage was refused, so every stage is built in"
                      : "explosion_0.glb is needed for any stage to be the "
                        "skin's";
        }
        unusedFileLine(r, t, SKIN_CHECK_AREA_MODELS, file, never);
      }
      continue;
    }
    if (present == 0) {
      namesAdd(&missing, m->name);
      continue;
    }
    /* Not given: what stands in. */
    if (m->what == SCENE3D_MODEL_TANK_BOAT &&
        toldUsed(t, "3d/tank.glb on 3d/boat.glb")) {
      addLine(r, SKIN_CHECK_AREA_MODELS, file, SKIN_CHECK_MISSING, 1,
              "put together from the skin's tank.glb standing on its "
              "boat.glb");
    } else if (m->what == SCENE3D_MODEL_PILL && m->param > 0 && pill0) {
      int j;
      char lower[96];
      lower[0] = '\0';
      for (j = m->param - 1; j >= 0 && lower[0] == '\0'; j--) {
        char f2[96];
        snprintf(f2, sizeof f2, "3d/pill_%02d.glb", j);
        if (toldUsed(t, f2)) snprintf(lower, sizeof lower, "pill_%02d.glb", j);
      }
      addLine(r, SKIN_CHECK_AREA_MODELS, file, SKIN_CHECK_MISSING, 1,
              "drawn as %s, the nearest lower stage the skin gives", lower);
    } else if (m->what == SCENE3D_MODEL_EXPLOSION && m->param > 0 && burst0) {
      addLine(r, SKIN_CHECK_AREA_MODELS, file, SKIN_CHECK_MISSING, 1,
              "drawn as the nearest lower stage the skin gives");
    } else if (m->what == SCENE3D_MODEL_TANK_BOAT &&
               toldUsed(t, "3d/tank.glb") &&
               skinSourceExists(src, "3d/boat.glb") &&
               !toldUsed(t, "3d/boat.glb")) {
      addLine(r, SKIN_CHECK_AREA_MODELS, file, SKIN_CHECK_MISSING, 1,
              "the built-in model is drawn: the skin's tank.glb would stand "
              "on its boat.glb, but boat.glb is refused");
    } else {
      addLine(r, SKIN_CHECK_AREA_MODELS, file, SKIN_CHECK_MISSING, 1,
              "the built-in model is drawn");
    }
  }
  if (present == 0) {
    char list[2048];
    joinNames(list, sizeof list, &missing, 60);
    addLine(r, SKIN_CHECK_AREA_MODELS, "models", SKIN_CHECK_MISSING, listed,
            "no model files: every built-in model is drawn (%s)", list);
  }
  if (present > 0 && toldOf(&t->p, "3d/tank.glb on 3d/boat.glb", false) &&
      !toldUsed(t, "3d/tank.glb on 3d/boat.glb") &&
      !skinSourceExists(src, "3d/tank_boat.glb")) {
    const Told *tb = toldOf(&t->p, "3d/tank.glb on 3d/boat.glb", false);
    addLine(r, SKIN_CHECK_AREA_MODELS, "3d/tank_boat.glb", SKIN_CHECK_PROBLEM,
            1, "tank.glb on boat.glb refused: %s; the built-in tank on a boat "
            "is drawn",
            tb->reason ? tb->reason : "no reason given");
  }
  if (toldUsed(t, "3d/builder_lander.glb") &&
      t->look.landing != SCENE3D_LANDING_HOVER) {
    addLine(r, SKIN_CHECK_AREA_MODELS, "3d/builder_lander.glb",
            SKIN_CHECK_NOTE, 1,
            "drawn only where [Scene3d] BuilderLanding=Hover; this skin's "
            "builders come down by parachute");
  }
  namesFree(&missing);
}

static void checkTrees(SkinCheckReport *r, SkinSource *src, ThreeD *t) {
  uint32_t given = 0;
  int variants = 0, slots, n, highest = -1, files = 0;
  bool drawn = scene3dSkinTrees(t->skin, &variants);
  Names missing = {0};
  slots = scene3dSkinTreeSlots(t->skin, &given);
  for (n = 0; n < SCENE3D_TREE_SLOTS; n++) {
    char whole[64], farName[64];
    snprintf(whole, sizeof whole, "3d/tree_%d.glb", n);
    snprintf(farName, sizeof farName, "3d/tree_%d_far.glb", n);
    if (skinSourceExists(src, whole) || skinSourceExists(src, farName)) {
      files++;
      if (given & (1u << n)) highest = n;
    }
  }
  if (files == 0) {
    addLine(r, SKIN_CHECK_AREA_TREES, "trees", SKIN_CHECK_MISSING, 1,
            "no tree files: forests are the built-in trees (%d kinds)", slots);
    return;
  }
  for (n = 0; n < SCENE3D_TREE_SLOTS; n++) {
    char whole[64], farName[64];
    bool wholeThere, farThere, wholeUsed;
    snprintf(whole, sizeof whole, "3d/tree_%d.glb", n);
    snprintf(farName, sizeof farName, "3d/tree_%d_far.glb", n);
    wholeThere = skinSourceExists(src, whole);
    farThere = skinSourceExists(src, farName);
    wholeUsed = (given & (1u << n)) != 0;
    if (wholeThere && wholeUsed) {
      ModelFacts f;
      const Told *told = toldOf(&t->p, whole, false);
      fileFacts(src, whole, &f);
      namesAdd(&t->explained, whole);
      t->used++;
      addLine(r, SKIN_CHECK_AREA_TREES, whole, SKIN_CHECK_SUPPLIED, 1,
              "variant %d: %u triangles (at most %u)%s", n, f.tris,
              SCENE3D_SKIN_TREE_TRIS_MAX,
              f.imageW > 0 ? "; with an image" : "");
      if (told && told->remarks) {
        addLine(r, SKIN_CHECK_AREA_TREES, whole, SKIN_CHECK_WARNING, 1,
                "changed as it was read: %s", told->remarks);
      }
      if (told && told->unused) {
        addLine(r, SKIN_CHECK_AREA_TREES, whole, SKIN_CHECK_WARNING, 1,
                "its texture is not drawn: %s", told->unused);
      }
      if (!farThere) {
        addLine(r, SKIN_CHECK_AREA_TREES, farName, SKIN_CHECK_MISSING, 1,
                f.tris <= SCENE3D_SKIN_TREE_CROWN_FROM_WHOLE
                    ? "the whole tree stands in as its far crown"
                    : "the built-in far crown of variant %d is drawn (the "
                      "whole tree has more than %u triangles to stand in)",
                n, SCENE3D_SKIN_TREE_CROWN_FROM_WHOLE);
      }
    } else if (wholeThere) {
      unusedFileLine(r, t, SKIN_CHECK_AREA_TREES, whole, NULL);
    } else if (n < highest) {
      namesAdd(&missing, whole);
    }
    if (farThere) {
      if (toldUsed(t, farName)) {
        ModelFacts f;
        const Told *told = toldOf(&t->p, farName, false);
        fileFacts(src, farName, &f);
        namesAdd(&t->explained, farName);
        t->used++;
        addLine(r, SKIN_CHECK_AREA_TREES, farName, SKIN_CHECK_SUPPLIED, 1,
                "variant %d's far crown: %u triangles (at most %u)", n,
                f.tris, SCENE3D_SKIN_TREE_CROWN_TRIS_MAX);
        if (told && told->remarks) {
          addLine(r, SKIN_CHECK_AREA_TREES, farName, SKIN_CHECK_WARNING, 1,
                  "changed as it was read: %s", told->remarks);
        }
        if (told && told->unused) {
          addLine(r, SKIN_CHECK_AREA_TREES, farName, SKIN_CHECK_WARNING, 1,
                  "%s", told->unused);
        }
      } else {
        unusedFileLine(r, t, SKIN_CHECK_AREA_TREES, farName,
                       wholeThere ? NULL
                                  : "a far crown is used only beside its "
                                    "whole tree, tree_N.glb");
      }
    }
  }
  if (missing.count > 0) {
    char list[1024];
    joinNames(list, sizeof list, &missing, 10);
    addLine(r, SKIN_CHECK_AREA_TREES, "trees", SKIN_CHECK_MISSING,
            missing.count,
            "variants with no whole tree are the look's own (round trees, or "
            "firs where the look has firs): %s",
            list);
  }
  addLine(r, SKIN_CHECK_AREA_TREES, "trees", SKIN_CHECK_NOTE, 1,
          "%s: forests pick among %d kinds of tree, %d of them the skin's",
          drawn ? "the skin's trees are drawn" : "no tree of the skin's is drawn",
          slots, variants);
  namesFree(&missing);
}

static void checkBirds(SkinCheckReport *r, SkinSource *src, ThreeD *t) {
  static const struct {
    const char *file;
    int         param;
  } kFiles[] = {
      {"3d/gull.glb", SCENE3D_BIRD_GULL_REST},
      {"3d/duck.glb", SCENE3D_BIRD_DUCK_REST},
      {"3d/duck_sitting.glb", SCENE3D_BIRD_SITTING},
  };
  bool gulls = false, ducks = false;
  bool hides = t->holds3d || t->lookOwn;
  int i;
  scene3dSkinWaterBirds(t->skin, t->lookOwn, &gulls, &ducks);
  for (i = 0; i < 3; i++) {
    const char *file = kFiles[i].file;
    if (skinSourceExists(src, file)) {
      if (toldUsed(t, file) &&
          (i == 0 ? gulls : ducks)) {
        namesAdd(&t->explained, file);
        usedModelLines(r, t, SKIN_CHECK_AREA_BIRDS, file, file + 3,
                       SCENE3D_MODEL_BIRD, kFiles[i].param);
      } else {
        unusedFileLine(r, t, SKIN_CHECK_AREA_BIRDS, file, NULL);
      }
    } else if (hides) {
      addLine(r, SKIN_CHECK_AREA_BIRDS, file, SKIN_CHECK_MISSING, 1,
              i == 0 ? "no gulls are drawn"
                     : "no ducks are drawn (they need duck.glb and "
                       "duck_sitting.glb both)");
    }
  }
  if (!hides) {
    addLine(r, SKIN_CHECK_AREA_BIRDS, "rule", SKIN_CHECK_NOTE, 1,
            "the skin has nothing in 3d/ and no 3D look of its own, so the "
            "game's own gulls and ducks are drawn");
  } else {
    char why[160];
    snprintf(why, sizeof why, "%s%s%s",
             t->holds3d ? "the skin has files in 3d/" : "",
             t->holds3d && t->lookOwn ? " and " : "",
             t->lookOwn ? "it gives the 3D view a look of its own" : "");
    addLine(r, SKIN_CHECK_AREA_BIRDS, "rule", SKIN_CHECK_NOTE, 1,
            "%s, so the game's own gulls and ducks are hidden: only the "
            "skin's are drawn (gulls %s, ducks %s)",
            why, gulls ? "yes" : "no", ducks ? "yes" : "no");
    if (!gulls && !ducks) {
      addLine(r, SKIN_CHECK_AREA_BIRDS, "rule", SKIN_CHECK_WARNING, 1,
              "no gulls or ducks fly over this skin's water: give "
              "3d/gull.glb, or 3d/duck.glb with 3d/duck_sitting.glb");
    }
  }
}

static void checkPieces(SkinCheckReport *r, SkinSource *src, ThreeD *t) {
  Scene3dPieceSet set;
  int p, v, area;
  Names missing[2] = {{0}, {0}};
  int given[2] = {0, 0}, pieces[2] = {0, 0};
  scene3dSkinPieces(t->skin, &set);
  for (p = 0; p < SCENE3D_PIECES; p++) {
    int have = set.variants[p];
    int k = scene3dPieceIsCover(p) ? 1 : 0;
    char first[96];
    area = k ? SKIN_CHECK_AREA_COVER : SKIN_CHECK_AREA_PIECES;
    pieces[k]++;
    scene3dPieceFile(p, 0, first, sizeof first);
    if (have > 0) {
      uint32_t lo = 0xffffffffu, hi = 0;
      bool image = false;
      given[k]++;
      for (v = 0; v < have; v++) {
        char file[96];
        ModelFacts f;
        scene3dPieceFile(p, v, file, sizeof file);
        fileFacts(src, file, &f);
        namesAdd(&t->explained, file);
        t->used++;
        if (f.tris < lo) lo = f.tris;
        if (f.tris > hi) hi = f.tris;
        image = image || f.imageW > 0;
      }
      {
        char tris[64];
        if (lo == hi) {
          snprintf(tris, sizeof tris, "%u", lo);
        } else {
          snprintf(tris, sizeof tris, "%u to %u", lo, hi);
        }
        addLine(r, area, first, SKIN_CHECK_SUPPLIED, have,
                "%d variant%s, %s triangle%s (at most %u)%s", have,
                have == 1 ? "" : "s", tris, lo == hi && lo == 1 ? "" : "s",
                (unsigned)scene3dPieceTrisMax(p),
                k && image ? "; its image is not used: cover is drawn in its "
                             "vertex colours"
                           : "");
      }
    } else if (!skinSourceExists(src, first)) {
      namesAdd(&missing[k], first + 3);
    }
    for (v = have; v < SCENE3D_PIECE_VARIANTS; v++) {
      char file[96], why[256];
      if (!scene3dPieceFile(p, v, file, sizeof file)) break;
      if (!skinSourceExists(src, file)) continue;
      if (v == have) {
        unusedFileLine(r, t, area, file, NULL);
      } else {
        char gap[96];
        scene3dPieceFile(p, have, gap, sizeof gap);
        snprintf(why, sizeof why,
                 "variants are taken in order up to the first missing or "
                 "refused one, %s",
                 gap + 3);
        unusedFileLine(r, t, area, file, why);
      }
    }
  }
  for (area = 0; area < 2; area++) {
    int a = area ? SKIN_CHECK_AREA_COVER : SKIN_CHECK_AREA_PIECES;
    char list[2048];
    if (given[area] == 0) {
      addLine(r, a, area ? "cover" : "pieces", SKIN_CHECK_MISSING, 1,
              area ? "no ground cover models: the built-in cover is drawn"
                   : "no building pieces: the 3D view builds its own "
                     "buildings and walls");
    } else if (missing[area].count > 0) {
      namesSort(&missing[area]);
      joinNames(list, sizeof list, &missing[area], 40);
      addLine(r, a, area ? "cover" : "pieces", SKIN_CHECK_MISSING,
              missing[area].count, "%d of %d are built in: %s",
              missing[area].count, pieces[area], list);
    }
    namesFree(&missing[area]);
  }
}

static void imageLine(SkinCheckReport *r, ThreeD *t, int area,
                      const char *file, const char *builtIn) {
  const Told *told = toldOf(&t->p, file, false);
  int w = 0, h = 0;
  Scene3dGltfImage img;
  void *buf;
  size_t len;
  namesAdd(&t->explained, file);
  memset(&img, 0, sizeof img);
  if (readFile(t->p.src, file, &buf, &len)) {
    if (scene3dGltfDecodeImage((const uint8_t *)buf, len, &img, false, NULL)) {
      w = img.width;
      h = img.height;
    }
    SDL_free(buf);
  }
  if (told && told->imaged && told->imageUsed) {
    t->used++;
    addLine(r, area, file, SKIN_CHECK_SUPPLIED, 1, "used: %dx%d", w, h);
    if (told->remarks) {
      addLine(r, area, file, SKIN_CHECK_WARNING, 1,
              "changed as it was read: %s", told->remarks);
    }
  } else if (told && told->over) {
    addLine(r, area, file, SKIN_CHECK_PROBLEM, 1,
            "refused: the file is over the %u MB limit; %s",
            SCENE3D_GLTF_READ_FILE_MAX / (1024u * 1024u), builtIn);
  } else if (told && told->imaged) {
    addLine(r, area, file, SKIN_CHECK_PROBLEM, 1, "refused: %s; %s",
            told->imageWhy ? told->imageWhy : "no reason given", builtIn);
  } else {
    addLine(r, area, file, SKIN_CHECK_PROBLEM, 1, "never read");
  }
}

static void checkGround(SkinCheckReport *r, SkinSource *src, ThreeD *t) {
  Scene3dSkinGround ground;
  Names missing = {0};
  int s, given = 0;
  bool swampUsed = false;
  memset(&ground, 0, sizeof ground);
  scene3dSkinGround(t->skin, &ground);
  for (s = 0; s < SCENE3D_SURFACE_COUNT; s++) {
    char png[96], jpg[96];
    const char *name = scene3dGroundSurfaceName(s);
    snprintf(png, sizeof png, "3d/ground_%s.png", name);
    snprintf(jpg, sizeof jpg, "3d/ground_%s.jpg", name);
    if (skinSourceExists(src, png)) {
      imageLine(r, t, SKIN_CHECK_AREA_GROUND, png,
                "that surface keeps the built-in look");
      given++;
      if (skinSourceExists(src, jpg)) {
        namesAdd(&t->explained, jpg);
        addLine(r, SKIN_CHECK_AREA_GROUND, jpg, SKIN_CHECK_WARNING, 1,
                "never read: %s comes first", png + 3);
      }
    } else if (skinSourceExists(src, jpg)) {
      imageLine(r, t, SKIN_CHECK_AREA_GROUND, jpg,
                "that surface keeps the built-in look");
      given++;
    } else {
      namesAdd(&missing, name);
    }
  }
  swampUsed = ground.layer[SCENE3D_SURFACE_SWAMP] >= 0 && ground.count > 0;
  scene3dSkinGroundFree(&ground);
  if (given == 0) {
    addLine(r, SKIN_CHECK_AREA_GROUND, "ground", SKIN_CHECK_MISSING, 1,
            "no ground images: every surface has the built-in look");
  } else if (missing.count > 0) {
    char list[1024];
    joinNames(list, sizeof list, &missing, 30);
    addLine(r, SKIN_CHECK_AREA_GROUND, "ground", SKIN_CHECK_MISSING,
            missing.count, "%d surfaces keep the built-in look: %s",
            missing.count, list);
  }
  namesFree(&missing);

  /* The swamp's water, read only with a swamp image the game took. */
  {
    const char *mask = "3d/ground_swamp_water.png";
    bool there = skinSourceExists(src, mask);
    if (swampUsed) {
      uint8_t *water = NULL;
      int side = 0;
      if (scene3dSkinSwampWater(t->skin, &water, &side) && water != NULL) {
        long open = 0, k;
        for (k = 0; k < (long)side * side; k++) {
          if (water[k] >= (uint8_t)(SCENE3D_SWAMP_OPEN_WATER * 255.0f)) open++;
        }
        imageLine(r, t, SKIN_CHECK_AREA_GROUND, mask, "");
        addLine(r, SKIN_CHECK_AREA_GROUND, mask, SKIN_CHECK_NOTE, 1,
                "%ld%% of it is open water (%d%% white or more), where "
                "bubbles rise",
                side > 0 ? open * 100 / ((long)side * side) : 0L,
                (int)(SCENE3D_SWAMP_OPEN_WATER * 100.0f + 0.5f));
        free(water);
      } else if (there) {
        imageLine(r, t, SKIN_CHECK_AREA_GROUND, mask,
                  "no bubbles rise from the swamp");
      } else {
        addLine(r, SKIN_CHECK_AREA_GROUND, mask, SKIN_CHECK_MISSING, 1,
                "no mask beside the skin's swamp image: no bubbles rise "
                "from the swamp");
      }
    } else if (there) {
      namesAdd(&t->explained, mask);
      addLine(r, SKIN_CHECK_AREA_GROUND, mask, SKIN_CHECK_WARNING, 1,
              "never read: the mask is read only beside a ground_swamp image "
              "the game takes, and this skin has none");
    }
  }
}

static void checkSky(SkinCheckReport *r, SkinSource *src, ThreeD *t) {
  int mark;
  for (mark = 0; scene3dSkinSkyName(mark) != NULL; mark++) {
    const char *file = scene3dSkinSkyName(mark);
    Scene3dSkinSky sky;
    memset(&sky, 0, sizeof sky);
    scene3dSkinSkyImage(t->skin, mark, &sky);
    scene3dSkinSkyFree(&sky);
    if (skinSourceExists(src, file)) {
      imageLine(r, t, SKIN_CHECK_AREA_SKY, file,
                mark == 0 ? "the built-in sun is drawn"
                          : "the built-in moon is drawn");
    } else {
      addLine(r, SKIN_CHECK_AREA_SKY, file, SKIN_CHECK_MISSING, 1,
              mark == 0 ? "the built-in sun is drawn due north"
                        : "the built-in moon is drawn due south");
    }
  }
}

static void checkLook(SkinCheckReport *r, const SkinInfo *info, ThreeD *t) {
  int keys = skinScene3dCount(&info->scene3d) +
             skinScene3dPaletteCount(&info->scene3dPalette) +
             skinScene3dBuildingsCount(&info->scene3dBuildings) +
             skinScene3dCoverCount(&info->scene3dCover);
  const char *style =
      t->look.style == SCENE3D_STYLE_MINIATURE ? "Miniature" : "Plain";
  if (t->lookOwn) {
    addLine(r, SKIN_CHECK_AREA_LOOK, "look", SKIN_CHECK_SUPPLIED, 1,
            "a look of its own, the %s style: %d [Scene3d], %d "
            "[Scene3dPalette], %d [Scene3dBuildings] and %d [Scene3dCover] "
            "keys read",
            style, skinScene3dCount(&info->scene3d),
            skinScene3dPaletteCount(&info->scene3dPalette),
            skinScene3dBuildingsCount(&info->scene3dBuildings),
            skinScene3dCoverCount(&info->scene3dCover));
  } else if (keys > 0) {
    addLine(r, SKIN_CHECK_AREA_LOOK, "look", SKIN_CHECK_WARNING, 1,
            "%d 3D key%s read, but the look they make is the built-in one, "
            "so the game treats the skin as giving no look of its own (which "
            "decides whether the game's gulls and ducks are drawn)",
            keys, keys == 1 ? "" : "s");
  } else {
    addLine(r, SKIN_CHECK_AREA_LOOK, "look", SKIN_CHECK_MISSING, 1,
            "no [Scene3d] keys: the 3D view keeps the built-in look");
  }
}

/* ------------------------------------------------------------------ */
/* Files nothing reads                                                 */
/* ------------------------------------------------------------------ */

/* Whether the game may read name, by name alone: skin.ini, the 2D and
 * sound names. The 3D names are the provider's to say. */
static bool twoDName(const char *name) {
  char base[160];
  const char *at;
  int i;
  if (strcmp(name, "skin.ini") == 0 || strcmp(name, SKIN_CROSSHAIR_FILE) == 0)
    return true;
  if (strchr(name, '/') != NULL) return false;
  snprintf(base, sizeof base, "%s", name);
  at = strrchr(base, '@');
  if (at != NULL && endsWith(base, "x.png")) {
    int n = atoi(at + 1);
    if (n < 2 || n > SKIN_DENSITY_MAX) return false;
    base[at - base] = '\0';
  } else if (endsWith(base, ".svg") || endsWith(base, ".png")) {
    base[strlen(base) - 4] = '\0';
  } else {
    return false;
  }
  for (i = 0; gTileMap[i].name != NULL; i++) {
    if (strcmp(gTileMap[i].name, base) == 0) return true;
  }
  return false;
}

/* Every name the game may read, for suggesting the one a stray file was
 * meant to be. */
static void allNames(Names *out) {
  int i, n, p, v;
  Scene3dGltfModel models[SCENE3D_GLTF_MODELS_MAX];
  int count = scene3dGltfModels(models, SCENE3D_GLTF_MODELS_MAX);
  char buf[160];
  if (count > SCENE3D_GLTF_MODELS_MAX) count = SCENE3D_GLTF_MODELS_MAX;
  namesAdd(out, "skin.ini");
  namesAdd(out, "tiles.bmp");
  namesAdd(out, "background.bmp");
  namesAdd(out, SKIN_CROSSHAIR_FILE);
  for (i = 0; gTileMap[i].name != NULL; i++) {
    snprintf(buf, sizeof buf, "%s.png", gTileMap[i].name);
    namesAdd(out, buf);
    snprintf(buf, sizeof buf, "%s.svg", gTileMap[i].name);
    namesAdd(out, buf);
    for (n = 2; n <= 4; n++) {
      snprintf(buf, sizeof buf, "%s@%dx.png", gTileMap[i].name, n);
      namesAdd(out, buf);
    }
  }
  for (i = 0; i < SOUND_COUNT; i++) {
    snprintf(buf, sizeof buf, "sounds/%s", kSoundNames[i]);
    namesAdd(out, buf);
  }
  for (i = 0; i < count; i++) {
    if (models[i].all) continue;
    snprintf(buf, sizeof buf, "3d/%.60s.glb", models[i].name);
    namesAdd(out, buf);
  }
  for (n = 0; n < SCENE3D_TREE_SLOTS; n++) {
    snprintf(buf, sizeof buf, "3d/tree_%d.glb", n);
    namesAdd(out, buf);
    snprintf(buf, sizeof buf, "3d/tree_%d_far.glb", n);
    namesAdd(out, buf);
  }
  for (p = 0; p < SCENE3D_PIECES; p++) {
    for (v = 0; v < 3; v++) {
      if (scene3dPieceFile(p, v, buf, sizeof buf)) namesAdd(out, buf);
    }
  }
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    snprintf(buf, sizeof buf, "3d/ground_%s.png",
             scene3dGroundSurfaceName(i));
    namesAdd(out, buf);
  }
  namesAdd(out, "3d/ground_swamp_water.png");
  for (i = 0; scene3dSkinSkyName(i) != NULL; i++) {
    namesAdd(out, scene3dSkinSkyName(i));
  }
}

static bool isDocument(const char *name) {
  const char *base = strrchr(name, '/');
  base = base ? base + 1 : name;
  return SDL_strncasecmp(base, "readme", 6) == 0 ||
         SDL_strncasecmp(base, "licen", 5) == 0 ||
         SDL_strncasecmp(base, "credits", 7) == 0 ||
         endsWith(base, ".txt") || endsWith(base, ".md");
}

static void strayLine(SkinCheckReport *r, const char *name, const Names *all,
                      const char *why) {
  const char *closest;
  if (isDocument(name)) {
    addLine(r, SKIN_CHECK_AREA_UNREAD, name, SKIN_CHECK_NOTE, 1,
            "not read by the game (a document is fine to keep)");
    return;
  }
  closest = nearestName(name, (const char *const *)all->item, all->count);
  if (why != NULL) {
    addLine(r, SKIN_CHECK_AREA_UNREAD, name, SKIN_CHECK_PROBLEM, 1,
            "never read: %s", why);
  } else if (closest != NULL) {
    addLine(r, SKIN_CHECK_AREA_UNREAD, name, SKIN_CHECK_PROBLEM, 1,
            "never read: not a name the game looks for (did you mean %s?)",
            closest);
  } else {
    addLine(r, SKIN_CHECK_AREA_UNREAD, name, SKIN_CHECK_PROBLEM, 1,
            "never read: not a name the game looks for");
  }
}

static void checkUnread(SkinCheckReport *r, SkinSource *src, ThreeD *t,
                        const TwoD *d, const Names *soundRead) {
  Names all = {0};
  int i, count = skinSourceEntryCount(src);
  allNames(&all);
  for (i = 0; i < count; i++) {
    bool folder = false;
    const char *name = skinSourceEntryName(src, i, &folder);
    const Told *told;
    if (name == NULL || folder) continue;
    if (namesHas(&d->shadowed, name) || namesHas(&t->explained, name)) {
      continue;
    }
    if (namesHas(soundRead, name)) continue;
    if (strncmp(name, "sounds/", 7) == 0 && strchr(name + 7, '/') == NULL) {
      /* A sound the pools do not take: a variant past _9, or no sound's. */
      strayLine(r, name, &all, NULL);
      continue;
    }
    if (twoDName(name)) continue;
    told = toldOf(&t->p, name, false);
    if (told && told->asked) continue;
    if (strcmp(name, "skin.bmp") == 0 || strcmp(name, "skin32.bmp") == 0 ||
        strcmp(name, "tiles.bmp") == 0 || strcmp(name, "screen.bmp") == 0 ||
        strcmp(name, "background.bmp") == 0) {
      continue;
    }
    if (strncmp(name, "3d/", 3) == 0 && strchr(name + 3, '/') != NULL) {
      strayLine(r, name, &all,
                "it is in a folder inside 3d/; the game reads only the files "
                "directly in 3d/");
      continue;
    }
    if (strncmp(name, "sounds/", 7) == 0) {
      strayLine(r, name, &all,
                "it is in a folder inside sounds/; the game reads only the "
                "files directly in sounds/");
      continue;
    }
    if (strchr(name, '/') != NULL && strncmp(name, "3d/", 3) != 0) {
      strayLine(r, name, &all,
                "the game reads only the skin's top level, sounds/ and 3d/");
      continue;
    }
    strayLine(r, name, &all, NULL);
  }
  namesFree(&all);
}

/* A folder skin's files the index does not hold: anything in a folder that
 * is not sounds/ or 3d/, or below them, and those two spelt in capitals. */
static void checkFolder(SkinCheckReport *r, const char *path, int files) {
  char **list;
  int count = 0, i;
  Names folders = {0};
  list = SDL_GlobDirectory(path, NULL, 0, &count);
  if (list == NULL) return;
  for (i = 0; i < count; i++) {
    const char *rel = list[i];
    const char *slash = strchr(rel, '/');
    char first[256], full[1024];
    SDL_PathInfo info;
    size_t n;
    if (slash == NULL) continue;
    snprintf(full, sizeof full, "%s/%s", path, rel);
    if (!SDL_GetPathInfo(full, &info) || info.type != SDL_PATHTYPE_FILE) {
      continue;
    }
    n = (size_t)(slash - rel);
    if (n >= sizeof first) continue;
    memcpy(first, rel, n);
    first[n] = '\0';
    if (strcmp(first, "3d") == 0 || strcmp(first, "sounds") == 0) {
      /* In the index; a folder below is caught there. */
      if (strchr(slash + 1, '/') != NULL) {
        addLine(r, SKIN_CHECK_AREA_UNREAD, rel, SKIN_CHECK_PROBLEM, 1,
                "never read: it is in a folder inside %s/; the game reads "
                "only the files directly in %s/",
                first, first);
      }
      continue;
    }
    if (strncmp(first, "__MACOSX", 8) == 0) continue;
    namesAdd(&folders, first);
  }
  for (i = 0; i < folders.count; i++) {
    const char *f = folders.item[i];
    if (SDL_strcasecmp(f, "3d") == 0 || SDL_strcasecmp(f, "sounds") == 0) {
      addLine(r, SKIN_CHECK_AREA_SKIN, f, SKIN_CHECK_PROBLEM, 1,
              "the folder is named %s, but the game looks for %s in lower "
              "case: on Linux and the Steam Deck nothing in it is read "
              "(Windows and macOS do not mind)",
              f, SDL_strcasecmp(f, "3d") == 0 ? "3d" : "sounds");
    } else {
      addLine(r, SKIN_CHECK_AREA_UNREAD, f, SKIN_CHECK_PROBLEM, 1,
              "never read: a folder the game does not look in; it reads only "
              "the skin's top level, sounds/ and 3d/%s",
              files == 0 && folders.count == 1
                  ? " (the skin looks to be inside it: the folder holding "
                    "skin.ini is the skin)"
                  : "");
    }
  }
  namesFree(&folders);
  SDL_free(list);
}

/* ------------------------------------------------------------------ */
/* The whole check                                                     */
/* ------------------------------------------------------------------ */

static void tally(SkinCheckReport *r) {
  int i;
  r->supplied = r->missing = r->warnings = r->problems = 0;
  for (i = 0; i < r->count; i++) {
    switch (r->lines[i].status) {
      case SKIN_CHECK_SUPPLIED: r->supplied += r->lines[i].weight; break;
      case SKIN_CHECK_MISSING:  r->missing += r->lines[i].weight; break;
      case SKIN_CHECK_WARNING:  r->warnings++; break;
      case SKIN_CHECK_PROBLEM:  r->problems++; break;
      default: break;
    }
  }
}

/* The loaders' own log lines are not this tool's output. */
static void SDLCALL quietLog(void *ud, int category, SDL_LogPriority priority,
                             const char *message) {
  (void)ud;
  (void)category;
  (void)priority;
  (void)message;
}

bool skinCheckRun(const char *path, SkinCheckReport *out) {
  SkinSource *src;
  SkinInfo info;
  TwoD twoD;
  ThreeD t;
  Names soundRead = {0};
  Scene3dSkinProvider provider;
  SDL_PathInfo pinfo;
  bool has2D, sounds, has3D;
  SDL_LogOutputFunction oldFn = NULL;
  void *oldUd = NULL;

  memset(out, 0, sizeof *out);
  out->path = dupString(path);
  if (!SDL_GetPathInfo(path, &pinfo)) {
    out->unreadable = true;
    addLine(out, SKIN_CHECK_AREA_SKIN, path, SKIN_CHECK_PROBLEM, 1,
            "there is no such file or folder");
    snprintf(out->kind, sizeof out->kind, "cannot be read");
    tally(out);
    return false;
  }
  SDL_GetLogOutputFunction(&oldFn, &oldUd);
  SDL_SetLogOutputFunction(quietLog, NULL);
  src = skinSourceOpen(path);
  if (src == NULL) {
    SDL_SetLogOutputFunction(oldFn, oldUd);
    out->unreadable = true;
    addLine(out, SKIN_CHECK_AREA_SKIN, path, SKIN_CHECK_PROBLEM, 1,
            pinfo.type == SDL_PATHTYPE_DIRECTORY
                ? "the folder does not open as a skin"
                : "the file does not open as a skin: a skin is a folder, or "
                  "a .wsf or .zip");
    snprintf(out->kind, sizeof out->kind, "cannot be read");
    tally(out);
    return false;
  }

  {
    int files = 0, i;
    for (i = 0; i < skinSourceEntryCount(src); i++) {
      bool folder = false;
      if (skinSourceEntryName(src, i, &folder) != NULL && !folder) files++;
    }
    addLine(out, SKIN_CHECK_AREA_SKIN, "source", SKIN_CHECK_NOTE, 0,
            "%s, %d files the game can see", skinSourceIsArchive(src)
                                                  ? "a packed skin (zip)"
                                                  : "a folder",
            files);
  }
  memset(&twoD, 0, sizeof twoD);
  memset(&t, 0, sizeof t);

  checkIni(out, src, &info);
  snprintf(out->skinName, sizeof out->skinName, "%s", info.name);
  snprintf(out->author, sizeof out->author, "%s", info.author);
  checkTwoD(out, src, &twoD);
  checkCrosshair(out, src, &twoD);
  has2D = checkBackground(out, src, &twoD) || twoD.any;
  sounds = checkSounds(out, src, &twoD, &soundRead) > 0;

  /* The 3D view's skin, told of the skin's files and look as the game tells
   * it (scene3d_skin_host.c, scene3d_view.c). */
  t.p.src = src;
  scene3dLookFromSkin(&t.look, &info.scene3d);
  scene3dLookSetPalette(&t.look, &info.scene3dPalette);
  scene3dLookSetBuildings(&t.look, &info.scene3dBuildings);
  scene3dLookSetCover(&t.look, &info.scene3dCover);
  t.lookOwn = !scene3dLookIsBuiltIn(&t.look);
  t.holds3d = skinSourceHasFolder(src, "3d");
  scene3dModelSetPalette(scene3dLookPalette(&t.look));
  t.skin = scene3dSkinCreate();
  if (t.skin != NULL) {
    memset(&provider, 0, sizeof provider);
    provider.fetch = providerFetch;
    provider.note = providerNote;
    provider.unused = providerUnused;
    provider.remark = providerRemark;
    provider.image = providerImage;
    provider.ctx = &t.p;
    provider.holds3d = t.holds3d;
    scene3dSkinSetProvider(t.skin, &provider);
    scene3dSkinSetPalette(t.skin, scene3dLookPalette(&t.look));
    scene3dSkinSetBoatDeck(t.skin, t.look.points.boatDeck);
    checkLook(out, &info, &t);
    checkModels(out, src, &t);
    checkTrees(out, src, &t);
    checkBirds(out, src, &t);
    checkPieces(out, src, &t);
    checkGround(out, src, &t);
    checkSky(out, src, &t);
    if (t.teamKept.count > 0) {
      char list[2048];
      joinNames(list, sizeof list, &t.teamKept, 40);
      addLine(out, SKIN_CHECK_AREA_TEAM, "models", SKIN_CHECK_SUPPLIED,
              t.teamKept.count,
              "%d model%s take the team colour, as the built-in ones do: %s",
              t.teamKept.count, t.teamKept.count == 1 ? "" : "s", list);
    }
    {
      int i;
      for (i = 0; i < t.teamLost.count; i++) {
        char file[96];
        snprintf(file, sizeof file, "3d/%s%s", t.teamLost.item[i],
                 endsWith(t.teamLost.item[i], ".glb") ? "" : ".glb");
        addLine(out, SKIN_CHECK_AREA_TEAM, file, SKIN_CHECK_WARNING, 1,
                "no part in the team colour (a part named team, or "
                "team_light_NN / team_dark_NN): every side's looks the same, "
                "where the built-in shows whose it is");
      }
    }
    checkUnread(out, src, &t, &twoD, &soundRead);
    scene3dSkinDestroy(t.skin);
  }
  scene3dModelSetPalette(NULL);
  if (!skinSourceIsArchive(src)) {
    int files = 0, i;
    for (i = 0; i < skinSourceEntryCount(src); i++) {
      bool folder = false;
      if (skinSourceEntryName(src, i, &folder) != NULL && !folder) files++;
    }
    checkFolder(out, path, files);
  }
  has3D = t.used > 0;

  if (has2D && has3D) {
    snprintf(out->kind, sizeof out->kind, "full 3D (2D art%s and 3D files)",
             t.lookOwn ? ", a 3D look" : "");
  } else if (has2D && t.lookOwn) {
    snprintf(out->kind, sizeof out->kind, "2D with a 3D look");
  } else if (has2D) {
    snprintf(out->kind, sizeof out->kind, "2D only");
  } else if (has3D) {
    snprintf(out->kind, sizeof out->kind, "3D only (no 2D art%s)",
             t.lookOwn ? "; a 3D look" : "");
  } else if (t.lookOwn) {
    snprintf(out->kind, sizeof out->kind, "3D look only");
  } else if (sounds) {
    snprintf(out->kind, sizeof out->kind, "sounds only");
  } else {
    snprintf(out->kind, sizeof out->kind, "empty: everything is built in");
  }

  providerFree(&t.p);
  namesFree(&t.explained);
  namesFree(&t.teamKept);
  namesFree(&t.teamLost);
  namesFree(&twoD.shadowed);
  namesFree(&soundRead);
  skinSourceClose(src);
  SDL_SetLogOutputFunction(oldFn, oldUd);

  if (out->count > 1) {
    qsort(out->lines, (size_t)out->count, sizeof(SkinCheckLine),
          compareLines);
  }
  tally(out);
  return true;
}

int skinCheckExitCode(const SkinCheckReport *r, bool strict) {
  if (r->unreadable) return 2;
  if (r->problems > 0) return 1;
  if (strict && r->warnings > 0) return 1;
  return 0;
}

/* ------------------------------------------------------------------ */
/* Output                                                              */
/* ------------------------------------------------------------------ */

void skinCheckPrintText(FILE *f, const SkinCheckReport *r, bool quiet) {
  int i, area = -1;
  fprintf(f, "Skin: %s\n", r->path ? r->path : "?");
  if (r->skinName[0] || r->author[0]) {
    fprintf(f, "  \"%s\"%s%s\n", r->skinName[0] ? r->skinName : "(no name)",
            r->author[0] ? " by " : "", r->author);
  }
  for (i = 0; i < r->count; i++) {
    const SkinCheckLine *l = &r->lines[i];
    if (quiet && l->status != SKIN_CHECK_WARNING &&
        l->status != SKIN_CHECK_PROBLEM) {
      continue;
    }
    if (l->area != area) {
      area = l->area;
      fprintf(f, "\n%s\n", skinCheckAreaName(area));
    }
    fprintf(f, "  %-8s  %s: %s\n", skinCheckStatusWord(l->status), l->name,
            l->text);
  }
  fprintf(f,
          "\nSummary: %s; %d supplied, %d fall back to the built-in, %d "
          "warning%s, %d problem%s\n",
          r->kind, r->supplied, r->missing, r->warnings,
          r->warnings == 1 ? "" : "s", r->problems,
          r->problems == 1 ? "" : "s");
}

char *skinCheckJson(const SkinCheckReport *r) {
  cJSON *root = cJSON_CreateObject();
  cJSON *counts, *lines, *sprites;
  char *text;
  int i;
  if (root == NULL) return NULL;
  cJSON_AddStringToObject(root, "path", r->path ? r->path : "");
  cJSON_AddStringToObject(root, "name", r->skinName);
  cJSON_AddStringToObject(root, "author", r->author);
  cJSON_AddStringToObject(root, "kind", r->kind);
  cJSON_AddNumberToObject(root, "exit", skinCheckExitCode(r, false));
  cJSON_AddNumberToObject(root, "exitStrict", skinCheckExitCode(r, true));
  counts = cJSON_AddObjectToObject(root, "counts");
  cJSON_AddNumberToObject(counts, "supplied", r->supplied);
  cJSON_AddNumberToObject(counts, "fallBack", r->missing);
  cJSON_AddNumberToObject(counts, "warnings", r->warnings);
  cJSON_AddNumberToObject(counts, "problems", r->problems);
  lines = cJSON_AddArrayToObject(root, "lines");
  for (i = 0; i < r->count; i++) {
    const SkinCheckLine *l = &r->lines[i];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "area", skinCheckAreaName(l->area));
    cJSON_AddStringToObject(o, "name", l->name);
    cJSON_AddStringToObject(o, "status", skinCheckStatusWord(l->status));
    cJSON_AddNumberToObject(o, "count", l->weight);
    cJSON_AddStringToObject(o, "text", l->text);
    cJSON_AddItemToArray(lines, o);
  }
  sprites = cJSON_AddArrayToObject(root, "sprites");
  for (i = 0; i < r->spriteCount; i++) {
    const SkinCheckSprite *s = &r->sprites[i];
    cJSON *o = cJSON_CreateObject();
    cJSON *dens;
    int n;
    cJSON_AddStringToObject(o, "name", s->name ? s->name : "");
    cJSON_AddNumberToObject(o, "width", s->width);
    cJSON_AddNumberToObject(o, "height", s->height);
    cJSON_AddStringToObject(o, "from", s->from);
    dens = cJSON_AddArrayToObject(o, "sharper");
    for (n = 2; n <= SKIN_DENSITY_MAX; n++) {
      if (s->densities & (1 << n)) {
        cJSON_AddItemToArray(dens, cJSON_CreateNumber(n));
      }
    }
    cJSON_AddItemToArray(sprites, o);
  }
  text = cJSON_Print(root);
  cJSON_Delete(root);
  return text;
}
