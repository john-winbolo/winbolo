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
 * Name:          skin_scene3d.c
 * Purpose:
 *   See skin_scene3d.h.
 *********************************************************/

#include <stddef.h>   /* offsetof */
#include "skin_scene3d.h"
#include "platform_types.h"   /* BOLO_STATIC_ASSERT */

#include <SDL3/SDL.h>

/* Not a colour: SKIN_COLOUR_NONE for anything but exactly six hex digits,
   including a short or long run of them, so a typo keeps the built-in colour
   rather than drawing some other colour the author did not choose. */
int32_t skinParseColour(const char *v) {
    uint32_t rgb = 0;
    int      i;

    if (v[0] == '#') {
        v++;
    } else if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) {
        v += 2;
    }
    for (i = 0; i < 6; i++) {
        char c = v[i];
        uint32_t digit;
        if (c >= '0' && c <= '9')      digit = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') digit = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = (uint32_t)(c - 'A' + 10);
        else return SKIN_COLOUR_NONE;
        rgb = (rgb << 4) | digit;
    }
    if (v[6] != '\0') return SKIN_COLOUR_NONE;
    return (int32_t)rgb;
}

/* The [Scene3d] keys, where each one lands, and for a number its range. A
   row with min above max is a colour, or a word entry when it has words. */
typedef struct Scene3dKey {
    const char        *key;
    size_t             offset;
    float              min, max;
    const char *const *words;  /* a word entry's names, in the order of their
                                  values, ended by NULL; NULL for a colour or
                                  a number */
} Scene3dKey;

#define COLOUR_KEY(name, field) \
    { name, offsetof(SkinScene3d, field), 1.0f, 0.0f, NULL }
#define NUMBER_KEY(name, field, lo, hi) \
    { name, offsetof(SkinScene3d, field), lo, hi, NULL }
#define WORD_KEY(name, field, words) \
    { name, offsetof(SkinScene3d, field), 1.0f, 0.0f, words }

/* The names of Look's values, SKIN_LOOK_PLAIN first, and of FocusBlur's, in
   the order of SCENE3D_FOCUS_*. */
static const char *const kLookWords[] = {"Plain", "Miniature", NULL};
static const char *const kFocusWords[] = {"TopAndBottom", "Off", "Depth",
                                          "Band", "Close", NULL};
/* Each material slot's choices, the built-in first (SCENE3D_MATSLOT_* in
   scene3d/scene3d_types.h). */
static const char *const kWallWords[] = {"Brick", "Render", "Plain", NULL};
static const char *const kRoofWords[] = {"Tiles", "Plain", NULL};
static const char *const kFlatRoofWords[] = {"Felt", "Plain", NULL};
static const char *const kStoneWords[] = {"Stone", "Plain", NULL};
static const char *const kRoadWords[] = {"Asphalt", "Plain", NULL};
static const char *const kPavingWords[] = {"Slabs", "Plain", NULL};
static const char *const kDeckWords[] = {"Planks", "Plain", NULL};
/* PaletteSky's words, SKIN_SWITCH_OFF first, and Trees', SKIN_TREES_PLAIN
   first. */
static const char *const kSwitchWords[] = {"Off", "On", NULL};
/* Grid's words: the switch's, and SKIN_GRID_LIGHT. */
static const char *const kGridWords[] = {"Off", "On", "Light", NULL};
static const char *const kTreeWords[] = {"Plain", "Firs", NULL};
/* BuilderLanding's words, SKIN_LANDING_CANOPY first. */
static const char *const kLandingWords[] = {"Canopy", "Hover", NULL};
/* TreePlanting's words, SKIN_PLANTING_MIXED first. */
static const char *const kPlantingWords[] = {"Mixed", "Single", "Tile",
                                                  NULL};

