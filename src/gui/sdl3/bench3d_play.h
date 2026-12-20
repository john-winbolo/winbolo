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
 *  A run plays its part of the recording at the game's own
 *  speed, as the fixed scene's runs last a set time: each
 *  frame moves the recording on by as many of the game's
 *  20 ms ticks as the time since the last frame calls for
 *  (Bench3dPlayClock), and the world in the picture (smoke,
 *  water, clouds) by that same time. A run measures the same
 *  stretch of the game on every computer; a faster one draws
 *  more frames of it. A description may instead give a run
 *  a fixed number of ticks a frame: then every run draws
 *  exactly the same frames however fast the computer is, so
 *  two builds can be set beside each other frame for frame,
 *  and a faster computer finishes sooner. bench3d_run.h
 *  draws them.
 *
 *  The description is text, a line each:
 *
 *    # a note
 *    name   Everard Island, six computer players
 *    quick  FROM TO [TICKS]
 *    full   FROM TO [TICKS]
 *    check  FROM TO [TICKS]
 *    camera TIME follow SLOT TILT ZOOM [GLIDE]
 *    camera TIME look X Y FACING TILT ZOOM [GLIDE]
 *
 *  FROM, TO and TIME are seconds of the recording as the
 *  Log Viewer shows them. TICKS is "real" or 0 for the
 *  game's own speed, which it is unless given, or how many
 *  ticks each frame moves on, 1 to BENCH3D_STEP_TICKS_MAX.
 *  "check" is the automatic quality check's run
 *  (BENCH3D_CHECK). SLOT is a player's number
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
 * the step for a jump and drops its smoke and wrecks. It is also the most a
 * frame of a run at the game's own speed catches up: a frame that took
 * longer than this many ticks moves the game on by this many, so on a
 * computer drawing fewer than 10 frames a second the game plays slower than
 * its own speed rather than in ever larger jumps. */
#define BENCH3D_STEP_TICKS_MAX 5
/* TICKS for the game's own speed. */
#define BENCH3D_STEP_REAL 0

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
  int   spanTicks[3];             /* ticks a frame, BENCH3D_STEP_REAL for the
                                     game's own speed */
  int   keyCount;                 /* at least 1, in order of time */
  Bench3dPlayKey keys[BENCH3D_PLAY_KEYS_MAX];
} Bench3dPlay;

/* The camera of a recording with no description: behind the first player's
 * tank, as the Log Viewer opens. */
#define BENCH3D_PLAY_DEFAULT_SLIDE 0.30f
#define BENCH3D_PLAY_DEFAULT_ZOOM  1.0f
#define BENCH3D_PLAY_DEFAULT_GLIDE 1.0f

/* The description of a recording that has none: no name, no spans given,
 * every run at the game's own speed and the camera following player 0. */
void bench3dPlayDefaults(Bench3dPlay *p);

/* Reads a description's text (len bytes, not ended) over the defaults. A
 * line that cannot be read is left out and counted; the number of such lines
 * is returned, 0 for a text read whole, and *badLine, when not NULL, is the
 * first of them counted from 1 (0 for none). The camera's lines are put in
 * order of time; with none the default camera stays. NULL or empty text
 * gives the defaults. */
int bench3dPlayParse(const char *text, size_t len, Bench3dPlay *p,
                     int *badLine);

/* The part of the recording one run plays. */
typedef struct Bench3dSpan {
  uint32_t seekMs;        /* the moment its first frame shows: where the
                             warm-up starts */
  uint32_t fromMs;        /* the moment its first measured frame shows */
  uint32_t toMs;          /* the moment its last frame shows */
  int      stepTicks;     /* ticks a frame moves on, BENCH3D_STEP_REAL for
                             the game's own speed */
  int      warmupFrames;  /* drawn, not counted; 0 at the game's own speed,
                             where the warm-up is seekMs to fromMs */
  int      measureFrames; /* drawn and counted; 0 at the game's own speed,
                             where the measured part is fromMs to toMs */
} Bench3dSpan;

