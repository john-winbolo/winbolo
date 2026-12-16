/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * server_stubs_wasm.c — wasm-only stubs for server-frontend symbols
 *
 * server_sim.c and the shared lobby dialog are linked into the wasm
 * client but reference symbols that only exist in the real server
 * frontend (servermain.c) or in libplum-backed code paths that the
 * wasm build never exercises:
 *
 *   - isLogging / dontSendLog / makeLogFileName: server-side game log
 *     writing. The wasm client never hosts a server log, so the
 *     globals stay FALSE and logStart() is fed an empty filename so
 *     it fails cleanly.
 *
 *   - transportUdpServerSetRoundLogSource / serverLifecycleSetRoundLogHooks:
 *     server_dedicated_log.c, linked to record practice rounds, hands its
 *     round-log source and stash/flush hooks to the UDP server and the
 *     dedicated server's lifecycle, neither of which this build has.
 *
 *   - serverInstanceGetPortmapInfo / TriggerManualProbe /
 *     GetManualProbeState / IsNatPunchActive: NAT/UPnP probe state owned
 *     by the server-instance lifecycle. The wasm client never hosts a
 *     server, so report idle/empty/inactive state.
 *
 *   - serverInstanceStartup / Tick / Shutdown: the real bodies live in
 *     server_lifecycle.c (server_static), which the wasm client doesn't
 *     link. Single-player passes acceptRemoteClients=false, so the only
 *     live work startup does is serverSimApplyInstanceConfig; the
 *     transport / WBN / NAT branches are dead. Mirrors the iOS / Android
 *     / BrainTest local-only lifecycle stubs. The tick runs the lobby and
 *     round sequence a local game needs (serverSimLocalTick in
 *     server_sim_lifecycle_local.c) for the practice game, whose server
 *     the page ticks.
 */

#include <stddef.h>
#include <string.h>
#include "global.h"
#include "server_sim.h"
#include "server_sim_lifecycle.h"  /* serverSimApplyInstanceConfig,
                                    * serverSimLocalTick */
#include "server_lifecycle.h"
#include "server_dedicated_log.h"
#include "transport_udp.h"         /* RoundLogSource */

bool isLogging = FALSE;
bool dontSendLog = TRUE;

void makeLogFileName(char *outFileName, const char *mapName) {
  (void)mapName;
  if (outFileName) outFileName[0] = '\0';
}

/* No UDP server here to answer a client's round-log request. */
void transportUdpServerSetRoundLogSource(const RoundLogSource *src) {
  (void)src;
}

/* No map rotation or empty reset here, the two lifecycle paths that stash a
 * round the game-over event did not. */
void serverLifecycleSetRoundLogHooks(void (*stash)(void),
                                     void (*flush)(void)) {
  (void)stash;
  (void)flush;
}

void serverInstanceGetPortmapInfo(ServerPortmapInfo *out) {
  if (out) memset(out, 0, sizeof(*out));
}

void serverInstanceTriggerManualProbe(void) {
}

ManualProbeState serverInstanceGetManualProbeState(void) {
  return MANUAL_PROBE_IDLE;
}

bool serverInstanceIsNatPunchActive(void) {
  return FALSE;
}

bool serverInstanceStartup(ServerSim *sim, const ServerInstanceConfig *cfg) {
  if (sim == NULL || cfg == NULL) return FALSE;
  serverSimApplyInstanceConfig(sim, cfg);
  return TRUE;
}

/* Ticks run, counted at the top of each call the way the UDP server counts
 * its receive passes. The lobby-slot heartbeat reads it. */
static uint32_t s_localTickCount = 0;

/* The browser client's local server tick: the lobby and round sequence the
 * dedicated server's serverInstanceTick runs (serverSimLocalTick, shared so
 * the two cannot drift), without the network server around it (no UDP, no
 * WinBolo.net, no tracker or NAT, no brain-record sessions, so no hooks)
 * and without the dedicated server's options (map rotation, -mapdir,
 * auto-close, empty reset). main_wasm.c calls it once per 20 ms tick for a
 * game whose local transport does not tick the server itself. The web's
 * threads are single-threaded no-ops, so there is no lock to take. */
void serverInstanceTick(ServerSim *sim) {
  if (sim == NULL) return;
  s_localTickCount++;
  serverSimLocalTick(sim, s_localTickCount, NULL, NULL);
}

void serverInstanceShutdown(ServerSim *sim) { (void)sim; }
void serverInstanceReportClosingRound(ServerSim *sim) { (void)sim; }
