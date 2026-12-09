/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * wbvsummary - describe a WinBolo recording (.wbv) as JSON.
 *
 *   wbvsummary --version
 *   wbvsummary --format-version
 *   wbvsummary [options] <recording.wbv>
 *   wbvsummary --map <file.map>
 *
 * docs/TOOLS.md describes the command line and docs/summary-format.md the
 * output. The work is done by src/logviewer/lv_summary.c; this file reads
 * the input, parses the options and writes the files.
 *
 * write_outputs.c writes the two files into --out-dir. Nothing else is read
 * or written, and no environment variable is consulted.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_summary.h"
#include "write_outputs.h"

#ifndef WINBOLO_VERSION
#define WINBOLO_VERSION "unknown"
#endif
#ifndef WBVSUMMARY_GIT
#define WBVSUMMARY_GIT "unknown"
#endif

/* The largest map file --map reads: a full map is well under 64 KB. */
#define MAP_FILE_MAX (1024 * 1024)

static void say(const char *msg) {
  fprintf(stderr, "wbvsummary: %s\n", msg);
}

static int usage(void) {
  say("usage: wbvsummary [--out-dir <dir>] [--no-tracks] [--max-inflated-mb <n>] "
      "[--max-events <n>] [--pretty] <recording.wbv>");
  say("       wbvsummary --map <file.map> | --version | --format-version");
  return LV_SUMMARY_ERR_ARGS;
}

/* A whole decimal number from lo to hi, nothing else in the text. */
static int parseCount(const char *s, unsigned long lo, unsigned long hi,
                      unsigned long *out) {
  unsigned long v = 0;
  if (s == NULL || *s == '\0') return 0;
  for (; *s != '\0'; s++) {
    if (*s < '0' || *s > '9') return 0;
    if (v > (hi - (unsigned long)(*s - '0')) / 10) return 0;
    v = v * 10 + (unsigned long)(*s - '0');
  }
  if (v < lo || v > hi) return 0;
  *out = v;
  return 1;
}

/* Read the whole file, refusing one over maxBytes. Returns an exit code. */
static int readInput(const char *path, size_t maxBytes, uint8_t **data, size_t *len) {
  FILE *f;
  uint8_t *buf = NULL;
  size_t cap = 0, n = 0;

  *data = NULL;
  *len = 0;
  f = fopen(path, "rb");
  if (f == NULL) return LV_SUMMARY_ERR_OPEN;
  for (;;) {
    size_t got;
    if (n == cap) {
      size_t grow = cap ? cap * 2 : 65536;
      uint8_t *g;
      if (grow > maxBytes + 1) grow = maxBytes + 1;
      if (grow <= cap) {
        free(buf);
        fclose(f);
        return LV_SUMMARY_ERR_LIMIT;
      }
      g = (uint8_t *)realloc(buf, grow);
      if (g == NULL) {
        free(buf);
        fclose(f);
        return LV_SUMMARY_ERR_LIMIT;
      }
      buf = g;
      cap = grow;
    }
    got = fread(buf + n, 1, cap - n, f);
    n += got;
    if (n > maxBytes) {
      free(buf);
      fclose(f);
      return LV_SUMMARY_ERR_LIMIT;
    }
    if (got == 0) break;
  }
  if (ferror(f)) {
    free(buf);
    fclose(f);
    return LV_SUMMARY_ERR_OPEN;
  }
  fclose(f);
  *data = buf;
  *len = n;
  return LV_SUMMARY_OK;
}

static int writeAll(FILE *f, const char *p, size_t n) {
  if (n > 0 && fwrite(p, 1, n, f) != n) return 0;
  return fflush(f) == 0 && !ferror(f);
}

static int runMap(const char *path, int pretty) {
  uint8_t *data;
  size_t len;
  char *json = NULL;
  size_t jsonLen = 0;
  int rc = readInput(path, MAP_FILE_MAX, &data, &len);

  if (rc == LV_SUMMARY_ERR_LIMIT) rc = LV_SUMMARY_ERR_OPEN;
  if (rc != LV_SUMMARY_OK) {
    say("cannot read the map file");
    return rc;
  }
  rc = lvSummaryMapFile(data, len, pretty != 0, &json, &jsonLen);
  free(data);
  if (rc != LV_SUMMARY_OK) {
    say("not a BMAPBOLO map file");
    return rc;
  }
  if (!writeAll(stdout, json, jsonLen)) {
    free(json);
    say("cannot write the output");
    return LV_SUMMARY_ERR_WRITE;
  }
  free(json);
  return LV_SUMMARY_OK;
}

