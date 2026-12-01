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
 * Name:          gfx_prefs.h
 * Purpose:
 *   Reads the skin and Tile Detail choices out of the
 *   preferences document. The game and the standalone Log
 *   Viewer share WinBolo.json, and both read these two
 *   through here so a sheet looks the same in either.
 *********************************************************/

#ifndef GFX_PREFS_H
#define GFX_PREFS_H

#include <stddef.h>

#include "gfx_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where the two live in WinBolo.json. */
#define GFX_PREFS_SECTION          "SETTINGS"
#define GFX_PREFS_SKIN_KEY         "Skin"
#define GFX_PREFS_TILE_DETAIL_KEY  "TileDetail"

/*********************************************************
 * NAME:          gfxPrefsReadSkinId
 * PURPOSE:
 *   Writes the skin id the player chose into out, "" for
 *   the built-in assets. Always NUL-terminates a non-empty
 *   out.
 *********************************************************/
void gfxPrefsReadSkinId(char *out, size_t outLen);

/*********************************************************
 * NAME:          gfxPrefsParseTileDetail
 * PURPOSE:
 *   The Tile Detail a saved value names, read as atoi
 *   reads it. NULL and any number out of range give
 *   Classic.
 *********************************************************/
GfxTileDetail gfxPrefsParseTileDetail(const char *text);

/*********************************************************
 * NAME:          gfxPrefsReadTileDetail
 * PURPOSE:
 *   Reads the saved Tile Detail and hands it to
 *   gfxSetTileDetail, which the tile loader reads when it
 *   builds a sheet.
 *********************************************************/
void gfxPrefsReadTileDetail(void);

#ifdef __cplusplus
}
#endif

#endif /* GFX_PREFS_H */
