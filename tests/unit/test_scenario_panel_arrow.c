/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The panel's turned primitives: rose, needle and needle_to.
 *
 * The codec case reads hand-written bytes and checks each decoded field
 * against a number written out beside it, then writes the list back and
 * expects the same bytes, so the layout is pinned from both ends. It also
 * holds the refusals each new primitive answers with and how many of the
 * widest one fit the bytes one list carries.
 *
 * The maths case holds the server's bearing from a map vector, and the
 * client's turning of a bearing by the view's yaw, to exact values with no
 * renderer behind them.
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "scenario_panel.h"
#include "scenario_panel_arrow.h"
#include "test_harness.h"

/* One of each, as the bytes that travel. 6 + 6 + 9 = 21 bytes. */
static const uint8_t kArrowList[] = {
    /* rose:      x=64, y=50, r=24, colour=GREY_DARK(4), north=GREY(3) */
    0x08, 0x40, 0x32, 0x18, 0x04, 0x03,
    /* needle:    x=64, y=50, r=24, colour=CYAN(10), bearing=64 (east) */
    0x09, 0x40, 0x32, 0x18, 0x0A, 0x40,
    /* needle_to: x=10, y=20, r=12, colour=YELLOW(8),
     *            wx=2688 (0x0A80), wy=1280 (0x0500) */
    0x0A, 0x0A, 0x14, 0x0C, 0x08, 0x0A, 0x80, 0x05, 0x00
};

/* A refused parse leaves the caller's list alone. */
static int arrowRefuses(const char *what, const uint8_t *bytes, uint16_t len,
                        ScnPanelResult want) {
    ScnPanelList   list;
    ScnPanelResult got;

    memset(&list, 0, sizeof(list));
    list.count = 0xAB;
    got = scnPanelParse(bytes, len, &list);
    UT_ASSERT_MSG(got == want, "%s: wanted result %d, got %d", what,
                  (int)want, (int)got);
    UT_ASSERT_MSG(list.count == 0xAB, "%s: refusal wrote a partial list",
                  what);
    return 0;
}

static bool arrowNear(float a, float b) {
    return fabsf(a - b) < 1e-4f;
}

