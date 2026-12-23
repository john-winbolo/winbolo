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
 * The models a skin's files replace (scene3d_skin.c), from
 * a provider that serves files the glTF writer made in
 * memory: every skin model read from its file in any
 * colour, the built-in where there is no provider or no
 * file, files the reader or the size check refuses, a
 * pillbox's damage stages from fewer files, the leaning
 * tank, the tank on a boat put together from two files,
 * dropping what is held, the cap on the bytes held, a
 * model's image, decoded once for every colour, the shell
 * and the explosion's family of stages, files with the
 * very same image sharing its id, and the bird, one file
 * whose wings the skin raises for each beat.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_skin.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_view.h"
#include "scene3d_skin_host.h"
#include "skin_source.h"

#include <SDL3/SDL.h>

static const uint8_t kOther[4] = { 30, 140, 220, 255 };

/* ---- the provider ---- */

#define FAKE_FILES 64

typedef struct FakeFile {
    char     name[64];
    uint8_t *data;
    size_t   size;
    int      asked;
    int      notes;
    bool     refused; /* the note said why */
    char     reason[256];
} FakeFile;

typedef struct Fake {
    FakeFile file[FAKE_FILES];
    int      count;
    int      notes;   /* every note, of any name */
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

static void fakeFree(Fake *f) {
    int i;
    for (i = 0; i < f->count; i++) free(f->file[i].data);
    memset(f, 0, sizeof(*f));
}

static void fakeAsk(Fake *f) {
    int i;
    for (i = 0; i < f->count; i++) f->file[i].asked = 0;
}

static Scene3dSkin *skinOf(Fake *f) {
    Scene3dSkinProvider p;
    Scene3dSkin *s = scene3dSkinCreate();
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.note = fakeNote;
    p.ctx = f;
    scene3dSkinSetProvider(s, &p);
    return s;
}

/* ---- the models ---- */

static int s_modelCount;
static Scene3dGltfModel s_models[SCENE3D_GLTF_MODELS_MAX];

static void loadModels(void) {
    if (s_modelCount == 0) {
        s_modelCount = scene3dGltfModels(s_models, SCENE3D_GLTF_MODELS_MAX);
    }
}

/* The skin set's models the skin reads one by one: all but the trees, which
 * go together (test_scene3d_skin_trees.c). */
static bool isSkinModel(const Scene3dGltfModel *m) {
    return !m->all && m->what >= 0 && m->what < (int)SCENE3D_MODEL_COUNT &&
           m->what != SCENE3D_MODEL_TREE;
}

static const Scene3dGltfModel *modelOf(int what, int param) {
    int i;
    loadModels();
    for (i = 0; i < s_modelCount; i++) {
        if (s_models[i].what == what && s_models[i].param == param &&
            !s_models[i].all) {
            return &s_models[i];
        }
    }
    return NULL;
}

/* Puts the model's file, written as Scene3dExport writes it and with every
 * position times scale, in the provider as 3d/<name>.glb. */
static bool serve(Fake *f, const Scene3dGltfModel *model, float scale) {
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    Scene3dMesh built;
    char name[80];
    FakeFile *file;
    uint32_t i;
    bool ok;

    memset(&team, 0, sizeof(team));
    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&built);
    ok = model != NULL &&
         scene3dGltfFindTeam(&team, &built, scene3dGltfModelBuilder,
                             (void *)model, kScene3dGltfTeamColour);
    if (ok && scale != 1.0f) {
        for (i = 0; i < built.vertCount; i++) {
            built.verts[i].pos[0] *= scale;
            built.verts[i].pos[1] *= scale;
            built.verts[i].pos[2] *= scale;
        }
    }
    ok = ok && scene3dGltfWrite(&b, &built, &team, model->name);
    if (ok) {
        snprintf(name, sizeof(name), "3d/%s.glb", model->name);
        file = fakeFind(f, name, true);
        ok = file != NULL;
        if (ok) {
            free(file->data);
            file->data = b.data;
            file->size = b.size;
            b.data = NULL;
        }
    }
    scene3dGltfBufferFree(&b);
    scene3dGltfTeamFree(&team);
    scene3dMeshFree(&built);
    return ok;
}

static bool serveAll(Fake *f) {
    int i;
    loadModels();
    for (i = 0; i < s_modelCount; i++) {
        if (isSkinModel(&s_models[i]) && !serve(f, &s_models[i], 1.0f)) {
            return false;
        }
    }
    return true;
}

/* What a reader gives for the model in colour: the built-in in that colour,
 * grouped by part. */
static bool grouped(Scene3dMesh *out, int what, int param,
                    const uint8_t colour[4]) {
    const Scene3dGltfModel *model = modelOf(what, param);
    Scene3dGltfTeam team;
    Scene3dMesh built;
    bool ok;
    memset(&team, 0, sizeof(team));
    scene3dMeshInit(&built);
    scene3dMeshClear(out);
    ok = model != NULL &&
         scene3dGltfFindTeam(&team, &built, scene3dGltfModelBuilder,
                             (void *)model, colour) &&
         scene3dGltfGroup(out, &built, &team);
    scene3dGltfTeamFree(&team);
    scene3dMeshFree(&built);
    return ok;
}

/* What the skin gives for the model from the file Scene3dExport writes: the
 * built-in grouped, and the bird posed for param as the skin poses it. */
static bool expected(Scene3dMesh *out, int what, int param,
                     const uint8_t colour[4]) {
    if (!grouped(out, what, param, colour)) return false;
    if (what == SCENE3D_MODEL_BIRD) scene3dSkinPoseBird(out, 0, param);
    return true;
}

static bool vertexSame(const Scene3dVertex *a, const Scene3dVertex *b) {
    int k;
    for (k = 0; k < 3; k++) {
        if (a->pos[k] != b->pos[k] || a->normal[k] != b->normal[k]) return false;
    }
    for (k = 0; k < 2; k++) {
        if (a->uv[k] != b->uv[k] || a->tag[k] != b->tag[k]) return false;
    }
    return memcmp(a->rgba, b->rgba, 4) == 0;
}

/* got and want the same mesh, vertex for vertex. */
static bool meshSame(const Scene3dMesh *got, const Scene3dMesh *want) {
    uint32_t i;
    if (got->vertCount != want->vertCount ||
        got->indexCount != want->indexCount ||
        memcmp(got->indices, want->indices,
               want->indexCount * sizeof(uint32_t)) != 0) {
        return false;
    }
    for (i = 0; i < want->vertCount; i++) {
        if (!vertexSame(&got->verts[i], &want->verts[i])) return false;
    }
    return true;
}

static Scene3dSkinFrom build(Scene3dSkin *s, Scene3dMesh *out, int kind,
                             int param, const uint8_t colour[4]) {
    scene3dMeshClear(out);
    return scene3dSkinBuild(s, out, (Scene3dModelKind)kind, param, colour);
}

static bool builtIn(Scene3dMesh *out, int kind, int param,
                    const uint8_t colour[4]) {
    scene3dMeshClear(out);
    return scene3dModelBuild(out, (Scene3dModelKind)kind, param, colour);
}

/* Puts the built-in `model` in the provider under `name`, as Scene3dExport
 * writes it, scaled by scale. */
static bool serveAs(Fake *f, const Scene3dGltfModel *model, const char *name,
                    float scale) {
    Scene3dGltfModel as;
    FakeFile *from, *to;
    bool ok;
    if (model == NULL) return false;
    as = *model;
    ok = serve(f, &as, scale);
    if (!ok) return false;
    {
        char was[80];
        snprintf(was, sizeof(was), "3d/%s.glb", model->name);
        from = fakeFind(f, was, false);
    }
    to = fakeFind(f, name, true);
    if (from == NULL || to == NULL) return false;
    if (from != to) {
        free(to->data);
        to->data = from->data;
        to->size = from->size;
        from->data = NULL;
        from->size = 0;
    }
    return true;
}

/* ---- the tests ---- */

/* Every model of the skin set served: each is the file's, which is the
 * built-in grouped, in either colour, and each file is asked for once and
 * noted once as used. */
int run_scene3d_skin_models(void) {
    const uint8_t *colours[2] = { kScene3dGltfTeamColour, kOther };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, want;
    int rc = 0, i, c, files = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(serveAll(&fake));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (c = 0; c < 2; c++) {
        for (i = 0; i < s_modelCount; i++) {
            const Scene3dGltfModel *m = &s_models[i];
            if (!isSkinModel(m)) continue;
            UT_CHECK_MSG(build(s, &got, m->what, m->param, colours[c]) ==
                             SCENE3D_SKIN_SKIN,
                         "%s is not the skin's", m->name);
            UT_CHECK(expected(&want, m->what, m->param, colours[c]));
            UT_CHECK_MSG(meshSame(&got, &want), "%s in colour %d", m->name, c);
        }
    }
    for (i = 0; i < fake.count; i++) {
        UT_CHECK_MSG(fake.file[i].asked == 1, "%s asked for %d times",
                     fake.file[i].name, fake.file[i].asked);
        UT_CHECK_MSG(fake.file[i].notes == 1 && !fake.file[i].refused,
                     "%s noted %d times", fake.file[i].name,
                     fake.file[i].notes);
        files++;
    }
    /* The skin set less its eight tree files: 28 models, the shell, the
       explosion's eight stages, the bird, the builder's empty craft, the
       gull and the two ducks. */
    UT_CHECK_MSG(files == 42, "%d files", files);
    /* tree_1 alone, with no tree_0 and no far crown: variant 1 is the
       skin's, its far crown made from it, and variant 0 is built in; the
       file is read once and noted once, as used. */
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TREE, 1), 1.0f));
    scene3dSkinDrop(s);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TREE, 1, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TREE, 1, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TREE, 0, NULL) ==
             SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(fakeFind(&fake, "3d/tree_1.glb", false)->asked == 1);
    UT_CHECK(fakeFind(&fake, "3d/tree_1.glb", false)->notes == 1 &&
             !fakeFind(&fake, "3d/tree_1.glb", false)->refused);
    UT_CHECK(builtIn(&want, SCENE3D_MODEL_TREE, 0, NULL));
    UT_CHECK(meshSame(&got, &want));
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* No skin, a skin with no provider and a provider with nothing all give the
 * built-in, marked as such; a missing file is asked for once. */
