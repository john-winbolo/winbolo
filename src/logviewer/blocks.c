/*
 * $Id$
 *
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

#include <stdlib.h>
#include <string.h>
#include "lv_global.h"
#include "blocks.h"
#include "lv_attribution.h"
#include "scripts_record.h"   /* SCRIPTS_RECORD_MEMBER, SCN_RECORD_TEXT_MAX */
#include "log_heights.h"      /* LOG_HEIGHTS_MEMBER and its length */
#include "unzip.h"
#include "ioapi.h"
#include "lv_utf8_path.h"

/* Initial decompression buffer capacity (256 KB) */
#define LOG_INITIAL_CAPACITY (256 * 1024)

/* Chunk size to decompress at a time (64 KB) */
#define LOG_DECOMPRESS_CHUNK (64 * 1024)

/* Maximum decompressed log size for a file the user opened themselves (512 MB).
 * Generous on purpose: they picked it, and a long session's log is large. */
#define LOG_MAX_SIZE (512 * 1024 * 1024)

/* And for one that arrived over the network — the reel's copy from a game
 * server or from WinBolo.net (128 MB). The zip is capped at a few megabytes
 * before it gets here, but a zip says nothing about what it decompresses to,
 * and 512 MB of it costs the sender almost nothing to ask for. A round log
 * that far exceeds what a real round produces is not one worth playing back,
 * and unlike the file case nobody chose to open this one. */
#define LOG_MAX_SIZE_EMBED (128 * 1024 * 1024)

/* Which of the two this session is held to; set by whichever entry point
 * opened it. */
static size_t logMaxSize = LOG_MAX_SIZE;
/* A ceiling set by lv_blocksSetSizeCap, which takes the place of either of
 * the two above for every log opened after it; 0 when none is set. */
static size_t logSizeCap = 0;
/* Set when log.dat held more than the ceiling: the log stops at the ceiling
 * and the rest of it is never read. */
static bool   logCapHit  = FALSE;

static uint8_t *ownedZipData = NULL;  /* Zip buffer owned by us (from memory load) */
static size_t   ownedZipLen  = 0;     /* Its length */
/* The file the open log was read from; empty when it did not come from one. */
static char     sourcePath[FILENAME_MAX] = "";

static uint8_t *logData     = NULL;  /* Decompressed log data */
static size_t   logSize     = 0;     /* Bytes decompressed so far */
static size_t   logCapacity = 0;     /* Allocated capacity */
static size_t   logPosition = 0;     /* Current read position */
static bool     logEOF      = FALSE; /* No more data to decompress */
static BYTE     blockKey    = 0;     /* XOR decryption key */

static unzFile  logFile = NULL;
static size_t   logExpected = 0;  /* log.dat's size as the zip states it */

/* The scripts.json member's bytes, NUL-terminated, or NULL. */
static char    *scriptsJson    = NULL;
static size_t   scriptsJsonLen = 0;

/* The heights member's bytes, LOG_HEIGHTS_MEMBER_LEN of them, or NULL. */
static BYTE    *mapHeights     = NULL;

/* Grow logData to at least 'needed' bytes. Returns TRUE on success. */
static bool growBuffer(size_t needed) {
  if (needed > logMaxSize) return FALSE;
  if (needed <= logCapacity) return TRUE;
  size_t newCap = logCapacity ? logCapacity : LOG_INITIAL_CAPACITY;
  while (newCap < needed) newCap *= 2;
  if (newCap > logMaxSize) newCap = logMaxSize;
  uint8_t *newData = realloc(logData, newCap);
  if (newData == NULL) return FALSE;
  logData = newData;
  logCapacity = newCap;
  return TRUE;
}

/* Decompress from the zip stream until logSize >= target or EOF. */
static void decompressUpTo(size_t target) {
  if (logFile == NULL) return;  /* no-op in append-fed stream mode */
  while (logSize < target && !logEOF) {
    size_t chunk = LOG_DECOMPRESS_CHUNK;
    if (logSize >= logMaxSize) {
      /* At the ceiling. One byte more says whether log.dat goes on past
         it, whatever size the zip gave it. */
      BYTE next;
      if (unzReadCurrentFile(logFile, &next, 1) > 0) {
        logCapHit = TRUE;
      }
      logEOF = TRUE;
      break;
    }
    if (chunk > logMaxSize - logSize) chunk = logMaxSize - logSize;
    if (!growBuffer(logSize + chunk)) break;
    int got = unzReadCurrentFile(logFile, logData + logSize, (unsigned)chunk);
    if (got <= 0) {
      logEOF = TRUE;
      break;
    }
    logSize += (size_t)got;
  }
}

