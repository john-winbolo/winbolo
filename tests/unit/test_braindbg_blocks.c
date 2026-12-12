/*
 * -brain-debug recording blocks (test_braindbg_blocks.c).
 *
 * winbolods records a -brain-debug game as a run of blocks, one dir each
 * (server_lifecycle.c). A block ends after -bd-block-ticks engine ticks of
 * game time (default 10,500) or 3 minutes of wall clock, whichever comes
 * first. While the game runs a block is "<ts>_<B>[_<label>]"; when the game
 * closes, the blocks are renamed into one series
 * "<ts>_1[_<label>]_part<K>of<N>" — the shape a brainrec_split part has.
 *
 * These tests pin:
 *   - the roll rule (tick limit, wall-clock cap, 0 = wall clock only);
 *   - both name shapes, and that BrainTest's own parser
 *     (loadBrowserSplitName) reads each one back to the same timestamp,
 *     block, label and part numbers;
 *   - the rename against real dirs: every block moves, a second call is a
 *     no-op that still reports success, a target already on disk is refused,
 *     and (Windows) a block with an open file stays put until it is closed;
 *   - the player jsonl slice at close: part K takes the rows from the first
 *     tick of part K's own print2 log, the header rows stay in part 1, and
 *     a part with no print2 ticks gets an empty file; when a later part
 *     already has its own jsonl, nothing is cut.
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "braintest_loadbrowser.h"
#include "server_lifecycle.h"
#include "test_harness.h"

int run_braindbg_block_due(void) {
    const uint64_t threeMin = 3u * 60u * 1000u;

    /* The tick limit. */
    UT_ASSERT(!serverLifecycleBraindbgBlockDue(0, 10500, 0));
    UT_ASSERT(!serverLifecycleBraindbgBlockDue(10499, 10500, 1000));
    UT_ASSERT(serverLifecycleBraindbgBlockDue(10500, 10500, 1000));
    UT_ASSERT(serverLifecycleBraindbgBlockDue(10501, 10500, 0));

    /* The wall-clock cap still ends a slow block that is short of its ticks. */
    UT_ASSERT(!serverLifecycleBraindbgBlockDue(100, 10500, threeMin - 1));
    UT_ASSERT(serverLifecycleBraindbgBlockDue(100, 10500, threeMin));

    /* 0 = the old wall-clock-only blocks: ticks never end one. */
    UT_ASSERT(!serverLifecycleBraindbgBlockDue(4000000000u, 0, threeMin - 1));
    UT_ASSERT(serverLifecycleBraindbgBlockDue(0, 0, threeMin));

    /* The default the option documents. */
    UT_ASSERT(SERVER_BRAINDBG_BLOCK_TICKS_DEFAULT == 10500u);
    return 0;
}

/* Build a name, strip the root, and read it back with BrainTest's parser. */
static int checkName(const char *ts, int block, const char *label, int k, int n,
                     const char *want) {
    char path[300], ts2[32], label2[64];
    int block2 = -1, px = -1, pn = -1;

    serverLifecycleBraindbgBlockName(path, sizeof path, "debug_sessions", ts, block,
                                     label, k, n);
    UT_ASSERT_MSG(strncmp(path, "debug_sessions/", 15) == 0, "root missing: %s", path);
    UT_ASSERT_MSG(strcmp(path + 15, want) == 0, "built '%s', want '%s'", path + 15, want);

    UT_ASSERT_MSG(loadBrowserSplitName(path + 15, ts2, sizeof ts2, &block2,
                                       label2, sizeof label2, &px, &pn),
                  "BrainTest does not parse '%s'", path + 15);
    UT_ASSERT_MSG(strcmp(ts2, ts) == 0, "ts '%s' from '%s'", ts2, path + 15);
    UT_ASSERT_MSG(block2 == (n > 0 ? 1 : block), "block %d from '%s'", block2, path + 15);
    UT_ASSERT_MSG(strcmp(label2, label ? label : "") == 0, "label '%s' from '%s'",
                  label2, path + 15);
    UT_ASSERT_MSG(px == (n > 0 ? k : 0) && pn == n, "part %d/%d from '%s'", px, pn,
                  path + 15);
    return 0;
}

