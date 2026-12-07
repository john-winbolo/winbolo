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
*Name:          SDL3 Draw — Status panel renderers
*Filename:      sdl3draw_status.c
*Purpose:
*  Phase C of plans/ctrailer.md — pure mechanical extract of
*  status / message / HUD rendering from sdl3draw.c so the
*  standalone log viewer can call the same renderers as the
*  live game.  Bodies are byte-identical to the originals;
*  the only changes are (a) two static helpers became static
*  in this module, and (b) module-private (a)-class state
*  (renderer/atlas/fonts/zoom/edge offsets) is populated by
*  setters from sdl3draw.c instead of being mutated in place.
*
*  Linked into both CLIENT_SOURCES and LOGVIEWER_IMGUI_SOURCES.
*********************************************************/

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>
#include <string.h>

#include "sdl3draw_status.h"
#include "text_cache_pick.h"  /* which slot of the text texture cache */
#include "../tiles.h"
#include "../ui_mode.h"
#include "../positions.h"
#include "../status_grid.h"   /* sdl3StatusItemPos: the one grid sum */
#include "global.h"
#include "viewport_types.h"  /* MAIN_SCREEN_SIZE_X/Y */
#include "screentank.h"
#include "alliance_enums.h"
#include "tilenum.h"
#include "tank_label.h"      /* the shared name + flag / brain-icon drawer */
#include "newswire_slide.h"  /* newswireSuffixStart */
#include "window_colours.h"  /* the skin's [WindowPalette] */

/* Local copies of constants that sdl3draw.c keeps as file-local
 * #defines. Duplicating them is the simplest way to keep this
 * module self-contained. */
#define SDL3_MSG_LEN 512

/* -----------------------------------------------------------------
 * (a)-class statics — populated by setters from sdl3draw.c.
 * sdl3draw.c keeps its own copies for its other uses; this module
 * has its own private copies for the moved renderers.
 * ----------------------------------------------------------------- */
static SDL_Renderer *gRenderer      = NULL;
static SDL_Texture  *gTilesTex      = NULL;

static int           gZoomFactor    = 1;
static int           gSheetScale    = 1;

static TTF_Font     *gFontMsg       = NULL;
static TTF_Font     *gFontKD        = NULL;
static TTF_Font     *gFontTiny      = NULL;

static TTF_Font     *gFallbackFontMsg   = NULL;
static TTF_Font     *gFallbackFontKD    = NULL;
static TTF_Font     *gFallbackFontTiny  = NULL;

static int           gCurrentEdgeX  = 0;
static int           gCurrentEdgeY  = 0;

#if defined(WINBOLO_VOICE)
/* Tank-label microphone icons; on unless the player turns them off in
 * Settings.  Persisted by gamefront.c through the winbolo.c wrappers. */
static bool          gShowMicIcons  = true;
#endif

static SDL_Texture  *gTankBarsTex   = NULL;
static SDL_Texture  *gBaseBarsTex   = NULL;

static float         gStatusTanksOrgX = -1, gStatusTanksOrgY = -1;
static float         gStatusPillsOrgX = -1, gStatusPillsOrgY = -1;
static float         gStatusBasesOrgX = -1, gStatusBasesOrgY = -1;

/* -----------------------------------------------------------------
 * (b)-class statics — owned by this module, moved verbatim from
 * sdl3draw.c.
 * ----------------------------------------------------------------- */
/* The classic view's label cache — textures built on the main window's
 * renderer by the shared drawer in tank_label.c. The overview hosts hold
 * their own caches for their renderers. */
static TankLabelCache gLabelCache;
/* The classic view's smart-ping names, in a cache of their own. Both are
 * keyed on the player slot, and a ping marker's line is the bare name while
 * the tank's is the full label, so one cache holding both would rebuild the
 * same slot's texture twice a frame. */
static TankLabelCache gPingNameCache;

static char gMsgTop[SDL3_MSG_LEN];
static char gMsgBottom[SDL3_MSG_LEN];
/* SDL_GetTicks when the message lines last changed to something non-empty */
static Uint64 gMsgActivityTick = 0;
static int  gCachedKills  = 0;
static int  gCachedDeaths = 0;

/* One newswire line's SDL_ttf texture, rebuilt only when the text it shows
   changes. The classic newswire and the touch layout's keep separate pairs,
   since they draw at different sizes. */
typedef struct NewswireLineCache {
  SDL_Texture *tex;
  char         str[SDL3_MSG_LEN];
  int          w, h;
} NewswireLineCache;
static NewswireLineCache gMsgLineTop;
static NewswireLineCache gMsgLineBot;
static NewswireLineCache gTouchLineTop;
static NewswireLineCache gTouchLineBot;
/* The face the touch pair was rendered in: a new one (another size) makes
   them stale even where the text has not changed. */
static TTF_Font         *gTouchLineFont = NULL;

/* Cached SDL_ttf textures for the kills/deaths text */
static SDL_Texture *gTexKills     = NULL;
static SDL_Texture *gTexDeaths    = NULL;
static char         gTexKillsStr[16];
static char         gTexDeathsStr[16];
static int          gTexKillsW,  gTexKillsH;
static int          gTexDeathsW, gTexDeathsH;

/* Cached status bar values for tablet overlay */
static BYTE gCachedTankShells = 0, gCachedTankMines = 0, gCachedTankArmour = 0, gCachedTankTrees = 0;
/* The caps the four bars are drawn against, cached alongside the amounts:
   this file runs on the render thread and has no sim to ask. Each caller
   passes its own — a client its ClientSim's rules, the viewer its own
   holder. Seeded at the classic 40 so a frame drawn before the first
   update is not a divide by zero. */
static BYTE gCachedTankFullShells = 40, gCachedTankFullMines = 40,
            gCachedTankFullArmour = 40, gCachedTankFullTrees = 40;
static BYTE gCachedBaseShells = 0, gCachedBaseMines = 0, gCachedBaseArmour = 0;
static BYTE gCachedBaseFullShells = 90, gCachedBaseFullMines = 90,
            gCachedBaseFullArmour = 90;
static bool gCachedBaseValid = false;

/* Text drawn through sdl3DrawStatusTextTexture, kept as textures so a string
   drawn every frame is rasterised and uploaded once instead of every frame:
   the pill and base numbers in the status panels, the start countdown, the
   item view's name and the other captions sdl3draw.c draws. Made and
   destroyed each frame, each one cost a render, a texture and an upload
   every frame: up to 32 a frame with the pill and base numbers on.

   A slot is kept for the renderer, face, face size and colour it was
   rendered with, so a new face (a zoom change reopens them) or another
   renderer never reuses one. The pill and base numbers are the same sixteen
   strings in one face, so the slots hold them all with room for the
   captions; when every slot is taken the one drawn longest ago goes. All
   are dropped by sdl3DrawStatusShutdown, ahead of the fonts and the
   renderer. */
