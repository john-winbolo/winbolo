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
 * The 3D view's mesh helpers and its models
 * (scene3d_mesh.c, scene3d_models.c).
 *
 * A solid wound the wrong way round is invisible from
 * outside once the drawer culls back faces, so the cases
 * here are about winding: each solid's triangles must
 * enclose its volume with a positive sign, and every
 * triangle's stored normal must agree with the way its
 * corners turn.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"

static const uint8_t kRed[4] = { 200, 40, 40, 255 };

/* 0 when every triangle with any area has its stored normal on the side its
 * corners turn towards; otherwise the 1-based number of the first that does
 * not. */
static int firstBadNormal(const Scene3dMesh *m) {
    uint32_t i;
    for (i = 0; i + 2 < m->indexCount; i += 3) {
        const Scene3dVertex *a = &m->verts[m->indices[i]];
        const Scene3dVertex *b = &m->verts[m->indices[i + 1]];
        const Scene3dVertex *c = &m->verts[m->indices[i + 2]];
        float e1[3], e2[3], n[3], len;
        int k;
        for (k = 0; k < 3; k++) {
            e1[k] = b->pos[k] - a->pos[k];
            e2[k] = c->pos[k] - a->pos[k];
        }
        n[0] = e1[1] * e2[2] - e1[2] * e2[1];
        n[1] = e1[2] * e2[0] - e1[0] * e2[2];
        n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-9f) continue;
        /* No normal at all is a face that glows: drawn unlit. */
        if (a->normal[0] == 0.0f && a->normal[1] == 0.0f &&
            a->normal[2] == 0.0f) {
            continue;
        }
        if ((n[0] * a->normal[0] + n[1] * a->normal[1] + n[2] * a->normal[2]) /
                len < 0.5f) {
            return (int)(i / 3) + 1;
        }
    }
    return 0;
}

