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
 *Name:          3D Benchmark Recording
 *Filename:      bench3d_play.h
 *Purpose:
 *  The parts of playing a recorded game in the 3D view's
 *  benchmark that need no window: what a run plays (the
 *  recording or the fixed scene), the description that
 *  sits beside the recording (which part of it each length
 *  of run plays and where the camera looks), the frames of
 *  a run, and the camera at a time of the recording.
 *
 *  The recording is data/benchmark/benchmark.wbv, a game
 *  recorded by the server as any other, and the description
 *  data/benchmark/benchmark.txt. Putting another recording
 *  in the first's place, and a description for it, is all
 *  it takes to change what the benchmark plays; with no
 *  description the camera follows the first player and the
 *  runs play a part of the recording chosen by its length.
 *
 *  A run draws a fixed number of frames. Each moves the
 *  recording on by the same number of the game's 20 ms
 *  ticks and the world in the picture by the same time, so
 *  every run draws the same frames however fast the
 *  computer is. bench3d_run.h draws them.
 *
 *  The description is text, a line each:
 *
 *    # a note
 *    name   Everard Island, six computer players
 *    quick  FROM TO [TICKS]
 *    full   FROM TO [TICKS]
 *    camera TIME follow SLOT TILT ZOOM [GLIDE]
 *    camera TIME look X Y FACING TILT ZOOM [GLIDE]
 *
 *  FROM, TO and TIME are seconds of the recording as the
 *  Log Viewer shows them. TICKS is how many ticks a frame
 *  moves on (1 unless given). SLOT is a player's number
 *  from 0, X and Y a place in map squares, FACING the way
 *  the camera faces there in degrees clockwise from north.
 *  TILT is "chase" (low behind), "top" (straight down) or a
 *  number from 0 (low) to 1 (straight down); ZOOM is the
 *  eye's distance, 1 the usual and 2 twice as far; GLIDE is
 *  the seconds the camera takes to get there from where the
 *  line before left it, starting at TIME (1 unless given, 0
 *  for a cut).
 *********************************************************/

#ifndef BENCH3D_PLAY_H
#define BENCH3D_PLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bench3d.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What a run plays. */
#define BENCH3D_SOURCE_RECORDING 0  /* the recorded game */
#define BENCH3D_SOURCE_SCENE     1  /* the fixed scene: scenery, no action */
#define BENCH3D_SOURCES          2

/* The recording and its description, from the folder the game runs in. */
#define BENCH3D_REC_PATH      "data/benchmark/benchmark.wbv"
#define BENCH3D_REC_PLAY_PATH "data/benchmark/benchmark.txt"

/* Why a recording asked for is not what the runs play. */
#define BENCH3D_REC_OK         0
#define BENCH3D_REC_MISSING    1  /* no file, or an empty one */
#define BENCH3D_REC_UNREADABLE 2  /* not a recording this build reads, or too
                                     short to play a run from */
#define BENCH3D_REC_BUSY       3  /* a replay is open already */

/* What runs asked to play `asked` do play when the recording is opened with
 * `why`: the recording only when it was asked for and opened. */
int bench3dSourcePlayed(int asked, int why);

/* Whether figures from a run of source a may be set beside figures from a
 * run of source b: only when both played the same thing. */
bool bench3dSourcesComparable(int a, int b);

/* A game tick, the grain of a recording. */
#define BENCH3D_TICK_MS 20
/* The most ticks a frame may move on: more than this and the 3D view takes
 * the step for a jump and drops its smoke and wrecks. */
#define BENCH3D_STEP_TICKS_MAX 5

/* One line of the camera's path. */
typedef struct Bench3dPlayKey {
  float t;        /* seconds of the recording it starts at */
  int   slot;     /* the player whose tank it follows, or -1 for a place */
  float x, y;     /* the place, in map squares */
  float heading;  /* the facing there, radians clockwise from north */
  float slide;    /* 0 low behind .. 1 straight down */
  float zoom;
  float glide;    /* seconds to get here from the line before */
} Bench3dPlayKey;

#define BENCH3D_PLAY_KEYS_MAX 64
#define BENCH3D_PLAY_NAME     64

/* The description. */
typedef struct Bench3dPlay {
  char  name[BENCH3D_PLAY_NAME];  /* what the results call it; "" none given */
  bool  haveSpan[3];              /* by BENCH3D_QUICK, _FULL and _CHECK */
  float spanFrom[3], spanTo[3];   /* seconds */
  int   spanTicks[3];             /* ticks a frame */
  int   keyCount;                 /* at least 1, in order of time */
  Bench3dPlayKey keys[BENCH3D_PLAY_KEYS_MAX];
} Bench3dPlay;