int run_scene3d_skin_built_in(void) {
    Fake fake;
    Scene3dSkin *s = NULL, *bare = NULL;
    Scene3dMesh got, want;
    int rc = 0, i, k;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    bare = scene3dSkinCreate();
    s = skinOf(&fake);
    UT_CHECK(bare != NULL && s != NULL);
    UT_CHECK(!scene3dSkinHasProvider(bare));
    UT_CHECK(scene3dSkinHasProvider(s));
    loadModels();
    for (k = 0; k < 2; k++) {
        for (i = 0; i < s_modelCount; i++) {
            const Scene3dGltfModel *m = &s_models[i];
            if (m->what >= (int)SCENE3D_MODEL_COUNT) continue;
            UT_CHECK(builtIn(&want, m->what, m->param, kOther));
            UT_CHECK(build(NULL, &got, m->what, m->param, kOther) ==
                     SCENE3D_SKIN_BUILT_IN);
            UT_CHECK_MSG(meshSame(&got, &want), "%s with no skin", m->name);
            UT_CHECK(build(bare, &got, m->what, m->param, kOther) ==
                     SCENE3D_SKIN_BUILT_IN);
            UT_CHECK_MSG(meshSame(&got, &want), "%s with no provider",
                         m->name);
            UT_CHECK(build(s, &got, m->what, m->param, kOther) ==
                     SCENE3D_SKIN_BUILT_IN);
            UT_CHECK_MSG(meshSame(&got, &want), "%s with no file", m->name);
        }
    }
    for (i = 0; i < fake.count; i++) {
        UT_CHECK_MSG(fake.file[i].asked == 1, "%s asked for %d times",
                     fake.file[i].name, fake.file[i].asked);
    }
    /* Every file of the set but the pillbox's stages past 0 and the
     * explosion's past 0, which are not asked for once stage 0 is found
     * missing: of the 62 files, 42 models (the shell, the explosion's eight
     * stages, the bird, the builder's empty craft, the gull and the two
     * ducks among them) and the 20 tree files, which a tree asks for
     * together. */
    UT_CHECK_MSG(fake.count == 62 - SCENE3D_PILL_DAMAGE_MAX -
                                   (SCENE3D_EXPLOSION_STAGES - 1),
                 "%d files asked for", fake.count);
    UT_CHECK(fakeFind(&fake, "3d/explosion_1.glb", false) == NULL);
    UT_CHECK(fakeFind(&fake, "3d/pill_01.glb", false) == NULL);
    UT_CHECK(fake.notes == 0);
    /* A provider taken away is no provider. */
    scene3dSkinSetProvider(s, NULL);
    UT_CHECK(!scene3dSkinHasProvider(s));
done:
    scene3dSkinDestroy(s);
    scene3dSkinDestroy(bare);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* A truncated file, a model three times too big and one under a third of
 * the size: each built-in, its reason noted once, and not asked for again. */
int run_scene3d_skin_refused(void) {
    static const int kWhat[3] = { SCENE3D_MODEL_TANK, SCENE3D_MODEL_BASE,
                                  SCENE3D_MODEL_MINE };
    static const char *const kName[3] = { "3d/tank.glb", "3d/base.glb",
                                          "3d/mine.glb" };
    const uint8_t *colours[2] = { kScene3dGltfTeamColour, kOther };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, want;
    FakeFile *file;
    int rc = 0, i, c;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    file = fakeFind(&fake, kName[0], false);
    UT_CHECK(file != NULL && file->size > 100);
    file->size /= 2;
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BASE, 0), 3.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_MINE, 0), 0.3f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (c = 0; c < 2; c++) {
        for (i = 0; i < 3; i++) {
            UT_CHECK_MSG(build(s, &got, kWhat[i], 0, colours[c]) ==
                             SCENE3D_SKIN_BUILT_IN,
                         "%s was taken", kName[i]);
            UT_CHECK(builtIn(&want, kWhat[i], 0, colours[c]));
            UT_CHECK(meshSame(&got, &want));
        }
        /* The leaning tank and the tank on a boat need tank.glb too. */
        UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 7, colours[c]) ==
                 SCENE3D_SKIN_BUILT_IN);
        UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK_BOAT, 0, colours[c]) ==
                 SCENE3D_SKIN_BUILT_IN);
    }
    for (i = 0; i < 3; i++) {
        file = fakeFind(&fake, kName[i], false);
        UT_CHECK(file != NULL);
        UT_CHECK_MSG(file->asked == 1, "%s asked for %d times", kName[i],
                     file->asked);
        UT_CHECK_MSG(file->notes == 1 && file->refused, "%s noted %d times",
                     kName[i], file->notes);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* A pillbox from stages 0, 5 and 10: each stage is the nearest at or below
 * it that has a file; with no stage 0 every stage is built-in. */
int run_scene3d_skin_pill_stages(void) {
    Fake fake, without;
    Scene3dSkin *s = NULL, *t = NULL;
    Scene3dMesh got, want;
    int rc = 0, stage;

    memset(&fake, 0, sizeof(fake));
    memset(&without, 0, sizeof(without));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_PILL, 0), 1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_PILL, 5), 1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_PILL, 10), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (stage = 0; stage <= SCENE3D_PILL_DAMAGE_MAX; stage++) {
        int from = stage >= 10 ? 10 : stage >= 5 ? 5 : 0;
        UT_CHECK_MSG(build(s, &got, SCENE3D_MODEL_PILL, stage, kOther) ==
                         SCENE3D_SKIN_SKIN,
                     "stage %d", stage);
        UT_CHECK(grouped(&want, SCENE3D_MODEL_PILL, from, kOther));
        UT_CHECK_MSG(meshSame(&got, &want), "stage %d is not stage %d's file",
                     stage, from);
    }
    /* Stages 7, 12 and 3 once more, by name. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 7, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_PILL, 5, kOther));
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 12, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_PILL, 10, kOther));
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 3, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_PILL, 0, kOther));
    UT_CHECK(meshSame(&got, &want));
    /* Each stage's file was asked for once, there or not. */
    for (stage = 0; stage <= SCENE3D_PILL_DAMAGE_MAX; stage++) {
        char name[32];
        FakeFile *file;
        snprintf(name, sizeof(name), "3d/pill_%02d.glb", stage);
        file = fakeFind(&fake, name, false);
        UT_CHECK_MSG(file != NULL && file->asked == 1, "%s", name);
    }

    UT_CHECK(serve(&without, modelOf(SCENE3D_MODEL_PILL, 5), 1.0f));
    UT_CHECK(serve(&without, modelOf(SCENE3D_MODEL_PILL, 10), 1.0f));
    t = skinOf(&without);
    UT_CHECK(t != NULL);
    for (stage = 0; stage <= SCENE3D_PILL_DAMAGE_MAX; stage++) {
        UT_CHECK_MSG(build(t, &got, SCENE3D_MODEL_PILL, stage, kOther) ==
                         SCENE3D_SKIN_BUILT_IN,
                     "stage %d with no stage 0", stage);
        UT_CHECK(builtIn(&want, SCENE3D_MODEL_PILL, stage, kOther));
        UT_CHECK(meshSame(&got, &want));
    }
    /* A param out of range is the built-in's to deal with. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 16, kOther) ==
             SCENE3D_SKIN_BUILT_IN);
done:
    scene3dSkinDestroy(s);
    scene3dSkinDestroy(t);
    fakeFree(&fake);
    fakeFree(&without);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* Every lean of the tank from the level tank's file is the built-in leaning
 * tank (scene3dModelTankLeaning) grouped as the level tank is, exactly: the
 * same turn through scene3dMeshAppend on the same vertices. */
int run_scene3d_skin_lean(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, level, leaning, want;
    Scene3dGltfTeam team;
    int rc = 0, param, c;
    const uint8_t *colours[2] = { kScene3dGltfTeamColour, kOther };

    memset(&fake, 0, sizeof(fake));
    memset(&team, 0, sizeof(team));
    scene3dMeshInit(&got);
    scene3dMeshInit(&level);
    scene3dMeshInit(&leaning);
    scene3dMeshInit(&want);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (c = 0; c < 2; c++) {
        UT_CHECK(scene3dGltfFindTeamOfModel(&team, &level, SCENE3D_MODEL_TANK,
                                            0, colours[c]));
        for (param = 1;
             param <= SCENE3D_TANK_LEAN_LEVELS * SCENE3D_TANK_LEAN_LEVELS;
             param++) {
            float pitch, roll;
            UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, param, colours[c]) ==
                     SCENE3D_SKIN_SKIN);
            scene3dModelTankLeanOfParam(param, &pitch, &roll);
            scene3dMeshClear(&leaning);
            UT_CHECK(scene3dModelTankLeaning(&leaning, colours[c], pitch, roll));
            /* The leaning tank has the level tank's vertices in its order, so
             * the level tank's team parts are its own. */
            UT_CHECK(leaning.vertCount == level.vertCount);
            scene3dMeshClear(&want);
            UT_CHECK(scene3dGltfGroup(&want, &leaning, &team));
            UT_CHECK_MSG(meshSame(&got, &want), "lean %d in colour %d", param,
                         c);
        }
        scene3dGltfTeamFree(&team);
    }
    UT_CHECK(fakeFind(&fake, "3d/tank.glb", false)->asked == 1);
done:
    scene3dGltfTeamFree(&team);
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&level);
    scene3dMeshFree(&leaning);
    scene3dMeshFree(&want);
    return rc;
}

/* Whether two vertices are the same to within tol in place, normal and tag
 * and exactly in all else. */
static bool vertexNear(const Scene3dVertex *a, const Scene3dVertex *b,
                       float tol) {
    int k;
    for (k = 0; k < 3; k++) {
        if (fabsf(a->pos[k] - b->pos[k]) > tol ||
            fabsf(a->normal[k] - b->normal[k]) > tol) {
            return false;
        }
    }
    for (k = 0; k < 2; k++) {
        if (a->uv[k] != b->uv[k] || fabsf(a->tag[k] - b->tag[k]) > tol) {
            return false;
        }
    }
    return memcmp(a->rgba, b->rgba, 4) == 0;
}

/* Every triangle of got matches one of want's, corner for corner within tol,
 * no triangle of want matched twice. */
static bool trianglesNear(const Scene3dMesh *got, const Scene3dMesh *want,
                          float tol) {
    uint32_t t, u, tris = want->indexCount / 3;
    bool *taken;
    bool ok = got->indexCount == want->indexCount;
    taken = (bool *)calloc(tris > 0 ? tris : 1, sizeof(bool));
    if (taken == NULL) return false;
    for (t = 0; ok && t < got->indexCount; t += 3) {
        bool found = false;
        for (u = 0; u < tris && !found; u++) {
            int k;
            bool same = !taken[u];
            for (k = 0; k < 3 && same; k++) {
                same = vertexNear(&got->verts[got->indices[t + k]],
                                  &want->verts[want->indices[u * 3 + k]], tol);
            }
            if (same) {
                taken[u] = true;
                found = true;
            }
        }
        ok = found;
    }
    free(taken);
    return ok;
}

/* A tank on a boat with no tank_boat.glb, from tank.glb on boat.glb, is the
 * built-in's triangles within a rounding of the float; with only one of the
 * two it is built-in. */
