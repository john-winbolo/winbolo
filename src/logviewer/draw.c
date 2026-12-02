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
#include "screenlgm.h"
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
#include "lv_target_scale.h"
#include "lv_hud.h"
#include "lv_team_sprite.h"
#include "lv_team_colour.h"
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
#include "../gui/lang.h"
#include "../gui/sdl3/sdl_bmp.h"
#include "../gui/sdl3/sprite_positions.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/skin_source.h"   /* which skin the atlas was built from */
#include "../gui/sdl3/map_colours.h"   /* the zoomed-out ground colours */
#include "../gui/sdl3/gfx_settings.h"  /* the simplified view setting */
#include "../gui/sdl3/map_markers.h"   /* the shapes a thing becomes when small */
#include "../gui/sdl3/map_terrain.h"   /* the game's ground function */
#include "lv_mapdraw.h"                /* the game's shell, tank and builder drawers */
#include "../third_party/stb/stb_image.h"

/* Must be included after global.h to avoid bool type conflict */
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

/* A static function nothing in this file calls, kept in the file: the
   compiler is told so it does not warn that it is unused. */
#if defined(__GNUC__) || defined(__clang__)
#define LV_DRAW_UNCALLED __attribute__((unused))
#else
#define LV_DRAW_UNCALLED
#endif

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

/* The scale the tile sheet is built at: sheet pixels per art pixel, so a
 * 16 px square of the game's art is 16 * scale pixels of the sheet. The
 * viewer wants LV_SHEET_SCALE_WANTED; s_sheetScale is the scale textureTiles
 * was really built at, which is less when the renderer cannot hold a sheet
 * that large (buildTileAtlas). The -image tool can ask for another scale
 * (lv_drawSetImageSheetScale). */
#define LV_SHEET_SCALE_WANTED 4
static int s_sheetScaleWanted = LV_SHEET_SCALE_WANTED;
static int s_sheetScale = 1;

/* Render Target (back buffer equivalent). It is drawn at s_targetScale
 * target pixels per art pixel (lvTargetScale), so it is
 * (sizeX + 1) * 16 * s_targetScale pixels wide. */
static SDL_Texture *textureTarget = NULL;
static int targetWidth = 0;
static int targetHeight = 0;
static int s_targetScale = 1;
/* The renderer's largest texture side, 0 when it does not say. Read when the
 * renderer is handed over (lvDrawReadMaxTexture). */
static int s_maxTexturePx = 0;

/* The font the scenario region names are drawn into the target with. It is
   opened at LV_REGION_NAME_PT, its size at a target scale of 1, and made
   larger with the target's scale (lvDrawRegions), so a name takes the same
   part of the map at every scale and is sharp on it. lvRegionNameScale is
   the scale it is at now, which the names kept in lvRegionNames were
   rendered for. */
#define LV_REGION_NAME_PT 10
static TTF_Font *labelFont = NULL;
static int lvRegionNameScale = 1;

/* Tank names. The render target is pixel art that the blit scales, so a
 * name drawn into it would come out blocky above 1x and smeared below. Instead
 * lvDrawNoteTanks records each name and where it goes in pixels of the map at
 * 1x (16 a square, the units of the source rectangle the overlays get), and the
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
    int  x, y;                     /* top-left, in pixels of the map at 1x */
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
 * over the blit, at the screen's own resolution, from where the game's tank
 * drawer puts each tank's picture in the target (lvDrawNoteTanks). */
typedef struct {
    float x, y;                    /* the picture's top-left, in pixels of the map
                                      at 1x (16 a square); a part pixel when the
                                      target is drawn at more than 1 */
    BYTE  slot;                    /* the player's slot */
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
   over the blit, from places lvDrawNoteTanks and lvDrawNoteBuilders note
   in pixels of the map at 1x. */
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
    float    sqX, sqY;             /* his square's top left, pixels of the map at 1x */
    unsigned solid;
} LvHitLgmPos;
static LvHitLgmPos  s_hitLgmPos[MAX_TANKS];
static int          s_hitLgmCount = 0;
/* Target pixels per art pixel, written by lv_drawTanks, which nothing calls.
   The places the overlays read are in pixels of the map at 1x whatever the
   target is drawn at, so nothing reads it. */
static BYTE         s_hitZoom = 1;
/* The centre of each explosion drawn (lvDrawNoteShells), in pixels of the
   map at 1x, for the pulsing dot (lvHitboxBlastCentreInPicture). Noted only
   while hit boxes are on, and only on the step the explosion is new
   (lv_screenNewBlasts). */
#define LV_HIT_BLAST_MAX 256
static SDL_FPoint   s_hitBlast[LV_HIT_BLAST_MAX];
static int          s_hitBlastCount = 0;
/* Written by lv_drawShells, which nothing calls; nothing reads it, as for
   s_hitZoom. */
static BYTE         s_hitBlastZoom = 1;
/* The last blit of the map into the window: the slice of the map it took, in
 * pixels of the map at 1x (the target's pixels divided by s_targetScale), and
 * where it went, in framebuffer pixels. A click on the map is matched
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
static LV_DRAW_UNCALLED void lvDrawItemMarkers(const LvItemMarker *hits, int count,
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

/* Access team colours and useTeamColours through LogViewerState */

/* Function prototypes */
BYTE lv_screenGetPillTeam(BYTE x, BYTE y, BYTE *pillHealth);
BYTE lv_screenGetBaseTeam(BYTE x, BYTE y);
extern void lv_windowNeedRedraw(void);

/* Target pixels per art pixel: the scale the render target was made for
   (lv_drawResizeRenderTarget, lvTargetScale). Worked out when the target is
   made, not here: this is asked many times a frame. */
BYTE lv_windowGetZoomFactor(void) { return (BYTE)s_targetScale; }

