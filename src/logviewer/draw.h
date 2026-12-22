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
*Name:          Draw
*Filename:      draw.h
*Author:        John Morrison
*Creation Date: 13/12/98
*Last Modified: 28/5/00
*Purpose:
*  System Specific Drawing routines (Uses SDL3)
*********************************************************/

#ifndef _DRAW_H
#define _DRAW_H

#include "lv_global.h"
#include "backend.h"

/* Size of the message string on the screen */
#define MESSAGE_STRING_SIZE 68

/* Length of the kills/Deaths string */
#define STRING_SIZE 3

/* An Null Charector */
#define EMPTY_CHAR '\0'


/*********************************************************
*NAME:          lv_drawSetup
*AUTHOR:        John Morrison
*CREATION DATE: 13/10/98
*LAST MODIFIED:  29/4/00
*PURPOSE:
*  Sets up drawing systems, direct draw structures etc.
*  Returns whether the operation was successful or not
*
*ARGUMENTS:
* appInst - Handle to the application (Required to 
*           load bitmaps from resources)
* appWnd  - Main Window Handle (Required for clipper)
*********************************************************/
BYTE lv_drawSetup(void);

/*********************************************************
*NAME:          lv_drawCleanup
*AUTHOR:        John Morrison
*CREATION DATE: 13/12/98
*LAST MODIFIED: 13/2/98
*PURPOSE:
*  Destroys and cleans up drawing systems, direct draw 
*  structures etc.
*
*ARGUMENTS:
*
*********************************************************/
void lv_drawCleanup(void);

/*********************************************************
*NAME:          lv_drawMainScreen
*AUTHOR:        John Morrison
*CREATION DATE: 31/10/98
*LAST MODIFIED: 27/05/00
*PURPOSE:
*  Updates the Main Window View
*
*ARGUMENTS:
*  value    - Pointer to the sceen structure
*  mineView - Pointer to the screen mines structure
*  tks      - Pointer to the screen tank structure
*  gs       - Pointer to the screen gunsight structure
*  sBullets - The screen Bullets structure
*  lgms     - Screen Builder structure
*  showPillLabels - Show the pillbox labels?
*  showBaseLabels - Show the base labels?
*  srtDelay       - The start delay in ticks.
*                  If greater then 0 should draw countdown
*  isPillView     - TRUE if we are in pillbox view
*  edgeX          - Edge X offset for smooth scrolling
*  edgeY          - Edge Y offset for smooth scrolling
*  useCursor      - True if to draw the cursor
*  cursorLeft     - Cursor left position
*  cursorTop      - Cursor Top position
*********************************************************/
void lv_drawMainScreen(screen *value, screenMines *mineView, screenTanks *tks, screenGunsight *gs, screenBullets *sBullets, screenLgm *lgms, BYTE showPillLabels, BYTE showBaseLabels, int32_t srtDelay, BYTE isPillView, int edgeX, int edgeY, BYTE useCursor, BYTE cursorLeft, BYTE cursorTop);

/*********************************************************
*NAME:          lv_drawGetFrameRate
*AUTHOR:        John Morrison
*CREATION DATE: 16/12/98
*LAST MODIFIED: 16/12/98
*PURPOSE:
*  Returns the frame rate being achieved
*
*ARGUMENTS:
*
*********************************************************/
int lv_drawGetFrameRate(void);

/*********************************************************
*NAME:          lv_drawTankLabelCount / lv_drawTankLabelGet
*PURPOSE:
*  The tank names for the world in the render target, drawn
*  over the blit instead of into the target so they are
*  rasterized at the size they appear. Count rasterizes them
*  for a map drawn at `scale` screen pixels per pixel of the
*  map at 1x (16 a square) and returns how many there are. Get
*  gives one: a white texture of the name (tint it for the fill
*  and the shadow), its top-left in pixels of the map at 1x
*  (the render target's pixels divided by
*  lv_windowGetZoomFactor) and its pixel size; an out pointer
*  may be NULL. A name keeps its texture across Count calls
*  until it leaves the screen or the size changes. Both work
*  on the screen's names (LV_TANK_LABELS_SCREEN).
*********************************************************/
struct SDL_Texture;
int  lv_drawTankLabelCount(float scale);
BYTE lv_drawTankLabelGet(int index, struct SDL_Texture **outTex, int *outX, int *outY,
                         int *outW, int *outH);

