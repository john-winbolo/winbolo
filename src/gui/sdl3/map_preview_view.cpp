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
 * Name:          map_preview_view.cpp
 * Purpose:       Implementation of the reusable map preview
 *                widget — see map_preview_view.h. Lifted
 *                wholesale from the original
 *                map_preview_popup.cpp (whose file-static
 *                state is now folded into a per-instance
 *                struct so two views can coexist — e.g.
 *                the lobby inline preview and the modal
 *                popup).
 *********************************************************/

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "dialogs/imgui_dialog_utils.h"  /* imguiDrawSpinningShield */

extern "C" {
#include "global.h"
#include "client_mappreview.h"
#include "screencalc.h"
#include "tilenum.h"
#include "../tiles.h"
#include "map_preview_view.h"
#include "macos_pinch.h"
#include "sprite_positions.h"
#include "minimap_render.h"
#include "map_colours.h"
#include "map_markers.h"
#include "types.h"        /* struct mapObj: the preview's own heights */
#ifdef WINBOLO_HEIGHTS
#include "height_shade.h" /* hill shading, contours and cliff edges */
#endif
#include "../lang.h"      /* the 2D/3D switch's captions */
#if defined(WINBOLO_SCENE3D)
#include "overview_types.h"  /* OverviewMap: the squares the 3D picture reads */
#include "map_preview_3d.h"
#include "map_preview_mode.h"
#include "map_preview_starts.h"  /* the tanks on the starts, the spinner's when,
                                    the rings' labels */
#include "scene3d/scene3d_camera.h"  /* scene3dCameraGroundMove: arrow keys in 3D */
#include "sdl3draw.h"        /* sdl3DrawScene3dWhyNot: why there is no 3D */
#endif

/* From tileloader.h */
extern SDL_Surface *tileLoaderBuildSheet(int tileSize);
extern int tileLoaderAtlasScaleFor(int drawZoom);
/* From sdl3draw.h */
extern unsigned int sdl3DrawGetTilesGeneration(void);
}

/* Zoom steps. The four sub-0.5 entries put the widget into "minimap
 * mode" where each tile is painted as a single coloured rect instead
 * of a full sprite — at 0.0625× the whole 256-tile map fits in 256
 * pixels (1 pixel per tile). 0.5×+ uses the existing tile-sprite
 * renderer. */
/* Discrete zoom ladder. Sub-1x steps map to specific tile pixel sizes
 * after ImGui's display-time downscale of the 1x sprite render:
 *   0.75x → ~12 px/tile (sprite mode)
 *   0.50x → ~ 8 px/tile (sprite mode)
 *   0.20x → map-colour mode
 *   0.10x → map-colour mode
 * Above 1x is integer multiples so pixel art stays crisp. */
static const float kZoomSteps[] = {
    0.1f, 0.2f, 0.5f, 0.75f,
    1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f,
    9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f
};
#define ZOOM_STEP_COUNT 20
#define ZOOM_STEP_1X    4     /* index of 1.0f */
/* Below this the preview gives up tile sprites for one map colour a square.

   Lower than the overview's own floor of 1.0, and deliberately. The
   map-colour pass draws no start positions and leaves startsTransformValid
   clear, so mapPreviewViewWorldToScreen and mapPreviewViewScreenToWorld both
   refuse - and those are what the expanded preview hit-tests a right-click
   with. At 1.0 the 0.75x and 0.5x rungs lost the start dots and the
   right-click assign menu with them, which is most of what that popup is
   open for.

   0.25 puts the switch below the 0.5x rung and above 0.2x, so every zoom a
   player can work at keeps its sprites and its starts, and only the two
   rungs that show a whole map at a glance go to colours. The colours
   themselves are unchanged: it is when they take over that moved, not what
   they are. */
#define ZOOM_SPRITE_MIN 0.25f

/* Boat sprite atlas coords for start position overlays. */
static const int kBoatAtlasX[16] = {
    TANK_SELFBOAT_0_X,  TANK_SELFBOAT_1_X,  TANK_SELFBOAT_2_X,  TANK_SELFBOAT_3_X,
    TANK_SELFBOAT_4_X,  TANK_SELFBOAT_5_X,  TANK_SELFBOAT_6_X,  TANK_SELFBOAT_7_X,
    TANK_SELFBOAT_8_X,  TANK_SELFBOAT_9_X,  TANK_SELFBOAT_10_X, TANK_SELFBOAT_11_X,
    TANK_SELFBOAT_12_X, TANK_SELFBOAT_13_X, TANK_SELFBOAT_14_X, TANK_SELFBOAT_15_X
};
static const int kBoatAtlasY[16] = {
    TANK_SELFBOAT_0_Y,  TANK_SELFBOAT_1_Y,  TANK_SELFBOAT_2_Y,  TANK_SELFBOAT_3_Y,
    TANK_SELFBOAT_4_Y,  TANK_SELFBOAT_5_Y,  TANK_SELFBOAT_6_Y,  TANK_SELFBOAT_7_Y,
    TANK_SELFBOAT_8_Y,  TANK_SELFBOAT_9_Y,  TANK_SELFBOAT_10_Y, TANK_SELFBOAT_11_Y,
    TANK_SELFBOAT_12_Y, TANK_SELFBOAT_13_Y, TANK_SELFBOAT_14_Y, TANK_SELFBOAT_15_Y
};
/* Ally (green) and enemy (red) boat variants — selected per start ownership
 * so claimed starts render in the in-game allegiance colours. */
static const int kGoodBoatAtlasX[16] = {
    TANK_GOODBOAT_0_X,  TANK_GOODBOAT_1_X,  TANK_GOODBOAT_2_X,  TANK_GOODBOAT_3_X,
    TANK_GOODBOAT_4_X,  TANK_GOODBOAT_5_X,  TANK_GOODBOAT_6_X,  TANK_GOODBOAT_7_X,
    TANK_GOODBOAT_8_X,  TANK_GOODBOAT_9_X,  TANK_GOODBOAT_10_X, TANK_GOODBOAT_11_X,
    TANK_GOODBOAT_12_X, TANK_GOODBOAT_13_X, TANK_GOODBOAT_14_X, TANK_GOODBOAT_15_X
};
static const int kGoodBoatAtlasY[16] = {
    TANK_GOODBOAT_0_Y,  TANK_GOODBOAT_1_Y,  TANK_GOODBOAT_2_Y,  TANK_GOODBOAT_3_Y,
    TANK_GOODBOAT_4_Y,  TANK_GOODBOAT_5_Y,  TANK_GOODBOAT_6_Y,  TANK_GOODBOAT_7_Y,
    TANK_GOODBOAT_8_Y,  TANK_GOODBOAT_9_Y,  TANK_GOODBOAT_10_Y, TANK_GOODBOAT_11_Y,
    TANK_GOODBOAT_12_Y, TANK_GOODBOAT_13_Y, TANK_GOODBOAT_14_Y, TANK_GOODBOAT_15_Y
};
static const int kEvilBoatAtlasX[16] = {
    TANK_EVILBOAT_0_X,  TANK_EVILBOAT_1_X,  TANK_EVILBOAT_2_X,  TANK_EVILBOAT_3_X,
    TANK_EVILBOAT_4_X,  TANK_EVILBOAT_5_X,  TANK_EVILBOAT_6_X,  TANK_EVILBOAT_7_X,
    TANK_EVILBOAT_8_X,  TANK_EVILBOAT_9_X,  TANK_EVILBOAT_10_X, TANK_EVILBOAT_11_X,
    TANK_EVILBOAT_12_X, TANK_EVILBOAT_13_X, TANK_EVILBOAT_14_X, TANK_EVILBOAT_15_X
};
static const int kEvilBoatAtlasY[16] = {
    TANK_EVILBOAT_0_Y,  TANK_EVILBOAT_1_Y,  TANK_EVILBOAT_2_Y,  TANK_EVILBOAT_3_Y,
    TANK_EVILBOAT_4_Y,  TANK_EVILBOAT_5_Y,  TANK_EVILBOAT_6_Y,  TANK_EVILBOAT_7_Y,
    TANK_EVILBOAT_8_Y,  TANK_EVILBOAT_9_Y,  TANK_EVILBOAT_10_Y, TANK_EVILBOAT_11_Y,
    TANK_EVILBOAT_12_Y, TANK_EVILBOAT_13_Y, TANK_EVILBOAT_14_Y, TANK_EVILBOAT_15_Y
};

struct MapPreviewView {
    /* Source — either compressed buffer or a file path. The latter
     * wins on parse if both are set (callers pick one). */
    BYTE  *compressedData;
    int    compressedLen;
    char  *filePath;

    /* Parsed map data — built lazily inside RenderOffscreen so the
     * caller can Load* outside a render frame cheaply. */
    MapPreview *preview;
    bool        dataLoaded;
    /* When the map now loaded was asked for (the last Load*), for the debug
     * log lines that time its picture from then. */
    Uint64      askedNs;

    /* Tile atlas — shared per-widget; rebuilt at the requested tile
     * size on first render, and again whenever a skin change bumps the
     * atlas generation under us. */
    SDL_Texture *tilesTex;
    unsigned int tilesGeneration;

    /* The sheet the squares are drawn from above 1x, built at
     * tileLoaderAtlasScaleFor of the zoom step (viewEnsureZoomSheet) and
     * kept for the life of the view. zoomTilesTried* is the last build
     * attempted, so one that failed is not retried every frame; that zoom
     * then draws from the map atlas, as every zoom above 1x used to. */
    SDL_Texture *zoomTilesTex;
    int          zoomTilesScale;
    unsigned int zoomTilesGeneration;
    int          zoomTilesTriedScale;
    unsigned int zoomTilesTriedGeneration;

    /* Offscreen render target. Sized at RenderOffscreen time to match
     * the requested viewport (oversampled when zoom < 1 so the
     * destination Image can downscale for crisp output). */
    /* Double-buffered: one is being rendered into while the other is the one
     * the caller was handed to draw. Rendering into the texture ImGui is
     * about to sample means the GPU can be reading it while SDL writes it,
     * which shows up in motion as ghosting between the old and new camera —
     * exactly what the lobby's own preview rebuild avoids by building the new
     * texture before releasing the old ("Build the NEW texture before
     * destroying the OLD one", imgui_lobby.cpp). Same shape, per frame:
     * render into the back buffer, publish it, flip. */
    SDL_Texture *offscreen[2];
    int          offscreenBack;   /* index currently rendered into */
    int          offscreenW;
    int          offscreenH;

    /* Intermediate scratch target used in sub-1x sprite mode for one
     * manual 2:1 bilinear downsample pass — chained with the final
     * ImGui Image-time downsample, this gives ~16-sample averaging
     * per output pixel vs the 4-sample bilinear of a single pass. */
    SDL_Texture *scratch;
    int          scratchW;
    int          scratchH;

    /* Pre-rendered map atlas: every visible terrain + mine overlay
     * tile of the parsed map, laid out at native 16 px/tile into
     * one big texture. Built once when the map data parses (or when
     * a Load* invalidates it), then any visible-region blit is a
     * single SDL_RenderTexture(atlas, srcSubRect, dst) instead of
     * the previous ~hundreds of per-tile blits. NEAREST scale mode
     * so zoom>=1 upscale stays crisp.
     *
     * Size = (256 tiles × 16 px) per side = 4096 × 4096 RGBA8 →
     * 64 MB per view. Acceptable for the lobby + popup since only
     * one or two MapPreviewViews are alive at once. */
    SDL_Texture *mapAtlas;
    int          mapAtlasTiles;        /* edge length in tiles (always 256) */
    int          mapAtlasTilePx;       /* pixels per tile (16 = native) */

    /* Pre-downscaled map atlas, used by the sub-1x sprite path. Same
     * 4096×4096 RGBA8 backing texture as mapAtlas — allocated ONCE
     * when the map parses and reused thereafter. On each zoom change
     * we LINEAR-downscale mapAtlas into the (0,0,scaledEdge,scaledEdge)
     * sub-rect of this texture; subsequent frames blit a visible
     * sub-rect 1:1 to the offscreen. The big win vs the old
     * "oversample → bilinear downscale at view time" path is pan
     * stability: the bilinear pattern is baked in once per zoom, so
     * every output pixel always reads the same source pixel and the
     * map doesn't shimmer / drift as the camera moves. */
    SDL_Texture *mapAtlasScaled;
    int          mapAtlasScaledEdge;   /* pixels per side baked at scaledZoom */
    float        mapAtlasScaledZoom;   /* zoom level currently baked in, or 0 */
    /* Which texture should ImGui display (offscreen for non-sub-1x,
     * scratch for sub-1x sprite mode). */
    SDL_Texture *displayTex;

    /* Viewport size cache so we can detect resizes between calls. */
    int          lastViewW;
    int          lastViewH;

    /* View state. */
    int   zoomIndex;
    float zoomLevel;
    WORLD centerX;
    WORLD centerY;

    /* Auto-fit happens the first frame after data parses. */
    bool autoFitDone;

    /* macOS pinch accumulator. */
    float pinchAccum;

    /* Sub-unit remainder carried between pan steps — see viewPanBy. */
    float panResidX;
    float panResidY;

    /* Pan-drag ownership, latched at the press. panDragChecked marks that
     * this press has already been adjudicated, so the decision is made once
     * rather than re-made every frame. See mapPreviewViewHandleInput. */
    bool panDragActive;
    bool panDragChecked;

    /* Transform state snapshot — captured each time viewRenderStarts runs,
     * so world<->screen inverts the same math the starts were drawn with.
     * Valid only in sprite mode (the minimap path doesn't draw starts). */
    bool   startsTransformValid;
    int    startsScreenW;
    int    startsScreenH;
    float  startsTileScale;
    WORLD  startsCenterX;
    WORLD  startsCenterY;

    /* Per-start ownership for colouring (0-based, start index i+1):
     * 0=unclaimed, 1=self, 2=ally, 3=enemy, with MINIMAP_OWNER_OFFSIDE
     * possibly set on top for a start the viewer's team side rejects. Set
     * per-frame by the lobby via mapPreviewViewSetStartOwners; selects the
     * boat sprite (sprite zoom) and the dot colour (minimap zoom), and the
     * off-side bit dims either. */
    uint8_t startOwners[16];   /* MAX_STARTS */
    int     startOwnerCount;

    /* False for a host that draws its own flat picture and wants only the
     * 3D one from here (the lobby's inline preview): RenderOffscreen then
     * builds nothing flat. */
    bool drawFlat;

