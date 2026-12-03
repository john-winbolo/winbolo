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
 * Name:          imgui_bench3d.h
 * Purpose:       The Benchmark row at the foot of the
 *                Settings dialog's 3D (Experimental) tab,
 *                and the window its button opens: tick
 *                boxes for the resolutions, skins and
 *                qualities to run, the length, Run, and the
 *                results with Copy and Save. While its runs
 *                go the pre-game dialog's window shows them
 *                in place of the dialog and the window
 *                (bench3d_run.h). Built into the desktop
 *                game only (WINBOLO_SCENE3D).
 *********************************************************/

#ifndef IMGUI_BENCH3D_H
#define IMGUI_BENCH3D_H

#include <SDL3/SDL.h>

#include "imgui_settings.h"  /* SettingsRenderCtx */

#ifdef __cplusplus
extern "C" {
#endif

/* The row, drawn by the 3D tab under its other settings: a button that
 * opens the window, and a line saying what it is. The button cannot be
 * pressed in the in-game overlay (ctx->inGame) or where the 3D view is not
 * available, and the line says why. */
void imguiBench3dSection(SettingsRenderCtx *ctx);

/* The window, drawn by the pre-game dialog each frame at the top level,
 * after its own panel; nothing while it is not up. Its title-bar X, its
 * Close button, Escape, B, or another box opened in its place all close it
 * and leave nothing set. */
void imguiBench3dPopup(SettingsRenderCtx *ctx);

/* Whether runs are going, so the dialog's loop hands its frames to
 * imguiBench3dShellFrame. */
bool imguiBench3dRunning(void);

/* One whole frame of the runs in the dialog's window, events to present,
 * in place of the dialog's own: the runs' picture, the line saying which
 * run it is and how long it has left, and Esc or B to stop them. A quit or
 * the window's close (dialogQuitClassify) stops the runs and sets *close
 * for the dialog to close as it would have; *quitApp is set when it was the
 * whole application that was asked to quit, for a dialog opened from a
 * tool to hand back (imguiSettingsShowInTool). */
void imguiBench3dShellFrame(SDL_Window *window, SDL_Renderer *renderer,
                            bool *close, bool *quitApp);

/* The dialog is closing: any runs are stopped, with everything put back,
 * and the window, the results and the ticks are forgotten. */
void imguiBench3dDialogClosed(void);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_BENCH3D_H */
