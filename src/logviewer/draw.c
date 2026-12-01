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
*Filename:      draw.c
*Author:        John Morrison
*Creation Date: 13/12/98
*Last Modified:  2024
*Purpose:
*  System Specific Drawing routines (Uses SDL3)
*********************************************************/

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lv_global.h"
#include "lv_screenlgm.h"
#include "tiles.h"
#include "lv_tilenum.h"
#include "positions.h"
#include "draw.h"
#include "logviewer.h"
#include "lv_region_rect.h"
#include "game_view.h"
#include "imgui/imgui_main_menu.h"
#include "imgui/imgui_dock.h"
#include "lv_dock_fit.h"
#include "lv_hud.h"
#include "lv_team_sprite.h"
#include "lv_team_colour.h"
#include "lv_tank_recolour.h"
#include "lv_item_recolour.h"
#include "lv_tank_bars.h"
#include "lv_tank_pick.h"
#include "lv_event_flash.h"
#include "lv_builder_status.h"
#include "lv_builder_draw.h"
#include "lv_pill_numbers.h"
#include "lv_hitbox.h"
#include "lv_server_check.h"
#include "lv_pillbox.h"
#include "lv_zoom_text.h"
#include "clientmutex.h"
#include "platform/platform_config.h"
#include "../gui/lang.h"
#include "../gui/sdl3/sdl_bmp.h"
#include "../gui/sdl3/sprite_positions.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/skin_source.h"   /* which skin the tank sheets were made from */
#include "../gui/sdl3/map_colours.h"   /* the zoomed-out ground colours */
#include "../gui/sdl3/gfx_settings.h"  /* the simplified view setting */
#include "../gui/sdl3/map_markers.h"   /* the shapes a thing becomes when small */
#include "../gui/sdl3/height_shade.h"  /* hill shading, contours and cliff edges */
#include "blocks.h"                    /* lv_blocksGetHeights */
#include "../third_party/stb/stb_image.h"

/* Must be included after global.h to avoid bool type conflict */
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "../gui/sdl3/gpu_renderer.h"

#define TEAM_IMAGE_SIZE_X (16 * 16)
#define TEAM_IMAGE_SIZE_Y (17 * 16)
#define ITEM_IMAGE_SIZE_X (17 * 16)
#define ITEM_IMAGE_SIZE_Y (17 * 16)

/* SDL3 Renderer and Window */
static SDL_Window *sdlWindow = NULL;
static SDL_Renderer *sdlRenderer = NULL;
static int sdlInitialized = 0;  /* Track if SDL is already initialized */
static bool ownsWindow = TRUE;  /* TRUE in standalone, FALSE when embedded */

/* Sprite Textures (loaded once at startup) */
static SDL_Texture *textureTiles = NULL;
/* The grey status shapes the HUD panel colours by team; see buildHudShapes. */
static SDL_Texture *textureHudShapes = NULL;
/* The game's background picture (data/background.bmp), for the Tank panel's
 * gauges. Loaded the first time it is asked for; tried once. */
static SDL_Texture *textureStatusBackground = NULL;
static bool statusBackgroundTried = false;
static SDL_Texture *textureTanks = NULL;
static SDL_Texture *textureBoats = NULL;
static SDL_Texture *textureItems = NULL;

/* The skin's own tanks, when the active skin draws them: the self, ally and
 * enemy groups and the same on a boat, 16 facings each, cut from the tile
 * sheet (lvKeepSkinTankCells). NULL when the skin draws none, and then
 * textureTanks / textureBoats are data/tanks.bmp and data/boats.bmp. The
 * team rows are made from these (lv_tank_recolour.h). */
static SDL_Surface *s_skinTankCells = NULL;
/* The skin's own pillboxes and bases, the same way: the good row then the
 * evil row, the pillbox at each armour level then the base
 * (lv_item_recolour.h), cut from the tile sheet (lvKeepSkinItemCells).
 * NULL when the skin draws neither, and then textureItems is data/items.bmp
 * as it is. s_skinItemPills / s_skinItemBases say which of the two the skin
 * draws. */
static SDL_Surface *s_skinItemCells = NULL;
static bool s_skinItemPills = false;
static bool s_skinItemBases = false;
/* What the tank and item sheets were last made for: the skin
 * (skinSourceSerial, 0 for none) and the palette (mapColourPaletteKey).
 * Either changing makes them again (lvDrawCheckTeamSheets). The skin is
 * also what the tile atlas was built from, with the Tile Detail in
 * s_atlasTileDetail; a change of either builds the atlas again, and
 * s_atlasGeneration counts the builds for the 3D view's copy of the sheet
 * (lv_drawTilesGeneration). */
static uint64_t s_tankSheetSkinSerial = 0;
static uint64_t s_tankSheetPaletteKey = 0;
static GfxTileDetail s_atlasTileDetail = GFX_TILE_DETAIL_CLASSIC;
static unsigned int  s_atlasGeneration = 0;

/* Render Target (back buffer equivalent) */
static SDL_Texture *textureTarget = NULL;
static int targetWidth = 0;
static int targetHeight = 0;

/* The font the scenario region names are drawn into the target with. */
static TTF_Font *labelFont = NULL;

/* Tank names. The render target is 1x pixel art that the blit magnifies, so a
 * name drawn into it would come out blocky above 1x and smeared below. Instead
 * lv_drawTanks records each name and where it goes in target pixels, and the
 * names are drawn over the blit at the blit's scale: by lvDrawBlitTargetToWindow
 * here, by the host through lvEmbedTankLabel when embedded, and by a GIF
 * export over the frame it has drawn the target into (lv_drawTankLabelsOver).
 * The list is rebuilt only when the target is, so it always describes what
 * the target holds. The rasterized names are kept per use (LvTankLabelUse):
 * the screen's and a GIF export's, because an export draws at its own scale
 * (held to 2x) in the middle of a screen frame, and one cache for both would
 * be flushed and the font reopened twice a frame, destroying textures the
 * reel's draw list still points at. */
#define LV_TANK_LABEL_PX      13   /* the game's label face, gFontMsg, at 1x */
#define LV_TANK_LABEL_MIN_PX  8    /* below this the name cannot be read */
#define LV_TANK_LABEL_GREY    200  /* the game's TANK_LABEL_NAME_GREY */
typedef struct {
    char name[PLAYER_NAME_LEN];
    int  x, y;                     /* top-left, in render-target pixels */
    int  tex[LV_TANK_LABEL_USES];  /* slot in that use's cache, -1 for none;
                                      set by lvDrawTankLabelCount */
} LvTankLabelPos;
/* One rasterized name. Found by name, not by list position, so a name keeps
 * its texture when a tank entering or leaving view shifts the list. */
typedef struct {
    char         name[PLAYER_NAME_LEN];
    SDL_Texture *tex;              /* white; tinted at draw time */
    int          w, h;
} LvTankLabelTex;
/* The names rasterized for one use, at one pixel size. */
typedef struct {
    LvTankLabelTex tex[MAX_TANKS];
    TTF_Font      *font;
    int            fontPx;
} LvTankLabelCache;
static LvTankLabelPos   s_tankLabelPos[MAX_TANKS];
static int              s_tankLabelCount = 0;
static LvTankLabelCache s_tankLabelCache[LV_TANK_LABEL_USES];

/* The bars over the tanks (lv_tank_bars.h). Like the names they are drawn
 * over the blit, at the screen's own resolution, from where lv_drawTanks put
 * each tank's picture in the target. */
typedef struct {
    int  x, y;                     /* the picture's top-left, in render-target pixels */
    BYTE slot;                     /* the player's slot */
} LvTankBarPos;
static LvTankBarPos s_tankBarPos[MAX_TANKS];
static int          s_tankBarCount = 0;
static bool         s_tankBars = FALSE;
/* The builder markers over the tanks (lv_builder_status.h), at the same
   places. */
static bool         s_builderStatus = FALSE;
/* The number of each pillbox on the map (lv_pill_numbers.h). On until set. */
static bool         s_pillNumbers = TRUE;
/* The number of each base on the map, drawn as the pillbox numbers are.
   Off until set. */
static bool         s_baseNumbers = FALSE;
/* The hit areas (lv_hitbox.h). Off until set. Like the bars they are drawn
   over the blit, from places lv_drawTanks and lv_drawLGMs note in
   render-target pixels. */
static bool         s_hitBoxes = FALSE;
/* A tank's hit area goes round his place, the one shells are tested against
   (tankShellInHitZone): the middle of the art pixel the recording holds.
   The game draws the tank's picture centred on the same pixel, so the
   place is the picture's top left in s_tankBarPos and
   lvHitboxTankCentreInPicture art pixels on each axis. */
/* A builder out of his tank: his place, the top left of his square, and the
   3 by 3 squares round his that stop the open-ground test
   (lvHitboxBuilderCaught). */
typedef struct {
    double   bx, by;               /* his place, world units from his square's top left */
    float    sqX, sqY;             /* his square's top left, render-target pixels */
    unsigned solid;
} LvHitLgmPos;
static LvHitLgmPos  s_hitLgmPos[MAX_TANKS];
static int          s_hitLgmCount = 0;
/* The zoom factor the places were noted at: target pixels per art pixel. */
static BYTE         s_hitZoom = 1;
/* The centre of each explosion lv_drawShells drew, in render-target
   pixels, for the pulsing dot (lvHitboxBlastCentreInPicture). Noted only
   while hit boxes are on, and only on the step the explosion is new
   (lv_screenNewBlasts). */
#define LV_HIT_BLAST_MAX 256
static SDL_FPoint   s_hitBlast[LV_HIT_BLAST_MAX];
static int          s_hitBlastCount = 0;
static BYTE         s_hitBlastZoom = 1;
/* The last blit of the map into the window: the slice of the target it took
 * and where it went, in framebuffer pixels. A click on the map is matched
 * against the tanks with these (lv_drawTankAtPoint). */
static SDL_FRect    s_blitSrc, s_blitDst;
static bool         s_blitKnown = FALSE;

/* Used for storing time */
static uint32_t g_dwFrameTotal = 0;

/* Stepped zoom table. Up to 1.0 the values are the map editor's
 * (mapeditor.c); above it the viewer has its own, with 1.5 between 1.0
 * and 2.0, and stops at 16.0 (1600%), where one art pixel is 16 points:
 * close enough to see the single-pixel marks of Hit Boxes.
 * Below 1.0 the texture target grows so we can show more tiles, then
 * the blit scales it down; at and above 1.0 the texture target stays
 * sized to the visible tile count and the blit scales it up.
 * At 1.5 a map square is 24 points, so the pixels of the art are 1 and 2
 * pixels of the display in turn: sharp, but not all the same width.
 * ZOOM_STEP_1X is the place of 1.0 in the table. */
static const float g_zoomSteps[] = { LV_ZOOM_STEP_LIST };
#define ZOOM_STEP_COUNT ((int)(sizeof(g_zoomSteps) / sizeof(g_zoomSteps[0])))
#define ZOOM_STEP_1X    5

static int   g_zoomStepIndex = ZOOM_STEP_1X;
static float g_zoomLevel     = 1.0f;

/* Whether the last frame drew map colours instead of tile sprites. The
 * per-square cache below keys on the tile number alone, so a square whose
 * tile has not changed is left alone - which would leave half the map in the
 * old style when the answer flips. A zoom change already asks for a full
 * redraw; this covers any other way the answer can change. */
static bool  g_lastSimple    = false;

/* The simplified view. Tiles are drawn at their native 16 px into the render
 * target and the blit downscales the lot, so below 1x a square lands on the
 * window as eight to fourteen pixels and the sprite in it is a smudge: the
 * ground goes to one map colour a square and the things standing on it to
 * marker shapes. The setting is the game's, out of the prefs document both
 * apps share (loadPreferences).
 *
 * Asked here by the ground pass and the tank pass alike, so the two cannot
 * end up in different styles on the same frame. */
static bool lvSimpleView(void) {
    return gfxGetSimplifiedZoomOut() && g_zoomLevel < 1.0f;
}

/* A pillbox or base met during the ground pass, held back so its marker goes
 * on after the ground: a marker runs a little past its square, and the next
 * square's fill would clip it. The map holds at most MAX_PILLS + MAX_BASES of
 * them and the viewport shows a window onto that, so the list cannot fill -
 * but it is flushed and restarted if it ever does rather than trusted. */
typedef struct {
    int        mx, my;
    bool       isBase;
    SDL_FColor colour;
} LvItemMarker;

#define LV_ITEM_MARKER_MAX 32

/* The blend mode belongs here rather than at the call sites: a marker's
 * outline layer is translucent, and drawn without it the outline comes out
 * opaque black and the markers gain a hard border. map_markers.h asks a
 * caller drawing a run of markers to set it once round the lot, and this is
 * that caller - both the overflow flush inside the ground pass and the batch
 * after it come through here, so neither can be the one that forgets. */
static void lvDrawItemMarkers(const LvItemMarker *hits, int count,
                              BYTE zoomFactor) {
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    int i;

    if (count <= 0) return;
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    for (i = 0; i < count; i++) {
        float side = (float)(zoomFactor * TILE_SIZE_X);
        float cx = (float)(zoomFactor * (hits[i].mx * TILE_SIZE_X)) + side / 2.0f;
        float cy = (float)(zoomFactor * (hits[i].my * TILE_SIZE_Y)) + side / 2.0f;
        /* The same fractions of a square the overview uses, so an item is the
           same size relative to its square in both. */
        if (hits[i].isBase) {
            mapMarkerBase(sdlRenderer, cx, cy,
                          SDL_max(2.5f, side * 0.42f), hits[i].colour);
        } else {
            mapMarkerPill(sdlRenderer, cx, cy,
                          SDL_max(2.0f, side * 0.36f), hits[i].colour);
        }
    }
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
}

/* --- Scenario map markers ---------------------------------------------
 * The game draws these through scnMarkerDraw (src/gui/sdl3/scenario_marker.c),
 * whose header brings in the game's screentank.h; its screenTanks is not the
 * viewer's, so no viewer file can include it. This is the same drawing, with
 * the same numbers, over the same palette. A change to how the game's marker
 * looks is a change here too. */

/* The scenario palette, from scenario_panel_draw.cpp. Declared here rather
   than through scenario_panel_draw.h: that header's timer needs the game's
   global.h, and lv_global.h shares its include guard, so in this file the
   game's one is never read. */
bool scnPanelColourRGBA(uint8_t index, uint8_t *r, uint8_t *g, uint8_t *b,
                        uint8_t *a);

/* How much of the colour shows at the bottom and the top of a breath, and one
   breath in milliseconds. */
#define LV_SCN_MARKER_ALPHA_LOW  0.45f
#define LV_SCN_MARKER_ALPHA_HIGH 0.95f
#define LV_SCN_MARKER_BREATH_MS  1600.0f

/* The outline's thickness, and the pointer's height, width and gap above the
   square, as fractions of a map square. */
#define LV_SCN_MARKER_STROKE    0.10f
#define LV_SCN_MARKER_POINT_H   0.38f
#define LV_SCN_MARKER_POINT_W   0.30f
#define LV_SCN_MARKER_POINT_GAP 0.12f

void lv_drawScnMarker(SDL_Renderer *renderer, BYTE colour,
                      float cx, float cy, float tileW, float tileH,
                      uint32_t nowMs) {
    uint8_t r = 0, g = 0, b = 0, a = 0;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    float phase, breath, halfW, halfH, stroke, height, halfPoint, tipY;
    Uint8 ca;
    int steps, rows, i;

    if (renderer == NULL || tileW <= 0.0f || tileH <= 0.0f) return;
    if (!scnPanelColourRGBA(colour, &r, &g, &b, &a)) return;

    /* A cosine, so the turn at each end breathes rather than ticks. */
    phase  = fmodf((float)nowMs, LV_SCN_MARKER_BREATH_MS) /
             LV_SCN_MARKER_BREATH_MS;
    breath = 0.5f - 0.5f * cosf(phase * 6.2831853f);
    ca = (Uint8)((float)a * (LV_SCN_MARKER_ALPHA_LOW +
                 (LV_SCN_MARKER_ALPHA_HIGH - LV_SCN_MARKER_ALPHA_LOW) * breath));

    SDL_GetRenderDrawBlendMode(renderer, &oldBlend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, r, g, b, ca);

    /* The outline, as nested one-pixel rects: SDL has no stroke width. */
    halfW  = tileW * 0.5f;
    halfH  = tileH * 0.5f;
    stroke = tileH * LV_SCN_MARKER_STROKE;
    steps  = (int)(stroke + 0.5f);
    if (steps < 1) steps = 1;
    for (i = 0; i < steps; i++) {
        SDL_FRect rect;
        rect.x = cx - halfW + (float)i;
        rect.y = cy - halfH + (float)i;
        rect.w = tileW - (float)(2 * i);
        rect.h = tileH - (float)(2 * i);
        if (rect.w <= 0.0f || rect.h <= 0.0f) break;
        SDL_RenderRect(renderer, &rect);
    }

    /* The pointer above it, tip down, filled a row at a time. */
    height    = tileH * LV_SCN_MARKER_POINT_H;
    halfPoint = tileW * LV_SCN_MARKER_POINT_W * 0.5f;
    tipY      = cy - halfH - tileH * LV_SCN_MARKER_POINT_GAP;
    rows      = (int)(height + 0.5f);
    if (rows < 1) rows = 1;
    for (i = 0; i < rows; i++) {
        float t = (float)i / (float)rows;
        float w = halfPoint * (1.0f - t);
        float y = tipY - height + (float)i;
        SDL_RenderLine(renderer, cx - w, y, cx + w, y);
    }

    SDL_SetRenderDrawBlendMode(renderer, oldBlend);
}

/* --- Declared regions -------------------------------------------------
 * The regions a recording's scripts.json declares, outlined with their names
 * while Options -> Regions is on. The colour and stroke are in
 * lv_region_rect.h, beside the placement both views share. */

SDL_Texture *lv_drawRegionName(SDL_Renderer *renderer, TTF_Font *font,
                               const char *name, int *outW, int *outH) {
    SDL_Color colour = { LV_REGION_COLOUR_R, LV_REGION_COLOUR_G,
                         LV_REGION_COLOUR_B, 255 };
    SDL_Surface *surface;
    SDL_Texture *texture;

    if (outW != NULL) *outW = 0;
    if (outH != NULL) *outH = 0;
    if (renderer == NULL || font == NULL || name == NULL || name[0] == '\0') {
        return NULL;
    }
    surface = TTF_RenderText_Blended(font, name, 0, colour);
    if (surface == NULL) return NULL;
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (texture != NULL) {
        if (outW != NULL) *outW = surface->w;
        if (outH != NULL) *outH = surface->h;
    }
    SDL_DestroySurface(surface);
    return texture;
}

void lv_drawRegion(SDL_Renderer *renderer, float x, float y, float w, float h,
                   float tileH, SDL_Texture *name, int nameW, int nameH) {
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    int steps, i;

    if (renderer == NULL || w <= 0.0f || h <= 0.0f) return;

    /* The outline, as nested one-pixel rects inside the region's squares:
       SDL has no stroke width. */
    steps = (int)(tileH * LV_REGION_STROKE + 0.5f);
    if (steps < 1) steps = 1;
    SDL_GetRenderDrawBlendMode(renderer, &oldBlend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, LV_REGION_COLOUR_R, LV_REGION_COLOUR_G,
                           LV_REGION_COLOUR_B, 255);
    for (i = 0; i < steps; i++) {
        SDL_FRect rect;
        rect.x = x + (float)i;
        rect.y = y + (float)i;
        rect.w = w - (float)(2 * i);
        rect.h = h - (float)(2 * i);
        if (rect.w <= 0.0f || rect.h <= 0.0f) break;
        SDL_RenderRect(renderer, &rect);
    }

    /* The name just inside the corner, on a dark box so it reads over any
       ground. A long name runs past a narrow region rather than being cut to
       nothing; the view's own edge is what clips it. */
    if (name != NULL && nameW > 0 && nameH > 0) {
        SDL_FRect back, dst;
        dst.x = x + (float)steps + 1.0f;
        dst.y = y + (float)steps;
        dst.w = (float)nameW;
        dst.h = (float)nameH;
        back.x = dst.x - 1.0f;
        back.y = dst.y;
        back.w = dst.w + 2.0f;
        back.h = dst.h;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, LV_REGION_LABEL_BACK);
        SDL_RenderFillRect(renderer, &back);
        SDL_RenderTexture(renderer, name, NULL, &dst);
    }
    SDL_SetRenderDrawBlendMode(renderer, oldBlend);
}

/* Embed mode: a host that already owns an ImGui frame draws the world
 * texture itself, so the two framebuffer blits must not run, the viewer's
 * menu bar does not exist, and the tile grid sizes against the host's
 * image rect instead of the window. */
static int g_embedded   = 0;
static int g_embedViewW = 0;
static int g_embedViewH = 0;


/* Last drawn map positions for dirty rect optimization.
 * Sized for the maximum map size (255 tiles in each direction). */
int lv_drawLast[256][256];

/* Access team colours and useTeamColours through LogViewerState */

/* Function prototypes */
BYTE lv_screenGetPillTeam(BYTE x, BYTE y, BYTE *pillHealth);
BYTE lv_screenGetBaseTeam(BYTE x, BYTE y);
extern void lv_windowNeedRedraw(void);

BYTE lv_windowGetZoomFactor(void) { return 1; }

void lv_drawDirtyScreen(void) {
    int count, count2;
    for (count = 0; count < 256; count++) {
        for (count2 = 0; count2 < 256; count2++) {
            lv_drawLast[count][count2] = 10000;
        }
    }
}

float lv_drawGetZoomLevel(void) {
    return g_zoomLevel;
}

void lv_drawSetEmbedded(int enabled) {
    g_embedded = enabled ? 1 : 0;
}

void lv_drawSetEmbedViewport(int w, int h) {
    g_embedViewW = w;
    g_embedViewH = h;
}

void lv_drawGetGameTargetSize(int *outW, int *outH) {
    if (outW != NULL) *outW = targetWidth;
    if (outH != NULL) *outH = targetHeight;
}

/* Vertical offset the game area starts at inside the viewer's own window.
 * Embedded there is no viewer menu bar, and lv_imgui_get_menu_bar_height()
 * would read — and permanently cache — the host's frame height instead.
 *
 * Floored to a whole pixel: ImGui derives the height from the font size and
 * frame padding, so off macOS (where the native NSMenu makes it 0) it lands
 * on fractions. The blit origin has to be an integer or every pixel of the
 * world sits on a half-texel and gets resampled. Floor rather than round so
 * this matches the (int) casts the window-sizing paths in logviewer.c and
 * lv_drawApplyZoomStep already apply to the same number. */
static float lvDrawMenuBarOffset(void) {
    if (g_embedded) return 0.0f;
    return SDL_floorf(lv_imgui_get_menu_bar_height());
}

/* Renderer pixels per window point.
 *
 * The window carries SDL_WINDOW_HIGH_PIXEL_DENSITY, so on a Retina display the
 * framebuffer is larger than the window's point size. Everything that reasons
 * in points stays in points — the tile-count fit against the window, the zoom
 * anchor, the mouse-to-texture conversions — and only what is painted straight
 * to the framebuffer scales by this. Embedded, the host owns the window and
 * does its own blitting, so nothing here should scale. */
static float lvDrawPixelScale(void) {
    float d;
    if (g_embedded || sdlWindow == NULL) return 1.0f;
    d = SDL_GetWindowPixelDensity(sdlWindow);
    return (d > 0.0f) ? d : 1.0f;
}

bool lv_drawGetMapBlit(float src[4], float dst[4], float *pxScale) {
    LogViewerState *lv = lv_screenGetState();
    if (g_embedded || !s_blitKnown || lv == NULL || lv->gameView) {
        return FALSE;
    }
    if (src != NULL) {
        src[0] = s_blitSrc.x;
        src[1] = s_blitSrc.y;
        src[2] = s_blitSrc.w;
        src[3] = s_blitSrc.h;
    }
    if (dst != NULL) {
        dst[0] = s_blitDst.x;
        dst[1] = s_blitDst.y;
        dst[2] = s_blitDst.w;
        dst[3] = s_blitDst.h;
    }
    if (pxScale != NULL) {
        *pxScale = lvDrawPixelScale();
    }
    return TRUE;
}

/* The zoom of the map as a percentage, 100 for the game's own size: one map
 * square on 16 points of the window (lv_zoom_text.h). It is worked out from
 * the size a square is really drawn at, in pixels of the display, so it is
 * right on a dense display too, and in the game view, whose whole number of
 * times is cut to what a full screen window has room for. */
float lv_drawZoomPercent(void) {
    LogViewerState *lv = lv_screenGetState();
    if (lv != NULL && lv->gameView) {
        float d = (sdlWindow != NULL) ? SDL_GetWindowPixelDensity(sdlWindow) : 1.0f;
        int px = lv_drawGameViewPixelZoom();
        if (px > 0) {
            return lvZoomPercent((float)(TILE_SIZE_X * px), (d > 0.0f) ? d : 1.0f);
        }
    }
    {
        float pxScale = lvDrawPixelScale();
        float squarePx = (float)(lv_windowGetZoomFactor() * TILE_SIZE_X) * g_zoomLevel * pxScale;
        return lvZoomPercent(squarePx, pxScale);
    }
}

static void lvDrawTankLabelsOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawTankBarsOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawTankMarkOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawBaseMarkOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawBuilderStatusOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawEventFlashOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawPingsOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawPillNumbersOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawBaseNumbersOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawHitBoxesOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawShellsOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawHitDotsOverBlit(const SDL_FRect *src, const SDL_FRect *dst);
static void lvDrawServerCheckOverBlit(const SDL_FRect *src, const SDL_FRect *dst);

static void lvDrawSpriteSheetsNearest(void) {
    if (textureTiles) SDL_SetTextureScaleMode(textureTiles, SDL_SCALEMODE_NEAREST);
    if (textureTanks) SDL_SetTextureScaleMode(textureTanks, SDL_SCALEMODE_NEAREST);
    if (textureBoats) SDL_SetTextureScaleMode(textureBoats, SDL_SCALEMODE_NEAREST);
    if (textureItems) SDL_SetTextureScaleMode(textureItems, SDL_SCALEMODE_NEAREST);
}

/* Paint the world render target into the viewer's own window.
 *
 * Sampling: at zoom >= 1 the blit is a whole-number magnification of pixel
 * art, so NEAREST keeps the tile edges hard. The target is created without a
 * scale mode and SDL3's renderer default is LINEAR, which is what smeared
 * every zoom step. Below 1x the blit is a downscale at a non-integer ratio
 * (0.75x is 1.33:1) where NEAREST drifts the per-tile sampling phase and
 * makes identical grass tiles look different across the map, so LINEAR's 2x2
 * average is the right filter there. map_preview_view.cpp splits the same way
 * for the same reason.
 *
 * Set per blit, not once at creation: the target is recreated on resize
 * (lv_drawResizeTarget) and the correct mode depends on the current zoom. */
