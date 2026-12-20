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
 *Name:          Map Preview Mode
 *Filename:      map_preview_mode.c
 *Purpose:
 *  See map_preview_mode.h. Read from the preferences on
 *  every call rather than kept here, so a preferences file
 *  taken from WinBolo.net is what the next frame shows.
 *********************************************************/

#include "map_preview_mode.h"

#include "../../common/prefs.h"

bool mapPreviewModeIs3d(void) {
  char buff[8];
  buff[0] = '\0';
  prefsGetString(MAP_PREVIEW_MODE_SECTION, MAP_PREVIEW_MODE_KEY, "No", buff,
                 sizeof(buff));
  return buff[0] == 'Y' || buff[0] == 'y';
}

void mapPreviewModeSet3d(bool on) {
  prefsSetString(MAP_PREVIEW_MODE_SECTION, MAP_PREVIEW_MODE_KEY,
                 on ? "Yes" : "No");
}
