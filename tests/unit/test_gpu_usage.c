/*
 * Unit tests for the System Info window's graphics card figures from the
 * operating system: the Linux DRM fdinfo reader (gpu_fdinfo.h), its use
 * figure from two readings, and which rows show (gpu_usage.h).
 *
 * The fdinfo texts below are SAMPLES written for these tests from the
 * kernel's documented key format (Documentation/gpu/drm-usage-stats.rst)
 * and the amdgpu, i915 and xe drivers' key names; they are not captured
 * from a machine, and the reader has not been checked against real
 * hardware by these tests.
 */

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "gpu_fdinfo.h"
#include "gpu_usage.h"
#include "test_harness.h"

/* SAMPLE: amdgpu, newer keys and its older drm-memory- ones together. */
static const char kAmdgpu[] =
    "pos:\t0\n"
    "flags:\t02100002\n"
    "mnt_id:\t26\n"
    "ino:\t1047\n"
    "drm-driver:\tamdgpu\n"
    "drm-client-id:\t52\n"
    "drm-pdev:\t0000:04:00.0\n"
    "pasid:\t32771\n"
    "drm-total-cpu:\t0\n"
    "drm-resident-cpu:\t0\n"
    "drm-total-gtt:\t2048 KiB\n"
    "drm-shared-gtt:\t0\n"
    "drm-resident-gtt:\t2048 KiB\n"
    "drm-total-vram:\t187392 KiB\n"
    "drm-resident-vram:\t187392 KiB\n"
    "drm-purgeable-vram:\t0\n"
    "drm-memory-vram:\t187392 KiB\n"
    "drm-memory-gtt: \t2048 KiB\n"
    "drm-memory-cpu: \t0 KiB\n"
    "amd-evicted-vram:\t0 KiB\n"
    "amd-requested-vram:\t187392 KiB\n"
    "drm-engine-gfx:\t1203423000 ns\n"
    "drm-engine-compute:\t0 ns\n"
    "drm-engine-dma:\t2014000 ns\n";

/* SAMPLE: amdgpu before drm-total- keys, only drm-memory- ones. */
static const char kAmdgpuOld[] =
    "drm-driver:\tamdgpu\n"
    "drm-pdev:\t0000:04:00.0\n"
    "drm-client-id:\t9\n"
    "drm-memory-vram:\t1024 KiB\n"
    "drm-memory-gtt: \t512 KiB\n"
    "drm-memory-cpu: \t0 KiB\n"
    "drm-engine-gfx:\t5000 ns\n";

/* SAMPLE: i915 on a laptop's own graphics: system memory only. */
static const char kI915[] =
    "pos:\t0\n"
    "drm-driver:\ti915\n"
    "drm-client-id:\t7\n"
    "drm-pdev:\t0000:00:02.0\n"
    "drm-total-system0:\t12 MiB\n"
    "drm-shared-system0:\t0\n"
    "drm-resident-system0:\t12 MiB\n"
    "drm-total-stolen-system0:\t0\n"
    "drm-engine-render:\t25662044495 ns\n"
    "drm-engine-copy:\t0 ns\n"
    "drm-engine-video:\t0 ns\n"
    "drm-engine-capacity-video:\t2\n"
    "drm-engine-video-enhance:\t0 ns\n";

/* SAMPLE: xe, which counts cycles instead of time. */
static const char kXe[] =
    "drm-driver:\txe\n"
    "drm-client-id:\t10\n"
    "drm-pdev:\t0000:03:00.0\n"
    "drm-total-system:\t0\n"
    "drm-total-gtt:\t4 MiB\n"
    "drm-resident-gtt:\t4 MiB\n"
    "drm-total-vram0:\t250 MiB\n"
    "drm-resident-vram0:\t250 MiB\n"
    "drm-cycles-rcs:\t28257900\n"
    "drm-total-cycles-rcs:\t7655183225\n"
    "drm-cycles-bcs:\t0\n"
    "drm-total-cycles-bcs:\t7655183225\n"
    "drm-engine-capacity-ccs:\t4\n";

static int findEngine(const GpuFdinfo *f, const char *name) {
    for (int i = 0; i < f->engineCount; i++) {
        if (strcmp(f->engine[i].name, name) == 0) return i;
    }
    return -1;
}

