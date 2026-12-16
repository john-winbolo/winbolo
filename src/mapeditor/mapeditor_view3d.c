/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor 3D View
 *Filename:      mapeditor_view3d.c
 *Purpose:
 *  See mapeditor_view3d.h. The map is turned into the
 *  overview memory the 3D view reads, every square live,
 *  and drawn through scene3dViewRenderParts with no
 *  builders or shells, and for tanks only the starts, each
 *  the player's own on a boat. After an edit only the
 *  squares the editor names are read again, and the view
 *  builds only the ground that reads them. The selection is handed to
 *  the view as marks on its squares, and the squares a
 *  paste, the maze or the generator would place as squares
 *  drawn in place of the map's, their tiles worked out
 *  from the map as it would be with them placed.
 *********************************************************/

#include "mapeditor_view3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"
#include "screencalc.h"
#include "tilenum.h"
#include "mapeditor_cam3d.h"
#include "../gui/tiles.h"
#include "../gui/sdl3/sprite_positions.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/scene3d/scene3d_freecam.h"
#include "../gui/sdl3/scene3d/scene3d_handover.h"
#include "../gui/sdl3/view3d_detail.h"
#include "../gui/sdl3/scene3d/scene3d_overlay.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#include "../gui/sdl3/scene3d/scene3d_view_parts.h"
#include "../gui/sdl3/scene3d_skin_host.h"

/* From sdl3draw.h: moves when the skin changes the tiles. */
extern unsigned int sdl3DrawGetTilesGeneration(void);

/* The tile sheet is built this many times the game's 16 pixel tile, so the
 * ground holds up with the camera close to it. */
#define ME3D_SHEET_SCALE    4
/* Ground coming into sight is built on the view's builder threads, and on
 * this one for no more than this long a frame (scene3dViewSetBuildBudget):
 * built all here, the ground a camera moving under the arrow keys brings
 * into sight took long enough to miss the display's refresh, and the next
 * move jumped. */
#define ME3D_BUILD_MS       4.0f

static Scene3dView   *s_view = NULL;
static SDL_Renderer  *s_viewRenderer = NULL;
static SDL_GPUDevice *s_failedDevice = NULL;
static const char    *s_reason = "The 3D view needs the GPU renderer.";

static bool          s_haveTiles = false;
/* Where the view's models come from: the active skin's model files, which
 * the standalone editor, having no skin of its own, takes only from
 * WINBOLO_DEBUG_SKIN3D's folder. */
static Scene3dSkinHost s_skin;
/* How long the squares waiting to be placed last took to work out. */
static float         s_pendingMs = 0.0f;
static unsigned int  s_tilesGen = 0;
static Uint64        s_lastNs = 0;

static OverviewMap  *s_map = NULL;
static uint8_t      *s_heights = NULL;
static bool          s_mapDirty = true;
static const void   *s_lastMap = NULL;
/* The squares changed since the last draw, when the whole map is not to be
 * read again. */
static bool          s_haveChanged = false;
static int           s_changedX0, s_changedY0, s_changedX1, s_changedY1;

/* The squares to outline on the ground, kept until the view is drawn. */
static uint8_t       s_outline[SCENE3D_VIEW_OUTLINED_MAX][2];
static int           s_outlineCount = 0;

/* The selection (meView3dSetSelection), a byte for each square, and the
 * squares waiting to be placed (meView3dSetPending), kept until the view is
 * drawn, with whether either has changed since the view was last told. */
