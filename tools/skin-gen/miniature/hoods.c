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

/* hoods.c: the neighbours each edge and join piece of the Miniature skin's 2D
 * sprites stands for, checked against the game's own choice (screencalc.c,
 * linked in): every neighbourhood given must make the game draw that very
 * piece, and each building piece must come back from exactly one of the 47
 * shapes a square's building neighbours can make.
 *
 *   hoods > hoods.txt     lines "kind name hood": hood is eight letters for
 *   above-left, above, above-right, left, right, below-left, below,
 *   below-right: R road, W river, D deep sea, F forest, X building, C crater,
 *   . other.
 * Exits 1 on any failure. The tables are builtin_2d.c's (the Diorama
 * generator's). */
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "screencalc.h"

static int gFailures;
typedef BYTE (*CalcFn)(BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE);

static void hood(const char *s, BYTE out[8]) {
  for (int i = 0; i < 8; i++) {
    switch (s[i]) {
      case 'R': out[i] = ROAD; break;
      case 'W': out[i] = RIVER; break;
      case 'D': out[i] = DEEP_SEA; break;
      case 'F': out[i] = FOREST; break;
      case 'X': out[i] = BUILDING; break;
      case 'C': out[i] = CRATER; break;
      default: out[i] = GRASS; break;
    }
  }
}

