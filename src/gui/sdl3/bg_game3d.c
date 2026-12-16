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
 *Name:          Background Game 3D
 *Filename:      bg_game3d.c
 *Purpose:
 *  See bg_game3d.h.
 *********************************************************/

#include "bg_game3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"
#include "tilenum.h"
#include "util.h"

#include "../gamefront.h"
#include "mapview.h"
#include "sdl3draw.h"
#include "sprite_positions.h"
#include "tileloader.h"
#include "scene3d/scene3d_view.h"
#include "view3d_detail.h"
#include "scene3d/scene3d_view_parts.h"
#include "scene3d_skin_host.h"

#define BG3D_MAX_BULLETS   448
/* The squares of the map content are read again over this many frames. */
#define BG3D_SCAN_FRAMES   4
/* The camera: how far down the slide it sits, how far back, how fast it
 * turns round the tank (radians a second), how long it stays with one tank
 * and how long it waits on a dead one before going to another. */
#define BG3D_SLIDE         0.22f
#define BG3D_ZOOM          1.9f
#define BG3D_TURN_RATE     0.10f
#define BG3D_STAY_MS       22000
#define BG3D_DEAD_MS       3500
/* How quickly the looked-at point closes on the followed tank, per second,
 * and the most it moves in one frame, in squares: under the distance at
 * which the view's camera cuts, so a change of tank is a glide over the
 * map. */
#define BG3D_GLIDE_RATE    1.6f
#define BG3D_GLIDE_STEP    3.0f

static Scene3dView *s_view = NULL;
static bool         s_haveTiles = false;
/* Where the view's models come from: the active skin's model files. */
static Scene3dSkinHost s_skin;
static unsigned int s_tilesGen = 0;
static Uint64       s_lastNs = 0;
/* A device the view could not be made on, so it is not tried on every
   frame. */
static SDL_GPUDevice *s_failedDevice = NULL;

static OverviewMap *s_map = NULL;
static uint8_t     *s_heights = NULL;
static bool         s_haveHeights = false;
static bool         s_scannedAll = false;
static ServerSim   *s_scannedSim = NULL;
static int          s_scanPhase = 0;

static screenTanks  s_tanks;
static struct screenLgmObj     s_lgmNodes[MAX_TANKS];
static int                     s_lgmCount = 0;
static struct screenBulletsObj s_bulletNodes[BG3D_MAX_BULLETS];
static int                     s_bulletCount = 0;

static int    s_follow = -1;       /* the tank the camera is with */
static BYTE   s_lastPrefer = 0xFF;
static Uint64 s_followSinceMs = 0;
static Uint64 s_deadSinceMs = 0;
static bool   s_followAlive = false;
static bool   s_followPlaced = false;
static float  s_followX = 128.0f, s_followY = 128.0f;
static float  s_focusX = 128.0f, s_focusY = 128.0f;
static bool   s_haveFocus = false;
static float  s_turn = 0.6f;
static bool   s_fed = false;

bool bgGame3dWanted(void) {
  return gameFrontView3d && sdl3DrawScene3dAvailable();
}

void bgGame3dRelease(void) {
  scene3dViewDestroy(s_view);
  s_view = NULL;
  s_haveTiles = false;
  scene3dSkinHostRelease(&s_skin);
  free(s_map);
  s_map = NULL;
  free(s_heights);
  s_heights = NULL;
  s_scannedAll = false;
  s_scannedSim = NULL;
  s_fed = false;
  s_haveFocus = false;
  s_followPlaced = false;
  s_follow = -1;
  s_lastNs = 0;
}

