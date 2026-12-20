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
 * Name:          sprite_positions.c
 * Purpose:
 *   Definitions for mapViewPosX/Y and mapViewInit(), and
 *   the sprite placement arithmetic mapview.c's drawers
 *   call. Split out of mapview.c so modules that only need
 *   the tile-number-to-atlas lookup (e.g. the log viewer)
 *   can link this small file alone, without dragging in
 *   mapview's draw helpers and their bolo screen.c
 *   dependencies. Nothing here touches SDL: the placement
 *   functions are plain arithmetic over their arguments,
 *   which is what lets the unit tests link this file.
 *********************************************************/

#include "sprite_positions.h"
#include "../tiles.h"
#include "global.h"   /* SWAMP, FOREST, GRASS, RUBBLE, CRATER, HALFBUILDING */
#include "tilenum.h"
#include "gfx_settings.h"   /* the GfxAnimSmoothness values `mode` carries */

#include <math.h>
#include <string.h>

/* Tile-number -> atlas-coordinate lookup tables */
int mapViewPosX[256];
int mapViewPosY[256];

/*********************************************************
 * mapViewInit — populate lookup tables. Always stores base
 * atlas coords (scale 1); callers multiply by their atlas
 * sheet scale at blit time.
 *********************************************************/
void mapViewInit(void) {
  memset(mapViewPosX, 0, sizeof(mapViewPosX));
  memset(mapViewPosY, 0, sizeof(mapViewPosY));

  mapViewPosX[DEEP_SEA_SOLID] = DEEP_SEA_SOLID_X;
  mapViewPosY[DEEP_SEA_SOLID] = DEEP_SEA_SOLID_Y;
  mapViewPosX[DEEP_SEA_CORN1] = DEEP_SEA_CORN1_X;
  mapViewPosY[DEEP_SEA_CORN1] = DEEP_SEA_CORN1_Y;
  mapViewPosX[DEEP_SEA_CORN2] = DEEP_SEA_CORN2_X;
  mapViewPosY[DEEP_SEA_CORN2] = DEEP_SEA_CORN2_Y;
  mapViewPosX[DEEP_SEA_CORN3] = DEEP_SEA_CORN3_X;
  mapViewPosY[DEEP_SEA_CORN3] = DEEP_SEA_CORN3_Y;
  mapViewPosX[DEEP_SEA_CORN4] = DEEP_SEA_CORN4_X;
  mapViewPosY[DEEP_SEA_CORN4] = DEEP_SEA_CORN4_Y;
  mapViewPosX[DEEP_SEA_SIDE1] = DEEP_SEA_SIDE1_X;
  mapViewPosY[DEEP_SEA_SIDE1] = DEEP_SEA_SIDE1_Y;
  mapViewPosX[DEEP_SEA_SIDE2] = DEEP_SEA_SIDE2_X;
  mapViewPosY[DEEP_SEA_SIDE2] = DEEP_SEA_SIDE2_Y;
  mapViewPosX[DEEP_SEA_SIDE3] = DEEP_SEA_SIDE3_X;
  mapViewPosY[DEEP_SEA_SIDE3] = DEEP_SEA_SIDE3_Y;
  mapViewPosX[DEEP_SEA_SIDE4] = DEEP_SEA_SIDE4_X;
  mapViewPosY[DEEP_SEA_SIDE4] = DEEP_SEA_SIDE4_Y;

  mapViewPosX[BUILD_SINGLE] = BUILD_SINGLE_X;
  mapViewPosY[BUILD_SINGLE] = BUILD_SINGLE_Y;
  mapViewPosX[BUILD_SOLID] = BUILD_SOLID_X;
  mapViewPosY[BUILD_SOLID] = BUILD_SOLID_Y;
  mapViewPosX[BUILD_CORNER1] = BUILD_CORNER1_X;
  mapViewPosY[BUILD_CORNER1] = BUILD_CORNER1_Y;
  mapViewPosX[BUILD_CORNER2] = BUILD_CORNER2_X;
  mapViewPosY[BUILD_CORNER2] = BUILD_CORNER2_Y;
  mapViewPosX[BUILD_CORNER3] = BUILD_CORNER3_X;
  mapViewPosY[BUILD_CORNER3] = BUILD_CORNER3_Y;
  mapViewPosX[BUILD_CORNER4] = BUILD_CORNER4_X;
  mapViewPosY[BUILD_CORNER4] = BUILD_CORNER4_Y;
  mapViewPosX[BUILD_L1] = BUILD_L1_X;
  mapViewPosY[BUILD_L1] = BUILD_L1_Y;
  mapViewPosX[BUILD_L2] = BUILD_L2_X;
  mapViewPosY[BUILD_L2] = BUILD_L2_Y;
  mapViewPosX[BUILD_L3] = BUILD_L3_X;
  mapViewPosY[BUILD_L3] = BUILD_L3_Y;
  mapViewPosX[BUILD_L4] = BUILD_L4_X;
  mapViewPosY[BUILD_L4] = BUILD_L4_Y;
  mapViewPosX[BUILD_T1] = BUILD_T1_X;
  mapViewPosY[BUILD_T1] = BUILD_T1_Y;
  mapViewPosX[BUILD_T2] = BUILD_T2_X;
  mapViewPosY[BUILD_T2] = BUILD_T2_Y;
  mapViewPosX[BUILD_T3] = BUILD_T3_X;
  mapViewPosY[BUILD_T3] = BUILD_T3_Y;
  mapViewPosX[BUILD_T4] = BUILD_T4_X;
  mapViewPosY[BUILD_T4] = BUILD_T4_Y;
  mapViewPosX[BUILD_HORZ] = BUILD_HORZ_X;
  mapViewPosY[BUILD_HORZ] = BUILD_HORZ_Y;
  mapViewPosX[BUILD_VERT] = BUILD_VERT_X;
  mapViewPosY[BUILD_VERT] = BUILD_VERT_Y;
  mapViewPosX[BUILD_VERTEND1] = BUILD_VERTEND1_X;
  mapViewPosY[BUILD_VERTEND1] = BUILD_VERTEND1_Y;
  mapViewPosX[BUILD_VERTEND2] = BUILD_VERTEND2_X;
  mapViewPosY[BUILD_VERTEND2] = BUILD_VERTEND2_Y;
  mapViewPosX[BUILD_HORZEND1] = BUILD_HORZEND1_X;
  mapViewPosY[BUILD_HORZEND1] = BUILD_HORZEND1_Y;
  mapViewPosX[BUILD_HORZEND2] = BUILD_HORZEND2_X;
  mapViewPosY[BUILD_HORZEND2] = BUILD_HORZEND2_Y;
  mapViewPosX[BUILD_CROSS] = BUILD_CROSS_X;
  mapViewPosY[BUILD_CROSS] = BUILD_CROSS_Y;
  mapViewPosX[BUILD_SIDE1] = BUILD_SIDE1_X;
  mapViewPosY[BUILD_SIDE1] = BUILD_SIDE1_Y;
  mapViewPosX[BUILD_SIDE2] = BUILD_SIDE2_X;
  mapViewPosY[BUILD_SIDE2] = BUILD_SIDE2_Y;
  mapViewPosX[BUILD_SIDE3] = BUILD_SIDE3_X;
  mapViewPosY[BUILD_SIDE3] = BUILD_SIDE3_Y;
  mapViewPosX[BUILD_SIDE4] = BUILD_SIDE4_X;
  mapViewPosY[BUILD_SIDE4] = BUILD_SIDE4_Y;
  mapViewPosX[BUILD_SIDECORN1] = BUILD_SIDECORN1_X;
  mapViewPosY[BUILD_SIDECORN1] = BUILD_SIDECORN1_Y;
  mapViewPosX[BUILD_SIDECORN2] = BUILD_SIDECORN2_X;
  mapViewPosY[BUILD_SIDECORN2] = BUILD_SIDECORN2_Y;
  mapViewPosX[BUILD_SIDECORN3] = BUILD_SIDECORN3_X;
  mapViewPosY[BUILD_SIDECORN3] = BUILD_SIDECORN3_Y;
  mapViewPosX[BUILD_SIDECORN4] = BUILD_SIDECORN4_X;
  mapViewPosY[BUILD_SIDECORN4] = BUILD_SIDECORN4_Y;
  mapViewPosX[BUILD_SIDECORN5] = BUILD_SIDECORN5_X;
  mapViewPosY[BUILD_SIDECORN5] = BUILD_SIDECORN5_Y;
  mapViewPosX[BUILD_SIDECORN6] = BUILD_SIDECORN6_X;
  mapViewPosY[BUILD_SIDECORN6] = BUILD_SIDECORN6_Y;
  mapViewPosX[BUILD_SIDECORN7] = BUILD_SIDECORN7_X;
  mapViewPosY[BUILD_SIDECORN7] = BUILD_SIDECORN7_Y;
  mapViewPosX[BUILD_SIDECORN8] = BUILD_SIDECORN8_X;
  mapViewPosY[BUILD_SIDECORN8] = BUILD_SIDECORN8_Y;
  mapViewPosX[BUILD_SIDECORN9] = BUILD_SIDECORN9_X;
  mapViewPosY[BUILD_SIDECORN9] = BUILD_SIDECORN9_Y;
  mapViewPosX[BUILD_SIDECORN10] = BUILD_SIDECORN10_X;
  mapViewPosY[BUILD_SIDECORN10] = BUILD_SIDECORN10_Y;
  mapViewPosX[BUILD_SIDECORN11] = BUILD_SIDECORN11_X;
  mapViewPosY[BUILD_SIDECORN11] = BUILD_SIDECORN11_Y;
  mapViewPosX[BUILD_SIDECORN12] = BUILD_SIDECORN12_X;
  mapViewPosY[BUILD_SIDECORN12] = BUILD_SIDECORN12_Y;
  mapViewPosX[BUILD_SIDECORN13] = BUILD_SIDECORN13_X;
  mapViewPosY[BUILD_SIDECORN13] = BUILD_SIDECORN13_Y;
  mapViewPosX[BUILD_SIDECORN14] = BUILD_SIDECORN14_X;
  mapViewPosY[BUILD_SIDECORN14] = BUILD_SIDECORN14_Y;
  mapViewPosX[BUILD_SIDECORN15] = BUILD_SIDECORN15_X;
  mapViewPosY[BUILD_SIDECORN15] = BUILD_SIDECORN15_Y;
  mapViewPosX[BUILD_SIDECORN16] = BUILD_SIDECORN16_X;
  mapViewPosY[BUILD_SIDECORN16] = BUILD_SIDECORN16_Y;
  mapViewPosX[BUILD_TWIST1] = BUILD_TWIST1_X;
  mapViewPosY[BUILD_TWIST1] = BUILD_TWIST1_Y;
  mapViewPosX[BUILD_TWIST2] = BUILD_TWIST2_X;
  mapViewPosY[BUILD_TWIST2] = BUILD_TWIST2_Y;
  mapViewPosX[BUILD_MOST1] = BUILD_MOST1_X;
  mapViewPosY[BUILD_MOST1] = BUILD_MOST1_Y;
  mapViewPosX[BUILD_MOST2] = BUILD_MOST2_X;
  mapViewPosY[BUILD_MOST2] = BUILD_MOST2_Y;
  mapViewPosX[BUILD_MOST3] = BUILD_MOST3_X;
  mapViewPosY[BUILD_MOST3] = BUILD_MOST3_Y;
  mapViewPosX[BUILD_MOST4] = BUILD_MOST4_X;
  mapViewPosY[BUILD_MOST4] = BUILD_MOST4_Y;

  mapViewPosX[RIVER_END1] = RIVER_END1_X;
  mapViewPosY[RIVER_END1] = RIVER_END1_Y;
  mapViewPosX[RIVER_END2] = RIVER_END2_X;
  mapViewPosY[RIVER_END2] = RIVER_END2_Y;
  mapViewPosX[RIVER_END3] = RIVER_END3_X;
  mapViewPosY[RIVER_END3] = RIVER_END3_Y;
  mapViewPosX[RIVER_END4] = RIVER_END4_X;
  mapViewPosY[RIVER_END4] = RIVER_END4_Y;
  mapViewPosX[RIVER_SOLID] = RIVER_SOLID_X;
  mapViewPosY[RIVER_SOLID] = RIVER_SOLID_Y;
  mapViewPosX[RIVER_SURROUND] = RIVER_SURROUND_X;
  mapViewPosY[RIVER_SURROUND] = RIVER_SURROUND_Y;
  mapViewPosX[RIVER_SIDE1] = RIVER_SIDE1_X;
  mapViewPosY[RIVER_SIDE1] = RIVER_SIDE1_Y;
  mapViewPosX[RIVER_SIDE2] = RIVER_SIDE2_X;
  mapViewPosY[RIVER_SIDE2] = RIVER_SIDE2_Y;
  mapViewPosX[RIVER_ONESIDE1] = RIVER_ONESIDE1_X;
  mapViewPosY[RIVER_ONESIDE1] = RIVER_ONESIDE1_Y;
  mapViewPosX[RIVER_ONESIDE2] = RIVER_ONESIDE2_X;
  mapViewPosY[RIVER_ONESIDE2] = RIVER_ONESIDE2_Y;
  mapViewPosX[RIVER_ONESIDE3] = RIVER_ONESIDE3_X;
  mapViewPosY[RIVER_ONESIDE3] = RIVER_ONESIDE3_Y;
  mapViewPosX[RIVER_ONESIDE4] = RIVER_ONESIDE4_X;
  mapViewPosY[RIVER_ONESIDE4] = RIVER_ONESIDE4_Y;
  mapViewPosX[RIVER_CORN1] = RIVER_CORN1_X;
  mapViewPosY[RIVER_CORN1] = RIVER_CORN1_Y;
  mapViewPosX[RIVER_CORN2] = RIVER_CORN2_X;
  mapViewPosY[RIVER_CORN2] = RIVER_CORN2_Y;
  mapViewPosX[RIVER_CORN3] = RIVER_CORN3_X;
  mapViewPosY[RIVER_CORN3] = RIVER_CORN3_Y;
  mapViewPosX[RIVER_CORN4] = RIVER_CORN4_X;
  mapViewPosY[RIVER_CORN4] = RIVER_CORN4_Y;

  mapViewPosX[SWAMP] = SWAMP_X;
  mapViewPosY[SWAMP] = SWAMP_Y;

  mapViewPosX[ROAD_CORNER1] = ROAD_CORNER1_X;
  mapViewPosY[ROAD_CORNER1] = ROAD_CORNER1_Y;
  mapViewPosX[ROAD_CORNER2] = ROAD_CORNER2_X;
  mapViewPosY[ROAD_CORNER2] = ROAD_CORNER2_Y;
  mapViewPosX[ROAD_CORNER3] = ROAD_CORNER3_X;
  mapViewPosY[ROAD_CORNER3] = ROAD_CORNER3_Y;
  mapViewPosX[ROAD_CORNER4] = ROAD_CORNER4_X;
  mapViewPosY[ROAD_CORNER4] = ROAD_CORNER4_Y;
  mapViewPosX[ROAD_CORNER5] = ROAD_CORNER5_X;
  mapViewPosY[ROAD_CORNER5] = ROAD_CORNER5_Y;
  mapViewPosX[ROAD_CORNER6] = ROAD_CORNER6_X;
  mapViewPosY[ROAD_CORNER6] = ROAD_CORNER6_Y;
  mapViewPosX[ROAD_CORNER7] = ROAD_CORNER7_X;
  mapViewPosY[ROAD_CORNER7] = ROAD_CORNER7_Y;
  mapViewPosX[ROAD_CORNER8] = ROAD_CORNER8_X;
  mapViewPosY[ROAD_CORNER8] = ROAD_CORNER8_Y;
  mapViewPosX[ROAD_SIDE1] = ROAD_SIDE1_X;
  mapViewPosY[ROAD_SIDE1] = ROAD_SIDE1_Y;
  mapViewPosX[ROAD_SIDE2] = ROAD_SIDE2_X;
  mapViewPosY[ROAD_SIDE2] = ROAD_SIDE2_Y;
  mapViewPosX[ROAD_SIDE3] = ROAD_SIDE3_X;
  mapViewPosY[ROAD_SIDE3] = ROAD_SIDE3_Y;
  mapViewPosX[ROAD_SIDE4] = ROAD_SIDE4_X;
  mapViewPosY[ROAD_SIDE4] = ROAD_SIDE4_Y;
  mapViewPosX[ROAD_SOLID] = ROAD_SOLID_X;
  mapViewPosY[ROAD_SOLID] = ROAD_SOLID_Y;
  mapViewPosX[ROAD_CROSS] = ROAD_CROSS_X;
  mapViewPosY[ROAD_CROSS] = ROAD_CROSS_Y;
  mapViewPosX[ROAD_T1] = ROAD_T1_X;
  mapViewPosY[ROAD_T1] = ROAD_T1_Y;
  mapViewPosX[ROAD_T2] = ROAD_T2_X;
  mapViewPosY[ROAD_T2] = ROAD_T2_Y;
  mapViewPosX[ROAD_T3] = ROAD_T3_X;
  mapViewPosY[ROAD_T3] = ROAD_T3_Y;
  mapViewPosX[ROAD_T4] = ROAD_T4_X;
  mapViewPosY[ROAD_T4] = ROAD_T4_Y;
  mapViewPosX[ROAD_HORZ] = ROAD_HORZ_X;
  mapViewPosY[ROAD_HORZ] = ROAD_HORZ_Y;
  mapViewPosX[ROAD_VERT] = ROAD_VERT_X;
  mapViewPosY[ROAD_VERT] = ROAD_VERT_Y;
  mapViewPosX[ROAD_WATER1] = ROAD_WATER1_X;
  mapViewPosY[ROAD_WATER1] = ROAD_WATER1_Y;
  mapViewPosX[ROAD_WATER2] = ROAD_WATER2_X;
  mapViewPosY[ROAD_WATER2] = ROAD_WATER2_Y;
  mapViewPosX[ROAD_WATER3] = ROAD_WATER3_X;
  mapViewPosY[ROAD_WATER3] = ROAD_WATER3_Y;
  mapViewPosX[ROAD_WATER4] = ROAD_WATER4_X;
  mapViewPosY[ROAD_WATER4] = ROAD_WATER4_Y;
  mapViewPosX[ROAD_WATER5] = ROAD_WATER5_X;
  mapViewPosY[ROAD_WATER5] = ROAD_WATER5_Y;
  mapViewPosX[ROAD_WATER6] = ROAD_WATER6_X;
  mapViewPosY[ROAD_WATER6] = ROAD_WATER6_Y;
  mapViewPosX[ROAD_WATER7] = ROAD_WATER7_X;
  mapViewPosY[ROAD_WATER7] = ROAD_WATER7_Y;
  mapViewPosX[ROAD_WATER8] = ROAD_WATER8_X;
  mapViewPosY[ROAD_WATER8] = ROAD_WATER8_Y;
  mapViewPosX[ROAD_WATER9] = ROAD_WATER9_X;
  mapViewPosY[ROAD_WATER9] = ROAD_WATER9_Y;
  mapViewPosX[ROAD_WATER10] = ROAD_WATER10_X;
  mapViewPosY[ROAD_WATER10] = ROAD_WATER10_Y;
  mapViewPosX[ROAD_WATER11] = ROAD_WATER11_X;
  mapViewPosY[ROAD_WATER11] = ROAD_WATER11_Y;

  mapViewPosX[PILL_EVIL_15] = PILL_EVIL15_X;
  mapViewPosY[PILL_EVIL_15] = PILL_EVIL15_Y;
  mapViewPosX[PILL_EVIL_14] = PILL_EVIL14_X;
  mapViewPosY[PILL_EVIL_14] = PILL_EVIL14_Y;
  mapViewPosX[PILL_EVIL_13] = PILL_EVIL13_X;
  mapViewPosY[PILL_EVIL_13] = PILL_EVIL13_Y;
  mapViewPosX[PILL_EVIL_12] = PILL_EVIL12_X;
  mapViewPosY[PILL_EVIL_12] = PILL_EVIL12_Y;
  mapViewPosX[PILL_EVIL_11] = PILL_EVIL11_X;
  mapViewPosY[PILL_EVIL_11] = PILL_EVIL11_Y;
  mapViewPosX[PILL_EVIL_10] = PILL_EVIL10_X;
  mapViewPosY[PILL_EVIL_10] = PILL_EVIL10_Y;
  mapViewPosX[PILL_EVIL_9] = PILL_EVIL9_X;
  mapViewPosY[PILL_EVIL_9] = PILL_EVIL9_Y;
  mapViewPosX[PILL_EVIL_8] = PILL_EVIL8_X;
  mapViewPosY[PILL_EVIL_8] = PILL_EVIL8_Y;
  mapViewPosX[PILL_EVIL_7] = PILL_EVIL7_X;
  mapViewPosY[PILL_EVIL_7] = PILL_EVIL7_Y;
  mapViewPosX[PILL_EVIL_6] = PILL_EVIL6_X;
  mapViewPosY[PILL_EVIL_6] = PILL_EVIL6_Y;
  mapViewPosX[PILL_EVIL_5] = PILL_EVIL5_X;
  mapViewPosY[PILL_EVIL_5] = PILL_EVIL5_Y;
  mapViewPosX[PILL_EVIL_4] = PILL_EVIL4_X;
  mapViewPosY[PILL_EVIL_4] = PILL_EVIL4_Y;
  mapViewPosX[PILL_EVIL_3] = PILL_EVIL3_X;
  mapViewPosY[PILL_EVIL_3] = PILL_EVIL3_Y;
  mapViewPosX[PILL_EVIL_2] = PILL_EVIL2_X;
  mapViewPosY[PILL_EVIL_2] = PILL_EVIL2_Y;
  mapViewPosX[PILL_EVIL_1] = PILL_EVIL1_X;
  mapViewPosY[PILL_EVIL_1] = PILL_EVIL1_Y;
  mapViewPosX[PILL_EVIL_0] = PILL_EVIL0_X;
  mapViewPosY[PILL_EVIL_0] = PILL_EVIL0_Y;

  mapViewPosX[PILL_GOOD_15] = PILL_GOOD15_X;
  mapViewPosY[PILL_GOOD_15] = PILL_GOOD15_Y;
  mapViewPosX[PILL_GOOD_14] = PILL_GOOD14_X;
  mapViewPosY[PILL_GOOD_14] = PILL_GOOD14_Y;
  mapViewPosX[PILL_GOOD_13] = PILL_GOOD13_X;
  mapViewPosY[PILL_GOOD_13] = PILL_GOOD13_Y;
  mapViewPosX[PILL_GOOD_12] = PILL_GOOD12_X;
  mapViewPosY[PILL_GOOD_12] = PILL_GOOD12_Y;
  mapViewPosX[PILL_GOOD_11] = PILL_GOOD11_X;
  mapViewPosY[PILL_GOOD_11] = PILL_GOOD11_Y;
  mapViewPosX[PILL_GOOD_10] = PILL_GOOD10_X;
  mapViewPosY[PILL_GOOD_10] = PILL_GOOD10_Y;
  mapViewPosX[PILL_GOOD_9] = PILL_GOOD9_X;
  mapViewPosY[PILL_GOOD_9] = PILL_GOOD9_Y;
  mapViewPosX[PILL_GOOD_8] = PILL_GOOD8_X;
  mapViewPosY[PILL_GOOD_8] = PILL_GOOD8_Y;
  mapViewPosX[PILL_GOOD_7] = PILL_GOOD7_X;
  mapViewPosY[PILL_GOOD_7] = PILL_GOOD7_Y;
  mapViewPosX[PILL_GOOD_6] = PILL_GOOD6_X;
  mapViewPosY[PILL_GOOD_6] = PILL_GOOD6_Y;
  mapViewPosX[PILL_GOOD_5] = PILL_GOOD5_X;
  mapViewPosY[PILL_GOOD_5] = PILL_GOOD5_Y;
  mapViewPosX[PILL_GOOD_4] = PILL_GOOD4_X;
  mapViewPosY[PILL_GOOD_4] = PILL_GOOD4_Y;
  mapViewPosX[PILL_GOOD_3] = PILL_GOOD3_X;
  mapViewPosY[PILL_GOOD_3] = PILL_GOOD3_Y;
  mapViewPosX[PILL_GOOD_2] = PILL_GOOD2_X;
  mapViewPosY[PILL_GOOD_2] = PILL_GOOD2_Y;
  mapViewPosX[PILL_GOOD_1] = PILL_GOOD1_X;
  mapViewPosY[PILL_GOOD_1] = PILL_GOOD1_Y;
  mapViewPosX[PILL_GOOD_0] = PILL_GOOD0_X;
  mapViewPosY[PILL_GOOD_0] = PILL_GOOD0_Y;

  mapViewPosX[BASE_GOOD] = BASE_GOOD_X;
  mapViewPosY[BASE_GOOD] = BASE_GOOD_Y;
  mapViewPosX[BASE_NEUTRAL] = BASE_NEUTRAL_X;
  mapViewPosY[BASE_NEUTRAL] = BASE_NEUTRAL_Y;
  mapViewPosX[BASE_EVIL] = BASE_EVIL_X;
  mapViewPosY[BASE_EVIL] = BASE_EVIL_Y;

  mapViewPosX[FOREST] = FOREST_X;
  mapViewPosY[FOREST] = FOREST_Y;
  mapViewPosX[FOREST_SINGLE] = FOREST_SINGLE_X;
  mapViewPosY[FOREST_SINGLE] = FOREST_SINGLE_Y;
  mapViewPosX[FOREST_BR] = FOREST_BR_X;
  mapViewPosY[FOREST_BR] = FOREST_BR_Y;
  mapViewPosX[FOREST_BL] = FOREST_BL_X;
  mapViewPosY[FOREST_BL] = FOREST_BL_Y;
  mapViewPosX[FOREST_AR] = FOREST_AR_X;
  mapViewPosY[FOREST_AR] = FOREST_AR_Y;
  mapViewPosX[FOREST_AL] = FOREST_AL_X;
  mapViewPosY[FOREST_AL] = FOREST_AL_Y;
  mapViewPosX[FOREST_ABOVE] = FOREST_ABOVE_X;
  mapViewPosY[FOREST_ABOVE] = FOREST_ABOVE_Y;
  mapViewPosX[FOREST_BELOW] = FOREST_BELOW_X;
  mapViewPosY[FOREST_BELOW] = FOREST_BELOW_Y;
  mapViewPosX[FOREST_LEFT] = FOREST_LEFT_X;
  mapViewPosY[FOREST_LEFT] = FOREST_LEFT_Y;
  mapViewPosX[FOREST_RIGHT] = FOREST_RIGHT_X;
  mapViewPosY[FOREST_RIGHT] = FOREST_RIGHT_Y;

  mapViewPosX[CRATER] = CRATER_X;
  mapViewPosY[CRATER] = CRATER_Y;
  mapViewPosX[CRATER_SINGLE] = CRATER_SINGLE_X;
  mapViewPosY[CRATER_SINGLE] = CRATER_SINGLE_Y;
  mapViewPosX[CRATER_BR] = CRATER_BR_X;
  mapViewPosY[CRATER_BR] = CRATER_BR_Y;
  mapViewPosX[CRATER_BL] = CRATER_BL_X;
  mapViewPosY[CRATER_BL] = CRATER_BL_Y;
  mapViewPosX[CRATER_AR] = CRATER_AR_X;
  mapViewPosY[CRATER_AR] = CRATER_AR_Y;
  mapViewPosX[CRATER_AL] = CRATER_AL_X;
  mapViewPosY[CRATER_AL] = CRATER_AL_Y;
  mapViewPosX[CRATER_ABOVE] = CRATER_ABOVE_X;
  mapViewPosY[CRATER_ABOVE] = CRATER_ABOVE_Y;
  mapViewPosX[CRATER_BELOW] = CRATER_BELOW_X;
  mapViewPosY[CRATER_BELOW] = CRATER_BELOW_Y;
  mapViewPosX[CRATER_LEFT] = CRATER_LEFT_X;
  mapViewPosY[CRATER_LEFT] = CRATER_LEFT_Y;
  mapViewPosX[CRATER_RIGHT] = CRATER_RIGHT_X;
  mapViewPosY[CRATER_RIGHT] = CRATER_RIGHT_Y;
  mapViewPosX[CRATER_HORZ] = CRATER_HORZ_X;
  mapViewPosY[CRATER_HORZ] = CRATER_HORZ_Y;
  mapViewPosX[CRATER_VERT] = CRATER_VERT_X;
  mapViewPosY[CRATER_VERT] = CRATER_VERT_Y;
  mapViewPosX[CRATER_EDGE_ABOVE] = CRATER_EDGE_ABOVE_X;
  mapViewPosY[CRATER_EDGE_ABOVE] = CRATER_EDGE_ABOVE_Y;
  mapViewPosX[CRATER_EDGE_BELOW] = CRATER_EDGE_BELOW_X;
  mapViewPosY[CRATER_EDGE_BELOW] = CRATER_EDGE_BELOW_Y;
  mapViewPosX[CRATER_EDGE_LEFT] = CRATER_EDGE_LEFT_X;
  mapViewPosY[CRATER_EDGE_LEFT] = CRATER_EDGE_LEFT_Y;
  mapViewPosX[CRATER_EDGE_RIGHT] = CRATER_EDGE_RIGHT_X;
  mapViewPosY[CRATER_EDGE_RIGHT] = CRATER_EDGE_RIGHT_Y;
  mapViewPosX[CRATER_MIDDLE] = CRATER_MIDDLE_X;
  mapViewPosY[CRATER_MIDDLE] = CRATER_MIDDLE_Y;

  mapViewPosX[RUBBLE] = RUBBLE_X;
  mapViewPosY[RUBBLE] = RUBBLE_Y;
  mapViewPosX[GRASS] = GRASS_X;
  mapViewPosY[GRASS] = GRASS_Y;
  mapViewPosX[HALFBUILDING] = SHOT_BUILDING_X;
  mapViewPosY[HALFBUILDING] = SHOT_BUILDING_Y;

  mapViewPosX[BOAT_0] = BOAT0_X;
  mapViewPosY[BOAT_0] = BOAT0_Y;
  mapViewPosX[BOAT_1] = BOAT1_X;
  mapViewPosY[BOAT_1] = BOAT1_Y;
  mapViewPosX[BOAT_2] = BOAT2_X;
  mapViewPosY[BOAT_2] = BOAT2_Y;
  mapViewPosX[BOAT_3] = BOAT3_X;
  mapViewPosY[BOAT_3] = BOAT3_Y;
  mapViewPosX[BOAT_4] = BOAT4_X;
  mapViewPosY[BOAT_4] = BOAT4_Y;
  mapViewPosX[BOAT_5] = BOAT5_X;
  mapViewPosY[BOAT_5] = BOAT5_Y;
  mapViewPosX[BOAT_6] = BOAT6_X;
  mapViewPosY[BOAT_6] = BOAT6_Y;
  mapViewPosX[BOAT_7] = BOAT7_X;
  mapViewPosY[BOAT_7] = BOAT7_Y;
}