int main(int argc, char **argv) {
  LvSummaryOptions opt;
  LvSummaryOutput out;
  const char *outDir = NULL;
  const char *input = NULL;
  const char *mapPath = NULL;
  unsigned long v;
  uint8_t *data;
  size_t len;
  int i, rc, pretty = 0;

  memset(&opt, 0, sizeof(opt));
  opt.wantTracks = true;
  opt.maxInflated = LV_SUMMARY_DEFAULT_MAX_INFLATED;
  opt.maxEvents = LV_SUMMARY_DEFAULT_MAX_EVENTS;
  opt.toolGit = WBVSUMMARY_GIT;

  if (argc == 2 && strcmp(argv[1], "--version") == 0) {
    printf("wbvsummary %s format %d winbolo %s %s\n", LV_SUMMARY_TOOL_VERSION,
           LV_SUMMARY_FORMAT, WINBOLO_VERSION, WBVSUMMARY_GIT);
    return fflush(stdout) == 0 ? LV_SUMMARY_OK : LV_SUMMARY_ERR_WRITE;
  }
  if (argc == 2 && strcmp(argv[1], "--format-version") == 0) {
    printf("%d\n", LV_SUMMARY_FORMAT);
    return fflush(stdout) == 0 ? LV_SUMMARY_OK : LV_SUMMARY_ERR_WRITE;
  }

  for (i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (strcmp(a, "--out-dir") == 0 && i + 1 < argc && outDir == NULL) {
      outDir = argv[++i];
    } else if (strcmp(a, "--no-tracks") == 0) {
      opt.wantTracks = false;
    } else if (strcmp(a, "--pretty") == 0) {
      pretty = 1;
    } else if (strcmp(a, "--max-inflated-mb") == 0 && i + 1 < argc) {
      /* No more megabytes than a size_t counts in bytes, which on a 32-bit
         build is fewer than 65536. */
      const unsigned long mbMax = (SIZE_MAX / (1024u * 1024u)) < 65536u
                                      ? (unsigned long)(SIZE_MAX / (1024u * 1024u)) : 65536ul;
      if (!parseCount(argv[++i], 1, mbMax, &v)) return usage();
      opt.maxInflated = (size_t)v * 1024u * 1024u;
    } else if (strcmp(a, "--max-events") == 0 && i + 1 < argc) {
      if (!parseCount(argv[++i], 1, 1000000, &v)) return usage();
      opt.maxEvents = (uint32_t)v;
    } else if (strcmp(a, "--map") == 0 && i + 1 < argc && mapPath == NULL) {
      mapPath = argv[++i];
    } else if (strcmp(a, "--") == 0 && i + 2 == argc && input == NULL) {
      input = argv[++i];
    } else if (a[0] == '-' || input != NULL) {
      return usage();
    } else {
      input = a;
    }
  }
  opt.pretty = pretty != 0;

  if (mapPath != NULL) {
    if (input != NULL || outDir != NULL) return usage();
    return runMap(mapPath, pretty);
  }
  if (input == NULL) return usage();
  /* Without --out-dir only the summary is written, to stdout. */
  if (outDir == NULL) opt.wantTracks = false;

  /* The zip itself is held to the same limit as what it inflates to. */
  rc = readInput(input, opt.maxInflated, &data, &len);
  if (rc != LV_SUMMARY_OK) {
    say(rc == LV_SUMMARY_ERR_LIMIT ? "the recording is over the size limit"
                                   : "cannot read the recording");
    return rc;
  }
  rc = lvSummaryRun(data, len, &opt, &out);
  free(data);
  switch (rc) {
  case LV_SUMMARY_OK: break;
  case LV_SUMMARY_ERR_OPEN: say("not a WinBolo recording"); return rc;
  case LV_SUMMARY_ERR_VERSION: say("unsupported recording format version"); return rc;
  case LV_SUMMARY_ERR_LIMIT: say("the recording inflates past the size limit"); return rc;
  default: say("the recording could not be decoded"); return LV_SUMMARY_ERR_DECODE;
  }

  if (outDir != NULL) {
    if (!wbvsummaryWriteOutputs(outDir, &out)) {
      lvSummaryOutputFree(&out);
      say("cannot write the output files");
      return LV_SUMMARY_ERR_WRITE;
    }
  } else if (!writeAll(stdout, out.summary, out.summaryLen)) {
    lvSummaryOutputFree(&out);
    say("cannot write the output");
    return LV_SUMMARY_ERR_WRITE;
  }
  lvSummaryOutputFree(&out);
  return LV_SUMMARY_OK;
}
