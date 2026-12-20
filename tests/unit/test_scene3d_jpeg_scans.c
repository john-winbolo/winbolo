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
 * The count of a JPEG's scans that the glTF reader and the
 * skin's image decoder take before stb_image reads the
 * bytes (scene3dGltfJpegScans, SCENE3D_GLTF_JPEG_SCANS_MAX):
 * an ordinary JPEG and a progressive one read; one of more
 * scans than the limit is refused before it is decoded,
 * fill bytes and all; and every cut-short copy of each is
 * read or refused without reading past its end.
 *********************************************************/

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_gltf.h"
#include "stb_image_write.h"

/* A 16 x 16 progressive JPEG of ten scans, as an ordinary encoder writes one
 * (Pillow, quality 90, progressive). */
static const uint8_t kProgressive[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01,
    0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43,
    0x00, 0x03, 0x02, 0x02, 0x03, 0x02, 0x02, 0x03, 0x03, 0x03, 0x03, 0x04,
    0x03, 0x03, 0x04, 0x05, 0x08, 0x05, 0x05, 0x04, 0x04, 0x05, 0x0a, 0x07,
    0x07, 0x06, 0x08, 0x0c, 0x0a, 0x0c, 0x0c, 0x0b, 0x0a, 0x0b, 0x0b, 0x0d,
    0x0e, 0x12, 0x10, 0x0d, 0x0e, 0x11, 0x0e, 0x0b, 0x0b, 0x10, 0x16, 0x10,
    0x11, 0x13, 0x14, 0x15, 0x15, 0x15, 0x0c, 0x0f, 0x17, 0x18, 0x16, 0x14,
    0x18, 0x12, 0x14, 0x15, 0x14, 0xff, 0xdb, 0x00, 0x43, 0x01, 0x03, 0x04,
    0x04, 0x05, 0x04, 0x05, 0x09, 0x05, 0x05, 0x09, 0x14, 0x0d, 0x0b, 0x0d,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0xff, 0xc2, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10, 0x03,
    0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xff, 0xc4, 0x00,
    0x15, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x07, 0xff, 0xc4, 0x00, 0x15,
    0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0xff, 0xda, 0x00, 0x0c, 0x03,
    0x01, 0x00, 0x02, 0x10, 0x03, 0x10, 0x00, 0x00, 0x01, 0x95, 0x33, 0x62,
    0xce, 0xa7, 0xff, 0xc4, 0x00, 0x16, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x05, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x05, 0x02,
    0x56, 0x50, 0xa4, 0xa1, 0x49, 0x42, 0xb2, 0x8f, 0xff, 0xc4, 0x00, 0x18,
    0x11, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x06, 0x21, 0x31, 0xff, 0xda,
    0x00, 0x08, 0x01, 0x03, 0x01, 0x01, 0x3f, 0x01, 0x8d, 0xbe, 0xcb, 0x3f,
    0xff, 0xc4, 0x00, 0x17, 0x11, 0x00, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x05,
    0x61, 0xff, 0xda, 0x00, 0x08, 0x01, 0x02, 0x01, 0x01, 0x3f, 0x01, 0x72,
    0xc6, 0x9f, 0xff, 0xc4, 0x00, 0x15, 0x10, 0x01, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x31, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x06, 0x3f, 0x02, 0x88,
    0x88, 0xff, 0xc4, 0x00, 0x15, 0x10, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x31,
    0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3f, 0x21, 0x9b, 0x16,
    0x2c, 0xdf, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x00, 0x03,
    0x00, 0x00, 0x00, 0x10, 0x0b, 0xff, 0xc4, 0x00, 0x15, 0x11, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xa1, 0xff, 0xda, 0x00, 0x08, 0x01, 0x03, 0x01, 0x01,
    0x3f, 0x10, 0x9e, 0xff, 0xc4, 0x00, 0x15, 0x11, 0x01, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x31, 0xff, 0xda, 0x00, 0x08, 0x01, 0x02, 0x01, 0x01, 0x3f, 0x10,
    0xb1, 0xff, 0xc4, 0x00, 0x15, 0x10, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf1,
    0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3f, 0x10, 0x94, 0x84,
    0x84, 0x94, 0xff, 0xd9,
};