/* The squares x0..x1, y0..y1 from the sim into the map the view reads. */
static bool feedSquares(ServerSim *sim, int x0, int y0, int x1, int y1,
                        BYTE self) {
  bool changed = false;
  for (int x = x0; x <= x1; x++) {
    for (int y = y0; y <= y1; y++) {
      bool mine = false;
      BYTE tile = mapViewCalcSquare(sim, (BYTE)x, (BYTE)y, &mine, self);
      BYTE flags = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                   (mine ? OVERVIEW_F_MINE : 0);
      /* The ground a pillbox stands on, which the view draws under it. */
      BYTE under = OVERVIEW_UNSEEN;
      if (serverSimPillExistsAt(sim, (BYTE)x, (BYTE)y) == TRUE) {
        bool underMine = false;
        under = mapViewCalcGround(sim, (BYTE)x, (BYTE)y, &underMine);
      }
      if (s_map->tile[x][y] != tile || s_map->flags[x][y] != flags ||
          s_map->under[x][y] != under) {
        s_map->tile[x][y] = tile;
        s_map->flags[x][y] = flags;
        s_map->under[x][y] = under;
        changed = true;
      }
    }
  }
  return changed;
}

static void addBullet(WORLD x, WORLD y, BYTE frame, BYTE angle) {
  if (s_bulletCount >= BG3D_MAX_BULLETS) {
    return;
  }
  struct screenBulletsObj *n = &s_bulletNodes[s_bulletCount++];
  n->mx = (BYTE)(x >> 8);
  n->my = (BYTE)(y >> 8);
  n->wx = (BYTE)(x & 0xFF);
  n->wy = (BYTE)(y & 0xFF);
  n->px = (BYTE)(n->wx >> 4);
  n->py = (BYTE)(n->wy >> 4);
  n->frame = frame;
  n->angle = angle;
}

/* The next tank after `from` that is alive, or -1. */
static int nextLivingTank(ServerSim *sim, int from) {
  for (int step = 1; step <= MAX_TANKS; step++) {
    int slot = (from + step + MAX_TANKS) % MAX_TANKS;
    TankRenderInfo info;
    if (serverSimGetTankRender(sim, (BYTE)slot, &info) && info.alive) {
      return slot;
    }
  }
  return -1;
}

static void followSlot(int slot, Uint64 now) {
  s_follow = slot;
  s_followSinceMs = now;
  s_deadSinceMs = 0;
}

