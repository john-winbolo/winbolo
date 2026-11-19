/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Recorded ground heights
 *Filename:      log_heights.h
 *Purpose:
 *  The name and the size of the .wbv member that carries a
 *  round's ground heights, shared by the writer (log.c) and
 *  the Log Viewer's reader (blocks.c).
 *********************************************************/

#ifndef LOG_HEIGHTS_H
#define LOG_HEIGHTS_H

/* The .wbv member that holds the ground heights of the map the round was
 * played on: LOG_HEIGHTS_MEMBER_LEN bytes, one a square, heights[(x * 256) +
 * y] in MAP_HEIGHT_PER_WALL units - the layout every public height reader
 * hands out. Written by logStop beside log.dat, and only for a map that has
 * heights, so a recording of a flat map is the archive it always was and a
 * recording without the member plays flat. */
#define LOG_HEIGHTS_MEMBER     "heights.dat"
#define LOG_HEIGHTS_MEMBER_LEN (256 * 256)

#endif /* LOG_HEIGHTS_H */
