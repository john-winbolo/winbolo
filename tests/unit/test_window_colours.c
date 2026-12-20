/*
 * The classic window's status colours and their [WindowPalette] section
 * (test_window_colours.c).
 *
 * window_colours.c hands the status column its bar, fill and text colours:
 * the built-in green, black and grey unless the active skin's skin.ini names
 * others. These cases pin the section's parsing (the key names, the colour
 * spellings, black as a value, a bad value leaving its key alone, the section
 * kept apart from [MapPalette]), the built-in colours being exactly the
 * classic window's green, black and grey, and the table following the
 * active skin as it is loaded, changed and unloaded.
 */

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "skin_source.h"
#include "window_colours.h"

#define WINDOW_SKIN_DIR   "window_colours_test_skin"
#define WINDOW_PLAIN_DIR  "window_colours_test_plain"

/* A colour as one number, for reporting and for "these two agree". */
static unsigned long rgbOf(SDL_Color c) {
    return ((unsigned long)c.r << 16) | ((unsigned long)c.g << 8) |
           (unsigned long)c.b;
}

static bool writeSkin(const char *dir, const char *ini) {
    char path[512];
    if (!SDL_CreateDirectory(dir)) return false;
    snprintf(path, sizeof(path), "%s/skin.ini", dir);
    return SDL_SaveFile(path, ini, strlen(ini));
}

static void removeSkin(const char *dir) {
    char path[512];
    snprintf(path, sizeof(path), "%s/skin.ini", dir);
    remove(path);
    SDL_RemovePath(dir);
}

/* Each colour against the classic window's own, which show when no skin
 * sets one. */
static int checkBuiltIns(const char *label) {
    static const unsigned long want[WINDOW_COLOUR_COUNT] = {
        0x00ff00ul,  /* bars */
        0x000000ul,  /* bar boxes */
        0x000000ul,  /* panels */
        0xc8c8c8ul   /* text */
    };
    int i;
    for (i = 0; i < WINDOW_COLOUR_COUNT; i++) {
        SDL_Color c = windowColour((WindowColour)i);
        UT_ASSERT_MSG(rgbOf(c) == want[i] && c.a == 255,
                      "%s: colour %d is %06lx alpha %d, want %06lx alpha 255",
                      label, i, rgbOf(c), c.a, want[i]);
        UT_ASSERT_MSG(rgbOf(windowColourBuiltIn((WindowColour)i)) == want[i],
                      "%s: built-in %d is %06lx, want %06lx", label, i,
                      rgbOf(windowColourBuiltIn((WindowColour)i)), want[i]);
    }
    return 0;
}

static int checkParse(void) {
    char ini[] =
        "[Skin]\n"
        "Name=Window Skin\n"
        "\n"
        "[MapPalette]\n"
        "Bars=#123456\n"            /* a [WindowPalette] key in another section */
        "Grass=#010101\n"
        "\n"
        "[WindowPalette]\n"
        "Bars=#eeeeee\n"            /* the documented spelling */
        "barboxes=0x0A0B0C\n"       /* key case ignored; 0x and upper case */
        "Panels=000000\n"           /* bare; black is a colour, not absent */
        "Text=grey\n"               /* not a colour: left at absent */
        "Grass=#ffffff\n"           /* a [MapPalette] key here is not read */
        "\n"
        "[SomethingElse]\n"
        "Text=#ffffff\n";           /* a section we do not know is skipped */
    SkinInfo info;
    int i;

    /* Nothing parsed: every entry absent, so the built-ins stand. */
    skinSourceParseIniText(NULL, &info);
    UT_ASSERT_MSG(info.windowPalette.bars == SKIN_COLOUR_NONE &&
                  info.windowPalette.barBoxes == SKIN_COLOUR_NONE &&
                  info.windowPalette.panels == SKIN_COLOUR_NONE &&
                  info.windowPalette.text == SKIN_COLOUR_NONE,
                  "an empty ini set a [WindowPalette] entry");

    skinSourceParseIniText(ini, &info);
    UT_ASSERT_MSG(strcmp(info.name, "Window Skin") == 0,
                  "Name is '%s'", info.name);
    UT_ASSERT_MSG(info.windowPalette.bars == 0xeeeeee,
                  "Bars is %06x, want eeeeee", info.windowPalette.bars);
    UT_ASSERT_MSG(info.windowPalette.barBoxes == 0x0a0b0c,
                  "BarBoxes is %06x, want 0a0b0c",
                  info.windowPalette.barBoxes);
    UT_ASSERT_MSG(info.windowPalette.panels == 0,
                  "Panels is %d, want 0: black has to survive as a value",
                  info.windowPalette.panels);
    UT_ASSERT_MSG(info.windowPalette.text == SKIN_COLOUR_NONE,
                  "Text is %d: 'grey' or the unknown section's line was read",
                  info.windowPalette.text);
    UT_ASSERT_MSG(info.mapPalette.grass == 0x010101,
                  "[MapPalette] Grass is %06x, want 010101: a [WindowPalette] "
                  "line reached it", info.mapPalette.grass);

    /* The key list names every entry, in the order the struct holds them,
       and ends. */
    UT_ASSERT(strcmp(skinWindowPaletteKeyName(0), "Bars") == 0);
    UT_ASSERT(strcmp(skinWindowPaletteKeyName(1), "BarBoxes") == 0);
    UT_ASSERT(strcmp(skinWindowPaletteKeyName(2), "Panels") == 0);
    UT_ASSERT(strcmp(skinWindowPaletteKeyName(3), "Text") == 0);
    UT_ASSERT(skinWindowPaletteKeyName(4) == NULL);
    UT_ASSERT(skinWindowPaletteKeyName(-1) == NULL);
    for (i = 0; skinWindowPaletteKeyName(i) != NULL; i++) {
        char text[128];
        SkinInfo one;
        snprintf(text, sizeof(text), "[WindowPalette]\n%s=#102030\n",
                 skinWindowPaletteKeyName(i));
        skinSourceParseIniText(text, &one);
        UT_ASSERT_MSG(((const int32_t *)&one.windowPalette)[i] == 0x102030,
                      "[WindowPalette] %s did not land in entry %d",
                      skinWindowPaletteKeyName(i), i);
    }
    UT_ASSERT(i == (int)(sizeof(SkinWindowPalette) / sizeof(int32_t)));
    return 0;
}