/*********************************************************
*NAME:          lv_drawTankLabelsOver
*PURPOSE:
*  Draws the names over an image of the render target on the
*  current render target of the viewer's renderer: src is the
*  part of the map the image holds, in pixels of the map at 1x
*  (16 a square, whatever scale the target is drawn at), dst
*  where it went, in pixels of its texture. The names are rasterized
*  at dst->w / src->w and drawn in the game's look, grey over
*  a black shadow. The viewer's own blit draws its names with
*  this, and so does a GIF export over the frame it has drawn
*  the target into. The names are rasterized and kept per
*  use: the screen's at its scale, an export's at the GIF's,
*  so an export in the middle of a screen frame never flushes
*  the screen's textures or reopens its font.
*********************************************************/
typedef enum {
    LV_TANK_LABELS_SCREEN = 0,   /* the blit and the embedding host's image */
    LV_TANK_LABELS_EXPORT,       /* a GIF export's frame */
    LV_TANK_LABEL_USES
} LvTankLabelUse;
struct SDL_FRect;
void lv_drawTankLabelsOver(LvTankLabelUse use, const struct SDL_FRect *src,
                           const struct SDL_FRect *dst);

/* The two small bars over each live tank on the map: its armour, and under
 * that its shells (lv_tank_bars.h). Off until set. Drawn over the map in the
 * viewer's own window only: not in the game view, not when the viewer is
 * embedded, and not in an exported picture. */
void lv_drawSetTankBars(BYTE on);
BYTE lv_drawGetTankBars(void);

/* The small marker over each live tank for its builder
 * (lv_builder_status.h): nothing while he is in the tank, an arrow toward
 * him while he is out, a parachute and the time until the new one is in the
 * tank while he is dead. It sits above the bars when they are on. Off until
 * set. Drawn where the bars are drawn, and only there. */
void lv_drawSetBuilderStatus(BYTE on);
BYTE lv_drawGetBuilderStatus(void);

/* The number of each pillbox that stands on the map, beside it
 * (lv_pill_numbers.h). On until set. Drawn where the bars are drawn: in the
 * viewer's own window, not in the game view. */
void lv_drawSetPillNumbers(BYTE on);
BYTE lv_drawGetPillNumbers(void);

/* The number of each base on the map, beside it, in the look and the place
 * of the pillbox numbers. Off until set. Drawn where the pillbox numbers
 * are drawn. */
void lv_drawSetBaseNumbers(BYTE on);
BYTE lv_drawGetBaseNumbers(void);

/* The hit area round each live tank and each builder out of his tank, as
 * thin outlines (lv_hitbox.h): the circle a shell must reach to hit the
 * tank, and the area an explosion must be in to kill the builder. Drawn at
 * the places the tanks and the builders are drawn, so with the lag view on
 * they are where the chosen player's screen had them. Off until set. Drawn
 * where the bars are drawn: in the viewer's own window, not in the game
 * view. */
void lv_drawSetHitBoxes(BYTE on);
BYTE lv_drawGetHitBoxes(void);

/* Target pixels per art pixel: the scale the render target is drawn at, so
 * a map square is 16 times this target pixels. It is the zoom the map has on
 * the display (the zoom times the display's pixel density) rounded up, at
 * least 1 and 1 below a zoom of 1, at most lv_drawGetSheetScale, and small
 * enough that the target fits the renderer's largest texture
 * (lv_target_scale.h). The target is made again when it changes. */
BYTE lv_windowGetZoomFactor(void);