/* The shortest recording a run can be played from, in ms. */
#define BENCH3D_SPAN_SHORTEST_MS 2000u

/* The part of the recording a run of `length` (BENCH3D_QUICK, _FULL or
 * _CHECK) plays, over a recording totalMs long. The description's span when
 * it gives one, held to the recording; without one, a measured part as long
 * as bench3dMeasureSeconds (the fixed scene's), from the middle of the
 * recording for Quick and from the warm-up's end for Full. The check
 * without a span of its own plays the middle bench3dMeasureSeconds of what
 * Quick plays, at Quick's speed. The warm-up is the part that leads up to
 * the span, as long as bench3dWarmupSeconds where the recording has that
 * much before the span. Moments are whole ticks. False, with out zeroed,
 * for a recording too short to measure. */
bool bench3dPlaySpan(const Bench3dPlay *p, int length, uint32_t totalMs,
                     Bench3dSpan *out);

/* Whether the run plays at the game's own speed. */
bool bench3dSpanRealTime(const Bench3dSpan *s);
/* The seconds of the game the run plays, warm-up included. */
float bench3dSpanSeconds(const Bench3dSpan *s);

/* For a run of a fixed number of ticks a frame: how many frames it draws in
 * all, the moment of the recording frame i shows (0 the first of the
 * warm-up), and the time a frame moves the world on by, in seconds. 0, the
 * span's first moment and 0 for a run at the game's own speed. */
int      bench3dSpanFrames(const Bench3dSpan *s);
uint32_t bench3dSpanFrameMs(const Bench3dSpan *s, int frame);
float    bench3dSpanStepSeconds(const Bench3dSpan *s);

/* About how long that many runs of the recording take, with the time to get
 * ready, in seconds: at the game's own speed the seconds of the game each
 * plays; at a fixed number of ticks a frame its frames at
 * BENCH3D_SPAN_PLAN_FPS frames a second, so a faster computer takes less. */
#define BENCH3D_SPAN_PLAN_FPS 60
int bench3dSpanPlanSeconds(const Bench3dSpan *s, int runs);

/* Where a run at the game's own speed stands. The game's time goes on by
 * each frame's own time, held to BENCH3D_STEP_TICKS_MAX ticks a frame; the
 * recording moves on by whole ticks behind it. */
typedef struct Bench3dPlayClock {
  double   ms;      /* the moment shown, in ms of the recording: between two
                       ticks while frames come faster than ticks */
  uint32_t tickMs;  /* the moment the recording stands at: the last whole
                       tick at or before ms */
} Bench3dPlayClock;

/* The clock at the run's first moment, seekMs. */
void bench3dPlayClockStart(const Bench3dSpan *s, Bench3dPlayClock *c);

/* The next frame, elapsedS seconds after the last: the game's time moved on
 * by that (no more than BENCH3D_STEP_TICKS_MAX ticks of it, and never past
 * toMs). Returns how many ticks the recording steps on; *worldS, when not
 * NULL, is the seconds the world in the picture moves on. */
int bench3dPlayClockStep(const Bench3dSpan *s, Bench3dPlayClock *c,
                         float elapsedS, float *worldS);

/* Whether the clock has shown the span's last moment, and whether the
 * moment it shows is in the measured part. */
bool bench3dPlayClockDone(const Bench3dSpan *s, const Bench3dPlayClock *c);
bool bench3dPlayClockMeasures(const Bench3dSpan *s, const Bench3dPlayClock *c);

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
 * and t alone, so runs of every length, and at either speed, see the same
 * place at the same moment. Before the first line's time it is the first
 * line's. */
void bench3dPlayCamAt(const Bench3dPlay *p, float t, Bench3dPlayCam *out);

#ifdef __cplusplus
}
#endif

#endif /* BENCH3D_PLAY_H */
