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
 *Name:          Client Simulation
 *Filename:      client_sim.c
 *Author:        John Morrison
 *Purpose:
 *  ClientSim lifecycle API and tick functions.
 *  Moved from screen.c as part of the client/server
 *  simulation separation.
 *********************************************************/

#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <SDL3/SDL.h>
#include "client_sim.h"
#include "client_command.h"   /* ViewStateKind — the viewport's view kinds */
#include "client_sim_internal.h"
#include "brain_list.h"          /* brainDocsDecompress */
#include "server_sim.h"        /* serverSimGetGameSim — the bound server's own
                                * alliance matrix, which a hosted bot's inbox
                                * filter reads instead of its local copy */
#include "spectator_drain.h"   /* dep-free seam: logviewer host drains capture */
#include "spectator_replay.h"          /* extract a seed's control-snapshot slice */
#include "transport_control_codec.h"   /* decode the snapshot's lobby-settings event */
#include "client_net.h"   /* clientSimNetSendChat — default chatSendFunc body */
#include "client_snapshot.h"
#include "client_state.h"
#include "client_ui_events.h"
#include "global.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "tank.h"
#include "shells.h"
#include "rubble.h"
#include "explosions.h"
#include "sounddist.h"   /* clientSoundDistLocal, for the early own shell blast */
#include "../common/wb_log.h"  /* WB_LOG_INFO, the early blast round counts */
#include "messages.h"
#include <SDL3/SDL.h>
#include "grass.h"
#include "swamp.h"
#include "lgm.h"
#include "floodfill.h"
#include "minesexp.h"
#include "treegrow.h"
#include "mines.h"
#include "labels.h"
#include "players.h"
#include "screen_prepare.h"  /* screenTanksPrepare, screenLgmPrepare */
#include "tankexp.h"
#include "log.h"
#include "screenbrainmap.h"
#include "overview_map.h"
#include "util.h"
#include "netpacks.h"
#include "transport.h"
#include "transport_udp.h"
#include "../gui/lang.h"
#include "../gui/dnsLookups.h"
#include "../gui/clientmutex.h"
#include "../gui/dialogAlliance.h"
#include "../winbolonet/winbolonet_core.h"
#include "../common/mp_diag_log.h"
#include "frontend.h"

/* Forward declarations */
static void clientSimAddPredictedShellAt(ClientSim *cs, WORLD wx, WORLD wy, TURNTYPE angle, tank *tk, uint32_t fireTick);

/* GameSim callback wrappers for the client side */
static void csCallbackMessageAdd(void *ctx, messageType msgType,
                                 langid topId, langid bodyId,
                                 const MessageArgs *args) {
  ClientSim *cs = (ClientSim *)ctx;
  /* Render at receive time using the client's currently-loaded language.
   * langGetTextFmt returns a pointer into a small thread-local ring of
   * buffers, so copy the result before any further langGet* call could
   * recycle the slot. The message log copies the strings character by
   * character in messageAddItem, so once clientMessageAdd returns the
   * stack buffers are safe to drop. Switching language mid-game does
   * not retranslate prior log entries — that's by design. */
  char topBuf[FILENAME_MAX];
  char bodyBuf[FILENAME_MAX];
  const char *topRendered = langGetText(topId);
  const char *bodyRendered = langGetTextFmt(bodyId, args);
  topBuf[0] = '\0';
  bodyBuf[0] = '\0';
  if (topRendered) {
    strncpy(topBuf, topRendered, sizeof(topBuf) - 1);
    topBuf[sizeof(topBuf) - 1] = '\0';
  }
  if (bodyRendered) {
    strncpy(bodyBuf, bodyRendered, sizeof(bodyBuf) - 1);
    bodyBuf[sizeof(bodyBuf) - 1] = '\0';
  }
  clientMessageAdd(&cs->messages, msgType, topBuf, bodyBuf);
}

static void csCallbackSoundDist(void *ctx, sndEffects value, BYTE mx, BYTE my) {
  ClientSim *cs = (ClientSim *)ctx;
  if (cs->sim.isPredicting) return;
  clientSoundDistLocal(&cs->sim, value, mx, my);
}

static void csCallbackCenterTank(void *ctx) {
  ClientSim *cs = (ClientSim *)ctx;
  clientSimTankView(cs);
}

static void csCallbackSoundDistShoot(void *ctx, BYTE mx, BYTE my, BYTE owner) {
  /* no-op — client plays shootSelf via prediction; other players' shoots arrive via EVENT_SOUND_SHOOT */
}

static void csCallbackSoundDistTankHit(void *ctx, BYTE mx, BYTE my, BYTE hitPlayer) {
  /* no-op — client receives tank hit sounds via EVENT_SOUND_TANK_HIT from server */
}

static void csCallbackTankKill(void *ctx, BYTE killer, BYTE killed, BYTE deathCause, BYTE carriedPills) {
  (void)deathCause; (void)carriedPills;
  /* no-op — client receives kills via EVENT_TANK_KILLED from server */
}

static void csCallbackConsoleMessage(void *ctx, char *msg) {
  /* no-op on the client */
}

static void csCallbackMineVisible(void *ctx, BYTE mx, BYTE my, BYTE sourcePlayer) {
  /* no-op — client receives mine visibility via EVENT_MINE_VISIBLE from server */
}

/* Brain state is in struct ClientSim (client_sim_internal.h). */

/* Forward declaration — definition lives further down with the other
 * chatSendFunc helpers. clientSimCreate references this as the default
 * value for cs->chatSendFunc. */
void clientSimDefaultChatSend(ClientSim *cs, BYTE fromPlayer, BYTE destPlayer,
                              const char *message);

/*********************************************************
 *NAME:          clientSimAlloc
 *PURPOSE:
 *  Heap-allocates a zero-initialised ClientSim. Pairs with
 *  clientSimDestroy, which frees the returned pointer.
 *********************************************************/
ClientSim *clientSimAlloc(void) {
  ClientSim *cs = (ClientSim *)calloc(1, sizeof(ClientSim));
  if (cs != NULL) {
    /* SubscriberHandle's canonical "none" sentinel is -1, not the
     * calloc'd 0 (which encodes a real slot/gen). Patch it here so
     * subsequent disconnect / destroy paths can distinguish
     * "never registered" from "registered, handle == 0". */
    cs->autoSubHandle = SUBSCRIBER_HANDLE_INVALID;
  }
  return cs;
}

/*********************************************************
 *NAME:          clientSimCreate
 *PURPOSE:
 *  Initializes a ClientSim struct with all simulation state.
 *  This is the simulation-only initialization; rendering
 *  setup is handled separately by viewportInit().
 *
 *  Game settings (game type, hidden mines, start delay,
 *  length) install via clientSimSet{GameType,HiddenMines,
 *  GmeStartDelay,GmeLength} — the UDP transport applies
 *  them at JOIN_ACCEPT, and the local path inherits them
 *  from the bound ServerSim.
 *
 *ARGUMENTS:
 *  cs - Pointer to the ClientSim to initialize
 *********************************************************/
bool clientSimCreate(ClientSim *cs) {
  /* Preserve transport / subscriber / brain-list / observer /
   * server-endpoint / LAN-only state across the memset. Fresh
   * clientSimAlloc + clientSimCreate callers have zeroed
   * fields anyway, so save/restore is a no-op there.
   *
   * lobbyBrainList: server delivers it once at subscribe time
   * and never re-broadcasts after a round.
   *
   * controlObserverCb/Ctx: external test-harness lifetime,
   * independent of map reloads.
   *
   * serverAddr / serverPort / isLanOnly: connection-lifetime
   * state — set once at join, never re-published. */
  Transport savedTransport = cs->transport;
  bool savedHasTransport   = cs->hasTransport;
  bool savedIsUdpTransport = cs->isUdpTransport;
  bool savedTransportTicksServer = cs->transportTicksServer;
  struct ServerSim *savedBoundServerSim = cs->boundServerSim;
  const ClientSimBrainRelay *savedBrainRelay = cs->brainRelay;
  SubscriberHandle savedAutoSubHandle = cs->autoSubHandle;
  BrainList savedBrainList = cs->lobbyBrainList;
  /* The per-brain lobby texts arrive with that list and are never resent,
   * so they have to survive the memset for the same reason it does. */
  struct ClientBrainTexts *savedBrainTexts = cs->lobbyBrainTexts;
  ControlObserverCb savedObserverCb  = cs->controlObserverCb;
  void             *savedObserverCtx = cs->controlObserverCtx;
  ControlObserverCb savedTransportObserverCb  = cs->transportObserverCb;
  void             *savedTransportObserverCtx = cs->transportObserverCtx;
  BoloAddr       savedServerAddr     = cs->serverAddr;
  unsigned short savedServerPort     = cs->serverPort;
  bool           savedIsLanOnly      = cs->isLanOnly;
  memset(cs, 0, sizeof(*cs));
  cs->transport          = savedTransport;
  cs->hasTransport       = savedHasTransport;
  cs->isUdpTransport     = savedIsUdpTransport;
  cs->transportTicksServer = savedTransportTicksServer;
  cs->boundServerSim     = savedBoundServerSim;
  cs->brainRelay         = savedBrainRelay;
  cs->autoSubHandle      = savedAutoSubHandle;
  cs->lobbyBrainList     = savedBrainList;
  cs->lobbyBrainTexts    = savedBrainTexts;
  cs->controlObserverCb  = savedObserverCb;
  cs->controlObserverCtx = savedObserverCtx;
  cs->transportObserverCb  = savedTransportObserverCb;
  cs->transportObserverCtx = savedTransportObserverCtx;
  cs->serverAddr         = savedServerAddr;
  cs->serverPort         = savedServerPort;
  cs->isLanOnly          = savedIsLanOnly;
  cs->pendingAllianceRequestFrom = 0xFF;
  /* No cap until the server says one; the zero would read as a server that
   * runs no bots. */
  cs->lobbyHostBotCapacity = -1;
  /* The classic gameplay numbers. A zeroed table would make every rule 0, so
   * this runs before anything can read one. */
  simRulesClassic(&cs->sim.rules);
  /* No view state reported yet — the first display tick of the session sends
   * one. The memset above would otherwise read as "tank view already sent". */
  cs->lastSentViewKind = 0xFF;
  cs->lastSentViewTarget = 0xFF;
  /* Default chat-send callback: route outbound chat through this cs's
   * own transport. Bots, SP host humans, and UDP-connected humans all
   * use the same path out of the box. Frontends that want different
   * behavior override via clientSimSetChatSendFunc. The other 5 send
   * callbacks (name change, alliance, vote, etc.) stay NULL —
   * client_net.h's wrappers for those still UDP-gate, so a local-
   * transport client can't use them yet. */
  cs->chatSendFunc = clientSimDefaultChatSend;
  cs->myPlayerNum = 0;
  cs->sim.viewPlayer = 0;
  /* Default to "joins accepted" so the UI renders a checked "Now"
   * box on the very first frame, before the server's first
   * CTRL_LOBBY_SETTINGS broadcast lands and overwrites this. */
  cs->lobbyAllowNewPlayers = true;

  /* Sentinel value for "no batch start assigned" — clients never run the
   * batch placement, but startsGetStart still checks the slot when bots /
   * single-player tankCreate runs, so leave them all unset. */
  for (int i = 0; i < MAX_TANKS; i++) {
    cs->sim.pendingStartIdx[i] = MAX_STARTS;
    cs->sim.scenarioStartIdx[i] = MAX_STARTS;
    /* No spawn has named a loadout, so every seat asks the policy. */
    cs->sim.scenarioSpawnLoadout[i] = 0;
  }

  /* A client is never handed a lobby template; the game a scenario declared
     reaches it on the settings tail instead. Until a settings event lands
     this is 0, and a scripted round resolves as gameStrictTournament through
     the same code the server runs. */
  cs->sim.scenarioBaseGame = (gameType)0;

  /* Initialize GameSim identity and callbacks */
  cs->sim.isServer = false;
  cs->sim.isLocalTransport = true;
  cs->sim.callbacks.messageAdd = csCallbackMessageAdd;
  cs->sim.callbacks.soundDist = csCallbackSoundDist;
  cs->sim.callbacks.soundDistShoot = csCallbackSoundDistShoot;
  cs->sim.callbacks.soundDistTankHit = csCallbackSoundDistTankHit;
  cs->sim.callbacks.tankKill = csCallbackTankKill;
  cs->sim.callbacks.centerTank = csCallbackCenterTank;
  cs->sim.callbacks.consoleMessage = csCallbackConsoleMessage;
  cs->sim.callbacks.mineVisible = csCallbackMineVisible;
  cs->sim.callbacks.explosion = NULL;
  cs->sim.callbacks.tkExplosion = NULL;
  cs->sim.callbacks.recordDamage = NULL;
  cs->sim.callbacks.recordPlayerAction = NULL;
  cs->sim.callbacks.recordPillPickup = NULL;
  cs->sim.callbacks.baseOwnerChanged = NULL;
  cs->sim.callbacks.pillOwnerChanged = NULL;
  cs->sim.callbacks.lgmDied = NULL;
  cs->sim.callbacks.tankSpawned = NULL;
  cs->sim.callbacks.lgmLanded = NULL;
  cs->sim.callbacks.pillPlaced = NULL;
  cs->sim.callbacks.pillKilled = NULL;
  cs->sim.callbacks.built = NULL;
  cs->sim.callbacks.mineLaid = NULL;
  cs->sim.callbacks.mineExploded = NULL;
  cs->sim.callbacks.ctx = cs;

  cs->currentBuildSelect = BsTrees;
  cs->labelOwnTank = TRUE;
  cs->labelMessage = lblShort;
  cs->labelTankLabel = lblShort;

  minesCreate(&cs->sim.mns, false);
  gameTypeSet(&cs->sim.game, 0);
  mapCreate(&cs->sim.mp);
  startsCreate(&cs->sim.ss);
  basesCreate(&cs->sim.bs);
  playersCreate(&cs->sim.plyrs, FALSE);
  cs->sim.shs = shellsCreate();
  cs->serverShellCount = 0;
  cs->projectedShellCount = 0;
  cs->projectionPingMs = 0;
  cs->brainPingMs = 0;
  cs->inputTickOffset = 0;
  memset(cs->displayPing, 0, sizeof(cs->displayPing));
  explosionsCreate(&cs->sim.expl);
  rubbleCreate(&cs->sim.rbl);
  buildingCreate(&cs->sim.blds);
  messageCreate(&cs->messages);
  scrollCreate(&cs->scroll);
  grassCreate(&cs->sim.grs);
  swampCreate(&cs->sim.swp);
  MY_LGM(cs) = lgmCreate(cs->myPlayerNum);
  floodCreate(&cs->sim.ff);
  tkExplosionCreate(&cs->sim.tankExplosions);
  minesExpCreate(&cs->sim.minesExplosions);
  treeGrowCreate(&cs->sim);
  /* Init base timers (was in basesCreate, now lives in GameSim) */
  {
    int i;
    for (i = 0; i < MAX_TANKS; i++) {
      cs->sim.baseTimer[i] = BASE_TIMER_OFF;
    }
    cs->sim.baseTimer[cs->myPlayerNum] = cs->sim.rules.base_regen_ticks;
  }
  pillsCreate(&cs->sim.pb);
  screenBrainMapCreate(cs);
  /* Not covered by the memset above: an unseen square is 0xFF, not 0. */
  overviewMapReset(&cs->overview);
  
  /* Initialize brain state (now per-instance in the struct).
   * memset above already zeroed the scalar fields. */
  cs->brainBuildInfo = (BuildInfo*) malloc(sizeof(BuildInfo));
  if (cs->brainBuildInfo != NULL) {
    cs->brainBuildInfo->action = 0;
  }

  clientStateCreate(&cs->clientState);
  interpCreate(&cs->interpCtx, 0);

  cs->sim.inStartFind = TRUE;
  cs->running = TRUE;

  /* Network state defaults (memset already zeroed pointers) */
  cs->networkGameType = netNone;
  cs->netStat = netRunning;

  /* Visibility rules, until the server's own arrive with the lobby settings.
   * The three an unconfigured server starts on (serverSimInit in
   * server_sim.c): a pillbox only while the player is watching it, bases and
   * allied tanks not at all. Keeping the two in step means a display tick
   * before the settings land draws what the server is actually sending,
   * rather than a block round every allied tank the server sends nothing
   * about. The memset above would leave every category on viewPolicyAlways,
   * which is why all three are written out.
   *
   * cs->overviewWindow and cs->lineOfSight, a few fields up, are deliberately
   * NOT seeded from serverSimInit the same way — they ride the memset, which
   * is overviewWindowExpanded / lineOfSightOff. That is the wire default, not
   * the server's starting value: clientSimApplyControl writes Expanded for a
   * byte that is absent or out of range, so a peer whose payload predates the
   * fields has to read back Expanded, and client_sim.h documents exactly that.
   * Seeding Classic here would make a pre-fields payload visibly jump
   * Classic -> Expanded. The view policies have no such wire default to fall
   * back on — viewPolicyAlways is 0 only by historical accident — which is
   * why they, and only they, are seeded from the server.
   *
   * In the terms view_policy.h sets out: the three below are meaning A,
   * the two above are meaning B. */
  cs->viewPolicy[viewCategoryPill] = VIEW_POLICY_STOCK_PILL;
  cs->viewPolicy[viewCategoryBase] = VIEW_POLICY_STOCK_BASE;
  cs->viewPolicy[viewCategoryAlly] = VIEW_POLICY_STOCK_ALLY;

  /* Lobby state defaults (memset already zeroed, but be explicit) */
  memset(cs->lobbySlots, 0, sizeof(cs->lobbySlots));
  cs->voiceTalkingMap = 0;
  cs->scnVoiceEveryone = false;
  cs->voiceEveryoneInRound = false;
  cs->countdownSeconds = 0;
  cs->mapDownloadComplete = false;
  cs->inLobby = false;
  cs->lobbyAvailable = false;

  /* 0 is a valid brain-catalogue index, so the bulk memset above can't
   * be the "no brain assigned" marker — use 0xFF, matching the sentinel
   * the server uses for botBrainIdx[]. */
  memset(cs->lobbyBotBrainIdx, 0xFF, sizeof(cs->lobbyBotBrainIdx));

  return true;
}

void clientSimSetPlayerNum(ClientSim *cs, BYTE playerNum) {
    BYTE prevPlayerNum = cs->myPlayerNum;

    cs->myPlayerNum = playerNum;
    cs->sim.viewPlayer = playerNum;
    /* The client owns exactly one tank and one lgm — its own — and both sit
     * at the slot index, so changing slot has to carry them across. Take the
     * source from the slot they are actually in rather than from 0: only the
     * first assignment finds them at 0, where clientSimCreate pre-allocated
     * them. A second assignment (a mid-lobby PACKET_LOBBY_MAP_CHANGE sends
     * the joiner through JOIN_REQUEST -> JOIN_ACCEPT again, and the server
     * may hand back a different slot) then copied the already-NULL slot 0
     * over the live pointers and dropped the only reference to both. */
    if (playerNum != prevPlayerNum) {
        cs->sim.tanks[playerNum] = cs->sim.tanks[prevPlayerNum];
        cs->sim.tanks[prevPlayerNum] = NULL;
        cs->sim.lgmen[playerNum] = cs->sim.lgmen[prevPlayerNum];
        cs->sim.lgmen[prevPlayerNum] = NULL;
        lgmSetPlayerNum(&cs->sim.lgmen[playerNum], playerNum);
    }
    if (playerNum != 0) {
        cs->sim.baseTimer[playerNum] = cs->sim.rules.base_regen_ticks;
    }
}

void clientSimSetupSelf(ClientSim *cs, BYTE playerNum,
                        const char *playerName,
                        uint8_t clientType, uint8_t clientFlags) {
    if (MY_TANK(cs) != NULL) {
        tankDestroy(&cs->sim, &MY_TANK(cs));
        MY_TANK(cs) = NULL;
    }
    tankCreate(&cs->sim, &MY_TANK(cs));
    /* LGM lifecycle must mirror the tank's. setupSelf runs on first-time
     * slot assignment and again on re-assignment, and both times the slot
     * holds the objects clientSimSetPlayerNum carried over. Destroy before
     * recreating so the re-assignment path frees the pair it was handed
     * instead of leaking it, and so MY_LGM is valid by the time the first
     * per-frame lgmGetStatus runs after game start. */
    if (MY_LGM(cs) != NULL) {
        lgmDestroy(&MY_LGM(cs));
        MY_LGM(cs) = NULL;
    }
    MY_LGM(cs) = lgmCreate(playerNum);
    SDL_assert(MY_TANK(cs) != NULL);
    SDL_assert(MY_LGM(cs)  != NULL);
    playersSetSelf(cs, &cs->sim, &cs->sim.plyrs,
                   (playerNumbers)playerNum,
                   (char *)playerName, TRUE);
    playersSetClientType (&cs->sim.plyrs, playerNum, clientType);
    playersSetClientFlags(&cs->sim.plyrs, playerNum, clientFlags);
}

void clientSimOnAssignedSlot(ClientSim *cs, BYTE playerNum,
                             const char *playerName,
                             uint8_t clientType, uint8_t clientFlags) {
    /* Single entry point for "we just learned our slot."  Both the SP
     * local-transport connect path and the UDP JOIN_ACCEPT handler call
     * here so they cannot drift.  Pre-consolidation, the SP path called
     * setPlayerNum + setupSelf + frontEndApplyLocalTankPrefs by hand,
     * the UDP path called only setPlayerNum — and MY_TANK stayed NULL
     * for the lifetime of every UDP session, crashing every per-frame
     * code path the moment inLobby flipped to false.  Funnel both
     * paths through one function so future maintainers cannot drop a
     * step on one side without breaking it on the other. */
    clientSimSetPlayerNum(cs, playerNum);
    clientSimSetupSelf(cs, playerNum, playerName, clientType, clientFlags);
    /* The player's own tank settings: not for a bot connection of the Bot
     * Host inside the program. */
    if (!cs->noFrontEnd) frontEndApplyLocalTankPrefs(cs);
}

/*********************************************************
 *NAME:          clientSimDestroy
 *PURPOSE:
 *  Cleans up all simulation state in a ClientSim struct and
 *  frees the cs pointer (pairs with clientSimAlloc). Also
 *  frees the viewport buffers (view/mineView) so the caller
 *  doesn't need a separate viewportDestroy call.
 *  Accepts NULL as a no-op.
 *
 *ARGUMENTS:
 *  cs - Pointer to the ClientSim to destroy and free
 *********************************************************/
/* Tears down all owned simulation state on cs but does NOT free cs
 * itself or touch the transport binding. Called from
 * clientSimDestroy, which then frees the pointer. */
static void clientSimDestroyContents(ClientSim *cs) {
  viewportDestroy(&cs->viewport);
  cs->running = FALSE;
  clientStateDestroy(&cs->clientState);
  tankDestroy(&cs->sim, &MY_TANK(cs));
  MY_TANK(cs) = NULL;
  mapDestroy(&cs->sim.mp);
  startsDestroy(&cs->sim.ss);
  basesDestroy(&cs->sim.bs);
  shellsDestroy(&cs->sim.shs);
  cs->serverShellCount = 0;
  cs->projectedShellCount = 0;
  explosionsDestroy(&cs->sim.expl);
  rubbleDestroy(&cs->sim.rbl);
  buildingDestroy(&cs->sim.blds);
  messageDestroy(&cs->messages);
  grassDestroy(&cs->sim.grs);
  floodDestroy(&cs->sim.ff);
  lgmDestroy(&MY_LGM(cs));
  swampDestroy(&cs->sim.swp);
  cs->sim.swp = NULL;
  screenBrainMapDestroy(cs);
  tkExplosionDestroy(&cs->sim.tankExplosions);
  /* clientSimCreate allocates the mine field and only clientSimResetWorld
   * ever paired it with a destroy, so every ClientSim that reached teardown
   * left it behind. Dispose() does not clear the pointer, so null it here as
   * the other teardowns do. */
  minesDestroy(&cs->sim.mns);
  cs->sim.mns = NULL;
  minesExpDestroy(&cs->sim.minesExplosions);
  treeGrowDestroy(&cs->sim);
  pillsDestroy(&cs->sim.pb);
  playersDestroy(&cs->sim.plyrs);

  if (cs->brainBuildInfo != NULL) {
    free(cs->brainBuildInfo);
    cs->brainBuildInfo = NULL;
  }

  clientSimBrainTextsFree(cs);

  /* Free any captured-but-undrained spectator seed/records. */
  clientSimSpectatorFeedClear(cs);

  cs->sim.mp = NULL;
  cs->sim.bs = NULL;
  cs->sim.pb = NULL;
  cs->sim.ss = NULL;
  MY_TANK(cs) = NULL;
  cs->sim.shs = NULL;
  MY_LGM(cs) = NULL;
  cs->sim.plyrs = NULL;

  /* Clear lobby chat buffer */
  cs->lobbyChatHistory[0] = '\0';
  cs->lobbyTeamChatHistory[0] = '\0';
  cs->lobbyHostSlotKnown = false;

  /* Clear network callbacks */
  cs->chatSendFunc = NULL;
  cs->nameChangeSendFunc = NULL;
  cs->allianceRequestFunc = NULL;
  cs->allianceAcceptFunc = NULL;
  cs->allianceLeaveFunc = NULL;
  cs->lockToggleSendFunc = NULL;
}

void clientSimDestroy(ClientSim *cs) {
  if (cs == NULL) return;
  /* Unregister the auto-subscriber BEFORE the transport teardown so
   * boundServerSim is still valid. Callers that skip clientSimDisconnect
   * (gym / headless / wasm) rely on destroy to clean this up too. */
  if (cs->boundServerSim != NULL &&
      cs->autoSubHandle != SUBSCRIBER_HANDLE_INVALID) {
    serverSimUnregisterSubscriber(cs->boundServerSim, cs->autoSubHandle);
    cs->autoSubHandle = SUBSCRIBER_HANDLE_INVALID;
  }
  if (cs->hasTransport) {
    if (cs->isUdpTransport) {
      transportUdpClientDestroy(&cs->transport);
    } else {
      transportLocalDestroy(&cs->transport);
    }
    cs->hasTransport = false;
  }
  cs->boundServerSim = NULL;
  clientSimDestroyContents(cs);
  free(cs);
}

/* True while the server's last CTRL_PAUSE_STATE says the whole game is
 * paused. The server then moves nothing, so the client predicts nothing. */
static bool clientSimServerGamePaused(const ClientSim *cs) {
  return (cs->serverPauseFlags & SIM_PAUSE_FLAG_GAME) != 0;
}

/*********************************************************
 *NAME:          clientSimKeysTick
 *PURPOSE:
 *  Records the input and applies prediction for a keys
 *  tick (tankTurn only). Called BEFORE the server tick.
 *
 *ARGUMENTS:
 *  cs  - Pointer to the ClientSim
 *  pkt - The InputPacket for this tick
 *********************************************************/
void clientSimKeysTick(ClientSim *cs, const InputPacket *pkt) {
  if (!cs->clientState.initialized || !cs->clientState.hasPredictedTank) {
    return;
  }
  clientStateRecordInput(&cs->clientState, pkt);
  if (clientSimServerGamePaused(cs)) {
    /* Recorded but not predicted, for the reason clientSimGameTick gives. */
    return;
  }
  clientStatePredictTick(cs, &cs->clientState, pkt, &MY_TANK(cs), &cs->sim, TRUE, FALSE);
}

/*********************************************************
 *NAME:          clientSimGameTick
 *PURPOSE:
 *  Records the input and applies prediction for a full
 *  game tick (tankUpdate). Called BEFORE the server tick.
 *
 *ARGUMENTS:
 *  cs      - Pointer to the ClientSim
 *  pkt     - The InputPacket for this tick
 *  isBrain - TRUE if a brain is running
 *********************************************************/
void clientSimGameTick(ClientSim *cs, const InputPacket *pkt, bool isBrain) {
  WORLD preX = 0, preY = 0;
  TURNTYPE preAngle = 0;
  bool canFire = false;

  if (!cs->clientState.initialized || !cs->clientState.hasPredictedTank) {
    return;
  }
  if (clientSimServerGamePaused(cs)) {
    /* The server drops this input and counts it as processed, so it is
     * recorded but not predicted: a predicted move would only be pulled
     * back by the next snapshot, again and again while a key is held. */
    clientStateRecordInput(&cs->clientState, pkt);
    return;
  }

  /* Capture pre-movement state for shell prediction. The server fires
   * the shell BEFORE moving the tank inside tankUpdate, so we need the
   * tank's position before clientStatePredictTick moves it.
   * Check reload <= 1 because tankUpdate decrements reload before the
   * fire check — a reload of 1 becomes 0 and allows firing. */
  if ((pkt->actions & INPUT_ACTION_FIRE) && MY_TANK(cs) != NULL) {
    tank *tk = &MY_TANK(cs);
    if (tankGetReloadTime(tk) <= 1 &&
        tankGetShells(tk) > 0 &&
        !tankIsDestroyed(tk)) {
      tankGetWorld(tk, &preX, &preY);
      preAngle = tankGetAngle(tk);
      canFire = true;
    }
  }

  clientStateRecordInput(&cs->clientState, pkt);
  /* The tick being simulated, for base-death prediction: the movement below
   * resolves a predicted-dead base against it, and the shell advance stamps
   * it onto any base its hit is about to kill. Cleared once the tick is done
   * so nothing outside prediction sees a stale value. */
  cs->sim.replayTick = pkt->tick;
  clientStatePredictTick(cs, &cs->clientState, pkt, &MY_TANK(cs), &cs->sim, FALSE, isBrain);

  /* Create predicted shell using pre-movement position to match server */
  if (canFire) {
    if (!isBrain) {
      frontEndPlaySound(cs, shootSelf);
    }
    clientSimAddPredictedShellAt(cs, preX, preY, preAngle, &MY_TANK(cs), pkt->tick);
    /* Update predicted tank state to match what the server will do */
    tankSetReload(&MY_TANK(cs), tankReloadTicks(&cs->sim, MY_TANK(cs)));
    tankSetShells(&cs->sim, &MY_TANK(cs), tankGetShells(&MY_TANK(cs)) - 1);
  }

  /* Advance existing predicted shells */
  clientSimAdvancePredictedShells(cs);
  cs->sim.replayTick = 0;

  /* Advance render-only projected shells (other players', human clients).
   * Empty for bots, so this is a no-op there. */
  clientSimAdvanceProjectedShells(cs);

  /* Roll the reconcile-stats window once per second. pkt->tick is the
   * 100Hz sub-tick counter; >>1 yields the game-tick index, which
   * advances 50/s, so 50 game ticks is one second. The completed window
   * is copied into the *Last fields (read by the Net Info dialog) and
   * logged only when a transport is active. */
  {
    uint32_t gameTick = pkt->tick >> 1;
    if (gameTick - cs->reconWindowStartTick >= 50) {
      cs->reconCountLastSec = cs->reconCountThisWindow;
      cs->reconErrMaxPxLast = cs->reconErrMaxPx;
      cs->reconErrAvgPxLast = (cs->reconCountThisWindow > 0)
                                  ? (cs->reconErrSumPx / cs->reconCountThisWindow)
                                  : 0.0f;
      if (clientSimHasTransport(cs)) {
        float errOffPx =
            sqrtf(cs->errX * cs->errX + cs->errY * cs->errY) / 16.0f;
        mpDiagLog("[cli] netstat recon=%u/s errAvg=%.1fpx errMax=%.1fpx "
                  "renderOff=%.1fpx",
                  cs->reconCountLastSec, cs->reconErrAvgPxLast,
                  cs->reconErrMaxPxLast, errOffPx);
      }
      cs->reconCountThisWindow = 0;
      cs->reconErrSumPx = 0.0f;
      cs->reconErrMaxPx = 0.0f;
      cs->reconWindowStartTick = gameTick;
    }
  }
}

void clientSimSyncFromSnapshot(ClientSim *cs, const SnapshotHeader *hdr,
                               const TankSnapshot *tanks, int tankCount,
                               const ShellSnapshot *shellSnaps, int shellCount,
                               const TkExplosionSnapshot *tkExplSnaps, int tkExplosionCount,
                               const BaseSnapshot *baseSnaps, int baseCount,
                               const PillSnapshot *pillSnaps, int pillCount,
                               const GameEvent *events, int eventCount,
                               BYTE playerNum) {
  clientApplySnapshot(cs, hdr, tanks, tankCount, shellSnaps, shellCount,
                      tkExplSnaps, tkExplosionCount,
                      baseSnaps, baseCount,
                      pillSnaps, pillCount, events, eventCount, playerNum);
}

