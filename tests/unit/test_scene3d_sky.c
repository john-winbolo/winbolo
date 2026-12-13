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
 * The 3D view's sky as a skin gives it, with no GPU: the
 * [Scene3d] keys for the marks due north and due south and
 * the way round (skin_scene3d.c), what a look puts in a
 * frame (scene3d_look.c), where the marks and the light are,
 * and how a skin's images for the marks are read
 * (scene3d_skin.c).
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_skin.h"
#include "stb_image_write.h"

/* Every sky key: its field and, for a number, its range. */
static const struct {
    const char *key;
    size_t      offset;
    bool        colour;
    float       lo, hi;
} kSkyKeys[] = {
    { "NorthMark",      offsetof(SkinScene3d, northMark),      true, 0, 0 },
    { "SouthMark",      offsetof(SkinScene3d, southMark),      true, 0, 0 },
    { "NorthMarkSize",  offsetof(SkinScene3d, northMarkSize),  false,
      SKIN_SCENE3D_MARK_SIZE_MIN, SKIN_SCENE3D_MARK_SIZE_MAX },
    { "SouthMarkSize",  offsetof(SkinScene3d, southMarkSize),  false,
      SKIN_SCENE3D_MARK_SIZE_MIN, SKIN_SCENE3D_MARK_SIZE_MAX },
    { "NorthMarkGlow",  offsetof(SkinScene3d, northMarkGlow),  false,
      SKIN_SCENE3D_MARK_GLOW_MIN, SKIN_SCENE3D_MARK_GLOW_MAX },
    { "SouthMarkGlow",  offsetof(SkinScene3d, southMarkGlow),  false,
      SKIN_SCENE3D_MARK_GLOW_MIN, SKIN_SCENE3D_MARK_GLOW_MAX },
    { "SkyMarkHeight",  offsetof(SkinScene3d, skyMarkHeight),  false,
      SKIN_SCENE3D_MARK_HEIGHT_MIN, SKIN_SCENE3D_MARK_HEIGHT_MAX },
    { "NorthMarkHeight", offsetof(SkinScene3d, northMarkHeight), false,
      SKIN_SCENE3D_MARK_HEIGHT_MIN, SKIN_SCENE3D_MARK_HEIGHT_MAX },
    { "SouthMarkHeight", offsetof(SkinScene3d, southMarkHeight), false,
      SKIN_SCENE3D_MARK_HEIGHT_MIN, SKIN_SCENE3D_MARK_HEIGHT_MAX },
    { "SkyBrightening", offsetof(SkinScene3d, skyBrightening), false,
      SKIN_SCENE3D_BRIGHTENING_MIN, SKIN_SCENE3D_BRIGHTENING_MAX },
    { "CloudsEast",     offsetof(SkinScene3d, cloudsEast),     false,
      SKIN_SCENE3D_CLOUDS_EAST_MIN, SKIN_SCENE3D_CLOUDS_EAST_MAX },
    { "CloudsSouth",    offsetof(SkinScene3d, cloudsSouth),    false,
      SKIN_SCENE3D_CLOUDS_SOUTH_MIN, SKIN_SCENE3D_CLOUDS_SOUTH_MAX },
    { "SunBearing",     offsetof(SkinScene3d, sunBearing),     false,
      SKIN_SCENE3D_SUN_BEARING_MIN, SKIN_SCENE3D_SUN_BEARING_MAX },
};
#define SKY_KEYS (int)(sizeof(kSkyKeys) / sizeof(kSkyKeys[0]))

static float numberAt(const SkinScene3d *s, int i) {
    return *(const float *)(const void *)((const char *)s +
                                          kSkyKeys[i].offset);
}

static int32_t colourAt(const SkinScene3d *s, int i) {
    return *(const int32_t *)(const void *)((const char *)s +
                                            kSkyKeys[i].offset);
}

/* Each key read, held to its range at both ends, and absent until named;
 * a value that does not read leaves its key as it was, one key at a time. */
