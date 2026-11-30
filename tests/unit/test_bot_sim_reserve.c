/*
 * The per-bot target's sim reserve (test_bot_sim_reserve.c).
 *
 * The per-bot brain target keeps back a reserve for the frame's non-brain
 * work: target = (20 - serial - reserve - 2) x runners / bots. The reserve
 * used to be a fixed 6 ms. -brain-sim-reserve auto (the default) measures
 * it from each frame instead: env = the envelope of the frame's non-brain
 * ms (up at once, down 2% per frame), reserve = clamp(1.5 x env + 0.5, 1, 6),
 * and 6 ms for the first 50 frames of a round. Under the model clock, auto is
 * a fixed integer-us reserve per profile. -brain-sim-reserve <ms> fixes it.
 *
 * These tests pin the numbers Andrew approved and the round-start reset.
 */

#include <math.h>
#include <string.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* sim->botMgr */
#include "bot_manager.h"
#include "test_harness.h"

static int sr_near(double a, double b) { return fabs(a - b) < 1e-9; }

/* The envelope and the reserve formula, as pure functions. */
int run_bot_sim_reserve_envelope_and_clamp(void) {
    /* Up at once. */
    UT_ASSERT_MSG(sr_near(botManagerSimReserveEnvStep(0.1, 3.0), 3.0), "env did not jump up");
    /* Down 2% of the gap. */
    UT_ASSERT_MSG(sr_near(botManagerSimReserveEnvStep(3.0, 1.0), 3.0 + 0.02 * (1.0 - 3.0)),
                  "env did not fall 2%% of the gap");
    /* A same-size sample holds it. */
    UT_ASSERT_MSG(sr_near(botManagerSimReserveEnvStep(2.0, 2.0), 2.0), "env moved on an equal sample");
    /* clamp(1.5 x env + 0.5, 1, 6). */
    UT_ASSERT_MSG(sr_near(botManagerSimReserveFromEnv(0.05), 1.0), "floor is not 1 ms");
    UT_ASSERT_MSG(sr_near(botManagerSimReserveFromEnv(1.0), 2.0), "1.5 x 1 + 0.5 != 2");
    UT_ASSERT_MSG(sr_near(botManagerSimReserveFromEnv(10.0), 6.0), "cap is not 6 ms");
    /* The model clock's fixed reserve per profile, integer us. */
    UT_ASSERT_MSG(botManagerModelSimReserveUs(1000u) == 1000u, "strong %u", botManagerModelSimReserveUs(1000u));
    UT_ASSERT_MSG(botManagerModelSimReserveUs(1270u) == 1071u, "medium %u", botManagerModelSimReserveUs(1270u));
    UT_ASSERT_MSG(botManagerModelSimReserveUs(2320u) == 1544u, "weak %u", botManagerModelSimReserveUs(2320u));
    UT_ASSERT_MSG(botManagerModelSimReserveUs(20000u) == 6000u, "cap %u", botManagerModelSimReserveUs(20000u));
    return 0;
}

/* auto: 6 ms for the first 50 frames, then the envelope; a round start goes
 * back to 6 ms; a fixed value wins over both. */
int run_bot_sim_reserve_auto_warmup_and_round_reset(void) {
    ServerSim *sim = ut_make_running_sim("Human");
    int k;
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    UT_ASSERT(botManagerSetSimReserve("auto"));

    /* Every frame: 0.4 ms of work, 0.2 of it brain = 0.2 ms non-brain. */
    for (k = 0; k < 49; k++) {
        sim->botMgr.lastBrainPhaseMs = 0.2;
        botManagerRecordFrameMs(sim, 0.4);
    }
    UT_ASSERT_MSG(sr_near(botManagerGetSimReserveMs(sim), 6.0),
                  "reserve %.3f before 50 frames, expected 6", botManagerGetSimReserveMs(sim));
    sim->botMgr.lastBrainPhaseMs = 0.2;
    botManagerRecordFrameMs(sim, 0.4);
    /* env = 0.2 -> 1.5 x 0.2 + 0.5 = 0.8 -> floor 1.0. */
    UT_ASSERT_MSG(sr_near(botManagerGetSimReserveMs(sim), 1.0),
                  "reserve %.3f after 50 frames, expected 1", botManagerGetSimReserveMs(sim));

    /* A 3 ms non-brain frame: up at once to 1.5 x 3 + 0.5 = 5. */
    sim->botMgr.lastBrainPhaseMs = 1.0;
    botManagerRecordFrameMs(sim, 4.0);
    UT_ASSERT_MSG(sr_near(botManagerGetSimReserveMs(sim), 5.0),
                  "reserve %.3f after a spike, expected 5", botManagerGetSimReserveMs(sim));

    /* Round start: back to 6 ms. */
    botManagerOnGameStart(sim);
    UT_ASSERT_MSG(sr_near(botManagerGetSimReserveMs(sim), 6.0),
                  "reserve %.3f after round start, expected 6", botManagerGetSimReserveMs(sim));

    /* Fixed wins, live. The reserve is process-wide, so take every result
     * first and put "auto" back before any assert can return early. */
    {
        int    set25    = botManagerSetSimReserve("2.5");
        double got25    = botManagerGetSimReserveMs(sim);
        /* The bot-count estimate keeps the fixed 6 ms reserve (one bot:
         * the whole budget, 20 - serial - 6 - 2). */
        double est      = botManagerComputePerBotTargetMs(sim, 1);
        double estWant  = 20.0 - sim->botMgr.serialMsEwma - 6.0 - 2.0;
        int    setFast  = botManagerSetSimReserve("fast");
        int    setNeg   = botManagerSetSimReserve("-1");
        int    set21    = botManagerSetSimReserve("21");
        int    setAuto  = botManagerSetSimReserve("auto");
        serverSimDestroy(sim);
        UT_ASSERT(set25);
        UT_ASSERT_MSG(sr_near(got25, 2.5), "fixed 2.5 not used (%.3f)", got25);
        UT_ASSERT_MSG(sr_near(est, estWant), "estimate %.3f, expected %.3f (fixed 6 ms)", est, estWant);
        UT_ASSERT(!setFast);
        UT_ASSERT(!setNeg);
        UT_ASSERT(!set21);
        UT_ASSERT(setAuto);
    }
    return 0;
}