/* The slot of the live tank drawn at a point of the window (in points, as
 * the mouse is), or -1 for none. The box tested is the tank's picture, and
 * never under 12 points a side; with two tanks under the point the nearer
 * middle wins (lv_tank_pick.h). */
int lv_drawTankAtPoint(float xPoints, float yPoints);

/* The ring that flashes on the map round the place of an event the user went
   to (lv_event_flash.h). Start: at a map square, in the colour of a team, or
   white alone for team -1; call it after the jump. A ring that is running is
   started again. Cancel ends it at once. Active: 1 while one is running. */
void lv_drawEventFlashStart(int mapX, int mapY, int team);
void lv_drawEventFlashCancel(void);
int lv_drawEventFlashActive(void);
/* For a host that draws a view of the map itself (the game view): the
   ring's map square, and the ring or its edge arrow at a place on screen. */
int lv_drawEventFlashCell(int *mapX, int *mapY);
struct SDL_Rect;
void lv_drawEventFlashAt(float cx, float cy, float tilePx, const struct SDL_Rect *view);

#if defined(LV_SCENE3D)
/* What the 2D map draws over its picture, drawn over the 3D scene the view
 * last drew, which lies over (rx, ry), rw x rh, in framebuffer pixels: pillbox
 * numbers, the tanks' bars, the builders' markers, pings, the scenario's
 * markers, the declared regions and the ring of an event. Each follows the
 * option the 2D map draws it by. After lv_view3dFrame and before the panels. */
struct Scene3dView;
void lv_drawView3dOverlays(const struct Scene3dView *view, float rx, float ry,
                           float rw, float rh);
#endif

/*********************************************************
*NAME:          lv_drawGetSDLWindow
*AUTHOR:        ImGui Migration
*PURPOSE:
*  Returns the SDL window handle for ImGui integration
*
*ARGUMENTS:
*  None
*RETURNS:
*  SDL_Window* pointer or NULL if not initialized
*********************************************************/
struct SDL_Window* lv_drawGetSDLWindow(void);

/*********************************************************
*NAME:          lv_drawGetSDLRenderer
*AUTHOR:        ImGui Migration
*PURPOSE:
*  Returns the SDL renderer handle for ImGui integration
*
*ARGUMENTS:
*  None
*RETURNS:
*  SDL_Renderer* pointer or NULL if not initialized
*********************************************************/
struct SDL_Renderer* lv_drawGetSDLRenderer(void);

/* The GPU device behind the renderer, which the 3D view draws with. NULL on
 * any renderer but SDL's GPU one. */
struct SDL_GPUDevice* lv_drawGetGpuDevice(void);

/*********************************************************
*NAME:          lv_drawGetGameTexture
*AUTHOR:        ImGui Migration
*PURPOSE:
*  Returns the game render texture for ImGui viewport display
*
*ARGUMENTS:
*  None
*RETURNS:
*  SDL_Texture* pointer or NULL if not initialized
*********************************************************/
struct SDL_Texture* lv_drawGetGameTexture(void);

/*********************************************************
*NAME:          lv_drawSetEmbedded / lv_drawSetEmbedViewport
*PURPOSE:
*  Embed mode. When enabled, lv_drawMainScreen and
*  lv_drawBlitGameTexture paint only into the render target
*  and never blit it to the framebuffer (the host draws the
*  texture inside its own ImGui frame), the menu-bar offset
*  is 0 at every site, and lv_drawApplyZoomStep sizes the
*  tile grid from the viewport set here instead of the
*  window.
*********************************************************/
void lv_drawSetEmbedded(int enabled);
void lv_drawSetEmbedViewport(int w, int h);

/*********************************************************
*NAME:          lv_drawGetGameTargetSize
*PURPOSE:
*  Returns the render target's pixel dimensions, which are
*  (sizeX+1, sizeY+1) tiles — one tile larger than the
*  visible slice — at lv_windowGetZoomFactor pixels per art
*  pixel. An embedding host needs them to turn the visible
*  slice into texture UVs. Out-params are optional.
*********************************************************/
void lv_drawGetGameTargetSize(int *outW, int *outH);

