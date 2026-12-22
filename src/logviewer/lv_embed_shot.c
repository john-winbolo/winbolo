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
 * Name:          lv_embed_shot.c
 * Purpose:
 *   The embedded reel's calls for a host that films a
 *   recording shot by shot, as a director script does
 *   (src/director): the map at any zoom and place with the
 *   viewer's own options fixed, the skin, the players by
 *   name and slot, where each tank is, and the land. They
 *   go through the reel (lv_embed.c) like every other
 *   embedded call, so one host API serves WbvRender and a
 *   clip player in the game alike. See logviewer.h.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#include "backend.h"
#include "logviewer.h"
#include "lv_players.h"
#include "lv_host.h"
#include "clientmutex.h"
#include "draw.h"
#include "tiles.h"
#include "game_view.h"
#include "imgui/imgui_game_view.h"
#include "../gui/sdl3/skin_source.h"
#include "../gui/sdl3/gfx_settings.h"

#include <SDL3/SDL.h>

/* The squares across the map, and a square's side in pixels at 1x. */
#define SHOT_MAP_SQUARES 256
#define SHOT_SQUARE_PX   16

static bool shotReady(void) {
  return lvEmbedIsActive() && g_lv != NULL && g_lv->isLoaded == TRUE;
}

/* ------------------------------------------------------------------ */
/* The map's camera                                                    */
/* ------------------------------------------------------------------ */

bool lvEmbedSetMapCamera(int pictureW, int pictureH, float zoom, float leftPx,
                         float topPx, float *usedLeft, float *usedTop) {
  bool ok;

  if (!shotReady() || pictureW < 1 || pictureH < 1) {
    return false;
  }
  lv_clientMutexWaitFor();
  lv_drawSetPicture(pictureW, pictureH);
  ok = lv_drawPicturePut(zoom, leftPx, topPx, usedLeft, usedTop);
  lv_clientMutexRelease();
  g_lv->wantScreenUpdate = TRUE;
  return ok;
}

bool lvEmbedMapPlace(int pictureW, int pictureH, float zoom, float leftPx, float topPx,
                     float *usedLeft, float *usedTop) {
  bool ok;

  if (!shotReady() || pictureW < 1 || pictureH < 1) {
    return false;
  }
  lv_clientMutexWaitFor();
  lv_drawSetPicture(pictureW, pictureH);
  ok = lv_drawPicturePlace(zoom, leftPx, topPx, usedLeft, usedTop);
  lv_clientMutexRelease();
  return ok;
}

void lvEmbedEndMapCamera(void) {
  if (!lvEmbedIsActive() || g_lv == NULL) {
    return;
  }
  lv_clientMutexWaitFor();
  lv_drawSetPicture(0, 0);
  lv_clientMutexRelease();
  g_lv->wantScreenUpdate = TRUE;
}

void lvEmbedDrawMapNumbers(const float src[4], const float dst[4]) {
  SDL_FRect s, d;

  if (!lvEmbedIsActive() || g_lv == NULL || src == NULL || dst == NULL) {
    return;
  }
  s.x = src[0]; s.y = src[1]; s.w = src[2]; s.h = src[3];
  d.x = dst[0]; d.y = dst[1]; d.w = dst[2]; d.h = dst[3];
  lv_drawMapNumbersOver(&s, &d);
}

void lvEmbedSetMapOptions(bool teamColours, bool simpleGround, bool pillNumbers) {
  if (!lvEmbedIsActive() || g_lv == NULL) {
    return;
  }
  /* Only what is asked for: no bars, builders' markers, base numbers, hit
   * boxes, flash or picked tank, whatever the viewer had. The regions are
   * never drawn embedded. */
  lv_drawSetTankBars(FALSE);
  lv_drawSetBuilderStatus(FALSE);
  lv_drawSetPillNumbers(pillNumbers ? TRUE : FALSE);
  lv_drawSetBaseNumbers(FALSE);
  lv_drawSetHitBoxes(FALSE);
  lv_drawEventFlashCancel();
  gfxSetSimplifiedZoomOut(simpleGround);
  lv_clientMutexWaitFor();
  g_lv->useTeamColours = teamColours ? TRUE : FALSE;
  lv_playersSetSelected(-1);
  lv_clientMutexRelease();
  lv_drawForgetTerrain();
  g_lv->wantScreenUpdate = TRUE;
}

/* ------------------------------------------------------------------ */
/* The skin                                                            */
/* ------------------------------------------------------------------ */

bool lvEmbedSetSkin(const char *id, const char *path) {
  bool ok;

  if (!lvEmbedIsActive() || g_lv == NULL) {
    return false;
  }
  if (path != NULL && path[0] != '\0') {
    ok = skinSetActiveFromPath(id != NULL ? id : path, path);
  } else {
    ok = skinSetActive(id != NULL ? id : "");
  }
  if (!ok) {
    return false;
  }
  lv_clientMutexWaitFor();
  lv_drawReloadSkinTiles();
  lv_clientMutexRelease();
  lv_drawForgetTerrain();
  g_lv->wantScreenUpdate = TRUE;
  return true;
}

