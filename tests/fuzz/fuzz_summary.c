/* Fuzz target — wbvsummary describing a .wbv recording.
 *
 * WinBolo.net runs wbvsummary (src/logviewer/lv_summary.c) on every
 * recording a game server uploads, and anyone can run a game server, so
 * every byte of the .wbv is the sender's. lvSummaryRun checks the zip,
 * loads the log through the log viewer's decoder, plays it to its end
 * reading the decoder's world after each step, and writes summary.json and
 * tracks.json to memory.
 *
 * Input format, the same as fuzz_replay.c's: [u16 big-endian scriptsLen]
 * [scripts.json bytes][log.dat bytes]. scriptsLen is clamped to what follows
 * it, and 0 leaves the member out. The target stores the members in a zip it
 * builds in memory, so the fuzzer mutates the plaintext log, and hands the
 * zip to lvSummaryRun with tracks on and a small event cap, so the cut that
 * keeps the listed events under it runs too. The fuzz_replay corpus seeds it.
 *
 * Two more things the tool reads are the sender's as well, and a fuzz_replay
 * input never holds either. Both are told apart by how a section starts, so
 * every fuzz_replay seed still means what it did:
 *
 *   - the first section starting "WBAT" is stored as attribution.trk in
 *     place of scripts.json. The track is parsed, its ticks are put on the
 *     playback clock, and each record is given to the player in its seat
 *     (trackApply), with the awards and highlights worked out from it;
 *   - the second section starting "BMAPBOLO" is a map file, given to
 *     lvSummaryMapFile (the tool's --map) and not to lvSummaryRun.
 *
 * corpus/summary/ holds seeds of both kinds; tests/fuzz/seed_summary.sh
 * writes them from the committed recordings and maps.
 *
 * The documents must be NUL-terminated at their stated lengths; a result
 * that is not one of the LV_SUMMARY_* codes, or a document without its
 * terminator, aborts, which libFuzzer reports with the input.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "lv_summary.h"
#include "zip.h"

/* Largest input taken, as fuzz_replay. */
#define FUZZ_SUMMARY_MAX_INPUT (1u << 20)

static volatile uint32_t g_sink;

/* The buffer minizip writes the zip into. It grows on demand and takes writes
 * behind the end of what has been written: minizip seeks back to patch each
 * local header with the CRC and sizes once the member's data has gone out. */
typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
    size_t   pos;
    int      oom;
} FuzzZipWriter;

static voidpf ZCALLBACK fzOpen(voidpf opaque, const char *filename, int mode) {
    FuzzZipWriter *w = (FuzzZipWriter *)opaque;
    (void)filename;
    (void)mode;
    w->pos = 0;
    return w;
}

static uLong ZCALLBACK fzWrite(voidpf opaque, voidpf stream, const void *buf,
                               uLong size) {
    FuzzZipWriter *w = (FuzzZipWriter *)stream;
    size_t need;
    (void)opaque;

    if (size == 0) return 0;
    need = w->pos + (size_t)size;
    if (need > w->cap) {
        size_t   cap = w->cap == 0 ? 4096 : w->cap;
        uint8_t *grown;
        while (cap < need) cap *= 2;
        grown = (uint8_t *)realloc(w->data, cap);
        if (grown == NULL) {
            w->oom = 1;
            return 0;
        }
        w->data = grown;
        w->cap  = cap;
    }
    memcpy(w->data + w->pos, buf, (size_t)size);
    w->pos = need;
    if (w->pos > w->size) w->size = w->pos;
    return size;
}

static uLong ZCALLBACK fzRead(voidpf opaque, voidpf stream, void *buf,
                              uLong size) {
    FuzzZipWriter *w = (FuzzZipWriter *)stream;
    size_t avail;
    size_t n;
    (void)opaque;

    avail = w->size > w->pos ? w->size - w->pos : 0;
    n = (size_t)size < avail ? (size_t)size : avail;
    if (n > 0) {
        memcpy(buf, w->data + w->pos, n);
        w->pos += n;
    }
    return (uLong)n;
}

static long ZCALLBACK fzTell(voidpf opaque, voidpf stream) {
    (void)opaque;
    return (long)((FuzzZipWriter *)stream)->pos;
}

static long ZCALLBACK fzSeek(voidpf opaque, voidpf stream, uLong offset,
                             int origin) {
    FuzzZipWriter *w = (FuzzZipWriter *)stream;
    size_t pos;
    (void)opaque;

    switch (origin) {
    case ZLIB_FILEFUNC_SEEK_SET: pos = (size_t)offset; break;
    case ZLIB_FILEFUNC_SEEK_CUR: pos = w->pos + (size_t)offset; break;
    case ZLIB_FILEFUNC_SEEK_END: pos = w->size + (size_t)offset; break;
    default: return -1;
    }
    if (pos > w->size) return -1;
    w->pos = pos;
    return 0;
}

static int ZCALLBACK fzClose(voidpf opaque, voidpf stream) {
    (void)opaque;
    (void)stream;
    return 0;
}