/*********************************************************
*NAME:          lv_drawGetMapBlit
*PURPOSE:
*  The last blit of the map into the viewer's own window:
*  the slice of the render target it took (src, x y w h in
*  render-target pixels, lv_windowGetZoomFactor of them to
*  an art pixel), where that slice went (dst, x y w
*  h in framebuffer pixels), and the framebuffer pixels to
*  each window point. The recording mode's crop frame is
*  drawn on that view and a GIF is read from it. False in
*  the game view, embedded, and before the first blit.
*  Out-params are optional.
*********************************************************/
bool lv_drawGetMapBlit(float src[4], float dst[4], float *pxScale);

/*********************************************************
*NAME:          lv_drawGetTilesTexture / lv_drawGetSheetScale
*PURPOSE:
*  Expose the unified SVG/PNG/BMP tile atlas (and its build
*  scale) so the standalone game-view path can construct a
*  MapViewCtx pointing at the same atlas this module
*  already maintains. The atlas is built at 4 times the
*  classic layout (64 px a square), or less when
*  the renderer cannot hold it: a reader of a cell at
*  (x, y, w, h) of the classic 1x layout multiplies all
*  four by lv_drawGetSheetScale.
*********************************************************/
struct SDL_Texture* lv_drawGetTilesTexture(void);
int lv_drawGetSheetScale(void);

/* The colour a panel draws a team in: the colour of palette entry `palette`
 * (the team's entry, lv_screenTeamColour) as the map draws it, made lighter
 * where it would be too dark to see on a dark panel. Channels are 0..1. */
void lv_drawTeamPanelColour(int palette, float *r, float *g, float *b);

/* The map's own picture of a pillbox (isBase 0, at full armour) or a base
 * (isBase 1), for a panel to draw small: the sheet and the place in it, in
 * pixels of the sheet. A team's number gives the picture in that team's
 * colour, out of items.bmp, as the map draws it. A number under 0 gives the
 * one no team holds: the pillbox out of items.bmp in the Team Colours
 * dialog's Neutral colour (the game's red pillbox out of the tile atlas
 * while team colours are off or a perspective is on:
 * lv_screenNeutralPillEntry), the game's neutral base out of the tile
 * atlas. FALSE when the sheet is not there. */
bool lv_drawItemPicture(int isBase, int team, struct SDL_Texture **tex, float *sx, float *sy,
                        float *sw, float *sh);

/* The map's own picture of a builder, for a panel: the sheet and the place
 * in it. parachute 0 is the standing builder (3 by 4), 1 the tile of the
 * builder who flies in after one died (16 by 16). FALSE when the sheet is
 * not there. */
bool lv_drawBuilderPicture(int parachute, struct SDL_Texture **tex, float *sx, float *sy,
                           float *sw, float *sh);

/*********************************************************
*NAME:          lv_drawGetHudShapesTexture
*PURPOSE:
*  The strip of grey status shapes the HUD panel multiplies
*  a team colour into: LV_HUD_SHAPE_COUNT cells in a row, in
*  the order and with the padding lv_hud.h gives. Built from
*  the tile atlas's status icons whenever the atlas is, and
*  destroyed with it. NULL when there is none.
*********************************************************/
struct SDL_Texture* lv_drawGetHudShapesTexture(void);

/* The game's background picture (data/background.bmp), which holds the well
 * the game's four tank gauges stand in. Loaded on the first call; NULL when
 * the renderer is not up yet or the file is missing. */
struct SDL_Texture* lv_drawGetStatusBackgroundTexture(void);

