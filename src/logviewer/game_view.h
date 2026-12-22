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
 * Name:          game_view
 * Filename:      game_view.h
 * Purpose:
 *   Standalone-only "trailer" game view for the LogViewer.
 *   Wires the live game's renderers (mapview.c +
 *   sdl3draw_status.c) to the logviewer's replayed state so
 *   recorded WBM logs render pixel-identical to live game
 *   footage.
 *
 *   game_view.c sees the bolo-side type names (screen,
 *   screenTanks, etc. via mapview.h) and so cannot include
 *   logviewer/backend.h. The frame entry point therefore
 *   takes the per-frame screen/tank/bullet/lgm pointers as
 *   void* — draw.c (which sees logviewer types) passes them
 *   through to be cast inside game_view.c. The tank, shell
 *   and builder lists are the game's own types on both
 *   sides; the tile and mine buffers are the viewer's, and
 *   game_view.c reads them only through lv_screenGetPos and
 *   lv_screenIsMine.
 *********************************************************/

#ifndef LV_GAME_VIEW_H
#define LV_GAME_VIEW_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void lv_drawGameViewSetup(int zoomFactor);
void lv_drawGameViewTeardown(void);

/* Returns the active zoom factor (1..4) while game view is up, or 0
 * when game view is inactive. Used by the zoom selector to
 * elide a no-op teardown+setup when the user picks the active zoom. */
int  lv_drawGameViewGetZoom(void);

/* The pixels of the display one pixel of the game's art is drawn on while
 * game view is up (the zoom factor times the whole display density), or 0
 * when game view is inactive. */
int  lv_drawGameViewPixelZoom(void);

/* For a host that draws the view into frames on the recording's own clock
 * (draw.h, lv_drawSetFixedClock): lv_drawGameViewRestartStatic starts the
 * death static over at the clock's time, with no static yet drawn;
 * lv_drawGameViewTickMessages scrolls the newswire on to the clock's time
 * without drawing, for the recording played before the first frame. The
 * newswire's scroll starts at the clock's time in lv_drawGameViewSetup. */
void lv_drawGameViewRestartStatic(void);
/* true: the view is drawn for a host that copies it into pictures of its
 * own (WbvRender): setup draws at the zoom it is given, one pixel a point,
 * and never resizes or fits to the window, and teardown leaves the window
 * as it is. */
void lv_drawGameViewKeepWindow(bool keep);
void lv_drawGameViewTickMessages(void);

/* Render one game-view frame. Called from lv_drawMainScreen when
 * gameView && ownsWindow. The pointers are the same screen* /
 * screenMines* / screenTanks* / screenBullets* / screenLgm* values
 * lv_drawMainScreen already received from lv_screenUpdate's locals. */
void lv_drawGameViewFrame(void *screenView, void *mineView,
                          void *tanks, void *bullets, void *lgms);

/* One map ping on the overview map, drawn by the game's own marker
 * (pingMarkerDraw), so it has the game's icon, colour, flashes, arrival
 * ring and sender's name. It is here because the game's marker is built on
 * the game's types, which draw.c cannot include. (cx, cy) is the middle of
 * the ping's map square on the window and tilePx the side of a square
 * there, both in pixels; ageMs how long ago on the playback clock the ping
 * was sent, which is all the animation is worked out from; name the
 * sender's name and font a TTF_Font to draw it in (NULL: no name). A ping
 * past its time draws nothing. */
void lv_drawOverviewPing(float cx, float cy, float tilePx, unsigned char kind,
                         unsigned char sender, const char *name,
                         unsigned int ageMs, void *font);
/* Free the textures of the names lv_drawOverviewPing made. Before the font
 * they were made from is closed, and before the renderer goes. */
void lv_drawOverviewPingsFlush(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_GAME_VIEW_H */
