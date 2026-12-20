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
 *Name:          Scene3D label reach
 *Filename:      scene3d_label_reach.h
 *Purpose:
 *  How far off a low camera still shows a label: a tank's
 *  name, and with it what a host draws over the tank (the
 *  Log Viewer's armour and shells bars and builder marker).
 *  A low camera looks along the ground, and the names of
 *  everything far off would come together in a row under
 *  the horizon, so below SCENE3D_LABEL_FAR_SLIDE a label is
 *  left out when its owner is further from the eye than the
 *  camera's own distance and a number of squares more that
 *  grows with the slide.
 *
 *  Header only, so the view and the unit tests use the same
 *  sum.
 *********************************************************/

#ifndef SCENE3D_LABEL_REACH_H
#define SCENE3D_LABEL_REACH_H

#include <stdbool.h>

#define SCENE3D_LABEL_FAR_SLIDE     0.6f
#define SCENE3D_LABEL_FAR_LOW       11.0f
#define SCENE3D_LABEL_FAR_PER_SLIDE 30.0f

/* Whether a label whose owner is sqrt(dist2) squares from the eye is shown
 * by a camera at this slide and distance (in squares). */
static inline bool scene3dLabelInReach(float slide, float camDistance, float dist2) {
  float reach;
  if (slide >= SCENE3D_LABEL_FAR_SLIDE) {
    return true;
  }
  reach = camDistance + SCENE3D_LABEL_FAR_LOW + SCENE3D_LABEL_FAR_PER_SLIDE * slide;
  return dist2 <= reach * reach;
}

#endif /* SCENE3D_LABEL_REACH_H */
