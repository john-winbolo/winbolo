/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef FRAME_FALLBACK_H
#define FRAME_FALLBACK_H

/*
 * The wait a desktop menu, dialog or tool loop makes after its present when
 * nothing else has made its frames wait.
 *
 * These loops are paced by vsync: the present waits for the display. When
 * the present does not wait (the window is hidden or minimised, the renderer
 * cannot present to it, or the driver presents without waiting), a loop with
 * no wait of its own runs as fast as it can draw, uses a whole CPU core and,
 * on a software renderer, can queue frames faster than they are finished.
 * frameFallbackWait is called once per pass of such a loop, after its last
 * present, and waits only in those cases:
 *
 *  - No window of the program is shown (every one is hidden or minimised):
 *    each frame is made to last at least 1/60 of a second.
 *  - Otherwise, after FRAME_FALLBACK_SHORT_RUN frames in a row each short
 *    by framePacingFrameShort (under 0.6 of a refresh period of the fastest
 *    display), each frame is made to last at least one refresh period of
 *    that display. A present that waits for any display makes a frame last
 *    about a whole period of it, so a loop held by vsync never meets this.
 *    When no display gives a refresh rate (framePacingRefreshKnown), a short
 *    frame is one under 1 ms (half a period at 500 Hz) and a held frame
 *    lasts 1/60 s, the period framePacingRefreshHz gives for an unknown
 *    rate. Every FRAME_FALLBACK_RETEST frames
 *    so held, the count starts again and the next frames are measured
 *    without a wait, so a loop whose present waits again goes back to no
 *    wait at all within about a second.
 *
 * A frame's length is from the end of the previous call to this one, so a
 * wait made here is not counted, and a wait made anywhere else in the loop
 * (vsync, the Frame rate setting's wait in the game) is. The game's own loop
 * and the 3D benchmark's runs do not call it.
 *
 * The rule is the plain arithmetic of frameFallbackDeadline, which the unit
 * tests call; frameFallbackWait reads the clock, the windows and the
 * displays and waits. Android, iOS and the browser pace their loops in other
 * ways, and frameFallbackWait does nothing there.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Short frames in a row before the wait starts in a shown window. */
#define FRAME_FALLBACK_SHORT_RUN 8

/* Frames waited for in a shown window before the count starts again. */
#define FRAME_FALLBACK_RETEST 60

/* The rate a loop is held to while no window is shown. */
#define FRAME_FALLBACK_HIDDEN_HZ 60.0

/* What the rule remembers between frames. All zero to start. */
typedef struct {
  uint64_t lastEndNs;  /* when the previous frame ended; 0 for none */
  int shortRun;        /* short frames in a row */
  int waitedRun;       /* frames waited for since the count started */
} FrameFallback;

/* Returns the time the frame ending at nowNs is to be held until, or 0 for
 * no wait, and moves the count on. fastestHz is the refresh rate of the
 * fastest display; a rate framePacingRefreshKnown does not accept (under 20,
 * or NaN) means no display gave one. shown is
 * true when some window of the program is neither hidden nor minimised.
 * With freeWhenShown true a shown window never waits (the Frame rate setting's
 * Unlimited choice for a recording played in the game's Log Viewer); a
 * hidden one still does. The caller waits until the time returned, then
 * calls frameFallbackEnded with the time the wait ended. */
uint64_t frameFallbackDeadline(FrameFallback *f, uint64_t nowNs,
                               double fastestHz, bool shown,
                               bool freeWhenShown);

/* Records the time a frame ended: after the wait, if there was one. */
void frameFallbackEnded(FrameFallback *f, uint64_t endNs);

#if defined(__ANDROID__) || defined(__IPHONEOS__) || defined(__EMSCRIPTEN__)
static inline void frameFallbackWait(bool freeWhenShown) {
  (void)freeWhenShown;
}
#else
/* Called by a loop once per pass, after its last present. Waits by the rule
 * above. One record serves every loop: they run on one thread, one at a
 * time, and the long frame where one loop hands over to another starts the
 * count again. */
void frameFallbackWait(bool freeWhenShown);
#endif

#ifdef __cplusplus
}
#endif

#endif /* FRAME_FALLBACK_H */
