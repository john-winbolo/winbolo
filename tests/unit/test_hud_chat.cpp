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
 * Name:          test_hud_chat.cpp
 * Purpose:       The HUD chat line's rules (hud_chat.cpp).
 *********************************************************/

#include <math.h>
#include <string.h>

#include "../../src/gui/sdl3/hud_chat.h"
#include "../../src/gui/sdl3/overview_hud_layout.h"
#include "test_harness.h"

static int offered(void) {
    UT_ASSERT(hudChatDestOffered(HUD_CHAT_ALL, false));
    UT_ASSERT(hudChatDestOffered(HUD_CHAT_ALLIES, false));
    UT_ASSERT(hudChatDestOffered(HUD_CHAT_NEARBY, false));
    UT_ASSERT(!hudChatDestOffered(HUD_CHAT_SELECTED, false));
    UT_ASSERT(hudChatDestOffered(HUD_CHAT_SELECTED, true));
    UT_ASSERT(!hudChatDestOffered(HUD_CHAT_DEST_COUNT, true));
    UT_ASSERT(!hudChatDestOffered((HudChatDest)-1, true));
    return 0;
}

static int fallback(void) {
    UT_ASSERT(hudChatDestEffective(HUD_CHAT_SELECTED, false) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestEffective(HUD_CHAT_SELECTED, true) == HUD_CHAT_SELECTED);
    UT_ASSERT(hudChatDestEffective(HUD_CHAT_ALLIES, false) == HUD_CHAT_ALLIES);
    UT_ASSERT(hudChatDestEffective(HUD_CHAT_NEARBY, false) == HUD_CHAT_NEARBY);
    UT_ASSERT(hudChatDestEffective((HudChatDest)99, true) == HUD_CHAT_ALL);
    return 0;
}

static int cycle(void) {
    UT_ASSERT(hudChatDestStep(HUD_CHAT_ALL, 1, true) == HUD_CHAT_ALLIES);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_ALLIES, 1, true) == HUD_CHAT_NEARBY);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_NEARBY, 1, true) == HUD_CHAT_SELECTED);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_SELECTED, 1, true) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_NEARBY, 1, false) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_ALL, -1, true) == HUD_CHAT_SELECTED);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_ALL, -1, false) == HUD_CHAT_NEARBY);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_ALLIES, -1, false) == HUD_CHAT_ALL);
    /* Text typed for selected players and none selected any more: the line
       still shows Selected Players, and Tab goes on from there. */
    UT_ASSERT(hudChatDestStep(HUD_CHAT_SELECTED, 1, false) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_SELECTED, -1, false) == HUD_CHAT_NEARBY);
    return 0;
}

/* Who the text in the line goes to while the selection changes under it. */
static int audience(void) {
    const HudChatDest never = HUD_CHAT_DEST_COUNT;

    /* Selected Players chosen: a line with no text uses All Players while
       nobody is selected and comes back when somebody is. */
    UT_ASSERT(hudChatDestInForce(never, HUD_CHAT_SELECTED, false, false) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestInForce(never, HUD_CHAT_SELECTED, false, true) == HUD_CHAT_SELECTED);
    UT_ASSERT(hudChatDestInForce(HUD_CHAT_SELECTED, HUD_CHAT_SELECTED, false, false)
              == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestInForce(HUD_CHAT_ALL, HUD_CHAT_SELECTED, false, true)
              == HUD_CHAT_SELECTED);

    /* With text in it the line stays on Selected Players when the selection
       empties, and that destination takes no message. */
    const HudChatDest d =
        hudChatDestInForce(HUD_CHAT_SELECTED, HUD_CHAT_SELECTED, true, false);
    UT_ASSERT(d == HUD_CHAT_SELECTED);
    UT_ASSERT(!hudChatDestOffered(d, false));

    /* Nor does text shown as going to everybody move to a new selection. */
    UT_ASSERT(hudChatDestInForce(HUD_CHAT_ALL, HUD_CHAT_SELECTED, true, true)
              == HUD_CHAT_ALL);

    /* Text always keeps the destination it was typed under, open or closed
       and opened again, whatever the choice and the selection are. */
    for (int s = 0; s < HUD_CHAT_DEST_COUNT; s++)
        for (int c = 0; c < HUD_CHAT_DEST_COUNT; c++)
            for (int sel = 0; sel < 2; sel++)
                UT_ASSERT(hudChatDestInForce((HudChatDest)s, (HudChatDest)c, true, sel != 0)
                          == (HudChatDest)s);
    UT_ASSERT(hudChatDestInForce(never, HUD_CHAT_SELECTED, true, false)
              == HUD_CHAT_SELECTED);
    return 0;
}

