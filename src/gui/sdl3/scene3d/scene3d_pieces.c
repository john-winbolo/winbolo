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
 *Name:          Scene3D Pieces
 *Filename:      scene3d_pieces.c
 *Purpose:
 *  See scene3d_pieces.h. What each piece stands in for,
 *  and where the ground builder puts it:
 *    facade_bay      a side of a building over open ground,
 *                    with no door; in the plain look every
 *                    side (it has no doors)
 *    facade_door     a side of a building with a door
 *    corner_outer    the corner of a building where both
 *                    sides are open; nothing built-in
 *    corner_inner    the corner where both sides join on to
 *                    building but the square across the
 *                    corner is not; nothing built-in
 *    roof_flat_mid   a flat roof's surface over the square
 *    parapet_side    a parapet along one side of a flat roof
 *    parapet_corner  a parapet's corner
 *    roof_prop       what stands on a flat roof square that
 *                    has something on it
 *    roof_pitch_mid  a pitched roof over the square, its
 *                    ridge east to west, without its gables
 *    roof_gable      the gable at the north end of a ridge
 *                    that runs north to south
 *    roof_chimney    a chimney, on a roof whose ridge runs
 *                    east to west
 *    wall_post, wall_end, wall_straight, wall_corner,
 *    wall_t, wall_cross
 *                    a square of a wall by the sides it
 *                    joins on to building: none; the south;
 *                    east and west; south and east; east,
 *                    west and south; all four
 *    wall_breach     a half building in the line of a wall,
 *                    the wall east to west; its ends are
 *                    _rim points
 *    wreck_floor     a half building's floor
 *    wreck_wall      its broken wall along an open side;
 *                    its ends are _rim points
 *    wreck_inside    what lies inside it; in the plain look
 *                    its four stumps
 *    spill_strip     broken brick spilled out past an open
 *                    side of a wreck or at the foot of a
 *                    breached wall's face, drawn squeezed
 *                    into the strip it lies in, its north
 *                    edge the strip's far one
 *    rubble_heap     a rubble square
 *    rubble_wall     a rubble square in the line of a wall,
 *                    the wall east to west
 *    parapet_hip_w, parapet_hip_e
 *                    parapet_side where the side at its west
 *                    (east) end is open too, an outside
 *                    corner: so the slope can be hipped
 *                    there; parapet_side where not given
 *    shot_wall       a half building, the whole square, in
 *                    place of all the pieces above for it
 *                    (wall_breach, wreck_floor, wreck_wall,
 *                    wreck_inside, spill_strip); never turned,
 *                    so an image over it keeps its north
 *                    to the north as the 2D tile does
 *    river_end1 to river_end4, river_surround, river_side1,
 *    river_side2, river_oneside1 to river_oneside4,
 *    river_corn1 to river_corn4
 *                    the land in the edge of the river tile of
 *                    that name, the whole square, its top at
 *                    the land's height and below 0 reaching
 *                    down to the bed; only with WaterTile On,
 *                    never turned
 *  and the ground cover's, each standing in for one of the
 *  small things the ground builder scatters (scene3d_ground.c,
 *  coverBuild has what each is built as).
 *********************************************************/

