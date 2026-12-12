/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * brain_record_slice.c — see brain_record_slice.h. Moved here from
 * src/tools/brainrec_split.c so the server's recorder slices logs the same
 * way the splitter does.
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "brain_record_slice.h"

/* ---- Companion-log classification --------------------------------------- */

static bool hasPrefix(const char *s, const char *pre) {
    size_t n = strlen(pre);
    return strncmp(s, pre, n) == 0;
}

static bool hasSuffix(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    return ls >= lf && strcmp(s + ls - lf, suf) == 0;
}

BrSliceKind brSliceClassify(const char *name) {
    if (hasPrefix(name, "print2_bot") && hasSuffix(name, ".log")) return BRSLICE_TICK_PRINT2;
    if (hasPrefix(name, "player")     && hasSuffix(name, ".jsonl")) return BRSLICE_TICK_JSONL;
    if (strcmp(name, "killbot.log") == 0)          return BRSLICE_TICK_KILLBOT;
    if (strcmp(name, "braindbg_perf.log") == 0)    return BRSLICE_TICK_PERF;
    if (strcmp(name, "performance.ticks.log") == 0) return BRSLICE_TICK_PERFTICKS;
    return BRSLICE_TICK_NONE;
}

bool brSliceKindIsEngine(BrSliceKind k) {
    return k == BRSLICE_TICK_KILLBOT || k == BRSLICE_TICK_PERF || k == BRSLICE_TICK_PERFTICKS;
}

/* ---- Line tick parsing (bounded — never runs off the read window) -------- */

long long brSliceScanNumber(const char *p, size_t avail) {
    long long v = 0;
    size_t i = 0;
    while (i < avail && p[i] >= '0' && p[i] <= '9') {
        if (v > 100000000000LL) return -1;   /* not a tick; ignore */
        v = v * 10 + (p[i] - '0');
        i++;
    }
    return i ? v : -1;
}

static bool windowStartsWith(const char *p, size_t avail, const char *lit) {
    size_t n = strlen(lit);
    return avail >= n && memcmp(p, lit, n) == 0;
}

/* Tick of the line starting at p, or -1 if this line carries none. */
long long brSliceLineTick(BrSliceKind kind, const char *p, size_t avail) {
    switch (kind) {
        case BRSLICE_TICK_PRINT2:
            if (!windowStartsWith(p, avail, "===TICK ")) return -1;
            return brSliceScanNumber(p + 8, avail - 8);
        case BRSLICE_TICK_JSONL:
            if (!windowStartsWith(p, avail, "{\"type\":\"tick\",\"t\":")) return -1;
            return brSliceScanNumber(p + 19, avail - 19);
        case BRSLICE_TICK_PERFTICKS:
            if (!windowStartsWith(p, avail, "{\"tick\":")) return -1;
            return brSliceScanNumber(p + 8, avail - 8);
        case BRSLICE_TICK_PERF:
            if (!windowStartsWith(p, avail, "PERF t=")) return -1;
            return brSliceScanNumber(p + 7, avail - 7);
        case BRSLICE_TICK_KILLBOT: {
            /* "[<timestamp>] tick=<n> bot=<n> ..." — the stamp is fixed
             * width but searching is cheaper to keep correct. */
            size_t lim = avail < BRSLICE_LINE_PREFIX ? avail : BRSLICE_LINE_PREFIX;
            for (size_t i = 0; i + 5 <= lim; i++) {
                if (p[i] == '\n') break;
                if (memcmp(p + i, "tick=", 5) == 0) return brSliceScanNumber(p + i + 5, lim - i - 5);
            }
            return -1;
        }
        default:
            return -1;
    }
}

/* ---- Line scanner -------------------------------------------------------- */

void brSliceLineInit(BrSliceLineScan *s, FILE *fp, unsigned char *buf) {
    s->fp  = fp;
    s->buf = buf;
    s->len = 0;
    s->pos = 0;
    s->eof = false;
    s->atLineStart = true;
}

