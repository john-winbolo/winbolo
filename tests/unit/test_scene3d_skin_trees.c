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
 * A skin's trees (scene3d_skin.c) planted in a forest by
 * the ground builder (scene3d_ground.c), from a provider
 * that serves files the glTF writer made in memory: the
 * built-in trees written out plant the very same forest,
 * the two forms the game makes from a far crown, variants
 * counting round the ones a skin has, a pair or tree_0
 * missing, each limit refusing, the place of a trunk on a
 * planted tree, textured trees in the meshes of their
 * images, and trees kept solid whatever their files say of
 * their images' alpha, and a tree whose whole tree
 * settles into a far crown of every part of it.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_skin.h"

/* The chunk the forest is in, away from the map's edge. */
#define CX 2
#define CY 3
#define X0 (CX * SCENE3D_CHUNK_SQUARES)
#define Y0 (CY * SCENE3D_CHUNK_SQUARES)
#define LIVE (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)

/* ---- the provider ---- */

#define FAKE_FILES 32

typedef struct FakeFile {
    char     name[64];
    uint8_t *data;
    size_t   size;
    int      asked;
    int      notes;
    bool     refused;
    char     reason[256];
    int      remarks;
    int      unused;
} FakeFile;

typedef struct Fake {
    FakeFile file[FAKE_FILES];
    int      count;
    int      notes;
} Fake;

static FakeFile *fakeFind(Fake *f, const char *name, bool add) {
    int i;
    for (i = 0; i < f->count; i++) {
        if (strcmp(f->file[i].name, name) == 0) return &f->file[i];
    }
    if (!add || f->count >= FAKE_FILES) return NULL;
    memset(&f->file[f->count], 0, sizeof(FakeFile));
    snprintf(f->file[f->count].name, sizeof(f->file[0].name), "%s", name);
    return &f->file[f->count++];
}

static bool fakeFetch(void *ctx, const char *name, uint8_t **data,
                      size_t *size) {
    FakeFile *file = fakeFind((Fake *)ctx, name, true);
    if (file == NULL) return false;
    file->asked++;
    if (file->data == NULL) return false;
    *data = (uint8_t *)malloc(file->size);
    if (*data == NULL) return false;
    memcpy(*data, file->data, file->size);
    *size = file->size;
    return true;
}

static void fakeNote(void *ctx, const char *name, const char *reason) {
    Fake *f = (Fake *)ctx;
    FakeFile *file = fakeFind(f, name, true);
    f->notes++;
    if (file != NULL) {
        file->notes++;
        file->refused = reason != NULL;
        snprintf(file->reason, sizeof(file->reason), "%s",
                 reason != NULL ? reason : "");
    }
}

static void fakeRemark(void *ctx, const char *name, const char *what) {
    FakeFile *file = fakeFind((Fake *)ctx, name, true);
    (void)what;
    if (file != NULL) file->remarks++;
}

static void fakeUnused(void *ctx, const char *name, const char *why) {
    FakeFile *file = fakeFind((Fake *)ctx, name, true);
    (void)why;
    if (file != NULL) file->unused++;
}

static void fakeFree(Fake *f) {
    int i;
    for (i = 0; i < f->count; i++) free(f->file[i].data);
    memset(f, 0, sizeof(*f));
}

static Scene3dSkin *skinOf(Fake *f) {
    Scene3dSkinProvider p;
    Scene3dSkin *s = scene3dSkinCreate();
    if (s == NULL) return NULL;
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.note = fakeNote;
    p.remark = fakeRemark;
    p.unused = fakeUnused;
    p.ctx = f;
    scene3dSkinSetProvider(s, &p);
    return s;
}

/* ---- files ---- */

static const char *treeName(int variant, bool crown, char *buf, size_t size) {
    snprintf(buf, size, "3d/tree_%d%s.glb", variant, crown ? "_far" : "");
    return buf;
}

/* Puts m, with image when it is not NULL, in the provider as name. */
static bool put(Fake *f, const char *name, const Scene3dMesh *m,
                const Scene3dGltfImage *image) {
    Scene3dGltfBuffer b;
    FakeFile *file;
    bool ok;
    scene3dGltfBufferInit(&b);
    ok = scene3dGltfWriteImage(&b, m, NULL, "tree", image);
    file = ok ? fakeFind(f, name, true) : NULL;
    ok = file != NULL;
    if (ok) {
        free(file->data);
        file->data = b.data;
        file->size = b.size;
        b.data = NULL;
    }
    scene3dGltfBufferFree(&b);
    return ok;
}

/* The built-in whole tree or far crown of a variant, written as
 * Scene3dExport writes it. */
static bool putBuiltIn(Fake *f, int variant, bool crown) {
    Scene3dGltfModel model;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    Scene3dMesh built;
    char name[64];
    FakeFile *file;
    bool ok;

    memset(&model, 0, sizeof(model));
    memset(&team, 0, sizeof(team));
    model.what = crown ? SCENE3D_GLTF_TREE_FAR : (int)SCENE3D_MODEL_TREE;
    model.param = variant;
    snprintf(model.name, sizeof(model.name), "tree_%d%s", variant,
             crown ? "_far" : "");
    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&built);
    ok = scene3dGltfFindTeam(&team, &built, scene3dGltfModelBuilder, &model,
                             kScene3dGltfTeamColour) &&
         scene3dGltfWrite(&b, &built, &team, model.name);
    file = ok ? fakeFind(f, treeName(variant, crown, name, sizeof(name)), true)
              : NULL;
    ok = file != NULL;
    if (ok) {
        free(file->data);
        file->data = b.data;
        file->size = b.size;
        b.data = NULL;
    }
    scene3dGltfBufferFree(&b);
    scene3dGltfTeamFree(&team);
    scene3dMeshFree(&built);
    return ok;
}

static bool putPair(Fake *f, int variant) {
    return putBuiltIn(f, variant, false) && putBuiltIn(f, variant, true);
}

/* The built-in form `what` of a variant. */
static bool builtForm(Scene3dMesh *out, int what, int variant) {
    scene3dMeshClear(out);
    return scene3dGltfModelBuild(out, what, variant, NULL);
}

/* The same form as the skin gives it. */
static Scene3dSkinFrom skinForm(Scene3dSkin *s, Scene3dMesh *out, int what,
                                int variant) {
    scene3dMeshClear(out);
    return scene3dSkinBuild(s, out, (Scene3dModelKind)what, variant, NULL);
}

static bool meshesEqual(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(Scene3dVertex) * a->vertCount) ==
               0 &&
           memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) ==
               0;
}

/* a and b the same but for how far each vertex sways, which may differ by
 * `sway`: a file's tree marked spare has the mark taken off its sway, and
 * 2 added to a sway and taken off again may round it to the next float. */
static bool meshesClose(const Scene3dMesh *a, const Scene3dMesh *b,
                        float sway) {
    uint32_t i;
    if (a->vertCount != b->vertCount || a->indexCount != b->indexCount ||
        memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) !=
            0) {
        return false;
    }
    for (i = 0; i < a->vertCount; i++) {
        Scene3dVertex va = a->verts[i], vb = b->verts[i];
        if (fabsf(va.tag[1] - vb.tag[1]) > sway) return false;
        va.tag[1] = vb.tag[1] = 0.0f;
        if (memcmp(&va, &vb, sizeof(va)) != 0) return false;
    }
    return true;
}

/* src's triangles repeated `times` times, one copy on another. */
static bool repeated(Scene3dMesh *out, const Scene3dMesh *src, int times) {
    int i;
    scene3dMeshClear(out);
    for (i = 0; i < times; i++) {
        if (!scene3dMeshAppend(out, src, NULL, NULL)) return false;
    }
    return true;
}

