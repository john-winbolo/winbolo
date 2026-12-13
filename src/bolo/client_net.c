/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * client_net.c
 *
 * Implementation of the client_net.h wrappers — ClientSim owns the
 * Transport handle and exposes lifecycle, per-tick driver, state
 * queries, and send operations through clientSim* functions. Replaces
 * direct transport.h / transport_udp.h calls from external glue
 * (desktop GUI, android/wasm, headless, gym, lobby dialogs).
 */

#include "client_net.h"
#include "client_sim_internal.h"
#include "client_sim.h"
#include "server_sim.h"                    /* serverSimLocalJoin + accessors */
#include "server_sim_join.h"
#include "server_sim_lifecycle.h"          /* privatised setters/accessors used by local-transport branches */
#include "control_event.h"                 /* ControlEvent (local-transport ready toggle) */
#include "frontend.h"                      /* frontEndApplyLocalTankPrefs */
#include "transport.h"
#include "transport_udp.h"
#include "transport_command_codec.h"       /* commandCodecEncode — the script list's size check */
#include "bulk_transfer.h"                /* BULK_SCRIPT_* — the public status values mirror them */
#include "client_snapshot.h"                /* clientSnapshotRenderInterp */
#include "channel_mux.h"                    /* g_netFixMask — the packet-loss fixes test mask */
#include "interpolation.h"                  /* interpRenderControl */
#include "netpacks.h"                      /* MAP_DOWNLOAD_MAX_SIZE, lobbyBotNameAcceptable */
#include "input_packet.h"
#include "global.h"
#include "lobby_bot_pools.h"                /* lobbyBotPoolCount (pool uniqueness rewrite) */
#include "../server/threads.h"
#include "../gui/lang.h"
#include "../gui/dnsLookups.h"             /* server-address reverse DNS thread */
#include "../common/wb_log.h"

#include <SDL3/SDL.h>

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* === Lifecycle === */

static void clientSimTeardownTransport(ClientSim *cs) {
  if (!cs->hasTransport) return;
  if (cs->isUdpTransport) {
    /* Stop the server-address reverse-DNS thread started in
     * clientSimConnectUdp. Safe / no-op if it was never created. */
    dnsLookupsDestroy();
    transportUdpClientDestroy(&cs->transport);
  } else {
    transportLocalDestroy(&cs->transport);
  }
  cs->hasTransport = false;
  cs->transportTicksServer = false;
}

bool clientSimConnectUdp(ClientSim *cs, const char *serverAddr,
                         unsigned short serverPort, const char *playerName,
                         const char *fallbackCountry,
                         const char *password,
                         const char *wbnApiToken,
                         const char *wbnServerKey,
                         bool wantRejoin, const char *trackerAddr,
                         unsigned short trackerPort,
                         bool spectator) {
  if (cs == NULL) return false;
  clientSimTeardownTransport(cs);
  cs->transport = transportUdpClientCreate(cs, serverAddr, serverPort,
                                           playerName, fallbackCountry,
                                           password,
                                           wbnApiToken, wbnServerKey,
                                           wantRejoin, trackerAddr, trackerPort,
                                           spectator);
  cs->hasTransport = true;
  cs->isUdpTransport = true;
  cs->transportTicksServer = false;
  cs->isSpectator = spectator;
  clientSimSetLocalTransport(cs, false);
  /* Symmetric with the SP path's clientSimSetNetType(cs, netSingle) at
   * the bottom of clientSimConnectLocalBody.  Multiple sim sites branch
   * on `networkGameType == netUdp` (client_sim.c:974, :1013, :1024,
   * client_snapshot.c:737, :781); leaving it at netNone caused those
   * branches to silently take the wrong path for UDP joiners.  Set
   * here at connect time so the value is right from the first tick. */
  clientSimSetNetType(cs, netUdp);
  /* Start the background reverse-DNS thread so the lobby / net-info screens
   * can resolve the server IP to a hostname (visual only; never used to
   * connect). Torn down in clientSimTeardownTransport. The prior teardown at
   * the top of this function already stopped any earlier instance, so this
   * never double-creates. */
  dnsLookupsCreate(cs);
  return true;
}

/* Map a serverSimLocalJoin failure code to the langid the UDP path
 * uses for the equivalent reject, render it, and stash on the
 * ClientSim. INVALID_INPUT has no dedicated langid — best-fit onto
 * the name-validation reject. */
static void clientSimRenderLocalJoinReject(ClientSim *cs, LocalJoinResult res) {
  langid id;
  const char *rendered;
  switch (res) {
    case LOCAL_JOIN_INVALID_NAME:  id = STR_REJECT_INVALID_PLAYER_NAME; break;
    case LOCAL_JOIN_SLOT_FULL:     id = STR_REJECT_SERVER_FULL;         break;
    case LOCAL_JOIN_GAME_LOCKED:   id = STR_REJECT_GAME_LOCKED;         break;
    case LOCAL_JOIN_INVALID_INPUT: id = STR_REJECT_INVALID_PLAYER_NAME; break;
    default:                       id = STR_REJECT_GAME_LOCKED;         break;
  }
  rendered = langGetText(id);
  clientSimSetConnectErrorReason(cs, rendered ? rendered : "Connection rejected");
  clientSimSetConnectErrorId(cs, id);
}

/* Shared body for the active / passive local-connect paths. Runs the
 * twelve-step join+install dance under the server's threads mutex.
 * Differs from clientSimConnectLocalPassive only by which transport
 * constructor the caller passed in. */
