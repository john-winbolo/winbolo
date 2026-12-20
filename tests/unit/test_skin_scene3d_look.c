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
 * A skin's look of the 3D view's world from its skin.ini:
 * the look (Look), the miniature look's palette
 * ([Scene3dPalette]), its named materials (WallMaterial and
 * the rest) and the view's blurs a skin may choose
 * (FocusBlur, FocusBlurStrength, SightBlur) with the dim
 * (SightDim), read by the
 * skin source and by the text reader Scene3dShot uses, and
 * what each puts in a look and a frame.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "skin_scene3d.h"
#include "skin_source.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_palette.h"
#include "scene3d/scene3d_palette_names.h"

#define LOOK_TEST_DIR "skin_scene3d_look_test_dir"

static const char kPaletteIni[] =
    "[Skin]\n"
    "Name=Palette Test\n"
    "\n"
    "[Scene3d]\n"
    "Look=Miniature\n"
    "Grass=#010203\n"                 /* the [Scene3d] grass, not the palette's */
    "\n"
    "[Scene3dPalette]\n"
    "Grass=#102030\n"
    "roofslate = 405060\n"            /* case and spaces */
    "DustColour=0x708090\n"
    "Brick=#12345\n"                  /* five digits: left built-in */
    "Ceiling=0.6\n"
    "GradeColour=-0.1\n"              /* below nothing is a number too */
    "LightKey=1.2, 1.1,0.9\n"         /* three numbers */
    "LightFill=1, 1\n"                /* two: left built-in */
    "FinishRough=rough\n"             /* not a number: left built-in */
    "Unknown=#ffffff\n"               /* not an entry */
    "\n"
    "[Scene3dPaletteOld]\n"
    "Moss=#ffffff\n";                 /* another section */

/* The palette's colour i as 0xRRGGBB. */
static int32_t paletteRgb(const Scene3dPalette *p, int i) {
    return (int32_t)((p->colour[i][0] << 16) | (p->colour[i][1] << 8) |
                     p->colour[i][2]);
}

static int checkPaletteSection(const SkinScene3dPalette *s, const char *label) {
    int i;
    UT_ASSERT_MSG(s->colour[SCENE3D_PALI_GRASS] == 0x102030,
                  "%s: Grass is %06x", label,
                  (unsigned)s->colour[SCENE3D_PALI_GRASS]);
    UT_ASSERT_MSG(s->colour[SCENE3D_PALI_ROOF_SLATE] == 0x405060,
                  "%s: RoofSlate is %06x", label,
                  (unsigned)s->colour[SCENE3D_PALI_ROOF_SLATE]);
    UT_ASSERT_MSG(s->colour[SCENE3D_PALI_DUST_COLOUR] == 0x708090,
                  "%s: DustColour is %06x", label,
                  (unsigned)s->colour[SCENE3D_PALI_DUST_COLOUR]);
    UT_ASSERT_MSG(s->colour[SCENE3D_PALI_BRICK] == SKIN_COLOUR_NONE,
                  "%s: five digits read as a colour", label);
    UT_ASSERT_MSG(s->colour[SCENE3D_PALI_MOSS] == SKIN_COLOUR_NONE,
                  "%s: a key in another section was read", label);
    UT_ASSERT(s->numberSet[SCENE3D_PALN_CEILING] &&
              s->number[SCENE3D_PALN_CEILING] == 0.6);
    UT_ASSERT(s->numberSet[SCENE3D_PALN_GRADE_COLOUR] &&
              s->number[SCENE3D_PALN_GRADE_COLOUR] == -0.1);
    for (i = 0; i < 3; i++) {
        static const double want[3] = {1.2, 1.1, 0.9};
        UT_ASSERT_MSG(s->numberSet[SCENE3D_PALN_LIGHT_KEY + i] &&
                          s->number[SCENE3D_PALN_LIGHT_KEY + i] == want[i],
                      "%s: LightKey's number %d", label, i);
        UT_ASSERT_MSG(!s->numberSet[SCENE3D_PALN_LIGHT_FILL + i],
                      "%s: two numbers read as LightFill", label);
    }
    UT_ASSERT_MSG(!s->numberSet[SCENE3D_PALN_FINISH_ROUGH],
                  "%s: 'rough' read as a number", label);
    UT_ASSERT_MSG(skinScene3dPaletteCount(s) == 6, "%s: %d entries set, want 6",
                  label, skinScene3dPaletteCount(s));
    return 0;
}

