/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The state of the player's pause control. It reads only the client sim's
 * accessors, so this file compiles on every build and links into the unit
 * tests; the drawing and the action are the caller's (sdl3imgui.cpp). */
#include "client_frontend_pause_control.h"

#include <string.h>

#include "pause_state.h"

/* Whether a network game is under way and this player has a tank in it: the
   same tests userPauseAllowed in sdl3imgui.cpp makes for a single player
   game, less the single player one. clientSimGetNetStatus takes a non-const
   ClientSim but only reads it. */
static bool networkGameUnderWay(const ClientSim *cs) {
  return !clientSimIsSinglePlayer(cs) && !clientSimIsSpectator(cs) &&
         clientSimIsRunning(cs) &&
         clientSimGetNetStatus((ClientSim *)cs) == netRunning &&
         clientSimGetGmeStartDelay(cs) == 0;
}

ClientPauseControl clientFrontPauseControl(const ClientSim *cs, uint64_t nowMs,
                                           bool soloAllowed, bool soloPaused) {
  ClientPauseControl c;
  memset(&c, 0, sizeof(c));
  c.state = CLIENT_PAUSE_CONTROL_HIDDEN;

  /* A single player game: its own pause, as it has always been. */
  if (soloAllowed) {
    c.state  = CLIENT_PAUSE_CONTROL_ENABLED;
    c.resume = soloPaused;
    return c;
  }

  /* A network game: only where the server has said players may pause. A
     server that never sent CTRL_PAUSE_STATE reads 0 here, so its players
     never send the command. */
  if (cs == NULL || !networkGameUnderWay(cs) ||
      clientSimGetServerPausesPerPlayer(cs) == 0) {
    return c;
  }
  c.network = true;

  /* Nothing holds the game: a pause, unless the cooldown runs or this player
     has used every pause. */
  if ((clientSimGetServerPauseFlags(cs) & SIM_PAUSE_FLAG_GAME) == 0) {
    uint32_t cooldown = clientSimGetServerPauseCooldown(cs, nowMs);
    c.pausesLeft = clientSimGetMyPausesLeft(cs);
    if (cooldown > 0) {
      c.state   = CLIENT_PAUSE_CONTROL_DISABLED;
      c.waitSec = cooldown;
    } else if (c.pausesLeft == 0) {
      c.state = CLIENT_PAUSE_CONTROL_DISABLED;
    } else {
      c.state = CLIENT_PAUSE_CONTROL_ENABLED;
    }
    return c;
  }

  /* No time left and no countdown. With any reason but a player's pause, the
     game is paused with no player's pause in it: the server console's pause,
     or the wait for a human player, and a player cannot end either. With a
     player's pause named, this client has counted the pause's time down to 0
     and the server's countdown event has not arrived yet: the pause is about
     to end, so the control reads Resume Game, greyed, as it does in the
     countdown, and not Pause Game. */
  if (clientSimGetServerPauseSecondsLeft(cs, nowMs) == 0 &&
      clientSimGetServerPauseCountdown(cs, nowMs) == 0) {
    c.state  = CLIENT_PAUSE_CONTROL_DISABLED;
    c.resume = clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_PLAYER;
    return c;
  }

  c.resume = true;

  /* The countdown before play starts again: already resuming. */
  if (clientSimGetServerPauseCountdown(cs, nowMs) > 0) {
    c.state = CLIENT_PAUSE_CONTROL_DISABLED;
    return c;
  }

  /* A player's pause. Its pauser may resume at any time. Anybody else waits
     until it has run SIM_TIMEOUT_OTHERS_RESUME_SECONDS; so does everybody
     while the console's pause is named with it, since the event then does
     not say who paused. */
  if (clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_PLAYER &&
      clientSimGetServerPauseWho(cs) == clientSimGetMyPlayerNum(cs)) {
    c.state = CLIENT_PAUSE_CONTROL_ENABLED;
    return c;
  }
  c.waitSec = clientSimGetServerPauseOthersResumeIn(cs, nowMs);
  c.state   = (c.waitSec > 0) ? CLIENT_PAUSE_CONTROL_DISABLED
                              : CLIENT_PAUSE_CONTROL_ENABLED;
  return c;
}
