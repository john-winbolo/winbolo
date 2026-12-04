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
*Filename:      sdl3draw_status.h
*Purpose:
*  Status-panel and message/HUD rendering split out of
*  sdl3draw.c so the standalone log viewer can reuse the
*  exact same SDL renderers as the live game (Phase C of
*  plans/ctrailer.md). Linked into both the live game
*  client and LOGVIEWER_IMGUI_SOURCES.
*
*  The module owns its own copies of the renderer / atlas
*  / fonts / zoom state. The live game's sdl3draw.c keeps
*  its own copies for its other uses; updates flow into
*  this module via the Init/Set* setter API below.
*********************************************************/

#ifndef SDL3DRAW_STATUS_H
#define SDL3DRAW_STATUS_H

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "global.h"
#include "alliance_enums.h"
#include "screentank.h"

/* -----------------------------------------------------------------
 * Lifecycle / setter API.
 *
 * Call Init once after sdl3DrawSetup builds renderer/atlas/fonts/
 * bar textures.  Push subsequent state changes via the Set* calls
 * (zoom mutations, font reloads, atlas reloads, per-frame edge
 * offsets).  Call Shutdown from sdl3DrawCleanup to destroy this
 * module's owned texture caches and clear all handles.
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
                        SDL_Texture *baseBarsTex);

void sdl3DrawStatusSetZoom(int zoomFactor);

void sdl3DrawStatusSetAtlas(SDL_Texture *atlas, int sheetScale);

void sdl3DrawStatusSetFonts(TTF_Font *fontTiny, TTF_Font *fontMsg,
                            TTF_Font *fontKD,
                            TTF_Font *fallbackFontTiny,
                            TTF_Font *fallbackFontMsg,
                            TTF_Font *fallbackFontKD);

void sdl3DrawStatusSetEdgeOffset(int edgeX, int edgeY);

void sdl3DrawStatusSetPanelOrigins(float tanksX, float tanksY,
                                   float pillsX, float pillsY,
                                   float basesX, float basesY);

void sdl3DrawStatusShutdown(void);

void sdl3DrawStatusGetCachedTankStats(BYTE *shells, BYTE *mines,
                                      BYTE *armour, BYTE *trees);
void sdl3DrawStatusGetCachedBaseStats(BYTE *shells, BYTE *mines,
                                      BYTE *armour, bool *hasBase);

/* -----------------------------------------------------------------
 * Moved status / message / HUD renderers (bodies unchanged).
 * Signatures match sdl3draw.h prior to Phase C; sdl3draw.h now
 * includes this header so existing callers compile unchanged.
 * ----------------------------------------------------------------- */
void sdl3DrawSetBasesStatusClear(void);
void sdl3DrawStatusBase(BYTE baseNum, baseAlliance ba, bool labels);
void sdl3DrawCopyBasesStatus(int x, int y);

void sdl3DrawSetPillsStatusClear(void);
void sdl3DrawStatusPillbox(BYTE pillNum, pillAlliance pa, bool labels);
void sdl3DrawCopyPillsStatus(int x, int y);

/* Where slot n (1..16) sits inside a status panel, in panel pixels at zoom 1.
 * All three panels share the grid, so type (0 base, 1 pill, 2 tank) does not
 * change the answer. Public so the log viewer's HUD panel, which draws the
 * same grids through ImGui, puts its icons where these renderers do. */
void sdl3StatusItemPos(int n, int type, int *outX, int *outY);

void sdl3DrawSetTanksStatusClear(void);
void sdl3DrawStatusTank(BYTE tankNum, tankAlliance ta);
void sdl3DrawCopyTanksStatus(int x, int y);

/* The four amounts and the four caps they are drawn against; a bar fills
   at its cap. The caller supplies both because this file has no sim. */
void sdl3DrawStatusTankBars(int x, int y,
                            BYTE shells, BYTE mines, BYTE armour, BYTE trees,
                            BYTE fullShells, BYTE fullMines,
                            BYTE fullArmour, BYTE fullTrees);
void sdl3DrawCopyTankStatusBars(int x, int y);

/* The three amounts and the three caps they are drawn against; a bar fills
   at its cap. The caller supplies both because this file has no sim. */
void sdl3DrawStatusBaseBars(int x, int y,
                            BYTE shells, BYTE mines, BYTE armour,
                            BYTE fullShells, BYTE fullMines, BYTE fullArmour,
                            bool redraw);
void sdl3DrawCopyBasesStatusBars(int x, int y);