/*********************************************************
 * Sprite placement. Where a sprite lands on screen from
 * its map square, game-pixel offset and world offset, at
 * a float screen-pixels-per-game-pixel scale. The classic
 * view calls these at a whole-number zoom and the map
 * overview at its fractional rungs; both get the same
 * arithmetic.
 *********************************************************/

float spritePositionOffset(int mode, float scale, int sheetScale,
                           int square, int pixelOff, int worldOff) {
  if (mode == GFX_ANIM_SMOOTH || mode == GFX_ANIM_MATCH_PIXELATION) {
    /* 256 world units to a square, 16 to a game pixel. When
       worldOff == pixelOff << 4 this works out to the same value Classic
       gives, so a sprite carrying nothing finer than its game pixel does
       not move differently here. */
    float smooth = ((float)(square * 256 + worldOff) / 16.0f) * scale;
    if (mode == GFX_ANIM_SMOOTH) {
      return smooth;
    }
    /* Match pixelation: snap to the size of one sheet texel on screen, which
       covers scale / sheetScale screen pixels. With the sheet built at
       sheetScale == scale that is a whole screen pixel, a step between
       Classic's whole game pixels and Smooth's continuous motion. */
    {
      int ss = sheetScale < 1 ? 1 : sheetScale;
      float step = scale / (float)ss;
      return floorf(smooth / step + 0.5f) * step;
    }
  }
  /* Classic, and anything unrecognised. Whole game pixels, worked out in
     integers and scaled once, so at a whole-number scale the result is the
     position the game drew before this setting existed. */
  return (float)(square * TILE_SIZE_X + pixelOff) * scale;
}

