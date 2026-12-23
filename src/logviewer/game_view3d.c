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
 *Name:          Game View 3D
 *Filename:      game_view3d.c
 *Purpose:
 *  See game_view3d.h.
 *
 *  Like game_view.c, this file is on the game's side of the
 *  type names the viewer and the game share: it includes
 *  the game's public headers, which the 3D view reads its
 *  lists through, and none of the viewer's that pull in
 *  backend.h. What it needs of the replayed world comes as
 *  plain bytes in an LvSceneFeed.
 *********************************************************/

/* The standalone LogViewer and the desktop WinBolo (its "Watch a Log" and its
 * lobby reel) are built with LV_SCENE3D. The web viewer, whose source list
 * takes every .c file here, is built without it and compiles nothing below;
 * game_view3d.h gives it, and the reel in the iOS, Android and web clients,
 * calls that do nothing. */
#if defined(LV_SCENE3D)

#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"
#include "tilenum.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"

#include "../gui/tiles.h"
#include "../gui/sdl3/map_colours.h"
#include "../gui/sdl3/sprite_positions.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/scene3d/scene3d_entities.h"
#include "../gui/sdl3/scene3d/scene3d_freecam.h"
#include "../gui/sdl3/scene3d/scene3d_handover.h"
#include "../gui/sdl3/scene3d/scene3d_maker.h"
#include "../gui/sdl3/scene3d/scene3d_ground.h"
#include "../gui/sdl3/scene3d/scene3d_skin_share.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#include "../gui/sdl3/scene3d/scene3d_view_parts.h"
#include "../gui/sdl3/scene3d/scene3d_world_clock.h"
#include "../gui/sdl3/scene3d_skin_host.h"
#include "../gui/sdl3/skin_source.h"

#include "game_view3d.h"
#include "lv_scene_feed.h"

extern SDL_Renderer  *lv_drawGetSDLRenderer(void);
extern SDL_GPUDevice *lv_drawGetGpuDevice(void);
/* draw.c: moves on each time the 2D map's tile atlas is built (draw.h). */
extern unsigned int lv_drawTilesGeneration(void);
extern void lv_clientMutexWaitFor(void);
extern void lv_clientMutexRelease(void);
/* blocks.c: the open recording's ground heights, laid out as the view reads
 * them, or NULL for a flat map. */
extern const uint8_t *lv_blocksGetHeights(void);
/* screen.c: a count that moves on with every jump in the recording. */
extern uint32_t lv_screenSeekSerial(void);
/* screen.c: the moment of the recording shown, in ms of the log. */
extern uint32_t lv_screenGetTimeRunning(void);
/* lv_embed.c (lv_host.h): how many times the game's pace playback runs at, 0
 * while it is paused. */
extern float lv_windowReplayRate(void);
/* screen.c: the tank the camera follows, or -1. */
extern int lv_screenScene3dFollowSlot(void);
/* draw.c: the 2D map as the change to it lines the 3D view up with it
 * (draw.h). The client mutex is held round each. */
extern float lv_drawGetZoomLevel(void);
extern int   lv_drawGetZoomStepIndex(void);
extern int   lv_drawGetZoomStepCount(void);
extern float lv_drawGetZoomStepValue(int index);
extern void  lv_drawSetZoomStop(int stepIndex);
extern bool  lv_drawTakeZoomPast(void);
extern bool  lv_drawView2dMiddle(float wPts, float hPts, float *mapX,
                                 float *mapY, float *squarePts);
extern void  lv_drawView2dPut(int stepIndex, float mapX, float mapY,
                              float wPts, float hPts);
extern void  lv_drawView2dKeep(int kept[4]);
extern void  lv_drawView2dPutBack(const int kept[4]);

/* The tile sheet is built this many times the game's 16 pixel tile, so the
 * ground holds up with the camera close to it. */
#define VIEW3D_SHEET_SCALE 4
#define VIEW3D_DEFAULT_SLIDE 0.30f
/* Until the first picture of a view, or of a log, has all its ground, the
 * view builds ground on its builder's threads, and on this one for no more
 * than this long a frame (scene3dViewSetBuildBudget), while the 2D map is
 * shown in its place. */
#define VIEW3D_FIRST_BUILD_MS 6.0f

static Scene3dView *s_view = NULL;
static bool         s_on = false;
/* The view being made on a thread of its own (startMaker): its shaders and
 * pipelines can take seconds to build where the driver has none of them
 * cached, and the window would stop for that long. The maker keeps its own
 * copy of the device and renderer it makes for (scene3d_maker.h); these are
 * for telling whether what it made is still wanted. */
static Scene3dMaker  *s_maker = NULL;
static SDL_GPUDevice *s_makerDevice = NULL;
static SDL_Renderer  *s_makerRenderer = NULL;
static Uint64         s_makerNs = 0;
/* The view's picture has all its ground and is shown; until then the 2D
 * map is (lv_view3dFrame). From when it was asked for, for the log. */
static bool           s_ready = false;
static Uint64         s_readyAskedNs = 0;
static int            s_readyFrames = 0;
static float          s_readyLongestMs = 0.0f;
static bool         s_haveTiles = false;
static unsigned int s_tilesGen = 0;   /* lv_drawTilesGeneration when built */
static Uint64       s_lastNs = 0;
/* How the replay has moved from frame to frame, which the world in the
 * picture follows (scene3d_world_clock.h). */
static Scene3dReplayPace s_pace;
/* Where the view's models come from: the active skin's model files, which
 * the standalone viewer, having no skin of its own, takes only from
 * WINBOLO_DEBUG_SKIN3D's folder. */
static Scene3dSkinHost s_skin;
/* The skin lv_view3dSetHostSkin chose, NULL for the active skin's, and
 * whether s_skin has been told of it since it was chosen or released. */
static char *s_hostSkin = NULL;
static bool  s_hostSkinTold = true;

static LvSceneFeed *s_feed = NULL;
static OverviewMap *s_map = NULL;
static bool         s_feedWhole = true;  /* the next feed works out every square */
static screenTanks  s_tanks;
static struct screenLgmObj     s_lgmNodes[LV_SCENE_MAX_TANKS];
static struct screenBulletsObj s_bulletNodes[LV_SCENE_MAX_THINGS];

static int   s_mode = LV_VIEW3D_CAMERA_FOLLOW;
static int   s_quality = SCENE3D_VIEW_QUALITY_MEDIUM;
/* A host's own values in place of the quality's (lv_view3dSetDetail). */
static bool          s_detailSet = false;
static Scene3dDetail s_detail;
static bool  s_baseBeams = true;
static bool  s_clouds = true;
static bool  s_cloudsOverhead = true;
static bool  s_wind = true;
static bool  s_tankSmoke = true;
/* The camera: where it looks, the followed tank while there is one and the
 * place the viewer left it otherwise, the way it faces, its slide and its
 * zoom (scene3d_freecam.h). */
static Scene3dFreeCam s_cam = {128.0f, 128.0f, 0.0f, VIEW3D_DEFAULT_SLIDE, 1.0f};
static bool  s_haveFocus = false;
/* What the viewer's mouse and keys may do to it: the numbers the lobby's
 * replay and the map editor share, with no tilt from a turning drag. */
static Scene3dFreeCamRules s_rules;
static bool                s_haveRules = false;

/* The land box of the last feed. */
static bool s_boxHave = false;
static int  s_box[4];

/* A host's own camera (lv_view3dSetHostCamera) and the time its frames are
 * drawn at (lv_view3dHostFrame), and where each tank it has followed was
 * last seen. */
static bool            s_hostOn = false;
static LvView3dHostCam s_hostCam;
/* The host's subjects that are tanks facing the camera's own heading
   (lv_view3dSetHostTrack). */