typedef struct JpegBytes {
    uint8_t *data;
    size_t   size;
} JpegBytes;

static void jpegPiece(void *ctx, void *data, int size) {
    JpegBytes *e = (JpegBytes *)ctx;
    uint8_t *grown = (uint8_t *)realloc(e->data, e->size + (size_t)size);
    if (grown == NULL) return;
    memcpy(grown + e->size, data, (size_t)size);
    e->data = grown;
    e->size += (size_t)size;
}

/* An ordinary baseline JPEG of side by side pixels, from stb_image_write. */
static JpegBytes baselineJpeg(int side) {
    JpegBytes e = {NULL, 0};
    uint8_t *pixels = (uint8_t *)malloc((size_t)side * (size_t)side * 3u);
    if (pixels == NULL) return e;
    for (int i = 0; i < side * side; i++) {
        pixels[i * 3] = (uint8_t)(i * 7);
        pixels[i * 3 + 1] = (uint8_t)(i * 3);
        pixels[i * 3 + 2] = 128;
    }
    stbi_write_jpg_to_func(jpegPiece, &e, side, side, 3, pixels, 90);
    free(pixels);
    return e;
}

/* The scan header of a baseline JPEG's one scan (FF DA through to its
 * coded data), found in b: its offset and length, or false. */
static bool scanHeader(const JpegBytes *b, size_t *at, size_t *length) {
    for (size_t i = 0; i + 4 < b->size; i++) {
        if (b->data[i] == 0xFF && b->data[i + 1] == 0xDA) {
            size_t len = 2u + (((size_t)b->data[i + 2] << 8) | b->data[i + 3]);
            if (i + len > b->size) return false;
            *at = i;
            *length = len;
            return true;
        }
    }
    return false;
}

/* b with `extra` more scans before its end: each the first scan's header,
 * led by `fill` 0xFF fill bytes, and one byte of coded data. */
static JpegBytes withScans(const JpegBytes *b, int extra, int fill) {
    JpegBytes out = {NULL, 0};
    size_t at = 0, len = 0;
    if (b->size < 2 || !scanHeader(b, &at, &len)) return out;
    size_t each = (size_t)fill + len + 1u;
    out.size = b->size + (size_t)extra * each;
    out.data = (uint8_t *)malloc(out.size);
    if (out.data == NULL) {
        out.size = 0;
        return out;
    }
    /* Everything but the end-of-image marker, the scans, then the marker. */
    size_t head = b->size - 2u;
    memcpy(out.data, b->data, head);
    uint8_t *w = out.data + head;
    for (int s = 0; s < extra; s++) {
        memset(w, 0xFF, (size_t)fill);
        w += fill;
        memcpy(w, b->data + at, len);
        w += len;
        *w++ = 0x00;
    }
    memcpy(w, b->data + head, 2u);
    return out;
}

/* Reads every cut-short copy of data, as a glTF's image and as a skin's
 * image file, with and without its pixels: refused or read, never more.
 * Each is copied to memory of its own length, so a read past its end
 * would be one past what was allocated. */
static int cutShort(const uint8_t *data, size_t size) {
    for (size_t n = 0; n < size; n++) {
        uint8_t *copy = (uint8_t *)malloc(n > 0 ? n : 1);
        UT_ASSERT(copy != NULL);
        memcpy(copy, data, n);
        UT_ASSERT(scene3dGltfJpegScans(copy, n) <= scene3dGltfJpegScans(data, size));
        Scene3dGltfImage image;
        const char *why = NULL;
        memset(&image, 0, sizeof image);
        if (scene3dGltfDecodeImage(copy, n, &image, true, &why)) {
            UT_ASSERT(image.width > 0 && image.rgba != NULL);
        } else {
            UT_ASSERT(image.rgba == NULL && why != NULL);
        }
        scene3dGltfImageFree(&image);
        (void)scene3dGltfDecodeImage(copy, n, &image, false, NULL);
        scene3dGltfImageFree(&image);
        free(copy);
    }
    return 0;
}