static bool clientSimConnectLocalBody(ClientSim *cs, struct ServerSim *sim,
                                      const char *playerName,
                                      const char *fallbackCountry,
                                      uint8_t clientType, uint8_t clientFlags,
                                      bool passive) {
  Transport tr;
  LocalJoinResult res;
  BYTE slot = 0;
  BYTE compressedMap[MAP_DOWNLOAD_MAX_SIZE];
  int compLen;

  if (cs == NULL || sim == NULL) return false;

  /* 1. Allocate the transport (placeholder slot 0; refined in step 6).
   *    Transport teardown of any prior binding happens before alloc so
   *    a failed reconnect leaves cs in a known state. */
  clientSimTeardownTransport(cs);
  cs->connectErrorReason[0] = '\0';
  tr = passive ? transportLocalCreatePassive(sim, cs, 0)
               : transportLocalCreate       (sim, cs, 0);

  /* 2. Serialise the join + map install against the host's timer
   *    thread (which may already be ticking sim). */
  threadsWaitForMutex();

  /* 3. Hand the join off to ServerSim — name validation, slot search,
   *    lock-state predicate, country fill, type/flags, PLAYER_JOIN
   *    publish, WBN tracker event. */
  res = serverSimLocalJoin(sim, playerName, fallbackCountry,
                           clientType, clientFlags, &slot);
  if (res != LOCAL_JOIN_OK) {
    clientSimRenderLocalJoinReject(cs, res);
    threadsReleaseMutex();
    transportLocalDestroy(&tr);
    return false;
  }

  /* 4. Pull the compressed map blob. */
  compLen = serverSimGetCompressedMap(sim, compressedMap,
                                      (int)sizeof(compressedMap));
  if (compLen <= 0) {
    const char *rendered = langGetText(NETERR_MAPSERIALIZE);
    clientSimSetConnectErrorReason(cs, rendered ? rendered : "Map serialise failed");
    /* Undo the join so the slot is reclaimable. */
    serverSimRemovePlayer(sim, slot);
    threadsReleaseMutex();
    transportLocalDestroy(&tr);
    return false;
  }

  /* 5. Install the map onto the ClientSim. */
  if (!installCompressedMap(cs, compressedMap, compLen,
                            serverSimGetMapName(sim), /*initViewport=*/true)) {
    const char *rendered = langGetText(NETERR_MAPSERIALIZE);
    clientSimSetConnectErrorReason(cs, rendered ? rendered : "Map serialise failed");
    serverSimRemovePlayer(sim, slot);
    threadsReleaseMutex();
    transportLocalDestroy(&tr);
    return false;
  }

  /* 6. Refine the transport's snapshot-target slot from the placeholder 0
   *    (local-transport-specific; not symmetric with UDP). */
  transportLocalSetPlayerNum(&tr, slot);

  /* 7. Slot-assignment funnel: setPlayerNum + setupSelf (tank + name +
   *    client type/flags) + applyLocalTankPrefs.  Same function the
   *    UDP JOIN_ACCEPT handler calls, so the two transports cannot
   *    drift out of sync. */
  clientSimOnAssignedSlot(cs, slot, playerName, clientType, clientFlags);

  /* 9. Commit the transport binding. boundServerSim drives the
   *     local-transport branch of CTRL_LOBBY_MAP_CHANGE; the
   *     networkGameType / isLocalTransport mirrors make this a
   *     single-player ClientSim. */
  cs->transport          = tr;
  cs->hasTransport       = true;
  cs->isUdpTransport     = false;
  cs->transportTicksServer = !passive;
  clientSimSetBoundServerSim(cs, sim);
  clientSimSetLocalTransport(cs, true);
  clientSimSetNetType(cs, netSingle);

  /* 10. Register the auto-subscriber so future control events fan in
   *     through the bus. The sync-replay walks lobby state on top of
   *     the freshly-installed map. Stash the handle so disconnect /
   *     destroy can unregister cleanly. */
  /* Arm the join-replay sound guard: the synchronous sync replay below ends
   * with CTRL_LOBBY_SYNC_COMPLETE, which re-sets it true. */
  cs->lobbySyncSettled = false;
  cs->autoSubHandle = serverSimRegisterClientSubscriber(sim, cs);

  /* 11. Apply the first snapshot synchronously so the ClientSim has
   *     valid tank state before the next tick wakes up. The localTick
   *     path then takes over for subsequent ticks. */
  {
    SnapshotHeader snapHdr;
    TankSnapshot snapTanks[MAX_TANKS];
    ShellSnapshot snapShells[MAX_SNAPSHOT_SHELLS];
    TkExplosionSnapshot snapTkExplosions[MAX_SNAPSHOT_TK_EXPLOSIONS];
    BaseSnapshot snapBases[MAX_SNAPSHOT_BASES];
    PillSnapshot snapPills[MAX_SNAPSHOT_PILLS];
    GameEvent snapEvents[MAX_SNAPSHOT_EVENTS];
    if (cs->transport.getSnapshot(cs->transport.ctx, slot, &snapHdr,
                                  snapTanks, MAX_TANKS,
                                  snapShells, MAX_SNAPSHOT_SHELLS,
                                  snapTkExplosions, MAX_SNAPSHOT_TK_EXPLOSIONS,
                                  snapBases, MAX_SNAPSHOT_BASES,
                                  snapPills, MAX_SNAPSHOT_PILLS,
                                  snapEvents, MAX_SNAPSHOT_EVENTS)) {
      clientSimSyncFromSnapshot(cs, &snapHdr,
                                snapTanks, snapHdr.tankCount,
                                snapShells, snapHdr.shellCount,
                                snapTkExplosions, snapHdr.tkExplosionCount,
                                snapBases, snapHdr.baseCount,
                                snapPills, snapHdr.pillCount,
                                snapEvents, snapHdr.reliableEventCount,
                                slot);
    }
  }

  /* 12. Release. */
  threadsReleaseMutex();
  return true;
}

bool clientSimConnectLocal(ClientSim *cs, struct ServerSim *sim,
                           const char *playerName,
                           const char *fallbackCountry,
                           uint8_t clientType, uint8_t clientFlags) {
  return clientSimConnectLocalBody(cs, sim, playerName, fallbackCountry,
                                   clientType, clientFlags, /*passive=*/false);
}

bool clientSimConnectLocalPassive(ClientSim *cs, struct ServerSim *sim,
                                  const char *playerName,
                                  const char *fallbackCountry,
                                  uint8_t clientType, uint8_t clientFlags) {
  return clientSimConnectLocalBody(cs, sim, playerName, fallbackCountry,
                                   clientType, clientFlags, /*passive=*/true);
}

void clientSimDisconnect(ClientSim *cs) {
  if (cs == NULL) return;
  /* Unregister the auto-subscriber BEFORE teardown so boundServerSim
   * is still valid. clientSimConnectLocal{,Passive} stashed the
   * handle into cs->autoSubHandle; the UDP path leaves it
   * SUBSCRIBER_HANDLE_INVALID and the check below short-circuits. */
  if (cs->boundServerSim != NULL &&
      cs->autoSubHandle != SUBSCRIBER_HANDLE_INVALID) {
    serverSimUnregisterSubscriber(cs->boundServerSim, cs->autoSubHandle);
    cs->autoSubHandle = SUBSCRIBER_HANDLE_INVALID;
  }
  clientSimTeardownTransport(cs);
  clientSimSetBoundServerSim(cs, NULL);
}

