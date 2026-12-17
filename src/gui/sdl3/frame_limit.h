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
 * frameLimitHiddenWait and the fallback wait (frame_fallback.h) that
 * frameLimitDialogFrameEnd and frameLimitViewerFrameEnd make.
 *
 * Two rules to keep when changing this module or its callers:
 *
 *  - This is the only place that changes vsync, or the swapchain's present
 *    mode, on the game's renderer after sdl3DrawSetup creates it, except
 *    the 3D benchmark: it turns vsync off for its runs and puts it back
 *    after them, and calls frameLimitPresentUncapped and
 *    frameLimitPresentRestore when it does.
 *  - Vsync and the pacer are never both in force: both at once makes frames
 *    miss refreshes. The pacer waits only after the renderer has accepted
 *    vsync off. With vsync on, the only waits here are frameLimitHiddenWait
 *    and the fallback wait (frame_fallback.h).
 *
 * Every function is called on the thread that owns the renderer. Each one
 * does nothing harmful when the window or the renderer does not exist.
 */

#include <stdbool.h>

#include "frame_pacing.h"

#ifdef __cplusplus
extern "C" {
#endif

struct SDL_Renderer;
struct SDL_Window;

/* Work done between the slices of a wait. Returns true when the wait must
 * end now. */
typedef bool (*FrameLimitSliceFn)(void *ctx);

/* Called once before a loop that follows the setting starts (the game loop,
 * a Log Viewer session the game runs). Stores the choice and applies it:
 * reads the refresh rate and sets vsync on or off. Must not be called again,
 * nor frameLimitEnterSpectator, before frameLimitLeave. */
void frameLimitEnter(FrameLimit limit);

/* frameLimitEnter for a session in which the Log Viewer watches a game as a
 * spectator (spectatorRun). The same in every way but one: with the choice
 * Unlimited, frameLimitViewerFrameEnd waits at the display's refresh rate
 * instead of not waiting. Vsync is still turned off; only the wait is added.
 * The reason is that the spectator's loop pumps the network client once or
 * twice per frame, and that client counts its calls as time (100 a second
 * expected) for its resend and retry timers. A loop that ran unheld would
 * make those timers fire in milliseconds and the client re-send to the
 * server many times over. A recording played from a file has no network
 * client and uses frameLimitEnter. This holds until frameLimitLeave, through
 * any change of choice made during the session. */
void frameLimitEnterSpectator(FrameLimit limit);

/* Called straight after that loop ends (the game loop, or the Log Viewer
 * session's run function returning), before a menu or the lobby is shown.
 * Turns vsync back on. Does nothing when not entered. */
void frameLimitLeave(void);

/* Returns true between frameLimitEnter and frameLimitLeave. */
bool frameLimitIsEntered(void);

/* Called by code outside this module straight after it has turned vsync off
 * on renderer to draw frames as fast as they come (the 3D benchmark). When
 * renderer is SDL's GPU renderer, sets the swapchain's present mode as the
 * choice Unlimited does: immediate on the direct3d12 driver, where the
 * mailbox mode waits for the display's refresh in full screen, and mailbox
 * on any other driver. Does nothing for any other renderer. */
void frameLimitPresentUncapped(struct SDL_Renderer *renderer);

/* Called by that code straight after it has put vsync back as it was. When
 * entered with vsync off for the choice, sets the present mode the choice
 * uses again (immediate for Unlimited on Direct3D 12, mailbox otherwise),
 * since the renderer skips a vsync off that matches what it set last. With
 * vsync on, or when not entered, does nothing: the renderer applies vsync
 * on itself. */
void frameLimitPresentRestore(struct SDL_Renderer *renderer);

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
 * refresh rate until the choice is next applied. If the window was covered,
 * minimised or hidden at some time after that, the choice is applied again
 * on the first frame the window is no longer so, which turns vsync back on.
 * With the pacer in force it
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
 * programs that do not link this module leave the pointer null. When not
 * entered (the dialog was opened outside a game and outside a Log Viewer
 * session the game runs) or when vsync is in force, makes only the fallback
 * wait (frame_fallback.h), which waits only when the present did not.
 * Otherwise waits to the next deadline in one wait with no slices: at the
 * pacer's rate, or at the display's refresh rate when the choice is
 * Unlimited, so that a dialog does not use a whole CPU core. */
void frameLimitDialogFrameEnd(void);

/* Called by the Log Viewer's loops (a recording played from the menu, a game
 * watched as a spectator) after their present when the game runs them. The
 * loops reach it through logViewerFrameEndHook (logviewer/logviewer.h), a
 * function pointer that winbolo.c sets at startup; the standalone Log Viewer
 * leaves the pointer null. gamefront.c calls frameLimitEnter before a
 * recording is played, frameLimitEnterSpectator before a game is watched,
 * and frameLimitLeave after either. The same as frameLimitDialogFrameEnd,
 * except that in a session entered with frameLimitEnter it does not wait
 * when the choice is Unlimited, unless no window of the game is shown, when
 * the fallback wait holds it. In a session entered with
 * frameLimitEnterSpectator the choice Unlimited waits at the display's
 * refresh rate, as a dialog does. A dialog opened from the viewer waits
 * through frameLimitDialogFrameEnd, so at Unlimited it is held to the
 * display's refresh rate in both kinds of session. */
void frameLimitViewerFrameEnd(void);

/* Returns true when the game's window exists and is minimised. A window
 * that is only covered by another window does not count. */
bool frameLimitMainWindowMinimised(void);

/* Returns the refresh rate the current mode of the display window is on
 * reports, as SDL gives it, or 0 when window is NULL or no mode can be read.
 * The rate is not checked: pass it to framePacingRefreshKnown or
 * framePacingRefreshHz. */
double frameLimitWindowRefreshHz(struct SDL_Window *window);

#ifdef __cplusplus
}
#endif

#endif /* FRAME_LIMIT_H */
