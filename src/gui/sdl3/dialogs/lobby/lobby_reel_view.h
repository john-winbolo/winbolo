/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lobby_reel_view.h - which view the lobby's replay shows, 2D or 3D, and who
 * moves its camera: the replay on its own, or the player.
 *
 * The view: the player's choice from the replay's button, kept for the rest
 * of the session, and before there is one the game's own 3D View setting.
 * 2D whenever the 3D view cannot be drawn. Both views read the one replay,
 * so a change of view changes only the picture: the replay goes on from the
 * moment it was at.
 *
 * The camera: the replay's own until the player uses a camera control on the
 * picture (a drag that started on it, the wheel over it, or a camera key
 * while it has the keyboard and no text field does), then the player's until
 * the Automatic camera button or the next replay. Each view's camera is taken
 * the first time it is used, which is when the host keeps where that view's
 * own camera had it, to go back to.
 *
 * Header only, with no includes but the C library's, so the lobby and the
 * unit tests use the same rules.
 */

#ifndef LOBBY_REEL_VIEW_H
#define LOBBY_REEL_VIEW_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The session's choice of view; UNSET until the button is pressed. */
#define LOBBY_REEL_VIEW_UNSET (-1)
#define LOBBY_REEL_VIEW_2D    0
#define LOBBY_REEL_VIEW_3D    1

/* The view the replay shows. chosen is the session's choice or UNSET,
   prefers3d the game's 3D View setting and can3d whether the 3D view can be
   drawn here. */
static inline int lobbyReelViewShown(int chosen, bool prefers3d, bool can3d) {
    if (!can3d) return LOBBY_REEL_VIEW_2D;
    if (chosen == LOBBY_REEL_VIEW_UNSET) {
        return prefers3d ? LOBBY_REEL_VIEW_3D : LOBBY_REEL_VIEW_2D;
    }
    return chosen == LOBBY_REEL_VIEW_3D ? LOBBY_REEL_VIEW_3D : LOBBY_REEL_VIEW_2D;
}

/* The choice after the view button is pressed: the other view from the one
   shown. Where the 3D view cannot be drawn there is no button, and a press
   changes nothing. */
static inline int lobbyReelViewPressed(int chosen, bool prefers3d, bool can3d) {
    if (!can3d) return chosen;
    return lobbyReelViewShown(chosen, prefers3d, can3d) == LOBBY_REEL_VIEW_3D
               ? LOBBY_REEL_VIEW_2D
               : LOBBY_REEL_VIEW_3D;
}

/* Who has the camera of one replay. */
typedef struct LobbyReelCamera {
    bool player;  /* the player has it */
    bool took2d;  /* the player has moved the 2D view */
    bool took3d;  /* the player has moved the 3D view */
} LobbyReelCamera;

static inline void lobbyReelCameraInit(LobbyReelCamera *cam) {
    cam->player = false;
    cam->took2d = false;
    cam->took3d = false;
}

/* One frame of input on the replay's picture. */
typedef struct LobbyReelInput {
    bool hovered;    /* the pointer is over the picture */
    bool held;       /* a button press that started on the picture is held */
    bool dragMoved;  /* that press has become a drag and the pointer moved */
    bool wheel;      /* the wheel turned */
    bool focused;    /* the picture has keyboard focus */
    bool typing;     /* a text field has the keyboard */
    bool cameraKey;  /* a camera key is down */
} LobbyReelInput;

/* Whether the frame's input uses the camera. The wheel counts only over the
   picture, a drag only when it started on it, and the keys only while the
   picture has the keyboard and nothing is being typed. */
static inline bool lobbyReelCameraUsed(const LobbyReelInput *in) {
    const bool mouse = (in->held && in->dragMoved) || (in->hovered && in->wheel);
    const bool keys = in->focused && !in->typing && in->cameraKey;
    return mouse || keys;
}

/* The player uses the camera of a view (LOBBY_REEL_VIEW_2D or _3D). True the
   first time for that view, when the host keeps where the replay's own camera
   had it and hands the camera over. */
static inline bool lobbyReelCameraTake(LobbyReelCamera *cam, int view) {
    bool *took = (view == LOBBY_REEL_VIEW_3D) ? &cam->took3d : &cam->took2d;
    cam->player = true;
    if (*took) return false;
    *took = true;
    return true;
}

/* The Automatic camera button: the replay has the camera again. *give2d and
   *give3d say which views the player had moved, for the host to put back. */
static inline void lobbyReelCameraGiveBack(LobbyReelCamera *cam, bool *give2d,
                                           bool *give3d) {
    *give2d = cam->took2d;
    *give3d = cam->took3d;
    lobbyReelCameraInit(cam);
}

#ifdef __cplusplus
}
#endif

#endif /* LOBBY_REEL_VIEW_H */