int run_gpu_fdinfo_parse(void) {
    GpuFdinfo f;
    uint64_t bytes = 0;

    UT_ASSERT(gpuFdinfoParse(kAmdgpu, sizeof kAmdgpu - 1, &f));
    UT_ASSERT(strcmp(f.driver, "amdgpu") == 0);
    UT_ASSERT(strcmp(f.pdev, "0000:04:00.0") == 0);
    UT_ASSERT(f.haveClientId && f.clientId == 52);
    UT_ASSERT(f.engineCount == 3);
    int gfx = findEngine(&f, "gfx");
    UT_ASSERT(gfx >= 0 && f.engine[gfx].haveNs && f.engine[gfx].ns == 1203423000ull);
    UT_ASSERT(gpuFdinfoMainEngine(&f) == gfx);
    UT_ASSERT(gpuFdinfoLocalBytes(&f, &bytes) && bytes == 187392ull * 1024ull);
    /* gtt and cpu: 2048 KiB and nothing. */
    UT_ASSERT(gpuFdinfoSharedBytes(&f, &bytes) && bytes == 2048ull * 1024ull);

    /* The older keys alone. */
    UT_ASSERT(gpuFdinfoParse(kAmdgpuOld, sizeof kAmdgpuOld - 1, &f));
    UT_ASSERT(gpuFdinfoLocalBytes(&f, &bytes) && bytes == 1024ull * 1024ull);
    UT_ASSERT(gpuFdinfoSharedBytes(&f, &bytes) && bytes == 512ull * 1024ull);

    /* i915: render is the 3D engine; capacity is not an engine; no memory
     * on a card of its own, so no local figure at all. */
    UT_ASSERT(gpuFdinfoParse(kI915, sizeof kI915 - 1, &f));
    UT_ASSERT(f.engineCount == 4);
    UT_ASSERT(findEngine(&f, "capacity-video") < 0);
    UT_ASSERT(strcmp(f.engine[gpuFdinfoMainEngine(&f)].name, "render") == 0);
    UT_ASSERT(!gpuFdinfoLocalBytes(&f, &bytes) && bytes == 0);
    UT_ASSERT(gpuFdinfoSharedBytes(&f, &bytes) && bytes == 12ull * 1024ull * 1024ull);

    /* xe: cycles, rcs the 3D engine, vram0 local and gtt plus system shared. */
    UT_ASSERT(gpuFdinfoParse(kXe, sizeof kXe - 1, &f));
    int rcs = findEngine(&f, "rcs");
    UT_ASSERT(rcs >= 0 && f.engine[rcs].haveCycles && !f.engine[rcs].haveNs);
    UT_ASSERT(f.engine[rcs].cycles == 28257900ull);
    UT_ASSERT(f.engine[rcs].totalCycles == 7655183225ull);
    UT_ASSERT(findEngine(&f, "capacity-ccs") < 0);
    UT_ASSERT(gpuFdinfoMainEngine(&f) == rcs);
    UT_ASSERT(gpuFdinfoLocalBytes(&f, &bytes) && bytes == 250ull * 1024ull * 1024ull);
    UT_ASSERT(gpuFdinfoSharedBytes(&f, &bytes) && bytes == 4ull * 1024ull * 1024ull);

    /* An ordinary file's fdinfo, an empty text and NULL are not clients. */
    static const char plain[] = "pos:\t0\nflags:\t0100002\nmnt_id:\t25\n";
    UT_ASSERT(!gpuFdinfoParse(plain, sizeof plain - 1, &f));
    UT_ASSERT(!gpuFdinfoParse("", 0, &f));
    UT_ASSERT(!gpuFdinfoParse(NULL, 10, &f));

    /* A unit not known is not read as bytes; windows line ends, trailing
     * blanks and a missing last newline are. */
    static const char odd[] =
        "drm-driver:\tx\r\n"
        "drm-total-vram:\t12 GB\n"
        "drm-total-gtt:\t3 KiB  \r\n"
        "drm-engine-gfx:\tabc ns\n"
        "drm-engine-gpu:\t77 ns";
    UT_ASSERT(gpuFdinfoParse(odd, sizeof odd - 1, &f));
    UT_ASSERT(strcmp(f.driver, "x") == 0);
    UT_ASSERT(!gpuFdinfoLocalBytes(&f, &bytes));
    UT_ASSERT(gpuFdinfoSharedBytes(&f, &bytes) && bytes == 3072ull);
    UT_ASSERT(f.engineCount == 1 && f.engine[0].ns == 77ull);
    return 0;
}

