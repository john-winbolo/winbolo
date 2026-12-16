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
 * Name:          logviewer_settings.h
 * Purpose:       The host's settings window, as the Log
 *                Viewer is given it.
 *
 *   On its own, with no other header of the viewer's behind
 *   it, so that gamefront.c can include it: logviewer.h
 *   cannot be included there, because the viewer's headers
 *   and src/bolo's define the same names. The stubs of the
 *   builds without the modal viewer (iOS, Android) include
 *   it too, so the compiler checks every copy of the
 *   signature against this one.
 *********************************************************/

#ifndef LOGVIEWER_SETTINGS_H
#define LOGVIEWER_SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The host's settings window, run from the viewer's Settings item (the
 * Options menu, the compact menu, and Preferences in the macOS app menu).
 * WinBolo sets this before logViewerRun; the standalone Log Viewer has no
 * settings window, leaves it NULL, and so shows no item. The live spectator
 * (spectatorRun) shows none either. The function runs its own loop and must
 * return with no ImGui context current. backdrop is the viewer's last frame,
 * to be drawn behind the window so the map stays in sight; NULL when it
 * could not be read back. The viewer owns it and destroys it when the
 * function returns. redraw draws the viewer's frame again, after the skin or
 * the Tile Detail is changed in the window, and returns it as the new
 * backdrop (imguiSettingsShowInTool). */
struct SDL_Texture;
typedef void (*LogViewerSettingsFn)(struct SDL_Texture *backdrop,
                                    struct SDL_Texture *(*redraw)(void));
void logViewerSetSettingsHandler(LogViewerSettingsFn fn);

#ifdef __cplusplus
}
#endif

#endif /* LOGVIEWER_SETTINGS_H */