/*********************************************************
*NAME:          lv_drawScnMarker
*PURPOSE:
*  Draws one scenario map marker the way the game does: the
*  square outlined in the marker's palette colour with a
*  pointer above it, both breathing on the wall clock.
*  (cx, cy) is the centre of the square in the renderer's
*  current coordinates and tileW/tileH its size there. A
*  colour the palette draws nothing for draws nothing.
*  Both the overview and the game view call this, so the
*  two cannot disagree about how a marker looks.
*********************************************************/
void lv_drawScnMarker(struct SDL_Renderer *renderer, BYTE colour,
                      float cx, float cy, float tileW, float tileH,
                      uint32_t nowMs);

/*********************************************************
*NAME:          lv_drawRegionName / lv_drawRegion
*PURPOSE:
*  A declared region as Options -> Regions shows it.
*  lv_drawRegionName renders a region's name in font, in the
*  regions' colour, and returns the texture (the caller
*  destroys it) with its size in *outW, *outH; NULL for an
*  empty name or a failed render. lv_drawRegion outlines the
*  rectangle (x, y, w, h), in the renderer's current
*  coordinates, with a stroke sized from tileH, and draws the
*  name texture, when there is one, just inside its top-left
*  corner on a dark box. Both the overview and the game view
*  call these, so the two draw a region the same way.
*********************************************************/
struct TTF_Font;
struct SDL_Texture *lv_drawRegionName(struct SDL_Renderer *renderer,
                                      struct TTF_Font *font, const char *name,
                                      int *outW, int *outH);
void lv_drawRegion(struct SDL_Renderer *renderer, float x, float y,
                   float w, float h, float tileH,
                   struct SDL_Texture *name, int nameW, int nameH);

/*********************************************************
*NAME:          lv_drawScnMarkers
*PURPOSE:
*  Draws every scenario marker the followed player would
*  see, in marker order, with lv_drawScnMarker. (mapX, mapY)
*  is where the top-left corner of map square (0, 0) lands
*  in the renderer's current coordinates, pan included, and
*  tileW/tileH a square's size there. When squares is not
*  NULL, a marker on a map square outside it (x, y, w, h in
*  map squares) is skipped; NULL draws them all and leaves
*  the trimming to the renderer's clip. The markers breathe
*  on the wall clock (lv_drawClockMs).
*********************************************************/
void lv_drawScnMarkers(struct SDL_Renderer *renderer, float mapX, float mapY,
                       float tileW, float tileH,
                       const struct SDL_Rect *squares);

/*********************************************************
*NAME:          lv_drawSetFixedClock / lv_drawClockMs
*PURPOSE:
*  The clock the game view's moving parts go by (the
*  newswire's scroll, the death static) and the scenario
*  markers breathe on: SDL_GetTicks, in ms. A host that
*  draws a recording into frames (WbvRender) sets it to the
*  recording's own time before each tick and frame, so the
*  same span of a recording gives the same frames on every
*  run; off, it is SDL_GetTicks again.
*********************************************************/
void lv_drawSetFixedClock(bool on, uint64_t ms);
uint64_t lv_drawClockMs(void);

/*********************************************************
*NAME:          lv_drawSetPicture / lv_drawPicturePlace /
*               lv_drawPicturePut
*PURPOSE:
*  The 2D map drawn for a picture of w x h pixels, at any
*  zoom and not only the viewer's zoom steps, for a host
*  that copies the render target into frames itself
*  (WbvRender, through lvEmbedSetMapCamera): while w and h
*  are not 0 the target is drawn at the zoom rounded up to
*  a whole number, whatever the skin's own scale, with one
*  pixel a point, so the copy only ever makes it smaller
*  and every art pixel comes out the same size. 0 0 puts
*  the viewer's own zoom step back.
*  Place works out where Put puts the picture's top left
*  corner for a zoom and a wished corner, in pixels of the
*  map at a zoom of 1 (16 a square): the corner held inside
*  the map. Put sizes the tile grid and moves the view
*  there, to the nearest pixel of the target, for the next
*  lv_screenUpdate. Both give the corner used, a whole
*  number of map pixels and a part of one; false while no
*  picture size is set (Put: or no log is loaded).
*********************************************************/
void lv_drawSetPicture(int w, int h);
bool lv_drawPicturePlace(float zoom, float leftPx, float topPx, float *usedLeft,
                         float *usedTop);
