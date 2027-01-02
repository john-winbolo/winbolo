/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_summary.c - a recording described as summary.json and tracks.json.
 * lv_summary.h says what the two are; docs/summary-format.md is their
 * contract.
 *
 * How it works. The zip is checked first: log.dat must be there and start
 * WBOLOMOV with a version byte of 3 or less, and no member may say it
 * inflates past the limit. The decoder then loads the log from a copy of the
 * bytes, with its inflation held to the same limit, and plays it from its
 * first byte one 20 ms step at a time with a listener set
 * (lv_screenSetObserver), as the text dump does, so no host callback runs.
 *
 * The listener is handed each record before it is applied. For a framed log
 * (version 2 and later) that gives its bytes: who killed whom, which builder
 * died, an owner change that was a migration, map changes, pauses, votes,
 * settings and scenario scores. After each step the decoder's world is read:
 * who is in each seat, where each tank is, who holds each pillbox and base.
 * An older log gives no record bytes, so what it can say comes from that
 * world alone (deaths and kills from the decoder's tallies, map changes from
 * comparing the map).
 *
 * A step with no record and no snapshot changes nothing in the world, so it
 * only adds 20 ms to the clocks; this keeps a log that sat idle for days
 * fast.
 *
 * Rounds: a round starts at the first step that is not in the lobby and
 * holds the round's world (the game start the load found, or the first
 * snapshot after a log_LobbyExit), and ends at the step before a
 * log_LobbyEnter, before the server tick goes back to a lower number, or at
 * the end of the log.
 *
 * The attribution track, when the zip has one, is read once playback is
 * done and applied to the last round, and only when that round was still
 * going at the end of the log (the server starts the track again at each
 * round start): its ticks are put on the playback clock, each record is
 * given to the player in that seat at that moment, and the
 * round_stats_derive code gives the awards and highlights, as lv_stats.c
 * does for the viewer. The main round (the one with the most play time) is
 * the one written in full and the one tracks.json is for; in a file a
 * server wrote the two are the same round.
 *
 * Every number taken from the file is checked before it is used as an index.
 * Nothing here uses floating point.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_global.h"
#include "backend.h"
#include "logviewer.h"
#include "lv_log.h"
#include "lv_bolo_map.h"
#include "lv_pillbox.h"
#include "lv_bases.h"
#include "lv_starts.h"
#include "lv_players.h"
#include "lv_attribution.h"
#include "lv_presentation.h"
#include "lv_scripts.h"
#include "blocks.h"
#include "game_settings_blob.h"
#include "pause_record.h"
#include "attribution_track.h"
#include "round_stats.h"
#include "round_stats_derive.h"
#include "unzip.h"
#include "zlib.h"
#include "third_party/sha256/sha256.h"
#include "lv_summary.h"

/* Playback time per decoder step. */
#define SUM_STEP_MS        20u
/* Playback stops this long past the log's measured end, as the dump does,
   so a log the decoder cannot finish does not run for ever. */
#define SUM_END_SLACK_MS   60000u
/* Rounds kept from one file. */
#define SUM_ROUNDS_MAX     64
/* Stays (players list entries) kept from one file, over all its rounds. */
#define SUM_PIDS_MAX       1024
/* Events held while playing, over all the rounds of a file together, before
   the --max-events cut. */
#define SUM_EVENTS_HELD_MAX 1000000u
/* Entries in one pillbox's or base's ownership list, and in all of them over
   the file together. */
#define SUM_CHANGES_MAX    20000u
#define SUM_CHANGES_HELD_MAX 1000000u
/* Rows in each held series, and in all of them over the file together. */
#define SUM_HELD_ROWS_MAX  50000u
#define SUM_HELD_ROWS_FILE_MAX 200000u
/* A seat's stays kept over the file: past this a player who comes back
   carries on the stay before. */
#define SUM_STAYS_MAX      1000000u
/* Whole-map comparisons a round makes, for the steps of an older log whose
   map changes cannot be listed one by one. Past this its map changes stop. */
#define SUM_MAP_SCANS_MAX  1000u
/* What summary.json lists, which keeps it to a few megabytes whatever the
   recording holds. The main round: ownership entries over all its
   pillboxes and bases together, rows of each held series, and kills_of
   pairs over all its players. Every other round: events, ownership entries
   for each pillbox and base, and rows of each held series. */
#define SUM_OUT_CHANGES_MAIN 10000u
#define SUM_OUT_HELD_MAIN    2000u
#define SUM_OUT_PAIRS_MAIN   20000u
#define SUM_OUT_EVENTS_OTHER 32u
#define SUM_OUT_CHANGES_OTHER 8u
#define SUM_OUT_HELD_OTHER   32u
/* How long a round may run past its time limit and still have ended by it. */
#define SUM_LIMIT_AFTER_MS 30000u
/* Map changes listed in tracks.json. */
#define SUM_TERRAIN_MAX    50000u
/* Samples in tracks.json. */
#define SUM_SAMPLES_MAX    7200u
/* Base sample spacing. */
#define SUM_SAMPLE_MS      1000u
/* A stop on one square counts as idle from this long. */
#define SUM_IDLE_MIN_MS    30000u
/* A move longer than this between two steps is a respawn, in world units. */
#define SUM_JUMP_MAX       (8u * 256u)
/* How far apart an event and its attribution record may be on the clock. */
#define SUM_MATCH_MS       2000
/* Team numbers: 1 to 16, one for each alliance group the decoder colours
   (a player in no alliance is a group of one). Held columns are indexed by
   team number, and the neutral column is the last. */
#define SUM_TEAMS          17
#define SUM_HELD_COLS      (SUM_TEAMS + 1)
#define SUM_NEUTRAL_COL    SUM_TEAMS
/* Records of one kind the listener keeps for one step. */
#define SUM_STEP_LIST_MAX  64
/* A pillbox's state in the ownership list. */
#define SUM_PILL_ON_MAP    0
#define SUM_PILL_CARRIED   1
#define SUM_PILL_DEAD      2

/* --- Growable text -------------------------------------------------- */

typedef struct {
  char  *p;
  size_t len;
  size_t cap;
  bool   oom;
} SumBuf;

static void bufPut(SumBuf *b, const char *s, size_t n) {
  if (b->oom || n == 0) return;
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 4096;
    char  *grown;
    while (cap < b->len + n + 1) cap *= 2;
    grown = (char *)realloc(b->p, cap);
    if (grown == NULL) {
      b->oom = true;
      return;
    }
    b->p = grown;
    b->cap = cap;
  }
  memcpy(b->p + b->len, s, n);
  b->len += n;
  b->p[b->len] = '\0';
}

static void bufPuts(SumBuf *b, const char *s) { bufPut(b, s, strlen(s)); }

/* --- JSON writer ----------------------------------------------------
 * Keys go out in the order they are written. Pretty output puts each member
 * of an object or array on its own line, two spaces an indent, except inside
 * a container opened flat, which stays on one line. */

#define JS_DEPTH_MAX 32

typedef struct {
  SumBuf buf;
  bool   pretty;
  int    depth;
  int    flat;                     /* containers open flat */
  bool   first[JS_DEPTH_MAX];      /* nothing written yet at that depth */
  bool   isFlat[JS_DEPTH_MAX];     /* that container was opened flat */
} Js;

static void jsNewline(Js *j) {
  int i;
  if (!j->pretty || j->flat > 0) return;
  bufPut(&j->buf, "\n", 1);
  for (i = 0; i < j->depth; i++) bufPut(&j->buf, "  ", 2);
}

/* The separator and key before a value. */
static void jsKey(Js *j, const char *key) {
  if (j->depth > 0) {
    if (!j->first[j->depth]) {
      bufPut(&j->buf, ",", 1);
      if (j->pretty && j->flat > 0) bufPut(&j->buf, " ", 1);
    }
    j->first[j->depth] = false;
    jsNewline(j);
  }
  if (key != NULL) {
    bufPut(&j->buf, "\"", 1);
    bufPuts(&j->buf, key);
    bufPuts(&j->buf, j->pretty ? "\": " : "\":");
  }
}

static void jsOpen(Js *j, const char *key, char ch, bool flat) {
  jsKey(j, key);
  bufPut(&j->buf, &ch, 1);
  if (j->depth + 1 >= JS_DEPTH_MAX) {
    j->buf.oom = true;   /* never happens: the documents are shallow */
    return;
  }
  j->depth++;
  j->first[j->depth] = true;
  j->isFlat[j->depth] = flat;
  if (flat) j->flat++;
}

static void jsClose(Js *j, char ch) {
  bool wasFlat = j->isFlat[j->depth];
  bool empty = j->first[j->depth];
  if (j->depth <= 0) return;
  j->depth--;
  if (wasFlat) {
    j->flat--;
  } else if (!empty) {
    jsNewline(j);
  }
  bufPut(&j->buf, &ch, 1);
}

static void jsObj(Js *j, const char *key, bool flat) { jsOpen(j, key, '{', flat); }
static void jsObjEnd(Js *j) { jsClose(j, '}'); }
static void jsArr(Js *j, const char *key, bool flat) { jsOpen(j, key, '[', flat); }
static void jsArrEnd(Js *j) { jsClose(j, ']'); }

static void jsInt(Js *j, const char *key, int64_t v) {
  char text[32];
  jsKey(j, key);
  snprintf(text, sizeof(text), "%lld", (long long)v);
  bufPuts(&j->buf, text);
}

static void jsNull(Js *j, const char *key) {
  jsKey(j, key);
  bufPuts(&j->buf, "null");
}

static void jsBool(Js *j, const char *key, bool v) {
  jsKey(j, key);
  bufPuts(&j->buf, v ? "true" : "false");
}

/* An int, or null when known is false. */
static void jsIntOr(Js *j, const char *key, bool known, int64_t v) {
  if (known) jsInt(j, key, v); else jsNull(j, key);
}

/* Text as valid UTF-8: an invalid sequence becomes U+FFFD, control
 * characters (C0, DEL and C1) are dropped, and the quote and backslash are
 * escaped. Nothing else is changed. */
static void jsText(SumBuf *b, const char *s) {
  const unsigned char *p = (const unsigned char *)(s != NULL ? s : "");

  bufPut(b, "\"", 1);
  while (*p != '\0') {
    unsigned c = *p;
    int need;
    unsigned cp;
    int k;

    if (c < 0x80) {
      if (c < 0x20 || c == 0x7F) {
        p++;
        continue;
      }
      if (c == '"' || c == '\\') bufPut(b, "\\", 1);
      bufPut(b, (const char *)p, 1);
      p++;
      continue;
    }
    if (c >= 0xC2 && c <= 0xDF) { need = 1; cp = c & 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) { need = 2; cp = c & 0x0F; }
    else if (c >= 0xF0 && c <= 0xF4) { need = 3; cp = c & 0x07; }
    else { bufPuts(b, "\xEF\xBF\xBD"); p++; continue; }
    for (k = 1; k <= need; k++) {
      if ((p[k] & 0xC0) != 0x80) break;
      cp = (cp << 6) | (p[k] & 0x3F);
    }
    if (k <= need ||
        (need == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) ||
        (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) {
      bufPuts(b, "\xEF\xBF\xBD");
      p++;
      continue;
    }
    if (cp < 0xA0) {   /* C1 control */
      p += need + 1;
      continue;
    }
    bufPut(b, (const char *)p, (size_t)need + 1);
    p += need + 1;
  }
  bufPut(b, "\"", 1);
}

static void jsStr(Js *j, const char *key, const char *s) {
  jsKey(j, key);
  jsText(&j->buf, s);
}

static void jsStrOr(Js *j, const char *key, const char *s) {
  if (s == NULL) jsNull(j, key); else jsStr(j, key, s);
}

static void base64(SumBuf *b, const uint8_t *in, size_t n) {
  static const char tbl[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char   out[4];
  size_t i;

  for (i = 0; i + 2 < n; i += 3) {
    uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8) | in[i + 2];
    out[0] = tbl[(v >> 18) & 63];
    out[1] = tbl[(v >> 12) & 63];
    out[2] = tbl[(v >> 6) & 63];
    out[3] = tbl[v & 63];
    bufPut(b, out, 4);
  }
  if (i < n) {
    uint32_t v = (uint32_t)in[i] << 16;
    if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
    out[0] = tbl[(v >> 18) & 63];
    out[1] = tbl[(v >> 12) & 63];
    out[2] = (i + 1 < n) ? tbl[(v >> 6) & 63] : '=';
    out[3] = '=';
    bufPut(b, out, 4);
  }
}

static void jsBase64(Js *j, const char *key, const uint8_t *in, size_t n) {
  jsKey(j, key);
  bufPut(&j->buf, "\"", 1);
  base64(&j->buf, in, n);
  bufPut(&j->buf, "\"", 1);
}

/* --- The map: canon hash, bounds, BMAPBOLO ----------------------------
 * A map here is its terrain as the game keeps it, column by column
 * (terrain[x * 256 + y]), and the pillboxes, bases and starts. */

typedef struct {
  uint8_t x, y, owner, armour, speed;
} SumPillRec;

typedef struct {
  uint8_t x, y, owner, armour, shells, mines;
} SumBaseRec;

typedef struct {
  uint8_t x, y, dir;
} SumStartRec;

typedef struct {
  uint8_t    *terrain;              /* 65536 bytes */
  int         numPills, numBases, numStarts;
  SumPillRec  pills[MAX_PILLS];
  SumBaseRec  bases[MAX_BASES];
  SumStartRec starts[MAX_STARTS];
} SumMap;

static int cmpYX(const void *a, const void *b) {
  const uint8_t *p = (const uint8_t *)a;
  const uint8_t *q = (const uint8_t *)b;
  if (p[1] != q[1]) return (int)p[1] - (int)q[1];
  return (int)p[0] - (int)q[0];
}

static void hashPoints(Sha256Ctx *c, uint8_t (*xy)[2], int n) {
  qsort(xy, (size_t)n, sizeof(xy[0]), cmpYX);
  sha256Update(c, xy, (size_t)n * 2);
}

/* canon_hash: SHA-256 of the 65,536 terrain bytes row by row, mined squares
   as their unmined kind and boats as river; 0xFF; the pillboxes' x, y sorted
   by (y, x); 0xFF; the bases' the same; 0xFF; the starts' the same. */
static void mapCanonHash(const SumMap *m, char out[65]) {
  Sha256Ctx c;
  uint8_t   row[256];
  uint8_t   xy[MAX_TANKS > 16 ? MAX_TANKS : 16][2];
  uint8_t   sep = 0xFF;
  uint8_t   digest[SHA256_DIGEST_LEN];
  int       x, y, i;

  sha256Init(&c);
  for (y = 0; y < 256; y++) {
    for (x = 0; x < 256; x++) {
      uint8_t t = m->terrain[x * 256 + y];
      if (t >= MINE_START && t <= MINE_END) t = (uint8_t)(t - MINE_SUBTRACT);
      else if (t == BOAT) t = RIVER;
      row[x] = t;
    }
    sha256Update(&c, row, sizeof(row));
  }
  sha256Update(&c, &sep, 1);
  for (i = 0; i < m->numPills; i++) { xy[i][0] = m->pills[i].x; xy[i][1] = m->pills[i].y; }
  hashPoints(&c, xy, m->numPills);
  sha256Update(&c, &sep, 1);
  for (i = 0; i < m->numBases; i++) { xy[i][0] = m->bases[i].x; xy[i][1] = m->bases[i].y; }
  hashPoints(&c, xy, m->numBases);
  sha256Update(&c, &sep, 1);
  for (i = 0; i < m->numStarts; i++) { xy[i][0] = m->starts[i].x; xy[i][1] = m->starts[i].y; }
  hashPoints(&c, xy, m->numStarts);
  sha256Final(&c, digest);
  sha256Hex(digest, out);
}

/* The box round everything that is not deep sea, as lv_screenLandBox finds
   it. Returns false for a map with nothing on it. */
static bool mapBounds(const SumMap *m, int box[4]) {
  bool has = false;
  int  x, y, i;

#define SUM_BOX_ADD(px, py) do {                                       \
    int ax = (px), ay = (py);                                          \
    if (!has) { box[0] = box[2] = ax; box[1] = box[3] = ay; has = true; } \
    else {                                                             \
      if (ax < box[0]) box[0] = ax;                                    \
      if (ax > box[2]) box[2] = ax;                                    \
      if (ay < box[1]) box[1] = ay;                                    \
      if (ay > box[3]) box[3] = ay;                                    \
    }                                                                  \
  } while (0)

  for (x = 0; x < 256; x++) {
    for (y = 0; y < 256; y++) {
      if (m->terrain[x * 256 + y] != DEEP_SEA) SUM_BOX_ADD(x, y);
    }
  }
  for (i = 0; i < m->numPills; i++) SUM_BOX_ADD(m->pills[i].x, m->pills[i].y);
  for (i = 0; i < m->numBases; i++) SUM_BOX_ADD(m->bases[i].x, m->bases[i].y);
  for (i = 0; i < m->numStarts; i++) SUM_BOX_ADD(m->starts[i].x, m->starts[i].y);
#undef SUM_BOX_ADD
  return has;
}

/* The map as a standard version 1 BMAPBOLO file, every pillbox and base
   neutral, the terrain written in runs by the viewer's own run builder. */
static bool mapWriteBmap(const SumMap *m, SumBuf *out) {
  struct mapObj *mo;
  map    mv;
  BYTE   xPos = 0, yPos = 0;
  uint8_t head[12];
  int    i;

  mo = (struct mapObj *)malloc(sizeof(struct mapObj));
  if (mo == NULL) return false;
  /* A damaged recording's map may have a row with no deep sea or a square
     that is not a terrain kind; the run builder writes both as deep sea
     (lv_mapRunPos, bolo_map.c). */
  for (i = 0; i < 256; i++) {
    memcpy(mo->mapItem[i], m->terrain + i * 256, 256);
  }
  mv = mo;
  memcpy(head, "BMAPBOLO", 8);
  head[8]  = 1;
  head[9]  = (uint8_t)m->numPills;
  head[10] = (uint8_t)m->numBases;
  head[11] = (uint8_t)m->numStarts;
  bufPut(out, (const char *)head, sizeof(head));
  for (i = 0; i < m->numPills; i++) {
    uint8_t r[5] = { m->pills[i].x, m->pills[i].y, NEUTRAL, m->pills[i].armour,
                     m->pills[i].speed };
    bufPut(out, (const char *)r, sizeof(r));
  }
  for (i = 0; i < m->numBases; i++) {
    uint8_t r[6] = { m->bases[i].x, m->bases[i].y, NEUTRAL, m->bases[i].armour,
                     m->bases[i].shells, m->bases[i].mines };
    bufPut(out, (const char *)r, sizeof(r));
  }
  for (i = 0; i < m->numStarts; i++) {
    uint8_t r[3] = { m->starts[i].x, m->starts[i].y, m->starts[i].dir };
    bufPut(out, (const char *)r, sizeof(r));
  }
  while (yPos < 0xFF) {
    bmapRun run;
    int32_t len = lv_mapPrepareRun(&mv, &run, &xPos, &yPos);
    if (len < 4 || len > (int32_t)sizeof(run)) break;
    bufPut(out, (const char *)&run, (size_t)len);
  }
  free(mo);
  return !out->oom;
}

/* The terrain runs of a map file, read exactly as bolo_map.c's mapReadRuns
   and mapProcessRun read them, so a file the game refuses is refused here
   and one it takes gives the same squares: each run's bytes are taken one
   at a time through the same nibble states, the run must end on its endx,
   a run that reaches the end of the file fails, and the file may end at a
   run header (a short header, or none) as well as at the 4/255/255/255
   terminator. */
typedef struct {
  const uint8_t *b;
  size_t len, pos;
  int    pushback;
  bool   eof;
} SumReader;

static int srGetc(SumReader *r) {
  if (r->pushback >= 0) { int c = r->pushback; r->pushback = -1; return c; }
  if (r->pos >= r->len) { r->eof = true; return -1; }
  return r->b[r->pos++];
}

static bool srUngetc(SumReader *r, int c) {
  if (c < 0 || r->pushback >= 0) return false;
  r->pushback = c & 0xFF;
  r->eof = false;
  return true;
}

static bool srHeader(SumReader *r, uint8_t h[4]) {
  int i;
  for (i = 0; i < 4; i++) {
    int c = srGetc(r);
    if (c < 0) return false;
    h[i] = (uint8_t)c;
  }
  return true;
}

enum { SR_HIGH_LEN, SR_LOW_LEN, SR_LOW_DIFF, SR_HIGH_DIFF, SR_LOW_SAME, SR_HIGH_SAME };

