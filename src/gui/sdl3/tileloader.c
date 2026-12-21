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
 * Name:          tileloader.c
 * Purpose:
 *   Builds the 496x176 RGBA32 sprite sheet from individual
 *   SVG/PNG files, falling back to skin.bmp cutouts.
 *********************************************************/

#include "tileloader.h"
#include "tilemap.h"
#include "skin_source.h"
/* Only tileLoaderBuildSheet reads this, to turn the player's Tile Detail
   setting into the TILE_DETAIL_* value the rest of the file works in. */
#include "gfx_settings.h"
#include "../tiles.h"

#include "platform_types.h"   /* BOLO_STATIC_ASSERT */

#include "../../common/wb_log.h"

#include "nanosvg.h"
#include "nanosvgrast.h"

#include "stb_image.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

/* SkinDensityInfo carries one byte per tilemap entry in a fixed array. */
BOLO_STATIC_ASSERT(TILE_MAP_COUNT <= SKIN_DENSITY_MAX_SPRITES,
                   tile_map_fits_skin_density_info);

/* The sheet scale cap is the largest skin density (see tileloader.h). */
BOLO_STATIC_ASSERT(TILE_ATLAS_MAX_SCALE == SKIN_DENSITY_MAX,
                   tile_atlas_cap_is_skin_density_max);

/* Up to the cap the sheet is built at the draw zoom itself. Above it, the
 * largest divisor of the zoom within the cap, so the sheet is magnified by a
 * whole number. A zoom above the cap with no such divisor (11, 13, 17, ...)
 * takes the cap: the 8x sheet magnified 11/8 keeps much more of the art than
 * the 1x sheet magnified 11 times. */
int tileLoaderAtlasScaleFor(int drawZoom) {
    if (drawZoom <= 1) return 1;
    if (drawZoom <= TILE_ATLAS_MAX_SCALE) return drawZoom;
    for (int s = TILE_ATLAS_MAX_SCALE; s > 1; s--) {
        if ((drawZoom % s) == 0) return s;
    }
    return TILE_ATLAS_MAX_SCALE;
}

/* HUD art: the menu indents, the status pane items, the gunsight, the
 * mouse square, the status tank icon, the transparent tank and the static
 * screen.  These are left out of the per-density coverage count, so a skin
 * that redraws every terrain tile but no HUD art still counts as covering a
 * density in full.  They keep a per-sprite max of their own either way. */
static bool isNonWorldSprite(const char *name) {
    static const char *hudPrefixes[] = {
        "indent",
        "status_",
        "gunsight",
        "mouse_square",
        "tank_icon",
        "tank_transparent",
        "static"
    };

    for (int i = 0; i < (int)(sizeof(hudPrefixes) / sizeof(hudPrefixes[0])); i++) {
        if (strncmp(name, hudPrefixes[i], strlen(hudPrefixes[i])) == 0) return true;
    }
    return false;
}

/* One little-endian signed 32-bit field of a BMP header, assembled a byte at
 * a time so neither the buffer's alignment nor the host's byte order
 * matters. */
static Sint32 readLE32(const unsigned char *p, size_t off) {
    Uint32 v = (Uint32)p[off]             | ((Uint32)p[off + 1] << 8) |
               ((Uint32)p[off + 2] << 16) | ((Uint32)p[off + 3] << 24);
    return (Sint32)v;
}

int tileLoaderSheetDensityFromBmp(const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    Sint32 w, h;
    long long absH;
    int d;

    /* 26 bytes covers the 14-byte file header plus the width and height of
     * the smallest DIB header that carries them as 32-bit fields. */
    if (p == NULL || len < 26) return 0;
    if (p[0] != 'B' || p[1] != 'M') return 0;

    w = readLE32(p, 18);
    h = readLE32(p, 22);
    /* A negative height is a top-down BMP; the row order says nothing about
     * how big the sheet is. */
    absH = h < 0 ? -(long long)h : (long long)h;

    if (w < TILE_FILE_X || (w % TILE_FILE_X) != 0) return 0;
    d = (int)(w / TILE_FILE_X);
    if (d < 1 || d > SKIN_DENSITY_MAX) return 0;
    if (absH != (long long)TILE_FILE_Y * d) return 0;
    return d;
}

void tileLoaderScanDensity(struct SkinSource *skin, SkinDensityInfo *out) {
    if (!out) return;

    SDL_memset(out, 0, sizeof(*out));
    out->spriteCount = (int)TILE_MAP_COUNT;

    /* Density 1 needs no files: the per-sprite chain bottoms out at the
       built-in assets, so every skin serves it in full. */
    out->coverage[1] = SKIN_DENSITY_COVER_ALL;
    out->highestAll  = 1;
    out->highestAny  = 1;
    for (int i = 0; i < out->spriteCount; i++) {
        out->spriteMax[i] = 1;
    }
    if (!skin) return;

    SkinInfo skinInfo;
    skinSourceReadIni(skin, &skinInfo);
    /* MaxPixelDensity=0 means unlimited, so an SVG counts at every density.
       A non-zero value is the author saying their vector art is not meant to
       be rasterized finer than that.  @Nx PNGs are never capped: shipping
       the file is the statement. */
    int svgCap = skinInfo.maxPixelDensity;

    /* A whole sheet drawn at N times the layout carries every sprite at N,
       so it counts as full coverage up to N before a single @Nx file is
       looked at.  Only the BMP header says how big the sheet is, so only
       the header is read: 26 bytes, whether the sheet is a file or a zip
       entry that would otherwise be inflated whole.  The per-sprite loop
       below stays pure index lookups. */
    static const char *sheetNames[] = { "tiles.bmp", "skin.bmp", "skin32.bmp" };
    int sheetDensity = 0;
    for (int i = 0; i < (int)(sizeof(sheetNames) / sizeof(sheetNames[0])); i++) {
        unsigned char head[26];
        size_t got = 0;
        if (!skinSourceReadHead(skin, sheetNames[i], head, sizeof(head), &got)) {
            continue;
        }
        sheetDensity = tileLoaderSheetDensityFromBmp(head, got);
        /* Bytes that are not a usable sheet do not settle the question: the
           build's own loader moves on to the next name as well, so stopping
           here would leave the scan naming a sheet the build never uses. */
        if (sheetDensity > 0) break;
    }
    if (sheetDensity >= 2) {
        for (int i = 0; i < out->spriteCount; i++) {
            out->spriteMax[i] = (unsigned char)sheetDensity;
        }
        out->highestAny = sheetDensity;
    }

    int worldTotal = 0;
    int worldHits[SKIN_DENSITY_MAX + 1];
    SDL_memset(worldHits, 0, sizeof(worldHits));

    /* Name-index lookups only.  skinSourceExists is O(1) for a directory and
       for an archive alike, so this loop costs no file I/O. */
    char nameBuf[SKIN_PATH_MAX];
    for (int i = 0; i < out->spriteCount; i++) {
        const char *name = gTileMap[i].name;
        bool isWorld = !isNonWorldSprite(name);
        if (isWorld) worldTotal++;

        SDL_snprintf(nameBuf, sizeof(nameBuf), "%s.svg", name);
        bool hasSvg = skinSourceExists(skin, nameBuf);

        for (int n = 2; n <= SKIN_DENSITY_MAX; n++) {
            bool has = hasSvg && (svgCap == 0 || n <= svgCap);
            if (!has) {
                SDL_snprintf(nameBuf, sizeof(nameBuf), "%s@%dx.png", name, n);
                has = skinSourceExists(skin, nameBuf);
            }
            if (!has) continue;

            if (out->spriteMax[i] < n) out->spriteMax[i] = (unsigned char)n;
            if (out->highestAny < n)   out->highestAny   = n;
            if (isWorld) worldHits[n]++;
        }
    }

    for (int n = 2; n <= SKIN_DENSITY_MAX; n++) {
        if (n <= sheetDensity) {
            /* The sheet covers this density for every sprite on its own. */
            out->coverage[n] = SKIN_DENSITY_COVER_ALL;
            out->highestAll  = n;
        } else if (worldTotal > 0 && worldHits[n] == worldTotal) {
            out->coverage[n] = SKIN_DENSITY_COVER_ALL;
            out->highestAll  = n;
        } else if (worldHits[n] > 0) {
            out->coverage[n] = SKIN_DENSITY_COVER_SOME;
        }
    }
}

/* One-entry scan cache, keyed on the source's serial rather than its
   address.  skinSetActive closes one source and opens the next, and the
   allocator is free to give the new one the old one's block; a pointer key
   would then hand the new skin the old skin's scan.  Serials are never
   reused.  The valid flag is what makes a NULL skin (serial 0) a real key
   rather than "not scanned yet". */
static uint64_t        s_densitySerial = 0;
static SkinDensityInfo s_densityInfo;
static bool            s_densityValid  = false;