bool clientSimHasTransport(const ClientSim *cs) {
  return cs != NULL && cs->hasTransport;
}

/* === Transport time ===
 * The calls below that hand work to the transport add their wall-clock
 * time to cs->netBusyNs, which the System Info panel shows as its Network
 * row. Only the outermost timed call on the stack counts. */

static void clientSimNetBusyBegin(ClientSim *cs) {
  if (cs->netBusyDepth++ == 0) {
    cs->netBusyStartNs = SDL_GetTicksNS();
  }
}

static void clientSimNetBusyEnd(ClientSim *cs) {
  if (cs->netBusyDepth > 0 && --cs->netBusyDepth == 0) {
    cs->netBusyNs += SDL_GetTicksNS() - cs->netBusyStartNs;
  }
}

uint64_t clientSimNetGetBusyNs(const ClientSim *cs) {
  return cs != NULL ? cs->netBusyNs : 0;
}

bool clientSimNetIsBusy(const ClientSim *cs) {
  return cs != NULL && cs->netBusyDepth > 0;
}

/* === Per-tick driver === */

void clientSimNetTick(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  /* A transport that steps the server inside its tick spends most of it on
   * the server's simulation, so that tick is not counted as transport
   * time. */
  if (cs->transportTicksServer) {
    cs->transport.tick(cs->transport.ctx);
    return;
  }
  clientSimNetBusyBegin(cs);
  cs->transport.tick(cs->transport.ctx);
  clientSimNetBusyEnd(cs);
}

void clientSimNetSendInput(ClientSim *cs, const InputPacket *pkt) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer drives no tank */
  clientSimNetBusyBegin(cs);
  cs->transport.sendInput(cs->transport.ctx, pkt);
  clientSimNetBusyEnd(cs);
}

void clientSimNetRecordInput(ClientSim *cs, const InputPacket *pkt) {
  if (cs == NULL || !cs->hasTransport) return;
  clientSimNetBusyBegin(cs);
  cs->transport.recordInput(cs->transport.ctx, pkt);
  clientSimNetBusyEnd(cs);
}

bool clientSimNetGetSnapshot(ClientSim *cs, SnapshotHeader *hdr,
                             TankSnapshot *tanks, int maxTanks,
                             ShellSnapshot *shells, int maxShells,
                             TkExplosionSnapshot *tkExpl, int maxTkExpl,
                             BaseSnapshot *bases, int maxBases,
                             PillSnapshot *pills, int maxPills,
                             GameEvent *events, int maxEvents) {
  if (cs == NULL || !cs->hasTransport) return false;
  return cs->transport.getSnapshot(cs->transport.ctx, cs->myPlayerNum, hdr,
                                   tanks, maxTanks, shells, maxShells,
                                   tkExpl, maxTkExpl, bases, maxBases,
                                   pills, maxPills, events, maxEvents);
}

bool clientSimNetSyncSnapshot(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return false;
  SnapshotHeader snapHdr;
  TankSnapshot snapTanks[MAX_TANKS];
  ShellSnapshot snapShells[MAX_SNAPSHOT_SHELLS];
  TkExplosionSnapshot snapTkExplosions[MAX_SNAPSHOT_TK_EXPLOSIONS];
  BaseSnapshot snapBases[MAX_SNAPSHOT_BASES];
  PillSnapshot snapPills[MAX_SNAPSHOT_PILLS];
  GameEvent snapEvents[MAX_SNAPSHOT_EVENTS];
  if (!cs->transport.getSnapshot(cs->transport.ctx, cs->myPlayerNum, &snapHdr,
                                 snapTanks, MAX_TANKS,
                                 snapShells, MAX_SNAPSHOT_SHELLS,
                                 snapTkExplosions, MAX_SNAPSHOT_TK_EXPLOSIONS,
                                 snapBases, MAX_SNAPSHOT_BASES,
                                 snapPills, MAX_SNAPSHOT_PILLS,
                                 snapEvents, MAX_SNAPSHOT_EVENTS)) {
    return false;
  }
  clientSimSyncFromSnapshot(cs, &snapHdr,
                            snapTanks, snapHdr.tankCount,
                            snapShells, snapHdr.shellCount,
                            snapTkExplosions, snapHdr.tkExplosionCount,
                            snapBases, snapHdr.baseCount,
                            snapPills, snapHdr.pillCount,
                            snapEvents, snapHdr.reliableEventCount,
                            cs->myPlayerNum);
  return true;
}

void clientSimNetDrainSnapshots(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (cs->transport.drainSnapshots != NULL) {
    clientSimNetBusyBegin(cs);
    cs->transport.drainSnapshots(cs->transport.ctx);
    clientSimNetBusyEnd(cs);
  }
}

void clientSimRenderPrepare(ClientSim *cs, uint32_t nowMs) {
  int jitterMs = 0;
  InterpRenderDecision d;

  if (cs == NULL) return;

  /* 3.3 — drain the socket so the frame composes from the freshest snapshot
   * (no-op for the local transport).  Must run under the client mutex, which
   * the caller already holds around clientRenderFrame. */
  clientSimNetDrainSnapshots(cs);

  /* 3.2 — advance the adaptive display-delay controller from measured
   * snapshot jitter, then recompute every remote tank's display position by
   * interpolating against the render clock.  Falls back to today's discrete
   * apply when the controller flags the render clock as stressed. */
  clientSimGetTimingStats(cs, NULL, &jitterMs, NULL, NULL);
  d = interpRenderControl(&cs->interpRenderCtl, (float)jitterMs, nowMs);
  clientSnapshotRenderInterp(cs, nowMs, d.extraDelayMs, d.discrete);
  /* An ally view follows the tank where it is drawn this frame, which the
   * interpolation above has only just worked out. */
  clientSimFollowAllyView(cs);
}

/* === State queries === */

ClientConnectState clientSimGetConnectState(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return CLIENT_CONNECT_DISCONNECTED;
  if (!cs->isUdpTransport) return CLIENT_CONNECT_CONNECTED;
  return transportUdpClientGetJoinState((Transport *)&cs->transport);
}

const char *clientSimGetConnectErrorReason(const ClientSim *cs) {
  if (cs == NULL || cs->connectErrorReason[0] == '\0') return NULL;
  return cs->connectErrorReason;
}