#define TEXT_CACHE_SLOTS 32

/* The texture of the slot with the same index in gTextCacheKeys. */
typedef struct TextCacheTexture {
  SDL_Texture *tex;
  int          w, h;
} TextCacheTexture;

/* What each slot was rendered from and when it was last drawn. Which slot a
   piece of text uses is textCachePick (text_cache_pick.h). key.str is
   SDL_strdup'd and owned here; NULL when the slot is empty. */
static TextCacheEntry   gTextCacheKeys[TEXT_CACHE_SLOTS];
static TextCacheTexture gTextCacheTex[TEXT_CACHE_SLOTS];
static Uint64           gTextCacheClock = 0;

static void textCacheSlotDrop(int i) {
  if (gTextCacheTex[i].tex) SDL_DestroyTexture(gTextCacheTex[i].tex);
  SDL_free((void *)gTextCacheKeys[i].key.str);
  SDL_zero(gTextCacheTex[i]);
  SDL_zero(gTextCacheKeys[i]);
}

static void textCacheFlush(void) {
  for (int i = 0; i < TEXT_CACHE_SLOTS; i++) textCacheSlotDrop(i);
  gTextCacheClock = 0;
}

SDL_Texture *sdl3DrawStatusTextTexture(TTF_Font *font, const char *text,
                                       SDL_Color fg, int *outW, int *outH) {
  if (outW) *outW = 0;
  if (outH) *outH = 0;
  if (!font || !gRenderer || !text || text[0] == '\0') return NULL;

  TextCacheKey want;
  want.renderer = gRenderer;
  want.font     = font;
  want.fontSize = TTF_GetFontSize(font);
  want.r        = fg.r;
  want.g        = fg.g;
  want.b        = fg.b;
  want.a        = fg.a;
  want.str      = text;

  bool hit = false;
  int  slot = textCachePick(gTextCacheKeys, TEXT_CACHE_SLOTS, &want, &hit);
  if (slot < 0) return NULL;

  if (!hit) {
    SDL_Surface *surf = TTF_RenderText_Blended(font, text, 0, fg);
    if (!surf) return NULL;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(gRenderer, surf);
    char *copy = tex ? SDL_strdup(text) : NULL;
    if (!copy) {
      if (tex) SDL_DestroyTexture(tex);
      SDL_DestroySurface(surf);
      return NULL;
    }
    textCacheSlotDrop(slot);
    want.str                 = copy;
    gTextCacheKeys[slot].key = want;
    gTextCacheTex[slot].tex  = tex;
    gTextCacheTex[slot].w    = surf->w;
    gTextCacheTex[slot].h    = surf->h;
    SDL_DestroySurface(surf);
  }

  gTextCacheKeys[slot].lastUsed = ++gTextCacheClock;
  if (outW) *outW = gTextCacheTex[slot].w;
  if (outH) *outH = gTextCacheTex[slot].h;
  return gTextCacheTex[slot].tex;
}

void sdl3DrawStatusRenderText(TTF_Font *font, const char *text, SDL_Color fg,
                              float x, float y) {
  int w = 0;
  int h = 0;
  SDL_Texture *tex = sdl3DrawStatusTextTexture(font, text, fg, &w, &h);
  if (tex) {
    SDL_FRect d = { x, y, (float)w, (float)h };
    SDL_RenderTexture(gRenderer, tex, NULL, &d);
  }
}

/* -----------------------------------------------------------------
 * Local helpers (static — moved verbatim from sdl3draw.c).
 * ----------------------------------------------------------------- */

/*********************************************************
*NAME:          sdl3UpdateTextCache
*PURPOSE:
*  Re-renders a text texture only when the string changes.
*  Compares text against prevStr; if different, destroys
*  the old texture and creates a new one. Stores the new
*  string, texture, and dimensions via the out-pointers.
*********************************************************/
static void sdl3UpdateTextCache(TTF_Font *font, const char *text,
                                SDL_Color fg,
                                SDL_Texture **tex, char *prevStr, size_t prevSize,
                                int *outW, int *outH) {
  if (!text || text[0] == '\0') {
    if (*tex) { SDL_DestroyTexture(*tex); *tex = NULL; }
    prevStr[0] = '\0';
    *outW = *outH = 0;
    return;
  }
  if (*tex && SDL_strcmp(text, prevStr) == 0) return; /* unchanged */

  if (*tex) { SDL_DestroyTexture(*tex); *tex = NULL; }
  SDL_Surface *surf = TTF_RenderText_Blended(font, text, 0, fg);
  if (!surf) { prevStr[0] = '\0'; *outW = *outH = 0; return; }
  *tex = SDL_CreateTextureFromSurface(gRenderer, surf);
  *outW = surf->w;
  *outH = surf->h;
  SDL_DestroySurface(surf);
  SDL_strlcpy(prevStr, text, prevSize);
}

/* The font and width newswireSuffixFits measures against. */
typedef struct NewswireMeasure {
  TTF_Font *font;
  int       maxW;
} NewswireMeasure;

/* Whether all n bytes of s fit in the width: TTF_MeasureString reports how
   many bytes fit, and the suffix fits when that is all of them. */
static bool newswireSuffixFits(const char *s, size_t n, void *user) {
  const NewswireMeasure *m = (const NewswireMeasure *)user;
  size_t fit = 0;
  if (!TTF_MeasureString(m->font, s, n, m->maxW, NULL, &fit)) return false;
  return fit == n;
}

/* Draw one newswire line at (x, y): the rightmost characters of text that fit
   in maxW, which is how a line scrolling in from the right reads in a box too
   narrow for all of it. The font is the fixed-width Sarasa Mono, so each
   character the newswire scrolls by moves the line the same distance and the
   two lines stay in step. CJK characters there are two cells wide and more
   than one byte long, so the part shown is found by measuring suffixes, not
   by counting from the start. An empty text drops the texture. */
static SDL_Color statusTextColour(void);

static void newswireLineDraw(TTF_Font *font, const char *text, float x,
                             float y, float maxW, Uint8 alpha,
                             NewswireLineCache *c) {
  SDL_Color white = statusTextColour();
  const char *shown = text;
  size_t len = SDL_strlen(text);
  if (len > 0) {
    size_t fit = 0;
    TTF_MeasureString(font, text, len, (int)maxW, NULL, &fit);
    if (fit < len) {
      NewswireMeasure m = { font, (int)maxW };
      shown = text + newswireSuffixStart(text, len, newswireSuffixFits, &m);
      /* The cut is counted in bytes; start on a whole character. */
      while ((*shown & 0xC0) == 0x80) shown++;
    }
  }
  sdl3UpdateTextCache(font, shown, white, &c->tex, c->str, sizeof(c->str),
                      &c->w, &c->h);
  if (c->tex) {
    SDL_FRect d = { x, y, (float)c->w, (float)c->h };
    SDL_SetTextureAlphaMod(c->tex, alpha);
    SDL_RenderTexture(gRenderer, c->tex, NULL, &d);
    SDL_SetTextureAlphaMod(c->tex, 255);
  }
}

