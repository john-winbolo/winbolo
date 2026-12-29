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
 * Name:          hud_chat.h
 * Purpose:       The rules of the chat line on the game
 *                screen's HUD: who a message can go to, which
 *                destination comes next, what colour each one
 *                has, the word it is saved under, how many
 *                messages may go out in a while, and where the
 *                line goes on the classic screen, on the full
 *                screen map and on a touch layout.
 *
 *                Pure logic and arithmetic — no SDL, no ImGui,
 *                no ClientSim — so it compiles into the
 *                unit-test binary. hud_chat_line.cpp draws the
 *                line and sdl3imgui.cpp drives it.
 *********************************************************/

#ifndef HUD_CHAT_H
#define HUD_CHAT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Who a message goes to, in the order Tab steps through them. */
typedef enum {
    HUD_CHAT_ALL = 0,
    HUD_CHAT_ALLIES,
    HUD_CHAT_NEARBY,
    HUD_CHAT_SELECTED,
    HUD_CHAT_DEST_COUNT
} HudChatDest;

/* Whether dest can be picked now. Selected is offered only while at
   least one player is selected; the others always are. */
bool hudChatDestOffered(HudChatDest dest, bool haveSelected);

/* The destination an empty line starts from for the one the player chose: the
   choice itself where it is offered, else All. The caller keeps the
   choice, so Selected comes back by itself once somebody is
   selected. */
HudChatDest hudChatDestEffective(HudChatDest chosen, bool haveSelected);

/* The destination in force this frame. shown is the one the line showed last,
   before it was closed too, or HUD_CHAT_DEST_COUNT if it has not been drawn
   yet. Text belongs to the destination it was typed under, while the line is
   open and when a line closed with text in it opens again, whatever happens
   to the selection: a message typed for the selected players must never turn
   into one for everybody, nor the other way round. Only the player moves it,
   with Tab or the list. A line with no text starts from the player's
   choice. */
HudChatDest hudChatDestInForce(HudChatDest shown, HudChatDest chosen,
                               bool haveText, bool haveSelected);

/* The offered destination after (step above 0) or before (step below 0) the
   one in force, going round at the ends. The one in force need not be offered
   itself (text typed for selected players, none selected any more). */
HudChatDest hudChatDestStep(HudChatDest inForce, int step, bool haveSelected);

/* The spam limit: at most HUD_CHAT_LIMIT_COUNT messages in any
   HUD_CHAT_LIMIT_MS. It is far above what anybody types, so it only stops a
   flood. Only messages that went out count. */
#define HUD_CHAT_LIMIT_COUNT 10
#define HUD_CHAT_LIMIT_MS    10000

/* When the last messages went out, on the clock the caller passes in. All
   zero is a limit nothing has counted against. */
typedef struct HudChatLimit {
    uint64_t sentAt[HUD_CHAT_LIMIT_COUNT];
    int      count;    /* how many of them are filled */
    int      oldest;   /* the oldest one, and the next to be written over */
} HudChatLimit;

/* Milliseconds until a message may go out, 0 for now. Asking changes
   nothing, so a refused message does not make the wait longer. */
uint32_t hudChatLimitWait(const HudChatLimit *limit, uint64_t nowMs);
/* A message went out at nowMs. */
void hudChatLimitSent(HudChatLimit *limit, uint64_t nowMs);
void hudChatLimitReset(HudChatLimit *limit);

/* A destination's colour: green for allies, red for all, yellow for nearby
   and blue for the selected players, each light enough to read on the line's
   dark background. */
typedef struct HudChatColour {
    unsigned char r, g, b;
} HudChatColour;
HudChatColour hudChatDestColour(HudChatDest dest);

/* How solid the line's black background is, 0 to 255. The map shows through
   the rest. */
#define HUD_CHAT_BG_ALPHA 172

/* The destination's word in the preferences, and the destination of a word
   read back. A missing or unknown word reads as All. */
const char *hudChatDestWord(HudChatDest dest);
HudChatDest hudChatDestParse(const char *word);

/* Where the line goes, in the coordinates the view was given in. */
typedef struct HudChatRect {
    float x, y, w, h;
    float fontPx;    /* text height */
    float pad;       /* space round the text */
    bool  atTop;     /* the line is at the top, so its list opens downwards */
} HudChatRect;

/* The classic screen: the full width of the main view, along its bottom edge,
   or its top edge with atTop, in whole pixels that cover the view's edges.
   zoom is how many pixels one pixel of the classic 515x325 layout takes. */
void hudChatRectClassic(float viewX, float viewY, float viewW, float viewH,
                        float zoom, bool atTop, HudChatRect *out);

/* The full screen map: on the newswire strip's left edge and width, just
   above it. newsX/newsY/newsW are the strip in the map's own coordinates, as
   OverviewHudLayout has it, and scale is the layout's; a newsW of 0 is a map
   with no HUD, where the line is centred along the bottom. atTop puts it at
   the top of the map instead. */
void hudChatRectFullScreen(float mapX, float mapY, float mapW, float mapH,
                           float newsX, float newsY, float newsW,
                           float scale, bool atTop, HudChatRect *out);

/* A touch layout: centred at the top of the screen, clear of the system's
   keyboard. fontPx is the layout's own text height. */
void hudChatRectTouch(float screenW, float fontPx, HudChatRect *out);

#ifdef __cplusplus
}
#endif

#endif /* HUD_CHAT_H */
