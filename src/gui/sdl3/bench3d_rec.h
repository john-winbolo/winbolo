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
 *Name:          3D Benchmark Recording Player
 *Filename:      bench3d_rec.h
 *Purpose:
 *  Plays the benchmark's recorded game (bench3d_play.h) for
 *  the benchmark's runs (bench3d_run.h), through the Log
 *  Viewer the game embeds: the recording is opened as the
 *  lobby's replay opens one (lvEmbedBegin), moved by whole
 *  ticks (lvEmbedSeekToTime, lvEmbedStepTicks) and drawn by
 *  the viewer's own 3D host (game_view3d.h) with a camera
 *  from the recording's description. There is no reader and
 *  no replay here.
 *
 *  The viewer plays one recording at a time for the whole
 *  program, so while the lobby's replay is open the
 *  recording cannot be (BENCH3D_REC_BUSY). The recording is
 *  read from the game's own folder and played to the screen
 *  alone: nothing of it is sent anywhere, no sound is
 *  played and no setting of the viewer's is saved.
 *
 *  Built into the desktop game only (WINBOLO_SCENE3D).
 *  Every call belongs on the thread that owns the renderer.
 *********************************************************/

#ifndef BENCH3D_REC_H
#define BENCH3D_REC_H

#include <stdbool.h>
#include <stdint.h>

#include <SDL3/SDL.h>

#include "bench3d_play.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the recording and its description, if not open already, with the
 * replay standing still at its start. BENCH3D_REC_OK, or why it is not open
 * (BENCH3D_REC_*); nothing is left open then. */
int bench3dRecOpen(SDL_Renderer *renderer);
bool bench3dRecIsOpen(void);
/* Closes it and gives the viewer back as it was. Takes about half a second,
 * as closing any replay does. Nothing when it is not open. */
void bench3dRecClose(void);

/* The description and the recording's length while it is open. */
const Bench3dPlay *bench3dRecPlay(void);
uint32_t bench3dRecTotalMs(void);

struct Scene3dDetail;

/* Starts a run: the recording at the span's first moment, the 3D view's
 * ground and effects forgotten, drawn at quality (SCENE3D_VIEW_QUALITY_*),
 * or with detail's values when detail is not NULL (a Custom quality). */
void bench3dRecBeginRun(const Bench3dSpan *span, int quality,
                        const struct Scene3dDetail *detail);

/* A frame of getting ready, with the world standing still at the run's
 * first moment and the camera over the whole of the land, so that all of
 * its ground is built before the run starts. NULL until the picture has all
 * its ground; the picture then, and the run can start. */
SDL_Texture *bench3dRecPrepareFrame(int width, int height);

/* Frame `frame` of a run of a fixed number of ticks a frame (0 the first,
 * each one after the last): moves the recording on to the frame's moment
 * and draws it with the description's camera, the world moved on by the
 * span's step. NULL when the view gave no picture; the same frame may then
 * be asked for again. */
SDL_Texture *bench3dRecFrame(int frame, int width, int height);

/* A frame of a run at the game's own speed (Bench3dPlayClock): the
 * recording moved on, never back, to the last whole tick at or before ms,
 * drawn with the description's camera at ms, the world moved on by worldS
 * and the view's clock at ms of the run. NULL when the view gave no
 * picture; it has taken the step all the same. */
SDL_Texture *bench3dRecFrameAt(double ms, float worldS, int width, int height);

/* The last frame's figures from the 3D view: its own time on the CPU in
 * ms, its triangles and its draw calls. */
void bench3dRecFrameStats(float *cpuMs, uint32_t *triangles, int *draws);

/* The moment of the recording now, in ms from its start. */
uint32_t bench3dRecMomentMs(void);

#ifdef __cplusplus
}
#endif

#endif /* BENCH3D_REC_H */
