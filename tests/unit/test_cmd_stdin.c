/*
 * The due rule of a queued -cmd-stdin / --cmd-stdin line (cmdStdinLineDue),
 * which WinBoloDS and WinBoloHeadless --server both use: a line is due when
 * the game tick has reached its tick, and every line is due at once while
 * the whole game is paused, because a paused game's tick stands still.
 */

#include <stdbool.h>
#include <stdint.h>

#include "../../src/headless/cmd_stdin.h"
#include "test_harness.h"

int run_cmd_stdin_line_due(void) {
    /* Not paused: due once the tick has reached the line's tick. */
    UT_ASSERT_MSG(!cmdStdinLineDue(101u, 100u, false),
                  "a line for a later tick is due");
    UT_ASSERT_MSG(cmdStdinLineDue(100u, 100u, false),
                  "a line for this tick is not due");
    UT_ASSERT_MSG(cmdStdinLineDue(99u, 100u, false),
                  "a line for an earlier tick is not due");
    /* Paused: due whatever its tick, so a resume_game or an exit queued for
     * a later tick does not wait for ever. */
    UT_ASSERT_MSG(cmdStdinLineDue(1000000u, 100u, true),
                  "a line for a later tick is not due while paused");
    return 0;
}
