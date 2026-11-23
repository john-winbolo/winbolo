/* Fuzz target — the 3D view's glTF reader.
 *
 * A skin replaces a built-in model with a .glb file, and skins come from
 * Steam Workshop, so every byte of one is untrusted: the reader walks the
 * GLB container, parses the JSON chunk and follows its accessors, buffer
 * views and nodes into the BIN chunk (scene3d_gltf.c).
 *
 * Input: the whole file. It is copied onto an exact-size heap buffer, so
 * ASan sees a read past its end. Each input is read in the 3D view's enemy
 * colour; a mesh that comes back must hold only what the reader promises
 * (whole triangles, every index in range, every number finite and within
 * SCENE3D_GLTF_READ_COORD_MAX, no more than the limits), and a refusal must
 * leave the mesh empty and say why. A broken promise aborts, so the fuzzer
 * keeps the input as a crash. The mesh is then put through the size check
 * against a tank.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"

static void check(int ok) {
    if (!ok) abort();
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static Scene3dMesh mesh;
    static int ready;
    const char *why = NULL;
    uint8_t *copy;
    uint32_t i;
    int k;

    if (!ready) {
        scene3dMeshInit(&mesh);
        ready = 1;
    }
    copy = (uint8_t *)malloc(size > 0 ? size : 1);
    if (copy == NULL) return 0;
    if (size > 0) memcpy(copy, data, size);

    if (scene3dGltfRead(&mesh, copy, size, kScene3dGltfTeamColour, &why)) {
        check(mesh.vertCount > 0 && mesh.vertCount <= SCENE3D_GLTF_READ_VERTS_MAX);
        check(mesh.indexCount > 0 && mesh.indexCount % 3 == 0);
        check(mesh.indexCount / 3 <= SCENE3D_GLTF_READ_TRIS_MAX);
        for (i = 0; i < mesh.indexCount; i++) check(mesh.indices[i] < mesh.vertCount);
        for (i = 0; i < mesh.vertCount; i++) {
            const Scene3dVertex *v = &mesh.verts[i];
            for (k = 0; k < 3; k++) {
                check(isfinite(v->pos[k]) &&
                      fabsf(v->pos[k]) <= SCENE3D_GLTF_READ_COORD_MAX);
                check(isfinite(v->normal[k]));
            }
            for (k = 0; k < 2; k++) check(isfinite(v->uv[k]) && isfinite(v->tag[k]));
        }
        scene3dGltfSizeCheck(&mesh, SCENE3D_MODEL_TANK, 0, &why);
        check(why == NULL || why[0] != '\0');
    } else {
        check(why != NULL && why[0] != '\0');
        check(mesh.vertCount == 0 && mesh.indexCount == 0);
    }
    free(copy);
    return 0;
}