static bool srRun(SumReader *r, uint8_t *terrain, int elems, uint8_t y, uint8_t endX,
                  uint8_t startX) {
  int     state = SR_HIGH_LEN, count = 0, c;
  uint8_t pos = startX, len = 0;
  int     item = srGetc(r);

  while (count < elems) {
    uint8_t hi = (uint8_t)((uint8_t)item >> 4), lo = (uint8_t)(item & 15);
    bool    needRead = false;
    while (!needRead) {
      int k;
      switch (state) {
      case SR_HIGH_LEN:
        len = hi;
        if (len < 8) { state = SR_LOW_DIFF; len++; } else { state = SR_LOW_SAME; }
        break;
      case SR_LOW_LEN:
        len = lo;
        if (len < 8) { state = SR_HIGH_DIFF; len++; } else { state = SR_HIGH_SAME; }
        needRead = true;
        break;
      case SR_LOW_DIFF:
        terrain[pos * 256 + y] = lo;
        pos++;
        len--;
        state = (len == 0) ? SR_HIGH_LEN : SR_HIGH_DIFF;
        needRead = true;
        break;
      case SR_HIGH_DIFF:
        terrain[pos * 256 + y] = hi;
        pos++;
        len--;
        state = (len == 0) ? SR_LOW_LEN : SR_LOW_DIFF;
        break;
      case SR_LOW_SAME:
        for (k = 0; k < len - 6 && pos + k < 256; k++) terrain[(pos + k) * 256 + y] = lo;
        pos = (uint8_t)(pos + k);
        state = SR_HIGH_LEN;
        needRead = true;
        break;
      default: /* SR_HIGH_SAME */
        for (k = 0; k < len - 6 && pos + k < 256; k++) terrain[(pos + k) * 256 + y] = hi;
        pos = (uint8_t)(pos + k);
        state = SR_LOW_LEN;
        break;
      }
    }
    count++;
    item = srGetc(r);
  }
  c = srUngetc(r, item);
  return count == elems && pos == endX && c;
}

static bool mapReadRunsAsGame(const uint8_t *b, size_t len, size_t pos, uint8_t *terrain) {
  SumReader r;
  uint8_t   h[4];
  bool      got;

  r.b = b;
  r.len = len;
  r.pos = pos;
  r.pushback = -1;
  r.eof = false;
  got = srHeader(&r, h);
  while (!r.eof) {
    if (!got) return false;
    if (h[0] == 4 && h[1] == 255 && h[2] == 255 && h[3] == 255) return true;
    if (h[0] < 4 || h[2] > h[3]) return false;
    if (!srRun(&r, terrain, h[0] - 4, h[1], h[3], h[2])) return false;
    got = srHeader(&r, h);
  }
  return true;
}

/* Read a BMAPBOLO file into m (m->terrain allocated by the caller). Every
   count, length and square is checked against the bytes there are. */
static bool mapParseBmap(const uint8_t *b, size_t len, SumMap *m) {
  size_t pos;
  int    i;

  if (len < 12 || memcmp(b, "BMAPBOLO", 8) != 0 || b[8] != 1) return false;
  if (b[9] > MAX_PILLS || b[10] > MAX_BASES || b[11] > MAX_STARTS) return false;
  m->numPills = b[9];
  m->numBases = b[10];
  m->numStarts = b[11];
  pos = 12;
  if (len - pos < (size_t)m->numPills * 5 + (size_t)m->numBases * 6 +
                  (size_t)m->numStarts * 3) {
    return false;
  }
  for (i = 0; i < m->numPills && i < MAX_PILLS; i++, pos += 5) {
    m->pills[i].x = b[pos]; m->pills[i].y = b[pos + 1]; m->pills[i].owner = b[pos + 2];
    m->pills[i].armour = b[pos + 3]; m->pills[i].speed = b[pos + 4];
  }
  for (i = 0; i < m->numBases && i < MAX_BASES; i++, pos += 6) {
    m->bases[i].x = b[pos]; m->bases[i].y = b[pos + 1]; m->bases[i].owner = b[pos + 2];
    m->bases[i].armour = b[pos + 3]; m->bases[i].shells = b[pos + 4];
    m->bases[i].mines = b[pos + 5];
  }
  for (i = 0; i < m->numStarts && i < MAX_STARTS; i++, pos += 3) {
    m->starts[i].x = b[pos]; m->starts[i].y = b[pos + 1]; m->starts[i].dir = b[pos + 2];
  }
  memset(m->terrain, DEEP_SEA, 65536);
  return mapReadRunsAsGame(b, len, pos, m->terrain);
}

/* A map file as the game holds it once loaded (bolo_map.c's mapRead, after
   mapReadRuns): the map moved to the middle by mapCenter, pillboxes, bases
   and starts in the mined border taken off as the RemoveBorder functions
   do, the ground under each base made road, and the ground under each
   pillbox made passable and unmined. A round's opening map is the result of
   these, so the map file must go through them to hash the same. This
   repeats the game's code, its quirks included: mapCenter widens only the
   left and top edges for pillboxes, bases and starts, and moves nothing
   unless both offsets are non-zero. */
static bool sumInBorder(int x, int y) {
  return x > MAP_MINE_EDGE_LEFT && x < MAP_MINE_EDGE_RIGHT &&
         y > MAP_MINE_EDGE_TOP && y < MAP_MINE_EDGE_BOTTOM;
}

static void mapAsLoaded(SumMap *m) {
  int left = 256, right = -1, top = 256, bottom = -1;
  int x, y, i, n, inside;

#define SUM_EDGE(px, py) do {                     \
    if ((px) < left) left = (px);                 \
    if ((py) < top) top = (py);                   \
  } while (0)
  for (i = 0; i < m->numPills; i++) SUM_EDGE(m->pills[i].x, m->pills[i].y);
  for (i = 0; i < m->numBases; i++) SUM_EDGE(m->bases[i].x, m->bases[i].y);
  for (i = 0; i < m->numStarts; i++) SUM_EDGE(m->starts[i].x, m->starts[i].y);
#undef SUM_EDGE
  for (x = 0; x < 256; x++) {
    for (y = 0; y < 256; y++) {
      if (m->terrain[x * 256 + y] == DEEP_SEA) continue;
      if (x < left) left = x;
      if (x > right) right = x;
      if (y < top) top = y;
      if (y > bottom) bottom = y;
    }
  }
  if (top <= bottom && left <= right) {
    int addX = (255 / 2) - ((left + right) / 2) - 1;
    int addY = (255 / 2) - ((top + bottom) / 2) - 1;
    if (addX != 0 && addY != 0) {
      uint8_t *moved = (uint8_t *)malloc(65536);
      if (moved != NULL) {
        memset(moved, DEEP_SEA, 65536);
        for (x = left; x <= right; x++) {
          for (y = top; y <= bottom; y++) {
            moved[(uint8_t)(x + addX) * 256 + (uint8_t)(y + addY)] = m->terrain[x * 256 + y];
          }
        }
        memcpy(m->terrain, moved, 65536);
        free(moved);
        for (i = 0; i < m->numPills; i++) {
          m->pills[i].x = (uint8_t)(m->pills[i].x + addX);
          m->pills[i].y = (uint8_t)(m->pills[i].y + addY);
        }
        for (i = 0; i < m->numBases; i++) {
          m->bases[i].x = (uint8_t)(m->bases[i].x + addX);
          m->bases[i].y = (uint8_t)(m->bases[i].y + addY);
        }
        for (i = 0; i < m->numStarts; i++) {
          m->starts[i].x = (uint8_t)(m->starts[i].x + addX);
          m->starts[i].y = (uint8_t)(m->starts[i].y + addY);
        }
      }
    }
  }

  /* The border: only when at least one is inside it. */
#define SUM_DROP_BORDER(arr, count) do {                                  \
    inside = 0;                                                           \
    for (i = 0; i < (count); i++) if (sumInBorder(arr[i].x, arr[i].y)) inside++; \
    if (inside > 0) {                                                     \
      n = 0;                                                              \
      for (i = 0; i < (count); i++) {                                     \
        if (sumInBorder(arr[i].x, arr[i].y)) arr[n++] = arr[i];           \
      }                                                                   \
      (count) = n;                                                        \
    }                                                                     \
  } while (0)
  SUM_DROP_BORDER(m->pills, m->numPills);
  SUM_DROP_BORDER(m->bases, m->numBases);
  SUM_DROP_BORDER(m->starts, m->numStarts);
#undef SUM_DROP_BORDER

  for (i = 0; i < m->numBases; i++) {
    m->terrain[m->bases[i].x * 256 + m->bases[i].y] = ROAD;
  }
  for (i = 0; i < m->numPills; i++) {
    uint8_t *t = &m->terrain[m->pills[i].x * 256 + m->pills[i].y];
    if (*t == RIVER || *t == DEEP_SEA || *t == BUILDING || *t == HALFBUILDING) {
      *t = ROAD;
    } else if (*t >= MINE_START && *t <= MINE_END) {
      *t = (uint8_t)(*t - MINE_SUBTRACT);
    }
  }
}

int lvSummaryMapFile(const uint8_t *bytes, size_t len, bool pretty,
                     char **json, size_t *jsonLen) {
  SumMap m;
  Js     j;
  int    box[4] = {0, 0, 0, 0};
  bool   hasBox;
  char   hash[65];

  if (json != NULL) *json = NULL;
  if (jsonLen != NULL) *jsonLen = 0;
  if (bytes == NULL || json == NULL) return LV_SUMMARY_ERR_OPEN;
  memset(&m, 0, sizeof(m));
  m.terrain = (uint8_t *)malloc(65536);
  if (m.terrain == NULL) return LV_SUMMARY_ERR_DECODE;
  if (!mapParseBmap(bytes, len, &m)) {
    free(m.terrain);
    return LV_SUMMARY_ERR_OPEN;
  }
  mapAsLoaded(&m);
  hasBox = mapBounds(&m, box);
  mapCanonHash(&m, hash);
  free(m.terrain);

  memset(&j, 0, sizeof(j));
  j.pretty = pretty;
  jsObj(&j, NULL, false);
  jsInt(&j, "format", LV_SUMMARY_FORMAT);
  jsNull(&j, "name");
  jsInt(&j, "pills", m.numPills);
  jsInt(&j, "bases", m.numBases);
  jsInt(&j, "starts", m.numStarts);
  if (hasBox) {
    jsArr(&j, "bounds", true);
    jsInt(&j, NULL, box[0]); jsInt(&j, NULL, box[1]);
    jsInt(&j, NULL, box[2]); jsInt(&j, NULL, box[3]);
    jsArrEnd(&j);
  } else {
    jsNull(&j, "bounds");
  }
  jsStr(&j, "canon_hash", hash);
  jsObjEnd(&j);
  bufPut(&j.buf, "\n", 1);
  if (j.buf.oom) {
    free(j.buf.p);
    return LV_SUMMARY_ERR_DECODE;
  }
  *json = j.buf.p;
  if (jsonLen != NULL) *jsonLen = j.buf.len;
  return LV_SUMMARY_OK;
}

/* --- What one recording holds ---------------------------------------- */

enum {
  EV_ROUND_START, EV_ROUND_END, EV_JOIN, EV_REJOIN, EV_LEAVE, EV_TEAM,
  EV_KILL, EV_BUILDER_LOST, EV_PILL_CAPTURE, EV_BASE_CAPTURE, EV_PILL_PICKUP,
  EV_PILL_PLACE, EV_PILL_DESTROYED, EV_VOTE, EV_PAUSE, EV_RESUME, EV_COUNT
};

static const char *const kEventNames[EV_COUNT] = {
  "round_start", "round_end", "join", "rejoin", "leave", "team", "kill",
  "builder_lost", "pill_capture", "base_capture", "pill_pickup", "pill_place",
  "pill_destroyed", "vote", "pause", "resume"
};

/* The kinds an over-long list keeps every one of. */
static bool eventKept(uint8_t type) {
  return type == EV_ROUND_START || type == EV_ROUND_END || type == EV_JOIN ||
         type == EV_REJOIN || type == EV_LEAVE || type == EV_TEAM ||
         type == EV_PILL_CAPTURE || type == EV_BASE_CAPTURE;
}

typedef struct {
  uint32_t ms;
  uint8_t  type;
  uint8_t  x, y;
  uint8_t  slot;     /* the victim's or the builder's seat, for the track */
  int16_t  a, b;     /* pids, -1 for nobody */
  int16_t  from;     /* a capture's previous owner */
  int16_t  i;        /* pillbox or base index; a team event's team */
  int8_t   cls;      /* capture: 0 neutral, 1 enemy, 2 ally */
  int8_t   cause;    /* kill: 0..4, -1 not known */
  int16_t  carried;  /* kill: -1 not known */
  uint8_t  kind;     /* vote: the vote's kind */
  uint8_t  passed;   /* vote */
} SumEvent;

typedef struct {
  int      slot;
  char     name[PLAYER_NAME_LEN];
  bool     bot;
  int      account;        /* 1, 0, or -1 for null: accountDone and the present stay */
  int      accountDone;    /* the same for the stays that have ended, or SUM_ACCOUNT_NO_STAY */
  uint32_t joinedMs;
  int64_t  leftMs;         /* -1 while present */
  uint32_t stayStartMs;    /* the step the present stay began */
  uint32_t presentMs;
  int      team;
  int      serverTeam;     /* the server's team for the seat (log_TeamSet), -1 not known */
  bool     present;
  /* The stays, [from, to) in playback ms, to UINT32_MAX while present: the
     first, and one more for each time the player came back. */
  uint32_t (*stays)[2];
  uint32_t nStays, capStays;
  /* From the recording. */
  uint32_t kills, deaths, buildersLost;
  uint32_t pillCaptures, pillSteals, baseCaptures, baseSteals;
  uint32_t pillsPlaced, pillPickups;
  uint64_t distance;       /* world units */
  uint32_t aliveMs, idleMs, idleRun;
  bool     idleOn;
  uint8_t  idleX, idleY;
  bool     onMap;
  uint32_t wx, wy;
  uint32_t pillsEnd, basesEnd;
  /* From the attribution track. */
  uint32_t tKills, tDeaths, dTank, dPill, dMine, dDrown, dOther, suicides;
  uint32_t builderKills, allyCaptures, pillsDestroyed;
  uint32_t treesFarmed, treesWasted, minesLaid, shellsFired, shellHits;
  uint32_t mostDropped;
  uint64_t dmgTanks, dmgPills, dmgBases, dmgTaken;
  /* tracks.json: SUM_SAMPLES_MAX pairs of bytes. */
  uint8_t *xy;
} SumPlayer;

typedef struct {
  uint32_t ms;
  int16_t  owner;
  uint8_t  state, x, y;
} SumChange;

typedef struct {
  bool       seen;          /* on the map at some step of the round */
  uint8_t    x0, y0;        /* where it first was */
  SumChange *ch;
  uint32_t   n, cap;
  bool       capped;
  /* The last entry written. */
  bool       lastActive;
  int16_t    lastOwner;
  uint8_t    lastState, lastX, lastY;
  /* The decoder's values at the last step. */
  bool       raw;
  bool       rawActive, rawInTank;
  uint8_t    rawOwner, rawArmour;
} SumItem;

typedef struct {
  uint32_t ms;
  uint16_t c[SUM_HELD_COLS];
} SumHeldRow;

typedef struct {
  SumHeldRow *rows;
  uint32_t    n, cap;
  bool        capped;
} SumHeld;

typedef struct {
  uint32_t ms;
  uint8_t  x, y, t;
} SumTerrain;

typedef struct {
  bool    have;
  uint8_t b[LV_GAME_SETTINGS_MAX];
  int     len;
} SumSettings;

/* Bits of LvGameSettings.flags (the blob's byte 9) the summary reads, as the
   viewer's game information panel reads them. */
#define SUM_SETTINGS_HIDDEN_MINES 0x01u
#define SUM_SETTINGS_TIME_LIMIT   0x02u
#define SUM_SETTINGS_RANKED       0x08u
#define SUM_SETTINGS_PASSWORD     0x10u

/* The settings record's fields, by the viewer's own decoder, so the blob's
   layout is known in one place. False with no record, or one too short to
   be a settings record. */
static bool settingsDecode(const SumSettings *s, LvGameSettings *out) {
  return s->have && lvGameSettingsDecode(s->b, s->len, out);
}

typedef struct {
  int        n;
  uint32_t   startMs, endMs;
  bool       open;
  char       mapName[64];
  SumMap     map;
  bool       hasBounds;
  int        bounds[4];
  char       canon[65];
  SumSettings settings;
  /* Clocks. */
  int64_t    firstJoin, lastLeave;
  uint32_t   playMs, emptyMs, pausedMs;
  bool       paused;
  uint32_t   pausedAt;        /* the step the open pause began */
  int        humans;          /* present now */
  /* Players. */
  SumPlayer *pl;
  int        np, cap;
  int        curPid[MAX_TANKS];
  uint32_t   ownedPills[MAX_TANKS], ownedBases[MAX_TANKS];
  uint32_t   teamsSeen;       /* bit per team number */
  /* Ownership. */
  SumItem    pill[MAX_PILLS], base[MAX_BASES];
  SumHeld    heldPills, heldBases;
  /* Events. */
  SumEvent  *ev;
  uint32_t   nev, evCap;
  bool       evOverflow;
  /* Map changes, from the first join. */
  SumTerrain *terr;
  uint32_t   nterr, terrCap;
  bool       terrCapped;
  uint8_t   *shadow;          /* the map as last compared, unframed logs */
  /* Samples. */
  bool       trkStarted;
  uint32_t   trkStart, cadence, samples;
  /* Result. */
  int        allTeam;         /* the team holding every base, 0 for none */
  uint32_t   allSince;
  bool       surrendered;
  int        surrenderTeam, surrenderWinner;
  uint32_t   surrenderMs;
  bool       haveScores;
  uint16_t   scoreMask;
  int32_t    scores[MAX_TANKS];
  int        voteStartPid[4];
  int        voteTeam[4];     /* the open vote's server team, 0 for none */
  uint32_t   mapScans;        /* whole-map comparisons made */
  /* Filled after playback. */
  const char *clock;
  bool       trkApplied;
  int        reasonCode;
  int        winner;
  int64_t    decidedMs;
} SumRound;

/* What the records say of the player in a seat, since they joined. */
typedef struct {
  bool    joinSignedIn;   /* the join record had the signed-in bit, and can be believed */
  bool    recorded;       /* a log_PlayerAccount was read */
  bool    signedIn;       /* one of them had the signed-in bit */
  uint8_t flags;          /* the last one's flags */
} SumSeatFlags;

/* No stay has ended yet: SumPlayer.accountDone, beside 1, 0 and -1. */
#define SUM_ACCOUNT_NO_STAY (-2)

/* The account flag bits a log_PlayerAccount and a join record carry. */
#define SUM_ACCOUNT_SIGNED_IN 0x01

/* One step's records, as the listener saw them before they were applied. */
typedef struct {
  uint32_t records;
  bool     killCode, lostCode, joinCode;
  int      nKill;
  struct { uint8_t victim, killer, x, y; } kill[SUM_STEP_LIST_MAX];
  int      nLost;
  struct { uint8_t slot, x, y; } lost[SUM_STEP_LIST_MAX];
  bool     joinSeen[MAX_TANKS];
  /* The stay that was in the seat when the step began ended in it, by a
     quit or by another join, and what its account was. */
  bool     stayEnded[MAX_TANKS];
  int      endedAccount[MAX_TANKS];
  int8_t   pillMigrate[MAX_PILLS], baseMigrate[MAX_BASES];
  int      nTerr;
  bool     terrOverflow;
  SumTerrain terr[256];
  bool     lobbyEnter, lobbyExit;
  int      nPause;
  struct { bool pause; uint8_t who; uint32_t lengthMs; } pause[8];
  int      nVote;
  /* team: a vote start's server team, 0 for the whole game. */
  struct { bool end; uint8_t kind, slot, team, result; } vote[8];
} SumStep;

static struct {
  LogViewerState  *lv;
  const LvSummaryOptions *opt;
  bool       framed;
  SumStep    st;
  SumSettings settings;       /* the last log_GameSettings played */
  char       mapName[64];     /* the last log_MapName played */
  bool       mapNameSeen;
  SumRound  *rounds[SUM_ROUNDS_MAX];
  int        numRounds;
  bool       roundsCapped;
  int        pidsUsed;
  bool       pidsCapped;
  bool       inLobby;
  bool       waitSnap;
  uint32_t   snapAtExit;
  uint32_t   snapsSeen;
  bool       haveTick;
  uint32_t   lastTick;
  uint32_t   prevMs;
  uint16_t   prevDeaths[MAX_TANKS], prevKills[MAX_TANKS];
  bool       prevLgmDead[MAX_TANKS];
  uint8_t    tankX[MAX_TANKS], tankY[MAX_TANKS];
  SumSeatFlags seat[MAX_TANKS];
  int32_t    scores[MAX_TANKS];
  uint16_t   scoreMask;
  bool       scoresSeen;
  bool       attrMember;                 /* the zip has attribution.trk */
  /* What the rounds hold together, against the file's budgets. */
  uint32_t   evHeld, changesHeld, heldRowsHeld, staysHeld;
} S;