static uint8_t         s_selection[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
static bool            s_haveSelection = false;
static MeView3dPending s_pending[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
static int             s_pendingCount = 0;
static bool            s_marksStale = true;
static bool            s_pendingStale = true;

/* The squares waiting to be placed laid out over the map, which the tile of
 * a square and of its neighbours is worked out from while s_lookPending is
 * set, and what the view is handed: the marks on every square and the
 * squares it draws in place of the map's. */
static bool          s_lookPending = false;
static uint8_t       s_pendSet[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
static uint8_t       s_pendTerrain[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
static uint8_t       s_pendObject[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
static uint8_t       s_pendArmour[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
static uint8_t       s_pendHeight[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
static uint8_t       s_subDone[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
static uint8_t       s_marks[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
static Scene3dSubstitute s_subs[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
static int           s_subCount = 0;

/* The player starts as the tank list the view draws (meView3dSetStarts). */
static screenTanks   s_startTanks;

/* The pillboxes and bases on the map, as the last meView3dDraw gave them. */
static MeView3dPiece s_pills[MAX_PILLS];
static int           s_pillCount = 0;
static MeView3dPiece s_bases[MAX_BASES];
static int           s_baseCount = 0;

/* The game's 3D quality setting, set on the view as each picture is drawn. */
static View3dQuality s_quality = {.choice = SCENE3D_PRESET_MEDIUM};
/* The camera: where it looks, the way it faces, its slide and its zoom, and
 * whether a tilt has taken the zoom off the rungs (mapeditor_cam3d.h). */
static MeCam3d s_camera = {{(float)MAP_ARRAY_SIZE * 0.5f,
                            (float)MAP_ARRAY_SIZE * 0.5f, 0.0f,
                            ME_CAM3D_DEFAULT_SLIDE, 1.0f},
                           false, 1.0f, 1.0f};

/* What the mouse and the keys may do to it (meCam3dRules): a right drag
 * across turns it and up and down tilts it, as a map preview's does, and the
 * arrow keys move the camera over the ground by squares a second
 * (meView3dKeys) rather than drag the picture. */
static const Scene3dFreeCamRules *editorRules(void) {
  static Scene3dFreeCamRules r;
  static bool made = false;
  if (!made) {
    meCam3dRules(&r);
    made = true;
  }
  return &r;
}

/* The change to the 2D canvas this frame (meView3dHandover). */
static Scene3dHandoverShow s_handShow;
static Scene3dHandoverMap  s_handMap;

/* The size of the last picture, for panning about its middle. */
static bool  s_havePicture = false;
static float s_pictureW = 0.0f, s_pictureH = 0.0f;

bool meView3dAvailable(SDL_Renderer *renderer) {
  SDL_GPUDevice *device = renderer != NULL ? SDL_GetGPURendererDevice(renderer)
                                           : NULL;
  if (device == NULL) {
    s_reason = "The 3D view needs the GPU renderer, which could not be "
               "started here or was turned off with WINBOLO_GPU_RENDERER=0.";
    return false;
  }
  if (device == s_failedDevice) {
    s_reason = "The 3D view could not be started on this graphics device.";
    return false;
  }
  return true;
}

const char *meView3dUnavailableReason(void) {
  return s_reason;
}

void meView3dMapChanged(void) {
  s_mapDirty = true;
}

void meView3dSquaresChanged(int x0, int y0, int x1, int y1) {
  if (x1 < x0 || y1 < y0) {
    return;
  }
  if (!s_haveChanged) {
    s_haveChanged = true;
    s_changedX0 = x0;
    s_changedY0 = y0;
    s_changedX1 = x1;
    s_changedY1 = y1;
    return;
  }
  if (x0 < s_changedX0) s_changedX0 = x0;
  if (y0 < s_changedY0) s_changedY0 = y0;
  if (x1 > s_changedX1) s_changedX1 = x1;
  if (y1 > s_changedY1) s_changedY1 = y1;
}

void meView3dSetOutline(const uint8_t *squares, int count) {
  if (squares == NULL || count < 0) count = 0;
  if (count > SCENE3D_VIEW_OUTLINED_MAX) count = SCENE3D_VIEW_OUTLINED_MAX;
  if (count > 0) memcpy(s_outline, squares, (size_t)count * 2);
  s_outlineCount = count;
}

void meView3dSetSelection(const uint8_t *selected) {
  if (selected == NULL) {
    if (s_haveSelection) {
      s_haveSelection = false;
      s_marksStale = true;
    }
    return;
  }
  if (s_haveSelection && memcmp(s_selection, selected, sizeof s_selection) == 0) {
    return;
  }
  memcpy(s_selection, selected, sizeof s_selection);
  s_haveSelection = true;
  s_marksStale = true;
}

void meView3dSetPending(const MeView3dPending *squares, int count) {
  if (squares == NULL || count < 0) count = 0;
  if (count > MAP_ARRAY_SIZE * MAP_ARRAY_SIZE) count = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
  if (count == s_pendingCount &&
      (count == 0 || memcmp(s_pending, squares, (size_t)count * sizeof *squares) == 0)) {
    return;
  }
  if (count > 0) memcpy(s_pending, squares, (size_t)count * sizeof *squares);
  s_pendingCount = count;
  s_pendingStale = true;
  s_marksStale = true;
}

void meView3dSetStarts(const MeView3dStart *starts, int count) {
  if (starts == NULL || count < 0) count = 0;
  meView3dStartTanks(&s_startTanks, starts, count);
}

void meView3dFocusSquare(int *tileX, int *tileY) {
  int x = (int)s_camera.cam.x, y = (int)s_camera.cam.y;
  if (x > MAP_ARRAY_SIZE - 1) x = MAP_ARRAY_SIZE - 1;
  if (y > MAP_ARRAY_SIZE - 1) y = MAP_ARRAY_SIZE - 1;
  if (tileX != NULL) *tileX = x;
  if (tileY != NULL) *tileY = y;
}

void meView3dResetCamera(int tileX, int tileY) {
  if (tileX < 0) tileX = 0;
  if (tileY < 0) tileY = 0;
  if (tileX > MAP_ARRAY_SIZE - 1) tileX = MAP_ARRAY_SIZE - 1;
  if (tileY > MAP_ARRAY_SIZE - 1) tileY = MAP_ARRAY_SIZE - 1;
  const float w = s_camera.pictureW, h = s_camera.pictureH;
  meCam3dInit(&s_camera, (float)tileX + 0.5f, (float)tileY + 0.5f);
  meCam3dSetPicture(&s_camera, w, h);
}

void meView3dShutdown(void) {
  scene3dViewDestroy(s_view);
  s_view = NULL;
  s_viewRenderer = NULL;
  s_haveTiles = false;
  scene3dSkinHostRelease(&s_skin);
  s_havePicture = false;
  free(s_map);
  s_map = NULL;
  free(s_heights);
  s_heights = NULL;
  s_mapDirty = true;
  s_haveChanged = false;
  s_lastMap = NULL;
  s_lastNs = 0;
  s_marksStale = true;
  s_pendingStale = true;
}

void meView3dPointer(float dx, float dy, bool slide, bool turn) {
  if (turn) {
    /* The ground goes the way the pointer does, and a drag up looks more
       nearly straight down with the eye kept as far from what it looks
       at. */
    meCam3dTurn(&s_camera, editorRules(), dx, dy);
    return;
  }
  if (!slide || s_view == NULL || !s_havePicture) {
    return;
  }
  /* The point of the ground under the picture's middle is moved to where the
     pointer took it, which keeps the ground under the pointer. */
  float cx = s_pictureW * 0.5f, cy = s_pictureH * 0.5f;
  float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
  if (!scene3dViewPickPoint(s_view, cx, cy, &ax, &ay) ||
      !scene3dViewPickPoint(s_view, cx + dx, cy + dy, &bx, &by)) {
    return;
  }
  scene3dFreeCamMoveBy(&s_camera.cam, editorRules(), ax, ay, bx, by);
}

unsigned meView3dHands(int zoomSteps, float tiltKeys, bool tiltUpPress,
                       float dt) {
  return meCam3dHands(&s_camera, editorRules(), zoomSteps, tiltKeys,
                      tiltUpPress, dt);
}

void meView3dKeys(float across, float ahead, float squaresPerSecond, float dt) {
  if ((across == 0.0f && ahead == 0.0f) || !(dt > 0.0f) ||
      !(squaresPerSecond > 0.0f)) {
    return;
  }
  Scene3dFreeCamRules r = *editorRules();
  r.keyPanSquares = squaresPerSecond;
  Scene3dFreeCamInput in;
  memset(&in, 0, sizeof in);
  in.dt = dt;
  in.panAcross = across;
  in.panAhead = ahead;
  /* The way the picture faces as drawn, so up is up the picture even while
     the camera is still coming round to a new heading. */
  float yaw = s_camera.cam.heading;
  if (s_view != NULL && s_havePicture) {
    yaw = scene3dViewCamera(s_view)->yaw;
  }
  scene3dFreeCamKeyMove(&s_camera.cam, &r, &in, yaw, 0.0f);
}

void meView3dLookAt(float mapX, float mapY) {
  /* The point looked at is ahead of the camera's place by the slide's look
     ahead; the picture as last drawn says how far. */
  float aheadX = 0.0f, aheadY = 0.0f;
  if (s_view != NULL && s_havePicture) {
    const Scene3dCamera *cam = scene3dViewCamera(s_view);
    float at[3];
    scene3dCameraLookedAt(cam, at);
    aheadX = at[0] - cam->focus[0];
    aheadY = at[2] - cam->focus[2];
  }
  scene3dFreeCamLookTo(&s_camera.cam, editorRules(), mapX, mapY, aheadX,
                       aheadY);
}

bool meView3dGroundSeen(float corners[4][2]) {
  if (s_view == NULL || !s_havePicture) {
    return false;
  }
  const Scene3dCamera *cam = scene3dViewCamera(s_view);
  if (!cam->placed) {
    return false;
  }
  const float px[4] = {0.0f, s_pictureW, s_pictureW, 0.0f};
  const float py[4] = {0.0f, 0.0f, s_pictureH, s_pictureH};
  for (int i = 0; i < 4; i++) {
    float origin[3], dir[3];
    scene3dCameraRay(cam, px[i], py[i], origin, dir);
    if (!scene3dFreeCamGroundSeen(origin, dir, ME_VIEW3D_SEEN_REACH,
                                  corners[i])) {
      return false;
    }
  }
  return true;
}

void meView3dLookedAt(float *mapX, float *mapY) {
  float at[3] = {s_camera.cam.x, 0.0f, s_camera.cam.y};
  if (s_view != NULL && s_havePicture) {
    scene3dCameraLookedAt(scene3dViewCamera(s_view), at);
  }
  *mapX = at[0];
  *mapY = at[2];
}

void meView3dSetLook(float mapX, float mapY) {
  s_camera.cam.x = mapX;
  s_camera.cam.y = mapY;
  if (s_camera.cam.x < 0.0f) s_camera.cam.x = 0.0f;
  if (s_camera.cam.y < 0.0f) s_camera.cam.y = 0.0f;
  if (s_camera.cam.x > (float)MAP_ARRAY_SIZE) {
    s_camera.cam.x = (float)MAP_ARRAY_SIZE;
  }
  if (s_camera.cam.y > (float)MAP_ARRAY_SIZE) {
    s_camera.cam.y = (float)MAP_ARRAY_SIZE;
  }
}

void meView3dHandover(const Scene3dHandoverShow *show,
                      const Scene3dHandoverMap *map) {
  s_handShow = show != NULL ? *show : (Scene3dHandoverShow){0};
  if (map != NULL) s_handMap = *map;
}

bool meView3dPickSquare(float px, float py, int *tileX, int *tileY) {
  int mx = 0, my = 0;
  if (s_view == NULL || !s_havePicture ||
      !scene3dViewPickSquare(s_view, px, py, &mx, &my)) {
    return false;
  }
  if (tileX != NULL) *tileX = mx;
  if (tileY != NULL) *tileY = my;
  return true;
}

bool meView3dProject(float mapX, float mapY, float *px, float *py) {
  if (s_view == NULL || !s_havePicture) {
    return false;
  }
  return scene3dViewProject(s_view, mapX, mapY, 0.0f, px, py);
}

/* Whether a base stands on the square. */
static bool baseAt(BYTE x, BYTE y) {
  for (int i = 0; i < s_baseCount; i++) {
    if (s_bases[i].x == x && s_bases[i].y == y) return true;
  }
  return false;
}

/* Whether a pillbox stands on the square, and its armour if so. */
static bool pillAt(BYTE x, BYTE y, BYTE *armour) {
  for (int i = 0; i < s_pillCount; i++) {
    if (s_pills[i].x == x && s_pills[i].y == y) {
      *armour = s_pills[i].armour;
      return true;
    }
  }
  return false;
}

/* A neighbour's terrain for the shape of a square: a base is road and a mine
 * is the ground under it. With s_lookPending set, a square waiting to be
 * placed counts as placed. */
static BYTE neighbourTerrain(map *mp, BYTE nx, BYTE ny) {
  if (baseAt(nx, ny)) return ROAD;
  if (s_lookPending && s_pendSet[nx][ny] &&
      s_pendObject[nx][ny] == ME_VIEW3D_PENDING_BASE) {
    return ROAD;
  }
  BYTE t = (s_lookPending && s_pendSet[nx][ny]) ? s_pendTerrain[nx][ny]
                                                 : (*mp)->mapItem[nx][ny];
  if (t >= MINE_START && t <= MINE_END) return (BYTE)(t - MINE_SUBTRACT);
  return t;
}

static BYTE squareGround(map *mp, BYTE x, BYTE y);

/* The tile a square shows, worked out from its neighbours as the editor's 2D
 * view does. A pillbox shows by its armour and a base as a neutral one. */
static BYTE squareTile(map *mp, BYTE x, BYTE y) {
  BYTE pillArmour;
  if (pillAt(x, y, &pillArmour)) {
    /* PILL_EVIL_0 down to PILL_EVIL_14 run in order; PILL_EVIL_15 does not. */
    if (pillArmour >= 15) return PILL_EVIL_15;
    return (BYTE)(PILL_EVIL_0 - pillArmour);
  }
  if (baseAt(x, y)) {
    return BASE_NEUTRAL;
  }
  bool pending = s_lookPending && s_pendSet[x][y];
  if (pending && s_pendObject[x][y] == ME_VIEW3D_PENDING_PILL) {
    BYTE armour = s_pendArmour[x][y];
    if (armour >= 15) return PILL_EVIL_15;
    return (BYTE)(PILL_EVIL_0 - armour);
  }
  if (pending && s_pendObject[x][y] == ME_VIEW3D_PENDING_BASE) {
    return BASE_NEUTRAL;
  }
  return squareGround(mp, x, y);
}

/* What the map has under the pillbox a square shows as tile, as squareGround
 * gives it, or OVERVIEW_UNSEEN for a tile that is no pillbox. */
static BYTE squareUnder(map *mp, BYTE x, BYTE y, BYTE tile) {
  if (!scene3dGroundPillOfTile(tile, NULL, NULL)) return OVERVIEW_UNSEEN;
  return squareGround(mp, x, y);
}

/* The tile the ground of a square shows, worked out from its neighbours as
 * the editor's 2D view does, with any pillbox or base on it left out. */
static BYTE squareGround(map *mp, BYTE x, BYTE y) {
  bool pending = s_lookPending && s_pendSet[x][y];
  BYTE terrain = pending ? s_pendTerrain[x][y] : (*mp)->mapItem[x][y];
  if (terrain >= MINE_START && terrain <= MINE_END) {
    terrain = (BYTE)(terrain - MINE_SUBTRACT);
  }
  BYTE aboveLeft  = neighbourTerrain(mp, (BYTE)(x - 1), (BYTE)(y - 1));
  BYTE above      = neighbourTerrain(mp, x, (BYTE)(y - 1));
  BYTE aboveRight = neighbourTerrain(mp, (BYTE)(x + 1), (BYTE)(y - 1));
  BYTE leftPos    = neighbourTerrain(mp, (BYTE)(x - 1), y);
  BYTE rightPos   = neighbourTerrain(mp, (BYTE)(x + 1), y);
  BYTE belowLeft  = neighbourTerrain(mp, (BYTE)(x - 1), (BYTE)(y + 1));
  BYTE below      = neighbourTerrain(mp, x, (BYTE)(y + 1));
  BYTE belowRight = neighbourTerrain(mp, (BYTE)(x + 1), (BYTE)(y + 1));
  switch (terrain) {
  case ROAD:
    return screenCalcRoad(aboveLeft, above, aboveRight, leftPos, rightPos,
                          belowLeft, below, belowRight);
  case BUILDING:
    return screenCalcBuilding(aboveLeft, above, aboveRight, leftPos, rightPos,
                              belowLeft, below, belowRight);
  case FOREST:
    return screenCalcForest(aboveLeft, above, aboveRight, leftPos, rightPos,
                            belowLeft, below, belowRight);
  case RIVER:
    return screenCalcRiver(aboveLeft, above, aboveRight, leftPos, rightPos,
                           belowLeft, below, belowRight);
  case DEEP_SEA:
    return screenCalcDeepSea(aboveLeft, above, aboveRight, leftPos, rightPos,
                             belowLeft, below, belowRight);
  case BOAT:
    return screenCalcBoat(aboveLeft, above, aboveRight, leftPos, rightPos,
                          belowLeft, below, belowRight);
  case CRATER:
    return screenCalcCrater(aboveLeft, above, aboveRight, leftPos, rightPos,
                            belowLeft, below, belowRight);
  default:
    return terrain;
  }
}

/* The squares from (x0, y0) to (x1, y1), corners included and held to the
 * map, into the memory and heights the view reads. The view is told of the
 * squares whose heights changed, so that it builds the ground there and
 * keeps the rest; changed tiles it finds by itself. */
static void mapToView(map *mp, int x0, int y0, int x1, int y1) {
  bool changed = false;
  int hx0 = MAP_ARRAY_SIZE, hy0 = MAP_ARRAY_SIZE, hx1 = -1, hy1 = -1;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > MAP_ARRAY_SIZE - 1) x1 = MAP_ARRAY_SIZE - 1;
  if (y1 > MAP_ARRAY_SIZE - 1) y1 = MAP_ARRAY_SIZE - 1;
  for (int x = x0; x <= x1; x++) {
    for (int y = y0; y <= y1; y++) {
      BYTE raw = (*mp)->mapItem[x][y];
      BYTE tile = squareTile(mp, (BYTE)x, (BYTE)y);
      BYTE under = squareUnder(mp, (BYTE)x, (BYTE)y, tile);
      BYTE flags = (BYTE)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                          ((raw >= MINE_START && raw <= MINE_END)
                               ? OVERVIEW_F_MINE : 0));
      if (s_map->tile[x][y] != tile || s_map->flags[x][y] != flags ||
          s_map->under[x][y] != under) {
        s_map->tile[x][y] = tile;
        s_map->flags[x][y] = flags;
        s_map->under[x][y] = under;
        changed = true;
      }
#ifdef WINBOLO_HEIGHTS
      uint8_t height = (*mp)->height[x][y];
#else
      /* The view draws flat ground: heights the editor carries for a map
         are kept for the file and not shown. */
      uint8_t height = 0;
#endif
      if (s_heights[x * MAP_ARRAY_SIZE + y] != height) {
        s_heights[x * MAP_ARRAY_SIZE + y] = height;
        changed = true;
        if (x < hx0) hx0 = x;
        if (y < hy0) hy0 = y;
        if (x > hx1) hx1 = x;
        if (y > hy1) hy1 = y;
      }
    }
  }
  scene3dViewSquaresChanged(s_view, hx0, hy0, hx1, hy1);
  /* A new generation makes the view compare tiles and heights again. */
  if (changed) {
    s_map->generation++;
  }
  s_map->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
}

/* Hands the view the squares waiting to be placed: each one as it would be,
 * and each square beside one whose tile they would change, worked out from
 * the map with them placed. The view reads the map memory as mapToView last
 * left it. */
static void pendingToView(map *mp) {
  memset(s_pendSet, 0, sizeof s_pendSet);
  memset(s_subDone, 0, sizeof s_subDone);
  for (int i = 0; i < s_pendingCount; i++) {
    const MeView3dPending *p = &s_pending[i];
    s_pendSet[p->x][p->y] = (uint8_t)(1 + (p->hasHeight ? 1 : 0));
    s_pendTerrain[p->x][p->y] = p->terrain;
    s_pendObject[p->x][p->y] = p->object;
    s_pendArmour[p->x][p->y] = p->armour;
#ifdef WINBOLO_HEIGHTS
    s_pendHeight[p->x][p->y] = p->height;
#else
    s_pendHeight[p->x][p->y] = 0;
#endif
  }
  s_subCount = 0;
  s_lookPending = true;
  for (int i = 0; i < s_pendingCount; i++) {
    for (int dx = -1; dx <= 1; dx++) {
      for (int dy = -1; dy <= 1; dy++) {
        int x = s_pending[i].x + dx, y = s_pending[i].y + dy;
        if (x < 0 || y < 0 || x >= MAP_ARRAY_SIZE || y >= MAP_ARRAY_SIZE ||
            s_subDone[x][y]) {
          continue;
        }
        s_subDone[x][y] = 1;
        BYTE tile = squareTile(mp, (BYTE)x, (BYTE)y);
        BYTE under = squareUnder(mp, (BYTE)x, (BYTE)y, tile);
        Scene3dSubstitute *sub = &s_subs[s_subCount];
        memset(sub, 0, sizeof *sub);
        sub->x = (uint8_t)x;
        sub->y = (uint8_t)y;
        sub->tile = tile;
        sub->under = under;
        if (s_pendSet[x][y]) {
          BYTE raw = s_pendTerrain[x][y];
          sub->flags = (uint8_t)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                                 ((raw >= MINE_START && raw <= MINE_END)
                                      ? OVERVIEW_F_MINE : 0));
          if (s_pendSet[x][y] > 1) {
            sub->bits = SCENE3D_SUBSTITUTE_HEIGHT;
            sub->height = s_pendHeight[x][y];
          }
        } else {
          if (tile == s_map->tile[x][y] && under == s_map->under[x][y]) {
            continue;
          }
          sub->flags = s_map->flags[x][y];
        }
        s_subCount++;
      }
    }
  }
  s_lookPending = false;
  scene3dViewSetSubstitutes(s_view, s_subs, s_subCount);
}

/* Hands the view the marks on the ground: the selection's squares and the
 * squares waiting to be placed. */
static void marksToView(void) {
  bool any = false;
  if (s_haveSelection) {
    for (int i = 0; i < MAP_ARRAY_SIZE * MAP_ARRAY_SIZE; i++) {
      s_marks[i] = s_selection[i] ? SCENE3D_VIEW_SQUARE_SELECTED : 0;
    }
    any = true;
  } else {
    memset(s_marks, 0, sizeof s_marks);
  }
  for (int i = 0; i < s_pendingCount; i++) {
    s_marks[s_pending[i].x * MAP_ARRAY_SIZE + s_pending[i].y] |=
        SCENE3D_VIEW_SQUARE_PENDING;
    any = true;
  }
  scene3dViewSetSquareMarks(s_view, any ? s_marks : NULL);
}

/* Hands the view the tile sheet the 2D map is drawn from, built larger, and
 * the skin's models. */
static void syncTiles(void) {
  unsigned int gen = sdl3DrawGetTilesGeneration();
  scene3dSkinHostSync(&s_skin, s_view, "map editor");
  if (s_haveTiles && s_tilesGen == gen) {
    return;
  }
  s_haveTiles = true;
  s_tilesGen = gen;
  int scale = ME3D_SHEET_SCALE;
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

/* Makes the view on the renderer's GPU device, once per renderer. */
static bool makeView(SDL_Renderer *renderer) {
  if (s_view != NULL && s_viewRenderer == renderer) {
    return true;
  }
  /* The device's pipelines being made on another thread (the game's bar, a
     map preview): the canvas shows until they are there, rather than the
     window waiting for them. */
  if (renderer != NULL &&
      scene3dViewDeviceBuilding(SDL_GetGPURendererDevice(renderer),
                                scene3dViewDefaultSamples())) {
    return false;
  }
  meView3dShutdown();
  if (!meView3dAvailable(renderer)) {
    return false;
  }
  SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer);
  s_view = scene3dViewCreate(device, renderer);
  if (s_view == NULL) {
    s_failedDevice = device;
    s_reason = "The 3D view could not be started on this graphics device.";
    return false;
  }
  s_viewRenderer = renderer;
  scene3dSkinHostForget(&s_skin);
  scene3dViewSetFocusFirst(s_view, true);
  scene3dViewSetShake(s_view, false);
  /* Clouds over the map would be in the way of editing it. */
  scene3dViewSetClouds(s_view, false);
  scene3dViewSetBirds(s_view, false);
  scene3dViewSetMarkedPlayer(s_view, SCENE3D_VIEW_MARK_NONE);
  scene3dViewSetHoverSquare(s_view, -1, -1);
  /* The starts' tanks stand where they are listed, and one moved jumps. */
  scene3dViewSetSmoothMotion(s_view, false);
  /* The squares' edges, to count squares by while editing. */
  scene3dViewSetGrid(s_view, true);
  /* Squares are placed by this grid, so it is drawn far stronger than the
     game's. */
  scene3dViewSetGridStrength(s_view, 4.0f);
  scene3dViewSetBuildBudget(s_view, ME3D_BUILD_MS);
  return true;
}

void meView3dReadQuality(void) {
  view3dQualityRead(&s_quality);
}

void meView3dDraw(SDL_Renderer *renderer, map *mp,
                  const MeView3dPiece *pills, int pillCount,
                  const MeView3dPiece *bases, int baseCount,
                  int x, int y, int w, int h, float share) {
  if (renderer == NULL || mp == NULL || *mp == NULL ||
      w < 1 || h < 1 || !makeView(renderer)) {
    return;
  }
  s_pillCount = (pills == NULL || pillCount < 0) ? 0
              : (pillCount > MAX_PILLS) ? MAX_PILLS : pillCount;
  if (s_pillCount > 0) {
    memcpy(s_pills, pills, (size_t)s_pillCount * sizeof *s_pills);
  }
  s_baseCount = (bases == NULL || baseCount < 0) ? 0
              : (baseCount > MAX_BASES) ? MAX_BASES : baseCount;
  if (s_baseCount > 0) {
    memcpy(s_bases, bases, (size_t)s_baseCount * sizeof *s_bases);
  }
  if (s_map == NULL) {
    s_map = calloc(1, sizeof *s_map);
    if (s_map == NULL) {
      return;
    }
    memset(s_map->tile, OVERVIEW_UNSEEN, sizeof s_map->tile);
    memset(s_map->under, OVERVIEW_UNSEEN, sizeof s_map->under);
    s_mapDirty = true;
  }
  if (s_heights == NULL) {
    s_heights = calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    if (s_heights == NULL) {
      return;
    }
    s_mapDirty = true;
  }
  if (s_lastMap != (const void *)*mp) {
    /* Another map: nothing built for the last one is kept. */
    scene3dViewReset(s_view);
    s_lastMap = (const void *)*mp;
    s_mapDirty = true;
  }
  bool readMap = s_mapDirty || s_haveChanged;
  if (s_mapDirty) {
    mapToView(mp, 0, 0, MAP_ARRAY_SIZE - 1, MAP_ARRAY_SIZE - 1);
    s_mapDirty = false;
  } else if (s_haveChanged) {
    /* A square's tile is worked out from the squares round it, so those
       are read again too. */
    mapToView(mp, s_changedX0 - 1, s_changedY0 - 1, s_changedX1 + 1,
              s_changedY1 + 1);
  }
  /* The squares beside those waiting to be placed are worked out from the
     map, so a change to it works them out again. */
  if (s_pendingStale || (readMap && s_pendingCount > 0)) {
    Uint64 start = SDL_GetTicksNS();
    pendingToView(mp);
    s_pendingMs = (float)(SDL_GetTicksNS() - start) / 1.0e6f;
    s_pendingStale = false;
  }
  if (s_marksStale) {
    marksToView();
    s_marksStale = false;
  }
  s_haveChanged = false;
  scene3dViewSetOutlinedSquares(s_view, &s_outline[0][0], s_outlineCount);
  syncTiles();

  Uint64 now = SDL_GetTicksNS();
  float dt = (s_lastNs == 0) ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;

  if (s_quality.choice == VIEW3D_QUALITY_CUSTOM) {
    Scene3dDetail detail;
    view3dQualityShown(&s_quality, &detail);
    scene3dViewSetDetail(s_view, &detail);
  } else {
    scene3dViewSetQuality(s_view, s_quality.choice);
  }
  meCam3dSetPicture(&s_camera, (float)w, (float)h);
  scene3dViewSetSlide(s_view, s_camera.cam.slide);
  scene3dViewSetZoom(s_view, meCam3dDrawnZoom(&s_camera));
  scene3dViewSetFocus(s_view, s_camera.cam.x, s_camera.cam.y, s_camera.cam.heading);
  scene3dViewHandover(s_view, &s_handShow, &s_handMap);

  Scene3dViewParts parts;
  memset(&parts, 0, sizeof parts);
  parts.map = s_map;
  parts.heights = s_heights;
  parts.tanks = &s_startTanks;
  SDL_Texture *tex = scene3dViewRenderParts(s_view, &parts, w, h, dt);
  {
    /* What the squares waiting to be placed cost, for measuring with the
       application's log at debug. */
    int wanted = 0, built = 0;
    float ms = 0.0f, renderMs = 0.0f;
    scene3dViewSubstituteStats(s_view, &wanted, &built, &ms);
    scene3dViewStats(s_view, &renderMs, NULL, NULL);
    if (built > 0 || s_pendingMs > 0.0f) {
      SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                   "editor 3D: %d squares waiting, %d squares handed over in "
                   "%.2f ms; chunks %d of %d built in %.2f ms; render %.2f ms",
                   s_pendingCount, s_subCount, s_pendingMs, built, wanted, ms,
                   renderMs);
    }
    s_pendingMs = 0.0f;
  }
  if (tex == NULL) {
    if (scene3dViewLost(s_view)) {
      /* Its GPU device is lost: the view is let go of and not made again
         on that device, as where it could not be started. */
      s_failedDevice = SDL_GetGPURendererDevice(renderer);
      s_reason = "The 3D view could not be started on this graphics device.";
      meView3dShutdown();
    }
    return;
  }
  SDL_FRect dest = { (float)x, (float)y, (float)w, (float)h };
  if (share < 1.0f) {
    /* Over the 2D canvas drawn under it, through the fade to it. */
    scene3dViewCrossFade(renderer, tex, &dest, share);
  } else {
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(renderer, tex, NULL, &dest);
  }
  s_havePicture = true;
  s_pictureW = (float)w;
  s_pictureH = (float)h;
}
