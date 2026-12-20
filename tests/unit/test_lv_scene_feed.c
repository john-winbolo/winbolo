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

/*
 * The Log Viewer's 3D view feed (lv_screenSceneFeed) works its squares out
 * again only when something they are made from has moved: a tick, a seek, a
 * load or a change to a square, pillbox or base. A committed .wbv fixture is
 * loaded; the feed is asked for again and again with nothing moving, and
 * after ticks and changes, and each time compared with a feed that works out
 * every square.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_global.h"
#include "backend.h"
#include "logviewer.h"
#include "lv_bolo_map.h"
#include "lv_scene_feed.h"
#include "tilenum.h"
#include "test_harness.h"

#ifndef WB_WBV_FIXTURE_DIR
#define WB_WBV_FIXTURE_DIR "tests/fixtures/wbv"
#endif

/* In screen.c, with no header of their own. */
unsigned lv_screenSceneLandBuilds(void);
void lv_screenSetPos(BYTE xValue, BYTE yValue, BYTE terrain);
bool lv_screenSetPill(BYTE x, BYTE y);
bool lv_screenSetBase(BYTE x, BYTE y);

static LvSceneFeed s_feed; /* fed as the 3D view feeds it */
static LvSceneFeed s_ref;  /* every square worked out */

static LogViewerState *sfLoad(const char *name) {
  const char *dir = getenv("WB_WBV_FIXTURE_DIR");
  char path[512];
  FILE *f;
  long sz;
  uint8_t *buf;
  LogViewerState *lv;

  if (dir == NULL || dir[0] == '\0') dir = WB_WBV_FIXTURE_DIR;
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  f = fopen(path, "rb");
  if (f == NULL) return NULL;
  fseek(f, 0, SEEK_END);
  sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  buf = (uint8_t *)malloc((size_t)(sz > 0 ? sz : 1));
  if (buf == NULL || sz <= 0 || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
    fclose(f);
    free(buf);
    return NULL;
  }
  fclose(f);
  lv = lv_decoderCreate(false);
  if (lv == NULL) {
    free(buf);
    return NULL;
  }
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  /* The memory load takes the buffer whether or not it works. */
  if (lv_screenLoadMapFromMemory(buf, (size_t)sz) != TRUE) {
    lv_decoderDestroy(lv);
    return NULL;
  }
  return lv;
}

/* Feeds s_feed as renderScene does: only the squares by the land, unless the
   land's box has moved, when every square. */
static bool sfFeed(void) {
  bool haveLand = s_feed.haveLand;
  int box[4] = { s_feed.landX0, s_feed.landY0, s_feed.landX1, s_feed.landY1 };
  if (!lv_screenSceneFeed(&s_feed, false)) return false;
  if (s_feed.haveLand != haveLand || s_feed.landX0 != box[0] ||
      s_feed.landY0 != box[1] || s_feed.landX1 != box[2] ||
      s_feed.landY1 != box[3]) {
    return lv_screenSceneFeed(&s_feed, true);
  }
  return true;
}

/* Whether s_feed's squares are those a feed of every square gives. */
static bool sfSameAsWhole(void) {
  memset(s_ref.under, LV_SCENE_NO_UNDER, sizeof s_ref.under);
  if (!lv_screenSceneFeed(&s_ref, true)) return false;
  return memcmp(s_feed.tile, s_ref.tile, sizeof s_feed.tile) == 0 &&
         memcmp(s_feed.mine, s_ref.mine, sizeof s_feed.mine) == 0 &&
         memcmp(s_feed.under, s_ref.under, sizeof s_feed.under) == 0;
}

static int sfStillRun(void) {
  unsigned builds;

  lv_screenSeekToTimeMs(2000);
  memset(&s_feed, 0, sizeof s_feed);
  memset(s_feed.under, LV_SCENE_NO_UNDER, sizeof s_feed.under);
  UT_ASSERT(lv_screenSceneFeed(&s_feed, true));
  UT_ASSERT(s_feed.haveLand);
  builds = lv_screenSceneLandBuilds();

  /* Nothing moves: the squares are not worked out again. */
  for (int i = 0; i < 5; i++) {
    UT_ASSERT(sfFeed());
  }
  UT_ASSERT_MSG(lv_screenSceneLandBuilds() == builds,
                "%u rebuilds with nothing changed",
                lv_screenSceneLandBuilds() - builds);

  /* A tick moves the playhead: they are, once. */
  lv_screenLogTick();
  UT_ASSERT(sfFeed());
  UT_ASSERT(sfFeed());
  UT_ASSERT_MSG(lv_screenSceneLandBuilds() == builds + 1,
                "%u rebuilds for one tick", lv_screenSceneLandBuilds() - builds);

  /* A seek, even to where playback is, works them out again. */
  builds = lv_screenSceneLandBuilds();
  lv_screenSeekToTimeMs(lv_screenGetTimeRunning());
  UT_ASSERT(sfFeed());
  UT_ASSERT(sfFeed());
  UT_ASSERT_MSG(lv_screenSceneLandBuilds() == builds + 1,
                "%u rebuilds for one seek", lv_screenSceneLandBuilds() - builds);
  UT_ASSERT(sfSameAsWhole());
  return 0;
}