const SkinDensityInfo *tileLoaderGetDensityInfo(struct SkinSource *skin) {
    uint64_t serial = skinSourceSerial(skin);
    if (!s_densityValid || s_densitySerial != serial) {
        tileLoaderScanDensity(skin, &s_densityInfo);
        s_densitySerial = serial;
        s_densityValid  = true;
    }
    return &s_densityInfo;
}

int tileLoaderPickDensity(const SkinDensityInfo *info, int spriteIndex,
                          int mode, int scale) {
    int density;

    if (!info || scale < 1 ||
        spriteIndex < 0 || spriteIndex >= SKIN_DENSITY_MAX_SPRITES) {
        return 1;
    }

    if (mode == TILE_DETAIL_MATCH_ZOOM) {
        /* One density for the whole sheet, so the sprite does not matter. */
        density = info->highestAll < scale ? info->highestAll : scale;
    } else if (mode == TILE_DETAIL_HIGH) {
        density = info->spriteMax[spriteIndex];
    } else {
        return 1;   /* Classic, and anything unrecognised */
    }
    return density < 1 ? 1 : density;
}

/* Copy RGBA pixel data into the sheet surface at (dstX, dstY). */
static void blitRGBA(SDL_Surface *sheet, int dstX, int dstY,
                     int w, int h, const unsigned char *pixels) {
    if (!pixels) return;
    unsigned char *dst = (unsigned char *)sheet->pixels;
    int pitch = sheet->pitch;
    for (int row = 0; row < h; row++) {
        if (dstY + row < 0 || dstY + row >= sheet->h) continue;
        const unsigned char *src = pixels + row * w * 4;
        unsigned char *dstRow = dst + (dstY + row) * pitch + dstX * 4;
        for (int col = 0; col < w; col++) {
            if (dstX + col < 0 || dstX + col >= sheet->w) continue;
            dstRow[col * 4 + 0] = src[col * 4 + 0];
            dstRow[col * 4 + 1] = src[col * 4 + 1];
            dstRow[col * 4 + 2] = src[col * 4 + 2];
            dstRow[col * 4 + 3] = src[col * 4 + 3];
        }
    }
}

/* Copy one slot's RGBA pixels back out of the sheet surface.  The sheet is
 * plain RGBA32 memory built by this file, so the slot already holds the
 * final scaled sprite and nothing needs reloading. */
static void readSheetRGBA(const SDL_Surface *sheet, int srcX, int srcY,
                          int w, int h, unsigned char *pixels) {
    if (!pixels) return;
    const unsigned char *src = (const unsigned char *)sheet->pixels;
    int pitch = sheet->pitch;
    SDL_memset(pixels, 0, (size_t)(w * h * 4));
    for (int row = 0; row < h; row++) {
        if (srcY + row < 0 || srcY + row >= sheet->h) continue;
        const unsigned char *srcRow = src + (srcY + row) * pitch + srcX * 4;
        unsigned char *dstRow = pixels + row * w * 4;
        for (int col = 0; col < w; col++) {
            if (srcX + col < 0 || srcX + col >= sheet->w) continue;
            dstRow[col * 4 + 0] = srcRow[col * 4 + 0];
            dstRow[col * 4 + 1] = srcRow[col * 4 + 1];
            dstRow[col * 4 + 2] = srcRow[col * 4 + 2];
            dstRow[col * 4 + 3] = srcRow[col * 4 + 3];
        }
    }
}

/* Rotate a square RGBA sprite about its centre.  Every destination pixel's
 * centre is turned back by the angle to find where it came from, and that
 * point is read from the four texels around it.  A source point outside the
 * sprite leaves the destination pixel fully transparent.
 *
 * The four texels are weighted by alpha as well as by distance: the colour
 * is sum(weight * alpha * rgb) divided by sum(weight * alpha), so a fully
 * transparent texel contributes no colour at all.  Plain bilinear would drag
 * the colour of transparent texels into the sprite's edges, and the sheet's
 * colour-keyed pixels keep their green after the conversion to RGBA — that
 * produced visible green fringing here once already.  Do not simplify this
 * back to a straight four-way average. */
static void rotateRGBA(const unsigned char *src, unsigned char *dst,
                       int size, float degrees) {
    const float rad = degrees * 3.14159265358979323846f / 180.0f;
    const float cs = SDL_cosf(rad);
    const float sn = SDL_sinf(rad);
    const float centre = (float)size * 0.5f;

    SDL_memset(dst, 0, (size_t)(size * size * 4));

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            /* This pixel's centre relative to the sprite centre, turned back
               by the angle.  y grows downward, so a positive angle here is a
               clockwise turn on screen. */
            float dx = (float)x + 0.5f - centre;
            float dy = (float)y + 0.5f - centre;
            float sx = ( cs * dx + sn * dy) + centre - 0.5f;
            float sy = (-sn * dx + cs * dy) + centre - 0.5f;

            /* No texel can reach this far out, so the pixel stays clear. */
            if (sx <= -1.0f || sx >= (float)size ||
                sy <= -1.0f || sy >= (float)size) {
                continue;
            }

            int x0 = (int)SDL_floorf(sx);
            int y0 = (int)SDL_floorf(sy);
            float fx = sx - (float)x0;
            float fy = sy - (float)y0;

            float aSum = 0.0f, rSum = 0.0f, gSum = 0.0f, bSum = 0.0f;
            for (int j = 0; j < 2; j++) {
                int ty = y0 + j;
                float wy = j ? fy : 1.0f - fy;
                for (int i = 0; i < 2; i++) {
                    int tx = x0 + i;
                    float wx = i ? fx : 1.0f - fx;
                    /* Off the edge reads as fully transparent, which adds
                       neither colour nor alpha. */
                    if (tx < 0 || tx >= size || ty < 0 || ty >= size) continue;
                    const unsigned char *sp = src + (ty * size + tx) * 4;
                    float w = wx * wy;
                    float wa = w * (float)sp[3];
                    aSum += wa;
                    rSum += wa * (float)sp[0];
                    gSum += wa * (float)sp[1];
                    bSum += wa * (float)sp[2];
                }
            }
            if (aSum <= 0.0f) continue;

            unsigned char *dp = dst + (y * size + x) * 4;
            dp[0] = (unsigned char)(rSum / aSum + 0.5f);
            dp[1] = (unsigned char)(gSum / aSum + 0.5f);
            dp[2] = (unsigned char)(bSum / aSum + 0.5f);
            /* The four weights sum to one, so aSum is already the blended
               alpha. */
            dp[3] = (unsigned char)(aSum + 0.5f);
        }
    }
}

/* The crater pieces: crater_single and every piece craters join with. Their
 * slots on the built-in sheet hold filler, not crater art, and so does any
 * whole sheet made from it, so a skin's whole sheet is never cut for them;
 * only a file the skin names after the piece is. */
static bool isCraterPieceSprite(const char *name) {
    return SDL_strncmp(name, "crater_", 7) == 0;
}

/* Index of a sprite in gTileMap[] by name, -1 when there is none.  The
 * sixteen frames of one group are neither adjacent nor in order in the
 * table, so every frame is found by name rather than by offset. */
static int tileMapIndexOf(const char *name) {
    for (int i = 0; gTileMap[i].name != NULL; i++) {
        if (strcmp(gTileMap[i].name, name) == 0) return i;
    }
    return -1;
}

/* The sprite groups whose sixteen frames are facings, listed rather than
 * inferred from "has sixteen frames": pillbox_good_00..15 and
 * pillbox_evil_00..15 run to sixteen too, but those are armour levels and
 * turning them would be wrong.
 *
 * Shells are left out on purpose.  Their sprites change size by direction —
 * SHELL_0 is 3x4, SHELL_4 is 4x3, SHELL_2 is 4x4 in src/gui/tiles.h — so a
 * rotated copy would not fit the slot it lands in.  They are turned at draw
 * time instead. */
static const char *const kRotationGroups[] = {
    "tank_self", "tank_good", "tank_evil",
    "tank_selfboat", "tank_goodboat", "tank_evilboat"
};

#define ROTATION_GROUP_FRAMES 16

#if WB_SKIN_DRAWTIME_ROTATION
/* Which sheet slots the fill pass at the end of tileLoaderBuildSheetFor
   turned out of a group's north sprite, and the slot that sprite sits in.
   1x coordinates, the ones gTileMap[] and tiles.h carry, so a draw path
   working in tiles.h constants can match against them as they are.
   A group's north slot is listed against itself: its art is what every other
   slot in the group was turned from, so a caller holding an angle finer than
   the sixteen frames can turn it too.  Six groups of sixteen slots is the
   most there can be. */
static struct {
    int slotX, slotY;
    int baseX, baseY;
} s_rotatedSlots[(sizeof(kRotationGroups) / sizeof(kRotationGroups[0])) *
                 ROTATION_GROUP_FRAMES];
static int s_rotatedSlotCount = 0;