/* --- The listener ------------------------------------------------------ */

/* The first n payload bytes of an unframed (version 0 or 1) record: the
   listener is called with the cursor just past the record's code and the
   key that decodes its payload in force. They are read and the cursor put
   back, so the decoder reads them again. Returns how many there were. */
static int peekUnframed(BYTE *buf, int n) {
  size_t at = lv_logGetCurrentPosition();
  int got = lv_blocksReadBytes(buf, n);
  lv_logSetPosition(at);
  return got > 0 ? got : 0;
}

/* Whether a join record's signed-in bit comes from WinBolo.net confirming
   that player. The server writes the join before the joiner's own flags are
   set, so there the bit is whatever the seat held: nothing, once a leaving
   player's flags are cleared with the seat, which every release from 2.0.0
   does. A bit that is set is then from a player announced again at the top
   of a lobby's recording, with the flags they have. Older builds could carry
   the player before's. */
static bool joinBitHolds(void) {
  return S.lv != NULL && S.lv->loadedLogVersion >= LOG_VERSION_V1 && S.lv->versionMajor >= 2;
}

/* The seat's player: signed in to WinBolo.net 1, known not to be 0, not
   known -1. Only a log_PlayerAccount can say "not": a join record is written
   before the check is done. */
static int seatAccount(int slot) {
  const SumSeatFlags *s = &S.seat[slot];
  if (s->recorded) {
    if (s->flags & LV_PLAYER_FLAG_BOT) return 0;
    return s->signedIn ? 1 : 0;
  }
  return s->joinSignedIn ? 1 : -1;
}

/* Two stays of one entry in the players list. Only signed in all the time
   counts as signed in, as the entry's figures are of both stays. */
static int accountJoin(int a, int b) {
  if (a == SUM_ACCOUNT_NO_STAY) return b;
  if (a == 0 || b == 0) return 0;
  return (a == 1 && b == 1) ? 1 : -1;
}

/* The entry's account, with the stay that account (from seatAccount) is of. A
   stay with nothing known is "not signed in" for a bot the recording names as
   one: a bot has no WinBolo.net account. */
static int playerAccount(const SumPlayer *p, int account) {
  return accountJoin(p->accountDone, (account < 0 && p->bot) ? 0 : account);
}

/* A quit or a join: the seat's stay is over and nothing is known of the
   next. A step can hold several; the first ends the stay the step began
   with. */
static void seatEnd(int slot) {
  if (!S.st.stayEnded[slot]) {
    S.st.stayEnded[slot] = true;
    S.st.endedAccount[slot] = seatAccount(slot);
  }
  memset(&S.seat[slot], 0, sizeof(S.seat[slot]));
}

static void seatJoin(int slot, uint8_t flags) {
  seatEnd(slot);
  S.st.joinSeen[slot] = true;
  S.seat[slot].joinSignedIn = (flags & SUM_ACCOUNT_SIGNED_IN) != 0 &&
                              (flags & LV_PLAYER_FLAG_BOT) == 0 && joinBitHolds();
}

static void sumOnRecord(void *ctx, BYTE code, const BYTE *b, int len, int frameLen) {
  SumStep *st = &S.st;
  BYTE peek[5];
  (void)ctx;
  (void)frameLen;

  /* An older log's records carry no length, so only the three whose fixed
     leading bytes are needed are read: a join's seat and flags, a quit's
     seat, and a map change. A version 0 join holds an address where the
     flags are; only its seat is kept. */
  if (b == NULL && S.lv != NULL && S.lv->loadedLogVersion < LOG_VERSION_V2) {
    if (code == log_PlayerJoined) {
      int got = peekUnframed(peek, 4);
      if (got >= 1 && peek[0] < MAX_TANKS) {
        seatJoin(peek[0],
                 (S.lv->loadedLogVersion >= LOG_VERSION_V1 && got >= 4) ? peek[3] : 0);
      }
      memset(peek, 0, sizeof(peek));
    } else if (code == log_PlayerQuit) {
      if (peekUnframed(peek, 1) >= 1 && peek[0] < MAX_TANKS) seatEnd(peek[0]);
    } else if (code == log_MapChange) {
      len = peekUnframed(peek, 3);
      b = len >= 3 ? peek : NULL;
    }
  }

  st->records++;
  switch (code) {
  case log_KillPlayer:
    st->killCode = true;
    if (b != NULL && len >= 2 && st->nKill < SUM_STEP_LIST_MAX) {
      BYTE mx = 0, my = 0, px = 0, py = 0, fr = 0;
      bool boat = FALSE;
      /* Where the tank was, before the record takes it off the map. */
      if (b[0] < MAX_TANKS) lv_playersGetTankDetails(b[0], &mx, &my, &px, &py, &fr, &boat);
      st->kill[st->nKill].victim = b[0];
      st->kill[st->nKill].killer = b[1];
      st->kill[st->nKill].x = mx;
      st->kill[st->nKill].y = my;
      st->nKill++;
    }
    break;
  case log_LostMan:
    st->lostCode = true;
    if (b != NULL && len >= 1 && b[0] < MAX_TANKS && st->nLost < SUM_STEP_LIST_MAX) {
      BYTE lx = 0, ly = 0;
      lv_playersGetLgmLastPlace(b[0], &lx, &ly);
      st->lost[st->nLost].slot = b[0];
      st->lost[st->nLost].x = lx;
      st->lost[st->nLost].y = ly;
      st->nLost++;
    }
    break;
  case log_PlayerJoined:
    st->joinCode = true;
    if (b != NULL && len >= 1 && b[0] < MAX_TANKS) {
      seatJoin(b[0], (len >= 4) ? b[3] : 0);
    }
    break;
  case log_PlayerQuit:
    if (b != NULL && len >= 1 && b[0] < MAX_TANKS) seatEnd(b[0]);
    break;
  case log_PlayerAccount:
    if (b != NULL && len >= 2 && b[0] < MAX_TANKS) {
      SumSeatFlags *s = &S.seat[b[0]];
      s->recorded = true;
      s->flags = b[1];
      if (b[1] & SUM_ACCOUNT_SIGNED_IN) s->signedIn = true;
    }
    break;
  case log_PillSetOwner:
    if (b != NULL && len >= 3 && b[0] < MAX_PILLS) st->pillMigrate[b[0]] = b[2] ? 1 : 0;
    break;
  case log_BaseSetOwner:
    if (b != NULL && len >= 3 && b[0] < MAX_BASES) st->baseMigrate[b[0]] = b[2] ? 1 : 0;
    break;
  case log_MapChange:
    if (b != NULL && len >= 3) {
      if (st->nTerr < (int)(sizeof(st->terr) / sizeof(st->terr[0]))) {
        st->terr[st->nTerr].x = b[0];
        st->terr[st->nTerr].y = b[1];
        st->terr[st->nTerr].t = b[2];
        st->nTerr++;
      } else {
        st->terrOverflow = true;
      }
    }
    break;
  case log_LobbyEnter:
    st->lobbyEnter = true;
    break;
  case log_LobbyExit:
    st->lobbyExit = true;
    break;
  case log_Pause:
  case log_Resume:
    if (b != NULL && st->nPause < 8) {
      PauseRecord rec;
      bool ok = (code == log_Pause) ? pauseRecordDecodePause(b, len, &rec)
                                    : pauseRecordDecodeResume(b, len, &rec);
      if (ok && rec.target == PAUSE_RECORD_TARGET_GAME) {
        st->pause[st->nPause].pause = (code == log_Pause);
        st->pause[st->nPause].who = rec.who;
        st->pause[st->nPause].lengthMs = (code == log_Resume) ? rec.lengthMs : 0;
        st->nPause++;
      }
    }
    break;
  case log_GameVoteStart:
    if (b != NULL && len >= 2 && st->nVote < 8) {
      st->vote[st->nVote].end = false;
      st->vote[st->nVote].kind = b[0];
      st->vote[st->nVote].slot = b[1];
      st->vote[st->nVote].team = len >= 3 ? b[2] : 0;
      st->vote[st->nVote].result = 0;
      st->nVote++;
    }
    break;
  case log_GameVoteEnd:
    if (b != NULL && len >= 2 && st->nVote < 8) {
      st->vote[st->nVote].end = true;
      st->vote[st->nVote].kind = b[0];
      st->vote[st->nVote].slot = NEUTRAL;
      st->vote[st->nVote].team = 0;
      st->vote[st->nVote].result = b[1];
      st->nVote++;
    }
    break;
  case log_MapName:
    if (b != NULL && len >= 1) {
      int n = b[0];
      if (n > len - 1) n = len - 1;
      if (n > (int)sizeof(S.mapName) - 1) n = (int)sizeof(S.mapName) - 1;
      memcpy(S.mapName, b + 1, (size_t)n);
      S.mapName[n] = '\0';
      S.mapNameSeen = true;
    }
    break;
  case log_GameSettings:
    /* A Pascal blob: its length, then the bytes. */
    if (b != NULL && len >= 1) {
      int n = b[0];
      if (n > len - 1) n = len - 1;
      if (n > LV_GAME_SETTINGS_MAX) n = LV_GAME_SETTINGS_MAX;
      memcpy(S.settings.b, b + 1, (size_t)n);
      S.settings.len = n;
      S.settings.have = true;
    }
    break;
  case log_ScnScore:
    /* [kind][target][score i32 BE]...; only a team's score decides. */
    if (b != NULL && len >= 6 && b[0] == 1 && b[1] >= 1 && b[1] < MAX_TANKS) {
      S.scores[b[1]] = (int32_t)(((uint32_t)b[2] << 24) | ((uint32_t)b[3] << 16) |
                                 ((uint32_t)b[4] << 8) | (uint32_t)b[5]);
      S.scoreMask |= (uint16_t)(1u << b[1]);
      S.scoresSeen = true;
    }
    break;
  default:
    break;
  }
}

static void stepReset(void) {
  memset(&S.st, 0, sizeof(S.st));
  memset(S.st.pillMigrate, -1, sizeof(S.st.pillMigrate));
  memset(S.st.baseMigrate, -1, sizeof(S.st.baseMigrate));
}

/* --- Round bookkeeping --------------------------------------------------- */

static void evAdd(SumRound *r, const SumEvent *e) {
  if (S.evHeld >= SUM_EVENTS_HELD_MAX) {
    r->evOverflow = true;
    return;
  }
  if (r->nev == r->evCap) {
    uint32_t cap = r->evCap ? r->evCap * 2 : 256;
    SumEvent *grown = (SumEvent *)realloc(r->ev, (size_t)cap * sizeof(SumEvent));
    if (grown == NULL) {
      r->evOverflow = true;
      return;
    }
    r->ev = grown;
    r->evCap = cap;
  }
  r->ev[r->nev++] = *e;
  S.evHeld++;
}

static SumEvent evNew(uint32_t ms, uint8_t type) {
  SumEvent e;
  memset(&e, 0, sizeof(e));
  e.ms = ms;
  e.type = type;
  e.a = e.b = e.from = -1;
  e.cause = -1;
  e.carried = -1;
  return e;
}

static void changeAdd(SumItem *it, uint32_t ms, int16_t owner, uint8_t state,
                      uint8_t x, uint8_t y) {
  if (it->n >= SUM_CHANGES_MAX || S.changesHeld >= SUM_CHANGES_HELD_MAX) {
    it->capped = true;
    return;
  }
  if (it->n == it->cap) {
    uint32_t cap = it->cap ? it->cap * 2 : 8;
    SumChange *grown = (SumChange *)realloc(it->ch, (size_t)cap * sizeof(SumChange));
    if (grown == NULL) {
      it->capped = true;
      return;
    }
    it->ch = grown;
    it->cap = cap;
  }
  it->ch[it->n].ms = ms;
  it->ch[it->n].owner = owner;
  it->ch[it->n].state = state;
  it->ch[it->n].x = x;
  it->ch[it->n].y = y;
  it->n++;
  S.changesHeld++;
}

static void heldAdd(SumHeld *h, uint32_t ms, const uint16_t c[SUM_HELD_COLS], bool force) {
  if (h->n > 0 && memcmp(h->rows[h->n - 1].c, c, sizeof(h->rows[0].c)) == 0 && !force) {
    return;
  }
  if (h->n > 0 && h->rows[h->n - 1].ms == ms) {
    memcpy(h->rows[h->n - 1].c, c, sizeof(h->rows[0].c));
    return;
  }
  if (h->n >= SUM_HELD_ROWS_MAX || S.heldRowsHeld >= SUM_HELD_ROWS_FILE_MAX) {
    h->capped = true;
    return;
  }
  if (h->n == h->cap) {
    uint32_t cap = h->cap ? h->cap * 2 : 64;
    SumHeldRow *grown = (SumHeldRow *)realloc(h->rows, (size_t)cap * sizeof(SumHeldRow));
    if (grown == NULL) {
      h->capped = true;
      return;
    }
    h->rows = grown;
    h->cap = cap;
  }
  h->rows[h->n].ms = ms;
  memcpy(h->rows[h->n].c, c, sizeof(h->rows[0].c));
  h->n++;
  S.heldRowsHeld++;
}

static void terrAdd(SumRound *r, uint32_t ms, uint8_t x, uint8_t y, uint8_t t) {
  if (!r->trkStarted || !S.opt->wantTracks || r->terrCapped) return;
  if (r->nterr >= SUM_TERRAIN_MAX) {
    r->terrCapped = true;
    return;
  }
  if (r->nterr == r->terrCap) {
    uint32_t cap = r->terrCap ? r->terrCap * 2 : 256;
    SumTerrain *grown = (SumTerrain *)realloc(r->terr, (size_t)cap * sizeof(SumTerrain));
    if (grown == NULL) {
      r->terrCapped = true;
      return;
    }
    r->terr = grown;
    r->terrCap = cap;
  }
  r->terr[r->nterr].ms = ms;
  r->terr[r->nterr].x = x;
  r->terr[r->nterr].y = y;
  r->terr[r->nterr].t = t;
  r->nterr++;
}

/* The team number of the player in a seat now: one more than the colour of
   its alliance group, which allies share. */
static int teamOf(BYTE slot) {
  BYTE c = lv_playersGetTeamId(slot);
  if (c < 16) return c + 1;
  return (slot & 15) + 1;
}

static int teamOfOwner(SumRound *r, uint8_t owner) {
  if (owner >= MAX_TANKS || r->curPid[owner] < 0) return -1;
  return r->pl[r->curPid[owner]].team;
}

static void idleClose(SumPlayer *p) {
  if (p->idleOn && p->idleRun >= SUM_IDLE_MIN_MS) p->idleMs += p->idleRun;
  p->idleRun = 0;
  p->idleOn = false;
}

/* Start a stay for p at ms. Past the file's budget of stays the stay before
   is carried on instead. */
static void stayBegin(SumPlayer *p, uint32_t ms) {
  if (p->nStays > 0 && S.staysHeld >= SUM_STAYS_MAX) {
    p->stays[p->nStays - 1][1] = UINT32_MAX;
    return;
  }
  if (p->nStays == p->capStays) {
    uint32_t cap = p->capStays ? p->capStays * 2 : 4;
    uint32_t (*g)[2] = (uint32_t (*)[2])realloc(p->stays, (size_t)cap * sizeof(p->stays[0]));
    if (g == NULL) {
      if (p->nStays > 0) p->stays[p->nStays - 1][1] = UINT32_MAX;
      return;
    }
    p->stays = g;
    p->capStays = cap;
  }
  p->stays[p->nStays][0] = ms;
  p->stays[p->nStays][1] = UINT32_MAX;
  p->nStays++;
  S.staysHeld++;
}

static int newStay(SumRound *r, int slot, const char *name, uint32_t ms) {
  SumPlayer *p;
  int i;

  /* The same name back in the same seat is the same player again. */
  for (i = r->np - 1; i >= 0; i--) {
    if (r->pl[i].slot == slot && !r->pl[i].present && strcmp(r->pl[i].name, name) == 0) {
      SumEvent e = evNew(ms, EV_REJOIN);
      p = &r->pl[i];
      p->present = true;
      p->leftMs = -1;
      p->stayStartMs = ms;
      p->onMap = false;
      stayBegin(p, ms);
      e.a = (int16_t)i;
      evAdd(r, &e);
      return i;
    }
  }
  if (S.pidsUsed >= SUM_PIDS_MAX) {
    S.pidsCapped = true;
    return -1;
  }
  if (r->np == r->cap) {
    int cap = r->cap ? r->cap * 2 : 16;
    SumPlayer *grown = (SumPlayer *)realloc(r->pl, (size_t)cap * sizeof(SumPlayer));
    if (grown == NULL) return -1;
    r->pl = grown;
    r->cap = cap;
  }
  p = &r->pl[r->np];
  memset(p, 0, sizeof(*p));
  if (S.opt->wantTracks) {
    p->xy = (uint8_t *)calloc(SUM_SAMPLES_MAX, 2);
    if (p->xy == NULL) return -1;
  }
  p->slot = slot;
  snprintf(p->name, sizeof(p->name), "%s", name);
  p->joinedMs = ms;
  p->stayStartMs = ms;
  p->leftMs = -1;
  p->present = true;
  p->account = -1;
  p->accountDone = SUM_ACCOUNT_NO_STAY;
  p->serverTeam = -1;
  stayBegin(p, ms);
  /* fullStep sets account, and bot again when the recording has the
     player's log_PlayerAccount. */
  p->bot = lv_playersIsBot((BYTE)slot) ? true : false;
  p->team = teamOf((BYTE)slot);
  S.pidsUsed++;
  {
    SumEvent e = evNew(ms, EV_JOIN);
    e.a = (int16_t)r->np;
    evAdd(r, &e);
  }
  return r->np++;
}

static void leaveStay(SumRound *r, int slot, uint32_t ms) {
  int pid = r->curPid[slot];
  SumPlayer *p;
  SumEvent e;
  if (pid < 0) return;
  p = &r->pl[pid];
  p->present = false;
  p->leftMs = ms;
  p->onMap = false;
  p->pillsEnd = r->ownedPills[slot];
  p->basesEnd = r->ownedBases[slot];
  idleClose(p);
  if (p->nStays > 0) p->stays[p->nStays - 1][1] = ms;
  r->curPid[slot] = -1;
  e = evNew(ms, EV_LEAVE);
  e.a = (int16_t)pid;
  evAdd(r, &e);
}

/* Add one step's time to the clocks of everyone present: the players in
   the seats, not every entry the round has had. */
static void accrue(SumRound *r, uint32_t ms) {
  int slot;
  int humans = 0;
  for (slot = 0; slot < MAX_TANKS; slot++) {
    SumPlayer *p;
    if (r->curPid[slot] < 0) continue;
    p = &r->pl[r->curPid[slot]];
    if (!p->present || p->stayStartMs >= ms) continue;
    p->presentMs += SUM_STEP_MS;
    if (!p->bot) humans++;
    if (p->onMap) {
      p->aliveMs += SUM_STEP_MS;
      if (p->idleOn) p->idleRun += SUM_STEP_MS;
    }
  }
  if (humans == 0) r->emptyMs += SUM_STEP_MS;
  else if (!r->paused) r->playMs += SUM_STEP_MS;
}

/* Halve the samples: keep every other one and double the spacing. */
static void samplesCompact(SumRound *r) {
  uint32_t keep = (r->samples + 1) / 2;
  int i;
  uint32_t k;
  for (i = 0; i < r->np; i++) {
    uint8_t *xy = r->pl[i].xy;
    if (xy == NULL) continue;
    for (k = 0; k < keep; k++) {
      xy[k * 2] = xy[k * 4];
      xy[k * 2 + 1] = xy[k * 4 + 1];
    }
    memset(xy + keep * 2, 0, (size_t)(SUM_SAMPLES_MAX - keep) * 2);
  }
  r->samples = keep;
  r->cadence *= 2;
}