static bool            s_hostTrackFrom = false, s_hostTrackTo = false;
/* Whether the mines on the ground are marked (lv_view3dSetShowMines). */
static bool            s_showMines = true;
/* How far below the chase angle the host's camera looks, 0 to 1
   (lv_view3dSetHostLow), and whether the view has been given a low look
   since, so that one going back to 0 is taken off the view again. */
static float           s_hostLow = 0.0f;
static bool            s_hostLowSet = false;
static float           s_hostClock = 0.0f;
static bool            s_hostSeen[LV_SCENE_MAX_TANKS];
static float           s_hostLast[LV_SCENE_MAX_TANKS][3];

/* The reel camera: how far down the slide it sits and how far back, how fast
 * it turns (radians a second), how long it stays with one tank, how long it
 * waits on one that has gone, how long it stays on a place it was sent to,
 * and how the looked-at point closes on where it is going (a rate a second
 * and the most squares in one frame, which keeps a change a glide). */
#define REEL_SLIDE      0.22f
#define REEL_ZOOM       1.9f
#define REEL_TURN_RATE  0.10f
#define REEL_STAY_MS    15000
#define REEL_GONE_MS    3000
#define REEL_LOOK_MS    9000
#define REEL_GLIDE_RATE 1.6f
#define REEL_GLIDE_STEP 3.0f

static int    s_reelSlot = -1;      /* the tank the reel camera is with */
static int    s_reelAsked = -1;     /* the followed slot last adopted */
static Uint64 s_reelSinceMs = 0;
static Uint64 s_reelGoneMs = 0;
static Uint64 s_reelLookUntilMs = 0;
static float  s_reelLookX = 0.0f, s_reelLookY = 0.0f;
static float  s_reelDt = 0.0f;
/* The reel camera handed to the player (lv_view3dReelTake), and the slide the
 * viewer had before, put back when it is handed back or the view shuts. */
static bool   s_reelTaken = false;
static float  s_reelSavedSlide = VIEW3D_DEFAULT_SLIDE;

static SDL_FRect s_rect;
static bool      s_haveRect = false;
/* The scene's pixels per point of the host's picture (lv_view3dSetPixelScale). */
static float     s_pxScale = 1.0f;

/* The change to the 2D map that a zoom out past the furthest makes, and the
 * change back (scene3d_handover.h). The 3D view stays on through it. */
static Scene3dHandover     s_hand;
static Scene3dHandoverShow s_handShow;
static Scene3dHandoverMap  s_handMap;
static int    s_handRung = 0;      /* the 2D zoom step it lands on */
static bool   s_handKept = false;  /* the 2D view from before is kept */
static int    s_handKeptView[4];
static float  s_handLandX = 0.0f, s_handLandY = 0.0f; /* where it put the 2D
                                                         view's middle */
static bool   s_handHadInput = false;  /* the 2D map had the input last frame */
static int    s_handLastStep = 0;      /* the 2D zoom step at the last frame */
static Uint64 s_handLastNs = 0;

/* The device the view could not be made on, so that it is tried once and
 * not again on every frame a host asks for it. */
static SDL_GPUDevice *s_failedDevice = NULL;

/* A host that writes every frame (lv_view3dSetSteady): the view's ground is
 * built whole in the frame that first shows it and nothing goes by the clock
 * on the wall. And the samples a pixel the next view made is made for, 0 for
 * the view's own choice (lv_view3dSetSamples). */
static bool s_steady = false;
static int  s_samples = 0;

bool lv_view3dAvailable(void) {
  SDL_GPUDevice *device = lv_drawGetGpuDevice();
  return device != NULL && device != s_failedDevice;
}

bool lv_view3dIsOn(void) {
  return s_on;
}

/* Back at the 3D view as the player had it, with the 2D map left as it is
 * and its zoom free. */
static void handoverForget(void) {
  scene3dHandoverInit(&s_hand);
  memset(&s_handShow, 0, sizeof s_handShow);
  s_handShow.scene = true;
  s_handKept = false;
  s_handHadInput = false;
  s_handLastNs = 0;
  lv_drawSetZoomStop(-1);
  scene3dViewHandover(s_view, NULL, NULL);
}

void lv_view3dSetOn(bool on) {
  bool was = s_on;
  s_on = on && lv_view3dAvailable();
  if (!s_on) {
    s_haveRect = false;
  }
  s_lastNs = 0;
  if (s_on && !was) {
    /* The squares may have changed anywhere on the map while it was off. */
    s_feedWhole = true;
  }
  if (s_on != was || !s_on) {
    handoverForget();
  }
}

/* The next picture is shown once its ground is all built, which is built
 * meanwhile on the builder's threads. */
static void waitForGround(void) {
  s_ready = false;
  s_readyAskedNs = SDL_GetTicksNS();
  s_readyFrames = 0;
  s_readyLongestMs = 0.0f;
  if (s_view != NULL) {
    scene3dViewSetBuildBudget(s_view, s_steady ? 0.0f : VIEW3D_FIRST_BUILD_MS);
  }
}

/* Starts making a view on the viewer's device on a thread of its own; made
 * here and now where no thread can be had. False, with nothing started,
 * while views given up earlier are still being made (scene3dMakerStart):
 * asked again on a later frame. */
static bool startMaker(SDL_Renderer *renderer) {
  SDL_GPUDevice *device = lv_drawGetGpuDevice();
  s_maker = scene3dViewMakerStart(device, renderer,
                                  s_samples > 0 ? s_samples
                                                : scene3dViewDefaultSamples(),
                                  "log viewer 3D");
  if (s_maker == NULL) {
    return false;
  }
  s_makerDevice = device;
  s_makerRenderer = renderer;
  s_makerNs = SDL_GetTicksNS();
  return true;
}

/* Gives up a view being made, without waiting: one still being made is
 * destroyed once it is (scene3dMakerGiveUp). */
static void dropMaker(void) {
  scene3dMakerGiveUp(s_maker);
  s_maker = NULL;
}

/* Takes the view the maker made, once it is done: true when there is one,
 * made for this renderer on the viewer's device as it is now. */
static bool takeMade(SDL_Renderer *renderer) {
  if (!scene3dMakerDone(s_maker)) {
    return false;
  }
  Scene3dView *view = (Scene3dView *)scene3dMakerTake(s_maker);
  s_maker = NULL;
  if (view == NULL) {
    s_failedDevice = s_makerDevice;
    s_on = false;
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "log viewer: the 3D view could not be made on this device");
    return false;
  }
  if (s_makerRenderer != renderer || s_makerDevice != lv_drawGetGpuDevice()) {
    /* Made for a renderer that has since gone. */
    scene3dViewDestroy(view);
    return false;
  }
  s_view = view;
  SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
               "log viewer 3D: view made on its own thread in %.1f ms",
               (double)(SDL_GetTicksNS() - s_makerNs) / 1.0e6);
  return true;
}

/* The view, made on a thread of its own the first time it is asked for and
 * set up here once it is there. False while it is being made, and where it
 * cannot be. */
static bool makeView(SDL_Renderer *renderer) {
  if (s_view != NULL) {
    return true;
  }
  if (s_maker == NULL) {
    if (!lv_view3dAvailable()) {
      s_on = false;
      return false;
    }
    if (!startMaker(renderer)) {
      return false;
    }
  }
  if (!takeMade(renderer)) {
    return false;
  }
  s_haveTiles = false;
  scene3dSkinHostForget(&s_skin);
  s_lastNs = 0;
  scene3dViewSetFocusFirst(s_view, true);
  scene3dViewSetLabelSelf(s_view, true);
  scene3dViewSetShake(s_view, false);
  scene3dViewSetSteady(s_view, s_steady);
  scene3dReplayPaceReset(&s_pace);
  waitForGround();
  return true;
}

void lv_view3dPrepare(void) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  /* Views given up while still being made are destroyed once they are. */
  scene3dMakerCollect();
  if (s_view == NULL && s_maker == NULL && renderer != NULL &&
      lv_view3dAvailable()) {
    (void)startMaker(renderer);
  }
}