int run_braindbg_block_names(void) {
    /* Live names: the shape every block has had since the recorder began. */
    if (checkName("20261212_130500", 1, "", 0, 0, "20261212_130500_1")) return 1;
    if (checkName("20261212_130500", 7, NULL, 0, 0, "20261212_130500_7")) return 1;
    if (checkName("20261212_130500", 3, "recparts", 0, 0,
                  "20261212_130500_3_recparts")) return 1;
    /* A label that is all digits or carries '_' stays a label. */
    if (checkName("20261212_130500", 2, "2v2_s42", 0, 0,
                  "20261212_130500_2_2v2_s42")) return 1;

    /* Closed names: one series, block number always 1, K counts the blocks. */
    if (checkName("20261212_130500", 1, "recparts", 1, 4,
                  "20261212_130500_1_recparts_part1of4")) return 1;
    if (checkName("20261212_130500", 4, "recparts", 4, 4,
                  "20261212_130500_1_recparts_part4of4")) return 1;
    if (checkName("20261212_130500", 12, "", 12, 12,
                  "20261212_130500_1_part12of12")) return 1;
    if (checkName("20261212_130500", 1, "2v2_s42", 1, 1,
                  "20261212_130500_1_2v2_s42_part1of1")) return 1;
    return 0;
}

#define BDROOT "ut_braindbg_blocks_tmp"
#define BDTS   "20261212_130500"

static bool bdIsDir(const char *path) {
    SDL_PathInfo pi;
    return SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY;
}

static void bdCleanup(void) {
    char p[300];
    for (int k = 1; k <= 3; k++) {
        const char *shapes[] = { BDROOT "/" BDTS "_%d_lbl",
                                 BDROOT "/" BDTS "_1_lbl_part%dof3" };
        for (int s = 0; s < 2; s++) {
            char d[300];
            SDL_snprintf(d, sizeof d, shapes[s], k);
            SDL_snprintf(p, sizeof p, "%s/brainrec_ticks.txt", d);
            SDL_RemovePath(p);
            SDL_RemovePath(d);
        }
    }
    SDL_RemovePath(BDROOT);
}

static bool bdTouch(const char *dir) {
    char p[300];
    SDL_snprintf(p, sizeof p, "%s/brainrec_ticks.txt", dir);
    FILE *f = fopen(p, "w");
    if (!f) return false;
    fputs("first_tick=0\n", f);
    fclose(f);
    return true;
}

int run_braindbg_block_rename(void) {
    char live[300], part[300], probe[300];

    bdCleanup();
    UT_ASSERT(SDL_CreateDirectory(BDROOT));
    for (int k = 1; k <= 3; k++) {
        serverLifecycleBraindbgBlockName(live, sizeof live, BDROOT, BDTS, k, "lbl", 0, 0);
        UT_ASSERT_MSG(SDL_CreateDirectory(live), "mkdir %s", live);
        UT_ASSERT(bdTouch(live));
    }

#ifdef _WIN32
    /* An open file pins its dir on Windows: that block is left for a later
     * try, the others still move. */
    {
        serverLifecycleBraindbgBlockName(live, sizeof live, BDROOT, BDTS, 3, "lbl", 0, 0);
        SDL_snprintf(probe, sizeof probe, "%s/brainrec_ticks.txt", live);
        FILE *held = fopen(probe, "a");
        UT_ASSERT(held != NULL);
        bool all = serverLifecycleBraindbgRenameSeries(BDROOT, BDTS, "lbl", 3);
        fclose(held);
        UT_ASSERT_MSG(!all, "a block with an open file reported renamed");
        UT_ASSERT_MSG(bdIsDir(live), "%s moved with a file open in it", live);
        UT_ASSERT(bdIsDir(BDROOT "/" BDTS "_1_lbl_part1of3"));
        UT_ASSERT(bdIsDir(BDROOT "/" BDTS "_1_lbl_part2of3"));
    }
#endif

    /* (Re)try: everything left moves, and the result is the full series. */
    UT_ASSERT(serverLifecycleBraindbgRenameSeries(BDROOT, BDTS, "lbl", 3));
    for (int k = 1; k <= 3; k++) {
        serverLifecycleBraindbgBlockName(live, sizeof live, BDROOT, BDTS, k, "lbl", 0, 0);
        serverLifecycleBraindbgBlockName(part, sizeof part, BDROOT, BDTS, k, "lbl", k, 3);
        UT_ASSERT_MSG(!bdIsDir(live), "%s survived", live);
        UT_ASSERT_MSG(bdIsDir(part), "%s missing", part);
        SDL_snprintf(probe, sizeof probe, "%s/brainrec_ticks.txt", part);
        UT_ASSERT_MSG(SDL_GetPathInfo(probe, NULL), "%s lost its file", part);
    }

    /* Nothing left to do is success, not failure. */
    UT_ASSERT(serverLifecycleBraindbgRenameSeries(BDROOT, BDTS, "lbl", 3));

    /* A target already on disk is never overwritten. */
    serverLifecycleBraindbgBlockName(live, sizeof live, BDROOT, BDTS, 2, "lbl", 0, 0);
    UT_ASSERT(SDL_CreateDirectory(live));
    UT_ASSERT(!serverLifecycleBraindbgRenameSeries(BDROOT, BDTS, "lbl", 3));
    UT_ASSERT(bdIsDir(live));
    SDL_RemovePath(live);

    bdCleanup();
    return 0;
}

