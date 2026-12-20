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
 * Name:          display_mode_window.h
 * Purpose:       The game window's full screen kind, the window side:
 *                which display modes the window's display offers, whether
 *                a resolution may be chosen here at all, and setting the
 *                kind on the window with SDL_SetWindowFullscreenMode.
 *
 *                The kind is set on the window once at start and again
 *                when the player changes it. Every way into full screen
 *                (Alt+Enter, the menus, the full screen map, the Log
 *                Viewer run in the game's window) calls
 *                SDL_SetWindowFullscreen(window, true), and SDL uses the
 *                mode set here, so none of them needs to know about it.
 *
 *                Desktop builds only: not the web, iOS or Android, where
 *                the window's size is not the game's to choose.
 *********************************************************/

#ifndef DISPLAY_MODE_WINDOW_H
#define DISPLAY_MODE_WINDOW_H

#include "display_mode.h"

#ifdef __cplusplus
extern "C" {
#endif

struct SDL_Window;

/* Why a resolution cannot be chosen here. */
typedef enum {
    DISPLAY_RES_OK = 0,
    DISPLAY_RES_NO_MODES,     /* SDL lists no modes for the display */
    DISPLAY_RES_FIXED,        /* Wayland with mode emulation turned off */
    DISPLAY_RES_GAMESCOPE,    /* gamescope draws the game's window itself */
    DISPLAY_RES_MAC_MENUS     /* macOS: the mode covers the menu bar */
} DisplayResBlock;

/* What choosing a resolution does on this machine, for the note under it. */
typedef enum {
    DISPLAY_RES_CHANGES_MONITOR = 0, /* the monitor's mode changes */
    DISPLAY_RES_SCALED               /* the desktop scales the game's picture */
} DisplayResEffect;

/* Reads the saved kind and sets it on the window: the saved resolution
 * when its display still offers it, the desktop's own otherwise (nothing is
 * written then, and no box is shown). Call once, after the window is made
 * and before it first goes full screen. */
void displayModeWindowStartup(struct SDL_Window *win);

/* The kind the window uses now, the saved kind, and their settings. After a
 * fall back at start the two differ: the window uses the desktop's own and
 * the prefs still hold the resolution. */
const DisplayModePrefs *displayModeWindowInUse(void);

/* Whether a resolution can be chosen for the window's display. */
DisplayResBlock displayModeWindowResBlock(struct SDL_Window *win);
DisplayResEffect displayModeWindowResEffect(void);

/* The folded list of the window's display's modes (display_mode.h), the
 * index in it of the desktop's own mode (-1 if it is not listed), and the
 * display's top-left corner. Returns the count. */
int displayModeWindowList(struct SDL_Window *win, DisplayModeEntry *out,
                          int max, int *desktopIdx, int *displayX,
                          int *displayY);

/* The window's full screen flag, and the kind SDL has for it. */
bool displayModeWindowIsFullScreen(struct SDL_Window *win);
DisplayFullKind displayModeWindowKind(struct SDL_Window *win);

/* Sets the kind on the window (SDL_SetWindowFullscreenMode). A window that
 * is full screen changes at once, and this waits for it. Returns false,
 * having set the desktop's own, when the display has no such mode. Does not
 * write prefs. */
bool displayModeWindowSet(struct SDL_Window *win, const DisplayModePrefs *p);

/* Makes p the kind in use and writes it to prefs. */
void displayModeWindowSave(const DisplayModePrefs *p);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_MODE_WINDOW_H */