#include "scene3d_pieces.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const struct {
  const char *name;
  int         colour;
  bool        lies;
} kPieces[SCENE3D_PIECES] = {
#define PIECE_ROW(key, name, colour, lies) \
  { name, SCENE3D_PIECE_##colour, lies },
  SCENE3D_PIECE_LIST(PIECE_ROW)
#undef PIECE_ROW
#define COVER_ROW(key, name, word, grounds) \
  { name, SCENE3D_PIECE_CLASS_RISE, false },
  SCENE3D_COVER_LIST(COVER_ROW)
#undef COVER_ROW
};

static const char *const kClassWords[SCENE3D_PIECE_CLASSES] = {
  "team",
#define CLASS_WORD(key, word) word,
  SCENE3D_PIECE_CLASS_LIST(CLASS_WORD)
#undef CLASS_WORD
};

static const char *const kChoiceWords[SCENE3D_PIECE_CHOICES] = {
#define CHOICE_WORD(key, word) word,
  SCENE3D_PIECE_CHOICE_LIST(CHOICE_WORD)
#undef CHOICE_WORD
};

static const struct {
  const char *word;
  int         part;
} kWeathers[SCENE3D_PIECE_WEATHERS] = {
  { NULL, 0 },
#define WEATHER_ROW(key, word, part) { word, part },
  SCENE3D_PIECE_WEATHER_LIST(WEATHER_ROW)
#undef WEATHER_ROW
};

const char *scene3dPieceWeatherName(int weather) {
  if (weather <= 0 || weather >= SCENE3D_PIECE_WEATHERS) return NULL;
  return kWeathers[weather].word;
}

int scene3dPieceWeatherPart(int weather) {
  if (weather <= 0 || weather >= SCENE3D_PIECE_WEATHERS) return 0;
  return kWeathers[weather].part;
}

bool scene3dPieceIsCover(int piece) {
  return piece >= SCENE3D_PIECE_BUILDINGS && piece < SCENE3D_PIECES;
}

int scene3dPieceCoverKind(int piece) {
  return scene3dPieceIsCover(piece) ? piece - SCENE3D_PIECE_BUILDINGS : -1;
}

int scene3dPieceWeatherOf(int piece, int colourClass) {
  bool wall = piece >= SCENE3D_PIECE_WALL_POST &&
              piece <= SCENE3D_PIECE_WALL_CROSS;
  if (piece >= SCENE3D_PIECE_WRECK_FLOOR || piece < 0) {
    /* Wrecks, spill and rubble: as they are. */
    return SCENE3D_PIECE_WEATHER_NONE;
  }
  if (colourClass == SCENE3D_PIECE_CLASS_TEAM) {
    colourClass = scene3dPieceColour(piece);
  }
  switch (colourClass) {
    case SCENE3D_PIECE_CLASS_WALL:
    case SCENE3D_PIECE_CLASS_FOOT:
      return piece == SCENE3D_PIECE_WALL_BREACH ? SCENE3D_PIECE_WEATHER_BREACH
             : wall                             ? SCENE3D_PIECE_WEATHER_FORT
                                                : SCENE3D_PIECE_WEATHER_WALL;
    case SCENE3D_PIECE_CLASS_STONE:
      return piece == SCENE3D_PIECE_PARAPET_SIDE ||
                     piece == SCENE3D_PIECE_PARAPET_CORNER
                 ? SCENE3D_PIECE_WEATHER_TOP
                 : SCENE3D_PIECE_WEATHER_STONE;
    case SCENE3D_PIECE_CLASS_ROOF:
      return piece == SCENE3D_PIECE_ROOF_PITCH_MID ? SCENE3D_PIECE_WEATHER_TILES
                                                   : SCENE3D_PIECE_WEATHER_ROOF;
    case SCENE3D_PIECE_CLASS_GLASS:
      return SCENE3D_PIECE_WEATHER_GLASS;
    case SCENE3D_PIECE_CLASS_DOOR:
      return SCENE3D_PIECE_WEATHER_DOOR;
    default:
      return SCENE3D_PIECE_WEATHER_NONE;
  }
}

int scene3dPieceClassOfWord(const char *word, size_t len) {
  int c;
  if (word == NULL) return -1;
  for (c = 0; c < SCENE3D_PIECE_CLASSES; c++) {
    if (strlen(kClassWords[c]) == len && strncmp(word, kClassWords[c], len) == 0) {
      return c;
    }
  }
  return -1;
}

const char *scene3dPieceClassName(int colourClass) {
  if (colourClass < 0 || colourClass >= SCENE3D_PIECE_CLASSES) return NULL;
  return kClassWords[colourClass];
}

const char *scene3dPieceChoiceName(int at) {
  if (at < 0 || at >= SCENE3D_PIECE_CHOICES) return NULL;
  return kChoiceWords[at];
}

bool scene3dPieceShows(uint32_t ifMask, uint32_t notMask, uint32_t choices) {
  return (ifMask & ~choices) == 0u && (notMask & choices) == 0u;
}

/* Whether name, n chars long, ends in "_" prefix word; if so, n less them. */
static bool endsWith(const char *name, size_t *n, const char *prefix,
                     const char *word) {
  size_t p = strlen(prefix), w = strlen(word);
  if (*n < p + w + 1) return false;
  if (name[*n - p - w - 1] != '_' ||
      strncmp(name + *n - p - w, prefix, p) != 0 ||
      strncmp(name + *n - w, word, w) != 0) {
    return false;
  }
  *n -= p + w + 1;
  return true;
}

void scene3dPiecePartWords(char *name, Scene3dPiecePart *part) {
  size_t n;
  bool more = true;
  if (name == NULL || part == NULL) return;
  part->rim = false;
  part->parapet = false;
  part->smoke = false;
  part->ifMask = part->notMask = 0u;
  part->weather = SCENE3D_PIECE_WEATHER_UNNAMED;
  n = strlen(name);
  /* Word by word off the end, in any order. */
  while (more) {
    int c;
    more = false;
    if (endsWith(name, &n, "", "rim")) {
      part->rim = more = true;
      continue;
    }
    if (endsWith(name, &n, "", "parapet")) {
      part->parapet = more = true;
      continue;
    }
    if (endsWith(name, &n, "", "smoke")) {
      part->smoke = more = true;
      continue;
    }
    for (c = 1; c < SCENE3D_PIECE_WEATHERS && !more; c++) {
      if (endsWith(name, &n, "weather_", kWeathers[c].word)) {
        part->weather = c;
        more = true;
      }
    }
    for (c = 0; c < SCENE3D_PIECE_CHOICES && !more; c++) {
      if (endsWith(name, &n, "if_", kChoiceWords[c])) {
        part->ifMask |= 1u << c;
        more = true;
      } else if (endsWith(name, &n, "not_", kChoiceWords[c])) {
        part->notMask |= 1u << c;
        more = true;
      }
    }
  }
  name[n] = '\0';
}

const char *scene3dPieceName(int piece) {
  if (piece < 0 || piece >= SCENE3D_PIECES) return NULL;
  return kPieces[piece].name;
}

int scene3dPieceColour(int piece) {
  if (piece < 0 || piece >= SCENE3D_PIECES) return SCENE3D_PIECE_BRICK;
  return kPieces[piece].colour;
}

bool scene3dPieceLies(int piece) {
  return piece >= 0 && piece < SCENE3D_PIECES && kPieces[piece].lies;
}

bool scene3dPieceFile(int piece, int variant, char *out, int size) {
  int n;
  if (out == NULL || size <= 0) return false;
  out[0] = '\0';
  if (piece < 0 || piece >= SCENE3D_PIECES || variant < 0 ||
      variant >= SCENE3D_PIECE_VARIANTS) {
    return false;
  }
  {
    const char *kind = scene3dPieceIsCover(piece) ? "cover" : "build";
    if (variant == 0) {
      n = snprintf(out, (size_t)size, "3d/%s_%s.glb", kind,
                   kPieces[piece].name);
    } else {
      n = snprintf(out, (size_t)size, "3d/%s_%s_%d.glb", kind,
                   kPieces[piece].name, variant + 1);
    }
  }
  return n > 0 && n < size;
}

/* How far past its square a piece may reach each way, and how far down and
   up it may go. */
#define PIECE_SLACK 0.08f
#define PIECE_LOW   (-1.0f)
#define PIECE_HIGH  2.0f

/* A ground cover piece: within SCENE3D_COVER_REACH of its foot each way,
   from a little under the ground to SCENE3D_COVER_TALLEST. */
#define COVER_LOW (-0.10f)

static bool coverSizeCheck(const Scene3dMesh *m, const char **reason) {
  uint32_t i;
  for (i = 0; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2])) {
      *reason = "the model is not finite";
      return false;
    }
    if (fabsf(p[0]) > SCENE3D_COVER_REACH || fabsf(p[2]) > SCENE3D_COVER_REACH) {
      *reason = "it reaches further from its foot than ground cover may";
      return false;
    }
    if (p[1] < COVER_LOW || p[1] > SCENE3D_COVER_TALLEST) {
      *reason = "it stands taller, or goes further down, than ground cover may";
      return false;
    }
  }
  return true;
}