/* May a line from `fromPlayer`, addressed to `destPlayer`, reach THIS
 * ClientSim's brain inbox?
 *
 * Only a hosted bot is asked. A human's ClientSim keeps every line it is
 * shown, because the inbox is also the "there is a new message" flag its HUD
 * reads, and a human is entitled to read the room.
 *
 * A bot's inbox is not a HUD, it is the bot's orders. The wire already
 * decided what this seat may SEE (the CTRL_CHAT arm's for_me test: a
 * broadcast, a line to my slot, or a line to my team). Of those, the one a
 * bot must not act on is an ENEMY's broadcast — "everyone fall back to base
 * 3" from the other side is not an order, and GoalHunter only survives it
 * because it re-checks the ally mask in Lua. A brain nobody here wrote will
 * not. So a bot keeps its own team's chat and anything aimed at it, and
 * drops the rest.
 *
 * WHICH ALLIANCE TABLE. The SERVER's, whenever this ClientSim is bound to one
 * — which every hosted bot is. It must not be the bot's own client-side copy:
 * a bot built mid-round (a scenario wave, or Add Bot during play) has an EMPTY
 * own row in that copy, because the join replay never fills a client's row for
 * itself, so reading it there would drop an ally's broadcast for exactly the
 * bots a scripted round is made of. The server matrix is the authority and is
 * filled the moment the bot is seated.
 *
 * The question is put the same way round as botManagerDeliverInternalMessage
 * puts it — the SENDER's ally set, asked whether it holds this seat — so the
 * ordinary chat channel and the bots' internal one cannot disagree even if a
 * one-sided alliance is ever recorded.
 *
 * Unbound is the fallback, not the normal case: a ClientSim with no server
 * behind it (a replay, a test fixture built by hand) has only its own table,
 * and reading that is better than dropping every line. */
static bool clientSimChatReachesInbox(ClientSim *cs, BYTE fromPlayer,
                                      BYTE destPlayer) {
  struct ServerSim *bound;
  players          *plrs;
  BYTE              myPN;

  if (!clientSimIsBot(cs)) return TRUE;
  /* Addressed to me or to my team — the CTRL_CHAT filter already proved it
     is mine, and a line somebody aimed at this seat is meant for it. */
  if (destPlayer != CHAT_DEST_BROADCAST) return TRUE;

  myPN = clientSimGetMyPlayerNum(cs);
  if (fromPlayer >= MAX_TANKS || myPN >= MAX_TANKS) return FALSE;
  if (fromPlayer == myPN) return FALSE;

  bound = clientSimGetBoundServerSim(cs);
  plrs  = (bound != NULL) ? &serverSimGetGameSim(bound)->plyrs
                          : &clientSimGetGameSim(cs)->plyrs;
  return (playersGetAlliesBitMap(plrs, fromPlayer) &
          ((PlayerBitMap)1u << myPN)) != 0;
}

void clientSimIncomingMessage(ClientSim *cs, BYTE playerNum, BYTE destPlayer,
                              char *messageStr) {
  char topLine[FILENAME_MAX];

  topLine[0] = '\0';
  playersMakeMessageName(cs, &clientSimGetGameSim(cs)->plyrs, clientSimGetMyPlayerNum(cs), playerNum, topLine);

  if (clientSimIsInLobby(cs) && playerNum < 16) {
    clientSimAppendLobbyChat(cs, clientSimGetLobbySlot(cs, playerNum)->playerName, messageStr);
  } else if (clientSimChatReachesInbox(cs, playerNum, destPlayer)) {
    /* clientMessageAdd draws the line AND pushes it into the brain inbox. A
       bot draws nothing, so for a bot this call is the inbox push and
       nothing else — which is why the test above stands in front of it
       rather than inside the push. */
    clientMessageAdd(clientSimGetMessages(cs), (messageType) (playerNum + PLAYER_MESSAGE_OFFSET), topLine, messageStr);
  }
}

/* Wrap a bradian quantity into [-128, 128) so a correction across the
 * 0/256 boundary reads as the small rotation it is, not ~256. */
static float clientErrWrapBradians(float a) {
  while (a >= 128.0f) a -= 256.0f;
  while (a < -128.0f) a += 256.0f;
  return a;
}

bool clientErrSmoothAccumulate(float *errX, float *errY, float *errAngle,
                               float dX, float dY, float dAngle,
                               float posClamp) {
  float nx = *errX + dX;
  float ny = *errY + dY;
  float na = clientErrWrapBradians(*errAngle + dAngle);

  if (fabsf(nx) > posClamp ||
      fabsf(ny) > posClamp ||
      fabsf(na) > CLIENT_ERR_ANGLE_CLAMP) {
    *errX = 0.0f;
    *errY = 0.0f;
    *errAngle = 0.0f;
    return true;
  }
  *errX = nx;
  *errY = ny;
  *errAngle = na;
  return false;
}

void clientErrSmoothDecay(float *errX, float *errY, float *errAngle, float dtMs) {
  float f = expf(-dtMs / CLIENT_ERR_DECAY_TAU_MS);
  *errX *= f;
  *errY *= f;
  *errAngle *= f;
}

void clientSimGetRenderedTankPos(ClientSim *cs, WORLD *x, WORLD *y, float *angle) {
  WORLD wx, wy;
  TURNTYPE a;

  tankGetWorld(&MY_TANK(cs), &wx, &wy);
  a = tankGetAngle(&MY_TANK(cs));

  if (x != NULL) {
    float fx = (float)wx + cs->errX;
    if (fx < 0.0f) fx = 0.0f;
    if (fx > (float)WORLD_MAX) fx = (float)WORLD_MAX;
    *x = (WORLD)(fx + 0.5f);
  }
  if (y != NULL) {
    float fy = (float)wy + cs->errY;
    if (fy < 0.0f) fy = 0.0f;
    if (fy > (float)WORLD_MAX) fy = (float)WORLD_MAX;
    *y = (WORLD)(fy + 0.5f);
  }
  if (angle != NULL) {
    float fa = a + cs->errAngle;
    while (fa < 0.0f) fa += 256.0f;
    while (fa >= 256.0f) fa -= 256.0f;
    *angle = fa;
  }
}

/* Chebyshev distance in map squares — the shape of the proximity test, the
 * same one the server stamps its own clocks on. */
static bool viewDecayNearSquare(int aMX, int aMY, int bMX, int bMY) {
  int dx; /* Squares apart across */
  int dy; /* Squares apart down */

  dx = aMX - bMX;
  dy = aMY - bMY;
  if (dx < 0) {
    dx = -dx;
  }
  if (dy < 0) {
    dy = -dy;
  }
  return dx <= VIEW_DECAY_NEAR_TILES && dy <= VIEW_DECAY_NEAR_TILES;
}

void clientSimResetViewDecay(ClientSim *cs) {
  if (cs == NULL) {
    return;
  }
  cs->viewDecayTick = 0;
  memset(cs->pillNearTick, 0, sizeof(cs->pillNearTick));
  memset(cs->baseNearTick, 0, sizeof(cs->baseNearTick));
  memset(cs->allyNearTick, 0, sizeof(cs->allyNearTick));
  /* Where the other tanks were last round says nothing about this one, and
   * the timer that reads those stamps runs on the same clock. */
  memset(cs->allyLastMapX, 0, sizeof(cs->allyLastMapX));
  memset(cs->allyLastMapY, 0, sizeof(cs->allyLastMapY));
  memset(cs->allySeenTick, 0, sizeof(cs->allySeenTick));
  cs->allyViewStubTarget = 0;
  cs->allyViewStubTick = 0;
}

void clientSimViewDecayTick(ClientSim *cs) {
  GameSim *gs;      /* The client's own world */
  uint32_t stamp;   /* What a fresh clock reads */
  bool pillDecay;   /* Is this category on viewPolicyDecay */
  bool baseDecay;   /* Is this category on viewPolicyDecay */
  bool allyDecay;   /* Is this category on viewPolicyDecay */
  BYTE mx;          /* Where our tank is */
  BYTE my;          /* Where our tank is */
  BYTE num;         /* Items of the kind being walked */
  BYTE i;           /* Looping variable */

  if (cs == NULL) {
    return;
  }

  /* The clock runs whatever the player is doing, the way the server's tick
   * does: a window has to be able to run out while its owner is dead or
   * standing still, or dying would freeze what they can see. Advanced before
   * it is read, so a stamp is never the 0 that means never. */
  cs->viewDecayTick++;

  pillDecay = (cs->viewPolicy[viewCategoryPill] == viewPolicyDecay);
  baseDecay = (cs->viewPolicy[viewCategoryBase] == viewPolicyDecay);
  allyDecay = (cs->viewPolicy[viewCategoryAlly] == viewPolicyDecay);
  if (pillDecay == FALSE && baseDecay == FALSE && allyDecay == FALSE) {
    return;
  }

  /* A tank waiting to respawn has no position to be near anything from — it
   * reads as the map origin — so nothing is stamped while it is dead, which
   * is what the server does with the same players. */
  mx = 0;
  my = 0;
  if (clientSimGetMyTankMapPos(cs, &mx, &my) != TRUE) {
    return;
  }

  gs = &cs->sim;
  stamp = cs->viewDecayTick;

  if (pillDecay == TRUE && gs->pb != NULL) {
    num = pillsGetNumPills(&gs->pb);
    for (i = 0; i < num; i++) {
      if (viewDecayNearSquare(mx, my, gs->pb->item[i].x, gs->pb->item[i].y) ==
          TRUE) {
        cs->pillNearTick[i] = stamp;
      }
    }
  }
  if (baseDecay == TRUE && gs->bs != NULL) {
    num = basesGetNumBases(&gs->bs);
    for (i = 0; i < num; i++) {
      if (viewDecayNearSquare(mx, my, gs->bs->item[i].x, gs->bs->item[i].y) ==
          TRUE) {
        cs->baseNearTick[i] = stamp;
      }
    }
  }
  if (allyDecay == TRUE) {
    /* Everybody else's last known square, allied or not — the same square the
     * ally view reads, and the only one the client has for a remote tank. */
    for (i = 0; i < MAX_TANKS; i++) {
      if (i == cs->myPlayerNum) {
        continue;
      }
      if (playersIsInUse(&gs->plyrs, i) != TRUE) {
        continue;
      }
      /* A slot the server is not sending arrives as a hidden stub, which
       * zeroes its players entry. (0,0) is not a square a live tank can be
       * on, so it reads as "no position", not as the map origin, and a tank
       * of ours parked near that corner would otherwise stamp every stubbed
       * slot as though it were standing beside us. Skipped rather than
       * stamped from allyLastMapX/Y: VIEW_DECAY_NEAR_TILES is well inside our
       * own tank rect, so an ally that close is never stubbed in the first
       * place, while an ally that died beside us has been moved to its
       * restart square and the server has stopped stamping the old one. */
      if (gs->plyrs->item[i].mapX == 0 && gs->plyrs->item[i].mapY == 0) {
        continue;
      }
      if (viewDecayNearSquare(mx, my, gs->plyrs->item[i].mapX,
                              gs->plyrs->item[i].mapY) == TRUE) {
        cs->allyNearTick[i] = stamp;
      }
    }
  }
}

/* How many clocks a category keeps, so a view target that has gone out of
 * range is never used to index one. */
static BYTE viewDecayCategoryCount(ViewCategory cat) {
  switch (cat) {
  case viewCategoryPill: return MAX_PILLS;
  case viewCategoryBase: return MAX_BASES;
  default:               return MAX_TANKS;
  }
}

bool clientSimViewDecayExpired(const ClientSim *cs) {
  OverviewViewInputs in;  /* The rules and clocks the window test reads */
  ViewCategory cat;       /* Which category the camera is parked on */
  const uint32_t *clocks; /* That category's clocks */
  BYTE target;            /* The item being watched */

  if (cs == NULL) {
    return FALSE;
  }
  switch (cs->viewport.viewKind) {
  case VIEW_KIND_PILL:
    cat = viewCategoryPill;
    clocks = cs->pillNearTick;
    break;
  case VIEW_KIND_BASE:
    cat = viewCategoryBase;
    clocks = cs->baseNearTick;
    break;
  case VIEW_KIND_ALLY:
    cat = viewCategoryAlly;
    clocks = cs->allyNearTick;
    break;
  default:
    return FALSE; /* the tank view, and a kind this client does not know */
  }

  if (cs->viewPolicy[cat] != viewPolicyDecay) {
    return FALSE;
  }
  target = cs->viewport.viewTarget;
  if (target >= viewDecayCategoryCount(cat)) {
    /* Nothing to read a clock from. The item-view upkeep is what drops a
     * target this far gone; claiming it has expired here would only say the
     * same thing in a worse place. */
    return FALSE;
  }

  clientSimFillOverviewViewInputs(cs, &in);
  return overviewViewDecayLive(&in, cat, clocks[target], NULL) == FALSE;
}

/* That category's clocks, or NULL for a category this client does not know. */
static const uint32_t *clientSimViewDecayClocks(const ClientSim *cs,
                                                ViewCategory cat) {
  switch (cat) {
  case viewCategoryPill: return cs->pillNearTick;
  case viewCategoryBase: return cs->baseNearTick;
  case viewCategoryAlly: return cs->allyNearTick;
  default:               return NULL;
  }
}

PlayerBitMap clientSimViewEligibleMask(const ClientSim *cs, ViewCategory cat) {
  OverviewViewInputs in;  /* The rules and clocks the window test reads */
  const uint32_t *clocks; /* That category's clocks */
  PlayerBitMap mask;      /* Bits to return */
  BYTE count;             /* Items the category keeps a clock for */
  BYTE i;                 /* Looping variable */

  count = viewDecayCategoryCount(cat);
  mask = (PlayerBitMap)((((PlayerBitMap)1) << count) - 1);
  clocks = (cs == NULL) ? NULL : clientSimViewDecayClocks(cs, cat);
  if (cs == NULL || clocks == NULL || cs->viewPolicy[cat] != viewPolicyDecay) {
    /* Every item, which is what leaves the other three policies cycling
     * exactly as they did before there were any policies at all. */
    return mask;
  }

  clientSimFillOverviewViewInputs(cs, &in);
  for (i = 0; i < count; i++) {
    if (overviewViewDecayLive(&in, cat, clocks[i], NULL) == FALSE) {
      mask &= ~((PlayerBitMap)1 << i);
    }
  }
  return mask;
}

void clientSimFillViewCycleInputs(const ClientSim *cs, ViewCycleInputs *in) {
  int cat; /* Looping variable */

  if (in == NULL) {
    return;
  }
  viewCycleInputsDefaults(in);
  if (cs == NULL) {
    return;
  }

  in->allyViewable = clientSimAllyViewMask(cs);
  for (cat = 0; cat < VIEW_CATEGORY_COUNT; cat++) {
    in->eligible[cat] = clientSimViewEligibleMask(cs, (ViewCategory)cat);
  }
  in->allyLastMapX = cs->allyLastMapX;
  in->allyLastMapY = cs->allyLastMapY;
}

bool clientSimAllyViewStubExpired(ClientSim *cs) {
  BYTE target;     /* The ally being watched */
  uint32_t since;  /* Tick the current stale run started */

  if (cs == NULL) {
    return FALSE;
  }
  if (cs->viewport.viewKind != VIEW_KIND_ALLY ||
      cs->viewport.viewTarget >= MAX_TANKS) {
    cs->allyViewStubTick = 0;
    return FALSE;
  }

  target = cs->viewport.viewTarget;
  if (cs->allyViewStubTick == 0 || cs->allyViewStubTarget != target) {
    /* The view has just been entered, or moved to another ally: the grace
     * starts over, because under viewPolicyKey the server has only now been
     * told to send this one. */
    cs->allyViewStubTarget = target;
    cs->allyViewStubTick = cs->viewDecayTick;
  }

  /* The later of "we started watching" and "we last saw it" — a real update
   * for the ally resets the grace wherever in the run it lands. */
  since = cs->allyViewStubTick;
  if (cs->allySeenTick[target] > since) {
    since = cs->allySeenTick[target];
  }
  return (cs->viewDecayTick - since) > CLIENT_VIEW_ALLY_STUB_GRACE_TICKS;
}

bool clientSimAllyViewAwaitingFirstData(const ClientSim *cs) {
  if (cs == NULL) {
    return FALSE;
  }
  if (cs->viewport.viewKind != VIEW_KIND_ALLY ||
      cs->viewport.viewTarget >= MAX_TANKS) {
    return FALSE;
  }
  /* allySeenTick is stamped by every real tank record and cleared by
   * clientSimResetViewDecay, so a zero stamp means nothing has arrived for
   * that slot this round. */
  return cs->allySeenTick[cs->viewport.viewTarget] == 0;
}

void clientSimFillOverviewViewInputs(const ClientSim *cs,
                                     OverviewViewInputs *in) {
  int cat;                 /* Looping variable */
  const ScrollState *sc;   /* The client's own scroll state */

  if (in == NULL) {
    return;
  }
  overviewViewInputsDefaults(in);
  if (cs == NULL) {
    return;
  }

  for (cat = 0; cat < VIEW_CATEGORY_COUNT; cat++) {
    in->policy[cat] = cs->viewPolicy[cat];
    in->decaySecs[cat] = cs->viewDecaySecs[cat];
  }
  in->pillNearTick = cs->pillNearTick;
  in->baseNearTick = cs->baseNearTick;
  in->allyNearTick = cs->allyNearTick;
  in->nowTick = cs->viewDecayTick;
  in->ticksPerSec = CLIENT_VIEW_DECAY_TICKS_SEC;
  in->allyViewable = clientSimAllyViewMask(cs);
  in->viewKind = cs->viewport.viewKind;
  in->viewTarget = cs->viewport.viewTarget;

  in->window = (OverviewWindow)cs->overviewWindow;
  in->lineOfSight = (LineOfSightMode)cs->lineOfSight;

  /* A player with no tank in their slot has no window to report: those fields
   * keep the zeroes the defaults gave them, and viewValid says so. */
  if (MY_TANK((ClientSim *)cs) == NULL) {
    return;
  }

  /* The classic scroll keeps running whether or not the classic view is on
   * screen, so its offset is always the square that view would be showing. The
   * back buffer carries one spare square each side of the 15x15, so the first
   * square actually visible is one in from the offset. */
  sc = clientSimGetScroll((ClientSim *)cs);
  in->viewLeft = (BYTE)(cs->viewport.xOffset + 1);
  in->viewTop = (BYTE)(cs->viewport.yOffset + 1);
  in->manualHold = sc->autoScrollOverRide;
  in->viewSubX = sc->subPosX;
  in->viewSubY = sc->subPosY;
  /* Those readings only say where the player is looking while a live tank is
   * being followed: an item view has taken the camera off the tank, and a dead
   * one leaves the offsets wherever the view stopped. */
  in->viewValid = clientSimIsMyTankAlive(cs) && in->viewKind == VIEW_KIND_TANK;
}

/* Feeds the overview its per-tick view of the world. Reads the local tank's
 * map square, or reports that there isn't one. The two go together: a tank
 * waiting to respawn is still in its slot, but its position is deliberately
 * not read, because a dead tank reads as the map origin and stamping a block
 * there would reveal map the player has never reached. The overview is told
 * how far through its death wait it is rather than simply that it is gone: it
 * holds the block on the square it remembers so the player watches the
 * explosion where it happened. */
static void overviewMapTick(ClientSim *cs) {
  BYTE mx = 0, my = 0;
  bool haveTank = clientSimIsMyTankAlive(cs) &&
                  clientSimGetMyTankMapPos(cs, &mx, &my);
  bool inSlot = !haveTank && MY_TANK(cs) != NULL;
  int deathWait = inSlot ? tankGetDeathWait(&MY_TANK(cs)) : 0;
  OverviewViewInputs in;

  /* Armour goes over full the tick the tank takes the hit; the wait is written
   * by the update after it. Reporting a full wait across that gap holds the
   * block, where a wait of 0 would close it and reopen it a tick later. */
  if (inSlot == TRUE && deathWait <= 0) {
    deathWait = cs->sim.rules.tank_death_ticks;
  }

  /* A map install armed this: stamp the whole map dimmed before the live
   * regions brighten over it, now that myPlayerNum is settled. */
  if (cs->overviewSeedPending == TRUE) {
    overviewMapSeedAll(&cs->overview, &cs->sim, cs->myPlayerNum);
    cs->overviewSeedPending = FALSE;
  }
  clientSimFillOverviewViewInputs(cs, &in);
  overviewMapUpdate(&cs->overview, &cs->sim, cs->myPlayerNum, &in, haveTank,
                    deathWait, mx, my);
}

void clientSimDisplayTick(ClientSim *cs, bool isBrain) {
  if (cs == NULL) {
    return;
  }
  /* Ahead of the overview, which reads the clocks this advances to decide
   * which blocks it may draw and how bright. */
  clientSimViewDecayTick(cs);
  /* The overview memory is the one consumer that needs the no-tank tick:
   * that is when a player who has left has their regions given a last stamp
   * and a spectating player keeps seeing what they saw. */
  overviewMapTick(cs);
  /* Master gate for the per-frame game-render pipeline.  Both
   * clientUiOnTick and basesTickMessageQueue assume the local tank
   * exists — clientUiOnTick reads MY_TANK at ~7 sites for scroll,
   * status bars, kills/deaths, gunsight, etc.  In the gap between
   * CTRL_GAME_PHASE_RUNNING flipping inLobby=false on the client and
   * the first post-running snapshot's clientSimSyncFromSnapshot creating
   * the tank, those derefs crash (stack: clientUiOnTick → tankGetSpeed
   * → NULL+0x7).  Skip the per-frame render until the tank shows up;
   * the lobby/menu rendering paths run elsewhere, gated by inLobby/
   * netStatus, so the user just sees the previous frame for a tick
   * or two rather than a NULL dereference. */
  if (cs->sim.tanks[cs->myPlayerNum] == NULL) {
    return;
  }
  /* Decay the render-only error offset one display-tick step. Display
   * ticks run at 50/s whether or not input is held, so a held-still tank
   * still heals; the fixed 20ms step keeps the decay deterministic and
   * frame-rate independent. */
  clientErrSmoothDecay(&cs->errX, &cs->errY, &cs->errAngle, 20.0f);
  clientUiOnTick(cs, isBrain);
  basesTickMessageQueue(&cs->sim, cs);
}

/*********************************************************
 *NAME:          clientSimAddPredictedShell
 *PURPOSE:
 *  Creates a predicted shell matching what the server will
 *  create from the same fire input. Uses the same parameters
 *  as shellsAddItem.
 *********************************************************/
static void clientSimAddPredictedShellAt(ClientSim *cs, WORLD wx, WORLD wy, TURNTYPE angle, tank *tk, uint32_t fireTick) {
  PredictedShell *ps;
  int xAdd, yAdd;
  TURNTYPE sightLen;

  if (cs->predictedShellCount >= MAX_PREDICTED_SHELLS) {
    return;
  }

  sightLen = tankGetGunsightLength(tk);

  /* Replicate shellsAddItem's offset calculation */
  utilCalcDistance(&xAdd, &yAdd, angle, cs->sim.rules.shell_speed);
  wx = (WORLD)(wx + cs->sim.rules.shell_start_add * xAdd);
  wy = (WORLD)(wy + cs->sim.rules.shell_start_add * yAdd);

  ps = &cs->predictedShells[cs->predictedShellCount];
  ps->x = wx;
  ps->y = wy;
  ps->fx = (float)(int)wx;
  ps->fy = (float)(int)wy;
  {
    int32_t xStepHP, yStepHP;
    utilCalcDistanceHP(&xStepHP, &yStepHP, angle, cs->sim.rules.shell_speed);
    ps->vx = (float)xStepHP / 256.0f;
    ps->vy = (float)yStepHP / 256.0f;
  }
  ps->angle = angle;
  ps->length = (uint8_t) shellLifeTicks(sightLen / 2, cs->sim.rules.shell_life,
                                        cs->sim.rules.shell_start_add);
  ps->owner = gameSimGetTankPlayer(&cs->sim, tk);
  ps->onBoat = tankIsOnBoat(tk);
  ps->fireTick = fireTick;
  ps->active = true;
  cs->predictedShellCount++;
}

/*********************************************************
 *NAME:          clientSimDrawnTankWorld
 *PURPOSE:
 *  Where tank p is drawn this frame, in world units. The
 *  full position is used only when the front end draws it
 *  (fineTankPositions, the Smooth mode); otherwise the tank
 *  is drawn at its game pixel. Returns false, leaving wx/wy
 *  alone, when the players list holds no position for p (a
 *  hidden stub zeroes the entry).
 *********************************************************/
static bool clientSimDrawnTankWorld(const ClientSim *cs, BYTE p, WORLD *wx,
                                    WORLD *wy) {
  const player *row; /* Tank p's entry in the players list */

  if (cs->sim.plyrs == NULL || p >= MAX_TANKS) {
    return false;
  }
  row = &(*cs->sim.plyrs).item[p];
  /* A hidden stub zeroes the entry: there is no drawn tank. */
  if (row->mapX == 0 && row->mapY == 0) {
    return false;
  }
  if (cs->fineTankPositions && row->fineSet) {
    *wx = row->fineX;
    *wy = row->fineY;
  } else {
    *wx = (WORLD)(((WORLD)row->mapX << TANK_SHIFT_MAPSIZE) +
                  ((WORLD)row->pixelX << TANK_SHIFT_RIGHT2));
    *wy = (WORLD)(((WORLD)row->mapY << TANK_SHIFT_MAPSIZE) +
                  ((WORLD)row->pixelY << TANK_SHIFT_RIGHT2));
  }
  return true;
}

/* What stopped a client shell (clientShellVisualBlocked). */
enum {
  CLIENT_SHELL_HIT_NONE = 0,
  CLIENT_SHELL_HIT_PILL,    /* a pillbox */
  CLIENT_SHELL_HIT_TANK,    /* another player's tank */
  CLIENT_SHELL_HIT_BASE,    /* a base */
  CLIENT_SHELL_HIT_TERRAIN  /* a square it cannot pass */
};

/*********************************************************
 *NAME:          clientShellVisualBlocked
 *PURPOSE:
 *  Shared visual collision short-circuit for client shells.
 *  Returns true if a shell at (newX,newY) should be culled
 *  because it hit a pillbox, overlaps another player's
 *  interpolated tank, hit a base, or hit impassable
 *  terrain. The tests are in the server's order
 *  (shellsCalcCollision): pillbox, tanks, base, terrain, so
 *  a tank on a forest or base square is a tank hit here as
 *  it is on the server.
 *  Purely cosmetic — the server does authoritative collision.
 *  onBoat governs water passability (predicted shells carry
 *  the launching tank's flag; projected snapshot shells, which
 *  don't carry it, pass false).
 *
 *  hitBaseIdx, when non-NULL, reports the zero-based index of
 *  the base a hostile-base hit landed on, and BASE_NOT_FOUND
 *  otherwise, so the caller can carry the damage into
 *  base-death prediction. (basesGetBaseNum itself answers
 *  1-based; the conversion happens here so callers index the
 *  base arrays directly.) Callers with nothing to predict
 *  pass NULL.
 *
 *  hitKind, when non-NULL, is set to the CLIENT_SHELL_HIT_*
 *  that stopped the shell, for the early own shell blast.
 *********************************************************/
static bool clientShellVisualBlocked(ClientSim *cs, WORLD newX, WORLD newY,
                                     uint8_t owner, bool onBoat,
                                     BYTE *hitBaseIdx, uint8_t *hitKind) {
  BYTE mapX = (BYTE)(newX >> TANK_SHIFT_MAPSIZE);
  BYTE mapY = (BYTE)(newY >> TANK_SHIFT_MAPSIZE);
  BYTE p;
  bool baseExist = basesExistPos(&cs->sim.bs, mapX, mapY);
  bool onHostileBase = baseExist && basesCanHit(&cs->sim, mapX, mapY, owner);
  if (hitBaseIdx != NULL) {
    *hitBaseIdx = BASE_NOT_FOUND;
  }
  if (hitKind != NULL) {
    *hitKind = CLIENT_SHELL_HIT_NONE;
  }
  if (pillsIsPillHit(&cs->sim.pb, mapX, mapY)) {
    if (hitKind != NULL) {
      *hitKind = CLIENT_SHELL_HIT_PILL;
    }
    return true;
  }
  /* Overlap with other players' tanks (interpolated positions) */
  for (p = 0; p < MAX_TANKS; p++) {
    WORLD tkX, tkY;
    TURNTYPE tkAngle;
    bool tkOnBoat;
    if (p == cs->interpCtx.localPlayer) continue;
    if (!interpIsAlive(&cs->interpCtx, p)) continue;
    /* A shell leaves from inside the tank that fired it; it cannot hit it. */
    if (p == owner) continue;
    if (interpGetPosition(&cs->interpCtx, p, 1.0f, &tkX, &tkY, &tkAngle, &tkOnBoat)) {
      bool hit;
      /* A player sees the tank where it is drawn, which is behind the newest
       * sample by the display delay. Culling against the newest sample takes
       * a shell off the screen short of the tank it is flying at. A bot draws
       * nothing and keeps the newest sample. */
      if (!cs->isBot) {
        (void)clientSimDrawnTankWorld(cs, p, &tkX, &tkY);
      }
      /* Match the authoritative shell hit-zone (circle by default; square
       * under BOLO_LEGACY_SQUARE_COLLISION). See tank_hit_radius and
       * hit_rules.h. */
      hit = hitRulesTankShellInZone((int)newX - (int)tkX, (int)newY - (int)tkY,
                                    (int) cs->sim.rules.tank_hit_radius);
      if (hit) {
        if (hitKind != NULL) {
          *hitKind = CLIENT_SHELL_HIT_TANK;
        }
        return true;
      }
    }
  }
  if (baseExist && (onBoat || onHostileBase)) {
    if (onHostileBase && hitBaseIdx != NULL) {
      BYTE num = basesGetBaseNum(&cs->sim.bs, mapX, mapY);
      if (num != BASE_NOT_FOUND && num != 0) {
        *hitBaseIdx = (BYTE)(num - 1);
      }
    }
    if (hitKind != NULL) {
      *hitKind = CLIENT_SHELL_HIT_BASE;
    }
    return true;
  }
  if (!mapIsPassable(&cs->sim.mp, mapX, mapY, onBoat) && !baseExist) {
    if (hitKind != NULL) {
      *hitKind = CLIENT_SHELL_HIT_TERRAIN;
    }
    return true;
  }
  return false;
}

/* ---- The early own shell blast (early_blast.h) ---- */

/* A human client draws early blasts; a bot draws nothing. */
static bool clientEarlyBlastOn(const ClientSim *cs) {
  return !cs->isBot;
}

/* Draw the explosion of own shell ps at its middle (x, y) now, play the
   sound, and note it so the server's explosion of the shell is not drawn. */
static void clientEarlyBlastAt(ClientSim *cs, const PredictedShell *ps,
                               int32_t x, int32_t y, uint8_t sound) {
  BYTE mx, my, px, py;
  earlyBlastExplosionPlace(x, y, &mx, &my, &px, &py);
  explosionsAddItem(&cs->sim.expl, mx, my, px, py, EXPLOSION_START);
  if (sound != EARLY_BLAST_SOUND_NONE) {
    sndEffects sid = shotBuildingNear;
    if (sound == EARLY_BLAST_SOUND_TREE) {
      sid = shotTreeNear;
    } else if (sound == EARLY_BLAST_SOUND_TANK) {
      sid = hitTankNear;
    }
    clientSoundDistLocal(&cs->sim, sid, (BYTE)(x >> TANK_SHIFT_MAPSIZE),
                         (BYTE)(y >> TANK_SHIFT_MAPSIZE));
  }
  earlyBlastAdd(&cs->earlyBlast, ps->fireTick, x, y, sound);
}

/* The sound the server plays when own shell ps stops on terrain square
   (mapX, mapY), case by case as shellsCalcCollision plays it: a building, a
   half building or a boat plays the building sound, a forest the tree
   sound, and a road a boat's shell shoots away to river (shellsCheckRoad)
   the building sound. Grass, swamp, rubble, a road that stays, a mined road
   and any other square play none. */
static uint8_t clientEarlyBlastTerrainSound(ClientSim *cs, const PredictedShell *ps,
                                            BYTE mapX, BYTE mapY) {
  BYTE terrain = mapGetPos(&cs->sim.mp, mapX, mapY);
  bool isMine = false;
  if (terrain >= MINE_START && terrain <= MINE_END) {
    terrain = (BYTE)(terrain - MINE_SUBTRACT);
    isMine = true;
  }
  switch (terrain) {
    case BUILDING:
    case HALFBUILDING:
    case BOAT:
      return EARLY_BLAST_SOUND_BUILDING;
    case FOREST:
      return EARLY_BLAST_SOUND_TREE;
    case ROAD:
      if (!isMine && shellsRoadShotAway(&cs->sim, mapX, mapY, ps->angle)) {
        return EARLY_BLAST_SOUND_BUILDING;
      }
      return EARLY_BLAST_SOUND_NONE;
    default:
      return EARLY_BLAST_SOUND_NONE;
  }
}

/* Own shell ps was stopped at (newX, newY) on this client's view by hitKind
   (CLIENT_SHELL_HIT_*). Placed as the server places it (shellsCalcCollision):
   a square hit at the middle of the square, a tank hit at the shell's own
   place. The sound is the one the server plays for it: the building sound
   for a pillbox or a base, the tank hit sound for a tank, and the terrain's
   own sound for a square (clientEarlyBlastTerrainSound). */