static void lvDrawBlitTargetToWindow(void) {
    LogViewerState *lv = lv_screenGetState();
    BYTE zoomFactor = lv_windowGetZoomFactor();
    float pxScale = lvDrawPixelScale();
    /* The magnification actually applied to the framebuffer. The user picks
     * g_zoomLevel against a window measured in points; the density folds in on
     * top so the world keeps its physical size and gains pixels instead of
     * being stretched by the compositor. */
    float blitZoom = g_zoomLevel * pxScale;
    SDL_FRect srcRect, dstRect;

    /* Sub-tile pan: the texture target is sized (sizeX+1, sizeY+1) tiles and
     * gets painted with a 1-tile margin on every edge. The srcRect picks the
     * visible (sizeX, sizeY)-tile slice starting at the sub-pixel offset, so
     * the leading edge reveals the margin instead of empty pixels. */
    srcRect.x = (float)lv->subPxX;
    srcRect.y = (float)lv->subPxY;
    srcRect.w = (float)(lv_screenGetSizeX() * TILE_SIZE_X);
    srcRect.h = (float)(lv_screenGetSizeY() * TILE_SIZE_Y);

    /* SDL expects client-area coordinates (0,0), not screen coordinates, and
     * the menu bar offset leaves the top strip to ImGui — which renders its own
     * geometry at the framebuffer scale, so that offset converts to pixels too.
     * Floored after scaling: the origin has to be a whole pixel or every pixel
     * of the world sits on a half-texel. The texture target stays at native
     * (1x) tile resolution. */
    dstRect.x = 0.0f;
    dstRect.y = SDL_floorf(lvDrawMenuBarOffset() * pxScale);
    if (!g_embedded) {
        /* The standalone viewer's left and top sidebars push the map in from
         * the window's corner; the right and bottom ones only bound it. Each
         * offset is floored on its own so the map's corner is the pixel the
         * sidebar's edge is drawn at. */
        int dockL = 0, dockT = 0;
        /* A sidebar whose unused part is clear takes nothing: the map goes
         * under it. */
        lv_imgui_dock_map_margins(&dockL, &dockT, NULL, NULL);
        dstRect.x += SDL_floorf((float)dockL * pxScale);
        dstRect.y += SDL_floorf((float)dockT * pxScale);
    }
    dstRect.w = (float)(zoomFactor * lv_screenGetSizeX() * TILE_SIZE_X) * blitZoom;
    dstRect.h = (float)(zoomFactor * lv_screenGetSizeY() * TILE_SIZE_Y) * blitZoom;

    SDL_SetTextureScaleMode(textureTarget,
                            (blitZoom >= 1.0f) ? SDL_SCALEMODE_NEAREST
                                               : SDL_SCALEMODE_LINEAR);
    SDL_RenderTexture(sdlRenderer, textureTarget, &srcRect, &dstRect);
    s_blitKnown = !lv->gameView;
    if (!lv->gameView) {
        s_blitSrc = srcRect;
        s_blitDst = dstRect;
        /* The pillbox numbers before everything else: they belong to the
           map, and all that moves over it goes over them. */
        lvDrawPillNumbersOverBlit(&srcRect, &dstRect);
        lvDrawBaseNumbersOverBlit(&srcRect, &dstRect);
        /* The flying shells, at the zoom the map shows at, as the game
           draws them (lv_drawShells). */
        lvDrawShellsOverBlit(&srcRect, &dstRect);
        /* The map pings first: the tank names, the bars and the ring of an
           event go over them. */
        lvDrawPingsOverBlit(&srcRect, &dstRect);
        lvDrawBaseMarkOverBlit(&srcRect, &dstRect);
        lvDrawTankMarkOverBlit(&srcRect, &dstRect);
        /* Under the bars and the names: thin lines that should not hide
           them. */
        lvDrawHitBoxesOverBlit(&srcRect, &dstRect);
        lvDrawHitDotsOverBlit(&srcRect, &dstRect);
        lvDrawServerCheckOverBlit(&srcRect, &dstRect);
        /* The bars first, so a name is never under one. */
        lvDrawTankBarsOverBlit(&srcRect, &dstRect);
        lvDrawBuilderStatusOverBlit(&srcRect, &dstRect);
        lvDrawTankLabelsOverBlit(&srcRect, &dstRect);
        /* Last, so nothing on the map hides it. */
        lvDrawEventFlashOverBlit(&srcRect, &dstRect);
    }
}

/* Apply a stepped zoom change with the map tile under (mouseScreenX,
 * mouseScreenY) anchored — that tile stays under the cursor. The screen
 * coordinates are in window pixels (the same space SDL events report),
 * so we subtract the ImGui menu bar height to reach the game area. */
static void lv_drawApplyZoomStep(int newStepIndex, int mouseScreenX, int mouseScreenY) {
    float oldZoom, newZoom;
    int   windowW = 0, windowH = 0, gameH;
    int   menuH;
    BYTE  oldOffX = 0, oldOffY = 0;
    int   curTilesX, curTilesY;
    float gx, gy;
    float oldEffective, newEffective;
    float anchorTileX, anchorTileY;
    int   newTilesX, newTilesY;
    int   maxOffX, maxOffY, newOffX, newOffY;
    float newOffXf, newOffYf;
    BYTE  zf;
    float maxGx, maxGy;
    int   curTexW, curTexH;
    int   newPxX, newPxY;
    int   mapW = 0;
    int   dockL = 0, dockT = 0, dockR = 0, dockB = 0;
    LvDockMargins dock = { 0, 0, 0, 0 };

    if (newStepIndex < 0) newStepIndex = 0;
    if (newStepIndex >= ZOOM_STEP_COUNT) newStepIndex = ZOOM_STEP_COUNT - 1;
    if (newStepIndex == g_zoomStepIndex) return;

    oldZoom = g_zoomLevel;
    newZoom = g_zoomSteps[newStepIndex];

    if (g_embedded) {
        /* Size against the host's image rect — the window belongs to the
         * host and is far larger than the area the reel occupies. */
        windowW = g_embedViewW;
        windowH = g_embedViewH;
    } else if (sdlWindow != NULL) {
        SDL_GetWindowSize(sdlWindow, &windowW, &windowH);
    }
    if (windowW < 1) windowW = TILE_SIZE_X;
    if (windowH < 1) windowH = TILE_SIZE_Y;
    menuH = (int)lvDrawMenuBarOffset();
    /* The standalone viewer's sidebars take the edges of the window; the map
     * is what they leave, as it is when a sidebar comes in or is resized
     * (lvHostDockSync). The embedded reel has none. */
    if (!g_embedded) lv_imgui_dock_map_margins(&dockL, &dockT, &dockR, &dockB);
    dock.left = dockL;
    dock.top = dockT;
    dock.right = dockR;
    dock.bottom = dockB;
    lvDockMapRect(&dock, windowW, windowH, menuH, NULL, NULL, &mapW, &gameH);

    /* Compute map tile under cursor at the OLD zoom. The blit width is
     * curTilesX * TILE_SIZE_X * oldZoom, and the cursor screen X covers
     * that same range, so each on-screen pixel == 1/oldZoom texture
     * pixels. We clamp to the rendered game extents so the anchor stays
     * within the loaded map even when the cursor sits outside it. */
    zf = lv_windowGetZoomFactor();
    curTilesX = lv_screenGetSizeX();
    curTilesY = lv_screenGetSizeY();
    lv_screenGetOffsets(&oldOffX, &oldOffY);
    int oldSubX = 0, oldSubY = 0;
    lv_screenGetSubOffset(&oldSubX, &oldSubY);

    oldEffective = (float)(zf * TILE_SIZE_X) * oldZoom;
    if (oldEffective <= 0.0f) oldEffective = (float)TILE_SIZE_X;

    gx = (float)(mouseScreenX - dockL);
    gy = (float)(mouseScreenY - dockT) - (float)menuH;
    if (gx < 0.0f) gx = 0.0f;
    if (gy < 0.0f) gy = 0.0f;

    /* Use the actual rendered area (texture target * oldZoom) to clamp. */
    curTexW = targetWidth;
    curTexH = targetHeight;
    if (curTexW < 1) curTexW = curTilesX * TILE_SIZE_X;
    if (curTexH < 1) curTexH = curTilesY * TILE_SIZE_Y;
    maxGx = (float)curTexW * oldZoom;
    maxGy = (float)curTexH * oldZoom;
    if (gx > maxGx) gx = maxGx;
    if (gy > maxGy) gy = maxGy;

    /* Include the current sub-tile pan so the cursor anchors on the same
     * map pixel even when a partial drag is in flight. */
    anchorTileX = (float)oldOffX + (float)oldSubX / (float)TILE_SIZE_X + gx / oldEffective;
    anchorTileY = (float)oldOffY + (float)oldSubY / (float)TILE_SIZE_Y + gy / oldEffective;

    /* Compute new viewport tile count so the blit covers the map's part
     * of the window at the new zoom. A zoom step does not resize the
     * window, so the map runs up to its edges: the last square may go a
     * little way past an edge, or under a sidebar, rather than stop short
     * (one square is 256 points at 1600%). */
    newEffective = (float)(zf * TILE_SIZE_X) * newZoom;
    if (newEffective <= 0.0f) newEffective = (float)TILE_SIZE_X;
    newTilesX = lvFitTilesCover(mapW, newEffective);
    newTilesY = lvFitTilesCover(gameH, newEffective);
    if (newTilesX < 1) newTilesX = 1;
    if (newTilesY < 1) newTilesY = 1;
    if (newTilesX > 255) newTilesX = 255;
    if (newTilesY > 255) newTilesY = 255;

    /* Place the anchor tile back under the cursor at the new zoom. */
    newOffXf = anchorTileX - gx / newEffective;
    newOffYf = anchorTileY - gy / newEffective;
    /* The same start in art pixels, with the part of a square kept, so the
     * point under the cursor stays there to the art pixel. */
    newPxX = lvZoomStartArtPx(anchorTileX, gx, newEffective);
    newPxY = lvZoomStartArtPx(anchorTileY, gy, newEffective);

    maxOffX = 255 - newTilesX;
    maxOffY = 255 - newTilesY;
    if (maxOffX < 0) maxOffX = 0;
    if (maxOffY < 0) maxOffY = 0;
    newOffX = (int)(newOffXf + 0.5f);
    newOffY = (int)(newOffYf + 0.5f);
    if (newOffX < 0) newOffX = 0;
    if (newOffY < 0) newOffY = 0;
    if (newOffX > maxOffX) newOffX = maxOffX;
    if (newOffY > maxOffY) newOffY = maxOffY;

    /* Commit. lv_screenSetSizeX/Y reallocate the screen buffer and call
     * lv_drawResizeRenderTarget(); after that we set the new offset and
     * request a full redraw so the texture target gets repopulated. */
    g_zoomStepIndex = newStepIndex;
    g_zoomLevel = newZoom;
    /* A zoom places the view: the first view of the log is over. */
    lv_screenFirstViewCancel();

    if (newTilesX != curTilesX) lv_screenSetSizeX((BYTE)newTilesX);
    if (newTilesY != curTilesY) lv_screenSetSizeY((BYTE)newTilesY);

    lv_screenSetOffset((BYTE)newOffX, (BYTE)newOffY);
    lv_screenSetSubOffset(0, 0);
    /* Then the start to the art pixel: whole squares and the part of a
     * square, held inside the map (nothing while no log is open, when the
     * whole squares above stand). */
    lv_screenPanToTotalPixels(newPxX, newPxY);
    lv_drawDirtyScreen();
    lv_windowNeedRedraw();
}

/* The zoom step a zoom in stops at, -1 for none, and whether one has been
 * asked for there since the 3D view last took it (lv_drawSetZoomStop). */
static int  g_zoomStop = -1;
static bool g_zoomPast = false;

void lv_drawZoomIn(int mouseScreenX, int mouseScreenY) {
    if (g_zoomStop >= 0 && g_zoomStepIndex >= g_zoomStop) {
        g_zoomPast = true;
        return;
    }
    lv_drawApplyZoomStep(g_zoomStepIndex + 1, mouseScreenX, mouseScreenY);
}

void lv_drawSetZoomStop(int stepIndex) {
    g_zoomStop = stepIndex;
    if (stepIndex < 0) g_zoomPast = false;
}

bool lv_drawTakeZoomPast(void) {
    bool past = g_zoomPast;
    g_zoomPast = false;
    return past;
}

/* The map's whole pixels from its top left corner to the 2D view's, at a
 * zoom of 1. The caller holds the client mutex. */
static void lvDrawViewStartPx(int *pxX, int *pxY) {
    BYTE offX = 0, offY = 0;
    int subX = 0, subY = 0;
    lv_screenGetOffsets(&offX, &offY);
    lv_screenGetSubOffset(&subX, &subY);
    *pxX = (int)offX * TILE_SIZE_X + subX;
    *pxY = (int)offY * TILE_SIZE_Y + subY;
}

bool lv_drawView2dMiddle(float wPts, float hPts, float *mapX, float *mapY,
                         float *squarePts) {
    LogViewerState *lv = lv_screenGetState();
    int pxX = 0, pxY = 0;
    if (lv == NULL || !lv->isLoaded || g_zoomLevel <= 0.0f) return FALSE;
    lvDrawViewStartPx(&pxX, &pxY);
    /* A point of the window's picture of the map is a whole number of
     * points from its corner, which is the start pixel's: each point is
     * 1/zoom map pixels on. */
    if (mapX != NULL) {
        *mapX = ((float)pxX + wPts * 0.5f / g_zoomLevel) / (float)TILE_SIZE_X;
    }
    if (mapY != NULL) {
        *mapY = ((float)pxY + hPts * 0.5f / g_zoomLevel) / (float)TILE_SIZE_Y;
    }
    if (squarePts != NULL) *squarePts = (float)TILE_SIZE_X * g_zoomLevel;
    return TRUE;
}

void lv_drawView2dPut(int stepIndex, float mapX, float mapY, float wPts,
                      float hPts) {
    LogViewerState *lv = lv_screenGetState();
    if (lv == NULL || !lv->isLoaded) return;
    if (stepIndex != g_zoomStepIndex) {
        lv_drawApplyZoomStep(stepIndex, 0, 0);
    }
    lv->centredTank = FALSE;
    lv_screenPanToTotalPixels(
        (int)SDL_floorf(mapX * (float)TILE_SIZE_X - wPts * 0.5f / g_zoomLevel + 0.5f),
        (int)SDL_floorf(mapY * (float)TILE_SIZE_Y - hPts * 0.5f / g_zoomLevel + 0.5f));
    lv_drawDirtyScreen();
    lv_windowNeedRedraw();
    lv->wantScreenUpdate = TRUE;
}

void lv_drawView2dKeep(int kept[4]) {
    LogViewerState *lv = lv_screenGetState();
    kept[0] = g_zoomStepIndex;
    lvDrawViewStartPx(&kept[1], &kept[2]);
    kept[3] = (lv != NULL && lv->centredTank) ? 1 : 0;
}

void lv_drawView2dPutBack(const int kept[4]) {
    LogViewerState *lv = lv_screenGetState();
    if (lv == NULL || !lv->isLoaded) return;
    /* The zoom first, since it sizes the tile grid the place is kept in. */
    if (kept[0] != g_zoomStepIndex) {
        lv_drawApplyZoomStep(kept[0], 0, 0);
    }
    lv_screenPanToTotalPixels(kept[1], kept[2]);
    lv->centredTank = kept[3] != 0;
    if (lv->centredTank) {
        lv_screenFollowCentredTank();
    }
    lv_drawDirtyScreen();
    lv_windowNeedRedraw();
    lv->wantScreenUpdate = TRUE;
}

void lv_drawZoomOut(int mouseScreenX, int mouseScreenY) {
    lv_drawApplyZoomStep(g_zoomStepIndex - 1, mouseScreenX, mouseScreenY);
}

int lv_drawGetZoomStepIndex(void) {
    return g_zoomStepIndex;
}

int lv_drawGetZoomStepCount(void) {
    return ZOOM_STEP_COUNT;
}

float lv_drawGetZoomStepValue(int index) {
    if (index < 0 || index >= ZOOM_STEP_COUNT) return 1.0f;
    return g_zoomSteps[index];
}

void lv_drawSetZoomStep(int stepIndex, int mouseScreenX, int mouseScreenY) {
    /* A zoom in held at the stop, as lv_drawZoomIn holds one. */
    if (g_zoomStop >= 0 && stepIndex > g_zoomStepIndex &&
        g_zoomStepIndex >= g_zoomStop) {
        g_zoomPast = true;
        return;
    }
    lv_drawApplyZoomStep(stepIndex, mouseScreenX, mouseScreenY);
}

/* Set the zoom step and nothing else: no viewport resize, no cursor anchoring,
 * no screen-state writes. The step is a process-wide static, so the embedded
 * reel saves what it found, forces its own, and puts the original back rather
 * than leaving a later full-window session opening at the reel's zoom. The
 * anchored path is the wrong tool for that: it would resize the tile grid to
 * the reel's rect, and at restore time it would also be unsafe — it writes
 * through decoder state the embed has already destroyed. */
void lv_drawSetZoomStepIndexRaw(int index) {
    if (index < 0) index = 0;
    if (index >= ZOOM_STEP_COUNT) index = ZOOM_STEP_COUNT - 1;
    g_zoomStepIndex = index;
    g_zoomLevel = g_zoomSteps[index];
}

/* Build the strip of grey shapes the HUD panel colours by team (lv_hud.h).
 *
 * The status icons in the sheet are pure green or pure red on black, so a
 * team colour cannot be multiplied into them: blue times green is black.
 * Each shape is copied out as grey levels instead, white where the icon is
 * brightest, and the panel multiplies the team colour into that. The cells
 * keep the icons' black background, as the game's panels are black too.
 *
 * Read with SDL_ReadSurfacePixel so the sheet's pixel format does not
 * matter. The sheet is built at scale 1 (see buildTileAtlas). */
static void buildHudShapes(SDL_Renderer *renderer, SDL_Surface *sheet) {
    /* Where each shape is in the sheet, in the order of LV_HUD_SHAPE_*. The
       "hostile" icons are the solid ones; the "own" icons are hollow rings. */
    static const int src[LV_HUD_SHAPE_COUNT][2] = {
        { STATUS_BASE_ALLIEGOOD_X,   STATUS_BASE_ALLIEGOOD_Y   },
        { STATUS_PILLBOX_EVIL_X,     STATUS_PILLBOX_EVIL_Y     },
        { STATUS_PILLBOX_TANKEVIL_X, STATUS_PILLBOX_TANKEVIL_Y },
        { STATUS_PILLBOX_NEUTRAL_X,  STATUS_PILLBOX_NEUTRAL_Y  },
    };
    const int cellW = STATUS_ITEM_SIZE_X + 2 * LV_HUD_SHAPE_PAD;
    const int cellH = STATUS_ITEM_SIZE_Y + 2 * LV_HUD_SHAPE_PAD;

    if (textureHudShapes) {
        SDL_DestroyTexture(textureHudShapes);
        textureHudShapes = NULL;
    }
    SDL_Surface *strip = SDL_CreateSurface(cellW * LV_HUD_SHAPE_COUNT, cellH,
                                           SDL_PIXELFORMAT_RGBA32);
    if (!strip) return;
    SDL_FillSurfaceRect(strip, NULL, SDL_MapSurfaceRGBA(strip, 0, 0, 0, 255));

    for (int n = 0; n < LV_HUD_SHAPE_COUNT; n++) {
        Uint8 r, g, b, a;
        int cellMax = 0;
        /* First the brightest pixel of the icon, then the icon against it. */
        for (int pass = 0; pass < 2; pass++) {
            for (int y = 0; y < STATUS_ITEM_SIZE_Y; y++) {
                for (int x = 0; x < STATUS_ITEM_SIZE_X; x++) {
                    if (!SDL_ReadSurfacePixel(sheet, src[n][0] + x, src[n][1] + y,
                                              &r, &g, &b, &a)) {
                        continue;
                    }
                    if (pass == 0) {
                        int v = r > g ? r : g;
                        if (b > v) v = b;
                        if (v > cellMax) cellMax = v;
                    } else {
                        Uint8 v = lvHudGreyValue(r, g, b, cellMax);
                        SDL_WriteSurfacePixel(strip,
                                              n * cellW + LV_HUD_SHAPE_PAD + x,
                                              LV_HUD_SHAPE_PAD + y, v, v, v, 255);
                    }
                }
            }
        }
    }

    textureHudShapes = SDL_CreateTextureFromSurface(renderer, strip);
    SDL_DestroySurface(strip);
    if (textureHudShapes) {
        SDL_SetTextureBlendMode(textureHudShapes, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(textureHudShapes, SDL_SCALEMODE_NEAREST);
    }
}

/* The groups of s_skinTankCells, a row of 16 facings each: the tanks, then
 * the tanks on a boat, each as self, ally, enemy. */
#define LV_SKIN_TANK_GROUPS 6
static const int kSkinTankGroupFirst[LV_SKIN_TANK_GROUPS] = {
    TANK_SELF_0, TANK_GOOD_0, TANK_EVIL_0,
    TANK_SELFBOAT_0, TANK_GOODBOAT_0, TANK_EVILBOAT_0,
};
static const char *const kSkinTankGroupName[LV_SKIN_TANK_GROUPS] = {
    "tank_self", "tank_good", "tank_evil",
    "tank_selfboat", "tank_goodboat", "tank_evilboat",
};

/* Keep the skin's tanks out of the tile sheet just built, when the skin
 * drew any of them (origin). The sheet holds them as the game's own 2D view
 * has them: the size the skin's art was picked at for the Tile Detail
 * setting, made down to the viewer's 1x, and the facings a rotating skin
 * leaves out already turned. A group the skin does not draw is the
 * built-in art there, which is what the game draws for it too. */
static void lvKeepSkinTankCells(SDL_Surface *sheet, const TileLoaderOrigin *origin) {
    bool any = false;
    int g, f;

    if (s_skinTankCells) {
        SDL_DestroySurface(s_skinTankCells);
        s_skinTankCells = NULL;
    }
    for (g = 0; g < LV_SKIN_TANK_GROUPS && !any; g++) {
        for (f = 0; f < 16 && !any; f++) {
            char name[32];
            SDL_snprintf(name, sizeof(name), "%s_%02d", kSkinTankGroupName[g], f);
            any = tileLoaderOriginFromSkin(origin, name);
        }
    }
    if (!any || sheet == NULL) return;

    s_skinTankCells = SDL_CreateSurface(16 * TILE_SIZE_X, LV_SKIN_TANK_GROUPS * TILE_SIZE_Y,
                                        SDL_PIXELFORMAT_RGBA32);
    if (!s_skinTankCells) return;
    SDL_SetSurfaceBlendMode(sheet, SDL_BLENDMODE_NONE);
    for (g = 0; g < LV_SKIN_TANK_GROUPS; g++) {
        for (f = 0; f < 16; f++) {
            int sx = 0, sy = 0;
            SDL_Rect src, dst;
            if (!spritePositionTankFrame(kSkinTankGroupFirst[g] + f, &sx, &sy)) continue;
            src.x = sx; src.y = sy; src.w = TILE_SIZE_X; src.h = TILE_SIZE_Y;
            dst.x = f * TILE_SIZE_X; dst.y = g * TILE_SIZE_Y; dst.w = TILE_SIZE_X; dst.h = TILE_SIZE_Y;
            SDL_BlitSurface(sheet, &src, s_skinTankCells, &dst);
        }
    }
}

/* The game's tile for a column of the item sheet on a side: the pillbox at
 * that armour level, or the base. */
static int lvSkinItemTile(int col, int side) {
    if (col == LV_ITEM_SKIN_COL_BASE) return (side == LV_ITEM_SIDE_EVIL) ? BASE_EVIL : BASE_GOOD;
    if (side == LV_ITEM_SIDE_EVIL) return lvGameHostilePillTile(col);
    return PILL_GOOD_0 - col;
}

/* Whether the skin drew any picture of the columns first to last. */
static bool lvSkinDrewItems(const TileLoaderOrigin *origin, int first, int last) {
    int col, side;
    for (col = first; col <= last; col++) {
        for (side = LV_ITEM_SIDE_GOOD; side <= LV_ITEM_SIDE_EVIL; side++) {
            char name[32];
            const char *alt = lvItemSkinAltName(col, side);
            if (lvItemSkinName(col, side, name, sizeof(name)) &&
                tileLoaderOriginFromSkin(origin, name)) {
                return true;
            }
            if (alt && tileLoaderOriginFromSkin(origin, alt)) return true;
        }
    }
    return false;
}

/* Keep the skin's pillboxes and bases out of the tile sheet just built,
 * when the skin drew any of them (origin), as lvKeepSkinTankCells keeps
 * its tanks. A picture of the pair the skin leaves out is the built-in art
 * there, which is what the game draws for it too. */
static void lvKeepSkinItemCells(SDL_Surface *sheet, const TileLoaderOrigin *origin) {
    int col, side;

    if (s_skinItemCells) {
        SDL_DestroySurface(s_skinItemCells);
        s_skinItemCells = NULL;
    }
    s_skinItemPills = lvSkinDrewItems(origin, 0, LV_ITEM_PILL_LEVELS - 1);
    s_skinItemBases = lvSkinDrewItems(origin, LV_ITEM_SKIN_COL_BASE, LV_ITEM_SKIN_COL_BASE);
    if ((!s_skinItemPills && !s_skinItemBases) || sheet == NULL) return;

    s_skinItemCells = SDL_CreateSurface(LV_ITEM_SKIN_COLS * TILE_SIZE_X, 2 * TILE_SIZE_Y,
                                        SDL_PIXELFORMAT_RGBA32);
    if (!s_skinItemCells) return;
    SDL_SetSurfaceBlendMode(sheet, SDL_BLENDMODE_NONE);
    for (side = LV_ITEM_SIDE_GOOD; side <= LV_ITEM_SIDE_EVIL; side++) {
        for (col = 0; col < LV_ITEM_SKIN_COLS; col++) {
            int tile = lvSkinItemTile(col, side);
            SDL_Rect src = { mapViewPosX[tile], mapViewPosY[tile], TILE_SIZE_X, TILE_SIZE_Y };
            SDL_Rect dst = { col * TILE_SIZE_X, side * TILE_SIZE_Y, TILE_SIZE_X, TILE_SIZE_Y };
            SDL_BlitSurface(sheet, &src, s_skinItemCells, &dst);
        }
    }
}

/* A tank or boat sheet made from s_skinTankCells: the team rows, then the
 * skin's self, ally and enemy tanks (lv_tank_recolour.h). firstGroup is 0
 * for the tanks and 3 for the tanks on a boat. */
static SDL_Texture *lvMakeSkinTankSheet(SDL_Renderer *renderer, int firstGroup) {
    const int cell = TILE_SIZE_X * TILE_SIZE_Y;
    unsigned char good[16 * TILE_SIZE_X * TILE_SIZE_Y * 4];
    unsigned char evil[16 * TILE_SIZE_X * TILE_SIZE_Y * 4];
    unsigned char out[TILE_SIZE_X * TILE_SIZE_Y * 4];
    SDL_Surface *sheet;
    SDL_Texture *tex;
    float brightness;
    int row, f, y;

    sheet = SDL_CreateSurface(16 * TILE_SIZE_X, LV_TANK_SKIN_SHEET_ROWS * TILE_SIZE_Y,
                              SDL_PIXELFORMAT_RGBA32);
    if (!sheet) return NULL;
    SDL_FillSurfaceRect(sheet, NULL, 0);

    /* The ally and enemy cells one after another, a facing at a time, so the
       marking's brightness is taken over the whole group: every facing is
       then shaded alike. */
    for (f = 0; f < 16; f++) {
        for (y = 0; y < TILE_SIZE_Y; y++) {
            const unsigned char *rowGood = (const unsigned char *)s_skinTankCells->pixels +
                (size_t)((firstGroup + 1) * TILE_SIZE_Y + y) * (size_t)s_skinTankCells->pitch +
                (size_t)f * TILE_SIZE_X * 4;
            const unsigned char *rowEvil = (const unsigned char *)s_skinTankCells->pixels +
                (size_t)((firstGroup + 2) * TILE_SIZE_Y + y) * (size_t)s_skinTankCells->pitch +
                (size_t)f * TILE_SIZE_X * 4;
            SDL_memcpy(good + ((size_t)f * cell + (size_t)y * TILE_SIZE_X) * 4, rowGood, TILE_SIZE_X * 4);
            SDL_memcpy(evil + ((size_t)f * cell + (size_t)y * TILE_SIZE_X) * 4, rowEvil, TILE_SIZE_X * 4);
        }
    }
    brightness = lvTankSideBrightness(good, evil, 16 * cell);

    for (row = 0; row < LV_TEAM_SHEET_ROWS; row++) {
        SDL_FColor c = mapColourTeam(row);
        Uint8 r = (Uint8)SDL_clamp(c.r * 255.0f + 0.5f, 0.0f, 255.0f);
        Uint8 g = (Uint8)SDL_clamp(c.g * 255.0f + 0.5f, 0.0f, 255.0f);
        Uint8 b = (Uint8)SDL_clamp(c.b * 255.0f + 0.5f, 0.0f, 255.0f);
        for (f = 0; f < 16; f++) {
            lvTankRecolourCell(good + (size_t)f * cell * 4, evil + (size_t)f * cell * 4, cell,
                               brightness, r, g, b, out);
            for (y = 0; y < TILE_SIZE_Y; y++) {
                unsigned char *dst = (unsigned char *)sheet->pixels +
                    (size_t)(row * TILE_SIZE_Y + y) * (size_t)sheet->pitch +
                    (size_t)f * TILE_SIZE_X * 4;
                SDL_memcpy(dst, out + (size_t)y * TILE_SIZE_X * 4, TILE_SIZE_X * 4);
            }
        }
    }

    /* The skin's own three, for the reading by alliance. */
    {
        static const int sideRow[3] = {
            LV_TANK_SKIN_ROW_SELF, LV_TANK_SKIN_ROW_GOOD, LV_TANK_SKIN_ROW_EVIL
        };
        int side;
        SDL_SetSurfaceBlendMode(s_skinTankCells, SDL_BLENDMODE_NONE);
        for (side = 0; side < 3; side++) {
            SDL_Rect src = { 0, (firstGroup + side) * TILE_SIZE_Y, 16 * TILE_SIZE_X, TILE_SIZE_Y };
            SDL_Rect dst = { 0, sideRow[side] * TILE_SIZE_Y, 16 * TILE_SIZE_X, TILE_SIZE_Y };
            SDL_BlitSurface(s_skinTankCells, &src, sheet, &dst);
        }
    }

    /* The same edge treatment as a sheet loaded from a BMP. */
    for (row = 0; row < LV_TANK_SKIN_SHEET_ROWS; row++) {
        for (f = 0; f < 16; f++) {
            SDL_Rect slot = { f * TILE_SIZE_X, row * TILE_SIZE_Y, TILE_SIZE_X, TILE_SIZE_Y };
            tileLoaderBleedEdges(sheet, &slot);
        }
    }

    tex = SDL_CreateTextureFromSurface(renderer, sheet);
    SDL_DestroySurface(sheet);
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    }
    return tex;
}

