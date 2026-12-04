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
 * Name:          lv_mapdraw
 * Filename:      lv_mapdraw.c
 * Purpose:
 *   Draws the viewer's shell, tank and builder lists with the
 *   game's sprite drawers in mapview.c. The viewer's draw.c
 *   cannot include mapview.h, so it reaches the drawers
 *   through this file. Like game_view.c, this translation
 *   unit is on the game's side of the header line: it sees
 *   the game's screen and screenMines through mapview.h and
 *   must not include backend.h or draw.h, which define the
 *   viewer's own under the same names. The lists come
 *   in as void * and are the game's own screenTanks,
 *   screenBullets and screenLgm, which the viewer builds.
 *********************************************************/

#include <SDL3/SDL.h>

#include "../gui/sdl3/mapview.h"
#include "../gui/sdl3/gfx_settings.h"           /* the animation mode */
#include "../gui/tiles.h"  /* TILE_SIZE_X */
#include "util.h"                               /* utilGetDir */
#include "tank_diagonal_snap.h"

#include "lv_mapdraw.h"

/* mapViewDrawTanks and mapViewDrawTankMarkers ask this once a tank, with the
   LvMapDraw as their user pointer; it hands the question on to the viewer's
   own callback in the shape lv_mapdraw.h gives it. */
static bool lvMapDrawTankLook(void *user, BYTE itemNum, MapViewTankLook *out) {
  const LvMapDraw *d = (const LvMapDraw *)user;
  return d->tankLook(d->user, (int)itemNum, &out->tex, &out->src,
                     &out->marker);
}

void lvMapDrawSprites(const LvMapDraw *d, void *tanks, void *bullets,
                      void *lgms, float originX, float originY) {
  MapViewCtx ctx;
  float tile;
  float listX, listY;
  int zf;

  if (d == NULL || d->renderer == NULL) return;

  /* mapViewRenderCentered is the only reader of zoomFactor, and it is not
     called here; it is still given the nearest whole zoom, at least 1. */
  zf = (int)(d->scale + 0.5f);
  if (zf < 1) zf = 1;

  ctx.renderer     = d->renderer;
  ctx.tilesTex     = d->tiles;
  ctx.zoomFactor   = zf;
  ctx.sheetScale   = d->sheetScale;
  ctx.scale        = d->scale;
  ctx.spritesTex   = NULL;
  ctx.sprites      = NULL;
  ctx.precise      = NULL;
  ctx.tankLook     = (d->tankLook != NULL) ? lvMapDrawTankLook : NULL;
  ctx.tankLookUser = (d->tankLook != NULL) ? (void *)d : NULL;

  /* Where square (mx, my) of the lists lands. The drawers place the lists'
     square 0,0 at a base point and a sprite spritePositionOffset() further
     on, which for an entry with no pixel offset is mx * TILE_SIZE_X * scale
     in every animation mode (Classic: (mx * 16 + 0) * scale; Smooth:
     (mx * 256 + 0) / 16 * scale; Match pixelation: the same, already on its
     scale / sheetScale grid).

     The shell, tank and builder drawers take the base point as
     originX - tileW - edgeX: the game's 17 x 17 buffer starts one square up
     and left of its view, less the scroll edge. Passing originX + tileW with
     edgeX 0 puts the base back on originX:
       base = (originX + tileW) - tileW - 0 = originX.
     The tank marker drawer takes the base point itself (baseX), so it gets
     originX as it is.

     tileW = tileH = TILE_SIZE_X * scale, so a square's top-left is at
     originX + mx * 16 * scale, originY + my * 16 * scale, and a tank sprite
     is drawn one square in size. With whole-pixel origins the sum and the
     difference above are exact in float; otherwise they agree to within
     one float rounding step. */
  tile  = (float)TILE_SIZE_X * d->scale;
  listX = originX + tile;
  listY = originY + tile;

  if (bullets != NULL) {
    mapViewDrawShells(&ctx, (screenBullets *)bullets, listX, listY,
                      tile, tile, 0.0f, 0.0f);
  }
  if (tanks != NULL) {
    if (d->simpleTanks) {
      mapViewDrawTankMarkers(&ctx, (screenTanks *)tanks, originX, originY,
                             tile, tile);
    } else {
      mapViewDrawTanks(&ctx, (screenTanks *)tanks, listX, listY,
                       tile, tile, 0.0f, 0.0f);
    }
  }
  if (lgms != NULL) {
    mapViewDrawLGMs(&ctx, (screenLgm *)lgms, listX, listY,
                    tile, tile, 0.0f, 0.0f);
  }
}

/* The same steps as mapViewDrawTanks (and mapViewDrawTankMarkers) take to
   place a tank, on the base point lvMapDrawSprites gives them: originX,
   originY. A change to how those drawers place a tank is a change here
   too. */
void lvMapDrawTankPlace(const LvMapDraw *d, void *tanks, int itemNum,
                        float originX, float originY, float *outX, float *outY) {
  screenTanks *tks = (screenTanks *)tanks;
  int mode = (int)gfxGetAnimSmoothness();
  BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0, playerNum = 0;
  BYTE wx, wy, angle = 0;
  char playerName[256];
  int apx, apy, sqX, sqY;

  screenTanksGetItem(tks, (BYTE)itemNum, &mx, &my, &px, &py, &frame, &playerNum,
                     playerName);
  wx = (BYTE)(px << 4);
  wy = (BYTE)(py << 4);
  screenTanksGetSubPixel(tks, (BYTE)itemNum, &wx, &wy, &angle);

  apx = (int)px;
  apy = (int)py;
  sqX = (int)mx;
  sqY = (int)my;
  /* The triangles of the simplified view are not snapped to the diagonal;
     the sprites in the Classic mode are. */
  if (!d->simpleTanks && mode != GFX_ANIM_SMOOTH &&
      mode != GFX_ANIM_MATCH_PIXELATION) {
    int dx = sqX * 256 + (int)wx;
    int dy = sqY * 256 + (int)wy;
    tankDiagonalSnap(utilGetDir((TURNTYPE)angle), &dx, &dy);
    sqX = 0; apx = dx / 16;
    sqY = 0; apy = dy / 16;
  }
  *outX = originX + spritePositionOffset(mode, d->scale, d->sheetScale,
                                         sqX, apx, (int)wx);
  *outY = originY + spritePositionOffset(mode, d->scale, d->sheetScale,
                                         sqY, apy, (int)wy);
}
