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
 *Name:          Scene3D Look
 *Filename:      scene3d_look.c
 *Purpose:
 *  See scene3d_look.h.
 *********************************************************/

#include "scene3d_look.h"

#include "scene3d_detail.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "platform_types.h"   /* BOLO_STATIC_ASSERT */
#include "scene3d_palette.h"
#include "skin_scene3d.h"

/* ---- the palette ---- */

/* Each list has an entry for every number it counts, in its order. */
#define PALETTE_COUNT_COLOUR(key, name, value) +1
#define PALETTE_COUNT_NUMBER(key, name, count, value) +(count)
BOLO_STATIC_ASSERT(0 SCENE3D_PALETTE_COLOUR_LIST(PALETTE_COUNT_COLOUR) ==
                       SCENE3D_PAL_COLOURS,
                   scene3d_palette_colours_listed);
BOLO_STATIC_ASSERT(0 SCENE3D_PALETTE_NUMBER_LIST(PALETTE_COUNT_NUMBER) ==
                       SCENE3D_PAL_NUMBERS,
                   scene3d_palette_numbers_listed);
#undef PALETTE_COUNT_COLOUR
#undef PALETTE_COUNT_NUMBER

#define PALETTE_COLOUR(key, name, value) [SCENE3D_PALI_##key] = {value},
#define PALETTE_NUMBER(key, name, count, value)
#define PALETTE_NUMBER_ONE(key, value) [SCENE3D_PALN_##key] = value,
const Scene3dPalette kScene3dPaletteBuiltIn = {
  .colour = {SCENE3D_PALETTE_COLOUR_LIST(PALETTE_COLOUR)},
  .number = {
    PALETTE_NUMBER_ONE(CEILING, SCENE3D_PAL_CEILING)
    PALETTE_NUMBER_ONE(VALUE_TOP, SCENE3D_PAL_VALUE_TOP)
    PALETTE_NUMBER_ONE(VALUE_FLOOR, SCENE3D_PAL_VALUE_FLOOR)
    PALETTE_NUMBER_ONE(GREEN_TOP, SCENE3D_PAL_GREEN_TOP)
    PALETTE_NUMBER_ONE(GREEN_KEEP, SCENE3D_PAL_GREEN_KEEP)
    PALETTE_NUMBER_ONE(WATER_SKY, SCENE3D_PAL_WATER_SKY)
    PALETTE_NUMBER_ONE(WATER_SKY_COLOUR, SCENE3D_PAL_WATER_SKY_COLOUR)
    PALETTE_NUMBER_ONE(WATER_GLINT, SCENE3D_PAL_WATER_GLINT)
    PALETTE_NUMBER_ONE(FINISH_ROUGH, SCENE3D_FINISH_ROUGH)
    PALETTE_NUMBER_ONE(FINISH_METAL, SCENE3D_FINISH_METAL)
    PALETTE_NUMBER_ONE(FINISH_SHINE, SCENE3D_FINISH_SHINE)
    PALETTE_NUMBER_ONE(FINISH_WET, SCENE3D_FINISH_WET)
    PALETTE_NUMBER_ONE(DUST_MODEL, SCENE3D_DUST_MODEL)
    PALETTE_NUMBER_ONE(DUST_MODEL_HIGH, SCENE3D_DUST_MODEL_HIGH)
    PALETTE_NUMBER_ONE(DUST_WALL, SCENE3D_DUST_WALL)
    PALETTE_NUMBER_ONE(DUST_WALL_HIGH, SCENE3D_DUST_WALL_HIGH)
    PALETTE_NUMBER_ONE(DUST_SPARE, SCENE3D_DUST_SPARE)
    PALETTE_NUMBER_ONE(LIGHT_SHADOW, SCENE3D_LIGHT_SHADOW)
    PALETTE_NUMBER_ONE(SKY_COLOUR, SCENE3D_PAL_SKY_COLOUR)
    PALETTE_NUMBER_ONE(GRADE_COLOUR, SCENE3D_GRADE_COLOUR)
    [SCENE3D_PALN_LIGHT_KEY] = SCENE3D_LIGHT_KEY,
    [SCENE3D_PALN_LIGHT_FILL] = SCENE3D_LIGHT_FILL,
    PALETTE_NUMBER_ONE(WATER_CAPS, SCENE3D_PAL_WATER_CAPS)
  },
};
#undef PALETTE_COLOUR
#undef PALETTE_NUMBER
#undef PALETTE_NUMBER_ONE

void scene3dPaletteBuiltIn(Scene3dPalette *out) {
  if (out == NULL) return;
  memset(out, 0, sizeof *out);
  memcpy(out->colour, kScene3dPaletteBuiltIn.colour, sizeof out->colour);
  memcpy(out->number, kScene3dPaletteBuiltIn.number, sizeof out->number);
}

bool scene3dPaletteIsBuiltIn(const Scene3dPalette *p) {
  Scene3dPalette builtIn;
  if (p == NULL) return true;
  scene3dPaletteBuiltIn(&builtIn);
  return memcmp(p, &builtIn, sizeof builtIn) == 0;
}

