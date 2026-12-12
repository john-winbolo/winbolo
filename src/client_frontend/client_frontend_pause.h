/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CLIENT_FRONTEND_PAUSE_H
#define CLIENT_FRONTEND_PAUSE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The reasons a game can be paused, and which of them are on. While any
 * reason is on, the driver runs no game ticks. This table has no display,
 * sound or server dependency, so every client build compiles it, the web
 * included. The sound and hosted-server side of a solo pause is
 * clientFrontSoloPause's, in client_frontend_common.c. */
typedef enum {
    CLIENT_FRONT_PAUSE_SUSPEND = 0,     /* app in the background */
    CLIENT_FRONT_PAUSE_OVERLAY,         /* the Steam overlay */
    CLIENT_FRONT_PAUSE_CONTROLLER_LOST, /* the controller-disconnected dialog */
    CLIENT_FRONT_PAUSE_DECK,            /* the pause menu (Start / Escape) */
    CLIENT_FRONT_PAUSE_TUTORIAL,        /* a popup in a shipped tutorial */
    CLIENT_FRONT_PAUSE_SAVE_DIALOG,     /* the native save-map dialog */
    CLIENT_FRONT_PAUSE_USER,            /* the player's own pause of a single player game */
    CLIENT_FRONT_PAUSE_SETTINGS,        /* the Settings panel open in a single player game */
    CLIENT_FRONT_PAUSE_COUNT
} ClientFrontPause;

/* Turn one reason on or off. Returns true when the reason changed state,
 * false when it already had that state or `which` is outside the table. */
bool clientFrontPauseSet(ClientFrontPause which, bool on);

/* Whether one reason is on. False for a value outside the table. */
bool clientFrontPauseIsOn(ClientFrontPause which);

/* Whether any reason is on: the driver runs no game ticks. */
bool clientFrontAnyPause(void);

#ifdef __cplusplus
}
#endif

#endif /* CLIENT_FRONTEND_PAUSE_H */
