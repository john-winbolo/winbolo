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
 * Name:          imgui_autoq.h
 * Purpose:       The automatic 3D quality check's buttons,
 *                boxes and lines (auto_quality.h has its
 *                rules): "Choose for me" beside the quality
 *                on the Settings dialog's 3D tab, the
 *                question asked before every check (the
 *                first-time offer made when the 3D view
 *                first comes up in a single player game is
 *                the same question), the lines over its
 *                runs, the box saying what it came to with
 *                Put it back, and the line for the last
 *                check.
 *
 *                The check's runs are the benchmark's
 *                (bench3d_run.h) and have the window to
 *                themselves the same way: the loop that
 *                owns the window hands its frames to
 *                imguiBench3dShellFrame while
 *                imguiBench3dRunning, which also moves the
 *                check from one level to the next. Built
 *                into the desktop game only
 *                (WINBOLO_SCENE3D).
 *********************************************************/

#ifndef IMGUI_AUTOQ_H
#define IMGUI_AUTOQ_H

#include <SDL3/SDL.h>

#include "imgui_settings.h"  /* SettingsRenderCtx */

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

/* The button, drawn by the 3D tab on the quality's own row, and under the
 * row the line for the last check. In a network game the button cannot be
 * pressed and its tooltip says why. Pressed, it asks first, in a small box
 * that says what the check does (and, over Custom, that a level will take
 * its place); on the menu the button draws that box and the one saying what
 * the check came to, in a game imguiAutoQualityGameFrame does. */
void imguiAutoQualityButton(SettingsRenderCtx *ctx);
void imguiAutoQualityLine(SettingsRenderCtx *ctx);

/* The last check alone, dimmed, on a line of its own: what it chose, at
 * about what rate and at what size. Nothing when no check has been made.
 * The Benchmark window shows it over its tick boxes. And the same as text
 * for the System Info window's row: false, with out empty, for no check. */
void imguiAutoQualityLastLine(void);
bool imguiAutoQualityLastText(char *out, size_t cap);

/* Whether a check is under way, from its first run's start to its
 * outcome. */
bool imguiAutoQualityActive(void);

/* Called while a check is under way and no run is going: takes the reading
 * of the run that ended and starts the next level's, or ends the check and
 * sets the quality. True when a run is going afterwards. */
bool imguiAutoQualityAdvance(void);

/* The two lines over a check's run, in place of the benchmark's: that the
 * quality is being checked, and which run of the most there can be, with
 * how to stop. Drawn into the current ImGui window. */
void imguiAutoQualityRunLines(void);

/* A game's frame: makes the first-time offer when it is due (the 3D view
 * showing, in a game the player can pause, with no quality ever chosen and
 * nothing else up), and draws the question and the outcome's box of a check
 * asked for in the game, from the offer or from Settings. Call once a frame
 * inside the game's ImGui frame, after the Settings panel. */
void imguiAutoQualityGameFrame(struct ClientSim *cs, bool view3dShowing,
                               bool canPause, bool otherBoxUp);

/* Whether the question or the outcome's box is up in a game, or a check is
 * under way in one: the game is held paused meanwhile with the Settings
 * panel's pause, from the question until the outcome's box is closed. */
bool imguiAutoQualityHoldsGame(void);

/* The game's loop, at the top of a frame: when a check started in the game
 * is under way, draws one whole frame of it in the game's window in place
 * of the game's own and returns true. */
bool imguiAutoQualityGameShell(SDL_Window *window, SDL_Renderer *renderer);

/* Ends a check under way where it is, as stopped, with no box to say so:
 * the dialog that started it is closing. The menu's question and outcome
 * box go too. */
void imguiAutoQualityCancel(void);

/* The game view closed: a check it started is ended the same way, and a
 * question or outcome still up in it is put away. */
void imguiAutoQualityGameClosed(void);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_AUTOQ_H */