/* Record that the slot `m` holds a turned copy of the sprite in slot `base`.
   The array is sized from the same two constants the fill pass loops over,
   so the bound below cannot be reached; it is there so a later group added
   to kRotationGroups without resizing overruns nothing. */
static void noteRotatedSlot(const TileMapEntry *m, const TileMapEntry *base) {
    int max = (int)(sizeof(s_rotatedSlots) / sizeof(s_rotatedSlots[0]));
    if (s_rotatedSlotCount >= max) return;
    s_rotatedSlots[s_rotatedSlotCount].slotX = m->sheetX;
    s_rotatedSlots[s_rotatedSlotCount].slotY = m->sheetY;
    s_rotatedSlots[s_rotatedSlotCount].baseX = base->sheetX;
    s_rotatedSlots[s_rotatedSlotCount].baseY = base->sheetY;
    s_rotatedSlotCount++;
}

bool tileLoaderRotatedSource(int srcX, int srcY, int *baseX, int *baseY) {
    for (int i = 0; i < s_rotatedSlotCount; i++) {
        if (s_rotatedSlots[i].slotX != srcX ||
            s_rotatedSlots[i].slotY != srcY) {
            continue;
        }
        if (baseX) *baseX = s_rotatedSlots[i].baseX;
        if (baseY) *baseY = s_rotatedSlots[i].baseY;
        return true;
    }
    return false;
}
#endif /* WB_SKIN_DRAWTIME_ROTATION */

/* Rasterize SVG bytes at the given size.  nanosvg parses in place, so `data`
 * must be writable and NUL-terminated at [len] — both SDL_LoadFile and
 * skinSourceRead hand back a buffer like that.
 * Returns true on success and writes RGBA pixels into `out`. */
static bool decodeSVG(char *data, size_t len, int w, int h,
                      unsigned char *out, NSVGrasterizer *rast) {
    (void)len;
    NSVGimage *image = nsvgParse(data, "px", 96.0f);
    if (!image) return false;
    if (image->width < 1.0f || image->height < 1.0f) {
        nsvgDelete(image);
        return false;
    }
    float scaleX = (float)w / image->width;
    float scaleY = (float)h / image->height;
    float scale = scaleX < scaleY ? scaleX : scaleY;
    memset(out, 0, (size_t)(w * h * 4));
    nsvgRasterize(rast, image, 0, 0, scale, out, w, h, w * 4);
    nsvgDelete(image);
    return true;
}

/* Decode PNG bytes via stb_image, scaling to the target size when they do
 * not already match.
 * Returns true on success and writes RGBA pixels into `out`. */
static bool decodePNG(const void *data, size_t len, int w, int h,
                      unsigned char *out) {
    int imgW = 0, imgH = 0, channels = 0;
    unsigned char *img = NULL;

    if (data && len > 0) {
        img = stbi_load_from_memory((const unsigned char *)data, (int)len,
                                    &imgW, &imgH, &channels, 4);
    }
    if (!img) return false;

    /* If sizes match exactly, just copy. */
    if (imgW == w && imgH == h) {
        memcpy(out, img, (size_t)(w * h * 4));
        stbi_image_free(img);
        return true;
    }

    /* Nearest-neighbor scale to target size. */
    memset(out, 0, (size_t)(w * h * 4));
    for (int y = 0; y < h; y++) {
        int srcY = y * imgH / h;
        if (srcY >= imgH) srcY = imgH - 1;
        for (int x = 0; x < w; x++) {
            int srcX = x * imgW / w;
            if (srcX >= imgW) srcX = imgW - 1;
            const unsigned char *sp = img + (srcY * imgW + srcX) * 4;
            unsigned char *dp = out + (y * w + x) * 4;
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
        }
    }
    stbi_image_free(img);
    return true;
}

/* Reject an off-size override before decoding it. Resampling a sight can
   move the centre dot, and a skin can supply an arbitrarily large image. */
static SDL_Surface *decodeCrosshair(const void *data, size_t len) {
    int w, h;
    if (!data || len < 8 || len > INT_MAX ||
        memcmp(data, "\x89PNG\r\n\x1a\n", 8) != 0 ||
        !stbi_info_from_memory(data, (int)len, &w, &h, NULL) ||
        w != SKIN_CROSSHAIR_PX || h != SKIN_CROSSHAIR_PX) return NULL;

    SDL_Surface *surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (surface && !decodePNG(data, len, w, h, surface->pixels)) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    return surface;
}

SDL_Surface *tileLoaderLoadCrosshair(struct SkinSource *skin, bool *fromSkin) {
    void *data = NULL;
    size_t len = 0;
    SDL_Surface *surface = NULL;
    if (skinSourceRead(skin, SKIN_CROSSHAIR_FILE, &data, &len)) {
        surface = decodeCrosshair(data, len);
        SDL_free(data);
    }
    if (fromSkin) *fromSkin = surface != NULL;
    if (!surface) {
        const char *base = SDL_GetBasePath();
        char path[1024];
        SDL_snprintf(path, sizeof(path), "%sdata/" SKIN_CROSSHAIR_FILE,
                     base ? base : "./");
        data = SDL_LoadFile(path, &len);
        surface = decodeCrosshair(data, len);
        SDL_free(data);
    }
    return surface;
}

/* Try loading an SVG file and rasterizing it at the given size.
 * Uses SDL_LoadFile so that Android APK assets are accessible.
 * Returns true on success and writes RGBA pixels into `out`. */
static bool tryLoadSVG(const char *path, int w, int h,
                       unsigned char *out, NSVGrasterizer *rast) {
    size_t fileSize = 0;
    char *fileData = (char *)SDL_LoadFile(path, &fileSize);
    if (!fileData) return false;
    bool ok = decodeSVG(fileData, fileSize, w, h, out, rast);
    SDL_free(fileData);
    return ok;
}

/* Try loading a PNG file via stb_image.
 * Uses SDL_LoadFile so that Android APK assets are accessible.
 * Returns true on success and writes RGBA pixels into `out`. */
static bool tryLoadPNG(const char *path, int w, int h,
                       unsigned char *out) {
    size_t fileSize = 0;
    void *fileData = SDL_LoadFile(path, &fileSize);
    if (!fileData) return false;
    bool ok = decodePNG(fileData, fileSize, w, h, out);
    SDL_free(fileData);
    return ok;
}

/* Load <name>@<n>x.png out of the skin into `out` at the slot size.
 * decodePNG point-samples whatever it decodes to that size, and that is what
 * this art wants in both directions: the sprites are color-keyed pixel art,
 * so averaging neighbours to fit a finer file into a coarser slot softens
 * every edge and invents part-transparent pixels the art never had.
 * Returns true on success. */
static bool tryLoadSkinDensityPNG(struct SkinSource *skin, const char *name,
                                  int n, int w, int h, unsigned char *out) {
    char rel[SKIN_PATH_MAX];
    void *buf = NULL;
    size_t len = 0;
    bool ok;

    SDL_snprintf(rel, sizeof(rel), "%s@%dx.png", name, n);
    if (!skinSourceRead(skin, rel, &buf, &len)) return false;
    ok = decodePNG(buf, len, w, h, out);
    SDL_free(buf);
    return ok;
}

/* The nearest @Mx the skin holds for one sprite: searching up from `want`
 * when `up` is set, and down towards 2 when it is not.  Name-index lookups
 * only, which is cheaper than reads that fail.  0 when there is none. */
static int skinNearestDensity(struct SkinSource *skin, const char *name,
                              int want, bool up) {
    char rel[SKIN_PATH_MAX];

    if (up) {
        for (int n = want + 1; n <= SKIN_DENSITY_MAX; n++) {
            SDL_snprintf(rel, sizeof(rel), "%s@%dx.png", name, n);
            if (skinSourceExists(skin, rel)) return n;
        }
    } else {
        int n = want - 1;
        if (n > SKIN_DENSITY_MAX) n = SKIN_DENSITY_MAX;
        for (; n >= 2; n--) {
            SDL_snprintf(rel, sizeof(rel), "%s@%dx.png", name, n);
            if (skinSourceExists(skin, rel)) return n;
        }
    }
    return 0;
}

/* The Tile Detail mode's name for the build summary. */
static const char *tileDetailName(int mode) {
    switch (mode) {
        case TILE_DETAIL_MATCH_ZOOM: return "match zoom";
        case TILE_DETAIL_HIGH:       return "high detail";
        default:                     return "classic";
    }
}

/* Blit a rectangle from the BMP fallback surface into the RGBA sheet.  That
 * surface is RGBA32 with the key colour already turned into transparency by
 * applySheetKey, and the blit carries its alpha through. */
static void blitFromBMP(SDL_Surface *sheet, SDL_Surface *bmp,
                        int dstX, int dstY, int srcX, int srcY,
                        int w, int h) {
    SDL_Rect srcRect = { srcX, srcY, w, h };
    SDL_Rect dstRect = { dstX, dstY, w, h };
    SDL_BlitSurface(bmp, &srcRect, sheet, &dstRect);
}