bool lv_view3dReady(void) {
  return s_on && s_ready;
}

void lv_view3dReset(void) {
  /* The view picks against the heights and ground of its last render. */
  scene3dViewReset(s_view);
  waitForGround();
  s_feedWhole = true;
  s_haveFocus = false;
  s_lastNs = 0;
  scene3dReplayPaceReset(&s_pace);
  handoverForget();
  /* A host's camera finds every tank afresh. */
  memset(s_hostSeen, 0, sizeof s_hostSeen);
}

static void dropCapture(void);

void lv_view3dShutdown(void) {
  handoverForget();
  s_hostOn = false;
  s_hostClock = 0.0f;
  dropCapture();
  dropMaker();
  scene3dViewDestroy(s_view);
  s_view = NULL;
  s_ready = false;
  s_haveTiles = false;
  if (s_hostSkin != NULL) {
    /* The host's chosen skin stays open, so the next view is told of the same
       source and takes the skin's models kept from this one rather than
       reading them again. lv_view3dHostDone closes it. */
    scene3dSkinHostForget(&s_skin);
  } else {
    scene3dSkinHostRelease(&s_skin);
    s_hostSkinTold = true;
  }
  s_on = false;
  s_haveRect = false;
  if (s_reelTaken) {
    s_reelTaken = false;
    s_cam.slide = s_reelSavedSlide;
    s_mode = LV_VIEW3D_CAMERA_REEL;
  }
  if (s_mode == LV_VIEW3D_CAMERA_REEL) {
    /* The next host starts with the viewer's own camera and zoom. */
    s_mode = LV_VIEW3D_CAMERA_FOLLOW;
    s_cam.zoom = 1.0f;
  }
  free(s_feed);
  s_feed = NULL;
  free(s_map);
  s_map = NULL;
  s_feedWhole = true;
  s_haveFocus = false;
}

struct Scene3dView *lv_view3dView(void) {
  return s_on ? s_view : NULL;
}

bool lv_view3dRect(float *x, float *y, float *w, float *h) {
  if (!s_haveRect) {
    return false;
  }
  if (x != NULL) *x = s_rect.x;
  if (y != NULL) *y = s_rect.y;
  if (w != NULL) *w = s_rect.w;
  if (h != NULL) *h = s_rect.h;
  return true;
}

int lv_view3dCameraMode(void) {
  return s_mode;
}

void lv_view3dSetCameraMode(int mode) {
  if (s_reelTaken) {
    s_reelTaken = false;
    s_cam.slide = s_reelSavedSlide;
  }
  s_mode = (mode == LV_VIEW3D_CAMERA_FREE || mode == LV_VIEW3D_CAMERA_REEL)
               ? mode : LV_VIEW3D_CAMERA_FOLLOW;
  if (mode == LV_VIEW3D_CAMERA_REEL) {
    s_reelSlot = -1;
    s_reelAsked = -1;
    s_reelLookUntilMs = 0;
    s_haveFocus = false;
  }
}

void lv_view3dReelLookAt(float mapX, float mapY) {
  s_reelLookX = mapX;
  s_reelLookY = mapY;
  s_reelLookUntilMs = SDL_GetTicks() + REEL_LOOK_MS;
}

void lv_view3dReelTake(void) {
  if (s_mode != LV_VIEW3D_CAMERA_REEL || s_reelTaken) {
    return;
  }
  /* The free camera draws at s_cam.slide and s_cam.zoom; the reel camera at its own
     slide and its distance times s_cam.zoom. Taking those over keeps the picture
     where it was. */
  s_reelSavedSlide = s_cam.slide;
  s_cam.slide = REEL_SLIDE;
  lv_view3dSetZoom(REEL_ZOOM * s_cam.zoom);
  s_mode = LV_VIEW3D_CAMERA_FREE;
  s_reelTaken = true;
}

void lv_view3dReelGiveBack(void) {
  if (!s_reelTaken) {
    return;
  }
  s_reelTaken = false;
  s_cam.slide = s_reelSavedSlide;
  s_cam.zoom = 1.0f;
  /* Back with the tank it was with, gliding there from where the player left
     the view rather than jumping, and with a whole stay before it moves on. */
  s_mode = LV_VIEW3D_CAMERA_REEL;
  s_reelAsked = -1;
  s_reelSinceMs = SDL_GetTicks();
  s_reelLookUntilMs = 0;
}

bool lv_view3dReelTaken(void) {
  return s_reelTaken;
}

int lv_view3dQuality(void) {
  return s_quality;
}

void lv_view3dSetQuality(int level) {
  /* A level given is drawn with its own values. */
  s_detailSet = false;
  s_quality = level < SCENE3D_VIEW_QUALITY_LOW    ? SCENE3D_VIEW_QUALITY_LOW
            : level > SCENE3D_VIEW_QUALITY_ULTRA ? SCENE3D_VIEW_QUALITY_ULTRA
                                                  : level;
}

void lv_view3dSetDetail(const Scene3dDetail *detail) {
  s_detailSet = detail != NULL;
  if (detail != NULL) {
    s_detail = *detail;
  }
}

void lv_view3dSetBaseBeams(bool on) {
  s_baseBeams = on;
}

void lv_view3dSetClouds(bool on, bool overhead) {
  s_clouds = on;
  s_cloudsOverhead = overhead;
}

void lv_view3dSetWind(bool on) {
  s_wind = on;
}

bool lv_view3dTankSmoke(void) {
  return s_tankSmoke;
}

void lv_view3dSetTankSmoke(bool on) {
  s_tankSmoke = on;
}

bool lv_view3dSetHostSkin(const char *path) {
  char *copy = NULL;
  if (path != NULL && s_hostSkin != NULL && SDL_strcmp(path, s_hostSkin) == 0) {
    /* The skin chosen already: kept open, its models with it. */
    return true;
  }
  if (path != NULL) {
    SkinSource *src = (path[0] != '\0') ? skinSourceOpen(path) : NULL;
    if (path[0] != '\0' && src == NULL) {
      return false;
    }
    skinSourceClose(src);
    copy = SDL_strdup(path);
    if (copy == NULL) {
      return false;
    }
  }
  if (copy == NULL && s_hostSkin == NULL) {
    return true;
  }
  SDL_free(s_hostSkin);
  s_hostSkin = copy;
  s_hostSkinTold = false;
  return true;
}

float lv_view3dSlide(void) {
  return s_cam.slide;
}

void lv_view3dSetSlide(float slide) {
  if (!(slide > 0.0f)) slide = 0.0f;
  if (slide > 1.0f) slide = 1.0f;
  s_cam.slide = slide;
}

float lv_view3dZoom(void) {
  return s_cam.zoom;
}

void lv_view3dSetZoom(float zoom) {
  /* The nearest of the zoom rungs every 3D view steps along. */
  s_cam.zoom = scene3dCameraZoomAllowed(zoom, 1.0f);
}

static const Scene3dFreeCamRules *rules(void) {
  if (!s_haveRules) {
    scene3dFreeCamRulesInit(&s_rules);
    s_haveRules = true;
  }
  return &s_rules;
}

void lv_view3dPan(float fromX, float fromY, float toX, float toY) {
  float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
  if (s_view == NULL || !s_haveFocus) {
    return;
  }
  s_mode = LV_VIEW3D_CAMERA_FREE;
  if (!scene3dViewPickPoint(s_view, fromX, fromY, &ax, &ay) ||
      !scene3dViewPickPoint(s_view, toX, toY, &bx, &by)) {
    return;
  }
  scene3dFreeCamMoveBy(&s_cam, rules(), ax, ay, bx, by);
}

void lv_view3dSetPixelScale(float pxPerPoint) {
  s_pxScale = pxPerPoint > 0.0f ? pxPerPoint : 1.0f;
}