int run_scene3d_sky_keys(void) {
    SkinScene3d s;
    int i;

    skinScene3dClear(&s);
    for (i = 0; i < SKY_KEYS; i++) {
        if (kSkyKeys[i].colour) {
            UT_ASSERT(colourAt(&s, i) == SKIN_COLOUR_NONE);
        } else {
            UT_ASSERT(numberAt(&s, i) == SKIN_NUMBER_NONE);
            /* Every range is above "absent", so its low end can be set. */
            UT_ASSERT(SKIN_NUMBER_SET(kSkyKeys[i].lo));
        }
    }

    for (i = 0; i < SKY_KEYS; i++) {
        const char *key = kSkyKeys[i].key;
        char text[256];
        skinScene3dClear(&s);
        if (kSkyKeys[i].colour) {
            snprintf(text, sizeof(text), "[Scene3d]\n%s=#1a2b3c\n", key);
            skinScene3dParseIni(text, strlen(text), &s);
            UT_ASSERT_MSG(colourAt(&s, i) == 0x1a2b3c, "%s is %06x", key,
                          (unsigned)colourAt(&s, i));
            UT_ASSERT(skinScene3dCount(&s) == 1);
            /* Not a colour: left as it was. */
            UT_ASSERT(skinScene3dApplyKey(&s, key, "pink"));
            UT_ASSERT(skinScene3dApplyKey(&s, key, "#12345"));
            UT_ASSERT(skinScene3dApplyKey(&s, key, ""));
            UT_ASSERT_MSG(colourAt(&s, i) == 0x1a2b3c,
                          "%s changed by a bad value", key);
        } else {
            float lo = kSkyKeys[i].lo, hi = kSkyKeys[i].hi;
            float mid = (lo + hi) * 0.5f;
            snprintf(text, sizeof(text), "[Scene3d]\n%s = %g \n", key,
                     (double)mid);
            skinScene3dParseIni(text, strlen(text), &s);
            UT_ASSERT_MSG(fabsf(numberAt(&s, i) - mid) < 1e-5f, "%s is %f",
                          key, (double)numberAt(&s, i));
            UT_ASSERT(skinScene3dCount(&s) == 1);
            /* Held to its range at either end. */
            UT_ASSERT(skinScene3dApplyKey(&s, key, "1000"));
            UT_ASSERT_MSG(numberAt(&s, i) == hi, "%s=1000 gave %f", key,
                          (double)numberAt(&s, i));
            UT_ASSERT(skinScene3dApplyKey(&s, key, "-1000"));
            UT_ASSERT_MSG(numberAt(&s, i) == lo, "%s=-1000 gave %f", key,
                          (double)numberAt(&s, i));
            /* Not a number: left as it was. */
            UT_ASSERT(skinScene3dApplyKey(&s, key, "high"));
            UT_ASSERT(skinScene3dApplyKey(&s, key, "2x"));
            UT_ASSERT(skinScene3dApplyKey(&s, key, ""));
            UT_ASSERT(skinScene3dApplyKey(&s, key, "nan"));
            UT_ASSERT_MSG(numberAt(&s, i) == lo, "%s changed by a bad value",
                          key);
        }
    }

    /* Bad values among good ones are each passed over by themselves. */
    {
        static const char ini[] =
            "[Scene3d]\n"
            "NorthMark=#ffcc00\n"
            "SouthMark=moon\n"
            "NorthMarkSize=4\n"
            "SouthMarkSize=big\n"
            "NorthMarkGlow=0\n"          /* 0 is a value: no glow */
            "SouthMarkGlow=\n"
            "skymarkheight=8\n"          /* case */
            "SkyBrightening=0\n"         /* 0 is a value: turned off */
            "CloudsEast=0.5.5\n";
        skinScene3dParseIni(ini, sizeof(ini) - 1, &s);
        UT_ASSERT(s.northMark == 0xffcc00);
        UT_ASSERT(s.southMark == SKIN_COLOUR_NONE);
        UT_ASSERT(s.northMarkSize == 4.0f);
        UT_ASSERT(s.southMarkSize == SKIN_NUMBER_NONE);
        UT_ASSERT(s.northMarkGlow == 0.0f);
        UT_ASSERT(s.southMarkGlow == SKIN_NUMBER_NONE);
        UT_ASSERT(s.skyMarkHeight == 8.0f);
        UT_ASSERT(s.skyBrightening == 0.0f);
        UT_ASSERT(s.cloudsEast == SKIN_NUMBER_NONE);
        UT_ASSERT_MSG(skinScene3dCount(&s) == 5, "%d set, want 5",
                      skinScene3dCount(&s));
        /* Sun is still the light's colour, apart from the north mark. */
        UT_ASSERT(s.sun == SKIN_COLOUR_NONE);
    }
    return 0;
}

