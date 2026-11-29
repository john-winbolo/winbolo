/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * view3d_switch.h - the 2D/3D switch (the 3D view key, the controller's 3D
 * view binding and the lobby replay's view button) on the screens outside a
 * game: the main menu and the dialogs that draw its background game, and the
 * lobby. Each changes the saved 3D View setting, as the key does in a game,
 * and every picture that follows the setting changes with it. Where the 3D
 * view cannot be drawn the setting is left as it is and a notice says why.
 * The game's own frame reads the key itself (sdl3imgui.cpp).
 *
 * Defined in sdl3imgui.cpp; a build without the 3D view has calls that do
 * nothing.
 */

#ifndef VIEW3D_SWITCH_H
#define VIEW3D_SWITCH_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Changes the setting where the view can be drawn, or puts up the notice. */
void sdl3ImguiView3dSwitch(void);

/* One event from a screen's loop, after any key capture of its own has had
   it: a press of the key or the controller binding switches, unless a text
   field has the keyboard, Key Setup is waiting for a key or a button, or the
   3D view is not offered (tablet mode). True when it switched. Called
   between frames of an ImGui context, which is the one whose text fields
   count. */
bool sdl3ImguiView3dSwitchEvent(const SDL_Event *ev);

/* Draws the notice of the last switch that could not be made, while it is
   up, over the current ImGui frame. */
void sdl3ImguiView3dSwitchNotice(void);

#ifdef __cplusplus
}
#endif

#endif /* VIEW3D_SWITCH_H */
