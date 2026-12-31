/*
 * The host tier (test_bot_host_tier.c).
 *
 * CAPACITY_HOST_TIER: the host picks one capacity tier for all its bots from
 * the smoothed average of think ms / target ms. It drops at most 1 step per
 * second while the smoothed ratio is over 1.2, and rises 1 step only when the
 * ratio is under 0.7 and no drop condition was seen for 10 s. Game ticks are
 * 50 per second. Also the -brain-tier-player store.
 */

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "bot_manager.h"
#include "test_harness.h"

/* Cheaper-only off: the plain hold rule. */
static const BotHostTierCfg kCfg = { 1.0, 10.0, 1.2, 0.7, 0.0, 0.05 };
/* Cheaper-only on (today's defaults). */
static const BotHostTierCfg kCheap = { 1.0, 10.0, 1.2, 0.7, 1.0, 0.05 };

/* Cheaper-only, steady outside load that costs the same at every tier
 * (ratio 2.0 for 60 s): one probe drop 10 -> 9, then it sees 9 saves
 * nothing and stays at 9. */
int run_bot_host_tier_cheaper_equal_cost(void) {
    BotHostTier h;
    uint32_t k;
    int t = 10, minT = 10;
    botManagerHostTierReset(&h, 0);
    for (k = 0; k < 50 * 60; k++) {
        t = botManagerHostTierStep(&h, &kCheap, 2.0, k);
        if (t < minT) minT = t;
    }
    UT_ASSERT_MSG(t == 9, "equal cost per tier: tier %d after 60 s, expected 9", t);
    UT_ASSERT_MSG(minT == 9, "equal cost per tier: went down to %d", minT);
    return 0;
}

/* Cheaper-only, lower tiers really cost less (ratio 0.2 x tier): it keeps
 * dropping 1 step per second until the smoothed ratio is no longer over
 * 1.2 (tier 6 = 1.14), and no lower. */
int run_bot_host_tier_cheaper_real_savings(void) {
    BotHostTier h;
    uint32_t k;
    int t = 10;
    botManagerHostTierReset(&h, 0);
    for (k = 0; k < 50 * 60; k++) {
        t = botManagerHostTierStep(&h, &kCheap, 0.19 * (double)h.tier, k);
    }
    UT_ASSERT_MSG(t == 6, "cheaper lower tiers: tier %d after 60 s, expected 6", t);
    /* 1 step per second: drops at 0, 1 s and 2 s, so tier 7 at 2.5 s. */
    botManagerHostTierReset(&h, 0);
    for (k = 0; k < 125; k++) {
        t = botManagerHostTierStep(&h, &kCheap, 0.19 * (double)h.tier, k);
    }
    UT_ASSERT_MSG(t == 7, "not 1 step per second: tier %d at 2.5 s", t);
    return 0;
}

/* Feed `ratio` every tick from `from` to `to` - 1; return the tier. */
static int ht_run(BotHostTier *h, double ratio, uint32_t from, uint32_t to) {
    int t = h->tier;
    uint32_t k;
    for (k = from; k < to; k++) t = botManagerHostTierStep(h, &kCfg, ratio, k);
    return t;
}

/* Heavy load: 1 step per second, never faster, down to 1. */
int run_bot_host_tier_drop_hold(void) {
    BotHostTier h;
    int t;
    botManagerHostTierReset(&h, 0);
    UT_ASSERT_MSG(h.tier == 10, "reset tier %d", h.tier);
    t = botManagerHostTierStep(&h, &kCfg, 3.0, 0);
    UT_ASSERT_MSG(t == 9, "first drop condition: tier %d, expected 9", t);
    t = ht_run(&h, 3.0, 1, 50);
    UT_ASSERT_MSG(t == 9, "inside 1 s: tier %d, expected 9", t);
    t = botManagerHostTierStep(&h, &kCfg, 3.0, 50);
    UT_ASSERT_MSG(t == 8, "at 1 s: tier %d, expected 8", t);
    t = ht_run(&h, 3.0, 51, 50 * 20);
    UT_ASSERT_MSG(t == 1, "after 20 s: tier %d, expected 1", t);
    return 0;
}

