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
 * Name:          native_dialog.h
 * Purpose:       Opening the system's own dialogs (file and folder
 *                pickers, message boxes) without losing the game window.
 *
 *                With "Full screen at a chosen resolution" SDL minimises
 *                the window whenever it loses focus, so that the desktop's
 *                own mode comes back when the player switches away
 *                (SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "auto"). A system
 *                dialog takes the focus too, so the window was minimised
 *                the moment the dialog opened; on Windows a dialog owned by
 *                a minimised window is hidden with it, and the player saw
 *                the desktop and nothing else.
 *
 *                Every system dialog the game, the Log Viewer and the map
 *                editor open goes through the functions here. While one is
 *                open, full screen windows are not minimised when they
 *                lose focus. The usual rule comes back the next time one
 *                of our windows gains focus after the last dialog has
 *                closed, so switching away from the game afterwards still
 *                minimises it and puts the desktop's mode back. When the
 *                dialog closes, a window it found shown and focused is
 *                restored if something minimised it meanwhile, and raised.
 *
 *                The dialog is owned by the window it was opened over (the
 *                focused one when the caller names none), so it stays in
 *                front of a full screen window and is not lost behind it.
 *
 *                Header only, so that every program and every build list
 *                that compiles one of the callers gets it without a source
 *                file of its own. The little state there is lives in SDL's
 *                global properties, which every file shares.
 *
 *                The decisions (when to set and clear the hint, what to do
 *                to the window after a dialog) are plain functions with no
 *                SDL calls, tested in tests/unit/test_native_dialog.c.
 *********************************************************/

#ifndef NATIVE_DIALOG_H
#define NATIVE_DIALOG_H

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "../../common/wb_log.h"

/* ------------------------------------------------------------------ */
/* The decisions                                                       */
/* ------------------------------------------------------------------ */

/* Whether the minimise-on-focus-loss hint is held off, how many system
   dialogs are open, and whether one of our windows has lost focus since it
   was held off. */
typedef struct NativeDialogHold {
    int  open;
    bool held;
    bool lostSeen;
} NativeDialogHold;

enum {
    NATIVE_DIALOG_HINT_KEEP  = 0, /* leave the hint as it is */
    NATIVE_DIALOG_HINT_SET   = 1, /* hold it off: windows are not minimised */
    NATIVE_DIALOG_HINT_RESET = 2  /* give it back its usual value */
};

/* A dialog opens. The hint is held off from now on. */
static inline int nativeDialogHoldOpened(NativeDialogHold *hold) {
    hold->open++;
    if (!hold->held) {
        hold->held = true;
        hold->lostSeen = false;
        return NATIVE_DIALOG_HINT_SET;
    }
    return NATIVE_DIALOG_HINT_KEEP;
}

/* One of our windows lost focus. */
static inline int nativeDialogHoldFocusLost(NativeDialogHold *hold) {
    if (hold->held) {
        hold->lostSeen = true;
    }
    return NATIVE_DIALOG_HINT_KEEP;
}

/* A dialog closes; focusedNow is whether the window it was over has the
   focus now, and blocking whether the dialog held up the main thread while
   it was open. With no dialog left open, the usual rule comes back at once
   when:
     - the window has lost the focus and got it back already, as when
       Windows gives an owned dialog's window its focus back before our
       closing code runs; or
     - the dialog did not block the main thread and no focus loss was seen:
       the main thread read the queue all the while, so the dialog never
       took the focus (one that failed to open, say).
   Otherwise the hint stays held off until the window gains focus. After a
   dialog that blocked the main thread (zenity run through popen) the focus
   loss it caused may still be waiting in the event queue, with the window
   still reading as focused, and it must not minimise the window when it is
   read. */
static inline int nativeDialogHoldClosed(NativeDialogHold *hold, bool focusedNow, bool blocking) {
    if (hold->open > 0) {
        hold->open--;
    }
    if (hold->held && hold->open == 0 &&
        (hold->lostSeen ? focusedNow : !blocking)) {
        hold->held = false;
        hold->lostSeen = false;
        return NATIVE_DIALOG_HINT_RESET;
    }
    return NATIVE_DIALOG_HINT_KEEP;
}

/* One of our windows gained focus. With no dialog open, that is the player
   back in the game, and the usual rule comes back. */
