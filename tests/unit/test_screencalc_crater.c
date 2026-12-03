/*
 * screenCalcCrater - the map square -> crater tile lookup - and the sprites
 * the joined pieces draw with.
 *
 * A crater opens onto each of its four sides that holds another crater
 * (mined or not), river, deep sea or a boat, so a group of craters draws as
 * one dug-out patch that runs into the water. Every other terrain closes a
 * side. The four sides make sixteen patterns and each has a piece of its
 * own; a crater with none of its sides open is the plain CRATER tile. The
 * diagonal squares never change the answer. The callers strip mines before
 * they ask, so a mined crater normally arrives here as CRATER.
 *
 * Four things are checked:
 *
 *   1. All 16 patterns, with every joining terrain on the open sides, every
 *      other terrain on the closed sides and every combination of the
 *      diagonals, give the expected piece, and no two patterns share one.
 *
 *   2. Each terrain, alone on each side, opens or closes that side as listed.
 *
 *   3. lv_screenCalcCrater (src/logviewer/screencalc.c) never disagrees with
 *      screenCalcCrater (src/bolo/screencalc.c); the two are kept as copies.
 *
 *   4. Every piece has a slot named in the sprite table where sprite_positions
 *      says it is, and a skin that draws only its own crater gets that crater
 *      in every piece slot rather than the built-in pieces.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "screencalc.h"   /* screenCalcCrater, plus global.h + tilenum.h */
#include "sprite_positions.h"
#include "skin_source.h"
#include "tileloader.h"
#include "tilemap.h"

#include "test_harness.h"

BYTE lv_screenCalcCrater(BYTE aboveLeft, BYTE above, BYTE aboveRight,
                         BYTE left, BYTE right,
                         BYTE belowLeft, BYTE below, BYTE belowRight);

/* Open sides as bits: 1 above, 2 below, 4 left, 8 right. */
static const struct {
    int  open;
    BYTE tile;
} kPieces[16] = {
    {  0, CRATER            },
    {  1, CRATER_ABOVE      },
    {  2, CRATER_BELOW      },
    {  3, CRATER_VERT       },
    {  4, CRATER_LEFT       },
    {  5, CRATER_AL         },
    {  6, CRATER_BL         },
    {  7, CRATER_EDGE_RIGHT },
    {  8, CRATER_RIGHT      },
    {  9, CRATER_AR         },
    { 10, CRATER_BR         },
    { 11, CRATER_EDGE_LEFT  },
    { 12, CRATER_HORZ       },
    { 13, CRATER_EDGE_BELOW },
    { 14, CRATER_EDGE_ABOVE },
    { 15, CRATER_MIDDLE     },
};

/* What opens a side. DEEP_SEA is also what every caller passes for a square
 * off the map. */
static const BYTE kJoins[] = {
    CRATER, MINE_CRATER, RIVER, DEEP_SEA, BOAT
};
#define JOIN_COUNT ((int)(sizeof(kJoins) / sizeof(kJoins[0])))

/* What closes a side: every other terrain. A base and a bridge reach the
 * function as ROAD. The mined values other than MINE_CRATER are listed too,
 * although the callers strip mines before asking. */
static const BYTE kClosed[] = {
    GRASS, ROAD, BUILDING, HALFBUILDING, FOREST, SWAMP, RUBBLE,
    MINE_SWAMP, MINE_ROAD, MINE_FOREST, MINE_RUBBLE, MINE_GRASS
};
#define CLOSED_COUNT ((int)(sizeof(kClosed) / sizeof(kClosed[0])))

/* The eight neighbours for one pattern: the open sides holding `joins`, the
 * closed sides holding `closed`, and the diagonals holding `joins` where
 * `diag` has the bit set and `closed` elsewhere. */
static void neighbours(int open, BYTE joins, BYTE closed, int diag,
                       BYTE n[8]) {
    n[0] = (diag & 1) ? joins : closed;           /* above left */
    n[1] = (open & 1) ? joins : closed;           /* above */
    n[2] = (diag & 2) ? joins : closed;           /* above right */
    n[3] = (open & 4) ? joins : closed;           /* left */
    n[4] = (open & 8) ? joins : closed;           /* right */
    n[5] = (diag & 4) ? joins : closed;           /* below left */
    n[6] = (open & 2) ? joins : closed;           /* below */
    n[7] = (diag & 8) ? joins : closed;           /* below right */
}

