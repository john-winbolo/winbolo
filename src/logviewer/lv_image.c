/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * A picture of the map at one moment of a recording, with no window on the
 * screen. lv_image.h says what it is for and how it is asked for. Temporary:
 * it exists to compare the viewer's map drawing before and after a change to
 * it, and is deleted with that work.
 *
 * The log is opened and played as lv_dump.c does: from its first byte, one
 * 20 ms step at a time, with the decoder's listener set so no host callback
 * runs. The drawing is what the viewer's own window does for one frame
 * (lvHostRenderFrame in logviewer.c): lv_screenUpdate, which reaches
 * lv_drawMainScreen, which fills the render target and copies it to the
 * window with the overlays over it. The window is on SDL's dummy video
 * driver, so nothing appears on the screen, and the renderer is the software
 * one, so two runs draw the same pixels.
 *
 * Nothing here reads the preferences document: main.c calls this before it
 * loads it, and every setting the drawing reads from it is set here.
 *
 * With -gameview the picture is the game view instead (game_view.c), entered
 * and drawn for one frame as the viewer's grave key and frame do it
 * (imageGameView). The window is made at the game view's size, and the
 * scenario markers' breathing is held still by lv_drawSetImageClock, so two
 * runs draw the same pixels.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "lv_global.h"
#include "clientmutex.h"
#include "draw.h"
#include "tiles.h"
#include "logviewer.h"
#include "lv_host.h"          /* g_lv */
#include "lv_presentation.h"  /* lv_screenHasServerTick, lv_screenServerTickAt */
#include "lv_dock_fit.h"      /* lvFitTilesCover */
#include "lv_first_view.h"    /* lvLandBoxMidPx */
#include "lv_team_colour.h"   /* lvTeamColourDefault */
#include "lv_window_size.h"   /* lvWindowSizeParse */
#include "lv_image.h"
#include "game_view.h"        /* lv_drawGameViewSetup, lv_drawGameViewTeardown */
#include "imgui/imgui_game_view.h"  /* lv_imgui_game_view_init_camera */
#include "../gui/sdl3/gfx_settings.h"  /* Tile Detail and the simplified view */

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "imgui/imgui_main_menu.h"   /* lv_g_show_regions, lv_imgui_get_menu_bar_height */
#ifndef __APPLE__
#include "imgui/imgui_context.h"     /* the menu bar's height needs a context here */
#endif

/* Defined in screen.c, where lv_screenUpdate calls it: the squares of the
   view, from the map at the playback time, with no tank, shell or builder
   list made. */
void lv_screenUpdateView(updateType value);

/* Playback time per decoder step, as in lv_dump.c. */
#define IMAGE_STEP_MS     20u
/* Most rounds looked at, as in lv_dump.c. */
#define IMAGE_ROUNDS_MAX  64

#define IMAGE_DEFAULT_W   1024
#define IMAGE_DEFAULT_H   768

/* The game view's window before its zoom (GV_SCREEN_W and GV_SCREEN_H in
   game_view.c), and the zoom the grave key starts it at. */
#define IMAGE_GAMEVIEW_W     515
#define IMAGE_GAMEVIEW_H     325
#define IMAGE_GAMEVIEW_ZOOM  3

typedef struct {
  const char *prefix;
  const char *logPath;
  bool        haveTick;
  uint32_t    tick;
  bool        haveMs;
  uint32_t    ms;
  int         round;        /* 1 is the first; 0 lets the tool choose */
  int         zoomStep;     /* index into the viewer's zoom steps */
  int         width, height;
  bool        teamColours;
  int         player;       /* -1 for none */
  bool        simple;
  bool        haveCentre;
  int         centreX, centreY;
  bool        noSprites;
  int         sheetScale;   /* 1 to 4: the tile sheet's scale (lv_drawSetImageSheetScale) */
  bool        gameView;     /* -gameview: the game view instead of the map */
  int         gameZoom;     /* the game view's zoom, 1 to 4; 0 until -zoom sets it */
  bool        haveSize;     /* -size was given */
  bool        haveSimple;   /* -simple was given */
} ImageOptions;