static inline int nativeDialogHoldFocusGained(NativeDialogHold *hold) {
    if (hold->held && hold->open == 0) {
        hold->held = false;
        hold->lostSeen = false;
        return NATIVE_DIALOG_HINT_RESET;
    }
    return NATIVE_DIALOG_HINT_KEEP;
}

enum {
    NATIVE_DIALOG_AFTER_NOTHING = 0,
    NATIVE_DIALOG_AFTER_RESTORE = 1, /* SDL_RestoreWindow */
    NATIVE_DIALOG_AFTER_RAISE   = 2  /* SDL_RaiseWindow */
};

/* What to do to the window a dialog was opened over, once it has closed.
   A window minimised while the dialog was up (by SDL, or on a system that
   minimises on its own) is restored. A window that had the focus when the
   dialog opened gets it back. A window already minimised when the dialog
   opened is left alone, and nothing is done while another dialog is still
   open over it. */
static inline int nativeDialogAfterClose(bool minimisedAtOpen, bool focusedAtOpen,
                                         bool minimisedNow, bool focusedNow,
                                         int stillOpen) {
    int act = NATIVE_DIALOG_AFTER_NOTHING;
    if (stillOpen > 0) {
        return act;
    }
    if (minimisedNow && !minimisedAtOpen) {
        act |= NATIVE_DIALOG_AFTER_RESTORE;
    }
    if (focusedAtOpen && ((act & NATIVE_DIALOG_AFTER_RESTORE) != 0 || !focusedNow)) {
        act |= NATIVE_DIALOG_AFTER_RAISE;
    }
    return act;
}

/* ------------------------------------------------------------------ */
/* The SDL side                                                        */
/* ------------------------------------------------------------------ */

#define NATIVE_DIALOG_PROP_OPEN     "WinBolo.nativeDialog.open"
#define NATIVE_DIALOG_PROP_HELD     "WinBolo.nativeDialog.held"
#define NATIVE_DIALOG_PROP_LOST     "WinBolo.nativeDialog.lostSeen"
#define NATIVE_DIALOG_PROP_WATCHING "WinBolo.nativeDialog.watching"

static inline const char *nativeDialogYesNo(bool value) {
    return value ? "yes" : "no";
}

/* The hold, read from and written back to SDL's global properties. The
   caller holds the properties' lock. */
static inline NativeDialogHold nativeDialogHoldRead(SDL_PropertiesID props) {
    NativeDialogHold hold;
    hold.open = (int)SDL_GetNumberProperty(props, NATIVE_DIALOG_PROP_OPEN, 0);
    hold.held = SDL_GetBooleanProperty(props, NATIVE_DIALOG_PROP_HELD, false);
    hold.lostSeen = SDL_GetBooleanProperty(props, NATIVE_DIALOG_PROP_LOST, false);
    return hold;
}

static inline void nativeDialogHoldWrite(SDL_PropertiesID props, const NativeDialogHold *hold) {
    SDL_SetNumberProperty(props, NATIVE_DIALOG_PROP_OPEN, hold->open);
    SDL_SetBooleanProperty(props, NATIVE_DIALOG_PROP_HELD, hold->held);
    SDL_SetBooleanProperty(props, NATIVE_DIALOG_PROP_LOST, hold->lostSeen);
}

static inline void nativeDialogApplyHint(int change) {
    if (change == NATIVE_DIALOG_HINT_SET) {
        /* Override, so a value from the environment is held off too. */
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0", SDL_HINT_OVERRIDE);
        WB_LOG_INFO(WB_LOG_CAT_GUI, "native dialog: full screen windows are not minimised on focus loss until the game has the focus again");
    } else if (change == NATIVE_DIALOG_HINT_RESET) {
        /* Back to the environment's value, or SDL's "auto": nothing in
           WinBolo sets this hint anywhere else. */
        SDL_ResetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
        WB_LOG_INFO(WB_LOG_CAT_GUI, "native dialog: full screen windows are minimised on focus loss again");
    }
}

/* A dialog closed: the hold is brought down, and the hint given back when
   nativeDialogHoldClosed says so. Returns how many dialogs are still open. */
