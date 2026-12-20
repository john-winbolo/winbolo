/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef FRAME_PACING_H
#define FRAME_PACING_H

/*
 * The rules of the Frame rate setting.
 *
 * Which way each choice paces its frames on a display of a given refresh
 * rate, the deadline the pacer waits to, how to tell that vsync is not
 * holding frames back, and the strings the choice is stored under. None of
 * it calls SDL, a window or a renderer and none of it keeps state, so the
 * unit tests link it and every client platform gets the same answers.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  FRAME_LIMIT_DISPLAY = 0,   /* one frame per display refresh */
  FRAME_LIMIT_60,
  FRAME_LIMIT_30,
  FRAME_LIMIT_UNLIMITED
} FrameLimit;

typedef enum {
  FRAME_PACE_VSYNC = 0,  /* vsync on, no wait */
  FRAME_PACE_PACER,      /* vsync off, wait to a deadline at pacerHz */
  FRAME_PACE_NONE        /* vsync off, no wait */
} FramePaceMode;

typedef struct {
  FramePaceMode mode;
  int pacerHz;           /* 60 or 30 when mode is FRAME_PACE_PACER, else 0 */
} FramePacingPlan;

/* Returns the choice the preferences hold. newValue is the string stored
 * under the new key, NULL or "" when that key is absent; oldValue is the
 * number stored under the old key, 0 when there is none. A new value of
 * exactly "display", "60", "30" or "unlimited" gives that choice; any other
 * string gives FRAME_LIMIT_DISPLAY and the old value is not looked at. With
 * no new value, an old value of 19, 23, 28 or 37 (the old labels 10 to 20)
 * gives FRAME_LIMIT_30 and anything else gives FRAME_LIMIT_DISPLAY: the old
 * higher values all ran at the display's rate on a 60 Hz display. */
FrameLimit frameLimitFromPref(const char *newValue, int oldValue);

/* Returns the string a choice is stored as: "display", "60", "30" or
 * "unlimited". A value outside the enum gives "display". */
const char *frameLimitToPref(FrameLimit limit);

/* Returns true when reportedHz is a refresh rate a display gave: 20 or
 * above. A rate under 20 (0 and a negative number included) or NaN means the
 * display did not say, and gives false. */
bool framePacingRefreshKnown(double reportedHz);

/* Returns the refresh rate to work with: reportedHz when
 * framePacingRefreshKnown says it is known, otherwise 60.0. Every function
 * below that takes refreshHz passes it through this first. */
double framePacingRefreshHz(double reportedHz);

/* Returns the length of one frame at hz, in nanoseconds (1e9 / hz). A rate
 * at or below 0 gives 0. */
uint64_t framePacingPeriodNs(double hz);

/* Returns how a choice paces on a display of refreshHz.
 * FRAME_LIMIT_DISPLAY gives {FRAME_PACE_VSYNC, 0}. FRAME_LIMIT_60 and
 * FRAME_LIMIT_30 give {FRAME_PACE_VSYNC, 0} when the chosen rate is at or
 * above 0.95 of the refresh rate (the display cannot show more), and
 * otherwise {FRAME_PACE_PACER, 60 or 30}. FRAME_LIMIT_UNLIMITED gives
 * {FRAME_PACE_NONE, 0}. A value outside the enum is treated as
 * FRAME_LIMIT_DISPLAY. */
FramePacingPlan framePacingPlan(FrameLimit limit, double refreshHz);

/* Returns the time the pacer waits to before the next frame. That is
 * prevNs + periodNs, the deadline after the previous one, so a frame that
 * ran a little late does not move every later frame. When prevNs is after
 * nowNs, or nowNs is more than one period past that deadline, the result
 * is nowNs + periodNs instead. The caller therefore never waits longer
 * than one period, and a first call with prevNs 0 gives nowNs + periodNs. */
uint64_t framePacingNextDeadline(uint64_t prevNs, uint64_t nowNs,
                                 uint64_t periodNs);

/* Returns true when frameNs is under 0.6 of one refresh period refreshNs:
 * shorter than a frame held back by vsync could be. A refreshNs of 0 gives
 * false. */
bool framePacingFrameShort(uint64_t frameNs, uint64_t refreshNs);

/* Returns true when vsync is not holding frames back: the average frame
 * time avgFrameNs is short by framePacingFrameShort. */
bool framePacingVsyncBroken(uint64_t avgFrameNs, uint64_t refreshNs);

/* Returns true when vsync is to be tried again, after frames were found not
 * to be held back by it and the pacer took over at the refresh rate. A
 * window that is covered, minimised or hidden is the usual reason frames are
 * not held back, so the rule is: try again on the first frame the window is
 * no longer covered, having been covered at some time since the pacer took
 * over. coveredNow is whether the window is covered, minimised or hidden on
 * this frame. *wasCovered is the caller's record of having seen it so; the
 * caller sets it false when the pacer takes over, and this function sets it
 * true while the window is covered and false again when it returns true. A
 * window never seen covered gives false every time: vsync is then not
 * working for another reason, and trying again would not help. */
bool framePacingVsyncRetry(bool coveredNow, bool *wasCovered);

/* Returns how many display refreshes the menu's background game lets pass
 * for each frame it draws. FRAME_LIMIT_30 gives the refresh rate over 30,
 * rounded; FRAME_LIMIT_60 gives the refresh rate over 60, rounded; both
 * are at least 1. FRAME_LIMIT_DISPLAY, FRAME_LIMIT_UNLIMITED and any other
 * value give 1. */
int framePacingBgEveryN(FrameLimit limit, double refreshHz);

#ifdef __cplusplus
}
#endif

#endif /* FRAME_PACING_H */
