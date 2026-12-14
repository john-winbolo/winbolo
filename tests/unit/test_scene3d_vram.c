/*
 * The 3D view's count of the video memory it asks for
 * (src/gui/sdl3/scene3d/scene3d_vram.c): a texture's bytes by format, mip
 * levels, layers and samples; resources made and released keeping the
 * count balanced by kind; the peaks; and the render targets of one window
 * size worked out by hand against what the count makes of the same
 * textures.
 */

#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "scene3d/scene3d_vram.h"
#include "test_harness.h"

int run_scene3d_vram_texture_bytes(void) {
    const SDL_GPUTextureType t2d = SDL_GPU_TEXTURETYPE_2D;
    const SDL_GPUTextureFormat rgba8 = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    const SDL_GPUSampleCount one = SDL_GPU_SAMPLECOUNT_1;

    /* One level: width x height x 4. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 256, 256, 1, 1, one) ==
              256u * 256u * 4u);
    /* Every level down to 1x1: 4 x (65536 + 16384 + ... + 1). */
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 256, 256, 1, 9, one) ==
              4u * 87381u);
    /* A side that runs out first stays at 1: 8x2 with 4 levels is
     * 8x2, 4x1, 2x1, 1x1. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 8, 2, 1, 4, one) ==
              4u * (16u + 4u + 2u + 1u));
    /* Levels of 0 is taken as 1, a layer count of 0 as 1. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 16, 16, 0, 0, one) ==
              16u * 16u * 4u);
    /* An array: each layer has every level. */
    UT_ASSERT(scene3dVramTextureBytes(SDL_GPU_TEXTURETYPE_2D_ARRAY, rgba8, 64,
                                      64, 5, 7, one) ==
              5ull * 4u * (4096u + 1024u + 256u + 64u + 16u + 4u + 1u));
    /* A volume halves its depth with each level too: 16^3 then 8^3. */
    UT_ASSERT(scene3dVramTextureBytes(SDL_GPU_TEXTURETYPE_3D, rgba8, 16, 16,
                                      16, 2, one) ==
              4u * (4096u + 512u));
    /* Samples multiply the whole. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 100, 50, 1, 1,
                                      SDL_GPU_SAMPLECOUNT_4) ==
              4u * 100u * 50u * 4u);
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 100, 50, 1, 1,
                                      SDL_GPU_SAMPLECOUNT_8) ==
              8u * 100u * 50u * 4u);
    UT_ASSERT(scene3dVramSampleNumber(SDL_GPU_SAMPLECOUNT_2) == 2);
    /* Other formats, from the table. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                      10, 10, 1, 1, one) == 800u);
    UT_ASSERT(scene3dVramTextureBytes(t2d, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, 10,
                                      10, 1, 1, one) == 400u);
    UT_ASSERT(scene3dVramTextureBytes(t2d, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, 10,
                                      10, 1, 1, one) == 400u);
    UT_ASSERT(scene3dVramTextureBytes(t2d, SDL_GPU_TEXTUREFORMAT_D16_UNORM, 10,
                                      10, 1, 1, one) == 200u);
    /* A block-compressed format rounds up to whole 4x4 blocks: 6x6 is 2x2
     * blocks of 8 bytes, its 3x3 level one block, its 1x1 level one. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM,
                                      6, 6, 1, 3, one) == 32u + 8u + 8u);
    /* Nothing for no size or a format not in the table. */
    UT_ASSERT(scene3dVramTextureBytes(t2d, rgba8, 0, 16, 1, 1, one) == 0);
    UT_ASSERT(scene3dVramTextureBytes(t2d, SDL_GPU_TEXTUREFORMAT_INVALID, 16,
                                      16, 1, 1, one) == 0);
    UT_ASSERT(scene3dVramTextureBytes(t2d, (SDL_GPUTextureFormat)100000, 16,
                                      16, 1, 1, one) == 0);
    /* Past 4 GB without wrapping: 2048 layers of 1024x1024 RGBA. */
    UT_ASSERT(scene3dVramTextureBytes(SDL_GPU_TEXTURETYPE_2D_ARRAY, rgba8,
                                      1024, 1024, 2048, 1, one) ==
              2048ull * 1024ull * 1024ull * 4ull);
    /* The record form reads the same fields. */
    SDL_GPUTextureCreateInfo info;
    memset(&info, 0, sizeof info);
    info.type = t2d;
    info.format = rgba8;
    info.width = 32;
    info.height = 16;
    info.layer_count_or_depth = 1;
    info.num_levels = 2;
    info.sample_count = SDL_GPU_SAMPLECOUNT_2;
    UT_ASSERT(scene3dVramTextureInfoBytes(&info) == 2u * 4u * (512u + 128u));
    UT_ASSERT(scene3dVramTextureInfoBytes(NULL) == 0);
    return 0;
}

