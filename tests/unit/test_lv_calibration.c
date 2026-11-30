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
 * Calibration anchor walk (lv_walkFindBaseOwnerTimes): the highlight
 * clip-time fit pairs the attribution track's first/last base captures
 * with their real base-ownership changes in the replay stream. Base
 * index -> cell resolution must come from the log's OWN snapshots: a
 * lobby-started log's opening snapshot has an empty base table (the game
 * world doesn't exist yet), so the table only appears in the first
 * in-game snapshot. Resolving through the load-time g_lv->bs instead
 * made the walker miss every anchor on every lobby-started log and the
 * clip times silently fell back to the uncalibrated mapping.
 *
 * Each scenario builds a synthetic v2 log.dat byte-for-byte, wraps it in
 * a .wbv zip with the same minizip writer the server uses, loads it
 * through the production reader (lv_screenLoadMapFromMemory), and
 * asserts the walker returns the exact playback times of the two
 * ownership changes.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_global.h"
#include "backend.h"
#include "lv_players.h"      /* lv_playersGetDrawnTankDetails */
#include "logviewer.h"
#include "lv_hitbox.h"       /* LV_HITBOX_TANK_* */
#include "lv_pill_numbers.h" /* LvPillSpot */
#include "lv_log.h"
#include "blocks.h"
#include "lv_bolo_map.h"
#include "lv_presentation.h" /* lv_screenServerTickAt */
#include "lv_server_check.h" /* LvServerCheck, lvServerCheckLabel */
#include "lv_event_kind.h"   /* LV_EVK_OVERRUN */
#include "test_harness.h"
#include "zip.h"

/* ---- synthetic v2 log builder ------------------------------------------- */

typedef struct {
  uint8_t buf[16384];
  size_t len;
} LogBuf;

static void put(LogBuf *b, const void *bytes, size_t n) {
  if (b->len + n > sizeof(b->buf)) {
    /* A made log too long for the buffer: stop at once, not write past it. */
    fprintf(stderr, "FAIL test_lv_calibration.c: made log over %u bytes\n",
            (unsigned)sizeof(b->buf));
    abort();
  }
  memcpy(b->buf + b->len, bytes, n);
  b->len += n;
}

static void putU8(LogBuf *b, uint8_t v) { put(b, &v, 1); }

static void putZeros(LogBuf *b, size_t n) {
  memset(b->buf + b->len, 0, n);
  b->len += n;
}

/* File header, as lv_logLoad reads it: magic, version, map name, seven
 * settings bytes, ip4 + port, create time, WBN key. */
static void putHeaderVersion(LogBuf *b, const char *mapName, uint8_t major, uint8_t minor,
                             uint8_t revision) {
  uint8_t nameLen = (uint8_t)strlen(mapName);

  put(b, "WBOLOMOV", 8);
  putU8(b, LOG_VERSION_V2);
  putU8(b, nameLen);
  put(b, mapName, nameLen);
  putU8(b, 1);            /* game type */
  putU8(b, 0);            /* hidden mines */
  putU8(b, 0);            /* ai */
  putU8(b, 0);            /* password */
  putU8(b, MAX_TANKS);    /* max players */
  putU8(b, major); putU8(b, minor); putU8(b, revision);   /* game version */
  putZeros(b, 4 + 2);     /* ip + port */
  putZeros(b, 4);         /* create time (v2: no XOR seed) */
  putZeros(b, 32);        /* WBN key */
}

static void putHeaderNamed(LogBuf *b, const char *mapName) {
  putHeaderVersion(b, mapName, 2, 0, 2);
}

static void putHeader(LogBuf *b) { putHeaderNamed(b, "Test"); }

/* One LOG_SNAPSHOT frame. withWorld=false is the lobby form the recorder
 * writes while the game world doesn't exist yet: no bases and no map runs.
 * withWorld=true is a running-round snapshot — two bases at (10,20) and
 * (30,40) in the 10-byte-per-base blob lv_basesSetBaseNetData consumes, plus
 * one real map run. The run is what marks a snapshot as carrying a world:
 * a lobby body writes only the terminator, a running one always writes at
 * least one run. */
static void putSnapshot(LogBuf *b, bool withWorld) {
  static const uint8_t baseBlob[1 + 2 * 10] = {
      2,
      10, 20, 255, 90, 10, 10, 0, 0, 0, 0,
      30, 40, 255, 90, 10, 10, 0, 0, 0, 0};
  /* datalen (header + data), y, startx, endx, then the nibble RLE
   * lv_mapProcessRun reads: a high nibble of 8 is >= MAP_RUN_DIFF, so it is a
   * "same" run of 8 - MAP_RUN_SAME = 2 cells of the low nibble's terrain,
   * landing on endx 2. */
  static const uint8_t mapRun[5] = {5, 0, 0, 2, (8 << 4) | GRASS};
  static const uint8_t mapTerminator[4] = {4, 255, 255, 255};
  int i;

  putU8(b, LOG_SNAPSHOT);
  putZeros(b, 8);                    /* gmeStartDelay + gmeLength */
  putU8(b, 1); putU8(b, 0);          /* pills: count 0 */
  if (withWorld) {
    putU8(b, (uint8_t)sizeof(baseBlob));
    put(b, baseBlob, sizeof(baseBlob));
  } else {
    putU8(b, 1); putU8(b, 0);        /* bases: count 0 */
  }
  putU8(b, 1); putU8(b, 0);          /* starts: count 0 */
  if (withWorld) {
    put(b, mapRun, sizeof(mapRun));
  }
  put(b, mapTerminator, 4);
  for (i = 0; i < MAX_TANKS; i++) {  /* every slot "not in use" */
    putU8(b, 2); putU8(b, 0); putU8(b, 0);
  }
}

/* One LOG_EVENT frame holding a single [type][u16 BE len][payload] event. */
static void putEventFrame(LogBuf *b, uint8_t evType, const uint8_t *payload,
                          uint16_t payloadLen) {
  putU8(b, LOG_EVENT);
  putU8(b, 1);
  putU8(b, evType);
  putU8(b, (uint8_t)(payloadLen >> 8));
  putU8(b, (uint8_t)(payloadLen & 0xFF));
  if (payloadLen > 0) put(b, payload, payloadLen);
}

static void putBaseSetOwner(LogBuf *b, uint8_t baseIdx, uint8_t owner) {
  uint8_t payload[2];
  payload[0] = baseIdx;
  payload[1] = owner;
  putEventFrame(b, log_BaseSetOwner, payload, 2);
}

static void putNoEvents(LogBuf *b, uint8_t waitLen) {
  putU8(b, LOG_NOEVENTS);
  putU8(b, waitLen);
}

/* Wrap log.dat in a .wbv zip on disk, read it back into a heap buffer
 * (lv_screenLoadMapFromMemory takes ownership). */
static uint8_t *zipToMemory(const LogBuf *b, const char *path, size_t *outLen) {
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
      zipWriteInFileInZip(zf, b->buf, (unsigned)b->len) != ZIP_OK ||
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

static LogViewerState *loadSynthetic(const LogBuf *b, const char *path) {
  size_t zipLen = 0;
  uint8_t *zipData = zipToMemory(b, path, &zipLen);
  LogViewerState *lv;
  if (zipData == NULL) return NULL;
  lv = lv_decoderCreate(false);
  if (lv == NULL) {
    free(zipData);
    return NULL;
  }
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  if (lv_screenLoadMapFromMemory(zipData, zipLen) != TRUE) {
    lv_decoderDestroy(lv);
    return NULL;
  }
  return lv;
}

/*
 * Lobby-started log: opening snapshot has NO bases; the base table appears
 * only in the mid-stream world rewrite that ends the lobby. Playback tick
 * accounting (per the walker: snapshot/event frames +1, NOEVENTS 1+wait):
 *
 *   snapshot (with world) -> tick   1  (gameStartMs 20)
 *   NOEVENTS 101          -> tick 103
 *   BaseSetOwner idx0     -> tick 104  (ms 2080)
 *   NOEVENTS 50           -> tick 155
 *   BaseSetOwner idx1     -> tick 156  (ms 3120)
 */
int run_lv_walk_base_anchor_lobby_log(void) {
  const char *path = "lv_calib_synth_lobby.wbv";
  LogBuf b;
  LogViewerState *lv;
  uint32_t msE = 0, msL = 0;
  bool found;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, false);   /* lobby: empty world, empty base table */
  putSnapshot(&b, true);    /* the world rewrite carries the bases */
  putNoEvents(&b, 101);
  putBaseSetOwner(&b, 0, 2);
  putNoEvents(&b, 50);
  putBaseSetOwner(&b, 1, 3);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic lobby log failed to build/load");

  UT_ASSERT_MSG(lv_screenGameStartMs() == 20,
                "gameStartMs = %u (want 20)", lv_screenGameStartMs());

  /* The load-time base table is the empty lobby snapshot — the walker must
   * pick the cells up from the mid-stream world rewrite instead. */
  found = lv_walkFindBaseOwnerTimes(10, 20, 2, 1, 30, 40, 3, 1, &msE, &msL);
  UT_ASSERT_MSG(found == TRUE, "anchor walk found nothing on a lobby log");
  UT_ASSERT_MSG(msE == 2080, "first anchor ms = %u (want 2080)", msE);
  UT_ASSERT_MSG(msL == 3120, "last anchor ms = %u (want 3120)", msL);

  /* A cell no base occupies must not resolve. */
  found = lv_walkFindBaseOwnerTimes(99, 99, 2, 1, 30, 40, 3, 1, &msE, &msL);
  UT_ASSERT_MSG(found == FALSE, "walk matched a nonexistent base cell");

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/*
 * No-lobby log: the ONLY base table is the opening snapshot, consumed by the
 * loader before the event-stream start. The walker must seed its table from
 * the loaded g_lv->bs. Ticks: BaseSetOwner idx0 -> 1 (ms 20), NOEVENTS 50
 * -> 52 (a wait frame counts 1 + waitLen), BaseSetOwner idx1 -> 53 (ms 1060).
 */
int run_lv_walk_base_anchor_opening_snapshot(void) {
  const char *path = "lv_calib_synth_nolobby.wbv";
  LogBuf b;
  LogViewerState *lv;
  uint32_t msE = 0, msL = 0;
  bool found;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);    /* opening snapshot carries the bases */
  putBaseSetOwner(&b, 0, 2);
  putNoEvents(&b, 50);
  putBaseSetOwner(&b, 1, 3);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic no-lobby log failed to build/load");

  found = lv_walkFindBaseOwnerTimes(10, 20, 2, 1, 30, 40, 3, 1, &msE, &msL);
  UT_ASSERT_MSG(found == TRUE, "anchor walk found nothing on a no-lobby log");
  UT_ASSERT_MSG(msE == 20, "first anchor ms = %u (want 20)", msE);
  UT_ASSERT_MSG(msL == 1060, "last anchor ms = %u (want 1060)", msL);

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/*
 * Ordinal matching: at game over every base is handed to the winner, and a
 * base can also be recaptured by the same player later in a round — either
 * way the log carries a LATER ownership gain at the anchor's cell than the
 * capture the attribution track recorded, and matching "the last gain at
 * this cell" stretches the fitted slope (observed +10%, pushing clip times
 * past the end of the log). The k-th (cell, owner) gain is the exact event.
 * Stream: idx0/owner2 (ms 20), idx1/owner3 (ms 1060), idx1/owner3 again
 * (ms 1500 — the handover/recapture).
 */
int run_lv_walk_base_anchor_ordinal(void) {
  const char *path = "lv_calib_synth_ordinal.wbv";
  LogBuf b;
  LogViewerState *lv;
  uint32_t msE = 0, msL = 0;
  bool found;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putBaseSetOwner(&b, 0, 2);   /* tick 1  -> ms 20 */
  putNoEvents(&b, 50);         /* ticks 2..52 */
  putBaseSetOwner(&b, 1, 3);   /* tick 53 -> ms 1060: the tracked capture */
  putNoEvents(&b, 20);         /* ticks 54..74 */
  putBaseSetOwner(&b, 1, 3);   /* tick 75 -> ms 1500: handover, no record */
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic ordinal log failed to build/load");

  /* Ordinal 1 must latch the tracked capture, not the later gain. */
  found = lv_walkFindBaseOwnerTimes(10, 20, 2, 1, 30, 40, 3, 1, &msE, &msL);
  UT_ASSERT_MSG(found == TRUE, "ordinal-1 walk found nothing");
  UT_ASSERT_MSG(msL == 1060, "ordinal-1 anchor ms = %u (want 1060)", msL);

  /* Ordinal 2 reaches the later gain. */
  found = lv_walkFindBaseOwnerTimes(10, 20, 2, 1, 30, 40, 3, 2, &msE, &msL);
  UT_ASSERT_MSG(found == TRUE, "ordinal-2 walk found nothing");
  UT_ASSERT_MSG(msL == 1500, "ordinal-2 anchor ms = %u (want 1500)", msL);

  /* A different owner at the anchor cell never matches. */
  found = lv_walkFindBaseOwnerTimes(10, 20, 2, 1, 30, 40, 4, 1, &msE, &msL);
  UT_ASSERT_MSG(found == FALSE, "walk matched the wrong owner");

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/*
 * Presentation window (Hide Lobby): a two-minute lobby in front of a
 * one-minute game, so the minutes field is non-zero on both sides of the
 * window. Playback ticks, per the walker (a snapshot or event frame counts
 * +1, NOEVENTS n counts 1 + n, 20 ms a tick; the opening snapshot is consumed
 * at load and counts 0):
 *
 *   23 x NOEVENTS 249  -> tick 5750
 *   NOEVENTS 248       -> tick 5999
 *   LobbyExit frame    -> tick 6000
 *   snapshot           -> tick 6001  (gameStartMs 120020)
 *   12 x NOEVENTS 249  -> tick 9001
 *   NOEVENTS 100       -> tick 9102
 *   LOG_QUIT           -> tick 9103  (totalTimeMs 182060)
 *
 * The marker and the world rewrite sit one tick apart, the order the recorder
 * writes them in: log_LobbyExit is queued as an event and the snapshot that
 * follows flushes it. The anchor is the snapshot, so the window opens on the
 * round's first real frame rather than on the empty frame before it.
 *
 * The two times differ on that last frame: the total counts LOG_QUIT as a
 * tick and the game start does not. That matches the decoder, which advances
 * timeRunning before reading the byte, so the tick that consumes LOG_QUIT is
 * the one that ends playback and the end of the log is 182060, not the 182040
 * of the last wait.
 *
 * Window [120020, 182060), length 62040. While it is on, progress, both seeks
 * and the clock run on the game's own 0..62040; the decoder's timeRunning and
 * the times the seeks are handed stay absolute throughout.
 */
int run_lv_hide_lobby_window_mapping(void) {
  const char *path = "lv_hide_lobby_window.wbv";
  LogBuf b;
  LogViewerState *lv;
  size_t curPos, totSize;
  uint32_t curTime, totTime;
  char buf[16];
  int savedHide = lv_screenGetHideLobby();
  int i;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, false);          /* lobby: empty world, empty base table */
  for (i = 0; i < 23; i++) {
    putNoEvents(&b, 249);          /* waitLen is a uint8_t, so loop the wait */
  }
  putNoEvents(&b, 248);
  putEventFrame(&b, log_LobbyExit, NULL, 0);
  putSnapshot(&b, true);
  for (i = 0; i < 12; i++) {
    putNoEvents(&b, 249);
  }
  putNoEvents(&b, 100);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic hide-lobby log failed to build/load");

  UT_ASSERT_MSG(lv_screenGameStartMs() == 120020,
                "gameStartMs = %u (want 120020)", lv_screenGameStartMs());

  /* Straight after load the park has landed on game start, so 00:00 and the
   * first rendered frame agree. */
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(totTime == 62040, "window length = %u (want 62040)", totTime);
  UT_ASSERT_MSG(curTime == 0, "position after load = %u (want 0)", curTime);
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 120020,
                "parked at %u absolute (want 120020)",
                lv_screenGetTimeRunning());

  lv_screenSeekToPosition(1.0f);
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(curTime == 62040, "seek to 1.0 = %u (want 62040)", curTime);
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 182060,
                "seek to 1.0 = %u absolute (want 182060)",
                lv_screenGetTimeRunning());

  lv_screenSeekToPosition(0.0f);
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(curTime == 0, "seek to 0.0 = %u (want 0)", curTime);
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 120020,
                "seek to 0.0 = %u absolute (want 120020)",
                lv_screenGetTimeRunning());

  /* Highlight clip times are absolute; the seek maps them into the window. */
  lv_screenSeekToTimeMs(122040);
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(curTime == 2020, "absolute seek = %u (want 2020)", curTime);

  /* An absolute time inside the lobby clamps forward to game start. */
  lv_screenSeekToTimeMs(1000);
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(curTime == 0, "lobby-time seek = %u (want 0)", curTime);
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 120020,
                "lobby-time seek = %u absolute (want 120020)",
                lv_screenGetTimeRunning());

  lv_screenFormatTime(182060, buf, sizeof buf);
  UT_ASSERT_MSG(strcmp(buf, "01:02.04") == 0,
                "end of window formats \"%s\" (want 01:02.04)", buf);
  lv_screenFormatTime(122040, buf, sizeof buf);
  UT_ASSERT_MSG(strcmp(buf, "00:02.02") == 0,
                "mid-game formats \"%s\" (want 00:02.02)", buf);
  lv_screenFormatTime(1000, buf, sizeof buf);
  UT_ASSERT_MSG(strcmp(buf, "00:00.00") == 0,
                "lobby time formats \"%s\" (want 00:00.00)", buf);

  /* Un-tick: the whole-file numbers are back, the same instant reads three
   * minutes later (the window start), and the playhead has not moved. */
  lv_screenSetHideLobby(0);
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(totTime == 182060, "whole-file length = %u (want 182060)",
                totTime);
  UT_ASSERT_MSG(curTime == lv_screenGetTimeRunning(),
                "whole-file position = %u (want %u)", curTime,
                lv_screenGetTimeRunning());
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 120020,
                "un-tick moved the playhead to %u (want 120020)",
                lv_screenGetTimeRunning());
  lv_screenFormatTime(182060, buf, sizeof buf);
  UT_ASSERT_MSG(strcmp(buf, "03:02.06") == 0,
                "whole-file end formats \"%s\" (want 03:02.06)", buf);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * No log_LobbyExit (a pre-lobby log, or a server that never sat in one): the
 * window is the whole file, so the toggle is inert — the same progress numbers
 * either way, and no park at load.
 */
int run_lv_hide_lobby_no_lobby_fallback(void) {
  const char *path = "lv_hide_lobby_nolobby.wbv";
  LogBuf b;
  LogViewerState *lv;
  size_t onPos, onSize, offPos, offSize;
  uint32_t onTime, onTotal, offTime, offTotal;
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putBaseSetOwner(&b, 0, 2);
  putNoEvents(&b, 50);
  putBaseSetOwner(&b, 1, 3);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic no-lobby log failed to build/load");

  UT_ASSERT_MSG(lv_screenGameStartMs() == 0,
                "gameStartMs = %u (want 0)", lv_screenGameStartMs());
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 0,
                "a no-lobby log parked at %u (want 0)",
                lv_screenGetTimeRunning());

  lv_screenGetLogProgress(&onPos, &onSize, &onTime, &onTotal);
  lv_screenSetHideLobby(0);
  lv_screenGetLogProgress(&offPos, &offSize, &offTime, &offTotal);
  UT_ASSERT_MSG(onPos == offPos && onSize == offSize && onTime == offTime &&
                    onTotal == offTotal,
                "the toggle moved a no-lobby log: %u/%u on, %u/%u off",
                onTime, onTotal, offTime, offTotal);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * Marker-less lobby log: the round sat in the lobby but nothing wrote
 * log_LobbyExit, which is what a single-player recording looks like. The
 * anchor is the world rewrite itself — the first snapshot whose body carries a
 * map run — so the window still opens on the round instead of playing the
 * lobby out. Ticks: 4 x NOEVENTS 249 -> 1000, snapshot -> 1001 (20020),
 * NOEVENTS 99 -> 1101, LOG_QUIT -> 1102 (totalTimeMs 22040).
 */
int run_lv_hide_lobby_no_marker_anchor(void) {
  const char *path = "lv_hide_lobby_no_marker.wbv";
  LogBuf b;
  LogViewerState *lv;
  size_t curPos, totSize;
  uint32_t curTime, totTime;
  int savedHide = lv_screenGetHideLobby();
  int i;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, false);          /* lobby: empty world */
  for (i = 0; i < 4; i++) {
    putNoEvents(&b, 249);
  }
  putSnapshot(&b, true);           /* the world rewrite, with no marker in front */
  putNoEvents(&b, 99);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic marker-less log failed to build/load");

  UT_ASSERT_MSG(lv_screenGameStartMs() == 20020,
                "gameStartMs = %u (want 20020)", lv_screenGameStartMs());

  /* The park lands on the rewrite, so 00:00 is the round's first frame. */
  lv_screenGetLogProgress(&curPos, &totSize, &curTime, &totTime);
  UT_ASSERT_MSG(totTime == 2020, "window length = %u (want 2020)", totTime);
  UT_ASSERT_MSG(curTime == 0, "position after load = %u (want 0)", curTime);
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 20020,
                "parked at %u absolute (want 20020)",
                lv_screenGetTimeRunning());

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * No-lobby log carrying the periodic in-game snapshots the recorder writes
 * every FULL_SYNC_INTERVAL ticks. Those carry a world too, so "the first
 * snapshot with a map run" cannot be the anchor on its own: the opening
 * snapshot, which the loader consumes, is what says whether a lobby ran. It
 * carries a world here, so the round starts at tick 0 and the window is the
 * whole file.
 */
int run_lv_hide_lobby_periodic_snapshot(void) {
  const char *path = "lv_hide_lobby_periodic.wbv";
  LogBuf b;
  LogViewerState *lv;
  size_t onPos, onSize, offPos, offSize;
  uint32_t onTime, onTotal, offTime, offTotal;
  int savedHide = lv_screenGetHideLobby();
  int i;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);           /* opening: the world is already there */
  for (i = 0; i < 2; i++) {
    putNoEvents(&b, 249);
  }
  putSnapshot(&b, true);           /* periodic in-game resync, not a game start */
  putNoEvents(&b, 99);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic periodic-snapshot log failed to build/load");

  UT_ASSERT_MSG(lv_screenGameStartMs() == 0,
                "gameStartMs = %u (want 0)", lv_screenGameStartMs());
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 0,
                "a no-lobby log parked at %u (want 0)",
                lv_screenGetTimeRunning());

  lv_screenGetLogProgress(&onPos, &onSize, &onTime, &onTotal);
  lv_screenSetHideLobby(0);
  lv_screenGetLogProgress(&offPos, &offSize, &offTime, &offTotal);
  UT_ASSERT_MSG(onPos == offPos && onSize == offSize && onTime == offTime &&
                    onTotal == offTotal,
                "the toggle moved a no-lobby log: %u/%u on, %u/%u off",
                onTime, onTotal, offTime, offTotal);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * The kill and death tallies are counted as playback reads each
 * log_KillPlayer, and no snapshot carries them, so a seek back restores them
 * with the snapshot it restores from. Before that, a seek back left them as
 * they were and playing the stretch again counted its kills a second time.
 *
 *   opening snapshot -> tick   0
 *   NOEVENTS 50      -> tick  51
 *   KillPlayer 1 by 2-> tick  52  (ms 1040)
 *   NOEVENTS 50      -> tick 103
 *   snapshot         -> tick 104  (ms 2080)
 *   NOEVENTS 50      -> tick 155
 *   LOG_QUIT         -> tick 156
 */