typedef struct {
  uint32_t startMs;
  uint32_t endMs;
  uint32_t firstTick;
  uint32_t lastTick;
} ImageRound;

/* The tick the Controls panel shows at ms (lv_dump.c's dumpTickAt). */
static uint32_t imageTickAt(uint32_t ms) {
  return lv_screenHasServerTick() ? lv_screenServerTickAt(ms) : ms / IMAGE_STEP_MS;
}

/* The log's rounds, split where the tick goes down (lv_dump.c's
   dumpFindRounds). */
static int imageFindRounds(uint32_t totalMs, ImageRound *rounds) {
  uint64_t ms;
  uint32_t prev = 0;
  int      n = 0;

  for (ms = IMAGE_STEP_MS; ms <= totalMs; ms += IMAGE_STEP_MS) {
    uint32_t tick = imageTickAt((uint32_t)ms);
    if (n == 0 || (tick < prev && n < IMAGE_ROUNDS_MAX)) {
      rounds[n].startMs   = (uint32_t)ms;
      rounds[n].firstTick = tick;
      n++;
    }
    rounds[n - 1].endMs    = (uint32_t)ms;
    rounds[n - 1].lastTick = tick;
    prev = tick;
  }
  return n;
}

/* The first step of the round at or past tick, or 0 (lv_dump.c's
   dumpStepAtTick). */
static uint32_t imageStepAtTick(const ImageRound *r, uint32_t tick) {
  uint64_t ms;

  for (ms = r->startMs; ms <= r->endMs; ms += IMAGE_STEP_MS) {
    if (imageTickAt((uint32_t)ms) >= tick) {
      return (uint32_t)ms;
    }
  }
  return 0;
}

/* The playback time to draw at, from -ms or -tick and -round, with the same
   rules as -dump. Writes the reason to stderr and returns FALSE when the log
   does not hold it. */
static bool imageTargetMs(const ImageOptions *o, uint32_t totalMs, uint32_t *targetMs) {
  static ImageRound rounds[IMAGE_ROUNDS_MAX];
  int numRounds = imageFindRounds(totalMs, rounds);
  int roundIdx = -1;
  int i;

  if (numRounds == 0) {
    fprintf(stderr, "-image: the log holds no playback steps\n");
    return FALSE;
  }
  if (o->round > numRounds || o->round < 0) {
    fprintf(stderr, "-image: the log has %d rounds; round %d was asked for\n",
            numRounds, o->round);
    return FALSE;
  }
  if (o->haveTick) {
    for (i = 0; i < numRounds && roundIdx < 0; i++) {
      if (o->round != 0 && o->round != i + 1) {
        continue;
      }
      if (o->tick >= rounds[i].firstTick && o->tick <= rounds[i].lastTick) {
        roundIdx = i;
      }
    }
    if (roundIdx < 0) {
      fprintf(stderr, "-image: tick %u is not in %s (see the round lines of -dump)\n",
              (unsigned)o->tick, o->round != 0 ? "that round" : "any round of the log");
      return FALSE;
    }
    *targetMs = imageStepAtTick(&rounds[roundIdx], o->tick);
    return TRUE;
  }
  *targetMs = ((o->ms + IMAGE_STEP_MS - 1u) / IMAGE_STEP_MS) * IMAGE_STEP_MS;
  if (*targetMs < IMAGE_STEP_MS) *targetMs = IMAGE_STEP_MS;
  if (*targetMs > rounds[numRounds - 1].endMs) {
    fprintf(stderr, "-image: %u ms is past the end of the log (%u ms)\n",
            (unsigned)o->ms, (unsigned)rounds[numRounds - 1].endMs);
    return FALSE;
  }
  for (i = 0; i < numRounds; i++) {
    if (*targetMs >= rounds[i].startMs && *targetMs <= rounds[i].endMs) {
      roundIdx = i;
    }
  }
  if (roundIdx < 0 || (o->round != 0 && o->round != roundIdx + 1)) {
    fprintf(stderr, "-image: %u ms is not in round %d\n", (unsigned)o->ms, o->round);
    return FALSE;
  }
  return TRUE;
}