/* ------------------------------------------------------------------ */
/* The players and the land                                            */
/* ------------------------------------------------------------------ */

int lvEmbedSlotOfName(const char *want) {
  char name[PLAYER_NAME_LEN + 1];
  int slot, pass;

  if (!shotReady() || want == NULL) {
    return -1;
  }
  /* The case of the letters counts first. */
  for (pass = 0; pass < 2; pass++) {
    for (slot = 0; slot < MAX_TANKS; slot++) {
      if (!lv_playersIsInUse((BYTE)slot)) continue;
      lv_playersGetPlayerName((BYTE)slot, name, sizeof(name));
      if (pass == 0 ? strcmp(name, want) == 0 : SDL_strcasecmp(name, want) == 0) {
        return slot;
      }
    }
  }
  return -1;
}

bool lvEmbedPlayerName(int slot, char *dest, size_t destLen) {
  if (dest != NULL && destLen > 0) dest[0] = '\0';
  if (!shotReady() || slot < 0 || slot >= MAX_TANKS || dest == NULL || destLen == 0 ||
      !lv_playersIsInUse((BYTE)slot)) {
    return false;
  }
  lv_playersGetPlayerName((BYTE)slot, dest, destLen);
  return true;
}

bool lvEmbedTankPlace(int slot, float *x, float *y) {
  BYTE mx, my, px, py, frame;
  bool onBoat;

  if (!shotReady() || slot < 0 || slot >= MAX_TANKS ||
      !lv_playersIsInUse((BYTE)slot) || !g_lv->gameViewHud[slot].alive) {
    return false;
  }
  lv_playersGetTankDetails((BYTE)slot, &mx, &my, &px, &py, &frame, &onBoat);
  if (mx == 0 || my == 0 || mx == 255 || my == 255) {
    return false;
  }
  /* The middle of the tank's picture, which is drawn half a square up and
   * left of its place (lv_playersMakeScreenTanks). */
  if (x != NULL) *x = (float)(mx * SHOT_SQUARE_PX + px);
  if (y != NULL) *y = (float)(my * SHOT_SQUARE_PX + py);
  return true;
}

bool lvEmbedLandBox(int *x0, int *y0, int *x1, int *y1) {
  int ok;

  if (!shotReady()) {
    return false;
  }
  lv_clientMutexWaitFor();
  ok = lv_screenLandBox(x0, y0, x1, y1);
  lv_clientMutexRelease();
  return ok != 0;
}

void lvEmbedSetOwnSlot(int slot) {
  char name[PLAYER_NAME_LEN + 1];

  name[0] = '\0';
  if (slot >= 0) {
    lvEmbedPlayerName(slot, name, sizeof(name));
  }
  lvEmbedSetSelfName(name);
}

bool lvEmbedDrawPanelsFor(int slot, const float dst[4]) {
  BYTE savedSelf, savedCamera;
  bool drawn;

  if (!shotReady() || slot < 0 || slot >= MAX_TANKS || !lvEmbedShowPanels()) {
    return false;
  }
  /* The panels read the followed player: the camera's in the classic window
     and self over the map. Both are that slot's while they are drawn, and
     put back after, so the map's colours are still drawn from its own side. */
  lv_clientMutexWaitFor();
  savedSelf = lv_playersGetSelf();
  savedCamera = g_lv->cameraSlot;
  lv_playersSetSelf((BYTE)slot);
  g_lv->cameraSlot = (BYTE)slot;
  drawn = lvEmbedDrawPanels(dst);
  g_lv->cameraSlot = savedCamera;
  lv_playersSetSelf(savedSelf);
  lv_clientMutexRelease();
  return drawn;
}

/* ------------------------------------------------------------------ */
/* The classic view: the game's own window, as the ` key shows it      */
/* ------------------------------------------------------------------ */

/* The view's team colours before it opened, put back when it closes. Open
 * beside the map it changes them only while it draws, and puts back what the
 * map had then. */
static BYTE s_classicTeamColours;
static bool s_classicOn = false;
/* Open beside the map (lvEmbedClassicBegin's besideMap): the map stays the
 * reel's view, and each drawing of the classic window swaps its squares
 * across and down in and out. */
static bool s_classicBeside = false;
static int  s_classicSizeX, s_classicSizeY;