int run_lv_kill_tally_seek(void) {
  const char *path = "lv_kill_tally_seek.wbv";
  static const uint8_t kill[2] = {1, 2};   /* victim, killer */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_KillPlayer, kill, 2);
  putNoEvents(&b, 50);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic kill log failed to build/load");

  /* The load played the whole log once, so both snapshots are indexed, and
     went back to the start without finishing it. */
  UT_ASSERT_MSG(lv_snapshotCount(&lv->snap) == 2,
                "the load indexed %d snapshots (want 2)", lv_snapshotCount(&lv->snap));
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 0 && lv_screenIsPlaying() == TRUE,
                "the load left playback at %u, playing %d",
                lv_screenGetTimeRunning(), (int)lv_screenIsPlaying());
  UT_ASSERT_MSG(lv->kills[2] == 0 && lv->deaths[1] == 0,
                "the load left kills %u deaths %u (want 0 and 0)",
                lv->kills[2], lv->deaths[1]);

  lv_screenSeekToTimeMs(3000);
  UT_ASSERT_MSG(lv_screenGetState()->kills[2] == 1 && lv_screenGetState()->deaths[1] == 1,
                "after the kill: kills %u deaths %u (want 1 and 1)",
                lv_screenGetState()->kills[2], lv_screenGetState()->deaths[1]);

  lv_screenSeekToTimeMs(500);
  UT_ASSERT_MSG(lv_screenGetState()->kills[2] == 0 && lv_screenGetState()->deaths[1] == 0,
                "back before the kill: kills %u deaths %u (want 0 and 0)",
                lv_screenGetState()->kills[2], lv_screenGetState()->deaths[1]);

  lv_screenSeekToTimeMs(3000);
  UT_ASSERT_MSG(lv_screenGetState()->kills[2] == 1 && lv_screenGetState()->deaths[1] == 1,
                "played again: kills %u deaths %u (want 1 and 1)",
                lv_screenGetState()->kills[2], lv_screenGetState()->deaths[1]);

  /* Restoring the snapshot after the kill puts its tally back. */
  lv_screenSeekToTimeMs(2100);
  UT_ASSERT_MSG(lv_screenGetState()->kills[2] == 1 && lv_screenGetState()->deaths[1] == 1,
                "from the later snapshot: kills %u deaths %u (want 1 and 1)",
                lv_screenGetState()->kills[2], lv_screenGetState()->deaths[1]);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* A running-round snapshot like putSnapshot(b, true), with slot 1 in use at
 * map column mx (0 is the server's "not on the map": a dead tank). The player
 * block is the layout lv_processSnapshot reads: two header bytes, mx, my,
 * pixel nibbles, frame, onBoat, the builder's four, the name and location as
 * pascal strings, no allies and the four stocks. */
static void putSnapshotSlot1(LogBuf *b, uint8_t mx) {
  static const uint8_t mapRun[5] = {5, 0, 0, 2, (8 << 4) | GRASS};
  static const uint8_t mapTerminator[4] = {4, 255, 255, 255};
  uint8_t player[19] = {0};
  int i;

  player[2] = mx;
  player[3] = (mx != 0) ? 10 : 0;   /* my */
  player[11] = 1;                   /* name length */
  player[12] = 'P';
  player[13] = 0;                   /* location length */
  player[14] = 0;                   /* allies */
  player[15] = 40;                  /* shells, mines, armour, trees */
  player[16] = 0;
  player[17] = 40;
  player[18] = 0;

  putU8(b, LOG_SNAPSHOT);
  putZeros(b, 8);
  putU8(b, 1); putU8(b, 0);          /* pills */
  putU8(b, 1); putU8(b, 0);          /* bases */
  putU8(b, 1); putU8(b, 0);          /* starts */
  put(b, mapRun, sizeof(mapRun));
  put(b, mapTerminator, 4);
  for (i = 0; i < MAX_TANKS; i++) {
    if (i == 1) {
      putU8(b, (uint8_t)sizeof(player));
      put(b, player, sizeof(player));
    } else {
      putU8(b, 2); putU8(b, 0); putU8(b, 0);
    }
  }
}

/*
 * Whether a tank is alive is what the game view's death overlay reads. A
 * snapshot marked a tank on the map alive but never marked one off it dead,
 * so a seek back to a moment it was dead showed it alive.
 *
 *   opening snapshot, slot 1 on the map  -> tick   0
 *   NOEVENTS 50                          -> tick  51
 *   KillPlayer 1 by 2                    -> tick  52  (ms 1040)
 *   NOEVENTS 50                          -> tick 103
 *   snapshot, slot 1 off the map         -> tick 104  (ms 2080)
 *   NOEVENTS 50                          -> tick 155
 *   snapshot, slot 1 on the map          -> tick 156  (ms 3120)
 *   NOEVENTS 50                          -> tick 207
 *   LOG_QUIT                             -> tick 208
 */
int run_lv_alive_seek(void) {
  const char *path = "lv_alive_seek.wbv";
  static const uint8_t kill[2] = {1, 2};
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshotSlot1(&b, 10);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_KillPlayer, kill, 2);
  putNoEvents(&b, 50);
  putSnapshotSlot1(&b, 0);
  putNoEvents(&b, 50);
  putSnapshotSlot1(&b, 10);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic alive log failed to build/load");

  lv_screenSeekToTimeMs(500);
  UT_ASSERT_MSG(lv_screenGetState()->gameViewHud[1].alive,
                "slot 1 not alive before the kill");
  lv_screenSeekToTimeMs(1500);
  UT_ASSERT_MSG(!lv_screenGetState()->gameViewHud[1].alive,
                "slot 1 alive after the kill");
  lv_screenSeekToTimeMs(3500);
  UT_ASSERT_MSG(lv_screenGetState()->gameViewHud[1].alive,
                "slot 1 not alive after the last snapshot");

  /* Back to the snapshot that has it off the map. */
  lv_screenSeekToTimeMs(2100);
  UT_ASSERT_MSG(!lv_screenGetState()->gameViewHud[1].alive,
                "slot 1 alive at the snapshot that has it dead");

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * The load a step at a time, as the viewer runs it to draw a progress bar: the
 * stages come in order, each reports how far through it is, and the log ends
 * up as the one-call load leaves it. Same log as run_lv_kill_tally_seek.
 */
int run_lv_load_steps(void) {
  const char *path = "lv_load_steps.wbv";
  static const uint8_t kill[2] = {1, 2};
  LogBuf b;
  LogViewerState *lv;
  uint8_t *zipData;
  size_t zipLen = 0;
  LvLoadStage stage, lastStage = LV_LOAD_UNZIP;
  float fraction;
  int steps = 0;
  bool sawScan = FALSE, sawPlay = FALSE;
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_KillPlayer, kill, 2);
  putNoEvents(&b, 50);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  zipData = zipToMemory(&b, path, &zipLen);
  UT_ASSERT_MSG(zipData != NULL, "synthetic log failed to build");
  lv = lv_decoderCreate(false);
  UT_ASSERT_MSG(lv != NULL, "lv_decoderCreate returned NULL");
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  UT_ASSERT_MSG(lv_screenLoadMapFromMemoryBegin(zipData, zipLen) == TRUE,
                "the load did not begin");

  while (lv_screenLoadStep() > 0) {
    steps++;
    UT_ASSERT_MSG(steps < 1000, "the load never finished");
    lv_screenLoadProgress(&stage, &fraction);
    UT_ASSERT_MSG(stage >= lastStage, "stage went from %d back to %d",
                  (int)lastStage, (int)stage);
    UT_ASSERT_MSG(fraction >= 0.0f && fraction <= 1.0f,
                  "stage %d fraction %f", (int)stage, (double)fraction);
    if (stage == LV_LOAD_SCAN) sawScan = TRUE;
    if (stage == LV_LOAD_PLAY) sawPlay = TRUE;
    lastStage = stage;
  }
  UT_ASSERT_MSG(sawScan && sawPlay, "stages seen: scan %d play %d",
                (int)sawScan, (int)sawPlay);

  UT_ASSERT_MSG(lv_screenGetState()->totalTimeMs == 3120,
                "total %u (want 3120)", lv_screenGetState()->totalTimeMs);
  UT_ASSERT_MSG(lv_snapshotCount(&lv->snap) == 2,
                "the load indexed %d snapshots (want 2)", lv_snapshotCount(&lv->snap));
  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 0 && lv_screenIsPlaying() == TRUE,
                "the load left playback at %u, playing %d",
                lv_screenGetTimeRunning(), (int)lv_screenIsPlaying());
  /* A step after the end does nothing. */
  UT_ASSERT(lv_screenLoadStep() == -1);

  /* Closing the log part way ends the load: the next step has nothing to do,
     so a host does not take the closed log for a loaded one. */
  zipData = zipToMemory(&b, path, &zipLen);
  UT_ASSERT_MSG(zipData != NULL, "synthetic log failed to build again");
  UT_ASSERT(lv_screenLoadMapFromMemoryBegin(zipData, zipLen) == TRUE);
  UT_ASSERT(lv_screenLoadStep() == 1);
  lv_screenCloseLog();
  UT_ASSERT_MSG(lv_screenLoadStep() == -1, "a step after the close still ran");

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* A running-round snapshot like putSnapshot(b, true) with a start delay and a
 * time limit, in ticks, in its first eight bytes (big-endian). */
static void putSnapshotTimes(LogBuf *b, int32_t delay, int32_t length) {
  size_t at = b->len;
  int i;
  putSnapshot(b, true);
  for (i = 0; i < 4; i++) {
    b->buf[at + 1 + i] = (uint8_t)((uint32_t)delay >> (24 - 8 * i));
    b->buf[at + 5 + i] = (uint8_t)((uint32_t)length >> (24 - 8 * i));
  }
}

static void putNoEventsLong(LogBuf *b, uint16_t waitLen) {
  putU8(b, LOG_NOEVENTS_LONG);
  putU8(b, (uint8_t)(waitLen & 0xFF));   /* little-endian */
  putU8(b, (uint8_t)(waitLen >> 8));
}

/*
 * A forward seek fast-forwards through a wait in one go rather than a tick at
 * a time. It must land exactly where ticking would: the same time, read
 * position, reader state and wait left, and the same start delay and time
 * limit, which count down a tick at a time and start the limit on the tick
 * the delay reaches 0. The log has only its opening snapshot, so every seek
 * forward from 0 fast-forwards. Targets fall inside waits, on their edges and
 * either side of the delay running out.
 */
int run_lv_fast_forward_waits(void) {
  const char *path = "lv_fast_forward_waits.wbv";
  static const uint8_t kill[2] = {1, 2};
  static const uint32_t targets[] = {
    20, 40, 1000, 1980, 2000, 2020, 2040, 4000, 6020, 6040, 6060,
    9000, 10060, 10080, 30000, 40000, 50000, 70000
  };
  LogBuf b;
  LogViewerState *lv;
  size_t i;
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshotTimes(&b, 100, 2000);   /* 2 s delay, then a 40 s limit */
  putNoEventsLong(&b, 300);
  putEventFrame(&b, log_KillPlayer, kill, 2);
  putNoEvents(&b, 200);
  putNoEventsLong(&b, 1000);
  putEventFrame(&b, log_KillPlayer, kill, 2);
  putNoEventsLong(&b, 2500);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic wait log failed to build/load");

  /* The snapshot's delay and limit are what the countdowns start from. */
  lv_screenSeekToTimeMs(0);
  UT_ASSERT_MSG(lv->gmeStartDelay == 100 && lv->gmeLength == 2000,
                "at 0: delay %d limit %d (want 100 and 2000)",
                lv->gmeStartDelay, lv->gmeLength);

  for (i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
    uint32_t t = targets[i];
    uint32_t tickedTime, tickedWait;
    int32_t  tickedDelay, tickedLength;
    size_t   tickedPos;
    int      tickedState;

    lv_screenSeekToTimeMs(0);
    while (lv->timeRunning < t && lv->isPlaying == TRUE) {
      lv_screenLogTick();
    }
    tickedTime   = lv->timeRunning;
    tickedDelay  = lv->gmeStartDelay;
    tickedLength = lv->gmeLength;
    tickedPos    = lv_logGetCurrentPosition();
    tickedState  = (int)lv->state;
    tickedWait   = lv->waitLen;

    lv_screenSeekToTimeMs(0);
    lv_screenSeekToTimeMs(t);
    UT_ASSERT_MSG(lv->timeRunning == tickedTime && lv->gmeStartDelay == tickedDelay &&
                      lv->gmeLength == tickedLength &&
                      lv_logGetCurrentPosition() == tickedPos &&
                      (int)lv->state == tickedState && lv->waitLen == tickedWait,
                  "seek to %u: time %u/%u delay %d/%d limit %d/%d pos %zu/%zu "
                  "state %d/%d wait %u/%u (seek/ticked)",
                  t, lv->timeRunning, tickedTime, lv->gmeStartDelay, tickedDelay,
                  lv->gmeLength, tickedLength, lv_logGetCurrentPosition(), tickedPos,
                  (int)lv->state, tickedState, (unsigned)lv->waitLen, tickedWait);
  }

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * A snapshot whose map runs match the last ones applied, with nothing written
 * to the map since, is stepped over rather than applied again. One that
 * matches byte for byte after a log_MapChange must still be applied, or the
 * changed tile would outlive the snapshot that puts it back. putSnapshot's
 * one run makes (0,0) and (1,0) grass.
 *
 *   opening snapshot              -> tick   0
 *   NOEVENTS 50                   -> tick  51
 *   the same snapshot             -> tick  52  (ms 1040, stepped over)
 *   NOEVENTS 50                   -> tick 103
 *   MapChange (0,0) to road       -> tick 104  (ms 2080)
 *   NOEVENTS 50                   -> tick 155
 *   the same snapshot             -> tick 156  (ms 3120, must apply)
 *   NOEVENTS 50                   -> tick 207
 *   LOG_QUIT                      -> tick 208
 */
int run_lv_same_map_runs(void) {
  const char *path = "lv_same_map_runs.wbv";
  static const uint8_t toRoad[3] = {0, 0, ROAD};
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_MapChange, toRoad, 3);
  putNoEvents(&b, 50);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic map log failed to build/load");
  UT_ASSERT_MSG(lv_snapshotCount(&lv->snap) == 3,
                "the load indexed %d snapshots (want 3)", lv_snapshotCount(&lv->snap));

  lv_screenSeekToTimeMs(1500);
  UT_ASSERT_MSG(lv_mapGetPos(&lv->mp, 0, 0) == GRASS, "at 1500 (0,0) is %u (want grass)",
                (unsigned)lv_mapGetPos(&lv->mp, 0, 0));
  lv_screenSeekToTimeMs(2500);
  UT_ASSERT_MSG(lv_mapGetPos(&lv->mp, 0, 0) == ROAD, "at 2500 (0,0) is %u (want road)",
                (unsigned)lv_mapGetPos(&lv->mp, 0, 0));

  /* Playing across the last snapshot puts the grass back... */
  while (lv->timeRunning < 3500 && lv->isPlaying == TRUE) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(lv_mapGetPos(&lv->mp, 0, 0) == GRASS,
                "played past 3120 (0,0) is %u (want grass)",
                (unsigned)lv_mapGetPos(&lv->mp, 0, 0));

  /* ...and so does a seek that restores from it, from the road. */
  lv_screenSeekToTimeMs(2500);
  UT_ASSERT(lv_mapGetPos(&lv->mp, 0, 0) == ROAD);
  lv_screenSeekToTimeMs(3500);
  UT_ASSERT_MSG(lv_mapGetPos(&lv->mp, 0, 0) == GRASS,
                "seek to 3500 (0,0) is %u (want grass)",
                (unsigned)lv_mapGetPos(&lv->mp, 0, 0));

  /* Back to before the change, from a map nothing has touched since its last
     snapshot: the restore steps over the same runs and the grass stays. */
  lv_screenSeekToTimeMs(1500);
  UT_ASSERT_MSG(lv_mapGetPos(&lv->mp, 0, 0) == GRASS && lv_mapGetPos(&lv->mp, 1, 0) == GRASS,
                "back at 1500 (0,0) is %u and (1,0) %u (want grass)",
                (unsigned)lv_mapGetPos(&lv->mp, 0, 0), (unsigned)lv_mapGetPos(&lv->mp, 1, 0));

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* One log_PlayerJoined event: slot, 2-char country, account flags, reserved,
 * then the name as a pascal string (the layout screen.c's decode reads). */
static void putPlayerJoined(LogBuf *b, uint8_t slot, const char *name) {
  uint8_t payload[5 + 1 + 255];
  size_t nameLen = strlen(name);
  payload[0] = slot;
  payload[1] = 'G';
  payload[2] = 'B';
  payload[3] = 0;
  payload[4] = 0;
  payload[5] = (uint8_t)nameLen;
  memcpy(payload + 6, name, nameLen);
  putEventFrame(b, log_PlayerJoined, payload, (uint16_t)(6 + nameLen));
}

/*
 * A player who joins after the round starts is not in the live roster while the
 * playhead is parked at game start, which is where the round summary is emitted
 * from. The load-time name walk reads the join event out of the log itself, so
 * the name is available regardless of the playhead.
 *
 *   LobbyExit frame  -> tick   1
 *   snapshot         -> tick   2  (gameStartMs 40, where the load parks)
 *   NOEVENTS 100     -> tick 103
 *   PlayerJoined     -> tick 104
 */
int run_lv_logged_name_from_join_event(void) {
  const char *path = "lv_logged_name_join.wbv";
  LogBuf b;
  LogViewerState *lv;
  char logged[PLAYER_NAME_LEN];
  char live[PLAYER_NAME_LEN];
  int savedHide = lv_screenGetHideLobby();

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, false);   /* lobby: every slot not in use */
  putEventFrame(&b, log_LobbyExit, NULL, 0);
  putSnapshot(&b, true);    /* the world rewrite the round starts on */
  putNoEvents(&b, 100);
  putPlayerJoined(&b, 3, "Chapu");
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic join log failed to build/load");

  UT_ASSERT_MSG(lv_screenGetTimeRunning() == 40,
                "parked at %u (want 40, the game start)",
                lv_screenGetTimeRunning());

  /* The playhead has not reached the join, so the live roster is empty here. */
  lv_screenGetPlayerName(live, 3, sizeof(live));
  UT_ASSERT_MSG(strcmp(live, NO_TANK) == 0,
                "live roster named slot 3 '%s' at game start (want %s)", live,
                NO_TANK);

  UT_ASSERT_MSG(lv_screenGetLoggedPlayerName(3, logged, sizeof(logged)) == TRUE,
                "the log's own join event did not name slot 3");
  UT_ASSERT_MSG(strcmp(logged, "Chapu") == 0,
                "logged name = '%s' (want 'Chapu')", logged);

  /* A slot the log never named has nothing to report. */
  UT_ASSERT_MSG(lv_screenGetLoggedPlayerName(5, logged, sizeof(logged)) == FALSE,
                "slot 5 reported a name '%s' from a log that never joined it",
                logged);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* One log_GameSettings event: the pascal-form blob the writer emits, a length
 * byte then the settings bytes (layout in docs/replay-format.md). */
static void putGameSettings(LogBuf *b, const uint8_t *settings, uint8_t len) {
  uint8_t payload[1 + 255];
  payload[0] = len;
  memcpy(payload + 1, settings, len);
  putEventFrame(b, log_GameSettings, payload, (uint16_t)(1 + len));
}

/* The lobby's opening settings and the set the round is played under, as the
 * host would leave them after editing the visibility rules, the game type and
 * the time limit in the lobby. */
static const uint8_t s_settingsOpened[14] = {
    0x0C,             /* pill always, base off, ally always, no classic/trees */
    0x00, 0x1E,       /* pill decay 30s */
    0x00, 0x1E,       /* base decay 30s */
    0x00, 0x1E,       /* ally decay 30s */
    0x01,             /* game type: open */
    0x00,             /* ai: none */
    0x01,             /* flags: hidden mines */
    0x00, 0x00,       /* time minutes (no limit set) */
    0x00, 0x00        /* lobby locks */
};
static const uint8_t s_settingsPlayed[14] = {
    0xF9,             /* pill key, base decay, ally off, classic, trees */
    0x00, 0x0F,       /* pill decay 15s */
    0x00, 0x2D,       /* base decay 45s */
    0x00, 0x3C,       /* ally decay 60s */
    0x03,             /* game type: strict tournament */
    0x02,             /* ai: yes, advantage */
    0x0A,             /* flags: time limit on, ranked */
    0x00, 0x0C,       /* time limit 12 minutes */
    0x0A, 0x41        /* lobby locks */
};

/*
 * The settings a round was played under are the last log_GameSettings the file
 * holds: the lobby writes one when it opens and another when the round starts,
 * and a seek into the round restores from a snapshot that is past both. So the
 * load-time walk has to carry them, and what it collects has to survive the
 * replay of the earlier event the playhead crosses on its way in.
 */
int run_lv_game_settings_from_walk(void) {
  const char *path = "lv_game_settings.wbv";
  LogBuf b;
  LogViewerState *lv;
  BYTE got[LV_GAME_SETTINGS_MAX];
  int len;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, false);   /* lobby: empty world */
  putGameSettings(&b, s_settingsOpened, (uint8_t)sizeof(s_settingsOpened));
  putNoEvents(&b, 50);
  putEventFrame(&b, log_LobbyExit, NULL, 0);
  putGameSettings(&b, s_settingsPlayed, (uint8_t)sizeof(s_settingsPlayed));
  putSnapshot(&b, true);    /* the world rewrite the round starts on */
  putNoEvents(&b, 100);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic settings log failed to build/load");

  len = lv_screenGetGameSettings(got, (int)sizeof(got));
  UT_ASSERT_MSG(len == (int)sizeof(s_settingsPlayed),
                "collected %d settings bytes (want %d)", len,
                (int)sizeof(s_settingsPlayed));
  UT_ASSERT_MSG(memcmp(got, s_settingsPlayed, sizeof(s_settingsPlayed)) == 0,
                "the store holds the lobby's opening settings, not the last "
                "event in the file");

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/* One log_MapName event: the map's name in pascal form. */
static void putMapName(LogBuf *b, const char *name) {
  uint8_t payload[1 + 255];
  uint8_t len = (uint8_t)strlen(name);
  payload[0] = len;
  memcpy(payload + 1, name, len);
  putEventFrame(b, log_MapName, payload, (uint16_t)(1 + len));
}

/*
 * The header names the map that was loaded when the log opened, and a log that
 * opened in the lobby was started before the host chose the round's map. The
 * round start writes log_MapName with the map that is played, and the load-time
 * walk has to take it over the header's, before the game information is set
 * up and whatever the playhead does afterwards.
 */
int run_lv_map_name_from_walk(void) {
  const char *path = "lv_map_name.wbv";
  LogBuf b;
  LogViewerState *lv;
  char got[64];
  int i;

  b.len = 0;
  putHeader(&b);            /* the header names "Test" */
  putSnapshot(&b, false);   /* lobby: empty world */
  putNoEvents(&b, 50);
  putEventFrame(&b, log_LobbyExit, NULL, 0);
  putMapName(&b, "Chew Toy 3");
  putSnapshot(&b, true);    /* the world rewrite the round starts on */
  putNoEvents(&b, 100);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic map name log failed to build/load");

  lv_screenGetMapName(got);
  UT_ASSERT_MSG(strcmp(got, "Chew Toy 3") == 0,
                "the viewer reports map '%s', not the one the round started on",
                got);

  /* Playing through the record leaves the name as the walk set it. */
  for (i = 0; i < 400; i++) {
    lv_screenLogTick();
  }
  lv_screenGetMapName(got);
  UT_ASSERT_MSG(strcmp(got, "Chew Toy 3") == 0,
                "playback left the viewer reporting map '%s'", got);

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/*
 * A log written before the event existed carries no such record and shows the
 * header's name, including one opened straight after a log that had the
 * record. A name longer than the viewer's field is cut to it.
 */
int run_lv_map_name_absent(void) {
  const char *withPath = "lv_map_name_with.wbv";
  const char *withoutPath = "lv_map_name_without.wbv";
  LogBuf b;
  LogViewerState *lv;
  char got[64];
  char longName[101];

  memset(longName, 'm', sizeof(longName) - 1);
  longName[sizeof(longName) - 1] = '\0';

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putMapName(&b, longName);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, withPath);
  UT_ASSERT_MSG(lv != NULL, "synthetic map name log failed to build/load");
  lv_screenGetMapName(got);
  UT_ASSERT_MSG(strlen(got) == sizeof(got) - 1 &&
                    strncmp(got, longName, sizeof(got) - 1) == 0,
                "a long map name came back %d characters long",
                (int)strlen(got));
  lv_decoderDestroy(lv);

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, withoutPath);
  UT_ASSERT_MSG(lv != NULL, "synthetic name-free log failed to build/load");
  lv_screenGetMapName(got);
  UT_ASSERT_MSG(strcmp(got, "Test") == 0,
                "a log with no map name record reports '%s', not its header's",
                got);

  lv_decoderDestroy(lv);
  remove(withPath);
  remove(withoutPath);
  return 0;
}

/* What a log whose header names a map longer than the viewer's field has to
 * show once it is loaded: the first 63 bytes of the name, nothing written past
 * the field, and the records after the header read from the right place. The
 * base anchors are the ones of run_lv_walk_base_anchor_opening_snapshot. */
static int checkLongHeaderNameLoad(LogViewerState *lv, const char *longName,
                                   const char *how) {
  char got[64];
  uint32_t msE = 0, msL = 0;
  bool found;
  int i;

  lv_screenGetMapName(got);
  UT_ASSERT_MSG(strlen(got) == sizeof(got) - 1 &&
                    strncmp(got, longName, sizeof(got) - 1) == 0,
                "%s: a long header map name came back %d characters long", how,
                (int)strlen(got));
  UT_ASSERT_MSG(lv->mapName[sizeof(lv->mapName) - 1] == '\0',
                "%s: the map name field is not terminated", how);
  /* Nothing sets logFileName, and it lies within the 200 bytes after the start
     of mapName, so a name copied whole would land in it. */
  UT_ASSERT_MSG(lv->logFileName[0] == '\0',
                "%s: the header map name ran past its field", how);
  UT_ASSERT_MSG(lv->gt == 1 && lv->maxPlayers == MAX_TANKS &&
                    lv->versionMajor == 2 && lv->versionMinor == 0 &&
                    lv->versionRevision == 2,
                "%s: the header fields after the name read shifted", how);

  found = lv_walkFindBaseOwnerTimes(10, 20, 2, 1, 30, 40, 3, 1, &msE, &msL);
  UT_ASSERT_MSG(found == TRUE, "%s: the anchor walk found nothing", how);
  UT_ASSERT_MSG(msE == 20, "%s: first anchor ms = %u (want 20)", how, msE);
  UT_ASSERT_MSG(msL == 1060, "%s: last anchor ms = %u (want 1060)", how, msL);

  for (i = 0; i < 200; i++) {
    lv_screenLogTick();
  }
  lv_screenGetMapName(got);
  UT_ASSERT_MSG(strlen(got) == sizeof(got) - 1 &&
                    strncmp(got, longName, sizeof(got) - 1) == 0,
                "%s: playback left the map name %d characters long", how,
                (int)strlen(got));
  return 0;
}

/*
 * The header states its map name's length in one byte, so it can name up to
 * 255 bytes, and the viewer's field holds 63. Such a header loads, by both the
 * in-memory loader and the file loader, shows the name cut to the field, and
 * plays back from the right place.
 */
int run_lv_map_name_long_header(void) {
  const char *path = "lv_map_name_long_header.wbv";
  LogBuf b;
  LogViewerState *lv;
  char longName[201];
  int rc;

  memset(longName, 'm', sizeof(longName) - 1);
  longName[sizeof(longName) - 1] = '\0';

  b.len = 0;
  putHeaderNamed(&b, longName);
  putSnapshot(&b, true);    /* opening snapshot carries the bases */
  putBaseSetOwner(&b, 0, 2);
  putNoEvents(&b, 50);
  putBaseSetOwner(&b, 1, 3);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "the long header name log failed to build/load");
  rc = checkLongHeaderNameLoad(lv, longName, "memory load");
  if (rc != 0) {
    return rc;
  }

  /* loadSynthetic left the .wbv on disk: the file loader reads the header
     with its own copy of the same steps. */
  UT_ASSERT_MSG(lv_screenLoadMap((char *)path, 4) == TRUE,
                "the long header name log failed to load from its file");
  rc = checkLongHeaderNameLoad(lv, longName, "file load");
  if (rc != 0) {
    return rc;
  }

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/*
 * A log written before the event existed carries no settings, and opening one
 * after a log that did must not leave the earlier log's settings on show.
 */
int run_lv_game_settings_absent(void) {
  const char *withPath = "lv_game_settings_with.wbv";
  const char *withoutPath = "lv_game_settings_without.wbv";
  LogBuf b;
  LogViewerState *lv;
  BYTE got[LV_GAME_SETTINGS_MAX];

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putGameSettings(&b, s_settingsPlayed, (uint8_t)sizeof(s_settingsPlayed));
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, withPath);
  UT_ASSERT_MSG(lv != NULL, "synthetic settings log failed to build/load");
  UT_ASSERT_MSG(lv_screenGetGameSettings(got, (int)sizeof(got)) ==
                    (int)sizeof(s_settingsPlayed),
                "the settings log reported no settings");
  lv_decoderDestroy(lv);

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, withoutPath);
  UT_ASSERT_MSG(lv != NULL, "synthetic settings-free log failed to build/load");
  UT_ASSERT_MSG(lv_screenGetGameSettings(got, (int)sizeof(got)) == 0,
                "a log with no settings event reported the previous log's");

  lv_decoderDestroy(lv);
  remove(withPath);
  remove(withoutPath);
  return 0;
}

