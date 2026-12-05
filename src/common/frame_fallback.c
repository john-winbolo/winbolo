/* SPDX-License-Identifier: GPL-3.0-or-later */

/*
 * The wait a desktop menu, dialog or tool loop makes when nothing else has
 * made its frames wait. See frame_fallback.h for the rule.
 */

#include "frame_fallback.h"

#include <SDL3/SDL.h>

/* A refresh rate under this, or none, means the displays did not say. */
#define FRAME_FALLBACK_MIN_HZ 20.0

/* With no rate from the displays: a frame shorter than this is short (half
 * a period of a 500 Hz display, so that no display's vsync is taken for a
 * loop that does not wait), and a held frame lasts 1/60 s. */
#define FRAME_FALLBACK_UNKNOWN_SHORT_NS 1000000ULL
#define FRAME_FALLBACK_UNKNOWN_HZ 60.0

/* How often the displays' refresh rates are read again. */
#define FRAME_FALLBACK_DISPLAY_READ_NS 1000000000ULL

/* Returns true when hz is a refresh rate a display gave. Written so that
 * NaN gives false. */
static bool frameFallbackRateKnown(double hz) {
  return hz >= FRAME_FALLBACK_MIN_HZ;
}

/* The length of one frame at hz in nanoseconds. */
static uint64_t frameFallbackPeriodNs(double hz) {
  return (uint64_t)(1e9 / hz);
}

/* The time a frame that started at startNs is held until, or 0 when nowNs
 * is already past it. */
static uint64_t frameFallbackHoldUntil(uint64_t startNs, uint64_t nowNs,
                                       uint64_t periodNs) {
  uint64_t until = startNs + periodNs;
  return nowNs < until ? until : 0;
}

uint64_t frameFallbackDeadline(FrameFallback *f, uint64_t nowNs,
                               double fastestHz, bool shown,
                               bool freeWhenShown) {
  uint64_t periodNs;
  uint64_t shortNs;

  /* The first frame, or a clock that went back: nothing to measure. */
  if (f->lastEndNs == 0 || nowNs < f->lastEndNs) {
    f->shortRun = 0;
    f->waitedRun = 0;
    return 0;
  }

  if (!shown) {
    /* Nothing can be seen, so nothing is lost by holding every frame. */
    f->shortRun = 0;
    f->waitedRun = 0;
    return frameFallbackHoldUntil(
        f->lastEndNs, nowNs, frameFallbackPeriodNs(FRAME_FALLBACK_HIDDEN_HZ));
  }

  if (frameFallbackRateKnown(fastestHz)) {
    periodNs = frameFallbackPeriodNs(fastestHz);
    shortNs = periodNs / 2;
  } else {
    periodNs = frameFallbackPeriodNs(FRAME_FALLBACK_UNKNOWN_HZ);
    shortNs = FRAME_FALLBACK_UNKNOWN_SHORT_NS;
  }
  if (freeWhenShown || nowNs - f->lastEndNs >= shortNs) {
    /* A frame some wait held back, or one meant to run free. */
    f->shortRun = 0;
    f->waitedRun = 0;
    return 0;
  }

  if (f->shortRun < FRAME_FALLBACK_SHORT_RUN) {
    f->shortRun++;
  }
  if (f->shortRun < FRAME_FALLBACK_SHORT_RUN) {
    return 0;
  }
  f->waitedRun++;
  if (f->waitedRun >= FRAME_FALLBACK_RETEST) {
    /* This frame is held; the next ones are measured unheld. */
    f->shortRun = 0;
    f->waitedRun = 0;
  }
  return frameFallbackHoldUntil(f->lastEndNs, nowNs, periodNs);
}

void frameFallbackEnded(FrameFallback *f, uint64_t endNs) {
  f->lastEndNs = endNs;
}

#if !defined(__ANDROID__) && !defined(__IPHONEOS__) && !defined(__EMSCRIPTEN__)

static FrameFallback sFallback;

/* The fastest display's refresh rate as last read, and when it was read. */
static double sFastestHz = 0.0;
static uint64_t sFastestReadNs = 0;

/* Returns the highest refresh rate of the displays' current modes, read at
 * most once a second; 0 when no display gives one. */
static double frameFallbackFastestHz(uint64_t nowNs) {
  if (sFastestReadNs == 0 ||
      nowNs - sFastestReadNs >= FRAME_FALLBACK_DISPLAY_READ_NS) {
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    double fastest = 0.0;
    for (int i = 0; displays != NULL && i < count; i++) {
      const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(displays[i]);
      if (mode != NULL && (double)mode->refresh_rate > fastest) {
        fastest = (double)mode->refresh_rate;
      }
    }
    SDL_free(displays);
    sFastestHz = fastest;
    sFastestReadNs = nowNs;
  }
  return sFastestHz;
}

/* Returns true when some window of the program is neither hidden nor
 * minimised, or when the windows cannot be listed. */
static bool frameFallbackAnyWindowShown(void) {
  int count = 0;
  SDL_Window **windows = SDL_GetWindows(&count);
  bool shown = false;
  if (windows == NULL) {
    return true;
  }
  for (int i = 0; i < count && !shown; i++) {
    shown = (SDL_GetWindowFlags(windows[i]) &
             (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) == 0;
  }
  SDL_free(windows);
  return shown;
}

void frameFallbackWait(bool freeWhenShown) {
  uint64_t now = SDL_GetTicksNS();
  uint64_t until = frameFallbackDeadline(&sFallback, now,
                                         frameFallbackFastestHz(now),
                                         frameFallbackAnyWindowShown(),
                                         freeWhenShown);
  if (until != 0) {
    SDL_DelayPrecise(until - now);
    now = SDL_GetTicksNS();
  }
  frameFallbackEnded(&sFallback, now);
}

#endif
