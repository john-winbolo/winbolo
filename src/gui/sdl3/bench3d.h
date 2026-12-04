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
 *Name:          3D Benchmark
 *Filename:      bench3d.h
 *Purpose:
 *  The parts of the 3D view's benchmark (Settings, 3D
 *  (Experimental), Benchmark) that need no window: the list
 *  of runs from the ticked boxes and how long they take,
 *  the figures from a run's frame times, the camera's path
 *  over the scene as a function of the run's time, and the
 *  results as Markdown and CSV text, and whether its window
 *  is up. bench3d_run.h draws the runs;
 *  dialogs/imgui_bench3d.cpp is the 3D tab's row and the
 *  window.
 *********************************************************/

#ifndef BENCH3D_H
#define BENCH3D_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* How long a run is: Quick or Full, or the short run the automatic quality
 * check makes of one level (auto_quality.h). Each run is a warm-up that is
 * not counted, then the measured part. */
#define BENCH3D_QUICK 0
#define BENCH3D_FULL  1
#define BENCH3D_CHECK 2
float bench3dWarmupSeconds(int length);
float bench3dMeasureSeconds(int length);
/* Whether a frame drawn t seconds into a run of that length is counted: not
 * in the warm-up, when the view may still be making what it draws with. */
bool bench3dFrameCounts(float t, int length);
/* What a run is reckoned to take, over its warm-up and measured part, for
 * the 3D view to get ready for its size, skin and quality, in seconds. */
#define BENCH3D_READY_ALLOW_S 5

/* One run: indices into the caller's lists of resolutions, skins and
 * qualities. */
typedef struct Bench3dRun {
  int res;
  int skin;
  int quality;
} Bench3dRun;

/* Every combination of the ticked boxes, resolution first, then skin, then
 * quality, each in its list's order: the order the runs go in. Writes at
 * most max and returns how many there are in all, which is 0 when a group
 * has nothing ticked. */
int bench3dPlanRuns(const bool *resTicked, int resCount,
                    const bool *skinTicked, int skinCount,
                    const bool *qualityTicked, int qualityCount,
                    Bench3dRun *out, int max);

/* About how long that many runs take, in seconds and in whole minutes
 * (rounded up, at least 1 for any run at all). */
int bench3dPlanSeconds(int runs, int length);
int bench3dPlanMinutes(int runs, int length);

/* The figures from a run's frame times, each the milliseconds from one
 * present to the next. */
typedef struct Bench3dStats {
  int   frames;
  float seconds;   /* the frame times added up */
  float avgFps;    /* frames over seconds */
  float lowFps;    /* 1000 over the mean of the slowest 1% of frames (at
                      least one frame) */
  float minFps;    /* 1000 over the single slowest frame */
  float maxFps;    /* 1000 over the single fastest frame */
  float medianMs;
  float slowMs;    /* the time 19 frames in 20 were faster than */
} Bench3dStats;

/* False, with out zeroed, for no frames. Leaves times as they were. A frame
 * of 0 ms is taken as BENCH3D_SHORTEST_MS. */
#define BENCH3D_SHORTEST_MS 0.001f
bool bench3dStatsFrom(const float *frameMs, int count, Bench3dStats *out);

/* Where the camera is, as the 3D view's free camera has it: the point it
 * looks at in map squares, the way it faces in radians clockwise from
 * north, the slide (0 the chase camera, 1 straight down) and the zoom (the
 * eye's distance as a multiple of the camera rig's own). */
typedef struct Bench3dCam {
  float x, y;
  float heading;
  float slide;
  float zoom;
} Bench3dCam;

/* The camera's path over a map's land: across it from south west to north
 * east at the chase camera's height and angle, a turn about to face back,
 * then back across from high above, looking straight down. */
typedef struct Bench3dPath {
  float fromX, fromY;
  float toX, toY;
} Bench3dPath;

/* The share of a run spent going across behind, and turning about; the
 * rest goes back across from above. */
#define BENCH3D_PATH_ACROSS 0.55f
#define BENCH3D_PATH_TURN   0.10f
/* The zoom the path's top-down part is drawn at. */
#define BENCH3D_PATH_TOP_ZOOM 2.0f

/* The path over the land within box (minX, minY, maxX, maxY, squares),
 * kept a fifth of the box in from each edge. */
void bench3dPathFromBox(const int box[4], Bench3dPath *path);

/* The camera at t seconds into a run that lasts length seconds (warm-up and
 * measured part together): a function of those alone, so the same time
 * gives the same camera. t is held to 0..length. */
void bench3dPathAt(const Bench3dPath *path, float t, float length,
                   Bench3dCam *out);

/* One row of results. */
#define BENCH3D_TEXT 96
typedef struct Bench3dResult {
  int   width, height;
  char  skin[BENCH3D_TEXT];
  char  quality[32];
  bool  ok;
  char  error[BENCH3D_TEXT];   /* why there are no figures, when !ok */
  Bench3dStats stats;
  float cpuMs;      /* the 3D view's own time a frame on the CPU, average */
  float waitMs;     /* time a frame spent in present, average */
  float triangles;  /* triangles a frame, average */
  float draws;      /* draw calls a frame, average */
  float readyS;     /* from the run's start to its first picture */
  float vramMb;     /* the most video memory the 3D view asked for during
                       the run, in MB (scene3d_vram.h), from getting ready
                       to the end */
  int   source;     /* what the run played: BENCH3D_SOURCE_* (bench3d_play.h) */
} Bench3dResult;