/* Reduce one sprite from a source sheet drawn at a finer multiple than the
 * slot it lands in.  Each destination pixel is the average of the block of
 * source pixels it covers, so nothing is thrown away the way taking one
 * pixel per block would.
 *
 * The average is premultiplied: a transparent pixel still carries the key
 * colour in its RGB, so weighting each pixel's colour by its own alpha is
 * what keeps that colour out of a block straddling the edge of a sprite.
 *
 * False when the source is not the RGBA32 a sheet is converted to, which is
 * the caller's cue to fall back rather than read bytes it cannot trust. */
static bool reduceSheetSprite(SDL_Surface *sheet, const SDL_Surface *src,
                              const TileMapEntry *e, int scale, int D) {
    if (!src->pixels || src->format != SDL_PIXELFORMAT_RGBA32) return false;

    int w = e->width  * scale;
    int h = e->height * scale;
    int dstX = e->sheetX * scale;
    int dstY = e->sheetY * scale;
    int srcX = e->sheetX * D;
    int srcY = e->sheetY * D;
    int srcW = e->width  * D;
    int srcH = e->height * D;

    if (w < 1 || h < 1 || srcW < 1 || srcH < 1) return false;

    for (int j = 0; j < h; j++) {
        int dy = dstY + j;
        if (dy < 0 || dy >= sheet->h) continue;

        /* The source rows this output row spans.  The clamp keeps a block
           from coming out empty when the two sizes divide awkwardly. */
        int y0 = j * srcH / h;
        int y1 = (j + 1) * srcH / h;
        if (y1 <= y0) y1 = y0 + 1;

        unsigned char *dstRow = (unsigned char *)sheet->pixels +
                                (size_t)dy * (size_t)sheet->pitch;

        for (int i = 0; i < w; i++) {
            int dx = dstX + i;
            if (dx < 0 || dx >= sheet->w) continue;

            int x0 = i * srcW / w;
            int x1 = (i + 1) * srcW / w;
            if (x1 <= x0) x1 = x0 + 1;

            unsigned long sumR = 0, sumG = 0, sumB = 0, sumA = 0, n = 0;

            for (int sy = y0; sy < y1; sy++) {
                int py = srcY + sy;
                if (py < 0 || py >= src->h) continue;

                const unsigned char *srcRow =
                    (const unsigned char *)src->pixels +
                    (size_t)py * (size_t)src->pitch;

                for (int sx = x0; sx < x1; sx++) {
                    int px = srcX + sx;
                    if (px < 0 || px >= src->w) continue;

                    const unsigned char *p = srcRow + (size_t)px * 4;
                    unsigned long a = p[3];
                    sumR += (unsigned long)p[0] * a;
                    sumG += (unsigned long)p[1] * a;
                    sumB += (unsigned long)p[2] * a;
                    sumA += a;
                    n++;
                }
            }

            unsigned char *d = dstRow + (size_t)dx * 4;
            if (n == 0 || sumA == 0) {
                /* Every pixel of the block was fully transparent, so there
                   is no colour to carry and nothing to divide by. */
                d[0] = d[1] = d[2] = d[3] = 0;
            } else {
                d[0] = (unsigned char)(sumR / sumA);
                d[1] = (unsigned char)(sumG / sumA);
                d[2] = (unsigned char)(sumB / sumA);
                d[3] = (unsigned char)(sumA / n);
            }
        }
    }
    return true;
}

/* Cut one sprite out of a whole-sheet BMP (either the skin's own or
 * data/skin.bmp) into the output sheet.  `srcDensity` is the multiple the
 * source sheet is drawn at and `scale` the multiple the output sheet is
 * built at, so the crop is taken at srcDensity and lands at scale.  False
 * when there is no source sheet. */
static bool blitSheetSprite(SDL_Surface *sheet, SDL_Surface *src,
                            const TileMapEntry *e, int scale, int srcDensity) {
    if (!src) return false;

    int D = srcDensity < 1 ? 1 : srcDensity;
    int w = e->width  * scale;
    int h = e->height * scale;
    int dstX = e->sheetX * scale;
    int dstY = e->sheetY * scale;

    if (D == scale) {
        /* Same multiple both sides: a straight copy of the sprite's rect. */
        blitFromBMP(sheet, src, dstX, dstY,
                    e->sheetX * D, e->sheetY * D, e->width * D, e->height * D);
    } else if (D == 1) {
        /* Blit the sprite at 1x, then nearest-neighbor scale it up. */
        SDL_Surface *tmpSurf = SDL_CreateSurface(e->width, e->height,
                                                 SDL_PIXELFORMAT_RGBA32);
        if (tmpSurf) {
            SDL_Rect srcR = { e->sheetX, e->sheetY, e->width, e->height };
            SDL_Rect dstR = { 0, 0, e->width, e->height };
            SDL_BlitSurface(src, &srcR, tmpSurf, &dstR);
            /* Nearest-neighbor scale into sheet */
            unsigned char *sp = (unsigned char *)tmpSurf->pixels;
            unsigned char *dp = (unsigned char *)sheet->pixels;
            for (int row = 0; row < h; row++) {
                int srcRow = row * e->height / h;
                for (int col = 0; col < w; col++) {
                    int srcCol = col * e->width / w;
                    const unsigned char *s = sp + (srcRow * tmpSurf->pitch) + srcCol * 4;
                    unsigned char *d = dp + ((dstY + row) * sheet->pitch) + (dstX + col) * 4;
                    d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
                }
            }
            SDL_DestroySurface(tmpSurf);
        }
    } else {
        /* A sheet drawn at a different multiple than the slot it lands in,
           and the two directions want different sampling.

           Enlarging point-samples.  The sheet is pixel art, so every source
           pixel is meant to come out as a hard block, and that is what 1.x
           did too.

           Reducing averages.  Point sampling a reduction keeps one source
           pixel out of every block and throws the rest away, so a dithered
           sprite comes out as whichever parity the sampling happened to
           land on rather than as the tone the dither was drawn to make.
           The average is premultiplied, because a transparent pixel still
           holds the key colour in its RGB and a plain colour average would
           pull that into the edge of every sprite.  A source that is not
           RGBA32 cannot be read that way and falls through to the blit
           below.

           A sheet finer than the slot still loses detail here; the
           alternative is building the output sheet at the skin's density
           rather than scaling into a coarser one. */
        if (D <= scale || !reduceSheetSprite(sheet, src, e, scale, D)) {
            SDL_Rect srcRect = { e->sheetX * D, e->sheetY * D,
                                 e->width * D, e->height * D };
            SDL_Rect dstRect = { dstX, dstY, w, h };
            SDL_BlitSurfaceScaled(src, &srcRect, sheet, &dstRect,
                                  SDL_SCALEMODE_NEAREST);
        }
    }
    return true;
}

/* How far a pixel may drift from (0, 255, 0) on each channel and still count
 * as the key colour.  The one place the tolerance is written. */
#define SHEET_KEY_TOLERANCE 8

bool tileLoaderIsSheetKeyColor(Uint8 r, Uint8 g, Uint8 b) {
    return r <= SHEET_KEY_TOLERANCE &&
           g >= 255 - SHEET_KEY_TOLERANCE &&
           b <= SHEET_KEY_TOLERANCE;
}

/* The status pane's icon slots.  They are the one part of a sheet the key is
 * never applied to, so they need telling apart from the rest of the HUD
 * art. */
static bool isStatusSprite(const char *name) {
    static const char prefix[] = "status_";
    return strncmp(name, prefix, sizeof(prefix) - 1) == 0;
}

/* Force every status-pane icon slot of an RGBA32 sheet fully opaque.
 * `density` is the multiple the sheet is drawn at, which is what turns a
 * gTileMap[] slot into a rect on these pixels.
 *
 * The status icons are the one part of the art that carries the key colour as
 * a colour: a whole-sheet BMP draws them in green on black — the built-in
 * sheet and the 1.x skins both do — and data/svg/status_*.png stores that same
 * green as the key, alpha and all.  Keying them would erase the icons
 * themselves and leave the player an empty status bar.  The black they sit on
 * costs nothing: sdl3DrawSetBasesStatusClear fills the whole bases panel with
 * opaque black before any icon is drawn over it.
 *
 * The alpha matters even though the icons are blitted with SDL_BLENDMODE_NONE,
 * which takes its colour from the RGB alone: that blit copies the alpha
 * through to whatever it is drawing into, and the full screen map's status
 * column then blends that frame over the map at the transparency the player
 * set.  Green left at alpha 0 is green the column drops, so the friendly
 * bases, pills and tanks would go from the panel the moment it stopped being
 * solid. */