/*
 * The viewer reads log_PlayerLag records into each player's track, and the
 * value at the playhead is the last record at or before it. A record longer
 * than four bytes (from a later writer) is read for its first four.
 */
int run_lv_player_lag_read(void) {
  const char *path = "lv_player_lag.wbv";
  static const uint8_t first[4] = {2, 0x01, 0x2C, 5};          /* 300 ms, 5 */
  static const uint8_t second[6] = {2, 0x00, 0x28, 1, 9, 9};   /* 40 ms, 1 */
  LogBuf b;
  LogViewerState *lv;
  int rtt = -1;
  int behind = -1;
  int i;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_PlayerLag, first, 4);
  putNoEvents(&b, 100);
  putEventFrame(&b, log_PlayerLag, second, 6);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic lag log failed to build/load");

  UT_ASSERT_MSG(lv_screenLagRecorded(), "the load did not see the records");
  UT_ASSERT_MSG(!lv_screenPlayerLagNow(2, &rtt, &behind),
                "player 2 has a value before the first record");
  UT_ASSERT_MSG(!lv_screenPlayerLagNow(1, &rtt, &behind),
                "player 1 has a value with no record");

  for (i = 0; i < 80; i++) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(lv_screenPlayerLagNow(2, &rtt, &behind),
                "player 2 has no value after the first record");
  UT_ASSERT_MSG(rtt == 300 && behind == 100,
                "after the first record: rtt %d behind %d (want 300, 100)",
                rtt, behind);

  for (i = 0; i < 120; i++) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(lv_screenPlayerLagNow(2, &rtt, &behind),
                "player 2 has no value after the second record");
  UT_ASSERT_MSG(rtt == 40 && behind == 20,
                "after the second record: rtt %d behind %d (want 40, 20)",
                rtt, behind);

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/* The Tank panel's lag graph has the playhead at its middle sample, half
 * the span before it and half after. A sample is empty before the start of
 * the recording, before the player's first record and after the last time
 * the viewer has read; between records it has the earlier record's value. */
int run_lv_lag_graph_window(void) {
  static LvPlayerLag g;
  LvLagTrack t;
  const LvLagRecord *r;
  const int half = LV_LAG_GRAPH_SPAN_MS / 2;
  int i;

  memset(&t, 0, sizeof(t));
  UT_ASSERT(LV_LAG_GRAPH_SAMPLES % 2 == 1);
  /* The window from the playhead. */
  UT_ASSERT(lv_lagGraphStartMs(100000) == 100000 - half);
  UT_ASSERT(lv_lagGraphStartMs(1000) == 1000 - half);   /* below 0 */
  UT_ASSERT(lv_lagGraphSampleMs(lv_lagGraphStartMs(100000), LV_LAG_GRAPH_MID) == 100000);
  UT_ASSERT(lv_lagGraphSampleMs(lv_lagGraphStartMs(100000), 0) == 100000 - half);
  UT_ASSERT(lv_lagGraphSampleMs(lv_lagGraphStartMs(100000), LV_LAG_GRAPH_SAMPLES - 1) ==
            100000 + half);
  /* The sample under a place across the graph. */
  UT_ASSERT(lv_lagGraphSampleAt(-0.5f) == 0);
  UT_ASSERT(lv_lagGraphSampleAt(0.0f) == 0);
  UT_ASSERT(lv_lagGraphSampleAt(0.5f) == LV_LAG_GRAPH_MID);
  UT_ASSERT(lv_lagGraphSampleAt(1.0f) == LV_LAG_GRAPH_SAMPLES - 1);
  UT_ASSERT(lv_lagGraphSampleAt(2.0f) == LV_LAG_GRAPH_SAMPLES - 1);

  /* Records at 10 s (40 ms, rewind 2) and 20 s (80 ms, rewind 4). */
  UT_ASSERT(lv_lagTrackAdd(&t, 10000, 40, 2, true));
  UT_ASSERT(lv_lagTrackAdd(&t, 20000, 80, 4, true));
  /* The value at a time: before the start, before the first record, at
     and between records, after the last record but read, and not read. */
  UT_ASSERT(lv_lagTrackValueAt(&t, -1, 60000) == NULL);
  UT_ASSERT(lv_lagTrackValueAt(&t, 9999, 60000) == NULL);
  r = lv_lagTrackValueAt(&t, 10000, 60000);
  UT_ASSERT(r != NULL && r->rttMs == 40);
  r = lv_lagTrackValueAt(&t, 15000, 60000);
  UT_ASSERT(r != NULL && r->rttMs == 40 && r->rewind == 2);
  r = lv_lagTrackValueAt(&t, 20000, 60000);
  UT_ASSERT(r != NULL && r->rttMs == 80);
  r = lv_lagTrackValueAt(&t, 60000, 60000);
  UT_ASSERT(r != NULL && r->rttMs == 80);
  UT_ASSERT(lv_lagTrackValueAt(&t, 60001, 60000) == NULL);

  /* The playhead at 15 s, every record read (a loaded file to 120 s). */
  lv_lagGraphFill(&g, &t, 15000, 120000);
  UT_ASSERT(g.graphStartMs == 15000 - half);
  for (i = 0; i < LV_LAG_GRAPH_SAMPLES; i++) {
    int64_t ms = lv_lagGraphSampleMs(g.graphStartMs, i);
    if (ms < 10000) {
      UT_ASSERT(!g.graphHas[i]);
    } else if (ms < 20000) {
      UT_ASSERT(g.graphHas[i] && g.graph[i] == 40.0f && g.graphBehind[i] == 40);
    } else {
      UT_ASSERT(g.graphHas[i] && g.graph[i] == 80.0f && g.graphBehind[i] == 80);
    }
  }
  UT_ASSERT(g.graphHas[LV_LAG_GRAPH_MID] && g.graph[LV_LAG_GRAPH_MID] == 40.0f);
  UT_ASSERT(g.graphMax == 80.0f);   /* the record ahead of the playhead counts */

  /* A live feed: read only up to the playhead, so the half after it is
     empty and the playhead keeps the middle. */
  lv_lagGraphFill(&g, &t, 15000, 15000);
  UT_ASSERT(g.graphHas[LV_LAG_GRAPH_MID] && g.graph[LV_LAG_GRAPH_MID] == 40.0f);
  for (i = LV_LAG_GRAPH_MID + 1; i < LV_LAG_GRAPH_SAMPLES; i++) {
    UT_ASSERT(!g.graphHas[i]);
  }
  UT_ASSERT(g.graphMax == 40.0f);
  /* A known end before the playhead is taken as the playhead. */
  lv_lagGraphFill(&g, &t, 15000, 0);
  UT_ASSERT(g.graphHas[LV_LAG_GRAPH_MID]);

  /* No records: every sample empty, the scale at least 1. */
  lv_lagTrackClear(&t);
  lv_lagGraphFill(&g, &t, 15000, 120000);
  for (i = 0; i < LV_LAG_GRAPH_SAMPLES; i++) {
    UT_ASSERT(!g.graphHas[i]);
  }
  UT_ASSERT(g.graphMax == 1.0f);
  return 0;
}

/* A track keeps its records in time order, finds the one in effect at a
 * time, and takes a second read at one time as the same record. */
int run_lv_lag_track(void) {
  LvLagTrack t;
  const LvLagRecord *r;

  memset(&t, 0, sizeof(t));
  UT_ASSERT(lv_lagTrackAt(&t, 100) == NULL);
  UT_ASSERT(lv_lagTrackAdd(&t, 200, 50, 2, true));
  UT_ASSERT(lv_lagTrackAdd(&t, 1000, 90, 4, true));
  UT_ASSERT(lv_lagTrackAdd(&t, 600, 70, 3, true));   /* read out of order */
  UT_ASSERT(t.count == 3);
  UT_ASSERT(lv_lagTrackAt(&t, 199) == NULL);
  r = lv_lagTrackAt(&t, 200);
  UT_ASSERT(r != NULL && r->rttMs == 50);
  r = lv_lagTrackAt(&t, 999);
  UT_ASSERT(r != NULL && r->rttMs == 70 && r->rewind == 3);
  r = lv_lagTrackAt(&t, 5000);
  UT_ASSERT(r != NULL && r->rttMs == 90);

  /* A seek back reads the record at 600 again: no second record. */
  UT_ASSERT(lv_lagTrackAdd(&t, 600, 75, 3, true));
  UT_ASSERT(t.count == 3);
  r = lv_lagTrackAt(&t, 600);
  UT_ASSERT(r != NULL && r->rttMs == 75);

  /* Without unlessPresent a second record goes after the first. */
  UT_ASSERT(lv_lagTrackAdd(&t, 600, 80, 3, false));
  UT_ASSERT(t.count == 4);
  r = lv_lagTrackAt(&t, 600);
  UT_ASSERT(r != NULL && r->rttMs == 80);

  lv_lagTrackClear(&t);
  UT_ASSERT(t.count == 0 && t.recs == NULL);
  return 0;
}

/* The history ring finds the newest frame at or before a time, keeps only
 * LV_LAG_FRAMES frames, and starts again when playback goes back. */
int run_lv_lag_ring(void) {
  static LvLagRing r;
  const LvLagFrame *f;
  int i;

  lv_lagRingClear(&r);
  UT_ASSERT(lv_lagRingFind(&r, 100) == NULL);
  for (i = 1; i <= LV_LAG_FRAMES + 8; i++) {
    LvLagFrame *n = lv_lagRingPush(&r, (uint32_t)i * LV_LAG_ENTRY_MS);
    n->shellCount = i;
  }
  UT_ASSERT(r.count == LV_LAG_FRAMES);

  /* The newest. */
  f = lv_lagRingFind(&r, (uint32_t)(LV_LAG_FRAMES + 8) * LV_LAG_ENTRY_MS);
  UT_ASSERT(f != NULL && f->shellCount == LV_LAG_FRAMES + 8);
  /* Five entries back, and a time between two entries. */
  f = lv_lagRingFind(&r, (uint32_t)(LV_LAG_FRAMES + 3) * LV_LAG_ENTRY_MS);
  UT_ASSERT(f != NULL && f->shellCount == LV_LAG_FRAMES + 3);
  f = lv_lagRingFind(&r, (uint32_t)(LV_LAG_FRAMES + 3) * LV_LAG_ENTRY_MS + 7);
  UT_ASSERT(f != NULL && f->shellCount == LV_LAG_FRAMES + 3);
  /* The oldest held, and one before it, which the ring no longer has. */
  f = lv_lagRingFind(&r, 9u * LV_LAG_ENTRY_MS);
  UT_ASSERT(f != NULL && f->shellCount == 9);
  UT_ASSERT(lv_lagRingFind(&r, 8u * LV_LAG_ENTRY_MS) == NULL);

  /* A seek back: the frames held are of a later time. */
  f = lv_lagRingPush(&r, 5u * LV_LAG_ENTRY_MS);
  UT_ASSERT(r.count == 1 && f->shellCount == 0);
  UT_ASSERT(lv_lagRingFind(&r, 4u * LV_LAG_ENTRY_MS) == NULL);
  UT_ASSERT(lv_lagRingFind(&r, 6u * LV_LAG_ENTRY_MS) == f);
  return 0;
}

/* The lag view draws the pillboxes and the map one round trip back, in
 * whole entries rounded down, as the server rounds the rewind. */
int run_lv_lag_rtt_back(void) {
  UT_ASSERT(lv_lagRttBackMs(0) == 0);
  UT_ASSERT(lv_lagRttBackMs(19) == 0);
  UT_ASSERT(lv_lagRttBackMs(20) == 20);
  UT_ASSERT(lv_lagRttBackMs(82) == 80);   /* 4 entries */
  UT_ASSERT(lv_lagRttBackMs(99) == 80);
  UT_ASSERT(lv_lagRttBackMs(100) == 100);
  UT_ASSERT(lv_lagRttBackMs(65535) == 65520);
  return 0;
}

/* The frame a time back from the present: none when the newest frame is
 * not the present's, when the time back is more than the present, or when
 * the ring holds nothing that old. */
int run_lv_lag_ring_back(void) {
  static LvLagRing r;
  const LvLagFrame *f;
  int i;

  lv_lagRingClear(&r);
  UT_ASSERT(lv_lagRingBack(&r, 0, 0) == NULL);
  for (i = 1; i <= 10; i++) {
    LvLagFrame *n = lv_lagRingPush(&r, (uint32_t)i * LV_LAG_ENTRY_MS);
    n->shellCount = i;
  }
  /* The present itself, and four entries back. */
  f = lv_lagRingBack(&r, 200, 0);
  UT_ASSERT(f != NULL && f->shellCount == 10);
  f = lv_lagRingBack(&r, 200, lv_lagRttBackMs(82));
  UT_ASSERT(f != NULL && f->shellCount == 6);
  /* The oldest frame, and one older than it. */
  f = lv_lagRingBack(&r, 200, 180);
  UT_ASSERT(f != NULL && f->shellCount == 1);
  UT_ASSERT(lv_lagRingBack(&r, 200, 200) == NULL);
  /* More than the present, and a present that is not the newest frame. */
  UT_ASSERT(lv_lagRingBack(&r, 200, 220) == NULL);
  UT_ASSERT(lv_lagRingBack(&r, 220, 20) == NULL);
  UT_ASSERT(lv_lagRingBack(&r, 180, 20) == NULL);
  return 0;
}

/* Each frame notes the map squares that changed in its entry, and the map
 * at an older frame is made from the present one by undoing the newer
 * frames' changes, newest first. A frame with more changes than it keeps
 * is marked, and the map before it cannot be made. */
int run_lv_lag_map_undo(void) {
  static LvLagRing r;
  static uint8_t prev[LV_LAG_MAP_SIDE * LV_LAG_MAP_SIDE];
  static uint8_t cur[LV_LAG_MAP_SIDE * LV_LAG_MAP_SIDE];
  static uint8_t draw[LV_LAG_MAP_SIDE * LV_LAG_MAP_SIDE];
  const size_t at1 = (size_t)10 * LV_LAG_MAP_SIDE + 20;   /* x 10, y 20 */
  const size_t at2 = (size_t)255 * LV_LAG_MAP_SIDE + 255; /* the last square */
  const LvLagFrame *f1, *f2, *f3;
  LvLagFrame *f;
  int i;

  lv_lagRingClear(&r);
  memset(cur, 3, sizeof(cur));
  /* Entry 1: the ring starts, so its frame has no changes. */
  f = lv_lagRingPush(&r, 20);
  memcpy(prev, cur, sizeof(prev));
  f1 = f;
  /* Entry 2: (10,20) goes 3 to 4. */
  cur[at1] = 4;
  f = lv_lagRingPush(&r, 40);
  lv_lagMapDiff(prev, cur, f);
  UT_ASSERT(f->squareCount == 1 && !f->squaresFull);
  UT_ASSERT(f->squares[0].x == 10 && f->squares[0].y == 20);
  UT_ASSERT(f->squares[0].was == 3 && f->squares[0].now == 4);
  UT_ASSERT(memcmp(prev, cur, sizeof(prev)) == 0);
  f2 = f;
  /* Entry 3: (10,20) goes 4 to 5, and (255,255) 3 to 7. */
  cur[at1] = 5;
  cur[at2] = 7;
  f = lv_lagRingPush(&r, 60);
  lv_lagMapDiff(prev, cur, f);
  UT_ASSERT(f->squareCount == 2);
  f3 = f;

  /* The newest frame needs nothing undone. */
  UT_ASSERT(lv_lagMapChangesAfter(&r, f3) == 0);
  UT_ASSERT(lv_lagMapChangesAfter(&r, f2) == 2);
  UT_ASSERT(lv_lagMapChangesAfter(&r, f1) == 3);

  /* At entry 2: (10,20) is 4, (255,255) is 3. */
  memcpy(draw, cur, sizeof(draw));
  lv_lagMapUndo(&r, f2, draw);
  UT_ASSERT(draw[at1] == 4 && draw[at2] == 3);
  /* At entry 1: both are 3, the same as the map was then. */
  memcpy(draw, cur, sizeof(draw));
  lv_lagMapUndo(&r, f1, draw);
  UT_ASSERT(draw[at1] == 3 && draw[at2] == 3);
  for (i = 0; i < LV_LAG_MAP_SIDE * LV_LAG_MAP_SIDE; i++) {
    if (draw[i] != 3) break;
  }
  UT_ASSERT_MSG(i == LV_LAG_MAP_SIDE * LV_LAG_MAP_SIDE, "square %d is %u after the undo", i,
                (unsigned)draw[i]);
  /* The present map is not changed by an undo on a copy. */
  UT_ASSERT(cur[at1] == 5 && cur[at2] == 7);

  /* Entry 4: more squares change than one frame keeps. */
  for (i = 0; i < LV_LAG_SQUARES_MAX + 5; i++) {
    cur[(size_t)100 * LV_LAG_MAP_SIDE + (size_t)i] = 9;
  }
  f = lv_lagRingPush(&r, 80);
  lv_lagMapDiff(prev, cur, f);
  UT_ASSERT(f->squaresFull && f->squareCount == LV_LAG_SQUARES_MAX);
  /* prev still follows the map, so the next frame's changes are right. */
  UT_ASSERT(memcmp(prev, cur, sizeof(prev)) == 0);
  /* A full frame takes no more. */
  UT_ASSERT(!lv_lagFrameAddSquare(f, 1, 2, 3, 4));
  UT_ASSERT(f->squaresFull && f->squareCount == LV_LAG_SQUARES_MAX);
  /* The map at entry 4 needs nothing undone; before it, nothing can be
     made again. */
  UT_ASSERT(lv_lagMapChangesAfter(&r, f) == 0);
  UT_ASSERT(lv_lagMapChangesAfter(&r, f3) == -1);
  UT_ASSERT(lv_lagMapChangesAfter(&r, f1) == -1);

  /* Entry 5: one change, which can be undone back to entry 4. */
  cur[at1] = 6;
  f = lv_lagRingPush(&r, 100);
  lv_lagMapDiff(prev, cur, f);
  UT_ASSERT(f->squareCount == 1 && !f->squaresFull);
  UT_ASSERT(lv_lagMapChangesAfter(&r, &r.frames[(r.newest - 1 + LV_LAG_FRAMES) % LV_LAG_FRAMES]) == 1);

  /* A frame that is not in the ring. */
  {
    static LvLagFrame other;
    UT_ASSERT(lv_lagMapChangesAfter(&r, &other) == -1);
  }
  return 0;
}

/*
 * One click on "See What the Selected Player Saw", or one press of Ctrl+L:
 * on for the selected tank's player when that player has a record, off when
 * it is on, and no change when the item is disabled.
 */
int run_lv_lag_view_toggle(void) {
  /* Off, tank 3 selected with a record: on for 3. Pressed again: off. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, 3, -1, true) == 3);
  UT_ASSERT(lv_lagViewToggle(true, true, true, 3, 3, true) == -1);
  /* On for 3, and 3 has no record now: it can still be turned off. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, 3, 3, false) == -1);
  /* Off, and the selected player has no record: no change. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, 3, -1, false) == LV_LAG_TOGGLE_NONE);
  /* Off, and no tank selected: no change, whatever the record says. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, -1, -1, true) == LV_LAG_TOGGLE_NONE);
  /* On for 5, tank 3 selected: the view moves to 3. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, 3, 5, true) == 3);
  /* On for 5, tank 3 selected with no record yet: off, as the view cannot be
     on for a player with no record. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, 3, 5, false) == -1);
  /* On for 5, no tank selected: off. */
  UT_ASSERT(lv_lagViewToggle(true, true, true, -1, 5, false) == -1);
  /* The preference off, no recording open, or no lag records: no change. */
  UT_ASSERT(lv_lagViewToggle(false, true, true, 3, -1, true) == LV_LAG_TOGGLE_NONE);
  UT_ASSERT(lv_lagViewToggle(true, false, true, 3, -1, true) == LV_LAG_TOGGLE_NONE);
  UT_ASSERT(lv_lagViewToggle(true, true, false, 3, -1, true) == LV_LAG_TOGGLE_NONE);
  UT_ASSERT(lv_lagViewToggle(true, true, false, 3, 3, true) == LV_LAG_TOGGLE_NONE);
  return 0;
}

/*
 * The lag display is off until the "Player Lag View" preference turns it on.
 * With it off the records are still read, but the panels are told there are
 * none and the lag view does not turn on for any player. Turned on, the
 * panels see the records; turned off again, the view goes off with it.
 */
int run_lv_lag_feature_default_off(void) {
  const char *path = "lv_lag_feature.wbv";
  static const uint8_t rec[4] = {2, 0x01, 0x2C, 5};   /* 300 ms, 5 */
  LogBuf b;
  LogViewerState *lv;
  LvPlayerLag lag;
  int rtt = -1;
  int i;

  /* The preference's value: off by default and for anything but Yes. */
  UT_ASSERT(!lv_lagPrefIsOn(LV_LAG_PREF_DEFAULT));
  UT_ASSERT(!lv_lagPrefIsOn(""));
  UT_ASSERT(!lv_lagPrefIsOn(NULL));
  UT_ASSERT(!lv_lagPrefIsOn("No"));
  UT_ASSERT(lv_lagPrefIsOn("Yes"));
  UT_ASSERT(lv_lagPrefIsOn("yes"));

  UT_ASSERT_MSG(lv_screenGetLagFeature() == 0, "the lag display is on before any preference");

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_PlayerLag, rec, 4);
  putNoEvents(&b, 100);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic lag log failed to build/load");
  for (i = 0; i < 80; i++) {
    lv_screenLogTick();
  }

  /* Off: the records are read, and nothing shows. */
  UT_ASSERT_MSG(lv_screenGetLagFeature() == 0, "a load turned the lag display on");
  UT_ASSERT_MSG(lv_screenLagRecorded(), "the records were not read");
  UT_ASSERT_MSG(lv_screenPlayerLagNow(2, &rtt, NULL) && rtt == 300,
                "the record was not read: rtt %d", rtt);
  UT_ASSERT_MSG(!lv_screenLagShown(), "the panels are told of the records while off");
  lv_screenPlayerLagSnapshot(2, &lag);
  UT_ASSERT_MSG(!lag.recorded && !lag.has, "the Tank panel has the lag while off");
  lv_screenLagViewSet(2);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == -1, "the lag view turned on while off");
  UT_ASSERT_MSG(!lv_screenLagViewStatus(NULL, 0, NULL, NULL), "the banner shows while off");

  /* On: the panels see the records. */
  lv_screenSetLagFeature(1);
  UT_ASSERT(lv_screenGetLagFeature() == 1);
  UT_ASSERT_MSG(lv_screenLagShown(), "the panels are not told of the records while on");
  lv_screenPlayerLagSnapshot(2, &lag);
  UT_ASSERT_MSG(lag.recorded && lag.has && lag.rttMs == 300,
                "the Tank panel lacks the lag while on");

  /* Off again: nothing shows, and no view is left on. */
  lv_screenSetLagFeature(0);
  UT_ASSERT(!lv_screenLagShown());
  UT_ASSERT(lv_screenLagViewSlot() == -1);

  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/* ---- the lag view's drawing ---------------------------------------------- */