/* Where each of a skin's ground colours lands in the ground builder's. */
static const struct {
  size_t skin;
  size_t ground;
} kGroundKeys[] = {
  { offsetof(SkinScene3d, grass),       offsetof(Scene3dGroundColours, grass) },
  { offsetof(SkinScene3d, swamp),       offsetof(Scene3dGroundColours, swamp) },
  { offsetof(SkinScene3d, rubble),      offsetof(Scene3dGroundColours, rubble) },
  { offsetof(SkinScene3d, crater),      offsetof(Scene3dGroundColours, crater) },
  { offsetof(SkinScene3d, craterFloor),
    offsetof(Scene3dGroundColours, craterFloor) },
  { offsetof(SkinScene3d, craterRim),   offsetof(Scene3dGroundColours, craterRim) },
  { offsetof(SkinScene3d, road),        offsetof(Scene3dGroundColours, road) },
  { offsetof(SkinScene3d, roadLines),   offsetof(Scene3dGroundColours, roadLines) },
  { offsetof(SkinScene3d, paving),      offsetof(Scene3dGroundColours, paving) },
  { offsetof(SkinScene3d, kerb),        offsetof(Scene3dGroundColours, kerb) },
  { offsetof(SkinScene3d, basePad),     offsetof(Scene3dGroundColours, basePad) },
  { offsetof(SkinScene3d, forestFloor),
    offsetof(Scene3dGroundColours, forestFloor) },
  { offsetof(SkinScene3d, forestShade),
    offsetof(Scene3dGroundColours, forestShade) },
  { offsetof(SkinScene3d, rock),        offsetof(Scene3dGroundColours, rock) },
  { offsetof(SkinScene3d, rockFoot),    offsetof(Scene3dGroundColours, rockFoot) },
  { offsetof(SkinScene3d, earth),       offsetof(Scene3dGroundColours, earth) },
  { offsetof(SkinScene3d, river),       offsetof(Scene3dGroundColours, river) },
  { offsetof(SkinScene3d, deepSea),     offsetof(Scene3dGroundColours, deepSea) },
  { offsetof(SkinScene3d, shore),       offsetof(Scene3dGroundColours, shore) },
  { offsetof(SkinScene3d, riverBed),    offsetof(Scene3dGroundColours, riverBed) },
  { offsetof(SkinScene3d, seaBed),      offsetof(Scene3dGroundColours, seaBed) },
  { offsetof(SkinScene3d, seaDots),     offsetof(Scene3dGroundColours, seaDots) },
  { offsetof(SkinScene3d, wall),        offsetof(Scene3dGroundColours, wall) },
  { offsetof(SkinScene3d, wallFoot),    offsetof(Scene3dGroundColours, wallFoot) },
  { offsetof(SkinScene3d, wallTop),     offsetof(Scene3dGroundColours, wallTop) },
  { offsetof(SkinScene3d, roof),        offsetof(Scene3dGroundColours, roof) },
  { offsetof(SkinScene3d, halfWall),    offsetof(Scene3dGroundColours, halfWall) },
  { offsetof(SkinScene3d, halfWallTop),
    offsetof(Scene3dGroundColours, halfWallTop) },
  { offsetof(SkinScene3d, bridgeEdge),  offsetof(Scene3dGroundColours, bridgeEdge) },
  { offsetof(SkinScene3d, bridgeRail),  offsetof(Scene3dGroundColours, bridgeRail) },
  { offsetof(SkinScene3d, bridgePier),  offsetof(Scene3dGroundColours, bridgePier) },
  { offsetof(SkinScene3d, unseen),      offsetof(Scene3dGroundColours, unseen) },
  { offsetof(SkinScene3d, remembered),  offsetof(Scene3dGroundColours, remembered) },
};

/* Every ground colour has its key: one added to Scene3dGroundColours with no
   row above would never be settable. The colours come first; the struct
   ends with what is not a colour (roadTile onwards), set from its own keys
   in scene3dLookFromSkin. */
BOLO_STATIC_ASSERT(sizeof(kGroundKeys) / sizeof(kGroundKeys[0]) ==
                       offsetof(Scene3dGroundColours, roadTile) / 3,
                   scene3d_look_ground_keys_cover_every_colour);

/* One material in the skin's section for each slot. */
BOLO_STATIC_ASSERT(sizeof(((SkinScene3d *)0)->material) /
                           sizeof(((SkinScene3d *)0)->material[0]) ==
                       SCENE3D_MATSLOTS,
                   scene3d_look_a_material_for_every_slot);

/* One repeat in the skin's section for each surface, in its order. */
BOLO_STATIC_ASSERT(SKIN_SCENE3D_REPEATS == SCENE3D_SURFACE_COUNT,
                   scene3d_look_a_repeat_for_every_surface);

/* A skin's colour, 0xRRGGBB, as 0..1. False for none. */
static bool colourOf(int32_t rgb, float out[3]) {
  if (rgb == SKIN_COLOUR_NONE) return false;
  out[0] = (float)((rgb >> 16) & 0xff) / 255.0f;
  out[1] = (float)((rgb >> 8) & 0xff) / 255.0f;
  out[2] = (float)(rgb & 0xff) / 255.0f;
  return true;
}

/* What a skin's section is put on top of: the built-in look but for its deep
 * sea, whose water is as SCENE3D_WATER_OPACITY has it and darkens nothing. */
static void lookForSection(Scene3dLook *look) {
  /* Zeroed whole, padding too, so that two looks compare by their bytes. */
  memset(look, 0, sizeof *look);
  scene3dGroundColoursBuiltIn(&look->ground);
  scene3dFixedPointsBuiltIn(&look->points);
  scene3dPaletteBuiltIn(&look->palette);
  scene3dBuildingsBuiltIn(&look->buildings);
  scene3dCoverBuiltIn(&look->cover);
}

/* What lies under the deep sea's surface darkens with depth, by absorption
 * per square, towards a dark navy, not black. The ground marks what that
 * is. */
static void lookDarkenSea(Scene3dLook *look, float absorption) {
  look->waterAbsorption = absorption;
  look->waterAbyss[0] = 0.0f;
  look->waterAbyss[1] = 0.06f;
  look->waterAbyss[2] = 0.13f;
  look->ground.seaBedMark = 1;
  look->haveGround = true;
}

void scene3dLookBuiltIn(Scene3dLook *look) {
  if (look == NULL) return;
  lookForSection(look);
  look->waterOpacity = SCENE3D_LOOK_WATER_OPACITY;
  lookDarkenSea(look, SCENE3D_LOOK_WATER_ABSORPTION);
}

void scene3dLookSetPalette(Scene3dLook *look, const SkinScene3dPalette *skin) {
  int i;
  if (look == NULL) return;
  scene3dPaletteBuiltIn(&look->palette);
  look->havePalette = false;
  if (skin == NULL) return;
  for (i = 0; i < SCENE3D_PAL_COLOURS; i++) {
    int32_t rgb = skin->colour[i];
    if (rgb == SKIN_COLOUR_NONE) continue;
    look->palette.colour[i][0] = (uint8_t)((rgb >> 16) & 0xff);
    look->palette.colour[i][1] = (uint8_t)((rgb >> 8) & 0xff);
    look->palette.colour[i][2] = (uint8_t)(rgb & 0xff);
  }
  for (i = 0; i < SCENE3D_PAL_NUMBERS; i++) {
    if (skin->numberSet[i]) look->palette.number[i] = skin->number[i];
  }
  /* A section that only names the built-in values changes nothing. */
  look->havePalette = !scene3dPaletteIsBuiltIn(&look->palette);
}

