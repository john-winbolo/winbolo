/*
 * The player's pause control (src/client_frontend/client_frontend_pause_control.c):
 * whether the pause key, the Pause Game menu item and the note's Resume
 * button are hidden, greyed or enabled, whether they pause or resume, and
 * the seconds to wait, for each case of a single player game and of a
 * network game. The network cases are built from CTRL_PAUSE_STATE events
 * applied to a ClientSim, as the client is told them.
 */

#include <stdint.h>
#include <string.h>

#include "global.h"
#include "client_sim.h"
#include "client_sim_control.h"           /* clientSimApplyControl */
#include "client_sim_internal.h"          /* the running flag, the seat, the
                                             spectator flag and the arrival
                                             time of the pause event */
#include "control_event.h"
#include "pause_state.h"
#include "client_frontend_pause_control.h"
#include "test_harness.h"

/* Slot 1 is this player; slot 2 is another player. */
#define CPC_ME    1
#define CPC_OTHER 2

/* One CTRL_PAUSE_STATE as the server sends it: Pauses per player 2, this
 * player with myLeft pauses left and the other player with 2. Returns the
 * time it arrived, which the counted-down times start from. */
static uint64_t cpcApply(ClientSim *cs, uint8_t flags, uint8_t reason,
                         uint8_t who, uint16_t timeLeftSec,
                         uint8_t countdownSec, uint8_t cooldownSec,
                         uint8_t perPlayer, uint8_t myLeft) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PAUSE_STATE;
    evt.u.pauseState.flags              = flags;
    evt.u.pauseState.reason             = reason;
    evt.u.pauseState.who                = who;
    evt.u.pauseState.timeLeftSec        = timeLeftSec;
    evt.u.pauseState.countdownSec       = countdownSec;
    evt.u.pauseState.cooldownSec        = cooldownSec;
    evt.u.pauseState.pausesPerPlayer    = perPlayer;
    evt.u.pauseState.pausesLeft[CPC_ME]    = perPlayer > 0 ? myLeft : 0;
    evt.u.pauseState.pausesLeft[CPC_OTHER] = perPlayer;
    clientSimApplyControl(cs, &evt);
    return cs->serverPauseArrivedMs;
}

/* A network game under way with this player's tank in it. */
static void cpcNetworkGame(ClientSim *cs) {
    cs->running     = true;
    cs->isSpectator = false;
    cs->myPlayerNum = CPC_ME;
    clientSimSetIsSinglePlayer(cs, false);
    clientSimSetNetStatus(cs, netRunning);
    clientSimSetGmeStartDelay(cs, 0);
}

