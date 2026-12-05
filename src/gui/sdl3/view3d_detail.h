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
 *Name:          3D view quality choice
 *Filename:      view3d_detail.h
 *Purpose:
 *  The player's 3D quality: one of the four levels, or
 *  Custom, whose values (Scene3dDetail, scene3d_detail.h)
 *  the player sets one by one in Settings, 3D
 *  (Experimental), Quality details. Custom starts from the
 *  level that was showing the first time it is picked;
 *  after that its own values are kept, in the preferences
 *  too, and come back whenever it is picked again.
 *
 *  Keys, under [WINDOW]: "3D View Quality", 0 to 3 for Low
 *  to Ultra and 4 for Custom, as before Custom was added
 *  for the first four; "3D View Custom Set", Yes once the
 *  Custom values have been made; and one "3D View Custom
 *  ..." key for each Custom value (view3dDetailKey). A
 *  file with no Custom keys reads as never having had
 *  them.
 *
 *  Plain C over the preferences, so the unit tests use it
 *  as the game does.
 *********************************************************/

#ifndef VIEW3D_DETAIL_H
#define VIEW3D_DETAIL_H

#include <stdbool.h>

#include "scene3d/scene3d_detail.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The choices, in the Settings dialog's order: the four levels
 * (SCENE3D_PRESET_*) and Custom. */
#define VIEW3D_QUALITY_CUSTOM  4
#define VIEW3D_QUALITY_CHOICES 5

typedef struct View3dQuality {
  int           choice;      /* SCENE3D_PRESET_* or VIEW3D_QUALITY_CUSTOM */
  bool          chosen;      /* a quality has been chosen: the preferences
                                held one, or one was picked since. One
                                never chosen is Medium and is not written,
                                which is how the automatic check's first
                                offer knows it is due (auto_quality.h) */
  bool          customSet;   /* Custom's values have been made */
  Scene3dDetail custom;      /* Custom's values; the first
                                SCENE3D_DETAIL_CUSTOM of them are read */
} View3dQuality;

/* Medium, never chosen, with no Custom values yet. */
void view3dQualityDefaults(View3dQuality *q);

/* The player picks a choice, which is then a chosen one. Custom picked for
 * the first time takes the values of the level that was showing; after
 * that it keeps its own. */
void view3dQualityPick(View3dQuality *q, int choice);

/* The values Settings shows: the level's, or Custom's. */
void view3dQualityShown(const View3dQuality *q, Scene3dDetail *out);

/* One Custom value changed, by its level (scene3dDetailSetLevel). Nothing
 * unless Custom is the choice. */
void view3dQualitySetCustom(View3dQuality *q, int which, int level);

/* The values the game's 3D view is drawn with: those shown, with the focus
 * blur's kinds drawn in Custom, and the tank's motion and the camera's
 * shake from the player's own settings at every choice. */
void view3dQualityInEffect(const View3dQuality *q, bool tankMotion,
                           bool cameraShake, Scene3dDetail *out);

/* Read from and written to the preferences' [WINDOW] keys. No "3D View
 * Quality" key reads as Medium, never chosen, and a choice never chosen
 * writes no such key. A choice out of range reads as Medium, chosen; a Custom value out of range as the level showing
 * when Custom was made, which is Medium where no key says. */
void view3dQualityRead(View3dQuality *q);
void view3dQualityWrite(const View3dQuality *q);

/* The player's wind setting: whether the wind moves the trees and the
 * ground cover in every 3D view (flags fly either way). Kept under [WINDOW]
 * as "3D View Wind", Yes or No; no key, or anything but No, reads as on. It
 * is a matter of taste and not one of the quality's values: no quality
 * changes it, and it never makes the quality read as Custom. */
#define VIEW3D_WIND_KEY "3D View Wind"
bool view3dWindRead(void);
void view3dWindWrite(bool on);

/* The key a Custom value is kept under, or NULL for a value that is not one
 * of Custom's. */
const char *view3dDetailKey(int which);

/* The game's own choice and Custom values, kept by the front end
 * (gamefront.c) with gameFrontView3dQuality; and the values its 3D view is
 * drawn with now, with the player's tank motion and camera shake
 * settings. */
void gameFrontView3dQualityGet(View3dQuality *q);
void gameFrontView3dQualityPut(const View3dQuality *q);
void gameFrontView3dDetailInEffect(Scene3dDetail *out);

#ifdef __cplusplus
}
#endif

#endif /* VIEW3D_DETAIL_H */
