/* SPDX-License-Identifier: GPL-3.0-or-later */

/*
 * The Frame rate setting applied to the game's window and renderer. See
 * frame_limit.h for what each function is for and the two rules this file
 * keeps. The rules of the setting itself are the functions of
 * frame_pacing.h; this file calls them and adds none of its own.
 */

#include "frame_limit.h"

#include <SDL3/SDL.h>

#include "sdl3draw.h"             /* sdl3DrawGetRenderer, sdl3DrawGetWindow */

/* The longest single wait when a slice function is given. */
#define FRAME_LIMIT_SLICE_NS 5000000ULL

/* How long frameLimitHiddenWait waits. */
#define FRAME_LIMIT_HIDDEN_WAIT_NS 10000000ULL

/* How many frame times are averaged to decide whether vsync is holding
 * frames back. */
#define FRAME_LIMIT_VSYNC_SAMPLES 30

/* A longer time than this between two frames is not a frame time: a
 * blocking dialog was open or the window was hidden. */
#define FRAME_LIMIT_SAMPLE_MAX_GAP_NS 250000000ULL

/* True between frameLimitEnter and frameLimitLeave. */
static bool sEntered = false;

/* True between frameLimitEnterSpectator and frameLimitLeave: the choice
 * Unlimited then waits at the display's refresh rate in
 * frameLimitViewerFrameEnd. Set only by the two enter functions and cleared
 * by frameLimitLeave, so a change of choice during the session keeps it. */
static bool sViewerHoldsUnlimited = false;

/* The player's choice. */
static FrameLimit sChoice = FRAME_LIMIT_DISPLAY;

/* The display's refresh rate in Hz, as last read by frameLimitApply. */
static double sRefreshHz = 60.0;

/* The way frames are paced now. It is FRAME_PACE_PACER or FRAME_PACE_NONE
 * only after the renderer accepted vsync off; in every other state it is
 * FRAME_PACE_VSYNC and no function in this file waits between frames. */
static FramePaceMode sMode = FRAME_PACE_VSYNC;

/* The pacer's rate in Hz. Read only while sMode is FRAME_PACE_PACER. */
static double sPacerHz = 0.0;

/* The deadline the last wait in this file waited to, in ns; 0 for none.
 * The game loop and the loops of dialogs and the Log Viewer share it: they
 * run on one thread and never at the same time. */
static Uint64 sPrevDeadlineNs = 0;

/* The frame times measured while vsync is in force: when the previous frame
 * ended (0 for none yet), and the sum and the count of the times held. */
static Uint64 sSampleLastNs = 0;
static Uint64 sSampleSumNs = 0;
static int sSampleCount = 0;

/* True while the pacer runs at the refresh rate because frames measured
 * with vsync on were not held back (frameLimitVsyncFrameEnd), and whether
 * the window has been seen covered, minimised or hidden since then. Both are
 * cleared whenever the choice is applied. */
static bool sVsyncFallback = false;
static bool sFallbackSawCovered = false;

static void frameLimitClearSamples(void) {
  sSampleLastNs = 0;
  sSampleSumNs = 0;
  sSampleCount = 0;
}

/* Returns the refresh rate of the display the game's window is on, from
 * that display's current mode. A rate the display does not report comes
 * back as 60. */
static double frameLimitReadRefreshHz(void) {
  double hz = 0.0;
  SDL_Window *window = sdl3DrawGetWindow();
  SDL_DisplayID display = window != NULL ? SDL_GetDisplayForWindow(window) : 0;
  const SDL_DisplayMode *mode =
      display != 0 ? SDL_GetCurrentDisplayMode(display) : NULL;
  if (mode != NULL) {
    hz = (double)mode->refresh_rate;
  }
  return framePacingRefreshHz(hz);
}

/* Returns true when the game's window is covered by other windows, minimised
 * or hidden, as far as the operating system reports it. */