static void sampleStep(SumRound *r, uint32_t ms) {
  uint32_t d, idx;
  bool anyone = false;
  int slot;

  if (!S.opt->wantTracks || !r->trkStarted || ms < r->trkStart) return;
  d = ms - r->trkStart;
  if (d % r->cadence != 0) return;
  for (slot = 0; slot < MAX_TANKS && !anyone; slot++) {
    anyone = r->curPid[slot] >= 0 && r->pl[r->curPid[slot]].present;
  }
  /* A sample with nobody in it is all zeros, which the buffers already
     hold; it is counted when a later one is written or at the round's end. */
  if (!anyone) return;
  idx = d / r->cadence;
  while (idx >= SUM_SAMPLES_MAX) {
    samplesCompact(r);
    if (d % r->cadence != 0) return;
    idx = d / r->cadence;
  }
  for (slot = 0; slot < MAX_TANKS; slot++) {
    SumPlayer *p;
    if (r->curPid[slot] < 0) continue;
    p = &r->pl[r->curPid[slot]];
    if (p->present && p->onMap && p->xy != NULL) {
      p->xy[idx * 2] = (uint8_t)(p->wx >> 8);
      p->xy[idx * 2 + 1] = (uint8_t)(p->wy >> 8);
    }
  }
  r->samples = idx + 1;
}

/* What the decoder holds for pillbox i (0-based) now. */
static void pillNow(int i, bool *active, pillbox *p) {
  LogViewerState *lv = S.lv;
  memset(p, 0, sizeof(*p));
  p->owner = NEUTRAL;
  *active = (i < lv_pillsGetNumPills(&lv->pb)) && lv_pillsIsActive(&lv->pb, (BYTE)(i + 1));
  if (i < lv_pillsGetNumPills(&lv->pb)) lv_pillsGetPill(&lv->pb, p, (BYTE)(i + 1));
}

static void baseNow(int i, bool *active, base *b) {
  LogViewerState *lv = S.lv;
  memset(b, 0, sizeof(*b));
  b->owner = NEUTRAL;
  *active = (i < lv_basesGetNumBases(&lv->bs)) && lv_basesIsActive(&lv->bs, (BYTE)(i + 1));
  if (i < lv_basesGetNumBases(&lv->bs)) lv_basesGetBase(&lv->bs, b, (BYTE)(i + 1));
}

static int16_t ownerPid(SumRound *r, uint8_t owner) {
  if (owner >= MAX_TANKS) return -1;
  return (int16_t)r->curPid[owner];
}

/* 0 neutral, 1 enemy, 2 ally: what taking an item from prev was. */
static int8_t captureClass(SumRound *r, uint8_t prev, uint8_t now) {
  int tp, tn;
  if (prev >= MAX_TANKS) return 0;
  tp = teamOfOwner(r, prev);
  tn = teamOfOwner(r, now);
  return (tp >= 0 && tp == tn) ? 2 : 1;
}

static uint32_t isqrt64(uint64_t v) {
  uint64_t x = 0, bit = (uint64_t)1 << 62;
  while (bit > v) bit >>= 2;
  while (bit != 0) {
    if (v >= x + bit) {
      v -= x + bit;
      x = (x >> 1) + bit;
    } else {
      x >>= 1;
    }
    bit >>= 2;
  }
  return (uint32_t)x;
}

/* The summary team of the players on server team serverTeam (1-based, as
   log_TeamSet, log_ScnScore and a vote give it), when they share one: those
   present now, else any the round had. -1 when there are none or they are
   on more than one. */
static int teamOfServerTeam(const SumRound *r, int serverTeam) {
  int pass, i, found = -1;
  if (serverTeam <= 0) return -1;
  for (pass = 0; pass < 2; pass++) {
    for (i = 0; i < r->np; i++) {
      const SumPlayer *p = &r->pl[i];
      if (p->serverTeam != serverTeam || (pass == 0 && !p->present)) continue;
      if (found < 0) found = p->team;
      else if (found != p->team) return -1;
    }
    if (found >= 0) return found;
  }
  return -1;
}

/* The world as it is after the step at ms, read into round r. opening is the
   round's first step: no events but the joins and no time added. */
static void fullStep(SumRound *r, uint32_t ms, bool opening) {
  LogViewerState *lv = S.lv;
  SumStep *st = &S.st;
  bool leaving[MAX_TANKS];
  uint16_t pc[SUM_HELD_COLS], bc[SUM_HELD_COLS];
  int i, slot;

  memset(leaving, 0, sizeof(leaving));

  /* Seats: joins now, leaves once the step's events are in. */
  for (slot = 0; slot < MAX_TANKS; slot++) {
    int pid = r->curPid[slot];
    if (pid >= 0 && (st->stayEnded[slot] || !lv_playersIsInUse((BYTE)slot))) {
      SumPlayer *p = &r->pl[pid];
      p->accountDone = playerAccount(p, st->stayEnded[slot] ? st->endedAccount[slot]
                                                            : seatAccount(slot));
      p->account = p->accountDone;
    }
    if (lv_playersIsInUse((BYTE)slot)) {
      char name[PLAYER_NAME_LEN];
      name[0] = '\0';
      lv_playersGetPlayerName((BYTE)slot, name, sizeof(name));
      if (pid >= 0 && st->joinSeen[slot] && strcmp(name, r->pl[pid].name) != 0) {
        /* Someone else sat down in the seat. */
        leaveStay(r, slot, ms);
        pid = -1;
      }
      if (pid < 0) {
        pid = newStay(r, slot, name, ms);
        r->curPid[slot] = pid;
        if (pid >= 0) {
          if (r->firstJoin < 0) {
            r->firstJoin = ms;
            r->trkStarted = true;
            r->trkStart = ms;
          }
        }
      } else if (strcmp(name, r->pl[pid].name) != 0) {
        snprintf(r->pl[pid].name, sizeof(r->pl[pid].name), "%s", name);
      }
      if (pid >= 0) {
        SumPlayer *p = &r->pl[pid];
        int t = teamOf((BYTE)slot);
        BYTE serverTeam = 0;
        if (S.seat[slot].recorded) p->bot = (S.seat[slot].flags & LV_PLAYER_FLAG_BOT) != 0;
        p->account = playerAccount(p, seatAccount(slot));
        if (lv_screenGetSlotTeam((BYTE)slot, &serverTeam)) p->serverTeam = serverTeam;
        if (t != p->team) {
          SumEvent e = evNew(ms, EV_TEAM);
          e.a = (int16_t)pid;
          e.i = (int16_t)t;
          if (p->stayStartMs != ms) evAdd(r, &e);
          p->team = t;
        }
        if (t >= 0 && t < SUM_TEAMS) r->teamsSeen |= 1u << t;
      }
    } else if (pid >= 0) {
      leaving[slot] = true;
    }
  }

  /* Tanks. */
  for (slot = 0; slot < MAX_TANKS; slot++) {
    BYTE mx = 0, my = 0, px = 0, py = 0, fr = 0;
    bool boat = FALSE;
    int pid = r->curPid[slot];
    SumPlayer *p;
    bool on;
    uint32_t wx, wy;
    lv_playersGetTankDetails((BYTE)slot, &mx, &my, &px, &py, &fr, &boat);
    if (pid < 0 || leaving[slot]) continue;
    p = &r->pl[pid];
    on = (mx != 0 || my != 0);
    wx = (uint32_t)mx * 256u + (uint32_t)px * 16u;
    wy = (uint32_t)my * 256u + (uint32_t)py * 16u;
    if (on && p->onMap && !opening) {
      int64_t dx = (int64_t)wx - (int64_t)p->wx;
      int64_t dy = (int64_t)wy - (int64_t)p->wy;
      uint32_t d = isqrt64((uint64_t)(dx * dx + dy * dy));
      if (d <= SUM_JUMP_MAX) p->distance += d;
    }
    if (on) {
      if (!(p->idleOn && p->idleX == mx && p->idleY == my)) {
        idleClose(p);
        p->idleOn = true;
        p->idleX = mx;
        p->idleY = my;
      }
    } else {
      idleClose(p);
    }
    p->onMap = on;
    p->wx = wx;
    p->wy = wy;
  }

  if (!opening) {
    /* Deaths. */
    if (S.framed) {
      for (i = 0; i < st->nKill; i++) {
        uint8_t v = st->kill[i].victim, k = st->kill[i].killer;
        SumEvent e;
        if (v >= MAX_TANKS || r->curPid[v] < 0) continue;
        e = evNew(ms, EV_KILL);
        e.b = (int16_t)r->curPid[v];
        e.a = (k < MAX_TANKS && k != v) ? (int16_t)r->curPid[k] : -1;
        e.x = st->kill[i].x;
        e.y = st->kill[i].y;
        e.slot = v;
        evAdd(r, &e);
        r->pl[e.b].deaths++;
        if (e.a >= 0) r->pl[e.a].kills++;
      }
    } else if (st->killCode) {
      int killer = -1, killers = 0;
      for (slot = 0; slot < MAX_TANKS; slot++) {
        if ((uint16_t)(lv->kills[slot] - S.prevKills[slot]) != 0) {
          killer = slot;
          killers++;
        }
      }
      for (slot = 0; slot < MAX_TANKS; slot++) {
        uint16_t n = (uint16_t)(lv->deaths[slot] - S.prevDeaths[slot]);
        while (n-- > 0 && r->curPid[slot] >= 0) {
          SumEvent e = evNew(ms, EV_KILL);
          e.b = (int16_t)r->curPid[slot];
          e.a = (killers == 1 && killer != slot) ? (int16_t)r->curPid[killer] : -1;
          e.x = S.tankX[slot];
          e.y = S.tankY[slot];
          e.slot = (uint8_t)slot;
          evAdd(r, &e);
          r->pl[e.b].deaths++;
          if (e.a >= 0) r->pl[e.a].kills++;
        }
      }
    }
    /* Builders. */
    if (S.framed) {
      for (i = 0; i < st->nLost; i++) {
        uint8_t s = st->lost[i].slot;
        SumEvent e;
        if (r->curPid[s] < 0) continue;
        e = evNew(ms, EV_BUILDER_LOST);
        e.a = (int16_t)r->curPid[s];
        e.x = st->lost[i].x;
        e.y = st->lost[i].y;
        e.slot = s;
        evAdd(r, &e);
        r->pl[e.a].buildersLost++;
      }
    } else if (st->lostCode) {
      for (slot = 0; slot < MAX_TANKS; slot++) {
        bool out = FALSE, dead = FALSE;
        lv_playersGetLgmStatus((BYTE)slot, &out, &dead);
        if (dead && !S.prevLgmDead[slot] && r->curPid[slot] >= 0) {
          BYTE lx = 0, ly = 0;
          SumEvent e = evNew(ms, EV_BUILDER_LOST);
          lv_playersGetLgmLastPlace((BYTE)slot, &lx, &ly);
          e.a = (int16_t)r->curPid[slot];
          e.x = lx;
          e.y = ly;
          e.slot = (uint8_t)slot;
          evAdd(r, &e);
          r->pl[e.a].buildersLost++;
        }
      }
    }
    /* Pauses of the whole game. */
    for (i = 0; i < st->nPause; i++) {
      SumEvent e = evNew(ms, st->pause[i].pause ? EV_PAUSE : EV_RESUME);
      if (st->pause[i].pause == r->paused) continue;
      r->paused = st->pause[i].pause;
      /* A paused server writes no entries, so the pause takes no playback
         time: its length is the one log_Resume carries, the wall time it
         lasted, to the nearest 20 ms. Playback time spent paused counts
         when that is longer. */
      if (r->paused) {
        r->pausedAt = ms;
      } else {
        uint32_t wall = (uint32_t)(((uint64_t)st->pause[i].lengthMs + SUM_STEP_MS / 2) /
                                   SUM_STEP_MS * SUM_STEP_MS);
        uint32_t span = ms - r->pausedAt;
        r->pausedMs += wall > span ? wall : span;
      }
      e.a = st->pause[i].who < MAX_TANKS ? (int16_t)r->curPid[st->pause[i].who] : -1;
      evAdd(r, &e);
    }
    /* Votes. */
    for (i = 0; i < st->nVote; i++) {
      uint8_t kind = st->vote[i].kind;
      int k = (kind == GAME_VOTE_KIND_SURRENDER) ? 2 : 1;
      if (!st->vote[i].end) {
        r->voteStartPid[k] = st->vote[i].slot < MAX_TANKS ? r->curPid[st->vote[i].slot] : -1;
        r->voteTeam[k] = st->vote[i].team;
      } else {
        SumEvent e = evNew(ms, EV_VOTE);
        e.kind = (uint8_t)k;
        e.a = (int16_t)r->voteStartPid[k];
        e.passed = st->vote[i].result ? 1 : 0;
        evAdd(r, &e);
        if (k == 2 && e.passed && !r->surrendered) {
          int teams[MAX_TANKS], nt = 0, j, q;
          r->surrendered = true;
          r->surrenderMs = ms;
          /* The team that gave up is the vote's own (the server's team
             number), which a vote the server or a script started has too;
             without one, the team of whoever started it. */
          r->surrenderTeam = teamOfServerTeam(r, r->voteTeam[k]);
          if (r->surrenderTeam < 0 && e.a >= 0) r->surrenderTeam = r->pl[e.a].team;
          r->surrenderWinner = -1;
          for (j = 0; j < r->np; j++) {
            bool dup = false;
            if (!r->pl[j].present) continue;
            for (q = 0; q < nt; q++) dup = dup || teams[q] == r->pl[j].team;
            if (!dup && nt < MAX_TANKS) teams[nt++] = r->pl[j].team;
          }
          if (nt == 2 && r->surrenderTeam >= 0) {
            if (teams[0] == r->surrenderTeam) r->surrenderWinner = teams[1];
            else if (teams[1] == r->surrenderTeam) r->surrenderWinner = teams[0];
          }
        }
        r->voteStartPid[k] = -1;
        r->voteTeam[k] = 0;
      }
    }
  }

  /* Pillboxes. */
  memset(pc, 0, sizeof(pc));
  memset(bc, 0, sizeof(bc));
  for (i = 0; i < MAX_PILLS; i++) {
    SumItem *it = &r->pill[i];
    pillbox p;
    bool active;
    uint8_t state;
    int16_t op;
    pillNow(i, &active, &p);
    state = p.inTank ? SUM_PILL_CARRIED : (p.armour == 0 ? SUM_PILL_DEAD : SUM_PILL_ON_MAP);
    op = ownerPid(r, p.owner);
    if (active && !it->seen) {
      it->seen = true;
      it->x0 = p.x;
      it->y0 = p.y;
    }
    if (it->seen) {
      bool differs = (active != it->lastActive) || it->n == 0 ||
                     (active && (op != it->lastOwner || state != it->lastState ||
                                 p.x != it->lastX || p.y != it->lastY));
      if (differs) {
        if (active) changeAdd(it, ms, op, state, p.x, p.y);
        else changeAdd(it, ms, -1, SUM_PILL_DEAD, p.x, p.y);
        it->lastActive = active;
        it->lastOwner = active ? op : -1;
        it->lastState = active ? state : SUM_PILL_DEAD;
        it->lastX = p.x;
        it->lastY = p.y;
      }
    }
    if (!opening && active && it->raw && it->rawActive) {
      if (p.owner != it->rawOwner && p.owner < MAX_TANKS && st->pillMigrate[i] != 1 && op >= 0) {
        SumEvent e = evNew(ms, EV_PILL_CAPTURE);
        e.a = op;
        e.i = (int16_t)i;
        e.x = p.x;
        e.y = p.y;
        e.from = ownerPid(r, it->rawOwner);
        e.cls = captureClass(r, it->rawOwner, p.owner);
        evAdd(r, &e);
        if (e.cls == 0) r->pl[op].pillCaptures++;
        else if (e.cls == 1) r->pl[op].pillSteals++;
      }
      if (!it->rawInTank && p.inTank && op >= 0) {
        SumEvent e = evNew(ms, EV_PILL_PICKUP);
        e.a = op;
        e.i = (int16_t)i;
        e.x = p.x;
        e.y = p.y;
        evAdd(r, &e);
        r->pl[op].pillPickups++;
      }
      if (it->rawInTank && !p.inTank && op >= 0) {
        SumEvent e = evNew(ms, EV_PILL_PLACE);
        e.a = op;
        e.i = (int16_t)i;
        e.x = p.x;
        e.y = p.y;
        evAdd(r, &e);
        r->pl[op].pillsPlaced++;
      }
      if (!it->rawInTank && !p.inTank && it->rawArmour > 0 && p.armour == 0) {
        SumEvent e = evNew(ms, EV_PILL_DESTROYED);
        e.i = (int16_t)i;
        e.x = p.x;
        e.y = p.y;
        evAdd(r, &e);
      }
    }
    it->raw = true;
    it->rawActive = active;
    it->rawInTank = p.inTank ? true : false;
    it->rawOwner = p.owner;
    it->rawArmour = p.armour;
    if (active && !p.inTank && p.armour > 0) {
      int t = teamOfOwner(r, p.owner);
      pc[(t >= 0 && t < SUM_TEAMS) ? t : SUM_NEUTRAL_COL]++;
    }
  }

  /* Bases. Two or more going to one owner in a step, with no record saying
     they migrated, is the game-over handover or an alliance's merge, not a
     capture. */
  {
    base bnow[MAX_BASES];
    bool act[MAX_BASES];
    int  gained[MAX_TANKS];
    int  activeBases = 0, holder = 0;
    bool oneTeam = true;
    memset(gained, 0, sizeof(gained));
    for (i = 0; i < MAX_BASES; i++) {
      SumItem *it = &r->base[i];
      baseNow(i, &act[i], &bnow[i]);
      if (!opening && act[i] && it->raw && it->rawActive && bnow[i].owner != it->rawOwner &&
          bnow[i].owner < MAX_TANKS && st->baseMigrate[i] != 1) {
        gained[bnow[i].owner]++;
      }
    }
    for (i = 0; i < MAX_BASES; i++) {
      SumItem *it = &r->base[i];
      base *b = &bnow[i];
      int16_t op = ownerPid(r, b->owner);
      if (act[i] && !it->seen) {
        it->seen = true;
        it->x0 = b->x;
        it->y0 = b->y;
      }
      if (it->seen) {
        bool differs = (act[i] != it->lastActive) || it->n == 0 ||
                       (act[i] && op != it->lastOwner);
        if (differs) {
          changeAdd(it, ms, act[i] ? op : -1, 0, b->x, b->y);
          it->lastActive = act[i];
          it->lastOwner = act[i] ? op : -1;
        }
      }
      if (!opening && act[i] && it->raw && it->rawActive && b->owner != it->rawOwner &&
          b->owner < MAX_TANKS && st->baseMigrate[i] != 1 && gained[b->owner] == 1 && op >= 0) {
        SumEvent e = evNew(ms, EV_BASE_CAPTURE);
        e.a = op;
        e.i = (int16_t)i;
        e.x = b->x;
        e.y = b->y;
        e.from = ownerPid(r, it->rawOwner);
        e.cls = captureClass(r, it->rawOwner, b->owner);
        evAdd(r, &e);
        if (e.cls == 0) r->pl[op].baseCaptures++;
        else if (e.cls == 1) r->pl[op].baseSteals++;
      }
      it->raw = true;
      it->rawActive = act[i];
      it->rawOwner = b->owner;
      if (act[i]) {
        int t = teamOfOwner(r, b->owner);
        bc[(t >= 0 && t < SUM_TEAMS) ? t : SUM_NEUTRAL_COL]++;
        activeBases++;
        if (t < 0) oneTeam = false;
        else if (holder == 0) holder = t;
        else if (holder != t) oneTeam = false;
      }
    }
    if (activeBases > 0 && oneTeam && holder != 0) {
      if (r->allTeam != holder) {
        r->allTeam = holder;
        r->allSince = ms;
      }
    } else {
      r->allTeam = 0;
    }
  }
  heldAdd(&r->heldPills, ms, pc, opening);
  heldAdd(&r->heldBases, ms, bc, opening);

  /* Leaves, with what each held at the step before. */
  for (slot = 0; slot < MAX_TANKS; slot++) {
    if (leaving[slot]) leaveStay(r, slot, ms);
  }
  memset(r->ownedPills, 0, sizeof(r->ownedPills));
  memset(r->ownedBases, 0, sizeof(r->ownedBases));
  for (i = 0; i < MAX_PILLS; i++) {
    SumItem *it = &r->pill[i];
    if (it->raw && it->rawActive && !it->rawInTank && it->rawArmour > 0 &&
        it->rawOwner < MAX_TANKS) {
      r->ownedPills[it->rawOwner]++;
    }
  }
  for (i = 0; i < MAX_BASES; i++) {
    SumItem *it = &r->base[i];
    if (it->raw && it->rawActive && it->rawOwner < MAX_TANKS) r->ownedBases[it->rawOwner]++;
  }

  /* Map changes, from the first join: the step's records, every version's
     read by the listener. A step with more than the listener keeps is found
     by comparing the whole map with the copy last compared, a limited number
     of times a round. */
  if (S.opt->wantTracks && r->trkStarted) {
    if (!st->terrOverflow) {
      for (i = 0; i < st->nTerr; i++) terrAdd(r, ms, st->terr[i].x, st->terr[i].y, st->terr[i].t);
      for (i = 0; i < st->nTerr; i++) {
        if (r->shadow != NULL) r->shadow[st->terr[i].x * 256 + st->terr[i].y] = st->terr[i].t;
      }
    } else if (r->mapScans >= SUM_MAP_SCANS_MAX) {
      r->terrCapped = true;
    } else if (r->shadow != NULL) {
      int x, y;
      r->mapScans++;
      for (x = 0; x < 256; x++) {
        const BYTE *col = lv->mp->mapItem[x];
        uint8_t *sh = r->shadow + x * 256;
        if (memcmp(col, sh, 256) == 0) continue;
        for (y = 0; y < 256; y++) {
          if (col[y] != sh[y]) {
            if (!opening) terrAdd(r, ms, (uint8_t)x, (uint8_t)y, col[y]);
            sh[y] = col[y];
          }
        }
      }
    }
  }

  /* What the next step compares with. */
  for (slot = 0; slot < MAX_TANKS; slot++) {
    BYTE mx = 0, my = 0, px = 0, py = 0, fr = 0;
    bool boat = FALSE, out = FALSE, dead = FALSE;
    lv_playersGetTankDetails((BYTE)slot, &mx, &my, &px, &py, &fr, &boat);
    if (mx != 0 || my != 0) {
      S.tankX[slot] = mx;
      S.tankY[slot] = my;
    }
    lv_playersGetLgmStatus((BYTE)slot, &out, &dead);
    S.prevLgmDead[slot] = dead ? true : false;
    S.prevKills[slot] = lv->kills[slot];
    S.prevDeaths[slot] = lv->deaths[slot];
  }

  if (!opening) accrue(r, ms);
  sampleStep(r, ms);
}