/* The skin's serial, read under its lock: skinSetActive frees the source it
   replaces. */
static uint64_t lvActiveSkinSerial(void) {
    uint64_t serial;
    skinSourceLock();
    serial = skinSourceSerial(skinGetActiveSource());
    skinSourceUnlock();
    return serial;
}

/* Make textureTanks and textureBoats: from the skin's own tanks when the
 * skin draws them (s_skinTankCells), and otherwise data/tanks.bmp and
 * data/boats.bmp, the sheets with a row for each entry of the team
 * palette. */
static void lvLoadTankSheets(SDL_Renderer *renderer) {
    if (textureTanks) { SDL_DestroyTexture(textureTanks); textureTanks = NULL; }
    if (textureBoats) { SDL_DestroyTexture(textureBoats); textureBoats = NULL; }

    if (s_skinTankCells) {
        textureTanks = lvMakeSkinTankSheet(renderer, 0);
        textureBoats = lvMakeSkinTankSheet(renderer, 3);
    }
    if (!textureTanks || !textureBoats) {
        const char *basePath = SDL_GetBasePath();
        char bmpPath[1024];

        if (textureTanks) { SDL_DestroyTexture(textureTanks); textureTanks = NULL; }
        if (textureBoats) { SDL_DestroyTexture(textureBoats); textureBoats = NULL; }
        if (s_skinTankCells) { SDL_DestroySurface(s_skinTankCells); s_skinTankCells = NULL; }
        if (!basePath) basePath = "./";
        SDL_snprintf(bmpPath, sizeof(bmpPath), "%sdata/tanks.bmp", basePath);
        textureTanks = sdlLoadBmpSheetAsTexture(renderer, bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
        SDL_snprintf(bmpPath, sizeof(bmpPath), "%sdata/boats.bmp", basePath);
        textureBoats = sdlLoadBmpSheetAsTexture(renderer, bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
    }
    s_tankSheetPaletteKey = mapColourPaletteKey();
}

typedef char lvItemSkinColumnCheck[(LV_ITEM_SKIN_COL_BASE == LV_ITEMS_COL_BASE) ? 1 : -1];

/* Paint the columns of the item sheet the skin draws (lv_item_recolour.h)
   into sheet, items.bmp as loaded: every row in its palette entry's colour,
   made from the skin's good and evil pictures in s_skinItemCells. */
static void lvPaintSkinItems(SDL_Surface *sheet) {
    const int cell = TILE_SIZE_X * TILE_SIZE_Y;
    /* Static rather than on the stack: 52 KB, and only the render thread
       makes the sheets. */
    static unsigned char good[LV_ITEM_SKIN_COLS * TILE_SIZE_X * TILE_SIZE_Y * 4];
    static unsigned char evil[LV_ITEM_SKIN_COLS * TILE_SIZE_X * TILE_SIZE_Y * 4];
    static unsigned char out[LV_ITEM_SKIN_COLS * TILE_SIZE_X * TILE_SIZE_Y * 4];
    int row, col, y;

    /* Each picture's pixels one after another, a column at a time, so the
       sixteen pillboxes are one run and the base the one after it. */
    for (col = 0; col < LV_ITEM_SKIN_COLS; col++) {
        for (y = 0; y < TILE_SIZE_Y; y++) {
            const unsigned char *rowGood = (const unsigned char *)s_skinItemCells->pixels +
                (size_t)(LV_ITEM_SIDE_GOOD * TILE_SIZE_Y + y) * (size_t)s_skinItemCells->pitch +
                (size_t)col * TILE_SIZE_X * 4;
            const unsigned char *rowEvil = (const unsigned char *)s_skinItemCells->pixels +
                (size_t)(LV_ITEM_SIDE_EVIL * TILE_SIZE_Y + y) * (size_t)s_skinItemCells->pitch +
                (size_t)col * TILE_SIZE_X * 4;
            SDL_memcpy(good + ((size_t)col * cell + (size_t)y * TILE_SIZE_X) * 4, rowGood, TILE_SIZE_X * 4);
            SDL_memcpy(evil + ((size_t)col * cell + (size_t)y * TILE_SIZE_X) * 4, rowEvil, TILE_SIZE_X * 4);
        }
    }

    for (row = 0; row < LV_TEAM_SHEET_ROWS; row++) {
        SDL_FColor c = mapColourTeam(row);
        Uint8 r = (Uint8)SDL_clamp(c.r * 255.0f + 0.5f, 0.0f, 255.0f);
        Uint8 g = (Uint8)SDL_clamp(c.g * 255.0f + 0.5f, 0.0f, 255.0f);
        Uint8 b = (Uint8)SDL_clamp(c.b * 255.0f + 0.5f, 0.0f, 255.0f);
        size_t baseAt = (size_t)LV_ITEM_SKIN_COL_BASE * cell * 4;

        lvItemRecolourGroup(good, evil, LV_ITEM_PILL_LEVELS, cell, r, g, b, out);
        lvItemRecolourGroup(good + baseAt, evil + baseAt, 1, cell, r, g, b, out + baseAt);
        for (col = 0; col < LV_ITEM_SKIN_COLS; col++) {
            SDL_Rect slot = { col * TILE_SIZE_X, row * TILE_SIZE_Y, TILE_SIZE_X, TILE_SIZE_Y };
            if (!lvItemColumnFromSkin(col, s_skinItemPills, s_skinItemBases)) continue;
            for (y = 0; y < TILE_SIZE_Y; y++) {
                unsigned char *dst = (unsigned char *)sheet->pixels +
                    (size_t)(row * TILE_SIZE_Y + y) * (size_t)sheet->pitch +
                    (size_t)col * TILE_SIZE_X * 4;
                SDL_memcpy(dst, out + ((size_t)col * cell + (size_t)y * TILE_SIZE_X) * 4,
                           TILE_SIZE_X * 4);
            }
            /* The same edge treatment as the cells loaded from the BMP. */
            tileLoaderBleedEdges(sheet, &slot);
        }
    }
}

/* Make textureItems: data/items.bmp, the pillboxes and bases with a row for
   each entry of the team palette, with the columns the skin draws its own
   pictures for painted from them (lvPaintSkinItems). */
static void lvLoadItemSheet(SDL_Renderer *renderer) {
    const char *basePath = SDL_GetBasePath();
    char bmpPath[1024];
    SDL_Surface *sheet;

    if (textureItems) { SDL_DestroyTexture(textureItems); textureItems = NULL; }
    if (!basePath) basePath = "./";
    SDL_snprintf(bmpPath, sizeof(bmpPath), "%sdata/items.bmp", basePath);
    if (s_skinItemCells == NULL) {
        textureItems = sdlLoadBmpSheetAsTexture(renderer, bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
        return;
    }

    sheet = sdlLoadBmpSheetSurface(bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
    if (sheet && (sheet->w < LV_ITEM_SKIN_COLS * TILE_SIZE_X ||
                  sheet->h < LV_TEAM_SHEET_ROWS * TILE_SIZE_Y)) {
        SDL_DestroySurface(sheet);
        sheet = NULL;
    }
    if (sheet == NULL) {
        /* No items.bmp of the size it should be: the skin's columns on an
           empty sheet. */
        sheet = SDL_CreateSurface(LV_ITEM_SKIN_COLS * TILE_SIZE_X, LV_TEAM_SHEET_ROWS * TILE_SIZE_Y,
                                  SDL_PIXELFORMAT_RGBA32);
        if (sheet == NULL) return;
        SDL_FillSurfaceRect(sheet, NULL, 0);
    }
    lvPaintSkinItems(sheet);
    textureItems = SDL_CreateTextureFromSurface(renderer, sheet);
    SDL_DestroySurface(sheet);
    if (textureItems) {
        SDL_SetTextureBlendMode(textureItems, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(textureItems, SDL_SCALEMODE_NEAREST);
    }
}

/* Make the sheets the team colours draw from: the tank and boat sheets
   (lvLoadTankSheets) and the item sheet (lvLoadItemSheet). */
static void lvLoadTeamSheets(SDL_Renderer *renderer) {
    lvLoadTankSheets(renderer);
    lvLoadItemSheet(renderer);
}

/* The row of a team sheet a team is drawn from: the row of the colour the
   Team Colours dialog has for the team (lv_screenTeamColour). */
static int lvDrawTeamRow(int team) {
    return lvTeamSheetRow(lv_screenTeamColour(team));
}

/* The flat colour of a team, for the shapes of the simplified view: the
   colour its sprites are in. */
static SDL_FColor lvDrawTeamColour(int team) {
    return mapColourTeam(lv_screenTeamColour(team));
}

/* The colour a panel draws a team in. palette is the team's entry
   (lv_screenTeamColour, or the colour field of a panel's snapshot). It is the
   colour of the map, made lighter where it would be too dark to see on a
   dark panel (lvHudReadableColour); the hue stays. The HUD, Overview and
   Tank panels, the event markers and the ring of an event all use it. */
void lv_drawTeamPanelColour(int palette, float *r, float *g, float *b) {
    SDL_FColor c = mapColourTeam(palette);
    lvHudReadableColour(&c.r, &c.g, &c.b);
    *r = c.r;
    *g = c.g;
    *b = c.b;
}

/* Build the unified tile atlas (SVG/PNG/BMP combined sheet) at scale 1.
 * Returns NULL on failure. The log viewer always uses scale 1 — the
 * blit-time scaling is in the texture target, not the source atlas. */
static SDL_Texture *buildTileAtlas(SDL_Renderer *renderer) {
    TileLoaderOrigin origin;
    /* Read before the build: a skin changed part way through is then made
       again on the next check rather than taken for this one. */
    s_tankSheetSkinSerial = lvActiveSkinSerial();
    s_atlasTileDetail = gfxGetTileDetail();
    s_atlasGeneration++;
    SDL_Surface *sheet = tileLoaderBuildSheetWithOrigin(TILE_SIZE_X, &origin);
    if (!sheet) return NULL;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer, sheet);
    /* While the sheet's pixels are still in hand. Without the strip the HUD
       panel draws its grids with no owned icons, so a failure here is not a
       failure of the setup. The skin's tanks, pillboxes and bases are kept
       for the team sheets (lvLoadTeamSheets), which are made after this. */
    buildHudShapes(renderer, sheet);
    lvKeepSkinTankCells(sheet, &origin);
    lvKeepSkinItemCells(sheet, &origin);
    SDL_DestroySurface(sheet);
    if (!tex) return NULL;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    return tex;
}

/* Whether the active skin or the Tile Detail is not what the tile atlas was
   built for. */
static bool lvAtlasStale(void) {
    return lvActiveSkinSerial() != s_tankSheetSkinSerial ||
           gfxGetTileDetail() != s_atlasTileDetail;
}

unsigned int lv_drawTilesGeneration(void) {
    return s_atlasGeneration;
}

/*********************************************************
*NAME:          lv_drawReloadSkinTiles
*PURPOSE:
*  Rebuild the tile atlas, the HUD shapes made from it and
*  the tank, boat and item sheets (a skin may draw its own
*  tanks, pillboxes and bases) when the active skin or the Tile Detail is not what they
*  were made for: the game's Settings window, opened over the
*  viewer inside WinBolo, can change either. Keeps the old
*  atlas when the new one cannot be built.
*RETURNS:
*  TRUE when the atlas was rebuilt
*********************************************************/
BYTE lv_drawReloadSkinTiles(void) {
    SDL_Texture *tex;
    if (sdlRenderer == NULL || textureTiles == NULL) return FALSE;
    if (!lvAtlasStale()) return FALSE;
    tex = buildTileAtlas(sdlRenderer);
    if (tex == NULL) return FALSE;
    SDL_DestroyTexture(textureTiles);
    textureTiles = tex;
    lvLoadTeamSheets(sdlRenderer);
    lv_drawDirtyScreen();
    return TRUE;
}

/*********************************************************
*NAME:          lv_drawSetupWithHandles
*PURPOSE:
*  Sets up drawing using externally-provided window/renderer
*  (embedded mode). Does NOT create SDL window/renderer.
*  Loads textures, render target, and font.
*RETURNS:
*  TRUE on success, FALSE on failure
*********************************************************/
BYTE lv_drawSetupWithHandles(SDL_Window *window, SDL_Renderer *renderer) {
    lv_drawDirtyScreen();

    sdlWindow = window;
    sdlRenderer = renderer;
    ownsWindow = FALSE;

    /* +1 tile of margin in each dimension. The blit clips the margin
     * with a srcRect so the visible window is sizeX*TILE_SIZE_X by
     * sizeY*TILE_SIZE_Y; the margin only fills in the leading-edge
     * pixels revealed by sub-tile scrolling. */
    targetWidth  = (lv_screenGetSizeX() + 1) * TILE_SIZE_X;
    targetHeight = (lv_screenGetSizeY() + 1) * TILE_SIZE_Y;
    textureTarget = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                      SDL_TEXTUREACCESS_TARGET, targetWidth, targetHeight);
    if (!textureTarget) {
        return FALSE;
    }
    /* Tile background uses the unified atlas (SVG/PNG with skin.bmp
     * fallback) shared with the game and map editor. Tank, boat, and
     * pill/base sprites are drawn from sheets of their own because they
     * use the 17-row team-colour palette (lv_team_colour.h), which the
     * unified atlas does not provide: the BMPs, or for the tanks, boats,
     * pillboxes and bases of a skin that draws its own, sheets made from
     * the atlas's (lvLoadTeamSheets). The tile positions first: the
     * skin's pillboxes and bases are cut out of the atlas at them. */
    mapViewInit();
    textureTiles = buildTileAtlas(sdlRenderer);
    lvLoadTeamSheets(sdlRenderer);

    if (!textureTiles || !textureTanks || !textureBoats || !textureItems) {
        return FALSE;
    }
    {
        const char *fontBase = SDL_GetBasePath();
        if (!fontBase) fontBase = "./";
        char fontPath[1024];
        SDL_snprintf(fontPath, sizeof(fontPath), "%sdata/fonts/SarasaMonoSlabJ-Regular.ttf", fontBase);
        labelFont = TTF_OpenFont(fontPath, 10);
    }

    return TRUE;
}

BYTE lv_drawSetup(void) {
    int width, height;

    ownsWindow = TRUE;
    lv_drawDirtyScreen();

    /* If already initialized, skip recreation entirely.
     * ImGui depends on the SDL window/renderer staying valid. */
    if (sdlRenderer != NULL && sdlWindow != NULL) {

        return TRUE;
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error initializing SDL video", NULL);
        return FALSE;
    }
    if (!TTF_Init()) {
        SDL_Quit();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error initializing SDL_ttf", NULL);
        return FALSE;
    }
    /* Calculate window dimensions from screen tile size + menu bar space */
    #define IMGUI_MENU_BAR_HEIGHT 25
    width  = lv_screenGetSizeX() * TILE_SIZE_X;
    height = lv_screenGetSizeY() * TILE_SIZE_Y + IMGUI_MENU_BAR_HEIGHT;

    /* HIGH_PIXEL_DENSITY: without it SDL pins the layer's contentsScale to 1
     * (SDL_cocoametalview.m), so on a Retina display the whole window renders at
     * point resolution and the compositor bilinear-upscales it — menu bar,
     * dialogs and world alike. ImGui reads the density itself and rasterizes
     * its text to match; the world blit scales by lvDrawPixelScale(). */
    sdlWindow = SDL_CreateWindow("WinBolo Log Viewer", width, height,
                                 SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (sdlWindow == NULL) {
        TTF_Quit(); SDL_Quit();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error creating SDL window", NULL);
        return FALSE;
    }
    /* Set window icon from data/icons/logviewerr-icon.png (used on Linux/Windows
       taskbar; macOS uses the .icns bundle). */
    {
        SDL_IOStream *io = SDL_IOFromFile("data/icons/logviewerr-icon.png", "rb");
        if (!io) {
            const char *basePath = SDL_GetBasePath();
            if (!basePath) basePath = "./";
            char iconPath[1024];
            SDL_snprintf(iconPath, sizeof(iconPath), "%sdata/icons/logviewerr-icon.png", basePath);
            io = SDL_IOFromFile(iconPath, "rb");
        }
        if (io) {
            Sint64 fileSize = SDL_GetIOSize(io);
            if (fileSize > 0) {
                unsigned char *buf = (unsigned char *)SDL_malloc((size_t)fileSize);
                if (buf) {
                    SDL_ReadIO(io, buf, (size_t)fileSize);
                    int iw, ih, ch;
                    unsigned char *pixels = stbi_load_from_memory(buf, (int)fileSize, &iw, &ih, &ch, 4);
                    SDL_free(buf);
                    if (pixels) {
                        SDL_Surface *icon = SDL_CreateSurfaceFrom(iw, ih, SDL_PIXELFORMAT_RGBA32, pixels, iw * 4);
                        if (icon) {
                            SDL_SetWindowIcon(sdlWindow, icon);
                            SDL_DestroySurface(icon);
                        }
                        stbi_image_free(pixels);
                    }
                }
            }
            SDL_CloseIO(io);
        }
    }

    /* The same choice the game client makes at its own start-up: SDL's GPU
       2D renderer with WINBOLO_GPU_RENDERER=1, which is what the 3D view
       needs, and the default renderer otherwise or where no GPU device can
       be made. */
    {
        bool fellBack = false;
        bool wanted = gpuRendererEnvWanted();
#if defined(LV_SCENE3D)
        /* The 3D view draws with the GPU renderer's device, so a viewer
           asked to start with it (the Options menu) and one whose 3D View
           setting is on, the game's, which the viewer opens in, get that
           renderer without the variable. */
        {
            static const char *const where[][2] = {
                { "LOGVIEWER", "3D View Renderer" },
                { "WINDOW", "3D View" },
            };
            size_t i;
            for (i = 0; i < sizeof(where) / sizeof(where[0]); i++) {
                char value[16];
                value[0] = '\0';
                lv_platform_config_get_string(where[i][0], where[i][1], "No", value,
                                              sizeof(value));
                if (value[0] == 'Y' || value[0] == 'y') wanted = true;
            }
        }
#endif
        sdlRenderer = gpuRendererCreate(sdlWindow, wanted, NULL, &fellBack);
        if (fellBack) {
            fprintf(stderr, "Log Viewer: the GPU renderer was asked for but none "
                            "could be made; using the default renderer\n");
        }
    }
    if (!sdlRenderer) {
        SDL_DestroyWindow(sdlWindow); TTF_Quit(); SDL_Quit();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error creating SDL renderer", NULL);
        return FALSE;
    }
    SDL_SetRenderVSync(sdlRenderer, 1);

    /* See lv_drawSetupWithHandles for the +1 margin rationale. */
    targetWidth  = (lv_screenGetSizeX() + 1) * TILE_SIZE_X;
    targetHeight = (lv_screenGetSizeY() + 1) * TILE_SIZE_Y;
    textureTarget = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                      SDL_TEXTUREACCESS_TARGET, targetWidth, targetHeight);
    if (!textureTarget) {
        lv_drawCleanup();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error creating render target", NULL);
        return FALSE;
    }
    /* See lv_drawSetupWithHandles for the tile-vs-tank/items split, and
       for why the tile positions come first. */
    mapViewInit();
    textureTiles = buildTileAtlas(sdlRenderer);
    lvLoadTeamSheets(sdlRenderer);

    if (!textureTiles || !textureTanks || !textureBoats || !textureItems) {

        lv_drawCleanup();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error loading sprite bitmaps from data/ directory", NULL);
        return FALSE;
    }
    {
        const char *fontBase = SDL_GetBasePath();
        if (!fontBase) fontBase = "./";
        char fontPath[1024];
        SDL_snprintf(fontPath, sizeof(fontPath), "%sdata/fonts/SarasaMonoSlabJ-Regular.ttf", fontBase);
        labelFont = TTF_OpenFont(fontPath, 10);
    }

    return TRUE;
}

static void lvFlushRegionNames(void);
static void lvFlushTankLabels(void);
static void lvFlushPingNames(void);

void lv_drawCleanup(void) {
    /* First, while the renderer the names were made on and the font they
       were made from are both still there. */
    lvFlushRegionNames();
    lvFlushTankLabels();
    lvFlushPingNames();
    s_tankLabelCount = 0;
    if (textureTiles) { SDL_DestroyTexture(textureTiles); textureTiles = NULL; }
    if (textureHudShapes) { SDL_DestroyTexture(textureHudShapes); textureHudShapes = NULL; }
    if (textureStatusBackground) { SDL_DestroyTexture(textureStatusBackground); textureStatusBackground = NULL; }
    statusBackgroundTried = false;
    if (textureTanks) { SDL_DestroyTexture(textureTanks); textureTanks = NULL; }
    if (textureBoats) { SDL_DestroyTexture(textureBoats); textureBoats = NULL; }
    if (s_skinTankCells) { SDL_DestroySurface(s_skinTankCells); s_skinTankCells = NULL; }
    if (s_skinItemCells) { SDL_DestroySurface(s_skinItemCells); s_skinItemCells = NULL; }
    s_skinItemPills = s_skinItemBases = false;
    if (textureItems) { SDL_DestroyTexture(textureItems); textureItems = NULL; }
    if (textureTarget) { SDL_DestroyTexture(textureTarget); textureTarget = NULL; }
    if (labelFont) { TTF_CloseFont(labelFont); labelFont = NULL; }
    if (ownsWindow == TRUE) {
        /* Only destroy renderer/window and quit SDL if we created them */
        if (sdlRenderer) { SDL_DestroyRenderer(sdlRenderer); sdlRenderer = NULL; }
        if (sdlWindow) { SDL_DestroyWindow(sdlWindow); sdlWindow = NULL; }
        TTF_Quit();
        /* Quit SDL video subsystem only (audio is used by Sound.c) */
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    } else {
        /* Embedded mode: don't destroy the main app's window/renderer */
        sdlRenderer = NULL;
        sdlWindow = NULL;
    }
    sdlInitialized = 0;  /* Reset initialization flag */
}

/*********************************************************
*NAME:          lv_drawResizeRenderTarget
*PURPOSE:
*  Recreates the render target texture when screen size changes.
*  This is critical for correct mouse coordinate mapping -
*  if the texture size doesn't match the screen size, SDL
*  will scale the texture, causing coordinate drift.
*********************************************************/
void lv_drawResizeRenderTarget(void) {
    int newWidth = (lv_screenGetSizeX() + 1) * TILE_SIZE_X;
    int newHeight = (lv_screenGetSizeY() + 1) * TILE_SIZE_Y;
    
    if (sdlRenderer == NULL) return;
    
    /* Check if size actually changed */
    if (newWidth == targetWidth && newHeight == targetHeight) {
        return;
    }
    
    /* Destroy old texture */
    if (textureTarget) {
        SDL_DestroyTexture(textureTarget);
        textureTarget = NULL;
    }
    
    /* Create new texture with correct size */
    targetWidth = newWidth;
    targetHeight = newHeight;
    textureTarget = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_TARGET, targetWidth, targetHeight);
    if (!textureTarget) {
        return;
    }
    
    /* Mark screen as dirty to force redraw */
    lv_drawDirtyScreen();
}

int lv_drawGetTargetWidth(void) { return targetWidth; }
int lv_drawGetTargetHeight(void) { return targetHeight; }

static void drawRenderTexture(SDL_Texture *texture, int srcX, int srcY, int srcW, int srcH, int dstX, int dstY) {
    SDL_FRect srcRect = { (float)srcX, (float)srcY, (float)srcW, (float)srcH };
    SDL_FRect dstRect = { (float)dstX, (float)dstY, (float)srcW, (float)srcH };
    SDL_RenderTexture(sdlRenderer, texture, &srcRect, &dstRect);
}

/* drawRenderTexture with the place on the target as floats, for a picture
   placed by a half art pixel, as a shell's tip offset can be. */
static void drawRenderTextureF(SDL_Texture *texture, int srcX, int srcY, int srcW, int srcH, float dstX, float dstY) {
    SDL_FRect srcRect = { (float)srcX, (float)srcY, (float)srcW, (float)srcH };
    SDL_FRect dstRect = { dstX, dstY, (float)srcW, (float)srcH };
    SDL_RenderTexture(sdlRenderer, texture, &srcRect, &dstRect);
}

/* The markers the followed player would see, into the overview's render
 * target, whose square (0, 0) is the viewport's top-left. A marker's square
 * and the one above it, where the pointer sits, are marked for redraw the
 * way a tank's are, so the next frame repaints the ground under them before
 * drawing them again and a marker that has moved or gone leaves nothing. The
 * target is only redrawn when the replay moves or the view does, so a paused
 * replay holds its markers still. */
static void lvDrawScnMarkers(BYTE zoomFactor) {
    LogViewerState *lv = lv_screenGetState();
    float side = (float)(zoomFactor * TILE_SIZE_X);
    uint32_t now = (uint32_t)SDL_GetTicks();
    BYTE id;

    for (id = 0; id < SCN_MARKERS_MAX; id++) {
        BYTE mx, my, colour;
        int sx, sy;

        if (!lv_screenMarkerPlace(id, &mx, &my, &colour)) continue;
        sx = (int)mx - (int)lv->xOffset;
        sy = (int)my - (int)lv->yOffset;
        if (sx < 0 || sy < 0 || sx > lv_screenGetSizeX() ||
            sy > lv_screenGetSizeY()) {
            continue;
        }
        lv_drawScnMarker(sdlRenderer, colour,
                         (float)sx * side + side / 2.0f,
                         (float)sy * side + side / 2.0f, side, side, now);
        lv_drawLast[sx][sy] = 10000;
        if (sy > 0) lv_drawLast[sx][sy - 1] = 10000;
    }
}

/* Mark the viewport squares from (x0, y0) to (x1, y1) inclusive for redraw,
 * clipped to the render target's sizeX+1 by sizeY+1 squares. */
static void lvMarkSquares(int x0, int y0, int x1, int y1) {
    int lastX = (int)lv_screenGetSizeX();
    int lastY = (int)lv_screenGetSizeY();
    int x, y;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > lastX) x1 = lastX;
    if (y1 > lastY) y1 = lastY;
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            lv_drawLast[x][y] = 10000;
        }
    }
}

