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
 *Filename:      map_preview_build.c
 *Purpose:
 *  See map_preview_build.h.
 *********************************************************/

#include "map_preview_build.h"

#include "../../client_frontend/frame_pacing.h"

float mapPreviewBuildBudgetMs(double refreshHz, float usualMs) {
  double hz = framePacingRefreshHz(refreshHz);
  float ms = (float)(MAP_PREVIEW_BUILD_SHARE * 1000.0 / hz);
  if (ms > MAP_PREVIEW_BUILD_MOST_MS) {
    ms = MAP_PREVIEW_BUILD_MOST_MS;
  }
  return ms > usualMs ? ms : usualMs;
}

int mapPreviewBuildThreads(int cores) {
  int threads = cores - 1;
  if (threads < 0) {
    threads = 0;
  }
  if (threads > MAP_PREVIEW_BUILD_THREADS_MOST) {
    threads = MAP_PREVIEW_BUILD_THREADS_MOST;
  }
  return threads;
}