void bgGame3dFeed(ServerSim *sim, const int box[4], BYTE preferSlot) {
  static ShellRender shells[256];
  static ExplosionRender explosions[128];
  static TankExplosionRender tankExplosions[64];
  Uint64 now = SDL_GetTicks();

  s_fed = false;
  if (sim == NULL || box == NULL) {
    return;
  }
  if (s_map == NULL) {
    s_map = calloc(1, sizeof *s_map);
    if (s_map == NULL) {
      return;
    }
    memset(s_map->tile, OVERVIEW_UNSEEN, sizeof s_map->tile);
    memset(s_map->under, OVERVIEW_UNSEEN, sizeof s_map->under);
    s_scannedAll = false;
  }
  if (s_heights == NULL) {
    s_heights = calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
  }

  /* Which tank the camera is with. */
  if (preferSlot != s_lastPrefer) {
    s_lastPrefer = preferSlot;
    followSlot(preferSlot, now);
  }
  TankRenderInfo info;
  s_followAlive = s_follow >= 0 &&
                  serverSimGetTankRender(sim, (BYTE)s_follow, &info) &&
                  info.alive;
  if (s_followAlive) {
    s_deadSinceMs = 0;
  } else if (s_deadSinceMs == 0) {
    s_deadSinceMs = now;
  }
  if ((s_followAlive && now - s_followSinceMs > BG3D_STAY_MS) ||
      (!s_followAlive && now - s_deadSinceMs > BG3D_DEAD_MS)) {
    int next = nextLivingTank(sim, s_follow < 0 ? 0 : s_follow);
    if (next >= 0 && next != s_follow) {
      followSlot(next, now);
      s_followAlive = serverSimGetTankRender(sim, (BYTE)next, &info) &&
                      info.alive;
    } else {
      s_followSinceMs = now;
    }
  }
  if (s_followAlive) {
    s_followX = (float)info.world_x / 256.0f;
    s_followY = (float)info.world_y / 256.0f;
    s_followPlaced = true;
  } else if (!s_followPlaced) {
    /* No tank has been followed yet: the middle of the land. */
    s_followX = (float)(box[0] + box[2] + 1) * 0.5f;
    s_followY = (float)(box[1] + box[3] + 1) * 0.5f;
  }
  BYTE self = s_follow >= 0 ? (BYTE)s_follow : NEUTRAL;

  /* The ground. */
  bool changed = false;
  if (!s_scannedAll || s_scannedSim != sim) {
    changed = feedSquares(sim, 0, 0, MAP_ARRAY_SIZE - 1, MAP_ARRAY_SIZE - 1,
                          self);
    s_scannedAll = true;
    s_scannedSim = sim;
    s_haveHeights = s_heights != NULL && serverSimMapHasHeights(sim) &&
                    serverSimCopyMapHeights(sim, s_heights,
                                            MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  } else {
    int x0 = box[0] < 0 ? 0 : box[0];
    int x1 = box[2] > MAP_ARRAY_SIZE - 1 ? MAP_ARRAY_SIZE - 1 : box[2];
    int y0 = box[1] < 0 ? 0 : box[1];
    int y1 = box[3] > MAP_ARRAY_SIZE - 1 ? MAP_ARRAY_SIZE - 1 : box[3];
    for (int x = x0 + s_scanPhase; x <= x1; x += BG3D_SCAN_FRAMES) {
      changed |= feedSquares(sim, x, y0, x, y1, self);
    }
    s_scanPhase = (s_scanPhase + 1) % BG3D_SCAN_FRAMES;
  }
  if (changed) {
    s_map->generation++;
  }
  s_map->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;

  /* Tanks, coloured as the flat view colours them: the followed tank as the
     player's own, its allies as allies and the rest as enemies. */
  memset(&s_tanks, 0, sizeof s_tanks);
  for (BYTE i = 0; i < MAX_TANKS; i++) {
    TankRenderInfo t;
    TankInfo full;
    if (!serverSimGetTankRender(sim, i, &t) || !t.alive) {
      continue;
    }
    screenPosTank *p = &s_tanks.pos[s_tanks.numTanksScreen++];
    /* The list holds the corner of the tank's picture, half a square before
       its centre. */
    int cx = (int)t.world_x - 128, cy = (int)t.world_y - 128;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    p->mx = (BYTE)(cx >> 8);
    p->my = (BYTE)(cy >> 8);
    p->wx = (BYTE)(cx & 0xFF);
    p->wy = (BYTE)(cy & 0xFF);
    p->px = (BYTE)(p->wx >> 4);
    p->py = (BYTE)(p->wy >> 4);
    p->angle = (BYTE)t.angle;
    BYTE frameBase;
    switch (serverSimGetTankAllianceFor(sim, self, i)) {
      case tankSelf:
        frameBase = t.on_boat ? TANK_SELFBOAT_0 : TANK_SELF_0;
        break;
      case tankAllie:
        frameBase = t.on_boat ? TANK_GOODBOAT_0 : TANK_GOOD_0;
        break;
      default:
        frameBase = t.on_boat ? TANK_EVILBOAT_0 : TANK_EVIL_0;
        break;
    }
    p->frame = (BYTE)(frameBase + t.dir);
    p->playerNum = i;
    p->playerName[0] = '\0';
    if (serverSimGetTankInfo(sim, i, &full)) {
      SDL_strlcpy(p->playerName, full.name, sizeof p->playerName);
    }
  }

  s_lgmCount = 0;
  for (BYTE i = 0; i < MAX_TANKS; i++) {
    LgmRender l;
    if (!serverSimGetLgmRender(sim, i, &l)) {
      continue;
    }
    struct screenLgmObj *n = &s_lgmNodes[s_lgmCount++];
    n->mx = (BYTE)(l.x >> 8);
    n->my = (BYTE)(l.y >> 8);
    n->wx = (BYTE)(l.x & 0xFF);
    n->wy = (BYTE)(l.y & 0xFF);
    n->px = (BYTE)(n->wx >> 4);
    n->py = (BYTE)(n->wy >> 4);
    n->frame = l.frame;
  }

  s_bulletCount = 0;
  int count = serverSimGetShellSnapshot(sim, shells, 256);
  for (int i = 0; i < count && i < 256; i++) {
    addBullet(shells[i].x, shells[i].y,
              (BYTE)(SHELL_DIR0 + utilGetDir(shells[i].angle)),
              utilGetFineDir(shells[i].angle));
  }
  count = serverSimGetExplosionSnapshot(sim, explosions, 128);
  for (int i = 0; i < count && i < 128; i++) {
    const ExplosionRender *e = &explosions[i];
    if (e->length < 1 || e->length > 8) {
      continue;
    }
    addBullet((WORLD)(((WORLD)e->mx << 8) + ((WORLD)e->px << 4)),
              (WORLD)(((WORLD)e->my << 8) + ((WORLD)e->py << 4)), e->length,
              0);
  }
  count = serverSimGetTankExplosionSnapshot(sim, tankExplosions, 64);
  for (int i = 0; i < count && i < 64; i++) {
    addBullet(tankExplosions[i].x, tankExplosions[i].y, SHELL_EXPLOSION1, 0);
  }
  s_fed = true;
}

/* Hands the view the tile sheet, for the classic-tiles ground setting, and
   the active skin's models. */
static void syncTiles(void) {
  unsigned int gen = sdl3DrawGetTilesGeneration();
  scene3dSkinHostSync(&s_skin, s_view, "menu");
  if (s_haveTiles && s_tilesGen == gen) {
    return;
  }
  s_haveTiles = true;
  s_tilesGen = gen;
  const int scale = 2;
  SDL_Surface *sheet = tileLoaderBuildSheet(16 * scale);
  if (sheet == NULL) {
    return;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(sheet, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(sheet);
  if (rgba == NULL) {
    return;
  }
  uint8_t *pixels = SDL_malloc((size_t)rgba->w * (size_t)rgba->h * 4);
  if (pixels != NULL) {
    for (int y = 0; y < rgba->h; y++) {
      SDL_memcpy(pixels + (size_t)y * (size_t)rgba->w * 4,
                 (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                 (size_t)rgba->w * 4);
    }
    mapViewInit();
    scene3dViewSetTileSheet(s_view, pixels, rgba->w, rgba->h, mapViewPosX,
                            mapViewPosY, scale);
    SDL_free(pixels);
  }
  SDL_DestroySurface(rgba);
}

bool bgGame3dDraw(SDL_Renderer *renderer, int width, int height) {
  if (!s_fed || renderer == NULL || width < 1 || height < 1) {
    return false;
  }
  if (s_view == NULL) {
    /* Whether a view can be made on this device is found out once, by the
       game's own check, and a failure here is remembered too, for that
       device: a window made again on another device tries again. */
    SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
    if (device == NULL || device == s_failedDevice ||
        !sdl3DrawScene3dAvailable()) {
      return false;
    }
    /* At the game's own view's samples a pixel, whose pipelines the
       preparation made. */
    s_view = scene3dViewCreateSamples(device, renderer,
                                      sdl3DrawScene3dSamples());
    s_haveTiles = false;
    scene3dSkinHostForget(&s_skin);
    s_lastNs = 0;
    if (s_view == NULL) {
      s_failedDevice = device;
      return false;
    }
    scene3dViewSetFocusFirst(s_view, true);
    scene3dViewSetLabelSelf(s_view, true);
    scene3dViewSetLabelMetrics(s_view, 8.0f, 8.0f);
    scene3dViewSetShake(s_view, false);
    scene3dViewSetMarkedPlayer(s_view, SCENE3D_VIEW_MARK_NONE);
  }
  syncTiles();

  Uint64 now = SDL_GetTicksNS();
  float dt = (s_lastNs == 0) ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;

  /* The looked-at point closes on the followed tank a little each frame. */
  if (!s_haveFocus) {
    s_focusX = s_followX;
    s_focusY = s_followY;
    s_haveFocus = true;
  } else {
    float dx = s_followX - s_focusX, dy = s_followY - s_focusY;
    float a = 1.0f - expf(-BG3D_GLIDE_RATE * dt);
    dx *= a;
    dy *= a;
    float len = sqrtf(dx * dx + dy * dy);
    if (len > BG3D_GLIDE_STEP) {
      dx *= BG3D_GLIDE_STEP / len;
      dy *= BG3D_GLIDE_STEP / len;
    }
    s_focusX += dx;
    s_focusY += dy;
  }
  s_turn = fmodf(s_turn + BG3D_TURN_RATE * dt, 6.2831853f);

  screenLgm lgms = NULL;
  for (int i = s_lgmCount - 1; i >= 0; i--) {
    s_lgmNodes[i].next = lgms;
    lgms = &s_lgmNodes[i];
  }
  screenBullets bullets = NULL;
  for (int i = s_bulletCount - 1; i >= 0; i--) {
    s_bulletNodes[i].next = bullets;
    bullets = &s_bulletNodes[i];
  }

  scene3dViewSetGroundTiles(s_view, gameFrontView3dTiles);
  {
    /* The game's own quality, Custom's values too; its anti-aliasing is the
       view's own, made once for the menus. */
    Scene3dDetail detail;
    gameFrontView3dDetailInEffect(&detail);
    scene3dViewSetQuality(s_view,
                          gameFrontView3dQuality < VIEW3D_QUALITY_CUSTOM
                              ? gameFrontView3dQuality
                              : SCENE3D_VIEW_QUALITY_HIGH);
    scene3dViewSetDetail(s_view, &detail);
  }
  scene3dViewSetWind(s_view, gameFrontView3dWind);
  scene3dViewSetHullFollows(s_view, gameFrontView3dHullFollows);
  scene3dViewSetBaseBeams(s_view, gameFrontView3dHudBaseBeams);
  scene3dViewSetSlide(s_view, BG3D_SLIDE);
  scene3dViewSetZoom(s_view, BG3D_ZOOM);
  scene3dViewSetFocus(s_view, s_focusX, s_focusY, s_turn);

  Scene3dViewParts parts;
  memset(&parts, 0, sizeof parts);
  parts.map = s_map;
  parts.tanks = &s_tanks;
  parts.lgms = &lgms;
  parts.bullets = &bullets;
  parts.heights = s_haveHeights ? s_heights : NULL;
  SDL_Texture *tex = scene3dViewRenderParts(s_view, &parts, width, height, dt);
  /* The loading screen waits for the view's first ground. */
  sdl3DrawScene3dPrepareGroundDrawn(s_view);
  if (tex == NULL) {
    if (scene3dViewLost(s_view)) {
      /* Its GPU device is lost: let go of the view, and the menu goes back
         to its flat picture. */
      SDL_GPUDevice *lostOn = sdl3DrawGetGpuDevice();
      bgGame3dRelease();
      s_failedDevice = lostOn;
    }
    return false;
  }
  SDL_FRect dest = { 0.0f, 0.0f, (float)width, (float)height };
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(renderer, tex, NULL, &dest);

  /* The players' names over their tanks. */
  int count = scene3dViewLabelCount(s_view);
  const Scene3dViewLabel *labels = scene3dViewLabels(s_view);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  for (int i = 0; i < count; i++) {
    const Scene3dViewLabel *l = &labels[i];
    if (l->kind != SCENE3D_LABEL_TANK) {
      continue;
    }
    float w = (float)SDL_strlen(l->text) * 8.0f;
    float x = SDL_floorf(l->x - w * 0.5f), y = SDL_floorf(l->y - 4.0f);
    if (l->moved) {
      SDL_SetRenderDrawColor(renderer, 255, 255, 255, 170);
      SDL_RenderLine(renderer, l->lineX0, l->lineY0, l->lineX1, l->lineY1);
    }
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 200);
    SDL_RenderDebugText(renderer, x + 1.0f, y + 1.0f, l->text);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 235);
    SDL_RenderDebugText(renderer, x, y, l->text);
  }
  return true;
}