int run_scene3d_skin_tank_boat(void) {
    Fake fake, tankOnly;
    Scene3dSkin *s = NULL, *t = NULL;
    Scene3dMesh got, want;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    memset(&tankOnly, 0, sizeof(tankOnly));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BOAT, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK_BOAT, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(builtIn(&want, SCENE3D_MODEL_TANK_BOAT, 0, kOther));
    UT_CHECK(got.vertCount == want.vertCount);
    UT_CHECK(!meshSame(&got, &want));
    UT_CHECK(trianglesNear(&got, &want, 1.0e-6f));
    UT_CHECK(fakeFind(&fake, "3d/tank_boat.glb", false)->asked == 1);
    UT_CHECK(fakeFind(&fake, "3d/tank.glb on 3d/boat.glb", false) != NULL);
    UT_CHECK(fakeFind(&fake, "3d/tank.glb on 3d/boat.glb", false)->notes == 1);

    UT_CHECK(serve(&tankOnly, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    t = skinOf(&tankOnly);
    UT_CHECK(t != NULL);
    UT_CHECK(build(t, &got, SCENE3D_MODEL_TANK_BOAT, 0, kOther) ==
             SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(meshSame(&got, &want));
done:
    scene3dSkinDestroy(s);
    scene3dSkinDestroy(t);
    fakeFree(&fake);
    fakeFree(&tankOnly);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* How many of a mesh's vertices turn with a turret. */
static uint32_t turretVerts(const Scene3dMesh *m) {
    uint32_t i, n = 0;
    for (i = 0; i < m->vertCount; i++) {
        if (scene3dVertexTurretOf(&m->verts[i], NULL, NULL)) n++;
    }
    return n;
}

/* Puts the model's file in the provider as serve does, with all of it in a
 * node named "turret". */
static bool serveTurning(Fake *f, const Scene3dGltfModel *model) {
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    Scene3dMesh built;
    char name[80];
    FakeFile *file;
    uint32_t i;
    bool ok;

    memset(&team, 0, sizeof(team));
    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&built);
    ok = model != NULL &&
         scene3dGltfFindTeam(&team, &built, scene3dGltfModelBuilder,
                             (void *)model, kScene3dGltfTeamColour);
    for (i = 0; ok && i < built.vertCount; i++) {
        scene3dVertexMarkTurret(&built.verts[i], 0.125f, -0.125f);
    }
    ok = ok && scene3dMeshTurret(&built, NULL) &&
         scene3dGltfWrite(&b, &built, &team, model->name);
    if (ok) {
        snprintf(name, sizeof(name), "3d/%s.glb", model->name);
        file = fakeFind(f, name, true);
        ok = file != NULL;
        if (ok) {
            free(file->data);
            file->data = b.data;
            file->size = b.size;
            b.data = NULL;
        }
    }
    scene3dGltfBufferFree(&b);
    scene3dGltfTeamFree(&team);
    scene3dMeshFree(&built);
    return ok;
}

/* A turret is a tank's alone. A skin's tank.glb with a turret node gives a
 * tank with a turret, in either colour and read again from what the skin
 * keeps; a boat.glb with a turret node gives a boat with none; and the
 * tank on a boat put together from the two has the tank's turret and no
 * more, turning about the same point. */
int run_scene3d_skin_turret_tank_only(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got;
    float tankAt[2], boatAt[2];
    uint32_t tankTurns;
    int rc = 0, pass;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    UT_CHECK(serveTurning(&fake, modelOf(SCENE3D_MODEL_BOAT, 0)));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (pass = 0; pass < 2; pass++) {
        UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 0,
                       pass == 0 ? kOther : kScene3dGltfTeamColour) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(scene3dMeshTurret(&got, tankAt));
        tankTurns = turretVerts(&got);
        UT_CHECK(tankTurns > 0 && tankTurns < got.vertCount);

        UT_CHECK(build(s, &got, SCENE3D_MODEL_BOAT, 0, kOther) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(got.vertCount > 0);
        UT_CHECK_MSG(!scene3dMeshTurret(&got, NULL), "pass %d: %u of the "
                     "boat's vertices turn", pass, turretVerts(&got));

        UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK_BOAT, 0, kOther) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(scene3dMeshTurret(&got, boatAt));
        UT_CHECK(boatAt[0] == tankAt[0] && boatAt[1] == tankAt[1]);
        UT_CHECK_MSG(turretVerts(&got) == tankTurns,
                     "pass %d: %u turn on the boat, %u on land", pass,
                     turretVerts(&got), tankTurns);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* Dropping what is held, and a provider given again, ask for every file
 * again. */
int run_scene3d_skin_drop(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinProvider p;
    Scene3dMesh got;
    FakeFile *tank, *base;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 0, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BASE, 0, kOther) ==
             SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 0, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BASE, 0, NULL) ==
             SCENE3D_SKIN_BUILT_IN);
    tank = fakeFind(&fake, "3d/tank.glb", false);
    base = fakeFind(&fake, "3d/base.glb", false);
    UT_CHECK(tank != NULL && base != NULL);
    UT_CHECK(tank->asked == 1 && base->asked == 1);
    UT_CHECK(scene3dSkinBytesHeld(s) == tank->size);

    scene3dSkinDrop(s);
    UT_CHECK(scene3dSkinBytesHeld(s) == 0);
    /* The base is in the skin now. */
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BASE, 0), 1.0f));
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 0, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BASE, 0, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(tank->asked == 2 && base->asked == 2);
    /* Noted again for the skin that replaced it. */
    UT_CHECK(tank->notes == 2);

    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.note = fakeNote;
    p.ctx = &fake;
    scene3dSkinSetProvider(s, &p);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 0, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(tank->asked == 3);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* Read ahead (the 3D view's loading screen): every file the skin may give
 * is asked for once, the ones it has are kept, and their first use later
 * asks for nothing. Warmed once the last has been read, and not after a
 * drop; a skin with no provider has nothing to read. */
int run_scene3d_skin_warm(void) {
    Fake fake;
    Scene3dSkin *s = NULL, *none = NULL;
    Scene3dMesh got;
    FakeFile *tank;
    int rc = 0, i, count;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    count = scene3dSkinFileCount(s);
    UT_CHECK(count > 1);
    UT_CHECK(!scene3dSkinWarmed(s));
    tank = fakeFind(&fake, "3d/tank.glb", false);
    UT_CHECK(tank != NULL && tank->asked == 0);
    for (i = 0; i < count; i++) {
        scene3dSkinWarmFile(s, i);
        UT_CHECK(scene3dSkinWarmed(s) == (i == count - 1));
    }
    UT_CHECK(tank->asked == 1);
    UT_CHECK(scene3dSkinBytesHeld(s) >= tank->size);
    /* Read ahead, so its first use reads nothing. */
    fakeAsk(&fake);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_TANK, 0, kOther) == SCENE3D_SKIN_SKIN);
    UT_CHECK(tank->asked == 0);
    /* Out of range does nothing. */
    scene3dSkinWarmFile(s, -1);
    scene3dSkinWarmFile(s, count);
    UT_CHECK(tank->asked == 0);
    scene3dSkinDrop(s);
    UT_CHECK(!scene3dSkinWarmed(s));

    none = scene3dSkinCreate();
    UT_CHECK(none != NULL);
    UT_CHECK(scene3dSkinFileCount(none) == 0);
    UT_CHECK(scene3dSkinWarmed(none));
done:
    scene3dSkinDestroy(s);
    scene3dSkinDestroy(none);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* Under a cap that holds a few files, never more than the cap is held and
 * every model is still the skin's; with a cap of nothing, nothing is held. */
int run_scene3d_skin_byte_cap(void) {
    const uint8_t *colours[2] = { kScene3dGltfTeamColour, kOther };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, want;
    size_t cap = 0, biggest = 0;
    int rc = 0, i, c, k, asked = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(serveAll(&fake));
    for (i = 0; i < fake.count; i++) {
        if (fake.file[i].size > biggest) biggest = fake.file[i].size;
    }
    /* Room for about three of the biggest. */
    cap = biggest * 3;
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (k = 0; k < 2; k++) {
        scene3dSkinSetByteCap(s, k == 0 ? cap : 0);
        fakeAsk(&fake);
        for (c = 0; c < 2; c++) {
            for (i = 0; i < s_modelCount; i++) {
                const Scene3dGltfModel *m = &s_models[i];
                if (!isSkinModel(m)) continue;
                UT_CHECK_MSG(build(s, &got, m->what, m->param, colours[c]) ==
                                 SCENE3D_SKIN_SKIN,
                             "%s with a cap of %u", m->name,
                             (unsigned)(k == 0 ? cap : 0));
                UT_CHECK(expected(&want, m->what, m->param, colours[c]));
                UT_CHECK(meshSame(&got, &want));
                UT_CHECK_MSG(scene3dSkinBytesHeld(s) <= (k == 0 ? cap : 0),
                             "%u bytes held",
                             (unsigned)scene3dSkinBytesHeld(s));
            }
        }
        if (k == 0) {
            UT_CHECK(scene3dSkinBytesHeld(s) > 0);
        }
        asked = 0;
        for (i = 0; i < fake.count; i++) asked += fake.file[i].asked;
        /* Files let go of are asked for again. */
        UT_CHECK(asked > 28);
    }
    UT_CHECK(scene3dSkinBytesHeld(s) == 0);
    UT_CHECK(SCENE3D_SKIN_BYTES_MAX >= 4u * SCENE3D_GLTF_READ_FILE_MAX);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* ---- a model's image ---- */

static int s_unusedNotes;

static void fakeUnused(void *ctx, const char *name, const char *reason) {
    (void)ctx;
    (void)name;
    if (reason != NULL) s_unusedNotes++;
}

/* Puts the model's file with every vertex given texture coordinates and an
 * image of w by h in the provider. */
static bool serveTextured(Fake *f, const Scene3dGltfModel *model, int w, int h) {
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    Scene3dGltfImage image;
    Scene3dMesh built;
    char name[80];
    FakeFile *file;
    uint32_t i;
    bool ok;

    memset(&team, 0, sizeof(team));
    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&built);
    image.width = w;
    image.height = h;
    image.rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    ok = model != NULL && image.rgba != NULL &&
         scene3dGltfFindTeam(&team, &built, scene3dGltfModelBuilder,
                             (void *)model, kScene3dGltfTeamColour);
    for (i = 0; ok && i < (uint32_t)(w * h * 4); i++) {
        image.rgba[i] = (uint8_t)(i * 31u);
    }
    for (i = 0; ok && i < built.vertCount; i++) {
        built.verts[i].uv[0] = built.verts[i].pos[0] + 1.0f;
        built.verts[i].uv[1] = built.verts[i].pos[2] + 1.0f;
    }
    ok = ok && scene3dGltfWriteImage(&b, &built, &team, model->name, &image);
    if (ok) {
        snprintf(name, sizeof(name), "3d/%s.glb", model->name);
        file = fakeFind(f, name, true);
        ok = file != NULL;
        if (ok) {
            free(file->data);
            file->data = b.data;
            file->size = b.size;
            b.data = NULL;
        }
    }
    scene3dGltfImageFree(&image);
    scene3dGltfBufferFree(&b);
    scene3dGltfTeamFree(&team);
    scene3dMeshFree(&built);
    return ok;
}

static bool anyUv(const Scene3dMesh *m) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        if (m->verts[i].uv[0] != SCENE3D_UV_NONE) return true;
    }
    return false;
}

/* A textured tank's image is handed over once decoded for the tank in two
 * colours, leaning, and on a boat put together from tank.glb and boat.glb:
 * one id, the same pixels, its bytes counted with the file's. On that tank
 * the boat's texture is not drawn, and the provider is told so once; the
 * boat by itself has its own image. scene3dSkinBuild gives the tank with no
 * texture coordinates; a drop gives a new id. */
int run_scene3d_skin_image_shared(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinProvider p;
    Scene3dSkinImage image, again;
    Scene3dMesh got;
    FakeFile *tank;
    const uint8_t *pixels;
    size_t held, imageSize = 64u * 32u * 4u;
    unsigned id;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    s_unusedNotes = 0;
    loadModels();
    UT_CHECK(serveTextured(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 64, 32));
    UT_CHECK(serveTextured(&fake, modelOf(SCENE3D_MODEL_BOAT, 0), 16, 16));
    s = scene3dSkinCreate();
    UT_CHECK(s != NULL);
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.note = fakeNote;
    p.unused = fakeUnused;
    p.ctx = &fake;
    scene3dSkinSetProvider(s, &p);
    tank = fakeFind(&fake, "3d/tank.glb", false);
    UT_CHECK(tank != NULL);

    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 0,
                                   kScene3dGltfTeamColour, &image) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(image.id != 0 && image.rgba != NULL && image.width == 64 &&
             image.height == 32);
    UT_CHECK(anyUv(&got));
    id = image.id;
    pixels = image.rgba;
    UT_CHECK(pixels[5] == (uint8_t)(5u * 31u));
    held = scene3dSkinBytesHeld(s);
    UT_CHECK_MSG(held == tank->size + imageSize, "%u bytes held, want %u",
                 (unsigned)held, (unsigned)(tank->size + imageSize));

    /* Another colour, a lean and the tank on a boat: the same image, not
       decoded again, nothing more held but the boat's file. */
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 0, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id == id && again.rgba == pixels);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 7, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id == id && again.rgba == pixels && anyUv(&got));
    UT_CHECK(scene3dSkinBytesHeld(s) == held);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK_BOAT, 0, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id == id && again.rgba == pixels);
    UT_CHECK(tank->asked == 1);
    UT_CHECK(s_unusedNotes == 1);
    /* The tank's part has the tank's coordinates and the boat's none: the
       boat comes first, so the model's first vertex is the boat's. */
    UT_CHECK(anyUv(&got));
    UT_CHECK(got.verts[0].uv[0] == SCENE3D_UV_NONE);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK_BOAT, 0, NULL,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(s_unusedNotes == 1);

    /* The boat by itself: its own file and its own image. */
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_BOAT, 0, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id != 0 && again.id != id && again.rgba != NULL &&
             again.width == 16 && again.height == 16 && anyUv(&got));
    UT_CHECK(s_unusedNotes == 1);

    /* With no image asked for, no coordinates. */
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuild(s, &got, SCENE3D_MODEL_TANK, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(!anyUv(&got));

    /* Under a cap with no room for the image beside the file, the image is
       still decoded again when it is wanted; with no room for it at all the
       tank has none. */
    scene3dSkinSetByteCap(s, imageSize + 16u);
    UT_CHECK(scene3dSkinBytesHeld(s) <= imageSize + 16u);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 0, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id == id && again.rgba != NULL);
    UT_CHECK(again.rgba[5] == (uint8_t)(5u * 31u));
    UT_CHECK(scene3dSkinBytesHeld(s) <= imageSize + 16u);
    scene3dSkinSetByteCap(s, imageSize - 1u);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 0, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id == 0 && again.rgba == NULL && !anyUv(&got));
    UT_CHECK(scene3dSkinBytesHeld(s) == 0);
    scene3dSkinSetByteCap(s, SCENE3D_SKIN_BYTES_MAX);

    /* After a drop the same file's image has a new id. */
    scene3dSkinDrop(s);
    scene3dMeshClear(&got);
    UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 0, kOther,
                                   &again) == SCENE3D_SKIN_SKIN);
    UT_CHECK(again.id != 0 && again.id != id);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* The pillbox, base, boat and mine through scene3dSkinBuildModel, as the
 * ground builds them: each textured file gives its model with its
 * coordinates and the id of its own image, which scene3dSkinImageOf hands
 * over; with no image asked for, no coordinates; an untextured file and
 * the built-in give 0. */
