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
 *Name:          Map Preview Mode
 *Filename:      map_preview_mode.h
 *Purpose:
 *  Whether map previews are shown flat or in 3D: one
 *  choice for every preview (the game finder's, the map
 *  chooser's, the lobby's and the enlarged one), kept in
 *  the preferences file as [WINDOW] "3D Map Preview",
 *  "Yes" or "No", flat when absent. A preview shows 3D
 *  only where the 3D view can be drawn; the choice is
 *  kept either way.
 *********************************************************/

#ifndef MAP_PREVIEW_MODE_H
#define MAP_PREVIEW_MODE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAP_PREVIEW_MODE_SECTION "WINDOW"
#define MAP_PREVIEW_MODE_KEY     "3D Map Preview"

/* The saved choice: true for 3D. */
bool mapPreviewModeIs3d(void);

/* Saves a new choice. */
void mapPreviewModeSet3d(bool on);

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_MODE_H */
