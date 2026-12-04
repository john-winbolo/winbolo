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
 *Name:          3D Benchmark Runs
 *Filename:      bench3d_run.h
 *Purpose:
 *  Draws the 3D view's benchmark runs one after another in
 *  the window that shows the Settings dialog, and times
 *  them.
 *
 *  The runs play one of two things (bench3dRunSetSource).
 *  The recorded game, which they play unless told otherwise:
 *  a recording shipped with the game (bench3d_play.h), with
 *  its tanks, shells, explosions, mines and flooding, played
 *  through the embedded Log Viewer (bench3d_rec.h) at the
 *  game's own speed: a run is the same stretch of the game
 *  on every computer, and measures the frames drawn in it.
 *  Its description may give a fixed number of ticks a frame
 *  instead, and then every run draws the same frames and a
 *  run is a number of frames, not a number of seconds.
 *  Or the fixed scene: a map shipped with the game
 *  (BENCH3D_SCENE_PATH) drawn whole through a map preview's
 *  3D picture (map_preview_3d.h) held to a fixed scene: no
 *  game, no players. The camera follows bench3dPathAt by the
 *  run's own time, and the view's clock starts at the same
 *  time on every run. When the recording cannot be played
 *  (it is missing, this build cannot read it, or the lobby's
 *  replay is open) the runs play the fixed scene instead and
 *  bench3dRunPlayed says so. Neither uses the network.
 *
 *  Each run asks for its skin (the active skin, changed for
 *  the run alone and never saved), its quality (given to
 *  the picture alone) and its size (the picture's own
 *  target, shown scaled to the window). VSync is off for the
 *  runs. Everything is put back when the last run ends, when
 *  the player stops them and when the window closes
 *  (bench3dRunStop): the skin the player chose, VSync as it
 *  was. Nothing is written to the preferences. The 3D view
 *  the runs drew with is kept for the next start until
 *  bench3dRunRelease. The menu's background game gives up
 *  its 3D view for the runs and makes it again afterwards.
 *
 *  A run is: getting ready (the view made, the skin's
 *  models and the whole scene's ground built), a warm-up
 *  that is not counted, then the measured part. The frame
 *  time is from one present to the next, the wait the time
 *  spent inside present.
 *
 *  Built into the desktop game only (WINBOLO_SCENE3D).
 *  Every call belongs on the thread that owns the renderer.
 *********************************************************/

#ifndef BENCH3D_RUN_H
#define BENCH3D_RUN_H

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "bench3d.h"
#include "scene3d/scene3d_detail.h"
#include "bench3d_play.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The scene: a map shipped with the game, with forest, water, buildings
 * and open ground, and its name as the results give it. */
#define BENCH3D_SCENE_PATH "data/maps/Everard Island.map"
#define BENCH3D_SCENE_NAME "Everard Island"

/* The most runs one start takes. */
#define BENCH3D_RUNS_MAX 64

/* What one run draws. */
#define BENCH3D_ID_MAX 160
typedef struct Bench3dRunSpec {
  int  width, height;
  char skinId[BENCH3D_ID_MAX];   /* the skin's id, "" for Default */
  char skinName[BENCH3D_TEXT];
  int  quality;                  /* SCENE3D_VIEW_QUALITY_* */
  char qualityName[32];
  /* The player's Custom values, drawn in place of the quality's when
     detailOn (MapPreview3dFixed). */
  bool          detailOn;
  Scene3dDetail detail;
} Bench3dRunSpec;

/* The words a row with no figures gives for why. */
typedef struct Bench3dRunTexts {
  const char *stopped;    /* the player stopped it */
  const char *noSkin;     /* the skin's files could not be opened */
  const char *noMap;      /* the scene's map could not be read */
  const char *noView;     /* no 3D view could be made */
  const char *notReady;   /* still not ready after BENCH3D_READY_MAX_S */
  const char *noPicture;  /* the view stopped giving pictures */
} Bench3dRunTexts;

/* The longest a run waits to be ready, and the longest the view may give no
 * picture once it has, in seconds. */
#define BENCH3D_READY_MAX_S   180
#define BENCH3D_NO_PICTURE_S  3

/* What the runs started next are asked to play: BENCH3D_SOURCE_RECORDING,
 * as it is to begin with, or BENCH3D_SOURCE_SCENE. */
void bench3dRunSetSource(int source);
int  bench3dRunAskedSource(void);

/* Starts count runs of the given length (BENCH3D_QUICK, _FULL or _CHECK), dropping
 * the results of any before. texts must last until the runs end. False,
 * with nothing started, for no runs or with runs already going. One run of
 * one spec is one measured pass at a level: its figures are the one row of
 * bench3dRunResults once bench3dRunActive is false again. */
bool bench3dRunStart(SDL_Renderer *renderer, const Bench3dRunSpec *runs,
                     int count, int length, const Bench3dRunTexts *texts);

/* What the last runs started played. */
typedef struct Bench3dRunPlayed {
  int  asked;    /* BENCH3D_SOURCE_* asked for */
  int  source;   /* BENCH3D_SOURCE_* played: every row of the results */
  int  why;      /* BENCH3D_REC_*: why not the recording, when it was asked
                    for and source is the fixed scene */
  char name[BENCH3D_PLAY_NAME];  /* the recording's name from its
                                    description, "" for none */
  Bench3dSpan span;              /* the frames of each run of the recording */
} Bench3dRunPlayed;
void bench3dRunPlayed(Bench3dRunPlayed *out);

/* About how long that many runs of that length take when asked to play
 * source, in seconds and in whole minutes (rounded up, at least 1 for any
 * run at all): bench3dPlanSeconds for the fixed scene, and for the
 * recording bench3dSpanPlanSeconds of the spans its description gives. */
int bench3dRunPlanSeconds(int runs, int length, int source);
int bench3dRunPlanMinutes(int runs, int length, int source);

/* Whether runs are going: the window shows them in place of the dialog. */
bool bench3dRunActive(void);

/* This frame of the runs, drawn on renderer over the whole of outW x outH
 * (the window's size in render coordinates): the run's picture scaled to
 * fit, keeping its shape. Moves on to the next run, or ends them, as their
 * time comes. Call once a frame before bench3dRunPresent, with the window
 * cleared. */
void bench3dRunFrame(SDL_Renderer *renderer, int outW, int outH);

/* Presents the frame (SDL_RenderPresent) and times it. Use in place of
 * SDL_RenderPresent while runs are going. */
void bench3dRunPresent(SDL_Renderer *renderer);

/* Ends the runs where they are and puts everything back. A run part way
 * through is given a row saying it was stopped; the rows before it keep
 * their figures. Nothing happens with no runs going. */
void bench3dRunStop(void);

/* Stops any runs (bench3dRunStop) and gives up the 3D view kept for the
 * next ones. Call when the window that showed them closes. */
void bench3dRunRelease(void);

/* Where the runs are, for the line shown over them. */
typedef struct Bench3dRunStatus {
  int                   index;    /* 0 for the first */
  int                   count;
  const Bench3dRunSpec *spec;
  bool                  ready;    /* false while getting ready */
  float                 secondsLeft;  /* of this run, warm-up included; for
                                         the recording, its game time left
                                         (or, at a fixed number of ticks a
                                         frame, its frames left) at the pace
                                         so far */
} Bench3dRunStatus;
bool bench3dRunStatus(Bench3dRunStatus *out);

/* The rows of the last runs, in the order they ran, kept after the runs
 * end until bench3dRunClearResults or the next start. */
const Bench3dResult *bench3dRunResults(int *count);
/* How many runs were asked for, and the length they had. */
int  bench3dRunAsked(void);
int  bench3dRunLength(void);
/* Whether the last runs were stopped before the end. */
bool bench3dRunWasStopped(void);
void bench3dRunClearResults(void);

/* The frame times of the run under way, its warm-up included, for the
 * graph drawn over it (frame_graph.h); empty while a run gets ready. */
const struct FrameGraph *bench3dRunGraph(void);

/* A finished row's frames as BENCH3D_SPARK_BARS bars for the small graph in
 * its row of the results, each the slowest frame of its share of the run,
 * and the slowest frame of all. False for a row with no figures. */
#define BENCH3D_SPARK_BARS 48
bool bench3dRunSpark(int row, const float **bars, float *worstMs);

/* The automatic quality check's way in (auto_quality.h): one short run
 * (BENCH3D_CHECK) of one level, at the given size, with the skin the player
 * has and the scene the benchmark draws, whatever that scene is made from.
 * It is a run like any other (bench3dRunActive, bench3dRunFrame,
 * bench3dRunPresent, bench3dRunStop) and drops the rows of the runs before
 * it. False, with nothing started, as bench3dRunStart. */
bool bench3dRunCheckStart(SDL_Renderer *renderer, int width, int height,
                          int quality, const char *qualityName,
                          const Bench3dRunTexts *texts);

/* What that run measured, once it has ended. */
typedef struct Bench3dCheckReading {
  bool  ok;        /* false for a run with no figures: stopped, or its view
                      could not be made or gave no picture */
  int   frames;
  float avgFps;
  float medianMs;
  float slowMs;    /* the time 19 frames in 20 were faster than */
  float waitMs;    /* time a frame spent in present, average */
  bool  vsyncOn;   /* VSync could not be turned off for the run */
} Bench3dCheckReading;
/* False, with out zeroed, when the last start was not a check's run or it
 * is still going. */
bool bench3dRunCheckReading(Bench3dCheckReading *out);

#ifdef __cplusplus
}
#endif

#endif /* BENCH3D_RUN_H */