int run_lv_scene_feed_still(void) {
  LogViewerState *lv = sfLoad("builder_yard_pill_place.wbv");
  int rc;
  UT_ASSERT_MSG(lv != NULL, "builder_yard_pill_place.wbv did not load");
  rc = sfStillRun();
  lv_decoderDestroy(lv);
  return rc;
}

static int sfChangeRun(LogViewerState *lv) {
  static BYTE first[LV_SCENE_MAP][LV_SCENE_MAP];
  int changed = 0;
  int ticks = 0;
  int x, y, sx = -1, sy = -1;
  unsigned builds;
  BYTE was, terrain;

  /* Played through, the squares the feed gives are always those of a feed of
     every square, and the builder's pillbox and roads show in them. */
  lv_screenSeekToTimeMs(0);
  memset(&s_feed, 0, sizeof s_feed);
  memset(s_feed.under, LV_SCENE_NO_UNDER, sizeof s_feed.under);
  UT_ASSERT(lv_screenSceneFeed(&s_feed, true));
  memcpy(first, s_feed.tile, sizeof first);
  while (lv_screenGetTimeRunning() < lv->totalTimeMs && ticks < 1000) {
    lv_screenLogTick();
    ticks++;
    UT_ASSERT(sfFeed());
    if (ticks % 8 == 0 || lv_screenGetTimeRunning() >= lv->totalTimeMs) {
      UT_ASSERT_MSG(sfSameAsWhole(), "feed differs from a whole feed at %u ms",
                    lv_screenGetTimeRunning());
    }
    if (lv_screenGetTimeRunning() >= lv->totalTimeMs) {
      changed = memcmp(first, s_feed.tile, sizeof first) != 0;
    }
  }
  UT_ASSERT_MSG(changed, "no square changed in %d ticks", ticks);

  /* A square, a pillbox and a base changed other than by playback, with the
     playhead still: each shows in the next feed. */
  for (x = s_feed.landX0; x <= s_feed.landX1 && sx < 0; x++) {
    for (y = s_feed.landY0; y <= s_feed.landY1 && sx < 0; y++) {
      if (s_feed.under[x][y] == LV_SCENE_NO_UNDER &&
          s_feed.tile[x][y] != BASE_GOOD && s_feed.tile[x][y] != BASE_NEUTRAL &&
          s_feed.tile[x][y] != BASE_EVIL) {
        sx = x;
        sy = y;
      }
    }
  }
  UT_ASSERT(sx >= 0);
  UT_ASSERT(sfFeed());

  builds = lv_screenSceneLandBuilds();
  was = s_feed.tile[sx][sy];
  terrain = lv_mapGetPos(&lv->mp, (BYTE)sx, (BYTE)sy);
  if (terrain >= MINE_START && terrain <= MINE_END) terrain -= MINE_SUBTRACT;
  lv_screenSetPos((BYTE)sx, (BYTE)sy, terrain == FOREST ? ROAD : FOREST);
  UT_ASSERT(sfFeed());
  UT_ASSERT(lv_screenSceneLandBuilds() == builds + 1);
  UT_ASSERT_MSG(s_feed.tile[sx][sy] != was, "square %d,%d still %u", sx, sy, was);
  UT_ASSERT(sfSameAsWhole());

  /* The next square along, which the square above leaves alone. */
  sx = (sx + 1 <= s_feed.landX1) ? sx + 1 : sx - 1;
  UT_ASSERT(sfFeed());
  builds = lv_screenSceneLandBuilds();
  was = s_feed.tile[sx][sy];
  UT_ASSERT(lv_screenSetPill((BYTE)sx, (BYTE)sy));
  UT_ASSERT(sfFeed());
  UT_ASSERT(lv_screenSceneLandBuilds() == builds + 1);
  UT_ASSERT_MSG(s_feed.tile[sx][sy] != was, "pillbox square %d,%d still %u",
                sx, sy, was);
  UT_ASSERT(s_feed.under[sx][sy] != LV_SCENE_NO_UNDER);
  UT_ASSERT(sfSameAsWhole());

  sy = (sy + 1 <= s_feed.landY1) ? sy + 1 : sy - 1;
  UT_ASSERT(sfFeed());
  builds = lv_screenSceneLandBuilds();
  UT_ASSERT(lv_screenSetBase((BYTE)sx, (BYTE)sy));
  UT_ASSERT(sfFeed());
  UT_ASSERT(lv_screenSceneLandBuilds() == builds + 1);
  UT_ASSERT_MSG(s_feed.tile[sx][sy] == BASE_NEUTRAL, "base square %d,%d is %u",
                sx, sy, s_feed.tile[sx][sy]);
  UT_ASSERT(sfSameAsWhole());
  return 0;
}

int run_lv_scene_feed_changes(void) {
  LogViewerState *lv = sfLoad("builder_yard_pill_place.wbv");
  int rc;
  UT_ASSERT_MSG(lv != NULL, "builder_yard_pill_place.wbv did not load");
  rc = sfChangeRun(lv);
  lv_decoderDestroy(lv);
  return rc;
}