/* A tank's place in sixteenths of a map square: column (place / 16), pixel
 * nibble (place % 16), on row 60 with pixel row 0. Slot 0 starts at column
 * 60 and slot 1 at column 70, and each moves one sixteenth every entry, so
 * entry k has slot 0 at 960 + k and slot 1 at 1120 + k. */
#define LAG_DRAW_ROW 60
static unsigned lagDrawPlace(int slot, int k) {
  return (unsigned)((slot == 0 ? 60 : 70) * 16 + k);
}

/* The time playback is at once it has played entry k. The load leaves the
 * opening snapshot (entry 0) drawn at 0 ms, and each entry after it is one
 * more 20 ms tick. lagDrawPlayTo checks this against slot 1's place. */
static uint32_t lagDrawMs(int k) { return (uint32_t)k * 20u; }

/* One running-round snapshot with slots 0 ("A") and 1 ("B") on the map at
 * their entry-k places, in the block layout of putSnapshotSlot1. pills is
 * the pillbox block, its length byte first, or NULL for none. */
static void putLagDrawSnapshotItems(LogBuf *b, int k, const uint8_t *pills, int pillsLen,
                                    const uint8_t *bases, int basesLen) {
  static const uint8_t mapRun[5] = {5, 0, 0, 2, (8 << 4) | GRASS};
  static const uint8_t mapTerminator[4] = {4, 255, 255, 255};
  int i;

  putU8(b, LOG_SNAPSHOT);
  putZeros(b, 8);
  if (pills != NULL) {
    put(b, pills, (size_t)pillsLen);
  } else {
    putU8(b, 1); putU8(b, 0);        /* pills */
  }
  if (bases != NULL) {
    put(b, bases, (size_t)basesLen);
  } else {
    putU8(b, 1); putU8(b, 0);        /* bases */
  }
  putU8(b, 1); putU8(b, 0);          /* starts */
  put(b, mapRun, sizeof(mapRun));
  put(b, mapTerminator, 4);
  for (i = 0; i < MAX_TANKS; i++) {
    if (i == 0 || i == 1) {
      uint8_t player[19] = {0};
      unsigned place = lagDrawPlace(i, k);
      player[2] = (uint8_t)(place / 16);          /* mx */
      player[3] = LAG_DRAW_ROW;                   /* my */
      player[4] = (uint8_t)((place % 16) << 4);   /* px, py */
      player[11] = 1;                             /* name length */
      player[12] = (uint8_t)(i == 0 ? 'A' : 'B');
      player[15] = 40;                            /* shells */
      player[17] = 40;                            /* armour */
      putU8(b, (uint8_t)sizeof(player));
      put(b, player, sizeof(player));
    } else {
      putU8(b, 2); putU8(b, 0); putU8(b, 0);
    }
  }
}

static void putLagDrawSnapshotPills(LogBuf *b, int k, const uint8_t *pills, int pillsLen) {
  putLagDrawSnapshotItems(b, k, pills, pillsLen, NULL, 0);
}

static void putLagDrawSnapshot(LogBuf *b, int k) {
  putLagDrawSnapshotPills(b, k, NULL, 0);
}

/* One log_PlayerLocation event, in a LOG_EVENT frame opened by the caller:
 * the slot, mx, my, then the pixel nibbles and the frame/boat nibbles. */
static void putLagDrawLocation(LogBuf *b, int slot, int k) {
  unsigned place = lagDrawPlace(slot, k);
  putU8(b, log_PlayerLocation);
  putU8(b, 0); putU8(b, 5);
  putU8(b, (uint8_t)slot);
  putU8(b, (uint8_t)(place / 16));
  putU8(b, LAG_DRAW_ROW);
  putU8(b, (uint8_t)((place % 16) << 4));
  putU8(b, 0);
}

/* One log_LgmLocation event for slot's builder, in a LOG_EVENT frame opened
 * by the caller: the slot and frame nibbles, mx, my, then the pixel nibbles.
 * The builder is at his tank's entry-k place, one row lower. */
static void putLagDrawLgm(LogBuf *b, int slot, int k) {
  unsigned place = lagDrawPlace(slot, k);
  putU8(b, log_LgmLocation);
  putU8(b, 0); putU8(b, 4);
  putU8(b, (uint8_t)(slot << 4));             /* slot, frame LGM0 */
  putU8(b, (uint8_t)(place / 16));
  putU8(b, LAG_DRAW_ROW + 1);
  putU8(b, (uint8_t)((place % 16) << 4));
}

/* What the stub's draw hook saw on its last call. */
typedef struct {
  bool     called;
  bool     drawn[2];      /* lv_playersGetDrawnTankDetails gave a place */
  unsigned place[2];      /* that place, in sixteenths */
  int      items;         /* tanks in the draw list */
  int      itemMx[2];     /* each slot's column in the draw list, -1 for none */
  int      itemPx[2];
  int      lgmItems;      /* builders in the draw list */
  int      lgmMx, lgmPx;  /* the first one's column and pixel */
  int      testItems;     /* builders where the server tested them */
  int      testMx, testPx; /* the first one's column and pixel */
  bool     lgmPlaced;     /* lv_playersLgmPlace fitted slot 1's builder at the
                             tested place, as the hit box does */
} LagDrawSeen;
static LagDrawSeen s_lagDrawSeen;

extern void (*g_testLvDrawMainScreenHook)(screenTanks *tks, screenBullets *sBullet,
                                          screenLgm *lgms);

static void lagDrawHook(screenTanks *tks, screenBullets *sBullet, screenLgm *lgms) {
  BYTE n, i;
  int s;
  (void)sBullet;

  memset(&s_lagDrawSeen, 0, sizeof(s_lagDrawSeen));
  s_lagDrawSeen.called = true;
  for (s = 0; s < 2; s++) {
    BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0;
    bool onBoat = FALSE;
    s_lagDrawSeen.drawn[s] = lv_playersGetDrawnTankDetails((BYTE)s, &mx, &my, &px, &py,
                                                           &frame, &onBoat) != FALSE;
    s_lagDrawSeen.place[s] = (unsigned)mx * 16u + px;
    s_lagDrawSeen.itemMx[s] = -1;
    s_lagDrawSeen.itemPx[s] = -1;
  }
  n = lv_screenTanksGetNumEntries(tks);
  s_lagDrawSeen.items = n;
  for (i = 1; i <= n; i++) {
    BYTE mx, my, px, py, frame, team, dir;
    bool onBoat;
    char name[256];
    BYTE slot = lv_screenTanksGetSlot(tks, i);
    lv_screenTanksGetItem(tks, i, &mx, &my, &px, &py, &frame, &team, &dir, &onBoat, name);
    if (slot < 2) {
      s_lagDrawSeen.itemMx[slot] = mx;
      s_lagDrawSeen.itemPx[slot] = px;
    }
  }
  s_lagDrawSeen.lgmItems = lv_screenLgmGetNumEntries(lgms);
  s_lagDrawSeen.lgmMx = -1;
  s_lagDrawSeen.lgmPx = -1;
  if (s_lagDrawSeen.lgmItems > 0) {
    BYTE mx, my, px, py, frame;
    lv_screenLgmGetItem(lgms, 1, &mx, &my, &px, &py, &frame);
    s_lagDrawSeen.lgmMx = mx;
    s_lagDrawSeen.lgmPx = px;
  }
  /* The list the hit boxes are drawn from (lv_drawLGMs): the builders where
     the server tested them, with the same bounds lv_screenUpdate gives
     (lagDrawOnce puts the view's left column at 55, top row at 50). */
  s_lagDrawSeen.testMx = -1;
  s_lagDrawSeen.testPx = -1;
  {
    screenLgm tested;
    int right = 55 + lv_screenGetSizeX();
    int bottom = 50 + lv_screenGetSizeY();
    lv_screenLgmCreate(&tested);
    lv_playersMakeScreenLgmTested(&tested, 55, (BYTE)(right > 255 ? 255 : right), 50,
                                  (BYTE)(bottom > 255 ? 255 : bottom));
    s_lagDrawSeen.testItems = lv_screenLgmGetNumEntries(&tested);
    if (s_lagDrawSeen.testItems > 0) {
      BYTE mx, my, px, py, frame;
      double wx = 0.0, wy = 0.0;
      lv_screenLgmGetItem(&tested, 1, &mx, &my, &px, &py, &frame);
      s_lagDrawSeen.testMx = mx;
      s_lagDrawSeen.testPx = px;
      /* The hit box's fit for the builder at the tested place. */
      s_lagDrawSeen.lgmPlaced =
          lv_playersLgmPlace(1, (BYTE)(mx + 55), (BYTE)(LAG_DRAW_ROW + 1), px, py, &wx, &wy) !=
          FALSE;
    }
    lv_screenLgmDestroy(&tested);
  }
}

/* The column and pixel nibble lv_playersMakeScreenTanks gives a tank at
 * place, for a view whose left column is left: the place in 1/256 squares,
 * less half a square (128) so the sprite's centre sits on it. */
static int lagDrawItemMx(unsigned place, int left) {
  int conv = (int)((place / 16) << 8) + (int)((place % 16) << 4) - 128;
  return (conv >> 8) - left;
}
static int lagDrawItemPx(unsigned place) {
  int conv = (int)((place / 16) << 8) + (int)((place % 16) << 4) - 128;
  return (conv & 0xF0) >> 4;
}

/* Play on to entry k and check the decode is where the timeline says. */
static int lagDrawPlayTo(LogViewerState *lv, int k) {
  BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0;
  bool onBoat = FALSE;
  while (lv->timeRunning < lagDrawMs(k) && lv->isPlaying == TRUE) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(k), "at %u ms, want %u",
                (unsigned)lv->timeRunning, (unsigned)lagDrawMs(k));
  lv_playersGetTankDetails(1, &mx, &my, &px, &py, &frame, &onBoat);
  UT_ASSERT_MSG((unsigned)mx * 16u + px == lagDrawPlace(1, k),
                "slot 1 at %u at entry %d, want %u", (unsigned)mx * 16u + px, k,
                lagDrawPlace(1, k));
  return 0;
}

/* Draw the map once with the hook on, the view's left column at 55. */
static void lagDrawOnce(void) {
  memset(&s_lagDrawSeen, 0, sizeof(s_lagDrawSeen));
  lv_screenSetOffset(55, 50);
  g_testLvDrawMainScreenHook = lagDrawHook;
  lv_screenUpdate(redraw);
  g_testLvDrawMainScreenHook = NULL;
}

/*
 * The lag view draws the other tanks from the frame that is the chosen
 * player's rewind older than the playhead, and the chosen tank at the
 * present. A seek back starts its decode early, so the view has its frames
 * as soon as the seek ends.
 *
 *   entry  0  (0 ms)      opening snapshot, A and B on the map
 *   entry  1..99          A and B each move 1/16 square
 *   entry 39  (780 ms)    a snapshot in place of the moves
 *   entry 40  (800 ms)    A's lag record: 150 ms round trip, rewind 5
 *                         (5 x 20 = 100 ms)
 *
 * B's builder is out every entry, a row below B's tank at the same column.
 *
 * At entry 80, with the view on for A: B is drawn at its entry-75 place,
 * A at its entry-80 place, and B's builder at his entry-73 place, one round
 * trip back (140 ms in whole entries), with the pillboxes: a client puts a
 * builder on its screen when the snapshot gets there. B's builder's hit box
 * stays at his entry-76 place, one entry newer than the tanks, where the
 * server tested him (shellLgmRewind). A seek back to entry 42 (840 ms) without the
 * early start would restore the entry-39 snapshot, which leaves frames only
 * for entries 40 to 42 and none for entry 37. The early start decodes from
 * the opening snapshot instead, so B is drawn at its entry-37 place.
 */
int run_lv_lag_view_draw(void) {
  const char *path = "lv_lag_view_draw.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  char name[32];
  int behind = -1;
  bool drawn = false;
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 99; k++) {
    if (k == 39) {
      putLagDrawSnapshot(&b, k);
      continue;
    }
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)(k == 40 ? 4 : 3));
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    putLagDrawLgm(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic lag view log failed to build/load");
  UT_ASSERT_MSG(lv_screenLagRecorded(), "the load did not see the record");

  /* Forward to entry 80 and turn the view on for A. */
  if (lagDrawPlayTo(lv, 80) != 0) return 1;
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");
  UT_ASSERT(lv_screenLagViewStatus(name, sizeof(name), &behind, &drawn));
  UT_ASSERT_MSG(strcmp(name, "A") == 0, "the banner names \"%s\", want A", name);
  UT_ASSERT_MSG(behind == 100, "behind %d ms, want 100", behind);
  UT_ASSERT_MSG(drawn, "no frame drawn at entry 80");

  lagDrawOnce();
  UT_ASSERT_MSG(s_lagDrawSeen.called, "lv_screenUpdate did not draw");
  UT_ASSERT_MSG(s_lagDrawSeen.drawn[0] && s_lagDrawSeen.drawn[1], "a tank was not drawn");
  /* A at the present: 960 + 80 = 1040, column 65 pixel 0. */
  UT_ASSERT_MSG(s_lagDrawSeen.place[0] == lagDrawPlace(0, 80),
                "A drawn at %u, want %u (the present)", s_lagDrawSeen.place[0],
                lagDrawPlace(0, 80));
  /* B five entries back: 1120 + 75 = 1195, column 74 pixel 11. */
  UT_ASSERT_MSG(s_lagDrawSeen.place[1] == lagDrawPlace(1, 75),
                "B drawn at %u, want %u (entry 75)", s_lagDrawSeen.place[1],
                lagDrawPlace(1, 75));
  /* The draw list has the same places, less half a square and the view's
     left column 55: A at column 64 pixel 8 (9/8 on screen), B at column 74
     pixel 3 (19/3 on screen). */
  UT_ASSERT_MSG(s_lagDrawSeen.items == 2, "%d tanks in the draw list, want 2",
                s_lagDrawSeen.items);
  UT_ASSERT_MSG(s_lagDrawSeen.itemMx[0] == lagDrawItemMx(lagDrawPlace(0, 80), 55) &&
                    s_lagDrawSeen.itemPx[0] == lagDrawItemPx(lagDrawPlace(0, 80)),
                "A's draw list place %d/%d", s_lagDrawSeen.itemMx[0], s_lagDrawSeen.itemPx[0]);
  UT_ASSERT_MSG(s_lagDrawSeen.itemMx[0] == 9 && s_lagDrawSeen.itemPx[0] == 8,
                "A's draw list place %d/%d, want 9/8", s_lagDrawSeen.itemMx[0],
                s_lagDrawSeen.itemPx[0]);
  UT_ASSERT_MSG(s_lagDrawSeen.itemMx[1] == lagDrawItemMx(lagDrawPlace(1, 75), 55) &&
                    s_lagDrawSeen.itemPx[1] == lagDrawItemPx(lagDrawPlace(1, 75)),
                "B's draw list place %d/%d", s_lagDrawSeen.itemMx[1], s_lagDrawSeen.itemPx[1]);
  UT_ASSERT_MSG(s_lagDrawSeen.itemMx[1] == 19 && s_lagDrawSeen.itemPx[1] == 3,
                "B's draw list place %d/%d, want 19/3", s_lagDrawSeen.itemMx[1],
                s_lagDrawSeen.itemPx[1]);
  /* B's builder drawn one round trip back, from the pillboxes' frame
     (lv_lagRttBackMs: 150 ms is 7 whole entries): entry 73,
     1120 + 73 = 1193, column 74 pixel 9, so column 19 on screen. */
  UT_ASSERT_MSG(s_lagDrawSeen.lgmItems == 1, "%d builders in the draw list, want 1",
                s_lagDrawSeen.lgmItems);
  UT_ASSERT_MSG(s_lagDrawSeen.lgmMx == (int)(lagDrawPlace(1, 73) / 16) - 55 &&
                    s_lagDrawSeen.lgmPx == (int)(lagDrawPlace(1, 73) % 16),
                "B's builder drawn at %d/%d, want %d/%d (entry 73, one round trip)",
                s_lagDrawSeen.lgmMx, s_lagDrawSeen.lgmPx, (int)(lagDrawPlace(1, 73) / 16) - 55,
                (int)(lagDrawPlace(1, 73) % 16));
  /* Where the server tested him stays one entry newer than his tank
     (shellLgmRewind): entry 76, 1120 + 76 = 1196, column 74 pixel 12. */
  UT_ASSERT_MSG(s_lagDrawSeen.testItems == 1, "%d tested builders, want 1",
                s_lagDrawSeen.testItems);
  UT_ASSERT_MSG(s_lagDrawSeen.testMx == (int)(lagDrawPlace(1, 76) / 16) - 55 &&
                    s_lagDrawSeen.testPx == (int)(lagDrawPlace(1, 76) % 16),
                "B's builder tested at %d/%d, want %d/%d (entry 76)", s_lagDrawSeen.testMx,
                s_lagDrawSeen.testPx, (int)(lagDrawPlace(1, 76) / 16) - 55,
                (int)(lagDrawPlace(1, 76) % 16));
  /* His hit box is fitted at that entry too: at the tanks' entry (75) his
     note has another pixel, and the fit gave up. */
  UT_ASSERT_MSG(s_lagDrawSeen.lgmPlaced,
                "B's builder hit box not fitted at his tested place (entry 76)");

  /* Seek back to entry 42: the frames are there at once. */
  lv_screenSeekToTimeMs(lagDrawMs(42));
  UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(42), "the seek stopped at %u ms",
                (unsigned)lv->timeRunning);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the seek turned the view off");
  behind = -1;
  drawn = false;
  UT_ASSERT(lv_screenLagViewStatus(name, sizeof(name), &behind, &drawn));
  UT_ASSERT_MSG(behind == 100, "behind %d ms after the seek, want 100", behind);
  UT_ASSERT_MSG(drawn, "no frame drawn just after the seek: the early start did not fill the ring");
  lagDrawOnce();
  UT_ASSERT_MSG(s_lagDrawSeen.place[0] == lagDrawPlace(0, 42),
                "A drawn at %u after the seek, want %u", s_lagDrawSeen.place[0],
                lagDrawPlace(0, 42));
  UT_ASSERT_MSG(s_lagDrawSeen.place[1] == lagDrawPlace(1, 37),
                "B drawn at %u after the seek, want %u (entry 37)", s_lagDrawSeen.place[1],
                lagDrawPlace(1, 37));

  /* Back before A's record: the view stays on, with no rewind to draw. */
  lv_screenSeekToTimeMs(lagDrawMs(30));
  behind = -1;
  drawn = true;
  UT_ASSERT(lv_screenLagViewStatus(name, sizeof(name), &behind, &drawn));
  UT_ASSERT_MSG(behind == 0 && !drawn, "before the record: behind %d drawn %d", behind,
                (int)drawn);

  /* With the view off a label takes the tank's present place. */
  lv_screenLagViewSet(-1);
  if (lagDrawPlayTo(lv, 50) != 0) return 1;
  lagDrawOnce();
  UT_ASSERT_MSG(s_lagDrawSeen.place[1] == lagDrawPlace(1, 50),
                "B drawn at %u with the view off, want %u", s_lagDrawSeen.place[1],
                lagDrawPlace(1, 50));

  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* ---- the lag view's pillboxes and map ------------------------------------ */

/* What the view held after one draw with its left column at 55 and its top
 * row at 50: the squares at (56,52), (57,52) and (58,52), and the column of
 * each pillbox number. */
typedef struct {
  BYTE at56, at57, at58;
  int  spots;
  int  spotX[4];
} LagMapSeen;

static void lagMapDraw(LagMapSeen *seen) {
  LvPillSpot spots[4];
  int i;
  memset(seen, 0, sizeof(*seen));
  lv_screenSetOffset(55, 50);
  lv_screenUpdate(redraw);
  seen->at56 = lv_screenGetPos(NULL, 1, 2);
  seen->at57 = lv_screenGetPos(NULL, 2, 2);
  seen->at58 = lv_screenGetPos(NULL, 3, 2);
  seen->spots = lv_screenPillSpots(spots, 4);
  for (i = 0; i < seen->spots && i < 4; i++) {
    seen->spotX[i] = spots[i].viewX;
  }
}

/*
 * The lag view draws the pillboxes and the map as they were one round trip
 * before the playhead: a client puts each pillbox and map change on its
 * screen when it gets there, so the newest it had when its input reached
 * the server was one round trip old. The map itself is not changed.
 *
 *   entry  0  (0 ms)      snapshot: A and B on the map, pillbox 1 at
 *                         (57,52) at full armour, (58,52) deep sea
 *   entry 10  (200 ms)    A's lag record: 100 ms round trip, rewind 5
 *   entry 40  (800 ms)    pillbox 1 moves to (56,52) with armour 0, and
 *                         (58,52) becomes road
 *
 * At entry 42 the view for A draws the map as at entry 37, before the
 * change; at entry 46, as at entry 41, after it.
 */