/* Locate and parse the optional attribution-track member into memory. The
 * member is optional: an old .wbv without it simply leaves the parsed track
 * absent. Reads the whole member into a heap buffer with the same chunked
 * grow-and-read loop used for log.dat, then hands it to the parser (which
 * takes its own copy). Any failure clears the track and returns without
 * disturbing the log load. Must be called with no zip current-file open, and
 * leaves none open. */
static void lv_blocksLoadAttributionTrack(unzFile zf) {
  lvAttributionClear();
  if (zf == NULL) return;
  if (unzLocateFile(zf, ATTRIBUTION_TRACK_MEMBER, 0) != UNZ_OK) return;  /* old .wbv: no track */
  if (unzOpenCurrentFile(zf) != UNZ_OK) return;

  /* A legitimate member is at most the header plus the writer's per-round
   * record cap. Bound the read so a crafted/oversized (e.g. zip-bomb) member
   * can't drive an unbounded allocation, and reject anything larger than the
   * writer could ever have produced. */
  const size_t maxLen = sizeof(AttrTrackHeader) + ATTRIBUTION_TRACK_CAP_BYTES;

  uint8_t *buf = NULL;
  size_t   size = 0, cap = 0;
  bool     ok = TRUE;
  for (;;) {
    /* Read at most one byte past the cap so an over-long member is detected
     * rather than silently truncated into a valid-looking track. */
    size_t want = (maxLen + 1) - size;
    if (want > LOG_DECOMPRESS_CHUNK) want = LOG_DECOMPRESS_CHUNK;
    if (size + want > cap) {
      size_t newCap = cap ? cap * 2 : LOG_DECOMPRESS_CHUNK;
      while (newCap < size + want) newCap *= 2;
      if (newCap > maxLen + 1) newCap = maxLen + 1;
      uint8_t *nb = (uint8_t *)realloc(buf, newCap);
      if (nb == NULL) { ok = FALSE; break; }
      buf = nb;
      cap = newCap;
    }
    int got = unzReadCurrentFile(zf, buf + size, (unsigned)want);
    if (got < 0) { ok = FALSE; break; }
    if (got == 0) break;
    size += (size_t)got;
    if (size > maxLen) { ok = FALSE; break; }  /* larger than the writer's cap */
  }
  unzCloseCurrentFile(zf);
  if (ok && buf != NULL && size > 0) {
    lvAttributionParseMember(buf, size);  /* parser takes its own copy */
  }
  free(buf);
}

static void lv_blocksDropScriptsJson(void) {
  free(scriptsJson);
  scriptsJson    = NULL;
  scriptsJsonLen = 0;
}

/* Locate and keep the optional scripts.json member, which a recording of a
 * round that ran scripts carries. The same bounded grow-and-read loop as the
 * attribution track, capped at the writer's SCN_RECORD_TEXT_MAX and reading
 * one byte past it, so an over-long member is refused rather than cut into
 * something that might parse. Absent, over the cap or unreadable leaves no
 * text and does not disturb the log load. Must be called with no zip
 * current-file open, and leaves none open. */
static void lv_blocksLoadScriptsJson(unzFile zf) {
  lv_blocksDropScriptsJson();
  if (zf == NULL) return;
  if (unzLocateFile(zf, SCRIPTS_RECORD_MEMBER, 0) != UNZ_OK) return;  /* plain round */
  if (unzOpenCurrentFile(zf) != UNZ_OK) return;

  const size_t maxLen = SCN_RECORD_TEXT_MAX;

  char   *buf = NULL;
  size_t  size = 0, cap = 0;
  bool    ok = TRUE;
  for (;;) {
    size_t want = (maxLen + 1) - size;
    if (want > LOG_DECOMPRESS_CHUNK) want = LOG_DECOMPRESS_CHUNK;
    if (size + want > cap) {
      size_t newCap = cap ? cap * 2 : LOG_DECOMPRESS_CHUNK;
      while (newCap < size + want) newCap *= 2;
      if (newCap > maxLen + 1) newCap = maxLen + 1;
      char *nb = (char *)realloc(buf, newCap);
      if (nb == NULL) { ok = FALSE; break; }
      buf = nb;
      cap = newCap;
    }
    int got = unzReadCurrentFile(zf, buf + size, (unsigned)want);
    if (got < 0) { ok = FALSE; break; }
    if (got == 0) break;
    size += (size_t)got;
    if (size > maxLen) { ok = FALSE; break; }  /* larger than the writer's cap */
  }
  unzCloseCurrentFile(zf);
  if (ok && buf != NULL && size > 0) {
    /* Room for the terminator: size is at most maxLen here. */
    char *text = (char *)realloc(buf, size + 1);
    if (text != NULL) {
      text[size]     = '\0';
      scriptsJson    = text;
      scriptsJsonLen = size;
      return;
    }
  }
  free(buf);
}