uint32_t scene3dPieceTrisMax(int piece) {
  return scene3dPieceIsCover(piece) ? SCENE3D_COVER_PIECE_TRIS_MAX
                                    : SCENE3D_PIECE_TRIS_MAX;
}

bool scene3dPieceSizeCheck(const Scene3dMesh *m, const char **reason) {
  return scene3dPieceSizeCheckOf(-1, m, reason);
}

bool scene3dPieceSizeCheckOf(int piece, const Scene3dMesh *m,
                             const char **reason) {
  const char *unused;
  float zLow = piece == SCENE3D_PIECE_SPILL_STRIP ? -1.0f : -PIECE_SLACK;
  float zHigh = piece == SCENE3D_PIECE_SPILL_STRIP ? 2.0f : 1.0f + PIECE_SLACK;
  uint32_t i;
  if (reason == NULL) reason = &unused;
  *reason = NULL;
  if (m == NULL || m->vertCount == 0 || m->indexCount == 0) {
    *reason = "the model is empty";
    return false;
  }
  if (m->indexCount / 3u > scene3dPieceTrisMax(piece)) {
    *reason = scene3dPieceIsCover(piece)
                  ? "it has more triangles than a ground cover piece may"
                  : "it has more triangles than a building piece may";
    return false;
  }
  if (scene3dPieceIsCover(piece)) return coverSizeCheck(m, reason);
  for (i = 0; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2])) {
      *reason = "the model is not finite";
      return false;
    }
    if (p[0] < -PIECE_SLACK || p[0] > 1.0f + PIECE_SLACK) {
      *reason = "it reaches past its square to the east or west";
      return false;
    }
    if (p[2] < zLow || p[2] > zHigh) {
      *reason = "it reaches past its square to the north or south";
      return false;
    }
    if (p[1] < PIECE_LOW || p[1] > PIECE_HIGH) {
      *reason = "it reaches further down or up than a piece may";
      return false;
    }
  }
  return true;
}

