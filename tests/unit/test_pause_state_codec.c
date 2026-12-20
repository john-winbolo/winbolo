/*
 * Body-codec round-trip coverage for CTRL_PAUSE_STATE — the server's bot
 * pause and game pause, and the state of the players' own pauses. The event
 * is delivered body-only, so the test resolves the encode/decode functions
 * through the body tables (transportControlCodecBodyEncoder / BodyDecoder)
 * the way the live control path does.
 *
 *   full   — every field set to a distinct non-zero value survives, each
 *            slot's pauses left in its own place.
 *   zeros  — the fields after who at 0 survive as 0.
 *   short  — a body one byte short is refused.
 *   long   — a body one byte long decodes to the values of the rest.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "global.h"
#include "control_event.h"
#include "pause_state.h"
#include "transport_control_codec.h"
#include "test_harness.h"

/* flags, reason, who, timeLeftSec 2, countdownSec, cooldownSec,
 * pausesPerPlayer, then one byte per slot. */
#define PAUSE_BODY_LEN (8 + MAX_TANKS)

static bool samePauseState(const ControlEvent *a, const ControlEvent *b) {
    return a->u.pauseState.flags           == b->u.pauseState.flags &&
           a->u.pauseState.reason          == b->u.pauseState.reason &&
           a->u.pauseState.who             == b->u.pauseState.who &&
           a->u.pauseState.timeLeftSec     == b->u.pauseState.timeLeftSec &&
           a->u.pauseState.countdownSec    == b->u.pauseState.countdownSec &&
           a->u.pauseState.cooldownSec     == b->u.pauseState.cooldownSec &&
           a->u.pauseState.pausesPerPlayer == b->u.pauseState.pausesPerPlayer &&
           memcmp(a->u.pauseState.pausesLeft, b->u.pauseState.pausesLeft,
                  MAX_TANKS) == 0;
}

int run_pause_event_codec_full(void) {
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_PAUSE_STATE);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_PAUSE_STATE);
    ControlEvent in, out;
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t len = 0;

    UT_ASSERT_MSG(enc != NULL, "no body encoder registered for CTRL_PAUSE_STATE");
    UT_ASSERT_MSG(dec != NULL, "no body decoder registered for CTRL_PAUSE_STATE");

    /* full — the flags are both known bits, so the mask keeps them all;
     * timeLeftSec uses both of its bytes; each slot's count differs. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_PAUSE_STATE;
    in.u.pauseState.flags           = SIM_PAUSE_FLAG_BOTS | SIM_PAUSE_FLAG_GAME;
    in.u.pauseState.reason          = SIM_PAUSE_REASON_TIME_LIMIT;
    in.u.pauseState.who             = 5;
    in.u.pauseState.timeLeftSec     = 0x1234;
    in.u.pauseState.countdownSec    = 7;
    in.u.pauseState.cooldownSec     = 9;
    in.u.pauseState.pausesPerPlayer = 11;
    for (int i = 0; i < MAX_TANKS; i++) {
        in.u.pauseState.pausesLeft[i] = (uint8_t)(0x40 + i);
    }
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == PAUSE_BODY_LEN, "the body is %u bytes, expected %u",
                  (unsigned)len, (unsigned)PAUSE_BODY_LEN);
    UT_ASSERT_MSG(buf[3] == 0x12 && buf[4] == 0x34,
                  "timeLeftSec must travel big-endian");
    UT_ASSERT_MSG(buf[5] == 7 && buf[6] == 9 && buf[7] == 11,
                  "countdown, cooldown and setting at %u %u %u, want 7 9 11",
                  (unsigned)buf[5], (unsigned)buf[6], (unsigned)buf[7]);
    UT_ASSERT_MSG(buf[8] == 0x40 && buf[8 + MAX_TANKS - 1] == 0x40 + MAX_TANKS - 1,
                  "the slots' counts must follow the setting, slot 0 first");
    memset(&out, 0, sizeof(out));
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT(out.type == CTRL_PAUSE_STATE);
    UT_ASSERT_MSG(samePauseState(&in, &out), "a full body did not survive");

    /* zeros — nothing paused on a server where players cannot pause. */
    in.u.pauseState.timeLeftSec     = 0;
    in.u.pauseState.countdownSec    = 0;
    in.u.pauseState.cooldownSec     = 0;
    in.u.pauseState.pausesPerPlayer = 0;
    memset(in.u.pauseState.pausesLeft, 0, sizeof(in.u.pauseState.pausesLeft));
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    memset(&out, 0xAA, sizeof(out));
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT_MSG(samePauseState(&in, &out), "a body with zeros did not survive");

    /* short — one byte short of the body. */
    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(!dec(buf, PAUSE_BODY_LEN - 1, &out),
                  "a body one byte short must be refused");

    /* long — a byte behind the body is not read. */
    {
        uint8_t longer[PAUSE_BODY_LEN + 1];
        ControlEvent first;
        memset(longer, 0, sizeof(longer));
        longer[0] = SIM_PAUSE_FLAG_GAME;
        longer[1] = SIM_PAUSE_REASON_MANUAL;
        longer[2] = SIM_PAUSE_WHO_CONSOLE;
        longer[4] = 0x3C;
        longer[5] = 3;
        longer[7] = 2;
        longer[8 + 1] = 2;
        longer[PAUSE_BODY_LEN] = 0xEE;
        memset(&first, 0, sizeof(first));
        UT_ASSERT(dec(longer, PAUSE_BODY_LEN, &first));
        memset(&out, 0, sizeof(out));
        UT_ASSERT_MSG(dec(longer, sizeof(longer), &out),
                      "a longer body must be read for its first %u bytes",
                      (unsigned)PAUSE_BODY_LEN);
        UT_ASSERT_MSG(samePauseState(&first, &out),
                      "a longer body decoded to other values than its first bytes");
        UT_ASSERT(out.u.pauseState.timeLeftSec == 60);
        UT_ASSERT(out.u.pauseState.who == SIM_PAUSE_WHO_CONSOLE);
        UT_ASSERT(out.u.pauseState.pausesLeft[1] == 2);
        UT_ASSERT(out.u.pauseState.pausesLeft[MAX_TANKS - 1] == 0);
    }

    return 0;
}
