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
 * The 3D view's models written as glTF binary files
 * (scene3d_gltf.c): the container's header and chunks, the
 * JSON's accessors against the bytes they point into, the
 * part names a skin author sees, and that the file holds
 * every vertex and index of the mesh in the order
 * scene3dGltfGroup gives; and the reader: every model read
 * back as it was written, in any team's colour, with _TAG
 * left out, from files laid out as Blender lays them out,
 * the files it refuses, and whether a model is the size of
 * the built-in it stands in for. And a model's image:
 * written and read back pixel for pixel, its texture
 * coordinates kept or moved by whole repeats, its
 * transform applied, the textured files refused, the team
 * colour under it, and how far a textured track's
 * coordinates move round its loop.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "cJSON.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"

static uint32_t readU32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int intOf(const cJSON *obj, const char *key, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

/* How many bytes one element of an accessor takes. */
static int elementSize(const cJSON *acc) {
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(acc, "type");
    int comp = intOf(acc, "componentType", 0), n = 0, size = 0;
    if (!cJSON_IsString(type)) return 0;
    if (strcmp(type->valuestring, "SCALAR") == 0) n = 1;
    if (strcmp(type->valuestring, "VEC2") == 0) n = 2;
    if (strcmp(type->valuestring, "VEC3") == 0) n = 3;
    if (strcmp(type->valuestring, "VEC4") == 0) n = 4;
    if (comp == 5126 || comp == 5125) size = 4;
    if (comp == 5121) size = 1;
    return n * size;
}

/* Where accessor `index` starts in bin, checked against its buffer view,
 * or NULL. */
static const uint8_t *accessorData(const cJSON *root, const uint8_t *bin,
                                   uint32_t binLength, int index,
                                   uint32_t *count, int expectSize) {
    const cJSON *accs = cJSON_GetObjectItemCaseSensitive(root, "accessors");
    const cJSON *views = cJSON_GetObjectItemCaseSensitive(root, "bufferViews");
    const cJSON *acc = cJSON_GetArrayItem(accs, index), *view;
    int viewIndex, offset, length, accOffset, size;
    if (acc == NULL) return NULL;
    viewIndex = intOf(acc, "bufferView", -1);
    view = cJSON_GetArrayItem(views, viewIndex);
    if (view == NULL || intOf(view, "buffer", -1) != 0) return NULL;
    offset = intOf(view, "byteOffset", 0);
    length = intOf(view, "byteLength", -1);
    accOffset = intOf(acc, "byteOffset", 0);
    size = elementSize(acc);
    *count = (uint32_t)intOf(acc, "count", -1);
    if (size != expectSize || offset < 0 || length < 0 || offset % 4 != 0) {
        return NULL;
    }
    if ((uint32_t)offset + (uint32_t)length > binLength) return NULL;
    if ((uint32_t)accOffset + *count * (uint32_t)size > (uint32_t)length) {
        return NULL;
    }
    return bin + offset + accOffset;
}

static bool hasMaterial(const cJSON *root, const char *name) {
    const cJSON *mats = cJSON_GetObjectItemCaseSensitive(root, "materials");
    const cJSON *mat;
    cJSON_ArrayForEach(mat, mats) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(mat, "name");
        if (cJSON_IsString(n) && strcmp(n->valuestring, name) == 0) return true;
    }
    return false;
}

/* Writes m to memory and checks the file through and through against
 * scene3dGltfGroup's order, and that every name in `names` is a material. */
static int checkModel(const Scene3dMesh *m, const Scene3dGltfTeam *team,
                      const char *const *names, int nameCount) {
    Scene3dGltfBuffer b;
    Scene3dMesh grouped;
    cJSON *root = NULL;
    const cJSON *mesh, *prims, *prim;
    const uint8_t *bin;
    uint32_t jsonLength, binLength, vertsSeen = 0, indicesSeen = 0;
    int rc = 0, i, meshes = 0;

    scene3dGltfBufferInit(&b);
    scene3dMeshInit(&grouped);
    UT_CHECK(scene3dGltfWrite(&b, m, team, "model"));
    UT_CHECK(scene3dGltfGroup(&grouped, m, team));
    UT_CHECK(grouped.vertCount == m->vertCount);
    UT_CHECK(grouped.indexCount == m->indexCount);

    /* The header and the two chunks. */
    UT_CHECK(b.size >= 28 && b.size % 4 == 0);
    UT_CHECK(readU32(b.data) == 0x46546C67u);
    UT_CHECK(readU32(b.data + 4) == 2u);
    UT_CHECK(readU32(b.data + 8) == (uint32_t)b.size);
    jsonLength = readU32(b.data + 12);
    UT_CHECK(readU32(b.data + 16) == 0x4E4F534Au);
    UT_CHECK(jsonLength % 4 == 0 && 20u + jsonLength + 8u <= b.size);
    binLength = readU32(b.data + 20 + jsonLength);
    UT_CHECK(readU32(b.data + 24 + jsonLength) == 0x004E4942u);
    UT_CHECK(binLength % 4 == 0);
    UT_CHECK(28u + jsonLength + binLength == (uint32_t)b.size);
    bin = b.data + 28 + jsonLength;

    root = cJSON_ParseWithLength((const char *)b.data + 20, jsonLength);
    UT_CHECK(root != NULL);
    {
        const cJSON *asset = cJSON_GetObjectItemCaseSensitive(root, "asset");
        const cJSON *version = cJSON_GetObjectItemCaseSensitive(asset, "version");
        const cJSON *buffers = cJSON_GetObjectItemCaseSensitive(root, "buffers");
        int length = intOf(cJSON_GetArrayItem(buffers, 0), "byteLength", -1);
        UT_CHECK(cJSON_IsString(version) && strcmp(version->valuestring, "2.0") == 0);
        UT_CHECK(cJSON_GetArraySize(buffers) == 1);
        UT_CHECK(length >= 0 && (uint32_t)length <= binLength &&
                 binLength - (uint32_t)length < 4);
    }
    for (i = 0; i < nameCount; i++) {
        UT_CHECK_MSG(hasMaterial(root, names[i]), "no part %s", names[i]);
    }

    /* The meshes in order: the model's, then any of the parts that turn
       with a turret, which the node named "turret" holds. */
    cJSON_ArrayForEach(mesh, cJSON_GetObjectItemCaseSensitive(root, "meshes")) {
        prims = cJSON_GetObjectItemCaseSensitive(mesh, "primitives");
        UT_CHECK(cJSON_GetArraySize(prims) > 0);
        meshes++;
        cJSON_ArrayForEach(prim, prims) {
            const cJSON *attrs = cJSON_GetObjectItemCaseSensitive(prim, "attributes");
            const cJSON *accs = cJSON_GetObjectItemCaseSensitive(root, "accessors");
            const cJSON *posAcc, *lo, *hi, *tagAttr;
            const uint8_t *pos, *nor, *col, *idx, *tag = NULL;
            uint32_t n, nNor, nCol, nIdx, nTag = 0, v;
            float mn[3] = { 0.0f, 0.0f, 0.0f }, mx[3] = { 0.0f, 0.0f, 0.0f };
            int c;

            UT_CHECK(intOf(prim, "mode", 4) == 4);
            pos = accessorData(root, bin, binLength, intOf(attrs, "POSITION", -1), &n, 12);
            nor = accessorData(root, bin, binLength, intOf(attrs, "NORMAL", -1), &nNor, 12);
            col = accessorData(root, bin, binLength, intOf(attrs, "COLOR_0", -1), &nCol, 4);
            idx = accessorData(root, bin, binLength, intOf(prim, "indices", -1), &nIdx, 4);
            UT_CHECK(pos != NULL && nor != NULL && col != NULL && idx != NULL);
            UT_CHECK(n > 0 && nNor == n && nCol == n && nIdx % 3 == 0);
            UT_CHECK(intOf(cJSON_GetArrayItem(accs, intOf(attrs, "COLOR_0", -1)),
                           "componentType", 0) == 5121);
            tagAttr = cJSON_GetObjectItemCaseSensitive(attrs, "_TAG");
            if (tagAttr != NULL) {
                tag = accessorData(root, bin, binLength, tagAttr->valueint, &nTag, 8);
                UT_CHECK(tag != NULL && nTag == n);
            }
            UT_CHECK(cJSON_GetObjectItemCaseSensitive(attrs, "TEXCOORD_0") == NULL);
            UT_CHECK(vertsSeen + n <= grouped.vertCount);

            /* Every vertex as the grouped mesh has it, and min and max. */
            for (v = 0; v < n; v++) {
                const Scene3dVertex *g = &grouped.verts[vertsSeen + v];
                Scene3dVertex plain;
                float p[3], q[3], len;
                memcpy(p, pos + v * 12, 12);
                memcpy(q, nor + v * 12, 12);
                UT_CHECK(memcmp(p, g->pos, 12) == 0);
                UT_CHECK(memcmp(col + v * 4, g->rgba, 4) == 0);
                len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                UT_CHECK_MSG(fabsf(len - 1.0f) < 1e-4f, "normal length %f", (double)len);
                /* A turret's part is written as it was before it was
                   marked: the node says it turns. */
                scene3dVertexUnmarked(g, &plain);
                if (tag != NULL) {
                    UT_CHECK(memcmp(tag + v * 8, plain.tag, 8) == 0);
                } else {
                    UT_CHECK(plain.tag[0] == SCENE3D_TAG_NONE &&
                             plain.tag[1] == 0.0f);
                }
                for (c = 0; c < 3; c++) {
                    if (v == 0 || p[c] < mn[c]) mn[c] = p[c];
                    if (v == 0 || p[c] > mx[c]) mx[c] = p[c];
                }
            }
            posAcc = cJSON_GetArrayItem(accs, intOf(attrs, "POSITION", -1));
            lo = cJSON_GetObjectItemCaseSensitive(posAcc, "min");
            hi = cJSON_GetObjectItemCaseSensitive(posAcc, "max");
            UT_CHECK(cJSON_GetArraySize(lo) == 3 && cJSON_GetArraySize(hi) == 3);
            for (c = 0; c < 3; c++) {
                UT_CHECK((float)cJSON_GetArrayItem(lo, c)->valuedouble == mn[c]);
                UT_CHECK((float)cJSON_GetArrayItem(hi, c)->valuedouble == mx[c]);
            }
            /* The indices, local to the part, as the grouped mesh's. */
            UT_CHECK(indicesSeen + nIdx <= grouped.indexCount);
            for (v = 0; v < nIdx; v++) {
                uint32_t k = readU32(idx + v * 4);
                UT_CHECK(k < n);
                UT_CHECK(k + vertsSeen == grouped.indices[indicesSeen + v]);
            }
            vertsSeen += n;
            indicesSeen += nIdx;
        }
    }
    UT_CHECK(meshes == (scene3dMeshTurret(m, NULL) ? 2 : 1));
    UT_CHECK(vertsSeen == m->vertCount);
    UT_CHECK(indicesSeen == m->indexCount);

done:
    cJSON_Delete(root);
    scene3dMeshFree(&grouped);
    scene3dGltfBufferFree(&b);
    return rc;
}

/* A tank, a tree and a base: their headers, chunks and accessors, and the
 * parts a skin author needs to find. The tank's track guards and the base's
 * flag show that a shade of the team colour and a moved material in it are
 * each told apart. */
int run_scene3d_gltf_write(void) {
    static const char *const kTank[] = { "track_left", "track_right", "gun",
                                         "team", "team_light_34" };
    static const char *const kTree[] = { "leaves", };
    static const char *const kBase[] = { "flag_team", "team", "plain" };
    Scene3dMesh m;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    int rc = 0;

    scene3dMeshInit(&m);
    scene3dGltfBufferInit(&b);
    memset(&team, 0, sizeof(team));

    UT_CHECK(scene3dGltfFindTeamOfModel(&team, &m, SCENE3D_MODEL_TANK, 0,
                                        kScene3dGltfTeamColour));
    UT_CHECK(team.shadeCount == 5);
    UT_CHECK(checkModel(&m, &team, kTank, 5) == 0);
    scene3dGltfTeamFree(&team);

    UT_CHECK(scene3dGltfFindTeamOfModel(&team, &m, SCENE3D_MODEL_TREE, 0,
                                        kScene3dGltfTeamColour));
    UT_CHECK(team.shadeCount == 0);
    UT_CHECK(checkModel(&m, &team, kTree, 1) == 0);
    /* With no team at all the same tree writes the same file. */
    UT_CHECK(checkModel(&m, NULL, kTree, 1) == 0);
    scene3dGltfTeamFree(&team);

    UT_CHECK(scene3dGltfFindTeamOfModel(&team, &m, SCENE3D_MODEL_BASE, 0,
                                        kScene3dGltfTeamColour));
    UT_CHECK(checkModel(&m, &team, kBase, 3) == 0);

    /* Nothing to write is refused and leaves the buffer empty. */
    scene3dMeshClear(&m);
    UT_CHECK(!scene3dGltfWrite(&b, &m, NULL, "empty"));
    UT_CHECK(b.size == 0);

done:
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&m);
    return rc;
}

/* ---- reading ---- */

/* Every field of two vertices the same, floats by value. */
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
static int meshesSame(const Scene3dMesh *got, const Scene3dMesh *want,
                      const char *what) {
    uint32_t i;
    int rc = 0;
    UT_CHECK_MSG(got->vertCount == want->vertCount, "%s: %u vertices, want %u",
                 what, got->vertCount, want->vertCount);
    UT_CHECK_MSG(got->indexCount == want->indexCount, "%s: %u indices, want %u",
                 what, got->indexCount, want->indexCount);
    UT_CHECK_MSG(memcmp(got->indices, want->indices,
                        want->indexCount * sizeof(uint32_t)) == 0,
                 "%s: the indices differ", what);
    for (i = 0; i < want->vertCount; i++) {
        const Scene3dVertex *g = &got->verts[i], *w = &want->verts[i];
        UT_CHECK_MSG(vertexSame(g, w),
                     "%s: vertex %u: pos %g %g %g / %g %g %g, normal %g %g %g / "
                     "%g %g %g, tag %g %g / %g %g, rgba %u %u %u %u / %u %u %u %u",
                     what, i, (double)g->pos[0], (double)g->pos[1],
                     (double)g->pos[2], (double)w->pos[0], (double)w->pos[1],
                     (double)w->pos[2], (double)g->normal[0],
                     (double)g->normal[1], (double)g->normal[2],
                     (double)w->normal[0], (double)w->normal[1],
                     (double)w->normal[2], (double)g->tag[0], (double)g->tag[1],
                     (double)w->tag[0], (double)w->tag[1], g->rgba[0], g->rgba[1],
                     g->rgba[2], g->rgba[3], w->rgba[0], w->rgba[1], w->rgba[2],
                     w->rgba[3]);
    }
done:
    return rc;
}

/* Every model Scene3dExport writes, which the round trips go through. */
static int s_modelCount;
static Scene3dGltfModel s_models[SCENE3D_GLTF_MODELS_MAX];

static void loadModels(void) {
    if (s_modelCount == 0) {
        s_modelCount = scene3dGltfModels(s_models, SCENE3D_GLTF_MODELS_MAX);
    }
}

/* Builds a model in colour, finds its team parts and writes it. */
static bool writeModel(Scene3dGltfBuffer *b, Scene3dMesh *built,
                       Scene3dGltfTeam *team, const Scene3dGltfModel *model,
                       const uint8_t colour[4]) {
    return scene3dGltfFindTeam(team, built, scene3dGltfModelBuilder,
                               (void *)model, colour) &&
           scene3dGltfWrite(b, built, team, model->name);
}

/* A little junk in a mesh, so a test can see the reader empty it. */
static void junk(Scene3dMesh *m) {
    static const float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { 1.0f, 0.0f, 0.0f };
    static const float c[3] = { 0.0f, 1.0f, 0.0f };
    static const uint8_t rgba[4] = { 1, 2, 3, 4 };
    scene3dMeshClear(m);
    scene3dMeshAddTri(m, a, b, c, NULL, rgba);
}

/* Every model the export tool writes, written and read back in the colour
 * it was written in, is scene3dGltfGroup's mesh exactly. */
int run_scene3d_gltf_read_round_trip(void) {
    Scene3dMesh built, grouped, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    const char *why = NULL;
    int rc = 0, i;

    scene3dMeshInit(&built);
    scene3dMeshInit(&grouped);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    memset(&team, 0, sizeof(team));
    loadModels();
    UT_CHECK(s_modelCount == 183);
    for (i = 0; i < s_modelCount; i++) {
        const Scene3dGltfModel *model = &s_models[i];
        UT_CHECK_MSG(writeModel(&b, &built, &team, model, kScene3dGltfTeamColour),
                     "%s does not write", model->name);
        scene3dMeshClear(&grouped);
        UT_CHECK(scene3dGltfGroup(&grouped, &built, &team));
        junk(&read);
        UT_CHECK_MSG(scene3dGltfRead(&read, b.data, b.size, kScene3dGltfTeamColour,
                                     &why),
                     "%s: %s", model->name, why != NULL ? why : "");
        UT_CHECK(meshesSame(&read, &grouped, model->name) == 0);
        scene3dGltfTeamFree(&team);
    }
done:
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&built);
    scene3dMeshFree(&grouped);
    scene3dMeshFree(&read);
    return rc;
}

/* The same files read in another team's colour are the models built in that
 * colour. */
int run_scene3d_gltf_read_team_colour(void) {
    static const uint8_t kOther[4] = { 30, 140, 220, 255 };
    Scene3dMesh built, other, grouped, read;
    Scene3dGltfTeam team, otherTeam;
    Scene3dGltfBuffer b;
    const char *why = NULL;
    int rc = 0, i, coloured = 0;

    scene3dMeshInit(&built);
    scene3dMeshInit(&other);
    scene3dMeshInit(&grouped);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    memset(&team, 0, sizeof(team));
    memset(&otherTeam, 0, sizeof(otherTeam));
    loadModels();
    for (i = 0; i < s_modelCount; i++) {
        const Scene3dGltfModel *model = &s_models[i];
        UT_CHECK(writeModel(&b, &built, &team, model, kScene3dGltfTeamColour));
        UT_CHECK(scene3dGltfFindTeam(&otherTeam, &other, scene3dGltfModelBuilder,
                                     (void *)model, kOther));
        scene3dMeshClear(&grouped);
        UT_CHECK(scene3dGltfGroup(&grouped, &other, &otherTeam));
        UT_CHECK_MSG(scene3dGltfRead(&read, b.data, b.size, kOther, &why),
                     "%s: %s", model->name, why != NULL ? why : "");
        UT_CHECK(meshesSame(&read, &grouped, model->name) == 0);
        if (team.shadeCount > 0) coloured++;
        scene3dGltfTeamFree(&team);
        scene3dGltfTeamFree(&otherTeam);
    }
    /* The tank and the base among them. */
    UT_CHECK(coloured > 40);
done:
    scene3dGltfTeamFree(&team);
    scene3dGltfTeamFree(&otherTeam);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&built);
    scene3dMeshFree(&other);
    scene3dMeshFree(&grouped);
    scene3dMeshFree(&read);
    return rc;
}

/* ---- files made in the test ---- */