/* Sets off for the 2D map. From the 3D view the 2D view is made ready
 * first, and what it was kept: at the zoom the change lands on, with the
 * point the camera looks at in its middle. */
static void handoverOut(void) {
  if (s_view == NULL || !s_haveRect || s_rect.w < 1.0f || s_rect.h < 1.0f) {
    return;
  }
  if (!scene3dHandoverActive(&s_hand)) {
    float ladder[32];
    int count = lv_drawGetZoomStepCount();
    if (count > 32) count = 32;
    for (int i = 0; i < count; i++) {
      ladder[i] = lv_drawGetZoomStepValue(i);
    }
    s_handRung = scene3dHandoverLanding(ladder, count,
                                        (float)TILE_SIZE_X * s_pxScale,
                                        s_rect.w, s_rect.h,
                                        scene3dFreeCamFurthestZoom());
    float at[3];
    scene3dCameraLookedAt(scene3dViewCamera(s_view), at);
    const float wPts = s_rect.w / s_pxScale, hPts = s_rect.h / s_pxScale;
    lv_clientMutexWaitFor();
    lv_drawView2dKeep(s_handKeptView);
    s_handKept = true;
    lv_drawView2dPut(s_handRung, at[0], at[2], wPts, hPts);
    if (!lv_drawView2dMiddle(wPts, hPts, &s_handLandX, &s_handLandY, NULL)) {
      s_handLandX = at[0];
      s_handLandY = at[2];
    }
    s_handLastStep = lv_drawGetZoomStepIndex();
    lv_clientMutexRelease();
    lv_drawSetZoomStop(s_handRung);
  }
  scene3dHandoverToMap(&s_hand);
}

unsigned lv_view3dCameraInput(const Scene3dFreeCamInput *in, float pxScale) {
  const Scene3dFreeCamRules *r = rules();
  unsigned changed;
  if (scene3dHandoverActive(&s_hand)) {
    /* On the way to the map or back from it the zoom and the slide stay as
       the player left them, for the way back: a step out or a tilt press
       away from the ground goes on to the map, and a step in or a tilt
       press towards it comes back to the 3D view. */
    Scene3dFreeCamInput rest = *in;
    if (in->zoomSteps < 0 || in->tiltUpPress) {
      handoverOut();
    } else if (in->zoomSteps > 0 || in->tiltDownPress) {
      scene3dHandoverTo3d(&s_hand);
    }
    rest.zoomSteps = 0;
    rest.tiltUpPress = false;
    rest.tiltKeys = 0.0f;
    changed = scene3dFreeCamApply(&s_cam, r, &rest);
  } else {
    changed = scene3dFreeCamApply(&s_cam, r, in);
    /* One zoom out past straight down at the furthest rung is the change
       to the 2D map. */
    if (changed & SCENE3D_FREECAM_ZOOM_PAST) {
      handoverOut();
    }
  }
  /* A turn is the player's: the camera leaves the tank it followed. */
  if (changed & SCENE3D_FREECAM_TURNED) {
    s_mode = LV_VIEW3D_CAMERA_FREE;
  }
  float from[2], to[2];
  if (s_haveRect &&
      scene3dFreeCamKeyDrag(r, in, s_rect.w, s_rect.h, pxScale, from, to)) {
    lv_view3dPan(from[0], from[1], to[0], to[1]);
  }
  return changed;
}

void lv_view3dLookAt(float mapX, float mapY) {
  s_mode = LV_VIEW3D_CAMERA_FREE;
  s_cam.x = mapX;
  s_cam.y = mapY;
  s_haveFocus = true;
}

void lv_view3dTurn(float radians) {
  const float turn = 6.2831853f;
  s_mode = LV_VIEW3D_CAMERA_FREE;
  s_cam.heading = fmodf(s_cam.heading + radians, turn);
  if (s_cam.heading < 0.0f) s_cam.heading += turn;
}

/* A tank's centre in map squares: the listed place is the picture's corner. */
static void tankCentre(const LvSceneTank *t, float *x, float *y) {
  *x = (float)t->mx + (float)t->wx / 256.0f + 0.5f;
  *y = (float)t->my + (float)t->wy / 256.0f + 0.5f;
}

int lv_view3dTankAt(float px, float py) {
  float x = 0.0f, y = 0.0f;
  int best = -1;
  float bestD = 0.9f * 0.9f;
  if (s_view == NULL || s_feed == NULL ||
      !scene3dViewPickPoint(s_view, px, py, &x, &y)) {
    return -1;
  }
  for (int i = 0; i < s_feed->tankCount; i++) {
    float tx, ty;
    tankCentre(&s_feed->tanks[i], &tx, &ty);
    float d = (tx - x) * (tx - x) + (ty - y) * (ty - y);
    if (d < bestD) {
      bestD = d;
      best = s_feed->tanks[i].slot;
    }
  }
  return best;
}

/* Hands the view the tile sheet the 2D map is drawn from, built larger,
 * whenever the view is new or the 2D map's has been built again (a change
 * of skin or Tile Detail), and the skin's models. */
static void syncTiles(void) {
  unsigned int gen = lv_drawTilesGeneration();
  if (!s_hostSkinTold) {
    s_hostSkinTold = true;
    if (!scene3dSkinHostChoose(&s_skin, s_hostSkin)) {
      SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                  "3D view: the skin %s did not open; the built-in look is "
                  "drawn",
                  s_hostSkin);
      scene3dSkinHostChoose(&s_skin, "");
    }
  }
  scene3dSkinHostSync(&s_skin, s_view, "log viewer");
  if (s_haveTiles && s_tilesGen == gen) {
    return;
  }
  s_haveTiles = true;
  s_tilesGen = gen;
  int scale = VIEW3D_SHEET_SCALE;
  SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * scale);
  if (sheet == NULL) {
    scale = 1;
    sheet = tileLoaderBuildSheet(TILE_SIZE_X);
  }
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

/* The feed's squares into the map the view reads, every one of them live. */
static void feedToMap(void) {
  bool changed = false;
  for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
      BYTE tile = s_feed->tile[x][y];
      BYTE flags = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                   (s_showMines && s_feed->mine[x][y] ? OVERVIEW_F_MINE : 0);
      /* LV_SCENE_NO_UNDER is the memory's OVERVIEW_UNSEEN. */
      BYTE under = s_feed->under[x][y];
      if (s_map->tile[x][y] != tile || s_map->flags[x][y] != flags ||
          s_map->under[x][y] != under) {
        s_map->tile[x][y] = tile;
        s_map->flags[x][y] = flags;
        s_map->under[x][y] = under;
        changed = true;
      }
    }
  }
  if (changed) {
    s_map->generation++;
  }
  s_map->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
}

/* A palette entry (lv_screenTeamColour) as the colour the 2D map draws it
 * in. */
static void paletteRgba(uint8_t entry, uint8_t rgba[4]) {
  SDL_FColor c = mapColourTeam(entry);
  rgba[0] = (uint8_t)(c.r * 255.0f + 0.5f);
  rgba[1] = (uint8_t)(c.g * 255.0f + 0.5f);
  rgba[2] = (uint8_t)(c.b * 255.0f + 0.5f);
  rgba[3] = 255;
}

/* The feed's lists into the game's own list types, which the view reads as
 * plain data. */
