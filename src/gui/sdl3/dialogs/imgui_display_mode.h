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
 * Name:          imgui_display_mode.h
 * Purpose:       The Window group at the top of the Settings dialog's
 *                Display tab: windowed, full screen at the desktop's own
 *                resolution, or full screen at a resolution the player
 *                picks from the display's modes, with an Apply button;
 *                and the "Keep this display mode?" box that follows a
 *                change to a resolution and goes back by itself after 15
 *                seconds.
 *
 *                Desktop builds only (display_mode_window.h); not on the
 *                Steam Deck or the touch layout, which are full screen
 *                from the start.
 *********************************************************/

#ifndef IMGUI_DISPLAY_MODE_H
#define IMGUI_DISPLAY_MODE_H

#include "imgui_settings.h"  /* SettingsRenderCtx */

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the group is drawn here at all. */
bool imguiDisplayModeOffered(void);

/* The group, drawn by the Display tab. Apply records the change: the full
 * screen flag in ctx->pendingFullScreen, as the old tick did, and the kind
 * for imguiDisplayModeApplyPending. */
void imguiDisplayModeGroup(SettingsRenderCtx *ctx);

/* The Keep box. Each shell calls it every frame at the top level, outside
 * its Settings window, so it stays up and counts down however the Settings
 * window is moved, changed or closed. A revert records its change in ctx as
 * Apply does. */
void imguiDisplayModeKeepBox(SettingsRenderCtx *ctx);

/* Whether imguiDisplayModeApplyPending has a kind to set. */
bool imguiDisplayModeHasPending(void);

/* After the frame, before the shell acts on ctx->pendingFullScreen: sets
 * the kind recorded this frame on the window, and starts the Keep box when
 * the change needs it. Returns true when there was one, for a shell that
 * has to rebuild its ImGui context for a new window size. */
bool imguiDisplayModeApplyPending(void);

/* The pre-game shell rebuilt its ImGui context after the window changed
 * size: the box opens again rather than counting as closed. */
void imguiDisplayModeSurfaceRebuilt(void);

/* The pre-game Settings window is closing, or the lobby is over. With the
 * Keep box up, the last mode is put back now, outside a frame, as Revert
 * would. */
void imguiDisplayModeDialogClosed(void);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_DISPLAY_MODE_H */