void lv_blocksSetSizeCap(size_t maxBytes) {
  logSizeCap = maxBytes;
}

bool lv_blocksSizeCapHit(void) {
  return logCapHit;
}

const char *lv_blocksGetScriptsJson(size_t *len) {
  if (len != NULL) *len = scriptsJsonLen;
  return scriptsJson;
}

static void lv_blocksDropHeights(void) {
  free(mapHeights);
  mapHeights = NULL;
}

/* Locate and keep the optional heights member, which a recording of a round
 * on a map with hills carries. It is exactly LOG_HEIGHTS_MEMBER_LEN bytes; a
 * member of any other length, or one that cannot be read, leaves the
 * recording playing flat, as one with no member does. Must be called with no
 * zip current-file open, and leaves none open. */
static void lv_blocksLoadHeights(unzFile zf) {
  BYTE  *buf;
  size_t size = 0;
  BYTE   extra;
  bool   ok = TRUE;

  lv_blocksDropHeights();
#ifndef WINBOLO_HEIGHTS
  /* This build draws every recording flat: the member is left unread, so
     lv_blocksGetHeights answers NULL as it does for a flat map. */
  (void)zf;
  (void)buf;
  (void)size;
  (void)extra;
  (void)ok;
#else
  if (zf == NULL) return;
  if (unzLocateFile(zf, LOG_HEIGHTS_MEMBER, 0) != UNZ_OK) return;  /* flat map */
  if (unzOpenCurrentFile(zf) != UNZ_OK) return;
  buf = (BYTE *)malloc(LOG_HEIGHTS_MEMBER_LEN);
  while (buf != NULL && size < LOG_HEIGHTS_MEMBER_LEN) {
    int got = unzReadCurrentFile(zf, buf + size,
                                 (unsigned)(LOG_HEIGHTS_MEMBER_LEN - size));
    if (got <= 0) { ok = FALSE; break; }
    size += (size_t)got;
  }
  /* Nothing may follow the last square. */
  if (buf != NULL && ok && unzReadCurrentFile(zf, &extra, 1) != 0) ok = FALSE;
  unzCloseCurrentFile(zf);
  if (buf != NULL && ok && size == LOG_HEIGHTS_MEMBER_LEN) {
    mapHeights = buf;
    return;
  }
  free(buf);
#endif
}

const uint8_t *lv_blocksGetHeights(void) {
  return mapHeights;
}

/* The open of a log's file for minizip: its own open (ioapi.c), with
 * lvFopenUtf8 in the place of fopen. The log is only read. */
static voidpf ZCALLBACK lv_blocksOpenUtf8(voidpf opaque, const void *filename, int mode) {
  (void)opaque;
  if (filename == NULL ||
      (mode & ZLIB_FILEFUNC_MODE_READWRITEFILTER) != ZLIB_FILEFUNC_MODE_READ) {
    return NULL;
  }
  return lvFopenUtf8((const char *)filename, "rb");
}

/* Note log.dat's uncompressed size, for the load's progress. */
static void lv_blocksNoteExpectedSize(void) {
  unz_file_info info;
  logExpected = 0;
  if (unzGetCurrentFileInfo(logFile, &info, NULL, 0, NULL, 0, NULL, 0) == UNZ_OK) {
    logExpected = (size_t)info.uncompressed_size;
  }
}