/* Read what the renderer's current target holds and write it as a PNG. */
static bool imageSave(SDL_Renderer *renderer, const char *prefix, const char *suffix) {
  char         path[FILENAME_MAX];
  SDL_Surface *s;
  bool         ok;
  int          n;

  n = snprintf(path, sizeof(path), "%s%s", prefix, suffix);
  if (n < 0 || (size_t)n >= sizeof(path)) {
    fprintf(stderr, "-image: the path %s%s is too long\n", prefix, suffix);
    return FALSE;
  }
  s = SDL_RenderReadPixels(renderer, NULL);
  if (s == NULL) {
    fprintf(stderr, "-image: could not read the picture for %s: %s\n", path, SDL_GetError());
    return FALSE;
  }
  ok = SDL_SavePNG(s, path);
  if (!ok) {
    fprintf(stderr, "-image: could not write %s: %s\n", path, SDL_GetError());
  }
  SDL_DestroySurface(s);
  return ok;
}

/* The map drawn for one frame, as lvHostRenderFrame does it, into the window
   and the render target. With noSprites the tank, shell and builder lists
   handed to the drawing are empty. */
static void imageDrawFrame(SDL_Renderer *renderer, bool noSprites) {
  LogViewerState *lv = g_lv;

  /* The target was made by SDL with no picture in it; every square is
     drawn below, but nothing is left to what the memory held. */
  SDL_SetRenderTarget(renderer, lv_drawGetGameTexture());
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderClear(renderer);
  SDL_SetRenderTarget(renderer, NULL);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderClear(renderer);

  lv_clientMutexWaitFor();
  if (noSprites) {
    screenTanks   st;
    screenBullets sb;
    screenLgm     sl;
    screenLgmCreate(&sl);
    sb = screenBulletsCreate();
    screenTanksCreate(&st);
    lv_screenUpdateView(redraw);
    lv_drawMainScreen(&lv->view, &lv->mineView, &st, NULL, &sb, &sl,
                      FALSE, FALSE, 0, FALSE, 0, 0, FALSE, 0, 0);
    screenTanksDestroy(&st);
    screenBulletsDestroy(&sb);
    screenLgmDestroy(&sl);
  } else {
    lv_screenUpdate(redraw);
  }
  lv_clientMutexRelease();
}

/* The game view (game_view.c) for one frame, written to <prefix>-window.png.
   It is entered as the grave key enters it (lvHostHandleGameViewKey in
   logviewer.c): team colours off, the view set up at the zoom, the camera
   centred on the followed tank. The frame is lvHostRenderFrame's for the game
   view: the camera moved after the tank, the perspective checked, "self" set
   to the followed player around lv_screenUpdate, which reaches
   lv_drawMainScreen and from there lv_drawGameViewFrame. No ImGui window or
   menu bar is drawn over it. Then the view is left as the grave key leaves
   it, which puts the window's size and the team colours back. */