/* Light load after a drop: no raise for 10 s, then 1 step per 10 s. */
int run_bot_host_tier_raise_hold(void) {
    BotHostTier h;
    int t;
    botManagerHostTierReset(&h, 0);
    t = botManagerHostTierStep(&h, &kCfg, 2.0, 0);    /* 10 -> 9 */
    UT_ASSERT_MSG(t == 9, "tier %d, expected 9", t);
    /* The smoothed ratio falls under 0.7 within a few ticks of 0.1 load. */
    t = ht_run(&h, 0.1, 1, 500);
    UT_ASSERT_MSG(t == 9, "raise before 10 s calm: tier %d", t);
    t = ht_run(&h, 0.1, 500, 520);
    UT_ASSERT_MSG(t == 10, "no raise 10 s after the last drop condition: tier %d", t);
    return 0;
}

/* A ratio between 0.7 and 1.2 holds; a drop condition restarts the clock. */
int run_bot_host_tier_hold_band(void) {
    BotHostTier h;
    int t;
    botManagerHostTierReset(&h, 0);
    t = botManagerHostTierStep(&h, &kCfg, 2.0, 0);    /* 10 -> 9 */
    t = ht_run(&h, 1.0, 1, 50 * 60);
    UT_ASSERT_MSG(t == 9, "ratio 1.0 for 60 s moved the tier: %d", t);
    /* A one-tick spike above 1.2 smoothed: drop condition at tick 3000. */
    botManagerHostTierReset(&h, 0);
    h.tier = 8;
    t = ht_run(&h, 0.1, 0, 499);
    UT_ASSERT_MSG(t == 8, "raise before 10 s: tier %d", t);
    h.ratioEwma = 2.0;                                  /* spike */
    t = botManagerHostTierStep(&h, &kCfg, 2.0, 499);    /* drop to 7 */
    UT_ASSERT_MSG(t == 7, "spike: tier %d, expected 7", t);
    t = ht_run(&h, 0.1, 500, 499 + 499);
    UT_ASSERT_MSG(t == 7, "raise inside 10 s of the spike: tier %d", t);
    t = ht_run(&h, 0.1, 499 + 499, 499 + 520);
    UT_ASSERT_MSG(t == 8, "no raise 10 s after the spike: tier %d", t);
    return 0;
}

/* Round start puts the host tier back to 10. */
int run_bot_host_tier_round_reset(void) {
    ServerSim *sim = ut_make_running_sim("Human");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    {
        int initTier = sim->botMgr.hostTier.tier;
        int afterTier;
        sim->botMgr.hostTier.tier = 3;
        botManagerOnGameStart(sim);
        afterTier = sim->botMgr.hostTier.tier;
        serverSimDestroy(sim);
        UT_ASSERT_MSG(initTier == 10, "init tier %d", initTier);
        UT_ASSERT_MSG(afterTier == 10, "tier %d after round start", afterTier);
    }
    return 0;
}

/* -brain-tier-player store: range checks, set and clear. */
int run_bot_tier_player_pin_store(void) {
    UT_ASSERT(!botManagerSetBrainTierPlayer(-1, 5));
    UT_ASSERT(!botManagerSetBrainTierPlayer(MAX_TANKS, 5));
    UT_ASSERT(!botManagerSetBrainTierPlayer(0, 11));
    UT_ASSERT(botManagerSetBrainTierPlayer(3, 7));
    UT_ASSERT_MSG(botManagerGetBrainTierPlayer(3) == 7, "pin %d", botManagerGetBrainTierPlayer(3));
    UT_ASSERT(botManagerGetBrainTierPlayer(2) == 0);
    UT_ASSERT(botManagerSetBrainTierPlayer(3, 0));
    UT_ASSERT(botManagerGetBrainTierPlayer(3) == 0);
    return 0;
}