int run_gpu_fdinfo_usage(void) {
    GpuFdinfo a, b;
    float pct = -1.0f;

    /* gfx busy for 250 ms of a second: 25 %. */
    UT_ASSERT(gpuFdinfoParse(kAmdgpu, sizeof kAmdgpu - 1, &a));
    b = a;
    b.engine[gpuFdinfoMainEngine(&b)].ns += 250000000ull;
    UT_ASSERT(gpuFdinfoUsage(&a, &b, 1000000000ull, &pct));
    UT_ASSERT(fabsf(pct - 25.0f) < 0.001f);
    /* Busy for longer than the wall time (two queues at once): held to 100. */
    b.engine[gpuFdinfoMainEngine(&b)].ns = a.engine[gpuFdinfoMainEngine(&a)].ns + 3000000000ull;
    UT_ASSERT(gpuFdinfoUsage(&a, &b, 1000000000ull, &pct) && pct == 100.0f);
    /* No time passed, or the count went back: no figure. */
    UT_ASSERT(!gpuFdinfoUsage(&a, &b, 0, &pct) && pct == 0.0f);
    UT_ASSERT(!gpuFdinfoUsage(&b, &a, 1000000000ull, &pct));
    /* Nothing before. */
    UT_ASSERT(!gpuFdinfoUsage(NULL, &b, 1000000000ull, &pct));

    /* xe's cycles: 1 in 8 of the engine's cycles busy, whatever the wall. */
    UT_ASSERT(gpuFdinfoParse(kXe, sizeof kXe - 1, &a));
    b = a;
    int rcs = gpuFdinfoMainEngine(&b);
    b.engine[rcs].cycles += 100000000ull;
    b.engine[rcs].totalCycles += 800000000ull;
    UT_ASSERT(gpuFdinfoUsage(&a, &b, 5, &pct));
    UT_ASSERT(fabsf(pct - 12.5f) < 0.001f);
    /* The clock not moving gives no figure. */
    b.engine[rcs].totalCycles = a.engine[rcs].totalCycles;
    UT_ASSERT(!gpuFdinfoUsage(&a, &b, 1000000000ull, &pct));

    /* No engines: no figure. */
    static const char none[] = "drm-driver:\tvirtio_gpu\n";
    UT_ASSERT(gpuFdinfoParse(none, sizeof none - 1, &a));
    b = a;
    UT_ASSERT(gpuFdinfoMainEngine(&a) == -1);
    UT_ASSERT(!gpuFdinfoUsage(&a, &b, 1000000000ull, &pct));
    return 0;
}

int run_gpu_fdinfo_sum(void) {
    GpuFdinfo clients[4], cards[4];
    uint64_t bytes = 0;
    /* The same amdgpu client open twice (a duplicated file), another client
     * on it, and the laptop's own i915 the Vulkan loader opened too. */
    UT_ASSERT(gpuFdinfoParse(kAmdgpu, sizeof kAmdgpu - 1, &clients[0]));
    clients[1] = clients[0];
    UT_ASSERT(gpuFdinfoParse(kAmdgpuOld, sizeof kAmdgpuOld - 1, &clients[2]));
    UT_ASSERT(gpuFdinfoParse(kI915, sizeof kI915 - 1, &clients[3]));
    int n = gpuFdinfoSum(clients, 4, cards, 4);
    UT_ASSERT(n == 2);
    UT_ASSERT(strcmp(cards[0].driver, "amdgpu") == 0);
    /* 52 once and 9: 187392 KiB + 1024 KiB. */
    UT_ASSERT(gpuFdinfoLocalBytes(&cards[0], &bytes) &&
              bytes == (187392ull + 1024ull) * 1024ull);
    int gfx = findEngine(&cards[0], "gfx");
    UT_ASSERT(gfx >= 0 && cards[0].engine[gfx].ns == 1203423000ull + 5000ull);
    /* The amdgpu card holds the most memory, so it is the game's. */
    UT_ASSERT(gpuFdinfoPickCard(cards, n) == 0);
    UT_ASSERT(gpuFdinfoPickCard(cards, 0) == -1);
    /* Only room for one card: the second is left out. */
    UT_ASSERT(gpuFdinfoSum(clients, 4, cards, 1) == 1);
    UT_ASSERT(strcmp(cards[0].driver, "amdgpu") == 0);
    return 0;
}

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