int run_lv_lag_view_map(void) {
  const char *path = "lv_lag_view_map.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x64, 5};   /* A: 100 ms, rewind 5 */
  /* One pillbox: x, y, armour, owner, speed, inTank, reload, justSeen,
     coolDown. */
  static const uint8_t pills[11] = {10, 1, 57, 52, 15, 0xFF, 50, 0, 0, 0, 0};
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  LagMapSeen before, off, on;
  bool drawn = false;
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshotPills(&b, 0, pills, (int)sizeof(pills));
  for (k = 1; k <= 60; k++) {
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)(k == 10 ? 4 : (k == 40 ? 6 : 3)));
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    putLagDrawLgm(&b, 1, k);
    if (k == 10) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
    if (k == 40) {
      putU8(&b, log_PillSetPlace);
      putU8(&b, 0); putU8(&b, 3);
      putU8(&b, 0); putU8(&b, 56); putU8(&b, 52);
      putU8(&b, log_PillSetHealth);
      putU8(&b, 0); putU8(&b, 1);
      putU8(&b, 0x00);                  /* v2: pillbox 0, armour 0 */
      putU8(&b, log_MapChange);
      putU8(&b, 0); putU8(&b, 3);
      putU8(&b, 58); putU8(&b, 52); putU8(&b, ROAD);
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic lag map log failed to build/load");

  /* Before the change. */
  if (lagDrawPlayTo(lv, 38) != 0) return 1;
  lagMapDraw(&before);
  UT_ASSERT_MSG(before.spots == 1 && before.spotX[0] == 2,
                "before the change: %d numbers, the first at column %d", before.spots,
                before.spotX[0]);

  /* Two entries after it, with the view off: the present. */
  if (lagDrawPlayTo(lv, 42) != 0) return 1;
  lagMapDraw(&off);
  UT_ASSERT_MSG(off.at56 != before.at56 && off.at57 != before.at57 && off.at58 != before.at58,
                "the change did not show with the view off: %u/%u/%u, before %u/%u/%u",
                off.at56, off.at57, off.at58, before.at56, before.at57, before.at58);
  UT_ASSERT_MSG(off.spots == 1 && off.spotX[0] == 1, "view off: %d numbers, the first at %d",
                off.spots, off.spotX[0]);

  /* The view on for A: one round trip (5 entries) back is entry 37. */
  lv_screenLagViewSet(0);
  UT_ASSERT(lv_screenLagViewSlot() == 0);
  UT_ASSERT(lv_screenLagViewStatus(NULL, 0, NULL, &drawn));
  UT_ASSERT_MSG(drawn, "no frame drawn at entry 42");
  lagMapDraw(&on);
  UT_ASSERT_MSG(on.at56 == before.at56 && on.at57 == before.at57 && on.at58 == before.at58,
                "view on at entry 42: %u/%u/%u, want entry 37's %u/%u/%u", on.at56, on.at57,
                on.at58, before.at56, before.at57, before.at58);
  UT_ASSERT_MSG(on.spots == 1 && on.spotX[0] == 2, "view on: %d numbers, the first at %d",
                on.spots, on.spotX[0]);
  /* The map and the pillbox themselves are the present's. */
  UT_ASSERT_MSG(lv_mapGetPos(&lv->mp, 58, 52) == ROAD, "the lag view changed the map: %u",
                (unsigned)lv_mapGetPos(&lv->mp, 58, 52));
  UT_ASSERT(lv->pb->item[0].x == 56 && lv->pb->item[0].armour == 0);

  /* Six entries after the change, the round trip back is after it too. */
  if (lagDrawPlayTo(lv, 46) != 0) return 1;
  lagMapDraw(&on);
  lv_screenLagViewSet(-1);
  lagMapDraw(&off);
  UT_ASSERT_MSG(on.at56 == off.at56 && on.at57 == off.at57 && on.at58 == off.at58,
                "view on at entry 46: %u/%u/%u, the present %u/%u/%u", on.at56, on.at57,
                on.at58, off.at56, off.at57, off.at58);
  UT_ASSERT(on.spots == 1 && on.spotX[0] == 1);

  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* ---- the base numbers ------------------------------------------------------ */

/*
 * Options > Base Numbers: the bases whose numbers the map shows
 * (lv_screenBaseSpots), with the sums of the pillbox numbers. Three bases:
 * base 1 at (57,52) and base 3 at (60,53) are in the view whose left column
 * is 55 and top row 50, base 2 at (150,150) is not. Numbers count from 1.
 */
int run_lv_base_spots(void) {
  const char *path = "lv_base_spots.wbv";
  /* The block's length, numBases, then x, y, owner, armour, shells, mines,
     refuelTime, baseTime (2), justStopped for each. */
  static const uint8_t bases[32] = {31, 3,
                                    57, 52, 0xFF, 90, 40, 40, 0, 0, 0, 0,
                                    150, 150, 0xFF, 90, 40, 40, 0, 0, 0, 0,
                                    60, 53, 0xFF, 90, 40, 40, 0, 0, 0, 0};
  LogBuf b;
  LogViewerState *lv;
  LvPillSpot spots[MAX_BASES];
  int savedHide = lv_screenGetHideLobby();
  int n, k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshotItems(&b, 0, NULL, 0, bases, (int)sizeof(bases));
  for (k = 1; k <= 3; k++) {
    putU8(&b, LOG_EVENT);
    putU8(&b, 2);
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic base log failed to build/load");
  if (lagDrawPlayTo(lv, 2) != 0) return 1;
  lv_screenSetOffset(55, 50);
  lv_screenUpdate(redraw);

  n = lv_screenBaseSpots(spots, MAX_BASES);
  UT_ASSERT_MSG(n == 2, "%d base numbers in the view, want 2", n);
  UT_ASSERT_MSG(spots[0].number == 1 && spots[0].viewX == 2 && spots[0].viewY == 2,
                "base 1: number %d at %d,%d", spots[0].number, spots[0].viewX, spots[0].viewY);
  UT_ASSERT_MSG(spots[1].number == 3 && spots[1].viewX == 5 && spots[1].viewY == 3,
                "base 3: number %d at %d,%d", spots[1].number, spots[1].viewX, spots[1].viewY);
  /* No more than asked for. */
  UT_ASSERT(lv_screenBaseSpots(spots, 1) == 1 && spots[0].number == 1);
  UT_ASSERT(lv_screenBaseSpots(spots, 0) == 0);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* ---- the lag view's own shells ------------------------------------------- */

/* The shells the stub's draw hook saw on its last call, as map places. */
typedef struct {
  int n;
  int mx[16], my[16], px[16], py[16];
} LagShellSeen;
static LagShellSeen s_lagShellSeen;
static BYTE s_lagShellLeft, s_lagShellTop;

static void lagShellHook(screenTanks *tks, screenBullets *sBullet, screenLgm *lgms) {
  int i, n = lv_screenBulletsGetNumEntries(sBullet);
  (void)tks; (void)lgms;
  memset(&s_lagShellSeen, 0, sizeof(s_lagShellSeen));
  for (i = 1; i <= n && s_lagShellSeen.n < 16; i++) {
    BYTE mx, my, px, py, frame;
    int at = s_lagShellSeen.n++;
    lv_screenBulletsGetItem(sBullet, i, &mx, &my, &px, &py, &frame);
    s_lagShellSeen.mx[at] = mx + s_lagShellLeft;
    s_lagShellSeen.my[at] = my + s_lagShellTop;
    s_lagShellSeen.px[at] = px;
    s_lagShellSeen.py[at] = py;
  }
}

static void lagShellDraw(BYTE left, BYTE top) {
  s_lagShellLeft = left;
  s_lagShellTop = top;
  lv_screenSetOffset(left, top);
  g_testLvDrawMainScreenHook = lagShellHook;
  lv_screenUpdate(redraw);
  g_testLvDrawMainScreenHook = NULL;
}

/* Whether the hook saw a shell at world place (wx, wy), cut to the record. */
static bool lagShellSeenAt(int32_t wx, int32_t wy) {
  int i;
  for (i = 0; i < s_lagShellSeen.n; i++) {
    if (s_lagShellSeen.mx[i] == wx / 256 && s_lagShellSeen.px[i] == (wx % 256) / 16 &&
        s_lagShellSeen.my[i] == wy / 256 && s_lagShellSeen.py[i] == (wy % 256) / 16) {
      return true;
    }
  }
  return false;
}

/* A's shell (fired north from A's entry-60 place) and a pillbox's shell
   (north from column 80, row 70) at entry k, in world units. */
#define LAG_SHELL_FIRST 60
#define LAG_SHELL_LAST 75
static int32_t lagShellAx(void) { return (int32_t)lagDrawPlace(0, LAG_SHELL_FIRST) * 16; }
static int32_t lagShellAy(int k) {
  return LAG_DRAW_ROW * 256 - 6 * 32 - 32 * (k - LAG_SHELL_FIRST);
}
static int32_t lagShellPx(void) { return 80 * 256; }
static int32_t lagShellPy(int k) { return 70 * 256 - 32 * (k - LAG_SHELL_FIRST); }

static void putLagShell(LogBuf *b, int32_t wx, int32_t wy) {
  putU8(b, log_Shell);
  putU8(b, 0); putU8(b, 4);
  putU8(b, (uint8_t)(wx / 256));
  putU8(b, (uint8_t)(wy / 256));
  putU8(b, (uint8_t)((((wx % 256) / 16) << 4) | ((wy % 256) / 16)));
  putU8(b, 9);   /* north: utilGetDir 0, plus 9 */
}

/*
 * The lag view draws the chosen player's own shells at the present, as
 * that player's own client drew them, and every other shell at the old
 * time. The log's shell record has no owner: the viewer finds it from the
 * tank's gun place and the drop in the tank's shell stock.
 *
 *   entry 40          A's lag record, rewind 5 (100 ms)
 *   entry 60          A's stock goes from 40 to 39, and two shells start:
 *                     one six steps north of A (A faces north), and one
 *                     in the open with no tank behind it (a pillbox's)
 *   entries 60..75    both move one step (32 world units) north each entry
 *
 * At entry 70 with the view on for A: A's shell at its entry-70 place, the
 * other at its entry-65 place. With the view off, both at entry 70.
 */
int run_lv_lag_view_own_shells(void) {
  const char *path = "lv_lag_view_own_shells.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  LvShellOwnerStats st;
  uint32_t ownedBefore, noneBefore;
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 99; k++) {
    bool shells = (k >= LAG_SHELL_FIRST && k <= LAG_SHELL_LAST);
    int events = 2 + (k == 40 ? 1 : 0) + (shells ? 2 : 0) + (k == LAG_SHELL_FIRST ? 1 : 0);
    if (k == 39) {
      putLagDrawSnapshot(&b, k);
      continue;
    }
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)events);
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
    if (k == LAG_SHELL_FIRST) {
      putU8(&b, log_TankSetStock);
      putU8(&b, 0); putU8(&b, 5);
      putU8(&b, 0); putU8(&b, 39); putU8(&b, 0); putU8(&b, 40); putU8(&b, 0);
    }
    if (shells) {
      putLagShell(&b, lagShellAx(), lagShellAy(k));
      putLagShell(&b, lagShellPx(), lagShellPy(k));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic own shell log failed to build/load");
  UT_ASSERT_MSG(lv_screenHasTankStock(), "the load did not see the tank stocks");

  lv_screenLagShellOwnerStats(&st);
  ownedBefore = st.startOwned;
  noneBefore = st.startNoTank;
  if (lagDrawPlayTo(lv, 70) != 0) return 1;
  lv_screenLagShellOwnerStats(&st);
  UT_ASSERT_MSG(st.startOwned - ownedBefore == 1, "%u new shells given an owner, want 1",
                (unsigned)(st.startOwned - ownedBefore));
  UT_ASSERT_MSG(st.startNoTank - noneBefore == 1, "%u new shells with no tank, want 1",
                (unsigned)(st.startNoTank - noneBefore));

  /* The view off: both at the present. */
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 2, "%d shells drawn with the view off, want 2",
                s_lagShellSeen.n);
  UT_ASSERT(lagShellSeenAt(lagShellAx(), lagShellAy(70)));
  UT_ASSERT(lagShellSeenAt(lagShellPx(), lagShellPy(70)));

  /* The view on for A: A's own shell at the present, the other 5 entries
     back. */
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 2, "%d shells drawn with the view on, want 2",
                s_lagShellSeen.n);
  UT_ASSERT_MSG(lagShellSeenAt(lagShellAx(), lagShellAy(70)),
                "A's own shell is not at its entry-70 place");
  UT_ASSERT_MSG(!lagShellSeenAt(lagShellAx(), lagShellAy(65)),
                "A's own shell is drawn at the old time");
  UT_ASSERT_MSG(lagShellSeenAt(lagShellPx(), lagShellPy(65)),
                "the pillbox's shell is not at its entry-65 place");

  /* A's shell has ended (entry 78) and the old time still has it (73):
     it is not drawn, as A's own screen no longer had it. The view always
     draws Screen-True Local Explosions too, so A's early blast is drawn
     where the shell ended: two items in all. */
  if (lagDrawPlayTo(lv, 78) != 0) return 1;
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 2, "%d items drawn at entry 78, want 2",
                s_lagShellSeen.n);
  UT_ASSERT(lagShellSeenAt(lagShellPx(), lagShellPy(73)));
  UT_ASSERT_MSG(!lagShellSeenAt(lagShellAx(), lagShellAy(73)),
                "A's ended shell is drawn at the old time");

  lv_screenLagViewSet(-1);
  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * A new explosion recorded at frame 7 is drawn with the frame 8 picture on
 * its first step only (lvHitboxDrawFrame), in the plain view and in the lag
 * view. A pillbox's explosion, with no tank behind it, is first recorded at
 * entry 60 at frame 7 and goes down one frame each 3 entries. No shell is
 * recorded before it, so the empty steps make the step before known.
 *
 *   plain view: new at entry 60 only
 *   lag view for A (rewind 5): the old time's frame, so new at entry 65 only
 */
#define LAG_PIC_FIRST 60
#define LAG_PIC_LAST 80
static int32_t lagPicX(void) { return 80 * 256 + 5 * 16; }
static int32_t lagPicY(void) { return 70 * 256 + 9 * 16; }
static uint8_t lagPicFrame(int k) { return (uint8_t)(7 - (k - LAG_PIC_FIRST) / 3); }

static void putLagBlast(LogBuf *b, int32_t wx, int32_t wy, uint8_t frame) {
  putU8(b, log_Shell);
  putU8(b, 0); putU8(b, 4);
  putU8(b, (uint8_t)(wx / 256));
  putU8(b, (uint8_t)(wy / 256));
  putU8(b, (uint8_t)((((wx % 256) / 16) << 4) | ((wy % 256) / 16)));
  putU8(b, frame);
}

/* The picture frame the draw gives the explosion at (lagPicX, lagPicY)
   recorded at frame, after lagShellDraw: 8 when it is new and at frame 7. */
static int lagPicDrawFrame(uint8_t frame) {
  const struct LvHitBlastRec *nb = NULL;
  int n = lv_screenNewBlasts(&nb), i;
  bool isNew = false;
  for (i = 0; i < n; i++) {
    if (nb[i].mx == lagPicX() / 256 && nb[i].my == lagPicY() / 256 &&
        nb[i].px == (lagPicX() % 256) / 16 && nb[i].py == (lagPicY() % 256) / 16 &&
        nb[i].frame == frame) {
      isNew = true;
    }
  }
  return lvHitboxDrawFrame(frame, isNew);
}

int run_lv_lag_view_first_picture(void) {
  const char *path = "lv_lag_view_first_picture.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 99; k++) {
    bool blast = (k >= LAG_PIC_FIRST && k <= LAG_PIC_LAST);
    int events = 2 + (k == 40 ? 1 : 0) + (blast ? 1 : 0);
    if (k == 39) {
      putLagDrawSnapshot(&b, k);
      continue;
    }
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)events);
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
    if (blast) {
      putLagBlast(&b, lagPicX(), lagPicY(), lagPicFrame(k));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic first picture log failed to build/load");

  /* The plain view: the frame 8 picture on the first step, then the
     recorded frame. */
  if (lagDrawPlayTo(lv, LAG_PIC_FIRST - 1) != 0) return 1;
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 0, "%d items before the explosion", s_lagShellSeen.n);
  for (k = LAG_PIC_FIRST; k <= LAG_PIC_FIRST + 3; k++) {
    int want = (k == LAG_PIC_FIRST) ? 8 : lagPicFrame(k);
    if (lagDrawPlayTo(lv, k) != 0) return 1;
    lagShellDraw(55, 50);
    UT_ASSERT_MSG(lagShellSeenAt(lagPicX(), lagPicY()), "no explosion at entry %d", k);
    UT_ASSERT_MSG(lagPicDrawFrame(lagPicFrame(k)) == want,
                  "plain view, entry %d: picture %d, want %d", k,
                  lagPicDrawFrame(lagPicFrame(k)), want);
  }

  /* The lag view for A: the explosion is at the old time, 5 entries back,
     so its first picture is at entry 65, and nothing is drawn at 64. */
  if (lagDrawPlayTo(lv, LAG_PIC_FIRST + 4) != 0) return 1;
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(!lagShellSeenAt(lagPicX(), lagPicY()),
                "the lag view draws the explosion before its old time");
  for (k = LAG_PIC_FIRST + 5; k <= LAG_PIC_FIRST + 8; k++) {
    int old = k - 5;
    int want = (old == LAG_PIC_FIRST) ? 8 : lagPicFrame(old);
    if (lagDrawPlayTo(lv, k) != 0) return 1;
    lagShellDraw(55, 50);
    UT_ASSERT_MSG(lagShellSeenAt(lagPicX(), lagPicY()), "no explosion at entry %d", k);
    UT_ASSERT_MSG(lagPicDrawFrame(lagPicFrame(old)) == want,
                  "lag view, entry %d: picture %d, want %d", k,
                  lagPicDrawFrame(lagPicFrame(old)), want);
  }

  lv_screenLagViewSet(-1);
  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * Which steps give an explosion the dot (the "step before" record in
 * screen.c, lv_screenShellsReset and lv_screenShellsNewFlags), in forward
 * play and after a seek. Each explosion is a pillbox's, with no tank behind
 * it, at its own place in row 70 (newBlastX), and goes down one frame each
 * 3 entries. No shell is recorded before entry 55, so by then the empty
 * steps have made the step before known.
 *
 *   entries 55..78     A: frame 8 to 1, with no shell at all at entry 57
 *   entry 90           a snapshot
 *   entries 91..111    B: first recorded at frame 7, on the first step after
 *                      the snapshot
 *   entries 130..153   C: frame 8 to 1; entry 155 a second explosion at C's
 *                      place, 500 ms after C started
 *   entry 170          D: frame 8, one record only, and no shell after it
 *                      until entry 225: a second explosion at D's place,
 *                      1100 ms after D
 *   entry 240          E: frame 8, one record only; entry 265 a second
 *                      explosion at E's place, 500 ms after E
 *   entry 300          a snapshot, and no shell after it until entry 348:
 *                      F, frame 8, one record only, 960 ms after the snapshot
 *   entry 400          a snapshot, and no shell after it until entry 449:
 *                      G, frame 7, one record only, 980 ms after the snapshot
 *
 * Forward play: a dot at entries 55, 91, 130, 155, 170, 225, 240, 348 and
 * 449 only.
 * The empty step 57 gives A no second dot. The step after C's last record
 * (frame 1) is under the new frame 8, so 155 is new. After 1100 ms with no
 * shell D has surely ended, so 225 is new; 500 ms after E, with no record
 * between, E's record is still kept and covers 265.
 * A seek back to entry 91 starts the decode an explosion's life before it,
 * not at the snapshot of entry 90, so B gets its dot and the frame 8
 * picture as in forward play; a seek to 92 gives no dot.
 * A seek back to entry 449 (G) or 348 (F) must not restore the snapshot
 * 980 or 960 ms before it: after that restore the step before becomes
 * known only 1000 ms after the snapshot (LV_SHS_SEEK_LEAD_MS in screen.c).
 * The seek starts at the snapshot before, so G and F get their dots, and G
 * the frame 8 picture, as in forward play.
 */
#define NEW_BLAST_LAST_K 470
#define NEW_BLAST_SNAP_K 90
#define NEW_BLAST_SNAP2_K 300
#define NEW_BLAST_SNAP3_K 400
#define NEW_BLAST_F_K 348
#define NEW_BLAST_G_K 449
static bool newBlastIsSnap(int k) {
  return k == NEW_BLAST_SNAP_K || k == NEW_BLAST_SNAP2_K || k == NEW_BLAST_SNAP3_K;
}
static int32_t newBlastX(int i) { return (76 + 2 * i) * 256 + 5 * 16; }
static int32_t newBlastY(void) { return 70 * 256 + 9 * 16; }

/* The explosions recorded at entry k, as (place, frame) pairs. Returns how
   many. */
static int newBlastAt(int k, int *place, uint8_t *frame) {
  int n = 0;
  if (k >= 55 && k <= 78 && k != 57) {
    place[n] = 0; frame[n++] = (uint8_t)(8 - (k - 55) / 3);
  }
  if (k >= 91 && k <= 111) {
    place[n] = 1; frame[n++] = (uint8_t)(7 - (k - 91) / 3);
  }
  if (k >= 130 && k <= 153) {
    place[n] = 2; frame[n++] = (uint8_t)(8 - (k - 130) / 3);
  }
  if (k == 155) {
    place[n] = 2; frame[n++] = 8;
  }
  if (k == 170 || k == 225) {
    place[n] = 3; frame[n++] = 8;
  }
  if (k == 240 || k == 265) {
    place[n] = 4; frame[n++] = 8;
  }
  if (k == NEW_BLAST_F_K) {
    place[n] = 5; frame[n++] = 8;
  }
  if (k == NEW_BLAST_G_K) {
    place[n] = 6; frame[n++] = 7;
  }
  return n;
}

static bool newBlastWantDot(int k) {
  return k == 55 || k == 91 || k == 130 || k == 155 || k == 170 || k == 225 || k == 240 ||
         k == NEW_BLAST_F_K || k == NEW_BLAST_G_K;
}

/* How many explosions of the present step are new, after a draw of the
   map; -1 when the drawn map's count (lv_screenNewBlasts) is not the
   step's (lv_screenShellsNewBlasts). */
static int newBlastCount(void) {
  struct LvHitBlastRec out[16];
  const struct LvHitBlastRec *nb = NULL;
  int n = lv_screenShellsNewBlasts(out, 16), drawn;
  lagShellDraw(55, 50);
  drawn = lv_screenNewBlasts(&nb);
  if (drawn != n) {
    fprintf(stderr, "the drawn map has %d new explosions, the step %d\n", drawn, n);
    return -1;
  }
  return n;
}

int run_lv_new_blast_steps(void) {
  const char *path = "lv_new_blast_steps.wbv";
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= NEW_BLAST_LAST_K; k++) {
    int place[4];
    uint8_t frame[4];
    int n = newBlastAt(k, place, frame), i;
    if (newBlastIsSnap(k)) {
      putLagDrawSnapshot(&b, k);
      continue;
    }
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)(2 + n));
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    for (i = 0; i < n; i++) {
      putLagBlast(&b, newBlastX(place[i]), newBlastY(), frame[i]);
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(0);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic new explosion log failed to build/load");

  /* Forward play: one dot at the start of each new explosion only. */
  for (k = 1; k <= NEW_BLAST_LAST_K - 1; k++) {
    int n, want = newBlastWantDot(k) ? 1 : 0;
    if (newBlastIsSnap(k)) {
      continue;
    }
    if (lagDrawPlayTo(lv, k) != 0) return 1;
    n = newBlastCount();
    UT_ASSERT_MSG(n == want, "forward play, entry %d: %d new explosions, want %d", k, n, want);
  }

  /* A seek back to the first step after the snapshot: as in forward play. */
  lv_screenSeekToTimeMs(lagDrawMs(NEW_BLAST_SNAP_K + 1));
  UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(NEW_BLAST_SNAP_K + 1),
                "the seek is at %u ms, want %u", (unsigned)lv->timeRunning,
                (unsigned)lagDrawMs(NEW_BLAST_SNAP_K + 1));
  k = newBlastCount();
  UT_ASSERT_MSG(k == 1, "%d new explosions after a seek to entry 91, want 1", k);
  {
    struct LvHitBlastRec out[4];
    int n = lv_screenShellsNewBlasts(out, 4);
    UT_ASSERT(n == 1);
    UT_ASSERT_MSG(out[0].mx == newBlastX(1) / 256 && out[0].frame == 7,
                  "the new explosion after the seek is at column %d frame %d", out[0].mx,
                  out[0].frame);
    UT_ASSERT_MSG(lvHitboxDrawFrame(out[0].frame, true) == 8,
                  "B is not drawn with the frame 8 picture after the seek");
  }
  lv_screenSeekToTimeMs(lagDrawMs(NEW_BLAST_SNAP_K + 2));
  UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(NEW_BLAST_SNAP_K + 2),
                "the seek is at %u ms, want %u", (unsigned)lv->timeRunning,
                (unsigned)lagDrawMs(NEW_BLAST_SNAP_K + 2));
  k = newBlastCount();
  UT_ASSERT_MSG(k == 0, "%d new explosions after a seek to entry 92, want 0", k);

  /* Seeks back to an explosion with no shell before it, 980 ms (G) and
     960 ms (F) after a snapshot: as in forward play. G first, so that each
     seek is backward and restores a snapshot. */
  lv_screenSeekToTimeMs(lagDrawMs(NEW_BLAST_LAST_K - 1));
  UT_ASSERT(lv->timeRunning == lagDrawMs(NEW_BLAST_LAST_K - 1));
  lv_screenSeekToTimeMs(lagDrawMs(NEW_BLAST_G_K));
  UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(NEW_BLAST_G_K), "the seek is at %u ms, want %u",
                (unsigned)lv->timeRunning, (unsigned)lagDrawMs(NEW_BLAST_G_K));
  k = newBlastCount();
  UT_ASSERT_MSG(k == 1, "%d new explosions after a seek to entry %d, want 1", k, NEW_BLAST_G_K);
  {
    struct LvHitBlastRec out[4];
    int n = lv_screenShellsNewBlasts(out, 4);
    UT_ASSERT(n == 1);
    UT_ASSERT_MSG(out[0].mx == newBlastX(6) / 256 && out[0].frame == 7,
                  "the new explosion after the seek is at column %d frame %d", out[0].mx,
                  out[0].frame);
    UT_ASSERT_MSG(lvHitboxDrawFrame(out[0].frame, true) == 8,
                  "G is not drawn with the frame 8 picture after the seek");
  }
  lv_screenSeekToTimeMs(lagDrawMs(NEW_BLAST_F_K));
  UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(NEW_BLAST_F_K), "the seek is at %u ms, want %u",
                (unsigned)lv->timeRunning, (unsigned)lagDrawMs(NEW_BLAST_F_K));
  k = newBlastCount();
  UT_ASSERT_MSG(k == 1, "%d new explosions after a seek to entry %d, want 1", k, NEW_BLAST_F_K);

  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* ---- the builder's hit box dot ------------------------------------------ */

/* What lgmDotHook saw: the builders the hit boxes are drawn from (where the
 * server tested them, lv_playersMakeScreenLgmTested) and, for the first one,
 * the dot's place on the target (zoom factor 1) and his world place. drawnAx
 * is the first drawn builder's place across, in art pixels, -1 for none. */
typedef struct {
  int    items;
  int    drawnAx;
  bool   placed;
  int    ax, ay;        /* his recorded place, in art pixels */
  double wx, wy;        /* lv_playersLgmPlace's place, world units */
  double dotX, dotY;    /* the dot, target pixels from the view's top left */
} LgmDotSeen;
static LgmDotSeen s_lgmDot;

static void lgmDotHook(screenTanks *tks, screenBullets *sBullet, screenLgm *lgms) {
  screenLgm tested;
  int right = 55 + lv_screenGetSizeX();
  int bottom = 50 + lv_screenGetSizeY();
  (void)tks; (void)sBullet;
  memset(&s_lgmDot, 0, sizeof(s_lgmDot));
  s_lgmDot.drawnAx = -1;
  if (lv_screenLgmGetNumEntries(lgms) > 0) {
    BYTE mx, my, px, py, frame;
    lv_screenLgmGetItem(lgms, 1, &mx, &my, &px, &py, &frame);
    s_lgmDot.drawnAx = (55 + mx) * 16 + px;
  }
  /* The list lv_drawLGMs notes the hit boxes from. */
  lv_screenLgmCreate(&tested);
  lv_playersMakeScreenLgmTested(&tested, 55, (BYTE)(right > 255 ? 255 : right), 50,
                                (BYTE)(bottom > 255 ? 255 : bottom));
  s_lgmDot.items = lv_screenLgmGetNumEntries(&tested);
  if (s_lgmDot.items > 0) {
    BYTE mx, my, px, py, frame, slot;
    int sqMx, sqMy;
    lv_screenLgmGetItem(&tested, 1, &mx, &my, &px, &py, &frame);
    slot = lv_screenLgmGetSlot(&tested, 1);
    sqMx = 55 + mx;
    sqMy = 50 + my;
    s_lgmDot.ax = sqMx * 16 + px;
    s_lgmDot.ay = sqMy * 16 + py;
    s_lgmDot.placed = lv_playersLgmPlace(slot, (BYTE)sqMx, (BYTE)sqMy, px, py, &s_lgmDot.wx,
                                         &s_lgmDot.wy) != FALSE;
    /* As draw.c places it: his square's top left on the target and his
       place in that square. */
    s_lgmDot.dotX = lvHitboxLgmDotAt((double)(mx * 16), s_lgmDot.wx - (double)(sqMx * 256), 1);
    s_lgmDot.dotY = lvHitboxLgmDotAt((double)(my * 16), s_lgmDot.wy - (double)(sqMy * 256), 1);
  }
  lv_screenLgmDestroy(&tested);
}

static void lgmDotDraw(void) {
  memset(&s_lgmDot, 0, sizeof(s_lgmDot));
  lv_screenSetOffset(55, 50);
  g_testLvDrawMainScreenHook = lgmDotHook;
  lv_screenUpdate(redraw);
  g_testLvDrawMainScreenHook = NULL;
}

/* Check the dot is on the builder drawn at entry k: his world place (the
   place lgmBlastCatches tests) is in his recorded art pixel, and the dot is
   that place on the target. */