static void clientEarlyBlastHit(ClientSim *cs, const PredictedShell *ps,
                                WORLD newX, WORLD newY, uint8_t hitKind) {
  BYTE mapX = (BYTE)(newX >> TANK_SHIFT_MAPSIZE);
  BYTE mapY = (BYTE)(newY >> TANK_SHIFT_MAPSIZE);
  int32_t midX = (int32_t)mapX * 256 + MAP_SQUARE_MIDDLE;
  int32_t midY = (int32_t)mapY * 256 + MAP_SQUARE_MIDDLE;
  switch (hitKind) {
    case CLIENT_SHELL_HIT_TANK:
      clientEarlyBlastAt(cs, ps, (int32_t)newX, (int32_t)newY, EARLY_BLAST_SOUND_TANK);
      break;
    case CLIENT_SHELL_HIT_PILL:
    case CLIENT_SHELL_HIT_BASE:
      clientEarlyBlastAt(cs, ps, midX, midY, EARLY_BLAST_SOUND_BUILDING);
      break;
    case CLIENT_SHELL_HIT_TERRAIN:
      clientEarlyBlastAt(cs, ps, midX, midY,
                         clientEarlyBlastTerrainSound(cs, ps, mapX, mapY));
      break;
    default:
      break;
  }
}

/* The server's own shell fired at fireTick ended at (x, y): CTRL_SHELL_DEATH. */
void clientSimEarlyBlastServerEnd(ClientSim *cs, uint32_t fireTick, uint16_t x, uint16_t y) {
  if (cs != NULL && clientEarlyBlastOn(cs)) {
    (void)earlyBlastServerEnd(&cs->earlyBlast, fireTick, (int32_t)x, (int32_t)y);
  }
}

/* A server explosion came: true when it is an early blast's, so it is not
   drawn. */
bool clientSimEarlyBlastClaimExplosion(ClientSim *cs, BYTE mx, BYTE my, BYTE px, BYTE py) {
  return cs != NULL && clientEarlyBlastOn(cs) &&
         earlyBlastClaimExplosion(&cs->earlyBlast, mx, my, px, py);
}

/* The wire's pan and band, and the near range, as early_blast.h has them. */
BOLO_STATIC_ASSERT(EARLY_BLAST_PAN_MAX == SOUND_PAN_MAX, early_blast_pan_max);
BOLO_STATIC_ASSERT(EARLY_BLAST_PAN_STEP == SOUND_PAN_STEP, early_blast_pan_step);
BOLO_STATIC_ASSERT(EARLY_BLAST_DIST_BAND == SOUND_DIST_BAND, early_blast_dist_band);
BOLO_STATIC_ASSERT(EARLY_BLAST_DIST_MAX == SOUND_DIST_MAX, early_blast_dist_max);
BOLO_STATIC_ASSERT(EARLY_BLAST_DIST_SOFT == SDIST_SOFT, early_blast_dist_soft);

/* A server shell hit sound of type sound (EARLY_BLAST_SOUND_*) came with
   pan and dist: true when an early blast already played it. The listener is
   this player's tank on this client, as clientSoundDistLocal measures it. */
bool clientSimEarlyBlastClaimSound(ClientSim *cs, uint8_t sound, int8_t pan, BYTE dist) {
  BYTE self;
  if (cs == NULL || !clientEarlyBlastOn(cs)) {
    return false;
  }
  self = cs->sim.viewPlayer;
  if (self >= MAX_TANKS || cs->sim.tanks[self] == NULL) {
    return false;
  }
  return earlyBlastClaimSound(&cs->earlyBlast, sound, pan, dist,
                              tankGetScreenMX(&cs->sim.tanks[self]),
                              tankGetScreenMY(&cs->sim.tanks[self]),
                              cs->positionalSound);
}

/*********************************************************
 *NAME:          clientSimAdvancePredictedShells
 *PURPOSE:
 *  Moves each predicted shell forward by one tick and
 *  removes any that have expired.
 *
 *  A shell that lands on an enemy base also arms base-death
 *  prediction when the hit would drop it to base_capture_armour:
 *  see tankBasePredictedDrivable. This is what stops a tank
 *  driving into a base it is killing from fighting its own
 *  prediction for a round trip.
 *
 *  Only the shell in flight is counted, not a second one
 *  behind it — the client's base armour is a mirror of what
 *  the server sent and is deliberately not decremented here,
 *  so two of our shells in flight at once predict off the same
 *  starting armour. That under-predicts (the square stays
 *  blocked until the server says otherwise, the behaviour we
 *  had all along) rather than predicting a death that isn't
 *  coming. Out of BASE_PREDICT_REVEAL_RANGE the armour reads
 *  BASE_FULL_ARMOUR, which fails the same safe way.
 *********************************************************/
void clientSimAdvancePredictedShells(ClientSim *cs) {
  int i;
  const bool early = clientEarlyBlastOn(cs);
  if (early) {
    earlyBlastTick(&cs->earlyBlast);
  }
  for (i = 0; i < cs->predictedShellCount; ) {
    PredictedShell *ps = &cs->predictedShells[i];
    WORLD newX, newY;
    BYTE hitBaseIdx;
    uint8_t hitKind = CLIENT_SHELL_HIT_NONE;
    if (ps->length <= SHELL_DEATH) {
      /* Shell expired — remove by swapping with last */
      if (early) {
        /* Where the server's shell runs out too, with no sound. */
        clientEarlyBlastAt(cs, ps, (int32_t)ps->x, (int32_t)ps->y, EARLY_BLAST_SOUND_NONE);
      }
      cs->predictedShells[i] = cs->predictedShells[cs->predictedShellCount - 1];
      cs->predictedShellCount--;
      continue;
    }
    /* Move shell forward using float accumulation — matches server HP precision */
    ps->fx += ps->vx;
    ps->fy += ps->vy;
    newX = (WORLD)(int)ps->fx;
    newY = (WORLD)(int)ps->fy;

    if (clientShellVisualBlocked(cs, newX, newY, ps->owner, ps->onBoat,
                                 &hitBaseIdx, &hitKind)) {
      if (hitBaseIdx < MAX_BASES && cs->sim.replayTick != 0) {
        int armour = (int)(*cs->sim.bs).item[hitBaseIdx].armour;
        /* Remember the landing whatever the armour read: if the mirror was
         * behind by an earlier hit still in flight from the server,
         * clientBaseArmourArrived arms the stamp from this tick once that
         * hit's armour lands. */
        cs->sim.basePredictedHitTick[hitBaseIdx] = cs->sim.replayTick;
        if (armour > cs->sim.rules.base_capture_armour &&
            armour - cs->sim.rules.shell_damage <=
                cs->sim.rules.base_capture_armour) {
          cs->sim.basePredictedDeadTick[hitBaseIdx] = cs->sim.replayTick;
        }
      }
      if (early) {
        clientEarlyBlastHit(cs, ps, newX, newY, hitKind);
      }
      cs->predictedShells[i] = cs->predictedShells[cs->predictedShellCount - 1];
      cs->predictedShellCount--;
      continue;
    }

    ps->x = newX;
    ps->y = newY;
    ps->length--;
    i++;
  }
}

/*********************************************************
 *NAME:          clientShellProjectAgeTicks
 *PURPOSE:
 *  Converts a one-way-latency ping (ms) into a snapshot age
 *  in 20ms game ticks — the unit the projection velocity
 *  steps in — clamped to PROJECTION_MAX_TICKS so a wild ping
 *  estimate cannot fling a shell arbitrarily far ahead.
 *********************************************************/
int clientShellProjectAgeTicks(uint16_t pingMs) {
  int ageTicks = ((int)pingMs / 2) / 20;   /* one-way latency in game ticks */
  if (ageTicks > PROJECTION_MAX_TICKS) {
    ageTicks = PROJECTION_MAX_TICKS;
  }
  if (ageTicks < 0) {
    ageTicks = 0;
  }
  return ageTicks;
}

/*********************************************************
 *NAME:          clientShellProject
 *PURPOSE:
 *  Pure dead-reckoning of a snapshot shell: derives the
 *  per-game-tick velocity from angle+shellSpeed (same basis
 *  as predicted shells) and returns the anchored float
 *  position snap + velocity*ageTicks. No ClientSim needed —
 *  the caller hands in the speed off its own rules.
 *********************************************************/
void clientShellProject(uint16_t snapX, uint16_t snapY, uint8_t angle,
                        int ageTicks, int shellSpeed,
                        float *outFx, float *outFy,
                        float *outVx, float *outVy) {
  int32_t xStepHP, yStepHP;
  float vx, vy;
  utilCalcDistanceHP(&xStepHP, &yStepHP, (TURNTYPE)angle, shellSpeed);
  vx = (float)xStepHP / 256.0f;
  vy = (float)yStepHP / 256.0f;
  *outVx = vx;
  *outVy = vy;
  *outFx = (float)snapX + vx * (float)ageTicks;
  *outFy = (float)snapY + vy * (float)ageTicks;
}

/* Cross-snapshot match tolerance for projected shells, in world units.
 * A shell travels shell_speed units per tick, so this is a few ticks of
 * travel: within it an incoming shell is taken to be the same shell as one
 * we were already carrying (re-anchored, keeping its smooth accumulator);
 * beyond it the old shell is dropped and the new one anchored fresh. It
 * follows the rule because the travel it is measuring does. */
#define PROJECTION_MATCH_TICKS 4

/* How much of the gap between a matched shell's carried position and its fresh
 * projection is closed per snapshot: 1/PROJECTION_PULL_DIVISOR. Keeping the
 * carried position outright let a shell's age error build up until it hit
 * something early or late; jumping to the projection twitches it with every
 * ping change. A quarter closes the gap in a few snapshots without a visible
 * jump. */
#define PROJECTION_PULL_DIVISOR 4.0f

/*********************************************************
 *NAME:          clientSimRebuildProjectedShells
 *PURPOSE:
 *  (Re)builds the projected-shell array from the current
 *  serverShellSnaps (already own-filtered for humans),
 *  anchoring each to snap + velocity*age. Incoming shells
 *  that match one carried from the previous snapshot (same
 *  owner and angle, nearest position within the match
 *  distance) keep that shell's float accumulator, pulled a
 *  part of the way toward the fresh projection, so frame-to-
 *  frame age-estimate jitter doesn't twitch the rendered
 *  position and the error cannot build up;
 *  unmatched incoming shells anchor fresh; carried shells
 *  with no match are dropped. Human clients only.
 *********************************************************/
void clientSimSetProjectionPing(ClientSim *cs, uint16_t pingMs) {
  cs->projectionPingMs = pingMs;
}

void clientSimRebuildProjectedShells(ClientSim *cs, uint16_t pingMs) {
  ProjectedShell next[MAX_SNAPSHOT_SHELLS];
  bool usedPrev[MAX_SNAPSHOT_SHELLS];
  int nextCount = 0;
  int ageTicks = clientShellProjectAgeTicks(pingMs);
  int matchDist = PROJECTION_MATCH_TICKS * cs->sim.rules.shell_speed;
  int i, j;

  for (j = 0; j < cs->projectedShellCount; j++) {
    usedPrev[j] = false;
  }

  for (i = 0; i < cs->serverShellCount && nextCount < MAX_SNAPSHOT_SHELLS; i++) {
    const ShellSnapshot *s = &cs->serverShellSnaps[i];
    ProjectedShell *ns = &next[nextCount];
    float fx, fy, vx, vy;
    int best = -1;
    float bestDistSq = (float)matchDist * (float)matchDist;

    clientShellProject(s->worldX, s->worldY, s->angle, ageTicks,
                       cs->sim.rules.shell_speed, &fx, &fy, &vx, &vy);

    for (j = 0; j < cs->projectedShellCount; j++) {
      const ProjectedShell *prev = &cs->projectedShells[j];
      float dx, dy, distSq;
      /* A shell flies straight, so the same shell keeps its angle. Owner alone
       * cannot tell apart shells from different pills of one owner, or from
       * one tank firing twice in different directions. */
      if (usedPrev[j] || prev->owner != s->owner || prev->angle != s->angle) {
        continue;
      }
      dx = prev->fx - fx;
      dy = prev->fy - fy;
      distSq = dx * dx + dy * dy;
      if (distSq <= bestDistSq) {
        bestDistSq = distSq;
        best = j;
      }
    }

    if (best >= 0) {
      usedPrev[best] = true;
      ns->fx = cs->projectedShells[best].fx +
               (fx - cs->projectedShells[best].fx) / PROJECTION_PULL_DIVISOR;
      ns->fy = cs->projectedShells[best].fy +
               (fy - cs->projectedShells[best].fy) / PROJECTION_PULL_DIVISOR;
    } else {
      ns->fx = fx;
      ns->fy = fy;
    }
    ns->vx = vx;
    ns->vy = vy;
    ns->angle = s->angle;
    ns->owner = s->owner;
    /* The projection flew the shell ageTicks forward, so it has ageTicks less
     * life remaining. Without this a projected shell renders up to ageTicks
     * past its true impact during a snapshot gap. Clamp at 0 — a shell already
     * at/past impact is culled by clientSimAdvanceProjectedShells. */
    ns->length = (s->length > (uint8_t)ageTicks)
                     ? (uint8_t)(s->length - ageTicks)
                     : 0;
    ns->active = true;
    nextCount++;
  }

  memcpy(cs->projectedShells, next, (size_t)nextCount * sizeof(ProjectedShell));
  cs->projectedShellCount = nextCount;
}

/*********************************************************
 *NAME:          clientSimAdvanceProjectedShells
 *PURPOSE:
 *  Moves each projected shell forward one game tick between
 *  snapshots and culls any that expire or hit the shared
 *  visual collision short-circuit. onBoat is unknown for
 *  snapshot shells, so false is used: a boat-launched shell
 *  over water may cull a tick early and respawn on the next
 *  snapshot — an accepted visual approximation.
 *********************************************************/
void clientSimAdvanceProjectedShells(ClientSim *cs) {
  int i;
  for (i = 0; i < cs->projectedShellCount; ) {
    ProjectedShell *ps = &cs->projectedShells[i];
    WORLD newX, newY;
    if (ps->length <= SHELL_DEATH) {
      cs->projectedShells[i] = cs->projectedShells[cs->projectedShellCount - 1];
      cs->projectedShellCount--;
      continue;
    }
    ps->fx += ps->vx;
    ps->fy += ps->vy;
    newX = (WORLD)(int)ps->fx;
    newY = (WORLD)(int)ps->fy;

    /* Other players' shells — NULL: nothing of ours to predict off them. */
    if (clientShellVisualBlocked(cs, newX, newY, ps->owner, false, NULL, NULL)) {
      cs->projectedShells[i] = cs->projectedShells[cs->projectedShellCount - 1];
      cs->projectedShellCount--;
      continue;
    }

    ps->length--;
    i++;
  }
}

/*********************************************************
 *NAME:          clientSimReconcilePredictedShells
 *PURPOSE:
 *  No-op. Predicted shells are no longer reconciled against
 *  server state — they expire naturally via their length
 *  counter in clientSimAdvancePredictedShells. Server
 *  shells owned by the local player are filtered from
 *  rendering so there is no duplication.
 *********************************************************/
void clientSimReconcilePredictedShells(ClientSim *cs, uint32_t lastProcessedInput) {
  (void)cs;
  (void)lastProcessedInput;
}

/*********************************************************
 *NAME:          clientSimGetBrainState
 *PURPOSE:
 *  Returns pointers to brain state variables within the
 *  given ClientSim instance.
 *********************************************************/
uint32_t *clientSimGetBrainHoldKeys(ClientSim *cs) { return &cs->brainHoldKeys; }
uint32_t *clientSimGetBrainTapKeys(ClientSim *cs) { return &cs->brainTapKeys; }
BuildInfo **clientSimGetBrainBuildInfo(ClientSim *cs) { return &cs->brainBuildInfo; }
PlayerBitMap *clientSimGetBrainsWantAllies(ClientSim *cs) { return &cs->brainsWantAllies; }
PlayerBitMap *clientSimGetBrainsMessageDest(ClientSim *cs) { return &cs->brainsMessageDest; }
char *clientSimGetBrainsMessage(ClientSim *cs) { return cs->brainsMessage; }
unsigned short *clientSimGetBrainsNumObjects(ClientSim *cs) { return &cs->brainsNumObjects; }
ObjectInfo *clientSimGetBrainObjects(ClientSim *cs) { return cs->brainObjects; }
aiType *clientSimGetAllowComputerTanks(ClientSim *cs) { return &cs->allowComputerTanks; }
aiType  clientSimGetAiType(ClientSim *cs)              { return *clientSimGetAllowComputerTanks(cs); }
void    clientSimSetAiType(ClientSim *cs, aiType value) { *clientSimGetAllowComputerTanks(cs) = value; }

/* -------------------------------------------------------
 * Network state accessors (per-instance)
 * ------------------------------------------------------- */
netType clientSimGetNetType(ClientSim *cs) { return cs->networkGameType; }
netStatus clientSimGetNetStatus(ClientSim *cs) { return cs->netStat; }
void clientSimSetNetType(ClientSim *cs, netType value) { cs->networkGameType = value; }
void clientSimSetNetStatus(ClientSim *cs, netStatus value) { cs->netStat = value; }

void clientSimSetChatSendFunc(ClientSim *cs, NetChatSendFunc func) { cs->chatSendFunc = func; }
void clientSimSetNameChangeSendFunc(ClientSim *cs, NetNameChangeSendFunc func) { cs->nameChangeSendFunc = func; }
void clientSimSetAllianceRequestFunc(ClientSim *cs, NetAllianceRequestFunc func) { cs->allianceRequestFunc = func; }
void clientSimSetAllianceAcceptFunc(ClientSim *cs, NetAllianceAcceptFunc func) { cs->allianceAcceptFunc = func; }
void clientSimSetAllianceLeaveFunc(ClientSim *cs, NetAllianceLeaveFunc func) { cs->allianceLeaveFunc = func; }
void clientSimSetLockToggleSendFunc(ClientSim *cs, NetLockToggleSendFunc func) { cs->lockToggleSendFunc = func; }

void clientSimSetControlObserver(ClientSim *cs, ControlObserverCb cb, void *ctx) {
  if (cs == NULL) return;
  cs->controlObserverCb  = cb;
  cs->controlObserverCtx = ctx;
}

void clientSimSetTransportControlObserver(ClientSim *cs, ControlObserverCb cb, void *ctx) {
  if (cs == NULL) return;
  cs->transportObserverCb  = cb;
  cs->transportObserverCtx = ctx;
}

BYTE clientSimGetPendingAllianceRequest(const ClientSim *cs) {
  if (cs == NULL) return 0xFF;
  return cs->pendingAllianceRequestFrom;
}

void clientSimClearPendingAllianceRequest(ClientSim *cs) {
  if (cs == NULL) return;
  cs->pendingAllianceRequestFrom = 0xFF;
}

/* THE shape of one line in a lobby chat log: "<name>: <message>".
 *
 * One function owns it because two sides have to agree on it. The appends
 * below write the lines; the lobby's bot-announce poll (imgui_lobby.cpp)
 * builds the same string and searches the history for it, to find out
 * whether its append actually landed before it registers the docs behind
 * that line. Written out twice, a change to one spelling would leave the
 * search quietly never matching.
 *
 * Returns the length written, or -1 when the line would not fit `cap`. */
int clientSimFormatLobbyChatLine(char *out, size_t cap, const char *name,
                                 const char *message) {
  size_t nLen, mLen;
  if (out == NULL || cap == 0) return -1;
  out[0] = '\0';
  if (name == NULL) name = "";
  if (message == NULL) message = "";
  nLen = strlen(name);
  mLen = strlen(message);
  if (nLen + 2 + mLen + 1 > cap) return -1;
  memcpy(out, name, nLen);
  out[nLen]     = ':';
  out[nLen + 1] = ' ';
  memcpy(out + nLen + 2, message, mLen);
  out[nLen + 2 + mLen] = '\0';
  return (int)(nLen + 2 + mLen);
}

/* Append "<name>: <message>" to `history` (capacity `cap`), newline-separated
 * from what is already there. Silently does nothing when the line would not
 * fit — the caller that cares whether it landed searches the history for it. */
static void clientSimAppendChatLine(char *history, size_t cap,
                                    const char *name, const char *message) {
  size_t histLen = strlen(history);
  size_t needed  = strlen(name) + 2 + strlen(message) + 2; /* "name: message\n" */
  if (histLen + needed < cap) {
    char line[LOBBY_CHAT_LINE_MAX];
    if (clientSimFormatLobbyChatLine(line, sizeof(line), name, message) < 0) {
      return;
    }
    if (histLen > 0) {
      strcat(history, "\n");
    }
    strcat(history, line);
  }
}

void clientSimAppendLobbyChat(ClientSim *cs, const char *name, const char *message) {
  clientSimAppendChatLine(cs->lobbyChatHistory, sizeof(cs->lobbyChatHistory),
                          name, message);
}

void clientSimClearLobbyChatHistory(ClientSim *cs) {
  cs->lobbyChatHistory[0] = '\0';
  cs->lobbyTeamChatHistory[0] = '\0';
}

void clientSimAppendLobbyTeamChat(ClientSim *cs, const char *name, const char *message) {
  clientSimAppendChatLine(cs->lobbyTeamChatHistory,
                          sizeof(cs->lobbyTeamChatHistory), name, message);
}

/* Default chatSendFunc: route outbound chat through clientSimSubmitCommand
 * via clientSimNetSendChat. Set as the default for every ClientSim —
 * frontends that want different behavior can override via
 * clientSimSetChatSendFunc, but the default is correct for both
 * UDP-connected humans (carrier enqueue → server CMD_CHAT arm) and
 * in-process bots (dispatcher under the mutex). fromPlayer is unused —
 * the slot is stamped either from the connection (UDP) or from
 * lctx->playerNum (local). */
void clientSimDefaultChatSend(ClientSim *cs, BYTE fromPlayer, BYTE destPlayer,
                              const char *message) {
  (void)fromPlayer;
  clientSimNetSendChat(cs, destPlayer, message);
}

void clientSimMessageSendAllPlayers(ClientSim *cs, BYTE playerNum, char *message) {
  if (cs->chatSendFunc != NULL) {
    cs->chatSendFunc(cs, playerNum, 0xFF, message);
  }
}

void clientSimMessageSendPlayer(ClientSim *cs, BYTE playerNum, BYTE destPlayer, char *message) {
  if (cs->chatSendFunc != NULL) {
    cs->chatSendFunc(cs, playerNum, destPlayer, message);
  }
}

void clientSimSendChangePlayerName(ClientSim *cs, BYTE playerNum, char *newName) {
  if (cs->nameChangeSendFunc != NULL) {
    cs->nameChangeSendFunc(newName);
  }
}

void clientSimGetPlayerName(ClientSim *csPtr, char *value, size_t valueSize) {
  if (valueSize == 0) {
    return;
  }
  if (clientSimGetGameSim(csPtr)->plyrs == NULL) {
    SDL_strlcpy(value, clientSimGetMyLastPlayerName(csPtr), valueSize);
  } else {
    playersGetPlayerName(&clientSimGetGameSim(csPtr)->plyrs,
                         clientSimGetMyPlayerNum(csPtr), value, valueSize,
                         FALSE);
  }
}

bool clientSimSetPlayerName(ClientSim *csPtr, char *value) {
  bool returnValue;              /* Value to return */

  utilStripNameReplace(value);
  /* The local player's own rename request. The server's broadcast of it is
     where the announce policy gets its say; this is the typist's own copy. */
  returnValue = playersSetPlayerName(csPtr, clientSimGetGameSim(csPtr), &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), clientSimGetMyPlayerNum(csPtr), value, FALSE, TRUE);
  if (returnValue == TRUE) {
    if (clientSimGetNetType(csPtr) != netSingle) {
      clientSimSendChangePlayerName(csPtr, clientSimGetMyPlayerNum(csPtr), value);
    }
  }
  return returnValue;
}

void clientSimRequestAlliance(ClientSim *cs, BYTE playerNum, BYTE requestTo) {
  if (cs->allianceRequestFunc != NULL) {
    cs->allianceRequestFunc(requestTo);
  }
}

void clientSimAllianceAccept(ClientSim *cs, BYTE playerNum) {
  if (cs->allianceAcceptFunc != NULL) {
    if (playersIsInUse(&cs->sim.plyrs, playerNum) == TRUE) {
      cs->allianceAcceptFunc(playerNum);
    }
  }
}

void clientSimLeaveAlliance(ClientSim *cs, BYTE playerNum) {
  if (cs->allianceLeaveFunc != NULL) {
    cs->allianceLeaveFunc();
  }
}

void clientSimSetAllowNewPlayers(ClientSim *cs, bool allow) {
  if (cs->lockToggleSendFunc != NULL) {
    cs->lockToggleSendFunc(allow);
  }
}

/* High-level send-message wrappers — build the sender topLine, locally
 * echo into the message ticker, then dispatch through the lower-level
 * transport / players_send_* fan-out. */
void clientSimSendMessageAllPlayers(ClientSim *csPtr, char *messageStr) {
  char topLine[FILENAME_MAX];       /* The message topline */

  topLine[0] = '\0';
  playersMakeMessageName(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), clientSimGetMyPlayerNum(csPtr), topLine);
  clientMessageAdd(clientSimGetMessages(csPtr), (messageType) (clientSimGetMyPlayerNum(csPtr) + PLAYER_MESSAGE_OFFSET), topLine, messageStr);
  clientSimMessageSendAllPlayers(csPtr, clientSimGetMyPlayerNum(csPtr), messageStr);
}

void clientSimSendMessageAllAllies(ClientSim *csPtr, char *messageStr) {
  char topLine[FILENAME_MAX];       /* The message topline */

  topLine[0] = '\0';
  playersMakeMessageName(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), clientSimGetMyPlayerNum(csPtr), topLine);
  clientMessageAdd(clientSimGetMessages(csPtr), (messageType) (clientSimGetMyPlayerNum(csPtr) + PLAYER_MESSAGE_OFFSET), topLine, messageStr);
  playersSendMessageAllAllies(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), messageStr);
}

void clientSimSendMessageAllNearby(ClientSim *csPtr, char *messageStr) {
  char topLine[FILENAME_MAX];       /* The message topline */

  topLine[0] = '\0';
  playersMakeMessageName(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), clientSimGetMyPlayerNum(csPtr), topLine);
  clientMessageAdd(clientSimGetMessages(csPtr), (messageType) (clientSimGetMyPlayerNum(csPtr) + PLAYER_MESSAGE_OFFSET), topLine, messageStr);
  playersSendMessageAllNearby(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), tankGetMX(&MY_TANK(csPtr)), tankGetMY(&MY_TANK(csPtr)), messageStr);
}

void clientSimSendMessageAllSelected(ClientSim *csPtr, char *messageStr) {
  playersSendMessageAllSelected(csPtr, clientSimGetGameSim(csPtr), &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), messageStr);
}

/* Local-player alliance actions — sugar over the targeted variants. */
void clientSimLeaveAllianceSelf(ClientSim *csPtr) {
  clientSimLeaveAlliance(csPtr, clientSimGetMyPlayerNum(csPtr));
}

void clientSimRequestAllianceSelected(ClientSim *csPtr) {
  playersRequestAlliance(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr));
}

/* Players-panel selection helpers — thread gameSim->plyrs + the local
 * player num through to the underlying players* API. */
void clientSimTogglePlayerCheckState(ClientSim *csPtr, BYTE playerNum) {
  playersToggleCheckedState(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), playerNum, FALSE);
}

void clientSimCheckAllNonePlayers(ClientSim *csPtr, bool isChecked) {
  playersCheckAllNone(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), isChecked, FALSE);
}

void clientSimCheckAlliedPlayers(ClientSim *csPtr) {
  playersCheckAllies(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), FALSE);
}

void clientSimCheckNearbyPlayers(ClientSim *csPtr) {
  playersCheckNearbyPlayers(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), tankGetMX(&MY_TANK(csPtr)), tankGetMY(&MY_TANK(csPtr)), FALSE);
}

int clientSimGetNumCheckedPlayers(ClientSim *csPtr) {
  return playersGetNumChecked(&clientSimGetGameSim(csPtr)->plyrs);
}

int clientSimGetNumAllies(ClientSim *csPtr) {
  return playersGetNumAllies(&clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr));
}

int clientSimGetNumNearbyTanks(ClientSim *csPtr) {
  return playersNumNearbyPlayers(&clientSimGetGameSim(csPtr)->plyrs, tankGetMX(&MY_TANK(csPtr)), tankGetMY(&MY_TANK(csPtr)));
}

/* Tank preferences (per-instance) — operate on the local player's tank */
bool clientSimGetTankAutoSlowdown(ClientSim *cs) {
  return tankGetAutoSlowdown(&MY_TANK(cs));
}

void clientSimSetTankAutoSlowdown(ClientSim *cs, bool useSlowdown) {
  tankSetAutoSlowdown(&MY_TANK(cs), useSlowdown);
}

bool clientSimGetTankAutoHideGunsight(ClientSim *cs) {
  return tankGetAutoHideGunsight(&MY_TANK(cs));
}

void clientSimSetTankAutoHideGunsight(ClientSim *cs, bool useAutohide) {
  tankSetAutoHideGunsight(&MY_TANK(cs), useAutohide);
}

void clientSimSetGunsight(ClientSim *cs, bool shown) {
  tankSetGunsight(&cs->sim, &MY_TANK(cs), shown);
}

BYTE clientSimGetTank256Dir(ClientSim *cs) {
  return tankGet256Dir(&MY_TANK(cs));
}

int clientSimGetMyTankDeathWait(ClientSim *cs) {
  if (cs == NULL) return 0;
  return tankGetDeathWait(&MY_TANK(cs));
}

int clientSimGetMyTankLastDeath(ClientSim *cs) {
  if (cs == NULL) return 0;
  return tankGetLastTankDeath(&MY_TANK(cs));
}

bool clientSimIsMyTankDeathBlackout(ClientSim *cs) {
  if (cs == NULL || MY_TANK(cs) == NULL || clientSimIsMyTankAlive(cs)) {
    return false;
  }
  return overviewMapDeathBlackout(clientSimGetMyTankDeathWait(cs),
                                  clientSimGetMyTankLastDeath(cs));
}

/* Game info (per-instance) */
bool clientSimGetAllowHiddenMines(ClientSim *cs) {
  return minesGetAllowHiddenMines(&clientSimGetGameSim(cs)->mns);
}

BYTE clientSimGetNumPlayers(ClientSim *cs) {
  return playersGetNumPlayers(&clientSimGetGameSim(cs)->plyrs);
}

gameType clientSimGetGameType(const ClientSim *cs) {
  return clientSimGetGameSim((ClientSim *)cs)->game;
}

uint16_t clientSimGetPlayerPing(ClientSim *cs, BYTE playerNum) {
  return playersGetPing(&clientSimGetGameSim(cs)->plyrs, playerNum);
}

PingBand clientSimGetPlayerPingBand(ClientSim *cs, BYTE playerNum) {
  if (cs == NULL || playerNum >= MAX_TANKS) {
    return PING_BAND_NONE;
  }
  return pingDisplayBand(&cs->displayPing[playerNum]);
}

void clientSimResetPlayerDisplayPing(ClientSim *cs, BYTE playerNum) {
  if (cs != NULL && playerNum < MAX_TANKS) {
    pingDisplayReset(&cs->displayPing[playerNum]);
  }
}

uint8_t clientSimGetPlayerClientFlags(ClientSim *cs, BYTE playerNum) {
  return playersGetClientFlags(&clientSimGetGameSim(cs)->plyrs, playerNum);
}

uint8_t clientSimGetPlayerClientType(ClientSim *cs, BYTE playerNum) {
  return playersGetClientType(&clientSimGetGameSim(cs)->plyrs, playerNum);
}

void clientSimGetPlayerLocation(ClientSim *cs, BYTE playerNum, char *dest,
                                size_t destSize) {
  playersGetPlayerLocation(&clientSimGetGameSim(cs)->plyrs, playerNum, dest,
                           destSize);
}

uint8_t clientSimGetPlayerAccountFlags(ClientSim *cs, BYTE playerNum) {
  return playersGetAccountFlags(&clientSimGetGameSim(cs)->plyrs, playerNum);
}

bool clientSimGetPlayerNameOf(ClientSim *cs, BYTE playerNum, char *dest,
                              size_t destSize) {
  if (dest == NULL || destSize == 0) return false;
  dest[0] = '\0';
  if (cs == NULL || playerNum >= MAX_TANKS) return false;
  players plrs = clientSimGetGameSim(cs)->plyrs;
  if (plrs == NULL || plrs->item[playerNum].inUse != TRUE) return false;
  SDL_strlcpy(dest, plrs->item[playerNum].playerName, destSize);
  return true;
}