static const int kForms[4] = { SCENE3D_MODEL_TREE, SCENE3D_GLTF_TREE_FAR,
                               SCENE3D_GLTF_TREE_FAR_TRUNK,
                               SCENE3D_GLTF_TREE_TOP };

/* ---- a forest ---- */

/* A chunk of live grass with a forest in it big enough to have its edge,
 * the row inside that, the rim of its roof and the middle under the roof, a
 * lone forest square, and a part of it remembered; and a slope. */
static OverviewMap *makeForest(uint8_t **heights) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    scene3dGroundSetDetail(false);
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = X0; x < X0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = Y0; y < Y0 + SCENE3D_CHUNK_SQUARES; y++) {
            bool wood = x >= X0 + 2 && x <= X0 + 13 && y >= Y0 + 2 &&
                        y <= Y0 + 12;
            om->tile[x][y] = wood ? FOREST : GRASS;
            om->flags[x][y] = y >= Y0 + 10 ? 0 : LIVE;
        }
    }
    om->tile[X0][Y0 + 14] = FOREST;
    if (heights != NULL) {
        *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
        if (*heights != NULL) {
            for (x = X0 - 2; x < X0 + SCENE3D_CHUNK_SQUARES + 2; x++) {
                for (y = Y0 - 2; y < Y0 + SCENE3D_CHUNK_SQUARES + 2; y++) {
                    SCENE3D_HEIGHT_AT(*heights, x, y) =
                        (uint8_t)(8 + (x - X0) / 2 + (y - Y0) / 3);
                }
            }
        }
    }
    return om;
}

/* The chunk built with the trees from skin s, or built in for NULL, with
 * images when it is not NULL. */
static bool forestChunk(Scene3dGroundSeen *seen, Scene3dSkin *s,
                        Scene3dMesh *out, Scene3dGroundImages *images,
                        const OverviewMap *om, const uint8_t *heights) {
    scene3dGroundSeenSetModels(seen, s != NULL ? scene3dSkinBuildModel : NULL,
                               s);
    scene3dMeshClear(out);
    return scene3dGroundBuildChunkImages(seen, out, images, om, NULL, heights,
                                         CX, CY,
                                         SCENE3D_GROUND_STYLE_PAINTED);
}

static Scene3dGroundSeen *newSeen(void) {
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    if (seen != NULL) {
        scene3dGroundSeenReset(seen);
        scene3dGroundSeenSetDetail(seen, false);
    }
    return seen;
}

static bool isMaterial(const Scene3dVertex *v, float material) {
    return SCENE3D_VERTEX_NAMED(v) &&
           SCENE3D_VERTEX_MATERIAL(v->tag[0]) == material;
}

static uint32_t trianglesOf(const Scene3dMesh *m, float material) {
    uint32_t t, n = 0;
    for (t = 0; t + 2 < m->indexCount; t += 3) {
        if (isMaterial(&m->verts[m->indices[t]], material)) n++;
    }
    return n;
}

/* ---- the tests ---- */

/* The built-in trees written out as Scene3dExport writes them are the
 * skin's trees, all four variants, and plant the very same forest, byte for
 * byte: flat and on a slope, live and remembered, with no images. A tree as
 * the view draws it falling is the built-in one too. */
int run_scene3d_skin_trees_sample(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dGroundSeen *seen = newSeen();
    uint8_t *heights = NULL;
    OverviewMap *om = makeForest(&heights);
    Scene3dGroundImages images;
    Scene3dMesh got, want;
    int rc = 0, v, k, pass, variants = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    scene3dGroundImagesInit(&images);
    UT_CHECK(seen != NULL && om != NULL && heights != NULL);
    for (v = 0; v < SCENE3D_TREE_VARIANTS; v++) UT_CHECK(putPair(&fake, v));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    UT_CHECK(scene3dSkinTrees(s, &variants) && variants == 4);
    for (v = 0; v < 2 * SCENE3D_TREE_VARIANTS; v++) {
        for (k = 0; k < 4; k++) {
            UT_CHECK(builtForm(&want, kForms[k], v));
            /* The four it gives are its own; the variants past them are
               built in, the same trees. */
            UT_CHECK(skinForm(s, &got, kForms[k], v) ==
                     (v < SCENE3D_TREE_VARIANTS ? SCENE3D_SKIN_SKIN
                                                : SCENE3D_SKIN_BUILT_IN));
            UT_CHECK_MSG(meshesEqual(&got, &want), "variant %d form %d", v, k);
        }
    }
    for (pass = 0; pass < 2; pass++) {
        const uint8_t *h = pass == 0 ? NULL : heights;
        UT_CHECK(forestChunk(seen, NULL, &want, NULL, om, h));
        UT_CHECK(trianglesOf(&want, SCENE3D_MATERIAL_LEAVES) > 0 &&
                 trianglesOf(&want, SCENE3D_MATERIAL_LEAVES_FAR) > 0 &&
                 trianglesOf(&want, SCENE3D_MATERIAL_CANOPY) > 0);
        UT_CHECK(forestChunk(seen, s, &got, &images, om, h));
        UT_CHECK_MSG(images.count == 0, "%d images", images.count);
        UT_CHECK_MSG(meshesEqual(&got, &want), "pass %d", pass);
    }
    for (k = 0; k < fake.count; k++) {
        /* The files it has; the rest were only asked for. */
        if (fake.file[k].data == NULL) continue;
        UT_CHECK_MSG(fake.file[k].notes == 1 && !fake.file[k].refused &&
                         fake.file[k].remarks == 0,
                     "%s", fake.file[k].name);
    }
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dGroundImagesFree(&images);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    free(heights);
    free(seen);
    free(om);
    return rc;
}

/* The crown on a trunk and the crown's top half, made from a far crown: from
 * each built-in crown, that variant's built-in forms vertex for vertex. From
 * a crown set higher, a trunk that rises with it; from one on the ground, no
 * trunk; the top half only what lies at or above the widest ring, or the
 * whole crown where that would cover too little from above. The cover of a
 * built-in crown is its outline's area. */