static inline int nativeDialogHoldCloseNow(bool focusedNow, bool blocking) {
    SDL_PropertiesID props = SDL_GetGlobalProperties();
    int stillOpen = 0;
    int change = NATIVE_DIALOG_HINT_KEEP;
    if (props != 0 && SDL_LockProperties(props)) {
        NativeDialogHold hold = nativeDialogHoldRead(props);
        change = nativeDialogHoldClosed(&hold, focusedNow, blocking);
        stillOpen = hold.open;
        nativeDialogHoldWrite(props, &hold);
        SDL_UnlockProperties(props);
    }
    nativeDialogApplyHint(change);
    return stillOpen;
}

/* What a window is doing, for the log lines. */
static inline void nativeDialogDescribe(SDL_Window *window, char *out, size_t size) {
    if (window == NULL) {
        SDL_snprintf(out, size, "no window");
        return;
    }
    SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    bool fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_snprintf(out, size, "window %u (full screen %s%s, minimised %s, focused %s)",
                 (unsigned)SDL_GetWindowID(window),
                 nativeDialogYesNo(fullscreen),
                 (fullscreen && SDL_GetWindowFullscreenMode(window) != NULL)
                     ? " at a chosen resolution" : "",
                 nativeDialogYesNo((flags & SDL_WINDOW_MINIMIZED) != 0),
                 nativeDialogYesNo((flags & SDL_WINDOW_INPUT_FOCUS) != 0));
}

/* Logs our windows' focus, minimise and full screen changes, and gives the
   hint back when one gains focus after the last dialog has closed. */
static inline bool SDLCALL nativeDialogWindowWatch(void *userdata, SDL_Event *event) {
    (void)userdata;
    const char *what = NULL;
    switch (event->type) {
        case SDL_EVENT_WINDOW_FOCUS_GAINED:     what = "gained focus"; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:       what = "lost focus"; break;
        case SDL_EVENT_WINDOW_MINIMIZED:        what = "minimised"; break;
        case SDL_EVENT_WINDOW_RESTORED:         what = "restored"; break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: what = "entered full screen"; break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: what = "left full screen"; break;
        default: return true;
    }
    char state[160];
    nativeDialogDescribe(SDL_GetWindowFromID(event->window.windowID), state, sizeof(state));
    WB_LOG_INFO(WB_LOG_CAT_GUI, "window event: %s; %s", what, state);

    if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
        event->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        SDL_PropertiesID props = SDL_GetGlobalProperties();
        int change = NATIVE_DIALOG_HINT_KEEP;
        if (props != 0 && SDL_LockProperties(props)) {
            NativeDialogHold hold = nativeDialogHoldRead(props);
            change = event->type == SDL_EVENT_WINDOW_FOCUS_GAINED
                         ? nativeDialogHoldFocusGained(&hold)
                         : nativeDialogHoldFocusLost(&hold);
            nativeDialogHoldWrite(props, &hold);
            SDL_UnlockProperties(props);
        }
        nativeDialogApplyHint(change);
    }
    return true;
}

/* Starts the log lines above. Once per program; later calls do nothing.
   Called when the main window is made, and again by every dialog. */
static inline void nativeDialogWatchWindows(void) {
    SDL_PropertiesID props = SDL_GetGlobalProperties();
    if (props == 0 || !SDL_LockProperties(props)) {
        return;
    }
    bool watching = SDL_GetBooleanProperty(props, NATIVE_DIALOG_PROP_WATCHING, false);
    if (!watching && SDL_AddEventWatch(nativeDialogWindowWatch, NULL)) {
        SDL_SetBooleanProperty(props, NATIVE_DIALOG_PROP_WATCHING, true);
    }
    SDL_UnlockProperties(props);
}

/* The window a dialog opened with no window named belongs to: the one with
   the keyboard focus, or the top of its parents for a pop-up. */
static inline SDL_Window *nativeDialogFocusWindow(void) {
    SDL_Window *window = SDL_GetKeyboardFocus();
    while (window != NULL && SDL_GetWindowParent(window) != NULL) {
        window = SDL_GetWindowParent(window);
    }
    return window;
}

/* One dialog: what it is, the window it is over, and that window's state
   when it opened. */
typedef struct NativeDialogScope {
    const char  *what;
    SDL_WindowID windowID;
    bool         minimisedAtOpen;
    bool         focusedAtOpen;
} NativeDialogScope;

