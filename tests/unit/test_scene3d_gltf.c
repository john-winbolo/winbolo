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
 * scene3dGltfGroup gives.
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
    const cJSON *prims, *prim;
    const uint8_t *bin;
    uint32_t jsonLength, binLength, vertsSeen = 0, indicesSeen = 0;
    int rc = 0, i;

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

    prims = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, "meshes"), 0),
        "primitives");
    UT_CHECK(cJSON_GetArraySize(prims) > 0);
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
            float p[3], q[3], len;
            memcpy(p, pos + v * 12, 12);
            memcpy(q, nor + v * 12, 12);
            UT_CHECK(memcmp(p, g->pos, 12) == 0);
            UT_CHECK(memcmp(col + v * 4, g->rgba, 4) == 0);
            len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
            UT_CHECK_MSG(fabsf(len - 1.0f) < 1e-4f, "normal length %f", (double)len);
            if (tag != NULL) {
                UT_CHECK(memcmp(tag + v * 8, g->tag, 8) == 0);
            } else {
                UT_CHECK(g->tag[0] == SCENE3D_TAG_NONE && g->tag[1] == 0.0f);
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