static int imageGameView(SDL_Renderer *renderer, const ImageOptions *o) {
  LogViewerState *lv = g_lv;
  BYTE savedSelf;
  int  result = LV_IMAGE_OK;

  lv->cameraSlot = (BYTE)o->player;
  lv->savedUseTeamColours = lv->useTeamColours;
  lv->useTeamColours = FALSE;
  lv_drawGameViewSetup(o->gameZoom);
  lv_imgui_game_view_init_camera(lv);
  lv->gameView = TRUE;

  if (lv_drawGameViewGetZoom() != o->gameZoom) {
    fprintf(stderr, "-image: the game view did not start at zoom %d\n", o->gameZoom);
    result = LV_IMAGE_ERR_VIDEO;
  } else {
    /* The window was made by SDL with no picture in it; the game view
       fills it, but nothing is left to what the memory held. */
    SDL_SetRenderTarget(renderer, NULL);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);

    lv_imgui_game_view_update_camera(lv);
    if (lv_playersHasPerspective() == TRUE) {
      lv_clientMutexWaitFor();
      lv_screenCheckPerspective();
      lv_clientMutexRelease();
    }
    savedSelf = lv_playersGetSelf();
    lv_playersSetSelf(lv->cameraSlot);
    lv_clientMutexWaitFor();
    lv_screenUpdate(redraw);
    lv_clientMutexRelease();
    lv_playersSetSelf(savedSelf);

    /* The game view draws to the window and leaves it the target. */
    SDL_SetRenderTarget(renderer, NULL);
    if (!imageSave(renderer, o->prefix, "-window.png")) {
      result = LV_IMAGE_ERR_WRITE;
    }
  }

  lv_drawGameViewTeardown();
  lv->useTeamColours = lv->savedUseTeamColours;
  lv->gameView = FALSE;
  return result;
}

/* Open the log, play it to the time asked, draw and write the pictures. */
static int imageRun(const ImageOptions *o) {
  static const LvDecodeObserver quiet = { NULL, NULL, NULL };
  SDL_Window   *window = NULL;
  SDL_Renderer *renderer = NULL;
  LogViewerState *lv = NULL;
  char      logPath[FILENAME_MAX];
  bool      ttf = FALSE, video = FALSE, mutex = FALSE, drawUp = FALSE;
#ifndef __APPLE__
  bool      imgui = FALSE;
#endif
  int       hideLobby = 0;
  bool      hideLobbySaved = FALSE;
  int       result = LV_IMAGE_OK;
  uint32_t  targetMs = 0;
  float     zoom, tilePx, menuH;
  int       n, i;

  n = snprintf(logPath, sizeof(logPath), "%s", o->logPath);
  if (n < 0 || (size_t)n >= sizeof(logPath)) {
    fprintf(stderr, "-image: the log path is too long\n");
    return LV_IMAGE_ERR_ARGS;
  }

  /* The dummy driver: the offscreen one fails on macOS, where SDL asks it
     for an OpenGL window. */
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    fprintf(stderr, "-image: SDL video did not start: %s\n", SDL_GetError());
    return LV_IMAGE_ERR_VIDEO;
  }
  video = TRUE;
  if (!TTF_Init()) {
    fprintf(stderr, "-image: SDL_ttf did not start: %s\n", SDL_GetError());
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }
  ttf = TRUE;
  /* No SDL_WINDOW_HIGH_PIXEL_DENSITY: one window unit is one pixel, so the
     viewer's pixel scale (lvDrawPixelScale) is 1 on every machine. */
  window = SDL_CreateWindow("WinBolo Log Viewer", o->width, o->height, 0);
  if (window == NULL) {
    fprintf(stderr, "-image: no window: %s\n", SDL_GetError());
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }
  renderer = SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
  if (renderer == NULL) {
    fprintf(stderr, "-image: no software renderer: %s\n", SDL_GetError());
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }

  /* What main.c would take from the game's preferences: the built-in art
     (no skin is made active) at Tile Detail Classic, and the simplified view
     as asked. */
  gfxSetTileDetail(GFX_TILE_DETAIL_CLASSIC);
  gfxSetSimplifiedZoomOut(o->simple);
  if (o->gameView) {
    /* The game view's shells, tanks and builders (mapview.c) also read the
       animation settings: their defaults, Classic and no smooth shells. */
    gfxSetAnimSmoothness(GFX_ANIM_CLASSIC);
    gfxSetSmoothShells(FALSE);
  }

  lv = lv_decoderCreate(FALSE);
  if (lv == NULL) {
    fprintf(stderr, "-image: out of memory\n");
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }
  g_lv = lv;
  lv->window = window;
  lv->renderer = renderer;
  lv->ownsWindow = FALSE;
  lv->isSoundsPlaying = FALSE;
  if (lv_clientMutexCreate() == FALSE) {
    fprintf(stderr, "-image: could not create the client mutex\n");
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }
  mutex = TRUE;