static int lgmDotCheck(int k, const char *what) {
  unsigned place = lagDrawPlace(1, k);
  int ax = (int)place, ay = (LAG_DRAW_ROW + 1) * 16;
  UT_ASSERT_MSG(s_lgmDot.items == 1, "%s: %d builders drawn, want 1", what, s_lgmDot.items);
  UT_ASSERT_MSG(s_lgmDot.ax == ax && s_lgmDot.ay == ay, "%s: builder at %d/%d, want %d/%d",
                what, s_lgmDot.ax, s_lgmDot.ay, ax, ay);
  UT_ASSERT_MSG(s_lgmDot.placed, "%s: no world place for the builder", what);
  /* lgmGetPX / PY: the pixel is his place less 1 across and 2 down. */
  UT_ASSERT_MSG(s_lgmDot.wx >= ax * 16 + 1 && s_lgmDot.wx <= ax * 16 + 16,
                "%s: world x %.2f not in pixel %d", what, s_lgmDot.wx, ax);
  UT_ASSERT_MSG(s_lgmDot.wy >= ay * 16 + 2 && s_lgmDot.wy <= ay * 16 + 17,
                "%s: world y %.2f not in pixel %d", what, s_lgmDot.wy, ay);
  UT_ASSERT_MSG(fabs(s_lgmDot.dotX - (s_lgmDot.wx - 55.0 * 256.0) / 16.0) < 1e-9 &&
                    fabs(s_lgmDot.dotY - (s_lgmDot.wy - 50.0 * 256.0) / 16.0) < 1e-9,
                "%s: dot at %.4f/%.4f is not on his world place", what, s_lgmDot.dotX,
                s_lgmDot.dotY);
  return 0;
}

/*
 * The builder's hit box dot: on his world place, only while he is out.
 *
 *   entry  1..60   B's builder out, a row under B's tank
 *   entry 61..70   B's builder in his tank (no log_LgmLocation)
 *   entry 40       A's lag record: rewind 5
 *
 * At entry 30 the dot is on the builder's entry-30 place; with "See What
 * the Selected Player Saw" on for A at entry 50 it is on the place the
 * server tested him at, entry 46 (one entry newer than the tanks' 45), and
 * not on the place the view draws him at, entry 43 (one round trip, 150 ms
 * in whole entries, back, with the pillboxes). At entry 65,
 * in his tank, there is no builder and no dot.
 */
int run_lv_lgm_dot(void) {
  const char *path = "lv_lgm_dot.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 70; k++) {
    bool out = k <= 60;
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)(2 + (out ? 1 : 0) + (k == 40 ? 1 : 0)));
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    if (out) putLagDrawLgm(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic builder dot log failed to build/load");

  if (lagDrawPlayTo(lv, 30) != 0) return 1;
  lgmDotDraw();
  if (lgmDotCheck(30, "entry 30") != 0) return 1;

  if (lagDrawPlayTo(lv, 50) != 0) return 1;
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");
  lgmDotDraw();
  if (lgmDotCheck(46, "entry 50, the view on") != 0) return 1;
  UT_ASSERT_MSG(s_lgmDot.drawnAx == (int)lagDrawPlace(1, 43),
                "entry 50, the view on: builder drawn at %d, want %d (entry 43)",
                s_lgmDot.drawnAx, (int)lagDrawPlace(1, 43));
  lv_screenLagViewSet(-1);

  if (lagDrawPlayTo(lv, 65) != 0) return 1;
  lgmDotDraw();
  UT_ASSERT_MSG(s_lgmDot.items == 0, "%d builders drawn in his tank, want 0", s_lgmDot.items);

  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * The two Screen-True options (Screen-True Own Shells, Screen-True Local
 * Explosions) have no menu item and no preference: the view draws both
 * always, so they are on exactly while "See What the Selected Player Saw"
 * is on. The view turns on and off as asked, and goes off with the lag
 * display. The log is the one of lv_lag_view_draw, with A's lag record at
 * entry 40.
 */
int run_lv_lag_screen_true(void) {
  const char *path = "lv_lag_screen_true.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  int k;

  lv_screenLagViewSet(-1);
  UT_ASSERT_MSG(lv_screenLagViewSlot() < 0, "a view is on with no log");

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 60; k++) {
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)(k == 40 ? 3 : 2));
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic Screen-True log failed to build/load");
  if (lagDrawPlayTo(lv, 50) != 0) return 1;
  UT_ASSERT_MSG(lv_screenLagViewSlot() < 0, "a view is on before it was asked for");

  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");

  lv_screenLagViewSet(-1);
  UT_ASSERT_MSG(lv_screenLagViewSlot() < 0, "still on after the view was turned off");

  /* The view on again, then the lag display turned off: the view goes
     off, and the options with it. */
  lv_screenLagViewSet(0);
  UT_ASSERT(lv_screenLagViewSlot() == 0);
  lv_screenSetLagFeature(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() < 0, "on after the lag display was turned off");

  lv_screenLagViewSet(-1);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * A shell whose owner is lost in flight is drawn once, from the old frame,
 * in every entry. A's shell flies north next to a pillbox's shell one pixel
 * east of it, and the two go on as one record:
 *
 *   entry 40          A's lag record, rewind 5 (100 ms)
 *   entry 59          the pillbox's shell starts, one pixel east of A's line
 *   entry 60          A fires: A's shell starts six steps north of A
 *   entries 60..65    both move one step north each entry, side by side
 *   entries 66..75    one shell record only, on the pillbox shell's line
 *
 * At entry 66 the one shell continues both, whose owners differ, so it has
 * no owner, and A's shell loses A as owner in the entries before too. At
 * entry 70 the view for A draws the old frame (entry 65) with both shells,
 * and nothing from the present frame. Before the fix, A's shell was skipped
 * in the old frame (A's own) and the present one was not A's: it was drawn
 * in neither.
 */
static int32_t lagLostPx(void) { return lagShellAx() + 16; }

int run_lv_lag_view_lost_owner(void) {
  const char *path = "lv_lag_view_lost_owner.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  LvShellOwnerStats st;
  uint32_t lostBefore, ownedBefore;
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 99; k++) {
    bool aShell = (k >= LAG_SHELL_FIRST && k <= 65);
    bool pShell = (k >= LAG_SHELL_FIRST - 1 && k <= LAG_SHELL_LAST);
    int events = 2 + (k == 40 ? 1 : 0) + (aShell ? 1 : 0) + (pShell ? 1 : 0) +
                 (k == LAG_SHELL_FIRST ? 1 : 0);
    if (k == 39) {
      putLagDrawSnapshot(&b, k);
      continue;
    }
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)events);
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
    if (k == LAG_SHELL_FIRST) {
      putU8(&b, log_TankSetStock);
      putU8(&b, 0); putU8(&b, 5);
      putU8(&b, 0); putU8(&b, 39); putU8(&b, 0); putU8(&b, 40); putU8(&b, 0);
    }
    if (aShell) {
      putLagShell(&b, lagShellAx(), lagShellAy(k));
    }
    if (pShell) {
      putLagShell(&b, lagLostPx(), lagShellAy(k));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic lost owner log failed to build/load");

  lv_screenLagShellOwnerStats(&st);
  lostBefore = st.continuedLost;
  ownedBefore = st.startOwned;
  if (lagDrawPlayTo(lv, 64) != 0) return 1;
  lv_screenLagShellOwnerStats(&st);
  UT_ASSERT_MSG(st.startOwned - ownedBefore == 1, "%u new shells given an owner, want 1",
                (unsigned)(st.startOwned - ownedBefore));

  /* Entry 64, before the two go on as one: A's shell at the present, the
     pillbox's at the old time (entry 59). */
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 2, "%d shells drawn at entry 64, want 2",
                s_lagShellSeen.n);
  UT_ASSERT(lagShellSeenAt(lagShellAx(), lagShellAy(64)));
  UT_ASSERT(lagShellSeenAt(lagLostPx(), lagShellAy(59)));

  if (lagDrawPlayTo(lv, 70) != 0) return 1;
  lv_screenLagShellOwnerStats(&st);
  UT_ASSERT_MSG(st.continuedLost - lostBefore == 1, "%u shells lost their owner, want 1",
                (unsigned)(st.continuedLost - lostBefore));
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 2, "%d shells drawn at entry 70, want 2",
                s_lagShellSeen.n);
  UT_ASSERT_MSG(lagShellSeenAt(lagShellAx(), lagShellAy(65)),
                "A's shell is not drawn at its entry-65 place");
  UT_ASSERT_MSG(lagShellSeenAt(lagLostPx(), lagShellAy(65)),
                "the pillbox's shell is not drawn at its entry-65 place");
  UT_ASSERT_MSG(!lagShellSeenAt(lagLostPx(), lagShellAy(70)),
                "the shell with no owner is drawn at the present");

  lv_screenLagViewSet(-1);
  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * A snapshot in the middle of the chosen player's shell flight, in the
 * records the server writes for it (logWriteSnapshot and logWriteTick in
 * src/bolo/log.c): the snapshot, then a block that holds log_EntityMasks,
 * then the tick's own block, which holds log_ServerTick. The viewer plays
 * each of the three as a tick of its own, with no shells, but the game did
 * not move in them: the shell is one step on only in the block after. None
 * of the three takes a frame in the lag view's history, so the shell keeps
 * its owner across them.
 *
 *   entry 40          A's lag record, rewind 5 (100 ms)
 *   entry 60          A fires: A's shell starts six steps north of A
 *   entry 64          the snapshot
 *   entry 65          the entity masks
 *   entry 66          the server tick
 *   entries 60..80    the shell moves one step north each entry but 64 to 66
 *
 * At entries 64 to 66 the view for A draws as at entry 63: A's shell at its
 * entry-63 place. At entry 68, A's shell at the present. The shell starts
 * once, with A as its owner, and does not end. Without the rule the frames
 * of those ticks had no shells: the shell was not drawn, it started again
 * with no owner at the next entry, it was drawn at the old time, and it had
 * ended once (a false early explosion).
 */
#define LAG_SNAP_K 64
#define LAG_SNAP_LAST (LAG_SNAP_K + 2)
static int lagSnapStep(int k) {
  return k < LAG_SNAP_K ? k - LAG_SHELL_FIRST : k - LAG_SHELL_FIRST - 3;
}
static int32_t lagSnapAy(int k) { return LAG_DRAW_ROW * 256 - 6 * 32 - 32 * lagSnapStep(k); }

int run_lv_lag_view_shell_snapshot(void) {
  const char *path = "lv_lag_view_shell_snapshot.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};   /* A: 150 ms, rewind 5 */
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  LvShellOwnerStats st0, st;
  LvEarlyBlastStats eb0, eb;
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 99; k++) {
    bool shell = (k >= LAG_SHELL_FIRST && k <= 80);
    int events = 2 + (k == 40 ? 1 : 0) + (shell ? 1 : 0) + (k == LAG_SHELL_FIRST ? 1 : 0);
    if (k == 39 || k == LAG_SNAP_K) {
      putLagDrawSnapshot(&b, k);
      continue;
    }
    if (k == LAG_SNAP_K + 1) {
      /* Straight after the snapshot: which items are on the map. */
      putU8(&b, LOG_EVENT);
      putU8(&b, 1);
      putU8(&b, log_EntityMasks);
      putU8(&b, 0); putU8(&b, 6);
      putU8(&b, 0xFF); putU8(&b, 0xFF); putU8(&b, 0xFF);
      putU8(&b, 0xFF); putU8(&b, 0xFF); putU8(&b, 0xFF);
      continue;
    }
    if (k == LAG_SNAP_LAST) {
      /* The tick's own block: what was queued after the snapshot. */
      putU8(&b, LOG_EVENT);
      putU8(&b, 1);
      putU8(&b, log_ServerTick);
      putU8(&b, 0); putU8(&b, 4);
      putU8(&b, 0); putU8(&b, 0); putU8(&b, 0); putU8(&b, 128);
      continue;
    }
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)events);
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    if (k == 40) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
    if (k == LAG_SHELL_FIRST) {
      putU8(&b, log_TankSetStock);
      putU8(&b, 0); putU8(&b, 5);
      putU8(&b, 0); putU8(&b, 39); putU8(&b, 0); putU8(&b, 40); putU8(&b, 0);
    }
    if (shell) {
      putLagShell(&b, lagShellAx(), lagSnapAy(k));
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic shell snapshot log failed to build/load");

  lv_screenLagShellOwnerStats(&st0);
  lv_screenEarlyBlastStats(&eb0);
  if (lagDrawPlayTo(lv, 62) != 0) return 1;
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");

  /* The snapshot tick: drawn as at entry 63. */
  if (lagDrawPlayTo(lv, LAG_SNAP_K) != 0) return 1;
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 1, "%d shells drawn at the snapshot tick, want 1",
                s_lagShellSeen.n);
  UT_ASSERT_MSG(lagShellSeenAt(lagShellAx(), lagSnapAy(63)),
                "A's shell is not at its entry-63 place at the snapshot tick");

  /* The two blocks after it, which are no game tick either: still drawn
     as at entry 63. They hold no tank places, so lagDrawPlayTo's check of
     the tank is not made here. */
  {
    int at;
    for (at = LAG_SNAP_K + 1; at <= LAG_SNAP_LAST; at++) {
      while (lv->timeRunning < lagDrawMs(at) && lv->isPlaying == TRUE) {
        lv_screenLogTick();
      }
      UT_ASSERT_MSG(lv->timeRunning == lagDrawMs(at), "at %u ms, want %u",
                    (unsigned)lv->timeRunning, (unsigned)lagDrawMs(at));
      lagShellDraw(55, 50);
      UT_ASSERT_MSG(s_lagShellSeen.n == 1, "%d shells drawn at entry %d, want 1",
                    s_lagShellSeen.n, at);
      UT_ASSERT_MSG(lagShellSeenAt(lagShellAx(), lagSnapAy(63)),
                    "A's shell is not at its entry-63 place at entry %d", at);
    }
  }

  /* Two entries on: A's own shell at the present. */
  if (lagDrawPlayTo(lv, 68) != 0) return 1;
  lagShellDraw(55, 50);
  UT_ASSERT_MSG(s_lagShellSeen.n == 1, "%d shells drawn at entry 68, want 1", s_lagShellSeen.n);
  UT_ASSERT_MSG(lagShellSeenAt(lagShellAx(), lagSnapAy(68)),
                "A's shell is not at its entry-68 place: it lost its owner at the snapshot");

  if (lagDrawPlayTo(lv, 70) != 0) return 1;
  lv_screenLagShellOwnerStats(&st);
  lv_screenEarlyBlastStats(&eb);
  UT_ASSERT_MSG(st.started - st0.started == 1, "%u shells started, want 1",
                (unsigned)(st.started - st0.started));
  UT_ASSERT_MSG(st.startOwned - st0.startOwned == 1, "%u shells given an owner, want 1",
                (unsigned)(st.startOwned - st0.startOwned));
  UT_ASSERT_MSG(eb.ended - eb0.ended == 0, "%u owned shells ended in flight, want 0",
                (unsigned)(eb.ended - eb0.ended));

  lv_screenLagViewSet(-1);
  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/*
 * The shell owner matcher on a real recording, on ask only: set
 * WB_LV_OWNER_WBV to a .wbv, WB_LV_OWNER_TICK to a server tick and
 * WB_LV_OWNER_NAME to part of a player's name (WB_LV_OWNER_SPAN, ticks each
 * side, is 15 when not set). It prints the matcher's counts for the window
 * and for the whole log, and at each step of the window the present shells
 * and where the lag view for that player draws them. With no file set it
 * skips (UT_SKIP), so CTest shows it as skipped, not passed.
 */
int run_lv_shell_owner_recording(void) {
  const char *path = getenv("WB_LV_OWNER_WBV");
  const char *tickText = getenv("WB_LV_OWNER_TICK");
  const char *nameText = getenv("WB_LV_OWNER_NAME");
  const char *spanText = getenv("WB_LV_OWNER_SPAN");
  uint32_t tick, span, fromTick, toTick;
  LogViewerState *lv;
  LvShellOwnerStats atStart, atEnd, whole, w;
  int savedHide = lv_screenGetHideLobby();
  int slot = -1;
  bool inWindow = false, done = false;
  static char pathBuf[1024];
  BYTE lastStock[MAX_TANKS];
  uint32_t drops = 0;

  memset(&atStart, 0, sizeof(atStart));
  memset(&atEnd, 0, sizeof(atEnd));
  if (path == NULL || path[0] == '\0') {
    UT_SKIP("WB_LV_OWNER_WBV not set: nothing to check");
  }
  tick = (tickText != NULL) ? (uint32_t)strtoul(tickText, NULL, 10) : 0;
  span = (spanText != NULL) ? (uint32_t)strtoul(spanText, NULL, 10) : 15;
  fromTick = tick > span ? tick - span : 0;
  toTick = tick + span;
  snprintf(pathBuf, sizeof(pathBuf), "%s", path);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = lv_decoderCreate(false);
  UT_ASSERT(lv != NULL);
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  UT_ASSERT_MSG(lv_screenLoadMap(pathBuf, 4) == TRUE, "%s did not load", path);
  lv->fastForwarding = TRUE;
  lv_screenLagShellOwnerStats(&whole);
  memset(lastStock, 0, sizeof(lastStock));

  while (lv->isPlaying == TRUE) {
    uint32_t now;
    int s;
    lv_screenLogTick();
    /* Each drop in a tank's shell stock is one fire. */
    for (s = 0; s < MAX_TANKS; s++) {
      if (lv->tankInv[s].shells < lastStock[s] && lv_playersIsInUse((BYTE)s)) {
        drops++;
      }
      lastStock[s] = lv->tankInv[s].shells;
    }
    now = lv_screenHasServerTick() ? lv_screenServerTickAt(lv->timeRunning)
                                   : lv->timeRunning / 20u;
    if (!done && !inWindow && now >= fromTick && now <= toTick) {
      inWindow = true;
      lv_screenLagShellOwnerStats(&atStart);
    }
    if (inWindow && (now > toTick || now < fromTick)) {
      inWindow = false;
      done = true;
      lv_screenLagShellOwnerStats(&atEnd);
    }
    if (inWindow) {
      BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0;
      bool onBoat = FALSE;
      shells q;
      int i, behind = 0;
      bool drawn = false;
      if (slot < 0 && nameText != NULL) {
        int s;
        for (s = 0; s < MAX_TANKS; s++) {
          char nm[64];
          nm[0] = '\0';
          if (!lv_playersIsInUse((BYTE)s)) continue;
          lv_screenGetPlayerName(nm, (BYTE)s, sizeof(nm));
          if (strstr(nm, nameText) != NULL) { slot = s; break; }
        }
        printf("  player \"%s\" is slot %d\n", nameText, slot);
      }
      printf("  tick %u ms %u\n", (unsigned)now, (unsigned)lv->timeRunning);
      for (q = lv->shs; q != NULL; q = q->next) {
        printf("    present shell %u/%u.%u/%u frame %u\n", q->mx, q->px, q->my, q->py,
               q->frame);
      }
      if (slot >= 0) {
        BYTE left, top;
        lv_screenLagViewSet(slot);
        lv_playersGetTankDetails((BYTE)slot, &mx, &my, &px, &py, &frame, &onBoat);
        printf("    slot %d tank %u/%u.%u/%u dir %u stock %u\n", slot, mx, px, my, py,
               frame, lv->tankInv[slot].shells);
        left = (BYTE)(mx > 15 ? mx - 15 : 0);
        top = (BYTE)(my > 15 ? my - 15 : 0);
        (void)lv_screenLagViewStatus(NULL, 0, &behind, &drawn);
        lagShellDraw(left, top);
        printf("    view on: behind %d ms, old frame %s, %d shells drawn\n", behind,
               drawn ? "yes" : "no", s_lagShellSeen.n);
        for (i = 0; i < s_lagShellSeen.n; i++) {
          printf("      drawn %d/%d.%d/%d\n", s_lagShellSeen.mx[i], s_lagShellSeen.px[i],
                 s_lagShellSeen.my[i], s_lagShellSeen.py[i]);
        }
        lv_screenLagViewSet(-1);
      }
    }
  }
  if (inWindow) {
    lv_screenLagShellOwnerStats(&atEnd);
  }
  lv_screenLagShellOwnerStats(&w);
#define LAG_OWNER_PRINT(label, a, b2)                                                      \
  printf("  %s: started %u owned %u no-tank %u two-tanks %u shared-tank %u "              \
         "continued %u kept %u lost %u not-tracked %u\n",                                  \
         label, (unsigned)(a.started - b2.started), (unsigned)(a.startOwned - b2.startOwned), \
         (unsigned)(a.startNoTank - b2.startNoTank),                                       \
         (unsigned)(a.startTwoTanks - b2.startTwoTanks),                                   \
         (unsigned)(a.startSharedTank - b2.startSharedTank),                               \
         (unsigned)(a.continued - b2.continued),                                           \
         (unsigned)(a.continuedShared - b2.continuedShared),                               \
         (unsigned)(a.continuedLost - b2.continuedLost),                                   \
         (unsigned)(a.notTracked - b2.notTracked))
  LAG_OWNER_PRINT("window", atEnd, atStart);
  LAG_OWNER_PRINT("whole log", w, whole);
  printf("  whole log: %u drops in a tank's shell stock (fires)\n", (unsigned)drops);
#undef LAG_OWNER_PRINT
  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  return 0;
}

/*
 * The lag view is keyed on the chosen player's join, not the name. A rename
 * keeps the view on; a new player in the slot turns it off, even when the
 * quit and the join are in the same entry, and also after a seek.
 *
 *   entry  0  (0 ms)      opening snapshot, A in slot 0 and B in slot 1
 *   entry  2  (40 ms)     A's lag record
 *   entry 10  (200 ms)    A is renamed Z
 *   entry 20  (400 ms)    B quits and C joins slot 1, in one entry
 */
int run_lv_lag_view_rename(void) {
  const char *path = "lv_lag_view_rename.wbv";
  static const uint8_t rec[4] = {0, 0x00, 0x96, 5};
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  char name[32];
  int k;

  b.len = 0;
  putHeader(&b);
  putLagDrawSnapshot(&b, 0);
  for (k = 1; k <= 30; k++) {
    int events = 1 + (k == 2) + (k == 10) + (k == 20 ? 2 : 0);
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)events);
    putLagDrawLocation(&b, 0, k);
    if (k == 2) {
      putU8(&b, log_PlayerLag);
      putU8(&b, 0); putU8(&b, 4);
      put(&b, rec, sizeof(rec));
    }
    if (k == 10) {
      putU8(&b, log_ChangeName);
      putU8(&b, 0); putU8(&b, 3);
      putU8(&b, 0);                     /* slot */
      putU8(&b, 1); putU8(&b, 'Z');     /* the new name */
    }
    if (k == 20) {
      putU8(&b, log_PlayerQuit);
      putU8(&b, 0); putU8(&b, 1);
      putU8(&b, 1);
      putU8(&b, log_PlayerJoined);
      putU8(&b, 0); putU8(&b, 7);
      putU8(&b, 1);                     /* slot */
      putU8(&b, 'N'); putU8(&b, 'Z');   /* country */
      putU8(&b, 0); putU8(&b, 0);       /* account flags, reserved */
      putU8(&b, 1); putU8(&b, 'C');     /* name */
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic rename log failed to build/load");

  /* On for A at entry 5. */
  while (lv->timeRunning < lagDrawMs(5) && lv->isPlaying == TRUE) lv_screenLogTick();
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A");

  /* Past the rename: still on, and the banner has the new name. */
  while (lv->timeRunning < lagDrawMs(15) && lv->isPlaying == TRUE) lv_screenLogTick();
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the rename turned the view off");
  name[0] = '\0';
  UT_ASSERT(lv_screenLagViewStatus(name, sizeof(name), NULL, NULL));
  UT_ASSERT_MSG(strcmp(name, "Z") == 0, "the banner names \"%s\", want Z", name);

  /* On for B; C takes the slot at entry 20, so the view goes off. */
  lv_screenLagViewSet(1);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 1, "the view did not turn on for B");
  while (lv->timeRunning < lagDrawMs(25) && lv->isPlaying == TRUE) lv_screenLogTick();
  UT_ASSERT_MSG(lv_screenLagViewSlot() == -1, "the view stayed on for a new player");

  /* On for C, then a seek back to before C joined: B is in the slot again,
     so the view goes off. */
  lv_screenLagViewSet(1);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 1, "the view did not turn on for C");
  lv_screenSeekToTimeMs(lagDrawMs(15));
  UT_ASSERT_MSG(lv_screenLagViewSlot() == -1, "the view stayed on for B after the seek");

  /* On for Z (renamed A) before entry 20, a seek on past the rename and the
     join in slot 1: still on. */
  lv_screenSeekToTimeMs(lagDrawMs(5));
  lv_screenLagViewSet(0);
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "the view did not turn on for A at entry 5");
  lv_screenSeekToTimeMs(lagDrawMs(25));
  UT_ASSERT_MSG(lv_screenLagViewSlot() == 0, "a seek past the rename turned the view off");

  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* A log_OverrunStats record for the viewer test: frames, flags, one tick
 * time and two bots, encoded as the server writes it. */