    /* In 3D, a ring on each start for a host where a start is picked by
     * clicking it (mapPreviewViewSetStartRings); otherwise a tank on its
     * boat at each, as a player arrives there in a game. */
    bool startRings;
    /* The 3D picture has beams over the bases (mapPreviewViewSetBaseBeams). */
    bool baseBeams;
    /* The rings in focus and the labels beside them
     * (mapPreviewViewSetStartsInFocus, mapPreviewViewSetStartLabels). */
    int  ringPointer;
    int  ringFocus;
    MapPreviewStartLabel ringLabels[16];   /* MAX_STARTS */
    int  ringLabelCount;

#if defined(WINBOLO_SCENE3D)
    /* The 3D picture (map_preview_3d.h), made the first time the preview is
     * drawn in 3D and given up when it goes back to flat. fed3d: the parsed
     * map has been handed to it. keep3dCamera: the next feed is a reload of
     * the same map, which keeps the camera. showing3d: the last
     * RenderOffscreen made a 3D picture, tex3d, which GetTexture hands out
     * in place of the flat one. */
    MapPreview3d *view3d;
    bool          fed3d;
    bool          keep3dCamera;
    bool          showing3d;
    SDL_Texture  *tex3d;
    int           tex3dW;
    int           tex3dH;
    /* For the debug log lines: the land's size in squares as fed, and
     * whether the first 3D picture of the map fed has been logged. */
    int           squaresW3d;
    int           squaresH3d;
    bool          shownLogged3d;
    /* The presses on the picture in 3D: leftMove3d a left drag moving over
     * the ground, turn3d a right drag turning, move3d a middle or Shift and
     * right drag moving over the ground. travel3d is how far the pointer
     * has gone since the left press, which tells a click from a drag. */
    bool          leftMove3d;
    bool          turn3d;
    bool          move3d;
    float         travel3d;
    bool          clicked3d;
    Uint64        padNs;
#endif
};

/* Ownership code (0-based start index) -> boat atlas table + alpha. Self uses
 * the normal (black) self boat; ally the green boat; enemy the red boat;
 * an unclaimed start uses the self boat at 50% alpha so it reads as "not yet
 * taken". An off-side start halves that again, so it keeps its boat but
 * fades. When there's no ownership info (e.g. the map chooser), everything
 * is the opaque self boat. */
static void boatStyleForOwner(const MapPreviewView *v, int startIdx1,
                              const int **outX, const int **outY, Uint8 *outA) {
    *outX = kBoatAtlasX; *outY = kBoatAtlasY;
    *outA = 255;
    int k = startIdx1 - 1;
    if (k < 0 || k >= v->startOwnerCount) return;   /* no info -> opaque self */
    switch (v->startOwners[k] & MINIMAP_OWNER_CODE_MASK) {
        case 1: break;                                                  /* self  black */
        case 2: *outX = kGoodBoatAtlasX; *outY = kGoodBoatAtlasY; break; /* ally  green */
        case 3: *outX = kEvilBoatAtlasX; *outY = kEvilBoatAtlasY; break; /* enemy red */
        default: *outA = 128; break;                  /* unclaimed -> 50% transparent */
    }
    if (v->startOwners[k] & MINIMAP_OWNER_OFFSIDE) {
        *outA = (Uint8)(*outA / 2);                   /* off-side -> half again */
    }
}

/* WORLD units per map square (1 << TANK_SHIFT_MAPSIZE). */
#define VIEW_WORLD_PER_TILE 256.0f

/* Camera centre in atlas pixels (tileSize px per map square), keeping the
 * sub-pixel fraction. This was ((int)centre * tileSize) >> 8, which snapped
 * the camera onto whole atlas pixels — one atlas pixel is `zoom` screen
 * pixels, so at 16x the view could only move in 16-pixel jumps and panning
 * read as stepped. The map-colour path (viewRenderMapColoursToOffscreen) already
 * did this in float; this brings the sprite path in line. */
static inline float viewCamPixelsF(WORLD centre, int tileSize) {
    return (float)centre * (float)tileSize / VIEW_WORLD_PER_TILE;
}

/* Move the camera by a fractional number of WORLD units, carrying the
 * remainder into the next call. Mouse deltas convert to fractional units and
 * the old code truncated each frame's step, so a slow drag lost every
 * sub-unit move and a fast one fell progressively behind the cursor. The
 * remainder is dropped at the clamps so it can't build up an invisible debt
 * the user has to drag back out. */
static void viewPanBy(MapPreviewView *v, float dxWorld, float dyWorld) {
    float wantX = (float)v->centerX + dxWorld + v->panResidX;
    float wantY = (float)v->centerY + dyWorld + v->panResidY;
    float newX  = floorf(wantX);
    float newY  = floorf(wantY);
    v->panResidX = wantX - newX;
    v->panResidY = wantY - newY;
    if (newX < 0.0f)     { newX = 0.0f;     v->panResidX = 0.0f; }
    if (newX > 65280.0f) { newX = 65280.0f; v->panResidX = 0.0f; }
    if (newY < 0.0f)     { newY = 0.0f;     v->panResidY = 0.0f; }
    if (newY > 65280.0f) { newY = 65280.0f; v->panResidY = 0.0f; }
    v->centerX = (WORLD)newX;
    v->centerY = (WORLD)newY;
}

/* WORLD units spanned by one displayed pixel at the given zoom — one map
 * square is TILE_SIZE_X * zoom pixels on screen and 256 WORLD units. */
static inline float viewPixelsToWorld(float zoom) {
    if (zoom <= 0.0f) zoom = 1.0f;
    return VIEW_WORLD_PER_TILE / ((float)TILE_SIZE_X * zoom);
}

/* Keep the map point under the cursor pinned across a zoom step, so zooming
 * reads as moving toward what you are looking at rather than re-centring.
 *
 * The item rect is the pan InvisibleButton that every caller submits
 * immediately before mapPreviewViewHandleInput (see the header note), so it
 * is this frame's displayed map rect. If a caller ever breaks that ordering
 * the offsets go to zero and zoom falls back to centre-anchored. */
static void viewZoomAnchorAtCursor(MapPreviewView *v, float oldZoom) {
    ImVec2 rectMin  = ImGui::GetItemRectMin();
    ImVec2 rectSize = ImGui::GetItemRectSize();
    if (rectSize.x < 1.0f || rectSize.y < 1.0f) return;
    ImVec2 mp = ImGui::GetMousePos();
    float offX = mp.x - (rectMin.x + rectSize.x * 0.5f);
    float offY = mp.y - (rectMin.y + rectSize.y * 0.5f);
    /* The cursor sits at centre + off * pixelsToWorld(zoom); solving for the
     * centre that keeps that product constant gives the delta below. */
    float delta = viewPixelsToWorld(oldZoom) - viewPixelsToWorld(v->zoomLevel);
    viewPanBy(v, offX * delta, offY * delta);
}

/* ── Adjacency-aware tile calculation (lifted verbatim) ──────────── */

static BYTE viewNeighbour(MapPreview *mp, BYTE nx, BYTE ny) {
    if (clientMapPreviewIsBase(mp, nx, ny)) return ROAD;
    BYTE t = clientMapPreviewGetTerrain(mp, nx, ny);
    if (t >= MINE_START && t <= MINE_END) return (BYTE)(t - MINE_SUBTRACT);
    return t;
}

/* The tile a pillbox of this armour shows: an unowned one, as a map has
 * them. */
static BYTE viewPillTile(BYTE armour) {
    static const BYTE pillTileForArmour[16] = {
        PILL_EVIL_0,  PILL_EVIL_1,  PILL_EVIL_2,  PILL_EVIL_3,
        PILL_EVIL_4,  PILL_EVIL_5,  PILL_EVIL_6,  PILL_EVIL_7,
        PILL_EVIL_8,  PILL_EVIL_9,  PILL_EVIL_10, PILL_EVIL_11,
        PILL_EVIL_12, PILL_EVIL_13, PILL_EVIL_14, PILL_EVIL_15
    };
    if (armour <= 15) return pillTileForArmour[armour];
    return PILL_EVIL_15;
}

/* The tile the ground of a square shows, worked out from its neighbours,
 * with any pillbox, base or start on it left out. */
