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
 *Name:          Skin Turntable 3D
 *Filename:      skin_turntable_3d.h
 *Purpose:
 *  The Settings window's 3D preview of a skin: a small
 *  square picture of the turntable's scene
 *  (skinTurntableScene) drawn through the 3D view in the
 *  skin's models, images and look at the player's 3D
 *  quality, the camera going slowly round it.
 *
 *  Hosted as a map preview's 3D picture is
 *  (map_preview_3d.h): each view is made on a thread of
 *  its own, so its shaders, pipelines and the skin's files
 *  never stop the window, and a picture is handed out only
 *  once the ground in it is all built. Unlike the map
 *  preview, a skin other than the active one is read on
 *  that thread too: its files, its images and its models,
 *  through a share of its own that leaves the skin the game
 *  draws where it is (scene3dSkinShareHoldBrief). The
 *  active skin is drawn through the game's own share.
 *
 *  The turntable's world goes by a clock of its own
 *  (scene3dViewSetClock), so a paused game stays paused
 *  and the game's world clock is not touched.
 *
 *  One turntable in the process; every call on the thread
 *  that owns the renderer. Built into the desktop game only
 *  (WINBOLO_SCENE3D).
 *********************************************************/

#ifndef SKIN_TURNTABLE_3D_H
#define SKIN_TURNTABLE_3D_H

#include <stdbool.h>
#include <stdint.h>

#include <SDL3/SDL.h>

#include "skin_turntable_plan.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the turntable can be drawn in this window: the 3D view may be
 * drawn on the window's GPU device, and no turntable view has failed to be
 * made there. */
bool skinTurntable3dCanDraw(void);

/* What the last picture shows. */
typedef struct SkinTurntable3dShown {
  bool loading;  /* the skin asked for is still being made ready */
  bool note;     /* the skin is 2D art alone (skinTurntableNote) */
  bool picture;  /* a picture was handed out */
} SkinTurntable3dShown;

/* The picture of the turntable for want, side by side pixels, as a texture
 * of renderer good until the next call; the last picture of the skin shown
 * before while want is being made ready, and NULL before there is any.
 * handTurn is radians the player has turned it by hand, added to its own
 * turn, and turning whether it turns by itself. Draws a new picture no more
 * than SKIN_TURNTABLE_FPS times a second; once a frame at most. */
SDL_Texture *skinTurntable3dRender(const SkinTurntableTarget *want,
                                   SDL_Renderer *renderer, int side,
                                   float handTurn, bool turning,
                                   SkinTurntable3dShown *shown);

/* Lets go of the views and everything on the GPU, and the scene. A view
 * still being made is left to finish and is let go of at the next call. */
void skinTurntable3dRelease(void);

/* skinTurntable3dRelease, and a view still being made called off, waited
 * for and destroyed: for when the window's renderer or its GPU device is
 * about to go. Does nothing more where nothing was made; may be called
 * again. */
void skinTurntable3dShutdown(void);

/* skinTurntable3dRelease once the turntable has gone undrawn for
 * SKIN_TURNTABLE_UNSEEN_MS: for the hosts to call every frame. */
void skinTurntable3dReleaseIfUnseen(void);

/* What the last picture cost: the view's own milliseconds on the CPU and
 * the frame's triangles and draw calls. Zeros before a picture. Any pointer
 * may be NULL. */
void skinTurntable3dStats(float *cpuMs, uint32_t *triangles, int *draws);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_TURNTABLE_3D_H */
