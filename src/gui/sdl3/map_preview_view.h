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
 * Name:          map_preview_view.h
 * Purpose:       Reusable zoomable / pannable map preview
 *                widget — renders tile-based map content
 *                into an offscreen SDL_Texture that the
 *                caller displays with ImGui::Image (or
 *                anywhere else).
 *
 *                Two intended call sites today:
 *                  (a) the full-screen modal popup
 *                      (src/gui/sdl3/map_preview_popup.cpp)
 *                  (b) the lobby's ##MapPanel inline view
 *                      (src/gui/sdl3/dialogs/imgui_lobby.cpp)
 *********************************************************/

#ifndef MAP_PREVIEW_VIEW_H
#define MAP_PREVIEW_VIEW_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include "global.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MapPreviewView MapPreviewView;

/* Allocate a fresh widget instance. Returns NULL on OOM. */
MapPreviewView *mapPreviewViewCreate(void);

/* Free every resource held by the widget (textures, parsed map, source
 * data). The pointer is invalid after this returns. */
void mapPreviewViewDestroy(MapPreviewView *v);

/* Load source map data. Either of these triggers a deferred
 * preview-build that happens on the next mapPreviewViewRenderOffscreen
 * call (so they're cheap to invoke from outside a render frame). The
 * data is copied internally — the caller's buffer can be freed
 * immediately. */
bool mapPreviewViewLoadCompressed(MapPreviewView *v,
                                  const BYTE *data, int len);
bool mapPreviewViewLoadFile(MapPreviewView *v, const char *path);

/* Same as LoadCompressed but snapshot/restore the camera so the
 * caller can swap in regenerated map bytes without the view
 * snapping back to auto-fit. Use for live-preview rebuilds where
 * the user's current zoom/pan is the point. Returns false (and
 * leaves the camera alone) if the underlying load fails. */
bool mapPreviewViewLoadCompressedKeepCamera(MapPreviewView *v,
                                            const BYTE *data, int len);

/* Set initial camera centre + zoom from minimap-derived bounds (used
 * by the popup-style "click to open" path). The widget will auto-fit
 * once the underlying map data has parsed; this call is a hint for
 * the frames before that completes. */
void mapPreviewViewSetInitialBounds(MapPreviewView *v,
                                    int boundsMinX, int boundsMinY,
                                    int boundsMaxX, int boundsMaxY);

/* Render the visible tiles into the widget's offscreen texture. Safe
 * to call every frame; only rebuilds the offscreen when the viewport
 * size changes or the source data was reloaded.  Call BEFORE
 * ImGui::NewFrame (changes the SDL render target). */
void mapPreviewViewRenderOffscreen(MapPreviewView *v,
                                   SDL_Renderer *renderer,
                                   int viewW, int viewH);

/* Return the texture last filled by RenderOffscreen — feed to
 * ImGui::Image. NULL until the first successful render. */
SDL_Texture *mapPreviewViewGetTexture(MapPreviewView *v);

/* Read back the offscreen texture dimensions (= the resolution the
 * caller should display the Image at; usually the same as the viewW/H
 * passed to RenderOffscreen, but may differ at sub-1x zoom where the
 * widget oversamples). */
void mapPreviewViewGetTextureSize(const MapPreviewView *v,
                                  int *outW, int *outH);

/* Map-square (mapSqX,mapSqY) -> texture-local pixel of that tile's
 * TOP-LEFT (same point viewRenderStarts uses as a start's dest origin;
 * add half a scaled tile to center). Operates in the displayed
 * texture's pixel space (mapPreviewViewGetTextureSize). Returns false
 * if no valid sprite-mode transform is cached (e.g. minimap zoom). */
bool mapPreviewViewWorldToScreen(const MapPreviewView *v,
                                 int mapSqX, int mapSqY,
                                 float *outX, float *outY);

/* Texture-local pixel (sx,sy) -> map-square under it. Inverse of the
 * above. Returns false if no transform is cached or the result falls
 * outside the 0..255 map-square range. */
bool mapPreviewViewScreenToWorld(const MapPreviewView *v,
                                 float sx, float sy,
                                 int *outMapSqX, int *outMapSqY);

/* Reserved-start position accessors over the parsed preview. Return 0 /
 * false when no map has parsed. i is 1-based, matching the rest of the
 * start-index conventions. */
BYTE mapPreviewViewGetStartCount(const MapPreviewView *v);
bool mapPreviewViewGetStart(const MapPreviewView *v, BYTE i,
                            BYTE *outX, BYTE *outY);

/* Drive interactions for the frame: pan via mouse drag, zoom via
 * wheel / pinch, arrow-key pan. Caller indicates whether the view's
 * Image is currently hovered.
 *
 * Call this immediately after submitting the pan InvisibleButton over the
 * displayed Image (and its IsItemHovered): wheel zoom anchors the map point
 * under the cursor, and it reads the current ImGui item rect to know where
 * the Image is on screen. Submitting another item in between degrades wheel
 * zoom to centre-anchored; it does not misbehave. */