static BYTE viewCalcGround(MapPreview *mp, BYTE xValue, BYTE yValue) {
    BYTE currentPos = clientMapPreviewGetTerrain(mp, xValue, yValue);
    if (currentPos >= MINE_START && currentPos <= MINE_END)
        currentPos = (BYTE)(currentPos - MINE_SUBTRACT);

    BYTE aboveLeft  = viewNeighbour(mp, (BYTE)(xValue-1), (BYTE)(yValue-1));
    BYTE above      = viewNeighbour(mp, xValue,            (BYTE)(yValue-1));
    BYTE aboveRight = viewNeighbour(mp, (BYTE)(xValue+1), (BYTE)(yValue-1));
    BYTE leftPos    = viewNeighbour(mp, (BYTE)(xValue-1), yValue);
    BYTE rightPos   = viewNeighbour(mp, (BYTE)(xValue+1), yValue);
    BYTE belowLeft  = viewNeighbour(mp, (BYTE)(xValue-1), (BYTE)(yValue+1));
    BYTE below      = viewNeighbour(mp, xValue,            (BYTE)(yValue+1));
    BYTE belowRight = viewNeighbour(mp, (BYTE)(xValue+1), (BYTE)(yValue+1));

    switch (currentPos) {
    case ROAD:     return screenCalcRoad(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    case BUILDING: return screenCalcBuilding(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    case FOREST:   return screenCalcForest(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    case RIVER:    return screenCalcRiver(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    case DEEP_SEA: return screenCalcDeepSea(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    case BOAT:     return screenCalcBoat(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    case CRATER:   return screenCalcCrater(aboveLeft, above, aboveRight, leftPos, rightPos, belowLeft, below, belowRight);
    default:       return currentPos;
    }
}

static BYTE viewCalcTile(MapPreviewView *v, BYTE xValue, BYTE yValue) {
    if (clientMapPreviewIsPill(v->preview, xValue, yValue)) {
        return viewPillTile(clientMapPreviewGetPillArmourAt(v->preview, xValue, yValue));
    }
    if (clientMapPreviewIsBase(v->preview, xValue, yValue)) return BASE_NEUTRAL;
    if (clientMapPreviewIsStart(v->preview, xValue, yValue)) return DEEP_SEA_SOLID;
    return viewCalcGround(v->preview, xValue, yValue);
}

/* ── Rendering ───────────────────────────────────────────────────── */

/* The boats are drawn from `sheet`, built at `sheetScale` times 1x: the 1x
 * sheet, or above 1x the one the squares under them came from. */
static void viewRenderStarts(MapPreviewView *v, SDL_Renderer *renderer,
                             int screenW, int screenH, float tileScale,
                             SDL_Texture *sheet, int sheetScale) {
    int tileSize = TILE_SIZE_X;
    float scaledTileF = (float)tileSize * tileScale;
    if (scaledTileF < 1.0f) scaledTileF = 1.0f;

    float centerPXf = viewCamPixelsF(v->centerX, tileSize);
    float centerPYf = viewCamPixelsF(v->centerY, tileSize);
    float halfX = (float)screenW / (2.0f * tileScale);
    float halfY = (float)screenH / (2.0f * tileScale);
    float camPXf = centerPXf - halfX;
    float camPYf = centerPYf - halfY;

    /* Snapshot the exact transform inputs so world<->screen helpers
     * invert this frame's math even if pan/zoom changes before they run. */
    v->startsScreenW = screenW;
    v->startsScreenH = screenH;
    v->startsTileScale = tileScale;
    v->startsCenterX = v->centerX;
    v->startsCenterY = v->centerY;
    v->startsTransformValid = true;

    BYTE numStarts = clientMapPreviewGetStartCount(v->preview);
    for (BYTE i = 1; i <= numStarts; i++) {
        BYTE sx, sy, sdir;
        if (!clientMapPreviewGetStart(v->preview, i, &sx, &sy, &sdir)) continue;
        float dx = ((float)((int)sx * tileSize) - camPXf) * tileScale;
        float dy = ((float)((int)sy * tileSize) - camPYf) * tileScale;
        if (dx + scaledTileF < 0 || dx > screenW ||
            dy + scaledTileF < 0 || dy > screenH) continue;
        int dir = sdir;
        const int *batX, *batY;
        Uint8 ba;
        boatStyleForOwner(v, i, &batX, &batY, &ba);   /* self black / ally green
                                                       * / enemy red / free 50% */
        SDL_FRect src = {
            (float)(batX[dir] * sheetScale), (float)(batY[dir] * sheetScale),
            (float)(tileSize * sheetScale), (float)(tileSize * sheetScale)
        };
        SDL_FRect dest = { dx, dy, scaledTileF, scaledTileF };
        SDL_SetTextureAlphaMod(sheet, ba);
        SDL_RenderTexture(renderer, sheet, &src, &dest);
    }

    SDL_SetTextureAlphaMod(sheet, 255);
}

extern "C" bool mapPreviewViewWorldToScreen(const MapPreviewView *v,
                                            int mapSqX, int mapSqY,
                                            float *outX, float *outY) {
#if defined(WINBOLO_SCENE3D)
    if (v && v->showing3d) {
        /* The middle of the square in 3D, where a marker over it sits. */
        return mapPreview3dProject(v->view3d, (float)mapSqX + 0.5f,
                                   (float)mapSqY + 0.5f, 0.0f, outX, outY);
    }
#endif
    if (!v || !v->startsTransformValid) return false;
    int tileSize = TILE_SIZE_X;
    float centerPXf = viewCamPixelsF(v->startsCenterX, tileSize);
    float centerPYf = viewCamPixelsF(v->startsCenterY, tileSize);
    float halfX = (float)v->startsScreenW / (2.0f * v->startsTileScale);
    float halfY = (float)v->startsScreenH / (2.0f * v->startsTileScale);
    float camPXf = centerPXf - halfX;
    float camPYf = centerPYf - halfY;
    if (outX) *outX = ((float)(mapSqX * tileSize) - camPXf) * v->startsTileScale;
    if (outY) *outY = ((float)(mapSqY * tileSize) - camPYf) * v->startsTileScale;
    return true;
}

extern "C" bool mapPreviewViewScreenToWorld(const MapPreviewView *v,
                                            float sx, float sy,
                                            int *outMapSqX, int *outMapSqY) {
#if defined(WINBOLO_SCENE3D)
    if (v && v->showing3d) {
        return mapPreview3dPick(v->view3d, sx, sy, outMapSqX, outMapSqY);
    }
#endif
    if (!v || !v->startsTransformValid) return false;
    int tileSize = TILE_SIZE_X;
    float centerPXf = viewCamPixelsF(v->startsCenterX, tileSize);
    float centerPYf = viewCamPixelsF(v->startsCenterY, tileSize);
    float halfX = (float)v->startsScreenW / (2.0f * v->startsTileScale);
    float halfY = (float)v->startsScreenH / (2.0f * v->startsTileScale);
    float camPXf = centerPXf - halfX;
    float camPYf = centerPYf - halfY;
    float tileXf = (sx / v->startsTileScale + camPXf) / (float)tileSize;
    float tileYf = (sy / v->startsTileScale + camPYf) / (float)tileSize;
    int mx = (int)floorf(tileXf);
    int my = (int)floorf(tileYf);
    if (mx < 0 || mx > 255 || my < 0 || my > 255) return false;
    if (outMapSqX) *outMapSqX = mx;
    if (outMapSqY) *outMapSqY = my;
    return true;
}

/* Map-colour rendering — one coloured rect per map tile, sized to whatever
 * fits the current sub-0.5 zoom. Replaces tile-sprite drawing for the
 * far-zoomed-out view. Includes pill/base/start dots and the border-zone
 * darkening that minimapRenderPixels does.
 *
 * The colours are map_colours.h's, the same ones the overview and the full
 * screen map use below 1x, so a map looks the same in the chooser as it does
 * once it is being played. That is not the player's choice to make: the
 * Display setting decides whether a live view gives up its sprites, and a
 * whole map in a thumbnail has no sprites to give up. The lobby's 256 px
 * thumbnails draw in them too, through minimapRenderPixels.
 *
 * minimapTerrainColor is now the map editor's alone, asked for by name with
 * MINIMAP_EDIT_PALETTE. That panel is a diagram of the map being built, where
 * every terrain wants its own colour, rather than a small picture of one being
 * played, and its louder greens and greys are what tells terrains apart while
 * you draw them. */
static void viewRenderMapColoursToOffscreen(MapPreviewView *v,
                                         SDL_Renderer *renderer,
                                         int screenW, int screenH) {
    /* Map-colour mode doesn't draw starts, so any cached sprite-mode
     * transform is stale here — invalidate it. */
    v->startsTransformValid = false;
    /* tilePx ≥ 1; at 0.0625× it's 1 (16 game px × 0.0625 = 1). */
    float tilePxF = (float)TILE_SIZE_X * v->zoomLevel;
    int tilePx = (int)tilePxF;
    if (tilePx < 1) tilePx = 1;

    int tileSizeWU = 256; /* WORLD units per tile (= 1 << TANK_SHIFT_MAPSIZE) */
    /* Camera centre in pixels at current zoom. */
    float centerPxF = ((float)v->centerX / (float)tileSizeWU) * tilePxF;
    float centerPyF = ((float)v->centerY / (float)tileSizeWU) * tilePxF;
    float camPxF = centerPxF - (float)screenW * 0.5f;
    float camPyF = centerPyF - (float)screenH * 0.5f;

    /* First / last visible tile (inclusive). Pad by one so partial
     * tiles at the edges still draw. */
    int firstMX = (int)floorf(camPxF / tilePxF) - 1;
    int firstMY = (int)floorf(camPyF / tilePxF) - 1;
    int lastMX  = (int)floorf((camPxF + (float)screenW) / tilePxF) + 1;
    int lastMY  = (int)floorf((camPyF + (float)screenH) / tilePxF) + 1;
    if (firstMX < 0) firstMX = 0;
    if (firstMY < 0) firstMY = 0;
    if (lastMX > 255) lastMX = 255;
    if (lastMY > 255) lastMY = 255;

#ifdef WINBOLO_HEIGHTS
    const struct mapObj *mapObj = clientMapPreviewMap(v->preview);
#endif

    for (int my = firstMY; my <= lastMY; my++) {
        for (int mx = firstMX; mx <= lastMX; mx++) {
            BYTE raw = clientMapPreviewGetTerrain(v->preview,
                                                   (BYTE)mx, (BYTE)my);
            BYTE terrain = raw;
            bool isMined = false;
            if (raw >= MINE_START && raw <= MINE_END) {
                isMined = true;
                terrain = (BYTE)(raw - MINE_SUBTRACT);
            }
            /* Every terrain a map file can hold has an entry, so the
               fallback is never reached; it keeps a hand-edited map with a
               byte no terrain uses from drawing an uninitialised colour. */
            SDL_Color tc = { 0, 0, 0, 255 };
            mapColourTerrain(terrain, &tc);
            uint8_t cr = tc.r, cg = tc.g, cb = tc.b;
            if (isMined) {
                cr = (uint8_t)((float)cr * 0.8f);
                cg = (uint8_t)((float)cg * 0.8f);
                cb = (uint8_t)((float)cb * 0.8f);
            }
            /* Darken the mine-border ring the game auto-mines so the
             * border reads even at minimap zoom. */
            if (mx <= MAP_MINE_EDGE_LEFT || mx >= MAP_MINE_EDGE_RIGHT ||
                my <= MAP_MINE_EDGE_TOP  || my >= MAP_MINE_EDGE_BOTTOM) {
                cr = (uint8_t)((float)cr * 0.5f);
                cg = (uint8_t)((float)cg * 0.5f);
                cb = (uint8_t)((float)cb * 0.5f);
            }

#ifdef WINBOLO_HEIGHTS
            /* The hills, a square at a time as the thumbnails shade them. */
            heightShadePixel(&mapObj->height[0][0], 0, mx, my, &cr, &cg, &cb);
#endif

            float dx = (float)mx * tilePxF - camPxF;
            float dy = (float)my * tilePxF - camPyF;
            SDL_FRect dest = { dx, dy, tilePxF + 0.5f, tilePxF + 0.5f };
            SDL_SetRenderDrawColor(renderer, cr, cg, cb, 255);
            SDL_RenderFillRect(renderer, &dest);
        }
    }

    /* Object marks. Size scales with tilePx so they stay legible. */
    int dotSize = tilePx;
    if (dotSize < 2) dotSize = 2;
    if (dotSize > 4 && tilePx <= 4) dotSize = 4;

    /* Pillboxes and bases take the shapes and colours the game gives them
     * (map_markers.h), so a map reads the same here as in play: a disc for a
     * pillbox, a square for a base. A map file records no owner for either,
     * and the palette's rule for an unowned one is markerEvil for a pillbox —
     * to anyone who can see it that is what it is — and markerNeutral for a
     * base.
     *
     * Sized off the old dot rather than off the square: at these zooms a
     * square is between one and three pixels, so a marker scaled to it would
     * vanish. That also means the shapes carry less than they do in play —
     * at 0.1x everything is a few pixels and the colour does the work. The
     * marks are centred on their square now; the dots sat in the top-left
     * corner of it.
     *
     * The outline layer is translucent, so the blend mode is set once round
     * the lot and put back. */
    float markRadius = SDL_max(1.5f, (float)dotSize * 0.5f);
    SDL_BlendMode oldMarkBlend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(renderer, &oldMarkBlend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    BYTE numPills = clientMapPreviewGetPillCount(v->preview);
    for (BYTE i = 1; i <= numPills; i++) {
        BYTE px, py;
        if (!clientMapPreviewGetPill(v->preview, i, &px, &py, NULL, NULL)) continue;
        float dx = (float)px * tilePxF - camPxF + tilePxF * 0.5f;
        float dy = (float)py * tilePxF - camPyF + tilePxF * 0.5f;
        mapMarkerPill(renderer, dx, dy, markRadius, mapColourMarkerEvil());
    }
    BYTE numBases = clientMapPreviewGetBaseCount(v->preview);
    for (BYTE i = 1; i <= numBases; i++) {
        BYTE bx, by;
        if (!clientMapPreviewGetBase(v->preview, i, &bx, &by, NULL)) continue;
        float dx = (float)bx * tilePxF - camPxF + tilePxF * 0.5f;
        float dy = (float)by * tilePxF - camPyF + tilePxF * 0.5f;
        mapMarkerBase(renderer, dx, dy, markRadius, mapColourMarkerNeutral());
    }
    SDL_SetRenderDrawBlendMode(renderer, oldMarkBlend);

    /* Starts keep their rectangle and their own colours. They are not one of
     * the three things the marker palette describes - they are lobby state,
     * saying who has claimed which starting position, and self/ally/enemy/free
     * is a distinction the palette has no way to make. */
    BYTE numStarts = clientMapPreviewGetStartCount(v->preview);
    for (BYTE i = 1; i <= numStarts; i++) {
        BYTE sx, sy;
        if (!clientMapPreviewGetStart(v->preview, i, &sx, &sy, NULL)) continue;
        float dx = (float)sx * tilePxF - camPxF;
        float dy = (float)sy * tilePxF - camPyF;
        SDL_FRect dot = { dx, dy, (float)dotSize, (float)dotSize };
        /* Colour the dot by ownership (matches the minimap preview): self
         * black, ally green, enemy red, unclaimed yellow. An off-side start
         * blends the dot half into the terrain under it, as the lobby
         * minimap does, so it dims without losing its colour. */
        Uint8 r = 255, g = 255, b = 0;
        bool  dim = false;
        int k = (int)i - 1;
        if (k >= 0 && k < v->startOwnerCount) {
            switch (v->startOwners[k] & MINIMAP_OWNER_CODE_MASK) {
                case 1: r = 0;   g = 110; b = 0;   break; /* self  dark green */
                case 2: r = 0;   g = 210; b = 0;   break; /* ally  green */
                case 3: r = 230; g = 50;  b = 50;  break; /* enemy red */
                default: break;                            /* free  yellow */
            }
            dim = (v->startOwners[k] & MINIMAP_OWNER_OFFSIDE) != 0;
        }
        if (dim) {
            SDL_Color tc = { 0, 0, 0, 255 };
            mapColourTerrain(clientMapPreviewGetTerrain(v->preview, sx, sy),
                             &tc);
            r = (Uint8)((r + tc.r) / 2);
            g = (Uint8)((g + tc.g) / 2);
            b = (Uint8)((b + tc.b) / 2);
        }
        SDL_SetRenderDrawColor(renderer, r, g, b, 255);
        SDL_RenderFillRect(renderer, &dot);
    }
}

/* Draws map squares x0..x1, y0..y1 (inclusive) from `sheet`, a tile sheet
 * built at `sheetScale` times 1x: the terrain, then the translucent mine
 * sprite over mined squares and the auto-mined border zone. Square
 * (mx, my) lands at (originX + mx * squarePx, originY + my * squarePx),
 * squarePx on a side. The map atlas bake draws every square at 16 px from
 * the 1x sheet; above 1x the view draws the squares in sight from a sheet
 * built for their size. */
static void viewDrawSquares(MapPreviewView *v, SDL_Renderer *renderer,
                            SDL_Texture *sheet, int sheetScale,
                            int x0, int y0, int x1, int y1,
                            float originX, float originY, float squarePx) {
    const float cellPx = (float)(TILE_SIZE_X * sheetScale);

    /* Terrain pass. */
    for (int mapY = y0; mapY <= y1; mapY++) {
        for (int mapX = x0; mapX <= x1; mapX++) {
            BYTE tileNum = viewCalcTile(v, (BYTE)mapX, (BYTE)mapY);
            SDL_FRect src = {
                (float)(mapViewPosX[tileNum] * sheetScale),
                (float)(mapViewPosY[tileNum] * sheetScale),
                cellPx, cellPx
            };
            SDL_FRect dst = {
                originX + (float)mapX * squarePx,
                originY + (float)mapY * squarePx,
                squarePx, squarePx
            };
            SDL_RenderTexture(renderer, sheet, &src, &dst);
        }
    }

    /* Mine-overlay pass: translucent mine sprite on top of mined
     * tiles AND the auto-mined border zone, matching the per-square
     * fallback in viewRenderTilesToOffscreen. */
    SDL_SetTextureAlphaMod(sheet, 180);
    for (int mapY = y0; mapY <= y1; mapY++) {
        for (int mapX = x0; mapX <= x1; mapX++) {
            bool mined = false;
            BYTE raw = clientMapPreviewGetTerrain(v->preview,
                                                   (BYTE)mapX, (BYTE)mapY);
            if (raw >= MINE_START && raw <= MINE_END) {
                mined = true;
            } else if (mapX <= MAP_MINE_EDGE_LEFT ||
                       mapX >= MAP_MINE_EDGE_RIGHT ||
                       mapY <= MAP_MINE_EDGE_TOP  ||
                       mapY >= MAP_MINE_EDGE_BOTTOM) {
                mined = true;
            }
            if (!mined) continue;
            SDL_FRect src = {
                (float)(MINE_X * sheetScale), (float)(MINE_Y * sheetScale),
                cellPx, cellPx
            };
            SDL_FRect dst = {
                originX + (float)mapX * squarePx,
                originY + (float)mapY * squarePx,
                squarePx, squarePx
            };
            SDL_RenderTexture(renderer, sheet, &src, &dst);
        }
    }
    SDL_SetTextureAlphaMod(sheet, 255);
}

/* `squareSheet`, when not NULL, is a tile sheet built at squareSheetScale
 * times 1x for this zoom (above 1x only, see mapPreviewViewRenderOffscreen):
 * the squares in sight and the boats are drawn from it rather than from the
 * map atlas magnified. */
static void viewRenderTilesToOffscreen(MapPreviewView *v,
                                       SDL_Renderer *renderer,
                                       int screenW, int screenH,
                                       float tileScale,
                                       SDL_Texture *squareSheet,
                                       int squareSheetScale) {
    /* `tileScale` is "offscreen pixels per game pixel" — i.e. how big
     * each game tile appears in this offscreen. Derived by the caller
     * from the *actual* post-clamp offscreen size so the apparent
     * zoom on display matches v->zoomLevel even when ofsW is capped
     * at 4096. Float-valued because clamps produce non-integer values
     * (e.g. ofsW=4096 at zoom 0.9 / viewW=1500 → tileScale ≈ 2.46). */
    int tileSize = TILE_SIZE_X;
    float scaledTileF = (float)tileSize * tileScale;
    if (scaledTileF < 1.0f) scaledTileF = 1.0f;

    float centerPXf = viewCamPixelsF(v->centerX, tileSize);
    float centerPYf = viewCamPixelsF(v->centerY, tileSize);
    /* Camera half-span in tile-pixel units (16 per tile, scale
     * independent). The offscreen carries scaledTileF pixels per
     * tile so half-span = screenW / (2 * scaledTileF) tiles, and
     * each tile = tileSize tile-pixels. */
    float halfX = (float)screenW / (2.0f * tileScale);
    float halfY = (float)screenH / (2.0f * tileScale);
    float camPXf = centerPXf - halfX;
    float camPYf = centerPYf - halfY;

    int camMX = (int)floorf(camPXf / (float)tileSize);
    int camMY = (int)floorf(camPYf / (float)tileSize);
    float edgeX = (camPXf - (float)(camMX * tileSize)) * tileScale;
    float edgeY = (camPYf - (float)(camMY * tileSize)) * tileScale;

    /* Scaled-atlas fast path: when zoom is sub-1x AND we have a
     * pre-downscaled cache, the offscreen is viewW×viewH (not
     * oversampled) and we just blit a sub-rect of the cache 1:1.
     * The cache itself was LINEAR-downscaled once at this zoom by
     * the caller (RenderOffscreen), so panning never re-runs the
     * filter — every output pixel always samples the same cached
     * source pixel. NEAREST scale mode on the cache so the 1:1
     * blit is a literal copy. */
    if (v->mapAtlasScaled && v->mapAtlasScaledEdge > 0 &&
        v->zoomLevel < 1.0f &&
        v->zoomLevel >= ZOOM_SPRITE_MIN) {
        int scaledEdge = v->mapAtlasScaledEdge;
        /* Camera top-left in scaled-atlas pixel coords. camPXf was
         * computed above in native (16 px / tile) atlas pixels, so
         * scale by v->zoomLevel. */
        float camScaledX = camPXf * v->zoomLevel;
        float camScaledY = camPYf * v->zoomLevel;

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);

        float clipL = (camScaledX < 0.0f) ? -camScaledX : 0.0f;
        float clipT = (camScaledY < 0.0f) ? -camScaledY : 0.0f;
        float clipR = (camScaledX + (float)screenW > (float)scaledEdge)
                      ? (camScaledX + (float)screenW - (float)scaledEdge) : 0.0f;
        float clipB = (camScaledY + (float)screenH > (float)scaledEdge)
                      ? (camScaledY + (float)screenH - (float)scaledEdge) : 0.0f;
        SDL_FRect src = {
            camScaledX + clipL, camScaledY + clipT,
            (float)screenW - clipL - clipR,
            (float)screenH - clipT - clipB
        };
        SDL_FRect dst = {
            clipL, clipT,
            (float)screenW - clipL - clipR,
            (float)screenH - clipT - clipB
        };
        if (src.w > 0.0f && src.h > 0.0f) {
            SDL_RenderTexture(renderer, v->mapAtlasScaled, &src, &dst);
        }

        viewRenderStarts(v, renderer, screenW, screenH, tileScale,
                         v->tilesTex, 1);
        return;
    }

    /* Above 1x: the squares in sight one at a time from a sheet built for
     * the size they are drawn at, so the art is the sheet's own pixels
     * rather than 16 px squares magnified. Every square is a whole number
     * of pixels and starts on a whole pixel: the origin is rounded the way
     * the atlas blit below lands its pixels (a pixel shows the texel under
     * its centre), so each 1x texel covers the same screen pixels it did
     * and the boats, drawn at the same fractional spots as before, still
     * sit on their squares. Off the map stays black. */
    if (squareSheet != NULL) {
        float squarePx = scaledTileF;
        float originX = ceilf(-camPXf * tileScale - 0.5f);
        float originY = ceilf(-camPYf * tileScale - 0.5f);

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);

        int x0 = (int)floorf(-originX / squarePx);
        int y0 = (int)floorf(-originY / squarePx);
        int x1 = (int)floorf(((float)screenW - 1.0f - originX) / squarePx);
        int y1 = (int)floorf(((float)screenH - 1.0f - originY) / squarePx);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > 255) x1 = 255;
        if (y1 > 255) y1 = 255;
        if (x0 <= x1 && y0 <= y1) {
            viewDrawSquares(v, renderer, squareSheet, squareSheetScale,
                            x0, y0, x1, y1, originX, originY, squarePx);
        }

        viewRenderStarts(v, renderer, screenW, screenH, tileScale,
                         squareSheet, squareSheetScale);
        return;
    }

    /* Atlas fast path: pre-rendered map at 16 px/tile means the
     * visible region is one src sub-rect and the whole panel is one
     * SDL_RenderTexture call (vs the ~thousands per frame the old
     * loop did). Atlas is NEAREST so upscaling at zoom >= 1 stays
     * crisp; at sub-1x with tileScale ≈ 1 the src and dst are the
     * same size for the visible window so no scaling either. */
    if (v->mapAtlas) {
        int atlasPx = v->mapAtlasTiles * v->mapAtlasTilePx;
        /* Visible source rect in atlas pixels. camPXf/camPYf are
         * already in 16-px tile-space (atlas's native), so we can
         * use them directly. Width / height = view in tile-pixels
         * (screen / tileScale). Clamp to atlas bounds; if the
         * camera shows off-map area we'll handle it via the clear
         * colour below. */
        float srcX = camPXf;
        float srcY = camPYf;
        float srcW = (float)screenW / tileScale;
        float srcH = (float)screenH / tileScale;

        /* Black off the map, the way the overview leaves a square it has
           never seen. This used to be a dark navy picked to pass for deep
           sea, which worked while minimapTerrainColor drew the sea navy too;
           map_colours.h draws it teal, so the navy matched nothing and only
           read as a second, wrong sea. */
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);

        /* Compute the in-atlas intersection and the matching dst
         * sub-rect so panning past the edge doesn't sample garbage. */
        float clipL = (srcX < 0.0f) ? -srcX : 0.0f;
        float clipT = (srcY < 0.0f) ? -srcY : 0.0f;
        float clipR = (srcX + srcW > (float)atlasPx)
                      ? (srcX + srcW - (float)atlasPx) : 0.0f;
        float clipB = (srcY + srcH > (float)atlasPx)
                      ? (srcY + srcH - (float)atlasPx) : 0.0f;
        SDL_FRect src = {
            srcX + clipL, srcY + clipT,
            srcW - clipL - clipR,
            srcH - clipT - clipB
        };
        SDL_FRect dst = {
            clipL * tileScale,
            clipT * tileScale,
            (srcW - clipL - clipR) * tileScale,
            (srcH - clipT - clipB) * tileScale
        };
        if (src.w > 0.0f && src.h > 0.0f) {
            SDL_RenderTexture(renderer, v->mapAtlas, &src, &dst);
        }

        viewRenderStarts(v, renderer, screenW, screenH, tileScale,
                         v->tilesTex, 1);
        return;
    }

    /* Fallback path (atlas not built yet — e.g. first frame after
     * data parse): per-tile rasterisation. Same code as before. */
    int tilesW = (int)((float)screenW / scaledTileF) + 3;
    int tilesH = (int)((float)screenH / scaledTileF) + 3;
    if (tilesW > 256) tilesW = 256;
    if (tilesH > 256) tilesH = 256;

    for (int x = 0; x < tilesW; x++) {
        for (int y = 0; y < tilesH; y++) {
            int mapX = camMX + x;
            int mapY = camMY + y;
            BYTE tileNum;
            if (mapX < 0 || mapX > 255 || mapY < 0 || mapY > 255) {
                tileNum = DEEP_SEA_SOLID;
            } else {
                tileNum = viewCalcTile(v, (BYTE)mapX, (BYTE)mapY);
            }
            SDL_FRect src = {
                (float)(mapViewPosX[tileNum]),
                (float)(mapViewPosY[tileNum]),
                (float)tileSize, (float)tileSize
            };
            SDL_FRect dest = {
                (float)x * scaledTileF - edgeX,
                (float)y * scaledTileF - edgeY,
                scaledTileF, scaledTileF
            };
            SDL_RenderTexture(renderer, v->tilesTex, &src, &dest);
        }
    }

    SDL_SetTextureAlphaMod(v->tilesTex, 180);
    for (int x = 0; x < tilesW; x++) {
        for (int y = 0; y < tilesH; y++) {
            int mapX = camMX + x;
            int mapY = camMY + y;
            if (mapX < 0 || mapX > 255 || mapY < 0 || mapY > 255) continue;
            bool mined = false;
            BYTE raw = clientMapPreviewGetTerrain(v->preview, (BYTE)mapX, (BYTE)mapY);
            if (raw >= MINE_START && raw <= MINE_END) {
                mined = true;
            } else if (mapX <= MAP_MINE_EDGE_LEFT || mapX >= MAP_MINE_EDGE_RIGHT ||
                       mapY <= MAP_MINE_EDGE_TOP  || mapY >= MAP_MINE_EDGE_BOTTOM) {
                mined = true;
            }
            if (mined) {
                SDL_FRect mineSrc = {
                    (float)MINE_X, (float)MINE_Y,
                    (float)tileSize, (float)tileSize
                };
                SDL_FRect dest = {
                    (float)x * scaledTileF - edgeX,
                    (float)y * scaledTileF - edgeY,
                    scaledTileF, scaledTileF
                };
                SDL_RenderTexture(renderer, v->tilesTex, &mineSrc, &dest);
            }
        }
    }
    SDL_SetTextureAlphaMod(v->tilesTex, 255);

    viewRenderStarts(v, renderer, screenW, screenH, tileScale,
                     v->tilesTex, 1);
}

/* ── Map data lifecycle ──────────────────────────────────────────── */

/* For the debug log lines: the map's file name, or what it came as, and the
 * milliseconds since it was asked for. */
static const char *viewLogName(const MapPreviewView *v) {
    if (!v->filePath) return "map data";
    const char *name = v->filePath;
    for (const char *c = v->filePath; *c; c++) {
        if (*c == '/' || *c == '\\') name = c + 1;
    }
    return name;
}

static double viewSinceAsked(const MapPreviewView *v) {
    return (double)(SDL_GetTicksNS() - v->askedNs) / 1.0e6;
}

/* A new map asked for: the time every log line after is measured from. */
static void viewNoteAsked(MapPreviewView *v) {
    v->askedNs = SDL_GetTicksNS();
    SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                 "map preview: %s asked for", viewLogName(v));
}

static void viewFreeMapData(MapPreviewView *v) {
    for (int i = 0; i < 2; i++) {
        if (v->offscreen[i]) {
            SDL_DestroyTexture(v->offscreen[i]);
            v->offscreen[i] = NULL;
        }
    }
    v->offscreenBack = 0;
    v->offscreenW = 0;
    v->offscreenH = 0;
    if (v->scratch) { SDL_DestroyTexture(v->scratch); v->scratch = NULL; }
    v->scratchW = 0;
    v->scratchH = 0;
    if (v->mapAtlas) { SDL_DestroyTexture(v->mapAtlas); v->mapAtlas = NULL; }
    v->mapAtlasTiles = 0;
    v->mapAtlasTilePx = 0;
    if (v->mapAtlasScaled) {
        SDL_DestroyTexture(v->mapAtlasScaled);
        v->mapAtlasScaled = NULL;
    }
    v->mapAtlasScaledEdge = 0;
    v->mapAtlasScaledZoom = 0.0f;
    v->displayTex = NULL;
    if (v->dataLoaded && v->preview) {
        clientMapPreviewDestroy(v->preview);
        v->preview = NULL;
        v->dataLoaded = false;
    }
    v->autoFitDone = false;
#if defined(WINBOLO_SCENE3D)
    v->fed3d = false;
    v->showing3d = false;
    v->tex3d = NULL;
    v->shownLogged3d = false;
#endif
}

/* Release the baked atlas and its downscale cache so viewEnsureMapAtlas
 * bakes them again. Unlike viewFreeMapData this keeps the parsed map, the
 * camera and the auto-fit, so a caller that only wants new art does not
 * pay for a reparse or lose the user's pan/zoom. */
static void viewDropMapAtlas(MapPreviewView *v) {
    if (v->mapAtlas) { SDL_DestroyTexture(v->mapAtlas); v->mapAtlas = NULL; }
    v->mapAtlasTiles  = 0;
    v->mapAtlasTilePx = 0;
    if (v->mapAtlasScaled) {
        SDL_DestroyTexture(v->mapAtlasScaled);
        v->mapAtlasScaled = NULL;
    }
    v->mapAtlasScaledEdge = 0;
    v->mapAtlasScaledZoom = 0.0f;
}

/* Build the per-view map atlas. Called once after the map parses
 * (and reset whenever Load* invalidates v->preview). All terrain
 * tiles + mine overlay are baked in; start positions stay as
 * dynamic overlays so they can be toggled / styled separately. */
static void viewEnsureMapAtlas(MapPreviewView *v, SDL_Renderer *renderer) {
    if (!v || !v->preview || !v->dataLoaded || !v->tilesTex) return;
    if (v->mapAtlas) return;

    const int tilesPerSide = 256;
    const int tilePx       = TILE_SIZE_X;
    const int atlasPx      = tilesPerSide * tilePx;

    v->mapAtlas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888,
                                     SDL_TEXTUREACCESS_TARGET,
                                     atlasPx, atlasPx);
    if (!v->mapAtlas) return;
    SDL_SetTextureScaleMode(v->mapAtlas, SDL_SCALEMODE_NEAREST);
    v->mapAtlasTiles  = tilesPerSide;
    v->mapAtlasTilePx = tilePx;

    /* Companion downscale cache, same backing size — we redraw into
     * its top-left sub-rect on every zoom change instead of creating
     * a new texture, so the GPU never sees an allocate / free cycle
     * mid-frame. The size of the in-use sub-rect is tracked in
     * mapAtlasScaledEdge. */
    v->mapAtlasScaled = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888,
                                            SDL_TEXTUREACCESS_TARGET,
                                            atlasPx, atlasPx);
    if (v->mapAtlasScaled) {
        SDL_SetTextureScaleMode(v->mapAtlasScaled, SDL_SCALEMODE_NEAREST);
    }
    v->mapAtlasScaledEdge = 0;
    v->mapAtlasScaledZoom = 0.0f;

    SDL_SetTextureScaleMode(v->tilesTex, SDL_SCALEMODE_NEAREST);
    SDL_SetRenderTarget(renderer, v->mapAtlas);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);

    viewDrawSquares(v, renderer, v->tilesTex, 1,
                    0, 0, tilesPerSide - 1, tilesPerSide - 1,
                    0.0f, 0.0f, (float)tilePx);

