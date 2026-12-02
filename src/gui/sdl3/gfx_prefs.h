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

#include <stdbool.h>
#include <stddef.h>

#include "gfx_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where the two live in WinBolo.json. */
#define GFX_PREFS_SECTION          "SETTINGS"
#define GFX_PREFS_SKIN_KEY         "Skin"
#define GFX_PREFS_TILE_DETAIL_KEY  "TileDetail"

/* Where the loaded skin's files are on this computer, and the skin id that
   path belongs to. DEVICE is a section prefs.c keeps on this computer and
   never uploads: a path from one computer means nothing on another. */
#define GFX_PREFS_SKIN_PATH_SECTION  "DEVICE"
#define GFX_PREFS_SKIN_PATH_KEY      "SkinPath"
#define GFX_PREFS_SKIN_PATH_ID_KEY   "SkinPathId"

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

/*********************************************************
 * NAME:          gfxPrefsWriteSkinPath
 * PURPOSE:
 *   The game calls this after a skin is made current and
 *   whenever it saves its settings. Saves where the loaded
 *   skin's files are, with its id, so the standalone Log
 *   Viewer can open a skin it cannot find by id: a Steam
 *   Workshop skin, or one beside the game's executable.
 *   With the built-in assets chosen it clears both. With a
 *   skin chosen that did not load it changes nothing, so
 *   the path saved the last time the skin loaded is kept.
 *********************************************************/
void gfxPrefsWriteSkinPath(void);

/*********************************************************
 * NAME:          gfxPrefsReadSkinPath
 * PURPOSE:
 *   Writes the path the game saved for skin id into out.
 *   False, with out empty, when none is saved, when the
 *   saved path belongs to another skin or when it does not
 *   fit.
 *********************************************************/
bool gfxPrefsReadSkinPath(const char *id, char *out, size_t outLen);

#ifdef __cplusplus
}
#endif

#endif /* GFX_PREFS_H */
