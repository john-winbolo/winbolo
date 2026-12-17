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
*Filename:      sdl3draw.h
*Purpose:
*  Phase 1-4 SDL3 mirror renderer. Opens a second window
*  alongside the Win32/DirectDraw window. Functions are
*  prefixed sdl3Draw* to avoid symbol collision while
*  both renderers coexist. Will be renamed draw* once
*  the Win32 path is removed.
*
*  Phase 4 adds sprites (shells/tanks/LGMs), status
*  panel render targets, bar textures and man-status.
*********************************************************/

#ifndef SDL3DRAW_H
#define SDL3DRAW_H

#include <SDL3/SDL.h>

/* Game view dimensions (logical pixels before zoom). */
#define SDL3_SCREEN_W 515
#define SDL3_SCREEN_H 325

#ifdef __cplusplus
extern "C" {
#endif
#include "global.h"
#include "viewport_types.h"  /* screen, screenMines, screenGunsight */
#include "client_enums.h"    /* buildSelect */
#include "screentank.h"      /* screenTanks, tank */
#include "screenbullet.h"    /* screenBullets */
#include "screenlgm.h"       /* screenLgm */
#include "client_sim.h"
/* Status / message / HUD renderers extracted in Phase C of
 * plans/ctrailer.md. sdl3draw.h re-exposes them transparently so
 * existing callers compile unchanged. */
#include "sdl3draw_status.h"
/* Pure geometry — no SDL, no ImGui — so both the drawing side and the ImGui
 * side can work from the same rectangles. */
#include "overview_hud_layout.h"
#include "gfx_settings.h"    /* GfxTextureFilter */
#include "sprite_atlas.h"    /* SpriteAtlas */

/* Portable RECT when not compiling on Windows */
#ifndef _WIN32
#ifndef _RECT_DEFINED
#define _RECT_DEFINED
typedef struct { long left, top, right, bottom; } RECT;
#endif
#endif

/*********************************************************
*NAME:          sdl3DrawSetup
*PURPOSE:
*  Opens the SDL3 mirror window and renderer.
*  Also creates all render-target textures used by
*  the status panels, bars and man-status circle.
*  Returns TRUE on success.
*********************************************************/
/*********************************************************
*NAME:          sdl3DrawGetZoomFactor
*PURPOSE:
*  Returns the current zoom factor (1, 2, or 4).
*********************************************************/
int sdl3DrawGetZoomFactor(void);
SDL_Window *sdl3DrawGetWindow(void);
SDL_Renderer *sdl3DrawGetRenderer(void);
SDL_Texture *sdl3DrawGetTilesTexture(void);
/* The main renderer's padded copy of the moving sprites, built off the
   sheet sdl3DrawGetTilesTexture returns (sprite_atlas.h says why). Writes
   its index to *atlas when atlas is not NULL. Both NULL when there is none,
   and a caller then draws its sprites from the sheet. */
SDL_Texture *sdl3DrawGetSpritesTexture(const SpriteAtlas **atlas);

/* The GPU device the window's renderer draws with, for the 3D view to draw
   with too. NULL when the renderer is not SDL's GPU 2D renderer: the game was
   started without WINBOLO_GPU_RENDERER=1, or no GPU device could be made. The
   renderer owns the device; never destroy it. Render thread only. */
SDL_GPUDevice *sdl3DrawGetGpuDevice(void);
/* Makes a texture the window's renderer can draw from a GPU colour texture
   the 3D view drew into, with no copy: pass scene3dGpuTargetColourTexture
   and the target's size. The texture shows whatever the last finished 3D
   frame left there, so make it once per target, not once per frame. Destroy
   it with SDL_DestroyTexture before the target is destroyed; that does not
   free the GPU texture. NULL when sdl3DrawGetGpuDevice is NULL.

   Order in one frame: scene3dGpuFrameBegin, the draws, scene3dGpuFrameEnd,
   then SDL_RenderTexture of this texture anywhere before SDL_RenderPresent.
   The 2D renderer hands its drawing to the GPU at present time, after the
   scene, so the picture is the one just drawn. */
SDL_Texture *sdl3DrawWrapGpuTexture(SDL_GPUTexture *colour, int width,
                                    int height);
/* The 3D view, which is drawn where the full screen map is: with it set, the
   in-window frame (sdl3DrawSetOverviewInWindow) shows the 3D scene under the
   same HUD panels, or, with sdl3DrawSetScene3dInClassic, the classic window
   shows it in its play field. Available is false unless the window's renderer is the
   GPU one and the view could be made on its device, which the first call
   finds out by making it. Setting it on where it is not available does
   nothing. IsScene3d
   is true while the 3D scene is what the window shows. The view is NULL until
   the first 3D frame has been drawn. */
struct Scene3dView;
bool sdl3DrawScene3dAvailable(void);
/* The same answer without making the view to find out: false where there is
   no GPU renderer or the view has been tried and could not be made, true
   otherwise. For a host that makes a view of its own and learns from that
   whether it can be made (a map preview), so the game's own view is not
   made, and the window held up for its shaders, just to ask. */
bool sdl3DrawScene3dMayBeAvailable(void);
/* The samples a pixel the game's 3D view is made with: its own where it is
   made, the preparation's while that runs, or what the 3D quality asks for.
   For a host's view drawn in the game's place (the menu's background game),
   so that it is made on the pipelines the preparation made. */
int sdl3DrawScene3dSamples(void);
/* Why the 3D view is not available. NEXT_START: the window has the plain
   renderer and the GPU one was not asked for, so a start with the 3D setting
   on can bring it. NEVER: the GPU renderer was tried at this start and could
   not be made, or the view could not be made on its device; a restart
   changes nothing. */
#define SDL3DRAW_SCENE3D_OK         0
#define SDL3DRAW_SCENE3D_NEXT_START 1
#define SDL3DRAW_SCENE3D_NEVER      2
int  sdl3DrawScene3dWhyNot(void);
/* The first making of the view in a run. With SetPrepareInFrames on (the
   game, whose screens draw the bar and the loading screen), the first ask
   of Available where the device's pipelines or the skin's models are still
   to be made starts the making and says no, and the view is made over the
   frames after until Available says yes; WhyNot says OK meanwhile and does
   not start it. AvailableOnPress is Available for an ask that comes from a
   press of the switch (the key, the menu, the controller, Settings): a
   making it starts is shown by a slim bar over the 2D picture, which stays
   up and playable, where Available's is shown by the full loading screen
   (the setting already on when the menu or a game opened). The pipelines
   are made on a thread of their own; the rest is done a small slice a
   frame on this one.
   Preparing is true while it is under way, and PrepareUnderBar while that
   is under the bar. PrepareShow is what to draw for it now
   (SCENE3D_PREP_SHOW_* of scene3d_prep.h). PrepareWant says whether the
   switch still waits for it: under the bar, false takes the switch back,
   the bar goes and the making finishes quietly; true brings the bar back.
   The window's screens call PrepareSlice once a frame, which does the next
   slice of work (behind the loading screen, none before the screen has
   been drawn once), and PrepareShown once they have drawn the bar or the
   screen; from then on until the making ends, and while a screen still
   draws the loading screen, the keys, presses, text and wheel are dropped
   from the event queue, and quit and the window's close pass. Under the
   bar nothing is held back. PrepareStatus is the step under way
   (SCENE3D_PREP_*, 0 for none) and how much of the whole is done.
   PrepareTakeFailed is true once after it ended because the view cannot be
   drawn here. A view that shows calls PrepareGroundDrawn after it draws, so
   that the loading screen waits for its first ground, which the view
   builds in its first frame: handing it to the builder's
   threads behind the screen took longer, as the frames between drew the
   view and the screen.
   PrepareLogo is the main menu's logo on the window's renderer, or NULL.
   PrepareSplash is the picture behind the loading screen: one of the JPEGs
   in data/splash, picked at random once a run, or NULL where there is
   none.
   WINBOLO_DEBUG_3D_PREP_SLOW=<milliseconds> makes each step last at least
   that long, for watching it on a fast computer. */
void sdl3DrawScene3dSetPrepareInFrames(bool on);
bool sdl3DrawScene3dAvailableOnPress(void);
bool sdl3DrawScene3dPreparing(void);
bool sdl3DrawScene3dPrepareUnderBar(void);
int  sdl3DrawScene3dPrepareShow(void);
void sdl3DrawScene3dPrepareWant(bool wanted);
void sdl3DrawScene3dPrepareSlice(void);
void sdl3DrawScene3dPrepareShown(void);
int  sdl3DrawScene3dPrepareStatus(float *progress);
bool sdl3DrawScene3dPrepareTakeFailed(void);
void sdl3DrawScene3dPrepareGroundDrawn(struct Scene3dView *view);
SDL_Texture *sdl3DrawScene3dPrepareLogo(void);
SDL_Texture *sdl3DrawScene3dPrepareSplash(void);
void sdl3DrawSetScene3d(bool on);
bool sdl3DrawIsScene3d(void);
struct Scene3dView *sdl3DrawScene3dView(void);
/* The 3D view in the classic window: with it set, and the scene on while the
   full screen frame is down, the classic window is drawn in 2D, background,
   panels and newswire, and the 3D scene is drawn over its 15x15 play field.
   IsScene3dInClassic is true while that is what the window shows, and
   GetScene3dClassicRect gives where the scene was last drawn, in renderer
   coordinates (ImGui's), false while it is not up or not yet drawn. */
void sdl3DrawSetScene3dInClassic(bool on);
bool sdl3DrawIsScene3dInClassic(void);
bool sdl3DrawGetScene3dClassicRect(float *outX, float *outY, float *outW,
                                   float *outH);
/* The 2D view drawn by the 3D view: with it set, and the 3D scene itself not
   on, the classic window's play field, or the full screen map in its frame,
   is drawn by the 3D view with the 3D skin, looking straight down from high
   up with north at the top on the very squares the 2D view shows at its
   scroll and zoom (scene3dViewSetFlat), and the 2D view's own marks, the
   build cursor, the names, the gunsight and the pill and base numbers, are
   drawn over it where the 2D view draws them. Everything else stays the 2D
   view's: its scrolling, zoom, pointer, keys and panels. The full screen map
   zoomed out to where it draws its squares plainly is drawn in 2D, and so
   is any frame the scene cannot be drawn in. Setting it on where the 3D view
   is not available does nothing, and it is never on in the touch layout. */
void sdl3DrawSetScene3dFlat(bool on);
/* Under Classic Mode and under an overview window of None the 3D picture is
   kept to the squares the classic view shows at its scroll, read with each
   snapshot (scene3dViewSetWindow), for a player and not a spectator.
   IsScene3dWindowed is true while the 3D view is on and kept to them;
   Scene3dWindowHas says whether a point, in map squares, is in them, and is
   true for every point while the picture is kept to none. */
bool sdl3DrawIsScene3dWindowed(void);
bool sdl3DrawScene3dWindowHas(float mapX, float mapY);
/* Asks for the 3D scene, as the next frame draws it and with no panel over
   it, to be saved as a PNG at path. Does nothing while the 3D view is off.
   TakePictureResult says how the last one went, once: 1 saved, -1 failed, 0
   nothing to tell. */
void sdl3DrawScene3dRequestPicture(const char *path);
int  sdl3DrawScene3dTakePictureResult(void);
/* Photo mode's say over the 3D frame (scene3d_photo.h), copied, or NULL, as
   it starts, for none. While `on` the scene takes the whole window, outside
   the touch layout, with no panel, ping or marker drawn over it. While
   `camera` too the camera is photo mode's: at `slide` and `zoom`, turning
   at once, and straight down only at the top of the slide.
   `markers` false leaves the gunsight's marker, the base beams and the grid
   out of the scene. */
typedef struct Sdl3DrawScene3dPhoto {
  bool  on;
  bool  camera;
  float slide;
  float zoom;
  bool  markers;
} Sdl3DrawScene3dPhoto;
void sdl3DrawSetScene3dPhoto(const Sdl3DrawScene3dPhoto *photo);
/* Photo mode's pictures: the 3D scene as the next frame draws it, read back
   from the GPU over the frames after it and written as a PNG at path on a
   thread of its own, so no frame waits for it. false, and nothing asked
   for, while the 3D view is off or a picture is still on its way.
   TakePhotoShotResult says how the last one went, once: 1 saved, -1 failed,
   0 nothing to tell yet. */
bool sdl3DrawScene3dPhotoShot(const char *path);
int  sdl3DrawScene3dTakePhotoShotResult(void);
/* The square the 3D view marks as under the mouse; negative for none. Each
   call puts the mark back to solid. */
void sdl3DrawSetScene3dHoverSquare(int mapX, int mapY);
/* Whether the marked square is drawn faint: a build target locked in with
   nothing steering it, as the classic view draws its own. */
void sdl3DrawSetScene3dHoverFaint(bool faint);

/* True while the 3D picture is blacked out for the start delay's countdown,
 * as the classic view's is, so nothing that marks the scene is drawn over
 * the black. */
bool sdl3DrawScene3dBlackedOut(void);
/* Whether the game is paused, for the 3D view, whose picture of the world
   stands still while it is (scene3dViewSetPaused). The client sets it each
   frame, before the frame is drawn. */
void sdl3DrawSetScene3dPaused(bool paused);
/* The 3D view's change to the full screen map and back (scene3d_handover.h),
   as the next frames draw it, copied: the camera turned to look straight
   down over the middle of the map's picture, from the height at which its
   squares are the map's size, and the map faded in over it
   (scene3dHandoverShowOf). From the start of the fade the map has the
   pointer, the panels are the map's and the 3D scene's own marks are left
   out. NULL, as it starts, is the 3D view as it is. */
struct Scene3dHandover;
void sdl3DrawSetScene3dHandover(const struct Scene3dHandover *h);
/* The straight down key's camera (scene3d_overhead.h), copied, as the client
   has it for the next frames: while it is on, and while it eases back, the
   3D camera is drawn at its slide and zoom and not the player's, looking
   straight down. NULL, as it starts, is off. */
struct Scene3dOverhead;
void sdl3DrawSetScene3dOverhead(const struct Scene3dOverhead *o);
/* The snapshot the 3D scene was drawn from by the last
   sdl3DrawFlushOverviewInWindow, handed out once, so a host can draw the
   corner map from the same copy of the sim without filling another. NULL
   when no 3D scene has been drawn since the last call. The snapshot stays
   the renderer's own and valid until the next frame fills it. */
const struct OverviewSnapshot *sdl3DrawScene3dTakeSnapshot(void);
/* A check for machines with no display to look at: with WINBOLO_FRAME_DUMP
   set to a .bmp path, saves the picture about to be presented, once, on the
   180th call. Called just before SDL_RenderPresent by the welcome screen and
   the in-game loop; does nothing without the variable. */
/* True while the WINBOLO_DEBUG_UI script holds the key with that scancode. */
bool sdl3DrawDebugUiKeyHeld(int scancode);
/* Whether a WINBOLO_DEBUG_UI pingdown step is holding that SDL mouse button. */
bool sdl3DrawDebugUiButtonHeld(int button);
void sdl3DrawDebugFrameDump(void);
/* Saves the picture about to be presented to a .bmp path, now. */
bool sdl3DrawDebugDumpTo(const char *path);

/* In-window Map Overview mode: the overview fills the game window and the
   classic 15x15 view and chrome are not drawn. */
void sdl3DrawSetOverviewInWindow(bool active);
bool sdl3DrawIsOverviewInWindow(void);
struct OverviewView *sdl3DrawOverviewInWindowView(void);
/* The in-window frame's drawing half. sdl3DrawMainScreen, called inside the
   frame's client-mutex hold, only prepares the frame in this mode: it fills
   the render snapshot and the HUD's source frame and returns. The driver
   calls this after clientMutexRelease and before the ImGui pass to draw the
   map, the window blit and the HUD from what was prepared. A no-op when no
   frame is waiting, so it is safe to call every frame in every mode. */
void sdl3DrawFlushOverviewInWindow(void);
/* Where the overview was last blitted, in renderer coordinates — which are
   ImGui's coordinates in every mode we ship. False when the mode is off or
   nothing has been drawn yet. */
bool sdl3DrawGetOverviewInWindowRect(float *outX, float *outY,
                                     float *outW, float *outH);
/* The HUD geometry the last in-window frame used, so the ImGui side can put
   its hit-testing on the same rectangles the blit used. False when the mode
   is off or no HUD was laid out. */
bool sdl3DrawGetOverviewHudLayout(OverviewHudLayout *out);

/* The build strip over the 3D view, which the ImGui side draws in the view's
   own style in place of the classic frame's slice: the five build items'
   pictures (trees, road, building, pillbox, mine, as the buildSelect enum),
   drawn by the 3D view from its own models and premultiplied by their alpha;
   the strip's opacity, 0 to 1, from its transparency setting and the fade
   under the pointer; and the item selected, as a buildSelect. False, with
   nothing set, when the last in-window frame drew the classic slice or no
   strip at all. The textures last until the next in-window frame. */
#define SDL3DRAW_BUILD_ITEMS 5
bool sdl3DrawGetScene3dBuildStrip(SDL_Texture *pictures[SDL3DRAW_BUILD_ITEMS],
                                  float *alpha, int *selected);

/* How see-through each of the full screen map's three HUD panels is drawn:
   the newswire along the bottom, the build items down the left edge and the
   status column on the right. Each is a percentage — 0 solid, capped short of
   invisible — and the setters clamp. Auto-hide is the newswire's own: on, it
   drops off the bottom edge once no new message has arrived for a while; off,
   it stays up. All four are player settings, loaded and saved with the rest in
   gamefront.c. The cap is here so the settings sliders stop where the clamp
   does. */
#define OVERVIEW_HUD_TRANSPARENCY_MAX 90

void sdl3DrawSetNewswireTransparency(int percent);
int  sdl3DrawGetNewswireTransparency(void);
void sdl3DrawSetNewswireAutoHide(bool on);
bool sdl3DrawGetNewswireAutoHide(void);
/* Move the newswire's slide on to now and return where it is: 0 fully on
   screen, 1 fully off the bottom edge (newswire_slide.h). It follows the
   newest message and the auto-hide setting above. Every newswire that hides
   itself draws from this one slide: the full screen map's and the touch
   layout's. Safe to call more than once a frame. */
float sdl3DrawNewswireSlideStep(void);
/* Where the touch layout's newswire strip goes (sdl3DrawNewswireStrip): its
   top-left at rest and its width, the line it slides off by, the font size,
   and the alphas of its text and its backing, 0 to 1. Set by the tablet
   overlay each frame; the draw uses the last one set. */
void sdl3DrawSetTabletNewswire(float x, float y, float w, float edge,
                               int fontPx, float textAlpha, float backAlpha);
void sdl3DrawSetBuildPanelTransparency(int percent);
int  sdl3DrawGetBuildPanelTransparency(void);
void sdl3DrawSetStatusPanelTransparency(int percent);
int  sdl3DrawGetStatusPanelTransparency(void);

/* One of the transparency settings above as the two alphas, 0 to 1, a panel
   is drawn at: its pieces (artwork, text, frame) and the black backing under
   them. The full screen map's HUD draws at these, and so do the touch
   layout's panels over its full screen map, so a setting looks the same on
   both. */
void sdl3DrawHudPanelAlphas(int transparency, float *pieceAlpha,
                            float *backingAlpha);

/* The touch layout's full screen (iOS): with the Full Screen choice on
   (gameFrontFullScreen) and the in-window map up, the map fills the whole
   screen instead of the game view's square, and the touch controls are drawn
   over it where they always are. The square is still laid out and still
   returned by sdl3DrawGetTabletViewport, since the controls and the touch
   input are placed from it. False on every other platform and layout. */
bool sdl3DrawIsTabletMapFullScreen(void);

/* Which of the three panels the pointer is resting on. A panel named here
   fades up to solid and holds there until it stops being named, so a panel
   left see-through enough to play through can still be read by pointing at
   it; one set solid has nowhere to fade and none of this shows on it. The
   input half calls this while it is already hit-testing the same three rects
   to keep clicks on the panels off the map. */
void sdl3DrawSetHudPanelHover(bool overStatus, bool overBuild,
                              bool overNewswire);

/* Counter bumped every time the tile atlas is rebuilt. A caller that
 * builds its own sheet from tileLoaderBuildSheet can hold the value it
 * last saw and rebuild when it no longer matches — that is how a skin
 * change reaches an atlas the renderer does not own. */
unsigned int sdl3DrawGetTilesGeneration(void);

/* TRUE if the caller is on the thread that created the renderer. The SDL
 * renderer / Metal command queue must only be touched from that thread, so
 * sim-tick front-end callbacks that would otherwise draw defer to the
 * per-frame render pass and use this to gate any direct GPU work. */
bool sdl3DrawOnRenderThread(void);

/* Live game-render destination rect + scale, used by UI overlays to
 * pin themselves to the actual on-screen game viewport (which can be
 * letterboxed / pillarboxed / non-integer scaled in custom zoom). Any
 * pointer may be NULL. */
void sdl3DrawGetGameRect(float *destX, float *destY,
                          float *destW, float *destH, float *scale);

/* Atlas sheet scale used when blitting from the texture returned by
 * sdl3DrawGetTilesTexture. Sprite source coords stored in the legacy
 * tables (e.g. mapViewPosX/Y) are at scale 1; multiply by this factor
 * before passing to SDL_RenderTexture. Returns 1 when the atlas has
 * not been loaded. */
int sdl3DrawGetSheetScale(void);

/* Build the gunsight crosshair from data/crosshairs_17x17.png — a 17x17
 * sprite whose centre pixel (8,8) sits on the aim point. NULL when the
 * asset is missing or the decode fails; the caller owns the texture and
 * destroys it. A second window has to make its own copy: an SDL texture
 * only works on the renderer that created it. */
SDL_Texture *sdl3DrawCreateCrosshairTexture(SDL_Renderer *r);

SDL_Texture *sdl3DrawGetManStatusTexture(bool *ready);
bool sdl3DrawGetManStatusState(bool *isDead, TURNTYPE *angle);

/* Disable/restore render logical presentation for ImGui dialogs.
 * On Android (non-tablet), the game uses logical presentation which
 * causes a coordinate mismatch with ImGui touch input. */
void sdl3DrawDisableLogicalPresentation(void);
void sdl3DrawRestoreLogicalPresentation(void);

/*********************************************************
*NAME:          sdl3DrawGameToWindowCoords
*PURPOSE:
*  Game logical coordinates -> window pixels. The inverse of
*  the window->game transform the event handler uses, for
*  overlays drawn by ImGui (window pixels) but positioned
*  from game state. Points outside the game area map too.
*
*ARGUMENTS:
*  gameX/gameY - point in game logical coordinates
*  winX/winY   - receive the window-pixel position
*********************************************************/
bool sdl3DrawGameToWindowCoords(float gameX, float gameY,
                                float *winX, float *winY);

/*********************************************************
*NAME:          sdl3DrawGameToRenderCoords
*PURPOSE:
*  Game logical coordinates -> the renderer's own coordinate
*  space: what ImGui draws in, and what
*  SDL_ConvertEventToRenderCoordinates turns an event into.
*  The two differ only when a logical presentation is set
*  (Steam Deck, Android desktop mode, mobile tablet), where
*  the game is drawn straight into the logical surface and
*  window pixels are the scaled-up ones outside it. Overlays
*  that ImGui paints want this one, not the window-pixel
*  version above.
*
*ARGUMENTS:
*  gameX/gameY     - point in game logical coordinates
*  renderX/renderY - receive the position in render coordinates
*********************************************************/
bool sdl3DrawGameToRenderCoords(float gameX, float gameY,
                                float *renderX, float *renderY);

/*********************************************************
*NAME:          sdl3DrawGetMainViewGameRect
*PURPOSE:
*  The 15x15 main view rectangle in game logical coordinates
*  and the pixel size of one map square in it. Hides the
*  desktop / tablet difference in where the view sits and how
*  far it is zoomed. Returns false when there is no view.
*
*ARGUMENTS:
*  outX/outY         - receive the view's top-left
*  outW/outH         - receive the view's size
*  outTileW/outTileH - receive one map square's size
*********************************************************/
bool sdl3DrawGetMainViewGameRect(float *outX, float *outY,
                                 float *outW, float *outH,
                                 float *outTileW, float *outTileH);

/*********************************************************
*NAME:          sdl3DrawHandleEvent
*PURPOSE:
*  Handle SDL events that affect draw-layer state —
*  currently mouse motion (cursor shape) and window
*  focus/leave (cursor restore).  Call this for every
*  event drained from the SDL queue on the main thread.
*********************************************************/
void sdl3DrawHandleEvent(ClientSim *cs, SDL_Event *ev);

bool sdl3DrawSetup(int zoomFactor);

/*********************************************************
*NAME:          sdl3DrawReconfigureZoom
*PURPOSE:
*  Reconfigures all zoom-dependent assets (tiles, fonts,
*  status panel, man-status and game render targets) in
*  place against the live renderer.  explicitZoom >= 1
*  uses that integer render zoom; 0 (Custom mode) derives
*  it from the current window size.  Does not touch the
*  renderer or window.
*********************************************************/
void sdl3DrawReconfigureZoom(int explicitZoom);

/*********************************************************
*NAME:          sdl3DrawReloadTiles
*PURPOSE:
*  Rebuilds only the tile atlas in place for a skin
*  change, re-reading the skin assets from disk.  Does
*  not touch the renderer, window, fonts, or zoom.
*********************************************************/
void sdl3DrawReloadTiles(void);

/*********************************************************
*NAME:          sdl3DrawReloadBackground
*PURPOSE:
*  Drops the cached game background for a skin change so
*  the next frame reads it again.  Destroys and clears the
*  texture only; the draw sites reload it lazily.
*********************************************************/
void sdl3DrawReloadBackground(void);

/*********************************************************
*NAME:          sdl3DrawGetBaseStockIcon
*PURPOSE:
*  The icon the status panel draws beside a base bar, for
*  drawing it elsewhere: item 0 is shells, 1 mines and 2
*  armour.  Returns the game background the icon is cut
*  from, loading it first if it is not yet, and fills uv
*  with the icon's left, top, right and bottom in it as
*  fractions of its size, and w and h with the icon's
*  size in the classic frame's pixels.  NULL for any
*  other item or when no background loads.
*  Render thread only; a skin change drops the texture
*  between frames.
*********************************************************/
SDL_Texture *sdl3DrawGetBaseStockIcon(int item, float uv[4], int *w, int *h);

/*********************************************************
*NAME:          sdl3DrawScaleModeForFilter
*PURPOSE:
*  Turns the player's texture filter setting into the SDL
*  scale mode that matches it.  Anything unrecognised maps
*  to nearest.  Lives here because gfx_settings.h has no
*  SDL of its own.
*********************************************************/
SDL_ScaleMode sdl3DrawScaleModeForFilter(GfxTextureFilter filter);

/*********************************************************
*NAME:          sdl3DrawSetTilesScaleMode
*PURPOSE:
*  Sets how the tile sheet is sampled.  Applies to the
*  current sheet when there is one, and is kept for every
*  sheet built afterwards, so calling it before the first
*  build is fine.  The status bar draws from the same
*  texture object and follows without a call of its own.
*********************************************************/
void sdl3DrawSetTilesScaleMode(SDL_ScaleMode mode);

/*********************************************************
*NAME:          sdl3DrawSetReconfigureGuard
*PURPOSE:
*  Marks the start (true) / end (false) of an in-place
*  zoom or skin reconfigure so sdl3DrawCleanup can assert
*  the renderer/window is never torn down during one.
*********************************************************/
void sdl3DrawSetReconfigureGuard(bool active);

/*********************************************************
*NAME:          sdl3DrawCleanup
*PURPOSE:
*  Destroys the SDL3 window, renderer and all textures.
*********************************************************/
void sdl3DrawCleanup(void);

/*********************************************************
*NAME:          sdl3DrawMainScreen
*PURPOSE:
*  Mirror of drawMainScreen. Draws background chrome,
*  scrolling map tiles, mine overlays, gunsight,
*  build-mode cursor, shells, tanks and LGMs.
*  After the clip rect is removed it calls
*  sdl3RenderStatusPanels() and then SDL_RenderPresent.
*********************************************************/
void sdl3DrawMainScreen(ClientSim *cs, screen *value, screenMines *mineView, screenTanks *tks,
                        screenGunsight *gs, screenBullets *sBullets, screenLgm *lgms,
                        RECT *rcWindow, bool showPillLabels, bool showBaseLabels,
                        int32_t srtDelay, bool isItemView, int edgeX, int edgeY,
                        bool useCursor, BYTE cursorLeft, BYTE cursorTop);

/*********************************************************
*NAME:          sdl3DrawRedrawAll
*PURPOSE:
*  Mirror of drawRedrawAll.  Redraws background chrome
*  and overlays all persistent status panels.
*********************************************************/
void sdl3DrawRedrawAll(ClientSim *cs, buildSelect value, RECT *rcWindow,
                       bool showPillsStatus, bool showBasesStatus);

/*********************************************************
*NAME:          sdl3DrawDownloadScreen
*PURPOSE:
*  Blacks the window and optionally shows a
*  "Downloading map data..." message (Phase 5).
*********************************************************/
void sdl3DrawDownloadScreen(ClientSim *cs, RECT *rcWindow, bool justBlack);

/*********************************************************
*NAME:          sdl3DrawReturningToLobby
*PURPOSE:
*  Same chrome + black playfield as sdl3DrawDownloadScreen
*  with justBlack=true, plus a centred "Returning to lobby"
*  caption. Rendered during the brief post-game window
*  where the server has sent CTRL_GAME_PHASE_GAME_OVER
*  but inLobby has not yet flipped.
*********************************************************/
void sdl3DrawReturningToLobby(ClientSim *cs);

/*********************************************************
*NAME:          sdl3DrawMainScreenBlack
*PURPOSE:
*  Mirror of drawMainScreenBlack — clears SDL window.
*********************************************************/
void sdl3DrawMainScreenBlack(RECT *rcWindow);

/* -------------------------------------------------------
 * Phase 4 — Status panel render-target functions
 * ------------------------------------------------------- */

/* sdl3DrawSetBasesStatusClear / sdl3DrawStatusBase / sdl3DrawCopyBasesStatus
 * and the pillbox / tank / *bars equivalents declared via
 * sdl3draw_status.h (#included above). */

/*********************************************************
*NAME:          sdl3DrawSetManClear
*PURPOSE:
*  Clears the man-status render target to black.
*********************************************************/
void sdl3DrawSetManClear(void);

/*********************************************************
*NAME:          sdl3DrawSetManStatus
*PURPOSE:
*  Draws the LGM direction circle on the man-status
*  render target.  If isDead the circle is filled red;
*  otherwise an outline is drawn with an arrow indicating
*  angle.  Copies the result to the screen immediately.
*  x/y are ignored (positions use MAN_STATUS_* constants).
*********************************************************/
void sdl3DrawSetManStatus(int x, int y, bool isDead, TURNTYPE angle);

/*********************************************************
*NAME:          sdl3DrawCopyManStatus
*PURPOSE:
*  Blits the man-status render target to the SDL3 window
*  at the zoomed MAN_STATUS_X/Y position.
*  x/y are ignored.
*********************************************************/
void sdl3DrawCopyManStatus(int x, int y);

/*********************************************************
*NAME:          sdl3DrawSelectIndentsOn
*PURPOSE:
*  Records the current build selection so that
*  sdl3RenderStatusPanels can draw the INDENT_ON tile
*  over the correct button.  x/y are ignored.
*********************************************************/
void sdl3DrawSelectIndentsOn(buildSelect value, int x, int y);

/* Drop what the last game left in the draw state as a game view opens: take
   the new game's build selection without bringing the full screen map's
   build strip up, drop any hold on the strip that a frame drawn before this
   call has already set, and let the full screen map's view be made afresh. */
void sdl3DrawNewGame(buildSelect value);

/*********************************************************
*NAME:          sdl3DrawSelectIndentsOff
*PURPOSE:
*  No-op. background.bmp already shows all buttons in
*  the off (un-indented) state.
*********************************************************/
void sdl3DrawSelectIndentsOff(buildSelect value, int x, int y);

/*********************************************************
*NAME:          sdl3DrawStartDelay
*PURPOSE:
*  Blacks out only the game-area rectangle while the
*  start-delay countdown is active.
*  srtDelay is used as a guard (no-op when <= 0).
*********************************************************/
void sdl3DrawStartDelay(RECT *rcWindow, int32_t srtDelay);

/*********************************************************
*NAME:          sdl3DrawSetOwnArmour
*PURPOSE:
*  The player's own tank's armour and what a full tank
*  holds, for the smoke from it in the 3D view when it is
*  damaged. Called by the game's own updates of its tank's
*  status bars and by nothing else, so what the 3D view
*  is given is never another tank's. May be called from
*  the thread the game ticks on.
*********************************************************/
void sdl3DrawSetOwnArmour(BYTE armour, BYTE fullArmour);

/*********************************************************
*NAME:          sdl3DrawItemInView
*PURPOSE:
*  Names the current item view at the bottom of the game
*  area — "Pillbox View", "Base View", or "Allied Tank
*  View" with the ally's player name. Draws nothing in the
*  tank view.
*********************************************************/
void sdl3DrawItemInView(ClientSim *cs);

/*********************************************************
*NAME:          sdl3DrawGetItemViewLabel
*PURPOSE:
*  Fills out with the name of the current item view and
*  returns true.  Returns false, writing nothing, in the
*  tank view and for a NULL cs.  The one place the three
*  view names are spelled: the classic corner label and the
*  full screen map's caption both take their text from here.
*********************************************************/
bool sdl3DrawGetItemViewLabel(ClientSim *cs, char *out, size_t outLen);

/* sdl3DrawResetCachedText / sdl3DrawMessages / sdl3DrawKillsDeaths /
 * sdl3DrawTankLabel declared via sdl3draw_status.h (#included above). */

/*********************************************************
*NAME:          sdl3DrawGetTabletViewport
*PURPOSE:
*  Returns the last computed tablet viewport bounds and
*  effective zoom.  Returns zeros if not in tablet mode.
*  In the touch layout's full screen it is still the
*  15x15 view's square, which the map is drawn beyond.
*********************************************************/
void sdl3DrawGetTabletViewport(int *x, int *y, int *w, int *h, int *zoom);

/* The touch layout's left column, in the layout's units: the top left of the
   tanks grid (the pills and bases grids follow below it) and the kills and
   deaths panel under the three, whose width is zero when there is no room
   for it. False with no view laid out. */
bool sdl3DrawGetTabletStatusColumn(float *outX, float *outY, SDL_FRect *outKd);

/* How wide the touch layout's frames are, in the layout's units: the bevels
   round the game view, the status column and the right gutter's panel, and
   the bar between two panels of a column. Zero with no view laid out. */
int sdl3DrawGetTabletBevel(void);

/* The background art (the active skin's, or data/background.bmp), loaded if
   it is not yet; NULL when it cannot be. The touch layout cuts the classic
   screen's small icons out of it. Render thread only. */
SDL_Texture *sdl3DrawGetBackgroundTexture(void);

/*********************************************************
*NAME:          sdl3DrawSetDragOffset / GetDragOffset
*PURPOSE:
*  Set/get the drag-scroll pixel offset for smooth sub-tile
*  scrolling in tablet mode. Values are in zoomed pixels.
*********************************************************/
void sdl3DrawSetDragOffset(int dx, int dy);
void sdl3DrawGetDragOffset(int *dx, int *dy);

/* When true, the build-mode cursor reticle is drawn at 50% alpha (used to
   show a locked build target while build/cursor mode is off). Solid when
   false. Set each frame before sdl3DrawMainScreen. */
void sdl3DrawSetCursorFaint(bool faint);

/*********************************************************
*NAME:          sdl3DrawSetStatusPanelOrigins
*PURPOSE:
*  Override the screen positions of the tanks/pills/bases
*  status grids. Pass -1 for any value to use the desktop
*  default. Positions are in zoomed pixel coordinates.
*********************************************************/
void sdl3DrawSetStatusPanelOrigins(float tanksX, float tanksY,
                                    float pillsX, float pillsY,
                                    float basesX, float basesY);

/*********************************************************
*NAME:          sdl3DrawTabletStatusGrids
*PURPOSE:
*  Renders status grids (tanks/pills/bases) for tablet mode
*  using the same SDL rendering as desktop (BLENDMODE_NONE).
*  Call after sdl3DrawSetStatusPanelOrigins() has set the
*  gutter positions.
*********************************************************/
void sdl3DrawTabletStatusGrids(struct ClientSim *cs);

/* sdl3DrawGetCachedMessages declared via sdl3draw_status.h (#included
 * above). The tablet overlay uses it to render messages via ImGui. */

void sdl3DrawGetCachedTankStats(BYTE *shells, BYTE *mines, BYTE *armour, BYTE *trees);
void sdl3DrawGetCachedBaseStats(BYTE *shells, BYTE *mines, BYTE *armour, bool *hasBase);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SDL3DRAW_H */