#ifdef WINBOLO_HEIGHTS
    /* The hills, baked in over the terrain and the mines: the heights are
     * part of the map this atlas is a picture of. Nothing on a flat map. */
    {
        HeightShade hs = { &clientMapPreviewMap(v->preview)->height[0][0], 0,
                           NULL, 0 };
        heightShadeDraw(renderer, &hs, 0, 0, tilesPerSide - 1, tilesPerSide - 1,
                        0.0f, 0.0f, (float)tilePx, (float)tilePx);
    }
#endif

    SDL_SetRenderTarget(renderer, NULL);
}

/* The squares the map has anything on: its land, and every pillbox, base
 * and start, as minX, minY, maxX, maxY. False for a map of sea alone. */
static bool viewContentBox(MapPreview *mp, int box[4]) {
    int minX = 255, minY = 255, maxX = 0, maxY = 0;
    for (int y = 0; y < 256; y++) {
        for (int x = 0; x < 256; x++) {
            BYTE t = clientMapPreviewGetTerrain(mp, (BYTE)x, (BYTE)y);
            if (t != DEEP_SEA) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    {
        BYTE n = clientMapPreviewGetPillCount(mp);
        for (BYTE i = 1; i <= n; i++) {
            BYTE px, py;
            if (!clientMapPreviewGetPill(mp, i, &px, &py, NULL, NULL)) continue;
            if (px < minX) minX = px; if (px > maxX) maxX = px;
            if (py < minY) minY = py; if (py > maxY) maxY = py;
        }
    }
    {
        BYTE n = clientMapPreviewGetBaseCount(mp);
        for (BYTE i = 1; i <= n; i++) {
            BYTE bx, by;
            if (!clientMapPreviewGetBase(mp, i, &bx, &by, NULL)) continue;
            if (bx < minX) minX = bx; if (bx > maxX) maxX = bx;
            if (by < minY) minY = by; if (by > maxY) maxY = by;
        }
    }
    {
        BYTE n = clientMapPreviewGetStartCount(mp);
        for (BYTE i = 1; i <= n; i++) {
            BYTE sx, sy;
            if (!clientMapPreviewGetStart(mp, i, &sx, &sy, NULL)) continue;
            if (sx < minX) minX = sx; if (sx > maxX) maxX = sx;
            if (sy < minY) minY = sy; if (sy > maxY) maxY = sy;
        }
    }
    box[0] = minX; box[1] = minY; box[2] = maxX; box[3] = maxY;
    return maxX >= minX && maxY >= minY;
}

static void viewAutoFitZoom(MapPreviewView *v, int viewW, int viewH) {
    if (!v->dataLoaded || !v->preview) return;
    int box[4];
    viewContentBox(v->preview, box);
    int minX = box[0], minY = box[1], maxX = box[2], maxY = box[3];

    if (maxX < minX || maxY < minY) {
        v->zoomIndex = ZOOM_STEP_1X;
        v->zoomLevel = 1.0f;
        return;
    }

    minX -= 2; minY -= 2; maxX += 2; maxY += 2;
    if (minX < 0) minX = 0;
    if (minY < 0) minY = 0;
    if (maxX > 255) maxX = 255;
    if (maxY > 255) maxY = 255;

    v->centerX = ((minX + maxX) / 2) << 8;
    v->centerY = ((minY + maxY) / 2) << 8;

    int contentW = (maxX - minX + 1) * TILE_SIZE_X;
    int contentH = (maxY - minY + 1) * TILE_SIZE_Y;

    float zoomW = (float)viewW / (float)contentW;
    float zoomH = (float)viewH / (float)contentH;
    float idealZoom = (zoomW < zoomH) ? zoomW : zoomH;
    /* Lower bound is the first zoom step (0.0625 = 1 px per tile). */
    if (idealZoom < kZoomSteps[0]) idealZoom = kZoomSteps[0];

    v->zoomIndex = 0;
    for (int i = 0; i < ZOOM_STEP_COUNT; i++) {
        if (kZoomSteps[i] <= idealZoom) v->zoomIndex = i;
        else                            break;
    }
    v->zoomLevel = kZoomSteps[v->zoomIndex];
}

static void viewEnsureParsed(MapPreviewView *v, SDL_Renderer *renderer) {
    if (!v->compressedData && !v->filePath) return;

    /* Ahead of the dataLoaded early-out: a skin change rebuilds the tile
     * atlas in place, and the widget can be on screen while it happens (the
     * lobby preview sits behind the settings dialog). Whether our sheet is
     * current has nothing to do with whether the map parsed, so check it
     * every frame — a pointer and an int compare when nothing has moved. */
    unsigned int gen = sdl3DrawGetTilesGeneration();
    if (!v->tilesTex || v->tilesGeneration != gen) {
        SDL_Surface *sheet = tileLoaderBuildSheet(16);
        if (sheet) {
            /* Only the generation path has an old texture to release, and
             * it is still live: the renderer has not changed under us. */
            bool hadSheet = (v->tilesTex != NULL);
            if (v->tilesTex) SDL_DestroyTexture(v->tilesTex);
            v->tilesTex = SDL_CreateTextureFromSurface(renderer, sheet);
            SDL_SetTextureScaleMode(v->tilesTex, SDL_SCALEMODE_NEAREST);
            SDL_DestroySurface(sheet);
            v->tilesGeneration = gen;
            /* The terrain is baked into the map atlas from the sheet that
             * was live when it was built, so a new sheet has to rebake it.
             * Without this only the start-position overlays, which blit
             * from tilesTex every frame, would show the new art. */
            if (hadSheet) viewDropMapAtlas(v);
        }
    }

    if (v->dataLoaded) return;

    Uint64 readFrom = SDL_GetTicksNS();
    if (v->compressedData) {
        v->preview = clientMapPreviewLoadFromBuffer(v->compressedData,
                                                    v->compressedLen);
    } else if (v->filePath) {
        v->preview = clientMapPreviewLoadFromFile(v->filePath);
        if (!v->preview) {
            /* iOS/macOS bundle fallback — copy to a writable temp
             * file the parser can open. */
            size_t fileSize = 0;
            void *fileData = SDL_LoadFile(v->filePath, &fileSize);
            if (fileData && fileSize > 0) {
                char *tmpDir = SDL_GetPrefPath("WinBolo", "WinBolo");
                char tmpPath[512];
                SDL_snprintf(tmpPath, sizeof(tmpPath),
                             "%s_view_temp.map", tmpDir ? tmpDir : "");
                SDL_free(tmpDir);
                FILE *fp = fopen(tmpPath, "wb");
                if (fp) {
                    fwrite(fileData, 1, fileSize, fp);
                    fclose(fp);
                    v->preview = clientMapPreviewLoadFromFile(tmpPath);
                    remove(tmpPath);
                }
            }
            SDL_free(fileData);
        }
    }
    v->dataLoaded = (v->preview != NULL);
    /* A map that cannot be read is tried again every frame: not logged. */
    if (v->dataLoaded) {
        SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                     "map preview: %s read in %.1f ms, %.1f ms after it was "
                     "asked for",
                     viewLogName(v),
                     (double)(SDL_GetTicksNS() - readFrom) / 1.0e6,
                     viewSinceAsked(v));
    }
}

/* ── 3D ────────────────────────────────────────────────────────── */

#if defined(WINBOLO_SCENE3D)
/* Whether this frame's picture is to be 3D: the player's choice, where the
 * 3D view can be drawn. */
static bool viewWants3d(void) {
    return mapPreviewModeIs3d() && mapPreview3dCanDraw();
}

/* The squares of a parsed map as the 3D picture reads them: each square's
 * tile as the flat preview works it out, but a start's square showing its
 * own ground, every square live and in sight, the mines the map has and the
 * ground under each pillbox. box is the land's bounding box with a square of
 * sea round it, or the whole map for a map of sea alone. */
static void viewFill3d(MapPreview *mp, OverviewMap *om, int box[4]) {
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
            BYTE bx = (BYTE)x, by = (BYTE)y;
            BYTE tile;
            BYTE under = OVERVIEW_UNSEEN;
            if (clientMapPreviewIsPill(mp, bx, by)) {
                tile = viewPillTile(clientMapPreviewGetPillArmourAt(mp, bx, by));
                under = viewCalcGround(mp, bx, by);
            } else if (clientMapPreviewIsBase(mp, bx, by)) {
                tile = BASE_NEUTRAL;
            } else {
                tile = viewCalcGround(mp, bx, by);
            }
            /* The mines the map was laid with, as the map editor's 3D view
               shows them; not the ring the game mines round the edge, which
               would put a mine on every one of some nineteen thousand
               squares of open sea and take seconds to build; the 3D
               picture marks that ring on its squares instead. */
            BYTE raw = clientMapPreviewGetTerrain(mp, bx, by);
            bool mined = raw >= MINE_START && raw <= MINE_END;
            om->tile[x][y] = tile;
            om->under[x][y] = under;
            om->flags[x][y] = (BYTE)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                (mined ? OVERVIEW_F_MINE : 0));
        }
    }
    if (viewContentBox(mp, box)) {
        /* A square of sea round the land, as the flat framing leaves. */
        box[0] = box[0] > 0 ? box[0] - 1 : 0;
        box[1] = box[1] > 0 ? box[1] - 1 : 0;
        box[2] = box[2] < 255 ? box[2] + 1 : 255;
        box[3] = box[3] < 255 ? box[3] + 1 : 255;
    } else {
        box[0] = box[1] = 0;
        box[2] = box[3] = 255;
    }
}