/* Anchor-pixel positioning: place the sprite so its leading pixel lands
 * exactly on the shell's world position (the collision point).
 *
 * Each entry is the (col, row) of the tip pixel within that direction's
 * sprite, read directly from the sprite shapes in tile.bmp.  We subtract
 * these from the top-left position so the tip — not the top-left corner —
 * sits at the shell coordinate.
 *
 * Indexed by shell direction 0-15 (N, NNE, NE, ENE, E, ESE, SE, SSE,
 *                                   S, SSW, SW, WSW, W, WNW, NW, NNW).
 *
 * Symmetric diamond, matching brains/GoalHunter/init.lua's
 * draw_shell_hitbox_viz mirror. Game-pixel offsets in 0..4
 * range (4 = right/bottom edge of the 4-px sprite). Float so
 * sub-pixel anchoring works at a scale above 1. */
static const float kTipCol[16] = {
  1.5f, 3.0f, 4.0f, 4.0f,    /* N   NNE  NE   ENE  */
  4.0f, 4.0f, 4.0f, 3.0f,    /* E   ESE  SE   SSE  */
  1.5f, 0.0f, 0.0f, 0.0f,    /* S   SSW  SW   WSW  */
  0.0f, 0.0f, 0.0f, 0.0f     /* W   WNW  NW   NNW  */
};
static const float kTipRow[16] = {
  0.0f, 0.0f, 0.0f, 0.0f,    /* N   NNE  NE   ENE  */
  1.5f, 3.0f, 4.0f, 4.0f,    /* E   ESE  SE   SSE  */
  4.0f, 4.0f, 3.0f, 3.0f,    /* S   SSW  SW   WSW  */
  1.5f, 0.0f, 0.0f, 0.0f     /* W   WNW  NW   NNW  */
};

