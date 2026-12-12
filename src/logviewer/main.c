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

/*********************************************************
 * Name:          main.c
 * Purpose:
 *   Standalone entry point for the Log Viewer. Delegates
 *   to logViewerRun() which creates its own SDL window
 *   and owns the event loop.
 *********************************************************/

#ifdef _WIN32
#define SDL_MAIN_HANDLED
#endif

#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "logviewer.h"
#include "lv_dump.h"
#include "../common/wb_log.h"
#include "../common/prefs.h"
#include "../gui/sdl3/skin_source.h"
#include "../gui/sdl3/gfx_prefs.h"
#include "../winbolonet/http.h"
#include "../winbolonet/winbolonet_core.h"
#include "platform/platform_config.h"
#include "../bolo/public/word_filter.h"
#include "lv_fullscreen_game.h"

int main(int argc, char *argv[]);

/* There is no game in this program: the viewer changes its own window. The
 * body for WinBolo is in lv_fullscreen_game.c. */
bool lvGameFullScreenChoose(bool on) {
    (void)on;
    return false;
}

#ifdef _WIN32
/* SDL_MAIN_HANDLED above: this declares SDL_RunApp and adds no entry point. */
#include <SDL3/SDL_main.h>
/* WinMain's own declaration, which the definition below must match. */
#include <windows.h>

/* SDL_RunApp with no argv reads the command line as UTF-16 and gives main
 * UTF-8, the form every path in the viewer is opened as (lv_utf8_path.h).
 * __argv is in the system's code page instead, so a log path with a letter
 * outside it — the game's "Spawn in log viewer" passes one under the user's
 * own folder — did not open. */
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow) {
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;
    return SDL_RunApp(0, NULL, main, NULL);
}
#endif

int main(int argc, char *argv[]) {
    const char *logPath = NULL;
    int i;
    SDL_Init(0);
    wb_log_init("WinBolo", "LogViewer", "logviewer.log");
    atexit(wb_log_shutdown);

    lv_platform_config_init("LogViewer");

    /* The offensive word filter, on until turned off in the Options menu
     * (saved by lv_imgui_main_menu_save). */
    {
        char val[8];
        lv_platform_config_get_string("LOGVIEWER", "Filter Offensive Words", "Yes",
                                      val, sizeof(val));
        wordFilterSetEnabled(!(val[0] == 'N' || val[0] == 'n'));
    }

    /* Load the process-global preferences document the shared winbolonet code
     * reads through. Mirror platform_config's SDL_GetPrefPath WinBolo location
     * with the .json document. */
    {
        char prefsJsonPath[1024];
        const char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
        if (prefDir) {
            SDL_snprintf(prefsJsonPath, sizeof(prefsJsonPath), "%sWinBolo.json", prefDir);
        } else {
            SDL_snprintf(prefsJsonPath, sizeof(prefsJsonPath), "%s", "WinBolo.json");
        }
        prefsInit(prefsJsonPath);
        /* The game may be running beside the viewer and keeps the same
         * file. Write only the keys the viewer changed, onto a fresh read
         * of the file. The game does the same (gameFrontStart in
         * src/gui/sdl3/gamefront.c), so neither program wipes the other's
         * changes. */
        prefsSetMergeOnSave(true);
        lv_platform_config_set_own_writes(1);
    }

    /* "-dump <log> ..." writes the recording out as text and ends: no window,
       no renderer and no network (lv_dump.h). */
    if (lvDumpWanted(argc, argv)) {
        int dumpResult = lvDumpMain(argc, argv);
        if (!prefsFlush()) {
            prefsFlush();
        }
        return dumpResult;
    }

    /* The command line: the log to open, and "-size WxH" for a window of a
       fixed size in pixels. The viewer reads the size and warns about a text
       that is not one once its window is up (logViewerSetWindowSizeText). */
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-size") == 0) {
            logViewerSetWindowSizeText(i + 1 < argc ? argv[i + 1] : NULL);
            i++;
        } else if (logPath == NULL) {
            logPath = argv[i];
        }
    }

    /* The skin and Tile Detail the player chose in the game, made current
       before logViewerRun builds the tile sheet, so the map draws the way the
       game does. The viewer inside WinBolo has them already. This program has
       no Steam connection and its own folder is not the game's, so a Steam
       Workshop skin, or one kept beside the game, is not found by its id; the
       game saves where it loaded the skin from and that path is opened
       instead. An id that still does not resolve leaves the built-in assets,
       which skinSetActive notes in the log. */
    {
        char skinId[SKIN_ID_MAX];
        char skinPath[SKIN_PATH_MAX];
        gfxPrefsReadSkinId(skinId, sizeof(skinId));
        gfxPrefsReadTileDetail();
        if (!skinSetActive(skinId) && skinId[0] != '\0' &&
            gfxPrefsReadSkinPath(skinId, skinPath, sizeof(skinPath))) {
            if (skinSetActiveFromPath(skinId, skinPath)) {
                WB_LOG_INFO(WB_LOG_CAT_ASSET,
                            "skin '%s' opened from the path the game saved",
                            skinId);
            }
        }
    }

    httpCreate();

    /* NULL window/renderer signals standalone mode —
       logViewerRun() creates its own window */
    logViewerRun(NULL, NULL, logPath, false);

    httpDestroy();
    /* Anything set after the viewer's last save. A flush that found no
     * file waits for one more flush (prefs.h); this is the last, so it is
     * tried twice. */
    if (!prefsFlush()) {
        prefsFlush();
    }
    return 0;
}
