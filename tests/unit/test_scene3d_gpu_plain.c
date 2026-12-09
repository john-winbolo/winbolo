/*
 * The 3D view's drawer's choices that need no GPU
 * (src/gui/sdl3/scene3d/scene3d_gpu_plain.c): small uploads packed into the
 * kept transfer buffer, which is given fresh storage at most once for the
 * frame's command buffer; the images each quality needs, so that a drop in
 * quality lets go of the rest; and the run of failed frames that reports the
 * device lost.
 */

#include <stdint.h>
#include <string.h>

#include "scene3d/scene3d_detail.h"
#include "scene3d/scene3d_gpu_plain.h"
#include "test_harness.h"

int run_scene3d_gpu_upload_stage(void) {
    const uint32_t cap = 512u * 1024u;
    Scene3dStage stage;
    uint32_t offset = 0xFFFFFFFFu;
    memset(&stage, 0, sizeof stage);

    /* The first upload goes at the start, the next after it, each start a
     * multiple of SCENE3D_STAGE_ALIGN. */
    UT_ASSERT(scene3dStagePlace(&stage, cap, 100u, true, &offset) ==
              SCENE3D_STAGE_PACK);
    UT_ASSERT(offset == 0u);
    UT_ASSERT(scene3dStagePlace(&stage, cap, 4096u, true, &offset) ==
              SCENE3D_STAGE_PACK);
    UT_ASSERT(offset == SCENE3D_STAGE_ALIGN);
    UT_ASSERT(scene3dStagePlace(&stage, cap, 10u, true, &offset) ==
              SCENE3D_STAGE_PACK);
    UT_ASSERT(offset == SCENE3D_STAGE_ALIGN + 4096u);

    /* A frame of 300 uploads of 4 KiB into its command buffer: the storage is
     * made fresh once, and what does not fit after that has a transfer buffer
     * of its own. */
    memset(&stage, 0, sizeof stage);
    int cycles = 0, own = 0, packed = 0;
    for (int i = 0; i < 300; i++) {
        Scene3dStageWay way =
            scene3dStagePlace(&stage, cap, 4096u, true, &offset);
        if (way == SCENE3D_STAGE_CYCLE) cycles++;
        if (way == SCENE3D_STAGE_OWN) own++;
        if (way == SCENE3D_STAGE_PACK) packed++;
        UT_ASSERT(way == SCENE3D_STAGE_OWN || offset + 4096u <= cap);
        UT_ASSERT(way == SCENE3D_STAGE_OWN ||
                  offset % SCENE3D_STAGE_ALIGN == 0u);
    }
    UT_ASSERT(cycles == 1);
    UT_ASSERT(packed == 2 * 128 - 1);
    UT_ASSERT(own == 300 - cycles - packed);

    /* Once that command buffer is handed over, the next frame's may have
     * fresh storage again, once. */
    scene3dStageOpenDone(&stage);
    UT_ASSERT(scene3dStagePlace(&stage, cap, cap, true, &offset) ==
              SCENE3D_STAGE_CYCLE);
    UT_ASSERT(offset == 0u);
    UT_ASSERT(scene3dStagePlace(&stage, cap, 1u, true, &offset) ==
              SCENE3D_STAGE_OWN);

    /* An upload on a command buffer of its own, handed over at once, may
     * have fresh storage whenever it does not fit: once per command buffer. */
    UT_ASSERT(scene3dStagePlace(&stage, cap, 1u, false, &offset) ==
              SCENE3D_STAGE_CYCLE);
    UT_ASSERT(offset == 0u);
    UT_ASSERT(!stage.cycledForOpen);
    UT_ASSERT(scene3dStagePlace(&stage, cap, 1u, true, &offset) ==
              SCENE3D_STAGE_PACK);
    UT_ASSERT(offset == SCENE3D_STAGE_ALIGN);

    /* More than the buffer holds always has its own. */
    memset(&stage, 0, sizeof stage);
    UT_ASSERT(scene3dStagePlace(&stage, cap, cap + 1u, false, &offset) ==
              SCENE3D_STAGE_OWN);
    UT_ASSERT(stage.used == 0u);
    /* An offset rounded up past the end is not packed into. */
    stage.used = cap - 1u;
    UT_ASSERT(scene3dStagePlace(&stage, cap, 1u, false, &offset) ==
              SCENE3D_STAGE_CYCLE);
    UT_ASSERT(scene3dStagePlace(NULL, cap, 1u, false, &offset) ==
              SCENE3D_STAGE_OWN);
    return 0;
}