int run_screencalc_crater_patterns(void) {
    for (int p = 0; p < 16; p++) {
        for (int q = p + 1; q < 16; q++) {
            UT_ASSERT_MSG(kPieces[p].tile != kPieces[q].tile,
                          "patterns %d and %d share tile %u", kPieces[p].open,
                          kPieces[q].open, (unsigned)kPieces[p].tile);
        }
    }

    for (int p = 0; p < 16; p++) {
        for (int j = 0; j < JOIN_COUNT; j++) {
            for (int c = 0; c < CLOSED_COUNT; c++) {
                for (int diag = 0; diag < 16; diag++) {
                    BYTE n[8];
                    BYTE got;

                    neighbours(kPieces[p].open, kJoins[j], kClosed[c], diag,
                               n);
                    got = screenCalcCrater(n[0], n[1], n[2], n[3], n[4],
                                           n[5], n[6], n[7]);
                    UT_ASSERT_MSG(got == kPieces[p].tile,
                                  "open sides %d holding %u, closed sides "
                                  "holding %u, diagonals %d: tile %u, "
                                  "expected %u", kPieces[p].open,
                                  (unsigned)kJoins[j], (unsigned)kClosed[c],
                                  diag, (unsigned)got,
                                  (unsigned)kPieces[p].tile);
                }
            }
        }
    }
    return 0;
}

/* One terrain at a time on one side, grass everywhere else. */
int run_screencalc_crater_neighbour_kinds(void) {
    static const struct {
        BYTE terrain;
        int  joins;
        const char *name;
    } kinds[] = {
        { CRATER,       1, "crater"         },
        { MINE_CRATER,  1, "mined crater"   },
        { RIVER,        1, "river"          },
        { DEEP_SEA,     1, "deep sea"       },
        { BOAT,         1, "boat"           },
        { GRASS,        0, "grass"          },
        { ROAD,         0, "road or bridge" },
        { BUILDING,     0, "building"       },
        { HALFBUILDING, 0, "damaged building" },
        { FOREST,       0, "forest"         },
        { SWAMP,        0, "swamp"          },
        { RUBBLE,       0, "rubble"         },
    };
    /* Each side's bit and its place among the eight neighbours. kPieces is
     * in bit order, so kPieces[bit] is the piece open on that side alone. */
    static const struct {
        int bit;
        int slot;
        const char *name;
    } sides[4] = {
        { 1, 1, "above" }, { 2, 6, "below" }, { 4, 3, "left" },
        { 8, 4, "right" }
    };

    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        for (int s = 0; s < 4; s++) {
            BYTE n[8] = { GRASS, GRASS, GRASS, GRASS, GRASS, GRASS, GRASS,
                          GRASS };
            BYTE expect = kinds[k].joins ? kPieces[sides[s].bit].tile : CRATER;
            BYTE got;
            BYTE viewer;

            n[sides[s].slot] = kinds[k].terrain;
            got = screenCalcCrater(n[0], n[1], n[2], n[3], n[4], n[5], n[6],
                                   n[7]);
            viewer = lv_screenCalcCrater(n[0], n[1], n[2], n[3], n[4], n[5],
                                         n[6], n[7]);
            UT_ASSERT_MSG(got == expect, "%s %s: tile %u, expected %u",
                          kinds[k].name, sides[s].name, (unsigned)got,
                          (unsigned)expect);
            UT_ASSERT_MSG(viewer == expect, "log viewer, %s %s: tile %u, "
                          "expected %u", kinds[k].name, sides[s].name,
                          (unsigned)viewer, (unsigned)expect);
        }
    }

    /* A diagonal never opens a side, whatever it holds. */
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        BYTE t = kinds[k].terrain;
        UT_ASSERT_MSG(screenCalcCrater(t, GRASS, t, GRASS, GRASS, t, GRASS,
                                       t) == CRATER,
                      "%s on the diagonals changed the tile", kinds[k].name);
    }
    return 0;
}

int run_screencalc_crater_copies_agree(void) {
    for (int p = 0; p < 16; p++) {
        for (int j = 0; j < JOIN_COUNT; j++) {
            for (int c = 0; c < CLOSED_COUNT; c++) {
                for (int diag = 0; diag < 16; diag++) {
                    BYTE n[8];
                    BYTE game;
                    BYTE viewer;

                    neighbours(kPieces[p].open, kJoins[j], kClosed[c], diag,
                               n);
                    game = screenCalcCrater(n[0], n[1], n[2], n[3], n[4],
                                            n[5], n[6], n[7]);
                    viewer = lv_screenCalcCrater(n[0], n[1], n[2], n[3], n[4],
                                                 n[5], n[6], n[7]);
                    UT_ASSERT_MSG(game == viewer,
                                  "open %d holding %u, closed %u, diagonals "
                                  "%d: game %u, log viewer %u",
                                  kPieces[p].open, (unsigned)kJoins[j],
                                  (unsigned)kClosed[c], diag, (unsigned)game,
                                  (unsigned)viewer);
                }
            }
        }
    }
    return 0;
}

/* gTileMap's order is not a contract, so look names up. */
static int spriteAt(int x, int y) {
    for (int i = 0; gTileMap[i].name != NULL; i++) {
        if (gTileMap[i].sheetX == x && gTileMap[i].sheetY == y &&
            gTileMap[i].width == TILE_SIZE_X &&
            gTileMap[i].height == TILE_SIZE_Y) {
            return i;
        }
    }
    return -1;
}

