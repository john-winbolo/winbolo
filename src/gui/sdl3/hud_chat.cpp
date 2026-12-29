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
 * Name:          hud_chat.cpp
 * Purpose:       Implementation of the HUD chat line's rules —
 *                see hud_chat.h.
 *********************************************************/

#include <math.h>
#include <string.h>

#include "hud_chat.h"

bool hudChatDestOffered(HudChatDest dest, bool haveSelected) {
    if (dest < 0 || dest >= HUD_CHAT_DEST_COUNT) return false;
    return dest != HUD_CHAT_SELECTED || haveSelected;
}

HudChatDest hudChatDestEffective(HudChatDest chosen, bool haveSelected) {
    return hudChatDestOffered(chosen, haveSelected) ? chosen : HUD_CHAT_ALL;
}

HudChatDest hudChatDestInForce(HudChatDest shown, HudChatDest chosen,
                               bool haveText, bool haveSelected) {
    if (!haveText) return hudChatDestEffective(chosen, haveSelected);
    if (shown >= 0 && shown < HUD_CHAT_DEST_COUNT) return shown;
    /* Text that was never shown under a destination: the player's choice, and
       no fallback to everybody. */
    return hudChatDestEffective(chosen, true);
}

HudChatDest hudChatDestStep(HudChatDest inForce, int step, bool haveSelected) {
    if (step == 0) return inForce;
    int dest = (int)inForce;
    if (dest < 0 || dest >= HUD_CHAT_DEST_COUNT) dest = HUD_CHAT_ALL;
    const int move = step > 0 ? 1 : HUD_CHAT_DEST_COUNT - 1;
    do {
        dest = (dest + move) % HUD_CHAT_DEST_COUNT;
    } while (!hudChatDestOffered((HudChatDest)dest, haveSelected));
    return (HudChatDest)dest;
}

uint32_t hudChatLimitWait(const HudChatLimit *limit, uint64_t nowMs) {
    if (limit->count < HUD_CHAT_LIMIT_COUNT) return 0;
    const uint64_t age = nowMs - limit->sentAt[limit->oldest];
    return age >= HUD_CHAT_LIMIT_MS ? 0 : (uint32_t)(HUD_CHAT_LIMIT_MS - age);
}

void hudChatLimitSent(HudChatLimit *limit, uint64_t nowMs) {
    if (limit->count < HUD_CHAT_LIMIT_COUNT) {
        limit->sentAt[limit->count++] = nowMs;
        return;
    }
    limit->sentAt[limit->oldest] = nowMs;
    limit->oldest = (limit->oldest + 1) % HUD_CHAT_LIMIT_COUNT;
}

void hudChatLimitReset(HudChatLimit *limit) {
    memset(limit, 0, sizeof(*limit));
}

HudChatColour hudChatDestColour(HudChatDest dest) {
    static const HudChatColour kColours[HUD_CHAT_DEST_COUNT] = {
        { 255, 112, 104 },   /* all: red */
        {  96, 236, 104 },   /* allies: green */
        { 255, 226,  72 },   /* nearby: yellow */
        { 120, 182, 255 },   /* selected: blue */
    };
    if (dest < 0 || dest >= HUD_CHAT_DEST_COUNT) dest = HUD_CHAT_ALL;
    return kColours[dest];
}

static const char *const kWords[HUD_CHAT_DEST_COUNT] = {
    "All", "Allies", "Nearby", "Selected"
};

const char *hudChatDestWord(HudChatDest dest) {
    if (dest < 0 || dest >= HUD_CHAT_DEST_COUNT) dest = HUD_CHAT_ALL;
    return kWords[dest];
}

HudChatDest hudChatDestParse(const char *word) {
    if (word) {
        for (int i = 0; i < HUD_CHAT_DEST_COUNT; i++)
            if (strcmp(word, kWords[i]) == 0) return (HudChatDest)i;
    }
    return HUD_CHAT_ALL;
}

/* The text's height in classic layout pixels, and the smallest and largest
   it is ever drawn at. */
#define CHAT_FONT_SRC 11.0f
#define CHAT_FONT_MIN 13.0f
#define CHAT_FONT_MAX 32.0f
/* Between the line and the newswire strip or the map's edge. */
#define CHAT_GAP       4.0f
#define CHAT_MARGIN    8.0f

static void setText(HudChatRect *out, float fontPx) {
    out->fontPx = floorf(fontPx + 0.5f);
    out->pad    = floorf(out->fontPx * 0.25f + 0.5f);
    if (out->pad < 2.0f) out->pad = 2.0f;
    out->h      = out->fontPx + 2.0f * out->pad;
}

static float scaledFont(float scale) {
    const float px = CHAT_FONT_SRC * scale;
    return px < CHAT_FONT_MIN ? CHAT_FONT_MIN
         : px > CHAT_FONT_MAX ? CHAT_FONT_MAX : px;
}

void hudChatRectClassic(float viewX, float viewY, float viewW, float viewH,
                        float zoom, bool atTop, HudChatRect *out) {
    setText(out, scaledFont(zoom));
    /* Whole pixels covering the view's edges: ImGui rounds a window's place
       and size down, which left a strip of the map showing. */
    const float left = floorf(viewX);
    out->x     = left;
    out->w     = ceilf(viewX + viewW) - left;
    out->y     = atTop ? floorf(viewY) : ceilf(viewY + viewH) - out->h;
    out->atTop = atTop;
}

void hudChatRectFullScreen(float mapX, float mapY, float mapW, float mapH,
                           float newsX, float newsY, float newsW,
                           float scale, bool atTop, HudChatRect *out) {
    const bool haveNews = newsW > 0.0f;
    setText(out, scaledFont(scale));
    out->w     = haveNews ? newsW : mapW * 0.6f;
    out->x     = mapX + (haveNews ? newsX : (mapW - out->w) * 0.5f);
    out->atTop = atTop;
    if (atTop)         out->y = mapY + CHAT_MARGIN;
    else if (haveNews) out->y = mapY + newsY - CHAT_GAP - out->h;
    else               out->y = mapY + mapH - CHAT_MARGIN - out->h;
}

void hudChatRectTouch(float screenW, float fontPx, HudChatRect *out) {
    setText(out, fontPx);
    /* A finger needs more room than a pointer. */
    out->pad   = floorf(out->fontPx * 0.45f + 0.5f);
    out->h     = out->fontPx + 2.0f * out->pad;
    out->w     = screenW * 0.8f;
    out->x     = (screenW - out->w) * 0.5f;
    out->y     = CHAT_MARGIN;
    out->atTop = true;
}