void scene3dLookSetBuildings(Scene3dLook *look,
                             const SkinScene3dBuildings *skin) {
  Scene3dBuildings *b;
  int32_t *whole[13];
  float *part[3];
  int i;
  if (look == NULL) return;
  b = &look->buildings;
  scene3dBuildingsBuiltIn(b);
  look->haveBuildings = false;
  if (skin == NULL) return;
  whole[0] = &b->lotSizeMin;
  whole[1] = &b->lotSizeMax;
  whole[2] = &b->lotSplit;
  whole[3] = &b->flatRoofs;
  whole[4] = &b->tankRoofs;
  whole[5] = &b->pitchedRoofs;
  whole[6] = &b->hutRoofs;
  whole[7] = &b->wallRun;
  whole[8] = &b->storeys;
  whole[9] = &b->doors;
  whole[10] = &b->chimneys;
  whole[11] = &b->roofProps;
  whole[12] = &b->pieceWeathering;
  part[0] = &b->rubbleSpill;
  part[1] = &b->rubbleAmount;
  part[2] = &b->pieceWeatheringAmount;
  for (i = 0; i < 12; i++) {
    if (SKIN_NUMBER_SET(skin->value[i])) {
      *whole[i] = (int32_t)floorf(skin->value[i] + 0.5f);
    }
  }
  if (SKIN_NUMBER_SET(skin->value[SKIN_BUILD_PIECE_WEATHERING])) {
    *whole[12] = (int32_t)floorf(skin->value[SKIN_BUILD_PIECE_WEATHERING] +
                                 0.5f);
  }
  for (i = 0; i < 2; i++) {
    if (SKIN_NUMBER_SET(skin->value[12 + i])) *part[i] = skin->value[12 + i];
  }
  if (SKIN_NUMBER_SET(skin->value[SKIN_BUILD_PIECE_WEATHERING_AMOUNT])) {
    *part[2] = skin->value[SKIN_BUILD_PIECE_WEATHERING_AMOUNT];
  }
  if (SKIN_NUMBER_SET(skin->value[SKIN_BUILD_CHIMNEY_SMOKE])) {
    b->chimneySmoke = skin->value[SKIN_BUILD_CHIMNEY_SMOKE];
  }
  if (SKIN_NUMBER_SET(skin->value[SKIN_BUILD_ROOF_RIM])) {
    b->roofRim = skin->value[SKIN_BUILD_ROOF_RIM];
  }
  if (SKIN_NUMBER_SET(skin->value[SKIN_BUILD_ROOF_TONES])) {
    b->roofTones = skin->value[SKIN_BUILD_ROOF_TONES];
  }
  scene3dBuildingsHold(b);
  /* A section that only names the built-in values changes nothing. */
  look->haveBuildings = !scene3dBuildingsIsBuiltIn(b);
}

const Scene3dBuildings *scene3dLookBuildings(const Scene3dLook *look) {
  return look != NULL && look->haveBuildings ? &look->buildings : NULL;
}

void scene3dLookSetCover(Scene3dLook *look, const SkinScene3dCover *skin) {
  int k;
  if (look == NULL) return;
  scene3dCoverBuiltIn(&look->cover);
  look->haveCover = false;
  if (skin == NULL) return;
  for (k = 0; k < SCENE3D_COVERS; k++) {
    const SkinScene3dCoverKind *in = &skin->kind[k];
    Scene3dCoverRule *r = &look->cover.kind[k];
    if (SKIN_NUMBER_SET(in->density)) r->density = in->density;
    if (SKIN_NUMBER_SET(in->size)) r->size = in->size;
    if (SKIN_NUMBER_SET(in->spread)) r->spread = in->spread;
    if (in->grounds != SKIN_CHOICE_NONE) r->grounds = (uint32_t)in->grounds;
  }
  scene3dCoverHold(&look->cover);
  /* A section that only names the built-in values changes nothing. */
  look->haveCover = !scene3dCoverIsBuiltIn(&look->cover);
}

const Scene3dCover *scene3dLookCover(const Scene3dLook *look) {
  return look != NULL && look->haveCover ? &look->cover : NULL;
}

const Scene3dPalette *scene3dLookPalette(const Scene3dLook *look) {
  return look != NULL && look->havePalette ? &look->palette : NULL;
}

/* A point the skin names, held to its range again for a section filled in by
 * hand; a point it does not name keeps what *out holds. sign is 1, or -1 for
 * an Ahead, which is minus the model's z. */
static void pointFrom(float skin, float lo, float hi, float sign, float *out) {
  if (!SKIN_NUMBER_SET(skin)) return;
  if (skin < lo) skin = lo;
  if (skin > hi) skin = hi;
  *out = sign * skin;
}

/* A switch the skin names: on from a half up. */
static void switchFrom(float skin, bool *out) {
  if (SKIN_NUMBER_SET(skin)) *out = skin >= 0.5f;
}