int run_scene3d_skin_ground_images(void) {
    static const int kWhat[4] = { SCENE3D_MODEL_PILL, SCENE3D_MODEL_BASE,
                                  SCENE3D_MODEL_BOAT, SCENE3D_MODEL_MINE };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinImage image;
    Scene3dMesh got;
    unsigned ids[4], id = 0;
    int rc = 0, i, k;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    s_unusedNotes = 0;
    loadModels();
    for (i = 0; i < 4; i++) {
        UT_CHECK(serveTextured(&fake, modelOf(kWhat[i], 0), 8 + i * 8, 8));
    }
    /* Stage 5 untextured: stages 5 to 15 are drawn in their colours. */
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_PILL, 5), 1.0f));
    s = scene3dSkinCreate();
    UT_CHECK(s != NULL);
    /* No provider: the built-in, with no image. */
    scene3dMeshClear(&got);
    id = 99;
    UT_CHECK(scene3dSkinBuildModel(s, &got, SCENE3D_MODEL_PILL, 0, kOther,
                                   &id));
    UT_CHECK(id == 0 && !anyUv(&got));
    {
        Scene3dSkinProvider p;
        memset(&p, 0, sizeof(p));
        p.fetch = fakeFetch;
        p.note = fakeNote;
        p.unused = fakeUnused;
        p.ctx = &fake;
        scene3dSkinSetProvider(s, &p);
    }
    for (i = 0; i < 4; i++) {
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildModel(s, &got, kWhat[i], 0, kOther,
                                       &ids[i]));
        UT_CHECK_MSG(ids[i] != 0 && anyUv(&got), "model %d", kWhat[i]);
        for (k = 0; k < i; k++) UT_CHECK(ids[k] != ids[i]);
        UT_CHECK(scene3dSkinImageOf(s, ids[i], &image));
        UT_CHECK(image.id == ids[i] && image.rgba != NULL &&
                 image.width == 8 + i * 8 && image.height == 8);
        /* The same id in another colour and for a NULL one. */
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildModel(s, &got, kWhat[i], 0, NULL, &id));
        UT_CHECK(id == ids[i]);
        /* No image asked for: no coordinates. */
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildModel(s, &got, kWhat[i], 0, kOther, NULL));
        UT_CHECK(got.vertCount > 0 && !anyUv(&got));
    }
    /* Stages 1 to 4 are stage 0's file and image; 5 on are stage 5's,
       which has none. */
    for (k = 1; k <= SCENE3D_PILL_DAMAGE_MAX; k++) {
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildModel(s, &got, SCENE3D_MODEL_PILL, k, kOther,
                                       &id));
        UT_CHECK_MSG(id == (k < 5 ? ids[0] : 0u), "stage %d", k);
        UT_CHECK(anyUv(&got) == (k < 5));
    }
    /* Nothing names no image, or one the skin never gave. */
    UT_CHECK(!scene3dSkinImageOf(s, 0, &image) && image.rgba == NULL);
    UT_CHECK(!scene3dSkinImageOf(s, ids[3] + 100u, &image));
    UT_CHECK(!scene3dSkinBuildModel(s, &got, -1, 0, kOther, &id) && id == 0);
    /* Every one of them is drawn with its texture: nothing to tell. */
    UT_CHECK(s_unusedNotes == 0);
    /* After a drop the old ids name nothing. */
    scene3dSkinDrop(s);
    UT_CHECK(!scene3dSkinImageOf(s, ids[0], &image));
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* The models a skin keeps as files gave them: the same model in the same
 * colour is copied and not read again, another colour is read, no more than
 * SCENE3D_SKIN_MESHES_MAX are kept with the longest unused let go first, a
 * drop and a provider given again forget them all, and under a byte cap
 * with no room the models still build but none is kept. */
int run_scene3d_skin_mesh_cache(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinProvider p;
    Scene3dMesh got, want;
    uint8_t colour[4] = { 0, 0, 0, 255 };
    unsigned reads = 0, before = 0;
    size_t bytes = 0;
    int rc = 0, i;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_PILL, 0), 1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BASE, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    UT_CHECK(scene3dSkinMeshesHeld(s, &bytes, &reads) == 0);
    UT_CHECK(bytes == 0 && reads == 0);

    /* A miss reads; a hit does not, and gives the same model. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(scene3dSkinMeshesHeld(s, &bytes, &reads) == 1);
    UT_CHECK(reads == 1 && bytes > 0);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_PILL, 0, kOther));
    UT_CHECK(meshSame(&got, &want));
    for (i = 0; i < 3; i++) {
        UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(meshSame(&got, &want));
    }
    /* Stage 3 is stage 0's file in the same colour: the same model. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 3, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) == 1 && reads == 1);
    /* Another colour, and no colour, are each read once. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kScene3dGltfTeamColour) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &want, SCENE3D_MODEL_PILL, 0, NULL) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(!meshSame(&got, &want));
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) == 3 && reads == 3);
    /* The file itself was asked for once. */
    UT_CHECK(fakeFind(&fake, "3d/pill_00.glb", false)->asked == 1);

    /* Past the cap: the base in more colours than are kept. */
    for (i = 0; i < SCENE3D_SKIN_MESHES_MAX + 4; i++) {
        colour[0] = (uint8_t)i;
        UT_CHECK(build(s, &got, SCENE3D_MODEL_BASE, 0, colour) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(scene3dSkinMeshesHeld(s, NULL, NULL) <=
                 SCENE3D_SKIN_MESHES_MAX);
    }
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) ==
             SCENE3D_SKIN_MESHES_MAX);
    UT_CHECK(reads == 3u + SCENE3D_SKIN_MESHES_MAX + 4u);
    /* The newest is kept; the oldest base and the pillbox before it were
       let go and are read again. */
    before = reads;
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BASE, 0, colour) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) > 0 && reads == before);
    colour[0] = 0;
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BASE, 0, colour) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_BASE, 0, colour));
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) > 0 &&
             reads == before + 2u);

    /* A drop forgets them all, and so does a provider given again. */
    scene3dSkinDrop(s);
    UT_CHECK(scene3dSkinMeshesHeld(s, &bytes, NULL) == 0 && bytes == 0);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) == 1 &&
             reads == before + 3u);
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.ctx = &fake;
    scene3dSkinSetProvider(s, &p);
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, NULL) == 0);

    /* No room under the cap: built, and not kept. */
    scene3dSkinSetByteCap(s, 0);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_PILL, 0, kOther));
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(scene3dSkinMeshesHeld(s, &bytes, NULL) == 0 && bytes == 0);
    UT_CHECK(scene3dSkinBytesHeld(s) == 0);
    /* A cap lowered under what is kept lets go of the models first. */
    scene3dSkinSetByteCap(s, SCENE3D_SKIN_BYTES_MAX);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_PILL, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(scene3dSkinMeshesHeld(s, &bytes, NULL) == 1);
    scene3dSkinSetByteCap(s, scene3dSkinBytesHeld(s));
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, NULL) == 0);
    UT_CHECK(scene3dSkinBytesHeld(s) > 0);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* ---- the shell and the explosion ---- */

static FakeFile *stageFile(Fake *f, int stage) {
    char name[32];
    snprintf(name, sizeof(name), "3d/explosion_%d.glb", stage);
    return fakeFind(f, name, false);
}

/* The explosion is a family. From stages 0, 3 and 6 each stage is the
 * nearest at or below it that has a file, and a middle stage missing is the
 * stage before it; every stage's file is asked for once, the first time any
 * stage is wanted. With no stage 0 every stage is built-in and no other
 * stage's file is asked for. With one stage refused, as too big, every
 * stage is built-in, the refused file is told why, with that the whole
 * explosion is built-in, no other file is told anything and none past it is
 * asked for; the same for a stage 0 that is refused. A file is checked against the stage it is for:
 * stage 5's model is refused as explosion_0 and taken as explosion_5. The
 * shell stands alone: with no explosion files it is still the skin's. */