static const Scene3dKey kScene3dKeys[] = {
    COLOUR_KEY("SkyTop",       skyTop),
    COLOUR_KEY("SkyHorizon",   skyHorizon),
    COLOUR_KEY("Clouds",       clouds),
    COLOUR_KEY("FarSea",       farSea),
    COLOUR_KEY("Sun",          sun),
    COLOUR_KEY("SkyLight",     skyLight),
    NUMBER_KEY("Shadow",       shadow,
               SKIN_SCENE3D_SHADOW_MIN, SKIN_SCENE3D_SHADOW_MAX),
    COLOUR_KEY("Haze",         haze),
    NUMBER_KEY("HazeDistance", hazeDistance,
               SKIN_SCENE3D_HAZE_DISTANCE_MIN, SKIN_SCENE3D_HAZE_DISTANCE_MAX),
    COLOUR_KEY("River",        river),
    COLOUR_KEY("DeepSea",      deepSea),
    COLOUR_KEY("Foam",         foam),
    COLOUR_KEY("Shore",        shore),
    COLOUR_KEY("RiverBed",     riverBed),
    COLOUR_KEY("SeaBed",       seaBed),
    COLOUR_KEY("SeaDots",      seaDots),
    COLOUR_KEY("Grass",        grass),
    COLOUR_KEY("Swamp",        swamp),
    COLOUR_KEY("Rubble",       rubble),
    COLOUR_KEY("Crater",       crater),
    COLOUR_KEY("CraterFloor",  craterFloor),
    COLOUR_KEY("CraterRim",    craterRim),
    COLOUR_KEY("Road",         road),
    COLOUR_KEY("RoadLines",    roadLines),
    COLOUR_KEY("Paving",       paving),
    COLOUR_KEY("Kerb",         kerb),
    COLOUR_KEY("BasePad",      basePad),
    COLOUR_KEY("ForestFloor",  forestFloor),
    COLOUR_KEY("ForestShade",  forestShade),
    COLOUR_KEY("Rock",         rock),
    COLOUR_KEY("RockFoot",     rockFoot),
    COLOUR_KEY("Earth",        earth),
    COLOUR_KEY("Wall",         wall),
    COLOUR_KEY("WallFoot",     wallFoot),
    COLOUR_KEY("WallTop",      wallTop),
    COLOUR_KEY("Roof",         roof),
    COLOUR_KEY("HalfWall",     halfWall),
    COLOUR_KEY("HalfWallTop",  halfWallTop),
    COLOUR_KEY("BridgeEdge",   bridgeEdge),
    COLOUR_KEY("BridgeRail",   bridgeRail),
    COLOUR_KEY("BridgePier",   bridgePier),
    COLOUR_KEY("Remembered",   remembered),
    COLOUR_KEY("Unseen",       unseen),
#define REPEAT_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_REPEAT_MIN, SKIN_SCENE3D_REPEAT_MAX)
    REPEAT_KEY("GrassRepeat",       grassRepeat),
    REPEAT_KEY("SwampRepeat",       swampRepeat),
    REPEAT_KEY("RubbleRepeat",      rubbleRepeat),
    REPEAT_KEY("CraterRepeat",      craterRepeat),
    REPEAT_KEY("ForestFloorRepeat", forestFloorRepeat),
    REPEAT_KEY("ShoreRepeat",       shoreRepeat),
    REPEAT_KEY("RockRepeat",        rockRepeat),
    REPEAT_KEY("RoadRepeat",        roadRepeat),
    REPEAT_KEY("PavingRepeat",      pavingRepeat),
    REPEAT_KEY("KerbRepeat",        kerbRepeat),
    REPEAT_KEY("BasePadRepeat",     basePadRepeat),
    REPEAT_KEY("WallRepeat",        wallRepeat),
    REPEAT_KEY("WallTopRepeat",     wallTopRepeat),
    REPEAT_KEY("RoofRepeat",        roofRepeat),
    REPEAT_KEY("HalfWallRepeat",    halfWallRepeat),
    REPEAT_KEY("HalfWallTopRepeat", halfWallTopRepeat),
    REPEAT_KEY("BridgeDeckRepeat",  bridgeDeckRepeat),
    REPEAT_KEY("BridgeRailRepeat",  bridgeRailRepeat),
    REPEAT_KEY("BridgePierRepeat",  bridgePierRepeat),
    REPEAT_KEY("RoadSolidRepeat",   roadSolidRepeat),
#undef REPEAT_KEY
#define HEIGHT_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_TANK_HEIGHT_MIN, \
               SKIN_SCENE3D_TANK_HEIGHT_MAX)
#define AHEAD_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_TANK_AHEAD_MIN, \
               SKIN_SCENE3D_TANK_AHEAD_MAX)
#define RIGHT_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_TANK_RIGHT_MIN, \
               SKIN_SCENE3D_TANK_RIGHT_MAX)
#define SWITCH_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_SWITCH_MIN, SKIN_SCENE3D_SWITCH_MAX)
    HEIGHT_KEY("TankMuzzleHeight",  tankMuzzleHeight),
    AHEAD_KEY("TankMuzzleAhead",    tankMuzzleAhead),
    SWITCH_KEY("TankAerial",        tankAerial),
    RIGHT_KEY("TankAerialRight",    tankAerialRight),
    AHEAD_KEY("TankAerialAhead",    tankAerialAhead),
    HEIGHT_KEY("TankAerialFoot",    tankAerialFoot),
    SWITCH_KEY("TankExhaust",       tankExhaust),
    RIGHT_KEY("TankExhaustRight",   tankExhaustRight),
    AHEAD_KEY("TankExhaustAhead",   tankExhaustAhead),
    HEIGHT_KEY("TankExhaustHeight", tankExhaustHeight),
    AHEAD_KEY("TankSmokeAhead",     tankSmokeAhead),
    HEIGHT_KEY("TankSmokeHeight",   tankSmokeHeight),
    NUMBER_KEY("BoatDeckHeight",    boatDeckHeight,
               SKIN_SCENE3D_BOAT_DECK_MIN, SKIN_SCENE3D_BOAT_DECK_MAX),
    NUMBER_KEY("BaseBeamFoot",      baseBeamFoot,
               SKIN_SCENE3D_BEAM_FOOT_MIN, SKIN_SCENE3D_BEAM_FOOT_MAX),
    NUMBER_KEY("TankFlagScale",     tankFlagScale,
               SKIN_SCENE3D_FLAG_SCALE_MIN, SKIN_SCENE3D_FLAG_SCALE_MAX),
#define MARK_SIZE_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_MARK_SIZE_MIN, \
               SKIN_SCENE3D_MARK_SIZE_MAX)