/* A .glb of this JSON and BIN, each padded as the container wants. */
static bool glbMake(Scene3dGltfBuffer *out, const char *json, size_t jsonLength,
                    const uint8_t *bin, size_t binLength) {
    size_t jsonPadded = (jsonLength + 3u) & ~(size_t)3u;
    size_t binPadded = (binLength + 3u) & ~(size_t)3u;
    size_t total = 12u + 8u + jsonPadded + 8u + binPadded;
    uint8_t *p;
    uint32_t words[5];
    free(out->data);
    out->data = (uint8_t *)calloc(total, 1);
    out->size = out->cap = 0;
    if (out->data == NULL) return false;
    out->size = out->cap = total;
    p = out->data;
    words[0] = 0x46546C67u;
    words[1] = 2u;
    words[2] = (uint32_t)total;
    words[3] = (uint32_t)jsonPadded;
    words[4] = 0x4E4F534Au;
    memcpy(p, words, 20);
    memcpy(p + 20, json, jsonLength);
    memset(p + 20 + jsonLength, ' ', jsonPadded - jsonLength);
    words[0] = (uint32_t)binPadded;
    words[1] = 0x004E4942u;
    memcpy(p + 20 + jsonPadded, words, 8);
    if (binLength > 0) memcpy(p + 28 + jsonPadded, bin, binLength);
    return true;
}

/* A .glb's JSON, parsed, and where its BIN is. */
static cJSON *glbJson(const Scene3dGltfBuffer *b, const uint8_t **bin,
                      uint32_t *binLength) {
    uint32_t jsonLength;
    if (b->size < 28) return NULL;
    jsonLength = readU32(b->data + 12);
    if (28u + jsonLength > b->size) return NULL;
    *binLength = readU32(b->data + 20 + jsonLength);
    *bin = b->data + 28 + jsonLength;
    return cJSON_ParseWithLength((const char *)b->data + 20, jsonLength);
}

/* in with its JSON changed by edit, into out. */
typedef void (*JsonEdit)(cJSON *root, void *ctx);
static bool glbEdit(Scene3dGltfBuffer *out, const Scene3dGltfBuffer *in,
                    JsonEdit edit, void *ctx) {
    const uint8_t *bin;
    uint32_t binLength;
    cJSON *root = glbJson(in, &bin, &binLength);
    char *text;
    bool ok;
    if (root == NULL) return false;
    edit(root, ctx);
    text = cJSON_PrintUnformatted(root);
    ok = text != NULL && glbMake(out, text, strlen(text), bin, binLength);
    cJSON_free(text);
    cJSON_Delete(root);
    return ok;
}

static cJSON *arrayItem(cJSON *root, const char *key, int index) {
    return cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, key), index);
}

/* Takes _TAG out of every primitive, as Blender does without custom
 * attributes. */
static void dropTags(cJSON *root, void *ctx) {
    cJSON *mesh, *prim;
    (void)ctx;
    cJSON_ArrayForEach(mesh, cJSON_GetObjectItemCaseSensitive(root, "meshes")) {
        cJSON_ArrayForEach(prim,
                           cJSON_GetObjectItemCaseSensitive(mesh, "primitives")) {
            cJSON_DeleteItemFromObjectCaseSensitive(
                cJSON_GetObjectItemCaseSensitive(prim, "attributes"), "_TAG");
        }
    }
}

/* Without _TAG, the tags worked out from the shape are the built-in's: for
 * each moved material, the largest difference in what it carries is within
 * its tolerance. Everything else of every vertex is the same. */
int run_scene3d_gltf_read_no_tag(void) {
    /* What each moved material carries comes out of the shape exactly for
       the built-ins. The track's is a sum of square roots round its loop,
       which a compiler that fuses a multiply and an add in one of the two
       places and not the other could round differently in the last bit. */
    static const struct {
        float material;
        float tolerance;
    } kCarry[] = {
        { SCENE3D_MATERIAL_TRACK, 1e-5f },  { SCENE3D_MATERIAL_LEAVES, 0.0f },
        { SCENE3D_MATERIAL_CLOTH, 0.0f },   { SCENE3D_MATERIAL_GUN, 0.0f },
        { SCENE3D_MATERIAL_BOW_WAVE, 0.0f }
    };
    static const struct {
        int what, param;
    } kModels[] = {
        { SCENE3D_MODEL_TANK, 0 },   { SCENE3D_MODEL_TANK_BOAT, 0 },
        { SCENE3D_MODEL_BASE, 0 },   { SCENE3D_MODEL_TREE, 0 },
        { SCENE3D_MODEL_TREE, 1 },   { SCENE3D_MODEL_TREE, 2 },
        { SCENE3D_MODEL_TREE, 3 },   { SCENE3D_MODEL_AERIAL, 0 },
        { SCENE3D_MODEL_AERIAL, 1 }, { SCENE3D_MODEL_AERIAL, 2 },
        { SCENE3D_MODEL_AERIAL, 3 }, { SCENE3D_MODEL_AERIAL, 4 },
        { SCENE3D_MODEL_AERIAL, 5 }
    };
    const int carryCount = (int)(sizeof(kCarry) / sizeof(kCarry[0]));
    float worst[sizeof(kCarry) / sizeof(kCarry[0])];
    int seen[sizeof(kCarry) / sizeof(kCarry[0])];
    Scene3dMesh built, grouped, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b, bare;
    const char *why = NULL;
    int rc = 0, i, c;
    uint32_t v;

    scene3dMeshInit(&built);
    scene3dMeshInit(&grouped);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&bare);
    memset(&team, 0, sizeof(team));
    for (c = 0; c < carryCount; c++) {
        worst[c] = 0.0f;
        seen[c] = 0;
    }
    for (i = 0; i < (int)(sizeof(kModels) / sizeof(kModels[0])); i++) {
        Scene3dGltfModel model;
        snprintf(model.name, sizeof(model.name), "model_%d", i);
        model.what = kModels[i].what;
        model.param = kModels[i].param;
        model.all = false;
        UT_CHECK(writeModel(&b, &built, &team, &model, kScene3dGltfTeamColour));
        scene3dMeshClear(&grouped);
        UT_CHECK(scene3dGltfGroup(&grouped, &built, &team));
        UT_CHECK(glbEdit(&bare, &b, dropTags, NULL));
        UT_CHECK(strstr((const char *)bare.data + 20, "_TAG") == NULL);
        UT_CHECK_MSG(scene3dGltfRead(&read, bare.data, bare.size,
                                     kScene3dGltfTeamColour, &why),
                     "%s: %s", model.name, why != NULL ? why : "");
        UT_CHECK(read.vertCount == grouped.vertCount);
        UT_CHECK(memcmp(read.indices, grouped.indices,
                        grouped.indexCount * sizeof(uint32_t)) == 0);
        for (v = 0; v < grouped.vertCount; v++) {
            Scene3dVertex got = read.verts[v];
            const Scene3dVertex *want = &grouped.verts[v];
            float off = fabsf(got.tag[1] - want->tag[1]);
            /* A part that turns with the turret is of its material all the
               same. */
            float material = scene3dVertexTurretOf(want, NULL, NULL)
                                 ? SCENE3D_VERTEX_MATERIAL(want->tag[0])
                                 : want->tag[0];
            UT_CHECK_MSG(got.tag[0] == want->tag[0], "model %d vertex %u: tag %g, want %g",
                         i, v, (double)got.tag[0], (double)want->tag[0]);
            for (c = 0; c < carryCount; c++) {
                if (material != kCarry[c].material) continue;
                seen[c]++;
                if (off > worst[c]) worst[c] = off;
                break;
            }
            UT_CHECK_MSG(c < carryCount || off == 0.0f,
                         "model %d vertex %u carries %g, want %g", i, v,
                         (double)got.tag[1], (double)want->tag[1]);
            got.tag[1] = want->tag[1];
            UT_CHECK_MSG(vertexSame(&got, want), "model %d vertex %u differs", i, v);
        }
        scene3dGltfTeamFree(&team);
    }
    for (c = 0; c < carryCount; c++) {
        printf("  material %2.0f: %5d vertices, carried within %.4f (tolerance %.4f)\n",
               (double)kCarry[c].material, seen[c], (double)worst[c],
               (double)kCarry[c].tolerance);
        UT_CHECK(seen[c] > 0);
        UT_CHECK_MSG(worst[c] <= kCarry[c].tolerance, "material %g off by %g",
                     (double)kCarry[c].material, (double)worst[c]);
    }
done:
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&bare);
    scene3dMeshFree(&built);
    scene3dMeshFree(&grouped);
    scene3dMeshFree(&read);
    return rc;
}

/* Bytes for a BIN chunk, laid out by the test. */
typedef struct Bin {
    uint8_t bytes[1024];
    size_t  size;
} Bin;

static uint32_t binFloats(Bin *b, const float *f, int n) {
    uint32_t at = (uint32_t)b->size;
    memcpy(b->bytes + b->size, f, (size_t)n * sizeof(float));
    b->size += (size_t)n * sizeof(float);
    return at;
}

static uint32_t binU16(Bin *b, const uint16_t *v, int n) {
    uint32_t at = (uint32_t)b->size;
    memcpy(b->bytes + b->size, v, (size_t)n * sizeof(uint16_t));
    b->size += (size_t)n * sizeof(uint16_t);
    while (b->size % 4 != 0) b->bytes[b->size++] = 0;
    return at;
}

static uint32_t binU8(Bin *b, const uint8_t *v, int n) {
    uint32_t at = (uint32_t)b->size;
    memcpy(b->bytes + b->size, v, (size_t)n);
    b->size += (size_t)n;
    while (b->size % 4 != 0) b->bytes[b->size++] = 0;
    return at;
}

/* Reads JSON and BIN made in the test as one file. */
static bool readMade(Scene3dMesh *out, const char *json, const Bin *bin,
                     const uint8_t team[4], const char **why) {
    Scene3dGltfBuffer b;
    bool ok;
    scene3dGltfBufferInit(&b);
    ok = glbMake(&b, json, strlen(json), bin->bytes, bin->size) &&
         scene3dGltfRead(out, b.data, b.size, team, why);
    scene3dGltfBufferFree(&b);
    return ok;
}

static bool near3(const float *a, float x, float y, float z) {
    return fabsf(a[0] - x) < 1e-5f && fabsf(a[1] - y) < 1e-5f &&
           fabsf(a[2] - z) < 1e-5f;
}

/* Files as Blender writes them: node transforms down a hierarchy, shared
 * vertices, 8 and 16 bit indices, COLOR_0 as floats, 16 bit numbers and three
 * components or not at all, an interleaved buffer view, ".001" names and no
 * extras. */
int run_scene3d_gltf_read_blender(void) {
    static const float kTri[9] = { 0, 0, 0, 1, 0, 0, 0, 0, -1 };
    static const float kUp3[9] = { 0, 1, 0, 0, 1, 0, 0, 1, 0 };
    static const float kQuad[12] = { 0, 0, 0, 1, 0, 0, 1, 0, -1, 0, 0, -1 };
    static const float kUp4[12] = { 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0 };
    Scene3dMesh m;
    Bin bin;
    char json[4096];
    const char *why = NULL;
    uint8_t want[4];
    Scene3dGltfShade shade;
    uint32_t pos, nor, col, idx, i;
    int rc = 0;

    scene3dMeshInit(&m);

    /* A triangle under a two-level hierarchy: the outer node moves it two
       squares east and halves it, the inner turns it a quarter round y.
       Float colours with alpha, a light team shade named as Blender names
       a copy, and no extras. */
    {
        static const float kGrey4[12] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f,
                                          0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
        bin.size = 0;
        pos = binFloats(&bin, kTri, 9);
        nor = binFloats(&bin, kUp3, 9);
        col = binFloats(&bin, kGrey4, 12);
        snprintf(json, sizeof(json),
                 "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Khronos glTF Blender I/O\"},"
                 "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                 "\"nodes\":[{\"name\":\"Outer\",\"translation\":[2,0,0],\"scale\":[0.5,0.5,0.5],"
                 "\"children\":[1]},{\"name\":\"Inner\",\"rotation\":[0,0.70710678,0,0.70710678],"
                 "\"mesh\":0}],"
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,"
                 "\"COLOR_0\":2},\"material\":0}]}],"
                 "\"materials\":[{\"name\":\"team_light_34.001\"}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                 "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                 "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"}],"
                 "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":48}],"
                 "\"buffers\":[{\"byteLength\":%u}]}",
                 pos, nor, col, (unsigned)bin.size);
        UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s", why);
        UT_CHECK(m.vertCount == 3 && m.indexCount == 3);
        UT_CHECK(near3(m.verts[0].pos, 2.0f, 0.0f, 0.0f));
        UT_CHECK(near3(m.verts[1].pos, 2.0f, 0.0f, -0.5f));
        UT_CHECK(near3(m.verts[2].pos, 1.5f, 0.0f, 0.0f));
        shade.kind = SCENE3D_GLTF_SHADE_LIGHT;
        shade.thousandths = 340;
        shade.amount = 0.34f;
        want[3] = 128;
        scene3dGltfShadeApply(&shade, kScene3dGltfTeamColour, want);
        for (i = 0; i < 3; i++) {
            /* Plain: the unit normal, turned (still up) and unit length. */
            UT_CHECK(near3(m.verts[i].normal, 0.0f, 1.0f, 0.0f));
            UT_CHECK(memcmp(m.verts[i].rgba, want, 4) == 0);
            UT_CHECK(m.verts[i].tag[0] == SCENE3D_TAG_NONE && m.verts[i].tag[1] == 0.0f);
            UT_CHECK(m.verts[i].uv[0] == SCENE3D_UV_NONE && m.verts[i].uv[1] == SCENE3D_UV_NONE);
        }
    }

    /* A quarter turn about x over a scale of 2 along x: the triangle stands
       up, and a normal leaning east and up comes out by the inverse of the
       transform's transpose, which leans it less east as the scale
       stretches the surface that way, and turns it to face south. */
    {
        static const float kLean[9] = { 0.70710678f, 0.70710678f, 0.0f,
                                        0.70710678f, 0.70710678f, 0.0f,
                                        0.70710678f, 0.70710678f, 0.0f };
        bin.size = 0;
        pos = binFloats(&bin, kTri, 9);
        nor = binFloats(&bin, kLean, 9);
        snprintf(json, sizeof(json),
                 "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                 "\"nodes\":[{\"rotation\":[0.70710678,0,0,0.70710678],\"scale\":[2,1,1],"
                 "\"mesh\":0}],"
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1}}]}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                 "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
                 "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36}],"
                 "\"buffers\":[{\"byteLength\":%u}]}",
                 pos, nor, (unsigned)bin.size);
        UT_CHECK_MSG(readMade(&m, json, &bin, NULL, &why), "%s", why);
        UT_CHECK(m.vertCount == 3);
        UT_CHECK(near3(m.verts[0].pos, 0.0f, 0.0f, 0.0f));
        UT_CHECK(near3(m.verts[1].pos, 2.0f, 0.0f, 0.0f));
        UT_CHECK(near3(m.verts[2].pos, 0.0f, 1.0f, 0.0f));
        for (i = 0; i < 3; i++) {
            UT_CHECK_MSG(near3(m.verts[i].normal, 0.4472136f, 0.0f, 0.8944272f),
                         "normal %g %g %g", (double)m.verts[i].normal[0],
                         (double)m.verts[i].normal[1], (double)m.verts[i].normal[2]);
        }
    }

    /* A quad of four shared vertices on 16 bit indices, placed by a matrix
       half a square up, with 16 bit colours: a gun barrel, which carries 1
       and keeps its normal. */
    {
        static const uint16_t kColour[16] = { 65535, 0, 32768, 65535, 65535, 0, 32768, 65535,
                                              65535, 0, 32768, 65535, 65535, 0, 32768, 65535 };
        static const uint16_t kIdx[6] = { 0, 1, 2, 0, 2, 3 };
        static const uint8_t kWant[4] = { 255, 0, 128, 255 };
        bin.size = 0;
        pos = binFloats(&bin, kQuad, 12);
        nor = binFloats(&bin, kUp4, 12);
        col = binU16(&bin, kColour, 16);
        idx = binU16(&bin, kIdx, 6);
        snprintf(json, sizeof(json),
                 "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                 "\"nodes\":[{\"matrix\":[1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0.5,0,1],\"mesh\":0}],"
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,"
                 "\"COLOR_0\":2},\"indices\":3,\"material\":0,\"mode\":4}]}],"
                 "\"materials\":[{\"name\":\"Gun.002\",\"extras\":{\"anything\":true}}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
                 "{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
                 "{\"bufferView\":2,\"componentType\":5123,\"normalized\":true,\"count\":4,\"type\":\"VEC4\"},"
                 "{\"bufferView\":3,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
                 "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":48},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":48},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":32},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":12}],"
                 "\"buffers\":[{\"byteLength\":%u}]}",
                 pos, nor, col, idx, (unsigned)bin.size);
        UT_CHECK_MSG(readMade(&m, json, &bin, NULL, &why), "%s", why);
        UT_CHECK(m.vertCount == 4 && m.indexCount == 6);
        for (i = 0; i < 6; i++) UT_CHECK(m.indices[i] == kIdx[i]);
        for (i = 0; i < 4; i++) {
            UT_CHECK(near3(m.verts[i].pos, kQuad[i * 3], 0.5f, kQuad[i * 3 + 2]));
            UT_CHECK(m.verts[i].normal[1] == 1.0f);
            UT_CHECK(m.verts[i].tag[0] == SCENE3D_MATERIAL_GUN && m.verts[i].tag[1] == 1.0f);
            UT_CHECK(memcmp(m.verts[i].rgba, kWant, 4) == 0);
        }
    }

    /* 8 bit indices, three float colour components, a base colour factor
       and a name in capitals: water, whose normal is two long. No scene, so
       the root node is drawn. */
    {
        static const float kColour[9] = { 1.0f, 0.5f, 0.0f, 1.0f, 0.5f, 0.0f,
                                          1.0f, 0.5f, 0.0f };
        static const uint8_t kIdx[3] = { 0, 1, 2 };
        static const uint8_t kWant[4] = { 128, 128, 0, 255 };
        bin.size = 0;
        pos = binFloats(&bin, kTri, 9);
        nor = binFloats(&bin, kUp3, 9);
        col = binFloats(&bin, kColour, 9);
        idx = binU8(&bin, kIdx, 3);
        snprintf(json, sizeof(json),
                 "{\"asset\":{\"version\":\"2.0\"},\"nodes\":[{\"mesh\":0}],"
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,"
                 "\"COLOR_0\":2},\"indices\":3,\"material\":0}]}],"
                 "\"materials\":[{\"name\":\"Water\",\"pbrMetallicRoughness\":"
                 "{\"baseColorFactor\":[0.5,1,1,1]}}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                 "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                 "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                 "{\"bufferView\":3,\"componentType\":5121,\"count\":3,\"type\":\"SCALAR\"}],"
                 "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                 "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":3}],"
                 "\"buffers\":[{\"byteLength\":%u}]}",
                 pos, nor, col, idx, (unsigned)bin.size);
        UT_CHECK_MSG(readMade(&m, json, &bin, NULL, &why), "%s", why);
        UT_CHECK(m.vertCount == 3 && m.indexCount == 3);
        for (i = 0; i < 3; i++) {
            UT_CHECK(memcmp(m.verts[i].rgba, kWant, 4) == 0);
            UT_CHECK(m.verts[i].normal[0] == 0.0f && m.verts[i].normal[1] == 2.0f &&
                     m.verts[i].normal[2] == 0.0f);
            UT_CHECK(m.verts[i].tag[0] == SCENE3D_TAG_NONE);
        }
    }

    /* Positions and texture coordinates interleaved in one buffer view, no
       normals, no colour and no material: plain, white, facing the way its
       winding does. Then the same under a mirroring node, which winds it
       the other way so that it still faces up. */
    {
        static const float kMixed[15] = { 0, 0, 0, 0.25f, 0.5f,  1, 0, 0, 0.75f, 0.5f,
                                          0, 0, -1, 0.25f, 0.0f };
        int mirror;
        bin.size = 0;
        pos = binFloats(&bin, kMixed, 15);
        for (mirror = 0; mirror < 2; mirror++) {
            snprintf(json, sizeof(json),
                     "{\"asset\":{\"version\":\"2.0\"},\"scenes\":[{\"nodes\":[0]}],"
                     "\"nodes\":[{\"scale\":[%d,1,1],\"mesh\":0}],"
                     "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                     "\"TEXCOORD_0\":1}}]}],"
                     "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                     "{\"bufferView\":0,\"byteOffset\":12,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"}],"
                     "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":60,\"byteStride\":20}],"
                     "\"buffers\":[{\"byteLength\":%u}]}",
                     mirror ? -1 : 1, pos, (unsigned)bin.size);
            UT_CHECK_MSG(readMade(&m, json, &bin, NULL, &why), "%s", why);
            UT_CHECK(m.vertCount == 3 && m.indexCount == 3);
            UT_CHECK(m.indices[0] == 0);
            UT_CHECK(m.indices[1] == (mirror ? 2u : 1u));
            UT_CHECK(m.indices[2] == (mirror ? 1u : 2u));
            for (i = 0; i < 3; i++) {
                const Scene3dVertex *v = &m.verts[i];
                UT_CHECK(near3(v->pos, mirror ? -kMixed[i * 5] : kMixed[i * 5], 0.0f,
                               kMixed[i * 5 + 2]));
                UT_CHECK(v->uv[0] == kMixed[i * 5 + 3] && v->uv[1] == kMixed[i * 5 + 4]);
                UT_CHECK(near3(v->normal, 0.0f, 1.0f, 0.0f));
                UT_CHECK(v->rgba[0] == 255 && v->rgba[1] == 255 && v->rgba[2] == 255 &&
                         v->rgba[3] == 255);
                UT_CHECK(v->tag[0] == SCENE3D_TAG_NONE);
            }
        }
    }

    /* Names: one that is not the writer's is plain in its own colour; a
       Blender copy of a track's side names the track with no _TAG; a
       "_no_normal" glow names it in the tag with the zero normal. */
    {
        static const char *const kName[3] = { "Material.001", "track_left.003",
                                              "glow_no_normal" };
        static const float kWantTag[3] = { SCENE3D_TAG_NONE, SCENE3D_MATERIAL_TRACK,
                                           SCENE3D_MATERIAL_GLOW };
        static const float kWantLength[3] = { 1.0f, 1.0f, 0.0f };
        static const uint8_t kColour[12] = { 10, 20, 30, 255, 10, 20, 30, 255,
                                             10, 20, 30, 255 };
        int n;
        bin.size = 0;
        pos = binFloats(&bin, kTri, 9);
        nor = binFloats(&bin, kUp3, 9);
        col = binU8(&bin, kColour, 12);
        for (n = 0; n < 3; n++) {
            snprintf(json, sizeof(json),
                     "{\"asset\":{\"version\":\"2.0\"},\"nodes\":[{\"mesh\":0}],"
                     "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,"
                     "\"COLOR_0\":2},\"material\":0}]}],"
                     "\"materials\":[{\"name\":\"%s\"}],"
                     "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                     "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                     "{\"bufferView\":2,\"componentType\":5121,\"normalized\":true,\"count\":3,\"type\":\"VEC4\"}],"
                     "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                     "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36},"
                     "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":12}],"
                     "\"buffers\":[{\"byteLength\":%u}]}",
                     kName[n], pos, nor, col, (unsigned)bin.size);
            UT_CHECK_MSG(readMade(&m, json, &bin, NULL, &why), "%s: %s", kName[n], why);
            for (i = 0; i < 3; i++) {
                const Scene3dVertex *v = &m.verts[i];
                UT_CHECK_MSG(v->tag[0] == kWantTag[n], "%s tag %g", kName[n],
                             (double)v->tag[0]);
                UT_CHECK(v->normal[1] == kWantLength[n]);
                UT_CHECK(memcmp(v->rgba, kColour, 4) == 0);
            }
        }
    }