/* The target is redrawn whole each time, so there is nothing to mark. */
void lv_drawDirtyScreen(void) {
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

/* lv_drawSetImageSheetScale (draw.h): the -image tool's sheet scale. */
void lv_drawSetImageSheetScale(int scale) {
    if (scale <= 0 || scale > LV_SHEET_SCALE_WANTED) scale = LV_SHEET_SCALE_WANTED;
    s_sheetScaleWanted = scale;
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

/* The density of the display the map is shown on, embedded too: the host
 * draws the target at the zoom in points (lvEmbedGetZoomLevel), and its
 * window, which is sdlWindow, has this many pixels a point. */
static float lvDrawWindowDensity(void) {
    float d;
    if (sdlWindow == NULL) return 1.0f;
    d = SDL_GetWindowPixelDensity(sdlWindow);
    return (d > 0.0f) ? d : 1.0f;
}

/* The renderer's largest texture side, 0 when it does not say. */
static void lvDrawReadMaxTexture(SDL_Renderer *renderer) {
    s_maxTexturePx = 0;
    if (renderer != NULL) {
        s_maxTexturePx = (int)SDL_GetNumberProperty(SDL_GetRendererProperties(renderer),
                                                    SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    }
}

/* The scale the render target should be drawn at now (lvTargetScale): the
 * zoom on the display, held to the sheet's scale and to a target the
 * renderer can make. */
static int lvDrawWantedTargetScale(void) {
    return lvTargetScale(g_zoomLevel, lvDrawWindowDensity(), s_sheetScale,
                         (int)lv_screenGetSizeX() + 1, (int)lv_screenGetSizeY() + 1,
                         s_maxTexturePx);
}

bool lv_drawGetMapBlit(float src[4], float dst[4], float *pxScale) {
    LogViewerState *lv = lv_screenGetState();
    if (g_embedded || !s_blitKnown || lv == NULL || lv->gameView) {
        return FALSE;
    }
    /* In pixels of the render target: s_blitSrc is in pixels of the map at
       1x. */
    if (src != NULL) {
        src[0] = s_blitSrc.x * (float)s_targetScale;
        src[1] = s_blitSrc.y * (float)s_targetScale;
        src[2] = s_blitSrc.w * (float)s_targetScale;
        src[3] = s_blitSrc.h * (float)s_targetScale;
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
        float squarePx = (float)TILE_SIZE_X * g_zoomLevel * pxScale;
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
    float pxScale = lvDrawPixelScale();
    /* The magnification actually applied to the framebuffer. The user picks
     * g_zoomLevel against a window measured in points; the density folds in on
     * top so the world keeps its physical size and gains pixels instead of
     * being stretched by the compositor. */
    float blitZoom = g_zoomLevel * pxScale;
    SDL_FRect srcRect, dstRect, texRect;

    /* Sub-tile pan: the texture target is sized (sizeX+1, sizeY+1) tiles and
     * gets painted with a 1-tile margin on every edge. The srcRect picks the
     * visible (sizeX, sizeY)-tile slice starting at the sub-pixel offset, so
     * the leading edge reveals the margin instead of empty pixels. It is in
     * pixels of the map at 1x, 16 a square, as the overlays below take it;
     * the copy itself reads texRect, the same slice in target pixels. */
    srcRect.x = (float)lv->subPxX;
    srcRect.y = (float)lv->subPxY;
    srcRect.w = (float)(lv_screenGetSizeX() * TILE_SIZE_X);
    srcRect.h = (float)(lv_screenGetSizeY() * TILE_SIZE_Y);
    texRect.x = srcRect.x * (float)s_targetScale;
    texRect.y = srcRect.y * (float)s_targetScale;
    texRect.w = srcRect.w * (float)s_targetScale;
    texRect.h = srcRect.h * (float)s_targetScale;

    /* SDL expects client-area coordinates (0,0), not screen coordinates, and
     * the menu bar offset leaves the top strip to ImGui — which renders its own
     * geometry at the framebuffer scale, so that offset converts to pixels too.
     * Floored after scaling: the origin has to be a whole pixel or every pixel
     * of the world sits on a half-texel. */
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
    dstRect.w = srcRect.w * blitZoom;
    dstRect.h = srcRect.h * blitZoom;

    SDL_SetTextureScaleMode(textureTarget,
                            (blitZoom >= 1.0f) ? SDL_SCALEMODE_NEAREST
                                               : SDL_SCALEMODE_LINEAR);
    SDL_RenderTexture(sdlRenderer, textureTarget, &texRect, &dstRect);
    s_blitKnown = !lv->gameView;
    if (!lv->gameView) {
        s_blitSrc = srcRect;
        s_blitDst = dstRect;
        /* The pillbox numbers before everything else: they belong to the
           map, and all that moves over it goes over them. */
        lvDrawPillNumbersOverBlit(&srcRect, &dstRect);
        lvDrawBaseNumbersOverBlit(&srcRect, &dstRect);
        /* Draws nothing: its list is filled only by lv_drawShells, which
           nothing calls. The shells are drawn into the target with the
           tanks and builders (lvMapDrawSprites). */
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
     * within the loaded map even when the cursor sits outside it. A square
     * is TILE_SIZE_X * zoom points on the window whatever the scale the
     * render target is drawn at. */
    curTilesX = lv_screenGetSizeX();
    curTilesY = lv_screenGetSizeY();
    lv_screenGetOffsets(&oldOffX, &oldOffY);
    int oldSubX = 0, oldSubY = 0;
    lv_screenGetSubOffset(&oldSubX, &oldSubY);

    oldEffective = (float)TILE_SIZE_X * oldZoom;
    if (oldEffective <= 0.0f) oldEffective = (float)TILE_SIZE_X;

    gx = (float)(mouseScreenX - dockL);
    gy = (float)(mouseScreenY - dockT) - (float)menuH;
    if (gx < 0.0f) gx = 0.0f;
    if (gy < 0.0f) gy = 0.0f;

    /* Use the actual rendered area (texture target * oldZoom) to clamp, the
     * target in pixels of the map at 1x. */
    curTexW = targetWidth / s_targetScale;
    curTexH = targetHeight / s_targetScale;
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
    newEffective = (float)TILE_SIZE_X * newZoom;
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

void lv_drawZoomIn(int mouseScreenX, int mouseScreenY) {
    lv_drawApplyZoomStep(g_zoomStepIndex + 1, mouseScreenX, mouseScreenY);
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
 * matter. The sheet is built at `scale` (see buildTileAtlas); the strip is
 * made at 1 whatever the sheet's scale, from the pixel in the middle of each
 * scale by scale block, so the HUD panel's cells are the same at every
 * scale. */
static void buildHudShapes(SDL_Renderer *renderer, SDL_Surface *sheet, int scale) {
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
    const int mid = scale / 2;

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
                    if (!SDL_ReadSurfacePixel(sheet, (src[n][0] + x) * scale + mid,
                                              (src[n][1] + y) * scale + mid,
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

/* Load tanks.bmp, boats.bmp and items.bmp out of the data directory: the
   sheets with a row for each entry of the team palette. */
static void lvLoadTeamSheets(SDL_Renderer *renderer) {
    const char *basePath = SDL_GetBasePath();
    char bmpPath[1024];

    if (!basePath) basePath = "./";
    SDL_snprintf(bmpPath, sizeof(bmpPath), "%sdata/tanks.bmp", basePath);
    textureTanks = sdlLoadBmpSheetAsTexture(renderer, bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
    SDL_snprintf(bmpPath, sizeof(bmpPath), "%sdata/boats.bmp", basePath);
    textureBoats = sdlLoadBmpSheetAsTexture(renderer, bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
    SDL_snprintf(bmpPath, sizeof(bmpPath), "%sdata/items.bmp", basePath);
    textureItems = sdlLoadBmpSheetAsTexture(renderer, bmpPath, TILE_SIZE_X, TILE_SIZE_Y);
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

/* The skin the tile atlas was last built from (skinSourceSerial; 0 for the
 * built-in assets) and the Tile Detail it was built at, so
 * lv_drawReloadSkinTiles can tell whether either changed. */
static uint64_t      s_tilesSkinSerial = 0;
static GfxTileDetail s_tilesTileDetail = GFX_TILE_DETAIL_CLASSIC;

static uint64_t lvActiveSkinSerial(void) {
    uint64_t serial;
    skinSourceLock();
    serial = skinSourceSerial(skinGetActiveSource());
    skinSourceUnlock();
    return serial;
}

/* Build the unified tile atlas (SVG/PNG/BMP combined sheet) at
 * s_sheetScaleWanted, or at the largest scale under it whose sheet the
 * renderer can hold, and put the scale it was built at in *scaleOut.
 * Returns NULL on failure. The render target is drawn at up to that scale
 * (lvTargetScale), so the art a skin has finer than 16 px a square shows
 * when the map is zoomed in. */
static SDL_Texture *buildTileAtlas(SDL_Renderer *renderer, int *scaleOut) {
    int maxPx = (s_maxTexturePx > 0) ? s_maxTexturePx : LV_TARGET_SAFE_MAX_PX;
    int scale = s_sheetScaleWanted;
    SDL_Surface *sheet = NULL;

    s_tilesSkinSerial = lvActiveSkinSerial();
    s_tilesTileDetail = gfxGetTileDetail();
    while (scale >= 1) {
        sheet = tileLoaderBuildSheet(TILE_SIZE_X * scale);
        if (!sheet) return NULL;
        if ((sheet->w <= maxPx && sheet->h <= maxPx) || scale == 1) break;
        SDL_DestroySurface(sheet);
        sheet = NULL;
        scale--;
    }
    SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer, sheet);
    /* While the sheet's pixels are still in hand. Without the strip the HUD
       panel draws its grids with no owned icons, so a failure here is not a
       failure of the setup. */
    buildHudShapes(renderer, sheet, scale);
    SDL_DestroySurface(sheet);
    if (!tex) return NULL;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    *scaleOut = scale;
    return tex;
}

/*********************************************************
*NAME:          lv_drawReloadSkinTiles
*PURPOSE:
*  Rebuild the tile atlas, and the HUD shapes made from it,
*  when the active skin or the Tile Detail is not what it was
*  built for: the game's Settings window, opened over the
*  viewer inside WinBolo, can change either. Keeps the old
*  atlas when the new one cannot be built. The team sheets
*  (tanks, boats, items) are the viewer's own BMPs, not the
*  skin's, and stay.
*RETURNS:
*  TRUE when the atlas was rebuilt
*********************************************************/
BYTE lv_drawReloadSkinTiles(void) {
    SDL_Texture *tex;
    int scale = 1;
    if (sdlRenderer == NULL || textureTiles == NULL) return FALSE;
    if (lvActiveSkinSerial() == s_tilesSkinSerial &&
        gfxGetTileDetail() == s_tilesTileDetail) return FALSE;
    tex = buildTileAtlas(sdlRenderer, &scale);
    if (tex == NULL) return FALSE;
    SDL_DestroyTexture(textureTiles);
    textureTiles = tex;
    s_sheetScale = scale;
    lv_drawDirtyScreen();
    return TRUE;
}

/* The render target, at the size of the view and the scale lvTargetScale
 * gives for it now, made again when either is not what it was made for.
 * FALSE when it could not be made. */
static bool lvDrawMakeTarget(void) {
    int scale, newWidth, newHeight;

    if (sdlRenderer == NULL) return FALSE;
    scale = lvDrawWantedTargetScale();
    /* +1 tile of margin in each dimension. The blit clips the margin
     * with a srcRect so the visible window is sizeX*TILE_SIZE_X by
     * sizeY*TILE_SIZE_Y at 1x; the margin only fills in the leading-edge
     * pixels revealed by sub-tile scrolling. */
    newWidth  = (lv_screenGetSizeX() + 1) * TILE_SIZE_X * scale;
    newHeight = (lv_screenGetSizeY() + 1) * TILE_SIZE_Y * scale;
    if (textureTarget != NULL && newWidth == targetWidth &&
        newHeight == targetHeight && scale == s_targetScale) {
        return TRUE;
    }
    if (textureTarget) {
        SDL_DestroyTexture(textureTarget);
        textureTarget = NULL;
    }
    targetWidth = newWidth;
    targetHeight = newHeight;
    s_targetScale = scale;
    textureTarget = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                      SDL_TEXTUREACCESS_TARGET, targetWidth, targetHeight);
    return textureTarget != NULL;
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
    lvDrawReadMaxTexture(sdlRenderer);

    /* Tile background uses the unified atlas (SVG/PNG with skin.bmp
     * fallback) shared with the game and map editor. Tank, boat, and
     * pill/base sprites stay on their own BMPs because they use the
     * 17-row team-colour palette (lv_team_colour.h), which the unified
     * atlas does not provide. Before the render target: the target's
     * scale is held to the sheet's. */
    textureTiles = buildTileAtlas(sdlRenderer, &s_sheetScale);
    lvLoadTeamSheets(sdlRenderer);

    if (!textureTiles || !textureTanks || !textureBoats || !textureItems) {
        return FALSE;
    }
    if (!lvDrawMakeTarget()) {
        return FALSE;
    }
    {
        const char *fontBase = SDL_GetBasePath();
        if (!fontBase) fontBase = "./";
        char fontPath[1024];
        SDL_snprintf(fontPath, sizeof(fontPath), "%sdata/fonts/SarasaMonoSlabJ-Regular.ttf", fontBase);
        labelFont = TTF_OpenFont(fontPath, LV_REGION_NAME_PT);
        lvRegionNameScale = 1;
    }

    mapViewInit();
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

    sdlRenderer = SDL_CreateRenderer(sdlWindow, NULL);
    if (!sdlRenderer) {
        SDL_DestroyWindow(sdlWindow); TTF_Quit(); SDL_Quit();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error creating SDL renderer", NULL);
        return FALSE;
    }
    SDL_SetRenderVSync(sdlRenderer, 1);
    lvDrawReadMaxTexture(sdlRenderer);

    /* See lv_drawSetupWithHandles for the tile-vs-tank/items split, and for
       why the atlas is built before the render target. */
    textureTiles = buildTileAtlas(sdlRenderer, &s_sheetScale);
    lvLoadTeamSheets(sdlRenderer);

    if (!textureTiles || !textureTanks || !textureBoats || !textureItems) {

        lv_drawCleanup();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error loading sprite bitmaps from data/ directory", NULL);
        return FALSE;
    }
    if (!lvDrawMakeTarget()) {
        lv_drawCleanup();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE, "Error creating render target", NULL);
        return FALSE;
    }
    {
        const char *fontBase = SDL_GetBasePath();
        if (!fontBase) fontBase = "./";
        char fontPath[1024];
        SDL_snprintf(fontPath, sizeof(fontPath), "%sdata/fonts/SarasaMonoSlabJ-Regular.ttf", fontBase);
        labelFont = TTF_OpenFont(fontPath, LV_REGION_NAME_PT);
        lvRegionNameScale = 1;
    }

    mapViewInit();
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
    if (textureItems) { SDL_DestroyTexture(textureItems); textureItems = NULL; }
    if (textureTarget) { SDL_DestroyTexture(textureTarget); textureTarget = NULL; }
    if (labelFont) { TTF_CloseFont(labelFont); labelFont = NULL; }
    lvRegionNameScale = 1;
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
*  Recreates the render target texture when screen size changes,
*  or the scale it is drawn at (lvTargetScale) does.
*  This is critical for correct mouse coordinate mapping -
*  if the texture size doesn't match the screen size, SDL
*  will scale the texture, causing coordinate drift.
*********************************************************/
void lv_drawResizeRenderTarget(void) {
    /* Made again for a new view size, and for a new scale: the zoom, the
       display's density or the sheet's scale moved (lvTargetScale).
       lv_drawMainScreen makes the same check before each draw, for a scale
       that moved with nothing else (a window taken to a display of another
       density). */
    lvDrawMakeTarget();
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

/* lv_drawSetImageClock (draw.h): the -image tool's fixed time. */
static bool s_imageClock = FALSE;

void lv_drawSetImageClock(BYTE fixed) {
    s_imageClock = fixed ? TRUE : FALSE;
}

/* The markers the followed player would see, into the overview's render
 * target, whose square (0, 0) is the viewport's top-left. The target is
 * redrawn whole each time, ground first, so a marker that has moved or gone
 * leaves nothing. The target is only redrawn when the replay moves or the
 * view does, so a paused replay holds its markers still. */
static void lvDrawScnMarkers(BYTE zoomFactor) {
    LogViewerState *lv = lv_screenGetState();
    float side = (float)(zoomFactor * TILE_SIZE_X);
    uint32_t now = s_imageClock ? 0u : (uint32_t)SDL_GetTicks();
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
 * squares and the name inside the squares at its top-left. The target is
 * redrawn whole each time, ground first, so a region that has gone - the
 * toggle off, or another recording loaded - leaves nothing. The toggle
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

    /* The names at the target's scale: rendered again when it moved. */
    if (labelFont != NULL && (int)zoomFactor != lvRegionNameScale) {
        lvFlushRegionNames();
        TTF_SetFontSize(labelFont, (float)(LV_REGION_NAME_PT * (int)zoomFactor));
        lvRegionNameScale = (int)zoomFactor;
    }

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
static LV_DRAW_UNCALLED void lvDrawMapItem(LvMapItemSprite s, int x, int y, BYTE zoomFactor) {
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
        /* The tile atlas is built at s_sheetScale; items.bmp is 16 px a
           cell. */
        *tex = textureTiles;
        *sx = (float)(mapViewPosX[s.tile] * s_sheetScale);
        *sy = (float)(mapViewPosY[s.tile] * s_sheetScale);
        *sw = (float)(TILE_SIZE_X * s_sheetScale);
        *sh = (float)(TILE_SIZE_Y * s_sheetScale);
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
    const float k = (float)s_sheetScale;   /* the atlas's scale */
    *tex = textureTiles;
    if (parachute) {
        *sx = (float)LGM_HELICOPTER_X * k;
        *sy = (float)LGM_HELICOPTER_Y * k;
        *sw = (float)TILE_SIZE_X * k;
        *sh = (float)TILE_SIZE_Y * k;
    } else {
        *sx = (float)LGM0_X * k;
        *sy = (float)LGM0_Y * k;
        *sw = (float)LGM_WIDTH * k;
        *sh = (float)LGM_HEIGHT * k;
    }
    return *tex != NULL;
}

/* Whether tanks, pillboxes and bases are drawn in their team's colour. With
   a perspective on they are not, whatever the setting says: the map then
   shows them as that player's game does, own and allied against hostile. */
static bool lvDrawTeamColours(const LogViewerState *lv) {
    return lv->useTeamColours && lv_playersHasPerspective() == FALSE;
}

/* What the ground pass reads (lvDrawGroundSquare, lvDrawGroundItem). */
typedef struct {
    screen      *value;
    screenMines *mineView;
    bool         teamColours;
    int          neutralPill;   /* lv_screenNeutralPillEntry */
} LvDrawGround;

/* What the tank callback reads (lvDrawTankLook). */
typedef struct {
    screenTanks *tks;
    bool         simple;
    bool         allyRead;
} LvDrawTankLookCtx;

static bool lvDrawGroundSquare(void *user, int mx, int my, unsigned char *tile,
                               bool *mine);
static bool lvDrawGroundItem(void *user, int mx, int my, unsigned char tile,
                             MapTerrainItemLook *out);
static bool lvDrawTankLook(void *user, int itemNum, SDL_Texture **tex,
                           SDL_FRect *src, SDL_FColor *marker);
static bool lvDrawNoteShells(screenBullets *sBullets, BYTE zf, int sheetScale,
                             screenBullets *drawn);
static void lvDrawNoteTanks(screenTanks *tks, const LvMapDraw *d);
static void lvDrawNoteBuilders(void);

void lv_drawMainScreen(screen *value, screenMines *mineView, screenTanks *tks, screenGunsight *gs, screenBullets *sBullets, screenLgm *lgms, BYTE showPillLabels, BYTE showBaseLabels, int32_t srtDelay, BYTE isPillView, int edgeX, int edgeY, BYTE useCursor, BYTE cursorLeft, BYTE cursorTop) {
    BYTE zoomFactor;
    int sheetScale;
    bool simple;
    LvDrawGround ground;
    MapTerrain terrain;
    LvDrawTankLookCtx tankLook;
    LvMapDraw sprites;
    screenBullets shellsDrawn = NULL;
    bool haveShellsDrawn;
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

    /* The target at the scale the map has on the display now: a zoom, a
       window taken to a display of another density or a new tile sheet can
       each have moved it since the target was made. Everything below draws
       at zoomFactor target pixels per art pixel. */
    if (!lvDrawMakeTarget()) return;
    zoomFactor = lv_windowGetZoomFactor();
    sheetScale = lv_drawGetSheetScale();

    /* The simplified view: below 1x the ground is one flat map colour a
       square, pillboxes and bases are marker shapes over it and tanks are
       triangles. The setting is the game's, out of the prefs document both
       apps share (loadPreferences). Asked once here, so the ground and the
       tanks cannot end up in different styles on the same frame. */
    simple = lvSimpleView();

    /* Save the caller's target rather than assuming the framebuffer: the
     * embedded host calls this from inside its own frame, which may already
     * be rendering to a target of its own. */
    SDL_Texture *prevTarget = SDL_GetRenderTarget(sdlRenderer);
    SDL_SetRenderTarget(sdlRenderer, textureTarget);

    /* The ground, the mines and the pillboxes and bases, every square of the
       view and the one-square margin to its right and below, which the blit's
       source rectangle shows as the view pans part way between two squares.
       With team colours on a pillbox or base is drawn in its team's colour
       (lvDrawGroundItem); otherwise it is the game's own tile or marker. */
    ground.value       = value;
    ground.mineView    = mineView;
    ground.teamColours = lvDrawTeamColours(lv);
    ground.neutralPill = lv_screenNeutralPillEntry();
    SDL_zero(terrain);
    terrain.renderer   = sdlRenderer;
    terrain.tiles      = textureTiles;
    terrain.sheetScale = sheetScale;
    terrain.square     = lvDrawGroundSquare;
    terrain.item       = lvDrawGroundItem;
    terrain.user       = &ground;
    terrain.simple     = simple;
    mapTerrainDraw(&terrain, 0, 0, (int)lv_screenGetSizeX(), (int)lv_screenGetSizeY(),
                   0.0f, 0.0f, (float)(zoomFactor * TILE_SIZE_X));

    /* A scenario's markers: on the ground, under everything that moves, as
       the game view draws them. */
    lvDrawScnMarkers(zoomFactor);

    /* The declared regions, on the ground beside the markers. */
    lvDrawRegions(zoomFactor);

    /* The shells, the tanks and the builders, drawn by the game's drawers.
       Tanks take the game's own self, allied and hostile look unless team
       colours name the player (lvDrawTankLook). First the places the
       overlays over the blit need are noted, and the shell list to draw is
       made: an explosion new on this step is drawn with its first picture. */
    tankLook.tks      = tks;
    tankLook.simple   = simple;
    tankLook.allyRead = lv->allyColours || !lvDrawTeamColours(lv);
    SDL_zero(sprites);
    sprites.renderer    = sdlRenderer;
    sprites.tiles       = textureTiles;
    sprites.sheetScale  = sheetScale;
    sprites.scale       = (float)zoomFactor;
    sprites.simpleTanks = simple;
    sprites.tankLook    = lvDrawTankLook;
    sprites.user        = &tankLook;
    haveShellsDrawn = lvDrawNoteShells(sBullets, zoomFactor, sheetScale, &shellsDrawn);
    lvDrawNoteTanks(tks, &sprites);
    lvDrawNoteBuilders();
    lvMapDrawSprites(&sprites, tks, haveShellsDrawn ? &shellsDrawn : sBullets, lgms,
                     0.0f, 0.0f);
    if (haveShellsDrawn) {
        screenBulletsDestroy(&shellsDrawn);
    }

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

/* The target is redrawn whole each time, so there is nothing to mark. */
void lv_drawMarkRedraw(int mx, int my, int px, int py, int itemSize) {
    (void)mx; (void)my; (void)px; (void)py; (void)itemSize;
}

/* The target is redrawn whole each time, so there is nothing to mark. */
static void lv_drawMarkRedrawRect(int mx, int my, int px, int py, int w, int h) {
    (void)mx; (void)my; (void)px; (void)py; (void)w; (void)h;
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

    total = screenBulletsGetNumEntries(sBullets);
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
        screenBulletsGetItem(sBullets, count, &mx, &my, &px, &py, &frame);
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

/* Rows of tanks.bmp / boats.bmp the ally colouring draws from. The sheets carry
   17 rows of team colours; row 2 is the same green and row 11 the same red the
   game's own good and evil tank sprites use, and row 0 is the uncoloured tank
   an unloaded tc[] already lands every team on. With team colours a team is
   drawn from the row of its own colour (lvDrawTeamRow), row 11 for a team
   the Team Colours dialog has red for. */
#define TANK_ROW_SELF 0
#define TANK_ROW_GOOD 2
#define TANK_ROW_EVIL 11

/* lv_playersMakeScreenTanks adds TANK_GOOD_ADD / TANK_EVIL_ADD on top of the
   direction and boat frames, so the alliance to whoever was "self" when the
   screen was built is the top of the frame number. */
static BYTE lv_drawTankAllyRow(BYTE frame) {
    if (frame >= TANK_EVIL_ADD) {
        return TANK_ROW_EVIL;
    }
    if (frame >= TANK_GOOD_ADD) {
        return TANK_ROW_GOOD;
    }
    return TANK_ROW_SELF;
}

static void lvDrawRecordTankLabel(const char *str, int mx, int my, BYTE px, BYTE py);

void lv_drawTanks(screenTanks *tks) {
    int x, y, srcX, srcY;
    BYTE count, total, px, py, mx, my, team, zoomFactor, dir, frame, tankSlot;
    bool onBoat, simple, allyRead;
    char playerName[PLAYER_NAME_LEN];
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    LogViewerState *lv = lv_screenGetState();

    total = screenTanksGetNumEntries(tks);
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
        screenTanksGetItem(tks, count, &mx, &my, &px, &py, &frame, &tankSlot, playerName);
        screenTanksGetLook(tks, count, &team, &dir, &onBoat);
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
            s_tankBarPos[s_tankBarCount].slot = tankSlot;
            s_tankBarCount++;
        }

        if (simple) {
            /* A triangle pointing the way it faces, in whichever reading the
               sprites would have used, so the two cannot disagree. A tank on
               a boat is still a tank. */
            SDL_FColor colour;
            if (allyRead) {
                BYTE row = lv_drawTankAllyRow(frame);
                colour = (row == TANK_ROW_SELF) ? mapColourMarkerSelf()
                       : (row == TANK_ROW_GOOD) ? mapColourMarkerGood()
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
    
    total = screenLgmGetNumEntries(lgms);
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
            screenLgmCreate(&tested);
            lv_playersMakeScreenLgmTested(&tested, lv->xOffset, (BYTE)rightEdge, lv->yOffset,
                                          (BYTE)bottomEdge);
            tTotal = screenLgmGetNumEntries(&tested);
            for (t = 1; t <= tTotal && s_hitLgmCount < MAX_TANKS; t++) {
                screenLgmGetItem(&tested, t, &mx, &my, &px, &py, &frame);
                if (frame != LGM_HELICOPTER_FRAME) {
                    lvDrawNoteLgmHit(mx, my, px, py, screenLgmGetSlot(&tested, t), zf);
                }
            }
            screenLgmDestroy(&tested);
        }
    }

    for (count = 1; count <= total; count++) {
        int picX, picY;            /* the picture's top left, art pixels into his square */
        screenLgmGetItem(lgms, count, &mx, &my, &px, &py, &frame);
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

/* Note a tank's name and the pixel of the map at 1x it goes at (one tile to
 * the right of the tank, as the game puts it), for drawing over the blit. */
static void lvDrawRecordTankLabel(const char *str, int mx, int my, BYTE px, BYTE py) {
    LvTankLabelPos *l;
    int u;

    if (str == NULL || str[0] == '\0' || s_tankLabelCount >= MAX_TANKS) return;
    l = &s_tankLabelPos[s_tankLabelCount++];
    SDL_strlcpy(l->name, str, sizeof(l->name));
    l->x = (mx+1) * TILE_SIZE_X + (px+1);
    l->y = my * TILE_SIZE_Y + py;
    for (u = 0; u < LV_TANK_LABEL_USES; u++) l->tex[u] = -1;
}

/* --- What lv_drawMainScreen hands the game's drawers -------------------- */

/* mapTerrainDraw's square callback: the tile and the mine on square (mx, my)
   of the view. Every square is drawn. */
static bool lvDrawGroundSquare(void *user, int mx, int my, unsigned char *tile,
                               bool *mine) {
    const LvDrawGround *g = (const LvDrawGround *)user;
    *tile = lv_screenGetPos(g->value, (BYTE)mx, (BYTE)my);
    *mine = lv_screenIsMine(g->mineView, (BYTE)mx, (BYTE)my) ? true : false;
    return true;
}

/* mapTerrainDraw's item callback, asked for each pillbox and base square.
   With team colours on, the cell of the team sheet (or the game's tile) that
   lv_team_sprite.h picks, and the marker colour of the simplified view: the
   team's colour, or for one nobody owns a neutral base's marker colour and,
   for a pillbox, the Team Colours dialog's Neutral colour or the hostile
   marker colour when the dialog has none. With team colours off, false: the
   game's tile, and the game's marker colour for the tile, good, neutral base
   or hostile. */
static bool lvDrawGroundItem(void *user, int mx, int my, unsigned char tile,
                             MapTerrainItemLook *out) {
    const LvDrawGround *g = (const LvDrawGround *)user;
    bool isBase = mapColourItemKind(tile) >= MAP_COLOUR_ITEM_BASE_GOOD;
    int sheetScale = lv_drawGetSheetScale();
    LvMapItemSprite s;
    BYTE team, pillHealth = 0;

    if (!g->teamColours) return false;
    if (isBase) {
        team = lv_screenGetBaseTeam((BYTE)mx, (BYTE)my);
        s = lvMapBaseSprite(team == NEUTRAL_TEAM, lv_screenTeamColour(team));
    } else {
        team = lv_screenGetPillTeam((BYTE)mx, (BYTE)my, &pillHealth);
        s = lvMapPillSpriteNeutralAs(team == NEUTRAL_TEAM, pillHealth,
                                     lv_screenTeamColour(team), g->neutralPill);
    }
    /* The cell, at the scale of its sheet: the tile atlas is built at
       sheetScale, the team sheets are 16 px a cell. */
    if (s.fromAtlas) {
        out->tex   = textureTiles;
        out->src.x = (float)(mapViewPosX[s.tile] * sheetScale);
        out->src.y = (float)(mapViewPosY[s.tile] * sheetScale);
        out->src.w = (float)(TILE_SIZE_X * sheetScale);
        out->src.h = (float)(TILE_SIZE_Y * sheetScale);
    } else {
        out->tex   = textureItems;
        out->src.x = (float)(s.col * TILE_SIZE_X);
        out->src.y = (float)(s.row * TILE_SIZE_Y);
        out->src.w = (float)TILE_SIZE_X;
        out->src.h = (float)TILE_SIZE_Y;
    }
    if (team != NEUTRAL_TEAM) {
        out->marker = lvDrawTeamColour(team);
    } else if (isBase) {
        out->marker = mapColourMarkerNeutral();
    } else {
        out->marker = (g->neutralPill >= 0) ? mapColourTeam(g->neutralPill)
                                            : mapColourMarkerEvil();
    }
    return true;
}

/* lvMapDrawSprites' tank callback, for tank itemNum of the list.
   - The game's own reading (the reel's ally colours, or team colours off):
     in the sprite view false, so the game's self, allied or hostile sprite
     is drawn. In the simplified view the marker colour of that side, with
     the palette's self colour for the viewer's own tank, which the game's
     marker draws white.
   - Team colours: the cell of tanks.bmp or boats.bmp for the tank's team
     and facing, and the team's colour for the marker. */
static bool lvDrawTankLook(void *user, int itemNum, SDL_Texture **tex,
                           SDL_FRect *src, SDL_FColor *marker) {
    const LvDrawTankLookCtx *c = (const LvDrawTankLookCtx *)user;
    BYTE team = 0, dir = 0;
    bool onBoat = FALSE;

    if (c->allyRead) {
        BYTE mx, my, px, py, frame = 0, slot, row;
        char playerName[PLAYER_NAME_LEN];
        if (!c->simple) return false;
        screenTanksGetItem(c->tks, (BYTE)itemNum, &mx, &my, &px, &py, &frame, &slot, playerName);
        row = lv_drawTankAllyRow(frame);
        *marker = (row == TANK_ROW_SELF) ? mapColourMarkerSelf()
                : (row == TANK_ROW_GOOD) ? mapColourMarkerGood()
                                         : mapColourMarkerEvil();
        return true;
    }
    screenTanksGetLook(c->tks, (BYTE)itemNum, &team, &dir, &onBoat);
    *tex   = onBoat ? textureBoats : textureTanks;
    src->x = (float)(TILE_SIZE_X * dir);
    src->y = (float)(TILE_SIZE_Y * lvDrawTeamRow(team));
    src->w = (float)TILE_SIZE_X;
    src->h = (float)TILE_SIZE_Y;
    *marker = lvDrawTeamColour(team);
    return true;
}

/* Whether a shell of the list (square mx, my from the view's top left) is
   an explosion that is new on this step (lv_screenNewBlasts). */
static bool lvDrawShellIsNewBlast(BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame,
                                  const LvHitBlastRec *newBlast, int newBlastCount,
                                  BYTE viewX, BYTE viewY) {
    int k;
    if (!lvHitboxIsBlastFrame(frame)) return false;
    for (k = 0; k < newBlastCount; k++) {
        const LvHitBlastRec *nb = &newBlast[k];
        if ((int)nb->mx == (int)viewX + (int)mx && (int)nb->my == (int)viewY + (int)my &&
            nb->px == px && nb->py == py && nb->frame == frame) {
            return true;
        }
    }
    return false;
}

/* The shells' part of what the overlays over the blit need, noted without
   drawing: the centre of each explosion new on this step, for the pulsing
   dot of Hit Boxes, placed as mapViewDrawShells places the picture. An
   explosion new on this step that the recording holds at frame 7 is drawn
   with its first picture, frame 8 (lvHitboxDrawFrame); when the list has
   one, *drawn is made as a copy of it with those frames changed, TRUE is
   returned, and the caller draws *drawn and destroys it. */
static bool lvDrawNoteShells(screenBullets *sBullets, BYTE zf, int sheetScale,
                             screenBullets *drawn) {
    const LvHitBlastRec *newBlast = NULL;
    int newBlastCount, total, count, mode;
    BYTE viewX = 0, viewY = 0;
    bool change = FALSE;

    s_shellSpriteCount = 0;
    s_hitBlastCount = 0;
    if (sBullets == NULL) return FALSE;
    newBlastCount = lv_screenNewBlasts(&newBlast);
    if (newBlastCount <= 0) return FALSE;
    lv_screenGetOffsets(&viewX, &viewY);
    mode = gfxGetSmoothShells() ? (int)GFX_ANIM_SMOOTH : (int)gfxGetAnimSmoothness();
    total = screenBulletsGetNumEntries(sBullets);

    for (count = 1; count <= total; count++) {
        BYTE mx, my, px, py, frame, wx, wy;
        screenBulletsGetItem(sBullets, count, &mx, &my, &px, &py, &frame);
        wx = (BYTE)(px << 4);
        wy = (BYTE)(py << 4);
        screenBulletsGetSubPixel(sBullets, count, &wx, &wy);
        if (!lvDrawShellIsNewBlast(mx, my, px, py, frame, newBlast, newBlastCount,
                                   viewX, viewY)) {
            continue;
        }
        if (s_hitBoxes && s_hitBlastCount < LV_HIT_BLAST_MAX) {
            /* The picture of an explosion has its top left at (fx, fy) in
               the target, zf target pixels an art pixel; the centre is kept
               in pixels of the map at 1x. */
            float fx = 0.0f, fy = 0.0f;
            float c = (float)lvHitboxBlastCentreInPicture();
            spritePositionShell(0.0f, 0.0f, mode, (float)zf, sheetScale,
                                mx, my, px, py, wx, wy, frame, &fx, &fy);
            s_hitBlast[s_hitBlastCount].x = fx / (float)zf + c;
            s_hitBlast[s_hitBlastCount].y = fy / (float)zf + c;
            s_hitBlastCount++;
        }
        if (lvHitboxDrawFrame(frame, true) != frame) change = TRUE;
    }
    if (!change) return FALSE;

    /* The copy, in the list's order: an add puts the shell at the front. */
    *drawn = screenBulletsCreate();
    for (count = total; count >= 1; count--) {
        BYTE mx, my, px, py, frame, wx, wy;
        screenBulletsGetItem(sBullets, count, &mx, &my, &px, &py, &frame);
        wx = (BYTE)(px << 4);
        wy = (BYTE)(py << 4);
        screenBulletsGetSubPixel(sBullets, count, &wx, &wy);
        if (lvDrawShellIsNewBlast(mx, my, px, py, frame, newBlast, newBlastCount,
                                  viewX, viewY)) {
            frame = lvHitboxDrawFrame(frame, true);
        }
        screenBulletsAddItem(drawn, mx, my, px, py, frame, wx, wy);
    }
    return TRUE;
}

/* The tanks' part of what the overlays over the blit need, noted without
   drawing: where each tank's picture goes in the target, for the bars, the
   builder markers, the hit areas, the selection mark and a click
   (s_tankBarPos), and each name and its place (lvDrawRecordTankLabel). The
   picture's place is the one the game's drawer gives it (lvMapDrawTankPlace),
   rounded to the nearest target pixel and kept in pixels of the map at 1x
   (target pixels over d->scale). */
static void lvDrawNoteTanks(screenTanks *tks, const LvMapDraw *d) {
    BYTE count, total, mx, my, px, py, frame, tankSlot;
    char playerName[PLAYER_NAME_LEN];
    float scale = (d->scale > 0.0f) ? d->scale : 1.0f;

    s_tankLabelCount = 0;
    s_tankBarCount = 0;
    if (tks == NULL) return;
    total = screenTanksGetNumEntries(tks);
    for (count = 1; count <= total; count++) {
        screenTanksGetItem(tks, count, &mx, &my, &px, &py, &frame, &tankSlot, playerName);
        if (s_tankBarCount < MAX_TANKS) {
            float fx = 0.0f, fy = 0.0f;
            lvMapDrawTankPlace(d, tks, count, 0.0f, 0.0f, &fx, &fy);
            s_tankBarPos[s_tankBarCount].x = SDL_floorf(fx + 0.5f) / scale;
            s_tankBarPos[s_tankBarCount].y = SDL_floorf(fy + 0.5f) / scale;
            s_tankBarPos[s_tankBarCount].slot = tankSlot;
            s_tankBarCount++;
        }
        lvDrawRecordTankLabel(playerName, mx, my, px, py);
    }
}

/* The builders' part of what the overlays over the blit need: the hit area
   of each builder out of his tank (lvDrawNoteLgmHit).

   The hit areas are what the server tested, so they come from the builders
   where the server tested them (lv_playersMakeScreenLgmTested), not from the
   list drawn: in the lag view the drawn builders are one round trip back, as
   that player's screen showed them, and the server tested them at its
   builder rewind (shellLgmRewind). With no lag view the two lists are the
   same. A builder on his parachute is dead: lgmDeathCheckAtPosition tests no
   dead builder, so he has no hit area. The areas are noted only while hit
   boxes are on; turning them on asks for a redraw, which notes them again.
   They are noted in pixels of the map at 1x, the overlays' units, whatever
   the target is drawn at. */
static void lvDrawNoteBuilders(void) {
    LogViewerState *lv;
    screenLgm tested;
    BYTE tTotal, t, mx, my, px, py, frame;
    int rightEdge, bottomEdge;

    s_hitLgmCount = 0;
    if (!s_hitBoxes) return;
    lv = lv_screenGetState();
    if (lv == NULL) return;
    rightEdge = (int)lv->xOffset + lv_screenGetSizeX();
    bottomEdge = (int)lv->yOffset + lv_screenGetSizeY();
    if (rightEdge > 255) rightEdge = 255;
    if (bottomEdge > 255) bottomEdge = 255;
    screenLgmCreate(&tested);
    lv_playersMakeScreenLgmTested(&tested, lv->xOffset, (BYTE)rightEdge, lv->yOffset,
                                  (BYTE)bottomEdge);
    tTotal = screenLgmGetNumEntries(&tested);
    for (t = 1; t <= tTotal && s_hitLgmCount < MAX_TANKS; t++) {
        screenLgmGetItem(&tested, t, &mx, &my, &px, &py, &frame);
        if (frame != LGM_HELICOPTER_FRAME) {
            lvDrawNoteLgmHit(mx, my, px, py, screenLgmGetSlot(&tested, t), 1);
        }
    }
    screenLgmDestroy(&tested);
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
    /* Screen pixels to one world unit: src and the places are in pixels of
       the map at 1x, one art pixel each. */
    k = scale / (float)LV_HITBOX_WU_PER_PIXEL;
    tankCentre = (float)lvHitboxTankCentreInPicture();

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
    blastK = scale / (float)LV_HITBOX_WU_PER_PIXEL;
    lgmK = scale / (float)LV_HITBOX_WU_PER_PIXEL;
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
        float tx = (float)lvHitboxLgmDotAt(h->sqX, h->bx, 1);
        float ty = (float)lvHitboxLgmDotAt(h->sqY, h->by, 1);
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
 * Places are in world units: a world unit is 1 / 16 of a pixel of the map at
 * 1x (the units of src), from the view's top left square, as for the hit
 * areas. */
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
    BYTE offX = 0, offY = 0;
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

    scale = dst->w / src->w;
    /* Screen pixels to one world unit, and the screen place of world unit
       0 on each axis. */
    k = scale / (float)LV_HITBOX_WU_PER_PIXEL;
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
    SDL_Rect clip, oldClip;
    bool hadClip;

    if (n <= 0) return;
    if (n > LV_MAP_NUMBERS_MAX) n = LV_MAP_NUMBERS_MAX;

    /* src is in pixels of the map at 1x, 16 a square. */
    scale = dst->w / src->w;
    tilePx = (float)TILE_SIZE_X * scale;
    pxScale = lvDrawPixelScale();
    edge = lvTankBarPointsToPixels(LV_BUILDER_EDGE_POINTS, pxScale);

    /* The place of each number once, for both passes. */
    for (i = 0; i < n; i++) {
        LvBuilderNumber *num = &nums[count];
        LvPillLabelLayout l;
        float left = dst->x + ((float)(spots[i].viewX * TILE_SIZE_X) - src->x) * scale;
        float top = dst->y + ((float)(spots[i].viewY * TILE_SIZE_Y) - src->y) * scale;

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
    LvTankMark m;

    if (src->w <= 0.0f || src->h <= 0.0f) return;
    lv_clientMutexWaitFor();
    shown = lv_screenSelectedBaseSquare(&vx, &vy);
    lv_clientMutexRelease();
    if (!shown) return;
    /* src is in pixels of the map at 1x, 16 a square. */
    scale = dst->w / src->w;
    tilePx = (float)TILE_SIZE_X * scale;
    pxScale = lvDrawPixelScale();
    if (!lvTankBarsVisible(tilePx, pxScale)) return;
    left = dst->x + ((float)(vx * TILE_SIZE_X) - src->x) * scale;
    top = dst->y + ((float)(vy * TILE_SIZE_Y) - src->y) * scale;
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
static void lvDrawRingBand(float cx, float cy, float rIn, float rOut, SDL_FColor col) {
    SDL_Vertex v[(LV_FLASH_SEGMENTS + 1) * 2];
    int idx[LV_FLASH_SEGMENTS * 6];
    int i;

    if (rIn < 0.0f) rIn = 0.0f;
    if (rOut <= rIn) return;
    for (i = 0; i <= LV_FLASH_SEGMENTS; i++) {
        float a = (float)i * (2.0f * SDL_PI_F / (float)LV_FLASH_SEGMENTS);
        float c = SDL_cosf(a), s = SDL_sinf(a);
        v[i * 2].position.x = cx + c * rIn;
        v[i * 2].position.y = cy + s * rIn;
        v[i * 2].color = col;
        v[i * 2].tex_coord.x = 0.0f;
        v[i * 2].tex_coord.y = 0.0f;
        v[i * 2 + 1].position.x = cx + c * rOut;
        v[i * 2 + 1].position.y = cy + s * rOut;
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
    SDL_Rect clip, oldClip;
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    bool hadClip = FALSE;
    bool begun = FALSE;
    LvPingShown pings[LV_PING_SHOWN_MAX];
    char names[LV_PING_SHOWN_MAX][PLAYER_NAME_LEN];
    int count, i;

    if (sdlRenderer == NULL) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;
    /* src is in pixels of the map at 1x, 16 a square. */
    scale = dst->w / src->w;
    tilePx = (float)TILE_SIZE_X * scale;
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
        cx = ((float)((int)(wx >> 8) - (int)offX) + 0.5f) * (float)TILE_SIZE_X;
        cy = ((float)((int)(wy >> 8) - (int)offY) + 0.5f) * (float)TILE_SIZE_Y;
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
    SDL_Rect view;

    if (!s_eventFlash.on) return;
    if (src->w <= 0.0f || src->h <= 0.0f) return;

    /* src is in pixels of the map at 1x, 16 a square. */
    scale = dst->w / src->w;
    lv_screenGetOffsets(&offX, &offY);
    /* The middle of the event's square, in pixels of the map at 1x and then
       on screen. */
    cx = ((float)(s_eventFlash.mapX - (int)offX) + 0.5f) * (float)TILE_SIZE_X;
    cy = ((float)(s_eventFlash.mapY - (int)offY) + 0.5f) * (float)TILE_SIZE_Y;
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
    lv_drawEventFlashAt(cx, cy, (float)TILE_SIZE_X * scale, &view);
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

/* The scale the tile atlas was built at (buildTileAtlas): a cell of the
 * classic 1x layout at (x, y, w, h) is at (x, y, w, h) times this in the
 * atlas. */
int lv_drawGetSheetScale(void) {
    return s_sheetScale;
}