/* The declared regions' names as the overview draws them, rendered once and
 * kept: the overview repaints often while playing, and a region's name does
 * not change. An entry is good while its name matches the region at its
 * index. The overview draws with one font at one size whatever the zoom, so
 * the name is the whole key. Every entry is freed by lv_drawCleanup, which is
 * where the font and the renderer they were made with go; a recording loaded
 * or closed in between leaves entries whose names still describe the
 * textures they hold, so they are kept for a region of the same name. */
typedef struct {
    SDL_Texture *tex;
    int          w, h;
    char         name[LV_SCRIPTS_REGION_NAME_LEN];
} LvRegionName;

static LvRegionName lvRegionNames[LV_SCRIPTS_REGIONS_MAX];

static void lvFlushRegionNames(void) {
    int i;

    for (i = 0; i < LV_SCRIPTS_REGIONS_MAX; i++) {
        if (lvRegionNames[i].tex != NULL) {
            SDL_DestroyTexture(lvRegionNames[i].tex);
        }
        lvRegionNames[i].tex     = NULL;
        lvRegionNames[i].w       = 0;
        lvRegionNames[i].h       = 0;
        lvRegionNames[i].name[0] = '\0';
    }
}

/* The recording's declared regions, into the overview's render target, while
 * Options -> Regions is on. The outline lies inside the region's border
 * squares and the name inside the squares at its top-left, and every one of
 * those is marked for redraw the way a marker's are: the next frame repaints
 * the ground under them before drawing them again, so a region that has gone -
 * the toggle off, or another recording loaded - leaves nothing. The toggle
 * also repaints the whole map (lv_imgui_toggle_regions). Not in the lobby's
 * reel, which draws a recording as background and has no menu to turn this
 * off from. */
static void lvDrawRegions(BYTE zoomFactor) {
    const LvScripts *scripts = lv_screenGetScripts();
    LogViewerState *lv = lv_screenGetState();
    float side = (float)(zoomFactor * TILE_SIZE_X);
    LvRegionView view;
    int count, i;

    if (!lv_g_show_regions || g_embedded || scripts == NULL) return;
    count = scripts->regionCount;
    if (count > LV_SCRIPTS_REGIONS_MAX) count = LV_SCRIPTS_REGIONS_MAX;
    if (count <= 0) return;

    view.mapX  = -(float)lv->xOffset * side;
    view.mapY  = -(float)lv->yOffset * side;
    view.tileW = side;
    view.tileH = side;
    view.viewX = 0.0f;
    view.viewY = 0.0f;
    view.viewW = (float)(lv_screenGetSizeX() + 1) * side;
    view.viewH = (float)(lv_screenGetSizeY() + 1) * side;

    for (i = 0; i < count; i++) {
        const LvScriptRegion *r = &scripts->regions[i];
        LvRegionName *label = &lvRegionNames[i];
        LvRegionRect rect;
        int nameW, nameH;
        int x0, y0, x1, y1;

        if (!lvRegionScreenRect(&view, r->x, r->y, r->w, r->h, &rect)) continue;
        if (label->tex == NULL || SDL_strcmp(label->name, r->name) != 0) {
            if (label->tex != NULL) SDL_DestroyTexture(label->tex);
            label->tex = lv_drawRegionName(sdlRenderer, labelFont, r->name,
                                           &label->w, &label->h);
            SDL_strlcpy(label->name, r->name, sizeof(label->name));
        }
        nameW = label->w;
        nameH = label->h;
        lv_drawRegion(sdlRenderer, rect.x, rect.y, rect.w, rect.h, side,
                      label->tex, nameW, nameH);

        /* The four sides, then the name with a square to spare for its
           inset. */
        x0 = (int)r->x - (int)lv->xOffset;
        y0 = (int)r->y - (int)lv->yOffset;
        x1 = x0 + (int)r->w - 1;
        y1 = y0 + (int)r->h - 1;
        lvMarkSquares(x0, y0, x1, y0);
        lvMarkSquares(x0, y1, x1, y1);
        lvMarkSquares(x0, y0, x0, y1);
        lvMarkSquares(x1, y0, x1, y1);
        if (nameW > 0) {
            lvMarkSquares(x0, y0,
                          x0 + (int)((float)nameW / side) + 1,
                          y0 + (int)((float)nameH / side) + 1);
        }
    }
}

/* lv_team_sprite.h names the game's tiles by number, so it needs no other
   header. This fails to compile if a number there stops being the tile. */
typedef char lvTeamSpriteTileCheck[(LV_TILE_PILL_EVIL_15 == PILL_EVIL_15 &&
                                    LV_TILE_PILL_EVIL_14 == PILL_EVIL_14 &&
                                    LV_TILE_PILL_EVIL_0 == PILL_EVIL_0 &&
                                    PILL_EVIL_0 - PILL_EVIL_14 == 14 &&
                                    LV_TILE_BASE_NEUTRAL == BASE_NEUTRAL) ? 1 : -1];

/* Draw a pillbox or a base in map square x,y from the sheet lv_team_sprite.h
   picked: one of the game's own tiles, or a team's cell of items.bmp. */
static void lvDrawMapItem(LvMapItemSprite s, int x, int y, BYTE zoomFactor) {
    if (s.fromAtlas) {
        drawRenderTexture(textureTiles, mapViewPosX[s.tile], mapViewPosY[s.tile],
            zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y,
            zoomFactor * (x * TILE_SIZE_X), zoomFactor * (y * TILE_SIZE_Y));
    } else {
        drawRenderTexture(textureItems, s.col * zoomFactor * TILE_SIZE_X, s.row * zoomFactor * TILE_SIZE_Y,
            zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y,
            zoomFactor * (x * TILE_SIZE_X), zoomFactor * (y * TILE_SIZE_Y));
    }
}

typedef char lvItemPictureSizeCheck[(LV_ITEM_PICTURE_PX == TILE_SIZE_X &&
                                     LV_ITEM_PICTURE_PX == TILE_SIZE_Y) ? 1 : -1];

/* The map's picture of a pillbox or a base, for a panel: the sheet it is in
   and where in it, in pixels of the sheet. It is the sheet and the cell
   lvDrawMapItem draws on the map (lvPanelItemSprite has the rule). team is
   a team's number; under 0 or NEUTRAL_TEAM is no team. FALSE when the sheet
   is not there. */
bool lv_drawItemPicture(int isBase, int team, SDL_Texture **tex, float *sx, float *sy,
                        float *sw, float *sh) {
    LogViewerState *lv = lv_screenGetState();
    bool hasTeam = (lv != NULL && team >= 0 && team < NEUTRAL_TEAM);
    LvMapItemSprite s = lvPanelItemSpriteNeutralAs(isBase != 0, hasTeam,
                                                   hasTeam ? lv_screenTeamColour(team) : 0,
                                                   lv_screenNeutralPillEntry());

    *sw = (float)TILE_SIZE_X;
    *sh = (float)TILE_SIZE_Y;
    if (s.fromAtlas) {
        *tex = textureTiles;
        *sx = (float)mapViewPosX[s.tile];
        *sy = (float)mapViewPosY[s.tile];
    } else {
        *tex = textureItems;
        *sx = (float)(s.col * TILE_SIZE_X);
        *sy = (float)(s.row * TILE_SIZE_Y);
    }
    return *tex != NULL;
}

/* The map's picture of a builder, for a panel: the cell of the tile atlas
   lv_drawLGMs draws him from. The standing frame (LGM0), 3 by 4, or, for
   parachute, the 16 by 16 tile of the builder who flies in (the frame of a
   dead builder's replacement). FALSE when the atlas is not there. */
bool lv_drawBuilderPicture(int parachute, SDL_Texture **tex, float *sx, float *sy,
                           float *sw, float *sh) {
    *tex = textureTiles;
    if (parachute) {
        *sx = (float)LGM_HELICOPTER_X;
        *sy = (float)LGM_HELICOPTER_Y;
        *sw = (float)TILE_SIZE_X;
        *sh = (float)TILE_SIZE_Y;
    } else {
        *sx = (float)LGM0_X;
        *sy = (float)LGM0_Y;
        *sw = (float)LGM_WIDTH;
        *sh = (float)LGM_HEIGHT;
    }
    return *tex != NULL;
}

static void lvDrawCheckTeamSheets(void);

/* Whether tanks, pillboxes and bases are drawn in their team's colour. With
   a perspective on they are not, whatever the setting says: the map then
   shows them as that player's game does, own and allied against hostile. */
static bool lvDrawTeamColours(const LogViewerState *lv) {
    return lv->useTeamColours && lv_playersHasPerspective() == FALSE;
}

void lv_drawMainScreen(screen *value, screenMines *mineView, screenTanks *tks, screenGunsight *gs, screenBullets *sBullets, screenLgm *lgms, BYTE showPillLabels, BYTE showBaseLabels, int32_t srtDelay, BYTE isPillView, int edgeX, int edgeY, BYTE useCursor, BYTE cursorLeft, BYTE cursorTop) {
    bool done, isPill, isBase, shouldDraw;
    /* x/y must be wider than BYTE: the loop runs to lv_screenGetSizeX()/Y(),
     * which clamp to 255 at a fullscreen, zoomed-out viewport. A BYTE counter
     * would wrap 255->0 at the ++x/++y test and never exceed the bound, looping
     * forever (hard lockup). */
    int x, y;
    BYTE pos, zoomFactor, itc, pillHealth;
    int outputX, outputY;
    LogViewerState *lv = lv_screenGetState();

    (void)gs; (void)showPillLabels; (void)showBaseLabels; (void)srtDelay;
    (void)isPillView; (void)edgeX; (void)edgeY; (void)useCursor;
    (void)cursorLeft; (void)cursorTop;

    /* Point sampling for the map's sprite sheets, set again every frame.
     * The viewer's panels draw these same textures through ImGui::Image,
     * and the ImGui SDL renderer backend writes its own scale mode (LINEAR
     * unless a draw callback says otherwise) into every texture it binds
     * (imgui_impl_sdlrenderer3.cpp). The mode stays on the texture after
     * ImGui is done, so without this the map samples them LINEAR: a sprite
     * that does not sit on whole pixels (the N, E, S and W shells, and the
     * zoomed shells over the blit) comes out smeared. The game view draws
     * the same tile sheet, so this is set before the game view returns. */
    lvDrawSpriteSheetsNearest();

    /* Game-view path: routes the same per-frame pointers lv_screenUpdate
     * built into the direct-render game-look frame. Serves both the
     * standalone viewer and the embedded "Watch a Log" flow — game-view
     * drives the active window (borrowed when embedded) for its duration;
     * lv_drawGameViewSetup/Teardown save and restore its size. */
    if (lv->gameView) {
        lv_drawGameViewFrame(value, mineView, tks, sBullets, lgms);
        return;
    }

    /* The pillboxes and bases below are drawn from the item sheet, made
       from the skin's art; make it again first if the skin or the palette
       has changed. */
    lvDrawCheckTeamSheets();
    zoomFactor = lv_windowGetZoomFactor();
    bool teamColours = lvDrawTeamColours(lv);
    /* The colour of a neutral pillbox: the dialog's Neutral colour
       (lv_screenNeutralPillEntry). */
    int neutralPill = lv_screenNeutralPillEntry();

    /* The simplified view. Tiles are drawn at their native 16 px into the
       target and the blit downscales the lot, so below 1x a square lands on
       the window as eight to fourteen pixels and the sprite in it is a
       smudge; one flat map colour reads instead. The setting is the game's,
       out of the prefs document both apps share (loadPreferences).

       Only the ground. Tanks, pillboxes and bases keep their sprites,
       because this viewer colours them by team and the game's marker palette
       has two sides and a neutral - it cannot say which of sixteen teams
       owns a pillbox, which is most of what a recording is watched for. */
    bool simple = lvSimpleView();
    LvItemMarker itemHits[LV_ITEM_MARKER_MAX];
    int          itemHitCount = 0;
    if (simple != g_lastSimple) {
        g_lastSimple = simple;
        lv_drawDirtyScreen();
    }

    /* Save the caller's target rather than assuming the framebuffer: the
     * embedded host calls this from inside its own frame, which may already
     * be rendering to a target of its own. */
    SDL_Texture *prevTarget = SDL_GetRenderTarget(sdlRenderer);
    SDL_SetRenderTarget(sdlRenderer, textureTarget);

    /* The recording's ground heights, and the map square the buffer's
       square 0,0 holds. */
    HeightShade shade = { lv_blocksGetHeights(), 0, NULL, 0 };
    BYTE shadeLeft = 0, shadeTop = 0;
    lv_screenGetOffsets(&shadeLeft, &shadeTop);

    for (x = 0, y = 0, done = FALSE; !done; ) {
        pos = lv_screenGetPos(value, x, y);
        shouldDraw = (lv_drawLast[x][y] == 10000) ||
                     (lv_screenIsMine(mineView, x, y) && lv_drawLast[x][y] != (0 - pos)) ||
                     (!lv_screenIsMine(mineView, x, y) && lv_drawLast[x][y] != pos);
        
        if (shouldDraw) {
            lv_drawLast[x][y] = pos;
            isPill = isBase = FALSE;
            
            if (pos == PILL_EVIL_15 || (pos >= PILL_EVIL_14 && pos <= PILL_EVIL_0) || (pos >= PILL_GOOD_15 && pos <= PILL_GOOD_0)) {
                isPill = TRUE;
                lv_drawLast[x][y] = 10000;
            }
            if (pos == BASE_GOOD || pos == BASE_NEUTRAL || pos == BASE_EVIL) {
                isBase = TRUE;
                lv_drawLast[x][y] = 10000;
            }
            
            if (simple) {
                /* The ground under everything, an item square included: a
                   pillbox or base answers with the ground beneath it, and its
                   marker goes on after the pass. */
                SDL_Color ground;
                if (mapColourTerrain(pos, &ground)) {
                    SDL_FRect square = {
                        (float)(zoomFactor * (x * TILE_SIZE_X)),
                        (float)(zoomFactor * (y * TILE_SIZE_Y)),
                        (float)(zoomFactor * TILE_SIZE_X),
                        (float)(zoomFactor * TILE_SIZE_Y)
                    };
                    SDL_SetRenderDrawColor(sdlRenderer, ground.r, ground.g,
                                           ground.b, ground.a);
                    SDL_RenderFillRect(sdlRenderer, &square);
                } else {
                    outputX = mapViewPosX[pos];
                    outputY = mapViewPosY[pos];
                    drawRenderTexture(textureTiles, outputX, outputY, zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y,
                        zoomFactor * (x * TILE_SIZE_X), zoomFactor * (y * TILE_SIZE_Y));
                }

                if (isPill || isBase) {
                    if (itemHitCount == LV_ITEM_MARKER_MAX) {
                        lvDrawItemMarkers(itemHits, itemHitCount, zoomFactor);
                        itemHitCount = 0;
                    }
                    itemHits[itemHitCount].mx     = x;
                    itemHits[itemHitCount].my     = y;
                    itemHits[itemHitCount].isBase = (isBase != FALSE);
                    /* Team colours name the owner, which is what a recording
                       is watched for; without them the tile itself says which
                       side holds it, the way the game's markers do. A thing
                       nobody owns has no team: it takes the game's marker, a
                       neutral base's for a base and a hostile pillbox's for a
                       pillbox, as its sprite is the game's too. */
                    itc = NEUTRAL_TEAM;
                    if (teamColours) {
                        itc = isBase ? lv_screenGetBaseTeam(x, y)
                                     : lv_screenGetPillTeam(x, y, &pillHealth);
                    }
                    if (teamColours && itc != NEUTRAL_TEAM) {
                        itemHits[itemHitCount].colour = lvDrawTeamColour(itc);
                    } else if (teamColours) {
                        itemHits[itemHitCount].colour =
                            isBase ? mapColourMarkerNeutral()
                                   : (neutralPill >= 0 ? mapColourTeam(neutralPill)
                                                       : mapColourMarkerEvil());
                    } else {
                        MapColourItem kind = mapColourItemKind(pos);
                        if (kind == MAP_COLOUR_ITEM_PILL_GOOD ||
                            kind == MAP_COLOUR_ITEM_BASE_GOOD) {
                            itemHits[itemHitCount].colour = mapColourMarkerGood();
                        } else if (kind == MAP_COLOUR_ITEM_BASE_NEUTRAL) {
                            itemHits[itemHitCount].colour = mapColourMarkerNeutral();
                        } else {
                            itemHits[itemHitCount].colour = mapColourMarkerEvil();
                        }
                    }
                    itemHitCount++;
                }
            } else if (isPill && teamColours) {
                /* In its team's colour; a neutral one in the dialog's
                   Neutral colour (lv_team_sprite.h). */
                itc = lv_screenGetPillTeam(x, y, &pillHealth);
                lvDrawMapItem(lvMapPillSpriteNeutralAs(itc == NEUTRAL_TEAM, pillHealth,
                                                       lv_screenTeamColour(itc), neutralPill),
                              x, y, zoomFactor);
            } else if (isBase && teamColours) {
                itc = lv_screenGetBaseTeam(x, y);
                lvDrawMapItem(lvMapBaseSprite(itc == NEUTRAL_TEAM, lv_screenTeamColour(itc)),
                              x, y, zoomFactor);
            } else {
                outputX = mapViewPosX[pos];
                outputY = mapViewPosY[pos];
                drawRenderTexture(textureTiles, outputX, outputY, zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y,
                    zoomFactor * (x * TILE_SIZE_X), zoomFactor * (y * TILE_SIZE_Y));
            }
            
            if (lv_screenIsMine(mineView, x, y)) {
                drawRenderTexture(textureTiles, zoomFactor * MINE_X, zoomFactor * MINE_Y,
                    zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y,
                    zoomFactor * (x * TILE_SIZE_X), zoomFactor * (y * TILE_SIZE_Y));
                lv_drawLast[x][y] = -pos;
            }

            /* Hill shading, contours and cliff edges over the square just
               drawn, as the game's own views shade it. Every mark a square
               gets is inside it, so shading the squares one at a time as
               they are redrawn gives the picture shading them all would.
               Nothing for a recording with no heights. */
            if (shade.heights != NULL) {
                float tile = (float)(zoomFactor * TILE_SIZE_X);
                int   mapX = (int)shadeLeft + x;
                int   mapY = (int)shadeTop + y;
                heightShadeDraw(sdlRenderer, &shade, mapX, mapY, mapX, mapY,
                                (float)(zoomFactor * (x * TILE_SIZE_X)) - (float)mapX * tile,
                                (float)(zoomFactor * (y * TILE_SIZE_Y)) - (float)mapY * tile,
                                tile, tile);
            }
        }
        
        /* Iterate sizeX+1 by sizeY+1 to paint the +1 margin column/row;
         * clipped from view by the final-blit srcRect. */
        if (++x > lv_screenGetSizeX()) { x = 0; y++; if (y > lv_screenGetSizeY()) done = TRUE; }
    }
    
    /* The markers, on top of the finished ground. */
    if (simple) {
        lvDrawItemMarkers(itemHits, itemHitCount, zoomFactor);
    }

    /* A scenario's markers: on the ground, under everything that moves, as
       the game view draws them. */
    lvDrawScnMarkers(zoomFactor);

    /* The declared regions, on the ground beside the markers. */
    lvDrawRegions(zoomFactor);

    lv_drawShells(sBullets);
    lv_drawTanks(tks);
    lv_drawLGMs(lgms);
    
    SDL_SetRenderTarget(sdlRenderer, prevTarget);

    /* Embedded: the host blits the render target itself (as an ImGui image),
     * so painting it to the framebuffer here would draw the world over the
     * host's live frame. */
    if (g_embedded) {
        return;
    }

    lvDrawBlitTargetToWindow();

    /* NOTE: Don't call SDL_RenderPresent here - ImGui needs to render after the game
     * and present once at the end. Calling present here causes the game to overwrite
     * the ImGui menu bar each frame. ImGui's lv_imgui_context_render() handles the final present. */
}

void lv_drawMarkRedraw(int mx, int my, int px, int py, int itemSize) {
    if (mx < 0 || mx > 255 || my < 0 || my > 255) return;
    lv_drawLast[mx][my] = 10000;
    if (px > itemSize && mx < 255) { lv_drawLast[mx+1][my] = 10000; if (my < 255) lv_drawLast[mx+1][my+1] = 10000; }
    if (py > itemSize && my < 255) { lv_drawLast[mx][my+1] = 10000; if (mx < 255) lv_drawLast[mx+1][my+1] = 10000; }
}

/* Mark every square a w by h pixel sprite drawn px, py pixels into square
 * mx, my covers. lv_drawMarkRedraw only reaches the next square over, which
 * is one short for some sprites: the viewer once drew a tank two pixels
 * further in than its offset, so at an offset of 15 it reached one pixel
 * into the square two along, and that pixel was left behind when the tank
 * moved on. A negative px or py is
 * a box that starts before the square's own edge, as a marker centred near
 * it gives: it is moved into the square it really starts in. */
static void lv_drawMarkRedrawRect(int mx, int my, int px, int py, int w, int h) {
    int x0, x1, y0, y1, x, y;
    while (px < 0) { px += TILE_SIZE_X; mx--; }
    while (py < 0) { py += TILE_SIZE_Y; my--; }
    x0 = mx + px / TILE_SIZE_X;
    x1 = mx + (px + w - 1) / TILE_SIZE_X;
    y0 = my + py / TILE_SIZE_Y;
    y1 = my + (py + h - 1) / TILE_SIZE_Y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 255) x1 = 255;
    if (y1 > 255) y1 = 255;
    for (x = x0; x <= x1; x++) {
        for (y = y0; y <= y1; y++) {
            lv_drawLast[x][y] = 10000;
        }
    }
}

int lv_drawGetFrameRate(void) { return (int)g_dwFrameTotal; }

/* A shell's place is its front tip, the point the engine tests for hits.
 * spritePositionShell (src/gui/sdl3/sprite_positions.c) is what the game
 * draws a shell with: it puts the tip pixel of each direction's picture on
 * that point, not the picture's top left. The viewer calls it too, in the
 * Classic style the viewer draws in, so a shell is drawn where the game
 * draws it and where the server tests it. An explosion frame gets no tip
 * offset, as in the game.
 *
 * The game calls spritePositionShell at its own zoom, straight onto the
 * screen, so a shell is placed as the game places it at that zoom, half-pixel
 * tip offsets (1.5 for N, E, S and W) included. The sprite sheet is sampled
 * NEAREST, which keeps the picture sharp. The render target here is at 1x,
 * and a shell drawn into it at x.5 is smeared over two pixels when the map
 * is zoomed. So in the viewer's own window the flying shells are not drawn
 * into the target: they are noted here and drawn over the zoomed map by
 * lvDrawShellsOverBlit, with the same call at the zoom the map shows at.
 * Where the target itself is the picture (embedded, a GIF capture) they go
 * into the target at the pixel the game's renderer fills for x.5 at 1x: the
 * floor. Explosions are whole tiles with no offset and stay in the target.
 * A shell past the list's cap also goes into the target, floored, so that
 * it is not lost. */
typedef struct {
    BYTE mx, my, px, py, frame;
    int srcX, srcY, srcW, srcH;
} LvShellSprite;
#define LV_MAX_SHELL_SPRITES 512
static LvShellSprite s_shellSprite[LV_MAX_SHELL_SPRITES];
static int           s_shellSpriteCount = 0;
static bool          s_shellsInTarget = FALSE;

void lv_drawSetShellsInTarget(bool on) {
    if (s_shellsInTarget != on) {
        s_shellsInTarget = on;
        lv_drawDirtyScreen();
    }
}

static void lvDrawShellsOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    float scale;
    int i;
    SDL_Rect clip, oldClip;
    bool hadClip;

    if (s_shellSpriteCount == 0 || textureTiles == NULL) return;
    SDL_SetTextureScaleMode(textureTiles, SDL_SCALEMODE_NEAREST);
    if (src == NULL || dst == NULL || src->w <= 0.0f || src->h <= 0.0f) return;
    scale = dst->w / src->w;

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);

    for (i = 0; i < s_shellSpriteCount; i++) {
        const LvShellSprite *s = &s_shellSprite[i];
        float sx = 0.0f, sy = 0.0f;
        SDL_FRect r, d;
        /* The target's (0, 0) is where the map's square (0, 0) of the view
           is drawn from; src is the slice of the target the blit took. */
        spritePositionShell(dst->x - src->x * scale, dst->y - src->y * scale,
                            GFX_ANIM_CLASSIC, scale, 1,
                            s->mx, s->my, s->px, s->py,
                            s->px << 4, s->py << 4, s->frame, &sx, &sy);
        r.x = (float)s->srcX; r.y = (float)s->srcY;
        r.w = (float)s->srcW; r.h = (float)s->srcH;
        d.x = sx; d.y = sy;
        d.w = (float)s->srcW * scale; d.h = (float)s->srcH * scale;
        SDL_RenderTexture(sdlRenderer, textureTiles, &r, &d);
    }

    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

