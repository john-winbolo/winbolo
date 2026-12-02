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
 * Name:          gfx_prefs.c
 * Purpose:
 *   Reads the skin and Tile Detail choices out of the
 *   preferences document for the game and the standalone
 *   Log Viewer.
 *********************************************************/

#include <stdlib.h>
#include <string.h>

#include "gfx_prefs.h"
#include "skin_source.h"   /* SKIN_ID_MAX, the loaded skin's path */
#include "../../common/prefs.h"

void gfxPrefsReadSkinId(char *out, size_t outLen) {
    char buff[SKIN_ID_MAX];

    if (out == NULL || outLen == 0) {
        return;
    }
    prefsGetString(GFX_PREFS_SECTION, GFX_PREFS_SKIN_KEY, "", buff,
                   sizeof(buff));
    buff[sizeof(buff) - 1] = '\0';
    strncpy(out, buff, outLen - 1);
    out[outLen - 1] = '\0';
}

GfxTileDetail gfxPrefsParseTileDetail(const char *text) {
    int v;

    if (text == NULL) {
        return GFX_TILE_DETAIL_CLASSIC;
    }
    /* atoi, as the game always read it: text that is no number reads 0. */
    v = atoi(text);
    if (v < (int)GFX_TILE_DETAIL_CLASSIC || v > (int)GFX_TILE_DETAIL_HIGH) {
        return GFX_TILE_DETAIL_CLASSIC;
    }
    return (GfxTileDetail)v;
}

void gfxPrefsReadTileDetail(void) {
    char buff[32];

    prefsGetString(GFX_PREFS_SECTION, GFX_PREFS_TILE_DETAIL_KEY, "0", buff,
                   sizeof(buff));
    buff[sizeof(buff) - 1] = '\0';
    gfxSetTileDetail(gfxPrefsParseTileDetail(buff));
}

void gfxPrefsWriteSkinPath(void) {
    char path[SKIN_PATH_MAX];

    if (skinGetRequested()[0] == '\0') {
        prefsSetString(GFX_PREFS_SKIN_PATH_SECTION, GFX_PREFS_SKIN_PATH_ID_KEY,
                       "");
        prefsSetString(GFX_PREFS_SKIN_PATH_SECTION, GFX_PREFS_SKIN_PATH_KEY,
                       "");
        return;
    }
    if (skinGetActive()[0] == '\0' ||
        !skinGetActivePath(path, sizeof(path))) {
        return;
    }
    prefsSetString(GFX_PREFS_SKIN_PATH_SECTION, GFX_PREFS_SKIN_PATH_ID_KEY,
                   skinGetActive());
    prefsSetString(GFX_PREFS_SKIN_PATH_SECTION, GFX_PREFS_SKIN_PATH_KEY, path);
}

bool gfxPrefsReadSkinPath(const char *id, char *out, size_t outLen) {
    char savedId[SKIN_ID_MAX];
    /* One longer than a path can be, so a longer saved text is seen as too
       long instead of being cut to a path that names something else. */
    char path[SKIN_PATH_MAX + 1];

    if (out == NULL || outLen == 0) {
        return false;
    }
    out[0] = '\0';
    if (id == NULL || id[0] == '\0') {
        return false;
    }
    prefsGetString(GFX_PREFS_SKIN_PATH_SECTION, GFX_PREFS_SKIN_PATH_ID_KEY, "",
                   savedId, sizeof(savedId));
    savedId[sizeof(savedId) - 1] = '\0';
    if (strcmp(savedId, id) != 0) {
        return false;
    }
    prefsGetString(GFX_PREFS_SKIN_PATH_SECTION, GFX_PREFS_SKIN_PATH_KEY, "",
                   path, sizeof(path));
    path[sizeof(path) - 1] = '\0';
    if (path[0] == '\0' || strlen(path) >= SKIN_PATH_MAX ||
        strlen(path) >= outLen) {
        return false;
    }
    strcpy(out, path);
    return true;
}
