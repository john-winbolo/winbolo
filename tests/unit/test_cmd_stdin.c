/*
 * The due rule of a queued -cmd-stdin / --cmd-stdin line (cmdStdinLineDue),
 * which WinBoloDS and WinBoloHeadless --server both use: a line is due when
 * the game tick has reached its tick, and every line is due at once while
 * the whole game is paused, because a paused game's tick stands still.
 *
 * Also the player_pause and player_resume ops, which a command script reads
 * like any other op.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

/* player_pause and player_resume read as their own ops, with their ticks,
 * in file order, and keep their names for the refusal lines. The script is
 * written to a file in the working directory, named for this test. */
int run_cmd_stdin_player_pause_ops(void) {
    static const char *path = "cmd_stdin_player_pause_ops.jsonl";
    FILE *f = fopen(path, "wb");
    CmdStdin *stream;
    CmdLine line;
    UT_ASSERT(f != NULL);
    fputs("# a player's pause, then its resume\n"
          "{\"tick\": 100, \"op\": \"player_pause\"}\n"
          "\n"
          "{\"tick\": 250, \"op\": \"player_resume\"}\n", f);
    fclose(f);

    stream = cmdStdinOpen(path);
    if (stream == NULL) {
        remove(path);
        UT_FAIL("the script did not open");
    }
    memset(&line, 0, sizeof(line));
    UT_ASSERT(cmdStdinPeek(stream, &line));
    UT_ASSERT_MSG(line.op == CMD_OP_PLAYER_PAUSE && line.tick == 100u,
                  "first line: op %s tick %u", cmdOpName(line.op),
                  (unsigned)line.tick);
    cmdStdinConsume(stream);
    UT_ASSERT(cmdStdinPeek(stream, &line));
    UT_ASSERT_MSG(line.op == CMD_OP_PLAYER_RESUME && line.tick == 250u,
                  "second line: op %s tick %u", cmdOpName(line.op),
                  (unsigned)line.tick);
    cmdStdinConsume(stream);
    UT_ASSERT_MSG(!cmdStdinPeek(stream, &line), "a third line was read");
    cmdStdinClose(stream);
    remove(path);

    UT_ASSERT(strcmp(cmdOpName(CMD_OP_PLAYER_PAUSE), "player_pause") == 0);
    UT_ASSERT(strcmp(cmdOpName(CMD_OP_PLAYER_RESUME), "player_resume") == 0);
    UT_ASSERT(strcmp(cmdOpName(CMD_OP__COUNT), "?") == 0);
    return 0;
}