/* The points of the skin's models it names in its section. */
static void pointsFromSkin(Scene3dFixedPoints *p, const SkinScene3d *skin) {
  const float hLo = SKIN_SCENE3D_TANK_HEIGHT_MIN;
  const float hHi = SKIN_SCENE3D_TANK_HEIGHT_MAX;
  const float aLo = SKIN_SCENE3D_TANK_AHEAD_MIN;
  const float aHi = SKIN_SCENE3D_TANK_AHEAD_MAX;
  const float rLo = SKIN_SCENE3D_TANK_RIGHT_MIN;
  const float rHi = SKIN_SCENE3D_TANK_RIGHT_MAX;
  pointFrom(skin->tankMuzzleHeight, hLo, hHi, 1.0f, &p->muzzleHeight);
  pointFrom(skin->tankMuzzleAhead, aLo, aHi, 1.0f, &p->muzzleAhead);
  switchFrom(skin->tankAerial, &p->aerial);
  pointFrom(skin->tankAerialRight, rLo, rHi, 1.0f, &p->aerialX);
  pointFrom(skin->tankAerialAhead, aLo, aHi, -1.0f, &p->aerialZ);
  pointFrom(skin->tankAerialFoot, hLo, hHi, 1.0f, &p->aerialFoot);
  switchFrom(skin->tankExhaust, &p->exhaust);
  /* The two pipes are either side of the middle, so it is how far out. */
  pointFrom(skin->tankExhaustRight, rLo, rHi, 1.0f, &p->exhaustX);
  if (p->exhaustX < 0.0f) p->exhaustX = -p->exhaustX;
  pointFrom(skin->tankExhaustAhead, aLo, aHi, -1.0f, &p->exhaustZ);
  pointFrom(skin->tankExhaustHeight, hLo, hHi, 1.0f, &p->exhaustHeight);
  pointFrom(skin->tankSmokeAhead, aLo, aHi, -1.0f, &p->smokeZ);
  pointFrom(skin->tankSmokeHeight, hLo, hHi, 1.0f, &p->smokeHeight);
  pointFrom(skin->boatDeckHeight, SKIN_SCENE3D_BOAT_DECK_MIN,
            SKIN_SCENE3D_BOAT_DECK_MAX, 1.0f, &p->boatDeck);
  pointFrom(skin->baseBeamFoot, SKIN_SCENE3D_BEAM_FOOT_MIN,
            SKIN_SCENE3D_BEAM_FOOT_MAX, 1.0f, &p->beamFoot);
  pointFrom(skin->tankFlagScale, SKIN_SCENE3D_FLAG_SCALE_MIN,
            SKIN_SCENE3D_FLAG_SCALE_MAX, 1.0f, &p->flagScale);
}

/* A number of the sky's the skin names, held to its range again for a
 * section filled in by hand, and its flag; one it does not name leaves both
 * alone. */
static void skyFrom(float skin, float lo, float hi, uint32_t flag,
                    uint32_t *flags, float *out) {
  if (!SKIN_NUMBER_SET(skin)) return;
  if (skin < lo) skin = lo;
  if (skin > hi) skin = hi;
  *out = skin;
  *flags |= flag;
}

/* The sky's marks and way round the skin names in its section. */
static void skyFromSkin(Scene3dLook *look, const SkinScene3d *skin) {
  const float sLo = SKIN_SCENE3D_MARK_SIZE_MIN;
  const float sHi = SKIN_SCENE3D_MARK_SIZE_MAX;
  const float gLo = SKIN_SCENE3D_MARK_GLOW_MIN;
  const float gHi = SKIN_SCENE3D_MARK_GLOW_MAX;
  uint32_t *f = &look->skyFlags;
  if (colourOf(skin->northMark, look->markColour[SCENE3D_SKY_NORTH])) {
    *f |= SCENE3D_SKY_NORTH_COLOUR;
  }
  if (colourOf(skin->southMark, look->markColour[SCENE3D_SKY_SOUTH])) {
    *f |= SCENE3D_SKY_SOUTH_COLOUR;
  }
  skyFrom(skin->northMarkSize, sLo, sHi, SCENE3D_SKY_NORTH_SIZE, f,
          &look->markSize[SCENE3D_SKY_NORTH]);
  skyFrom(skin->southMarkSize, sLo, sHi, SCENE3D_SKY_SOUTH_SIZE, f,
          &look->markSize[SCENE3D_SKY_SOUTH]);
  skyFrom(skin->northMarkGlow, gLo, gHi, SCENE3D_SKY_NORTH_GLOW, f,
          &look->markGlow[SCENE3D_SKY_NORTH]);
  skyFrom(skin->southMarkGlow, gLo, gHi, SCENE3D_SKY_SOUTH_GLOW, f,
          &look->markGlow[SCENE3D_SKY_SOUTH]);
  skyFrom(skin->skyMarkHeight, SKIN_SCENE3D_MARK_HEIGHT_MIN,
          SKIN_SCENE3D_MARK_HEIGHT_MAX, SCENE3D_SKY_HEIGHT, f,
          &look->markHeight);
  skyFrom(skin->northMarkHeight, SKIN_SCENE3D_MARK_HEIGHT_MIN,
          SKIN_SCENE3D_MARK_HEIGHT_MAX, SCENE3D_SKY_NORTH_HEIGHT, f,
          &look->markHeights[SCENE3D_SKY_NORTH]);
  skyFrom(skin->southMarkHeight, SKIN_SCENE3D_MARK_HEIGHT_MIN,
          SKIN_SCENE3D_MARK_HEIGHT_MAX, SCENE3D_SKY_SOUTH_HEIGHT, f,
          &look->markHeights[SCENE3D_SKY_SOUTH]);
  skyFrom(skin->skyBrightening, SKIN_SCENE3D_BRIGHTENING_MIN,
          SKIN_SCENE3D_BRIGHTENING_MAX, SCENE3D_SKY_BRIGHTENING, f,
          &look->skyBrightening);
  skyFrom(skin->cloudsEast, SKIN_SCENE3D_CLOUDS_EAST_MIN,
          SKIN_SCENE3D_CLOUDS_EAST_MAX, SCENE3D_SKY_CLOUDS_EAST, f,
          &look->cloudsEast);
  skyFrom(skin->cloudsSouth, SKIN_SCENE3D_CLOUDS_SOUTH_MIN,
          SKIN_SCENE3D_CLOUDS_SOUTH_MAX, SCENE3D_SKY_CLOUDS_SOUTH, f,
          &look->cloudsSouth);
  skyFrom(skin->skyMarkBearing, SKIN_SCENE3D_SUN_BEARING_MIN,
          SKIN_SCENE3D_SUN_BEARING_MAX, SCENE3D_SKY_BEARING, f,
          &look->markBearing);
  skyFrom(skin->skyBearing, SKIN_SCENE3D_SUN_BEARING_MIN,
          SKIN_SCENE3D_SUN_BEARING_MAX, SCENE3D_SKY_TURN, f,
          &look->skyBearing);
  look->haveSunBearing = SKIN_NUMBER_SET(skin->sunBearing);
  if (look->haveSunBearing) {
    float b = skin->sunBearing;
    if (b < SKIN_SCENE3D_SUN_BEARING_MIN) b = SKIN_SCENE3D_SUN_BEARING_MIN;
    if (b > SKIN_SCENE3D_SUN_BEARING_MAX) b = SKIN_SCENE3D_SUN_BEARING_MAX;
    look->sunBearing = b;
  }
  look->haveSunHeight = SKIN_NUMBER_SET(skin->sunHeight);
  if (look->haveSunHeight) {
    float h = skin->sunHeight;
    if (h < SKIN_SCENE3D_SUN_HEIGHT_MIN) h = SKIN_SCENE3D_SUN_HEIGHT_MIN;
    if (h > SKIN_SCENE3D_SUN_HEIGHT_MAX) h = SKIN_SCENE3D_SUN_HEIGHT_MAX;
    look->sunHeight = h;
  }
  look->haveSunCurve = SKIN_NUMBER_SET(skin->sunCurve);
  if (look->haveSunCurve) {
    float c = skin->sunCurve;
    if (c < SKIN_SCENE3D_SUN_CURVE_MIN) c = SKIN_SCENE3D_SUN_CURVE_MIN;
    if (c > SKIN_SCENE3D_SUN_CURVE_MAX) c = SKIN_SCENE3D_SUN_CURVE_MAX;
    look->sunCurve = c;
  }
}

