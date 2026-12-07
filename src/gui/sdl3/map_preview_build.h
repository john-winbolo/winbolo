/*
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

/*********************************************************
 *Name:          Map Preview Build
 *Filename:      map_preview_build.h
 *Purpose:
 *  How fast a map preview's 3D picture builds a new map's
 *  ground where nothing else needs the time: how much of
 *  each frame this thread may build for, from the
 *  display's refresh rate, and how many threads the
 *  view's ground builder builds on, from the machine's
 *  cores. map_preview_3d.c uses them while a map's ground
 *  is built and no game is running.
 *********************************************************/

#ifndef MAP_PREVIEW_BUILD_H
#define MAP_PREVIEW_BUILD_H

#ifdef __cplusplus
extern "C" {
#endif

/* The share of a frame at the display's refresh rate that a preview with
 * only the menu round it builds for, and the most milliseconds of it: the
 * rest of the frame draws the picture and the menu before the display's
 * next refresh. */
#define MAP_PREVIEW_BUILD_SHARE   0.7
#define MAP_PREVIEW_BUILD_MOST_MS 14.0f

/* The most threads a preview's ground builder builds on. */
#define MAP_PREVIEW_BUILD_THREADS_MOST 8

/* The milliseconds of a frame a preview may build ground for with only the
 * menu round it, on a display refreshing refreshHz times a second:
 * MAP_PREVIEW_BUILD_SHARE of the frame, held to MAP_PREVIEW_BUILD_MOST_MS
 * and never less than usualMs, what it builds for otherwise. refreshHz goes
 * through framePacingRefreshHz, so a rate under 20, 0 or NaN counts as 60. */
float mapPreviewBuildBudgetMs(double refreshHz, float usualMs);

/* How many threads a preview's ground builder builds on while it builds a
 * new map's ground on a machine with cores logical cores: one fewer than
 * there are, which leaves one for the thread that draws, and no more than
 * MAP_PREVIEW_BUILD_THREADS_MOST. 0, for one core or an unknown count, is
 * the number the view was made with. */
int mapPreviewBuildThreads(int cores);

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_BUILD_H */