/* The world at a round's first step: its map, then everything else. */
static SumRound *roundOpen(uint32_t ms) {
  LogViewerState *lv = S.lv;
  SumRound *r;
  int i, x;

  if (S.numRounds >= SUM_ROUNDS_MAX) {
    S.roundsCapped = true;
    return NULL;
  }
  r = (SumRound *)calloc(1, sizeof(SumRound));
  if (r == NULL) return NULL;
  r->map.terrain = (uint8_t *)malloc(65536);
  if (r->map.terrain == NULL) {
    free(r);
    return NULL;
  }
  if (S.opt->wantTracks) {
    r->shadow = (uint8_t *)malloc(65536);
  }
  r->n = S.numRounds + 1;
  r->open = true;
  r->startMs = ms;
  r->endMs = ms;
  r->firstJoin = -1;
  r->lastLeave = -1;
  r->cadence = SUM_SAMPLE_MS;
  for (i = 0; i < MAX_TANKS; i++) r->curPid[i] = -1;
  for (i = 0; i < 4; i++) r->voteStartPid[i] = -1;
  snprintf(r->mapName, sizeof(r->mapName), "%s", S.mapNameSeen ? S.mapName : lv->mapName);
  r->settings = S.settings;
  if (!r->settings.have) {
    /* None played yet: the last the file holds, which the load found. */
    r->settings.len = lv_screenGetGameSettings(r->settings.b, LV_GAME_SETTINGS_MAX);
    r->settings.have = r->settings.len > 0;
  }
  memset(S.scores, 0, sizeof(S.scores));
  S.scoreMask = 0;
  S.scoresSeen = false;

  for (x = 0; x < 256; x++) {
    memcpy(r->map.terrain + x * 256, lv->mp->mapItem[x], 256);
  }
  if (r->shadow != NULL) memcpy(r->shadow, r->map.terrain, 65536);
  for (i = 0; i < MAX_PILLS; i++) {
    pillbox p;
    bool active;
    pillNow(i, &active, &p);
    if (!active) continue;
    r->map.pills[r->map.numPills].x = p.x;
    r->map.pills[r->map.numPills].y = p.y;
    r->map.pills[r->map.numPills].owner = p.owner;
    r->map.pills[r->map.numPills].armour = p.armour;
    r->map.pills[r->map.numPills].speed = p.speed;
    r->map.numPills++;
  }
  for (i = 0; i < MAX_BASES; i++) {
    base b;
    bool active;
    baseNow(i, &active, &b);
    if (!active) continue;
    r->map.bases[r->map.numBases].x = b.x;
    r->map.bases[r->map.numBases].y = b.y;
    r->map.bases[r->map.numBases].owner = b.owner;
    r->map.bases[r->map.numBases].armour = b.armour;
    r->map.bases[r->map.numBases].shells = b.shells;
    r->map.bases[r->map.numBases].mines = b.mines;
    r->map.numBases++;
  }
  {
    BYTE ns = lv_startsGetNumStarts(&lv->ss);
    BYTE k;
    for (k = 1; k <= ns && k <= MAX_STARTS; k++) {
      start s;
      memset(&s, 0, sizeof(s));
      if (!lv_startsIsActive(&lv->ss, k)) continue;
      lv_startsGetStartStruct(&lv->ss, &s, k);
      r->map.starts[r->map.numStarts].x = s.x;
      r->map.starts[r->map.numStarts].y = s.y;
      r->map.starts[r->map.numStarts].dir = s.dir;
      r->map.numStarts++;
    }
  }
  r->hasBounds = mapBounds(&r->map, r->bounds);
  mapCanonHash(&r->map, r->canon);

  S.rounds[S.numRounds++] = r;
  {
    SumEvent e = evNew(ms, EV_ROUND_START);
    evAdd(r, &e);
  }
  fullStep(r, ms, true);
  return r;
}

static void roundClose(SumRound *r, uint32_t endMs) {
  uint16_t c[SUM_HELD_COLS];
  int i;
  SumEvent e;

  if (endMs < r->startMs) endMs = r->startMs;
  r->endMs = endMs;
  if (r->paused) {
    r->pausedMs += endMs - r->pausedAt;
    r->paused = false;
  }
  for (i = 0; i < r->np; i++) {
    SumPlayer *p = &r->pl[i];
    if (p->present) {
      p->pillsEnd = r->ownedPills[p->slot];
      p->basesEnd = r->ownedBases[p->slot];
      idleClose(p);
    }
    if (r->firstJoin >= 0) {
      int64_t last = p->present ? (int64_t)endMs : p->leftMs;
      if (last > r->lastLeave) r->lastLeave = last;
    }
  }
  if (r->heldPills.n > 0) {
    memcpy(c, r->heldPills.rows[r->heldPills.n - 1].c, sizeof(c));
    heldAdd(&r->heldPills, endMs, c, true);
  }
  if (r->heldBases.n > 0) {
    memcpy(c, r->heldBases.rows[r->heldBases.n - 1].c, sizeof(c));
    heldAdd(&r->heldBases, endMs, c, true);
  }
  if (S.scoresSeen) {
    r->haveScores = true;
    r->scoreMask = S.scoreMask;
    memcpy(r->scores, S.scores, sizeof(r->scores));
  }
  e = evNew(endMs, EV_ROUND_END);
  evAdd(r, &e);
  /* The samples run to the last moment anyone was in the round. */
  if (S.opt->wantTracks && r->trkStarted && r->lastLeave >= (int64_t)r->trkStart) {
    uint32_t n = (uint32_t)(r->lastLeave - r->trkStart) / r->cadence + 1;
    while (n > SUM_SAMPLES_MAX) {
      samplesCompact(r);
      n = (uint32_t)(r->lastLeave - r->trkStart) / r->cadence + 1;
    }
    r->samples = n;
  }
  r->open = false;
}

/* --- One step of playback ------------------------------------------------- */

static SumRound *s_cur = NULL;

static void sumAfterStep(uint32_t ms) {
  SumStep *st = &S.st;
  uint32_t snaps = lv_screenSnapshotsRead();
  bool full = st->records > 0 || snaps != S.snapsSeen;
  bool reset = false;

  if (full) {
    if (S.framed && lv_screenHasServerTick()) {
      uint32_t t = lv_screenServerTickAt(ms);
      if (S.haveTick && t < S.lastTick) reset = true;
      S.haveTick = true;
      S.lastTick = t;
    }
    if (st->lobbyEnter) S.inLobby = true;
    if (st->lobbyExit) {
      S.inLobby = false;
      S.waitSnap = true;
      S.snapAtExit = snaps;
    }
  }
  if (s_cur != NULL && (st->lobbyEnter || reset)) {
    roundClose(s_cur, S.prevMs);
    s_cur = NULL;
  }
  if (s_cur == NULL) {
    if (!S.inLobby && ms >= lv_screenGameStartMs() &&
        (!S.waitSnap || snaps > S.snapAtExit) && !S.roundsCapped) {
      S.waitSnap = false;
      s_cur = roundOpen(ms);
    } else if (full) {
      int slot;
      /* Outside a round the tallies still move: keep up with them. */
      for (slot = 0; slot < MAX_TANKS; slot++) {
        bool out = FALSE, dead = FALSE;
        S.prevKills[slot] = S.lv->kills[slot];
        S.prevDeaths[slot] = S.lv->deaths[slot];
        lv_playersGetLgmStatus((BYTE)slot, &out, &dead);
        S.prevLgmDead[slot] = dead ? true : false;
      }
    }
  } else if (full) {
    int slot;
    fullStep(s_cur, ms, false);
    /* A seat a round's snapshot shows empty with no quit recorded: nothing
       is known of the next player there. Not outside a round: a lobby's
       snapshots show every seat empty whoever is in it, and the server
       writes one just before the round starts. */
    for (slot = 0; slot < MAX_TANKS; slot++) {
      if (!lv_playersIsInUse((BYTE)slot)) memset(&S.seat[slot], 0, sizeof(S.seat[slot]));
    }
  } else {
    accrue(s_cur, ms);
    sampleStep(s_cur, ms);
  }
  S.snapsSeen = snaps;
  S.prevMs = ms;
}

/* --- After playback: the track, the result ---------------------------- */

/* The step at which the server's clock reached tick, within the round. */
static uint32_t tickToMsServer(const SumRound *r, uint32_t tick) {
  uint32_t lo = 0, hi = (r->endMs - r->startMs) / SUM_STEP_MS;
  if (lv_screenServerTickAt(r->startMs) >= tick) return r->startMs;
  if (lv_screenServerTickAt(r->endMs) < tick) return r->endMs;
  while (lo < hi) {
    uint32_t mid = lo + (hi - lo) / 2;
    if (lv_screenServerTickAt(r->startMs + mid * SUM_STEP_MS) >= tick) hi = mid;
    else lo = mid + 1;
  }
  return r->startMs + lo * SUM_STEP_MS;
}

typedef struct {
  int      mode;      /* 0 server tick, 1 calibrated, 2 approximate */
  uint32_t tE, tL, msE, msL;
} SumClock;

/* The nearest step to ms, held to the times a uint32_t can give. */
static uint32_t roundTo20(int64_t ms) {
  const int64_t last = (int64_t)(UINT32_MAX / SUM_STEP_MS) * SUM_STEP_MS;
  if (ms <= 0) return 0;
  if (ms >= last) return (uint32_t)last;
  ms = (ms + SUM_STEP_MS / 2) / SUM_STEP_MS * SUM_STEP_MS;
  return (uint32_t)(ms > last ? last : ms);
}

/* A track tick on the playback clock. The ticks come off the file, so the
   fitted line is worked out in unsigned 64 bits: the tick's distance from
   the first capture (under 2^32) times the span of the fit (under 2^32)
   cannot overflow it. */
static uint32_t tickToMs(const SumRound *r, const SumClock *c, uint32_t tick) {
  int64_t ms;
  if (c->mode == 0) return tickToMsServer(r, tick);
  if (c->mode == 1) {
    uint64_t dTick = (uint64_t)c->tL - (uint64_t)c->tE;
    uint64_t span = c->msL >= c->msE ? (uint64_t)c->msL - (uint64_t)c->msE : 0;
    bool before = tick < c->tE;
    uint64_t from = before ? (uint64_t)c->tE - tick : (uint64_t)tick - c->tE;
    uint64_t off;
    if (c->tL <= c->tE) return roundTo20(c->msE);
    off = from * span / dTick;
    if (off > ((uint64_t)1 << 40)) off = (uint64_t)1 << 40;
    ms = before ? (int64_t)c->msE - (int64_t)off : (int64_t)c->msE + (int64_t)off;
  } else {
    ms = (int64_t)lv_screenGameStartMs() + (int64_t)tick * 10;
  }
  return roundTo20(ms);
}

/* The calibration lv_stats.c makes: the first and last base captures of the
   track, paired with the times the log's base owners changed. */
static bool clockCalibrate(const NotableEvent *tl, int n, SumClock *c) {
  int first = -1, last = -1, i, ordE = 0, ordL = 0;
  uint32_t msE = 0, msL = 0;
  for (i = 0; i < n; i++) {
    if (tl[i].type == NOTABLE_BASE_CAPTURE) {
      if (first < 0) first = i;
      last = i;
    }
  }
  if (first < 0 || last <= first) return false;
  for (i = 0; i <= last; i++) {
    if (tl[i].type != NOTABLE_BASE_CAPTURE) continue;
    if (i <= first && tl[i].mapX == tl[first].mapX && tl[i].mapY == tl[first].mapY &&
        tl[i].actorA == tl[first].actorA) {
      ordE++;
    }
    if (tl[i].mapX == tl[last].mapX && tl[i].mapY == tl[last].mapY &&
        tl[i].actorA == tl[last].actorA) {
      ordL++;
    }
  }
  if (!lv_walkFindBaseOwnerTimes(tl[first].mapX, tl[first].mapY, tl[first].actorA, ordE,
                                 tl[last].mapX, tl[last].mapY, tl[last].actorA, ordL,
                                 &msE, &msL)) {
    return false;
  }
  if (tl[last].tick <= tl[first].tick || msL <= msE) return false;
  c->tE = tl[first].tick;
  c->tL = tl[last].tick;
  c->msE = msE;
  c->msL = msL;
  return true;
}

/* The pid in a seat at a moment, for many lookups: per seat, every stay
   in it [from, to) with its pid, in order of from. A player who left and
   came back has a stay for each time. pids counts the entries that sat in
   the seat. */
typedef struct {
  uint32_t from, to;
  int      pid;
} SumSeatStay;

typedef struct {
  int          n[MAX_TANKS];
  int          pids[MAX_TANKS];
  SumSeatStay *list[MAX_TANKS];
} SumSeats;

static int cmpSeatStay(const void *a, const void *b) {
  const SumSeatStay *p = (const SumSeatStay *)a, *q = (const SumSeatStay *)b;
  if (p->from != q->from) return p->from < q->from ? -1 : 1;
  return p->pid - q->pid;
}

static void seatsBuild(const SumRound *r, SumSeats *s) {
  int i, slot;
  memset(s, 0, sizeof(*s));
  for (i = 0; i < r->np; i++) {
    s->n[r->pl[i].slot] += r->pl[i].nStays > 0 ? (int)r->pl[i].nStays : 1;
    s->pids[r->pl[i].slot]++;
  }
  for (slot = 0; slot < MAX_TANKS; slot++) {
    s->list[slot] =
        s->n[slot] > 0 ? (SumSeatStay *)malloc((size_t)s->n[slot] * sizeof(SumSeatStay)) : NULL;
    s->n[slot] = 0;
  }
  for (i = 0; i < r->np; i++) {
    const SumPlayer *p = &r->pl[i];
    SumSeatStay *l = s->list[p->slot];
    uint32_t k;
    if (l == NULL) continue;
    if (p->nStays == 0) {
      l[s->n[p->slot]].from = p->joinedMs;
      l[s->n[p->slot]].to = UINT32_MAX;
      l[s->n[p->slot]++].pid = i;
    }
    for (k = 0; k < p->nStays; k++) {
      l[s->n[p->slot]].from = p->stays[k][0];
      l[s->n[p->slot]].to = p->stays[k][1];
      l[s->n[p->slot]++].pid = i;
    }
  }
  for (slot = 0; slot < MAX_TANKS; slot++) {
    if (s->n[slot] > 1) qsort(s->list[slot], (size_t)s->n[slot], sizeof(SumSeatStay), cmpSeatStay);
  }
}

static void seatsFree(SumSeats *s) {
  int i;
  for (i = 0; i < MAX_TANKS; i++) free(s->list[i]);
}

/* The stay holding ms; between two stays the one that ended, before the
   first the first. */
static int seatPid(const SumRound *r, const SumSeats *s, int slot, uint32_t ms) {
  int lo, hi;
  (void)r;
  if (slot < 0 || slot >= MAX_TANKS || s->n[slot] == 0) return -1;
  lo = 0;
  hi = s->n[slot];
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (s->list[slot][mid].from <= ms) lo = mid + 1;
    else hi = mid;
  }
  return lo > 0 ? s->list[slot][lo - 1].pid : s->list[slot][0].pid;
}

static int causeOf(uint8_t deathCause, uint8_t killer, uint8_t killed) {
  if (deathCause == LAST_DEATH_BY_SHELL) {
    if (killer < MAX_TANKS && killer != killed) return 0;   /* tank */
    if (killer == NEUTRAL) return 1;                        /* pillbox */
    return 4;
  }
  if (deathCause == LAST_DEATH_BY_MINES) return 2;
  if (deathCause == LAST_DEATH_BY_DEEPSEA) return 3;
  return 4;
}

static const char *const kCauseNames[5] = { "tank", "pillbox", "mine", "drown", "other" };

static const char *const kAwardIds[AWARD_COUNT + 1] = {
  "", "most_kills", "most_deaths", "best_kd", "most_base_captures",
  "most_pill_captures", "nemesis", "demolition", "sharpshooter", "warmonger",
  "survivor", "engineer", "sapper", "fish_food", "lgm_hunter", "cannon_fodder",
  "lumberjack", "wasteful", "biggest_fumble"
};

static const char *const kHighlightIds[] = {
  "", "award", "cluster_wipe", "objective_steal", "multi_lgm", "fumble",
  "rare_death", "pickup_spree", "multi_capture", "action_density", "revenge",
  "breakthrough", "turning_point"
};
#define SUM_HL_IDS ((int)(sizeof(kHighlightIds) / sizeof(kHighlightIds[0])))

typedef struct {
  AwardResult     awards[AWARD_COUNT];
  int             awardCount;
  HighlightWindow hl[HIGHLIGHTS_MAX];
  int             hlCount;
  /* Victims each pid killed: pairs (killer pid, victim pid), sorted. */
  int           (*pairs)[2];
  size_t          npairs;
} SumTrackOut;

static int cmpPair(const void *a, const void *b) {
  const int *p = (const int *)a, *q = (const int *)b;
  if (p[0] != q[0]) return p[0] - q[0];
  return p[1] - q[1];
}

/* Kill records keyed by victim seat, in track order, for the events. */
typedef struct {
  uint32_t ms;
  uint8_t  killer, cause, carried;
} SumTrkKill;

typedef struct {
  uint32_t ms;
  uint8_t  killer;
} SumTrkLgm;

typedef struct {
  uint32_t ms;
  uint8_t  attacker, x, y;
} SumTrkPillKill;

/* The track's destroyed-pillbox records grouped by the square they name,
   each square's in track order, with how far that square's have been read.
   An event looks only at its own square's records and never goes back over
   one, so giving every pill_destroyed event its record costs the number of
   events plus the number of records. Both come off the file (a million
   events, several million records in a track at its size cap); looking
   through every record for every event would let one upload hold the tool
   for hours. */
#define SUM_SQUARES 65536u

typedef struct {
  SumTrkPillKill *rec;    /* by square, track order within a square */
  uint32_t       *next;   /* per square: its first record not yet passed */
  uint32_t       *end;    /* per square: one past its last record */
  uint64_t        passed; /* records passed or taken so far, for the tests */
} SumPillKills;

static void pillKillsFree(SumPillKills *ix) {
  free(ix->rec);
  free(ix->next);
  free(ix->end);
  memset(ix, 0, sizeof(*ix));
}

static bool pillKillsBuild(SumPillKills *ix, const SumTrkPillKill *pk, size_t npk) {
  uint32_t *fill;
  uint32_t  k, at = 0;
  size_t    q;

  memset(ix, 0, sizeof(*ix));
  if (npk > UINT32_MAX) return false;
  ix->rec = (SumTrkPillKill *)malloc((npk > 0 ? npk : 1) * sizeof(SumTrkPillKill));
  ix->next = (uint32_t *)calloc(SUM_SQUARES, sizeof(uint32_t));
  ix->end = (uint32_t *)calloc(SUM_SQUARES, sizeof(uint32_t));
  fill = (uint32_t *)calloc(SUM_SQUARES, sizeof(uint32_t));
  if (ix->rec == NULL || ix->next == NULL || ix->end == NULL || fill == NULL) {
    free(fill);
    pillKillsFree(ix);
    return false;
  }
  for (q = 0; q < npk; q++) ix->end[(uint32_t)pk[q].x * 256u + pk[q].y]++;
  for (k = 0; k < SUM_SQUARES; k++) {
    uint32_t n = ix->end[k];
    ix->next[k] = at;
    fill[k] = at;
    at += n;
    ix->end[k] = at;
  }
  for (q = 0; q < npk; q++) ix->rec[fill[(uint32_t)pk[q].x * 256u + pk[q].y]++] = pk[q];
  free(fill);
  return true;
}