void spritePositionShell(float baseX, float baseY, int mode, float scale,
                         int sheetScale, int mx, int my, int px, int py,
                         int wx, int wy, int frame,
                         float *outX, float *outY) {
  float sx = baseX + spritePositionOffset(mode, scale, sheetScale, mx, px, wx);
  float sy = baseY + spritePositionOffset(mode, scale, sheetScale, my, py, wy);

  if (frame >= SHELL_DIR0 && frame <= SHELL_DIR15) {
    int dir = frame - SHELL_DIR0;
    sx -= kTipCol[dir] * scale;
    sy -= kTipRow[dir] * scale;
  }

  *outX = sx;
  *outY = sy;
}

void spritePositionLgm(float baseX, float baseY, int mode, float scale,
                       int sheetScale, int mx, int my, int px, int py,
                       int wx, int wy, int frame,
                       float *outX, float *outY) {
  float sx = baseX + spritePositionOffset(mode, scale, sheetScale, mx, px, wx);
  float sy = baseY + spritePositionOffset(mode, scale, sheetScale, my, py, wy);

  /* Centre the LGM sprite on where the man is. LGM_WIDTH=3, LGM_HEIGHT=4,
   * so the sprite's centre is (1.5, 2.0) game pixels from its corner.
   *
   * The position handed in is not the man's exact position. Every caller
   * passes the game pixel the server sent (worldOff == pixelOff << 4), and
   * the server rounds DOWN to that pixel, so the man is somewhere inside
   * it: on average half a game pixel right of and below its corner. The
   * best point to centre the sprite on is therefore the middle of the
   * pixel, (+0.5, +0.5), which puts the corner at (-1.0, -1.5) from the
   * pixel's corner instead of (-1.5, -2.0).
   *
   * Classic and Match pixelation then have to put the sprite on the
   * game-pixel grid every other sprite sits on, so the DISPLAYED position
   * is snapped to the nearest whole game pixel, rounded relative to the
   * scroll origin so the LGM stays in lockstep with smoothly-scrolling
   * sprites instead of snapping to an absolute grid. What that leaves, per
   * axis, measured as drawn centre against the true position in world
   * units (16 to a game pixel):
   *
   *   x  The snap of -1.5 already rounds the half up to -1.0, which is the
   *      middle-of-the-pixel answer: -8..+7. Left exactly as it was.
   *   y  -2.0 was a whole pixel and stayed put, a pixel high on average:
   *      -17..-2. From the pixel's middle it is -1.5, which snaps to -1.0:
   *      -1..+14. A four-pixel-high sprite on the grid can do no better
   *      from a rounded-down position.
   *
   * Smooth drops the snap: motion finer than a game pixel is the whole
   * point of that mode, and the grid it lines up with is the one Smooth
   * has already left. It takes the middle of the pixel on both axes,
   * x -8..+7 and y -9..+6 (the odd unit is the server's own 1 and 2). */
  if (frame == LGM0 || frame == LGM1 || frame == LGM2) {
    if (mode == GFX_ANIM_SMOOTH) {
      sx -= 1.0f * scale;   /* 1.5 to the centre, less the half pixel */
      sy -= 1.5f * scale;   /* 2.0 to the centre, less the half pixel */
    } else {
      sx -= 1.5f * scale;   /* the snap below supplies the half pixel */
      sy -= 1.5f * scale;   /* 2.0 to the centre, less the half pixel */
      sx = baseX + floorf((sx - baseX) / scale + 0.5f) * scale;  /* display snaps to a pixel */
      sy = baseY + floorf((sy - baseY) / scale + 0.5f) * scale;
    }
  } else if (mode == GFX_ANIM_SMOOTH) {
    /* The helicopter is a whole square drawn from its corner, and the
     * server sends that corner rounded down the same way. Smooth takes the
     * middle of the pixel here too: -7..+8 instead of -15..0. Classic and
     * Match pixelation keep it on the grid, where -15..0 is as close as a
     * sixteen-pixel sprite gets (the next pixel along is +1..+16). */
    sx += 0.5f * scale;
    sy += 0.5f * scale;
  }

  *outX = sx;
  *outY = sy;
}

