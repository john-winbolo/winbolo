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

/* ---- BUILDER_TRIP_RACE_REACH: brainPathfinderReachFlood ---------------- */

#define TT_BUILDING_T 0

static float reach_at(const BrainPathfinder *pf, int x, int y) {
    int i;
    for (i = 0; i < pf->reach_n; i++) {
        if (pf->reach_sq[i] == y * MAPSZ + x) return pf->reach_t[i];
    }
    return -1.0f;
}

static void grass_speed(float sp[16]) {
    int i;
    for (i = 0; i < 16; i++) sp[i] = 0.0f;
    sp[TT_GRASS] = 12.0f;
}

int run_pf_reach_flood(void) {
    BrainPathfinder *pf = open_grass();
    float sp[16], t, t_wall;
    int n, x;
    static float win[64 * 64];
    UT_ASSERT(pf != NULL);
    grass_speed(sp);

    /* Open grass: 10 squares east = 10 x 256 / 12 ticks; start at 0. */
    n = brainPathfinderReachFlood(pf, 100, 100, sp, 400.0f, NULL, 0, 0);
    UT_ASSERT(n > 100 && n == pf->reach_n);
    UT_ASSERT(reach_at(pf, 100, 100) == 0.0f);
    t = reach_at(pf, 110, 100);
    UT_ASSERT_MSG(fabsf(t - 10.0f * 256.0f / 12.0f) < 0.01f, "10 east at %g", t);
    t = reach_at(pf, 105, 105);
    UT_ASSERT_MSG(fabsf(t - 5.0f * 1.41f * 256.0f / 12.0f) < 0.01f, "5 diagonal at %g", t);

    /* The cap: nothing past it. 150 ticks = 7.03 squares east. */
    n = brainPathfinderReachFlood(pf, 100, 100, sp, 150.0f, NULL, 0, 0);
    UT_ASSERT(reach_at(pf, 107, 100) > 0.0f && reach_at(pf, 108, 100) < 0.0f);
    for (x = 0; x < n; x++) UT_ASSERT(pf->reach_t[x] <= 150.0f);

    /* Wall end: wall y=105, x 80..110; start (100,108) south of it. The
     * square (100,102) north is reached round the east end, later than a
     * straight drive would be; (100,105) (wall) never. */
    for (x = 80; x <= 110; x++) g_map[105 * MAPSZ + x] = TT_BUILDING_T;
    brainPathfinderReachFlood(pf, 100, 108, sp, 1000.0f, NULL, 0, 0);
    t_wall = reach_at(pf, 100, 102);
    UT_ASSERT_MSG(t_wall > 20.0f * 256.0f / 12.0f, "round the end at %g", t_wall);
    UT_ASSERT(reach_at(pf, 100, 105) < 0.0f);
    UT_ASSERT(reach_at(pf, 111, 105) > 0.0f);
    /* Too short a cap for the way round: not reached. */
    brainPathfinderReachFlood(pf, 100, 108, sp, 6.0f * 256.0f / 12.0f, NULL, 0, 0);
    UT_ASSERT(reach_at(pf, 100, 102) < 0.0f);
    for (x = 80; x <= 110; x++) g_map[105 * MAPSZ + x] = TT_GRASS;

    /* A live pill square (block list) is never driven onto, and its
     * corners are shut: a column of 3 blocked squares at x=103. */
    {
        int32_t blk[3] = { 99 * MAPSZ + 103, 100 * MAPSZ + 103, 101 * MAPSZ + 103 };
        float t_open;
        brainPathfinderReachFlood(pf, 100, 100, sp, 400.0f, NULL, 0, 0);
        t_open = reach_at(pf, 106, 100);
        brainPathfinderReachFlood(pf, 100, 100, sp, 400.0f, blk, 3, 0);
        UT_ASSERT(reach_at(pf, 103, 100) < 0.0f && reach_at(pf, 103, 99) < 0.0f);
        UT_ASSERT_MSG(reach_at(pf, 106, 100) > t_open + 1.0f, "round the pills: %g vs %g",
                      reach_at(pf, 106, 100), t_open);
        /* The block marks are cleared: the next flood without it is open. */
        brainPathfinderReachFlood(pf, 100, 100, sp, 400.0f, NULL, 0, 0);
        UT_ASSERT(reach_at(pf, 103, 100) > 0.0f);
    }

    /* Danger never closes a square: a window of very high enemy-view
     * danger (its armour drain would shut every square for cost_to with
     * 40 armour) leaves the reach and the arrival ticks as they were. */
    for (x = 0; x < 64 * 64; x++) win[x] = 60000.0f;
    brainPathfinderLoadEnemyDangerWindow(pf, 70, 70, 64, win);
    UT_ASSERT(view_cost(pf, 100, 100, 110, 100, -1.0f, 1) >= 1e29f);
    brainPathfinderReachFlood(pf, 100, 100, sp, 400.0f, NULL, 0, 0);
    t = reach_at(pf, 110, 100);
    UT_ASSERT_MSG(fabsf(t - 10.0f * 256.0f / 12.0f) < 0.01f, "danger: 10 east at %g", t);
    brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);

    /* Danger steers: a danger band on x=105 except a gap at y=110; the
     * cheapest way to (110,100) goes through the gap, so it arrives later. */
    for (x = 0; x < 64 * 64; x++) win[x] = ((x % 64) == 105 - 70 && (x / 64) != 110 - 70) ? 2000.0f : 0.0f;
    brainPathfinderLoadEnemyDangerWindow(pf, 70, 70, 64, win);
    brainPathfinderReachFlood(pf, 100, 100, sp, 1000.0f, NULL, 0, 0);
    t = reach_at(pf, 110, 100);
    UT_ASSERT_MSG(t > 10.0f * 256.0f / 12.0f + 1.0f, "steered round the band: %g", t);
    UT_ASSERT(reach_at(pf, 105, 100) > 0.0f);
    /* time_order (C.TRIP_RACE_REACH_TIME_ORDER): ordered by drive time,
     * the band does not steer it; the straight drive is the fastest. */
    brainPathfinderReachFlood(pf, 100, 100, sp, 1000.0f, NULL, 0, 1);
    t = reach_at(pf, 110, 100);
    UT_ASSERT_MSG(fabsf(t - 10.0f * 256.0f / 12.0f) < 0.01f, "time order: 10 east at %g", t);
    /* Every square is at its fastest drive, never later than the cost order
     * gives it, and the cap still holds. */
    {
        static float t_cost[MAPSZ * MAPSZ];
        int k, n_cost, n_time;
        for (k = 0; k < MAPSZ * MAPSZ; k++) t_cost[k] = -1.0f;
        n_cost = brainPathfinderReachFlood(pf, 100, 100, sp, 300.0f, NULL, 0, 0);
        for (k = 0; k < n_cost; k++) t_cost[pf->reach_sq[k]] = pf->reach_t[k];
        n_time = brainPathfinderReachFlood(pf, 100, 100, sp, 300.0f, NULL, 0, 1);
        UT_ASSERT_MSG(n_time >= n_cost, "time order lists %d < cost order %d", n_time, n_cost);
        for (k = 0; k < n_time; k++) {
            float tc = t_cost[pf->reach_sq[k]];
            UT_ASSERT(pf->reach_t[k] <= 300.0f);
            UT_ASSERT_MSG(tc < 0.0f || pf->reach_t[k] <= tc + 0.01f, "sq %d: %g > %g",
                          pf->reach_sq[k], pf->reach_t[k], tc);
        }
    }
    brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);
    brainPathfinderDestroy(pf);
    return 0;
}