int run_scene3d_skin_explosion_stages(void) {
    Fake fake, without, refusedFake, firstBad;
    Scene3dSkin *s = NULL, *t = NULL, *u = NULL, *w = NULL;
    Scene3dMesh got, want;
    int rc = 0, stage, k;

    memset(&fake, 0, sizeof(fake));
    memset(&without, 0, sizeof(without));
    memset(&refusedFake, 0, sizeof(refusedFake));
    memset(&firstBad, 0, sizeof(firstBad));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);

    /* Stages 0, 3 and 6. */
    for (k = 0; k < 3; k++) {
        UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_EXPLOSION, k * 3), 1.0f));
    }
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (stage = SCENE3D_EXPLOSION_STAGES - 1; stage >= 0; stage--) {
        int from = stage >= 6 ? 6 : stage >= 3 ? 3 : 0;
        UT_CHECK_MSG(build(s, &got, SCENE3D_MODEL_EXPLOSION, stage, NULL) ==
                         SCENE3D_SKIN_SKIN,
                     "stage %d", stage);
        UT_CHECK(grouped(&want, SCENE3D_MODEL_EXPLOSION, from, NULL));
        UT_CHECK_MSG(meshSame(&got, &want), "stage %d is not stage %d's file",
                     stage, from);
    }
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        FakeFile *file = stageFile(&fake, stage);
        UT_CHECK_MSG(file != NULL && file->asked == 1, "stage %d asked", stage);
        UT_CHECK(file->notes == ((stage % 3) == 0 ? 1 : 0) && !file->refused);
    }
    /* The shell, with no file, is built-in; the explosion is not changed. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_SHELL, 0, NULL) ==
             SCENE3D_SKIN_BUILT_IN);

    /* No stage 0: all built-in, and only stage 0 asked for. The shell alone
       is the skin's. */
    UT_CHECK(serve(&without, modelOf(SCENE3D_MODEL_EXPLOSION, 3), 1.0f));
    UT_CHECK(serve(&without, modelOf(SCENE3D_MODEL_EXPLOSION, 6), 1.0f));
    UT_CHECK(serve(&without, modelOf(SCENE3D_MODEL_SHELL, 0), 1.0f));
    t = skinOf(&without);
    UT_CHECK(t != NULL);
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        UT_CHECK_MSG(build(t, &got, SCENE3D_MODEL_EXPLOSION, stage, NULL) ==
                         SCENE3D_SKIN_BUILT_IN,
                     "stage %d with no stage 0", stage);
        UT_CHECK(builtIn(&want, SCENE3D_MODEL_EXPLOSION, stage, NULL));
        UT_CHECK(meshSame(&got, &want));
    }
    UT_CHECK(stageFile(&without, 0) != NULL && stageFile(&without, 0)->asked == 1);
    UT_CHECK(stageFile(&without, 3)->asked == 0 &&
             stageFile(&without, 6)->asked == 0);
    UT_CHECK(without.notes == 0);
    UT_CHECK(build(t, &got, SCENE3D_MODEL_SHELL, 0, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_SHELL, 0, NULL));
    UT_CHECK(meshSame(&got, &want));

    /* Stage 5's model as explosion_0 is too big for stage 0; as explosion_5
       it is right, but with stage 0 refused nothing is the skin's. */
    UT_CHECK(serveAs(&refusedFake, modelOf(SCENE3D_MODEL_EXPLOSION, 5),
                     "3d/explosion_0.glb", 1.0f));
    UT_CHECK(serve(&refusedFake, modelOf(SCENE3D_MODEL_EXPLOSION, 5), 1.0f));
    u = skinOf(&refusedFake);
    UT_CHECK(u != NULL);
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        UT_CHECK(build(u, &got, SCENE3D_MODEL_EXPLOSION, stage, NULL) ==
                 SCENE3D_SKIN_BUILT_IN);
    }
    UT_CHECK(stageFile(&refusedFake, 0)->notes == 1 &&
             stageFile(&refusedFake, 0)->refused);
    UT_CHECK(stageFile(&refusedFake, 5)->notes == 0);

    /* Every stage there, stage 4 too big: all built-in, stage 4 told once,
       no other told anything. */
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        UT_CHECK(serve(&firstBad, modelOf(SCENE3D_MODEL_EXPLOSION, stage),
                       stage == 4 ? 2.5f : 1.0f));
    }
    w = skinOf(&firstBad);
    UT_CHECK(w != NULL);
    for (k = 0; k < 2; k++) {
        for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
            UT_CHECK_MSG(build(w, &got, SCENE3D_MODEL_EXPLOSION, stage, NULL) ==
                             SCENE3D_SKIN_BUILT_IN,
                         "stage %d with stage 4 refused", stage);
            UT_CHECK(builtIn(&want, SCENE3D_MODEL_EXPLOSION, stage, NULL));
            UT_CHECK(meshSame(&got, &want));
        }
    }
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        FakeFile *file = stageFile(&firstBad, stage);
        /* Those past the refused one are not asked for: nothing of them
           would be drawn. */
        UT_CHECK_MSG(file->asked == (stage <= 4 ? 1 : 0),
                     "stage %d asked %d times", stage, file->asked);
        UT_CHECK_MSG(file->notes == (stage == 4 ? 1 : 0), "stage %d noted %d",
                     stage, file->notes);
    }
    UT_CHECK(stageFile(&firstBad, 4)->refused);
    UT_CHECK_MSG(strstr(stageFile(&firstBad, 4)->reason,
                        "every stage of the explosion is drawn built-in") !=
                     NULL,
                 "%s", stageFile(&firstBad, 4)->reason);
    /* A drop asks again and finds the same. */
    scene3dSkinDrop(w);
    UT_CHECK(build(w, &got, SCENE3D_MODEL_EXPLOSION, 2, NULL) ==
             SCENE3D_SKIN_BUILT_IN);
    /* With stage 4 right again, every stage is the skin's. */
    UT_CHECK(serve(&firstBad, modelOf(SCENE3D_MODEL_EXPLOSION, 4), 1.0f));
    scene3dSkinDrop(w);
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        UT_CHECK(build(w, &got, SCENE3D_MODEL_EXPLOSION, stage, NULL) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(grouped(&want, SCENE3D_MODEL_EXPLOSION, stage, NULL));
        UT_CHECK(meshSame(&got, &want));
    }
    /* A stage out of range is the nearest there is, as the built-in has it. */
    UT_CHECK(build(w, &got, SCENE3D_MODEL_EXPLOSION, 9, NULL) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(grouped(&want, SCENE3D_MODEL_EXPLOSION, 7, NULL));
    UT_CHECK(meshSame(&got, &want));
done:
    scene3dSkinDestroy(s);
    scene3dSkinDestroy(t);
    scene3dSkinDestroy(u);
    scene3dSkinDestroy(w);
    fakeFree(&fake);
    fakeFree(&without);
    fakeFree(&refusedFake);
    fakeFree(&firstBad);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* The sample skin's shell and explosion, as Scene3dExport writes them into
 * the skin folder, are the built-in models grouped by part, in the colour the
 * view asks for them in and with no image; they are in the skin set and not
 * only in --all's. */
int run_scene3d_skin_effects_sample(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinImage image;
    Scene3dMesh got, want;
    int rc = 0, stage;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(modelOf(SCENE3D_MODEL_SHELL, 0) != NULL);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_SHELL, 0), 1.0f));
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        const Scene3dGltfModel *m = modelOf(SCENE3D_MODEL_EXPLOSION, stage);
        char name[32];
        UT_CHECK(m != NULL && !m->all);
        snprintf(name, sizeof(name), "explosion_%d", stage);
        UT_CHECK(strcmp(m->name, name) == 0);
        UT_CHECK(serve(&fake, m, 1.0f));
    }
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (stage = -1; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        int what = stage < 0 ? SCENE3D_MODEL_SHELL : SCENE3D_MODEL_EXPLOSION;
        int param = stage < 0 ? 0 : stage;
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildImage(s, &got, (Scene3dModelKind)what, param,
                                       kScene3dColourPlain, &image) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(image.id == 0 && image.rgba == NULL);
        UT_CHECK(grouped(&want, what, param, kScene3dColourPlain));
        UT_CHECK_MSG(meshSame(&got, &want), "stage %d", stage);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* Puts the built-in `model` in the provider with every vertex given texture
 * coordinates and an image of 16 by 16 whose pixels start at `seed`. */
static bool serveImage(Fake *f, const Scene3dGltfModel *model, unsigned seed) {
    Scene3dGltfImage image;
    Scene3dGltfBuffer b;
    Scene3dMesh built;
    FakeFile *file;
    char name[80];
    uint32_t i;
    bool ok;
    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&built);
    image.width = image.height = 16;
    image.rgba = (uint8_t *)malloc(16u * 16u * 4u);
    ok = model != NULL && image.rgba != NULL &&
         scene3dGltfModelBuild(&built, model->what, model->param, NULL);
    for (i = 0; ok && i < 16u * 16u * 4u; i++) {
        image.rgba[i] = (uint8_t)(i * 7u + seed);
    }
    for (i = 0; ok && i < built.vertCount; i++) {
        built.verts[i].uv[0] = built.verts[i].pos[0] + 2.0f;
        built.verts[i].uv[1] = built.verts[i].pos[2] + 2.0f;
    }
    ok = ok && scene3dGltfWriteImage(&b, &built, NULL, model->name, &image);
    if (ok) {
        snprintf(name, sizeof(name), "3d/%s.glb", model->name);
        file = fakeFind(f, name, true);
        ok = file != NULL;
        if (ok) {
            free(file->data);
            file->data = b.data;
            file->size = b.size;
            b.data = NULL;
        }
    }
    scene3dGltfImageFree(&image);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&built);
    return ok;
}

/* Files whose images are the very same, pixel for pixel, share one id, so
 * that their models are drawn with one texture: every stage of an explosion
 * painted from one image and the shell with it; a stage with an image one
 * pixel different has its own id. Under a cap that lets the images go, the
 * same is found again from the files. */
int run_scene3d_skin_image_same_id(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinImage image;
    Scene3dMesh got;
    unsigned id = 0, odd = 0;
    int rc = 0, stage, pass;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    loadModels();
    UT_CHECK(serveImage(&fake, modelOf(SCENE3D_MODEL_SHELL, 0), 3u));
    for (stage = 0; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        UT_CHECK(serveImage(&fake, modelOf(SCENE3D_MODEL_EXPLOSION, stage),
                            stage == 6 ? 4u : 3u));
    }
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (pass = 0; pass < 2; pass++) {
        for (stage = -1; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
            int what = stage < 0 ? SCENE3D_MODEL_SHELL : SCENE3D_MODEL_EXPLOSION;
            scene3dMeshClear(&got);
            UT_CHECK(scene3dSkinBuildImage(s, &got, (Scene3dModelKind)what,
                                           stage < 0 ? 0 : stage,
                                           kScene3dColourPlain, &image) ==
                     SCENE3D_SKIN_SKIN);
            UT_CHECK(image.id != 0 && image.rgba != NULL);
            if (stage == 6) {
                if (pass == 0) odd = image.id;
                UT_CHECK(image.id == odd);
                UT_CHECK(image.rgba[0] == 4u);
            } else {
                if (stage < 0 && pass == 0) id = image.id;
                UT_CHECK_MSG(image.id == id, "stage %d has id %u, not %u",
                             stage, image.id, id);
                UT_CHECK(image.rgba[0] == 3u);
            }
        }
        UT_CHECK(odd != id);
        UT_CHECK(scene3dSkinImageOf(s, id, &image) && image.rgba[0] == 3u);
        /* Let everything go; the files are read again. */
        scene3dSkinSetByteCap(s, 0);
        scene3dSkinSetByteCap(s, SCENE3D_SKIN_BYTES_MAX);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* A skin's tank on a boat put together from tank.glb and boat.glb stands at
 * the deck's height the skin says (BoatDeckHeight), measured again and told
 * again when that changes; the boat and the white water do not move. */
int run_scene3d_skin_boat_deck(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh low, high, tank;
    FakeFile *composed;
    const float raise = 0.2f - SCENE3D_BOAT_DECK_HEIGHT;
    uint32_t i, raised = 0;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&low);
    scene3dMeshInit(&high);
    scene3dMeshInit(&tank);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BOAT, 0), 1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    UT_CHECK(scene3dSkinBoatDeck(s) == SCENE3D_BOAT_DECK_HEIGHT);
    UT_CHECK(scene3dSkinBoatDeck(NULL) == SCENE3D_BOAT_DECK_HEIGHT);
    UT_CHECK(build(s, &low, SCENE3D_MODEL_TANK_BOAT, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &tank, SCENE3D_MODEL_TANK, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    composed = fakeFind(&fake, "3d/tank.glb on 3d/boat.glb", false);
    UT_CHECK(composed != NULL && composed->notes == 1);

    scene3dSkinSetBoatDeck(s, 0.2f);
    UT_CHECK(scene3dSkinBoatDeck(s) == 0.2f);
    UT_CHECK(build(s, &high, SCENE3D_MODEL_TANK_BOAT, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(high.vertCount == low.vertCount);
    UT_CHECK(high.indexCount == low.indexCount);
    for (i = 0; i < low.vertCount; i++) {
        float dy = high.verts[i].pos[1] - low.verts[i].pos[1];
        UT_CHECK(high.verts[i].pos[0] == low.verts[i].pos[0]);
        UT_CHECK(high.verts[i].pos[2] == low.verts[i].pos[2]);
        if (fabsf(dy - raise) < 1e-5f) {
            raised++;
        } else {
            UT_CHECK(dy == 0.0f);
        }
    }
    /* Every one of the tank's vertices, and none of the boat's or the
     * water's. */
    UT_CHECK(raised == tank.vertCount);
    /* Measured and told again at the new height. */
    UT_CHECK(composed->notes == 2 && !composed->refused);
    /* The same height again changes nothing. */
    scene3dSkinSetBoatDeck(s, 0.2f);
    UT_CHECK(build(s, &high, SCENE3D_MODEL_TANK_BOAT, 0, kOther) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK(composed->notes == 2);
    /* A drop keeps it: it is the skin's look, not one of its files. */
    scene3dSkinDrop(s);
    UT_CHECK(scene3dSkinBoatDeck(s) == 0.2f);
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&low);
    scene3dMeshFree(&high);
    scene3dMeshFree(&tank);
    return rc;
}

/* ---- the bird ---- */

static int s_remarks;

static void fakeRemark(void *ctx, const char *name, const char *how) {
    (void)ctx;
    (void)name;
    (void)how;
    s_remarks++;
}

/* Puts mesh m in the provider as 3d/bird.glb, with no team parts. */
static bool serveBird(Fake *f, const Scene3dMesh *m) {
    Scene3dGltfBuffer b;
    FakeFile *file;
    bool ok;
    scene3dGltfBufferInit(&b);
    ok = scene3dGltfWrite(&b, m, NULL, "bird");
    file = ok ? fakeFind(f, "3d/bird.glb", true) : NULL;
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

/* The highest point of m's vertices that are more than `out` from the
 * middle in x. */
static float highestOut(const Scene3dMesh *m, float out) {
    float top = -100.0f;
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        if (fabsf(m->verts[i].pos[0]) > out && m->verts[i].pos[1] > top) {
            top = m->verts[i].pos[1];
        }
    }
    return top;
}

/* The bird Scene3dExport writes for a skin, bird.glb, read as a skin's file:
 * at every beat and fade it is the built-in bird, vertex for vertex, in
 * place, colour, alpha and tag, its normals to a rounding; the file is asked
 * for once and read into a model once for all sixteen params, and noted
 * once as used. Its wings beat: tips up at the first beat and down at the
 * third, the body where it is. */
int run_scene3d_skin_bird(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, want, level;
    FakeFile *file;
    unsigned reads = 0;
    uint32_t i;
    int rc = 0, param, k;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    scene3dMeshInit(&level);
    UT_CHECK(modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST) != NULL);
    UT_CHECK(strcmp(modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST)->name,
                    "bird") == 0);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST),
                   1.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (param = 0; param < SCENE3D_BIRD_PARAMS; param++) {
        UT_CHECK_MSG(build(s, &got, SCENE3D_MODEL_BIRD, param,
                           kScene3dColourPlain) == SCENE3D_SKIN_SKIN,
                     "param %d is not the skin's", param);
        UT_CHECK(builtIn(&want, SCENE3D_MODEL_BIRD, param, kScene3dColourPlain));
        UT_CHECK(got.vertCount == want.vertCount &&
                 got.indexCount == want.indexCount);
        UT_CHECK(memcmp(got.indices, want.indices,
                        want.indexCount * sizeof(uint32_t)) == 0);
        for (i = 0; i < want.vertCount; i++) {
            const Scene3dVertex *a = &got.verts[i], *b = &want.verts[i];
            for (k = 0; k < 3; k++) {
                UT_CHECK_MSG(a->pos[k] == b->pos[k],
                             "param %d vertex %u axis %d: %.9g, not %.9g",
                             param, (unsigned)i, k, (double)a->pos[k],
                             (double)b->pos[k]);
                UT_CHECK_MSG(fabsf(a->normal[k] - b->normal[k]) < 1e-5f,
                             "param %d vertex %u normal %d: %.9g, not %.9g",
                             param, (unsigned)i, k, (double)a->normal[k],
                             (double)b->normal[k]);
            }
            for (k = 0; k < 2; k++) {
                UT_CHECK(a->uv[k] == b->uv[k] && a->tag[k] == b->tag[k]);
            }
            UT_CHECK_MSG(memcmp(a->rgba, b->rgba, 4) == 0,
                         "param %d vertex %u colour", param, (unsigned)i);
        }
        if (param == 1) {
            UT_CHECK(scene3dMeshAppend(&level, &got, NULL, NULL));
        }
    }
    file = fakeFind(&fake, "3d/bird.glb", false);
    UT_CHECK(file != NULL && file->asked == 1);
    UT_CHECK(file->notes == 1 && !file->refused);
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) == 1 && reads == 1);
    /* The beat: up at 0, down at 2, the body (within the wings' roots) the
       same at every beat. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, 0, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(build(s, &want, SCENE3D_MODEL_BIRD, 2, NULL) ==
             SCENE3D_SKIN_SKIN);
    UT_CHECK_MSG(highestOut(&got, 0.08f) > 0.08f &&
                     highestOut(&want, 0.08f) < -0.04f,
                 "tips at %.3f and %.3f", (double)highestOut(&got, 0.08f),
                 (double)highestOut(&want, 0.08f));
    for (i = 0; i < got.vertCount; i++) {
        if (fabsf(got.verts[i].pos[0]) > 0.0101f) continue;
        UT_CHECK(got.verts[i].pos[1] == want.verts[i].pos[1] &&
                 got.verts[i].pos[1] == level.verts[i].pos[1]);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    scene3dMeshFree(&level);
    return rc;
}

/* A bird.glb that does not read or is not the right size is the built-in
 * bird at every param, refused once with why, and not asked for again. */