done:
    scene3dMeshFree(&m);
    return rc;
}

/* ---- refusals ---- */

static cJSON *firstPrim(cJSON *root) {
    return cJSON_GetArrayItem(
        cJSON_GetObjectItemCaseSensitive(arrayItem(root, "meshes", 0), "primitives"), 0);
}

static void setNumber(cJSON *obj, const char *key, double v) {
    cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
    cJSON_AddNumberToObject(obj, key, v);
}

static void editMode(cJSON *root, void *ctx) {
    (void)ctx;
    setNumber(firstPrim(root), "mode", 1);
}

static void editUri(cJSON *root, void *ctx) {
    cJSON_AddStringToObject(arrayItem(root, "buffers", 0), "uri", (const char *)ctx);
}

static void editCycle(cJSON *root, void *ctx) {
    cJSON *nodes = cJSON_GetObjectItemCaseSensitive(root, "nodes");
    cJSON *back = cJSON_CreateObject();
    int one = 1, zero = 0;
    (void)ctx;
    cJSON_AddItemToObject(cJSON_GetArrayItem(nodes, 0), "children",
                          cJSON_CreateIntArray(&one, 1));
    cJSON_AddItemToObject(back, "children", cJSON_CreateIntArray(&zero, 1));
    cJSON_AddItemToArray(nodes, back);
}

static void editTwice(cJSON *root, void *ctx) {
    /* Two nodes that both have node 2 as their child. */
    cJSON *nodes = cJSON_GetObjectItemCaseSensitive(root, "nodes");
    cJSON *a = cJSON_CreateObject(), *b = cJSON_CreateObject();
    int two = 2, both[2] = { 0, 1 };
    (void)ctx;
    cJSON_AddItemToObject(a, "children", cJSON_CreateIntArray(&two, 1));
    cJSON_AddItemToArray(nodes, a);
    cJSON_AddItemToObject(cJSON_GetArrayItem(nodes, 0), "children",
                          cJSON_CreateIntArray(&two, 1));
    cJSON_AddItemToArray(nodes, b);
    cJSON_DeleteItemFromObjectCaseSensitive(arrayItem(root, "scenes", 0), "nodes");
    cJSON_AddItemToObject(arrayItem(root, "scenes", 0), "nodes",
                          cJSON_CreateIntArray(both, 2));
}

/* Sets a number of accessor 0 or buffer view 0. */
typedef struct NumberEdit {
    const char *list, *key;
    double      value;
} NumberEdit;

static void editNumber(cJSON *root, void *ctx) {
    const NumberEdit *e = (const NumberEdit *)ctx;
    setNumber(arrayItem(root, e->list, 0), e->key, e->value);
}

static void editDropView(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_DeleteItemFromObjectCaseSensitive(arrayItem(root, "accessors", 0),
                                            "bufferView");
}

static void editSparse(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddItemToObject(arrayItem(root, "accessors", 0), "sparse",
                          cJSON_CreateObject());
}

static void editRequired(cJSON *root, void *ctx) {
    cJSON *list = cJSON_CreateArray();
    (void)ctx;
    cJSON_AddItemToArray(list, cJSON_CreateString("KHR_draco_mesh_compression"));
    cJSON_AddItemToObject(root, "extensionsRequired", list);
}

/* Appends `count` copies of the first entry of a top-level list. */
typedef struct CopyEdit {
    const char *list;
    int         count;
} CopyEdit;

static void editCopies(cJSON *root, void *ctx) {
    const CopyEdit *e = (const CopyEdit *)ctx;
    cJSON *list = strcmp(e->list, "primitives") == 0
                      ? cJSON_GetObjectItemCaseSensitive(arrayItem(root, "meshes", 0),
                                                         "primitives")
                      : cJSON_GetObjectItemCaseSensitive(root, e->list);
    int i;
    /* Empty accessors, which nothing reads, so that the JSON stays under
       its own limit. */
    bool empty = strcmp(e->list, "accessors") == 0;
    for (i = 0; i < e->count; i++) {
        cJSON_AddItemToArray(list, empty ? cJSON_CreateObject()
                                         : cJSON_Duplicate(cJSON_GetArrayItem(list, 0), 1));
    }
}

/* Node 0 under a chain of `count` nodes. */
static void editDepth(cJSON *root, void *ctx) {
    cJSON *nodes = cJSON_GetObjectItemCaseSensitive(root, "nodes");
    int count = *(const int *)ctx, i, child = 0, top;
    for (i = 0; i < count; i++) {
        cJSON *n = cJSON_CreateObject();
        cJSON_AddItemToObject(n, "children", cJSON_CreateIntArray(&child, 1));
        cJSON_AddItemToArray(nodes, n);
        child = cJSON_GetArraySize(nodes) - 1;
    }
    top = child;
    cJSON_DeleteItemFromObjectCaseSensitive(arrayItem(root, "scenes", 0), "nodes");
    cJSON_AddItemToObject(arrayItem(root, "scenes", 0), "nodes",
                          cJSON_CreateIntArray(&top, 1));
}

static void editTranslation(cJSON *root, void *ctx) {
    double t[3] = { 12345.0, 0.0, 0.0 };
    (void)ctx;
    cJSON_AddItemToObject(arrayItem(root, "nodes", 0), "translation",
                          cJSON_CreateDoubleArray(t, 3));
}

/* Where an attribute of the file's first primitive (or its indices, for
 * NULL) starts in its BIN. */
static uint8_t *accessorBytes(Scene3dGltfBuffer *b, const char *attr) {
    const uint8_t *bin;
    uint32_t binLength;
    cJSON *root = glbJson(b, &bin, &binLength);
    cJSON *prim, *acc, *view;
    uint8_t *at = NULL;
    int index;
    if (root == NULL) return NULL;
    prim = firstPrim(root);
    index = attr == NULL
                ? intOf(prim, "indices", -1)
                : intOf(cJSON_GetObjectItemCaseSensitive(prim, "attributes"), attr, -1);
    acc = arrayItem(root, "accessors", index);
    view = arrayItem(root, "bufferViews", intOf(acc, "bufferView", -1));
    if (acc != NULL && view != NULL) {
        at = (uint8_t *)bin + intOf(view, "byteOffset", 0) + intOf(acc, "byteOffset", 0);
    }
    cJSON_Delete(root);
    return at;
}

/* A file of one primitive with `verts` vertices at the origin and `indices`
 * 8 bit indices of 0 (none for 0), drawn by `prims` primitives. */
static bool bigFile(Scene3dGltfBuffer *out, uint32_t verts, uint32_t indices,
                    int prims) {
    size_t binLength = (size_t)verts * 12u + ((indices + 3u) & ~3u);
    uint8_t *bin = (uint8_t *)calloc(binLength + 4u, 1);
    char json[2048], prim[256];
    size_t at;
    int i;
    bool ok;
    if (bin == NULL) return false;
    if (indices > 0) {
        snprintf(prim, sizeof(prim),
                 "{\"attributes\":{\"POSITION\":0},\"indices\":1}");
    } else {
        snprintf(prim, sizeof(prim), "{\"attributes\":{\"POSITION\":0}}");
    }
    at = (size_t)snprintf(json, sizeof(json),
                          "{\"asset\":{\"version\":\"2.0\"},\"nodes\":[{\"mesh\":0}],"
                          "\"meshes\":[{\"primitives\":[");
    for (i = 0; i < prims; i++) {
        at += (size_t)snprintf(json + at, sizeof(json) - at, "%s%s", i ? "," : "", prim);
    }
    snprintf(json + at, sizeof(json) - at,
             "]}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":%u,"
             "\"type\":\"VEC3\"},{\"bufferView\":1,\"componentType\":5121,\"count\":%u,"
             "\"type\":\"SCALAR\"}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":%u},"
             "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u}],"
             "\"buffers\":[{\"byteLength\":%u}]}",
             verts, indices > 0 ? indices : 1u, verts * 12u, verts * 12u,
             indices > 0 ? indices : 4u, (unsigned)binLength);
    ok = glbMake(out, json, strlen(json), bin, binLength);
    free(bin);
    return ok;
}

/* out a copy of in. */
static bool bufCopy(Scene3dGltfBuffer *out, const Scene3dGltfBuffer *in) {
    free(out->data);
    out->data = (uint8_t *)malloc(in->size);
    out->size = out->cap = out->data != NULL ? in->size : 0;
    if (out->data == NULL) return false;
    memcpy(out->data, in->data, in->size);
    return true;
}

/* Refused, with a reason that says `says`, and out left empty. */
static int refused(const Scene3dGltfBuffer *b, size_t size, const char *says,
                   const char *what) {
    Scene3dMesh m;
    const char *why = NULL;
    int rc = 0;
    scene3dMeshInit(&m);
    junk(&m);
    UT_CHECK_MSG(!scene3dGltfRead(&m, b->data, size, NULL, &why), "%s is read", what);
    UT_CHECK_MSG(why != NULL && why[0] != '\0', "%s: no reason", what);
    UT_CHECK_MSG(says == NULL || strstr(why, says) != NULL, "%s: \"%s\", want \"%s\"",
                 what, why, says);
    UT_CHECK_MSG(m.vertCount == 0 && m.indexCount == 0, "%s: mesh not emptied", what);
done:
    scene3dMeshFree(&m);
    return rc;
}