void clientSimGetPlayerCountryCode(ClientSim *cs, BYTE playerNum, char *dest) {
  playersGetCountryCode(&clientSimGetGameSim(cs)->plyrs, playerNum, dest);
}

bool clientSimIsPlayerAlly(ClientSim *cs, BYTE playerA, BYTE playerB) {
  return playersIsAllie(&clientSimGetGameSim(cs)->plyrs, playerA, playerB);
}


void netGetStats(ClientSim *cs, char *status, int *ping, int *ppsec, int *retrans) {
  if (cs->netStat == netFailed) {
    strcpy(status, langGetText(NET_STATUS_FAILED));
  } else {
    strcpy(status, langGetText(NET_STATUS_OK));
  }
  *ping = 0;
  *ppsec = 0;
  *retrans = 0;
}

void netGetServerAddressStr(ClientSim *cs, char *dest) {
  if (cs->networkGameType == netUdp) {
    strcpy(dest, "Network Game");
  } else {
    strcpy(dest, NET_SINGLE_PLAYER_GAME);
  }
}

void netGetOurAddressStr(ClientSim *cs, char *dest) {
  if (cs->networkGameType == netUdp) {
    dest[0] = '\0';
  } else {
    strcpy(dest, NET_SINGLE_PLAYER_GAME);
  }
}

void netSecond(void) {
  /* no-op — old ring protocol timing removed */
}

void netSendTrackerUpdate(void) {
  /* no-op — tracker update removed */
}

/* Alliance dialog window — created/destroyed with network lifecycle */
static void *dlgAllianceWnd = NULL;

bool netSetup(ClientSim *cs, netType value, unsigned short myPort, char *targetIp, unsigned short targetPort, char *password, bool usCreate, char *trackerAddr, unsigned short trackerPort, bool useTracker, bool wantRejoin, bool useWinboloNet, const char *wbnApiToken, const char *wbnServerKey) {
  cs->networkGameType = value;
  cs->netStat = netRunning;
  dlgAllianceWnd = dialogAllianceCreate();

  if (value == netUdp) {
    dnsLookupsCreate(cs);
  }
  return TRUE;
}

void netDestroy(ClientSim *cs) {
  if (dlgAllianceWnd != NULL) {
    dialogAllianceDestroy(dlgAllianceWnd);
    dlgAllianceWnd = NULL;
  }
  if (cs->networkGameType == netUdp) {
    dnsLookupsDestroy();
  }
  if (winbolonetIsRunning()) {
    winbolonetDestroy(FALSE);
  }
  cs->networkGameType = netNone;
  cs->netStat = netRunning;
  cs->chatSendFunc = NULL;
  cs->nameChangeSendFunc = NULL;
  cs->allianceRequestFunc = NULL;
  cs->allianceAcceptFunc = NULL;
  cs->allianceLeaveFunc = NULL;
  cs->lockToggleSendFunc = NULL;
}

/* DNS lookup completion callback — called from the dns_lookups.c thread.
 * Stores the reverse-DNS of the server address for the lobby / net-info UI
 * (visual only; the connected host is never changed). The lookup thread passes
 * host == ip when no PTR record exists, which we record as "no name". Guarded
 * by the client mutex so the GUI thread reading these fields can't tear. */
void netProcessedDnsLookup(ClientSim *cs, char *ip, char *host) {
  clientMutexWaitFor();
  strncpy(cs->serverHostResultIp, ip, sizeof(cs->serverHostResultIp) - 1);
  cs->serverHostResultIp[sizeof(cs->serverHostResultIp) - 1] = '\0';
  if (host != NULL && strcmp(host, ip) != 0) {
    strncpy(cs->serverHostName, host, sizeof(cs->serverHostName) - 1);
    cs->serverHostName[sizeof(cs->serverHostName) - 1] = '\0';
  } else {
    cs->serverHostName[0] = '\0'; /* address has no PTR record */
  }
  clientMutexRelease();
}

void clientSimRequestServerHostname(ClientSim *cs, const char *ip) {
  bool needRequest = false;
  if (cs == NULL || ip == NULL || ip[0] == '\0') {
    return;
  }
  clientMutexWaitFor();
  /* Debounce on the last-requested IP. On a new address, clear any cached
   * result so a stale name isn't shown for the new server while the lookup
   * is in flight. */
  if (strcmp(cs->serverHostReqIp, ip) != 0) {
    strncpy(cs->serverHostReqIp, ip, sizeof(cs->serverHostReqIp) - 1);
    cs->serverHostReqIp[sizeof(cs->serverHostReqIp) - 1] = '\0';
    cs->serverHostResultIp[0] = '\0';
    cs->serverHostName[0] = '\0';
    needRequest = true;
  }
  clientMutexRelease();
  if (needRequest) {
    dnsLookupsAddRequest((char *)ip, NULL);
  }
}

bool clientSimGetServerHostname(ClientSim *cs, const char *ip, char *out,
                                size_t outLen) {
  bool ok = false;
  if (out == NULL || outLen == 0 || ip == NULL) {
    return false;
  }
  clientMutexWaitFor();
  if (cs->serverHostName[0] != '\0' &&
      strcmp(cs->serverHostResultIp, ip) == 0) {
    strncpy(out, cs->serverHostName, outLen - 1);
    out[outLen - 1] = '\0';
    ok = true;
  }
  clientMutexRelease();
  return ok;
}

/* ================================================================
 * Read accessors — see header for the contract.
 * ================================================================ */

bool clientSimIsRunning(const ClientSim *cs)              { return cs->running; }
bool clientSimIsBot(const ClientSim *cs)                  { return cs->isBot; }
bool clientSimIsInPillView(const ClientSim *cs)           { return cs->viewport.viewKind == VIEW_KIND_PILL; }
bool clientSimIsInItemView(const ClientSim *cs)           { return cs->viewport.viewKind != VIEW_KIND_TANK; }
uint8_t clientSimGetViewKind(const ClientSim *cs)         { return cs->viewport.viewKind; }
BYTE clientSimGetViewTarget(const ClientSim *cs)          { return cs->viewport.viewTarget; }
bool clientSimIsNeedScreenReCalc(const ClientSim *cs)     { return cs->viewport.needRecalc; }
bool clientSimIsInLobby(const ClientSim *cs)              { return cs->inLobby; }
bool clientSimIsRoundOver(const ClientSim *cs) {
  return cs->inLobby || cs->netStat == netLobby ||
         cs->netStat == netLobbyCountdown;
}
bool clientSimIsMapDownloadComplete(const ClientSim *cs)  { return cs->mapDownloadComplete; }

uint8_t clientSimGetMapDownloadPercent(const ClientSim *cs) {
    if (cs == NULL || !cs->hasTransport) return 0;
    if (!cs->isUdpTransport) return 100;
    return transportUdpClientGetMapDownloadPercent((Transport *)&cs->transport);
}
bool clientSimIsMapSkipAvailable(const ClientSim *cs)     { return cs->mapSkipAvailable; }
bool clientSimIsLobbyAvailable(const ClientSim *cs)       { return cs->lobbyAvailable; }
bool clientSimIsMapSkipMyVote(const ClientSim *cs)        { return cs->mapSkipMyVote; }
bool clientSimIsLobbyHiddenMines(const ClientSim *cs)     { return cs->lobbyHiddenMines; }
bool clientSimIsLobbyPillsStartHeated(const ClientSim *cs) { return cs ? cs->lobbyPillsStartHeated : false; }
uint8_t clientSimGetLobbyHeatedPillCount(const ClientSim *cs) { return cs ? cs->lobbyHeatedPillCount : 0; }
uint8_t clientSimGetPausesPerPlayer(const ClientSim *cs) { return cs ? cs->lobbyPausesPerPlayer : 0; }
/* The one place the stored negative is turned back into the positive
 * question every caller actually asks. A server that never sends the byte
 * leaves lobbySmartPingsOff false, so it reads as allowed. */
bool clientSimIsLobbyAllowSmartPings(const ClientSim *cs) { return cs ? !cs->lobbySmartPingsOff : true; }
/* The same turn round for the mods, and the same reason: a server that
 * never sends the byte leaves lobbyModsOff false, so it reads as composing
 * them, which is what every server did before the setting existed. */
bool clientSimGetLobbyModsEnabled(const ClientSim *cs)   { return cs ? !cs->lobbyModsOff : true; }
bool clientSimIsBalanceProposalActive(const ClientSim *cs){ return cs->balanceProposalActive; }
uint64_t clientSimGetLastBalanceProposalArrivedMs(const ClientSim *cs) {
    return cs ? cs->lastBalanceProposalArrivedMs : 0;
}
uint64_t clientSimGetLastBalanceFailedMs(const ClientSim *cs) {
    return cs ? cs->lastBalanceFailedMs : 0;
}
uint8_t  clientSimGetLastBalanceFailedReason(const ClientSim *cs) {
    return cs ? cs->lastBalanceFailedReason : 0;
}
bool clientSimIsLabelOwnTank(const ClientSim *cs)         { return cs->labelOwnTank; }

buildSelect clientSimGetCurrentBuildSelect(const ClientSim *cs) { return cs->currentBuildSelect; }
gameType    clientSimGetLobbyGameType(const ClientSim *cs)      { return cs->lobbyGameType; }
labelLen    clientSimGetLabelMessage(const ClientSim *cs)       { return cs->labelMessage; }
labelLen    clientSimGetLabelTankLabel(const ClientSim *cs)     { return cs->labelTankLabel; }

BYTE     clientSimGetMyPlayerNum(const ClientSim *cs)       { return cs->myPlayerNum; }
bool     clientSimIsSpectator(const ClientSim *cs)         { return cs->isSpectator; }
BYTE     clientSimGetXOffset(const ClientSim *cs)           { return cs->viewport.xOffset; }
BYTE     clientSimGetYOffset(const ClientSim *cs)           { return cs->viewport.yOffset; }
int      clientSimGetSubPosX(const ClientSim *cs)           { return (int)cs->scroll.subPosX; }
int      clientSimGetSubPosY(const ClientSim *cs)           { return (int)cs->scroll.subPosY; }
BYTE     clientSimGetPillViewX(const ClientSim *cs)         { return cs->viewport.viewX; }
BYTE     clientSimGetPillViewY(const ClientSim *cs)         { return cs->viewport.viewY; }
BYTE     clientSimGetPendingBuildAction(const ClientSim *cs){ return cs->pendingBuildAction; }
BYTE     clientSimGetPendingBuildX(const ClientSim *cs)     { return cs->pendingBuildX; }
BYTE     clientSimGetPendingBuildY(const ClientSim *cs)     { return cs->pendingBuildY; }
int      clientSimGetCursorPosX(const ClientSim *cs)        { return cs->viewport.cursorPosX; }
int      clientSimGetCursorPosY(const ClientSim *cs)        { return cs->viewport.cursorPosY; }
int      clientSimGetGmeStartDelay(const ClientSim *cs)     { return cs->gmeStartDelay; }
int      clientSimGetCountdownSeconds(const ClientSim *cs)  { return cs->countdownSeconds; }
int      clientSimGetServerShellCount(const ClientSim *cs)  { return cs->serverShellCount; }
int      clientSimGetPredictedShellCount(const ClientSim *cs){ return cs->predictedShellCount; }
int      clientSimGetProjectedShellCount(const ClientSim *cs){ return cs->projectedShellCount; }
int      clientSimGetBrainEventCount(const ClientSim *cs)   { return cs->brainEventCount; }
int32_t  clientSimGetGmeLength(const ClientSim *cs)         { return cs->gmeLength; }
int32_t  clientSimGetLobbyTimeLimit(const ClientSim *cs)    { return cs->lobbyTimeLimit; }
uint8_t  clientSimGetLobbyAiType(const ClientSim *cs)       { return cs->lobbyAiType; }
uint8_t  clientSimGetLobbyPillCount(const ClientSim *cs)    { return cs->lobbyPillCount; }
uint8_t  clientSimGetLobbyBaseCount(const ClientSim *cs)    { return cs->lobbyBaseCount; }
uint8_t  clientSimGetLobbyStartCount(const ClientSim *cs)   { return cs->lobbyStartCount; }
uint8_t  clientSimGetBrainLastAssistMsg(const ClientSim *cs){ return cs->brainLastAssistMsg; }
uint32_t clientSimGetLastServerTick(const ClientSim *cs)    { return cs->lastServerTick; }
unsigned short clientSimGetServerPort(const ClientSim *cs)  { return cs->serverPort; }
time_t   clientSimGetTimeStart(const ClientSim *cs)         { return cs->timeStart; }

const char *clientSimGetMapName(const ClientSim *cs)          { return cs->mapName; }
const char *clientSimGetLobbyChatHistory(const ClientSim *cs) { return cs->lobbyChatHistory; }
const char *clientSimGetLobbyTeamChatHistory(const ClientSim *cs) { return cs->lobbyTeamChatHistory; }
const char *clientSimGetMyLastPlayerName(const ClientSim *cs) { return cs->myLastPlayerName; }

const ClientLobbySlot *clientSimGetLobbySlot(const ClientSim *cs, BYTE n) {
  if (n >= 16) return NULL;
  return &cs->lobbySlots[n];
}

const ClientPlayerStats *clientSimGetPlayerStats(const ClientSim *cs,
                                                 BYTE playerNum) {
  if (cs == NULL || playerNum >= MAX_TANKS) return NULL;
  return &cs->liveStats[playerNum];
}

const ClientSpectatorSlot *clientSimGetSpectatorSlot(const ClientSim *cs, uint8_t idx) {
  if (idx >= MAX_SPECTATORS) return NULL;
  return &cs->spectatorSlots[idx];
}

const ClientBotHostRow *clientSimGetBotHostRow(const ClientSim *cs, uint8_t idx) {
  if (cs == NULL || idx >= CLIENT_BOT_HOST_ROWS) return NULL;
  return &cs->botHostRows[idx];
}

int clientSimBotHostRowsNoBots(const ClientSim *cs, uint8_t *idx, int cap) {
  int i, n = 0;
  if (cs == NULL || idx == NULL) return 0;
  for (i = 0; i < CLIENT_BOT_HOST_ROWS && n < cap; i++) {
    const ClientBotHostRow *r = &cs->botHostRows[i];
    if (i == CLIENT_BOT_HOST_SERVER_ROW || !r->connected) continue;
    if (r->seats != 0 || r->used != 0) continue;
    idx[n++] = (uint8_t)i;
  }
  return n;
}

bool clientSimGameHasBot(const ClientSim *cs) {
  int i;
  if (cs == NULL) return false;
  for (i = 0; i < 16; i++) {
    if (cs->lobbySlots[i].connected && cs->lobbySlots[i].isBot) return true;
  }
  for (i = 0; i < CLIENT_BOT_HOST_ROWS; i++) {
    const ClientBotHostRow *r = &cs->botHostRows[i];
    if (r->connected && (r->seats != 0 || r->used != 0)) return true;
  }
  return false;
}

bool clientSimGetBotTiming(const ClientSim *cs, OverrunRecord *out) {
  uint8_t bytes[OVERRUN_RECORD_MAX_BYTES];
  uint16_t len;
  if (cs == NULL || out == NULL) return false;
  len = cs->botTimingLen;
  if (len == 0 || len > sizeof(bytes)) return false;
  memcpy(bytes, cs->botTimingBytes, len);
  return overrunRecordDecode(bytes, (int)len, out);
}

bool clientSimGetBotHostTicket(const ClientSim *cs, uint8_t *player,
                               uint8_t *ticket, char *brain, uint32_t *gen) {
  if (cs == NULL || !cs->botHostTicketValid) return false;
  if (player != NULL) *player = cs->botHostTicketPlayer;
  if (ticket != NULL) memcpy(ticket, cs->botHostTicket, BOT_HOST_TICKET_LEN);
  if (brain != NULL) {
    SDL_strlcpy(brain, cs->botHostTicketBrain, BOT_HOST_BRAIN_NAME_LEN);
  }
  if (gen != NULL) *gen = cs->botHostTicketGen;
  return true;
}

void clientSimSetNoFrontEnd(ClientSim *cs, bool v) {
  if (cs != NULL) cs->noFrontEnd = v;
}

bool clientSimGetNoFrontEnd(const ClientSim *cs) {
  return cs != NULL && cs->noFrontEnd;
}

bool clientSimBotHostSyncing(const ClientSim *cs, int *percent) {
  bool any = false;
  int low = 100;
  int i;
  if (cs != NULL) {
    for (i = 0; i < CLIENT_BOT_HOST_ROWS; i++) {
      const ClientBotHostRow *r = &cs->botHostRows[i];
      if (!r->connected || r->state != BOT_HOST_SYNC_SYNCING) continue;
      any = true;
      if (r->percent < low) low = r->percent;
    }
  }
  if (percent != NULL) *percent = any ? low : 100;
  return any;
}

const ScnPanelList *clientSimGetScnPanel(const ClientSim *cs, uint8_t id) {
  uint8_t owner;
  if (cs == NULL || id >= SCN_PANEL_IDS) return NULL;
  /* The lowest script whose list has something in it, so a scenario that
     cleared its panel does not hide a mod's that is still drawing. */
  for (owner = 0; owner < SCN_PANEL_OWNERS; owner++) {
    if (cs->scnPanelValid[id][owner] && cs->scnPanels[id][owner].count > 0) {
      return &cs->scnPanels[id][owner];
    }
  }
  /* Every list is empty: the lowest cleared one, so a caller still tells a
     cleared panel from one nothing has sent. */
  for (owner = 0; owner < SCN_PANEL_OWNERS; owner++) {
    if (cs->scnPanelValid[id][owner]) return &cs->scnPanels[id][owner];
  }
  return NULL;
}

const ScnPanelList *clientSimGetScnPanelOf(const ClientSim *cs, uint8_t id,
                                           uint8_t owner) {
  if (cs == NULL || id >= SCN_PANEL_IDS || owner >= SCN_PANEL_OWNERS) {
    return NULL;
  }
  if (!cs->scnPanelValid[id][owner]) return NULL;
  return &cs->scnPanels[id][owner];
}

uint32_t clientSimGetScnPanelRejectCount(const ClientSim *cs) {
  return cs ? cs->scnPanelRejects : 0;
}

/* The newest line held, or NULL for none. */
static const ClientScnAnnounce *clientSimScnAnnounceNewest(
    const ClientSim *cs) {
  if (cs == NULL || cs->scnAnnounceCount == 0) return NULL;
  return &cs->scnAnnounces[cs->scnAnnounceCount - 1];
}

const char *clientSimGetScnAnnounce(const ClientSim *cs, uint16_t *outTicks,
                                    uint32_t *outArrivedTick) {
  const ClientScnAnnounce *a = clientSimScnAnnounceNewest(cs);
  if (a == NULL) return NULL;
  if (outTicks != NULL) *outTicks = a->ticks;
  if (outArrivedTick != NULL) *outArrivedTick = a->arrivedTick;
  return a->text;
}

bool clientSimGetScnAnnouncePos(const ClientSim *cs, uint8_t *outX,
                                uint8_t *outY) {
  const ClientScnAnnounce *a = clientSimScnAnnounceNewest(cs);
  if (a == NULL || a->hasPos == 0) return false;
  if (outX != NULL) *outX = a->posX;
  if (outY != NULL) *outY = a->posY;
  return true;
}

int clientSimGetScnAnnounceCount(const ClientSim *cs) {
  return (cs != NULL) ? (int)cs->scnAnnounceCount : 0;
}

const ClientScnAnnounce *clientSimGetScnAnnounceAt(const ClientSim *cs,
                                                   int i) {
  if (cs == NULL || i < 0 || i >= (int)cs->scnAnnounceCount) return NULL;
  return &cs->scnAnnounces[i];
}

/* Takes line i out of the stack, closing the gap so the rest keep their
   order. */
static void clientSimScnAnnounceRemove(ClientSim *cs, int i) {
  int n = (int)cs->scnAnnounceCount;
  if (i < 0 || i >= n) return;
  if (i < n - 1) {
    memmove(&cs->scnAnnounces[i], &cs->scnAnnounces[i + 1],
            (size_t)(n - 1 - i) * sizeof(cs->scnAnnounces[0]));
  }
  memset(&cs->scnAnnounces[n - 1], 0, sizeof(cs->scnAnnounces[0]));
  cs->scnAnnounceCount = (uint8_t)(n - 1);
}

/* True when a and b read the same once each run of digits (with any '.'
   inside it) is taken as one number, whatever its value: "dying in 8.3 s"
   and "dying in 10.0 s" are the same line, counted down. */
static bool clientSimScnAnnounceSameShape(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
      while (isdigit((unsigned char)*a) ||
             (*a == '.' && isdigit((unsigned char)a[1]))) {
        a++;
      }
      while (isdigit((unsigned char)*b) ||
             (*b == '.' && isdigit((unsigned char)b[1]))) {
        b++;
      }
      continue;
    }
    if (*a != *b) return false;
    a++;
    b++;
  }
  return *a == *b;
}

void clientSimScnAnnouncePush(ClientSim *cs, const char *text, uint16_t ticks,
                              uint32_t nowTick, bool hasPos, uint8_t posX,
                              uint8_t posY) {
  ClientScnAnnounce *a;
  int                i;
  int                same = -1;

  if (cs == NULL) return;
  if (text == NULL || text[0] == '\0') {
    memset(cs->scnAnnounces, 0, sizeof(cs->scnAnnounces));
    cs->scnAnnounceCount = 0;
    return;
  }
  /* Lines whose time is up go first. Walked from the top so a removal does
     not skip the next line. While a popup holds the lines their clocks
     stopped when the hold began. */
  for (i = (int)cs->scnAnnounceCount - 1; i >= 0; i--) {
    const ClientScnAnnounce *h = &cs->scnAnnounces[i];
    const uint32_t clock =
        (cs->scnAnnounceHeld && nowTick > cs->scnAnnounceHoldStart)
            ? cs->scnAnnounceHoldStart : nowTick;
    const uint32_t elapsed =
        (clock > h->arrivedTick) ? (clock - h->arrivedTick) : 0u;
    if (elapsed >= (uint32_t)h->ticks) {
      clientSimScnAnnounceRemove(cs, i);
    }
  }
  /* A line already held with the same text, or the same text with other
     numbers in it (a countdown sent every frame), is written over where it
     stands rather than stacked again. */
  for (i = 0; i < (int)cs->scnAnnounceCount; i++) {
    if (clientSimScnAnnounceSameShape(cs->scnAnnounces[i].text, text)) {
      same = i;
      break;
    }
  }
  if (same >= 0) {
    a = &cs->scnAnnounces[same];
    memset(a, 0, sizeof(*a));
    SDL_strlcpy(a->text, text, sizeof(a->text));
    a->ticks       = ticks;
    a->arrivedTick = nowTick;
    a->hasPos      = hasPos ? 1u : 0u;
    a->posX        = posX;
    a->posY        = posY;
    return;
  }
  if (cs->scnAnnounceCount >= SCN_ANNOUNCE_STACK_MAX) {
    clientSimScnAnnounceRemove(cs, 0);
  }
  a = &cs->scnAnnounces[cs->scnAnnounceCount];
  memset(a, 0, sizeof(*a));
  SDL_strlcpy(a->text, text, sizeof(a->text));
  a->ticks       = ticks;
  a->arrivedTick = nowTick;
  a->hasPos      = hasPos ? 1u : 0u;
  a->posX        = posX;
  a->posY        = posY;
  cs->scnAnnounceCount++;
}

void clientSimScnAnnounceHold(ClientSim *cs, bool hold, uint32_t nowTick) {
  int i;
  if (cs == NULL || hold == cs->scnAnnounceHeld) return;
  if (hold) {
    cs->scnAnnounceHeld      = true;
    cs->scnAnnounceHoldStart = nowTick;
    return;
  }
  /* The hold ends: each line still up at the start of the hold moves on by
     the time the hold took, so it keeps what it had left; a line that came
     in during the hold starts now. A line already out stays out. */
  for (i = 0; i < (int)cs->scnAnnounceCount; i++) {
    ClientScnAnnounce *a     = &cs->scnAnnounces[i];
    const uint32_t     start = cs->scnAnnounceHoldStart;
    if (a->arrivedTick >= start) {
      a->arrivedTick = nowTick;
    } else if (start - a->arrivedTick < (uint32_t)a->ticks &&
               nowTick > start) {
      a->arrivedTick += nowTick - start;
    }
  }
  cs->scnAnnounceHeld      = false;
  cs->scnAnnounceHoldStart = 0;
}

bool clientSimScnAnnounceIsHeld(const ClientSim *cs) {
  return cs != NULL && cs->scnAnnounceHeld;
}

const char *clientSimGetScnStatus(const ClientSim *cs, uint32_t *outEndsAt) {
  if (outEndsAt != NULL) *outEndsAt = SCN_STATUS_NO_COUNTDOWN;
  if (cs == NULL || cs->scnStatusText[0] == '\0') return NULL;
  if (outEndsAt != NULL) *outEndsAt = cs->scnStatusEndsAt;
  return cs->scnStatusText;
}

bool clientSimTakeScnPopup(ClientSim *cs, char *out, size_t outCap) {
  if (cs == NULL || out == NULL || outCap == 0) return false;
  if (cs->scnPopupCount == 0) return false;
  SDL_strlcpy(out, cs->scnPopups[cs->scnPopupHead], outCap);
  cs->scnPopups[cs->scnPopupHead][0] = '\0';
  cs->scnPopupHead = (uint8_t)((cs->scnPopupHead + 1u) % SCN_POPUP_QUEUE_MAX);
  cs->scnPopupCount--;
  return true;
}

const ClientScnMarker *clientSimGetScnMarker(const ClientSim *cs, uint8_t id) {
  if (cs == NULL || id >= SCN_MARKERS_MAX) return NULL;
  return &cs->scnMarkers[id];
}

const ClientScnScore *clientSimGetScnPlayerScore(const ClientSim *cs, BYTE slot) {
  if (cs == NULL || slot >= MAX_TANKS) return NULL;
  return &cs->scnPlayerScores[slot];
}

const ClientScnScore *clientSimGetScnTeamScore(const ClientSim *cs, BYTE team) {
  if (cs == NULL || team >= MAX_TANKS) return NULL;
  return &cs->scnTeamScores[team];
}

BYTE clientSimGetLobbyNumConnected(const ClientSim *cs) {
  if (cs == NULL) return 0;
  BYTE count = 0;
  for (BYTE i = 0; i < 16; i++) {
    if (cs->lobbySlots[i].connected) count++;
  }
  return count;
}

PlayerBitMap clientSimGetVoiceTalkingMap(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return cs->voiceTalkingMap;
}

bool clientSimGetVoiceEveryone(const ClientSim *cs) {
  if (cs == NULL) return false;
  return cs->voiceEveryoneInRound;
}

uint8_t clientSimGetServerPauseFlags(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return cs->serverPauseFlags;
}

uint8_t clientSimGetServerPauseReason(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return cs->serverPauseReason;
}

uint8_t clientSimGetServerPauseWho(const ClientSim *cs) {
  if (cs == NULL) return SIM_PAUSE_WHO_NONE;
  return cs->serverPauseWho;
}

uint8_t clientSimGetServerPausesPerPlayer(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return cs->serverPausesPerPlayer;
}

uint8_t clientSimGetPausesLeftOf(const ClientSim *cs, uint8_t slot) {
  if (cs == NULL || slot >= MAX_TANKS) return 0;
  return cs->serverPausesLeft[slot];
}

uint8_t clientSimGetMyPausesLeft(const ClientSim *cs) {
  if (cs == NULL || cs->isSpectator) return 0;
  return clientSimGetPausesLeftOf(cs, cs->myPlayerNum);
}

/* The whole seconds left of a time that had totalMs left when the pause
 * event arrived, nowMs later; rounded up, so it reads 0 only once the time
 * is over, and never below 0. A nowMs before the arrival counts as no time
 * gone. */
static uint32_t pauseSecondsLeft(const ClientSim *cs, uint64_t totalMs,
                                 uint64_t nowMs) {
  uint64_t gone = nowMs > cs->serverPauseArrivedMs
                      ? nowMs - cs->serverPauseArrivedMs : 0;
  if (gone >= totalMs) return 0;
  return (uint32_t)((totalMs - gone + 999u) / 1000u);
}

uint32_t clientSimGetServerPauseSecondsLeft(const ClientSim *cs, uint64_t nowMs) {
  if (cs == NULL) return 0;
  return pauseSecondsLeft(cs, (uint64_t)cs->serverPauseTimeLeftSec * 1000u, nowMs);
}

uint32_t clientSimGetServerPauseCountdown(const ClientSim *cs, uint64_t nowMs) {
  if (cs == NULL) return 0;
  return pauseSecondsLeft(cs, (uint64_t)cs->serverPauseCountdownSec * 1000u, nowMs);
}

uint32_t clientSimGetServerPauseCooldown(const ClientSim *cs, uint64_t nowMs) {
  if (cs == NULL) return 0;
  return pauseSecondsLeft(cs, (uint64_t)cs->serverPauseCooldownSec * 1000u, nowMs);
}

uint32_t clientSimGetServerPauseOthersResumeIn(const ClientSim *cs, uint64_t nowMs) {
  /* The time a player's pause had run when the event was sent is the
   * longest pause less the time it had left. The server rounds its time
   * left up, so this is at most the true time run, and the wait shown never
   * ends before the server takes another player's resume. timeLeftSec is 0
   * with no player's pause on and once its countdown has started. */
  if (cs == NULL || cs->serverPauseTimeLeftSec == 0) return 0;
  int64_t ranSec = (int64_t)SIM_TIMEOUT_MAX_SECONDS - (int64_t)cs->serverPauseTimeLeftSec;
  int64_t waitSec = (int64_t)SIM_TIMEOUT_OTHERS_RESUME_SECONDS - ranSec;
  if (waitSec <= 0) return 0;
  return pauseSecondsLeft(cs, (uint64_t)waitSec * 1000u, nowMs);
}

bool clientSimIsMapSkipVote(const ClientSim *cs, BYTE n) {
  if (n >= 16) return false;
  return cs->mapSkipVotes[n];
}

static int clientGameVoteIdx(uint8_t kind) {
  if (kind == GAME_VOTE_KIND_BACK_TO_LOBBY) return 0;
  if (kind == GAME_VOTE_KIND_SURRENDER)     return 1;
  return -1;
}

bool clientSimGetGameVote(const ClientSim *cs, uint8_t kind,
                          ClientGameVoteSnapshot *out) {
  if (!cs || !out) return false;
  int idx = clientGameVoteIdx(kind);
  if (idx < 0) return false;
  const struct ClientGameVote *gv = &cs->gameVotes[idx];
  out->kind             = gv->kind ? gv->kind : kind;
  out->active           = gv->active;
  out->triggerSrc       = gv->triggerSrc;
  out->teamId           = gv->teamId;
  out->threshold        = gv->threshold;
  out->yesCount         = gv->yesCount;
  out->noCount          = gv->noCount;
  out->eligibleCount    = gv->eligibleCount;
  out->secondsRemaining = gv->secondsRemaining;
  out->votes            = gv->votes;
  out->widgetVisible    = gv->widgetVisible;
  out->concludedAtMs    = gv->concludedAtMs;
  return true;
}

bool clientSimMayAnswerGameVote(const ClientSim *cs, uint8_t kind,
                                uint8_t teamId) {
  if (!cs) return false;
  if (kind != GAME_VOTE_KIND_SURRENDER) return true;
  /* A spectator has no slot and no team, so it is never part of a
   * surrender electorate. Guard explicitly — myPlayerNum is a stale
   * player index for a spectator, not an empty one. */
  if (cs->isSpectator) return false;
  BYTE me = cs->myPlayerNum;
  if (me >= MAX_TANKS) return false;
  BYTE myTeam = cs->lobbySlots[me].teamNumber;
  return myTeam != 0 && myTeam == teamId;
}

void clientSimSetGameVoteWidgetVisible(ClientSim *cs, uint8_t kind, bool visible) {
  if (!cs) return;
  int idx = clientGameVoteIdx(kind);
  if (idx < 0) return;
  cs->gameVotes[idx].widgetVisible = visible;
}

/* Stub kept so the public declaration stays linkable. Client-side
 * countdown rendering didn't work in this build's render-loop
 * topology (in-game loop exits as soon as gameOver fires when
 * cs->inLobby is already latched true). The countdown is now
 * server-driven again via transportUdpServerSendServerMessage. */
void clientSimTickLobbyReturnCountdown(ClientSim *cs) {
  (void)cs;
}

bool clientSimGameVoteMyVote(const ClientSim *cs, uint8_t kind) {
  if (!cs) return false;
  int idx = clientGameVoteIdx(kind);
  if (idx < 0) return false;
  BYTE me = cs->myPlayerNum;
  if (me >= 16) return false;
  return (cs->gameVotes[idx].votes & (uint16_t)(1u << me)) != 0;
}

uint8_t clientSimGetReturnToLobbySecs(const ClientSim *cs) {
  return cs ? cs->lastReturnToLobbySecs : 0;
}

uint8_t clientSimGetBalanceProposal(const ClientSim *cs, BYTE n) {
  if (n >= 16) return 0;
  return cs->balanceProposal[n];
}