int run_scene3d_skin_bird_refused(void) {
    static const float kScale[3] = { 1.0f, 3.0f, 0.2f };
    int rc = 0, k, param;
    Scene3dMesh got, want;
    Fake fake;
    Scene3dSkin *s = NULL;

    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    memset(&fake, 0, sizeof(fake));
    for (k = 0; k < 3; k++) {
        FakeFile *file;
        fakeFree(&fake);
        UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST),
                       kScale[k]));
        file = fakeFind(&fake, "3d/bird.glb", false);
        UT_CHECK(file != NULL && file->size > 100);
        /* Cut short: it does not read. */
        if (k == 0) file->size /= 2;
        scene3dSkinDestroy(s);
        s = skinOf(&fake);
        UT_CHECK(s != NULL);
        for (param = 0; param < SCENE3D_BIRD_PARAMS; param++) {
            UT_CHECK_MSG(build(s, &got, SCENE3D_MODEL_BIRD, param, NULL) ==
                             SCENE3D_SKIN_BUILT_IN,
                         "scale %g param %d was taken", (double)kScale[k],
                         param);
            UT_CHECK(builtIn(&want, SCENE3D_MODEL_BIRD, param, NULL));
            UT_CHECK(meshSame(&got, &want));
        }
        UT_CHECK(file->asked == 1);
        UT_CHECK_MSG(file->notes == 1 && file->refused && file->reason[0],
                     "scale %g noted %d times", (double)kScale[k],
                     file->notes);
        printf("  bird.glb %s: %s\n",
               k == 0 ? "cut short" : k == 1 ? "three times" : "a fifth",
               file->reason);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* A bird of the author's own: a body and two level wings out to 0.2 either
 * side, the right wing named wing_glow. Each wing turns up about its own
 * innermost point, its tip d out going d cos(raise) out and d sin(raise) up,
 * and is drawn as plain or glowing in its normal's length, with no tag; the
 * top of a wing faces up and out at the raise. A bird with no wings is used
 * as it is and remarked on once; a wing on another model is drawn where it
 * is. */
int run_scene3d_skin_bird_wings(void) {
    static const uint8_t kBody[4] = { 200, 60, 220, 255 };
    Fake fake;
    Scene3dSkinProvider p;
    Scene3dSkin *s = NULL;
    Scene3dMesh bird, got;
    uint32_t i, wings;
    int rc = 0, flap, tips = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&bird);
    scene3dMeshInit(&got);
    {
        float lo[3] = { -0.03f, -0.02f, -0.08f }, hi[3] = { 0.03f, 0.02f, 0.06f };
        UT_CHECK(scene3dMeshAddBox(&bird, lo, hi, kBody, SCENE3D_FACE_ALL));
    }
    wings = bird.vertCount;
    {
        float lo[3] = { 0.03f, -0.004f, -0.03f }, hi[3] = { 0.2f, 0.004f, 0.03f };
        UT_CHECK(scene3dMeshAddBox(&bird, lo, hi, kBody, SCENE3D_FACE_ALL));
        lo[0] = -0.2f;
        hi[0] = -0.03f;
        UT_CHECK(scene3dMeshAddBox(&bird, lo, hi, kBody, SCENE3D_FACE_ALL));
    }
    for (i = wings; i < bird.vertCount; i++) {
        bird.verts[i].tag[0] = SCENE3D_MATERIAL_WING;
        bird.verts[i].tag[1] = bird.verts[i].pos[0] > 0.0f
                                   ? SCENE3D_MATERIAL_GLOW
                                   : SCENE3D_MATERIAL_PLAIN;
    }
    UT_CHECK(serveBird(&fake, &bird));
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.note = fakeNote;
    p.remark = fakeRemark;
    p.ctx = &fake;
    s = scene3dSkinCreate();
    UT_CHECK(s != NULL);
    scene3dSkinSetProvider(s, &p);
    s_remarks = 0;
    for (flap = 0; flap < SCENE3D_BIRD_FLAPS; flap++) {
        float raise = scene3dModelBirdRaise(flap);
        UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, flap, NULL) ==
                 SCENE3D_SKIN_SKIN);
        UT_CHECK(got.vertCount == bird.vertCount);
        for (i = 0; i < got.vertCount; i++) {
            const Scene3dVertex *v = &got.verts[i];
            float length = sqrtf(v->normal[0] * v->normal[0] +
                                 v->normal[1] * v->normal[1] +
                                 v->normal[2] * v->normal[2]);
            UT_CHECK(!SCENE3D_VERTEX_NAMED(v));
            if (i < wings) {
                UT_CHECK(fabsf(length - SCENE3D_MATERIAL_PLAIN) < 1e-4f);
                UT_CHECK(v->pos[0] == bird.verts[i].pos[0] &&
                         v->pos[1] == bird.verts[i].pos[1]);
                continue;
            }
            UT_CHECK_MSG(fabsf(length - (v->pos[0] > 0.0f
                                             ? SCENE3D_MATERIAL_GLOW
                                             : SCENE3D_MATERIAL_PLAIN)) < 1e-4f,
                         "a wing's normal is %.4f long", (double)length);
            if (fabsf(bird.verts[i].pos[0]) > 0.19f &&
                bird.verts[i].pos[1] > 0.0f) {
                /* A tip on the top face. */
                float d = 0.2f - 0.03f;
                float side = bird.verts[i].pos[0] > 0.0f ? 1.0f : -1.0f;
                UT_CHECK(fabsf(v->pos[0] - side * (0.03f + d * cosf(raise))) <
                         1e-6f);
                UT_CHECK(fabsf(v->pos[1] - (0.004f + d * sinf(raise))) < 1e-6f);
                if (v->normal[1] > 0.5f * length) {
                    UT_CHECK(fabsf(v->normal[0] / length + side * sinf(raise)) <
                             1e-5f);
                    UT_CHECK(fabsf(v->normal[1] / length - cosf(raise)) <
                             1e-5f);
                }
                tips++;
            }
        }
    }
    UT_CHECK(tips > 0);
    UT_CHECK(s_remarks == 0);
    /* With no wings it is drawn as it is, and remarked on once. */
    for (i = 0; i < bird.vertCount; i++) {
        bird.verts[i].tag[0] = SCENE3D_TAG_NONE;
        bird.verts[i].tag[1] = 0.0f;
    }
    UT_CHECK(serveBird(&fake, &bird));
    scene3dSkinDrop(s);
    for (flap = 0; flap < SCENE3D_BIRD_PARAMS; flap++) {
        UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, flap, NULL) ==
                 SCENE3D_SKIN_SKIN);
        for (i = 0; i < got.vertCount; i++) {
            UT_CHECK(got.verts[i].pos[1] == bird.verts[i].pos[1]);
            UT_CHECK((int)got.verts[i].rgba[3] ==
                     scene3dModelBirdAlpha(flap / SCENE3D_BIRD_FLAPS));
        }
    }
    UT_CHECK(s_remarks == 1);
    /* A mine with a wing: drawn where it is, as plain. */
    scene3dMeshClear(&bird);
    UT_CHECK(scene3dModelBuild(&bird, SCENE3D_MODEL_MINE, 0, NULL));
    for (i = 0; i < bird.vertCount; i++) {
        float *n = bird.verts[i].normal;
        float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length > 0.0f) {
            n[0] /= length;
            n[1] /= length;
            n[2] /= length;
        } else {
            n[1] = 1.0f;
        }
        bird.verts[i].tag[0] = SCENE3D_MATERIAL_WING;
        bird.verts[i].tag[1] = SCENE3D_MATERIAL_PLAIN;
    }
    {
        Scene3dGltfBuffer b;
        FakeFile *file;
        scene3dGltfBufferInit(&b);
        UT_CHECK(scene3dGltfWrite(&b, &bird, NULL, "mine"));
        file = fakeFind(&fake, "3d/mine.glb", true);
        UT_CHECK(file != NULL);
        file->data = b.data;
        file->size = b.size;
    }
    UT_CHECK(build(s, &got, SCENE3D_MODEL_MINE, 0, NULL) == SCENE3D_SKIN_SKIN);
    UT_CHECK(got.vertCount == bird.vertCount);
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK(!SCENE3D_VERTEX_NAMED(&got.verts[i]));
        UT_CHECK(got.verts[i].pos[0] == bird.verts[i].pos[0] &&
                 got.verts[i].pos[1] == bird.verts[i].pos[1] &&
                 got.verts[i].pos[2] == bird.verts[i].pos[2]);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&bird);
    scene3dMeshFree(&got);
    return rc;
}

/* ---- a model's maps ---- */

/* Puts the built-in `model` in the provider as serveImage does, its image
 * starting at `seed`, with a normal map and a finish map where maps is true,
 * at normal scale `scale`. */
static bool serveMaps(Fake *f, const Scene3dGltfModel *model, unsigned seed,
                      bool withMaps, float scale) {
    Scene3dGltfImage image;
    Scene3dGltfMaps maps;
    Scene3dGltfBuffer b;
    Scene3dMesh built;
    FakeFile *file;
    char name[80];
    uint32_t i;
    bool ok;
    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&built);
    memset(&maps, 0, sizeof(maps));
    maps.normalScale = scale;
    image.width = image.height = 16;
    maps.normal.width = maps.normal.height = 16;
    maps.finish.width = maps.finish.height = 16;
    image.rgba = (uint8_t *)malloc(16u * 16u * 4u);
    maps.normal.rgba = (uint8_t *)malloc(16u * 16u * 4u);
    maps.finish.rgba = (uint8_t *)malloc(16u * 16u * 4u);
    ok = model != NULL && image.rgba != NULL && maps.normal.rgba != NULL &&
         maps.finish.rgba != NULL &&
         scene3dGltfModelBuild(&built, model->what, model->param, NULL);
    for (i = 0; ok && i < 16u * 16u * 4u; i++) {
        image.rgba[i] = (uint8_t)(i * 7u + seed);
        maps.normal.rgba[i] = i % 4u == 3u ? 255 : (uint8_t)(i * 5u + 1u);
        maps.finish.rgba[i] = i % 4u == 3u ? 255 : (uint8_t)(i * 3u + 2u);
    }
    for (i = 0; ok && i < built.vertCount; i++) {
        built.verts[i].uv[0] = built.verts[i].pos[0] + 2.0f;
        built.verts[i].uv[1] = built.verts[i].pos[2] + 2.0f;
    }
    ok = ok && scene3dGltfWriteMaps(&b, &built, NULL, model->name, &image,
                                    withMaps ? &maps : NULL);
    if (ok) {
        snprintf(name, sizeof(name), "3d/%s.glb", model->name);
        file = fakeFind(f, name, true);
        ok = file != NULL;
        if (ok) {
            free(file->data);
            file->data = b.data;
            file->size = b.size;
            b.data = NULL;
        }
    }
    scene3dGltfImageFree(&image);
    scene3dGltfMapsFree(&maps);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&built);
    return ok;
}