void lv_drawShells(screenBullets *sBullets) {
    int total, count, srcX, srcY, srcW, srcH;
    float fx, fy;
    BYTE px, py, frame, mx, my, zf;
    bool inTarget = g_embedded || s_shellsInTarget;
    const LvHitBlastRec *newBlast = NULL;
    int newBlastCount = 0;
    BYTE viewX = 0, viewY = 0;

    total = lv_screenBulletsGetNumEntries(sBullets);
    zf = lv_windowGetZoomFactor();
    s_shellSpriteCount = 0;
    s_hitBlastCount = 0;
    s_hitBlastZoom = zf;
    /* The explosions that are new on this map, in map squares: the shell
       list's squares are from the view's top left. They get the frame 8
       picture (lvHitboxDrawFrame) and, with Hit Boxes on, the dot. */
    newBlastCount = lv_screenNewBlasts(&newBlast);
    lv_screenGetOffsets(&viewX, &viewY);

    for (count = 1; count <= total; count++) {
        lv_screenBulletsGetItem(sBullets, count, &mx, &my, &px, &py, &frame);
        spritePositionShell(0.0f, 0.0f, GFX_ANIM_CLASSIC, (float)zf, 1,
                            mx, my, px, py, px << 4, py << 4, frame, &fx, &fy);
        /* The blast point of an explosion, for the pulsing dot: only on the
           step the explosion is new (lv_screenNewBlasts), not by its
           frame, which the server can have lowered before it wrote the
           step. The picture of an explosion has its top left at (fx, fy). */
        if (newBlastCount > 0 && lvHitboxIsBlastFrame(frame)) {
            int k;
            for (k = 0; k < newBlastCount; k++) {
                const LvHitBlastRec *nb = &newBlast[k];
                if ((int)nb->mx == (int)viewX + (int)mx && (int)nb->my == (int)viewY + (int)my &&
                    nb->px == px && nb->py == py && nb->frame == frame) {
                    if (s_hitBoxes && s_hitBlastCount < LV_HIT_BLAST_MAX) {
                        float c = (float)zf * (float)lvHitboxBlastCentreInPicture();
                        s_hitBlast[s_hitBlastCount].x = fx + c;
                        s_hitBlast[s_hitBlastCount].y = fy + c;
                        s_hitBlastCount++;
                    }
                    frame = lvHitboxDrawFrame(frame, true);
                    break;
                }
            }
        }

        switch (frame) {
        case SHELL_EXPLOSION8: srcX = zf*EXPLOSION8_X; srcY = zf*EXPLOSION8_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION7: srcX = zf*EXPLOSION7_X; srcY = zf*EXPLOSION7_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION6: srcX = zf*EXPLOSION6_X; srcY = zf*EXPLOSION6_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION5: srcX = zf*EXPLOSION5_X; srcY = zf*EXPLOSION5_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION4: srcX = zf*EXPLOSION4_X; srcY = zf*EXPLOSION4_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION3: srcX = zf*EXPLOSION3_X; srcY = zf*EXPLOSION3_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION2: srcX = zf*EXPLOSION2_X; srcY = zf*EXPLOSION2_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_EXPLOSION1: srcX = zf*EXPLOSION1_X; srcY = zf*EXPLOSION1_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        case SHELL_DIR0: srcX = zf*SHELL_0_X; srcY = zf*SHELL_0_Y; srcW = zf*SHELL_0_WIDTH; srcH = zf*SHELL_0_HEIGHT; break;
        case SHELL_DIR1: srcX = zf*SHELL_1_X; srcY = zf*SHELL_1_Y; srcW = zf*SHELL_1_WIDTH; srcH = zf*SHELL_1_HEIGHT; break;
        case SHELL_DIR2: srcX = zf*SHELL_2_X; srcY = zf*SHELL_2_Y; srcW = zf*SHELL_2_WIDTH; srcH = zf*SHELL_2_HEIGHT; break;
        case SHELL_DIR3: srcX = zf*SHELL_3_X; srcY = zf*SHELL_3_Y; srcW = zf*SHELL_3_WIDTH; srcH = zf*SHELL_3_HEIGHT; break;
        case SHELL_DIR4: srcX = zf*SHELL_4_X; srcY = zf*SHELL_4_Y; srcW = zf*SHELL_4_WIDTH; srcH = zf*SHELL_4_HEIGHT; break;
        case SHELL_DIR5: srcX = zf*SHELL_5_X; srcY = zf*SHELL_5_Y; srcW = zf*SHELL_5_WIDTH; srcH = zf*SHELL_5_HEIGHT; break;
        case SHELL_DIR6: srcX = zf*SHELL_6_X; srcY = zf*SHELL_6_Y; srcW = zf*SHELL_6_WIDTH; srcH = zf*SHELL_6_HEIGHT; break;
        case SHELL_DIR7: srcX = zf*SHELL_7_X; srcY = zf*SHELL_7_Y; srcW = zf*SHELL_7_WIDTH; srcH = zf*SHELL_7_HEIGHT; break;
        case SHELL_DIR8: srcX = zf*SHELL_8_X; srcY = zf*SHELL_8_Y; srcW = zf*SHELL_8_WIDTH; srcH = zf*SHELL_8_HEIGHT; break;
        case SHELL_DIR9: srcX = zf*SHELL_9_X; srcY = zf*SHELL_9_Y; srcW = zf*SHELL_9_WIDTH; srcH = zf*SHELL_9_HEIGHT; break;
        case SHELL_DIR10: srcX = zf*SHELL_10_X; srcY = zf*SHELL_10_Y; srcW = zf*SHELL_10_WIDTH; srcH = zf*SHELL_10_HEIGHT; break;
        case SHELL_DIR11: srcX = zf*SHELL_11_X; srcY = zf*SHELL_11_Y; srcW = zf*SHELL_11_WIDTH; srcH = zf*SHELL_11_HEIGHT; break;
        case SHELL_DIR12: srcX = zf*SHELL_12_X; srcY = zf*SHELL_12_Y; srcW = zf*SHELL_12_WIDTH; srcH = zf*SHELL_12_HEIGHT; break;
        case SHELL_DIR13: srcX = zf*SHELL_13_X; srcY = zf*SHELL_13_Y; srcW = zf*SHELL_13_WIDTH; srcH = zf*SHELL_13_HEIGHT; break;
        case SHELL_DIR14: srcX = zf*SHELL_14_X; srcY = zf*SHELL_14_Y; srcW = zf*SHELL_14_WIDTH; srcH = zf*SHELL_14_HEIGHT; break;
        default: srcX = zf*SHELL_15_X; srcY = zf*SHELL_15_Y; srcW = zf*SHELL_15_WIDTH; srcH = zf*SHELL_15_HEIGHT; break;
        }
        
        if (frame >= SHELL_EXPLOSION8 && frame <= SHELL_EXPLOSION1) {
            lv_drawMarkRedraw(mx, my, px, py, 0);
        } else {
            int left, top;
            if (!inTarget && s_shellSpriteCount < LV_MAX_SHELL_SPRITES) {
                /* Drawn over the blit, not into the target: nothing is
                   left in the target to clear, so no redraw marks. */
                LvShellSprite *s = &s_shellSprite[s_shellSpriteCount++];
                s->mx = mx; s->my = my; s->px = px; s->py = py;
                s->frame = frame;
                s->srcX = srcX; s->srcY = srcY;
                s->srcW = srcW; s->srcH = srcH;
                continue;
            }
            /* Into the target: an embedded viewer, a GIF capture, or a
               shell past the list's cap, which is drawn here floored
               rather than not at all. The tip offset moves the picture up
               to 4 art pixels left of and above px, py, which can be in the
               square before: mark every square the picture is on, one pixel
               more each way for the half-pixel offsets. */
            left = (int)floorf(fx / (float)zf) - mx * TILE_SIZE_X;
            top  = (int)floorf(fy / (float)zf) - my * TILE_SIZE_Y;
            lv_drawMarkRedrawRect(mx, my, left, top,
                                  srcW / zf + 1, srcH / zf + 1);
            fx = floorf(fx);
            fy = floorf(fy);
        }
        drawRenderTextureF(textureTiles, srcX, srcY, srcW, srcH, fx, fy);
    }
}

/* The side the ally colouring draws a tank as (LV_TANK_SIDE_*).
   lv_playersMakeScreenTanks adds TANK_GOOD_ADD / TANK_EVIL_ADD on top of the
   direction and boat frames, so the alliance to whoever was "self" when the
   screen was built is the top of the frame number. */
static int lv_drawTankAllySide(BYTE frame) {
    if (frame >= TANK_EVIL_ADD) {
        return LV_TANK_SIDE_EVIL;
    }
    if (frame >= TANK_GOOD_ADD) {
        return LV_TANK_SIDE_GOOD;
    }
    return LV_TANK_SIDE_SELF;
}

/* The row of the tank sheets the ally colouring draws a side from: the
   built-in sheets' green, red and uncoloured rows, or a skin's own three
   tanks (lv_tank_recolour.h). With team colours a team is drawn from the
   row of its own colour (lvDrawTeamRow) on either. */
static int lv_drawTankAllyRow(BYTE frame) {
    return lvTankAllyRow(lv_drawTankAllySide(frame), s_skinTankCells != NULL);
}

/* Make the tank and item sheets again when what they were made from has
   changed: the active skin or the Tile Detail (the tile atlas with them, as
   the skin's tanks, pillboxes and bases come out of it) or the palette the
   team rows are painted in. */
static void lvDrawCheckTeamSheets(void) {
    if (sdlRenderer == NULL) return;
    /* The map is drawn before the frame's ImGui pass starts (lv_screenUpdate
       in lvHostRenderFrame), so nothing still holds the atlas replaced
       here. */
    if (lvAtlasStale()) {
        SDL_Texture *tiles = buildTileAtlas(sdlRenderer);
        if (tiles) {
            if (textureTiles) SDL_DestroyTexture(textureTiles);
            textureTiles = tiles;
        }
        lvLoadTeamSheets(sdlRenderer);
        lv_drawDirtyScreen();
    } else if (mapColourPaletteKey() != s_tankSheetPaletteKey) {
        lvLoadTeamSheets(sdlRenderer);
        lv_drawDirtyScreen();
    }
}

static void lvDrawRecordTankLabel(const char *str, int mx, int my, BYTE px, BYTE py);

void lv_drawTanks(screenTanks *tks) {
    int x, y, srcX, srcY;
    BYTE count, total, px, py, mx, my, team, zoomFactor, dir, frame;
    bool onBoat, simple, allyRead;
    char playerName[PLAYER_NAME_LEN];
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    LogViewerState *lv = lv_screenGetState();

    lvDrawCheckTeamSheets();
    total = lv_screenTanksGetNumEntries(tks);
    zoomFactor = lv_windowGetZoomFactor();
    s_tankLabelCount = 0;
    s_tankBarCount = 0;
    s_hitZoom = zoomFactor;

    /* The same answer the ground pass used this frame, so the tanks and the
       squares under them cannot end up in different styles. */
    simple = lvSimpleView();
    if (simple) {
        SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
        SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    }

    /* Which reading the tanks take. The reel's ally colours and team colours
       switched off both want the game's own self / ally / enemy sides; only
       the team palette says which player is which, which is the one thing
       that reading cannot. */
    allyRead = lv->allyColours || !lvDrawTeamColours(lv);

    for (count = 1; count <= total; count++) {
        lv_screenTanksGetItem(tks, count, &mx, &my, &px, &py, &frame, &team, &dir, &onBoat, playerName);
        /* The picture goes at px, py, as the game draws it
           (mapViewDrawTanks): its middle is the tank's place. The viewer
           drew it 2 art pixels right and down of that before, as the old
           Win32 game did. The name keeps its place against the picture
           (lvDrawRecordTankLabel). */
        x = mx * (zoomFactor * TILE_SIZE_X) + (zoomFactor * px);
        y = my * (zoomFactor * TILE_SIZE_Y) + (zoomFactor * py);
        if (s_tankBarCount < MAX_TANKS) {
            /* Where the picture goes, for the bars over it. */
            s_tankBarPos[s_tankBarCount].x = x;
            s_tankBarPos[s_tankBarCount].y = y;
            s_tankBarPos[s_tankBarCount].slot = lv_screenTanksGetSlot(tks, count);
            s_tankBarCount++;
        }

        if (simple) {
            /* A triangle pointing the way it faces, in whichever reading the
               sprites would have used, so the two cannot disagree. A tank on
               a boat is still a tank. */
            SDL_FColor colour;
            if (allyRead) {
                int side = lv_drawTankAllySide(frame);
                colour = (side == LV_TANK_SIDE_SELF) ? mapColourMarkerSelf()
                       : (side == LV_TANK_SIDE_GOOD) ? mapColourMarkerGood()
                                                     : mapColourMarkerEvil();
            } else {
                colour = lvDrawTeamColour(team);
            }
            {
                float side   = (float)(zoomFactor * TILE_SIZE_X);
                float radius = SDL_max(3.0f, side * 0.45f);
                /* The triangle is bigger than the square the sprite would
                   fill: its nose is 1.2 radii from the centre, its tail
                   corners further, and the outline sits outside that, so at
                   this radius it reaches almost 11 px from the centre where
                   the sprite stops at 8. Mark every square it can touch, in
                   the target's pixels brought back to tile pixels, or the
                   edge it put in a neighbouring square stays behind when
                   the tank moves on, as the sprite's did before #502. */
                int reach = (int)SDL_ceilf(mapMarkerTankReach(radius) /
                                           (float)zoomFactor);
                mapMarkerTank(sdlRenderer,
                              (float)x + side / 2.0f, (float)y + side / 2.0f,
                              radius, (int)dir, colour);
                lv_drawMarkRedrawRect(mx, my,
                                      px + TILE_SIZE_X / 2 - reach,
                                      py + TILE_SIZE_Y / 2 - reach,
                                      2 * reach + 1, 2 * reach + 1);
            }
        } else if (allyRead) {
            srcX = zoomFactor * TILE_SIZE_X * dir;
            srcY = zoomFactor * TILE_SIZE_Y * lv_drawTankAllyRow(frame);
            drawRenderTexture(onBoat ? textureBoats : textureTanks, srcX, srcY, zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y, x, y);
        } else {
            srcX = zoomFactor * TILE_SIZE_X * dir;
            srcY = zoomFactor * TILE_SIZE_Y * lvDrawTeamRow(team);
            drawRenderTexture(onBoat ? textureBoats : textureTanks, srcX, srcY, zoomFactor * TILE_SIZE_X, zoomFactor * TILE_SIZE_Y, x, y);
        }
        lvDrawRecordTankLabel(playerName, mx, my, px, py);
        /* The sprite's own square; the marker marked its wider box above. */
        if (!simple) {
            lv_drawMarkRedrawRect(mx, my, px, py, TILE_SIZE_X, TILE_SIZE_Y);
        }
    }

    if (simple) SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
}

/* Note a builder's hit area: his place, his square, and which of the 3 by 3
   squares round his are a building, a half building, a live pillbox (armour
   above 0, as pillsIsPillHit) or a base (lgmBlastCatches). mx, my are his
   square on the screen; the screen starts at the view's offset, as
   lv_playersMakeScreenLgm made the list. The squares are read now, as the
   map is drawn. */
static void lvDrawNoteLgmHit(BYTE mx, BYTE my, BYTE px, BYTE py, BYTE slot, BYTE zf) {
    LogViewerState *lv = lv_screenGetState();
    LvHitLgmPos *h = &s_hitLgmPos[s_hitLgmCount];
    unsigned solid = 0;
    int col, row;
    int sqMx, sqMy, scrMx, scrMy;

    if (lv == NULL) return;
    /* His place. A recording holds it to the art pixel, so the closest guess
       is from the line his last recorded pixels walk along
       (lv_playersLgmPlace). With no notes for that pixel it is the middle of
       the pixel: the recorded place is lgmGetPX / lgmGetPY's, his place less
       1 world unit across and 2 down, rounded down to an art pixel, and
       lvHitboxBuilderPlaceX/Y put the 1 and the 2 back. */
    sqMx = (int)lv->xOffset + (int)mx;
    sqMy = (int)lv->yOffset + (int)my;
    {
        double wx, wy;
        if (sqMx <= 255 && sqMy <= 255 &&
            lv_playersLgmPlace(slot, (BYTE)sqMx, (BYTE)sqMy, px, py, &wx, &wy)) {
            h->bx = wx - (double)(sqMx * LV_HITBOX_WU_PER_SQUARE);
            h->by = wy - (double)(sqMy * LV_HITBOX_WU_PER_SQUARE);
        } else {
            h->bx = lvHitboxBuilderPlaceX(px);
            h->by = lvHitboxBuilderPlaceY(py);
        }
    }
    /* His own square is the engine's: the one his place is in, which can be
       the square after the recorded one (lvHitboxBuilderOwnSquare). */
    scrMx = sqMx;
    scrMy = sqMy;
    if (sqMx <= 255 && sqMy <= 255) {
        lvHitboxBuilderOwnSquare(&h->bx, &sqMx);
        lvHitboxBuilderOwnSquare(&h->by, &sqMy);
    }
    scrMx = (int)mx + (sqMx - scrMx);
    scrMy = (int)my + (sqMy - scrMy);
    for (row = 0; row < 3; row++) {
        for (col = 0; col < 3; col++) {
            int ax = sqMx + col - 1;
            int ay = sqMy + row - 1;
            BYTE pos;
            if (ax < 0 || ay < 0 || ax > 255 || ay > 255) continue;
            pos = lv_mapGetPos(&lv->mp, (BYTE)ax, (BYTE)ay);
            if (pos == BUILDING || pos == HALFBUILDING ||
                lv_pillsIsPillHit(&lv->pb, (BYTE)ax, (BYTE)ay) ||
                lv_basesExistPos(&lv->bs, (BYTE)ax, (BYTE)ay)) {
                solid |= 1u << (row * 3 + col);
            }
        }
    }
    h->sqX = (float)(zf * scrMx * TILE_SIZE_X);
    h->sqY = (float)(zf * scrMy * TILE_SIZE_Y);
    h->solid = solid;
    s_hitLgmCount++;
}

void lv_drawLGMs(screenLgm *lgms) {
    BYTE total, count, frame, mx, my, px, py, zf;
    int x, y, srcX, srcY, srcW, srcH;
    
    total = lv_screenLgmGetNumEntries(lgms);
    zf = lv_windowGetZoomFactor();
    s_hitLgmCount = 0;

    /* The hit areas are what the server tested, so they come from the
       builders where the server tested them (lv_playersMakeScreenLgmTested),
       not from the list drawn here: in the lag view the drawn builders are
       one round trip back, as that player's screen showed them, and the
       server tested them at its builder rewind (shellLgmRewind). With no lag
       view the two lists are the same. A builder on his parachute is dead:
       lgmDeathCheckAtPosition tests no dead builder, so he has no hit area.
       The areas are noted only while hit boxes are on; turning them on asks
       for a redraw, which notes them again. */
    if (s_hitBoxes) {
        LogViewerState *lv = lv_screenGetState();
        if (lv != NULL) {
            screenLgm tested;
            BYTE tTotal, t;
            int rightEdge = (int)lv->xOffset + lv_screenGetSizeX();
            int bottomEdge = (int)lv->yOffset + lv_screenGetSizeY();
            if (rightEdge > 255) rightEdge = 255;
            if (bottomEdge > 255) bottomEdge = 255;
            lv_screenLgmCreate(&tested);
            lv_playersMakeScreenLgmTested(&tested, lv->xOffset, (BYTE)rightEdge, lv->yOffset,
                                          (BYTE)bottomEdge);
            tTotal = lv_screenLgmGetNumEntries(&tested);
            for (t = 1; t <= tTotal && s_hitLgmCount < MAX_TANKS; t++) {
                lv_screenLgmGetItem(&tested, t, &mx, &my, &px, &py, &frame);
                if (frame != LGM_HELICOPTER_FRAME) {
                    lvDrawNoteLgmHit(mx, my, px, py, lv_screenLgmGetSlot(&tested, t), zf);
                }
            }
            lv_screenLgmDestroy(&tested);
        }
    }

    for (count = 1; count <= total; count++) {
        int picX, picY;            /* the picture's top left, art pixels into his square */
        lv_screenLgmGetItem(lgms, count, &mx, &my, &px, &py, &frame);
        /* A walking builder's picture goes 1 art pixel left of and above his
           recorded pixel, as the game draws it (spritePositionLgm), so it
           sits round his place. The parachute is drawn from its own top
           left, as in the game. */
        picX = px;
        picY = py;
        switch (frame) {
        case LGM0: srcX = zf*LGM0_X; srcY = zf*LGM0_Y; srcW = zf*LGM_WIDTH; srcH = zf*LGM_HEIGHT; break;
        case LGM1: srcX = zf*LGM1_X; srcY = zf*LGM1_Y; srcW = zf*LGM_WIDTH; srcH = zf*LGM_HEIGHT; break;
        case LGM2: srcX = zf*LGM2_X; srcY = zf*LGM2_Y; srcW = zf*LGM_WIDTH; srcH = zf*LGM_HEIGHT; break;
        default: srcX = zf*LGM_HELICOPTER_X; srcY = zf*LGM_HELICOPTER_Y; srcW = zf*TILE_SIZE_X; srcH = zf*TILE_SIZE_Y; break;
        }
        if (frame == LGM0 || frame == LGM1 || frame == LGM2) {
            picX += LV_HITBOX_LGM_PICTURE_X;
            picY += LV_HITBOX_LGM_PICTURE_Y;
            lv_drawMarkRedrawRect(mx, my, picX, picY, LGM_WIDTH, LGM_HEIGHT);
        } else {
            lv_drawMarkRedraw(mx,my,px,py,1);
        }
        x = (zf * mx * TILE_SIZE_X) + (zf * picX);
        y = (zf * my * TILE_SIZE_Y) + (zf * picY);
        drawRenderTexture(textureTiles, srcX, srcY, srcW, srcH, x, y);
    }
}

/* Note a tank's name and the target pixel it goes at (one tile to the right
 * of the tank, as the game puts it), for drawing over the blit. */
static void lvDrawRecordTankLabel(const char *str, int mx, int my, BYTE px, BYTE py) {
    LvTankLabelPos *l;
    BYTE zf;
    int u;

    if (str == NULL || str[0] == '\0' || s_tankLabelCount >= MAX_TANKS) return;
    zf = lv_windowGetZoomFactor();
    l = &s_tankLabelPos[s_tankLabelCount++];
    SDL_strlcpy(l->name, str, sizeof(l->name));
    l->x = (mx+1) * zf * TILE_SIZE_X + zf * (px+1);
    l->y = my * zf * TILE_SIZE_Y + zf * py;
    for (u = 0; u < LV_TANK_LABEL_USES; u++) l->tex[u] = -1;
}

static void lvFlushTankLabelCache(LvTankLabelCache *c) {
    int i;
    for (i = 0; i < MAX_TANKS; i++) {
        if (c->tex[i].tex != NULL) SDL_DestroyTexture(c->tex[i].tex);
        c->tex[i].tex = NULL;
        c->tex[i].name[0] = '\0';
    }
    if (c->font != NULL) TTF_CloseFont(c->font);
    c->font = NULL;
    c->fontPx = 0;
}

static void lvFlushTankLabels(void) {
    int u;
    for (u = 0; u < LV_TANK_LABEL_USES; u++) {
        lvFlushTankLabelCache(&s_tankLabelCache[u]);
    }
}

/* Rasterizes the names for one use at scale, in that use's cache alone, and
   returns how many there are. */
static int lvDrawTankLabelCount(LvTankLabelUse use, float scale) {
    LvTankLabelCache *c;
    int px, i, j;
    bool used[MAX_TANKS];

    if (sdlRenderer == NULL || use < 0 || use >= LV_TANK_LABEL_USES) return 0;
    c = &s_tankLabelCache[use];

    /* The game's label size times the scale the target is drawn at, so the
       glyphs are rasterized at the size they appear and never resampled. */
    px = (int)SDL_lroundf((float)LV_TANK_LABEL_PX * scale);
    if (px < LV_TANK_LABEL_MIN_PX) px = LV_TANK_LABEL_MIN_PX;
    if (px != c->fontPx) {
        const char *base = SDL_GetBasePath();
        char path[1024];
        lvFlushTankLabelCache(c);
        SDL_snprintf(path, sizeof(path), "%sdata/fonts/SarasaMonoSlabJ-Regular.ttf",
                     base ? base : "./");
        c->font = TTF_OpenFont(path, (float)px);
        c->fontPx = px;
    }
    if (c->font == NULL) return 0;

    /* First the names that already have a texture, wherever it sits. */
    for (j = 0; j < MAX_TANKS; j++) used[j] = FALSE;
    for (i = 0; i < s_tankLabelCount; i++) {
        s_tankLabelPos[i].tex[use] = -1;
        for (j = 0; j < MAX_TANKS; j++) {
            if (!used[j] && c->tex[j].tex != NULL &&
                SDL_strcmp(c->tex[j].name, s_tankLabelPos[i].name) == 0) {
                s_tankLabelPos[i].tex[use] = j;
                used[j] = TRUE;
                break;
            }
        }
    }
    /* Then the rest, each into a slot no name on screen holds. There are as
       many slots as names, so one is always free. */
    for (i = 0; i < s_tankLabelCount; i++) {
        LvTankLabelTex *t;
        if (s_tankLabelPos[i].tex[use] >= 0) continue;
        for (j = 0; j < MAX_TANKS && used[j]; j++) {}
        if (j == MAX_TANKS) break;
        used[j] = TRUE;
        t = &c->tex[j];
        if (t->tex != NULL) SDL_DestroyTexture(t->tex);
        t->tex = NULL;
        SDL_strlcpy(t->name, s_tankLabelPos[i].name, sizeof(t->name));
        {
            SDL_Color white = {255, 255, 255, 255};
            SDL_Surface *s = TTF_RenderText_Blended(c->font, t->name, 0, white);
            if (s == NULL) continue;
            t->tex = SDL_CreateTextureFromSurface(sdlRenderer, s);
            t->w = s->w;
            t->h = s->h;
            SDL_DestroySurface(s);
        }
        if (t->tex != NULL) {
            SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_BLEND);
            s_tankLabelPos[i].tex[use] = j;
        }
    }
    return s_tankLabelCount;
}

static BYTE lvDrawTankLabelGet(LvTankLabelUse use, int index, SDL_Texture **outTex,
                               int *outX, int *outY, int *outW, int *outH) {
    const LvTankLabelTex *t;

    if (use < 0 || use >= LV_TANK_LABEL_USES || index < 0 ||
        index >= s_tankLabelCount || s_tankLabelPos[index].tex[use] < 0) {
        return FALSE;
    }
    t = &s_tankLabelCache[use].tex[s_tankLabelPos[index].tex[use]];
    if (t->tex == NULL) return FALSE;
    if (outTex != NULL) *outTex = t->tex;
    if (outX != NULL) *outX = s_tankLabelPos[index].x;
    if (outY != NULL) *outY = s_tankLabelPos[index].y;
    if (outW != NULL) *outW = t->w;
    if (outH != NULL) *outH = t->h;
    return TRUE;
}

int lv_drawTankLabelCount(float scale) {
    return lvDrawTankLabelCount(LV_TANK_LABELS_SCREEN, scale);
}

BYTE lv_drawTankLabelGet(int index, SDL_Texture **outTex, int *outX, int *outY,
                         int *outW, int *outH) {
    return lvDrawTankLabelGet(LV_TANK_LABELS_SCREEN, index, outTex, outX, outY,
                              outW, outH);
}

/* The names over the world the blit just drew: src is the slice of the target
   it took, dst where it went. The game's look: grey over a black shadow
   offset about one glyph pixel, so a name reads on sea and on road alike. */
static void lvDrawTankLabelsOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    lv_drawTankLabelsOver(LV_TANK_LABELS_SCREEN, src, dst);
}

