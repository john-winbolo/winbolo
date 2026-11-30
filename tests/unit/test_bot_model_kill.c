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
