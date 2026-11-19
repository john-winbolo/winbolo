/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef BOLO_MAP_VALIDATE_H
#define BOLO_MAP_VALIDATE_H

#include <stdbool.h>
#include <stddef.h>

/* Read `path` and report whether it is a readable, well-formed Bolo map.
 * On success, copies the map's stored name into outMapName (NUL-terminated,
 * truncated to outMapNameSize-1 if too long). Pass NULL/0 to skip. Caller
 * never sees the decoded sim state — the function allocates scratch
 * buffers, runs mapRead against them, and frees them before returning. */
bool boloMapValidate(const char *path, char *outMapName, size_t outMapNameSize);

/* How many bytes of `data` are the map itself: the preamble, the pills,
 * bases and starts, and the runs through the terminator. Anything after
 * that is not map data. False when the buffer does not hold a whole,
 * well-formed BMAP.
 *
 * A measure rather than a parse: it decodes no terrain, builds nothing and
 * allocates nothing, and every step checks the bytes are there before it
 * walks over them. The parser cannot answer this — mapReadRuns reads one
 * more run header after the terminator, so its position is up to four bytes
 * past the end. */
bool boloMapBodyLength(const unsigned char *data, size_t len, size_t *outLen);

/* What follows the map body is a run of chunks, each led by the same frame:
 * four bytes of magic, a little-endian u16 version and a little-endian u32
 * giving the length of the payload after the frame. The scenario container
 * (WBSC) and the height chunk below are the two there are. A reader steps
 * over a chunk it does not read by that length, so they may sit in either
 * order, and a reader older than both stops at the end of the map body. */
#define BOLO_MAP_CHUNK_HEADER_LEN 10

/* The height chunk: one byte of ground height a square, 256 x 256 in the
 * order the terrain array is held ([x][y], x outermost), each byte stored
 * less the one before it and the whole deflated. A map without the chunk is
 * flat. */
#define BOLO_MAP_HEIGHT_CHUNK_MAGIC   "WBHT"
#define BOLO_MAP_HEIGHT_CHUNK_VERSION 1

/* Finds the chunk with this magic among those after the map body. *outOffset
 * is where its frame starts in data and *outLen the frame plus its payload,
 * cut to the end of the buffer when the frame claims more than is there.
 * False when data is not a map or carries no such chunk. Nothing is copied
 * and the chunk is not opened. */
bool boloMapFindChunk(const unsigned char *data, size_t len, const char *magic,
                      size_t *outOffset, size_t *outLen);

/* The bytes of a map file that say how it plays, for telling whether two
 * files are the same map: the map body, and after it the height chunk, frame
 * and payload, when the file carries a whole one. A scenario container and
 * anything else after the body is left out. For a file with no height chunk
 * this is the body alone, so a flat map compares as it always has. *out is
 * malloc'd and the caller frees it. False, with *out NULL, when data is not a
 * map or there is no memory. */
bool boloMapIdentityBytes(const unsigned char *data, size_t len,
                          unsigned char **out, size_t *outLen);

#endif
