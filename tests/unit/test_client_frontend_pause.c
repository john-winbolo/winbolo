/*
 * The table of pause reasons (src/client_frontend/client_frontend_pause.c).
 *
 * Each reason is a separate flag, and the driver runs no game ticks while
 * any of them is on. These tests pin the three rules the callers rely on:
 *
 *   client_front_pause_reasons_independent - turning one reason on or off
 *       leaves every other reason as it was, so closing the pause menu or
 *       the Settings panel does not end the player's own pause.
 *   client_front_pause_repeat_reports_no_edge - clientFrontPauseSet returns
 *       true only when the reason changed state; the caller mutes, unmutes
 *       and rebases its tick clock on that return, so a repeated call must
 *       not do any of those twice.
 *   client_front_pause_outside_table_refused - a value outside the table
 *       is refused and never written past the end of the array.
 *
 * The table is static and the tests share a process, so each test first
 * turns every reason off.
 */

#include <stdbool.h>

#include "client_frontend_pause.h"
#include "test_harness.h"

static void pauseAllOff(void) {
    int i;
    for (i = 0; i < CLIENT_FRONT_PAUSE_COUNT; i++) {
        clientFrontPauseSet((ClientFrontPause)i, false);
    }
}

int run_client_front_pause_reasons_independent(void) {
    int i;
    pauseAllOff();
    UT_ASSERT(!clientFrontAnyPause());

    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, true));
    /* Turning USER on turns no other reason on. */
    for (i = 0; i < CLIENT_FRONT_PAUSE_COUNT; i++) {
        if (i == CLIENT_FRONT_PAUSE_USER) continue;
        UT_ASSERT_MSG(!clientFrontPauseIsOn((ClientFrontPause)i),
                      "turning the player pause on turned reason %d on", i);
    }

    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_DECK, true));
    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_DECK, false));
    UT_ASSERT_MSG(clientFrontAnyPause(),
                  "closing the pause menu ended the player pause");
    UT_ASSERT(clientFrontPauseIsOn(CLIENT_FRONT_PAUSE_USER));
    UT_ASSERT(!clientFrontPauseIsOn(CLIENT_FRONT_PAUSE_DECK));

    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, false));
    UT_ASSERT(!clientFrontAnyPause());

    /* Settings opened and closed over the player's pause. */
    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, true));
    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_SETTINGS, true));
    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_SETTINGS, false));
    UT_ASSERT_MSG(clientFrontAnyPause(),
                  "closing Settings ended the player pause");
    UT_ASSERT(clientFrontPauseIsOn(CLIENT_FRONT_PAUSE_USER));

    UT_ASSERT(clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, false));
    UT_ASSERT(!clientFrontAnyPause());
    return 0;
}

int run_client_front_pause_repeat_reports_no_edge(void) {
    pauseAllOff();

    UT_ASSERT_MSG(clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, true),
                  "turning the reason on did not report a change");
    UT_ASSERT_MSG(!clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, true),
                  "turning the reason on a second time reported a change");
    UT_ASSERT_MSG(clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, false),
                  "turning the reason off did not report a change");
    UT_ASSERT_MSG(!clientFrontPauseSet(CLIENT_FRONT_PAUSE_USER, false),
                  "turning the reason off a second time reported a change");
    UT_ASSERT(!clientFrontAnyPause());
    return 0;
}

int run_client_front_pause_outside_table_refused(void) {
    pauseAllOff();

    UT_ASSERT(!clientFrontPauseSet((ClientFrontPause)CLIENT_FRONT_PAUSE_COUNT,
                                   true));
    UT_ASSERT(!clientFrontAnyPause());
    UT_ASSERT(!clientFrontPauseSet((ClientFrontPause)-1, true));
    UT_ASSERT(!clientFrontAnyPause());

    UT_ASSERT(!clientFrontPauseIsOn((ClientFrontPause)CLIENT_FRONT_PAUSE_COUNT));
    UT_ASSERT(!clientFrontPauseIsOn((ClientFrontPause)-1));
    return 0;
}