static void newswireLineDrop(NewswireLineCache *c) {
  if (c->tex) { SDL_DestroyTexture(c->tex); c->tex = NULL; }
  c->str[0] = '\0';
  c->w = c->h = 0;
}

/* The colour the newswire, kills and deaths are drawn in. Their textures are
   kept until the text changes, so when the colour changes (another skin) they
   are dropped here and made again in the new one. */
static SDL_Color gTextColourMade = {200, 200, 200, 255};

static SDL_Color statusTextColour(void) {
  SDL_Color c = windowColour(WINDOW_COLOUR_TEXT);
  if (c.r != gTextColourMade.r || c.g != gTextColourMade.g ||
      c.b != gTextColourMade.b) {
    newswireLineDrop(&gMsgLineTop);
    newswireLineDrop(&gMsgLineBot);
    newswireLineDrop(&gTouchLineTop);
    newswireLineDrop(&gTouchLineBot);
    if (gTexKills)  { SDL_DestroyTexture(gTexKills);  gTexKills  = NULL; }
    if (gTexDeaths) { SDL_DestroyTexture(gTexDeaths); gTexDeaths = NULL; }
    gTexKillsStr[0]  = '\0';
    gTexDeathsStr[0] = '\0';
    gTextColourMade = c;
  }
  return c;
}

/* Whether either line has anything but spaces: once a message has scrolled
   out the lines are all blank cells, not empty, and a newswire that hides
   has nothing to show. */
static bool newswireHasText(void) {
  for (const char *p = gMsgTop; *p; p++) if (*p != ' ') return true;
  for (const char *p = gMsgBottom; *p; p++) if (*p != ' ') return true;
  return false;
}

void sdl3DrawNewswireStrip(TTF_Font *font, float x, float y, float w,
                           float edge, float slide, Uint8 textAlpha,
                           Uint8 backAlpha, float frame) {
  SDL_assert(sdl3DrawOnRenderThread());
  if (!gRenderer || !font || slide >= 1.0f || edge <= y || w <= 16.0f) return;
  if (!newswireHasText()) return;
  if (font != gTouchLineFont) {
    newswireLineDrop(&gTouchLineTop);
    newswireLineDrop(&gTouchLineBot);
    gTouchLineFont = font;
  }

  float lineH = (float)TTF_GetFontHeight(font);
  float h     = lineH * 2.0f + 12.0f;
  float top   = y + slide * (edge - y);

  SDL_Rect clip = { (int)x, (int)y, (int)w, (int)(edge - y) };
  SDL_SetRenderClipRect(gRenderer, &clip);

  /* The bar along the strip's top, light over dark in the background art's
     two bevel grays, as the bars between the touch layout's panels are. It
     is part of the strip: it slides with it and is not there while the
     strip is not. The backing and the lines start under it. */
  if (frame > 0.0f) {
    SDL_FRect light = { x, top, w, frame * 0.5f };
    SDL_FRect dark  = { x, top + frame * 0.5f, w, frame * 0.5f };
    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(gRenderer, 165, 165, 165, 255);
    SDL_RenderFillRect(gRenderer, &light);
    SDL_SetRenderDrawColor(gRenderer, 49, 49, 49, 255);
    SDL_RenderFillRect(gRenderer, &dark);
    top += frame;
  }

  SDL_FRect back = { x, top, w, h };
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, backAlpha);
  SDL_RenderFillRect(gRenderer, &back);
  SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);

  newswireLineDraw(font, gMsgTop, x + 8.0f, top + 4.0f, w - 16.0f, textAlpha,
                   &gTouchLineTop);
  newswireLineDraw(font, gMsgBottom, x + 8.0f, top + 4.0f + lineH + 2.0f,
                   w - 16.0f, textAlpha, &gTouchLineBot);

  SDL_SetRenderClipRect(gRenderer, NULL);
}

/*********************************************************
*NAME:          sdl3RenderCachedText
*PURPOSE:
*  Renders the cached message lines and kills/deaths onto
*  the current render target. Called just before every
*  SDL_RenderPresent so text is composited in one pass.
*********************************************************/
void sdl3RenderCachedText(void) {
  SDL_assert(sdl3DrawOnRenderThread());
  if (!gRenderer) return;
  int zf = gZoomFactor;

  if (gFontMsg) {
    /* Clip to the newswire rectangle so text doesn't bleed outside the border */
    SDL_Rect msgClip = {
      zf * MESSAGE_LEFT,
      zf * MESSAGE_TOP,
      zf * MESSAGE_BOX_WIDTH,
      zf * MESSAGE_HEIGHT
    };
    SDL_SetRenderClipRect(gRenderer, &msgClip);

    newswireLineDraw(gFontMsg, gMsgTop, (float)(zf * MESSAGE_TOP_LINE_X),
                     (float)(zf * MESSAGE_TOP_LINE_Y),
                     (float)(zf * MESSAGE_BOX_WIDTH), 255, &gMsgLineTop);
    newswireLineDraw(gFontMsg, gMsgBottom, (float)(zf * MESSAGE_BOTTOM_LINE_X),
                     (float)(zf * MESSAGE_BOTTOM_LINE_Y),
                     (float)(zf * MESSAGE_BOX_WIDTH), 255, &gMsgLineBot);

    SDL_SetRenderClipRect(gRenderer, NULL);
  }

  sdl3DrawKillsDeathsAt((float)(zf * STATUS_KILLS_LEFT),
                        (float)(zf * STATUS_KILLS_TOP),
                        (float)(zf * STATUS_DEATHS_LEFT),
                        (float)(zf * STATUS_DEATHS_TOP));
}

/* The cached kills and deaths numbers, each with its top left at the given
   point of the current render target. The classic screen puts them at the
   background art's two boxes; the touch layout has a panel of its own for
   them (sdl3draw.c). */