int run_scenario_panel_arrow_codec(void) {
    static ScnPanelList list;
    static ScnPanelList many;
    uint8_t             out[SCN_PANEL_MAX];
    uint16_t            written;
    uint8_t             bad[sizeof(kArrowList)];
    int                 i;

    memset(&list, 0, sizeof(list));
    UT_ASSERT(scnPanelParse(kArrowList, (uint16_t)sizeof(kArrowList), &list) ==
              SCN_PANEL_OK);
    UT_ASSERT_MSG(list.count == 3, "decoded %u primitives, expected 3",
                  (unsigned)list.count);

    UT_ASSERT(list.items[0].op == SCN_PANEL_OP_ROSE);
    UT_ASSERT(list.items[0].u.rose.x == 64 && list.items[0].u.rose.y == 50);
    UT_ASSERT(list.items[0].u.rose.r == 24);
    UT_ASSERT(list.items[0].u.rose.colour == SCN_PANEL_COLOUR_GREY_DARK);
    UT_ASSERT(list.items[0].u.rose.north == SCN_PANEL_COLOUR_GREY);

    UT_ASSERT(list.items[1].op == SCN_PANEL_OP_NEEDLE);
    UT_ASSERT(list.items[1].u.needle.x == 64 && list.items[1].u.needle.y == 50);
    UT_ASSERT(list.items[1].u.needle.r == 24);
    UT_ASSERT(list.items[1].u.needle.colour == SCN_PANEL_COLOUR_CYAN);
    UT_ASSERT(list.items[1].u.needle.bearing == 64);

    UT_ASSERT(list.items[2].op == SCN_PANEL_OP_NEEDLE_TO);
    UT_ASSERT(list.items[2].u.needleTo.x == 10 &&
              list.items[2].u.needleTo.y == 20);
    UT_ASSERT(list.items[2].u.needleTo.r == 12);
    UT_ASSERT(list.items[2].u.needleTo.colour == SCN_PANEL_COLOUR_YELLOW);
    UT_ASSERT_MSG(list.items[2].u.needleTo.wx == 2688 &&
                      list.items[2].u.needleTo.wy == 1280,
                  "needle_to came back at %u, %u",
                  (unsigned)list.items[2].u.needleTo.wx,
                  (unsigned)list.items[2].u.needleTo.wy);
    UT_ASSERT(scnPanelWireCount(&list) == 3);

    /* Written back, the same bytes. */
    written = scnPanelWrite(&list, out, (uint16_t)sizeof(out));
    UT_ASSERT_MSG(written == sizeof(kArrowList), "wrote %u bytes, expected %u",
                  (unsigned)written, (unsigned)sizeof(kArrowList));
    UT_ASSERT_MSG(memcmp(out, kArrowList, sizeof(kArrowList)) == 0,
                  "the bytes written are not the bytes read");

    /* Each one cut a byte short. */
    if (arrowRefuses("truncated rose", kArrowList, 5,
                     SCN_PANEL_ERR_TRUNCATED)) return 1;
    if (arrowRefuses("truncated needle", kArrowList + 6, 5,
                     SCN_PANEL_ERR_TRUNCATED)) return 1;
    if (arrowRefuses("truncated needle_to", kArrowList + 12, 8,
                     SCN_PANEL_ERR_TRUNCATED)) return 1;

    /* A colour past the palette, in each colour field. */
    memcpy(bad, kArrowList, sizeof(bad));
    bad[4] = SCN_PANEL_COLOURS;
    if (arrowRefuses("rose ring colour 16", bad, 6, SCN_PANEL_ERR_RANGE))
        return 1;
    memcpy(bad, kArrowList, sizeof(bad));
    bad[5] = SCN_PANEL_COLOURS;
    if (arrowRefuses("rose north colour 16", bad, 6, SCN_PANEL_ERR_RANGE))
        return 1;
    memcpy(bad, kArrowList, sizeof(bad));
    bad[10] = SCN_PANEL_COLOURS;
    if (arrowRefuses("needle colour 16", bad + 6, 6, SCN_PANEL_ERR_RANGE))
        return 1;
    memcpy(bad, kArrowList, sizeof(bad));
    bad[16] = SCN_PANEL_COLOURS;
    if (arrowRefuses("needle_to colour 16", bad + 12, 9, SCN_PANEL_ERR_RANGE))
        return 1;

    /* The writer turns down what the parser would. */
    list.items[1].u.needle.colour = SCN_PANEL_COLOURS;
    UT_ASSERT(scnPanelWrite(&list, out, (uint16_t)sizeof(out)) == 0);

    /* Every bearing byte and every 16-bit place are taken. */
    {
        static const uint8_t edges[] = {
            0x09, 0, 0, 0, 0x02, 0xFF,
            0x0A, 0, 0, 0, 0x02, 0xFF, 0xFF, 0x00, 0x00
        };
        memset(&list, 0, sizeof(list));
        UT_ASSERT(scnPanelParse(edges, (uint16_t)sizeof(edges), &list) ==
                  SCN_PANEL_OK);
        UT_ASSERT(list.items[0].u.needle.bearing == 255);
        UT_ASSERT(list.items[1].u.needleTo.wx == 0xFFFF &&
                  list.items[1].u.needleTo.wy == 0);
    }

    /* needle_to is the widest of the three, nine bytes, so a list of them
       runs out of bytes before it runs out of primitives: 113 fit the 1017
       one list carries and 114 do not. */
    memset(&many, 0, sizeof(many));
    for (i = 0; i < 114; i++) {
        many.items[i].op                  = SCN_PANEL_OP_NEEDLE_TO;
        many.items[i].u.needleTo.r        = 8;
        many.items[i].u.needleTo.colour   = SCN_PANEL_COLOUR_RED;
        many.items[i].u.needleTo.wx       = (uint16_t)(i * 256);
    }
    many.count = 113;
    written = scnPanelWrite(&many, out, SCN_PANEL_MAX);
    UT_ASSERT_MSG(written == 113 * 9, "113 needle_to wrote %u bytes",
                  (unsigned)written);
    many.count = 114;
    UT_ASSERT_MSG(scnPanelWrite(&many, out, SCN_PANEL_MAX) == 0,
                  "114 needle_to fit the bytes one list carries");
    return 0;
}