static void check(const char *kind, const char *name, CalcFn f, const char *h, int want) {
  BYTE n[8];
  hood(h, n);
  int got = f(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
  if (got != want) {
    fprintf(stderr, "hoods: %s: the neighbours given make the game draw tile %d, not %d\n", name, got, want);
    gFailures++;
  }
  printf("%s %s %s\n", kind, name, h);
}

typedef struct RoadDef { const char *name; int tile; const char *hood; } RoadDef;

/* The hood says what the piece is drawn for: where a piece stands for
 * several neighbourhoods (a diagonal the game does not look at), the
 * commonest. */
static const RoadDef kRoads[] = {
    {"road_horizontal", ROAD_HORZ, "...RR..."},
    {"road_vertical", ROAD_VERT, ".R....R."},
    {"road_corner1", ROAD_CORNER1, "....R.R."},
    {"road_corner2", ROAD_CORNER2, "...R..R."},
    {"road_corner3", ROAD_CORNER3, ".R.R...."},
    {"road_corner4", ROAD_CORNER4, ".R..R..."},
    {"road_corner5_solid", ROAD_CORNER5, "....R.RR"},
    {"road_corner6_solid", ROAD_CORNER6, "...R.RR."},
    {"road_corner7_solid", ROAD_CORNER7, "RR.R...."},
    {"road_corner8_solid", ROAD_CORNER8, ".RR.R..."},
    {"road_solid", ROAD_SOLID, "RRRRRRRR"},
    {"road_crossroads", ROAD_CROSS, ".R.RR.R."},
    {"road_t1", ROAD_T1, "...RR.R."},
    {"road_t2", ROAD_T2, ".R.R..R."},
    {"road_t3", ROAD_T3, ".R.RR..."},
    {"road_t4", ROAD_T4, ".R..R.R."},
    {"road_side1", ROAD_SIDE1, ".RR.R.RR"},
    {"road_side2", ROAD_SIDE2, "...RRRRR"},
    {"road_side3", ROAD_SIDE3, "RR.R.RR."},
    {"road_side4", ROAD_SIDE4, "RRRRR..."},
    {"road_water1", ROAD_WATER1, ".W....R."},
    {"road_water2", ROAD_WATER2, "...RW..."},
    {"road_water3", ROAD_WATER3, ".R....W."},
    {"road_water4", ROAD_WATER4, "...WR..."},
    {"road_water5_corner", ROAD_WATER5, ".W.WR.R."},
    {"road_water6_corner", ROAD_WATER6, ".W.RW.R."},
    {"road_water7_corner", ROAD_WATER7, ".R.RW.W."},
    {"road_water8_corner", ROAD_WATER8, ".R.WR.W."},
    {"road_water_horizontal", ROAD_WATER9, ".W.RR.W."},
    {"road_water_vertical", ROAD_WATER10, ".R.WW.R."},
    {"road_water_lone", ROAD_WATER11, ".W.WW.W."},
};

typedef struct NamedTile { const char *name; int tile; const char *hood; } NamedTile;

static const NamedTile kRivers[] = {
    {"river_surround", RIVER_SURROUND, "........"}, {"river_end1", RIVER_END1, "....W..."},
    {"river_end2", RIVER_END2, "...W...."},       {"river_end3", RIVER_END3, "......W."},
    {"river_end4", RIVER_END4, ".W......"},       {"river_corner1", RIVER_CORN1, "....W.WW"},
    {"river_corner2", RIVER_CORN2, "...W.WW."},   {"river_corner3", RIVER_CORN3, ".WW.W..."},
    {"river_corner4", RIVER_CORN4, "WW.W...."},   {"river_side1", RIVER_SIDE1, "...WW..."},
    {"river_side2", RIVER_SIDE2, ".W....W."},     {"river_oneside1", RIVER_ONESIDE1, ".WW.W.WW"},
    {"river_oneside2", RIVER_ONESIDE2, "WWWWW..."}, {"river_oneside3", RIVER_ONESIDE3, "WW.W.WW."},
    {"river_oneside4", RIVER_ONESIDE4, "...WWWWW"}, {"river_solid", RIVER_SOLID, "WWWWWWWW"},
};

static const NamedTile kSeas[] = {
    {"deep_sea", DEEP_SEA_SOLID, "DDDDDDDD"},         {"deep_sea_corner1", DEEP_SEA_CORN1, "WWWWDWDD"},
    {"deep_sea_corner2", DEEP_SEA_CORN2, "WWWDWDDW"}, {"deep_sea_corner3", DEEP_SEA_CORN3, "WDDWDWWW"},
    {"deep_sea_corner4", DEEP_SEA_CORN4, "DDWDWWWW"}, {"deep_sea_side1", DEEP_SEA_SIDE1, "DDDWDDDD"},
    {"deep_sea_side2", DEEP_SEA_SIDE2, "DDDDDDWD"},   {"deep_sea_side3", DEEP_SEA_SIDE3, "DWDDDDDD"},
    {"deep_sea_side4", DEEP_SEA_SIDE4, "DDDDWDDD"},
};

static const NamedTile kForests[] = {
    {"forest", FOREST, "FFFFFFFF"},          {"forest_bottomright", FOREST_BR, "....F.F."},
    {"forest_bottomleft", FOREST_BL, "...F..F."}, {"forest_aboveleft", FOREST_AL, ".F.F...."},
    {"forest_aboveright", FOREST_AR, ".F..F..."}, {"forest_above", FOREST_ABOVE, ".F......"},
    {"forest_below", FOREST_BELOW, "......F."}, {"forest_left", FOREST_LEFT, "...F...."},
    {"forest_right", FOREST_RIGHT, "....F..."}, {"forest_single", FOREST_SINGLE, "........"},
};

/* The pieces craters join with, each named for the sides it opens onto
 * another crater; the diagonals, which the game does not look at, are a
 * block's for the pieces on its sides and in its middle. */
static const NamedTile kCraters[] = {
    {"crater_above", CRATER_ABOVE, ".C......"},       {"crater_below", CRATER_BELOW, "......C."},
    {"crater_left", CRATER_LEFT, "...C...."},         {"crater_right", CRATER_RIGHT, "....C..."},
    {"crater_aboveleft", CRATER_AL, ".C.C...."},      {"crater_aboveright", CRATER_AR, ".C..C..."},
    {"crater_bottomleft", CRATER_BL, "...C..C."},     {"crater_bottomright", CRATER_BR, "....C.C."},
    {"crater_horizontal", CRATER_HORZ, "...CC..."},   {"crater_vertical", CRATER_VERT, ".C....C."},
    {"crater_edge_above", CRATER_EDGE_ABOVE, "...CCCCC"}, {"crater_edge_below", CRATER_EDGE_BELOW, "CCCCC..."},
    {"crater_edge_left", CRATER_EDGE_LEFT, ".CC.C.CC"},   {"crater_edge_right", CRATER_EDGE_RIGHT, "CC.C.CC."},
    {"crater_middle", CRATER_MIDDLE, "CCCCCCCC"},
};

typedef struct BuildName { const char *name; int tile; } BuildName;
static const BuildName kBuildings[] = {
    {"building_single", BUILD_SINGLE}, {"building_horizontal", BUILD_HORZ}, {"building_vertical", BUILD_VERT},
    {"building_horzend1", BUILD_HORZEND1}, {"building_horzend2", BUILD_HORZEND2},
    {"building_vertend1", BUILD_VERTEND1}, {"building_vertend2", BUILD_VERTEND2}, {"building_solid", BUILD_SOLID},
    {"building_corner1", BUILD_CORNER1}, {"building_corner2", BUILD_CORNER2}, {"building_corner3", BUILD_CORNER3},
    {"building_corner4", BUILD_CORNER4}, {"building_l1", BUILD_L1}, {"building_l2", BUILD_L2}, {"building_l3", BUILD_L3},
    {"building_l4", BUILD_L4}, {"building_t1", BUILD_T1}, {"building_t2", BUILD_T2}, {"building_t3", BUILD_T3},
    {"building_t4", BUILD_T4}, {"building_cross", BUILD_CROSS}, {"building_side1", BUILD_SIDE1},
    {"building_side2", BUILD_SIDE2}, {"building_side3", BUILD_SIDE3}, {"building_side4", BUILD_SIDE4},
    {"building_sidecorn1", BUILD_SIDECORN1}, {"building_sidecorn2", BUILD_SIDECORN2},
    {"building_sidecorn3", BUILD_SIDECORN3}, {"building_sidecorn4", BUILD_SIDECORN4},
    {"building_sidecorn5", BUILD_SIDECORN5}, {"building_sidecorn6", BUILD_SIDECORN6},
    {"building_sidecorn7", BUILD_SIDECORN7}, {"building_sidecorn8", BUILD_SIDECORN8},
    {"building_sidecorn9", BUILD_SIDECORN9}, {"building_sidecorn10", BUILD_SIDECORN10},
    {"building_sidecorn11", BUILD_SIDECORN11}, {"building_sidecorn12", BUILD_SIDECORN12},
    {"building_sidecorn13", BUILD_SIDECORN13}, {"building_sidecorn14", BUILD_SIDECORN14},
    {"building_sidecorn15", BUILD_SIDECORN15}, {"building_sidecorn16", BUILD_SIDECORN16},
    {"building_twist1", BUILD_TWIST1}, {"building_twist2", BUILD_TWIST2}, {"building_most1", BUILD_MOST1},
    {"building_most2", BUILD_MOST2}, {"building_most3", BUILD_MOST3}, {"building_most4", BUILD_MOST4},
};


int main(void) {
  for (unsigned i = 0; i < sizeof kRoads / sizeof kRoads[0]; i++)
    check("road", kRoads[i].name, screenCalcRoad, kRoads[i].hood, kRoads[i].tile);
  for (unsigned i = 0; i < sizeof kRivers / sizeof kRivers[0]; i++)
    check("river", kRivers[i].name, screenCalcRiver, kRivers[i].hood, kRivers[i].tile);
  for (unsigned i = 0; i < sizeof kSeas / sizeof kSeas[0]; i++)
    check("sea", kSeas[i].name, screenCalcDeepSea, kSeas[i].hood, kSeas[i].tile);
  for (unsigned i = 0; i < sizeof kForests / sizeof kForests[0]; i++)
    check("forest", kForests[i].name, screenCalcForest, kForests[i].hood, kForests[i].tile);
  for (unsigned i = 0; i < sizeof kCraters / sizeof kCraters[0]; i++)
    check("crater", kCraters[i].name, screenCalcCrater, kCraters[i].hood, kCraters[i].tile);
  {
    /* boat0..7: the land the game found beside it */
    static const char *kHood[8] = {"WWWWW...", "...WWWWW", "WWW.WWWW", "WWWW.WWW",
                                   "WWW.WW..", "....WWWW", "...W.WWW", "WWWW.W.."};
    static const int kTile[8] = {BOAT_0, BOAT_1, BOAT_2, BOAT_3, BOAT_4, BOAT_5, BOAT_6, BOAT_7};
    for (int k = 0; k < 8; k++) {
      char name[16];
      snprintf(name, sizeof name, "boat%d", k);
      check("boat", name, screenCalcBoat, kHood[k], kTile[k]);
    }
  }
  {
    int rep[256];
    for (int t = 0; t < 256; t++) rep[t] = -1;
    for (int m = 0; m < 256; m++) {
      BYTE n[8];
      for (int i = 0; i < 8; i++) n[i] = (m >> i & 1) ? BUILDING : GRASS;
      int canon = m & 0x5a;
      if ((m & 1) && (m & 2) && (m & 8)) canon |= 1;
      if ((m & 4) && (m & 2) && (m & 16)) canon |= 4;
      if ((m & 32) && (m & 64) && (m & 8)) canon |= 32;
      if ((m & 128) && (m & 64) && (m & 16)) canon |= 128;
      int t = screenCalcBuilding(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
      if (rep[t] >= 0 && rep[t] != canon) {
        fprintf(stderr, "hoods: building tile %d stands for two shapes\n", t);
        gFailures++;
      }
      rep[t] = canon;
    }
    for (unsigned i = 0; i < sizeof kBuildings / sizeof kBuildings[0]; i++) {
      int t = kBuildings[i].tile;
      if (rep[t] < 0) {
        fprintf(stderr, "hoods: %s never drawn by the game\n", kBuildings[i].name);
        gFailures++;
        continue;
      }
      char h[9];
      for (int k = 0; k < 8; k++) h[k] = (rep[t] >> k & 1) ? 'X' : '.';
      h[8] = 0;
      check("building", kBuildings[i].name, screenCalcBuilding, h, t);
    }
  }
  if (gFailures) fprintf(stderr, "hoods: %d failures\n", gFailures);
  return gFailures ? 1 : 0;
}