/* Every format there is has a size in the table, so no texture is counted
 * as nothing; the ones the 3D view makes have the size their layout gives;
 * and the table is the whole of it: SDL's own size functions, which stop
 * the program on a format they do not know, are never asked. */
int run_scene3d_vram_formats(void) {
    /* Every format from the first after INVALID to the last SDL 3.4 has. */
    for (int f = (int)SDL_GPU_TEXTUREFORMAT_A8_UNORM;
         f <= (int)SDL_GPU_TEXTUREFORMAT_ASTC_12x12_FLOAT; f++) {
        uint32_t bw = 0, bh = 0;
        uint32_t bytes = scene3dVramFormatBlock((SDL_GPUTextureFormat)f, &bw, &bh);
        UT_ASSERT_MSG(bytes > 0 && bw >= 1 && bh >= 1, "format %d", f);
        UT_ASSERT_MSG(scene3dVramTextureBytes(SDL_GPU_TEXTURETYPE_2D,
                                              (SDL_GPUTextureFormat)f, 37, 19,
                                              1, 3, SDL_GPU_SAMPLECOUNT_1) > 0,
                      "format %d", f);
    }
    UT_ASSERT(scene3dVramFormatBlock(SDL_GPU_TEXTUREFORMAT_INVALID, NULL, NULL) == 0);
    UT_ASSERT(scene3dVramFormatBlock((SDL_GPUTextureFormat)-1, NULL, NULL) == 0);

    /* The formats scene3d_gpu.c makes textures in, and their sizes a
     * pixel: the colour images and targets (SCENE3D_COLOUR_FORMAT), the
     * bright image, glow and soft images (SCENE3D_BRIGHT_FORMAT), the
     * distances (SCENE3D_DISTANCE_FORMAT), the flood map, the depth
     * targets (D32_FLOAT, or D24_UNORM where that cannot be had) and the
     * shadow maps (D32_FLOAT, else D16_UNORM). */
    static const struct { SDL_GPUTextureFormat f; uint32_t bytes; } used[] = {
        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,      4 },
        { SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,  8 },
        { SDL_GPU_TEXTUREFORMAT_R32_FLOAT,           4 },
        { SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, 16 },
        { SDL_GPU_TEXTUREFORMAT_D32_FLOAT,           4 },
        { SDL_GPU_TEXTUREFORMAT_D24_UNORM,           4 },
        { SDL_GPU_TEXTUREFORMAT_D16_UNORM,           2 },
    };
    for (size_t i = 0; i < sizeof used / sizeof used[0]; i++) {
        uint32_t bw = 0, bh = 0;
        UT_ASSERT(scene3dVramFormatBlock(used[i].f, &bw, &bh) == used[i].bytes);
        UT_ASSERT(bw == 1 && bh == 1);
        UT_ASSERT(scene3dVramTextureBytes(SDL_GPU_TEXTURETYPE_2D, used[i].f,
                                          1920, 1080, 1, 1,
                                          SDL_GPU_SAMPLECOUNT_4) ==
                  1920ull * 1080ull * used[i].bytes * 4ull);
    }
    /* Depth with stencil at the sizes drivers keep it at. */
    UT_ASSERT(scene3dVramFormatBlock(SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, NULL, NULL) == 4);
    UT_ASSERT(scene3dVramFormatBlock(SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, NULL, NULL) == 8);
    /* Compressed blocks. */
    uint32_t bw = 0, bh = 0;
    UT_ASSERT(scene3dVramFormatBlock(SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, &bw, &bh) == 16);
    UT_ASSERT(bw == 4 && bh == 4);
    UT_ASSERT(scene3dVramFormatBlock(SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM_SRGB, &bw, &bh) == 16);
    UT_ASSERT(bw == 10 && bh == 6);
    /* 21x13 in 10x6 blocks is 3x3 of them. */
    UT_ASSERT(scene3dVramTextureBytes(SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREFORMAT_ASTC_10x6_FLOAT, 21,
                                      13, 1, 1, SDL_GPU_SAMPLECOUNT_1) == 9u * 16u);
    return 0;
}