static void feedToLists(screenLgm *lgms, screenBullets *bullets) {
  uint8_t colours[MAX_TANKS][4];
  float damage[MAX_TANKS];
  bool haveColours = s_feed->teamColours;
  uint8_t itemSquares[LV_SCENE_MAX_ITEMS][2];
  uint8_t itemColours[LV_SCENE_MAX_ITEMS][4];
  int itemCount = 0;

  memset(&s_tanks, 0, sizeof s_tanks);
  memset(colours, 160, sizeof colours);
  for (int i = 0; i < MAX_TANKS; i++) {
    damage[i] = SCENE3D_DAMAGE_UNKNOWN;
  }
  for (int i = 0; i < s_feed->tankCount && i < MAX_TANKS; i++) {
    const LvSceneTank *t = &s_feed->tanks[i];
    screenPosTank *p = &s_tanks.pos[s_tanks.numTanksScreen++];
    p->mx = t->mx;
    p->my = t->my;
    p->px = t->px;
    p->py = t->py;
    p->wx = t->wx;
    p->wy = t->wy;
    p->angle = t->angle;
    p->frame = t->frame;
    p->playerNum = t->slot;
    SDL_strlcpy(p->playerName, t->name, sizeof p->playerName);
    if (t->slot < MAX_TANKS) {
      paletteRgba(t->colour, colours[t->slot]);
      /* Every tank's armour as the recording states it: a recording is
         watched after the fact, so all of them may smoke. */
      if (s_tankSmoke && t->damage >= 0.0f) damage[t->slot] = t->damage;
    }
  }
  scene3dViewSetPlayerColours(s_view, haveColours ? colours : NULL, MAX_TANKS);
  scene3dViewSetPlayerDamage(s_view, damage, MAX_TANKS);

  /* The pillboxes and bases in their teams' colours, as the 2D map draws
     them, and a base nobody holds in the view's own colour for one, which
     its tile does not give when it is empty; none when the feed has no team
     colours, and the view then colours them by their tiles. */
  for (int i = 0; haveColours && i < s_feed->itemCount &&
                  i < LV_SCENE_MAX_ITEMS;
       i++) {
    const LvSceneItem *item = &s_feed->items[i];
    itemSquares[itemCount][0] = item->mx;
    itemSquares[itemCount][1] = item->my;
    if (item->neutralBase) {
      scene3dGroundBaseColour(BASE_NEUTRAL, itemColours[itemCount]);
    } else {
      paletteRgba(item->colour, itemColours[itemCount]);
    }
    itemCount++;
  }
  scene3dViewSetItemColours(s_view, itemSquares, itemColours, itemCount);
  scene3dViewSetDeadBases(s_view, (const uint8_t (*)[2])s_feed->deadBases,
                          s_feed->deadBaseCount);

  *lgms = NULL;
  for (int i = s_feed->lgmCount - 1; i >= 0; i--) {
    const LvSceneThing *t = &s_feed->lgms[i];
    struct screenLgmObj *n = &s_lgmNodes[i];
    n->next = *lgms;
    n->mx = t->mx;
    n->my = t->my;
    n->px = t->px;
    n->py = t->py;
    n->wx = t->wx;
    n->wy = t->wy;
    n->frame = t->frame;
    *lgms = n;
  }
  *bullets = NULL;
  for (int i = s_feed->bulletCount - 1; i >= 0; i--) {
    const LvSceneThing *t = &s_feed->bullets[i];
    struct screenBulletsObj *n = &s_bulletNodes[i];
    n->next = *bullets;
    n->mx = t->mx;
    n->my = t->my;
    n->px = t->px;
    n->py = t->py;
    n->wx = t->wx;
    n->wy = t->wy;
    n->frame = t->frame;
    *bullets = n;
  }
}

/* The reel camera's frame: which tank it is with and where it looks. A slot
 * the host newly follows (a name clicked in the lobby) is gone to at once. */
static void moveReelFocus(int followSlot) {
  Uint64 now = SDL_GetTicks();
  const LvSceneTank *with = NULL;
  if (followSlot != s_reelAsked) {
    s_reelAsked = followSlot;
    if (followSlot >= 0) {
      s_reelSlot = followSlot;
      s_reelSinceMs = now;
      s_reelLookUntilMs = 0;
    }
  }
  for (int i = 0; i < s_feed->tankCount; i++) {
    if ((int)s_feed->tanks[i].slot == s_reelSlot) {
      with = &s_feed->tanks[i];
    }
  }
  if (with != NULL) {
    s_reelGoneMs = 0;
  } else if (s_reelGoneMs == 0) {
    s_reelGoneMs = now;
  }
  if (now >= s_reelLookUntilMs &&
      (with != NULL ? now - s_reelSinceMs > REEL_STAY_MS
                    : now - s_reelGoneMs > REEL_GONE_MS || s_reelSlot < 0)) {
    /* The next tank on the map after this one, by slot. */
    const LvSceneTank *next = NULL;
    int nextGap = 0;
    for (int i = 0; i < s_feed->tankCount; i++) {
      const LvSceneTank *t = &s_feed->tanks[i];
      int gap = ((int)t->slot - s_reelSlot + 2 * MAX_TANKS) % MAX_TANKS;
      if (gap != 0 && (next == NULL || gap < nextGap)) {
        next = t;
        nextGap = gap;
      }
    }
    if (next != NULL) {
      with = next;
      s_reelSlot = next->slot;
      s_reelGoneMs = 0;
    }
    s_reelSinceMs = now;
  }

  float toX = s_cam.x, toY = s_cam.y;
  if (now < s_reelLookUntilMs) {
    toX = s_reelLookX;
    toY = s_reelLookY;
  } else if (with != NULL) {
    tankCentre(with, &toX, &toY);
  } else if (!s_haveFocus) {
    if (s_feed->haveLand) {
      toX = (float)(s_feed->landX0 + s_feed->landX1 + 1) * 0.5f;
      toY = (float)(s_feed->landY0 + s_feed->landY1 + 1) * 0.5f;
    } else {
      toX = toY = (float)MAP_ARRAY_SIZE * 0.5f;
    }
  }
  if (!s_haveFocus) {
    s_cam.x = toX;
    s_cam.y = toY;
    s_cam.heading = 0.6f;
    s_haveFocus = true;
  } else {
    float dx = toX - s_cam.x, dy = toY - s_cam.y;
    float a = 1.0f - expf(-REEL_GLIDE_RATE * s_reelDt);
    dx *= a;
    dy *= a;
    float len = sqrtf(dx * dx + dy * dy);
    if (len > REEL_GLIDE_STEP) {
      dx *= REEL_GLIDE_STEP / len;
      dy *= REEL_GLIDE_STEP / len;
    }
    s_cam.x += dx;
    s_cam.y += dy;
  }
  s_cam.heading = fmodf(s_cam.heading + REEL_TURN_RATE * s_reelDt, 6.2831853f);
}

/* Where the camera looks this frame. */
static void moveFocus(int followSlot) {
  if (s_mode == LV_VIEW3D_CAMERA_REEL) {
    /* The reel camera holds still while the camera turns down to the 2D
       map, fades into it and comes back, so the two pictures stay square
       on square; it goes on from where it is after. */
    if (s_haveFocus && scene3dHandoverActive(&s_hand)) {
      return;
    }
    moveReelFocus(followSlot);
    return;
  }
  if (s_mode == LV_VIEW3D_CAMERA_FOLLOW) {
    for (int i = 0; i < s_feed->tankCount; i++) {
      const LvSceneTank *t = &s_feed->tanks[i];
      if ((int)t->slot == followSlot) {
        tankCentre(t, &s_cam.x, &s_cam.y);
        s_cam.heading = scene3dEntityHeadingFromAngle(t->angle);
        s_haveFocus = true;
        return;
      }
    }
  }
  if (!s_haveFocus) {
    /* Nothing followed yet and nowhere left: the middle of the land. */
    if (s_feed->haveLand) {
      s_cam.x = (float)(s_feed->landX0 + s_feed->landX1 + 1) * 0.5f;
      s_cam.y = (float)(s_feed->landY0 + s_feed->landY1 + 1) * 0.5f;
    } else {
      s_cam.x = s_cam.y = (float)MAP_ARRAY_SIZE * 0.5f;
    }
    s_cam.heading = 0.0f;
    s_haveFocus = true;
  }
}

