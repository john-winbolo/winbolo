/*
 * cost_to's two per-search options (test_pf_cost_cap_enemy_view.c), used by
 * the GoalHunter builder-trip race (BUILDER_TRIP_RACE_FAST):
 *
 *   max_cost: no node past the cap is opened; the closed node nearest the
 *     destination is kept (brainPathfinderLastSearchBest) so the caller can
 *     trace the drive that far.
 *   enemy_view: the tiles are priced as an enemy tank sees them: pill
 *     danger from the enemy-view window only (danger_grid, which is our own
 *     view, is not read), no mine penalty, no overlay.
 *
 * No option = brainPathfinderCostToEx exactly.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "brain_pathfinder.h"
#include "test_harness.h"

#define TT_GRASS 7
#define MAPSZ    256

static BYTE g_map[MAPSZ * MAPSZ];

static BrainPathfinder *open_grass(void) {
    BrainPathfinder *pf;
    memset(g_map, TT_GRASS, sizeof(g_map));
    pf = brainPathfinderCreate();
    if (pf) brainPathfinderSetMap(pf, g_map);
    return pf;
}

static float view_cost(BrainPathfinder *pf, int sx, int sy, int dx, int dy,
                       float max_cost, int enemy_view) {
    return brainPathfinderCostToView(pf, sx, sy, dx, dy, 0, 0, 0, 0, 40,
                                     4000, 1, max_cost, enemy_view);
}

int run_pf_cost_to_cap_best_node(void) {
    BrainPathfinder *pf = open_grass();
    int bx, by, n;
    float bg, full, capped, half;
    int px[64], py[64];
    UT_ASSERT(pf != NULL);

    full = brainPathfinderCostToEx(pf, 100, 100, 130, 100, 0, 0, 0, 0, 40, 4000, 1);
    UT_ASSERT_MSG(full < 1e29f, "no route (%g)", full);
    UT_ASSERT_MSG(!brainPathfinderLastSearchBest(pf, &bx, &by, &bg),
                  "an uncapped search has no best node");
    UT_ASSERT(view_cost(pf, 100, 100, 130, 100, -1.0f, 0) == full);

    capped = view_cost(pf, 100, 100, 130, 100, full, 0);
    UT_ASSERT_MSG(capped == full, "cap = the cost: still reached (%g vs %g)", capped, full);

    half = full * 0.5f;
    capped = view_cost(pf, 100, 100, 130, 100, half, 0);
    UT_ASSERT_MSG(capped >= 1e29f, "half the cost: not reached (%g)", capped);
    UT_ASSERT(brainPathfinderLastSearchBest(pf, &bx, &by, &bg));
    UT_ASSERT_MSG(by == 100 && bx > 105 && bx < 130 && bg <= half,
                  "best (%d,%d) g=%g cap %g", bx, by, bg, half);
    n = brainPathfinderTraceLastSearchPath(pf, bx, by, px, py, 64);
    UT_ASSERT_MSG(n >= 2 && px[0] == 100 && py[0] == 100
                  && px[n - 1] == bx && py[n - 1] == by,
                  "trace to the best node (n=%d)", n);

    /* The cap is on drive cost only: enemy-view danger on every square of
     * the way does not shorten the reach. (Danger low enough that its
     * armour drain does not close the way: 30 squares of 1 armour each.) */
    {
        static float win[64 * 64];
        int k;
        for (k = 0; k < 64 * 64; k++) win[k] = 20.0f;
        brainPathfinderLoadEnemyDangerWindow(pf, 90, 70, 64, win);
        capped = view_cost(pf, 100, 100, 130, 100, full, 1);
        UT_ASSERT_MSG(capped < 1e29f && capped > full,
                      "danger priced, reach kept (%g, drive %g)", capped, full);
        brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);
    }

    /* The next uncapped search drops the best node. */
    (void)brainPathfinderCostToEx(pf, 100, 100, 110, 100, 0, 0, 0, 0, 40, 4000, 1);
    UT_ASSERT(!brainPathfinderLastSearchBest(pf, NULL, NULL, NULL));
    brainPathfinderDestroy(pf);
    return 0;
}

int run_pf_cost_to_enemy_view(void) {
    BrainPathfinder *pf = open_grass();
    float base, own_red, enemy_red, own_green, enemy_green, mine_own, mine_enemy;
    float win[30 * 30];
    int y, k;
    UT_ASSERT(pf != NULL);

    base = view_cost(pf, 100, 100, 140, 100, -1.0f, 0);
    UT_ASSERT(base < 1e29f);

    /* A pill we see as red: its danger is in danger_grid (our view). */
    for (y = 80; y <= 120; y++) brainPathfinderSetDanger(pf, 120, y, 200.0f);
    own_red = view_cost(pf, 100, 100, 140, 100, -1.0f, 0);
    enemy_red = view_cost(pf, 100, 100, 140, 100, -1.0f, 1);
    UT_ASSERT_MSG(own_red > base, "our search prices the red pill (%g vs %g)", own_red, base);
    UT_ASSERT_MSG(enemy_red == base, "enemy view: red pill gives no danger (%g vs %g)",
                  enemy_red, base);

    /* The same danger as OUR green pill, in the enemy-view window: the enemy
     * pays it as we pay a red one. Window 30 x 30 from (110, 85). */
    for (y = 80; y <= 120; y++) brainPathfinderSetDanger(pf, 120, y, 0.0f);
    for (k = 0; k < 30 * 30; k++) win[k] = (k % 30 == 10) ? 200.0f : 0.0f;
    brainPathfinderLoadEnemyDangerWindow(pf, 110, 85, 30, win);
    own_green = view_cost(pf, 100, 100, 140, 100, -1.0f, 0);
    enemy_green = view_cost(pf, 100, 100, 140, 100, -1.0f, 1);
    UT_ASSERT_MSG(own_green == base, "our search: a green pill gives us no danger (%g)", own_green);
    UT_ASSERT_MSG(enemy_green > base, "enemy view: green pill danger priced (%g vs %g)",
                  enemy_green, base);
    /* Our own search with that danger as red would cost the same, except
     * outside the window (rows 80..84 and 115..120 are not in it): the
     * cheapest way through crosses inside both. */
    for (y = 85; y < 115; y++) brainPathfinderSetDanger(pf, 120, y, 200.0f);
    own_red = view_cost(pf, 100, 100, 140, 100, -1.0f, 0);
    UT_ASSERT_MSG(fabsf(own_red - enemy_green) < 1e-3f,
                  "enemy view prices like our own search (%g vs %g)", enemy_green, own_red);
    for (y = 85; y < 115; y++) brainPathfinderSetDanger(pf, 120, y, 0.0f);

    /* A new window clears the old one. */
    for (k = 0; k < 30 * 30; k++) win[k] = 0.0f;
    brainPathfinderLoadEnemyDangerWindow(pf, 10, 10, 30, win);
    UT_ASSERT(view_cost(pf, 100, 100, 140, 100, -1.0f, 1) == base);
    brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);

    /* A mine we know of: our search pays the mine penalty, the enemy view
     * does not. */
    for (y = 90; y <= 110; y++) g_map[y * MAPSZ + 120] |= 0x80;
    mine_own = view_cost(pf, 100, 100, 140, 100, -1.0f, 0);
    mine_enemy = view_cost(pf, 100, 100, 140, 100, -1.0f, 1);
    UT_ASSERT_MSG(mine_own > base && mine_enemy == base,
                  "mines: own %g, enemy %g, base %g", mine_own, mine_enemy, base);
    brainPathfinderDestroy(pf);
    return 0;
}
