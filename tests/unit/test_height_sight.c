/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Line of sight over ground height: the height_sight rule (sight.h).
 *
 *   height_sight_rules    - which rules a game masks under: the lobby's Line
 *     Of Sight setting and the height_sight rule, each on its own switch;
 *     and the rule goes to clients on the rules event.
 *   height_sight_flat     - on a flat map the height rule hides nothing and
 *     shows nothing: with walls and woods on the map the mask is the one the
 *     walls rule builds alone.
 *   height_sight_ridge    - a ridge hides the ground behind it, from both
 *     sides, and is itself seen.
 *   height_sight_valley   - from one side of a valley the far side is seen;
 *     the floor under the near edge is hidden from further back and seen
 *     from the edge.
 *   height_sight_plateau  - from below, the edge of a plateau is seen and
 *     its top past the edge is not; from the plateau's edge a player sees
 *     over a building on the low ground, which the walls rule alone hides.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "types.h"
#include "sight.h"
#include "game_sim.h"
#include "sim_rules.h"
#include "view_policy.h"
#include "control_event.h"
#include "transport_control_codec.h"
#include "test_harness.h"

static struct mapObj hsMapObj;
static map           hsMap = &hsMapObj;
static BYTE          hsVis[SIGHT_MASK_BYTES];
static BYTE          hsVisB[SIGHT_MASK_BYTES];

static void hsClear(void) {
    memset(hsMapObj.mapItem, GRASS, sizeof(hsMapObj.mapItem));
    memset(hsMapObj.height, 0, sizeof(hsMapObj.height));
}

/* Sets the ground of a rectangle, both ends included. */
static void hsRaise(int left, int top, int right, int bottom, int h) {
    int x, y;

    for (x = left; x <= right; x++) {
        for (y = top; y <= bottom; y++) hsMapObj.height[x][y] = (BYTE) h;
    }
}

static OverviewRect hsBlock(int left, int top, int right, int bottom) {
    OverviewRect r;

    memset(&r, 0, sizeof(r));
    r.alpha = 255;
    r.left = left;
    r.top = top;
    r.right = right;
    r.bottom = bottom;
    return r;
}

/* Whether (x, y) is seen from (ox, oy) under the rules. */
static bool hsSees(int ox, int oy, int x, int y, unsigned rules) {
    /* The widest block the mask is built for, with the eye in the middle. */
    OverviewRect block = hsBlock(ox - SIGHT_MAX_HALF, oy - SIGHT_MAX_HALF,
                                 ox + SIGHT_MAX_HALF, oy + SIGHT_MAX_HALF);

    memset(hsVis, 0x5A, sizeof(hsVis));
    sightBuildMaskRules(&hsMap, NULL, (BYTE) ox, (BYTE) oy, SIGHT_SUB_CENTRE,
                        SIGHT_SUB_CENTRE, &block, hsVis, rules);
    return hsVis[(y - block.top) * SIGHT_MAX_SIDE + (x - block.left)] == 1;
}

int run_height_sight_rules(void) {
    struct GameSim *sim = (struct GameSim *) calloc(1, sizeof(*sim));

    UT_ASSERT(sim != NULL);
    simRulesClassic(&sim->rules);
    UT_ASSERT(sightRulesFor(sim, (BYTE) lineOfSightOff) == 0);
    UT_ASSERT(sightRulesFor(NULL, (BYTE) lineOfSightOff) == 0);
    UT_ASSERT(sightRulesFor(sim, (BYTE) lineOfSightBuildingsAndTrees) ==
              SIGHT_RULE_WALLS);
    sim->rules.height_sight = 1;
    UT_ASSERT(sightRulesFor(sim, (BYTE) lineOfSightOff) == SIGHT_RULE_HEIGHTS);
    UT_ASSERT(sightRulesFor(sim, (BYTE) lineOfSightBuildingsAndTrees) ==
              (SIGHT_RULE_WALLS | SIGHT_RULE_HEIGHTS));

    /* The table takes 0 and 1 and nothing else. */
    {
        char why[160];

        UT_ASSERT(simRulesValidate(&sim->rules, why, sizeof(why)));
        sim->rules.height_sight = 2;
        UT_ASSERT_MSG(!simRulesValidate(&sim->rules, why, sizeof(why)),
                      "height_sight 2 was accepted");
    }
    free(sim);

    /* It goes to clients with the other two height rules. */
    {
        ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_SIM_RULES);
        ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_SIM_RULES);
        ControlEvent evt, back;
        uint8_t      buf[1024];
        size_t       len = 0;
        SimRules     rules;

        simRulesClassic(&rules);
        rules.height_sight = 1;
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_SIM_RULES;
#define HS_FILL(name) evt.u.simRules.name = rules.name;
        CTRL_SIM_RULES_ALL_FIELDS(HS_FILL)
