/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The generator's hills, beyond what test_map_height.c holds them to.
 *
 *   height_mapgen_no_shut_in  - no land is cut off from the shore by steps
 *     a tank cannot cross under the Height Rules mod's own setting: every
 *     hilltop has a way down. Each kind of generator, low hills and tall.
 *   height_mapgen_symmetric   - a map generated mirrored or turned about its
 *     middle has hills that are mirrored or turned the same way.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "types.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "mapgen.h"
#include "test_harness.h"

/* The step the mod's default lets a tank cross. */
#define HG_STEP 6

typedef struct {
    map       mp;
    pillboxes pb;
    bases     bs;
    starts    ss;
} HgWorld;

static void hgGenerate(HgWorld *w, const MapGenConfig *cfg) {
    mapCreate(&w->mp);
    pillsCreate(&w->pb);
    basesCreate(&w->bs);
    startsCreate(&w->ss);
    mapGenRun(w->mp, w->bs, w->pb, w->ss, cfg);
}

static void hgDestroy(HgWorld *w) {
    mapDestroy(&w->mp);
    pillsDestroy(&w->pb);
    basesDestroy(&w->bs);
    startsDestroy(&w->ss);
}

static bool hgWater(BYTE t) {
    return t == DEEP_SEA || t == RIVER || t == BOAT;
}

/* How many squares of land cannot be walked to from the shore in steps of
   HG_STEP or less, and where one of them is. */
static int hgShutIn(HgWorld *w, const MapGenConfig *cfg, int *atX, int *atY) {
    static const int kDx[4] = { -1, 1, 0, 0 };
    static const int kDy[4] = { 0, 0, -1, 1 };
    static BYTE reached[256][256];
    static int  queue[256 * 256];
    int head = 0, tail = 0, cut = 0;
    int x, y, n, dx, dy;

    memset(reached, 0, sizeof(reached));
    for (x = cfg->x1; x <= cfg->x2; x++) {
        for (y = cfg->y1; y <= cfg->y2; y++) {
            bool shore = false;

            if (hgWater(w->mp->mapItem[x][y])) continue;
            for (dx = -1; dx <= 1 && !shore; dx++) {
                for (dy = -1; dy <= 1 && !shore; dy++) {
                    int nx = x + dx, ny = y + dy;
                    if (nx < cfg->x1 || nx > cfg->x2 || ny < cfg->y1 ||
                        ny > cfg->y2 || hgWater(w->mp->mapItem[nx][ny])) {
                        shore = true;
                    }
                }
            }
            if (shore) {
                reached[x][y] = 1;
                queue[tail++] = x * 256 + y;
            }
        }
    }
    while (head < tail) {
        x = queue[head] / 256;
        y = queue[head] % 256;
        head++;
        for (n = 0; n < 4; n++) {
            int nx = x + kDx[n], ny = y + kDy[n];
            int step;

            if (nx < cfg->x1 || nx > cfg->x2 || ny < cfg->y1 || ny > cfg->y2) continue;
            if (reached[nx][ny] || hgWater(w->mp->mapItem[nx][ny])) continue;
            step = (int) w->mp->height[nx][ny] - (int) w->mp->height[x][y];
            if (step < 0) step = -step;
            if (step > HG_STEP) continue;
            reached[nx][ny] = 1;
            queue[tail++] = nx * 256 + ny;
        }
    }
    for (x = cfg->x1; x <= cfg->x2; x++) {
        for (y = cfg->y1; y <= cfg->y2; y++) {
            if (!hgWater(w->mp->mapItem[x][y]) && !reached[x][y]) {
                if (cut == 0) {
                    *atX = x;
                    *atY = y;
                }
                cut++;
            }
        }
    }
    return cut;
}