/* Files the reader must refuse, every one with a reason and an empty mesh. */
int run_scene3d_gltf_read_refuse(void) {
    Scene3dMesh built, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b, bad;
    Scene3dGltfModel model;
    const char *why = NULL;
    uint8_t *p;
    size_t len;
    int rc = 0, i;

    scene3dMeshInit(&built);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&bad);
    memset(&team, 0, sizeof(team));
    snprintf(model.name, sizeof(model.name), "tree_top");
    model.what = SCENE3D_GLTF_TREE_TOP;
    model.param = 1;
    model.all = true;
    UT_CHECK(writeModel(&b, &built, &team, &model, kScene3dGltfTeamColour));
    UT_CHECK(scene3dGltfRead(&read, b.data, b.size, NULL, &why));

    /* Cut short anywhere, and with no bytes at all. */
    for (len = 0; len < b.size; len++) {
        UT_CHECK(refused(&b, len, NULL, "a file cut short") == 0);
    }
    UT_CHECK(!scene3dGltfRead(&read, NULL, 0, NULL, &why) && why != NULL);

    /* The header and the chunks. */
    UT_CHECK(bufCopy(&bad, &b));
    bad.data[0] = 'x';
    UT_CHECK(refused(&bad, bad.size, "not a glTF", "wrong magic") == 0);
    memcpy(bad.data, b.data, b.size);
    bad.data[4] = 1;
    UT_CHECK(refused(&bad, bad.size, "version", "version 1") == 0);
    memcpy(bad.data, b.data, b.size);
    bad.data[12] = (uint8_t)(b.size & 0xFF);
    bad.data[13] = (uint8_t)(b.size >> 8);
    UT_CHECK(refused(&bad, bad.size, "JSON chunk runs past", "JSON chunk overrun") == 0);
    memcpy(bad.data, b.data, b.size);
    p = bad.data + 20 + readU32(b.data + 12);
    p[0] = (uint8_t)(p[0] + 4);
    UT_CHECK(refused(&bad, bad.size, "BIN chunk runs past", "BIN chunk overrun") == 0);
    memcpy(bad.data, b.data, b.size);
    p[4] = 'X';
    UT_CHECK(refused(&bad, bad.size, "not BIN", "second chunk not BIN") == 0);

    /* Accessors and buffer views that do not fit. */
    {
        static const NumberEdit kEdits[] = {
            { "accessors", "count", 100000 },
            { "accessors", "count", 1e9 },
            { "accessors", "byteOffset", 4000000000.0 },
            { "accessors", "byteOffset", -4 },
            { "accessors", "componentType", 5124 },
            { "bufferViews", "byteLength", 4000000000.0 },
            { "bufferViews", "byteOffset", 4294967292.0 },
            { "bufferViews", "byteStride", 2 },
            { "bufferViews", "byteStride", 256 },
            { "bufferViews", "buffer", 1 },
            { "accessors", "bufferView", 999 },
            { "accessors", "count", 0.5 }
        };
        for (i = 0; i < (int)(sizeof(kEdits) / sizeof(kEdits[0])); i++) {
            UT_CHECK(glbEdit(&bad, &b, editNumber, (void *)&kEdits[i]));
            UT_CHECK_MSG(refused(&bad, bad.size, NULL, kEdits[i].key) == 0, "edit %d", i);
        }
    }
    UT_CHECK(glbEdit(&bad, &b, editDropView, NULL));
    UT_CHECK(refused(&bad, bad.size, "no buffer view", "no buffer view") == 0);
    UT_CHECK(glbEdit(&bad, &b, editSparse, NULL));
    UT_CHECK(refused(&bad, bad.size, "sparse", "sparse") == 0);

    /* An index past the vertices, and a position that is not a number. */
    UT_CHECK(glbEdit(&bad, &b, editMode, NULL));
    UT_CHECK(refused(&bad, bad.size, "not triangles", "lines") == 0);
    UT_CHECK(bufCopy(&bad, &b));
    {
        uint32_t past = built.vertCount;
        p = accessorBytes(&bad, NULL);
        UT_CHECK(p != NULL);
        memcpy(p, &past, 4);
        UT_CHECK(refused(&bad, bad.size, "index past", "index past") == 0);
    }
    UT_CHECK(bufCopy(&bad, &b));
    {
        float nan = NAN;
        p = accessorBytes(&bad, "POSITION");
        UT_CHECK(p != NULL);
        memcpy(p + 4, &nan, 4);
        UT_CHECK(refused(&bad, bad.size, "not finite", "NaN position") == 0);
        nan = INFINITY;
        memcpy(p + 4, &nan, 4);
        UT_CHECK(refused(&bad, bad.size, "not finite", "infinite position") == 0);
    }
    /* A tag a float cannot keep whole, or not a number at all. */
    {
        static const float kTags[] = { 16777216.0f, -16777216.0f, 1e30f,
                                       NAN, INFINITY };
        uint8_t *tag;
        UT_CHECK(bufCopy(&bad, &b));
        tag = accessorBytes(&bad, "_TAG");
        UT_CHECK(tag != NULL);
        for (i = 0; i < (int)(sizeof(kTags) / sizeof(kTags[0])); i++) {
            memcpy(bad.data, b.data, b.size);
            memcpy(tag, &kTags[i], 4);
            UT_CHECK_MSG(refused(&bad, bad.size, "tag", "a tag out of reach") == 0,
                         "tag %d", i);
        }
    }

    /* Outside the file, loops, extensions and numbers too big for a float. */
    UT_CHECK(glbEdit(&bad, &b, editUri, (void *)"model.bin"));
    UT_CHECK(refused(&bad, bad.size, "BIN chunk", "a buffer uri") == 0);
    UT_CHECK(glbEdit(&bad, &b, editUri,
                     (void *)"data:application/octet-stream;base64,AAAA"));
    UT_CHECK(refused(&bad, bad.size, "BIN chunk", "a data uri") == 0);
    UT_CHECK(glbEdit(&bad, &b, editCycle, NULL));
    UT_CHECK(refused(&bad, bad.size, "loop", "a node cycle") == 0);
    UT_CHECK(glbEdit(&bad, &b, editTwice, NULL));
    UT_CHECK(refused(&bad, bad.size, "twice", "a node with two parents") == 0);
    UT_CHECK(glbEdit(&bad, &b, editRequired, NULL));
    UT_CHECK(refused(&bad, bad.size, "extension", "a required extension") == 0);
    UT_CHECK(glbEdit(&bad, &b, editTranslation, NULL));
    {
        char *at = strstr((char *)bad.data + 20, "12345");
        UT_CHECK(at != NULL);
        memcpy(at, "1e999", 5);
        UT_CHECK(refused(&bad, bad.size, "not finite", "an infinite translation") == 0);
    }

    /* Over each limit. */
    {
        CopyEdit nodes = { "nodes", (int)SCENE3D_GLTF_READ_NODES_MAX };
        CopyEdit mats = { "materials", (int)SCENE3D_GLTF_READ_MATERIALS_MAX };
        CopyEdit prims = { "primitives", (int)SCENE3D_GLTF_READ_PRIMS_MAX };
        CopyEdit accs = { "accessors", (int)SCENE3D_GLTF_READ_ARRAYS_MAX };
        int depth = (int)SCENE3D_GLTF_READ_DEPTH_MAX;
        UT_CHECK(glbEdit(&bad, &b, editCopies, &nodes));
        UT_CHECK(refused(&bad, bad.size, "too many", "too many nodes") == 0);
        UT_CHECK(glbEdit(&bad, &b, editCopies, &mats));
        UT_CHECK(refused(&bad, bad.size, "too many", "too many materials") == 0);
        UT_CHECK(glbEdit(&bad, &b, editCopies, &prims));
        UT_CHECK(refused(&bad, bad.size, "too many primitives", "too many primitives") == 0);
        UT_CHECK(glbEdit(&bad, &b, editCopies, &accs));
        UT_CHECK(refused(&bad, bad.size, "too many", "too many accessors") == 0);
        UT_CHECK(glbEdit(&bad, &b, editDepth, &depth));
        UT_CHECK(refused(&bad, bad.size, "too deep", "nodes too deep") == 0);
        /* One under each is read. */
        nodes.count--;
        mats.count--;
        prims.count = (int)SCENE3D_GLTF_READ_PRIMS_MAX - 1;
        depth--;
        UT_CHECK(glbEdit(&bad, &b, editCopies, &nodes));
        UT_CHECK_MSG(scene3dGltfRead(&read, bad.data, bad.size, NULL, &why), "%s", why);
        UT_CHECK(glbEdit(&bad, &b, editCopies, &mats));
        UT_CHECK_MSG(scene3dGltfRead(&read, bad.data, bad.size, NULL, &why), "%s", why);
        UT_CHECK(glbEdit(&bad, &b, editCopies, &prims));
        UT_CHECK_MSG(scene3dGltfRead(&read, bad.data, bad.size, NULL, &why), "%s", why);
        UT_CHECK(read.vertCount == built.vertCount * SCENE3D_GLTF_READ_PRIMS_MAX);
        UT_CHECK(glbEdit(&bad, &b, editDepth, &depth));
        UT_CHECK_MSG(scene3dGltfRead(&read, bad.data, bad.size, NULL, &why), "%s", why);
    }
    UT_CHECK(bigFile(&bad, SCENE3D_GLTF_READ_VERTS_MAX + 2u, 0, 1));
    UT_CHECK(refused(&bad, bad.size, "too many vertices", "too many vertices") == 0);
    UT_CHECK(bigFile(&bad, SCENE3D_GLTF_READ_VERTS_MAX - 1u, 0, 1));
    UT_CHECK_MSG(scene3dGltfRead(&read, bad.data, bad.size, NULL, &why), "%s", why);
    UT_CHECK(bigFile(&bad, 3, 120000, 2));
    UT_CHECK(refused(&bad, bad.size, "too many triangles", "too many triangles") == 0);
    UT_CHECK(bigFile(&bad, 3, 3u * SCENE3D_GLTF_READ_TRIS_MAX, 1));
    UT_CHECK_MSG(scene3dGltfRead(&read, bad.data, bad.size, NULL, &why), "%s", why);
    UT_CHECK(read.indexCount == 3u * SCENE3D_GLTF_READ_TRIS_MAX);
    {
        /* A JSON chunk and a file over their limits. */
        size_t big = SCENE3D_GLTF_READ_JSON_MAX + 8u;
        char *json = (char *)malloc(big);
        UT_CHECK(json != NULL);
        memset(json, ' ', big);
        memcpy(json, "{\"asset\":{\"version\":\"2.0\"}}", 27);
        UT_CHECK(glbMake(&bad, json, big, NULL, 0));
        free(json);
        UT_CHECK(refused(&bad, bad.size, "JSON chunk is over", "JSON too big") == 0);
        free(bad.data);
        bad.size = bad.cap = SCENE3D_GLTF_READ_FILE_MAX + 4u;
        bad.data = (uint8_t *)calloc(bad.size, 1);
        UT_CHECK(bad.data != NULL);
        memcpy(bad.data, b.data, 12);
        UT_CHECK(refused(&bad, bad.size, "size limit", "file too big") == 0);
    }
done:
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&bad);
    scene3dMeshFree(&built);
    scene3dMeshFree(&read);
    return rc;
}

/* ---- the size check ---- */

static void moveMesh(Scene3dMesh *out, const Scene3dMesh *in, float scale,
                     float east) {
    uint32_t i;
    scene3dMeshClear(out);
    scene3dMeshReserve(out, in->vertCount, in->indexCount);
    for (i = 0; i < in->vertCount; i++) {
        Scene3dVertex v = in->verts[i];
        v.pos[0] = v.pos[0] * scale + east;
        v.pos[1] *= scale;
        v.pos[2] *= scale;
        out->verts[out->vertCount++] = v;
    }
    memcpy(out->indices, in->indices, in->indexCount * sizeof(uint32_t));
    out->indexCount = in->indexCount;
}

/* Every built-in stands in for itself; one under half its size, half as big
 * again (for a tree, which may be as big as a fir, two and a half times),
 * or moved two squares east does not. The shell, the explosion's
 * stages and the bird are held to a looser rule
 * (run_scene3d_gltf_size_effects), which takes those three, so for them it
 * is one a fifth of its size, two and a half times as big, or moved three
 * squares east. */
int run_scene3d_gltf_size_check(void) {
    static const struct {
        float scale, east;
    } kWrong[] = { { 0.4f, 0.0f }, { 1.5f, 0.0f }, { 1.0f, 2.0f } },
      kWrongEffect[] = { { 0.2f, 0.0f }, { 2.5f, 0.0f }, { 1.0f, 3.0f } },
      kWrongTree[] = { { 0.4f, 0.0f }, { 2.5f, 0.0f }, { 1.0f, 2.0f } };
    Scene3dMesh built, moved;
    const char *why = NULL;
    int rc = 0, i, w;

    scene3dMeshInit(&built);
    scene3dMeshInit(&moved);
    loadModels();
    for (i = 0; i < s_modelCount; i++) {
        const Scene3dGltfModel *model = &s_models[i];
        scene3dMeshClear(&built);
        UT_CHECK(scene3dGltfModelBuild(&built, model->what, model->param,
                                       kScene3dGltfTeamColour));
        UT_CHECK_MSG(scene3dGltfSizeCheck(&built, model->what, model->param, &why),
                     "%s: %s", model->name, why);
        for (w = 0; w < (int)(sizeof(kWrong) / sizeof(kWrong[0])); w++) {
            bool effect = model->what == SCENE3D_MODEL_SHELL ||
                          model->what == SCENE3D_MODEL_EXPLOSION ||
                          model->what == SCENE3D_MODEL_BIRD;
            /* A tree may be as big as the miniature look's fir of its
               variant, which stands taller than the round one. */
            bool tree = model->what == SCENE3D_MODEL_TREE ||
                        model->what == SCENE3D_GLTF_TREE_FAR;
            float scale = effect ? kWrongEffect[w].scale
                          : tree ? kWrongTree[w].scale
                                 : kWrong[w].scale;
            float east = effect ? kWrongEffect[w].east
                         : tree ? kWrongTree[w].east
                                : kWrong[w].east;
            moveMesh(&moved, &built, scale, east);
            why = NULL;
            UT_CHECK_MSG(!scene3dGltfSizeCheck(&moved, model->what, model->param, &why),
                         "%s scaled %g moved %g passes", model->name,
                         (double)scale, (double)east);
            UT_CHECK(why != NULL && why[0] != '\0');
        }
    }
    /* What it says, for a tank. */
    scene3dMeshClear(&built);
    UT_CHECK(scene3dGltfModelBuild(&built, SCENE3D_MODEL_TANK, 0, NULL));
    for (w = 0; w < (int)(sizeof(kWrong) / sizeof(kWrong[0])); w++) {
        moveMesh(&moved, &built, kWrong[w].scale, kWrong[w].east);
        scene3dGltfSizeCheck(&moved, SCENE3D_MODEL_TANK, 0, &why);
        printf("  tank scaled %.1f moved %.0f: %s\n", (double)kWrong[w].scale,
               (double)kWrong[w].east, why);
    }
    moveMesh(&moved, &built, 1.2f, 0.0f);
    UT_CHECK_MSG(scene3dGltfSizeCheck(&moved, SCENE3D_MODEL_TANK, 0, &why), "%s", why);
    moveMesh(&moved, &built, 0.6f, 0.0f);
    UT_CHECK_MSG(scene3dGltfSizeCheck(&moved, SCENE3D_MODEL_TANK, 0, &why), "%s", why);
    scene3dMeshClear(&moved);
    UT_CHECK(!scene3dGltfSizeCheck(&moved, SCENE3D_MODEL_TANK, 0, &why));
    UT_CHECK(!scene3dGltfSizeCheck(&built, 999, 0, &why));
done:
    scene3dMeshFree(&built);
    scene3dMeshFree(&moved);
    return rc;
}

/* ---- a model's image ---- */

/* An image of odd size whose every pixel differs from its neighbours, with
 * alpha that varies, so that a single pixel lost or moved shows. */
static bool testImage(Scene3dGltfImage *image, int w, int h) {
    int x, y;
    image->rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    image->width = w;
    image->height = h;
    if (image->rgba == NULL) return false;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            uint8_t *p = &image->rgba[((size_t)y * (size_t)w + (size_t)x) * 4u];
            p[0] = (uint8_t)(x * 7 + y * 3);
            p[1] = (uint8_t)(x * 13 ^ y * 5);
            p[2] = (uint8_t)(255 - x * y);
            p[3] = (uint8_t)(128 + (x + y) % 128);
        }
    }
    return true;
}

/* The tank built in colour, its team parts found, and every vertex given
 * texture coordinates from where it is, all of them 0 or more. */
static bool texturedTank(Scene3dMesh *m, Scene3dGltfTeam *team,
                         const uint8_t colour[4]) {
    uint32_t i;
    if (!scene3dGltfFindTeamOfModel(team, m, SCENE3D_MODEL_TANK, 0, colour)) {
        return false;
    }
    for (i = 0; i < m->vertCount; i++) {
        m->verts[i].uv[0] = m->verts[i].pos[0] + 0.5f;
        m->verts[i].uv[1] = m->verts[i].pos[2] * 2.0f + m->verts[i].pos[1] + 1.5f;
    }
    return true;
}

static bool samePixels(const Scene3dGltfImage *a, const Scene3dGltfImage *b) {
    return a->rgba != NULL && b->rgba != NULL && a->width == b->width &&
           a->height == b->height &&
           memcmp(a->rgba, b->rgba, (size_t)a->width * (size_t)a->height * 4u) == 0;
}

/* A file written with an image and read back gives the same mesh and the
 * same pixels; read with no pixels it gives the image's size alone; read by
 * scene3dGltfRead it gives the same mesh; and written with no image it is
 * byte for byte scene3dGltfWrite's file. */
int run_scene3d_gltf_image_round_trip(void) {
    Scene3dMesh built, grouped, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b, plain;
    Scene3dGltfImage image, got;
    Scene3dGltfImage none = { NULL, 0, 0 };
    const char *why = NULL;
    int rc = 0;

    scene3dMeshInit(&built);
    scene3dMeshInit(&grouped);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&plain);
    memset(&team, 0, sizeof(team));
    memset(&image, 0, sizeof(image));
    memset(&got, 0, sizeof(got));
    UT_CHECK(testImage(&image, 37, 23));
    UT_CHECK(texturedTank(&built, &team, kScene3dGltfTeamColour));
    UT_CHECK(scene3dGltfWriteImage(&b, &built, &team, "tank", &image));
    UT_CHECK(scene3dGltfGroup(&grouped, &built, &team));

    junk(&read);
    UT_CHECK_MSG(scene3dGltfReadImage(&read, &got, true, b.data, b.size,
                                      kScene3dGltfTeamColour, &why),
                 "%s", why != NULL ? why : "");
    UT_CHECK(meshesSame(&read, &grouped, "textured tank") == 0);
    UT_CHECK(samePixels(&got, &image));
    scene3dGltfImageFree(&got);

    UT_CHECK(scene3dGltfReadImage(&read, &got, false, b.data, b.size,
                                  kScene3dGltfTeamColour, &why));
    UT_CHECK(got.rgba == NULL && got.width == 37 && got.height == 23);
    UT_CHECK(meshesSame(&read, &grouped, "textured tank, no pixels") == 0);
    UT_CHECK(scene3dGltfReadImage(&read, NULL, false, b.data, b.size,
                                  kScene3dGltfTeamColour, &why));
    UT_CHECK(meshesSame(&read, &grouped, "textured tank, no image") == 0);
    UT_CHECK(scene3dGltfRead(&read, b.data, b.size, kScene3dGltfTeamColour,
                             &why));
    UT_CHECK(meshesSame(&read, &grouped, "textured tank, plain read") == 0);

    /* No image: scene3dGltfWrite's file exactly, and read for a texture it
       has no coordinates and no image. */
    UT_CHECK(scene3dGltfWriteImage(&b, &built, &team, "tank", NULL));
    UT_CHECK(scene3dGltfWriteImage(&plain, &built, &team, "tank", &none));
    UT_CHECK(b.size == plain.size && memcmp(b.data, plain.data, b.size) == 0);
    UT_CHECK(scene3dGltfWrite(&plain, &built, &team, "tank"));
    UT_CHECK(b.size == plain.size && memcmp(b.data, plain.data, b.size) == 0);
    UT_CHECK(scene3dGltfReadImage(&read, &got, true, b.data, b.size, NULL, &why));
    UT_CHECK(got.rgba == NULL && got.width == 0 && got.height == 0);
    UT_CHECK(read.vertCount == grouped.vertCount);
    UT_CHECK(read.verts[0].uv[0] == SCENE3D_UV_NONE &&
             read.verts[0].uv[1] == SCENE3D_UV_NONE);
done:
    scene3dGltfImageFree(&image);
    scene3dGltfImageFree(&got);
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&plain);
    scene3dMeshFree(&built);
    scene3dMeshFree(&grouped);
    scene3dMeshFree(&read);
    return rc;
}

/* A quad with these texture coordinates at its four corners. */
static bool uvQuad(Scene3dMesh *m, const float uv[4][2]) {
    static const float a[3] = { -0.2f, 0.0f, -0.2f }, b[3] = { 0.2f, 0.0f, -0.2f };
    static const float c[3] = { 0.2f, 0.0f, 0.2f }, d[3] = { -0.2f, 0.0f, 0.2f };
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    int k;
    scene3dMeshClear(m);
    if (!scene3dMeshAddQuad(m, a, b, c, d, NULL, white) || m->vertCount != 4) {
        return false;
    }
    for (k = 0; k < 4; k++) {
        m->verts[k].uv[0] = uv[k][0];
        m->verts[k].uv[1] = uv[k][1];
    }
    return true;
}

/* Coordinates past 1 are kept exactly; a part with coordinates below 0 is
 * moved by whole repeats, each way by its own, until its least is in 0..1. */
int run_scene3d_gltf_image_uv_outside(void) {
    static const float kOut[4][2] = {
        { 3.25f, 7.5f }, { 0.0f, 12.0f }, { 41.125f, 0.5f }, { 1.0f, 1.0f }
    };
    static const float kBelow[4][2] = {
        { -2.25f, -0.5f }, { 1.0f, 3.5f }, { 0.5f, 0.25f }, { -1.0f, 0.0f }
    };
    static const float kMoved[4][2] = {
        { 0.75f, 0.5f }, { 4.0f, 4.5f }, { 3.5f, 1.25f }, { 2.0f, 1.0f }
    };
    Scene3dMesh m, read;
    Scene3dGltfBuffer b;
    Scene3dGltfImage image, got;
    const char *why = NULL;
    int rc = 0, k, pass;

    scene3dMeshInit(&m);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    memset(&image, 0, sizeof(image));
    memset(&got, 0, sizeof(got));
    UT_CHECK(testImage(&image, 8, 8));
    for (pass = 0; pass < 2; pass++) {
        const float (*want)[2] = pass == 0 ? kOut : kMoved;
        UT_CHECK(uvQuad(&m, pass == 0 ? kOut : kBelow));
        UT_CHECK(scene3dGltfWriteImage(&b, &m, NULL, "quad", &image));
        UT_CHECK_MSG(scene3dGltfReadImage(&read, &got, true, b.data, b.size, NULL,
                                          &why),
                     "%s", why != NULL ? why : "");
        UT_CHECK(read.vertCount == 4);
        for (k = 0; k < 4; k++) {
            UT_CHECK_MSG(read.verts[k].uv[0] == want[k][0] &&
                             read.verts[k].uv[1] == want[k][1],
                         "pass %d corner %d: %g %g, want %g %g", pass, k,
                         (double)read.verts[k].uv[0], (double)read.verts[k].uv[1],
                         (double)want[k][0], (double)want[k][1]);
        }
        scene3dGltfImageFree(&got);
    }
done:
    scene3dGltfImageFree(&image);
    scene3dGltfImageFree(&got);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&m);
    scene3dMeshFree(&read);
    return rc;
}

/* The first material's baseColorTexture. */
static cJSON *firstTextureInfo(cJSON *root) {
    return cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(arrayItem(root, "materials", 0),
                                         "pbrMetallicRoughness"),
        "baseColorTexture");
}

