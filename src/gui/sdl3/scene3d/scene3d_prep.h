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
 *Name:          Scene3D Preparation
 *Filename:      scene3d_prep.h
 *Purpose:
 *  The first time a run of the game shows the 3D view, its
 *  device's pipelines are made, the skin's models and images
 *  read and the ground built, which on a driver with nothing
 *  cached takes seconds. The game makes the pipelines on a
 *  thread of its own and does the rest a small slice a
 *  frame, so the window keeps drawing meanwhile. This is
 *  that preparation's state with nothing drawn: which step
 *  is under way, how far along the whole is, what shows it,
 *  and when the ground is done.
 *
 *  The steps, in order:
 *    PIPELINES  the device's shaders and pipelines;
 *    MODELS     the skin's model files read, a batch a
 *               frame;
 *    IMAGES     the skin's ground, sky and piece images;
 *    GROUND     the first frame of the view that shows,
 *               which builds its ground, until none is
 *               left to build (or no view draws, or it
 *               takes too long). Only behind the loading
 *               screen: under the bar the picture stays 2D
 *               until the view is ready, and the view's
 *               first frame builds its ground as any first
 *               frame does.
 *  A step with nothing to do is passed over, and the bar
 *  counts only the steps that have work.
 *
 *  What shows it (scene3dPrepPresentation):
 *    nothing    the pipelines and the models are both held:
 *               the rest takes a frame or two;
 *    the bar    a slim bar across the top middle over the
 *               2D picture, which stays playable: the
 *               switch was pressed (the key, the menu, the
 *               controller, Settings);
 *    the screen the full loading screen with the logo: the
 *               view was asked for with no press, because
 *               the setting was already on when the menu or
 *               a game opened.
 *  Under the bar the switch may be taken back while it
 *  prepares (scene3dPrepSetWanted): the bar goes, the
 *  preparing finishes quietly, and the next press is then
 *  instant. Pressed again before then, the bar comes back
 *  where it had got to.
 *
 *  Plain C with no renderer, so the unit tests run it
 *  directly.
 *********************************************************/

#ifndef SCENE3D_PREP_H
#define SCENE3D_PREP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCENE3D_PREP_IDLE      0 /* nothing under way, and never started or
                                    let go of */
#define SCENE3D_PREP_PIPELINES 1
#define SCENE3D_PREP_MODELS    2
#define SCENE3D_PREP_IMAGES    3
#define SCENE3D_PREP_GROUND    4
#define SCENE3D_PREP_DONE      5 /* finished, or failed */

#define SCENE3D_PREP_FIRST     SCENE3D_PREP_PIPELINES
#define SCENE3D_PREP_STEPS     4 /* PIPELINES to GROUND */

/* What shows the preparation (see above). */
#define SCENE3D_PREP_SHOW_NONE   0
#define SCENE3D_PREP_SHOW_BAR    1
#define SCENE3D_PREP_SHOW_SCREEN 2

/* The longest WINBOLO_DEBUG_3D_PREP_SLOW may stretch a step, in
 * milliseconds. */
#define SCENE3D_PREP_SLOW_MAX_MS 60000u

/* Frames in a row in the ground step with no view drawn, after which there
 * is no ground to wait for: the setting was turned on where nothing shows the
 * view (Settings over a menu that draws nothing in 3D). */
#define SCENE3D_PREP_GROUND_QUIET_FRAMES 5
/* Frames a view may draw with nothing built and nothing waiting before its
 * ground is taken as all there (a map with nothing in reach). */
#define SCENE3D_PREP_GROUND_EMPTY_FRAMES 3
/* The longest the ground step lasts, in milliseconds: past it the view shows
 * what it has and builds the rest over its own frames. */
#define SCENE3D_PREP_GROUND_MAX_MS 3000u

typedef struct Scene3dPrep {
  int      step;                        /* SCENE3D_PREP_* */
  int      show;                        /* SCENE3D_PREP_SHOW_*, chosen at the
                                           start */
  bool     wanted;                      /* the switch still waits for it */
  bool     needed[SCENE3D_PREP_STEPS];  /* which steps have work, from the
                                           first */
  float    within;                      /* 0 to 1, how far into the step */
  int      framesShown;                 /* frames the screen has been drawn
                                           since it started */
  bool     failed;                      /* finished because the view cannot
                                           be drawn here */
  uint64_t groundSinceMs;               /* when the ground step began */
  bool     groundSeen;                  /* a view drew since the last tick */
  int      groundQuiet;                 /* ticks in a row with no view drawn */
  int      groundEmpty;                 /* views drawn with nothing to build */
} Scene3dPrep;