/* One end of a host's camera: the tank's place and the way it faces while it
 * is on the map, where it was last seen while it is not, the middle of the
 * land for one never seen; or the place given. */
static void hostSubject(int slot, float x, float y, float heading, bool track,
                        float out[3]) {
  if (slot < 0 || slot >= LV_SCENE_MAX_TANKS) {
    out[0] = x;
    out[1] = y;
    out[2] = heading;
    return;
  }
  for (int i = 0; i < s_feed->tankCount; i++) {
    const LvSceneTank *t = &s_feed->tanks[i];
    if ((int)t->slot == slot) {
      tankCentre(t, &s_hostLast[slot][0], &s_hostLast[slot][1]);
      s_hostLast[slot][2] = scene3dEntityHeadingFromAngle(t->angle);
      s_hostSeen[slot] = true;
    }
  }
  if (!s_hostSeen[slot]) {
    if (s_feed->haveLand) {
      s_hostLast[slot][0] = (float)(s_feed->landX0 + s_feed->landX1 + 1) * 0.5f;
      s_hostLast[slot][1] = (float)(s_feed->landY0 + s_feed->landY1 + 1) * 0.5f;
    } else {
      s_hostLast[slot][0] = s_hostLast[slot][1] = (float)MAP_ARRAY_SIZE * 0.5f;
    }
    s_hostLast[slot][2] = 0.0f;
  }
  out[0] = s_hostLast[slot][0];
  out[1] = s_hostLast[slot][1];
  out[2] = track ? heading : s_hostLast[slot][2];
}

/* Where a host's camera looks this frame. */
static void moveHostFocus(void) {
  const float turn = 6.2831853f;
  float from[3], to[3];
  float share = s_hostCam.share;
  if (!(share > 0.0f)) share = 0.0f;
  if (share > 1.0f) share = 1.0f;
  hostSubject(s_hostCam.toSlot, s_hostCam.toX, s_hostCam.toY, s_hostCam.toHeading,
              s_hostTrackTo, to);
  hostSubject(s_hostCam.fromSlot, s_hostCam.fromX, s_hostCam.fromY, s_hostCam.fromHeading,
              s_hostTrackFrom, from);
  /* The facing goes round the short way. */
  float swing = fmodf(to[2] - from[2], turn);
  if (swing > turn * 0.5f) swing -= turn;
  if (swing < -turn * 0.5f) swing += turn;
  s_cam.x = from[0] + (to[0] - from[0]) * share;
  s_cam.y = from[1] + (to[1] - from[1]) * share;
  s_cam.heading = fmodf(from[2] + swing * share, turn);
  if (s_cam.heading < 0.0f) s_cam.heading += turn;
  s_haveFocus = true;
}

/* Draws the scene of the present moment at width x height pixels and returns
 * the view's picture, or NULL. dt is the time since the last picture; 0
 * draws everything exactly where the replayed world has it. world is the
 * seconds the world in the picture moves on by, below 0 for the replay's own
 * pace: still while it is paused, the time stepped on a step, and dt times
 * the playback rate while it plays. */
static SDL_Texture *renderScene(int width, int height, float dt, float world) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  screenLgm lgms = NULL;
  screenBullets bullets = NULL;
  Scene3dViewParts parts;
  int followSlot;
  bool fed;

  if (!s_on || renderer == NULL || width < 1 || height < 1) {
    return NULL;
  }
  /* Views given up while still being made are destroyed once they are. */
  scene3dMakerCollect();
  if (!makeView(renderer)) {
    return NULL;
  }
  if (s_feed == NULL) {
    s_feed = calloc(1, sizeof *s_feed);
    if (s_feed != NULL) memset(s_feed->under, LV_SCENE_NO_UNDER, sizeof s_feed->under);
  }
  if (s_map == NULL) {
    s_map = calloc(1, sizeof *s_map);
    if (s_map != NULL) {
      memset(s_map->tile, OVERVIEW_UNSEEN, sizeof s_map->tile);
      memset(s_map->under, OVERVIEW_UNSEEN, sizeof s_map->under);
    }
  }
  if (s_feed == NULL || s_map == NULL) {
    return NULL;
  }
  syncTiles();

  lv_clientMutexWaitFor();
  fed = lv_screenSceneFeed(s_feed, s_feedWhole);
  if (fed && !s_feedWhole &&
      (s_feed->haveLand != s_boxHave || s_feed->landX0 != s_box[0] ||
       s_feed->landY0 != s_box[1] || s_feed->landX1 != s_box[2] ||
       s_feed->landY1 != s_box[3])) {
    /* The land has a different outline: another round's map, or a seek
       across one. The squares outside the new outline still hold the old
       map, so every square is worked out again. */
    fed = lv_screenSceneFeed(s_feed, true);
  }
  followSlot = lv_screenScene3dFollowSlot();
  uint32_t seek = lv_screenSeekSerial();
  uint32_t momentMs = lv_screenGetTimeRunning();
  float rate = lv_windowReplayRate();
  lv_clientMutexRelease();
  {
    /* A jump to another moment of the recording, other than a short step
       forward: the marks and wrecks the view remembers are of the moments
       before the jump. */
    Scene3dReplayFrame pace =
        scene3dReplayPaceFrame(&s_pace, momentMs, seek, rate, dt);
    if (pace.forget) {
      scene3dViewForgetEffects(s_view);
    }
    scene3dViewSetWorldStep(s_view, world >= 0.0f ? world : pace.world);
  }
  if (s_hostOn) {
    scene3dViewSetClock(s_view, s_hostClock);
  }
  if (fed) {
    s_boxHave = s_feed->haveLand;
    s_box[0] = s_feed->landX0;
    s_box[1] = s_feed->landY0;
    s_box[2] = s_feed->landX1;
    s_box[3] = s_feed->landY1;
  }
  if (!fed) {
    return NULL;
  }
  s_feedWhole = false;
  feedToMap();
  feedToLists(&lgms, &bullets);
  s_reelDt = dt;
  if (s_hostOn) {
    moveHostFocus();
  } else {
    moveFocus(followSlot);
  }

  bool reel = !s_hostOn && s_mode == LV_VIEW3D_CAMERA_REEL;
  if (reel || s_hostOn) {
    followSlot = -1;
  }
  if (s_hostOn) {
    scene3dViewSetSlide(s_view, s_hostCam.slide);
    scene3dViewSetZoom(s_view, s_hostCam.zoom);
  } else {
    scene3dViewSetSlide(s_view, reel ? REEL_SLIDE : s_cam.slide);
    scene3dViewSetZoom(s_view, reel ? REEL_ZOOM * s_cam.zoom
                                     : scene3dFreeCamDrawnZoom(&s_cam));
  }
  scene3dViewSetQuality(s_view, s_quality);
  if (s_detailSet) {
    scene3dViewSetDetail(s_view, &s_detail);
  }
  scene3dViewSetBaseBeams(s_view, s_hostOn || s_baseBeams);
  scene3dViewSetClouds(s_view, s_hostOn || s_clouds);
  scene3dViewSetCloudsOverhead(s_view, s_hostOn || s_cloudsOverhead);
  scene3dViewSetWind(s_view, s_hostOn || s_wind);
  /* As in the game: the hull faces the sixteenth of a turn the tank travels
     along and the turret the exact aim. */
  scene3dViewSetHullFollows(s_view, true);
  scene3dViewSetFocus(s_view, s_cam.x, s_cam.y, s_cam.heading);
  /* A host's track camera looks at the tank itself, not ahead of it along a
     facing the tank does not have. */
  scene3dViewSetOffTank(s_view, s_hostOn && s_hostTrackTo);
  /* A host's low camera: the view's look round, held, turned down from the
     chase angle towards the lowest a look round goes. */
  if (s_hostOn && (s_hostLow > 0.0f || s_hostLowSet)) {
    const float deg = 3.14159265f / 180.0f;
    s_hostLowSet = s_hostLow > 0.0f;
    scene3dViewLookKeep(s_view, s_hostLowSet);
    scene3dViewSetLookAngles(s_view, 0.0f,
                             -s_hostLow * (SCENE3D_CAM_CHASE_PITCH -
                                           SCENE3D_CAM_LOOK_MIN_PITCH) * deg);
  }
  /* Turned down over the 2D map's middle, at its square size, through the
     change to it (lv_view3dHandoverFrame). */
  scene3dViewHandover(s_view, &s_handShow, &s_handMap);
  /* The ring goes round the tank the viewer has picked. */
  scene3dViewSetMarkedPlayer(s_view, followSlot >= 0 ? followSlot
                                                     : SCENE3D_VIEW_MARK_NONE);

  memset(&parts, 0, sizeof parts);
  parts.map = s_map;
  parts.tanks = &s_tanks;
  parts.lgms = &lgms;
  parts.bullets = &bullets;
  parts.heights = lv_blocksGetHeights();
  Uint64 began = SDL_GetTicksNS();
  SDL_Texture *tex = scene3dViewRenderParts(s_view, &parts, width, height, dt);
  if (tex == NULL && scene3dViewLost(s_view)) {
    /* Its GPU device is lost: the view is let go of and the 3D view goes
       off, as on a device the view could not be made on. */
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "log viewer: the 3D view's GPU device was lost");
    s_failedDevice = lv_drawGetGpuDevice();
    scene3dViewDestroy(s_view);
    s_view = NULL;
    s_ready = false;
    s_haveTiles = false;
    lv_view3dSetOn(false);
    return NULL;
  }
  if (tex != NULL && !s_ready) {
    float frameMs = (float)(SDL_GetTicksNS() - began) / 1.0e6f;
    if (frameMs > s_readyLongestMs) s_readyLongestMs = frameMs;
    s_readyFrames++;
    if (scene3dViewChunksWaiting(s_view) == 0) {
      /* All there: from here on ground is built in the frame that first
         draws it, as the camera moves on to it. */
      s_ready = true;
      scene3dViewSetBuildBudget(s_view, 0.0f);
      SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                   "log viewer 3D: first picture %d x %d after %.1f ms over "
                   "%d frames, longest frame %.1f ms",
                   width, height,
                   (double)(SDL_GetTicksNS() - s_readyAskedNs) / 1.0e6,
                   s_readyFrames, (double)s_readyLongestMs);
    }
  }
  return tex;
}