/* A file's maps come with its image: handed over with the model and by id,
 * the very pixels written, counted in what the skin holds, and read again
 * once the cap has let them go. A file with the same image and no maps, or
 * the same maps at another scale, has an id of its own; one with the same
 * image and maps shares the id. A file with no maps hands over none. */
int run_scene3d_skin_image_maps(void) {
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dSkinImage image;
    Scene3dMesh got;
    unsigned tankId = 0;
    size_t held;
    uint32_t i;
    int rc = 0, pass;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    loadModels();
    UT_CHECK(serveMaps(&fake, modelOf(SCENE3D_MODEL_TANK, 0), 3u, true, 1.0f));
    UT_CHECK(serveMaps(&fake, modelOf(SCENE3D_MODEL_SHELL, 0), 3u, false, 1.0f));
    UT_CHECK(serveMaps(&fake, modelOf(SCENE3D_MODEL_WRECK, 0), 3u, true, 1.0f));
    UT_CHECK(serveMaps(&fake, modelOf(SCENE3D_MODEL_MINE, 0), 3u, true, 2.0f));
    s = skinOf(&fake);
    UT_CHECK(s != NULL);
    for (pass = 0; pass < 2; pass++) {
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_TANK, 0, kOther,
                                       &image) == SCENE3D_SKIN_SKIN);
        UT_CHECK(image.id != 0 && image.rgba != NULL && image.normal != NULL &&
                 image.finish != NULL && image.normalScale == 1.0f);
        if (pass == 0) tankId = image.id;
        UT_CHECK(image.id == tankId);
        for (i = 0; i < 16u * 16u * 4u; i++) {
            UT_CHECK(image.rgba[i] == (uint8_t)(i * 7u + 3u));
            UT_CHECK(image.normal[i] ==
                     (i % 4u == 3u ? 255 : (uint8_t)(i * 5u + 1u)));
            UT_CHECK(image.finish[i] ==
                     (i % 4u == 3u ? 255 : (uint8_t)(i * 3u + 2u)));
        }
        if (pass == 0) {
            held = scene3dSkinBytesHeld(s);
            UT_CHECK(held >= fakeFind(&fake, "3d/tank.glb", false)->size +
                                 3u * 16u * 16u * 4u);
        }
        UT_CHECK(scene3dSkinImageOf(s, tankId, &image) && image.normal != NULL &&
                 image.finish != NULL && image.normal[0] == 1u);

        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_SHELL, 0, kOther,
                                       &image) == SCENE3D_SKIN_SKIN);
        UT_CHECK(image.id != 0 && image.id != tankId && image.normal == NULL &&
                 image.finish == NULL);
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_WRECK, 0, kOther,
                                       &image) == SCENE3D_SKIN_SKIN);
        UT_CHECK(image.id == tankId && image.normal != NULL);
        scene3dMeshClear(&got);
        UT_CHECK(scene3dSkinBuildImage(s, &got, SCENE3D_MODEL_MINE, 0, kOther,
                                       &image) == SCENE3D_SKIN_SKIN);
        UT_CHECK(image.id != tankId && image.normalScale == 2.0f);
        /* Let everything go; the files are read again. */
        scene3dSkinSetByteCap(s, 0);
        scene3dSkinSetByteCap(s, SCENE3D_SKIN_BYTES_MAX);
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    return rc;
}

/* ---- gulls and ducks ---- */

/* A skin whose provider says whether it holds anything in 3d/. */
static Scene3dSkin *skinHolding(Fake *f, bool holds3d) {
    Scene3dSkinProvider p;
    Scene3dSkin *s = scene3dSkinCreate();
    memset(&p, 0, sizeof(p));
    p.fetch = fakeFetch;
    p.note = fakeNote;
    p.ctx = f;
    p.holds3d = holds3d;
    scene3dSkinSetProvider(s, &p);
    return s;
}

/* got and want the same bird: places exactly, normals to a rounding, tags,
 * texture coordinates and colours exactly. */
static bool birdSame(const Scene3dMesh *got, const Scene3dMesh *want) {
    uint32_t i;
    int k;
    if (got->vertCount != want->vertCount ||
        got->indexCount != want->indexCount ||
        memcmp(got->indices, want->indices,
               want->indexCount * sizeof(uint32_t)) != 0) {
        return false;
    }
    for (i = 0; i < want->vertCount; i++) {
        const Scene3dVertex *a = &got->verts[i], *b = &want->verts[i];
        for (k = 0; k < 3; k++) {
            if (a->pos[k] != b->pos[k] ||
                fabsf(a->normal[k] - b->normal[k]) >= 1e-5f) {
                return false;
            }
        }
        for (k = 0; k < 2; k++) {
            if (a->uv[k] != b->uv[k] || a->tag[k] != b->tag[k]) return false;
        }
        if (memcmp(a->rgba, b->rgba, 4) != 0) return false;
    }
    return true;
}

/* The three files Scene3dExport writes, gull.glb, duck.glb and
 * duck_sitting.glb, read as a skin's: the view draws both kinds, and every
 * gull and duck param is the built-in's, vertex for vertex (the wings
 * posed for each beat as bird.glb's are, faded as the built-in fades); each
 * file is asked for once, read into a model once and noted once as used.
 * A gull file recoloured is drawn in its own colours, and its wings beat:
 * tips up at the first beat and down at the third, the body where it is. */
int run_scene3d_skin_water_birds(void) {
    static const int kFirst[2] = { SCENE3D_BIRD_GULL, SCENE3D_BIRD_DUCK };
    static const char *const kName[3] = { "3d/gull.glb", "3d/duck.glb",
                                          "3d/duck_sitting.glb" };
    static const uint8_t kRed[4] = { 220, 30, 40, 255 };
    Fake fake;
    Scene3dSkin *s = NULL;
    Scene3dMesh got, want;
    unsigned reads = 0;
    bool gulls = false, ducks = false;
    uint32_t i;
    int rc = 0, k, param;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);
    UT_CHECK(strcmp(modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST)->name,
                    "gull") == 0);
    UT_CHECK(strcmp(modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST)->name,
                    "duck") == 0);
    UT_CHECK(strcmp(modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING)->name,
                    "duck_sitting") == 0);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST),
                   1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST),
                   1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING),
                   1.0f));
    s = skinHolding(&fake, true);
    UT_CHECK(s != NULL);
    scene3dSkinWaterBirds(s, false, &gulls, &ducks);
    UT_CHECK(gulls && ducks);
    for (k = 0; k < 2; k++) {
        for (param = kFirst[k]; param < kFirst[k] + SCENE3D_BIRD_PARAMS;
             param++) {
            UT_CHECK_MSG(build(s, &got, SCENE3D_MODEL_BIRD, param,
                               kScene3dColourPlain) == SCENE3D_SKIN_SKIN,
                         "param %d is not the skin's", param);
            UT_CHECK(builtIn(&want, SCENE3D_MODEL_BIRD, param,
                             kScene3dColourPlain));
            UT_CHECK_MSG(birdSame(&got, &want), "param %d is not the built-in",
                         param);
        }
    }
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING,
                   kScene3dColourPlain) == SCENE3D_SKIN_SKIN);
    UT_CHECK(builtIn(&want, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING,
                     kScene3dColourPlain));
    UT_CHECK(birdSame(&got, &want));
    for (k = 0; k < 3; k++) {
        FakeFile *file = fakeFind(&fake, kName[k], false);
        UT_CHECK_MSG(file != NULL && file->asked == 1, "%s asked for", kName[k]);
        UT_CHECK_MSG(file->notes == 1 && !file->refused, "%s noted %d times",
                     kName[k], file->notes);
    }
    UT_CHECK(scene3dSkinMeshesHeld(s, NULL, &reads) == 3 && reads == 3);
    /* The forest's bird is not the gull: with no bird.glb it is built in. */
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, 0, NULL) ==
             SCENE3D_SKIN_BUILT_IN);

    /* A gull of the author's own colour: drawn in it, and beating. */
    {
        Scene3dMesh m;
        Scene3dGltfBuffer b;
        FakeFile *file = fakeFind(&fake, "3d/gull.glb", false);
        scene3dMeshInit(&m);
        scene3dGltfBufferInit(&b);
        UT_CHECK(scene3dModelBird(&m, SCENE3D_BIRD_GULL_REST));
        for (i = 0; i < m.vertCount; i++) memcpy(m.verts[i].rgba, kRed, 4);
        UT_CHECK(scene3dGltfWrite(&b, &m, NULL, "gull"));
        free(file->data);
        file->data = b.data;
        file->size = b.size;
        scene3dMeshFree(&m);
        scene3dSkinDrop(s);
        UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL,
                       kScene3dColourPlain) == SCENE3D_SKIN_SKIN);
        for (i = 0; i < got.vertCount; i++) {
            UT_CHECK(memcmp(got.verts[i].rgba, kRed, 4) == 0);
        }
        UT_CHECK(build(s, &want, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL + 2,
                       kScene3dColourPlain) == SCENE3D_SKIN_SKIN);
        UT_CHECK_MSG(highestOut(&got, 0.1f) > 0.1f &&
                         highestOut(&want, 0.1f) < -0.04f,
                     "tips at %.3f and %.3f", (double)highestOut(&got, 0.1f),
                     (double)highestOut(&want, 0.1f));
        for (i = 0; i < got.vertCount; i++) {
            if (fabsf(got.verts[i].pos[0]) > 0.0101f) continue;
            UT_CHECK(got.verts[i].pos[1] == want.verts[i].pos[1]);
        }
    }
done:
    scene3dSkinDestroy(s);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* Which gulls and ducks are drawn, by what the skin is:
 * - no skin, a skin with no provider, and a skin of 2D art alone (nothing
 *   in 3d/, the built-in look): both, built in;
 * - a skin with a look of its own and no files: neither;
 * - a skin with a 3d folder and gull.glb alone: gulls, no ducks, and
 *   nothing said of the ducks, which the skin simply does not give;
 * - one duck file alone, either of them: no ducks, and the provider told
 *   of the one there why it is not drawn;
 * - both duck files with duck_sitting.glb too big: no ducks, the sitting
 *   duck refused with why and the flying duck told that its partner was
 *   refused;
 * - a 3d folder with neither: neither.
 * Each file is asked for once however often the view asks. */
