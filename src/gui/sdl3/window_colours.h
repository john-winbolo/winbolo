/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Window Colours
 *Filename:      window_colours.h
 *Purpose:
 *  The colours the classic window's status column draws in
 *  where it draws rather than shows the skin's pictures:
 *  the green stock bars, the black under the three status
 *  panels, the bar boxes and the builder's box, and the
 *  grey of the kills and deaths, the newswire and the
 *  panels' pillbox and base numbers.
 *
 *  A skin may replace any of them through the
 *  [WindowPalette] section of its skin.ini; see
 *  docs/SKINS.md. Entry by entry, and noticed by the skin
 *  source's serial as map_colours notices a [MapPalette],
 *  so nothing has to be told when a skin changes and a
 *  skin that is unloaded gives the built-ins back.
 *
 *  SDL and skin_source.h only, because the log viewer
 *  draws the same status column and links this too.
 *********************************************************/

#ifndef WINBOLO_WINDOW_COLOURS_H
#define WINBOLO_WINDOW_COLOURS_H

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum WindowColour {
    WINDOW_COLOUR_BARS = 0,  /* the tank's and the base's stock bars */
    WINDOW_COLOUR_BAR_BOXES, /* behind the bars, in their two boxes */
    WINDOW_COLOUR_PANELS,    /* the status panels, an emptied slot in them
                                and the builder's box */
    WINDOW_COLOUR_TEXT,      /* kills, deaths, newswire, panel numbers */
    WINDOW_COLOUR_COUNT
} WindowColour;

/*********************************************************
 *NAME:          windowColour
 *PURPOSE:
 *  One of the colours above, opaque, after the active
 *  skin's [WindowPalette].
 *
 *ARGUMENTS:
 *  which - the colour; outside the list it is the bars'
 *********************************************************/
SDL_Color windowColour(WindowColour which);

/*********************************************************
 *NAME:          windowColourBuiltIn
 *PURPOSE:
 *  The colour with no skin, as the game has always drawn
 *  it: green bars, black fills, grey 200 text.
 *
 *ARGUMENTS:
 *  which - the colour; outside the list it is the bars'
 *********************************************************/
SDL_Color windowColourBuiltIn(WindowColour which);

#ifdef __cplusplus
}
#endif

#endif /* WINBOLO_WINDOW_COLOURS_H */