#define MARK_GLOW_KEY(name, field) \
    NUMBER_KEY(name, field, SKIN_SCENE3D_MARK_GLOW_MIN, \
               SKIN_SCENE3D_MARK_GLOW_MAX)
    COLOUR_KEY("NorthMark",         northMark),
    MARK_SIZE_KEY("NorthMarkSize",  northMarkSize),
    MARK_GLOW_KEY("NorthMarkGlow",  northMarkGlow),
    COLOUR_KEY("SouthMark",         southMark),
    MARK_SIZE_KEY("SouthMarkSize",  southMarkSize),
    MARK_GLOW_KEY("SouthMarkGlow",  southMarkGlow),
    NUMBER_KEY("SkyMarkHeight",     skyMarkHeight,
               SKIN_SCENE3D_MARK_HEIGHT_MIN, SKIN_SCENE3D_MARK_HEIGHT_MAX),
    NUMBER_KEY("NorthMarkHeight",   northMarkHeight,
               SKIN_SCENE3D_MARK_HEIGHT_MIN, SKIN_SCENE3D_MARK_HEIGHT_MAX),
    NUMBER_KEY("SouthMarkHeight",   southMarkHeight,
               SKIN_SCENE3D_MARK_HEIGHT_MIN, SKIN_SCENE3D_MARK_HEIGHT_MAX),
    NUMBER_KEY("SkyBrightening",    skyBrightening,
               SKIN_SCENE3D_BRIGHTENING_MIN, SKIN_SCENE3D_BRIGHTENING_MAX),
    NUMBER_KEY("CloudsEast",        cloudsEast,
               SKIN_SCENE3D_CLOUDS_EAST_MIN, SKIN_SCENE3D_CLOUDS_EAST_MAX),
    NUMBER_KEY("CloudsSouth",       cloudsSouth,
               SKIN_SCENE3D_CLOUDS_SOUTH_MIN, SKIN_SCENE3D_CLOUDS_SOUTH_MAX),
    NUMBER_KEY("SunBearing",        sunBearing,
               SKIN_SCENE3D_SUN_BEARING_MIN, SKIN_SCENE3D_SUN_BEARING_MAX),
    NUMBER_KEY("SunHeight",         sunHeight,
               SKIN_SCENE3D_SUN_HEIGHT_MIN, SKIN_SCENE3D_SUN_HEIGHT_MAX),
    NUMBER_KEY("SunCurve",          sunCurve,
               SKIN_SCENE3D_SUN_CURVE_MIN, SKIN_SCENE3D_SUN_CURVE_MAX),
    NUMBER_KEY("SkyMarkBearing",    skyMarkBearing,
               SKIN_SCENE3D_SUN_BEARING_MIN, SKIN_SCENE3D_SUN_BEARING_MAX),
    NUMBER_KEY("SkyBearing",        skyBearing,
               SKIN_SCENE3D_SUN_BEARING_MIN, SKIN_SCENE3D_SUN_BEARING_MAX),
    WORD_KEY("Look",                look, kLookWords),
    WORD_KEY("FocusBlur",           focusBlur, kFocusWords),
    NUMBER_KEY("FocusBlurStrength", focusBlurStrength,
               SKIN_SCENE3D_FOCUS_STRENGTH_MIN,
               SKIN_SCENE3D_FOCUS_STRENGTH_MAX),
    NUMBER_KEY("SightBlur",         sightBlur,
               SKIN_SCENE3D_SIGHT_BLUR_MIN, SKIN_SCENE3D_SIGHT_BLUR_MAX),
    NUMBER_KEY("SightDim",          sightDim,
               SKIN_SCENE3D_SIGHT_DIM_MIN, SKIN_SCENE3D_SIGHT_DIM_MAX),
    WORD_KEY("WallMaterial",        material[0], kWallWords),
    WORD_KEY("RoofMaterial",        material[1], kRoofWords),
    WORD_KEY("FlatRoofMaterial",    material[2], kFlatRoofWords),
    WORD_KEY("StoneMaterial",       material[3], kStoneWords),
    WORD_KEY("RoadMaterial",        material[4], kRoadWords),
    WORD_KEY("PavingMaterial",      material[5], kPavingWords),
    WORD_KEY("DeckMaterial",        material[6], kDeckWords),
    WORD_KEY("PaletteSky",          paletteSky, kSwitchWords),
    WORD_KEY("Trees",               trees, kTreeWords),
    WORD_KEY("BuilderLanding",      builderLanding, kLandingWords),
    WORD_KEY("BaseFlagDeadLowered", baseFlagDeadLowered, kSwitchWords),
    WORD_KEY("CraterSmoke",         craterSmoke, kSwitchWords),
    WORD_KEY("BoatSplash",          boatSplash, kSwitchWords),
    WORD_KEY("RoadSettle",          roadSettle, kSwitchWords),
    WORD_KEY("ShoreBand",           shoreBand, kSwitchWords),
    NUMBER_KEY("ShoreBandStrength", shoreBandStrength,
               SKIN_SCENE3D_SHORE_BAND_MIN, SKIN_SCENE3D_SHORE_BAND_MAX),
    NUMBER_KEY("SeaDotsShallow",    seaDotsShallow,
               SKIN_SCENE3D_SEA_DOTS_DEPTH_MIN, SKIN_SCENE3D_SEA_DOTS_DEPTH_MAX),
    NUMBER_KEY("SeaDotsDeep",       seaDotsDeep,
               SKIN_SCENE3D_SEA_DOTS_DEPTH_MIN, SKIN_SCENE3D_SEA_DOTS_DEPTH_MAX),
    NUMBER_KEY("WaterOpacity",      waterOpacity,
               SKIN_SCENE3D_WATER_OPACITY_MIN, SKIN_SCENE3D_WATER_OPACITY_MAX),
    NUMBER_KEY("SeaBedDepth",       seaBedDepth,
               SKIN_SCENE3D_BED_DEPTH_MIN, SKIN_SCENE3D_BED_DEPTH_MAX),
    NUMBER_KEY("RiverBedDepth",     riverBedDepth,
               SKIN_SCENE3D_BED_DEPTH_MIN, SKIN_SCENE3D_BED_DEPTH_MAX),
    NUMBER_KEY("SeaDrop",           seaDrop,
               SKIN_SCENE3D_SEA_DROP_MIN, SKIN_SCENE3D_SEA_DROP_MAX),
    NUMBER_KEY("WaterAbsorption",   waterAbsorption,
               SKIN_SCENE3D_WATER_ABSORPTION_MIN,
               SKIN_SCENE3D_WATER_ABSORPTION_MAX),
    COLOUR_KEY("WaterAbyss",        waterAbyss),
    COLOUR_KEY("RiverBedDark",      riverBedDark),
    COLOUR_KEY("RiverBedSpeck",     riverBedSpeck),
    NUMBER_KEY("RiverAbsorption",   riverAbsorption,
               SKIN_SCENE3D_WATER_ABSORPTION_MIN,
               SKIN_SCENE3D_WATER_ABSORPTION_MAX),
    NUMBER_KEY("RiverOpacity",      riverOpacity,
               SKIN_SCENE3D_WATER_OPACITY_MIN, SKIN_SCENE3D_RIVER_OPACITY_MAX),
    NUMBER_KEY("RiverEdge",         riverEdge,
               SKIN_SCENE3D_RIVER_SHARE_MIN, SKIN_SCENE3D_RIVER_SHARE_MAX),
    NUMBER_KEY("RiverBankWet",      riverBankWet,
               SKIN_SCENE3D_RIVER_SHARE_MIN, SKIN_SCENE3D_RIVER_SHARE_MAX),
    NUMBER_KEY("BankSteps",         bankSteps,
               SKIN_SCENE3D_BANK_STEPS_MIN, SKIN_SCENE3D_BANK_STEPS_MAX),
    NUMBER_KEY("BankSlope",         bankSlope,
               SKIN_SCENE3D_BANK_SLOPE_MIN, SKIN_SCENE3D_BANK_SLOPE_MAX),
    NUMBER_KEY("WaterRipples",      waterRipples,
               SKIN_SCENE3D_WATER_RIPPLES_MIN,
               SKIN_SCENE3D_WATER_RIPPLES_MAX),
    NUMBER_KEY("WaterBlotches",     waterBlotches,
               SKIN_SCENE3D_WATER_RIPPLES_MIN,
               SKIN_SCENE3D_WATER_RIPPLES_MAX),
    WORD_KEY("WaterGrid",           waterGrid, kSwitchWords),
    WORD_KEY("HorizonSea",          horizonSea, kSwitchWords),
    WORD_KEY("RoofGrid",            roofGrid, kSwitchWords),
    WORD_KEY("Grid",                grid, kGridWords),
    WORD_KEY("RoadTile",            roadTile, kSwitchWords),
    WORD_KEY("BridgePosts",         bridgePosts, kSwitchWords),
    WORD_KEY("CraterTile",          craterTile, kSwitchWords),
    WORD_KEY("WaterTile",           waterTile, kSwitchWords),
    WORD_KEY("ShoreTile",           shoreTile, kSwitchWords),
    WORD_KEY("SeaDotsFlat",         seaDotsFlat, kSwitchWords),
    WORD_KEY("WallBricks",          wallBricks, kSwitchWords),
    WORD_KEY("BuildWork",           buildWork, kSwitchWords),
    WORD_KEY("TreePlanting",        treePlanting, kPlantingWords),
    WORD_KEY("PillPickUp",          pillPickUp, kSwitchWords),
    WORD_KEY("BaseRise",            baseRise, kSwitchWords),
    NUMBER_KEY("RevealSpeed",       revealSpeed,
               SKIN_SCENE3D_REVEAL_SPEED_MIN, SKIN_SCENE3D_REVEAL_SPEED_MAX),