bool scene3dPieceSetAny(const Scene3dPieceSet *set) {
  int i;
  if (set == NULL) return false;
  for (i = 0; i < SCENE3D_PIECES; i++) {
    if (set->variants[i] != 0) return true;
  }
  return false;
}

void scene3dBuildingsBuiltIn(Scene3dBuildings *out) {
  if (out == NULL) return;
  memset(out, 0, sizeof(*out));
  out->lotSizeMin = SCENE3D_BUILD_LOT_SIZE_MIN;
  out->lotSizeMax = SCENE3D_BUILD_LOT_SIZE_MAX;
  out->lotSplit = SCENE3D_BUILD_SPLIT;
  out->flatRoofs = SCENE3D_BUILD_FLAT_ROOFS;
  out->tankRoofs = SCENE3D_BUILD_TANK_ROOFS;
  out->pitchedRoofs = SCENE3D_BUILD_PITCHED_ROOFS;
  out->hutRoofs = SCENE3D_BUILD_HUT_ROOFS;
  out->wallRun = SCENE3D_BUILD_WALL_RUN;
  out->storeys = SCENE3D_BUILD_STOREYS;
  out->doors = SCENE3D_BUILD_DOORS;
  out->chimneys = SCENE3D_BUILD_CHIMNEYS;
  out->roofProps = SCENE3D_BUILD_PROPS;
  out->rubbleSpill = SCENE3D_BUILD_SPILL;
  out->rubbleAmount = SCENE3D_BUILD_AMOUNT;
  out->pieceWeathering = SCENE3D_BUILD_WEATHER;
  out->pieceWeatheringAmount = SCENE3D_BUILD_WEATHERING;
  out->chimneySmoke = SCENE3D_BUILD_SMOKE;
  out->roofRim = SCENE3D_BUILD_RIM;
  out->roofTones = SCENE3D_BUILD_TONES;
}