static void editTransform(cJSON *root, void *ctx) {
    cJSON *ext = cJSON_CreateObject(), *xf = cJSON_CreateObject();
    double offset[2] = { 0.5, 0.25 }, scale[2] = { 2.0, 3.0 };
    (void)ctx;
    cJSON_AddItemToObject(xf, "offset", cJSON_CreateDoubleArray(offset, 2));
    cJSON_AddItemToObject(xf, "scale", cJSON_CreateDoubleArray(scale, 2));
    cJSON_AddNumberToObject(xf, "rotation", 1.5707963267948966);
    cJSON_AddItemToObject(ext, "KHR_texture_transform", xf);
    cJSON_AddItemToObject(firstTextureInfo(root), "extensions", ext);
}

/* KHR_texture_transform is applied to the coordinates on reading: scaled,
 * turned and offset as glTF has it, u' = cos r sx u + sin r sy v + ox and
 * v' = -sin r sx u + cos r sy v + oy. */
int run_scene3d_gltf_image_transform(void) {
    static const float kUv[4][2] = {
        { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.25f, 0.5f }
    };
    Scene3dMesh m, read;
    Scene3dGltfBuffer b, moved;
    Scene3dGltfImage image;
    const char *why = NULL;
    int rc = 0, k;

    scene3dMeshInit(&m);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&moved);
    memset(&image, 0, sizeof(image));
    UT_CHECK(testImage(&image, 4, 4));
    UT_CHECK(uvQuad(&m, kUv));
    UT_CHECK(scene3dGltfWriteImage(&b, &m, NULL, "quad", &image));
    UT_CHECK(glbEdit(&moved, &b, editTransform, NULL));
    UT_CHECK_MSG(scene3dGltfReadImage(&read, NULL, false, moved.data, moved.size,
                                      NULL, &why),
                 "%s", why != NULL ? why : "");
    for (k = 0; k < 4; k++) {
        /* r = pi / 2: u' = 3 v + 0.5, v' = -2 u + 0.25, then moved by whole
           repeats so that v' is not below 0: the least is -1.75, so by 2. */
        float u = 3.0f * kUv[k][1] + 0.5f, v = -2.0f * kUv[k][0] + 0.25f + 2.0f;
        UT_CHECK_MSG(fabsf(read.verts[k].uv[0] - u) < 1e-5f &&
                         fabsf(read.verts[k].uv[1] - v) < 1e-5f,
                     "corner %d: %g %g, want %g %g", k,
                     (double)read.verts[k].uv[0], (double)read.verts[k].uv[1],
                     (double)u, (double)v);
    }
    /* Read with no texture, the transform is nothing to it. */
    UT_CHECK(scene3dGltfRead(&read, moved.data, moved.size, NULL, &why));
    for (k = 0; k < 4; k++) {
        UT_CHECK(read.verts[k].uv[0] == kUv[k][0] && read.verts[k].uv[1] == kUv[k][1]);
    }
done:
    scene3dGltfImageFree(&image);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&moved);
    scene3dMeshFree(&m);
    scene3dMeshFree(&read);
    return rc;
}

/* ---- textured files the reader refuses ---- */

static void editImageUri(cJSON *root, void *ctx) {
    cJSON *img = arrayItem(root, "images", 0);
    (void)ctx;
    cJSON_DeleteItemFromObjectCaseSensitive(img, "bufferView");
    cJSON_AddStringToObject(img, "uri", "data:image/png;base64,AAAA");
}

static void editImageUriToo(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddStringToObject(arrayItem(root, "images", 0), "uri", "camo.png");
}

/* A second image and texture, the same bytes in a buffer view of their own,
 * named by the second material. */
static void editTwoImages(cJSON *root, void *ctx) {
    cJSON *views = cJSON_GetObjectItemCaseSensitive(root, "bufferViews");
    cJSON *img = arrayItem(root, "images", 0), *tex, *img2, *view2, *info;
    int viewIndex = (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble;
    (void)ctx;
    view2 = cJSON_Duplicate(cJSON_GetArrayItem(views, viewIndex), true);
    cJSON_AddItemToArray(views, view2);
    img2 = cJSON_Duplicate(img, true);
    cJSON_ReplaceItemInObjectCaseSensitive(
        img2, "bufferView", cJSON_CreateNumber(cJSON_GetArraySize(views) - 1));
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(root, "images"), img2);
    tex = cJSON_Duplicate(arrayItem(root, "textures", 0), true);
    cJSON_ReplaceItemInObjectCaseSensitive(tex, "source", cJSON_CreateNumber(1));
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(root, "textures"), tex);
    info = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(arrayItem(root, "materials", 1),
                                         "pbrMetallicRoughness"),
        "baseColorTexture");
    cJSON_ReplaceItemInObjectCaseSensitive(info, "index", cJSON_CreateNumber(1));
}

/* The same image twice, in one buffer view: one image, which is read. */
static void editSameImageTwice(cJSON *root, void *ctx) {
    cJSON *tex, *info;
    (void)ctx;
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(root, "images"),
                         cJSON_Duplicate(arrayItem(root, "images", 0), true));
    tex = cJSON_Duplicate(arrayItem(root, "textures", 0), true);
    cJSON_ReplaceItemInObjectCaseSensitive(tex, "source", cJSON_CreateNumber(1));
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(root, "textures"), tex);
    info = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(arrayItem(root, "materials", 1),
                                         "pbrMetallicRoughness"),
        "baseColorTexture");
    cJSON_ReplaceItemInObjectCaseSensitive(info, "index", cJSON_CreateNumber(1));
}

static void editTexCoord(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddNumberToObject(firstTextureInfo(root), "texCoord", 1);
}

static void editNoSource(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_DeleteItemFromObjectCaseSensitive(arrayItem(root, "textures", 0), "source");
}

static void editMime(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_ReplaceItemInObjectCaseSensitive(arrayItem(root, "images", 0),
                                           "mimeType", cJSON_CreateString("image/jpeg"));
}

static void editWebp(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_ReplaceItemInObjectCaseSensitive(arrayItem(root, "images", 0),
                                           "mimeType", cJSON_CreateString("image/webp"));
}

