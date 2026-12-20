/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The frames the Log Viewer marks for the builder hit box, read from a
 * recording (lv_screenSquareHitNow and lv_screenPillHitNow in
 * src/logviewer/screen.c).
 *
 *   lv_hitbox_square_hit_stamps - that a map change a shell's hit makes (a
 *       wall to rubble, a forest to grass, with or without a mine) marks its
 *       square on the frame of the change and on no later frame; that a
 *       change a shell does not make (grass to a wall, anything to road)
 *       marks nothing; that the health record that takes a pillbox from
 *       above 0 armour to 0 marks that pillbox on that frame only; and that a
 *       record that leaves armour above 0, or finds it at 0 already, marks
 *       nothing. The records count pillboxes from 0, as lv_screenPillHitNow
 *       does.
 *
 * The bytes are built by hand and read by the production reader,
 * lv_screenLoadMapFromMemory and lv_screenLogTick, one frame a tick.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_global.h"
#include "backend.h"
#include "blocks.h"
#include "logviewer.h"
#include "lv_log.h"
#include "lv_pillbox.h"
#include "test_harness.h"
#include "zip.h"

/* The squares the records change, and the armour the snapshot gives both
   pillboxes. */
#define HS_WALL_X    50
#define HS_FOREST_X  52
#define HS_MINED_X   54
#define HS_ROAD_X    56
#define HS_QUIET_X   58
#define HS_Y         50
#define HS_SNAP_ARMOUR 4

typedef struct {
  uint8_t buf[4096];
  size_t len;
} HsLog;

static void hsPut(HsLog *b, const void *bytes, size_t n) {
  memcpy(b->buf + b->len, bytes, n);
  b->len += n;
}

static void hsPutU8(HsLog *b, uint8_t v) { hsPut(b, &v, 1); }

static void hsPutZeros(HsLog *b, size_t n) {
  size_t i;
  for (i = 0; i < n; i++) {
    hsPutU8(b, 0);
  }
}

/* The header, as the loader reads it: magic, version, map name, the seven
   settings bytes, address and port, create time, WBN key. */
static void hsPutHeader(HsLog *b) {
  hsPut(b, "WBOLOMOV", 8);
  hsPutU8(b, LOG_VERSION_V3);
  hsPutU8(b, 4);
  hsPut(b, "Test", 4);
  hsPutU8(b, 1);            /* game type */
  hsPutU8(b, 0);            /* hidden mines */
  hsPutU8(b, 0);            /* ai */
  hsPutU8(b, 0);            /* password */
  hsPutU8(b, MAX_TANKS);    /* max players */
  hsPutU8(b, 2); hsPutU8(b, 2); hsPutU8(b, 2);   /* game version */
  hsPutZeros(b, 4 + 2);     /* ip + port */
  hsPutZeros(b, 4);         /* create time */
  hsPutZeros(b, 32);        /* WBN key */
}

/* One LOG_SNAPSHOT frame: two pillboxes on the map, no bases, no starts and
   one map run. Nine bytes a pillbox: x, y, armour, owner, speed, in-tank,
   and three the viewer reads past. */
static void hsPutSnapshot(HsLog *b) {
  uint8_t pills[1 + 2 * 9];
  static const uint8_t mapRun[5] = {5, 0, 0, 2, (8 << 4) | GRASS};
  static const uint8_t mapTerminator[4] = {4, 255, 255, 255};
  int i;

  memset(pills, 0, sizeof(pills));
  pills[0] = 2;
  for (i = 0; i < 2; i++) {
    pills[1 + i * 9] = (uint8_t)(40 + i);     /* x */
    pills[2 + i * 9] = 41;                    /* y */
    pills[3 + i * 9] = HS_SNAP_ARMOUR;        /* armour */
    pills[4 + i * 9] = 0xFF;                  /* owner: neutral */
  }

  hsPutU8(b, LOG_SNAPSHOT);
  hsPutZeros(b, 8);                       /* gmeStartDelay + gmeLength */
  hsPutU8(b, (uint8_t)sizeof(pills));
  hsPut(b, pills, sizeof(pills));
  hsPutU8(b, 1); hsPutU8(b, 0);           /* bases: count 0 */
  hsPutU8(b, 1); hsPutU8(b, 0);           /* starts: count 0 */
  hsPut(b, mapRun, sizeof(mapRun));
  hsPut(b, mapTerminator, 4);
  for (i = 0; i < MAX_TANKS; i++) {       /* every slot "not in use" */
    hsPutU8(b, 2); hsPutU8(b, 0); hsPutU8(b, 0);
  }
}