extern "C" bool mapPreviewViewRead3d(const char *path, OverviewMap *om,
                                     uint8_t *heights, int box[4]) {
    if (path == nullptr || om == nullptr || box == nullptr) return false;
    MapPreview *mp = clientMapPreviewLoadFromFile(path);
    if (mp == nullptr) return false;
    SDL_memset(om, 0, sizeof(*om));
    viewFill3d(mp, om, box);
    if (heights != nullptr) {
        const struct mapObj *mo = clientMapPreviewMap(mp);
        if (mo != nullptr) {
            SDL_memcpy(heights, &mo->height[0][0],
                       MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
        } else {
            SDL_memset(heights, 0, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
        }
    }
    clientMapPreviewDestroy(mp);
    return true;
}

/* Hands the parsed map to the 3D picture (viewFill3d), with its starts and
 * its heights. */
static void viewFeed3d(MapPreviewView *v) {
    if (v->fed3d || !v->dataLoaded || !v->preview) return;
    if (!v->view3d) v->view3d = mapPreview3dCreate();
    if (!v->view3d) return;
    Uint64 fillFrom = SDL_GetTicksNS();
    OverviewMap *om = (OverviewMap *)SDL_calloc(1, sizeof(*om));
    if (!om) return;
    int box[4];
    viewFill3d(v->preview, om, box);
    v->squaresW3d = box[2] - box[0] + 1;
    v->squaresH3d = box[3] - box[1] + 1;
    MapPreviewStart starts[MAX_TANKS];
    int startCount = 0;
    BYTE n = clientMapPreviewGetStartCount(v->preview);
    for (BYTE i = 1; i <= n && startCount < MAX_TANKS; i++) {
        BYTE sx, sy, dir;
        if (!clientMapPreviewGetStart(v->preview, i, &sx, &sy, &dir)) continue;
        starts[startCount].x = sx;
        starts[startCount].y = sy;
        starts[startCount].dir = dir;
        startCount++;
    }
    mapPreview3dSetStarts(v->view3d, starts, startCount);
    const struct mapObj *mo = clientMapPreviewMap(v->preview);
    MapPreviewCam kept = *mapPreview3dCamera(v->view3d);
    mapPreview3dNoteAsked(v->view3d, v->askedNs);
    mapPreview3dSetMap(v->view3d, om, mo ? &mo->height[0][0] : NULL, box);
    SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                 "map preview 3D: %s handed to the 3D picture, its squares "
                 "worked out in %.1f ms, %.1f ms after it was asked for",
                 viewLogName(v),
                 (double)(SDL_GetTicksNS() - fillFrom) / 1.0e6,
                 viewSinceAsked(v));
    if (v->keep3dCamera && kept.framed) {
        /* A reload of the map being looked at keeps the player's camera. */
        MapPreviewCam *cam = mapPreview3dCamera(v->view3d);
        cam->cam = kept.cam;
        cam->moved = kept.moved;
    }
    v->keep3dCamera = false;
    SDL_free(om);
    v->fed3d = true;
}

/* Draws the 3D picture for this frame where it is wanted, or gives up the
 * view where it is not. Leaves showing3d set when there is a picture. */
static void viewRender3d(MapPreviewView *v, SDL_Renderer *renderer,
                         int viewW, int viewH) {
    v->showing3d = false;
    v->tex3d = NULL;
    if (!viewWants3d()) {
        if (v->view3d) mapPreview3dRelease(v->view3d);
        v->turn3d = v->move3d = v->leftMove3d = false;
        return;
    }
    viewFeed3d(v);
    if (!v->view3d) return;
    mapPreview3dShowStartTanks(v->view3d, !v->startRings);
    mapPreview3dShowBaseBeams(v->view3d, v->baseBeams);
    SDL_Texture *tex = mapPreview3dRender(v->view3d, renderer, viewW, viewH);
    if (!tex) return;
    if (!v->shownLogged3d) {
        /* The frame this picture is first shown in: the flat one until now. */
        float firstMs = 0.0f, longestMs = 0.0f;
        mapPreview3dFirstPictureMs(v->view3d, &firstMs, &longestMs);
        v->shownLogged3d = true;
        SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                     "map preview 3D: %s (%d x %d squares) first shown %.1f ms "
                     "after it was asked for, %d x %d pixels; %.1f ms of that "
                     "from the 3D picture being given the map to its first "
                     "picture, its longest frame %.1f ms",
                     viewLogName(v), v->squaresW3d, v->squaresH3d,
                     viewSinceAsked(v), viewW, viewH, (double)firstMs,
                     (double)longestMs);
    }
    v->showing3d = true;
    v->tex3d = tex;
    v->tex3dW = viewW;
    v->tex3dH = viewH;
}
#endif

/* The sheet the squares are drawn from above 1x, at `scale` times 1x. Built
 * the first time a zoom that wants that scale is shown, and again when the
 * scale or the tiles generation moves; one build is tried per scale and
 * generation. False when there is none to draw from: the caller then draws
 * from the map atlas. */
static bool viewEnsureZoomSheet(MapPreviewView *v, SDL_Renderer *renderer,
                                int scale) {
    unsigned int gen = sdl3DrawGetTilesGeneration();
    if (v->zoomTilesTex && v->zoomTilesScale == scale &&
        v->zoomTilesGeneration == gen) {
        return true;
    }
    if (v->zoomTilesTriedScale == scale && v->zoomTilesTriedGeneration == gen) {
        return false;
    }
    v->zoomTilesTriedScale      = scale;
    v->zoomTilesTriedGeneration = gen;

    SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * scale);
    if (!sheet) return false;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer, sheet);
    SDL_DestroySurface(sheet);
    if (!tex) return false;
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    if (v->zoomTilesTex) SDL_DestroyTexture(v->zoomTilesTex);
    v->zoomTilesTex        = tex;
    v->zoomTilesScale      = scale;
    v->zoomTilesGeneration = gen;
    return true;
}

/* ── Public API ──────────────────────────────────────────────────── */

extern "C" MapPreviewView *mapPreviewViewCreate(void) {
    MapPreviewView *v = (MapPreviewView *)SDL_calloc(1, sizeof(*v));
    if (!v) return NULL;
    v->zoomIndex = ZOOM_STEP_1X;
    v->zoomLevel = 1.0f;
    v->centerX   = 128 << 8;
    v->centerY   = 128 << 8;
    v->startsTransformValid = false;
    v->drawFlat  = true;
    v->ringPointer = -1;
    v->ringFocus   = -1;
    return v;
}

extern "C" void mapPreviewViewDestroy(MapPreviewView *v) {
    if (!v) return;
    viewFreeMapData(v);
    if (v->compressedData) { SDL_free(v->compressedData); v->compressedData = NULL; }
    if (v->filePath)       { SDL_free(v->filePath);       v->filePath       = NULL; }
    if (v->tilesTex)       { SDL_DestroyTexture(v->tilesTex); v->tilesTex   = NULL; }
    if (v->zoomTilesTex)   { SDL_DestroyTexture(v->zoomTilesTex); v->zoomTilesTex = NULL; }
    if (v->scratch)        { SDL_DestroyTexture(v->scratch); v->scratch     = NULL; }
#if defined(WINBOLO_SCENE3D)
    mapPreview3dDestroy(v->view3d);
    v->view3d = NULL;
#endif
    SDL_free(v);
}

extern "C" bool mapPreviewViewLoadCompressed(MapPreviewView *v,
                                              const BYTE *data, int len) {
    if (!v || !data || len <= 0) return false;
    if (v->compressedData) { SDL_free(v->compressedData); v->compressedData = NULL; v->compressedLen = 0; }
    if (v->filePath)       { SDL_free(v->filePath);       v->filePath = NULL; }
    v->compressedData = (BYTE *)SDL_malloc(len);
    if (!v->compressedData) return false;
    SDL_memcpy(v->compressedData, data, len);
    v->compressedLen = len;
    viewFreeMapData(v);
    viewNoteAsked(v);
    return true;
}

extern "C" bool mapPreviewViewLoadCompressedKeepCamera(MapPreviewView *v,
                                                        const BYTE *data, int len) {
    if (!v) return false;
    /* Snapshot before the reload — LoadCompressed → viewFreeMapData
     * flips autoFitDone back to false, which would re-fit on the
     * next render and lose the user's pan/zoom. */
    int   savedZoomIdx = v->zoomIndex;
    float savedZoom    = v->zoomLevel;
    WORLD savedCx      = v->centerX;
    WORLD savedCy      = v->centerY;
    bool  hadFit       = v->autoFitDone;
    if (!mapPreviewViewLoadCompressed(v, data, len)) return false;
    if (hadFit) {
        v->zoomIndex   = savedZoomIdx;
        v->zoomLevel   = savedZoom;
        v->centerX     = savedCx;
        v->centerY     = savedCy;
        v->autoFitDone = true;
    }
#if defined(WINBOLO_SCENE3D)
    v->keep3dCamera = true;
#endif
    return true;
}