static bool frameLimitWindowCovered(void) {
  SDL_Window *window = sdl3DrawGetWindow();
  return window != NULL &&
         (SDL_GetWindowFlags(window) &
          (SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0;
}

/* Puts the choice into force: reads the refresh rate, sets vsync on or off
 * to suit the choice, and starts the pacer and the frame-time samples from
 * nothing. With no renderer there is nothing to turn off, so the way in
 * force is vsync and nothing waits. */
static void frameLimitApply(void) {
  SDL_Renderer *renderer = sdl3DrawGetRenderer();
  FramePacingPlan plan;

  sRefreshHz = frameLimitReadRefreshHz();
  plan = framePacingPlan(sChoice, sRefreshHz);

  sMode = FRAME_PACE_VSYNC;
  sPacerHz = 0.0;
  if (renderer != NULL) {
    if (plan.mode == FRAME_PACE_VSYNC) {
      SDL_SetRenderVSync(renderer, 1);
    } else if (SDL_SetRenderVSync(renderer, 0)) {
      sMode = plan.mode;
      if (plan.mode == FRAME_PACE_PACER) {
        sPacerHz = (double)plan.pacerHz;
      }
    } else {
      /* The renderer refused vsync off. The game stays at the display's
       * rate, and the pacer must not run on top of vsync. */
      SDL_SetRenderVSync(renderer, 1);
    }
  }

  sPrevDeadlineNs = 0;
  sVsyncFallback = false;
  sFallbackSawCovered = false;
  frameLimitClearSamples();
}

/* Called at each frame end while entered. When the pacer took over because
 * vsync was not holding frames back, and the window was covered then or
 * since and no longer is, the choice is applied again, which turns vsync
 * back on where the choice uses it. Without this a game covered by another
 * window for half a second would be paced by the wait, not by vsync, for
 * the rest of the game. If vsync still does not hold frames back, the
 * frame times show it again and the pacer takes over again. */
static void frameLimitRetryVsync(void) {
  if (sVsyncFallback &&
      framePacingVsyncRetry(frameLimitWindowCovered(), &sFallbackSawCovered)) {
    frameLimitApply();
  }
}

/* Waits until deadlineNs. With a slice function and more than one slice of
 * time left, the wait is made in slices and slice(ctx) is called between
 * them, never after the last one. Returns true when slice returned true,
 * which ends the wait at once. slice may block for a long time (it can open
 * a message box), so the clock is read again after every call, and no wait
 * goes past the deadline. */
static bool frameLimitWaitUntil(Uint64 deadlineNs, FrameLimitSliceFn slice,
                                void *ctx) {
  Uint64 now = SDL_GetTicksNS();
  Uint64 left;

  if (now >= deadlineNs) {
    return false;
  }
  left = deadlineNs - now;
  if (left <= FRAME_LIMIT_SLICE_NS || slice == NULL) {
    SDL_DelayPrecise(left);
    return false;
  }

  for (;;) {
    /* left is above 0 here, so every pass of this loop waits. */
    SDL_DelayPrecise(left < FRAME_LIMIT_SLICE_NS ? left : FRAME_LIMIT_SLICE_NS);
    now = SDL_GetTicksNS();
    if (now >= deadlineNs) {
      return false;
    }
    if (slice(ctx)) {
      return true;
    }
    now = SDL_GetTicksNS();
    if (now >= deadlineNs) {
      return false;
    }
    left = deadlineNs - now;
  }
}

/* The frame end of the vsync way. Measures the time since the previous
 * frame, and after FRAME_LIMIT_VSYNC_SAMPLES of them asks whether vsync is
 * holding frames back. If it is not, vsync is turned off and the pacer runs
 * at the refresh rate until the choice is next applied, which
 * frameLimitRetryVsync does once the window has been covered and is shown
 * again. */
static void frameLimitVsyncFrameEnd(void) {
  Uint64 now = SDL_GetTicksNS();

  if (sSampleLastNs != 0) {
    Uint64 gap = now - sSampleLastNs;
    if (gap > FRAME_LIMIT_SAMPLE_MAX_GAP_NS) {
      sSampleSumNs = 0;
      sSampleCount = 0;
    } else {
      sSampleSumNs += gap;
      sSampleCount++;
    }
  }
  sSampleLastNs = now;

  if (sSampleCount >= FRAME_LIMIT_VSYNC_SAMPLES) {
    Uint64 average = sSampleSumNs / (Uint64)sSampleCount;
    sSampleSumNs = 0;
    sSampleCount = 0;
    if (framePacingVsyncBroken(average, framePacingPeriodNs(sRefreshHz))) {
      SDL_Renderer *renderer = sdl3DrawGetRenderer();
      if (renderer != NULL && SDL_SetRenderVSync(renderer, 0)) {
        sMode = FRAME_PACE_PACER;
        sPacerHz = sRefreshHz;
        sPrevDeadlineNs = 0;
        sVsyncFallback = true;
        sFallbackSawCovered = frameLimitWindowCovered();
        frameLimitClearSamples();
      }
    }
  }
}

/* Waits to the next deadline at hz and returns what the wait returned. */
static bool frameLimitPacerWait(double hz, FrameLimitSliceFn slice, void *ctx) {
  Uint64 deadline = framePacingNextDeadline(sPrevDeadlineNs, SDL_GetTicksNS(),
                                            framePacingPeriodNs(hz));
  bool ended = frameLimitWaitUntil(deadline, slice, ctx);
  sPrevDeadlineNs = deadline;
  return ended;
}

/* The frame end of a loop that does not tick the game: a dialog or the Log
 * Viewer. unlimitedWaits says whether the choice Unlimited waits at the
 * display's refresh rate (a dialog, and the Log Viewer watching a game as a
 * spectator) or does not wait (the Log Viewer playing a recording). */
static void frameLimitNestedFrameEnd(bool unlimitedWaits) {
  if (!sEntered) {
    return;
  }
  frameLimitRetryVsync();
  switch (sMode) {
    case FRAME_PACE_PACER:
      (void)frameLimitPacerWait(sPacerHz, NULL, NULL);
      break;
    case FRAME_PACE_NONE:
      if (unlimitedWaits) {
        (void)frameLimitPacerWait(sRefreshHz, NULL, NULL);
      }
      break;
    case FRAME_PACE_VSYNC:
    default:
      break;
  }
}

/* The body of the two enter functions. viewerHoldsUnlimited is what
 * sViewerHoldsUnlimited is set to for the session. */
static void frameLimitEnterWith(FrameLimit limit, bool viewerHoldsUnlimited) {
  SDL_assert(!sEntered);
  sChoice = limit;
  sEntered = true;
  sViewerHoldsUnlimited = viewerHoldsUnlimited;
  frameLimitApply();
}

void frameLimitEnter(FrameLimit limit) {
  frameLimitEnterWith(limit, false);
}

void frameLimitEnterSpectator(FrameLimit limit) {
  frameLimitEnterWith(limit, true);
}

void frameLimitLeave(void) {
  SDL_Renderer *renderer;

  if (!sEntered) {
    return;
  }
  renderer = sdl3DrawGetRenderer();
  if (renderer != NULL) {
    SDL_SetRenderVSync(renderer, 1);
  }
  sEntered = false;
  sViewerHoldsUnlimited = false;
  sMode = FRAME_PACE_VSYNC;
  sPacerHz = 0.0;
  sPrevDeadlineNs = 0;
  sVsyncFallback = false;
  sFallbackSawCovered = false;
  frameLimitClearSamples();
}

bool frameLimitIsEntered(void) {
  return sEntered;
}

void frameLimitSetChoice(FrameLimit limit) {
  sChoice = limit;
  if (sEntered) {
    frameLimitApply();
  }
}

bool frameLimitFrameEnd(FrameLimitSliceFn slice, void *ctx) {
  if (!sEntered) {
    return false;
  }
  frameLimitRetryVsync();
  switch (sMode) {
    case FRAME_PACE_VSYNC:
      frameLimitVsyncFrameEnd();
      return false;
    case FRAME_PACE_PACER:
      return frameLimitPacerWait(sPacerHz, slice, ctx);
    case FRAME_PACE_NONE:
    default:
      return false;
  }
}

bool frameLimitHiddenWait(FrameLimitSliceFn slice, void *ctx) {
  bool ended = frameLimitWaitUntil(
      SDL_GetTicksNS() + FRAME_LIMIT_HIDDEN_WAIT_NS, slice, ctx);
  sPrevDeadlineNs = 0;
  frameLimitClearSamples();
  /* This is called with the window minimised, and no frame end sees that. */
  if (sVsyncFallback) {
    sFallbackSawCovered = true;
  }
  return ended;
}

void frameLimitDialogFrameEnd(void) {
  frameLimitNestedFrameEnd(true);
}

void frameLimitViewerFrameEnd(void) {
  frameLimitNestedFrameEnd(sViewerHoldsUnlimited);
}

bool frameLimitMainWindowMinimised(void) {
  SDL_Window *window = sdl3DrawGetWindow();
  return window != NULL &&
         (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
}