/* One framed event: [type][u16 BE length][payload]. */
static void hsPutEvent(HsLog *b, uint8_t evType, const uint8_t *payload,
                       uint16_t payloadLen) {
  hsPutU8(b, evType);
  hsPutU8(b, (uint8_t)(payloadLen >> 8));
  hsPutU8(b, (uint8_t)(payloadLen & 0xFF));
  hsPut(b, payload, payloadLen);
}

static void hsPutMapChange(HsLog *b, uint8_t x, uint8_t y, uint8_t terrain) {
  uint8_t p[3];
  p[0] = x;
  p[1] = y;
  p[2] = terrain;
  hsPutEvent(b, (uint8_t)log_MapChange, p, 3);
}

/* pill counts from 0, as the record does. */
static void hsPutPillHealth(HsLog *b, uint8_t pill, uint8_t armour) {
  uint8_t p[2];
  p[0] = pill;
  p[1] = armour;
  hsPutEvent(b, (uint8_t)log_PillSetHealth, p, 2);
}

/* Wrap the bytes as log.dat in a .wbv zip on disk and read the zip back into
   a heap buffer, which the loader takes ownership of. */
static uint8_t *hsZipToMemory(const HsLog *b, const char *path, size_t *outLen) {
  zipFile zf;
  zip_fileinfo zi;
  FILE *f;
  long sz;
  uint8_t *out;

  remove(path);
  memset(&zi, 0, sizeof(zi));
  zf = zipOpen(path, 0);
  if (zf == NULL) return NULL;
  if (zipOpenNewFileInZip(zf, "log.dat", &zi, NULL, 0, NULL, 0, "",
                          Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK ||
      zipWriteInFileInZip(zf, (void *)b->buf, (unsigned)b->len) != ZIP_OK ||
      zipCloseFileInZip(zf) != ZIP_OK) {
    zipClose(zf, NULL);
    return NULL;
  }
  if (zipClose(zf, NULL) != ZIP_OK) return NULL;

  f = fopen(path, "rb");
  if (f == NULL) return NULL;
  fseek(f, 0, SEEK_END);
  sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  out = (uint8_t *)malloc((size_t)sz);
  if (out == NULL || fread(out, 1, (size_t)sz, f) != (size_t)sz) {
    fclose(f);
    free(out);
    return NULL;
  }
  fclose(f);
  *outLen = (size_t)sz;
  return out;
}

/* What the two marks say after one frame. */
typedef struct {
  bool wall, forest, mined, road, quiet;
  bool pill0, pill1;
} HsMarks;

static void hsRead(HsMarks *m) {
  m->wall   = lv_screenSquareHitNow(HS_WALL_X, HS_Y);
  m->forest = lv_screenSquareHitNow(HS_FOREST_X, HS_Y);
  m->mined  = lv_screenSquareHitNow(HS_MINED_X, HS_Y);
  m->road   = lv_screenSquareHitNow(HS_ROAD_X, HS_Y);
  m->quiet  = lv_screenSquareHitNow(HS_QUIET_X, HS_Y);
  m->pill0  = lv_screenPillHitNow(0);
  m->pill1  = lv_screenPillHitNow(1);
}

int run_lv_hitbox_square_hit_stamps(void) {
  const char *path = "lv_hitbox_square_hit_stamps.wbv";
  HsLog b;
  LogViewerState *lv;
  uint8_t *zipData;
  size_t zipLen = 0;
  HsMarks f1, f2, f3;

  memset(&b, 0, sizeof(b));
  hsPutHeader(&b);
  hsPutSnapshot(&b);

  /* Frame 1: put the terrain there. None of these is a shell's hit. */
  hsPutU8(&b, LOG_EVENT);
  hsPutU8(&b, 3);
  hsPutMapChange(&b, HS_WALL_X, HS_Y, HALFBUILDING);
  hsPutMapChange(&b, HS_FOREST_X, HS_Y, FOREST);
  hsPutMapChange(&b, HS_MINED_X, HS_Y, (uint8_t)(FOREST + MINE_SUBTRACT));

  /* Frame 2: the last hit on the wall, a hit on each forest, a road built,
     the hit that kills pillbox 0 and a hit that leaves pillbox 1 alive. */
  hsPutU8(&b, LOG_EVENT);
  hsPutU8(&b, 6);
  hsPutMapChange(&b, HS_WALL_X, HS_Y, RUBBLE);
  hsPutMapChange(&b, HS_FOREST_X, HS_Y, GRASS);
  hsPutMapChange(&b, HS_MINED_X, HS_Y, (uint8_t)(GRASS + MINE_SUBTRACT));
  hsPutMapChange(&b, HS_ROAD_X, HS_Y, ROAD);
  hsPutPillHealth(&b, 0, 0);
  hsPutPillHealth(&b, 1, HS_SNAP_ARMOUR - 1);

  /* Frame 3: records that change nothing a shell's hit would. */
  hsPutU8(&b, LOG_EVENT);
  hsPutU8(&b, 2);
  hsPutMapChange(&b, HS_WALL_X, HS_Y, RUBBLE);
  hsPutPillHealth(&b, 0, 0);
  hsPutU8(&b, LOG_QUIT);

  zipData = hsZipToMemory(&b, path, &zipLen);
  UT_ASSERT_MSG(zipData != NULL, "the log could not be zipped");
  lv = lv_decoderCreate(false);
  if (lv == NULL) {
    free(zipData);
    remove(path);
    UT_ASSERT_MSG(false, "no decoder");
  }
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  if (lv_screenLoadMapFromMemory(zipData, zipLen) != TRUE) {
    lv_decoderDestroy(lv);
    remove(path);
    UT_ASSERT_MSG(false, "the log failed to load");
  }

  lv_screenLogTick();
  hsRead(&f1);
  lv_screenLogTick();
  hsRead(&f2);
  lv_screenLogTick();
  hsRead(&f3);

  lv_decoderDestroy(lv);
  remove(path);

  UT_ASSERT_MSG(!f1.wall && !f1.forest && !f1.mined && !f1.road && !f1.quiet,
                "frame 1: terrain put on the map is not a shell's hit");
  UT_ASSERT_MSG(!f1.pill0 && !f1.pill1, "frame 1: no pillbox was hit");

  UT_ASSERT_MSG(f2.wall, "frame 2: the wall turned to rubble is a hit on its square");
  UT_ASSERT_MSG(f2.forest, "frame 2: the forest turned to grass is a hit on its square");
  UT_ASSERT_MSG(f2.mined, "frame 2: the mined forest turned to mined grass is a hit on its square");
  UT_ASSERT_MSG(!f2.road, "frame 2: a square turned to road is not a shell's hit");
  UT_ASSERT_MSG(!f2.quiet, "frame 2: a square no record names is not hit");
  UT_ASSERT_MSG(f2.pill0, "frame 2: pillbox 0 lost its last armour, so it was hit");
  UT_ASSERT_MSG(!f2.pill1, "frame 2: pillbox 1 kept armour, so it is not marked");

  UT_ASSERT_MSG(!f3.wall && !f3.forest && !f3.mined && !f3.road && !f3.quiet,
                "frame 3: the marks of frame 2 are gone, and rubble to rubble is no hit");
  UT_ASSERT_MSG(!f3.pill0 && !f3.pill1,
                "frame 3: a pillbox already at 0 armour is not hit again");
  return 0;
}
