/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * test_lobby_reel_view.c - the lobby replay's view and camera rules
 * (lobby_reel_view.h): which view shows before and after the view button,
 * where 3D cannot be drawn, and who has the camera - the replay's own until
 * a camera control is used on the picture, the player's until the Automatic
 * camera button or the next replay.
 */

#include <stdbool.h>
#include <stdio.h>

#include "../../src/gui/sdl3/dialogs/lobby/lobby_reel_view.h"
#include "test_harness.h"

#define CHECK(cond, msg)                                         \
    do {                                                         \
        if (!(cond)) {                                           \
            fprintf(stderr, "  FAIL: %s (line %d)\n", msg, __LINE__); \
            return 1;                                            \
        }                                                        \
    } while (0)

static LobbyReelInput noInput(void) {
    LobbyReelInput in;
    in.hovered = false;
    in.held = false;
    in.dragMoved = false;
    in.wheel = false;
    in.focused = false;
    in.typing = false;
    in.cameraKey = false;
    return in;
}

int run_lobby_reel_view_choice(void) {
    /* Before the button the game's 3D View setting decides. */
    CHECK(lobbyReelViewShown(LOBBY_REEL_VIEW_UNSET, true, true) == LOBBY_REEL_VIEW_3D,
          "the 3D setting shows 3D before a choice");
    CHECK(lobbyReelViewShown(LOBBY_REEL_VIEW_UNSET, false, true) == LOBBY_REEL_VIEW_2D,
          "the setting off shows 2D before a choice");

    /* A press shows the other view, and a second press comes back. */
    int chosen = lobbyReelViewPressed(LOBBY_REEL_VIEW_UNSET, false, true);
    CHECK(chosen == LOBBY_REEL_VIEW_3D, "a press from 2D chooses 3D");
    CHECK(lobbyReelViewShown(chosen, false, true) == LOBBY_REEL_VIEW_3D,
          "the choice shows 3D");
    chosen = lobbyReelViewPressed(chosen, false, true);
    CHECK(chosen == LOBBY_REEL_VIEW_2D, "a second press chooses 2D");
    chosen = lobbyReelViewPressed(LOBBY_REEL_VIEW_UNSET, true, true);
    CHECK(chosen == LOBBY_REEL_VIEW_2D, "a press from the 3D setting chooses 2D");

    /* The choice stands over the setting. */
    CHECK(lobbyReelViewShown(LOBBY_REEL_VIEW_2D, true, true) == LOBBY_REEL_VIEW_2D,
          "a 2D choice stands over the 3D setting");
    CHECK(lobbyReelViewShown(LOBBY_REEL_VIEW_3D, false, true) == LOBBY_REEL_VIEW_3D,
          "a 3D choice stands over the setting off");

    /* Where 3D cannot be drawn it is 2D whatever was chosen, and a press
       changes nothing. */
    CHECK(lobbyReelViewShown(LOBBY_REEL_VIEW_UNSET, true, false) == LOBBY_REEL_VIEW_2D,
          "no 3D: the setting does not show 3D");
    CHECK(lobbyReelViewShown(LOBBY_REEL_VIEW_3D, true, false) == LOBBY_REEL_VIEW_2D,
          "no 3D: a 3D choice shows 2D");
    CHECK(lobbyReelViewPressed(LOBBY_REEL_VIEW_UNSET, true, false) == LOBBY_REEL_VIEW_UNSET,
          "no 3D: a press keeps the choice as it was");
    return 0;
}

int run_lobby_reel_camera_used(void) {
    LobbyReelInput in = noInput();
    CHECK(!lobbyReelCameraUsed(&in), "nothing is no use");

    /* The wheel counts only over the picture. */
    in.wheel = true;
    CHECK(!lobbyReelCameraUsed(&in), "the wheel elsewhere is not a use");
    in.hovered = true;
    CHECK(lobbyReelCameraUsed(&in), "the wheel over the picture is a use");

    /* Hovering, a press and a click are not a use; a drag that started on
       the picture is, wherever the pointer has got to. */
    in = noInput();
    in.hovered = true;
    CHECK(!lobbyReelCameraUsed(&in), "hovering is not a use");
    in.held = true;
    CHECK(!lobbyReelCameraUsed(&in), "a press that has not moved is not a use");
    in.dragMoved = true;
    CHECK(lobbyReelCameraUsed(&in), "a drag is a use");
    in.hovered = false;
    CHECK(lobbyReelCameraUsed(&in), "a drag gone off the picture is still a use");
    in = noInput();
    in.dragMoved = true;
    CHECK(!lobbyReelCameraUsed(&in), "a drag that started elsewhere is not a use");

    /* The keys count only while the picture has the keyboard and nothing is
       typed. */
    in = noInput();
    in.cameraKey = true;
    CHECK(!lobbyReelCameraUsed(&in), "a camera key without the keyboard is not a use");
    in.hovered = true;
    CHECK(!lobbyReelCameraUsed(&in), "a camera key with only the pointer over it is not a use");
    in.focused = true;
    CHECK(lobbyReelCameraUsed(&in), "a camera key with the keyboard is a use");
    in.typing = true;
    CHECK(!lobbyReelCameraUsed(&in), "a camera key while a field is typed in is not a use");
    return 0;
}