bool lv_view3dFrame(float x, float y, float w, float h) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  if (!s_on || renderer == NULL || w < 1.0f || h < 1.0f) {
    return false;
  }
  Uint64 now = SDL_GetTicksNS();
  float dt = (s_lastNs == 0) ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;

  SDL_Texture *tex = renderScene((int)w, (int)h, dt, -1.0f);
  if (tex == NULL || !s_ready) {
    /* The host draws the 2D map in its place meanwhile. */
    return false;
  }
  SDL_FRect dest = { x, y, (float)(int)w, (float)(int)h };
  float share = lv_view3dMapShare();
  if (share > 0.0f) {
    /* Over the 2D map the host drew first, by what is left of the scene's
       share of the picture. */
    scene3dViewCrossFade(renderer, tex, &dest, 1.0f - share);
  } else {
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(renderer, tex, NULL, &dest);
  }
  s_rect = dest;
  s_haveRect = true;
  return true;
}

void lv_view3dHandoverFrame(float w, float h) {
  Uint64 now = SDL_GetTicksNS();
  float dt = (s_handLastNs == 0) ? 0.0f : (float)(now - s_handLastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_handLastNs = now;
  if (!s_on || w < 1.0f || h < 1.0f ||
      (!scene3dHandoverActive(&s_hand) && !s_handKept)) {
    memset(&s_handShow, 0, sizeof s_handShow);
    s_handShow.scene = true;
    return;
  }
  const float wPts = w / s_pxScale, hPts = h / s_pxScale;
  float cx = s_handMap.centreX, cy = s_handMap.centreY;
  float squarePts = 0.0f;
  lv_clientMutexWaitFor();
  /* A zoom in from the zoom the change landed on, which the 2D map left
     undone (lv_drawSetZoomStop), goes back to the 3D view, and a zoom out
     on the way back goes to the map again. */
  if (lv_drawTakeZoomPast()) {
    scene3dHandoverTo3d(&s_hand);
  }
  int step = lv_drawGetZoomStepIndex();
  if (scene3dHandoverMapHasInput(&s_hand) && step < s_handLastStep &&
      !scene3dHandoverTowardsMap(&s_hand)) {
    scene3dHandoverToMap(&s_hand);
  }
  s_handLastStep = step;
  scene3dHandoverStep(&s_hand, dt);
  /* Wherever the 2D map is this frame is where the 3D camera looks down
     from, at the height that gives its square size. */
  if (lv_drawView2dMiddle(wPts, hPts, &cx, &cy, &squarePts)) {
    s_handMap.centreX = cx;
    s_handMap.centreY = cy;
    s_handMap.squarePx = squarePts * s_pxScale;
  }
  bool input = scene3dHandoverMapHasInput(&s_hand);
  if (!input && s_handHadInput &&
      (fabsf(cx - s_handLandX) > 0.5f || fabsf(cy - s_handLandY) > 0.5f)) {
    /* The 3D view has the input back over a 2D map the player moved: the
       camera comes back over the ground it was left on, the reel camera to
       go on from there. */
    s_cam.x = cx;
    s_cam.y = cy;
    s_haveFocus = true;
    if (s_mode == LV_VIEW3D_CAMERA_FOLLOW) {
      s_mode = LV_VIEW3D_CAMERA_FREE;
    }
  }
  s_handHadInput = input;
  bool active = scene3dHandoverActive(&s_hand);
  if (!active && s_handKept) {
    /* Back at the 3D view: the 2D map as the player had it before. */
    lv_drawView2dPutBack(s_handKeptView);
    s_handKept = false;
  }
  lv_clientMutexRelease();
  lv_drawSetZoomStop(active ? s_handRung : -1);
  scene3dHandoverShowOf(&s_hand, &s_handMap, h, &s_handShow);
}

void lv_view3dHostHandover(float seconds, float centreX, float centreY,
                           float squarePx, float viewH) {
  if (!(seconds >= 0.0f)) {
    scene3dHandoverInit(&s_hand);
    memset(&s_handShow, 0, sizeof s_handShow);
    s_handShow.scene = true;
    return;
  }
  scene3dHandoverSetSeconds(&s_hand, seconds);
  s_handMap.centreX = centreX;
  s_handMap.centreY = centreY;
  s_handMap.squarePx = squarePx;
  scene3dHandoverShowOf(&s_hand, &s_handMap, viewH, &s_handShow);
}

bool lv_view3dSceneShown(void) {
  return s_on && s_handShow.scene;
}

float lv_view3dMapShare(void) {
  return (s_on && s_handShow.active) ? s_handShow.fade : 0.0f;
}

bool lv_view3dHasInput(void) {
  /* Not before its first picture: the 2D map is shown until then. */
  return s_on && s_ready && !s_handShow.mapHasInput;
}

bool lv_view3dHandoverBack(void) {
  if (!s_on || !scene3dHandoverActive(&s_hand)) {
    return false;
  }
  scene3dHandoverTo3d(&s_hand);
  return true;
}

SDL_Texture *lv_view3dReelFrame(int width, int height) {
  if (!s_on || width < 1 || height < 1) {
    return NULL;
  }
  Uint64 now = SDL_GetTicksNS();
  float dt = (s_lastNs == 0) ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;

  SDL_Texture *tex = renderScene(width, height, dt, -1.0f);
  if (tex == NULL || !s_ready) {
    /* The host shows its 2D reel meanwhile. */
    return NULL;
  }
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  s_rect.x = s_rect.y = 0.0f;
  s_rect.w = (float)width;
  s_rect.h = (float)height;
  s_haveRect = true;
  return tex;
}

void lv_view3dSetHostCamera(const LvView3dHostCam *cam) {
  if (cam == NULL) {
    if (s_hostOn) {
      /* Back to the view's own clock and the viewer's camera, looking where
         the host's last looked. */
      s_hostOn = false;
      s_hostClock = 0.0f;
      scene3dViewSetClock(s_view, 0.0f);
      s_lastNs = 0;
    }
    return;
  }
  if (!s_hostOn) {
    memset(s_hostSeen, 0, sizeof s_hostSeen);
  }
  s_hostCam = *cam;
  s_hostOn = true;
  s_hostTrackFrom = s_hostTrackTo = false;
  s_hostLow = 0.0f;
}

void lv_view3dSetHostTrack(bool from, bool to) {
  s_hostTrackFrom = from;
  s_hostTrackTo = to;
}

void lv_view3dSetHostLow(float low) {
  s_hostLow = (low > 0.0f) ? (low < 1.0f ? low : 1.0f) : 0.0f;
}

void lv_view3dSetShowMines(bool on) {
  s_showMines = on;
}

SDL_Texture *lv_view3dHostFrame(int width, int height, float step,
                                float clock) {
  if (!s_on || !s_hostOn || width < 1 || height < 1) {
    return NULL;
  }
  if (!(step > 0.0f)) step = 0.0f;
  s_hostClock = clock > 0.0f ? clock : 0.0f;
  SDL_Texture *tex = renderScene(width, height, step, step);
  if (s_steady) {
    /* Each frame finished before the next is begun: a host that reads back
       only some of its frames, and presents none, would otherwise have the
       device's frames pile up behind it, each with its own copy of every
       picture the frames draw into. */
    SDL_GPUDevice *device = lv_drawGetGpuDevice();
    if (device != NULL) {
      SDL_WaitForGPUIdle(device);
    }
  }
  /* The viewer's own frames, if any follow, start their time afresh. */
  s_lastNs = 0;
  if (tex == NULL || !s_ready) {
    return NULL;
  }
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  s_rect.x = s_rect.y = 0.0f;
  s_rect.w = (float)width;
  s_rect.h = (float)height;
  s_haveRect = true;
  return tex;
}

void lv_view3dSetSteady(bool on) {
  SDL_GPUDevice *device = lv_drawGetGpuDevice();
  s_steady = on;
  if (s_view != NULL) {
    scene3dViewSetSteady(s_view, on);
    if (on) {
      scene3dViewSetBuildBudget(s_view, 0.0f);
    }
  }
  /* The views made one after another keep their shaders and pipelines. */
  if (device != NULL) {
    scene3dViewKeepDevice(device, on);
  }
}

void lv_view3dHostDone(SDL_GPUDevice *device) {
  lv_view3dShutdown();
  s_steady = false;
  if (device != NULL) {
    scene3dViewKeepDevice(device, false);
  }
  SDL_free(s_hostSkin);
  s_hostSkin = NULL;
  s_hostSkinTold = true;
  scene3dSkinHostRelease(&s_skin);
  scene3dSkinShareForgetKept();
}

void lv_view3dSetSamples(int samples) {
  s_samples = samples > 0 ? samples : 0;
}

void lv_view3dHostRestart(void) {
  if (s_view != NULL) {
    scene3dViewForgetEffects(s_view);
  }
  scene3dReplayPaceReset(&s_pace);
  memset(s_hostSeen, 0, sizeof s_hostSeen);
}

bool lv_view3dLandBox(int box[4]) {
  if (!s_boxHave || box == NULL) {
    return false;
  }
  memcpy(box, s_box, sizeof s_box);
  return true;
}

bool lv_view3dSavePng(const char *path, int scale, int *outW, int *outH) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  bool saved = false;
  if (!s_on || !s_haveRect || renderer == NULL || path == NULL) {
    return false;
  }
  if (scale < 1) scale = 1;
  if (scale > LV_VIEW3D_PICTURE_MAX_SCALE) scale = LV_VIEW3D_PICTURE_MAX_SCALE;
  /* A size the renderer cannot make a texture of is brought down to the
     scene's own. */
  Sint64 most = SDL_GetNumberProperty(SDL_GetRendererProperties(renderer),
                                      SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER,
                                      0);
  int width = (int)s_rect.w * scale, height = (int)s_rect.h * scale;
  if (most > 0 && (width > most || height > most)) {
    width = (int)s_rect.w;
    height = (int)s_rect.h;
  }

  /* The scene drawn again at the picture's size, with nothing eased, then
     copied through a texture the renderer can read back. */
  SDL_Texture *scene = renderScene(width, height, 0.0f, 0.0f);
  SDL_Texture *copy = scene == NULL ? NULL
      : SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_TARGET, width, height);
  if (copy != NULL) {
    SDL_Texture *before = SDL_GetRenderTarget(renderer);
    if (SDL_SetRenderTarget(renderer, copy)) {
      SDL_SetTextureBlendMode(scene, SDL_BLENDMODE_NONE);
      SDL_RenderTexture(renderer, scene, NULL, NULL);
      SDL_Surface *pixels = SDL_RenderReadPixels(renderer, NULL);
      /* Without the scene's alpha, which is not a picture's. */
      SDL_Surface *opaque = pixels == NULL ? NULL
          : SDL_ConvertSurface(pixels, SDL_PIXELFORMAT_RGB24);
      if (opaque != NULL) {
        saved = SDL_SavePNG(opaque, path);
        SDL_DestroySurface(opaque);
      }
      SDL_DestroySurface(pixels);
    }
    SDL_SetRenderTarget(renderer, before);
    SDL_DestroyTexture(copy);
  }
  /* The next frame's scene is drawn afresh at the window's size. */
  s_lastNs = 0;
  if (saved) {
    if (outW != NULL) *outW = width;
    if (outH != NULL) *outH = height;
  }
  return saved;
}

