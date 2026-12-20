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
 * Name:          dialog_prefs_pump.h
 * Purpose:       The preferences' once-a-frame work for a dialog that runs
 *                its own loop, and what the dialog does when preferences
 *                from WinBolo.net move its window in or out of full screen.
 *********************************************************/

#ifndef DIALOG_PREFS_PUMP_H
#define DIALOG_PREFS_PUMP_H

#include "imgui_dialog_utils.h"
#include "../../imgui_theme.h"

/* gamefront.h, whose other includes must not come before every dialog's
 * own. */
extern "C" void gameFrontPumpDirty(void);

/* Makes the open dialog's scale, style and fonts again for the size the
 * window has now, after it went in or out of full screen under the dialog.
 * Between Present and the next NewFrame. Clear first: the font loaders only
 * append. The style starts again from its defaults because ScaleAllSizes
 * compounds. */
static inline float dialogRebuildForWindow(SDL_Window *window) {
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) { w = 1024; h = 768; }
    const float s = dialogComputeScale(w, h);
    ImGui::GetIO().Fonts->Clear();
    ImGui::GetStyle() = ImGuiStyle();
    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    dialogApplyScaling(s);
    return s;
}

/* gameFrontPumpDirty from a dialog's loop. True when preferences that came
 * from WinBolo.net took the window in or out of full screen, so the dialog
 * must be laid out again for the new size. */
static inline bool dialogPumpPrefsMovedWindow(SDL_Window *window) {
    const SDL_WindowFlags was = SDL_GetWindowFlags(window);
    gameFrontPumpDirty();
    return ((was ^ SDL_GetWindowFlags(window)) & SDL_WINDOW_FULLSCREEN) != 0;
}

#endif /* DIALOG_PREFS_PUMP_H */
