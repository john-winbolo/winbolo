/*
 * Body-codec round-trip coverage for CTRL_PAUSE_STATE — the server's bot
 * pause and game pause, and the numbers a player's own timeout will need.
 * The event is delivered body-only, so the test resolves the encode/decode
 * functions through the body tables (transportControlCodecBodyEncoder /
 * BodyDecoder) the way the live control path does.
 *
 *   full   — every field set to a distinct non-zero value survives.
 *   zeros  — the last four fields at 0 survive as 0.
 *   short  — a 7-byte body is refused.
 *   long   — a 9-byte body decodes to the values of its first 8 bytes.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "global.h"
#include "control_event.h"
#include "pause_state.h"
#include "transport_control_codec.h"
#include "test_harness.h"

static bool samePauseState(const ControlEvent *a, const ControlEvent *b) {
    return a->u.pauseState.flags           == b->u.pauseState.flags &&
           a->u.pauseState.reason          == b->u.pauseState.reason &&
           a->u.pauseState.who             == b->u.pauseState.who &&
           a->u.pauseState.timeLeftSec     == b->u.pauseState.timeLeftSec &&
           a->u.pauseState.countdownSec    == b->u.pauseState.countdownSec &&
           a->u.pauseState.pausesLeft      == b->u.pauseState.pausesLeft &&
           a->u.pauseState.pausesPerPlayer == b->u.pauseState.pausesPerPlayer;
}

int run_ctrl_pause_state_codec(void) {
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_PAUSE_STATE);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_PAUSE_STATE);
    ControlEvent in, out;
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t len = 0;

    UT_ASSERT_MSG(enc != NULL, "no body encoder registered for CTRL_PAUSE_STATE");
    UT_ASSERT_MSG(dec != NULL, "no body decoder registered for CTRL_PAUSE_STATE");

    /* full — the flags are both known bits, so the mask keeps them all;
     * timeLeftSec uses both of its bytes. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_PAUSE_STATE;
    in.u.pauseState.flags           = SIM_PAUSE_FLAG_BOTS | SIM_PAUSE_FLAG_GAME;
    in.u.pauseState.reason          = SIM_PAUSE_REASON_TIME_LIMIT;
    in.u.pauseState.who             = 5;
    in.u.pauseState.timeLeftSec     = 0x1234;
    in.u.pauseState.countdownSec    = 7;
    in.u.pauseState.pausesLeft      = 9;
    in.u.pauseState.pausesPerPlayer = 11;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == 8, "the body is %u bytes, expected 8", (unsigned)len);
    UT_ASSERT_MSG(buf[3] == 0x12 && buf[4] == 0x34,
                  "timeLeftSec must travel big-endian");
    memset(&out, 0, sizeof(out));
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT(out.type == CTRL_PAUSE_STATE);
    UT_ASSERT_MSG(samePauseState(&in, &out), "a full body did not survive");

    /* zeros — the four fields no pause uses yet. */
    in.u.pauseState.timeLeftSec     = 0;
    in.u.pauseState.countdownSec    = 0;
    in.u.pauseState.pausesLeft      = 0;
    in.u.pauseState.pausesPerPlayer = 0;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    memset(&out, 0xAA, sizeof(out));
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT_MSG(samePauseState(&in, &out), "a body with zeros did not survive");

    /* short — 7 bytes is one short of the body. */
    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(!dec(buf, 7, &out), "a 7-byte body must be refused");

    /* long — a later server may add a field behind the eight; the first
     * eight still decode as before. */
    {
        uint8_t longer[9] = { SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                              SIM_PAUSE_WHO_CONSOLE, 0x00, 0x3C, 3, 2, 4,
                              0xEE };
        ControlEvent first8;
        memset(&first8, 0, sizeof(first8));
        UT_ASSERT(dec(longer, 8, &first8));
        memset(&out, 0, sizeof(out));
        UT_ASSERT_MSG(dec(longer, sizeof(longer), &out),
                      "a 9-byte body must be read for its first 8 bytes");
        UT_ASSERT_MSG(samePauseState(&first8, &out),
                      "a 9-byte body decoded to other values than its first 8");
        UT_ASSERT(out.u.pauseState.timeLeftSec == 60);
        UT_ASSERT(out.u.pauseState.who == SIM_PAUSE_WHO_CONSOLE);
    }

    return 0;
}
