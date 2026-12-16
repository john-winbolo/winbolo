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
 * Name:          imgui_wbn_browser.h
 * Purpose:       The Game Logs dialog: find finished games on
 *                WinBolo.net by conditions, list the player's
 *                own and the recordings on this device, and
 *                watch, save, link or comment on one.
 *********************************************************/

#ifndef IMGUI_WBN_BROWSER_H
#define IMGUI_WBN_BROWSER_H

#include <stdint.h>
#include <stddef.h>

struct SDL_Window;
struct SDL_Renderer;

#ifdef __cplusplus
extern "C" {
#endif

/* Result actions from the WBN browser dialog */
#define WBN_BROWSER_CLOSE       0
#define WBN_BROWSER_PLAY_FILE   1
#define WBN_BROWSER_PLAY_MEMORY 2
#define WBN_BROWSER_OPEN_LOCAL  3

#ifndef FILENAME_MAX
#define FILENAME_MAX 260
#endif

typedef struct {
    int action;
    char filePath[FILENAME_MAX];
    uint8_t *memoryData;    /* for PLAY_MEMORY (caller takes ownership) */
    size_t memorySize;      /* for PLAY_MEMORY */
} WbnBrowserResult;

/* Show the WBN log browser dialog as a blocking modal loop.
 * Caller passes the SDL window and renderer to use; the dialog takes them
 * over for the duration of the modal and creates its own ImGui context.
 * Returns a result struct indicating what the user chose.
 *
 * NOTE: The dialog calls httpCreate()/httpDestroy() internally, so a caller
 * that uses the WBN HTTP client outside this dialog must re-create after
 * the call returns. */
WbnBrowserResult imguiWbnBrowserShow(struct SDL_Window *window,
                                     struct SDL_Renderer *renderer);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_WBN_BROWSER_H */