void lv_drawTankLabelsOver(LvTankLabelUse use, const SDL_FRect *src,
                           const SDL_FRect *dst) {
    float scale;
    int n, i;
    SDL_Rect clip, oldClip;
    bool hadClip;

    if (src == NULL || dst == NULL || src->w <= 0.0f || src->h <= 0.0f) return;
    scale = dst->w / src->w;
    n = lvDrawTankLabelCount(use, scale);
    if (n == 0) return;

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);

    for (i = 0; i < n; i++) {
        SDL_Texture *tex;
        int tx, ty, tw, th;
        float off;
        SDL_FRect d;

        if (!lvDrawTankLabelGet(use, i, &tex, &tx, &ty, &tw, &th)) continue;
        d.x = SDL_floorf(dst->x + ((float)tx - src->x) * scale);
        d.y = SDL_floorf(dst->y + ((float)ty - src->y) * scale);
        d.w = (float)tw;
        d.h = (float)th;
        off = SDL_floorf((float)th / (float)LV_TANK_LABEL_PX);
        if (off < 1.0f) off = 1.0f;
        d.x += off; d.y += off;
        SDL_SetTextureColorMod(tex, 0, 0, 0);
        SDL_RenderTexture(sdlRenderer, tex, NULL, &d);
        d.x -= off; d.y -= off;
        SDL_SetTextureColorMod(tex, LV_TANK_LABEL_GREY, LV_TANK_LABEL_GREY, LV_TANK_LABEL_GREY);
        SDL_RenderTexture(sdlRenderer, tex, NULL, &d);
    }

    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

void lv_drawSetTankBars(BYTE on) {
    s_tankBars = on ? TRUE : FALSE;
}

BYTE lv_drawGetTankBars(void) {
    return s_tankBars ? TRUE : FALSE;
}

/* One bar: the filled part in its colour, the rest in the track's. */
static void lvDrawOneTankBar(const LvTankBarRect *bar, int value, int full,
                             Uint8 r, Uint8 g, Uint8 b) {
    const Uint8 alpha = (Uint8)(LV_TANK_BARS_ALPHA * 255.0f + 0.5f);
    float fillW = lvTankBarFillWidth(bar->w, value, full);
    SDL_FRect part;

    part.y = bar->y;
    part.h = bar->h;
    if (fillW > 0.0f) {
        part.x = bar->x;
        part.w = fillW;
        SDL_SetRenderDrawColor(sdlRenderer, r, g, b, alpha);
        SDL_RenderFillRect(sdlRenderer, &part);
    }
    if (fillW < bar->w) {
        part.x = bar->x + fillW;
        part.w = bar->w - fillW;
        SDL_SetRenderDrawColor(sdlRenderer, LV_TANK_BARS_TRACK_R, LV_TANK_BARS_TRACK_G,
                               LV_TANK_BARS_TRACK_B, alpha);
        SDL_RenderFillRect(sdlRenderer, &part);
    }
}

/* The armour and shells bars over each live tank the blit just drew: src is
   the slice of the target it took, dst where it went. The places are worked
   out as the blit works out the tanks' own, so the bars stay on their tanks
   through a scroll, a zoom and a sidebar. What a tank holds is read now, not
   when the target was painted, so a bar moves when its tank is hit without
   the map having to be repainted. */
static void lvDrawTankBarsOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LogViewerState *lv = lv_screenGetState();
    float scale, tilePx, pxScale;
    int i;
    SDL_Rect clip, oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;
    struct { bool alive; int armour, shells; } held[MAX_TANKS];
    int fullArmour, fullShells;
    bool hasStock;

    if (!s_tankBars || s_tankBarCount == 0 || lv == NULL) return;
    /* What the tanks hold is written by playback on the timer thread, under
       the client mutex. Copy it out under the same mutex and draw from the
       copy, so a bar never shows half of one tick and half of the next. The
       mutex is recursive (SDL_Mutex), so this is safe on both ways in: the
       repaint, which already holds it, and the plain blit of an unchanged
       frame, which does not. The places in s_tankBarPos are this thread's
       own. */
    lv_clientMutexWaitFor();
    hasStock = lv_screenHasTankStock() != 0;
    fullArmour = lv->rules.tankFullArmour;
    fullShells = lv->rules.tankFullShells;
    for (i = 0; i < MAX_TANKS; i++) {
        held[i].alive = lv->gameViewHud[i].alive;
        held[i].armour = lv->tankInv[i].armour;
        held[i].shells = lv->tankInv[i].shells;
    }
    lv_clientMutexRelease();
    /* A recording written before tank stocks were recorded reads zero for
       every tank. Two empty bars over each one would say "no armour, no
       shells", which is not known: draw none, as the Tank panel shows no
       gauges for such a recording. */
    if (!hasStock) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    scale = dst->w / src->w;
    tilePx = (float)TILE_SIZE_X * scale;
    /* scale is in framebuffer pixels (the blit folds the pixel density in),
       and the bars' sizes are in points: hand the density to the sums. */
    pxScale = lvDrawPixelScale();
    if (!lvTankBarsVisible(tilePx, pxScale)) return;

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);

    for (i = 0; i < s_tankBarCount; i++) {
        BYTE slot = s_tankBarPos[i].slot;
        LvTankBarsLayout bars;
        Uint8 r, g, b;
        int armour, shells;

        /* No bars for a tank that is dead: the picture left in the target
           until the next repaint is not a tank that holds anything. */
        if (slot >= MAX_TANKS || !held[slot].alive) continue;
        bars = lvTankBarsLayout(dst->x + ((float)s_tankBarPos[i].x - src->x) * scale,
                                dst->y + ((float)s_tankBarPos[i].y - src->y) * scale,
                                tilePx, pxScale);
        if (!bars.visible) continue;

        armour = held[slot].armour;
        shells = held[slot].shells;
        lvTankBarArmourColour(lvTankBarFraction(armour, fullArmour), &r, &g, &b);
        lvDrawOneTankBar(&bars.armour, armour, fullArmour, r, g, b);
        lvDrawOneTankBar(&bars.shells, shells, fullShells,
                         LV_TANK_BARS_SHELLS_R, LV_TANK_BARS_SHELLS_G, LV_TANK_BARS_SHELLS_B);
    }

    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

void lv_drawSetBuilderStatus(BYTE on) {
    s_builderStatus = on ? TRUE : FALSE;
}

BYTE lv_drawGetBuilderStatus(void) {
    return s_builderStatus ? TRUE : FALSE;
}

/* The cells of one small picture, with its top left at x, y: each cell a
   square of `cell` pixels, grown by `grow` pixels on every side (the dark
   pass under the coloured one uses that for the edge). The colour is the
   renderer's. The game draws its pillbox and base numbers with the same
   code (lv_builder_draw.h). */
static void lvDrawBuilderGlyph(const LvBuilderGlyph *g, float x, float y,
                               float cell, float grow) {
    lvBuilderDrawGlyph(sdlRenderer, g, x, y, cell, grow);
}

/* The countdown's characters from x, with their tops at y. */
static void lvDrawBuilderText(const char *text, float x, float y, float cell,
                              float grow) {
    lvBuilderDrawText(sdlRenderer, text, x, y, cell, grow);
}

/* The arrow: a dart with its middle at cx, cy and its point `radius` pixels
   out along the direction. */
static void lvDrawBuilderArrow(float cx, float cy, float radius, int direction,
                               SDL_FColor colour) {
    SDL_Vertex v[4];
    static const int k_index[6] = { 0, 1, 3, 0, 3, 2 };
    float fx = 0.0f, fy = -1.0f;
    float sx, sy;
    int i;

    lvBuilderDirectionStep(direction, &fx, &fy);
    sx = -fy;   /* a quarter turn from the direction: the dart's width */
    sy = fx;
    /* The point, the two back corners, and the notch between them. */
    v[0].position.x = cx + fx * radius;
    v[0].position.y = cy + fy * radius;
    v[1].position.x = cx - fx * radius + sx * radius * 0.8f;
    v[1].position.y = cy - fy * radius + sy * radius * 0.8f;
    v[2].position.x = cx - fx * radius - sx * radius * 0.8f;
    v[2].position.y = cy - fy * radius - sy * radius * 0.8f;
    v[3].position.x = cx - fx * radius * 0.35f;
    v[3].position.y = cy - fy * radius * 0.35f;
    for (i = 0; i < 4; i++) {
        v[i].color = colour;
        v[i].tex_coord.x = 0.0f;
        v[i].tex_coord.y = 0.0f;
    }
    SDL_RenderGeometry(sdlRenderer, NULL, v, 4, k_index, 6);
}

/* The builder marker over each live tank the blit just drew, where the bars
   are drawn and by the bars' rules: none for a dead tank, none for a tank
   the view does not draw, none when the squares are too small. The state is
   the one at the playback time, copied out under the client mutex as the
   bars' is. */
static void lvDrawBuilderStatusOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LogViewerState *lv = lv_screenGetState();
    float scale, tilePx, pxScale, edge;
    int i;
    SDL_Rect clip, oldClip;
    bool hadClip;
    bool barsOn;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;
    struct {
        bool alive;
        LvBuilderState state;
        int direction;      /* -1: at the tank's own place */
        bool sameSquare;
        bool hasTime;
        bool approx;
        long remainMs;
        unsigned char colour;
        bool hasTeam;
    } b[MAX_TANKS];

    if (!s_builderStatus || s_tankBarCount == 0 || lv == NULL) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    scale = dst->w / src->w;
    tilePx = (float)TILE_SIZE_X * scale;
    pxScale = lvDrawPixelScale();
    if (!lvTankBarsVisible(tilePx, pxScale)) return;

    lv_clientMutexWaitFor();
    /* The bars are drawn only for a recording that holds tank stocks; the
       marker stands on the tank when they are not. */
    barsOn = s_tankBars && lv_screenHasTankStock() != 0;
    for (i = 0; i < MAX_TANKS; i++) {
        bool isOut = FALSE, isDead = FALSE;
        BYTE team;

        b[i].alive = lv->gameViewHud[i].alive;
        lv_playersGetLgmStatus((BYTE)i, &isOut, &isDead);
        b[i].state = lvBuilderState(isOut != FALSE, isDead != FALSE);
        b[i].direction = -1;
        b[i].sameSquare = TRUE;
        b[i].hasTime = FALSE;
        b[i].approx = FALSE;
        b[i].remainMs = 0;
        if (!b[i].alive || b[i].state == LV_BUILDER_IN) continue;
        if (b[i].state == LV_BUILDER_OUT) {
            BYTE lx = 0, ly = 0, lpx = 0, lpy = 0, lframe = 0;
            BYTE tx = 0, ty = 0, tpx = 0, tpy = 0, tframe = 0;
            bool onBoat = FALSE;
            lv_playersGetLgmDetails((BYTE)i, &lx, &ly, &lpx, &lpy, &lframe);
            lv_playersGetTankDetails((BYTE)i, &tx, &ty, &tpx, &tpy, &tframe, &onBoat);
            b[i].sameSquare = (lx == tx && ly == ty);
            b[i].direction = lvBuilderDirection(
                (float)(lvBuilderWorld(lx, lpx) - lvBuilderWorld(tx, tpx)),
                (float)(lvBuilderWorld(ly, lpy) - lvBuilderWorld(ty, tpy)));
        }
        {
            long remain = 0;
            int approx = 0;
            if (lv_screenBuilderReturn(i, &remain, &approx)) {
                b[i].hasTime = TRUE;
                b[i].approx = approx != 0;
                b[i].remainMs = remain;
            }
        }
        team = lv_playersGetTeamForOwner((BYTE)i);
        b[i].hasTeam = (team != NEUTRAL_TEAM);
        b[i].colour = lv_screenTeamColour(team);
    }
    lv_clientMutexRelease();

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    /* The dark edge round every part: one point. */
    edge = lvTankBarPointsToPixels(LV_BUILDER_EDGE_POINTS, pxScale);

    for (i = 0; i < s_tankBarCount; i++) {
        BYTE slot = s_tankBarPos[i].slot;
        LvBuilderMarkLayout m;
        SDL_FColor mark, dark;
        char text[LV_BUILDER_TEXT_MAX];
        float x, y, rowW, textY;
        int pass;

        if (slot >= MAX_TANKS || !b[slot].alive || b[slot].state == LV_BUILDER_IN) continue;
        m = lvBuilderMarkLayout(dst->x + ((float)s_tankBarPos[i].x - src->x) * scale,
                                dst->y + ((float)s_tankBarPos[i].y - src->y) * scale,
                                tilePx, pxScale, barsOn);
        if (!m.visible) continue;

        lvBuilderDeadText(b[slot].hasTime, b[slot].remainMs, b[slot].approx, text,
                          sizeof(text));
        rowW = (float)lvBuilderRowCells(text) * m.cell;
        x = SDL_floorf(m.centreX - rowW * 0.5f);
        y = m.top;
        /* The digits are 5 cells high in a row of 7: one cell down. */
        textY = y + m.cell;

        /* White for every team, with a black edge (lvBuilderMarkColour). */
        {
            LvBuilderColour w = lvBuilderMarkColour(b[slot].hasTeam, b[slot].colour);
            LvBuilderColour e = lvBuilderEdgeColour();
            mark.r = w.r; mark.g = w.g; mark.b = w.b; mark.a = w.a;
            dark.r = e.r; dark.g = e.g; dark.b = e.b; dark.a = e.a;
        }

        /* The dark edge first, then the white over it. */
        for (pass = 0; pass < 2; pass++) {
            float grow = (pass == 0) ? edge : 0.0f;
            SDL_FColor c = (pass == 0) ? dark : mark;

            SDL_SetRenderDrawColorFloat(sdlRenderer, c.r, c.g, c.b, c.a);
            if (b[slot].state == LV_BUILDER_FLYING) {
                lvDrawBuilderGlyph(lvBuilderParachute(), x, y, m.cell, grow);
            } else if (b[slot].direction < 0 || b[slot].sameSquare) {
                /* On the tank's own square: a dot in the middle of the box. */
                lvDrawBuilderGlyph(lvBuilderDot(), x + m.cell * 2.0f, y + m.cell * 2.0f,
                                   m.cell, grow);
            } else {
                float half = m.height * 0.5f;
                lvDrawBuilderArrow(x + half, y + half, half + grow * 1.5f,
                                   b[slot].direction, c);
            }
            if (text[0] != '\0') {
                lvDrawBuilderText(text, x + (float)(LV_BUILDER_CELLS + 1) * m.cell, textY,
                                  m.cell, grow);
            }
        }
    }

    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

void lv_drawSetPillNumbers(BYTE on) {
    s_pillNumbers = on ? TRUE : FALSE;
}

BYTE lv_drawGetPillNumbers(void) {
    return s_pillNumbers ? TRUE : FALSE;
}

void lv_drawSetBaseNumbers(BYTE on) {
    s_baseNumbers = on ? TRUE : FALSE;
}

BYTE lv_drawGetBaseNumbers(void) {
    return s_baseNumbers ? TRUE : FALSE;
}

void lv_drawSetHitBoxes(BYTE on) {
    s_hitBoxes = on ? TRUE : FALSE;
    /* The Server Check goes with the hit boxes: screen.c keeps its checks
       only while they are on. Playback adds checks on the timer thread
       under the client mutex, so the list is emptied under it too. */
    lv_clientMutexWaitFor();
    lv_screenSetServerCheck(on ? 1 : 0);
    lv_clientMutexRelease();
}

BYTE lv_drawGetHitBoxes(void) {
    return s_hitBoxes ? TRUE : FALSE;
}

static void lvDrawRingBand(float cx, float cy, float rIn, float rOut, SDL_FColor col);

/* Each builder's outline (lvHitboxBuilderOutline) on the screen, worked out
   again every frame the hit areas are drawn (not kept from one frame to the
   next) and then drawn twice, dark and in its colour. The cost is small:
   one outline for each builder out of his tank, a few hundred tests each. */
#define LV_HIT_SCREEN_PTS (MAX_TANKS * LV_HITBOX_OUTLINE_MAX_PTS)
#define LV_HIT_SCREEN_RUNS (MAX_TANKS * LV_HITBOX_OUTLINE_MAX_RUNS)
static SDL_FPoint s_hitPts[LV_HIT_SCREEN_PTS];
static SDL_FPoint s_hitShadow[LV_HITBOX_OUTLINE_MAX_PTS];
static int        s_hitRunStart[LV_HIT_SCREEN_RUNS + 1];
static LvHitOutline s_hitOutline;

/* Draw the runs of s_hitPts from run first to run last - 1, moved by shift
   pixels on both axes. */
static void lvDrawHitRuns(int first, int last, float shift) {
    int run;
    for (run = first; run < last; run++) {
        int a = s_hitRunStart[run], n = s_hitRunStart[run + 1] - a, i;
        if (n < 2) continue;
        if (shift == 0.0f) {
            SDL_RenderLines(sdlRenderer, &s_hitPts[a], n);
            continue;
        }
        for (i = 0; i < n && i < LV_HITBOX_OUTLINE_MAX_PTS; i++) {
            s_hitShadow[i].x = s_hitPts[a + i].x + shift;
            s_hitShadow[i].y = s_hitPts[a + i].y + shift;
        }
        SDL_RenderLines(sdlRenderer, s_hitShadow, i);
    }
}

/* The hit areas over the blit: src is the slice of the target it took, dst
   where it went. Each line is drawn twice, first dark and one pixel down and
   right, then in its colour, so it shows on every kind of ground. Tanks are
   magenta, builders yellow. A tank's area is the zone the recording's game
   used (lvHitboxTankZoneFor): the circle, the square of games before it, or
   none when that cannot be known. */
static void lvDrawHitBoxesOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LogViewerState *lv = lv_screenGetState();
    float scale, k, tankCentre;
    int i, pass, nRuns, nPts;
    SDL_Rect clip, oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;
    bool alive[MAX_TANKS];
    int tankZone, tankSize, builderShape, pillRange;

    if (!s_hitBoxes || lv == NULL) return;
    if (s_tankBarCount == 0 && s_hitLgmCount == 0) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    /* What playback writes, copied out under its mutex, as the bars do. */
    lv_clientMutexWaitFor();
    for (i = 0; i < MAX_TANKS; i++) {
        alive[i] = lv_screenTankShownAlive(i);
    }
    tankZone = lv->rules.tankHitZone;
    tankSize = lvHitboxTankZoneSize(tankZone, lv->rules.tankHitRadius);
    builderShape = lv->rules.lgmBlastShape;
    pillRange = lv->rules.pillRange;
    lv_clientMutexRelease();

    scale = dst->w / src->w;
    /* Screen pixels to one world unit. */
    k = (float)s_hitZoom * scale / (float)LV_HITBOX_WU_PER_PIXEL;
    tankCentre = (float)s_hitZoom * (float)lvHitboxTankCentreInPicture();

    /* The builders' outlines, once for both passes. */
    nRuns = 0;
    nPts = 0;
    s_hitRunStart[0] = 0;
    for (i = 0; i < s_hitLgmCount; i++) {
        const LvHitLgmPos *h = &s_hitLgmPos[i];
        float ox = dst->x + (h->sqX - src->x) * scale;
        float oy = dst->y + (h->sqY - src->y) * scale;
        int run, p;
        lvHitboxBuilderOutline(h->bx, h->by, h->solid, builderShape, pillRange,
                               &s_hitOutline);
        for (run = 0; run < s_hitOutline.nRuns && nRuns < LV_HIT_SCREEN_RUNS; run++) {
            int a = s_hitOutline.runStart[run], b = s_hitOutline.runStart[run + 1];
            if (nPts + (b - a) > LV_HIT_SCREEN_PTS) break;
            for (p = a; p < b; p++) {
                s_hitPts[nPts].x = ox + (float)s_hitOutline.pt[p].x * k;
                s_hitPts[nPts].y = oy + (float)s_hitOutline.pt[p].y * k;
                nPts++;
            }
            s_hitRunStart[++nRuns] = nPts;
        }
    }

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);

    for (pass = 0; pass < 2; pass++) {
        float shift = (pass == 0) ? 1.0f : 0.0f;

        SDL_FColor tankCol;

        /* Tanks: the zone of tankShellInHitZone, round the centre. */
        if (pass == 0) {
            tankCol.r = 0.0f; tankCol.g = 0.0f; tankCol.b = 0.0f; tankCol.a = 200.0f / 255.0f;
        } else {
            tankCol.r = 1.0f; tankCol.g = 64.0f / 255.0f; tankCol.b = 1.0f; tankCol.a = 1.0f;
        }
        SDL_SetRenderDrawColorFloat(sdlRenderer, tankCol.r, tankCol.g, tankCol.b, tankCol.a);
        for (i = 0; i < s_tankBarCount && tankSize > 0; i++) {
            BYTE slot = s_tankBarPos[i].slot;
            float cx, cy, r;
            if (slot >= MAX_TANKS || !alive[slot]) continue;
            cx = dst->x + ((float)s_tankBarPos[i].x + tankCentre - src->x) * scale + shift;
            cy = dst->y + ((float)s_tankBarPos[i].y + tankCentre - src->y) * scale + shift;
            r = (float)tankSize * k;
            if (tankZone == LV_HITBOX_TANK_CIRCLE) {
                lvDrawRingBand(cx, cy, r - 0.5f, r + 0.5f, tankCol);
            } else {
                SDL_FPoint sq[5];
                sq[0].x = cx - r; sq[0].y = cy - r;
                sq[1].x = cx + r; sq[1].y = cy - r;
                sq[2].x = cx + r; sq[2].y = cy + r;
                sq[3].x = cx - r; sq[3].y = cy + r;
                sq[4] = sq[0];
                SDL_RenderLines(sdlRenderer, sq, 5);
            }
        }

        /* Builders: the area of lgmBlastCatches, worked out above. */
        if (pass == 0) {
            SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 200);
        } else {
            SDL_SetRenderDrawColor(sdlRenderer, 255, 230, 0, 255);
        }
        lvDrawHitRuns(0, nRuns, shift);
    }

    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

/* With hit boxes on, a pulsing dot on the blast point of each explosion on
   the step it is new (s_hitBlast), the point the engine tests builders
   against, and on each builder out of his tank (s_hitLgmPos), at the place
   lgmBlastCatches tests and his hit area goes round. A builder's dot is
   noted where his picture is drawn, so it follows "See What the Selected
   Player Saw" as the picture does. Each dot is centred on its exact point,
   not rounded to a pixel, and its size is lvHitboxDotSize. Its colour goes
   from blue to purple and back every 2 seconds (lvHitboxDotColour), and it
   pulses from 35% to 100% solid, one rise and fall a second
   (lvHitboxPulseAlpha). Both go by the wall clock, so they keep on while
   playback is paused. src is the slice of the target the blit took, dst
   where it went. */
static void lvDrawHitDotsOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    float scale, blastK, lgmK, alpha;
    double hueR, hueG, hueB;
    uint64_t now;
    int i;
    SDL_Rect clip, oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;

    if (!s_hitBoxes || (s_hitBlastCount == 0 && s_hitLgmCount == 0)) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;

    scale = dst->w / src->w;
    /* Screen pixels to one world unit, as for the hit areas. */
    blastK = (float)s_hitBlastZoom * scale / (float)LV_HITBOX_WU_PER_PIXEL;
    lgmK = (float)s_hitZoom * scale / (float)LV_HITBOX_WU_PER_PIXEL;
    now = (uint64_t)SDL_GetTicks();
    alpha = (float)lvHitboxPulseAlpha(now);
    lvHitboxDotColour(now, &hueR, &hueG, &hueB);

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColorFloat(sdlRenderer, (float)hueR, (float)hueG, (float)hueB, alpha);

    for (i = 0; i < s_hitBlastCount; i++) {
        float cx = dst->x + (s_hitBlast[i].x - src->x) * scale;
        float cy = dst->y + (s_hitBlast[i].y - src->y) * scale;
        LvHitDotRect d = lvHitboxDotRect(cx, cy, blastK);
        SDL_FRect r;
        r.x = d.x; r.y = d.y; r.w = d.w; r.h = d.h;
        SDL_RenderFillRect(sdlRenderer, &r);
    }
    for (i = 0; i < s_hitLgmCount; i++) {
        const LvHitLgmPos *h = &s_hitLgmPos[i];
        float tx = (float)lvHitboxLgmDotAt(h->sqX, h->bx, s_hitZoom);
        float ty = (float)lvHitboxLgmDotAt(h->sqY, h->by, s_hitZoom);
        float cx = dst->x + (tx - src->x) * scale;
        float cy = dst->y + (ty - src->y) * scale;
        LvHitDotRect d = lvHitboxDotRect(cx, cy, lgmK);
        SDL_FRect r;
        r.x = d.x; r.y = d.y; r.w = d.w; r.h = d.h;
        SDL_RenderFillRect(sdlRenderer, &r);
    }

    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

/* --- Server Check ------------------------------------------------------
 * What the server tested when a shell's blast came near a builder who was
 * out (lv_server_check.h, lv_screenServerChecks), drawn with the hit boxes
 * for LV_SC_SHOW_MS of playback time from the blast's first step. It fades
 * by playback time, so it stays as it is while playback is paused. For
 * each check:
 *   - the kill area of the rule, in the colour of the pulsing dot: the
 *     blast's square for a solid hit, else the circle or the box of
 *     lgm_blast_shape, cut by pill_range (lvServerCheckOpenArea);
 *   - a line from the blast to the place the server tested;
 *   - the tested place as an orange dot, the present place as an orange
 *     ring;
 *   - the label (lvServerCheckLabel) over the area.
 * Places are in world units: a world unit is zf / 16 target pixels, from
 * the view's top left square, as for the hit areas. */
#define LV_SC_TESTED_R      3.5f   /* the tested dot's radius, screen pixels */
#define LV_SC_PRESENT_IN    4.5f   /* the present ring's inner radius */
#define LV_SC_PRESENT_OUT   6.0f   /* the present ring's outer radius */
#define LV_SC_AREA_HALF_W   1.0f   /* half the width of the area's line */
static TTF_Font *lvPingNameFont(void);

/* An outline of the box (x0, y0) to (x1, y1), 2 * w pixels wide, in the
   draw colour. */
static void lvScOutlineRect(float x0, float y0, float x1, float y1, float w) {
    SDL_FRect r[4];
    r[0].x = x0 - w; r[0].y = y0 - w; r[0].w = x1 - x0 + 2.0f * w; r[0].h = 2.0f * w;
    r[1].x = x0 - w; r[1].y = y1 - w; r[1].w = x1 - x0 + 2.0f * w; r[1].h = 2.0f * w;
    r[2].x = x0 - w; r[2].y = y0 - w; r[2].w = 2.0f * w; r[2].h = y1 - y0 + 2.0f * w;
    r[3].x = x1 - w; r[3].y = y0 - w; r[3].w = 2.0f * w; r[3].h = y1 - y0 + 2.0f * w;
    SDL_RenderFillRects(sdlRenderer, r, 4);
}