langid clientSimGetConnectErrorLangId(const ClientSim *cs) {
  if (cs == NULL || cs->connectErrorReason[0] == '\0') return 0;
  return cs->connectErrorId;
}

void clientSimSetAskRejoin(ClientSim *cs, bool ask) {
  if (cs != NULL) cs->askRejoin = ask;
}

bool clientSimGetAskRejoin(const ClientSim *cs) {
  return cs != NULL && cs->askRejoin;
}

void clientSimSetSignInFirst(ClientSim *cs, bool on) {
  if (cs != NULL) cs->signInFirst = on;
}

bool clientSimGetSignInFirst(const ClientSim *cs) {
  return cs != NULL && cs->signInFirst;
}

void clientSimSetSupporterHint(ClientSim *cs, bool on) {
  if (cs != NULL) cs->supporterHint = on;
}

bool clientSimGetSupporterHint(const ClientSim *cs) {
  return cs != NULL && cs->supporterHint;
}

BYTE clientSimGetServerPlayerNum(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return 0;
  /* The in-process transport learns its slot once, at the join
     (clientSimConnectLocal), and it need not be 0: a scenario can seat its
     bots ahead of the player. */
  if (!cs->isUdpTransport) return cs->myPlayerNum;
  return transportUdpClientGetPlayerNum((Transport *)&cs->transport);
}

const BYTE *clientSimGetServerMapData(const ClientSim *cs, int *outLen) {
  if (outLen) *outLen = 0;
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return NULL;
  return transportUdpClientGetMapData((Transport *)&cs->transport, outLen);
}

uint32_t clientSimGetNewestSnapshotTick(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return transportUdpClientGetNewestSnapshotTick((Transport *)&cs->transport);
}

uint32_t clientSimGetMapInvalidateCount(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return transportUdpClientGetMapInvalidateCount((Transport *)&cs->transport);
}

uint32_t clientSimGetViewTick(const ClientSim *cs) {
  if (cs == NULL) return 0;
  return cs->clientState.prevAppliedServerTick;
}

/* === Send wrappers ===
 * Command helpers build a ClientCommand from their arguments and hand
 * it to clientSimSubmitCommand, which routes through the reliable
 * carrier on UDP or serverSimApplyCommand under the mutex on local. A
 * few bespoke-channel helpers (snapshot input, map list/search, map
 * upload, MapUseLocal, WbnReauth) keep their own UDP-only paths.
 *
 * A tankless spectator connection is read-only: it renders live lobby
 * and game state but must never originate a lobby or gameplay command.
 * Every mutating helper below early-returns when clientSimIsSpectator(cs)
 * is set, so a missed UI guard — or any non-UI caller — still cannot put
 * a viewer command on the wire. Exceptions, by design:
 *   - clientSimNetSendChat: the lobby UI currently disables a spectator's
 *     chat input; the send path is left open for the spectator chat channel.
 *   - the read-only map-browser queries (map list / preview / search):
 *     they fetch data and mutate nothing.
 *   - clientSimNetSendWbnReauth: connection-auth maintenance, not a game
 *     mutation; a viewer with a WBN identity may still need to re-auth. */

