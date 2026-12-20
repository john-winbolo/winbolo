/* SPDX-License-Identifier: GPL-3.0-or-later */
/*********************************************************
 *NAME:          brain_record_merge.c
 *PURPOSE:       Merge a Bot Host's recordings into the server's session
 *               folder (see brain_record_host.h).
 *********************************************************/

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "brain_record.h"
#include "brain_record_host.h"
#include "brain_record_walk.h"
#include "control_event.h"   /* BOT_HOST_REC_FAIL_* */
#include "input_packet.h"
#include "../common/wb_log.h"

/* ---- Small helpers ------------------------------------------------------ */

static void setErr(char *err, size_t errSz, const char *what, const char *path) {
    if (err != NULL && errSz > 0) {
        snprintf(err, errSz, "%s%s%s", what, path ? ": " : "", path ? path : "");
    }
}

static bool pathExists(const char *p) {
    SDL_PathInfo pi;
    return SDL_GetPathInfo(p, &pi);
}

static bool isFile(const char *p) {
    SDL_PathInfo pi;
    return SDL_GetPathInfo(p, &pi) && pi.type == SDL_PATHTYPE_FILE;
}

static bool copyFile(const char *from, const char *to) {
    FILE *in = fopen(from, "rb"), *out;
    char buf[65536];
    size_t n;
    bool ok = true;
    if (in == NULL) return false;
    out = fopen(to, "wb");
    if (out == NULL) { fclose(in); return false; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    }
    if (ferror(in)) ok = false;
    fclose(in);
    if (fclose(out) != 0) ok = false;
    if (!ok) (void)SDL_RemovePath(to);
    return ok;
}

/* Move a file; a copy and remove when a rename cannot do it (another
 * volume). An existing target is replaced. */
static bool moveFile(const char *from, const char *to) {
    if (pathExists(to)) (void)SDL_RemovePath(to);
    if (SDL_RenamePath(from, to)) return true;
    if (!copyFile(from, to)) return false;
    (void)SDL_RemovePath(from);
    return true;
}

/* A rename that waits for a short hold on the file. On Windows a file
 * another program has open (BrainTest's load browser reads each new
 * brainrec.btr; a virus scanner reads each new large file) cannot be
 * renamed until that program closes it, which is often a second or two.
 * Tries for up to BRAINREC_RENAME_TRIES * BRAINREC_RENAME_WAIT_MS. */
#define BRAINREC_RENAME_TRIES   40
#define BRAINREC_RENAME_WAIT_MS 250u
static bool renameWait(const char *from, const char *to) {
    int i;
    for (i = 0; i < BRAINREC_RENAME_TRIES; i++) {
        if (SDL_RenamePath(from, to)) return true;
        /* Nothing to rename: no wait helps. */
        if (!pathExists(from)) return false;
        if (i + 1 < BRAINREC_RENAME_TRIES) SDL_Delay(BRAINREC_RENAME_WAIT_MS);
    }
    return false;
}

/* Replace dst with src: dst goes to dst.bak first, so a failure keeps it.
 * On a failure, SDL_GetError() says why. */
static bool replaceFile(const char *src, const char *dst) {
    char bak[1100];
    snprintf(bak, sizeof bak, "%s.bak", dst);
    if (pathExists(bak)) (void)SDL_RemovePath(bak);
    if (pathExists(dst) && !renameWait(dst, bak)) return false;
    if (!renameWait(src, dst)) {
        if (pathExists(bak)) (void)SDL_RenamePath(bak, dst);
        return false;
    }
    if (pathExists(bak)) (void)SDL_RemovePath(bak);
    return true;
}

/* ---- Legend --------------------------------------------------------------- */

static char *dupStr(const char *s) {
    size_t n = strlen(s);
    char *d = (char *)malloc(n + 1);
    if (d) memcpy(d, s, n + 1);
    return d;
}

static bool jsonObjectEmpty(const char *s) {
    if (s == NULL || *s != '{') return true;
    s++;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    return *s == '}';
}

char *brainRecLegendAddSlot(const char *legend, int slot, const char *slotLegend) {
    const char *base = (legend != NULL && legend[0] == '{') ? legend : "{}";
    char key[24];
    const char *slots, *last;
    char *out;
    size_t cap;

    /* The slot legend comes from an uploaded file: refuse one that is not
     * a closed object, so the copies below never run past the text. */
    if (slotLegend == NULL || slotLegend[0] != '{' ||
        strrchr(slotLegend, '}') == NULL) {
        return dupStr(base);
    }
    snprintf(key, sizeof key, "\"%d\":{", slot);
    cap = strlen(base) + strlen(slotLegend) * 2 + 64;
    out = (char *)malloc(cap);
    if (out == NULL) return NULL;

    slots = strstr(base, "\"slots\":{");
    if (slots != NULL) {
        const char *body = slots + 9;
        size_t head = (size_t)(body - base);
        if (strstr(body, key) != NULL) {
            free(out);
            return dupStr(base);
        }
        memcpy(out, base, head);
        snprintf(out + head, cap - head, "\"%d\":%s%s%s", slot, slotLegend,
                 *body == '}' ? "" : ",", body);
        return out;
    }

    /* No slots object yet. An empty global legend takes the slot's. */
    if (jsonObjectEmpty(base)) {
        size_t sl;
        last = strrchr(slotLegend, '}');
        if (last == NULL) {
            free(out);
            return dupStr(base);
        }
        sl = (size_t)(last - slotLegend);
        memcpy(out, slotLegend, sl);
        snprintf(out + sl, cap - sl, "%s\"slots\":{\"%d\":%s}}",
                 jsonObjectEmpty(slotLegend) ? "" : ",", slot, slotLegend);
        return out;
    }
    last = strrchr(base, '}');
    if (last == NULL) {
        free(out);
        return dupStr(base);
    }
    {
        size_t bl = (size_t)(last - base);
        memcpy(out, base, bl);
        snprintf(out + bl, cap - bl, ",\"slots\":{\"%d\":%s}}", slot, slotLegend);
    }
    return out;
}

/* ---- Frame copy ----------------------------------------------------------- */

typedef struct {
    BrainRecIn   *file;
    BrainRecBuf  *frame;  /* every byte read or skipped is kept here */
} CaptureCtx;

static size_t capRead(void *ctx, void *dst, size_t len) {
    CaptureCtx *c = (CaptureCtx *)ctx;
    uint8_t *d = (uint8_t *)dst;
    size_t total = 0;
    /* Read until len bytes or the end: a container may return less. */
    while (total < len) {
        size_t got = brainRecInRead(c->file, d + total, len - total);
        if (got == 0) break;
        total += got;
    }
    if (total > 0) brainRecBufPut(c->frame, dst, total);
    return total;
}

