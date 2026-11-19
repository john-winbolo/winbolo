/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Ground heights in a recording: the heights member of a .wbv.
 *
 *   height_recording_hilly - a round on a map with hills writes the member,
 *     it holds the sim's heights, and the Log Viewer's reader hands the
 *     same bytes to its drawers.
 *   height_recording_flat  - a round on a flat map writes no member and the
 *     reader has no heights, as for every recording made before.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unzip.h"

#include "global.h"
#include "types.h"
#include "bolo_map.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "log_heights.h"
#include "blocks.h"
#include "replay_harness.h"
#include "test_harness.h"

/* The member's length in the archive, or -1 with no such member. The bytes
   are copied into out when it is given and they fit. */
static long hrMember(const char *path, uint8_t *out, size_t cap) {
    unzFile       uf = unzOpen(path);
    unz_file_info info;
    long          len;

    if (uf == NULL) return -1;
    if (unzLocateFile(uf, LOG_HEIGHTS_MEMBER, 0) != UNZ_OK ||
        unzGetCurrentFileInfo(uf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK ||
        unzOpenCurrentFile(uf) != UNZ_OK) {
        unzClose(uf);
        return -1;
    }
    len = (long) info.uncompressed_size;
    if (out != NULL && (size_t) len <= cap) {
        size_t got = 0;

        while (got < (size_t) len) {
            int n = unzReadCurrentFile(uf, out + got, (unsigned) ((size_t) len - got));
            if (n <= 0) break;
            got += (size_t) n;
        }
        if (got != (size_t) len) len = -1;
    }
    unzCloseCurrentFile(uf);
    unzClose(uf);
    return len;
}

int run_height_recording_hilly(void) {
    ReplayHarness  h;
    static uint8_t member[LOG_HEIGHTS_MEMBER_LEN];
    static BYTE    live[SERVER_SIM_HEIGHT_BYTES];
    const uint8_t *read;
    long           len;
    int            x, y;

    UT_ASSERT(LOG_HEIGHTS_MEMBER_LEN == SERVER_SIM_HEIGHT_BYTES);
    UT_ASSERT_MSG(replayHarnessPrepare(&h, "heightRecordingHilly", "Tester"),
                  "could not prepare the round");
    for (x = 60; x < 200; x++) {
        for (y = 60; y < 200; y++) {
            mapSetHeight(&h.sim->sim.mp, (BYTE) x, (BYTE) y,
                         (BYTE) (1 + ((3 * x + y) % 61)));
        }
    }
    UT_ASSERT(serverSimCopyMapHeights(h.sim, live, sizeof(live)));
    if (!replayHarnessBeginRecording(&h)) {
        replayHarnessStop(&h);
        UT_FAIL("could not start recording");
    }
    replayHarnessTick(&h, 6);
    if (!replayHarnessStopRecording(&h)) {
        replayHarnessStop(&h);
        UT_FAIL("could not stop recording");
    }

    len = hrMember(h.path, member, sizeof(member));
    if (len != LOG_HEIGHTS_MEMBER_LEN ||
        memcmp(member, live, sizeof(member)) != 0) {
        replayHarnessStop(&h);
        UT_FAIL("the recording's %s is %ld bytes and %s the sim's heights",
                LOG_HEIGHTS_MEMBER, len,
                len == LOG_HEIGHTS_MEMBER_LEN ? "does not hold" : "cannot hold");
    }

    /* Through the Log Viewer's own open of the file. */
    if (!lv_blocksCreate(h.path, 0)) {
        replayHarnessStop(&h);
        UT_FAIL("the Log Viewer's reader did not open the recording");
    }
    read = lv_blocksGetHeights();
    if (read == NULL || memcmp(read, live, LOG_HEIGHTS_MEMBER_LEN) != 0) {
        lv_blocksDestroy();
        replayHarnessStop(&h);
        UT_FAIL("the Log Viewer's reader %s",
                read == NULL ? "has no heights for a recording with hills"
                             : "holds heights that are not the sim's");
    }
    lv_blocksDestroy();
    UT_ASSERT_MSG(lv_blocksGetHeights() == NULL,
                  "the heights outlived the recording they came from");
    replayHarnessStop(&h);
    return 0;
}

int run_height_recording_flat(void) {
    ReplayHarness h;
    long          len;
    bool          opened;
    bool          none;

    UT_ASSERT_MSG(replayHarnessStartRecording(&h, "heightRecordingFlat",
                                              "Tester"),
                  "could not start recording");
    replayHarnessTick(&h, 6);
    if (!replayHarnessStopRecording(&h)) {
        replayHarnessStop(&h);
        UT_FAIL("could not stop recording");
    }
    len = hrMember(h.path, NULL, 0);
    opened = lv_blocksCreate(h.path, 0);
    none = lv_blocksGetHeights() == NULL;
    if (opened) lv_blocksDestroy();
    replayHarnessStop(&h);

    UT_ASSERT_MSG(len == -1, "a round on a flat map wrote %s (%ld bytes)",
                  LOG_HEIGHTS_MEMBER, len);
    UT_ASSERT(opened);
    UT_ASSERT_MSG(none, "the reader has heights for a flat recording");
    return 0;
}