bool lv_drawPicturePut(float zoom, float leftPx, float topPx, float *usedLeft,
                       float *usedTop);

/*********************************************************
*NAME:          lv_drawMapNumbersOver
*PURPOSE:
*  The pillbox and base numbers, while their options are
*  on, over an image of the render target on the current
*  render target: src is the part of the target the image
*  holds, in pixels of the map at 1x, and dst where it went.
*  For a host that copies the target itself (embedded), as
*  the viewer's own blit draws them.
*********************************************************/
struct SDL_FRect;
void lv_drawMapNumbersOver(const struct SDL_FRect *src, const struct SDL_FRect *dst);

/*********************************************************
*NAME:          lv_drawRegions
*PURPOSE:
*  Draws every region the recording's scripts.json declares
*  that lands on the view, in declaration order, with
*  lv_drawRegion. (mapX, mapY) and tileW/tileH place map
*  square (0, 0) as for lv_drawScnMarkers; (viewX, viewY,
*  viewW, viewH) is the part of the renderer the view shows,
*  and a region wholly outside it is skipped. nameFor gives
*  the name texture for the region at index (its size in
*  *outW, *outH), so each caller keeps its own rendered
*  names and font; NULL draws no names. Does not read
*  Options -> Regions: the caller does.
*********************************************************/
typedef struct SDL_Texture *(*LvRegionNameFn)(struct SDL_Renderer *renderer,
                                              int index, const char *name,
                                              int *outW, int *outH);
void lv_drawRegions(struct SDL_Renderer *renderer, float mapX, float mapY,
                    float tileW, float tileH, float viewX, float viewY,
                    float viewW, float viewH, LvRegionNameFn nameFor);

/*********************************************************
*NAME:          lv_drawBlitGameTexture
*PURPOSE:
*  Blits the game render texture to the screen without
*  re-rendering the game. Used when the game state hasn't
*  changed but we need to display the last frame.
*********************************************************/
void lv_drawBlitGameTexture(void);

/*********************************************************
*NAME:          lv_drawResizeRenderTarget
*PURPOSE:
*  Recreates the render target texture when screen size changes.
*  This is critical for correct mouse coordinate mapping -
*  if the texture size doesn't match the screen size, SDL
*  will scale the texture, causing coordinate drift.
*********************************************************/
void lv_drawResizeRenderTarget(void);

/*********************************************************
*NAME:          lv_drawForgetTerrain
*PURPOSE:
*  Marks the map's kept ground (the terrain texture) as
*  lost, so the next redraw draws every square of it again.
*  Called when the renderer reports that it reset its render
*  targets or its device, which loses a target's contents.
*********************************************************/
void lv_drawForgetTerrain(void);

/*********************************************************
*NAME:          lv_drawSetupWithHandles
*PURPOSE:
*  Sets up drawing using externally-provided window/renderer
*  (embedded mode). Does NOT create SDL window/renderer.
*  Loads textures, render target, and font.
*RETURNS:
*  TRUE on success, FALSE on failure
*********************************************************/
BYTE lv_drawSetupWithHandles(struct SDL_Window *window, struct SDL_Renderer *renderer);

/* Rebuild the tile atlas, and the tank sheets with it, if the active skin or
 * the Tile Detail changed since it was built (the game's Settings window,
 * inside WinBolo). TRUE when it was rebuilt. */
BYTE lv_drawReloadSkinTiles(void);

/* A count that moves on each time the tile atlas is built, so that the 3D
 * view builds its larger copy of the sheet again after a change of skin or
 * Tile Detail. */
unsigned int lv_drawTilesGeneration(void);