void scene3dLookLightDir(float bearing, float across, float down,
                         float out[3]) {
  const float b = bearing * 0.017453292519943295f;
  /* Towards the sun is sin b east and cos b north, and north is -z; the
   * light travels the other way. */
  out[0] = -sinf(b) * across;
  out[1] = -down;
  out[2] = cosf(b) * across;
}

void scene3dLookSkyMarkWay(int mark, float height, float way[3],
                           float right[3], float up[3]) {
  const float h = height * 0.017453292519943295f;
  /* North is -z; a mark due south is turned half way round. */
  const float turn = mark == SCENE3D_SKY_SOUTH ? -1.0f : 1.0f;
  const float s = sinf(h), c = cosf(h);
  way[0] = 0.0f;
  way[1] = s;
  way[2] = -c * turn;
  right[0] = turn;
  right[1] = 0.0f;
  right[2] = 0.0f;
  up[0] = 0.0f;
  up[1] = c;
  up[2] = s * turn;
}

/* A turn clockwise seen from above takes north (-z) towards east (+x). */
static void turnRound(float v[3], float cb, float sb) {
  const float x = v[0], z = v[2];
  v[0] = x * cb - z * sb;
  v[2] = x * sb + z * cb;
}

void scene3dLookSkyMarkWayAt(int mark, float height, float bearing,
                             float way[3], float right[3], float up[3]) {
  scene3dLookSkyMarkWay(mark, height, way, right, up);
  if (bearing == 0.0f) return;
  const float b = bearing * 0.017453292519943295f;
  const float cb = cosf(b), sb = sinf(b);
  turnRound(way, cb, sb);
  turnRound(right, cb, sb);
  turnRound(up, cb, sb);
}