/* Text typed for selected players, closed with the line and opened again once
   nobody is selected, as the game calls the rules frame by frame. */
static int keptText(void) {
    HudChatDest chosen = HUD_CHAT_SELECTED;
    HudChatDest shown  = hudChatDestInForce(HUD_CHAT_DEST_COUNT, chosen, false, true);
    UT_ASSERT(shown == HUD_CHAT_SELECTED);
    /* Closed with text in it, the selection gone, opened again: refused. */
    shown = hudChatDestInForce(shown, chosen, true, false);
    UT_ASSERT(shown == HUD_CHAT_SELECTED && !hudChatDestOffered(shown, false));
    /* The player's own Tab moves it, and the text stays there. */
    HudChatDest moved = hudChatDestStep(shown, 1, false);
    UT_ASSERT(hudChatDestInForce(moved, moved, true, false) == HUD_CHAT_ALL);
    /* Without Tab, emptying the text is what frees the line. */
    UT_ASSERT(hudChatDestInForce(shown, chosen, false, false) == HUD_CHAT_ALL);
    return 0;
}

/* A message waiting to be sent. */
static int pending(void) {
    for (int p = 0; p < HUD_CHAT_DEST_COUNT; p++)
        for (int f = 0; f < HUD_CHAT_DEST_COUNT; f++)
            UT_ASSERT(hudChatPendingGoes((HudChatDest)p, (HudChatDest)f, true) == (p == f));
    UT_ASSERT(hudChatPendingGoes(HUD_CHAT_ALL, HUD_CHAT_ALL, false));
    UT_ASSERT(!hudChatPendingGoes(HUD_CHAT_SELECTED, HUD_CHAT_SELECTED, false));
    UT_ASSERT(!hudChatPendingGoes(HUD_CHAT_SELECTED, HUD_CHAT_ALL, false));
    return 0;
}

static float luminance(float r, float g, float b) {
    const float in[3] = { r, g, b };
    float lin[3];
    for (int i = 0; i < 3; i++) {
        const float v = in[i] / 255.0f;
        lin[i] = v <= 0.03928f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
    }
    return 0.2126f * lin[0] + 0.7152f * lin[1] + 0.0722f * lin[2];
}

static int colours(void) {
    HudChatColour c = hudChatDestColour(HUD_CHAT_ALL);
    UT_ASSERT(c.r > c.g && c.r > c.b);
    c = hudChatDestColour(HUD_CHAT_ALLIES);
    UT_ASSERT(c.g > c.r && c.g > c.b);
    c = hudChatDestColour(HUD_CHAT_NEARBY);
    UT_ASSERT(c.r > 200 && c.g > 200 && c.b < 100);
    c = hudChatDestColour(HUD_CHAT_SELECTED);
    UT_ASSERT(c.b > c.r && c.b > c.g);

    /* The text reads over the map's brighter ground: a contrast of 4.5 to 1
       over grass, road and mid grey seen through the background. */
    static const float kGround[3][3] = {
        { 0, 160, 0 }, { 160, 160, 160 }, { 190, 120, 60 }
    };
    const float through = 1.0f - HUD_CHAT_BG_ALPHA / 255.0f;
    for (int d = 0; d < HUD_CHAT_DEST_COUNT; d++) {
        c = hudChatDestColour((HudChatDest)d);
        const float text = luminance(c.r, c.g, c.b);
        for (int g = 0; g < 3; g++) {
            const float back = luminance(kGround[g][0] * through,
                                         kGround[g][1] * through,
                                         kGround[g][2] * through);
            UT_ASSERT_MSG((text + 0.05f) / (back + 0.05f) >= 4.5f,
                          "destination %d on ground %d reads at %.2f", d, g,
                          (double)((text + 0.05f) / (back + 0.05f)));
        }
    }
    UT_ASSERT(HUD_CHAT_BG_ALPHA > 0 && HUD_CHAT_BG_ALPHA < 255);
    return 0;
}