void sdl3DrawKillsDeathsAt(float killsX, float killsY,
                           float deathsX, float deathsY) {
  SDL_assert(sdl3DrawOnRenderThread());
  if (!gRenderer || !gFontKD) return;
  SDL_Color white = statusTextColour();
  char buf[16];

  snprintf(buf, sizeof(buf), "%d", gCachedKills  > 99 ? 99 : gCachedKills);
  sdl3UpdateTextCache(gFontKD, buf, white,
                      &gTexKills, gTexKillsStr, sizeof(gTexKillsStr),
                      &gTexKillsW, &gTexKillsH);
  if (gTexKills) {
    SDL_FRect d = { killsX, killsY, (float)gTexKillsW, (float)gTexKillsH };
    SDL_RenderTexture(gRenderer, gTexKills, NULL, &d);
  }

  snprintf(buf, sizeof(buf), "%d", gCachedDeaths > 99 ? 99 : gCachedDeaths);
  sdl3UpdateTextCache(gFontKD, buf, white,
                      &gTexDeaths, gTexDeathsStr, sizeof(gTexDeathsStr),
                      &gTexDeathsW, &gTexDeathsH);
  if (gTexDeaths) {
    SDL_FRect d = { deathsX, deathsY, (float)gTexDeathsW, (float)gTexDeathsH };
    SDL_RenderTexture(gRenderer, gTexDeaths, NULL, &d);
  }
}

/*--------------------------------------------------------
 * Helper: look up (dstX, dstY) within a status panel for
 * item number n (1-based) using the positions.h grid.
 * type: 0=base, 1=pill, 2=tank
 * Not static: the log viewer's HUD panel places its icons with
 * it too (declared in sdl3draw_status.h).
 *--------------------------------------------------------*/
void sdl3StatusItemPos(int n, int type, int *outX, int *outY) {
  /* All three panels share the same grid layout (status_grid.h). */
  (void)type;
  statusGridItemPos(n, outX, outY);
}

/* The renderer's draw colour set to one of the skin's window colours. */
static void setDrawColour(WindowColour which) {
  SDL_Color c = windowColour(which);
  SDL_SetRenderDrawColor(gRenderer, c.r, c.g, c.b, 255);
}

/* Helper: get panel origin in zoomed pixels, using override if set */
static void statusPanelOrigin(int panelType, int zf, float *ox, float *oy) {
  switch (panelType) {
    case 0: /* bases */
      *ox = (gStatusBasesOrgX >= 0) ? gStatusBasesOrgX : (float)(zf * STATUS_BASES_LEFT);
      *oy = (gStatusBasesOrgY >= 0) ? gStatusBasesOrgY : (float)(zf * STATUS_BASES_TOP);
      break;
    case 1: /* pills */
      *ox = (gStatusPillsOrgX >= 0) ? gStatusPillsOrgX : (float)(zf * STATUS_PILLS_LEFT);
      *oy = (gStatusPillsOrgY >= 0) ? gStatusPillsOrgY : (float)(zf * STATUS_PILLS_TOP);
      break;
    default: /* tanks */
      *ox = (gStatusTanksOrgX >= 0) ? gStatusTanksOrgX : (float)(zf * STATUS_TANKS_LEFT);
      *oy = (gStatusTanksOrgY >= 0) ? gStatusTanksOrgY : (float)(zf * STATUS_TANKS_TOP);
      break;
  }
}

void sdl3DrawSetBasesStatusClear(void) {
  if (!gRenderer) return;
  int zf = gZoomFactor;
  float orgX, orgY;
  statusPanelOrigin(0, zf, &orgX, &orgY);
  /* Fill the bases panel area directly on the framebuffer */
  setDrawColour(WINDOW_COLOUR_PANELS);
  SDL_FRect area = { orgX, orgY,
                     (float)(zf * STATUS_BASES_WIDTH), (float)(zf * STATUS_BASES_HEIGHT) };
  SDL_RenderFillRect(gRenderer, &area);
  /* Centre base icon (full tile sprite, not the small status icon) */
  if (gTilesTex) {
    SDL_FRect src = { (float)(BASE_GOOD_X * gSheetScale), (float)(BASE_GOOD_Y * gSheetScale),
                      (float)(TILE_SIZE_X * gSheetScale),  (float)(TILE_SIZE_Y * gSheetScale) };
    SDL_FRect dst = {
      orgX + (float)(zf * STATUS_BASES_MIDDLE_ICON_X),
      orgY + (float)(zf * STATUS_BASES_MIDDLE_ICON_Y),
      (float)(zf * TILE_SIZE_X), (float)(zf * TILE_SIZE_Y)
    };
    SDL_RenderTexture(gRenderer, gTilesTex, &src, &dst);
  }
}

void sdl3DrawStatusBase(BYTE baseNum, baseAlliance ba, bool labels) {
  if (!gRenderer || !gTilesTex) return;
  if (baseNum < 1 || baseNum > 16) return;

  /* A base a scenario took off the map leaves its place empty. The place
     is painted the panel colour rather than skipped, because the pushed
     update (frontEndStatusBase) draws over the icon the slot showed before,
     with no clear of the panel first. */
  if (ba == baseOffMap) {
    int emptyX, emptyY;
    float emptyOrgX, emptyOrgY;
    sdl3StatusItemPos(baseNum, 0, &emptyX, &emptyY);
    statusPanelOrigin(0, gZoomFactor, &emptyOrgX, &emptyOrgY);
    SDL_FRect empty = {
      emptyOrgX + (float)(gZoomFactor * emptyX),
      emptyOrgY + (float)(gZoomFactor * emptyY),
      (float)(gZoomFactor * STATUS_ITEM_SIZE_X),
      (float)(gZoomFactor * STATUS_ITEM_SIZE_Y)
    };
    setDrawColour(WINDOW_COLOUR_PANELS);
    SDL_RenderFillRect(gRenderer, &empty);
    return;
  }

  int srcX, srcY;
  switch (ba) {
    case baseDead:      srcX=STATUS_ITEM_DEAD_X;      srcY=STATUS_ITEM_DEAD_Y;      break;
    case baseNeutral:   srcX=STATUS_BASE_NEUTRAL_X;   srcY=STATUS_BASE_NEUTRAL_Y;   break;
    case baseOwnGood:   srcX=STATUS_BASE_GOOD_X;      srcY=STATUS_BASE_GOOD_Y;      break;
    case baseAllieGood: srcX=STATUS_BASE_ALLIEGOOD_X; srcY=STATUS_BASE_ALLIEGOOD_Y; break;
    case baseEvil:      srcX=STATUS_BASE_EVIL_X;      srcY=STATUS_BASE_EVIL_Y;      break;
    default:            srcX=STATUS_BASE_NEUTRAL_X;   srcY=STATUS_BASE_NEUTRAL_Y;   break;
  }

  int itemX, itemY;
  sdl3StatusItemPos(baseNum, 0, &itemX, &itemY);
  int zf = gZoomFactor;
  float orgX, orgY;
  statusPanelOrigin(0, zf, &orgX, &orgY);
  int ss = gSheetScale;
  SDL_FRect src = { (float)(srcX * ss), (float)(srcY * ss),
                    (float)(STATUS_ITEM_SIZE_X * ss), (float)(STATUS_ITEM_SIZE_Y * ss) };
  SDL_FRect dst = {
    orgX + (float)(zf * itemX),
    orgY + (float)(zf * itemY),
    (float)(zf * STATUS_ITEM_SIZE_X), (float)(zf * STATUS_ITEM_SIZE_Y)
  };
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(gRenderer, gTilesTex, &src, &dst);
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_BLEND);

  if (labels == TRUE && gFontTiny) {
    char str[4];
    SDL_Color white = windowColour(WINDOW_COLOUR_TEXT);
    sprintf(str, "%d", baseNum - 1);
    sdl3DrawStatusRenderText(gFontTiny, str, white, dst.x, dst.y);
  }
}