int run_client_pause_control_states(void) {
    ClientSim *cs = clientSimAlloc();
    ClientPauseControl c;
    uint64_t t;
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);

    /* A single player game: its own pause, whatever the client sim holds. */
    c = clientFrontPauseControl(cs, 0, true, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_ENABLED && !c.resume && !c.network);
    c = clientFrontPauseControl(cs, 0, true, true);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_ENABLED && c.resume && !c.network);
    c = clientFrontPauseControl(NULL, 0, true, true);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_ENABLED && c.resume && !c.network);

    /* No ClientSim, or a server that never sent the event: hidden. */
    c = clientFrontPauseControl(NULL, 0, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_HIDDEN);
    cpcNetworkGame(cs);
    c = clientFrontPauseControl(cs, 0, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_HIDDEN,
                  "a server that sent no pause state showed the control");

    /* The setting at none: hidden. */
    t = cpcApply(cs, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE, 0, 0, 0, 0, 0);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_HIDDEN,
                  "Pauses per player none showed the control");

    /* Setting 2, two pauses left: enabled, Pause Game, the count given. */
    t = cpcApply(cs, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE, 0, 0, 0, 2, 2);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_ENABLED && !c.resume &&
                      c.network && c.pausesLeft == 2 && c.waitSec == 0,
                  "two left: state %d resume %d network %d left %u wait %u",
                  (int)c.state, (int)c.resume, (int)c.network,
                  (unsigned)c.pausesLeft, (unsigned)c.waitSec);

    /* A single player game where pausing is not allowed (its start delay,
     * say): hidden, not a network control, whatever the event said. */
    clientSimSetIsSinglePlayer(cs, true);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_HIDDEN,
                  "a single player game it may not pause showed the control");
    clientSimSetIsSinglePlayer(cs, false);

    /* The game not under way: in the start delay, not running, not net
     * running, a spectator: hidden. */
    clientSimSetGmeStartDelay(cs, 5);
    UT_ASSERT(clientFrontPauseControl(cs, t, false, false).state ==
              CLIENT_PAUSE_CONTROL_HIDDEN);
    clientSimSetGmeStartDelay(cs, 0);
    cs->running = false;
    UT_ASSERT(clientFrontPauseControl(cs, t, false, false).state ==
              CLIENT_PAUSE_CONTROL_HIDDEN);
    cs->running = true;
    clientSimSetNetStatus(cs, netFailed);
    UT_ASSERT(clientFrontPauseControl(cs, t, false, false).state ==
              CLIENT_PAUSE_CONTROL_HIDDEN);
    clientSimSetNetStatus(cs, netRunning);
    cs->isSpectator = true;
    UT_ASSERT_MSG(clientFrontPauseControl(cs, t, false, false).state ==
                      CLIENT_PAUSE_CONTROL_HIDDEN,
                  "a spectator showed the control");
    cs->isSpectator = false;

    /* No pauses left: greyed, no time to wait. */
    t = cpcApply(cs, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE, 0, 0, 0, 2, 0);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && !c.resume &&
                      c.waitSec == 0 && c.pausesLeft == 0,
                  "none left: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);

    /* The cooldown: greyed with its seconds, counting down, then enabled. */
    t = cpcApply(cs, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE, 0, 0,
                 SIM_TIMEOUT_COOLDOWN_SECONDS, 2, 1);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && !c.resume &&
                      c.waitSec == SIM_TIMEOUT_COOLDOWN_SECONDS,
                  "cooldown: state %d wait %u", (int)c.state, (unsigned)c.waitSec);
    c = clientFrontPauseControl(cs, t + 20000, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.waitSec == 40);
    c = clientFrontPauseControl(cs, t + 59001, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.waitSec == 1);
    c = clientFrontPauseControl(cs, t + 60000, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_ENABLED && !c.resume &&
                      c.pausesLeft == 1 && c.waitSec == 0,
                  "after the cooldown: state %d left %u",
                  (int)c.state, (unsigned)c.pausesLeft);

    /* The server console's pause, and the wait for a human player: greyed
     * Pause Game. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, 0, 0, 0, 2, 2);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && !c.resume &&
                      c.waitSec == 0,
                  "console pause: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                 SIM_PAUSE_WHO_NONE, 0, 0, 0, 2, 2);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_DISABLED && !c.resume);
    /* The AI players alone paused: the game is not, so Pause Game. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, 0, 0, 0, 2, 2);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_ENABLED && !c.resume);

    /* This player's own pause: Resume Game, enabled at once. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_PLAYER, CPC_ME,
                 SIM_TIMEOUT_MAX_SECONDS, 0, 0, 2, 1);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_ENABLED && c.resume &&
                      c.network && c.waitSec == 0,
                  "own pause: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);

    /* Another player's pause: greyed with the wait until 30 seconds have
     * run, then enabled. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_PLAYER, CPC_OTHER,
                 SIM_TIMEOUT_MAX_SECONDS, 0, 0, 2, 2);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.resume &&
                      c.waitSec == SIM_TIMEOUT_OTHERS_RESUME_SECONDS,
                  "another's pause at once: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);
    c = clientFrontPauseControl(cs, t + 29001, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.waitSec == 1);
    c = clientFrontPauseControl(cs, t + 30000, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_ENABLED && c.resume &&
                      c.waitSec == 0,
                  "another's pause after 30 s: state %d wait %u",
                  (int)c.state, (unsigned)c.waitSec);

    /* A player's pause whose time this client has counted down to 0 before
     * the server's countdown event arrives: still Resume Game, greyed, for
     * the pauser and for another player alike, never Pause Game. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_PLAYER, CPC_ME,
                 5, 0, 0, 2, 1);
    c = clientFrontPauseControl(cs, t + 5000, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.resume &&
                      c.network && c.waitSec == 0,
                  "own pause at 0 s: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_PLAYER, CPC_OTHER,
                 5, 0, 0, 2, 2);
    c = clientFrontPauseControl(cs, t + 9000, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.resume &&
                      c.waitSec == 0,
                  "another's pause at 0 s: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);

    /* The countdown: Resume Game, greyed, no time to wait. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_PLAYER, CPC_ME, 0,
                 SIM_TIMEOUT_COUNTDOWN_SECONDS, 0, 2, 1);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.resume &&
                      c.waitSec == 0,
                  "countdown: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);

    /* The console's pause named with this player's own pause under it: the
     * event does not say who paused, so it is treated as another player's
     * pause. */
    t = cpcApply(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, SIM_TIMEOUT_MAX_SECONDS - 10, 0, 0, 2, 1);
    c = clientFrontPauseControl(cs, t, false, false);
    UT_ASSERT_MSG(c.state == CLIENT_PAUSE_CONTROL_DISABLED && c.resume &&
                      c.waitSec == SIM_TIMEOUT_OTHERS_RESUME_SECONDS - 10,
                  "console and player pause: state %d resume %d wait %u",
                  (int)c.state, (int)c.resume, (unsigned)c.waitSec);
    c = clientFrontPauseControl(cs, t + 20000, false, false);
    UT_ASSERT(c.state == CLIENT_PAUSE_CONTROL_ENABLED && c.resume);

    clientSimDestroy(cs);
    return 0;
}