/* Render-thread-only rebuilds of the resource-bar textures from the cached
 * values set by sdl3DrawStatus{Tank,Base}Bars. Called each frame from
 * sdl3RenderStatusPanels so the sim-tick thread never touches the GPU. */
void sdl3RenderTankBarsTex(void);
void sdl3RenderBaseBarsTex(void);

/* TRUE if the caller is on the thread that created the renderer. All GPU
 * work must run there; drawing helpers assert on it. */
bool sdl3DrawOnRenderThread(void);

void sdl3DrawResetCachedText(void);
void sdl3DrawMessages(int x, int y, char *top, char *bottom);
void sdl3DrawGetCachedMessages(const char **top, const char **bottom);
/* The newswire's TTF face (13 px times the main window's zoom), NULL until
   the fonts are loaded. Fonts are renderer-independent, so the overview
   hosts hand it to their own tank-label caches (tank_label.h), which build
   textures from it on whichever renderer hosts them — the classic pass's
   cache is the main window's and cannot be shared. The pointer changes
   when a zoom change reopens the fonts; the label caches treat that as a
   flush. */
TTF_Font *sdl3DrawGetMessageFont(void);
/* The classic view's tank-label cache, for the shared overlay pass. */
struct TankLabelCache *sdl3DrawGetTankLabelCache(void);
/* The classic view's cache for the names under smart-ping markers. A second
   cache rather than the one above because both are keyed on the player slot
   and the two hold different text for it — see the note by the definition. */
struct TankLabelCache *sdl3DrawGetPingNameCache(void);
/* When the newswire text last changed (SDL_GetTicks ms), 0 for never since
   the last reset. The full screen map uses it to slide its newswire strip
   on and off; the classic frame ignores it. */
Uint64 sdl3DrawGetMessageActivityTick(void);
/* The touch layout's newswire: the two cached lines on a black backing
   strip, at rest with its top at y across width w, moved down by slide (0 up,
   1 gone) towards edge, the line it slides off by, and clipped there. The
   lines are drawn as the classic newswire draws its own, in the fixed-width
   font given and showing the rightmost characters that fit, so the scroll
   moves at one speed and the two lines stay in step. frame, when above zero,
   is the height of a bar drawn along the strip's top, the backing and the
   lines starting under it. Nothing is drawn while both lines are blank. */
void sdl3DrawNewswireStrip(TTF_Font *font, float x, float y, float w,
                           float edge, float slide, Uint8 textAlpha,
                           Uint8 backAlpha, float frame);
void sdl3DrawKillsDeaths(int x, int y, int kills, int deaths);
/* The texture for text in font and colour on the main window's renderer,
   from a small cache this module keeps, rendered only the first time it is
   asked for; *outW and *outH get its size in pixels. The cache owns the
   texture: use it this frame and do not destroy it. NULL, with a size of 0,
   for no font, no renderer, empty text or a failed render. */
SDL_Texture *sdl3DrawStatusTextTexture(TTF_Font *font, const char *text,
                                       SDL_Color fg, int *outW, int *outH);
/* Draws text with its top-left at (x, y) on the current render target, at
   the size the face renders it, through the cache above. */
void sdl3DrawStatusRenderText(TTF_Font *font, const char *text, SDL_Color fg,
                              float x, float y);
/* One tank label in the classic view's place for a tank at buffer square
   (mx, my) and pixel (px, py), through the classic view's label cache. The
   caller says what is known about the player in facts (tank_label.h): the
   Log Viewer's game view, its only caller, fills them from the recording. */
struct TankLabelFacts;
void sdl3DrawTankLabel(char *str, BYTE playerNum,
                       const struct TankLabelFacts *facts,
                       BYTE mx, BYTE my, BYTE px, BYTE py);

#if defined(WINBOLO_VOICE)
/* Whether the game's tank labels draw a microphone icon beside the label
 * of a player whose voice is being heard. Owned here, by the module
 * that reads it, the way the voice module owns the other voice
 * settings; winbolo.c wraps it for the settings dialog and prefs. */
void sdl3DrawStatusSetShowMicIcons(bool on);
bool sdl3DrawStatusGetShowMicIcons(void);
#endif

/* Lifted from static — flushes the message-line + kills/deaths text
 * caches into the current render target. */
void sdl3RenderCachedText(void);

/* The cached kills and deaths numbers alone, each with its top left at the
 * given point of the current render target. */
void sdl3DrawKillsDeathsAt(float killsX, float killsY,
                           float deathsX, float deathsY);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SDL3DRAW_STATUS_H */