float spritePositionSquare(float base, float scale, int square) {
  return base + (float)(square * TILE_SIZE_X) * scale;
}

float spritePositionGunsight(float base, float scale, int square, int pixelOff) {
  return base + (float)(square * TILE_SIZE_X + pixelOff) * scale;
}

void spritePositionTankLabel(float baseX, float baseY, float scale,
                             int mx, int my, int px, int py, float clipLeft,
                             float *outX, float *outY) {
  float sx = baseX + (float)(mx * TILE_SIZE_X + px + TILE_SIZE_X) * scale;
  float sy = baseY + (float)(my * TILE_SIZE_Y + py) * scale;
  if (sx < clipLeft) sx = clipLeft;
  *outX = sx;
  *outY = sy;
}

void spritePositionTankLabelAt(float baseX, float baseY, int mode, float scale,
                               int sheetScale, int mx, int my, int px, int py,
                               int wx, int wy, float clipLeft,
                               float *outX, float *outY) {
  float sx, sy;
  if (mode != GFX_ANIM_SMOOTH) {
    spritePositionTankLabel(baseX, baseY, scale, mx, my, px, py, clipLeft,
                            outX, outY);
    return;
  }
  /* Smooth: the tank sprite's own top-left (mapViewDrawTanks' formula),
     then one square across, so the name glides with the tank. */
  sx = baseX + spritePositionOffset(mode, scale, sheetScale, mx, px, wx) +
       (float)TILE_SIZE_X * scale;
  sy = baseY + spritePositionOffset(mode, scale, sheetScale, my, py, wy);
  if (sx < clipLeft) sx = clipLeft;
  *outX = sx;
  *outY = sy;
}