int run_scene3d_skin_water_birds_hidden(void) {
    Fake fake;
    Scene3dSkin *s = NULL, *bare = NULL;
    Scene3dMesh got, want;
    bool gulls, ducks;
    FakeFile *fly, *sit;
    int rc = 0, k;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&got);
    scene3dMeshInit(&want);

    /* No skin, no provider. */
    gulls = ducks = false;
    scene3dSkinWaterBirds(NULL, true, &gulls, &ducks);
    UT_CHECK(gulls && ducks);
    bare = scene3dSkinCreate();
    gulls = ducks = false;
    scene3dSkinWaterBirds(bare, true, &gulls, &ducks);
    UT_CHECK(gulls && ducks);

    /* 2D art alone: built in, the gull and the ducks drawn as the
     * built-in's. */
    s = skinHolding(&fake, false);
    gulls = ducks = false;
    scene3dSkinWaterBirds(s, false, &gulls, &ducks);
    UT_CHECK(gulls && ducks);
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL + 5, NULL) ==
             SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(builtIn(&want, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL + 5, NULL));
    UT_CHECK(meshSame(&got, &want));
    UT_CHECK(build(s, &got, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING, NULL) ==
             SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(fake.notes == 0);
    /* The same skin with a look of its own (Look=Miniature, no files). */
    scene3dSkinWaterBirds(s, true, &gulls, &ducks);
    UT_CHECK(!gulls && !ducks);
    scene3dSkinDestroy(s);
    s = NULL;

    /* A 3d folder with gull.glb alone. */
    fakeFree(&fake);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST),
                   1.0f));
    s = skinHolding(&fake, true);
    for (k = 0; k < 3; k++) {
        gulls = false;
        ducks = true;
        scene3dSkinWaterBirds(s, false, &gulls, &ducks);
        UT_CHECK(gulls && !ducks);
    }
    UT_CHECK(fakeFind(&fake, "3d/gull.glb", false)->asked == 1);
    UT_CHECK(fakeFind(&fake, "3d/duck.glb", false)->asked == 1);
    UT_CHECK(fakeFind(&fake, "3d/duck_sitting.glb", false)->asked == 1);
    UT_CHECK(fakeFind(&fake, "3d/duck.glb", false)->notes == 0);
    UT_CHECK(fakeFind(&fake, "3d/duck_sitting.glb", false)->notes == 0);
    scene3dSkinDestroy(s);
    s = NULL;

    /* One duck file alone, each way round. */
    for (k = 0; k < 2; k++) {
        const char *there = k == 0 ? "3d/duck.glb" : "3d/duck_sitting.glb";
        const char *other = k == 0 ? "duck_sitting.glb" : "duck.glb";
        FakeFile *file;
        fakeFree(&fake);
        UT_CHECK(serve(&fake,
                       modelOf(SCENE3D_MODEL_BIRD, k == 0
                                                       ? SCENE3D_BIRD_DUCK_REST
                                                       : SCENE3D_BIRD_SITTING),
                       1.0f));
        s = skinHolding(&fake, true);
        gulls = ducks = true;
        scene3dSkinWaterBirds(s, false, &gulls, &ducks);
        scene3dSkinWaterBirds(s, false, &gulls, &ducks);
        UT_CHECK(!gulls && !ducks);
        file = fakeFind(&fake, there, false);
        UT_CHECK(file != NULL && file->asked == 1);
        UT_CHECK_MSG(file->notes == 1 && file->refused &&
                         strstr(file->reason, other) != NULL,
                     "%s: %d notes, \"%s\"", there, file->notes, file->reason);
        printf("  %s alone: %s\n", there, file->reason);
        scene3dSkinDestroy(s);
        s = NULL;
    }

    /* Both, the sitting duck three times too big. */
    fakeFree(&fake);
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST),
                   1.0f));
    UT_CHECK(serve(&fake, modelOf(SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING),
                   3.0f));
    s = skinHolding(&fake, true);
    scene3dSkinWaterBirds(s, false, &gulls, &ducks);
    UT_CHECK(!ducks);
    fly = fakeFind(&fake, "3d/duck.glb", false);
    sit = fakeFind(&fake, "3d/duck_sitting.glb", false);
    UT_CHECK(sit->notes == 1 && sit->refused &&
             strstr(sit->reason, "no ducks are drawn") != NULL);
    UT_CHECK(fly->notes == 1 && fly->refused &&
             strstr(fly->reason, "has refused") != NULL);
    printf("  duck_sitting.glb too big: %s\n", sit->reason);
    printf("  duck.glb beside it: %s\n", fly->reason);
    scene3dSkinDestroy(s);
    s = NULL;

    /* A 3d folder with neither. */
    fakeFree(&fake);
    s = skinHolding(&fake, true);
    scene3dSkinWaterBirds(s, false, &gulls, &ducks);
    UT_CHECK(!gulls && !ducks);
    UT_CHECK(fake.notes == 0);
done:
    scene3dSkinDestroy(s);
    scene3dSkinDestroy(bare);
    fakeFree(&fake);
    scene3dMeshFree(&got);
    scene3dMeshFree(&want);
    return rc;
}

/* What the game's skin host tells the skin of a skin folder
 * (skinSourceHasFolder "3d"): a folder of 2D art alone holds nothing in
 * 3d/, its look is the built-in one and its gulls and ducks are drawn; nor
 * does one whose 3d/ holds only a folder; one file directly in 3d/, in any
 * case, is enough. */
#define WATER_BIRDS_DIR "scene3d_water_birds_skin_dir"
int run_scene3d_skin_holds_3d(void) {
    SkinSource *src = NULL;
    FILE *f;
    int rc = 0;

    SDL_CreateDirectory(WATER_BIRDS_DIR);
    f = fopen(WATER_BIRDS_DIR "/skin.ini", "wb");
    UT_CHECK(f != NULL);
    fputs("[Skin]\nName=Birds\n", f);
    fclose(f);
    f = fopen(WATER_BIRDS_DIR "/grass.png", "wb");
    UT_CHECK(f != NULL);
    fputs("x", f);
    fclose(f);
    src = skinSourceOpen(WATER_BIRDS_DIR);
    UT_CHECK(src != NULL);
    UT_CHECK(!skinSourceHasFolder(src, "3d"));
    /* Its skin.ini says nothing of the 3D view, so the look the host makes
       of it is the built-in one: the gulls and ducks are the built-in's. */
    {
        SkinInfo info;
        Scene3dLook look;
        bool gulls = false, ducks = false;
        Fake fake;
        Scene3dSkin *s;
        skinSourceReadIni(src, &info);
        scene3dLookFromSkin(&look, &info.scene3d);
        scene3dLookSetPalette(&look, &info.scene3dPalette);
        scene3dLookSetBuildings(&look, &info.scene3dBuildings);
        scene3dLookSetCover(&look, &info.scene3dCover);
        UT_CHECK(scene3dLookIsBuiltIn(&look));
        memset(&fake, 0, sizeof(fake));
        s = skinHolding(&fake, skinSourceHasFolder(src, "3d"));
        scene3dSkinWaterBirds(s, !scene3dLookIsBuiltIn(&look), &gulls, &ducks);
        UT_CHECK(gulls && ducks);
        scene3dSkinDestroy(s);
        fakeFree(&fake);
    }
    skinSourceClose(src);
    SDL_CreateDirectory(WATER_BIRDS_DIR "/3d");
    SDL_CreateDirectory(WATER_BIRDS_DIR "/3d/work");
    f = fopen(WATER_BIRDS_DIR "/3d/work/gull.blend", "wb");
    UT_CHECK(f != NULL);
    fputs("x", f);
    fclose(f);
    src = skinSourceOpen(WATER_BIRDS_DIR);
    UT_CHECK(src != NULL);
    UT_CHECK(!skinSourceHasFolder(src, "3d"));
    skinSourceClose(src);
    f = fopen(WATER_BIRDS_DIR "/3d/Gull.GLB", "wb");
    UT_CHECK(f != NULL);
    fputs("x", f);
    fclose(f);
    src = skinSourceOpen(WATER_BIRDS_DIR);
    UT_CHECK(src != NULL);
    UT_CHECK(skinSourceHasFolder(src, "3d"));
    UT_CHECK(skinSourceHasFolder(src, "3D"));
    UT_CHECK(!skinSourceHasFolder(src, "sounds"));
done:
    skinSourceClose(src);
    remove(WATER_BIRDS_DIR "/3d/Gull.GLB");
    remove(WATER_BIRDS_DIR "/3d/work/gull.blend");
    SDL_RemovePath(WATER_BIRDS_DIR "/3d/work");
    SDL_RemovePath(WATER_BIRDS_DIR "/3d");
    remove(WATER_BIRDS_DIR "/grass.png");
    remove(WATER_BIRDS_DIR "/skin.ini");
    SDL_RemovePath(WATER_BIRDS_DIR);
    return rc;
}

/* What a skin host tells its view (scene3d_skin_host.c), seen through the
 * two calls it makes on one: the provider and share key it gives, and how
 * often. The view itself is never touched. */
static int s_hostModelsCalls;
static bool s_hostModelsProvider;
static uint64_t s_hostModelsShare;
static int s_hostLookCalls;

void scene3dViewSetSkinModels(Scene3dView *v,
                              const struct Scene3dSkinProvider *provider,
                              uint64_t share) {
    (void)v;
    s_hostModelsCalls++;
    s_hostModelsProvider = provider != NULL;
    s_hostModelsShare = share;
    /* The ctx is the skin's once given: handed back, as a share made
       already would. */
    if (provider != NULL && provider->drop != NULL) {
        provider->drop(provider->ctx);
    }
}

void scene3dViewSetLook(Scene3dView *v, const struct Scene3dLook *look) {
    (void)v;
    (void)look;
    s_hostLookCalls++;
}

/* A skin a host chooses (scene3dSkinHostChoose): a folder opened and kept,
 * one that does not open leaving the choice as it was, "" the built-in look
 * and NULL the active skin again. Its view is told of it once, with the
 * chosen source's serial as the share's key; told again after Forget with
 * the same key, so a view made after another takes the models kept from
 * it; and the choice goes with Release. */
#define HOST_CHOOSE_DIR "scene3d_skin_host_choose_dir"
int run_scene3d_skin_host_choose(void) {
    Scene3dSkinHost h;
    int view = 0;
    Scene3dView *fakeView = (Scene3dView *)(void *)&view;
    SkinSource *kept;
    uint64_t serial;
    FILE *f;
    int rc = 0;

    memset(&h, 0, sizeof h);
    SDL_CreateDirectory(HOST_CHOOSE_DIR);
    f = fopen(HOST_CHOOSE_DIR "/skin.ini", "wb");
    UT_CHECK(f != NULL);
    fputs("[Skin]\nName=Chosen\n", f);
    fclose(f);

    UT_CHECK(!scene3dSkinHostChoose(NULL, HOST_CHOOSE_DIR));
    UT_CHECK(scene3dSkinHostChoose(&h, HOST_CHOOSE_DIR));
    UT_CHECK(h.chosen && h.own != NULL && h.ownPath != NULL);
    UT_CHECK(strcmp(h.ownPath, HOST_CHOOSE_DIR) == 0);
    kept = h.own;
    serial = skinSourceSerial(h.own);
    UT_CHECK(serial != 0);

    /* A path that does not open: false, the choice as it was. */
    UT_CHECK(!scene3dSkinHostChoose(&h, HOST_CHOOSE_DIR "/no_such_skin"));
    UT_CHECK(h.chosen && h.own == kept && strcmp(h.ownPath, HOST_CHOOSE_DIR) == 0);

    /* The view told of the chosen skin, its models and its look, once. */
    s_hostModelsCalls = s_hostLookCalls = 0;
    scene3dSkinHostSync(&h, fakeView, "test");
    UT_CHECK(s_hostModelsCalls == 1 && s_hostLookCalls == 1);
    UT_CHECK(s_hostModelsProvider && s_hostModelsShare == serial);
    scene3dSkinHostSync(&h, fakeView, "test");
    UT_CHECK(s_hostModelsCalls == 1);

    /* A new view: told again, with the same key and the same source. */
    scene3dSkinHostForget(&h);
    UT_CHECK(h.chosen && h.own == kept);
    scene3dSkinHostSync(&h, fakeView, "test");
    UT_CHECK(s_hostModelsCalls == 2 && s_hostModelsShare == serial);

    /* "": the built-in look, no source, told with no provider. */
    UT_CHECK(scene3dSkinHostChoose(&h, ""));
    UT_CHECK(h.chosen && h.own == NULL && h.ownPath == NULL);
    scene3dSkinHostSync(&h, fakeView, "test");
    UT_CHECK(s_hostModelsCalls == 3 && !s_hostModelsProvider && s_hostModelsShare == 0);

    /* NULL: the active skin again, nothing chosen. */
    UT_CHECK(scene3dSkinHostChoose(&h, HOST_CHOOSE_DIR));
    UT_CHECK(scene3dSkinHostChoose(&h, NULL));
    UT_CHECK(!h.chosen && h.own == NULL && h.ownPath == NULL);

    /* Release forgets a choice. */
    UT_CHECK(scene3dSkinHostChoose(&h, HOST_CHOOSE_DIR));
    scene3dSkinHostRelease(&h);
    UT_CHECK(!h.chosen && h.own == NULL && h.ownPath == NULL && !h.told);
done:
    scene3dSkinHostRelease(&h);
    remove(HOST_CHOOSE_DIR "/skin.ini");
    SDL_RemovePath(HOST_CHOOSE_DIR);
    return rc;
}