int run_scene3d_skin_trees_forms(void) {
    Scene3dMesh crown, edge, top, want;
    float lo[3], hi[3];
    uint32_t i, t;
    int rc = 0, v;

    scene3dMeshInit(&crown);
    scene3dMeshInit(&edge);
    scene3dMeshInit(&top);
    scene3dMeshInit(&want);
    for (v = 0; v < SCENE3D_TREE_VARIANTS; v++) {
        UT_CHECK(builtForm(&crown, SCENE3D_GLTF_TREE_FAR, v));
        UT_CHECK(scene3dSkinTreeForms(&edge, &top, &crown, (unsigned)v));
        UT_CHECK(builtForm(&want, SCENE3D_GLTF_TREE_FAR_TRUNK, v));
        UT_CHECK_MSG(meshesEqual(&edge, &want), "edge of %d", v);
        UT_CHECK(builtForm(&want, SCENE3D_GLTF_TREE_TOP, v));
        UT_CHECK_MSG(meshesEqual(&top, &want), "top of %d", v);
    }
    /* The built-in crown of variant 0 is two cones on a pentagon of radius
       0.23: 2.5 r^2 sin 72 degrees. */
    UT_CHECK(builtForm(&crown, SCENE3D_GLTF_TREE_FAR, 0));
    {
        float area = scene3dSkinTreeCover(&crown);
        float exact = 2.5f * 0.23f * 0.23f * sinf(72.0f * 3.14159265f / 180.0f);
        UT_CHECK_MSG(fabsf(area - exact) < 0.02f * exact, "%f against %f",
                     (double)area, (double)exact);
    }

    /* Raised 0.1: the trunk reaches 0.55 * 0.43 / 0.33 up. */
    for (i = 0; i < crown.vertCount; i++) crown.verts[i].pos[1] += 0.1f;
    UT_CHECK(scene3dSkinTreeForms(&edge, &top, &crown, 0));
    UT_CHECK(edge.indexCount == crown.indexCount + 9u);
    UT_CHECK(scene3dMeshBounds(&edge, lo, hi));
    UT_CHECK(lo[1] == 0.0f);
    UT_CHECK(fabsf(edge.verts[0].pos[1] -
                   SCENE3D_TREE_TRUNK_TOP * 0.43f / SCENE3D_TREE_CROWN_FOOT) <
             1e-5f);
    for (t = 0; t < top.indexCount; t++) {
        UT_CHECK(top.verts[top.indices[t]].pos[1] >= 0.6f - 1e-5f);
    }
    UT_CHECK(top.indexCount == 15u);
    /* Set on the ground: no trunk, the crown alone. */
    for (i = 0; i < crown.vertCount; i++) crown.verts[i].pos[1] -= 0.43f;
    UT_CHECK(scene3dSkinTreeForms(&edge, &top, &crown, 0));
    UT_CHECK(meshesEqual(&edge, &crown));
    /* A cone standing on its point, widest at its open top: nothing lies
       above its ring, so the top is the whole crown. */
    {
        static const uint8_t kGreen[4] = { 60, 130, 60, 255 };
        scene3dMeshClear(&crown);
        UT_CHECK(scene3dMeshAddFrustum(&crown, 0.0f, 0.0f, 0.33f, 0.73f, 0.0f,
                                       0.23f, 5, 0.0f, kGreen, 0));
        UT_CHECK(scene3dSkinTreeForms(&edge, &top, &crown, 0));
        UT_CHECK(meshesEqual(&top, &crown));
    }
    /* An empty crown makes nothing. */
    scene3dMeshClear(&crown);
    UT_CHECK(!scene3dSkinTreeForms(&edge, &top, &crown, 0));
done:
    scene3dMeshFree(&crown);
    scene3dMeshFree(&edge);
    scene3dMeshFree(&top);
    scene3dMeshFree(&want);
    return rc;
}

/* A skin that gives some variants and not others, one past the built-in
 * four: each variant it gives is its own in all four forms, the forms made
 * from that variant's crown, and each it does not is built in; the forests
 * pick among as many as its highest, and never fewer than four. */
