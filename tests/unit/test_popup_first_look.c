/*
 * Tests for tutorialMapsPopupMayOpen() in src/gui/sdl3/tutorial_maps.h: when
 * the frontend may take the next scenario popup off the client's queue
 * (sdl3imgui.cpp renderTutorialOverlay).
 *
 * The contract checked here: a popup that leaves the game running opens at
 * once; a popup that pauses the game (a shipped tutorial's) opens once the
 * player's memory of the map has had its first update, and before that only
 * when it has waited TUTORIAL_POPUP_FIRST_LOOK_WAIT_MS, so that the map, and
 * not an empty picture, is behind it.
 */

#include "tutorial_maps.h"
#include "test_harness.h"

int run_tutorial_popup_first_look(void) {
    /* The wait is short enough that nobody waits on a popup for long. */
    UT_ASSERT(TUTORIAL_POPUP_FIRST_LOOK_WAIT_MS > 0u);
    UT_ASSERT(TUTORIAL_POPUP_FIRST_LOOK_WAIT_MS <= 5000u);

    /* A popup that leaves the game running is never held. */
    UT_ASSERT(tutorialMapsPopupMayOpen(false, false, 0ul));
    UT_ASSERT(tutorialMapsPopupMayOpen(false, true, 0ul));
    UT_ASSERT(tutorialMapsPopupMayOpen(false, false, 10ul));

    /* A pausing popup with the map seen opens at once. */
    UT_ASSERT(tutorialMapsPopupMayOpen(true, true, 0ul));
    UT_ASSERT(tutorialMapsPopupMayOpen(true, true, 100000ul));

    /* A pausing popup before the first look waits... */
    UT_ASSERT(!tutorialMapsPopupMayOpen(true, false, 0ul));
    UT_ASSERT(!tutorialMapsPopupMayOpen(true, false, 20ul));
    UT_ASSERT(!tutorialMapsPopupMayOpen(
        true, false, (unsigned long)TUTORIAL_POPUP_FIRST_LOOK_WAIT_MS - 1ul));

    /* ...but not for ever: a game in which the player sees nothing yet still
     * gets it. */
    UT_ASSERT(tutorialMapsPopupMayOpen(
        true, false, (unsigned long)TUTORIAL_POPUP_FIRST_LOOK_WAIT_MS));
    UT_ASSERT(tutorialMapsPopupMayOpen(
        true, false, (unsigned long)TUTORIAL_POPUP_FIRST_LOOK_WAIT_MS + 1ul));
    return 0;
}