typedef struct {
    bool dragPan;      /* allow left-drag to pan (sub-unit exact) */
    bool wheelZoom;    /* allow wheel to zoom (cursor-anchored) */
    bool pinchZoom;    /* allow macOS pinch to zoom */
    bool arrowPan;     /* allow arrow keys to pan */
} MapPreviewInputOpts;

void mapPreviewViewHandleInput(MapPreviewView *v, bool hovered,
                               const MapPreviewInputOpts *opts);

/* A two-finger pinch SDL reported as its own event (SDL_EVENT_PINCH_BEGIN /
 * SDL_EVENT_PINCH_UPDATE), banked by the dialog loops that show a view on a
 * touch screen, in the unit macOSPinchZoomConsume reports (each update's
 * scale less one). mapPreviewViewHandleInput spends it with the trackpad's
 * when opts->pinchZoom is set; mapPreviewViewTouchPinchConsume takes and
 * clears it for a caller that wants to drop a backlog instead. */
void  mapPreviewViewTouchPinchEvent(const SDL_Event *ev);
float mapPreviewViewTouchPinchConsume(void);

/* True iff source map data has fully parsed and the widget can show
 * tiles. Useful for "loading..." placeholders. */
bool mapPreviewViewIsReady(const MapPreviewView *v);

/* Set per-start ownership for marker colouring. owners is 0-based, parallel
 * to start order (start index i+1): 0=unclaimed, 1=self, 2=ally, 3=enemy.
 * Selects the boat sprite at sprite zoom and the dot colour at minimap zoom.
 * MINIMAP_OWNER_OFFSIDE (minimap_render.h) may be set on top of a code: the
 * boat then draws at half its alpha and the dot half-blended into the
 * terrain, keeping the code's colour, for a start the viewer's team side
 * rejects. Pass owners=NULL / count=0 to clear (everything renders as the
 * default). */
void mapPreviewViewSetStartOwners(MapPreviewView *v,
                                  const uint8_t *owners, int count);

/* Put the camera on a map square, for "jump to here" navigation. minZoom
 * (0 to leave zoom alone) raises the zoom to at least that level so the
 * target is actually legible when the view was fitted to the whole map.
 * Suppresses the pending auto-fit, so this survives being called right
 * after a Load*. */
void mapPreviewViewCenterOnMapSquare(MapPreviewView *v,
                                     int mapSqX, int mapSqY, float minZoom);

/* Whether the texture should be point-sampled where it is drawn. True in
 * every mode that builds the offscreen at the display size (so the draw is
 * ~1:1 and bilinear only smears crisp art across a sub-pixel offset);
 * false on the sub-1x fallback that oversamples on purpose for the drawing
 * side to downscale. Note that SDL_SetTextureScaleMode on the returned
 * texture does nothing under the ImGui SDL_Renderer backend — it rewrites
 * the mode per draw — so an ImGui caller has to act on this via the
 * backend's sampler draw callbacks (imguiPush/PopNearestSampling). */
bool mapPreviewViewWantsNearestSampling(const MapPreviewView *v);

/* Current zoom level (1.0f = native tile size). */
float mapPreviewViewGetZoom(const MapPreviewView *v);

/* Bump zoom by one step in the widget's preset table. Returns the new
 * level. Used by an "expand"/"zoom in" icon button. */
float mapPreviewViewZoomIn(MapPreviewView *v);
float mapPreviewViewZoomOut(MapPreviewView *v);

/* ── 2D / 3D ──────────────────────────────────────────────────────
 * In the desktop game a preview can show its map in 3D instead
 * (map_preview_3d.h), as the player chooses with the switch
 * mapPreviewViewDrawControls draws; the choice is one for every
 * preview (map_preview_mode.h). In 3D, RenderOffscreen draws the 3D
 * picture and GetTexture hands it out once its first frames are
 * built (the flat one until then); HandleInput takes the map editor's
 * 3D view's hands (a right drag only turns the camera, a middle or
 * Shift and right drag moves it over the ground, Page Up and Page Down
 * tilt it), moves it on a left drag as the flat preview pans, zooms on
 * the wheel or a pinch and moves it on the arrow keys; GetZoom and
 * ZoomIn/ZoomOut are the 3D camera's, 1.0 being the whole map;
 * WorldToScreen gives the middle of the square rather than its
 * corner, and ScreenToWorld picks the square under the pixel. Every
 * other build has no 3D and these calls change nothing. */

/* Whether previews are to be drawn in 3D: the player's choice, where the 3D
 * view can be drawn. False in builds with no 3D. For a host that keeps a
 * view only for its 3D picture, to know when it needs one. */
bool mapPreviewViewWants3d(void);

/* Whether the last RenderOffscreen drew the 3D picture. */
bool mapPreviewViewIs3d(const MapPreviewView *v);