/* The camera of a recording with no description: behind the first player's
 * tank, as the Log Viewer opens. */
#define BENCH3D_PLAY_DEFAULT_SLIDE 0.30f
#define BENCH3D_PLAY_DEFAULT_ZOOM  1.0f
#define BENCH3D_PLAY_DEFAULT_GLIDE 1.0f

/* The description of a recording that has none: no name, no spans given and
 * the camera following player 0. */
void bench3dPlayDefaults(Bench3dPlay *p);

/* Reads a description's text (len bytes, not ended) over the defaults. A
 * line that cannot be read is left out and counted; the number of such lines
 * is returned, 0 for a text read whole, and *badLine, when not NULL, is the
 * first of them counted from 1 (0 for none). The camera's lines are put in
 * order of time; with none the default camera stays. NULL or empty text
 * gives the defaults. */
int bench3dPlayParse(const char *text, size_t len, Bench3dPlay *p,
                     int *badLine);

/* The frames of one run. */
typedef struct Bench3dSpan {
  uint32_t seekMs;        /* the moment its first frame shows: where the
                             warm-up starts */
  uint32_t fromMs;        /* the moment its first measured frame shows */
  uint32_t toMs;          /* the moment its last frame shows */
  int      stepTicks;     /* ticks a frame moves on */
  int      warmupFrames;  /* drawn, not counted */
  int      measureFrames; /* drawn and counted */
} Bench3dSpan;

/* The longest the measured part is when the description gives no span, in
 * seconds of the recording. */
#define BENCH3D_SPAN_DEFAULT_QUICK_S 10.0f
#define BENCH3D_SPAN_DEFAULT_FULL_S  40.0f
/* The measured part of the automatic quality check's run (BENCH3D_CHECK),
 * in seconds of the recording: about as many frames at two ticks a frame as
 * the check's 2.25 s draw at 60 frames a second. With no "check" line it is
 * the middle of Quick's part, at Quick's ticks a frame. */
#define BENCH3D_SPAN_DEFAULT_CHECK_S 5.6f
/* The shortest recording a run can be played from, in ms. */
#define BENCH3D_SPAN_SHORTEST_MS 2000u

/* The frames of a run of `length` (BENCH3D_QUICK, _FULL or _CHECK) over a
 * recording totalMs long. The description's span when it gives one, held
 * to the recording; without one, the middle of the recording for Quick and
 * as much of it as BENCH3D_SPAN_DEFAULT_FULL_S for Full. The check without
 * a span of its own plays the middle BENCH3D_SPAN_DEFAULT_CHECK_S of what
 * Quick plays. The warm-up is the
 * frames that lead up to the span, as long as bench3dWarmupSeconds of the
 * recording where it has that much before the span. Moments are whole
 * ticks. False, with out zeroed, for a recording too short to measure. */
bool bench3dPlaySpan(const Bench3dPlay *p, int length, uint32_t totalMs,
                     Bench3dSpan *out);

/* How many frames a run draws in all, the moment of the recording frame i
 * shows (0 the first of the warm-up), and the time a frame moves the world
 * on by, in seconds. */
int      bench3dSpanFrames(const Bench3dSpan *s);
uint32_t bench3dSpanFrameMs(const Bench3dSpan *s, int frame);
float    bench3dSpanStepSeconds(const Bench3dSpan *s);

/* About how long that many runs of the recording take at
 * BENCH3D_SPAN_PLAN_FPS frames a second, with the time to get ready, in
 * seconds: a run is a number of frames, so a faster computer takes less. */
#define BENCH3D_SPAN_PLAN_FPS 60
int bench3dSpanPlanSeconds(const Bench3dSpan *s, int runs);

/* The camera at a moment: on its way from one line's subject to the next's,
 * `share` of the way there (1 once it has arrived). A subject is a player's
 * tank (slot 0 or more), which the drawer finds, or a place and a facing. */
typedef struct Bench3dPlayCam {
  int   fromSlot, toSlot;
  float fromX, fromY, fromHeading;
  float toX, toY, toHeading;
  float share;
  float slide, zoom;
} Bench3dPlayCam;

/* The camera t seconds into the recording: a function of the description
 * and t alone. Before the first line's time it is the first line's. */
void bench3dPlayCamAt(const Bench3dPlay *p, float t, Bench3dPlayCam *out);

#ifdef __cplusplus
}
#endif

#endif /* BENCH3D_PLAY_H */
