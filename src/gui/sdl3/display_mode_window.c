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
 * Name:          display_mode_window.c
 * Purpose:       The game window's full screen kind, the window side (see
 *                display_mode_window.h).
 *********************************************************/

#include "display_mode_window.h"

#include <SDL3/SDL.h>
#include <string.h>

#include "../../common/wb_log.h"

/* The kind the window has been given, outside a trial of a new one. */
static DisplayModePrefs s_inUse;

const DisplayModePrefs *displayModeWindowInUse(void) {
    return &s_inUse;
}

/* gamescope (the Steam Deck's game mode, and Steam's session on other
   machines) runs the game in its own nested display and scales whatever
   the game draws to the screen; its X server's modes are its own and the
   monitor's never change. It names itself in the environment it gives the
   game. */
static bool underGamescope(void) {
    const char *desk = SDL_getenv("XDG_CURRENT_DESKTOP");
    if (SDL_getenv("GAMESCOPE_WAYLAND_DISPLAY") != NULL) return true;
    return desk != NULL && SDL_strcasecmp(desk, "gamescope") == 0;
}

static bool driverIs(const char *name) {
    const char *drv = SDL_GetCurrentVideoDriver();
    return drv != NULL && SDL_strcmp(drv, name) == 0;
}

/* The folded modes of one display, and the desktop's own among them. */
static int listForDisplay(SDL_DisplayID display, DisplayModeEntry *out,
                          int max, int *desktopIdx) {
    DisplayModeEntry raw[256];
    int count = 0, n = 0, i;
    if (desktopIdx != NULL) *desktopIdx = -1;
    if (display == 0) return 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &count);
    if (modes == NULL) return 0;
    for (i = 0; i < count && n < (int)SDL_arraysize(raw); i++) {
        raw[n].w = modes[i]->w;
        raw[n].h = modes[i]->h;
        raw[n].refresh = modes[i]->refresh_rate;
        raw[n].density = modes[i]->pixel_density;
        n++;
    }
    SDL_free(modes);
    n = displayModeFold(raw, n, out, max);
    if (desktopIdx != NULL) {
        const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(display);
        if (desk != NULL) {
            *desktopIdx = displayModeFind(out, n, desk->w, desk->h,
                                          desk->refresh_rate);
        }
    }
    return n;
}

static SDL_DisplayID displayAt(int x, int y) {
    SDL_Point pt;
    pt.x = x;
    pt.y = y;
    return SDL_GetDisplayForPoint(&pt);
}

int displayModeWindowList(SDL_Window *win, DisplayModeEntry *out, int max,
                          int *desktopIdx, int *displayX, int *displayY) {
    SDL_DisplayID display = win != NULL ? SDL_GetDisplayForWindow(win) : 0;
    SDL_Rect bounds;
    if (display == 0) display = SDL_GetPrimaryDisplay();
    if (displayX != NULL) *displayX = 0;
    if (displayY != NULL) *displayY = 0;
    if (display != 0 && SDL_GetDisplayBounds(display, &bounds)) {
        if (displayX != NULL) *displayX = bounds.x;
        if (displayY != NULL) *displayY = bounds.y;
    }
    return listForDisplay(display, out, max, desktopIdx);
}

DisplayResBlock displayModeWindowResBlock(SDL_Window *win) {
    DisplayModeEntry list[DISPLAY_MODE_LIST_MAX];
#if defined(__APPLE__)
    /* The game's menus are the macOS menu bar (the in-window bar is not
       drawn there), and SDL puts a window with a display mode of its own
       above the menu bar, so the menus would be out of reach. */
    (void)win;
    (void)list;
    return DISPLAY_RES_MAC_MENUS;
#else
    if (underGamescope()) return DISPLAY_RES_GAMESCOPE;
    /* Without mode emulation a Wayland display lists only its own size. */
    if (driverIs("wayland") &&
        !SDL_GetHintBoolean(SDL_HINT_VIDEO_WAYLAND_MODE_EMULATION, true)) {
        return DISPLAY_RES_FIXED;
    }
    if (displayModeWindowList(win, list, DISPLAY_MODE_LIST_MAX, NULL, NULL,
                              NULL) == 0) {
        return DISPLAY_RES_NO_MODES;
    }
    return DISPLAY_RES_OK;
#endif
}