int run_scenario_panel_arrow_maths(void) {
    uint8_t b = 0xEE;
    float   r = 0.0f;
    float   x = 0.0f, y = 0.0f;

    /* The server's bearing from a map vector: clockwise from north, y
       running south. */
    UT_ASSERT(scnPanelBearingOf(0.0, -3.0, &b) && b == 0);
    UT_ASSERT(scnPanelBearingOf(1.0, 0.0, &b) && b == 64);
    UT_ASSERT(scnPanelBearingOf(0.0, 5.0, &b) && b == 128);
    UT_ASSERT(scnPanelBearingOf(-1.0, 0.0, &b) && b == 192);
    UT_ASSERT(scnPanelBearingOf(1.0, -1.0, &b) && b == 32);
    UT_ASSERT(scnPanelBearingOf(-1.5, 1.5, &b) && b == 160);
    /* Rounded to the nearest step, and a hair west of north is 0, not 256. */
    UT_ASSERT(scnPanelBearingOf(1000.0, -1.0, &b) && b == 64);
    UT_ASSERT(scnPanelBearingOf(-0.001, -1000.0, &b) && b == 0);
    UT_ASSERT(scnPanelBearingOf(-0.001, 1000.0, &b) && b == 128);
    /* No way at all, and a NaN, write nothing. */
    b = 0xEE;
    UT_ASSERT(!scnPanelBearingOf(0.0, 0.0, &b) && b == 0xEE);
    UT_ASSERT(!scnPanelBearingOf(NAN, 1.0, &b) && b == 0xEE);
    UT_ASSERT(!scnPanelBearingOf(1.0, 1.0, NULL));

    /* The byte back as radians. */
    UT_ASSERT(arrowNear(scnArrowBearingRadians(0), 0.0f));
    UT_ASSERT(arrowNear(scnArrowBearingRadians(64), SCN_ARROW_PI * 0.5f));
    UT_ASSERT(arrowNear(scnArrowBearingRadians(128), SCN_ARROW_PI));
    UT_ASSERT(arrowNear(scnArrowBearingRadians(192), SCN_ARROW_PI * 1.5f));

    /* Turned by the view. North-up, east is a quarter turn right of up; a
       view facing east has east straight up and north a quarter turn left;
       a view facing south has north straight down. */
    UT_ASSERT(arrowNear(scnArrowScreenAngle(SCN_ARROW_PI * 0.5f, 0.0f),
                        SCN_ARROW_PI * 0.5f));
    UT_ASSERT(arrowNear(scnArrowScreenAngle(SCN_ARROW_PI * 0.5f,
                                            SCN_ARROW_PI * 0.5f), 0.0f));
    UT_ASSERT(arrowNear(scnArrowScreenAngle(0.0f, SCN_ARROW_PI * 0.5f),
                        -SCN_ARROW_PI * 0.5f));
    UT_ASSERT(arrowNear(fabsf(scnArrowScreenAngle(0.0f, SCN_ARROW_PI)),
                        SCN_ARROW_PI));
    /* Kept in -pi..pi however far the yaw has wound. */
    r = scnArrowScreenAngle(0.1f, 0.1f - 6.0f * SCN_ARROW_PI);
    UT_ASSERT_MSG(fabsf(r) < 1e-3f, "a yaw wound three turns gave %f",
                  (double)r);
    r = scnArrowScreenAngle(-3.0f, 3.0f);
    UT_ASSERT(r > -SCN_ARROW_PI && r <= SCN_ARROW_PI);
    UT_ASSERT(arrowNear(r, -6.0f + 2.0f * SCN_ARROW_PI));

    /* A point out along a screen angle, screen y running down. */
    scnArrowPoint(10.0f, 10.0f, 5.0f, 0.0f, &x, &y);
    UT_ASSERT(arrowNear(x, 10.0f) && arrowNear(y, 5.0f));
    scnArrowPoint(10.0f, 10.0f, 5.0f, SCN_ARROW_PI * 0.5f, &x, &y);
    UT_ASSERT(arrowNear(x, 15.0f) && arrowNear(y, 10.0f));

    /* The client's bearing from its own tank, in world units: none inside
       half a square of the target. */
    r = 42.0f;
    UT_ASSERT(!scnArrowBearingTo(0.0f, 0.0f, 0.0f, 127.0f, &r) && r == 42.0f);
    UT_ASSERT(scnArrowBearingTo(0.0f, 0.0f, 0.0f, 128.0f, &r) &&
              arrowNear(r, SCN_ARROW_PI));
    UT_ASSERT(scnArrowBearingTo(1000.0f, 1000.0f, 2000.0f, 1000.0f, &r) &&
              arrowNear(r, SCN_ARROW_PI * 0.5f));
    UT_ASSERT(scnArrowBearingTo(1000.0f, 1000.0f, 1000.0f, 0.0f, &r) &&
              arrowNear(r, 0.0f));
    /* The server and the client agree on which way is which. */
    UT_ASSERT(scnPanelBearingOf(-200.0, 200.0, &b));
    UT_ASSERT(scnArrowBearingTo(500.0f, 500.0f, 300.0f, 700.0f, &r));
    UT_ASSERT(arrowNear(scnArrowBearingRadians(b), r + 2.0f * SCN_ARROW_PI));

    /* The needle_to targets a list holds, in order, for the 3D view. */
    {
        static ScnPanelList  list;
        ScnPanelNeedleTarget t[4];

        memset(&list, 0, sizeof(list));
        list.count = 4;
        list.items[0].op = SCN_PANEL_OP_RECT;
        list.items[1].op = SCN_PANEL_OP_NEEDLE_TO;
        list.items[1].u.needleTo.wx = 100;
        list.items[1].u.needleTo.wy = 200;
        list.items[1].u.needleTo.colour = SCN_PANEL_COLOUR_RED;
        list.items[2].op = SCN_PANEL_OP_NEEDLE;
        list.items[3].op = SCN_PANEL_OP_NEEDLE_TO;
        list.items[3].u.needleTo.wx = 300;
        list.items[3].u.needleTo.wy = 400;
        list.items[3].u.needleTo.colour = SCN_PANEL_COLOUR_CYAN;

        UT_ASSERT(scnPanelNeedleTargets(&list, t, 4) == 2);
        UT_ASSERT(t[0].wx == 100 && t[0].wy == 200 &&
                  t[0].colour == SCN_PANEL_COLOUR_RED);
        UT_ASSERT(t[1].wx == 300 && t[1].wy == 400 &&
                  t[1].colour == SCN_PANEL_COLOUR_CYAN);
        UT_ASSERT(scnPanelNeedleTargets(&list, t, 1) == 1 && t[0].wx == 100);
        UT_ASSERT(scnPanelNeedleTargets(&list, t, 0) == 0);
        UT_ASSERT(scnPanelNeedleTargets(NULL, t, 4) == 0);
        UT_ASSERT(scnPanelNeedleTargets(&list, NULL, 4) == 0);
    }
    return 0;
}