BYTE *clientSimGetBrainMap(ClientSim *cs) {
  return &cs->brainMap[0][0];
}

const ShellSnapshot *clientSimGetServerShellSnaps(const ClientSim *cs) {
  return cs->serverShellSnaps;
}

const PredictedShell *clientSimGetPredictedShells(const ClientSim *cs) {
  return cs->predictedShells;

}

const ProjectedShell *clientSimGetProjectedShells(const ClientSim *cs) {
  return cs->projectedShells;
}

const GameEvent *clientSimGetBrainEvents(const ClientSim *cs) {
  return cs->brainEvents;
}

void clientSimAddPing(ClientSim *cs, uint8_t sender, uint8_t kind,
                      uint16_t worldX, uint16_t worldY, uint32_t nowMs) {
  ClientPing *slot;
  if (cs == NULL) {
    return;
  }
  /* The write cursor wraps, so a burst overwrites the oldest entries rather
     than being dropped at the door — a player who has just been pinged six
     times wants the six newest. */
  slot = &cs->pings[cs->pingWriteIdx];
  slot->sender = sender;
  slot->kind   = kind;
  slot->worldX = worldX;
  slot->worldY = worldY;
  slot->recvMs = nowMs;
  /* The sender's name, taken now — see ClientPing. The players object is
     gone between games, and a ping cannot arrive then; the NULL guard is for
     the order teardown happens in, not for a case that has a name to find.

     Asked only for a slot that is in use and in range, because
     playersGetPlayerName answers NO_TANK — "???" — for one that is not, and
     ClientPing promises an empty name there. Both drawers skip an empty name
     and neither has a reason to distrust one that is not, so a "???" would go
     on the map as a sender. The sender is server-validated, so this is the
     belt and not the braces. */
  slot->senderName[0] = '\0';
  if (clientSimGetGameSim(cs)->plyrs != NULL && sender < MAX_TANKS &&
      playersIsInUse(&clientSimGetGameSim(cs)->plyrs, sender) == TRUE) {
    playersGetPlayerName(&clientSimGetGameSim(cs)->plyrs, sender,
                         slot->senderName, sizeof(slot->senderName), FALSE);
  }
  cs->pingWriteIdx = (cs->pingWriteIdx + 1) % MAX_CLIENT_PINGS;
}

int clientSimGetPings(const ClientSim *cs, uint32_t nowMs,
                      ClientPing *out, int maxOut) {
  int i;
  int count = 0;
  if (cs == NULL || out == NULL || maxOut <= 0) {
    return 0;
  }
  /* Walk from the oldest slot forward so the copy comes out in arrival
     order: the newest ping draws last and therefore on top. */
  for (i = 0; i < MAX_CLIENT_PINGS && count < maxOut; i++) {
    const ClientPing *p = &cs->pings[(cs->pingWriteIdx + i) % MAX_CLIENT_PINGS];
    if (p->recvMs == 0) {
      continue;   /* never written */
    }
    if (nowMs < p->recvMs || nowMs - p->recvMs >= (uint32_t)PING_DISPLAY_MS) {
      continue;   /* expired, or a clock that went backwards */
    }
    out[count++] = *p;
  }
  return count;
}

void clientSimStoreBotOrderStatus(ClientSim *cs, const uint8_t *data,
                                  uint8_t playerNum) {
  uint8_t bot = data[0];
  uint8_t state = data[2] >> 4;
  uint8_t reason = data[2] & 0x0F;
  if (cs == NULL || bot >= MAX_TANKS || data[1] != playerNum ||
      !botOrderStatusInRange(state, reason, data[3] & ~BOT_ORDER_KIND_ROUTE)) {
    return;
  }
  cs->botOrderStatus[bot].valid  = true;
  cs->botOrderStatus[bot].state  = state;
  cs->botOrderStatus[bot].reason = reason;
  cs->botOrderStatus[bot].kind   = data[3] & ~BOT_ORDER_KIND_ROUTE;
  cs->botOrderStatus[bot].id     = data[4];
  cs->botOrderStatus[bot].mx     = data[5];
  cs->botOrderStatus[bot].my     = data[6];
  cs->botOrderStatus[bot].eta    = data[7];
  cs->botOrderStatus[bot].tick   = cs->lastServerTick;
  /* With a route on its way the last one stays up until it is here. */
  cs->botOrderStatus[bot].nextPart = 0;
  if ((data[3] & BOT_ORDER_KIND_ROUTE) == 0) {
    cs->botOrderStatus[bot].routeCount = 0;
  }
}

void clientSimStoreBotOrderRoute(ClientSim *cs, const uint8_t *data,
                                 uint8_t playerNum) {
  uint8_t bot = data[0] >> 4;
  uint8_t part = data[1] & ~BOT_ORDER_ROUTE_LAST;
  int first = part * BOT_ORDER_ROUTE_PART, n;
  if (cs == NULL || (data[0] & 0x0F) != playerNum ||
      !cs->botOrderStatus[bot].valid || part >= BOT_ORDER_ROUTE_PARTS ||
      part != cs->botOrderStatus[bot].nextPart) {
    return;
  }
  memcpy(&cs->botOrderStatus[bot].partRoute[2 * first], &data[2],
         2 * BOT_ORDER_ROUTE_PART);
  cs->botOrderStatus[bot].nextPart++;
  if ((data[1] & BOT_ORDER_ROUTE_LAST) == 0) {
    return;
  }
  for (n = 0; n < BOT_ORDER_ROUTE_PART; n++) {
    if (data[2 + 2 * n] == 0 && data[3 + 2 * n] == 0) break;
  }
  memcpy(cs->botOrderStatus[bot].route, cs->botOrderStatus[bot].partRoute,
         sizeof(cs->botOrderStatus[bot].route));
  cs->botOrderStatus[bot].routeCount = (uint8_t)(first + n);
}

void clientSimClearBotOrderStatus(ClientSim *cs, uint8_t botSlot) {
  if (cs == NULL || botSlot >= MAX_TANKS) {
    return;
  }
  memset(&cs->botOrderStatus[botSlot], 0, sizeof(cs->botOrderStatus[botSlot]));
}

void clientSimClearAllBotOrderStatus(ClientSim *cs) {
  if (cs == NULL) {
    return;
  }
  memset(cs->botOrderStatus, 0, sizeof(cs->botOrderStatus));
}

bool clientSimGetBotOrderStatus(const ClientSim *cs, uint8_t botSlot,
                                BotOrderStatusView *out) {
  uint32_t age, keep;
  if (cs == NULL || out == NULL || botSlot >= MAX_TANKS ||
      !cs->botOrderStatus[botSlot].valid ||
      cs->lastServerTick < cs->botOrderStatus[botSlot].tick) {
    return false;
  }
  /* The server's tick is the 10 ms half-step, 100 a second. */
  age = (cs->lastServerTick - cs->botOrderStatus[botSlot].tick) /
        GAME_NUMTOTALTICKS_SEC;
  keep = cs->botOrderStatus[botSlot].state == BOT_ORDER_STATE_ENDED
             ? BOT_ORDER_STATUS_ENDED_SECONDS
             : BOT_ORDER_STATUS_SILENT_SECONDS;
  if (age >= keep) {
    return false;
  }
  out->state  = cs->botOrderStatus[botSlot].state;
  out->reason = cs->botOrderStatus[botSlot].reason;
  out->kind   = cs->botOrderStatus[botSlot].kind;
  out->id     = cs->botOrderStatus[botSlot].id;
  out->mx     = cs->botOrderStatus[botSlot].mx;
  out->my     = cs->botOrderStatus[botSlot].my;
  out->routeCount = cs->botOrderStatus[botSlot].routeCount;
  memcpy(out->route, cs->botOrderStatus[botSlot].route, sizeof(out->route));
  if (cs->botOrderStatus[botSlot].eta == BOT_ORDER_NO_ETA) {
    out->secondsLeft = -1;
  } else {
    out->secondsLeft = (int)cs->botOrderStatus[botSlot].eta - (int)age;
    if (out->secondsLeft < 0) out->secondsLeft = 0;
  }
  return true;
}

void clientSimSetPingMuted(ClientSim *cs, uint8_t player, bool muted) {
  if (cs == NULL || player >= MAX_TANKS) {
    return;
  }
  if (muted) {
    cs->pingMutedByMe |= (PlayerBitMap)1u << player;
  } else {
    cs->pingMutedByMe &= ~((PlayerBitMap)1u << player);
  }
}

bool clientSimIsPingMuted(const ClientSim *cs, uint8_t player) {
  if (cs == NULL || player >= MAX_TANKS) {
    return false;
  }
  return (cs->pingMutedByMe & ((PlayerBitMap)1u << player)) != 0;
}

void clientSimSetChatMuted(ClientSim *cs, uint8_t player, bool muted) {
  if (cs == NULL || player >= MAX_TANKS) {
    return;
  }
  if (muted) {
    cs->chatMutedByMe |= (PlayerBitMap)1u << player;
  } else {
    cs->chatMutedByMe &= ~((PlayerBitMap)1u << player);
  }
}

bool clientSimIsChatMuted(const ClientSim *cs, uint8_t player) {
  if (cs == NULL || player >= MAX_TANKS) {
    return false;
  }
  return (cs->chatMutedByMe & ((PlayerBitMap)1u << player)) != 0;
}

void clientSimSetSpectatorChatMuted(ClientSim *cs, uint8_t specIdx,
                                    bool muted) {
  if (cs == NULL || specIdx >= MAX_SPECTATORS || specIdx >= 32) {
    return;
  }
  if (muted) {
    cs->specChatMutedByMe |= (uint32_t)1u << specIdx;
  } else {
    cs->specChatMutedByMe &= ~((uint32_t)1u << specIdx);
  }
}

bool clientSimIsSpectatorChatMuted(const ClientSim *cs, uint8_t specIdx) {
  if (cs == NULL || specIdx >= MAX_SPECTATORS || specIdx >= 32) {
    return false;
  }
  return (cs->specChatMutedByMe & ((uint32_t)1u << specIdx)) != 0;
}

const OverviewMap *clientSimGetOverviewMap(const ClientSim *cs) {
  if (cs == NULL) {
    return NULL;
  }
  return &cs->overview;
}

struct in_addr clientSimGetServerAddress(const ClientSim *cs) {
  struct in_addr v4;
  boloAddrV4(&cs->serverAddr, &v4);
  return v4;
}

bool clientSimGetServerAddr(const ClientSim *cs, BoloAddr *out) {
  if (out == NULL) {
    return false;
  }
  if (cs == NULL || boloAddrFamily(&cs->serverAddr) == 0) {
    boloAddrClear(out);
    return false;
  }
  *out = cs->serverAddr;
  return true;
}

void clientSimSetServerAddr(ClientSim *cs, const BoloAddr *addr) {
  if (cs == NULL) {
    return;
  }
  if (addr == NULL) {
    boloAddrClear(&cs->serverAddr);
  } else {
    cs->serverAddr = *addr;
  }
}

GameSim       *clientSimGetGameSim(ClientSim *cs)    { return &cs->sim; }
MessageState  *clientSimGetMessages(ClientSim *cs)   { return &cs->messages; }
ScrollState   *clientSimGetScroll(ClientSim *cs)     { return &cs->scroll; }
InterpContext *clientSimGetInterpCtx(ClientSim *cs)  { return &cs->interpCtx; }
screen        *clientSimGetView(ClientSim *cs)       { return &cs->viewport.view; }
screenMines   *clientSimGetMineView(ClientSim *cs)   { return &cs->viewport.mineView; }
screenHidden  *clientSimGetHiddenView(ClientSim *cs) { return &cs->viewport.hiddenView; }

const struct ViewPort *clientSimViewport(const ClientSim *cs)  { return &cs->viewport; }
struct ViewPort       *clientSimViewportMut(ClientSim *cs)     { return &cs->viewport; }

BYTE *clientSimGetXOffsetPtr(ClientSim *cs)          { return &cs->viewport.xOffset; }
BYTE *clientSimGetYOffsetPtr(ClientSim *cs)          { return &cs->viewport.yOffset; }
BYTE *clientSimGetPillViewXPtr(ClientSim *cs)        { return &cs->viewport.viewX; }
BYTE *clientSimGetPillViewYPtr(ClientSim *cs)        { return &cs->viewport.viewY; }

char *clientSimGetMapNameMutable(ClientSim *cs)      { return cs->mapName; }

/* ================================================================
 * Mutators — see header for the contract.
 * ================================================================ */

void clientSimSetBalanceProposalActive(ClientSim *cs, bool active) {
  cs->balanceProposalActive = active;
}

void clientSimClearBalanceProposal(ClientSim *cs) {
  memset(cs->balanceProposal, 0, sizeof(cs->balanceProposal));
}

void clientSimSetMapSkipMyVote(ClientSim *cs, bool vote) {
  cs->mapSkipMyVote = vote;
}

void clientSimSetXOffset(ClientSim *cs, BYTE v)            { cs->viewport.xOffset = v; }
void clientSimSetYOffset(ClientSim *cs, BYTE v)            { cs->viewport.yOffset = v; }
void clientSimSetCursorPosX(ClientSim *cs, int v)          { cs->viewport.cursorPosX = v; }
void clientSimSetCursorPosY(ClientSim *cs, int v)          { cs->viewport.cursorPosY = v; }
void clientSimSetNeedScreenReCalc(ClientSim *cs, bool v)   { cs->viewport.needRecalc = v; }
void clientSimSetInPillView(ClientSim *cs, bool v)         { cs->viewport.viewKind = (uint8_t)(v ? VIEW_KIND_PILL : VIEW_KIND_TANK); }
void clientSimSetPillViewX(ClientSim *cs, BYTE v)          { cs->viewport.viewX = v; }
void clientSimSetPillViewY(ClientSim *cs, BYTE v)          { cs->viewport.viewY = v; }
void clientSimSetView(ClientSim *cs, screen v)             { cs->viewport.view = v; }
void clientSimSetMineView(ClientSim *cs, screenMines v)    { cs->viewport.mineView = v; }

void clientSimSetGmeStartDelay(ClientSim *cs, int v)       { cs->gmeStartDelay = v; }
void clientSimSetGmeLength(ClientSim *cs, int32_t v)       { cs->gmeLength = v; }
void clientSimSetGameType(ClientSim *cs, gameType v)       { if (cs) gameTypeSet(&cs->sim.game, v); }
void clientSimSetHiddenMines(ClientSim *cs, bool v)        { if (cs) cs->sim.hiddenMines = v; }
void clientSimSetTimeStart(ClientSim *cs, time_t v)        { cs->timeStart = v; }
void clientSimSetRunning(ClientSim *cs, bool v)            { cs->running = v; }
void clientSimSetLocalTransport(ClientSim *cs, bool isLocal) {
  clientSimGetGameSim(cs)->isLocalTransport = isLocal;
}

void clientSimSetBoundServerSim(ClientSim *cs, struct ServerSim *sim) {
  if (cs == NULL) return;
  cs->boundServerSim = sim;
}

struct ServerSim *clientSimGetBoundServerSim(const ClientSim *cs) {
  if (cs == NULL) return NULL;
  return cs->boundServerSim;
}

void clientSimSetBrainRelay(ClientSim *cs, const ClientSimBrainRelay *relay) {
  if (cs == NULL) return;
  cs->brainRelay = relay;
}

const ClientSimBrainRelay *clientSimGetBrainRelay(const ClientSim *cs) {
  if (cs == NULL) return NULL;
  return cs->brainRelay;
}

void clientSimSetConnectErrorReason(ClientSim *cs, const char *str) {
  if (cs == NULL) return;
  cs->connectErrorId = 0;
  if (str == NULL || str[0] == '\0') {
    cs->connectErrorReason[0] = '\0';
    return;
  }
  strncpy(cs->connectErrorReason, str, sizeof(cs->connectErrorReason) - 1);
  cs->connectErrorReason[sizeof(cs->connectErrorReason) - 1] = '\0';
}

void clientSimSetConnectErrorId(ClientSim *cs, unsigned int id) {
  if (cs == NULL) return;
  cs->connectErrorId = id;
}

/* Reset the transient game world to a clean slate on entering the
 * lobby. Mirrors serverSimResetGameWorld's subsystem rebuild so the
 * client's GameSim drops the round that just ended — otherwise the
 * frozen last-round world (every remote player frozen where they
 * stopped, spent shells, in-flight explosions, mine craters) lingers
 * behind the lobby until the next game's first full-sync snapshot
 * repopulates it.
 *
 * Scope is deliberately the transient/dynamic world only. The map
 * itself — terrain plus pill/base placement and ownership — is owned by
 * the CTRL_LOBBY_MAP_CHANGE reinstall path and is NOT touched here, so
 * the two reactions don't fight over mp/pb/bs. Player identity in
 * cs->sim.plyrs (name, country, flags) is connection-scoped and
 * survives; only round-scoped render state is cleared, matching the
 * server.
 *
 * The local slot is preserved: only MY_TANK is a real tank object on
 * the client, and the snapshot's first-sync branch repositions it but
 * does NOT recreate it (client_snapshot.c gates on MY_TANK != NULL).
 * Nulling it would leave windowRunGameTick dereferencing NULL the
 * instant the next round flips inLobby false. Remote players carry no
 * tanks[] entry — they render from cs->sim.plyrs + the interp context
 * (client_snapshot.c's other-player branch) — so their stale positions
 * are cleared there instead.
 *
 * Subsystem rebuilds use the same set and order as
 * serverSimResetGameWorld; keep them in step. */
void clientSimResetWorld(ClientSim *cs) {
  BYTE i;
  GameSim *gs;
  if (cs == NULL) return;
  gs = clientSimGetGameSim(cs);

  /* Clear remote players' render state — frozen tank/LGM positions in
   * the players struct plus the interpolation history feeding them. Any
   * stray remote tanks[] object (defensive; the snapshot path doesn't
   * create them) is torn down too. The local slot is skipped so MY_TANK
   * stays valid. */
  for (i = 0; i < MAX_TANKS; i++) {
    if (i == cs->myPlayerNum) continue;
    if (gs->tanks[i] != NULL) {
      tankDestroy(gs, &gs->tanks[i]);
      gs->tanks[i] = NULL;
    }
    if (gs->lgmen[i] != NULL) {
      lgmDestroy(&gs->lgmen[i]);
      gs->lgmen[i] = NULL;
    }
    playersResetRoundState(&gs->plyrs, i);
  }
  interpCreate(&cs->interpCtx, cs->myPlayerNum);

  shellsDestroy(&gs->shs);
  gs->shs = shellsCreate();

  explosionsDestroy(&gs->expl);
  explosionsCreate(&gs->expl);

  minesDestroy(&gs->mns);
  minesCreate(&gs->mns, gs->hiddenMines);

  minesExpDestroy(&gs->minesExplosions);
  minesExpCreate(&gs->minesExplosions);

  rubbleDestroy(&gs->rbl);
  rubbleCreate(&gs->rbl);

  buildingDestroy(&gs->blds);
  buildingCreate(&gs->blds);

  grassDestroy(&gs->grs);
  grassCreate(&gs->grs);

  swampDestroy(&gs->swp);
  swampCreate(&gs->swp);

  floodDestroy(&gs->ff);
  floodCreate(&gs->ff);

  tkExplosionDestroy(&gs->tankExplosions);
  tkExplosionCreate(&gs->tankExplosions);
  gs->tkExpUpdateTime = 0;

  treeGrowReset(gs);

  overviewMapReset(&cs->overview);

  /* Client-only round-scoped render/predict state (interp reset above
   * alongside the per-player clear). */
  cs->serverShellCount = 0;
  cs->predictedShellCount = 0;
  /* The early blasts of the round that ended: write their counts to the
   * client log (WINBOLO_LOG), then clear them, as the fireTicks restart
   * with the round. */
  {
    const EarlyBlastStats *st = &cs->earlyBlast.stats;
    if (clientEarlyBlastOn(cs) && st->made > 0) {
      /* Silent unless WINBOLO_LOG is set, as the other client logs. */
      WB_LOG_INFO(WB_LOG_CAT_CLIENT,
                  "[early blast] round end: made %u, hidden %u, "
                  "far ends %u, timed out %u, sounds %u",
                  (unsigned)st->made, (unsigned)st->hidden, (unsigned)st->farEnds,
                  (unsigned)st->timedOut, (unsigned)st->sounds);
    }
  }
  earlyBlastReset(&cs->earlyBlast);
  cs->projectedShellCount = 0;
  cs->projectionPingMs = 0;
  cs->brainPingMs = 0;
  cs->inputTickOffset = 0;
  /* Base-death prediction is stamped in input ticks, which restart with the
   * round; a stamp carried over would compare against the wrong clock. */
  memset(gs->basePredictedDeadTick, 0, sizeof(gs->basePredictedDeadTick));
  memset(gs->basePredictedHitTick, 0, sizeof(gs->basePredictedHitTick));
  gs->replayTick = 0;
  /* Rows render "---" until the first snapshot of the new round lands,
   * rather than a smoothed value carried over from the last one. */
  memset(cs->displayPing, 0, sizeof(cs->displayPing));

  /* Reconciliation stats are predict-scoped — start each game fresh. */
  cs->reconCountThisWindow = 0;
  cs->reconErrSumPx = 0.0f;
  cs->reconErrMaxPx = 0.0f;
  cs->reconWindowStartTick = 0;
  cs->reconCountLastSec = 0;
  cs->reconErrAvgPxLast = 0.0f;
  cs->reconErrMaxPxLast = 0.0f;
  cs->predCorrCount = 0;
  cs->predCorrPredX = cs->predCorrPredY = 0;
  cs->predCorrPostX = cs->predCorrPostY = 0;

  /* Render-only error offset is predict-scoped too — start fresh. */
  cs->errX = 0.0f;
  cs->errY = 0.0f;
  cs->errAngle = 0.0f;
  cs->basePassableSmoothSnapshots = 0;

  /* The server resets every client's view state on the round reset too, so
   * report ours again once the next round is running, and start the decay
   * clocks over — where the player drove last round earns them nothing in
   * this one. */
  viewportSetTankView(clientSimViewportMut(cs));
  clientSimResetViewStateReport(cs);
  clientSimResetViewDecay(cs);
}

bool installCompressedMap(ClientSim *cs, const BYTE *buf, int len, const char *name,
                          bool initViewport) {
  GameSim *gs;
  if (cs == NULL || buf == NULL || len <= 0) return false;

  gs = clientSimGetGameSim(cs);
  if (!mapLoadCompressedMap(&gs->mp, &gs->pb, &gs->bs, &gs->ss,
                            (BYTE *)buf, len)) {
    return false;
  }
  /* The map is this sim's now: cap what it brought against the rules. */
  mapClampToRules(gs);

  /* First map load (initViewport): clientSimCreate deliberately skips
   * viewport init (see comment above on clientSimCreate); the map install
   * path owns it, allocating vp->view/vp->mineView and parking the camera
   * at the map origin. A mid-game resync passes initViewport=false: those
   * buffers already exist from the first install and the player's camera
   * must survive the terrain swap, so the viewport is left untouched. The
   * clientSimUpdateView(cs, redraw) below recalculates and redraws the new
   * terrain either way, so the swapped-in map still renders in place. */
  if (initViewport) {
    viewportInit(clientSimViewportMut(cs));
    /* viewportInit parks the camera back on the tank; say so to the server
     * once the next display tick runs. The decay clocks go with it: the items
     * they were counting for belong to the map being replaced. */
    clientSimResetViewStateReport(cs);
    clientSimResetViewDecay(cs);
    /* New map, so nothing seen on the old one still means anything. The
     * next overview tick seeds the memory from the map just installed —
     * the whole map dimmed, live regions bright over it. The resync path
     * keeps the memory instead: same map, and the player has not stopped
     * having been where they have been. */
    overviewMapReset(&cs->overview);
    cs->overviewSeedPending = TRUE;
  }

  {
    char *mapNameMut = clientSimGetMapNameMutable(cs);
    if (name != NULL) {
      strncpy(mapNameMut, name, MAP_STR_SIZE - 1);
      mapNameMut[MAP_STR_SIZE - 1] = '\0';
    }
    /* name == NULL: caller doesn't know the map name; leave whatever
     * CTRL_LOBBY_SETTINGS has populated (or empty, until it arrives). */
  }

  clientSimUpdateView(cs, redraw, NULL);
  basesClearMines(gs);
  return true;
}

void clientSimSetCurrentBuildSelect(ClientSim *cs, buildSelect v) {
  if (v != BsTrees && v != BsRoad && v != BsBuilding && v != BsPillbox && v != BsMine) {
    return;
  }
  cs->currentBuildSelect = v;
}

void clientSimSetPendingBuild(ClientSim *cs, BYTE action, BYTE x, BYTE y) {
  cs->pendingBuildAction = action;
  cs->pendingBuildX = x;
  cs->pendingBuildY = y;
}

void clientSimSetBrainLastAssistMsg(ClientSim *cs, uint8_t v) { cs->brainLastAssistMsg = v; }
void clientSimSetBrainEventCount(ClientSim *cs, int v)        { cs->brainEventCount = v; }
void clientSimSetLabelMessage(ClientSim *cs, labelLen v)      { cs->labelMessage = v; }
void clientSimSetLabelTankLabel(ClientSim *cs, labelLen v)    { cs->labelTankLabel = v; }
void clientSimSetLabelOwnTank(ClientSim *cs, bool v)          { cs->labelOwnTank = v; }
void clientSimSetMyLastPlayerName(ClientSim *cs, const char *name) {
  strcpy(cs->myLastPlayerName, name);
}

void clientSimSetInLobby(ClientSim *cs, bool v)             { cs->inLobby = v; }
void clientSimSetMapDownloadComplete(ClientSim *cs, bool v) { cs->mapDownloadComplete = v; }

void clientSimSetServerPort(ClientSim *cs, unsigned short v)    { cs->serverPort = v; }
void clientSimSetIsBot(ClientSim *cs, bool v)                   { cs->isBot = v; }

bool clientSimIsSinglePlayer(const ClientSim *cs)               { return cs->isSinglePlayer; }
bool clientSimIsUdpTransport(const ClientSim *cs)               { return cs && cs->isUdpTransport; }
bool clientSimTransportTicksServer(const ClientSim *cs)         { return cs && cs->hasTransport && cs->transportTicksServer; }
bool clientSimIsLanOnly(const ClientSim *cs)                    { return cs->isLanOnly; }
void clientSimSetIsSinglePlayer(ClientSim *cs, bool v)          { cs->isSinglePlayer = v; }
void clientSimSetIsLanOnly(ClientSim *cs, bool v)               { cs->isLanOnly = v; }

bool clientSimWantsLobbyStartCue(const ClientSim *cs) {
    return cs != NULL && cs->netStat == netRunning && !cs->isSinglePlayer;
}

bool     clientSimGetLobbyOpenHost(const ClientSim *cs)              { return cs->lobbyOpenHost; }
BYTE     clientSimGetLobbyHostSlot(const ClientSim *cs)             { return cs ? cs->lobbyHostSlot : 0; }
bool     clientSimGetLobbyAutoLockOnGameStart(const ClientSim *cs)   { return cs->lobbyAutoLockOnGameStart; }
bool     clientSimGetLobbyRanked(const ClientSim *cs)                { return cs ? cs->lobbyRanked : false; }
bool     clientSimGetLobbyAllowNewPlayers(const ClientSim *cs)       { return cs ? cs->lobbyAllowNewPlayers : true; }
uint8_t  clientSimGetLobbyScenarioSource(const ClientSim *cs)        { return cs ? cs->lobbyScenarioSource : (uint8_t)0; }
const char *clientSimGetLobbyScenarioName(const ClientSim *cs)       { return cs ? cs->lobbyScenarioName : ""; }
const char *clientSimGetLobbyScenarioFileName(const ClientSim *cs)   { return cs ? cs->lobbyScenarioFileName : ""; }
const char *clientSimGetLobbyScenarioDescription(const ClientSim *cs){ return cs ? cs->lobbyScenarioDescription : ""; }
bool     clientSimGetLobbyScenarioExtraTeams(const ClientSim *cs)    { return cs ? cs->lobbyScenarioExtraTeams : false; }
bool     clientSimGetLobbyScenarioKeepsWinCondition(const ClientSim *cs) { return cs ? cs->lobbyScenarioKeepsWinCondition : false; }
bool     clientSimGetLobbyScenarioBound(const ClientSim *cs) { return cs ? cs->lobbyScenarioBound : false; }
bool     clientSimGetLobbyScenarioUnsafe(const ClientSim *cs) { return cs ? cs->lobbyScenarioUnsafe : false; }
bool     clientSimGetLobbyScenarioNeedsBots(const ClientSim *cs) { return cs ? cs->lobbyScenarioNeedsBots : false; }

/* The rules that scenario's manifest sets. Bounded on the stored count
   rather than on the array, so a row above it — one an earlier, longer set
   left behind — is never handed out. */
int clientSimGetScenarioRulesCount(const ClientSim *cs) {
  return cs ? (int)cs->scenarioRulesCount : 0;
}

int clientSimGetScenarioRuleIndex(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= (int)cs->scenarioRulesCount) return -1;
  return (int)cs->scenarioRuleIndex[idx];
}

double clientSimGetScenarioRuleValue(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= (int)cs->scenarioRulesCount) return 0.0;
  return cs->scenarioRuleValue[idx];
}
bool     clientSimGetLobbyWbnAvailable(const ClientSim *cs)          { return cs ? cs->lobbyWbnAvailable : false; }
uint32_t clientSimGetLobbyServerLocks(const ClientSim *cs)           { return cs->lobbyServerLocks; }
UploadPolicy clientSimGetUploadPolicy(const ClientSim *cs)           { return cs ? cs->uploadPolicy : UPLOAD_POLICY_ALLOW; }
ScriptUploadPolicy clientSimGetScriptUploadPolicy(const ClientSim *cs) { return cs ? cs->scriptUploadPolicy : SCRIPT_UPLOAD_ALLOW; }
bool clientSimGetScriptSharing(const ClientSim *cs) { return cs ? !cs->lobbyScriptSharingOff : true; }

/* The NULL-cs answers here and in the two getters below are meaning B in
 * view_policy.h — what a reader assumes when nothing named a policy —
 * not the VIEW_POLICY_STOCK_* set clientSimCreate seeds the real fields
 * with. */
ViewPolicy clientSimGetViewPolicy(const ClientSim *cs, ViewCategory cat) {
  if (cs == NULL || (int)cat < 0 || (int)cat >= VIEW_CATEGORY_COUNT) {
    return viewPolicyAlways;
  }
  return cs->viewPolicy[cat];
}

bool clientSimGetClassicMode(const ClientSim *cs) {
  return cs ? cs->classicMode : false;
}

bool clientSimGetAlliesInTrees(const ClientSim *cs) {
  return cs ? cs->alliesInTrees : false;
}

bool clientSimGetPositionalSound(const ClientSim *cs) {
  return cs ? cs->positionalSound : false;
}

int clientSimGetLobbyHostBotCapacity(const ClientSim *cs) {
  return cs ? cs->lobbyHostBotCapacity : -1;
}

uint8_t clientSimGetOverviewWindow(const ClientSim *cs) {
  return cs ? cs->overviewWindow : (uint8_t)overviewWindowExpanded;
}

uint8_t clientSimGetLineOfSight(const ClientSim *cs) {
  return cs ? cs->lineOfSight : (uint8_t)lineOfSightOff;
}

ServerVoiceMode clientSimGetServerVoiceMode(const ClientSim *cs) {
  return cs ? cs->serverVoiceMode : serverVoiceOn;
}

uint16_t clientSimGetViewDecaySecs(const ClientSim *cs, ViewCategory cat) {
  if (cs == NULL || (int)cat < 0 || (int)cat >= VIEW_CATEGORY_COUNT) {
    return 0;
  }
  return cs->viewDecaySecs[cat];
}

uint8_t clientSimGetLobbyTeamInUse(const ClientSim *cs, BYTE teamId) {
  if (teamId >= 16) return 0;
  return cs->lobbyTeamInUse[teamId];
}
uint8_t clientSimGetLobbyTeamColor(const ClientSim *cs, BYTE teamId) {
  if (teamId >= 16) return 0;
  return cs->lobbyTeamColor[teamId];
}
uint8_t clientSimGetLobbyTeamPool(const ClientSim *cs, BYTE teamId) {
  if (teamId >= 16) return 0;
  return cs->lobbyTeamPool[teamId];
}
uint8_t clientSimGetLobbyTeamStartSide(const ClientSim *cs, BYTE teamId) {
  if (teamId >= 16) return 0;
  return cs->lobbyTeamStartSide[teamId];
}
const char *clientSimGetLobbyTeamName(const ClientSim *cs, BYTE teamId) {
  if (teamId >= 16) return "";
  return cs->lobbyTeamName[teamId];
}