int run_height_mapgen_no_shut_in(void) {
    static const int kTypes[] = { MAPGEN_TOURNAMENT, MAPGEN_NATURAL,
                                  MAPGEN_FRACTAL, MAPGEN_MAKER };
    static const int kHills[] = { 3, 5, 10 };
    int t, k, s;

    for (t = 0; t < (int) (sizeof(kTypes) / sizeof(kTypes[0])); t++) {
        for (k = 0; k < (int) (sizeof(kHills) / sizeof(kHills[0])); k++) {
            for (s = 0; s < 6; s++) {
                MapGenConfig cfg = mapGenDefaultConfig(kTypes[t]);
                HgWorld      w;
                int          atX = 0, atY = 0, cut, tallest = 0, x, y;

                cfg.seed = 9000u + (uint32_t) (t * 100 + s * 7);
                cfg.hills = kHills[k];
                hgGenerate(&w, &cfg);
                cut = hgShutIn(&w, &cfg, &atX, &atY);
                for (x = 0; x < 256; x++) {
                    for (y = 0; y < 256; y++) {
                        if (w.mp->height[x][y] > tallest) tallest = w.mp->height[x][y];
                    }
                }
                hgDestroy(&w);
                UT_ASSERT_MSG(cut == 0,
                              "generator %d, seed %u, hills %d: %d squares of "
                              "land are shut in by cliffs, one at (%d,%d)",
                              kTypes[t], (unsigned) cfg.seed, cfg.hills, cut,
                              atX, atY);
                /* The ramps did not flatten the map to get there. */
                UT_ASSERT_MSG(tallest >= cfg.hills * 2,
                              "generator %d, seed %u, hills %d: the tallest "
                              "hill is only %d", kTypes[t],
                              (unsigned) cfg.seed, cfg.hills, tallest);
            }
        }
    }
    return 0;
}

/* The image of (x, y) under a fold about the middle of the region:
   0 mirrored left to right, 1 top to bottom, 2 half a turn. */
static void hgImage(const MapGenConfig *cfg, int fold, int x, int y, int *tx,
                    int *ty) {
    *tx = (fold == 0 || fold == 2) ? cfg->x1 + cfg->x2 - x : x;
    *ty = (fold == 1 || fold == 2) ? cfg->y1 + cfg->y2 - y : y;
}

static int hgCheckFolds(const char *what, const MapGenConfig *cfg) {
    HgWorld w;
    int     fold, x, y;
    int     folds = 0;

    hgGenerate(&w, cfg);
    UT_ASSERT_MSG(mapHasHeights(&w.mp) == TRUE, "%s: no hills were raised", what);
    for (fold = 0; fold < 3; fold++) {
        int land = 0, same = 0, differ = 0;

        for (x = cfg->x1; x <= cfg->x2; x++) {
            for (y = cfg->y1; y <= cfg->y2; y++) {
                int tx, ty;

                if (w.mp->mapItem[x][y] == DEEP_SEA) continue;
                hgImage(cfg, fold, x, y, &tx, &ty);
                land++;
                if (w.mp->mapItem[tx][ty] == w.mp->mapItem[x][y]) same++;
                if (w.mp->height[tx][ty] != w.mp->height[x][y]) differ++;
            }
        }
        if (land == 0 || same * 100 < land * 97) continue; /* not this fold */
        folds++;
        UT_ASSERT_MSG(differ == 0,
                      "%s: the terrain is the same under fold %d and the "
                      "heights of %d of %d squares are not", what, fold,
                      differ, land);
    }
    hgDestroy(&w);
    UT_ASSERT_MSG(folds > 0, "%s: the generated terrain has no symmetry, so "
                  "this case checked nothing", what);
    return 0;
}

int run_height_mapgen_symmetric(void) {
    static const int kTournament[] = { MAPGEN_SYM_4CORNER, MAPGEN_SYM_MIRROR_H,
                                       MAPGEN_SYM_MIRROR_V, MAPGEN_SYM_ROTATE180 };
    static const int kMaker[] = { MAPGEN_MSYM_MIRROR, MAPGEN_MSYM_ROTATE2,
                                  MAPGEN_MSYM_MIRROR4 };
    char what[64];
    int  i;

    for (i = 0; i < (int) (sizeof(kTournament) / sizeof(kTournament[0])); i++) {
        MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_TOURNAMENT);

        cfg.seed = 4242u + (uint32_t) i;
        cfg.hills = 6;
        cfg.params.tournament.symmetryMode = kTournament[i];
        snprintf(what, sizeof(what), "tournament symmetry %d", kTournament[i]);
        if (hgCheckFolds(what, &cfg) != 0) return 1;
    }
    for (i = 0; i < (int) (sizeof(kMaker) / sizeof(kMaker[0])); i++) {
        MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_MAKER);

        mapGenApplyPreset(0, &cfg);
        cfg.seed = 777u + (uint32_t) i;
        cfg.hills = 6;
        cfg.size = MAPGEN_SIZE_FULL;
        cfg.params.maker.symmetry = kMaker[i];
        snprintf(what, sizeof(what), "map maker symmetry %d", kMaker[i]);
        if (hgCheckFolds(what, &cfg) != 0) return 1;
    }
    return 0;
}