/* A look made from the keys: nothing named changes nothing in a frame; each
 * key sets its own flag and value alone; a section filled in by hand past
 * the ranges is held to them. */
/* The water's entries of a frame, which a look always sets (its built-in
 * values with no key): copied from src so the rest can be compared. */
static void takeLookWater(Scene3dGpuFrame *dst, const Scene3dGpuFrame *src) {
    dst->waterOpacity = src->waterOpacity;
    dst->waterAbsorption = src->waterAbsorption;
    dst->waterLevel = src->waterLevel;
    dst->seaDrop = src->seaDrop;
    memcpy(dst->waterAbyss, src->waterAbyss, sizeof dst->waterAbyss);
    dst->riverDirt = src->riverDirt;
    dst->riverAbsorption = src->riverAbsorption;
    dst->riverBedDepth = src->riverBedDepth;
    dst->riverOpacity = src->riverOpacity;
    dst->waterFlat = src->waterFlat;
    dst->waterUnblotched = src->waterUnblotched;
    dst->riverEdge = src->riverEdge;
    dst->riverBankDry = src->riverBankDry;
    dst->riverBankSteps = src->riverBankSteps;
    memcpy(dst->riverDirtDark, src->riverDirtDark, sizeof dst->riverDirtDark);
    memcpy(dst->riverDirtSpeck, src->riverDirtSpeck,
           sizeof dst->riverDirtSpeck);
    memcpy(dst->riverDirtBed, src->riverDirtBed, sizeof dst->riverDirtBed);
    memcpy(dst->riverDirtSeaBed, src->riverDirtSeaBed,
           sizeof dst->riverDirtSeaBed);
}