#ifndef __APPLE__
  /* Off macOS the viewer's menu bar is in the window, and the map starts
     below it; its height is read from ImGui. No panel is drawn. */
  if (lv_imgui_context_init(window, renderer) == 0) {
    fprintf(stderr, "-image: ImGui did not start\n");
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }
  imgui = TRUE;
#endif

  /* The zoom, then the squares across and down that cover the window at
     it, as a zoom step does (lv_drawApplyZoomStep). */
  lv_drawSetZoomStepIndexRaw(o->zoomStep);
  zoom = lv_drawGetZoomLevel();
  tilePx = (float)TILE_SIZE_X * zoom;
  menuH = SDL_floorf(lv_imgui_get_menu_bar_height());
  lv_screenSetSizeX((BYTE)lvFitTilesCover(o->width, tilePx));
  lv_screenSetSizeY((BYTE)lvFitTilesCover(o->height - (int)menuH, tilePx));

  /* The tile sheet, the team sheets, the fonts and the render target, as
     the viewer inside the game sets them up on its window, with the tile
     sheet at the scale asked. The window has a pixel density of 1, so the
     render target is drawn at the zoom rounded up, at most that scale. */
  lv_drawSetImageSheetScale(o->sheetScale);
  if (lv_drawSetupWithHandles(window, renderer) == FALSE) {
    fprintf(stderr, "-image: the art in data/ could not be loaded\n");
    result = LV_IMAGE_ERR_VIDEO;
    goto done;
  }
  drawUp = TRUE;

  /* What the standalone viewer shows with no preferences saved
     (lv_imgui_main_menu_init and lv_imgui_main_menu_standalone_defaults),
     with the regions on so a scenario's are in the picture. Hit boxes stay
     off: their dots pulse by the wall clock. */
  lv_drawSetTankBars(1);
  lv_drawSetBuilderStatus(1);
  lv_drawSetPillNumbers(1);
  lv_drawSetBaseNumbers(0);
  lv_g_show_regions = true;
  lv_drawSetImageClock(1);

  /* The whole file is played from its first byte, as -dump does, with no
     host callback (lv_screenSetObserver). */
  hideLobby = lv_screenGetHideLobby();
  hideLobbySaved = TRUE;
  lv_screenSetHideLobby(0);
  lv_screenSetObserver(&quiet);
  if (lv_screenLoadMap(logPath, 4) != TRUE) {
    fprintf(stderr, "-image: %s could not be opened or is not a WinBolo log\n", o->logPath);
    result = LV_IMAGE_ERR_OPEN;
    goto done;
  }
  lv->isLoaded = TRUE;
  lv->fastForwarding = TRUE;

  if (!imageTargetMs(o, lv->totalTimeMs, &targetMs)) {
    result = LV_IMAGE_ERR_TICK;
    goto done;
  }
  while (lv->isPlaying == TRUE && (uint64_t)lv->timeRunning + IMAGE_STEP_MS <= targetMs) {
    lv_screenLogTick();
  }
  if (lv->timeRunning != targetMs) {
    fprintf(stderr, "-image: the log ended at %u ms, before %u ms\n",
            (unsigned)lv->timeRunning, (unsigned)targetMs);
    result = LV_IMAGE_ERR_TICK;
    goto done;
  }
  lv_screenSetObserver(NULL);
  lv->fastForwarding = FALSE;

  /* Team colours and the Team Colours dialog's defaults (loadPreferences
     with nothing saved). */
  lv->useTeamColours = o->teamColours ? TRUE : FALSE;
  for (i = 0; i < LV_TEAM_COLOUR_SLOTS; i++) {
    lv->tc[i] = lvTeamColourDefault(i);
  }

  lv_clientMutexWaitFor();
  if (o->player >= 0) {
    lv_screenTogglePerspective((BYTE)o->player);
    if (lv_screenPerspectivePlayer() != o->player) {
      lv_clientMutexRelease();
      fprintf(stderr, "-image: slot %d has no player at %u ms\n", o->player,
              (unsigned)targetMs);
      result = LV_IMAGE_ERR_TICK;
      goto done;
    }
  }
  /* Where the view is. With -centre that square goes in the middle of the
     map; without it the middle of the land does, as the viewer's first view
     of a log puts it (lvHostFirstView), at the zoom asked. */
  {
    float lenX = (float)o->width;
    float lenY = (float)o->height - menuH;
    if (o->haveCentre) {
      lv_screenCentreCellIn(o->centreX, o->centreY, 0.0f, 0.0f, lenX, lenY, zoom);
    } else {
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      if (lv_screenLandBox(&x0, &y0, &x1, &y1)) {
        lv_screenCentrePxIn(lvLandBoxMidPx(x0, x1, TILE_SIZE_X),
                            lvLandBoxMidPx(y0, y1, TILE_SIZE_Y), 0.0f, 0.0f, lenX, lenY,
                            zoom);
      }
    }
    lv_screenFirstViewCancel();
  }
  lv_clientMutexRelease();

  if (o->gameView) {
    result = imageGameView(renderer, o);
    goto done;
  }

  imageDrawFrame(renderer, o->noSprites);

  /* The window first: it is the current target after the frame. */
  if (!imageSave(renderer, o->prefix, "-window.png")) {
    result = LV_IMAGE_ERR_WRITE;
    goto done;
  }
  SDL_SetRenderTarget(renderer, lv_drawGetGameTexture());
  if (!imageSave(renderer, o->prefix, "-target.png")) {
    result = LV_IMAGE_ERR_WRITE;
  }
  SDL_SetRenderTarget(renderer, NULL);