extern "C" bool mapPreviewViewLoadFile(MapPreviewView *v, const char *path) {
    if (!v || !path || path[0] == '\0') return false;
    if (v->compressedData) { SDL_free(v->compressedData); v->compressedData = NULL; v->compressedLen = 0; }
    if (v->filePath)       { SDL_free(v->filePath);       v->filePath = NULL; }
    v->filePath = SDL_strdup(path);
    if (!v->filePath) return false;
    viewFreeMapData(v);
    viewNoteAsked(v);
    return true;
}

extern "C" void mapPreviewViewSetInitialBounds(MapPreviewView *v,
                                                int minX, int minY,
                                                int maxX, int maxY) {
    if (!v) return;
    v->zoomIndex   = ZOOM_STEP_1X + 1;
    v->zoomLevel   = 2.0f;
    v->centerX     = ((minX + maxX) / 2) << 8;
    v->centerY     = ((minY + maxY) / 2) << 8;
    v->autoFitDone = false;
}

extern "C" void mapPreviewViewRenderOffscreen(MapPreviewView *v,
                                               SDL_Renderer *renderer,
                                               int viewW, int viewH) {
    if (!v || !renderer || viewW < 1 || viewH < 1) return;

    viewEnsureParsed(v, renderer);
    if (!v->dataLoaded || !v->tilesTex) return;
#if defined(WINBOLO_SCENE3D)
    /* The 3D picture when it is wanted and ready; the flat one is still
     * drawn while the first 3D frames are built, so there is a picture to
     * show meanwhile, and then no more. */
    viewRender3d(v, renderer, viewW, viewH);
    if (v->showing3d) return;
#endif
    if (!v->drawFlat) return;
    /* Build the per-map atlas the first frame after parse — turns
     * the per-frame tile loop into a single visible-region blit. */
    viewEnsureMapAtlas(v, renderer);

    /* Auto-fit zoom on first frame after data is loaded. */
    if (!v->autoFitDone) {
        viewAutoFitZoom(v, viewW, viewH);
        v->autoFitDone = true;
    }

    /* Detect viewport resize. */
    if (viewW != v->lastViewW || viewH != v->lastViewH) {
        v->lastViewW = viewW;
        v->lastViewH = viewH;
        for (int i = 0; i < 2; i++) {
            if (v->offscreen[i]) {
                SDL_DestroyTexture(v->offscreen[i]);
                v->offscreen[i] = NULL;
            }
        }
        v->displayTex = NULL;
        v->offscreenW = 0;
        v->offscreenH = 0;
    }

    /* Sub-1x zoom in sprite mode: render tiles at native 1x scale
     * (16 px each) into an offscreen sized at viewW / zoom — i.e.
     * just big enough that the visible tile count matches what zoom
     * implies. ImGui's display-time bilinear then downscales the
     * whole offscreen to viewW. One filter pass, no manual
     * downsample, no oversampled atlas. Simpler and the tiles stay
     * crisp at 1x source resolution.
     *
     * Clamp PROPORTIONALLY at 4096² so texture aspect always matches
     * the display rect (independent-axis clamping caused stretch).
     * Above the cap the apparent zoom degrades smoothly — fewer
     * visible tiles than zoom-level implies, but no aspect distortion. */
    /* When the scaled-atlas pre-downscale cache is ready, sub-1x
     * sprite mode no longer needs an oversampled offscreen: we just
     * blit a viewW×viewH sub-rect of the cache 1:1. Keeps pan stable
     * (sampling pattern baked at cache build time). If the cache
     * doesn't exist yet (atlas not built or first frame after Load*)
     * we fall through to the old oversample-then-bilinear path. */
    bool subOneSprite = (v->zoomLevel < 1.0f &&
                         v->zoomLevel >= ZOOM_SPRITE_MIN);
    bool useScaledCache = (subOneSprite && v->mapAtlasScaled && v->mapAtlas);

    int ofsW = viewW, ofsH = viewH;
    if (subOneSprite && !useScaledCache) {
        float scale = 1.0f / v->zoomLevel;
        float fW = (float)viewW * scale;
        float fH = (float)viewH * scale;
        float largest = (fW > fH) ? fW : fH;
        if (largest > 4096.0f) {
            float cap = 4096.0f / largest;
            fW *= cap;
            fH *= cap;
        }
        ofsW = (int)fW;
        ofsH = (int)fH;
        if (ofsW < 1) ofsW = 1;
        if (ofsH < 1) ofsH = 1;
    }

    /* Rebuild the pre-downscaled cache lazily, before binding the
     * offscreen as the next render target. One LINEAR-sampled blit
     * of the full mapAtlas into a (scaledEdge × scaledEdge) sub-rect
     * of mapAtlasScaled — sub-rect addressing means the texture
     * itself is allocated once and never freed mid-frame. */
    if (useScaledCache) {
        int atlasPx = v->mapAtlasTiles * v->mapAtlasTilePx;
        int scaledEdge = (int)((float)atlasPx * v->zoomLevel + 0.5f);
        if (scaledEdge < 1) scaledEdge = 1;
        if (scaledEdge > atlasPx) scaledEdge = atlasPx;
        if (v->mapAtlasScaledZoom != v->zoomLevel ||
            v->mapAtlasScaledEdge != scaledEdge) {
            SDL_SetTextureScaleMode(v->mapAtlas, SDL_SCALEMODE_LINEAR);
            SDL_SetRenderTarget(renderer, v->mapAtlasScaled);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            SDL_FRect dst = { 0.0f, 0.0f,
                              (float)scaledEdge, (float)scaledEdge };
            SDL_RenderTexture(renderer, v->mapAtlas, NULL, &dst);
            SDL_SetRenderTarget(renderer, NULL);
            SDL_SetTextureScaleMode(v->mapAtlas, SDL_SCALEMODE_NEAREST);
            v->mapAtlasScaledEdge = scaledEdge;
            v->mapAtlasScaledZoom = v->zoomLevel;
        }
    }

    /* Display-time filtering for the offscreen. LINEAR belongs ONLY to the
     * oversampled sub-1x fallback (ofsW > viewW), where ImGui does the
     * downscale at draw time and the 2x2 average is what keeps identical
     * tiles looking identical across the map.
     *
     * Every other path — zoom >= 1, the pre-downscaled sub-1x cache, and
     * minimap mode — builds the offscreen at the view size and ImGui draws
     * it at ~1:1. The Image rect is a float and the offscreen size an int,
     * so that "1:1" is routinely off by a fraction of a pixel, and LINEAR
     * then re-blended every pixel of already-crisp art: that sub-pixel
     * resample is what read as "the zoom is really blurry". NEAREST costs
     * at most a 1px snap when the rect lands on a half pixel. */
    SDL_ScaleMode ofsScaleMode = (ofsW > viewW) ? SDL_SCALEMODE_LINEAR
                                                : SDL_SCALEMODE_NEAREST;

    /* Above 1x the squares are drawn from a sheet built for the size they
     * are drawn at (see viewRenderTilesToOffscreen). On this path the
     * offscreen is the view's size, so that size is the zoom step itself:
     * 16 * zoom offscreen pixels a square. The sheet scale need not divide
     * the zoom (11x and 13x draw the 8x sheet at 11/8 and 13/8): the squares
     * and boats take their source and destination sizes separately. A zoom
     * whose sheet could not be built keeps the map atlas magnified, which is
     * the same 1x art. */
    SDL_Texture *squareSheet = NULL;
    int squareSheetScale = 1;
    if (v->zoomLevel > 1.0f) {
        int scale = tileLoaderAtlasScaleFor((int)(v->zoomLevel + 0.5f));
        if (scale > 1 && viewEnsureZoomSheet(v, renderer, scale)) {
            squareSheet = v->zoomTilesTex;
            squareSheetScale = scale;
        }
    }

    if (!v->offscreen[0] || !v->offscreen[1] ||
        v->offscreenW != ofsW || v->offscreenH != ofsH) {
        for (int i = 0; i < 2; i++) {
            if (v->offscreen[i]) SDL_DestroyTexture(v->offscreen[i]);
            v->offscreen[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888,
                                                SDL_TEXTUREACCESS_TARGET,
                                                ofsW, ofsH);
            if (v->offscreen[i]) {
                SDL_SetTextureScaleMode(v->offscreen[i], ofsScaleMode);
            }
        }
        v->displayTex    = NULL;
        v->offscreenBack = 0;
        v->offscreenW    = ofsW;
        v->offscreenH    = ofsH;
    }

    SDL_Texture *back = v->offscreen[v->offscreenBack];
    if (back) {
        /* Re-assert scale modes EVERY frame (ofsScaleMode above picks
         * LINEAR only for the oversampled sub-1x fallback, where NEAREST at
         * non-integer downscale ratios — 0.75x is 1.33:1 — drifts the
         * per-tile sampling phase and makes identical grass tiles look
         * different across the map). The atlas stays NEAREST so pixel art
         * at zoom >= 1, where only the atlas blit upscales, keeps its crisp
         * tile edges. */
        SDL_SetTextureScaleMode(back, ofsScaleMode);
        if (v->tilesTex) {
            SDL_SetTextureScaleMode(v->tilesTex, SDL_SCALEMODE_NEAREST);
        }

        SDL_SetRenderTarget(renderer, back);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        /* Below ZOOM_SPRITE_MIN, one map colour a square instead of tile
         * sprites; above it, the sprite renderer. The same colours the
         * overview and the full screen map use, but not at the same rung:
         * those give up their sprites below 1x and this holds on to 0.25x,
         * because the rungs between are where a player works and the
         * map-colour pass draws no start positions. See ZOOM_SPRITE_MIN. */
        if (v->zoomLevel < ZOOM_SPRITE_MIN) {
            viewRenderMapColoursToOffscreen(v, renderer, ofsW, ofsH);
        } else {
            /* tileScale = "tile pixels in offscreen per game pixel".
             * Derived from the *actual* (post-clamp) ofsW so the
             * displayed zoom matches v->zoomLevel even when the
             * offscreen had to be capped at 4096. At zoom >= 1 this
             * equals floor(zoom); at sub-1x (where ofsW = viewW/zoom)
             * it works out to 1.0 — tiles at native 16 px each in
             * the offscreen. */
            float tileScale =
                (float)ofsW * v->zoomLevel / (float)viewW;
            if (tileScale < 0.5f) tileScale = 0.5f;
            viewRenderTilesToOffscreen(v, renderer, ofsW, ofsH, tileScale,
                                       squareSheet, squareSheetScale);
        }
        SDL_SetRenderTarget(renderer, NULL);
        /* Publish the finished buffer and flip. The caller's next
         * mapPreviewViewGetTexture hands out this one, and the following
         * frame renders into the other, so nothing is ever drawn from a
         * texture SDL is mid-write into. */
        v->displayTex    = back;
        v->offscreenBack ^= 1;
    }
}

extern "C" SDL_Texture *mapPreviewViewGetTexture(MapPreviewView *v) {
    if (!v) return NULL;
#if defined(WINBOLO_SCENE3D)
    if (v->showing3d) return v->tex3d;
#endif
    /* displayTex is the most recently completed offscreen (see the
     * double-buffer note on the struct); NULL until the first render. */
    return v->displayTex;
}

extern "C" void mapPreviewViewGetTextureSize(const MapPreviewView *v,
                                              int *outW, int *outH) {
#if defined(WINBOLO_SCENE3D)
    if (v && v->showing3d) {
        if (outW) *outW = v->tex3dW;
        if (outH) *outH = v->tex3dH;
        return;
    }
#endif
    if (outW) *outW = v ? v->offscreenW : 0;
    if (outH) *outH = v ? v->offscreenH : 0;
}

extern "C" bool mapPreviewViewIsReady(const MapPreviewView *v) {
    return v && v->dataLoaded;
}

extern "C" BYTE mapPreviewViewGetStartCount(const MapPreviewView *v) {
    if (!v || !v->preview) return 0;
    return clientMapPreviewGetStartCount(v->preview);
}

extern "C" bool mapPreviewViewGetStart(const MapPreviewView *v, BYTE i,
                                       BYTE *outX, BYTE *outY) {
    if (!v || !v->preview) return false;
    BYTE dir;
    return clientMapPreviewGetStart(v->preview, i, outX, outY, &dir);
}

extern "C" void mapPreviewViewSetStartOwners(MapPreviewView *v,
                                             const uint8_t *owners, int count) {
    if (!v) return;
    if (!owners || count <= 0) { v->startOwnerCount = 0; return; }
    if (count > 16) count = 16;   /* MAX_STARTS */
    memcpy(v->startOwners, owners, (size_t)count);
    v->startOwnerCount = count;
}

extern "C" void mapPreviewViewCenterOnMapSquare(MapPreviewView *v,
                                                int mapSqX, int mapSqY,
                                                float minZoom) {
    if (!v) return;
    if (mapSqX < 0) mapSqX = 0;
    if (mapSqX > 255) mapSqX = 255;
    if (mapSqY < 0) mapSqY = 0;
    if (mapSqY > 255) mapSqY = 255;
    /* +128 puts the camera on the square's centre rather than its corner. */
    v->centerX = (WORLD)((mapSqX << 8) + 128);
    v->centerY = (WORLD)((mapSqY << 8) + 128);
    v->panResidX = 0.0f;
    v->panResidY = 0.0f;
    if (minZoom > 0.0f && v->zoomLevel < minZoom) {
        for (int i = 0; i < ZOOM_STEP_COUNT; i++) {
            if (kZoomSteps[i] >= minZoom) {
                v->zoomIndex = i;
                v->zoomLevel = kZoomSteps[i];
                break;
            }
        }
    }
    /* Claim the auto-fit so the first render after a fresh load can't
     * re-centre on the whole map and throw the requested focus away. */
    v->autoFitDone = true;
#if defined(WINBOLO_SCENE3D)
    if (v->view3d && v->showing3d) {
        MapPreviewCam *cam = mapPreview3dCamera(v->view3d);
        cam->cam.x = (float)mapSqX + 0.5f;
        cam->cam.y = (float)mapSqY + 0.5f;
        cam->moved = true;
    }
#endif
}

extern "C" bool mapPreviewViewWantsNearestSampling(const MapPreviewView *v) {
    if (!v) return true;
#if defined(WINBOLO_SCENE3D)
    /* The 3D picture is drawn at the size it is shown and is no pixel art. */
    if (v->showing3d) return false;
#endif
    /* Oversampled only on the sub-1x fallback path, where the offscreen is
     * built larger than the view and the caller's draw does the downscale. */
    return v->offscreenW <= v->lastViewW;
}

extern "C" float mapPreviewViewGetZoom(const MapPreviewView *v) {
#if defined(WINBOLO_SCENE3D)
    if (v && v->showing3d) {
        return mapPreviewCamZoomShown(mapPreview3dCamera(v->view3d));
    }
#endif
    return v ? v->zoomLevel : 1.0f;
}

/* The touch pinch bank: one for every view, as the trackpad's monitor is,
   since one finger pair is on the screen at a time. Filled by the dialog
   loops on a touch screen and emptied by whichever view handles input
   next; a view that is not hovered drops it on its next frame, as it does
   the trackpad's, so a gesture aimed elsewhere never arrives as a jump. */
