/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * view3d_setting.h - the game's 3D View setting and the key that switches it,
 * for the Log Viewer and the map editor, so the 2D/3D key means the same in
 * them as in the game: each opens in the view the setting says, and a press
 * of the key changes the view and the setting together.
 *
 * Two bodies, one for each kind of program:
 *   WinBolo (Watch a Log, spectating, the editor from the welcome screen)
 *       sdl3imgui.cpp: the game's own setting (gameFrontView3d), its key
 *       (keys.kiView3d, from Key Setup) and its controller binding.
 *   the LogViewer and MapEditor programs
 *       view3d_setting_prefs.c: the same two settings ([WINDOW] "3D View" and
 *       [KEYS] "3D View"), read from and written to the preferences file the
 *       game shares with them (common/prefs.h). Keyboard only.
 *
 * Whether the 3D view can be drawn is the caller's own question: these say
 * nothing about it.
 */

#ifndef VIEW3D_SETTING_H
#define VIEW3D_SETTING_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The saved choice: true for the 3D view. */
bool view3dSettingOn(void);

/* Saves a new choice. In WinBolo, where the game cannot draw the 3D view,
   the setting is left as it is. */
void view3dSettingSet(bool on);

/* Whether the event is a press of the 2D/3D key (not a repeat) or, in
   WinBolo, of the controller's binding for it. False in WinBolo's tablet
   mode, where the game offers no switch. Whether a text field has the
   keyboard is the caller's to check, in its own ImGui context. */
bool view3dSettingIsSwitchPress(const SDL_Event *ev);

/* The name of the key, for a menu or a tooltip; NULL when no key is set. */
const char *view3dSettingKeyName(void);

#ifdef __cplusplus
}
#endif

#endif /* VIEW3D_SETTING_H */