void sdl3DrawCopyBasesStatus(int x, int y) {
  (void)x; (void)y;
  /* Icons drawn directly to framebuffer — no-op. */
}

void sdl3DrawSetPillsStatusClear(void) {
  if (!gRenderer) return;
  int zf = gZoomFactor;
  float orgX, orgY;
  statusPanelOrigin(1, zf, &orgX, &orgY);
  setDrawColour(WINDOW_COLOUR_PANELS);
  SDL_FRect area = { orgX, orgY,
                     (float)(zf * STATUS_PILLS_WIDTH), (float)(zf * STATUS_PILLS_HEIGHT) };
  SDL_RenderFillRect(gRenderer, &area);
  /* Centre pill icon (full tile PILL_GOOD15 sprite) */
  if (gTilesTex) {
    SDL_FRect src = { (float)(PILL_GOOD15_X * gSheetScale), (float)(PILL_GOOD15_Y * gSheetScale),
                      (float)(TILE_SIZE_X * gSheetScale),   (float)(TILE_SIZE_Y * gSheetScale) };
    SDL_FRect dst = {
      orgX + (float)(zf * STATUS_PILLS_MIDDLE_ICON_X),
      orgY + (float)(zf * STATUS_PILLS_MIDDLE_ICON_Y),
      (float)(zf * TILE_SIZE_X), (float)(zf * TILE_SIZE_Y)
    };
    SDL_RenderTexture(gRenderer, gTilesTex, &src, &dst);
  }
}

void sdl3DrawStatusPillbox(BYTE pillNum, pillAlliance pa, bool labels) {
  if (!gRenderer || !gTilesTex) return;
  if (pillNum < 1 || pillNum > 16) return;

  /* A pillbox a scenario took off the map leaves its place empty. The
     place is painted the panel colour rather than skipped, because the
     pushed update (frontEndStatusPillbox) draws over the icon the slot
     showed before, with no clear of the panel first. */
  if (pa == pillOffMap) {
    int emptyX, emptyY;
    float emptyOrgX, emptyOrgY;
    sdl3StatusItemPos(pillNum, 1, &emptyX, &emptyY);
    statusPanelOrigin(1, gZoomFactor, &emptyOrgX, &emptyOrgY);
    SDL_FRect empty = {
      emptyOrgX + (float)(gZoomFactor * emptyX),
      emptyOrgY + (float)(gZoomFactor * emptyY),
      (float)(gZoomFactor * STATUS_ITEM_SIZE_X),
      (float)(gZoomFactor * STATUS_ITEM_SIZE_Y)
    };
    setDrawColour(WINDOW_COLOUR_PANELS);
    SDL_RenderFillRect(gRenderer, &empty);
    return;
  }

  int srcX, srcY;
  switch (pa) {
    case pillDead:      srcX=STATUS_ITEM_DEAD_X;           srcY=STATUS_ITEM_DEAD_Y;           break;
    case pillNeutral:   srcX=STATUS_PILLBOX_NEUTRAL_X;     srcY=STATUS_PILLBOX_NEUTRAL_Y;     break;
    case pillGood:      srcX=STATUS_PILLBOX_GOOD_X;        srcY=STATUS_PILLBOX_GOOD_Y;        break;
    case pillAllie:     srcX=STATUS_PILLBOX_ALLIEGOOD_X;   srcY=STATUS_PILLBOX_ALLIEGOOD_Y;   break;
    case pillTankGood:  srcX=STATUS_PILLBOX_TANKGOOD_X;    srcY=STATUS_PILLBOX_TANKGOOD_Y;    break;
    case pillTankAllie: srcX=STATUS_PILLBOX_TANKALLIE_X;   srcY=STATUS_PILLBOX_TANKALLIE_Y;   break;
    case pillTankEvil:  srcX=STATUS_PILLBOX_TANKEVIL_X;    srcY=STATUS_PILLBOX_TANKEVIL_Y;    break;
    case pillEvil:      srcX=STATUS_PILLBOX_EVIL_X;        srcY=STATUS_PILLBOX_EVIL_Y;        break;
    default:            srcX=STATUS_PILLBOX_NEUTRAL_X;     srcY=STATUS_PILLBOX_NEUTRAL_Y;     break;
  }

  int itemX, itemY;
  sdl3StatusItemPos(pillNum, 1, &itemX, &itemY);
  int zf = gZoomFactor;
  float orgX, orgY;
  statusPanelOrigin(1, zf, &orgX, &orgY);
  int ss = gSheetScale;
  SDL_FRect src = { (float)(srcX * ss), (float)(srcY * ss),
                    (float)(STATUS_ITEM_SIZE_X * ss), (float)(STATUS_ITEM_SIZE_Y * ss) };
  SDL_FRect dst = {
    orgX + (float)(zf * itemX),
    orgY + (float)(zf * itemY),
    (float)(zf * STATUS_ITEM_SIZE_X), (float)(zf * STATUS_ITEM_SIZE_Y)
  };
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(gRenderer, gTilesTex, &src, &dst);
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_BLEND);

  if (labels == TRUE && gFontTiny) {
    char str[4];
    SDL_Color white = windowColour(WINDOW_COLOUR_TEXT);
    sprintf(str, "%d", pillNum - 1);
    sdl3DrawStatusRenderText(gFontTiny, str, white, dst.x, dst.y);
  }
}

void sdl3DrawCopyPillsStatus(int x, int y) {
  (void)x; (void)y;
  /* Icons drawn directly to framebuffer — no-op. */
}