uint8_t clientSimGetLobbyBotMode(const ClientSim *cs, BYTE slot) {
  if (slot >= 16) return 0;
  return cs->lobbyBotMode[slot];
}
uint8_t clientSimGetLobbyBotDifficulty(const ClientSim *cs, BYTE slot) {
  if (slot >= 16) return 0;
  return cs->lobbyBotDifficulty[slot];
}
uint8_t clientSimGetLobbyBotPersonality(const ClientSim *cs, BYTE slot) {
  if (slot >= 16) return 0;
  return cs->lobbyBotPersonality[slot];
}
uint8_t clientSimGetLobbyBotBrain(const ClientSim *cs, BYTE slot) {
  if (slot >= 16) return 0xFF;
  return cs->lobbyBotBrainIdx[slot];
}

const BrainList *clientSimGetLobbyBrainList(const ClientSim *cs) {
  return &cs->lobbyBrainList;
}

/* The brain's announce.txt / commands.txt as the server shipped them. Both
 * return "" — never NULL — when the index is out of range, when no brain has
 * sent any text yet, or when this particular brain ships no such file, so a
 * caller can test the first byte instead of guarding two ways. */
const char *clientSimGetLobbyBrainAnnounce(const ClientSim *cs, int brainIdx) {
  if (cs == NULL || cs->lobbyBrainTexts == NULL) return "";
  if (brainIdx < 0 || brainIdx >= BRAIN_LIST_MAX) return "";
  return cs->lobbyBrainTexts->announce[brainIdx];
}

const char *clientSimGetLobbyBrainDocs(const ClientSim *cs, int brainIdx) {
  const char *text;
  if (cs == NULL || cs->lobbyBrainTexts == NULL) return "";
  if (brainIdx < 0 || brainIdx >= BRAIN_LIST_MAX) return "";
  text = cs->lobbyBrainTexts->docs[brainIdx].text;
  return text != NULL ? text : "";
}

bool clientSimLobbyBrainHasDocs(const ClientSim *cs, int brainIdx) {
  if (cs == NULL || cs->lobbyBrainTexts == NULL) return false;
  if (brainIdx < 0 || brainIdx >= BRAIN_LIST_MAX) return false;
  return cs->lobbyBrainTexts->docs[brainIdx].gen != 0;
}

ClientBrainDocsState clientSimGetLobbyBrainDocsState(const ClientSim *cs,
                                                     int brainIdx) {
  if (!clientSimLobbyBrainHasDocs(cs, brainIdx)) return CLIENT_BRAIN_DOCS_NONE;
  switch (cs->lobbyBrainTexts->docs[brainIdx].state) {
  case CLIENT_BRAIN_DOCS_S_HAVE:   return CLIENT_BRAIN_DOCS_READY;
  case CLIENT_BRAIN_DOCS_S_FAILED: return CLIENT_BRAIN_DOCS_FAILED;
  default:                         return CLIENT_BRAIN_DOCS_WAITING;
  }
}

void clientSimLobbyBrainDocsWant(ClientSim *cs, int brainIdx,
                                 bool retryFailed) {
  uint8_t *state;
  if (!clientSimLobbyBrainHasDocs(cs, brainIdx)) return;
  state = &cs->lobbyBrainTexts->docs[brainIdx].state;
  if (*state == CLIENT_BRAIN_DOCS_S_EMPTY ||
      (retryFailed && *state == CLIENT_BRAIN_DOCS_S_FAILED)) {
    *state = CLIENT_BRAIN_DOCS_S_WANTED;
    cs->lobbyBrainTexts->docs[brainIdx].tries = 0;
  }
}

bool clientSimLobbyBrainDocsPut(ClientSim *cs, int brainIdx, uint32_t gen,
                                const uint8_t *z, size_t zLen, size_t rawLen) {
  char *text;
  if (!clientSimLobbyBrainHasDocs(cs, brainIdx)) return false;
  /* Docs for another generation are not the ones this brain was announced
     with: the server has re-read the file since, or this is an answer to a
     request made before the last announce. The next announce, or the next
     request, brings the right ones. */
  if (gen != cs->lobbyBrainTexts->docs[brainIdx].gen ||
      rawLen != cs->lobbyBrainTexts->docs[brainIdx].len) {
    return false;
  }
  text = (char *)malloc(rawLen + 1);
  if (text == NULL || !brainDocsDecompress(z, zLen, rawLen, text)) {
    free(text);
    cs->lobbyBrainTexts->docs[brainIdx].state = CLIENT_BRAIN_DOCS_S_FAILED;
    return false;
  }
  free(cs->lobbyBrainTexts->docs[brainIdx].text);
  cs->lobbyBrainTexts->docs[brainIdx].text  = text;
  cs->lobbyBrainTexts->docs[brainIdx].state = CLIENT_BRAIN_DOCS_S_HAVE;
  return true;
}

struct ClientBrainTexts *clientSimBrainTexts(ClientSim *cs) {
  if (cs == NULL) return NULL;
  if (cs->lobbyBrainTexts == NULL) {
    cs->lobbyBrainTexts =
        (struct ClientBrainTexts *)calloc(1, sizeof(*cs->lobbyBrainTexts));
  }
  return cs->lobbyBrainTexts;
}

void clientSimBrainTextsClear(ClientSim *cs) {
  int i;
  if (cs == NULL || cs->lobbyBrainTexts == NULL) return;
  for (i = 0; i < BRAIN_LIST_MAX; i++) {
    free(cs->lobbyBrainTexts->docs[i].text);
  }
  memset(cs->lobbyBrainTexts->announce, 0,
         sizeof(cs->lobbyBrainTexts->announce));
  memset(cs->lobbyBrainTexts->docs, 0, sizeof(cs->lobbyBrainTexts->docs));
  /* An answer still arriving lands in rx and is dropped on completion. */
  cs->lobbyBrainTexts->rxIdx = 0;
}

void clientSimBrainTextsFree(ClientSim *cs) {
  if (cs == NULL || cs->lobbyBrainTexts == NULL) return;
  clientSimBrainTextsClear(cs);
  free(cs->lobbyBrainTexts);
  cs->lobbyBrainTexts = NULL;
}

const RoundStatsSummary *clientSimGetLastRoundStats(const ClientSim *cs) {
  return cs->lastRoundStatsValid ? &cs->lastRoundStats : NULL;
}

uint32_t clientSimGetRatingPostedSeq(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return cs->ratingPostedSeq;
}

const char *clientSimGetLobbyMapListPath(const ClientSim *cs) {
  return cs->lobbyMapListPath;
}
int clientSimGetLobbyMapListCount(const ClientSim *cs) {
  return cs->lobbyMapListCount;
}
const char *clientSimGetLobbyMapListName(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapListCount) return "";
  return cs->lobbyMapListNames[idx];
}
bool clientSimGetLobbyMapListIsFolder(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapListCount) return false;
  return cs->lobbyMapListIsFolder[idx] != 0;
}
int64_t clientSimGetLobbyMapListModTime(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapListCount) return 0;
  return cs->lobbyMapListModTime[idx];
}
bool clientSimGetLobbyMapListScripted(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapListCount) return false;
  return cs->lobbyMapListScripted[idx];
}
bool clientSimGetLobbyMapListReady(const ClientSim *cs) {
  return cs->lobbyMapListReady;
}
const char *clientSimGetLobbyMapListReqPath(const ClientSim *cs) {
  return cs->lobbyMapListReqPath;
}
bool clientSimGetLobbyMapListInFlight(const ClientSim *cs) {
  return cs->lobbyMapListInFlight;
}
uint32_t clientSimGetLobbyMapListSeq(const ClientSim *cs) {
  return cs ? cs->lobbyMapListSeq : 0;
}
uint32_t clientSimGetLobbyMapChangeSeq(const ClientSim *cs) {
  return cs ? cs->lobbyMapChangeSeq : 0;
}

/* The scenarios the server offers on their own. Every one of these tolerates
 * a NULL cs and an index out of range: the list is read by UI code a frame at
 * a time, and a response landing between two reads must not cost a crash. */
int clientSimGetLobbyScenarioListCount(const ClientSim *cs) {
  return cs ? cs->lobbyScenarioListCount : 0;
}
const char *clientSimGetLobbyScenarioListFile(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return "";
  return cs->lobbyScenarioListFiles[idx];
}
const char *clientSimGetLobbyScenarioListName(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return "";
  return cs->lobbyScenarioListNames[idx];
}
const char *clientSimGetLobbyScenarioListDescription(const ClientSim *cs,
                                                     int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return "";
  return cs->lobbyScenarioListDescs[idx];
}
int clientSimGetLobbyScenarioListMaxPlayers(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return 0;
  return (int)cs->lobbyScenarioListMaxPlayers[idx];
}
int clientSimGetLobbyScenarioListBots(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return 0;
  return (int)cs->lobbyScenarioListBots[idx];
}
bool clientSimGetLobbyScenarioListBound(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return false;
  return cs->lobbyScenarioListBound[idx];
}
bool clientSimGetLobbyScenarioListKeepsWinCondition(const ClientSim *cs,
                                                    int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return false;
  return cs->lobbyScenarioListKeepsWin[idx];
}
uint8_t clientSimGetLobbyScenarioListSource(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) {
    return SERVER_SCENARIO_SOURCE_SERVER;
  }
  return cs->lobbyScenarioListSource[idx];
}
uint64_t clientSimGetLobbyScenarioListWorkshopId(const ClientSim *cs,
                                                 int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return 0;
  return cs->lobbyScenarioListWorkshopId[idx];
}
const char *clientSimGetLobbyScenarioListAuthor(const ClientSim *cs, int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return "";
  return cs->lobbyScenarioListAuthor[idx];
}
const char *clientSimGetLobbyScenarioListUpdated(const ClientSim *cs,
                                                 int idx) {
  if (cs == NULL || idx < 0 || idx >= cs->lobbyScenarioListCount) return "";
  return cs->lobbyScenarioListUpdated[idx];
}
/* The lobby's ordered script list: what the host has picked, in the order
 * the round will load it. Entry 0 is the script the round is decided by and
 * is the same file the attached-scenario accessors describe; the entries
 * behind it are mods. The same NULL and range tolerance the catalogue
 * accessors above have, and for the same reason: a chooser reads these a
 * frame at a time while a new list may land between two reads. */
int clientSimGetLobbyScriptCount(const ClientSim *cs) {
  return cs ? cs->lobbyScriptCount : 0;
}
const char *clientSimGetLobbyScriptFile(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) return "";
  return cs->lobbyScriptFiles[i];
}
const char *clientSimGetLobbyScriptName(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) return "";
  return cs->lobbyScriptNames[i];
}
bool clientSimGetLobbyScriptKeepsWinCondition(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) return false;
  return cs->lobbyScriptKeepsWin[i];
}
bool clientSimGetLobbyScriptBound(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) return false;
  return cs->lobbyScriptBound[i];
}
bool clientSimGetLobbyScriptRequired(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) return false;
  return cs->lobbyScriptRequired[i];
}
uint8_t clientSimGetLobbyScriptSource(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) {
    return SERVER_SCENARIO_SOURCE_SERVER;
  }
  return cs->lobbyScriptSource[i];
}
uint64_t clientSimGetLobbyScriptWorkshopId(const ClientSim *cs, int i) {
  if (cs == NULL || i < 0 || i >= cs->lobbyScriptCount) return 0;
  return cs->lobbyScriptWorkshopId[i];
}
uint32_t clientSimGetLobbyScriptSeq(const ClientSim *cs) {
  return cs ? cs->lobbyScriptSeq : 0;
}

bool clientSimGetLobbyScenarioListReady(const ClientSim *cs) {
  return cs ? cs->lobbyScenarioListReady : false;
}
bool clientSimGetLobbyScenarioListInFlight(const ClientSim *cs) {
  return cs ? cs->lobbyScenarioListInFlight : false;
}
uint32_t clientSimGetLobbyScenarioListSeq(const ClientSim *cs) {
  return cs ? cs->lobbyScenarioListSeq : 0;
}

const char *clientSimGetLobbyMapSearchPath(const ClientSim *cs) {
  return cs->lobbyMapSearchPath;
}
const char *clientSimGetLobbyMapSearchQuery(const ClientSim *cs) {
  return cs->lobbyMapSearchQuery;
}
int clientSimGetLobbyMapSearchCount(const ClientSim *cs) {
  return cs->lobbyMapSearchCount;
}
const char *clientSimGetLobbyMapSearchName(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapSearchCount) return "";
  return cs->lobbyMapSearchNames[idx];
}
bool clientSimGetLobbyMapSearchIsFolder(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapSearchCount) return false;
  return cs->lobbyMapSearchIsFolder[idx] != 0;
}
int64_t clientSimGetLobbyMapSearchModTime(const ClientSim *cs, int idx) {
  if (idx < 0 || idx >= cs->lobbyMapSearchCount) return 0;
  return cs->lobbyMapSearchModTime[idx];
}
bool clientSimGetLobbyMapSearchReady(const ClientSim *cs) {
  return cs->lobbyMapSearchReady;
}
const char *clientSimGetLobbyMapSearchReqPath(const ClientSim *cs) {
  return cs->lobbyMapSearchReqPath;
}
const char *clientSimGetLobbyMapSearchReqQuery(const ClientSim *cs) {
  return cs->lobbyMapSearchReqQuery;
}
bool clientSimGetLobbyMapSearchInFlight(const ClientSim *cs) {
  return cs->lobbyMapSearchInFlight;
}

bool clientSimGetLobbyMapPreviewReady(const ClientSim *cs) {
  return cs && cs->lobbyMapPreviewReady;
}
bool clientSimGetLobbyMapPreviewInFlight(const ClientSim *cs) {
  return cs && cs->lobbyMapPreviewInFlight;
}
bool clientSimGetLobbyMapPreviewError(const ClientSim *cs) {
  return cs && cs->lobbyMapPreviewError;
}
const char *clientSimGetLobbyMapPreviewReqPath(const ClientSim *cs) {
  return cs ? cs->lobbyMapPreviewReqPath : "";
}
const char *clientSimGetLobbyMapPreviewPath(const ClientSim *cs) {
  return cs ? cs->lobbyMapPreviewPath : "";
}
const uint8_t *clientSimGetLobbyMapPreviewBytes(const ClientSim *cs) {
  return cs ? cs->lobbyMapPreviewBytes : NULL;
}
uint32_t clientSimGetLobbyMapPreviewLen(const ClientSim *cs) {
  return cs ? cs->lobbyMapPreviewReceived : 0;
}
void clientSimClearLobbyMapPreview(ClientSim *cs) {
  if (!cs) return;
  cs->lobbyMapPreviewReqPath[0] = '\0';
  cs->lobbyMapPreviewPath[0]    = '\0';
  cs->lobbyMapPreviewInFlight   = false;
  cs->lobbyMapPreviewReady      = false;
  cs->lobbyMapPreviewError      = false;
  cs->lobbyMapPreviewTotal      = 0;
  cs->lobbyMapPreviewReceived   = 0;
}

/* ---- Script details for the lobby's details dialog ---- */

/* The slot holding file, or -1. */
static int clientSimScnDetailsFind(const ClientSim *cs, const char *file) {
  int i;
  for (i = 0; i < LOBBY_SCN_DETAILS_SLOTS; i++) {
    if (cs->lobbyScnDetails[i].state != LOBBY_SCN_DETAILS_EMPTY &&
        strcmp(cs->lobbyScnDetails[i].file, file) == 0) {
      return i;
    }
  }
  return -1;
}

/* A slot for a file not held yet: an empty one, else one whose answer is in
 * (FOUND or NONE), which the dialog asks for again if it still needs it.
 * A slot with a request out is never taken, so an answer always has the
 * slot it was asked for. -1 when every slot is waiting. */
static int clientSimScnDetailsTake(ClientSim *cs, const char *file) {
  int i;
  int pick = -1;
  for (i = 0; i < LOBBY_SCN_DETAILS_SLOTS && pick < 0; i++) {
    if (cs->lobbyScnDetails[i].state == LOBBY_SCN_DETAILS_EMPTY) pick = i;
  }
  for (i = 0; i < LOBBY_SCN_DETAILS_SLOTS && pick < 0; i++) {
    if (cs->lobbyScnDetails[i].state == LOBBY_SCN_DETAILS_FOUND ||
        cs->lobbyScnDetails[i].state == LOBBY_SCN_DETAILS_NONE) {
      pick = i;
    }
  }
  if (pick < 0) return -1;
  memset(&cs->lobbyScnDetails[pick], 0, sizeof(cs->lobbyScnDetails[pick]));
  SDL_strlcpy(cs->lobbyScnDetails[pick].file, file,
              sizeof(cs->lobbyScnDetails[pick].file));
  return pick;
}

/* A name that fits a slot and a request's one-byte length. */
static bool clientSimScnDetailsNameOk(const char *file) {
  size_t n;
  if (file == NULL || file[0] == '\0') return false;
  n = strlen(file);
  return n < LOBBY_SCENARIO_FILE_LEN && n <= 255;
}

void clientSimLobbyScenarioDetailsWant(ClientSim *cs, const char *file) {
  int i;
  if (cs == NULL || !clientSimScnDetailsNameOk(file)) return;
  if (clientSimScnDetailsFind(cs, file) >= 0) return;
  i = clientSimScnDetailsTake(cs, file);
  if (i < 0) return;
  cs->lobbyScnDetails[i].state = LOBBY_SCN_DETAILS_WANTED;
}

void clientSimLobbyScenarioDetailsPut(ClientSim *cs, const char *file,
                                      bool found, const uint8_t *bytes,
                                      size_t len) {
  int i;
  if (cs == NULL || !clientSimScnDetailsNameOk(file)) return;
  i = clientSimScnDetailsFind(cs, file);
  if (i < 0) i = clientSimScnDetailsTake(cs, file);
  if (i < 0) return;
  /* A blob that is not one reads as a file with nothing known about it,
     rather than as something the dialog would have to check again. */
  if (found && (len > SCN_DETAILS_MAX || (len > 0 && bytes == NULL) ||
                !scnDetailsValid(bytes, len))) {
    found = false;
  }
  cs->lobbyScnDetails[i].state =
      found ? LOBBY_SCN_DETAILS_FOUND : LOBBY_SCN_DETAILS_NONE;
  cs->lobbyScnDetails[i].len = found ? (uint16_t)len : 0;
  if (found && len > 0) memcpy(cs->lobbyScnDetails[i].bytes, bytes, len);
  /* The settings block and the identity are put after this, and read as
     not known until they are. */
  cs->lobbyScnDetails[i].settingsKnown = false;
  cs->lobbyScnDetails[i].settingsLen   = 0;
  cs->lobbyScnDetails[i].identityKnown = false;
  cs->lobbyScnDetails[i].author[0]     = 0;
  cs->lobbyScnDetails[i].updated[0]    = 0;
}

void clientSimLobbyScenarioDetailsForget(ClientSim *cs) {
  if (cs == NULL) return;
  memset(cs->lobbyScnDetails, 0, sizeof(cs->lobbyScnDetails));
  /* An answer still arriving belongs to a slot that is gone; the bulk
     receiver finishes filling the buffer and the completion drops it. */
  cs->lobbyScnDetailsRxSlot = 0;
}

void clientSimLobbyScenarioSettingsPut(ClientSim *cs, const char *file,
                                       const uint8_t *bytes, size_t len) {
  int i;
  if (cs == NULL || !clientSimScnDetailsNameOk(file)) return;
  i = clientSimScnDetailsFind(cs, file);
  if (i < 0 || cs->lobbyScnDetails[i].state != LOBBY_SCN_DETAILS_FOUND) {
    return;
  }
  /* A block that does not read is kept as no settings, so the dialog draws
     nothing rather than a half-read row. */
  if (len > SCN_SETTINGS_BLOB_MAX || (len > 0 && bytes == NULL) ||
      scnSettingsBlobRead(bytes, len, NULL, 0) < 0) {
    len = 0;
  }
  cs->lobbyScnDetails[i].settingsKnown = true;
  cs->lobbyScnDetails[i].settingsLen   = (uint16_t)len;
  if (len > 0) memcpy(cs->lobbyScnDetails[i].settings, bytes, len);
}

bool clientSimGetLobbyScenarioSettings(const ClientSim *cs, const char *file,
                                       const uint8_t **bytes, size_t *len) {
  int i;
  if (bytes != NULL) *bytes = NULL;
  if (len != NULL) *len = 0;
  if (cs == NULL || file == NULL || file[0] == '\0') return false;
  i = clientSimScnDetailsFind(cs, file);
  if (i < 0 || cs->lobbyScnDetails[i].state != LOBBY_SCN_DETAILS_FOUND ||
      !cs->lobbyScnDetails[i].settingsKnown) {
    return false;
  }
  if (len != NULL) *len = cs->lobbyScnDetails[i].settingsLen;
  if (bytes != NULL && cs->lobbyScnDetails[i].settingsLen > 0) {
    *bytes = cs->lobbyScnDetails[i].settings;
  }
  return true;
}

void clientSimLobbyScenarioIdentityPut(ClientSim *cs, const char *file,
                                       const char *author,
                                       const char *updated) {
  int i;
  if (cs == NULL || !clientSimScnDetailsNameOk(file)) return;
  i = clientSimScnDetailsFind(cs, file);
  if (i < 0 || cs->lobbyScnDetails[i].state != LOBBY_SCN_DETAILS_FOUND) {
    return;
  }
  /* Cleaned and checked here as well as on the wire, so a caller in this
     process that read a manifest some other way is held to the same. */
  (void)scnIdentityCleanAuthor(cs->lobbyScnDetails[i].author,
                               sizeof(cs->lobbyScnDetails[i].author), author,
                               author != NULL ? strlen(author) : 0);
  cs->lobbyScnDetails[i].updated[0] = 0;
  if (scnIdentityUpdatedValid(updated)) {
    SDL_strlcpy(cs->lobbyScnDetails[i].updated, updated,
                sizeof(cs->lobbyScnDetails[i].updated));
  }
  cs->lobbyScnDetails[i].identityKnown = true;
}

bool clientSimGetLobbyScenarioIdentity(const ClientSim *cs, const char *file,
                                       const char **author,
                                       const char **updated) {
  int i;
  if (author != NULL) *author = "";
  if (updated != NULL) *updated = "";
  if (cs == NULL || file == NULL || file[0] == '\0') return false;
  i = clientSimScnDetailsFind(cs, file);
  if (i < 0 || cs->lobbyScnDetails[i].state != LOBBY_SCN_DETAILS_FOUND ||
      !cs->lobbyScnDetails[i].identityKnown) {
    return false;
  }
  if (author != NULL) *author = cs->lobbyScnDetails[i].author;
  if (updated != NULL) *updated = cs->lobbyScnDetails[i].updated;
  return true;
}

bool clientSimGetLobbyScriptSetting(const ClientSim *cs, const char *file,
                                    const char *id, int32_t *out) {
  int i;
  if (cs == NULL || file == NULL || id == NULL) return false;
  for (i = 0; i < cs->lobbyScriptSettingCount; i++) {
    if (strcmp(cs->lobbyScriptSettings[i].file, file) == 0 &&
        strcmp(cs->lobbyScriptSettings[i].id, id) == 0) {
      if (out != NULL) *out = cs->lobbyScriptSettings[i].value;
      return true;
    }
  }
  return false;
}

bool clientSimGetLobbyScriptSettingLocked(const ClientSim *cs,
                                          const char *file, const char *id) {
  int i;
  if (cs == NULL || file == NULL || id == NULL) return false;
  for (i = 0; i < cs->lobbyScriptSettingCount; i++) {
    if (strcmp(cs->lobbyScriptSettings[i].file, file) == 0 &&
        strcmp(cs->lobbyScriptSettings[i].id, id) == 0) {
      return cs->lobbyScriptSettings[i].locked;
    }
  }
  return false;
}

bool clientSimLobbyScriptSettingsSupported(const ClientSim *cs) {
  return cs != NULL && cs->lobbyScriptSettingsSupported;
}

ClientScnDetailsState clientSimGetLobbyScenarioDetails(const ClientSim *cs,
                                                       const char *file,
                                                       const uint8_t **bytes,
                                                       size_t *len) {
  int i;
  if (bytes != NULL) *bytes = NULL;
  if (len != NULL) *len = 0;
  if (cs == NULL || file == NULL || file[0] == '\0') {
    return CLIENT_SCN_DETAILS_UNKNOWN;
  }
  i = clientSimScnDetailsFind(cs, file);
  if (i < 0) return CLIENT_SCN_DETAILS_UNKNOWN;
  switch (cs->lobbyScnDetails[i].state) {
    case LOBBY_SCN_DETAILS_FOUND:
      if (len != NULL) *len = cs->lobbyScnDetails[i].len;
      if (bytes != NULL && cs->lobbyScnDetails[i].len > 0) {
        *bytes = cs->lobbyScnDetails[i].bytes;
      }
      return CLIENT_SCN_DETAILS_FOUND;
    case LOBBY_SCN_DETAILS_NONE:
      return CLIENT_SCN_DETAILS_NONE;
    default:
      return CLIENT_SCN_DETAILS_WAITING;
  }
}

/* ---- Spectator feed: capture (transport-facing) + drain (session-facing) ---- */

void clientSimSpectatorPushSeed(ClientSim *cs, uint8_t *blob, uint32_t len) {
  if (!cs) { free(blob); return; }
  if (cs->spectatorFeed.seedBlob != NULL) {
    free(cs->spectatorFeed.seedBlob);   /* one seed per session — replace */
  }
  cs->spectatorFeed.seedBlob  = blob;   /* ownership transferred in */
  cs->spectatorFeed.seedLen   = len;
  cs->spectatorFeed.seedReady = true;
}

bool clientSimSpectatorPushRecord(ClientSim *cs, bool isKeyframe,
                                  uint32_t gameTick, uint32_t segment,
                                  const uint8_t *payload, uint32_t payloadLen) {
  ClientSpecRecordNode *node;
  if (!cs) return false;
  node = (ClientSpecRecordNode *)calloc(1, sizeof(*node));
  if (node == NULL) return false;
  if (payloadLen > 0) {
    node->payload = (uint8_t *)malloc(payloadLen);
    if (node->payload == NULL) { free(node); return false; }
    memcpy(node->payload, payload, payloadLen);
  }
  node->isKeyframe = isKeyframe;
  node->gameTick   = gameTick;
  node->segment    = segment;
  node->payloadLen = payloadLen;
  node->next       = NULL;
  if (cs->spectatorFeed.recordTail != NULL) {
    cs->spectatorFeed.recordTail->next = node;
  } else {
    cs->spectatorFeed.recordHead = node;
  }
  cs->spectatorFeed.recordTail = node;
  cs->spectatorFeed.recordCount++;
  return true;
}

void clientSimSpectatorFeedClear(ClientSim *cs) {
  ClientSpecRecordNode *n;
  if (!cs) return;
  if (cs->spectatorFeed.seedBlob != NULL) {
    free(cs->spectatorFeed.seedBlob);
  }
  n = cs->spectatorFeed.recordHead;
  while (n != NULL) {
    ClientSpecRecordNode *next = n->next;
    free(n->payload);
    free(n);
    n = next;
  }
  memset(&cs->spectatorFeed, 0, sizeof(cs->spectatorFeed));
}

bool clientSimSpectatorSeedReady(const ClientSim *cs) {
  return cs && cs->spectatorFeed.seedReady;
}

bool clientSimSpectatorTakeSeed(ClientSim *cs, uint8_t **outBlob,
                                uint32_t *outLen) {
  if (!cs || !cs->spectatorFeed.seedReady || cs->spectatorFeed.seedBlob == NULL) {
    return false;
  }
  if (outBlob != NULL) *outBlob = cs->spectatorFeed.seedBlob;
  if (outLen  != NULL) *outLen  = cs->spectatorFeed.seedLen;
  cs->spectatorFeed.seedBlob  = NULL;   /* ownership transferred out */
  cs->spectatorFeed.seedLen   = 0;
  cs->spectatorFeed.seedReady = false;
  return true;
}

uint32_t clientSimSpectatorRecordCount(const ClientSim *cs) {
  return cs ? cs->spectatorFeed.recordCount : 0;
}

void clientSimSpectatorSetCountdown(ClientSim *cs, uint32_t remainingTicks) {
  if (cs == NULL) return;
  cs->spectatorFeed.countdownRemaining = remainingTicks;
  cs->spectatorFeed.countdownReceived  = true;
}

bool clientSimSpectatorCountdown(const ClientSim *cs, uint32_t *outRemaining) {
  if (cs == NULL || !cs->spectatorFeed.countdownReceived) return false;
  if (outRemaining != NULL) *outRemaining = cs->spectatorFeed.countdownRemaining;
  return true;
}

void clientSimSpectatorSetLiveLobby(ClientSim *cs, bool liveLobby) {
  if (cs == NULL) return;
  cs->spectatorFeed.liveLobby = liveLobby;
}

bool clientSimSpectatorIsLiveLobby(const ClientSim *cs) {
  return cs != NULL && cs->spectatorFeed.liveLobby;
}

bool clientSimSpectatorPopRecord(ClientSim *cs, ClientSpectatorRecord *out) {
  ClientSpecRecordNode *node;
  if (!cs || out == NULL) return false;
  node = cs->spectatorFeed.recordHead;
  if (node == NULL) return false;
  cs->spectatorFeed.recordHead = node->next;
  if (cs->spectatorFeed.recordHead == NULL) {
    cs->spectatorFeed.recordTail = NULL;
  }
  cs->spectatorFeed.recordCount--;
  out->isKeyframe = node->isKeyframe;
  out->gameTick   = node->gameTick;
  out->segment    = node->segment;
  out->payload    = node->payload;     /* ownership transferred to caller */
  out->payloadLen = node->payloadLen;
  free(node);                          /* node only — payload is the caller's now */
  return true;
}

/* spectator_drain.h seam: the logviewer-world host pulls the captured seed and
 * forward records through these void *-handle wrappers because it cannot
 * include client_sim.h (screenObj redefinition vs backend.h). Each forwards to
 * the matching clientSimSpectator* accessor; ownership transfers are unchanged.
 */
void specDrainPump(void *handle) {
  clientSimNetTick((ClientSim *)handle);
}

bool specDrainCountdown(void *handle, uint32_t *outRemaining) {
  return clientSimSpectatorCountdown((const ClientSim *)handle, outRemaining);
}

bool specDrainSeedReady(void *handle) {
  return clientSimSpectatorSeedReady((const ClientSim *)handle);
}

bool specDrainTakeSeed(void *handle, uint8_t **outBlob, uint32_t *outLen) {
  return clientSimSpectatorTakeSeed((ClientSim *)handle, outBlob, outLen);
}

uint32_t specDrainRecordCount(void *handle) {
  return clientSimSpectatorRecordCount((const ClientSim *)handle);
}

bool specDrainPopRecord(void *handle, SpecDrainRecord *out) {
  ClientSpectatorRecord rec;
  if (out == NULL) return false;
  if (!clientSimSpectatorPopRecord((ClientSim *)handle, &rec)) return false;
  out->isKeyframe = rec.isKeyframe;
  out->gameTick   = rec.gameTick;
  out->segment    = rec.segment;
  out->payload    = rec.payload;       /* ownership passes straight through */
  out->payloadLen = rec.payloadLen;
  return true;
}

bool specDrainLiveResumed(void *handle) {
  return clientSimSpectatorIsLiveLobby((const ClientSim *)handle);
}

void specDrainServerPause(void *handle, uint8_t *outFlags, uint8_t *outReason,
                          uint32_t *outEventCount) {
  const ClientSim *cs = (const ClientSim *)handle;
  uint8_t flags = clientSimGetServerPauseFlags(cs);
  /* A reason is only meaningful while something is paused. */
  uint8_t reason = (flags != 0) ? clientSimGetServerPauseReason(cs) : 0;
  if (outFlags != NULL) *outFlags = flags;
  if (outReason != NULL) *outReason = reason;
  if (outEventCount != NULL) {
    *outEventCount = (cs != NULL) ? cs->serverPauseEventCount : 0;
  }
}