#undef MARK_SIZE_KEY
#undef MARK_GLOW_KEY
#undef HEIGHT_KEY
#undef AHEAD_KEY
#undef RIGHT_KEY
#undef SWITCH_KEY
};

/* The repeats lie one after another, one for each ground image. */
BOLO_STATIC_ASSERT(offsetof(SkinScene3d, roadSolidRepeat) -
                           offsetof(SkinScene3d, grassRepeat) ==
                       (SKIN_SCENE3D_REPEATS - 1) * sizeof(float),
                   skin_scene3d_repeats_are_in_a_row);

#define SCENE3D_KEY_COUNT (sizeof(kScene3dKeys) / sizeof(kScene3dKeys[0]))

/* One key per entry, and no entry without a key: a field added to SkinScene3d
   with no row above it would silently never be settable. */
BOLO_STATIC_ASSERT(sizeof(float) == sizeof(int32_t),
                   skin_scene3d_entries_are_four_bytes);
BOLO_STATIC_ASSERT(SCENE3D_KEY_COUNT == sizeof(SkinScene3d) / sizeof(int32_t),
                   skin_scene3d_keys_cover_every_entry);

static bool keyIsNumber(const Scene3dKey *k) {
    return k->min <= k->max;
}

static bool keyIsWord(const Scene3dKey *k) {
    return k->words != NULL;
}

