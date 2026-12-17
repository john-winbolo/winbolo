/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 * The 3D view's straight down key and back
 * (scene3d_overhead.c): what the camera is drawn at, what
 * the player's hands move while it is on, what is given
 * back when it goes off, and that the player's own slide
 * and zoom are never what it changes.
 *********************************************************/

#include <math.h>

#include "test_harness.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_overhead.h"

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

/* Steps until the ease is over, at 60 frames a second, for at most ten
 * seconds; how many steps that took, or -1 when it never ended. */
static int stepToEnd(Scene3dOverhead *o, float playerSlide, float playerZoom) {
    int n;
    for (n = 0; n < 600; n++) {
        if (!o->easing) return n;
        scene3dOverheadStep(o, playerSlide, playerZoom, 1.0f / 60.0f);
    }
    return o->easing ? -1 : n;
}

/* Off it is the player's camera exactly, as before there was a key. */
static int overheadOffIsThePlayers(void) {
    Scene3dOverhead o;
    float slide = -1.0f, zoom = -1.0f;
    scene3dOverheadInit(&o);
    UT_ASSERT(!o.on && !o.easing);
    scene3dOverheadShown(&o, 0.3f, 0.75f, &slide, &zoom);
    UT_ASSERT(slide == 0.3f);
    UT_ASSERT(zoom == scene3dCameraZoomAllowed(0.75f, 0.3f));
    scene3dOverheadHands(&o, 0.3f, 0.75f, &slide, &zoom);
    UT_ASSERT(slide == 0.3f && zoom == 0.75f);
    UT_ASSERT(scene3dOverheadTakeHands(&o, 0.4f, 0.5f));
    UT_ASSERT(!scene3dOverheadStraightDown(&o, false));
    UT_ASSERT(scene3dOverheadStraightDown(&o, true));
    /* Going off when off gives nothing back. */
    {
        Scene3dOverheadRig rig = { 9.0f, 9.0f, 9.0f, 9.0f, 9.0f };
        UT_ASSERT(!scene3dOverheadOff(&o, 0.3f, 0.75f, false, &rig, true));
        UT_ASSERT(rig.panAcross == 9.0f && rig.lookYaw == 9.0f);
        UT_ASSERT(!o.easing);
    }
    return 0;
}

/* On, the camera is at the top of the slide at the player's zoom, straight
 * down; the hands move its own slide and zoom and never the player's. */
static int overheadOnHasItsOwn(void) {
    Scene3dOverhead o;
    float playerSlide = 0.2f, playerZoom = 1.0f / 1.5f;
    float slide, zoom;
    scene3dOverheadInit(&o);
    scene3dOverheadOn(&o, playerSlide, playerZoom, NULL, false);
    UT_ASSERT(o.on && !o.easing);
    UT_ASSERT(scene3dOverheadStraightDown(&o, false));
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == SCENE3D_OVERHEAD_SLIDE);
    UT_ASSERT(zoom == scene3dCameraZoomAllowed(playerZoom, SCENE3D_OVERHEAD_SLIDE));
    scene3dOverheadHands(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == SCENE3D_OVERHEAD_SLIDE && zoom == playerZoom);

    /* A frame of the host: the hands zoom in a rung and lower the slide a
     * little. While on that goes to the camera's own, and the player's are
     * not written. */
    slide -= 0.125f;
    zoom = scene3dCameraZoomStep(zoom, 1, slide);
    if (scene3dOverheadTakeHands(&o, slide, zoom)) {
        playerSlide = slide;
        playerZoom = zoom;
    }
    UT_ASSERT(playerSlide == 0.2f && playerZoom == 1.0f / 1.5f);
    UT_ASSERT(o.slide == slide && o.zoom == zoom);
    {
        float s2, z2;
        scene3dOverheadShown(&o, playerSlide, playerZoom, &s2, &z2);
        UT_ASSERT(s2 == slide && z2 == scene3dCameraZoomAllowed(zoom, slide));
    }
    /* A second press of on changes nothing. */
    scene3dOverheadOn(&o, 0.9f, 0.5f, NULL, true);
    UT_ASSERT(o.slide == slide && o.zoom == zoom && !o.easing);

    /* Off: the player's own again, as they were. */
    UT_ASSERT(scene3dOverheadOff(&o, playerSlide, playerZoom, false, NULL, false));
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == playerSlide);
    UT_ASSERT(zoom == scene3dCameraZoomAllowed(playerZoom, playerSlide));
    UT_ASSERT(!scene3dOverheadStraightDown(&o, false));
    /* A zoom out of reach is the rig's own. */
    scene3dOverheadOn(&o, 0.5f, -3.0f, NULL, false);
    UT_ASSERT(o.zoom == 1.0f);
    return 0;
}