/* The record for a pillbox destroyed on (x, y) at ms: the first of that
   square's not yet used, within SUM_MATCH_MS of ms. Records older than that
   are passed for good; the events come in time order, so no later event
   could use them. True with the attacker's seat when there is one. A record
   is used once. */
static bool pillKillsTake(SumPillKills *ix, uint8_t x, uint8_t y, uint32_t ms,
                          uint8_t *attacker) {
  uint32_t k = (uint32_t)x * 256u + y;
  if (ix->rec == NULL) return false;
  while (ix->next[k] < ix->end[k] &&
         (int64_t)ix->rec[ix->next[k]].ms < (int64_t)ms - SUM_MATCH_MS) {
    ix->next[k]++;
    ix->passed++;
  }
  if (ix->next[k] < ix->end[k] &&
      (int64_t)ix->rec[ix->next[k]].ms <= (int64_t)ms + SUM_MATCH_MS) {
    *attacker = ix->rec[ix->next[k]].attacker;
    ix->next[k]++;
    ix->passed++;
    return true;
  }
  return false;
}

static void trackApply(SumRound *r, SumTrackOut *out, const char **clockName,
                       bool *approx) {
  const AttrTrackHeader *h = lvAttributionGetHeader();
  const uint8_t *rec;
  size_t len, off;
  uint32_t count;
  PlayerRoundStats *stats;
  NotableEvent *tl;
  int tlCount = 0;
  bool isBot[MAX_TANKS];
  uint8_t team[MAX_TANKS];
  TerritoryShift *shifts;
  int shiftCount = 0;
  TeamChange *changes;
  int changeCount;
  SumClock clk;
  SumSeats seats;
  SumTrkKill *kills[MAX_TANKS];
  int nk[MAX_TANKS], ck[MAX_TANKS], uk[MAX_TANKS];
  SumTrkLgm *lgms[MAX_TANKS];
  int nl[MAX_TANKS], cl[MAX_TANKS], ul[MAX_TANKS];
  SumTrkPillKill *pk = NULL;
  SumPillKills pillKills;
  size_t npk = 0, cpk = 0;
  size_t cpairs = 0;
  int i;
  uint32_t e;

  memset(out, 0, sizeof(*out));
  memset(&clk, 0, sizeof(clk));
  rec = lvAttributionGetRecords(&len, &count);
  (void)count;
  stats = (PlayerRoundStats *)calloc(MAX_TANKS, sizeof(PlayerRoundStats));
  tl = (NotableEvent *)calloc(NOTABLE_EVENTS_MAX, sizeof(NotableEvent));
  shifts = (TerritoryShift *)calloc(TERRITORY_SHIFTS_MAX, sizeof(TerritoryShift));
  changes = (TeamChange *)calloc(TEAM_CHANGES_MAX, sizeof(TeamChange));
  if (h == NULL || stats == NULL || tl == NULL || shifts == NULL || changes == NULL) {
    free(stats); free(tl); free(shifts); free(changes);
    return;
  }

  off = 0;
  while (rec != NULL && off < len) {
    size_t sz = roundStatsRecordSize(rec[off]);
    if (sz == 0 || off + sz > len) break;
    roundStatsApplyRecord(stats, tl, &tlCount, NOTABLE_EVENTS_MAX, rec + off);
    off += sz;
  }
  for (i = 0; i < MAX_TANKS; i++) {
    isBot[i] = (i < h->slotCount) ? (h->slots[i].isBot != 0) : false;
    team[i] = (i < h->slotCount) ? h->slots[i].team : 0;
  }
  computeTerritoryShifts(rec, len, h->slots, h->slotCount, shifts, &shiftCount,
                         TERRITORY_SHIFTS_MAX);
  computeAwards(stats, MAX_TANKS, true, isBot, out->awards, &out->awardCount);
  changeCount = roundStatsCollectTeamChanges(rec, len, changes, TEAM_CHANGES_MAX);
  computeHighlights(tl, tlCount, stats, team, changes, changeCount, out->awards,
                    out->awardCount, shifts, shiftCount, out->hl, &out->hlCount,
                    ROUND_STATS_HIGHLIGHTS_WIRE_MAX);

  if (lv_screenHasServerTick()) {
    clk.mode = 0;
    *clockName = "server_tick";
  } else if (clockCalibrate(tl, tlCount, &clk)) {
    clk.mode = 1;
    *clockName = "calibrated";
  } else {
    clk.mode = 2;
    *clockName = "approx";
    *approx = true;
  }
  for (i = 0; i < out->hlCount; i++) {
    HighlightWindow *hw = &out->hl[i];
    uint32_t s = tickToMs(r, &clk, hw->startTick);
    uint32_t f = tickToMs(r, &clk, hw->startTick + hw->durationTicks);
    hw->startMs = s;
    hw->durationMs = f > s ? f - s : 0;
  }

  /* Each record to the player in its seat at its time. */
  seatsBuild(r, &seats);
  for (i = 0; i < MAX_TANKS; i++) {
    kills[i] = NULL; nk[i] = ck[i] = uk[i] = 0;
    lgms[i] = NULL; nl[i] = cl[i] = ul[i] = 0;
  }
  for (i = 0; i < r->np; i++) r->pl[i].mostDropped = 0;
  off = 0;
  while (rec != NULL && off < len) {
    uint8_t tag = rec[off];
    size_t sz = roundStatsRecordSize(tag);
    if (sz == 0 || off + sz > len) break;
    switch (tag) {
    case ATTR_REC_DAMAGE: {
      AttrDamageRecord d;
      uint32_t ms;
      int ap, vp;
      memcpy(&d, rec + off, sizeof(d));
      ms = tickToMs(r, &clk, d.tick);
      ap = seatPid(r, &seats, d.attacker, ms);
      if (ap >= 0 && d.attacker < MAX_TANKS) {
        SumPlayer *p = &r->pl[ap];
        if (d.target == ATTR_TGT_TANK) p->dmgTanks += d.amount;
        else if (d.target == ATTR_TGT_PILL) p->dmgPills += d.amount;
        else if (d.target == ATTR_TGT_BASE) p->dmgBases += d.amount;
        if (d.source == ATTR_SRC_SHELL) p->shellHits++;
        if (d.target == ATTR_TGT_PILL && d.destroyed) p->pillsDestroyed++;
      }
      if (d.target == ATTR_TGT_TANK) {
        vp = seatPid(r, &seats, d.targetIndex, ms);
        if (vp >= 0) r->pl[vp].dmgTaken += d.amount;
      }
      if (d.target == ATTR_TGT_PILL && d.destroyed) {
        if (npk == cpk) {
          size_t cap = cpk ? cpk * 2 : 32;
          SumTrkPillKill *g = (SumTrkPillKill *)realloc(pk, cap * sizeof(*pk));
          if (g == NULL) break;
          pk = g;
          cpk = cap;
        }
        pk[npk].ms = ms;
        pk[npk].attacker = d.attacker;
        pk[npk].x = d.mapX;
        pk[npk].y = d.mapY;
        npk++;
      }
      break;
    }
    case ATTR_REC_ACTION: {
      AttrActionRecord a;
      int pp;
      memcpy(&a, rec + off, sizeof(a));
      pp = seatPid(r, &seats, a.player, tickToMs(r, &clk, a.tick));
      if (pp >= 0) {
        if (a.action == ATTR_ACT_FARM) r->pl[pp].treesFarmed++;
        else if (a.action == ATTR_ACT_MINE) r->pl[pp].minesLaid++;
        else if (a.action == ATTR_ACT_SHELL) r->pl[pp].shellsFired++;
      }
      break;
    }
    case ATTR_REC_KILL: {
      AttrKillRecord k;
      uint32_t ms;
      int vp, kp, cause;
      memcpy(&k, rec + off, sizeof(k));
      ms = tickToMs(r, &clk, k.tick);
      vp = seatPid(r, &seats, k.killed, ms);
      cause = causeOf(k.deathCause, k.killer, k.killed);
      if (vp >= 0) {
        SumPlayer *v = &r->pl[vp];
        v->tDeaths++;
        if (cause == 0) v->dTank++;
        else if (cause == 1) v->dPill++;
        else if (cause == 2) v->dMine++;
        else if (cause == 3) v->dDrown++;
        else v->dOther++;
        if (k.deathCause == LAST_DEATH_BY_SHELL && k.killer == k.killed) v->suicides++;
        v->treesWasted += k.treesWasted;
        if (k.carriedPills > v->mostDropped) v->mostDropped = k.carriedPills;
      }
      if (k.deathCause == LAST_DEATH_BY_SHELL && k.killer < MAX_TANKS && k.killer != k.killed) {
        kp = seatPid(r, &seats, k.killer, ms);
        if (kp >= 0) {
          r->pl[kp].tKills++;
          if (vp >= 0) {
            if (out->npairs == cpairs) {
              size_t cap = cpairs ? cpairs * 2 : 64;
              int (*g)[2] = (int (*)[2])realloc(out->pairs, cap * sizeof(out->pairs[0]));
              if (g == NULL) break;
              out->pairs = g;
              cpairs = cap;
            }
            out->pairs[out->npairs][0] = kp;
            out->pairs[out->npairs][1] = vp;
            out->npairs++;
          }
        }
      }
      if (k.killed < MAX_TANKS) {
        int s = k.killed;
        if (nk[s] == ck[s]) {
          int cap = ck[s] ? ck[s] * 2 : 16;
          SumTrkKill *g = (SumTrkKill *)realloc(kills[s], (size_t)cap * sizeof(SumTrkKill));
          if (g == NULL) break;
          kills[s] = g;
          ck[s] = cap;
        }
        kills[s][nk[s]].ms = ms;
        kills[s][nk[s]].killer = k.killer;
        kills[s][nk[s]].cause = (uint8_t)cause;
        kills[s][nk[s]].carried = k.carriedPills;
        nk[s]++;
      }
      break;
    }
    case ATTR_REC_CAPTURE: {
      AttrCaptureRecord c;
      int pp;
      memcpy(&c, rec + off, sizeof(c));
      if (c.captureClass == ATTR_CAP_ALLY) {
        pp = seatPid(r, &seats, c.newOwner, tickToMs(r, &clk, c.tick));
        if (pp >= 0) r->pl[pp].allyCaptures++;
      }
      break;
    }
    case ATTR_REC_LGM: {
      AttrLgmRecord l;
      uint32_t ms;
      memcpy(&l, rec + off, sizeof(l));
      ms = tickToMs(r, &clk, l.tick);
      if (l.killer < MAX_TANKS && l.killer != l.victim) {
        int kp = seatPid(r, &seats, l.killer, ms);
        if (kp >= 0) r->pl[kp].builderKills++;
      }
      if (l.victim < MAX_TANKS) {
        int s = l.victim;
        if (nl[s] == cl[s]) {
          int cap = cl[s] ? cl[s] * 2 : 16;
          SumTrkLgm *g = (SumTrkLgm *)realloc(lgms[s], (size_t)cap * sizeof(SumTrkLgm));
          if (g == NULL) break;
          lgms[s] = g;
          cl[s] = cap;
        }
        lgms[s][nl[s]].ms = ms;
        lgms[s][nl[s]].killer = l.killer;
        nl[s]++;
      }
      break;
    }
    default:
      break;
    }
    off += sz;
  }
  if (out->npairs > 0) qsort(out->pairs, out->npairs, sizeof(out->pairs[0]), cmpPair);

  /* The events, given what the track says of them. Records and events are
     both in time order, so each list is walked once. Without the memory for
     the pillbox records' index, pill_destroyed events keep "a": -1. */
  pillKillsBuild(&pillKills, pk, npk);
  for (e = 0; e < r->nev; e++) {
    SumEvent *ev = &r->ev[e];
    if (ev->type == EV_KILL && ev->slot < MAX_TANKS) {
      int s = ev->slot;
      while (uk[s] < nk[s] && (int64_t)kills[s][uk[s]].ms < (int64_t)ev->ms - SUM_MATCH_MS) uk[s]++;
      if (uk[s] < nk[s] && (int64_t)kills[s][uk[s]].ms <= (int64_t)ev->ms + SUM_MATCH_MS) {
        ev->cause = (int8_t)kills[s][uk[s]].cause;
        ev->carried = kills[s][uk[s]].carried;
        uk[s]++;
      }
    } else if (ev->type == EV_BUILDER_LOST && ev->slot < MAX_TANKS) {
      int s = ev->slot;
      while (ul[s] < nl[s] && (int64_t)lgms[s][ul[s]].ms < (int64_t)ev->ms - SUM_MATCH_MS) ul[s]++;
      if (ul[s] < nl[s] && (int64_t)lgms[s][ul[s]].ms <= (int64_t)ev->ms + SUM_MATCH_MS) {
        uint8_t k = lgms[s][ul[s]].killer;
        ev->b = (k < MAX_TANKS && k != s) ? (int16_t)seatPid(r, &seats, k, ev->ms) : -1;
        ul[s]++;
      }
    } else if (ev->type == EV_PILL_DESTROYED) {
      uint8_t attacker = NEUTRAL;
      if (pillKillsTake(&pillKills, ev->x, ev->y, ev->ms, &attacker)) {
        ev->a = attacker < MAX_TANKS ? (int16_t)seatPid(r, &seats, attacker, ev->ms) : -1;
      }
    }
  }
  pillKillsFree(&pillKills);

  for (i = 0; i < MAX_TANKS; i++) {
    free(kills[i]);
    free(lgms[i]);
  }
  free(pk);
  seatsFree(&seats);
  free(stats);
  free(tl);
  free(shifts);
  free(changes);
  r->trkApplied = true;
}

/* The result, by the rules in docs/summary-format.md. */
static void roundResult(SumRound *r) {
  uint32_t teamsInRound = r->teamsSeen;
  LvGameSettings gs;
  int nTeams = 0, i;
  for (i = 0; i < SUM_TEAMS; i++) if (teamsInRound & (1u << i)) nTeams++;

  r->reasonCode = 0;
  r->winner = -1;
  r->decidedMs = -1;
  if (r->surrendered) {
    r->reasonCode = 1;
    r->winner = r->surrenderWinner;
    r->decidedMs = r->surrenderMs;
    return;
  }
  if (r->allTeam != 0 && nTeams >= 2) {
    r->reasonCode = 2;
    r->winner = r->allTeam;
    r->decidedMs = r->allSince;
    return;
  }
  if (settingsDecode(&r->settings, &gs) && (gs.flags & SUM_SETTINGS_TIME_LIMIT)) {
    uint32_t mins = (uint32_t)gs.timeMinutes;
    uint64_t limit = (uint64_t)mins * 60000u;
    uint64_t length = (uint64_t)(r->endMs - r->startMs);
    /* Ended by the limit: it lasted the limit, to within 2 s short of it
       and SUM_LIMIT_AFTER_MS past it. A round that ran on far past it (a
       server left running after the game ended) was not ended by it. */
    if (mins > 0 && length + 2000u >= limit && length <= limit + SUM_LIMIT_AFTER_MS) {
      r->reasonCode = 3;
      r->decidedMs = length >= limit ? (int64_t)r->startMs + (int64_t)limit : (int64_t)r->endMs;
      return;
    }
  }
  if (r->haveScores && r->scoreMask != 0) {
    int best = -1, bestTeam = -1, ties = 0;
    for (i = 1; i < MAX_TANKS; i++) {
      if (!(r->scoreMask & (1u << i))) continue;
      if (bestTeam < 0 || r->scores[i] > best) {
        best = r->scores[i];
        bestTeam = i;
        ties = 1;
      } else if (r->scores[i] == best) {
        ties++;
      }
    }
    /* The scores are by the server's team number; the winner is the
       summary team of the players on it, null when they are not on one. */
    r->reasonCode = 4;
    r->winner = ties == 1 ? teamOfServerTeam(r, bestTeam) : -1;
    r->decidedMs = r->endMs;
    return;
  }
}

/* --- Writing ------------------------------------------------------------- */

static const char *const kReasonNames[5] = { "none", "surrender", "all_bases",
                                             "time_limit", "scenario" };

static bool keyIsHex(const BYTE *k) {
  int i;
  for (i = 0; i < 32; i++) {
    if (!((k[i] >= '0' && k[i] <= '9') || (k[i] >= 'a' && k[i] <= 'f'))) return false;
  }
  return true;
}

static void writeKey(Js *j, const char *key) {
  char k[33];
  if (keyIsHex(S.lv->wbnKey)) {
    memcpy(k, S.lv->wbnKey, 32);
    k[32] = '\0';
  } else {
    k[0] = '\0';
  }
  jsStr(j, key, k);
}

/* Which events are written, when there are more than the cap: all of the
   kinds eventKept names, then the rest spread evenly. */
static void eventsChoose(SumRound *r, uint32_t maxEvents, bool *keep, bool *cut) {
  uint32_t kept = 0, others = 0, e, k, budget, seen;
  *cut = r->evOverflow;
  for (e = 0; e < r->nev; e++) {
    if (eventKept(r->ev[e].type)) kept++;
    else others++;
  }
  if (r->nev <= maxEvents) {
    for (e = 0; e < r->nev; e++) keep[e] = true;
    return;
  }
  *cut = true;
  if (kept >= maxEvents) {
    /* Even the kept kinds are too many: spread those. */
    seen = 0;
    for (e = 0; e < r->nev; e++) {
      keep[e] = false;
      if (!eventKept(r->ev[e].type)) continue;
      k = seen++;
      keep[e] = ((uint64_t)(k + 1) * maxEvents) / kept > ((uint64_t)k * maxEvents) / kept;
    }
    return;
  }
  budget = maxEvents - kept;
  seen = 0;
  for (e = 0; e < r->nev; e++) {
    if (eventKept(r->ev[e].type)) {
      keep[e] = true;
      continue;
    }
    k = seen++;
    keep[e] = ((uint64_t)(k + 1) * budget) / others > ((uint64_t)k * budget) / others;
  }
}

static void writeEvent(Js *j, const SumEvent *e) {
  jsObj(j, NULL, true);
  jsInt(j, "ms", e->ms);
  jsStr(j, "type", kEventNames[e->type]);
  switch (e->type) {
  case EV_JOIN: case EV_REJOIN: case EV_LEAVE:
    jsInt(j, "a", e->a);
    break;
  case EV_TEAM:
    jsInt(j, "a", e->a);
    jsInt(j, "team", e->i);
    break;
  case EV_KILL:
    jsInt(j, "a", e->a);
    jsInt(j, "b", e->b);
    jsInt(j, "x", e->x);
    jsInt(j, "y", e->y);
    if (e->cause >= 0 && e->cause < 5) jsStr(j, "cause", kCauseNames[e->cause]);
    else jsNull(j, "cause");
    jsIntOr(j, "carried", e->carried >= 0, e->carried);
    break;
  case EV_BUILDER_LOST:
    jsInt(j, "a", e->a);
    jsInt(j, "b", e->b);
    jsInt(j, "x", e->x);
    jsInt(j, "y", e->y);
    break;
  case EV_PILL_CAPTURE: case EV_BASE_CAPTURE:
    jsInt(j, "a", e->a);
    jsInt(j, "i", e->i);
    jsInt(j, "x", e->x);
    jsInt(j, "y", e->y);
    jsInt(j, "from", e->from);
    jsStr(j, "class", e->cls == 0 ? "neutral" : (e->cls == 2 ? "ally" : "enemy"));
    break;
  case EV_PILL_PICKUP: case EV_PILL_PLACE: case EV_PILL_DESTROYED:
    jsInt(j, "a", e->a);
    jsInt(j, "i", e->i);
    jsInt(j, "x", e->x);
    jsInt(j, "y", e->y);
    break;
  case EV_VOTE:
    jsStr(j, "kind", e->kind == 2 ? "surrender" : "lobby");
    jsInt(j, "a", e->a);
    jsBool(j, "passed", e->passed != 0);
    break;
  case EV_PAUSE: case EV_RESUME:
    jsInt(j, "a", e->a);
    break;
  default:
    break;
  }
  jsObjEnd(j);
}