/* The image's buffer view `cut` bytes shorter. */
static void editImageShort(cJSON *root, void *ctx) {
    int cut = *(const int *)ctx;
    cJSON *img = arrayItem(root, "images", 0);
    int viewIndex = (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble;
    cJSON *view = arrayItem(root, "bufferViews", viewIndex);
    double length = cJSON_GetObjectItemCaseSensitive(view, "byteLength")->valuedouble;
    cJSON_ReplaceItemInObjectCaseSensitive(view, "byteLength",
                                           cJSON_CreateNumber(length - cut));
}

/* Where the image's bytes start in the file. */
static uint8_t *imageBytes(Scene3dGltfBuffer *b, uint32_t *length) {
    const uint8_t *bin;
    uint32_t binLength, offset;
    cJSON *root = glbJson(b, &bin, &binLength), *img, *view;
    uint8_t *at = NULL;
    if (root == NULL) return NULL;
    img = arrayItem(root, "images", 0);
    view = arrayItem(root, "bufferViews",
                     (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble);
    offset = (uint32_t)cJSON_GetObjectItemCaseSensitive(view, "byteOffset")->valuedouble;
    *length = (uint32_t)cJSON_GetObjectItemCaseSensitive(view, "byteLength")->valuedouble;
    at = (uint8_t *)bin + offset;
    cJSON_Delete(root);
    return at;
}

/* The file with its image grown to `length` bytes by zeroes after the PNG,
 * all of them in its buffer view, which is the last thing in the BIN. */
static bool growImage(Scene3dGltfBuffer *out, const Scene3dGltfBuffer *in,
                      uint32_t length) {
    const uint8_t *bin;
    uint32_t binLength, offset;
    cJSON *root = glbJson(in, &bin, &binLength), *img, *view;
    uint8_t *grown;
    char *text;
    bool ok;
    if (root == NULL) return false;
    img = arrayItem(root, "images", 0);
    view = arrayItem(root, "bufferViews",
                     (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble);
    offset = (uint32_t)cJSON_GetObjectItemCaseSensitive(view, "byteOffset")->valuedouble;
    grown = (uint8_t *)calloc((size_t)offset + length, 1);
    ok = grown != NULL;
    if (ok) {
        memcpy(grown, bin, binLength < offset + length ? binLength : offset + length);
        cJSON_ReplaceItemInObjectCaseSensitive(view, "byteLength",
                                               cJSON_CreateNumber(length));
        cJSON_ReplaceItemInObjectCaseSensitive(
            arrayItem(root, "buffers", 0), "byteLength",
            cJSON_CreateNumber((double)(((size_t)offset + length + 3u) & ~(size_t)3u)));
        text = cJSON_PrintUnformatted(root);
        ok = text != NULL && glbMake(out, text, strlen(text), grown, (size_t)offset + length);
        cJSON_free(text);
    }
    free(grown);
    cJSON_Delete(root);
    return ok;
}

/* Refused when read for a texture with pixels, with a reason that says
 * `says`, the mesh empty and no image; and read by scene3dGltfRead, which
 * leaves textures alone, where readPlain is true. */
static int refusedImage(const Scene3dGltfBuffer *b, const char *says,
                        const char *what, bool readPlain) {
    Scene3dMesh m;
    Scene3dGltfImage got;
    const char *why = NULL;
    int rc = 0;
    scene3dMeshInit(&m);
    memset(&got, 0, sizeof(got));
    junk(&m);
    UT_CHECK_MSG(!scene3dGltfReadImage(&m, &got, true, b->data, b->size, NULL, &why),
                 "%s is read", what);
    UT_CHECK_MSG(why != NULL && why[0] != '\0', "%s: no reason", what);
    UT_CHECK_MSG(says == NULL || strstr(why, says) != NULL, "%s: \"%s\", want \"%s\"",
                 what, why, says);
    UT_CHECK_MSG(m.vertCount == 0 && m.indexCount == 0, "%s: mesh not emptied", what);
    UT_CHECK_MSG(got.rgba == NULL && got.width == 0, "%s: an image is left", what);
    if (readPlain) {
        UT_CHECK_MSG(scene3dGltfRead(&m, b->data, b->size, NULL, &why),
                     "%s: refused with no texture: %s", what, why);
    }
done:
    scene3dGltfImageFree(&got);
    scene3dMeshFree(&m);
    return rc;
}

static uint32_t bigEndian(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* Textured files the reader refuses: an image by uri, two different images,
 * one over the byte limit, a PNG cut short or spoiled, a header that claims
 * a huge image, a texture reading other coordinates or with no image of its
 * own, and an image that is not the kind its mimeType says. Each still reads
 * as a plain model, but for those spoiled outside the image. */
int run_scene3d_gltf_image_refuse(void) {
    Scene3dMesh built, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b, bad;
    Scene3dGltfImage image, got;
    const char *why = NULL;
    uint8_t *png;
    uint32_t pngLength, at, ihdr = 0;
    int rc = 0, cut;

    scene3dMeshInit(&built);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&bad);
    memset(&team, 0, sizeof(team));
    memset(&image, 0, sizeof(image));
    memset(&got, 0, sizeof(got));
    UT_CHECK(testImage(&image, 64, 48));
    UT_CHECK(texturedTank(&built, &team, kScene3dGltfTeamColour));
    UT_CHECK(scene3dGltfWriteImage(&b, &built, &team, "tank", &image));
    UT_CHECK(scene3dGltfReadImage(&read, &got, true, b.data, b.size, NULL, &why));
    scene3dGltfImageFree(&got);

    UT_CHECK(glbEdit(&bad, &b, editImageUri, NULL));
    UT_CHECK(refusedImage(&bad, "uri", "an image by a data uri", true) == 0);
    UT_CHECK(glbEdit(&bad, &b, editImageUriToo, NULL));
    UT_CHECK(refusedImage(&bad, "uri", "an image with a uri as well", true) == 0);
    UT_CHECK(glbEdit(&bad, &b, editTwoImages, NULL));
    UT_CHECK(refusedImage(&bad, "two different images", "two images", true) == 0);
    UT_CHECK(glbEdit(&bad, &b, editSameImageTwice, NULL));
    UT_CHECK_MSG(scene3dGltfReadImage(&read, &got, true, bad.data, bad.size, NULL,
                                      &why),
                 "one image named twice: %s", why != NULL ? why : "");
    UT_CHECK(samePixels(&got, &image));
    scene3dGltfImageFree(&got);
    UT_CHECK(glbEdit(&bad, &b, editTexCoord, NULL));
    UT_CHECK(refusedImage(&bad, "TEXCOORD_0", "the second set of coordinates",
                          true) == 0);
    UT_CHECK(glbEdit(&bad, &b, editNoSource, NULL));
    UT_CHECK(refusedImage(&bad, "no image of a kind", "a texture with no source",
                          true) == 0);
    UT_CHECK(glbEdit(&bad, &b, editMime, NULL));
    UT_CHECK(refusedImage(&bad, "mimeType", "a PNG called a JPEG", true) == 0);
    UT_CHECK(glbEdit(&bad, &b, editWebp, NULL));
    UT_CHECK(refusedImage(&bad, "not a PNG or a JPEG", "a WebP", true) == 0);

    /* Over the byte limit, and just under it, where the zeroes after the PNG
       are nothing to it. */
    UT_CHECK(growImage(&bad, &b, SCENE3D_GLTF_IMAGE_BYTES_MAX + 1u));
    UT_CHECK(refusedImage(&bad, "size limit", "an image over the byte limit",
                          true) == 0);
    UT_CHECK(growImage(&bad, &b, SCENE3D_GLTF_IMAGE_BYTES_MAX));
    UT_CHECK_MSG(scene3dGltfReadImage(&read, &got, true, bad.data, bad.size, NULL,
                                      &why),
                 "an image at the byte limit: %s", why != NULL ? why : "");
    UT_CHECK(samePixels(&got, &image));
    scene3dGltfImageFree(&got);

    /* Cut short: its buffer view ending early, by a little and by much. */
    for (cut = 1; cut < 400; cut = cut * 3 + 1) {
        UT_CHECK(glbEdit(&bad, &b, editImageShort, &cut));
        UT_CHECK_MSG(refusedImage(&bad, NULL, "a PNG cut short", true) == 0,
                     "cut by %d", cut);
    }

    /* Spoiled in the middle of its compressed pixels. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytes(&bad, &pngLength);
    UT_CHECK(png != NULL && pngLength > 200);
    for (at = pngLength / 2; at < pngLength / 2 + 40; at++) png[at] ^= 0x5A;
    UT_CHECK(refusedImage(&bad, NULL, "a spoiled PNG", true) == 0);

    /* A header that claims an image far too big, by its width and then by
       its height: refused from the header, with nothing decoded. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytes(&bad, &pngLength);
    UT_CHECK(png != NULL && memcmp(png + 12, "IHDR", 4) == 0);
    ihdr = 16;
    UT_CHECK(bigEndian(png + ihdr) == 64 && bigEndian(png + ihdr + 4) == 48);
    png[ihdr] = 0x00;
    png[ihdr + 1] = 0x01;
    png[ihdr + 2] = 0x86;
    png[ihdr + 3] = 0xA0; /* 100000 */
    UT_CHECK(refusedImage(&bad, "size limit in pixels", "a huge width", true) == 0);
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytes(&bad, &pngLength);
    png[ihdr + 4] = 0x7F; /* about two thousand million */
    UT_CHECK(refusedImage(&bad, "size limit in pixels", "a huge height", true) == 0);
    /* One pixel over the side limit. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytes(&bad, &pngLength);
    png[ihdr + 2] = (uint8_t)((SCENE3D_GLTF_IMAGE_SIDE_MAX + 1) >> 8);
    png[ihdr + 3] = (uint8_t)((SCENE3D_GLTF_IMAGE_SIDE_MAX + 1) & 0xFF);
    UT_CHECK(refusedImage(&bad, "size limit in pixels", "one pixel too wide",
                          true) == 0);
    /* An image smaller than its pixels: they inflate past what its header
       gives, which a file made to inflate without end would. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytes(&bad, &pngLength);
    png[ihdr + 7] = 4; /* 48 rows to 4 */
    UT_CHECK(refusedImage(&bad, "inflate", "pixels past the header's size",
                          true) == 0);
    /* Not a picture at all. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytes(&bad, &pngLength);
    memcpy(png, "GIF89a", 6);
    UT_CHECK(refusedImage(&bad, "not a PNG or a JPEG", "a GIF", true) == 0);
done:
    scene3dGltfImageFree(&image);
    scene3dGltfImageFree(&got);
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&bad);
    scene3dMeshFree(&built);
    scene3dMeshFree(&read);
    return rc;
}

/* The team parts of a textured model are the team colour's shades, in any
 * colour it is read in, as with no texture: the image multiplies them. */
int run_scene3d_gltf_image_team(void) {
    static const uint8_t kColours[2][4] = { { 30, 140, 220, 255 },
                                            { 250, 200, 10, 255 } };
    Scene3dMesh built, other, grouped, read;
    Scene3dGltfTeam team, otherTeam;
    Scene3dGltfBuffer b;
    Scene3dGltfImage image;
    const char *why = NULL;
    uint32_t i, shaded;
    int rc = 0, c;

    scene3dMeshInit(&built);
    scene3dMeshInit(&other);
    scene3dMeshInit(&grouped);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    memset(&team, 0, sizeof(team));
    memset(&otherTeam, 0, sizeof(otherTeam));
    memset(&image, 0, sizeof(image));
    UT_CHECK(testImage(&image, 16, 16));
    UT_CHECK(texturedTank(&built, &team, kScene3dGltfTeamColour));
    UT_CHECK(team.shadeCount > 0);
    UT_CHECK(scene3dGltfWriteImage(&b, &built, &team, "tank", &image));
    for (c = 0; c < 2; c++) {
        UT_CHECK(texturedTank(&other, &otherTeam, kColours[c]));
        scene3dMeshClear(&grouped);
        UT_CHECK(scene3dGltfGroup(&grouped, &other, &otherTeam));
        UT_CHECK(scene3dGltfReadImage(&read, NULL, false, b.data, b.size,
                                      kColours[c], &why));
        UT_CHECK(meshesSame(&read, &grouped, "textured tank in a colour") == 0);
        /* The hull is the team colour itself, and textured. */
        for (i = 0, shaded = 0; i < read.vertCount; i++) {
            const Scene3dVertex *v = &read.verts[i];
            if (memcmp(v->rgba, kColours[c], 3) == 0 && v->uv[0] >= 0.0f) shaded++;
        }
        UT_CHECK_MSG(shaded > 20, "%u textured vertices in the team colour", shaded);
        scene3dGltfTeamFree(&otherTeam);
    }
done:
    scene3dGltfImageFree(&image);
    scene3dGltfTeamFree(&team);
    scene3dGltfTeamFree(&otherTeam);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&built);
    scene3dMeshFree(&other);
    scene3dMeshFree(&grouped);
    scene3dMeshFree(&read);
    return rc;
}

/* A made-up band of track round a loop on each side, its coordinates moving
 * a known amount per square round it: the left 0.75 in v, the right 0.4 in
 * u and -0.1 in v, across a band whose other coordinate changes from edge to
 * edge. A few triangles where the loop joins itself carry the end's place
 * with the start's coordinates; they do not change the answer. */
int run_scene3d_gltf_track_advance(void) {
    Scene3dMesh m;
    float advance[2][2];
    int rc = 0, side, i;
    const int steps = 24;

    scene3dMeshInit(&m);
    for (side = 0; side < 2; side++) {
        float x0 = side == 0 ? -0.31f : 0.17f, x1 = x0 + 0.14f;
        for (i = 0; i < steps; i++) {
            /* A loop of 1.8 squares: round a circle of that length. */
            float a0 = (float)i / (float)steps, a1 = (float)(i + 1) / (float)steps;
            float r = 1.8f / 6.2831853f;
            float p0[3], p1[3], p2[3], p3[3];
            static const uint8_t white[4] = { 255, 255, 255, 255 };
            uint32_t first = m.vertCount;
            int k;
            p0[0] = x0; p0[1] = 0.2f + r * sinf(a0 * 6.2831853f); p0[2] = r * cosf(a0 * 6.2831853f);
            p1[0] = x0; p1[1] = 0.2f + r * sinf(a1 * 6.2831853f); p1[2] = r * cosf(a1 * 6.2831853f);
            memcpy(p2, p1, sizeof(p2));
            memcpy(p3, p0, sizeof(p3));
            p2[0] = p3[0] = x1;
            UT_CHECK(scene3dMeshAddQuad(&m, p0, p1, p2, p3, NULL, white));
            for (k = 0; k < 4; k++) {
                Scene3dVertex *v = &m.verts[first + (uint32_t)k];
                float c = (k == 1 || k == 2 ? a1 : a0) * 1.8f;
                float across = (v->pos[0] - x0) / 0.14f;
                v->tag[0] = SCENE3D_MATERIAL_TRACK;
                v->tag[1] = c;
                if (side == 0) {
                    v->uv[0] = 0.85f + 0.1f * across;
                    v->uv[1] = 0.75f * c;
                } else {
                    v->uv[0] = 0.4f * c;
                    v->uv[1] = 2.0f - 0.1f * c + 0.3f * across;
                }
                /* The last quad's end: the place is the loop's end, the
                   coordinates the start's. */
                if (i == steps - 1 && (k == 1 || k == 2)) {
                    if (side == 0) v->uv[1] = 0.0f; else v->uv[0] = 0.0f;
                }
            }
        }
    }
    UT_CHECK(scene3dGltfTrackAdvance(&m, advance) == 3);
    UT_CHECK_MSG(fabsf(advance[0][0]) < 1e-4f && fabsf(advance[0][1] - 0.75f) < 1e-4f,
                 "left %g %g", (double)advance[0][0], (double)advance[0][1]);
    UT_CHECK_MSG(fabsf(advance[1][0] - 0.4f) < 1e-4f &&
                     fabsf(advance[1][1] + 0.1f) < 1e-4f,
                 "right %g %g", (double)advance[1][0], (double)advance[1][1]);
    /* With no texture coordinates there is nothing to find. */
    for (i = 0; i < (int)m.vertCount; i++) {
        m.verts[i].uv[0] = m.verts[i].uv[1] = SCENE3D_UV_NONE;
    }
    UT_CHECK(scene3dGltfTrackAdvance(&m, advance) == 0);
    UT_CHECK(advance[0][0] == 0.0f && advance[0][1] == 0.0f &&
             advance[1][0] == 0.0f && advance[1][1] == 0.0f);
done:
    scene3dMeshFree(&m);
    return rc;
}

/* ---- the shell and the explosion ---- */

/* in made `scale` times as big from the low corner of its box, so that it
 * grows away from that corner and the far side moves by scale - 1 of the
 * box's size. */
static void growFromCorner(Scene3dMesh *out, const Scene3dMesh *in,
                           float scale) {
    float lo[3], hi[3];
    uint32_t i;
    int k;
    scene3dMeshClear(out);
    if (!scene3dMeshBounds(in, lo, hi) ||
        !scene3dMeshReserve(out, in->vertCount, in->indexCount)) {
        return;
    }
    for (i = 0; i < in->vertCount; i++) {
        Scene3dVertex v = in->verts[i];
        for (k = 0; k < 3; k++) v.pos[k] = lo[k] + (v.pos[k] - lo[k]) * scale;
        out->verts[out->vertCount++] = v;
    }
    memcpy(out->indices, in->indices, in->indexCount * sizeof(uint32_t));
    out->indexCount = in->indexCount;
}

/* A square half a side `half` across, in x and y at the origin. */
static bool flatSquare(Scene3dMesh *m, float half, bool facing) {
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    float a[3] = { -half, -half, 0.0f }, b[3] = { half, -half, 0.0f };
    float c[3] = { half, half, 0.0f }, d[3] = { -half, half, 0.0f };
    uint32_t i;
    scene3dMeshClear(m);
    if (!scene3dMeshAddQuad(m, a, b, c, d, NULL, white)) return false;
    for (i = 0; facing && i < m->vertCount; i++) {
        m->verts[i].tag[0] = SCENE3D_MATERIAL_FACING;
        m->verts[i].tag[1] = 0.0f;
    }
    return true;
}

/* The shell and every stage of the explosion stand in for their built-in
 * grown 1.4 times from a corner of its box and not 1.7 times (the box grown
 * by SCENE3D_GLTF_SIZE_EFFECT_GROW, a half, each way) or shrunk to a fifth
 * (under SCENE3D_GLTF_SIZE_EFFECT_LEAST, a quarter), where the tank, under
 * the usual rule, does not stand in at 1.4 times. Each stage is checked
 * against its own built-in: stage 5's model is too big for stage 0. A shape
 * that faces the eye is measured as it turns round the up axis, so a flat
 * burst facing the eye has depth, and the same square not facing it has
 * none. */
int run_scene3d_gltf_size_effects(void) {
    Scene3dMesh built, grown;
    const char *why = NULL;
    int rc = 0, stage;

    scene3dMeshInit(&built);
    scene3dMeshInit(&grown);
    for (stage = -1; stage < SCENE3D_EXPLOSION_STAGES; stage++) {
        int what = stage < 0 ? SCENE3D_MODEL_SHELL : SCENE3D_MODEL_EXPLOSION;
        int param = stage < 0 ? 0 : stage;
        scene3dMeshClear(&built);
        UT_CHECK(scene3dGltfModelBuild(&built, what, param, NULL));
        growFromCorner(&grown, &built, 1.4f);
        UT_CHECK_MSG(scene3dGltfSizeCheck(&grown, what, param, &why),
                     "stage %d at 1.4: %s", stage, why != NULL ? why : "");
        growFromCorner(&grown, &built, 1.7f);
        UT_CHECK_MSG(!scene3dGltfSizeCheck(&grown, what, param, &why),
                     "stage %d passes at 1.7", stage);
        UT_CHECK(why != NULL && strstr(why, "allows") != NULL);
        growFromCorner(&grown, &built, 0.2f);
        UT_CHECK_MSG(!scene3dGltfSizeCheck(&grown, what, param, &why),
                     "stage %d passes at 0.2", stage);
        UT_CHECK(why != NULL && strstr(why, "quarter") != NULL);
    }
    scene3dMeshClear(&built);
    UT_CHECK(scene3dGltfModelBuild(&built, SCENE3D_MODEL_TANK, 0, NULL));
    growFromCorner(&grown, &built, 1.4f);
    UT_CHECK(!scene3dGltfSizeCheck(&grown, SCENE3D_MODEL_TANK, 0, &why));

    scene3dMeshClear(&built);
    UT_CHECK(scene3dGltfModelBuild(&built, SCENE3D_MODEL_EXPLOSION, 5, NULL));
    UT_CHECK(scene3dGltfSizeCheck(&built, SCENE3D_MODEL_EXPLOSION, 5, &why));
    UT_CHECK(!scene3dGltfSizeCheck(&built, SCENE3D_MODEL_EXPLOSION, 0, &why));

    UT_CHECK(flatSquare(&grown, 0.3f, true));
    UT_CHECK_MSG(scene3dGltfSizeCheck(&grown, SCENE3D_MODEL_EXPLOSION, 0, &why),
                 "%s", why != NULL ? why : "");
    UT_CHECK(flatSquare(&grown, 0.3f, false));
    UT_CHECK(!scene3dGltfSizeCheck(&grown, SCENE3D_MODEL_EXPLOSION, 0, &why));
    UT_CHECK(why != NULL && strstr(why, "long") != NULL);
done:
    scene3dMeshFree(&built);
    scene3dMeshFree(&grown);
    return rc;
}

/* ---- what a textured part's image alpha does ---- */

/* Appends a textured quad at x, its corners the image's, every vertex with
 * this tag, normal length and alpha. */
static bool alphaQuad(Scene3dMesh *m, float x, float tag0, float tag1,
                      float material, uint8_t alpha, bool textured) {
    float a[3], b[3], c[3], d[3];
    uint8_t rgba[4] = { 255, 255, 255, 255 };
    uint32_t first = m->vertCount, i;
    rgba[3] = alpha;
    a[0] = x;        a[1] = 0.0f; a[2] = 0.2f;
    b[0] = x + 0.2f; b[1] = 0.0f; b[2] = 0.2f;
    c[0] = x + 0.2f; c[1] = 0.0f; c[2] = 0.0f;
    d[0] = x;        d[1] = 0.0f; d[2] = 0.0f;
    if (!scene3dMeshAddQuad(m, a, b, c, d, NULL, rgba)) return false;
    for (i = first; i < m->vertCount; i++) {
        Scene3dVertex *v = &m->verts[i];
        v->tag[0] = tag0;
        v->tag[1] = tag1;
        v->normal[0] = 0.0f;
        v->normal[1] = material;
        v->normal[2] = 0.0f;
        v->uv[0] = textured ? (float)(i - first) * 0.25f : SCENE3D_UV_NONE;
        v->uv[1] = textured ? 0.5f : SCENE3D_UV_NONE;
    }
    return true;
}

/* The first vertex of the mesh at x, or NULL. */
static const Scene3dVertex *vertexAt(const Scene3dMesh *m, float x) {
    uint32_t i;
    for (i = 0; i < m->vertCount; i++) {
        if (fabsf(m->verts[i].pos[0] - x) < 1e-4f &&
            fabsf(m->verts[i].pos[2] - 0.2f) < 1e-4f) {
            return &m->verts[i];
        }
    }
    return NULL;
}

/* The material primitive `prim` names. */
static cJSON *materialOfPrim(cJSON *root, int prim) {
    cJSON *p = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(
                                      arrayItem(root, "meshes", 0), "primitives"),
                                  prim);
    return arrayItem(root, "materials",
                     intOf(p, "material", -1));
}

static const char *stringOf(const cJSON *obj, const char *key) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(item) ? item->valuestring : "";
}

typedef struct AlphaEdit {
    int         prim;
    const char *mode;   /* NULL to take alphaMode out */
    double      cutoff; /* below -100 to take alphaCutoff out */
    const char *text;   /* or alphaCutoff as this string */
} AlphaEdit;

static void editAlpha(cJSON *root, void *ctx) {
    const AlphaEdit *e = (const AlphaEdit *)ctx;
    cJSON *mat = materialOfPrim(root, e->prim);
    cJSON_DeleteItemFromObjectCaseSensitive(mat, "alphaMode");
    cJSON_DeleteItemFromObjectCaseSensitive(mat, "alphaCutoff");
    if (e->mode != NULL) cJSON_AddStringToObject(mat, "alphaMode", e->mode);
    if (e->text != NULL) {
        cJSON_AddStringToObject(mat, "alphaCutoff", e->text);
    } else if (e->cutoff > -100.0) {
        cJSON_AddNumberToObject(mat, "alphaCutoff", e->cutoff);
    }
}

/* Parts that blend their image's alpha, cut by it at 0.3, draw it as
 * nothing more, a facing part that glows and blends, an untextured
 * see-through part, and a textured glowing part whose vertices are half
 * see-through:
 * written with alphaMode BLEND, MASK and alphaCutoff 0.3, none, BLEND (named
 * facing_glow), BLEND and BLEND, and read back as they were. Read with no
 * image, a part says nothing of its image's alpha but a facing part still
 * glows. A MASK part with no alphaCutoff cuts at 0.5, and its vertices'
 * alpha counts in the cut, as glTF has it, the part made solid; OPAQUE says
 * nothing. An alphaMode glTF does not have, and an alphaCutoff below 0 or
 * that is not a number, are refused. */
int run_scene3d_gltf_alpha_modes(void) {
    const float cut = SCENE3D_IMAGE_ALPHA_CUT + 0.3f;
    Scene3dMesh m, read;
    Scene3dGltfBuffer b, edited;
    Scene3dGltfImage image, got;
    const Scene3dVertex *v;
    const char *why = NULL;
    cJSON *root = NULL;
    const uint8_t *bin;
    uint32_t binLength;
    AlphaEdit edit;
    int rc = 0;

    scene3dMeshInit(&m);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&edited);
    memset(&image, 0, sizeof(image));
    memset(&got, 0, sizeof(got));
    UT_CHECK(testImage(&image, 8, 8));
    UT_CHECK(alphaQuad(&m, 0.0f, SCENE3D_TAG_NONE, SCENE3D_IMAGE_ALPHA_BLEND,
                       SCENE3D_MATERIAL_PLAIN, 255, true));
    UT_CHECK(alphaQuad(&m, 1.0f, SCENE3D_TAG_NONE, cut, SCENE3D_MATERIAL_GLOW,
                       255, true));
    UT_CHECK(alphaQuad(&m, 2.0f, SCENE3D_TAG_NONE, 0.0f, SCENE3D_MATERIAL_PLAIN,
                       255, true));
    UT_CHECK(alphaQuad(&m, 3.0f, SCENE3D_MATERIAL_FACING,
                       SCENE3D_IMAGE_ALPHA_BLEND + SCENE3D_FACING_GLOW, 1.0f,
                       255, true));
    UT_CHECK(alphaQuad(&m, 4.0f, SCENE3D_TAG_NONE, 0.0f, SCENE3D_MATERIAL_PLAIN,
                       100, false));
    UT_CHECK(alphaQuad(&m, 5.0f, SCENE3D_TAG_NONE, 0.0f, SCENE3D_MATERIAL_GLOW,
                       128, true));
    UT_CHECK(scene3dGltfWriteImage(&b, &m, NULL, "alpha", &image));

    /* What the file says. */
    root = glbJson(&b, &bin, &binLength);
    UT_CHECK(root != NULL);
    UT_CHECK(strcmp(stringOf(materialOfPrim(root, 0), "alphaMode"), "BLEND") == 0);
    UT_CHECK(strcmp(stringOf(materialOfPrim(root, 1), "alphaMode"), "MASK") == 0);
    UT_CHECK(fabs(cJSON_GetObjectItemCaseSensitive(materialOfPrim(root, 1),
                                                   "alphaCutoff")
                      ->valuedouble -
                  0.3) < 1e-6);
    UT_CHECK(cJSON_GetObjectItemCaseSensitive(materialOfPrim(root, 2),
                                              "alphaMode") == NULL);
    UT_CHECK(strcmp(stringOf(materialOfPrim(root, 3), "name"), "facing_glow") == 0);
    UT_CHECK(strcmp(stringOf(materialOfPrim(root, 3), "alphaMode"), "BLEND") == 0);
    UT_CHECK(strcmp(stringOf(materialOfPrim(root, 4), "alphaMode"), "BLEND") == 0);
    UT_CHECK(strcmp(stringOf(materialOfPrim(root, 5), "alphaMode"), "BLEND") == 0);
    cJSON_Delete(root);
    root = NULL;

    /* Read back with the image. */
    UT_CHECK_MSG(scene3dGltfReadImage(&read, &got, false, b.data, b.size, NULL,
                                      &why),
                 "%s", why != NULL ? why : "");
    v = vertexAt(&read, 0.0f);
    UT_CHECK(v != NULL && v->tag[1] == SCENE3D_IMAGE_ALPHA_BLEND &&
             scene3dVertexSeeThrough(v) &&
             scene3dVertexImageAlpha(v) == SCENE3D_IMAGE_ALPHA_BLEND);
    v = vertexAt(&read, 1.0f);
    UT_CHECK(v != NULL && fabsf(v->tag[1] - cut) < 1e-6f && v->rgba[3] == 255 &&
             !scene3dVertexSeeThrough(v));
    v = vertexAt(&read, 2.0f);
    UT_CHECK(v != NULL && v->tag[1] == 0.0f && !scene3dVertexSeeThrough(v) &&
             scene3dVertexHasImageAlpha(v));
    v = vertexAt(&read, 3.0f);
    UT_CHECK(v != NULL && v->tag[0] == SCENE3D_MATERIAL_FACING &&
             v->tag[1] == SCENE3D_IMAGE_ALPHA_BLEND + SCENE3D_FACING_GLOW &&
             scene3dVertexImageAlpha(v) == SCENE3D_IMAGE_ALPHA_BLEND &&
             scene3dVertexSeeThrough(v));
    v = vertexAt(&read, 4.0f);
    UT_CHECK(v != NULL && v->tag[1] == 0.0f && v->rgba[3] == 100 &&
             !scene3dVertexHasImageAlpha(v) && scene3dVertexSeeThrough(v));
    v = vertexAt(&read, 5.0f);
    UT_CHECK(v != NULL && v->tag[1] == SCENE3D_IMAGE_ALPHA_BLEND &&
             v->rgba[3] == 128);

    /* Read with no image: nothing said of it, but the facing part glows. */
    UT_CHECK(scene3dGltfRead(&read, b.data, b.size, NULL, &why));
    v = vertexAt(&read, 0.0f);
    UT_CHECK(v != NULL && v->tag[1] == 0.0f);
    v = vertexAt(&read, 1.0f);
    UT_CHECK(v != NULL && v->tag[1] == 0.0f);
    v = vertexAt(&read, 3.0f);
    UT_CHECK(v != NULL && v->tag[1] == SCENE3D_FACING_GLOW);

    /* MASK with no cutoff on the half see-through part: 0.5 over its alpha,
       and made solid. */
    edit.prim = 5;
    edit.mode = "MASK";
    edit.cutoff = -1000.0;
    edit.text = NULL;
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK_MSG(scene3dGltfReadImage(&read, NULL, false, edited.data,
                                      edited.size, NULL, &why),
                 "%s", why != NULL ? why : "");
    v = vertexAt(&read, 5.0f);
    UT_CHECK(v != NULL && v->rgba[3] == 255 &&
             fabsf(v->tag[1] - (SCENE3D_IMAGE_ALPHA_CUT +
                                0.5f * 255.0f / 128.0f)) < 1e-6f);
    /* OPAQUE, said, and none, say nothing. */
    edit.prim = 0;
    edit.mode = "OPAQUE";
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK(scene3dGltfReadImage(&read, NULL, false, edited.data, edited.size,
                                  NULL, &why));
    v = vertexAt(&read, 0.0f);
    UT_CHECK(v != NULL && v->tag[1] == 0.0f && !scene3dVertexSeeThrough(v));
    edit.mode = NULL;
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK(scene3dGltfReadImage(&read, NULL, false, edited.data, edited.size,
                                  NULL, &why));
    v = vertexAt(&read, 0.0f);
    UT_CHECK(v != NULL && v->tag[1] == 0.0f);
    /* A cutoff so high nothing is drawn is kept at the most. */
    edit.mode = "MASK";
    edit.cutoff = 50.0;
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK(scene3dGltfReadImage(&read, NULL, false, edited.data, edited.size,
                                  NULL, &why));
    v = vertexAt(&read, 0.0f);
    UT_CHECK(v != NULL && v->tag[1] == SCENE3D_IMAGE_ALPHA_CUT +
                                           SCENE3D_IMAGE_ALPHA_CUT_MOST);

    /* Refused. */
    edit.mode = "SOMETIMES";
    edit.cutoff = -1000.0;
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK(!scene3dGltfReadImage(&read, NULL, false, edited.data, edited.size,
                                   NULL, &why));
    UT_CHECK(why != NULL && strstr(why, "alphaMode") != NULL);
    UT_CHECK(!scene3dGltfRead(&read, edited.data, edited.size, NULL, &why));
    edit.mode = "MASK";
    edit.cutoff = -0.25;
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK(!scene3dGltfReadImage(&read, NULL, false, edited.data, edited.size,
                                   NULL, &why));
    UT_CHECK(why != NULL && strstr(why, "alphaCutoff") != NULL);
    edit.text = "half";
    UT_CHECK(glbEdit(&edited, &b, editAlpha, &edit));
    UT_CHECK(!scene3dGltfReadImage(&read, NULL, false, edited.data, edited.size,
                                   NULL, &why));
    UT_CHECK(why != NULL && strstr(why, "alphaCutoff") != NULL);
done:
    cJSON_Delete(root);
    scene3dGltfImageFree(&image);
    scene3dGltfImageFree(&got);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&edited);
    scene3dMeshFree(&m);
    scene3dMeshFree(&read);
    return rc;
}