done:
  lv_screenSetObserver(NULL);
  lv_drawSetImageClock(0);
  lv_drawSetImageSheetScale(0);
  if (drawUp) {
    /* Not the window or the renderer: lv_drawSetupWithHandles took them as
       borrowed. */
    lv_drawCleanup();
  }
#ifndef __APPLE__
  if (imgui) {
    lv_imgui_context_shutdown();
  }
#endif
  if (lv != NULL) {
    lv_decoderDestroy(lv);
    g_lv = NULL;
  }
  /* After the log is closed, so putting it back moves no playhead. */
  if (hideLobbySaved) {
    lv_screenSetHideLobby(hideLobby);
  }
  if (mutex) {
    lv_clientMutexDestroy();
  }
  if (renderer != NULL) {
    SDL_DestroyRenderer(renderer);
  }
  if (window != NULL) {
    SDL_DestroyWindow(window);
  }
  if (ttf) {
    TTF_Quit();
  }
  if (video) {
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
  }
  return result;
}

int lvImageWanted(int argc, char **argv) {
  return (argc > 1 && argv[1] != NULL && strcmp(argv[1], "-image") == 0) ? 1 : 0;
}

/* A whole unsigned number, and nothing else, that fits 32 bits. */
static bool imageParseU32(const char *text, uint32_t *out) {
  char              *end = NULL;
  unsigned long long v;

  if (text == NULL || text[0] < '0' || text[0] > '9') {
    return FALSE;
  }
  v = strtoull(text, &end, 10);
  if (end == NULL || *end != '\0' || v > 0xFFFFFFFFull) {
    return FALSE;
  }
  *out = (uint32_t)v;
  return TRUE;
}

/* "on" or "off". */
static bool imageParseOnOff(const char *text, bool *out) {
  if (text != NULL && strcmp(text, "on") == 0) {
    *out = TRUE;
    return TRUE;
  }
  if (text != NULL && strcmp(text, "off") == 0) {
    *out = FALSE;
    return TRUE;
  }
  return FALSE;
}