/*********************************************************
*NAME:          lv_drawGetTargetWidth / lv_drawGetTargetHeight
*PURPOSE:
*  Returns the current render target dimensions
*********************************************************/
int lv_drawGetTargetWidth(void);
int lv_drawGetTargetHeight(void);

/*********************************************************
*NAME:          lv_drawZoomIn / lv_drawZoomOut
*PURPOSE:
*  Step the user zoom level up/down by one entry in the
*  stepped zoom table (0.5x .. 16x). The map tile under
*  (mouseScreenX, mouseScreenY) — window-pixel coordinates,
*  same space SDL events report — stays anchored under the
*  cursor across the change.
*********************************************************/
void lv_drawZoomIn(int mouseScreenX, int mouseScreenY);
void lv_drawZoomOut(int mouseScreenX, int mouseScreenY);

/* A zoom step a zoom in stops at, for the 3D view's change to the 2D map,
 * which hands the zoom on past it: from that step on lv_drawZoomIn leaves
 * the map as it is and keeps the asking for lv_drawTakeZoomPast, which says
 * once that one was asked for. -1, as the viewer starts, is no stop, and
 * drops any kept. */
void lv_drawSetZoomStop(int stepIndex);
bool lv_drawTakeZoomPast(void);

/* The 2D view as the 3D view's change to it lines the two up. Middle: the
 * point of the map, in squares, at the middle of a wPts x hPts picture with
 * its corner at the 2D view's (the map's part of the window, or the
 * embedded reel's picture), and the points a square is across; FALSE with
 * no log. Put: the 2D view at a zoom step with that point at the middle,
 * not following a tank. Keep and PutBack: its zoom step, place and whether
 * it follows a tank, as four numbers, and the view put back to them. The
 * caller holds the client mutex. */
bool lv_drawView2dMiddle(float wPts, float hPts, float *mapX, float *mapY,
                         float *squarePts);
void lv_drawView2dPut(int stepIndex, float mapX, float mapY, float wPts,
                      float hPts);
void lv_drawView2dKeep(int kept[4]);
void lv_drawView2dPutBack(const int kept[4]);

/*********************************************************
*NAME:          lv_drawGetZoomLevel
*PURPOSE:
*  Returns the current zoom multiplier (1.0 == native).
*********************************************************/
float lv_drawGetZoomLevel(void);

/*********************************************************
*NAME:          lv_drawZoomPercent
*PURPOSE:
*  Returns the zoom of the map as a percentage. 100 is the
*  game's own size: one map square on 16 points of the
*  window, on a display of any density. In the game view it
*  is that view's own zoom.
*********************************************************/
float lv_drawZoomPercent(void);

/*********************************************************
*NAME:          lv_drawGetZoomStepIndex
*PURPOSE:
*  Returns the current zoom step index into the zoom table.
*********************************************************/
int lv_drawGetZoomStepIndex(void);

/*********************************************************
*NAME:          lv_drawGetZoomStepCount
*PURPOSE:
*  Returns the total number of zoom steps available.
*********************************************************/
int lv_drawGetZoomStepCount(void);

/*********************************************************
*NAME:          lv_drawGetZoomStepValue
*PURPOSE:
*  Returns the zoom multiplier for a given step index.
*********************************************************/
float lv_drawGetZoomStepValue(int index);

/*********************************************************
*NAME:          lv_drawSetZoomStep
*PURPOSE:
*  Sets zoom to a specific step index, anchored on the
*  given screen coordinates.
*********************************************************/
void lv_drawSetZoomStep(int stepIndex, int mouseScreenX, int mouseScreenY);

/*********************************************************
*NAME:          lv_drawSetZoomStepIndexRaw
*PURPOSE:
*  Sets the zoom step alone — no viewport resize, no cursor
*  anchoring, no screen-state writes. For saving and
*  restoring the step around an embedded session, where the
*  anchored path would resize the tile grid to the embed's
*  rect and, on restore, write through decoder state that is
*  already gone.
*********************************************************/
void lv_drawSetZoomStepIndexRaw(int index);

#endif