int run_scene3d_vram_balance(void) {
    static char handles[2000];
    Scene3dVramFigures f;
    scene3dVramClear();
    scene3dVramGet(&f);
    UT_ASSERT(f.total == 0 && f.peak == 0 && !scene3dVramShown(&f));
    UT_ASSERT(!scene3dVramShown(NULL));

    scene3dVramAdd(&handles[0], SCENE3D_VRAM_GROUND, 1000);
    scene3dVramAdd(&handles[1], SCENE3D_VRAM_MODELS, 300);
    scene3dVramAdd(&handles[2], SCENE3D_VRAM_MODELS, 200);
    scene3dVramAdd(NULL, SCENE3D_VRAM_SKIN, 999);      /* not counted */
    scene3dVramGet(&f);
    UT_ASSERT(f.total == 1500);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_GROUND] == 1000);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_MODELS] == 500);
    UT_ASSERT(f.count[SCENE3D_VRAM_MODELS] == 2);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_SKIN] == 0 && f.count[SCENE3D_VRAM_SKIN] == 0);
    UT_ASSERT(scene3dVramShown(&f));

    /* The same handle again replaces what it had. */
    scene3dVramAdd(&handles[1], SCENE3D_VRAM_SKIN, 50);
    scene3dVramGet(&f);
    UT_ASSERT(f.total == 1250);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_MODELS] == 200 && f.count[SCENE3D_VRAM_MODELS] == 1);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_SKIN] == 50 && f.count[SCENE3D_VRAM_SKIN] == 1);

    /* Releasing one not counted, or NULL, or one twice, changes nothing. */
    scene3dVramRemove(&handles[500]);
    scene3dVramRemove(NULL);
    scene3dVramRemove(&handles[2]);
    scene3dVramRemove(&handles[2]);
    scene3dVramGet(&f);
    UT_ASSERT(f.total == 1050);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_MODELS] == 0 && f.count[SCENE3D_VRAM_MODELS] == 0);
    /* The peak stays at the most there was; a kind out of range is Other. */
    UT_ASSERT(f.peak == 1500);
    scene3dVramAdd(&handles[3], (Scene3dVramKind)99, 7);
    scene3dVramGet(&f);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_OTHER] == 7);
    scene3dVramRemove(&handles[3]);

    /* Many made and released, in waves, past the table's first size and
     * through its removed entries, and every byte comes back off. */
    for (int wave = 0; wave < 3; wave++) {
        for (int i = 10; i < 2000; i++) {
            scene3dVramAdd(&handles[i], (Scene3dVramKind)(i % SCENE3D_VRAM_KINDS),
                           (uint64_t)i);
        }
        for (int i = 10; i < 2000; i += 2) scene3dVramRemove(&handles[i]);
        for (int i = 11; i < 2000; i += 2) scene3dVramRemove(&handles[i]);
    }
    scene3dVramGet(&f);
    UT_ASSERT(f.total == 1050);
    uint64_t sum = 0;
    uint32_t held = 0;
    for (int k = 0; k < SCENE3D_VRAM_KINDS; k++) {
        sum += f.bytes[k];
        held += f.count[k];
    }
    UT_ASSERT(sum == f.total);
    UT_ASSERT(held == 2);
    /* The peak saw every wave at its fullest: 1050 + 10 + ... + 1999. */
    UT_ASSERT(f.peak == 1050ull + (1999ull * 2000ull / 2ull - 45ull));

    /* The mark's peak starts again from the total now; the other does not. */
    scene3dVramMark();
    scene3dVramGet(&f);
    UT_ASSERT(f.markPeak == 1050 && f.peak > 1050);
    scene3dVramAdd(&handles[4], SCENE3D_VRAM_TARGETS, 400);
    scene3dVramRemove(&handles[4]);
    scene3dVramGet(&f);
    UT_ASSERT(f.markPeak == 1450 && f.total == 1050);

    scene3dVramRemove(&handles[0]);
    scene3dVramRemove(&handles[1]);
    scene3dVramGet(&f);
    UT_ASSERT(f.total == 0);
    for (int k = 0; k < SCENE3D_VRAM_KINDS; k++) {
        UT_ASSERT(f.bytes[k] == 0 && f.count[k] == 0);
    }
    UT_ASSERT(strcmp(scene3dVramKindName(SCENE3D_VRAM_SHADOW), "shadow maps") == 0);
    scene3dVramClear();
    return 0;
}

/* One texture of the render targets, counted as scene3dGpuTargetCreate
 * makes it. */