void sdl3DrawSetTanksStatusClear(void) {
  if (!gRenderer) return;
  int zf = gZoomFactor;
  float orgX, orgY;
  statusPanelOrigin(2, zf, &orgX, &orgY);
  setDrawColour(WINDOW_COLOUR_PANELS);
  SDL_FRect area = { orgX, orgY,
                     (float)(zf * STATUS_TANKS_WIDTH), (float)(zf * STATUS_TANKS_HEIGHT) };
  SDL_RenderFillRect(gRenderer, &area);
  /* Centre tank icon (full tile TANK_SELF_0 sprite) */
  if (gTilesTex) {
    SDL_FRect src = { (float)(TANK_SELF_0_X * gSheetScale), (float)(TANK_SELF_0_Y * gSheetScale),
                      (float)(TILE_SIZE_X * gSheetScale),   (float)(TILE_SIZE_Y * gSheetScale) };
    SDL_FRect dst = {
      orgX + (float)(zf * STATUS_TANKS_MIDDLE_ICON_X),
      orgY + (float)(zf * STATUS_TANKS_MIDDLE_ICON_Y),
      (float)(zf * TILE_SIZE_X), (float)(zf * TILE_SIZE_Y)
    };
    SDL_RenderTexture(gRenderer, gTilesTex, &src, &dst);
  }
}

void sdl3DrawStatusTank(BYTE tankNum, tankAlliance ta) {
  if (!gRenderer || !gTilesTex) return;
  if (tankNum < 1 || tankNum > 16) return;

  int srcX, srcY;
  switch (ta) {
    case tankNone: srcX=STATUS_TANK_NONE_X; srcY=STATUS_TANK_NONE_Y; break;
    case tankSelf: srcX=STATUS_TANK_SELF_X; srcY=STATUS_TANK_SELF_Y; break;
    case tankAllie:srcX=STATUS_TANK_GOOD_X; srcY=STATUS_TANK_GOOD_Y; break;
    case tankEvil: srcX=STATUS_TANK_EVIL_X; srcY=STATUS_TANK_EVIL_Y; break;
    default:       srcX=STATUS_TANK_NONE_X; srcY=STATUS_TANK_NONE_Y; break;
  }

  int itemX, itemY;
  sdl3StatusItemPos(tankNum, 2, &itemX, &itemY);
  int zf = gZoomFactor;
  float orgX, orgY;
  statusPanelOrigin(2, zf, &orgX, &orgY);
  int ss = gSheetScale;
  SDL_FRect src = { (float)(srcX * ss), (float)(srcY * ss),
                    (float)(STATUS_ITEM_SIZE_X * ss), (float)(STATUS_ITEM_SIZE_Y * ss) };
  SDL_FRect dst = {
    orgX + (float)(zf * itemX),
    orgY + (float)(zf * itemY),
    (float)(zf * STATUS_ITEM_SIZE_X), (float)(zf * STATUS_ITEM_SIZE_Y)
  };
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(gRenderer, gTilesTex, &src, &dst);
  SDL_SetTextureBlendMode(gTilesTex, SDL_BLENDMODE_BLEND);
}

void sdl3DrawCopyTanksStatus(int x, int y) {
  (void)x; (void)y;
  /* Icons drawn directly to framebuffer — no-op. */
}

void sdl3DrawStatusTankBars(int x, int y, BYTE shells, BYTE mines, BYTE armour, BYTE trees,
                            BYTE fullShells, BYTE fullMines, BYTE fullArmour, BYTE fullTrees) {
  /* Cache-only — may run on the server-tick thread. The texture is rebuilt
     from this cache on the render thread by sdl3RenderTankBarsTex(), called
     each frame from sdl3RenderStatusPanels(). */
  (void)x; (void)y;
  gCachedTankShells = shells;
  gCachedTankMines = mines;
  gCachedTankArmour = armour;
  gCachedTankTrees = trees;
  gCachedTankFullShells = fullShells;
  gCachedTankFullMines = fullMines;
  gCachedTankFullArmour = fullArmour;
  gCachedTankFullTrees = fullTrees;
}

/* Render thread only: rebuild the tank resource-bar texture from cache. */
void sdl3RenderTankBarsTex(void) {
  BYTE shells = gCachedTankShells;
  BYTE mines  = gCachedTankMines;
  BYTE armour = gCachedTankArmour;
  BYTE trees  = gCachedTankTrees;
  SDL_assert(sdl3DrawOnRenderThread());
  if (!gRenderer || !gTankBarsTex) return;

  /* Save/restore the caller's target: this runs mid-frame from
     sdl3RenderStatusPanels, where the active target may be the game
     render-to-texture (gGameRenderTarget), not the screen. */
  SDL_Texture *prevTarget = SDL_GetRenderTarget(gRenderer);
  SDL_SetRenderTarget(gRenderer, gTankBarsTex);
  SDL_SetTextureBlendMode(gTankBarsTex, SDL_BLENDMODE_NONE);

  setDrawColour(WINDOW_COLOUR_BAR_BOXES);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  /* The bars (green unless the skin says) — heights in 1x pixels, bars grow
     from bottom */
  setDrawColour(WINDOW_COLOUR_BARS);

  int h = STATUS_TANK_BARS_HEIGHT;
  int bw = STATUS_TANK_BARS_WIDTH;

  /* Each bar fills at its own cap, so the classic 40 still draws 80 pixels
     and a raised cap draws the same bar with a finer step. A cap of 0 would
     divide by zero, so it draws as empty. */
  float sShells = gCachedTankFullShells ? (float)BAR_TANK_FULL_PIXELS / gCachedTankFullShells : 0.0f;
  float sMines  = gCachedTankFullMines  ? (float)BAR_TANK_FULL_PIXELS / gCachedTankFullMines  : 0.0f;
  float sArmour = gCachedTankFullArmour ? (float)BAR_TANK_FULL_PIXELS / gCachedTankFullArmour : 0.0f;
  float sTrees  = gCachedTankFullTrees  ? (float)BAR_TANK_FULL_PIXELS / gCachedTankFullTrees  : 0.0f;

  SDL_FRect rShells = { 0.0f,
                        (float)h - sShells * shells,
                        (float)bw,
                        sShells * shells };
  SDL_FRect rMines  = { (float)STATUS_TANK_MINES,
                        (float)h - sMines * mines,
                        (float)bw,
                        sMines * mines };
  SDL_FRect rArmour = { (float)STATUS_TANK_ARMOUR,
                        (float)h - sArmour * armour,
                        (float)bw,
                        sArmour * armour };
  SDL_FRect rTrees  = { (float)STATUS_TANK_TREES,
                        (float)h - sTrees * trees,
                        (float)bw,
                        sTrees * trees };

  if (shells > 0) SDL_RenderFillRect(gRenderer, &rShells);
  if (mines  > 0) SDL_RenderFillRect(gRenderer, &rMines);
  if (armour > 0) SDL_RenderFillRect(gRenderer, &rArmour);
  if (trees  > 0) SDL_RenderFillRect(gRenderer, &rTrees);

  SDL_SetRenderTarget(gRenderer, prevTarget);
}