static void makeStatusSlotsOpaque(SDL_Surface *rgba, int density) {
    if (!rgba || !rgba->pixels) return;
    if (density < 1) density = 1;

    for (int i = 0; gTileMap[i].name != NULL; i++) {
        if (!isStatusSprite(gTileMap[i].name)) continue;

        /* Clipped to the surface: a sheet that is not a whole multiple is
           used as 1x while its pixels are a different size, so a slot rect
           can fall partly or wholly off it. */
        const TileMapEntry *e = &gTileMap[i];
        int x0 = e->sheetX * density;
        int y0 = e->sheetY * density;
        int x1 = x0 + e->width  * density;
        int y1 = y0 + e->height * density;

        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > rgba->w) x1 = rgba->w;
        if (y1 > rgba->h) y1 = rgba->h;

        for (int y = y0; y < y1; y++) {
            unsigned char *row = (unsigned char *)rgba->pixels +
                                 (size_t)y * (size_t)rgba->pitch;
            for (int x = x0; x < x1; x++) {
                row[(size_t)x * 4 + 3] = 255;
            }
        }
    }
}

/* Turn the key colour into transparency on a converted RGBA32 sheet, then put
 * the status slots back opaque.  `density` is the multiple the sheet is drawn
 * at.  Doing it here as well as on the built sheet is what keeps a status
 * slot's colour: the per-sprite crop out of a whole sheet averages by alpha
 * when it has to scale, and a keyed-out pixel would take no colour into the
 * average. */
static void applySheetKey(SDL_Surface *rgba, int density) {
    if (!rgba || !rgba->pixels) return;

    /* Alpha only.  The RGB of a keyed pixel is left where it is, so putting
       a status slot's alpha back restores its art exactly. */
    for (int y = 0; y < rgba->h; y++) {
        unsigned char *row = (unsigned char *)rgba->pixels +
                             (size_t)y * (size_t)rgba->pitch;
        for (int x = 0; x < rgba->w; x++) {
            unsigned char *p = row + (size_t)x * 4;
            if (tileLoaderIsSheetKeyColor(p[0], p[1], p[2])) p[3] = 0;
        }
    }

    makeStatusSlotsOpaque(rgba, density);
}

/* How far the sprite's colour is carried out into the transparent texels
 * around it.  Bilinear reads a 2x2 block, so one ring is what a sample
 * straddling the edge can actually reach; the second is slack for a sampler
 * that reads wider, and costs one more pass over slots that are mostly
 * transparent anyway. */
#define SHEET_BLEED_PASSES 2

void tileLoaderBleedEdges(SDL_Surface *rgba, const SDL_Rect *clip) {
    if (!rgba || !rgba->pixels) return;
    /* Byte order matters here — the loop indexes channels directly — so this
       takes the same guard reduceSheetSprite does rather than trusting the
       caller. */
    if (rgba->format != SDL_PIXELFORMAT_RGBA32) return;

    int x0 = 0, y0 = 0, x1 = rgba->w, y1 = rgba->h;
    if (clip) {
        x0 = clip->x;         y0 = clip->y;
        x1 = clip->x + clip->w; y1 = clip->y + clip->h;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > rgba->w) x1 = rgba->w;
    if (y1 > rgba->h) y1 = rgba->h;

    int w = x1 - x0, h = y1 - y0;
    if (w < 1 || h < 1) return;

    /* Which texels hold a colour worth spreading.  Starts as "has alpha" and
       grows by one ring per pass; a texel filled this pass is not a source
       until the next one, so a pass cannot chase its own output across the
       slot. */
    size_t cells = (size_t)w * (size_t)h;
    bool *filled = (bool *)SDL_malloc(cells * sizeof(bool));
    bool *wrote  = (bool *)SDL_malloc(cells * sizeof(bool));
    if (!filled || !wrote) {
        SDL_free(filled);
        SDL_free(wrote);
        return;
    }

    for (int y = 0; y < h; y++) {
        const unsigned char *row = (const unsigned char *)rgba->pixels +
                                   (size_t)(y0 + y) * (size_t)rgba->pitch;
        for (int x = 0; x < w; x++) {
            filled[(size_t)y * (size_t)w + x] = (row[(size_t)(x0 + x) * 4 + 3] != 0);
        }
    }

    for (int pass = 0; pass < SHEET_BLEED_PASSES; pass++) {
        bool grew = false;
        SDL_memset(wrote, 0, cells * sizeof(bool));

        for (int y = 0; y < h; y++) {
            unsigned char *row = (unsigned char *)rgba->pixels +
                                 (size_t)(y0 + y) * (size_t)rgba->pitch;
            for (int x = 0; x < w; x++) {
                if (filled[(size_t)y * (size_t)w + x]) continue;

                unsigned int sumR = 0, sumG = 0, sumB = 0, n = 0;
                for (int dy = -1; dy <= 1; dy++) {
                    int ny = y + dy;
                    if (ny < 0 || ny >= h) continue;
                    const unsigned char *nRow =
                        (const unsigned char *)rgba->pixels +
                        (size_t)(y0 + ny) * (size_t)rgba->pitch;
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = x + dx;
                        if (nx < 0 || nx >= w) continue;
                        /* Only inside the clip: the atlas packs its sprites
                           edge to edge, so reaching past it would bleed the
                           neighbouring sprite in. */
                        if (!filled[(size_t)ny * (size_t)w + nx]) continue;
                        const unsigned char *p = nRow + (size_t)(x0 + nx) * 4;
                        sumR += p[0]; sumG += p[1]; sumB += p[2];
                        n++;
                    }
                }
                if (n == 0) continue;

                unsigned char *d = row + (size_t)(x0 + x) * 4;
                d[0] = (unsigned char)(sumR / n);
                d[1] = (unsigned char)(sumG / n);
                d[2] = (unsigned char)(sumB / n);
                /* d[3] stays 0: this changes what a blend finds, never what
                   the sprite covers. */
                wrote[(size_t)y * (size_t)w + x] = true;
                grew = true;
            }
        }

        if (!grew) break;

        /* Fold this pass's ring in only now the pass is complete, so a texel
           written this pass cannot also have been a source for it. Reading
           and marking in one sweep would let the fill chase itself across the
           slot in a single pass instead of advancing one ring. */
        for (size_t i = 0; i < cells; i++) {
            if (wrote[i]) filled[i] = true;
        }
    }

    /* Whatever the passes could not reach is further from the sprite than any
       sampler reads, so its colour never shows.  Clearing it is what lets the
       sheet be checked with one rule — no transparent texel holds the key
       colour — rather than one that has to know how far the bleed got. */
    for (int y = 0; y < h; y++) {
        unsigned char *row = (unsigned char *)rgba->pixels +
                             (size_t)(y0 + y) * (size_t)rgba->pitch;
        for (int x = 0; x < w; x++) {
            unsigned char *p = row + (size_t)(x0 + x) * 4;
            if (p[3] == 0 && !filled[(size_t)y * (size_t)w + x]) {
                p[0] = p[1] = p[2] = 0;
            }
        }
    }

    SDL_free(filled);
    SDL_free(wrote);
}

/* Convert a freshly loaded sheet BMP to RGBA32.  Nothing is made
 * transparent here: applySheetKey does that once the caller knows the
 * multiple the sheet is drawn at.  Consumes `raw`; NULL in gives NULL
 * out. */
static SDL_Surface *loadSheetSurface(SDL_Surface *raw) {
    if (!raw) return NULL;
    SDL_Surface *out = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(raw);
    return out;
}

/* Load the skin's own whole sheet — tiles.bmp, else skin.bmp, else the
 * skin32.bmp that 1.x skins ship — color-keyed the same way as
 * data/skin.bmp.  Writes the multiple the sheet is drawn at to *outDensity.
 * NULL when the skin holds none of them. */
static SDL_Surface *loadSkinSheet(struct SkinSource *skin, int *outDensity) {
    static const char *names[] = { "tiles.bmp", "skin.bmp", "skin32.bmp" };

    if (outDensity) *outDensity = 1;

    for (int i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
        void *buf = NULL;
        size_t len = 0;
        if (!skinSourceRead(skin, names[i], &buf, &len)) continue;
        SDL_Surface *sheet = NULL;
        SDL_IOStream *io = len > 0 ? SDL_IOFromMem(buf, len) : NULL;
        if (io) {
            /* true closes the stream for us; the buffer stays ours to free. */
            sheet = loadSheetSurface(SDL_LoadBMP_IO(io, true));
        }
        SDL_free(buf);
        if (sheet) {
            /* The multiple comes from the pixels, never from the name: the
               32 in skin32.bmp is its tile size, which is 2x here, but
               nothing holds an author to that.  A sheet that is not a whole
               multiple on both axes is used as 1x, which is what happened to
               every sheet before, so it earns a warning and no more. */
            int d = sheet->w / TILE_FILE_X;
            if (d >= 1 && d <= SKIN_DENSITY_MAX &&
                sheet->w == TILE_FILE_X * d && sheet->h == TILE_FILE_Y * d) {
                if (outDensity) *outDensity = d;
            } else {
                /* Keyed at the multiple it is used at, so the slot rects the
                   key works on are the ones the crops come from. */
                d = 1;
                WB_LOG_WARN(WB_LOG_CAT_ASSET,
                        "tileLoaderBuildSheet: skin %s is %dx%d, not a whole multiple of %dx%d; using it as 1x",
                        names[i], sheet->w, sheet->h, TILE_FILE_X, TILE_FILE_Y);
            }
            applySheetKey(sheet, d);
            return sheet;
        }
        WB_LOG_WARN(WB_LOG_CAT_ASSET, "tileLoaderBuildSheet: skin %s is not a usable BMP",
                names[i]);
    }
    return NULL;
}