/* A dialog is about to open over window (NULL: the focused window). Call on
   the main thread. */
static inline NativeDialogScope nativeDialogBegin(SDL_Window *window, const char *what) {
    NativeDialogScope scope;
    SDL_zero(scope);
    scope.what = what;
    if (window == NULL) {
        window = nativeDialogFocusWindow();
    }
    nativeDialogWatchWindows();
    if (window != NULL) {
        SDL_WindowFlags flags = SDL_GetWindowFlags(window);
        scope.windowID = SDL_GetWindowID(window);
        scope.minimisedAtOpen = (flags & SDL_WINDOW_MINIMIZED) != 0;
        scope.focusedAtOpen = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    }

    char state[160];
    nativeDialogDescribe(window, state, sizeof(state));
    WB_LOG_INFO(WB_LOG_CAT_GUI, "native dialog: %s opening over %s", what, state);

    SDL_PropertiesID props = SDL_GetGlobalProperties();
    int change = NATIVE_DIALOG_HINT_KEEP;
    if (props != 0 && SDL_LockProperties(props)) {
        NativeDialogHold hold = nativeDialogHoldRead(props);
        change = nativeDialogHoldOpened(&hold);
        nativeDialogHoldWrite(props, &hold);
        SDL_UnlockProperties(props);
    }
    nativeDialogApplyHint(change);
    return scope;
}

/* The dialog has closed; blocking is whether it held up the main thread
   while it was open. Call on the main thread. */
static inline void nativeDialogEndWith(const NativeDialogScope *scope, bool blocking) {
    SDL_Window *window = scope->windowID != 0 ? SDL_GetWindowFromID(scope->windowID) : NULL;
    SDL_WindowFlags flags = window != NULL ? SDL_GetWindowFlags(window) : 0;
    char state[160];
    nativeDialogDescribe(window, state, sizeof(state));
    WB_LOG_INFO(WB_LOG_CAT_GUI, "native dialog: %s closed; %s", scope->what, state);

    int stillOpen = nativeDialogHoldCloseNow((flags & SDL_WINDOW_INPUT_FOCUS) != 0, blocking);
    if (window == NULL) {
        return;
    }

    int act = nativeDialogAfterClose(scope->minimisedAtOpen, scope->focusedAtOpen,
                                     (flags & SDL_WINDOW_MINIMIZED) != 0,
                                     (flags & SDL_WINDOW_INPUT_FOCUS) != 0,
                                     stillOpen);
    if ((act & NATIVE_DIALOG_AFTER_RESTORE) != 0) {
        WB_LOG_INFO(WB_LOG_CAT_GUI, "native dialog: restoring window %u, minimised while the dialog was open",
                    (unsigned)scope->windowID);
        SDL_RestoreWindow(window);
    }
    if ((act & NATIVE_DIALOG_AFTER_RAISE) != 0) {
        WB_LOG_INFO(WB_LOG_CAT_GUI, "native dialog: raising window %u", (unsigned)scope->windowID);
        SDL_RaiseWindow(window);
    }
}

/* A dialog that held up the main thread (a message box, a Windows file
   dialog called directly, a dialog program run through popen) has closed.
   Call on the main thread. */
static inline void nativeDialogEnd(const NativeDialogScope *scope) {
    nativeDialogEndWith(scope, true);
}

/* ------------------------------------------------------------------ */
/* SDL's file and folder dialogs                                       */
/* ------------------------------------------------------------------ */

/* SDL calls a dialog's callback on a thread of its own on Windows and with
   zenity, and on the main thread elsewhere. The caller's callback is called
   where SDL calls ours, as before; the window is looked after on the main
   thread. */
typedef struct NativeDialogCall {
    SDL_DialogFileCallback callback;
    void                  *userdata;
    NativeDialogScope      scope;
} NativeDialogCall;

static inline void SDLCALL nativeDialogCallEnd(void *userdata) {
    NativeDialogCall *call = (NativeDialogCall *)userdata;
    nativeDialogEndWith(&call->scope, false);
    SDL_free(call);
}