void scene3dLookFromSkin(Scene3dLook *look, const SkinScene3d *skin) {
  Scene3dLook unchanged;
  size_t i;
  if (look == NULL) return;
  if (skin == NULL) {
    scene3dLookBuiltIn(look);
    return;
  }
  lookForSection(look);

  if (colourOf(skin->skyTop, look->skyTop)) {
    look->frameFlags |= SCENE3D_FRAME_SKY_TOP;
  }
  if (colourOf(skin->skyHorizon, look->skyHorizon)) {
    look->frameFlags |= SCENE3D_FRAME_SKY_HORIZON;
  }
  if (colourOf(skin->clouds, look->cloudColour)) {
    look->frameFlags |= SCENE3D_FRAME_CLOUD_COLOUR;
  }
  if (colourOf(skin->farSea, look->farSea)) {
    look->frameFlags |= SCENE3D_FRAME_FAR_SEA;
  }
  if (colourOf(skin->foam, look->foamColour)) {
    look->frameFlags |= SCENE3D_FRAME_FOAM_COLOUR;
  }
  if (colourOf(skin->remembered, look->rememberedTint)) {
    look->frameFlags |= SCENE3D_FRAME_REMEMBERED;
  }
  look->haveSun = colourOf(skin->sun, look->sun);
  look->haveSkyLight = colourOf(skin->skyLight, look->skyLight);
  look->haveHaze = colourOf(skin->haze, look->haze);
  /* The parser holds a number to its range; held here again for a section
   * filled in by hand. */
  if (skin->shadow >= 0.0f) {
    look->haveShadow = true;
    look->shadow = skin->shadow > SKIN_SCENE3D_SHADOW_MAX
                       ? SKIN_SCENE3D_SHADOW_MAX
                       : skin->shadow;
  }
  if (skin->hazeDistance >= 0.0f) {
    float d = skin->hazeDistance;
    if (d < SKIN_SCENE3D_HAZE_DISTANCE_MIN) d = SKIN_SCENE3D_HAZE_DISTANCE_MIN;
    if (d > SKIN_SCENE3D_HAZE_DISTANCE_MAX) d = SKIN_SCENE3D_HAZE_DISTANCE_MAX;
    look->haveHazeDistance = true;
    look->hazeDistance = d;
  }

  for (i = 0; i < sizeof(kGroundKeys) / sizeof(kGroundKeys[0]); i++) {
    int32_t rgb = *(const int32_t *)(const void *)((const char *)skin +
                                                   kGroundKeys[i].skin);
    uint8_t *to = (uint8_t *)&look->ground + kGroundKeys[i].ground;
    if (rgb == SKIN_COLOUR_NONE) continue;
    to[0] = (uint8_t)((rgb >> 16) & 0xff);
    to[1] = (uint8_t)((rgb >> 8) & 0xff);
    to[2] = (uint8_t)(rgb & 0xff);
    look->haveGround = true;
  }
  /* No dots on the deep sea unless the skin gives them: the same colour as
   * the sea is none. */
  if (skin->seaDots == SKIN_COLOUR_NONE) {
    memcpy(look->ground.seaDots, look->ground.deepSea,
           sizeof(look->ground.seaDots));
  }

  /* The repeats lie in a row in the surfaces' order. Held to their range
   * again for a section filled in by hand. */
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    float r = *(const float *)(const void *)((const char *)skin +
                                             offsetof(SkinScene3d,
                                                      grassRepeat) +
                                             i * sizeof(float));
    if (r < 0.0f) continue;
    if (r < SKIN_SCENE3D_REPEAT_MIN) r = SKIN_SCENE3D_REPEAT_MIN;
    if (r > SKIN_SCENE3D_REPEAT_MAX) r = SKIN_SCENE3D_REPEAT_MAX;
    look->repeat[i] = r;
  }

  pointsFromSkin(&look->points, skin);
  skyFromSkin(look, skin);
  look->style = skin->look == SKIN_LOOK_MINIATURE ? SCENE3D_STYLE_MINIATURE
                                                  : SCENE3D_STYLE_PLAIN;
  for (i = 0; i < SCENE3D_MATSLOTS; i++) {
    int32_t m = skin->material[i];
    look->materials[i] = (uint8_t)(m > 0 ? m : 0);
  }
  if (skin->paletteSky == SKIN_SWITCH_ON) {
    look->frameFlags |= SCENE3D_FRAME_SKY_HELD;
  } else if (skin->paletteSky == SKIN_SWITCH_OFF) {
    look->frameFlags |= SCENE3D_FRAME_SKY_FREE;
  }
  look->trees = skin->trees == SKIN_TREES_PLAIN  ? SCENE3D_TREES_PLAIN
                : skin->trees == SKIN_TREES_FIRS ? SCENE3D_TREES_FIRS
                                                 : SCENE3D_TREES_OWN;
  look->landing = skin->builderLanding == SKIN_LANDING_HOVER
                      ? SCENE3D_LANDING_HOVER
                      : SCENE3D_LANDING_CANOPY;
  look->deadFlagsUp = skin->baseFlagDeadLowered == SKIN_SWITCH_OFF;
  look->aliveOff = 0;
  if (skin->craterSmoke == SKIN_SWITCH_OFF) {
    look->aliveOff |= SCENE3D_ALIVE_CRATER_SMOKE;
  }
  if (skin->boatSplash == SKIN_SWITCH_OFF) {
    look->aliveOff |= SCENE3D_ALIVE_SPLASHES;
  }
  if (skin->waterGrid == SKIN_SWITCH_OFF) {
    look->frameFlags |= SCENE3D_FRAME_NO_WATER_GRID;
  }
  if (skin->roofGrid == SKIN_SWITCH_OFF) {
    look->frameFlags |= SCENE3D_FRAME_NO_ROOF_GRID;
  }
  if (skin->grid == SKIN_SWITCH_ON) {
    look->grid = 1;
    look->frameFlags |= SCENE3D_FRAME_GRID_LIGHT;
  } else if (skin->grid == SKIN_SWITCH_OFF) {
    look->grid = -1;
  } else if (skin->grid == SKIN_GRID_LIGHT) {
    look->frameFlags |= SCENE3D_FRAME_GRID_LIGHT;
  }
  if (skin->roadTile == SKIN_SWITCH_ON) {
    look->ground.roadTile = 1;
    look->haveGround = true;
  }
  if (skin->bridgePosts == SKIN_SWITCH_ON) {
    look->ground.bridgePosts = 1;
    look->haveGround = true;
  }
  if (skin->craterTile == SKIN_SWITCH_ON) {
    look->ground.craterTile = 1;
    look->haveGround = true;
  }
  if (skin->waterTile == SKIN_SWITCH_ON) {
    look->ground.waterTile = 1;
    look->haveGround = true;
  }
  if (skin->shoreTile == SKIN_SWITCH_ON) {
    look->ground.shoreTile = 1;
    look->haveGround = true;
  }
  if (skin->seaDotsFlat == SKIN_SWITCH_ON) {
    look->ground.seaDotsFlat = 1;
    look->haveGround = true;
  }
  if (SKIN_NUMBER_SET(skin->seaDotsShallow) ||
      SKIN_NUMBER_SET(skin->seaDotsDeep)) {
    float lo = SKIN_NUMBER_SET(skin->seaDotsShallow) ? skin->seaDotsShallow : 0.0f;
    float hi = SKIN_NUMBER_SET(skin->seaDotsDeep) ? skin->seaDotsDeep : lo;
    if (hi < lo) hi = lo;
    look->ground.seaDotsShallow = (uint8_t)(lo * 100.0f + 0.5f);
    look->ground.seaDotsDeep = (uint8_t)(hi * 100.0f + 0.5f);
    look->haveGround = true;
  }
  if (SKIN_NUMBER_SET(skin->seaBedDepth)) {
    look->ground.seaBedDepth = skin->seaBedDepth;
    look->haveGround = true;
  }
  if (SKIN_NUMBER_SET(skin->riverBedDepth)) {
    look->ground.riverBedDepth = skin->riverBedDepth;
    look->haveGround = true;
  }
  if (SKIN_NUMBER_SET(skin->seaDrop)) {
    look->ground.seaDrop = skin->seaDrop;
    look->haveGround = true;
  }
  if (SKIN_NUMBER_SET(skin->waterOpacity)) {
    look->waterOpacity = skin->waterOpacity;
  }
  if (SKIN_NUMBER_SET(skin->bankSlope)) {
    look->ground.riverBankSlope = skin->bankSlope;
    look->haveGround = true;
  }
  if (colourOf(skin->riverBedDark, look->riverBedDark)) {
    if (!colourOf(skin->riverBedSpeck, look->riverBedSpeck)) {
      memcpy(look->riverBedSpeck, look->riverBedDark,
             sizeof look->riverBedSpeck);
    }
    look->ground.riverDirt = 1;
    look->haveGround = true;
  }
  if (SKIN_NUMBER_SET(skin->riverAbsorption)) {
    look->riverAbsorption = skin->riverAbsorption;
  }
  if (SKIN_NUMBER_SET(skin->riverOpacity)) {
    look->riverOpacity = skin->riverOpacity;
  }
  if (SKIN_NUMBER_SET(skin->waterRipples)) {
    look->waterFlat = 1.0f - skin->waterRipples;
  }
  if (SKIN_NUMBER_SET(skin->waterBlotches)) {
    look->waterUnblotched = 1.0f - skin->waterBlotches;
  }
  if (SKIN_NUMBER_SET(skin->riverEdge)) {
    look->riverEdge = skin->riverEdge;
  }
  if (SKIN_NUMBER_SET(skin->riverBankWet)) {
    look->riverBankDry = 1.0f - skin->riverBankWet;
  }
  if (SKIN_NUMBER_SET(skin->bankSteps)) {
    look->riverBankSteps = floorf(skin->bankSteps + 0.5f);
  }
  if (SKIN_NUMBER_SET(skin->waterAbsorption)) {
    lookDarkenSea(look, skin->waterAbsorption);
    colourOf(skin->waterAbyss, look->waterAbyss);
  }
  if (skin->wallBricks == SKIN_SWITCH_ON) {
    look->ground.wallBricks = 1;
    look->haveGround = true;
  }
  if (skin->horizonSea == SKIN_SWITCH_ON) {
    look->frameFlags |= SCENE3D_FRAME_HORIZON_SEA;
  }
  if (skin->roadSettle == SKIN_SWITCH_OFF) {
    look->aliveOff |= SCENE3D_ALIVE_ROAD_SETTLE;
  }
  if (skin->buildWork == SKIN_SWITCH_OFF) {
    look->aliveOff |= SCENE3D_ALIVE_BUILD_WORK;
  }
  if (skin->pillPickUp == SKIN_SWITCH_OFF) {
    look->aliveOff |= SCENE3D_ALIVE_PILL_PICKUP;
  }
  look->baseRise = skin->baseRise == SKIN_SWITCH_ON;
  look->revealSpeed = 0.0f;
  look->treeSingle = skin->treePlanting == SKIN_PLANTING_SINGLE ||
                     skin->treePlanting == SKIN_PLANTING_TILE;
  look->treeByTile = skin->treePlanting == SKIN_PLANTING_TILE;
  if (SKIN_NUMBER_SET(skin->revealSpeed)) {
    float r = skin->revealSpeed;
    if (r < SKIN_SCENE3D_REVEAL_SPEED_MIN) r = SKIN_SCENE3D_REVEAL_SPEED_MIN;
    if (r > SKIN_SCENE3D_REVEAL_SPEED_MAX) r = SKIN_SCENE3D_REVEAL_SPEED_MAX;
    look->revealSpeed = r;
  }
  look->shoreBand = skin->shoreBand == SKIN_SWITCH_ON    ? SCENE3D_SHORE_BAND_ON
                    : skin->shoreBand == SKIN_SWITCH_OFF ? SCENE3D_SHORE_BAND_OFF
                                                         : SCENE3D_SHORE_BAND_OWN;
  if (SKIN_NUMBER_SET(skin->shoreBandStrength)) {
    float s = skin->shoreBandStrength;
    if (s < SKIN_SCENE3D_SHORE_BAND_MIN) s = SKIN_SCENE3D_SHORE_BAND_MIN;
    if (s > SKIN_SCENE3D_SHORE_BAND_MAX) s = SKIN_SCENE3D_SHORE_BAND_MAX;
    /* 0 is how the look keeps "not said": a skin that says 0 says Off. */
    look->shoreBandStrength = s;
    if (s <= 0.0f) look->shoreBand = SCENE3D_SHORE_BAND_OFF;
  }

  /* A section that changes nothing leaves the built-in look, its deep sea
   * with it. */
  lookForSection(&unchanged);
  if (scene3dLookSame(look, &unchanged)) scene3dLookBuiltIn(look);
}