/* ---- a model's normal map and finish map ---- */

/* testImage's pixels with every alpha 255, as a map is read back. */
static bool solidImage(Scene3dGltfImage *image, int w, int h, int shift) {
    size_t i, n = (size_t)w * (size_t)h;
    if (!testImage(image, w, h)) return false;
    for (i = 0; i < n; i++) {
        image->rgba[i * 4u + 0u] = (uint8_t)(image->rgba[i * 4u + 0u] + shift);
        image->rgba[i * 4u + 1u] = (uint8_t)(image->rgba[i * 4u + 1u] ^ shift);
        image->rgba[i * 4u + 3u] = 255;
    }
    return true;
}

/* The textured tank written with an image and both maps of w by h. */
static bool mapsTank(Scene3dGltfBuffer *b, Scene3dMesh *built,
                     Scene3dGltfTeam *team, Scene3dGltfImage *image,
                     Scene3dGltfMaps *maps, int w, int h) {
    memset(maps, 0, sizeof(*maps));
    maps->normalScale = 1.0f;
    return testImage(image, w, h) && solidImage(&maps->normal, w, h, 40) &&
           solidImage(&maps->finish, w, h, 90) &&
           texturedTank(built, team, kScene3dGltfTeamColour) &&
           scene3dGltfWriteMaps(b, built, team, "tank", image, maps);
}

/* Every material's normalTexture, or NULL where it has none. */
static cJSON *normalInfo(cJSON *root, int material) {
    return cJSON_GetObjectItemCaseSensitive(arrayItem(root, "materials", material),
                                            "normalTexture");
}

static cJSON *pbrOf(cJSON *root, int material) {
    return cJSON_GetObjectItemCaseSensitive(arrayItem(root, "materials", material),
                                            "pbrMetallicRoughness");
}

static int materialCount(cJSON *root) {
    return cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "materials"));
}

static void editFactors(cJSON *root, void *ctx) {
    int i;
    (void)ctx;
    for (i = 0; i < materialCount(root); i++) {
        setNumber(pbrOf(root, i), "metallicFactor", 0.5);
        setNumber(pbrOf(root, i), "roughnessFactor", 0.25);
    }
}

static void editScale(cJSON *root, void *ctx) {
    int i;
    (void)ctx;
    for (i = 0; i < materialCount(root); i++) {
        cJSON_DeleteItemFromObjectCaseSensitive(normalInfo(root, i), "scale");
        cJSON_AddNumberToObject(normalInfo(root, i), "scale", 2.0);
    }
}

/* Every material without its baseColorTexture: no part is textured. */
static void editNoBase(cJSON *root, void *ctx) {
    int i;
    (void)ctx;
    for (i = 0; i < materialCount(root); i++) {
        cJSON_DeleteItemFromObjectCaseSensitive(pbrOf(root, i), "baseColorTexture");
    }
}

static void editNormalIndex(cJSON *root, void *ctx) {
    (void)ctx;
    setNumber(normalInfo(root, 0), "index", 99);
}

/* A texture whose image is not there, named by the first normal map. */
static void editNormalNoImage(cJSON *root, void *ctx) {
    cJSON *tex = cJSON_CreateObject();
    cJSON *textures = cJSON_GetObjectItemCaseSensitive(root, "textures");
    (void)ctx;
    cJSON_AddNumberToObject(tex, "source", 50);
    cJSON_AddItemToArray(textures, tex);
    setNumber(normalInfo(root, 0), "index", cJSON_GetArraySize(textures) - 1);
}

static void editNoBaseWrongIndex(cJSON *root, void *ctx) {
    editNoBase(root, ctx);
    editNormalIndex(root, ctx);
}

static void editNormalTexCoord(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddNumberToObject(normalInfo(root, 0), "texCoord", 1);
}

static void editNormalUri(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddStringToObject(arrayItem(root, "images", 1), "uri", "bumps.png");
}

static void editScaleText(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddStringToObject(normalInfo(root, 0), "scale", "deep");
}

static void editScalesDiffer(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_AddNumberToObject(normalInfo(root, 1), "scale", 3.0);
}

static void editFactorText(cJSON *root, void *ctx) {
    (void)ctx;
    cJSON_ReplaceItemInObjectCaseSensitive(pbrOf(root, 0), "metallicFactor",
                                           cJSON_CreateString("shiny"));
}

static void editFactorsDiffer(cJSON *root, void *ctx) {
    (void)ctx;
    setNumber(pbrOf(root, 1), "roughnessFactor", 0.5);
}

/* A second normal map, the same bytes in a buffer view of their own, named
 * by the second material. */
static void editTwoNormalMaps(cJSON *root, void *ctx) {
    cJSON *views = cJSON_GetObjectItemCaseSensitive(root, "bufferViews");
    cJSON *img = arrayItem(root, "images", 1), *img2, *tex;
    int viewIndex = (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble;
    (void)ctx;
    cJSON_AddItemToArray(views, cJSON_Duplicate(cJSON_GetArrayItem(views, viewIndex), true));
    img2 = cJSON_Duplicate(img, true);
    cJSON_ReplaceItemInObjectCaseSensitive(
        img2, "bufferView", cJSON_CreateNumber(cJSON_GetArraySize(views) - 1));
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(root, "images"), img2);
    tex = cJSON_CreateObject();
    cJSON_AddNumberToObject(tex, "sampler", 0);
    cJSON_AddNumberToObject(
        tex, "source",
        cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "images")) - 1);
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(root, "textures"), tex);
    setNumber(normalInfo(root, 1), "index",
              cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "textures")) - 1);
}

static void editNormalTransform(cJSON *root, void *ctx) {
    cJSON *ext = cJSON_CreateObject(), *xf = cJSON_CreateObject();
    double scale[2] = { 2.0, 2.0 };
    (void)ctx;
    cJSON_AddItemToObject(xf, "scale", cJSON_CreateDoubleArray(scale, 2));
    cJSON_AddItemToObject(ext, "KHR_texture_transform", xf);
    cJSON_AddItemToObject(normalInfo(root, 0), "extensions", ext);
}

/* Where image `index`'s bytes start in the file. */
static uint8_t *imageBytesOf(Scene3dGltfBuffer *b, int index, uint32_t *length) {
    const uint8_t *bin;
    uint32_t binLength, offset;
    cJSON *root = glbJson(b, &bin, &binLength), *img, *view;
    uint8_t *at;
    if (root == NULL) return NULL;
    img = arrayItem(root, "images", index);
    view = arrayItem(root, "bufferViews",
                     (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble);
    offset = (uint32_t)cJSON_GetObjectItemCaseSensitive(view, "byteOffset")->valuedouble;
    *length = (uint32_t)cJSON_GetObjectItemCaseSensitive(view, "byteLength")->valuedouble;
    at = (uint8_t *)bin + offset;
    cJSON_Delete(root);
    return at;
}

/* The file with image `index`, the last thing in the BIN, grown to `length`
 * bytes by zeroes after its PNG. */
static bool growImageOf(Scene3dGltfBuffer *out, const Scene3dGltfBuffer *in,
                        int index, uint32_t length) {
    const uint8_t *bin;
    uint32_t binLength, offset;
    cJSON *root = glbJson(in, &bin, &binLength), *img, *view;
    uint8_t *grown;
    char *text;
    bool ok;
    if (root == NULL) return false;
    img = arrayItem(root, "images", index);
    view = arrayItem(root, "bufferViews",
                     (int)cJSON_GetObjectItemCaseSensitive(img, "bufferView")->valuedouble);
    offset = (uint32_t)cJSON_GetObjectItemCaseSensitive(view, "byteOffset")->valuedouble;
    grown = (uint8_t *)calloc((size_t)offset + length, 1);
    ok = grown != NULL;
    if (ok) {
        memcpy(grown, bin, binLength < offset + length ? binLength : offset + length);
        cJSON_ReplaceItemInObjectCaseSensitive(view, "byteLength",
                                               cJSON_CreateNumber(length));
        cJSON_ReplaceItemInObjectCaseSensitive(
            arrayItem(root, "buffers", 0), "byteLength",
            cJSON_CreateNumber((double)(((size_t)offset + length + 3u) & ~(size_t)3u)));
        text = cJSON_PrintUnformatted(root);
        ok = text != NULL && glbMake(out, text, strlen(text), grown, (size_t)offset + length);
        cJSON_free(text);
    }
    free(grown);
    cJSON_Delete(root);
    return ok;
}

/* Refused by scene3dGltfReadMaps with pixels, with a reason that says
 * `says` and nothing left, and by scene3dGltfReadImage alike; read by
 * scene3dGltfRead, which leaves textures alone. */
static int refusedMaps(const Scene3dGltfBuffer *b, const char *says,
                       const char *what) {
    Scene3dMesh m;
    Scene3dGltfImage got;
    Scene3dGltfMaps maps;
    const char *why = NULL;
    int rc = 0;
    scene3dMeshInit(&m);
    memset(&got, 0, sizeof(got));
    memset(&maps, 0, sizeof(maps));
    junk(&m);
    UT_CHECK_MSG(!scene3dGltfReadMaps(&m, &got, &maps, true, b->data, b->size,
                                      NULL, &why),
                 "%s is read", what);
    UT_CHECK_MSG(why != NULL && (says == NULL || strstr(why, says) != NULL),
                 "%s: \"%s\", want \"%s\"", what, why != NULL ? why : "",
                 says != NULL ? says : "");
    UT_CHECK_MSG(m.vertCount == 0 && got.rgba == NULL && maps.normal.rgba == NULL &&
                     maps.finish.rgba == NULL && maps.normal.width == 0,
                 "%s: something is left", what);
    UT_CHECK(refusedImage(b, NULL, what, true) == 0);
done:
    scene3dGltfImageFree(&got);
    scene3dGltfMapsFree(&maps);
    scene3dMeshFree(&m);
    return rc;
}

/* A file written with an image and both maps reads back with the same mesh,
 * the same image and the same maps, every alpha 255, at scale 1; the finish
 * map with the materials' factors put in; the normal map with the scale its
 * materials name. scene3dGltfReadImage reads the same file as it would
 * without the maps; written with no maps it is scene3dGltfWriteImage's file
 * byte for byte; maps with no image or not of its size are not written. */
int run_scene3d_gltf_maps_round_trip(void) {
    Scene3dMesh built, grouped, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b, plain, edited;
    Scene3dGltfImage image, got;
    Scene3dGltfMaps maps, gotMaps, odd;
    const char *why = NULL;
    size_t i, n = 64u * 48u;
    int rc = 0;

    scene3dMeshInit(&built);
    scene3dMeshInit(&grouped);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&plain);
    scene3dGltfBufferInit(&edited);
    memset(&team, 0, sizeof(team));
    memset(&image, 0, sizeof(image));
    memset(&got, 0, sizeof(got));
    memset(&maps, 0, sizeof(maps));
    memset(&gotMaps, 0, sizeof(gotMaps));
    memset(&odd, 0, sizeof(odd));
    UT_CHECK(mapsTank(&b, &built, &team, &image, &maps, 64, 48));
    UT_CHECK(scene3dGltfGroup(&grouped, &built, &team));

    junk(&read);
    UT_CHECK_MSG(scene3dGltfReadMaps(&read, &got, &gotMaps, true, b.data, b.size,
                                     kScene3dGltfTeamColour, &why),
                 "%s", why != NULL ? why : "");
    UT_CHECK(meshesSame(&read, &grouped, "tank with maps") == 0);
    UT_CHECK(samePixels(&got, &image));
    UT_CHECK(samePixels(&gotMaps.normal, &maps.normal));
    UT_CHECK(samePixels(&gotMaps.finish, &maps.finish));
    UT_CHECK(gotMaps.normalScale == 1.0f);
    scene3dGltfImageFree(&got);
    scene3dGltfMapsFree(&gotMaps);

    /* Read with no pixels: the sizes alone. */
    UT_CHECK(scene3dGltfReadMaps(&read, &got, &gotMaps, false, b.data, b.size,
                                 NULL, &why));
    UT_CHECK(got.rgba == NULL && gotMaps.normal.rgba == NULL &&
             gotMaps.finish.rgba == NULL && gotMaps.normal.width == 64 &&
             gotMaps.normal.height == 48 && gotMaps.finish.width == 64);
    /* Read for the image alone, the maps are nothing to it. */
    UT_CHECK(scene3dGltfReadImage(&read, &got, true, b.data, b.size,
                                  kScene3dGltfTeamColour, &why));
    UT_CHECK(meshesSame(&read, &grouped, "tank with maps, image alone") == 0);
    UT_CHECK(samePixels(&got, &image));
    scene3dGltfImageFree(&got);
    UT_CHECK(scene3dGltfRead(&read, b.data, b.size, kScene3dGltfTeamColour, &why));
    UT_CHECK(meshesSame(&read, &grouped, "tank with maps, plain read") == 0);

    /* The factors go into the finish map's green and blue. */
    UT_CHECK(glbEdit(&edited, &b, editFactors, NULL));
    UT_CHECK_MSG(scene3dGltfReadMaps(&read, &got, &gotMaps, true, edited.data,
                                     edited.size, NULL, &why),
                 "%s", why != NULL ? why : "");
    for (i = 0; i < n; i++) {
        const uint8_t *was = &maps.finish.rgba[i * 4u], *is = &gotMaps.finish.rgba[i * 4u];
        UT_CHECK(is[0] == was[0] && is[3] == 255);
        UT_CHECK(is[1] == (uint8_t)((float)was[1] * 0.25f + 0.5f));
        UT_CHECK(is[2] == (uint8_t)((float)was[2] * 0.5f + 0.5f));
    }
    UT_CHECK(samePixels(&gotMaps.normal, &maps.normal));
    scene3dGltfImageFree(&got);
    scene3dGltfMapsFree(&gotMaps);

    /* The scale every material names. */
    UT_CHECK(glbEdit(&edited, &b, editScale, NULL));
    UT_CHECK(scene3dGltfReadMaps(&read, NULL, &gotMaps, false, edited.data,
                                 edited.size, NULL, &why));
    UT_CHECK(gotMaps.normalScale == 2.0f);
    scene3dGltfMapsFree(&gotMaps);
    /* Written at a scale, read at it. */
    maps.normalScale = 0.5f;
    UT_CHECK(scene3dGltfWriteMaps(&edited, &built, &team, "tank", &image, &maps));
    UT_CHECK(scene3dGltfReadMaps(&read, NULL, &gotMaps, false, edited.data,
                                 edited.size, NULL, &why));
    UT_CHECK(gotMaps.normalScale == 0.5f);
    scene3dGltfMapsFree(&gotMaps);
    maps.normalScale = 1.0f;

    /* A normal map with no base colour: no part is textured, so there is no
       image, no maps and no coordinates, and the file still reads. */
    UT_CHECK(glbEdit(&edited, &b, editNoBase, NULL));
    UT_CHECK_MSG(scene3dGltfReadMaps(&read, &got, &gotMaps, true, edited.data,
                                     edited.size, NULL, &why),
                 "%s", why != NULL ? why : "");
    UT_CHECK(got.rgba == NULL && got.width == 0);
    UT_CHECK(gotMaps.normal.rgba == NULL && gotMaps.normal.width == 0 &&
             gotMaps.finish.rgba == NULL && gotMaps.finish.width == 0);
    UT_CHECK(read.vertCount > 0 && read.verts[0].uv[0] == SCENE3D_UV_NONE);
    scene3dGltfMapsFree(&gotMaps);
    /* ... but a map it names is checked all the same. */
    UT_CHECK(glbEdit(&edited, &b, editNoBaseWrongIndex, NULL));
    UT_CHECK(refusedMaps(&edited, "texture is not there",
                         "a wrong index with no base colour") == 0);

    /* No maps: scene3dGltfWriteImage's file exactly. */
    UT_CHECK(scene3dGltfWriteMaps(&edited, &built, &team, "tank", &image, NULL));
    UT_CHECK(scene3dGltfWriteImage(&plain, &built, &team, "tank", &image));
    UT_CHECK(edited.size == plain.size && memcmp(edited.data, plain.data, plain.size) == 0);
    UT_CHECK(scene3dGltfWriteMaps(&edited, &built, &team, "tank", &image, &odd));
    UT_CHECK(edited.size == plain.size && memcmp(edited.data, plain.data, plain.size) == 0);
    /* Maps with no image, or of another size, are not written. */
    UT_CHECK(!scene3dGltfWriteMaps(&edited, &built, &team, "tank", NULL, &maps));
    UT_CHECK(solidImage(&odd.normal, 32, 48, 1));
    UT_CHECK(!scene3dGltfWriteMaps(&edited, &built, &team, "tank", &image, &odd));
done:
    scene3dGltfImageFree(&image);
    scene3dGltfImageFree(&got);
    scene3dGltfMapsFree(&maps);
    scene3dGltfMapsFree(&gotMaps);
    scene3dGltfMapsFree(&odd);
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&plain);
    scene3dGltfBufferFree(&edited);
    scene3dMeshFree(&built);
    scene3dMeshFree(&grouped);
    scene3dMeshFree(&read);
    return rc;
}

/* Files with maps the reader refuses, by scene3dGltfReadMaps and
 * scene3dGltfReadImage alike, each still read as a plain model: a normal map
 * by a wrong index, a texture with no image, another set of coordinates, an
 * image with a uri, a scale or factor that is not a number, two scales or
 * two sets of factors for one map, two different normal maps, a map laid by
 * another transform than the image, a map over the byte or pixel limits,
 * and one not of the image's size. */