/* This process has no graphics card file open in the tests, so the reader
 * finds no figures at all, the whole card's included: nothing is made up.
 * No reading on systems without a source. */
int run_gpu_usage_source_none(void) {
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(_WIN32)
    GpuUsageSource *src = gpuUsageSourceOpen(NULL);
    GpuUsageFigures f;
    gpuUsageSourceRead(src, &f);
    gpuUsageSourceRead(src, &f);
#if defined(__linux__)
    UT_ASSERT(src != NULL);
    UT_ASSERT(!f.haveLocal && !f.haveShared && !f.haveUsage && !f.haveCardMem);
    UT_ASSERT(f.card[0] == '\0');
#endif
    gpuUsageSourceClose(src);
#endif
    return 0;
}

#if defined(__linux__) && !defined(__ANDROID__)
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

/* Everything made, to be removed in the reverse order. */
static char s_samplePaths[64][512];
static int  s_sampleCount = 0;

static void sampleMade(const char *path) {
    if (s_sampleCount < 64) {
        snprintf(s_samplePaths[s_sampleCount++], sizeof s_samplePaths[0], "%s", path);
    }
}

static void sampleRemoveAll(void) {
    while (s_sampleCount > 0) remove(s_samplePaths[--s_sampleCount]);
}

static void sampleWrite(const char *root, const char *rel, const char *text) {
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", root, rel);
    f = fopen(path, "w");
    if (f != NULL) {
        sampleMade(path);
        fputs(text, f);
        fclose(f);
    }
}

static void sampleDir(const char *root, const char *rel) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    if (mkdir(path, 0755) == 0) sampleMade(path);
}

static void sampleLink(const char *root, const char *rel, const char *target) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    if (symlink(target, path) == 0) sampleMade(path);
}

/* A process folder with one file open, its fdinfo the text given; NULL
 * text for a process with only an ordinary file open. */
static void sampleProc(const char *root, const char *name, const char *text) {
    char rel[128];
    snprintf(rel, sizeof rel, "%s", name);
    sampleDir(root, rel);
    snprintf(rel, sizeof rel, "%s/fd", name);
    sampleDir(root, rel);
    snprintf(rel, sizeof rel, "%s/fdinfo", name);
    sampleDir(root, rel);
    snprintf(rel, sizeof rel, "%s/fd/4", name);
    sampleLink(root, rel, "/home/someone/notes.txt");
    snprintf(rel, sizeof rel, "%s/fdinfo/4", name);
    sampleWrite(root, rel, "pos:\t0\nflags:\t0100002\n");
    if (text != NULL) {
        snprintf(rel, sizeof rel, "%s/fd/3", name);
        sampleLink(root, rel, "/dev/dri/renderD128");
        snprintf(rel, sizeof rel, "%s/fdinfo/3", name);
        sampleWrite(root, rel, text);
    }
}

/* The Linux reader on sample folders laid out as /proc/self and
 * /sys/class/drm: two AMD cards, at 0000:04:00.0 and 0000:05:00.0. The
 * whole card's figures are only ever the open card's, and with no card
 * file open there are none. */