DisplayResEffect displayModeWindowResEffect(void) {
    /* Wayland never lets a program change the monitor's mode: SDL draws at
       the mode's size and the compositor scales it. XWayland is the same
       underneath, though SDL talks to it as X11. */
    if (driverIs("wayland")) return DISPLAY_RES_SCALED;
    if (driverIs("x11")) {
        const char *wl = SDL_getenv("WAYLAND_DISPLAY");
        if (wl != NULL && wl[0] != '\0') return DISPLAY_RES_SCALED;
    }
    return DISPLAY_RES_CHANGES_MONITOR;
}

bool displayModeWindowIsFullScreen(SDL_Window *win) {
    return win != NULL && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0;
}

DisplayFullKind displayModeWindowKind(SDL_Window *win) {
    if (win == NULL) return DISPLAY_KIND_DESKTOP;
    return SDL_GetWindowFullscreenMode(win) != NULL ? DISPLAY_KIND_RESOLUTION
                                                    : DISPLAY_KIND_DESKTOP;
}

bool displayModeWindowSet(SDL_Window *win, const DisplayModePrefs *p) {
    bool found = false;
    if (win == NULL || p == NULL) return false;
    if (p->kind == DISPLAY_KIND_RESOLUTION) {
        SDL_DisplayID display = displayAt(p->displayX, p->displayY);
        int count = 0, i;
        SDL_DisplayMode **modes =
            display != 0 ? SDL_GetFullscreenDisplayModes(display, &count) : NULL;
        const SDL_DisplayMode *best = NULL;
        DisplayModeEntry want;
        want.w = p->w;
        want.h = p->h;
        want.refresh = p->refresh;
        want.density = 1.0f;
        for (i = 0; modes != NULL && i < count; i++) {
            DisplayModeEntry e;
            e.w = modes[i]->w;
            e.h = modes[i]->h;
            e.refresh = modes[i]->refresh_rate;
            e.density = modes[i]->pixel_density;
            /* The lowest density of the same size and rate, the one the
               dialog's folded list kept. */
            if (displayModeSame(&e, &want) &&
                (best == NULL || e.density < best->pixel_density)) {
                best = modes[i];
            }
        }
        if (best != NULL) {
            found = SDL_SetWindowFullscreenMode(win, best);
            if (!found) {
                WB_LOG_WARN(WB_LOG_CAT_GUI,
                            "display mode %dx%d %.2f Hz refused: %s", p->w,
                            p->h, (double)p->refresh, SDL_GetError());
            }
        }
        SDL_free(modes);
    }
    if (!found) {
        SDL_SetWindowFullscreenMode(win, NULL);
    }
    /* Changes a full screen window at once, and asynchronously on X11 and
       Wayland; the frame that follows reads the window's size. */
    if (displayModeWindowIsFullScreen(win)) {
        SDL_SyncWindow(win);
    }
    return p->kind == DISPLAY_KIND_DESKTOP || found;
}

void displayModeWindowSave(const DisplayModePrefs *p) {
    if (p == NULL) return;
    s_inUse = *p;
    displayModePrefsWrite(p);
}

void displayModeWindowStartup(SDL_Window *win) {
    DisplayModeEntry list[DISPLAY_MODE_LIST_MAX];
    DisplayModePrefs saved;
    int n = 0;
    bool offered;
    displayModePrefsRead(&saved);
    s_inUse = saved;
    if (saved.kind != DISPLAY_KIND_RESOLUTION) {
        displayModeWindowSet(win, &s_inUse);
        return;
    }
    offered = displayModeWindowResBlock(win) == DISPLAY_RES_OK;
    if (offered) {
        n = listForDisplay(displayAt(saved.displayX, saved.displayY), list,
                           DISPLAY_MODE_LIST_MAX, NULL);
    }
    s_inUse.kind = displayModeStartKind(&saved, offered, list, n);
    if (s_inUse.kind != saved.kind) {
        /* The monitor was changed or unplugged, or the platform no longer
           allows it: full screen is the desktop's own this run, and the
           saved choice is left as it is for when the monitor is back. */
        WB_LOG_INFO(WB_LOG_CAT_GUI,
                    "saved full screen resolution %dx%d %.2f Hz is not offered; "
                    "using the desktop's own",
                    saved.w, saved.h, (double)saved.refresh);
    }
    if (!displayModeWindowSet(win, &s_inUse)) {
        s_inUse.kind = DISPLAY_KIND_DESKTOP;
    }
}