/* The [Scene3dPalette] section, from text and from a folder skin, and the
 * palette it makes. */
int run_skin_scene3d_palette(void) {
    SkinScene3dPalette fromText, none;
    SkinScene3d scene3d;
    SkinInfo info;
    SkinSource *src;
    Scene3dLook look;
    Scene3dGpuFrame frame;
    char path[512];
    int rc;

    /* Each colour is listed at its own number, and only those listed are
     * entries. */
#define PALETTE_AT(key, name, value)                                          \
    UT_ASSERT_MSG(strcmp(skinScene3dPaletteKeyName(SCENE3D_PALI_##key),       \
                         name) == 0,                                          \
                  "%s is listed where %s belongs",                            \
                  skinScene3dPaletteKeyName(SCENE3D_PALI_##key), name);
    SCENE3D_PALETTE_COLOUR_LIST(PALETTE_AT)
#undef PALETTE_AT
    skinScene3dPaletteClear(&none);
    UT_ASSERT(skinScene3dPaletteApplyKey(&none, "FxCraterSmoke", "#010203"));
    UT_ASSERT(none.colour[SCENE3D_PALI_FX_CRATER_SMOKE] == 0x010203);
    UT_ASSERT(!skinScene3dPaletteApplyKey(&none, "BarkPale", "#010203"));
    UT_ASSERT(!skinScene3dPaletteApplyKey(&none, "TankOlive", "#010203"));

    /* Nothing given: every entry absent. */
    skinScene3dPaletteParseIni(NULL, 0, &none);
    UT_ASSERT(skinScene3dPaletteCount(&none) == 0);
    UT_ASSERT(none.colour[SCENE3D_PALI_GRASS] == SKIN_COLOUR_NONE);
    skinSourceReadIni(NULL, &info);
    UT_ASSERT(skinScene3dPaletteCount(&info.scene3dPalette) == 0);

    skinScene3dPaletteParseIni(kPaletteIni, sizeof(kPaletteIni) - 1,
                               &fromText);
    rc = checkPaletteSection(&fromText, "text");
    if (rc != 0) return rc;
    /* [Scene3d]'s Grass is its own. */
    skinScene3dParseIni(kPaletteIni, sizeof(kPaletteIni) - 1, &scene3d);
    UT_ASSERT(scene3d.grass == 0x010203);
    UT_ASSERT(scene3d.look == SKIN_LOOK_MINIATURE);

    /* The skin source reads the same from a folder. */
    if (!SDL_CreateDirectory(LOOK_TEST_DIR)) {
        UT_FAIL("SDL_CreateDirectory('%s') failed", LOOK_TEST_DIR);
    }
    snprintf(path, sizeof(path), "%s/skin.ini", LOOK_TEST_DIR);
    if (!SDL_SaveFile(path, kPaletteIni, sizeof(kPaletteIni) - 1)) {
        SDL_RemovePath(LOOK_TEST_DIR);
        UT_FAIL("writing '%s' failed", path);
    }
    src = skinSourceOpen(LOOK_TEST_DIR);
    if (src != NULL) {
        skinSourceReadIni(src, &info);
        skinSourceClose(src);
    }
    SDL_RemovePath(path);
    SDL_RemovePath(LOOK_TEST_DIR);
    UT_ASSERT_MSG(src != NULL, "skinSourceOpen('%s') failed", LOOK_TEST_DIR);
    rc = checkPaletteSection(&info.scene3dPalette, "folder");
    if (rc != 0) return rc;

    /* The palette it makes: the built-in one but for what it names. */
    scene3dLookFromSkin(&look, &info.scene3d);
    scene3dLookSetPalette(&look, &info.scene3dPalette);
    UT_ASSERT(look.havePalette);
    UT_ASSERT(scene3dLookPalette(&look) == &look.palette);
    UT_ASSERT(paletteRgb(&look.palette, SCENE3D_PALI_GRASS) == 0x102030);
    UT_ASSERT(paletteRgb(&look.palette, SCENE3D_PALI_ROOF_SLATE) == 0x405060);
    {
        static const uint8_t brick[3] = {SCENE3D_PAL_BRICK};
        UT_ASSERT(memcmp(look.palette.colour[SCENE3D_PALI_BRICK], brick, 3) ==
                  0);
    }
    UT_ASSERT(look.palette.number[SCENE3D_PALN_CEILING] == 0.6);
    UT_ASSERT(look.palette.number[SCENE3D_PALN_FINISH_ROUGH] ==
              SCENE3D_FINISH_ROUGH);
    UT_ASSERT(look.palette.number[SCENE3D_PALN_LIGHT_KEY + 1] == 1.1);
    memset(&frame, 0, sizeof frame);
    scene3dLookFrame(&look, &frame, 10.0f);
    UT_ASSERT(frame.palette == &look.palette);
    UT_ASSERT(frame.style == SCENE3D_STYLE_MINIATURE);

    /* A section that names only built-in values changes nothing. */
    skinScene3dPaletteParseIni("[Scene3dPalette]\nCeiling=0.45\nMoss=#6e7442\n",
                               43, &fromText);
    UT_ASSERT(skinScene3dPaletteCount(&fromText) == 2);
    scene3dLookSetPalette(&look, &fromText);
    UT_ASSERT(!look.havePalette);
    UT_ASSERT(scene3dLookPalette(&look) == NULL);
    scene3dLookSetPalette(&look, NULL);
    UT_ASSERT(scene3dPaletteIsBuiltIn(&look.palette));
    return 0;
}

/* The built-in palette is scene3d_palette.h's, entry by entry, and every
 * entry has its own name. */
int run_scene3d_palette_built_in(void) {
    static const char *const names[] = {
#define NAME(key, name, value) name,
        SCENE3D_PALETTE_COLOUR_LIST(NAME)
#undef NAME
#define NAME(key, name, count, value) name,
        SCENE3D_PALETTE_NUMBER_LIST(NAME)
#undef NAME
    };
    Scene3dPalette p;
    size_t i, j;

    scene3dPaletteBuiltIn(&p);
    UT_ASSERT(scene3dPaletteIsBuiltIn(&p));
    UT_ASSERT(scene3dPaletteIsBuiltIn(NULL));
    UT_ASSERT(memcmp(&p, &kScene3dPaletteBuiltIn, sizeof p) == 0);
#define COLOUR(key, name, value)                                          \
    {                                                                     \
        static const uint8_t want[3] = {value};                           \
        UT_ASSERT_MSG(memcmp(p.colour[SCENE3D_PALI_##key], want, 3) == 0, \
                      "%s is not scene3d_palette.h's", name);             \
    }
    SCENE3D_PALETTE_COLOUR_LIST(COLOUR)
#undef COLOUR
#define NUMBER(key, name, count, value)                                   \
    {                                                                     \
        static const double want[count] = {value};                        \
        UT_ASSERT_MSG(memcmp(&p.number[SCENE3D_PALN_##key], want,         \
                             sizeof want) == 0,                           \
                      "%s is not scene3d_palette.h's", name);             \
    }
    SCENE3D_PALETTE_NUMBER_LIST(NUMBER)
#undef NUMBER
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        for (j = i + 1; j < sizeof names / sizeof names[0]; j++) {
            UT_ASSERT_MSG(SDL_strcasecmp(names[i], names[j]) != 0,
                          "%s named twice", names[i]);
        }
    }
    p.colour[SCENE3D_PALI_FOAM][1]++;
    UT_ASSERT(!scene3dPaletteIsBuiltIn(&p));
    return 0;
}

/* The named materials and the view's blurs a skin may choose, in
 * [Scene3d]. */
int run_skin_scene3d_materials(void) {
    static const char ini[] =
        "[Scene3d]\n"
        "WallMaterial=Render\n"
        "roofmaterial = PLAIN\n"
        "FlatRoofMaterial=Plain\n"
        "StoneMaterial=Marble\n"           /* not one of its names */
        "RoadMaterial=Plain\n"
        "PavingMaterial=Slabs\n"           /* the built-in, named */
        "DeckMaterial=Tiles\n"             /* another slot's name */
        "FocusBlur=depth\n"
        "FocusBlurStrength=5\n"            /* over its range */
        "SightBlur=0.5\n"
        "SightDim=1.5\n";                 /* over its range */
    SkinScene3d s;
    Scene3dLook look;
    Scene3dGpuFrame frame;

    skinScene3dParseIni("[Scene3d]\nLook=Plain\n", 21, &s);
    UT_ASSERT(s.material[SCENE3D_MATSLOT_WALL] == SKIN_CHOICE_NONE);
    UT_ASSERT(s.focusBlur == SKIN_CHOICE_NONE);
    UT_ASSERT(!SKIN_NUMBER_SET(s.sightBlur));
    UT_ASSERT(!SKIN_NUMBER_SET(s.sightDim));
    UT_ASSERT(!SKIN_NUMBER_SET(s.focusBlurStrength));

    skinScene3dParseIni(ini, sizeof(ini) - 1, &s);
    UT_ASSERT_MSG(s.material[SCENE3D_MATSLOT_WALL] == 1, "Wall is %d",
                  (int)s.material[SCENE3D_MATSLOT_WALL]);
    UT_ASSERT(s.material[SCENE3D_MATSLOT_ROOF] == 1);
    UT_ASSERT(s.material[SCENE3D_MATSLOT_FLAT_ROOF] == 1);
    UT_ASSERT_MSG(s.material[SCENE3D_MATSLOT_STONE] == SKIN_CHOICE_NONE,
                  "'Marble' read as a material");
    UT_ASSERT(s.material[SCENE3D_MATSLOT_ROAD] == 1);
    UT_ASSERT(s.material[SCENE3D_MATSLOT_PAVING] == 0);
    UT_ASSERT_MSG(s.material[SCENE3D_MATSLOT_DECK] == SKIN_CHOICE_NONE,
                  "a roof's material read as a deck's");
    UT_ASSERT(s.focusBlur == SCENE3D_FOCUS_DEPTH);
    UT_ASSERT(s.focusBlurStrength == SKIN_SCENE3D_FOCUS_STRENGTH_MAX);
    UT_ASSERT(s.sightBlur == 0.5f);
    UT_ASSERT(s.sightDim == SKIN_SCENE3D_SIGHT_DIM_MAX);
    UT_ASSERT_MSG(skinScene3dCount(&s) == 9, "%d entries set, want 9",
                  skinScene3dCount(&s));

    /* The look and the frame take the materials; the built-in is 0. */
    scene3dLookFromSkin(&look, &s);
    UT_ASSERT(look.materials[SCENE3D_MATSLOT_WALL] == 1);
    UT_ASSERT(look.materials[SCENE3D_MATSLOT_STONE] == 0);
    UT_ASSERT(look.materials[SCENE3D_MATSLOT_PAVING] == 0);
    UT_ASSERT(!scene3dLookIsBuiltIn(&look));
    memset(&frame, 0, sizeof frame);
    scene3dLookFrame(&look, &frame, 10.0f);
    UT_ASSERT(frame.materials[SCENE3D_MATSLOT_ROAD] == 1);
    UT_ASSERT(frame.materials[SCENE3D_MATSLOT_DECK] == 0);
    /* Naming only the built-in materials changes nothing. */
    skinScene3dParseIni("[Scene3d]\nWallMaterial=Brick\nDeckMaterial=Planks\n",
                        49, &s);
    scene3dLookFromSkin(&look, &s);
    UT_ASSERT(scene3dLookIsBuiltIn(&look));
    return 0;
}