/* Draws the switch over the shown preview, whose rect on screen is
 * (x, y, w, h): a button in its top-left corner captioned with the
 * view it goes to, disabled with the reason in its tooltip where 3D
 * cannot be drawn, and in 3D a ring on each start where the host
 * asked for rings (mapPreviewViewSetStartRings) and, once the
 * camera has been moved, a Reset button beside the switch that puts
 * it back on the whole map. While 3D is chosen and its first picture
 * is still being made the switch carries a turning spinner after its
 * caption. In 3D the controller's right stick turns and tilts and
 * its triggers zoom, while the preview's window has focus. Call it
 * after the picture and HandleInput. Returns true when the pointer is
 * on one of its buttons or one was pressed, so a click there is not
 * also taken as a click on the map. */
bool mapPreviewViewDrawControls(MapPreviewView *v, float x, float y,
                                float w, float h);
/* The same in the top-right corner when topRight is set, for a host
 * whose top-left corner is taken (the lobby's compass rose). */
bool mapPreviewViewDrawControlsAt(MapPreviewView *v, float x, float y,
                                  float w, float h, bool topRight);

/* The same switch alone, for a host that draws its own 2D or 3D picture
 * over (x, y, w, h) and reads mapPreviewModeIs3d itself: the button in the
 * top-left corner, or the top-right with topRight, captioned with the view
 * it goes to and turning the one choice every preview shares. Disabled, on
 * 2D, with the reason in its tooltip where the 3D view cannot be drawn on
 * the game's device or where the host says it cannot (canDraw false).
 * loading turns the spinner after its caption while 3D is chosen. to3dTip
 * and to2dTip are its tooltips, and cannotTip the one for a host that says
 * it cannot while the device can (NULL: the device's reason). Returns as
 * mapPreviewViewDrawControls. No button in builds with no 3D. */
bool mapPreviewDrawViewSwitch(float x, float y, float w, float h,
                              bool topRight, bool canDraw, bool loading,
                              const char *to3dTip, const char *to2dTip,
                              const char *cannotTip);

/* True once, on the frame a left press on the 3D picture is let go
 * having hardly moved: a click, where a drag moves the camera. */
bool mapPreviewViewTakeClick(MapPreviewView *v);

/* Off for a host that draws its own flat picture and wants only the 3D
 * one from this view: RenderOffscreen then builds nothing flat. On by
 * default. */
void mapPreviewViewSetDrawFlat(MapPreviewView *v, bool drawFlat);

/* How the 3D picture shows the map's starts. Off, the default: a tank on
 * its boat at each start, facing the start's way, in one plain colour, as
 * a player arrives there in a game; for a preview that only shows a map.
 * On: a ring on each start, in the colours of who holds it
 * (mapPreviewViewSetStartOwners), drawn by mapPreviewViewDrawControls, for
 * a host where a start is picked by clicking its ring. The flat picture
 * keeps its boats either way. */
void mapPreviewViewSetStartRings(MapPreviewView *v, bool rings);

/* Whether the 3D picture has the game's beams of light over the bases
 * (mapPreview3dShowBaseBeams). Off unless set: for the enlarged preview. */
void mapPreviewViewSetBaseBeams(MapPreviewView *v, bool on);

/* The starts whose rings the 3D picture shows in focus, each a start's
 * number from 1, or -1 for none: the one under the pointer and the one a
 * list or the controller has in focus. Each ring in focus gets a white
 * outline, as the lobby's flat picture outlines its dot. Kept until set
 * again; none unless set. */
void mapPreviewViewSetStartsInFocus(MapPreviewView *v, int pointer,
                                    int focus);

/* A start's label over the 3D picture's ring: its text, its colour and its
 * shadow's (ImGui's packed colours, the shadow drawn a pixel down and
 * right), and which way the map's edge is from the start, -1, 0 or 1 across
 * and down the map, as the lobby's flat picture puts its label that way. */
typedef struct MapPreviewStartLabel {
  char     text[96];
  uint32_t colour;
  uint32_t shadow;
  int      dirX;
  int      dirY;
} MapPreviewStartLabel;

/* Labels for the rings, labels[i] start i + 1's, at most MAX_STARTS; one
 * with no text is left out. Drawn by mapPreviewViewDrawControls over the
 * rings, in the font the lobby's labels use, beside each ring towards the
 * map's edge and clear of the switch and Reset buttons
 * (mapPreviewStartLabelPlace). Copied; a count of 0 clears them. None
 * unless set. */
void mapPreviewViewSetStartLabels(MapPreviewView *v,
                                  const MapPreviewStartLabel *labels,
                                  int count);

#if defined(WINBOLO_SCENE3D)
/* Reads the .map file at path into the squares a map preview's 3D picture
 * draws (mapPreview3dSetMap), worked out the same way: om the squares,
 * heights (256 x 256 bytes, x * 256 + y; may be NULL) and box the land with
 * a square of sea round it. False when the file cannot be read. */
struct OverviewMap;
bool mapPreviewViewRead3d(const char *path, struct OverviewMap *om,
                          uint8_t *heights, int box[4]);
#endif

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_VIEW_H */