/* The rig the player had is kept whatever is done while it is on, and given
 * back; under the "Always look straight down" setting a look does not stay,
 * so none is given back. */
static int overheadKeepsTheRig(void) {
    Scene3dOverhead o;
    Scene3dOverheadRig had = { 1.5f, -2.0f, 3.0f, 0.4f, -0.1f };
    Scene3dOverheadRig back = { 0 };
    scene3dOverheadInit(&o);
    scene3dOverheadOn(&o, 0.0f, 1.0f, &had, true);
    had.panAcross = 7.0f; /* the caller's copy is not the one kept */
    UT_ASSERT(scene3dOverheadTakeHands(&o, 0.6f, 0.5f) == false);
    UT_ASSERT(scene3dOverheadOff(&o, 0.0f, 1.0f, false, &back, true));
    UT_ASSERT(back.panAcross == 1.5f && back.panAhead == -2.0f);
    UT_ASSERT(back.panUp == 3.0f);
    UT_ASSERT(back.lookYaw == 0.4f && back.lookPitch == -0.1f);

    /* Kept once only: going on again keeps the rig as it is then. */
    {
        Scene3dOverheadRig none = { 0 };
        Scene3dOverheadRig again = { 5.0f, 5.0f, 5.0f, 5.0f, 5.0f };
        scene3dOverheadOn(&o, 0.0f, 1.0f, &none, true);
        UT_ASSERT(scene3dOverheadOff(&o, 0.0f, 1.0f, false, &again, true));
        UT_ASSERT(again.panAcross == 0.0f && again.panUp == 0.0f);
        UT_ASSERT(again.lookYaw == 0.0f && again.lookPitch == 0.0f);
    }

    /* Under the setting the pan comes back and the look does not. */
    had.panAcross = 1.5f;
    scene3dOverheadOn(&o, 0.0f, 1.0f, &had, true);
    UT_ASSERT(scene3dOverheadOff(&o, 0.0f, 1.0f, true, &back, true));
    UT_ASSERT(back.panAcross == 1.5f && back.panAhead == -2.0f);
    UT_ASSERT(back.panUp == 3.0f);
    UT_ASSERT(back.lookYaw == 0.0f && back.lookPitch == 0.0f);

    /* A new game forgets it. */
    scene3dOverheadOn(&o, 0.0f, 1.0f, &had, false);
    scene3dOverheadInit(&o);
    UT_ASSERT(!o.on);
    UT_ASSERT(!scene3dOverheadOff(&o, 0.0f, 1.0f, false, &back, false));
    return 0;
}

/* Either way the slide and the zoom drawn ease from what was drawn to what
 * is asked, never cut, and are exactly what is asked at the end. */