#undef HS_FILL
        UT_ASSERT(enc != NULL && dec != NULL);
        UT_ASSERT(enc(&evt, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
        /* height_sight is the last rule of the tail, so the whole tail
           goes. */
        UT_ASSERT(len == CTRL_SIM_RULES_EXT4_BODY_LEN);
        UT_ASSERT(dec(buf, len, &back));
        UT_ASSERT_MSG(back.u.simRules.height_sight == 1 &&
                          back.u.simRules.height_step_block == 0,
                      "the rules event carried sight %d and step %d",
                      (int) back.u.simRules.height_sight,
                      (int) back.u.simRules.height_step_block);
    }
    return 0;
}

int run_height_sight_flat(void) {
    OverviewRect block = hsBlock(100 - SIGHT_MAX_HALF, 100 - SIGHT_MAX_HALF,
                                 100 + SIGHT_MAX_HALF, 100 + SIGHT_MAX_HALF);
    uint32_t     rng = 0x1234567u;
    int          i, x, y;

    hsClear();
    /* Walls and woods scattered round the eye, on level ground. */
    for (i = 0; i < 130; i++) {
        rng = rng * 1664525u + 1013904223u;
        x = block.left + (int) ((rng >> 8) % SIGHT_MAX_SIDE);
        y = block.top + (int) ((rng >> 16) % SIGHT_MAX_SIDE);
        if (x == 100 && y == 100) continue;
        hsMapObj.mapItem[x][y] = (BYTE) ((i % 3 == 0) ? FOREST : BUILDING);
    }

    memset(hsVis, 0x5A, sizeof(hsVis));
    memset(hsVisB, 0xA5, sizeof(hsVisB));
    sightBuildMaskRules(&hsMap, NULL, 100, 100, 37, 201, &block, hsVis,
                        SIGHT_RULE_WALLS | SIGHT_RULE_HEIGHTS);
    sightBuildMask(&hsMap, NULL, 100, 100, 37, 201, &block, hsVisB);
    UT_ASSERT_MSG(memcmp(hsVis, hsVisB, SIGHT_MASK_BYTES) == 0,
                  "on a flat map the height rule changed what the walls hide");

    /* sightBuildMaskRules with the walls rule alone gives exactly what
       sightBuildMask gives. */
    memset(hsVis, 0x5A, sizeof(hsVis));
    sightBuildMaskRules(&hsMap, NULL, 100, 100, 37, 201, &block, hsVis,
                        SIGHT_RULE_WALLS);
    UT_ASSERT(memcmp(hsVis, hsVisB, SIGHT_MASK_BYTES) == 0);

    /* Heights alone on a flat map: every square is seen, walls or no. */
    memset(hsVis, 0x5A, sizeof(hsVis));
    sightBuildMaskRules(&hsMap, NULL, 100, 100, SIGHT_SUB_CENTRE,
                        SIGHT_SUB_CENTRE, &block, hsVis, SIGHT_RULE_HEIGHTS);
    for (i = 0; i < SIGHT_MASK_BYTES; i++) {
        UT_ASSERT_MSG(hsVis[i] == 1, "square %d of a flat block is hidden", i);
    }

    /* A slope that climbs evenly hides none of itself either. */
    hsClear();
    for (x = 90; x <= 104; x++) hsRaise(x, 80, x, 120, (x - 90) * 3);
    for (x = 91; x <= 104; x++) {
        UT_ASSERT_MSG(hsSees(90, 100, x, 100, SIGHT_RULE_HEIGHTS),
                      "square %d up an even slope is hidden from its foot", x);
        UT_ASSERT_MSG(hsSees(104, 100, x - 1, 100, SIGHT_RULE_HEIGHTS),
                      "square %d down an even slope is hidden from its top",
                      x - 1);
    }
    return 0;
}