static int checkActive(void) {
    int rc;

    /* No skin: the built-ins. */
    skinSetActive("");
    rc = checkBuiltIns("no skin");
    if (rc != 0) return rc;

    if (!writeSkin(WINDOW_SKIN_DIR,
                   "[WindowPalette]\nBars=#eeeeee\nText=#eeeeee\n"
                   "Panels=#222222\n") ||
        !writeSkin(WINDOW_PLAIN_DIR, "[Skin]\nName=Plain\n")) {
        UT_FAIL("could not write the test skins");
    }

    /* A skin that names three: those three, and the built-in fourth. */
    UT_ASSERT(skinSetActiveFromPath("user:window", WINDOW_SKIN_DIR));
    UT_ASSERT_MSG(rgbOf(windowColour(WINDOW_COLOUR_BARS)) == 0xeeeeee,
                  "bars %06lx", rgbOf(windowColour(WINDOW_COLOUR_BARS)));
    UT_ASSERT_MSG(rgbOf(windowColour(WINDOW_COLOUR_TEXT)) == 0xeeeeee,
                  "text %06lx", rgbOf(windowColour(WINDOW_COLOUR_TEXT)));
    UT_ASSERT_MSG(rgbOf(windowColour(WINDOW_COLOUR_PANELS)) == 0x222222,
                  "panels %06lx", rgbOf(windowColour(WINDOW_COLOUR_PANELS)));
    UT_ASSERT_MSG(rgbOf(windowColour(WINDOW_COLOUR_BAR_BOXES)) == 0x000000,
                  "bar boxes %06lx: an unnamed key did not keep its built-in",
                  rgbOf(windowColour(WINDOW_COLOUR_BAR_BOXES)));

    /* Changed to a skin with no [WindowPalette]: every colour back. */
    UT_ASSERT(skinSetActiveFromPath("user:plain", WINDOW_PLAIN_DIR));
    rc = checkBuiltIns("changed to a skin without the section");
    if (rc != 0) return rc;

    /* Back to the first, then unloaded: the table follows both ways. */
    UT_ASSERT(skinSetActiveFromPath("user:window", WINDOW_SKIN_DIR));
    UT_ASSERT(rgbOf(windowColour(WINDOW_COLOUR_BARS)) == 0xeeeeee);
    skinSetActive("");
    return checkBuiltIns("unloaded");
}

int run_window_colours_skin(void) {
    int rc = checkParse();
    if (rc == 0) rc = checkActive();

    /* The registry is global: leave it on the built-in assets. */
    skinSetActive("");
    removeSkin(WINDOW_SKIN_DIR);
    removeSkin(WINDOW_PLAIN_DIR);
    return rc;
}