int run_scene3d_mesh_primitives(void) {
    Scene3dMesh m, copy;
    float lo[3] = { 1.0f, 2.0f, 3.0f }, hi[3] = { 3.0f, 5.0f, 7.0f };
    /* A 2 x 3 rectangle, counter-clockwise. */
    static const float rect[4][2] = {
        { 0.0f, 0.0f }, { 2.0f, 0.0f }, { 2.0f, 3.0f }, { 0.0f, 3.0f }
    };
    float blo[3], bhi[3];
    int axis;
    uint32_t i;

    scene3dMeshInit(&m);
    scene3dMeshInit(&copy);

    /* A box: six faces, the volume of its sides, and each face's normal
     * pointing out of the box along one axis. */
    UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, kRed, SCENE3D_FACE_ALL));
    UT_ASSERT(m.vertCount == 24 && m.indexCount == 36);
    UT_ASSERT(fabsf(scene3dMeshSignedVolume(&m) - 24.0f) < 1e-3f);
    UT_ASSERT(firstBadNormal(&m) == 0);
    for (i = 0; i < m.vertCount; i++) {
        const Scene3dVertex *v = &m.verts[i];
        float mid[3] = { 2.0f, 3.5f, 5.0f };
        float out = (v->pos[0] - mid[0]) * v->normal[0] +
                    (v->pos[1] - mid[1]) * v->normal[1] +
                    (v->pos[2] - mid[2]) * v->normal[2];
        UT_ASSERT_MSG(out > 0.9f, "vertex %u faces inward", (unsigned)i);
        UT_ASSERT(v->uv[0] == SCENE3D_UV_NONE && v->uv[1] == SCENE3D_UV_NONE);
        UT_ASSERT(v->tag[0] == SCENE3D_TAG_NONE && v->tag[1] == 0.0f);
        UT_ASSERT(memcmp(v->rgba, kRed, 4) == 0);
    }
    UT_ASSERT(scene3dMeshBounds(&m, blo, bhi));
    UT_ASSERT(blo[0] == 1.0f && blo[1] == 2.0f && blo[2] == 3.0f);
    UT_ASSERT(bhi[0] == 3.0f && bhi[1] == 5.0f && bhi[2] == 7.0f);

    /* Only the faces asked for. */
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, kRed,
                                SCENE3D_FACE_NORTH | SCENE3D_FACE_UP));
    UT_ASSERT(m.vertCount == 8 && m.indexCount == 12);
    UT_ASSERT(m.verts[0].normal[1] > 0.99f);  /* up is added first */
    UT_ASSERT(m.verts[4].normal[2] < -0.99f); /* north is -Z */

    /* A prism along each axis encloses outline area times length. */
    for (axis = SCENE3D_AXIS_X; axis <= SCENE3D_AXIS_Z; axis++) {
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dMeshAddPrism(&m, rect, 4, axis, -1.0f, 4.0f, kRed,
                                      SCENE3D_CAP_BOTH));
        UT_ASSERT(m.vertCount == 16 + 12 && m.indexCount == 24 + 12);
        UT_ASSERT_MSG(fabsf(scene3dMeshSignedVolume(&m) - 30.0f) < 1e-3f,
                      "axis %d volume %f", axis,
                      (double)scene3dMeshSignedVolume(&m));
        UT_ASSERT(firstBadNormal(&m) == 0);
        UT_ASSERT(scene3dMeshBounds(&m, blo, bhi));
        UT_ASSERT(blo[axis] == -1.0f && bhi[axis] == 4.0f);
    }
    scene3dMeshClear(&m);
    UT_ASSERT(!scene3dMeshAddPrism(&m, rect, 2, SCENE3D_AXIS_Y, 0.0f, 1.0f,
                                   kRed, SCENE3D_CAP_BOTH));
    UT_ASSERT(m.vertCount == 0);

    /* A four-sided frustum is a square pyramid's stump: h/3 (A + a +
     * sqrt(Aa)) with side r * sqrt(2). A cone has no top face at all. */
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dMeshAddFrustum(&m, 5.0f, 6.0f, 1.0f, 4.0f, 2.0f, 1.0f, 4,
                                    0.3f, kRed, SCENE3D_CAP_BOTH));
    UT_ASSERT(fabsf(scene3dMeshSignedVolume(&m) - 14.0f) < 1e-3f);
    UT_ASSERT(firstBadNormal(&m) == 0);
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dMeshAddFrustum(&m, 0.0f, 0.0f, 0.0f, 3.0f, 1.0f, 0.0f, 4,
                                    0.0f, kRed, SCENE3D_CAP_BOTH));
    UT_ASSERT(m.vertCount == 4 * 3 + 4 * 3);
    UT_ASSERT(fabsf(scene3dMeshSignedVolume(&m) - 2.0f) < 1e-3f);
    UT_ASSERT(firstBadNormal(&m) == 0);
    /* Point down. */
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dMeshAddFrustum(&m, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 1.0f, 4,
                                    0.0f, kRed, SCENE3D_CAP_BOTH));
    UT_ASSERT(fabsf(scene3dMeshSignedVolume(&m) - 2.0f) < 1e-3f);
    UT_ASSERT(firstBadNormal(&m) == 0);

    /* A quad's uv corners go round with its positions. */
    {
        float p0[3] = { 0, 0, 0 }, p1[3] = { 0, 0, 1 }, p2[3] = { 1, 0, 1 },
              p3[3] = { 1, 0, 0 };
        Scene3dUvRect uv = { 0.25f, 0.5f, 0.375f, 0.625f };
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dMeshAddQuad(&m, p0, p1, p2, p3, &uv, NULL));
        UT_ASSERT(m.verts[0].normal[1] > 0.99f);
        UT_ASSERT(m.verts[0].uv[0] == 0.25f && m.verts[0].uv[1] == 0.5f);
        UT_ASSERT(m.verts[1].uv[0] == 0.25f && m.verts[1].uv[1] == 0.625f);
        UT_ASSERT(m.verts[2].uv[0] == 0.375f && m.verts[2].uv[1] == 0.625f);
        UT_ASSERT(m.verts[3].uv[0] == 0.375f && m.verts[3].uv[1] == 0.5f);
        UT_ASSERT(m.verts[0].rgba[0] == 255 && m.verts[0].rgba[3] == 255);
    }

    /* Appending at a heading of a quarter turn takes north to east, keeps
     * the solid the right way out, scales its volume and tints it. */
    {
        float nlo[3] = { -0.1f, 0.0f, -1.0f }, nhi[3] = { 0.1f, 0.2f, 0.0f };
        static const uint8_t half[4] = { 128, 128, 128, 255 };
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dMeshAddBox(&m, nlo, nhi, kRed, SCENE3D_FACE_ALL));
        UT_ASSERT(scene3dMeshAppendAt(&copy, &m, 10.0f, 1.0f, 20.0f,
                                      3.14159265f * 0.5f, 2.0f, half));
        UT_ASSERT(copy.vertCount == 24 && copy.indexCount == 36);
        UT_ASSERT(scene3dMeshBounds(&copy, blo, bhi));
        UT_ASSERT(fabsf(blo[0] - 10.0f) < 1e-4f && fabsf(bhi[0] - 12.0f) < 1e-4f);
        UT_ASSERT(fabsf(blo[2] - 19.8f) < 1e-4f && fabsf(bhi[2] - 20.2f) < 1e-4f);
        UT_ASSERT(fabsf(blo[1] - 1.0f) < 1e-4f && fabsf(bhi[1] - 1.4f) < 1e-4f);
        UT_ASSERT(firstBadNormal(&copy) == 0);
        UT_ASSERT(copy.verts[0].rgba[0] == 100 && copy.verts[0].rgba[1] == 20);
        /* A second append goes after the first with its indices moved on. */
        UT_ASSERT(scene3dMeshAppend(&copy, &m, NULL, NULL));
        UT_ASSERT(copy.vertCount == 48 && copy.indices[36] == 24);
        UT_ASSERT(firstBadNormal(&copy) == 0);
    }

    /* Light from straight above leaves a roof alone and takes a floor down
     * to the ambient share. */
    {
        float up[3] = { 0.0f, 3.0f, 0.0f };
        static const uint8_t white[4] = { 200, 200, 200, 255 };
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, white,
                                    SCENE3D_FACE_UP | SCENE3D_FACE_DOWN));
        scene3dMeshBakeLight(&m, up, 0.25f);
        UT_ASSERT(m.verts[0].rgba[0] == 200);
        UT_ASSERT(m.verts[4].rgba[0] == 50);
        UT_ASSERT(m.verts[4].rgba[3] == 255);
    }

    scene3dMeshFree(&m);
    scene3dMeshFree(&copy);
    UT_ASSERT(m.verts == NULL && m.vertCap == 0);
    return 0;
}