int run_scene3d_skin_trees_wrap(void) {
    static const int kSets[5][3] = {
        { 1, 0, 0 }, { 2, 0, 2 }, { 2, 1, 3 }, { 1, 5, 0 }, { 2, 2, 9 }
    };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, want;
    int rc = 0, set, v, k, i, variants;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    for (set = 0; set < 5; set++) {
        int count = kSets[set][0], highest = 0;
        uint32_t given = 0u, told = 0u;
        fakeFree(&fake);
        for (i = 0; i < count; i++) {
            UT_CHECK(putPair(&fake, kSets[set][1 + i]));
            given |= 1u << kSets[set][1 + i];
            if (kSets[set][1 + i] + 1 > highest) highest = kSets[set][1 + i] + 1;
        }
        scene3dSkinDestroy(s);
        s = skinOf(&fake);
        UT_CHECK(s != NULL);
        if (highest < SCENE3D_TREE_VARIANTS) highest = SCENE3D_TREE_VARIANTS;
        UT_CHECK_MSG(scene3dSkinTrees(s, &variants) && variants == highest,
                     "set %d: %d variants", set, variants);
        UT_CHECK(scene3dSkinTreeSlots(s, &told) == highest && told == given);
        for (v = 0; v < SCENE3D_TREE_SLOTS; v++) {
            bool own = ((given >> v) & 1u) != 0u;
            for (k = 0; k < 4; k++) {
                UT_CHECK(builtForm(&want, kForms[k], v));
                UT_CHECK_MSG(skinForm(s, &got, kForms[k], v) ==
                                 (own ? SCENE3D_SKIN_SKIN
                                      : SCENE3D_SKIN_BUILT_IN),
                             "set %d variant %d form %d", set, v, k);
                UT_CHECK_MSG(meshesEqual(&got, &want),
                             "set %d variant %d form %d", set, v, k);
            }
        }
    }
    /* None: the built-in four. */
    fakeFree(&fake);
    scene3dSkinDestroy(s);
    s = skinOf(&fake);
    UT_CHECK(!scene3dSkinTrees(s, &variants) && variants == 0);
    UT_CHECK(scene3dSkinTreeSlots(s, NULL) == SCENE3D_TREE_VARIANTS);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* A far crown with no whole tree beside it is refused, once, and its
 * variant built in, while the next variant the skin gives is its own; a
 * whole tree with no far crown is its own, its far crown made from it; and
 * a skin with no tree builds the built-in forest with nothing told. */
int run_scene3d_skin_trees_missing(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dGroundSeen *seen = newSeen();
    OverviewMap *om = makeForest(NULL);
    Scene3dMesh got, want;
    char name[64];
    FakeFile *told;
    uint32_t given;
    int rc = 0, c, v, k;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(seen != NULL && om != NULL);
    for (c = 0; c < 3; c++) {
        fakeFree(&fake);
        if (c == 0) {
            UT_CHECK(putBuiltIn(&fake, 0, true) && putPair(&fake, 1));
        } else if (c == 1) {
            UT_CHECK(putBuiltIn(&fake, 0, false));
        }
        scene3dSkinDestroy(s);
        s = skinOf(&fake);
        UT_CHECK(s != NULL);
        given = 0u;
        UT_CHECK(scene3dSkinTreeSlots(s, &given) == SCENE3D_TREE_VARIANTS);
        UT_CHECK_MSG(given == (c == 0 ? 2u : c == 1 ? 1u : 0u), "case %d: %u",
                     c, (unsigned)given);
        for (v = 0; v < SCENE3D_TREE_VARIANTS; v++) {
            for (k = 0; k < 4; k++) {
                Scene3dSkinFrom from = skinForm(s, &got, kForms[k], v);
                UT_CHECK(from == (((given >> v) & 1u) ? SCENE3D_SKIN_SKIN
                                                      : SCENE3D_SKIN_BUILT_IN));
                UT_CHECK(builtForm(&want, kForms[k], v));
                if (c == 1 && v == 0 && k > 0) {
                    /* The crown and its forms from the whole tree. */
                    UT_CHECK(got.vertCount >= want.vertCount);
                } else {
                    UT_CHECK_MSG(meshesEqual(&got, &want), "case %d %d %d", c,
                                 v, k);
                }
            }
        }
        {
            int refused = 0;
            for (k = 0; k < fake.count; k++) refused += fake.file[k].refused;
            UT_CHECK_MSG(refused == (c == 0 ? 1 : 0), "case %d: %d refused", c,
                         refused);
        }
        if (c == 0) {
            told = fakeFind(&fake, treeName(0, true, name, 64), false);
            UT_CHECK(told != NULL && told->notes == 1 && told->refused);
            UT_CHECK(strstr(told->reason, "is drawn built in") != NULL);
        }
        if (c == 2) {
            UT_CHECK(forestChunk(seen, NULL, &want, NULL, om, NULL));
            UT_CHECK(forestChunk(seen, s, &got, NULL, om, NULL));
            UT_CHECK(meshesEqual(&got, &want));
        }
    }
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    free(seen);
    free(om);
    return rc;
}

/* Puts the built-in pair of variant 0 and a crown or whole tree of its own
 * in place of one of them; true where the file is taken. The file put is in
 * *file. */
static bool trySkin(Fake *fake, const Scene3dMesh *m, bool crown,
                    Scene3dSkin **s, FakeFile **file) {
    char name[64];
    fakeFree(fake);
    if (!putPair(fake, 0) ||
        !put(fake, treeName(0, crown, name, sizeof(name)), m, NULL)) {
        return false;
    }
    *file = fakeFind(fake, name, false);
    scene3dSkinDestroy(*s);
    *s = skinOf(fake);
    /* Read first: the file is refused, or not, as the trees are read. */
    return *s != NULL && scene3dSkinTrees(*s, NULL) && !(*file)->refused;
}

/* A crown of two upright boards crossed, as wide, deep and tall as the
 * built-in crown of variant 0, which covers nothing seen from above. */
static bool crossedBoards(Scene3dMesh *out) {
    static const uint8_t kGreen[4] = { 60, 130, 60, 255 };
    float a[3] = { -0.23f, 0.33f, 0.0f }, b[3] = { 0.23f, 0.33f, 0.0f };
    float c[3] = { 0.23f, 0.73f, 0.0f }, d[3] = { -0.23f, 0.73f, 0.0f };
    float e[3] = { 0.0f, 0.33f, -0.23f }, f[3] = { 0.0f, 0.33f, 0.23f };
    float g[3] = { 0.0f, 0.73f, 0.23f }, h[3] = { 0.0f, 0.73f, -0.23f };
    uint32_t i;
    scene3dMeshClear(out);
    if (!scene3dMeshAddQuad(out, a, b, c, d, NULL, kGreen) ||
        !scene3dMeshAddQuad(out, e, f, g, h, NULL, kGreen)) {
        return false;
    }
    for (i = 0; i < out->vertCount; i++) {
        out->verts[i].tag[0] = SCENE3D_MATERIAL_LEAVES_FAR;
        out->verts[i].tag[1] = 0.5f;
    }
    return true;
}

static int remarksOn(Fake *fake, int variant, bool crown) {
    char name[64];
    FakeFile *file = fakeFind(fake, treeName(variant, crown, name, 64), false);
    return file != NULL ? file->remarks : -1;
}

/* Too many triangles in a whole tree and in a far crown, a crown or a whole
 * tree that covers too little from above (crossed boards, and a round crown
 * drawn smaller), each refused with its reason; one
 * a little smaller, and the most triangles allowed, taken. See-through
 * vertices and a see-through image made solid, and a crown's parts named
 * leaves and a whole tree's named leaves_far taken as the other, each
 * remarked on once. */
int run_scene3d_skin_trees_limits(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh m, part, got;
    Scene3dGltfImage image;
    Scene3dSkinImage given;
    FakeFile *file = NULL;
    uint32_t i;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    memset(&image, 0, sizeof(image));
    scene3dMeshInit(&m);
    scene3dMeshInit(&part);
    scene3dMeshInit(&got);

    /* Triangles: the whole tree drawn eight times over is 264, over 256;
       the crown thirteen times over is 130, over 128. Seven and twelve
       times over are taken. */
    UT_CHECK(builtForm(&part, SCENE3D_MODEL_TREE, 0));
    UT_CHECK(repeated(&m, &part, 8));
    UT_CHECK(m.indexCount / 3u > SCENE3D_SKIN_TREE_TRIS_MAX);
    UT_CHECK(!trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(file->refused && strstr(file->reason, "triangles") != NULL);
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(repeated(&m, &part, 7));
    UT_CHECK(trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(builtForm(&part, SCENE3D_GLTF_TREE_FAR, 0));
    UT_CHECK(repeated(&m, &part, 13));
    UT_CHECK(m.indexCount / 3u > SCENE3D_SKIN_TREE_CROWN_TRIS_MAX);
    UT_CHECK(!trySkin(&fake, &m, true, &s, &file));
    UT_CHECK(file->refused && strstr(file->reason, "triangles") != NULL);
    UT_CHECK(repeated(&m, &part, 12));
    UT_CHECK(trySkin(&fake, &m, true, &s, &file));

    /* Cover: crossed boards pass the size check and cover nothing. */
    UT_CHECK(crossedBoards(&m));
    UT_CHECK(scene3dGltfSizeCheck(&m, SCENE3D_GLTF_TREE_FAR, 0, NULL));
    UT_CHECK(scene3dSkinTreeCover(&m) == 0.0f);
    UT_CHECK(!trySkin(&fake, &m, true, &s, &file));
    UT_CHECK(file->refused && strstr(file->reason, "covers") != NULL);
    /* Its whole tree is still the skin's, and the far crown made from it. */
    UT_CHECK(skinForm(s, &got, SCENE3D_GLTF_TREE_FAR, 0) == SCENE3D_SKIN_SKIN);
    /* A whole tree of a trunk and the boards. */
    UT_CHECK(builtForm(&m, SCENE3D_GLTF_TREE_FAR_TRUNK, 0));
    m.vertCount = 3 * 3;
    m.indexCount = 3 * 3;
    UT_CHECK(crossedBoards(&part));
    UT_CHECK(scene3dMeshAppend(&m, &part, NULL, NULL));
    UT_CHECK(!trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(file->refused && strstr(file->reason, "covers") != NULL);
    /* The round crown drawn 0.92 as wide covers 85% and is taken; 0.85 as
       wide covers 72% and is not. */
    UT_CHECK(builtForm(&part, SCENE3D_GLTF_TREE_FAR, 0));
    scene3dMeshClear(&m);
    UT_CHECK(scene3dMeshAppend(&m, &part, NULL, NULL));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].pos[0] *= 0.92f;
        m.verts[i].pos[2] *= 0.92f;
    }
    UT_CHECK(trySkin(&fake, &m, true, &s, &file));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].pos[0] *= 0.85f / 0.92f;
        m.verts[i].pos[2] *= 0.85f / 0.92f;
    }
    UT_CHECK(!trySkin(&fake, &m, true, &s, &file));
    UT_CHECK(file->refused && strstr(file->reason, "covers") != NULL);

    /* See-through vertices are drawn solid. */
    UT_CHECK(builtForm(&m, SCENE3D_MODEL_TREE, 0));
    for (i = 0; i < m.vertCount; i += 2) m.verts[i].rgba[3] = 100;
    UT_CHECK(trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_SKIN);
    for (i = 0; i < got.vertCount; i++) UT_CHECK(got.verts[i].rgba[3] == 255);
    /* A variant the skin does not give is built in. */
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 2) == SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(remarksOn(&fake, 0, false) == 1);
    UT_CHECK(remarksOn(&fake, 0, true) == 0);

    /* A see-through image is drawn solid. */
    UT_CHECK(builtForm(&m, SCENE3D_MODEL_TREE, 0));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].uv[0] = m.verts[i].pos[0] + 1.0f;
        m.verts[i].uv[1] = m.verts[i].pos[2] + 1.0f;
    }
    image.width = image.height = 8;
    image.rgba = (uint8_t *)malloc(8u * 8u * 4u);
    UT_CHECK(image.rgba != NULL);
    for (i = 0; i < 8u * 8u * 4u; i++) image.rgba[i] = (uint8_t)(i * 7u);
    fakeFree(&fake);
    UT_CHECK(putBuiltIn(&fake, 0, true));
    UT_CHECK(put(&fake, "3d/tree_0.glb", &m, &image));
    scene3dSkinDestroy(s);
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TREE, 0, NULL,
                                   &given) == SCENE3D_SKIN_SKIN);
    UT_CHECK(given.id != 0 && given.rgba != NULL && given.width == 8);
    for (i = 0; i < 8u * 8u; i++) UT_CHECK(given.rgba[i * 4u + 3u] == 255);
    UT_CHECK(given.rgba[0] == image.rgba[0] && given.rgba[5] == image.rgba[5]);
    UT_CHECK(remarksOn(&fake, 0, false) == 1);

    /* A crown whose parts are named leaves, and a whole tree whose parts are
       named leaves_far: each the other, remarked on once. */
    UT_CHECK(builtForm(&m, SCENE3D_GLTF_TREE_FAR, 0));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].tag[0] = SCENE3D_MATERIAL_LEAVES;
    }
    UT_CHECK(trySkin(&fake, &m, true, &s, &file));
    UT_CHECK(skinForm(s, &got, SCENE3D_GLTF_TREE_FAR, 0) == SCENE3D_SKIN_SKIN);
    UT_CHECK(builtForm(&part, SCENE3D_GLTF_TREE_FAR, 0));
    UT_CHECK(meshesEqual(&got, &part));
    UT_CHECK(file->remarks == 1);
    UT_CHECK(builtForm(&m, SCENE3D_MODEL_TREE, 0));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].tag[0] = SCENE3D_MATERIAL_LEAVES_FAR;
    }
    UT_CHECK(trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_SKIN);
    UT_CHECK(builtForm(&part, SCENE3D_MODEL_TREE, 0));
    UT_CHECK(meshesEqual(&got, &part));
    UT_CHECK(file->remarks == 1);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dGltfImageFree(&image);
    scene3dMeshFree(&m);
    scene3dMeshFree(&part);
    scene3dMeshFree(&got);
    return rc;
}