/* Size parameter is ignored -- we buffer the whole file. */
bool lv_blocksCreate(char *fileName, int size) {
  zlib_filefunc64_def pathFuncs;
  (void)size;
  logMaxSize  = LOG_MAX_SIZE;   /* the user chose this file */
  if (logSizeCap != 0) logMaxSize = logSizeCap;
  logCapHit   = FALSE;
  blockKey    = 0;
  logData     = NULL;
  logSize     = 0;
  logCapacity = 0;
  logPosition = 0;
  logEOF      = FALSE;
  logFile     = NULL;
  free(ownedZipData);
  ownedZipData = NULL;
  ownedZipLen  = 0;
  sourcePath[0] = 0;
  lv_blocksDropScriptsJson();
  lv_blocksDropHeights();

  /* As unzOpen, but for the open of the file itself: the path is UTF-8 when
   * it comes from the Open File dialog, on Windows too. */
  fill_fopen64_filefunc(&pathFuncs);
  pathFuncs.zopen64_file = lv_blocksOpenUtf8;
  logFile = unzOpen2_64(fileName, &pathFuncs);
  if (logFile == NULL) return FALSE;

  if (unzLocateFile(logFile, "log.dat", 0) != UNZ_OK) {
    unzClose(logFile);
    logFile = NULL;
    return FALSE;
  }

  /* Optional attribution-track member. Load it before opening log.dat's
   * stream: locating another member moves the zip cursor, so re-locate
   * log.dat afterward and open it last for the lazy streaming reader. */
  lv_blocksLoadAttributionTrack(logFile);
  /* And the scripts.json member, for the same reason and at the same point. */
  lv_blocksLoadScriptsJson(logFile);
  /* And the ground heights, when the round's map had any. */
  lv_blocksLoadHeights(logFile);

  if (unzLocateFile(logFile, "log.dat", 0) != UNZ_OK) {
    unzClose(logFile);
    logFile = NULL;
    return FALSE;
  }

  if (unzOpenCurrentFile(logFile) != UNZ_OK) {
    unzClose(logFile);
    logFile = NULL;
    return FALSE;
  }
  lv_blocksNoteExpectedSize();

  snprintf(sourcePath, sizeof(sourcePath), "%s", fileName);
  return TRUE;
}

/* Where the open log's whole file is: its path on disk, or the zip bytes a
 * memory load handed over. A live stream has neither. */
int lv_blocksGetSource(const char **path, const uint8_t **data, size_t *len) {
  if (path != NULL) *path = NULL;
  if (data != NULL) *data = NULL;
  if (len != NULL)  *len  = 0;
  if (sourcePath[0] != 0) {
    if (path != NULL) *path = sourcePath;
    return LV_LOG_SOURCE_FILE;
  }
  if (ownedZipData != NULL && ownedZipLen > 0) {
    if (data != NULL) *data = ownedZipData;
    if (len != NULL)  *len  = ownedZipLen;
    return LV_LOG_SOURCE_MEMORY;
  }
  return LV_LOG_SOURCE_NONE;
}

/* ---- In-memory zip I/O callbacks for minizip ---- */

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t pos;
} MemReader;

static voidpf ZCALLBACK mem_open(voidpf opaque, const char *filename, int mode) {
    (void)filename; (void)mode;
    MemReader *mr = (MemReader *)opaque;
    mr->pos = 0;
    return mr; /* return non-NULL to indicate success */
}

static uLong ZCALLBACK mem_read(voidpf opaque, voidpf stream, void *buf, uLong size) {
    (void)opaque;
    MemReader *mr = (MemReader *)stream;
    size_t avail = mr->size > mr->pos ? mr->size - mr->pos : 0;
    size_t toRead = (size_t)size < avail ? (size_t)size : avail;
    if (toRead > 0) {
        memcpy(buf, mr->data + mr->pos, toRead);
        mr->pos += toRead;
    }
    return (uLong)toRead;
}

static uLong ZCALLBACK mem_write(voidpf opaque, voidpf stream, const void *buf, uLong size) {
    (void)opaque; (void)stream; (void)buf; (void)size;
    return 0; /* read-only */
}

static long ZCALLBACK mem_tell(voidpf opaque, voidpf stream) {
    (void)opaque;
    MemReader *mr = (MemReader *)stream;
    return (long)mr->pos;
}

static long ZCALLBACK mem_seek(voidpf opaque, voidpf stream, uLong offset, int origin) {
    (void)opaque;
    MemReader *mr = (MemReader *)stream;
    size_t newPos;
    switch (origin) {
    case ZLIB_FILEFUNC_SEEK_SET: newPos = (size_t)offset; break;
    case ZLIB_FILEFUNC_SEEK_CUR: newPos = mr->pos + (size_t)offset; break;
    case ZLIB_FILEFUNC_SEEK_END: newPos = mr->size + (size_t)offset; break;
    default: return -1;
    }
    if (newPos > mr->size) return -1;
    mr->pos = newPos;
    return 0;
}