void clientSimNetSendChat(ClientSim *cs, BYTE destPlayer, const char *message) {
  if (cs == NULL || !cs->hasTransport) return;
  if (message == NULL || message[0] == '\0') return;
  size_t msgLen = strlen(message);
  if (msgLen > PACKET_MAX_CHAT_MESSAGE) msgLen = PACKET_MAX_CHAT_MESSAGE;
  ClientCommand cmd = { .type = CMD_CHAT };
  cmd.u.chat.destPlayer = destPlayer;
  cmd.u.chat.bodyLen    = (uint16_t)msgLen;
  memcpy(cmd.u.chat.body, message, msgLen);
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendPlayerMute(ClientSim *cs, BYTE targetPlayer, bool muted) {
  if (cs == NULL || !cs->hasTransport) return;
  if (targetPlayer >= MAX_TANKS) return;
  ClientCommand cmd = { .type = CMD_PLAYER_MUTE };
  cmd.u.playerMute.targetPlayer = targetPlayer;
  cmd.u.playerMute.muted        = muted ? 1 : 0;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendPlayerPingMute(ClientSim *cs, BYTE targetPlayer,
                                    bool muted) {
  if (cs == NULL || !cs->hasTransport) return;
  if (targetPlayer >= MAX_TANKS) return;
  ClientCommand cmd = { .type = CMD_PLAYER_PING_MUTE };
  cmd.u.playerPingMute.targetPlayer = targetPlayer;
  cmd.u.playerPingMute.muted        = muted ? 1 : 0;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendPauseSet(ClientSim *cs, uint8_t target, bool paused) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;
  ClientCommand cmd = { .type = CMD_PAUSE_SET };
  cmd.u.pauseSet.target = target;
  cmd.u.pauseSet.paused = paused;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendPlayerPause(ClientSim *cs, bool paused) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;
  ClientCommand cmd = { .type = CMD_PLAYER_PAUSE };
  cmd.u.playerPause.paused = paused;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendVoiceState(ClientSim *cs, bool hasMic, bool selfMuted) {
  if (cs == NULL || !cs->hasTransport) return;
  ClientCommand cmd = { .type = CMD_VOICE_STATE };
  cmd.u.voiceState.hasMic    = hasMic ? 1 : 0;
  cmd.u.voiceState.selfMuted = selfMuted ? 1 : 0;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendNameChange(ClientSim *cs, const char *newName) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  if (newName == NULL || newName[0] == '\0') return;
  ClientCommand cmd = { .type = CMD_NAME_CHANGE };
  size_t nl = strlen(newName);
  if (nl >= PACKET_MAX_PLAYER_NAME) nl = PACKET_MAX_PLAYER_NAME - 1;
  memcpy(cmd.u.nameChange.newName, newName, nl);
  cmd.u.nameChange.newName[nl] = '\0';
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendAllianceRequest(ClientSim *cs, BYTE toPlayer) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_ALLIANCE_REQUEST };
  cmd.u.allianceRequest.toPlayer = toPlayer;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendAllianceAccept(ClientSim *cs, BYTE toPlayer) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_ALLIANCE_ACCEPT };
  cmd.u.allianceAccept.newMember = toPlayer;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendAllianceLeave(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer holds no alliance */
  ClientCommand cmd = { .type = CMD_ALLIANCE_LEAVE };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLockToggle(ClientSim *cs, bool allow) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOCK_TOGGLE };
  cmd.u.lockToggle.allow = allow;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimSubmitCommand(ClientSim *cs, const ClientCommand *cmd) {
  if (cs == NULL || !cs->hasTransport || cmd == NULL) return;
  if (cs->isUdpTransport) {
    clientSimNetBusyBegin(cs);
    transportUdpClientSubmitCommand(&cs->transport, cmd);
    clientSimNetBusyEnd(cs);
    return;
  }
  if (cs->boundServerSim == NULL) return;
  threadsWaitForMutex();
  (void)serverSimApplyCommand(cs->boundServerSim,
                              clientSimGetMyPlayerNum(cs), cmd);
  threadsReleaseMutex();
}

void clientSimNetSendTeamSet(ClientSim *cs, BYTE slot, BYTE teamNumber) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_TEAM_SET };
  cmd.u.teamSet.slot = slot;
  cmd.u.teamSet.team = teamNumber;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyClaimStart(ClientSim *cs, BYTE targetSlot,
                                     BYTE startIdx) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_CLAIM_START };
  cmd.u.lobbyClaimStart.targetSlot = targetSlot;
  cmd.u.lobbyClaimStart.startIdx   = startIdx;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendReady(ClientSim *cs, bool ready) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer holds no slot to ready */
  ClientCommand cmd = { .type = CMD_READY };
  cmd.u.ready.ready = ready;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendAddBot(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_ADD_BOT };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendAddBotConfigured(ClientSim *cs, BYTE teamNumber,
                                      uint8_t brainIdx,
                                      const char *botName) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  /* brainIdx accepted for API symmetry; the server applies the default
   * brain on add. Use clientSimNetSendLobbySetBotBrain to change it. */
  (void)brainIdx;
  ClientCommand cmd = { .type = CMD_LOBBY_ADD_BOT };
  cmd.u.lobbyAddBot.teamNumber = teamNumber;
  if (botName != NULL && botName[0] != '\0') {
    size_t nl = strlen(botName);
    if (nl >= sizeof(cmd.u.lobbyAddBot.name)) return;
    cmd.u.lobbyAddBot.nameLen = (uint8_t)nl;
    memcpy(cmd.u.lobbyAddBot.name, botName, nl);
  }
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendRemoveBot(ClientSim *cs, BYTE playerNum) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_REMOVE_BOT };
  cmd.u.lobbyRemoveBot.slot = playerNum;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyBotConfig(ClientSim *cs, BYTE slot,
                                    uint8_t mode,
                                    uint8_t difficulty,
                                    uint8_t personality,
                                    const char *name) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_BOT_CONFIG };
  cmd.u.lobbyBotConfig.slot        = slot;
  cmd.u.lobbyBotConfig.mode        = mode;
  cmd.u.lobbyBotConfig.difficulty  = difficulty;
  cmd.u.lobbyBotConfig.personality = personality;
  if (name != NULL && name[0] != '\0') {
    size_t nl = strlen(name);
    if (nl > 31) return;  /* matches wire-side nameLen<=31 guard */
    cmd.u.lobbyBotConfig.nameLen = (uint8_t)nl;
    memcpy(cmd.u.lobbyBotConfig.name, name, nl);
  }
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbySetBotBrain(ClientSim *cs, BYTE slot,
                                      uint8_t brainIdx) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_SET_BOT_BRAIN };
  cmd.u.lobbySetBotBrain.slot     = slot;
  cmd.u.lobbySetBotBrain.brainIdx = brainIdx;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbySetMap(ClientSim *cs, const char *mapRelPath) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  if (mapRelPath == NULL) return;
  size_t pl = strlen(mapRelPath);
  if (pl == 0 || pl > 255) return;
  ClientCommand cmd = { .type = CMD_LOBBY_SET_MAP };
  cmd.u.lobbySetMap.relPathLen = (uint8_t)pl;
  memcpy(cmd.u.lobbySetMap.relPath, mapRelPath, pl);
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendSetScriptList(ClientSim *cs,
                                   const char *const *files, int count) {
  int i;
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  if (count < 0 || count > CMD_SCRIPT_LIST_MAX) return;
  if (count > 0 && files == NULL) return;
  /* Nothing here asks the server anything: the command carries the whole
     list, and every name in it is checked against the scenarios directory in
     the dispatcher, which is the only side that can. What this does refuse is
     what would not survive the trip: a name longer than the field, which
     would arrive cut and name a different file. An empty list is a message
     and not a mistake — it is how a host clears the list — so count 0 goes
     out where a caller's mistake would return. */
  ClientCommand cmd = { .type = CMD_SET_SCRIPT_LIST };
  cmd.u.setScriptList.count = (uint8_t)count;
  for (i = 0; i < count; i++) {
    size_t fl;
    if (files[i] == NULL) return;
    fl = strlen(files[i]);
    if (fl == 0 || fl >= CMD_SCRIPT_LIST_FILE_LEN) return;
    memcpy(cmd.u.setScriptList.files[i], files[i], fl + 1);
  }
  /* A list too long for one command datagram is refused too. Every name can
     fit its field and ten of them still pass COMMAND_MAX_SEND_BYTES, and the
     encoder refuses such a list. Queued, it would sit at the head of the
     command queue unsent and hold every later command behind it, so it is
     run through the same encoder the queue drain uses and dropped here. */
  {
    uint8_t wire[COMMAND_MAX_WIRE_BYTES];
    size_t  wireLen = 0;
    if (!commandCodecEncode(&cmd, wire, sizeof(wire), &wireLen)) return;
  }
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendSetScriptSetting(ClientSim *cs, const char *file,
                                      const char *id, int32_t value) {
  size_t fl;
  size_t il;
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  /* An older server cannot decode the command, and one it cannot decode
     stalls this client's whole command stream behind it. */
  if (!clientSimLobbyScriptSettingsSupported(cs)) return;
  if (file == NULL || id == NULL) return;
  fl = strlen(file);
  il = strlen(id);
  if (fl == 0 || fl >= CMD_SCRIPT_LIST_FILE_LEN) return;
  if (il == 0 || il >= CMD_SCRIPT_SETTING_ID_LEN) return;
  ClientCommand cmd = { .type = CMD_SET_SCRIPT_SETTING };
  memcpy(cmd.u.setScriptSetting.file, file, fl + 1);
  memcpy(cmd.u.setScriptSetting.id, id, il + 1);
  cmd.u.setScriptSetting.value = value;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyPreviewCancel(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_PREVIEW_CANCEL };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyReloadScenario(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_RELOAD_SCENARIO };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyPreviewCommit(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_PREVIEW_COMMIT };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyPreviewRandom(ClientSim *cs, const char *seedStr) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  if (seedStr == NULL) return;
  size_t sl = strlen(seedStr);
  if (sl == 0 || sl > 63) return;
  ClientCommand cmd = { .type = CMD_LOBBY_PREVIEW_RANDOM };
  cmd.u.lobbyPreviewRandom.seedLen = (uint8_t)sl;
  memcpy(cmd.u.lobbyPreviewRandom.seed, seedStr, sl);
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyMapListRequest(ClientSim *cs,
                                         const char *relPath) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientSendLobbyMapListRequest(&cs->transport, relPath);
}

void clientSimNetSendLobbyScenarioListRequest(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientSendLobbyScenarioListRequest(&cs->transport);
}

void clientSimNetSendLobbyMapPreviewRequest(ClientSim *cs,
                                            const char *relPath) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientSendLobbyMapPreviewRequest(&cs->transport, relPath);
}