/* The columns, in order. */
#define BENCH3D_COL_RES       0
#define BENCH3D_COL_SKIN      1
#define BENCH3D_COL_QUALITY   2
#define BENCH3D_COL_AVG       3
#define BENCH3D_COL_MIN       4
#define BENCH3D_COL_MAX       5
#define BENCH3D_COL_LOW       6
#define BENCH3D_COL_MEDIAN    7
#define BENCH3D_COL_CPU       8
#define BENCH3D_COL_WAIT      9
#define BENCH3D_COL_TRIANGLES 10
#define BENCH3D_COL_DRAWS     11
#define BENCH3D_COL_READY     12
#define BENCH3D_COL_VRAM      13
#define BENCH3D_COLS          14

/* A row's cell as the table shows it: "1920x1080", a name, or a figure
 * ("123.4"); "-" for a figure of a row with none. Triangles and draws are
 * whole numbers with their thousands grouped ("1,234,567"). */
void bench3dCell(const Bench3dResult *r, int col, char *out, size_t cap);

/* A number rounded to a whole one as "%.0f" rounds it, its digits grouped
 * in threes with a comma: 1234567 is "1,234,567", -1000 is "-1,000". The
 * comma is the same in every language. Writes at most cap bytes, always
 * ended. */
void bench3dFormatGrouped(double value, char *out, size_t cap);

/* The last row with figures, or -1 for none: the run the summary line over
 * the table is of. */
int bench3dLastFinished(const Bench3dResult *rows, int count);
/* The same among the rows that played source (BENCH3D_SOURCE_*) alone: a run
 * of the recorded game and a run of the fixed scene draw different things,
 * and the figures of one are not set beside the last run of the other. */
int bench3dLastFinishedOf(const Bench3dResult *rows, int count, int source);

/* The lines above the table, each a label and its value. */
#define BENCH3D_HEADER_MAX 8
/* And lines listed under the table, under a title of their own: the Custom
 * quality's values, when a run drew with them. None when noteCount is 0. */
#define BENCH3D_NOTES_MAX 16
typedef struct Bench3dHeader {
  const char *title;
  int         count;
  const char *label[BENCH3D_HEADER_MAX];
  const char *value[BENCH3D_HEADER_MAX];
  const char *notesTitle;
  int         noteCount;
  const char *noteLabel[BENCH3D_NOTES_MAX];
  const char *noteValue[BENCH3D_NOTES_MAX];
} Bench3dHeader;

/* The header and the table as Markdown: the title, a list of the header's
 * lines, then a table whose columns are padded to line up, so it reads as
 * plain text too. A row with no figures has its error in the first figure's
 * cell. cols names the BENCH3D_COLS columns. Writes at most cap bytes,
 * always ended; returns the length the whole text needs, as snprintf. */
size_t bench3dFormatMarkdown(const Bench3dHeader *h,
                             const char *const cols[BENCH3D_COLS],
                             const Bench3dResult *rows, int count,
                             char *out, size_t cap);

/* The same as CSV: a row of label and value for each header line, an empty
 * row, then the table with a last column for the error. Numbers are not
 * grouped, so a spreadsheet reads them as numbers. Fields with a comma, a
 * quote or a line break are quoted. Same return as above. */
size_t bench3dFormatCsv(const Bench3dHeader *h,
                        const char *const cols[BENCH3D_COLS],
                        const char *errorCol,
                        const Bench3dResult *rows, int count,
                        char *out, size_t cap);

/* Whether the Benchmark window is up, apart from drawing it. The 3D tab's
 * button asks for it; while runs go it is not drawn and the runs have the
 * window, and it comes back with their results when they end. A window that
 * was up on one frame and is not drawn on the next went some other way (its
 * title-bar X, or another box opened in its place), which counts as Close,
 * the same as its Close button, Escape or B. */
typedef enum Bench3dPopupState {
  BENCH3D_POPUP_CLOSED = 0,
  BENCH3D_POPUP_OPENING,   /* asked for: open it this frame */
  BENCH3D_POPUP_OPEN,      /* drawn on the last frame */
  BENCH3D_POPUP_RUNNING    /* runs going: open it again when they end */
} Bench3dPopupState;

typedef struct Bench3dPopup {
  Bench3dPopupState state;
} Bench3dPopup;

/* The button: asks for the window. Nothing if it is up already. */
void bench3dPopupAsk(Bench3dPopup *p);

/* Whether the window should be opened this frame if ImGui does not have it
 * open: it was asked for, or runs it started have ended. */
bool bench3dPopupWantsOpen(const Bench3dPopup *p);

/* Called once a frame while the window is up, after drawing it or trying
 * to: drawn is whether it was drawn this frame, closeAsked whether its
 * Close button, Escape or B was pressed in it. Returns true on the frame it
 * closes, by its own buttons or some other way; the caller then stops any
 * runs, as Escape does over them. Nothing when it is not up. */
bool bench3dPopupStep(Bench3dPopup *p, bool drawn, bool closeAsked);

/* Run was pressed in the window: it gives the window to the runs, and is
 * opened again when they end. */
void bench3dPopupRunStarted(Bench3dPopup *p);

/* Whether the window is up, or will be when runs end. */
bool bench3dPopupIsUp(const Bench3dPopup *p);

/* The Settings dialog closed: the window is forgotten. */
void bench3dPopupForget(Bench3dPopup *p);

#ifdef __cplusplus
}
#endif

#endif /* BENCH3D_H */
