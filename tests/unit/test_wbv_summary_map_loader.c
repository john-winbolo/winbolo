/*
 * wbvsummary --map against the game's own map loader.
 *
 * lvSummaryMapFile (src/logviewer/lv_summary.c) gives a map file the
 * canon_hash a round recorded on that map gets. wbvsummary does not link the
 * game, so it repeats by hand what the game's loader does to a map file after
 * reading it (bolo_map.c's mapReadStream): move the map to the middle, take
 * pillboxes, bases and starts in the mined border off, put road under each
 * base, and make the ground under each pillbox passable and unmined. If the
 * game's loader changes and the copy does not, WinBolo.net stops matching
 * recordings to map pages and nothing else says so.
 *
 * So this loads hand-built map files through the game's mapReadFromMemory,
 * works the canon_hash out from what the game then holds, and compares it
 * with lvSummaryMapFile's for the same bytes. wbvsummary_map_hash checks the
 * committed maps, which are already in the middle and have nothing in the
 * border; these two are not:
 *
 *   - a small island far from the middle, with a pillbox on river, one on
 *     mined grass and one on a building, and a base on grass;
 *   - the same with a pillbox far up and left of the island and a base far
 *     down and right of it. The loader counts the first when it finds the
 *     map's edges and not the second, so the base is carried round the edge
 *     of the map into the mined border and taken off.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#include "global.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "lv_summary.h"
#include "third_party/sha256/sha256.h"
#include "test_harness.h"

/* Rows 200 to 202, columns 100 to 107: grass, a row of eight different
   squares (river, mined grass, building, road, grass, boat, swamp, crater),
   grass. Each run is its length, row, first column, column after the last,
   then the squares four bits at a time. */
#define ML_TERRAIN                                              \
    5, 200, 100, 108, 0xE7,                                     \
    9, 201, 100, 108, 0x71, 0xF0, 0x47, 0x92, 0x30,             \
    5, 202, 100, 108, 0xE7,                                     \
    4, 0xFF, 0xFF, 0xFF

static const uint8_t kIsland[] = {
    'B', 'M', 'A', 'P', 'B', 'O', 'L', 'O', 1,
    3, 1, 1,
    100, 201, 0xFF, 15, 50,     /* pillbox on river */
    101, 201, 0xFF, 15, 50,     /* pillbox on mined grass */
    102, 201, 0xFF, 15, 50,     /* pillbox on a building */
    104, 200, 0xFF, 90, 90, 90, /* base on grass */
    107, 202, 0,                /* start */
    ML_TERRAIN
};

static const uint8_t kIslandAndStrays[] = {
    'B', 'M', 'A', 'P', 'B', 'O', 'L', 'O', 1,
    4, 2, 1,
    100, 201, 0xFF, 15, 50,
    101, 201, 0xFF, 15, 50,
    102, 201, 0xFF, 15, 50,
    5, 5, 0xFF, 15, 50,         /* pillbox up and left of the island */
    104, 200, 0xFF, 90, 90, 90,
    250, 250, 0xFF, 90, 90, 90, /* base down and right of it */
    107, 202, 0,
    ML_TERRAIN
};

static int mlCmpYX(const void *a, const void *b) {
    const uint8_t *p = (const uint8_t *) a;
    const uint8_t *q = (const uint8_t *) b;
    if (p[1] != q[1]) return (int) p[1] - (int) q[1];
    return (int) p[0] - (int) q[0];
}

static void mlHashPoints(Sha256Ctx *c, uint8_t xy[][2], int n) {
    qsort(xy, (size_t) n, 2, mlCmpYX);
    sha256Update(c, xy, (size_t) n * 2);
}

typedef struct {
    int  pills, bases, starts;
    char hash[65];
} MlMap;

/* The map file as the game holds it once loaded, and its canon_hash by the
   rule in docs/summary-format.md. */