/* The copy of the scene a GIF's frames are read from. */
static SDL_Texture *s_capture = NULL;
static int          s_captureW = 0, s_captureH = 0;

static void dropCapture(void) {
  if (s_capture != NULL) {
    SDL_DestroyTexture(s_capture);
  }
  s_capture = NULL;
  s_captureW = s_captureH = 0;
}

bool lv_view3dCaptureSize(int *w, int *h) {
  if (!s_on || !s_haveRect) {
    return false;
  }
  if (w != NULL) *w = (int)s_rect.w;
  if (h != NULL) *h = (int)s_rect.h;
  return true;
}

SDL_Texture *lv_view3dCaptureFrame(float dt) {
  SDL_Renderer *renderer = lv_drawGetSDLRenderer();
  int width = 0, height = 0;
  if (renderer == NULL || !lv_view3dCaptureSize(&width, &height)) {
    return NULL;
  }
  /* The clip steps the replay itself, dt of it a frame. */
  SDL_Texture *scene = renderScene(width, height, dt, dt);
  if (scene == NULL) {
    return NULL;
  }
  if (s_capture == NULL || s_captureW != width || s_captureH != height) {
    dropCapture();
    s_capture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                  SDL_TEXTUREACCESS_TARGET, width, height);
    if (s_capture == NULL) {
      return NULL;
    }
    s_captureW = width;
    s_captureH = height;
  }
  SDL_Texture *before = SDL_GetRenderTarget(renderer);
  if (!SDL_SetRenderTarget(renderer, s_capture)) {
    return NULL;
  }
  SDL_SetTextureBlendMode(scene, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(renderer, scene, NULL, NULL);
  SDL_SetRenderTarget(renderer, before);
  /* The window's own frame carries on from this one. */
  s_lastNs = SDL_GetTicksNS();
  return s_capture;
}

#else

typedef int LvView3dNotBuilt;

#endif /* LV_SCENE3D */
