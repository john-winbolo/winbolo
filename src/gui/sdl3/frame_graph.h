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
 *Name:          Frame Time Graph
 *Filename:      frame_graph.h
 *Purpose:
 *  The frame-time graph's figures, with no window: the time
 *  each of the last FRAME_GRAPH_FRAMES frames took and how
 *  much of it was spent waiting (in present, and in the
 *  frame cap's sleep), kept in a ring that is never
 *  allocated; the figures drawn beside it (the last frame,
 *  the slowest, the 1% low); the scale its bars are drawn
 *  to; and a run's frames gathered into a few bars for the
 *  benchmark's results.
 *
 *  The game keeps one (frameGraphGame), filled once a frame
 *  by its loop whether or not it is shown, so it has a
 *  history the moment it is turned on; the benchmark keeps
 *  another for its runs. dialogs/imgui_frame_graph.h draws
 *  them.
 *
 *  Plain C, so the unit tests use it as the game does.
 *********************************************************/

#ifndef FRAME_GRAPH_H
#define FRAME_GRAPH_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The frames kept: six seconds at 60 a second. */
#define FRAME_GRAPH_FRAMES 360

typedef struct FrameGraph {
  float frameMs[FRAME_GRAPH_FRAMES];  /* each frame's whole time */
  float waitMs[FRAME_GRAPH_FRAMES];   /* the part of it spent waiting */
  int   next;                         /* where the next frame goes */
  int   count;                        /* frames kept, at most all */
} FrameGraph;

void frameGraphClear(FrameGraph *g);

/* A frame that took frameMs, waitMs of it waiting. The oldest kept is
 * dropped once the ring is full. Times under 0 are taken as 0, and a wait
 * longer than its frame as the whole frame. */
void frameGraphAdd(FrameGraph *g, float frameMs, float waitMs);

/* Frame i of those kept, 0 the oldest and frameGraphCount - 1 the newest.
 * False, with nothing written, for an i that is not kept. */
int  frameGraphCount(const FrameGraph *g);
bool frameGraphAt(const FrameGraph *g, int i, float *frameMs, float *waitMs);

/* The figures of the frames kept. */
typedef struct FrameGraphStats {
  int   frames;
  float lastMs;     /* the newest frame */
  float avgMs;
  float worstMs;    /* the slowest frame kept */
  float lowFps;     /* 1000 over the mean of the slowest 1% of the frames
                       kept, at least one frame: the 1% low */
  float avgFps;     /* frames over their time */
  float waitShare;  /* the share of the time spent waiting, 0 to 1 */
} FrameGraphStats;

/* False, with out zeroed, for no frames. Nothing is allocated. */
bool frameGraphStatsOf(const FrameGraph *g, FrameGraphStats *out);

/* The time the top of the graph stands for: the first of 20, 33.3, 50,
 * 66.7, 100, 200, 500 and 1000 ms that the slowest frame fits under, and
 * that is at least twice the display's interval (refreshMs; 0 or less for
 * not known) so its guide line is no higher than half way up; 2000 for
 * anything slower still. */
float frameGraphScaleMs(float worstMs, float refreshMs);

/* A run's frame times gathered into n bars for a small graph: each the
 * slowest frame in its share of the run, in order. With fewer frames than
 * bars the frames are spread over them. All 0 for no frames. Returns the
 * slowest frame of all. */
float frameGraphSpark(const float *frameMs, int count, float *out, int n);

/* The game's own graph, and whether it is shown over the game. Off when the
 * game starts; not kept in the preferences. */
FrameGraph *frameGraphGame(void);
bool frameGraphShown(void);
void frameGraphSetShown(bool shown);

/* The key that shows and hides it, a scancode kept as [KEYS] "Frame Graph"
 * with the game's other keys: F2 (SDL_SCANCODE_F2) until the player chooses
 * another in Key Setup, 0 for no key. Read gives the default for a file
 * with no such key and for a value that is not a scancode. */
#define FRAME_GRAPH_KEY_DEFAULT 59
int  frameGraphKeyRead(void);
void frameGraphKeyWrite(int scancode);

#ifdef __cplusplus
}
#endif

#endif /* FRAME_GRAPH_H */