int lvEmbedClassicBegin(int zoom, bool besideMap) {
  int got, sizeX, sizeY;

  if (!shotReady() || zoom < 1) {
    return 0;
  }
  lvEmbedClassicEnd();
  sizeX = lv_screenGetSizeX();
  sizeY = lv_screenGetSizeY();
  lv_drawGameViewKeepWindow(true);
  lv_clientMutexWaitFor();
  lv_drawGameViewSetup(zoom);
  s_classicSizeX = lv_screenGetSizeX();
  s_classicSizeY = lv_screenGetSizeY();
  if (besideMap) {
    /* The map keeps its own squares; the classic window's are put in for
       each of its drawings. */
    if (sizeX != s_classicSizeX) lv_screenSetSizeX((BYTE)sizeX);
    if (sizeY != s_classicSizeY) lv_screenSetSizeY((BYTE)sizeY);
  }
  lv_clientMutexRelease();
  s_classicBeside = besideMap;
  if (!besideMap) {
    s_classicTeamColours = g_lv->useTeamColours;
    g_lv->useTeamColours = FALSE;
    g_lv->gameView = TRUE;
  }
  s_classicOn = true;
  got = lv_drawGameViewPixelZoom();
  g_lv->wantScreenUpdate = TRUE;
  return got;
}

void lvEmbedClassicEnd(void) {
  if (!s_classicOn || g_lv == NULL) {
    return;
  }
  lv_clientMutexWaitFor();
  lv_drawGameViewTeardown();
  lv_clientMutexRelease();
  lv_drawGameViewKeepWindow(false);
  if (!s_classicBeside) {
    g_lv->useTeamColours = s_classicTeamColours;
  }
  g_lv->gameView = FALSE;
  s_classicOn = false;
  s_classicBeside = false;
  g_lv->wantScreenUpdate = TRUE;
}

void lvEmbedClassicFollow(int slot, bool centre) {
  if (!s_classicOn || !shotReady() || slot < 0 || slot >= MAX_TANKS) {
    return;
  }
  g_lv->cameraSlot = (BYTE)slot;
  if (centre) {
    lv_imgui_game_view_init_camera(g_lv);
  } else {
    lv_imgui_game_view_update_camera(g_lv);
  }
  g_lv->wantScreenUpdate = TRUE;
}

void lvEmbedClassicLook(int slot, int leftPx, int topPx) {
  if (!s_classicOn || !shotReady()) {
    return;
  }
  if (slot >= 0 && slot < MAX_TANKS) {
    g_lv->cameraSlot = (BYTE)slot;
  }
  lv_clientMutexWaitFor();
  lv_screenPanToTotalPixels(leftPx, topPx);
  lv_clientMutexRelease();
  g_lv->wantScreenUpdate = TRUE;
}

void lvEmbedClassicPanels(int slot) {
  if (!s_classicOn || !shotReady() || slot < 0 || slot >= MAX_TANKS) {
    return;
  }
  g_lv->cameraSlot = (BYTE)slot;
}

void lvEmbedClassicTick(void) {
  if (s_classicOn) {
    lv_drawGameViewTickMessages();
  }
}

void lvEmbedClassicRestartStatic(void) {
  if (s_classicOn) {
    lv_drawGameViewRestartStatic();
  }
}

bool lvEmbedClassicDraw(void *target, int ownSlot) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  BYTE savedSelf, mapTeamColours = FALSE;
  int sizeX = 0, sizeY = 0;

  if (!s_classicOn || !shotReady() || renderer == NULL || target == NULL) {
    return false;
  }
  lv_clientMutexWaitFor();
  if (s_classicBeside) {
    sizeX = lv_screenGetSizeX();
    sizeY = lv_screenGetSizeY();
    if (sizeX != s_classicSizeX) lv_screenSetSizeX((BYTE)s_classicSizeX);
    if (sizeY != s_classicSizeY) lv_screenSetSizeY((BYTE)s_classicSizeY);
    g_lv->gameView = TRUE;
    mapTeamColours = g_lv->useTeamColours;
    g_lv->useTeamColours = FALSE;
  }
  /* As the viewer's own frame: self is the followed player while the screen
   * is made, so the tanks are coloured from that player's side. */
  savedSelf = lv_playersGetSelf();
  lv_playersSetSelf(ownSlot >= 0 ? (BYTE)ownSlot : g_lv->cameraSlot);
  SDL_SetRenderTarget(renderer, (SDL_Texture *)target);
  lv_screenUpdate(redraw);
  SDL_SetRenderTarget(renderer, NULL);
  lv_playersSetSelf(savedSelf);
  if (s_classicBeside) {
    g_lv->gameView = FALSE;
    g_lv->useTeamColours = mapTeamColours;
    if (sizeX != s_classicSizeX) lv_screenSetSizeX((BYTE)sizeX);
    if (sizeY != s_classicSizeY) lv_screenSetSizeY((BYTE)sizeY);
    /* The map's own target is drawn afresh at its next frame. */
    g_lv->wantScreenUpdate = TRUE;
  } else {
    g_lv->wantScreenUpdate = FALSE;
  }
  lv_clientMutexRelease();
  return true;
}