/* Room past what a mesh may hold is refused at once, leaving the mesh as it
 * was, and a corner at no finite place still finds its edges. */
int run_scene3d_mesh_limits(void) {
    Scene3dMesh m;
    scene3dMeshInit(&m);

    UT_ASSERT(scene3dMeshReserve(&m, 10, 30));
    UT_ASSERT(m.vertCap >= 10 && m.indexCap >= 30);
    UT_ASSERT(!scene3dMeshReserve(&m, 0x80000001u, 0));
    UT_ASSERT(!scene3dMeshReserve(&m, 0, 0x80000001u));
    UT_ASSERT(!scene3dMeshReserve(&m, 0xFFFFFFFFu, 0));
    UT_ASSERT(!scene3dMeshReserve(&m, 0, 0xFFFFFFFFu));
    UT_ASSERT(m.vertCap >= 10 && m.vertCap < 0x80000000u);
    {
        /* Counts near the most, as a mesh that has grown far would have. */
        uint32_t verts = m.vertCount, indices = m.indexCount;
        m.vertCount = 0x7FFFFFFFu;
        UT_ASSERT(!scene3dMeshReserve(&m, 2, 0));
        m.vertCount = 0xFFFFFFF0u;
        UT_ASSERT(!scene3dMeshReserve(&m, 0x20u, 0));
        m.vertCount = verts;
        m.indexCount = 0xFFFFFFF0u;
        UT_ASSERT(!scene3dMeshReserve(&m, 0, 0x20u));
        m.indexCount = indices;
    }

    /* One triangle with a corner at infinity and one not a number: three
     * open edges, each corner at a place of its own. */
    {
        static const float kCorner[3][3] = {
            { 0.0f, 0.0f, 0.0f }, { INFINITY, 0.0f, 0.0f }, { NAN, 0.0f, 0.0f }
        };
        int i;
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dMeshReserve(&m, 3, 3));
        memset(m.verts, 0, 3 * sizeof(m.verts[0]));
        for (i = 0; i < 3; i++) {
            memcpy(m.verts[i].pos, kCorner[i], sizeof(kCorner[i]));
            m.indices[i] = (uint32_t)i;
        }
        m.vertCount = 3;
        m.indexCount = 3;
        UT_ASSERT(scene3dMeshOpenEdges(&m, 0) == 3);
    }

    scene3dMeshFree(&m);
    return 0;
}

/* The plain look's base has a square pad with a square pale middle, its sides
 * along the map's, so that from above it is not taken for a pillbox: each is
 * as far across its corners as a square is, and lies inside the kerb. */
int run_scene3d_base_square_pad(void) {
    static const uint8_t team[4] = { 40, 120, 200, 255 };
    /* The top of the pad and of its middle, and half its side there. */
    static const float kTop[2] = { 0.025f, 0.04f };
    static const float kHalf[2] = { 0.335f, 0.14f };
    Scene3dMesh m;
    int part;

    scene3dMeshInit(&m);
    UT_ASSERT(scene3dModelBase(&m, team));
    for (part = 0; part < 2; part++) {
        const float h = kHalf[part];
        float area = 0.0f;
        unsigned corners = 0;
        uint32_t i;
        for (i = 0; i + 2 < m.indexCount; i += 3) {
            const float *p[3];
            int k;
            for (k = 0; k < 3; k++) p[k] = m.verts[m.indices[i + k]].pos;
            if (fabsf(p[0][1] - kTop[part]) > 1e-5f ||
                fabsf(p[1][1] - kTop[part]) > 1e-5f ||
                fabsf(p[2][1] - kTop[part]) > 1e-5f) {
                continue;
            }
            area += 0.5f * fabsf((p[1][0] - p[0][0]) * (p[2][2] - p[0][2]) -
                                 (p[2][0] - p[0][0]) * (p[1][2] - p[0][2]));
            for (k = 0; k < 3; k++) {
                const float x = p[k][0], z = p[k][2];
                UT_ASSERT(fabsf(x) < h + 1e-4f && fabsf(z) < h + 1e-4f);
                if (fabsf(fabsf(x) - h) < 1e-4f &&
                    fabsf(fabsf(z) - h) < 1e-4f) {
                    corners |= 1u << ((x > 0.0f ? 1 : 0) + (z > 0.0f ? 2 : 0));
                }
            }
        }
        UT_ASSERT_MSG(corners == 15u, "part %d: corners %u", part, corners);
        UT_ASSERT_MSG(fabsf(area - 4.0f * h * h) < 1e-3f, "part %d: area %f",
                      part, (double)area);
    }
    scene3dMeshFree(&m);
    return 0;
}