int run_scene3d_sky_look(void) {
    Scene3dLook look;
    Scene3dGpuFrame frame, before;
    SkinScene3d s;

    skinScene3dClear(&s);
    scene3dLookFromSkin(&look, &s);
    UT_ASSERT(scene3dLookIsBuiltIn(&look) && look.skyFlags == 0);
    memset(&before, 0, sizeof(before));
    before.markHeight = 7.0f;   /* a caller's own, kept without the key */
    frame = before;
    scene3dLookFrame(&look, &frame, 0.0f);
    takeLookWater(&before, &frame);
    UT_ASSERT(memcmp(&frame, &before, sizeof(frame)) == 0);

    /* One key alone. */
    s.southMarkGlow = 1.5f;
    scene3dLookFromSkin(&look, &s);
    UT_ASSERT(!scene3dLookIsBuiltIn(&look));
    UT_ASSERT(look.skyFlags == SCENE3D_SKY_SOUTH_GLOW);
    frame = before;
    scene3dLookFrame(&look, &frame, 0.0f);
    UT_ASSERT(frame.skyFlags == SCENE3D_SKY_SOUTH_GLOW);
    UT_ASSERT(frame.markGlow[SCENE3D_SKY_SOUTH] == 1.5f);
    UT_ASSERT(frame.markGlow[SCENE3D_SKY_NORTH] == 0.0f);
    UT_ASSERT(frame.markHeight == 7.0f);

    /* Every key. */
    s.northMark = 0xff8000;
    s.southMark = 0x0000ff;
    s.northMarkSize = 3.0f;
    s.southMarkSize = 6.0f;
    s.northMarkGlow = 0.0f;
    s.skyMarkHeight = 12.0f;
    s.skyBrightening = 0.0f;
    s.cloudsEast = 0.25f;
    scene3dLookFromSkin(&look, &s);
    frame = before;
    scene3dLookFrame(&look, &frame, 0.0f);
    UT_ASSERT(frame.skyFlags ==
              (SCENE3D_SKY_NORTH_COLOUR | SCENE3D_SKY_SOUTH_COLOUR |
               SCENE3D_SKY_NORTH_SIZE | SCENE3D_SKY_SOUTH_SIZE |
               SCENE3D_SKY_NORTH_GLOW | SCENE3D_SKY_SOUTH_GLOW |
               SCENE3D_SKY_HEIGHT | SCENE3D_SKY_BRIGHTENING |
               SCENE3D_SKY_CLOUDS_EAST));
    UT_ASSERT(frame.markColour[0][0] == 1.0f &&
              frame.markColour[0][1] == 0x80 / 255.0f &&
              frame.markColour[0][2] == 0.0f);
    UT_ASSERT(frame.markColour[1][2] == 1.0f && frame.markColour[1][0] == 0.0f);
    UT_ASSERT(frame.markSize[0] == 3.0f && frame.markSize[1] == 6.0f);
    UT_ASSERT(frame.markGlow[0] == 0.0f && frame.markGlow[1] == 1.5f);
    UT_ASSERT(frame.markHeight == 12.0f);
    UT_ASSERT(frame.skyBrightening == 0.0f);
    UT_ASSERT(frame.cloudsEast == 0.25f);
    /* None of it touches the light or the rest of the frame. */
    UT_ASSERT(frame.lightColour[0] == 0.0f && frame.flags == 0);

    /* Past the ranges, filled in by hand. */
    skinScene3dClear(&s);
    s.northMarkSize = 99.0f;
    s.southMarkSize = 0.01f;
    s.skyMarkHeight = 89.0f;
    s.skyBrightening = 3.0f;
    s.cloudsEast = 7.0f;
    s.northMarkGlow = 50.0f;
    scene3dLookFromSkin(&look, &s);
    UT_ASSERT(look.markSize[0] == SKIN_SCENE3D_MARK_SIZE_MAX);
    UT_ASSERT(look.markSize[1] == SKIN_SCENE3D_MARK_SIZE_MIN);
    UT_ASSERT(look.markHeight == SKIN_SCENE3D_MARK_HEIGHT_MAX);
    UT_ASSERT(look.skyBrightening == SKIN_SCENE3D_BRIGHTENING_MAX);
    UT_ASSERT(look.cloudsEast == SKIN_SCENE3D_CLOUDS_EAST_MAX);
    UT_ASSERT(look.markGlow[0] == SKIN_SCENE3D_MARK_GLOW_MAX);

    /* The built-ins the drawer uses sit inside the ranges a skin may give. */
    UT_ASSERT(SCENE3D_SKY_BUILT_IN_HEIGHT >= SKIN_SCENE3D_MARK_HEIGHT_MIN &&
              SCENE3D_SKY_BUILT_IN_HEIGHT <= SKIN_SCENE3D_MARK_HEIGHT_MAX);
    UT_ASSERT(SCENE3D_SKY_BUILT_IN_NORTH_SIZE >= SKIN_SCENE3D_MARK_SIZE_MIN &&
              SCENE3D_SKY_BUILT_IN_SOUTH_SIZE <= SKIN_SCENE3D_MARK_SIZE_MAX);
    UT_ASSERT(SCENE3D_SKY_BUILT_IN_BRIGHTENING > 0.0f &&
              SCENE3D_SKY_BUILT_IN_BRIGHTENING <= SKIN_SCENE3D_BRIGHTENING_MAX);
    UT_ASSERT(SCENE3D_SKY_BUILT_IN_CLOUDS_EAST > 0.0f &&
              SCENE3D_SKY_BUILT_IN_CLOUDS_EAST <= SKIN_SCENE3D_CLOUDS_EAST_MAX);
    return 0;
}

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static bool near1(float a, float b) {
    return fabsf(a - b) < 1e-5f;
}

/* The marks are due north and due south at their height, whatever the
 * height, each with an upright face square to the way to it; the light
 * comes from its bearing at the height it is given. North is -z, east +x. */
