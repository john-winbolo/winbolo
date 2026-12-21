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
 * Name:          view3d_rules.h
 * Purpose:       One of the desktop 3D view's layout rules
 *                (sdl3imgui.cpp), apart from ImGui and SDL.
 *
 *   A game whose server withholds the overview (classic mode,
 *   or an overview window of None) needs the classic HUD, so
 *   the 3D view is always in the classic window there.
 *
 *   Logic only, no SDL, so it compiles into the unit test
 *   binary.
 *********************************************************/

#ifndef VIEW3D_RULES_H
#define VIEW3D_RULES_H

#include <stdbool.h>

/* Whether the 3D view is drawn in the classic window rather than the full
   screen layout.
   on: the 3D view is up.
   askedClassic: the layout the player asked for is the classic window.
   overviewWithheld: the server withholds the overview.
   tablet: a tablet layout, which has no classic window. */
static inline bool view3dLayoutIsClassic(bool on, bool askedClassic,
                                         bool overviewWithheld, bool tablet) {
  return on && (askedClassic || overviewWithheld) && !tablet;
}

#endif /* VIEW3D_RULES_H */