static int words(void) {
    for (int d = 0; d < HUD_CHAT_DEST_COUNT; d++)
        UT_ASSERT(hudChatDestParse(hudChatDestWord((HudChatDest)d)) == (HudChatDest)d);
    UT_ASSERT(hudChatDestParse("") == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestParse(NULL) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestParse("Everyone") == HUD_CHAT_ALL);
    UT_ASSERT(strcmp(hudChatDestWord((HudChatDest)42), "All") == 0);
    return 0;
}

static int classicPlace(void) {
    for (int zoom = 1; zoom <= 6; zoom++) {
        const float z = (float)zoom;
        const float x = 81 * z, y = 18 * z, side = 240 * z;
        HudChatRect r;
        hudChatRectClassic(x, y, side, side, z, false, &r);
        UT_ASSERT(r.x == x && r.w == side);
        UT_ASSERT(r.y + r.h == y + side);
        UT_ASSERT(r.y > y + side * 0.85f);
        UT_ASSERT(r.h == r.fontPx + 2 * r.pad);
        UT_ASSERT(r.fontPx >= 13 && r.fontPx <= 32);
        UT_ASSERT(!r.atTop);
        hudChatRectClassic(x, y, side, side, z, true, &r);
        UT_ASSERT(r.y == y && r.atTop);
    }
    return 0;
}

static int fullScreenPlace(void) {
    static const int kSizes[][2] = { { 1280, 800 }, { 1920, 1080 }, { 3840, 2160 } };
    for (const auto &s : kSizes) {
        OverviewHudLayout hud;
        UT_ASSERT(overviewHudLayout(s[0], s[1], false, &hud));
        HudChatRect r;
        const float mx = 10, my = 20;
        hudChatRectFullScreen(mx, my, (float)s[0], (float)s[1], hud.newswireX,
                              hud.newswireY, hud.newswireW,
                              hud.scale, false, &r);
        UT_ASSERT(r.x == mx + hud.newswireX && r.w == hud.newswireW);
        /* Messages coming in stay in view under the line. */
        UT_ASSERT(r.y + r.h < my + hud.newswireY);
        UT_ASSERT(r.y > my);
        hudChatRectFullScreen(mx, my, (float)s[0], (float)s[1], 0, 0, 0, 1.0f, false, &r);
        UT_ASSERT(fabsf((r.x - mx) * 2 + r.w - s[0]) < 0.01f);
        UT_ASSERT(r.y + r.h < my + s[1]);
        hudChatRectFullScreen(mx, my, (float)s[0], (float)s[1], 0, 0, 0, 1.0f, true, &r);
        UT_ASSERT(r.y > my && r.y < my + 20 && r.atTop);
    }
    return 0;
}

static int touchPlace(void) {
    HudChatRect r;
    hudChatRectTouch(1000, 30, &r);
    UT_ASSERT(r.x == 100 && r.w == 800);
    UT_ASSERT(r.y >= 0 && r.y < 20 && r.atTop);
    UT_ASSERT(r.h == r.fontPx + 2 * r.pad && r.h > 50);
    return 0;
}

extern "C" int run_hud_chat(void) {
    int rc = 0;
    rc |= offered();
    rc |= fallback();
    rc |= cycle();
    rc |= audience();
    rc |= keptText();
    rc |= pending();
    rc |= colours();
    rc |= words();
    rc |= classicPlace();
    rc |= fullScreenPlace();
    rc |= touchPlace();
    return rc;
}