const Scene3dBuildings kScene3dBuildingsBuiltIn = {
  SCENE3D_BUILD_LOT_SIZE_MIN, SCENE3D_BUILD_LOT_SIZE_MAX, SCENE3D_BUILD_SPLIT,
  SCENE3D_BUILD_FLAT_ROOFS,   SCENE3D_BUILD_TANK_ROOFS,
  SCENE3D_BUILD_PITCHED_ROOFS, SCENE3D_BUILD_HUT_ROOFS,
  SCENE3D_BUILD_WALL_RUN,     SCENE3D_BUILD_STOREYS,  SCENE3D_BUILD_DOORS,
  SCENE3D_BUILD_CHIMNEYS,     SCENE3D_BUILD_PROPS,    SCENE3D_BUILD_SPILL,
  SCENE3D_BUILD_AMOUNT,       SCENE3D_BUILD_WEATHER,  SCENE3D_BUILD_WEATHERING,
  SCENE3D_BUILD_SMOKE,        SCENE3D_BUILD_RIM,      SCENE3D_BUILD_TONES
};

bool scene3dBuildingsIsBuiltIn(const Scene3dBuildings *b) {
  Scene3dBuildings builtIn;
  if (b == NULL) return true;
  scene3dBuildingsBuiltIn(&builtIn);
  return memcmp(b, &builtIn, sizeof(builtIn)) == 0;
}

static void holdInt(int32_t *v, int lo, int hi) {
  if (*v < lo) *v = lo;
  if (*v > hi) *v = hi;
}

static void holdFloat(float *v, float lo, float hi) {
  if (!(*v >= lo)) *v = lo;
  if (*v > hi) *v = hi;
}

void scene3dBuildingsHold(Scene3dBuildings *b) {
  if (b == NULL) return;
  holdInt(&b->lotSizeMax, SCENE3D_BUILD_LOT_MIN, SCENE3D_BUILD_LOT_MAX);
  holdInt(&b->lotSizeMin, SCENE3D_BUILD_LOT_MIN, b->lotSizeMax);
  holdInt(&b->lotSplit, SCENE3D_BUILD_SPLIT_MIN, SCENE3D_BUILD_SPLIT_MAX);
  holdInt(&b->flatRoofs, SCENE3D_BUILD_SHARE_MIN, SCENE3D_BUILD_SHARE_MAX);
  holdInt(&b->tankRoofs, SCENE3D_BUILD_SHARE_MIN, SCENE3D_BUILD_SHARE_MAX);
  holdInt(&b->pitchedRoofs, SCENE3D_BUILD_SHARE_MIN, SCENE3D_BUILD_SHARE_MAX);
  holdInt(&b->hutRoofs, SCENE3D_BUILD_SHARE_MIN, SCENE3D_BUILD_SHARE_MAX);
  holdInt(&b->wallRun, SCENE3D_BUILD_WALL_RUN_MIN, SCENE3D_BUILD_WALL_RUN_MAX);
  holdInt(&b->storeys, SCENE3D_BUILD_STOREYS_MIN, SCENE3D_BUILD_STOREYS_MAX);
  holdInt(&b->doors, SCENE3D_BUILD_ODDS_MIN, SCENE3D_BUILD_ODDS_MAX);
  holdInt(&b->chimneys, SCENE3D_BUILD_ODDS_MIN, SCENE3D_BUILD_ODDS_MAX);
  holdInt(&b->roofProps, SCENE3D_BUILD_PROPS_MIN, SCENE3D_BUILD_PROPS_MAX);
  holdFloat(&b->rubbleSpill, SCENE3D_BUILD_SPILL_MIN, SCENE3D_BUILD_SPILL_MAX);
  holdFloat(&b->rubbleAmount, SCENE3D_BUILD_AMOUNT_MIN,
            SCENE3D_BUILD_AMOUNT_MAX);
  holdInt(&b->pieceWeathering, SCENE3D_BUILD_WEATHER_MIN,
          SCENE3D_BUILD_WEATHER_MAX);
  holdFloat(&b->pieceWeatheringAmount, SCENE3D_BUILD_WEATHERING_MIN,
            SCENE3D_BUILD_WEATHERING_MAX);
  holdFloat(&b->chimneySmoke, SCENE3D_BUILD_SMOKE_MIN, SCENE3D_BUILD_SMOKE_MAX);
  holdFloat(&b->roofRim, SCENE3D_BUILD_RIM_MIN, SCENE3D_BUILD_RIM_MAX);
  holdFloat(&b->roofTones, SCENE3D_BUILD_TONES_MIN, SCENE3D_BUILD_TONES_MAX);
}