bool spritePositionItemLabelShown(float scale, float minScale) {
  return scale >= minScale;
}

void mapViewCameraSplit(int pos, int unit, int *outSquare, int *outEdge) {
  int square = (pos >= 0) ? pos / unit : -((-pos + unit - 1) / unit);
  *outSquare = square;
  *outEdge = pos - square * unit;
}

void mapViewCameraAxis(int centerW, const float *preciseCenterW, int viewLen,
                       int zf, int *outSquare, int *outEdge) {
  if (preciseCenterW == NULL) {
    /* Camera top-left in game pixels, split there, then scaled: the view
       moves zf screen pixels at a time. */
    int camP = ((centerW * TILE_SIZE_X) >> 8) - viewLen / (2 * zf);
    mapViewCameraSplit(camP, TILE_SIZE_X, outSquare, outEdge);
    *outEdge *= zf;
  } else {
    /* Camera top-left in whole screen pixels (world units * zf / 16,
       rounded), so the view moves one screen pixel at a time instead of
       zf. The edge can then be any 0..scaledTile-1. */
    int camS = (int)floorf(*preciseCenterW * (float)zf / 16.0f + 0.5f) - viewLen / 2;
    mapViewCameraSplit(camS, TILE_SIZE_X * zf, outSquare, outEdge);
  }
}