static int overrunTestPayload(uint8_t *out, int cap, uint32_t frames, uint8_t flags,
                              uint16_t tickLast) {
  OverrunRecord rec;
  memset(&rec, 0, sizeof(rec));
  rec.flags = flags;
  rec.roundFrames = frames;
  rec.tickLast = tickLast;
  rec.tickEwma = 41;
  rec.tickPeak = 187;
  rec.ticksOverBudget = 2;
  rec.budgetMs = 20;
  rec.workers = 4;
  rec.activeBots = 2;
  rec.targetPerBot = 80;
  rec.totalOverruns = 3;
  rec.totalThinks = 1200;
  rec.botCount = 2;
  rec.bots[0].player = 1;
  rec.bots[0].last = 12;
  rec.bots[0].peak = 95;
  rec.bots[0].overruns = 1;
  rec.bots[0].thinks = 600;
  rec.bots[1].player = 5;
  rec.bots[1].last = 30;
  rec.bots[1].peak = 160;
  rec.bots[1].overruns = 2;
  rec.bots[1].thinks = 600;
  return overrunRecordEncode(&rec, out, cap);
}

/* The viewer reads log_OverrunStats records into a track and gives the last
 * one at or before the playhead. A record shorter than the fixed part, or of
 * version 0, is consumed and ignored, and bytes a later version adds after
 * the bots are skipped. A seek back gives the record in effect at the new
 * place. A file with no record says it has none. */
int run_lv_overrun_read(void) {
  const char *path = "lv_overrun_read.wbv";
  uint8_t first[OVERRUN_RECORD_MAX_BYTES];
  uint8_t last[OVERRUN_RECORD_MAX_BYTES + 4];
  uint8_t zeroVersion[OVERRUN_RECORD_MAX_BYTES];
  static const uint8_t shortRec[10] = {1, 0, 0, 0, 0x0B, 0xB8, 0, 0, 0, 0};
  int firstLen;
  int lastLen;
  int zeroLen;
  LogBuf b;
  LogViewerState *lv;
  LvOverrunNow now;
  int i;

  firstLen = overrunTestPayload(first, (int)sizeof(first), 3000u,
                                OVERRUN_RECORD_FLAG_BOTS, 52);
  zeroLen = overrunTestPayload(zeroVersion, (int)sizeof(zeroVersion), 3050u,
                               OVERRUN_RECORD_FLAG_BOTS, 999);
  zeroVersion[0] = 0;
  lastLen = overrunTestPayload(last, (int)sizeof(last), 3100u,
                               OVERRUN_RECORD_FLAG_BOTS | OVERRUN_RECORD_FLAG_ROUND_END, 77);
  /* Version 2: the bots, a host byte each and an empty host table. */
  UT_ASSERT(firstLen == OVERRUN_RECORD_HEAD_BYTES + 2 * OVERRUN_RECORD_BOT_BYTES + 2 + 1);
  UT_ASSERT(zeroLen == firstLen && lastLen == firstLen);
  /* A later version: its own version byte and four bytes after the bots. */
  last[0] = OVERRUN_RECORD_VERSION + 1;
  memset(last + lastLen, 0xEE, 4);
  lastLen += 4;

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_OverrunStats, first, (uint16_t)firstLen);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_OverrunStats, shortRec, (uint16_t)sizeof(shortRec));
  putEventFrame(&b, log_OverrunStats, zeroVersion, (uint16_t)zeroLen);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_OverrunStats, last, (uint16_t)lastLen);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic overrun log failed to build/load");

  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(now.recorded, "the load did not see the records");
  UT_ASSERT_MSG(!now.has, "a record is in effect before the first one");

  for (i = 0; i < 80; i++) {
    lv_screenLogTick();
  }
  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(now.has, "no record after the first one");
  UT_ASSERT_MSG(now.rec.roundFrames == 3000u && now.rec.tickLast == 52,
                "after the first record: frames %u tick %u (want 3000, 52)",
                (unsigned)now.rec.roundFrames, (unsigned)now.rec.tickLast);
  UT_ASSERT(!(now.rec.flags & OVERRUN_RECORD_FLAG_ROUND_END));
  UT_ASSERT(now.rec.botCount == 2);
  UT_ASSERT(now.rec.bots[0].player == 1 && now.rec.bots[0].peak == 95);
  UT_ASSERT(now.rec.bots[1].player == 5 && now.rec.bots[1].overruns == 2 &&
            now.rec.bots[1].thinks == 600);

  /* Past the short record and the version 0 one: still the first. */
  for (i = 0; i < 60; i++) {
    lv_screenLogTick();
  }
  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(now.has && now.rec.roundFrames == 3000u,
                "an ignored record replaced the first: frames %u",
                (unsigned)now.rec.roundFrames);

  for (i = 0; i < 80; i++) {
    lv_screenLogTick();
  }
  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(now.has && now.rec.roundFrames == 3100u && now.rec.tickLast == 77,
                "after the last record: frames %u tick %u (want 3100, 77)",
                (unsigned)now.rec.roundFrames, (unsigned)now.rec.tickLast);
  UT_ASSERT(now.rec.version == OVERRUN_RECORD_VERSION + 1);
  /* A later version still reads the version 2 hosts before its own bytes. */
  UT_ASSERT(overrunRecordBotOnServer(&now.rec.bots[0]) &&
            overrunRecordBotOnServer(&now.rec.bots[1]));
  UT_ASSERT(now.rec.flags & OVERRUN_RECORD_FLAG_ROUND_END);
  UT_ASSERT(now.rec.botCount == 2 && now.rec.bots[1].peak == 160);

  /* Seek back to 2 s, a frame between the first record (about 1 s) and the
   * last (about 4 s): the first is in effect again. */
  lv_screenSeekToTimeMs(2000);
  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(now.has && now.rec.roundFrames == 3000u && now.rec.tickLast == 52,
                "after a seek back to 2 s: has %d frames %u (want the first, 3000)",
                (int)now.has, (unsigned)now.rec.roundFrames);
  /* Seek back to 0.5 s, before the first record: none is in effect, and the
   * file still has records. */
  lv_screenSeekToTimeMs(500);
  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(now.recorded && !now.has,
                "after a seek to before the first record: recorded %d has %d "
                "(want 1, 0)", (int)now.recorded, (int)now.has);

  lv_decoderDestroy(lv);
  remove(path);

  /* A file with no record. */
  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic plain log failed to build/load");
  lv_screenOverrunNow(&now);
  UT_ASSERT_MSG(!now.recorded && !now.has, "a file with no record has one");
  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/* One log_BotHostData payload for the viewer test, encoded as the server
 * writes it. Returns its length. */
static int botHostTestPayload(const BotHostRecord *rec, uint8_t *out, int cap) {
  return botHostRecordEncode(rec, out, cap);
}

/* The viewer reads log_BotHostData records (bothost_record.h) into its bot
 * host track at load, in time order, for every host: the HOST records' names
 * and players, each probe, reading and decision with every number. A record
 * too short to read, one of version 0 and one of a kind the viewer does not
 * know are consumed and ignored. Playback and a seek back read the records
 * again and add none twice. A file with no record has an empty track. */
int run_lv_bothost_read(void) {
  const char *path = "lv_bothost_read.wbv";
  uint8_t hostServer[BOTHOST_RECORD_MAX_BYTES];
  uint8_t hostAlice[BOTHOST_RECORD_MAX_BYTES];
  uint8_t probe1[BOTHOST_RECORD_MAX_BYTES];
  uint8_t reading1[BOTHOST_RECORD_MAX_BYTES];
  uint8_t decision1[BOTHOST_RECORD_MAX_BYTES];
  uint8_t probe0[BOTHOST_RECORD_MAX_BYTES];
  uint8_t zeroVersion[BOTHOST_RECORD_MAX_BYTES];
  static const uint8_t shortRec[2] = {1, BOTHOST_RECORD_PROBE};
  static const uint8_t unknownKind[6] = {1, 9, 1, 0, 0, 0};
  int nServer, nAlice, nProbe1, nReading1, nDecision1, nProbe0, nZero;
  BotHostRecord rec;
  LogBuf b;
  LogViewerState *lv;
  const LvBotHostTrack *t;
  bool seen[LV_BOTHOST_HOSTS];
  uint8_t player;
  char name[BOTHOST_RECORD_NAME_LEN];
  int i, k;

  memset(&rec, 0, sizeof(rec));
  rec.kind = BOTHOST_RECORD_HOST;
  rec.host = 0;
  rec.player = BOTHOST_RECORD_NONE;
  strcpy(rec.name, "Server");
  nServer = botHostTestPayload(&rec, hostServer, (int)sizeof(hostServer));

  memset(&rec, 0, sizeof(rec));
  rec.kind = BOTHOST_RECORD_HOST;
  rec.host = 1;
  rec.player = 2;
  strcpy(rec.name, "Alice");
  nAlice = botHostTestPayload(&rec, hostAlice, (int)sizeof(hostAlice));

  memset(&rec, 0, sizeof(rec));
  rec.kind = BOTHOST_RECORD_PROBE;
  rec.host = 1;
  rec.bots = 3;
  rec.slots = 4;
  rec.limit = BOTHOST_RECORD_NONE;
  rec.thinks = 500;
  rec.overruns = 10;
  rec.flags = BOTHOST_RECORD_PROBE_BAD;
  rec.badProbes = 24;
  rec.probes = 30;
  nProbe1 = botHostTestPayload(&rec, probe1, (int)sizeof(probe1));

  memset(&rec, 0, sizeof(rec));
  rec.kind = BOTHOST_RECORD_READING;
  rec.host = 1;
  rec.freePct = 37;
  rec.botCpu = 40;
  rec.bots = 3;
  rec.flags = BOTHOST_RECORD_READING_RAN | BOTHOST_RECORD_READING_BAD;
  nReading1 = botHostTestPayload(&rec, reading1, (int)sizeof(reading1));

  memset(&rec, 0, sizeof(rec));
  rec.kind = BOTHOST_RECORD_DECISION;
  rec.host = 1;
  rec.decision = BOTHOST_DECISION_CUT;
  rec.limitBefore = BOTHOST_RECORD_NONE;
  rec.limitAfter = 2;
  rec.badProbes = 24;
  rec.probes = 30;
  rec.flags = BOTHOST_RECORD_DEC_COST | BOTHOST_RECORD_DEC_FREE;
  rec.predictedTenths = -15;
  rec.costTenths = 133;
  rec.freeAvgTenths = 118;
  rec.lowestClean = 45;
  rec.highestBad = 37;
  rec.seat = 5;
  rec.toHost = 0;
  strcpy(rec.reason, "overruns");
  nDecision1 = botHostTestPayload(&rec, decision1, (int)sizeof(decision1));

  memset(&rec, 0, sizeof(rec));
  rec.kind = BOTHOST_RECORD_PROBE;
  rec.host = 0;
  rec.bots = 4;
  rec.slots = 254;
  rec.limit = BOTHOST_RECORD_NONE;
  rec.thinks = 800;
  rec.overruns = 0;
  rec.badProbes = 0;
  rec.probes = 30;
  nProbe0 = botHostTestPayload(&rec, probe0, (int)sizeof(probe0));
  memcpy(zeroVersion, probe0, (size_t)nProbe0);
  zeroVersion[0] = 0;
  nZero = nProbe0;

  UT_ASSERT(nServer == 3 + 1 + 1 + 6 && nAlice == 3 + 1 + 1 + 5);
  UT_ASSERT(nProbe1 == 17 && nReading1 == 7 && nProbe0 == 17);
  UT_ASSERT(nDecision1 == 3 + 16 + 1 + 8 + 10);

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putEventFrame(&b, log_BotHostData, hostServer, (uint16_t)nServer);
  putEventFrame(&b, log_BotHostData, hostAlice, (uint16_t)nAlice);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_BotHostData, probe1, (uint16_t)nProbe1);
  putEventFrame(&b, log_BotHostData, reading1, (uint16_t)nReading1);
  putEventFrame(&b, log_BotHostData, shortRec, (uint16_t)sizeof(shortRec));
  putEventFrame(&b, log_BotHostData, zeroVersion, (uint16_t)nZero);
  putEventFrame(&b, log_BotHostData, unknownKind, (uint16_t)sizeof(unknownKind));
  putNoEvents(&b, 50);
  putEventFrame(&b, log_BotHostData, decision1, (uint16_t)nDecision1);
  putEventFrame(&b, log_BotHostData, probe0, (uint16_t)nProbe0);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic bot host log failed to build/load");

  /* The load's walk read every record before playback. */
  t = lv_screenBotHostTrack();
  UT_ASSERT(t != NULL);
  UT_ASSERT_MSG(t->count == 6, "%d records after the load (want 6)", t->count);
  for (i = 1; i < t->count; i++) {
    UT_ASSERT_MSG(t->items[i - 1].ms <= t->items[i].ms, "the records are not in time order");
  }
  UT_ASSERT_MSG(lv_botHostTrackHosts(t, seen) == 2 && seen[0] && seen[1],
                "the hosts are not the server and host 1");

  UT_ASSERT(lv_botHostTrackInfo(t, 1, UINT32_MAX, &player, name, sizeof(name)));
  UT_ASSERT_MSG(player == 2 && strcmp(name, "Alice") == 0,
                "host 1 is player %u \"%s\" (want 2, Alice)", (unsigned)player, name);
  UT_ASSERT(lv_botHostTrackInfo(t, 0, UINT32_MAX, &player, name, sizeof(name)));
  UT_ASSERT(player == BOTHOST_RECORD_NONE && strcmp(name, "Server") == 0);
  UT_ASSERT(!lv_botHostTrackInfo(t, 7, UINT32_MAX, &player, name, sizeof(name)));
  UT_ASSERT(player == BOTHOST_RECORD_NONE && name[0] == '\0');

  /* Host 1's probe. */
  k = lv_botHostTrackNext(t, 1, BOTHOST_RECORD_PROBE, 0);
  UT_ASSERT_MSG(k >= 0, "no probe for host 1");
  {
    const BotHostRecord *r = &t->items[k].rec;
    UT_ASSERT(r->bots == 3 && r->slots == 4 && r->limit == BOTHOST_RECORD_NONE);
    UT_ASSERT(r->thinks == 500 && r->overruns == 10);
    UT_ASSERT((r->flags & BOTHOST_RECORD_PROBE_BAD) && r->badProbes == 24 && r->probes == 30);
    UT_ASSERT_MSG(lv_botHostProbeRate(r) > 1.99 && lv_botHostProbeRate(r) < 2.01,
                  "probe rate %.3f (want 2.0)", lv_botHostProbeRate(r));
    UT_ASSERT(lv_botHostTrackNext(t, 1, BOTHOST_RECORD_PROBE, k + 1) < 0);
  }
  /* Its reading. */
  k = lv_botHostTrackNext(t, 1, BOTHOST_RECORD_READING, 0);
  UT_ASSERT_MSG(k >= 0, "no reading for host 1");
  {
    const BotHostRecord *r = &t->items[k].rec;
    UT_ASSERT(r->freePct == 37 && r->botCpu == 40 && r->bots == 3);
    UT_ASSERT((r->flags & BOTHOST_RECORD_READING_RAN) && (r->flags & BOTHOST_RECORD_READING_BAD));
  }
  /* Its decision, a second after the probe, with every number. */
  k = lv_botHostTrackNext(t, 1, BOTHOST_RECORD_DECISION, 0);
  UT_ASSERT_MSG(k >= 0, "no decision for host 1");
  {
    const LvBotHostEntry *e = &t->items[k];
    const BotHostRecord *r = &e->rec;
    const int p = lv_botHostTrackNext(t, 1, BOTHOST_RECORD_PROBE, 0);
    UT_ASSERT_MSG(e->ms > t->items[p].ms + 500u,
                  "decision at %u ms, probe at %u ms (want about a second later)",
                  (unsigned)e->ms, (unsigned)t->items[p].ms);
    UT_ASSERT(r->decision == BOTHOST_DECISION_CUT);
    UT_ASSERT(r->limitBefore == BOTHOST_RECORD_NONE && r->limitAfter == 2);
    UT_ASSERT(r->badProbes == 24 && r->probes == 30);
    UT_ASSERT((r->flags & BOTHOST_RECORD_DEC_COST) && (r->flags & BOTHOST_RECORD_DEC_FREE));
    UT_ASSERT_MSG(r->predictedTenths == -15 && r->costTenths == 133 && r->freeAvgTenths == 118,
                  "predicted %d cost %u average %u (want -15, 133, 118)",
                  (int)r->predictedTenths, (unsigned)r->costTenths, (unsigned)r->freeAvgTenths);
    UT_ASSERT(r->lowestClean == 45 && r->highestBad == 37);
    UT_ASSERT(r->seat == 5 && r->toHost == 0);
    UT_ASSERT_MSG(strcmp(r->reason, "overruns") == 0, "reason \"%s\"", r->reason);
  }
  /* The server's probe. */
  k = lv_botHostTrackNext(t, 0, BOTHOST_RECORD_PROBE, 0);
  UT_ASSERT(k >= 0 && t->items[k].rec.bots == 4 && t->items[k].rec.thinks == 800);
  UT_ASSERT(lv_botHostProbeRate(&t->items[k].rec) == 0.0);

  /* Playback reads them again: none is added twice. */
  for (i = 0; i < 200; i++) {
    lv_screenLogTick();
  }
  t = lv_screenBotHostTrack();
  UT_ASSERT_MSG(t->count == 6, "%d records after playback (want 6)", t->count);
  lv_screenSeekToTimeMs(500);
  for (i = 0; i < 200; i++) {
    lv_screenLogTick();
  }
  t = lv_screenBotHostTrack();
  UT_ASSERT_MSG(t->count == 6, "%d records after a seek back and playback (want 6)", t->count);

  lv_decoderDestroy(lv);
  remove(path);

  /* A file with no record. */
  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic plain log failed to build/load");
  UT_ASSERT_MSG(lv_screenBotHostTrack()->count == 0, "a file with no record has one");
  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/* A log_SlowTick payload for the viewer test: a long frame at tick, of
/* A log_SlowTick payload for the viewer test: a long frame at tick, of
 * totalMs, with 50 ms of recording in it. */
static int slowTickTestPayload(uint8_t *out, int cap, uint32_t tick, double totalMs) {
  SlowTickRecord rec;
  SlowTickParts parts;
  memset(&parts, 0, sizeof(parts));
  parts.bots = 4.0;
  parts.sim = 2.0;
  parts.recording = 50.0;
  slowTickRecordFill(&rec, SLOW_TICK_FLAG_LONG, tick, totalMs, totalMs, 0.0, &parts);
  return slowTickRecordEncode(&rec, out, cap);
}

extern int g_lvStubEventsAdded;
extern int g_lvStubLastEventKind;

/* The viewer reads log_SlowTick records into a track, from the load's walk
 * and from playback, and lv_screenSlowTickNear gives the one near a time.
 * Playback posts each record as one events panel line. A record shorter
 * than version 1, or of version 0, is consumed and ignored, bytes a later
 * version adds are skipped, and the log_OverrunStats record after them is
 * still read. A recording made before the record (none in it) says it has
 * none. */
int run_lv_slow_tick_read(void) {
  const char *path = "lv_slow_tick_read.wbv";
  uint8_t first[SLOW_TICK_RECORD_BYTES];
  uint8_t last[SLOW_TICK_RECORD_BYTES + 4];
  uint8_t zeroVersion[SLOW_TICK_RECORD_BYTES];
  uint8_t overrun[OVERRUN_RECORD_MAX_BYTES];
  static const uint8_t shortRec[10] = {1, 1, 0, 0, 0x77, 0x22, 0, 0, 2, 0x64};
  int firstLen;
  int lastLen;
  int zeroLen;
  int overrunLen;
  int linesBefore;
  LogBuf b;
  LogViewerState *lv;
  LvSlowTickNow now;
  LvOverrunNow ovr;
  int i;

  firstLen = slowTickTestPayload(first, (int)sizeof(first), 30498u, 61.2);
  zeroLen = slowTickTestPayload(zeroVersion, (int)sizeof(zeroVersion), 30600u, 99.0);
  zeroVersion[0] = 0;
  lastLen = slowTickTestPayload(last, (int)sizeof(last), 30700u, 25.0);
  UT_ASSERT(firstLen == SLOW_TICK_RECORD_BYTES && zeroLen == firstLen && lastLen == firstLen);
  /* A later version: its own version byte and four bytes after the fields. */
  last[0] = 2;
  memset(last + lastLen, 0xEE, 4);
  lastLen += 4;
  overrunLen = overrunTestPayload(overrun, (int)sizeof(overrun), 3000u,
                                  OVERRUN_RECORD_FLAG_BOTS, 52);

  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_SlowTick, first, (uint16_t)firstLen);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_SlowTick, shortRec, (uint16_t)sizeof(shortRec));
  putEventFrame(&b, log_SlowTick, zeroVersion, (uint16_t)zeroLen);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_SlowTick, last, (uint16_t)lastLen);
  putEventFrame(&b, log_OverrunStats, overrun, (uint16_t)overrunLen);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);

  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic slow tick log failed to build/load");
  UT_ASSERT_MSG(lv_screenSlowTickCount() == 2, "the walk's track has %d records (want 2)",
                lv_screenSlowTickCount());

  /* The load's walk has every record before playback reaches it. */
  UT_ASSERT_MSG(lv_screenSlowTickNear(1000, 200, &now), "the walk missed the first record");
  UT_ASSERT(now.recorded && now.has);
  UT_ASSERT_MSG(now.rec.tick == 30498u && now.rec.total == 612u && now.rec.recording == 500u,
                "first record: tick %u total %u (want 30498, 612)",
                (unsigned)now.rec.tick, (unsigned)now.rec.total);
  UT_ASSERT(now.rec.flags == SLOW_TICK_FLAG_LONG);
  /* The short record and the version 0 one at about 2 s are ignored. */
  UT_ASSERT_MSG(!lv_screenSlowTickNear(2000, 200, &now) && now.recorded,
                "an ignored record is in the track: tick %u", (unsigned)now.rec.tick);
  UT_ASSERT_MSG(lv_screenSlowTickNear(3000, 200, &now) && now.rec.tick == 30700u &&
                now.rec.version == 2 && now.rec.total == 250u,
                "last record: has %d tick %u version %u", (int)now.has,
                (unsigned)now.rec.tick, (unsigned)now.rec.version);
  /* Nothing within 50 ms of 500 ms. */
  UT_ASSERT(!lv_screenSlowTickNear(500, 50, &now));

  /* Playback: one events panel line for each record taken, none for the two
   * ignored ones. */
  linesBefore = g_lvStubEventsAdded;
  for (i = 0; i < 80; i++) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(g_lvStubEventsAdded - linesBefore == 1,
                "%d lines for the first record (want 1)", g_lvStubEventsAdded - linesBefore);
  /* The line is of its own kind, so the events filter can hide it. */
  UT_ASSERT_MSG(g_lvStubLastEventKind == LV_EVK_OVERRUN, "the line's kind is %d (want %d)",
                g_lvStubLastEventKind, (int)LV_EVK_OVERRUN);
  linesBefore = g_lvStubEventsAdded;
  for (i = 0; i < 60; i++) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(g_lvStubEventsAdded - linesBefore == 0,
                "%d lines for the ignored records (want 0)", g_lvStubEventsAdded - linesBefore);
  /* 40 frames: past the last record, short of the file end and its line. */
  linesBefore = g_lvStubEventsAdded;
  for (i = 0; i < 40; i++) {
    lv_screenLogTick();
  }
  UT_ASSERT_MSG(g_lvStubEventsAdded - linesBefore == 1,
                "%d lines for the last record (want 1)", g_lvStubEventsAdded - linesBefore);
  /* The later version's bytes were skipped: the next record is read. */
  lv_screenOverrunNow(&ovr);
  UT_ASSERT_MSG(ovr.has && ovr.rec.roundFrames == 3000u,
                "the overrun record after the slow tick record was not read");
  /* Playback read the same records again: the track still has two. */
  UT_ASSERT_MSG(lv_screenSlowTickCount() == 2, "after playback the track has %d records (want 2)",
                lv_screenSlowTickCount());
  UT_ASSERT(lv_screenSlowTickNear(1000, 200, &now) && now.rec.tick == 30498u);
  UT_ASSERT(!lv_screenSlowTickNear(2000, 200, &now));

  lv_decoderDestroy(lv);
  remove(path);

  /* A recording made before the record: none in it. */
  b.len = 0;
  putHeader(&b);
  putSnapshot(&b, true);
  putNoEvents(&b, 50);
  putEventFrame(&b, log_OverrunStats, overrun, (uint16_t)overrunLen);
  putNoEvents(&b, 50);
  putU8(&b, LOG_QUIT);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic plain log failed to build/load");
  UT_ASSERT(!lv_screenSlowTickNear(1000, 100000, &now));
  UT_ASSERT_MSG(!now.recorded && !now.has, "a file with no record has one");
  for (i = 0; i < 100; i++) {
    lv_screenLogTick();
  }
  lv_screenOverrunNow(&ovr);
  UT_ASSERT_MSG(ovr.has && ovr.rec.roundFrames == 3000u, "the old file's overrun record was not read");
  UT_ASSERT(!lv_screenSlowTickNear(1000, 100000, &now) && !now.recorded);
  lv_decoderDestroy(lv);
  remove(path);
  return 0;
}

/*
 * The tank's hit zone comes from the recording's version (lv_rulesRefresh):
 * a game of 1.91 or earlier used the square, a later one the circle, and a
 * header with no version gives no zone, so no tank outline is drawn.
 */