/* TileLoaderOrigin spells its size out, as the header declares it before
   SKIN_DENSITY_MAX_SPRITES. */
SDL_COMPILE_TIME_ASSERT(tile_loader_origin_size,
                        sizeof(((TileLoaderOrigin *)0)->fromSkin) ==
                            SKIN_DENSITY_MAX_SPRITES);

static SDL_Surface *buildSheet(struct SkinSource *skin, int tileSize, int mode,
                               TileLoaderOrigin *origin) {
#if WB_SKIN_DRAWTIME_ROTATION
    /* The fill pass at the end records the slots it turns.  Drop whatever a
       previous build left first: this one may be for a different skin, a
       different Tile Detail mode or a different zoom, and any of the three
       can change which slots end up turned. */
    s_rotatedSlotCount = 0;
#endif

    /* Scale factor: tileSize / BASE_TILE (16).  When tileSize==16, scale==1
       and the sheet is the classic 496x176.  When tileSize==32, scale==2
       and SVGs are rasterized at 2x for crisper rendering. */
    int scale = tileSize / TILE_SIZE_X;
    if (scale < 1) scale = 1;

    /* What the skin can serve, fetched once for the whole build.  The mode
       and the scan are the same for every sprite, so the per-sprite loop
       only asks tileLoaderPickDensity what to do with them. */
    const SkinDensityInfo *density = skin ? tileLoaderGetDensityInfo(skin)
                                          : NULL;

    int sheetW = TILE_FILE_X * scale;
    int sheetH = TILE_FILE_Y * scale;

    /* Use SDL_GetBasePath() so asset files are found regardless of CWD.
       On macOS the CWD often differs from the executable directory. */
    const char *basePath = SDL_GetBasePath();
    if (!basePath) basePath = "";

    /* Create the output RGBA32 surface at scaled size. */
    SDL_Surface *sheet = SDL_CreateSurface(sheetW, sheetH,
                                           SDL_PIXELFORMAT_RGBA32);
    if (!sheet) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET, "tileLoaderBuildSheet: SDL_CreateSurface(%dx%d) failed: %s",
                sheetW, sheetH, SDL_GetError());
        return NULL;
    }

    /* Clear to fully transparent. */
    SDL_memset(sheet->pixels, 0, (size_t)(sheet->pitch * sheet->h));

    /* Load the BMP fallback surface and turn its green into transparency.
       It is always drawn at 1x; if scale > 1 the per-sprite crop scales it
       up so it lands at the right position. */
    char bmpPathBuf[512];
    SDL_snprintf(bmpPathBuf, sizeof(bmpPathBuf), "%sdata/skin.bmp", basePath);
    SDL_Surface *bmp = loadSheetSurface(SDL_LoadBMP(bmpPathBuf));
    if (!bmp) {
        WB_LOG_WARN(WB_LOG_CAT_ASSET, "tileLoaderBuildSheet: could not load %s fallback", bmpPathBuf);
    } else {
        applySheetKey(bmp, 1);
    }

    /* The skin's whole sheet is read once and cropped per sprite, so a
       sheet-only skin costs one decode per build. */
    int skinSheetDensity = 1;
    SDL_Surface *skinSheet = skin ? loadSkinSheet(skin, &skinSheetDensity) : NULL;

    /* Name the skin in the summary below so a skin resolving to the wrong
       assets can be told apart from the built-in set in the log.  The same
       read carries MaxPixelDensity, the finest the author means their vector
       art to be rasterized at; 0 is uncapped. */
    const char *skinLabel = "none";
    SkinInfo    skinInfo;
    int         svgCap = 0;
    bool        inGameRotate = false;
    if (skin) {
        skinSourceReadIni(skin, &skinInfo);
        svgCap = skinInfo.maxPixelDensity;
        inGameRotate = skinInfo.inGameRotate != 0;
        if (skin == skinGetActiveSource() && skinGetActive()[0] != '\0') {
            skinLabel = skinGetActive();
        } else {
            skinLabel = skinInfo.name[0] ? skinInfo.name : "(unnamed)";
        }
    }

    NSVGrasterizer *rast = nsvgCreateRasterizer();

    /* Temp buffer: largest sprite is indent tiles (54x54) scaled up. */
    int maxSpriteSize = 54 * scale;
    unsigned char *tmpBuf = (unsigned char *)SDL_malloc(
        (size_t)(maxSpriteSize * maxSpriteSize * 4));

    char pathBuf[512];
    int svgCount = 0, pngCount = 0, bmpCount = 0;
    int skinSvgCount = 0, skinPngCount = 0, skinSheetCount = 0;
    int skinDensityCount = 0;
    int rotatedCount = 0;

    /* Which sprites came out of the skin rather than out of data/svg/ or
       data/skin.bmp, indexed the same way as gTileMap[].  The static assert
       at the top of the file is what makes that index safe here too. */
    bool skinSupplied[SKIN_DENSITY_MAX_SPRITES];
    SDL_memset(skinSupplied, 0, sizeof(skinSupplied));

    for (int i = 0; gTileMap[i].name != NULL; i++) {
        const TileMapEntry *e = &gTileMap[i];
        int w = e->width  * scale;
        int h = e->height * scale;
        int dstX = e->sheetX * scale;
        int dstY = e->sheetY * scale;
        bool loaded = false;

        /* The density this sprite is wanted at under the current mode.  1 is
           Classic, and anything the mode cannot better; the chain below is
           then exactly the one that has always run. */
        int want = tileLoaderPickDensity(density, i, mode, scale);

        /* Above 1 the finer art comes first: the exact @Nx, the nearest @Mx
           above it, the skin's own SVG, then the nearest @Mx below.  Each of
           these is decoded straight to the slot size, so the sheet needs no
           scaling pass of its own. */
        if (skin && want >= 2) {
            if (tryLoadSkinDensityPNG(skin, e->name, want, w, h, tmpBuf)) {
                blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                loaded = true;
                skinDensityCount++;
            }

            if (!loaded) {
                int above = skinNearestDensity(skin, e->name, want, true);
                if (above > 0 &&
                    tryLoadSkinDensityPNG(skin, e->name, above, w, h, tmpBuf)) {
                    blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                    loaded = true;
                    skinDensityCount++;
                }
            }

            /* Past MaxPixelDensity the author has said their vector art is
               not meant to go, so the coarser @Mx below is the better
               answer. */
            if (!loaded && (svgCap == 0 || want <= svgCap)) {
                void *buf = NULL;
                size_t len = 0;
                SDL_snprintf(pathBuf, sizeof(pathBuf), "%s.svg", e->name);
                if (skinSourceRead(skin, pathBuf, &buf, &len)) {
                    if (decodeSVG((char *)buf, len, w, h, tmpBuf, rast)) {
                        blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                        loaded = true;
                        skinSvgCount++;
                    }
                    SDL_free(buf);
                }
            }

            if (!loaded) {
                int below = skinNearestDensity(skin, e->name, want, false);
                if (below > 0 &&
                    tryLoadSkinDensityPNG(skin, e->name, below, w, h, tmpBuf)) {
                    blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                    loaded = true;
                    skinDensityCount++;
                }
            }
        }

        /* The skin gets first refusal on every sprite: its own SVG, then its
           own PNG, then a cutout of its whole sheet. */
        if (skin && !loaded) {
            void *buf = NULL;
            size_t len = 0;

            SDL_snprintf(pathBuf, sizeof(pathBuf), "%s.svg", e->name);
            if (skinSourceRead(skin, pathBuf, &buf, &len)) {
                if (decodeSVG((char *)buf, len, w, h, tmpBuf, rast)) {
                    blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                    loaded = true;
                    skinSvgCount++;
                }
                SDL_free(buf);
            }

            if (!loaded) {
                SDL_snprintf(pathBuf, sizeof(pathBuf), "%s.png", e->name);
                if (skinSourceRead(skin, pathBuf, &buf, &len)) {
                    if (decodePNG(buf, len, w, h, tmpBuf)) {
                        blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                        loaded = true;
                        skinPngCount++;
                    }
                    SDL_free(buf);
                }
            }

            if (!loaded && !isCraterPieceSprite(e->name) &&
                blitSheetSprite(sheet, skinSheet, e, scale, skinSheetDensity)) {
                loaded = true;
                skinSheetCount++;
            }
        }

        /* Everything above this point is the skin's own art; everything below
           is the built-in chain. */
        skinSupplied[i] = loaded;
        if (origin && i < SKIN_DENSITY_MAX_SPRITES) origin->fromSkin[i] = loaded;

        /* Try SVG first — rasterized at scaled size. */
        SDL_snprintf(pathBuf, sizeof(pathBuf), "%sdata/svg/%s.svg", basePath, e->name);
        if (!loaded && tryLoadSVG(pathBuf, w, h, tmpBuf, rast)) {
            blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
            loaded = true;
            svgCount++;
        }

        /* Try PNG next — scaled to target size. */
        if (!loaded) {
            SDL_snprintf(pathBuf, sizeof(pathBuf), "%sdata/svg/%s.png", basePath, e->name);
            if (tryLoadPNG(pathBuf, w, h, tmpBuf)) {
                blitRGBA(sheet, dstX, dstY, w, h, tmpBuf);
                loaded = true;
                pngCount++;
            }
        }

        /* Fall back to BMP — data/skin.bmp is always drawn at 1x. */
        if (!loaded && blitSheetSprite(sheet, bmp, e, scale, 1)) {
            bmpCount++;
        }
    }

    /* A skin that draws its own crater but not the pieces craters join with
       keeps that crater on every crater square, rather than mixing its
       crater with the built-in pieces. */
    int craterIdx = tileMapIndexOf("crater");
    if (craterIdx >= 0 && skinSupplied[craterIdx] && tmpBuf) {
        const TileMapEntry *c = &gTileMap[craterIdx];
        int cw = c->width * scale;
        int ch = c->height * scale;
        readSheetRGBA(sheet, c->sheetX * scale, c->sheetY * scale, cw, ch,
                      tmpBuf);
        for (int i = 0; gTileMap[i].name != NULL; i++) {
            const TileMapEntry *e = &gTileMap[i];
            if (!isCraterPieceSprite(e->name) || skinSupplied[i]) continue;
            if (e->width != c->width || e->height != c->height) continue;
            blitRGBA(sheet, e->sheetX * scale, e->sheetY * scale, cw, ch,
                     tmpBuf);
        }
    }

    /* Every sprite is in, so seal the status slots.  applySheetKey only sees
       the sheets it keys, and the per-sprite art above never goes through it:
       data/svg/status_*.png draws its icons in the key colour and marks that
       colour transparent, and a skin's own status PNG or SVG may do the
       same. */
    makeStatusSlotsOpaque(sheet, scale);

    /* A skin with InGameRotate=1 draws one north-facing frame per tank group
       and leaves the other fifteen to be turned from it.  Filling them into
       the sheet here keeps every consumer — the status bar, the ImGui atlas
       icons, the map editor, the log viewer, the menu background — working
       without knowing anything about rotation. */
    if (inGameRotate && tmpBuf) {
        unsigned char *frame0 = (unsigned char *)SDL_malloc(
            (size_t)(maxSpriteSize * maxSpriteSize * 4));

        for (int g = 0;
             frame0 && g < (int)(sizeof(kRotationGroups) /
                                 sizeof(kRotationGroups[0]));
             g++) {
            char nameBuf[64];

            SDL_snprintf(nameBuf, sizeof(nameBuf), "%s_00", kRotationGroups[g]);
            int baseIdx = tileMapIndexOf(nameBuf);
            /* No _00 from the skin means there is nothing of the author's to
               turn, so the whole group keeps the built-in art. */
            if (baseIdx < 0 || !skinSupplied[baseIdx]) continue;

            const TileMapEntry *base = &gTileMap[baseIdx];
            /* Turning about the centre only lands back in the same slot when
               the sprite is square.  Every group here is 16x16 at density 1,
               but check it rather than trust it. */
            if (base->width != base->height) {
                WB_LOG_WARN(WB_LOG_CAT_ASSET,
                        "tileLoaderBuildSheet: %s_00 is %dx%d, not square; not rotating this group",
                        kRotationGroups[g], base->width, base->height);
                continue;
            }

            int size = base->width * scale;
            readSheetRGBA(sheet, base->sheetX * scale, base->sheetY * scale,
                          size, size, frame0);

#if WB_SKIN_DRAWTIME_ROTATION
            /* The north slot against itself, so a draw path with an angle
               finer than a frame can turn the north facing as well.  Nothing
               about the sheet changes: the slot keeps the author's sprite. */
            noteRotatedSlot(base, base);
#endif

            for (int f = 1; f < ROTATION_GROUP_FRAMES; f++) {
                SDL_snprintf(nameBuf, sizeof(nameBuf), "%s_%02d",
                             kRotationGroups[g], f);
                int idx = tileMapIndexOf(nameBuf);
                if (idx < 0) continue;
                /* A facing the author drew always beats a rotated one. */
                if (skinSupplied[idx]) continue;

                const TileMapEntry *m = &gTileMap[idx];
                if (m->width != base->width || m->height != base->height) {
                    WB_LOG_WARN(WB_LOG_CAT_ASSET,
                            "tileLoaderBuildSheet: %s is %dx%d, not %dx%d like _00; leaving it alone",
                            nameBuf, m->width, m->height,
                            base->width, base->height);
                    continue;
                }

                /* Frame 0 faces north and the frames go clockwise, so this
                   is a clockwise turn of one sixteenth of a circle per
                   frame. */
                rotateRGBA(frame0, tmpBuf, size, (float)f * 22.5f);
                blitRGBA(sheet, m->sheetX * scale, m->sheetY * scale,
                         size, size, tmpBuf);
#if WB_SKIN_DRAWTIME_ROTATION
                noteRotatedSlot(m, base);
#endif
                if (origin) origin->fromSkin[idx] = true;
                rotatedCount++;
            }
        }
        SDL_free(frame0);
    }

    /* Every slot is final, so take the colour out from under the transparency.
       A fully transparent texel still carries whatever RGB its source left
       there: the PNGs under data/svg store the key colour under alpha 0, and
       the BMP path blends the key away to black.  Either way a sampler that
       reads across a sprite's edge mixes that colour into the edge — the
       green outline a tank wears under Linear or Pixel Art filtering, and the
       dark one the map editor's canvas showed between tiles.  Bleeding the
       sprite's own colour outward instead makes the edge blend to itself
       whatever the sampler.

       Per slot rather than over the whole sheet: the slots are packed edge to
       edge — pillbox_good_10 sits directly on top of tank_evil_05 — so one
       pass over everything would bleed each sprite into its neighbours, which
       is the problem this is here to avoid.

       After makeStatusSlotsOpaque, which leaves no transparent texel in a
       status slot for this to reach.  Those icons are drawn in the key colour
       and have to keep it. */
    for (int i = 0; gTileMap[i].name != NULL; i++) {
        const TileMapEntry *e = &gTileMap[i];
        SDL_Rect slot = { e->sheetX * scale, e->sheetY * scale,
                          e->width * scale, e->height * scale };
        tileLoaderBleedEdges(sheet, &slot);
    }

    WB_LOG_INFO(WB_LOG_CAT_ASSET, "tileLoaderBuildSheet: scale=%d, sheet=%dx%d, tile detail=%s, loaded %d SVG, %d PNG, %d BMP fallback sprites; skin=%s: %d SVG, %d PNG, %d @Nx, %d sheet sprites from a density %d sheet, %d slots filled by rotation",
            scale, sheetW, sheetH, tileDetailName(mode),
            svgCount, pngCount, bmpCount,
            skinLabel, skinSvgCount, skinPngCount, skinDensityCount,
            skinSheetCount, skinSheetDensity, rotatedCount);

    SDL_free(tmpBuf);
    if (rast) nsvgDeleteRasterizer(rast);
    if (bmp) SDL_DestroySurface(bmp);
    if (skinSheet) SDL_DestroySurface(skinSheet);

    return sheet;
}