static float s_touchPinch = 0.0f;

extern "C" void mapPreviewViewTouchPinchEvent(const SDL_Event *ev) {
    if (ev->type == SDL_EVENT_PINCH_UPDATE && ev->pinch.scale > 0.0f) {
        s_touchPinch += ev->pinch.scale - 1.0f;
    } else if (ev->type == SDL_EVENT_PINCH_BEGIN) {
        s_touchPinch = 0.0f;
    }
}

extern "C" float mapPreviewViewTouchPinchConsume(void) {
    float p = s_touchPinch;
    s_touchPinch = 0.0f;
    return p;
}

extern "C" float mapPreviewViewZoomIn(MapPreviewView *v) {
    if (!v) return 1.0f;
#if defined(WINBOLO_SCENE3D)
    if (v->showing3d) {
        mapPreviewCamInput(mapPreview3dCamera(v->view3d), 0.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f);
        return mapPreviewViewGetZoom(v);
    }
#endif
    if (v->zoomIndex < ZOOM_STEP_COUNT - 1) v->zoomIndex++;
    v->zoomLevel = kZoomSteps[v->zoomIndex];
    return v->zoomLevel;
}

extern "C" float mapPreviewViewZoomOut(MapPreviewView *v) {
    if (!v) return 1.0f;
#if defined(WINBOLO_SCENE3D)
    if (v->showing3d) {
        mapPreviewCamInput(mapPreview3dCamera(v->view3d), 0.0f, 0.0f, 0.0f, 0.0f, -1, 0.0f);
        return mapPreviewViewGetZoom(v);
    }
#endif
    if (v->zoomIndex > 0) v->zoomIndex--;
    v->zoomLevel = kZoomSteps[v->zoomIndex];
    return v->zoomLevel;
}

#if defined(WINBOLO_SCENE3D)
/* A press that moved the pointer less than this, in pixels, is a click. */
#define VIEW3D_CLICK_SLOP 4.0f
/* Squares a second an arrow key moves the 3D camera over the ground, at the
 * zoom the whole map is framed at; nearer, slower. */
#define VIEW3D_KEY_MOVE 40.0f

/* Pointer position in the last 3D picture's pixels, from the item rect the
 * caller's InvisibleButton left. */
static bool viewPicturePoint(const MapPreviewView *v, ImVec2 screen,
                             float *px, float *py) {
    ImVec2 rmin = ImGui::GetItemRectMin();
    ImVec2 rsize = ImGui::GetItemRectSize();
    if (rsize.x < 1.0f || rsize.y < 1.0f) return false;
    *px = (screen.x - rmin.x) * (float)v->tex3dW / rsize.x;
    *py = (screen.y - rmin.y) * (float)v->tex3dH / rsize.y;
    return true;
}

/* This frame's pointer motion as a drag of the ground: the ground that was
 * under the pointer comes to where it is now. */
static void viewMoveGround(MapPreviewView *v) {
    ImGuiIO &io = ImGui::GetIO();
    if (io.MouseDelta.x == 0.0f && io.MouseDelta.y == 0.0f) return;
    ImVec2 to = io.MousePos;
    ImVec2 from(to.x - io.MouseDelta.x, to.y - io.MouseDelta.y);
    float ax, ay, bx, by;
    if (viewPicturePoint(v, from, &ax, &ay) &&
        viewPicturePoint(v, to, &bx, &by)) {
        mapPreview3dDragGround(v->view3d, ax, ay, bx, by);
    }
}

/* The 3D picture's input, by the map editor's 3D view's rules
 * (mapeditor.c, mapeditor_view3d.c) but for the right drag: a right drag
 * across turns the camera and up and down tilts it, with the eye kept as far
 * from what it looks at (mapPreviewCamInput); a middle drag, or a right drag
 * with Shift held, moves it over the ground; Page Up and Page Down tilt it. As the flat preview and the Log Viewer's 3D
 * view do, a left drag moves it over the ground too (unless the caller
 * keeps the drag for itself), and a left press let go having hardly moved
 * is a click (mapPreviewViewTakeClick). The wheel and a pinch zoom, the
 * arrow keys move it. */
static void viewHandleInput3d(MapPreviewView *v, bool hovered,
                              const MapPreviewInputOpts *opts) {
    ImGuiIO &io = ImGui::GetIO();
    MapPreviewCam *cam = mapPreview3dCamera(v->view3d);
    bool pressHeld = ImGui::IsItemActive();
    v->clicked3d = false;
    if (!pressHeld) {
        if (v->panDragChecked && hovered && v->travel3d < VIEW3D_CLICK_SLOP) {
            v->clicked3d = true;
        }
        v->panDragChecked = false;
        v->leftMove3d = false;
        v->travel3d = 0.0f;
    } else {
        if (!v->panDragChecked) {
            v->panDragChecked = true;
            v->leftMove3d = opts->dragPan;
            v->travel3d = 0.0f;
        }
        v->travel3d += fabsf(io.MouseDelta.x) + fabsf(io.MouseDelta.y);
        if (v->leftMove3d && v->travel3d >= VIEW3D_CLICK_SLOP) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            viewMoveGround(v);
        }
    }

    /* The right button turns, or with Shift moves; the middle moves. Which
     * is decided on the press and holds until the button comes up. */
    if (hovered && !v->turn3d && !v->move3d) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            v->move3d = true;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (io.KeyShift) v->move3d = true;
            else v->turn3d = true;
        }
    }
    if (v->turn3d) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            v->turn3d = false;
        } else if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            mapPreviewCamInput(cam, io.MouseDelta.x, io.MouseDelta.y, 0.0f,
                               0.0f, 0, 0.0f);
        }
    }
    if (v->move3d) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
            !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            v->move3d = false;
        } else {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            viewMoveGround(v);
        }
    }

    if (hovered) {
        if (!v->leftMove3d && !v->turn3d && !v->move3d && opts->dragPan) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        if (opts->wheelZoom && io.MouseWheel != 0.0f) {
            mapPreviewCamInput(cam, 0.0f, 0.0f, 0.0f, 0.0f,
                               io.MouseWheel > 0.0f ? 1 : -1, 0.0f);
        }
        if (!io.WantTextInput) {
            float tilt = 0.0f;
            if (ImGui::IsKeyDown(ImGuiKey_PageUp))   tilt += 1.0f;
            if (ImGui::IsKeyDown(ImGuiKey_PageDown)) tilt -= 1.0f;
            if (tilt != 0.0f) {
                mapPreviewCamInput(cam, 0.0f, 0.0f, tilt, io.DeltaTime, 0, 0.0f);
            }
        }
    }
    if (opts->pinchZoom) {
        float pinch = macOSPinchZoomConsume() + mapPreviewViewTouchPinchConsume();
        if (pinch != 0.0f) {
            /* A notch for each 0.15 of pinch, as the flat preview steps. */
            mapPreviewCamInput(cam, 0.0f, 0.0f, 0.0f, 0.0f, 0, pinch / 0.15f);
        }
    }
    if (opts->arrowPan) {
        float across = 0.0f, ahead = 0.0f;
        if (ImGui::IsKeyDown(ImGuiKey_LeftArrow))  across -= 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_RightArrow)) across += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_UpArrow))    ahead  += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_DownArrow))  ahead  -= 1.0f;
        if (across != 0.0f || ahead != 0.0f) {
            float rate = VIEW3D_KEY_MOVE * io.DeltaTime /
                         mapPreviewCamZoomShown(cam);
            float dx = 0.0f, dy = 0.0f;
            scene3dCameraGroundMove(cam->cam.heading, across * rate,
                                    ahead * rate, &dx, &dy);
            cam->cam.x += dx;
            cam->cam.y += dy;
            if (cam->cam.x < 0.0f) cam->cam.x = 0.0f;
            if (cam->cam.y < 0.0f) cam->cam.y = 0.0f;
            if (cam->cam.x > 256.0f) cam->cam.x = 256.0f;
            if (cam->cam.y > 256.0f) cam->cam.y = 256.0f;
            cam->moved = true;
        }
    }
}
#endif

extern "C" void mapPreviewViewHandleInput(MapPreviewView *v, bool hovered,
                                           const MapPreviewInputOpts *opts) {
    if (!v) return;
    MapPreviewInputOpts defaultOpts = { true, true, true, false };
    if (!opts) opts = &defaultOpts;
#if defined(WINBOLO_SCENE3D)
    if (v->showing3d && v->view3d) {
        viewHandleInput3d(v, hovered, opts);
        return;
    }
    v->turn3d = v->move3d = v->leftMove3d = false;
#endif
    ImGuiIO &io = ImGui::GetIO();

    /* Who owns this press is decided ONCE, on its first frame, and holds
     * until the button comes up.
     *
     * It used to be re-decided every frame from opts->dragPan and `hovered`,
     * and both flip mid-drag: the popup recomputes dragPan from "is the
     * cursor over a grabbable start marker" (startPickerWantsDrag), and
     * `hovered` blips off at the rect edge. So sweeping the cursor across the
     * map froze the camera for every frame it passed within a marker's hit
     * radius — 2.5 tiles, or 40 px, whichever is larger — and those frames'
     * deltas were dropped outright, never caught up. That is the periodic
     * "sticks, then is a tile out" pan: the stall repeats at the marker
     * spacing and the camera ends a sweep many tiles behind the cursor.
     *
     * Latching at the press keeps the popup's start-grab veto working (a
     * press that begins on a movable marker still never becomes a pan) while
     * making a pan that has started immune to whatever it later sweeps over.
     * The item is the pan InvisibleButton the caller submits immediately
     * before this call, so IsItemActive() is exactly "this press is mine". */
    bool pressHeld = ImGui::IsItemActive();
    if (!pressHeld) {
        v->panDragActive  = false;
        v->panDragChecked = false;
        /* No partial step to carry between drags — a stale remainder would
         * show up as a jump on the next press. */
        v->panResidX = 0.0f;
        v->panResidY = 0.0f;
    } else if (!v->panDragChecked) {
        v->panDragChecked = true;
        v->panDragActive  = opts->dragPan;
    }

    /* Deliberately not gated on `hovered`: once the pan owns the press it
     * keeps tracking the cursor even when the drag leaves the image rect,
     * which is what every other pannable view does. */
    if (v->panDragActive) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        viewPanBy(v, -viewPixelsToWorld(v->zoomLevel) * io.MouseDelta.x,
                     -viewPixelsToWorld(v->zoomLevel) * io.MouseDelta.y);
    }

    if (hovered) {
        if (opts->dragPan && !v->panDragActive) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        if (opts->wheelZoom && io.MouseWheel != 0) {
            int prevIndex = v->zoomIndex;
            if (io.MouseWheel > 0 && v->zoomIndex < ZOOM_STEP_COUNT - 1)
                v->zoomIndex++;
            else if (io.MouseWheel < 0 && v->zoomIndex > 0)
                v->zoomIndex--;
            if (v->zoomIndex != prevIndex) {
                float oldZoom = v->zoomLevel;
                v->zoomLevel  = kZoomSteps[v->zoomIndex];
                viewZoomAnchorAtCursor(v, oldZoom);
            }
        }
    }

    if (opts->pinchZoom) {
        float pinch = macOSPinchZoomConsume() + mapPreviewViewTouchPinchConsume();
        if (pinch != 0.0f) {
            v->pinchAccum += pinch;
            while (v->pinchAccum > 0.15f) {
                if (v->zoomIndex < ZOOM_STEP_COUNT - 1) v->zoomIndex++;
                v->pinchAccum -= 0.15f;
            }
            while (v->pinchAccum < -0.15f) {
                if (v->zoomIndex > 0) v->zoomIndex--;
                v->pinchAccum += 0.15f;
            }
            v->zoomLevel = kZoomSteps[v->zoomIndex];
        }
    }

    if (opts->arrowPan) {
        float panSpeed = 512.0f / v->zoomLevel;
        if (ImGui::IsKeyDown(ImGuiKey_LeftArrow)) {
            int newCX = (int)v->centerX - (int)panSpeed;
            v->centerX = (WORLD)(newCX < 0 ? 0 : newCX);
        }
        if (ImGui::IsKeyDown(ImGuiKey_RightArrow)) {
            int newCX = (int)v->centerX + (int)panSpeed;
            v->centerX = (WORLD)(newCX > 65280 ? 65280 : newCX);
        }
        if (ImGui::IsKeyDown(ImGuiKey_UpArrow)) {
            int newCY = (int)v->centerY - (int)panSpeed;
            v->centerY = (WORLD)(newCY < 0 ? 0 : newCY);
        }
        if (ImGui::IsKeyDown(ImGuiKey_DownArrow)) {
            int newCY = (int)v->centerY + (int)panSpeed;
            v->centerY = (WORLD)(newCY > 65280 ? 65280 : newCY);
        }
    }
}

/* ── The 2D/3D switch ────────────────────────────────────────────── */

extern "C" bool mapPreviewViewWants3d(void) {
#if defined(WINBOLO_SCENE3D)
    return viewWants3d();
#else
    return false;
#endif
}

extern "C" bool mapPreviewViewIs3d(const MapPreviewView *v) {
#if defined(WINBOLO_SCENE3D)
    return v != NULL && v->showing3d;
#else
    (void)v;
    return false;
#endif
}

extern "C" bool mapPreviewViewTakeClick(MapPreviewView *v) {
#if defined(WINBOLO_SCENE3D)
    if (v == NULL || !v->clicked3d) return false;
    v->clicked3d = false;
    return true;
#else
    (void)v;
    return false;
#endif
}

extern "C" void mapPreviewViewSetDrawFlat(MapPreviewView *v, bool drawFlat) {
    if (v != NULL) v->drawFlat = drawFlat;
}

extern "C" void mapPreviewViewSetBaseBeams(MapPreviewView *v, bool on) {
    if (v) v->baseBeams = on;
}

extern "C" void mapPreviewViewSetStartRings(MapPreviewView *v, bool rings) {
    if (v != NULL) v->startRings = rings;
}

extern "C" void mapPreviewViewSetStartsInFocus(MapPreviewView *v, int pointer,
                                               int focus) {
    if (v == NULL) return;
    v->ringPointer = pointer;
    v->ringFocus = focus;
}

extern "C" void mapPreviewViewSetStartLabels(MapPreviewView *v,
                                             const MapPreviewStartLabel *labels,
                                             int count) {
    if (v == NULL) return;
    int most = (int)(sizeof(v->ringLabels) / sizeof(v->ringLabels[0]));
    if (labels == NULL || count < 0) count = 0;
    if (count > most) count = most;
    if (count > 0) memcpy(v->ringLabels, labels, (size_t)count * sizeof(*labels));
    for (int i = 0; i < count; i++) {
        v->ringLabels[i].text[sizeof(v->ringLabels[i].text) - 1] = '\0';
    }
    v->ringLabelCount = count;
}

#if defined(WINBOLO_SCENE3D)
/* Pixels a second a full push of the right stick across turns the 3D
 * camera by, as if dragged that far, and wheel notches a second a full pull
 * of a trigger zooms by. */
#define VIEW3D_PAD_TURN_PX 700.0f
#define VIEW3D_PAD_ZOOM    4.0f
#define VIEW3D_PAD_DEAD    0.15f