/* Whether any part of `m` lies over or under the middle of its square. */
static bool coversMiddle(const Scene3dMesh *m) {
    uint32_t t;
    for (t = 0; t + 2 < m->indexCount; t += 3) {
        const float *a = m->verts[m->indices[t]].pos;
        const float *b = m->verts[m->indices[t + 1]].pos;
        const float *c = m->verts[m->indices[t + 2]].pos;
        float ab = a[0] * b[2] - a[2] * b[0];
        float bc = b[0] * c[2] - b[2] * c[0];
        float ca = c[0] * a[2] - c[2] * a[0];
        if ((ab > 0.0f && bc > 0.0f && ca > 0.0f) ||
            (ab < 0.0f && bc < 0.0f && ca < 0.0f)) {
            return true;
        }
    }
    return false;
}

int run_scene3d_models(void) {
    static const uint8_t team[4] = { 40, 90, 200, 255 };
    Scene3dMesh m;
    float lo[3], hi[3];
    int kind, param;

    scene3dMeshInit(&m);

    /* The boarding's top hides a wall from above and leaves a pillbox to be
     * seen. The middle is a little off the line two triangles share. */
    for (param = 0; param < 2; param++) {
        uint32_t v;
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelScaffold(
            &m, SCENE3D_SCAFFOLD_TOP | (param ? SCENE3D_SCAFFOLD_SMALL : 0)));
        for (v = 0; v < m.vertCount; v++) m.verts[v].pos[0] += 0.01f;
        UT_ASSERT(coversMiddle(&m) == (param == 0));
    }
    scene3dMeshClear(&m);

    /* Every model, at every argument that changes its shape: something is
     * built, it is the right way out, and it fits the square it stands on,
     * give or take a little (a leaning tank, a tank on a boat and things in
     * the air reach further). */
    for (kind = 0; kind < SCENE3D_MODEL_COUNT; kind++) {
        int params = kind == SCENE3D_MODEL_PILL ? SCENE3D_PILL_DAMAGE_MAX + 1
                     : kind == SCENE3D_MODEL_TREE ? SCENE3D_TREE_VARIANTS
                     : kind == SCENE3D_MODEL_EXPLOSION ? SCENE3D_EXPLOSION_STAGES
                     : kind == SCENE3D_MODEL_SPLASH ? SCENE3D_EXPLOSION_STAGES
                     : kind == SCENE3D_MODEL_PUFF ? SCENE3D_PUFF_STAGES
                     : kind == SCENE3D_MODEL_BUILDER ? SCENE3D_BUILDER_POSES
                     : kind == SCENE3D_MODEL_FLAME ? SCENE3D_FLAME_STAGES
                     : kind == SCENE3D_MODEL_DEBRIS ? SCENE3D_DEBRIS_STAGES
                     : kind == SCENE3D_MODEL_RIPPLE ? SCENE3D_RIPPLE_PARAMS
                     : kind == SCENE3D_MODEL_SCAFFOLD ? SCENE3D_SCAFFOLD_PARAMS
                     : kind == SCENE3D_MODEL_SPARKS ? SCENE3D_SPARK_STAGES
                     : kind == SCENE3D_MODEL_AERIAL ? SCENE3D_AERIAL_PARAMS
                     : kind == SCENE3D_MODEL_BIRD ? SCENE3D_BIRD_PARAMS
                     : kind == SCENE3D_MODEL_MUZZLE_FLASH
                           ? SCENE3D_MUZZLE_FLASH_STAGES
                     : kind == SCENE3D_MODEL_TANK
                           ? SCENE3D_TANK_LEAN_LEVELS * SCENE3D_TANK_LEAN_LEVELS + 1
                     : 1;
        /* Things in the air: they are placed by their middle and may reach
         * past the square, a shell's trail and an explosion's ring most. */
        bool inAir = kind == SCENE3D_MODEL_SHELL ||
                     kind == SCENE3D_MODEL_EXPLOSION ||
                     kind == SCENE3D_MODEL_PUFF ||
                     kind == SCENE3D_MODEL_MUZZLE_FLASH ||
                     kind == SCENE3D_MODEL_SPLASH ||
                     kind == SCENE3D_MODEL_DEBRIS ||
                     kind == SCENE3D_MODEL_RIPPLE ||
                     kind == SCENE3D_MODEL_SPARKS ||
                     kind == SCENE3D_MODEL_BIRD;
        for (param = 0; param < params; param++) {
            int bad;
            scene3dMeshClear(&m);
            UT_ASSERT_MSG(scene3dModelBuild(&m, (Scene3dModelKind)kind, param,
                                            team),
                          "kind %d param %d", kind, param);
            UT_ASSERT_MSG(m.vertCount > 0 && m.indexCount % 3 == 0,
                          "kind %d param %d", kind, param);
            bad = firstBadNormal(&m);
            UT_ASSERT_MSG(bad == 0, "kind %d param %d triangle %d", kind,
                          param, bad);
            UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
            if (hi[1] - lo[1] < 0.02f) {
                /* Flat white water lying on the surface (a ripple, the last
                 * of a splash) has no inside: every face looks up. */
                uint32_t t;
                for (t = 0; t + 2 < m.indexCount; t += 3) {
                    const float *p0 = m.verts[m.indices[t]].pos;
                    const float *p1 = m.verts[m.indices[t + 1]].pos;
                    const float *p2 = m.verts[m.indices[t + 2]].pos;
                    float up = (p1[2] - p0[2]) * (p2[0] - p0[0]) -
                               (p1[0] - p0[0]) * (p2[2] - p0[2]);
                    UT_ASSERT_MSG(up >= 0.0f, "kind %d param %d face %u",
                                  kind, param, (unsigned)(t / 3));
                }
            } else {
                UT_ASSERT_MSG(scene3dMeshSignedVolume(&m) > 0.0f,
                              "kind %d param %d volume %f", kind, param,
                              (double)scene3dMeshSignedVolume(&m));
            }
            if (kind == SCENE3D_MODEL_TANK && param != 0) {
                /* Leaning, its barrel reaches a little further. */
                UT_ASSERT_MSG(lo[0] >= -0.66f && hi[0] <= 0.66f &&
                              lo[2] >= -0.66f && hi[2] <= 0.66f &&
                              hi[1] <= 1.05f,
                              "kind %d param %d is too big", kind, param);
            } else if (kind == SCENE3D_MODEL_TANK_BOAT) {
                /* The white water it pushes up curls out ahead of the bow
                 * and runs down its sides; its wake is not part of it. */
                UT_ASSERT_MSG(lo[0] >= -0.6f && hi[0] <= 0.6f &&
                              lo[2] >= -0.82f && hi[2] <= 0.6f &&
                              hi[1] <= 1.05f,
                              "kind %d param %d is too big", kind, param);
            } else if (inAir) {
                UT_ASSERT_MSG(lo[0] >= -1.2f && hi[0] <= 1.2f &&
                              lo[2] >= -1.2f && hi[2] <= 1.2f && hi[1] <= 1.2f,
                              "kind %d param %d is too big", kind, param);
            } else {
                UT_ASSERT_MSG(lo[0] >= -0.56f && hi[0] <= 0.56f &&
                              lo[2] >= -0.56f && hi[2] <= 0.56f &&
                              hi[1] <= 1.05f,
                              "kind %d param %d is too big", kind, param);
            }
            if (!inAir && kind != SCENE3D_MODEL_BOAT &&
                kind != SCENE3D_MODEL_TANK_BOAT &&
                !(kind == SCENE3D_MODEL_TANK && param != 0)) {
                UT_ASSERT_MSG(fabsf(lo[1]) < 1e-5f, "kind %d stands at %f",
                              kind, (double)lo[1]);
            }
        }
    }
    UT_ASSERT(!scene3dModelBuild(&m, SCENE3D_MODEL_COUNT, 0, team));

    /* The tank: its hull is SCENE3D_TANK_LENGTH long, and the barrel is the
     * only thing in front of the hull, so it reaches further north than
     * south. NULL takes the default colour. */
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dModelTank(&m, NULL));
    UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
    UT_ASSERT(fabsf(hi[2] - SCENE3D_TANK_LENGTH * 0.5f) < 1e-5f);
    UT_ASSERT(lo[2] < -SCENE3D_TANK_LENGTH * 0.5f - 0.05f);
    /* The wheel plates stand a few thousandths proud of the tracks. */
    UT_ASSERT(fabsf(hi[0] - SCENE3D_TANK_WIDTH * 0.5f) < 0.01f);
    UT_ASSERT(fabsf(lo[0] + SCENE3D_TANK_WIDTH * 0.5f) < 0.01f);
    UT_ASSERT(fabsf(hi[1] - SCENE3D_TANK_HEIGHT) < 1e-5f);

    /* A tank built leaning: every lean within reach has a param, the param
     * gives back the nearest step, level is 0, and nose up lifts the barrel
     * while right side down lowers the right track. */
    {
        float pitch = 9.0f, roll = 9.0f;
        float m4[16];
        UT_ASSERT(scene3dModelTankLeanParam(0.0f, 0.0f) == 0);
        UT_ASSERT(scene3dModelTankLeanParam(SCENE3D_TANK_LEAN_STEP * 0.4f,
                                            -SCENE3D_TANK_LEAN_STEP * 0.4f) == 0);
        scene3dModelTankLeanOfParam(0, &pitch, &roll);
        UT_ASSERT(pitch == 0.0f && roll == 0.0f);
        param = scene3dModelTankLeanParam(SCENE3D_TANK_LEAN_STEP * 1.1f,
                                          -SCENE3D_TANK_LEAN_STEP * 2.3f);
        UT_ASSERT(param > 0 && param <= 255);
        scene3dModelTankLeanOfParam(param, &pitch, &roll);
        UT_ASSERT(fabsf(pitch - SCENE3D_TANK_LEAN_STEP) < 1e-6f);
        UT_ASSERT(fabsf(roll + SCENE3D_TANK_LEAN_STEP * 2.0f) < 1e-6f);
        /* Past the last step it stays at the last step. */
        scene3dModelTankLeanOfParam(scene3dModelTankLeanParam(3.0f, 0.0f),
                                    &pitch, &roll);
        UT_ASSERT(fabsf(pitch - SCENE3D_TANK_LEAN_STEP *
                                    (float)(SCENE3D_TANK_LEAN_LEVELS / 2)) < 1e-6f);
        scene3dModelLeanMatrix(m4, 0.3f, 0.0f);
        UT_ASSERT(m4[8] * 0.0f - m4[9] > 0.0f); /* (0, 0, -1) goes up */
        scene3dModelLeanMatrix(m4, 0.0f, 0.3f);
        UT_ASSERT(m4[1] < 0.0f); /* (1, 0, 0) goes down */
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelTankLeaning(&m, team, 0.3f, 0.0f));
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(hi[1] > SCENE3D_TANK_HEIGHT && lo[1] < -0.05f);
    }

    /* Smoke and dust are see-through and thin out; a flash and the fire of
     * an explosion glow, which is a vertex whose tag names the glow
     * material. */
    {
        int last = 256;
        uint32_t i, glow = 0, clear = 0;
        for (param = 0; param < SCENE3D_PUFF_STAGES; param++) {
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelPuff(&m, team, param));
            /* A soft disc: clear at its rim, which comes first, and
             * thickest at its middle, the last vertex of the first disc.
             * Every vertex asks to be turned to face the eye. */
            UT_ASSERT(m.verts[0].rgba[3] == 0);
            UT_ASSERT(m.verts[9].rgba[3] < last && m.verts[9].rgba[3] > 0);
            last = m.verts[9].rgba[3];
            for (i = 0; i < m.vertCount; i++) {
                UT_ASSERT(m.verts[i].tag[0] == SCENE3D_MATERIAL_FACING &&
                          m.verts[i].tag[1] == 0.0f);
                UT_ASSERT(m.verts[i].rgba[3] < 255);
            }
        }
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelMuzzleFlash(&m, 0));
        for (i = 0; i < m.vertCount; i++) {
            UT_ASSERT(m.verts[i].tag[0] == SCENE3D_MATERIAL_GLOW &&
                      m.verts[i].tag[1] == 0.0f);
        }
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelExplosion(&m, 5));
        for (i = 0; i < m.vertCount; i++) {
            if (m.verts[i].tag[0] == SCENE3D_MATERIAL_GLOW &&
                m.verts[i].tag[1] == 0.0f) {
                glow++;
            }
            if (m.verts[i].rgba[3] < 255) clear++;
        }
        UT_ASSERT(glow > 0 && clear > 0 && glow < m.vertCount);
    }

    /* A builder is a small thing; the parachute puts a canopy over it. */
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dModelBuilder(&m, team, false));
    UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
    UT_ASSERT(hi[1] < 0.35f);
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dModelBuilder(&m, team, true));
    UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
    UT_ASSERT(hi[1] > 0.6f);

    /* Damage lowers a pillbox and never raises it. */
    {
        float last = 10.0f, lastVolume = 10.0f;
        for (param = 0; param <= SCENE3D_PILL_DAMAGE_MAX; param++) {
            float volume;
            scene3dMeshClear(&m);
            UT_ASSERT(scene3dModelPill(&m, team, param));
            UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
            volume = scene3dMeshSignedVolume(&m);
            UT_ASSERT_MSG(hi[1] <= last + 1e-6f && volume < lastVolume,
                          "damage %d", param);
            last = hi[1];
            lastVolume = volume;
        }
        UT_ASSERT(last < SCENE3D_PILL_HEIGHT * 0.75f);
    }

    /* A base's flagpole is its highest point, and is still lower than a
     * wall. */
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dModelBase(&m, team));
    UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
    UT_ASSERT(fabsf(hi[1] - SCENE3D_BASE_POLE_TOP) < 1e-5f);
    UT_ASSERT(SCENE3D_BASE_POLE_TOP < 1.0f);
    {
        uint32_t i;
        bool found = false;
        for (i = 0; i < m.vertCount; i++) {
            if (fabsf(m.verts[i].pos[1] - SCENE3D_BASE_POLE_TOP) < 1e-5f &&
                fabsf(m.verts[i].pos[0] - SCENE3D_BASE_POLE_X) < 0.011f &&
                fabsf(m.verts[i].pos[2] - SCENE3D_BASE_POLE_Z) < 0.011f) {
                found = true;
            }
        }
        UT_ASSERT(found);
    }

    /* The beam over a base: three upright faces through the y axis, each in
     * a plane of its own and none along x or z, clear at their edges and at
     * the top, see-through everywhere, unlit, and as strong as asked. */
    {
        static const uint8_t yellow[4] = { 236, 200, 56, 255 };
        float dir[3][2];
        int faces = 0;
        uint32_t i, t;
        uint8_t full = 0, half = 0;

        scene3dMeshClear(&m);
        UT_ASSERT(!scene3dModelBeam(&m, yellow, 0.0f));
        UT_ASSERT(m.vertCount == 0);
        UT_ASSERT(scene3dModelBeam(&m, yellow, 1.0f));
        UT_ASSERT(m.indexCount % 3 == 0 && m.indexCount / 3 <= 160);
        UT_ASSERT(scene3dMeshBounds(&m, lo, hi));
        UT_ASSERT(fabsf(lo[1]) < 1e-5f &&
                  fabsf(hi[1] - SCENE3D_BEAM_HEIGHT) < 1e-5f);
        UT_ASSERT(SCENE3D_BEAM_HEIGHT > 3.0f * SCENE3D_WALL_HEIGHT);
        UT_ASSERT(hi[0] < 0.5f && lo[0] > -0.5f && hi[2] < 0.5f &&
                  lo[2] > -0.5f);
        for (i = 0; i < m.vertCount; i++) {
            const Scene3dVertex *v = &m.verts[i];
            UT_ASSERT(v->rgba[3] < 255);
            UT_ASSERT(v->rgba[0] == yellow[0] && v->rgba[1] == yellow[1] &&
                      v->rgba[2] == yellow[2]);
            UT_ASSERT(v->normal[0] == 0.0f && v->normal[1] == 0.0f &&
                      v->normal[2] == 0.0f);
            /* Away from the axis or at the top it is clear. */
            if (fabsf(v->pos[0]) + fabsf(v->pos[2]) > 1e-4f ||
                v->pos[1] > SCENE3D_BEAM_HEIGHT - 1e-4f) {
                UT_ASSERT(v->rgba[3] == 0);
            }
            if (v->pos[1] == 0.0f && v->rgba[3] > full) full = v->rgba[3];
        }
        UT_ASSERT(full > 0);
        /* Each triangle's plane, by the way across it on the ground. */
        for (t = 0; t + 2 < m.indexCount; t += 3) {
            const Scene3dVertex *a = &m.verts[m.indices[t]];
            const Scene3dVertex *b = &m.verts[m.indices[t + 1]];
            const Scene3dVertex *c = &m.verts[m.indices[t + 2]];
            const Scene3dVertex *far = fabsf(b->pos[0]) + fabsf(b->pos[2]) >
                                               fabsf(c->pos[0]) + fabsf(c->pos[2])
                                           ? b : c;
            float across[2], len;
            int k;
            if (fabsf(a->pos[0]) + fabsf(a->pos[2]) >
                fabsf(far->pos[0]) + fabsf(far->pos[2])) {
                far = a;
            }
            len = sqrtf(far->pos[0] * far->pos[0] + far->pos[2] * far->pos[2]);
            UT_ASSERT(len > 1e-4f);
            across[0] = far->pos[0] / len;
            across[1] = far->pos[2] / len;
            /* Upright: every corner is on the line through the axis. */
            for (k = 0; k < 3; k++) {
                const Scene3dVertex *p = k == 0 ? a : k == 1 ? b : c;
                UT_ASSERT(fabsf(p->pos[0] * across[1] - p->pos[2] * across[0]) <
                          1e-4f);
            }
            /* Not along x or z. */
            UT_ASSERT(fabsf(across[0]) > 0.1f && fabsf(across[1]) > 0.1f);
            for (k = 0; k < faces; k++) {
                if (fabsf(dir[k][0] * across[1] - dir[k][1] * across[0]) < 1e-3f) {
                    break;
                }
            }
            if (k == faces) {
                UT_ASSERT(faces < 3);
                dir[faces][0] = across[0];
                dir[faces][1] = across[1];
                faces++;
            }
        }
        UT_ASSERT(faces == 3);
        /* Any two faces are well apart, so none lies in another's plane. */
        UT_ASSERT(fabsf(dir[0][0] * dir[1][1] - dir[0][1] * dir[1][0]) > 0.5f);
        UT_ASSERT(fabsf(dir[0][0] * dir[2][1] - dir[0][1] * dir[2][0]) > 0.5f);
        UT_ASSERT(fabsf(dir[1][0] * dir[2][1] - dir[1][1] * dir[2][0]) > 0.5f);

        /* Half the strength is half the alpha. */
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelBeam(&m, yellow, 0.5f));
        for (i = 0; i < m.vertCount; i++) {
            if (m.verts[i].pos[1] == 0.0f && m.verts[i].rgba[3] > half) {
                half = m.verts[i].rgba[3];
            }
        }
        UT_ASSERT(abs((int)half * 2 - (int)full) <= 2);
    }

    /* How strong a beam is: none on the tank's own square, full a few
     * squares out, none past its range, and fading as the camera goes up to
     * nothing at the top of the slide. */
    {
        float d, last;
        UT_ASSERT(scene3dBeamStrength(0.0f, 0.0f) == 0.0f);
        UT_ASSERT(scene3dBeamStrength(SCENE3D_BEAM_NEAR_GONE, 0.0f) == 0.0f);
        UT_ASSERT(scene3dBeamStrength(8.0f, 0.0f) == 1.0f);
        UT_ASSERT(scene3dBeamStrength(SCENE3D_BEAM_FULL_RANGE, 0.0f) == 1.0f);
        UT_ASSERT(scene3dBeamStrength(SCENE3D_BEAM_RANGE, 0.0f) == 0.0f);
        UT_ASSERT(scene3dBeamStrength(SCENE3D_BEAM_RANGE + 5.0f, 0.0f) == 0.0f);
        UT_ASSERT(scene3dBeamStrength(8.0f, SCENE3D_BEAM_SLIDE_FULL) == 1.0f);
        UT_ASSERT(scene3dBeamStrength(8.0f, SCENE3D_BEAM_SLIDE_GONE) == 0.0f);
        UT_ASSERT(scene3dBeamStrength(8.0f, 1.0f) == 0.0f);
        UT_ASSERT(scene3dBeamStrength(8.0f, 0.5f) > 0.2f &&
                  scene3dBeamStrength(8.0f, 0.5f) < 1.0f);
        last = 1.0f;
        for (d = SCENE3D_BEAM_FULL_RANGE; d <= SCENE3D_BEAM_RANGE; d += 0.5f) {
            float s = scene3dBeamStrength(d, 0.0f);
            UT_ASSERT(s <= last + 1e-6f);
            last = s;
        }
        /* Over a whole map it goes by the tilt alone, still full where a
         * map preview starts and gone straight down... */
        UT_ASSERT(scene3dBeamMapStrength(0.0f) == 1.0f);
        UT_ASSERT(scene3dBeamMapStrength(0.6f) == 1.0f);
        UT_ASSERT(scene3dBeamMapStrength(1.0f) == 0.0f);
        {
            /* ...and it is made bigger only where it would be too small to
             * see, up to the least size and no further. */
            float wide = 0.0f, tall = 0.0f;
            scene3dBeamMapScale(0.2f, &wide, &tall);
            UT_ASSERT(wide == 1.0f && tall == 1.0f);
            scene3dBeamMapScale(0.01f, &wide, &tall);
            UT_ASSERT(fabsf(wide * 2.0f * SCENE3D_BEAM_HALF_WIDTH * 0.01f -
                            SCENE3D_BEAM_MAP_WIDE) < 1e-5f);
            UT_ASSERT(fabsf(tall * SCENE3D_BEAM_HEIGHT * 0.01f -
                            SCENE3D_BEAM_MAP_TALL) < 1e-5f);
            scene3dBeamMapScale(0.0f, &wide, &tall);
            UT_ASSERT(wide == 1.0f && tall == 1.0f);
        }
        UT_ASSERT(scene3dBeamStep(0.0f) == 0);
        UT_ASSERT(scene3dBeamStep(0.01f) == 0);
        UT_ASSERT(scene3dBeamStep(1.0f) == SCENE3D_BEAM_STEPS);
        UT_ASSERT(scene3dBeamStep(2.0f) == SCENE3D_BEAM_STEPS);
        UT_ASSERT(scene3dBeamStep(0.5f) == SCENE3D_BEAM_STEPS / 2);
    }

    /* Builders append: a second model leaves the first in place. */
    {
        uint32_t first;
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelMine(&m));
        first = m.vertCount;
        UT_ASSERT(scene3dModelShell(&m));
        UT_ASSERT(m.vertCount > first);
        UT_ASSERT(m.indices[m.indexCount - 1] >= first);
    }

    /* The fuller base's props stand clear of the fuller tank turning on the
     * spot in the middle of it: whatever of the base stands above its kerb
     * and below the tank's top is further from the middle than any part of
     * the tank at that height reaches, with a margin. */
    {
        const float kerbTop = 0.046f, tankTop = 0.40f;
        float reach = 0.0f, nearest = 10.0f;
        uint32_t t, i;
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelTankFull(&m, team));
        for (t = 0; t + 2 < m.indexCount; t += 3) {
            float low = tankTop;
            for (i = 0; i < 3; i++) {
                float y = m.verts[m.indices[t + i]].pos[1];
                if (y < low) low = y;
            }
            if (low >= 0.30f) continue; /* the gun, over everything */
            for (i = 0; i < 3; i++) {
                const float *p = m.verts[m.indices[t + i]].pos;
                float r = sqrtf(p[0] * p[0] + p[2] * p[2]);
                if (r > reach) reach = r;
            }
        }
        scene3dMeshClear(&m);
        UT_ASSERT(scene3dModelBaseFull(&m, team, false));
        for (i = 0; i < m.vertCount; i++) {
            const float *p = m.verts[i].pos;
            if (p[1] > kerbTop && p[1] < 0.30f) {
                float r = sqrtf(p[0] * p[0] + p[2] * p[2]);
                if (r < nearest) nearest = r;
            }
        }
        UT_ASSERT_MSG(reach > 0.4f && nearest > reach + 0.01f,
                      "tank reaches %f, the nearest prop is at %f",
                      (double)reach, (double)nearest);
    }

    scene3dMeshFree(&m);
    return 0;
}