int run_scene3d_sky_marks(void) {
    static const float kHeights[] = { 1.0f, 2.6f, 12.0f, 25.0f };
    size_t k;
    for (k = 0; k < sizeof(kHeights) / sizeof(kHeights[0]); k++) {
        float h = kHeights[k] * 0.017453292519943295f;
        float way[3], right[3], up[3];
        int m;
        for (m = 0; m < 2; m++) {
            float north = m == SCENE3D_SKY_NORTH ? 1.0f : -1.0f;
            scene3dLookSkyMarkWay(m, kHeights[k], way, right, up);
            /* Due north or south: no east or west in it at all. */
            UT_ASSERT(way[0] == 0.0f);
            UT_ASSERT(near1(-way[2], north * cosf(h)));
            UT_ASSERT(near1(way[1], sinf(h)));
            UT_ASSERT(near1(dot3(way, way), 1.0f));
            /* Upright: right is level, up leans no way but back. */
            UT_ASSERT(right[1] == 0.0f && up[0] == 0.0f && up[1] > 0.0f);
            UT_ASSERT(near1(dot3(right, right), 1.0f) &&
                      near1(dot3(up, up), 1.0f));
            UT_ASSERT(near1(dot3(right, way), 0.0f) &&
                      near1(dot3(up, way), 0.0f) &&
                      near1(dot3(up, right), 0.0f));
            /* Right as an eye facing it sees it: east facing north, west
             * facing south. */
            UT_ASSERT(right[0] == north);
        }
    }

    /* The light: from its bearing, travelling away from it, at the height
     * it is given whatever the bearing. */
    {
        float l[3];
        scene3dLookLightDir(SCENE3D_LIGHT_BEARING, 0.6f, 0.8f, l);
        /* Coming from the north west: travelling south and east. */
        UT_ASSERT(l[0] > 0.0f && l[2] > 0.0f && l[1] == -0.8f);
        UT_ASSERT(near1(l[0] * l[0] + l[2] * l[2], 0.36f));
        /* Its bearing is on the north side, as the sun's mark is. */
        UT_ASSERT(SCENE3D_LIGHT_BEARING > 270.0f ||
                  SCENE3D_LIGHT_BEARING < 90.0f);
        /* Due north: straight south. */
        scene3dLookLightDir(0.0f, 1.0f, 1.0f, l);
        UT_ASSERT(near1(l[0], 0.0f) && near1(l[2], 1.0f));
        /* Due east: straight west. */
        scene3dLookLightDir(90.0f, 1.0f, 1.0f, l);
        UT_ASSERT(near1(l[0], -1.0f) && near1(l[2], 0.0f));
        /* The view's old light from the south west comes back from 215. */
        scene3dLookLightDir(215.0f, 0.6103278f, 0.8f, l);
        UT_ASSERT(fabsf(l[0] - 0.35f) < 1e-4f && fabsf(l[2] + 0.5f) < 1e-4f);
    }
    return 0;
}

/* ---- a skin's images for the marks ---- */

typedef struct SkyFile {
    const char *name;
    uint8_t    *data;
    size_t      size;
} SkyFile;

typedef struct SkySkin {
    SkyFile files[4];
    int     count;
    char    asked[8][64];
    int     askedCount;
    char    used[4][64];
    int     usedCount;
    char    refused[4][64];
    char    why[4][128];
    int     refusedCount;
    int     remarkCount;
} SkySkin;

static bool skyFetch(void *ctx, const char *name, uint8_t **data,
                     size_t *size) {
    SkySkin *f = (SkySkin *)ctx;
    int i;
    if (f->askedCount < 8) snprintf(f->asked[f->askedCount++], 64, "%s", name);
    for (i = 0; i < f->count; i++) {
        if (strcmp(f->files[i].name, name) != 0) continue;
        *data = (uint8_t *)malloc(f->files[i].size);
        if (*data == NULL) return false;
        memcpy(*data, f->files[i].data, f->files[i].size);
        *size = f->files[i].size;
        return true;
    }
    return false;
}

static void skyImage(void *ctx, const char *name, const char *reason) {
    SkySkin *f = (SkySkin *)ctx;
    if (reason == NULL) {
        if (f->usedCount < 4) snprintf(f->used[f->usedCount++], 64, "%s", name);
    } else if (f->refusedCount < 4) {
        snprintf(f->why[f->refusedCount], 128, "%s", reason);
        snprintf(f->refused[f->refusedCount++], 64, "%s", name);
    }
}

static void skyRemark(void *ctx, const char *name, const char *what) {
    SkySkin *f = (SkySkin *)ctx;
    (void)name;
    (void)what;
    f->remarkCount++;
}