/* Where a planted tree's trunk is (SCENE3D_LEAF_ANCHOR) is on every vertex
 * of every whole tree in the forest, once: a whole tree whose file already
 * says a place for its trunk, and marks itself spare, plants the forest the
 * built-in does, its sways to within a millionth of a square (the mark taken
 * off rounds), and the skin gives that tree with neither. A
 * whole tree with a plain trunk part plants it as leaves that sway by their
 * height, each with the place of its trunk. */
int run_scene3d_skin_trees_anchors(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dGroundSeen *seen = newSeen();
    OverviewMap *om = makeForest(NULL);
    Scene3dMesh m, got, want;
    FakeFile *file = NULL;
    uint32_t i, leaves = 0;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&m);
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(seen != NULL && om != NULL);
    UT_CHECK(builtForm(&m, SCENE3D_MODEL_TREE, 0));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].tag[0] += SCENE3D_LEAF_ANCHOR(0.2f, -0.1f);
        m.verts[i].tag[1] += SCENE3D_CARRY_SPARE;
    }
    UT_CHECK(trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_SKIN);
    UT_CHECK(builtForm(&want, SCENE3D_MODEL_TREE, 0));
    UT_CHECK(meshesClose(&got, &want, 1e-6f));
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK(got.verts[i].tag[0] == SCENE3D_MATERIAL_LEAVES);
    }
    /* With one variant, every tree of the forest is variant 0. */
    UT_CHECK(forestChunk(seen, s, &got, NULL, om, NULL));
    for (i = 0; i < got.vertCount; i++) {
        const Scene3dVertex *v = &got.verts[i];
        if (!isMaterial(v, SCENE3D_MATERIAL_LEAVES)) continue;
        leaves++;
        UT_CHECK(v->tag[0] > SCENE3D_MATERIAL_LEAVES);
        UT_CHECK(v->tag[0] - SCENE3D_MATERIAL_LEAVES <
                 SCENE3D_LEAF_ANCHOR(0.49f, 0.49f) + 1.0f);
    }
    UT_CHECK(leaves > 0);

    /* The same forest as the built-in pair of variant 0 alone plants. */
    fakeFree(&fake);
    UT_CHECK(putPair(&fake, 0));
    scene3dSkinDestroy(s);
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    UT_CHECK(forestChunk(seen, s, &want, NULL, om, NULL));
    UT_CHECK(trySkin(&fake, &m, false, &s, &file));
    UT_CHECK(forestChunk(seen, s, &got, NULL, om, NULL));
    UT_CHECK(meshesClose(&got, &want, 1e-6f));

    /* A plain trunk: a box with no tag, under the built-in crown. */
    {
        static const uint8_t kBark[4] = { 90, 60, 40, 255 };
        const float lo[3] = { -0.03f, 0.0f, -0.03f };
        const float hi[3] = { 0.03f, 0.40f, 0.03f };
        Scene3dMesh crown;
        uint32_t from;
        scene3dMeshInit(&crown);
        scene3dMeshClear(&m);
        UT_CHECK(scene3dMeshAddBox(&m, lo, hi, kBark,
                                   SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN));
        from = m.vertCount;
        UT_CHECK(builtForm(&crown, SCENE3D_MODEL_TREE, 0));
        UT_CHECK(scene3dMeshAppend(&m, &crown, NULL, NULL));
        scene3dMeshFree(&crown);
        UT_CHECK(!SCENE3D_VERTEX_NAMED(&m.verts[0]));
        UT_CHECK(trySkin(&fake, &m, false, &s, &file));
        UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_SKIN);
        for (i = 0; i < from; i++) {
            const Scene3dVertex *v = &got.verts[i];
            float up = (v->pos[1] - 0.08f) / 0.72f;
            if (up < 0.0f) up = 0.0f;
            UT_CHECK(v->tag[0] == SCENE3D_MATERIAL_LEAVES);
            UT_CHECK(fabsf(v->tag[1] - up * sqrtf(up)) < 1e-6f);
            UT_CHECK(fabsf(v->normal[0] * v->normal[0] +
                           v->normal[1] * v->normal[1] +
                           v->normal[2] * v->normal[2] - 1.0f) < 1e-5f);
        }
        UT_CHECK(forestChunk(seen, s, &got, NULL, om, NULL));
        leaves = 0;
        for (i = 0; i < got.vertCount; i++) {
            const Scene3dVertex *v = &got.verts[i];
            if (SCENE3D_VERTEX_NAMED(v) &&
                SCENE3D_VERTEX_MATERIAL(v->tag[0]) ==
                    SCENE3D_MATERIAL_LEAVES) {
                leaves++;
                UT_CHECK(v->tag[0] >= SCENE3D_LEAF_ANCHOR_STEP);
            }
        }
        UT_CHECK(leaves > 0);
    }
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&m);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    free(seen);
    free(om);
    return rc;
}

typedef struct GroundTri {
    Scene3dVertex v[3];
} GroundTri;

static int triCompare(const void *a, const void *b) {
    return memcmp(a, b, sizeof(GroundTri));
}

static void addTris(GroundTri *list, uint32_t *count, const Scene3dMesh *m) {
    uint32_t t;
    int k;
    for (t = 0; t + 2 < m->indexCount; t += 3) {
        GroundTri *tri = &list[(*count)++];
        for (k = 0; k < 3; k++) {
            tri->v[k] = m->verts[m->indices[t + (uint32_t)k]];
            tri->v[k].uv[0] = tri->v[k].uv[1] = 0.0f;
        }
    }
}

/* Whether the chunk's own mesh and its images' meshes hold, between them,
 * exactly the triangles of want, the same in all but texture
 * coordinates. */