void skinScene3dClear(SkinScene3d *out) {
    size_t i;
    if (out == NULL) return;
    for (i = 0; i < SCENE3D_KEY_COUNT; i++) {
        char *at = (char *)out + kScene3dKeys[i].offset;
        if (keyIsNumber(&kScene3dKeys[i])) {
            *(float *)at = SKIN_NUMBER_NONE;
        } else if (keyIsWord(&kScene3dKeys[i])) {
            *(int32_t *)at = SKIN_CHOICE_NONE;
        } else {
            *(int32_t *)at = SKIN_COLOUR_NONE;
        }
    }
}

/* A number from skin.ini: digits with an optional sign and point, nothing
   after them but spaces. False for anything else, NaN and infinity too. */
static bool parseNumber(const char *v, float *out) {
    char  *end = NULL;
    double d;
    if (v[0] == '\0') return false;
    d = SDL_strtod(v, &end);
    if (end == v) return false;
    while (*end == ' ' || *end == '\t') end++;
    if (*end != '\0') return false;
    if (!(d == d) || d > 1e30 || d < -1e30) return false;
    *out = (float)d;
    return true;
}

bool skinScene3dApplyKey(SkinScene3d *out, const char *key,
                         const char *value) {
    size_t i;
    if (out == NULL || key == NULL || value == NULL) return false;
    for (i = 0; i < SCENE3D_KEY_COUNT; i++) {
        const Scene3dKey *k = &kScene3dKeys[i];
        char *at;
        if (SDL_strcasecmp(key, k->key) != 0) continue;
        at = (char *)out + k->offset;
        if (keyIsNumber(k)) {
            float n;
            if (parseNumber(value, &n)) {
                if (n < k->min) n = k->min;
                if (n > k->max) n = k->max;
                *(float *)at = n;
            }
        } else if (keyIsWord(k)) {
            int32_t w;
            for (w = 0; k->words[w] != NULL; w++) {
                if (SDL_strcasecmp(value, k->words[w]) == 0) {
                    *(int32_t *)at = w;
                    break;
                }
            }
        } else {
            int32_t rgb = skinParseColour(value);
            if (rgb != SKIN_COLOUR_NONE) *(int32_t *)at = rgb;
        }
        return true;
    }
    return false;
}

int skinScene3dCount(const SkinScene3d *in) {
    size_t i;
    int    n = 0;
    if (in == NULL) return 0;
    for (i = 0; i < SCENE3D_KEY_COUNT; i++) {
        const char *at = (const char *)in + kScene3dKeys[i].offset;
        if (keyIsNumber(&kScene3dKeys[i])) {
            if (SKIN_NUMBER_SET(*(const float *)at)) n++;
        } else if (keyIsWord(&kScene3dKeys[i])) {
            if (*(const int32_t *)at != SKIN_CHOICE_NONE) n++;
        } else if (*(const int32_t *)at != SKIN_COLOUR_NONE) {
            n++;
        }
    }
    return n;
}

/* The longest line read; the rest of a longer one is left out, which no key
   and colour of this section comes near. */
#define LINE_MAX_BYTES 256

/* Calls apply with every key and value of the section named header (with
   its brackets) in skin.ini's text, len bytes of it. */
static void walkSection(const char *text, size_t len, const char *header,
                        void (*apply)(void *out, const char *key,
                                      const char *value),
                        void *out) {
    size_t headerLen = SDL_strlen(header);
    bool   inSection = false;
    size_t at = 0;

    if (text == NULL) return;
    while (at < len && text[at] != '\0') {
        char   line[LINE_MAX_BYTES];
        size_t n = 0;
        char  *p, *eq, *k, *kend, *v, *vend;

        /* One line, copied so that it can be cut up. */
        while (at < len && text[at] != '\0' && text[at] != '\n') {
            if (n < sizeof(line) - 1) line[n++] = text[at];
            at++;
        }
        if (at < len && text[at] == '\n') at++;
        line[n] = '\0';

        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == ' ' ||
                         line[n - 1] == '\t')) {
            line[--n] = '\0';
        }
        p = line;
        while (*p == ' ' || *p == '\t') p++;

        if (p[0] == '[') {
            inSection = SDL_strncasecmp(p, header, headerLen) == 0;
            continue;
        }
        if (!inSection) continue;

        eq = SDL_strchr(p, '=');
        if (eq == NULL) continue;
        *eq = '\0';
        k = p;
        kend = eq - 1;
        while (kend > k && (*kend == ' ' || *kend == '\t')) *kend-- = '\0';
        v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        vend = v + SDL_strlen(v);
        while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t')) *--vend = '\0';

        apply(out, k, v);
    }
}