static float viewPadAxis(ImGuiKey key) {
    float a = ImGui::GetIO().KeysData[key - ImGuiKey_NamedKey_BEGIN].AnalogValue;
    return a > VIEW3D_PAD_DEAD ? (a - VIEW3D_PAD_DEAD) / (1.0f - VIEW3D_PAD_DEAD) : 0.0f;
}

/* The controller on a 3D picture in the focused window: the right stick
 * turns and tilts the camera and the triggers zoom (right nearer, left back
 * out). Neither is used by the dialogs' own navigation. */
static void viewPad3d(MapPreviewView *v) {
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
        ImGui::GetIO().WantTextInput) {
        return;
    }
    float dt = ImGui::GetIO().DeltaTime;
    if (!(dt > 0.0f)) return;
    if (dt > 0.1f) dt = 0.1f;
    float turnX = viewPadAxis(ImGuiKey_GamepadRStickRight) -
                  viewPadAxis(ImGuiKey_GamepadRStickLeft);
    float turnY = viewPadAxis(ImGuiKey_GamepadRStickDown) -
                  viewPadAxis(ImGuiKey_GamepadRStickUp);
    float zoom = viewPadAxis(ImGuiKey_GamepadR2) - viewPadAxis(ImGuiKey_GamepadL2);
    if (turnX == 0.0f && turnY == 0.0f && zoom == 0.0f) return;
    /* Across turns, as a right drag; up and down tilt, as Page Up and Page
     * Down: up raises the camera towards straight down. */
    mapPreviewCamInput(mapPreview3dCamera(v->view3d),
                       turnX * VIEW3D_PAD_TURN_PX * dt, 0.0f, -turnY, dt, 0,
                       zoom * VIEW3D_PAD_ZOOM * dt);
}

/* The start markers over a 3D picture shown at (x, y, w, h): a ring on
 * each start, in the colours the lobby's start labels use for its holders
 * (yours white, an ally's green, an enemy's red), faint for an open one
 * and half again for one the viewer's team side rejects; a white outline
 * round a ring in focus (mapPreviewViewSetStartsInFocus); and over them the
 * host's labels (mapPreviewViewSetStartLabels), each beside its ring
 * towards the map's edge and out of avoid (left, top, right, bottom on
 * screen: the buttons), as the lobby's flat picture places them. The flat
 * picture has its boats drawn into it. */
static void viewDrawStarts3d(MapPreviewView *v, ImDrawList *dl, float x,
                             float y, float w, float h,
                             const float avoid[4]) {
    if (!v->preview || v->tex3dW < 1 || v->tex3dH < 1) return;
    float kx = w / (float)v->tex3dW, ky = h / (float)v->tex3dH;
    BYTE n = clientMapPreviewGetStartCount(v->preview);
    /* Where each ring was drawn, for its label. */
    bool  drawn[17] = { false };
    float ringX[17], ringY[17], ringR[17];
    for (BYTE i = 1; i <= n && i <= 16; i++) {
        BYTE sx, sy, dir;
        if (!clientMapPreviewGetStart(v->preview, i, &sx, &sy, &dir)) continue;
        float cx, cy, ex, ey;
        if (!mapPreview3dProject(v->view3d, (float)sx + 0.5f, (float)sy + 0.5f,
                                 0.0f, &cx, &cy)) continue;
        /* As big as a square is there, within reason. */
        float r = 5.0f;
        if (mapPreview3dProject(v->view3d, (float)sx + 1.0f, (float)sy + 0.5f,
                                0.0f, &ex, &ey)) {
            float d = sqrtf((ex - cx) * (ex - cx) + (ey - cy) * (ey - cy)) * kx;
            r = d * 0.8f;
            /* A thumbnail keeps its rings small enough to tell apart. */
            float least = w < 200.0f ? 2.5f : 4.0f;
            if (r < least) r = least;
            if (r > 14.0f) r = 14.0f;
        }
        ImVec2 c(x + cx * kx, y + cy * ky);
        if (c.x < x || c.y < y || c.x > x + w || c.y > y + h) continue;
        ImU32 fg = IM_COL32(255, 255, 255, 235);
        int k = (int)i - 1;
        if (k < v->startOwnerCount) {
            switch (v->startOwners[k] & MINIMAP_OWNER_CODE_MASK) {
                case 1:  fg = IM_COL32(255, 255, 255, 235); break;
                case 2:  fg = IM_COL32(120, 230, 120, 235); break;
                case 3:  fg = IM_COL32(235, 90, 90, 235);   break;
                default: fg = IM_COL32(220, 220, 220, 150); break;
            }
            if (v->startOwners[k] & MINIMAP_OWNER_OFFSIDE) {
                fg = (fg & 0x00FFFFFFu) | ((((fg >> 24) & 0xFFu) / 2u) << 24);
            }
        }
        dl->AddCircleFilled(c, r + 1.5f, IM_COL32(0, 0, 0, 140));
        dl->AddCircle(c, r, fg, 0, 2.5f, ImDrawFlags_StrokeLegacy);
        if ((int)i == v->ringPointer || (int)i == v->ringFocus) {
            /* In focus: outlined in white, as the flat picture's dot. */
            dl->AddCircle(c, r + 3.0f, IM_COL32(255, 255, 255, 255), 0, 1.5f,
                          ImDrawFlags_StrokeLegacy);
        }
        drawn[i] = true;
        ringX[i] = c.x;
        ringY[i] = c.y;
        ringR[i] = r + 3.0f;
    }
    if (v->ringLabelCount <= 0) return;
    ImFont *font = ImGui::GetFont();
    float fsz = ImGui::GetFontSize() * 0.85f;
    /* The buttons, from the picture's top left. */
    float avoidHere[4];
    if (avoid != NULL) {
        avoidHere[0] = avoid[0] - x;
        avoidHere[1] = avoid[1] - y;
        avoidHere[2] = avoid[2] - x;
        avoidHere[3] = avoid[3] - y;
    }
    for (int i = 1; i <= v->ringLabelCount && i <= 16; i++) {
        const MapPreviewStartLabel *label = &v->ringLabels[i - 1];
        if (!drawn[i] || label->text[0] == '\0') continue;
        BYTE sx, sy, dir;
        if (!clientMapPreviewGetStart(v->preview, (BYTE)i, &sx, &sy, &dir)) continue;
        /* One square further towards the map's edge, on screen. */
        float tx = ringX[i] - x, ty = ringY[i] - y;
        float ox, oy;
        if ((label->dirX != 0 || label->dirY != 0) &&
            mapPreview3dProject(v->view3d, (float)sx + 0.5f + (float)label->dirX,
                                (float)sy + 0.5f + (float)label->dirY, 0.0f,
                                &ox, &oy)) {
            tx = ox * kx;
            ty = oy * ky;
        }
        ImVec2 ts = font->CalcTextSizeA(fsz, FLT_MAX, 0.0f, label->text);
        float lx = 0.0f, ly = 0.0f;
        mapPreviewStartLabelPlace(ringX[i] - x, ringY[i] - y, tx, ty, ringR[i],
                                  ts.x, ts.y, w, h,
                                  avoid != NULL ? avoidHere : NULL, &lx, &ly);
        ImVec2 tp(x + lx, y + ly);
        dl->AddText(font, fsz, ImVec2(tp.x + 1.0f, tp.y + 1.0f),
                    (ImU32)label->shadow, label->text);
        dl->AddText(font, fsz, tp, (ImU32)label->colour, label->text);
    }
}

/* One of the switch's buttons, in the style of the chooser's maximise
 * button: translucent black over the map so it reads on any ground. With
 * spinR above 0 its caption sits at its left and a spinner that size turns
 * at its right, in the caption's colour. */
static bool viewCornerButton(const char *label, ImVec2 pos, ImVec2 size,
                             const char *tip, bool enabled,
                             float spinR = 0.0f) {
    ImGui::SetCursorScreenPos(pos);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.2f, 0.2f, 0.2f, 0.80f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 0.9f));
    if (spinR > 0.0f) {
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
    }
    if (!enabled) ImGui::BeginDisabled();
    ImGui::SetNextItemAllowOverlap();
    bool pressed = ImGui::Button(label, size);
    if (spinR > 0.0f) {
        ImGui::PopStyleVar();
        ImVec2 bmax = ImGui::GetItemRectMax();
        ImVec2 centre(bmax.x - ImGui::GetStyle().FramePadding.x - spinR,
                      pos.y + size.y * 0.5f);
        imguiDrawSpinningShield(ImGui::GetWindowDrawList(), centre,
                                spinR * 0.80f, spinR,
                                (float)SDL_GetTicks() * 0.004f,
                                ImGui::GetColorU32(ImGuiCol_Text), true);
    }
    if (!enabled) ImGui::EndDisabled();
    if (tip != NULL &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip |
                             ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", tip);
    }
    ImGui::PopStyleColor(3);
    return pressed;
}
#endif

extern "C" bool mapPreviewDrawViewSwitch(float x, float y, float w, float h,
                                         bool topRight, bool canDraw,
                                         bool loading, const char *to3dTip,
                                         const char *to2dTip,
                                         const char *cannotTip) {
#if defined(WINBOLO_SCENE3D)
    if (w < 1.0f || h < 1.0f) return false;
    const bool chosen3d = mapPreviewModeIs3d();
    const bool deviceCan3d = mapPreview3dCanDraw();
    const bool can3d = canDraw && deviceCan3d;
    const char *tip;
    if (!can3d && deviceCan3d && cannotTip != NULL) {
        /* The device draws 3D; the host's own picture is what cannot. */
        tip = cannotTip;
    } else if (!can3d) {
        tip = langGetText(sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_NEXT_START
                              ? STR_MAPPREVIEW_3D_NEXT_START
                              : STR_MAPPREVIEW_3D_NEVER);
    } else {
        tip = chosen3d ? to2dTip : to3dTip;
    }
    const ImVec2 saved = ImGui::GetCursorScreenPos();
    const float pad = 6.0f;
    const float btnH = ImGui::GetFrameHeight();
    float btnW = ImGui::CalcTextSize("3D").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    if (btnW < btnH) btnW = btnH;
    const bool spin = loading && chosen3d && can3d;
    const float spinR = btnH * 0.30f;
    if (spin) btnW += spinR * 2.0f + ImGui::GetStyle().ItemInnerSpacing.x;
    const ImVec2 pos(topRight ? x + w - pad - btnW : x + pad, y + pad);
    bool used = false;
    if (viewCornerButton(chosen3d && can3d ? "2D###viewSwitch" : "3D###viewSwitch",
                         pos, ImVec2(btnW, btnH), tip, can3d,
                         spin ? spinR : 0.0f)) {
        mapPreviewModeSet3d(!chosen3d);
        used = true;
    }
    used |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) ||
            ImGui::IsItemActive();
    ImGui::SetCursorScreenPos(saved);
    return used;
#else
    (void)x; (void)y; (void)w; (void)h; (void)topRight; (void)canDraw;
    (void)loading; (void)to3dTip; (void)to2dTip; (void)cannotTip;
    return false;
#endif
}

extern "C" bool mapPreviewViewDrawControls(MapPreviewView *v, float x, float y,
                                           float w, float h) {
    return mapPreviewViewDrawControlsAt(v, x, y, w, h, false);
}

extern "C" bool mapPreviewViewDrawControlsAt(MapPreviewView *v, float x,
                                             float y, float w, float h,
                                             bool topRight) {
#if defined(WINBOLO_SCENE3D)
    if (w < 1.0f || h < 1.0f) return false;
    bool is3d = v != NULL && v->showing3d;
    if (is3d) {
        viewPad3d(v);
    }
    bool chosen3d = mapPreviewModeIs3d();
    bool can3d = mapPreview3dCanDraw();
    const char *tip;
    if (!can3d) {
        tip = langGetText(sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_NEXT_START
                              ? STR_MAPPREVIEW_3D_NEXT_START
                              : STR_MAPPREVIEW_3D_NEVER);
    } else {
        tip = langGetText(chosen3d ? STR_MAPPREVIEW_TO_2D_TIP
                                   : STR_MAPPREVIEW_TO_3D_TIP);
    }
    ImVec2 saved = ImGui::GetCursorScreenPos();
    float pad = 6.0f;
    float btnH = ImGui::GetFrameHeight();
    ImGui::PushID(v);
    bool used = false;
    /* Captioned with the view it goes to. "2D" and "3D" are read the same
     * in every language the game has. */
    float btnW = ImGui::CalcTextSize("3D").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    if (btnW < btnH) btnW = btnH;
    /* While the 3D picture is being made, and its ground built, the flat
     * one stays up: the button turns a spinner after its caption, the one
     * the WinBolo.net sign-in shows, so it reads as getting ready. It is
     * still the switch, back to flat. */
    bool haveMap = v != NULL && (v->compressedData != NULL || v->filePath != NULL);
    bool loading = mapPreviewShows3dLoading(chosen3d, can3d, haveMap, is3d);
    float spinR = btnH * 0.30f;
    if (loading) btnW += spinR * 2.0f + ImGui::GetStyle().ItemInnerSpacing.x;
    ImVec2 pos(topRight ? x + w - pad - btnW : x + pad, y + pad);
    /* Reset only once there is something to put back. */
    bool showReset = is3d && mapPreview3dCamera(v->view3d)->moved;
    const char *reset = langGetText(STR_MAPPREVIEW_RESET);
    float resetW = ImGui::CalcTextSize(reset).x +
                   ImGui::GetStyle().FramePadding.x * 2.0f;
    float resetX = topRight ? pos.x - 4.0f - resetW : pos.x + btnW + 4.0f;
    if (is3d && v->startRings) {
        /* Under the buttons: the start labels keep out of them. */
        float avoid[4] = { pos.x, pos.y, pos.x + btnW, pos.y + btnH };
        if (showReset) {
            if (resetX < avoid[0]) avoid[0] = resetX;
            if (resetX + resetW > avoid[2]) avoid[2] = resetX + resetW;
        }
        viewDrawStarts3d(v, ImGui::GetWindowDrawList(), x, y, w, h, avoid);
    }
    /* One ID whatever the caption says and whether it spins, so the
     * controller's focus stays on the button as it changes. */
    if (viewCornerButton(chosen3d && can3d ? "2D###previewMode" : "3D###previewMode",
                         pos, ImVec2(btnW, btnH), tip, can3d,
                         loading ? spinR : 0.0f)) {
        mapPreviewModeSet3d(!chosen3d);
        used = true;
    }
    used |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) ||
            ImGui::IsItemActive();
    if (showReset) {
        if (viewCornerButton(reset, ImVec2(resetX, pos.y),
                             ImVec2(resetW, btnH),
                             langGetText(STR_MAPPREVIEW_RESET_TIP), true)) {
            mapPreviewCamReset(mapPreview3dCamera(v->view3d));
            used = true;
        }
        used |= ImGui::IsItemHovered() || ImGui::IsItemActive();
    }
    ImGui::PopID();
    /* Back where the caller left it. No item is added there: one would add
     * a line's spacing under the preview and, in a box sized to fit, a
     * scrollbar that narrows the box it was sized for. */
    ImGui::SetCursorScreenPos(saved);
    return used;
#else
    (void)v; (void)x; (void)y; (void)w; (void)h; (void)topRight;
    return false;
#endif
}
