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

/* tile_test.c: lays a made-up map out of a skin's 2D sprites, choosing each
 * square's piece with the game's own screencalc.c, as the 2D view does, so
 * seams and wrong pieces show without running the game.
 *
 *   tile_test <skin folder> <density 1..4> <out.png> [map.txt]
 *
 * Without a map file it draws its own: a natural patch, then one small
 * picture for every edge and join piece, the piece in the middle with the
 * neighbours it stands for round it. It prints which pieces it used and
 * which it never reached.
 *
 * Map letters: . grass  s swamp  c crater  u rubble  h shot building
 * x building  r road  w river  d deep sea  f forest  b boat  m mine on grass
 * n mine on road  p pillbox (friendly)  q pillbox (hostile)  B base (friendly)
 * E base (hostile)  N base (neutral) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "screencalc.h"
#include "stb_image.h"
#include "stb_image_write.h"

typedef struct Named { int tile; const char *name; } Named;
static const Named kNames[] = {
    {ROAD_HORZ, "road_horizontal"}, {ROAD_VERT, "road_vertical"}, {ROAD_CORNER1, "road_corner1"},
    {ROAD_CORNER2, "road_corner2"}, {ROAD_CORNER3, "road_corner3"}, {ROAD_CORNER4, "road_corner4"},
    {ROAD_CORNER5, "road_corner5_solid"}, {ROAD_CORNER6, "road_corner6_solid"}, {ROAD_CORNER7, "road_corner7_solid"},
    {ROAD_CORNER8, "road_corner8_solid"}, {ROAD_SOLID, "road_solid"}, {ROAD_CROSS, "road_crossroads"},
    {ROAD_T1, "road_t1"}, {ROAD_T2, "road_t2"}, {ROAD_T3, "road_t3"}, {ROAD_T4, "road_t4"},
    {ROAD_WATER1, "road_water1"}, {ROAD_WATER2, "road_water2"}, {ROAD_WATER3, "road_water3"},
    {ROAD_WATER4, "road_water4"}, {ROAD_WATER5, "road_water5_corner"}, {ROAD_WATER6, "road_water6_corner"},
    {ROAD_WATER7, "road_water7_corner"}, {ROAD_WATER8, "road_water8_corner"},
    {ROAD_WATER9, "road_water_horizontal"}, {ROAD_WATER10, "road_water_vertical"}, {ROAD_WATER11, "road_water_lone"},
    {ROAD_SIDE1, "road_side1"}, {ROAD_SIDE2, "road_side2"}, {ROAD_SIDE3, "road_side3"}, {ROAD_SIDE4, "road_side4"},
    {BUILD_SINGLE, "building_single"}, {BUILD_HORZ, "building_horizontal"}, {BUILD_VERT, "building_vertical"},
    {BUILD_HORZEND1, "building_horzend1"}, {BUILD_HORZEND2, "building_horzend2"},
    {BUILD_VERTEND1, "building_vertend1"}, {BUILD_VERTEND2, "building_vertend2"}, {BUILD_SOLID, "building_solid"},
    {BUILD_CORNER1, "building_corner1"}, {BUILD_CORNER2, "building_corner2"}, {BUILD_CORNER3, "building_corner3"},
    {BUILD_CORNER4, "building_corner4"}, {BUILD_L1, "building_l1"}, {BUILD_L2, "building_l2"},
    {BUILD_L3, "building_l3"}, {BUILD_L4, "building_l4"}, {BUILD_T1, "building_t1"}, {BUILD_T2, "building_t2"},
    {BUILD_T3, "building_t3"}, {BUILD_T4, "building_t4"}, {BUILD_CROSS, "building_cross"},
    {BUILD_SIDE1, "building_side1"}, {BUILD_SIDE2, "building_side2"}, {BUILD_SIDE3, "building_side3"},
    {BUILD_SIDE4, "building_side4"}, {BUILD_SIDECORN1, "building_sidecorn1"}, {BUILD_SIDECORN2, "building_sidecorn2"},
    {BUILD_SIDECORN3, "building_sidecorn3"}, {BUILD_SIDECORN4, "building_sidecorn4"},
    {BUILD_SIDECORN5, "building_sidecorn5"}, {BUILD_SIDECORN6, "building_sidecorn6"},
    {BUILD_SIDECORN7, "building_sidecorn7"}, {BUILD_SIDECORN8, "building_sidecorn8"},
    {BUILD_SIDECORN9, "building_sidecorn9"}, {BUILD_SIDECORN10, "building_sidecorn10"},
    {BUILD_SIDECORN11, "building_sidecorn11"}, {BUILD_SIDECORN12, "building_sidecorn12"},
    {BUILD_SIDECORN13, "building_sidecorn13"}, {BUILD_SIDECORN14, "building_sidecorn14"},
    {BUILD_SIDECORN15, "building_sidecorn15"}, {BUILD_SIDECORN16, "building_sidecorn16"},
    {BUILD_TWIST1, "building_twist1"}, {BUILD_TWIST2, "building_twist2"}, {BUILD_MOST1, "building_most1"},
    {BUILD_MOST2, "building_most2"}, {BUILD_MOST3, "building_most3"}, {BUILD_MOST4, "building_most4"},
    {RIVER_END1, "river_end1"}, {RIVER_END2, "river_end2"}, {RIVER_END3, "river_end3"}, {RIVER_END4, "river_end4"},
    {RIVER_SOLID, "river_solid"}, {RIVER_SURROUND, "river_surround"}, {RIVER_SIDE1, "river_side1"},
    {RIVER_SIDE2, "river_side2"}, {RIVER_ONESIDE1, "river_oneside1"}, {RIVER_ONESIDE2, "river_oneside2"},
    {RIVER_ONESIDE3, "river_oneside3"}, {RIVER_ONESIDE4, "river_oneside4"}, {RIVER_CORN1, "river_corner1"},
    {RIVER_CORN2, "river_corner2"}, {RIVER_CORN3, "river_corner3"}, {RIVER_CORN4, "river_corner4"},
    {DEEP_SEA_SOLID, "deep_sea"}, {DEEP_SEA_CORN1, "deep_sea_corner1"}, {DEEP_SEA_CORN2, "deep_sea_corner2"},
    {DEEP_SEA_CORN3, "deep_sea_corner3"}, {DEEP_SEA_CORN4, "deep_sea_corner4"}, {DEEP_SEA_SIDE1, "deep_sea_side1"},
    {DEEP_SEA_SIDE2, "deep_sea_side2"}, {DEEP_SEA_SIDE3, "deep_sea_side3"}, {DEEP_SEA_SIDE4, "deep_sea_side4"},
    {FOREST, "forest"}, {FOREST_SINGLE, "forest_single"}, {FOREST_BR, "forest_bottomright"},
    {FOREST_BL, "forest_bottomleft"}, {FOREST_AL, "forest_aboveleft"}, {FOREST_AR, "forest_aboveright"},
    {FOREST_ABOVE, "forest_above"}, {FOREST_BELOW, "forest_below"}, {FOREST_LEFT, "forest_left"},
    {FOREST_RIGHT, "forest_right"}, {BOAT_0, "boat0"}, {BOAT_1, "boat1"}, {BOAT_2, "boat2"}, {BOAT_3, "boat3"},
    {BOAT_4, "boat4"}, {BOAT_5, "boat5"}, {BOAT_6, "boat6"}, {BOAT_7, "boat7"}, {GRASS, "grass"},
    {SWAMP, "swamp"}, {CRATER, "crater"}, {RUBBLE, "rubble"}, {HALFBUILDING, "shot_building"},
    {CRATER_ABOVE, "crater_above"}, {CRATER_BELOW, "crater_below"}, {CRATER_LEFT, "crater_left"},
    {CRATER_RIGHT, "crater_right"}, {CRATER_AL, "crater_aboveleft"}, {CRATER_AR, "crater_aboveright"},
    {CRATER_BL, "crater_bottomleft"}, {CRATER_BR, "crater_bottomright"}, {CRATER_HORZ, "crater_horizontal"},
    {CRATER_VERT, "crater_vertical"}, {CRATER_EDGE_ABOVE, "crater_edge_above"},
    {CRATER_EDGE_BELOW, "crater_edge_below"}, {CRATER_EDGE_LEFT, "crater_edge_left"},
    {CRATER_EDGE_RIGHT, "crater_edge_right"}, {CRATER_MIDDLE, "crater_middle"},
};
#define NNAMES (int)(sizeof kNames / sizeof kNames[0])

static const char *gSkin;
static int gDensity, gPx;

typedef struct Spr { char name[40]; int w, h; unsigned char *p; } Spr;
static Spr gSpr[300];
static int gSprN;
static int gUsed[NNAMES];

static const Spr *sprite(const char *name) {
  for (int i = 0; i < gSprN; i++)
    if (strcmp(gSpr[i].name, name) == 0) return &gSpr[i];
  Spr *s = &gSpr[gSprN];
  char path[1200];
  if (gDensity == 1) snprintf(path, sizeof path, "%s/%s.png", gSkin, name);
  else snprintf(path, sizeof path, "%s/%s@%dx.png", gSkin, name, gDensity);
  int c;
  s->p = stbi_load(path, &s->w, &s->h, &c, 4);
  if (!s->p) {
    fprintf(stderr, "tile_test: %s is missing\n", path);
    exit(1);
  }
  snprintf(s->name, sizeof s->name, "%s", name);
  gSprN++;
  return s;
}

#define MAXW 64
#define MAXH 160
static char gMap[MAXH][MAXW + 1];
static int gW, gH;

static char at(int x, int y) {
  if (x < 0 || y < 0 || x >= gW || y >= gH) return '.';
  char c = gMap[y][x];
  return c ? c : '.';
}

/* The terrain the game sees there: bases are road to their neighbours,
 * pillboxes stand on grass, mines are the ground under them. */