int run_gpu_usage_linux_samples(void) {
    char root[64], proc[128], drm[128];
    GpuUsageSource *src;
    GpuUsageFigures f;
    snprintf(root, sizeof root, "gpu_usage_sample.XXXXXX");
    UT_ASSERT(mkdtemp(root) != NULL);
    sampleMade(root);
    sampleDir(root, "devices");
    sampleDir(root, "devices/0000:04:00.0");
    sampleWrite(root, "devices/0000:04:00.0/gpu_busy_percent", "37\n");
    sampleWrite(root, "devices/0000:04:00.0/mem_info_vram_used", "1048576\n");
    sampleWrite(root, "devices/0000:04:00.0/mem_info_vram_total", "4294967296\n");
    sampleDir(root, "devices/0000:05:00.0");
    sampleWrite(root, "devices/0000:05:00.0/gpu_busy_percent", "88\n");
    sampleWrite(root, "devices/0000:05:00.0/mem_info_vram_used", "2048\n");
    sampleWrite(root, "devices/0000:05:00.0/mem_info_vram_total", "8192\n");
    sampleDir(root, "drm");
    sampleDir(root, "drm/card0");
    sampleLink(root, "drm/card0/device", "../../devices/0000:04:00.0");
    sampleDir(root, "drm/card1");
    sampleLink(root, "drm/card1/device", "../../devices/0000:05:00.0");
    sampleDir(root, "drm/card0-DP-1");
    snprintf(drm, sizeof drm, "%s/drm", root);

    /* No card file open: nothing, though both cards have figures. */
    sampleProc(root, "none", NULL);
    snprintf(proc, sizeof proc, "%s/none", root);
    src = gpuUsageSourceOpenAt(proc, drm);
    UT_ASSERT(src != NULL);
    gpuUsageSourceRead(src, &f);
    gpuUsageSourceRead(src, &f);
    UT_ASSERT(!f.haveUsage && !f.haveLocal && !f.haveShared && !f.haveCardMem);
    UT_ASSERT(f.card[0] == '\0');
    gpuUsageSourceClose(src);

    /* The amdgpu card at 0000:04:00.0 open: its own memory, the whole
     * card's figures from card0 and not card1, and no use figure until the
     * second read; the whole card's busy figure is not shown, as the driver
     * gives this process's own. */
    sampleProc(root, "amd", kAmdgpu);
    snprintf(proc, sizeof proc, "%s/amd", root);
    src = gpuUsageSourceOpenAt(proc, drm);
    gpuUsageSourceRead(src, &f);
    UT_ASSERT(f.haveLocal && f.localBytes == 187392ull * 1024ull);
    UT_ASSERT(f.haveShared && f.sharedBytes == 2048ull * 1024ull);
    UT_ASSERT(f.haveCardMem && f.cardUsed == 1048576ull &&
              f.cardTotal == 4294967296ull);
    UT_ASSERT(!f.haveUsage);
    UT_ASSERT(strcmp(f.card, "amdgpu 0000:04:00.0") == 0 && f.cardIsGames);
    {
        /* 500 s of gfx time more than any wall time between two reads:
         * held to 100, and this process's. */
        char busier[sizeof kAmdgpu + 16];
        char *at;
        snprintf(busier, sizeof busier, "%s", kAmdgpu);
        at = strstr(busier, "1203423000 ns");
        UT_ASSERT(at != NULL);
        memcpy(at, "9203423000", 10);
        sampleWrite(root, "amd/fdinfo/3", busier);
    }
    gpuUsageSourceRead(src, &f);
    UT_ASSERT(f.haveUsage && !f.usageWholeCard && f.usagePct == 100.0f);
    gpuUsageSourceClose(src);

    /* An Intel card open, the AMD cards idle: no AMD figure. */
    sampleProc(root, "intel", kI915);
    snprintf(proc, sizeof proc, "%s/intel", root);
    src = gpuUsageSourceOpenAt(proc, drm);
    gpuUsageSourceRead(src, &f);
    gpuUsageSourceRead(src, &f);
    UT_ASSERT(f.haveShared && !f.haveLocal && !f.haveCardMem);
    UT_ASSERT(!f.haveUsage || !f.usageWholeCard);
    gpuUsageSourceClose(src);

    /* A driver that gives memory but no engine time, on the card at
     * 0000:05:00.0: that card's busy figure, labelled as the whole card's. */
    sampleProc(root, "noengine",
               "drm-driver:\tamdgpu\ndrm-client-id:\t3\ndrm-pdev:\t0000:05:00.0\n"
               "drm-memory-vram:\t64 KiB\n");
    snprintf(proc, sizeof proc, "%s/noengine", root);
    src = gpuUsageSourceOpenAt(proc, drm);
    gpuUsageSourceRead(src, &f);
    UT_ASSERT(f.haveUsage && f.usageWholeCard && f.usagePct == 88.0f);
    UT_ASSERT(f.haveCardMem && f.cardTotal == 8192ull);
    gpuUsageSourceClose(src);

    sampleRemoveAll();
    return 0;
}
#else
int run_gpu_usage_linux_samples(void) {
    return 0;
}
#endif
