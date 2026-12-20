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

#ifndef __BLOCKS_H
#define __BLOCKS_H

#include "lv_global.h"

#define logIsEOF() lv_blocksIsEOF()
#define logReadBytes(X, Y) lv_blocksReadBytes(X, Y)

/* size parameter is ignored (kept for API compatibility) */
bool lv_blocksCreate(char *fileName, int size);

/* Create from an in-memory zip buffer. Takes ownership of zipData
 * (freed in lv_blocksDestroy). */
bool lv_blocksCreateFromMemory(uint8_t *zipData, size_t zipLen);

/* No-zip append-fed stream source: BeginStream resets the reader, AppendBytes
 * feeds plaintext bytes, SetStreamEOF marks completion. Reads go through the
 * existing lv_blocksReadBytes/logReadBytes path (decompressUpTo no-ops without
 * a zip). AppendBytes returns FALSE on a NULL buffer or allocation failure. */
void lv_blocksBeginStream(void);
bool lv_blocksAppendBytes(const uint8_t *data, size_t len);
void lv_blocksSetStreamEOF(void);

/* Where the open log's whole file is, for File > Save log file to disk.
 * FILE sets *path, MEMORY sets *data and *len (the .wbv zip a memory load
 * handed over, ours until the log is closed); NONE is a live stream or no
 * log. */
#define LV_LOG_SOURCE_NONE   0
#define LV_LOG_SOURCE_FILE   1
#define LV_LOG_SOURCE_MEMORY 2
int lv_blocksGetSource(const char **path, const uint8_t **data, size_t *len);

void lv_blocksDestroy();
int lv_blocksReadBytes(BYTE *buff, int len);
bool lv_blocksIsEOF();
size_t lv_logGetCurrentPosition();
void lv_logSetPosition(size_t pos);
void lv_logDecompressAll();
bool lv_logDecompressSome(size_t bytes);
size_t lv_logExpectedSize(void);
size_t lv_logGetTotalSize();
const BYTE *lv_blocksPeek(size_t *avail);
BYTE lv_blocksGetKey();
void lv_blocksSetKey(BYTE key);

/* The open recording's scripts.json member, read when the zip was opened,
 * NUL-terminated, with its length in *len (the terminator not counted). NULL
 * with *len = 0 when the member is absent, over SCN_RECORD_TEXT_MAX or could
 * not be read, and always for a stream, which has no zip. Valid until the
 * next create, stream begin or destroy. */
const char *lv_blocksGetScriptsJson(size_t *len);

/* The ground heights of the open recording's map, read from its heights
 * member when the zip was opened: LOG_HEIGHTS_MEMBER_LEN bytes in the layout
 * the game's own height readers hand out, heights[(x * 256) + y], which is
 * what overviewSnapshotHeights is to the game's drawers. NULL for a
 * recording of a flat map, for one made before the member existed, and
 * always for a stream. Valid until the next create, stream begin or
 * destroy. */
const uint8_t *lv_blocksGetHeights(void);

/* The most log.dat may inflate to, in bytes, for every log opened from a
 * file or from memory after this call, in place of the viewer's own two
 * ceilings; 0 puts those back. A log that holds more stops at the ceiling,
 * and lv_blocksSizeCapHit then says so. */
void lv_blocksSetSizeCap(size_t maxBytes);

/* TRUE when the open log's log.dat held more than its ceiling. Set as the
 * reader reaches the ceiling, so after the load's walk it is known. */
bool lv_blocksSizeCapHit(void);

#endif /* __BLOCKS_H */