static BYTE terrain(char c) {
  switch (c) {
    case 's': return SWAMP;
    case 'c': return CRATER;
    case 'u': return RUBBLE;
    case 'h': return HALFBUILDING;
    case 'x': return BUILDING;
    case 'r': case 'n': case 'B': case 'E': case 'N': return ROAD;
    case 'w': return RIVER;
    case 'd': return DEEP_SEA;
    case 'f': return FOREST;
    case 'b': return BOAT;
    default: return GRASS;
  }
}

static const char *nameOf(int tile) {
  for (int i = 0; i < NNAMES; i++)
    if (kNames[i].tile == tile) { gUsed[i]++; return kNames[i].name; }
  fprintf(stderr, "tile_test: no name for tile %d\n", tile);
  exit(1);
}

static const char *pieceAt(int x, int y) {
  char c = at(x, y);
  if (c == 'p') return "pillbox_good_15";
  if (c == 'q') return "pillbox_evil15";
  if (c == 'B') return "base_good";
  if (c == 'E') return "base_evil";
  if (c == 'N') return "base_neutral";
  BYTE n[8];
  static const int dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1}, dy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
  for (int i = 0; i < 8; i++) n[i] = terrain(at(x + dx[i], y + dy[i]));
  BYTE t = terrain(c), tile;
  switch (t) {
    case ROAD: tile = screenCalcRoad(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    case BUILDING: tile = screenCalcBuilding(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    case FOREST: tile = screenCalcForest(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    case RIVER: tile = screenCalcRiver(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    case DEEP_SEA: tile = screenCalcDeepSea(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    case BOAT: tile = screenCalcBoat(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    case CRATER: tile = screenCalcCrater(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]); break;
    default: tile = t; break;
  }
  return nameOf(tile);
}

static void blit(unsigned char *img, int iw, const Spr *s, int ox, int oy) {
  for (int y = 0; y < s->h; y++)
    for (int x = 0; x < s->w; x++) {
      const unsigned char *q = &s->p[(y * s->w + x) * 4];
      unsigned char *d = &img[((oy + y) * iw + ox + x) * 3];
      float a = q[3] / 255.0f;
      for (int c = 0; c < 3; c++) d[c] = (unsigned char)(q[c] * a + d[c] * (1 - a) + 0.5f);
    }
}

/* The natural patch: rivers with banks, bends and ends, a sea with its
 * shelf, roads with junctions, a paved block, bridges, a road along and
 * into the water, buildings, forest and the rest. */
static const char *kPatch[] = {
    "...........................................dddddddddd",
    "..fff........r......xxxxxxx...........ww..ddddddddddd",
    ".fffff.......r......x.....x....wwwwwwwww..wdddddddddd",
    ".ffffff..u...r......x.xxx.x....w..........wwdddddddwd",
    "..fffff..u...r......x.x.x.x....w...ss..w..wwwddddddww",
    "...fff.......r..xxxxx.xxx.xxxx.w...sss.w....wdddddwww",
    "..f..f..rrrrrrrrrrrr.........x.w.......w....wwdddwww.",
    "......f.r....r....r..xx...x..x.wwwrwwwww......wwwww..",
    "....f...r.rrrrrr..r..xx..xxx.x....r...........w......",
    "...ff...r.rrrrrr..rrrrrrrrrrrrrrrrrrrrrrrrrrrrwrrrrr.",
    "........r.rrrrrr..r..............r..........rrw....r.",
    ".pq.....r.rrrrrr..r..BEN....c....r...ww....rrwww...r.",
    "........r.........r.....cc.......r..wwww.....wbw...r.",
    "..m.....rnrrrrrrrrr.uhh.ccc......r...ww...........rr.",
    "...........r.......................................r.",
    "....wwwwwwwrwwwwww...ww.w..w.www....rrr...xxxxxxx..r.",
    "....w..........w.w...w..w..w.w.w....rwr...x.x.x.x..r.",
    "....w.rrrrrrr..w.w...w..wwww.w.w....rrr...xxxxxxx..r.",
    "....w.r.....r..w.ww..ww....w.www..........x.x.x.x..r.",
    "....wwrwwwwwrwww..........................xxxxxxx..r.",
    "......r.....r......................................r.",
};

/* screencalc order: above-left, above, above-right, left, right, below-left,
 * below, below-right. Each picture: the piece's terrain in the middle and
 * the neighbours it stands for round it. */
typedef struct Vig { char mid; const char *hood; } Vig;
static const Vig kVigs[] = {
    {'r', "...rr..."}, {'r', ".r....r."}, {'r', "....r.r."}, {'r', "...r..r."}, {'r', ".r.r...."}, {'r', ".r..r..."},
    {'r', "....r.rr"}, {'r', "...r.rr."}, {'r', "rr.r...."}, {'r', ".rr.r..."}, {'r', "rrrrrrrr"}, {'r', ".r.rr.r."},
    {'r', "...rr.r."}, {'r', ".r.r..r."}, {'r', ".r.rr..."}, {'r', ".r..r.r."}, {'r', ".rr.r.rr"}, {'r', "...rrrrr"},
    {'r', "rr.r.rr."}, {'r', "rrrrr..."}, {'r', ".w....r."}, {'r', "...rw..."}, {'r', ".r....w."}, {'r', "...wr..."},
    {'r', ".w.wr.r."}, {'r', ".w.rw.r."}, {'r', ".r.rw.w."}, {'r', ".r.wr.w."}, {'r', ".w.rr.w."}, {'r', ".r.ww.r."},
    {'r', ".w.ww.w."},
    {'w', "........"}, {'w', "....w..."}, {'w', "...w...."}, {'w', "......w."}, {'w', ".w......"}, {'w', "....w.ww"},
    {'w', "...w.ww."}, {'w', ".ww.w..."}, {'w', "ww.w...."}, {'w', "...ww..."}, {'w', ".w....w."}, {'w', ".ww.w.ww"},
    {'w', "wwwww..."}, {'w', "ww.w.ww."}, {'w', "...wwwww"}, {'w', "wwwwwwww"},
    {'d', "dddddddd"}, {'d', "wwwwdwdd"}, {'d', "wwwdwddw"}, {'d', "wddwdwww"}, {'d', "ddwdwwww"}, {'d', "dddwdddd"},
    {'d', "ddddddwd"}, {'d', "dwdddddd"}, {'d', "ddddwddd"},
    {'f', "ffffffff"}, {'f', "....f.f."}, {'f', "...f..f."}, {'f', ".f.f...."}, {'f', ".f..f..."}, {'f', ".f......"},
    {'f', "......f."}, {'f', "...f...."}, {'f', "....f..."}, {'f', "........"},
    {'b', "wwwww..."}, {'b', "...wwwww"}, {'b', "www.wwww"}, {'b', "wwww.www"}, {'b', "www.ww.."}, {'b', "....wwww"},
    {'b', "...w.www"}, {'b', "wwww.w.."},
    {'c', "........"}, {'c', ".c......"}, {'c', "......c."}, {'c', "...c...."}, {'c', "....c..."}, {'c', ".c.c...."},
    {'c', ".c..c..."}, {'c', "...c..c."}, {'c', "....c.c."}, {'c', "...cc..."}, {'c', ".c....c."}, {'c', "...ccccc"},
    {'c', "ccccc..."}, {'c', ".cc.c.cc"}, {'c', "cc.c.cc."}, {'c', "cccccccc"},
};

static int mapFromVigs(int row0) {
  int nv = (int)(sizeof kVigs / sizeof kVigs[0]), cols = 10, buildings = 47;
  /* buildings: every one of the 256 neighbourhoods that gives a new shape */
  static char seen[256];
  int bmask[64], nb = 0;
  for (int m = 0; m < 256; m++) {
    int canon = m & 0x5a;
    if ((m & 1) && (m & 2) && (m & 8)) canon |= 1;
    if ((m & 4) && (m & 2) && (m & 16)) canon |= 4;
    if ((m & 32) && (m & 64) && (m & 8)) canon |= 32;
    if ((m & 128) && (m & 64) && (m & 16)) canon |= 128;
    if (!seen[canon]) { seen[canon] = 1; bmask[nb++] = canon; }
  }
  if (nb != buildings) fprintf(stderr, "tile_test: %d building shapes, not 47\n", nb);
  int total = nv + nb, rows = (total + cols - 1) / cols;
  for (int k = 0; k < total; k++) {
    int cx = (k % cols) * 4 + 1, cy = row0 + (k / cols) * 4 + 1;
    char mid, hd[9];
    if (k < nv) {
      mid = kVigs[k].mid;
      snprintf(hd, sizeof hd, "%-8s", kVigs[k].hood);
      for (int i = 0; i < 8; i++) if (hd[i] == ' ') hd[i] = mid;
    } else {
      mid = 'x';
      for (int i = 0; i < 8; i++) hd[i] = (bmask[k - nv] >> i & 1) ? 'x' : '.';
    }
    static const int dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1}, dy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    gMap[cy + 1][cx + 1] = mid;
    for (int i = 0; i < 8; i++) gMap[cy + 1 + dy[i]][cx + 1 + dx[i]] = hd[i];
  }
  return row0 + rows * 4 + 1;
}

int main(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: tile_test <skin folder> <density> <out.png> [map.txt]\n");
    return 2;
  }
  gSkin = argv[1];
  gDensity = atoi(argv[2]);
  gPx = 16 * gDensity;
  memset(gMap, '.', sizeof gMap);
  for (int y = 0; y < MAXH; y++) gMap[y][MAXW] = 0;
  if (argc > 4) {
    FILE *f = fopen(argv[4], "r");
    char line[256];
    while (f && gH < MAXH && fgets(line, sizeof line, f)) {
      int n = (int)strcspn(line, "\r\n");
      if (n > MAXW) n = MAXW;
      memcpy(gMap[gH], line, (size_t)n);
      if (n > gW) gW = n;
      gH++;
    }
    if (f) fclose(f);
  } else {
    int rows = (int)(sizeof kPatch / sizeof kPatch[0]);
    for (int y = 0; y < rows; y++) {
      memcpy(gMap[y + 1], kPatch[y], strlen(kPatch[y]));
      if ((int)strlen(kPatch[y]) + 1 > gW) gW = (int)strlen(kPatch[y]) + 1;
    }
    gH = mapFromVigs(rows + 2);
    if (gW < 41) gW = 41;
  }
  int iw = gW * gPx, ih = gH * gPx;
  unsigned char *img = calloc((size_t)iw * ih * 3, 1);
  for (int y = 0; y < gH; y++)
    for (int x = 0; x < gW; x++) {
      char c = at(x, y);
      blit(img, iw, sprite(pieceAt(x, y)), x * gPx, y * gPx);
      if (c == 'm' || c == 'n') blit(img, iw, sprite("mine"), x * gPx, y * gPx);
    }
  stbi_write_png(argv[3], iw, ih, 3, img, iw * 3);
  printf("tile_test: %dx%d squares, %d pieces used;", gW, gH, gSprN);
  int missing = 0;
  for (int i = 0; i < NNAMES; i++)
    if (!gUsed[i]) { printf(" not used: %s", kNames[i].name); missing++; }
  printf("%s\n", missing ? "" : " every piece used");
  return 0;
}