/* Every piece's slot is named in the sprite table, the name is a crater
 * piece's, and no two pieces share a slot. */
static int checkPieceSlots(void) {
    mapViewInit();
    for (int p = 1; p < 16; p++) {
        BYTE t = kPieces[p].tile;
        int idx = spriteAt(mapViewPosX[t], mapViewPosY[t]);

        UT_ASSERT_MSG(idx >= 0, "tile %u sits at %d,%d, where no sprite is "
                      "named", (unsigned)t, mapViewPosX[t], mapViewPosY[t]);
        UT_ASSERT_MSG(strncmp(gTileMap[idx].name, "crater_", 7) == 0,
                      "tile %u sits in %s's slot", (unsigned)t,
                      gTileMap[idx].name);
        for (int q = p + 1; q < 16; q++) {
            BYTE u = kPieces[q].tile;
            UT_ASSERT_MSG(mapViewPosX[t] != mapViewPosX[u] ||
                          mapViewPosY[t] != mapViewPosY[u],
                          "tiles %u and %u share a slot", (unsigned)t,
                          (unsigned)u);
        }
    }
    return 0;
}

/* Built and deleted by this test; nothing is committed under this name. */
#define CRATER_SKIN_DIR "skin_crater_pieces_test"

/* A crater that is one flat colour, so every slot it lands in can be told
 * from the built-in art at a glance. */
static const char kCraterSvg[] =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#c81e64\"/>"
    "</svg>\n";

static int writeText(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (f == NULL) return 0;
    fputs(text, f);
    fclose(f);
    return 1;
}

/* How many pixels of a slot are not the skin's crater colour. */
static int offColourPixels(const SDL_Surface *sheet, const TileMapEntry *e) {
    int off = 0;
    for (int y = 0; y < e->height; y++) {
        const unsigned char *row = (const unsigned char *)sheet->pixels +
                                   (size_t)(e->sheetY + y) * (size_t)sheet->pitch;
        for (int x = 0; x < e->width; x++) {
            const unsigned char *px = row + (size_t)(e->sheetX + x) * 4;
            if (px[0] != 0xc8 || px[1] != 0x1e || px[2] != 0x64 ||
                px[3] != 0xff) {
                off++;
            }
        }
    }
    return off;
}

static int checkSkinCraterFillsPieces(SkinSource *skin) {
    SDL_Surface *sheet = tileLoaderBuildSheetFor(skin, TILE_SIZE_X,
                                                 TILE_DETAIL_CLASSIC);
    int rc = 0;

    if (sheet == NULL) UT_FAIL("tileLoaderBuildSheetFor returned NULL");
    if (sheet->format != SDL_PIXELFORMAT_RGBA32) {
        SDL_DestroySurface(sheet);
        UT_FAIL("the built sheet is not RGBA32");
    }
    for (int i = 0; gTileMap[i].name != NULL && rc == 0; i++) {
        const TileMapEntry *e = &gTileMap[i];
        int off;
        if (strcmp(e->name, "crater") != 0 &&
            strncmp(e->name, "crater_", 7) != 0) {
            continue;
        }
        off = offColourPixels(sheet, e);
        if (off != 0) {
            fprintf(stderr, "  %s: %d pixels are not the skin's crater\n",
                    e->name, off);
            rc = 1;
        }
    }
    SDL_DestroySurface(sheet);
    UT_ASSERT_MSG(rc == 0, "a skin with only a crater of its own left a "
                  "crater slot holding other art");
    return 0;
}

static int checkSkinCrater(void) {
    const char *dir = CRATER_SKIN_DIR;
    char iniPath[512];
    char svgPath[512];
    SkinSource *src;
    int rc;

    snprintf(iniPath, sizeof(iniPath), "%s/skin.ini", dir);
    snprintf(svgPath, sizeof(svgPath), "%s/crater.svg", dir);

    if (!SDL_CreateDirectory(dir)) {
        UT_FAIL("could not create %s: %s", dir, SDL_GetError());
    }
    if (!writeText(iniPath, "[Skin]\nName=Crater Only Test Skin\n"
                            "Author=WinBolo Tests\n") ||
        !writeText(svgPath, kCraterSvg)) {
        remove(svgPath);
        remove(iniPath);
        SDL_RemovePath(dir);
        UT_FAIL("could not write the crater-only skin into %s", dir);
    }

    src = skinSourceOpen(dir);
    if (src == NULL) {
        remove(svgPath);
        remove(iniPath);
        SDL_RemovePath(dir);
        UT_FAIL("skinSourceOpen('%s') failed", dir);
    }

    rc = checkSkinCraterFillsPieces(src);

    skinSourceClose(src);
    remove(svgPath);
    remove(iniPath);
    SDL_RemovePath(dir);
    return rc;
}

int run_screencalc_crater_sprites(void) {
    int rc = checkPieceSlots();
    if (rc == 0) rc = checkSkinCrater();
    return rc;
}
