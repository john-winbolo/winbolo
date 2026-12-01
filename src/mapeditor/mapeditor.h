/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          mapeditor.h
 * Purpose:
 *   Public API for the WinBolo map editor.
 *********************************************************/

#ifndef MAPEDITOR_H
#define MAPEDITOR_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*********************************************************
 * mapEditorRun — Core editor loop.
 *
 * Takes ownership of the event loop until the user exits.
 * mapPath may be NULL to create a blank 256x256 map.
 * Window and renderer are borrowed, not owned.
 *********************************************************/
void mapEditorRun(SDL_Window *window, SDL_Renderer *renderer, const char *mapPath, bool fromMainMenu);

/* Did the run that just returned end because the player quit, rather than
 * leaving the editor?  Only the embedded caller asks; it hands the answer to
 * windowSetQuitting(). */
bool mapEditorAppQuitRequested(void);

/* The host's settings window, run from the editor's Settings menu item.
 * WinBolo sets this before mapEditorRun; the standalone MapEditor has no
 * settings window, leaves it NULL, and so shows no menu item. The function
 * runs its own loop and must return with no ImGui context current.
 * backdrop is the editor's last frame, to be drawn behind the window so the
 * map stays in sight; NULL when it could not be read back. The editor owns
 * it and destroys it when the function returns. redraw draws that frame
 * again (imguiSettingsShowInTool); the editor passes NULL and its frame
 * stays as it was read. */
typedef void (*MapEditorSettingsFn)(SDL_Texture *backdrop,
                                    SDL_Texture *(*redraw)(void));
void mapEditorSetSettingsHandler(MapEditorSettingsFn fn);

#ifdef __cplusplus
}
#endif

#endif /* MAPEDITOR_H */
