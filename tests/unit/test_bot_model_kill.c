/*
 * The model budget kill (test_bot_model_kill.c).
 *
 * -brain-model-kill on|off: under -brain-model-clock, the budget hook kills a
 * think when its model elapsed ns reaches the model target (brain.targetMs),
 * the real kill's rule on model time. Default on with the model clock, never
 * without it. These tests pin the kill decision and the flag.
 */

#include <stdint.h>

#include "global.h"
#include "bot_manager.h"
#include "test_harness.h"

int run_bot_model_kill_decision_and_flag(void) {
    /* The limit: the model target in ns, rounded. */
    UT_ASSERT_MSG(botManagerModelKillLimitNs(4.5) == 4500000ull, "4.5 ms limit %llu",
                  (unsigned long long)botManagerModelKillLimitNs(4.5));
    UT_ASSERT_MSG(botManagerModelKillLimitNs(16.4566) == 16456600ull, "16.4566 ms limit %llu",
                  (unsigned long long)botManagerModelKillLimitNs(16.4566));
    UT_ASSERT(botManagerModelKillLimitNs(0.0) == 0);
    UT_ASSERT(botManagerModelKillLimitNs(-1.0) == 0);

    /* Kill at or past the limit, as the real hook kills at now >= deadline. */
    UT_ASSERT(!botManagerModelKillDue(4499999ull, 4500000ull));
    UT_ASSERT(botManagerModelKillDue(4500000ull, 4500000ull));
    UT_ASSERT(botManagerModelKillDue(9000000ull, 4500000ull));
    /* Limit 0 = the model kill is off: never. */
    UT_ASSERT(!botManagerModelKillDue(UINT64_MAX, 0));

    /* The flag. Without the model clock it is never on. The setting is
     * process-wide, so take every result first and put "on" back (the
     * default) before any assert can return early. */
    {
        int clockOn = botManagerGetModelClockOn();
        int setOff  = botManagerSetModelKill("off");
        int offNow  = botManagerGetModelKillOn();
        int setBad  = botManagerSetModelKill("yes");
        int setNull = botManagerSetModelKill(NULL);
        int offKept = botManagerGetModelKillOn();
        int setOn   = botManagerSetModelKill("on");
        int onNow   = botManagerGetModelKillOn();
        UT_ASSERT(setOff);
        UT_ASSERT(!offNow);
        UT_ASSERT(!setBad);
        UT_ASSERT(!setNull);
        UT_ASSERT(!offKept);
        UT_ASSERT(setOn);
        UT_ASSERT_MSG(onNow == clockOn, "kill on = %d with model clock %d", onNow, clockOn);
    }
    return 0;
}

/* The model kill charges the fixed think cost as the think runs, by the
 * budget hook's fires (botMcFixedSoFarPs): 0 at 0 fires, in proportion up
 * to the typical fire count (187 alive, 13 dead), the whole cost from there
 * on, and the dead cost for a dead tank. */
int run_bot_model_kill_fixed_so_far(void) {
    uint64_t full = botManagerModelFixedSoFarPs(187u, 0);
    uint64_t fullDead = botManagerModelFixedSoFarPs(13u, 1);

    UT_ASSERT_MSG(full > 0 && fullDead > 0 && full != fullDead,
                  "full alive %llu, full dead %llu", (unsigned long long)full,
                  (unsigned long long)fullDead);
    UT_ASSERT(botManagerModelFixedSoFarPs(0u, 0) == 0);
    UT_ASSERT(botManagerModelFixedSoFarPs(0u, 1) == 0);
    /* Half way: the share is in proportion, rounded down. */
    UT_ASSERT_MSG(botManagerModelFixedSoFarPs(93u, 0) == full * 93u / 187u,
                  "alive at 93 fires %llu, want %llu",
                  (unsigned long long)botManagerModelFixedSoFarPs(93u, 0),
                  (unsigned long long)(full * 93u / 187u));
    UT_ASSERT(botManagerModelFixedSoFarPs(186u, 0) < full);
    UT_ASSERT(botManagerModelFixedSoFarPs(6u, 1) == fullDead * 6u / 13u);
    UT_ASSERT(botManagerModelFixedSoFarPs(12u, 1) < fullDead);
    /* Full from the typical count on, never more. */
    UT_ASSERT(botManagerModelFixedSoFarPs(188u, 0) == full);
    UT_ASSERT(botManagerModelFixedSoFarPs(100000u, 0) == full);
    UT_ASSERT(botManagerModelFixedSoFarPs(14u, 1) == fullDead);
    UT_ASSERT(botManagerModelFixedSoFarPs(100000u, 1) == fullDead);
    /* It only grows with the fires, so a kill that is due stays due. */
    {
        uint64_t prev = 0;
        for (uint32_t f = 0; f <= 200u; f++) {
            uint64_t v = botManagerModelFixedSoFarPs(f, 0);
            UT_ASSERT_MSG(v >= prev, "alive share fell at fire %u", f);
            prev = v;
        }
    }
    /* The docs' example: a target of 2.97 against a fixed cost of 3.09 is
     * first reached at fire 180 with no C work. */
    {
        uint32_t f = 0;
        while (f < 187u &&
               botManagerModelFixedSoFarPs(f, 0) * 309u < full * 297u) {
            f++;
        }
        UT_ASSERT_MSG(f == 180u, "2.97 of 3.09 reached at fire %u, want 180", f);
    }
    return 0;
}