float scene3dLookShoreBand(const Scene3dLook *look, uint32_t quality) {
  Scene3dDetail detail;
  scene3dDetailOfQuality(quality, &detail);
  return scene3dLookShoreBandOfDetail(look, &detail);
}

float scene3dLookShoreBandOfDetail(const Scene3dLook *look,
                                   const Scene3dDetail *detail) {
  uint8_t choice = look != NULL ? look->shoreBand : SCENE3D_SHORE_BAND_OWN;
  bool miniature = look != NULL && look->style == SCENE3D_STYLE_MINIATURE;
  float strength = look != NULL && look->shoreBandStrength > 0.0f
                       ? look->shoreBandStrength
                       : 1.0f;
  /* The swelling water, or the effects of high quality and up (high quality
     keeps its water flat). */
  if (detail == NULL || (detail->water != SCENE3D_WATER_SWELL &&
                         detail->effects < SCENE3D_EFFECTS_HIGH)) {
    return 0.0f;
  }
  if (choice == SCENE3D_SHORE_BAND_OFF) return 0.0f;
  if (choice == SCENE3D_SHORE_BAND_OWN && miniature) return 0.0f;
  return strength;
}

float scene3dLookRepeat(const Scene3dLook *look, int surface) {
  if (surface < 0 || surface >= SCENE3D_SURFACE_COUNT) return 0.0f;
  if (look != NULL && look->repeat[surface] > 0.0f) {
    return look->repeat[surface];
  }
  return scene3dGroundSurfaceRepeat(surface);
}

bool scene3dLookIsBuiltIn(const Scene3dLook *look) {
  Scene3dLook none;
  if (look == NULL) return true;
  scene3dLookBuiltIn(&none);
  return scene3dLookSame(look, &none);
}

bool scene3dLookSame(const Scene3dLook *a, const Scene3dLook *b) {
  if (a == NULL || b == NULL) return a == b;
  return memcmp(a, b, sizeof *a) == 0;
}

bool scene3dLookGrid(const Scene3dLook *look, bool setting) {
  if (look != NULL && look->grid != 0) {
    return look->grid > 0;
  }
  return setting;
}

const Scene3dGroundColours *scene3dLookGround(const Scene3dLook *look) {
  return look != NULL && look->haveGround ? &look->ground : NULL;
}