static bool capSkip(void *ctx, size_t len) {
    CaptureCtx *c = (CaptureCtx *)ctx;
    BrainRecBuf *b = c->frame;
    if (len == 0) return true;
    if (b->len + len > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        uint8_t *d;
        while (cap < b->len + len) cap *= 2;
        d = (uint8_t *)realloc(b->data, cap);
        if (d == NULL) return false;
        b->data = d;
        b->cap = cap;
    }
    if (!hostRecReadExact(c->file, b->data + b->len, len)) return false;
    b->len += len;
    return true;
}

typedef struct {
    size_t   botsStart;            /* offset of the first bot's slot byte */
    int      bots;
    size_t   bodyOff[MAX_TANKS * 2];
    size_t   bodyLen[MAX_TANKS * 2];
    uint8_t  slot[MAX_TANKS * 2];
    size_t   tailStart;
} FrameLayout;

/* Find the per-bot entries of one whole frame already in memory. */
static bool frameLocate(const uint8_t *f, size_t len, FrameLayout *out) {
    size_t pos = 8;
    uint8_t n, kf;
    int b;
    memset(out, 0, sizeof(*out));
#define NEED(x) do { if ((size_t)(x) > len - pos) return false; } while (0)
    NEED(1); n = f[pos++]; NEED((size_t)n * sizeof(TankSnapshot)); pos += (size_t)n * sizeof(TankSnapshot);
    NEED(1); n = f[pos++]; NEED((size_t)n * sizeof(ShellSnapshot)); pos += (size_t)n * sizeof(ShellSnapshot);
    NEED(1); n = f[pos++]; NEED((size_t)n * sizeof(BaseSnapshot)); pos += (size_t)n * sizeof(BaseSnapshot);
    NEED(1); n = f[pos++]; NEED((size_t)n * sizeof(PillSnapshot)); pos += (size_t)n * sizeof(PillSnapshot);
    NEED(1); kf = f[pos++];
    if (kf) {
        NEED((size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
        pos += (size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
    } else {
        uint32_t nd;
        NEED(4); memcpy(&nd, f + pos, 4); pos += 4;
        NEED((size_t)nd * 5); pos += (size_t)nd * 5;
    }
    NEED(1); n = f[pos++];
    if (n > MAX_TANKS * 2) return false;
    out->botsStart = pos;
    out->bots = n;
    for (b = 0; b < n; b++) {
        size_t bl;
        NEED(1);
        out->slot[b] = f[pos++];
        bl = brainRecBodyMeasure(f + pos, len - pos);
        if (bl == 0) return false;
        out->bodyOff[b] = pos;
        out->bodyLen[b] = bl;
        pos += bl;
    }
    out->tailStart = pos;
#undef NEED
    return true;
}

/* One host file being read alongside the .btr. */
typedef struct {
    HostRecReader rd;
    bool        open;     /* a readable host file with a place in byKey */
    bool        started;  /* its reader was opened for its first entry */
    bool        unreadable; /* it could not be opened then: counted as
                             * skipped, not as unused */
    bool        passed;   /* the bot moved to a later place: no entry uses
                           * this stream again */
    bool        rdOpen;   /* its reader is open now */
    const char *path;
    uint8_t     slot;     /* from its header, kept while the reader is shut */
    uint16_t    gen;
    bool        eof;
    BrainRecBuf cur, peek;
    uint32_t    curSeq, peekSeq;
    bool        haveCur, havePeek;
    bool        curUsed;
    bool        peekUsed; /* the first record, used one think early */
    uint32_t    fills;    /* markers this stream filled */
} HostStream;

/* The stream gives no more records: its reader (the file and the zstd
 * window) is closed. cur and peek stay, as a later entry may still use
 * them. openCount: the readers open now. */
static void hsEnd(HostStream *h, int *openCount) {
    h->eof = true;
    if (h->rdOpen) {
        hostRecReaderClose(&h->rd);
        h->rdOpen = false;
        (*openCount)--;
    }
    /* No record waits: its buffer (up to a whole record) is not needed. */
    if (!h->havePeek) brainRecBufFree(&h->peek);
}

static void hsReadPeek(HostStream *h, BrainRecMergeStats *st, int *openCount) {
    int r;
    h->havePeek = false;
    h->peekUsed = false;
    if (h->eof) return;
    r = hostRecReaderNext(&h->rd, &h->peekSeq, NULL, &h->peek);
    if (r == 1) {
        /* The record and its 16-byte head: for the log only. One merge
         * has no limit on the bytes it reads. Recording is on only with
         * -brain-debug, the records compress very well (a measured
         * brainrec.btr of 3 bots over 2.5 minutes was 1.6 MB on disk and
         * 206 MB decompressed), so a limit here cut real recordings
         * short; the upload is limited where it comes in
         * (udp_server_botrec.c). */
        st->hostBytes += (uint64_t)h->peek.len + 16u;
        h->havePeek = true;
        st->hostRecords++;
    } else {
        hsEnd(h, openCount);
    }
}

/* Open the stream's reader for its first entry and read its first record.
 * While HOSTREC_MERGE_MAX_FILES readers are open the stream is not started:
 * a later entry tries again, when another stream has reached its end. A
 * file that cannot be opened now (it changed since it was listed) is
 * counted as not readable. */
static void hsStart(HostStream *h, BrainRecMergeStats *st, int *openCount) {
    if (*openCount >= HOSTREC_MERGE_MAX_FILES) return;
    h->started = true;
    if (!hostRecReaderOpen(&h->rd, h->path)) {
        WB_CONSOLE_WARN(WB_LOG_CAT_LUA,
                        "brain_record_merge: skipped '%s' (not a readable "
                        "host recording)", h->path);
        h->eof = true;
        h->unreadable = true;
        if (st->hostFiles > 0) st->hostFiles--;
        st->hostFilesSkipped++;
        return;
    }
    /* The legend was merged when the file was listed. */
    free(h->rd.legend);
    h->rd.legend = NULL;
    h->rdOpen = true;
    (*openCount)++;
    hsReadPeek(h, st, openCount);
}

/* Move cur forward to the latest record with seq <= target. */
static void hsAdvance(HostStream *h, uint32_t target, BrainRecMergeStats *st,
                      int *openCount) {
    while (h->havePeek && h->peekSeq <= target) {
        BrainRecBuf t = h->cur;
        h->cur = h->peek;
        h->peek = t;
        h->curSeq = h->peekSeq;
        h->haveCur = true;
        h->curUsed = h->peekUsed;
        hsReadPeek(h, st, openCount);
    }
}

/* What a stream can give a marker whose last input is lpi (the stream
 * moved forward to lpi + 1 first): 3 a record at or past lpi, 2 its first
 * record one think ahead, 1 a record a few thinks old, 0 nothing. */
static int hsClass(const HostStream *h, uint32_t lpi) {
    if (h->haveCur && h->curSeq >= lpi) return 3;
    if (!h->haveCur && h->havePeek && h->peekSeq <= lpi + 3u) return 2;
    if (h->haveCur && lpi - h->curSeq <= BRAINREC_MERGE_STALE_MAX) return 1;
    return 0;
}

static bool writeAll(BrainRecOut *f, const void *p, size_t n) {
    return n == 0 || brainRecOutWrite(f, p, n);
}

/* Count the frames of a .btr with the walker; -1 when its preamble is bad. */
static long countFrames(const char *path) {
    BrainRecIn *f = brainRecInOpen(path);
    BrainRecBuf scratch;
    CaptureCtx c;
    BrainRecReader r;
    BrainRecFrameInfo fi;
    long n = 0;
    if (f == NULL) return -1;
    brainRecBufInit(&scratch);
    c.file = f;
    c.frame = &scratch;
    memset(&r, 0, sizeof r);
    r.ctx = &c;
    r.read = capRead;
    r.skip = capSkip;
    if (brainRecWalkPreamble(&r, NULL, NULL) != BRAINREC_WALK_OK) {
        brainRecInClose(f);
        brainRecBufFree(&scratch);
        return -1;
    }
    for (;;) {
        BrainRecWalkStatus s;
        brainRecBufReset(&scratch);
        s = brainRecWalkFrame(&r, &fi);
        if (s != BRAINREC_WALK_OK) {
            if (s == BRAINREC_WALK_BAD) n = -1 - n;   /* damaged after n frames */
            break;
        }
        n++;
    }
    brainRecInClose(f);
    brainRecBufFree(&scratch);
    return n;
}

bool brainRecMergeFiles(const char *btrPath, const char *const *hostFiles,
                        int hostCount, const char *outPath,
                        const char *markerHost,
                        BrainRecMergeStats *st, char *err, size_t errSz) {
    BrainRecMergeStats localSt;
    HostStream *hs = NULL;
    int byKey[MAX_TANKS][16];   /* the streams of each slot: index or -1 */
    BrainRecIn  *in = NULL;
    BrainRecOut *out = NULL;
    BrainRecHeader hdr;
    uint32_t llen = 0;
    char *legend = NULL;
    BrainRecBuf frame, body;
    CaptureCtx cap;
    BrainRecReader rd;
    bool ok = false;
    int openCount = 0;   /* host readers open now */
    int i;

    if (st == NULL) st = &localSt;
    memset(st, 0, sizeof(*st));
    brainRecBufInit(&frame);
    brainRecBufInit(&body);
    memset(byKey, 0xff, sizeof byKey);

    in = brainRecInOpen(btrPath);
    if (in == NULL) { setErr(err, errSz, "cannot open", btrPath); goto done; }
    if (!hostRecReadExact(in, &hdr, sizeof hdr) ||
        !brainRecMagicMatches(&hdr) || !brainRecVersionReadable(&hdr) ||
        !hostRecReadExact(in, &llen, 4) || llen > BRAINREC_MERGE_LEGEND_MAX) {
        setErr(err, errSz, "not a readable brainrec.btr", btrPath);
        goto done;
    }
    legend = (char *)malloc((size_t)llen + 1);
    if (legend == NULL || (llen && !hostRecReadExact(in, legend, llen))) {
        setErr(err, errSz, "legend cut short", btrPath);
        goto done;
    }
    legend[llen] = '\0';

    hs = (HostStream *)calloc((size_t)(hostCount > 0 ? hostCount : 1), sizeof(HostStream));
    if (hs == NULL) { setErr(err, errSz, "out of memory", NULL); goto done; }
    for (i = 0; i < hostCount; i++) {
        HostStream *h = &hs[i];
        int k;
        /* Each file is opened here only for its header and its legend, one
         * at a time, and closed again: hsStart opens it for its records
         * when the .btr first has an entry for it. */
        if (!hostRecReaderOpen(&h->rd, hostFiles[i])) {
            WB_CONSOLE_WARN(WB_LOG_CAT_LUA,
                            "brain_record_merge: skipped '%s' (not a readable "
                            "host recording)", hostFiles[i]);
            st->hostFilesSkipped++;
            continue;
        }
        if (h->rd.hdr.slot >= MAX_TANKS) {
            hostRecReaderClose(&h->rd);
            st->hostFilesSkipped++;
            continue;
        }
        for (k = 0; k < 16; k++) {
            if (byKey[h->rd.hdr.slot][k] < 0) {
                byKey[h->rd.hdr.slot][k] = i;
                break;
            }
        }
        if (k == 16) {
            hostRecReaderClose(&h->rd);
            st->hostFilesSkipped++;
            continue;
        }
        h->open = true;
        h->path = hostFiles[i];
        h->slot = h->rd.hdr.slot;
        h->gen = h->rd.hdr.placeGen;
        st->hostFiles++;
        brainRecBufInit(&h->cur);
        brainRecBufInit(&h->peek);
        if (h->rd.legend != NULL && h->rd.legend[0] == '{') {
            char *nl = brainRecLegendAddSlot(legend, h->rd.hdr.slot, h->rd.legend);
            if (nl != NULL && strlen(nl) > BRAINREC_MERGE_LEGEND_MAX) {
                /* The readers of the merged file refuse a larger legend. */
                WB_CONSOLE_INFO(WB_LOG_CAT_LUA,
                                "brain_record_merge: the legend of '%s' is "
                                "left out (the merged legend would pass %u "
                                "bytes)", hostFiles[i],
                                (unsigned)BRAINREC_MERGE_LEGEND_MAX);
                st->legendsLeftOut++;
                free(nl);
            } else if (nl != NULL) {
                free(legend);
                legend = nl;
            }
        }
        hostRecReaderClose(&h->rd);
    }

    out = brainRecOutOpen(outPath);
    if (out == NULL) { setErr(err, errSz, "cannot write", outPath); goto done; }
    llen = (uint32_t)strlen(legend);
    if (!writeAll(out, &hdr, sizeof hdr) || !writeAll(out, &llen, 4) ||
        !writeAll(out, legend, llen)) {
        setErr(err, errSz, "write failed", outPath);
        goto done;
    }

    cap.file = in;
    cap.frame = &frame;
    memset(&rd, 0, sizeof rd);
    rd.ctx = &cap;
    rd.read = capRead;
    rd.skip = capSkip;
    rd.version = hdr.version;

    for (;;) {
        BrainRecFrameInfo fi;
        FrameLayout lay;
        BrainRecWalkStatus ws;
        int b;

        brainRecBufReset(&frame);
        ws = brainRecWalkFrame(&rd, &fi);
        if (ws == BRAINREC_WALK_EOF) {
            /* A read or decompression error between two frames gives no
             * bytes, as the end of the file does: tell them apart, so a
             * damaged .btr is not replaced by a shorter copy. */
            if (brainRecInError(in)) {
                setErr(err, errSz, "read error before the end", btrPath);
                goto done;
            }
            break;
        }
        if (ws == BRAINREC_WALK_BAD) {
            /* The server was stopped mid-frame: the file ends there, with
             * no read error, and the whole frames are kept. Any other bad
             * frame (a read error, or bytes after it) is damage, and the
             * merge fails, so the .btr is not replaced by a shorter copy. */
            uint8_t more;
            if (brainRecInError(in) || brainRecInRead(in, &more, 1) != 0 ||
                brainRecInError(in)) {
                setErr(err, errSz, "damaged frame before the end", btrPath);
                goto done;
            }
            if (frame.len > 0) {
                WB_CONSOLE_WARN(WB_LOG_CAT_LUA,
                                "brain_record_merge: '%s' ends inside a "
                                "frame; %u whole frames kept", btrPath,
                                (unsigned)st->frames);
            }
            break;
        }
        if (frame.failed || !frameLocate(frame.data, frame.len, &lay)) {
            setErr(err, errSz, "frame layout not understood", btrPath);
            goto done;
        }
        st->frames++;
        /* A new zstd block at each map keyframe, as the recorder and the
         * splitter do, so the merged file has the same seek points. */
        if (fi.mapKeyframe && !brainRecOutNewBlock(out)) goto writeFail;
        if (!writeAll(out, frame.data, lay.botsStart)) goto writeFail;
        for (b = 0; b < lay.bots; b++) {
            const uint8_t *bp = frame.data + lay.bodyOff[b];
            size_t bl = lay.bodyLen[b];
            uint16_t gen;
            uint32_t lpi;
            uint8_t slot = lay.slot[b];
            if (!writeAll(out, &slot, 1)) goto writeFail;
            char mhost[32];
            mhost[0] = '\0';
            /* markerHost NULL: the console's merge of a folder, any host.
             * An empty name is a name too (a player with none): it fills
             * only the entries the server marked with an empty name. */
            if (brainRecBodyIsHosted(bp, bl, &gen, &lpi, mhost) &&
                markerHost != NULL &&
                strncmp(mhost, markerHost, sizeof mhost - 1) != 0) {
                /* Another host's bot: its own upload fills it. */
                st->markers++;
                st->otherHost++;
            } else if (brainRecBodyIsHosted(bp, bl, &gen, &lpi, NULL)) {
                HostStream *h = NULL;
                int k, cls = 0;
                st->markers++;
                /* A (slot, gen) can have more than one stream: the host
                 * writes a new part when the brain is built again. Each
                 * part moves forward, and the one with the best record
                 * fills the marker. */
                if (slot < MAX_TANKS) {
                    for (k = 0; k < 16 && byKey[slot][k] >= 0; k++) {
                        HostStream *c = &hs[byKey[slot][k]];
                        int cc;
                        if (!c->open) continue;
                        if (c->gen != gen) {
                            /* The bot is at another place now. A place's
                             * number only rises, so a started stream of
                             * another place gives nothing more: close its
                             * file. */
                            if (c->started && !c->passed) {
                                c->passed = true;
                                c->havePeek = false;
                                c->haveCur = false;
                                hsEnd(c, &openCount);
                                brainRecBufFree(&c->cur);
                                brainRecBufFree(&c->peek);
                            }
                            continue;
                        }
                        if (!c->started) hsStart(c, st, &openCount);
                        if (!c->started) continue;   /* too many open */
                        hsAdvance(c, lpi + 1, st, &openCount);
                        cc = hsClass(c, lpi);
                        if (cc > cls ||
                            (cc == cls && cc != 2 && cc > 0 &&
                             c->curSeq > h->curSeq)) {
                            h = c;
                            cls = cc;
                        }
                    }
                }
                if (h != NULL) {
                    const BrainRecBuf *use = NULL;
                    bool reused = false;
                    if (cls == 3) {
                        use = &h->cur; reused = h->curUsed; h->curUsed = true;
                        st->filled++;
                    } else if (cls == 1) {
                        use = &h->cur; reused = h->curUsed; h->curUsed = true;
                        st->stale++;
                    } else if (cls == 2) {
                        /* The first record is one think ahead. */
                        use = &h->peek; reused = h->peekUsed;
                        h->peekUsed = true;
                        st->filled++;
                    }
                    if (use != NULL) {
                        h->fills++;
                        if (reused) {
                            /* One pool sample per think, as in-process. */
                            brainRecBufReset(&body);
                            brainRecBufPut(&body, use->data, use->len);
                            if (body.failed) goto writeFail;
                            body.len = brainRecBodyDropPool(body.data, body.len);
                            bp = body.data; bl = body.len;
                        } else {
                            bp = use->data; bl = use->len;
                        }
                    } else {
                        st->missing++;
                    }
                } else {
                    st->missing++;
                }
            }
            if (!writeAll(out, bp, bl)) goto writeFail;
        }
        if (!writeAll(out, frame.data + lay.tailStart, frame.len - lay.tailStart)) {
            goto writeFail;
        }
    }

    for (i = 0; i < hostCount; i++) {
        if (hs[i].open && !hs[i].unreadable && hs[i].fills == 0) {
            st->hostFilesUnused++;
        }
    }
    if (!brainRecOutClose(out)) { out = NULL; goto writeFail; }
    out = NULL;
    {
        long n = countFrames(outPath);
        if (n != (long)st->frames) {
            setErr(err, errSz, "merged file failed the frame check", outPath);
            goto done;
        }
    }
    ok = true;
    goto done;

writeFail:
    setErr(err, errSz, "write failed", outPath);
done:
    (void)brainRecOutClose(out);
    brainRecInClose(in);
    if (!ok && outPath != NULL) (void)SDL_RemovePath(outPath);
    if (hs != NULL) {
        for (i = 0; i < hostCount; i++) {
            if (!hs[i].open) continue;
            if (hs[i].rdOpen) hostRecReaderClose(&hs[i].rd);
            brainRecBufFree(&hs[i].cur);
            brainRecBufFree(&hs[i].peek);
        }
        free(hs);
    }
    free(legend);
    brainRecBufFree(&frame);
    brainRecBufFree(&body);
    return ok;
}

/* ---- print2 logs ---------------------------------------------------------- */

typedef struct {
    BrainRecIn *f;       /* reads plain, gzip and zstd */
    char  *buf;          /* decompressed bytes not yet split into lines */
    size_t bufLen;
    size_t bufPos;
    bool   eof;
    char  *line;
    size_t cap;
    size_t len;
    bool   have;
    bool   failed;   /* out of memory, or a line or file past its limit */
    bool   tooLong;  /* a line past BRAINREC_PRINT2_LINE_MAX */
    uint64_t readBytes;   /* bytes read so far, after decompression */
    uint64_t maxBytes;    /* the most this file may give; 0: no limit */
    bool   tooBig;        /* readBytes went past maxBytes */
} LineIn;

#define LINEIN_BUF (1u << 16)

static bool lineNext(LineIn *in) {
    in->len = 0;
    in->have = false;
    for (;;) {
        if (in->bufPos == in->bufLen) {
            if (in->eof) {
                in->have = in->len > 0;
                return in->have;
            }
            if (in->buf == NULL) {
                in->buf = (char *)malloc(LINEIN_BUF);
                if (in->buf == NULL) {
                    in->failed = true;
                    return false;
                }
            }
            in->bufLen = brainRecInRead(in->f, in->buf, LINEIN_BUF);
            in->bufPos = 0;
            if (in->bufLen < LINEIN_BUF) in->eof = true;
            in->readBytes += in->bufLen;
            if (in->maxBytes != 0 && in->readBytes > in->maxBytes) {
                in->failed = true;
                in->tooBig = true;
                in->len = 0;
                return false;
            }
            continue;
        }
        const char *p = in->buf + in->bufPos;
        size_t avail = in->bufLen - in->bufPos;
        const char *nl = (const char *)memchr(p, '\n', avail);
        size_t take = nl ? (size_t)(nl - p) + 1 : avail;
        if (take > BRAINREC_PRINT2_LINE_MAX - in->len) {
            in->failed = true;
            in->tooLong = true;
            in->len = 0;
            return false;
        }
        if (in->cap - in->len < take + 1) {
            size_t cap = in->cap ? in->cap : 8192;
            while (cap - in->len < take + 1) cap *= 2;
            char *d = (char *)realloc(in->line, cap);
            if (d == NULL) {
                in->failed = true;
                in->len = 0;
                return false;
            }
            in->line = d;
            in->cap = cap;
        }
        memcpy(in->line + in->len, p, take);
        in->len += take;
        in->line[in->len] = '\0';
        in->bufPos += take;
        if (nl) {
            in->have = true;
            return true;
        }
    }
}

static bool isTickLine(const LineIn *in, long long *tick) {
    if (!in->have || in->len < 11 || strncmp(in->line, "===TICK ", 8) != 0) {
        return false;
    }
    *tick = strtoll(in->line + 8, NULL, 10);
    return true;
}

typedef struct {
    BrainLogOut *o;
    const char *path;
    uint64_t written;     /* bytes given to o, before its compression */
    uint64_t nextCheck;   /* ask s_goOn again at this many */
    bool   stopped;       /* s_goOn said no */
} LineOut;

/* Asked each BRAINREC_PRINT2_CHECK_BYTES a print2 merge writes. */
static BrainRecMergeGoOnFn s_goOn = NULL;

void brainRecMergeSetGoOn(BrainRecMergeGoOnFn fn) {
    s_goOn = fn;
}

static bool lineWrite(LineOut *out, const char *p, size_t n) {
    if (n == 0) return true;
    if (!brainLogOutWrite(out->o, p, n)) return false;
    out->written += n;
    if (out->written >= out->nextCheck) {
        out->nextCheck = out->written + BRAINREC_PRINT2_CHECK_BYTES;
        if (s_goOn != NULL && !s_goOn(out->path)) {
            out->stopped = true;
            return false;
        }
    }
    return true;
}

/* Copy lines from in to out until the next tick line (left in in). */
static bool copyUntilTick(LineIn *in, LineOut *out, bool includeCurrent) {
    long long t;
    if (includeCurrent && in->have) {
        if (!lineWrite(out, in->line, in->len)) return false;
        lineNext(in);
    }
    while (in->have && !isTickLine(in, &t)) {
        if (!lineWrite(out, in->line, in->len)) return false;
        lineNext(in);
    }
    return true;
}

/* The most text the host's file at path may unpack to. */
static uint64_t print2HostMax(const char *path) {
    SDL_PathInfo pi;
    if (!SDL_GetPathInfo(path, &pi)) return BRAINREC_PRINT2_HOST_SLACK;
    return (uint64_t)pi.size * BRAINREC_PRINT2_HOST_RATIO +
           BRAINREC_PRINT2_HOST_SLACK;
}

bool brainRecPrint2HostWithinLimit(const char *path) {
    LineIn in;
    bool ok;
    memset(&in, 0, sizeof in);
    in.f = brainRecInOpen(path);
    if (in.f == NULL) return false;
    in.maxBytes = print2HostMax(path);
    lineNext(&in);
    while (in.have) lineNext(&in);
    ok = !in.failed && !in.tooBig && !in.tooLong && !brainRecInError(in.f);
    brainRecInClose(in.f);
    free(in.buf);
    free(in.line);
    return ok;
}

bool brainRecMergePrint2(const char *a, const char *b, const char *outPath,
                         BrainLogFormat outFmt) {
    LineIn ia, ib;
    LineOut out;
    bool ok = true;
    memset(&ia, 0, sizeof ia);
    memset(&ib, 0, sizeof ib);
    memset(&out, 0, sizeof out);
    ia.f = brainRecInOpen(a);
    ib.f = brainRecInOpen(b);
    out.path = outPath;
    out.nextCheck = BRAINREC_PRINT2_CHECK_BYTES;
    {
        /* b is the file a host sent. Its text may be at most
         * BRAINREC_PRINT2_HOST_RATIO times its size on disk (and a little
         * more for a very small file), so a small compressed file cannot
         * be made to fill the disk or hold the merge for hours. */
        ib.maxBytes = print2HostMax(b);
    }
    /* The text size is not known before reading, so zstd keeps its full
     * window. */
    if (ia.f != NULL && ib.f != NULL) out.o = brainLogOutOpen(outPath, outFmt, 0);
    if (ia.f == NULL || ib.f == NULL || out.o == NULL) {
        ok = false;
        goto done;
    }
    lineNext(&ia);
    lineNext(&ib);
    /* Lines before the first block: a's, then b's. */
    ok = copyUntilTick(&ia, &out, false) && copyUntilTick(&ib, &out, false);
    while (ok && !ia.failed && !ib.failed && (ia.have || ib.have)) {
        long long ta = 0, tb = 0;
        bool ha = isTickLine(&ia, &ta), hb = isTickLine(&ib, &tb);
        if (ha && (!hb || ta <= tb)) ok = copyUntilTick(&ia, &out, true);
        else if (hb) ok = copyUntilTick(&ib, &out, true);
        else break;
    }
    if (ia.f && brainRecInError(ia.f)) ok = false;
    if (ib.f && brainRecInError(ib.f)) ok = false;
    if (ia.failed || ib.failed) ok = false;
    if (ib.tooBig) {
        WB_CONSOLE_WARN(WB_LOG_CAT_LUA,
                        "brain_record_merge: %s unpacks to more than %u "
                        "times its size; the merge of that log stopped", b,
                        (unsigned)BRAINREC_PRINT2_HOST_RATIO);
    }
    if (out.stopped) {
        WB_CONSOLE_WARN(WB_LOG_CAT_LUA,
                        "brain_record_merge: the merge of %s stopped: the "
                        "disk is too full", b);
    }
    if (ia.tooLong || ib.tooLong) {
        WB_CONSOLE_WARN(WB_LOG_CAT_LUA,
                        "brain_record_merge: %s has a line longer than %u "
                        "bytes; the merge of that log stopped",
                        ia.tooLong ? a : b, (unsigned)BRAINREC_PRINT2_LINE_MAX);
    }
done:
    if (ia.f) brainRecInClose(ia.f);
    if (ib.f) brainRecInClose(ib.f);
    if (out.o && !brainLogOutClose(out.o)) ok = false;
    free(ia.buf);
    free(ib.buf);
    free(ia.line);
    free(ib.line);
    if (!ok) (void)SDL_RemovePath(outPath);
    return ok;
}

/* ---- Folder merge --------------------------------------------------------- */

static void logLine(BrainRecMergeLogFn log, void *ctx, const char *fmt, ...) {
    char line[1400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (log != NULL) log(ctx, line);
    else WB_CONSOLE_INFO(WB_LOG_CAT_LUA, "%s", line);
}

static bool endsWith(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

/* The uploaded names a session folder takes besides the .hbr files: a
 * host's print2_bot*.log: plain, gzip (older hosts) or zstd. */
static bool hostLogNameOk(const char *name) {
    return strncmp(name, "print2_bot", 10) == 0 &&
           (endsWith(name, ".log") || endsWith(name, ".log.gz") ||
            endsWith(name, ".log.zst"));
}

/* Keep an uploaded file as it came: move it to
 * <session>/bothost_raw/<host>_<name>, replacing an older copy. */
static bool keepRaw(const char *sessionDir, const char *hn, const char *src) {
    char dir[1100], dst[1400];
    const char *base = strrchr(src, '/');
    base = base ? base + 1 : src;
    snprintf(dir, sizeof dir, "%s/%s", sessionDir, BRAINREC_HOST_RAW_DIR);
    if (!pathExists(dir) && !SDL_CreateDirectory(dir)) return false;
    snprintf(dst, sizeof dst, "%s/%s_%s", dir, hn, base);
    return moveFile(src, dst);
}

uint8_t brainRecMergeVerdict(bool ok, const BrainRecMergeStats *st) {
    if (st == NULL) return BOT_HOST_REC_FAIL_MERGE;
    if (st->btrMissing) return BOT_HOST_REC_FAIL_NO_BTR;
    if (!ok) return BOT_HOST_REC_FAIL_MERGE;
    if (st->hostFilesSkipped > 0) return BOT_HOST_REC_FAIL_UNREADABLE;
    if (st->hostFilesUnused > 0) return BOT_HOST_REC_FAIL_NO_FILL;
    return BOT_HOST_REC_FAIL_NONE;
}

uint8_t brainRecMergeAckState(uint8_t reason) {
    /* NO_FILL: every host file was read and the merged file was written,
     * but a file found no entry to fill. The same files against the same
     * brainrec.btr give the same answer each time (the usual case: the
     * block was merged before, and the host sends it again because it did
     * not get that ACK), so sending them again never helps. The files are
     * kept in bothost_raw/, so the host marks the block uploaded. */
    if (reason == BOT_HOST_REC_FAIL_NONE || reason == BOT_HOST_REC_FAIL_NO_FILL) {
        return BOT_HOST_REC_ACK_MERGED;
    }
    return BOT_HOST_REC_ACK_FAILED;
}

const char *brainRecMergeFailText(uint8_t reason) {
    switch (reason) {
        case BOT_HOST_REC_FAIL_NONE:       return "merged";
        case BOT_HOST_REC_FAIL_BROKEN:     return "the upload came in broken";
        case BOT_HOST_REC_FAIL_NO_SESSION: return "the server has no such "
                                                  "finished session folder";
        case BOT_HOST_REC_FAIL_NO_THREAD:  return "the merge could not start";
        case BOT_HOST_REC_FAIL_MERGE:      return "the merge stopped on an "
                                                  "error";
        case BOT_HOST_REC_FAIL_NO_BTR:     return "the session has no "
                                                  "brainrec.btr";
        case BOT_HOST_REC_FAIL_UNREADABLE: return "a host file could not be "
                                                  "read";
        case BOT_HOST_REC_FAIL_NO_FILL:    return "a host file filled no "
                                                  "entry";
        default:                           return "unknown reason";
    }
}

static bool mergeDirLocked(const char *sessionDir, const char *hostDir,
                           const char *hostName, const char *markerHost,
                           BrainRecMergeStats *st,
                           BrainRecMergeLogFn log, void *logCtx);

bool brainRecMergeDir(const char *sessionDir, const char *hostDir,
                      const char *hostName, const char *markerHost,
                      BrainRecMergeStats *st,
                      BrainRecMergeLogFn log, void *logCtx) {
    /* The recorder's log compression of this folder ends first, and does
     * not start until the merge is done. */
    bool locked = brainRecordDirLock(sessionDir);
    bool ok = mergeDirLocked(sessionDir, hostDir, hostName, markerHost, st,
                             log, logCtx);
    if (locked) brainRecordDirUnlock(sessionDir);
    return ok;
}

static bool mergeDirLocked(const char *sessionDir, const char *hostDir,
                           const char *hostName, const char *markerHost,
                           BrainRecMergeStats *st,
                           BrainRecMergeLogFn log, void *logCtx) {
    char **entries;
    int n = 0, e, nh = 0;
    char **hbr = NULL;
    bool allOk = true;
    char btr[1100];
    BrainRecMergeStats localSt;
    const char *hn = (hostName != NULL && hostName[0]) ? hostName : "host";

    if (st == NULL) st = &localSt;
    memset(st, 0, sizeof(*st));
    entries = SDL_GlobDirectory(hostDir, "*", 0, &n);
    if (entries == NULL) {
        logLine(log, logCtx, "brain_record_merge: cannot list %s", hostDir);
        return false;
    }
    hbr = (char **)calloc((size_t)(n > 0 ? n : 1), sizeof(char *));
    if (hbr == NULL) { SDL_free(entries); return false; }

    for (e = 0; e < n; e++) {
        const char *name = entries[e];
        char src[1100], dst[1100];
        if (name[0] == '.' || strchr(name, '/') || strchr(name, '\\')) continue;
        snprintf(src, sizeof src, "%s/%s", hostDir, name);
        if (!isFile(src)) continue;
        if (endsWith(name, HOSTREC_EXT)) {
            size_t l = strlen(src) + 1;
            hbr[nh] = (char *)malloc(l);
            if (hbr[nh]) { memcpy(hbr[nh], src, l); nh++; }
            continue;
        }
        if (!hostLogNameOk(name)) {
            /* Any other name could put a file the session reads (such as
             * a brainrec.btr) into the session folder. Keep it only as a
             * raw copy, named after the host, which the session never
             * reads (GoalHunter's optimize.log, astar.log, *.jsonl). */
            if (!keepRaw(sessionDir, hn, src)) {
                logLine(log, logCtx, "brain_record_merge: %s is not a host "
                        "recording or a print2_bot log, and cannot be kept "
                        "in %s", src, BRAINREC_HOST_RAW_DIR);
                (void)SDL_RemovePath(src);
            }
            continue;
        }
        {
            /* A log can come as <name>, <name>.gz or <name>.zst (hosts
             * compress their finished logs, the server compresses its own
             * when the next block opens), so a name clash is checked in
             * every form. */
            char plain[300];
            SDL_strlcpy(plain, name, sizeof plain);
            {
                size_t pl = strlen(plain);
                if (endsWith(plain, BRAINLOG_GZIP_EXT) && pl > 3) plain[pl - 3] = '\0';
                else if (endsWith(plain, BRAINLOG_ZSTD_EXT) && pl > 4) plain[pl - 4] = '\0';
            }
            snprintf(dst, sizeof dst, "%s/%s", sessionDir, plain);
            if (!pathExists(dst)) {
                snprintf(dst, sizeof dst, "%s/%s%s", sessionDir, plain, BRAINLOG_ZSTD_EXT);
            }
            if (!pathExists(dst)) {
                snprintf(dst, sizeof dst, "%s/%s%s", sessionDir, plain, BRAINLOG_GZIP_EXT);
            }
            bool isPrint2 = strncmp(plain, "print2_bot", 10) == 0 &&
                            endsWith(plain, ".log");
            /* A host's print2 log becomes the bot's log, and a later
             * upload of the block is merged into it with no limit on this
             * side. So it is checked now, as a merged one is: a small
             * compressed file that unpacks to very much text never takes
             * the log's name. */
            bool tooBig = isPrint2 && !pathExists(dst) &&
                          !brainRecPrint2HostWithinLimit(src);
            if (tooBig) {
                logLine(log, logCtx, "brain_record_merge: %s unpacks to more "
                        "than %u times its size, or cannot be read; it is not "
                        "the bot's log", src,
                        (unsigned)BRAINREC_PRINT2_HOST_RATIO);
                allOk = false;
            } else if (!pathExists(dst)) {
                snprintf(dst, sizeof dst, "%s/%s", sessionDir, name);
                if (!moveFile(src, dst)) {
                    logLine(log, logCtx, "brain_record_merge: cannot move %s", src);
                    allOk = false;
                }
                continue;
            }
            if (!tooBig && isPrint2) {
                /* The merged log keeps the form of the server's file. */
                char tmp[1200];
                snprintf(tmp, sizeof tmp, "%s.merge.tmp", dst);
                if (brainRecMergePrint2(dst, src, tmp, brainLogFormatOfName(dst)) &&
                    replaceFile(tmp, dst)) {
                    if (!keepRaw(sessionDir, hn, src)) {
                        logLine(log, logCtx, "brain_record_merge: cannot keep "
                                "%s in %s/%s", src, sessionDir,
                                BRAINREC_HOST_RAW_DIR);
                        allOk = false;
                    }
                    logLine(log, logCtx, "brain_record_merge: %s merged by tick", dst);
                    continue;
                }
                (void)SDL_RemovePath(tmp);
                logLine(log, logCtx, "brain_record_merge: %s could not be merged "
                        "by tick; kept beside it", dst);
            }
        }
        snprintf(dst, sizeof dst, "%s/bothost_%s_%s", sessionDir, hn, name);
        if (!moveFile(src, dst)) {
            logLine(log, logCtx, "brain_record_merge: cannot move %s", src);
            allOk = false;
        } else {
            logLine(log, logCtx, "brain_record_merge: %s/%s exists; the host's "
                    "copy is %s", sessionDir, name, dst);
        }
    }
    SDL_free(entries);

    snprintf(btr, sizeof btr, "%s/%s", sessionDir, BRAINREC_FILENAME);
    /* Name each host file and say why one cannot be used: it leaves its
     * bot's entries empty, and the merged file does not say why. */
    for (e = 0; e < nh; e++) {
        HostRecReader t;
        if (hostRecReaderOpen(&t, hbr[e])) {
            logLine(log, logCtx, "brain_record_merge: %s: slot %u, gen %u, "
                    "brainrec v%u", hbr[e], (unsigned)t.hdr.slot,
                    (unsigned)t.hdr.placeGen, (unsigned)t.hdr.brainrecVersion);
            hostRecReaderClose(&t);
        } else {
            logLine(log, logCtx, "brain_record_merge: %s is not a readable "
                    "host recording (header: version %u, brainrec v%u; this "
                    "server reads brainrec v%u and up)", hbr[e],
                    (unsigned)t.hdr.version, (unsigned)t.hdr.brainrecVersion,
                    (unsigned)BRAINREC_VERSION_MIN_READ);
        }
    }
    if (nh > 0) {
        bool merged = false;
        if (isFile(btr)) {
            char tmp[1200], err[512];
            snprintf(tmp, sizeof tmp, "%s.merge.tmp", btr);
            err[0] = '\0';
            bool built = brainRecMergeFiles(btr, (const char *const *)hbr, nh,
                                            tmp, markerHost, st, err,
                                            sizeof err);
            if (built && !replaceFile(tmp, btr)) {
                /* Say why, and leave no half-gigabyte copy behind. */
                snprintf(err, sizeof err, "replace failed: %s",
                         SDL_GetError());
                (void)SDL_RemovePath(tmp);
                built = false;
            }
            if (built) {
                merged = true;
                logLine(log, logCtx, "brain_record_merge: %s: %u host files "
                        "(%u skipped), %u frames, %u hosted entries (%u "
                        "filled, %u a few thinks old, %u with no host "
                        "record)", btr,
                        (unsigned)st->hostFiles,
                        (unsigned)st->hostFilesSkipped, (unsigned)st->frames,
                        (unsigned)st->markers, (unsigned)st->filled,
                        (unsigned)st->stale, (unsigned)st->missing);
            } else {
                logLine(log, logCtx, "brain_record_merge: %s not merged (%s); "
                        "the host files are kept in %s/", btr,
                        err[0] ? err : "merge failed", BRAINREC_HOST_RAW_DIR);
                allOk = false;
            }
        } else {
            st->btrMissing = 1;
            logLine(log, logCtx, "brain_record_merge: %s has no %s; the host "
                    "files are kept in %s/", sessionDir, BRAINREC_FILENAME,
                    BRAINREC_HOST_RAW_DIR);
        }
        /* Merged or not, the host files stay as they came. */
        (void)merged;
        for (e = 0; e < nh; e++) {
            if (!keepRaw(sessionDir, hn, hbr[e])) {
                logLine(log, logCtx, "brain_record_merge: cannot keep %s in "
                        "%s/%s", hbr[e], sessionDir, BRAINREC_HOST_RAW_DIR);
                allOk = false;
            }
        }
    }
    for (e = 0; e < nh; e++) free(hbr[e]);
    free(hbr);
    if (allOk) (void)SDL_RemovePath(hostDir);
    return allOk;
}

/* ---- Folder helpers ------------------------------------------------------- */

void brainRecSafeName(const char *in, char *out, size_t outSz, bool allowDot) {
    size_t i, j = 0;
    if (outSz == 0) return;
    for (i = 0; in != NULL && in[i] != '\0' && j + 1 < outSz; i++) {
        char c = in[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                  (allowDot && c == '.');
        /* No leading dot and no two dots in a row: the result always
         * passes brainRecNameOk. */
        if (c == '.' && (j == 0 || out[j - 1] == '.')) ok = false;
        out[j++] = ok ? c : '_';
    }
    out[j] = '\0';
    if (j == 0 && outSz > 1) { out[0] = '_'; out[1] = '\0'; }
}

static bool pathIsAbsolute(const char *p) {
    if (p[0] == '/' || p[0] == '\\') return true;
    return ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) &&
           p[1] == ':' && (p[2] == '/' || p[2] == '\\');
}

bool brainRecMakeAbsolute(char *path, size_t sz) {
    char tmp[1024], out[1024];
    char *seg[128];
    int nseg = 0, i;
    size_t o = 0;
    char *c, *s, *save = NULL;
    if (path == NULL || path[0] == '\0') return false;
    if (pathIsAbsolute(path)) {
        if (SDL_strlcpy(tmp, path, sizeof tmp) >= sizeof tmp) return false;
    } else {
        char *cwd = SDL_GetCurrentDirectory();   /* ends with a separator */
        int n;
        if (cwd == NULL) return false;
        n = snprintf(tmp, sizeof tmp, "%s%s", cwd, path);
        SDL_free(cwd);
        if (n < 0 || (size_t)n >= sizeof tmp) return false;
    }
    for (c = tmp; *c != '\0'; c++) {
        if (*c == '\\') *c = '/';
    }
    /* The root: "X:" on Windows, "" for a POSIX path. */
    s = tmp;
    if (tmp[1] == ':') {
        out[o++] = tmp[0];
        out[o++] = ':';
        s = tmp + 2;
    }
    for (c = SDL_strtok_r(s, "/", &save); c != NULL; c = SDL_strtok_r(NULL, "/", &save)) {
        if (strcmp(c, ".") == 0) continue;
        if (strcmp(c, "..") == 0) {
            if (nseg > 0) nseg--;
            continue;
        }
        if (nseg == (int)(sizeof seg / sizeof seg[0])) return false;
        seg[nseg++] = c;
    }
    if (nseg == 0) out[o++] = '/';
    for (i = 0; i < nseg; i++) {
        size_t l = strlen(seg[i]);
        if (o + 1 + l + 1 > sizeof out) return false;
        out[o++] = '/';
        memcpy(out + o, seg[i], l);
        o += l;
    }
    out[o] = '\0';
    if (o + 1 > sz) return false;
    memcpy(path, out, o + 1);
    return true;
}

bool brainRecNameOk(const char *s, bool allowDot) {
    size_t i;
    if (s == NULL || s[0] == '\0' || s[0] == '.') return false;
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' ||
              (allowDot && c == '.'))) {
            return false;
        }
    }
    return strstr(s, "..") == NULL;
}

bool brainRecPathUnder(const char *root, const char *path) {
    size_t rl;
    const char *p;
    if (root == NULL || path == NULL || root[0] == '\0') return false;
    rl = strlen(root);
    while (rl > 0 && (root[rl - 1] == '/' || root[rl - 1] == '\\')) rl--;
    if (rl == 0) return false;
#ifdef _WIN32
    if (SDL_strncasecmp(path, root, rl) != 0) return false;
#else
    if (strncmp(path, root, rl) != 0) return false;
#endif
    if (path[rl] != '/' && path[rl] != '\\') return false;
    p = path + rl + 1;
    if (*p == '\0') return false;
    /* No part may be "." or "..", and no part may be empty. */
    while (*p != '\0') {
        size_t n = strcspn(p, "/\\");
        if (n == 0) return false;
        if ((n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) {
            return false;
        }
        p += n;
        if (*p != '\0') p++;
        else break;
    }
    return true;
}

typedef struct {
    const char *dir;
    uint64_t    bytes;
    uint32_t    files;
    bool        ok;
} TreeCtx;

static bool removeTreeIn(const char *dir, uint64_t *bytes, uint32_t *files);

static SDL_EnumerationResult SDLCALL treeEntry(void *userdata,
                                               const char *dirname,
                                               const char *fname) {
    TreeCtx *t = (TreeCtx *)userdata;
    char path[1100];
    SDL_PathInfo pi;
    (void)dirname;
    if (strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) {
        return SDL_ENUM_CONTINUE;
    }
    snprintf(path, sizeof path, "%s/%s", t->dir, fname);
    if (!SDL_GetPathInfo(path, &pi)) { t->ok = false; return SDL_ENUM_CONTINUE; }
    if (pi.type == SDL_PATHTYPE_DIRECTORY) {
        if (!removeTreeIn(path, &t->bytes, &t->files)) t->ok = false;
        return SDL_ENUM_CONTINUE;
    }
    if (SDL_RemovePath(path)) {
        t->bytes += pi.size;
        t->files++;
    } else {
        t->ok = false;
    }
    return SDL_ENUM_CONTINUE;
}

static bool removeTreeIn(const char *dir, uint64_t *bytes, uint32_t *files) {
    TreeCtx t;
    t.dir = dir;
    t.bytes = 0;
    t.files = 0;
    t.ok = true;
    if (!SDL_EnumerateDirectory(dir, treeEntry, &t)) t.ok = false;
    *bytes += t.bytes;
    *files += t.files;
    if (!SDL_RemovePath(dir)) t.ok = false;
    return t.ok;
}

bool brainRecRemoveTree(const char *root, const char *path, uint64_t *bytes,
                        uint32_t *files) {
    uint64_t b = 0;
    uint32_t f = 0;
    SDL_PathInfo pi;
    bool ok;
    if (bytes) *bytes = 0;
    if (files) *files = 0;
    if (!brainRecPathUnder(root, path)) return false;
    if (!SDL_GetPathInfo(path, &pi)) return true;   /* nothing there */
    if (pi.type != SDL_PATHTYPE_DIRECTORY) {
        ok = SDL_RemovePath(path);
        if (ok) { b = pi.size; f = 1; }
    } else {
        ok = removeTreeIn(path, &b, &f);
    }
    if (bytes) *bytes = b;
    if (files) *files = f;
    return ok;
}