int run_scene3d_gltf_maps_refuse(void) {
    Scene3dMesh built, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b, bad;
    Scene3dGltfImage image, got;
    Scene3dGltfMaps maps;
    const char *why = NULL;
    uint8_t *png;
    uint32_t pngLength;
    int rc = 0;

    scene3dMeshInit(&built);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    scene3dGltfBufferInit(&bad);
    memset(&team, 0, sizeof(team));
    memset(&image, 0, sizeof(image));
    memset(&got, 0, sizeof(got));
    memset(&maps, 0, sizeof(maps));
    UT_CHECK(mapsTank(&b, &built, &team, &image, &maps, 64, 48));

    UT_CHECK(glbEdit(&bad, &b, editNormalIndex, NULL));
    UT_CHECK(refusedMaps(&bad, "texture is not there", "a wrong index") == 0);
    UT_CHECK(glbEdit(&bad, &b, editNormalNoImage, NULL));
    UT_CHECK(refusedMaps(&bad, "image is not there", "a missing image") == 0);
    UT_CHECK(glbEdit(&bad, &b, editNormalTexCoord, NULL));
    UT_CHECK(refusedMaps(&bad, "TEXCOORD_0", "the second coordinates") == 0);
    UT_CHECK(glbEdit(&bad, &b, editNormalUri, NULL));
    UT_CHECK(refusedMaps(&bad, "uri", "a normal map with a uri") == 0);
    UT_CHECK(glbEdit(&bad, &b, editScaleText, NULL));
    UT_CHECK(refusedMaps(&bad, "scale is not a number", "a scale in words") == 0);
    UT_CHECK(glbEdit(&bad, &b, editScalesDiffer, NULL));
    UT_CHECK(refusedMaps(&bad, "two different scales", "two scales") == 0);
    UT_CHECK(glbEdit(&bad, &b, editFactorText, NULL));
    UT_CHECK(refusedMaps(&bad, "metallicFactor", "a factor in words") == 0);
    UT_CHECK(glbEdit(&bad, &b, editFactorsDiffer, NULL));
    UT_CHECK(refusedMaps(&bad, "two different metallicFactor", "two factors") == 0);
    UT_CHECK(glbEdit(&bad, &b, editTwoNormalMaps, NULL));
    UT_CHECK(refusedMaps(&bad, "two different normal maps", "two normal maps") == 0);
    UT_CHECK(glbEdit(&bad, &b, editNormalTransform, NULL));
    UT_CHECK(refusedMaps(&bad, "laid", "a normal map laid its own way") == 0);

    /* The finish map, last in the file, over the byte limit, and at it. */
    UT_CHECK(growImageOf(&bad, &b, 2, SCENE3D_GLTF_IMAGE_BYTES_MAX + 1u));
    UT_CHECK(refusedMaps(&bad, "size limit", "a finish map over the byte limit") == 0);
    UT_CHECK(growImageOf(&bad, &b, 2, SCENE3D_GLTF_IMAGE_BYTES_MAX));
    UT_CHECK_MSG(scene3dGltfReadMaps(&read, &got, &maps, true, bad.data, bad.size,
                                     NULL, &why),
                 "a finish map at the byte limit: %s", why != NULL ? why : "");
    UT_CHECK(maps.finish.width == 64 && maps.finish.rgba != NULL);
    scene3dGltfImageFree(&got);
    scene3dGltfMapsFree(&maps);

    /* The normal map one pixel over the side limit by its header. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytesOf(&bad, 1, &pngLength);
    UT_CHECK(png != NULL && memcmp(png + 12, "IHDR", 4) == 0);
    png[18] = (uint8_t)((SCENE3D_GLTF_IMAGE_SIDE_MAX + 1) >> 8);
    png[19] = (uint8_t)((SCENE3D_GLTF_IMAGE_SIDE_MAX + 1) & 0xFF);
    UT_CHECK(refusedMaps(&bad, "size limit in pixels", "a normal map too wide") == 0);
    /* Twice the image's height by its header: not the image's size, which
       the header alone shows. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytesOf(&bad, 1, &pngLength);
    png[22] = 0;
    png[23] = 96;
    UT_CHECK(!scene3dGltfReadImage(&read, NULL, false, bad.data, bad.size, NULL,
                                   &why));
    UT_CHECK_MSG(why != NULL && strstr(why, "width and height") != NULL, "\"%s\"",
                 why != NULL ? why : "");
    UT_CHECK(refusedMaps(&bad, NULL, "a normal map of another size") == 0);
    /* Not a picture at all. */
    UT_CHECK(bufCopy(&bad, &b));
    png = imageBytesOf(&bad, 2, &pngLength);
    memcpy(png, "GIF89a", 6);
    UT_CHECK(refusedMaps(&bad, "not a PNG or a JPEG", "a finish map that is a GIF") == 0);
done:
    scene3dGltfImageFree(&image);
    scene3dGltfImageFree(&got);
    scene3dGltfMapsFree(&maps);
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dGltfBufferFree(&bad);
    scene3dMeshFree(&built);
    scene3dMeshFree(&read);
    return rc;
}

/* ---- turrets ---- */

/* A triangle's positions and normals in the BIN, for meshes made below. */
static void turretBin(Bin *bin, uint32_t *pos, uint32_t *nor) {
    static const float kTri[9] = { 0, 0, 0, 0.25f, 0, 0, 0, 0, -0.25f };
    static const float kUp3[9] = { 0, 1, 0, 0, 1, 0, 0, 1, 0 };
    bin->size = 0;
    *pos = binFloats(bin, kTri, 9);
    *nor = binFloats(bin, kUp3, 9);
}

/* The accessors, views and buffer of turretBin's triangle, closing a file
 * whose meshes all use accessors 0 and 1. */
static int turretTail(char *json, size_t size, uint32_t pos, uint32_t nor,
                      const Bin *bin) {
    return snprintf(json, size,
                    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,"
                    "\"count\":3,\"type\":\"VEC3\"},"
                    "{\"bufferView\":1,\"componentType\":5126,\"count\":3,"
                    "\"type\":\"VEC3\"}],"
                    "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%u,"
                    "\"byteLength\":36},"
                    "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":36}],"
                    "\"buffers\":[{\"byteLength\":%u}]}",
                    pos, nor, (unsigned)bin->size);
}

/* How many of a mesh's vertices turn with a turret, and how many of those
 * are of the gun. */
static uint32_t turretCount(const Scene3dMesh *m, uint32_t *guns) {
    uint32_t i, n = 0;
    *guns = 0;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        if (!scene3dVertexTurretOf(v, NULL, NULL)) continue;
        n++;
        if (SCENE3D_VERTEX_MATERIAL(floorf(v->tag[0] + 0.5f)) ==
            SCENE3D_MATERIAL_GUN) {
            (*guns)++;
        }
    }
    return n;
}

/* A node named "Turret.001", as Blender names a copy, under the model's
 * root node, which is moved: everything in it and under it turns, the gun
 * with it, keeping each its own material, about the node's own place in
 * the model; the hull beside it stays. */
int run_scene3d_gltf_turret_node(void) {
    Scene3dMesh m;
    Bin bin;
    char json[4096];
    const char *why = NULL;
    uint32_t pos, nor, guns, i;
    float pivot[2];
    int at, rc = 0;

    scene3dMeshInit(&m);
    turretBin(&bin, &pos, &nor);
    at = snprintf(json, sizeof(json),
                  "{\"asset\":{\"version\":\"2.0\"},"
                  "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                  "\"nodes\":[{\"name\":\"Tank\",\"translation\":[0.125,0,0],"
                  "\"mesh\":0,\"children\":[1]},"
                  "{\"name\":\"Turret.001\",\"translation\":[0.125,0.1,-0.25],"
                  "\"mesh\":1,\"children\":[2]},"
                  "{\"name\":\"Barrel\",\"translation\":[0,0,-0.125],"
                  "\"mesh\":2}],"
                  "\"meshes\":["
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":1}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":2}]}],"
                  "\"materials\":[{\"name\":\"plain\"},{\"name\":\"team\"},"
                  "{\"name\":\"gun\"}],");
    turretTail(json + at, sizeof(json) - (size_t)at, pos, nor, &bin);
    UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s",
                 why);
    UT_CHECK(m.vertCount == 9);
    UT_CHECK(scene3dMeshTurret(&m, pivot));
    UT_CHECK_MSG(pivot[0] == 0.25f && pivot[1] == -0.25f, "pivot %f %f",
                 (double)pivot[0], (double)pivot[1]);
    UT_CHECK(turretCount(&m, &guns) == 6);
    UT_CHECK(guns == 3);
    for (i = 0; i < m.vertCount; i++) {
        float x, z;
        bool turns = scene3dVertexTurretOf(&m.verts[i], &x, &z);
        /* The hull is the only part at the height of the root. */
        UT_CHECK_MSG(turns == (m.verts[i].pos[1] > 0.05f),
                     "vertex %u at %f turns %d", i,
                     (double)m.verts[i].pos[1], (int)turns);
        if (turns) UT_CHECK(x == 0.25f && z == -0.25f);
    }

done:
    scene3dMeshFree(&m);
    return rc;
}

/* With no turret node, the material "turret": its vertices turn, drawn
 * plain, about the middle of their spread across the ground; the rest
 * stays. */
int run_scene3d_gltf_turret_material(void) {
    Scene3dMesh m;
    Bin bin;
    char json[4096];
    const char *why = NULL;
    uint32_t pos, nor, guns, i, plainTurret = 0;
    float pivot[2];
    int at, rc = 0;

    scene3dMeshInit(&m);
    turretBin(&bin, &pos, &nor);
    at = snprintf(json, sizeof(json),
                  "{\"asset\":{\"version\":\"2.0\"},"
                  "\"scene\":0,\"scenes\":[{\"nodes\":[0,1,2]}],"
                  "\"nodes\":[{\"name\":\"Hull\",\"mesh\":0},"
                  "{\"name\":\"Top\",\"translation\":[0.25,0.1,0],\"mesh\":1},"
                  "{\"name\":\"Barrel\",\"translation\":[0.5,0.1,0],"
                  "\"mesh\":2}],"
                  "\"meshes\":["
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":1}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":2}]}],"
                  "\"materials\":[{\"name\":\"plain\"},"
                  "{\"name\":\"Turret.002\"},{\"name\":\"gun\"}],");
    turretTail(json + at, sizeof(json) - (size_t)at, pos, nor, &bin);
    UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s",
                 why);
    UT_CHECK(m.vertCount == 9);
    UT_CHECK(scene3dMeshTurret(&m, pivot));
    /* The turret's triangle runs 0.25 to 0.5 east and 0 to 0.25 north. */
    UT_CHECK_MSG(pivot[0] == 0.375f && pivot[1] == -0.125f, "pivot %f %f",
                 (double)pivot[0], (double)pivot[1]);
    /* Only the turret's own vertices carry the mark. The gun, in neither
       the node nor the material here, is turned with them by the drawer
       all the same, as every gun of a model with a turret is. */
    UT_CHECK(turretCount(&m, &guns) == 3);
    UT_CHECK(guns == 0);
    for (i = 0; i < m.vertCount; i++) {
        const Scene3dVertex *v = &m.verts[i];
        if (!scene3dVertexTurretOf(v, NULL, NULL)) {
            /* The hull at the ground, and the gun beside the turret. */
            UT_CHECK(v->pos[1] == 0.0f || v->pos[0] >= 0.5f);
            continue;
        }
        if (SCENE3D_VERTEX_MATERIAL(floorf(v->tag[0] + 0.5f)) ==
            SCENE3D_MATERIAL_PLAIN) {
            plainTurret++;
        }
    }
    UT_CHECK(plainTurret == 3);

    /* With a node named turret as well, the node decides: only what is in
       it turns, about its origin, and the part named turret outside it
       stays. */
    scene3dMeshClear(&m);
    at = snprintf(json, sizeof(json),
                  "{\"asset\":{\"version\":\"2.0\"},"
                  "\"scene\":0,\"scenes\":[{\"nodes\":[0,1,2]}],"
                  "\"nodes\":[{\"name\":\"Hull\",\"mesh\":0},"
                  "{\"name\":\"Top\",\"translation\":[0.25,0.1,0],\"mesh\":1},"
                  "{\"name\":\"turret\",\"translation\":[0.375,0.2,0.125],"
                  "\"mesh\":2}],"
                  "\"meshes\":["
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":1}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]}],"
                  "\"materials\":[{\"name\":\"plain\"},"
                  "{\"name\":\"turret\"}],");
    turretTail(json + at, sizeof(json) - (size_t)at, pos, nor, &bin);
    UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s",
                 why);
    UT_CHECK(m.vertCount == 9);
    UT_CHECK(scene3dMeshTurret(&m, pivot));
    UT_CHECK_MSG(pivot[0] == 0.375f && pivot[1] == 0.125f, "pivot %f %f",
                 (double)pivot[0], (double)pivot[1]);
    UT_CHECK(turretCount(&m, &guns) == 3);
    for (i = 0; i < m.vertCount; i++) {
        /* The node's part is the only one at its height. */
        UT_CHECK_MSG(scene3dVertexTurretOf(&m.verts[i], NULL, NULL) ==
                         (m.verts[i].pos[1] > 0.15f),
                     "vertex %u at height %f", i, (double)m.verts[i].pos[1]);
    }

    /* A node named turret with nothing in it gives the point the parts
       named turret turn about. */
    scene3dMeshClear(&m);
    at = snprintf(json, sizeof(json),
                  "{\"asset\":{\"version\":\"2.0\"},"
                  "\"scene\":0,\"scenes\":[{\"nodes\":[0,1,2]}],"
                  "\"nodes\":[{\"name\":\"Hull\",\"mesh\":0},"
                  "{\"name\":\"Top\",\"translation\":[0.25,0.1,0],\"mesh\":1},"
                  "{\"name\":\"turret\",\"translation\":[0.125,0.2,-0.125]}],"
                  "\"meshes\":["
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":1}]}],"
                  "\"materials\":[{\"name\":\"plain\"},"
                  "{\"name\":\"turret\"}],");
    turretTail(json + at, sizeof(json) - (size_t)at, pos, nor, &bin);
    UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s",
                 why);
    UT_CHECK(m.vertCount == 6);
    UT_CHECK(scene3dMeshTurret(&m, pivot));
    UT_CHECK_MSG(pivot[0] == 0.125f && pivot[1] == -0.125f, "pivot %f %f",
                 (double)pivot[0], (double)pivot[1]);
    UT_CHECK(turretCount(&m, &guns) == 3);

    /* A node put far outside the model is held to the edge of what a mark
       keeps: half a square from the origin. */
    scene3dMeshClear(&m);
    at = snprintf(json, sizeof(json),
                  "{\"asset\":{\"version\":\"2.0\"},"
                  "\"scene\":0,\"scenes\":[{\"nodes\":[0,1,2]}],"
                  "\"nodes\":[{\"name\":\"Hull\",\"mesh\":0},"
                  "{\"name\":\"Top\",\"translation\":[0.25,0.1,0],\"mesh\":1},"
                  "{\"name\":\"turret\",\"translation\":[1e300,0,-1e300]}],"
                  "\"meshes\":["
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":1}]}],"
                  "\"materials\":[{\"name\":\"plain\"},"
                  "{\"name\":\"turret\"}],");
    turretTail(json + at, sizeof(json) - (size_t)at, pos, nor, &bin);
    UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s",
                 why);
    UT_CHECK(scene3dMeshTurret(&m, pivot));
    UT_CHECK_MSG(pivot[0] == 0.5f - 1.0f / 128.0f && pivot[1] == -0.5f,
                 "pivot %f %f", (double)pivot[0], (double)pivot[1]);

done:
    scene3dMeshFree(&m);
    return rc;
}

/* A model with neither a turret node nor the turret material has no turret,
 * and a node whose name only begins with "turret" is not one. */
int run_scene3d_gltf_turret_none(void) {
    Scene3dMesh m;
    Bin bin;
    char json[4096];
    const char *why = NULL;
    uint32_t pos, nor;
    int at, rc = 0;

    scene3dMeshInit(&m);
    turretBin(&bin, &pos, &nor);
    at = snprintf(json, sizeof(json),
                  "{\"asset\":{\"version\":\"2.0\"},"
                  "\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
                  "\"nodes\":[{\"name\":\"Hull\",\"mesh\":0},"
                  "{\"name\":\"Turrets\",\"translation\":[0.25,0.1,0],"
                  "\"mesh\":1}],"
                  "\"meshes\":["
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":0}]},"
                  "{\"primitives\":[{\"attributes\":{\"POSITION\":0,"
                  "\"NORMAL\":1},\"material\":1}]}],"
                  "\"materials\":[{\"name\":\"plain\"},{\"name\":\"gun\"}],");
    turretTail(json + at, sizeof(json) - (size_t)at, pos, nor, &bin);
    UT_CHECK_MSG(readMade(&m, json, &bin, kScene3dGltfTeamColour, &why), "%s",
                 why);
    UT_CHECK(m.vertCount == 6);
    UT_CHECK(!scene3dMeshTurret(&m, NULL));

done:
    scene3dMeshFree(&m);
    return rc;
}

/* The built-in tank written and read back: the parts that turn come back in
 * the node named "turret", at the same place, turning about the same
 * point. */
int run_scene3d_gltf_turret_round_trip(void) {
    Scene3dMesh built, read;
    Scene3dGltfTeam team;
    Scene3dGltfBuffer b;
    const char *why = NULL;
    float want[2], got[2];
    uint32_t i, guns;
    int rc = 0;

    scene3dMeshInit(&built);
    scene3dMeshInit(&read);
    scene3dGltfBufferInit(&b);
    memset(&team, 0, sizeof(team));
    UT_CHECK(scene3dGltfFindTeamOfModel(&team, &built, SCENE3D_MODEL_TANK, 0,
                                        kScene3dGltfTeamColour));
    UT_CHECK(scene3dMeshTurret(&built, want));
    UT_CHECK(scene3dGltfWrite(&b, &built, &team, "tank"));
    {
        const uint8_t *bin;
        uint32_t binLength;
        cJSON *root = glbJson(&b, &bin, &binLength);
        const cJSON *node;
        bool named = false;
        UT_CHECK(root != NULL);
        cJSON_ArrayForEach(node, cJSON_GetObjectItemCaseSensitive(root, "nodes")) {
            const cJSON *n = cJSON_GetObjectItemCaseSensitive(node, "name");
            if (cJSON_IsString(n) && strcmp(n->valuestring, "turret") == 0) {
                named = true;
            }
        }
        cJSON_Delete(root);
        UT_CHECK(named);
    }
    UT_CHECK_MSG(scene3dGltfRead(&read, b.data, b.size, kScene3dGltfTeamColour,
                                 &why),
                 "%s", why != NULL ? why : "");
    UT_CHECK(scene3dMeshTurret(&read, got));
    UT_CHECK(got[0] == want[0] && got[1] == want[1]);
    UT_CHECK(turretCount(&read, &guns) == turretCount(&built, &i));
    UT_CHECK(guns == i && guns > 0);

done:
    scene3dGltfTeamFree(&team);
    scene3dGltfBufferFree(&b);
    scene3dMeshFree(&built);
    scene3dMeshFree(&read);
    return rc;
}