int run_scene3d_gpu_quality_needs(void) {
    Scene3dDetail d;

    /* Low: no finishing, so none of the images; the low shadow map. */
    scene3dDetailPreset(SCENE3D_PRESET_LOW, &d);
    UT_ASSERT(scene3dDetailTargetNeeds(&d) == 0u);
    UT_ASSERT(scene3dDetailShadowMap(d.shadows) == 0);
    /* Medium and high: the blurs' images only. */
    scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, &d);
    UT_ASSERT(scene3dDetailTargetNeeds(&d) == SCENE3D_NEEDS_BLURS);
    UT_ASSERT(scene3dDetailShadowMap(d.shadows) == 1);
    scene3dDetailPreset(SCENE3D_PRESET_HIGH, &d);
    UT_ASSERT(scene3dDetailTargetNeeds(&d) == SCENE3D_NEEDS_BLURS);
    UT_ASSERT(scene3dDetailShadowMap(d.shadows) == 2);
    /* Ultra: all of them, and the high shadow map. */
    scene3dDetailPreset(SCENE3D_PRESET_ULTRA, &d);
    UT_ASSERT(scene3dDetailTargetNeeds(&d) ==
              (SCENE3D_NEEDS_SOLID | SCENE3D_NEEDS_DISTANCE |
               SCENE3D_NEEDS_BLURS));
    UT_ASSERT(scene3dDetailShadowMap(d.shadows) == 2);

    /* Custom values, one at a time. */
    d.contact = SCENE3D_CONTACT_BASIC;
    UT_ASSERT(scene3dDetailTargetNeeds(&d) ==
              (SCENE3D_NEEDS_SOLID | SCENE3D_NEEDS_BLURS));
    d.effects = SCENE3D_EFFECTS_HIGH;
    UT_ASSERT(scene3dDetailTargetNeeds(&d) == SCENE3D_NEEDS_BLURS);
    d.contact = SCENE3D_CONTACT_DETAILED;
    d.effects = SCENE3D_EFFECTS_FULL;
    d.finish = 0;
    UT_ASSERT(scene3dDetailTargetNeeds(&d) == 0u);
    UT_ASSERT(scene3dDetailShadowMap(SCENE3D_SHADOWS_OFF) == -1);
    UT_ASSERT(scene3dDetailShadowMap(SCENE3D_SHADOWS_MEDIUM) == 1);
    UT_ASSERT(scene3dDetailTargetNeeds(NULL) == 0u);
    return 0;
}

int run_scene3d_gpu_lost_count(void) {
    Scene3dLossCount c;
    uint64_t ms = 1000;

    /* A failure or two between good frames is not a lost device, however
     * long it goes on. */
    scene3dLossInit(&c, -1);
    for (int i = 0; i < 50; i++) {
        bool ok = (i % 3) != 0;
        UT_ASSERT(scene3dLossFrame(&c, ok, ms) == ok);
        UT_ASSERT(!c.lost);
        ms += 500;
    }
    /* Failed frames running inside SCENE3D_LOST_MS are not, however many:
     * a device short of memory for a moment fails the same way. */
    uint64_t first = ms;
    for (int i = 0; i < 100; i++) {
        UT_ASSERT(!scene3dLossFrame(&c, false, first + (uint64_t)i));
        UT_ASSERT(!c.lost);
    }
    /* A frame handed over starts the count again. */
    UT_ASSERT(scene3dLossFrame(&c, true, first + SCENE3D_LOST_MS));
    ms = first + SCENE3D_LOST_MS + 16;
    UT_ASSERT(!scene3dLossFrame(&c, false, ms));
    UT_ASSERT(!c.lost);
    /* Failures running for SCENE3D_LOST_MS are lost. */
    UT_ASSERT(!scene3dLossFrame(&c, false, ms + SCENE3D_LOST_MS - 1));
    UT_ASSERT(!c.lost);
    UT_ASSERT(!scene3dLossFrame(&c, false, ms + SCENE3D_LOST_MS));
    UT_ASSERT(c.lost);
    /* And it stays lost. */
    scene3dLossFrame(&c, true, ms + SCENE3D_LOST_MS + 16);
    UT_ASSERT(c.lost);

    /* But not with fewer than SCENE3D_LOST_RUN of them, however far apart. */
    scene3dLossInit(&c, -1);
    for (int i = 0; i < SCENE3D_LOST_RUN - 1; i++) {
        UT_ASSERT(!scene3dLossFrame(&c, false,
                                    1000 + (uint64_t)i * 4 * SCENE3D_LOST_MS));
        UT_ASSERT(!c.lost);
    }
    UT_ASSERT(!scene3dLossFrame(&c, false, 1000 + 8 * (uint64_t)SCENE3D_LOST_MS));
    UT_ASSERT(c.lost);

    /* A clock that went back is never taken as the span gone by. */
    scene3dLossInit(&c, -1);
    for (int i = 0; i < 10; i++) {
        UT_ASSERT(!scene3dLossFrame(&c, false, 50000 - (uint64_t)i * 1000));
    }
    UT_ASSERT(!c.lost);

    /* The switch for trying it: good frames up to its value, then every
     * frame failed, so the device is lost SCENE3D_LOST_MS later. */
    scene3dLossInit(&c, 5);
    ms = 1000;
    for (int i = 0; i < 5; i++) {
        UT_ASSERT(scene3dLossFrame(&c, true, ms));
        ms += 16;
    }
    first = ms;
    while (ms - first < SCENE3D_LOST_MS) {
        UT_ASSERT(!c.lost);
        UT_ASSERT(!scene3dLossFrame(&c, true, ms));
        ms += 16;
    }
    UT_ASSERT(!scene3dLossFrame(&c, true, ms));
    UT_ASSERT(c.lost);
    scene3dLossInit(&c, 0);
    UT_ASSERT(!scene3dLossFrame(&c, true, 1000));

    /* The switch's text. */
    UT_ASSERT(scene3dLossAfterFromText(NULL) == -1);
    UT_ASSERT(scene3dLossAfterFromText("") == -1);
    UT_ASSERT(scene3dLossAfterFromText("0") == 0);
    UT_ASSERT(scene3dLossAfterFromText("120") == 120);
    UT_ASSERT(scene3dLossAfterFromText("-3") == -1);
    UT_ASSERT(scene3dLossAfterFromText("4x") == -1);
    UT_ASSERT(scene3dLossAfterFromText("99999999999999") == -1);
    return 0;
}