void sdl3DrawCopyTankStatusBars(int x, int y) {
  (void)x; (void)y;
  /* Panel texture is read by sdl3RenderStatusPanels each frame — no-op. */
}

void sdl3DrawStatusBaseBars(int x, int y, BYTE shells, BYTE mines, BYTE armour,
                            BYTE fullShells, BYTE fullMines, BYTE fullArmour,
                            bool redraw) {
  /* Cache-only — may run on the server-tick thread. The texture is rebuilt
     from this cache on the render thread by sdl3RenderBaseBarsTex(), called
     each frame from sdl3RenderStatusPanels(). */
  (void)x; (void)y; (void)redraw;
  gCachedBaseShells = shells;
  gCachedBaseMines = mines;
  gCachedBaseArmour = armour;
  gCachedBaseFullShells = fullShells;
  gCachedBaseFullMines = fullMines;
  gCachedBaseFullArmour = fullArmour;
  gCachedBaseValid = (shells > 0 || mines > 0 || armour > 0);
}

/* Render thread only: rebuild the base resource-bar texture from cache. */
void sdl3RenderBaseBarsTex(void) {
  BYTE shells = gCachedBaseShells;
  BYTE mines  = gCachedBaseMines;
  BYTE armour = gCachedBaseArmour;
  SDL_assert(sdl3DrawOnRenderThread());
  if (!gRenderer || !gBaseBarsTex) return;

  /* Save/restore the caller's target (see sdl3RenderTankBarsTex). */
  SDL_Texture *prevTarget = SDL_GetRenderTarget(gRenderer);
  SDL_SetRenderTarget(gRenderer, gBaseBarsTex);
  SDL_SetTextureBlendMode(gBaseBarsTex, SDL_BLENDMODE_NONE);

  setDrawColour(WINDOW_COLOUR_BAR_BOXES);
  SDL_RenderFillRect(gRenderer, NULL); /* avoid SDL3 Metal sampler bug in SDL_RenderClear */

  if (shells != 0 || mines != 0 || armour != 0) {
    setDrawColour(WINDOW_COLOUR_BARS);

    int bh = STATUS_BASE_BARS_HEIGHT;
    /* Each bar fills at its own cap, so the classic 90 still draws 60 pixels
       and a raised cap draws the same bar with a finer step. A cap of 0 would
       divide by zero, so it draws as empty. */
    float sShells = gCachedBaseFullShells ? (float)BAR_BASE_FULL_PIXELS / gCachedBaseFullShells : 0.0f;
    float sMines  = gCachedBaseFullMines  ? (float)BAR_BASE_FULL_PIXELS / gCachedBaseFullMines  : 0.0f;
    float sArmour = gCachedBaseFullArmour ? (float)BAR_BASE_FULL_PIXELS / gCachedBaseFullArmour : 0.0f;

    SDL_FRect rShells = { 0.0f, 0.0f,
                          sShells * shells, (float)bh };
    SDL_FRect rMines  = { 0.0f, (float)STATUS_BASE_MINES,
                          sMines * mines, (float)bh };
    SDL_FRect rArmour = { 0.0f, (float)STATUS_BASE_ARMOUR,
                          sArmour * armour, (float)bh };

    if (shells > 0) SDL_RenderFillRect(gRenderer, &rShells);
    if (mines  > 0) SDL_RenderFillRect(gRenderer, &rMines);
    if (armour > 0) SDL_RenderFillRect(gRenderer, &rArmour);
  }

  SDL_SetRenderTarget(gRenderer, prevTarget);
}

void sdl3DrawCopyBasesStatusBars(int x, int y) {
  (void)x; (void)y;
  /* Panel texture is read by sdl3RenderStatusPanels each frame — no-op. */
}

void sdl3DrawResetCachedText(void) {
  gMsgTop[0] = '\0';
  gMsgBottom[0] = '\0';
  gMsgActivityTick = 0;
  gCachedKills  = 0;
  gCachedDeaths = 0;
  /* Invalidate texture caches so stale text isn't rendered */
  gTexKillsStr[0]  = '\0';
  gTexDeathsStr[0] = '\0';
  newswireLineDrop(&gMsgLineTop);
  newswireLineDrop(&gMsgLineBot);
  newswireLineDrop(&gTouchLineTop);
  newswireLineDrop(&gTouchLineBot);
  if (gTexKills)  { SDL_DestroyTexture(gTexKills);  gTexKills  = NULL; }
  if (gTexDeaths) { SDL_DestroyTexture(gTexDeaths); gTexDeaths = NULL; }
}

void sdl3DrawMessages(int x, int y, char *top, char *bottom) {
  (void)x; (void)y;
  const char *newTop    = top    ? top    : "";
  const char *newBottom = bottom ? bottom : "";
  /* Cache only — sdl3RenderCachedText() draws these into the next frame.
     Text arriving or scrolling stamps the activity tick; a change to two
     empty lines is the ticker going quiet, not activity. */
  if ((SDL_strcmp(newTop, gMsgTop) != 0 ||
       SDL_strcmp(newBottom, gMsgBottom) != 0) &&
      (newTop[0] != '\0' || newBottom[0] != '\0')) {
    gMsgActivityTick = SDL_GetTicks();
  }
  SDL_strlcpy(gMsgTop,    newTop,    SDL3_MSG_LEN);
  SDL_strlcpy(gMsgBottom, newBottom, SDL3_MSG_LEN);
}

Uint64 sdl3DrawGetMessageActivityTick(void) {
  return gMsgActivityTick;
}

void sdl3DrawGetCachedMessages(const char **top, const char **bottom) {
  if (top)    *top    = gMsgTop;
  if (bottom) *bottom = gMsgBottom;
}

TTF_Font *sdl3DrawGetMessageFont(void) {
  return gFontMsg;
}

TankLabelCache *sdl3DrawGetTankLabelCache(void) {
  return &gLabelCache;
}

TankLabelCache *sdl3DrawGetPingNameCache(void) {
  return &gPingNameCache;
}

void sdl3DrawKillsDeaths(int x, int y, int kills, int deaths) {
  (void)x; (void)y;
  /* Cache only — sdl3RenderCachedText() draws these into the next frame. */
  gCachedKills  = kills;
  gCachedDeaths = deaths;
}