static bool sameTriangles(const Scene3dMesh *own,
                          const Scene3dGroundImages *images,
                          const Scene3dMesh *want) {
    uint32_t got = 0, wanted = 0, total = own->indexCount / 3;
    GroundTri *a, *b;
    bool same;
    int i;
    for (i = 0; i < images->count; i++) total += images->mesh[i].indexCount / 3;
    if (total != want->indexCount / 3) return false;
    a = (GroundTri *)malloc(sizeof(GroundTri) * (total > 0 ? total : 1));
    b = (GroundTri *)malloc(sizeof(GroundTri) * (total > 0 ? total : 1));
    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        return false;
    }
    addTris(a, &got, own);
    for (i = 0; i < images->count; i++) addTris(a, &got, &images->mesh[i]);
    addTris(b, &wanted, want);
    qsort(a, got, sizeof(GroundTri), triCompare);
    qsort(b, wanted, sizeof(GroundTri), triCompare);
    same = got == wanted && memcmp(a, b, sizeof(GroundTri) * got) == 0;
    free(a);
    free(b);
    return same;
}

/* Whether any vertex of material in m has texture coordinates, and whether
 * all do. */
static void uvOf(const Scene3dMesh *m, float material, bool *any, bool *all) {
    uint32_t i;
    *any = false;
    *all = true;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        bool has = v->uv[0] != SCENE3D_UV_NONE;
        if (!isMaterial(v, material)) continue;
        *any = *any || has;
        *all = *all && has;
    }
}

/* Puts every built-in variant's pair with every vertex given texture
 * coordinates, each whole tree an 8 by 8 image, and each crown that image
 * (same) or another. */
static bool putTextured(Fake *f, bool same) {
    Scene3dGltfImage image;
    Scene3dMesh m;
    uint32_t i;
    bool ok = true;
    int k;
    fakeFree(f);
    scene3dMeshInit(&m);
    image.width = image.height = 8;
    image.rgba = (uint8_t *)malloc(8u * 8u * 4u);
    if (image.rgba == NULL) return false;
    /* Every variant, so that no tree of the forest is built in. */
    for (k = 0; ok && k < 2 * SCENE3D_TREE_VARIANTS; k++) {
        bool crown = (k & 1) != 0;
        char name[32];
        for (i = 0; i < 8u * 8u * 4u; i++) {
            image.rgba[i] = (uint8_t)(i * 13u + (crown && !same ? 1u : 0u));
            if (i % 4u == 3u) image.rgba[i] = 255;
        }
        ok = builtForm(&m, crown ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE,
                       k / 2);
        for (i = 0; ok && i < m.vertCount; i++) {
            m.verts[i].uv[0] = m.verts[i].pos[0] + 1.0f;
            m.verts[i].uv[1] = m.verts[i].pos[1] + 1.0f;
        }
        snprintf(name, sizeof(name), "3d/tree_%d%s.glb", k / 2,
                 crown ? "_far" : "");
        ok = ok && put(f, name, &m, &image);
    }
    scene3dGltfImageFree(&image);
    scene3dMeshFree(&m);
    return ok;
}

/* Textured trees go in the mesh of the whole tree's image, every form of
 * them, the whole tree and its crown in one mesh, so that it has the detail
 * a chunk's mesh has; the chunk's own mesh keeps only the shade under the
 * roof. The crown keeps its coordinates where its image is the whole tree's
 * and has none where it is another, which the provider is told once. With
 * no images asked for, everything is in the chunk's mesh with no
 * coordinates. Either way the triangles are the forest's. */
int run_scene3d_skin_trees_images(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dGroundSeen *seen = newSeen();
    OverviewMap *om = makeForest(NULL);
    Scene3dGroundImages images;
    Scene3dMesh own, all;
    Scene3dSkinImage given;
    bool any, every;
    int rc = 0, pass;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&own);
    scene3dMeshInit(&all);
    scene3dGroundImagesInit(&images);
    UT_CHECK(seen != NULL && om != NULL);
    for (pass = 0; pass < 2; pass++) {
        const Scene3dMesh *trees;
        UT_CHECK(putTextured(&fake, pass == 0));
        scene3dSkinDestroy(s);
        s = skinOf(&fake);
        UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
        UT_CHECK(forestChunk(seen, s, &all, NULL, om, NULL));
        UT_CHECK(forestChunk(seen, s, &own, &images, om, NULL));
        UT_CHECK_MSG(images.count == 1, "%d images", images.count);
        trees = &images.mesh[0];
        UT_CHECK(scene3dSkinImageOf(s, images.image[0], &given));
        UT_CHECK(given.width == 8 && given.height == 8);
        UT_CHECK(trianglesOf(&own, SCENE3D_MATERIAL_LEAVES) == 0 &&
                 trianglesOf(&own, SCENE3D_MATERIAL_LEAVES_FAR) == 0);
        UT_CHECK(trianglesOf(trees, SCENE3D_MATERIAL_LEAVES) > 0 &&
                 trianglesOf(trees, SCENE3D_MATERIAL_LEAVES_FAR) > 0 &&
                 trianglesOf(trees, SCENE3D_MATERIAL_CANOPY) > 0);
        UT_CHECK(sameTriangles(&own, &images, &all));
        uvOf(trees, SCENE3D_MATERIAL_LEAVES, &any, &every);
        UT_CHECK(any && every);
        uvOf(trees, SCENE3D_MATERIAL_LEAVES_FAR, &any, &every);
        /* The trunk under an edge crown has none of its own. */
        UT_CHECK_MSG(any == (pass == 0), "pass %d", pass);
        UT_CHECK(fakeFind(&fake, "3d/tree_0_far.glb", false)->unused ==
                 (pass == 0 ? 0 : 1));
        uvOf(&all, SCENE3D_MATERIAL_LEAVES, &any, &every);
        UT_CHECK(!any);
    }
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dGroundImagesFree(&images);
    scene3dMeshFree(&own);
    scene3dMeshFree(&all);
    free(seen);
    free(om);
    return rc;
}

/* Variant 0's pair, every vertex a plain part with texture coordinates whose
 * image's alpha is blended (whole tree) or cuts it (far crown), with an
 * image whose pixels are half see-through. */
static bool putSeeThrough(Fake *f) {
    Scene3dGltfImage image;
    Scene3dMesh m;
    uint32_t i;
    bool ok = true;
    int k;
    fakeFree(f);
    scene3dMeshInit(&m);
    image.width = image.height = 8;
    image.rgba = (uint8_t *)malloc(8u * 8u * 4u);
    if (image.rgba == NULL) return false;
    for (i = 0; i < 8u * 8u * 4u; i++) {
        image.rgba[i] = (uint8_t)(i % 4u == 3u ? 100u + i : i * 5u);
    }
    for (k = 0; ok && k < 2; k++) {
        ok = builtForm(&m, k == 0 ? SCENE3D_MODEL_TREE : SCENE3D_GLTF_TREE_FAR,
                       0);
        for (i = 0; ok && i < m.vertCount; i++) {
            Scene3dVertex *v = &m.verts[i];
            float len = sqrtf(v->normal[0] * v->normal[0] +
                              v->normal[1] * v->normal[1] +
                              v->normal[2] * v->normal[2]);
            int c;
            for (c = 0; c < 3; c++) {
                v->normal[c] = len > 0.0f ? v->normal[c] / len : 0.0f;
            }
            if (len == 0.0f) v->normal[1] = 1.0f;
            v->tag[0] = SCENE3D_TAG_NONE;
            v->tag[1] = k == 0 ? SCENE3D_IMAGE_ALPHA_BLEND
                               : SCENE3D_IMAGE_ALPHA_CUT + 0.5f;
            v->uv[0] = v->pos[0] + 1.0f;
            v->uv[1] = v->pos[1] + 1.0f;
        }
        ok = ok && put(f, k == 0 ? "3d/tree_0.glb" : "3d/tree_0_far.glb", &m,
                       &image);
    }
    scene3dGltfImageFree(&image);
    scene3dMeshFree(&m);
    return ok;
}