int run_lv_hitbox_zone_from_version(void) {
  static const struct {
    uint8_t major, minor, revision;
    int want;
  } cases[] = {
      {1, 9, 1, LV_HITBOX_TANK_SQUARE},   /* 1.91, the last square game */
      {1, 1, 9, LV_HITBOX_TANK_SQUARE},   /* 1.19 */
      {1, 9, 2, LV_HITBOX_TANK_CIRCLE},   /* 1.92, the first circle game */
      {2, 0, 2, LV_HITBOX_TANK_CIRCLE},   /* 2.02 */
      {2, 2, 1, LV_HITBOX_TANK_CIRCLE},   /* 2.2.1 */
      {0, 0, 0, LV_HITBOX_TANK_NONE},     /* no version */
  };
  const char *path = "lv_hitbox_zone.wbv";
  size_t c;

  for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
    LogBuf b;
    LogViewerState *lv;
    int want = cases[c].want;
#ifdef BOLO_LEGACY_SQUARE_COLLISION
    if (want == LV_HITBOX_TANK_CIRCLE) want = LV_HITBOX_TANK_SQUARE;
#endif
    b.len = 0;
    putHeaderVersion(&b, "Test", cases[c].major, cases[c].minor, cases[c].revision);
    putSnapshot(&b, true);
    putNoEvents(&b, 10);
    putU8(&b, LOG_QUIT);
    lv = loadSynthetic(&b, path);
    UT_ASSERT_MSG(lv != NULL, "synthetic log %u.%u.%u failed to build/load",
                  cases[c].major, cases[c].minor, cases[c].revision);
    UT_ASSERT_MSG(lv->rules.tankHitZone == want, "version %u.%u.%u gave zone %d, want %d",
                  cases[c].major, cases[c].minor, cases[c].revision, lv->rules.tankHitZone,
                  want);
    lv_decoderDestroy(lv);
    remove(path);
  }
  /* Rule records are only in games after the circle: with them, even a
     file with no version is a circle game. */
  UT_ASSERT(lvHitboxTankZoneFor(0, 0, 0, true) != LV_HITBOX_TANK_NONE);
  UT_ASSERT(lvHitboxTankZoneFor(1, 9, 1, false) == LV_HITBOX_TANK_SQUARE);
  return 0;
}

/*
 * The Server Check (lv_server_check.h) on a real recording, on ask only:
 * set WB_LV_SC_WBV to a .wbv and WB_LV_SC_TICK to a server tick
 * (WB_LV_SC_SPAN, ticks each side, is 30 when not set). It plays the
 * recording with the hit boxes on and prints each check that starts in the
 * window, with its label. With WB_LV_SC_WANT set, one label must be that
 * text. With no file set it skips (UT_SKIP).
 */
int run_lv_server_check_recording(void) {
  const char *path = getenv("WB_LV_SC_WBV");
  const char *tickText = getenv("WB_LV_SC_TICK");
  const char *spanText = getenv("WB_LV_SC_SPAN");
  const char *want = getenv("WB_LV_SC_WANT");
  static char pathBuf[1024];
  static LvServerCheck seen[256];
  int seenN = 0, i;
  uint32_t tick, span, fromTick, toTick;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  bool found = false;
  LvServerCheckTexts t;

  if (path == NULL || path[0] == '\0') {
    UT_SKIP("WB_LV_SC_WBV not set: nothing to check");
  }
  t.lives = "LIVES";
  t.dies = "DIES";
  t.refused = "HOST REFUSED";
  t.notTested = "NOT TESTED";
  t.circleOut = "{string1} {number} > {number2}";
  t.circleIn = "{string1} {number} <= {number2}";
  t.boxOut = "{string1} {number} >= {number2}";
  t.boxIn = "{string1} {number} < {number2}";
  t.offSquare = "{string1} off square";
  t.onSquare = "{string1} on square";
  t.rewind = "(rewind {number})";
  t.estimate = "estimate";
  tick = (tickText != NULL) ? (uint32_t)strtoul(tickText, NULL, 10) : 0;
  span = (spanText != NULL) ? (uint32_t)strtoul(spanText, NULL, 10) : 30;
  fromTick = tick > span ? tick - span : 0;
  toTick = tick + span;
  snprintf(pathBuf, sizeof(pathBuf), "%s", path);

  lv_screenSetHideLobby(0);
  lv_screenSetServerCheck(1);
  lv = lv_decoderCreate(false);
  UT_ASSERT(lv != NULL);
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  UT_ASSERT_MSG(lv_screenLoadMap(pathBuf, 4) == TRUE, "%s did not load", path);
  lv->fastForwarding = TRUE;
  printf("  version %d.%d.%d, rule %s, lgm_blast_shape %d, pill_range %d\n",
         (int)lv->versionMajor, (int)lv->versionMinor, (int)lv->versionRevision,
         lvServerCheckRuleFor(lv->versionMajor, lv->versionMinor, lv->versionRevision) ==
                 LV_SC_RULE_221
             ? "2.2.1"
             : "current",
         (int)lv->rules.lgmBlastShape, (int)lv->rules.pillRange);

  while (lv->isPlaying == TRUE && seenN < (int)(sizeof(seen) / sizeof(seen[0]))) {
    LvServerCheck now[LV_SC_MAX];
    uint32_t nowMs = 0, nowTick;
    int n, k;
    lv_screenLogTick();
    nowTick = lv_screenHasServerTick() ? lv_screenServerTickAt(lv->timeRunning)
                                       : lv->timeRunning / 20u;
    if (nowTick > toTick + 60u) break;
    n = lv_screenServerChecks(now, LV_SC_MAX, &nowMs);
    for (k = 0; k < n; k++) {
      uint32_t at = lv_screenHasServerTick() ? lv_screenServerTickAt(now[k].startMs)
                                             : now[k].startMs / 20u;
      bool dup = false;
      int j;
      if (at < fromTick || at > toTick) continue;
      for (j = 0; j < seenN; j++) {
        if (seen[j].startMs == now[k].startMs && seen[j].builder == now[k].builder &&
            seen[j].blastX == now[k].blastX && seen[j].blastY == now[k].blastY) {
          dup = true;
          break;
        }
      }
      if (dup) continue;
      seen[seenN++] = now[k];
      if (seenN >= (int)(sizeof(seen) / sizeof(seen[0]))) break;
    }
  }
  for (i = 0; i < seenN; i++) {
    const LvServerCheck *c = &seen[i];
    char label[160];
    lvServerCheckLabel(c, &t, label, sizeof(label));
    printf("  tick %u builder %u shooter %u blast (%d,%d) tested (%d,%d) present (%d,%d) "
           "solid %d: %s\n",
           (unsigned)(lv_screenHasServerTick() ? lv_screenServerTickAt(c->startMs)
                                               : c->startMs / 20u),
           (unsigned)c->builder, (unsigned)c->shooter, (int)c->blastX, (int)c->blastY,
           (int)c->testedX, (int)c->testedY, (int)c->presentX, (int)c->presentY,
           c->solid ? 1 : 0, label);
    if (want != NULL && strcmp(label, want) == 0) found = true;
  }
  lv_screenSetServerCheck(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  UT_ASSERT_MSG(want == NULL || found, "no check has the label \"%s\"", want);
  return 0;
}

/*
 * The Server Check estimate for a builder the blast killed, on 2.2.1. The
 * server moves the builders before the shells, tests the builder in the
 * blast, and then he dies and drops the pillbox he holds. The recording's
 * step of the blast has him on his parachute already, far away, and the
 * pillbox on his square: the estimate takes his place and the pillboxes
 * of the step before. (Demon1's builder at tick 30516 of the JonnyWar I
 * game of Nov 19.)
 *
 *   entry 0        snapshot: A and B on the map; pillbox 1 in A's tank
 *   entries 1..49  A's builder out, at A's entry-k place, one row lower
 *   entry 49       he is at (16144, 15616), on square (63, 61)
 *   entry 50       a new explosion (a pillbox's shell: no tank behind it)
 *                  whose blast is at (16176, 15664), 57 away on his
 *                  square; he is on his parachute at (142, 144); the
 *                  pillbox is put down on (63, 61) with armour 0
 *
 *   entry 60       a new explosion 57 away from B's builder, on his
 *                  square, and pillbox 2 put down there: a tank the shell
 *                  killed drops his pillboxes before the test
 *
 * One check, at entry 50: builder 0, no shooter, tested at his entry-49
 * place, open ground (his own pillbox is put down after the test):
 * "DIES 57 <= 128 estimate". None before it. At entry 60, builder 1: the
 * pillbox counts, "DIES on square estimate".
 */
#define LV_SC_KILL_ENTRY 50
#define LV_SC_TANK_ENTRY 60
static void putScLgm(LogBuf *b, int slot, uint8_t frame, int32_t wx, int32_t wy) {
  putU8(b, log_LgmLocation);
  putU8(b, 0); putU8(b, 4);
  putU8(b, (uint8_t)((slot << 4) | frame));
  putU8(b, (uint8_t)(wx / 256));
  putU8(b, (uint8_t)(wy / 256));
  putU8(b, (uint8_t)((((wx % 256) / 16) << 4) | ((wy % 256) / 16)));
}

int run_lv_server_check_builder_killed(void) {
  const char *path = "lv_server_check_builder_killed.wbv";
  /* Two pillboxes: x, y, armour, owner, speed, inTank, reload, justSeen,
     coolDown. Both are in A's tank. */
  static const uint8_t pills[20] = {19, 2, 0, 0, 0, 0, 50, 1, 0, 0, 0,
                                    0, 0, 0, 0, 50, 1, 0, 0, 0};
  const int32_t lgmX = (int32_t)lagDrawPlace(0, LV_SC_KILL_ENTRY - 1) * 16;
  const int32_t lgmY = (LAG_DRAW_ROW + 1) * 256;
  const int32_t explX = lgmX + 32 - 128, explY = lgmY + 48 - 128;
  const int32_t bLgmX = (int32_t)lagDrawPlace(1, LV_SC_TANK_ENTRY) * 16;
  const int32_t bExplX = bLgmX + 32 - 128;
  LogBuf b;
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  LvServerCheck got[LV_SC_MAX];
  uint32_t nowMs = 0;
  int k, n;

  UT_ASSERT(lgmX == 16144 && lgmY == 15616);
  b.len = 0;
  putHeaderVersion(&b, "Test", 2, 2, 1);
  putLagDrawSnapshotPills(&b, 0, pills, (int)sizeof(pills));
  for (k = 1; k <= LV_SC_TANK_ENTRY + 3; k++) {
    bool kill = (k == LV_SC_KILL_ENTRY);
    bool blast = (k >= LV_SC_KILL_ENTRY && k <= LV_SC_KILL_ENTRY + 3);
    bool tankKill = (k == LV_SC_TANK_ENTRY);
    bool bBlast = (k >= LV_SC_TANK_ENTRY);
    putU8(&b, LOG_EVENT);
    putU8(&b, (uint8_t)(4 + (blast ? 1 : 0) + (kill ? 3 : 0) + (bBlast ? 1 : 0) +
                        (tankKill ? 3 : 0)));
    putLagDrawLocation(&b, 0, k);
    putLagDrawLocation(&b, 1, k);
    putScLgm(&b, 1, 0, (int32_t)lagDrawPlace(1, k) * 16, lgmY);
    if (k < LV_SC_KILL_ENTRY) {
      putScLgm(&b, 0, 0, (int32_t)lagDrawPlace(0, k) * 16, lgmY);
    } else {
      putScLgm(&b, 0, LGM_HELICOPTER_FRAME, 142 * 256, 144 * 256);
    }
    if (blast) {
      putLagBlast(&b, explX, explY, (uint8_t)(8 - (k - LV_SC_KILL_ENTRY)));
    }
    if (kill) {
      putU8(&b, log_PillSetInTank);
      putU8(&b, 0); putU8(&b, 1);
      putU8(&b, 0x00);                  /* pillbox 0, not in a tank */
      putU8(&b, log_PillSetPlace);
      putU8(&b, 0); putU8(&b, 3);
      putU8(&b, 0); putU8(&b, (uint8_t)(lgmX / 256)); putU8(&b, (uint8_t)(lgmY / 256));
      putU8(&b, log_PillSetHealth);
      putU8(&b, 0); putU8(&b, 1);
      putU8(&b, 0x00);                  /* v2: pillbox 0, armour 0 */
    }
    if (bBlast) {
      putLagBlast(&b, bExplX, explY, (uint8_t)(8 - (k - LV_SC_TANK_ENTRY)));
    }
    if (tankKill) {
      putU8(&b, log_PillSetInTank);
      putU8(&b, 0); putU8(&b, 1);
      putU8(&b, 0x10);                  /* pillbox 1, not in a tank */
      putU8(&b, log_PillSetPlace);
      putU8(&b, 0); putU8(&b, 3);
      putU8(&b, 1); putU8(&b, (uint8_t)(bLgmX / 256)); putU8(&b, (uint8_t)(lgmY / 256));
      putU8(&b, log_PillSetHealth);
      putU8(&b, 0); putU8(&b, 1);
      putU8(&b, 0x10);                  /* v2: pillbox 1, armour 0 */
    }
  }
  putU8(&b, LOG_QUIT);

  lv_screenSetHideLobby(0);
  lv_screenSetServerCheck(1);
  lv = loadSynthetic(&b, path);
  UT_ASSERT_MSG(lv != NULL, "synthetic builder kill log failed to build/load");
  UT_ASSERT(lvServerCheckRuleFor(lv->versionMajor, lv->versionMinor, lv->versionRevision) ==
            LV_SC_RULE_221);

  if (lagDrawPlayTo(lv, LV_SC_KILL_ENTRY - 1) != 0) return 1;
  n = lv_screenServerChecks(got, LV_SC_MAX, &nowMs);
  UT_ASSERT_MSG(n == 0, "%d checks before the blast", n);

  if (lagDrawPlayTo(lv, LV_SC_KILL_ENTRY) != 0) return 1;
  UT_ASSERT_MSG(lv->pb->item[0].x == lgmX / 256 && lv->pb->item[0].inTank == FALSE,
                "the pillbox was not put down: (%u, %u) in tank %d",
                (unsigned)lv->pb->item[0].x, (unsigned)lv->pb->item[0].y,
                (int)lv->pb->item[0].inTank);
  n = lv_screenServerChecks(got, LV_SC_MAX, &nowMs);
  UT_ASSERT_MSG(n == 1, "%d checks at the blast (want 1)", n);
  UT_ASSERT(!got[0].exact && got[0].builder == 0 && got[0].shooter == BUILDER_CHECK_NONE);
  UT_ASSERT_MSG(got[0].startMs == lagDrawMs(LV_SC_KILL_ENTRY), "start %u",
                (unsigned)got[0].startMs);
  UT_ASSERT_MSG(got[0].blastX == explX + 128 && got[0].blastY == explY + 128,
                "blast (%d, %d)", (int)got[0].blastX, (int)got[0].blastY);
  UT_ASSERT_MSG(got[0].presentX == lgmX && got[0].presentY == lgmY &&
                    got[0].testedX == lgmX && got[0].testedY == lgmY,
                "tested (%d, %d) present (%d, %d), want (%d, %d)", (int)got[0].testedX,
                (int)got[0].testedY, (int)got[0].presentX, (int)got[0].presentY, (int)lgmX,
                (int)lgmY);
  UT_ASSERT_MSG(!got[0].solid, "the square is solid: the pillbox put down at the blast "
                               "counted");
  UT_ASSERT_MSG(got[0].result == BUILDER_CHECK_DIES, "result %u", (unsigned)got[0].result);
  {
    LvServerCheckTexts t;
    char label[160];
    t.lives = "LIVES";
    t.dies = "DIES";
    t.refused = "HOST REFUSED";
    t.notTested = "NOT TESTED";
    t.circleOut = "{string1} {number} > {number2}";
    t.circleIn = "{string1} {number} <= {number2}";
    t.boxOut = "{string1} {number} >= {number2}";
    t.boxIn = "{string1} {number} < {number2}";
    t.offSquare = "{string1} off square";
    t.onSquare = "{string1} on square";
    t.rewind = "(rewind {number})";
    t.estimate = "estimate";
    lvServerCheckLabel(&got[0], &t, label, sizeof(label));
    UT_ASSERT_MSG(strcmp(label, "DIES 57 <= 128 estimate") == 0, "label \"%s\"", label);
  }

  /* The steps after it make no new check: the explosion is not new. */
  if (lagDrawPlayTo(lv, LV_SC_KILL_ENTRY + 3) != 0) return 1;
  n = lv_screenServerChecks(got, LV_SC_MAX, &nowMs);
  UT_ASSERT_MSG(n == 1, "%d checks after the blast (want 1)", n);

  /* B's builder: the tank's pillbox counts, so the square is solid. */
  if (lagDrawPlayTo(lv, LV_SC_TANK_ENTRY) != 0) return 1;
  n = lv_screenServerChecks(got, LV_SC_MAX, &nowMs);
  {
    int at = -1, j;
    for (j = 0; j < n; j++) {
      if (got[j].startMs == lagDrawMs(LV_SC_TANK_ENTRY)) {
        UT_ASSERT_MSG(at < 0, "two checks at entry %d", LV_SC_TANK_ENTRY);
        at = j;
      }
    }
    UT_ASSERT_MSG(at >= 0, "no check at entry %d (%d checks)", LV_SC_TANK_ENTRY, n);
    UT_ASSERT_MSG(got[at].builder == 1 && got[at].presentX == bLgmX && got[at].solid &&
                      got[at].onSquare && got[at].result == BUILDER_CHECK_DIES,
                  "builder %u present %d solid %d on square %d result %u",
                  (unsigned)got[at].builder, (int)got[at].presentX, (int)got[at].solid,
                  (int)got[at].onSquare, (unsigned)got[at].result);
  }

  lv_screenSetServerCheck(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  remove(path);
  return 0;
}

/* The lag view's notice for one forward step (lv_lagNoticeFor): a line only
 * when the view drew an older frame than at the step before, naming the
 * player's lag change and the snapshot hold when there are, and a plain
 * line when there is neither. */
int run_lv_lag_notice(void) {
  LvLagNotice n;
  LvLagRecord was = {378520, 40, 3};
  LvLagRecord now = {378540, 41, 4};
  LvLagHold hold;
  LvLagHold none;

  memset(&none, 0, sizeof(none));
  memset(&hold, 0, sizeof(hold));
  hold.on = true;
  hold.ms = 60;
  hold.gameMs = 20;
  hold.tickFrom = 30498;
  hold.tickTo = 30500;

  /* The view moved on or stayed: nothing, a hold or not. */
  lv_lagNoticeFor(&n, true, true, 378440, 378460, &was, &now, &hold);
  UT_ASSERT(!n.any && !n.back && !n.lag && !n.hold);
  lv_lagNoticeFor(&n, true, true, 378440, 378440, &was, &now, &hold);
  UT_ASSERT(!n.any);
  /* The view off, or no frame noted at the step before: nothing. */
  lv_lagNoticeFor(&n, false, true, 378440, 378420, &was, &now, &hold);
  UT_ASSERT(!n.any);
  lv_lagNoticeFor(&n, true, false, 378440, 378420, &was, &now, &hold);
  UT_ASSERT(!n.any);

  /* Back 20 ms with the rewind 3 -> 4 and a hold: both lines. */
  lv_lagNoticeFor(&n, true, true, 378440, 378420, &was, &now, &hold);
  UT_ASSERT(n.any && n.back && n.backMs == 20);
  UT_ASSERT(n.lag && n.behindWas == 60 && n.behindNow == 80);
  UT_ASSERT(n.rttWas == 40 && n.rttNow == 41);
  UT_ASSERT(n.hold && n.run.ms == 60 && n.run.gameMs == 20);
  UT_ASSERT(n.run.tickFrom == 30498 && n.run.tickTo == 30500);

  /* Back with no hold: the lag line alone. */
  lv_lagNoticeFor(&n, true, true, 378440, 378420, &was, &now, &none);
  UT_ASSERT(n.any && n.lag && !n.hold);
  lv_lagNoticeFor(&n, true, true, 378440, 378420, &was, &now, NULL);
  UT_ASSERT(n.any && n.lag && !n.hold);

  /* Back with the same record: no lag line; the hold line, or the plain
     line alone. */
  lv_lagNoticeFor(&n, true, true, 378440, 378420, &now, &now, &hold);
  UT_ASSERT(n.any && n.back && !n.lag && n.hold);
  lv_lagNoticeFor(&n, true, true, 378440, 378420, &now, &now, &none);
  UT_ASSERT(n.any && n.back && !n.lag && !n.hold);
  /* Only the round trip changed: still the lag line. */
  was.rewind = 4;
  lv_lagNoticeFor(&n, true, true, 378440, 378420, &was, &now, NULL);
  UT_ASSERT(n.lag && n.behindWas == 80 && n.behindNow == 80 && n.rttWas == 40);
  /* No record at the step before: no lag line. */
  lv_lagNoticeFor(&n, true, true, 378440, 378400, NULL, &now, NULL);
  UT_ASSERT(n.any && n.backMs == 40 && !n.lag);
  return 0;
}

/*
 * The lag view's notice on a real recording, on ask only: set WB_LV_LN_WBV
 * to the JonnyWar I game of Nov 19 ("2026-11-19 19.28 JonnyWar I - Demon3,
 * rooklift, jasanimi, Sethos, Demon1.wbv"). With no file set it skips
 * (UT_SKIP). The view is on for Demon1 (slot 4). At 378500 the server wrote
 * the block before a snapshot, at 378520 the snapshot and at 378540 the
 * server tick: the game moved one step (ticks 30498 to 30500) in 60 ms of
 * playback, and the view holds at 378500. At 378540 Demon1's rewind goes
 * 3 -> 4 (60 -> 80 ms behind, round trip 40 -> 41 ms), so the frame drawn
 * goes from 378440 to 378420. Forward play gives one notice there, with
 * both lines; a seek back or a long seek forward over it gives none; a one
 * step seek onto it (the "." key) gives it again.
 */
int run_lv_lag_notice_recording(void) {
  const char *path = getenv("WB_LV_LN_WBV");
  static char pathBuf[1024];
  LogViewerState *lv;
  int savedHide = lv_screenGetHideLobby();
  LvLagNotice n;
  uint32_t serial, notices = 0, noticeAt = 0;

  if (path == NULL || path[0] == '\0') {
    UT_SKIP("WB_LV_LN_WBV not set: nothing to check");
  }
  snprintf(pathBuf, sizeof(pathBuf), "%s", path);
  lv_screenSetHideLobby(0);
  lv_screenSetLagFeature(1);
  lv = lv_decoderCreate(false);
  UT_ASSERT(lv != NULL);
  lv_screenSetSizeX(30);
  lv_screenSetSizeY(30);
  UT_ASSERT_MSG(lv_screenLoadMap(pathBuf, 4) == TRUE, "%s did not load", path);
  lv->fastForwarding = FALSE;
  lv_screenSeekToTimeMs(378000);
  UT_ASSERT(lv->timeRunning == 378000);
  lv_screenLagViewSet(4);
  UT_ASSERT(lv_screenLagViewSlot() == 4);

  /* Forward play over the snapshot. */
  serial = lv_screenLagNotice(NULL);
  while (lv->isPlaying == TRUE && lv->timeRunning < 378700) {
    uint32_t s;
    lv_screenLogTick();
    s = lv_screenLagNotice(&n);
    if (s != serial) {
      serial = s;
      notices++;
      noticeAt = lv->timeRunning;
      printf("  notice at %u: back %u ms, lag %d (%d -> %d behind, %d -> %d rtt), "
             "hold %d (%u ms, game %u ms, tick %u to %u)\n",
             (unsigned)n.atMs, (unsigned)n.backMs, (int)n.lag, n.behindWas, n.behindNow,
             n.rttWas, n.rttNow, (int)n.hold, (unsigned)n.run.ms, (unsigned)n.run.gameMs,
             (unsigned)n.run.tickFrom, (unsigned)n.run.tickTo);
    }
  }
  UT_ASSERT_MSG(notices == 1 && noticeAt == 378540, "%u notices, the last at %u",
                (unsigned)notices, (unsigned)noticeAt);
  lv_screenLagNotice(&n);
  UT_ASSERT(n.any && n.atMs == 378540 && n.back && n.backMs == 20);
  UT_ASSERT(n.lag && n.behindWas == 60 && n.behindNow == 80);
  UT_ASSERT(n.rttWas == 40 && n.rttNow == 41);
  UT_ASSERT(n.hold && n.run.tickFrom == 30498 && n.run.tickTo == 30500);
  UT_ASSERT(n.run.ms == 60 && n.run.gameMs == 20);

  /* A seek back, a long seek forward over the step and a step back: none. */
  lv_screenSeekToTimeMs(378400);
  lv_screenSeekToTimeMs(378600);
  lv_screenSeekToTimeMs(378580);
  UT_ASSERT(lv_screenLagNotice(NULL) == serial);
  /* A one-step seek onto it, as the "." key makes: the notice again. */
  lv_screenSeekToTimeMs(378520);
  UT_ASSERT(lv->timeRunning == 378520);
  lv_screenSeekToTimeMs(378540);
  UT_ASSERT_MSG(lv_screenLagNotice(&n) == serial + 1, "a one-step seek gave no notice");
  UT_ASSERT(n.atMs == 378540 && n.lag && n.hold);
  /* A change of player gives none: the view moved to another player and
     back, and forward play from there. */
  serial = lv_screenLagNotice(NULL);
  lv_screenSeekToTimeMs(378500);
  lv_screenLogTick();
  lv_screenLagViewSet(-1);
  lv_screenLagViewSet(4);
  lv_screenLogTick();
  UT_ASSERT(lv->timeRunning == 378540);
  UT_ASSERT(lv_screenLagNotice(NULL) == serial);

  lv_screenLagViewSet(-1);
  lv_screenSetLagFeature(0);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(savedHide);
  return 0;
}