void clientSimNetSendLobbyMapSearchRequest(ClientSim *cs,
                                           const char *relPath,
                                           const char *query) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientSendLobbyMapSearchRequest(&cs->transport,
                                              relPath, query);
}

bool clientSimNetSendLobbyMapUpload(ClientSim *cs, const char *localFilePath) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  if (clientSimIsSpectator(cs)) return false;  /* viewer is read-only */
  return transportUdpClientStartLobbyMapUploadFromPath(&cs->transport,
                                                       localFilePath);
}

bool clientSimNetSendLobbyMapUploadBytes(ClientSim *cs,
                                         const uint8_t *buf, size_t len,
                                         const char *mapName) {
  if (cs == NULL || !cs->hasTransport) return false;
  if (clientSimIsSpectator(cs)) return false;  /* viewer is read-only */
  if (cs->isUdpTransport) {
    return transportUdpClientStartLobbyMapUploadFromBytes(&cs->transport,
                                                          buf, len, mapName);
  }
  /* Local transport: SP-host has no chunked upload — the bytes are
   * already in process, so install them straight onto the sim as a
   * lobby preview. Mirrors the wire-side UPLOAD_DONE tail in
   * transport_udp_server.c (reload + publish settings; the multi-
   * client MAP_CHANGE broadcast is wire-only). */
  if (cs->boundServerSim == NULL) return false;
  bool ok = false;
  threadsWaitForMutex();
  do {
    ServerSim *sim = cs->boundServerSim;
    if (!serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby) break;
    if (buf == NULL || len == 0 || len > (size_t)INT_MAX) break;
    if (!serverSimReloadCompressedInMemory(sim, buf, (int)len, mapName)) break;
    ok = true;
  } while (0);
  threadsReleaseMutex();
  return ok;
}

bool clientSimNetSendLobbyScriptUpload(ClientSim *cs, const char *localFilePath) {
  /* UDP only: an in-process host has the file already and never sends. */
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  if (clientSimIsSpectator(cs)) return false;  /* viewer is read-only */
  return transportUdpClientStartLobbyScriptUpload(&cs->transport,
                                                  localFilePath);
}

uint8_t clientSimGetLobbyMapUploadProgressPercent(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return transportUdpClientGetLobbyMapUploadProgressPercent(
      (Transport *)&cs->transport);
}

bool clientSimNetLobbyMapChangeBusy(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  return transportUdpClientMapChangeBusy((Transport *)&cs->transport);
}

/* === The WinBolo.net server key === */

bool clientSimGetWbnServerKey(const ClientSim *cs, char *out, size_t outSize) {
  if (out == NULL || outSize == 0) return false;
  out[0] = '\0';
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  return transportUdpClientGetWbnServerKey((Transport *)&cs->transport, out,
                                           outSize);
}

/* === Last completed round's replay log === */

int clientSimGetRoundLogState(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) {
    return CLIENT_ROUND_LOG_IDLE;
  }
  return transportUdpClientGetRoundLogState((Transport *)&cs->transport);
}

uint8_t clientSimGetRoundLogPercent(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return transportUdpClientGetRoundLogPercent((Transport *)&cs->transport);
}

bool clientSimNetSendRoundLogRequest(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  return transportUdpClientSendRoundLogRequest(&cs->transport);
}

uint8_t *clientSimTakeRoundLog(ClientSim *cs, size_t *outLen) {
  if (outLen != NULL) *outLen = 0;
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return NULL;
  return transportUdpClientTakeRoundLog(&cs->transport, outLen);
}

/* === A copy of one of the server's scripts === */

/* client_net.h states the status values as plain numbers, because the client
 * frontends cannot see bulk_transfer.h. This translation unit sees both, so a
 * wire value that moves without its public name fails to compile here. */
BOLO_STATIC_ASSERT(CLIENT_SCRIPT_FETCH_STATUS_FOUND == BULK_SCRIPT_FOUND,
                   script_fetch_status_found_drift);
BOLO_STATIC_ASSERT(CLIENT_SCRIPT_FETCH_STATUS_NOT_FOUND == BULK_SCRIPT_NOT_FOUND,
                   script_fetch_status_not_found_drift);
BOLO_STATIC_ASSERT(CLIENT_SCRIPT_FETCH_STATUS_DISABLED == BULK_SCRIPT_DISABLED,
                   script_fetch_status_disabled_drift);
BOLO_STATIC_ASSERT(CLIENT_SCRIPT_FETCH_STATUS_TOO_LARGE == BULK_SCRIPT_TOO_LARGE,
                   script_fetch_status_too_large_drift);
BOLO_STATIC_ASSERT(CLIENT_SCRIPT_FETCH_STATUS_BUSY == BULK_SCRIPT_BUSY,
                   script_fetch_status_busy_drift);

bool clientSimNetSendLobbyScriptFetch(ClientSim *cs, const char *file) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  return transportUdpClientSendScriptFetch(&cs->transport, file);
}

int clientSimGetScriptFetchState(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) {
    return CLIENT_SCRIPT_FETCH_IDLE;
  }
  return transportUdpClientGetScriptFetchState((Transport *)&cs->transport);
}

uint8_t clientSimGetScriptFetchPercent(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return transportUdpClientGetScriptFetchPercent((Transport *)&cs->transport);
}