/* An ordinary baseline JPEG and a progressive one: counted and read. */
int run_scene3d_jpeg_scans_ordinary(void) {
    JpegBytes b = baselineJpeg(32);
    Scene3dGltfImage image;
    const char *why = NULL;
    UT_ASSERT(b.data != NULL);
    UT_ASSERT(scene3dGltfJpegScans(b.data, b.size) == 1);
    memset(&image, 0, sizeof image);
    UT_ASSERT(scene3dGltfDecodeImage(b.data, b.size, &image, true, &why));
    UT_ASSERT(image.width == 32 && image.height == 32 && image.rgba != NULL);
    scene3dGltfImageFree(&image);

    UT_ASSERT(scene3dGltfJpegScans(kProgressive, sizeof kProgressive) == 10);
    UT_ASSERT(scene3dGltfDecodeImage(kProgressive, sizeof kProgressive, &image,
                                     true, &why));
    UT_ASSERT(image.width == 16 && image.height == 16 && image.rgba != NULL);
    scene3dGltfImageFree(&image);

    /* Nothing, and a lone 0xFF or 0xDA at either end, holds no scan. */
    static const uint8_t ends[] = {0xDA, 0x00, 0xFF};
    UT_ASSERT(scene3dGltfJpegScans(NULL, 10) == 0);
    UT_ASSERT(scene3dGltfJpegScans(ends, 0) == 0);
    UT_ASSERT(scene3dGltfJpegScans(ends, sizeof ends) == 0);
    free(b.data);
    return 0;
}

/* More scans than the limit, with or without fill bytes before each, is
 * refused before anything is decoded; the limit itself is not refused for
 * its scans. */
int run_scene3d_jpeg_scans_too_many(void) {
    JpegBytes b = baselineJpeg(32);
    UT_ASSERT(b.data != NULL);
    for (int fill = 0; fill <= 3; fill++) {
        JpegBytes over = withScans(&b, SCENE3D_GLTF_JPEG_SCANS_MAX, fill);
        JpegBytes at = withScans(&b, SCENE3D_GLTF_JPEG_SCANS_MAX - 1, fill);
        Scene3dGltfImage image;
        const char *why = NULL;
        UT_ASSERT(over.data != NULL && at.data != NULL);
        UT_ASSERT(scene3dGltfJpegScans(over.data, over.size) ==
                  SCENE3D_GLTF_JPEG_SCANS_MAX + 1);
        UT_ASSERT(scene3dGltfJpegScans(at.data, at.size) ==
                  SCENE3D_GLTF_JPEG_SCANS_MAX);
        memset(&image, 0, sizeof image);
        UT_ASSERT(!scene3dGltfDecodeImage(over.data, over.size, &image, true,
                                          &why));
        UT_ASSERT(why != NULL && strstr(why, "too many scans") != NULL);
        UT_ASSERT(image.rgba == NULL && image.width == 0);
        /* Its header alone is refused the same. */
        why = NULL;
        UT_ASSERT(!scene3dGltfDecodeImage(over.data, over.size, &image, false,
                                          &why));
        UT_ASSERT(why != NULL && strstr(why, "too many scans") != NULL);
        why = NULL;
        if (!scene3dGltfDecodeImage(at.data, at.size, &image, true, &why)) {
            UT_ASSERT(why != NULL && strstr(why, "too many scans") == NULL);
        }
        scene3dGltfImageFree(&image);
        free(over.data);
        free(at.data);
    }
    free(b.data);
    return 0;
}

/* Every cut-short copy of a baseline, a progressive and a many-scan JPEG is
 * read or refused, and never counted at more scans than the whole. */
int run_scene3d_jpeg_scans_truncated(void) {
    JpegBytes b = baselineJpeg(16);
    UT_ASSERT(b.data != NULL);
    UT_ASSERT(cutShort(b.data, b.size) == 0);
    UT_ASSERT(cutShort(kProgressive, sizeof kProgressive) == 0);
    JpegBytes over = withScans(&b, SCENE3D_GLTF_JPEG_SCANS_MAX, 2);
    UT_ASSERT(over.data != NULL);
    UT_ASSERT(cutShort(over.data, over.size) == 0);
    free(over.data);
    free(b.data);
    return 0;
}