/* Team numbers that are columns: the round's teams and any that held. */
static int heldColumns(const SumRound *r, const int *teamOfPid, int cols[SUM_TEAMS]) {
  uint32_t mask = 0;
  uint32_t k;
  int t, n = 0, i;
  for (i = 0; i < r->np; i++) {
    if (teamOfPid[i] >= 0 && teamOfPid[i] < SUM_TEAMS) mask |= 1u << teamOfPid[i];
  }
  for (k = 0; k < r->heldPills.n; k++) {
    for (t = 0; t < SUM_TEAMS; t++) if (r->heldPills.rows[k].c[t]) mask |= 1u << t;
  }
  for (k = 0; k < r->heldBases.n; k++) {
    for (t = 0; t < SUM_TEAMS; t++) if (r->heldBases.rows[k].c[t]) mask |= 1u << t;
  }
  for (t = 0; t < SUM_TEAMS; t++) if (mask & (1u << t)) cols[n++] = t;
  return n;
}

/* A held series, at most maxRows of it: past that, rows spread evenly from
   the first to the last. Returns whether rows were left out. */
static bool writeHeld(Js *j, const char *key, const SumHeld *h, const int *cols, int ncols,
                      uint32_t maxRows) {
  uint32_t k, n = h->n <= maxRows ? h->n : maxRows;
  int c;
  jsArr(j, key, false);
  for (k = 0; k < n; k++) {
    uint32_t at = (h->n <= maxRows || n < 2) ? k
                                             : (uint32_t)((uint64_t)k * (h->n - 1) / (n - 1));
    jsArr(j, NULL, true);
    jsInt(j, NULL, h->rows[at].ms);
    for (c = 0; c < ncols; c++) jsInt(j, NULL, h->rows[at].c[cols[c]]);
    jsInt(j, NULL, h->rows[at].c[SUM_NEUTRAL_COL]);
    jsArrEnd(j);
  }
  jsArrEnd(j);
  return n < h->n;
}

/* What writing the rounds left out, for decode.warnings. */
typedef struct {
  bool events, ownership, held, pairs;
} SumWarn;

/* Whether the seats an award names (NEUTRAL or past the last seat for
   none) each had no more than one player in the round. */
static bool awardSeatsOwn(const SumSeats *s, int slotA, int slotB) {
  if (slotA >= 0 && slotA < MAX_TANKS && s->pids[slotA] > 1) return false;
  if (slotB >= 0 && slotB < MAX_TANKS && s->pids[slotB] > 1) return false;
  return true;
}

static void writeRound(Js *j, SumRound *r, bool isMain, const SumTrackOut *tk, SumWarn *warn) {
  int i;
  int *teamOfPid = NULL;
  int cols[SUM_TEAMS], ncols;
  bool *keep = NULL;
  bool cut = false;
  bool track = r->trkApplied;
  uint32_t e, itemMax, items = 0;

  teamOfPid = (int *)malloc((size_t)(r->np > 0 ? r->np : 1) * sizeof(int));
  keep = (bool *)malloc((size_t)(r->nev > 0 ? r->nev : 1) * sizeof(bool));
  if (teamOfPid == NULL || keep == NULL) {
    free(teamOfPid);
    free(keep);
    j->buf.oom = true;
    return;
  }
  for (i = 0; i < r->np; i++) teamOfPid[i] = r->pl[i].team;

  jsObj(j, NULL, false);
  jsInt(j, "n", r->n);

  jsObj(j, "map", false);
  jsStr(j, "name", r->mapName);
  jsInt(j, "pills", r->map.numPills);
  jsInt(j, "bases", r->map.numBases);
  jsInt(j, "starts", r->map.numStarts);
  if (r->hasBounds) {
    jsArr(j, "bounds", true);
    for (i = 0; i < 4; i++) jsInt(j, NULL, r->bounds[i]);
    jsArrEnd(j);
  } else {
    jsNull(j, "bounds");
  }
  jsStr(j, "canon_hash", r->canon);
  jsObjEnd(j);

  jsObj(j, "time", false);
  jsInt(j, "start_ms", r->startMs);
  jsInt(j, "end_ms", r->endMs);
  jsIntOr(j, "first_join_ms", r->firstJoin >= 0, r->firstJoin);
  jsIntOr(j, "last_leave_ms", r->lastLeave >= 0, r->lastLeave);
  jsInt(j, "play_ms", r->playMs);
  jsInt(j, "empty_ms", r->emptyMs);
  jsInt(j, "paused_ms", r->pausedMs);
  jsStr(j, "clock", r->clock != NULL ? r->clock
                                     : (lv_screenHasServerTick() ? "server_tick" : "approx"));
  jsObjEnd(j);

  jsObj(j, "result", false);
  jsStr(j, "reason", kReasonNames[r->reasonCode]);
  jsIntOr(j, "winner_team", r->winner >= 0, r->winner);
  jsIntOr(j, "decided_ms", r->decidedMs >= 0, r->decidedMs);
  jsObjEnd(j);

  /* Teams, by number, as at the round's end. */
  jsArr(j, "teams", false);
  {
    int t;
    for (t = 0; t < SUM_TEAMS; t++) {
      int members = 0, pills = 0, bases = 0;
      int k;
      for (i = 0; i < r->np; i++) if (teamOfPid[i] == t) members++;
      if (members == 0) continue;
      for (k = 0; k < MAX_PILLS; k++) {
        SumItem *it = &r->pill[k];
        if (it->raw && it->rawActive && !it->rawInTank && it->rawArmour > 0 &&
            it->rawOwner < MAX_TANKS && r->curPid[it->rawOwner] >= 0 &&
            teamOfPid[r->curPid[it->rawOwner]] == t) {
          pills++;
        }
      }
      for (k = 0; k < MAX_BASES; k++) {
        SumItem *it = &r->base[k];
        if (it->raw && it->rawActive && it->rawOwner < MAX_TANKS &&
            r->curPid[it->rawOwner] >= 0 && teamOfPid[r->curPid[it->rawOwner]] == t) {
          bases++;
        }
      }
      jsObj(j, NULL, true);
      jsInt(j, "team", t);
      jsArr(j, "players", true);
      for (i = 0; i < r->np; i++) if (teamOfPid[i] == t) jsInt(j, NULL, i);
      jsArrEnd(j);
      if (r->winner < 0) jsNull(j, "result");
      else jsStr(j, "result", r->winner == t ? "win" : "loss");
      jsInt(j, "pills_end", pills);
      jsInt(j, "bases_end", bases);
      jsObjEnd(j);
    }
  }
  jsArrEnd(j);

  /* Players. */
  {
    size_t pairAt = 0;
    uint32_t pairsLeft = SUM_OUT_PAIRS_MAIN;
    jsArr(j, "players", false);
    for (i = 0; i < r->np; i++) {
      SumPlayer *p = &r->pl[i];
      jsObj(j, NULL, false);
      jsInt(j, "pid", i);
      jsInt(j, "slot", p->slot);
      jsStr(j, "name", p->name);
      jsBool(j, "bot", p->bot);
      if (p->account < 0) jsNull(j, "account"); else jsBool(j, "account", p->account != 0);
      jsInt(j, "joined_ms", p->joinedMs);
      jsIntOr(j, "left_ms", p->leftMs >= 0, p->leftMs);
      jsInt(j, "present_ms", p->presentMs);
      jsInt(j, "team", p->team);
      jsObj(j, "stats", false);
      jsInt(j, "kills", track ? p->tKills : p->kills);
      jsInt(j, "deaths", track ? p->tDeaths : p->deaths);
      jsIntOr(j, "deaths_tank", track, p->dTank);
      jsIntOr(j, "deaths_pillbox", track, p->dPill);
      jsIntOr(j, "deaths_mine", track, p->dMine);
      jsIntOr(j, "deaths_drown", track, p->dDrown);
      jsIntOr(j, "deaths_other", track, p->dOther);
      jsIntOr(j, "suicides", track, p->suicides);
      jsInt(j, "builders_lost", p->buildersLost);
      jsIntOr(j, "builder_kills", track, p->builderKills);
      jsInt(j, "pill_captures", p->pillCaptures);
      jsInt(j, "pill_steals", p->pillSteals);
      jsInt(j, "base_captures", p->baseCaptures);
      jsInt(j, "base_steals", p->baseSteals);
      jsIntOr(j, "ally_captures", track, p->allyCaptures);
      jsInt(j, "pills_placed", p->pillsPlaced);
      jsIntOr(j, "pills_destroyed", track, p->pillsDestroyed);
      jsInt(j, "pill_pickups", p->pillPickups);
      jsIntOr(j, "trees_farmed", track, p->treesFarmed);
      jsIntOr(j, "trees_wasted", track, p->treesWasted);
      jsIntOr(j, "mines_laid", track, p->minesLaid);
      jsIntOr(j, "shells_fired", track, p->shellsFired);
      jsIntOr(j, "shell_hits", track, p->shellHits);
      jsIntOr(j, "damage_tanks", track, (int64_t)p->dmgTanks);
      jsIntOr(j, "damage_pills", track, (int64_t)p->dmgPills);
      jsIntOr(j, "damage_bases", track, (int64_t)p->dmgBases);
      jsIntOr(j, "damage_taken", track, (int64_t)p->dmgTaken);
      jsIntOr(j, "most_pills_dropped", track, p->mostDropped);
      jsInt(j, "distance", (int64_t)(p->distance / 256u));
      jsInt(j, "alive_ms", p->aliveMs);
      jsInt(j, "idle_ms", p->idleMs);
      jsInt(j, "pills_end", p->pillsEnd);
      jsInt(j, "bases_end", p->basesEnd);
      if (track) {
        jsArr(j, "kills_of", true);
        while (pairAt < tk->npairs && tk->pairs[pairAt][0] < i) pairAt++;
        while (pairAt < tk->npairs && tk->pairs[pairAt][0] == i) {
          int victim = tk->pairs[pairAt][1], n = 0;
          while (pairAt < tk->npairs && tk->pairs[pairAt][0] == i &&
                 tk->pairs[pairAt][1] == victim) {
            n++;
            pairAt++;
          }
          if (pairsLeft == 0) {
            warn->pairs = true;
            continue;
          }
          pairsLeft--;
          jsArr(j, NULL, true);
          jsInt(j, NULL, victim);
          jsInt(j, NULL, n);
          jsArrEnd(j);
        }
        jsArrEnd(j);
      } else {
        jsNull(j, "kills_of");
      }
      jsObjEnd(j);
      jsObjEnd(j);
    }
    jsArrEnd(j);
  }

  /* Ownership: the main round's entries shared out among its pillboxes and
     bases, a few for each in the other rounds. */
  for (i = 0; i < MAX_PILLS; i++) if (r->pill[i].seen) items++;
  for (i = 0; i < MAX_BASES; i++) if (r->base[i].seen) items++;
  itemMax = !isMain ? SUM_OUT_CHANGES_OTHER
                    : (items > 0 ? SUM_OUT_CHANGES_MAIN / items : SUM_OUT_CHANGES_MAIN);
  jsObj(j, "ownership", false);
  jsArr(j, "pills", false);
  for (i = 0; i < MAX_PILLS; i++) {
    SumItem *it = &r->pill[i];
    uint32_t k;
    if (!it->seen) continue;
    if (it->capped || it->n > itemMax) warn->ownership = true;
    jsObj(j, NULL, false);
    jsInt(j, "i", i);
    jsInt(j, "x", it->x0);
    jsInt(j, "y", it->y0);
    jsArr(j, "changes", false);
    for (k = 0; k < it->n && k < itemMax; k++) {
      jsArr(j, NULL, true);
      jsInt(j, NULL, it->ch[k].ms);
      jsInt(j, NULL, it->ch[k].owner);
      jsInt(j, NULL, it->ch[k].state);
      jsInt(j, NULL, it->ch[k].x);
      jsInt(j, NULL, it->ch[k].y);
      jsArrEnd(j);
    }
    jsArrEnd(j);
    jsObjEnd(j);
  }
  jsArrEnd(j);
  jsArr(j, "bases", false);
  for (i = 0; i < MAX_BASES; i++) {
    SumItem *it = &r->base[i];
    uint32_t k;
    if (!it->seen) continue;
    if (it->capped || it->n > itemMax) warn->ownership = true;
    jsObj(j, NULL, false);
    jsInt(j, "i", i);
    jsInt(j, "x", it->x0);
    jsInt(j, "y", it->y0);
    jsArr(j, "changes", false);
    for (k = 0; k < it->n && k < itemMax; k++) {
      jsArr(j, NULL, true);
      jsInt(j, NULL, it->ch[k].ms);
      jsInt(j, NULL, it->ch[k].owner);
      jsArrEnd(j);
    }
    jsArrEnd(j);
    jsObjEnd(j);
  }
  jsArrEnd(j);
  jsObjEnd(j);

  /* Held. */
  ncols = heldColumns(r, teamOfPid, cols);
  if (r->heldPills.capped || r->heldBases.capped) warn->held = true;
  jsObj(j, "held", false);
  jsArr(j, "teams", true);
  for (i = 0; i < ncols; i++) jsInt(j, NULL, cols[i]);
  jsArrEnd(j);
  {
    uint32_t rows = isMain ? SUM_OUT_HELD_MAIN : SUM_OUT_HELD_OTHER;
    if (writeHeld(j, "pills", &r->heldPills, cols, ncols, rows)) warn->held = true;
    if (writeHeld(j, "bases", &r->heldBases, cols, ncols, rows)) warn->held = true;
  }
  jsObjEnd(j);

  /* Events. */
  eventsChoose(r, isMain || S.opt->maxEvents < SUM_OUT_EVENTS_OTHER ? S.opt->maxEvents
                                                                    : SUM_OUT_EVENTS_OTHER,
               keep, &cut);
  if (cut) warn->events = true;
  jsArr(j, "events", false);
  for (e = 0; e < r->nev; e++) {
    if (keep[e]) writeEvent(j, &r->ev[e]);
  }
  jsArrEnd(j);
  jsBool(j, "events_truncated", cut);

  /* Awards and highlights. */
  jsArr(j, "awards", false);
  if (track) {
    SumSeats seats;
    seatsBuild(r, &seats);
    for (i = 0; i < tk->awardCount; i++) {
      const AwardResult *a = &tk->awards[i];
      int pid = seatPid(r, &seats, a->winnerSlot, r->endMs);
      if (a->awardId < 1 || a->awardId > AWARD_COUNT || pid < 0) continue;
      /* An award is worked out per seat, so one for a seat two players sat
         in adds both together: left out. */
      if (!awardSeatsOwn(&seats, a->winnerSlot, a->awardId == AWARD_NEMESIS ? a->subjectSlot
                                                                             : NEUTRAL)) {
        continue;
      }
      jsObj(j, NULL, true);
      jsStr(j, "id", kAwardIds[a->awardId]);
      jsInt(j, "pid", pid);
      if (a->awardId == AWARD_NEMESIS && a->subjectSlot < MAX_TANKS &&
          seatPid(r, &seats, a->subjectSlot, r->endMs) >= 0) {
        jsInt(j, "subject_pid", seatPid(r, &seats, a->subjectSlot, r->endMs));
      } else {
        jsNull(j, "subject_pid");
      }
      jsInt(j, "value", a->value);
      jsBool(j, "ratio", a->awardId == AWARD_BEST_KD || a->awardId == AWARD_SHARPSHOOTER ||
                             a->awardId == AWARD_SURVIVOR);
      jsObjEnd(j);
    }
    seatsFree(&seats);
  }
  jsArrEnd(j);
  jsArr(j, "highlights", false);
  if (track) {
    SumSeats seats;
    seatsBuild(r, &seats);
    for (i = 0; i < tk->hlCount; i++) {
      const HighlightWindow *h = &tk->hl[i];
      int a = (h->actorA < MAX_TANKS) ? seatPid(r, &seats, h->actorA, h->startMs) : -1;
      int b = (h->actorB < MAX_TANKS) ? seatPid(r, &seats, h->actorB, h->startMs) : -1;
      if (h->type == HL_AWARD && !awardSeatsOwn(&seats, h->actorA, h->actorB)) continue;
      jsObj(j, NULL, true);
      jsStr(j, "type", (h->type > 0 && h->type < SUM_HL_IDS) ? kHighlightIds[h->type] : "other");
      jsInt(j, "start_ms", h->startMs);
      jsInt(j, "duration_ms", h->durationMs);
      jsInt(j, "x", h->mapX);
      jsInt(j, "y", h->mapY);
      jsIntOr(j, "a", a >= 0, a);
      jsIntOr(j, "b", b >= 0, b);
      if (h->type == HL_AWARD && h->awardId >= 1 && h->awardId <= AWARD_COUNT) {
        jsStr(j, "award", kAwardIds[h->awardId]);
      } else {
        jsNull(j, "award");
      }
      jsInt(j, "value", h->value);
      jsObjEnd(j);
    }
    seatsFree(&seats);
  }
  jsArrEnd(j);

  jsObjEnd(j);
  free(teamOfPid);
  free(keep);
}

static const char *gameTypeName(int gt) {
  switch (gt) {
  case gameOpen: return "open";
  case gameTournament: return "tournament";
  case gameStrictTournament: return "strict";
  case gameScripted: return "scripted";
  default: return "unknown";
  }
}

static const char *aiName(int ai) {
  switch (ai) {
  case 0: return "none";
  case 1: return "yes";
  case 2: return "advantage";
  case 3: return "full";
  default: return "unknown";
  }
}

static void writeSettings(Js *j, const SumSettings *s) {
  LogViewerState *lv = S.lv;
  const LvScripts *sc = lv_screenGetScripts();
  const char *scenario = NULL;
  int gt = lv->gt, ai = lv->ai;
  bool mines = lv->allowHiddenMines != 0, pw = lv->usePassword != 0;
  bool haveLimit = false, haveRanked = false, ranked = false;
  LvGameSettings gs;
  int limit = 0, i;

  if (settingsDecode(s, &gs)) {
    gt = gs.gameType;
    ai = gs.aiType;
    mines = (gs.flags & SUM_SETTINGS_HIDDEN_MINES) != 0;
    pw = (gs.flags & SUM_SETTINGS_PASSWORD) != 0;
    haveRanked = true;
    ranked = (gs.flags & SUM_SETTINGS_RANKED) != 0;
    if (gs.flags & SUM_SETTINGS_TIME_LIMIT) {
      haveLimit = true;
      limit = gs.timeMinutes;
    }
  }
  if (sc != NULL && sc->present) {
    for (i = 0; i < sc->count && i < LV_SCRIPTS_MAX; i++) {
      if (strcmp(sc->scripts[i].kind, "scenario") == 0) {
        scenario = sc->scripts[i].file;
        break;
      }
    }
  }
  jsObj(j, "settings", false);
  jsStr(j, "game_type", gameTypeName(gt));
  jsBool(j, "hidden_mines", mines);
  jsStr(j, "ai", aiName(ai));
  jsBool(j, "password", pw);
  jsInt(j, "max_players", lv->maxPlayers);
  jsIntOr(j, "time_limit_min", haveLimit, limit);
  if (haveRanked) jsBool(j, "ranked", ranked); else jsNull(j, "ranked");
  jsStrOr(j, "scenario", scenario);
  jsObjEnd(j);
}

static void writeTracks(Js *j, const SumRound *r) {
  SumBuf bmap;
  uint32_t k, last;
  int i;

  memset(&bmap, 0, sizeof(bmap));
  jsObj(j, NULL, false);
  jsInt(j, "format", LV_SUMMARY_FORMAT);
  writeKey(j, "wbn_key");
  jsInt(j, "round", r->n);
  jsInt(j, "start_ms", r->trkStarted ? r->trkStart : r->startMs);
  jsInt(j, "sample_ms", r->cadence);
  jsInt(j, "samples", r->trkStarted ? r->samples : 0);
  jsObj(j, "map", false);
  if (mapWriteBmap(&r->map, &bmap)) {
    jsBase64(j, "bmap_b64", (const uint8_t *)bmap.p, bmap.len);
  } else {
    j->buf.oom = true;
  }
  free(bmap.p);
  if (r->hasBounds) {
    jsArr(j, "bounds", true);
    for (i = 0; i < 4; i++) jsInt(j, NULL, r->bounds[i]);
    jsArrEnd(j);
  } else {
    jsNull(j, "bounds");
  }
  jsObjEnd(j);
  jsArr(j, "tanks", false);
  for (i = 0; i < r->np; i++) {
    jsObj(j, NULL, true);
    jsInt(j, "pid", i);
    if (r->trkStarted && r->pl[i].xy != NULL) {
      jsBase64(j, "xy_b64", r->pl[i].xy, (size_t)r->samples * 2);
    } else {
      jsStr(j, "xy_b64", "");
    }
    jsObjEnd(j);
  }
  jsArrEnd(j);
  jsArr(j, "terrain", false);
  last = r->lastLeave >= 0 ? (uint32_t)r->lastLeave : r->endMs;
  for (k = 0; k < r->nterr; k++) {
    if (r->terr[k].ms > last) break;
    jsArr(j, NULL, true);
    jsInt(j, NULL, r->terr[k].ms);
    jsInt(j, NULL, r->terr[k].x);
    jsInt(j, NULL, r->terr[k].y);
    jsInt(j, NULL, r->terr[k].t);
    jsArrEnd(j);
  }
  jsArrEnd(j);
  jsBool(j, "terrain_truncated", r->terrCapped);
  jsObjEnd(j);
  bufPut(&j->buf, "\n", 1);
}