bool brSliceLineNext(BrSliceLineScan *s, char **chunk, size_t *chunkLen,
                     bool *isLineStart, size_t *avail) {
    for (;;) {
        if (s->pos < s->len) {
            size_t have = s->len - s->pos;
            char  *p    = (char *)s->buf + s->pos;
            bool   ls   = s->atLineStart;
            /* At a line start, don't hand anything out until enough of the
             * line is in the window for the caller to read its tick. */
            bool needMore = ls && have < BRSLICE_LINE_PREFIX && !s->eof;
            if (!needMore) {
                char *nl = (char *)memchr(p, '\n', have);
                if (nl || s->eof || have >= BRSLICE_TEXT_BYTES) {
                    size_t n = nl ? (size_t)(nl - p) + 1 : have;
                    *chunk = p;
                    *chunkLen = n;
                    *isLineStart = ls;
                    *avail = have;
                    s->pos += n;
                    s->atLineStart = (nl != NULL);
                    return true;
                }
            }
        }
        if (s->eof && s->pos >= s->len) return false;
        if (s->pos > 0) {
            memmove(s->buf, s->buf + s->pos, s->len - s->pos);
            s->len -= s->pos;
            s->pos  = 0;
        }
        if (s->eof) continue;   /* bytes left with no newline — emit them next */
        size_t got = fread(s->buf + s->len, 1, BRSLICE_TEXT_BYTES - s->len, s->fp);
        if (got == 0) s->eof = true;
        else          s->len += got;
    }
}

/* ---- Companion slicing --------------------------------------------------- */

bool brSliceTextFile(const char *inPath, BrSliceKind kind, int nParts,
                     const long long *partStartEngine, const BrSliceBotCuts *cuts,
                     char outPaths[BRSLICE_MAX_PARTS][BRSLICE_PATH_MAX],
                     unsigned char *buf, BrSliceReport *rep) {
    FILE *in = fopen(inPath, "rb");
    if (!in) return false;
    FILE *out = fopen(outPaths[0], "wb");
    if (!out) { fclose(in); return false; }

    memset(rep, 0, sizeof *rep);
    for (int p = 0; p < nParts; p++) { rep->firstTick[p] = -1; rep->lastTick[p] = -1; }

    BrSliceLineScan s;
    brSliceLineInit(&s, in, buf);
    int  cur = 0, runIdx = 0;
    long long prevTick = -1;
    bool ok = true;
    char *chunk; size_t clen, avail; bool ls;

    while (ok && brSliceLineNext(&s, &chunk, &clen, &ls, &avail)) {
        if (ls) {
            rep->lines++;
            long long t = brSliceLineTick(kind, chunk, avail);
            if (t >= 0) {
                if (prevTick >= 0 && t < prevTick) runIdx++;
                prevTick = t;
                for (;;) {
                    if (cur + 1 >= nParts) break;
                    bool past;
                    if (cuts) {
                        const BrSliceCut *c = &cuts->cut[cur + 1];
                        past = (runIdx > c->run) || (runIdx == c->run && t >= c->tick);
                    } else {
                        past = (t >= partStartEngine[cur + 1]);
                    }
                    if (!past) break;
                    if (fclose(out) != 0) ok = false;
                    cur++;
                    out = fopen(outPaths[cur], "wb");
                    if (!out) { ok = false; break; }
                }
                if (!ok) break;
                if (rep->firstTick[cur] < 0) { rep->firstTick[cur] = t; rep->firstRun[cur] = runIdx; }
                rep->lastTick[cur] = t;
                rep->lastRun[cur]  = runIdx;
            }
            rep->partLines[cur]++;
        }
        if (fwrite(chunk, 1, clen, out) != clen) { ok = false; break; }
    }

    if (ferror(in)) ok = false;
    fclose(in);
    if (out && fclose(out) != 0) ok = false;

    /* Parts the log never reached still need an (empty) file, so a part
     * directory never looks like it is missing a bot's log. */
    for (int p = cur + 1; p < nParts && ok; p++) {
        FILE *f = fopen(outPaths[p], "wb");
        if (!f) { ok = false; break; }
        fclose(f);
    }
    return ok;
}