/* A tree whose file says its image's alpha is blended or cuts it is drawn
 * solid all the same, so a forest never shows what is in it: every vertex
 * of every form is solid, says nothing of its image's alpha and sways, and
 * its image is made solid, which the provider is told. */
int run_scene3d_skin_trees_image_alpha(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinImage image;
    Scene3dMesh got;
    int rc = 0, form;
    uint32_t i;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    UT_CHECK(putSeeThrough(&fake));
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
    for (form = 0; form < 4; form++) {
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildImage(s, &got, (Scene3dModelKind)kForms[form],
                                       0, NULL, &image) == SCENE3D_SKIN_SKIN);
        UT_CHECK(got.vertCount > 0);
        for (i = 0; i < got.vertCount; i++) {
            const Scene3dVertex *v = &got.verts[i];
            UT_CHECK_MSG(v->rgba[3] == 255 && !scene3dVertexSeeThrough(v) &&
                             scene3dVertexImageAlpha(v) == 0.0f &&
                             SCENE3D_VERTEX_NAMED(v),
                         "form %d vertex %u", form, i);
        }
        if (form == 0) {
            UT_CHECK(image.rgba != NULL);
            for (i = 0; i < (uint32_t)(image.width * image.height); i++) {
                UT_CHECK(image.rgba[i * 4u + 3u] == 255);
            }
        }
    }
    UT_CHECK(fakeFind(&fake, "3d/tree_0.glb", false)->remarks >= 1);
    UT_CHECK(!fakeFind(&fake, "3d/tree_0.glb", false)->refused);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* ---- colour classes and the trees each variant is filled with ---- */

/* Writes the built-in whole tree of variant 0 with every part named for
 * the leafdark class, all white, as tree_0.glb, and its far crown as it is. */
static bool putClassTree(Fake *f) {
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    Scene3dMesh m;
    const char *words[1] = { "leafdark" };
    int32_t *vertWord;
    FakeFile *file;
    uint32_t i;
    bool ok;
    scene3dMeshInit(&m);
    scene3dGltfBufferInit(&b);
    memset(&team, 0, sizeof(team));
    ok = builtForm(&m, SCENE3D_MODEL_TREE, 0) && putBuiltIn(f, 0, true);
    vertWord = (int32_t *)calloc(m.vertCount > 0 ? m.vertCount : 1,
                                 sizeof(int32_t));
    team.vertShade = (int8_t *)malloc(m.vertCount > 0 ? m.vertCount : 1);
    ok = ok && vertWord != NULL && team.vertShade != NULL;
    if (ok) {
        memset(team.vertShade, -1, m.vertCount);
        for (i = 0; i < m.vertCount; i++) {
            memset(m.verts[i].rgba, 255, 4);
        }
        team.vertCount = m.vertCount;
        team.vertWord = vertWord;
        team.words = words;
        ok = scene3dGltfWrite(&b, &m, &team, "tree");
    }
    file = ok ? fakeFind(f, "3d/tree_0.glb", true) : NULL;
    ok = file != NULL;
    if (ok) {
        free(file->data);
        file->data = b.data;
        file->size = b.size;
        b.data = NULL;
    }
    free(vertWord);
    free(team.vertShade);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&m);
    return ok;
}

/* A tree's part named for a colour class takes the palette's colour of
 * that name, and another when the skin is given another palette. */
int run_scene3d_skin_trees_classes(void) {
    static const uint8_t kDark[3] = { 10, 200, 30 };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dPalette pal;
    Scene3dMesh got;
    uint32_t i;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    UT_CHECK(putClassTree(&fake));
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_SKIN);
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK(memcmp(got.verts[i].rgba,
                        kScene3dPaletteBuiltIn.colour[SCENE3D_PALI_LEAF_DARK],
                        3) == 0);
    }
    scene3dPaletteBuiltIn(&pal);
    memcpy(pal.colour[SCENE3D_PALI_LEAF_DARK], kDark, 3);
    scene3dSkinSetPalette(s, &pal);
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 0) == SCENE3D_SKIN_SKIN);
    UT_CHECK(got.vertCount > 0);
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK_MSG(memcmp(got.verts[i].rgba, kDark, 3) == 0, "%u: %u %u %u",
                     (unsigned)i, got.verts[i].rgba[0], got.verts[i].rgba[1],
                     got.verts[i].rgba[2]);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* A skin that gives two of its trees in the miniature look: the forest has
 * the skin's two and firs for the rest, built neither as the miniature look's
 * own forest nor with the round trees for the rest (Trees=Plain); the
 * miniature look's fir of each variant stands inside what a tree file may
 * be, with no more triangles than one may have. */
int run_scene3d_ground_tree_fill(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dGroundSeen *seen = newSeen();
    OverviewMap *om = makeForest(NULL);
    Scene3dMesh own, firs, round, m;
    int rc = 0, v;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&own);
    scene3dMeshInit(&firs);
    scene3dMeshInit(&round);
    scene3dMeshInit(&m);
    UT_CHECK(seen != NULL && om != NULL);
    for (v = 0; v < SCENE3D_TREE_SLOTS; v++) {
        int form;
        for (form = 0; form < 2; form++) {
            const char *why = NULL;
            scene3dMeshClear(&m);
            UT_CHECK(scene3dGroundFirTree(&m, v, form, NULL));
            UT_CHECK(m.indexCount / 3u <=
                     (form == 0 ? SCENE3D_SKIN_TREE_TRIS_MAX
                                : SCENE3D_SKIN_TREE_CROWN_TRIS_MAX));
            UT_CHECK_MSG(scene3dGltfSizeCheck(&m,
                                              form == 0 ? (int)SCENE3D_MODEL_TREE
                                                        : SCENE3D_GLTF_TREE_FAR,
                                              v, &why),
                         "variant %d form %d: %s", v, form, why);
        }
    }
    /* The built-in round trees a little narrower, so that the ground does
       not take them for its own. */
    for (v = 0; v < 4; v++) {
        int k;
        uint32_t i;
        char name[64];
        if (v != 0 && v != 2) continue;
        for (k = 0; k < 2; k++) {
            UT_CHECK(builtForm(&m, k == 0 ? SCENE3D_MODEL_TREE
                                          : SCENE3D_GLTF_TREE_FAR, v));
            for (i = 0; i < m.vertCount; i++) {
                m.verts[i].pos[0] *= 0.95f;
                m.verts[i].pos[2] *= 0.95f;
            }
            UT_CHECK(put(&fake, treeName(v, k == 1, name, sizeof(name)), &m,
                         NULL));
        }
    }
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTreeSlots(s, NULL) == 4);
    UT_CHECK(scene3dGroundSeenSetMiniature(seen, true));
    UT_CHECK(forestChunk(seen, NULL, &own, NULL, om, NULL));
    UT_CHECK(forestChunk(seen, s, &firs, NULL, om, NULL));
    scene3dGroundSeenSetTrees(seen, SCENE3D_TREES_PLAIN, 4);
    UT_CHECK(forestChunk(seen, s, &round, NULL, om, NULL));
    UT_CHECK(!meshesEqual(&firs, &own));
    UT_CHECK(!meshesEqual(&firs, &round));
    /* The firs are finer than the round trees they stand in for. */
    UT_CHECK_MSG(firs.indexCount > round.indexCount, "%u and %u",
                 (unsigned)firs.indexCount, (unsigned)round.indexCount);
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&own);
    scene3dMeshFree(&firs);
    scene3dMeshFree(&round);
    scene3dMeshFree(&m);
    free(seen);
    free(om);
    return rc;
}