/* --- The zip, before the decoder sees it -------------------------------- */

typedef struct {
  const uint8_t *data;
  size_t size, pos;
} SumMem;

static voidpf ZCALLBACK smOpen(voidpf opaque, const char *name, int mode) {
  SumMem *m = (SumMem *)opaque;
  (void)name; (void)mode;
  m->pos = 0;
  return m;
}

static uLong ZCALLBACK smRead(voidpf opaque, voidpf stream, void *buf, uLong size) {
  SumMem *m = (SumMem *)stream;
  size_t avail = m->size > m->pos ? m->size - m->pos : 0;
  size_t n = (size_t)size < avail ? (size_t)size : avail;
  (void)opaque;
  if (n > 0) {
    memcpy(buf, m->data + m->pos, n);
    m->pos += n;
  }
  return (uLong)n;
}

static uLong ZCALLBACK smWrite(voidpf opaque, voidpf stream, const void *buf, uLong size) {
  (void)opaque; (void)stream; (void)buf; (void)size;
  return 0;
}

static long ZCALLBACK smTell(voidpf opaque, voidpf stream) {
  (void)opaque;
  return (long)((SumMem *)stream)->pos;
}

static long ZCALLBACK smSeek(voidpf opaque, voidpf stream, uLong offset, int origin) {
  SumMem *m = (SumMem *)stream;
  size_t pos;
  (void)opaque;
  switch (origin) {
  case ZLIB_FILEFUNC_SEEK_SET: pos = (size_t)offset; break;
  case ZLIB_FILEFUNC_SEEK_CUR: pos = m->pos + (size_t)offset; break;
  case ZLIB_FILEFUNC_SEEK_END: pos = m->size + (size_t)offset; break;
  default: return -1;
  }
  if (pos > m->size) return -1;
  m->pos = pos;
  return 0;
}

static int ZCALLBACK smClose(voidpf opaque, voidpf stream) {
  (void)opaque; (void)stream;
  return 0;
}

static int ZCALLBACK smError(voidpf opaque, voidpf stream) {
  (void)opaque; (void)stream;
  return 0;
}

/* How many bytes the member open in zf inflates to, counted by inflating
   its raw stream into a small buffer, never more than limit + 1. minizip
   stops a read at the size the zip declares, so the decoder never sees more
   than that; this is what finds a member whose stream goes on past it.
   Returns false when the stream cannot be read at all (the decoder then
   reports what it can). */
static bool memberInflatedSize(unzFile zf, uint64_t limit, uint64_t *size) {
  int      method = 0, level = 0;
  uint8_t  in[16384], out[65536];
  z_stream zs;
  int      zr = Z_OK;
  uint64_t total = 0;

  *size = 0;
  if (unzOpenCurrentFile2(zf, &method, &level, 1) != UNZ_OK) return false;
  if (method != Z_DEFLATED) {
    /* Stored: what is there is what it holds. */
    for (;;) {
      int got = unzReadCurrentFile(zf, in, sizeof(in));
      if (got <= 0) break;
      total += (uint64_t)got;
      if (total > limit) break;
    }
    unzCloseCurrentFile(zf);
    *size = total;
    return true;
  }
  memset(&zs, 0, sizeof(zs));
  if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
    unzCloseCurrentFile(zf);
    return false;
  }
  while (zr != Z_STREAM_END && total <= limit) {
    int got = unzReadCurrentFile(zf, in, sizeof(in));
    if (got <= 0) break;
    zs.next_in = in;
    zs.avail_in = (uInt)got;
    while (zs.avail_in > 0 && zr != Z_STREAM_END && total <= limit) {
      zs.next_out = out;
      zs.avail_out = sizeof(out);
      zr = inflate(&zs, Z_NO_FLUSH);
      total += sizeof(out) - zs.avail_out;
      if (zr != Z_OK && zr != Z_STREAM_END && zr != Z_BUF_ERROR) break;
      if (zr == Z_BUF_ERROR && zs.avail_out != 0) break;
    }
    if (zr != Z_OK && zr != Z_STREAM_END && zr != Z_BUF_ERROR) break;
  }
  inflateEnd(&zs);
  unzCloseCurrentFile(zf);
  *size = total;
  return true;
}

/* The checks before decoding: what the zip says of log.dat, the attribution
   track and scripts.json, what each really inflates to, and the first nine
   bytes of log.dat. heights.dat is not checked here: the viewer stops
   reading it one byte past its fixed length (blocks.c). */
static int zipCheck(const uint8_t *wbv, size_t len, size_t cap, bool *attrMember) {
  static const char *const members[3] = { "log.dat", ATTRIBUTION_TRACK_MEMBER,
                                          "scripts.json" };
  zlib_filefunc_def ff;
  SumMem mem;
  unzFile zf;
  unz_file_info info;
  uint8_t head[9];
  int i, got, result = LV_SUMMARY_OK;

  *attrMember = false;
  mem.data = wbv;
  mem.size = len;
  mem.pos = 0;
  ff.zopen_file = smOpen;
  ff.zread_file = smRead;
  ff.zwrite_file = smWrite;
  ff.ztell_file = smTell;
  ff.zseek_file = smSeek;
  ff.zclose_file = smClose;
  ff.zerror_file = smError;
  ff.opaque = &mem;
  zf = unzOpen2(NULL, &ff);
  if (zf == NULL) return LV_SUMMARY_ERR_OPEN;
  for (i = 0; i < 3; i++) {
    uint64_t real = 0;
    if (unzLocateFile(zf, members[i], 0) != UNZ_OK) {
      if (i == 0) result = LV_SUMMARY_ERR_OPEN;
      continue;
    }
    if (i == 1) *attrMember = true;
    if (unzGetCurrentFileInfo(zf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK) {
      if (i == 0) result = LV_SUMMARY_ERR_OPEN;
      continue;
    }
    /* The declared size first, before anything is inflated. */
    if ((uint64_t)info.uncompressed_size > (uint64_t)cap) {
      unzClose(zf);
      return LV_SUMMARY_ERR_LIMIT;
    }
    /* Then the stream itself, which may go on past what was declared. */
    if (memberInflatedSize(zf, (uint64_t)cap, &real) &&
        (real > (uint64_t)cap || real > (uint64_t)info.uncompressed_size)) {
      unzClose(zf);
      return LV_SUMMARY_ERR_LIMIT;
    }
  }
  if (result != LV_SUMMARY_OK) {
    unzClose(zf);
    return result;
  }
  if (unzLocateFile(zf, "log.dat", 0) != UNZ_OK || unzOpenCurrentFile(zf) != UNZ_OK) {
    unzClose(zf);
    return LV_SUMMARY_ERR_OPEN;
  }
  got = unzReadCurrentFile(zf, head, sizeof(head));
  unzCloseCurrentFile(zf);
  unzClose(zf);
  if (got != (int)sizeof(head) || memcmp(head, "WBOLOMOV", 8) != 0) return LV_SUMMARY_ERR_OPEN;
  if (head[8] > LOG_VERSION_V3) return LV_SUMMARY_ERR_VERSION;
  return LV_SUMMARY_OK;
}

/* --- summary.json ----------------------------------------------------------- */

typedef struct {
  int                    mainRound;    /* -1 with no rounds */
  int                    trackRound;   /* the round the track was applied to, or -1 */
  const SumTrackOut     *tk;
  const AttrTrackHeader *ah;
  bool                   truncated, timeCapped, approx;
  const char            *trackWarning; /* why a track was not used, or NULL */
} SumDoc;

/* The whole of summary.json, from S and what d says. False when out of
   memory. */
static bool summaryWrite(const SumDoc *d, char **text, size_t *len) {
  LogViewerState *lv = S.lv;
  const LvSummaryOptions *opt = S.opt;
  const AttrTrackHeader *ah = d->ah;
  SumWarn warn;
  int i;
  Js j;

  *text = NULL;
  *len = 0;
  memset(&warn, 0, sizeof(warn));
  memset(&j, 0, sizeof(j));
  j.pretty = opt->pretty;
  jsObj(&j, NULL, false);
  jsInt(&j, "format", LV_SUMMARY_FORMAT);
  jsObj(&j, "tool", false);
  jsStr(&j, "name", "wbvsummary");
  jsStr(&j, "version", LV_SUMMARY_TOOL_VERSION);
  jsStr(&j, "git", opt->toolGit != NULL ? opt->toolGit : "");
  jsObjEnd(&j);

  jsObj(&j, "source", false);
  jsInt(&j, "log_version", lv->loadedLogVersion);
  {
    char ver[32];
    snprintf(ver, sizeof(ver), "%u.%u.%u", (unsigned)lv->versionMajor,
             (unsigned)lv->versionMinor, (unsigned)lv->versionRevision);
    jsStr(&j, "game_version", ver);
  }
  writeKey(&j, "wbn_key");
  jsInt(&j, "created_unix", (uint32_t)lv->gmeCreateTime);
  jsInt(&j, "inflated_bytes", (int64_t)lv_logGetTotalSize());
  if (ah != NULL) {
    jsObj(&j, "attribution", true);
    jsInt(&j, "version", ah->version);
    jsBool(&j, "truncated", ah->truncated != 0);
    jsObjEnd(&j);
  } else {
    jsNull(&j, "attribution");
  }
  {
    size_t sl = 0;
    jsBool(&j, "scripts", lv_blocksGetScriptsJson(&sl) != NULL);
  }
  jsObjEnd(&j);

  /* The rounds are written to a buffer of their own first: what they find
     goes into decode.warnings, which comes before them. */
  {
    Js rj;
    memset(&rj, 0, sizeof(rj));
    rj.pretty = opt->pretty;
    rj.depth = 1;
    rj.first[1] = true;
    jsArr(&rj, "rounds", false);
    for (i = 0; i < S.numRounds; i++) {
      writeRound(&rj, S.rounds[i], i == d->mainRound, d->tk, &warn);
    }
    jsArrEnd(&rj);

    jsObj(&j, "decode", false);
    jsStr(&j, "status", d->truncated ? "truncated" : "ok");
    jsIntOr(&j, "stopped_ms", d->truncated, lv->timeRunning);
    jsArr(&j, "warnings", true);
    if (ah == NULL) jsStr(&j, NULL, S.attrMember ? "attribution_unsupported" : "no_attribution");
    if (ah != NULL && ah->truncated) jsStr(&j, NULL, "attribution_truncated");
    if (d->trackWarning != NULL) jsStr(&j, NULL, d->trackWarning);
    if (d->approx) jsStr(&j, NULL, "clock_approx");
    if (warn.events) jsStr(&j, NULL, "events_capped");
    if (warn.ownership) jsStr(&j, NULL, "ownership_capped");
    if (warn.held) jsStr(&j, NULL, "held_capped");
    if (warn.pairs) jsStr(&j, NULL, "kills_of_capped");
    for (i = 0; i < S.numRounds; i++) {
      if (S.rounds[i]->terrCapped && i == d->mainRound && opt->wantTracks) {
        jsStr(&j, NULL, "terrain_capped");
      }
    }
    if (S.pidsCapped) jsStr(&j, NULL, "players_capped");
    if (S.roundsCapped) jsStr(&j, NULL, "rounds_capped");
    if (d->timeCapped) jsStr(&j, NULL, "time_capped");
    jsArrEnd(&j);
    jsObjEnd(&j);

    writeSettings(&j, d->mainRound >= 0 ? &S.rounds[d->mainRound]->settings : &S.settings);

    jsObj(&j, "log", false);
    jsInt(&j, "total_ms", lv->totalTimeMs);
    jsIntOr(&j, "main_round", d->mainRound >= 0, d->mainRound);
    jsObjEnd(&j);

    /* The rounds, as written above, at the depth they belong. */
    jsKey(&j, NULL);
    if (rj.buf.p != NULL) {
      /* rj began with the key's own separator and newline; skip to the key. */
      const char *at = strchr(rj.buf.p, '"');
      if (at != NULL) bufPuts(&j.buf, at);
    }
    if (rj.buf.oom) j.buf.oom = true;
    free(rj.buf.p);
  }
  jsObjEnd(&j);
  bufPut(&j.buf, "\n", 1);

  if (j.buf.oom) {
    free(j.buf.p);
    return false;
  }
  *text = j.buf.p;
  *len = j.buf.len;
  return true;
}

/* Whether a log whose playback stopped as given is reported as truncated:
   playback did not reach its LOG_QUIT. timeCapped is set when playback
   stopped at the decoder's time cap. */
static bool sumEndTruncated(int playEnd, bool stillPlaying, uint32_t timeRunning,
                            uint32_t totalMs, bool logEndsWithQuit, bool *timeCapped) {
  /* The decoder measures no more than LV_TOTAL_TIME_MAX_MS of a log, so
     playback of a longer one runs out of time before its end. */
  *timeCapped = playEnd == LV_PLAY_END_NONE && stillPlaying && totalMs >= LV_TOTAL_TIME_MAX_MS &&
                (uint64_t)timeRunning + SUM_STEP_MS > (uint64_t)totalMs + SUM_END_SLACK_MS;
  if (playEnd == LV_PLAY_END_QUIT) return false;
  /* The load read it to its LOG_QUIT: whole, though not all played. */
  return !(*timeCapped && logEndsWithQuit);
}

/* --- The run --------------------------------------------------------------- */

static void roundFree(SumRound *r) {
  int i;
  if (r == NULL) return;
  for (i = 0; i < r->np; i++) {
    free(r->pl[i].xy);
    free(r->pl[i].stays);
  }
  free(r->pl);
  for (i = 0; i < MAX_PILLS; i++) free(r->pill[i].ch);
  for (i = 0; i < MAX_BASES; i++) free(r->base[i].ch);
  free(r->heldPills.rows);
  free(r->heldBases.rows);
  free(r->ev);
  free(r->terr);
  free(r->shadow);
  free(r->map.terrain);
  free(r);
}

void lvSummaryOutputFree(LvSummaryOutput *out) {
  if (out == NULL) return;
  free(out->summary);
  free(out->tracks);
  memset(out, 0, sizeof(*out));
}

int lvSummaryRun(const uint8_t *wbv, size_t len, const LvSummaryOptions *optIn,
                 LvSummaryOutput *out) {
  LvSummaryOptions opt;
  LvDecodeObserver observer;
  LogViewerState *lv;
  uint8_t *copy;
  int result, hideLobby, i, mainRound = -1, trackRound = -1;
  uint64_t endMs;
  bool approx = false, timeCapped = false, lastOpen;
  bool truncated;
  const char *trackWarning = NULL;
  SumTrackOut tk;
  const AttrTrackHeader *ah;

  if (out == NULL) return LV_SUMMARY_ERR_ARGS;
  memset(out, 0, sizeof(*out));
  if (wbv == NULL) return LV_SUMMARY_ERR_OPEN;
  memset(&opt, 0, sizeof(opt));
  if (optIn != NULL) opt = *optIn;
  if (opt.maxInflated == 0) opt.maxInflated = LV_SUMMARY_DEFAULT_MAX_INFLATED;
  if (opt.maxEvents == 0) opt.maxEvents = LV_SUMMARY_DEFAULT_MAX_EVENTS;

  memset(&S, 0, sizeof(S));
  memset(&tk, 0, sizeof(tk));
  S.opt = &opt;
  s_cur = NULL;

  result = zipCheck(wbv, len, opt.maxInflated, &S.attrMember);
  if (result != LV_SUMMARY_OK) return result;

  /* The decoder takes the buffer it is given and frees it. */
  copy = (uint8_t *)malloc(len > 0 ? len : 1);
  if (copy == NULL) return LV_SUMMARY_ERR_DECODE;
  memcpy(copy, wbv, len);

  lv_blocksSetSizeCap(opt.maxInflated);
  lv = lv_decoderCreate(false);
  if (lv == NULL) {
    free(copy);
    lv_blocksSetSizeCap(0);
    return LV_SUMMARY_ERR_DECODE;
  }
  S.lv = lv;
  observer.record = sumOnRecord;
  observer.event = NULL;
  observer.ctx = NULL;
  hideLobby = lv_screenGetHideLobby();
  lv_screenSetHideLobby(0);
  lv_screenSetObserver(&observer);

  if (lv_screenLoadMapFromMemory(copy, len) != TRUE) {
    result = lv_blocksSizeCapHit() ? LV_SUMMARY_ERR_LIMIT : LV_SUMMARY_ERR_DECODE;
    goto done;
  }
  if (lv_blocksSizeCapHit()) {
    result = LV_SUMMARY_ERR_LIMIT;
    goto done;
  }
  lv->fastForwarding = TRUE;
  S.framed = lv->loadedLogVersion >= LOG_VERSION_V2;

  /* Play to the end. */
  endMs = (uint64_t)lv->totalTimeMs + SUM_END_SLACK_MS;
  stepReset();
  while (lv->isPlaying == TRUE && (uint64_t)lv->timeRunning + SUM_STEP_MS <= endMs) {
    lv_screenLogTick();
    sumAfterStep(lv->timeRunning);
    stepReset();
  }
  lastOpen = s_cur != NULL;
  if (s_cur != NULL) {
    roundClose(s_cur, lv->timeRunning);
    s_cur = NULL;
  }
  if (lv_blocksSizeCapHit()) {
    result = LV_SUMMARY_ERR_LIMIT;
    goto done;
  }
  truncated = sumEndTruncated(lv_screenPlayEnd(), lv->isPlaying == TRUE, lv->timeRunning,
                              lv->totalTimeMs, lv_screenLogEndsWithQuit(), &timeCapped);

  /* The main round, the track and the results. */
  for (i = 0; i < S.numRounds; i++) {
    if (mainRound < 0 || S.rounds[i]->playMs > S.rounds[mainRound]->playMs) mainRound = i;
  }
  ah = lvAttributionGetHeader();
  for (i = 0; i < S.numRounds; i++) {
    S.rounds[i]->clock = lv_screenHasServerTick() ? "server_tick" : "approx";
  }
  /* The server starts the track again at each round, so it is the last
     round's, and only while that round lasts: a log that went back to the
     lobby before it ended has a track for no round it holds. A server
     writes one round to a file, so this is for a file put together by hand.
     A track with no records says nothing and is not used. */
  if (ah != NULL) {
    size_t recLen = 0;
    uint32_t recCount = 0;
    lvAttributionGetRecords(&recLen, &recCount);
    if (recCount == 0 || recLen == 0) {
      trackWarning = "attribution_empty";
    } else if (S.numRounds == 0 || !lastOpen) {
      trackWarning = "attribution_unmatched";
    } else {
      trackRound = S.numRounds - 1;
      trackApply(S.rounds[trackRound], &tk, &S.rounds[trackRound]->clock, &approx);
    }
  }
  for (i = 0; i < S.numRounds; i++) roundResult(S.rounds[i]);

  {
    SumDoc d;
    memset(&d, 0, sizeof(d));
    d.mainRound = mainRound;
    d.trackRound = trackRound;
    d.tk = &tk;
    d.ah = ah;
    d.truncated = truncated;
    d.timeCapped = timeCapped;
    d.approx = approx;
    d.trackWarning = trackWarning;
    if (!summaryWrite(&d, &out->summary, &out->summaryLen)) {
      result = LV_SUMMARY_ERR_DECODE;
      goto done;
    }
  }

  if (opt.wantTracks && mainRound >= 0) {
    Js tj;
    memset(&tj, 0, sizeof(tj));
    tj.pretty = opt.pretty;
    writeTracks(&tj, S.rounds[mainRound]);
    if (tj.buf.oom) {
      free(tj.buf.p);
      lvSummaryOutputFree(out);
      result = LV_SUMMARY_ERR_DECODE;
      goto done;
    }
    out->tracks = tj.buf.p;
    out->tracksLen = tj.buf.len;
  }
  result = LV_SUMMARY_OK;

done:
  free(tk.pairs);
  for (i = 0; i < S.numRounds; i++) roundFree(S.rounds[i]);
  S.numRounds = 0;
  lv_screenSetObserver(NULL);
  lv_decoderDestroy(lv);
  lv_screenSetHideLobby(hideLobby);
  lv_blocksSetSizeCap(0);
  memset(&S, 0, sizeof(S));
  return result;
}