/* ---- ground cover ---- */

static const struct {
  const char *word;
  uint32_t    grounds;
} kCover[SCENE3D_COVERS] = {
#define COVER_KIND(key, name, word, grounds) { word, grounds },
  SCENE3D_COVER_LIST(COVER_KIND)
#undef COVER_KIND
};

/* Per kind, in SCENE3D_COVER_LIST's order: how many stand on a square of
   ground given by a skin, and the size its piece is made at. */
static const float kCoverRate[SCENE3D_COVERS] = {
  1.5f, 0.6f, 0.7f, 0.4f, 0.25f, 0.6f, 0.5f, 0.3f,
  1.0f, 2.5f, 1.0f, 0.5f, 0.12f, 0.4f, 4.0f
};
static const float kCoverNominal[SCENE3D_COVERS] = {
  0.145f, 0.0775f, 0.075f, 0.235f, 0.065f, 0.075f, 0.0455f, 0.07f,
  0.085f, 0.20f,   0.08f,  0.09f,  0.18f,  0.08f,  0.0345f
};

static const char *const kCoverGroundWords[SCENE3D_COVER_GROUNDS] = {
#define COVER_GROUND_WORD(key, word) word,
  SCENE3D_COVER_GROUND_LIST(COVER_GROUND_WORD)
#undef COVER_GROUND_WORD
};

const char *scene3dCoverWord(int kind) {
  if (kind < 0 || kind >= SCENE3D_COVERS) return NULL;
  return kCover[kind].word;
}

const char *scene3dCoverGroundWord(int ground) {
  if (ground < 0 || ground >= SCENE3D_COVER_GROUNDS) return NULL;
  return kCoverGroundWords[ground];
}

uint32_t scene3dCoverGroundsBuiltIn(int kind) {
  if (kind < 0 || kind >= SCENE3D_COVERS) return 0u;
  return kCover[kind].grounds;
}

float scene3dCoverRate(int kind) {
  if (kind < 0 || kind >= SCENE3D_COVERS) return 0.0f;
  return kCoverRate[kind];
}

float scene3dCoverNominal(int kind) {
  if (kind < 0 || kind >= SCENE3D_COVERS) return 1.0f;
  return kCoverNominal[kind];
}

const Scene3dCover kScene3dCoverBuiltIn = { {
#define COVER_BUILT_IN(key, name, word, grounds) { 1.0f, 1.0f, 1.0f, grounds },
  SCENE3D_COVER_LIST(COVER_BUILT_IN)
#undef COVER_BUILT_IN
} };

void scene3dCoverBuiltIn(Scene3dCover *out) {
  int k;
  if (out == NULL) return;
  memset(out, 0, sizeof(*out));
  for (k = 0; k < SCENE3D_COVERS; k++) {
    out->kind[k].density = 1.0f;
    out->kind[k].size = 1.0f;
    out->kind[k].spread = 1.0f;
    out->kind[k].grounds = kCover[k].grounds;
  }
}

bool scene3dCoverIsBuiltIn(const Scene3dCover *c) {
  Scene3dCover builtIn;
  if (c == NULL) return true;
  scene3dCoverBuiltIn(&builtIn);
  return memcmp(c, &builtIn, sizeof(builtIn)) == 0;
}

void scene3dCoverHold(Scene3dCover *c) {
  int k;
  if (c == NULL) return;
  for (k = 0; k < SCENE3D_COVERS; k++) {
    Scene3dCoverRule *r = &c->kind[k];
    holdFloat(&r->density, SCENE3D_COVER_DENSITY_MIN, SCENE3D_COVER_DENSITY_MAX);
    holdFloat(&r->size, SCENE3D_COVER_SIZE_MIN, SCENE3D_COVER_SIZE_MAX);
    holdFloat(&r->spread, SCENE3D_COVER_SPREAD_MIN, SCENE3D_COVER_SPREAD_MAX);
    r->grounds &= (1u << SCENE3D_COVER_GROUNDS) - 1u;
  }
}