int clientSimGetScriptFetchStatus(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) {
    return CLIENT_SCRIPT_FETCH_NO_ANSWER;
  }
  return transportUdpClientGetScriptFetchStatus((Transport *)&cs->transport);
}

bool clientSimTakeScriptFetch(ClientSim *cs, uint8_t **outBytes,
                              size_t *outLen, char *nameOut, size_t nameCap) {
  if (outBytes != NULL) *outBytes = NULL;
  if (outLen != NULL) *outLen = 0;
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return false;
  return transportUdpClientTakeScriptFetch(&cs->transport, outBytes, outLen,
                                           nameOut, nameCap);
}

void clientSimClearScriptFetch(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientClearScriptFetch(&cs->transport);
}

void clientSimNetSendLobbyMapUseLocal(ClientSim *cs,
                                      uint32_t totalLen,
                                      const char *name,
                                      const char *relPath,
                                      const char md5Hex[32]) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  transportUdpClientSendLobbyMapUseLocal(&cs->transport, totalLen, name,
                                          relPath, md5Hex);
}

void clientSimNetSendLobbyTeamMeta(ClientSim *cs, BYTE teamId,
                                   uint8_t color, uint8_t namingPool,
                                   uint8_t startSide,
                                   const char *name) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_TEAM_META };
  cmd.u.lobbyTeamMeta.teamId     = teamId;
  cmd.u.lobbyTeamMeta.color      = color;
  cmd.u.lobbyTeamMeta.namingPool = namingPool;
  cmd.u.lobbyTeamMeta.startSide  = startSide;
  if (name != NULL) {
    size_t nl = strlen(name);
    if (nl > LOBBY_TEAM_NAME_LEN - 1) return;
    cmd.u.lobbyTeamMeta.nameLen = (uint8_t)nl;
    memcpy(cmd.u.lobbyTeamMeta.name, name, nl);
  }
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyTeamClear(ClientSim *cs, BYTE teamId) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_TEAM_CLEAR };
  cmd.u.lobbyTeamClear.teamId = teamId;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbySetting(ClientSim *cs, uint8_t settingType,
                                  const uint8_t *value, uint8_t valueLen) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  if (valueLen > 32) return;
  ClientCommand cmd = { .type = CMD_LOBBY_SETTING };
  cmd.u.lobbySetting.settingType = settingType;
  cmd.u.lobbySetting.valueLen    = valueLen;
  if (valueLen > 0 && value != NULL) {
    memcpy(cmd.u.lobbySetting.value, value, valueLen);
  }
  clientSimSubmitCommand(cs, &cmd);
}

uint8_t clientNetFixMaskGet(void) {
  return g_netFixMask;
}

void clientNetFixMaskSet(uint8_t mask) {
  g_netFixMask = (uint8_t)(mask & NETFIX_ALL);
}

void clientSimNetSendLobbySetPassword(ClientSim *cs, const char *pw) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_SET_PASSWORD };
  if (pw != NULL && pw[0] != '\0') {
    size_t pl = strlen(pw);
    if (pl >= sizeof(cmd.u.lobbySetPassword.password)) return;
    cmd.u.lobbySetPassword.pwLen = (uint8_t)pl;
    memcpy(cmd.u.lobbySetPassword.password, pw, pl);
  }
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyOpenHost(ClientSim *cs, bool openHost) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_OPEN_HOST };
  cmd.u.lobbyOpenHost.openHost = openHost;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyKick(ClientSim *cs, uint8_t slot) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_KICK };
  cmd.u.lobbyKick.slot = slot;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendLobbyTransferHost(ClientSim *cs, uint8_t slot) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_LOBBY_TRANSFER_HOST };
  cmd.u.lobbyTransferHost.slot = slot;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendMapSkipVote(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_MAP_SKIP_VOTE };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendGameVoteToggle(ClientSim *cs,
                                    uint8_t kind, uint8_t toggleMode) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_GAME_VOTE_TOGGLE };
  cmd.u.gameVoteToggle.kind       = kind;
  cmd.u.gameVoteToggle.toggleMode = toggleMode;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendBalanceRequest(ClientSim *cs, BYTE teamSize,
                                    bool includeBots) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_BALANCE_REQUEST };
  cmd.u.balanceRequest.teamSize    = teamSize;
  cmd.u.balanceRequest.includeBots = includeBots;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendBalanceApply(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_BALANCE_APPLY };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendBalanceDismiss(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_BALANCE_DISMISS };
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendWbnReauth(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport) return;
  if (cs->isUdpTransport) {
    transportUdpClientSendWbnReauth(&cs->transport);
    return;
  }
  if (cs->boundServerSim == NULL) return;
  ClientCommand cmd = { .type = CMD_WBN_REAUTH };  /* token left zeroed */
  threadsWaitForMutex();
  (void)serverSimApplyCommand(cs->boundServerSim,
                              clientSimGetMyPlayerNum(cs), &cmd);
  threadsReleaseMutex();
}

void clientSimNetSendRatingPosted(ClientSim *cs, const char *key32) {
  if (cs == NULL || !cs->hasTransport) return;
  if (key32 == NULL || key32[0] == '\0') return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_RATING_POSTED };
  SDL_strlcpy(cmd.u.ratingPosted.key, key32, sizeof(cmd.u.ratingPosted.key));
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendViewState(ClientSim *cs, uint8_t kind, uint8_t target) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_VIEW_STATE };
  cmd.u.viewState.kind   = kind;
  cmd.u.viewState.target = target;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendViewCycle(ClientSim *cs, uint8_t kind, uint8_t direction,
                               uint8_t from) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  ClientCommand cmd = { .type = CMD_VIEW_CYCLE };
  cmd.u.viewCycle.kind      = kind;
  cmd.u.viewCycle.direction = direction;
  cmd.u.viewCycle.from      = from;
  clientSimSubmitCommand(cs, &cmd);
}

void clientSimNetSendPing(ClientSim *cs, uint8_t kind,
                          uint16_t worldX, uint16_t worldY) {
  if (cs == NULL || !cs->hasTransport) return;
  if (clientSimIsSpectator(cs)) return;  /* viewer is read-only */
  if (kind >= PING_KIND_COUNT) return;
  ClientCommand cmd = { .type = CMD_PING };
  cmd.u.ping.kind   = kind;
  cmd.u.ping.worldX = worldX;
  cmd.u.ping.worldY = worldY;
  clientSimSubmitCommand(cs, &cmd);
}

