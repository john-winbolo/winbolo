/*
 * Unit tests for the System Info window's graphics card figures from the
 * operating system: which rows show (gpu_usage.h), and that a reader with
 * nothing to read gives no figure.
 */

#include <stdint.h>
#include <string.h>

#include "gpu_usage.h"
#include "test_harness.h"

int run_gpu_usage_rows(void) {
    GpuUsageFigures f;
    bool shown[GPU_USAGE_ROWS];
    memset(&f, 0, sizeof f);
    /* No figure: no row. */
    UT_ASSERT(gpuUsageRows(&f, shown) == 0);
    for (int i = 0; i < GPU_USAGE_ROWS; i++) UT_ASSERT(!shown[i]);
    UT_ASSERT(gpuUsageRows(NULL, shown) == 0);
    /* This game's use. */
    f.haveUsage = true;
    UT_ASSERT(gpuUsageRows(&f, shown) == 1 && shown[GPU_USAGE_ROW_USAGE]);
    /* The whole card's instead, on its own row. */
    f.usageWholeCard = true;
    UT_ASSERT(gpuUsageRows(&f, shown) == 1 && shown[GPU_USAGE_ROW_USAGE_CARD] &&
              !shown[GPU_USAGE_ROW_USAGE]);
    /* Memory rows each on their own figure; a card size of 0 is no figure. */
    memset(&f, 0, sizeof f);
    f.haveShared = true;
    f.haveCardMem = true;
    UT_ASSERT(gpuUsageRows(&f, shown) == 1 && shown[GPU_USAGE_ROW_SHARED] &&
              !shown[GPU_USAGE_ROW_LOCAL] && !shown[GPU_USAGE_ROW_CARD_MEM]);
    f.cardTotal = 1024;
    f.haveLocal = true;
    UT_ASSERT(gpuUsageRows(&f, shown) == 3 && shown[GPU_USAGE_ROW_CARD_MEM] &&
              shown[GPU_USAGE_ROW_LOCAL]);
    return 0;
}

/* The Windows "GPU Engine" instance names, as samples in the form Windows
 * uses (not captured from a machine). */
int run_gpu_usage_engine_match(void) {
    static const char ours[] =
        "pid_1234_luid_0x00000000_0x0000C2A5_phys_0_eng_0_engtype_3D";
    UT_ASSERT(gpuUsageEngineMatch(ours, 1234, false, 0, 0));
    UT_ASSERT(gpuUsageEngineMatch(ours, 1234, true, 0x0u, 0xC2A5u));
    /* The hex digits in either case. */
    UT_ASSERT(gpuUsageEngineMatch(
        "pid_1234_luid_0x00000000_0x0000c2a5_phys_0_eng_0_engtype_3D", 1234,
        true, 0x0u, 0xC2A5u));
    /* Another card: the high and low halves are each 8 digits, in order. */
    UT_ASSERT(!gpuUsageEngineMatch(ours, 1234, true, 0x0u, 0xC2A6u));
    UT_ASSERT(!gpuUsageEngineMatch(ours, 1234, true, 0xC2A5u, 0x0u));
    UT_ASSERT(!gpuUsageEngineMatch(
        "pid_1234_luid_0x0_0xC2A5_phys_0_eng_0_engtype_3D", 1234, true, 0x0u,
        0xC2A5u));
    /* Another process: the prefix keeps its underscore, so 123 and 12345
     * are not 1234. */
    UT_ASSERT(!gpuUsageEngineMatch(ours, 123, false, 0, 0));
    UT_ASSERT(!gpuUsageEngineMatch(
        "pid_12345_luid_0x00000000_0x0000C2A5_phys_0_eng_0_engtype_3D", 1234,
        false, 0, 0));
    /* Other engines, and the 3D engine's name only at the end. */
    UT_ASSERT(!gpuUsageEngineMatch(
        "pid_1234_luid_0x00000000_0x0000C2A5_phys_0_eng_1_engtype_Copy", 1234,
        false, 0, 0));
    UT_ASSERT(!gpuUsageEngineMatch(
        "pid_1234_luid_0x00000000_0x0000C2A5_phys_0_eng_3_engtype_VideoDecode",
        1234, false, 0, 0));
    UT_ASSERT(!gpuUsageEngineMatch("pid_1234_engtype_3D_eng_0_engtype_Copy",
                                   1234, false, 0, 0));
    UT_ASSERT(!gpuUsageEngineMatch("pid_1234_", 1234, false, 0, 0));
    UT_ASSERT(!gpuUsageEngineMatch("", 1234, false, 0, 0));
    UT_ASSERT(!gpuUsageEngineMatch(NULL, 1234, false, 0, 0));
    return 0;
}

/* With nothing to read the figures are all unset: nothing is made up.
 * On Windows they are whatever the system gives this process. */
int run_gpu_usage_source_none(void) {
    GpuUsageSource *src = gpuUsageSourceOpen(NULL);
    GpuUsageFigures f;
    gpuUsageSourceRead(src, &f);
    gpuUsageSourceRead(src, &f);
#if !defined(_WIN32)
    UT_ASSERT(src == NULL);
    UT_ASSERT(!f.haveUsage && !f.haveLocal && !f.haveShared && !f.haveCardMem);
#endif
    gpuUsageSourceClose(src);
    return 0;
}