SDL_Surface *tileLoaderBuildSheetFor(struct SkinSource *skin, int tileSize,
                                     int mode) {
    return buildSheet(skin, tileSize, mode, NULL);
}

SDL_Surface *tileLoaderBuildSheet(int tileSize) {
    return tileLoaderBuildSheetFor(skinGetActiveSource(), tileSize,
                                   (int)gfxGetTileDetail());
}

SDL_Surface *tileLoaderBuildSheetWithOrigin(int tileSize, TileLoaderOrigin *origin) {
    if (origin) SDL_memset(origin, 0, sizeof(*origin));
    return buildSheet(skinGetActiveSource(), tileSize, (int)gfxGetTileDetail(),
                      origin);
}

SDL_Surface *tileLoaderBuildSheetForWithOrigin(struct SkinSource *skin,
                                               int tileSize, int mode,
                                               TileLoaderOrigin *origin) {
    if (origin) SDL_memset(origin, 0, sizeof(*origin));
    return buildSheet(skin, tileSize, mode, origin);
}

bool tileLoaderOriginFromSkin(const TileLoaderOrigin *origin, const char *name) {
    int i;
    if (origin == NULL) return false;
    i = tileMapIndexOf(name);
    return i >= 0 && i < SKIN_DENSITY_MAX_SPRITES && origin->fromSkin[i];
}