/* One of the viewer's zoom steps, as a number: "0.5", "1", "2", "16". */
static bool imageParseZoom(const char *text, int *step) {
  char  *end = NULL;
  double v;
  int    count = lv_drawGetZoomStepCount();
  int    i;

  if (text == NULL || text[0] == '\0') {
    return FALSE;
  }
  v = strtod(text, &end);
  if (end == NULL || *end != '\0') {
    return FALSE;
  }
  for (i = 0; i < count; i++) {
    if (fabs(v - (double)lv_drawGetZoomStepValue(i)) < 0.001) {
      *step = i;
      return TRUE;
    }
  }
  return FALSE;
}

/* "X,Y", two map squares from 0 to 255. */
static bool imageParseCentre(const char *text, int *x, int *y) {
  char *end = NULL;
  long  vx, vy;

  if (text == NULL || text[0] < '0' || text[0] > '9') {
    return FALSE;
  }
  vx = strtol(text, &end, 10);
  if (end == NULL || *end != ',') {
    return FALSE;
  }
  text = end + 1;
  if (text[0] < '0' || text[0] > '9') {
    return FALSE;
  }
  vy = strtol(text, &end, 10);
  if (end == NULL || *end != '\0' || vx > 255 || vy > 255) {
    return FALSE;
  }
  *x = (int)vx;
  *y = (int)vy;
  return TRUE;
}

static void imageUsage(void) {
  fprintf(stderr,
          "usage: -image <prefix> <log.wbv> (-ms M | -tick N) [-round R] [-zoom Z]\n"
          "              [-size WxH] [-teamcolours on|off] [-player SLOT]\n"
          "              [-simple on|off] [-centre X,Y] [-nosprites]\n"
          "              [-sheetscale 1|2|3|4]\n"
          "       -image <prefix> <log.wbv> (-ms M | -tick N) [-round R]\n"
          "              -player SLOT -gameview [-zoom 1|2|3|4]\n"
          "              [-teamcolours on|off] [-sheetscale 1|2|3|4]\n"
          "  -sheetscale: the scale the tile sheet is built at (default 4, the\n"
          "              viewer's); the map is drawn at the zoom rounded up, at\n"
          "              most this, so at 1 it is drawn at 16 pixels a square\n"
          "  -gameview:  the game view following SLOT, written to\n"
          "              <prefix>-window.png only; -zoom is its zoom (default 3,\n"
          "              as the grave key starts it); -teamcolours has no effect,\n"
          "              as the game view turns team colours off; -size, -centre,\n"
          "              -simple and -nosprites cannot be used with it\n");
}