void scene3dLookFrame(const Scene3dLook *look, Scene3dGpuFrame *frame,
                      float hazeFrom) {
  int i;
  if (look == NULL || frame == NULL) return;
  frame->flags |= look->frameFlags;
  frame->style = look->style;
  frame->palette = scene3dLookPalette(look);
  frame->waterOpacity = look->waterOpacity;
  frame->waterAbsorption = look->waterAbsorption;
  frame->waterLevel = SCENE3D_SEA_LEVEL - look->ground.seaDrop;
  frame->seaDrop = look->ground.seaDrop;
  memcpy(frame->waterAbyss, look->waterAbyss, sizeof frame->waterAbyss);
  frame->riverDirt = look->ground.riverDirt != 0;
  frame->riverAbsorption = look->riverAbsorption;
  frame->riverBedDepth = look->ground.riverBedDepth;
  frame->riverOpacity = look->riverOpacity;
  frame->waterFlat = look->waterFlat;
  frame->waterUnblotched = look->waterUnblotched;
  frame->riverEdge = look->riverEdge;
  frame->riverBankDry = look->riverBankDry;
  frame->riverBankSteps = look->riverBankSteps;
  for (i = 0; i < 3; i++) {
    /* The dark and the fleck, and the bed's own colours, the river's and
       the deep sea's, which the ground's vertices carry with its dimming
       and tint: the drawer takes the dark and the fleck against them. */
    frame->riverDirtDark[i] = look->riverBedDark[i];
    frame->riverDirtSpeck[i] = look->riverBedSpeck[i];
    frame->riverDirtBed[i] = (float)look->ground.riverBed[i] / 255.0f;
    frame->riverDirtSeaBed[i] = (float)look->ground.seaBed[i] / 255.0f;
  }
  memcpy(frame->materials, look->materials, sizeof frame->materials);
  for (i = 0; i < 3; i++) {
    frame->skyTop[i] = look->skyTop[i];
    frame->skyHorizon[i] = look->skyHorizon[i];
    frame->cloudColour[i] = look->cloudColour[i];
    frame->farSea[i] = look->farSea[i];
    frame->foamColour[i] = look->foamColour[i];
    frame->rememberedTint[i] = look->rememberedTint[i];
    if (look->haveSun) frame->lightColour[i] = look->sun[i];
    if (look->haveSkyLight) frame->ambient[i] = look->skyLight[i];
    if (look->haveHaze) {
      frame->fogColour[i] = look->haze[i];
      frame->clearColour[i] = look->haze[i];
    }
  }
  if (look->haveShadow) {
    if (look->shadow > 0.0f) {
      frame->shadowStrength = look->shadow;
    } else {
      frame->flags |= SCENE3D_FRAME_NO_SHADOWS;
    }
  }
  frame->skyFlags |= look->skyFlags;
  for (i = 0; i < 2; i++) {
    int c;
    if (look->skyFlags & (i == 0 ? SCENE3D_SKY_NORTH_COLOUR
                                 : SCENE3D_SKY_SOUTH_COLOUR)) {
      for (c = 0; c < 3; c++) frame->markColour[i][c] = look->markColour[i][c];
    }
    if (look->skyFlags & (i == 0 ? SCENE3D_SKY_NORTH_SIZE
                                 : SCENE3D_SKY_SOUTH_SIZE)) {
      frame->markSize[i] = look->markSize[i];
    }
    if (look->skyFlags & (i == 0 ? SCENE3D_SKY_NORTH_GLOW
                                 : SCENE3D_SKY_SOUTH_GLOW)) {
      frame->markGlow[i] = look->markGlow[i];
    }
    if (look->skyFlags & (i == 0 ? SCENE3D_SKY_NORTH_HEIGHT
                                 : SCENE3D_SKY_SOUTH_HEIGHT)) {
      frame->markHeights[i] = look->markHeights[i];
    }
  }
  if (look->skyFlags & SCENE3D_SKY_HEIGHT) frame->markHeight = look->markHeight;
  if (look->skyFlags & SCENE3D_SKY_BRIGHTENING) {
    frame->skyBrightening = look->skyBrightening;
  }
  if (look->skyFlags & SCENE3D_SKY_CLOUDS_EAST) {
    frame->cloudsEast = look->cloudsEast;
  }
  if (look->skyFlags & SCENE3D_SKY_CLOUDS_SOUTH) {
    frame->cloudsSouth = look->cloudsSouth;
  }
  if (look->skyFlags & SCENE3D_SKY_BEARING) {
    frame->markBearing = look->markBearing;
  }
  if (look->skyFlags & SCENE3D_SKY_TURN) {
    frame->skyBearing = look->skyBearing;
  }
  if (look->haveSunBearing || look->haveSunHeight) {
    /* The view's light (viewFrameLight) from the skin's way round and
     * height, each the view's own where the skin gives none. */
    float b = look->haveSunBearing ? look->sunBearing : SCENE3D_LIGHT_BEARING;
    float across = 0.6103278f, down = 0.8f;
    if (look->haveSunHeight) {
      float h = look->sunHeight * 0.017453292519943295f;
      across = cosf(h);
      down = sinf(h);
    }
    scene3dLookLightDir(b, across, down, frame->lightDir);
  }
  if (look->haveSunCurve) {
    frame->sunCurve = look->sunCurve;
  }
  if (look->haveHazeDistance && frame->fogEnd > frame->fogStart) {
    frame->fogStart = hazeFrom + (frame->fogStart - hazeFrom) *
                                     look->hazeDistance;
    frame->fogEnd = hazeFrom + (frame->fogEnd - hazeFrom) * look->hazeDistance;
  }
}

void scene3dLookBlackout(Scene3dGpuFrame *frame) {
  if (frame == NULL) return;
  for (int i = 0; i < 3; i++) {
    frame->clearColour[i] = 0.0f;
    frame->fogColour[i] = 0.0f;
    frame->lightColour[i] = 0.0f;
    frame->ambient[i] = 0.0f;
  }
  frame->flags &= ~(SCENE3D_FRAME_SKY_TOP | SCENE3D_FRAME_SKY_HORIZON |
                    SCENE3D_FRAME_CLOUD_COLOUR | SCENE3D_FRAME_FAR_SEA);
  frame->flags |= SCENE3D_FRAME_NO_SKY | SCENE3D_FRAME_NO_CLOUDS;
  frame->clouds = 0.0f;
  frame->cloudsOverhead = 0.0f;
}
