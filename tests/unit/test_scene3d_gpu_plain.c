/*
 * The 3D view's drawer's choices that need no GPU
 * (src/gui/sdl3/scene3d/scene3d_gpu_plain.c): small uploads packed into the
 * kept transfer buffer, which is given fresh storage at most once for the
 * frame's command buffer; the images each quality needs, so that a drop in
 * quality lets go of the rest; what else is see-through is drawn before and
 * after smoke at half size; and the run of failed frames that reports the
 * device lost.
 */

#include <math.h>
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

/* A thing `away` squares off and `turn` radians round from straight ahead,
 * whose ball reaches `reach` radians out from its middle. */
static Scene3dHalfThing thingAt(float away, float turn, float reach,
                                bool smoke) {
    Scene3dHalfThing t;
    memset(&t, 0, sizeof t);
    t.way[0] = sinf(turn);
    t.way[2] = -cosf(turn);
    t.sinReach = sinf(reach);
    t.cosReach = cosf(reach);
    t.away = away;
    t.smoke = smoke;
    t.thick = smoke ? 0.8f : 0.0f;
    t.stage = -1;
    return t;
}

int run_scene3d_gpu_half_stages(void) {
    Scene3dHalfThing t[6];

    /* Two balls meet where the angle between them is no more than the two
     * they reach out to. */
    t[0] = thingAt(10.0f, 0.0f, 0.1f, false);
    t[1] = thingAt(10.0f, 0.19f, 0.1f, false);
    t[2] = thingAt(10.0f, 0.21f, 0.1f, false);
    UT_ASSERT(scene3dWaysMeet(t[0].way, t[0].sinReach, t[0].cosReach,
                              t[1].way, t[1].sinReach, t[1].cosReach));
    UT_ASSERT(!scene3dWaysMeet(t[0].way, t[0].sinReach, t[0].cosReach,
                               t[2].way, t[2].sinReach, t[2].cosReach));

    /* What does not fade: behind the smoke it goes before it and
     * in front after it. */
    t[0] = thingAt(12.0f, 0.0f, 0.1f, false);
    t[1] = thingAt(10.0f, 0.0f, 0.1f, true);
    t[2] = thingAt(8.0f, 0.0f, 0.1f, false);
    scene3dHalfStages(t, 3);
    UT_ASSERT(t[0].stage == SCENE3D_HALF_BEFORE);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_SMOKE);
    UT_ASSERT(t[2].stage == SCENE3D_HALF_AFTER);

    /* One that shares no pixel with the smoke goes before it. */
    t[2] = thingAt(8.0f, 0.5f, 0.1f, false);
    scene3dHalfStages(t, 3);
    UT_ASSERT(t[2].stage == SCENE3D_HALF_BEFORE);

    /* Between two lots of smoke it is hidden where the one in front is thick
     * enough to hide it, and shows where it is thin or only its rim is in
     * the way. */
    t[0] = thingAt(12.0f, 0.0f, 0.2f, true);
    t[1] = thingAt(10.0f, 0.0f, 0.05f, false);
    t[2] = t[3] = t[4] = thingAt(8.0f, 0.0f, 0.2f, true);
    scene3dHalfStages(t, 5);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_BEFORE);
    t[2].thick = 0.2f;
    scene3dHalfStages(t, 3);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);
    t[2] = thingAt(8.0f, 0.2f, 0.2f, true);
    scene3dHalfStages(t, 3);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);
    /* A small lobe in front of a big thing hides little of it. */
    t[1] = thingAt(10.0f, 0.0f, 0.2f, false);
    t[2] = thingAt(8.0f, 0.0f, 0.05f, true);
    scene3dHalfStages(t, 3);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);

    /* What fades always goes after the smoke, and its pieces are fainter by
     * the smoke in front of them: not at all with none nearer, and the less
     * shows the more of it there is. */
    Scene3dHalfVeil veils[6];
    t[0] = thingAt(14.0f, 0.0f, 0.2f, true);
    t[1] = thingAt(8.0f, 0.0f, 0.05f, false);
    t[1].fades = true;
    scene3dHalfStages(t, 2);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);
    UT_ASSERT(scene3dHalfVeils(&t[1], t, 2, veils) == 0);
    UT_ASSERT(scene3dHalfShows(veils, 0, t[1].way) == 1.0f);
    t[2] = t[3] = thingAt(4.0f, 0.0f, 0.2f, true);
    scene3dHalfStages(t, 4);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);
    UT_ASSERT(scene3dHalfVeils(&t[1], t, 3, veils) == 1);
    float once = scene3dHalfShows(veils, 1, t[1].way);
    UT_ASSERT(fabsf(once - 0.2f) < 1.0e-4f);
    UT_ASSERT(scene3dHalfVeils(&t[1], t, 4, veils) == 2);
    UT_ASSERT(fabsf(scene3dHalfShows(veils, 2, t[1].way) - once * once) <
              1.0e-4f);

    /* A piece nearer the smoke's rim is hidden less, and one beyond it not
     * at all. */
    float before = once;
    for (int i = 1; i <= 25; i++) {
        Scene3dHalfThing piece = thingAt(8.0f, 0.01f * (float)i, 0.0f, false);
        float shows = scene3dHalfShows(veils, 1, piece.way);
        UT_ASSERT(shows >= before);
        before = shows;
    }
    UT_ASSERT(before == 1.0f);

    /* A blast's bits show in its own fire, at one place with it, and as they
     * pass through it, from in front to behind, they are drawn fainter in
     * small steps and never jump. */
    t[0] = thingAt(10.0f, 0.0f, 0.1f, true);
    t[1] = thingAt(10.0f, 0.0f, 0.1f, false);
    t[1].fades = true;
    int n = scene3dHalfVeils(&t[1], t, 2, veils);
    float shown = scene3dHalfShows(veils, n, t[1].way);
    UT_ASSERT(shown > 0.6f && shown < 1.0f);
    float last = 1.0f;
    for (int i = 0; i <= 100; i++) {
        t[1].away = 9.0f + 0.02f * (float)i;
        scene3dHalfStages(t, 2);
        UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);
        n = scene3dHalfVeils(&t[1], t, 2, veils);
        shown = scene3dHalfShows(veils, n, t[1].way);
        UT_ASSERT(shown <= last && last - shown < 0.05f);
        last = shown;
    }
    UT_ASSERT(last < 0.6f);

    /* The ground's go before and a caller's own after, wherever they are. */
    t[0] = thingAt(12.0f, 0.0f, 0.1f, false);
    t[0].anywhere = true;
    t[0].first = -1;
    t[1] = thingAt(10.0f, 0.0f, 0.1f, true);
    t[2] = thingAt(12.0f, 0.0f, 0.1f, false);
    t[2].first = 1;
    t[2].fades = true;
    scene3dHalfStages(t, 3);
    UT_ASSERT(t[0].stage == SCENE3D_HALF_BEFORE);
    UT_ASSERT(t[2].stage == SCENE3D_HALF_AFTER);

    /* A shell or a streamer goes after the smoke wherever it is,
     * behind all of it or in front, while anything else at its place goes by
     * what hides it. */
    t[0] = thingAt(14.0f, 0.0f, 0.05f, false);
    t[1] = thingAt(14.0f, 0.0f, 0.05f, false);
    t[1].over = true;
    t[1].fades = true;
    t[2] = t[3] = thingAt(10.0f, 0.0f, 0.2f, true);
    t[4] = thingAt(6.0f, 0.0f, 0.05f, false);
    t[4].over = true;
    scene3dHalfStages(t, 5);
    UT_ASSERT(t[0].stage == SCENE3D_HALF_BEFORE);
    UT_ASSERT(t[1].stage == SCENE3D_HALF_AFTER);
    UT_ASSERT(t[2].stage == SCENE3D_HALF_SMOKE);
    UT_ASSERT(t[3].stage == SCENE3D_HALF_SMOKE);
    UT_ASSERT(t[4].stage == SCENE3D_HALF_AFTER);

    /* Half a side, rounded up so that no pixel is without one. */
    UT_ASSERT(scene3dHalfSide(3840) == 1920);
    UT_ASSERT(scene3dHalfSide(1081) == 541);
    UT_ASSERT(scene3dHalfSide(1) == 1);
    UT_ASSERT(scene3dHalfSide(0) == 1);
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