int lvImageMain(int argc, char **argv) {
  ImageOptions o;
  uint32_t     value = 0;
  int          i;
  int          result;

  memset(&o, 0, sizeof(o));
  o.zoomStep    = -1;
  o.width       = IMAGE_DEFAULT_W;
  o.height      = IMAGE_DEFAULT_H;
  o.teamColours = TRUE;
  o.player      = -1;
  o.sheetScale  = 4;
  if (argc < 4 || lvImageWanted(argc, argv) == 0 || argv[2][0] == '\0' || argv[3][0] == '\0') {
    imageUsage();
    return LV_IMAGE_ERR_ARGS;
  }
  o.prefix  = argv[2];
  o.logPath = argv[3];
  /* -gameview first, as it changes what -zoom means wherever it comes. */
  for (i = 4; i < argc; i++) {
    if (strcmp(argv[i], "-gameview") == 0) {
      o.gameView = TRUE;
    }
  }
  for (i = 4; i < argc; i++) {
    const char *arg  = argv[i];
    const char *next = (i + 1 < argc) ? argv[i + 1] : NULL;
    bool        ok   = TRUE;

    if (strcmp(arg, "-nosprites") == 0) {
      o.noSprites = TRUE;
      continue;
    }
    if (strcmp(arg, "-gameview") == 0) {
      continue;
    }
    if (strcmp(arg, "-tick") == 0) {
      ok = imageParseU32(next, &value);
      o.haveTick = TRUE;
      o.tick     = value;
    } else if (strcmp(arg, "-ms") == 0) {
      ok = imageParseU32(next, &value);
      o.haveMs = TRUE;
      o.ms     = value;
    } else if (strcmp(arg, "-round") == 0) {
      ok = imageParseU32(next, &value) && value <= 0x7FFFFFFFu;
      o.round = (int)value;
    } else if (strcmp(arg, "-zoom") == 0 && o.gameView) {
      /* The game view's zooms: the 1 to 4 of its number keys. */
      ok = imageParseU32(next, &value) && value >= 1 && value <= 4;
      o.gameZoom = (int)value;
      if (!ok) {
        fprintf(stderr, "-image: with -gameview, -zoom is 1, 2, 3 or 4\n");
      }
    } else if (strcmp(arg, "-zoom") == 0) {
      ok = imageParseZoom(next, &o.zoomStep);
    } else if (strcmp(arg, "-size") == 0) {
      ok = lvWindowSizeParse(next, &o.width, &o.height);
      o.haveSize = TRUE;
    } else if (strcmp(arg, "-teamcolours") == 0) {
      ok = imageParseOnOff(next, &o.teamColours);
    } else if (strcmp(arg, "-player") == 0) {
      ok = imageParseU32(next, &value) && value < MAX_TANKS;
      o.player = (int)value;
    } else if (strcmp(arg, "-simple") == 0) {
      ok = imageParseOnOff(next, &o.simple);
      o.haveSimple = TRUE;
    } else if (strcmp(arg, "-centre") == 0) {
      ok = imageParseCentre(next, &o.centreX, &o.centreY);
      o.haveCentre = TRUE;
    } else if (strcmp(arg, "-sheetscale") == 0) {
      ok = imageParseU32(next, &value) && value >= 1 && value <= 4;
      o.sheetScale = (int)value;
    } else {
      ok = FALSE;
    }
    if (!ok) {
      fprintf(stderr, "-image: \"%s%s%s\" was not understood\n", arg,
              next != NULL ? " " : "", next != NULL ? next : "");
      imageUsage();
      return LV_IMAGE_ERR_ARGS;
    }
    i++;
  }
  if (!o.haveTick && !o.haveMs) {
    fprintf(stderr, "-image: -ms or -tick is needed\n");
    imageUsage();
    return LV_IMAGE_ERR_ARGS;
  }
  if (o.gameView) {
    const char *refused = NULL;
    if (o.player < 0) {
      fprintf(stderr, "-image: -gameview needs -player SLOT, the player the game view follows\n");
      imageUsage();
      return LV_IMAGE_ERR_ARGS;
    }
    if (o.haveSize) {
      refused = "-size";
    } else if (o.haveCentre) {
      refused = "-centre";
    } else if (o.haveSimple) {
      refused = "-simple";
    } else if (o.noSprites) {
      refused = "-nosprites";
    }
    if (refused != NULL) {
      fprintf(stderr, "-image: %s cannot be used with -gameview\n", refused);
      imageUsage();
      return LV_IMAGE_ERR_ARGS;
    }
    if (o.gameZoom == 0) {
      o.gameZoom = IMAGE_GAMEVIEW_ZOOM;
    }
    /* The window is made at the size the game view gives it, so entering
       the view does not resize it. */
    o.width  = IMAGE_GAMEVIEW_W * o.gameZoom;
    o.height = IMAGE_GAMEVIEW_H * o.gameZoom;
  }
  if (o.zoomStep < 0) {
    if (!imageParseZoom("1", &o.zoomStep)) {
      return LV_IMAGE_ERR_ARGS;
    }
  }
  result = imageRun(&o);
  if (result != LV_IMAGE_OK) {
    fprintf(stderr, "-image: failed with code %d\n", result);
  }
  return result;
}