void sdl3DrawTankLabel(char *str, BYTE playerNum,
                       const TankLabelFacts *facts,
                       BYTE mx, BYTE my, BYTE px, BYTE py) {
  if (!gRenderer) return;

  /* Compute screen position matching sdl3DrawTanks placement.
     In tablet mode, gZoomFactor is temporarily set to the tablet scale
     and the origin is centred on screen rather than at MAIN_OFFSET. */
  int originX, originY;
  if (uiModeIsTablet()) {
    int ww, wh;
    {
      SDL_RendererLogicalPresentation logMode;
      SDL_GetRenderLogicalPresentation(gRenderer, &ww, &wh, &logMode);
      if (ww <= 0 || wh <= 0) {
        SDL_GetCurrentRenderOutputSize(gRenderer, &ww, &wh);
      }
    }
    int gamePixW = MAIN_SCREEN_SIZE_X * TILE_SIZE_X * gZoomFactor;
    int gamePixH = MAIN_SCREEN_SIZE_Y * TILE_SIZE_Y * gZoomFactor;
    originX = (ww - gamePixW) / 2;
    originY = (wh - gamePixH) / 2;
  } else {
    originX = MAIN_OFFSET_X * gZoomFactor;
    originY = MAIN_OFFSET_Y * gZoomFactor;
  }
  int tileW   = TILE_SIZE_X   * gZoomFactor;
  int tileH   = TILE_SIZE_Y   * gZoomFactor;
  /* The sprite's own game pixel, as mapViewDrawTanks draws it. */
  int bbx = (int)mx * TILE_SIZE_X + (int)px;
  int bby = (int)my * TILE_SIZE_Y + (int)py;
  float sx = (float)(originX - tileW + bbx * gZoomFactor - gCurrentEdgeX);
  float sy = (float)(originY - tileH + bby * gZoomFactor - gCurrentEdgeY);

  /* Place label to the right of the tank sprite (matches Win32 behaviour) */
  sx += (float)tileW;

  /* Clip label to game-area left edge */
  if (sx < (float)originX) sx = (float)originX;

  /* The face is already opened at 13 px times the zoom, so the glyphs draw
   * at the size they were rendered. */
  tankLabelDraw(&gLabelCache, gRenderer, gFontMsg, str, playerNum, facts,
                sx, sy, 1.0f);
}

#if defined(WINBOLO_VOICE)
void sdl3DrawStatusSetShowMicIcons(bool on) {
  gShowMicIcons = on;
}

bool sdl3DrawStatusGetShowMicIcons(void) {
  return gShowMicIcons;
}
#endif

void sdl3DrawStatusGetCachedTankStats(BYTE *shells, BYTE *mines, BYTE *armour, BYTE *trees) {
  *shells = gCachedTankShells;
  *mines = gCachedTankMines;
  *armour = gCachedTankArmour;
  *trees = gCachedTankTrees;
}

void sdl3DrawStatusGetCachedBaseStats(BYTE *shells, BYTE *mines, BYTE *armour, bool *hasBase) {
  *shells = gCachedBaseShells;
  *mines = gCachedBaseMines;
  *armour = gCachedBaseArmour;
  *hasBase = gCachedBaseValid;
}

/* -----------------------------------------------------------------
 * Lifecycle / setter API implementations.
 * ----------------------------------------------------------------- */
void sdl3DrawStatusInit(SDL_Renderer *renderer,
                        SDL_Texture *atlas,
                        int sheetScale,
                        int zoomFactor,
                        TTF_Font *fontTiny,
                        TTF_Font *fontMsg,
                        TTF_Font *fontKD,
                        TTF_Font *fallbackFontTiny,
                        TTF_Font *fallbackFontMsg,
                        TTF_Font *fallbackFontKD,
                        SDL_Texture *tankBarsTex,
                        SDL_Texture *baseBarsTex) {
  gRenderer          = renderer;
  gTilesTex          = atlas;
  gSheetScale        = sheetScale;
  gZoomFactor        = zoomFactor;
  gFontTiny          = fontTiny;
  gFontMsg           = fontMsg;
  gFontKD            = fontKD;
  gFallbackFontTiny  = fallbackFontTiny;
  gFallbackFontMsg   = fallbackFontMsg;
  gFallbackFontKD    = fallbackFontKD;
  gTankBarsTex       = tankBarsTex;
  gBaseBarsTex       = baseBarsTex;
}

void sdl3DrawStatusSetZoom(int zoomFactor) {
  gZoomFactor = zoomFactor;
}

void sdl3DrawStatusSetAtlas(SDL_Texture *atlas, int sheetScale) {
  gTilesTex   = atlas;
  gSheetScale = sheetScale;
}

void sdl3DrawStatusSetFonts(TTF_Font *fontTiny, TTF_Font *fontMsg,
                            TTF_Font *fontKD,
                            TTF_Font *fallbackFontTiny,
                            TTF_Font *fallbackFontMsg,
                            TTF_Font *fallbackFontKD) {
  gFontTiny          = fontTiny;
  gFontMsg           = fontMsg;
  gFontKD            = fontKD;
  gFallbackFontTiny  = fallbackFontTiny;
  gFallbackFontMsg   = fallbackFontMsg;
  gFallbackFontKD    = fallbackFontKD;
}

void sdl3DrawStatusSetEdgeOffset(int edgeX, int edgeY) {
  gCurrentEdgeX = edgeX;
  gCurrentEdgeY = edgeY;
}

void sdl3DrawStatusSetPanelOrigins(float tanksX, float tanksY,
                                   float pillsX, float pillsY,
                                   float basesX, float basesY) {
  gStatusTanksOrgX = tanksX;
  gStatusTanksOrgY = tanksY;
  gStatusPillsOrgX = pillsX;
  gStatusPillsOrgY = pillsY;
  gStatusBasesOrgX = basesX;
  gStatusBasesOrgY = basesY;
}

void sdl3DrawStatusShutdown(void) {
  /* Destroy owned (b)-class texture caches */
  tankLabelCacheFlush(&gLabelCache);
  tankLabelCacheFlush(&gPingNameCache);
  newswireLineDrop(&gMsgLineTop);
  newswireLineDrop(&gMsgLineBot);
  newswireLineDrop(&gTouchLineTop);
  newswireLineDrop(&gTouchLineBot);
  if (gTexKills)  { SDL_DestroyTexture(gTexKills);  gTexKills  = NULL; }
  if (gTexDeaths) { SDL_DestroyTexture(gTexDeaths); gTexDeaths = NULL; }
  gTexKillsStr[0]  = '\0';
  gTexDeathsStr[0] = '\0';
  textCacheFlush();

  /* Clear (a)-class handles — caller owns them and may destroy
   * them right after this call; null pointers stop us from
   * dereferencing dangling handles next render. */
  gRenderer          = NULL;
  gTilesTex          = NULL;
  gFontTiny          = NULL;
  gFontMsg           = NULL;
  gFontKD            = NULL;
  gFallbackFontTiny  = NULL;
  gFallbackFontMsg   = NULL;
  gFallbackFontKD    = NULL;
  gTankBarsTex       = NULL;
  gBaseBarsTex       = NULL;
}
