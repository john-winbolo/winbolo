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
 *Name:          Settings Skin Turntable
 *Filename:      settings_skin_turntable.h
 *Purpose:
 *  The Settings window's Skin row's 3D preview, as one
 *  ImGui widget: a square SETTINGS_SKIN_TURNTABLE_FONTS
 *  font sizes a side with the turntable
 *  (skin_turntable_3d.h) of the skin highlighted in the
 *  picker, a spinner while a newly highlighted skin is made
 *  ready, and under it, for a skin of 2D art alone, a line
 *  saying it does not change the 3D view. A drag across it
 *  turns it by hand; a click stops it turning or starts it
 *  again. It takes no stop of the keyboard's or the
 *  controller's focus.
 *
 *  It lays itself out at the cursor and takes
 *  settingsSkinTurntableWidth() across, so a host puts it
 *  wherever its row has room: beside the picker or under
 *  the tile strip.
 *
 *  Built into the desktop game only (WINBOLO_SCENE3D).
 *********************************************************/

#ifndef SETTINGS_SKIN_TURNTABLE_H
#define SETTINGS_SKIN_TURNTABLE_H

#define SETTINGS_SKIN_TURNTABLE_FONTS 13.0f

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the turntable is drawn at all: the 3D view can be drawn in this
 * window. Where it cannot, the row is left as it is without it. */
bool settingsSkinTurntableAvailable(void);

/* How wide the turntable is, in the window's units. */
float settingsSkinTurntableWidth(void);

/* Draws it at the cursor, for the picker's row rowId at rowPath (rowId ""
 * the Default row), or with rowId NULL for the skin the game draws. */
void settingsSkinTurntable(const char *rowId, const char *rowPath);

#ifdef __cplusplus
}
#endif

#endif /* SETTINGS_SKIN_TURNTABLE_H */