static void lvDrawServerCheckOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LvServerCheck checks[LV_SC_MAX];
    LvServerCheckTexts t;
    uint32_t nowMs = 0;
    int n, i, j;
    BYTE offX = 0, offY = 0, zf;
    float scale, k, baseX, baseY;
    double hueR, hueG, hueB;
    SDL_Rect clip, oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;
    TTF_Font *font;

    if (!s_hitBoxes || sdlRenderer == NULL) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    /* Playback adds the checks on the timer thread, under the client
       mutex: copy them out under it. */
    lv_clientMutexWaitFor();
    n = lv_screenServerChecks(checks, LV_SC_MAX, &nowMs);
    lv_screenGetOffsets(&offX, &offY);
    lv_clientMutexRelease();
    if (n <= 0) return;

    zf = lv_windowGetZoomFactor();
    scale = dst->w / src->w;
    /* Screen pixels to one world unit, and the screen place of world unit
       0 on each axis. */
    k = (float)zf * scale / (float)LV_HITBOX_WU_PER_PIXEL;
    baseX = dst->x - src->x * scale - (float)offX * 256.0f * k;
    baseY = dst->y - src->y * scale - (float)offY * 256.0f * k;
    lvHitboxDotColour((uint64_t)SDL_GetTicks(), &hueR, &hueG, &hueB);

    t.lives = langGetText(STR_LV_SC_LIVES);
    t.dies = langGetText(STR_LV_SC_DIES);
    t.refused = langGetText(STR_LV_SC_REFUSED);
    t.notTested = langGetText(STR_LV_SC_NOT_TESTED);
    t.circleOut = langGetText(STR_LV_SC_CIRCLE_OUT);
    t.circleIn = langGetText(STR_LV_SC_CIRCLE_IN);
    t.boxOut = langGetText(STR_LV_SC_BOX_OUT);
    t.boxIn = langGetText(STR_LV_SC_BOX_IN);
    t.offSquare = langGetText(STR_LV_SC_OFF_SQUARE);
    t.onSquare = langGetText(STR_LV_SC_ON_SQUARE);
    t.rewind = langGetText(STR_LV_SC_REWIND);
    t.estimate = langGetText(STR_LV_SC_ESTIMATE);
    font = lvPingNameFont();

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);

    for (i = 0; i < n; i++) {
        const LvServerCheck *c = &checks[i];
        float fade = (float)lvServerCheckAlpha(c->startMs, nowMs);
        float bx = baseX + (float)c->blastX * k;
        float by = baseY + (float)c->blastY * k;
        float tx = baseX + (float)c->testedX * k;
        float ty = baseY + (float)c->testedY * k;
        float px = baseX + (float)c->presentX * k;
        float py = baseY + (float)c->presentY * k;
        float top = by;
        SDL_FColor area, orange;
        int r = 0, half = 0, above = 0;
        char label[160];

        if (fade <= 0.0f) continue;
        area.r = (float)hueR; area.g = (float)hueG; area.b = (float)hueB; area.a = fade;
        orange.r = 1.0f; orange.g = 0.55f; orange.b = 0.0f; orange.a = fade;

        /* The kill area. */
        SDL_SetRenderDrawColorFloat(sdlRenderer, area.r, area.g, area.b, area.a);
        if (c->solid) {
            float sx = baseX + (float)((c->blastX >> 8) << 8) * k;
            float sy = baseY + (float)((c->blastY >> 8) << 8) * k;
            lvScOutlineRect(sx, sy, sx + 256.0f * k, sy + 256.0f * k, LV_SC_AREA_HALF_W);
            top = sy;
        } else {
            lvServerCheckOpenArea(c->shape, c->pillRange, &r, &half);
            if (half > 0) {
                float h = (float)half * k;
                lvScOutlineRect(bx - h, by - h, bx + h, by + h, LV_SC_AREA_HALF_W);
                top = by - h;
            }
            if (r > 0) {
                float rr = (float)r * k;
                lvDrawRingBand(bx, by, rr - LV_SC_AREA_HALF_W, rr + LV_SC_AREA_HALF_W, area);
                if (by - rr < top) top = by - rr;
            }
        }

        /* The line, then the two places over it. A builder the server did
           not test has no tested place. */
        if (c->result != BUILDER_CHECK_NOT_TESTED) {
            SDL_SetRenderDrawColorFloat(sdlRenderer, 1.0f, 1.0f, 1.0f, 0.8f * fade);
            SDL_RenderLine(sdlRenderer, bx, by, tx, ty);
            lvDrawRingBand(tx, ty, 0.0f, LV_SC_TESTED_R, orange);
        }
        lvDrawRingBand(px, py, LV_SC_PRESENT_IN, LV_SC_PRESENT_OUT, orange);

        /* The label over the area. The labels of one blast go one over
           the other. */
        if (font == NULL) continue;
        for (j = 0; j < i; j++) {
            if (checks[j].blastX == c->blastX && checks[j].blastY == c->blastY &&
                checks[j].startMs == c->startMs) {
                above++;
            }
        }
        lvServerCheckLabel(c, &t, label, sizeof(label));
        if (label[0] != '\0') {
            SDL_Color col = { 255, 255, 255, 255 };
            SDL_Surface *s;
            SDL_Texture *tex;
            if (c->result == BUILDER_CHECK_DIES) {
                col.r = 255; col.g = 110; col.b = 110;
            } else if (c->result == BUILDER_CHECK_LIVES) {
                col.r = 120; col.g = 255; col.b = 120;
            }
            s = TTF_RenderText_Blended(font, label, 0, col);
            if (s == NULL) continue;
            tex = SDL_CreateTextureFromSurface(sdlRenderer, s);
            if (tex != NULL) {
                SDL_FRect d, back;
                d.w = (float)s->w;
                d.h = (float)s->h;
                d.x = SDL_floorf(bx - d.w * 0.5f);
                d.y = SDL_floorf(top - 4.0f - d.h - (float)above * (d.h + 2.0f));
                back.x = d.x - 3.0f;
                back.y = d.y - 1.0f;
                back.w = d.w + 6.0f;
                back.h = d.h + 2.0f;
                SDL_SetRenderDrawColorFloat(sdlRenderer, 0.0f, 0.0f, 0.0f, 0.6f * fade);
                SDL_RenderFillRect(sdlRenderer, &back);
                SDL_SetTextureAlphaModFloat(tex, fade);
                SDL_RenderTexture(sdlRenderer, tex, NULL, &d);
                SDL_DestroyTexture(tex);
            }
            SDL_DestroySurface(s);
        }
    }

    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

/* A number at the bottom right corner of each of n squares of the view
   (lvPillLabelLayout): white digits with a black edge, the builder
   marker's, drawn over the blit at the screen's own pixels so they are
   sharp and of a size to read at every zoom. The pillbox numbers and the
   base numbers both use it. Each number's place is worked out once, and
   lvBuilderDrawNumbers draws them all with one fill call a pass, the same
   code the game draws its pillbox and base numbers with. */
#define LV_MAP_NUMBERS_MAX ((MAX_PILLS > MAX_BASES) ? MAX_PILLS : MAX_BASES)
static void lvDrawMapNumbersOverBlit(const LvPillSpot *spots, int n, const SDL_FRect *src,
                                     const SDL_FRect *dst) {
    LvBuilderNumber nums[LV_MAP_NUMBERS_MAX];
    float scale, tilePx, pxScale, edge;
    int i, count = 0;
    BYTE zf;
    SDL_Rect clip, oldClip;
    bool hadClip;

    if (n <= 0) return;
    if (n > LV_MAP_NUMBERS_MAX) n = LV_MAP_NUMBERS_MAX;

    zf = lv_windowGetZoomFactor();
    scale = dst->w / src->w;
    tilePx = (float)(zf * TILE_SIZE_X) * scale;
    pxScale = lvDrawPixelScale();
    edge = lvTankBarPointsToPixels(LV_BUILDER_EDGE_POINTS, pxScale);

    /* The place of each number once, for both passes. */
    for (i = 0; i < n; i++) {
        LvBuilderNumber *num = &nums[count];
        LvPillLabelLayout l;
        float left = dst->x + ((float)(spots[i].viewX * zf * TILE_SIZE_X) - src->x) * scale;
        float top = dst->y + ((float)(spots[i].viewY * zf * TILE_SIZE_Y) - src->y) * scale;

        if (lvPillNumberText(spots[i].number, num->text, sizeof(num->text)) == 0) continue;
        l = lvPillLabelLayout(left, top, tilePx, pxScale, lvBuilderTextCells(num->text));
        if (!l.visible) continue;
        num->x = l.x;
        num->y = l.y;
        num->cell = l.cell;
        count++;
    }
    if (count <= 0) return;

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);

    /* Every edge first, then every white over them, so the edge of one
       number never covers the digits of a number beside it. One fill call
       a pass (lvBuilderDrawNumbers), the same code the game draws its
       pillbox and base numbers with. */
    lvBuilderDrawNumbers(sdlRenderer, nums, count, edge);

    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

/* The number of each pillbox that stands on the map (lvDrawMapNumbersOverBlit).
   A pillbox a tank carries has none. The list is the one at the playback
   time, copied out under the client mutex. */
static void lvDrawPillNumbersOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LvPillSpot spots[MAX_PILLS];
    int n;

    if (!s_pillNumbers) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    lv_clientMutexWaitFor();
    n = lv_screenPillSpots(spots, MAX_PILLS);
    lv_clientMutexRelease();
    lvDrawMapNumbersOverBlit(spots, n, src, dst);
}

/* The number of each base on the map (lvDrawMapNumbersOverBlit), in the
   same place and look as a pillbox's. The list is the one at the playback
   time, copied out under the client mutex. */
static void lvDrawBaseNumbersOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LvPillSpot spots[MAX_BASES];
    int n;

    if (!s_baseNumbers) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    lv_clientMutexWaitFor();
    n = lv_screenBaseSpots(spots, MAX_BASES);
    lv_clientMutexRelease();
    lvDrawMapNumbersOverBlit(spots, n, src, dst);
}

/* The four white corners of a mark (lvTankMarkLayout), 75% solid, cut to
   the view's picture, dst. */
static void lvDrawMarkCorners(const LvTankMark *m, const SDL_FRect *dst) {
    SDL_FRect r[8];
    SDL_Rect clip, oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;

    /* Each corner: an arm along the top or bottom, and one down or up
       the side. */
    r[0].x = m->x;                     r[0].y = m->y;                     r[0].w = m->arm;   r[0].h = m->thick;
    r[1].x = m->x;                     r[1].y = m->y;                     r[1].w = m->thick; r[1].h = m->arm;
    r[2].x = m->x + m->side - m->arm;   r[2].y = m->y;                     r[2].w = m->arm;   r[2].h = m->thick;
    r[3].x = m->x + m->side - m->thick; r[3].y = m->y;                     r[3].w = m->thick; r[3].h = m->arm;
    r[4].x = m->x;                     r[4].y = m->y + m->side - m->thick; r[4].w = m->arm;   r[4].h = m->thick;
    r[5].x = m->x;                     r[5].y = m->y + m->side - m->arm;   r[5].w = m->thick; r[5].h = m->arm;
    r[6].x = m->x + m->side - m->arm;   r[6].y = m->y + m->side - m->thick; r[6].w = m->arm;   r[6].h = m->thick;
    r[7].x = m->x + m->side - m->thick; r[7].y = m->y + m->side - m->arm;   r[7].w = m->thick; r[7].h = m->arm;

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)dst->x;
    clip.y = (int)dst->y;
    clip.w = (int)dst->w;
    clip.h = (int)dst->h;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(sdlRenderer, 255, 255, 255,
                           (Uint8)(LV_TANK_MARK_ALPHA * 255.0f + 0.5f));
    SDL_RenderFillRects(sdlRenderer, r, 8);
    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

/* The mark round the base under the mouse over the Tank panel's base bars:
   the selected tank's four corners, just outside the base's square. Only
   while the mouse stays there (lv_screenHoverBase): a base selected by a
   click on the map or in the HUD panel has none. It follows the tank mark's
   rule: none when the squares are too small to read. */
static void lvDrawBaseMarkOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    float scale, tilePx, pxScale, left, top;
    int vx = 0, vy = 0;
    bool shown;
    BYTE zf;
    LvTankMark m;

    if (src->w <= 0.0f || src->h <= 0.0f) return;
    lv_clientMutexWaitFor();
    shown = lv_screenSelectedBaseSquare(&vx, &vy);
    lv_clientMutexRelease();
    if (!shown) return;
    zf = lv_windowGetZoomFactor();
    scale = dst->w / src->w;
    tilePx = (float)(zf * TILE_SIZE_X) * scale;
    pxScale = lvDrawPixelScale();
    if (!lvTankBarsVisible(tilePx, pxScale)) return;
    left = dst->x + ((float)(vx * zf * TILE_SIZE_X) - src->x) * scale;
    top = dst->y + ((float)(vy * zf * TILE_SIZE_Y) - src->y) * scale;
    m = lvTankMarkLayout(left, top, tilePx, pxScale);
    lvDrawMarkCorners(&m, dst);
}

/* The mark round the selected tank: four corners just outside its picture,
   white, 75% solid. It is drawn over the blit like the bars, with the same
   sums for the place, so it stays on its tank. It follows the rules of the
   bars: none for a dead tank, none for a tank the view does not draw, none
   when the squares are too small, and only in the viewer's own window. */
static void lvDrawTankMarkOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    LogViewerState *lv = lv_screenGetState();
    float scale, tilePx, pxScale;
    int i, selected;
    bool alive;

    if (s_tankBarCount == 0 || lv == NULL) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    lv_clientMutexWaitFor();
    selected = lv_screenSelectedTank();
    alive = (selected >= 0) ? lv->gameViewHud[selected].alive : FALSE;
    lv_clientMutexRelease();
    if (selected < 0 || !alive) return;
    scale = dst->w / src->w;
    tilePx = (float)TILE_SIZE_X * scale;
    pxScale = lvDrawPixelScale();
    if (!lvTankBarsVisible(tilePx, pxScale)) return;

    for (i = 0; i < s_tankBarCount; i++) {
        LvTankMark m;
        if (s_tankBarPos[i].slot != (BYTE)selected) continue;
        m = lvTankMarkLayout(dst->x + ((float)s_tankBarPos[i].x - src->x) * scale,
                             dst->y + ((float)s_tankBarPos[i].y - src->y) * scale,
                             tilePx, pxScale);
        lvDrawMarkCorners(&m, dst);
        break;
    }
}

/* --- The ring round the place of an event the user went to ----------------
   A click on a line of the Events panel, or on a marker over the seek bar,
   takes playback to the event. The ring shows where on the map it happened:
   it closes in on the event's square twice over and fades, in LV_FLASH_MS
   of real time (lv_event_flash.h), so it runs with playback stopped too. The viewer's loop draws a frame every time round, and each
   frame comes through the blit, so the ring needs no redraw of its own.

   One ring at a time: a new click starts it again from the new place. It
   ends early when playback is moved by anything else (the seek count has
   moved on). It is in the viewer's own window, in the overview and in the
   game view: not embedded, not in a saved picture. A place the view does
   not show gets an arrow at the view's edge (lv_drawEventFlashAt). */
static struct {
    bool     on;
    int      mapX, mapY;
    int      team;       /* -1: no team, a white ring */
    Uint64   startMs;    /* SDL_GetTicks at the click */
    uint32_t seekSerial; /* lv_screenSeekSerial just after the jump */
} s_eventFlash;

void lv_drawEventFlashStart(int mapX, int mapY, int team) {
    s_eventFlash.on = true;
    s_eventFlash.mapX = mapX;
    s_eventFlash.mapY = mapY;
    s_eventFlash.team = team;
    s_eventFlash.startMs = SDL_GetTicks();
    s_eventFlash.seekSerial = lv_screenSeekSerial();
}

void lv_drawEventFlashCancel(void) {
    s_eventFlash.on = false;
}

int lv_drawEventFlashActive(void) {
    return s_eventFlash.on ? 1 : 0;
}

/* One band of the ring: the part between two radii, as a strip of
   triangles. */
#define LV_FLASH_SEGMENTS 48

#if defined(LV_SCENE3D)
/* Set by the 3D view's overlays while they draw the ring: the ring then lies
   on the ground of the scene, each point of it put through the camera, in
   place of a circle on the screen. NULL everywhere else. */
static const struct Scene3dView *s_ringGroundView = NULL;
static float s_ringGroundX = 0.0f, s_ringGroundY = 0.0f; /* the scene's corner */
static float s_ringGroundSquarePx = 1.0f; /* pixels to a map square at the place */
static bool lvRingGroundPoint(float c, float s, float r, float *x, float *y);
#endif

/* One point of the ring: r pixels from the middle the way (c, s). */
static void lvRingPoint(float cx, float cy, float c, float s, float r,
                        SDL_FPoint *out) {
    out->x = cx + c * r;
    out->y = cy + s * r;
#if defined(LV_SCENE3D)
    if (s_ringGroundView != NULL) {
        float x = 0.0f, y = 0.0f;
        if (lvRingGroundPoint(c, s, r, &x, &y)) {
            out->x = x;
            out->y = y;
        }
    }
#endif
}

static void lvDrawRingBand(float cx, float cy, float rIn, float rOut, SDL_FColor col) {
    SDL_Vertex v[(LV_FLASH_SEGMENTS + 1) * 2];
    int idx[LV_FLASH_SEGMENTS * 6];
    int i;

    if (rIn < 0.0f) rIn = 0.0f;
    if (rOut <= rIn) return;
    for (i = 0; i <= LV_FLASH_SEGMENTS; i++) {
        float a = (float)i * (2.0f * SDL_PI_F / (float)LV_FLASH_SEGMENTS);
        float c = SDL_cosf(a), s = SDL_sinf(a);
        lvRingPoint(cx, cy, c, s, rIn, &v[i * 2].position);
        v[i * 2].color = col;
        v[i * 2].tex_coord.x = 0.0f;
        v[i * 2].tex_coord.y = 0.0f;
        lvRingPoint(cx, cy, c, s, rOut, &v[i * 2 + 1].position);
        v[i * 2 + 1].color = col;
        v[i * 2 + 1].tex_coord.x = 0.0f;
        v[i * 2 + 1].tex_coord.y = 0.0f;
    }
    for (i = 0; i < LV_FLASH_SEGMENTS; i++) {
        idx[i * 6 + 0] = i * 2;
        idx[i * 6 + 1] = i * 2 + 1;
        idx[i * 6 + 2] = i * 2 + 2;
        idx[i * 6 + 3] = i * 2 + 1;
        idx[i * 6 + 4] = i * 2 + 3;
        idx[i * 6 + 5] = i * 2 + 2;
    }
    SDL_RenderGeometry(sdlRenderer, NULL, v, (LV_FLASH_SEGMENTS + 1) * 2, idx,
                       LV_FLASH_SEGMENTS * 6);
}

/* A filled triangle in one colour. */
static void lvDrawFlashTriangle(float ax, float ay, float bx, float by, float cx,
                                float cy, SDL_FColor col) {
    SDL_Vertex v[3];
    int i;
    v[0].position.x = ax; v[0].position.y = ay;
    v[1].position.x = bx; v[1].position.y = by;
    v[2].position.x = cx; v[2].position.y = cy;
    for (i = 0; i < 3; i++) {
        v[i].color = col;
        v[i].tex_coord.x = 0.0f;
        v[i].tex_coord.y = 0.0f;
    }
    SDL_RenderGeometry(sdlRenderer, NULL, v, 3, NULL, 0);
}

/* Draw the ring for a view of the map: (cx, cy) is where the middle of the
   event's square is on the screen, in pixels, tilePx the side of a map
   square there, and view the part of the screen the map is in. When the
   middle is outside the view (the view follows a tank and could not move to
   the event) an arrow at the view's edge points to the place instead, and
   pulses as the ring does. Both hosts of a view call this: the overview's
   blit below and the game view (game_view.c). */
void lv_drawEventFlashAt(float cx, float cy, float tilePx, const SDL_Rect *view) {
    LogViewerState *lv = lv_screenGetState();
    Uint64 now;
    uint32_t elapsed;
    float pxScale, radius, alpha, half, darkW;
    float ex = 0.0f, ey = 0.0f, dx = 0.0f, dy = 0.0f;
    SDL_Rect oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    SDL_FColor white, dark, team;
    bool hasTeam;

    if (!s_eventFlash.on || view == NULL) return;
    now = SDL_GetTicks();
    elapsed = (now > s_eventFlash.startMs) ? (uint32_t)(now - s_eventFlash.startMs) : 0u;
    if (lv == NULL || !lv->isLoaded || !lvFlashActive(elapsed) ||
        s_eventFlash.seekSerial != lv_screenSeekSerial()) {
        s_eventFlash.on = false;
        return;
    }
    if (view->w <= 0 || view->h <= 0 || tilePx <= 0.0f) return;

    pxScale = lvDrawPixelScale();
    radius = lvFlashRadiusTiles(elapsed) * tilePx;
    alpha = lvFlashAlpha(elapsed);
    darkW = LV_FLASH_DARK_PT * pxScale;

    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    SDL_SetRenderClipRect(sdlRenderer, view);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);

    white.r = 1.0f; white.g = 1.0f; white.b = 1.0f; white.a = alpha;
    /* A dark line each side, so the ring shows on pale ground too. */
    dark.r = 0.0f; dark.g = 0.0f; dark.b = 0.0f; dark.a = alpha * LV_FLASH_DARK_ALPHA;
    hasTeam = s_eventFlash.team >= 0;
    team = white;
    if (hasTeam) {
        /* The colour is the one the panels give the team. */
        lv_drawTeamPanelColour(lv_screenTeamColour(s_eventFlash.team),
                               &team.r, &team.g, &team.b);
        team.a = alpha;
    }

    if (lvFlashEdgeArrow(cx, cy, (float)view->x, (float)view->y,
                         (float)(view->x + view->w), (float)(view->y + view->h),
                         LV_FLASH_ARROW_INSET_PT * pxScale, &ex, &ey, &dx, &dy)) {
        /* The place is outside the view: an arrow with its point at the
           edge. It moves in and out a little with the pulse. A dark arrow a
           little larger is under the white one, and the team's colour, when
           there is one, is a smaller arrow inside it. */
        float len = LV_FLASH_ARROW_LEN_PT * pxScale;
        float wid = LV_FLASH_ARROW_WIDTH_PT * pxScale * 0.5f;
        float back = (lvFlashRadiusTiles(elapsed) - LV_FLASH_END_TILES) /
                     (LV_FLASH_RADIUS_TILES - LV_FLASH_END_TILES) * len * 0.5f;
        float tx = ex - dx * back, ty = ey - dy * back;
        float bx = tx - dx * len, by = ty - dy * len;
        float nx = -dy, ny = dx;
        float grow = darkW * 2.0f;
        lvDrawFlashTriangle(tx + dx * grow, ty + dy * grow,
                            bx - dx * darkW + nx * (wid + grow), by - dy * darkW + ny * (wid + grow),
                            bx - dx * darkW - nx * (wid + grow), by - dy * darkW - ny * (wid + grow),
                            dark);
        lvDrawFlashTriangle(tx, ty, bx + nx * wid, by + ny * wid,
                            bx - nx * wid, by - ny * wid, white);
        if (hasTeam) {
            float in = LV_FLASH_WHITE_PT * pxScale;
            float tLen = len - in * 3.0f, tWid = wid - in * 1.5f;
            if (tLen > 0.0f && tWid > 0.0f) {
                float sx = tx - dx * in * 2.0f, sy = ty - dy * in * 2.0f;
                float cbx = sx - dx * tLen, cby = sy - dy * tLen;
                lvDrawFlashTriangle(sx, sy, cbx + nx * tWid, cby + ny * tWid,
                                    cbx - nx * tWid, cby - ny * tWid, team);
            }
        }
    } else if (hasTeam) {
        /* A white band outside, the team's colour inside it. */
        float whiteW = LV_FLASH_WHITE_PT * pxScale;
        float teamW = LV_FLASH_TEAM_PT * pxScale;
        half = (whiteW + teamW) * 0.5f;
        lvDrawRingBand(cx, cy, radius - half - darkW, radius + half + darkW, dark);
        lvDrawRingBand(cx, cy, radius + half - whiteW, radius + half, white);
        lvDrawRingBand(cx, cy, radius - half, radius - half + teamW, team);
    } else {
        half = LV_FLASH_RING_PT * pxScale * 0.5f;
        lvDrawRingBand(cx, cy, radius - half - darkW, radius + half + darkW, dark);
        lvDrawRingBand(cx, cy, radius - half, radius + half, white);
    }

    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
}

/* ---- Map pings on the overview map ---------------------------------------
   The game view draws the pings of the log with the game's own marker
   (gv_drawPings). The overview map does the same, over the blit: the marker
   is drawn at the size the map square has on the window, so it is sharp at
   every zoom. lv_screenGetPings gives the pings that are on the map at the
   playback's time now and the age of each, and the marker's animation is
   worked out from the age alone, so it is the game's at any playback speed,
   stands still when playback is paused, and is part way through after a
   jump into the middle of it. */

/* The font of the sender's name under a marker: the tank names' face, at the
   game's size for the display. Its own, since the tank names' font changes
   size with the zoom and is not there at all while the names are drawn into
   the target. */
static TTF_Font *s_pingNameFont = NULL;
static int       s_pingNameFontPx = 0;

static void lvFlushPingNames(void) {
    /* The textures first: they were made from the font. */
    lv_drawOverviewPingsFlush();
    if (s_pingNameFont != NULL) TTF_CloseFont(s_pingNameFont);
    s_pingNameFont = NULL;
    s_pingNameFontPx = 0;
}

static TTF_Font *lvPingNameFont(void) {
    int px = (int)SDL_lroundf((float)LV_TANK_LABEL_PX * lvDrawPixelScale());
    if (px < LV_TANK_LABEL_MIN_PX) px = LV_TANK_LABEL_MIN_PX;
    if (px != s_pingNameFontPx) {
        const char *base = SDL_GetBasePath();
        char path[1024];
        lvFlushPingNames();
        SDL_snprintf(path, sizeof(path), "%sdata/fonts/SarasaMonoSlabJ-Regular.ttf",
                     base ? base : "./");
        s_pingNameFont = TTF_OpenFont(path, (float)px);
        s_pingNameFontPx = px;
    }
    return s_pingNameFont;
}

/* Draw the pings over the blit: src is the slice of the target the blit
   took, dst where it went. The place is worked out as the ring of an event
   works out its own (lvDrawEventFlashOverBlit). */
static void lvDrawPingsOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    float scale, tilePx;
    BYTE offX = 0, offY = 0;
    BYTE zoomFactor;
    SDL_Rect clip, oldClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    bool hadClip = FALSE;
    bool begun = FALSE;
    LvPingShown pings[LV_PING_SHOWN_MAX];
    char names[LV_PING_SHOWN_MAX][PLAYER_NAME_LEN];
    int count, i;

    if (sdlRenderer == NULL) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    scale = dst->w / src->w;
    zoomFactor = lv_windowGetZoomFactor();
    tilePx = (float)(zoomFactor * TILE_SIZE_X) * scale;
    /* Playback writes the ping store and the player names on the timer
       thread, under the client mutex. Copy them out under the same mutex
       (recursive, as the tank bars above say) and draw from the copy. */
    lv_clientMutexWaitFor();
    lv_screenGetOffsets(&offX, &offY);
    count = lv_screenGetPings(pings, LV_PING_SHOWN_MAX);
    for (i = 0; i < count; i++) {
        names[i][0] = '\0';
        lv_playersGetPlayerName(pings[i].sender, names[i], sizeof(names[i]));
    }
    lv_clientMutexRelease();

    for (i = 0; i < count; i++) {
        BYTE sender = pings[i].sender, kind = pings[i].kind;
        uint16_t wx = pings[i].worldX, wy = pings[i].worldY;
        uint32_t ageMs = pings[i].ageMs;
        float cx, cy;

        if (!begun) {
            /* Only when there is a ping to draw: most frames have none. The
               marker stays on the map, and off the sidebars beside it. */
            begun = TRUE;
            hadClip = SDL_RenderClipEnabled(sdlRenderer);
            SDL_GetRenderClipRect(sdlRenderer, &oldClip);
            SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
            clip.x = (int)dst->x;
            clip.y = (int)dst->y;
            clip.w = (int)dst->w;
            clip.h = (int)dst->h;
            SDL_SetRenderClipRect(sdlRenderer, &clip);
        }
        /* World units are 256 to a map square; the marker names the square
           the ping is in, so it goes on the middle of that square. */
        cx = ((float)((int)(wx >> 8) - (int)offX) + 0.5f) * (float)(zoomFactor * TILE_SIZE_X);
        cy = ((float)((int)(wy >> 8) - (int)offY) + 0.5f) * (float)(zoomFactor * TILE_SIZE_Y);
        cx = dst->x + (cx - src->x) * scale;
        cy = dst->y + (cy - src->y) * scale;
        lv_drawOverviewPing(cx, cy, tilePx, kind, sender, names[i], ageMs,
                            lvPingNameFont());
    }
    if (begun) {
        SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
        SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);
    }
}

