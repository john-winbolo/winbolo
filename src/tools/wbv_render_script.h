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
 * Name:          wbv_render_script.h
 * Purpose:
 *   WbvRender's -script mode (wbv_render_script.c): the
 *   shots of a director script (src/director/director_file.h)
 *   drawn from their recordings.
 *********************************************************/

#ifndef WBV_RENDER_SCRIPT_H
#define WBV_RENDER_SCRIPT_H

#include <stdbool.h>

typedef struct WbvScriptArgs {
  const char *script;    /* the script's path */
  const char *video;     /* -video: the whole run as one video, NULL for the script's */
  bool        quiet;     /* no progress lines on stderr */
  bool        skipUnbuilt;  /* leave out 3d shots and shots with a change,
                            which WbvRender does not draw */
} WbvScriptArgs;

/* Draws the script's shots. SDL's video (on its dummy driver) and SDL_ttf are
 * up. 0 when every shot was drawn, 2 for a fault in the script or what it
 * names, 1 for a fault while drawing. */
int wbvRenderScriptMain(const WbvScriptArgs *args);

#endif /* WBV_RENDER_SCRIPT_H */
