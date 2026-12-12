/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CLIENT_FRONTEND_PAUSE_CONTROL_H
#define CLIENT_FRONTEND_PAUSE_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "client_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What the player's pause control does this frame: the pause key, the Pause
 * Game / Resume Game menu item in both menu bars, its shortcut, and the
 * Resume button of the pause note all read it, so they cannot disagree. It
 * has no display or sound dependency, so every client build compiles it and
 * the unit tests link it. */
typedef enum {
    CLIENT_PAUSE_CONTROL_HIDDEN = 0,  /* no item, key and shortcut do nothing */
    CLIENT_PAUSE_CONTROL_DISABLED,    /* item shown greyed, key and shortcut do nothing */
    CLIENT_PAUSE_CONTROL_ENABLED
} ClientPauseControlState;

typedef struct {
    ClientPauseControlState state;
    bool     resume;       /* the label and action: false = Pause Game, true = Resume Game */
    bool     network;      /* true: the action sends the player's pause command; false: the single player pause */
    uint32_t waitSec;      /* DISABLED only: seconds until it becomes enabled (the cooldown, or the wait before another player may resume); 0 when no time applies */
    uint8_t  pausesLeft;   /* network, not paused: this player's pauses left */
} ClientPauseControl;

/* The control for this frame. soloAllowed and soloPaused are the single
 * player answers the caller already has: whether the player may pause this
 * single player game, and whether their own pause of it is on. A single
 * player game gets its own pause, enabled. A network game gets the server's
 * player pause, only when the server allows players to pause
 * (CTRL_PAUSE_STATE with Pauses per player above none), the game is under
 * way and this player has a tank; it is greyed during the cooldown, with no
 * pauses left, during a pause of the server's own, during the countdown,
 * and while another player's pause is too young for this player to resume.
 * nowMs is SDL_GetTicks() now. */
ClientPauseControl clientFrontPauseControl(const ClientSim *cs, uint64_t nowMs,
                                           bool soloAllowed, bool soloPaused);

#ifdef __cplusplus
}
#endif

#endif /* CLIENT_FRONTEND_PAUSE_CONTROL_H */