/* The lowest point of m that a triangle uses. */
static float lowest(const Scene3dMesh *m) {
    float y = 1e9f;
    uint32_t k;
    for (k = 0; k < m->indexCount; k++) {
        y = fminf(y, m->verts[m->indices[k]].pos[1]);
    }
    return y;
}

/* Whether every vertex of m carries SCENE3D_CARRY_SETTLE (all), or none
 * does (!all). */
static bool settled(const Scene3dMesh *m, bool all) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        bool marked = m->verts[i].tag[1] > SCENE3D_CARRY_SETTLE - 0.5f;
        if (marked != all) return false;
    }
    return m->vertCount > 0;
}

/* The miniature look's firs and broadleaves keep their whole outline from
 * far off: each far crown reaches the ground on its trunk and reaches nearly
 * as far out and as high as the whole tree, and each whole tree carries
 * SCENE3D_CARRY_SETTLE. A skin's whole tree that carries the mark on every
 * vertex keeps it beside its own far crown and in the forest, has its crown
 * for its top, and loses the mark
 * where its far crown is the built-in one or the mark is missing from a
 * vertex. */
int run_scene3d_skin_trees_settle(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dGroundSeen *seen = newSeen();
    OverviewMap *om = makeForest(NULL);
    Scene3dMesh whole, crown, got;
    char name[64];
    uint32_t i, marked = 0, crownMarked = 0;
    int rc = 0, v;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&whole);
    scene3dMeshInit(&crown);
    scene3dMeshInit(&got);
    UT_CHECK(seen != NULL && om != NULL);
    for (v = 0; v < SCENE3D_TREE_SLOTS; v++) {
        float wlo[3], whi[3], clo[3], chi[3], wOut = 0.0f, cOut = 0.0f;
        int k;
        scene3dMeshClear(&whole);
        scene3dMeshClear(&crown);
        UT_CHECK(scene3dGroundFirTree(&whole, v, 0, NULL));
        UT_CHECK(scene3dGroundFirTree(&crown, v, 1, NULL));
        UT_CHECK_MSG(settled(&whole, true), "variant %d", v);
        UT_CHECK_MSG(settled(&crown, false), "variant %d", v);
        for (k = 0; k < 3; k++) {
            wlo[k] = clo[k] = 1e9f;
            whi[k] = chi[k] = -1e9f;
        }
        for (i = 0; i < whole.vertCount; i++) {
            for (k = 0; k < 3; k++) {
                wlo[k] = fminf(wlo[k], whole.verts[i].pos[k]);
                whi[k] = fmaxf(whi[k], whole.verts[i].pos[k]);
            }
            wOut = fmaxf(wOut, hypotf(whole.verts[i].pos[0],
                                      whole.verts[i].pos[2]));
        }
        for (i = 0; i < crown.vertCount; i++) {
            for (k = 0; k < 3; k++) {
                clo[k] = fminf(clo[k], crown.verts[i].pos[k]);
                chi[k] = fmaxf(chi[k], crown.verts[i].pos[k]);
            }
            cOut = fmaxf(cOut, hypotf(crown.verts[i].pos[0],
                                      crown.verts[i].pos[2]));
        }
        UT_CHECK_MSG(clo[1] < 0.02f, "variant %d crown foot %.3f", v,
                     (double)clo[1]);
        UT_CHECK_MSG(cOut > 0.80f * wOut, "variant %d: %.3f of %.3f", v,
                     (double)cOut, (double)wOut);
        UT_CHECK(chi[1] > whi[1] - 0.05f);
    }

    /* The broadleaf of variant 4 written out with its far crown, as
       Scene3dExport writes them. */
    scene3dMeshClear(&whole);
    scene3dMeshClear(&crown);
    UT_CHECK(scene3dGroundFirTree(&whole, 4, 0, NULL));
    UT_CHECK(scene3dGroundFirTree(&crown, 4, 1, NULL));
    UT_CHECK(crown.indexCount / 3u > SCENE3D_SKIN_TREE_CROWN_FROM_WHOLE);
    UT_CHECK(put(&fake, treeName(4, false, name, sizeof(name)), &whole, NULL));
    UT_CHECK(put(&fake, treeName(4, true, name, sizeof(name)), &crown, NULL));
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 4) == SCENE3D_SKIN_SKIN);
    UT_CHECK(settled(&got, true));
    UT_CHECK(skinForm(s, &got, SCENE3D_GLTF_TREE_FAR, 4) == SCENE3D_SKIN_SKIN);
    UT_CHECK(settled(&got, false));
    /* Its top, which a roof stands on its rim too, is the crown without the
       parts named for wood: here none are, so the whole crown, trunk and
       all. The miniature look's own is its balls with no wood. */
    UT_CHECK(skinForm(s, &got, SCENE3D_GLTF_TREE_TOP, 4) == SCENE3D_SKIN_SKIN);
    UT_CHECK(got.indexCount == crown.indexCount);
    UT_CHECK(lowest(&crown) < 0.02f);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dGroundFirTree(&got, 4, 3, NULL));
    UT_CHECK(lowest(&got) > 0.05f && got.indexCount > 0);
    /* Planted among the five kinds the skin's highest makes: its whole
       trees carry the mark, and no far crown does. */
    scene3dGroundSeenSetTrees(seen, SCENE3D_TREES_OWN,
                              scene3dSkinTreeSlots(s, NULL));
    UT_CHECK(forestChunk(seen, s, &got, NULL, om, NULL));
    for (i = 0; i < got.vertCount; i++) {
        const Scene3dVertex *p = &got.verts[i];
        if (isMaterial(p, SCENE3D_MATERIAL_LEAVES) &&
            p->tag[1] > SCENE3D_CARRY_SETTLE - 0.5f) {
            marked++;
        }
        if (isMaterial(p, SCENE3D_MATERIAL_LEAVES_FAR) &&
            p->tag[1] > SCENE3D_CARRY_SETTLE - 0.5f) {
            crownMarked++;
        }
    }
    UT_CHECK_MSG(marked > 0 && crownMarked == 0, "%u marked, %u crowns",
                 (unsigned)marked, (unsigned)crownMarked);

    /* With no far crown of its own it has the built-in one, too unlike it to
       settle into. */
    fakeFree(&fake);
    UT_CHECK(put(&fake, treeName(4, false, name, sizeof(name)), &whole, NULL));
    scene3dSkinDestroy(s);
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 4) == SCENE3D_SKIN_SKIN);
    UT_CHECK(settled(&got, false));

    /* One vertex without the mark: none keeps it. */
    fakeFree(&fake);
    whole.verts[0].tag[1] -= SCENE3D_CARRY_SETTLE;
    UT_CHECK(put(&fake, treeName(4, false, name, sizeof(name)), &whole, NULL));
    UT_CHECK(put(&fake, treeName(4, true, name, sizeof(name)), &crown, NULL));
    scene3dSkinDestroy(s);
    s = skinOf(&fake);
    UT_CHECK(s != NULL && scene3dSkinTrees(s, NULL));
    UT_CHECK(skinForm(s, &got, SCENE3D_MODEL_TREE, 4) == SCENE3D_SKIN_SKIN);
    UT_CHECK(settled(&got, false));
done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&whole);
    scene3dMeshFree(&crown);
    scene3dMeshFree(&got);
    free(seen);
    free(om);
    return rc;
}