static int ZCALLBACK fzError(voidpf opaque, voidpf stream) {
    (void)opaque;
    return ((FuzzZipWriter *)stream)->oom ? -1 : 0;
}

/* One stored member. */
static int fzAddMember(zipFile zf, const char *name, const uint8_t *bytes,
                       size_t len) {
    zip_fileinfo zi;
    int ok;

    memset(&zi, 0, sizeof(zi));
    if (zipOpenNewFileInZip(zf, name, &zi, NULL, 0, NULL, 0, NULL, 0, 0)
        != ZIP_OK) {
        return 0;
    }
    ok = len == 0 || zipWriteInFileInZip(zf, bytes, (unsigned)len) == ZIP_OK;
    if (zipCloseFileInZip(zf) != ZIP_OK) ok = 0;
    return ok;
}

/* The zip holding log.dat and, when scriptsLen is not 0, the first section
 * as the member named second. The caller owns *out on success. */
static int fzBuildZip(const uint8_t *log, size_t logLen,
                      const char *second,
                      const uint8_t *scripts, size_t scriptsLen,
                      uint8_t **out, size_t *outLen) {
    zlib_filefunc_def ff;
    FuzzZipWriter w;
    zipFile zf;
    int ok;

    memset(&w, 0, sizeof(w));
    ff.zopen_file  = fzOpen;
    ff.zread_file  = fzRead;
    ff.zwrite_file = fzWrite;
    ff.ztell_file  = fzTell;
    ff.zseek_file  = fzSeek;
    ff.zclose_file = fzClose;
    ff.zerror_file = fzError;
    ff.opaque      = &w;

    zf = zipOpen2(NULL, APPEND_STATUS_CREATE, NULL, &ff);
    if (zf == NULL) {
        free(w.data);
        return 0;
    }
    ok = fzAddMember(zf, "log.dat", log, logLen);
    if (ok && scriptsLen > 0) {
        ok = fzAddMember(zf, second, scripts, scriptsLen);
    }
    if (zipClose(zf, NULL) != ZIP_OK || w.oom) ok = 0;
    if (!ok) {
        free(w.data);
        return 0;
    }
    *out    = w.data;
    *outLen = w.size;
    return 1;
}

static void fzCheckDoc(const char *doc, size_t len) {
    if (doc == NULL) return;
    if (doc[len] != '\0' || len == 0 || doc[len - 1] != '\n') abort();
    g_sink += (uint32_t)len + (uint8_t)doc[len / 2];
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    const uint8_t   *scripts;
    const uint8_t   *log;
    size_t           scriptsLen;
    size_t           logLen;
    uint8_t         *zipData = NULL;
    size_t           zipLen = 0;
    LvSummaryOptions opt;
    LvSummaryOutput  out;
    int              rc;
    int              track;

    if (size < 2 || size > FUZZ_SUMMARY_MAX_INPUT) {
        return 0;
    }
    scriptsLen = ((size_t)data[0] << 8) | (size_t)data[1];
    if (scriptsLen > size - 2) {
        scriptsLen = size - 2;
    }
    scripts = data + 2;
    log     = scripts + scriptsLen;
    logLen  = size - 2 - scriptsLen;

    /* A map file: the tool's --map. */
    if (logLen >= 8 && memcmp(log, "BMAPBOLO", 8) == 0) {
        char  *json = NULL;
        size_t jsonLen = 0;
        rc = lvSummaryMapFile(log, logLen, (scriptsLen & 1) != 0, &json, &jsonLen);
        if (rc == LV_SUMMARY_OK) {
            if (json == NULL) abort();
            fzCheckDoc(json, jsonLen);
        } else if ((rc != LV_SUMMARY_ERR_OPEN && rc != LV_SUMMARY_ERR_DECODE) ||
                   json != NULL) {
            /* Not a map, or out of memory; anything else is a bug. */
            abort();
        }
        free(json);
        return 0;
    }

    /* A first section that starts with the track's magic is the track. */
    track = scriptsLen >= 4 && memcmp(scripts, "WBAT", 4) == 0;
    if (!fzBuildZip(log, logLen, track ? "attribution.trk" : "scripts.json",
                    scripts, scriptsLen, &zipData, &zipLen)) {
        return 0;
    }

    memset(&opt, 0, sizeof(opt));
    opt.wantTracks  = true;
    opt.maxEvents   = 64;
    opt.maxInflated = 8u * 1024u * 1024u;
    opt.toolGit     = "fuzz";
    rc = lvSummaryRun(zipData, zipLen, &opt, &out);
    free(zipData);
    if (rc < LV_SUMMARY_OK || rc > LV_SUMMARY_ERR_WRITE) abort();
    if (rc == LV_SUMMARY_OK) {
        if (out.summary == NULL) abort();
        fzCheckDoc(out.summary, out.summaryLen);
        fzCheckDoc(out.tracks, out.tracksLen);
    } else if (out.summary != NULL || out.tracks != NULL) {
        abort();
    }
    lvSummaryOutputFree(&out);
    return 0;
}