static int ZCALLBACK mem_close(voidpf opaque, voidpf stream) {
    (void)opaque; (void)stream;
    return 0;
}

static int ZCALLBACK mem_error(voidpf opaque, voidpf stream) {
    (void)opaque; (void)stream;
    return 0;
}

static MemReader s_memReader;

bool lv_blocksCreateFromMemory(uint8_t *zipData, size_t zipLen) {
  /* These bytes came off the wire — the reel's copy from a game server or from
   * WinBolo.net — so the tighter of the two ceilings applies. */
  logMaxSize  = LOG_MAX_SIZE_EMBED;
  if (logSizeCap != 0) logMaxSize = logSizeCap;
  logCapHit   = FALSE;
  blockKey    = 0;
  logData     = NULL;
  logSize     = 0;
  logCapacity = 0;
  logPosition = 0;
  logEOF      = FALSE;
  logFile     = NULL;
  lv_blocksDropScriptsJson();
  lv_blocksDropHeights();

  /* Take ownership of the buffer */
  ownedZipData = zipData;
  ownedZipLen  = zipLen;
  sourcePath[0] = 0;

  /* Set up memory I/O for minizip */
  s_memReader.data = zipData;
  s_memReader.size = zipLen;
  s_memReader.pos  = 0;

  zlib_filefunc_def filefuncs;
  filefuncs.zopen_file  = mem_open;
  filefuncs.zread_file  = mem_read;
  filefuncs.zwrite_file = mem_write;
  filefuncs.ztell_file  = mem_tell;
  filefuncs.zseek_file  = mem_seek;
  filefuncs.zclose_file = mem_close;
  filefuncs.zerror_file = mem_error;
  filefuncs.opaque      = &s_memReader;

  logFile = unzOpen2(NULL, &filefuncs);
  if (logFile == NULL) return FALSE;

  if (unzLocateFile(logFile, "log.dat", 0) != UNZ_OK) {
    unzClose(logFile);
    logFile = NULL;
    return FALSE;
  }

  /* Optional attribution-track member. Load it before opening log.dat's
   * stream: locating another member moves the zip cursor, so re-locate
   * log.dat afterward and open it last for the lazy streaming reader. */
  lv_blocksLoadAttributionTrack(logFile);
  /* And the scripts.json member, for the same reason and at the same point. */
  lv_blocksLoadScriptsJson(logFile);
  /* And the ground heights, when the round's map had any. */
  lv_blocksLoadHeights(logFile);

  if (unzLocateFile(logFile, "log.dat", 0) != UNZ_OK) {
    unzClose(logFile);
    logFile = NULL;
    return FALSE;
  }

  if (unzOpenCurrentFile(logFile) != UNZ_OK) {
    unzClose(logFile);
    logFile = NULL;
    return FALSE;
  }
  lv_blocksNoteExpectedSize();

  return TRUE;
}

/* ---- No-zip append-fed stream source ----
 *
 * Drives the same logData/logSize/logPosition/logEOF reader state as the zip
 * path, but with plaintext bytes pushed in via lv_blocksAppendBytes rather
 * than pulled from a zip. lv_blocksReadBytes / lv_logSetPosition work
 * unchanged: decompressUpTo is a no-op without a zip (logFile == NULL) and the
 * read de-XOR uses blockKey, which is 0 for the v2 stream. */

/* Reset the reader for a no-zip append-fed stream session. Defensive: the
 * caller need not have called lv_blocksDestroy first, so any owned heap
 * buffers are freed here. A live zip handle is assumed already closed, as with
 * the other create entry points. */
void lv_blocksBeginStream(void) {
  /* Left at the file ceiling rather than the embed one. These bytes are also
   * from a server, but they are a live spectate arriving at the pace the game
   * is played, not a zip that expands as fast as it can be read, and a long
   * session legitimately accumulates. Nothing here is amplified. */
  logMaxSize  = LOG_MAX_SIZE;
  free(logData);
  logData     = NULL;
  free(ownedZipData);
  ownedZipData = NULL;
  ownedZipLen  = 0;
  sourcePath[0] = 0;
  logSize     = 0;
  logCapacity = 0;
  logPosition = 0;
  logEOF      = FALSE;
  blockKey    = 0;
  logFile     = NULL;
  logExpected = 0;
  /* A stream has no zip, so it has no scripts.json. */
  lv_blocksDropScriptsJson();
  lv_blocksDropHeights();
}