static void addTarget(char *handle, Scene3dVramKind kind,
                      SDL_GPUTextureFormat format, Uint32 w, Uint32 h,
                      SDL_GPUSampleCount samples) {
    SDL_GPUTextureCreateInfo info;
    memset(&info, 0, sizeof info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.width = w;
    info.height = h;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = samples;
    scene3dVramAdd(handle, kind, scene3dVramTextureInfoBytes(&info));
}

int run_scene3d_vram_targets(void) {
    /* A 1920x1080 picture with 4x multisampling and a finished frame, as
     * scene3dGpuTargetCreate and the frame's first scene3dGpuFrameBegin make
     * it (scene3d_gpu.c): the colour, the depth, the bright image and its
     * multisampled copy, and two each of the glow (a quarter the size),
     * crease (half) and wide glow (an eighth) images; and at ultra quality
     * the solid picture's distances and the full-float distances with their
     * multisampled copy. No multisampled colour: only a frame drawn straight
     * into the picture draws into one. */
    static char h[16];
    const SDL_GPUSampleCount x4 = SDL_GPU_SAMPLECOUNT_4;
    const SDL_GPUSampleCount x2 = SDL_GPU_SAMPLECOUNT_2;
    const SDL_GPUSampleCount x1 = SDL_GPU_SAMPLECOUNT_1;
    const SDL_GPUTextureFormat rgba8 = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    const SDL_GPUTextureFormat bright = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    const SDL_GPUTextureFormat d32 = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    scene3dVramClear();
    addTarget(&h[0], SCENE3D_VRAM_TARGETS, rgba8, 1920, 1080, x1);
    addTarget(&h[2], SCENE3D_VRAM_TARGETS, d32, 1920, 1080, x4);
    addTarget(&h[3], SCENE3D_VRAM_TARGETS, bright, 1920, 1080, x1);
    addTarget(&h[4], SCENE3D_VRAM_TARGETS, bright, 1920, 1080, x4);
    for (int i = 0; i < 2; i++) {
        addTarget(&h[5 + i], SCENE3D_VRAM_EFFECTS, bright, 480, 270, x1);
        addTarget(&h[7 + i], SCENE3D_VRAM_EFFECTS, bright, 960, 540, x1);
        addTarget(&h[9 + i], SCENE3D_VRAM_EFFECTS, bright, 240, 135, x1);
    }
    addTarget(&h[11], SCENE3D_VRAM_TARGETS, bright, 1920, 1080, x1);
    addTarget(&h[12], SCENE3D_VRAM_TARGETS, SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
              1920, 1080, x1);
    addTarget(&h[13], SCENE3D_VRAM_TARGETS, SDL_GPU_TEXTUREFORMAT_R32_FLOAT,
              1920, 1080, x4);

    /* By hand, in bytes: */
    const uint64_t px = 1920ull * 1080ull;           /* 2,073,600 */
    const uint64_t colour = px * 4;                  /*  8,294,400 */
    const uint64_t depth = px * 4 * 4;               /* 33,177,600 */
    const uint64_t brights = px * 8 + px * 8 * 4;    /* 82,944,000 */
    const uint64_t ultra = px * 8 + px * 4 + px * 4 * 4; /* 58,060,800 */
    const uint64_t glow = 2ull * 480 * 270 * 8;      /*  2,073,600 */
    const uint64_t creases = 2ull * 960 * 540 * 8;   /*  8,294,400 */
    const uint64_t wide = 2ull * 240 * 135 * 8;      /*    518,400 */
    UT_ASSERT(colour == 8294400ull);
    UT_ASSERT(depth == 33177600ull);
    UT_ASSERT(brights == 82944000ull);
    UT_ASSERT(ultra == 58060800ull);
    UT_ASSERT(glow + creases + wide == 10886400ull);

    Scene3dVramFigures f;
    scene3dVramGet(&f);
    UT_ASSERT_MSG(f.bytes[SCENE3D_VRAM_TARGETS] == colour + depth + brights + ultra,
                  "targets %llu", (unsigned long long)f.bytes[SCENE3D_VRAM_TARGETS]);
    UT_ASSERT(f.bytes[SCENE3D_VRAM_EFFECTS] == glow + creases + wide);
    /* 193,363,200 bytes in all: 184.4 MB. */
    UT_ASSERT(f.total == 193363200ull);
    UT_ASSERT(f.count[SCENE3D_VRAM_TARGETS] == 7 && f.count[SCENE3D_VRAM_EFFECTS] == 6);
    scene3dVramClear();

    /* The same picture at low quality, 2x multisampled and drawn straight
     * into the picture: the colour, its multisampled copy and the depth,
     * and none of the bright images. */
    addTarget(&h[0], SCENE3D_VRAM_TARGETS, rgba8, 1920, 1080, x1);
    addTarget(&h[1], SCENE3D_VRAM_TARGETS, rgba8, 1920, 1080, x2);
    addTarget(&h[2], SCENE3D_VRAM_TARGETS, d32, 1920, 1080, x2);
    scene3dVramGet(&f);
    /* 8,294,400 + 16,588,800 + 16,588,800 bytes: 39.6 MB. */
    UT_ASSERT(f.total == 41472000ull);
    UT_ASSERT(f.count[SCENE3D_VRAM_TARGETS] == 3 && f.count[SCENE3D_VRAM_EFFECTS] == 0);
    scene3dVramClear();
    return 0;
}