int run_lobby_reel_camera_owner(void) {
    LobbyReelCamera cam;
    bool give2d = true, give3d = true;

    /* A new replay starts with the replay's own camera. */
    lobbyReelCameraInit(&cam);
    CHECK(!cam.player && !cam.took2d && !cam.took3d, "a new replay has the automatic camera");

    /* The first use of a view's camera is the one the host keeps its place
       at; later uses are not. */
    CHECK(lobbyReelCameraTake(&cam, LOBBY_REEL_VIEW_3D), "the first 3D use takes the camera");
    CHECK(cam.player && cam.took3d && !cam.took2d, "the player has the 3D camera");
    CHECK(!lobbyReelCameraTake(&cam, LOBBY_REEL_VIEW_3D), "a second 3D use takes nothing new");
    CHECK(cam.player, "the player keeps the camera");

    /* A change of view keeps the camera as it is; the other view's first
       use is its own. */
    CHECK(lobbyReelCameraTake(&cam, LOBBY_REEL_VIEW_2D), "the first 2D use takes the 2D view");
    CHECK(cam.took2d && cam.took3d, "both views are the player's");

    /* The button gives both back, and the camera is the replay's again. */
    lobbyReelCameraGiveBack(&cam, &give2d, &give3d);
    CHECK(give2d && give3d, "both views are put back");
    CHECK(!cam.player && !cam.took2d && !cam.took3d, "the replay has the camera again");

    /* Given back with only one view taken, only that one is put back. */
    lobbyReelCameraTake(&cam, LOBBY_REEL_VIEW_2D);
    lobbyReelCameraGiveBack(&cam, &give2d, &give3d);
    CHECK(give2d && !give3d, "only the 2D view is put back");

    /* Pressed with the automatic camera on, nothing is put back. */
    lobbyReelCameraGiveBack(&cam, &give2d, &give3d);
    CHECK(!give2d && !give3d, "nothing to put back");

    /* Taken again after the button, it is a first use again. */
    CHECK(lobbyReelCameraTake(&cam, LOBBY_REEL_VIEW_3D), "after the button a use takes it afresh");
    return 0;
}

int run_lobby_reel_view_switch_keeps_camera(void) {
    LobbyReelCamera cam;
    int chosen = LOBBY_REEL_VIEW_UNSET;

    lobbyReelCameraInit(&cam);
    /* Shown in 3D by the setting, the player takes the 3D camera, then
       switches to 2D and back: the camera stays the player's throughout,
       and the session's choice is what was last pressed. */
    lobbyReelCameraTake(&cam, lobbyReelViewShown(chosen, true, true));
    chosen = lobbyReelViewPressed(chosen, true, true);
    CHECK(lobbyReelViewShown(chosen, true, true) == LOBBY_REEL_VIEW_2D, "switched to 2D");
    CHECK(cam.player && cam.took3d && !cam.took2d, "switching keeps the 3D camera the player's");
    chosen = lobbyReelViewPressed(chosen, true, true);
    CHECK(lobbyReelViewShown(chosen, true, true) == LOBBY_REEL_VIEW_3D, "switched back to 3D");
    CHECK(cam.player && cam.took3d, "back in 3D the camera is still the player's");

    /* The next replay starts with the automatic camera and the session's
       choice. */
    lobbyReelCameraInit(&cam);
    CHECK(!cam.player, "the next replay has the automatic camera");
    CHECK(lobbyReelViewShown(chosen, false, true) == LOBBY_REEL_VIEW_3D,
          "the next replay keeps the session's choice");
    return 0;
}