bool mapViewSquareInMap(int mx, int my) {
  /* 256 = MAP_ARRAY_SIZE; types.h is not included here (see the .h) */
  return mx >= 0 && mx < 256 && my >= 0 && my < 256;
}

/* Where a tank frame (TANK_SELF_0 to TANK_EVILBOAT_0 + 15, tilenum.h) is on
   the 1x sheet: its top left. False for any other frame. */
bool spritePositionTankFrame(int frame, int *srcX, int *srcY) {
  int x, y;
  switch (frame) {
    case TANK_SELF_0:      x=TANK_SELF_0_X;      y=TANK_SELF_0_Y;      break;
    case TANK_SELF_0+1:    x=TANK_SELF_1_X;      y=TANK_SELF_1_Y;      break;
    case TANK_SELF_0+2:    x=TANK_SELF_2_X;      y=TANK_SELF_2_Y;      break;
    case TANK_SELF_0+3:    x=TANK_SELF_3_X;      y=TANK_SELF_3_Y;      break;
    case TANK_SELF_0+4:    x=TANK_SELF_4_X;      y=TANK_SELF_4_Y;      break;
    case TANK_SELF_0+5:    x=TANK_SELF_5_X;      y=TANK_SELF_5_Y;      break;
    case TANK_SELF_0+6:    x=TANK_SELF_6_X;      y=TANK_SELF_6_Y;      break;
    case TANK_SELF_0+7:    x=TANK_SELF_7_X;      y=TANK_SELF_7_Y;      break;
    case TANK_SELF_0+8:    x=TANK_SELF_8_X;      y=TANK_SELF_8_Y;      break;
    case TANK_SELF_0+9:    x=TANK_SELF_9_X;      y=TANK_SELF_9_Y;      break;
    case TANK_SELF_0+10:   x=TANK_SELF_10_X;     y=TANK_SELF_10_Y;     break;
    case TANK_SELF_0+11:   x=TANK_SELF_11_X;     y=TANK_SELF_11_Y;     break;
    case TANK_SELF_0+12:   x=TANK_SELF_12_X;     y=TANK_SELF_12_Y;     break;
    case TANK_SELF_0+13:   x=TANK_SELF_13_X;     y=TANK_SELF_13_Y;     break;
    case TANK_SELF_0+14:   x=TANK_SELF_14_X;     y=TANK_SELF_14_Y;     break;
    case TANK_SELF_0+15:   x=TANK_SELF_15_X;     y=TANK_SELF_15_Y;     break;
    case TANK_SELFBOAT_0:  x=TANK_SELFBOAT_0_X;  y=TANK_SELFBOAT_0_Y;  break;
    case TANK_SELFBOAT_0+1:x=TANK_SELFBOAT_1_X;  y=TANK_SELFBOAT_1_Y;  break;
    case TANK_SELFBOAT_0+2:x=TANK_SELFBOAT_2_X;  y=TANK_SELFBOAT_2_Y;  break;
    case TANK_SELFBOAT_0+3:x=TANK_SELFBOAT_3_X;  y=TANK_SELFBOAT_3_Y;  break;
    case TANK_SELFBOAT_0+4:x=TANK_SELFBOAT_4_X;  y=TANK_SELFBOAT_4_Y;  break;
    case TANK_SELFBOAT_0+5:x=TANK_SELFBOAT_5_X;  y=TANK_SELFBOAT_5_Y;  break;
    case TANK_SELFBOAT_0+6:x=TANK_SELFBOAT_6_X;  y=TANK_SELFBOAT_6_Y;  break;
    case TANK_SELFBOAT_0+7:x=TANK_SELFBOAT_7_X;  y=TANK_SELFBOAT_7_Y;  break;
    case TANK_SELFBOAT_0+8:x=TANK_SELFBOAT_8_X;  y=TANK_SELFBOAT_8_Y;  break;
    case TANK_SELFBOAT_0+9:x=TANK_SELFBOAT_9_X;  y=TANK_SELFBOAT_9_Y;  break;
    case TANK_SELFBOAT_0+10:x=TANK_SELFBOAT_10_X;y=TANK_SELFBOAT_10_Y; break;
    case TANK_SELFBOAT_0+11:x=TANK_SELFBOAT_11_X;y=TANK_SELFBOAT_11_Y; break;
    case TANK_SELFBOAT_0+12:x=TANK_SELFBOAT_12_X;y=TANK_SELFBOAT_12_Y; break;
    case TANK_SELFBOAT_0+13:x=TANK_SELFBOAT_13_X;y=TANK_SELFBOAT_13_Y; break;
    case TANK_SELFBOAT_0+14:x=TANK_SELFBOAT_14_X;y=TANK_SELFBOAT_14_Y; break;
    case TANK_SELFBOAT_0+15:x=TANK_SELFBOAT_15_X;y=TANK_SELFBOAT_15_Y; break;
    case TANK_GOOD_0:      x=TANK_GOOD_0_X;      y=TANK_GOOD_0_Y;      break;
    case TANK_GOOD_0+1:    x=TANK_GOOD_1_X;      y=TANK_GOOD_1_Y;      break;
    case TANK_GOOD_0+2:    x=TANK_GOOD_2_X;      y=TANK_GOOD_2_Y;      break;
    case TANK_GOOD_0+3:    x=TANK_GOOD_3_X;      y=TANK_GOOD_3_Y;      break;
    case TANK_GOOD_0+4:    x=TANK_GOOD_4_X;      y=TANK_GOOD_4_Y;      break;
    case TANK_GOOD_0+5:    x=TANK_GOOD_5_X;      y=TANK_GOOD_5_Y;      break;
    case TANK_GOOD_0+6:    x=TANK_GOOD_6_X;      y=TANK_GOOD_6_Y;      break;
    case TANK_GOOD_0+7:    x=TANK_GOOD_7_X;      y=TANK_GOOD_7_Y;      break;
    case TANK_GOOD_0+8:    x=TANK_GOOD_8_X;      y=TANK_GOOD_8_Y;      break;
    case TANK_GOOD_0+9:    x=TANK_GOOD_9_X;      y=TANK_GOOD_9_Y;      break;
    case TANK_GOOD_0+10:   x=TANK_GOOD_10_X;     y=TANK_GOOD_10_Y;     break;
    case TANK_GOOD_0+11:   x=TANK_GOOD_11_X;     y=TANK_GOOD_11_Y;     break;
    case TANK_GOOD_0+12:   x=TANK_GOOD_12_X;     y=TANK_GOOD_12_Y;     break;
    case TANK_GOOD_0+13:   x=TANK_GOOD_13_X;     y=TANK_GOOD_13_Y;     break;
    case TANK_GOOD_0+14:   x=TANK_GOOD_14_X;     y=TANK_GOOD_14_Y;     break;
    case TANK_GOOD_0+15:   x=TANK_GOOD_15_X;     y=TANK_GOOD_15_Y;     break;
    case TANK_GOODBOAT_0:  x=TANK_GOODBOAT_0_X;  y=TANK_GOODBOAT_0_Y;  break;
    case TANK_GOODBOAT_0+1:x=TANK_GOODBOAT_1_X;  y=TANK_GOODBOAT_1_Y;  break;
    case TANK_GOODBOAT_0+2:x=TANK_GOODBOAT_2_X;  y=TANK_GOODBOAT_2_Y;  break;
    case TANK_GOODBOAT_0+3:x=TANK_GOODBOAT_3_X;  y=TANK_GOODBOAT_3_Y;  break;
    case TANK_GOODBOAT_0+4:x=TANK_GOODBOAT_4_X;  y=TANK_GOODBOAT_4_Y;  break;
    case TANK_GOODBOAT_0+5:x=TANK_GOODBOAT_5_X;  y=TANK_GOODBOAT_5_Y;  break;
    case TANK_GOODBOAT_0+6:x=TANK_GOODBOAT_6_X;  y=TANK_GOODBOAT_6_Y;  break;
    case TANK_GOODBOAT_0+7:x=TANK_GOODBOAT_7_X;  y=TANK_GOODBOAT_7_Y;  break;
    case TANK_GOODBOAT_0+8:x=TANK_GOODBOAT_8_X;  y=TANK_GOODBOAT_8_Y;  break;
    case TANK_GOODBOAT_0+9:x=TANK_GOODBOAT_9_X;  y=TANK_GOODBOAT_9_Y;  break;
    case TANK_GOODBOAT_0+10:x=TANK_GOODBOAT_10_X;y=TANK_GOODBOAT_10_Y; break;
    case TANK_GOODBOAT_0+11:x=TANK_GOODBOAT_11_X;y=TANK_GOODBOAT_11_Y; break;
    case TANK_GOODBOAT_0+12:x=TANK_GOODBOAT_12_X;y=TANK_GOODBOAT_12_Y; break;
    case TANK_GOODBOAT_0+13:x=TANK_GOODBOAT_13_X;y=TANK_GOODBOAT_13_Y; break;
    case TANK_GOODBOAT_0+14:x=TANK_GOODBOAT_14_X;y=TANK_GOODBOAT_14_Y; break;
    case TANK_GOODBOAT_0+15:x=TANK_GOODBOAT_15_X;y=TANK_GOODBOAT_15_Y; break;
    case TANK_EVIL_0:      x=TANK_EVIL_0_X;      y=TANK_EVIL_0_Y;      break;
    case TANK_EVIL_0+1:    x=TANK_EVIL_1_X;      y=TANK_EVIL_1_Y;      break;
    case TANK_EVIL_0+2:    x=TANK_EVIL_2_X;      y=TANK_EVIL_2_Y;      break;
    case TANK_EVIL_0+3:    x=TANK_EVIL_3_X;      y=TANK_EVIL_3_Y;      break;
    case TANK_EVIL_0+4:    x=TANK_EVIL_4_X;      y=TANK_EVIL_4_Y;      break;
    case TANK_EVIL_0+5:    x=TANK_EVIL_5_X;      y=TANK_EVIL_5_Y;      break;
    case TANK_EVIL_0+6:    x=TANK_EVIL_6_X;      y=TANK_EVIL_6_Y;      break;
    case TANK_EVIL_0+7:    x=TANK_EVIL_7_X;      y=TANK_EVIL_7_Y;      break;
    case TANK_EVIL_0+8:    x=TANK_EVIL_8_X;      y=TANK_EVIL_8_Y;      break;
    case TANK_EVIL_0+9:    x=TANK_EVIL_9_X;      y=TANK_EVIL_9_Y;      break;
    case TANK_EVIL_0+10:   x=TANK_EVIL_10_X;     y=TANK_EVIL_10_Y;     break;
    case TANK_EVIL_0+11:   x=TANK_EVIL_11_X;     y=TANK_EVIL_11_Y;     break;
    case TANK_EVIL_0+12:   x=TANK_EVIL_12_X;     y=TANK_EVIL_12_Y;     break;
    case TANK_EVIL_0+13:   x=TANK_EVIL_13_X;     y=TANK_EVIL_13_Y;     break;
    case TANK_EVIL_0+14:   x=TANK_EVIL_14_X;     y=TANK_EVIL_14_Y;     break;
    case TANK_EVIL_0+15:   x=TANK_EVIL_15_X;     y=TANK_EVIL_15_Y;     break;
    case TANK_EVILBOAT_0:  x=TANK_EVILBOAT_0_X;  y=TANK_EVILBOAT_0_Y;  break;
    case TANK_EVILBOAT_0+1:x=TANK_EVILBOAT_1_X;  y=TANK_EVILBOAT_1_Y;  break;
    case TANK_EVILBOAT_0+2:x=TANK_EVILBOAT_2_X;  y=TANK_EVILBOAT_2_Y;  break;
    case TANK_EVILBOAT_0+3:x=TANK_EVILBOAT_3_X;  y=TANK_EVILBOAT_3_Y;  break;
    case TANK_EVILBOAT_0+4:x=TANK_EVILBOAT_4_X;  y=TANK_EVILBOAT_4_Y;  break;
    case TANK_EVILBOAT_0+5:x=TANK_EVILBOAT_5_X;  y=TANK_EVILBOAT_5_Y;  break;
    case TANK_EVILBOAT_0+6:x=TANK_EVILBOAT_6_X;  y=TANK_EVILBOAT_6_Y;  break;
    case TANK_EVILBOAT_0+7:x=TANK_EVILBOAT_7_X;  y=TANK_EVILBOAT_7_Y;  break;
    case TANK_EVILBOAT_0+8:x=TANK_EVILBOAT_8_X;  y=TANK_EVILBOAT_8_Y;  break;
    case TANK_EVILBOAT_0+9:x=TANK_EVILBOAT_9_X;  y=TANK_EVILBOAT_9_Y;  break;
    case TANK_EVILBOAT_0+10:x=TANK_EVILBOAT_10_X;y=TANK_EVILBOAT_10_Y; break;
    case TANK_EVILBOAT_0+11:x=TANK_EVILBOAT_11_X;y=TANK_EVILBOAT_11_Y; break;
    case TANK_EVILBOAT_0+12:x=TANK_EVILBOAT_12_X;y=TANK_EVILBOAT_12_Y; break;
    case TANK_EVILBOAT_0+13:x=TANK_EVILBOAT_13_X;y=TANK_EVILBOAT_13_Y; break;
    case TANK_EVILBOAT_0+14:x=TANK_EVILBOAT_14_X;y=TANK_EVILBOAT_14_Y; break;
    case TANK_EVILBOAT_0+15:x=TANK_EVILBOAT_15_X;y=TANK_EVILBOAT_15_Y; break;
    default: return false;
  }
  if (srcX) *srcX = x;
  if (srcY) *srcY = y;
  return true;
}