int run_height_sight_ridge(void) {
    int y;

    hsClear();
    /* Two walls high, one square thick, running north to south. */
    hsRaise(105, 85, 105, 115, 2 * MAP_HEIGHT_PER_WALL);

    UT_ASSERT_MSG(hsSees(100, 100, 103, 100, SIGHT_RULE_HEIGHTS),
                  "the ground in front of the ridge is hidden");
    UT_ASSERT_MSG(hsSees(100, 100, 105, 100, SIGHT_RULE_HEIGHTS),
                  "the ridge itself is hidden");
    for (y = 96; y <= 104; y++) {
        UT_ASSERT_MSG(!hsSees(100, 100, 110, y, SIGHT_RULE_HEIGHTS),
                      "(110,%d) is seen through the ridge", y);
        UT_ASSERT_MSG(!hsSees(110, y, 100, 100, SIGHT_RULE_HEIGHTS),
                      "(100,100) is seen through the ridge from (110,%d)", y);
    }
    /* Round the end of it the ground is in plain view. */
    UT_ASSERT_MSG(hsSees(100, 118, 110, 118, SIGHT_RULE_HEIGHTS),
                  "ground past the end of the ridge is hidden");
    /* With the rule off the ridge is not there. */
    UT_ASSERT(hsSees(100, 100, 110, 100, 0));
    UT_ASSERT(hsSees(100, 100, 110, 100, SIGHT_RULE_WALLS));
    /* A player standing on the ridge sees both sides. */
    UT_ASSERT(hsSees(105, 100, 100, 100, SIGHT_RULE_HEIGHTS));
    UT_ASSERT(hsSees(105, 100, 112, 100, SIGHT_RULE_HEIGHTS));
    return 0;
}

int run_height_sight_valley(void) {
    hsClear();
    /* High ground with a valley five squares wide cut north to south. */
    hsRaise(80, 80, 120, 120, 3 * MAP_HEIGHT_PER_WALL);
    hsRaise(104, 80, 108, 120, 0);

    UT_ASSERT_MSG(hsSees(100, 100, 112, 100, SIGHT_RULE_HEIGHTS),
                  "the far side of the valley is hidden from the near side");
    UT_ASSERT_MSG(hsSees(100, 100, 109, 100, SIGHT_RULE_HEIGHTS),
                  "the far edge of the valley is hidden");
    UT_ASSERT_MSG(!hsSees(100, 100, 104, 100, SIGHT_RULE_HEIGHTS),
                  "the floor right under the near edge is seen from three "
                  "squares back");
    UT_ASSERT_MSG(hsSees(103, 100, 105, 100, SIGHT_RULE_HEIGHTS),
                  "the floor is hidden from the edge above it");
    /* From the floor, the edges are seen and the ground beyond them is not. */
    UT_ASSERT(hsSees(106, 100, 103, 100, SIGHT_RULE_HEIGHTS));
    UT_ASSERT_MSG(!hsSees(106, 100, 99, 100, SIGHT_RULE_HEIGHTS),
                  "the high ground past the edge is seen from the floor");
    return 0;
}

int run_height_sight_plateau(void) {
    unsigned both = SIGHT_RULE_WALLS | SIGHT_RULE_HEIGHTS;

    hsClear();
    hsRaise(110, 90, 120, 110, 3 * MAP_HEIGHT_PER_WALL);

    /* From below. */
    UT_ASSERT_MSG(hsSees(100, 100, 110, 100, SIGHT_RULE_HEIGHTS),
                  "the edge of the plateau is hidden from below");
    UT_ASSERT_MSG(!hsSees(100, 100, 114, 100, SIGHT_RULE_HEIGHTS),
                  "the top of the plateau past its edge is seen from below");
    /* From on top, level ground all the way. */
    UT_ASSERT(hsSees(112, 100, 119, 100, SIGHT_RULE_HEIGHTS));

    /* A building on the low ground. From the low ground it hides what is
       behind it under both rules... */
    hsMapObj.mapItem[106][100] = BUILDING;
    UT_ASSERT(!hsSees(109, 100, 102, 100, SIGHT_RULE_WALLS));
    UT_ASSERT_MSG(!hsSees(109, 100, 102, 100, both),
                  "a building is seen over from level ground");
    /* ...and from the plateau's edge the walls rule alone still hides it,
       while with heights the player sees over the building. */
    UT_ASSERT(!hsSees(110, 100, 100, 100, SIGHT_RULE_WALLS));
    UT_ASSERT_MSG(hsSees(110, 100, 100, 100, both),
                  "a player on the plateau's edge does not see over the "
                  "building below");
    UT_ASSERT(hsSees(110, 100, 106, 100, both));
    /* A building on the plateau is as tall as the eye is high there: it
       still hides the plateau behind it. */
    hsMapObj.mapItem[114][100] = BUILDING;
    UT_ASSERT_MSG(!hsSees(111, 100, 118, 100, both),
                  "a building on the same level is seen over");
    /* A wood is not seen over. */
    hsMapObj.mapItem[106][100] = GRASS;
    hsMapObj.mapItem[104][100] = FOREST;
    hsMapObj.mapItem[105][100] = FOREST;
    hsMapObj.mapItem[106][100] = FOREST;
    UT_ASSERT_MSG(!hsSees(110, 100, 100, 100, both),
                  "a wood is seen over from the plateau");
    return 0;
}
