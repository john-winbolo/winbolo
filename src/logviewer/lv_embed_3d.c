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
 * Name:          lv_embed_3d.c
 * Purpose:
 *   The embedded reel's calls for a host that films the 3D
 *   view shot by shot, as a director script does
 *   (src/director): a view made for each shot at its
 *   quality, samples and skin, the host's camera, the
 *   change between the map and the 3D view at a time the
 *   host keeps, the mines' marks, and each picture drawn at
 *   the step and the clock the host gives. They go through
 *   the viewer's 3D view (game_view3d.h) for the reel
 *   lvEmbedBegin opened, which must have been given SDL's
 *   GPU renderer. WbvRender is their caller. See
 *   logviewer.h.
 *
 *   Built without the 3D view (LV_SCENE3D unset) every call
 *   draws nothing and lvEmbed3dAvailable is false.
 *********************************************************/

#include <string.h>

#include "backend.h"
#include "logviewer.h"
#include "lv_players.h"
#include "lv_host.h"
#include "draw.h"
#include "game_view3d.h"

#include <SDL3/SDL.h>

#if defined(LV_SCENE3D)
#include "../gui/sdl3/scene3d/scene3d_handover.h"
#include "../gui/sdl3/scene3d/scene3d_maker.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#endif

static bool embed3dReady(void) {
  return lvEmbedIsActive() && g_lv != NULL && g_lv->isLoaded == TRUE;
}

bool lvEmbed3dAvailable(void) {
  return embed3dReady() && lv_view3dAvailable();
}

void lvEmbed3dSetSteady(bool on) {
  if (!lvEmbedIsActive()) {
    return;
  }
  lv_view3dSetSteady(on);
}

bool lvEmbed3dBegin(int quality, int samples, const char *skinPath) {
  if (!embed3dReady()) {
    return false;
  }
  /* A view of its own: nothing of the last shot's world is in it. */
  lv_view3dSetHostCamera(NULL);
  lv_view3dShutdown();
  if (!lv_view3dSetHostSkin(skinPath)) {
    return false;
  }
  lv_view3dSetSamples(samples);
  lv_view3dSetQuality(quality);
  lv_view3dSetTankSmoke(true);
  lv_view3dSetShowMines(true);
  lv_view3dSetOn(true);
  return lv_view3dIsOn();
}

bool lvEmbed3dIsOn(void) {
  return embed3dReady() && lv_view3dIsOn();
}

void lvEmbed3dEnd(void) {
  if (!lvEmbedIsActive()) {
    return;
  }
  lv_view3dSetHostCamera(NULL);
  lv_view3dShutdown();
#if defined(LV_SCENE3D)
  /* A view given up while still being made is made on the host's device:
     waited for, so the host may take its renderer down after. */
  scene3dMakerWaitAll();
#endif
}

void lvEmbed3dDone(struct SDL_GPUDevice *device) {
  /* Whether or not a reel is open: a host whose last recording did not open
     still has the shaders and the skin the views before kept. A view still
     being made is waited for first, as it makes them on the device. */
  lv_view3dShutdown();
#if defined(LV_SCENE3D)
  scene3dMakerWaitAll();
#endif
  lv_view3dHostDone(device);
}

void lvEmbed3dSetCamera(int fromSlot, float fromX, float fromY, float fromHeading,
                        bool fromTrack, int toSlot, float toX, float toY,
                        float toHeading, bool toTrack, float share, float slide,
                        float zoom, float low) {
  LvView3dHostCam cam;

  if (!embed3dReady()) {
    return;
  }
  cam.fromSlot = fromSlot;
  cam.fromX = fromX;
  cam.fromY = fromY;
  cam.fromHeading = fromHeading;
  cam.toSlot = toSlot;
  cam.toX = toX;
  cam.toY = toY;
  cam.toHeading = toHeading;
  cam.share = share;
  cam.slide = slide;
  cam.zoom = zoom;
  lv_view3dSetHostCamera(&cam);
  lv_view3dSetHostTrack(fromTrack, toTrack);
  lv_view3dSetHostLow(low);
}

void lvEmbed3dSetShowMines(bool on) {
  lv_view3dSetShowMines(on);
}

void lvEmbed3dChange(float place, float centreX, float centreY, float squarePx,
                     float viewH) {
#if defined(LV_SCENE3D)
  lv_view3dHostHandover(
      place < 0.0f ? -1.0f
                   : place * (SCENE3D_HANDOVER_TURN_S + SCENE3D_HANDOVER_FADE_S),
      centreX, centreY, squarePx, viewH);
#else
  (void)place; (void)centreX; (void)centreY; (void)squarePx; (void)viewH;
#endif
}

void lvEmbed3dRestart(void) {
  lv_view3dHostRestart();
}

void *lvEmbed3dFrame(int width, int height, float step, float clock, int ownSlot) {
  SDL_Texture *tex;
  BYTE savedSelf;
  BYTE savedColours;

  if (!embed3dReady() || width < 1 || height < 1) {
    return NULL;
  }
  /* The view colours the tanks for "self" as the game's 3D view does for its
     player: their own tank, their allies and the rest. With no own player,
     player 0 is self and every team is drawn in the team colours. */
  savedSelf = lv_playersGetSelf();
  savedColours = g_lv->useTeamColours;
  lv_playersSetSelf(ownSlot >= 0 && ownSlot < MAX_TANKS ? (BYTE)ownSlot : 0);
  g_lv->useTeamColours = ownSlot >= 0 ? FALSE : TRUE;
  tex = lv_view3dHostFrame(width, height, step, clock);
  g_lv->useTeamColours = savedColours;
  lv_playersSetSelf(savedSelf);
  return tex;
}

bool lvEmbed3dSceneShown(void) {
  return lv_view3dSceneShown();
}

float lvEmbed3dMapShare(void) {
  return lv_view3dMapShare();
}

bool lvEmbed3dPut(void *texture, const float dst[4], float share) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  SDL_FRect d;

  if (!lvEmbedIsActive() || renderer == NULL || texture == NULL || dst == NULL) {
    return false;
  }
  d.x = dst[0];
  d.y = dst[1];
  d.w = dst[2];
  d.h = dst[3];
  if (share >= 1.0f) {
    SDL_SetTextureBlendMode((SDL_Texture *)texture, SDL_BLENDMODE_NONE);
    return SDL_RenderTexture(renderer, (SDL_Texture *)texture, NULL, &d);
  }
  if (share <= 0.0f) {
    return true;
  }
#if defined(LV_SCENE3D)
  /* Over what is there, as the viewer draws the change. */
  scene3dViewCrossFade(renderer, (SDL_Texture *)texture, &d, share);
  return true;
#else
  return false;
#endif
}
