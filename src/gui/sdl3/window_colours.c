/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Name:          window_colours.c
 * Purpose:       See window_colours.h.
 */

#include "window_colours.h"

#include <stdbool.h>
#include <stdint.h>

#include "skin_source.h"     /* the active skin's [WindowPalette] section */
#include "platform_types.h"  /* BOLO_STATIC_ASSERT */

static const Uint32 kBuiltIn[WINDOW_COLOUR_COUNT] = {
    0x00ff00u,  /* bars */
    0x000000u,  /* bar boxes */
    0x000000u,  /* panels */
    0xc8c8c8u   /* text */
};

BOLO_STATIC_ASSERT(sizeof(kBuiltIn) / sizeof(kBuiltIn[0]) ==
                       WINDOW_COLOUR_COUNT,
                   window_colours_builtin_covers_every_colour);

/* The built-ins with the active skin's entries laid over them, and the skin
   that was read to build it. Pulled by the skin source's serial, as
   map_colours.c pulls its table, and under the same lock, so a skin changed
   or closed on another thread is never read half way. */
static Uint32   s_colour[WINDOW_COLOUR_COUNT];
static uint64_t s_serial;
static bool     s_haveColours;

static void colourApply(WindowColour which, int32_t rgb) {
    if (rgb != SKIN_COLOUR_NONE) {
        s_colour[which] = (Uint32)rgb & 0xffffffu;
    }
}

static SDL_Color colourFrom(Uint32 rgb) {
    SDL_Color c;
    c.r = (Uint8)((rgb >> 16) & 0xffu);
    c.g = (Uint8)((rgb >> 8) & 0xffu);
    c.b = (Uint8)(rgb & 0xffu);
    c.a = 255;
    return c;
}

static WindowColour clampWhich(WindowColour which) {
    if ((int)which < 0 || which >= WINDOW_COLOUR_COUNT) {
        return WINDOW_COLOUR_BARS;
    }
    return which;
}

SDL_Color windowColourBuiltIn(WindowColour which) {
    return colourFrom(kBuiltIn[clampWhich(which)]);
}

SDL_Color windowColour(WindowColour which) {
    SkinSource *src;
    uint64_t    serial;
    Uint32      rgb;
    int         i;

    which = clampWhich(which);
    skinSourceLock();
    src    = skinGetActiveSource();
    serial = (src != NULL) ? skinSourceSerial(src) : 0;

    if (!s_haveColours || serial != s_serial) {
        for (i = 0; i < WINDOW_COLOUR_COUNT; i++) s_colour[i] = kBuiltIn[i];

        /* No skin is the built-in assets, and a skin with no ini or no
           [WindowPalette] reads back every entry absent: both keep the
           built-ins. */
        if (src != NULL) {
            SkinInfo info;
            skinSourceReadIni(src, &info);
            colourApply(WINDOW_COLOUR_BARS,      info.windowPalette.bars);
            colourApply(WINDOW_COLOUR_BAR_BOXES, info.windowPalette.barBoxes);
            colourApply(WINDOW_COLOUR_PANELS,    info.windowPalette.panels);
            colourApply(WINDOW_COLOUR_TEXT,      info.windowPalette.text);
        }

        s_serial      = serial;
        s_haveColours = true;
    }
    rgb = s_colour[which];
    skinSourceUnlock();
    return colourFrom(rgb);
}