static void applyScene3d(void *out, const char *key, const char *value) {
    skinScene3dApplyKey((SkinScene3d *)out, key, value);
}

void skinScene3dParseIni(const char *text, size_t len, SkinScene3d *out) {
    if (out == NULL) return;
    skinScene3dClear(out);
    walkSection(text, len, "[Scene3d]", applyScene3d, out);
}

/* ---- [Scene3dPalette] ---- */

/* Each colour's and each number's name, in their order. */
static const char *const kPaletteColourNames[SCENE3D_PAL_COLOURS] = {
#define PALETTE_NAME(key, name, value) name,
    SCENE3D_PALETTE_COLOUR_LIST(PALETTE_NAME)
#undef PALETTE_NAME
};

static const struct {
    const char *name;
    int         at;     /* its place among the numbers */
    int         count;  /* 1, or 3 for LightKey and LightFill */
} kPaletteNumbers[] = {
#define PALETTE_NUMBER(key, name, count, value) \
    { name, SCENE3D_PALN_##key, count },
    SCENE3D_PALETTE_NUMBER_LIST(PALETTE_NUMBER)
#undef PALETTE_NUMBER
};

#define PALETTE_NUMBER_KEYS \
    (sizeof(kPaletteNumbers) / sizeof(kPaletteNumbers[0]))

void skinScene3dPaletteClear(SkinScene3dPalette *out) {
    int i;
    if (out == NULL) return;
    SDL_memset(out, 0, sizeof(*out));
    for (i = 0; i < SCENE3D_PAL_COLOURS; i++) out->colour[i] = SKIN_COLOUR_NONE;
}

/* count numbers apart by commas, spaces or both, each read as parseNumber
   reads one. False unless there are exactly that many. */
static bool parseNumbers(const char *v, int count, double *out) {
    char buf[LINE_MAX_BYTES];
    char *p = buf;
    int   got = 0;
    SDL_strlcpy(buf, v, sizeof(buf));
    while (*p != '\0') {
        char *end;
        double d;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == '\0') break;
        d = SDL_strtod(p, &end);
        if (end == p || !(d == d) || d > 1e30 || d < -1e30) return false;
        if (got == count) return false;
        out[got++] = d;
        p = end;
        if (*p != '\0' && *p != ' ' && *p != '\t' && *p != ',') return false;
    }
    return got == count;
}

bool skinScene3dPaletteApplyKey(SkinScene3dPalette *out, const char *key,
                                const char *value) {
    size_t i;
    if (out == NULL || key == NULL || value == NULL) return false;
    for (i = 0; i < SCENE3D_PAL_COLOURS; i++) {
        if (SDL_strcasecmp(key, kPaletteColourNames[i]) == 0) {
            int32_t rgb = skinParseColour(value);
            if (rgb != SKIN_COLOUR_NONE) out->colour[i] = rgb;
            return true;
        }
    }
    for (i = 0; i < PALETTE_NUMBER_KEYS; i++) {
        double n[3];
        int    c;
        if (SDL_strcasecmp(key, kPaletteNumbers[i].name) != 0) continue;
        if (parseNumbers(value, kPaletteNumbers[i].count, n)) {
            for (c = 0; c < kPaletteNumbers[i].count; c++) {
                out->number[kPaletteNumbers[i].at + c] = n[c];
                out->numberSet[kPaletteNumbers[i].at + c] = 1;
            }
        }
        return true;
    }
    return false;
}

static void applyPalette(void *out, const char *key, const char *value) {
    skinScene3dPaletteApplyKey((SkinScene3dPalette *)out, key, value);
}

void skinScene3dPaletteParseIni(const char *text, size_t len,
                                SkinScene3dPalette *out) {
    if (out == NULL) return;
    skinScene3dPaletteClear(out);
    walkSection(text, len, "[Scene3dPalette]", applyPalette, out);
}

int skinScene3dPaletteCount(const SkinScene3dPalette *in) {
    size_t i;
    int    n = 0;
    if (in == NULL) return 0;
    for (i = 0; i < SCENE3D_PAL_COLOURS; i++) {
        if (in->colour[i] != SKIN_COLOUR_NONE) n++;
    }
    for (i = 0; i < PALETTE_NUMBER_KEYS; i++) {
        if (in->numberSet[kPaletteNumbers[i].at]) n++;
    }
    return n;
}

/* ---- [Scene3dBuildings] ---- */