typedef struct SkyEncoded {
    uint8_t *data;
    size_t   size;
} SkyEncoded;

static void skyPiece(void *ctx, void *data, int size) {
    SkyEncoded *e = (SkyEncoded *)ctx;
    uint8_t *grown = (uint8_t *)realloc(e->data, e->size + (size_t)size);
    if (grown == NULL) return;
    memcpy(grown + e->size, data, (size_t)size);
    e->data = grown;
    e->size += (size_t)size;
}

/* A PNG of width by height, clear at its edge and solid in its middle. */
static SkyEncoded skyPng(int width, int height) {
    SkyEncoded e = { NULL, 0 };
    uint8_t *pixels = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    int x, y;
    if (pixels == NULL) return e;
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            uint8_t *p = &pixels[((size_t)y * (size_t)width + (size_t)x) * 4u];
            bool inside = x > width / 4 && x < width * 3 / 4 &&
                          y > height / 4 && y < height * 3 / 4;
            p[0] = 250;
            p[1] = 200;
            p[2] = 40;
            p[3] = inside ? 255 : 0;
        }
    }
    stbi_write_png_to_func(skyPiece, &e, width, height, 4, pixels, width * 4);
    free(pixels);
    return e;
}

/* The two names, an image taken with its alpha, a big one halved with a
 * remark, a refused one falling back to the built-in mark with the reason
 * told, a missing one asked for and not told of, and no provider having
 * none. */
int run_scene3d_sky_images(void) {
    Scene3dSkin *skin = scene3dSkinCreate();
    Scene3dSkinProvider p;
    Scene3dSkinSky sky;
    SkySkin fake;
    SkyEncoded good = skyPng(64, 64);
    SkyEncoded big = skyPng(1024, 1024);
    SkyEncoded wide = skyPng(64, 32);
    static uint8_t junk[40] = { 9, 8, 7 };
    int rc = 0;

    UT_ASSERT(skin != NULL && good.data != NULL && big.data != NULL &&
              wide.data != NULL);
    UT_ASSERT(strcmp(scene3dSkinSkyName(SCENE3D_SKY_NORTH),
                     "3d/sky_north.png") == 0);
    UT_ASSERT(strcmp(scene3dSkinSkyName(SCENE3D_SKY_SOUTH),
                     "3d/sky_south.png") == 0);
    UT_ASSERT(scene3dSkinSkyName(2) == NULL && scene3dSkinSkyName(-1) == NULL);

    /* No provider: none. */
    UT_ASSERT(!scene3dSkinSkyImage(skin, SCENE3D_SKY_NORTH, &sky));
    UT_ASSERT(sky.rgba == NULL && sky.side == 0);
    UT_ASSERT(!scene3dSkinSkyImage(NULL, SCENE3D_SKY_NORTH, &sky));

    memset(&fake, 0, sizeof(fake));
    fake.files[0].name = "3d/sky_north.png";
    fake.files[0].data = good.data;
    fake.files[0].size = good.size;
    fake.count = 1;
    memset(&p, 0, sizeof(p));
    p.fetch = skyFetch;
    p.image = skyImage;
    p.remark = skyRemark;
    p.ctx = &fake;
    scene3dSkinSetProvider(skin, &p);

    /* Taken as it is, see-through edge and all. */
    UT_ASSERT(scene3dSkinSkyImage(skin, SCENE3D_SKY_NORTH, &sky));
    UT_ASSERT(sky.side == 64 && sky.rgba != NULL);
    UT_ASSERT(sky.rgba[3] == 0);
    UT_ASSERT(sky.rgba[(32 * 64 + 32) * 4 + 3] == 255 &&
              sky.rgba[(32 * 64 + 32) * 4] == 250);
    scene3dSkinSkyFree(&sky);
    UT_ASSERT(sky.rgba == NULL && sky.side == 0);
    UT_ASSERT(fake.usedCount == 1 && strcmp(fake.used[0], "3d/sky_north.png") == 0);
    UT_ASSERT(fake.refusedCount == 0 && fake.remarkCount == 0);

    /* None for the south: asked for by its name, and nothing told. */
    UT_ASSERT(!scene3dSkinSkyImage(skin, SCENE3D_SKY_SOUTH, &sky));
    UT_ASSERT(sky.rgba == NULL);
    UT_ASSERT(strcmp(fake.asked[fake.askedCount - 1], "3d/sky_south.png") == 0);
    UT_ASSERT(fake.refusedCount == 0);

    /* Big: halved to the most drawn, with a remark. */
    fake.files[1].name = "3d/sky_south.png";
    fake.files[1].data = big.data;
    fake.files[1].size = big.size;
    fake.count = 2;
    UT_ASSERT(scene3dSkinSkyImage(skin, SCENE3D_SKY_SOUTH, &sky));
    UT_ASSERT(sky.side == SCENE3D_SKIN_SKY_SIDE_MAX);
    UT_ASSERT(fake.remarkCount == 1);
    scene3dSkinSkyFree(&sky);

    /* Refused, with why: not square, and not an image. Each falls back to
     * the built-in mark. */
    fake.files[1].data = wide.data;
    fake.files[1].size = wide.size;
    UT_ASSERT(!scene3dSkinSkyImage(skin, SCENE3D_SKY_SOUTH, &sky));
    UT_ASSERT(sky.rgba == NULL && sky.side == 0);
    UT_ASSERT(fake.refusedCount == 1 &&
              strcmp(fake.refused[0], "3d/sky_south.png") == 0);
    UT_ASSERT(strstr(fake.why[0], "square") != NULL);
    fake.files[1].data = junk;
    fake.files[1].size = sizeof(junk);
    UT_ASSERT(!scene3dSkinSkyImage(skin, SCENE3D_SKY_SOUTH, &sky));
    UT_ASSERT(fake.refusedCount == 2 && fake.why[1][0] != '\0');
    /* The north's is still taken. */
    UT_ASSERT(scene3dSkinSkyImage(skin, SCENE3D_SKY_NORTH, &sky));
    scene3dSkinSkyFree(&sky);

    scene3dSkinDestroy(skin);
    free(good.data);
    free(big.data);
    free(wide.data);
    return rc;
}

