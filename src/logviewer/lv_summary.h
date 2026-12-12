/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_summary.h - a recording described as two JSON documents, with no window.
 *
 * lvSummaryRun reads one .wbv held in memory through the log viewer's own
 * decoder, plays it from its first byte to its end one 20 ms step at a time,
 * and writes:
 *
 *   summary.json  who played, when, who won and why, per-player statistics,
 *                 who held each pillbox and base over time, the events,
 *                 awards and highlights. Holds the player names the
 *                 recording holds and nothing else personal.
 *   tracks.json   the main round's opening map and where each tank was,
 *                 about once a second. Numbers and base64 only: no names and
 *                 no text.
 *
 * docs/summary-format.md is the contract for both. lvSummaryMapFile gives a
 * BMAPBOLO map file's counts, bounds and canon_hash, the same hash a round
 * recorded on that map gets.
 *
 * The decoder keeps its state in globals, so one call runs at a time. The
 * input is untrusted: any bytes give one of the LV_SUMMARY_* codes and never
 * a crash. Nothing is read or written but the buffers passed in and out.
 */

#ifndef LV_SUMMARY_H
#define LV_SUMMARY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The format number of both documents. Raised on any change that is not
 * purely additive. */
#define LV_SUMMARY_FORMAT 1

/* The tool's own version, written into summary.json. */
#define LV_SUMMARY_TOOL_VERSION "1.0.0"

/* Results. The numbers are the tool's exit codes. */
#define LV_SUMMARY_OK          0  /* written; decode.status says if whole */
#define LV_SUMMARY_ERR_ARGS    1  /* bad command line (the tool's own) */
#define LV_SUMMARY_ERR_OPEN    2  /* not a zip, no log.dat, no WBOLOMOV */
#define LV_SUMMARY_ERR_VERSION 3  /* a log format version past 3 */
#define LV_SUMMARY_ERR_DECODE  4  /* header or opening snapshot unreadable */
#define LV_SUMMARY_ERR_LIMIT   5  /* a member inflates past the limit */
#define LV_SUMMARY_ERR_WRITE   6  /* an output could not be written (the tool's own) */

/* Defaults for the options. */
#define LV_SUMMARY_DEFAULT_MAX_INFLATED ((size_t)768 * 1024 * 1024)
#define LV_SUMMARY_DEFAULT_MAX_EVENTS   20000u

typedef struct {
  /* The most any member may inflate to, in bytes. 0 is the default. */
  size_t      maxInflated;
  /* The most events a round lists. 0 is the default. */
  uint32_t    maxEvents;
  /* Indent the JSON. Compact, one line, when false. */
  bool        pretty;
  /* Build tracks.json as well. */
  bool        wantTracks;
  /* tool.git in summary.json: the build's short commit. NULL writes "". */
  const char *toolGit;
} LvSummaryOptions;

typedef struct {
  char  *summary;      /* NUL-terminated; NULL unless the run gave 0 */
  size_t summaryLen;
  char  *tracks;       /* NULL when not asked for or there is no round */
  size_t tracksLen;
} LvSummaryOutput;

/* Describe the .wbv in wbv[0..len). The bytes are not changed and not kept.
 * On LV_SUMMARY_OK, out holds malloc'd documents for lvSummaryOutputFree;
 * on any other result it holds none. A trailing newline ends each one. */
int lvSummaryRun(const uint8_t *wbv, size_t len, const LvSummaryOptions *opt,
                 LvSummaryOutput *out);

void lvSummaryOutputFree(LvSummaryOutput *out);

/* The --map document for a BMAPBOLO map file in bytes[0..len):
 * {"format":1,"name":null,"pills":N,"bases":N,"starts":N,
 *  "bounds":[x0,y0,x1,y1],"canon_hash":"<64 hex>"} and a newline, in *json
 * (malloc'd). Returns LV_SUMMARY_OK, or LV_SUMMARY_ERR_OPEN for bytes that
 * are not a map file. */
int lvSummaryMapFile(const uint8_t *bytes, size_t len, bool pretty,
                     char **json, size_t *jsonLen);

#ifdef __cplusplus
}
#endif

#endif /* LV_SUMMARY_H */