/* The step's share of the whole bar when every step has work, from what the
 * first switch took (the timing lines of scene3d_view.c and
 * scene3d_skin_host.c): the pipelines about 4 s on a desktop GPU with nothing
 * cached and 14.7 s under lavapipe; the skin's ~170 model files a few ms each
 * on Windows (0.2 to 0.7 s); its images tens of ms; the first ground about
 * 0.25 s. The four add up to 1. 0 for anything that is not a step. */
float scene3dPrepWeight(int step);

/* Whether the preparation is worth showing at all: only when the pipelines
 * or the skin's models are still to be made. */
bool scene3dPrepWorthShowing(bool pipelinesHeld, bool modelsHeld);

/* What shows the preparation when the view is first asked for:
 * SCENE3D_PREP_SHOW_NONE with the pipelines and the models both held, the
 * bar where the ask came from a press of the switch, and the loading screen
 * where it did not (the setting already on when the menu or a game
 * opened). */
int scene3dPrepPresentation(bool pipelinesHeld, bool modelsHeld,
                            bool pressed);

/* Starts it from the first step with work, shown by `show`
 * (SCENE3D_PREP_SHOW_BAR or _SCREEN) and wanted. The images always have
 * work, and the ground has under the loading screen only. Does nothing
 * while it is under way. */
void scene3dPrepStart(Scene3dPrep *p, int show, bool pipelines, bool models);

/* Under way: started and not yet finished. */
bool scene3dPrepRunning(const Scene3dPrep *p);

/* The switch waits for the view (true), or was taken back (false). Under
 * the bar a preparation not wanted goes on quietly; the loading screen is
 * shown until it ends whatever this says, as nothing under it can take the
 * switch back. */
void scene3dPrepSetWanted(Scene3dPrep *p, bool wanted);

/* What to draw for it now: SCENE3D_PREP_SHOW_NONE when it is not under way,
 * or it is under the bar and not wanted. */
int scene3dPrepShowNow(const Scene3dPrep *p);

/* Whether the next slice of work may be done in this frame: at once under
 * the bar, where the 2D picture is drawn meanwhile, and behind the loading
 * screen only once the screen has been drawn, so that it is the first
 * thing seen. */
bool scene3dPrepMayWork(const Scene3dPrep *p);

/* The screen was drawn this frame. */
void scene3dPrepShown(Scene3dPrep *p);

/* How far into the present step, 0 to 1. The bar never goes back: a value
 * below the last is ignored. */
void scene3dPrepSetWithin(Scene3dPrep *p, float within);

/* On to the next step with work, or DONE after the ground. */
void scene3dPrepNext(Scene3dPrep *p);

/* Finished early: the view cannot be drawn on this device. */
void scene3dPrepFail(Scene3dPrep *p);

/* Let go of with nothing finished (the window closing, the device going):
 * back to IDLE, so that a later start begins again from the first step. */
void scene3dPrepCancel(Scene3dPrep *p);

/* How much of the whole is done, 0 to 1: the steps behind and the part of
 * the present one, each by its weight, over the steps that have work. 1 once
 * DONE, 0 while IDLE. */
float scene3dPrepProgress(const Scene3dPrep *p);

/* In the ground step: a view drew a frame with `built` chunks built since it
 * was made and `waiting` still to come. Its ground is all there when nothing
 * waits and some was built, or nothing was built in
 * SCENE3D_PREP_GROUND_EMPTY_FRAMES frames; the step then ends. */
void scene3dPrepGroundFrame(Scene3dPrep *p, int built, int waiting);

/* In the ground step, once a frame from the screen: ends it when no view has
 * drawn for SCENE3D_PREP_GROUND_QUIET_FRAMES frames, or when it has gone on
 * for SCENE3D_PREP_GROUND_MAX_MS. nowMs is any clock in milliseconds. */
void scene3dPrepGroundTick(Scene3dPrep *p, uint64_t nowMs);

/* A debug aid for a computer too fast to see any of this:
 * WINBOLO_DEBUG_3D_PREP_SLOW=<milliseconds> makes each step last at least
 * that long, so the bar and the loading screen can be watched. SlowParse
 * reads the variable's text: 0 (no stretching) for none, empty, not a
 * number or not above 0, and at most SCENE3D_PREP_SLOW_MAX_MS. SlowWithin is
 * how far into a step to show when its work is `within` done and it began
 * sinceMs ago: no further than the stretched time allows. SlowDone is
 * whether a step that began sinceMs ago may end. With slowMs 0 both leave
 * everything as it is. */
uint32_t scene3dPrepSlowParse(const char *text);
float scene3dPrepSlowWithin(float within, uint64_t sinceMs, uint32_t slowMs);
bool scene3dPrepSlowDone(uint64_t sinceMs, uint32_t slowMs);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_PREP_H */