/* ------------------------------------------------------------------ */
/* The padded copy of the moving sprites                              */
/* ------------------------------------------------------------------ */

/* Which sheet slots the tank, shell and LGM drawers can ask for, and so
 * which ones get a gutter.  Named by prefix rather than listed one by one so
 * a new facing or explosion frame joins without a second edit — but tightly
 * enough that the interface's own tank art stays out: tank_icon is drawn by
 * the interface at whole pixels and tank_transparent by nothing at all. */
bool tileLoaderIsSpriteSlot(const char *name) {
    if (name == NULL) return false;
    if (SDL_strncmp(name, "shell_", 6) == 0) return true;
    if (SDL_strncmp(name, "lgm_", 4) == 0) return true;
    if (SDL_strncmp(name, "explosion", 9) == 0) return true;
    if (SDL_strncmp(name, "tank_self_", 10) == 0 ||
        SDL_strncmp(name, "tank_selfboat_", 14) == 0 ||
        SDL_strncmp(name, "tank_good_", 10) == 0 ||
        SDL_strncmp(name, "tank_goodboat_", 14) == 0 ||
        SDL_strncmp(name, "tank_evil_", 10) == 0 ||
        SDL_strncmp(name, "tank_evilboat_", 14) == 0) {
        return true;
    }
    return false;
}

/* Fill the ring around a slot from the slot's own edge, so a sampler
 * reaching past the rect finds the sprite again rather than its neighbour.
 * The corners take the corner texel, which is what a kernel straddling a
 * corner needs. */
static void padSlotEdges(SDL_Surface *s, const SDL_Rect *slot) {
    unsigned char *px = (unsigned char *)s->pixels;
    int pitch = s->pitch;
    int g = SPRITE_ATLAS_GUTTER;

    for (int y = slot->y - g; y < slot->y + slot->h + g; y++) {
        if (y < 0 || y >= s->h) continue;
        int ey = y < slot->y ? slot->y
                             : (y >= slot->y + slot->h ? slot->y + slot->h - 1 : y);
        for (int x = slot->x - g; x < slot->x + slot->w + g; x++) {
            if (x < 0 || x >= s->w) continue;
            if (x >= slot->x && x < slot->x + slot->w &&
                y >= slot->y && y < slot->y + slot->h) {
                continue;
            }
            int ex = x < slot->x ? slot->x
                                 : (x >= slot->x + slot->w ? slot->x + slot->w - 1 : x);
            SDL_memcpy(px + (size_t)y * (size_t)pitch + (size_t)x * 4,
                       px + (size_t)ey * (size_t)pitch + (size_t)ex * 4, 4);
        }
    }
}

/* The order spriteAtlasFind searches in: srcY, then srcX. */
static int SDLCALL compareSlots(const void *a, const void *b) {
    const SpriteAtlasSlot *l = (const SpriteAtlasSlot *)a;
    const SpriteAtlasSlot *r = (const SpriteAtlasSlot *)b;
    if (l->srcY != r->srcY) return l->srcY < r->srcY ? -1 : 1;
    if (l->srcX != r->srcX) return l->srcX < r->srcX ? -1 : 1;
    return 0;
}

SpriteAtlas *tileLoaderBuildSpriteAtlas(SDL_Surface *sheet, int scale) {
    if (sheet == NULL) return NULL;
    if (sheet->format != SDL_PIXELFORMAT_RGBA32) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "tileLoaderBuildSpriteAtlas: the sheet is not RGBA32");
        return NULL;
    }
    if (scale < 1) scale = 1;

    int count = 0;
    for (int i = 0; gTileMap[i].name != NULL; i++) {
        if (tileLoaderIsSpriteSlot(gTileMap[i].name)) count++;
    }
    if (count == 0) return NULL;

    SpriteAtlas *a = (SpriteAtlas *)SDL_calloc(1, sizeof(*a));
    if (a == NULL) return NULL;
    a->slots = (SpriteAtlasSlot *)SDL_calloc((size_t)count, sizeof(*a->slots));
    if (a->slots == NULL) {
        SDL_free(a);
        return NULL;
    }
    a->count = count;
    a->scale = scale;

    /* One cell per sprite, every cell the size of the largest.  The shells
       and the LGM are smaller and sit in the corner of theirs, which wastes
       a few hundred texels and keeps the placement to one multiply. */
    int cell = TILE_SIZE_X * scale + 2 * SPRITE_ATLAS_GUTTER;
    int cols = 16;
    int rows = (count + cols - 1) / cols;

    a->surface = SDL_CreateSurface(cols * cell, rows * cell,
                                   SDL_PIXELFORMAT_RGBA32);
    if (a->surface == NULL) {
        WB_LOG_ERROR(WB_LOG_CAT_ASSET,
                     "tileLoaderBuildSpriteAtlas: SDL_CreateSurface(%dx%d) failed: %s",
                     cols * cell, rows * cell, SDL_GetError());
        SDL_free(a->slots);
        SDL_free(a);
        return NULL;
    }
    SDL_memset(a->surface->pixels, 0,
               (size_t)(a->surface->pitch * a->surface->h));

    /* A straight copy, not a composite: the two are the same format and each
       slot has to arrive with the source's own alpha, transparent texels and
       the colour tileLoaderBleedEdges left under them included.  Put back
       whatever the caller had, since the sheet is theirs. */
    SDL_BlendMode sheetBlend = SDL_BLENDMODE_BLEND;
    SDL_GetSurfaceBlendMode(sheet, &sheetBlend);
    SDL_SetSurfaceBlendMode(sheet, SDL_BLENDMODE_NONE);

    int n = 0;
    for (int i = 0; gTileMap[i].name != NULL; i++) {
        const TileMapEntry *e = &gTileMap[i];
        if (!tileLoaderIsSpriteSlot(e->name)) continue;

        if (e->width > TILE_SIZE_X || e->height > TILE_SIZE_Y) {
            WB_LOG_WARN(WB_LOG_CAT_ASSET,
                        "tileLoaderBuildSpriteAtlas: %s is %dx%d, larger than a "
                        "tile; it keeps drawing from the sheet",
                        e->name, e->width, e->height);
            a->count--;
            continue;
        }

        SpriteAtlasSlot *sl = &a->slots[n];
        sl->srcX = e->sheetX;
        sl->srcY = e->sheetY;
        sl->w    = e->width;
        sl->h    = e->height;
        sl->x    = (n % cols) * cell + SPRITE_ATLAS_GUTTER;
        sl->y    = (n / cols) * cell + SPRITE_ATLAS_GUTTER;

        SDL_Rect src = { e->sheetX * scale, e->sheetY * scale,
                         e->width * scale, e->height * scale };
        SDL_Rect dst = { sl->x, sl->y, src.w, src.h };
        SDL_BlitSurface(sheet, &src, a->surface, &dst);
        padSlotEdges(a->surface, &dst);
        n++;
    }

    SDL_SetSurfaceBlendMode(sheet, sheetBlend);
    SDL_qsort(a->slots, (size_t)a->count, sizeof(*a->slots), compareSlots);

    WB_LOG_INFO(WB_LOG_CAT_ASSET,
                "tileLoaderBuildSpriteAtlas: scale=%d, atlas=%dx%d, %d sprites",
                scale, a->surface->w, a->surface->h, a->count);
    return a;
}

void tileLoaderSpriteAtlasDropSurface(SpriteAtlas *a) {
    if (a == NULL || a->surface == NULL) return;
    SDL_DestroySurface(a->surface);
    a->surface = NULL;
}

void tileLoaderFreeSpriteAtlas(SpriteAtlas *a) {
    if (a == NULL) return;
    tileLoaderSpriteAtlasDropSurface(a);
    SDL_free(a->slots);
    SDL_free(a);
}

void tileLoaderCleanup(void) {
    /* Drop the density scan.  The serial key already keeps a later skin from
     * hitting it, so this is housekeeping rather than correctness.
     * Reserved for future caching (e.g. keeping parsed SVGs for re-rasterization). */
    s_densitySerial = 0;
    s_densityValid  = false;
#if WB_SKIN_DRAWTIME_ROTATION
    /* And the slots the last build turned: there is no sheet left for them
     * to describe. */
    s_rotatedSlotCount = 0;
#endif
}
