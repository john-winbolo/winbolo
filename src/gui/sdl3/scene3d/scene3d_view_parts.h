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
 *Name:          Scene3D View Parts
 *Filename:      scene3d_view_parts.h
 *Purpose:
 *  The 3D view's second way in, for a host that has no
 *  overview snapshot: the Log Viewer, which rebuilds the
 *  world from a recording. It hands over the pieces a
 *  snapshot would have carried and everything else about
 *  the view is the same.
 *
 *  Apart from scene3d_view.h because it names the sim's
 *  public list types, which that header keeps out of the
 *  files that include it.
 *********************************************************/

#ifndef SCENE3D_VIEW_PARTS_H
#define SCENE3D_VIEW_PARTS_H

#include <stdint.h>

#include "global.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"

#include "scene3d_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The ground and the three entity lists, laid out as the sim's public headers
 * lay them out and read as plain data. Positions are whole-map ones. A square
 * is drawn as live where its flags say OVERVIEW_F_LIVE, so a host with no fog
 * sets that on every square. tanks, lgms, bullets and heights may each be
 * NULL; heights is 256x256 bytes as in scene3d_ground.h. Everything must stay
 * as it is until the next render or scene3dViewReset, because picking reads
 * the heights between renders. */
typedef struct Scene3dViewParts {
  const OverviewMap   *map;
  const screenTanks   *tanks;
  const screenLgm     *lgms;
  const screenBullets *bullets;
  const uint8_t       *heights;
} Scene3dViewParts;

/* As scene3dViewRender, from the parts. There is no gunsight and there are no
 * pill or base numbers, which only a snapshot carries. The camera sits where
 * scene3dViewSetFocus put it; with no focus set it follows a tank whose frame
 * marks it as the player's own, as the snapshot's does. */
struct SDL_Texture *scene3dViewRenderParts(Scene3dView *v,
                                           const Scene3dViewParts *parts,
                                           int width, int height, float dt);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_VIEW_PARTS_H */
