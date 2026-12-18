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
 *Name:          Scene3D Overhead
 *Filename:      scene3d_overhead.c
 *Purpose:
 *  The 3D view's straight down key and back, as numbers.
 *  See scene3d_overhead.h.
 *********************************************************/

#include "scene3d_overhead.h"

#include <math.h>
#include <stddef.h>

#include "scene3d_camera.h" /* scene3dCameraZoomAllowed, scene3dCameraZoomRung,
                                SCENE3D_CAM_YAW_RATE */

static float overheadSlide(float slide) {
  if (!(slide > 0.0f)) return 0.0f;
  if (slide > 1.0f) return 1.0f;
  return slide;
}

static float overheadZoom(float zoom) {
  return (zoom > 0.0f && isfinite(zoom)) ? zoom : 1.0f;
}

float scene3dOverheadFurthestZoom(void) {
  return 1.0f / scene3dCameraZoomRung(0);
}

/* What is asked now: the camera's own slide and zoom while on, the
   player's otherwise, the zoom as it is drawn. */
static void overheadAsked(const Scene3dOverhead *o, float playerSlide,
                          float playerZoom, float *slide, float *zoom) {
  float s = overheadSlide(o->on ? o->slide : playerSlide);
  *slide = s;
  *zoom = scene3dCameraZoomAllowed(o->on ? o->zoom : playerZoom, s);
}

void scene3dOverheadInit(Scene3dOverhead *o) {
  o->on = false;
  o->slide = SCENE3D_OVERHEAD_SLIDE;
  o->zoom = scene3dOverheadFurthestZoom();
  o->kept.panAcross = 0.0f;
  o->kept.panAhead = 0.0f;
  o->kept.panUp = 0.0f;
  o->kept.lookYaw = 0.0f;
  o->kept.lookPitch = 0.0f;
  o->easing = false;
  o->shownSlide = 0.0f;
  o->shownZoom = 1.0f;
}

/* The ease starts from what is drawn now, before the change; without one
   what is drawn is what is asked. */
static void overheadEaseFrom(Scene3dOverhead *o, float slide, float zoom,
                             bool eased) {
  o->easing = eased;
  o->shownSlide = slide;
  o->shownZoom = zoom;
}

void scene3dOverheadOn(Scene3dOverhead *o, float playerSlide, float playerZoom,
                       const Scene3dOverheadRig *rig, bool eased) {
  float slide, zoom;
  if (o->on) return;
  scene3dOverheadShown(o, playerSlide, playerZoom, &slide, &zoom);
  o->on = true;
  /* The slide and zoom it had the last time on, kept while it was off (the
     wheel zooming in lowers the slide before it moves the zoom, so both are
     the player's zoom). None yet is the top of the slide and the furthest
     zoom. */
  if (!(o->zoom > 0.0f) || !isfinite(o->zoom) || !(o->slide >= 0.0f) ||
      o->slide > 1.0f) {
    o->slide = SCENE3D_OVERHEAD_SLIDE;
    o->zoom = scene3dOverheadFurthestZoom();
  }
  if (rig != NULL) {
    o->kept = *rig;
  } else {
    o->kept.panAcross = o->kept.panAhead = o->kept.panUp = 0.0f;
    o->kept.lookYaw = o->kept.lookPitch = 0.0f;
  }
  overheadEaseFrom(o, slide, zoom, eased);
}

bool scene3dOverheadOff(Scene3dOverhead *o, float playerSlide, float playerZoom,
                        bool settingDown, Scene3dOverheadRig *rig, bool eased) {
  float slide, zoom;
  if (!o->on) return false;
  scene3dOverheadShown(o, playerSlide, playerZoom, &slide, &zoom);
  o->on = false;
  if (rig != NULL) {
    *rig = o->kept;
    if (settingDown) {
      rig->lookYaw = 0.0f;
      rig->lookPitch = 0.0f;
    }
  }
  o->kept.panAcross = o->kept.panAhead = o->kept.panUp = 0.0f;
  o->kept.lookYaw = o->kept.lookPitch = 0.0f;
  overheadEaseFrom(o, slide, zoom, eased);
  return true;
}

void scene3dOverheadHands(const Scene3dOverhead *o, float playerSlide,
                          float playerZoom, float *slide, float *zoom) {
  *slide = o->on ? o->slide : playerSlide;
  *zoom = o->on ? o->zoom : playerZoom;
}

bool scene3dOverheadTakeHands(Scene3dOverhead *o, float slide, float zoom) {
  if (!o->on) return true;
  o->slide = overheadSlide(slide);
  o->zoom = overheadZoom(zoom);
  return false;
}

void scene3dOverheadStep(Scene3dOverhead *o, float playerSlide,
                         float playerZoom, float dt) {
  float slide, zoom, k;
  if (!o->easing || !(dt > 0.0f) || !isfinite(dt)) return;
  overheadAsked(o, playerSlide, playerZoom, &slide, &zoom);
  k = 1.0f - expf(-SCENE3D_CAM_YAW_RATE * dt);
  o->shownSlide += (slide - o->shownSlide) * k;
  if (o->shownZoom > 0.0f && isfinite(o->shownZoom)) {
    o->shownZoom *= powf(zoom / o->shownZoom, k);
  } else {
    o->shownZoom = zoom;
  }
  if (fabsf(slide - o->shownSlide) < SCENE3D_OVERHEAD_CLOSE &&
      fabsf(zoom - o->shownZoom) < SCENE3D_OVERHEAD_CLOSE * zoom) {
    /* Exactly what is asked from here on. */
    o->easing = false;
    o->shownSlide = slide;
    o->shownZoom = zoom;
  }
}

void scene3dOverheadShown(const Scene3dOverhead *o, float playerSlide,
                          float playerZoom, float *slide, float *zoom) {
  if (o->easing) {
    *slide = o->shownSlide;
    *zoom = o->shownZoom;
    return;
  }
  overheadAsked(o, playerSlide, playerZoom, slide, zoom);
}

bool scene3dOverheadStraightDown(const Scene3dOverhead *o, bool setting) {
  return setting || o->on;
}