/* ---- player jsonl slice ---------------------------------------------- */

#define BDSROOT "ut_braindbg_slice_tmp"

static bool bdWrite(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

static long bdFileText(const char *path, char *out, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    return (long)n;
}

static void bdSliceCleanup(void) {
    const char *files[] = { "player1.jsonl", "player1.jsonl.whole", "player1.jsonl.gz",
                            "print2_bot1.log" };
    char d[300], p[400];
    for (int k = 1; k <= 3; k++) {
        serverLifecycleBraindbgBlockName(d, sizeof d, BDSROOT, BDTS, k, "", k, 3);
        for (int i = 0; i < 4; i++) {
            SDL_snprintf(p, sizeof p, "%s/%s", d, files[i]);
            SDL_RemovePath(p);
        }
        SDL_RemovePath(d);
    }
    SDL_RemovePath(BDSROOT);
}

int run_braindbg_block_slice_jsonl(void) {
    char d[3][300], p[400], text[1024];

    bdSliceCleanup();
    UT_ASSERT(SDL_CreateDirectory(BDSROOT));
    for (int k = 1; k <= 3; k++) {
        serverLifecycleBraindbgBlockName(d[k - 1], sizeof d[k - 1], BDSROOT, BDTS, k, "", k, 3);
        UT_ASSERT(SDL_CreateDirectory(d[k - 1]));
    }
    /* print2 per part, as the recorder leaves it: part 2 opens at brain tick
     * 5, part 3 never logged a tick (the bot was gone). */
    SDL_snprintf(p, sizeof p, "%s/print2_bot1.log", d[0]);
    UT_ASSERT(bdWrite(p, "===TICK 1===\nx\n===TICK 4===\n"));
    SDL_snprintf(p, sizeof p, "%s/print2_bot1.log", d[1]);
    UT_ASSERT(bdWrite(p, "===TICK 5===\ny\n===TICK 9===\n"));
    SDL_snprintf(p, sizeof p, "%s/print2_bot1.log", d[2]);
    UT_ASSERT(bdWrite(p, ""));
    /* The whole jsonl the logger left in part 1. */
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[0]);
    UT_ASSERT(bdWrite(p, "{\"type\":\"life\",\"t\":1}\n"
                         "{\"type\":\"tick\",\"t\":1}\n"
                         "{\"type\":\"tick\",\"t\":4}\n"
                         "{\"type\":\"tick\",\"t\":5}\n"
                         "{\"type\":\"tick\",\"t\":9}\n"));

    UT_ASSERT(serverLifecycleBraindbgSliceJsonl(BDSROOT, BDTS, "", 3));

    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[0]);
    UT_ASSERT(bdFileText(p, text, sizeof text) >= 0);
    UT_ASSERT_MSG(strcmp(text, "{\"type\":\"life\",\"t\":1}\n{\"type\":\"tick\",\"t\":1}\n"
                               "{\"type\":\"tick\",\"t\":4}\n") == 0, "part 1: %s", text);
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[1]);
    UT_ASSERT(bdFileText(p, text, sizeof text) >= 0);
    UT_ASSERT_MSG(strcmp(text, "{\"type\":\"tick\",\"t\":5}\n{\"type\":\"tick\",\"t\":9}\n") == 0,
                  "part 2: %s", text);
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[2]);
    UT_ASSERT_MSG(bdFileText(p, text, sizeof text) == 0, "part 3 not empty: %s", text);
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl.whole", d[0]);
    UT_ASSERT_MSG(!SDL_GetPathInfo(p, NULL), "the whole copy was left behind");

    /* A logger that moved its jsonl into each block left one in a later part
     * (here compressed): nothing is cut, part 1 keeps its own file. */
    for (int k = 0; k < 3; k++) {
        SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[k]);
        SDL_RemovePath(p);
    }
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[0]);
    UT_ASSERT(bdWrite(p, "{\"type\":\"tick\",\"t\":1}\n{\"type\":\"tick\",\"t\":5}\n"));
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl.gz", d[1]);
    UT_ASSERT(bdWrite(p, "gz"));
    UT_ASSERT(serverLifecycleBraindbgSliceJsonl(BDSROOT, BDTS, "", 3));
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[0]);
    UT_ASSERT(bdFileText(p, text, sizeof text) >= 0);
    UT_ASSERT_MSG(strcmp(text, "{\"type\":\"tick\",\"t\":1}\n{\"type\":\"tick\",\"t\":5}\n") == 0,
                  "part 1 was cut: %s", text);
    SDL_snprintf(p, sizeof p, "%s/player1.jsonl", d[1]);
    UT_ASSERT_MSG(!SDL_GetPathInfo(p, NULL), "part 2 got a sliced jsonl");

    bdSliceCleanup();
    return 0;
}
