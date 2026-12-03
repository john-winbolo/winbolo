/*
 * The standalone and web Log Viewers' copy of utilGetDir
 * (src/logviewer/lv_shim_dir.h, called by bolo_shim.c) against the game's
 * (src/bolo/util.c). Those viewers cannot compile util.c, so they keep a
 * copy of the body, and the game's tank drawer calls it for every tank in
 * the Classic animation mode. This case fails if one of the two is changed
 * and the other is not.
 *
 * Issue #736 is to remove the copy. Delete this file with it.
 */
#include "global.h"
#include "util.h"          /* utilGetDir, the game's */
#include "lv_shim_dir.h"   /* lvShimUtilGetDir, the viewers' copy */

#include "test_harness.h"

int run_lv_shim_dir_matches_game(void) {
    int i;

    /* Every angle from -1 to 257 in steps of 1/16: each whole angle, the
       sixteen boundaries (8, 24 ... 248) and both sides of each, and the
       values under 0 and over 255 a caller could pass. A sixteenth is
       exact in a float. */
    for (i = -16; i <= 257 * 16; i++) {
        TURNTYPE angle = (TURNTYPE)i / 16.0f;
        BYTE game = utilGetDir(angle);
        BYTE viewer = lvShimUtilGetDir(angle);
        UT_ASSERT_MSG(game == viewer,
                      "angle %.4f: the game gives %u, the viewers' copy %u",
                      (double)angle, (unsigned)game, (unsigned)viewer);
        UT_ASSERT_MSG(viewer <= 15, "angle %.4f: facing %u is past 15",
                      (double)angle, (unsigned)viewer);
    }
    return 0;
}