static const struct {
    const char *key;
    float       min, max;
    bool        whole;
} kBuildingKeys[SKIN_SCENE3D_BUILDINGS] = {
    { "LotSizeMin",   SCENE3D_BUILD_LOT_MIN,    SCENE3D_BUILD_LOT_MAX,    true },
    { "LotSizeMax",   SCENE3D_BUILD_LOT_MIN,    SCENE3D_BUILD_LOT_MAX,    true },
    { "LotSplit",     SCENE3D_BUILD_SPLIT_MIN,  SCENE3D_BUILD_SPLIT_MAX,  true },
    { "FlatRoofs",    SCENE3D_BUILD_SHARE_MIN,  SCENE3D_BUILD_SHARE_MAX,  true },
    { "TankRoofs",    SCENE3D_BUILD_SHARE_MIN,  SCENE3D_BUILD_SHARE_MAX,  true },
    { "PitchedRoofs", SCENE3D_BUILD_SHARE_MIN,  SCENE3D_BUILD_SHARE_MAX,  true },
    { "HutRoofs",     SCENE3D_BUILD_SHARE_MIN,  SCENE3D_BUILD_SHARE_MAX,  true },
    { "WallRun",      SCENE3D_BUILD_WALL_RUN_MIN, SCENE3D_BUILD_WALL_RUN_MAX,
      true },
    { "Storeys",      SCENE3D_BUILD_STOREYS_MIN, SCENE3D_BUILD_STOREYS_MAX,
      true },
    { "Doors",        SCENE3D_BUILD_ODDS_MIN,   SCENE3D_BUILD_ODDS_MAX,   true },
    { "Chimneys",     SCENE3D_BUILD_ODDS_MIN,   SCENE3D_BUILD_ODDS_MAX,   true },
    { "RoofProps",    SCENE3D_BUILD_PROPS_MIN,  SCENE3D_BUILD_PROPS_MAX,  true },
    { "RubbleSpill",  SCENE3D_BUILD_SPILL_MIN,  SCENE3D_BUILD_SPILL_MAX,  false },
    { "RubbleAmount", SCENE3D_BUILD_AMOUNT_MIN, SCENE3D_BUILD_AMOUNT_MAX, false },
    { "PieceWeathering", SCENE3D_BUILD_WEATHER_MIN, SCENE3D_BUILD_WEATHER_MAX,
      true },
    { "PieceWeatheringAmount", SCENE3D_BUILD_WEATHERING_MIN,
      SCENE3D_BUILD_WEATHERING_MAX, false },
    { "ChimneySmoke", SCENE3D_BUILD_SMOKE_MIN, SCENE3D_BUILD_SMOKE_MAX, false },
    { "RoofRim",      SCENE3D_BUILD_RIM_MIN,   SCENE3D_BUILD_RIM_MAX,   false },
    { "RoofTones",    SCENE3D_BUILD_TONES_MIN, SCENE3D_BUILD_TONES_MAX, false },
};

void skinScene3dBuildingsClear(SkinScene3dBuildings *out) {
    int i;
    if (out == NULL) return;
    for (i = 0; i < SKIN_SCENE3D_BUILDINGS; i++) {
        out->value[i] = SKIN_NUMBER_NONE;
    }
}

bool skinScene3dBuildingsApplyKey(SkinScene3dBuildings *out, const char *key,
                                  const char *value) {
    int i;
    if (out == NULL || key == NULL || value == NULL) return false;
    for (i = 0; i < SKIN_SCENE3D_BUILDINGS; i++) {
        float n;
        if (SDL_strcasecmp(key, kBuildingKeys[i].key) != 0) continue;
        if (i == SKIN_BUILD_PIECE_WEATHERING &&
            (SDL_strcasecmp(value, "On") == 0 ||
             SDL_strcasecmp(value, "Off") == 0)) {
            /* A switch, by its word. */
            out->value[i] = SDL_strcasecmp(value, "On") == 0 ? 1.0f : 0.0f;
        } else if (parseNumber(value, &n)) {
            if (kBuildingKeys[i].whole) n = SDL_floorf(n + 0.5f);
            if (n < kBuildingKeys[i].min) n = kBuildingKeys[i].min;
            if (n > kBuildingKeys[i].max) n = kBuildingKeys[i].max;
            out->value[i] = n;
        }
        return true;
    }
    return false;
}

static void applyBuildings(void *out, const char *key, const char *value) {
    skinScene3dBuildingsApplyKey((SkinScene3dBuildings *)out, key, value);
}

void skinScene3dBuildingsParseIni(const char *text, size_t len,
                                  SkinScene3dBuildings *out) {
    if (out == NULL) return;
    skinScene3dBuildingsClear(out);
    walkSection(text, len, "[Scene3dBuildings]", applyBuildings, out);
}

int skinScene3dBuildingsCount(const SkinScene3dBuildings *in) {
    int i, n = 0;
    if (in == NULL) return 0;
    for (i = 0; i < SKIN_SCENE3D_BUILDINGS; i++) {
        if (SKIN_NUMBER_SET(in->value[i])) n++;
    }
    return n;
}

/* ---- [Scene3dCover] ---- */

/* Each kind's word and each ground's, from scene3d_pieces.h's lists. */
static const char *const kCoverWords[SCENE3D_COVERS] = {
#define COVER_WORD(key, name, word, grounds) word,
    SCENE3D_COVER_LIST(COVER_WORD)
#undef COVER_WORD
};
static const char *const kCoverGroundWords[SCENE3D_COVER_GROUNDS] = {
#define COVER_GROUND_WORD(key, word) word,
    SCENE3D_COVER_GROUND_LIST(COVER_GROUND_WORD)
#undef COVER_GROUND_WORD
};

void skinScene3dCoverClear(SkinScene3dCover *out) {
    int k;
    if (out == NULL) return;
    for (k = 0; k < SCENE3D_COVERS; k++) {
        out->kind[k].density = SKIN_NUMBER_NONE;
        out->kind[k].size = SKIN_NUMBER_NONE;
        out->kind[k].spread = SKIN_NUMBER_NONE;
        out->kind[k].grounds = SKIN_CHOICE_NONE;
    }
}

