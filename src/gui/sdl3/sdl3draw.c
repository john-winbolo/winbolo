/*
 * $Id$
 *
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
*Name:          SDL3 Draw Mirror
*Filename:      sdl3draw.c
*Purpose:
*  Phase 1-5 SDL3 mirror renderer. Opens a second window
*  alongside the Win32/DirectDraw window. Phase 2 adds the
*  background bitmap. Phase 3 adds scrolling map tiles.
*  Phase 4 adds sprites (shells/tanks/LGMs), status panel
*  render targets, bar textures and man-status circle.
*  Phase 5 adds text via SDL_ttf: tank labels, messages,
*  kills/deaths counter, pill-view and net-failed overlays.
*  Functions are prefixed sdl3Draw* to avoid symbol
*  collision while both renderers coexist.
*********************************************************/

/* Must be included before any bolo headers that use #pragma pack */
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <limits.h>
#include <string.h>

#include "../../common/wb_log.h"
#include "../../common/debug_switches.h"
#include "native_dialog.h"   /* nativeDialogWatchWindows */

#include "stb_image.h"
#include "sdl3draw.h"
#include "sdl3draw_status.h"
#include "sdl3imgui.h"
#if !defined(__ANDROID__) && !defined(__IPHONEOS__)
#include "dialogs/imgui_news.h"
#endif
#include "cursor.h"
#include "mapview.h"
#ifdef WINBOLO_HEIGHTS
#include "height_shade.h"
#endif
#include "mapview_overlay.h"
#include "item_labels.h"     /* mapViewItemLabelNumber — no number when the lookup finds none */
#include "newswire_slide.h"
#include "overview_hud_layout.h"
#include "overview_view.h"
#if defined(WINBOLO_SCENE3D)
#include "sprite_positions.h"
#include "scene3d/scene3d_view.h"
#include "view3d_detail.h"
#include "scene3d/scene3d_gpu.h" /* SCENE3D_FOCUS_* */
#include "scene3d/scene3d_entities.h" /* SCENE3D_DAMAGE_UNKNOWN */
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_handover.h"
#include "scene3d/scene3d_overhead.h"
#include "scene3d/scene3d_death_hold.h"
#include "scene3d/scene3d_window.h"
#include "view_policy.h" /* overviewWindowNone */
#include "scene3d/scene3d_compass.h"
#include "scene3d_skin_host.h"
#include "scene3d/scene3d_skin_share.h"
#include "scene3d/scene3d_prep.h"
#include "scene3d/scene3d_maker.h"
#include "skin_turntable_3d.h"
#include "scene3d/scene3d_models.h"  /* scene3dTankPictureCompose */
#include "scene3d/scene3d_palette.h" /* SCENE3D_PAL_TANK_FLAG_BACKING */
#include "scene3d/scene3d_marks.h"   /* the classic view's notices, the ring's ground */
#include "overview_marks.h"          /* the respawn ring and the item border */
#include "flags.h"                   /* flagsRasterize */
#endif
#include "gpu_renderer.h"
#include "../clientmutex.h"
#include "../tiles.h"
#include "../ui_mode.h"
#include "../../steam/steam_wrapper.h"
#include "tileloader.h"
#include "skin_source.h"
#include "sdl_bmp.h"
#include "glyphs.h"
#include "ping_overlay.h"
#include "ping_marker.h"    /* pingMarkerDraw — the on-map ping pass */
#include "scenario_marker.h" /* scnMarkerDraw — a scenario's marks, beside it */
#include "scenario_marker_ground.h" /* the same marks over the 3D view */
#include "../ping_kinds.h"  /* pingDisplayAlpha */
#include "global.h"
#include "client_sim.h"
#include "client_command.h" /* VIEW_KIND_* — which item view the label names */
#include "client_net.h"   /* clientSimGetConnectState — map-transfer progress */
#include "build_cursor.h"
#include "../gamefront.h"
#include "tilenum.h"
#include "../positions.h"
#include "screenbullet.h"
#include "screentank.h"
#include "screenlgm.h"
#include "client_render.h"
#include "macos_pinch.h"
#include "safe_insets.h"     /* the black strips beside the touch layout */
#include "window_colours.h"  /* the builder's box fill */
#if defined(__ANDROID__)
#include "../../android/android_device.h"  /* androidDeviceAppPath: font files */
#endif
#include "../lang.h"
#if defined(WINBOLO_VOICE)
#include "../voice.h"        /* own mute state and level for the mic indicator */
#endif
#if defined(__EMSCRIPTEN__)
#include "../../wasm/web3d.h" /* the web's 3D view in the full screen map's place */
#endif

/* From gui/winbolo.h (can't include directly — Win32 headers) */
#ifndef NO_SELECT
#define NO_SELECT -1
#endif
#ifndef ZOOM_FACTOR_CUSTOM
#define ZOOM_FACTOR_CUSTOM 0
#endif
/* MENU_BAR_HEIGHT comes from winbolo.h, through gamefront.h. */

static SDL_Window   *gWindow        = NULL;
static SDL_Renderer *gRenderer      = NULL;
static SDL_Texture  *gBackgroundTex = NULL;
static SDL_Texture  *gTilesTex      = NULL;

/* User option (winbolo.c): gray letterbox/pillarbox bars instead of black. */
extern bool letterboxBarsGray;

/* The status-panel label options the last game frame was drawn with. Every
   game frame is handed them as arguments, but the returning-to-lobby frame
   redraws the same map without going through that call; holding the last pair
   keeps the labels from blinking off for the last moments of a round. */
static bool gLastPillLabels = FALSE;
static bool gLastBaseLabels = FALSE;

/* Fill the whole window before the game render target is composited into
   gGameDestRect.  The exposed border is the letterbox/pillarbox area; make
   it gray instead of black when the option is on.  The fill only shows where
   bars actually exist (the game RT overdraws the rest), so this applies to
   the bars whenever the window aspect differs from the game -- fullscreen or
   a resized/maximised window alike. */
static void sdl3LetterboxFill(void) {
  Uint8 v = letterboxBarsGray ? 107 : 0;
  SDL_SetRenderDrawColor(gRenderer, v, v, v, 255);
  SDL_RenderFillRect(gRenderer, NULL);
}
static SDL_Texture  *gCrosshairTex  = NULL;  /* crosshairs_17x17.png — center pixel (8,8) is aim point */
static bool          gCursorFaint   = false; /* draw the build-mode cursor at 25% alpha (locked target, build mode off) */
static int           gZoomFactor    = 1;

/* Set true while a zoom/skin change reconfigures assets in place. If
   sdl3DrawCleanup is entered while this is set, a renderer/window teardown
   would recreate the Metal layer mid-reconfigure — the exact crash this
   path was rewritten to avoid. */
static bool          s_inZoomSkinReconfigure = false;

void sdl3DrawSetReconfigureGuard(bool active) {
  s_inZoomSkinReconfigure = active;
}

void sdl3DrawSetCursorFaint(bool faint) {
  gCursorFaint = faint;
}
static int           gSheetScale    = 1;  /* atlas scale: sheet is TILE_FILE * gSheetScale */
/* The moving sprites again, each with a texel of its own edge repeated
   around it, and the index from a sheet address into it. Built beside
   gTilesTex and dropped with it; the tank, shell and LGM draws sample this
   instead so a filtered sampler reaching past a sprite's edge finds the
   sprite rather than whatever the sheet packs next door. sprite_atlas.h has
   the reasoning. NULL is a working state: the drawers fall back to the
   sheet, which is what they did before. */
static SDL_Texture  *gSpritesTex   = NULL;
static SpriteAtlas  *gSpriteAtlas  = NULL;
/* Bumped by sdl3DrawReloadTiles, the skin / tile-detail reload, so a caller
   holding its own atlas (bg_game, the lobby map preview) can tell that copy
   is stale. Not bumped by the zoom rebuild: that changes only this
   texture's scale, and the other atlases are built at their own sizes from
   art that has not changed. */
static unsigned int  gTilesGeneration = 0;

/* How the tile sheet is sampled.  Held here rather than read from
   gfx_settings at each build so a sheet built before the settings are
   loaded still picks the choice up, and so the default matches what the
   game did before the setting existed. */
static SDL_ScaleMode gTilesScaleMode = SDL_SCALEMODE_NEAREST;

/* Phase 4 render-target textures.
   Status icon panels (bases/pills/tanks) are drawn directly to the
   framebuffer each frame rather than cached in off-screen textures,
   which avoids render-target-switching issues. */
static SDL_Texture *gManStatusTex   = NULL;  /* MAN_STATUS_WIDTH*zf x MAN_STATUS_HEIGHT*zf */
static SDL_Texture *gTankBarsTex    = NULL;  /* TOTALWIDTH x HEIGHT */
static SDL_Texture *gBaseBarsTex    = NULL;  /* MAX_WIDTH x TOTALHEIGHT */
#if defined(WINBOLO_SCENE3D)
/* The builder indicator over the 3D view (sdl3DrawManCompass), the size of
   the HUD's man-status box in whole pixels. */
static SDL_Texture *gManCompassTex  = NULL;
static int          gManCompassTexW = 0;
static int          gManCompassTexH = 0;
#endif

/* Render target for game content — allows game to scale while menu stays 1x.
   The game is rendered to this texture at logical size, then blitted scaled
   to the window below the menu bar. */
static SDL_Texture *gGameRenderTarget = NULL;
static int          gGameRTWidth      = 0;   /* Render target dimensions */
static int          gGameRTHeight     = 0;

/* Where the scaled game content is blitted in window coordinates.
   Set each frame after calculating aspect-preserving scale. */
static SDL_FRect    gGameDestRect = {0, 0, 0, 0};
static float        gGameScale    = 1.0f;    /* Scale factor from RT to dest */

/* In-window Map Overview mode. The overview is drawn at window size straight
   to the window, so it uses none of the game render target above (which is
   locked to the 515:325 chrome aspect and would letterbox the map). The view
   instance belongs here because the render needs gRenderer, gTilesTex and
   gCrosshairTex; sdl3imgui.cpp reaches it through the accessors below for the
   input handling and status strip, which have to run inside its ImGui frame.
   gOverviewRect is the last blit rect, so both halves agree on where the map
   is on screen. */
static bool          gOverviewInWindow = FALSE;
static OverviewView *gOverviewView     = NULL;
#if defined(WINBOLO_SCENE3D)
/* The 3D view, which takes the full screen map's place in the window while
   gScene3dOn is set. It is made on the first 3D frame and lives until the
   renderer goes. */
static Scene3dView  *gScene3dView       = NULL;
static bool          gScene3dOn         = FALSE;
/* The game's tank_free_steering rule, as the last frame read it: a tank
   then travels along its exact facing, so Hull Follows Travel has nothing
   to turn apart. */
static bool          gScene3dFreeSteering = FALSE;
/* The scene goes in the classic window's play field rather than in the full
   screen frame (sdl3DrawSetScene3dInClassic). */
static bool          gScene3dClassic    = FALSE;
/* The 2D view drawn by the 3D view from high straight above with the 3D
   skin (sdl3DrawSetScene3dFlat). In the classic window the marks the
   classic view draws over its sprites, the build cursor, the names, the
   gunsight and the numbers, are drawn for it on a clear picture the size of
   its play field while the frame's lock is held, to go over the scene, and
   with them the squares the play field shows: their middle in map squares.
   Whether this frame's were drawn. */
static bool          gScene3dFlat       = FALSE;
static SDL_Texture  *gFlatMarksTex      = NULL;
static int           gFlatMarksW        = 0;
static int           gFlatMarksH        = 0;
static bool          gFlatMarksDrawn    = FALSE;
static float         gFlatClassicX      = 0.0f;
static float         gFlatClassicY      = 0.0f;
/* The squares the next 3D frame is framed on (scene3dViewSetFlat), set by
   the frame's second half just before it draws the scene. */
static bool          gFlatFrameOn       = FALSE;
static float         gFlatFrameX        = 0.0f;
static float         gFlatFrameY        = 0.0f;
static float         gFlatFrameTall     = 0.0f;
static bool          gScene3dHaveTiles  = FALSE;
/* Where the view's models come from: the active skin's model files. */
static Scene3dSkinHost gScene3dSkin;
/* Whether making the view has been tried on this device, and whether it
   could be made. */
static bool          gScene3dTried      = FALSE;
static bool          gScene3dWorks      = FALSE;
/* The first making of the view (scene3d_prep.h,
   sdl3DrawScene3dPrepareSlice), under the bar or behind the loading screen:
   its state, the pipelines being made on this thread where no thread of
   their own could be had, the next of the skin's files to read and how many
   there are, whether the view has been told of the skin, and when it
   began. */
static Scene3dPrep       gPrep;
static Scene3dGpuMaking *gPrepMaking   = NULL;
static int               gPrepFile     = 0;
static int               gPrepFiles    = 0;
static bool              gPrepSynced   = FALSE;
static bool              gPrepImagesRead = FALSE;
static Uint64            gPrepBeganNs  = 0;
/* The pipelines made on a thread of their own, as the map preview and the
   Log Viewer make their views: SDL's GPU device takes shaders and pipelines
   made on any thread, and a command buffer used on the thread that acquired
   it. The thread writes how much is made (in thousandths) and, last, its
   result; this thread reads them and asks it to stop. Joined before the
   device goes. */
typedef struct PrepMaker {
  SDL_Thread    *thread;
  SDL_GPUDevice *device;
  int            samples;   /* the samples a pixel they are made for */
  Uint32         slowMs;    /* WINBOLO_DEBUG_3D_PREP_SLOW, read here */
  SDL_AtomicInt  stop;      /* 1: let go of what is made, at the next piece */
  SDL_AtomicInt  made;      /* thousandths made */
  SDL_AtomicInt  result;    /* PREP_MAKER_* */
} PrepMaker;
#define PREP_MAKER_UNDER_WAY 0
#define PREP_MAKER_MADE      1
#define PREP_MAKER_NOT_MADE  2
static PrepMaker         gPrepMaker;
/* The samples a pixel the preparation makes the pipelines and the view for:
   what the 3D quality asked for when it began, or since, while the
   pipelines are still being made. */
static int               gPrepSamples   = 4;
/* The pipelines for another sample count, made on a thread of their own
   while the view made for the last count goes on drawing; the view is made
   again on them once they are there (scene3dRemakeReady). A count they or
   the view could not be made for is not tried again until the quality asks
   for another (gScene3dSamplesFailed). */
static PrepMaker         gRemakeMaker;
static int               gScene3dSamplesFailed = 0;
/* The making's own thread could not be had: the pipelines are made here, a
   piece a frame. */
static bool              gPrepMakerHere = FALSE;
/* The step under way when the last slice ran and when it began, for
   WINBOLO_DEBUG_3D_PREP_SLOW, which is read once (gPrepSlowRead). */
static int               gPrepStepSeen   = 0;
static Uint64            gPrepStepSinceMs = 0;
static Uint32            gPrepSlowMs    = 0;
#if defined(WINBOLO_DEBUG_SWITCHES)
static bool              gPrepSlowRead  = FALSE;
#endif
/* For the debug lines on what the preparation cost the window: the frames
   drawn while it was under way and the longest of them, when the last
   frame's slice ran, and the press, kept until the first 3D frame after
   it. */
static int               gPrepFrames    = 0;
static Uint64            gPrepLongestNs = 0;
static Uint64            gPrepFrameNs   = 0;
static Uint64            gPrepPressNs   = 0;
static Uint64            gPrepReadyNs   = 0;
/* When the loading screen was last drawn: the presses are dropped only while
   that is recent, so a screen of the game that does not draw it is not left
   deaf. */
/* In milliseconds and atomic, because the event filter that reads it runs
   on whichever thread adds an event. */
static SDL_AtomicU32     gPrepSeenMs;
#define SCENE3D_PREP_DEAF_MS 500u
/* It ended this run because the view cannot be drawn here, not yet taken
   (sdl3DrawScene3dPrepareTakeFailed). */
static bool              gPrepFailed   = FALSE;
/* Whether the window's screens draw the loading screen and so may have the
   view made over frames; false, the first ask makes it at once. */
static bool              gPrepInFrames = FALSE;
/* The event filter there was before the screen put its own on, called for
   what the screen lets through. */
static bool              gPrepFiltering = FALSE;
static SDL_EventFilter   gPrepOldFilter = NULL;
static void             *gPrepOldFilterData = NULL;
/* The main menu's logo, for the screen: made on the window's renderer the
   first time it is drawn, and let go of with that renderer. */
static SDL_Texture      *gPrepLogo      = NULL;
static bool              gPrepLogoTried = FALSE;
/* The picture behind the screen: one of data/splash, picked at random the
   first time the screen is drawn in a run, and let go of with the renderer. */
static SDL_Texture      *gPrepSplash      = NULL;
static bool              gPrepSplashTried = FALSE;
/* A picture of the scene asked for and not yet saved, and how the last one
   went: 1 saved, -1 failed, 0 nothing to tell. */
static char          gScene3dPicturePath[FILENAME_MAX] = "";
static int           gScene3dPictureResult = 0;
/* Photo mode's say over the frame (sdl3DrawSetScene3dPhoto). */
static Sdl3DrawScene3dPhoto gScene3dPhoto = { FALSE, FALSE, 0.0f, 1.0f, TRUE };
/* Photo mode's picture: the path asked for, the read back from the GPU on
   its way, and the writing thread's answer (0 none yet, 1 saved, -1 failed)
   with whether a write is still going. */
static char          gScene3dShotPath[FILENAME_MAX] = "";
static bool          gScene3dShotWanted = FALSE;
static struct Scene3dViewShot *gScene3dShot = NULL;
static SDL_AtomicInt gScene3dShotResult;
static SDL_AtomicInt gScene3dShotWriting;
/* The thread writing the last picture, kept so that it can be waited for:
   before the next one starts and when the program ends, so that a picture
   is not left half written. */
static SDL_Thread   *gScene3dShotThread = NULL;
static unsigned int  gScene3dTilesGen   = 0;
static Uint64        gScene3dLastNs     = 0;
/* Whether the game is paused, as the client last said
   (sdl3DrawSetScene3dPaused): the 3D view's world stands still. */
static bool          gScene3dPaused     = FALSE;
static int           gScene3dHoverX     = -1;
/* The change to the full screen map (sdl3DrawSetScene3dHandover). */
static Scene3dHandover gScene3dHandover = { 0.0f, 0 };
/* The straight down key's camera (sdl3DrawSetScene3dOverhead): off, as
   scene3dOverheadInit leaves it, until the client says otherwise. */
static Scene3dOverhead gScene3dOverhead = {
    false, SCENE3D_OVERHEAD_SLIDE, 1.0f, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    false, 0.0f, 1.0f };
static int           gScene3dHoverY     = -1;
/* Whether that square is drawn faint (sdl3DrawSetScene3dHoverFaint). */
static bool          gScene3dHoverFaint = FALSE;
/* Whether a 3D scene has been drawn from the snapshot since the corner map
   last took it (sdl3DrawScene3dTakeSnapshot). */
static bool          gScene3dSnapDrawn  = FALSE;
/* The build strip over the 3D scene: whether this frame's is the 3D view's
   own, drawn by the ImGui overlay from a picture of each build item, in place
   of the classic frame's slice; the pictures, which the view owns; and the
   strip's opacity, its transparency setting less the fade under the pointer. */
static bool          gScene3dBuildStrip = FALSE;
static SDL_Texture  *gScene3dBuildPic[SDL3DRAW_BUILD_ITEMS];
static float         gScene3dBuildAlpha = 1.0f;
#endif
static SDL_FRect     gOverviewRect     = { 0.0f, 0.0f, 0.0f, 0.0f };

/* The in-window frame is drawn in two halves. The first runs inside the
   client-mutex hold with the rest of the frame: it fills the snapshot, lays
   the HUD out and renders the HUD's source frame, then returns. The second,
   sdl3DrawFlushOverviewInWindow, runs once the lock is released and draws the
   map and everything over it. Both are on the main thread; these carry what
   the first half settled to the second, and gOverviewPrepPending says there
   is a frame waiting to be drawn. */
static OverviewSnapshot  *gOverviewSnapshot     = NULL;
static bool               gOverviewPrepPending  = FALSE;
static int                gOverviewPrepW        = 0;
static int                gOverviewPrepH        = 0;
static float              gOverviewPrepMenuBar  = 0.0f;
/* The map rect's left edge. 0 everywhere but the iOS tablet layout, where the
   map takes the place of the 15x15 game view and is drawn inside it. */
static float              gOverviewPrepX        = 0.0f;
static bool               gOverviewPrepInTablet = FALSE;
/* The frame is the 3D scene in the classic window's play field, drawn over
   the classic frame just blitted, which is not to be cleared. */
static bool               gOverviewPrepInClassic = FALSE;
/* The frame is the 2D view drawn by the 3D view (sdl3DrawSetScene3dFlat),
   in the classic window's play field or in the full screen map's place. */
static bool               gOverviewPrepFlat = FALSE;
static OverviewHudLayout  gOverviewPrepHud;
static bool               gOverviewPrepDrawHud  = FALSE;
/* The item view's caption, read from the sim by the first half so the second
   has nothing left to ask it. */
static char               gOverviewPrepLabel[128];
static bool               gOverviewPrepHaveLabel = FALSE;
#if defined(WINBOLO_SCENE3D)
/* Whether the 3D picture carries the classic view's start delay countdown this
   frame, and the start delay it counts, read in the first half. */
static Scene3dNotice      gOverviewPrepNotice = SCENE3D_NOTICE_NONE;
static int32_t            gOverviewPrepStartDelay = 0;
#endif
/* Whether the microphone indicator belongs on this frame and what it should
   say, read from the voice module by the first half for the same reason. */
static bool               gOverviewPrepVoiceWanted       = FALSE;
static bool               gOverviewPrepVoiceMuted        = FALSE;
static bool               gOverviewPrepVoiceTransmitting = FALSE;
static float              gOverviewPrepVoiceLevel        = 0.0f;
static bool               gOverviewPrepVoiceEveryone     = FALSE;
/* The touch layout's status grids over its full screen map: the first half
   draws them into gTabletGridsTex, stacked, and the second copies each one
   (gOverviewPrepGridSrc) to its place in the left gutter
   (gOverviewPrepGridDst) at the status panel's transparency. */
static SDL_Texture       *gTabletGridsTex  = NULL;
static int                gTabletGridsTexW = 0;
static int                gTabletGridsTexH = 0;
static bool               gOverviewPrepGrids = FALSE;
static SDL_FRect          gOverviewPrepGridSrc[3];
static SDL_FRect          gOverviewPrepGridDst[3];

#if defined(WINBOLO_VOICE)
/* The microphone indicator's two icons, textured on this window's renderer at
   the size they are drawn at, with that size kept beside each so a change of
   window size or HUD scale rebuilds them instead of resampling. Destroyed with
   the renderer's other textures. */
static SDL_Texture *gMicIconTex      = NULL;
static SDL_Texture *gMicMutedIconTex = NULL;
static int          gMicIconTexPx      = 0;
static int          gMicMutedIconTexPx = 0;

/* Where the classic view puts the indicator, in source pixels of the
   background art: the draw in sdl3DrawMainScreen says why there. The click
   test in sdl3DrawHandleEvent reads the same numbers, so the square that
   takes the click is the square that was drawn. */
#define MIC_CLASSIC_SRC_X    498
#define MIC_CLASSIC_SRC_SIZE 16
#define MIC_CLASSIC_SRC_Y    (MAN_STATUS_Y + (MAN_STATUS_HEIGHT - MIC_CLASSIC_SRC_SIZE) / 2)
/* The click is taken this many source pixels past the icon on every side. One
   pixel is the rest of the grey band the icon sits in, so the whole width of
   the band answers and a 16 pixel icon is not a 16 pixel target. */
#define MIC_CLASSIC_CLICK_PAD 1

/* Whether the classic view shows the indicator: voice on, a connection that
   carries voice, and not the touch layout, which draws no indicator there.
   The draw and the click both ask here, so a click is only taken where an
   indicator was drawn. */
static bool micClassicShown(void) {
  return !uiModeIsTablet() && voiceIsEnabled() && voiceConnectionCarriesVoice();
}

/* Texture one of them at px pixels square, reusing the cached one while the
   size holds. The icon is rasterized to order rather than scaled from a fixed
   size: the muted glyph's slash cuts gaps about a pixel wide at these sizes,
   and a bilinear downscale averages them away into a smudge. No alpha mod
   here: the callers set the colour and the opacity per draw. */
static SDL_Texture *micIndicatorTex(bool muted, int px) {
  SDL_Texture **slot   = muted ? &gMicMutedIconTex : &gMicIconTex;
  int          *slotPx = muted ? &gMicMutedIconTexPx : &gMicIconTexPx;
  if (*slot && *slotPx == px) return *slot;
  if (!gRenderer) return NULL;

  SDL_Surface *surf = sdl3ImguiCreateMicIconSurface(
      muted ? MIC_GLYPH_MIC_MUTED : MIC_GLYPH_MIC, px);
  if (!surf) return NULL;
  if (*slot) {
    SDL_DestroyTexture(*slot);
    *slot   = NULL;
    *slotPx = 0;
  }
  *slot = SDL_CreateTextureFromSurface(gRenderer, surf);
  /* Ours to free — sdl3ImguiCreateMicIconSurface hands the surface over
     rather than keeping it. */
  SDL_DestroySurface(surf);
  if (!*slot) return NULL;
  SDL_SetTextureBlendMode(*slot, SDL_BLENDMODE_BLEND);
  *slotPx = px;
  return *slot;
}

/* Everything one draw of the indicator says, in one place so neither call site
   grows a row of loose booleans. level is the microphone's own, 0..1; it is
   ignored while muted. */
typedef struct {
  bool  muted;
  bool  transmitting;
  bool  everyone; /* a scenario sent voice to every player, not allies alone */
  float level;   /* 0..1, the live capture level */
} MicIndicatorState;

/* The indicator itself, in the players panel's vocabulary: muted is the barred
   microphone in the panel's red, live is the plain one held back so the player
   learns where it is before they need it. opacity carries whatever the
   panel around it is drawn at, so the icon fades with it. Drawn at (x, y) at
   the texture's own size rather than the size asked for, which are the same
   number unless the rasterizer clamped it — either way nothing is resampled.

   Live, the same glyph is drawn again over itself filling from the bottom with
   the capture level. Source rows and destination rows are cut together off a
   texture that is already at the drawn size, so the fill takes the
   microphone's own shape rather than sitting over it as a rectangle.

   Muted fills nothing. The red barred microphone is the whole message there,
   and a level climbing up it says the opposite at the same time.

   While a scenario has voice going to every player, the live glyph is amber in
   place of white: the one icon a player watches while talking says that the
   other side hears them too. The fill keeps its white and green, so green
   still means one thing, that the frame is going out. The line in the
   newswire says it once; this keeps saying it for as long as it holds. */
static void micIndicatorDraw(float x, float y, int px,
                             const MicIndicatorState *st, Uint8 opacity) {
  SDL_Texture *tex = micIndicatorTex(st->muted, px);
  if (!tex) return;
  float texW = (float)px, texH = (float)px;
  SDL_GetTextureSize(tex, &texW, &texH);
  SDL_FRect dst = { x, y, texW, texH };
  if (st->muted) {
    SDL_SetTextureColorMod(tex, 255, 89, 89);
    SDL_SetTextureAlphaMod(tex, opacity);
  } else if (st->everyone) {
    SDL_SetTextureColorMod(tex, 255, 184, 51);
    SDL_SetTextureAlphaMod(tex, (Uint8)(((int)opacity * 102) / 255));
  } else {
    SDL_SetTextureColorMod(tex, 255, 255, 255);
    SDL_SetTextureAlphaMod(tex, (Uint8)(((int)opacity * 102) / 255));
  }
  SDL_RenderTexture(gRenderer, tex, NULL, &dst);

  if (!st->muted) {
    /* The players panel's talking green while the frame is actually going out,
       white while it is only being measured — so how loud you are and whether
       anyone can hear it both come off the one icon. */
    Uint8 fillR = 255, fillG = 255, fillB = 255;
    if (st->transmitting) {
      fillR = 77;
      fillG = 255;
      fillB = 102;
    }

    float level = st->level;
    if (level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;

    SDL_SetTextureColorMod(tex, fillR, fillG, fillB);
    /* Full opacity relative to the panel, not absolute. The base glyph above is
       held back to opacity * 102 / 255, so the fill still reads as the brighter
       part at every setting, while a status panel the player has made
       translucent fades the level with it instead of leaving it solid over a
       faded microphone. */
    SDL_SetTextureAlphaMod(tex, opacity);

    float fillH = roundf(texH * level);
    if (fillH >= 1.0f) {
      SDL_FRect src = { 0.0f, texH - fillH, texW, fillH };
      SDL_FRect box = { x, y + texH - fillH, texW, fillH };
      SDL_RenderTexture(gRenderer, tex, &src, &box);
    }
  }

  SDL_SetTextureColorMod(tex, 255, 255, 255);
  SDL_SetTextureAlphaMod(tex, 255);
}
#endif

/* The HUD geometry the last frame blitted, kept so the ImGui side hit-tests
   the panels on exactly the rectangles that were drawn. Only meaningful while
   the flag is set: a frame that drew no HUD clears it. */
static OverviewHudLayout gOverviewHud;
static bool              gOverviewHudValid = FALSE;

/* The newswire's slide off and on the bottom edge (newswire_slide.h), one
   for the process: the full screen map's newswire and the touch layout's both
   read it through sdl3DrawNewswireSlideStep. The classic frame's newswire
   never hides. */
static NewswireSlide gNewswireSlide = NEWSWIRE_SLIDE_INIT;

/* How see-through each of the three HUD panels is drawn, as a percentage the
   player sets in Settings > Display & Sound > Full Screen. 0 is solid and the
   cap stops short of invisible. Every piece of a panel takes the same share —
   its backing, the frame round it, its artwork, and for the status column the
   divider ridge and the LGM indicator drawn into it — so a panel fades as one
   thing.

   The newswire starts at 30 because it rides up over the middle of the map
   rather than sitting in a corner out of the way. The other two start solid,
   which is how they were drawn before there was a setting.

   Auto-hide belongs to the newswire alone: on, it drops off the bottom edge
   once no new message has arrived for the hold time; off, it stays up for the
   whole game. */
#define OVERVIEW_NEWS_TRANSPARENCY_DEFAULT 30

/* The alpha a panel's backing is filled at when the panel is solid, and the
   value each panel's own share of it is taken from. */
#define OVERVIEW_HUD_BACK_ALPHA 160

static int  gOverviewNewsTransparency   = OVERVIEW_NEWS_TRANSPARENCY_DEFAULT;
static bool gOverviewNewsAutoHide       = TRUE;
static int  gOverviewBuildTransparency  = 0;
static int  gOverviewStatusTransparency = 0;

/* A panel the pointer is resting on goes solid, whatever it is set to, and
   settles back to the setting once the pointer leaves — so a panel can be left
   see-through enough to play through and still be read by pointing at it.

   Which panels are under the pointer is worked out by the input half in
   sdl3imgui.cpp, which is already hit-testing these same three rects to keep
   clicks on the panels off the map. It runs after the draw, so the fade is
   working from where the pointer was last frame; at these durations that is
   not something a player can see. Out is the slower of the two, so clipping a
   corner on the way past does not flash the panel.

   A panel can also ask to be held up for a while with nothing resting on it,
   which is what a new build selection does to the build strip: the player has
   just changed something there and wants to see what it now reads, however
   see-through the strip is set. The hold runs from the change, so the strip
   comes up, sits solid for the rest of the second and then goes back the way
   a pointer leaving takes it.

   Each fade is how far its panel has travelled from the setting to solid: 0
   at the setting, 1 fully solid. A panel set solid has nowhere to go and none
   of this shows. */
#define OVERVIEW_HUD_FADE_IN_MS  150
#define OVERVIEW_HUD_FADE_OUT_MS 400
#define OVERVIEW_HUD_HOLD_MS     1000

typedef enum {
  OVERVIEW_HUD_PANEL_STATUS = 0,
  OVERVIEW_HUD_PANEL_BUILD,
  OVERVIEW_HUD_PANEL_NEWSWIRE,
  OVERVIEW_HUD_PANEL_COUNT
} OverviewHudPanel;

static bool   gOverviewHudHovered[OVERVIEW_HUD_PANEL_COUNT];
static Uint64 gOverviewHudHoldUntil[OVERVIEW_HUD_PANEL_COUNT];
static float  gOverviewHudFade[OVERVIEW_HUD_PANEL_COUNT];
static Uint64 gOverviewHudFadeTick = 0;

/* How far the map is taken down behind the returning-to-lobby caption. Dark
   enough that the caption reads and the round is plainly over, light enough
   that the map is still the thing on screen. */
#define OVERVIEW_LOBBY_DIM_ALPHA 150

/* The item view caption along the bottom of the full screen map: how far its
   bottom sits above the newswire strip, and the padding round the text on its
   backing. */
#define OVERVIEW_ITEM_LABEL_GAP 4.0f
#define OVERVIEW_ITEM_LABEL_PAD 3.0f

/* A whole classic frame at gZoomFactor, drawn offscreen so the HUD column can
   be cut out of it as source rects. gGameRenderTarget cannot be borrowed for
   this: sdl3DrawReconfigureZoom never creates it on the Steam Deck or in
   tablet mode. Rebuilt when the zoom changes, since the frame is drawn at it. */
static SDL_Texture  *gHudSrcTex  = NULL;
static int           gHudSrcZoom = 0;

static buildSelect  gCurrentBuildSelect = BsTrees;

/* Frame rate counting (mirrors g_dwFrame* in win32/draw.c) */
static DWORD g_dwFrameTime  = 0;
static DWORD g_dwFrameCount = 0;
static DWORD g_dwFrameTotal = 0;

/* Phase 5 — SDL_ttf fonts.
   gFontMsg  : newswire / overlay text (slightly smaller — fits more chars)
   gFontKD   : kills/deaths counters   (slightly larger  — easier to read) */
static TTF_Font    *gFontMsg  = NULL;
static TTF_Font    *gFontKD   = NULL;
static TTF_Font    *gFontTiny  = NULL;  /* tiny font for pill/base status panel labels */
/* SarasaMonoK chained via TTF_AddFallbackFont so hangul renders when
 * the primary is J/SC/TC. Owned here; closed alongside the primaries. */
static TTF_Font    *gFallbackFontMsg   = NULL;
static TTF_Font    *gFallbackFontKD    = NULL;
static TTF_Font    *gFallbackFontTiny  = NULL;

/* Last scroll offsets used when rendering tank labels (set each frame).
   Tank-label cache (gLabelTex/gLabelStr) moved to sdl3draw_status.c. */
static int          gCurrentEdgeX = 0;
static int          gCurrentEdgeY = 0;

/* The words the classic view's start delay countdown is written in, which the
   3D view's copy of it uses as well. */
#define SDL3DRAW_START_DELAY_TEXT "Game Starts in %ld"

/* The player's own tank's armour and the full armour, set by
   sdl3DrawSetOwnArmour, as one number so the two are read together from
   another thread: armour * 256 + full, plus 1. 0 until the game has said. */
static SDL_AtomicInt gOwnArmour;

/* Death static effect state — pixel-based Bolo-style PRNG noise */
static int          gStaticLast   = 0;
static uint32_t     gStaticSeed   = 1;
static SDL_Texture *gStaticTex    = NULL;
static int          gStaticTexW   = 0;
static int          gStaticTexH   = 0;

static uint32_t getRandomStaticNoiseSeed(void) {
  gStaticSeed ^= gStaticSeed << 13;
  gStaticSeed ^= gStaticSeed >> 17;
  gStaticSeed ^= gStaticSeed << 5;
  return gStaticSeed;
}

/* Guard: only blit gManStatusTex after the man-status texture has been
   rebuilt from cache on the render thread. Prevents a one-frame artifact
   where the LGM arrow points top-left before the first real angle is
   computed. gManStatusValid tracks whether there is a live man-status to
   show (set by the cache-only setter, cleared by the clear setter);
   gManStatusReady tracks whether the texture has actually been drawn this
   session (set by the render-thread rebuild). */
static bool         gManStatusReady = false;
static bool         gManStatusValid = false;
static bool         gManStatusDead  = false;
static TURNTYPE     gManStatusAngle = 0;

/* Renderer thread ownership. SDL's renderer (and the Metal command queue
   behind it) is not safe to touch from two threads at once. All GPU work
   must run on the thread that created the renderer (the main/render thread).
   We record that thread here at creation time and assert on it in the
   drawing choke points; sim-tick callbacks that used to draw directly now
   only update caches, and the per-frame render pass repaints from them. */
static SDL_ThreadID gRenderThread = 0;
/* The GPU device behind gRenderer when it is SDL's GPU 2D renderer, else
   NULL. The renderer owns it and destroys it. */
static SDL_GPUDevice *gGpuDevice = NULL;
/* The GPU renderer was asked for at this start and could not be made. */
static bool gGpuFellBack = FALSE;

bool sdl3DrawOnRenderThread(void) {
  /* Before the renderer exists (startup) there is no wrong thread yet. */
  return gRenderThread == 0 || SDL_GetCurrentThreadID() == gRenderThread;
}

/* Tablet viewport bounds — set each frame by sdl3DrawMainScreen(),
   read by sdl3DrawGetTabletViewport(). */
static int          gTabletVpX = 0, gTabletVpY = 0;
static int          gTabletVpW = 0, gTabletVpH = 0;
static int          gTabletVpZoom = 0;

/* True when the in-window map is drawn inside the tablet layout's game view
   rather than over the whole window. iOS is the one platform where the tablet
   layout turns the map on: the desktop and the web only turn it on outside
   the tablet layout, and Android never does, so this is false for all three
   and their frames are drawn exactly as before. On iOS the tablet controls,
   status grids and newswire stay where they are and the map replaces only the
   15x15 view, so the map's own HUD is not drawn there. */
static bool overviewInTabletView(void) {
#if defined(__IPHONEOS__) || defined(__ANDROID__)
  return uiModeIsTablet();
#else
  return false;
#endif
}

bool sdl3DrawIsTabletMapFullScreen(void) {
  return gOverviewInWindow && overviewInTabletView() && gameFrontFullScreen;
}

/* The 3D scene drawn in the classic window's play field: asked for, the scene
   on, the full screen frame down, and the desktop layout. */
static bool scene3dInClassic(void) {
#if defined(WINBOLO_SCENE3D)
  return gScene3dClassic && gScene3dOn && !gOverviewInWindow &&
         !uiModeIsTablet();
#else
  return false;
#endif
}

/* The 2D view drawn by the 3D view: asked for, the 3D view itself not on,
   and the desktop layout. In the classic window's play field, or in the full
   screen map's place while that frame is up. */
static bool scene3dFlat(void) {
#if defined(WINBOLO_SCENE3D)
  return gScene3dFlat && !gScene3dOn && !uiModeIsTablet();
#else
  return false;
#endif
}

static bool scene3dFlatClassic(void) {
  return scene3dFlat() && !gOverviewInWindow;
}

/* Whether the point, in window coordinates, is on the 3D scene in the classic
   window's play field. */
static bool scene3dClassicCovers(float winX, float winY) {
  if (!scene3dInClassic() || gOverviewRect.w <= 0.0f) return false;
  return winX >= gOverviewRect.x && winX < gOverviewRect.x + gOverviewRect.w &&
         winY >= gOverviewRect.y && winY < gOverviewRect.y + gOverviewRect.h;
}

/* Lay out the tablet layout's game view: the largest whole zoom at which the
   15x15 view fits the screen both ways, centred. Stored for
   sdl3DrawGetTabletViewport. The classic frame calls this to draw the view;
   the touch layout's full screen calls it with no view to draw, because the
   controls and the touch input are still placed from the square. */
static void tabletViewportUpdate(void) {
  int ww, wh;
  /* Use logical presentation size if set, otherwise render output size */
  {
    SDL_RendererLogicalPresentation logMode;
    SDL_GetRenderLogicalPresentation(gRenderer, &ww, &wh, &logMode);
    if (ww <= 0 || wh <= 0) {
      SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
    }
  }
  /* Integer zoom that fits 15 tiles in both dimensions */
  int zoomX = ww / (MAIN_SCREEN_SIZE_X * TILE_SIZE_X);
  int zoomY = wh / (MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y);
  int zoom = (zoomX < zoomY) ? zoomX : zoomY;
  if (zoom < 1) zoom = 1;
  /* Centre the game area */
  int gamePixW = MAIN_SCREEN_SIZE_X * TILE_SIZE_X * zoom;
  int gamePixH = MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y * zoom;
  gTabletVpX = (ww - gamePixW) / 2;
  gTabletVpY = (wh - gamePixH) / 2;
  gTabletVpW = gamePixW;
  gTabletVpH = gamePixH;
  gTabletVpZoom = zoom;
}

/* The background art's panel bevels are 4 or 5 of its pixels wide. The touch
   layout draws its frames 3 wide at the view's zoom: the widest that leaves
   the status column a strip of gray either side on a phone. */
#define TABLET_BEVEL_SRC 3

/* The kills and deaths icons in the background art, and the row the touch
   layout's panel draws them in: both 9x9, the numbers' 13 px font is 15 rows
   high and starts 2 rows above its icon, as on the classic screen. The panel
   is as wide as a status grid (90), so the columns below are out of 90. */
#define TABLET_KD_ICON_SRC_X     447
#define TABLET_KD_KILLS_SRC_Y     87
#define TABLET_KD_DEATHS_SRC_Y   102
#define TABLET_KD_ICON_SIZE        9
#define TABLET_KD_ROW_H           15
#define TABLET_KD_ICON_DROP        2
#define TABLET_KD_KILLS_ICON_X    10
#define TABLET_KD_KILLS_NUM_X     25
#define TABLET_KD_DEATHS_ICON_X   51
#define TABLET_KD_DEATHS_NUM_X    66

/* Where the touch layout's left column goes: the top left of the tanks grid,
   with the pills and bases grids below it a grid and a bevel apart, and the
   kills and deaths panel under those, down to a bevel above the screen's
   bottom edge. The column is centred between the left safe inset and the
   frame round the game view, so the gray either side of it is one even
   border; it never starts less than a bevel in from the safe inset. kd's width
   is zero when the screen has no room below the bases grid for the numbers'
   row. Every draw site and the frames in sdl3imgui_tablet.cpp read this, so
   they cannot disagree. False with no view laid out. */
static void sdl3GetSafeAreaInsets(float *outLeft, float *outTop,
                                  float *outRight, float *outBottom);

/* How wide the touch layout's frames are, in the layout's units: the bevel
   round the game view, round the status column and round the right gutter's
   panel, and the bar between two panels of a column. A whole number, since
   the status grids' texture is laid out with it. Never wider than the
   controls' padding in the right gutter (3% of the gutter, at least 4,
   tabletLayoutConfigure), which is all the room the panel's bevel has
   between the view and the first control. Zero with no view laid out. */
int sdl3DrawGetTabletBevel(void) {
  if (!gRenderer || gTabletVpZoom <= 0) return 0;
  int scrW = 0, scrH = 0;
  SDL_RendererLogicalPresentation logMode;
  SDL_GetRenderLogicalPresentation(gRenderer, &scrW, &scrH, &logMode);
  if (scrW <= 0 || scrH <= 0) {
    SDL_GetCurrentRenderOutputSize(gRenderer, &scrW, &scrH);
  }
  float safeR = 0;
  sdl3GetSafeAreaInsets(NULL, NULL, &safeR, NULL);
  float gutterW = (float)scrW - safeR - (float)(gTabletVpX + gTabletVpW);
  float pad = gutterW * 0.03f;
  if (pad < 4.0f) pad = 4.0f;
  int bevel = TABLET_BEVEL_SRC * gTabletVpZoom;
  if (bevel > (int)pad) bevel = (int)pad;
  return bevel;
}

bool sdl3DrawGetTabletStatusColumn(float *outX, float *outY, SDL_FRect *outKd) {
  if (outX) *outX = 0.0f;
  if (outY) *outY = 0.0f;
  if (outKd) SDL_zerop(outKd);
  if (!gRenderer || gTabletVpZoom <= 0) return false;

  int scrW = 0, scrH = 0;
  SDL_RendererLogicalPresentation logMode;
  SDL_GetRenderLogicalPresentation(gRenderer, &scrW, &scrH, &logMode);
  if (scrW <= 0 || scrH <= 0) {
    SDL_GetCurrentRenderOutputSize(gRenderer, &scrW, &scrH);
  }
  float safeL = 0, safeT = 0;
  sdl3GetSafeAreaInsets(&safeL, &safeT, NULL, NULL);

  /* The view's frame is one bevel wide, outside the view
     (sdl3DrawMainScreen). */
  float bevel = (float)sdl3DrawGetTabletBevel();
  float frameLeft = (float)gTabletVpX - bevel;

  float gridW = (float)(gTabletVpZoom * STATUS_TANKS_WIDTH);
  float gridH = (float)(gTabletVpZoom * STATUS_TANKS_HEIGHT);
  float x = SDL_floorf(safeL + (frameLeft - safeL - gridW) * 0.5f);
  if (x < safeL + bevel) x = safeL + bevel;
  float y = safeT + bevel;

  if (outX) *outX = x;
  if (outY) *outY = y;
  if (outKd) {
    float top = y + 3.0f * (gridH + bevel);
    float h   = (float)scrH - bevel - top;
    if (h >= (float)(gTabletVpZoom * (TABLET_KD_ROW_H + 4))) {
      outKd->x = x;
      outKd->y = top;
      outKd->w = gridW;
      outKd->h = h;
    }
  }
  return true;
}

/* Drag scroll pixel offset — applied on top of engine edgeX/edgeY
   for smooth sub-tile scrolling from touch dragging. */
static int          gDragOffsetX = 0;
static int          gDragOffsetY = 0;

/* DEBUG: per-frame render log for autoscroll diagnostics. Captures
 * exactly what edgeX/edgeY ends up at on the frame the renderer draws,
 * so we can tell whether smooth engine state translates to smooth
 * rendering or if something downstream re-introduces oscillation.
 * Logs only when values CHANGE from last frame to keep the file small. */
/* Debug file logging. Off for shipping builds — flip to 1 to re-enable
 * the render.log / cursor_square.log traces. When 0 no file is opened
 * or written. */
#define WB_DEBUG_FILE_LOG 0

static FILE *gRenderLog = NULL;
static bool  gRenderLogTried = false;
static int   gRenderLogPrevEngineX = -1, gRenderLogPrevEngineY = -1;
static int   gRenderLogPrevSubX = -1, gRenderLogPrevSubY = -1;
static int   gRenderLogPrevEdgeX = INT_MIN, gRenderLogPrevEdgeY = INT_MIN;
static int   gRenderLogFrameCounter = 0;
static int   gRenderLogEntryCount = 0;

/* Sub-pixel autoscroll smoothing — engine-driven.
 *
 * scroll.c carries sub-tile precision in ScrollState (subPosX/Y in
 * 1/256-tile units) and decomposes a continuous fractional view target
 * into a BYTE *xValue plus that fractional remainder. Per frame the
 * renderer just reads the remainder and folds it into edgeX/Y as a
 * sub-pixel drag offset; nothing here interpolates. The previous
 * prev-vs-last tile snapshot model has been removed.
 *
 * Side effect: tile shifts NOT driven by autoscroll (e.g. the fireball
 * pan during the tank-explosion death sequence) snap by a whole tile
 * each step. Death anim only, brief — accepted tradeoff. */

/* Configurable status panel origins (zoomed pixel coords).
   -1 means "use desktop default" (zf * STATUS_*_LEFT/TOP).
   Set by sdl3DrawSetStatusPanelOrigins() for tablet mode. */
static float        gStatusTanksOrgX = -1, gStatusTanksOrgY = -1;
static float        gStatusPillsOrgX = -1, gStatusPillsOrgY = -1;
static float        gStatusBasesOrgX = -1, gStatusBasesOrgY = -1;

/* Cached text caches (gMsgTop/Bottom, gCachedKills/Deaths) and their
   render-target texture caches (gTexMsg*, gTexKills, gTexDeaths) moved
   to sdl3draw_status.c. */

/* Query safe area insets in renderer coordinates.
   Returns left/top/right/bottom insets (pixels). On Android the insets are
   the shared reading in safe_insets.h (the cutout and the navigation bar,
   the one-side rule), the same figures the lobby and the touch controls
   use; elsewhere SDL's window safe area as it is. */
static void sdl3GetSafeAreaInsets(float *outLeft, float *outTop,
                                   float *outRight, float *outBottom) {
  float l = 0, t = 0, r = 0, b = 0;
  if (gWindow) {
    float winL = 0, winT = 0, winR = 0, winB = 0;   /* window points */
    bool haveInsets = false;
    int winW = 0, winH = 0;
    SDL_GetWindowSize(gWindow, &winW, &winH);
#if defined(__ANDROID__)
    {
      const SafeInsets safe = safeInsetsGet(gWindow);
      winL = safe.left;
      winT = safe.top;
      winR = safe.right;
      winB = safe.bottom;
      haveInsets = true;
    }
#else
    {
      SDL_Rect safeRect;
      if (SDL_GetWindowSafeArea(gWindow, &safeRect)) {
        winL = (float)safeRect.x;
        winT = (float)safeRect.y;
        winR = (float)(winW - safeRect.x - safeRect.w);
        winB = (float)(winH - safeRect.y - safeRect.h);
        haveInsets = true;
      }
    }
#endif
    if (haveInsets && winW > 0 && winH > 0) {
      int renW = 0, renH = 0;
      SDL_RendererLogicalPresentation logMode;
      SDL_GetRenderLogicalPresentation(gRenderer, &renW, &renH, &logMode);
      if (renW <= 0 || renH <= 0) {
        SDL_GetCurrentRenderOutputSize(gRenderer, &renW, &renH);
      }
      if (renW > 0 && renH > 0) {
        l = winL * (float)renW / (float)winW;
        t = winT * (float)renH / (float)winH;
        r = winR * (float)renW / (float)winW;
        b = winB * (float)renH / (float)winH;
      }
    }
  }
  if (outLeft) *outLeft = l;
  if (outTop) *outTop = t;
  if (outRight) *outRight = r;
  if (outBottom) *outBottom = b;
}

#if defined(__IPHONEOS__) || defined(__ANDROID__)
/* The iPad's and the Android tablet's classic screen: fit the game view's
   blit rect, aspect kept, into the part of the screen inside the safe area,
   so the home indicator, a cutout and any rounded corner do not sit on the
   game. Centred across and placed at the top, so the height it leaves is one
   band below it, where the touch controls go in portrait
   (tabletLayoutConfigureClassic).
   The desktop does not call this; a macOS window's safe area can exclude the
   camera housing, and its layout is left as it was. */
static void sdl3DrawFitSafeArea(float menuBarHeight, float aspect,
                                float *x, float *y, float *w, float *h) {
  float l = 0, t = 0, r = 0, b = 0;
  int outW = 0, outH = 0;
  sdl3GetSafeAreaInsets(&l, &t, &r, &b);
  SDL_GetCurrentRenderOutputSize(gRenderer, &outW, &outH);
  float ax = l;
  float ay = menuBarHeight + t;
  float aw = (float)outW - l - r;
  float ah = (float)outH - menuBarHeight - t - b;
  if (aw <= 0.0f || ah <= 0.0f || aspect <= 0.0f) return;
  float fw = aw, fh = aw / aspect;
  if (fh > ah) { fh = ah; fw = ah * aspect; }
  *x = ax + (aw - fw) * 0.5f;
  *y = ay;
  *w = fw;
  *h = fh;
}
#endif

/* Source-rect lookup tables for tiles now live in mapview.c (mapViewPosX/Y). */

/* SDL3_SCREEN_W / SDL3_SCREEN_H are defined in sdl3draw.h */


/* Text goes through sdl3DrawStatusRenderText (sdl3draw_status.c), which keeps
   each string's texture rather than making one every frame. */

/* sdl3UpdateTextCache moved to sdl3draw_status.c (private helper for
   sdl3RenderCachedText). */

/* sdl3SetupDrawArrays moved to mapview.c as mapViewInit() */
/* (old sdl3SetupDrawArrays body removed — now in mapview.c) */
/* Builds the sprite sheet from individual SVG/PNG files (with BMP fallback)
 * and creates gTilesTex from the assembled surface. */
static bool sdl3LoadTiles(void) {
  if (gTilesTex != NULL) {
    return TRUE;
  }

  /* Atlas scale = gZoomFactor.  With HIGH_PIXEL_DENSITY on tablet,
     gZoomFactor is already set to the native-pixel effective zoom
     (e.g. 5 on iPhone 17 Pro).  SVGs rasterize at gZoomFactor*16
     per tile for near-1:1 mapping to screen pixels. */
  int atlasZoom = gZoomFactor;
  if (atlasZoom < 1) atlasZoom = 1;
  gSheetScale = atlasZoom;

  SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * atlasZoom);
  if (!sheet) {
    WB_LOG_ERROR(WB_LOG_CAT_ASSET, "sdl3LoadTiles: tileLoaderBuildSheet failed");
    gSheetScale = 1;
    return FALSE;
  }

  WB_LOG_INFO(WB_LOG_CAT_ASSET, "sdl3LoadTiles: atlas scale=%d, sheet=%dx%d",
          atlasZoom, sheet->w, sheet->h);

  gTilesTex = SDL_CreateTextureFromSurface(gRenderer, sheet);

  /* The padded copy, off the same sheet and before it goes. A failure here
     is not fatal: the drawers keep reading the sheet, which is the artefact
     back rather than a blank screen. */
  gSpriteAtlas = tileLoaderBuildSpriteAtlas(sheet, gSheetScale);
  if (gSpriteAtlas != NULL) {
    gSpritesTex = SDL_CreateTextureFromSurface(gRenderer, gSpriteAtlas->surface);
    tileLoaderSpriteAtlasDropSurface(gSpriteAtlas);
    if (gSpritesTex != NULL) {
      SDL_SetTextureBlendMode(gSpritesTex, SDL_BLENDMODE_BLEND);
      SDL_SetTextureScaleMode(gSpritesTex, gTilesScaleMode);
    } else {
      WB_LOG_WARN(WB_LOG_CAT_ASSET,
                  "sdl3LoadTiles: the sprite atlas would not become a texture "
                  "(%s); sprites keep drawing from the sheet", SDL_GetError());
      tileLoaderFreeSpriteAtlas(gSpriteAtlas);
      gSpriteAtlas = NULL;
    }
  }

  SDL_DestroySurface(sheet);
  if (gTilesTex == NULL) {
    WB_LOG_ERROR(WB_LOG_CAT_ASSET, "sdl3LoadTiles: SDL_CreateTextureFromSurface failed: %s", SDL_GetError());
    gSheetScale = 1;
    return FALSE;
  }
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(gTilesTex, gTilesScaleMode);
  sdl3DrawStatusSetAtlas(gTilesTex, gSheetScale);
  return TRUE;
}

/* Drops the sprite atlas and its texture. Every place that destroys
   gTilesTex calls this: the atlas is a copy of that sheet, so it is exactly
   as stale as the sheet is. */
static void sdl3DropSpriteAtlas(void) {
  if (gSpritesTex) { SDL_DestroyTexture(gSpritesTex); gSpritesTex = NULL; }
  tileLoaderFreeSpriteAtlas(gSpriteAtlas);
  gSpriteAtlas = NULL;
}

unsigned int sdl3DrawGetTilesGeneration(void) {
  return gTilesGeneration;
}

SDL_ScaleMode sdl3DrawScaleModeForFilter(GfxTextureFilter filter) {
  switch (filter) {
    case GFX_FILTER_LINEAR:   return SDL_SCALEMODE_LINEAR;
    case GFX_FILTER_PIXELART: return SDL_SCALEMODE_PIXELART;
    case GFX_FILTER_NEAREST:
    default:                  return SDL_SCALEMODE_NEAREST;
  }
}

void sdl3DrawSetTilesScaleMode(SDL_ScaleMode mode) {
  gTilesScaleMode = mode;
  if (gTilesTex != NULL) {
    SDL_SetTextureScaleMode(gTilesTex, mode);
  }
  if (gSpritesTex != NULL) {
    SDL_SetTextureScaleMode(gSpritesTex, mode);
  }
}

/* Put the player's Texture Filter back on the sheet at the top of a frame.
 *
 * The sampler is texture state, and ImGui's SDL3 renderer backend sets it on
 * every texture it binds - to LINEAR unless a draw callback says otherwise.
 * Before ImGui 1.93 it did not restore what was there; 1.93 puts each
 * texture's own mode back at the end of its render pass, and this stays so
 * the game's drawing does not depend on that.  Several dialogs draw map sprites
 * straight out of this atlas (the Skins tab's preview strip, the lobby
 * recap), so one visit to any of them leaves the game's own drawing on a
 * filter the player did not choose for the rest of the session, and no
 * amount of setting it at load time survives that.
 *
 * Cheap enough to do unconditionally: SDL_SetTextureScaleMode stores a field.
 * The map editor re-asserts its own atlas the same way and for the same
 * reason, and the full screen map does it inside
 * overviewViewRenderOffscreen; this is the classic view's turn.  Read from
 * the setting rather than from gTilesScaleMode so the player's choice stays
 * the single answer to what the filter is. */
static void sdl3DrawAssertTilesSampler(void) {
  SDL_ScaleMode mode = sdl3DrawScaleModeForFilter(gfxGetTextureFilter());
  if (gTilesTex   != NULL) SDL_SetTextureScaleMode(gTilesTex, mode);
  /* The sprite atlas is bound by the same draws and clobbered by the same
     ImGui pass, so it needs the same answer. */
  if (gSpritesTex != NULL) SDL_SetTextureScaleMode(gSpritesTex, mode);
}

/* Rebuilds only the tile atlas in place (for a skin change) by re-reading
 * the skin assets from disk.  Does not touch the renderer, window, fonts,
 * or zoom.  Bumps the generation whether or not the build succeeds: the art
 * has changed either way, and a consumer that rebuilds against it will see
 * the same failure this path did. */
void sdl3DrawReloadTiles(void) {
  if (gTilesTex) { SDL_DestroyTexture(gTilesTex); gTilesTex = NULL; gSheetScale = 1; }
  sdl3DropSpriteAtlas();
  sdl3DrawStatusSetAtlas(NULL, 1);
  gTilesGeneration++;
  sdl3LoadTiles();
}

/* Drops the cached background (for a skin change) so the next frame reads it
 * again.  Destroys and clears only: the draw sites call sdl3LoadBackground()
 * themselves (the touch layout only for its kills and deaths icons), so
 * leaving the load to them makes no assumption about which thread the caller is on or where in the
 * frame it calls from. */
void sdl3DrawReloadBackground(void) {
  if (gBackgroundTex) {
    SDL_DestroyTexture(gBackgroundTex);
    gBackgroundTex = NULL;
  }
}

/* Reads one BMP by name out of a skin and turns it into a texture.  NULL
 * when the skin carries no such file or the bytes do not decode. */
static SDL_Texture *sdl3LoadSkinBmpTexture(SkinSource *skin, const char *name) {
  void        *buf = NULL;
  size_t       len = 0;
  SDL_Texture *tex = NULL;

  if (!skinSourceRead(skin, name, &buf, &len)) {
    return NULL;
  }
  SDL_IOStream *io = SDL_IOFromMem(buf, len);
  if (io != NULL) {
    /* closeio closes the stream, not the bytes behind it. */
    tex = sdlLoadBmpStreamAsTexture(gRenderer, io, true);
  }
  SDL_free(buf);
  return tex;
}

/* Loads the game background as gBackgroundTex: from the active skin when it
 * carries one, otherwise from data/background.bmp beside the
 * executable. */
static bool sdl3LoadBackground(void) {
  if (gBackgroundTex != NULL) {
    return TRUE;
  }

  SkinSource *skin = skinGetActiveSource();
  if (skin != NULL) {
    /* background.bmp is ours; screen.bmp is what 1.x skins call it. */
    static const char *names[] = { "background.bmp", "screen.bmp" };
    for (int i = 0;
         i < (int)(sizeof(names) / sizeof(names[0])) && gBackgroundTex == NULL;
         i++) {
      gBackgroundTex = sdl3LoadSkinBmpTexture(skin, names[i]);
    }
  }

  if (gBackgroundTex == NULL) {
    /* Use SDL_GetBasePath() so the file is found regardless of CWD. */
    const char *basePath = SDL_GetBasePath();
    if (!basePath) basePath = "";
    char pathBuf[512];
    SDL_snprintf(pathBuf, sizeof(pathBuf), "%sdata/background.bmp", basePath);
    gBackgroundTex = sdlLoadBmpAsTexture(gRenderer, pathBuf);
  }

  if (gBackgroundTex == NULL) {
    WB_LOG_ERROR(WB_LOG_CAT_ASSET, "sdl3DrawBackground: could not load a background: %s", SDL_GetError());
    return FALSE;
  }
  SDL_SetTextureScaleMode(gBackgroundTex, SDL_SCALEMODE_NEAREST);
  return TRUE;
}

SDL_Texture *sdl3DrawGetBaseStockIcon(int item, float uv[4], int *w, int *h) {
  if (item < 0 || item > 2 || !gRenderer || !sdl3LoadBackground()) {
    return NULL;
  }
  /* The background is laid over SDL3_SCREEN_W by SDL3_SCREEN_H whatever its
     own size, so the icon is found as a fraction of those. The bars are
     STATUS_BASE_MINES apart, the shells bar first. */
  float left = (float)STATUS_BASE_ICON_LEFT;
  float top  = (float)(STATUS_BASE_BARS_TOP + item * STATUS_BASE_MINES -
                       STATUS_BASE_ICON_RAISE);
  uv[0] = left / (float)SDL3_SCREEN_W;
  uv[1] = top / (float)SDL3_SCREEN_H;
  uv[2] = (left + (float)STATUS_BASE_ICON_W) / (float)SDL3_SCREEN_W;
  uv[3] = (top + (float)STATUS_BASE_ICON_H) / (float)SDL3_SCREEN_H;
  if (w) *w = STATUS_BASE_ICON_W;
  if (h) *h = STATUS_BASE_ICON_H;
  return gBackgroundTex;
}

SDL_Texture *sdl3DrawGetBackgroundTexture(void) {
  return sdl3LoadBackground() ? gBackgroundTex : NULL;
}

/* The touch layout's kills and deaths panel, under the bases grid: black, the
   kills icon and number in its left half and the deaths pair in its right.
   The icons are the classic screen's, cut from the background art, so a skin
   that redraws them is followed here too; this is the one thing the touch
   layout loads the background for. The row is centred in the part of the
   panel above the bottom safe inset (the home indicator), or in the whole
   panel when that part is too short for it. The frame round the panel is
   drawn with the grids' frames (renderTabletBackground). */
static void tabletKillsDeathsDraw(void) {
  SDL_FRect kd;
  if (!sdl3DrawGetTabletStatusColumn(NULL, NULL, &kd) || kd.w <= 0.0f) return;

  float zf   = (float)gTabletVpZoom;
  float rowH = zf * (float)TABLET_KD_ROW_H;
  float safeB = 0;
  sdl3GetSafeAreaInsets(NULL, NULL, NULL, &safeB);
  float clearH = kd.h + (float)sdl3DrawGetTabletBevel() - safeB;
  if (clearH < rowH) clearH = kd.h;
  float rowY = SDL_floorf(kd.y + (clearH - rowH) * 0.5f);

  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, &kd);

  if (sdl3LoadBackground()) {
    float iconY = rowY + zf * (float)TABLET_KD_ICON_DROP;
    float size  = zf * (float)TABLET_KD_ICON_SIZE;
    SDL_FRect killsSrc  = { TABLET_KD_ICON_SRC_X, TABLET_KD_KILLS_SRC_Y,
                            TABLET_KD_ICON_SIZE, TABLET_KD_ICON_SIZE };
    SDL_FRect deathsSrc = { TABLET_KD_ICON_SRC_X, TABLET_KD_DEATHS_SRC_Y,
                            TABLET_KD_ICON_SIZE, TABLET_KD_ICON_SIZE };
    SDL_FRect killsDst  = { kd.x + zf * (float)TABLET_KD_KILLS_ICON_X, iconY,
                            size, size };
    SDL_FRect deathsDst = { kd.x + zf * (float)TABLET_KD_DEATHS_ICON_X, iconY,
                            size, size };
    SDL_RenderTexture(gRenderer, gBackgroundTex, &killsSrc, &killsDst);
    SDL_RenderTexture(gRenderer, gBackgroundTex, &deathsSrc, &deathsDst);
  }
  sdl3DrawKillsDeathsAt(kd.x + zf * (float)TABLET_KD_KILLS_NUM_X, rowY,
                        kd.x + zf * (float)TABLET_KD_DEATHS_NUM_X, rowY);
}

/*********************************************************
*NAME:          sdl3CreateRenderTarget
*PURPOSE:
*  Helper: create a render-target texture of given size,
*  clear it to black, and set blend mode on it.
*  Returns NULL on failure.
*********************************************************/
static SDL_Texture *sdl3CreateRenderTarget(int w, int h) {
  SDL_Texture *tex = SDL_CreateTexture(gRenderer,
                                       SDL_PIXELFORMAT_RGBA8888,
                                       SDL_TEXTUREACCESS_TARGET,
                                       w, h);
  if (tex == NULL) {
    WB_LOG_ERROR(WB_LOG_CAT_GUI, "sdl3CreateRenderTarget: failed %dx%d: %s", w, h, SDL_GetError());
    return NULL;
  }
  /* No premultiplied alpha when drawing into the target */
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
  SDL_SetRenderTarget(gRenderer, tex);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */
  SDL_SetRenderTarget(gRenderer, NULL);
  return tex;
}

/* Render-thread-only rebuild of the man-status texture from cache, and the
   shared drawer it and the full screen HUD both go through; defined later in
   this file. */
static void sdl3RenderManStatusTex(void);
static void sdl3DrawManStatusShape(float dstX, float dstY, float scale,
                                   float stroke, bool isDead, TURNTYPE angle,
                                   Uint8 alpha);
#if defined(WINBOLO_SCENE3D)
/* The same indicator over the 3D view, as a disc lying on the ground seen
   from the camera; defined after sdl3DrawManStatusShape. */
#define MAN_COMPASS_IN_TANK 0
#define MAN_COMPASS_OUT     1
#define MAN_COMPASS_DEAD    2
static void sdl3DrawManCompassShape(float dstX, float dstY, float scale,
                                    float stroke, int state, TURNTYPE angle,
                                    float yaw, float pitch, Uint8 alpha);
static void sdl3DrawManCompass(const SDL_FRect *box, float scale, float stroke,
                               int state, TURNTYPE angle, float yaw,
                               float pitch, Uint8 alpha);
#endif

/*********************************************************
*NAME:          sdl3RenderStatusPanels
*PURPOSE:
*  Blits all persistent status-panel textures to the
*  main framebuffer at their zoomed screen positions,
*  then draws the current build-select indent overlay.
*********************************************************/
static void sdl3RenderStatusPanels(void) {
  SDL_assert(sdl3DrawOnRenderThread());
  /* In tablet mode the ImGui overlay draws its own resource bars,
     build-select bar, and man-status — skip the desktop versions. */
  if (uiModeIsTablet()) return;

  int zf = gZoomFactor;

  /* Rebuild the render-target textures from cache on this (render) thread.
     The sim-tick callbacks only cache values now; the actual GPU drawing of
     these textures happens here so it can never race the main-thread present.
     Icon panels (bases/pills/tanks) are repainted directly to the framebuffer
     from sim state by the sdl3DrawStatus* calls that run just before this. */
  sdl3RenderTankBarsTex();
  sdl3RenderBaseBarsTex();
  if (gManStatusValid) sdl3RenderManStatusTex();

  if (gManStatusTex && gManStatusReady) {
    SDL_SetTextureBlendMode(gManStatusTex, SDL_BLENDMODE_BLEND);
    /* Texture is (MAN_STATUS_WIDTH+2)*(MAN_STATUS_HEIGHT+2)*zf to give the
       circle 1px padding on each edge — blit at same screen position but
       allow the extra pixels to show by expanding the dest rect by 2*zf. */
    SDL_FRect d = { (float)(zf * MAN_STATUS_X), (float)(zf * MAN_STATUS_Y),
                    (float)(zf * (MAN_STATUS_WIDTH  + 2)),
                    (float)(zf * (MAN_STATUS_HEIGHT + 2)) };
    SDL_RenderTexture(gRenderer, gManStatusTex, NULL, &d);
  }
  if (gTankBarsTex) {
    SDL_SetTextureBlendMode(gTankBarsTex, SDL_BLENDMODE_NONE);
    SDL_FRect d = { (float)(zf * STATUS_TANK_SHELLS), (float)(zf * STATUS_TANK_BARS_TOP),
                    (float)(zf * STATUS_TANK_BARS_TOTALWIDTH), (float)(zf * STATUS_TANK_BARS_HEIGHT) };
    SDL_RenderTexture(gRenderer, gTankBarsTex, NULL, &d);
  }
  if (gBaseBarsTex) {
    SDL_SetTextureBlendMode(gBaseBarsTex, SDL_BLENDMODE_NONE);
    SDL_FRect d = { (float)(zf * STATUS_BASE_BARS_LEFT), (float)(zf * STATUS_BASE_BARS_TOP),
                    (float)(zf * STATUS_BASE_BARS_MAX_WIDTH), (float)(zf * STATUS_BASE_BARS_TOTALHEIGHT) };
    SDL_RenderTexture(gRenderer, gBaseBarsTex, NULL, &d);
  }

  /* Draw current build-select indent (ON tile) over the background */
  if (gTilesTex) {
    int bx, by, dotX, dotY;
    switch (gCurrentBuildSelect) {
      case BsTrees:
        bx = BS_TREE_OFFSET_X; by = BS_TREE_OFFSET_Y;
        dotX = BS_DOT_TREE_OFFSET_X; dotY = BS_DOT_TREE_OFFSET_Y;
        break;
      case BsRoad:
        bx = BS_ROAD_OFFSET_X; by = BS_ROAD_OFFSET_Y;
        dotX = BS_DOT_ROAD_OFFSET_X; dotY = BS_DOT_ROAD_OFFSET_Y;
        break;
      case BsBuilding:
        bx = BS_BUILDING_OFFSET_X; by = BS_BUILDING_OFFSET_Y;
        dotX = BS_DOT_BUILDING_OFFSET_X; dotY = BS_DOT_BUILDING_OFFSET_Y;
        break;
      case BsPillbox:
        bx = BS_PILLBOX_OFFSET_X; by = BS_PILLBOX_OFFSET_Y;
        dotX = BS_DOT_PILLBOX_OFFSET_X; dotY = BS_DOT_PILLBOX_OFFSET_Y;
        break;
      default: /* BsMine */
        bx = BS_MINE_OFFSET_X; by = BS_MINE_OFFSET_Y;
        dotX = BS_DOT_MINE_OFFSET_X; dotY = BS_DOT_MINE_OFFSET_Y;
        break;
    }
    /* Large indent tile */
    int ss = gSheetScale;
    SDL_FRect iSrc = { (float)(INDENT_ON_X * ss), (float)(INDENT_ON_Y * ss),
                       (float)(BS_ITEM_SIZE_X * ss), (float)(BS_ITEM_SIZE_Y * ss) };
    SDL_FRect iDst = { (float)(zf * bx), (float)(zf * by),
                       (float)(zf * BS_ITEM_SIZE_X), (float)(zf * BS_ITEM_SIZE_Y) };
    SDL_RenderTexture(gRenderer, gTilesTex, &iSrc, &iDst);

    /* Small dot tile */
    SDL_FRect dSrc = { (float)(INDENT_DOT_ON_X * ss), (float)(INDENT_DOT_ON_Y * ss),
                       (float)(BS_DOT_ITEM_SIZE_X * ss), (float)(BS_DOT_ITEM_SIZE_Y * ss) };
    SDL_FRect dDst = { (float)(zf * dotX), (float)(zf * dotY),
                       (float)(zf * BS_DOT_ITEM_SIZE_X), (float)(zf * BS_DOT_ITEM_SIZE_Y) };
    SDL_RenderTexture(gRenderer, gTilesTex, &dSrc, &dDst);
  }
}

/* sdl3StatusItemPos and sdl3RenderCachedText moved to sdl3draw_status.c.
   sdl3RenderCachedText is now public so sdl3DrawMainScreen can still
   call it via sdl3draw_status.h. */

int sdl3DrawGetZoomFactor(void) {
  return gZoomFactor;
}

/* Expose the live game-render destination rect + scale so UI code can
 * position ImGui overlays in actual on-screen pixels.
 *
 *   on-screen X = gGameDestRect.x + sourceX * gGameScale
 *
 * In CUSTOM/ceiling-integer zoom mode the game is drawn into an
 * off-screen render target at `gZoomFactor` and then blitted into
 * gGameDestRect, possibly at a non-integer gGameScale. Multiplying
 * source unscaled coords by gZoomFactor alone is wrong when the
 * window has been resized to a fractional effective zoom (e.g.
 * maximized between 3x and 4x). */
void sdl3DrawGetGameRect(float *destX, float *destY,
                          float *destW, float *destH, float *scale) {
  if (destX) *destX = gGameDestRect.x;
  if (destY) *destY = gGameDestRect.y;
  if (destW) *destW = gGameDestRect.w;
  if (destH) *destH = gGameDestRect.h;
  if (scale) *scale = gGameScale;
}

SDL_Window *sdl3DrawGetWindow(void) {
  return gWindow;
}

SDL_Renderer *sdl3DrawGetRenderer(void) {
  return gRenderer;
}

SDL_Texture *sdl3DrawGetTilesTexture(void) {
  return gTilesTex;
}

SDL_Texture *sdl3DrawGetSpritesTexture(const SpriteAtlas **atlas) {
  if (atlas) *atlas = gSpriteAtlas;
  return gSpritesTex;
}

/* The single place the mode is turned on and off, so the pointer the view may
   have switched to the game crosshair is handed back on every way out — the
   menu toggle, the end of a game and teardown all come through here. */
void sdl3DrawSetOverviewInWindow(bool active) {
  if (active == gOverviewInWindow) return;
  gOverviewInWindow = active;
  if (active) {
    /* The map is coming back on screen, so it says what camera it kept. A
       view not made yet says so on its own when the first draw makes it. */
    overviewViewShowCameraNotice(gOverviewView);
  } else {
    overviewViewReleaseCursor(gOverviewView);
    gOverviewRect.x = gOverviewRect.y = gOverviewRect.w = gOverviewRect.h = 0.0f;
    gOverviewHudValid = FALSE;
  }
}

bool sdl3DrawIsOverviewInWindow(void) {
  return gOverviewInWindow;
}

struct OverviewView *sdl3DrawOverviewInWindowView(void) {
  return gOverviewView;
}

bool sdl3DrawGetOverviewInWindowRect(float *outX, float *outY,
                                     float *outW, float *outH) {
  if (!gOverviewInWindow || gOverviewRect.w <= 0.0f) return false;
  if (outX) *outX = gOverviewRect.x;
  if (outY) *outY = gOverviewRect.y;
  if (outW) *outW = gOverviewRect.w;
  if (outH) *outH = gOverviewRect.h;
  return true;
}

bool sdl3DrawGetOverviewHudLayout(OverviewHudLayout *out) {
  if (!gOverviewInWindow || !gOverviewHudValid || out == NULL) return false;
  *out = gOverviewHud;
  return true;
}

bool sdl3DrawGetScene3dBuildStrip(SDL_Texture *pictures[SDL3DRAW_BUILD_ITEMS],
                                  float *alpha, int *selected) {
#if defined(WINBOLO_SCENE3D)
  if (!gOverviewInWindow || !gOverviewHudValid || !gScene3dBuildStrip) {
    return false;
  }
  if (pictures) {
    for (int i = 0; i < SDL3DRAW_BUILD_ITEMS; i++) {
      pictures[i] = gScene3dBuildPic[i];
    }
  }
  if (alpha) *alpha = gScene3dBuildAlpha;
  if (selected) *selected = (int)gCurrentBuildSelect;
  return true;
#else
  (void)pictures;
  (void)alpha;
  (void)selected;
  return false;
#endif
}

/* Clamped on the way in rather than trusted, so a hand-edited WinBolo.json
   cannot leave a panel invisible. */
static int hudClampTransparency(int percent) {
  if (percent < 0) return 0;
  if (percent > OVERVIEW_HUD_TRANSPARENCY_MAX) {
    return OVERVIEW_HUD_TRANSPARENCY_MAX;
  }
  return percent;
}

void sdl3DrawSetNewswireTransparency(int percent) {
  gOverviewNewsTransparency = hudClampTransparency(percent);
}

int sdl3DrawGetNewswireTransparency(void) {
  return gOverviewNewsTransparency;
}

void sdl3DrawSetBuildPanelTransparency(int percent) {
  gOverviewBuildTransparency = hudClampTransparency(percent);
}

int sdl3DrawGetBuildPanelTransparency(void) {
  return gOverviewBuildTransparency;
}

void sdl3DrawSetStatusPanelTransparency(int percent) {
  gOverviewStatusTransparency = hudClampTransparency(percent);
}

int sdl3DrawGetStatusPanelTransparency(void) {
  return gOverviewStatusTransparency;
}

void sdl3DrawSetHudPanelHover(bool overStatus, bool overBuild,
                              bool overNewswire) {
  gOverviewHudHovered[OVERVIEW_HUD_PANEL_STATUS]   = overStatus;
  gOverviewHudHovered[OVERVIEW_HUD_PANEL_BUILD]    = overBuild;
  gOverviewHudHovered[OVERVIEW_HUD_PANEL_NEWSWIRE] = overNewswire;
}

void sdl3DrawSetNewswireAutoHide(bool on) {
  gOverviewNewsAutoHide = on ? TRUE : FALSE;
}

bool sdl3DrawGetNewswireAutoHide(void) {
  return gOverviewNewsAutoHide;
}

float sdl3DrawNewswireSlideStep(void) {
  return newswireSlideStep(&gNewswireSlide, SDL_GetTicks(),
                           sdl3DrawGetMessageActivityTick(),
                           gOverviewNewsAutoHide);
}

int sdl3DrawGetSheetScale(void) {
  return gSheetScale;
}

SDL_Texture *sdl3DrawGetManStatusTexture(bool *ready) {
  if (ready) *ready = gManStatusReady;
  return gManStatusTex;
}

bool sdl3DrawGetManStatusState(bool *isDead, TURNTYPE *angle) {
  /* Whether there is a status to show, not whether the classic screen's
     texture of it has been drawn: the touch layout draws the shape itself
     from this state and never builds that texture (sdl3RenderStatusPanels
     returns early there), so a test on the texture left its indicator
     blank. */
  if (!gManStatusValid) return false;
  if (isDead) *isDead = gManStatusDead;
  if (angle)  *angle  = gManStatusAngle;
  return true;
}

void sdl3DrawDisableLogicalPresentation(void) {
  if (gRenderer) {
    SDL_SetRenderLogicalPresentation(gRenderer, 0, 0,
                                     SDL_LOGICAL_PRESENTATION_DISABLED);
  }
}

void sdl3DrawRestoreLogicalPresentation(void) {
  if (!gRenderer) return;
  if (uiModeIsSteamDeck()) {
    /* Steam Deck is a desktop build but uses the logical-presentation path
       (not the render-target blit), so the desktop no-op below would leave
       presentation disabled after the front-end dialogs.  Re-apply the same
       letterbox presentation sdl3DrawSetup computed; gZoomFactor already
       holds the deck's bestZoom. */
    SDL_SetRenderLogicalPresentation(gRenderer,
                                     gZoomFactor * SDL3_SCREEN_W,
                                     gZoomFactor * SDL3_SCREEN_H,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    return;
  }
#if defined(__IPHONEOS__) || defined(__ANDROID__)
  if (uiModeIsTablet()) {
    /* Re-apply the mobile tablet logical presentation (same logic as setup).
       Always set logical presentation so game rendering and ImGui share
       the same coordinate space (critical with HIGH_PIXEL_DENSITY). */
    int ww, wh;
    SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
    int gameUnit = MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y;
    int curZoom = wh / gameUnit;
    if (curZoom < 1) curZoom = 1;
    int used = gameUnit * curZoom;
    int bestZoom = curZoom;
    if ((wh - used) * 100 / wh > 15) {
      bestZoom = curZoom + 1;
    }
    int logH = gameUnit * bestZoom;
    int logW = ww * logH / wh;
    SDL_SetRenderLogicalPresentation(gRenderer, logW, logH,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
  }
#endif
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !defined(__IPHONEOS__)
  /* Desktop mode: no logical presentation needed.
     Game is rendered to a texture and blitted scaled to the window.
     No-op here — the render target approach handles coordinate transformation. */
  (void)0;
#endif
}

/* Transform window coordinates to game logical coordinates.
   Returns false if the point is outside the game area (in letterbox/pillarbox). */
static bool windowToGameCoords(float winX, float winY, float *gameX, float *gameY) {
  if (!gRenderer) return false;

  /* Desktop mode with render target: use gGameDestRect for transformation */
  if (gGameRenderTarget != NULL && gGameDestRect.w > 0 && gGameDestRect.h > 0) {
    /* Check if point is inside the scaled game area */
    if (winX < gGameDestRect.x || winX >= gGameDestRect.x + gGameDestRect.w ||
        winY < gGameDestRect.y || winY >= gGameDestRect.y + gGameDestRect.h) {
      return false;
    }
    /* Transform: subtract offset, then scale down to logical coords */
    *gameX = (winX - gGameDestRect.x) / gGameScale;
    *gameY = (winY - gGameDestRect.y) / gGameScale;
    return true;
  }

  /* Fallback: check SDL logical presentation (mobile/tablet modes) */
  SDL_FRect logRect;
  if (!SDL_GetRenderLogicalPresentationRect(gRenderer, &logRect)) {
    /* No logical presentation - coords are 1:1 */
    *gameX = winX;
    *gameY = winY;
    return true;
  }

  /* Check if point is inside the game area */
  if (winX < logRect.x || winX >= logRect.x + logRect.w ||
      winY < logRect.y || winY >= logRect.y + logRect.h) {
    return false;
  }

  /* Get logical size */
  int logW = 0, logH = 0;
  SDL_RendererLogicalPresentation logMode;
  SDL_GetRenderLogicalPresentation(gRenderer, &logW, &logH, &logMode);
  if (logW <= 0 || logH <= 0) {
    *gameX = winX;
    *gameY = winY;
    return true;
  }

  /* Transform: subtract offset, then scale */
  float scale = logRect.w / (float)logW;
  *gameX = (winX - logRect.x) / scale;
  *gameY = (winY - logRect.y) / scale;
  return true;
}

/* The inverse of windowToGameCoords: game logical coordinates back out to
   window pixels, for overlays that are drawn by ImGui (which works in window
   pixels) but positioned from game state. No bounds test — an overlay marker
   for something off the side of the view has to know how far off it is, so a
   point outside the game area still maps. */
bool sdl3DrawGameToWindowCoords(float gameX, float gameY,
                                float *winX, float *winY) {
  if (!gRenderer || !winX || !winY) return false;

  if (gGameRenderTarget != NULL && gGameDestRect.w > 0 && gGameDestRect.h > 0) {
    *winX = gGameDestRect.x + gameX * gGameScale;
    *winY = gGameDestRect.y + gameY * gGameScale;
    return true;
  }

  {
    SDL_FRect logRect;
    int logW = 0, logH = 0;
    SDL_RendererLogicalPresentation logMode;
    if (!SDL_GetRenderLogicalPresentationRect(gRenderer, &logRect)) {
      *winX = gameX;
      *winY = gameY;
      return true;
    }
    SDL_GetRenderLogicalPresentation(gRenderer, &logW, &logH, &logMode);
    if (logW <= 0 || logH <= 0) {
      *winX = gameX;
      *winY = gameY;
      return true;
    }
    {
      float scale = logRect.w / (float)logW;
      *winX = logRect.x + gameX * scale;
      *winY = logRect.y + gameY * scale;
    }
    return true;
  }
}

/* Game logical coordinates to the renderer's own coordinates — the space
   ImGui draws in, and the one SDL_ConvertEventToRenderCoordinates puts an
   event into. Two cases, decided by the render target and not by whether a
   logical presentation is set, because Android desktop mode has both:

     The game went to the offscreen render target (desktop, wasm, Android
     desktop mode). It is blitted to gGameDestRect, and that rect was laid out
     from SDL_GetCurrentRenderOutputSize, which is the logical size whenever a
     logical presentation is set — so the rect is already in render
     coordinates and the blit arithmetic is the whole answer.

     No render target (Deck, mobile tablet). The layout is drawn straight into
     the renderer at gZoomFactor, and the tablet viewport is laid out against
     the logical size too, so game coordinates already ARE render coordinates.
     SDL scales the logical surface to the window afterwards; that is what
     makes window pixels a different space, and why the window-pixel
     conversion above is the wrong one here. */
bool sdl3DrawGameToRenderCoords(float gameX, float gameY,
                                float *renderX, float *renderY) {
  if (!gRenderer || !renderX || !renderY) return false;
  if (gGameRenderTarget != NULL && gGameDestRect.w > 0 && gGameDestRect.h > 0) {
    *renderX = gGameDestRect.x + gameX * gGameScale;
    *renderY = gGameDestRect.y + gameY * gGameScale;
    return true;
  }
  *renderX = gameX;
  *renderY = gameY;
  return true;
}

/* The 15x15 main view rectangle in game logical coordinates, plus the pixel
   size of one map square there. Desktop puts the view at the classic
   MAIN_OFFSET_* inside the chrome; tablet mode drops the chrome and centres
   the view in the window, so the two modes disagree on both the origin and
   the zoom and every caller would otherwise have to know which is running.
   False when there is no view to speak of (no renderer, zero zoom). */
bool sdl3DrawGetMainViewGameRect(float *outX, float *outY,
                                 float *outW, float *outH,
                                 float *outTileW, float *outTileH) {
  float x, y, tw, th;
  if (!gRenderer) return false;
  if (uiModeIsTablet()) {
    if (gTabletVpZoom <= 0) return false;
    x  = (float)gTabletVpX;
    y  = (float)gTabletVpY;
    tw = (float)(gTabletVpZoom * TILE_SIZE_X);
    th = (float)(gTabletVpZoom * TILE_SIZE_Y);
  } else {
    if (gZoomFactor <= 0) return false;
    x  = (float)(gZoomFactor * MAIN_OFFSET_X);
    y  = (float)(gZoomFactor * MAIN_OFFSET_Y);
    tw = (float)(gZoomFactor * TILE_SIZE_X);
    th = (float)(gZoomFactor * TILE_SIZE_Y);
  }
  if (outX) *outX = x;
  if (outY) *outY = y;
  if (outW) *outW = tw * (float)MAIN_SCREEN_SIZE_X;
  if (outH) *outH = th * (float)MAIN_SCREEN_SIZE_Y;
  if (outTileW) *outTileW = tw;
  if (outTileH) *outTileH = th;
  return true;
}

/* The pointer at window (winX, winY) over the classic screen: the shared
   build cursor follows it into the game view and the square under it is what a
   click builds at. handMoved is false for an event that only reports where the
   pointer is (a focus change with no movement): it then moves nothing. A warp
   echo (cursorFollowView carrying the pointer with the map) is not the player
   moving it either. */
static void classicPointerAt(ClientSim *cs, float winX, float winY, bool handMoved) {
  /* Transform window coords to game coords */
  float gameX, gameY;
  if (!windowToGameCoords(winX, winY, &gameX, &gameY)) {
    /* Off the game area (letterbox) is out of the view as far as the
       cursor is concerned, or the scroll follow would pull the pointer
       back in from there. */
    cursorLeaveWindow();
    clientSimSetCursorPos(cs, 0, 0);
    return;
  }
  /* The pointer following the map (cursorFollowView) is not the player
     moving it, and must not re-pick the square it was keeping on. */
  bool moved = handMoved && !cursorIsWarpEcho(winX, winY);
  cursorMove((int)gameX, (int)gameY);
  BYTE cx = 0, cy = 0;
  if (cursorPos(NULL, &cx, &cy, clientSimGetSubPosX(cs), clientSimGetSubPosY(cs))) {
    /* The mouse is just another way to drive the ONE shared build cursor:
       moving the pointer in the view repositions it whether or not cursor
       mode is active, so toggling build mode picks up exactly where the
       pointer is (no jump between a separate mouse reticle and the gamepad
       cursor).  Only on real movement (skip zero-delta focus events) and
       only while the pointer is in the view (handled by cursorPos) — so
       the pointer leaving the window leaves the gamepad in control.
       cx/cy are 1-based screen tiles; absolute map tile = offset + tile.

       This latch is the selection: it is what the reticle draws and what a
       click builds at, and hand movement is the only thing that moves it.
       The view scrolling under a resting hand must not change it, so the
       pointer is pinned to the same world point and carried along with
       the map, keeping it over the selection. */
    if (moved) {
      buildCursorSetTile((BYTE)((int)clientSimGetXOffset(cs) + (int)cx),
                         (BYTE)((int)clientSimGetYOffset(cs) + (int)cy));
      cursorAnchorToView(clientSimGetXOffset(cs), clientSimGetYOffset(cs),
                         clientSimGetSubPosX(cs), clientSimGetSubPosY(cs));
    }
    if (cx > 16 || cy > 16) cx = 100;
    clientSimSetCursorPos(cs, cx, cy);
  } else {
    /* The hand has put the pointer somewhere with no square under it —
       off the view, or the partly drawn column/row past the 15th — so it
       is no longer on the point it was anchored to, and the next scroll
       must not carry it back there. */
    if (moved) {
      cursorDropAnchor();
    }
    clientSimSetCursorPos(cs, 0, 0);
  }
}

/* The smart-ping pie is not offered events here. It gets them at the top of
   sdl3ImguiProcessEvents, ahead of ImGui itself, because the map overview's
   pan item would otherwise take the chord press first and the capture-flag
   block would then drop the event before it ever reached this function. An
   event the pie takes never gets this far. */
void sdl3DrawHandleEvent(ClientSim *cs, SDL_Event *ev) {
  if (!ev) return;
  switch (ev->type) {
    case SDL_EVENT_MOUSE_MOTION:
      /* The classic 15x15 mapping means nothing while the overview owns the
         window, and the overview drives the shared build cursor itself. */
      if (gOverviewInWindow) break;
      /* Nor while the 3D scene covers the play field: the scene drives the
         build cursor from the square it picks under the pointer. */
      if (scene3dInClassic()) break;
#if defined(__EMSCRIPTEN__)
      /* The web's 3D picture likewise (src/wasm/web3d.c). */
      if (web3dPictureUp()) break;
#endif
      classicPointerAt(cs, ev->motion.x, ev->motion.y,
                       ev->motion.xrel != 0.0f || ev->motion.yrel != 0.0f);
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      /* A click that arrives before ImGui's capture flag catches up would
         build twice — once at the overview's square, once at the classic
         cursor — and the build-select hit-test would fire at chrome
         positions that are not on screen in this mode. */
      if (gOverviewInWindow) break;
      /* With the 3D scene over the play field a click on it is the scene's
         (it builds at the square the scene picks), and the classic square
         mapping below means nothing there; the panels round it still take
         their clicks. */
      bool scene3dField = scene3dInClassic();
      if (scene3dField && scene3dClassicCovers(ev->button.x, ev->button.y)) break;
#if defined(__EMSCRIPTEN__)
      /* The web's 3D picture the same way (src/wasm/web3d.c), a finger's
         press on it included: the classic square under it is hidden. */
      if (web3dPictureUp()) {
        if (web3dPictureCovers(ev->button.x, ev->button.y)) break;
        scene3dField = true;
      }
#endif
      /* A finger has no resting position for the view to scroll under, so a
         press it makes (SDL's mouse press from a touch) points at its square
         and builds there at once: the press is also the hand moving to it.
         A real mouse keeps the square it last moved to, below. */
      if (ev->button.which == SDL_TOUCH_MOUSEID) {
        classicPointerAt(cs, ev->button.x, ev->button.y, true);
      }
      if (ev->button.button == SDL_BUTTON_LEFT) {
        BYTE xVal = 0, yVal = 0;
        if (!scene3dField &&
            cursorPos(NULL, &xVal, &yVal, clientSimGetSubPosX(cs), clientSimGetSubPosY(cs))) {
          /* Build at the latched target — the square the reticle is drawn on,
             i.e. where the player last moved the mouse.  Deriving the tile
             from the pointer here instead would re-target the build to
             whatever square the pointer happens to sit over at click time:
             the view scrolls with the tank under a resting hand, and pressing
             a button also resyncs SDL's pointer position, so a click with no
             hand movement would silently move the selection.  Same dispatch
             the gamepad Build Now uses (input.c). */
          BYTE bx = 0, by = 0;
          clientMutexWaitFor();
          if (buildCursorGetTargetTile(&bx, &by)) {
            clientSimManMoveToMap(cs, bx, by, clientSimGetCurrentBuildSelect(cs));
          } else {
            /* Nothing latched yet — this click is the first placement. */
            clientSimManMove(cs, clientSimGetCurrentBuildSelect(cs));
          }
          clientMutexRelease();
        } else {
          /* Check if click landed on one of the 5 build-select buttons */
          float gx, gy;
          if (!windowToGameCoords(ev->button.x, ev->button.y, &gx, &gy)) break;
          int xPos = (int)gx;
          int yPos = (int)gy;
          int zf = gZoomFactor;
          buildSelect newSelect = NO_SELECT;
          if (xPos >= zf * BS_TREE_OFFSET_X && xPos <= zf * (BS_TREE_OFFSET_X + BS_ITEM_SIZE_X) &&
              yPos >= zf * BS_TREE_OFFSET_Y && yPos <= zf * (BS_TREE_OFFSET_Y + BS_ITEM_SIZE_Y)) {
            newSelect = BsTrees;
          } else if (xPos >= zf * BS_ROAD_OFFSET_X && xPos <= zf * (BS_ROAD_OFFSET_X + BS_ITEM_SIZE_X) &&
                     yPos >= zf * BS_ROAD_OFFSET_Y && yPos <= zf * (BS_ROAD_OFFSET_Y + BS_ITEM_SIZE_Y)) {
            newSelect = BsRoad;
          } else if (xPos >= zf * BS_BUILDING_OFFSET_X && xPos <= zf * (BS_BUILDING_OFFSET_X + BS_ITEM_SIZE_X) &&
                     yPos >= zf * BS_BUILDING_OFFSET_Y && yPos <= zf * (BS_BUILDING_OFFSET_Y + BS_ITEM_SIZE_Y)) {
            newSelect = BsBuilding;
          } else if (xPos >= zf * BS_PILLBOX_OFFSET_X && xPos <= zf * (BS_PILLBOX_OFFSET_X + BS_ITEM_SIZE_X) &&
                     yPos >= zf * BS_PILLBOX_OFFSET_Y && yPos <= zf * (BS_PILLBOX_OFFSET_Y + BS_ITEM_SIZE_Y)) {
            newSelect = BsPillbox;
          } else if (xPos >= zf * BS_MINE_OFFSET_X && xPos <= zf * (BS_MINE_OFFSET_X + BS_ITEM_SIZE_X) &&
                     yPos >= zf * BS_MINE_OFFSET_Y && yPos <= zf * (BS_MINE_OFFSET_Y + BS_ITEM_SIZE_Y)) {
            newSelect = BsMine;
          }
          if (newSelect != NO_SELECT && newSelect != clientSimGetCurrentBuildSelect(cs)) {
            clientSimSetCurrentBuildSelect(cs, newSelect);
          }
#if defined(WINBOLO_VOICE)
          /* A click on the microphone indicator mutes or unmutes the player's
             own microphone, the same toggle the mute key makes. Only when the
             indicator is drawn, so a click on the empty band of a game
             without voice does nothing. */
          if (newSelect == NO_SELECT && micClassicShown()) {
            int micLeft   = zf * (MIC_CLASSIC_SRC_X - MIC_CLASSIC_CLICK_PAD);
            int micTop    = zf * (MIC_CLASSIC_SRC_Y - MIC_CLASSIC_CLICK_PAD);
            int micExtent = zf * (MIC_CLASSIC_SRC_SIZE + 2 * MIC_CLASSIC_CLICK_PAD);
            if (xPos >= micLeft && xPos < micLeft + micExtent &&
                yPos >= micTop && yPos < micTop + micExtent) {
              voiceSetSelfMuted(!voiceIsSelfMuted());
            }
          }
#endif
        }
      }
      break;
    }
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      cursorLeaveWindow();
      break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
      cursorAcquireCursor();
      break;
  }
}

/* Set the window icon (taskbar / title bar) from data/icons/bolo-icon.png.
 * macOS Cocoa ignores this — the .icns in the bundle drives the Dock icon. */
static void sdl3DrawSetWindowIcon(SDL_Window *window) {
  if (!window) return;

  SDL_IOStream *io = SDL_IOFromFile("data/icons/bolo-icon.png", "rb");
  if (!io) {
    const char *base = SDL_GetBasePath();
    if (!base) base = "./";
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%sdata/icons/bolo-icon.png", base);
    io = SDL_IOFromFile(path, "rb");
  }
  if (!io) return;

  Sint64 fileSize = SDL_GetIOSize(io);
  if (fileSize <= 0) { SDL_CloseIO(io); return; }
  unsigned char *buf = (unsigned char *)SDL_malloc((size_t)fileSize);
  if (!buf) { SDL_CloseIO(io); return; }
  SDL_ReadIO(io, buf, (size_t)fileSize);
  SDL_CloseIO(io);

  int w, h, channels;
  unsigned char *pixels = stbi_load_from_memory(buf, (int)fileSize, &w, &h, &channels, 4);
  SDL_free(buf);
  if (!pixels) return;

  SDL_Surface *surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4);
  if (surf) {
    SDL_SetWindowIcon(window, surf);
    SDL_DestroySurface(surf);
  }
  stbi_image_free(pixels);
}

/* Decode data/crosshairs_17x17.png onto the given renderer. Returns NULL if
 * the file is missing or anything in the decode fails; the caller owns the
 * texture and destroys it. */
SDL_Texture *sdl3DrawCreateCrosshairTexture(SDL_Renderer *r) {
  SDL_Texture *tex = NULL;

  if (!r) return NULL;

  const char *basePath = SDL_GetBasePath();
  if (!basePath) basePath = "./";
  char path[1024];
  SDL_snprintf(path, sizeof(path), "%sdata/crosshairs_17x17.png", basePath);
  SDL_IOStream *io = SDL_IOFromFile(path, "rb");
  if (io) {
    Sint64 sz = SDL_GetIOSize(io);
    if (sz > 0) {
      unsigned char *buf = (unsigned char *)SDL_malloc((size_t)sz);
      if (buf) {
        SDL_ReadIO(io, buf, (size_t)sz);
        int imgW, imgH, ch;
        unsigned char *pix = stbi_load_from_memory(buf, (int)sz, &imgW, &imgH, &ch, 4);
        SDL_free(buf);
        if (pix) {
          SDL_Surface *surf = SDL_CreateSurfaceFrom(imgW, imgH, SDL_PIXELFORMAT_RGBA32, pix, imgW * 4);
          if (surf) {
            tex = SDL_CreateTextureFromSurface(r, surf);
            SDL_DestroySurface(surf);
            if (tex) {
              SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
              SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
            }
          }
          stbi_image_free(pix);
        }
      }
    }
    SDL_CloseIO(io);
  }
  return tex;
}

/* -------------------------------------------------------
 * Loading screen — show smalllogo-transparent.png centered
 * on one of the pictures in data/splash, or on black where
 * there is none.  Called immediately after window/renderer
 * creation so the user sees something while fonts, tiles
 * and audio load.
 * ------------------------------------------------------- */
static void sdl3DrawShowLoadingScreen(void) {
  if (!gRenderer) return;

  /* Load the logo PNG via stb_image */
  const char *basePath = SDL_GetBasePath();
  if (!basePath) basePath = "./";
  char logoPath[1024];
  SDL_snprintf(logoPath, sizeof(logoPath), "%ssmalllogo-transparent.png", basePath);

  SDL_IOStream *io = SDL_IOFromFile(logoPath, "rb");
  if (!io) return;
  Sint64 fileSize = SDL_GetIOSize(io);
  if (fileSize <= 0) { SDL_CloseIO(io); return; }
  unsigned char *buf = (unsigned char *)SDL_malloc((size_t)fileSize);
  if (!buf) { SDL_CloseIO(io); return; }
  SDL_ReadIO(io, buf, (size_t)fileSize);
  SDL_CloseIO(io);

  int imgW, imgH, channels;
  unsigned char *pixels = stbi_load_from_memory(buf, (int)fileSize, &imgW, &imgH, &channels, 4);
  SDL_free(buf);
  if (!pixels) return;

  SDL_Surface *surf = SDL_CreateSurfaceFrom(imgW, imgH, SDL_PIXELFORMAT_RGBA32, pixels, imgW * 4);
  if (!surf) { stbi_image_free(pixels); return; }
  SDL_Texture *logoTex = SDL_CreateTextureFromSurface(gRenderer, surf);
  SDL_DestroySurface(surf);
  stbi_image_free(pixels);
  if (!logoTex) return;

  /* Get the coordinate space the renderer is using */
  int screenW = 0, screenH = 0;
  {
    SDL_RendererLogicalPresentation mode;
    SDL_GetRenderLogicalPresentation(gRenderer, &screenW, &screenH, &mode);
  }
  if (screenW <= 0 || screenH <= 0)
    SDL_GetCurrentRenderOutputSize(gRenderer, &screenW, &screenH);

  /* Center the logo */
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  /* The run's picture from data/splash behind the logo, scaled to fill the
     window with what overhangs cut off evenly, and darkened a little so the
     logo stands out. The 3D view's loading screen shows the same one. */
  SDL_Texture *splash = sdl3DrawScene3dPrepareSplash();
  float splashW = 0.0f, splashH = 0.0f;
  if (splash != NULL && screenW > 0 && screenH > 0 &&
      SDL_GetTextureSize(splash, &splashW, &splashH) &&
      splashW >= 1.0f && splashH >= 1.0f) {
    SDL_FRect src = { 0.0f, 0.0f, splashW, splashH };
    if (splashW * (float)screenH > splashH * (float)screenW) {
      src.w = splashH * (float)screenW / (float)screenH;
      src.x = (splashW - src.w) * 0.5f;
    } else {
      src.h = splashW * (float)screenH / (float)screenW;
      src.y = (splashH - src.h) * 0.5f;
    }
    SDL_FRect all = { 0.0f, 0.0f, (float)screenW, (float)screenH };
    SDL_RenderTexture(gRenderer, splash, &src, &all);
    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 90);
    SDL_RenderFillRect(gRenderer, &all);
  }

  if (screenW > 0 && screenH > 0) {
    /* Scale logo to fit ~40% of the smaller screen dimension */
    int maxDim = (screenW < screenH) ? screenW : screenH;
    int drawSize = maxDim * 2 / 5;
    float scaleW = (float)drawSize / (float)imgW;
    float scaleH = (float)drawSize / (float)imgH;
    float scale = (scaleW < scaleH) ? scaleW : scaleH;
    float dstW = imgW * scale;
    float dstH = imgH * scale;
    SDL_FRect dst = {
      (screenW - dstW) / 2.0f,
      (screenH - dstH) / 2.0f,
      dstW, dstH
    };
    SDL_RenderTexture(gRenderer, logoTex, NULL, &dst);
  }

  SDL_RenderPresent(gRenderer);
  SDL_DestroyTexture(logoTex);
}

/* Map the active BCP-47 language code to the Sarasa Mono Slab region
 * that carries its CJK glyphs. Sarasa Mono Slab is a true monospace
 * (Iosevka Slab Latin merged with Source Han Sans) — typewriter
 * aesthetic plus correct half-width / full-width cells, so the columnar
 * status panels and the marquee align when mixing Latin and CJK. All
 * regional variants share the same Iosevka cell metrics, so the
 * SlabK hangul fallback chains cleanly onto a SlabJ / SlabSC / SlabTC
 * primary. The picker normalises codes to lowercase (lang.c
 * langPickerScan); compare case-insensitively to also accept codes set
 * by other paths. */
static const char *sarasaMonoFontPath(const char *langCode) {
  if (langCode && *langCode) {
    if (SDL_strcasecmp(langCode, "ko")    == 0) return "data/fonts/SarasaMonoSlabK-Regular.ttf";
    if (SDL_strcasecmp(langCode, "zh-CN") == 0) return "data/fonts/SarasaMonoSlabSC-Regular.ttf";
    if (SDL_strcasecmp(langCode, "zh-TW") == 0) return "data/fonts/SarasaMonoSlabTC-Regular.ttf";
  }
  return "data/fonts/SarasaMonoSlabJ-Regular.ttf";
}

/* Open the four in-game TTF font handles at sizes derived from gZoomFactor,
 * plus the SarasaMonoSlabK fallback chain (so hangul renders even when the
 * primary is SlabJ / SlabSC / SlabTC). Used by both sdl3DrawSetup and the
 * zoom-change path in sdl3DrawAdaptRenderTarget so a window resize keeps
 * the same font primary + fallback set. Sets all eight globals; assumes
 * the existing handles have already been closed by the caller (or are
 * NULL). */
/* Where the in-game Sarasa Mono faces are on this platform: the primary for
 * the player's language and the SlabK hangul fallback. The strings live in
 * static buffers, good until the next call. */
static void inGameFontPaths(const char **outPrimary, const char **outFallbackK) {
  char langCode[32];
  langCode[0] = '\0';
  gameFrontGetLanguageCode(langCode, (int)sizeof(langCode));
  const char *sarasaRel  = sarasaMonoFontPath(langCode);
  const char *sarasaKRel = "data/fonts/SarasaMonoSlabK-Regular.ttf";

#if defined(__EMSCRIPTEN__)
  static char sarasaBuf[1024];
  SDL_snprintf(sarasaBuf, sizeof(sarasaBuf), "/%s", sarasaRel);
  *outPrimary   = sarasaBuf;
  *outFallbackK = "/data/fonts/SarasaMonoSlabK-Regular.ttf";
#elif defined(__ANDROID__)
  /* Absolute, so SDL opens the extracted file and not the APK's deflated
     asset, which FreeType's seeking makes very slow (androidDeviceAppPath). */
  static char sarasaBuf[1024];
  static char sarasaKBuf[1024];
  if (!androidDeviceAppPath(sarasaRel, sarasaBuf, sizeof(sarasaBuf))) {
    SDL_snprintf(sarasaBuf, sizeof(sarasaBuf), "%s", sarasaRel);
  }
  if (!androidDeviceAppPath(sarasaKRel, sarasaKBuf, sizeof(sarasaKBuf))) {
    SDL_snprintf(sarasaKBuf, sizeof(sarasaKBuf), "%s", sarasaKRel);
  }
  *outPrimary   = sarasaBuf;
  *outFallbackK = sarasaKBuf;
#else
  const char *base = SDL_GetBasePath();
  static char sarasaBuf[1024];
  static char sarasaKBuf[1024];
  if (base) {
    SDL_snprintf(sarasaBuf,  sizeof(sarasaBuf),  "%s%s", base, sarasaRel);
    SDL_snprintf(sarasaKBuf, sizeof(sarasaKBuf), "%s%s", base, sarasaKRel);
  } else {
    SDL_snprintf(sarasaBuf,  sizeof(sarasaBuf),  "%s", sarasaRel);
    SDL_snprintf(sarasaKBuf, sizeof(sarasaKBuf), "%s", sarasaKRel);
  }
  *outPrimary   = sarasaBuf;
  *outFallbackK = sarasaKBuf;
#endif
}

static void openInGameFonts(void) {
  const char *sarasaPath  = NULL;
  const char *sarasaKPath = NULL;
  inGameFontPaths(&sarasaPath, &sarasaKPath);
  Uint64 started = SDL_GetTicks();

  gFontMsg   = TTF_OpenFont(sarasaPath, 13 * gZoomFactor);
  gFontKD    = TTF_OpenFont(sarasaPath, 13 * gZoomFactor);
  gFontTiny  = TTF_OpenFont(sarasaPath,  8 * gZoomFactor);
  if (!gFontMsg) {
    WB_LOG_ERROR(WB_LOG_CAT_ASSET, "openInGameFonts: failed to open primary %s — text will not render",
            sarasaPath);
  }

  /* Hangul fallback. Skip if primary already is SarasaMonoSlabK. */
  if (SDL_strcmp(sarasaPath, sarasaKPath) != 0) {
    gFallbackFontMsg   = TTF_OpenFont(sarasaKPath, 13 * gZoomFactor);
    gFallbackFontKD    = TTF_OpenFont(sarasaKPath, 13 * gZoomFactor);
    gFallbackFontTiny  = TTF_OpenFont(sarasaKPath,  8 * gZoomFactor);
    if (gFontMsg   && gFallbackFontMsg)   TTF_AddFallbackFont(gFontMsg,   gFallbackFontMsg);
    if (gFontKD    && gFallbackFontKD)    TTF_AddFallbackFont(gFontKD,    gFallbackFontKD);
    if (gFontTiny  && gFallbackFontTiny)  TTF_AddFallbackFont(gFontTiny,  gFallbackFontTiny);
    if (!gFallbackFontMsg) {
      WB_LOG_WARN(WB_LOG_CAT_ASSET, "openInGameFonts: failed to open SlabK fallback %s — hangul will tofu",
              sarasaKPath);
    }
  }

  WB_LOG_INFO(WB_LOG_CAT_ASSET, "openInGameFonts: opened in %llums",
              (unsigned long long)(SDL_GetTicks() - started));

  /* Push the new font handles into sdl3draw_status's private copies
     (covers both the initial sdl3DrawSetup path and the
     sdl3DrawAdaptRenderTarget reload path). */
  sdl3DrawStatusSetFonts(gFontTiny, gFontMsg, gFontKD,
                         gFallbackFontTiny, gFallbackFontMsg,
                         gFallbackFontKD);
}

/* The touch layout's newswire: the face it is drawn in, opened at the size
   the overlay asks for (with the hangul fallback, as the in-game faces have),
   and where the overlay last laid the strip out. The overlay runs after this
   frame's draw, so the strip is drawn where the previous frame put it. */
static TTF_Font *gFontNewswireTouch         = NULL;
static TTF_Font *gFallbackFontNewswireTouch = NULL;
static int       gFontNewswireTouchPx       = 0;
static int       gFontNewswireTouchFailedPx = 0;  /* size the open last failed at */
static bool      gTabletNewswireSet   = FALSE;
static float     gTabletNewswireX     = 0.0f;
static float     gTabletNewswireY     = 0.0f;
static float     gTabletNewswireW     = 0.0f;
static float     gTabletNewswireEdge  = 0.0f;
static int       gTabletNewswirePx    = 0;
static Uint8     gTabletNewswireText  = 255;
static Uint8     gTabletNewswireBack  = 128;

static void closeTabletNewswireFont(void) {
  if (gFontNewswireTouch) { TTF_CloseFont(gFontNewswireTouch); gFontNewswireTouch = NULL; }
  if (gFallbackFontNewswireTouch) {
    TTF_CloseFont(gFallbackFontNewswireTouch);
    gFallbackFontNewswireTouch = NULL;
  }
  gFontNewswireTouchPx = 0;
  gFontNewswireTouchFailedPx = 0;
}

static TTF_Font *tabletNewswireFont(int px) {
  if (px < 1) return NULL;
  if (gFontNewswireTouch && gFontNewswireTouchPx == px) return gFontNewswireTouch;
  /* The open failed at this size already: it is called every frame, the
     strip hidden or not, so it is tried again only when the size changes. */
  if (gFontNewswireTouchFailedPx == px) return NULL;
  closeTabletNewswireFont();
  Uint64 started = SDL_GetTicks();
  const char *sarasaPath  = NULL;
  const char *sarasaKPath = NULL;
  inGameFontPaths(&sarasaPath, &sarasaKPath);
  gFontNewswireTouch = TTF_OpenFont(sarasaPath, (float)px);
  if (!gFontNewswireTouch) {
    gFontNewswireTouchFailedPx = px;
    return NULL;
  }
  gFontNewswireTouchPx = px;
  if (SDL_strcmp(sarasaPath, sarasaKPath) != 0) {
    gFallbackFontNewswireTouch = TTF_OpenFont(sarasaKPath, (float)px);
    if (gFallbackFontNewswireTouch) {
      TTF_AddFallbackFont(gFontNewswireTouch, gFallbackFontNewswireTouch);
    }
  }
  WB_LOG_INFO(WB_LOG_CAT_ASSET, "touch newswire font opened at %dpx in %llums",
              px, (unsigned long long)(SDL_GetTicks() - started));
  return gFontNewswireTouch;
}

void sdl3DrawSetTabletNewswire(float x, float y, float w, float edge,
                               int fontPx, float textAlpha, float backAlpha) {
  gTabletNewswireSet  = TRUE;
  gTabletNewswireX    = x;
  gTabletNewswireY    = y;
  gTabletNewswireW    = w;
  gTabletNewswireEdge = edge;
  gTabletNewswirePx   = fontPx;
  gTabletNewswireText = (Uint8)(SDL_clamp(textAlpha, 0.0f, 1.0f) * 255.0f);
  gTabletNewswireBack = (Uint8)(SDL_clamp(backAlpha, 0.0f, 1.0f) * 255.0f);
}

/* The touch layout's newswire, on the slide every hiding newswire shares. */
static void tabletNewswireDraw(void) {
  if (!gTabletNewswireSet) return;
  /* Open the face before the slide check, so the two font files are read
     on the game's first frame and not when the first message slides the
     strip up: with auto-hide on, the strip is off screen until then. */
  TTF_Font *font = tabletNewswireFont(gTabletNewswirePx);
  float slide = sdl3DrawNewswireSlideStep();
  if (slide >= 1.0f) return;
  /* Over the game view the strip has a bar along its top, a bevel wide, and
     starts that much higher so the lines stay where they were. Not in the
     touch layout's full screen map, where no panel has the wide bevel. */
  float frame = sdl3DrawIsTabletMapFullScreen()
                  ? 0.0f : (float)sdl3DrawGetTabletBevel();
  sdl3DrawNewswireStrip(font, gTabletNewswireX, gTabletNewswireY - frame,
                        gTabletNewswireW, gTabletNewswireEdge, slide,
                        gTabletNewswireText, gTabletNewswireBack, frame);
}

/* Creates the window's one renderer. In a build with the 3D view, and with
   WINBOLO_GPU_RENDERER=1 in the environment, it is SDL's GPU 2D renderer,
   whose GPU device the 3D view draws with too (see sdl3DrawGetGpuDevice);
   with WINBOLO_GPU_RENDERER=0, or where no GPU device can be made, it is the
   renderer SDL picks by default. The choice is made once
   here and never changes. */
static SDL_Renderer *sdl3DrawCreateRenderer(SDL_Window *window) {
  bool wanted = gpuRendererEnvWanted();
#if defined(WINBOLO_SCENE3D)
  /* The 3D view draws with the GPU renderer's device, so that renderer is
     made whether or not the 3D view is turned on now: the view can then be
     switched on and off at any time without a restart. */
  if (!gpuRendererEnvRefused()) wanted = true;
#endif
  bool fellBack = false;
  gGpuDevice = NULL;
  SDL_Renderer *renderer = gpuRendererCreate(window, wanted, &gGpuDevice, &fellBack);
  gGpuFellBack = fellBack;
  if (fellBack) {
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                "sdl3DrawSetup: the GPU renderer was asked for but none "
                "could be made; using the default renderer");
  } else if (gGpuDevice != NULL) {
    WB_LOG_INFO(WB_LOG_CAT_GUI,
                "sdl3DrawSetup: GPU renderer on the %s driver",
                SDL_GetGPUDeviceDriver(gGpuDevice));
  }
#if defined(WINBOLO_SCENE3D)
  /* The window's 3D views come and go (the menu's background game, the map
     previews, the game's own), so what they share on the device is kept
     between them: a view made after the last has gone is quick. Let go of
     in sdl3DrawCleanup, before the renderer and its device go. */
  if (gGpuDevice != NULL) scene3dViewKeepDevice(gGpuDevice, true);
#endif
  return renderer;
}

SDL_GPUDevice *sdl3DrawGetGpuDevice(void) {
  return gGpuDevice;
}

#if defined(WINBOLO_SCENE3D)
static void scene3dMakeView(void);
static int scene3dWantedSamples(void);
#endif

#if defined(WINBOLO_SCENE3D)
static bool scene3dPrepBegin(bool pressed);

/* Available, for an ask that came from a press of the switch (pressed) or
   from a screen that wants the view because the setting is on. */
static bool scene3dAvailableFor(bool pressed) {
  if (gGpuDevice == NULL || gRenderer == NULL) return false;
  /* Being made behind the loading screen: there from its ground on, when
     the view that shows is drawn for the first time. Under the bar: there
     once it is made. */
  if (scene3dPrepRunning(&gPrep)) {
    return gPrep.step >= SCENE3D_PREP_GROUND && gScene3dWorks;
  }
  /* A device is not enough: the view has shaders for Vulkan, Direct3D 12
     and Metal devices only, and a device may lack something else it needs.
     Making the view is the test, made once; the view is kept for the first
     3D frame. Where the window's screens show the preparation and there is
     real work to do, it is made over the next frames instead, under the bar
     or behind the loading screen, and is not there until then. */
  if (!gScene3dTried) {
    if (gPrepInFrames && scene3dPrepBegin(pressed)) return false;
    scene3dMakeView();
  }
  return gScene3dWorks;
}
#endif

bool sdl3DrawScene3dAvailable(void) {
#if defined(WINBOLO_SCENE3D)
  return scene3dAvailableFor(false);
#else
  return false;
#endif
}

bool sdl3DrawScene3dAvailableOnPress(void) {
#if defined(WINBOLO_SCENE3D)
  return scene3dAvailableFor(true);
#else
  return false;
#endif
}

bool sdl3DrawScene3dMayBeAvailable(void) {
#if defined(WINBOLO_SCENE3D)
  if (gGpuDevice == NULL || gRenderer == NULL) return false;
  return gScene3dTried ? gScene3dWorks : true;
#else
  return false;
#endif
}

int sdl3DrawScene3dSamples(void) {
#if defined(WINBOLO_SCENE3D)
  if (gScene3dView != NULL) return scene3dViewSamplesAsked(gScene3dView);
  if (scene3dPrepRunning(&gPrep)) return gPrepSamples;
  return scene3dWantedSamples();
#else
  return 4;
#endif
}

int sdl3DrawScene3dWhyNot(void) {
#if defined(WINBOLO_SCENE3D)
  /* Being made, or not tried yet where it would be made behind the loading
     screen: nothing says it cannot be, and asking why not does not start
     the making (Settings asks every frame, with the view off). */
  if (gGpuDevice != NULL && gRenderer != NULL &&
      (scene3dPrepRunning(&gPrep) || (!gScene3dTried && gPrepInFrames))) {
    return SDL3DRAW_SCENE3D_OK;
  }
  if (sdl3DrawScene3dAvailable()) return SDL3DRAW_SCENE3D_OK;
  /* The plain renderer, with no GPU one tried: a start with the setting on
     tries it. Anything else has been tried at this start and failed. */
  if (gGpuDevice == NULL && !gGpuFellBack) return SDL3DRAW_SCENE3D_NEXT_START;
  return SDL3DRAW_SCENE3D_NEVER;
#else
  return SDL3DRAW_SCENE3D_NEVER;
#endif
}

void sdl3DrawSetScene3d(bool on) {
#if defined(WINBOLO_SCENE3D)
  gScene3dOn = on && sdl3DrawScene3dAvailable();
  if (!gScene3dOn) {
    gScene3dHoverX = gScene3dHoverY = -1;
  }
#else
  (void)on;
#endif
}

bool sdl3DrawIsScene3d(void) {
#if defined(WINBOLO_SCENE3D)
  return gScene3dOn && (gOverviewInWindow || scene3dInClassic());
#else
  return false;
#endif
}

void sdl3DrawSetScene3dInClassic(bool on) {
#if defined(WINBOLO_SCENE3D)
  if ((bool)gScene3dClassic == on) return;
  gScene3dClassic = on;
  /* The rect is the full screen frame's while that is up, and is drawn
     afresh by its next frame; the play field's is dropped with the scene. */
  if (!gOverviewInWindow) {
    gOverviewRect.x = gOverviewRect.y = gOverviewRect.w = gOverviewRect.h = 0.0f;
  }
#else
  (void)on;
#endif
}

bool sdl3DrawIsScene3dInClassic(void) {
  return scene3dInClassic();
}

void sdl3DrawSetScene3dFlat(bool on) {
#if defined(WINBOLO_SCENE3D)
  gScene3dFlat = on && sdl3DrawScene3dAvailable();
#else
  (void)on;
#endif
}

#if defined(WINBOLO_SCENE3D)
/* The squares the 3D picture is kept to, read with the snapshot by
   scene3dTakeWindow: off but under Classic Mode and an overview window of
   None. The colour drawn everywhere else is black. */
static Scene3dWindow gScene3dWindow;
static const float kScene3dWindowColour[3] = {0.0f, 0.0f, 0.0f};

/* Reads the window while the lock the snapshot was filled under is held:
   the fifteen squares after the classic view's offset, which are the squares
   the server's overview window narrows the live block to, moved by the part
   of a square the classic view is drawn moved by part way through a scroll
   (sdl3DrawMainScreen's edge), so the 3D picture is where the classic one
   would be to the pixel. A spectator is on the delayed stream that shows
   everything, and is kept to none. */
static void scene3dTakeWindow(ClientSim *cs) {
  SDL_zero(gScene3dWindow);
  if (cs == NULL || clientSimIsSpectator(cs)) return;
  if (!clientSimGetClassicMode(cs) &&
      clientSimGetOverviewWindow(cs) != (uint8_t)overviewWindowNone) {
    return;
  }
  /* As the classic view works it out: the scroll's own part of a square and
     the smooth scroll keys' pixels, none of the first in a pillbox or base
     view, all in whole pixels of the field at its zoom. */
  bool itemView = clientSimIsInItemView(cs) &&
                  clientSimGetViewKind(cs) != VIEW_KIND_ALLY;
  int subX = itemView ? 0 : clientSimGetSubPosX(cs);
  int subY = itemView ? 0 : clientSimGetSubPosY(cs);
  int tileW = TILE_SIZE_X * gZoomFactor, tileH = TILE_SIZE_Y * gZoomFactor;
  float shiftX = 0.0f, shiftY = 0.0f;
  if (tileW > 0 && tileH > 0) {
    shiftX = (float)(gDragOffsetX + subX * tileW / 256) / (float)tileW;
    shiftY = (float)(gDragOffsetY + subY * tileH / 256) / (float)tileH;
  }
  gScene3dWindow = scene3dWindowFromOffset(
      (int)clientSimGetXOffset(cs), (int)clientSimGetYOffset(cs), shiftX,
      shiftY, MAIN_SCREEN_SIZE_X);
}
#endif

bool sdl3DrawIsScene3dWindowed(void) {
#if defined(WINBOLO_SCENE3D)
  return sdl3DrawIsScene3d() && gScene3dWindow.on;
#else
  return false;
#endif
}

bool sdl3DrawScene3dWindowHas(float mapX, float mapY) {
#if defined(WINBOLO_SCENE3D)
  return !sdl3DrawIsScene3dWindowed() ||
         scene3dWindowHasPoint(&gScene3dWindow, mapX, mapY);
#else
  (void)mapX;
  (void)mapY;
  return true;
#endif
}

bool sdl3DrawGetScene3dClassicRect(float *outX, float *outY, float *outW,
                                   float *outH) {
  if (!scene3dInClassic() || gOverviewRect.w <= 0.0f) return false;
  if (outX) *outX = gOverviewRect.x;
  if (outY) *outY = gOverviewRect.y;
  if (outW) *outW = gOverviewRect.w;
  if (outH) *outH = gOverviewRect.h;
  return true;
}

struct Scene3dView *sdl3DrawScene3dView(void) {
#if defined(WINBOLO_SCENE3D)
  return gScene3dOn ? gScene3dView : NULL;
#else
  return NULL;
#endif
}

void sdl3DrawScene3dRequestPicture(const char *path) {
#if defined(WINBOLO_SCENE3D)
  if (path != NULL && gScene3dOn) {
    SDL_strlcpy(gScene3dPicturePath, path, sizeof(gScene3dPicturePath));
  }
#else
  (void)path;
#endif
}

int sdl3DrawScene3dTakePictureResult(void) {
#if defined(WINBOLO_SCENE3D)
  int result = gScene3dPictureResult;
  gScene3dPictureResult = 0;
  return result;
#else
  return 0;
#endif
}

const struct OverviewSnapshot *sdl3DrawScene3dTakeSnapshot(void) {
#if defined(WINBOLO_SCENE3D)
  if (!gScene3dSnapDrawn) return NULL;
  gScene3dSnapDrawn = FALSE;
  return gOverviewSnapshot;
#else
  return NULL;
#endif
}

void sdl3DrawSetScene3dHandover(const struct Scene3dHandover *h) {
#if defined(WINBOLO_SCENE3D)
  if (h != NULL) {
    gScene3dHandover = *h;
  } else {
    scene3dHandoverInit(&gScene3dHandover);
  }
#else
  (void)h;
#endif
}

void sdl3DrawSetScene3dOverhead(const struct Scene3dOverhead *o) {
#if defined(WINBOLO_SCENE3D)
  if (o != NULL) {
    gScene3dOverhead = *o;
  } else {
    scene3dOverheadInit(&gScene3dOverhead);
  }
#else
  (void)o;
#endif
}

void sdl3DrawSetScene3dHoverSquare(int mapX, int mapY) {
#if defined(WINBOLO_SCENE3D)
  gScene3dHoverX = mapX;
  gScene3dHoverY = mapY;
  /* Solid unless the caller says otherwise after this. */
  gScene3dHoverFaint = FALSE;
#else
  (void)mapX;
  (void)mapY;
#endif
}

bool sdl3DrawScene3dBlackedOut(void) {
#if defined(WINBOLO_SCENE3D)
  return gOverviewPrepNotice == SCENE3D_NOTICE_START_DELAY;
#else
  return false;
#endif
}

void sdl3DrawSetScene3dHoverFaint(bool faint) {
#if defined(WINBOLO_SCENE3D)
  gScene3dHoverFaint = faint;
#else
  (void)faint;
#endif
}

void sdl3DrawSetScene3dPaused(bool paused) {
#if defined(WINBOLO_SCENE3D)
  gScene3dPaused = paused;
#else
  (void)paused;
#endif
}

void sdl3DrawSetScene3dPhoto(const Sdl3DrawScene3dPhoto *photo) {
#if defined(WINBOLO_SCENE3D)
  if (photo != NULL) {
    gScene3dPhoto = *photo;
  } else {
    SDL_zero(gScene3dPhoto);
    gScene3dPhoto.zoom = 1.0f;
    gScene3dPhoto.markers = TRUE;
  }
#else
  (void)photo;
#endif
}

bool sdl3DrawScene3dPhotoShot(const char *path) {
#if defined(WINBOLO_SCENE3D)
  if (path == NULL || path[0] == '\0' || !gScene3dOn || gScene3dView == NULL ||
      gScene3dShotWanted || gScene3dShot != NULL ||
      SDL_GetAtomicInt(&gScene3dShotWriting) != 0) {
    return FALSE;
  }
  SDL_strlcpy(gScene3dShotPath, path, sizeof(gScene3dShotPath));
  SDL_SetAtomicInt(&gScene3dShotResult, 0);
  gScene3dShotWanted = TRUE;
  return TRUE;
#else
  (void)path;
  return FALSE;
#endif
}

int sdl3DrawScene3dTakePhotoShotResult(void) {
#if defined(WINBOLO_SCENE3D)
  int result = SDL_GetAtomicInt(&gScene3dShotResult);
  if (result != 0) SDL_SetAtomicInt(&gScene3dShotResult, 0);
  return result;
#else
  return 0;
#endif
}

#if defined(WINBOLO_SCENE3D)
/* Hands the 3D view the tile sheet the 2D views draw from, built again at
   the sheet's own scale, whenever the view is new or the skin has changed. */
static void scene3dSyncTiles(void) {
  /* The skin's models, which follow a skin change by themselves. */
  scene3dSkinHostSync(&gScene3dSkin, gScene3dView, "game");
  if (gScene3dHaveTiles && gScene3dTilesGen == gTilesGeneration) return;
  gScene3dHaveTiles = TRUE;
  gScene3dTilesGen  = gTilesGeneration;
  int scale = gSheetScale;
  if (scale < 1) scale = 1;
  if (scale > 4) scale = 4;
  SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * scale);
  if (sheet == NULL) return;
  SDL_Surface *rgba = SDL_ConvertSurface(sheet, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(sheet);
  if (rgba == NULL) return;
  uint8_t *pixels = SDL_malloc((size_t)rgba->w * (size_t)rgba->h * 4);
  if (pixels != NULL) {
    for (int y = 0; y < rgba->h; y++) {
      SDL_memcpy(pixels + (size_t)y * (size_t)rgba->w * 4,
                 (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                 (size_t)rgba->w * 4);
    }
    mapViewInit();
    scene3dViewSetTileSheet(gScene3dView, pixels, rgba->w, rgba->h,
                            mapViewPosX, mapViewPosY, scale);
    SDL_free(pixels);
  }
  SDL_DestroySurface(rgba);
}

/* The samples a pixel the 3D quality asks for now. */
static int scene3dWantedSamples(void) {
  Scene3dDetail detail;
  gameFrontView3dDetailInEffect(&detail);
  return detail.samples;
}

/* Makes the view, and records whether this device can draw it at all. One
   failure is the answer for the rest of the run: it is not tried again. */
static void scene3dMakeView(void) {
  gScene3dTried = TRUE;
  gScene3dView = scene3dViewCreateSamples(gGpuDevice, gRenderer,
                                          scene3dWantedSamples());
  gScene3dWorks = gScene3dView != NULL;
  gScene3dHaveTiles = FALSE;
  scene3dSkinHostForget(&gScene3dSkin);
  gScene3dLastNs = 0;
  if (!gScene3dWorks) {
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                "the 3D view cannot be drawn on the %s GPU driver; the "
                "classic view is used",
                SDL_GetGPUDeviceDriver(gGpuDevice));
  }
}
/* ---- the first making of the view, under the bar or behind the loading
   screen ---- */

/* How long the main thread's share of the work may run in one frame: the
   skin's files are read a batch at a time within it. Under the bar the 2D
   game is drawn and played in the same frames, so its share is small;
   behind the loading screen it may take more of each frame. A file that
   takes longer still runs to its end. */
#define SCENE3D_PREP_SLICE_BAR_NS    (4u * 1000000u)
#define SCENE3D_PREP_SLICE_SCREEN_NS (16u * 1000000u)

/* What the screen lets through: everything but the presses, keys, text and
   wheel that would act on what is under it. Quit and the window's close
   pass, and so do the releases, so that nothing is left held. */
static bool SDLCALL scene3dPrepFilter(void *data, SDL_Event *ev) {
  (void)data;
  bool shown = (Uint32)SDL_GetTicks() - SDL_GetAtomicU32(&gPrepSeenMs) <
               SCENE3D_PREP_DEAF_MS;
  switch (shown ? ev->type : 0u) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
      return false;
    default:
      break;
  }
  return gPrepOldFilter != NULL ? gPrepOldFilter(gPrepOldFilterData, ev)
                                : true;
}

static void scene3dPrepFilterOn(void) {
  if (gPrepFiltering) return;
  gPrepOldFilter = NULL;
  gPrepOldFilterData = NULL;
  SDL_GetEventFilter(&gPrepOldFilter, &gPrepOldFilterData);
  SDL_SetEventFilter(scene3dPrepFilter, NULL);
  gPrepFiltering = TRUE;
}

static void scene3dPrepFilterOff(void) {
  if (!gPrepFiltering) return;
  SDL_SetEventFilter(gPrepOldFilter, gPrepOldFilterData);
  gPrepOldFilter = NULL;
  gPrepOldFilterData = NULL;
  gPrepFiltering = FALSE;
}

/* The making of the pipelines on their own thread: a piece at a time, how
   much is made written after each, until they are all made or it is asked
   to stop. With WINBOLO_DEBUG_3D_PREP_SLOW each piece is held back until
   its share of that time has gone. Ends by handing what was made to the
   device (scene3dGpuMakingEnd), or letting go of it when stopped. */
static int SDLCALL scene3dPrepMakerMain(void *data) {
  PrepMaker *pm = (PrepMaker *)data;
  Uint64 began = SDL_GetTicks();
  Scene3dGpuMaking *m = scene3dViewMakingBegin(pm->device, pm->samples);
  bool done = m == NULL;
  bool made = true;
  while (!done && SDL_GetAtomicInt(&pm->stop) == 0) {
    done = scene3dGpuMakingStep(m, 0);
    float share = scene3dGpuMakingDone(m);
    SDL_SetAtomicInt(&pm->made, (int)(share * 1000.0f));
    while (pm->slowMs > 0 && SDL_GetAtomicInt(&pm->stop) == 0 &&
           (float)(SDL_GetTicks() - began) < share * (float)pm->slowMs) {
      SDL_Delay(5);
    }
  }
  /* None to make: made meanwhile (the view's own making then finds them),
     or no memory for the making, when the view makes them itself. */
  if (m != NULL) {
    made = scene3dGpuMakingEnd(m);
  }
  if (made) {
    SDL_SetAtomicInt(&pm->made, 1000);
  }
  SDL_SetAtomicInt(&pm->result, made ? PREP_MAKER_MADE : PREP_MAKER_NOT_MADE);
  return 0;
}

/* Starts the pipelines' thread; false where no thread can be had, when they
   are made on this one a piece a frame. */
static bool scene3dPrepMakerStart(void) {
  SDL_zero(gPrepMaker);
  gPrepMaker.device = gGpuDevice;
  gPrepMaker.samples = gPrepSamples;
  gPrepMaker.slowMs = gPrepSlowMs;
  gPrepMaker.thread =
      SDL_CreateThread(scene3dPrepMakerMain, "3D view pipelines", &gPrepMaker);
  if (gPrepMaker.thread == NULL) {
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER,
                "3D view: no thread for the pipelines (%s); they are made "
                "a piece a frame",
                SDL_GetError());
    return false;
  }
  return true;
}

/* Waits for the pipelines' thread, asked to stop first where stop is set:
   at most the one piece it is making. */
static void scene3dPrepMakerJoin(bool stop) {
  if (gPrepMaker.thread == NULL) return;
  if (stop) SDL_SetAtomicInt(&gPrepMaker.stop, 1);
  SDL_WaitThread(gPrepMaker.thread, NULL);
  gPrepMaker.thread = NULL;
}

/* Starts the making where the pipelines or the skin's models are still to
   be made, shown by the bar where the ask came from a press and by the
   loading screen where it did not; false, with nothing started, where both
   are held and making the view at once takes no time to speak of. */
static bool scene3dPrepBegin(bool pressed) {
  gPrepSamples = scene3dWantedSamples();
  bool pipelines = !scene3dViewDeviceReady(gGpuDevice, gPrepSamples);
  bool models = !scene3dSkinHostModelsHeld();
  int show = scene3dPrepPresentation(!pipelines, !models, pressed);
  if (show == SCENE3D_PREP_SHOW_NONE) {
    return false;
  }
#if defined(WINBOLO_DEBUG_SWITCHES)
  if (!gPrepSlowRead) {
    /* A check for a computer too fast to see the preparation:
       WINBOLO_DEBUG_3D_PREP_SLOW=<milliseconds> makes each of its steps
       last at least that long (scene3dPrepSlowParse). No effect unset. */
    gPrepSlowRead = TRUE;
    gPrepSlowMs = scene3dPrepSlowParse(debugSwitchGet("WINBOLO_DEBUG_3D_PREP_SLOW"));
    if (gPrepSlowMs > 0) {
      SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                   "3D view: each step of the preparation lasts at least "
                   "%u ms (WINBOLO_DEBUG_3D_PREP_SLOW)",
                   (unsigned)gPrepSlowMs);
    }
  }
#endif
  scene3dPrepStart(&gPrep, show, pipelines, models);
  gPrepMaking = NULL;
  gPrepMakerHere = FALSE;
  gPrepFile = 0;
  gPrepFiles = 0;
  gPrepSynced = FALSE;
  gPrepImagesRead = FALSE;
  gPrepFailed = FALSE;
  gPrepBeganNs = SDL_GetTicksNS();
  gPrepPressNs = gPrepBeganNs;
  gPrepReadyNs = 0;
  gPrepStepSeen = 0;
  gPrepStepSinceMs = 0;
  gPrepFrames = 0;
  gPrepLongestNs = 0;
  gPrepFrameNs = 0;
  if (pipelines && !scene3dPrepMakerStart()) {
    gPrepMakerHere = TRUE;
  }
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "3D view: prepared over the next frames %s (pipelines %s, "
               "skin models %s)",
               show == SCENE3D_PREP_SHOW_BAR
                   ? "under the bar, the 2D view staying up"
                   : "behind the loading screen",
               pipelines ? (gPrepMakerHere ? "to make here" : "to make on "
                                                              "their own thread")
                         : "made",
               models ? "to read" : "read");
  return true;
}

/* The end of the making, done or not, with what it cost the window. */
static void scene3dPrepEnded(const char *how) {
  scene3dPrepFilterOff();
  Uint64 now = SDL_GetTicksNS();
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "3D view: the %s %s after %.1f ms; %d frames drawn meanwhile, "
               "the longest %.1f ms",
               gPrep.show == SCENE3D_PREP_SHOW_BAR ? "preparing under the bar"
                                                   : "loading screen",
               how, (double)(now - gPrepBeganNs) / 1.0e6, gPrepFrames,
               (double)gPrepLongestNs / 1.0e6);
  gPrepReadyNs = now;
}

/* The view cannot be drawn here: the making ends, and the screen goes.
   lost: because its GPU device was lost, which the caller has said in the
   log already; otherwise it is said here. */
static void scene3dPrepCannot(bool lost) {
  gScene3dTried = TRUE;
  gScene3dWorks = FALSE;
  if (!lost) {
    WB_LOG_WARN(WB_LOG_CAT_GUI,
                "the 3D view cannot be drawn on the %s GPU driver; the "
                "classic view is used",
                SDL_GetGPUDeviceDriver(gGpuDevice));
  }
  scene3dPrepFail(&gPrep);
  gPrepFailed = TRUE;
  gPrepPressNs = 0;
  scene3dPrepEnded("went: the view cannot be drawn");
}

/* Lets go of the making with nothing finished: the window or its device is
   going. The pipelines' thread is stopped and waited for, as what it makes
   is on the device. The next ask starts it again. */
static void scene3dPrepDrop(void) {
  scene3dPrepMakerJoin(true);
  if (gPrepMaking != NULL) {
    scene3dGpuMakingEnd(gPrepMaking);
    gPrepMaking = NULL;
  }
  if (scene3dPrepRunning(&gPrep)) {
    scene3dPrepEnded("let go of");
  }
  scene3dPrepCancel(&gPrep);
  scene3dPrepFilterOff();
  gPrepPressNs = 0;
}

/* The view itself, on pipelines already made: a millisecond or two. False,
   with the making ended, where it cannot be made. */
static bool scene3dPrepMakeView(void) {
  if (gScene3dView != NULL) return true;
  gScene3dTried = TRUE;
  gScene3dView = scene3dViewCreateSamples(gGpuDevice, gRenderer, gPrepSamples);
  gScene3dWorks = gScene3dView != NULL;
  gScene3dHaveTiles = FALSE;
  scene3dSkinHostForget(&gScene3dSkin);
  gScene3dLastNs = 0;
  if (!gScene3dWorks) {
    scene3dPrepCannot(false);
    return false;
  }
  return true;
}

/* The pipelines: made on their own thread, and this frame only reads how
   far it has got, until it is done and the view is made on them. Where no
   thread could be had, a piece a frame here. */
static void scene3dPrepPipelines(Uint64 sinceMs) {
  bool done = true, made = true;
  if (!gPrepMakerHere) {
    int result = SDL_GetAtomicInt(&gPrepMaker.result);
    scene3dPrepSetWithin(&gPrep,
                         (float)SDL_GetAtomicInt(&gPrepMaker.made) / 1000.0f);
    if (gPrepMaker.thread != NULL && result == PREP_MAKER_UNDER_WAY) return;
    scene3dPrepMakerJoin(false);
    made = result != PREP_MAKER_NOT_MADE;
  } else {
    if (gPrepMaking == NULL && !scene3dViewDeviceReady(gGpuDevice,
                                                       gPrepSamples)) {
      gPrepMaking = scene3dViewMakingBegin(gGpuDevice, gPrepSamples);
    }
    if (gPrepMaking != NULL) {
      /* 1 ms: one piece, or a short look at another drawer's making. */
      done = scene3dGpuMakingStep(gPrepMaking, 1000000u);
      scene3dPrepSetWithin(&gPrep,
                           scene3dPrepSlowWithin(
                               scene3dGpuMakingDone(gPrepMaking), sinceMs,
                               gPrepSlowMs));
      if (done) {
        made = scene3dGpuMakingEnd(gPrepMaking);
        gPrepMaking = NULL;
      }
    }
    if (done && made && !scene3dPrepSlowDone(sinceMs, gPrepSlowMs)) return;
  }
  if (!done) return;
  if (!made) {
    scene3dPrepCannot(false);
    return;
  }
  if (scene3dPrepMakeView()) scene3dPrepNext(&gPrep);
}

/* While the pipelines are being made: where the 3D quality now asks for
   another sample count, the making for the old one is stopped (at most the
   piece it is on) and one for the new count started, so that the view is
   made for what the quality asks and not made again once it shows. The bar
   does not go back. */
static void scene3dPrepFollowSamples(void) {
  int want = scene3dWantedSamples();
  if (want == gPrepSamples) return;
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "3D view: the quality asks for %d samples a pixel while the "
               "pipelines for %d are made; made for %d instead",
               want, gPrepSamples, want);
  scene3dPrepMakerJoin(true);
  if (gPrepMaking != NULL) {
    scene3dGpuMakingEnd(gPrepMaking);
    gPrepMaking = NULL;
  }
  gPrepSamples = want;
  if (scene3dViewDeviceReady(gGpuDevice, gPrepSamples)) {
    /* Made already: scene3dPrepPipelines finds them done. */
    gPrepMakerHere = TRUE;
    return;
  }
  gPrepMakerHere = !scene3dPrepMakerStart();
}

/* The skin's models: the view told of the skin (its trees and look), then
   its files read a batch a frame, into the skin every view of it shares. */
static void scene3dPrepModels(Uint64 began, Uint64 budgetNs, Uint64 sinceMs) {
  if (!gPrepSynced) {
    scene3dSkinHostSync(&gScene3dSkin, gScene3dView, "game");
    gPrepSynced = TRUE;
    gPrepFiles = scene3dViewSkinFiles(gScene3dView);
    gPrepFile = 0;
    /* The sync is a slice of its own. */
    return;
  }
  while (gPrepFile < gPrepFiles && SDL_GetTicksNS() - began < budgetNs) {
    scene3dViewWarmSkinFile(gScene3dView, gPrepFile++);
  }
  scene3dPrepSetWithin(&gPrep,
                       scene3dPrepSlowWithin(
                           gPrepFiles > 0 ? (float)gPrepFile / (float)gPrepFiles
                                          : 1.0f,
                           sinceMs, gPrepSlowMs));
  if (gPrepFile >= gPrepFiles && scene3dPrepSlowDone(sinceMs, gPrepSlowMs)) {
    scene3dPrepNext(&gPrep);
  }
}

/* The skin's ground, sky and piece images, for the game's view. */
static void scene3dPrepImages(Uint64 sinceMs) {
  if (!gPrepSynced) {
    scene3dSkinHostSync(&gScene3dSkin, gScene3dView, "game");
    gPrepSynced = TRUE;
    return;
  }
  if (!gPrepImagesRead) {
    scene3dViewPrepareImages(gScene3dView);
    gPrepImagesRead = TRUE;
  }
  scene3dPrepSetWithin(&gPrep, scene3dPrepSlowWithin(1.0f, sinceMs,
                                                     gPrepSlowMs));
  if (scene3dPrepSlowDone(sinceMs, gPrepSlowMs)) {
    scene3dPrepNext(&gPrep);
  }
}
#endif /* WINBOLO_SCENE3D */

void sdl3DrawScene3dSetPrepareInFrames(bool on) {
#if defined(WINBOLO_SCENE3D)
  gPrepInFrames = on;
#else
  (void)on;
#endif
}

bool sdl3DrawScene3dPreparing(void) {
#if defined(WINBOLO_SCENE3D)
  return scene3dPrepRunning(&gPrep);
#else
  return false;
#endif
}

int sdl3DrawScene3dPrepareShow(void) {
#if defined(WINBOLO_SCENE3D)
  return scene3dPrepShowNow(&gPrep);
#else
  return 0;
#endif
}

bool sdl3DrawScene3dPrepareUnderBar(void) {
#if defined(WINBOLO_SCENE3D)
  return scene3dPrepRunning(&gPrep) && gPrep.show == SCENE3D_PREP_SHOW_BAR;
#else
  return false;
#endif
}

void sdl3DrawScene3dPrepareWant(bool wanted) {
#if defined(WINBOLO_SCENE3D)
  if (!scene3dPrepRunning(&gPrep) || gPrep.wanted == wanted) return;
  scene3dPrepSetWanted(&gPrep, wanted);
  if (gPrep.show == SCENE3D_PREP_SHOW_BAR) {
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 wanted ? "3D view: the switch pressed again while it is "
                          "prepared; the bar is back at %.0f%%"
                        : "3D view: the switch taken back while it is "
                          "prepared, at %.0f%%; the preparing goes on "
                          "quietly",
                 (double)(scene3dPrepProgress(&gPrep) * 100.0f));
    /* The time to the first 3D frame is from the press that wants it. */
    gPrepPressNs = wanted ? SDL_GetTicksNS() : 0;
  }
#else
  (void)wanted;
#endif
}

void sdl3DrawScene3dPrepareSlice(void) {
#if defined(WINBOLO_SCENE3D)
  if (!scene3dPrepRunning(&gPrep)) return;
  if (gGpuDevice == NULL || gRenderer == NULL) {
    scene3dPrepDrop();
    return;
  }
  Uint64 began = SDL_GetTicksNS();
  /* The frame just drawn, from the last slice to this one. */
  if (gPrepFrameNs != 0 && began > gPrepFrameNs) {
    Uint64 frame = began - gPrepFrameNs;
    gPrepFrames++;
    if (frame > gPrepLongestNs) gPrepLongestNs = frame;
  }
  gPrepFrameNs = began;
  /* Behind the loading screen nothing is done before the screen has been
     drawn once, so that it is the first thing seen. */
  if (!scene3dPrepMayWork(&gPrep)) return;
  Uint64 nowMs = SDL_GetTicks();
  if (gPrep.step != gPrepStepSeen) {
    gPrepStepSeen = gPrep.step;
    gPrepStepSinceMs = nowMs;
  }
  Uint64 sinceMs = nowMs - gPrepStepSinceMs;
  Uint64 budget = gPrep.show == SCENE3D_PREP_SHOW_BAR
                      ? SCENE3D_PREP_SLICE_BAR_NS
                      : SCENE3D_PREP_SLICE_SCREEN_NS;
  switch (gPrep.step) {
    case SCENE3D_PREP_PIPELINES:
      scene3dPrepFollowSamples();
      scene3dPrepPipelines(sinceMs);
      break;
    case SCENE3D_PREP_MODELS:
      /* With the pipelines made before (a map preview's), the view is made
         here. */
      if (scene3dPrepMakeView()) scene3dPrepModels(began, budget, sinceMs);
      break;
    case SCENE3D_PREP_IMAGES:
      if (scene3dPrepMakeView()) scene3dPrepImages(sinceMs);
      break;
    case SCENE3D_PREP_GROUND:
      if (scene3dPrepSlowDone(sinceMs, gPrepSlowMs)) {
        scene3dPrepGroundTick(&gPrep, nowMs);
      } else {
        scene3dPrepSetWithin(&gPrep, scene3dPrepSlowWithin(
                                         1.0f, sinceMs, gPrepSlowMs));
      }
      break;
    default:
      break;
  }
  if (!scene3dPrepRunning(&gPrep) && !gPrepFailed) {
    scene3dPrepEnded("went: the view is ready");
  }
#endif
}

void sdl3DrawScene3dPrepareShown(void) {
#if defined(WINBOLO_SCENE3D)
  if (!scene3dPrepRunning(&gPrep)) return;
  scene3dPrepShown(&gPrep);
  /* Only the loading screen holds the presses back: under the bar the game
     goes on being played. */
  if (gPrep.show == SCENE3D_PREP_SHOW_SCREEN) {
    SDL_SetAtomicU32(&gPrepSeenMs, (Uint32)SDL_GetTicks());
    scene3dPrepFilterOn();
  }
#endif
}

int sdl3DrawScene3dPrepareStatus(float *progress) {
#if defined(WINBOLO_SCENE3D)
  if (progress != NULL) *progress = scene3dPrepProgress(&gPrep);
  return scene3dPrepRunning(&gPrep) ? gPrep.step : 0;
#else
  if (progress != NULL) *progress = 0.0f;
  return 0;
#endif
}

bool sdl3DrawScene3dPrepareTakeFailed(void) {
#if defined(WINBOLO_SCENE3D)
  bool failed = gPrepFailed;
  gPrepFailed = FALSE;
  return failed;
#else
  return false;
#endif
}

void sdl3DrawScene3dPrepareGroundDrawn(struct Scene3dView *view) {
#if defined(WINBOLO_SCENE3D)
  if (view == NULL || !scene3dPrepRunning(&gPrep) ||
      gPrep.step != SCENE3D_PREP_GROUND) {
    return;
  }
  /* Stretched by WINBOLO_DEBUG_3D_PREP_SLOW: the ground goes on being built
     and the step waits. */
  if (gPrepStepSeen == SCENE3D_PREP_GROUND &&
      !scene3dPrepSlowDone(SDL_GetTicks() - gPrepStepSinceMs, gPrepSlowMs)) {
    return;
  }
  scene3dPrepGroundFrame(&gPrep, (int)scene3dViewChunkBuilds(view),
                         scene3dViewChunksWaiting(view));
  if (!scene3dPrepRunning(&gPrep)) {
    scene3dPrepEnded("went: the view is ready");
  }
#else
  (void)view;
#endif
}

#if defined(WINBOLO_SCENE3D)
/* A picture file (PNG or JPEG) as a texture on the window's renderer, or
   NULL. Closes io; NULL in gives NULL back. */
static SDL_Texture *scene3dPrepPicture(SDL_IOStream *io) {
  SDL_Texture *tex = NULL;
  if (io == NULL) return NULL;
  Sint64 size = SDL_GetIOSize(io);
  unsigned char *buf = size > 0 ? (unsigned char *)SDL_malloc((size_t)size)
                                : NULL;
  if (buf == NULL) {
    SDL_CloseIO(io);
    return NULL;
  }
  size_t got = SDL_ReadIO(io, buf, (size_t)size);
  SDL_CloseIO(io);
  int w = 0, h = 0, channels = 0;
  unsigned char *pixels =
      got == (size_t)size
          ? stbi_load_from_memory(buf, (int)size, &w, &h, &channels, 4)
          : NULL;
  SDL_free(buf);
  if (pixels == NULL) return NULL;
  SDL_Surface *surf =
      SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4);
  if (surf != NULL) {
    tex = SDL_CreateTextureFromSurface(gRenderer, surf);
    SDL_DestroySurface(surf);
  }
  stbi_image_free(pixels);
  return tex;
}
#endif

SDL_Texture *sdl3DrawScene3dPrepareLogo(void) {
#if defined(WINBOLO_SCENE3D)
  if (gPrepLogo != NULL || gPrepLogoTried || gRenderer == NULL) {
    return gPrepLogo;
  }
  gPrepLogoTried = TRUE;
  /* The main menu's logo, found the way the menu finds it, or beside the
     program as the start's loading screen finds it. */
  SDL_IOStream *io = SDL_IOFromFile("smalllogo-transparent.png", "rb");
  if (io == NULL) io = SDL_IOFromFile("data/smalllogo-transparent.png", "rb");
  if (io == NULL && SDL_GetBasePath() != NULL) {
    char path[1024];
    SDL_snprintf(path, sizeof path, "%ssmalllogo-transparent.png",
                 SDL_GetBasePath());
    io = SDL_IOFromFile(path, "rb");
  }
  gPrepLogo = scene3dPrepPicture(io);
  return gPrepLogo;
#else
  return NULL;
#endif
}

SDL_Texture *sdl3DrawScene3dPrepareSplash(void) {
#if defined(WINBOLO_SCENE3D)
  if (gPrepSplash != NULL || gPrepSplashTried || gRenderer == NULL) {
    return gPrepSplash;
  }
  gPrepSplashTried = TRUE;
  /* data/splash beside the program, or under the folder it was started
     in. */
  char dir[1024];
  char **names = NULL;
  int count = 0;
  const char *base = SDL_GetBasePath();
  if (base != NULL) {
    SDL_snprintf(dir, sizeof dir, "%sdata/splash", base);
    names = SDL_GlobDirectory(dir, "*.jpg", SDL_GLOB_CASEINSENSITIVE, &count);
  }
  if (names == NULL || count < 1) {
    SDL_free(names);
    SDL_strlcpy(dir, "data/splash", sizeof dir);
    names = SDL_GlobDirectory(dir, "*.jpg", SDL_GLOB_CASEINSENSITIVE, &count);
  }
  if (names != NULL && count > 0) {
    char path[1280];
    SDL_snprintf(path, sizeof path, "%s/%s", dir, names[SDL_rand(count)]);
    gPrepSplash = scene3dPrepPicture(SDL_IOFromFile(path, "rb"));
    if (gPrepSplash != NULL) {
      SDL_SetTextureScaleMode(gPrepSplash, SDL_SCALEMODE_LINEAR);
    }
  }
  SDL_free(names);
  return gPrepSplash;
#else
  return NULL;
#endif
}

#if defined(WINBOLO_SCENE3D)

/* How damaged the tanks the 3D view draws are, for the smoke from them and
   the hits shown on them: the player's own tank alone, from its own armour,
   while it lives. The setting turns only the smoke off. The server sends a
   client no other tank's armour, and none is ever given here whatever the
   client holds: the view must tell the player nothing of anyone else's
   tank. */
static void scene3dFeedDamage(void) {
  float damage[MAX_TANKS];
  int own = SDL_GetAtomicInt(&gOwnArmour) - 1;
  int me = -1;
  if (own >= 0 &&
      overviewSnapshotTankAlive(gOverviewSnapshot)) {
    me = overviewSnapshotMyPlayerNum(gOverviewSnapshot);
  }
  scene3dDamageOwnTank(damage, me, own >> 8, own & 0xFF);
  scene3dViewSetPlayerDamage(gScene3dView, damage, MAX_TANKS);
  scene3dViewSetHurtSmoke(gScene3dView, gameFrontView3dTankSmoke);
}

/* The dead bases someone holds, whose flags the 3D view lowers: what the
   base status already shows every player with its cross. */
static void scene3dFeedDeadBases(void) {
  uint8_t squares[MAX_BASES][2];
  int n = 0;
  int count = overviewSnapshotItemLabelCount(gOverviewSnapshot);
  const OverviewItemLabel *labels =
      overviewSnapshotItemLabels(gOverviewSnapshot);
  for (int i = 0; labels != NULL && i < count && n < MAX_BASES; i++) {
    if (!labels[i].isBase || !labels[i].dead) continue;
    squares[n][0] = labels[i].mapX;
    squares[n][1] = labels[i].mapY;
    n++;
  }
  scene3dViewSetDeadBases(gScene3dView, (const uint8_t (*)[2])squares, n);
}

/* What each player's tank flies on its aerial in the 3D view, as last given
   to the view it was given to: "" nothing (the pennant), "+" a bot's chip
   as an ally's, "-" as an enemy's, or a country's two letters. */
static Scene3dView *gScene3dPicturesView = NULL;
static char gScene3dPicture[MAX_TANKS][3];

/* The picture each player's tank flies: the bot chip for a bot, in the
   colour the tank label shows it in, and the country's flag for a player
   whose country is known. A player whose country is not known keeps the
   pennant in their tank's colour, as every tank does with the Flags on
   tanks setting off. Made only when what a player flies
   changes; one that cannot be made leaves the pennant until it changes
   again. */
static void scene3dFeedTankPictures(void) {
  static uint8_t picture[SCENE3D_TANK_PICTURE_W * SCENE3D_TANK_PICTURE_H * 4];
  static uint8_t drawn[SCENE3D_TANK_PICTURE_W * SCENE3D_TANK_PICTURE_H * 4];
  static const uint8_t backing[3] = {SCENE3D_PAL_TANK_FLAG_BACKING};
  if (gScene3dPicturesView != gScene3dView) {
    /* A new view has none. */
    SDL_memset(gScene3dPicture, 0, sizeof gScene3dPicture);
    gScene3dPicturesView = gScene3dView;
  }
  for (int i = 0; i < MAX_TANKS; i++) {
    char want[3] = "";
    if (!gameFrontView3dTankFlags) {
      /* The setting is off: every tank flies its pennant. */
    } else if (sdl3ImguiPlayerIsBot((unsigned char)i)) {
      want[0] = sdl3ImguiPlayerIsAlly((unsigned char)i) ? '+' : '-';
      want[1] = '\0';
    } else {
      sdl3ImguiPlayerCountry((unsigned char)i, want);
    }
    if (SDL_strcmp(want, gScene3dPicture[i]) == 0) continue;
    SDL_memcpy(gScene3dPicture[i], want, sizeof want);
    bool made = false;
    if (want[0] == '+' || want[0] == '-') {
      /* The tank label's chip, drawn as tall as the flag. */
      SDL_Surface *chip = sdl3ImguiCreateBotIconSurface(
          want[0] == '+', SCENE3D_TANK_PICTURE_H);
      made = chip != NULL && chip->format == SDL_PIXELFORMAT_RGBA32 &&
             scene3dTankPictureCompose((const uint8_t *)chip->pixels, chip->w,
                                       chip->h, chip->pitch, backing, picture);
      SDL_DestroySurface(chip);
    } else if (want[0] != '\0') {
      made = flagsRasterize(want, SCENE3D_TANK_PICTURE_W,
                            SCENE3D_TANK_PICTURE_H, drawn) &&
             scene3dTankPictureCompose(drawn, SCENE3D_TANK_PICTURE_W,
                                       SCENE3D_TANK_PICTURE_H,
                                       SCENE3D_TANK_PICTURE_W * 4, backing,
                                       picture);
    }
    scene3dViewSetTankPicture(gScene3dView, i, made ? picture : NULL);
  }
}

/* The 3D view puts off the game's blackout after the player's own tank dies
   by deep sea, a shell or a mine (scene3d_death_hold.h): the drowning hull is
   seen going under, and a tank that blows up breaking in two, its fireball
   going off and its top half coming down. The black fades in from
   SCENE3D_DEATH_HOLD_TICKS of the wait left, 3 seconds after the death with
   the stock wait, over a scene still drawn. Counted on the wait left, so the
   respawn comes no later for it. */
SDL_COMPILE_TIME_ASSERT(deathHoldAfterDrown,
                        SCENE3D_DEATH_HOLD_TICKS <= STATIC_ON_TICKS_DEEPSEA);
SDL_COMPILE_TIME_ASSERT(deathHoldAfterShell,
                        SCENE3D_DEATH_HOLD_TICKS <= STATIC_ON_TICKS);
SDL_COMPILE_TIME_ASSERT(deathBlackBeforeEnd,
                        SCENE3D_DEATH_HOLD_TICKS -
                                SCENE3D_DEATH_FADE_MS * GAME_NUMGAMETICKS_SEC /
                                    1000 >
                            0);

/* The 3D view's hold of the player's own death, stepped by
   scene3dTakeDeath. */
static Scene3dDeathHold gScene3dDeathHold;

/* Reads the player's own death for the 3D view, while the lock the snapshot
   was filled under is held. The game's blackout says the tank is in its slot,
   so the wait and the cause can be read.
   The game says the tank was lost to deep sea only when its own explosion
   slides into the sea; a tank driven into the sea is drowned by the game's
   server and this client is told only that it died, so the 3D view drawing
   it going down in deep sea with no boat under it (scene3dViewSelfSank)
   counts as well. */
static void scene3dTakeDeath(ClientSim *cs) {
  bool black = overviewSnapshotBlackout(gOverviewSnapshot);
  bool sank = black && !gScene3dDeathHold.wasBlack && gScene3dOn &&
              scene3dViewSelfSank(gScene3dView);
  scene3dDeathHoldStep(&gScene3dDeathHold, black,
                       black ? clientSimGetMyTankLastDeath(cs) : 0, sank,
                       black ? clientSimGetMyTankDeathWait(cs) : 0,
                       GAME_NUMGAMETICKS_SEC);
}

/* Whether the 3D view's black is over its picture: the game's blackout, put
   off while a held death is shown. */
static bool scene3dDeathBlack(void) {
  return scene3dDeathHoldBlack(&gScene3dDeathHold,
                               overviewSnapshotBlackout(gOverviewSnapshot));
}

/* Whether the 3D scene is left undrawn for a death: once its black is over
   the picture, except while that black is still fading in after a held
   death. */
static bool scene3dDeathSceneOff(void) {
  return scene3dDeathHoldSceneOff(&gScene3dDeathHold,
                                  overviewSnapshotBlackout(gOverviewSnapshot));
}

/* Draws the 3D scene for the prepared snapshot and returns the picture, or
   NULL when the view cannot be made. */
static void scene3dDestroyView(void);

/* Waits for the thread making pipelines for another sample count, asked to
   stop first where stop is set. */
static void scene3dRemakeJoin(bool stop) {
  if (gRemakeMaker.thread == NULL) return;
  if (stop) SDL_SetAtomicInt(&gRemakeMaker.stop, 1);
  SDL_WaitThread(gRemakeMaker.thread, NULL);
  gRemakeMaker.thread = NULL;
}

/* Whether the view may be made again for `samples` samples a pixel now
   without this thread waiting for their pipelines: true once they are made.
   Until then they are made on a thread of its own, one count at a time,
   and false; a count they could not be made for is remembered in
   gScene3dSamplesFailed. Where no thread can be had, true: they are made
   with the view, on this thread. */
static bool scene3dRemakeReady(int samples) {
  if (scene3dViewDeviceReady(gGpuDevice, samples)) {
    scene3dRemakeJoin(false);
    return true;
  }
  if (gRemakeMaker.thread != NULL) {
    if (SDL_GetAtomicInt(&gRemakeMaker.result) == PREP_MAKER_UNDER_WAY) {
      return false;
    }
    int made = gRemakeMaker.samples;
    bool ok = SDL_GetAtomicInt(&gRemakeMaker.result) == PREP_MAKER_MADE;
    scene3dRemakeJoin(false);
    if (made == samples) {
      if (!ok) {
        WB_LOG_WARN(WB_LOG_CAT_GUI,
                    "the 3D view's pipelines for %d samples a pixel could not "
                    "be made; the view stays at %d",
                    samples, scene3dViewSamplesAsked(gScene3dView));
        gScene3dSamplesFailed = samples;
        return false;
      }
      /* Made, but not held for the device: the view's own making makes
         them again. */
      return true;
    }
  }
  SDL_zero(gRemakeMaker);
  gRemakeMaker.device = gGpuDevice;
  gRemakeMaker.samples = samples;
  gRemakeMaker.thread = SDL_CreateThread(scene3dPrepMakerMain,
                                         "3D view pipelines", &gRemakeMaker);
  if (gRemakeMaker.thread == NULL) return true;
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "3D view: the pipelines for %d samples a pixel being made on "
               "their own thread; the view stays at %d until they are",
               samples, scene3dViewSamplesAsked(gScene3dView));
  return false;
}

static SDL_Texture *scene3dFrame(int w, int h) {
  Scene3dDetail detail;
  gameFrontView3dDetailInEffect(&detail);
  if (detail.samples != gScene3dSamplesFailed) {
    /* The quality asks for another count: a failed one is tried again
       once it is asked for afresh. */
    gScene3dSamplesFailed = 0;
  }
  if (gScene3dView != NULL &&
      scene3dViewSamplesAsked(gScene3dView) != detail.samples &&
      detail.samples != gScene3dSamplesFailed &&
      scene3dRemakeReady(detail.samples)) {
    /* The anti-aliasing is fixed when the view is made: another setting
       makes it again on pipelines made meanwhile, with the camera where it
       was and the world's time going on from where it stood. Where the new
       count cannot be made the view is made again at the count it had. */
    Scene3dViewKept kept;
    int had = scene3dViewSamplesAsked(gScene3dView);
    scene3dViewKeep(gScene3dView, &kept);
    scene3dDestroyView();
    gScene3dView = scene3dViewCreateSamples(gGpuDevice, gRenderer,
                                            detail.samples);
    if (gScene3dView == NULL) {
      WB_LOG_WARN(WB_LOG_CAT_GUI,
                  "the 3D view could not be made for %d samples a pixel; "
                  "it stays at %d",
                  detail.samples, had);
      gScene3dSamplesFailed = detail.samples;
      gScene3dView = scene3dViewCreateSamples(gGpuDevice, gRenderer, had);
    }
    gScene3dWorks = gScene3dView != NULL;
    gScene3dHaveTiles = FALSE;
    scene3dSkinHostForget(&gScene3dSkin);
    gScene3dLastNs = 0;
    if (gScene3dView != NULL) scene3dViewCarryOn(gScene3dView, &kept);
  }
  if (gScene3dView == NULL && (!gScene3dTried || gScene3dWorks)) {
    scene3dMakeView();
  }
  if (gScene3dView == NULL) {
    /* It cannot be made on this device: the view goes off, and the client
       takes its frame down when it next asks whether the view is available. */
    gScene3dOn = FALSE;
    gScene3dFlat = FALSE;
    return NULL;
  }
  scene3dSyncTiles();
  Uint64 now = SDL_GetTicksNS();
  float dt = (gScene3dLastNs == 0) ? 0.0f
                                   : (float)(now - gScene3dLastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  gScene3dLastNs = now;
  /* Photo mode's camera has its own slide and zoom, and leaves the player's
     settings as they were. */
  const bool photoCam = gScene3dPhoto.on && gScene3dPhoto.camera;
  if (photoCam) {
    scene3dViewSetSlide(gScene3dView, gScene3dPhoto.slide);
    scene3dViewSetZoom(gScene3dView, gScene3dPhoto.zoom);
  } else {
    /* The player's own slide and zoom, or the straight down key's camera
       while it is on or easing back (scene3d_overhead.h). */
    float slide = 0.0f, zoom = 1.0f;
    scene3dOverheadShown(&gScene3dOverhead, gameFrontView3dSlide,
                         gameFrontView3dZoom, &slide, &zoom);
    scene3dViewSetSlide(gScene3dView, slide);
    scene3dViewSetZoom(gScene3dView, zoom);
  }
  /* No ring on the ground under the player's own tank: the camera is on it
     already. */
  scene3dViewSetMarkedPlayer(gScene3dView, SCENE3D_VIEW_MARK_NONE);
  /* The Edit menu's Label Own Tank setting, which the classic view's own
     label follows too (winbolo.c). */
  extern bool labelSelf;
  scene3dViewSetLabelSelf(gScene3dView, labelSelf);
  /* The Pillbox Labels and Base Labels settings, which put the same numbers
     in the status panel. */
  extern bool showPillLabels;
  extern bool showBaseLabels;
  scene3dViewSetNumberLabels(gScene3dView, showPillLabels, showBaseLabels);
  scene3dViewSetGroundTiles(gScene3dView, gameFrontView3dTiles);
  /* The quality's values, or Custom's, with the player's own tank motion and
     camera shake at every quality. */
  scene3dViewSetQuality(gScene3dView,
                        gameFrontView3dQuality < VIEW3D_QUALITY_CUSTOM
                            ? gameFrontView3dQuality
                            : SCENE3D_VIEW_QUALITY_HIGH);
  scene3dViewSetDetail(gScene3dView, &detail);
  scene3dViewSetWind(gScene3dView, gameFrontView3dWind);
  /* Hull Follows Travel: a tank travels along its sixteenth of a turn, but
     along its exact facing under free steering, where hull and aim agree. */
  scene3dViewSetHullFollows(gScene3dView,
                            gameFrontView3dHullFollows && !gScene3dFreeSteering);
  const bool markers = !gScene3dPhoto.on || gScene3dPhoto.markers;
  scene3dViewSetBaseBeams(gScene3dView,
                          gameFrontView3dHudBaseBeams && markers);
  /* The skin's Grid=On or Off overrules the player's setting; photo mode
     with its markers hidden leaves the grid out whatever either says. */
  scene3dViewSetGrid(gScene3dView,
                     markers && scene3dViewSkinGrid(gScene3dView,
                                                    gameFrontView3dGrid));
  /* Drawn as the 2D view, the gunsight is the classic view's own crosshair,
     drawn over the picture with the other marks. */
  scene3dViewSetGunsightShown(gScene3dView, markers && !gFlatFrameOn);
  scene3dViewSetShake(gScene3dView, gameFrontView3dShake);
  if (photoCam) {
    /* Turned by the player alone, at once, and straight down at the top. */
    scene3dViewSetCameraTopDown(gScene3dView, FALSE);
    scene3dViewSetCameraTopPitch(gScene3dView, SCENE3D_CAM_TOP_PITCH);
    scene3dViewSetCameraTurnTime(gScene3dView, 0.0f);
    scene3dViewSetCameraHeadingMode(gScene3dView, SCENE3D_CAM_HEADING_FOLLOW);
  } else {
    scene3dViewSetCameraTopDown(
        gScene3dView, scene3dOverheadStraightDown(&gScene3dOverhead,
                                                  gameFrontView3dTopDown));
    scene3dViewSetCameraTopPitch(gScene3dView, gameFrontView3dTopAngle);
    scene3dViewSetCameraTurnTime(gScene3dView, gameFrontView3dTurnTime);
    SDL_COMPILE_TIME_ASSERT(camHeadingFollow, VIEW3D_CAM_HEADING_FOLLOW ==
                                                  SCENE3D_CAM_HEADING_FOLLOW);
    SDL_COMPILE_TIME_ASSERT(camHeadingBubble, VIEW3D_CAM_HEADING_BUBBLE ==
                                                  SCENE3D_CAM_HEADING_BUBBLE);
    SDL_COMPILE_TIME_ASSERT(camHeadingCount, VIEW3D_CAM_HEADING_COUNT ==
                                                 SCENE3D_CAM_HEADING_COUNT);
    scene3dViewSetCameraHeadingMode(gScene3dView, gameFrontView3dCamHeading);
  }
  scene3dViewSetClouds(gScene3dView, gameFrontView3dClouds);
  scene3dViewSetCloudsOverhead(gScene3dView, gameFrontView3dCloudsOverhead);
  {
    /* Ground out of sight and the focus blur, the settings' percents as the
       view's parts of one. Each VIEW3D_FOCUS_* is its SCENE3D_FOCUS_*. */
    SDL_COMPILE_TIME_ASSERT(focusBuiltIn,
                            VIEW3D_FOCUS_BUILT_IN == SCENE3D_FOCUS_BUILT_IN);
    SDL_COMPILE_TIME_ASSERT(focusOff, VIEW3D_FOCUS_OFF == SCENE3D_FOCUS_OFF);
    SDL_COMPILE_TIME_ASSERT(focusDepth,
                            VIEW3D_FOCUS_DEPTH == SCENE3D_FOCUS_DEPTH);
    SDL_COMPILE_TIME_ASSERT(focusBand, VIEW3D_FOCUS_BAND == SCENE3D_FOCUS_BAND);
    SDL_COMPILE_TIME_ASSERT(focusClose,
                            VIEW3D_FOCUS_CLOSE == SCENE3D_FOCUS_CLOSE);
    SDL_COMPILE_TIME_ASSERT(focusKinds,
                            VIEW3D_FOCUS_KINDS == SCENE3D_FOCUS_KINDS);
    Scene3dViewBlurs blurs;
    /* Always the player's own; a skin only recommends blurs. */
    blurs.sightDim = (float)gameFrontView3dSightDim / 100.0f;
    blurs.sightBlur = (float)gameFrontView3dSightBlur / 100.0f;
    blurs.sightLine = gameFrontView3dSightLine;
    blurs.focusBlur = (uint32_t)gameFrontView3dFocusBlur;
    blurs.focusStrength = (float)gameFrontView3dFocusStrength / 100.0f;
    scene3dViewSetBlurs(gScene3dView, &blurs);
  }
  scene3dFeedDamage();
  scene3dFeedDeadBases();
  scene3dFeedTankPictures();
  if (gScene3dPhoto.on || gFlatFrameOn) {
    /* Drawn as the 2D view, the square under the pointer is the classic
       view's own build cursor, drawn over the picture with the marks. */
    scene3dViewSetHoverSquare(gScene3dView, -1, -1);
  } else {
    scene3dViewSetHoverSquare(gScene3dView, gScene3dHoverX, gScene3dHoverY);
  }
  scene3dViewSetHoverFaint(gScene3dView, gScene3dHoverFaint);
  scene3dViewSetPaused(gScene3dView, gScene3dPaused);
  /* Kept to the classic view's squares under Classic Mode and an overview
     window of None, whatever the quality and the camera. */
  scene3dViewSetWindow(gScene3dView, &gScene3dWindow, kScene3dWindowColour);
  /* Drawn as the 2D view, framed on the squares it shows. */
  scene3dViewSetFlat(gScene3dView, gFlatFrameOn, gFlatFrameX, gFlatFrameY,
                     gFlatFrameTall);
  SDL_Texture *scene =
      scene3dViewRender(gScene3dView, gOverviewSnapshot,
                        gScene3dDeathHold.shown || gScene3dDeathHold.fading,
                        w, h, dt);
  if (scene == NULL && scene3dViewLost(gScene3dView)) {
    /* The GPU device is lost: the view goes as one that cannot be made
       here, and the classic view takes over with the same notice. */
    WB_LOG_WARN(WB_LOG_CAT_GUI, "the 3D view's GPU device was lost; the "
                "classic view is used");
    scene3dDestroyView();
    if (scene3dPrepRunning(&gPrep)) scene3dPrepCannot(true);
    gScene3dTried = TRUE;
    gScene3dWorks = FALSE;
    gScene3dOn = FALSE;
    gScene3dFlat = FALSE;
    return NULL;
  }
  /* The loading screen waits for the view's first ground. */
  sdl3DrawScene3dPrepareGroundDrawn(gScene3dView);
  if (gPrepPressNs != 0 && !scene3dPrepRunning(&gPrep)) {
    /* The first 3D frame after the press that started the preparation (or
       pressed again for it), and how long of that the window was not in
       3D: under the bar the 2D game was up and playable all that time. */
    Uint64 now = SDL_GetTicksNS();
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 "3D view: the first 3D frame drawn %.1f ms after the press; "
                 "%s for %.1f ms of it",
                 (double)(now - gPrepPressNs) / 1.0e6,
                 gPrep.show == SCENE3D_PREP_SHOW_BAR
                     ? "the 2D view stayed up and playable under the bar"
                     : "the loading screen was up",
                 (double)((gPrepReadyNs > gPrepPressNs ? gPrepReadyNs : now) -
                          gPrepPressNs) / 1.0e6);
    gPrepPressNs = 0;
  }
  return scene;
}

/* Saves the scene just drawn, before any panel goes over it, to the path a
   picture was asked for at: copied through a texture the renderer can read
   back, and written without the scene's alpha. */
static void scene3dSavePicture(SDL_Texture *scene, int w, int h) {
  bool saved = FALSE;
  SDL_Texture *copy = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_RGBA32,
                                        SDL_TEXTUREACCESS_TARGET, w, h);
  if (copy != NULL) {
    SDL_Texture *before = SDL_GetRenderTarget(gRenderer);
    if (SDL_SetRenderTarget(gRenderer, copy)) {
      SDL_SetTextureBlendMode(scene, SDL_BLENDMODE_NONE);
      SDL_RenderTexture(gRenderer, scene, NULL, NULL);
      SDL_Surface *pixels = SDL_RenderReadPixels(gRenderer, NULL);
      SDL_Surface *opaque = pixels == NULL ? NULL
          : SDL_ConvertSurface(pixels, SDL_PIXELFORMAT_RGB24);
      if (opaque != NULL) {
        saved = SDL_SavePNG(opaque, gScene3dPicturePath);
        SDL_DestroySurface(opaque);
      }
      SDL_DestroySurface(pixels);
    }
    SDL_SetRenderTarget(gRenderer, before);
    SDL_DestroyTexture(copy);
  }
  gScene3dPicturePath[0] = '\0';
  gScene3dPictureResult = saved ? 1 : -1;
}

/* A photo mode picture on its way to its file, owned by the thread that
   writes it. */
typedef struct Scene3dShotWrite {
  uint8_t *rgba;
  int      w, h;
  char     path[FILENAME_MAX];
} Scene3dShotWrite;

static int SDLCALL scene3dShotWriteThread(void *data) {
  Scene3dShotWrite *job = data;
  bool saved = FALSE;
  SDL_Surface *rgba = SDL_CreateSurfaceFrom(job->w, job->h,
                                            SDL_PIXELFORMAT_RGBA32, job->rgba,
                                            job->w * 4);
  /* Without the scene's alpha, as the menu's pictures are written. */
  SDL_Surface *opaque = rgba != NULL
                            ? SDL_ConvertSurface(rgba, SDL_PIXELFORMAT_RGB24)
                            : NULL;
  if (opaque != NULL) {
    saved = SDL_SavePNG(opaque, job->path);
    if (!saved) {
      SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                  "photo mode: could not write %s: %s", job->path,
                  SDL_GetError());
    }
    SDL_DestroySurface(opaque);
  }
  SDL_DestroySurface(rgba);
  SDL_free(job->rgba);
  SDL_free(job);
  SDL_SetAtomicInt(&gScene3dShotResult, saved ? 1 : -1);
  SDL_SetAtomicInt(&gScene3dShotWriting, 0);
  return 0;
}

/* Waits for the thread writing a picture, if there is one, to end. */
static void scene3dPhotoShotWaitWritten(void) {
  if (gScene3dShotThread != NULL) {
    SDL_WaitThread(gScene3dShotThread, NULL);
    gScene3dShotThread = NULL;
  }
}

/* Starts the picture asked for from the scene just drawn, and moves one
   already on its way along: once the GPU has copied it out, it is handed to
   a thread to be written. Called once a frame. */
static void scene3dPhotoShotStep(bool drawn) {
  if (gScene3dView == NULL) return;
  if (gScene3dShotWanted && drawn && gScene3dShot == NULL) {
    gScene3dShotWanted = FALSE;
    gScene3dShot = scene3dViewShotStart(gScene3dView);
    if (gScene3dShot == NULL) {
      SDL_SetAtomicInt(&gScene3dShotResult, -1);
    }
    return;
  }
  if (gScene3dShot == NULL) return;
  uint8_t *rgba = NULL;
  int w = 0, h = 0;
  int done = scene3dViewShotPoll(gScene3dView, gScene3dShot, &rgba, &w, &h);
  if (done == 0) return;
  scene3dViewShotDrop(gScene3dView, gScene3dShot);
  gScene3dShot = NULL;
  Scene3dShotWrite *job = done > 0 ? SDL_calloc(1, sizeof *job) : NULL;
  if (job == NULL) {
    SDL_free(rgba);
    SDL_SetAtomicInt(&gScene3dShotResult, -1);
    return;
  }
  job->rgba = rgba;
  job->w = w;
  job->h = h;
  SDL_strlcpy(job->path, gScene3dShotPath, sizeof(job->path));
  /* The last picture's thread has finished its writing by now (no new
     picture is taken while one is being written), so this does not wait. */
  scene3dPhotoShotWaitWritten();
  SDL_SetAtomicInt(&gScene3dShotWriting, 1);
  gScene3dShotThread =
      SDL_CreateThread(scene3dShotWriteThread, "photo-write", job);
  if (gScene3dShotThread == NULL) {
    /* No thread to be had: written here, once. */
    scene3dShotWriteThread(job);
  }
}

/* A picture still on its way from the GPU goes with its view. */
static void scene3dPhotoShotForget(void) {
  if (gScene3dShot != NULL) {
    scene3dViewShotDrop(gScene3dView, gScene3dShot);
    gScene3dShot = NULL;
    SDL_SetAtomicInt(&gScene3dShotResult, -1);
  }
  gScene3dShotWanted = FALSE;
}

/* Smart pings over the 3D picture, which has been blitted to dest: each one
   the same world marker the classic view and the full screen map draw
   (pingMarkerDraw), with its icon, blink, arrival ring and the sender's
   name, standing upright on the middle of its square. Drawn over the
   finished picture, so over the tanks too, but under the HUD panels and the
   ImGui overlay; a ping whose square is behind the camera has no point here
   and is left to the edge marker (ping_overlay.cpp). Its size is the
   square's own in the picture, held to a range (pingScene3dMarkerPx) so it
   neither vanishes in the distance nor fills the screen up close. */
static void scene3dDrawPings(const SDL_FRect *dest) {
  const ClientPing *pings = overviewSnapshotPings(gOverviewSnapshot);
  int count = overviewSnapshotPingCount(gOverviewSnapshot);
  Uint32 nowMs = (Uint32)SDL_GetTicks();
  float classicPx = (float)(TILE_SIZE_X * (gZoomFactor > 0 ? gZoomFactor : 1));
  float margin = classicPx * PING_SCENE3D_MARKER_MAX_SQUARES;
  if (pings == NULL || count <= 0 || gScene3dView == NULL) return;
  /* Nothing of the world is drawn while the player waits to come back. */
  if (scene3dDeathSceneOff()) return;
  for (int i = 0; i < count; i++) {
    Uint32 ageMs = nowMs - pings[i].recvMs;
    float  mapX  = (float)(pings[i].worldX >> 8) + 0.5f;
    float  mapY  = (float)(pings[i].worldY >> 8) + 0.5f;
    float  sx = 0.0f, sy = 0.0f;
    /* Expiry only: pingMarkerDraw decides the blink and the name's fade, as
       it does for the other views. */
    if (nowMs < pings[i].recvMs || pingDisplayAlpha((int)ageMs) <= 0.0f) continue;
    if (!scene3dViewProject(gScene3dView, mapX, mapY, 0.0f, &sx, &sy)) continue;
    if (sx < -margin || sy < -margin || sx > dest->w + margin ||
        sy > dest->h + margin) {
      continue;
    }
    /* The square's two widths across the picture, through its middle. */
    float lens[2] = { 0.0f, 0.0f };
    for (int axis = 0; axis < 2; axis++) {
      float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
      float ox = axis == 0 ? 0.5f : 0.0f, oy = axis == 0 ? 0.0f : 0.5f;
      if (scene3dViewProject(gScene3dView, mapX - ox, mapY - oy, 0.0f, &ax, &ay) &&
          scene3dViewProject(gScene3dView, mapX + ox, mapY + oy, 0.0f, &bx, &by)) {
        lens[axis] = SDL_sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
      }
    }
    float size = pingScene3dMarkerPx(lens[0], lens[1], classicPx);
    /* The name as the classic view sets it: the tank labels' face, opened
       for this window's zoom, through the classic view's own name cache. */
    PingMarkerLabel label;
    label.cache = sdl3DrawGetPingNameCache();
    label.font  = sdl3DrawGetMessageFont();
    label.name  = pings[i].senderName;
    label.slot  = pings[i].sender;
    label.scale = 1.0f;
    pingMarkerDraw(gRenderer, pings[i].kind, dest->x + sx, dest->y + sy, size,
                   size, ageMs, &label);
  }
}

/* The 3D view's projection, in the form scnMarkerGroundPlace takes: the ground
   under a point of the map, on the picture. */
static bool scene3dProjectGround(const void *ctx, float mapX, float mapY,
                                 float *sx, float *sy) {
  return scene3dViewProject((const Scene3dView *)ctx, mapX, mapY, 0.0f, sx, sy);
}

/* A scenario's map markers over the 3D picture, which has been blitted to
   dest, beside the pings and on their terms: drawn over the finished
   picture, so over the tanks and the hills too, under the HUD panels and the
   ImGui overlay, and not while the player waits to come back. The markers
   are the ones the full screen map draws, out of the same snapshot, and a
   follow marker rides the tank of its slot in the snapshot's tank list,
   which is the list this view draws its tanks from: a slot with no tank in
   it draws nothing. The square is outlined where it lies on the ground, with
   the pointer upright above it (scnMarkerDrawGround); a square with a corner
   at or behind the camera is left out, as a ping there is. */
static void scene3dDrawScnMarkers(const SDL_FRect *dest) {
  const ClientScnMarker *ml = overviewSnapshotScnMarkers(gOverviewSnapshot);
  const screenTanks *tks =
      (const screenTanks *)overviewSnapshotTanks(gOverviewSnapshot);
  Uint32 nowMs = (Uint32)SDL_GetTicks();
  float classicPx = (float)(TILE_SIZE_X * (gZoomFactor > 0 ? gZoomFactor : 1));
  SDL_Rect clip, oldClip;
  bool hadClip;
  if (ml == NULL || gScene3dView == NULL) return;
  if (scene3dDeathSceneOff()) return;
  hadClip = SDL_RenderClipEnabled(gRenderer);
  SDL_GetRenderClipRect(gRenderer, &oldClip);
  clip.x = (int)dest->x;
  clip.y = (int)dest->y;
  clip.w = (int)dest->w;
  clip.h = (int)dest->h;
  SDL_SetRenderClipRect(gRenderer, &clip);
  for (int i = 0; i < SCN_MARKERS_MAX; i++) {
    uint8_t sqX = 0, sqY = 0;
    ScnMarkerGround g;
    if (!ml[i].active) continue;
    if (ml[i].kind == SCN_MARKER_KIND_FOLLOW) {
      if (!scnMarkerTankSquare(tks, ml[i].slot, &sqX, &sqY)) continue;
    } else {
      sqX = ml[i].x;
      sqY = ml[i].y;
    }
    if (!scnMarkerGroundPlace(scene3dProjectGround, gScene3dView, sqX, sqY,
                              dest->w, dest->h, classicPx, &g)) {
      continue;
    }
    for (int c = 0; c < 4; c++) {
      g.corner[c][0] += dest->x;
      g.corner[c][1] += dest->y;
    }
    g.pointerX += dest->x;
    g.topY     += dest->y;
    scnMarkerDrawGround(gRenderer, ml[i].colour, &g, (unsigned int)nowMs);
  }
  SDL_SetRenderClipRect(gRenderer, hadClip ? &oldClip : NULL);
}

/* The 3D scene is not drawn in the last part of a death, which leaves its
   picture the bare colour of the sky. The full screen map goes to black
   there, and so does this: over the same 700 ms, held until the tank is
   back. */
/* The smallest scale the 3D view takes the status panels at, where the
   full screen map stops at three quarters. Half is the least at which the
   digits and the bars' levels can still be told apart. */
#define SCENE3D_HUD_MIN_SCALE 0.5f

static void scene3dDrawDeathBlackout(const SDL_FRect *dest) {
  static Uint64 since = 0;
  Uint64 now = SDL_GetTicks();
  Uint8 alpha = 255;
  SDL_BlendMode was = SDL_BLENDMODE_NONE;

  if (!scene3dDeathBlack()) {
    since = 0;
    return;
  }
  if (since == 0) since = now;
  if (now - since < SCENE3D_DEATH_FADE_MS) {
    alpha = (Uint8)(255 * (now - since) / SCENE3D_DEATH_FADE_MS);
  }
  SDL_GetRenderDrawBlendMode(gRenderer, &was);
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, alpha);
  SDL_RenderFillRect(gRenderer, dest);
  SDL_SetRenderDrawBlendMode(gRenderer, was);
}

/* The yellow frame round the picture while an item view is on, as the full
   screen map draws it round its own (overviewItemBorderRuns): it says one is
   on, and the caption along the bottom says which. */
static void scene3dDrawItemViewBorder(const SDL_FRect *dest) {
  SDL_FRect runs[4];
  int n = overviewItemBorderRuns(dest->x, dest->y, (int)dest->w, (int)dest->h,
                                 runs);
  if (n == 0) return;
  SDL_SetRenderDrawColor(gRenderer, OVERVIEW_MARK_RED, OVERVIEW_MARK_GREEN,
                         OVERVIEW_MARK_BLUE, 255);
  SDL_RenderFillRects(gRenderer, runs, n);
}

/* The 3D view's own run of the respawn clock (overview_marks.h). */
static OverviewRespawnClock gScene3dRespawn;

/* The 3D view's projection of the ground, in the form scene3dMarksGroundRing
   takes. */
static bool scene3dMarksProjectGround(const void *ctx, float mapX, float mapY,
                                      float *sx, float *sy) {
  return scene3dViewProject((const Scene3dView *)ctx, mapX, mapY, 0.0f, sx, sy);
}

/* Points round a respawn ring or spotlight edge. */
#define SCENE3D_RESPAWN_POINTS 96

/* A band between two rings of points going round a middle on the picture,
   one alpha at the inner ring and another at the outer, as triangles in one
   colour: ringBandDraw's band, laid on the ground's rings rather than on
   circles. */
static void scene3dDrawRingBand(const float (*inner)[2], const float (*outer)[2],
                                int count, Uint8 red, Uint8 green, Uint8 blue,
                                Uint8 innerAlpha, Uint8 outerAlpha) {
  SDL_Vertex verts[SCENE3D_RESPAWN_POINTS * 2];
  int idx[SCENE3D_RESPAWN_POINTS * 6];
  SDL_FColor ci = { red / 255.0f, green / 255.0f, blue / 255.0f,
                    innerAlpha / 255.0f };
  SDL_FColor co = { red / 255.0f, green / 255.0f, blue / 255.0f,
                    outerAlpha / 255.0f };
  if (count < 3 || count > SCENE3D_RESPAWN_POINTS) return;
  for (int i = 0; i < count; i++) {
    verts[i * 2].position.x = inner[i][0];
    verts[i * 2].position.y = inner[i][1];
    verts[i * 2].color = ci;
    verts[i * 2 + 1].position.x = outer[i][0];
    verts[i * 2 + 1].position.y = outer[i][1];
    verts[i * 2 + 1].color = co;
    verts[i * 2].tex_coord.x = verts[i * 2].tex_coord.y = 0.0f;
    verts[i * 2 + 1].tex_coord.x = verts[i * 2 + 1].tex_coord.y = 0.0f;
    int j = (i + 1) % count;
    idx[i * 6 + 0] = i * 2;
    idx[i * 6 + 1] = i * 2 + 1;
    idx[i * 6 + 2] = j * 2 + 1;
    idx[i * 6 + 3] = i * 2;
    idx[i * 6 + 4] = j * 2 + 1;
    idx[i * 6 + 5] = j * 2;
  }
  SDL_RenderGeometry(gRenderer, NULL, verts, count * 2, idx, count * 6);
}

/* Each point of a ring moved `by` pixels along the line from (cx, cy)
   through it: out for more than 0, in for less. */
static void scene3dRingPush(const float (*in)[2], float (*out)[2], int count,
                            float cx, float cy, float by) {
  for (int i = 0; i < count; i++) {
    float dx = in[i][0] - cx, dy = in[i][1] - cy;
    float len = SDL_sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) {
      out[i][0] = in[i][0];
      out[i][1] = in[i][1];
      continue;
    }
    out[i][0] = in[i][0] + dx / len * by;
    out[i][1] = in[i][1] + dy / len * by;
  }
}

/* The full screen map's answer to a respawn over the 3D picture, which has
   been blitted to dest: on the frame the tank is back the picture goes dark
   but for a soft-edged disc round it, the light spreads, and a yellow ring
   closes onto the tank over the half second after (overview_marks.h). The
   disc and the ring lie on the ground round the tank, so a camera looking
   along the ground sees them as the ground's own circles; their sizes are
   the map's, in squares. Drawn under the HUD panels, which are not dimmed,
   as on the map. The clock is stepped on every frame the 3D picture is up;
   draw false steps it and draws nothing. */
static void scene3dDrawRespawn(const SDL_FRect *dest, bool draw) {
  Uint64 now = SDL_GetTicks();
  Uint64 elapsed = 0;
  float tankX = 0.0f, tankY = 0.0f;
  float cx = 0.0f, cy = 0.0f;
  overviewRespawnClockStep(&gScene3dRespawn,
                           overviewSnapshotTankAlive(gOverviewSnapshot), now);
  if (!overviewRespawnClockElapsed(&gScene3dRespawn, now, &elapsed) || !draw ||
      gScene3dView == NULL) {
    return;
  }
  /* The tank where the picture has it, which moves smoothly between the
     game's steps; the game's own position where the picture has none. Gone
     means there is nothing to mark. */
  if (!overviewSnapshotTankPos(gOverviewSnapshot, &tankX, &tankY)) return;
  {
    const Scene3dViewTank *tanks = scene3dViewTanks(gScene3dView);
    int n = scene3dViewTankCount(gScene3dView);
    for (int i = 0; tanks != NULL && i < n; i++) {
      if (tanks[i].relation == SCENE3D_VIEW_TANK_SELF) {
        tankX = tanks[i].mapX;
        tankY = tanks[i].mapY;
        break;
      }
    }
  }
  if (!scene3dViewProject(gScene3dView, tankX, tankY, 0.0f, &cx, &cy)) return;

  SDL_Rect clip, oldClip;
  bool hadClip = SDL_RenderClipEnabled(gRenderer);
  SDL_GetRenderClipRect(gRenderer, &oldClip);
  clip.x = (int)dest->x;
  clip.y = (int)dest->y;
  clip.w = (int)dest->w;
  clip.h = (int)dest->h;
  SDL_SetRenderClipRect(gRenderer, &clip);
  SDL_BlendMode was = SDL_BLENDMODE_NONE;
  SDL_GetRenderDrawBlendMode(gRenderer, &was);
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);

  static float hole[SCENE3D_RESPAWN_POINTS][2];
  static float edge[SCENE3D_RESPAWN_POINTS][2];
  static float outer[SCENE3D_RESPAWN_POINTS][2];
  const int count = SCENE3D_RESPAWN_POINTS;
  float ox = dest->x, oy = dest->y;
  float pcx = ox + cx, pcy = oy + cy;

  /* The dark first, so the ring is drawn into the light it leaves rather
     than through it: clear inside the disc, a band out to the full dim, and
     the full dim beyond it out past every corner of the picture. */
  Uint8 alpha = 0;
  float holeSq = 0.0f, featherSq = 0.0f;
  if (overviewRespawnDimAt(elapsed, &alpha, &holeSq, &featherSq) &&
      scene3dMarksGroundRing(scene3dMarksProjectGround, gScene3dView, tankX,
                             tankY, holeSq, count, hole) &&
      scene3dMarksGroundRing(scene3dMarksProjectGround, gScene3dView, tankX,
                             tankY, holeSq + featherSq, count, edge)) {
    float reach = (dest->w + dest->h) * 2.0f;
    for (int i = 0; i < count; i++) {
      hole[i][0] += ox; hole[i][1] += oy;
      edge[i][0] += ox; edge[i][1] += oy;
    }
    scene3dRingPush((const float (*)[2])edge, outer, count, pcx, pcy, reach);
    scene3dDrawRingBand((const float (*)[2])hole, (const float (*)[2])edge,
                        count, 0, 0, 0, 0, alpha);
    scene3dDrawRingBand((const float (*)[2])edge, (const float (*)[2])outer,
                        count, 0, 0, 0, alpha, alpha);
  }

  /* The close and the pulse, from the shared curve, at one alpha across a
     band the full screen map's weight wide, so it fades flat. */
  const RingAnim ring = overviewRespawnRingAnim();
  float radiusSq = OVERVIEW_RESPAWN_RING_END_SQ;
  float fade = 1.0f;
  ringAnimAt(&ring, elapsed, &radiusSq, &fade);
  Uint8 ringAlpha = (Uint8)(255.0f * fade);
  if (scene3dMarksGroundRing(scene3dMarksProjectGround, gScene3dView, tankX,
                             tankY, radiusSq, count, hole)) {
    for (int i = 0; i < count; i++) {
      hole[i][0] += ox; hole[i][1] += oy;
    }
    scene3dRingPush((const float (*)[2])hole, edge, count, pcx, pcy,
                    -OVERVIEW_RESPAWN_RING_WEIGHT * 0.5f);
    scene3dRingPush((const float (*)[2])hole, outer, count, pcx, pcy,
                    OVERVIEW_RESPAWN_RING_WEIGHT * 0.5f);
    scene3dDrawRingBand((const float (*)[2])edge, (const float (*)[2])outer,
                        count, OVERVIEW_MARK_RED, OVERVIEW_MARK_GREEN,
                        OVERVIEW_MARK_BLUE, ringAlpha, ringAlpha);
  }

  SDL_SetRenderDrawBlendMode(gRenderer, was);
  SDL_SetRenderClipRect(gRenderer, hadClip ? &oldClip : NULL);
}

/* The classic view's start delay countdown over the 3D picture, which has
   been blitted to dest, on the terms the classic view shows it
   (scene3dMarksNotice, read in the first half): the picture blacked out with
   the seconds left in the middle of it. In the same face, grey and words as
   the classic view's. Under the HUD panels, which the classic view's game
   area leaves out too. */
static void scene3dDrawNotice(const SDL_FRect *dest) {
  SDL_Color white = {200, 200, 200, 255};
  char str[64];
  if (gOverviewPrepNotice != SCENE3D_NOTICE_START_DELAY || gFontMsg == NULL) {
    return;
  }
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, dest);
  snprintf(str, sizeof(str), SDL3DRAW_START_DELAY_TEXT,
           scene3dMarksStartSeconds(gOverviewPrepStartDelay,
                                    GAME_NUMGAMETICKS_SEC));
  int textW = 0, textH = 0;
  SDL_Texture *tex = sdl3DrawStatusTextTexture(gFontMsg, str, white, &textW,
                                               &textH);
  if (tex == NULL) return;
  SDL_FRect d = { SDL_floorf(dest->x + (dest->w - (float)textW) * 0.5f),
                  SDL_floorf(dest->y + (dest->h - (float)textH) * 0.5f),
                  (float)textW, (float)textH };
  SDL_RenderTexture(gRenderer, tex, NULL, &d);
}

static void scene3dDestroyView(void) {
  scene3dPhotoShotForget();
  scene3dViewDestroy(gScene3dView);
  gScene3dView = NULL;
  /* Its tanks' pictures went with it. */
  gScene3dPicturesView = NULL;
  gScene3dHaveTiles = FALSE;
  scene3dSkinHostRelease(&gScene3dSkin);
  /* The build strip's pictures were the view's. */
  gScene3dBuildStrip = FALSE;
  SDL_zeroa(gScene3dBuildPic);
}

/* How much of the smaller side of a build item's rect its picture takes. */
#define SCENE3D_BUILD_PIC_SHARE 0.84f

/* Has the 3D view draw the build strip's five pictures at the size the
   layout gives the items, each a square of map memory: a tree square and a
   building square with nothing of their kind beside them (the tiles the
   classic view's calculators give such a square), a square out of a straight
   road running east to west, the player's own pillbox at full armour, and a
   mine the player can see on grass. The view keeps each and draws it again
   only when the size or the view's looks have changed. False when any of them
   could not be drawn, and the strip is then the classic frame's. */
static bool scene3dPrepareBuildStrip(const OverviewHudLayout *hud) {
  static const BYTE tiles[SDL3DRAW_BUILD_ITEMS] = {
    FOREST_SINGLE, ROAD_HORZ, BUILD_SINGLE, PILL_GOOD_15, GRASS
  };
  float iw = 0.0f, ih = 0.0f;
  if (gScene3dView == NULL ||
      !overviewHudBuildItemRect(hud, 0, NULL, NULL, &iw, &ih)) {
    return false;
  }
  int size = (int)SDL_floorf((iw < ih ? iw : ih) * SCENE3D_BUILD_PIC_SHARE);
  if (size < 8) return false;
  for (int i = 0; i < SDL3DRAW_BUILD_ITEMS; i++) {
    BYTE flags  = (i == (int)BsMine) ? OVERVIEW_F_MINE : 0;
    BYTE beside = (i == (int)BsRoad) ? ROAD_HORZ : GRASS;
    gScene3dBuildPic[i] = scene3dViewSquarePicture(gScene3dView, i, tiles[i],
                                                   flags, beside, size);
    if (gScene3dBuildPic[i] == NULL) return false;
  }
  return true;
}
#endif

SDL_Texture *sdl3DrawWrapGpuTexture(SDL_GPUTexture *colour, int width,
                                    int height) {
  if (gGpuDevice == NULL || gRenderer == NULL || colour == NULL) {
    return NULL;
  }
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, colour);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height);
  SDL_Texture *texture = SDL_CreateTextureWithProperties(gRenderer, props);
  SDL_DestroyProperties(props);
  if (texture == NULL) {
    WB_LOG_ERROR(WB_LOG_CAT_GUI, "sdl3DrawWrapGpuTexture: %s", SDL_GetError());
    return NULL;
  }
  /* The scene is a finished opaque picture: copy it, do not blend it. */
  SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
  return texture;
}

bool sdl3DrawDebugDumpTo(const char *path) {
  if (gRenderer == NULL || path == NULL || path[0] == '\0') {
    return false;
  }
  SDL_Surface *shot = SDL_RenderReadPixels(gRenderer, NULL);
  bool ok = shot != NULL && SDL_SaveBMP(shot, path);
  if (!ok) {
    WB_LOG_WARN(WB_LOG_CAT_GUI, "sdl3DrawDebugDumpTo: %s", SDL_GetError());
  } else {
    WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawDebugDumpTo: wrote %s (%s renderer)",
                path, SDL_GetRendererName(gRenderer));
  }
  SDL_DestroySurface(shot);
  return ok;
}

/* A check for machines with nobody at them. WINBOLO_DEBUG_UI is a list of
 * "seconds:step" items separated by semicolons, each done once when the
 * program has been up that long, in whatever screen is showing: the menu, a
 * dialog, the lobby or a game. The steps are
 *     click=x,y    the left button pressed at that window pixel and let go
 *                  two frames later
 *     move=x,y     the pointer moved there
 *     down=x,y     the left button down there, and "up" lets it go
 *     wheel=n      the wheel turned n steps
 *     key=n,secs   the key with SDL scancode n held for that long, for the
 *                  keys read through sdl3DrawDebugUiKeyHeld
 *     shot=path    the frame written to that file as a BMP
 *     pingdown=x,y Ctrl and the right button down at that window pixel,
 *                  the smart-ping pie's default chord, and "pingup" lets
 *                  both go; the button reads as held to the pie meanwhile
 *                  (sdl3DrawDebugUiButtonHeld)
 *     rdown=x,y    the right button down at that window pixel with no key
 *                  held, and "rup" lets it go
 * The pointer and the wheel go in as SDL events, so every screen's own event
 * loop takes them as it takes a person's. Run once a frame, just before the
 * frame is presented. */
#define DEBUG_UI_MAX_STEPS 160
static int    gDebugUiKey = 0;
static Uint64 gDebugUiKeyUntil = 0;

bool sdl3DrawDebugUiKeyHeld(int scancode) {
  return scancode > 0 && scancode == gDebugUiKey &&
         SDL_GetTicks() < gDebugUiKeyUntil;
}

/* The mouse button a pingdown step holds, 0 for none. Pushed events do not
   move SDL's own button state, which the pie reads to see its trigger let go. */
static int gDebugUiButton = 0;

bool sdl3DrawDebugUiButtonHeld(int button) {
  return button > 0 && button == gDebugUiButton;
}

#if defined(WINBOLO_DEBUG_SWITCHES)
/* The player's game, if one is open (gamefront.c). */
extern ClientSim *humanSim;

/* The pointer, wheel and key steps act for the player, so they are done
   only where no network game is open; pictures are taken everywhere. */
static bool debugUiInputAllowed(void) {
  return humanSim == NULL || clientSimIsSinglePlayer(humanSim);
}

static void debugUiPushMotion(SDL_WindowID win, float x, float y) {
  SDL_Event ev;
  SDL_zero(ev);
  ev.type = SDL_EVENT_MOUSE_MOTION;
  ev.motion.windowID = win;
  ev.motion.x = x;
  ev.motion.y = y;
  SDL_PushEvent(&ev);
}

static void debugUiPushButtonOf(SDL_WindowID win, Uint8 button, float x,
                                float y, bool down) {
  SDL_Event ev;
  SDL_zero(ev);
  ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  ev.button.windowID = win;
  ev.button.button = button;
  ev.button.down = down;
  ev.button.clicks = 1;
  ev.button.x = x;
  ev.button.y = y;
  SDL_PushEvent(&ev);
}

static void debugUiPushButton(SDL_WindowID win, float x, float y, bool down) {
  debugUiPushButtonOf(win, SDL_BUTTON_LEFT, x, y, down);
}

static void debugUiStep(void) {
  static const char *script = NULL;
  static bool read = false, done[DEBUG_UI_MAX_STEPS];
  static bool havePointer = false;
  static float pointerX = 0.0f, pointerY = 0.0f;
  static int releaseIn = 0;
  if (!read) {
    read = true;
    script = debugSwitchGet("WINBOLO_DEBUG_UI");
    if (script != NULL && script[0] == '\0') script = NULL;
  }
  if (script == NULL || gRenderer == NULL) {
    return;
  }
  SDL_WindowID win = SDL_GetWindowID(SDL_GetRenderWindow(gRenderer));
  double now = (double)SDL_GetTicks() / 1000.0;
  if (releaseIn > 0 && --releaseIn == 0) {
    debugUiPushButton(win, pointerX, pointerY, false);
  }
  bool input = debugUiInputAllowed();
  int index = 0;
  for (const char *p = script; p != NULL && *p != '\0'; index++) {
    const char *end = SDL_strchr(p, ';');
    const char *op = SDL_strchr(p, ':');
    float x = 0.0f, y = 0.0f;
    if (index < DEBUG_UI_MAX_STEPS && !done[index] && op != NULL &&
        (end == NULL || op < end) && SDL_atof(p) <= now) {
      done[index] = true;
      op++;
      if (!input && SDL_strncmp(op, "shot=", 5) != 0) {
        /* Not in a network game. */
      } else if (SDL_strncmp(op, "click=", 6) == 0 &&
          SDL_sscanf(op + 6, "%f,%f", &x, &y) == 2) {
        pointerX = x; pointerY = y; havePointer = true;
        debugUiPushMotion(win, x, y);
        debugUiPushButton(win, x, y, true);
        releaseIn = 2;
      } else if (SDL_strncmp(op, "move=", 5) == 0 &&
                 SDL_sscanf(op + 5, "%f,%f", &x, &y) == 2) {
        pointerX = x; pointerY = y; havePointer = true;
        debugUiPushMotion(win, x, y);
      } else if (SDL_strncmp(op, "down=", 5) == 0 &&
                 SDL_sscanf(op + 5, "%f,%f", &x, &y) == 2) {
        pointerX = x; pointerY = y; havePointer = true;
        debugUiPushMotion(win, x, y);
        debugUiPushButton(win, x, y, true);
      } else if (SDL_strncmp(op, "pingdown=", 9) == 0 &&
                 SDL_sscanf(op + 9, "%f,%f", &x, &y) == 2) {
        pointerX = x; pointerY = y; havePointer = true;
        SDL_SetModState(SDL_KMOD_LCTRL);
        gDebugUiButton = SDL_BUTTON_RIGHT;
        debugUiPushMotion(win, x, y);
        debugUiPushButtonOf(win, SDL_BUTTON_RIGHT, x, y, true);
      } else if (SDL_strncmp(op, "rdown=", 6) == 0 &&
                 SDL_sscanf(op + 6, "%f,%f", &x, &y) == 2) {
        pointerX = x; pointerY = y; havePointer = true;
        debugUiPushMotion(win, x, y);
        debugUiPushButtonOf(win, SDL_BUTTON_RIGHT, x, y, true);
      } else if (SDL_strncmp(op, "rup", 3) == 0) {
        debugUiPushButtonOf(win, SDL_BUTTON_RIGHT, pointerX, pointerY, false);
      } else if (SDL_strncmp(op, "pingup", 6) == 0) {
        gDebugUiButton = 0;
        debugUiPushButtonOf(win, SDL_BUTTON_RIGHT, pointerX, pointerY, false);
        SDL_SetModState(SDL_KMOD_NONE);
      } else if (SDL_strncmp(op, "up", 2) == 0) {
        debugUiPushButton(win, pointerX, pointerY, false);
      } else if (SDL_strncmp(op, "wheel=", 6) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.windowID = win;
        ev.wheel.y = (float)SDL_atof(op + 6);
        ev.wheel.mouse_x = pointerX;
        ev.wheel.mouse_y = pointerY;
        SDL_PushEvent(&ev);
      } else if (SDL_strncmp(op, "key=", 4) == 0) {
        int code = 0;
        float secs = 0.1f;
        if (SDL_sscanf(op + 4, "%d,%f", &code, &secs) >= 1) {
          gDebugUiKey = code;
          gDebugUiKeyUntil = SDL_GetTicks() + (Uint64)(secs * 1000.0f);
        }
      } else if (SDL_strncmp(op, "shot=", 5) == 0) {
        char path[FILENAME_MAX];
        size_t len = end != NULL ? (size_t)(end - (op + 5)) : SDL_strlen(op + 5);
        if (len < sizeof(path)) {
          SDL_memcpy(path, op + 5, len);
          path[len] = '\0';
          sdl3DrawDebugDumpTo(path);
        }
      }
    }
    p = end != NULL ? end + 1 : NULL;
  }
  (void)havePointer;
}
#endif /* WINBOLO_DEBUG_SWITCHES */

void sdl3DrawDebugFrameDump(void) {
  static int frames = 0;
  static bool done = false;
#if defined(WINBOLO_DEBUG_SWITCHES)
  debugUiStep();
#endif
  if (done || gRenderer == NULL) {
    return;
  }
  const char *path = debugSwitchGet("WINBOLO_FRAME_DUMP");
  if (path == NULL || path[0] == '\0') {
    done = true;
    return;
  }
  /* Late enough for the menu's background game to be running. */
  if (++frames < 180) {
    return;
  }
  done = true;
  SDL_Surface *shot = SDL_RenderReadPixels(gRenderer, NULL);
  if (shot == NULL || !SDL_SaveBMP(shot, path)) {
    WB_LOG_WARN(WB_LOG_CAT_GUI, "sdl3DrawDebugFrameDump: %s", SDL_GetError());
  } else {
    WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawDebugFrameDump: wrote %s (%s renderer)",
                path, SDL_GetRendererName(gRenderer));
  }
  SDL_DestroySurface(shot);
}

bool sdl3DrawSetup(int zoomFactor) {
  gZoomFactor = zoomFactor;
  sdl3DrawStatusSetZoom(gZoomFactor);

#ifdef __APPLE__
  /* Keep the native menu bar on screen in full screen. SDL's default for this
     hint is "auto", which shows the menu bar only when the user took the window
     full screen themselves (green button / ctrl-cmd-F) and hides it whenever the
     app asked for it via SDL_SetWindowFullscreen -- which is exactly what
     windowFullScreenChoose does. The hide is [NSMenu setMenuBarVisible:NO], a
     hard removal rather than an auto-hide, so there is no pointer-to-the-top
     gesture that brings it back and macOS is left with no menus at all: the
     in-window ImGui bar is never drawn here (see the __APPLE__ guard around
     renderMenuBar) because the native NSMenu is meant to be doing that job.
     Costs no game area either way -- AppKit keeps the full screen window below
     the menu bar strip whether or not the bar is drawn in it, so this only fills
     a band that was otherwise left blank. */
  SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_MENU_VISIBILITY, "1");
#endif

  /* --- Create window and renderer first, so we can compute the
         effective zoom for font sizing and tile loading. --- */
  if (uiModeIsSteamDeck()) {
    /* Steam Deck: fullscreen at native 1280x800, no DPI scaling.
       Uses desktop UI baseline so menu bar / dialogs render
       normally inside the fullscreen surface. */
    gWindow = SDL_CreateWindow("WinBolo", 1280, 800,
                               SDL_WINDOW_FULLSCREEN);
  } else if (uiModeIsTablet()) {
    /* Tablet mode: fullscreen window, no fixed-size chrome */
    gWindow = SDL_CreateWindow("WinBolo", 0, 0,
                               SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  } else {
#if defined(__EMSCRIPTEN__)
    gWindow = SDL_CreateWindow("WinBolo",
                               zoomFactor * SDL3_SCREEN_W,
                               zoomFactor * SDL3_SCREEN_H + MENU_BAR_HEIGHT,
                               0);
#elif defined(__IPHONEOS__) || defined(__ANDROID__)
    /* The iPad's and the Android tablet's desktop layout. A mobile window
       always fills the screen. No high pixel density: the render output is
       then in points, as a desktop window's is, so the menu bar, the game
       blit below it and the pointer all share one coordinate space and the
       game is scaled up to fit. */
    gWindow = SDL_CreateWindow("WinBolo", 0, 0, SDL_WINDOW_FULLSCREEN);
#else
    /* Big Picture / Gamepad UI: launch maximised so the game fills the
       couch-mode surface.  Window size/position prefs are not persisted in
       this mode (see gameFrontFlushWindowSettings). */
    SDL_WindowFlags bigPictureFlag =
        steam_is_big_picture() ? SDL_WINDOW_MAXIMIZED : 0;
    gWindow = SDL_CreateWindow("WinBolo",
                               zoomFactor * SDL3_SCREEN_W,
                               zoomFactor * SDL3_SCREEN_H + MENU_BAR_HEIGHT,
                               SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN |
                               bigPictureFlag);
#endif
  }
  if (gWindow == NULL) {
    WB_LOG_ERROR(WB_LOG_CAT_GUI, "sdl3DrawSetup: SDL_CreateWindow failed: %s", SDL_GetError());
    return FALSE;
  }
  /* Log the window's focus, minimise and full screen changes. */
  nativeDialogWatchWindows();
#ifdef __EMSCRIPTEN__
  /* The canvas covers the page and follows the browser window's size. */
  SDL_SetWindowFillDocument(gWindow, true);
#endif

  sdl3DrawSetWindowIcon(gWindow);

  /* Aspect ratio is enforced dynamically in sdl3imgui.cpp resize handler
     to account for the fixed 22px menu bar. */

  gRenderer = sdl3DrawCreateRenderer(gWindow);
  if (gRenderer == NULL) {
    WB_LOG_ERROR(WB_LOG_CAT_GUI, "sdl3DrawSetup: SDL_CreateRenderer failed: %s", SDL_GetError());
    SDL_DestroyWindow(gWindow);
    gWindow = NULL;
    return FALSE;
  }
  /* Pin renderer ownership to this thread; every later GPU call is
     asserted against it (see sdl3DrawOnRenderThread). */
  gRenderThread = SDL_GetCurrentThreadID();

  /* Vsync is on wherever the game is not inside its game loop or a Log
     Viewer session it runs (a recording played from the menu, or a game
     watched as a spectator): the menus, the lobby, the Map Editor and every
     dialog opened outside those. frame_limit.c is the one place that changes
     it after this call. */
  SDL_SetRenderVSync(gRenderer, 1);

  /* Steam Deck: scale the desktop view via SDL logical presentation, the
     same path mobile uses — picks an integer zoom that fits the 1280x800
     screen, then SDL upscales the entire 515x325 desktop layout (chrome,
     status panels, playfield, text) in one consistent step.  Fonts open
     below at gZoomFactor so glyphs rasterize crisply rather than being
     LINEAR-upscaled from a 1x render. */
  if (uiModeIsSteamDeck()) {
    int ww, wh;
    SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
    int zoomH = wh / SDL3_SCREEN_H;   /* 800 / 325 = 2 */
    int zoomW = ww / SDL3_SCREEN_W;   /* 1280 / 515 = 2 */
    int bestZoom = (zoomH < zoomW) ? zoomH : zoomW;
    if (bestZoom < 1) bestZoom = 1;
    SDL_SetRenderLogicalPresentation(gRenderer,
        SDL3_SCREEN_W * bestZoom, SDL3_SCREEN_H * bestZoom,
        SDL_LOGICAL_PRESENTATION_LETTERBOX);
    gZoomFactor = bestZoom;
    sdl3DrawStatusSetZoom(gZoomFactor);
    WB_LOG_INFO(WB_LOG_CAT_GUI,
        "sdl3DrawSetup: deck logical presentation %dx%d (zoom %d, render output %dx%d)",
        SDL3_SCREEN_W * bestZoom, SDL3_SCREEN_H * bestZoom, bestZoom, ww, wh);
  }

  /* macOS: disable the press-and-hold accent picker so held keys repeat,
     and start trackpad pinch-to-zoom monitoring. */
  macOSDisablePressAndHold();
  macOSPinchZoomInit();

#if defined(__IPHONEOS__) || defined(__ANDROID__)
  if (uiModeIsTablet()) {
    /* On mobile in tablet mode, the screen may be too small for integer
       zoom to fill the height well (e.g. 402pt → zoom 1 uses only 60%).
       Set a logical presentation so the next integer zoom fits exactly. */
    int ww, wh;
    SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
    int gameUnit = MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y; /* 240 */
    int curZoom = wh / gameUnit;
    if (curZoom < 1) curZoom = 1;
    int used = gameUnit * curZoom;
    /* If more than 15% of screen height is wasted, bump to next zoom */
    int bestZoom = curZoom;
    if ((wh - used) * 100 / wh > 15) {
      bestZoom = curZoom + 1;
    }
    /* Always set a logical presentation so game rendering and ImGui
       share the same coordinate space (critical with HIGH_PIXEL_DENSITY
       where the render output is in native pixels). */
    int logH = gameUnit * bestZoom;
    int logW = ww * logH / wh;
    SDL_SetRenderLogicalPresentation(gRenderer, logW, logH,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawSetup: mobile tablet logical presentation %dx%d (zoom %d)",
            logW, logH, bestZoom);
    gZoomFactor = bestZoom;
    sdl3DrawStatusSetZoom(gZoomFactor);
    WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawSetup: render output %dx%d, effective zoom %d", ww, wh, gZoomFactor);
  }
#endif

  /* --- Show loading screen while heavy resources load --- */
  sdl3DrawShowLoadingScreen();

  /* --- Now load fonts at the correct zoom --- */
  bool ttfOk = TTF_Init();
  if (ttfOk) {
    openInGameFonts();
  }

  /* Tank-label cache zeroing moved to sdl3draw_status's static
     initialisers; nothing to do here. */

  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */
  SDL_RenderPresent(gRenderer);

  /* Set up the SDL cursor (crosshair inside game area, system cursor outside) */
  cursorSetup();

  /* Pre-populate source-rect lookup tables at 1x (SDL3 scales dest rects) */
  mapViewInit();

  /* Load tiles now so status panels can draw during game init, before the
     first sdl3DrawMainScreen call. */
  sdl3LoadTiles();

  /* Glyphs module — Path A controller-icon cache.  Steam Input is
     already initialised in winbolo.c before sdl3DrawSetup runs, so
     glyphForAction() will resolve correctly once a controller binds.
     No-op (returns NULL) when Steam Input isn't active. */
  glyphsInit(gRenderer);

  /* Smart-ping icons — rasterised from data/ui/ping/ onto this renderer, so
     they are rebuilt whenever the renderer is. */
  pingOverlayInit(gRenderer);

  /* Load custom crosshair (17×17 PNG, center pixel (8,8) = aim point). */
  gCrosshairTex = sdl3DrawCreateCrosshairTexture(gRenderer);

  /* Create Phase 4 render-target textures.
     Man-status is created at zoom-factor resolution so the circle is drawn
     at actual screen pixels — no upscaling means no clipping or jaggedness.
     Add 2 pixels of padding so the arrow can reach the circle edge without
     being clipped.  Status icon panels (bases/pills/tanks) are drawn
     directly to the framebuffer so they need no render-target texture. */
  gManStatusTex   = sdl3CreateRenderTarget((MAN_STATUS_WIDTH  + 2) * gZoomFactor,
                                           (MAN_STATUS_HEIGHT + 2) * gZoomFactor);
  gTankBarsTex    = sdl3CreateRenderTarget(STATUS_TANK_BARS_TOTALWIDTH, STATUS_TANK_BARS_HEIGHT);
  gBaseBarsTex    = sdl3CreateRenderTarget(STATUS_BASE_BARS_MAX_WIDTH,  STATUS_BASE_BARS_TOTALHEIGHT);

  /* Phase C of plans/ctrailer.md — push renderer / atlas / fonts /
     zoom / bar textures into sdl3draw_status's private copies so the
     moved status renderers see live state. openInGameFonts and
     sdl3LoadTiles above already pushed fonts and atlas individually;
     Init covers the gRenderer and bar textures and re-asserts the rest. */
  sdl3DrawStatusInit(gRenderer, gTilesTex, gSheetScale, gZoomFactor,
                     gFontTiny, gFontMsg, gFontKD,
                     gFallbackFontTiny, gFallbackFontMsg,
                     gFallbackFontKD,
                     gTankBarsTex, gBaseBarsTex);

  /* Desktop, wasm and the mobile tablets' desktop layout: create a render
     target for the game content.
     The game is rendered at its logical size, then blitted scaled to the
     window below the menu bar. This allows the menu to stay at 1x size
     while the game scales, and gives windowToGameCoords a defined
     gGameDestRect so mouse clicks map back to game cells. Skipped on Deck —
     logical presentation already upscales the whole layout, an extra RT
     would re-introduce a 1x rasterization step that defeats the font
     sharpness. */
  if (!uiModeIsTablet() && !uiModeIsSteamDeck()) {
    gGameRTWidth  = gZoomFactor * SDL3_SCREEN_W;
    gGameRTHeight = gZoomFactor * SDL3_SCREEN_H;
    gGameRenderTarget = SDL_CreateTexture(gRenderer,
                                          SDL_PIXELFORMAT_RGBA8888,
                                          SDL_TEXTUREACCESS_TARGET,
                                          gGameRTWidth, gGameRTHeight);
    if (gGameRenderTarget) {
      SDL_SetTextureScaleMode(gGameRenderTarget, SDL_SCALEMODE_LINEAR);
      WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawSetup: created game render target %dx%d", gGameRTWidth, gGameRTHeight);
    }
  }

  return TRUE;
}

void sdl3DrawCleanup(void) {
  if (s_inZoomSkinReconfigure) {
    WB_LOG_ERROR(WB_LOG_CAT_GUI,
      "sdl3DrawCleanup entered during a zoom/skin reconfigure — a renderer/window "
      "teardown here recreates the Metal layer and crashes the Steam overlay");
    SDL_assert(!s_inZoomSkinReconfigure);
  }
  tileLoaderCleanup();
  cursorCleanup();

#if defined(WINBOLO_SCENE3D)
  /* 3D views still being made on threads of their own, for the Settings
     window's skin turntable, a map preview or a recording's replay, are
     made on this window's renderer and its device: each is waited for and
     destroyed before any renderer, the shared pipelines or the device go. */
  skinTurntable3dShutdown();
  scene3dMakerWaitAll();
#endif

  /* ImGui cleanup before destroying renderer/window */
  sdl3ImguiCleanup();
  /* The pop-out windows outlive each game (sdl3ImguiCleanup only hides
     them) and go here, with the main renderer and window. */
  sdl3ImguiDestroyPopOuts();

#if !defined(__ANDROID__) && !defined(__IPHONEOS__)
  /* News popup teardown sits in this process-exit hook (not in
   * sdl3ImguiCleanup) because sdl3ImguiCleanup also fires on every
   * game-end / return-to-lobby transition — releasing the fetch
   * handle there would prevent the View News button from working
   * after the first game. The SDL renderer is still alive here, so
   * newsImageCacheShutdown's SDL_DestroyTexture calls land cleanly. */
  newsPopupShutdown();
#endif

  /* Phase 5 — destroy text/label caches via the status module (which
     owns them since Phase C of plans/ctrailer.md), then close fonts
     and shut down TTF. */
  sdl3DrawStatusShutdown();
  if (gFontMsg)  { TTF_CloseFont(gFontMsg);  gFontMsg  = NULL; }
  closeTabletNewswireFont();
  if (gFontKD)   { TTF_CloseFont(gFontKD);   gFontKD   = NULL; }
  if (gFontTiny)  { TTF_CloseFont(gFontTiny);  gFontTiny  = NULL; }
  if (gFallbackFontMsg)   { TTF_CloseFont(gFallbackFontMsg);   gFallbackFontMsg   = NULL; }
  if (gFallbackFontKD)    { TTF_CloseFont(gFallbackFontKD);    gFallbackFontKD    = NULL; }
  if (gFallbackFontTiny)  { TTF_CloseFont(gFallbackFontTiny);  gFallbackFontTiny  = NULL; }
  TTF_Quit();

  /* Glyph cache textures must be destroyed before the renderer. */
  glyphsShutdown();
  pingOverlayShutdown();

  if (gManStatusTex)     { SDL_DestroyTexture(gManStatusTex);     gManStatusTex     = NULL; }
#if defined(WINBOLO_SCENE3D)
  if (gManCompassTex)    { SDL_DestroyTexture(gManCompassTex);    gManCompassTex    = NULL; }
#endif
  if (gTankBarsTex)      { SDL_DestroyTexture(gTankBarsTex);      gTankBarsTex      = NULL; }
  if (gBaseBarsTex)      { SDL_DestroyTexture(gBaseBarsTex);      gBaseBarsTex      = NULL; }
  if (gCrosshairTex)     { SDL_DestroyTexture(gCrosshairTex);     gCrosshairTex     = NULL; }
  if (gStaticTex)        { SDL_DestroyTexture(gStaticTex);        gStaticTex        = NULL; }
  if (gGameRenderTarget) { SDL_DestroyTexture(gGameRenderTarget); gGameRenderTarget = NULL; }
  if (gHudSrcTex)        { SDL_DestroyTexture(gHudSrcTex);        gHudSrcTex        = NULL; }
  if (gTabletGridsTex)   { SDL_DestroyTexture(gTabletGridsTex);   gTabletGridsTex   = NULL; }
  gOverviewPrepGrids = FALSE;
#if defined(WINBOLO_VOICE)
  if (gMicIconTex)      { SDL_DestroyTexture(gMicIconTex);      gMicIconTex      = NULL; }
  if (gMicMutedIconTex) { SDL_DestroyTexture(gMicMutedIconTex); gMicMutedIconTex = NULL; }
  gMicIconTexPx      = 0;
  gMicMutedIconTexPx = 0;
#endif
  if (gTilesTex) {
    SDL_DestroyTexture(gTilesTex);
    gTilesTex = NULL;
    gSheetScale = 1;
  }
  sdl3DropSpriteAtlas();
  if (gBackgroundTex) {
    SDL_DestroyTexture(gBackgroundTex);
    gBackgroundTex = NULL;
  }
  /* The in-window overview's offscreen was made on gRenderer, so it goes
     before the renderer does. */
  overviewViewDestroy(gOverviewView);
  gOverviewView = NULL;
#if defined(WINBOLO_SCENE3D)
  /* A making still under way, under the bar or behind the loading screen,
     goes first: its thread is stopped and joined, and what it has made is
     let go of while the device is still there. */
  scene3dPrepDrop();
  scene3dRemakeJoin(true);
  if (gPrepLogo != NULL) {
    SDL_DestroyTexture(gPrepLogo);
    gPrepLogo = NULL;
  }
  gPrepLogoTried = FALSE;
  if (gPrepSplash != NULL) {
    SDL_DestroyTexture(gPrepSplash);
    gPrepSplash = NULL;
  }
  gPrepSplashTried = FALSE;
  /* A picture still being written is finished before the program goes on
     to end. */
  scene3dPhotoShotWaitWritten();
  scene3dDestroyView();
  gScene3dOn = FALSE;
  gScene3dFlat = FALSE;
  if (gFlatMarksTex != NULL) {
    SDL_DestroyTexture(gFlatMarksTex);
    gFlatMarksTex = NULL;
  }
  gFlatMarksW = gFlatMarksH = 0;
  gFlatMarksDrawn = FALSE;
  gScene3dTried = FALSE;
  gScene3dWorks = FALSE;
#endif
  overviewSnapshotDestroy(gOverviewSnapshot);
  gOverviewSnapshot    = NULL;
  gOverviewPrepPending = FALSE;
#if defined(WINBOLO_SCENE3D)
  /* No view is left to share the device's pipelines or a skin's models. */
  if (gGpuDevice != NULL) scene3dViewKeepDevice(gGpuDevice, false);
  scene3dSkinShareForgetKept();
#endif
  if (gRenderer) {
    SDL_DestroyRenderer(gRenderer);
    gRenderer = NULL;
    gGpuDevice = NULL;
  }
  macOSPinchZoomDestroy();
  if (gWindow) {
    SDL_DestroyWindow(gWindow);
    gWindow = NULL;
  }
}

/* sdl3DrawShells, sdl3DrawTanks, sdl3DrawLGMs moved to mapview.c
   as mapViewDrawShells/Tanks/LGMs; the tank names, build cursor, gunsight
   and item numbers are drawn with them by mapViewDrawOverlay. */

/* -------------------------------------------------------
 * sdl3DrawReconfigureZoom — rebuild all zoom-dependent
 * assets in place against the live renderer.  explicitZoom
 * >= 1 uses that integer render zoom directly; explicitZoom
 * == 0 (Custom mode) derives the ceiling integer zoom from
 * the current window size so the render target is always
 * >= the window size, then downscales the blit for crisp
 * output.  Does not touch the renderer or window.
 * ------------------------------------------------------- */
void sdl3DrawReconfigureZoom(int explicitZoom) {
  (void)explicitZoom;
  if (!gRenderer || !gWindow) return;
  if (uiModeIsTablet()) return;
  /* Deck is fullscreen 1280x800 with logical presentation already set in
     sdl3DrawSetup.  No resizes ever fire here; even if they did, this
     function would recompute gZoomFactor and stomp the value the Deck
     branch picked. */
  if (uiModeIsSteamDeck()) return;

  int needZoom;
  if (explicitZoom >= 1) {
    /* Caller supplied an explicit integer render zoom (cardinal/menu zoom) */
    needZoom = explicitZoom;
  } else {
    /* Derive the ceiling integer zoom from the current window size */
    int winW, winH;
    SDL_GetCurrentRenderOutputSize(gRenderer, &winW, &winH);

    /* Ceiling integer zoom: smallest integer where zoom * gameSize >= windowSize */
    int zoomForW = (winW + SDL3_SCREEN_W - 1) / SDL3_SCREEN_W;
    int zoomForH = (winH + SDL3_SCREEN_H - 1) / SDL3_SCREEN_H;
    needZoom = (zoomForW > zoomForH) ? zoomForW : zoomForH;
    if (needZoom < 1) needZoom = 1;
  }

  /* Nothing to do if already at the right zoom */
  if (needZoom == gZoomFactor && gGameRenderTarget != NULL) return;

  WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawReconfigureZoom: -> zoom %d (was %d)",
          needZoom, gZoomFactor);

  /* Destroy old resources that are zoom-dependent */
  if (gTilesTex) { SDL_DestroyTexture(gTilesTex); gTilesTex = NULL; gSheetScale = 1; }
  sdl3DropSpriteAtlas();
  sdl3DrawStatusSetAtlas(NULL, 1);
  tileLoaderCleanup();
  if (gGameRenderTarget) { SDL_DestroyTexture(gGameRenderTarget); gGameRenderTarget = NULL; }
  if (gManStatusTex) { SDL_DestroyTexture(gManStatusTex); gManStatusTex = NULL; }
#if defined(WINBOLO_VOICE)
  if (gMicIconTex)      { SDL_DestroyTexture(gMicIconTex);      gMicIconTex      = NULL; }
  if (gMicMutedIconTex) { SDL_DestroyTexture(gMicMutedIconTex); gMicMutedIconTex = NULL; }
  gMicIconTexPx      = 0;
  gMicMutedIconTexPx = 0;
#endif

  /* Destroy font resources — sdl3draw_status owns the per-zoom label
     and message texture caches; have it free those before we close
     the fonts they were rendered against. */
  sdl3DrawStatusShutdown();
  if (gFontMsg)   { TTF_CloseFont(gFontMsg);   gFontMsg   = NULL; }
  closeTabletNewswireFont();
  if (gFontKD)    { TTF_CloseFont(gFontKD);    gFontKD    = NULL; }
  if (gFontTiny)  { TTF_CloseFont(gFontTiny);  gFontTiny  = NULL; }
  if (gFallbackFontMsg)   { TTF_CloseFont(gFallbackFontMsg);   gFallbackFontMsg   = NULL; }
  if (gFallbackFontKD)    { TTF_CloseFont(gFallbackFontKD);    gFallbackFontKD    = NULL; }
  if (gFallbackFontTiny)  { TTF_CloseFont(gFallbackFontTiny);  gFallbackFontTiny  = NULL; }

  /* Update zoom factor */
  gZoomFactor = needZoom;
  sdl3DrawStatusSetZoom(gZoomFactor);

  /* Reload fonts at new zoom (Sarasa Mono primary + SarasaMonoK fallback,
   * matching sdl3DrawSetup so chat / newswire keep CJK coverage after a
   * window resize). */
  openInGameFonts();
  /* Re-attach renderer / atlas / bar textures into the status module
     after Shutdown nulled them out. (gTilesTex is reloaded lazily by
     sdl3LoadTiles, which calls SetAtlas.) */
  sdl3DrawStatusInit(gRenderer, gTilesTex, gSheetScale, gZoomFactor,
                     gFontTiny, gFontMsg, gFontKD,
                     gFallbackFontTiny, gFallbackFontMsg,
                     gFallbackFontKD,
                     gTankBarsTex, gBaseBarsTex);

  /* Tiles will be reloaded lazily by sdl3LoadTiles() at new gZoomFactor */

  /* Recreate man-status render target at new zoom */
  gManStatusTex = sdl3CreateRenderTarget((MAN_STATUS_WIDTH  + 2) * gZoomFactor,
                                         (MAN_STATUS_HEIGHT + 2) * gZoomFactor);

  /* Recreate game render target at new zoom */
  gGameRTWidth  = gZoomFactor * SDL3_SCREEN_W;
  gGameRTHeight = gZoomFactor * SDL3_SCREEN_H;
  gGameRenderTarget = SDL_CreateTexture(gRenderer,
                                        SDL_PIXELFORMAT_RGBA8888,
                                        SDL_TEXTUREACCESS_TARGET,
                                        gGameRTWidth, gGameRTHeight);
  if (gGameRenderTarget) {
    SDL_SetTextureScaleMode(gGameRenderTarget, SDL_SCALEMODE_LINEAR);
    WB_LOG_INFO(WB_LOG_CAT_GUI, "sdl3DrawAdaptRenderTarget: created render target %dx%d", gGameRTWidth, gGameRTHeight);
  }
}

/* Per-frame entry: only rebuilds in Custom zoom mode, deriving the
 * integer render zoom from the current window size. */
static void sdl3DrawAdaptRenderTarget(void) {
  extern BYTE zoomFactor;
  if (zoomFactor != ZOOM_FACTOR_CUSTOM) return;   /* mode gate — CUSTOM only */
  sdl3DrawReconfigureZoom(0);                       /* derive from window */
}

/* Called once per drawn frame by whichever branch drew it, so the FPS readout
   keeps working in the in-window overview as well as the classic view. */
static void sdl3DrawCountFrame(void) {
  g_dwFrameCount++;
  DWORD now = (DWORD)SDL_GetTicks();
  DWORD elapsed = now - g_dwFrameTime;
  if (elapsed > 1000) {
    g_dwFrameTotal = g_dwFrameCount;
    g_dwFrameTime = now;
    g_dwFrameCount = 0;
  }
}

/* Draws one whole classic frame into gHudSrcTex: the background bitmap, the
   three item grids, the status panels and the cached text, all at the
   positions.h coordinates they already live at. The HUD column is then nine
   source rects out of it, so the panel bevels, the build-item pictures, the
   selected indent, the bar labels and the numbers all come along without any
   of them being repositioned.

   Swaps the render target, so it has to run before any window drawing in the
   frame; the caller's target is saved and put back. Returns false when the
   scratch target could not be made, in which case no HUD is drawn. */
static bool hudSourceRender(ClientSim *cs, bool showPillLabels, bool showBaseLabels) {
  /* Read before the block below, which leaves the target on the window when
     it has to build the texture. */
  SDL_Texture *savedTarget = SDL_GetRenderTarget(gRenderer);

  if (gHudSrcTex != NULL && gHudSrcZoom != gZoomFactor) {
    SDL_DestroyTexture(gHudSrcTex);
    gHudSrcTex = NULL;
  }
  if (gHudSrcTex == NULL) {
    gHudSrcTex = sdl3CreateRenderTarget(gZoomFactor * SDL3_SCREEN_W,
                                        gZoomFactor * SDL3_SCREEN_H);
    if (gHudSrcTex == NULL) return false;
    gHudSrcZoom = gZoomFactor;
  }

  SDL_SetRenderTarget(gRenderer, gHudSrcTex);

  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  if (sdl3LoadBackground()) {
    SDL_FRect bgDest = { 0.0f, 0.0f,
                         (float)(gZoomFactor * SDL3_SCREEN_W),
                         (float)(gZoomFactor * SDL3_SCREEN_H) };
    SDL_RenderTexture(gRenderer, gBackgroundTex, NULL, &bgDest);
  }

  sdl3DrawSetBasesStatusClear();
  {
    BYTE total = clientSimGetBaseCount(cs);
    for (BYTE i = 1; i <= total; i++) {
      sdl3DrawStatusBase(i, clientSimGetBaseAlliance(cs, i), showBaseLabels);
    }
  }
  sdl3DrawSetPillsStatusClear();
  {
    BYTE total = clientSimGetPillCount(cs);
    for (BYTE i = 1; i <= total; i++) {
      sdl3DrawStatusPillbox(i, clientSimGetPillAlliance(cs, i), showPillLabels);
    }
  }
  sdl3DrawSetTanksStatusClear();
  for (BYTE i = 1; i <= MAX_TANKS; i++) {
    sdl3DrawStatusTank(i, clientSimGetTankAlliance(cs, i));
  }

  /* Safe with our target set: the three bar/man texture builders each take
     SDL_GetRenderTarget first and put it back. */
  sdl3RenderStatusPanels();
  sdl3RenderCachedText();

  SDL_SetRenderTarget(gRenderer, savedTarget);
  return true;
}

/* A panel's transparency setting as the alpha its pieces are drawn at, and as
   the alpha its backing is filled at. */
static Uint8 hudPanelAlpha(int transparency) {
  return (Uint8)((255 * (100 - transparency)) / 100);
}

static Uint8 hudBackingAlpha(int transparency) {
  return (Uint8)((OVERVIEW_HUD_BACK_ALPHA * (100 - transparency)) / 100);
}

void sdl3DrawHudPanelAlphas(int transparency, float *pieceAlpha,
                            float *backingAlpha) {
  transparency = hudClampTransparency(transparency);
  if (pieceAlpha) *pieceAlpha = (float)hudPanelAlpha(transparency) / 255.0f;
  if (backingAlpha) *backingAlpha = (float)hudBackingAlpha(transparency) / 255.0f;
}

/* The touch layout's chrome: the gray field, black beyond the safe insets
   and the frame round the game view with black inside it, for the view (or
   a caption) to be drawn over. The view must be laid out first
   (tabletViewportUpdate). The game frame and the download and returning to
   lobby screens all start with it. */
static void tabletChromeDraw(void) {
  /* Tablet chrome: beveled gray background matching desktop background.bmp style.
     Draw via SDL so it appears behind the game tiles (which draw next).
     Panel borders in the gutters are drawn later by renderTabletBackground()
     in sdl3imgui_tablet.cpp via ImGui's BackgroundDrawList. */
  int scrW, scrH;
  {
    SDL_RendererLogicalPresentation logMode;
    SDL_GetRenderLogicalPresentation(gRenderer, &scrW, &scrH, &logMode);
    if (scrW <= 0 || scrH <= 0)
      SDL_GetCurrentRenderOutputSize(gRenderer, &scrW, &scrH);
  }
  /* The frame round the view: one bevel wide and tight against the view,
     as the background art's is. */
  float border = (float)sdl3DrawGetTabletBevel();
  float vpPad = 0.0f;

  /* Fill entire screen with chrome gray */
  SDL_SetRenderDrawColor(gRenderer, 107, 107, 107, 255);
  SDL_FRect fullScr = { 0, 0, (float)scrW, (float)scrH };
  SDL_RenderFillRect(gRenderer, &fullScr);

  /* Black beyond the left and right safe insets, the cutout's side and
     the margin on the other, as the lobby draws them. The insets are in
     window points; this is drawn in the logical units. */
  if (gWindow) {
    int winW = 0, winH = 0;
    SDL_GetWindowSize(gWindow, &winW, &winH);
    if (winW > 0) {
      const SafeInsets safe = safeInsetsGet(gWindow);
      const float toLog = (float)scrW / (float)winW;
      /* The status column and the controls are laid out inside
         sdl3GetSafeAreaInsets, which on iOS is the system's safe area and
         is wider on the side away from the cutout than the lobby's margin
         there. Black runs in to whichever is further, so no gray strip is
         left between the black and the panels. */
      float blackL = safe.left * toLog, blackR = safe.right * toLog;
      float layL = 0, layR = 0;
      sdl3GetSafeAreaInsets(&layL, NULL, &layR, NULL);
      if (layL > blackL) blackL = layL;
      if (layR > blackR) blackR = layR;
      SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
      if (blackL > 0.0f) {
        SDL_FRect l = { 0, 0, blackL, (float)scrH };
        SDL_RenderFillRect(gRenderer, &l);
      }
      if (blackR > 0.0f) {
        SDL_FRect r = { (float)scrW - blackR, 0, blackR, (float)scrH };
        SDL_RenderFillRect(gRenderer, &r);
      }
    }
  }

  /* Inset bevel around the game viewport */
  float gamePixW = (float)(MAIN_SCREEN_SIZE_X * TILE_SIZE_X * gTabletVpZoom);
  float gamePixH = (float)(MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y * gTabletVpZoom);
  float bx = (float)gTabletVpX - vpPad - border;
  float by = (float)gTabletVpY - vpPad - border;
  float bw = gamePixW + (vpPad + border) * 2;
  float bh = gamePixH + (vpPad + border) * 2;
  /* Dark edge on top and left, in the background art's two bevel grays */
  SDL_SetRenderDrawColor(gRenderer, 49, 49, 49, 255);
  SDL_FRect topE  = { bx, by, bw, border };
  SDL_FRect leftE = { bx, by + border, border, bh - border };
  SDL_RenderFillRect(gRenderer, &topE);
  SDL_RenderFillRect(gRenderer, &leftE);
  /* Light edge on bottom and right */
  SDL_SetRenderDrawColor(gRenderer, 165, 165, 165, 255);
  SDL_FRect botE   = { bx, by + bh - border, bw, border };
  SDL_FRect rightE = { bx + bw - border, by, border, bh - border };
  SDL_RenderFillRect(gRenderer, &botE);
  SDL_RenderFillRect(gRenderer, &rightE);
  /* Black fill inside bevel (game tiles draw over this) */
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_FRect inner = { bx + border, by + border,
                      bw - border * 2, bh - border * 2 };
  SDL_RenderFillRect(gRenderer, &inner);
}

/* The touch layout's tanks, pills and bases grids for its full screen map,
   drawn by the same calls as the classic frame's left gutter but into a
   texture of their own, stacked with the classic frame's gap between them, so
   the second half can lay each over the map at the status panel's
   transparency. They read the sim, so this is the first half's, inside the
   frame lock, like the HUD's source frame. Sets where each grid comes from in
   the texture and where it goes on screen; false, with nothing to draw, when
   the left gutter is too narrow for them, by the classic frame's own test. */
static bool tabletGridsRender(ClientSim *cs) {
  if (gTabletVpX < 100 || gTabletVpZoom <= 0) return false;

  int zf    = gTabletVpZoom;
  int gridW = zf * STATUS_TANKS_WIDTH;
  int gridH = zf * STATUS_TANKS_HEIGHT;
  int gap   = sdl3DrawGetTabletBevel();
  int texW  = gridW;
  int texH  = 3 * gridH + 2 * gap;

  SDL_Texture *savedTarget = SDL_GetRenderTarget(gRenderer);

  if (gTabletGridsTex != NULL &&
      (gTabletGridsTexW != texW || gTabletGridsTexH != texH)) {
    SDL_DestroyTexture(gTabletGridsTex);
    gTabletGridsTex = NULL;
  }
  if (gTabletGridsTex == NULL) {
    gTabletGridsTex = sdl3CreateRenderTarget(texW, texH);
    if (gTabletGridsTex == NULL) return false;
    gTabletGridsTexW = texW;
    gTabletGridsTexH = texH;
  }

  SDL_SetRenderTarget(gRenderer, gTabletGridsTex);
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 0);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  /* The grids are drawn at the view's zoom, as the classic frame draws them. */
  int savedZoomFactor = gZoomFactor;
  gZoomFactor = zf;
  sdl3DrawStatusSetZoom(zf);
  sdl3DrawSetStatusPanelOrigins(0.0f, 0.0f,
                                0.0f, (float)(gridH + gap),
                                0.0f, (float)(2 * (gridH + gap)));
  sdl3DrawTabletStatusGrids(cs);
  sdl3DrawSetStatusPanelOrigins(-1, -1, -1, -1, -1, -1);
  gZoomFactor = savedZoomFactor;
  sdl3DrawStatusSetZoom(gZoomFactor);

  SDL_SetRenderTarget(gRenderer, savedTarget);

  /* Where the classic frame puts them: 4 units in from the safe area, tanks
     at the top, then pills, then bases. */
  float colX = 0, colY = 0;
  sdl3DrawGetTabletStatusColumn(&colX, &colY, NULL);
  for (int i = 0; i < 3; i++) {
    SDL_FRect src = { 0.0f, (float)(i * (gridH + gap)),
                      (float)gridW, (float)gridH };
    SDL_FRect dst = { colX, colY + (float)(i * (gridH + gap)),
                      (float)gridW, (float)gridH };
    gOverviewPrepGridSrc[i] = src;
    gOverviewPrepGridDst[i] = dst;
  }
  return true;
}

/* Move every panel's fade one frame on, towards solid under the pointer and
   back towards the setting away from it. Called once per HUD frame, before
   anything is drawn from it. */
static void hudStepHoverFades(Uint64 now) {
  float in  = (float)(now - gOverviewHudFadeTick) / (float)OVERVIEW_HUD_FADE_IN_MS;
  float out = (float)(now - gOverviewHudFadeTick) / (float)OVERVIEW_HUD_FADE_OUT_MS;

  /* The first HUD frame, and the first after the mode has been away long
     enough for the clock to have run on without it, land wherever the pointer
     is rather than sweeping there from the last frame's fade. */
  if (gOverviewHudFadeTick == 0 || now - gOverviewHudFadeTick > 1000) {
    in  = 1.0f;
    out = 1.0f;
  }
  gOverviewHudFadeTick = now;

  for (int i = 0; i < OVERVIEW_HUD_PANEL_COUNT; i++) {
    bool up = gOverviewHudHovered[i] || now < gOverviewHudHoldUntil[i];
    gOverviewHudFade[i] += up ? in : -out;
    if (gOverviewHudFade[i] < 0.0f) gOverviewHudFade[i] = 0.0f;
    if (gOverviewHudFade[i] > 1.0f) gOverviewHudFade[i] = 1.0f;
  }
}

/* What one panel is actually drawn at: its setting, closed towards solid by
   however far it has faded up under the pointer. */
static int hudHoverTransparency(int transparency, OverviewHudPanel panel) {
  float fade = gOverviewHudFade[panel];
  return (int)((float)transparency * (1.0f - fade) + 0.5f);
}

/* The status column's rows plus its divider, which is the most pieces any one
   panel is made of. */
#define HUD_BACKING_MAX_PIECES (OVERVIEW_HUD_COUNT + 1)

/* Fill the parts of one panel's backing that none of its artwork covers. A
   translucent panel is blended over what is under it, so black left under the
   artwork would darken the map through it a second time and the panel would
   come out less see-through than it was set to. The gaps between the pieces
   still want the backing, and this fills those and nothing else.

   Swept in bands: every piece's top and bottom edge cuts the panel into
   horizontal bands, and on each band the pieces there leave open runs to
   their left, between them and to their right. Both counts are small, so the
   sort is a plain insertion and the run walk rescans the pieces. */
static void hudFillPanelBacking(const SDL_FRect *area, const SDL_FRect *pieces,
                                int n, Uint8 alpha) {
  float edges[2 * HUD_BACKING_MAX_PIECES + 2];
  int   ne     = 0;
  float left   = area->x;
  float right  = area->x + area->w;
  float top    = area->y;
  float bottom = area->y + area->h;

  if (area->w <= 0.0f || area->h <= 0.0f) return;
  if (n > HUD_BACKING_MAX_PIECES) n = HUD_BACKING_MAX_PIECES;

  edges[ne++] = top;
  edges[ne++] = bottom;
  for (int i = 0; i < n; i++) {
    float e0 = pieces[i].y;
    float e1 = pieces[i].y + pieces[i].h;
    if (e0 > top && e0 < bottom) edges[ne++] = e0;
    if (e1 > top && e1 < bottom) edges[ne++] = e1;
  }
  for (int i = 1; i < ne; i++) {
    float v = edges[i];
    int   j = i - 1;
    while (j >= 0 && edges[j] > v) {
      edges[j + 1] = edges[j];
      j--;
    }
    edges[j + 1] = v;
  }

  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, alpha);
  for (int b = 0; b + 1 < ne; b++) {
    float y0  = edges[b];
    float y1  = edges[b + 1];
    float mid = (y0 + y1) * 0.5f;
    float x   = left;
    if (y1 <= y0) continue;
    /* The pieces on this band, taken left to right. Each step moves x past
       the piece it just found, so the walk always ends. */
    for (;;) {
      const SDL_FRect *next = NULL;
      for (int i = 0; i < n; i++) {
        const SDL_FRect *p = &pieces[i];
        if (mid < p->y || mid >= p->y + p->h) continue;  /* not on this band */
        if (p->x + p->w <= x) continue;                  /* already behind us */
        if (next == NULL || p->x < next->x) next = p;
      }
      if (next == NULL) break;
      if (next->x > x) {
        SDL_FRect r = { x, y0, next->x - x, y1 - y0 };
        SDL_RenderFillRect(gRenderer, &r);
      }
      x = next->x + next->w;
      if (x >= right) break;
    }
    if (x < right) {
      SDL_FRect r = { x, y0, right - x, y1 - y0 };
      SDL_RenderFillRect(gRenderer, &r);
    }
  }
}

/* A thin chrome frame just outside one HUD backing rect, in the background
   art's greys: a light line on the outside, the chrome grey as the body, a
   dark line against the backing — the classic window bevel at HUD scale.
   The panel's own opacity comes in as alpha, so the frame fades with what it
   frames. The caller leaves the draw blend mode on BLEND, which an alpha of
   255 comes out of unchanged. */
static void sdl3DrawOverviewHudFrame(const SDL_FRect *r, float scale,
                                     Uint8 alpha) {
  int body = (int)SDL_ceilf(2.0f * scale);
  if (body < 2) body = 2;
  int rings = body + 2;   /* + the light outer and dark inner lines */
  for (int i = 1; i <= rings; i++) {
    if (i == 1) {
      SDL_SetRenderDrawColor(gRenderer, 49, 49, 49, alpha);
    } else if (i == rings) {
      SDL_SetRenderDrawColor(gRenderer, 165, 165, 165, alpha);
    } else {
      SDL_SetRenderDrawColor(gRenderer, 107, 107, 107, alpha);
    }
    SDL_FRect o = { r->x - (float)i, r->y - (float)i,
                    r->w + 2.0f * (float)i, r->h + 2.0f * (float)i };
    SDL_RenderRect(gRenderer, &o);
  }
}

/* In-window Map Overview: the whole game window is the map, and neither the
   classic 15x15 view nor the chrome is drawn. The view renders at window size
   into its own offscreen and is blitted straight to the window — going through
   gGameRenderTarget would letterbox the map to the 515:325 chrome aspect. The
   status panels and the newswire go over the map afterwards, as slices of a
   classic frame drawn offscreen alongside the view.

   This is the first half, called inside the frame lock: it settles the size
   and the HUD layout, fills the snapshot and renders the HUD's source frame,
   then leaves the drawing to sdl3DrawFlushOverviewInWindow. */
static void sdl3DrawOverviewInWindowFrame(ClientSim *cs, bool showPillLabels,
                                          bool showBaseLabels) {
  /* Stale the moment this frame starts: every way out below either lays a new
     HUD out or draws none at all. A frame prepared and not yet drawn is
     dropped the same way; the one being prepared replaces it. */
  gOverviewHudValid    = FALSE;
  gOverviewPrepPending = FALSE;
#if defined(WINBOLO_SCENE3D)
  gScene3dBuildStrip   = FALSE;
#endif

  int ww = 0, wh = 0;
  {
    SDL_RendererLogicalPresentation logMode;
    SDL_GetRenderLogicalPresentation(gRenderer, &ww, &wh, &logMode);
    if (ww <= 0 || wh <= 0 || logMode == SDL_LOGICAL_PRESENTATION_DISABLED) {
      SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
    }
  }

  /* Zero when the menu bar is hidden (controller mode) so the map fills the
     freed top strip — same expression the classic blit uses. */
  float menuBarHeight = uiShouldUseControllerMode() ? 0.0f : (float)MENU_BAR_HEIGHT;
  int w = ww;
  int h = (int)((float)wh - menuBarHeight);
  float mapX = 0.0f;
  /* The iOS tablet layout: the map takes the game view's rect, which the
     classic frame drawn just before this one has set. menuBarHeight carries
     the rect's top from here on, as it carries the menu bar's height on the
     desktop. */
  bool inTablet = overviewInTabletView();
  bool tabletMapFull = inTablet && sdl3DrawIsTabletMapFullScreen();
#if defined(__IPHONEOS__) || defined(__ANDROID__)
  if (!inTablet) {
    /* The mobile tablets' desktop layout: the map stays inside the safe
       area. */
    float l = 0, t = 0, r = 0, b = 0;
    sdl3GetSafeAreaInsets(&l, &t, &r, &b);
    mapX           = l;
    menuBarHeight += t;
    w              = (int)((float)ww - l - r);
    h              = (int)((float)wh - menuBarHeight - b);
  }
#endif
  /* In the touch layout's full screen the map takes the whole screen, edge to
     edge: under the safe area insets too, since only the controls drawn over
     it need keeping clear of them. */
  if (tabletMapFull) {
    mapX          = 0.0f;
    menuBarHeight = 0.0f;
    w             = ww;
    h             = wh;
  } else if (inTablet) {
    mapX          = (float)gTabletVpX;
    menuBarHeight = (float)gTabletVpY;
    w             = gTabletVpW;
    h             = gTabletVpH;
  }
  /* The 3D scene in the classic window: it takes the 15x15 play field of the
     classic frame drawn just before this, where that frame's blit put it, and
     the classic panels round it are the HUD. */
  bool inClassic = !inTablet && (scene3dInClassic() || scene3dFlatClassic());
  if (inClassic) {
    float gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    if (!sdl3DrawGetMainViewGameRect(&gx, &gy, &gw, &gh, NULL, NULL) ||
        !sdl3DrawGameToRenderCoords(gx, gy, &x0, &y0) ||
        !sdl3DrawGameToRenderCoords(gx + gw, gy + gh, &x1, &y1)) {
      return;
    }
    /* Whole pixels covering the whole field, so none of the classic frame's
       own squares shows along an edge. */
    mapX          = SDL_floorf(x0);
    menuBarHeight = SDL_floorf(y0);
    w             = (int)(SDL_ceilf(x1) - mapX);
    h             = (int)(SDL_ceilf(y1) - menuBarHeight);
  }
#if defined(WINBOLO_SCENE3D)
  /* Photo mode's picture takes the whole window, under the menu bar's place
     too, outside the touch layout (where photo mode is not offered). */
  const bool photoWhole = gScene3dPhoto.on && gScene3dOn && !inTablet;
  if (photoWhole) {
    mapX          = 0.0f;
    menuBarHeight = 0.0f;
    w             = ww;
    h             = wh;
  }
#else
  const bool photoWhole = FALSE;
#endif
  if (w < 1 || h < 1) return;

  /* The classic draw loads the atlas lazily on its way past; this branch
     never gets there, so it loads it itself. */
  sdl3LoadTiles();

  if (!gOverviewView) gOverviewView = overviewViewCreate();
  if (!gOverviewView) return;
  if (!gOverviewSnapshot) gOverviewSnapshot = overviewSnapshotCreate();
  if (!gOverviewSnapshot) return;

  /* The microphone row is only laid out on a connection that would carry
     voice: on any other an indicator says nothing, and the column comes out a
     row shorter rather than carrying a gap where one would have gone. */
#if defined(WINBOLO_VOICE)
  bool  voiceWanted       = voiceIsEnabled() && voiceConnectionCarriesVoice();
  bool  voiceMuted        = voiceIsSelfMuted();
  bool  voiceTransmitting = voiceIsTransmitting();
  float voiceLevel        = voiceGetInputMeter();
#else
  bool  voiceWanted       = FALSE;
  bool  voiceMuted        = FALSE;
  bool  voiceTransmitting = FALSE;
  float voiceLevel        = 0.0f;
#endif

  /* What the panels cover, before the draw that has to work around it: a tank
     respawning behind the newswire or under the status column is scrolled into
     the clear, and only the view knows when that has happened. The layout is
     arithmetic on the size alone, so it can be had this early; whether the
     panels are drawn at all is settled below, and an edge is counted whole —
     the strip a panel sits in rather than the artwork's own rect, which is
     what keeps the sums to three numbers.

     The newswire is counted where it is laid out, not where the slide has it:
     it comes back up on the next message, and a tank parked in the strip it
     covers would be behind it as soon as anyone said anything. */
  OverviewHudLayout hud;
  /* The tablet layout has its own controls, status grids and newswire round
     the game view, so the map there carries no HUD of its own. */
  /* Nor does the 3D scene in the classic window, which has the classic
     window's own panels round it. */
  bool haveHud = !inTablet && !inClassic && !photoWhole &&
                 overviewHudLayout(w, h, voiceWanted, &hud);
#if defined(WINBOLO_SCENE3D)
  /* The full screen map goes without its panels in a window too small for
     them at a scale that reads well, since the classic view is a key away.
     The 3D view is played in, so it takes them smaller over not at all. */
  if (!haveHud && !inTablet && !inClassic && !photoWhole && gScene3dOn) {
    haveHud = overviewHudLayoutMinScale(w, h, voiceWanted,
                                        SCENE3D_HUD_MIN_SCALE, &hud);
  }
#endif
  if (haveHud) {
    overviewViewSetHudInsets(gOverviewView,
                             hud.buildX + hud.buildW,
                             0.0f,
                             (float)w - hud.columnX,
                             (float)h - hud.newswireY);
  } else if (tabletMapFull) {
    /* The gutters either side of the square hold the controls, so a tank
       brought into the picture is brought into the square between them. */
    overviewViewSetHudInsets(gOverviewView, (float)gTabletVpX, 0.0f,
                             (float)(w - gTabletVpX - gTabletVpW), 0.0f);
  } else {
    overviewViewSetHudInsets(gOverviewView, 0.0f, 0.0f, 0.0f, 0.0f);
  }

  /* Everything the map render reads from the sim, taken while the lock is
     held. The render itself runs from this copy in the second half. */
  clientSimFillOverviewSnapshot(cs, gOverviewSnapshot);
#if defined(WINBOLO_SCENE3D)
  scene3dTakeDeath(cs);
  gScene3dFreeSteering = clientSimGetFreeSteering(cs);
  scene3dTakeWindow(cs);
#endif

  /* The HUD's source frame reads alliances and counts out of the sim, so it
     stays on this side of the lock. It swaps the render target and puts it
     back, so it is still ahead of anything drawn to the window. */
  bool drawHud = haveHud &&
                 hudSourceRender(cs, showPillLabels, showBaseLabels);

  /* The touch layout's status grids, which its full screen map covers the
     classic frame's copy of. Same reason to be on this side of the lock. */
  gOverviewPrepGrids = tabletMapFull && tabletGridsRender(cs);

  /* The item view's caption, for the same reason: it is the one read of the
     sim the drawing half would otherwise make. */
  gOverviewPrepHaveLabel =
      sdl3DrawGetItemViewLabel(cs, gOverviewPrepLabel,
                               sizeof(gOverviewPrepLabel));

#if defined(WINBOLO_SCENE3D)
  /* The classic view's start delay countdown, on the terms it shows it: read
     here, as the rest of the frame's sim reads are, for the 3D picture to
     carry. */
  gOverviewPrepStartDelay = clientSimGetGmeStartDelay(cs);
  gOverviewPrepNotice = scene3dMarksNotice(gOverviewPrepStartDelay);
#endif

  gOverviewPrepVoiceWanted       = voiceWanted;
  gOverviewPrepVoiceMuted        = voiceMuted;
  gOverviewPrepVoiceTransmitting = voiceTransmitting;
  gOverviewPrepVoiceLevel        = voiceLevel;
  gOverviewPrepVoiceEveryone     = clientSimGetVoiceEveryone(cs);

  gOverviewPrepW       = w;
  gOverviewPrepH       = h;
  gOverviewPrepMenuBar = menuBarHeight;
  gOverviewPrepX       = mapX;
  gOverviewPrepInTablet = inTablet;
  gOverviewPrepInClassic = inClassic;
  gOverviewPrepFlat = scene3dFlat();
  if (haveHud) gOverviewPrepHud = hud;
  gOverviewPrepDrawHud = drawHud;
  gOverviewPrepPending = TRUE;
}

/* The second half of the in-window frame: the map render, the window blit and
   the HUD panels over it, from what the first half prepared. Runs after the
   frame lock is released, so the render's target switches and the flushes
   they force are outside it. Nothing here reads the sim. A no-op when no
   frame is waiting. */
void sdl3DrawFlushOverviewInWindow(void) {
  if (!gOverviewPrepPending) return;
  gOverviewPrepPending = FALSE;
  if (!gRenderer || !gOverviewView || !gOverviewSnapshot) return;

  int   w             = gOverviewPrepW;
  int   h             = gOverviewPrepH;
  float menuBarHeight = gOverviewPrepMenuBar;
  float mapX          = gOverviewPrepX;
  bool  drawHud       = gOverviewPrepDrawHud;
  bool  voiceWanted   = gOverviewPrepVoiceWanted;
  OverviewHudLayout hud = gOverviewPrepHud;

  SDL_Texture *sceneTex = NULL;
  /* The map drawn over the 3D scene while the one hands over to the other,
     and how much of the picture it is. */
  SDL_Texture *mapOverTex = NULL;
  float mapOverShare = 0.0f;
  bool  mapDrawn = FALSE;
  bool  scene3dMarks = TRUE;
#if defined(WINBOLO_SCENE3D)
  /* The change to the full screen map and back (scene3d_handover.h): this
     frame of it, over the map as its camera has it. */
  Scene3dHandoverShow show;
  Scene3dHandoverMap  onMap;
  {
    const OverviewCamera *oc = overviewViewCamera(gOverviewView);
    onMap.centreX = oc->cx;
    onMap.centreY = oc->cy;
    onMap.squarePx = (float)OVERVIEW_TILE_PX * overviewCameraZoomScale(oc);
  }
  scene3dHandoverShowOf(&gScene3dHandover, &onMap, (float)h, &show);
  bool handover = gScene3dOn && gScene3dView != NULL && show.active;
  if (handover) {
    /* The map first: wherever its camera has gone this frame, following the
       tank or held where the player left it, is where the 3D camera looks
       down from, at the height that gives the map's square size, so the two
       pictures lie square on square. */
    overviewViewRenderOffscreen(gOverviewView, gRenderer, gTilesTex, gSheetScale,
                                gSpritesTex, gSpriteAtlas,
                                gCrosshairTex, w, h, gOverviewSnapshot, true);
    mapDrawn = TRUE;
    const OverviewCamera *oc = overviewViewCamera(gOverviewView);
    onMap.centreX = oc->cx;
    onMap.centreY = oc->cy;
    onMap.squarePx = (float)OVERVIEW_TILE_PX * overviewCameraZoomScale(oc);
    scene3dHandoverShowOf(&gScene3dHandover, &onMap, (float)h, &show);
  }
  if (gScene3dView != NULL) {
    scene3dViewHandover(gScene3dView, handover ? &show : NULL, &onMap);
  }
  /* The 2D view drawn by the 3D view: framed on the squares the 2D view
     shows, with its marks over the picture. In the classic window those
     are the play field's, read by the frame's first half. In the full
     screen map's place the map goes first, with its marks alone, wherever
     its camera has gone this frame, and its picture is framed from that
     camera; zoomed out to where the map draws its squares plainly the 2D
     map is drawn. */
  SDL_Texture *flatMarks = NULL;
  gFlatFrameOn = FALSE;
  if (gOverviewPrepFlat && !gScene3dOn) {
    if (gOverviewPrepInClassic) {
      gFlatFrameOn = TRUE;
      gFlatFrameX = gFlatClassicX;
      gFlatFrameY = gFlatClassicY;
      gFlatFrameTall = (float)MAIN_SCREEN_SIZE_Y;
      flatMarks = gFlatMarksDrawn ? gFlatMarksTex : NULL;
    } else if (!overviewViewDrawsSimple(gOverviewView, true)) {
      overviewViewSetMarksOnly(gOverviewView, true);
      overviewViewRenderOffscreen(gOverviewView, gRenderer, gTilesTex,
                                  gSheetScale, gSpritesTex, gSpriteAtlas,
                                  gCrosshairTex, w, h, gOverviewSnapshot,
                                  true);
      overviewViewSetMarksOnly(gOverviewView, false);
      flatMarks = overviewViewGetTexture(gOverviewView);
      /* The picture's middle and height in map squares, from where the map
         put square 0,0 and its size at this zoom. */
      const OverviewCamera *oc = overviewViewCamera(gOverviewView);
      float squarePx = (float)OVERVIEW_TILE_PX * overviewCameraZoomScale(oc);
      float zeroX = 0.0f, zeroY = 0.0f;
      overviewCameraWorldToScreen(oc, w, h, 0.0f, 0.0f, &zeroX, &zeroY);
      if (squarePx > 0.0f) {
        gFlatFrameOn = TRUE;
        gFlatFrameX = ((float)w * 0.5f - zeroX) / squarePx;
        gFlatFrameY = ((float)h * 0.5f - zeroY) / squarePx;
        gFlatFrameTall = (float)h / squarePx;
      }
    }
  }
  if ((gScene3dOn && (!handover || show.scene)) || gFlatFrameOn) {
    sceneTex = scene3dFrame(w, h);
  }
  if (sceneTex == NULL) flatMarks = NULL;
  gScene3dSnapDrawn = sceneTex != NULL;
  if (sceneTex != NULL && gScene3dPicturePath[0] != '\0') {
    scene3dSavePicture(sceneTex, w, h);
  }
  scene3dPhotoShotStep(sceneTex != NULL);
  /* From the start of the fade the map has the pointer, and the panels, the
     pings and the blackout are its own. */
  scene3dMarks = !(handover && show.mapHasInput);
  if (sceneTex != NULL && mapDrawn && show.fade > 0.0f) {
    mapOverTex = overviewViewGetTexture(gOverviewView);
    mapOverShare = show.fade;
  }
  /* Over the 3D scene the build strip is the view's own, drawn by the ImGui
     overlay from these pictures, and the classic slice below is left out. */
  gScene3dBuildStrip = sceneTex != NULL && gScene3dOn && scene3dMarks &&
                       drawHud && scene3dPrepareBuildStrip(&hud);
  bool build3d = gScene3dBuildStrip;
#else
  bool build3d = FALSE;
#endif
  /* The web's 3D picture is in the map's place (src/wasm/web3d.c): the map
     is neither drawn nor put up under it. While the view is still prepared,
     or was not shown last frame, the map is drawn. */
  bool web3dUp = FALSE;
#if defined(__EMSCRIPTEN__)
  web3dUp = web3dPictureUp();
#endif
  /* In the classic window a frame with no scene leaves the classic view
     drawn under it showing, rather than the map. */
  if (sceneTex == NULL && !mapDrawn && !web3dUp && !gOverviewPrepInClassic) {
    overviewViewRenderOffscreen(gOverviewView, gRenderer, gTilesTex, gSheetScale,
                                gSpritesTex, gSpriteAtlas,
                                gCrosshairTex, w, h, gOverviewSnapshot, true);
  }

  if (drawHud) {
    Uint64 now = SDL_GetTicks();

    hudStepHoverFades(now);

    /* Slide the newswire: wanted on screen while its text has changed within
       the hold time, off the bottom edge otherwise. The offset moves the
       backing, the chrome frame, the slice and the click rect together, so
       everything below reads the adjusted rects. */
    float newsSlide = sdl3DrawNewswireSlideStep();
    if (newsSlide > 0.0f) {
      /* Far enough down that the chrome frame's outer line leaves too. */
      float travel = hud.newswireH + SDL_ceilf(2.0f * hud.scale) + 3.0f;
      float off    = newsSlide * travel;
      hud.newswireY += off;
      hud.el[OVERVIEW_HUD_NEWSWIRE].dstY += off;
    }
    gOverviewHud      = hud;
    gOverviewHudValid = TRUE;
  }

  /* In the tablet layout the classic frame has already drawn the chrome and
     the controls' backing round the game view, and the map covers the view,
     so there is nothing to clear. The 3D scene in the classic window is the
     same: the classic frame is round it. */
  if (!gOverviewPrepInTablet && !gOverviewPrepInClassic) {
    SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
    SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */
  }

  SDL_Texture *tex = web3dUp  ? NULL
                   : sceneTex ? sceneTex
                   : gOverviewPrepInClassic ? NULL
                   : overviewViewGetTexture(gOverviewView);
  if (tex) {
    SDL_FRect dest = { mapX, menuBarHeight, (float)w, (float)h };
    /* BLENDMODE_NONE for the same reason the classic blit uses it: alpha
       below 255 left in a render target would composite semi-transparent. */
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(gRenderer, tex, NULL, &dest);
#if defined(WINBOLO_SCENE3D)
    if (sceneTex != NULL && scene3dMarks) {
      /* Photo mode's picture has nothing over it but the black of a death. */
      if (!gScene3dPhoto.on) {
        scene3dDrawPings(&dest);
        scene3dDrawScnMarkers(&dest);
        /* The 2D view's own marks, drawn as it draws them. */
        if (flatMarks != NULL) {
          SDL_SetTextureBlendMode(flatMarks, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
          SDL_RenderTexture(gRenderer, flatMarks, NULL, &dest);
        }
        /* Before the blackout, so a death takes it down with the rest of
           the picture, as on the full screen map. */
        if (overviewSnapshotInItemView(gOverviewSnapshot)) {
          scene3dDrawItemViewBorder(&dest);
        }
      }
      scene3dDrawDeathBlackout(&dest);
      /* The way back out of a death, after the blackout as on the full
         screen map: the two are ends of the same edge. */
      scene3dDrawRespawn(&dest, !gScene3dPhoto.on);
      if (!gScene3dPhoto.on) {
        scene3dDrawNotice(&dest);
      }
    } else {
      /* A frame with no 3D picture of the game breaks the run of frames the
         respawn is told from: the next one starts afresh, so a tank that
         came back while the picture was elsewhere is not met with a ring. */
      SDL_zero(gScene3dRespawn);
    }
    if (mapOverTex != NULL) {
      scene3dViewCrossFade(gRenderer, mapOverTex, &dest, mapOverShare);
    }
#endif
    /* Both halves work from this rect: the ImGui side puts its pan item and
       status strip over exactly these numbers. */
    gOverviewRect = dest;
  }
#if defined(__EMSCRIPTEN__)
  if (web3dShowing()) {
    /* The web's 3D view in the map's place: a slice of its preparing while
       the map shows, then its picture, which the panels below go over. */
    SDL_FRect dest = { mapX, menuBarHeight, (float)w, (float)h };
    gOverviewRect = dest;
    web3dGameFrame(gRenderer, &dest);
  }
#endif

  /* The touch layout's status grids over its full screen map, at the status
     panel's transparency: a straight copy when it is solid, as the HUD's
     pieces get, and blended at its alpha otherwise. The tablet frames round
     them are the ImGui overlay's (sdl3imgui_tablet.cpp). */
  if (gOverviewPrepGrids && gTabletGridsTex) {
    Uint8 alpha = hudPanelAlpha(gOverviewStatusTransparency);
    if (alpha == 255) {
      SDL_SetTextureBlendMode(gTabletGridsTex, SDL_BLENDMODE_NONE);
    } else {
      SDL_SetTextureBlendMode(gTabletGridsTex, SDL_BLENDMODE_BLEND);
      SDL_SetTextureAlphaMod(gTabletGridsTex, alpha);
    }
    for (int i = 0; i < 3; i++) {
      SDL_RenderTexture(gRenderer, gTabletGridsTex, &gOverviewPrepGridSrc[i],
                        &gOverviewPrepGridDst[i]);
    }
    SDL_SetTextureAlphaMod(gTabletGridsTex, 255);
    SDL_SetTextureBlendMode(gTabletGridsTex, SDL_BLENDMODE_NONE);
  }

  /* The touch layout's newswire over its map, in the square or full screen. */
  if (gOverviewPrepInTablet) tabletNewswireDraw();

  if (drawHud) {
    /* The layout works in map-rect pixels; the rect starts below the menu bar. */
    float originX = mapX;
    float originY = menuBarHeight;

    /* Each panel's share of every colour it is drawn in: its setting, less
       whatever the pointer resting on it has taken back towards solid. */
    int colTrans   = hudHoverTransparency(gOverviewStatusTransparency,
                                          OVERVIEW_HUD_PANEL_STATUS);
    int buildTrans = hudHoverTransparency(gOverviewBuildTransparency,
                                          OVERVIEW_HUD_PANEL_BUILD);
    int newsTrans  = hudHoverTransparency(gOverviewNewsTransparency,
                                          OVERVIEW_HUD_PANEL_NEWSWIRE);

    Uint8 colAlpha       = hudPanelAlpha(colTrans);
    Uint8 buildAlpha     = hudPanelAlpha(buildTrans);
    Uint8 newsAlpha      = hudPanelAlpha(newsTrans);
    Uint8 colBackAlpha   = hudBackingAlpha(colTrans);
    Uint8 buildBackAlpha = hudBackingAlpha(buildTrans);
    Uint8 newsBackAlpha  = hudBackingAlpha(newsTrans);
#if defined(WINBOLO_SCENE3D)
    gScene3dBuildAlpha = (float)buildAlpha / 255.0f;
#endif

    SDL_FRect colBack = { originX + hud.columnX, originY + hud.columnY,
                          hud.columnW, hud.columnH };
    SDL_FRect buildBack = { originX + hud.buildX, originY + hud.buildY,
                            hud.buildW, hud.buildH };
    SDL_FRect newsBack = { originX + hud.newswireX, originY + hud.newswireY,
                           hud.newswireW, hud.newswireH };
    SDL_FRect divider = { originX + hud.dividerX, originY + hud.dividerY,
                          hud.dividerW, hud.dividerH };

    /* Read before the backing is filled: the indicator's own box is what
       covers that corner of the column, and until the first man-status update
       arrives there is no box and the backing has the corner to itself. */
    bool     manDead  = false;
    TURNTYPE manAngle = 0;
    bool     haveMan  = sdl3DrawGetManStatusState(&manDead, &manAngle);
    /* Over the 3D scene the indicator is the disc that turns with the camera
       (sdl3DrawManCompassShape), which is a compass too and so is drawn with
       the builder in the tank as well. The full screen map keeps the classic
       ring. */
#if defined(WINBOLO_SCENE3D)
    const Scene3dCamera *manCamera =
        (sceneTex != NULL && gScene3dOn && scene3dMarks)
            ? scene3dViewCamera(gScene3dView) : NULL;
#endif
    bool manBox = haveMan;
#if defined(WINBOLO_SCENE3D)
    if (manCamera != NULL) manBox = true;
#endif

    /* Blended for the whole HUD: a panel left solid is drawn at an alpha of
       255, which comes out exactly as it did with blending off. */
    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);

    /* Translucent backing, so the map still reads between the panels — in
       the gaps its artwork leaves and nowhere else. */
    {
      SDL_FRect pieces[HUD_BACKING_MAX_PIECES];
      int n = 0;
      for (int i = 0; i < OVERVIEW_HUD_COUNT; i++) {
        if (i == OVERVIEW_HUD_NEWSWIRE || i == OVERVIEW_HUD_BUILDSELECT) {
          continue;
        }
        if (i == OVERVIEW_HUD_MANSTATUS && !manBox) continue;
        /* The microphone is never a piece. A piece is artwork that covers its
           whole rect, so the backing is left out from under it. The
           microphone is a glyph with nothing between its strokes, and left
           out of the backing its square showed the map undarkened, as a
           lighter box in the column. */
        if (i == OVERVIEW_HUD_VOICE) continue;
        pieces[n].x = originX + hud.el[i].dstX;
        pieces[n].y = originY + hud.el[i].dstY;
        pieces[n].w = hud.el[i].dstW;
        pieces[n].h = hud.el[i].dstH;
        n++;
      }
      pieces[n++] = divider;
      hudFillPanelBacking(&colBack, pieces, n, colBackAlpha);

      /* Each of the other two is one piece of artwork. The build strip's
         fills its backing exactly, so nothing is left to fill; the
         newswire's leaves the margin the layout put round it. */
      if (!build3d) {
        pieces[0].x = originX + hud.el[OVERVIEW_HUD_BUILDSELECT].dstX;
        pieces[0].y = originY + hud.el[OVERVIEW_HUD_BUILDSELECT].dstY;
        pieces[0].w = hud.el[OVERVIEW_HUD_BUILDSELECT].dstW;
        pieces[0].h = hud.el[OVERVIEW_HUD_BUILDSELECT].dstH;
        hudFillPanelBacking(&buildBack, pieces, 1, buildBackAlpha);
      }

      pieces[0].x = originX + hud.el[OVERVIEW_HUD_NEWSWIRE].dstX;
      pieces[0].y = originY + hud.el[OVERVIEW_HUD_NEWSWIRE].dstY;
      pieces[0].w = hud.el[OVERVIEW_HUD_NEWSWIRE].dstW;
      pieces[0].h = hud.el[OVERVIEW_HUD_NEWSWIRE].dstH;
      hudFillPanelBacking(&newsBack, pieces, 1, newsBackAlpha);
    }

    /* The chrome edging the classic window puts around its panels; the
       newswire strip sits on the bottom edge, so its bottom line is
       clipped by the window and the rest frames it. */
    sdl3DrawOverviewHudFrame(&colBack, hud.scale, colAlpha);
    if (!build3d) sdl3DrawOverviewHudFrame(&buildBack, hud.scale, buildAlpha);
    sdl3DrawOverviewHudFrame(&newsBack, hud.scale, newsAlpha);

    /* The ridge across the column between the base bars and the tank bars,
       in the same greys as the frames: grey body, light top, dark bottom. */
    {
      SDL_SetRenderDrawColor(gRenderer, 107, 107, 107, colAlpha);
      SDL_RenderFillRect(gRenderer, &divider);
      SDL_FRect edge = { divider.x, divider.y, divider.w, 1.0f };
      SDL_SetRenderDrawColor(gRenderer, 165, 165, 165, colAlpha);
      SDL_RenderFillRect(gRenderer, &edge);
      edge.y = divider.y + divider.h - 1.0f;
      SDL_SetRenderDrawColor(gRenderer, 49, 49, 49, colAlpha);
      SDL_RenderFillRect(gRenderer, &edge);
    }

    /* Linear filtering because the column is a downscale from gZoomFactor to
       the fit scale, and nearest aliases the panel artwork and the digits. */
    SDL_SetTextureScaleMode(gHudSrcTex, SDL_SCALEMODE_LINEAR);
    for (int i = 0; i < OVERVIEW_HUD_COUNT; i++) {
      const OverviewHudElement *e = &hud.el[i];
      /* Every other element is artwork or text, which resamples from the
         source frame's zoom to the fit scale well enough. The LGM indicator
         is strokes — a ring one pixel wide and a line — and rescaling those
         is what loses them: the ring comes out uneven, bright where it landed
         on pixel centres and grey where it straddled two. It is drawn below
         at the scale it is shown at instead. */
      if (i == OVERVIEW_HUD_MANSTATUS) continue;
      /* The microphone carries no slice of the source frame — it is an icon
         of its own, drawn below. */
      if (i == OVERVIEW_HUD_VOICE) continue;
      /* Over the 3D scene the build strip is the ImGui overlay's. */
      if (i == OVERVIEW_HUD_BUILDSELECT && build3d) continue;
      /* A solid panel keeps the straight copy the classic panel blits use.
         A translucent one goes through the blend instead, where the source
         frame's own alpha — 255 everywhere it was drawn — leaves the mod to
         set the panel's opacity on its own. */
      Uint8 elemAlpha = (i == OVERVIEW_HUD_NEWSWIRE)    ? newsAlpha
                      : (i == OVERVIEW_HUD_BUILDSELECT) ? buildAlpha
                                                        : colAlpha;
      if (elemAlpha == 255) {
        SDL_SetTextureBlendMode(gHudSrcTex, SDL_BLENDMODE_NONE);
      } else {
        SDL_SetTextureBlendMode(gHudSrcTex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(gHudSrcTex, elemAlpha);
      }
      SDL_FRect src = { (float)(e->srcX * gZoomFactor), (float)(e->srcY * gZoomFactor),
                        (float)(e->srcW * gZoomFactor), (float)(e->srcH * gZoomFactor) };
      SDL_FRect dst = { originX + e->dstX, originY + e->dstY, e->dstW, e->dstH };
      SDL_RenderTexture(gRenderer, gHudSrcTex, &src, &dst);
    }
    /* Put back for every other user of the source frame and for the next
       frame's blits. */
    SDL_SetTextureAlphaMod(gHudSrcTex, 255);
    SDL_SetTextureBlendMode(gHudSrcTex, SDL_BLENDMODE_NONE);

    /* The LGM indicator, drawn rather than copied. The black behind it stands
       in for the cleared texture the classic view blits, so the box reads the
       same as the artwork either side of it — at the column's opacity, like
       the rest of it. Its stroke is half a source pixel, which is the one
       pixel the classic view draws at zoom 2 and keeps the ring the same
       weight against the circle as the HUD scales up. */
    if (manBox) {
      const OverviewHudElement *e = &hud.el[OVERVIEW_HUD_MANSTATUS];
      float stroke = hud.scale * 0.5f;
      if (stroke < 1.0f) stroke = 1.0f;

      SDL_FRect box = { originX + e->dstX, originY + e->dstY,
                        e->dstW, e->dstH };
      SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, colAlpha);
      SDL_RenderFillRect(gRenderer, &box);
#if defined(WINBOLO_SCENE3D)
      if (manCamera != NULL) {
        int state = !haveMan ? MAN_COMPASS_IN_TANK
                  : manDead  ? MAN_COMPASS_DEAD
                             : MAN_COMPASS_OUT;
        sdl3DrawManCompass(&box, hud.scale, stroke, state, manAngle,
                           manCamera->yaw, manCamera->pitch, colAlpha);
      } else
#endif
      {
        sdl3DrawManStatusShape(box.x, box.y, hud.scale, stroke, manDead,
                               manAngle, colAlpha);
      }
    }

#if defined(WINBOLO_VOICE)
    /* Whether your own microphone is muted, and how loud you are into it.
       Full screen has no menu bar, so this is the only place the mute key has
       anything to show for itself.

       The layout works in floats, as it must to keep the column's one scale
       across every row. The icon is rasterized at a whole number of pixels
       instead, so the size is rounded here and the square recentred in the
       rect the layout produced — landing it on a half pixel would blur it
       back exactly as much as scaling it would have. */
    if (voiceWanted) {
      const OverviewHudElement *e = &hud.el[OVERVIEW_HUD_VOICE];
      int px = (int)roundf(e->dstW);
      if (px > 0) {
        float x = originX + e->dstX + (e->dstW - (float)px) * 0.5f;
        float y = originY + e->dstY + (e->dstH - (float)px) * 0.5f;
        /* Read off what the first half stashed. This half asks the voice
           module nothing. */
        MicIndicatorState mic;
        mic.muted        = gOverviewPrepVoiceMuted;
        mic.transmitting = gOverviewPrepVoiceTransmitting;
        mic.everyone     = gOverviewPrepVoiceEveryone;
        mic.level        = gOverviewPrepVoiceLevel;
        micIndicatorDraw(roundf(x), roundf(y), px, &mic, colAlpha);
      }
    }
#endif

    /* Back to how the rest of the frame draws, and how the next frame's
       source render expects to find it. */
    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
  }

  /* Name the item view across the bottom. The yellow border round the picture
     (overview_view.cpp) says one is on; this says which. Drawn by the host
     rather than into the offscreen for two reasons: the font's textures belong
     to the renderer that made them, and only here is it known where the
     newswire has slid to this frame. The text was read in the first half. */
  {
    const char *label = gOverviewPrepLabel;
    int textW = 0;
    int textH = 0;
    if (gFontMsg && gOverviewPrepHaveLabel &&
        TTF_GetStringSize(gFontMsg, label, 0, &textW, &textH)) {
      /* The text rides on the newswire strip's top edge, so chat never covers
         it; hud.newswireY already carries the slide offset. Once the strip has
         slid fully away its recorded top is below the window, so the bottom of
         the map rect is what the text comes to rest against. */
      float bottom = menuBarHeight + (float)h;
      if (drawHud && menuBarHeight + hud.newswireY < bottom) {
        bottom = menuBarHeight + hud.newswireY;
      }
      float ty = bottom - OVERVIEW_ITEM_LABEL_GAP - (float)textH;
      float tx = mapX + ((float)w - (float)textW) * 0.5f;

      /* The text sits over terrain of any colour, so it gets the same
         translucent backing as the HUD panels and the zoom readout. */
      SDL_FRect back = { tx - OVERVIEW_ITEM_LABEL_PAD,
                         ty - OVERVIEW_ITEM_LABEL_PAD,
                         (float)textW + 2.0f * OVERVIEW_ITEM_LABEL_PAD,
                         (float)textH + 2.0f * OVERVIEW_ITEM_LABEL_PAD };
      SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 160);
      SDL_RenderFillRect(gRenderer, &back);
      SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);

      SDL_Color white = {200, 200, 200, 255};
      sdl3DrawStatusRenderText(gFontMsg, label, white, tx, ty);
    }
  }

  sdl3DrawCountFrame();
}

#if defined(WINBOLO_SCENE3D)
/* The classic window's marks for the 2D view the 3D view draws: the pass the
   classic view draws its sprites with, with only the marks in it, on a clear
   picture gameW by gameH pixels of the game's render target whose top left
   is the play field's. Drawn premultiplied by their alpha, as drawing on a
   clear picture leaves them. The target and its drawing state are put
   back. */
static void flatMarksDraw(MapViewCtx *ctx, const MapViewOverlay *ov,
                          screenTanks *tks, screenLgm *lgms,
                          screenBullets *sb, int gameW, int gameH, int tileW,
                          int tileH, int edgeX, int edgeY) {
  if (gFlatMarksTex == NULL || gFlatMarksW != gameW || gFlatMarksH != gameH) {
    if (gFlatMarksTex != NULL) SDL_DestroyTexture(gFlatMarksTex);
    gFlatMarksTex = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_RGBA8888,
                                      SDL_TEXTUREACCESS_TARGET, gameW, gameH);
    gFlatMarksW = gFlatMarksTex != NULL ? gameW : 0;
    gFlatMarksH = gFlatMarksTex != NULL ? gameH : 0;
    if (gFlatMarksTex == NULL) return;
  }
  /* Scaled to the window as the game's own render target is. */
  SDL_ScaleMode scale = SDL_SCALEMODE_LINEAR;
  if (gGameRenderTarget != NULL) {
    SDL_GetTextureScaleMode(gGameRenderTarget, &scale);
  }
  SDL_SetTextureScaleMode(gFlatMarksTex, scale);
  SDL_Texture *before = SDL_GetRenderTarget(gRenderer);
  SDL_BlendMode blend = SDL_BLENDMODE_NONE;
  SDL_GetRenderDrawBlendMode(gRenderer, &blend);
  if (!SDL_SetRenderTarget(gRenderer, gFlatMarksTex)) return;
  SDL_SetRenderClipRect(gRenderer, NULL);
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 0);
  SDL_RenderFillRect(gRenderer, NULL);
  SDL_SetRenderDrawBlendMode(gRenderer, blend);
  MapViewOverlay marks = *ov;
  marks.marksOnly  = TRUE;
  marks.clipLeft   = 0.0f;
  marks.clipTop    = 0.0f;
  marks.clipRight  = (float)gameW;
  marks.clipBottom = (float)gameH;
  mapViewDrawOverlay(ctx, &marks, tks, lgms, sb, 0.0f, 0.0f, (float)tileW,
                     (float)tileH, (float)edgeX, (float)edgeY);
  SDL_SetRenderTarget(gRenderer, before);
  gFlatMarksDrawn = TRUE;
}
#endif

void sdl3DrawMainScreen(ClientSim *cs, screen *value, screenMines *mineView, screenTanks *tks,
                        screenGunsight *gs, screenBullets *sBullets, screenLgm *lgms,
                        RECT *rcWindow, bool showPillLabels, bool showBaseLabels,
                        int32_t srtDelay, bool isItemView, int edgeX, int edgeY,
                        bool useCursor, BYTE cursorLeft, BYTE cursorTop) {
  (void)rcWindow;

  if (gRenderer == NULL) {
    return;
  }

  sdl3DrawAssertTilesSampler();
#if defined(WINBOLO_SCENE3D)
  gFlatMarksDrawn = FALSE;
#endif

  /* The sim owns the build selection; the panel and the full screen map's
     build strip draw from gCurrentBuildSelect, so bring it up to date every
     frame whichever way the selection was changed. */
  sdl3DrawSelectIndentsOn(clientSimGetCurrentBuildSelect(cs), 0, 0);

  /* Held for the returning-to-lobby frame, which redraws the map with no
     arguments of its own. */
  gLastPillLabels = showPillLabels;
  gLastBaseLabels = showBaseLabels;

  /* The touch layout's full screen draws no game view either, but still lays
     the square out for the controls and the touch input placed from it. */
  bool tabletMapFull = sdl3DrawIsTabletMapFullScreen();
  if (tabletMapFull) tabletViewportUpdate();
  if (gOverviewInWindow && (!overviewInTabletView() || tabletMapFull)) {
    sdl3DrawOverviewInWindowFrame(cs, showPillLabels, showBaseLabels);
    return;
  }

  sdl3DrawAdaptRenderTarget();

  bool tabletMode = uiModeIsTablet();
  bool useRenderTarget = !tabletMode && gGameRenderTarget != NULL;

  /* Desktop resizable: render game to off-screen texture, then blit scaled */
  if (useRenderTarget) {
    SDL_SetRenderTarget(gRenderer, gGameRenderTarget);
  }

  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  /* Effective zoom: in tablet mode, compute a scale that fits the 15x15
     tile game view to the screen, then centre it. */
  int effectiveZoom = gZoomFactor;
  int tabletOriginX = 0, tabletOriginY = 0;

  if (tabletMode) {
    tabletViewportUpdate();
    effectiveZoom = gTabletVpZoom;
    tabletOriginX = gTabletVpX;
    tabletOriginY = gTabletVpY;
  } else if (!tabletMode) {
    gTabletVpX = gTabletVpY = gTabletVpW = gTabletVpH = gTabletVpZoom = 0;
  }

  if (!tabletMode && sdl3LoadBackground()) {
    SDL_FRect bgDest = { 0.0f, 0.0f,
                         (float)(gZoomFactor * SDL3_SCREEN_W),
                         (float)(gZoomFactor * SDL3_SCREEN_H) };
    SDL_RenderTexture(gRenderer, gBackgroundTex, NULL, &bgDest);
  } else if (tabletMode) {
    tabletChromeDraw();
  }

  /* In tablet mode, temporarily override gZoomFactor so that sprite
     helper functions (sdl3DrawShells/Tanks/LGMs) and gunsight code
     that reference gZoomFactor directly pick up the tablet scale. */
  int savedZoomFactor = gZoomFactor;
  if (tabletMode) {
    gZoomFactor = effectiveZoom;
    sdl3DrawStatusSetZoom(gZoomFactor);
  }
  /* Apply scroll pixel offset for smooth sub-tile scrolling.
     Source is touch drag in tablet mode, or arrow-key smooth scroll
     on desktop.  Value is 0 when neither is active. */
  edgeX += gDragOffsetX;
  edgeY += gDragOffsetY;

  /* Sub-pixel autoscroll — read engine sub-tile remainder and fold
   * into edgeX/Y as a fractional drag offset. See the comment block at
   * the top of this file. */
  if (cs != NULL) {
    /* A pill or base view is camera-locked on a square and must stay
     * exactly centred — no sub-tile drift. scrollCenterObject already zeroes
     * subPos on entry / cycling / return-to-tank, but ignore it here too so
     * the pill or base can never render a fraction of a tile off centre
     * regardless of what subPos last held. An ally view keeps it: that is
     * how the camera follows the tank smoothly (clientSimFollowAllyView). */
    bool inItemView = clientSimIsInItemView(cs) &&
                      clientSimGetViewKind(cs) != VIEW_KIND_ALLY;
    int subX    = inItemView ? 0 : clientSimGetSubPosX(cs);  /* 0..255, 1/256-tile units */
    int subY    = inItemView ? 0 : clientSimGetSubPosY(cs);
    int tileWpx = TILE_SIZE_X * gZoomFactor;
    int tileHpx = TILE_SIZE_Y * gZoomFactor;
    edgeX += subX * tileWpx / 256;
    edgeY += subY * tileHpx / 256;

    /* DEBUG: log frames where rendering offset CHANGES, capped at 600
     * entries (~10s at 60fps) so we can see whether the renderer
     * draws smoothly or shakes given a smooth engine input. */
    if (WB_DEBUG_FILE_LOG) {
    if (!gRenderLog && !gRenderLogTried) {
      gRenderLogTried = true;
      gRenderLog = fopen("render.log", "a");
      if (gRenderLog) {
        fprintf(gRenderLog, "--- render log: f=frame engine=(xOff,yOff) sub=(subX,subY) drag=(dx,dy) edge=(edgeX,edgeY) zoom=z ---\n");
        fflush(gRenderLog);
      }
    }
    gRenderLogFrameCounter++;
    int engineX = (int)clientSimGetXOffset(cs);
    int engineY = (int)clientSimGetYOffset(cs);
    bool changed = (engineX != gRenderLogPrevEngineX || engineY != gRenderLogPrevEngineY ||
                    subX != gRenderLogPrevSubX || subY != gRenderLogPrevSubY ||
                    edgeX != gRenderLogPrevEdgeX || edgeY != gRenderLogPrevEdgeY);
    if (gRenderLog && changed && gRenderLogEntryCount < 600) {
      fprintf(gRenderLog, "[f=%d] engine=(%d,%d) sub=(%d,%d) drag=(%d,%d) edge=(%d,%d) zoom=%d\n",
              gRenderLogFrameCounter, engineX, engineY, subX, subY,
              gDragOffsetX, gDragOffsetY, edgeX, edgeY, gZoomFactor);
      fflush(gRenderLog);
      gRenderLogEntryCount++;
      gRenderLogPrevEngineX = engineX;
      gRenderLogPrevEngineY = engineY;
      gRenderLogPrevSubX = subX;
      gRenderLogPrevSubY = subY;
      gRenderLogPrevEdgeX = edgeX;
      gRenderLogPrevEdgeY = edgeY;
    }
    }
  }

  if (sdl3LoadTiles()) {
    int tileW  = TILE_SIZE_X * gZoomFactor;
    int tileH  = TILE_SIZE_Y * gZoomFactor;
    int originX, originY, gameW, gameH;

    if (tabletMode) {
      originX = tabletOriginX;
      originY = tabletOriginY;
    } else {
      originX = MAIN_OFFSET_X * gZoomFactor;
      originY = MAIN_OFFSET_Y * gZoomFactor;
    }
    gameW = MAIN_SCREEN_SIZE_X * tileW;
    gameH = MAIN_SCREEN_SIZE_Y * tileH;

    SDL_Rect gameClip = {
      originX, originY,
      gameW, gameH
    };
    SDL_SetRenderClipRect(gRenderer, &gameClip);

    if (srtDelay > 0) {
      /* Black out the game area during start delay */
      SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
      SDL_FRect blackRect = { (float)originX, (float)originY,
                               (float)gameW, (float)gameH };
      SDL_RenderFillRect(gRenderer, &blackRect);

      /* Render "Game Starts in X" countdown text centred in the black area */
      if (gFontMsg) {
        char str[64];
        long secs = srtDelay / GAME_NUMGAMETICKS_SEC;
        snprintf(str, sizeof(str), SDL3DRAW_START_DELAY_TEXT, secs);
        SDL_Color white = {200, 200, 200, 255};
        int textW = 0;
        int textH = 0;
        SDL_Texture *tex = sdl3DrawStatusTextTexture(gFontMsg, str, white,
                                                     &textW, &textH);
        if (tex) {
          SDL_FRect d = {
            (float)originX + ((float)gameW - (float)textW) * 0.5f,
            (float)originY + ((float)gameH - (float)textH) * 0.5f,
            (float)textW, (float)textH
          };
          SDL_RenderTexture(gRenderer, tex, NULL, &d);
        }
      }
    } else if (!isItemView && clientSimGetMyTankDeathWait(cs) != 0 &&
               ((clientSimGetMyTankLastDeath(cs) == LAST_DEATH_BY_DEEPSEA && clientSimGetMyTankDeathWait(cs) < STATIC_ON_TICKS_DEEPSEA) ||
                (clientSimGetMyTankLastDeath(cs) == LAST_DEATH_BY_SHELL   && clientSimGetMyTankDeathWait(cs) < STATIC_ON_TICKS_SHELL) ||
                (clientSimGetMyTankLastDeath(cs) == LAST_DEATH_BY_MINES   && clientSimGetMyTankDeathWait(cs) < STATIC_ON_TICKS_MINES))) {
      /* Tank died and is waiting to respawn — draw Bolo-style pixel static noise */
      /* On iOS use half-res texture so static dots appear larger */
#if defined(__IPHONEOS__) || defined(__ANDROID__)
      int staticW = gameW / 2;
      int staticH = gameH / 2;
#else
      int staticW = gameW;
      int staticH = gameH;
#endif
      /* Recreate static texture if size changed or doesn't exist yet */
      if (!gStaticTex || gStaticTexW != gameW || gStaticTexH != gameH) {
        if (gStaticTex) SDL_DestroyTexture(gStaticTex);
        gStaticTex = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STREAMING, staticW, staticH);
        SDL_SetTextureScaleMode(gStaticTex, SDL_SCALEMODE_NEAREST);
        gStaticTexW = gameW;
        gStaticTexH = gameH;
        gStaticLast = 0;
      }
      /* Add new static points when the death tick changes */
      if (clientSimGetMyTankDeathWait(cs) != gStaticLast) {
        gStaticLast = clientSimGetMyTankDeathWait(cs);
        uint32_t *pixels;
        int pitch;
        if (SDL_LockTexture(gStaticTex, NULL, (void **)&pixels, &pitch)) {
          int rowLen = pitch / 4;
          /* First tick: clear to black */
          if (gStaticLast == 1 || gStaticSeed == 1) {
            for (int y = 0; y < staticH; y++)
              for (int x = 0; x < staticW; x++)
                pixels[y * rowLen + x] = 0xFF000000;
          }
          int numPoints = staticW * staticH / 3;
          int col = 0;
          uint32_t white = 0xFFFFFFFF;
          uint32_t black = 0xFF000000;
          for (int i = 0; i < numPoints; i++) {
            uint32_t rx = getRandomStaticNoiseSeed();
            uint32_t ry = getRandomStaticNoiseSeed();
            int px = rx % staticW;
            int py = ry % staticH;
            pixels[py * rowLen + px] = (col++ & 1) ? white : black;
          }
          SDL_UnlockTexture(gStaticTex);
        }
      }
      /* Blit the accumulated static texture every frame */
      SDL_FRect staticDest = { (float)originX, (float)originY, (float)gameW, (float)gameH };
      SDL_RenderTexture(gRenderer, gStaticTex, NULL, &staticDest);
    } else {
      /* Draw map tiles via mapview */
      MapViewCtx mvCtx = { gRenderer, gTilesTex, gZoomFactor, gSheetScale,
                           (float)gZoomFactor, gSpritesTex, gSpriteAtlas };
      mapViewDrawTiles(&mvCtx, value, mineView, clientSimGetHiddenView(cs),
                       originX, originY, tileW, tileH, edgeX, edgeY);
#ifdef WINBOLO_HEIGHTS
      /* Hill shading, contours and cliff edges over the ground. Draws
         nothing on a flat map. */
      {
        HeightShade hs = { clientSimGetMapHeights(cs),
                           clientSimGetHeightStepBlock(cs), NULL, 0 };
        heightShadeDrawBuffer(gRenderer, &hs, clientSimGetXOffset(cs),
                              clientSimGetYOffset(cs), MAIN_BACK_BUFFER_SIZE_X,
                              MAIN_BACK_BUFFER_SIZE_Y, originX, originY, tileW,
                              tileH, edgeX, edgeY);
      }
#endif

      /* Smart pings, on the ground: after the terrain and before every
         sprite pass, so the tanks, shells and builders a ping points at stay
         on top of it. Each marker names the map square the ping landed in,
         placed with the same offset/edge arithmetic the sprites use. The pie
         menu and the off-screen edge bars are ImGui overlays instead
         (ping_overlay.cpp): those belong above everything. */
      {
        ClientPing pings[MAX_CLIENT_PINGS];
        Uint32 nowMs = (Uint32)SDL_GetTicks();
        int nPings = clientSimGetPings(cs, nowMs, pings, MAX_CLIENT_PINGS);
        int pi;
        for (pi = 0; pi < nPings; pi++) {
          /* Expiry only. The blink and the name's own fade are decided inside
             pingMarkerDraw, which every world-marker view shares; skipping on
             the blink here would take the steady name with it. */
          float alpha = pingDisplayAlpha((int)(nowMs - pings[pi].recvMs));
          float cx, cy;
          if (alpha <= 0.0f) continue;
          cx = (float)originX
             + ((float)(pings[pi].worldX >> 8) + 0.5f
                - (float)(clientSimGetXOffset(cs) + 1)) * (float)tileW
             - (float)edgeX;
          cy = (float)originY
             + ((float)(pings[pi].worldY >> 8) + 0.5f
                - (float)(clientSimGetYOffset(cs) + 1)) * (float)tileH
             - (float)edgeY;
          /* The sender's name under the square, in the tank labels' own
             face and look. The face is opened at 13 px times this window's
             zoom, so it needs no scaling of its own. */
          PingMarkerLabel label;
          label.cache = sdl3DrawGetPingNameCache();
          label.font  = sdl3DrawGetMessageFont();
          label.name  = pings[pi].senderName;
          label.slot  = pings[pi].sender;
          label.scale = 1.0f;
          /* With the arrival ring: this is the world marker, and the ring is
             the one cue that says the ping landed just now rather than four
             seconds ago. */
          pingMarkerDraw(gRenderer, pings[pi].kind, cx, cy,
                         (float)tileW, (float)tileH,
                         nowMs - pings[pi].recvMs, &label);
        }
      }

      /* A scenario's map markers, beside the pings and on the same footing:
         marks on the ground, so after the terrain and under every sprite,
         placed with the same offset and edge arithmetic. A marker on a
         square the view does not reach is not drawn at all — one square of
         slack each way, because the pointer stands above its square and a
         marker just off the top edge still has something worth showing. */
      {
        Uint32 nowMs = (Uint32)SDL_GetTicks();
        BYTE   mi;
        for (mi = 0; mi < SCN_MARKERS_MAX; mi++) {
          const ClientScnMarker *m = clientSimGetScnMarker(cs, mi);
          uint8_t sqX = 0, sqY = 0;
          int vx, vy;
          float cx, cy;
          if (m == NULL || !m->active) continue;
          if (m->kind == SCN_MARKER_KIND_FOLLOW) {
            /* Rides the tank in its slot, out of the very list the tank
               sprites are drawn from below, so a slot with nothing on
               screen — dead, never joined, or scrolled away — draws
               nothing and leaves no mark behind. */
            if (!scnMarkerTankSquare(tks, m->slot, &sqX, &sqY)) continue;
          } else {
            sqX = m->x;
            sqY = m->y;
          }
          vx = (int)sqX - (int)(clientSimGetXOffset(cs) + 1);
          vy = (int)sqY - (int)(clientSimGetYOffset(cs) + 1);
          if (vx < -1 || vx > MAIN_SCREEN_SIZE_X) continue;
          if (vy < -1 || vy > MAIN_SCREEN_SIZE_Y) continue;
          cx = (float)originX + ((float)vx + 0.5f) * (float)tileW
             - (float)edgeX;
          cy = (float)originY + ((float)vy + 0.5f) * (float)tileH
             - (float)edgeY;
          scnMarkerDraw(gRenderer, m->colour, cx, cy,
                        (float)tileW, (float)tileH, (unsigned int)nowMs);
        }
      }

      /* The pill and base numbers, from the 17x17 screen buffer: a square
         showing a pill or base tile asks the sim which one it is. The
         shared pass below draws them, in the Log Viewer's small digits, so
         no font is needed. A hidden square can show a remembered pill tile
         after its pill moved away; the lookup then finds no pill, and the
         square gets no number. */
      OverviewItemLabel itemLabels[MAX_PILLS + MAX_BASES];
      int itemLabelCount = 0;
      {
        BYTE lx = 0, ly = 0;
        bool lDone = FALSE;
        while (!lDone) {
          BYTE pos = screenGetPos(value, lx, ly);
          bool isPill = mapViewTileIsPill(pos);
          bool isBase = mapViewTileIsBase(pos);
          int labelNum = -1;
          if (isPill && showPillLabels) {
            labelNum = mapViewItemLabelNumber(clientSimGetPillNumPos(cs, lx, ly), false);
          } else if (isBase && showBaseLabels) {
            labelNum = mapViewItemLabelNumber(clientSimGetBaseNumPos(cs, lx, ly), true);
          }
          if (labelNum >= 0 && itemLabelCount < (int)(MAX_PILLS + MAX_BASES)) {
            OverviewItemLabel *l = &itemLabels[itemLabelCount++];
            l->mapX   = lx;
            l->mapY   = ly;
            l->number = (BYTE)labelNum;
            l->isBase = isBase;
          }
          lx++;
          if (lx == MAIN_BACK_BUFFER_SIZE_X) {
            lx = 0; ly++;
            if (ly == MAIN_BACK_BUFFER_SIZE_Y) lDone = TRUE;
          }
        }
      }

      /* DEBUG: log the cursor square position relative to the render
       * origin and edgeX, so a "square doesn't match mouse" report can
       * be cross-referenced with the cursor.log entry that produced
       * the cursorLeft/Top values. Logs only when those inputs change.
       * The position logged is the one the shared pass draws it at. */
      if (useCursor) {
        float curDestX = spritePositionSquare((float)(originX - tileW - edgeX),
                                              (float)gZoomFactor, (int)cursorLeft);
        float curDestY = spritePositionSquare((float)(originY - tileH - edgeY),
                                              (float)gZoomFactor, (int)cursorTop);
        if (WB_DEBUG_FILE_LOG) {
          static int sLastCl = -1, sLastCt = -1, sLastEdgeX = INT_MIN, sLastEdgeY = INT_MIN;
          static FILE *sLog = NULL;
          static bool sLogTried = false;
          static int sCount = 0;
          if (!sLog && !sLogTried) {
            sLogTried = true;
            sLog = fopen("cursor_square.log", "a");
            if (sLog) fprintf(sLog, "--- cursor_square session start ---\n");
          }
          if (sLog && sCount < 2000 &&
              ((int)cursorLeft != sLastCl || (int)cursorTop != sLastCt ||
               edgeX != sLastEdgeX || edgeY != sLastEdgeY)) {
            fprintf(sLog, "[sq] cur=(%u,%u) edge=(%d,%d) zf=%d destPx=(%.1f,%.1f) tileW=%d tileH=%d\n",
                    (unsigned)cursorLeft, (unsigned)cursorTop, edgeX, edgeY, gZoomFactor,
                    (double)curDestX, (double)curDestY, tileW, tileH);
            fflush(sLog);
            sLastCl = (int)cursorLeft;
            sLastCt = (int)cursorTop;
            sLastEdgeX = edgeX;
            sLastEdgeY = edgeY;
            sCount++;
          }
        }
      }


      gCurrentEdgeX = edgeX;
      gCurrentEdgeY = edgeY;
      sdl3DrawStatusSetEdgeOffset(edgeX, edgeY);

      /* Everything over the terrain — build cursor, shells, tanks, tank
         names, LGMs, gunsight, then the pill and base numbers — through the
         pass the map overview draws with too. The crosshair is the custom
         17x17 sprite whose centre pixel (8,8) is the aim point; the pass
         puts its top-left where a 16x16 tile sprite's would go, which is
         what centres it on the gunsight's position. */
      MapViewOverlay ov;
      memset(&ov, 0, sizeof(ov));
      ov.cursorShown       = useCursor;
      ov.cursorFaint       = gCursorFaint;
      ov.cursorMapX        = cursorLeft;
      ov.cursorMapY        = cursorTop;
      if (gs->mapX != NO_GUNSIGHT) {
        ov.gunsightShown = true;
        ov.gsMapX        = (BYTE)gs->mapX;
        ov.gsMapY        = (BYTE)gs->mapY;
        ov.gsPixelX      = gs->pixelX;
        ov.gsPixelY      = gs->pixelY;
      }
      ov.crosshairTex      = gCrosshairTex;
      ov.crosshairPx       = 17;
      ov.labelCache        = sdl3DrawGetTankLabelCache();
      ov.labelFont         = gFontMsg;
      ov.labelDisplayScale = 1.0f;
      ov.itemLabels        = itemLabels;
      ov.itemLabelCount    = itemLabelCount;
      ov.itemLabelMinScale = 1.0f;
      ov.clipLeft          = (float)originX;
      ov.clipTop           = (float)originY;
      ov.clipRight         = (float)(originX + gameW);
      ov.clipBottom        = (float)(originY + gameH);
      mapViewDrawOverlay(&mvCtx, &ov, tks, lgms, sBullets,
                         (float)originX, (float)originY,
                         (float)tileW, (float)tileH,
                         (float)edgeX, (float)edgeY);
#if defined(WINBOLO_SCENE3D)
      /* Drawn as the 2D view by the 3D view: the marks again on a picture of
         their own to go over the scene, and the squares the field shows,
         the fifteen after the view's offset moved on by the part of a
         square it is drawn moved by, for the scene to be framed on. */
      if (scene3dFlatClassic()) {
        flatMarksDraw(&mvCtx, &ov, tks, lgms, sBullets, gameW, gameH, tileW,
                      tileH, edgeX, edgeY);
        gFlatClassicX = (float)clientSimGetXOffset(cs) + 1.0f +
                        (float)edgeX / (float)tileW +
                        (float)MAIN_SCREEN_SIZE_X * 0.5f;
        gFlatClassicY = (float)clientSimGetYOffset(cs) + 1.0f +
                        (float)edgeY / (float)tileH +
                        (float)MAIN_SCREEN_SIZE_Y * 0.5f;
      }
#endif

      /* Phase 5 overlays (inside clip rect so they stay within the game area) */
      if (isItemView) {
        sdl3DrawItemInView(cs);
      }
    }

    SDL_SetRenderClipRect(gRenderer, NULL);
  }

  /* Refresh status panel textures every frame so bases/pills/tanks
     stay current without depending on sdl3DrawRedrawAll firing on WM_PAINT. */
  if (tabletMode) {
    /* In tablet mode, position status grids in the left gutter using the
       same SDL rendering as desktop (BLENDMODE_NONE for correct icons).
       Only show if the gutter is wide enough (>= 100px). */
    int leftGutter = tabletOriginX;
    if (leftGutter >= 100) {
      int zf = gZoomFactor; /* currently set to effectiveZoom */
      float gutterX = 0, gutterY = 0;
      sdl3DrawGetTabletStatusColumn(&gutterX, &gutterY, NULL);
      float gridH = (float)(zf * STATUS_TANKS_HEIGHT);
      float gridGap = (float)sdl3DrawGetTabletBevel();
      sdl3DrawSetStatusPanelOrigins(
        gutterX, gutterY,                         /* tanks */
        gutterX, gutterY + gridH + gridGap,        /* pills */
        gutterX, gutterY + 2*(gridH + gridGap));   /* bases */
      sdl3DrawTabletStatusGrids(cs);
      sdl3DrawSetStatusPanelOrigins(-1,-1,-1,-1,-1,-1); /* reset */
      tabletKillsDeathsDraw();
    }
    /* Over the game view, under the map when the map is up: the map's
       frame half puts it back over the map (sdl3DrawFlushOverviewInWindow). */
    if (!gOverviewInWindow) tabletNewswireDraw();
  } else {
    sdl3DrawSetBasesStatusClear();
    {
      BYTE total = clientSimGetBaseCount(cs);
      for (BYTE i = 1; i <= total; i++) {
        sdl3DrawStatusBase(i, clientSimGetBaseAlliance(cs, i), showBaseLabels);
      }
    }
    sdl3DrawSetPillsStatusClear();
    {
      BYTE total = clientSimGetPillCount(cs);
      for (BYTE i = 1; i <= total; i++) {
        sdl3DrawStatusPillbox(i, clientSimGetPillAlliance(cs, i), showPillLabels);
      }
    }
    sdl3DrawSetTanksStatusClear();
    for (BYTE i = 1; i <= MAX_TANKS; i++) {
      sdl3DrawStatusTank(i, clientSimGetTankAlliance(cs, i));
    }

    sdl3RenderStatusPanels();
    sdl3RenderCachedText();

#if defined(WINBOLO_VOICE)
    /* Whether your own microphone is muted, and how loud you are into it, in
       the flat grey band down the right edge of the background art. Measured
       off background.bmp: x 497 to 514 inclusive is a solid 107,107,107 for
       the whole 325-line height, the panel well's light bevel ends at 496 and
       nothing in positions.h places anything past x 493, so the band is free.
       The icon takes 16 of its 18 columns, a pixel clear either side, and is
       centred on the LGM circle (MAN_STATUS_Y, MAN_STATUS_HEIGHT) so it reads
       as that row's right-hand neighbour. Source pixels times an integer zoom,
       so the position and the size are already whole numbers and nothing needs
       snapping. The place is MIC_CLASSIC_SRC_X/Y/SIZE, shared with the click
       that mutes and unmutes (sdl3DrawHandleEvent). */
    if (micClassicShown()) {
      MicIndicatorState mic;
      mic.muted        = voiceIsSelfMuted();
      mic.transmitting = voiceIsTransmitting();
      mic.everyone     = clientSimGetVoiceEveryone(cs);
      mic.level        = voiceGetInputMeter();
      micIndicatorDraw((float)(MIC_CLASSIC_SRC_X * gZoomFactor),
                       (float)(MIC_CLASSIC_SRC_Y * gZoomFactor),
                       MIC_CLASSIC_SRC_SIZE * gZoomFactor, &mic, 255);
    }
#endif
  }

  sdl3DrawCountFrame();

  /* Restore original zoom factor after tablet-mode override */
  gZoomFactor = savedZoomFactor;
  sdl3DrawStatusSetZoom(gZoomFactor);

  /* Desktop resizable: blit game texture to window, scaled below menu bar */
  if (useRenderTarget) {
    /* Switch back to window */
    SDL_SetRenderTarget(gRenderer, NULL);

    /* Get window size */
    int winW, winH;
    SDL_GetCurrentRenderOutputSize(gRenderer, &winW, &winH);

    /* Zero when the menu bar is hidden (controller mode) so the game render
       fills the freed top strip instead of leaving a MENU_BAR_HEIGHT band. */
    float menuBarHeight = uiShouldUseControllerMode() ? 0.0f : (float)MENU_BAR_HEIGHT;

    /* Available area below menu */
    float availW = (float)winW;
    float availH = (float)winH - menuBarHeight;

    /* Fill available area — aspect ratio is enforced by WM_SIZING on Windows.
       On other platforms or if aspect differs, use centering as fallback. */
    float gameAspect = (float)gGameRTWidth / (float)gGameRTHeight;
    float availAspect = availW / availH;
    float aspectDiff = gameAspect - availAspect;
    if (aspectDiff < 0) aspectDiff = -aspectDiff;

    float destW, destH, destX, destY;
    if (aspectDiff < 0.01f) {
      /* Aspect ratios match (within tolerance) — fill entire area */
      destX = 0;
      destY = menuBarHeight;
      destW = availW;
      destH = availH;
    } else if (gameAspect > availAspect) {
      /* Game is wider — fit to width, letterbox top/bottom */
      destW = availW;
      destH = availW / gameAspect;
      destX = 0;
      destY = menuBarHeight + (availH - destH) / 2.0f;
    } else {
      /* Game is taller — fit to height, pillarbox left/right */
      destH = availH;
      destW = availH * gameAspect;
      destX = (availW - destW) / 2.0f;
      destY = menuBarHeight;
    }

    /* Store for coordinate transformation */
#if defined(__IPHONEOS__) || defined(__ANDROID__)
    sdl3DrawFitSafeArea(menuBarHeight, gameAspect, &destX, &destY, &destW, &destH);
#endif
    gGameDestRect.x = destX;
    gGameDestRect.y = destY;
    gGameDestRect.w = destW;
    gGameDestRect.h = destH;
    gGameScale = destW / (float)gGameRTWidth;

    /* Clear window and blit game texture.
       Use BLENDMODE_NONE so that any alpha < 255 stored in the render target
       (e.g. from anti-aliased tile sprites drawn with BLENDMODE_NONE) doesn't
       cause semi-transparency when composited onto the window.
       Letterbox/pillarbox fill — visible when the window aspect ratio
       differs from the game (e.g. fullscreen on a widescreen monitor). */
    sdl3LetterboxFill();
    SDL_SetTextureBlendMode(gGameRenderTarget, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(gRenderer, gGameRenderTarget, NULL, &gGameDestRect);
  }

  /* The iOS tablet layout keeps the frame above, chrome and status grids
     included, and puts the map over the game view it has just drawn. This is
     the first half; sdl3DrawFlushOverviewInWindow draws it once the lock is
     released, as it does for the whole-window map. The 3D scene in the
     classic window goes over the play field the same way. */
  if ((gOverviewInWindow && overviewInTabletView()) || scene3dInClassic() ||
      scene3dFlatClassic()) {
    sdl3DrawOverviewInWindowFrame(cs, showPillLabels, showBaseLabels);
  }
}

void sdl3DrawRedrawAll(ClientSim *cs, buildSelect value, RECT *rcWindow,
                       bool showPillsStatus, bool showBasesStatus) {
  (void)rcWindow;
  /* The build selection is read from the sim by sdl3DrawMainScreen, which
     every platform that calls this also draws through each frame. */
  (void)value;
  if (gRenderer == NULL) return;

  sdl3DrawAssertTilesSampler();

  /* The in-window overview redraws the whole window from sim state every
     frame, so a full repaint has nothing to add — and the classic chrome it
     would draw is not part of that mode. */
  if (gOverviewInWindow) return;

  sdl3DrawAdaptRenderTarget();

  bool tabletMode = uiModeIsTablet();
  bool useRenderTarget = !tabletMode && gGameRenderTarget != NULL;

  /* Desktop resizable: render to off-screen texture */
  if (useRenderTarget) {
    SDL_SetRenderTarget(gRenderer, gGameRenderTarget);
  }

  /* Clear and draw background first so that status draws go on top */
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  if (!tabletMode && sdl3LoadBackground()) {
    SDL_FRect dest = {
      0.0f, 0.0f,
      (float)(gZoomFactor * SDL3_SCREEN_W),
      (float)(gZoomFactor * SDL3_SCREEN_H)
    };
    SDL_RenderTexture(gRenderer, gBackgroundTex, NULL, &dest);
  }

  if (tabletMode) {
    /* Tablet: render status grids in gutter if space allows */
    if (gTabletVpX >= 100) {
      int zf = gZoomFactor;
      float gutterX = 0, gutterY = 0;
      sdl3DrawGetTabletStatusColumn(&gutterX, &gutterY, NULL);
      float gridH = (float)(zf * STATUS_TANKS_HEIGHT);
      float gridGap = (float)sdl3DrawGetTabletBevel();
      sdl3DrawSetStatusPanelOrigins(gutterX, gutterY,
                                    gutterX, gutterY + gridH + gridGap,
                                    gutterX, gutterY + 2*(gridH + gridGap));
      sdl3DrawTabletStatusGrids(cs);
      sdl3DrawSetStatusPanelOrigins(-1,-1,-1,-1,-1,-1);
      tabletKillsDeathsDraw();
    }
  } else {
    sdl3DrawSetBasesStatusClear();
    {
      BYTE total = clientSimGetBaseCount(cs);
      for (BYTE i = 1; i <= total; i++) {
        sdl3DrawStatusBase(i, clientSimGetBaseAlliance(cs, i), showBasesStatus);
      }
    }
    sdl3DrawSetPillsStatusClear();
    {
      BYTE total = clientSimGetPillCount(cs);
      for (BYTE i = 1; i <= total; i++) {
        sdl3DrawStatusPillbox(i, clientSimGetPillAlliance(cs, i), showPillsStatus);
      }
    }
    sdl3DrawSetTanksStatusClear();
    for (BYTE i = 1; i <= MAX_TANKS; i++) {
      sdl3DrawStatusTank(i, clientSimGetTankAlliance(cs, i));
    }

    sdl3RenderStatusPanels();
    sdl3RenderCachedText();
  }

  /* Desktop resizable: blit game texture to window, scaled below menu bar */
  if (useRenderTarget) {
    SDL_SetRenderTarget(gRenderer, NULL);

    int winW, winH;
    SDL_GetCurrentRenderOutputSize(gRenderer, &winW, &winH);

    /* Zero when the menu bar is hidden (controller mode) — see matching
       block above. */
    float menuBarHeight = uiShouldUseControllerMode() ? 0.0f : (float)MENU_BAR_HEIGHT;
    float availW = (float)winW;
    float availH = (float)winH - menuBarHeight;

    /* Fill available area — aspect ratio is enforced by WM_SIZING on Windows */
    float gameAspect = (float)gGameRTWidth / (float)gGameRTHeight;
    float availAspect = availW / availH;
    float aspectDiff = gameAspect - availAspect;
    if (aspectDiff < 0) aspectDiff = -aspectDiff;

    float destW, destH, destX, destY;
    if (aspectDiff < 0.01f) {
      /* Aspect ratios match — fill entire area */
      destX = 0;
      destY = menuBarHeight;
      destW = availW;
      destH = availH;
    } else if (gameAspect > availAspect) {
      destW = availW;
      destH = availW / gameAspect;
      destX = 0;
      destY = menuBarHeight + (availH - destH) / 2.0f;
    } else {
      destH = availH;
      destW = availH * gameAspect;
      destX = (availW - destW) / 2.0f;
      destY = menuBarHeight;
    }

#if defined(__IPHONEOS__) || defined(__ANDROID__)
    sdl3DrawFitSafeArea(menuBarHeight, gameAspect, &destX, &destY, &destW, &destH);
#endif
    gGameDestRect.x = destX;
    gGameDestRect.y = destY;
    gGameDestRect.w = destW;
    gGameDestRect.h = destH;
    gGameScale = destW / (float)gGameRTWidth;

    /* Letterbox/pillarbox fill — visible when window aspect differs
       from the game (e.g. fullscreen on a widescreen monitor). */
    sdl3LetterboxFill();
    SDL_SetTextureBlendMode(gGameRenderTarget, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(gRenderer, gGameRenderTarget, NULL, &gGameDestRect);
  }
}

/* Blit gGameRenderTarget into the window scaled to fit below the menu bar.
 * Mirrors the end-of-frame blit in sdl3DrawMainScreen / sdl3DrawRedrawAll;
 * keeping a copy here so the download / returning-to-lobby paths can share
 * the same window-coordinate transform without disturbing those callers. */
static void sdl3BlitGameRTToWindow(void) {
  SDL_SetRenderTarget(gRenderer, NULL);

  int winW, winH;
  SDL_GetCurrentRenderOutputSize(gRenderer, &winW, &winH);

  float menuBarHeight = (float)MENU_BAR_HEIGHT;
  float availW = (float)winW;
  float availH = (float)winH - menuBarHeight;

  float gameAspect = (float)gGameRTWidth / (float)gGameRTHeight;
  float availAspect = availW / availH;
  float aspectDiff = gameAspect - availAspect;
  if (aspectDiff < 0) aspectDiff = -aspectDiff;

  float destW, destH, destX, destY;
  if (aspectDiff < 0.01f) {
    destX = 0;
    destY = menuBarHeight;
    destW = availW;
    destH = availH;
  } else if (gameAspect > availAspect) {
    destW = availW;
    destH = availW / gameAspect;
    destX = 0;
    destY = menuBarHeight + (availH - destH) / 2.0f;
  } else {
    destH = availH;
    destW = availH * gameAspect;
    destX = (availW - destW) / 2.0f;
    destY = menuBarHeight;
  }

#if defined(__IPHONEOS__) || defined(__ANDROID__)
  sdl3DrawFitSafeArea(menuBarHeight, gameAspect, &destX, &destY, &destW, &destH);
#endif
  gGameDestRect.x = destX;
  gGameDestRect.y = destY;
  gGameDestRect.w = destW;
  gGameDestRect.h = destH;
  gGameScale = destW / (float)gGameRTWidth;

  sdl3LetterboxFill();
  SDL_SetTextureBlendMode(gGameRenderTarget, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(gRenderer, gGameRenderTarget, NULL, &gGameDestRect);
}

/* Body of the download / returning-to-lobby chrome draw. Runs against
 * whatever render target the caller has set up (either gGameRenderTarget
 * on the desktop resizable path or the window directly on the mobile /
 * fixed paths). */
static void sdl3DrawDownloadScreenContent(ClientSim *cs, bool justBlack) {
  int zf = gZoomFactor;
  bool tabletMode = uiModeIsTablet();

  /* Draw the full UI chrome (background, status icons, panels, newswire)
   * exactly as sdl3DrawRedrawAll does, so everything except the playfield
   * area remains visible during map download. */
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  if (!tabletMode && sdl3LoadBackground()) {
    SDL_FRect dest = {
      0.0f, 0.0f,
      (float)(zf * SDL3_SCREEN_W),
      (float)(zf * SDL3_SCREEN_H)
    };
    SDL_RenderTexture(gRenderer, gBackgroundTex, NULL, &dest);
  }

  if (tabletMode) {
    /* The same chrome as the game frame, so the screen does not change
       round the view when a round ends or a map downloads. */
    tabletViewportUpdate();
    tabletChromeDraw();
    if (gTabletVpX >= 100) {
      int gridZf = gZoomFactor;
      float gutterX = 0, gutterY = 0;
      sdl3DrawGetTabletStatusColumn(&gutterX, &gutterY, NULL);
      float gridH = (float)(gridZf * STATUS_TANKS_HEIGHT);
      float gridGap = (float)sdl3DrawGetTabletBevel();
      sdl3DrawSetStatusPanelOrigins(gutterX, gutterY,
                                    gutterX, gutterY + gridH + gridGap,
                                    gutterX, gutterY + 2*(gridH + gridGap));
      sdl3DrawTabletStatusGrids(cs);
      sdl3DrawSetStatusPanelOrigins(-1,-1,-1,-1,-1,-1);
      tabletKillsDeathsDraw();
    }
  } else {
    sdl3DrawSetBasesStatusClear();
    {
      BYTE total = clientSimGetBaseCount(cs);
      for (BYTE i = 1; i <= total; i++) {
        sdl3DrawStatusBase(i, clientSimGetBaseAlliance(cs, i), FALSE);
      }
    }
    sdl3DrawSetPillsStatusClear();
    {
      BYTE total = clientSimGetPillCount(cs);
      for (BYTE i = 1; i <= total; i++) {
        sdl3DrawStatusPillbox(i, clientSimGetPillAlliance(cs, i), FALSE);
      }
    }
    sdl3DrawSetTanksStatusClear();
    for (BYTE i = 1; i <= MAX_TANKS; i++) {
      sdl3DrawStatusTank(i, clientSimGetTankAlliance(cs, i));
    }
    sdl3RenderStatusPanels();
    sdl3RenderCachedText();
  }

  /* Fill the playfield area black, then draw white progress bar from the top. */
  SDL_FRect playfield;
  if (tabletMode) {
    int ww, wh;
    {
      SDL_RendererLogicalPresentation logMode;
      SDL_GetRenderLogicalPresentation(gRenderer, &ww, &wh, &logMode);
      if (ww <= 0 || wh <= 0) {
        SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
      }
    }
    int tzX = ww / (MAIN_SCREEN_SIZE_X * TILE_SIZE_X);
    int tzY = wh / (MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y);
    int tz = (tzX < tzY) ? tzX : tzY;
    if (tz < 1) tz = 1;
    int gpW = MAIN_SCREEN_SIZE_X * TILE_SIZE_X * tz;
    int gpH = MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y * tz;
    playfield = (SDL_FRect){
      (float)((ww - gpW) / 2), (float)((wh - gpH) / 2),
      (float)gpW, (float)gpH
    };
  } else {
    playfield = (SDL_FRect){
      (float)(zf * MAIN_OFFSET_X),
      (float)(zf * MAIN_OFFSET_Y),
      (float)(zf * MAIN_SCREEN_SIZE_X * TILE_SIZE_X),
      (float)(zf * MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y)
    };
  }
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, &playfield);

  if (!justBlack) {
    /* Fill the playfield from the top in proportion to the map transfer.
     * The old source was a raw scanline in the 272-pixel back buffer, which
     * is why this used to offset by a tile row before clamping; the transport
     * reports a percentage, so scale that against the playfield directly.
     * Only while the transport is actually receiving — the byte counters
     * behind the percentage survive a finished transfer and would otherwise
     * paint a full white playfield during the re-join after a map change. */
    int playfieldH = MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y;
    int visibleY = 0;
    if (clientSimGetConnectState(cs) == CLIENT_CONNECT_DOWNLOADING_MAP) {
      visibleY = playfieldH * (int)clientSimGetMapDownloadPercent(cs) / 100;
    }
    if (visibleY > playfieldH) visibleY = playfieldH;

    SDL_FRect bar = {
      (float)(zf * MAIN_OFFSET_X),
      (float)(zf * MAIN_OFFSET_Y),
      (float)(zf * MAIN_SCREEN_SIZE_X * TILE_SIZE_X),
      (float)(zf * visibleY)
    };
    SDL_SetRenderDrawColor(gRenderer, 255, 255, 255, 255);
    SDL_RenderFillRect(gRenderer, &bar);
  }
}

void sdl3DrawDownloadScreen(ClientSim *cs, RECT *rcWindow, bool justBlack) {
  (void)rcWindow;
  if (!gRenderer) return;

  sdl3DrawAdaptRenderTarget();
  bool tabletMode = uiModeIsTablet();
  bool useRenderTarget = !tabletMode && gGameRenderTarget != NULL;

  if (useRenderTarget) {
    SDL_SetRenderTarget(gRenderer, gGameRenderTarget);
  }

  sdl3DrawDownloadScreenContent(cs, justBlack);

  if (useRenderTarget) {
    sdl3BlitGameRTToWindow();
  }
}

void sdl3DrawMainScreenBlack(RECT *rcWindow) {
  (void)rcWindow;
  if (gRenderer == NULL) {
    return;
  }
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */
}

void sdl3DrawReturningToLobby(ClientSim *cs) {
  if (!gRenderer) return;

  /* Full screen map: keep drawing the map and put the caption over it behind
     a dim. The classic path below draws the 15x15 chrome around a black
     playfield, which is a different screen entirely — taking it while the
     overview owns the window swapped the whole picture out from under the
     player for the last moments of a round, in a window that is still full
     screen. The map is what they have been looking at, so it stays. The iOS
     tablet layout takes the classic path below: its map sits inside the game
     view, which that path draws round. Its full screen is the exception, where
     the map is the whole screen as it is here. */
  if (gOverviewInWindow &&
      (!overviewInTabletView() || sdl3DrawIsTabletMapFullScreen())) {
    const char *caption = langGetText(STR_RETURNING_TO_LOBBY);
    int textW = 0;
    int textH = 0;

    /* Both halves here and now: the dim and the caption below go over the
       map, so the map has to be on the window before them. This screen
       lasts the moment between the game ending and the lobby coming back,
       so it draws inside the lock the way the whole frame used to. */
    sdl3DrawOverviewInWindowFrame(cs, gLastPillLabels, gLastBaseLabels);
    sdl3DrawFlushOverviewInWindow();

    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, OVERVIEW_LOBBY_DIM_ALPHA);
    SDL_RenderFillRect(gRenderer, NULL);

    if (gFontMsg && TTF_GetStringSize(gFontMsg, caption, 0, &textW, &textH)) {
      /* Centred on the map, which is the whole window bar the menu bar. The
         frame above sets the rect it blitted to; before it has blitted once
         there is nothing to centre on and the caption waits a frame. */
      if (gOverviewRect.w > 0.0f && gOverviewRect.h > 0.0f) {
        SDL_Color white = {200, 200, 200, 255};
        sdl3DrawStatusRenderText(gFontMsg, caption, white,
            gOverviewRect.x + (gOverviewRect.w - (float)textW) * 0.5f,
            gOverviewRect.y + (gOverviewRect.h - (float)textH) * 0.5f);
      }
    }
    return;
  }

  sdl3DrawAdaptRenderTarget();
  bool tabletMode = uiModeIsTablet();
  bool useRenderTarget = !tabletMode && gGameRenderTarget != NULL;

  if (useRenderTarget) {
    SDL_SetRenderTarget(gRenderer, gGameRenderTarget);
  }

  /* justBlack=true skips the download progress bar that was the source of
   * the white screen. */
  sdl3DrawDownloadScreenContent(cs, TRUE);

  /* Centred caption in the playfield: the classic screen's, or the touch
   * layout's game view. */
  {
    float originX, originY, playfieldW, playfieldH;
    if (tabletMode) {
      originX    = (float)gTabletVpX;
      originY    = (float)gTabletVpY;
      playfieldW = (float)gTabletVpW;
      playfieldH = (float)gTabletVpH;
    } else {
      int zf = gZoomFactor;
      originX    = (float)(MAIN_OFFSET_X * zf);
      originY    = (float)(MAIN_OFFSET_Y * zf);
      playfieldW = (float)(MAIN_SCREEN_SIZE_X * TILE_SIZE_X * zf);
      playfieldH = (float)(MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y * zf);
    }
    const char *caption = langGetText(STR_RETURNING_TO_LOBBY);
    int textW = 0, textH = 0;
    if (gFontMsg && TTF_GetStringSize(gFontMsg, caption, 0, &textW, &textH)) {
      float tx = SDL_floorf(originX + (playfieldW - (float)textW) * 0.5f);
      float ty = SDL_floorf(originY + (playfieldH - (float)textH) * 0.5f);
      SDL_Color white = {200, 200, 200, 255};
      sdl3DrawStatusRenderText(gFontMsg, caption, white, tx, ty);
    }
  }

  if (useRenderTarget) {
    sdl3BlitGameRTToWindow();
  }
}

int drawGetFrameRate(void) {
  return (int)g_dwFrameTotal;
}

/* -------------------------------------------------------
 * Phase 4 — Status panel implementations
 * ------------------------------------------------------- */

/* Status-panel renderers (sdl3DrawSetBasesStatusClear / sdl3DrawStatusBase
   / sdl3DrawCopyBasesStatus and the pillbox / tank / *bars equivalents)
   moved to sdl3draw_status.c.  statusPanelOrigin moved with them. */

/* sdl3DrawGetCachedTankStats / sdl3DrawGetCachedBaseStats stay here as
   thin delegates to the implementations in sdl3draw_status.c, which
   now own the cached bar-stats statics that used to live next to the
   StatusTankBars / StatusBaseBars writers. */
void sdl3DrawGetCachedTankStats(BYTE *shells, BYTE *mines, BYTE *armour, BYTE *trees) {
  sdl3DrawStatusGetCachedTankStats(shells, mines, armour, trees);
}

void sdl3DrawGetCachedBaseStats(BYTE *shells, BYTE *mines, BYTE *armour, bool *hasBase) {
  sdl3DrawStatusGetCachedBaseStats(shells, mines, armour, hasBase);
}

void sdl3DrawSetManClear(void) {
  /* Cache-only: may run on the server-tick thread. Marks that there is no
     live man-status to show; the per-frame render pass will skip the
     rebuild and the blit is gated on gManStatusReady. */
  gManStatusValid = false;
  gManStatusReady = false;
}

void sdl3DrawSetManStatus(int x, int y, bool isDead, TURNTYPE angle) {
  /* Cache-only — may run on the server-tick thread, so it must not touch
     the renderer. sdl3RenderManStatusTex() rebuilds the texture from this
     cache on the render thread, once per frame via sdl3RenderStatusPanels. */
  (void)x; (void)y;
  gManStatusDead  = isDead;
  gManStatusAngle = angle;
  gManStatusValid = true;
}

/* Passes needed to lay a stroke of `stroke` destination pixels down as lines
   half a pixel apart, and where pass p sits across it. One pass at a stroke of
   a pixel or less, which is the single SDL_RenderLine the classic view has
   always drawn. */
static int manStatusStrokePasses(float stroke) {
  int passes = (int)SDL_ceilf((stroke - 1.0f) * 2.0f) + 1;
  return (passes < 1) ? 1 : passes;
}

static float manStatusStrokeOffset(float stroke, int passes, int p) {
  if (passes <= 1) return 0.0f;
  return -(stroke - 1.0f) * 0.5f +
         (stroke - 1.0f) * (float)p / (float)(passes - 1);
}

/* The LGM indicator itself: the circle, and the arrow inside it pointing at
   the man. Drawn straight into the current render target at whatever size is
   asked for — dstX/dstY are the top-left of the padded
   (MAN_STATUS_WIDTH+2) x (MAN_STATUS_HEIGHT+2) box in destination pixels, and
   `scale` takes source pixels to destination ones.

   Both the circle and the arrow are strokes rather than art, so the only way
   they come out clean is to draw them at the size they are shown at: a ring
   drawn at one scale and resampled to another loses the ring — bright where
   it landed on pixel centres and grey where it straddled two. The classic
   view draws at gZoomFactor into a texture it blits 1:1, and the full screen
   HUD at its own fit scale straight to the window; both come through here.
   (The tablet overlay makes the same move with its own ImGui drawing, off the
   same cached state.)

   `stroke` is the line width in destination pixels. The classic view passes
   one, which is the single SDL_RenderLine it has drawn at every zoom.

   `alpha` is the status panel's opacity, so the indicator fades with the rest
   of the column. The classic view draws into its own texture and passes 255. */
static void sdl3DrawManStatusShape(float dstX, float dstY, float scale,
                                   float stroke, bool isDead, TURNTYPE angle,
                                   Uint8 alpha) {
  /* Padding of one source pixel on every edge, so the outline never clips. */
  float scx = dstX + ((float)MAN_STATUS_CENTER_X + 1.0f) * scale;
  float scy = dstY + ((float)MAN_STATUS_CENTER_Y + 1.0f) * scale;
  float r   = ((float)MAN_STATUS_RADIUS - 1.0f) * scale;
  int   passes = manStatusStrokePasses(stroke);

  if (r < 1.0f) return;

  if (isDead) {
    /* Filled circle in red/orange using scan lines. */
    int top = (int)SDL_floorf(-r);
    int bot = (int)SDL_ceilf(r);
    SDL_SetRenderDrawColor(gRenderer, 200, 80, 0, alpha);
    for (int dy = top; dy <= bot; dy++) {
      float span = r * r - (float)dy * (float)dy;
      if (span < 0.0f) continue;
      float dx = SDL_sqrtf(span);
      SDL_RenderLine(gRenderer, scx - dx, scy + (float)dy,
                     scx + dx, scy + (float)dy);
    }
    return;
  }

  /* Outline circle using parametric line segments, one loop per pass so a
     stroke wider than a pixel comes out solid rather than as separate
     circles. */
  SDL_SetRenderDrawColor(gRenderer, 255, 255, 255, alpha);
  int steps = (int)(r * 16.0f);  /* ~4 steps per pixel of circumference */
  if (steps < 64) steps = 64;
  for (int p = 0; p < passes; p++) {
    float rr = r + manStatusStrokeOffset(stroke, passes, p);
    for (int i = 0; i < steps; i++) {
      double a1 = (RADIANS_MAX * i) / steps;
      double a2 = (RADIANS_MAX * (i + 1)) / steps;
      SDL_RenderLine(gRenderer,
                     (float)(scx + rr * cos(a1)), (float)(scy + rr * sin(a1)),
                     (float)(scx + rr * cos(a2)), (float)(scy + rr * sin(a2)));
    }
  }

  /* The arrow, from the centre out to the man's bearing. The four quadrant
     cases the Win32 code split this into are one formula — x = cx + r sin,
     y = cy - r cos — with the signs falling out of the trig, so it is written
     once here. Kept in floats to the end: rounding the tip to a source pixel
     first, as the old code did, snapped it in whole-pixel steps, and at the
     HUD's scale one source pixel is several on screen. */
  TURNTYPE a = angle + BRADIANS_SOUTH;
  if (a >= BRADIANS_MAX) a -= BRADIANS_MAX;
  double bearing = ((double)a / BRADIANS_MAX) * RADIANS_MAX;
  float tipX = scx + r * (float)sin(bearing);
  float tipY = scy - r * (float)cos(bearing);

  /* Thickness across the line rather than along it, so the passes lie side by
     side. */
  float dx = tipX - scx;
  float dy = tipY - scy;
  float len = SDL_sqrtf(dx * dx + dy * dy);
  float perpX = (len > 0.0f) ? (-dy / len) : 0.0f;
  float perpY = (len > 0.0f) ? ( dx / len) : 0.0f;
  for (int p = 0; p < passes; p++) {
    float off = manStatusStrokeOffset(stroke, passes, p);
    SDL_RenderLine(gRenderer, scx + perpX * off, scy + perpY * off,
                   tipX + perpX * off, tipY + perpY * off);
  }
}

#if defined(WINBOLO_SCENE3D)
/* The builder indicator over the 3D view, drawn in place of the ring and line
   above in the same box at the same size. The arithmetic is
   scene3d_compass.h's; this is the drawing, all of it filled triangles so the
   strokes keep their weight at any size and come out the same width all the
   way round the ellipse.

   The disc lies on the ground and is seen from the camera: an ellipse, its
   height over its width growing with the camera's pitch, with the side of the
   disc showing beneath it the lower the camera is. It is turned with the
   camera's yaw, so up the disc is the way the camera looks. On it:
     a red notch on the rim, and an N beside it when the disc is big enough
     to read one, for north, whatever the builder is doing;
     grey ticks on the rim for east, south and west;
     with the builder out, a yellow pointer lying on the disc the way he is
     from the tank, in the colour of the marker the 3D view puts over him;
     with him dead (and his replacement on the way), the face filled in the
     orange the classic indicator fills its circle with;
     with him in the tank, the disc alone, its rim grey.

   Everything is drawn at `alpha`; sdl3DrawManCompass draws it solid and fades
   the result with the rest of the column. */
#define MAN_COMPASS_SEGMENTS   48
/* The notch for north: from the rim in to this share of the radius, this
   share of the radius either side. On a disc whose radius is under
   MAN_COMPASS_SMALL pixels, as the 3D view's smallest status panels give, it
   reaches further in and goes without its dark edge, which would leave
   nothing of it at that size. */
#define MAN_COMPASS_NOTCH_IN   0.58f
#define MAN_COMPASS_NOTCH_HALF 0.24f
#define MAN_COMPASS_SMALL      16.0f
#define MAN_COMPASS_SMALL_NOTCH_IN   0.40f
#define MAN_COMPASS_SMALL_NOTCH_HALF 0.32f
/* The N is drawn when the disc's radius is at least this many pixels, this
   share of the radius tall, centred this share of the radius out from the
   middle towards north, inside the notch's point. */
#define MAN_COMPASS_LETTER_MIN 14.0f
#define MAN_COMPASS_LETTER_H   0.26f
#define MAN_COMPASS_LETTER_AT  0.36f
/* The pointer, in shares of the radius along and across its way. */
#define MAN_COMPASS_TIP        0.80f
#define MAN_COMPASS_HEAD_BASE  0.16f
#define MAN_COMPASS_HEAD_HALF  0.38f
#define MAN_COMPASS_TAIL      -0.56f
#define MAN_COMPASS_SHAFT_HALF 0.12f

static SDL_FColor manCompassColour(Uint8 r, Uint8 g, Uint8 b, Uint8 alpha) {
  SDL_FColor c = { (float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f,
                   (float)alpha / 255.0f };
  return c;
}

static void manCompassFillEllipse(float cx, float cy, float rx, float ry,
                                  SDL_FColor c) {
  SDL_Vertex v[MAN_COMPASS_SEGMENTS + 1];
  int idx[MAN_COMPASS_SEGMENTS * 3];
  SDL_zeroa(v);
  v[0].position.x = cx;
  v[0].position.y = cy;
  v[0].color = c;
  for (int i = 0; i < MAN_COMPASS_SEGMENTS; i++) {
    float a = (float)RADIANS_MAX * (float)i / (float)MAN_COMPASS_SEGMENTS;
    v[i + 1].position.x = cx + rx * SDL_cosf(a);
    v[i + 1].position.y = cy + ry * SDL_sinf(a);
    v[i + 1].color = c;
    idx[i * 3]     = 0;
    idx[i * 3 + 1] = i + 1;
    idx[i * 3 + 2] = (i + 1) % MAN_COMPASS_SEGMENTS + 1;
  }
  SDL_RenderGeometry(gRenderer, NULL, v, MAN_COMPASS_SEGMENTS + 1, idx,
                     MAN_COMPASS_SEGMENTS * 3);
}

/* The band between two ellipses about the same middle, over the part of the
   way round from angle `from` to `to` (radians, 0 to the right and going
   down the screen): the outer is (rx0, ry0) with its middle at (cx, cy0), the
   inner (rx1, ry1) at (cx, cy1). The ring round the face is the whole way
   round with one middle; the disc's side is the lower half, the outer moved
   down by the disc's thickness. */
static void manCompassBand(float cx, float cy0, float rx0, float ry0,
                           float cy1, float rx1, float ry1, float from,
                           float to, SDL_FColor c) {
  SDL_Vertex v[(MAN_COMPASS_SEGMENTS + 1) * 2];
  int idx[MAN_COMPASS_SEGMENTS * 6];
  int steps = MAN_COMPASS_SEGMENTS;
  SDL_zeroa(v);
  for (int i = 0; i <= steps; i++) {
    float a = from + (to - from) * (float)i / (float)steps;
    float ca = SDL_cosf(a), sa = SDL_sinf(a);
    v[i * 2].position.x     = cx + rx0 * ca;
    v[i * 2].position.y     = cy0 + ry0 * sa;
    v[i * 2].color          = c;
    v[i * 2 + 1].position.x = cx + rx1 * ca;
    v[i * 2 + 1].position.y = cy1 + ry1 * sa;
    v[i * 2 + 1].color      = c;
  }
  for (int i = 0; i < steps; i++) {
    idx[i * 6]     = i * 2;
    idx[i * 6 + 1] = i * 2 + 1;
    idx[i * 6 + 2] = i * 2 + 2;
    idx[i * 6 + 3] = i * 2 + 1;
    idx[i * 6 + 4] = i * 2 + 3;
    idx[i * 6 + 5] = i * 2 + 2;
  }
  SDL_RenderGeometry(gRenderer, NULL, v, (steps + 1) * 2, idx, steps * 6);
}

/* A convex shape of up to eight corners, given as x then y, filled. */
static void manCompassFillShape(const float *xy, int count, SDL_FColor c) {
  SDL_Vertex v[8];
  int idx[18];
  if (count < 3 || count > 8) return;
  SDL_zeroa(v);
  for (int i = 0; i < count; i++) {
    v[i].position.x = xy[i * 2];
    v[i].position.y = xy[i * 2 + 1];
    v[i].color = c;
  }
  for (int i = 0; i < count - 2; i++) {
    idx[i * 3]     = 0;
    idx[i * 3 + 1] = i + 1;
    idx[i * 3 + 2] = i + 2;
  }
  SDL_RenderGeometry(gRenderer, NULL, v, count, idx, (count - 2) * 3);
}

/* A line `width` pixels wide, as one filled quad. */
static void manCompassLine(float x0, float y0, float x1, float y1, float width,
                           SDL_FColor c) {
  float dx = x1 - x0, dy = y1 - y0;
  float len = SDL_sqrtf(dx * dx + dy * dy);
  if (len <= 0.0f) return;
  float px = -dy / len * width * 0.5f;
  float py =  dx / len * width * 0.5f;
  float xy[8] = { x0 + px, y0 + py, x1 + px, y1 + py,
                  x1 - px, y1 - py, x0 - px, y0 - py };
  manCompassFillShape(xy, 4, c);
}

static void sdl3DrawManCompassShape(float dstX, float dstY, float scale,
                                    float stroke, int state, TURNTYPE angle,
                                    float yaw, float pitch, Uint8 alpha) {
  float cx    = dstX + ((float)MAN_STATUS_CENTER_X + 1.0f) * scale;
  float boxCy = dstY + ((float)MAN_STATUS_CENTER_Y + 1.0f) * scale;
  float r     = ((float)MAN_STATUS_RADIUS - 1.0f) * scale;
  if (r < 2.0f) return;

  float squash = scene3dCompassSquash(pitch);
  float ry     = r * squash;
  float edge   = scene3dCompassEdge(pitch) * r;
  /* The face and the side under it, together, in the middle of the box. */
  float cy     = boxCy - edge * 0.5f;
  float north  = scene3dCompassScreenBearing(0.0f, yaw);
  float rim    = stroke;
  if (rim > r * 0.3f) rim = r * 0.3f;

  /* The disc's side: the band below the face's lower edge, down to the same
     edge moved down by the disc's thickness. */
  if (edge >= 0.5f) {
    manCompassBand(cx, cy + edge, r, ry, cy, r, ry, 0.0f,
                   (float)(RADIANS_MAX * 0.5), manCompassColour(78, 84, 92, alpha));
  }

  /* The face. */
  if (state == MAN_COMPASS_DEAD) {
    manCompassFillEllipse(cx, cy, r, ry, manCompassColour(200, 80, 0, alpha));
  } else {
    manCompassFillEllipse(cx, cy, r, ry, manCompassColour(26, 30, 36, alpha));
  }

  /* East, south and west: short grey ticks in from the rim. */
  {
    SDL_FColor tick = manCompassColour(150, 156, 164, alpha);
    float tickW = rim * 0.75f;
    if (tickW < 1.0f) tickW = 1.0f;
    for (int q = 1; q < 4; q++) {
      float b = north + (float)q * (float)(RADIANS_MAX * 0.25);
      float x0, y0, x1, y1;
      scene3dCompassPoint(cx, cy, r, squash, b, 0.74f, &x0, &y0);
      scene3dCompassPoint(cx, cy, r, squash, b, 1.0f, &x1, &y1);
      manCompassLine(x0, y0, x1, y1, tickW, tick);
    }
  }

  /* North: a red notch from the rim inwards, lying on the disc, with a dark
     edge so it still shows on the dead builder's orange. */
  {
    bool  tight  = r < MAN_COMPASS_SMALL;
    float inTo   = tight ? MAN_COMPASS_SMALL_NOTCH_IN : MAN_COMPASS_NOTCH_IN;
    float across = tight ? MAN_COMPASS_SMALL_NOTCH_HALF : MAN_COMPASS_NOTCH_HALF;
    float xy[6];
    scene3dCompassPlace(cx, cy, r, squash, north, inTo, 0.0f, &xy[0], &xy[1]);
    scene3dCompassPlace(cx, cy, r, squash, north, 1.0f, across, &xy[2], &xy[3]);
    scene3dCompassPlace(cx, cy, r, squash, north, 1.0f, -across, &xy[4], &xy[5]);
    manCompassFillShape(xy, 3, manCompassColour(230, 50, 45, alpha));
    if (!tight) {
      float edgeW = rim * 0.6f;
      if (edgeW < 1.0f) edgeW = 1.0f;
      SDL_FColor dark = manCompassColour(0, 0, 0, alpha);
      manCompassLine(xy[0], xy[1], xy[2], xy[3], edgeW, dark);
      manCompassLine(xy[0], xy[1], xy[4], xy[5], edgeW, dark);
    }
  }

  /* The N, upright on the screen whichever way north lies, where there is
     room for one. */
  if (r >= MAN_COMPASS_LETTER_MIN) {
    float lx, ly;
    scene3dCompassPoint(cx, cy, r, squash, north, MAN_COMPASS_LETTER_AT,
                        &lx, &ly);
    float h = r * MAN_COMPASS_LETTER_H;
    float w = h * 0.72f;
    float lw = h * 0.20f;
    if (lw < 1.0f) lw = 1.0f;
    SDL_FColor ink = manCompassColour(255, 255, 255, alpha);
    float left = lx - w * 0.5f, right = lx + w * 0.5f;
    float top = ly - h * 0.5f, bottom = ly + h * 0.5f;
    manCompassLine(left, bottom, left, top, lw, ink);
    manCompassLine(left, top, right, bottom, lw, ink);
    manCompassLine(right, bottom, right, top, lw, ink);
  }

  /* The ring round the face: white, as the classic ring is, while there is a
     builder to show; grey with him in the tank. */
  {
    SDL_FColor ring = (state == MAN_COMPASS_IN_TANK)
                          ? manCompassColour(150, 156, 164, alpha)
                          : manCompassColour(255, 255, 255, alpha);
    float innerY = ry - rim;
    if (innerY < 0.0f) innerY = 0.0f;
    manCompassBand(cx, cy, r, ry, cy, r - rim, innerY, 0.0f,
                   (float)RADIANS_MAX, ring);
  }

  /* The pointer, lying on the disc: a shaft through the middle and a head
     at the builder's end, edged in black. */
  if (state == MAN_COMPASS_OUT) {
    float b = scene3dCompassScreenBearing(scene3dCompassBuilderBearing(angle),
                                          yaw);
    float shaft[8], head[6];
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_TAIL,
                        -MAN_COMPASS_SHAFT_HALF, &shaft[0], &shaft[1]);
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_HEAD_BASE,
                        -MAN_COMPASS_SHAFT_HALF, &shaft[2], &shaft[3]);
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_HEAD_BASE,
                        MAN_COMPASS_SHAFT_HALF, &shaft[4], &shaft[5]);
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_TAIL,
                        MAN_COMPASS_SHAFT_HALF, &shaft[6], &shaft[7]);
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_TIP, 0.0f,
                        &head[0], &head[1]);
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_HEAD_BASE,
                        MAN_COMPASS_HEAD_HALF, &head[2], &head[3]);
    scene3dCompassPlace(cx, cy, r, squash, b, MAN_COMPASS_HEAD_BASE,
                        -MAN_COMPASS_HEAD_HALF, &head[4], &head[5]);

    /* The edge first, as the same shapes a little larger, so the fill on top
       leaves a dark line round the outside only. */
    float grow = r * 0.045f;
    if (grow < 0.5f) grow = 0.5f;
    SDL_FColor dark = manCompassColour(0, 0, 0, alpha);
    float outline[] = {
      shaft[0], shaft[1], shaft[2], shaft[3], head[4], head[5],
      head[0], head[1], head[2], head[3], shaft[4], shaft[5],
      shaft[6], shaft[7],
    };
    for (int i = 0; i < 7; i++) {
      int j = (i + 1) % 7;
      manCompassLine(outline[i * 2], outline[i * 2 + 1], outline[j * 2],
                     outline[j * 2 + 1], grow * 2.0f, dark);
    }
    SDL_FColor fill = manCompassColour(255, 236, 120, alpha);
    manCompassFillShape(shaft, 4, fill);
    manCompassFillShape(head, 3, fill);
  }
}

/* The disc above into the HUD's man-status box, faded with the panel. It is
   drawn solid into a texture of its own and that is put down at the panel's
   alpha: drawn straight at the alpha, each piece would show through the one
   over it, the N through the pointer and the pointer's dark edge through its
   fill. The texture covers the box's whole pixels and is put down on them
   1:1, so nothing is resampled. Straight to the target at the alpha, as
   second best, if the texture cannot be made. */
static void sdl3DrawManCompass(const SDL_FRect *box, float scale, float stroke,
                               int state, TURNTYPE angle, float yaw,
                               float pitch, Uint8 alpha) {
  float x0 = SDL_floorf(box->x);
  float y0 = SDL_floorf(box->y);
  int   w  = (int)SDL_ceilf(box->x + box->w) - (int)x0;
  int   h  = (int)SDL_ceilf(box->y + box->h) - (int)y0;
  if (w < 1 || h < 1) return;

  if (gManCompassTex != NULL && (gManCompassTexW != w || gManCompassTexH != h)) {
    SDL_DestroyTexture(gManCompassTex);
    gManCompassTex = NULL;
  }
  if (gManCompassTex == NULL) {
    gManCompassTex = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_RGBA8888,
                                       SDL_TEXTUREACCESS_TARGET, w, h);
    if (gManCompassTex != NULL) {
      SDL_SetTextureScaleMode(gManCompassTex, SDL_SCALEMODE_NEAREST);
      gManCompassTexW = w;
      gManCompassTexH = h;
    }
  }
  if (gManCompassTex == NULL) {
    sdl3DrawManCompassShape(box->x, box->y, scale, stroke, state, angle, yaw,
                            pitch, alpha);
    return;
  }

  SDL_Texture *prevTarget = SDL_GetRenderTarget(gRenderer);
  SDL_SetRenderTarget(gRenderer, gManCompassTex);
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 0);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
  sdl3DrawManCompassShape(box->x - x0, box->y - y0, scale, stroke, state,
                          angle, yaw, pitch, 255);
  SDL_SetRenderTarget(gRenderer, prevTarget);

  SDL_SetTextureBlendMode(gManCompassTex, SDL_BLENDMODE_BLEND);
  SDL_SetTextureAlphaMod(gManCompassTex, alpha);
  SDL_FRect dst = { x0, y0, (float)w, (float)h };
  SDL_RenderTexture(gRenderer, gManCompassTex, NULL, &dst);
  SDL_SetTextureAlphaMod(gManCompassTex, 255);
}
#endif

/* Render thread only: rebuild the man-status texture from the cached
   (dead, angle) values, at the zoom factor the classic chrome is drawn at.
   The texture is (MAN_STATUS_WIDTH+2)*(MAN_STATUS_HEIGHT+2)*zf and is blitted
   1:1, so the shape lands on the screen at exactly the size it was drawn. */
static void sdl3RenderManStatusTex(void) {
  SDL_Texture *prevTarget;
  SDL_assert(sdl3DrawOnRenderThread());
  if (!gRenderer || !gManStatusTex) return;

  /* Save/restore the caller's target: this runs mid-frame from
     sdl3RenderStatusPanels, where the active target may be the game
     render-to-texture, not the screen. */
  prevTarget = SDL_GetRenderTarget(gRenderer);

  SDL_SetRenderTarget(gRenderer, gManStatusTex);
  SDL_SetTextureBlendMode(gManStatusTex, SDL_BLENDMODE_NONE);
  {
    /* The box is filled as the status panels are. */
    SDL_Color fill = windowColour(WINDOW_COLOUR_PANELS);
    SDL_SetRenderDrawColor(gRenderer, fill.r, fill.g, fill.b, 255);
  }
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  sdl3DrawManStatusShape(0.0f, 0.0f, (float)gZoomFactor, 1.0f,
                         gManStatusDead, gManStatusAngle, 255);

  SDL_SetRenderTarget(gRenderer, prevTarget);
  gManStatusReady = true;
}

void sdl3DrawCopyManStatus(int x, int y) {
  (void)x; (void)y;
  /* flushed via sdl3RenderStatusPanels each frame */
}

void sdl3DrawSelectIndentsOn(buildSelect value, int x, int y) {
  (void)x; (void)y;
  /* sdl3DrawMainScreen calls this every frame with the sim's selection, so
     however it was changed — the keys, the click on the strip, the classic
     panel's own hit-test, the D-pad cycle, the tablet bar — this is where the
     full screen map's build strip is told to come up and show the new one.
     Only on an actual change: holding the strip up for the calls that find
     the selection already showing would leave it up for the whole game. */
  if (value != gCurrentBuildSelect) {
    gOverviewHudHoldUntil[OVERVIEW_HUD_PANEL_BUILD] =
        SDL_GetTicks() + OVERVIEW_HUD_HOLD_MS;
  }
  gCurrentBuildSelect = value;
}

void sdl3DrawNewGame(buildSelect value) {
  /* The new game's selection, taken without the change bringing the build
     strip up: the player did not pick it. The hold is dropped as well,
     because on wasm, iOS and Android the frame that starts the round draws
     sdl3DrawMainScreen before this runs; its per-frame sync has already seen
     the new selection against the old one and set the hold. */
  gCurrentBuildSelect = value;
  gOverviewHudHoldUntil[OVERVIEW_HUD_PANEL_BUILD] = 0;
  /* The full screen map's view keeps its camera spot, follow flag and last
     alive state, and would start the next round parked where the last one
     was left, or playing a respawn for a tank that died as it ended. It is
     made again on the first full screen frame. */
  overviewViewDestroy(gOverviewView);
  gOverviewView = NULL;
#if defined(WINBOLO_SCENE3D)
  /* The 3D view keeps its meshes of the last game's ground the same way. */
  scene3dViewReset(gScene3dView);
  /* And its respawn clock the tank's last state. */
  SDL_zero(gScene3dRespawn);
#endif
#if defined(__EMSCRIPTEN__)
  /* The web's 3D view the same way (src/wasm/web3d.c). */
  web3dNewGame();
#endif
  /* Its copy of the map memory goes with it. The copy is refreshed when the
     memory's change count differs from the one it was taken at, and each
     game's memory counts up from 0 again: an idle start reaches the same
     count the last game stood at, and the map drew the last game's memory
     until something changed. */
  overviewSnapshotDestroy(gOverviewSnapshot);
  gOverviewSnapshot    = NULL;
  gOverviewPrepPending = FALSE;
}

void sdl3DrawSelectIndentsOff(buildSelect value, int x, int y) {
  (void)value; (void)x; (void)y;
  /* No-op: background.bmp already shows all buttons in off state */
}

void sdl3DrawStartDelay(RECT *rcWindow, int32_t srtDelay) {
  (void)rcWindow;
  if (srtDelay <= 0 || gRenderer == NULL) return;
  int originX = MAIN_OFFSET_X * gZoomFactor;
  int originY = MAIN_OFFSET_Y * gZoomFactor;
  int tileW   = TILE_SIZE_X   * gZoomFactor;
  int tileH   = TILE_SIZE_Y   * gZoomFactor;
  int areaW   = MAIN_SCREEN_SIZE_X * tileW;
  int areaH   = MAIN_SCREEN_SIZE_Y * tileH;
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255);
  SDL_FRect r = { (float)originX, (float)originY,
                  (float)areaW, (float)areaH };
  SDL_RenderFillRect(gRenderer, &r);

  /* Render "Game Starts in X" countdown text centred in the blacked-out area */
  if (gFontMsg) {
    char str[64];
    long secs = srtDelay / GAME_NUMGAMETICKS_SEC;
    snprintf(str, sizeof(str), SDL3DRAW_START_DELAY_TEXT, secs);
    SDL_Color white = {200, 200, 200, 255};
    int textW = 0;
    int textH = 0;
    SDL_Texture *tex = sdl3DrawStatusTextTexture(gFontMsg, str, white,
                                                 &textW, &textH);
    if (tex) {
      SDL_FRect d = {
        (float)originX + ((float)areaW - (float)textW) * 0.5f,
        (float)originY + ((float)areaH - (float)textH) * 0.5f,
        (float)textW, (float)textH
      };
      SDL_RenderTexture(gRenderer, tex, NULL, &d);
    }
  }
}

void sdl3DrawSetOwnArmour(BYTE armour, BYTE fullArmour) {
  SDL_SetAtomicInt(&gOwnArmour, ((int)armour << 8 | (int)fullArmour) + 1);
}

/* The one place the three view names are spelled. The classic corner label
   below and the full screen map's caption both come through here, so they
   cannot end up calling the same view different things. */
bool sdl3DrawGetItemViewLabel(ClientSim *cs, char *out, size_t outLen) {
  if (cs == NULL || out == NULL || outLen == 0) return false;
  switch (clientSimGetViewKind(cs)) {
    case VIEW_KIND_PILL:
      snprintf(out, outLen, "%s", langGetText(STR_ITEMVIEW_PILL));
      return true;
    case VIEW_KIND_BASE:
      snprintf(out, outLen, "%s", langGetText(STR_ITEMVIEW_BASE));
      return true;
    case VIEW_KIND_ALLY: {
      /* Name the ally we are riding along with. The player mirror is empty
         for a slot we have no name for yet; then just say what the view is. */
      const char *name = sdl3ImguiGetPlayerName(clientSimGetViewTarget(cs));
      if (name[0] != '\0') {
        MessageArgs args;
        memset(&args, 0, sizeof(args));
        snprintf(args.playerName, sizeof(args.playerName), "%s", name);
        snprintf(out, outLen, "%s",
                 langGetTextFmt(STR_ITEMVIEW_ALLY_NAMED, &args));
      } else {
        snprintf(out, outLen, "%s", langGetText(STR_ITEMVIEW_ALLY));
      }
      return true;
    }
    default:
      return false;
  }
}

void sdl3DrawItemInView(ClientSim *cs) {
  char label[128];
  if (!gRenderer || !sdl3DrawGetItemViewLabel(cs, label, sizeof(label))) return;
  SDL_Color white = {200, 200, 200, 255};
  int originX = MAIN_OFFSET_X * gZoomFactor;
  int originY = MAIN_OFFSET_Y * gZoomFactor;
  int fontH = 13 * gZoomFactor;
  float tx = (float)(originX + 2 * gZoomFactor);
  float ty = (float)(originY + MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y * gZoomFactor - fontH - 2 * gZoomFactor);
  sdl3DrawStatusRenderText(gFontMsg, label, white, tx, ty);
}

/* sdl3DrawResetCachedText, sdl3DrawMessages, sdl3DrawGetCachedMessages,
   sdl3DrawKillsDeaths, and sdl3DrawTankLabel moved to sdl3draw_status.c. */

void sdl3DrawGetTabletViewport(int *x, int *y, int *w, int *h, int *zoom) {
  if (x) *x = gTabletVpX;
  if (y) *y = gTabletVpY;
  if (w) *w = gTabletVpW;
  if (h) *h = gTabletVpH;
  if (zoom) *zoom = gTabletVpZoom;
}

void sdl3DrawSetDragOffset(int dx, int dy) {
  gDragOffsetX = dx;
  gDragOffsetY = dy;
}

void sdl3DrawGetDragOffset(int *dx, int *dy) {
  if (dx) *dx = gDragOffsetX;
  if (dy) *dy = gDragOffsetY;
}

void sdl3DrawSetStatusPanelOrigins(float tanksX, float tanksY,
                                    float pillsX, float pillsY,
                                    float basesX, float basesY) {
  gStatusTanksOrgX = tanksX;
  gStatusTanksOrgY = tanksY;
  gStatusPillsOrgX = pillsX;
  gStatusPillsOrgY = pillsY;
  gStatusBasesOrgX = basesX;
  gStatusBasesOrgY = basesY;
  /* sdl3draw_status's moved status renderers consult their own copy
     of these overrides via statusPanelOrigin(); push the new values. */
  sdl3DrawStatusSetPanelOrigins(tanksX, tanksY, pillsX, pillsY, basesX, basesY);
}

void sdl3DrawTabletStatusGrids(ClientSim *cs) {
  if (!gRenderer || !gTilesTex) return;

  sdl3DrawSetBasesStatusClear();
  {
    BYTE total = clientSimGetBaseCount(cs);
    for (BYTE i = 1; i <= total; i++) {
      sdl3DrawStatusBase(i, clientSimGetBaseAlliance(cs, i), FALSE);
    }
  }
  sdl3DrawSetPillsStatusClear();
  {
    BYTE total = clientSimGetPillCount(cs);
    for (BYTE i = 1; i <= total; i++) {
      sdl3DrawStatusPillbox(i, clientSimGetPillAlliance(cs, i), FALSE);
    }
  }
  sdl3DrawSetTanksStatusClear();
  for (BYTE i = 1; i <= MAX_TANKS; i++) {
    sdl3DrawStatusTank(i, clientSimGetTankAlliance(cs, i));
  }
}
