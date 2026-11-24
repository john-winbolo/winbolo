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
 *
 * Each input is then read again for its texture (scene3dGltfReadImage),
 * which follows the materials' textures to an image in the BIN chunk,
 * walks its PNG chunks, inflates its pixels and decodes it with stb_image:
 * a mesh that comes back keeps the same promises, with every texture
 * coordinate 0 or more and within SCENE3D_GLTF_READ_UV_MAX or none, and an
 * image within the limits, every byte of it read; a refusal leaves the mesh
 * and the image empty.
 *
 * Last, each input is read as an image file on its own, as a skin's images
 * for the ground are (scene3dGltfDecodeImage): an image that comes back is
 * within the limits, every byte of it read, and a refusal leaves it empty
 * and says why.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"

static volatile unsigned s_sink;

static void check(int ok) {
    if (!ok) abort();
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static Scene3dMesh mesh;
    static int ready;
    Scene3dGltfImage image;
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

    why = NULL;
    if (scene3dGltfReadImage(&mesh, &image, 1, copy, size,
                             kScene3dGltfTeamColour, &why)) {
        unsigned sum = 0;
        size_t n;
        check(mesh.vertCount > 0 && mesh.indexCount > 0 && mesh.indexCount % 3 == 0);
        for (i = 0; i < mesh.indexCount; i++) check(mesh.indices[i] < mesh.vertCount);
        for (i = 0; i < mesh.vertCount; i++) {
            const Scene3dVertex *v = &mesh.verts[i];
            int none = v->uv[0] == SCENE3D_UV_NONE && v->uv[1] == SCENE3D_UV_NONE;
            for (k = 0; k < 2 && !none; k++) {
                check(v->uv[k] >= 0.0f && v->uv[k] <= 2.0f * SCENE3D_GLTF_READ_UV_MAX);
            }
        }
        if (image.rgba != NULL) {
            check(image.width > 0 && image.width <= SCENE3D_GLTF_IMAGE_SIDE_MAX);
            check(image.height > 0 && image.height <= SCENE3D_GLTF_IMAGE_SIDE_MAX);
            n = (size_t)image.width * (size_t)image.height * 4u;
            /* Every byte read, so ASan sees one that is not there. */
            for (i = 0; i < n; i++) sum += image.rgba[i];
            s_sink = sum;
        } else {
            check(image.width == 0 && image.height == 0);
        }
        scene3dGltfImageFree(&image);
    } else {
        check(why != NULL && why[0] != '\0');
        check(mesh.vertCount == 0 && mesh.indexCount == 0);
        check(image.rgba == NULL && image.width == 0 && image.height == 0);
    }

    why = NULL;
    if (scene3dGltfDecodeImage(copy, size, &image, 1, &why)) {
        unsigned sum = 0;
        size_t n;
        check(image.rgba != NULL);
        check(image.width > 0 && image.width <= SCENE3D_GLTF_IMAGE_SIDE_MAX);
        check(image.height > 0 && image.height <= SCENE3D_GLTF_IMAGE_SIDE_MAX);
        n = (size_t)image.width * (size_t)image.height * 4u;
        for (i = 0; i < n; i++) sum += image.rgba[i];
        s_sink = sum;
        scene3dGltfImageFree(&image);
    } else {
        check(why != NULL && why[0] != '\0');
        check(image.rgba == NULL && image.width == 0 && image.height == 0);
    }
    free(copy);
    return 0;
}
