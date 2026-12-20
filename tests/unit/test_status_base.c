/*
 * clientSimGetStatusBase: the base whose stock the status panel's base bars
 * show, which the 3D view's stock bars over a base read too. It must be the
 * nearest neutral or allied base nearer the player's own tank than the
 * base_status_range rule, and no base at all past that or when every base
 * near is an enemy's: the 3D view shows a base's stock only where the
 * status panel does.
 *
 * Driven on a client joined in process: the bases' owners are set on the
 * client's own sim as each case wants, and the tank is set down near them.
 */

#include <string.h>

#include "global.h"
#include "server_sim.h"
#include "game_sim.h"              /* GameSim.bs, .rules */
#include "bases.h"                 /* basesGetNumBases, basesGetClosest */
#include "tank.h"                  /* tankSetWorld */
#include "client_sim.h"
#include "client_net.h"            /* clientSimConnectLocal, clientSimNetTick */
#include "client_sim_internal.h"   /* MY_TANK */
#include "test_harness.h"

static WORLD sb_world(BYTE mapCoord) {
    return (WORLD)(((int)mapCoord << M_W_SHIFT_SIZE) + MAP_SQUARE_MIDDLE);
}

int run_status_base_pick(void) {
    ServerSim *sim = ut_make_running_sim("Stock");
    ClientSim *cs;
    GameSim   *gs;
    BYTE       me, enemy, n, i;
    WORLD      bx, by, range;
    int        ticks;

    UT_ASSERT(sim != NULL);
    cs = clientSimAlloc();
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    UT_ASSERT(clientSimConnectLocal(cs, sim, "Stock", "", 0, 0));
    for (ticks = 0; ticks < 40 && (clientSimGetBaseCount(cs) < 2 ||
                                   MY_TANK(cs) == NULL); ticks++) {
        clientSimNetTick(cs);
    }
    UT_ASSERT(MY_TANK(cs) != NULL);
    gs = clientSimGetGameSim(cs);
    n = basesGetNumBases(&gs->bs);
    UT_ASSERT_MSG(n >= 2, "the client holds %u bases", (unsigned) n);
    UT_ASSERT(clientSimGetStatusBase(NULL) == 0);

    me    = clientSimGetMyPlayerNum(cs);
    enemy = (BYTE) ((me + 1) % MAX_TANKS);
    for (i = 0; i < n; i++) {
        (*gs->bs).item[i].owner = enemy;
    }
    bx    = sb_world((*gs->bs).item[0].x);
    by    = sb_world((*gs->bs).item[0].y);
    range = (WORLD) gs->rules.base_status_range;

    /* Every base an enemy's: none, even with the tank on one. */
    tankSetWorld(gs, &MY_TANK(cs), bx, by, 0, false);
    UT_ASSERT_MSG(clientSimGetStatusBase(cs) == 0,
                  "an enemy base's stock is not the panel's to show");

    /* The base under the tank neutral, then the player's own. */
    (*gs->bs).item[0].owner = NEUTRAL;
    UT_ASSERT(clientSimGetStatusBase(cs) == 1);
    (*gs->bs).item[0].owner = me;
    UT_ASSERT(clientSimGetStatusBase(cs) == 1);

    /* Just inside the range and just past it, the other bases still enemy. */
    if (bx - range + 16 >= 0) {
        tankSetWorld(gs, &MY_TANK(cs), bx - range + 16, by, 0, false);
    } else {
        tankSetWorld(gs, &MY_TANK(cs), bx + range - 16, by, 0, false);
    }
    UT_ASSERT_MSG(clientSimGetStatusBase(cs) == 1,
                  "a base just inside base_status_range is the panel's base");
    if (bx - range - 16 >= 0) {
        tankSetWorld(gs, &MY_TANK(cs), bx - range - 16, by, 0, false);
    } else {
        tankSetWorld(gs, &MY_TANK(cs), bx + range + 16, by, 0, false);
    }
    UT_ASSERT_MSG(clientSimGetStatusBase(cs) == 0,
                  "a base past base_status_range is not the panel's base");

    /* With every base the player's, the pick is the panel's own. */
    for (i = 0; i < n; i++) {
        (*gs->bs).item[i].owner = me;
    }
    for (i = 0; i < n; i++) {
        WORLD wx = (WORLD) ((*gs->bs).item[i].x < 128
                                ? sb_world((*gs->bs).item[i].x) + 300
                                : sb_world((*gs->bs).item[i].x) - 300);
        WORLD wy = sb_world((*gs->bs).item[i].y);
        BYTE  want;
        tankSetWorld(gs, &MY_TANK(cs), wx, wy, 0, false);
        want = basesGetClosest(gs, wx, wy);
        if (want == BASE_NOT_FOUND) want = 0;
        UT_ASSERT_MSG(clientSimGetStatusBase(cs) == want,
                      "beside base %u the pick is %u, the panel's %u",
                      (unsigned) (i + 1),
                      (unsigned) clientSimGetStatusBase(cs), (unsigned) want);
        UT_ASSERT(want != 0);
    }

    clientSimDestroy(cs);
    serverSimDestroy(sim);
    return 0;
}