int run_pf_enemy_danger_union(void) {
    BrainPathfinder *pf = open_grass();
    float a[15 * 15], b[15 * 15];
    int k;
    UT_ASSERT(pf != NULL);
    for (k = 0; k < 15 * 15; k++) { a[k] = 10.0f; b[k] = 20.0f; }
    brainPathfinderLoadEnemyDangerWindow(pf, 100, 100, 15, a);
    brainPathfinderAddEnemyDangerWindow(pf, 110, 100, 15, b);
    UT_ASSERT(pf->enemy_danger_grid[100 * MAPSZ + 100] == 10);
    UT_ASSERT(pf->enemy_danger_grid[100 * MAPSZ + 112] == 20);   /* later wins */
    UT_ASSERT(pf->enemy_danger_grid[100 * MAPSZ + 124] == 20);
    UT_ASSERT(pf->enemy_danger_grid[100 * MAPSZ + 125] == 0);
    /* A new load clears both. */
    brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);
    UT_ASSERT(pf->enemy_danger_grid[100 * MAPSZ + 100] == 0);
    UT_ASSERT(pf->enemy_danger_grid[100 * MAPSZ + 124] == 0);
    /* Add with nothing loaded = a load. */
    brainPathfinderAddEnemyDangerWindow(pf, 50, 50, 15, a);
    UT_ASSERT(pf->enemy_danger_grid[50 * MAPSZ + 50] == 10);
    brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);
    UT_ASSERT(pf->enemy_danger_grid[50 * MAPSZ + 50] == 0);
    brainPathfinderDestroy(pf);
    return 0;
}
