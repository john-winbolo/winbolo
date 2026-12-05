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
 *Name:          Scene3D View Snapshot
 *Filename:      scene3d_view_snapshot.c
 *Purpose:
 *  scene3dViewRender: reads an overview snapshot into the
 *  view's input and draws it. The one file of the view that
 *  calls the sim's snapshot accessors.
 *********************************************************/

#include <string.h>

#include "client_command.h"
#include "client_sim.h"

#include "scene3d_view.h"
#include "scene3d_view_input.h"

struct SDL_Texture *scene3dViewRender(Scene3dView *v,
                                      const struct OverviewSnapshot *snap,
                                      bool deathShown, int width, int height,
                                      float dt) {
  Scene3dViewInput in;
  memset(&in, 0, sizeof in);
  in.om = overviewSnapshotMap(snap);
  in.tanks = overviewSnapshotTanks(snap);
  in.lgms = overviewSnapshotLgms(snap);
  in.bullets = overviewSnapshotBullets(snap);
  in.heights = overviewSnapshotHeights(snap);
  /* Black, not an empty sky, until the player has seen some of the map. */
  in.blackout = (overviewSnapshotBlackout(snap) && !deathShown) ||
                scene3dViewInputNothingSeen(in.om);
  in.haveSelfAlive = snap != NULL;
  in.selfAlive = overviewSnapshotTankAlive(snap);
  in.inItemView = overviewSnapshotInItemView(snap);
  if (in.inItemView) {
    overviewSnapshotItemViewSquare(snap, &in.itemViewX, &in.itemViewY);
    uint8_t kind = overviewSnapshotViewKind(snap);
    in.itemViewPlace = kind == VIEW_KIND_PILL || kind == VIEW_KIND_BASE;
    in.itemViewPlayer = in.itemViewPlace ? -1
                                         : (int)overviewSnapshotViewTarget(snap);
  }
  in.haveOwnFire = overviewSnapshotOwnFireball(snap, &in.ownFireX,
                                               &in.ownFireY);
  in.haveWindowCentre = overviewSnapshotWindowCentre(snap, &in.windowCentreX,
                                                     &in.windowCentreY);
  in.itemLabelCount = overviewSnapshotItemLabelCount(snap);
  in.itemLabels = overviewSnapshotItemLabels(snap);
  in.haveGunsight = overviewSnapshotGunsight(snap, &in.gunsightX, &in.gunsightY,
                                             &in.gunsightPx, &in.gunsightPy);
  return scene3dViewRenderInput(v, &in, width, height, dt);
}