bool specSeedDecodeInfo(const uint8_t *seed, size_t seedLen, SpecSeedInfo *out) {
  BYTE *scratch;
  const BYTE *ctrl = NULL;
  int ctrlLen = 0;
  int keyframeLen;
  ControlDecodeBodyFn decSettings;
  ControlDecodeBodyFn decSlot;
  bool haveSettings = false;
  int pos;
  bool found = false;

  if (out == NULL) return false;
  memset(out, 0, sizeof(*out));
  if (seed == NULL || seedLen == 0 || seedLen >= (size_t)INT_MAX) return false;

  /* Reuse the blessed keyframe translator to slice out the control snapshot
   * (it sets ctrl/ctrlLen to the snapshot within the seed). The translated
   * body is discarded — only the control slice is wanted here. */
  scratch = (BYTE *)malloc(seedLen + 1);
  if (scratch == NULL) return false;
  keyframeLen = specReplayTranslateKeyframe(seed, (int)seedLen, scratch,
                                            (int)(seedLen + 1), &ctrl, &ctrlLen);
  if (keyframeLen < 0 || ctrl == NULL || ctrlLen <= 0) {
    free(scratch);
    return false;
  }

  /* Walk the snapshot's [u16 BE type][u16 BE bodyLen][body] records (the same
   * events a normal joiner receives, embedded in the sync-replay slice
   * serverSimSerializeControlSnapshot wrote). Three events are wanted: the
   * lobby-settings event (map/settings the synthesized header needs), the
   * lobby-slot events (one per connected player — the roster a spectator host
   * uses to name lobby-chat senders who hold no tank), and the game-phase
   * discriminant (lobby/countdown/running/game-over). All records are walked
   * so the slot events, which follow the settings event, are not missed. */
  decSettings = transportControlCodecBodyDecoder(CTRL_LOBBY_SETTINGS);
  decSlot     = transportControlCodecBodyDecoder(CTRL_LOBBY_SLOT);
  pos = 0;
  while (pos + 4 <= ctrlLen) {
    uint16_t type    = (uint16_t)(((uint16_t)ctrl[pos] << 8) | ctrl[pos + 1]);
    uint16_t bodyLen = (uint16_t)(((uint16_t)ctrl[pos + 2] << 8) | ctrl[pos + 3]);
    pos += 4;
    if ((size_t)pos + bodyLen > (size_t)ctrlLen) break;
    if (type == CTRL_LOBBY_SETTINGS && !haveSettings) {
      ControlEvent evt;
      memset(&evt, 0, sizeof(evt));
      if (decSettings != NULL && decSettings(ctrl + pos, bodyLen, &evt)) {
        /* Bound the copy by the source field (<= MAP_STR_SIZE) as well as the
         * destination, so an unterminated wire name can't over-read. */
        size_t nameCap = sizeof(evt.u.lobbySettings.mapName);
        if (nameCap > sizeof(out->mapName)) nameCap = sizeof(out->mapName);
        strncpy(out->mapName, evt.u.lobbySettings.mapName, nameCap - 1);
        out->mapName[nameCap - 1] = '\0';
        out->gameType         = (uint8_t)evt.u.lobbySettings.lobbyGameType;
        out->allowHiddenMines = evt.u.lobbySettings.lobbyHiddenMines ? 1 : 0;
        out->ai               = evt.u.lobbySettings.lobbyAiType;
        out->haveInfo         = true;
        found = true;
      }
      haveSettings = true;   /* one lobby-settings event per snapshot */
    } else if (type == CTRL_GAME_PHASE_LOBBY) {
      out->specPhase = SPEC_PHASE_LOBBY;
    } else if (type == CTRL_GAME_PHASE_COUNTDOWN) {
      out->specPhase = SPEC_PHASE_COUNTDOWN;
    } else if (type == CTRL_GAME_PHASE_RUNNING) {
      out->specPhase = SPEC_PHASE_RUNNING;
    } else if (type == CTRL_GAME_PHASE_GAME_OVER) {
      out->specPhase = SPEC_PHASE_GAMEOVER;
    } else if (type == CTRL_LOBBY_SLOT) {
      ControlEvent evt;
      memset(&evt, 0, sizeof(evt));
      if (decSlot != NULL && decSlot(ctrl + pos, bodyLen, &evt)) {
        BYTE pn = evt.u.lobbySlot.playerNum;
        if (evt.u.lobbySlot.slot.connected && pn < MAX_TANKS) {
          out->lobbyPresent[pn] = true;
          /* Source playerName is PACKET_MAX_PLAYER_NAME (64); lobbyName[pn] is
           * the same width. Copy bounded by the destination and NUL-terminate
           * so an unterminated wire name can't over-read. */
          strncpy(out->lobbyName[pn], evt.u.lobbySlot.slot.playerName,
                  sizeof(out->lobbyName[pn]) - 1);
          out->lobbyName[pn][sizeof(out->lobbyName[pn]) - 1] = '\0';
        }
      }
    }
    pos += bodyLen;
  }

  free(scratch);
  return found;
}

uint8_t  clientSimGetLobbyMapUploadStatus(const ClientSim *cs)     { return cs->lobbyMapUploadStatus; }
uint8_t  clientSimGetLobbyMapUploadRejectCode(const ClientSim *cs) { return cs->lobbyMapUploadRejectCode; }
const char *clientSimGetLobbyMapUploadFinalPath(const ClientSim *cs){ return cs->lobbyMapUploadFinalPath; }

void clientSimSetWorkshopMapDir(ClientSim *cs, const char *dir) {
  if (cs == NULL) return;
  if (dir != NULL && dir[0] != '\0') {
    SDL_strlcpy(cs->workshopMapDir, dir, sizeof(cs->workshopMapDir));
  } else {
    cs->workshopMapDir[0] = '\0';
  }
}

uint8_t clientSimGetLobbyUploadKind(const ClientSim *cs) {
  if (cs == NULL) return UPLOAD_KIND_MAP;
  return cs->lobbyUploadKind;
}

uint8_t clientSimGetLobbyScriptRefuseReason(const ClientSim *cs) {
  if (cs == NULL) return SCRIPT_REFUSE_NONE;
  return cs->lobbyScriptRefuseReason;
}

int32_t clientSimGetLobbyScriptRefuseNumber(const ClientSim *cs, int which) {
  if (cs == NULL) return 0;
  return which == 0 ? cs->lobbyScriptRefuseA : cs->lobbyScriptRefuseB;
}

bool clientSimConsumeUseLocalFallback(ClientSim *cs) {
  if (!cs || !cs->lobbyMapUseLocalNeedsFallback) return false;
  cs->lobbyMapUseLocalNeedsFallback = false;
  return true;
}

uint8_t clientSimGetLobbyWbnPreviewStatus(const ClientSim *cs) {
  return cs ? cs->lobbyWbnPreviewStatus : 0;
}
const char *clientSimGetLobbyWbnPreviewErrMsg(const ClientSim *cs) {
  return cs ? cs->lobbyWbnPreviewErrMsg : "";
}
void clientSimSetLobbyWbnPreviewStatus(ClientSim *cs, uint8_t status) {
  if (!cs) return;
  cs->lobbyWbnPreviewStatus = status;
  if (status != 3) cs->lobbyWbnPreviewErrMsg[0] = '\0';
}
void clientSimSetLobbyWbnPreviewErrMsg(ClientSim *cs, const char *msg) {
  if (!cs) return;
  if (!msg) msg = "";
  SDL_strlcpy(cs->lobbyWbnPreviewErrMsg, msg,
              sizeof(cs->lobbyWbnPreviewErrMsg));
}

uint8_t clientSimGetLobbyLastRejectPacket(const ClientSim *cs)  { return cs->lobbyLastRejectPacket; }
uint8_t clientSimGetLobbyLastRejectReason(const ClientSim *cs)  { return cs->lobbyLastRejectReason; }
void    clientSimClearLobbyLastReject(ClientSim *cs) {
  cs->lobbyLastRejectPacket = 0;
  cs->lobbyLastRejectReason = 0;
}

/* View-control composition helpers. */
void clientSimTankView(ClientSim *cs) {
  viewportFollowTank(clientSimViewportMut(cs), clientSimGetScroll(cs), MY_TANK(cs));
}

void clientSimCenterTank(ClientSim *cs) {
  viewportCenterOnTank(clientSimViewportMut(cs), clientSimGetScroll(cs), MY_TANK(cs));
}

void clientSimSetAutoScroll(ClientSim *cs, bool isAuto) {
  scrollSetScrollType(clientSimGetScroll(cs), isAuto);
}

int clientSimGetScrollMechanism(void) {
  return (int)scrollGetMechanism();
}

void clientSimSetScrollMechanism(int mech) {
  scrollSetMechanism((ScrollMechanism)mech);
}

/* Which window is in force, for a frontend that cannot see the enum and has to
 * tell the two apart: the block is either placed from the classic view or
 * centred on the tank, and the scroll keys belong to whichever of them is
 * actually moving something. No sim, no window to follow. */
bool clientSimOverviewWindowFollowsView(const ClientSim *cs) {
  if (cs == NULL) {
    return FALSE;
  }
  return overviewWindowFollowsView((OverviewWindow)cs->overviewWindow);
}

/* Read from the same struct the overview places the block from, so the two
 * cannot disagree about where it is. The sub-square part is the fraction of a
 * square the classic view has scrolled past its offset, the same reading the
 * classic renderer folds in as a drag offset, so it adds to the position.
 *
 * A window centred on the tank has nothing here to follow: declining leaves
 * the caller following the tank, which is where the block is.
 */
bool clientSimGetOverviewWindowCentreF(const ClientSim *cs, float *outX,
                                       float *outY) {
  OverviewViewInputs in; /* Where the block is this tick */

  if (cs == NULL || outX == NULL || outY == NULL) {
    return FALSE;
  }
  clientSimFillOverviewViewInputs(cs, &in);
  if (overviewWindowFollowsView(in.window) == FALSE) {
    return FALSE;
  }
  if (in.viewValid == FALSE) {
    return FALSE;
  }

  *outX = (float)in.viewLeft + (float)OVERVIEW_CLASSIC_HALF + 0.5f +
          (float)in.viewSubX / 256.0f;
  *outY = (float)in.viewTop + (float)OVERVIEW_CLASSIC_HALF + 0.5f +
          (float)in.viewSubY / 256.0f;
  return TRUE;
}

void clientSimSetAutoScrollOverride(ClientSim *cs, bool value) {
  cs->scroll.autoScrollOverRide = value;
}

void clientSimSetScrollSuspended(ClientSim *cs, bool suspended) {
  scrollSetSuspended(&cs->scroll, suspended);
}

bool clientSimGetMyTankMapPos(ClientSim *cs, BYTE *mapX, BYTE *mapY) {
  if (!clientSimIsMyTankAlive(cs)) return false;
  if (mapX) *mapX = tankGetMX(&MY_TANK(cs));
  if (mapY) *mapY = tankGetMY(&MY_TANK(cs));
  return true;
}

bool clientSimGetMyTankMapPosF(ClientSim *cs, float *mapX, float *mapY) {
  WORLD wx = 0, wy = 0;
  if (!clientSimIsMyTankAlive(cs)) return false;
  tankGetWorld(&MY_TANK(cs), &wx, &wy);
  if (mapX) *mapX = (float)wx / (float)(1 << TANK_SHIFT_MAPSIZE);
  if (mapY) *mapY = (float)wy / (float)(1 << TANK_SHIFT_MAPSIZE);
  return true;
}

bool clientSimGetMyLgmMapPosF(ClientSim *cs, float *mapX, float *mapY) {
  if (!cs || MY_LGM(cs) == NULL || !lgmIsOut(&MY_LGM(cs))) return false;
  if (mapX) *mapX = (float)lgmGetWX(&MY_LGM(cs)) / (float)(1 << TANK_SHIFT_MAPSIZE);
  if (mapY) *mapY = (float)lgmGetWY(&MY_LGM(cs)) / (float)(1 << TANK_SHIFT_MAPSIZE);
  return true;
}

bool clientSimGetMyTankSubPos(ClientSim *cs, BYTE *subX, BYTE *subY) {
  WORLD wx = 0, wy = 0;
  if (!clientSimIsMyTankAlive(cs)) return false;
  tankGetWorld(&MY_TANK(cs), &wx, &wy);
  if (subX) *subX = (BYTE)(wx & ((1 << TANK_SHIFT_MAPSIZE) - 1));
  if (subY) *subY = (BYTE)(wy & ((1 << TANK_SHIFT_MAPSIZE) - 1));
  return true;
}

bool clientSimIsMyTankAlive(const ClientSim *cs) {
  if (!cs || MY_TANK((ClientSim *)cs) == NULL) return false;
  /* The destroyed state the tank carries, the same test viewportCenterOnTank
   * makes before it re-centres the main view. */
  return !tankIsDestroyed(&MY_TANK((ClientSim *)cs));
}

void clientSimBuildShellList(ClientSim *cs, screenBullets *sb,
                             int left, int rightExcl,
                             int top, int bottomExcl,
                             int originX, int originY) {
  int si;              /* Looping variable */
  BYTE myPlayer = cs->interpCtx.localPlayer;

  /* Other players' shells. Humans draw the forward-projected layer so
   * incoming shells appear at their true present position rather than
   * ~RTT/2 in the past; bots (e.g. BrainTest overlay) draw the raw
   * serverShellSnaps the brain perceives. Own shells are filtered during
   * snapshot sync, so neither source contains them. */
  if (cs->isBot) {
    for (si = 0; si < clientSimGetServerShellCount(cs); si++) {
      const ShellSnapshot *ss = &clientSimGetServerShellSnaps(cs)[si];
      BYTE smx = (BYTE)(ss->worldX >> TANK_SHIFT_MAPSIZE);
      BYTE smy = (BYTE)(ss->worldY >> TANK_SHIFT_MAPSIZE);
      if (ss->owner == myPlayer) {
        continue;
      }
      if (smx >= left && smx < rightExcl && smy >= top && smy < bottomExcl) {
        WORLD conv;
        BYTE spx, spy, swx, swy, sframe;
        swx = (BYTE)ss->worldX;
        swy = (BYTE)ss->worldY;
        conv = ss->worldX;
        conv <<= TANK_SHIFT_MAPSIZE;
        conv >>= TANK_SHIFT_PIXELSIZE;
        spx = (BYTE)conv;
        conv = ss->worldY;
        conv <<= TANK_SHIFT_MAPSIZE;
        conv >>= TANK_SHIFT_PIXELSIZE;
        spy = (BYTE)conv;
        sframe = (BYTE)(utilGetDir((TURNTYPE)ss->angle) + SHELL_START_EXPLODE + 1);
        screenBulletsAddItem(sb, (BYTE)(smx - originX), (BYTE)(smy - originY),
                             spx, spy, sframe, swx, swy,
                             utilGetFineDir((TURNTYPE)ss->angle));
      }
    }
  } else {
    for (si = 0; si < clientSimGetProjectedShellCount(cs); si++) {
      const ProjectedShell *ps = &clientSimGetProjectedShells(cs)[si];
      WORLD sx = (WORLD)(int)ps->fx;
      WORLD sy = (WORLD)(int)ps->fy;
      BYTE smx = (BYTE)(sx >> TANK_SHIFT_MAPSIZE);
      BYTE smy = (BYTE)(sy >> TANK_SHIFT_MAPSIZE);
      /* Ours come from the predicted array below. */
      if (ps->owner == myPlayer) {
        continue;
      }
      if (smx >= left && smx < rightExcl && smy >= top && smy < bottomExcl) {
        WORLD conv;
        BYTE spx, spy, sframe;
        conv = sx;
        conv <<= TANK_SHIFT_MAPSIZE;
        conv >>= TANK_SHIFT_PIXELSIZE;
        spx = (BYTE)conv;
        conv = sy;
        conv <<= TANK_SHIFT_MAPSIZE;
        conv >>= TANK_SHIFT_PIXELSIZE;
        spy = (BYTE)conv;
        sframe = (BYTE)(utilGetDir((TURNTYPE)ps->angle) + SHELL_START_EXPLODE + 1);
        screenBulletsAddItem(sb, (BYTE)(smx - originX), (BYTE)(smy - originY),
                             spx, spy, sframe, (BYTE)sx, (BYTE)sy,
                             utilGetFineDir((TURNTYPE)ps->angle));
      }
    }
  }

  /* Client-predicted shells (local player only) */
  for (si = 0; si < clientSimGetPredictedShellCount(cs); si++) {
    const PredictedShell *ps = &clientSimGetPredictedShells(cs)[si];
    BYTE pmx, pmy;
    /* An expired shell would draw a ghost frame beside its own explosion. */
    if (ps->length <= SHELL_DEATH) {
      continue;
    }
    pmx = (BYTE)(ps->x >> TANK_SHIFT_MAPSIZE);
    pmy = (BYTE)(ps->y >> TANK_SHIFT_MAPSIZE);
    if (pmx >= left && pmx < rightExcl && pmy >= top && pmy < bottomExcl) {
      WORLD conv;
      BYTE ppx, ppy, pframe;
      conv = ps->x;
      conv <<= TANK_SHIFT_MAPSIZE;
      conv >>= TANK_SHIFT_PIXELSIZE;
      ppx = (BYTE)conv;
      conv = ps->y;
      conv <<= TANK_SHIFT_MAPSIZE;
      conv >>= TANK_SHIFT_PIXELSIZE;
      ppy = (BYTE)conv;
      pframe = (BYTE)(utilGetDir(ps->angle) + SHELL_START_EXPLODE + 1);
      screenBulletsAddItem(sb, (BYTE)(pmx - originX), (BYTE)(pmy - originY),
                           ppx, ppy, pframe, (BYTE)ps->x, (BYTE)ps->y,
                           utilGetFineDir(ps->angle));
    }
  }
}

void clientSimPrepareOverviewEntities(ClientSim *cs, screenTanks *tks,
                                      screenLgm *lgms, screenBullets *sb) {
  GameSim *gs; /* The client's own sim, source of the shell and explosion lists */

  /* Nothing to walk the map for without a local tank: screenTanksPrepare
   * dereferences it, and the two other builders are of no use on their own.
   * The caller's lists are left as it created them — empty. */
  if (cs == NULL || MY_TANK(cs) == NULL) {
    return;
  }

  /* One rect over the whole map. With leftPos and top at 0 the relative BYTE
   * positions the builders write out are the absolute map squares, which is
   * what lets the caller test each entity against the square it stands on.
   * The last row and column drop out of the LGM and explosion walks, whose
   * far bound is exclusive, and nothing can ever be there: tanks and LGM
   * destinations are held inside the mine border, and nothing a shell can
   * reach and blow up on is further out. */
  if (tks != NULL) {
    screenTanksPrepare(cs, tks, &MY_TANK(cs), 0, MAP_ARRAY_LAST, 0,
                       MAP_ARRAY_LAST);
  }
  if (lgms != NULL) {
    screenLgmPrepare(cs, lgms, 0, MAP_ARRAY_LAST, 0, MAP_ARRAY_LAST);
  }
  if (sb != NULL) {
    gs = clientSimGetGameSim(cs);

    /* Shells do not come from gs->shs. A client's shs list is not where the
     * shells it can see live: other players' arrive as the forward-projected
     * layer and the local player's own as client-side predictions, which is
     * why the main view walks those two arrays rather than calling
     * shellsCalcScreenBullets. Same list builder here, over a rect every
     * square passes — the caller wants the whole map and filters per square —
     * and with no origin to subtract, so the squares stay absolute like the
     * rest of what this fills in. */
    clientSimBuildShellList(cs, sb, 0, MAP_ARRAY_SIZE, 0, MAP_ARRAY_SIZE, 0, 0);

    explosionsCalcScreenBullets(&gs->expl, sb, 0, MAP_ARRAY_LAST, 0,
                                MAP_ARRAY_LAST);
    tkExplosionCalcScreenBullets(&gs->tankExplosions, sb, 0, MAP_ARRAY_LAST, 0,
                                 MAP_ARRAY_LAST);
  }
}

bool clientSimGetGunsightTile(ClientSim *cs, BYTE *mapX, BYTE *mapY) {
  if (!cs || MY_TANK(cs) == NULL) return false;
  BYTE px, py;
  tankGetGunsight(&cs->sim, &MY_TANK(cs), mapX, mapY, &px, &py);
  return true;
}

bool clientSimGetGunsightPos(ClientSim *cs, BYTE *mapX, BYTE *mapY,
                             BYTE *pixelX, BYTE *pixelY) {
  if (!cs || MY_TANK(cs) == NULL) return false;
  if (!clientSimIsMyTankAlive(cs)) return false;
  if (!tankIsGunsightShow(&MY_TANK(cs))) return false;
  /* tankGetGunsight reads the raw sim pose, not the render-smoothed one the
   * main view feeds tankGetGunsightAt. That view also redraws the own hull at
   * the smoothed pose, so the two agree there; a caller that draws the tank
   * straight from screenTanksPrepare has no such fixup, and smoothing only the
   * crosshair would put it out of step with the tank sprite beside it. */
  tankGetGunsight(&cs->sim, &MY_TANK(cs), mapX, mapY, pixelX, pixelY);
  return true;
}

bool clientSimGetShotEnd(ClientSim *cs, BYTE *mapX, BYTE *mapY,
                         BYTE *pixelX, BYTE *pixelY) {
  if (!cs || MY_TANK(cs) == NULL) return false;
  if (!clientSimIsMyTankAlive(cs)) return false;
  tankGetGunsight(&cs->sim, &MY_TANK(cs), mapX, mapY, pixelX, pixelY);
  return true;
}

/* --- The map overview's render snapshot --- */

struct OverviewSnapshot {
  /* The memory, copied only when the sim's generation has moved on from the
   * one this copy was taken at. mapValid says a copy has been taken at all: a
   * fresh snapshot and a fresh memory both start at generation 0. haveMap is
   * false after a fill from no sim, which draws nothing. The counter restarts
   * at 0 on a round reset; a repeat of the stored value after that is at
   * worst one frame stale, since the next change moves it on again. */
  OverviewMap   map;
  unsigned      haveGeneration;
  bool          mapValid;
  bool          haveMap;

