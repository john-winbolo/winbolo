/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "frame_pacing.h"

#include <string.h>

/* The rate a display is taken to have when it reports none. */
#define FRAME_PACING_DEFAULT_HZ 60.0
/* A reported rate under this is not believed. */
#define FRAME_PACING_MIN_HZ 20.0
/* A chosen rate at or above this share of the refresh rate is paced by
 * vsync: 60 on a 59.94 or 50 Hz display is one frame per refresh. */
#define FRAME_PACING_VSYNC_SHARE 0.95
/* A frame shorter than this share of a refresh period was not held back by
 * vsync; frames this short on average mean vsync is not holding them. */
#define FRAME_PACING_BROKEN_SHARE 0.6

/* The rate in frames per second a choice asks for; 0 for the choices that
 * name no rate. */
static int framePacingChosenHz(FrameLimit limit) {
  if (limit == FRAME_LIMIT_60) return 60;
  if (limit == FRAME_LIMIT_30) return 30;
  return 0;
}

FrameLimit frameLimitFromPref(const char *newValue, int oldValue) {
  if (newValue != NULL && newValue[0] != '\0') {
    if (strcmp(newValue, "60") == 0) return FRAME_LIMIT_60;
    if (strcmp(newValue, "30") == 0) return FRAME_LIMIT_30;
    if (strcmp(newValue, "unlimited") == 0) return FRAME_LIMIT_UNLIMITED;
    /* "display", and any string that is not one of the four. */
    return FRAME_LIMIT_DISPLAY;
  }
  /* The old key held a timer period. These four were the labels 10, 12, 15
   * and 20, the only ones that ran under the display's rate. */
  if (oldValue == 19 || oldValue == 23 || oldValue == 28 || oldValue == 37) {
    return FRAME_LIMIT_30;
  }
  return FRAME_LIMIT_DISPLAY;
}

const char *frameLimitToPref(FrameLimit limit) {
  switch (limit) {
    case FRAME_LIMIT_60:        return "60";
    case FRAME_LIMIT_30:        return "30";
    case FRAME_LIMIT_UNLIMITED: return "unlimited";
    case FRAME_LIMIT_DISPLAY:
    default:                    return "display";
  }
}

bool framePacingRefreshKnown(double reportedHz) {
  /* Written so that NaN, which compares false with everything, gives
   * false. */
  return reportedHz >= FRAME_PACING_MIN_HZ;
}

double framePacingRefreshHz(double reportedHz) {
  if (!framePacingRefreshKnown(reportedHz)) return FRAME_PACING_DEFAULT_HZ;
  return reportedHz;
}

uint64_t framePacingPeriodNs(double hz) {
  if (!(hz > 0.0)) return 0;
  return (uint64_t)(1e9 / hz);
}

FramePacingPlan framePacingPlan(FrameLimit limit, double refreshHz) {
  FramePacingPlan plan;
  double hz = framePacingRefreshHz(refreshHz);
  int chosenHz = framePacingChosenHz(limit);

  plan.mode = FRAME_PACE_VSYNC;
  plan.pacerHz = 0;
  if (limit == FRAME_LIMIT_UNLIMITED) {
    plan.mode = FRAME_PACE_NONE;
  } else if (chosenHz > 0 &&
             (double)chosenHz < FRAME_PACING_VSYNC_SHARE * hz) {
    plan.mode = FRAME_PACE_PACER;
    plan.pacerHz = chosenHz;
  }
  return plan;
}

uint64_t framePacingNextDeadline(uint64_t prevNs, uint64_t nowNs,
                                 uint64_t periodNs) {
  uint64_t next = prevNs + periodNs;
  if (prevNs > nowNs || nowNs > next + periodNs) return nowNs + periodNs;
  return next;
}

bool framePacingFrameShort(uint64_t frameNs, uint64_t refreshNs) {
  if (refreshNs == 0) return false;
  return (double)frameNs < FRAME_PACING_BROKEN_SHARE * (double)refreshNs;
}

bool framePacingVsyncBroken(uint64_t avgFrameNs, uint64_t refreshNs) {
  return framePacingFrameShort(avgFrameNs, refreshNs);
}

bool framePacingVsyncRetry(bool coveredNow, bool *wasCovered) {
  if (coveredNow) {
    *wasCovered = true;
    return false;
  }
  if (*wasCovered) {
    *wasCovered = false;
    return true;
  }
  return false;
}

int framePacingBgEveryN(FrameLimit limit, double refreshHz) {
  double hz = framePacingRefreshHz(refreshHz);
  int chosenHz = framePacingChosenHz(limit);
  int n;
  if (chosenHz == 0) return 1;
  n = (int)(hz / (double)chosenHz + 0.5);
  return (n < 1) ? 1 : n;
}
