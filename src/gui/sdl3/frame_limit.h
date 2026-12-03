/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef FRAME_LIMIT_H
#define FRAME_LIMIT_H

/*
 * The Frame rate setting applied to the game's window and renderer.
 *
 * frame_pacing.h holds the rules: which way each choice paces its frames,
 * the deadline the pacer waits to, and how to tell that vsync is not
 * holding frames back. This module carries them out. It turns vsync on or
 * off on the game's renderer, reads the display's refresh rate, and waits
 * between frames. The game loop, a dialog opened during a game and the Log
 * Viewer's loops each call one function here after they present a frame.
 *
 * The setting applies only between frameLimitEnter and frameLimitLeave.
 * Outside that pair vsync is on and no function here waits, except
 * frameLimitHiddenWait.
 *
 * Two rules to keep when changing this module or its callers:
 *
 *  - This is the only place that changes vsync on the game's renderer after
 *    sdl3DrawSetup creates it.
 *  - Vsync and the pacer are never both in force. With vsync on, no function
 *    here waits; a wait runs only after the renderer has accepted vsync off.
 *    Both at once makes frames miss refreshes.
 *
 * Every function is called on the thread that owns the renderer. Each one
 * does nothing harmful when the window or the renderer does not exist.
 */

#include <stdbool.h>

#include "frame_pacing.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Work done between the slices of a wait. Returns true when the wait must
 * end now. */
typedef bool (*FrameLimitSliceFn)(void *ctx);

/* Called once before a loop that follows the setting starts (the game loop,
 * a Log Viewer session the game runs). Stores the choice and applies it:
 * reads the refresh rate and sets vsync on or off. Must not be called again
 * before frameLimitLeave. */
void frameLimitEnter(FrameLimit limit);

/* Called straight after that loop ends, before a menu or the lobby is
 * shown. Turns vsync back on. Does nothing when not entered. */
void frameLimitLeave(void);

/* Returns true between frameLimitEnter and frameLimitLeave. */
bool frameLimitIsEntered(void);

/* Called when the player picks another choice, and again with the same
 * choice when the window moves to another display or the display's mode
 * changes. Stores the choice, and when entered applies it at once, which
 * reads the display's refresh rate again. When not entered it changes
 * nothing on the renderer; the next frameLimitEnter takes its own
 * argument. */
void frameLimitSetChoice(FrameLimit limit);

/* Called by the game loop once after each SDL_RenderPresent. With vsync in
 * force it does not wait; it measures the frame times and, when they show
 * that vsync is not holding frames back, turns vsync off and paces at the
 * refresh rate until the choice is next applied. With the pacer in force it
 * waits to the next deadline. A wait longer than 5 ms is made in slices of
 * at most 5 ms with slice(ctx) called between them; slice may be NULL.
 * Returns true only when slice ended the wait early. */
bool frameLimitFrameEnd(FrameLimitSliceFn slice, void *ctx);

/* Called by the game loop in place of drawing on a pass where its window
 * is minimised and no pop-out window is visible. Waits 10 ms in two slices
 * with slice(ctx) called between them, whether or not entered, and forgets
 * the pacer's deadline and the measured frame times so the first frame
 * drawn afterwards starts from nothing. Returns true only when slice ended
 * the wait early. */
bool frameLimitHiddenWait(FrameLimitSliceFn slice, void *ctx);

/* Called by a dialog's loop after its present. The loop reaches it through
 * dialogFrameCapEnd (dialogs/imgui_dialog_utils.h), by a function pointer
 * that winbolo.c sets at startup with sdl3ImguiSetDialogFrameWait; the
 * programs that do not link this module leave the pointer null. Does nothing
 * when not entered (the dialog was opened outside a game) or when vsync is
 * in force.
 * Otherwise waits to the next deadline in one wait with no slices: at the
 * pacer's rate, or at the display's refresh rate when the choice is
 * Unlimited, so that a dialog does not use a whole CPU core. */
void frameLimitDialogFrameEnd(void);

/* Called by the Log Viewer's loops after their present when the game runs
 * them. The same as frameLimitDialogFrameEnd, except that it does not wait
 * when the choice is Unlimited. */
void frameLimitViewerFrameEnd(void);

/* Returns true when the game's window exists and is minimised. A window
 * that is only covered by another window does not count. */
bool frameLimitMainWindowMinimised(void);

#ifdef __cplusplus
}
#endif

#endif /* FRAME_LIMIT_H */