/* === Voice === */

void clientSimNetSendVoice(ClientSim *cs, const uint8_t *opus, int opusLen,
                           uint8_t flags) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  clientSimNetBusyBegin(cs);
  transportUdpClientSendVoice(&cs->transport, opus, opusLen, flags);
  clientSimNetBusyEnd(cs);
}

int clientSimNetReceiveVoice(ClientSim *cs, uint8_t *fromPlayer, uint8_t *seq,
                             uint8_t *flags, uint8_t *out, int outCap) {
  int len;
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  clientSimNetBusyBegin(cs);
  len = transportUdpClientReceiveVoice(&cs->transport, fromPlayer, seq,
                                       flags, out, outCap);
  clientSimNetBusyEnd(cs);
  return len;
}

bool clientSimNetHasVoiceTransport(const ClientSim *cs) {
  return cs != NULL && cs->hasTransport && cs->isUdpTransport;
}

void clientSimNetGetVoiceChannelStats(ClientSim *cs, uint32_t *outSent,
                                      uint32_t *outRingDropped,
                                      uint32_t *outBudgetSkipped) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) {
    if (outSent != NULL) *outSent = 0;
    if (outRingDropped != NULL) *outRingDropped = 0;
    if (outBudgetSkipped != NULL) *outBudgetSkipped = 0;
    return;
  }
  transportUdpClientGetVoiceChannelStats(&cs->transport, outSent,
                                         outRingDropped, outBudgetSkipped);
}

/* === Net stats === */

uint16_t clientSimGetNetPing(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return transportUdpClientGetPing((Transport *)&cs->transport);
}

void clientSimGetUdpNetStats(ClientSim *cs, int *ppsRecv, int *ppsSent,
                             int *bpsRecv, int *bpsSent, int *numErrors,
                             int *snapshotsRecv, int *snapshotsLost,
                             int *snapshotsLostTotal) {
  if (ppsRecv) *ppsRecv = 0;
  if (ppsSent) *ppsSent = 0;
  if (bpsRecv) *bpsRecv = 0;
  if (bpsSent) *bpsSent = 0;
  if (numErrors) *numErrors = 0;
  if (snapshotsRecv) *snapshotsRecv = 0;
  if (snapshotsLost) *snapshotsLost = 0;
  if (snapshotsLostTotal) *snapshotsLostTotal = 0;
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientGetNetStats(&cs->transport, ppsRecv, ppsSent,
                                bpsRecv, bpsSent, numErrors,
                                snapshotsRecv, snapshotsLost,
                                snapshotsLostTotal);
}

int clientSimGetMapResyncCount(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return 0;
  return (int)transportUdpClientGetMapResyncCount(&cs->transport);
}

void clientSimNetReportMapChecksum(ClientSim *cs, bool matched) {
  if (cs == NULL || !cs->hasTransport) return;
  if (!cs->isUdpTransport) {
    /* The server is in this process, so there is nothing to download:
     * copy the squares that differ. Only single player's frame queue does
     * this — see transportLocalRepairMap. */
    if (!matched && transportLocalRepairMap(&cs->transport, &cs->sim) > 0) {
      clientSimRecalc(cs);
    }
    return;
  }
  transportUdpClientReportMapChecksum(&cs->transport, matched);
}

void clientSimGetReconcileStats(ClientSim *cs, int *countPerSec,
                                float *avgErrPx, float *maxErrPx,
                                float *renderOffsetPx) {
  if (countPerSec) *countPerSec = 0;
  if (avgErrPx) *avgErrPx = 0.0f;
  if (maxErrPx) *maxErrPx = 0.0f;
  if (renderOffsetPx) *renderOffsetPx = 0.0f;
  if (cs == NULL) return;
  if (countPerSec) *countPerSec = cs->reconCountLastSec;
  if (avgErrPx) *avgErrPx = cs->reconErrAvgPxLast;
  if (maxErrPx) *maxErrPx = cs->reconErrMaxPxLast;
  if (renderOffsetPx) {
    *renderOffsetPx =
        sqrtf(cs->errX * cs->errX + cs->errY * cs->errY) / 16.0f;
  }
}

uint32_t clientSimGetPredictionCorrections(ClientSim *cs,
                                           WORLD *predX, WORLD *predY,
                                           WORLD *postX, WORLD *postY) {
  if (predX) *predX = 0;
  if (predY) *predY = 0;
  if (postX) *postX = 0;
  if (postY) *postY = 0;
  if (cs == NULL) return 0;
  if (predX) *predX = cs->predCorrPredX;
  if (predY) *predY = cs->predCorrPredY;
  if (postX) *postX = cs->predCorrPostX;
  if (postY) *postY = cs->predCorrPostY;
  return cs->predCorrCount;
}

void clientSimGetTimingStats(ClientSim *cs, int *clockOffsetTicks,
                             int *jitterMs, int *rttMs,
                             int *pipelineDepthTicks) {
  if (clockOffsetTicks) *clockOffsetTicks = 0;
  if (jitterMs) *jitterMs = 0;
  if (rttMs) *rttMs = 0;
  if (pipelineDepthTicks) *pipelineDepthTicks = 0;
  if (cs == NULL || !cs->hasTransport || !cs->isUdpTransport) return;
  transportUdpClientGetTimingStats(&cs->transport, clockOffsetTicks, jitterMs,
                                   rttMs, pipelineDepthTicks);
}

/* === Local-transport tuning === */

void clientSimNetSetLocalDelay(ClientSim *cs, uint16_t delay_ms) {
  if (cs == NULL || !cs->hasTransport || cs->isUdpTransport) return;
  transportLocalSetDelay(&cs->transport, delay_ms);
}

uint16_t clientSimNetGetLocalDelay(const ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || cs->isUdpTransport) return 0;
  return transportLocalGetDelay((Transport *)&cs->transport);
}

void clientSimNetSetLocalFrameQueue(ClientSim *cs, bool on) {
  if (cs == NULL || !cs->hasTransport || cs->isUdpTransport ||
      cs->transportTicksServer) {
    return;
  }
  transportLocalSetFrameQueue(&cs->transport, on);
}

void clientSimNetCaptureLocalFrame(ClientSim *cs) {
  if (cs == NULL || !cs->hasTransport || cs->isUdpTransport) return;
  transportLocalCaptureFrame(&cs->transport);
}