/* The place of the ring, as a map square; 0 when no ring is on. For a host
   that works out where the square is on its own screen (the game view). */
int lv_drawEventFlashCell(int *mapX, int *mapY) {
    if (!s_eventFlash.on) return 0;
    if (mapX != NULL) *mapX = s_eventFlash.mapX;
    if (mapY != NULL) *mapY = s_eventFlash.mapY;
    return 1;
}

/* Draw the ring over the blit: src is the slice of the target the blit took,
   dst where it went. The place is worked out as the blit works out a tank's:
   a map square is (square - view offset) squares into the target. */
static void lvDrawEventFlashOverBlit(const SDL_FRect *src, const SDL_FRect *dst) {
    float scale, cx, cy;
    BYTE offX = 0, offY = 0;
    BYTE zoomFactor;
    SDL_Rect view;

    if (!s_eventFlash.on) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;

    scale = dst->w / src->w;
    zoomFactor = lv_windowGetZoomFactor();
    lv_screenGetOffsets(&offX, &offY);
    /* The middle of the event's square, in the target and then on screen. */
    cx = ((float)(s_eventFlash.mapX - (int)offX) + 0.5f) * (float)(zoomFactor * TILE_SIZE_X);
    cy = ((float)(s_eventFlash.mapY - (int)offY) + 0.5f) * (float)(zoomFactor * TILE_SIZE_Y);
    cx = dst->x + (cx - src->x) * scale;
    cy = dst->y + (cy - src->y) * scale;
    view.x = (int)dst->x;
    view.y = (int)dst->y;
    view.w = (int)dst->w;
    view.h = (int)dst->h;
    if (!g_embedded) {
        /* The arrow for a place off the view goes at the edge of the map
           that shows, not under a sidebar whose unused part is clear. */
        int fullL = 0, fullT = 0, fullR = 0, fullB = 0;
        int mapL = 0, mapT = 0, mapR = 0, mapB = 0;
        float pxScale = lvDrawPixelScale();
        int inL, inT, inR, inB;
        lv_imgui_dock_margins(&fullL, &fullT, &fullR, &fullB);
        lv_imgui_dock_map_margins(&mapL, &mapT, &mapR, &mapB);
        inL = (int)((float)(fullL - mapL) * pxScale);
        inT = (int)((float)(fullT - mapT) * pxScale);
        inR = (int)((float)(fullR - mapR) * pxScale);
        inB = (int)((float)(fullB - mapB) * pxScale);
        if (inL + inR < view.w && inT + inB < view.h) {
            view.x += inL;
            view.y += inT;
            view.w -= inL + inR;
            view.h -= inT + inB;
        }
    }
    lv_drawEventFlashAt(cx, cy, (float)(zoomFactor * TILE_SIZE_X) * scale, &view);
}

/* The slot of the tank drawn at a point of the window, or -1 for none. The
   point is in points, as the mouse is. The test is against where the last
   blit put each tank's picture (lv_tank_pick.h): a tank the view does not
   draw is not in that list, and a dead one is passed over. */
int lv_drawTankAtPoint(float xPoints, float yPoints) {
    LogViewerState *lv = lv_screenGetState();
    LvTankPickBox boxes[MAX_TANKS];
    float scale, tilePx, pxScale, px, py;
    int i, found;

    if (!s_blitKnown || lv == NULL || s_tankBarCount == 0) return -1;
    if (s_blitSrc.w <= 0.0f || s_blitDst.w <= 0.0f) return -1;
    pxScale = lvDrawPixelScale();
    px = xPoints * pxScale;
    py = yPoints * pxScale;
    if (px < s_blitDst.x || py < s_blitDst.y ||
        px >= s_blitDst.x + s_blitDst.w || py >= s_blitDst.y + s_blitDst.h) {
        return -1;
    }
    scale = s_blitDst.w / s_blitSrc.w;
    tilePx = (float)TILE_SIZE_X * scale;
    lv_clientMutexWaitFor();
    for (i = 0; i < s_tankBarCount; i++) {
        BYTE slot = s_tankBarPos[i].slot;
        boxes[i].x = s_blitDst.x + ((float)s_tankBarPos[i].x - s_blitSrc.x) * scale;
        boxes[i].y = s_blitDst.y + ((float)s_tankBarPos[i].y - s_blitSrc.y) * scale;
        boxes[i].slot = slot;
        boxes[i].pickable = (slot < MAX_TANKS) && lv->gameViewHud[slot].alive &&
                            lv_playersIsInUse(slot) == TRUE;
    }
    lv_clientMutexRelease();
    found = lvTankPick(boxes, s_tankBarCount, px, py, tilePx, pxScale);
    return (found >= 0) ? boxes[found].slot : -1;
}

/*********************************************************
*NAME:          lv_drawBlitGameTexture
*PURPOSE:
*  Blits the game render texture to the screen without
*  re-rendering the game. Used when the game state hasn't
*  changed but we need to display the last frame.
*********************************************************/
void lv_drawBlitGameTexture(void) {
    if (!textureTarget || !sdlRenderer) return;
    /* Embedded: the host owns the blit (see lv_drawMainScreen). */
    if (g_embedded) return;

    lvDrawBlitTargetToWindow();
}

/*********************************************************
*NAME:          lv_drawGetSDLWindow
*PURPOSE:
*  Returns the SDL window handle for ImGui integration
*********************************************************/
SDL_Window* lv_drawGetSDLWindow(void) {
    return sdlWindow;
}

/*********************************************************
*NAME:          lv_drawGetSDLRenderer
*PURPOSE:
*  Returns the SDL renderer handle for ImGui integration
*********************************************************/
SDL_Renderer* lv_drawGetSDLRenderer(void) {
    return sdlRenderer;
}

/* The GPU device behind the renderer, which the 3D view draws with. NULL on
 * any renderer but SDL's GPU one: the standalone viewer started without
 * WINBOLO_GPU_RENDERER=1, or a host whose own renderer is not the GPU one. */
SDL_GPUDevice* lv_drawGetGpuDevice(void) {
    return (sdlRenderer != NULL) ? SDL_GetGPURendererDevice(sdlRenderer) : NULL;
}

/*********************************************************
*NAME:          lv_drawGetGameTexture
*PURPOSE:
*  Returns the game render texture for ImGui viewport display
*********************************************************/
SDL_Texture* lv_drawGetGameTexture(void) {
    return textureTarget;
}

/* Tile atlas accessor — exposes the unified SVG/PNG/BMP atlas built by
 * buildTileAtlas() so the standalone game-view path can route it through
 * mapview.c's MapViewCtx. */
SDL_Texture* lv_drawGetTilesTexture(void) {
    return textureTiles;
}

/* The strip of grey status shapes built beside the atlas (buildHudShapes).
 * NULL until the setup has run and when the strip could not be made. */
SDL_Texture* lv_drawGetHudShapesTexture(void) {
    return textureHudShapes;
}

/* The game's background picture, the one the game client draws its status
 * column from. Loaded from data/background.bmp beside the program the first
 * time it is asked for. NULL before the renderer exists and when the file
 * is not there; the load is tried once. */
SDL_Texture* lv_drawGetStatusBackgroundTexture(void) {
    if (textureStatusBackground == NULL && !statusBackgroundTried && sdlRenderer != NULL) {
        const char *basePath = SDL_GetBasePath();
        char path[1024];
        statusBackgroundTried = true;
        if (basePath != NULL) {
            SDL_snprintf(path, sizeof(path), "%sdata/background.bmp", basePath);
            textureStatusBackground = sdlLoadBmpAsTexture(sdlRenderer, path);
        }
        if (textureStatusBackground == NULL) {
            textureStatusBackground = sdlLoadBmpAsTexture(sdlRenderer, "data/background.bmp");
        }
        if (textureStatusBackground != NULL) {
            SDL_SetTextureScaleMode(textureStatusBackground, SDL_SCALEMODE_NEAREST);
        }
    }
    return textureStatusBackground;
}

/* Atlas is always built at scale 1 (see buildTileAtlas()) — the blit-time
 * scaling is in the texture target, not the source atlas. */
int lv_drawGetSheetScale(void) {
    return 1;
}

#if defined(LV_SCENE3D)
/* The fewest points a map square counts as when the event's ring is sized. */
#define LV_VIEW3D_RING_MIN_SQUARE_PT 9.0f

/* ---- The overlays over the 3D view ----------------------------------------
   What the 2D map draws over its blit, drawn over the 3D scene: the same
   lists, read the same way, with each place put through the view's camera
   (scene3dViewProject) in place of the blit's sums. The scene lies over
   (rx, ry), rw x rh, in framebuffer pixels. The players' names are the
   host's (imgui_game_viewport.cpp). */
#include "../gui/sdl3/scene3d/scene3d_view.h"

/* A point of the event's ring on the ground of the scene: r pixels at the
   place's own scale, as map squares from the middle of the event's square. */
static bool lvRingGroundPoint(float c, float s, float r, float *x, float *y) {
    float squares = r / s_ringGroundSquarePx;
    if (!scene3dViewProject(s_ringGroundView,
                            (float)s_eventFlash.mapX + 0.5f + c * squares,
                            (float)s_eventFlash.mapY + 0.5f + s * squares,
                            0.05f, x, y)) {
        return FALSE;
    }
    *x += s_ringGroundX;
    *y += s_ringGroundY;
    return TRUE;
}

/* A point `lift` squares over the ground of the map, as a pixel of the
   window. FALSE when it is behind the camera. */
static bool lvView3dPoint(const Scene3dView *view, float rx, float ry,
                          float mapX, float mapY, float lift, float *x,
                          float *y) {
    if (!scene3dViewProject(view, mapX, mapY, lift, x, y)) return FALSE;
    *x += rx;
    *y += ry;
    return TRUE;
}

/* How many pixels a map square measures on the window at a place: the
   longer of its two sides as the camera draws them. 0 when it cannot be
   told. */
static float lvView3dSquarePx(const Scene3dView *view, float mapX, float mapY) {
    float x0, y0, x1, y1, x2, y2, a, b;
    if (!scene3dViewProject(view, mapX - 0.5f, mapY - 0.5f, 0.0f, &x0, &y0) ||
        !scene3dViewProject(view, mapX + 0.5f, mapY - 0.5f, 0.0f, &x1, &y1) ||
        !scene3dViewProject(view, mapX - 0.5f, mapY + 0.5f, 0.0f, &x2, &y2)) {
        return 0.0f;
    }
    a = SDL_sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
    b = SDL_sqrtf((x2 - x0) * (x2 - x0) + (y2 - y0) * (y2 - y0));
    return a > b ? a : b;
}

/* One side of a region, from one corner to the next, a square at a time so
   it follows the ground and stops where it passes behind the camera. */
static void lvView3dRegionSide(const Scene3dView *view, float rx, float ry,
                               float ax, float ay, float bx, float by) {
    float len = SDL_fabsf(bx - ax) + SDL_fabsf(by - ay);
    int steps = (int)len, i;
    if (steps < 1) steps = 1;
    for (i = 0; i < steps; i++) {
        float t0 = (float)i / (float)steps, t1 = (float)(i + 1) / (float)steps;
        float x0, y0, x1, y1;
        if (!lvView3dPoint(view, rx, ry, ax + (bx - ax) * t0, ay + (by - ay) * t0,
                           0.06f, &x0, &y0) ||
            !lvView3dPoint(view, rx, ry, ax + (bx - ax) * t1, ay + (by - ay) * t1,
                           0.06f, &x1, &y1)) {
            continue;
        }
        SDL_RenderLine(sdlRenderer, x0, y0, x1, y1);
        SDL_RenderLine(sdlRenderer, x0, y0 + 1.0f, x1, y1 + 1.0f);
    }
}

void lv_drawView3dOverlays(const Scene3dView *view, float rx, float ry,
                           float rw, float rh) {
    LogViewerState *lv = lv_screenGetState();
    SDL_Rect clip, oldClip;
    bool hadClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    Uint8 oldR, oldG, oldB, oldA;
    float pxScale = lvDrawPixelScale();
    float edge = lvTankBarPointsToPixels(LV_BUILDER_EDGE_POINTS, pxScale);
    float cell = lvTankBarPointsToPixels(1.5f, pxScale);
    const Scene3dViewTank *tanks = scene3dViewTanks(view);
    int tankCount = scene3dViewTankCount(view);
    int i, pass;

    if (view == NULL || lv == NULL || sdlRenderer == NULL || !lv->isLoaded ||
        rw < 1.0f || rh < 1.0f) {
        return;
    }
    hadClip = SDL_RenderClipEnabled(sdlRenderer);
    SDL_GetRenderClipRect(sdlRenderer, &oldClip);
    clip.x = (int)rx;
    clip.y = (int)ry;
    clip.w = (int)rw;
    clip.h = (int)rh;
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_GetRenderDrawBlendMode(sdlRenderer, &oldBlend);
    SDL_GetRenderDrawColor(sdlRenderer, &oldR, &oldG, &oldB, &oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);

    /* The recording's declared regions, while Options -> Regions is on: the
       outline on the ground and the name at its first corner. */
    {
        const LvScripts *scripts = lv_screenGetScripts();
        int count = (lv_g_show_regions && scripts != NULL) ? scripts->regionCount : 0;
        if (count > LV_SCRIPTS_REGIONS_MAX) count = LV_SCRIPTS_REGIONS_MAX;
        for (i = 0; i < count; i++) {
            const LvScriptRegion *r = &scripts->regions[i];
            LvRegionName *label = &lvRegionNames[i];
            float x0 = (float)r->x, y0 = (float)r->y;
            float x1 = x0 + (float)r->w, y1 = y0 + (float)r->h;
            float nx, ny;
            SDL_SetRenderDrawColor(sdlRenderer, LV_REGION_COLOUR_R, LV_REGION_COLOUR_G,
                                   LV_REGION_COLOUR_B, 255);
            lvView3dRegionSide(view, rx, ry, x0, y0, x1, y0);
            lvView3dRegionSide(view, rx, ry, x1, y0, x1, y1);
            lvView3dRegionSide(view, rx, ry, x1, y1, x0, y1);
            lvView3dRegionSide(view, rx, ry, x0, y1, x0, y0);
            if (label->tex == NULL || SDL_strcmp(label->name, r->name) != 0) {
                if (label->tex != NULL) SDL_DestroyTexture(label->tex);
                label->tex = lv_drawRegionName(sdlRenderer, labelFont, r->name,
                                               &label->w, &label->h);
                SDL_strlcpy(label->name, r->name, sizeof(label->name));
            }
            if (label->tex != NULL &&
                lvView3dPoint(view, rx, ry, x0, y0, 0.06f, &nx, &ny)) {
                SDL_FRect back, dst;
                dst.x = SDL_floorf(nx) + 3.0f;
                dst.y = SDL_floorf(ny) + 2.0f;
                dst.w = (float)label->w;
                dst.h = (float)label->h;
                back = dst;
                back.x -= 1.0f;
                back.w += 2.0f;
                SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, LV_REGION_LABEL_BACK);
                SDL_RenderFillRect(sdlRenderer, &back);
                SDL_RenderTexture(sdlRenderer, label->tex, NULL, &dst);
            }
        }
    }

    /* The scenario's markers, each on the middle of its square. */
    {
        uint32_t now = (uint32_t)SDL_GetTicks();
        BYTE id;
        for (id = 0; id < SCN_MARKERS_MAX; id++) {
            BYTE mx, my, colour;
            float cx, cy, side;
            if (!lv_screenMarkerPlace(id, &mx, &my, &colour)) continue;
            if (!lvView3dPoint(view, rx, ry, (float)mx + 0.5f, (float)my + 0.5f,
                               0.0f, &cx, &cy)) {
                continue;
            }
            side = lvView3dSquarePx(view, (float)mx + 0.5f, (float)my + 0.5f);
            if (side < 6.0f) side = 6.0f;
            lv_drawScnMarker(sdlRenderer, colour, cx, cy, side, side, now);
        }
        SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    }

    /* The number of each pillbox that stands on the map, over its top. */
    if (s_pillNumbers) {
        LvPillSpot spots[MAX_PILLS];
        char texts[MAX_PILLS][LV_PILL_NUMBER_TEXT_MAX];
        SDL_FRect boxes[MAX_PILLS];
        float nearness[MAX_PILLS];
        bool shown[MAX_PILLS], placed[MAX_PILLS];
        BYTE offX = 0, offY = 0;
        int n;
        lv_clientMutexWaitFor();
        n = lv_screenPillSpots(spots, MAX_PILLS);
        lv_screenGetOffsets(&offX, &offY);
        lv_clientMutexRelease();
        SDL_memset(placed, 0, sizeof(placed));
        /* Where each number goes, and how large its pillbox's square is in
           the picture, which is larger the nearer the camera it stands. */
        for (i = 0; i < n; i++) {
            float mx = (float)(spots[i].viewX + (int)offX) + 0.5f;
            float my = (float)(spots[i].viewY + (int)offY) + 0.5f;
            float x, y, w;
            shown[i] = FALSE;
            if (lvPillNumberText(spots[i].number, texts[i], sizeof(texts[i])) == 0) continue;
            if (!lvView3dPoint(view, rx, ry, mx, my, 0.85f, &x, &y)) continue;
            w = (float)lvBuilderTextCells(texts[i]) * cell;
            boxes[i].x = SDL_floorf(x - w * 0.5f);
            boxes[i].y = SDL_floorf(y - cell * 5.0f);
            boxes[i].w = w;
            boxes[i].h = cell * 5.0f;
            if (boxes[i].x + boxes[i].w < rx || boxes[i].x > rx + rw ||
                boxes[i].y + boxes[i].h < ry || boxes[i].y > ry + rh) {
                continue;
            }
            nearness[i] = lvView3dSquarePx(view, mx, my);
            /* A low camera looks along the ground, and the numbers of
               everything far off would stand in a row under the horizon: a
               pillbox whose square is drawn smaller than a twentieth of the
               picture's width goes without its number there. */
            if (scene3dViewSlide(view) < 0.6f && nearness[i] < rw / 20.0f) continue;
            shown[i] = TRUE;
        }
        /* The nearest pillbox keeps its number; one further off whose number
           would lie on a number already kept goes without. */
        for (;;) {
            int best = -1, k;
            SDL_FRect grown;
            for (i = 0; i < n; i++) {
                if (shown[i] && !placed[i] &&
                    (best < 0 || nearness[i] > nearness[best])) {
                    best = i;
                }
            }
            if (best < 0) break;
            placed[best] = TRUE;
            grown = boxes[best];
            grown.x -= cell * 2.0f;
            grown.w += cell * 4.0f;
            grown.y -= cell;
            grown.h += cell * 2.0f;
            for (k = 0; k < n; k++) {
                if (k != best && shown[k] && placed[k] &&
                    SDL_HasRectIntersectionFloat(&grown, &boxes[k])) {
                    shown[best] = FALSE;
                    break;
                }
            }
        }
        for (pass = 0; pass < 2; pass++) {
            LvBuilderColour c = (pass == 0) ? lvBuilderEdgeColour()
                                            : lvBuilderMarkColour(false, 0);
            SDL_SetRenderDrawColorFloat(sdlRenderer, c.r, c.g, c.b, c.a);
            for (i = 0; i < n; i++) {
                if (!shown[i]) continue;
                lvDrawBuilderText(texts[i], boxes[i].x, boxes[i].y, cell,
                                  (pass == 0) ? edge : 0.0f);
            }
        }
    }

    /* Over each tank in the picture, under its name: the armour and shells
       bars, and above the name the builder's marker and the time until he is
       back. Read under the client mutex and drawn from the copy, as the 2D
       map's are. */
    if ((s_tankBars || s_builderStatus) && tankCount > 0) {
        struct {
            bool alive;
            int armour, shells;
            LvBuilderState state;
            bool hasTime, approx;
            long remainMs;
        } held[MAX_TANKS];
        int fullArmour, fullShells;
        bool hasStock;
        float barW = lvTankBarPointsToPixels(34.0f, pxScale);
        float barH = lvTankBarPointsToPixels(3.0f, pxScale);

        lv_clientMutexWaitFor();
        hasStock = lv_screenHasTankStock() != 0;
        fullArmour = lv->rules.tankFullArmour;
        fullShells = lv->rules.tankFullShells;
        for (i = 0; i < MAX_TANKS; i++) {
            bool isOut = FALSE, isDead = FALSE;
            long remain = 0;
            int approx = 0;
            held[i].alive = lv->gameViewHud[i].alive;
            held[i].armour = lv->tankInv[i].armour;
            held[i].shells = lv->tankInv[i].shells;
            lv_playersGetLgmStatus((BYTE)i, &isOut, &isDead);
            held[i].state = lvBuilderState(isOut != FALSE, isDead != FALSE);
            held[i].hasTime = FALSE;
            held[i].approx = FALSE;
            held[i].remainMs = 0;
            if (held[i].alive && held[i].state != LV_BUILDER_IN &&
                lv_screenBuilderReturn(i, &remain, &approx)) {
                held[i].hasTime = TRUE;
                held[i].approx = approx != 0;
                held[i].remainMs = remain;
            }
        }
        lv_clientMutexRelease();

        for (i = 0; i < tankCount; i++) {
            const Scene3dViewTank *t = &tanks[i];
            int slot = t->playerNum;
            float cx = rx + t->x, cy = ry + t->y;
            if (!t->inView || slot >= MAX_TANKS || !held[slot].alive) continue;
            /* Far from a low camera the tank's name is left off, and so are
               its bars and its builder's marker, by the name's own rule:
               while the name is there, so are they. */
            if (!t->inReach) continue;
            if (s_tankBars && hasStock) {
                LvTankBarRect bar;
                Uint8 r, g, b;
                bar.x = SDL_floorf(cx - barW * 0.5f);
                bar.y = SDL_floorf(cy + lvTankBarPointsToPixels(9.0f, pxScale));
                bar.w = barW;
                bar.h = barH;
                lvTankBarArmourColour(lvTankBarFraction(held[slot].armour, fullArmour),
                                      &r, &g, &b);
                lvDrawOneTankBar(&bar, held[slot].armour, fullArmour, r, g, b);
                bar.y += barH + 1.0f;
                lvDrawOneTankBar(&bar, held[slot].shells, fullShells,
                                 LV_TANK_BARS_SHELLS_R, LV_TANK_BARS_SHELLS_G,
                                 LV_TANK_BARS_SHELLS_B);
            }
            if (s_builderStatus && held[slot].state != LV_BUILDER_IN) {
                char text[LV_BUILDER_TEXT_MAX];
                float rowW, x, y;
                lvBuilderDeadText(held[slot].hasTime, held[slot].remainMs,
                                  held[slot].approx, text, sizeof(text));
                rowW = (float)lvBuilderRowCells(text) * cell;
                x = SDL_floorf(cx - rowW * 0.5f);
                y = SDL_floorf(cy - lvTankBarPointsToPixels(11.0f, pxScale) -
                               (float)LV_BUILDER_CELLS * cell);
                for (pass = 0; pass < 2; pass++) {
                    float grow = (pass == 0) ? edge : 0.0f;
                    LvBuilderColour c = (pass == 0) ? lvBuilderEdgeColour()
                                                    : lvBuilderMarkColour(false, 0);
                    SDL_SetRenderDrawColorFloat(sdlRenderer, c.r, c.g, c.b, c.a);
                    /* The scene shows where the builder is, so the marker
                       says only that he is out: the dot, or the parachute
                       for one on his way in. */
                    if (held[slot].state == LV_BUILDER_FLYING) {
                        lvDrawBuilderGlyph(lvBuilderParachute(), x, y, cell, grow);
                    } else {
                        lvDrawBuilderGlyph(lvBuilderDot(), x + cell * 2.0f,
                                           y + cell * 2.0f, cell, grow);
                    }
                    if (text[0] != '\0') {
                        lvDrawBuilderText(text, x + (float)(LV_BUILDER_CELLS + 1) * cell,
                                          y + cell, cell, grow);
                    }
                }
            }
        }
    }

    /* The pings on the map at the playback's time, with the game's marker. */
    {
        LvPingShown pings[LV_PING_SHOWN_MAX];
        char names[LV_PING_SHOWN_MAX][PLAYER_NAME_LEN];
        int count;
        lv_clientMutexWaitFor();
        count = lv_screenGetPings(pings, LV_PING_SHOWN_MAX);
        for (i = 0; i < count; i++) {
            names[i][0] = '\0';
            lv_playersGetPlayerName(pings[i].sender, names[i], sizeof(names[i]));
        }
        lv_clientMutexRelease();
        for (i = 0; i < count; i++) {
            float mx = (float)(pings[i].worldX >> 8) + 0.5f;
            float my = (float)(pings[i].worldY >> 8) + 0.5f;
            float cx, cy, side;
            if (!lvView3dPoint(view, rx, ry, mx, my, 0.0f, &cx, &cy)) continue;
            side = lvView3dSquarePx(view, mx, my);
            if (side < 8.0f) side = 8.0f;
            lv_drawOverviewPing(cx, cy, side, pings[i].kind, pings[i].sender,
                                names[i], pings[i].ageMs, lvPingNameFont());
        }
        SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    }

    SDL_SetRenderDrawColor(sdlRenderer, oldR, oldG, oldB, oldA);
    SDL_SetRenderDrawBlendMode(sdlRenderer, oldBlend);
    SDL_SetRenderClipRect(sdlRenderer, hadClip ? &oldClip : NULL);

    /* The ring round the place of an event the viewer went to, or the arrow
       at the scene's edge when the place is out of the picture. */
    if (s_eventFlash.on) {
        float mx = (float)s_eventFlash.mapX + 0.5f, my = (float)s_eventFlash.mapY + 0.5f;
        float cx = 0.0f, cy = 0.0f, side = 0.0f;
        if (lvView3dPoint(view, rx, ry, mx, my, 0.0f, &cx, &cy)) {
            side = lvView3dSquarePx(view, mx, my);
        } else {
            /* Behind the camera: a point far outside the scene the way the
               place lies, which draws as the arrow. */
            float dx = 0.0f, dy = 1.0f;
            scene3dViewDirection(view, mx, my, &dx, &dy);
            cx = rx + rw * 0.5f + dx * (rw + rh) * 4.0f;
            cy = ry + rh * 0.5f + dy * (rw + rh) * 4.0f;
        }
        /* The ring is LV_FLASH_RADIUS_TILES squares of the ground wide, laid
           on the ground, so it is the same part of the map from any camera.
           From far off a square is a few pixels, and the ring is then drawn
           as if a square were LV_VIEW3D_RING_MIN_SQUARE_PT points, which
           makes it wider on the ground and keeps it in sight. */
        if (side > 0.0f) {
            s_ringGroundView = view;
            s_ringGroundX = rx;
            s_ringGroundY = ry;
            s_ringGroundSquarePx = side;
        }
        {
            float least = LV_VIEW3D_RING_MIN_SQUARE_PT * pxScale;
            if (side < least) side = least;
        }
        lv_drawEventFlashAt(cx, cy, side, &clip);
        s_ringGroundView = NULL;
    }
}
#endif /* LV_SCENE3D */