/* Ground names apart by commas or spaces, or None, as SCENE3D_COVER_ON
   bits. False where a name is not a ground. */
static bool parseGrounds(const char *v, int32_t *out) {
    char     buf[LINE_MAX_BYTES];
    char    *p = buf;
    uint32_t bits = 0u;
    SDL_strlcpy(buf, v, sizeof(buf));
    if (SDL_strcasecmp(buf, "None") == 0) {
        *out = 0;
        return true;
    }
    while (*p != '\0') {
        char *end;
        int   g;
        bool  found = false;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == '\0') break;
        end = p;
        while (*end != '\0' && *end != ' ' && *end != '\t' && *end != ',') end++;
        for (g = 0; g < SCENE3D_COVER_GROUNDS && !found; g++) {
            const char *word = kCoverGroundWords[g];
            size_t      n = SDL_strlen(word);
            if ((size_t)(end - p) == n && SDL_strncasecmp(p, word, n) == 0) {
                bits |= 1u << g;
                found = true;
            }
        }
        if (!found) return false;
        p = end;
    }
    *out = (int32_t)bits;
    return true;
}

bool skinScene3dCoverApplyKey(SkinScene3dCover *out, const char *key,
                              const char *value) {
    static const struct {
        const char *what;
        float       min, max;
    } kParts[3] = {
        { "Density", SCENE3D_COVER_DENSITY_MIN, SCENE3D_COVER_DENSITY_MAX },
        { "Size",    SCENE3D_COVER_SIZE_MIN,    SCENE3D_COVER_SIZE_MAX },
        { "Spread",  SCENE3D_COVER_SPREAD_MIN,  SCENE3D_COVER_SPREAD_MAX },
    };
    int k;
    if (out == NULL || key == NULL || value == NULL) return false;
    for (k = 0; k < SCENE3D_COVERS; k++) {
        const char *word = kCoverWords[k];
        size_t      n = SDL_strlen(word);
        const char *rest;
        int         i;
        if (SDL_strncasecmp(key, word, n) != 0) continue;
        rest = key + n;
        if (SDL_strcasecmp(rest, "Grounds") == 0) {
            int32_t bits;
            if (parseGrounds(value, &bits)) out->kind[k].grounds = bits;
            return true;
        }
        for (i = 0; i < 3; i++) {
            float f;
            float *at = i == 0 ? &out->kind[k].density
                        : i == 1 ? &out->kind[k].size
                                 : &out->kind[k].spread;
            if (SDL_strcasecmp(rest, kParts[i].what) != 0) continue;
            if (parseNumber(value, &f)) {
                if (f < kParts[i].min) f = kParts[i].min;
                if (f > kParts[i].max) f = kParts[i].max;
                *at = f;
            }
            return true;
        }
    }
    return false;
}

static void applyCover(void *out, const char *key, const char *value) {
    skinScene3dCoverApplyKey((SkinScene3dCover *)out, key, value);
}

void skinScene3dCoverParseIni(const char *text, size_t len,
                              SkinScene3dCover *out) {
    if (out == NULL) return;
    skinScene3dCoverClear(out);
    walkSection(text, len, "[Scene3dCover]", applyCover, out);
}

int skinScene3dCoverCount(const SkinScene3dCover *in) {
    int k, n = 0;
    if (in == NULL) return 0;
    for (k = 0; k < SCENE3D_COVERS; k++) {
        if (SKIN_NUMBER_SET(in->kind[k].density)) n++;
        if (SKIN_NUMBER_SET(in->kind[k].size)) n++;
        if (SKIN_NUMBER_SET(in->kind[k].spread)) n++;
        if (in->kind[k].grounds != SKIN_CHOICE_NONE) n++;
    }
    return n;
}

/* ---- The key names, for a tool that checks a skin ---- */

const char *skinScene3dKeyName(int index) {
    if (index < 0 || (size_t)index >= SCENE3D_KEY_COUNT) return NULL;
    return kScene3dKeys[index].key;
}

const char *const *skinScene3dKeyWords(int index) {
    if (index < 0 || (size_t)index >= SCENE3D_KEY_COUNT) return NULL;
    return kScene3dKeys[index].words;
}

const char *skinScene3dPaletteKeyName(int index) {
    if (index < 0) return NULL;
    if (index < SCENE3D_PAL_COLOURS) return kPaletteColourNames[index];
    index -= SCENE3D_PAL_COLOURS;
    if ((size_t)index >= PALETTE_NUMBER_KEYS) return NULL;
    return kPaletteNumbers[index].name;
}

const char *skinScene3dBuildingsKeyName(int index) {
    if (index < 0 || index >= SKIN_SCENE3D_BUILDINGS) return NULL;
    return kBuildingKeys[index].key;
}

const char *skinScene3dCoverWord(int index) {
    if (index < 0 || index >= SCENE3D_COVERS) return NULL;
    return kCoverWords[index];
}

const char *skinScene3dCoverGroundWord(int index) {
    if (index < 0 || index >= SCENE3D_COVER_GROUNDS) return NULL;
    return kCoverGroundWords[index];
}
