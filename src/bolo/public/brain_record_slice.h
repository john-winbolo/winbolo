/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * brain_record_slice — cut a -brain-debug companion log (print2, player
 * jsonl, perf, killbot) into time-ordered parts.
 *
 * The server's -brain-debug recorder uses it to slice a player jsonl that a
 * closed game left whole in its first block across the game's parts. The
 * rules are brainrec_split's (src/tools/brainrec_split.c), which keeps its
 * own copy. Every function streams through a caller's BRSLICE_TEXT_BYTES
 * buffer and never holds a whole file.
 */
#ifndef BRAIN_RECORD_SLICE_H
#define BRAIN_RECORD_SLICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define BRSLICE_PATH_MAX    1024
#define BRSLICE_MAX_PARTS   64
#define BRSLICE_TEXT_BYTES  (1024 * 1024)  /* line-scanner window */
#define BRSLICE_LINE_PREFIX 256            /* bytes of a line needed to read its tick */

/* Which tick counter a companion log is stamped with. The .btr is the only
 * file in engine ticks apart from the two server-side logs; everything the
 * brains write is in brain ticks. */
typedef enum {
    BRSLICE_TICK_NONE = 0,   /* no tick markers — copied whole into every part */
    BRSLICE_TICK_PRINT2,     /* "===TICK <n>==="            brain ticks */
    BRSLICE_TICK_JSONL,      /* {"type":"tick","t":<n>,     brain ticks */
    BRSLICE_TICK_KILLBOT,    /* "... tick=<n> bot=<n> ..."  engine ticks */
    BRSLICE_TICK_PERF,       /* "PERF t=<n> ..."            engine ticks */
    BRSLICE_TICK_PERFTICKS   /* {"tick":<n>,"bot":<n>,      engine ticks */
} BrSliceKind;

/* The tick counter a companion log's file name says it uses. */
BrSliceKind brSliceClassify(const char *name);
bool brSliceKindIsEngine(BrSliceKind k);

/* Decimal number at p (bounded by avail), or -1 when there is none. */
long long brSliceScanNumber(const char *p, size_t avail);

/* Tick of the line starting at p, or -1 if this line carries none. */
long long brSliceLineTick(BrSliceKind kind, const char *p, size_t avail);

/* Hands a text file out in whole lines through a fixed window, so both the
 * analysis pass and the slicing pass see the same line boundaries and neither
 * has to hold the file. A line longer than the window comes out in pieces;
 * only the first piece reports isLineStart. */
typedef struct {
    FILE          *fp;
    unsigned char *buf;
    size_t         len, pos;
    bool           eof;
    bool           atLineStart;
} BrSliceLineScan;

void brSliceLineInit(BrSliceLineScan *s, FILE *fp, unsigned char *buf);
bool brSliceLineNext(BrSliceLineScan *s, char **chunk, size_t *chunkLen,
                     bool *isLineStart, size_t *avail);

/* Where a part boundary falls in a brain log: run index plus brain tick. */
typedef struct {
    int       run;
    long long tick;
} BrSliceCut;

typedef struct {
    BrSliceCut cut[BRSLICE_MAX_PARTS];
    int        runs;
    bool       valid;
} BrSliceBotCuts;

typedef struct {
    long long lines;
    long long firstTick[BRSLICE_MAX_PARTS];
    long long lastTick[BRSLICE_MAX_PARTS];
    int       firstRun[BRSLICE_MAX_PARTS];
    int       lastRun[BRSLICE_MAX_PARTS];
    long long partLines[BRSLICE_MAX_PARTS];
} BrSliceReport;

/* Stream one tick-stamped log into the part its lines belong to. Parts are
 * contiguous in time, so this is a single forward pass. Lines before the
 * first tick marker stay with part 1.
 *
 * Engine-tick logs (killbot, perf) compare their tick straight against
 * partStartEngine; brain logs compare (run, tick) against the cut points,
 * because their tick counter restarts. A part the log never reaches still
 * gets an empty file. */
bool brSliceTextFile(const char *inPath, BrSliceKind kind, int nParts,
                     const long long *partStartEngine, const BrSliceBotCuts *cuts,
                     char outPaths[BRSLICE_MAX_PARTS][BRSLICE_PATH_MAX],
                     unsigned char *buf, BrSliceReport *rep);

#endif /* BRAIN_RECORD_SLICE_H */