/* Append plaintext bytes to the stream buffer. No XOR on write; reads de-XOR
 * with blockKey (0 for the v2 stream). Returns FALSE only on a NULL buffer or
 * an allocation failure; a zero-length append is a no-op success. */
bool lv_blocksAppendBytes(const uint8_t *data, size_t len) {
  if (len == 0) return TRUE;
  if (data == NULL) return FALSE;
  if (!growBuffer(logSize + len)) return FALSE;
  memcpy(logData + logSize, data, len);
  logSize += len;
  return TRUE;
}

/* Mark the appended stream complete so lv_blocksIsEOF reports EOF once the
 * read cursor catches up to logSize. */
void lv_blocksSetStreamEOF(void) {
  logEOF = TRUE;
}

void lv_blocksDestroy() {
  lvAttributionClear();  /* drop this log's parsed track so a later load can't see it */
  if (logFile != NULL) {
    unzCloseCurrentFile(logFile);
    unzClose(logFile);
    logFile = NULL;
  }
  free(logData);
  logData     = NULL;
  logSize     = 0;
  logCapacity = 0;
  logPosition = 0;
  logEOF      = FALSE;
  logExpected = 0;
  free(ownedZipData);
  ownedZipData = NULL;
  ownedZipLen  = 0;
  sourcePath[0] = 0;
  lv_blocksDropScriptsJson();
  lv_blocksDropHeights();
}

bool lv_blocksIsEOF() {
  if (logPosition < logSize) return FALSE;
  if (logEOF) return TRUE;
  if (logFile != NULL) return unzeof(logFile);
  return TRUE;
}

int lv_blocksReadBytes(BYTE *buff, int len) {
  if (len <= 0) return -1;

  /* Most reads are a byte or two of a log already decompressed, and v2 and
     later logs are plaintext: copy them straight out. A snapshot's map is
     read this way, a byte at a time, and the load reads one every few
     seconds of log. */
  if (blockKey == 0 && logPosition <= logSize && (size_t)len <= logSize - logPosition) {
    if (len == 1) {
      *buff = logData[logPosition];
    } else {
      memcpy(buff, logData + logPosition, (size_t)len);
    }
    logPosition += (size_t)len;
    return len;
  }

  decompressUpTo(logPosition + (size_t)len);

  size_t available = logSize > logPosition ? logSize - logPosition : 0;
  size_t toRead = (size_t)len < available ? (size_t)len : available;
  if (toRead == 0) return 0;

  memcpy(buff, logData + logPosition, toRead);

  for (size_t i = 0; i < toRead; i++) {
    buff[i] ^= blockKey;
  }

  logPosition += toRead;
  return (int)toRead;
}

void lv_logDecompressAll(void) {
  while (!lv_logDecompressSome(LOG_DECOMPRESS_CHUNK)) {
  }
}

/* Decompress about bytes more of the log. Returns TRUE once there is no more
   to come: the end of log.dat, the size limit, or a read that gave nothing. */
bool lv_logDecompressSome(size_t bytes) {
  size_t before = logSize;
  if (logFile == NULL || logEOF) return TRUE;
  /* At the ceiling this reads the one byte that says whether there is more. */
  decompressUpTo(logSize + bytes);
  return logEOF || logSize >= logMaxSize || logSize == before;
}

/* What the log will decompress to, as far as it is known: log.dat's size from
   the zip, held to the size limit. 0 when there is no zip. */
size_t lv_logExpectedSize(void) {
  return (logExpected < logMaxSize) ? logExpected : logMaxSize;
}

/* The bytes from the read position to the end of what has been decompressed,
   without reading them, or NULL for an XOR'd (v0 or v1) log, whose bytes are
   not the plaintext. Valid until the next read, position change or grow. */
const BYTE *lv_blocksPeek(size_t *avail) {
  if (blockKey != 0 || logData == NULL || logPosition > logSize) {
    *avail = 0;
    return NULL;
  }
  *avail = logSize - logPosition;
  return logData + logPosition;
}

size_t lv_logGetTotalSize(void) {
  return logSize;
}

void lv_logSetPosition(size_t pos) {
  if (pos > logSize) {
    decompressUpTo(pos);
  }
  logPosition = pos <= logSize ? pos : logSize;
}

size_t lv_logGetCurrentPosition() {
  return logPosition;
}

BYTE lv_blocksGetKey() {
  return blockKey;
}

void lv_blocksSetKey(BYTE key) {
  blockKey = key;
}