static int overheadEases(void) {
    Scene3dOverhead o;
    const float playerSlide = 0.1f, playerZoom = 1.0f;
    float slide, zoom, lastSlide;
    int n;
    scene3dOverheadInit(&o);

    scene3dOverheadOn(&o, playerSlide, playerZoom, NULL, true);
    UT_ASSERT(o.easing);
    /* The first frame is still the picture as it was. */
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == playerSlide);
    UT_ASSERT(zoom == scene3dCameraZoomAllowed(playerZoom, playerSlide));
    /* A step of no time, or of none at all, moves nothing. */
    scene3dOverheadStep(&o, playerSlide, playerZoom, 0.0f);
    scene3dOverheadStep(&o, playerSlide, playerZoom, NAN);
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == playerSlide && o.easing);
    /* Part way after a frame, at the camera's own pace. */
    scene3dOverheadStep(&o, playerSlide, playerZoom, 1.0f / 60.0f);
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    {
        float k = 1.0f - expf(-SCENE3D_CAM_YAW_RATE / 60.0f);
        UT_ASSERT(closeTo(slide, playerSlide + (1.0f - playerSlide) * k, 1e-5f));
    }
    UT_ASSERT(slide > playerSlide && slide < 1.0f);
    /* Always on towards the top, and there within a couple of seconds. */
    lastSlide = slide;
    for (n = 0; n < 30; n++) {
        scene3dOverheadStep(&o, playerSlide, playerZoom, 1.0f / 60.0f);
        scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
        UT_ASSERT(slide >= lastSlide);
        lastSlide = slide;
    }
    n = stepToEnd(&o, playerSlide, playerZoom);
    UT_ASSERT_MSG(n >= 0 && n < 150, "the ease up took %d more frames", n);
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == SCENE3D_OVERHEAD_SLIDE);
    UT_ASSERT(zoom == scene3dCameraZoomAllowed(playerZoom, SCENE3D_OVERHEAD_SLIDE));

    /* Zoomed in two rungs while on, then off: the zoom eases back out by
     * its ratio as the slide comes down, and both land exactly. */
    {
        float z = scene3dCameraZoomStep(playerZoom, 2, SCENE3D_OVERHEAD_SLIDE);
        float lastZoom;
        UT_ASSERT(z < playerZoom);
        UT_ASSERT(!scene3dOverheadTakeHands(&o, SCENE3D_OVERHEAD_SLIDE, z));
        UT_ASSERT(scene3dOverheadOff(&o, playerSlide, playerZoom, false, NULL, true));
        scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
        UT_ASSERT(slide == SCENE3D_OVERHEAD_SLIDE);
        UT_ASSERT(zoom == scene3dCameraZoomAllowed(z, SCENE3D_OVERHEAD_SLIDE));
        lastZoom = zoom;
        lastSlide = slide;
        for (n = 0; n < 20; n++) {
            scene3dOverheadStep(&o, playerSlide, playerZoom, 1.0f / 60.0f);
            scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
            UT_ASSERT(slide <= lastSlide && zoom >= lastZoom);
            lastSlide = slide;
            lastZoom = zoom;
        }
        UT_ASSERT(slide > playerSlide && zoom < playerZoom);
        n = stepToEnd(&o, playerSlide, playerZoom);
        UT_ASSERT_MSG(n >= 0 && n < 150, "the ease back took %d more frames", n);
        scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
        UT_ASSERT(slide == playerSlide);
        UT_ASSERT(zoom == scene3dCameraZoomAllowed(playerZoom, playerSlide));
    }

    /* Turned round part way: back on from part way down starts from where
     * the picture is, not from either end. */
    scene3dOverheadOn(&o, playerSlide, playerZoom, NULL, true);
    for (n = 0; n < 10; n++) {
        scene3dOverheadStep(&o, playerSlide, playerZoom, 1.0f / 60.0f);
    }
    scene3dOverheadShown(&o, playerSlide, playerZoom, &lastSlide, &zoom);
    UT_ASSERT(lastSlide > playerSlide && lastSlide < SCENE3D_OVERHEAD_SLIDE);
    scene3dOverheadOff(&o, playerSlide, playerZoom, false, NULL, true);
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == lastSlide);

    /* Without the ease, at once. */
    scene3dOverheadInit(&o);
    scene3dOverheadOn(&o, playerSlide, playerZoom, NULL, false);
    scene3dOverheadOff(&o, playerSlide, playerZoom, false, NULL, false);
    UT_ASSERT(!o.easing);
    scene3dOverheadShown(&o, playerSlide, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == playerSlide);

    /* Off and done, the player's own slide moves the picture at once, as
     * the tilt keys always have. */
    scene3dOverheadShown(&o, 0.55f, playerZoom, &slide, &zoom);
    UT_ASSERT(slide == 0.55f);
    return 0;
}

int run_scene3d_overhead(void) {
    if (overheadOffIsThePlayers() != 0) return 1;
    if (overheadOnHasItsOwn() != 0) return 1;
    if (overheadKeepsTheRig() != 0) return 1;
    if (overheadEases() != 0) return 1;
    return 0;
}
