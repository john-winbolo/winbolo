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
 * Name:          hud_chat_line.h
 * Purpose:       Draws the HUD's chat line in the current ImGui
 *                context and reads the player's keys and clicks
 *                in it: a black see-through strip with the
 *                destination, which is a button for the list of
 *                destinations, and the text being typed. What a
 *                key or a pick does is the caller's.
 *
 *                Needs ImGui only, not SDL or the game, so
 *                src/tools/hud_chat_shot.cpp can draw the same
 *                line into a picture.
 *********************************************************/

#ifndef HUD_CHAT_LINE_H
#define HUD_CHAT_LINE_H

#include <stddef.h>

#include "hud_chat.h"

/* The line's ImGui window name. */
#define HUD_CHAT_LINE_WINDOW "###hudchat"

typedef struct HudChatLineIn {
    HudChatRect rect;
    HudChatDest dest;          /* the destination in force */
    bool        haveSelected;  /* offer Selected. Without it, a dest of
                                  Selected shows a count of 0 */
    const char *names[HUD_CHAT_DEST_COUNT];   /* in the player's language */
    /* A controller or a finger drives the line: the destination can be
       reached with the pad, the focus outline is left on, and the caret is
       not put back by itself, as that would bring the on-screen keyboard
       straight back up. */
    bool        controller;
    bool        touch;
    /* Above 0 after an Enter the spam limit refused, the milliseconds until
       one would send: the line's right end shows the count and the time. */
    unsigned int limitMs;
    float       refuseShare;   /* 1 to 0 after an Enter that did not send: what
                                  stopped it lights up, the right end with
                                  limitMs and else the destination */
} HudChatLineIn;

/* Kept by the caller from frame to frame. All zero is a line not drawn yet. */
typedef struct HudChatLineState {
    bool         wantCaret;    /* put the caret in the text */
    bool         selectAll;    /* and select what is there, else go to its end */
    int          retry;        /* frames until the caret is asked for again */
    bool         focused;      /* the line or its list has ImGui's focus */
    bool         caret;        /* the text has the caret */
    bool         listOpen;
    unsigned int listId;
} HudChatLineState;

typedef struct HudChatLineOut {
    bool enter;                /* Enter was pressed in the text. One press is
                                  one, however long the key is held */
    int  step;                 /* 1 for Tab, -1 for Shift+Tab, else 0. With
                                  enter, the Tab came first: one after the
                                  Enter in the same frame is left out */
    int  picked;               /* the HudChatDest picked in the list, or -1 */
    bool clickedAway;          /* a click outside every window took the caret */
} HudChatLineOut;

/* Draws the line for this frame. text holds textSize bytes with its NUL. */
HudChatLineOut hudChatLineDraw(const HudChatLineIn *in, HudChatLineState *state,
                               char *text, size_t textSize);

/* The line will not be drawn any more: takes its list off the screen and
   clears the state. */
void hudChatLineClosed(HudChatLineState *state);

#endif /* HUD_CHAT_LINE_H */