static inline void SDLCALL nativeDialogCallback(void *userdata, const char *const *filelist, int filter) {
    NativeDialogCall *call = (NativeDialogCall *)userdata;
    if (call->callback != NULL) {
        call->callback(call->userdata, filelist, filter);
    }
    if (!SDL_RunOnMainThread(nativeDialogCallEnd, call, false)) {
        /* Not expected. The count must still come down, so that the hint
           is given back at the next focus; the window is left as it is. */
        nativeDialogHoldCloseNow(false, false);
        SDL_free(call);
    }
}

/* Starts the scope and the call, and gives the window the dialog is owned
   by. NULL from SDL_malloc: the dialog opens as it did before, unwatched. */
static inline NativeDialogCall *nativeDialogCallStart(SDL_DialogFileCallback callback, void *userdata,
                                                      SDL_Window **window, const char *what) {
    if (*window == NULL) {
        *window = nativeDialogFocusWindow();
    }
    NativeDialogCall *call = (NativeDialogCall *)SDL_malloc(sizeof(NativeDialogCall));
    if (call == NULL) {
        return NULL;
    }
    call->callback = callback;
    call->userdata = userdata;
    call->scope = nativeDialogBegin(*window, what);
    return call;
}

/* SDL_ShowOpenFileDialog, looked after. window NULL: the focused window. */
static inline void nativeDialogShowOpenFile(SDL_DialogFileCallback callback, void *userdata,
                                            SDL_Window *window, const SDL_DialogFileFilter *filters,
                                            int nfilters, const char *default_location,
                                            bool allow_many) {
    NativeDialogCall *call = nativeDialogCallStart(callback, userdata, &window, "open file");
    if (call == NULL) {
        SDL_ShowOpenFileDialog(callback, userdata, window, filters, nfilters, default_location, allow_many);
        return;
    }
    SDL_ShowOpenFileDialog(nativeDialogCallback, call, window, filters, nfilters, default_location, allow_many);
}

/* SDL_ShowSaveFileDialog, looked after. window NULL: the focused window. */
static inline void nativeDialogShowSaveFile(SDL_DialogFileCallback callback, void *userdata,
                                            SDL_Window *window, const SDL_DialogFileFilter *filters,
                                            int nfilters, const char *default_location) {
    NativeDialogCall *call = nativeDialogCallStart(callback, userdata, &window, "save file");
    if (call == NULL) {
        SDL_ShowSaveFileDialog(callback, userdata, window, filters, nfilters, default_location);
        return;
    }
    SDL_ShowSaveFileDialog(nativeDialogCallback, call, window, filters, nfilters, default_location);
}

/* SDL_ShowOpenFolderDialog, looked after. window NULL: the focused window. */
static inline void nativeDialogShowOpenFolder(SDL_DialogFileCallback callback, void *userdata,
                                              SDL_Window *window, const char *default_location,
                                              bool allow_many) {
    NativeDialogCall *call = nativeDialogCallStart(callback, userdata, &window, "open folder");
    if (call == NULL) {
        SDL_ShowOpenFolderDialog(callback, userdata, window, default_location, allow_many);
        return;
    }
    SDL_ShowOpenFolderDialog(nativeDialogCallback, call, window, default_location, allow_many);
}

/* ------------------------------------------------------------------ */
/* SDL's message boxes                                                 */
/* ------------------------------------------------------------------ */

/* SDL_ShowMessageBox, looked after. It blocks until the box is closed. A box
   with no window is owned by the focused window. */
static inline bool nativeDialogShowMessageBox(const SDL_MessageBoxData *data, int *buttonID) {
    SDL_MessageBoxData owned = *data;
    if (owned.window == NULL) {
        owned.window = nativeDialogFocusWindow();
    }
    NativeDialogScope scope = nativeDialogBegin(owned.window, "message box");
    bool shown = SDL_ShowMessageBox(&owned, buttonID);
    nativeDialogEnd(&scope);
    return shown;
}

/* SDL_ShowSimpleMessageBox, looked after. window NULL: the focused window. */
static inline bool nativeDialogShowSimpleMessageBox(SDL_MessageBoxFlags flags, const char *title,
                                                    const char *message, SDL_Window *window) {
    if (window == NULL) {
        window = nativeDialogFocusWindow();
    }
    NativeDialogScope scope = nativeDialogBegin(window, "message box");
    bool shown = SDL_ShowSimpleMessageBox(flags, title, message, window);
    nativeDialogEnd(&scope);
    return shown;
}

#endif /* NATIVE_DIALOG_H */
