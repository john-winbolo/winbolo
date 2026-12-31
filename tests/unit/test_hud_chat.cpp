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
#include <stdint.h>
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
       still shows Selected, and Tab goes on from there. */
    UT_ASSERT(hudChatDestStep(HUD_CHAT_SELECTED, 1, false) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestStep(HUD_CHAT_SELECTED, -1, false) == HUD_CHAT_NEARBY);
    return 0;
}

/* Who the text in the line goes to while the selection changes under it. */
static int audience(void) {
    const HudChatDest never = HUD_CHAT_DEST_COUNT;

    /* Selected chosen: a line with no text uses All while
       nobody is selected and comes back when somebody is. */
    UT_ASSERT(hudChatDestInForce(never, HUD_CHAT_SELECTED, false, false) == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestInForce(never, HUD_CHAT_SELECTED, false, true) == HUD_CHAT_SELECTED);
    UT_ASSERT(hudChatDestInForce(HUD_CHAT_SELECTED, HUD_CHAT_SELECTED, false, false)
              == HUD_CHAT_ALL);
    UT_ASSERT(hudChatDestInForce(HUD_CHAT_ALL, HUD_CHAT_SELECTED, false, true)
              == HUD_CHAT_SELECTED);

    /* With text in it the line stays on Selected when the selection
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

/* The spam limit, on a clock that starts at start. */
static int limitFrom(uint64_t start) {
    HudChatLimit limit;
    hudChatLimitReset(&limit);
    /* Ten in a row go, 100 ms apart. */
    for (int i = 0; i < HUD_CHAT_LIMIT_COUNT; i++) {
        const uint64_t now = start + (uint64_t)i * 100u;
        UT_ASSERT(hudChatLimitWait(&limit, now) == 0);
        hudChatLimitSent(&limit, now);
    }
    /* The eleventh does not, and trying does not make the wait longer. */
    UT_ASSERT(hudChatLimitWait(&limit, start + 1000u) == HUD_CHAT_LIMIT_MS - 1000u);
    for (uint64_t t = 1000u; t < HUD_CHAT_LIMIT_MS; t += 250u)
        UT_ASSERT(hudChatLimitWait(&limit, start + t) == HUD_CHAT_LIMIT_MS - t);
    UT_ASSERT(hudChatLimitWait(&limit, start + HUD_CHAT_LIMIT_MS - 1u) == 1u);

    /* It goes once the first is ten seconds old, and only that one: the next
       waits for the second message. */
    UT_ASSERT(hudChatLimitWait(&limit, start + HUD_CHAT_LIMIT_MS) == 0);
    hudChatLimitSent(&limit, start + HUD_CHAT_LIMIT_MS);
    UT_ASSERT(hudChatLimitWait(&limit, start + HUD_CHAT_LIMIT_MS) == 100u);
    UT_ASSERT(hudChatLimitWait(&limit, start + HUD_CHAT_LIMIT_MS + 100u) == 0);

    hudChatLimitReset(&limit);
    UT_ASSERT(hudChatLimitWait(&limit, start + HUD_CHAT_LIMIT_MS) == 0);
    return 0;
}

static int limit(void) {
    int rc = limitFrom(0u);
    rc |= limitFrom(123456u);
    rc |= limitFrom(UINT64_MAX - 5000u);   /* the clock goes round */

    /* Steady talk at one message a second never meets it. */
    HudChatLimit l;
    hudChatLimitReset(&l);
    for (uint64_t t = 0; t < 120000u; t += 1000u) {
        UT_ASSERT(hudChatLimitWait(&l, t) == 0);
        hudChatLimitSent(&l, t);
    }
    return rc;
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

    /* A window at no whole zoom puts the view's edges inside pixels. The line
       is in whole pixels, as ImGui rounds a window down to them, and no part
       of the map shows past its ends or its outer edge. */
    for (int step = 0; step < 200; step++) {
        const float z = 1.0f + (float)step * 0.0173f;
        const float x = 81 * z + 0.3f, y = 18 * z + 0.6f, side = 240 * z;
        for (int top = 0; top < 2; top++) {
            HudChatRect r;
            hudChatRectClassic(x, y, side, side, z, top != 0, &r);
            UT_ASSERT(r.x == floorf(r.x) && r.y == floorf(r.y));
            UT_ASSERT(r.w == floorf(r.w) && r.h == floorf(r.h));
            UT_ASSERT(r.x <= x && r.x > x - 1);
            UT_ASSERT(r.x + r.w >= x + side && r.x + r.w < x + side + 1);
            if (top != 0) UT_ASSERT(r.y <= y && r.y > y - 1);
            else UT_ASSERT(r.y + r.h >= y + side && r.y + r.h < y + side + 1);
        }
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
    rc |= limit();
    rc |= colours();
    rc |= words();
    rc |= classicPlace();
    rc |= fullScreenPlace();
    rc |= touchPlace();
    return rc;
}
