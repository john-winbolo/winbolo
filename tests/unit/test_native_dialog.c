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
 * The system's own dialogs over a full screen window
 * (src/gui/sdl3/native_dialog.h).
 *
 *   - native_dialog_hold:        when the minimise-on-focus-
 *                                loss hint is held off and when
 *                                it is given back: a dialog
 *                                that closes before the window
 *                                has its focus back, one that
 *                                closes after (Windows giving
 *                                an owned dialog's window its
 *                                focus first), one that blocks
 *                                the main thread with its focus
 *                                loss still queued, two at
 *                                once, and one that never took
 *                                the focus, blocking or not
 *   - native_dialog_after_close: restore a window minimised
 *                                while the dialog was up, raise
 *                                one that had the focus, leave
 *                                one that was minimised before,
 *                                and nothing while another
 *                                dialog is still open
 *   - native_dialog_hint:        the same through SDL's hint
 *                                and global properties, with no
 *                                window
 *********************************************************/

#include <string.h>

#include "test_harness.h"
#include "gui/sdl3/native_dialog.h"

int run_native_dialog_hold(void) {
    NativeDialogHold hold;

    /* The usual order on Windows with an owned dialog: the window loses
       focus when the dialog opens, the dialog closes, and the window gains
       focus before or after our closing code runs. Here, after. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(hold.open == 1 && hold.held && !hold.lostSeen);
    UT_ASSERT(nativeDialogHoldFocusLost(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.lostSeen);
    UT_ASSERT(nativeDialogHoldClosed(&hold, false, false) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.open == 0 && hold.held);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_RESET);
    UT_ASSERT(!hold.held && !hold.lostSeen);
    /* Later focus changes are the player's: nothing more to give back. */
    UT_ASSERT(nativeDialogHoldFocusLost(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(!hold.lostSeen);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_KEEP);

    /* The window has its focus back before our closing code runs (the
       callback comes from SDL's dialog thread and is passed to the main
       thread): the gain is seen with the dialog still counted, so the hint
       comes back when it closes. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(nativeDialogHoldFocusLost(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.held);
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, false) == NATIVE_DIALOG_HINT_RESET);
    UT_ASSERT(!hold.held && hold.open == 0);

    /* A dialog that blocks the main thread (zenity through popen): its
       focus loss is still queued when it closes, and the window still reads
       as focused. The hint stays held off until the window gains focus, so
       the queued loss cannot minimise it. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, true) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.held && hold.open == 0);
    UT_ASSERT(nativeDialogHoldFocusLost(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.held);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_RESET);
    UT_ASSERT(!hold.held);

    /* Two at once: held from the first opening to the focus after the last
       closing. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(nativeDialogHoldFocusLost(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.open == 2);
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, false) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.held && hold.open == 1);
    UT_ASSERT(nativeDialogHoldClosed(&hold, false, false) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_RESET);

    /* A dialog that did not block the main thread and never took the
       focus (it failed to open): given back at once. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, false) == NATIVE_DIALOG_HINT_RESET);
    UT_ASSERT(!hold.held);

    /* One that blocked it and saw no loss: the loss may be queued, so held
       until the window next gains focus. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, true) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.held);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_RESET);

    /* A blocking one whose loss was seen and whose window has the focus
       back (a Windows file dialog or message box, whose own message loop
       passes the focus messages to the window while it is up). */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldOpened(&hold) == NATIVE_DIALOG_HINT_SET);
    UT_ASSERT(nativeDialogHoldFocusLost(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(nativeDialogHoldFocusGained(&hold) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, true) == NATIVE_DIALOG_HINT_RESET);

    /* A close with none open does not go below zero. */
    memset(&hold, 0, sizeof(hold));
    UT_ASSERT(nativeDialogHoldClosed(&hold, true, false) == NATIVE_DIALOG_HINT_KEEP);
    UT_ASSERT(hold.open == 0 && !hold.held);
    return 0;
}

int run_native_dialog_after_close(void) {
    /* Arguments: minimised at open, focused at open, minimised now,
       focused now, still open. */

    /* The case that was wrong: shown and focused when the dialog opened,
       minimised by SDL when the dialog took the focus. */
    UT_ASSERT(nativeDialogAfterClose(false, true, true, false, 0) ==
              (NATIVE_DIALOG_AFTER_RESTORE | NATIVE_DIALOG_AFTER_RAISE));
    /* Shown throughout and the focus not back yet: raised. */
    UT_ASSERT(nativeDialogAfterClose(false, true, false, false, 0) == NATIVE_DIALOG_AFTER_RAISE);
    /* Shown throughout and the focus back already: nothing. */
    UT_ASSERT(nativeDialogAfterClose(false, true, false, true, 0) == NATIVE_DIALOG_AFTER_NOTHING);
    /* Minimised by the player before the dialog opened: left so. */
    UT_ASSERT(nativeDialogAfterClose(true, false, true, false, 0) == NATIVE_DIALOG_AFTER_NOTHING);
    /* Not focused when the dialog opened (another program had it): restored
       if something minimised it, but not pulled in front. */
    UT_ASSERT(nativeDialogAfterClose(false, false, true, false, 0) == NATIVE_DIALOG_AFTER_RESTORE);
    UT_ASSERT(nativeDialogAfterClose(false, false, false, false, 0) == NATIVE_DIALOG_AFTER_NOTHING);
    /* Another dialog still open over it: nothing yet. */
    UT_ASSERT(nativeDialogAfterClose(false, true, true, false, 1) == NATIVE_DIALOG_AFTER_NOTHING);
    return 0;
}

int run_native_dialog_hint(void) {
    const char *hint;
    const char *fromEnv = SDL_getenv(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
    SDL_PropertiesID props;
    SDL_Event ev;
    NativeDialogScope scope;

    UT_ASSERT(SDL_InitSubSystem(SDL_INIT_EVENTS));

    /* A message box's scope with no window at all: the hint is held off
       while it is up and after it closes. */
    scope = nativeDialogBegin(NULL, "message box");
    UT_ASSERT(scope.windowID == 0);
    hint = SDL_GetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
    UT_ASSERT(hint != NULL && strcmp(hint, "0") == 0);
    props = SDL_GetGlobalProperties();
    UT_ASSERT(SDL_GetNumberProperty(props, NATIVE_DIALOG_PROP_OPEN, -1) == 1);
    UT_ASSERT(SDL_GetBooleanProperty(props, NATIVE_DIALOG_PROP_WATCHING, false));

    nativeDialogEnd(&scope);
    UT_ASSERT(SDL_GetNumberProperty(props, NATIVE_DIALOG_PROP_OPEN, -1) == 0);
    hint = SDL_GetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
    UT_ASSERT(hint != NULL && strcmp(hint, "0") == 0);

    /* A focus loss, then a gain, as the window sees them: the hint comes
       back to the environment's value, or none. */
    SDL_zero(ev);
    ev.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    nativeDialogWindowWatch(NULL, &ev);
    UT_ASSERT(SDL_GetBooleanProperty(props, NATIVE_DIALOG_PROP_HELD, false));
    ev.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    nativeDialogWindowWatch(NULL, &ev);
    UT_ASSERT(!SDL_GetBooleanProperty(props, NATIVE_DIALOG_PROP_HELD, true));
    hint = SDL_GetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
    if (fromEnv == NULL) {
        UT_ASSERT(hint == NULL);
    } else {
        UT_ASSERT(hint != NULL && strcmp(hint, fromEnv) == 0);
    }

    /* Leave nothing behind for the next test. */
    SDL_RemoveEventWatch(nativeDialogWindowWatch, NULL);
    SDL_ClearProperty(props, NATIVE_DIALOG_PROP_WATCHING);
    SDL_ClearProperty(props, NATIVE_DIALOG_PROP_OPEN);
    SDL_ClearProperty(props, NATIVE_DIALOG_PROP_HELD);
    SDL_ClearProperty(props, NATIVE_DIALOG_PROP_LOST);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    return 0;
}
