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
 *Name:          Scene3D View Input
 *Filename:      scene3d_view_input.h
 *Purpose:
 *  Inside the 3D view only: everything one frame is drawn
 *  from, read out of an overview snapshot or handed over
 *  piece by piece. scene3d_view.c draws from it and calls
 *  nothing of the sim's, so a program with no sim in it
 *  (the Log Viewer) links the view; the snapshot's reader
 *  is scene3d_view_snapshot.c.
 *********************************************************/

#ifndef SCENE3D_VIEW_INPUT_H
#define SCENE3D_VIEW_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#include "global.h"
#include "client_sim.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"

#include "scene3d_view.h"

typedef struct Scene3dViewInput {
  const OverviewMap       *om;
  const screenTanks       *tanks;
  const screenLgm         *lgms;
  const screenBullets     *bullets;
  const uint8_t           *heights;
  bool                     blackout;
  /* Whether the host can tell that the player's own tank is alive, and
   * whether it is. A tank that is alive and in no list has not died. */
  bool                     haveSelfAlive, selfAlive;
  /* The square an item view watches. */
  bool                     inItemView;
  int                      itemViewX, itemViewY;
  /* Whether what is watched is a pillbox or a base, which stays where it
   * is; otherwise the player whose tank is watched. */
  bool                     itemViewPlace;
  int                      itemViewPlayer;
  /* The player's own fireball while it flies after their tank has died, in
   * squares: the camera follows it as the classic view does. */
  bool                     haveOwnFire;
  float                    ownFireX, ownFireY;
  /* The middle of the classic view's window, for when there is no tank. */
  bool                     haveWindowCentre;
  float                    windowCentreX, windowCentreY;
  /* Pill and base numbers. */
  int                      itemLabelCount;
  const OverviewItemLabel *itemLabels;
  bool                     haveGunsight;
  BYTE                     gunsightX, gunsightY, gunsightPx, gunsightPy;
} Scene3dViewInput;

/* Whether the player has seen nothing of the map yet: a game's first
 * picture, drawn before the client's first tick has filled its memory of
 * the map. The game's view is then drawn black, as it is while the player
 * waits to come back, and not as an empty sky. No map at all (om NULL) is
 * not this. */
static inline bool scene3dViewInputNothingSeen(const OverviewMap *om) {
  return om != NULL && om->seenCount == 0;
}

struct SDL_Texture *scene3dViewRenderInput(Scene3dView *v,
                                           const Scene3dViewInput *in,
                                           int width, int height, float dt);

#endif /* SCENE3D_VIEW_INPUT_H */