static bool mlByGame(const uint8_t *bytes, size_t len, MlMap *out) {
    map mp = NULL;
    pillboxes pb = NULL;
    bases bs = NULL;
    starts ss = NULL;
    Sha256Ctx c;
    uint8_t row[256], xy[16][2], sep = 0xFF, digest[SHA256_DIGEST_LEN];
    bool ok;
    int x, y, n;
    BYTE i;

    memset(out, 0, sizeof(*out));
    mapCreate(&mp);
    pillsCreate(&pb);
    basesCreate(&bs);
    startsCreate(&ss);
    ok = mapReadFromMemory(bytes, (int) len, &mp, &pb, &bs, &ss);
    if (ok) {
        sha256Init(&c);
        for (y = 0; y < 256; y++) {
            for (x = 0; x < 256; x++) {
                uint8_t t = mp->mapItem[x][y];
                if (t >= MINE_START && t <= MINE_END) t = (uint8_t) (t - MINE_SUBTRACT);
                else if (t == BOAT) t = RIVER;
                row[x] = t;
            }
            sha256Update(&c, row, sizeof(row));
        }
        sha256Update(&c, &sep, 1);
        n = 0;
        for (i = 1; i <= pillsGetNumPills(&pb) && n < 16; i++) {
            pillbox p;
            if (!pillsIsActive(&pb, i)) continue;
            pillsGetPill(&pb, &p, i);
            xy[n][0] = p.x;
            xy[n][1] = p.y;
            n++;
        }
        out->pills = n;
        mlHashPoints(&c, xy, n);
        sha256Update(&c, &sep, 1);
        n = 0;
        for (i = 1; i <= basesGetNumBases(&bs) && n < 16; i++) {
            base b;
            if (!basesIsActive(&bs, i)) continue;
            basesGetBase(&bs, &b, i);
            xy[n][0] = b.x;
            xy[n][1] = b.y;
            n++;
        }
        out->bases = n;
        mlHashPoints(&c, xy, n);
        sha256Update(&c, &sep, 1);
        n = 0;
        for (i = 1; i <= startsGetNumStarts(&ss) && n < 16; i++) {
            start s;
            if (!startsIsActive(&ss, i)) continue;
            startsGetStartStruct(&ss, &s, i);
            xy[n][0] = s.x;
            xy[n][1] = s.y;
            n++;
        }
        out->starts = n;
        mlHashPoints(&c, xy, n);
        sha256Final(&c, digest);
        sha256Hex(digest, out->hash);
    }
    mapDestroy(&mp);
    pillsDestroy(&pb);
    basesDestroy(&bs);
    startsDestroy(&ss);
    return ok;
}

/* The same from wbvsummary --map. */
static bool mlByTool(const uint8_t *bytes, size_t len, MlMap *out) {
    char *json = NULL;
    size_t jl = 0;
    cJSON *doc, *h;
    bool ok = false;

    memset(out, 0, sizeof(*out));
    if (lvSummaryMapFile(bytes, len, false, &json, &jl) != LV_SUMMARY_OK) return false;
    doc = cJSON_Parse(json);
    free(json);
    if (doc == NULL) return false;
    h = cJSON_GetObjectItem(doc, "canon_hash");
    if (cJSON_IsString(h) && strlen(h->valuestring) == 64 &&
        cJSON_IsNumber(cJSON_GetObjectItem(doc, "pills")) &&
        cJSON_IsNumber(cJSON_GetObjectItem(doc, "bases")) &&
        cJSON_IsNumber(cJSON_GetObjectItem(doc, "starts"))) {
        memcpy(out->hash, h->valuestring, 65);
        out->pills = cJSON_GetObjectItem(doc, "pills")->valueint;
        out->bases = cJSON_GetObjectItem(doc, "bases")->valueint;
        out->starts = cJSON_GetObjectItem(doc, "starts")->valueint;
        ok = true;
    }
    cJSON_Delete(doc);
    return ok;
}

static int mlCompare(const char *what, const uint8_t *bytes, size_t len, int pills, int bases) {
    MlMap game, tool;

    UT_ASSERT_MSG(mlByGame(bytes, len, &game), "%s: the game refused the map", what);
    UT_ASSERT_MSG(mlByTool(bytes, len, &tool), "%s: wbvsummary refused the map", what);
    /* The game did to it what the case is about. */
    UT_ASSERT_MSG(game.pills == pills && game.bases == bases && game.starts == 1,
                  "%s: the game holds %d pillboxes, %d bases, %d starts", what, game.pills,
                  game.bases, game.starts);
    UT_ASSERT_MSG(tool.pills == game.pills && tool.bases == game.bases &&
                      tool.starts == game.starts,
                  "%s: wbvsummary counts %d/%d/%d, the game %d/%d/%d", what, tool.pills,
                  tool.bases, tool.starts, game.pills, game.bases, game.starts);
    UT_ASSERT_MSG(strcmp(tool.hash, game.hash) == 0,
                  "%s: wbvsummary hashes the map %s, the game's loaded map hashes %s", what,
                  tool.hash, game.hash);
    return 0;
}

int run_wbvsummary_map_as_game_loads(void) {
    int rc = mlCompare("island", kIsland, sizeof(kIsland), 3, 1);
    if (rc != 0) return rc;
    /* The base down and right is carried into the border and taken off. */
    return mlCompare("island and strays", kIslandAndStrays, sizeof(kIslandAndStrays), 4, 1);
}