/* The black of a player waiting to come back: the frame keeps no light, no
 * haze and no sky, a skin's sky included, so nothing but black is drawn. */
int run_scene3d_sky_blackout(void) {
    Scene3dLook look;
    Scene3dGpuFrame frame;
    SkinScene3d s;
    int i;

    skinScene3dClear(&s);
    s.skyTop = 0x4080c0;
    s.skyHorizon = 0xa0b0c0;
    s.clouds = 0xffffff;
    s.farSea = 0x204060;
    scene3dLookFromSkin(&look, &s);
    memset(&frame, 0, sizeof(frame));
    for (i = 0; i < 3; i++) {
        frame.clearColour[i] = 0.6f;
        frame.fogColour[i] = 0.6f;
        frame.lightColour[i] = 1.0f;
        frame.ambient[i] = 0.4f;
    }
    frame.clouds = 0.8f;
    frame.cloudsOverhead = 0.5f;
    scene3dLookFrame(&look, &frame, 0.0f);
    UT_ASSERT(frame.flags & SCENE3D_FRAME_SKY_TOP);
    UT_ASSERT(frame.flags & SCENE3D_FRAME_FAR_SEA);

    scene3dLookBlackout(&frame);
    UT_ASSERT(frame.flags & SCENE3D_FRAME_NO_SKY);
    UT_ASSERT(frame.flags & SCENE3D_FRAME_NO_CLOUDS);
    UT_ASSERT(!(frame.flags & (SCENE3D_FRAME_SKY_TOP |
                               SCENE3D_FRAME_SKY_HORIZON |
                               SCENE3D_FRAME_CLOUD_COLOUR |
                               SCENE3D_FRAME_FAR_SEA)));
    for (i = 0; i < 3; i++) {
        UT_ASSERT(frame.clearColour[i] == 0.0f);
        UT_ASSERT(frame.fogColour[i] == 0.0f);
        UT_ASSERT(frame.lightColour[i] == 0.0f);
        UT_ASSERT(frame.ambient[i] == 0.0f);
    }
    UT_ASSERT(frame.clouds == 0.0f && frame.cloudsOverhead == 0.0f);
    scene3dLookBlackout(NULL);
    return 0;
}