  /* The ground heights, copied whenever they differ from the sim's. They
   * belong to the map and not to the memory, so the memory's generation
   * does not cover them: a map installed over another can leave it where it
   * was. hasHeights is false for a flat map, which the reader answers with
   * NULL. */
  BYTE          heights[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
  bool          hasHeights;
  /* The game's height_step_block when the copy was taken, for a drawer that
   * marks the steps a tank cannot cross. */
  int           heightStepBlock;

  /* The per-frame lists, already through the live-square filter. The two
   * linked lists are emptied and rebuilt on every fill. */
  screenTanks   tks;
  screenLgm     lgms;
  screenBullets sb;
  bool          selfDrawn;
  BYTE          myPlayerNum;

  bool          tankAlive;
  float         tankX;
  float         tankY;
  bool          blackout;

  /* The player's own fireball, while it flies after their tank has died: its
   * middle in squares, to the 256th of a square the sim keeps it at. */
  bool          ownFireValid;
  float         ownFireX;
  float         ownFireY;

  bool          gunsightValid;
  BYTE          gsMX;
  BYTE          gsMY;
  BYTE          gsPX;
  BYTE          gsPY;

  bool          inItemView;
  uint8_t       viewKind;
  BYTE          viewTarget;
  int           pillViewX;
  int           pillViewY;

  /* The centre of the live block, for an overview window that places it from
   * the classic view. Invalid under a window that centres its block on the
   * tank, where the tank position the camera already follows is the same
   * thing. */
  bool          windowCentreValid;
  float         windowCentreX;
  float         windowCentreY;

  /* Every pill and base at its square, numbered as the classic view numbers
   * them. Rebuilt on every fill; nothing is filtered here. */
  OverviewItemLabel itemLabels[MAX_PILLS + MAX_BASES];
  int               itemLabelCount;

  /* The smart pings still on their clock, oldest first, taken with the rest
   * of the frame's reads so the render half never touches the ping ring the
   * network thread writes. */
  ClientPing        pings[MAX_CLIENT_PINGS];
  int               pingCount;

  /* A scenario's map markers, taken here for the reason the pings are: the
   * overview's render half reads this snapshot and never the live store the
   * control events write. Kept whole and by id, so a cleared marker crosses
   * as the inactive row it is. */
  ClientScnMarker   scnMarkers[SCN_MARKERS_MAX];
};

/* Whether an entity standing on (mapX, mapY) may be drawn: only a square the
 * player can see this instant. The renderer's overviewEntityIsVisible makes
 * the same test; it is restated here so the filter can run in the sim. */
static bool overviewSquareIsLive(const OverviewMap *om, int mapX, int mapY) {
  if (mapX < 0 || mapX >= MAP_ARRAY_SIZE ||
      mapY < 0 || mapY >= MAP_ARRAY_SIZE) {
    return false;
  }
  if (om == NULL) return false;
  return (om->flags[mapX][mapY] & OVERVIEW_F_LIVE) != 0;
}

/* Copies the entries the player is allowed to see into a second set of lists.
 * The builders work over the whole map — wider than anything the server culls
 * to — so this is where sight is enforced: an entity is kept only when the
 * square it stands on is live, the local player's own tank included. Whether
 * that tank survived the test is reported back through outSelfDrawn, so the
 * reticle can follow it. Copying into fresh lists rather than editing the
 * built ones leaves the sim's per-frame views untouched.
 *
 * For a tank the square it stands on is the one under its centre, which is
 * not the square the list carries: that is the sprite's top left, half a
 * square back from the centre. A tank in the top left quarter of its square is
 * listed on the square diagonally before it, and driven into an inside corner
 * of buildings that square is the corner block, which the sight mask rightly
 * calls hidden. Asking about that square dropped the player's own tank off the
 * full screen map every time they nosed into such a corner. */
static void overviewViewFilterEntities(const OverviewMap *om, BYTE me,
                                       bool selfAlive,
                                       const screenTanks *allTks,
                                       const screenLgm *allLgms,
                                       const screenBullets *allSb,
                                       screenTanks *outTks, screenLgm *outLgms,
                                       screenBullets *outSb,
                                       bool *outSelfDrawn) {
  BYTE mx, my, px, py, frame, playerNum;
  BYTE wx, wy, angle;
  BYTE cx, cy; /* The square the tank's centre is on */
  char name[PLAYER_NAME_LEN];
  BYTE count;
  BYTE total;
  int bulletTotal;
  int bullet;

  *outSelfDrawn = false;

  total = screenTanksGetNumEntries(allTks);
  for (count = 1; count <= total; count++) {
    screenTanksGetItem(allTks, count, &mx, &my, &px, &py, &frame,
                       &playerNum, name);
    bool isSelf = (playerNum == me);
    /* A tank waiting to respawn reads as sitting on the map origin, which
     * is nowhere it is, so it goes before the square it claims is tested
     * at all. This is also what takes the reticle off for the death wait:
     * outSelfDrawn stays false. */
    if (isSelf && !selfAlive) continue;
    cx = mx;
    cy = my;
    screenTanksGetCentreSquare(allTks, count, &cx, &cy);
    if (!overviewSquareIsLive(om, cx, cy)) continue;
    screenTanksGetSubPixel(allTks, count, &wx, &wy, &angle);
    screenTanksAddItem(outTks, mx, my, px, py, frame, playerNum, name,
                       wx, wy, angle);
    if (isSelf) *outSelfDrawn = true;
  }

  total = screenLgmGetNumEntries(allLgms);
  for (count = 1; count <= total; count++) {
    screenLgmGetItem(allLgms, count, &mx, &my, &px, &py, &frame);
    if (!overviewSquareIsLive(om, mx, my)) continue;
    screenLgmGetSubPixel(allLgms, count, &wx, &wy);
    screenLgmAddItem(outLgms, mx, my, px, py, frame, wx, wy);
    if (screenLgmIsOwn(allLgms, count)) screenLgmSetLastOwn(outLgms);
  }

  /* Shells, shell explosions and tank explosions share one list and one
   * position per entry, so the square each stands on is all the filter
   * needs; what the frame draws as never enters into it. */
  bulletTotal = screenBulletsGetNumEntries(allSb);
  for (bullet = 1; bullet <= bulletTotal; bullet++) {
    screenBulletsGetItem(allSb, bullet, &mx, &my, &px, &py, &frame);
    if (!overviewSquareIsLive(om, mx, my)) continue;
    screenBulletsGetSubPixel(allSb, bullet, &wx, &wy);
    screenBulletsAddItem(outSb, mx, my, px, py, frame, wx, wy,
                         screenBulletsGetAngle(allSb, bullet));
  }
}

/* The player's own fireball: where it is, and, where the square it is on is
 * not live, its entry in the snapshot's list all the same. The view the
 * player watches follows it, as the classic view centres on it, so it is
 * never left out of the picture that follows it. The entry is made as
 * tkExplosionCalcScreenBullets makes it. Only while the player's own tank is
 * dead: no other fireball is theirs. Nothing here goes back to the sim. */
static void overviewSnapshotTakeOwnFire(ClientSim *cs, OverviewSnapshot *s) {
  tkExplosion q;
  WORLD conv;
  BYTE mx, my, px, py;

  if (s->tankAlive) return;
  for (q = clientSimGetGameSim(cs)->tankExplosions; q != NULL; q = q->next) {
    if (q->creator == s->myPlayerNum) break;
  }
  if (q == NULL) return;
  s->ownFireValid = true;
  s->ownFireX = (float)q->x / (float)(1 << TANK_SHIFT_MAPSIZE);
  s->ownFireY = (float)q->y / (float)(1 << TANK_SHIFT_MAPSIZE);
  mx = (BYTE)(q->x >> TANK_SHIFT_MAPSIZE);
  my = (BYTE)(q->y >> TANK_SHIFT_MAPSIZE);
  if (overviewSquareIsLive(&s->map, mx, my)) return;
  conv = q->x;
  conv <<= TANK_SHIFT_MAPSIZE;
  conv >>= TANK_SHIFT_PIXELSIZE;
  px = (BYTE)conv;
  conv = q->y;
  conv <<= TANK_SHIFT_MAPSIZE;
  conv >>= TANK_SHIFT_PIXELSIZE;
  py = (BYTE)conv;
  screenBulletsAddItem(&s->sb, mx, my, px, py, TANK_EXPLOSION_FRAME,
                       (BYTE)q->x, (BYTE)q->y, 0);
}

OverviewSnapshot *overviewSnapshotCreate(void) {
  OverviewSnapshot *s = (OverviewSnapshot *)calloc(1, sizeof(*s));
  if (s == NULL) return NULL;
  screenTanksCreate(&s->tks);
  screenLgmCreate(&s->lgms);
  s->sb = screenBulletsCreate();
  return s;
}

void overviewSnapshotDestroy(OverviewSnapshot *s) {
  if (s == NULL) return;
  screenBulletsDestroy(&s->sb);
  screenLgmDestroy(&s->lgms);
  screenTanksDestroy(&s->tks);
  free(s);
}

void clientSimFillOverviewSnapshot(ClientSim *cs, OverviewSnapshot *s) {
  screenTanks   allTks;
  screenLgm     allLgms;
  screenBullets allSb;

  if (s == NULL) return;

  /* Empty lists and every scalar at its nothing-to-draw value first, so a
   * fill from no sim leaves what a NULL ClientSim gave the render before:
   * no map, no sprites, no marks. */
  screenTanksCreate(&s->tks);
  screenLgmDestroy(&s->lgms);
  screenLgmCreate(&s->lgms);
  screenBulletsDestroy(&s->sb);
  s->sb = screenBulletsCreate();
  s->selfDrawn     = false;
  s->myPlayerNum   = 0;
  s->tankAlive     = false;
  s->tankX         = 0.0f;
  s->tankY         = 0.0f;
  s->blackout      = false;
  s->ownFireValid  = false;
  s->ownFireX      = 0.0f;
  s->ownFireY      = 0.0f;
  s->gunsightValid = false;
  s->gsMX = s->gsMY = s->gsPX = s->gsPY = 0;
  s->inItemView    = false;
  s->viewKind      = 0;
  s->viewTarget    = 0;
  s->pillViewX     = 0;
  s->pillViewY     = 0;
  s->windowCentreValid = false;
  s->windowCentreX     = 0.0f;
  s->windowCentreY     = 0.0f;
  s->itemLabelCount = 0;
  s->pingCount     = 0;
  memset(s->scnMarkers, 0, sizeof(s->scnMarkers));
  s->haveMap       = (cs != NULL);
  if (cs == NULL) {
    s->hasHeights = false;
    return;
  }

  /* The heights. One compare of 64 KB a fill, and a copy and a scan only on
   * the fill after a map with different heights went in. */
  s->heightStepBlock = clientSimGetHeightStepBlock(cs);
#ifndef WINBOLO_HEIGHTS
  /* Every map is flat in this build: there is nothing to compare or copy. */
  s->hasHeights = false;
#else
  {
    const uint8_t *live = clientSimGetMapHeights(cs);

    if (live == NULL) {
      s->hasHeights = false;
    } else if (!s->mapValid || memcmp(s->heights, live, sizeof(s->heights)) != 0) {
      memcpy(s->heights, live, sizeof(s->heights));
      s->hasHeights = clientSimMapHasHeights(cs);
    }
  }
#endif

  /* The pings, on the clock the drawer ages them against. Sampled here rather
   * than in the render so the ring — written from the network thread — is
   * only ever read under the same lock the rest of this fill runs under. */
  s->pingCount = clientSimGetPings(cs, (uint32_t)SDL_GetTicks(), s->pings,
                                   MAX_CLIENT_PINGS);

  /* The scenario's markers, on the same terms. */
  memcpy(s->scnMarkers, cs->scnMarkers, sizeof(s->scnMarkers));

  /* Generation 0 only exists between a round reset and the seed that follows
   * it, so a match on 0 can be a snapshot filled in that same window a round
   * earlier, still holding the map from then. Copy rather than trust it; it
   * costs one memcpy on a frame between rounds. */
  if (!s->mapValid || cs->overview.generation == 0 ||
      s->haveGeneration != cs->overview.generation) {
    memcpy(&s->map, &cs->overview, sizeof(s->map));
    s->haveGeneration = cs->overview.generation;
    s->mapValid       = true;
  }

  s->myPlayerNum = clientSimGetMyPlayerNum(cs);
  s->tankAlive   = clientSimIsMyTankAlive(cs);
  if (s->tankAlive) {
    clientSimGetMyTankMapPosF(cs, &s->tankX, &s->tankY);
  }
  s->blackout      = clientSimIsMyTankDeathBlackout(cs);
  s->gunsightValid = clientSimGetGunsightPos(cs, &s->gsMX, &s->gsMY,
                                             &s->gsPX, &s->gsPY);
  s->inItemView = clientSimIsInItemView(cs);
  s->viewKind   = clientSimGetViewKind(cs);
  s->viewTarget = clientSimGetViewTarget(cs);
  s->pillViewX  = clientSimGetPillViewX(cs);
  s->pillViewY  = clientSimGetPillViewY(cs);
  s->windowCentreValid =
      clientSimGetOverviewWindowCentreF(cs, &s->windowCentreX,
                                        &s->windowCentreY);

  /* Every pill and base on the map at its square. The number is the one the
   * classic view draws — pillsGetViewPillNum / basesGetBaseNum at that
   * square, less one — so two pills the sim reports on one square number as
   * the classic view numbers them. Which squares show a number is decided at
   * draw time from the memory copy above: only the remembered tile there is
   * asked, not whether the square is live. An item a removal has taken off the map is left out here: its slot
   * still holds a record, but no lookup by square would find it, and the
   * number that lookup gives is nothing a label can draw. */
  {
    GameSim *gs = clientSimGetGameSim(cs);
    BYTE n = pillsGetNumPills(&gs->pb);
    BYTE i;
    for (i = 1; i <= n && s->itemLabelCount < MAX_PILLS + MAX_BASES; i++) {
      pillbox item;
      OverviewItemLabel *l;
      if (pillsIsActive(&gs->pb, i) == FALSE) {
        continue;
      }
      /* Nor is a pill known to have left the square its record still holds,
       * or one being carried, whose record holds the square it was lifted
       * from: the lookup by square passes over both, and that square is not
       * where a label for either belongs. */
      if (pillsGetPosState(&gs->pb, (BYTE)(i - 1)) == PILL_SQUARE_MOVED) {
        continue;
      }
      memset(&item, 0, sizeof(item));
      pillsGetPill(&gs->pb, &item, i);
      if (item.inTank != FALSE) {
        continue;
      }
      l = &s->itemLabels[s->itemLabelCount++];
      l->mapX   = item.x;
      l->mapY   = item.y;
      l->number = (BYTE)(pillsGetViewPillNum(&gs->pb, item.x, item.y,
                                             TRUE, FALSE) - 1);
      l->isBase = false;
      l->dead   = false;
    }
    n = basesGetNumBases(&gs->bs);
    for (i = 1; i <= n && s->itemLabelCount < MAX_PILLS + MAX_BASES; i++) {
      base item;
      OverviewItemLabel *l;
      if (basesIsActive(&gs->bs, i) == FALSE) {
        continue;
      }
      l = &s->itemLabels[s->itemLabelCount++];
      memset(&item, 0, sizeof(item));
      basesGetBase(&gs->bs, &item, i);
      l->mapX   = item.x;
      l->mapY   = item.y;
      l->number = (BYTE)(basesGetBaseNum(&gs->bs, item.x, item.y) - 1);
      l->isBase = true;
      l->dead   = item.owner != NEUTRAL &&
                  basesGetStatusNum(gs, i) == baseDead;
    }
  }

  /* The whole-map lists, then the filter against the copy just taken, so the
   * sprites stand on squares the same picture says are live. */
  screenTanksCreate(&allTks);
  screenLgmCreate(&allLgms);
  allSb = screenBulletsCreate();
  clientSimPrepareOverviewEntities(cs, &allTks, &allLgms, &allSb);
  overviewViewFilterEntities(&s->map, s->myPlayerNum, s->tankAlive, &allTks,
                             &allLgms, &allSb, &s->tks, &s->lgms, &s->sb,
                             &s->selfDrawn);
  overviewSnapshotTakeOwnFire(cs, s);
  screenBulletsDestroy(&allSb);
  screenLgmDestroy(&allLgms);
  screenTanksDestroy(&allTks);
}

const OverviewMap *overviewSnapshotMap(const OverviewSnapshot *s) {
  if (s == NULL || !s->haveMap) return NULL;
  return &s->map;
}

const uint8_t *overviewSnapshotHeights(const OverviewSnapshot *s) {
  if (s == NULL || !s->haveMap || !s->hasHeights) return NULL;
  return s->heights;
}

int overviewSnapshotHeightStepBlock(const OverviewSnapshot *s) {
  return s != NULL ? s->heightStepBlock : 0;
}

const screenTanks *overviewSnapshotTanks(const OverviewSnapshot *s) {
  return s ? &s->tks : NULL;
}

const screenLgm *overviewSnapshotLgms(const OverviewSnapshot *s) {
  return s ? &s->lgms : NULL;
}

const screenBullets *overviewSnapshotBullets(const OverviewSnapshot *s) {
  return s ? &s->sb : NULL;
}

bool overviewSnapshotSelfDrawn(const OverviewSnapshot *s) {
  return s ? s->selfDrawn : false;
}

BYTE overviewSnapshotMyPlayerNum(const OverviewSnapshot *s) {
  return s ? s->myPlayerNum : 0;
}

bool overviewSnapshotTankAlive(const OverviewSnapshot *s) {
  return s ? s->tankAlive : false;
}

bool overviewSnapshotTankPos(const OverviewSnapshot *s, float *mapX,
                             float *mapY) {
  if (s == NULL || !s->tankAlive) return false;
  if (mapX) *mapX = s->tankX;
  if (mapY) *mapY = s->tankY;
  return true;
}

bool overviewSnapshotBlackout(const OverviewSnapshot *s) {
  return s ? s->blackout : false;
}

bool overviewSnapshotOwnFireball(const OverviewSnapshot *s, float *mapX,
                                 float *mapY) {
  if (s == NULL || !s->ownFireValid) return false;
  if (mapX) *mapX = s->ownFireX;
  if (mapY) *mapY = s->ownFireY;
  return true;
}

bool overviewSnapshotGunsight(const OverviewSnapshot *s, BYTE *mapX,
                              BYTE *mapY, BYTE *pixelX, BYTE *pixelY) {
  if (s == NULL || !s->gunsightValid) return false;
  if (mapX)   *mapX   = s->gsMX;
  if (mapY)   *mapY   = s->gsMY;
  if (pixelX) *pixelX = s->gsPX;
  if (pixelY) *pixelY = s->gsPY;
  return true;
}

bool overviewSnapshotInItemView(const OverviewSnapshot *s) {
  return s ? s->inItemView : false;
}

uint8_t overviewSnapshotViewKind(const OverviewSnapshot *s) {
  return s ? s->viewKind : 0;
}

BYTE overviewSnapshotViewTarget(const OverviewSnapshot *s) {
  return s ? s->viewTarget : 0;
}

void overviewSnapshotItemViewSquare(const OverviewSnapshot *s, int *mapX,
                                    int *mapY) {
  if (mapX) *mapX = s ? s->pillViewX : 0;
  if (mapY) *mapY = s ? s->pillViewY : 0;
}

bool overviewSnapshotWindowCentre(const OverviewSnapshot *s, float *mapX,
                                  float *mapY) {
  if (s == NULL || !s->windowCentreValid) return false;
  if (mapX) *mapX = s->windowCentreX;
  if (mapY) *mapY = s->windowCentreY;
  return true;
}

int overviewSnapshotItemLabelCount(const OverviewSnapshot *s) {
  return s ? s->itemLabelCount : 0;
}

const ClientPing *overviewSnapshotPings(const OverviewSnapshot *s) {
  return s ? &s->pings[0] : NULL;
}

int overviewSnapshotPingCount(const OverviewSnapshot *s) {
  return s ? s->pingCount : 0;
}

const ClientScnMarker *overviewSnapshotScnMarkers(const OverviewSnapshot *s) {
  return s ? &s->scnMarkers[0] : NULL;
}

const OverviewItemLabel *overviewSnapshotItemLabels(const OverviewSnapshot *s) {
  return s ? s->itemLabels : NULL;
}

void clientSimShowMessages(ClientSim *cs, BYTE msgType, bool isShown) {
  switch (msgType) {
  case MSG_NEWSWIRE:
    messageSetNewswire(clientSimGetMessages(cs), isShown);
    break;
  case MSG_ASSISTANT:
    messageSetAssistant(clientSimGetMessages(cs), isShown);
    break;
  case MSG_AI:
    messageSetAI(clientSimGetMessages(cs), isShown);
    break;
  case MSG_NETSTATUS:
    messageSetNetStatus(clientSimGetMessages(cs), isShown);
    break;
  default:
    messageSetNetwork(clientSimGetMessages(cs), isShown);
    break;
  }
}

void clientSimNetStatusMessage(ClientSim *cs, char *messageStr) {
  clientMessageAdd(clientSimGetMessages(cs), networkStatus, (char *) "Network Status", messageStr);
}

void clientSimAssistantMessage(ClientSim *cs, const char *top,
                               const char *bottom) {
  char heading[256];
  char line[256];
  if (cs == NULL || top == NULL || bottom == NULL) {
    return;
  }
  SDL_strlcpy(heading, top, sizeof(heading));
  SDL_strlcpy(line, bottom, sizeof(line));
  clientMessageAdd(clientSimGetMessages(cs), assistantMessage, heading, line);
}

void clientSimNewswireText(ClientSim *cs, const char *text) {
  if (cs == NULL || text == NULL) return;
  clientMessageAdd(clientSimGetMessages(cs), newsWireMessage,
                   (char *) "WinBolo", (char *) text);
}

void clientSimSetCursorPos(ClientSim *cs, BYTE posX, BYTE posY) {
  viewportSetCursor(clientSimViewportMut(cs), posX, posY);
}

bool clientSimGetCursorPos(ClientSim *cs, BYTE *posX, BYTE *posY) {
  return viewportGetCursor(clientSimViewport(cs), posX, posY);
}

PlayerBitMap clientSimAllyViewMask(const ClientSim *cs) {
  PlayerBitMap mask;
  BYTE playerNum;

  mask = 0;
  if (cs == NULL) {
    return mask;
  }
  for (playerNum = 0; playerNum < MAX_TANKS; playerNum++) {
    if (playerNum == cs->myPlayerNum) {
      continue;
    }
    if (interpIsAlive(&cs->interpCtx, playerNum) == TRUE) {
      mask |= (PlayerBitMap)1 << playerNum;
    }
  }
  return mask;
}

/* The one body behind clientSimPillView / clientSimBaseView /
 * clientSimAllyView. */
static void clientSimItemView(ClientSim *cs, uint8_t kind, int horz, int vert) {
  ViewCycleInputs in; /* What the cycling takes from this client */

  clientSimFillViewCycleInputs(cs, &in);
  viewportPanInView(clientSimViewportMut(cs), clientSimGetGameSim(cs),
                    clientSimGetScroll(cs), MY_TANK(cs), kind, &in, horz, vert);
}

void clientSimPillView(ClientSim *cs, int horz, int vert) {
  clientSimItemView(cs, VIEW_KIND_PILL, horz, vert);
}

void clientSimBaseView(ClientSim *cs, int horz, int vert) {
  clientSimItemView(cs, VIEW_KIND_BASE, horz, vert);
}

/* The direction byte a cycle request carries. Both zero is the plain "next"
 * the ally key sends; the scroll keys set exactly one of the four. */
static uint8_t clientSimViewCycleDirection(int horz, int vert) {
  if (horz < 0) {
    return VIEW_CYCLE_LEFT;
  }
  if (horz > 0) {
    return VIEW_CYCLE_RIGHT;
  }
  if (vert < 0) {
    return VIEW_CYCLE_UP;
  }
  if (vert > 0) {
    return VIEW_CYCLE_DOWN;
  }
  return VIEW_CYCLE_NEXT;
}

void clientSimAllyView(ClientSim *cs, int horz, int vert) {
  uint8_t from; /* The ally we are stepping away from */

  if (cs == NULL) {
    return;
  }
  if (!cs->hasTransport) {
    /* No server to ask, so pick here. Every real game has a transport, the
     * in-process host included, which leaves the tools and tests on this
     * path. */
    clientSimItemView(cs, VIEW_KIND_ALLY, horz, vert);
    return;
  }

  /* Which ally to watch is the server's answer. Our own idea of who is
   * watchable is just the players we have happened to be sent this round,
   * which under viewPolicyKey is exactly the allies the policy is holding
   * back — so choosing here can only ever reach the ones already on screen.
   * The answer arrives as CTRL_VIEW_TARGET. */
  from = (cs->viewport.viewKind == VIEW_KIND_ALLY)
             ? (uint8_t)cs->viewport.viewTarget
             : (uint8_t)VIEW_CYCLE_FROM_NONE;
  clientSimNetSendViewCycle(cs, VIEW_KIND_ALLY,
                            clientSimViewCycleDirection(horz, vert), from);
}

void clientSimStepView(ClientSim *cs, int horz, int vert) {
  uint8_t kind = clientSimGetViewKind(cs);

  if (kind == VIEW_KIND_TANK) {
    return;
  }
  if (kind == VIEW_KIND_ALLY) {
    /* The scroll keys step between allies for the same reason the ally key
     * enters the view: the server is the one that knows who is watchable.
     * Pill and base stepping stays here — the client holds every pill and
     * base position from the map. */
    clientSimAllyView(cs, horz, vert);
    return;
  }
  clientSimItemView(cs, kind, horz, vert);
}

void clientSimApplyAllyViewTarget(ClientSim *cs, BYTE target, BYTE mapX,
                                  BYTE mapY) {
  if (cs == NULL) {
    return;
  }
  viewportEnterAllyView(clientSimViewportMut(cs), clientSimGetScroll(cs),
                        target, mapX, mapY);
}

void clientSimFollowAllyView(ClientSim *cs) {
  ViewPort *vp;  /* The camera */
  BYTE target;   /* The ally being watched */
  WORLD wx;      /* Where it is drawn */
  WORLD wy;

  if (cs == NULL) {
    return;
  }
  vp = &cs->viewport;
  target = vp->viewTarget;
  if (vp->viewKind != VIEW_KIND_ALLY || target >= MAX_TANKS ||
      cs->sim.plyrs == NULL) {
    return;
  }
  /* A hidden stub zeroes the entry; the upkeep parks on the last square. */
  if (!clientSimDrawnTankWorld(cs, target, &wx, &wy)) {
    return;
  }
  if (scrollCenterWorld(&cs->scroll, &vp->xOffset, &vp->yOffset, wx, wy) ==
      TRUE) {
    viewportRecalc(vp);
  }
}

void clientSimSyncViewState(ClientSim *cs) {
  uint8_t kind;
  uint8_t target;

  if (cs == NULL || !cs->hasTransport) {
    /* Nothing to report through — leave the last-sent pair alone so the
     * report still goes out once a transport is bound. */
    return;
  }
  kind = cs->viewport.viewKind;
  target = cs->viewport.viewTarget;
  if (kind == VIEW_KIND_TANK) {
    target = 0;
  }
  if (cs->viewStateResendTicks < CLIENT_VIEW_STATE_RESEND_TICKS) {
    cs->viewStateResendTicks++;
  }
  if (kind == cs->lastSentViewKind && target == cs->lastSentViewTarget &&
      (kind == VIEW_KIND_TANK ||
       cs->viewStateResendTicks < CLIENT_VIEW_STATE_RESEND_TICKS)) {
    return;
  }
  clientSimNetSendViewState(cs, kind, target);
  cs->lastSentViewKind = kind;
  cs->lastSentViewTarget = target;
  cs->viewStateResendTicks = 0;
}

void clientSimResetViewStateReport(ClientSim *cs) {
  if (cs == NULL) {
    return;
  }
  cs->lastSentViewKind = 0xFF;
  cs->lastSentViewTarget = 0xFF;
}

void clientSimRecalc(ClientSim *cs) {
  viewportRecalc(clientSimViewportMut(cs));
}

void clientSimUpdateView(ClientSim *cs, updateType value,
                         const struct ViewSight *sight) {
  viewportUpdateView(clientSimViewportMut(cs), clientSimGetGameSim(cs),
                     clientSimGetMyPlayerNum(cs),
                     (BYTE (*)[MAP_ARRAY_SIZE])clientSimGetBrainMap(cs), value,
                     sight);
}

void clientSimPanX(ClientSim *cs, int dxTiles) {
  viewportPanX(clientSimViewportMut(cs), dxTiles);
}

void clientSimPanY(ClientSim *cs, int dyTiles) {
  viewportPanY(clientSimViewportMut(cs), dyTiles);
}

bool clientSimTankIsDead(ClientSim *cs) {
  return tankIsDestroyed(&MY_TANK(cs));
}

bool clientSimTankScroll(ClientSim *cs) {
  /* Don't scroll the view while watching an item — the view is locked on it */
  if (clientSimIsInItemView(cs) == TRUE) {
    return FALSE;
  }

  /* When autoscroll is on, scrollAutoScroll (called from clientUiOnTick)
   * is the sole owner of *xValue / *yValue and subPosX/Y. The legacy
   * per-tank-tick scrollManual call here stomps on subPos (resets to 0)
   * mid-frame, producing a visible flicker — the renderer at 60Hz can
   * sample between the zero-out and the next scrollAutoScroll. Skip it. */
  if (cs->scroll.autoScroll) {
    return FALSE;
  }

  /* Autoscroll OFF = WinBolo-style manual scrolling: scrollNoAutoScroll
   * (run each tick from clientUiOnTick) is the sole follow. This legacy
   * per-tank-tick scrollManual was a second, more aggressive follow (its
   * left-pull fires on rightPos==FALSE / any non-west facing), so driving
   * east it yanked the tank back to column >=2 and fought a manual keyboard
   * scroll-right (the column 1<->2 jitter). Don't run it. */
  return FALSE;
}

void clientSimManMove(ClientSim *cs, buildSelect buildS) {
  if (!tankIsDestroyed(&MY_TANK(cs)) && clientSimGetNetStatus(cs) != netFailed) {
    /* Route build request through InputPacket so the server sim
     * processes it authoritatively (matches brain build path). */
    clientSimSetPendingBuild(cs,
                             (BYTE) buildS + 1,  /* 1-based in InputPacket (0=none) */
                             (BYTE) (clientSimGetCursorPosX(cs) + clientSimGetXOffset(cs)),
                             (BYTE) (clientSimGetCursorPosY(cs) + clientSimGetYOffset(cs)));
  }
}

void clientSimManMoveToMap(ClientSim *cs, BYTE mapX, BYTE mapY, buildSelect buildS) {
  if (!tankIsDestroyed(&MY_TANK(cs)) && clientSimGetNetStatus(cs) != netFailed) {
    clientSimSetPendingBuild(cs, (BYTE) buildS + 1, mapX, mapY);
  }
}

void clientSimCycleBuildSelect(ClientSim *cs, int delta) {
  static const buildSelect order[] = { BsTrees, BsRoad, BsBuilding, BsPillbox, BsMine };
  const int N = (int)(sizeof(order) / sizeof(order[0]));
  buildSelect cur = clientSimGetCurrentBuildSelect(cs);
  int idx = 0;
  for (int i = 0; i < N; i++) {
    if (order[i] == cur) { idx = i; break; }
  }
  idx = ((idx + delta) % N + N) % N;
  clientSimSetCurrentBuildSelect(cs, order[idx]);
}

/* Draw other tanks from their full world position (the Smooth mode). */
void clientSimSetFineTankPositions(ClientSim *cs, bool on) {
  if (cs == NULL) return;
  cs->fineTankPositions = on;
}

bool clientSimGetFineTankPositions(const ClientSim *cs) {
  return cs != NULL && cs->fineTankPositions;
}

/* Alliance accessors. */

/* A seat the roster is holding with nobody on the field — a held seat
   between waves. Unfielding keeps everything the roster knows, the
   players-table identity included, so playersScreenAllience goes on
   reading the seat as a live player and answers tankEvil for it. It has
   no tank, though, so the status strip must not draw one.

   Both routes to that strip ask this one question: the accessor below,
   which the per-frame draw sites call, and playersSetPlayer, which works
   out its own alliance for the status tile on a join or a rename. */
bool clientSimSlotIsUnfielded(const ClientSim *cs, BYTE playerNum) {
  const ClientLobbySlot *slot;

  if (cs == NULL) return false;
  slot = clientSimGetLobbySlot(cs, playerNum);
  return slot != NULL && slot->connected && !slot->fielded;
}

tankAlliance clientSimGetTankAlliance(ClientSim *cs, BYTE playerNum) {
  /* 1-based in, 0-based through — for the held-seat test as much as for
     the table lookup after it. A playerNum of 0 wraps to 255, which is out
     of range for both and answers tankNone either way, as it did before. */
  if (clientSimSlotIsUnfielded(cs, (BYTE) (playerNum - 1))) return tankNone;
  return playersScreenAllience(&clientSimGetGameSim(cs)->plyrs, clientSimGetMyPlayerNum(cs), (BYTE) (playerNum - 1));
}

pillAlliance clientSimGetPillAlliance(ClientSim *cs, BYTE pillNum) {
  return pillsGetAllianceNum(clientSimGetGameSim(cs), &clientSimGetGameSim(cs)->pb, pillNum);
}

baseAlliance clientSimGetBaseAlliance(ClientSim *cs, BYTE baseNum) {
  return basesGetStatusNum(clientSimGetGameSim(cs), baseNum);
}

BYTE clientSimGetPillNumPos(ClientSim *cs, BYTE mx, BYTE my) {
  /* A grounded pill only: a carried pill's record still holds the square it
     was lifted from, and the number drawn there has to be that of the pill the
     view draws on it, which is never a carried one. */
  return pillsGetViewPillNum(&clientSimGetGameSim(cs)->pb, (BYTE) (clientSimGetXOffset(cs) + mx), (BYTE) (clientSimGetYOffset(cs) + my), TRUE, FALSE);
}

BYTE clientSimGetBaseNumPos(ClientSim *cs, BYTE mx, BYTE my) {
  return basesGetBaseNum(&clientSimGetGameSim(cs)->bs, (BYTE) (clientSimGetXOffset(cs) + mx), (BYTE) (clientSimGetYOffset(cs) + my));
}

/* Local tank stat accessors. */
void clientSimGetTankStats(ClientSim *cs, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount, BYTE *treesAmount) {
  tankGetStats(&MY_TANK(cs), shellsAmount, minesAmount, armourAmount, treesAmount);
}

void clientSimGetTankFullStats(ClientSim *cs, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount, BYTE *treesAmount) {
  if (shellsAmount != NULL) *shellsAmount = (BYTE) cs->sim.rules.tank_full_shells;
  if (minesAmount  != NULL) *minesAmount  = (BYTE) cs->sim.rules.tank_full_mines;
  if (armourAmount != NULL) *armourAmount = (BYTE) cs->sim.rules.tank_full_armour;
  if (treesAmount  != NULL) *treesAmount  = (BYTE) cs->sim.rules.tank_full_trees;
}

void clientSimGetBaseFullStats(ClientSim *cs, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount) {
  if (shellsAmount != NULL) *shellsAmount = (BYTE) cs->sim.rules.base_full_shells;
  if (minesAmount  != NULL) *minesAmount  = (BYTE) cs->sim.rules.base_full_mines;
  if (armourAmount != NULL) *armourAmount = (BYTE) cs->sim.rules.base_full_armour;
}

/* No sim is not a classic sim: a caller with nothing to read cannot be told
   the numbers it would have read are the right ones. */
bool clientSimRulesAreClassic(ClientSim *cs) {
  return cs != NULL && simRulesAreClassic(&cs->sim.rules);
}

int clientSimRulesFirstDifference(ClientSim *cs) {
  if (cs == NULL) {
    return 0;
  }
  return simRulesFirstDifference(&cs->sim.rules);
}

void clientSimGetKillsDeaths(ClientSim *cs, int *kills, int *deaths) {
  tankGetKillsDeaths(&MY_TANK(cs), kills, deaths);
}

void clientSimConnectionLost(ClientSim *cs) {
  lgmConnectionLost(clientSimGetGameSim(cs), &MY_LGM(cs), &MY_TANK(cs), &clientSimGetGameSim(cs)->ss);
  playersConnectionLost(cs, clientSimGetGameSim(cs), &clientSimGetGameSim(cs)->plyrs, clientSimGetMyPlayerNum(cs));
}

/*********************************************************
 *NAME:          clientSaveMap
 *PURPOSE:
 * Saves the map. Returns whether the operation was
 * successful or not.
 *
 *ARGUMENTS:
 *  fileName - path and filename to save
 *********************************************************/
bool clientSaveMap(ClientSim *csPtr, char *fileName) {
  bool returnValue;

  returnValue = mapWrite(fileName, &clientSimGetGameSim(csPtr)->mp, &clientSimGetGameSim(csPtr)->pb, &clientSimGetGameSim(csPtr)->bs, &clientSimGetGameSim(csPtr)->ss);
  if (returnValue == TRUE) {
    if (clientSimGetNetType(csPtr) == netSingle) {
      MessageArgs args;
      memset(&args, 0, sizeof(args));
      playersMakeMessageName(csPtr, &clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), clientSimGetMyPlayerNum(csPtr), args.playerName);
      args.playerFlags = playersGetAccountFlags(&clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr));
      playersGetCountryCode(&clientSimGetGameSim(csPtr)->plyrs, clientSimGetMyPlayerNum(csPtr), args.playerCountry);
      clientSimGetGameSim(csPtr)->callbacks.messageAdd(clientSimGetGameSim(csPtr)->callbacks.ctx, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_SAVED_MAP, &args);
    }
  }
  return returnValue;
}

/* ================================================================
 * Live-sim map / pill / base / start readers.
 * ================================================================ */

BYTE clientSimGetMapTerrain(const ClientSim *cs, BYTE x, BYTE y) {
  return mapGetPos(&clientSimGetGameSim((ClientSim *)cs)->mp, x, y);
}

/* The map a height reader works on, or NULL when there is none to read. */
static map *clientSimHeightMap(const ClientSim *cs) {
  GameSim *gs;

  if (cs == NULL) return NULL;
  gs = clientSimGetGameSim((ClientSim *)cs);
  if (gs == NULL || gs->mp == NULL) return NULL;
  return &gs->mp;
}

BYTE clientSimGetMapHeight(const ClientSim *cs, BYTE x, BYTE y) {
  map *mp = clientSimHeightMap(cs);

  return mp != NULL ? mapGetHeight(mp, x, y) : 0;
}

bool clientSimMapHasHeights(const ClientSim *cs) {
#ifdef WINBOLO_HEIGHTS
  map *mp = clientSimHeightMap(cs);

  return mp != NULL && mapHasHeights(mp) == TRUE;
#else
  /* Every map is flat in this build. */
  (void)cs;
  return false;
#endif
}

const uint8_t *clientSimGetMapHeights(const ClientSim *cs) {
  map *mp = clientSimHeightMap(cs);

  return mp != NULL ? mapGetHeights(mp) : NULL;
}

int clientSimGetHeightSlopeSpeed(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return (int) SIM_RULES_HEIGHT_SLOPE_SPEED(&clientSimGetGameSim((ClientSim *)cs)->rules);
}

int clientSimGetHeightStepBlock(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return (int) SIM_RULES_HEIGHT_STEP_BLOCK(&clientSimGetGameSim((ClientSim *)cs)->rules);
}

bool clientSimGetHeightSight(const ClientSim *cs) {
  if (cs == NULL) return false;
  return SIM_RULES_HEIGHT_SIGHT(&clientSimGetGameSim((ClientSim *)cs)->rules) != 0;
}

bool clientSimCopyMapHeights(const ClientSim *cs, uint8_t *out, size_t cap) {
  map *mp = clientSimHeightMap(cs);

  if (mp == NULL || out == NULL || cap < (size_t)CLIENT_SIM_HEIGHT_BYTES) {
    return false;
  }
  memcpy(out, mapGetHeights(mp), CLIENT_SIM_HEIGHT_BYTES);
  return true;
}

bool clientSimMapIsMine(const ClientSim *cs, BYTE x, BYTE y) {
  return mapIsMine(&clientSimGetGameSim((ClientSim *)cs)->mp, x, y);
}

bool clientSimPillExistsAt(const ClientSim *cs, BYTE x, BYTE y) {
  return pillsExistPos(&clientSimGetGameSim((ClientSim *)cs)->pb, x, y);
}

BYTE clientSimPillGetScreenHealthAt(ClientSim *cs, BYTE x, BYTE y) {
  GameSim *gs = clientSimGetGameSim(cs);
  return pillsGetScreenHealth(gs, &gs->pb, x, y, gs->viewPlayer);
}

bool clientSimBaseExistsAt(const ClientSim *cs, BYTE x, BYTE y) {
  return basesExistPos(&clientSimGetGameSim((ClientSim *)cs)->bs, x, y);
}

baseAlliance clientSimBaseGetAllianceAt(ClientSim *cs, BYTE x, BYTE y) {
  GameSim *gs = clientSimGetGameSim(cs);
  return basesGetAlliancePos(gs, x, y, gs->viewPlayer);
}

bool clientSimBaseAmOwnerAt(ClientSim *cs, BYTE player, BYTE x, BYTE y) {
  return basesAmOwner(clientSimGetGameSim(cs), player, x, y);
}

BYTE clientSimGetPillCount(const ClientSim *cs) {
  return pillsGetNumPills(&clientSimGetGameSim((ClientSim *)cs)->pb);
}

BYTE clientSimGetBaseCount(const ClientSim *cs) {
  return basesGetNumBases(&clientSimGetGameSim((ClientSim *)cs)->bs);
}

BYTE clientSimGetStartCount(const ClientSim *cs) {
  return startsGetNumStarts(&clientSimGetGameSim((ClientSim *)cs)->ss);
}

bool clientSimGetPill(ClientSim *cs, BYTE i,
                      BYTE *x, BYTE *y, BYTE *owner, BYTE *armour,
                      bool *inTank) {
  GameSim *gs = clientSimGetGameSim(cs);
  pillbox p;
  BYTE n = pillsGetNumPills(&gs->pb);
  if (i == 0 || i > n) return false;
  if (!pillsIsActive(&gs->pb, i)) return false;
  pillsGetPill(&gs->pb, &p, i);
  if (x)      *x      = p.x;
  if (y)      *y      = p.y;
  if (owner)  *owner  = p.owner;
  if (armour) *armour = p.armour;
  if (inTank) *inTank = p.inTank;
  return true;
}

bool clientSimGetBase(ClientSim *cs, BYTE i,
                      BYTE *x, BYTE *y, BYTE *owner) {
  GameSim *gs = clientSimGetGameSim(cs);
  base b;
  BYTE n = basesGetNumBases(&gs->bs);
  if (i == 0 || i > n) return false;
  if (!basesIsActive(&gs->bs, i)) return false;
  basesGetBase(&gs->bs, &b, i);
  if (x)     *x     = b.x;
  if (y)     *y     = b.y;
  if (owner) *owner = b.owner;
  return true;
}

bool clientSimGetBaseStats(ClientSim *cs, BYTE i,
                           BYTE *shells, BYTE *mines, BYTE *armour) {
  GameSim *gs = clientSimGetGameSim(cs);
  BYTE n = basesGetNumBases(&gs->bs);
  if (i == 0 || i > n) return false;
  if (!basesIsActive(&gs->bs, i)) return false;
  basesGetStats(&gs->bs, i, shells, mines, armour);
  return true;
}

BYTE clientSimGetStatusBase(ClientSim *cs) {
  WORLD wx = 0, wy = 0;
  GameSim *gs;
  BYTE b;
  if (cs == NULL || MY_TANK(cs) == NULL) return 0;
  gs = clientSimGetGameSim(cs);
  /* The same pick client_ui_events.c makes each tick for the status panel. */
  tankGetWorld(&MY_TANK(cs), &wx, &wy);
  b = basesGetClosest(gs, wx, wy);
  if (b == 0 || b > basesGetNumBases(&gs->bs)) return 0;
  return b;
}

bool clientSimGetStart(ClientSim *cs, BYTE i,
                       BYTE *x, BYTE *y, BYTE *dir) {
  GameSim *gs = clientSimGetGameSim(cs);
  start s;
  BYTE n = startsGetNumStarts(&gs->ss);
  if (i == 0 || i > n) return false;
  startsGetStartStruct(&gs->ss, &s, i);
  if (x)   *x   = s.x;
  if (y)   *y   = s.y;
  if (dir) *dir = startsConvertDir((BYTE)((s.dir < 16) ? s.dir : 0));
  return true;
}

bool clientSimGetServerBotSlots(const ClientSim *cs, ClientServerBotSlots *out) {
  if (cs == NULL || !cs->serverBotSlotsHave) return false;
  if (out != NULL) *out = cs->serverBotSlots;
  return true;
}
