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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#ifdef _WIN32
/* WIN32_LEAN_AND_MEAN keeps windows.h from pulling the legacy winsock.h, which
 * would clash with the winsock2.h the transport headers below include. We only
 * need fileapi.h (GetDiskFreeSpaceEx) for the recording disk-space guard. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/statvfs.h>
#endif

#include "global.h"
#include "control_event.h"
#include "gametype.h"
#include "nat_portmap.h"
#include "transport_udp.h"
#include "mdns_advertise.h"
#include "bot_manager.h"
#include "players.h"          /* playersIsInUse, playersGetPlayerName */
#include "brain_record.h"
#include "brain_record_slice.h" /* the player jsonl slice at close */
#include "brain_lua_glue.h"   /* brainCoreReleaseLogFiles — before a block rename */
#include "../winbolonet/winbolonet_core.h"
#include "../common/mp_diag_log.h"
#include "../common/wb_log.h"
#include "../winbolonet/winbolonet_server.h"
#include "../winbolonet/winbolonetthread.h"
#include "threads.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"
#include "server_lifecycle.h"
#include "spectator_ring.h"
#include "log_internal.h"   /* logSetSpectatorRing */
#include "log.h"            /* logSetStopHook — the round-end overrun record */
#include "slow_tick_record.h" /* the log_SlowTick record of a slow frame */

/* Round-end log hooks installed by WinBoloDS via
 * serverLifecycleSetRoundLogHooks. NULL on every other binary that
 * links server_static, so the lifecycle's stash/flush calls become
 * no-ops there. */
static void (*s_roundLogStash)(void) = NULL;
static void (*s_roundLogFlush)(void) = NULL;

void serverLifecycleSetRoundLogHooks(void (*stash)(void),
                                     void (*flush)(void)) {
  s_roundLogStash = stash;
  s_roundLogFlush = flush;
  /* The round log that hands its hooks over here gets the round-end overrun
     record from logStop. The hook guards itself, so it stays installed. */
  logSetStopHook(serverLifecycleLogRoundEndOverrunStats);
}

static void roundLogStash(void) {
  if (s_roundLogStash != NULL) s_roundLogStash();
}

static void roundLogFlush(void) {
  if (s_roundLogFlush != NULL) s_roundLogFlush();
}

/*********************************************************
*NAME:          serverLifecycleRegisterTail
*PURPOSE:
* The work that follows a successful server/register, on the
* tick: close the rotation window, push the lobby change
* that was held dirty while it was open, hand every
* WBN-participating client the new key, and tell the new
* session about the lock the old one was told about.
*
* Run from the register's result handler for a queued
* register, and straight after the call for a synchronous
* one.
*********************************************************/
static void serverLifecycleRegisterTail(ServerSim *sim) {
  /* First: everything below reads the key through the window. */
  sim->wbnSessionRotating = FALSE;
  serverSimWbnLobbyTick(sim);
  transportUdpServerBroadcastWbnRekey(sim);
  /* The new session knows nothing about the lock the old one was told
   * about. An idempotent state push, and it carries no player key. */
  winboloNetSendLock(transportUdpServerGetLock());
}

/*********************************************************
*NAME:          serverLifecycleQueueRotation
*PURPOSE:
* Queues one WinBolo.net session rotation for the worker:
* server/quit for the round that ended, the round-log
* upload, then server/register for the next round, in that
* order, which is the order the tracker needs. The three
* sites that end a round call this; none of them sends
* anything on the tick.
*
* Only one register may be outstanding. If the last one has
* not answered yet, nothing is queued and the rotation is
* marked deferred: serverLifecycleWbnResult runs it when that
* result lands, so the quit names the session the result
* installs rather than the one before it, and the upload sits
* between that quit and the next register. The stash the
* caller made stays pending until then.
*
* With WinBolo.net off, the upload flush still runs (it is a
* no-op with nothing pending) and the window closes here,
* since no result is coming.
*
* When the worker refuses the quit it is not running at all
* (winbolonetThreadCreate failed at boot, and nothing
* recreates it), so the register behind it would be refused
* too and the round would end with no quit, no upload and no
* register - the finished session listed on WinBolo.net for
* good. The three then go out on this thread instead, in the
* same order. That is the blocking round transition this
* server otherwise never does, and it is the lesser cost:
* with no worker there is no later moment to send them.
*********************************************************/
static void serverLifecycleQueueRotation(ServerSim *sim) {
  uint32_t registerJob = 0;

  if (winbolonetIsRunning() && sim->wbnRegisterJob != 0) {
    sim->wbnRotateDeferred = TRUE;
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "WinBolo.net rotation deferred: register job %u is still "
                "outstanding", (unsigned)sim->wbnRegisterJob);
    return;
  }

  if (!winbolonetIsRunning()) {
    /* Nothing to rotate. The flush is a no-op with nothing pending, and
     * with WinBolo.net off it goes nowhere in any case. */
    roundLogFlush();
    sim->wbnRegisterJob = 0;
    sim->wbnSessionRotating = FALSE;
    return;
  }

  if (winbolonetQueueEndSession() != TRUE) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "WinBolo.net worker refused the session quit; sending the "
                "round transition on this thread");
    /* The quit first, so the upload that follows is accepted: WinBolo.net
     * refuses a round log for a session that is still live. The flush hook
     * is the queued one, and its own enqueue is refused the same way, so it
     * posts the log from here as well. */
    winbolonetEndSession(/*drainMaxMs*/ 0);
    roundLogFlush();
    serverSimRefreshWbnLobbyInfo(sim);
    sim->wbnRegisterJob = 0;
    if (winbolonetBeginSession(
          sim->mapName, sim->serverPort,
          (BYTE)gameTypeGet(&sim->sim.game),
          (BYTE)sim->botAiType,
          (BYTE)sim->sim.hiddenMines,
          sim->hasPassword,
          basesGetNumActive(&sim->sim.bs),
          pillsGetNumActive(&sim->sim.pb),
          serverSimGetNumNeutralBases(sim),
          serverSimGetNumNeutralPills(sim),
          serverSimGetNumPlayers(sim)) == TRUE) {
      /* The new session and its bearer are in place and nothing quits it
       * straight away, so WinBolo.net can record its address of each
       * family. The two posts are queued after the tail's own posts: the
       * worker sends one post at a time, and an announce to a family with
       * a dead route waits out its connect time, which must not hold the
       * lobby update and the rekey behind it. If the worker is down the
       * two posts are refused, as the rotation was. */
      serverLifecycleRegisterTail(sim);
      winbolonetServerAnnounce();
    } else {
      /* winbolonetBeginSession has switched WinBolo.net off and cleared the
       * bearer, as a failed queued register does. Close the window anyway. */
      sim->wbnSessionRotating = FALSE;
    }
    return;
  }

  roundLogFlush();
  serverSimRefreshWbnLobbyInfo(sim);
  registerJob = winbolonetQueueBeginSession(
    sim->mapName, sim->serverPort,
    (BYTE)gameTypeGet(&sim->sim.game),
    (BYTE)sim->botAiType,
    (BYTE)sim->sim.hiddenMines,
    sim->hasPassword,
    basesGetNumActive(&sim->sim.bs),
    pillsGetNumActive(&sim->sim.pb),
    serverSimGetNumNeutralBases(sim),
    serverSimGetNumNeutralPills(sim),
    serverSimGetNumPlayers(sim));
  sim->wbnRegisterJob = registerJob;
  if (registerJob == 0) {
    sim->wbnSessionRotating = FALSE;
  }
}

/*********************************************************
*NAME:          serverLifecycleWbnResult
*PURPOSE:
* Handles one WinBolo.net job result, on the tick thread,
* out of winbolonetThreadDrainResults. Two kinds have a
* result: the round transition's server/register, handled
* below, and a re-authenticating client's client/verify,
* which the server transport places by job id.
*
* The register tail here is what the tick used to run
* straight after winbolonetBeginSession returned. It waits
* for the register because all of it depends on the new
* session key: the held lobby_update would name the finished
* round, and the rekey would hand clients a key that is about
* to be replaced.
*********************************************************/
static void serverLifecycleWbnResult(uint32_t id, uint8_t kind, int status,
                                     const char *response, void *ctx) {
  ServerSim *sim = (ServerSim *)ctx;

  if (sim == NULL) {
    return;
  }

  if (kind == WBN_JOB_VERIFY) {
    udpServerApplyReauthResult(sim, id, status, response);
    return;
  }

  if (kind != WBN_JOB_REGISTER) {
    return;
  }

  if (sim->wbnRegisterJob != 0 && id != sim->wbnRegisterJob) {
    /* Not the register this server is waiting on. Only one is ever out,
     * so this is a result from before a restart of the transport; the key
     * it carries is not the one the next rotation quits. */
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "WinBolo.net register result %u ignored: waiting on %u",
                (unsigned)id, (unsigned)sim->wbnRegisterJob);
    return;
  }
  sim->wbnRegisterJob = 0;

  if (winbolonetApplyRegisterResult(status, response) == TRUE) {
    if (sim->wbnRotateDeferred) {
      /* A round ended while this register was out. Its session is the one
       * just installed, so quit it now, upload that round's log, and
       * register the round the server is on. The window stays open until
       * that register answers; the rekey and the lock re-send below are
       * for a key that would be replaced straight away. */
      sim->wbnRotateDeferred = FALSE;
      serverLifecycleQueueRotation(sim);
      if (sim->wbnRegisterJob != 0) {
        return;
      }
    }
    /* New key and bearer are installed: close the window, push the held
     * lobby change, rekey every participating client and re-send the lock,
     * then tell WinBolo.net the session's address of each family. The
     * announces go last because the worker sends one post at a time and an
     * announce to a family with a dead route waits out its connect time.
     * Here rather than straight after the apply, so a session the deferred
     * rotation above quits at once is not announced. */
    serverLifecycleRegisterTail(sim);
    winbolonetServerAnnounce();
  } else {
    /* The register failed, so winbolonetApplyRegisterResult has switched
     * WinBolo.net off and cleared the bearer. Close the window anyway — a
     * server stuck rotating holds every later lobby change dirty forever,
     * which is worse than one with WBN off. A deferred rotation has
     * nothing to register against any more. */
    sim->wbnRotateDeferred = FALSE;
    sim->wbnSessionRotating = FALSE;
  }
}

static char  instanceTrackerAddr[FILENAME_MAX] = "";
static unsigned short instanceTrackerPort = 0;
static unsigned short instanceUdpPort = 0;
static bool  instanceAcceptRemoteClients = FALSE;
static bool  instanceUseTracker = FALSE;
static bool  instanceUseWbn = FALSE;
static bool  instanceUseNatKeepalive = FALSE;
static bool  instanceUseNatPortmap = FALSE;
static NatPortMap instancePortMap;
static int   natPortmapWaitTicks = 0;
static bool  natPortmapNotified = FALSE;
static bool  natPortmapTimedOut = FALSE;

static int   probeWaitTicks       = 0;     /* ticks since last probe send  */
static int   probeReplyWaitTicks  = 0;     /* ticks since last probe reply */
static bool  probeReceived        = FALSE; /* any reply ever arrived       */
static bool  probeTimedOut        = FALSE; /* deadline elapsed w/o reply   */
static char  probeReflexiveIp[64];
static unsigned short probeReflexivePort = 0;

/* The same state for the probe sent over IPv6, answered with
 * PACKET_PUNCH_PROBE_REPLY6. It is sent and timed with the IPv4 probe. */
static int   probe6ReplyWaitTicks = 0;
static bool  probe6Received       = FALSE;
static bool  probe6TimedOut       = FALSE;
static char  probe6ReflexiveIp[64];
static unsigned short probe6ReflexivePort = 0;

#define PROBE_SEND_INTERVAL_TICKS  500   /* 10 s @ 50 Hz */
#define PROBE_TIMEOUT_TICKS       1500   /* 30 s @ 50 Hz */

static ManualProbeState manualProbeState = MANUAL_PROBE_IDLE;
static int              manualProbeWaitTicks = 0;

#define MANUAL_PROBE_TIMEOUT_TICKS 100   /* 2 s @ 50 Hz */

/* 1500 slices @ ~50Hz (SERVER_TICK_LENGTH = 20ms) ≈ 30s.  After this many
 * ticks without a successful libplum mapping, give up and let the
 * lobby UI surface the "could not open port automatically" state. */
#define NAT_PORTMAP_TIMEOUT_TICKS 1500

static int trackerTime = 5500;
static int wbnTime = 0;
static int natKeepaliveTime = 0;

/* Wall-clock duration of the most recent tick (ms) and its EWMA. Both
 * stay 0 until the first tick has been recorded; the EWMA is seeded
 * from that first measurement so it doesn't bias toward zero. */
static double s_lastTickMs = 0.0;
static double s_tickMsEwma = 0.0;
static const  double kTickAlpha = 0.1;

/* The worst tick recorded since the last reset, and how many ticks cost at
 * least the SERVER_TICK_LENGTH ms the loop has to serve one in. The EWMA
 * above answers "is the server keeping up right now" and decays a spike by an
 * order of magnitude in roughly 22 ticks, so a burst that lasts a handful of
 * frames is back at baseline before an operator can type a console command.
 * These two hold their values until serverLifecycleResetTickPeak clears them
 * at the next round start, so the cost of a burst can be read afterwards. */
static double       s_peakTickMs      = 0.0;
static unsigned int s_ticksOverBudget = 0;

/* The running frames of the round so far, for the periodic overrun lines
 * and records (serverOverrunStatsDue, serverOverrunRecordDue). The reset of
 * the peak above starts it again, at each round start. */
static uint32_t     s_roundRunFrames  = 0;
/* TRUE from a round start until the round's log has its round-end overrun
 * record (serverLifecycleLogRoundEndOverrunStats), so a log that closes later
 * without a new round, a lobby log say, does not get a second one. */
static bool         s_overrunEndDue   = FALSE;
/* TRUE when serverLifecycleReportOverrunStats also prints the overrun lines
 * to stdout. Off until WinBoloDS turns it on, so the desktop, iOS and
 * Android hosts, which run the same tick, print nothing. */
static bool         s_overrunConsolePrint = FALSE;

/* Wall-clock cost (ms) of the two serverSimTick calls combined for the
 * most recent tick, plus its EWMA. Same seeding rule as above. */
static double s_lastSimMs = 0.0;
static double s_simMsEwma = 0.0;

/* serverLifecycleGetBusyNs's total. The tick's thread adds to it and the
 * client's System Info panel reads it from the main thread, so both go
 * through the spin lock: a 64-bit value is not read or written in one
 * step everywhere. */
static uint64_t    s_busyNs = 0;
static SDL_SpinLock s_busyLock = 0;

uint64_t serverLifecycleGetBusyNs(void) {
  uint64_t ns;
  SDL_LockSpinlock(&s_busyLock);
  ns = s_busyNs;
  SDL_UnlockSpinlock(&s_busyLock);
  return ns;
}

static void serverLifecycleAddBusyNs(uint64_t ns) {
  SDL_LockSpinlock(&s_busyLock);
  s_busyNs += ns;
  SDL_UnlockSpinlock(&s_busyLock);
}

void serverLifecycleRecordTickMs(double ms) {
  s_lastTickMs = ms;
  if (s_tickMsEwma <= 0.0) {
    s_tickMsEwma = ms;
  } else {
    s_tickMsEwma = kTickAlpha * ms + (1.0 - kTickAlpha) * s_tickMsEwma;
  }
  if (ms > s_peakTickMs) {
    s_peakTickMs = ms;
  }
  /* A tick that exactly spends its budget has nothing left for the next one,
   * so the count is of ticks at or above it, not strictly over. */
  if (ms >= (double)SERVER_TICK_LENGTH) {
    s_ticksOverBudget++;
  }
}

void serverLifecycleGetTickStats(double *outLastMs, double *outEwmaMs) {
  if (outLastMs)  *outLastMs  = s_lastTickMs;
  if (outEwmaMs)  *outEwmaMs  = s_tickMsEwma;
}

void serverLifecycleGetTickPeak(double *outPeakMs,
                                unsigned int *outOverBudget) {
  if (outPeakMs)     *outPeakMs     = s_peakTickMs;
  if (outOverBudget) *outOverBudget = s_ticksOverBudget;
}

void serverLifecycleResetTickPeak(void) {
  s_peakTickMs      = 0.0;
  s_ticksOverBudget = 0;
  s_roundRunFrames  = 0;
  s_overrunEndDue   = TRUE;
}

bool serverLifecycleCountRoundFrame(void) {
  s_roundRunFrames++;
  return serverOverrunStatsDue(s_roundRunFrames) ||
         serverOverrunRecordDue(s_roundRunFrames);
}

void serverLifecycleSetOverrunConsolePrint(bool on) {
  s_overrunConsolePrint = on;
}

void serverLifecycleReportOverrunStats(ServerSim *sim) {
  if (s_overrunConsolePrint && serverOverrunStatsDue(s_roundRunFrames)) {
    serverSimPrintOverrunStats(sim, s_roundRunFrames / (1000u / SERVER_TICK_LENGTH));
  }
  if (serverOverrunRecordDue(s_roundRunFrames)) {
    serverSimLogOverrunStats(sim, s_roundRunFrames, FALSE);
  }
}

void serverLifecycleLogRoundEndOverrunStats(ServerSim *sim) {
  if (sim == NULL || !s_overrunEndDue || s_roundRunFrames == 0) {
    return;
  }
  s_overrunEndDue = FALSE;
  serverSimLogOverrunStats(sim, s_roundRunFrames, TRUE);
}

uint32_t serverTickCatchUp(uint32_t nowMs, uint32_t *oldTick, uint32_t *ticks,
                           ServerTickStepFn step, void *ctx) {
  if (oldTick == NULL || step == NULL) {
    return 0;
  }

  /* The debt as it stood on entry, so the warning reports what the callback
   * was handed rather than the remainder it left behind. */
  uint32_t debtMs   = nowMs - *oldTick;
  uint32_t ran      = 0;
  uint32_t worstMs  = 0;

  while ((nowMs - *oldTick) > SERVER_TICK_LENGTH) {
    Uint64 stepStart = SDL_GetTicks();
    uint32_t stepMs;
    /* The step answers the shutdown flag before it runs anything, so a
     * teardown raised mid-burst stops here with neither the counter nor
     * oldTick moved for a tick that did not happen. */
    if (!step(ctx)) {
      break;
    }
    stepMs = (uint32_t)(SDL_GetTicks() - stepStart);
    if (stepMs > worstMs) {
      worstMs = stepMs;
    }
    ran++;
    if (ticks != NULL) {
      (*ticks)++;
    }
    *oldTick += SERVER_TICK_LENGTH;
  }

  /* One line for the whole burst, outside the loop: a hitch must not turn
   * into a per-tick write that costs more than the hitch it reports. */
  if (ran > SERVER_HITCH_WARN_TICKS) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "tick catch-up: debt %u ms, ran %u ticks, slowest tick %u ms",
                (unsigned)debtMs, (unsigned)ran, (unsigned)worstMs);
  }

  return ran;
}

/* WINBOLO_DS_TICK_STATS=1: the time of each running tick and of the wait
 * for the server's own Bot Host child, printed at the end (mean, p95,
 * max). A test aid: it compares the child with -bots-in-process. */
#define TICK_STATS_MAX 131072
static float *s_tickStatsAll;
static float *s_tickStatsWait;
static int s_tickStatsCount;
static int s_tickStatsOn = -1;

static void serverLifecycleTickStatsAdd(double tickMs, double waitMs) {
  if (s_tickStatsOn < 0) {
    const char *e = getenv("WINBOLO_DS_TICK_STATS");
    s_tickStatsOn = (e != NULL && e[0] != '\0' && e[0] != '0') ? 1 : 0;
    if (s_tickStatsOn) {
      s_tickStatsAll = (float *)calloc(TICK_STATS_MAX, sizeof(float));
      s_tickStatsWait = (float *)calloc(TICK_STATS_MAX, sizeof(float));
      if (s_tickStatsAll == NULL || s_tickStatsWait == NULL) {
        s_tickStatsOn = 0;
      }
    }
  }
  if (!s_tickStatsOn || s_tickStatsCount >= TICK_STATS_MAX) return;
  s_tickStatsAll[s_tickStatsCount] = (float)tickMs;
  s_tickStatsWait[s_tickStatsCount] = (float)waitMs;
  s_tickStatsCount++;
}

static int tickStatsCmp(const void *a, const void *b) {
  float x = *(const float *)a, y = *(const float *)b;
  return x < y ? -1 : (x > y ? 1 : 0);
}

static void tickStatsLine(const char *what, float *v, int n) {
  double sum = 0.0;
  int i;
  if (n <= 0) return;
  for (i = 0; i < n; i++) sum += v[i];
  qsort(v, (size_t)n, sizeof(float), tickStatsCmp);
  WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                  "[tickstats] %s: mean %.3f ms, p95 %.3f ms, max %.3f ms",
                  what, sum / n, (double)v[(int)((n - 1) * 0.95)], (double)v[n - 1]);
}

static void serverLifecycleTickStatsPrint(void) {
  float *without;
  int i, n = s_tickStatsCount;
  uint32_t armed = 0, met = 0, late = 0;
  double waitMs = 0.0;
  if (s_tickStatsOn != 1 || n <= 0) return;
  without = (float *)calloc((size_t)n, sizeof(float));
  if (without == NULL) return;
  for (i = 0; i < n; i++) {
    float w = s_tickStatsAll[i] - s_tickStatsWait[i];
    without[i] = w > 0.0f ? w : 0.0f;
  }
  transportUdpServerLockstepStats(&armed, &met, &late, &waitMs);
  WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                  "[tickstats] %d running ticks; child waits %u (met %u, "
                  "late %u, %.1f ms in all)", n, (unsigned)armed, (unsigned)met,
                  (unsigned)late, waitMs);
  {
    /* The 3 slowest ticks, with their running tick number (0 = first). */
    int top[3] = {-1, -1, -1};
    int k, j;
    for (i = 0; i < n; i++) {
      for (k = 0; k < 3; k++) {
        if (top[k] < 0 || s_tickStatsAll[i] > s_tickStatsAll[top[k]]) {
          for (j = 2; j > k; j--) top[j] = top[j - 1];
          top[k] = i;
          break;
        }
      }
    }
    /* One line, built here and printed once. */
    char line[160];
    size_t len = (size_t)snprintf(line, sizeof(line),
                                  "[tickstats] slowest ticks:");
    for (k = 0; k < 3 && top[k] >= 0 && len < sizeof(line); k++) {
      len += (size_t)snprintf(line + len, sizeof(line) - len,
                              " #%d %.1f ms (wait %.1f)", top[k],
                              (double)s_tickStatsAll[top[k]],
                              (double)s_tickStatsWait[top[k]]);
    }
    WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "%s", line);
  }
  tickStatsLine("tick", s_tickStatsAll, n);
  tickStatsLine("tick without the child wait", without, n);
  tickStatsLine("child wait", s_tickStatsWait, n);
  free(without);
}

static void serverLifecycleRecordSimMs(double ms) {
  s_lastSimMs = ms;
  if (s_simMsEwma <= 0.0) {
    s_simMsEwma = ms;
  } else {
    s_simMsEwma = kTickAlpha * ms + (1.0 - kTickAlpha) * s_simMsEwma;
  }
}

void serverLifecycleGetSimStats(double *outLastMs, double *outEwmaMs) {
  if (outLastMs)  *outLastMs  = s_lastSimMs;
  if (outEwmaMs)  *outEwmaMs  = s_simMsEwma;
}

/* The start and end of the frame before, in SDL_GetPerformanceCounter
 * counts, for the log_SlowTick record's gap and pause. 0 until the first
 * frame ends, and again after serverLifecycleSlowTickForget. The tick's
 * thread writes them after it has released its own hold of the threads
 * mutex, so the mutex alone does not guard them: a caller of the forget
 * must be one that no tick runs beside. The client's hosted server is
 * (its timer holds the mutex round the whole tick, and the resume takes
 * it), and serverInstanceShutdown is called once the ticks have stopped. */
static Uint64 s_prevTickStart = 0;
static Uint64 s_prevTickEnd   = 0;

/* FALSE: no log_SlowTick records (serverLifecycleSetSlowTickRecord). */
static bool s_slowTickRecordOn = TRUE;

/* Counts to ms. */
static double serverLifecycleCountsMs(Uint64 counts, double freq) {
  return (double)counts * 1000.0 / freq;
}

void serverLifecycleSlowTickForget(void) {
  s_prevTickStart = 0;
  s_prevTickEnd   = 0;
}

void serverLifecycleSetSlowTickRecord(bool on) {
  s_slowTickRecordOn = on;
}

void serverLifecycleSlowTickGap(uint64_t tickStart, uint64_t tickEnd, double freq,
                                double *outGapMs, double *outPauseMs) {
  double gapMs   = 0.0;
  double pauseMs = 0.0;

  if (s_prevTickStart != 0 && tickStart >= s_prevTickEnd) {
    gapMs   = serverLifecycleCountsMs(tickStart - s_prevTickStart, freq);
    pauseMs = serverLifecycleCountsMs(tickStart - s_prevTickEnd, freq);
  }
  s_prevTickStart = tickStart;
  s_prevTickEnd   = tickEnd;
  if (outGapMs)   *outGapMs   = gapMs;
  if (outPauseMs) *outPauseMs = pauseMs;
}

bool serverLifecycleSlowTickCheck(uint32_t tick, uint64_t tickStart,
                                  uint64_t tickEnd, double freq, bool gamePaused,
                                  const SlowTickParts *parts) {
  double totalMs = serverLifecycleCountsMs(tickEnd - tickStart, freq);
  double gapMs;
  double pauseMs;
  uint8_t flags;

  if (!s_slowTickRecordOn) {
    return false;
  }
  serverLifecycleSlowTickGap(tickStart, tickEnd, freq, &gapMs, &pauseMs);
  /* A frame of a paused game runs no tick, and only the tick's log write
   * empties the event buffer, so a record added now would stay there for
   * the whole pause. The frame is still the frame before for the next one
   * (the gap call above), so the first frame after the resume is measured
   * from the last paused frame and not from the last frame before the
   * pause. */
  if (gamePaused) {
    return false;
  }
  flags = slowTickRecordReason(totalMs, gapMs, pauseMs);
  if (flags == 0 || !logIsRecording()) {
    return false;
  }
  {
    SlowTickRecord rec;
    uint8_t payload[SLOW_TICK_RECORD_BYTES];
    int len;
    slowTickRecordFill(&rec, flags, tick, totalMs, gapMs, pauseMs, parts);
    len = slowTickRecordEncode(&rec, payload, (int)sizeof(payload));
    if (len > 0) {
      threadsWaitForMutex();
      logAddEvent(log_SlowTick, 0, 0, 0, 0, (unsigned short)len, (char *)payload);
      threadsReleaseMutex();
      return true;
    }
  }
  return false;
}

/* The live delayed-stream ring for this instance, NULL when spectating is
 * disabled (maxSpectators == 0) or no MP server is up. Single instance per
 * process, matching the instance* file-statics above. */
static SpectatorRing *s_spectatorRing = NULL;

/* Keyframe cadence, in GAME TICKS. The ring's spectatorRingNeedsKeyframe
 * compares the sim's gameTick, which advances by 2 per recorded tick (two
 * half-steps per serverSimTick), so a 5-second cadence is 250 records = 500
 * gameTicks. Distinct from retention, which is counted in recordSeq. */
#define SPECTATOR_KEYFRAME_CADENCE_GAMETICKS 500
/* The cadence expressed in records (recordSeq), for the retention derivation:
 * 5 s at 50 records/s = 250 records (half the gameTick figure). */
#define SPECTATOR_KEYFRAME_CADENCE_RECORDS   250
/* Slack kept beyond the delay so the gameover tail stays watchable. */
#define SPECTATOR_RETENTION_MARGIN_RECORDS   100

/* Create the live ring for this instance and register it with the log tap, so
 * every serverSimTick records one ring tick while the log is running. No-op
 * (leaves the ring NULL) when spectating is disabled. Sized in DD-4 units:
 * cadence in gameTicks, retention in recordSeq = specDelayTicks + two cadence
 * intervals + margin, so the newest keyframe at-or-before head - delay always
 * survives. */
void serverInstanceCreateSpectatorRing(ServerSim *sim) {
  uint32_t retentionRecords;

  if (serverSimGetMaxSpectators(sim) == 0) {
    s_spectatorRing = NULL;   /* spectating disabled — record nothing */
    return;
  }
  retentionRecords = serverSimGetSpecDelayTicks(sim) +
                     2u * SPECTATOR_KEYFRAME_CADENCE_RECORDS +
                     SPECTATOR_RETENTION_MARGIN_RECORDS;
  s_spectatorRing = spectatorRingCreate(SPECTATOR_KEYFRAME_CADENCE_GAMETICKS,
                                        retentionRecords);
  logSetSpectatorRing(s_spectatorRing, sim);
}

/* Unregister the tap before freeing, so the timer thread can never touch a
 * freed ring, then destroy it. NULL-safe and idempotent. */
void serverInstanceDestroySpectatorRing(void) {
  logSetSpectatorRing(NULL, NULL);
  spectatorRingDestroy(s_spectatorRing);
  s_spectatorRing = NULL;
}

SpectatorRing *serverInstanceGetSpectatorRing(void) {
  return s_spectatorRing;
}

/* Where a script a player uploads lands, decided once here so the transport
 * and the scenario host read the same directory: none under OFF, the persist
 * directory under PERSIST (the configured one, else <map root>/Uploads/Scripts)
 * and the session directory under ALLOW (the configured one, else
 * <map root>/Uploads/Session-<port>). The map root is already known: the map
 * directory is installed on the sim before startup. The port is in the
 * session directory's name because the session directory is emptied, at
 * startup and whenever the lobby empties: two dedicated servers on one map
 * root would otherwise each throw away the other's session. Two servers on
 * one machine have two ports, and a desktop host names its own directory
 * under its prefs path.
 *
 * The session directory is recorded, and emptied, only on a host that takes
 * remote clients. The welcome-screen sim runs startup too, and on a desktop
 * its map root is inside the application bundle. */
static void serverInstanceResolveScriptDirs(ServerSim *sim,
                                            const ServerInstanceConfig *cfg) {
  char dir[FILENAME_MAX];
  const char *root = serverSimGetMapDirRoot(sim);

  dir[0] = '\0';
  if (cfg->scriptUploadPolicy == SCRIPT_UPLOAD_PERSIST) {
    if (cfg->scriptUploadDir != NULL && cfg->scriptUploadDir[0] != '\0') {
      SDL_strlcpy(dir, cfg->scriptUploadDir, sizeof(dir));
    } else {
      SDL_snprintf(dir, sizeof(dir), "%s/Uploads/Scripts", root);
    }
  } else if (cfg->scriptUploadPolicy == SCRIPT_UPLOAD_ALLOW) {
    if (cfg->scriptSessionDir != NULL && cfg->scriptSessionDir[0] != '\0') {
      SDL_strlcpy(dir, cfg->scriptSessionDir, sizeof(dir));
    } else {
      SDL_snprintf(dir, sizeof(dir), "%s/Uploads/Session-%u", root,
                   (unsigned)cfg->udpPort);
    }
  }
  serverSimSetScriptUploadDir(sim, dir);
  serverSimSetScriptSessionDir(
      sim, (cfg->acceptRemoteClients &&
            cfg->scriptUploadPolicy == SCRIPT_UPLOAD_ALLOW) ? dir : "");
  /* Whatever the last session left, gone before anything lists it. */
  serverSimEmptyScriptSessionDir(sim);
}

bool serverInstanceStartup(ServerSim *sim, const ServerInstanceConfig *cfg) {
  const char *bindAddr = (cfg->bindAddr != NULL) ? cfg->bindAddr : "";
  const char *password = (cfg->password != NULL) ? cfg->password : "";
  unsigned short boundPort = cfg->udpPort;

  instanceAcceptRemoteClients = cfg->acceptRemoteClients;

  serverInstanceResolveScriptDirs(sim, cfg);

  /* Gate the MP diagnostic log on acceptRemoteClients so bg_game's own
   * ServerSim (which also runs serverInstanceStartup at welcome-screen
   * boot) doesn't fill the log with its publishes.  Enable BEFORE
   * serverSimApplyInstanceConfig below so the very first lobby-settings
   * publish for the real MP host is captured. */
  if (cfg->acceptRemoteClients) {
    mpDiagLogEnable(1);
  }

  if (cfg->acceptRemoteClients) {
    sim->maxPlayers = (cfg->maxPlayers > 0) ? cfg->maxPlayers : (BYTE)MAX_TANKS;
    if (transportUdpServerCreate(cfg->udpPort, bindAddr, sim,
                                 password) == FALSE) {
      return FALSE;
    }
    /* From here on the port that matters is the one the socket actually got,
       not the one that was asked for: a requested 0 means the OS chose, and
       everything below advertises where clients should connect. */
    boundPort = transportUdpServerGetBoundPort();
    transportUdpServerSetUploadConfig(cfg->uploadPolicy,
                                      cfg->uploadMaxFiles,
                                      cfg->uploadMaxStorageBytes,
                                      cfg->uploadPersistDir,
                                      cfg->scriptUploadPolicy,
                                      cfg->scriptUploadMaxFiles,
                                      cfg->scriptUploadMaxStorageBytes);
    sim->uploadPolicy = cfg->uploadPolicy;
    serverSimSetScriptUploadPolicy(sim, cfg->scriptUploadPolicy);
    serverSimSetScriptSharing(sim, !cfg->noScriptSharing);
    /* Same source (cfg->uploadPersistDir) as the transport copy above, so the
     * write target and the "Uploads/" resolver redirect never diverge. */
    serverSimSetUploadPersistDir(sim, cfg->uploadPersistDir);
    /* serverVoiceOff is the only mode that stops forwarding: proximity is
     * not implemented, so it forwards like on. */
    transportUdpServerSetVoiceEnabled(cfg->voiceMode != serverVoiceOff);
    if (cfg->mdnsAdvertise) {
      transportUdpServerStartMdnsAdvertiser(boundPort);
    }
  }

  serverSimApplyInstanceConfig(sim, cfg);

  /* Stand up the live delayed-stream ring once the spectator cap / delay are
   * populated. Only for a real MP host — the welcome-screen sim runs startup
   * with acceptRemoteClients == FALSE and must record nothing. */
  if (cfg->acceptRemoteClients) {
    serverInstanceCreateSpectatorRing(sim);
  }

  instanceUseWbn = cfg->acceptRemoteClients && cfg->useWbn;
  if (instanceUseWbn) {
    /* Populate the WBN lobby snapshot so register carries the
     * extended settings + human/bot counts on the first POST. */
    serverSimRefreshWbnLobbyInfo(sim);
    if (winbolonetCreateServer(sim->mapName, boundPort,
                               (BYTE)gameTypeGet(&sim->sim.game),
                               cfg->compTanks,
                               (BYTE)sim->sim.hiddenMines,
                               (BYTE)sim->hasPassword,
                               basesGetNumActive(&sim->sim.bs),
                               pillsGetNumActive(&sim->sim.pb),
                               serverSimGetNumNeutralBases(sim),
                               serverSimGetNumNeutralPills(sim),
                               serverSimGetNumPlayers(sim)) == TRUE) {
      /* The first session is registered, its bearer is in place and the
       * worker has been started, so WinBolo.net can record its address of
       * each family. Nothing quits the first session straight away. */
      winbolonetServerAnnounce();
    }
    if (!sim->lobbyEnabled) {
      winbolonetSendLobbyStatus(FALSE);
    }
  }

  if (cfg->acceptRemoteClients) {
    instanceUseTracker = cfg->useTracker;
    if (cfg->useTracker && cfg->trackerAddr != NULL) {
      strncpy(instanceTrackerAddr, cfg->trackerAddr, FILENAME_MAX - 1);
      instanceTrackerAddr[FILENAME_MAX - 1] = '\0';
    } else {
      instanceTrackerAddr[0] = '\0';
    }
    instanceTrackerPort = cfg->trackerPort;
    instanceUseNatKeepalive = cfg->useNatKeepalive;
  } else {
    instanceUseTracker = FALSE;
    instanceTrackerAddr[0] = '\0';
    instanceTrackerPort = 0;
    instanceUseNatKeepalive = FALSE;
  }
  instanceUdpPort = boundPort;

  trackerTime = 5500;
  wbnTime = 0;
  natKeepaliveTime = 0;

  instanceUseNatPortmap = cfg->acceptRemoteClients && cfg->useNatPortmap;
  memset(&instancePortMap, 0, sizeof(instancePortMap));
  natPortmapWaitTicks = 0;
  natPortmapNotified  = FALSE;
  natPortmapTimedOut  = FALSE;
  probeWaitTicks       = 0;
  probeReplyWaitTicks  = 0;
  probeReceived        = FALSE;
  probeTimedOut        = FALSE;
  probeReflexiveIp[0]  = '\0';
  probeReflexivePort   = 0;
  probe6ReplyWaitTicks = 0;
  probe6Received       = FALSE;
  probe6TimedOut       = FALSE;
  probe6ReflexiveIp[0] = '\0';
  probe6ReflexivePort  = 0;
  manualProbeState     = MANUAL_PROBE_IDLE;
  manualProbeWaitTicks = 0;
  if (instanceUseNatPortmap) {
    natPortMapRequest(boundPort, &instancePortMap);
  }
  return TRUE;
}

/* Boot-all map-rotation round restart. Pairs serverSimMapRotateRound's
 * sim-core reset with the surrounding transport teardown and WBN session
 * rotation, mirroring the gameOver->lobby and empty-reset dances but starting
 * a fresh no-lobby running round instead of returning to a lobby.
 *
 * Always stashes the finished round's log here: the dedicated-log
 * subscriber's handleGameOver no-ops in no-lobby mode (it defers to the
 * process-shutdown path that doesn't run in rotation), so neither the win
 * trigger's CTRL_GAME_PHASE_GAME_OVER publish nor the empty trigger stashes
 * for us. serverDedicatedLogStashCurrentRound is idempotent (no-ops once the
 * log is stopped), so an extra call is harmless. */
static void serverLifecycleRotateRound(ServerSim *sim) {
  /* An empty server's rotation leaves a running round without the game-over
   * edge, so the round's result for WinBolo.net is built here, before the
   * world it reads is reset. After a win the edge has reported it already
   * and this does nothing. */
  serverSimReportGameOver(sim, RETURN_REASON_SERVER_EMPTY);

  /* Boot everyone first — the round is over and nobody carries forward. */
  if (instanceAcceptRemoteClients) {
    transportUdpServerDisconnectAll(sim);
  }

  roundLogStash();

  /* Sim-core reset: opens the WBN rotation window, picks the next map and
   * starts a fresh running round (state -> running). serverSimStartGame inside
   * recreated the server-side tanks for every still-connected player, which
   * after the disconnect-all above is just the bots (humans were booted). */
  serverSimMapRotateRound(sim);

  /* Re-arm any kept bots for the new round: reload their ClientSim map from the
   * freshly-loaded world, recreate their tanks and reset brain state. Mirrors
   * the countdown->running transition's botManagerOnGameStart call — the
   * no-lobby rotation path skips that transition, so it must do this itself, or
   * a -maprotate -bots server would keep stale round-1 bot state. Called with
   * no bots too: it counts the game start (botManagerGameStarts), which the
   * server's Bot Host child waits for after it was lost for a game. The bots
   * that left the last game with that child come back first, so they are
   * armed with the rest. */
  serverSimReAddLostBots(sim);
  botManagerOnGameStart(sim);

  /* WBN session rotation around the round-log upload. End the finished round's
   * session (server/quit) so WBN accepts the upload against the still-live
   * key, flush the upload, then register the next round's session — which
   * overwrites winboloNetServerKey with the freshly-picked map's key. Same
   * sandwich as the gameOver->lobby and empty-reset sites. Done after
   * serverSimMapRotateRound so the register reports the new map / base / pill
   * counts, not the round that just ended. All three are queued, not sent
   * here — see the gameOver->lobby site for what that means for the rotation
   * window. */
  if (winbolonetIsRunning()) {
    /* Flush any WBN events still queued from the finished round (win
     * crediting, final kills) against the live key before tearing the
     * session down — mirrors the gameOver->lobby block's pre-EndSession
     * flush. Player counts read 0 here (everyone was just booted); only
     * the queued events matter. */
    winbolonetServerUpdate(serverSimGetNumPlayers(sim),
                           serverSimGetNumNeutralBases(sim),
                           serverSimGetNumNeutralPills(sim), TRUE);
  }
  serverLifecycleQueueRotation(sim);

  /* Start the next round's log and push the fresh map to any in-process
   * subscriber (SP host loopback, replay-log writer). serverSimMapRotateRound
   * already moved the sim to running; publish RUNNING (the dedicated-log
   * subscriber opens a fresh round log on it) and the map change. */
  {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_GAME_PHASE_RUNNING;
    serverSimPublishControl(sim, &evt);
  }
  if (instanceAcceptRemoteClients) {
    transportUdpServerOnLobbyMapChange(sim);
  }
  {
    ControlEvent mapEvt;
    memset(&mapEvt, 0, sizeof(mapEvt));
    mapEvt.type = CTRL_LOBBY_MAP_CHANGE;
    serverSimPublishControl(sim, &mapEvt);
  }
}

/* ── Brain-debug recording session lifecycle (-braindebug) ─────────────────
 * Recording is split into BLOCKS so a long run produces a sequence of bounded
 * files instead of one giant .btr. A block ends after s_braindbgBlockTicks
 * engine ticks of game time (-bd-block-ticks, default 10,500 = 1:45) or 3
 * minutes of wall clock, whichever comes first: the tick limit gives every
 * block the same stretch of game, and the wall-clock cap keeps a slow game
 * from growing one huge block. Each block opens with a fresh .btr (header,
 * legend, full map keyframe), its own brainrec_map.bin, perf log and print2
 * logs, so it loads in BrainTest on its own the way a brainrec_split part
 * does.
 *
 * Names: while the game runs, block N is debug_sessions/<baseTS>_<N>[_<label>]
 * (<baseTS> is the GAME's start time) — BrainTest reads that shape and walks
 * from block to block, so a crashed run's blocks load as they are. When the
 * game's recording closes, the blocks are renamed into one series
 * <baseTS>_1[_<label>]_part<K>of<N>. The rename waits until the brains have
 * let go of the files (see s_braindbgPending). A new game resets the base
 * timestamp and block counter. */
#define BRAINDBG_BLOCK_MS         (3u * 60u * 1000u)             /* wall-clock cap per block */
#define BRAINDBG_DISK_FLOOR_BYTES (30ULL * 1024 * 1024 * 1024)  /* stop recording below 30 GB free */
#define BRAINDBG_DISK_CHECK_MS    5000u                         /* throttle the free-space syscall */
#define BRAINDBG_ROOT             "debug_sessions"
#define BRAINDBG_MAX_PENDING      16                            /* finished games awaiting rename */

static bool   s_braindbgSessionOpen     = false;  /* a block is currently open */
static int    s_braindbgBlockNum        = 0;      /* 1-based block index */
static char   s_braindbgBaseTS[32]      = "";     /* game-start timestamp, shared by all blocks */
static char   s_braindbgLabel[24]       = "";     /* optional session-name suffix (e.g. "autotest") */
static Uint64 s_braindbgBlockStartMs    = 0;      /* SDL_GetTicks when this block opened */
static uint32_t s_braindbgBlockStartTick = 0;     /* engine tick when this block opened */
static uint32_t s_braindbgBlockTicks    = SERVER_BRAINDBG_BLOCK_TICKS_DEFAULT;
static Uint64 s_braindbgLastDiskCheckMs = 0;

/* Finished games whose blocks still carry their live names. The rename
 * cannot run the moment a game's recording closes: every brain still has
 * the last block as DEBUG_SESSION_DIR and holds its print2 / jsonl files
 * open there, and Windows refuses to rename a dir with an open file in it
 * (renaming it under a brain that is still writing would also send that
 * brain's next write into a dir that no longer exists). So a closed game
 * waits here. It is renamed one block into the next game, or at shutdown
 * once the bots are gone. The extra block leaves time for any work the server
 * still does in the game's last block after the next game opens (a recorder
 * that compresses a finished block's logs on a background thread starts on
 * it then). */
typedef struct {
  char ts[32];
  char label[24];
  int  blocks;
  int  opens;   /* blocks opened since the game closed */
} BraindbgSeries;
static BraindbgSeries s_braindbgPending[BRAINDBG_MAX_PENDING];
static int            s_braindbgPendingCount = 0;

void serverLifecycleSetBraindbgBlockTicks(uint32_t ticks) {
  s_braindbgBlockTicks = ticks;
}

uint32_t serverLifecycleGetBraindbgBlockTicks(void) {
  return s_braindbgBlockTicks;
}

bool serverLifecycleBraindbgBlockDue(uint32_t ticksInBlock, uint32_t blockTicks,
                                     uint64_t msInBlock) {
  if (blockTicks > 0 && ticksInBlock >= blockTicks) {
    return true;
  }
  return msInBlock >= BRAINDBG_BLOCK_MS;
}

void serverLifecycleBraindbgBlockName(char *out, size_t outSz, const char *root,
                                      const char *ts, int block, const char *label,
                                      int partK, int partN) {
  /* The label goes AFTER the block number so the leading "<ts>" stays intact
   * for BrainTest's name parser (braintest_loadbrowser_rename.c), and the
   * part suffix ends the name, where that parser looks for it. A closed
   * series is always block 1: the parser needs a block number, and one
   * number for the whole game keeps it one family. */
  const bool hasLabel = (label != NULL && label[0] != '\0');
  if (partN > 0) {
    if (hasLabel) {
      snprintf(out, outSz, "%s/%s_1_%s_part%dof%d", root, ts, label, partK, partN);
    } else {
      snprintf(out, outSz, "%s/%s_1_part%dof%d", root, ts, partK, partN);
    }
  } else if (hasLabel) {
    snprintf(out, outSz, "%s/%s_%d_%s", root, ts, block, label);
  } else {
    snprintf(out, outSz, "%s/%s_%d", root, ts, block);
  }
}

static bool braindbgDirExists(const char *path) {
  SDL_PathInfo info;
  return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

bool serverLifecycleBraindbgRenameSeries(const char *root, const char *ts,
                                         const char *label, int blocks) {
  bool all = true;
  for (int k = 1; k <= blocks; k++) {
    char from[FILENAME_MAX];
    char to[FILENAME_MAX];
    serverLifecycleBraindbgBlockName(from, sizeof(from), root, ts, k, label, 0, 0);
    serverLifecycleBraindbgBlockName(to, sizeof(to), root, ts, k, label, k, blocks);
    if (!braindbgDirExists(from)) {
      /* Renamed by an earlier try, or never made (a failed create). */
      continue;
    }
    if (braindbgDirExists(to)) {
      fprintf(stderr, "brain_record: can't rename %s: %s already exists\n", from, to);
      all = false;
      continue;
    }
    if (!SDL_RenamePath(from, to)) {
      all = false;
      continue;
    }
  }
  return all;
}

/* First "===TICK n===" in a print2 log and how many times its tick counter
 * went backwards (a brain recreated mid-block). *first is -1 when the log has
 * no tick at all. */
static bool braindbgScanPrint2(const char *path, unsigned char *buf, long long *first,
                               long long *last, int *restarts) {
  *first = -1;
  *last = -1;
  *restarts = 0;
  FILE *f = fopen(path, "rb");
  if (!f) {
    return false;
  }
  BrSliceLineScan sc;
  brSliceLineInit(&sc, f, buf);
  char *chunk;
  size_t len, avail;
  bool ls;
  while (brSliceLineNext(&sc, &chunk, &len, &ls, &avail)) {
    long long t = ls ? brSliceLineTick(BRSLICE_TICK_PRINT2, chunk, avail) : -1;
    if (t < 0) {
      continue;
    }
    if (*first < 0) {
      *first = t;
    } else if (t < *last) {
      (*restarts)++;
    }
    *last = t;
  }
  fclose(f);
  return true;
}

bool serverLifecycleBraindbgSliceJsonl(const char *root, const char *ts, const char *label,
                                       int parts) {
  /* Big: one path per part for brSliceTextFile. Only the host's tick
   * thread and the shutdown path call this, never both at once. */
  static char dsts[BRSLICE_MAX_PARTS][BRSLICE_PATH_MAX];
  char dir1[FILENAME_MAX];
  bool ok = true;

  if (parts < 2) {
    return true;  /* one part already holds the whole file */
  }
  if (parts > BRSLICE_MAX_PARTS) {
    fprintf(stderr, "brain_record: %d parts is over %d; player jsonl stays whole in part 1\n",
            parts, BRSLICE_MAX_PARTS);
    return false;
  }
  /* A logger that moves its jsonl into each new block leaves one (plain or
   * compressed) in the later parts already: then every part has its own and
   * there is nothing to cut. */
  for (int k = 2; k <= parts; k++) {
    char dirK[FILENAME_MAX];
    int nk = 0;
    serverLifecycleBraindbgBlockName(dirK, sizeof(dirK), root, ts, k, label, k, parts);
    char **later = SDL_GlobDirectory(dirK, "player*.jsonl*", 0, &nk);
    SDL_free(later);
    if (nk > 0) {
      return true;
    }
  }
  serverLifecycleBraindbgBlockName(dir1, sizeof(dir1), root, ts, 1, label, 1, parts);
  int n = 0;
  char **names = SDL_GlobDirectory(dir1, "player*.jsonl", 0, &n);
  if (!names) {
    return true;  /* no jsonl (-bd-nojsonl) */
  }
  unsigned char *buf = (unsigned char *)malloc(BRSLICE_TEXT_BYTES);
  if (!buf) {
    SDL_free(names);
    return false;
  }
  for (int i = 0; i < n; i++) {
    int bot = atoi(names[i] + 6);  /* "player<N>.jsonl" */
    BrSliceBotCuts cuts;
    memset(&cuts, 0, sizeof(cuts));

    /* Each part's own print2 log starts on the brain tick the block opened
     * at (print2.reset_log runs as a block opens): that is the cut. A brain
     * that restarts its tick counter moves the cut to a later run. */
    int run = 0;
    long long prevLast = -1;
    for (int k = 1; k <= parts; k++) {
      char dir[FILENAME_MAX], p2[FILENAME_MAX + 32];
      long long first, last;
      int restarts;
      serverLifecycleBraindbgBlockName(dir, sizeof(dir), root, ts, k, label, k, parts);
      SDL_snprintf(dsts[k - 1], sizeof(dsts[k - 1]), "%s/%s", dir, names[i]);
      SDL_snprintf(p2, sizeof(p2), "%s/print2_bot%d.log", dir, bot);
      braindbgScanPrint2(p2, buf, &first, &last, &restarts);
      if (first >= 0 && prevLast >= 0 && first < prevLast) {
        run++;  /* the brain restarted right at the block edge */
      }
      cuts.cut[k - 1].run = run;
      cuts.cut[k - 1].tick = first;  /* -1 = no ticks: filled below */
      if (first >= 0) {
        run += restarts;
        prevLast = last;
      }
    }
    /* A part with no print2 ticks takes nothing: it shares the next cut. */
    long long next = 0x7fffffffffffffffLL;
    for (int k = parts - 1; k >= 1; k--) {
      if (cuts.cut[k].tick < 0) {
        cuts.cut[k].tick = next;
        cuts.cut[k].run = (k + 1 < parts) ? cuts.cut[k + 1].run : cuts.cut[k].run;
      } else {
        next = cuts.cut[k].tick;
      }
    }

    char whole[BRSLICE_PATH_MAX + 16];
    SDL_snprintf(whole, sizeof(whole), "%s.whole", dsts[0]);
    if (!SDL_RenamePath(dsts[0], whole)) {
      ok = false;
      continue;
    }
    BrSliceReport rep;
    if (brSliceTextFile(whole, BRSLICE_TICK_JSONL, parts, NULL, &cuts, dsts, buf, &rep)) {
      SDL_RemovePath(whole);
    } else {
      /* Put the whole file back; partial slices are dropped. */
      for (int k = 0; k < parts; k++) {
        SDL_RemovePath(dsts[k]);
      }
      SDL_RenamePath(whole, dsts[0]);
      fprintf(stderr, "brain_record: could not slice %s/%s; it stays whole in part 1\n",
              dir1, names[i]);
      ok = false;
    }
  }
  free(buf);
  SDL_free(names);
  return ok;
}

/* Try every waiting game once; keep the ones that still fail. A block open
 * calls this with lastTry false: a game waits one block of the next game
 * before its first try (see s_braindbgPending). lastTry (shutdown) tries
 * them all and then forgets them. */
static void braindbgTryPending(bool lastTry) {
  int keep = 0;
  bool released = false;
  for (int i = 0; i < s_braindbgPendingCount; i++) {
    BraindbgSeries *s = &s_braindbgPending[i];
    if (!lastTry && ++s->opens < 2) {
      s_braindbgPending[keep++] = *s;
      continue;
    }
    if (!released) {
      /* The brain log writer keeps its files open for good; shut them so
       * the dirs can move. It reopens the current block's files on its next
       * write. */
      brainCoreReleaseLogFiles();
      released = true;
    }
    if (serverLifecycleBraindbgRenameSeries(BRAINDBG_ROOT, s->ts, s->label, s->blocks)) {
      serverLifecycleBraindbgSliceJsonl(BRAINDBG_ROOT, s->ts, s->label, s->blocks);
      char first[FILENAME_MAX];
      serverLifecycleBraindbgBlockName(first, sizeof(first), BRAINDBG_ROOT, s->ts, 1,
                                       s->label, 1, s->blocks);
      fprintf(stderr, "brain_record: game %s closed as %d part(s): %s ...\n",
              s->ts, s->blocks, first);
    } else {
      if (lastTry) {
        fprintf(stderr, "brain_record: could not rename every block of game %s; "
                        "the rest keep their <ts>_<N> names (BrainTest loads both)\n",
                s->ts);
      }
      s_braindbgPending[keep++] = *s;
    }
  }
  s_braindbgPendingCount = lastTry ? 0 : keep;
}

/* Queue the game that is recording now for its rename. */
static void braindbgQueueCurrentSeries(void) {
  if (s_braindbgBlockNum < 1 || s_braindbgBaseTS[0] == '\0') {
    return;
  }
  if (s_braindbgPendingCount == BRAINDBG_MAX_PENDING) {
    /* Make room: the oldest game has had every chance its brains gave it. */
    braindbgTryPending(false);
    if (s_braindbgPendingCount == BRAINDBG_MAX_PENDING) {
      memmove(&s_braindbgPending[0], &s_braindbgPending[1],
              sizeof(s_braindbgPending[0]) * (BRAINDBG_MAX_PENDING - 1));
      s_braindbgPendingCount--;
    }
  }
  BraindbgSeries *s = &s_braindbgPending[s_braindbgPendingCount++];
  memcpy(s->ts, s_braindbgBaseTS, sizeof(s->ts));
  memcpy(s->label, s_braindbgLabel, sizeof(s->label));
  s->blocks = s_braindbgBlockNum;
  s->opens = 0;
}

/* Free bytes on the volume holding debug_sessions/ (falls back to cwd). Returns
 * a huge value when it can't be determined, so an unknowable disk never aborts. */
static unsigned long long serverLifecycleFreeDiskBytes(void) {
#ifdef _WIN32
  ULARGE_INTEGER freeAvail;
  if (GetDiskFreeSpaceExA("debug_sessions", &freeAvail, NULL, NULL)
      || GetDiskFreeSpaceExA(".", &freeAvail, NULL, NULL)) {
    return (unsigned long long)freeAvail.QuadPart;
  }
#else
  struct statvfs vfs;
  if (statvfs(".", &vfs) == 0) {
    return (unsigned long long)vfs.f_bavail * (unsigned long long)vfs.f_frsize;
  }
#endif
  return ~0ULL;  /* unknown — treat as plenty */
}

/* Write <dir>/players.txt, one "<id> <name>" line per player in the game, so
 * BrainTest can label each tank with its name (a -bot-init [name=HELM] bot is
 * "HELM p0"). brainrec.btr holds no names, and brainrec_split copies this file
 * whole into every part. A failed write only costs the labels. */
static void serverLifecycleWritePlayersSidecar(ServerSim *sim, const char *dir) {
  GameSim *gs = serverSimGetGameSim(sim);
  if (gs == NULL) return;
  char path[FILENAME_MAX + 16];
  snprintf(path, sizeof(path), "%s/players.txt", dir);
  FILE *fp = fopen(path, "wb");
  if (fp == NULL) {
    fprintf(stderr, "brain_record: couldn't write %s\n", path);
    return;
  }
  for (int i = 0; i < MAX_TANKS; i++) {
    if (!playersIsInUse(&gs->plyrs, (BYTE)i)) continue;
    char name[PLAYER_NAME_LEN];
    playersGetPlayerName(&gs->plyrs, (BYTE)i, name, sizeof(name), true);
    if (name[0] == '\0') continue;
    fprintf(fp, "%d %s\n", i, name);
  }
  fclose(fp);
}

/* Open one recording block: debug_sessions/<baseTS>_<N>[_<label>]/. Finalizes
 * any prior block, creates the new dir, points the recorder at it, and
 * (re)publishes DEBUG_SESSION_DIR + resets print2 on every bot so their logs
 * land in the new block. Stamps the block's start time and engine tick. */
static void serverLifecycleOpenBraindbgBlock(ServerSim *sim) {
  /* The block being closed, if this is a 15-minute roll: its logs are
   * compressed once the bots write to the new one. */
  char oldDir[FILENAME_MAX];
  oldDir[0] = '\0';
  if (s_braindbgSessionOpen && brainRecordGetSessionDir() != NULL) {
    SDL_strlcpy(oldDir, brainRecordGetSessionDir(), sizeof(oldDir));
  }
  brainRecordEndGame();   /* close the prior block's .btr + reset recorder state */
  transportUdpServerRecClose();   /* Bot Hosts: the prior block is finished */

  char dir[FILENAME_MAX];
  /* e.g. debug_sessions/20260704_153000_1_autotest/ — see the name helper. */
  serverLifecycleBraindbgBlockName(dir, sizeof(dir), BRAINDBG_ROOT, s_braindbgBaseTS,
                                   s_braindbgBlockNum, s_braindbgLabel, 0, 0);
  if (!SDL_CreateDirectory(dir)) {
    WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                    "brain_record: couldn't create %s (%s); recording off",
                    dir, SDL_GetError());
    return;
  }
  brainRecordSetSessionDir(dir);
  serverLifecycleWritePlayersSidecar(sim, dir);

  char setSession[FILENAME_MAX + 32];
  snprintf(setSession, sizeof(setSession), "_G.DEBUG_SESSION_DIR=\"%s\"", dir);
  for (int i = 0; i < MAX_TANKS; i++) {
    if (!serverSimIsBot(sim, (BYTE)i)) continue;
    serverSimBotExecLua(sim, (BYTE)i, setSession);
    serverSimBotExecLua(sim, (BYTE)i,
        "local ok,p=pcall(require,'print2'); if ok and p.reset_log then p.reset_log() end");
    /* The brain's jsonl moves with it; without this it stayed in block 1. */
    serverSimBotExecLua(sim, (BYTE)i,
        "local ok,l=pcall(require,'logger'); "
        "if ok and type(l)=='table' and l.reopen_in_session_dir then l.reopen_in_session_dir() end");
  }
  s_braindbgBlockStartTick = serverSimGetTick(sim);  /* for the -bd-block-ticks roll */
  s_braindbgBlockStartMs = SDL_GetTicks();
  /* Bot Hosts record their bots into a block of the same name. */
  transportUdpServerRecOpen(dir, (uint32_t)serverSimGetTick(sim));
  WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "brain_record: recording block -> %s", dir);
  /* Every bot now writes to the new block: compress the finished one's logs
   * (and a block a game over left behind) in the background. */
  if (oldDir[0] != '\0' && strcmp(oldDir, dir) != 0) {
    brainRecordCompressLogsAsync(oldDir);
  }
  brainRecordRunDeferredLogCompress();
}

/* Start a new game's recording at block 1: stamp the base timestamp (the game's
 * wall-clock start) and open debug_sessions/<baseTS>_1/. Called on the first
 * running tick of each game so lobby time is excluded and the timeline anchors
 * at tick 0. */
static void serverLifecycleStartBrainDebugSession(ServerSim *sim) {
  time_t t = time(NULL);
  struct tm tmv;
#ifdef _WIN32
  localtime_s(&tmv, &t);
#else
  localtime_r(&t, &tmv);
#endif
  strftime(s_braindbgBaseTS, sizeof(s_braindbgBaseTS), "%Y%m%d_%H%M%S", &tmv);

  /* Optional session label (e.g. "autotest") from WINBOLO_BRAINDBG_LABEL, so an
   * automated-test recording is self-identifying in the debug_sessions/ dir name
   * and in BrainTest's Load Session browser. Sanitized to [A-Za-z0-9_-]. */
  s_braindbgLabel[0] = '\0';
  const char *lbl = getenv("WINBOLO_BRAINDBG_LABEL");
  if (lbl && *lbl) {
    size_t j = 0;
    for (size_t i = 0; lbl[i] && j + 1 < sizeof(s_braindbgLabel); i++) {
      char c = lbl[i];
      if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-') {
        s_braindbgLabel[j++] = c;
      }
    }
    s_braindbgLabel[j] = '\0';
  }

  s_braindbgBlockNum = 1;
  serverLifecycleOpenBraindbgBlock(sim);
  braindbgTryPending(false);  /* an earlier game's blocks: see s_braindbgPending */
}

/* The network server's work that sits between two steps of the shared
 * lobby and round sequence (serverSimLocalTick). Each runs under the tick
 * mutex, on the tick that crosses its edge, before the sim step it names. */

/* Close the recording block the lifecycle opened, if one is open: finalize
 * the .btr so it is complete on disk, and give back the dir name the
 * lifecycle set. brainRecordEndGame keeps the name, and a dir still set on
 * the next round's first running tick reads as one the host named, which
 * would leave that round recording over this one. Clearing the flag makes
 * the next round open a fresh block. Called on every way out of the running
 * state: game over, the empty-server rotate and the empty reset. */
static void lifecycleCloseBraindbgBlock(void) {
  if (s_braindbgSessionOpen) {
    brainRecordEndGame();
    /* The bots can still write here until the next block opens, so its logs
     * are compressed then, or at shutdown. */
    brainRecordDeferLogCompress(brainRecordGetSessionDir());
    brainRecordSetSessionDir(NULL);
    transportUdpServerRecClose();
    s_braindbgSessionOpen = false;
    /* The game's blocks take their part names once the brains let go of
     * the last one: at the next game's block 1, or at shutdown. */
    braindbgQueueCurrentSeries();
  }
}

void serverLifecycleBraindbgFinishPending(void) {
  /* A server stopped mid-game (console quit, Ctrl-C) never ran the
   * game-over hook, so its game is still open: close it here. Its .btr is
   * already shut (brainRecordShutdown); this only queues the rename. */
  lifecycleCloseBraindbgBlock();
  braindbgTryPending(true);
}

/* Game ended → close this game's recording block (the map-rotate restart
 * re-enters running on a later tick and opens the next one). */
static void lifecycleBeforeGameOver(ServerSim *sim, void *ctx) {
  (void)sim;
  (void)ctx;
  lifecycleCloseBraindbgBlock();
}

/* Countdown finished — game started.  Reset per-client and per-slot
 * transport state before the RUNNING publish, so the codec encodes
 * PACKET_GAME_START against fresh queues. */
static void lifecycleBeforeGameStart(ServerSim *sim, void *ctx) {
  (void)ctx;
  transportUdpServerOnGameStart(sim);
}

/* Back from a round, before the lobby republish. */
static void lifecycleBeforeReturnToLobby(ServerSim *sim, void *ctx) {
  (void)ctx;
  /* Flush remaining WBN events (win, final kills, etc.) */
  winbolonetServerUpdate(serverSimGetNumPlayers(sim),
                         serverSimGetNumNeutralBases(sim),
                         serverSimGetNumNeutralPills(sim), TRUE);
  /* Pick next map from rotation if mapdir is configured */
  if (sim->mapDirFiles != NULL) {
    serverSimMapDirPickRandom(sim);
  }
  /* End the round's WBN session, upload the round log against the
   * just-quit key (WBN rejects uploads to an active session), then
   * register a fresh session for the next round. handleGameOver already
   * stashed the round's filename when the GAME_OVER phase fired; the
   * flush is a no-op when there's nothing pending or when WBN is offline.
   *
   * All three are queued for the worker rather than sent here. It sends
   * them in the order they were queued, which is the order WinBolo.net
   * needs — quit before the upload, upload before the key swap — and
   * none of the three costs this tick anything.
   *
   * The rotation window stays open. serverLifecycleWbnResult closes it
   * when the register result lands, and does the rekey broadcast and the
   * lock re-send there too. With no register queued there is no result
   * coming, so the window closes in the helper instead. A register
   * still out from the previous round defers all three until it
   * answers. */
  serverLifecycleQueueRotation(sim);
}

static const ServerSimLocalTickHooks s_localTickHooks = {
  NULL,
  lifecycleBeforeGameOver,
  lifecycleBeforeGameStart,
  lifecycleBeforeReturnToLobby,
};

/* WINBOLO_TICKPROF_LOG=<file> (log only, off when unset): one line per
 * running frame with that frame's wall-clock split, for profiling a real
 * game without the brain profiler. Columns: frame, game tick, whole tick
 * ms, serverSimTick ms (engine), brain dispatch ms, bot serial ms (prep +
 * input send), per-bot target ms and sim reserve ms (the target this frame's
 * thinks were given and the reserve it kept back for the non-brain work,
 * -brain-sim-reserve), then per bot "slot:think_ms:thinks:overruns". Whole minus the three parts is network and the
 * rest; whole minus brain is the non-brain ms the auto reserve measures.
 * Reads numbers the tick already measured; it changes nothing in the game. */
static FILE    *s_tickProf = NULL;
static bool     s_tickProfTried = false;
static uint32_t s_tickProfFrame = 0;

static void serverTickProfWrite(ServerSim *sim, double tickMs) {
  if (!s_tickProfTried) {
    const char *path = getenv("WINBOLO_TICKPROF_LOG");
    s_tickProfTried = true;
    if (path != NULL && path[0] != '\0') {
      s_tickProf = fopen(path, "w");
      if (s_tickProf != NULL) {
        setvbuf(s_tickProf, NULL, _IOFBF, 1 << 20);
        fprintf(s_tickProf, "# frame gametick tick_ms sim_ms brain_ms "
                "serial_ms target_ms reserve_ms slot:think_ms:thinks:overruns...\n");
      }
    }
  }
  if (s_tickProf == NULL) return;
  BotPoolStats ps;
  memset(&ps, 0, sizeof(ps));
  botManagerGetPoolStats(sim, &ps);
  fprintf(s_tickProf, "%u %u %.3f %.3f %.3f %.3f %.2f %.3f",
          (unsigned)s_tickProfFrame++, (unsigned)serverSimGetTick(sim),
          tickMs, s_lastSimMs, ps.lastBrainPhaseMs, ps.lastSerialMs,
          ps.lastTargetMs, ps.lastReserveMs);
  for (BYTE i = 0; i < MAX_TANKS; i++) {
    BotInfo bi;
    if (!botManagerGetBotInfo(sim, i, &bi) || !bi.hasBrain) continue;
    fprintf(s_tickProf, " %u:%.3f:%u:%u", (unsigned)i, bi.lastThinkMs,
            (unsigned)bi.thinkCount, (unsigned)bi.overrunCount);
  }
  fputc('\n', s_tickProf);
  if ((s_tickProfFrame % 250u) == 0u) fflush(s_tickProf);
}

void serverInstanceTick(ServerSim *sim) {
  /* Measure the entire tick wall-clock — outside the mutex acquire so
   * the EWMA captures contention wait time too. Single bottom-of-function
   * end measurement; the function has no early-return paths. */
  Uint64 tickStart = SDL_GetPerformanceCounter();
  /* The parts of this frame for the log_SlowTick record, in counts. Each
   * is a pair of counter reads round work the frame does anyway. */
  Uint64 partStart;
  Uint64 partRecv      = 0;
  Uint64 partLock      = 0;
  Uint64 partRecording = 0;
  Uint64 partSend      = 0;
  Uint64 partLocal     = 0;
  uint32_t frameTick   = serverSimGetTick(sim);

  trackerTime++;
  wbnTime++;

  partStart = SDL_GetPerformanceCounter();
  transportUdpServerDrainPunchQueue();
  partRecv += SDL_GetPerformanceCounter() - partStart;

  partStart = SDL_GetPerformanceCounter();
  threadsWaitForMutex();
  partLock += SDL_GetPerformanceCounter() - partStart;
  /* The frame's start, for the after-think GC that runs after all thinks
   * when bots are more than runners (it works up to 20 ms from here). */
  botManagerSetFrameStart(sim, tickStart);
  /* Reads sim state (player/base/pill counts, lobby phase) for the mDNS TXT
   * records, so it runs under the tick mutex to avoid a torn read. */
  transportUdpServerPollMdnsAdvertiser(sim);
  partStart = SDL_GetPerformanceCounter();
  /* Receive packets — queues inputs for both ticks */
  if (transportUdpServerHasRecvThread()) {
    transportUdpServerDrainRecvQueue(sim);
  } else {
    transportUdpServerRecv(sim);
  }
  /* The server's own Bot Host child: wait (a short time at most) for the
   * moves of its bots to the snapshot the last tick sent. */
  double lockWaitMs = 0.0;
  if (instanceAcceptRemoteClients) {
    lockWaitMs = transportUdpServerLockstepWait(sim);
  }

  /* Run deferred removals for slots force-disconnected mid-publish (control
   * queue overflow). Done here, after recv processing and outside any
   * publish, so serverSimRemovePlayer can safely fan its events out. */
  transportUdpServerDrainPendingRemovals(sim);
  partRecv += SDL_GetPerformanceCounter() - partStart;

  /* Hand back whatever the WinBolo.net worker finished since the last tick.
   * Alongside the removal drain above for the same reason: deferred work
   * that has to run on this thread, before the sim does. */
  winbolonetThreadDrainResults(serverLifecycleWbnResult, sim);

  ServerState preTickState = sim->state;
  partStart = SDL_GetPerformanceCounter();
  if (preTickState == serverStateRunning) {
    /* First running tick of this game → open a fresh recording session
     * (deferred from startup so lobby/countdown time is excluded and the
     * timeline anchors at this game's tick 0). Runs before serverSimBotTick so
     * DEBUG_SESSION_DIR is set before any bot thinks / brainRecordTick fires.
     *
     * A session dir the host already named wins, and the block machinery stays
     * out of its way entirely. winbolods never sets one before this point —
     * serverLifecycleOpenBraindbgBlock below is the only caller of
     * brainRecordSetSessionDir it has, and every way out of the running state
     * (the game-over hook, the empty-server rotate, the empty reset) and the
     * low-disk stop clear the dir it set through lifecycleCloseBraindbgBlock
     * — so this only holds off for a host that picked its own dir, such as a
     * test recording one run into a named session. Naming the dir means
     * owning the blocks and the low-disk stop as well; without this the first
     * running tick renamed the session out from under such a host and its
     * dir was left empty. */
    if (brainRecordIsEnabled() && !s_braindbgSessionOpen &&
        brainRecordGetSessionDir() == NULL) {
      /* First running tick of this game → open recording block 1, unless the
       * disk is already below the floor. */
      if (serverLifecycleFreeDiskBytes() < BRAINDBG_DISK_FLOOR_BYTES) {
        WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                        "brain_record: LOW DISK (<30 GB free) — recording NOT started");
        brainRecordSetEnabled(false);
      } else {
        serverLifecycleStartBrainDebugSession(sim);
        s_braindbgSessionOpen = true;
      }
    } else if (s_braindbgSessionOpen) {
      Uint64 nowMs = SDL_GetTicks();
      /* Low-disk abort (throttled): stop ALL debug writes so a long run can't
       * fill the disk. The server keeps running — only recording stops. */
      if (nowMs - s_braindbgLastDiskCheckMs >= BRAINDBG_DISK_CHECK_MS) {
        s_braindbgLastDiskCheckMs = nowMs;
        if (serverLifecycleFreeDiskBytes() < BRAINDBG_DISK_FLOOR_BYTES) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "brain_record: LOW DISK (<30 GB free) — stopping recording");
          lifecycleCloseBraindbgBlock();
          brainRecordSetEnabled(false);
          for (int i = 0; i < MAX_TANKS; i++) {
            if (serverSimIsBot(sim, (BYTE)i)) {
              serverSimBotExecLua(sim, (BYTE)i, "_G._PRINT2_ENABLED=false");
            }
          }
        }
      }
      /* Block roll: finalize the current block and open the next, seamlessly
       * (no game interruption), after s_braindbgBlockTicks engine ticks or
       * the 3-minute wall-clock cap, whichever comes first. */
      if (s_braindbgSessionOpen &&
          serverLifecycleBraindbgBlockDue(serverSimGetTick(sim) - s_braindbgBlockStartTick,
                                          s_braindbgBlockTicks,
                                          nowMs - s_braindbgBlockStartMs)) {
        s_braindbgBlockNum++;
        serverLifecycleOpenBraindbgBlock(sim);
        braindbgTryPending(false);
      }
    }
  }
  partRecording += SDL_GetPerformanceCounter() - partStart;

  /* The lobby and round sequence: the bot tick and sim tick with the
   * game-over edge in the running state; the sim tick, balance proposal,
   * countdown and game-start edges, return-to-lobby edge, slot heartbeat
   * and bot-config publishes in every other state. Shared with the browser
   * client's local tick so the two cannot drift. The network work that has
   * to sit between its steps rides in the hooks above; the work that
   * follows an edge is keyed off the edge it returns. */
  double simMs = 0.0;
  sim->tickPartBots      = 0;
  sim->tickPartScenario  = 0;
  sim->tickPartRecording = 0;
  partStart = SDL_GetPerformanceCounter();
  ServerLocalEdge edge = serverSimLocalTick(sim, transportUdpServerGetTickCount(),
                                            &s_localTickHooks, &simMs);
  partLocal = SDL_GetPerformanceCounter() - partStart;

  if (preTickState == serverStateRunning) {
    if (edge == serverLocalEdgeGameOver) {
      /* No-lobby map rotation: a win boots everyone and restarts a fresh
       * round here, inside the tick, so sim->state leaves gameOver before
       * the main loop's exit check observes it — the server never quits. */
      if (serverSimIsMapRotateEnabled(sim)) {
        serverLifecycleRotateRound(sim);
      }
    }
    partStart = SDL_GetPerformanceCounter();
    if (sim->state == serverStateRunning) {
      if (instanceAcceptRemoteClients) {
        transportUdpServerDrainEvents(sim);
      }
    }
    serverLifecycleRecordSimMs(simMs);
    /* Send snapshots only if still running */
    if (sim->state == serverStateRunning) {
      if (instanceAcceptRemoteClients) {
        transportUdpServerSend(sim);
        transportUdpServerLockstepArm(sim);
      }
    }
    partSend += SDL_GetPerformanceCounter() - partStart;
  } else {
    if (edge == serverLocalEdgeGameStart) {
      /* Notify WBN that we are now in-game */
      winbolonetSendLobbyStatus(FALSE);
      /* Send EVENT_PLAYER_JOIN for each connected WBN player */
      {
        BYTE pi;
        for (pi = 0; pi < MAX_TANKS; pi++) {
          if (sim->playerConnected[pi] &&
              winboloNetIsPlayerParticipant(pi)) {
            winbolonetAddEvent(WINBOLO_NET_EVENT_PLAYER_JOIN, TRUE,
                               pi, WINBOLO_NET_NO_PLAYER, FALSE, FALSE);
          }
        }
      }
      /* Force a snapshot to every client in the same tick as the
       * RUNNING publish. The running-state branch's periodic
       * transportUdpServerSend fires on the NEXT tick (~20ms), so
       * without this push the client receives CTRL_GAME_PHASE_RUNNING,
       * flips inLobby=false, and renders its (stale, round-1) MY_TANK
       * for a frame before the first authoritative snapshot lands.
       * serverSendSnapshot drains the per-client control queue into
       * the same packet, so RUNNING and the fresh tank state arrive
       * bundled — pairs with the client's hasPredictedTank=FALSE
       * reset on LOBBY to make that first snapshot run the init
       * branch (stocks, camera centre). */
      if (instanceAcceptRemoteClients) {
        partStart = SDL_GetPerformanceCounter();
        transportUdpServerSend(sim);
        partSend += SDL_GetPerformanceCounter() - partStart;
      }
    }

    /* Timeout check — not called via transportUdpServerSend() during lobby */
    partStart = SDL_GetPerformanceCounter();
    transportUdpServerCheckTimeouts(sim);
    partSend += SDL_GetPerformanceCounter() - partStart;
  }

  /* Auto-close / empty-rotation check — works in any state but game over.
   * The shared serverSimCheckAutoClose latches hadPlayersEver and fires once
   * the server has no human player after having had one; bots and
   * spectators do not count. In map-rotation mode an empty
   * server rotates to a fresh round instead of shutting down; otherwise
   * -autoclose forces a no-lobby shutdown (no players to return to a lobby
   * for). Skipped in game over because the shutdown this triggers is already
   * under way: the console loop only notices serverSimIsTerminalGameOver on
   * its next poll, and without the skip every tick until then re-enters
   * serverSimEnterGameOver and repeats its message. Skipped with
   * -pausewhenempty too: there the last human player leaving starts the
   * empty time below, and the quit or the rotation happens when it is up. */
  if (sim->state != serverStateGameOver &&
      !serverSimPauseWhenEmptyIsOn(sim) &&
      (sim->autoCloseOnEmpty || serverSimIsMapRotateEnabled(sim)) &&
      serverSimCheckAutoClose(sim)) {
    if (serverSimIsMapRotateEnabled(sim)) {
      serverSimConsoleMessage("Server empty - rotating to a new round.");
      /* This leaves the running state without the game-over hook, so the
       * recording block is closed here; the new round opens its own. */
      lifecycleCloseBraindbgBlock();
      serverLifecycleRotateRound(sim);
    } else {
      sim->lobbyEnabled = FALSE;
      sim->returnToLobbyReason = RETURN_REASON_SERVER_EMPTY;
      serverSimEnterGameOver(sim);
    }
  }

  /* -pausewhenempty on a no-lobby server: the empty time after the last
   * human player left a game that had one. The check above does not run
   * with it on, so this is where -autoclose and -maprotate act. When the
   * time is up, -autoclose (without -maprotate) quits the server the way
   * the check above does. Otherwise a new game starts the way the
   * empty-server rotation above starts one: the next -mapdir map with
   * -maprotate, the same map loaded again without it. The new game is at
   * tick 0 with no human player, so the next frame's serverSimPauseFrame
   * makes it wait. With -noemptyreset and no quit, the check pauses the
   * game where it stands and returns false. Empty here means no human
   * player, so bots playing on do not stop the count. The lobby empty
   * reset below needs a lobby and this needs none, so the two never both
   * run. */
  if (serverSimPauseWhenEmptyCheck(sim)) {
    if (serverSimPauseWhenEmptyQuits(sim)) {
      serverSimConsoleMessage("No human players. Closing the server.");
      sim->lobbyEnabled = FALSE;
      sim->returnToLobbyReason = RETURN_REASON_SERVER_EMPTY;
      serverSimEnterGameOver(sim);
    } else {
      serverSimConsoleMessage("No human players. Starting a new game.");
      /* As for the rotation above: no game-over hook on this path. */
      lifecycleCloseBraindbgBlock();
      serverLifecycleRotateRound(sim);
    }
  }

  /* Empty reset check — when enabled and no players are connected,
   * count down and reset to lobby with map reload after the timeout.
   * Skipped if autoCloseOnEmpty is active (it takes priority). */
  if (sim->emptyResetEnabled && !sim->autoCloseOnEmpty &&
      sim->lobbyEnabled &&
      sim->state != serverStateGameOver &&
      sim->state != serverStateLobby &&
      sim->state != serverStateCountdown &&
      serverSimCheckEmptyReset(sim)) {
    serverSimConsoleMessage("Empty reset timer expired. Resetting to lobby...");
    /* Empty-reset bypasses serverSimReturnToLobby, so open the WBN
     * session-rotation window here before the map pick below reports
     * the next round's map. Cleared after BeginSession installs the
     * new key. */
    sim->wbnSessionRotating = TRUE;
    /* Empty-reset fires from the running state without going through
     * GAME_OVER, so handleGameOver never stashed the in-flight round.
     * Do it here so the upload below picks it up. */
    roundLogStash();
    /* Empty-reset bypasses serverSimReturnToLobby, so the release of the
     * round's parked runners is this path's to make. A parked brain keeps
     * its state table, and the round it remembers is the one ending here. */
    botManagerReleaseParkedRunners(sim);
    /* The same for the recording block: no game-over hook on this path. */
    lifecycleCloseBraindbgBlock();
    /* And for the round's result for WinBolo.net, before the reset clears
     * what it reads. The rotation below posts it ahead of the quit. */
    serverSimReportGameOver(sim, RETURN_REASON_SERVER_EMPTY);
    serverSimResetGameWorld(sim);
    sim->state = serverStateLobby;
    sim->gameLength = sim->originalGameLength;
    serverSimScenarioApplyLobbyFixes(sim, false);
    sim->hadPlayersEver = FALSE;
    sim->emptyResetTicks = -1;
    /* Pick next map from rotation if mapdir is configured. The seats the
     * round fielded go back to the template's own lobby, as they do in
     * serverSimMapRotateRound (see the comment there): the server is empty,
     * so there is no host edit to keep. Where no map loads, the lobby is
     * the one it was and the flag goes back to what it said about it. */
    if (sim->mapDirFiles != NULL) {
      bool wasSeated = sim->scenarioLobbySeated;
      sim->scenarioLobbySeated = false;
      if (!serverSimMapDirPickRandom(sim)) {
        sim->scenarioLobbySeated = wasSeated;
      }
    }
    /* The bots that left because the server's Bot Host child was lost for
     * the game, after the scenario's seats of the new map. */
    serverSimReAddLostBots(sim);
    /* End the WBN session, upload the round's log against the just-
     * quit key, then begin a new session for the next round. Same
     * sandwich as the game-over → lobby site (see comment there). */
    /* Same queued rotation as the game-over → lobby site (see the comment
     * there). */
    serverLifecycleQueueRotation(sim);
    /* Empty-reset bypasses serverSimReturnToLobby, so the lobby phase
     * event is never published from the state machine. Publish it
     * explicitly so handleLobbyEnter fires and starts a fresh log for
     * the next round (mirroring serverSimReturnToLobby's tail). */
    {
      ControlEvent evt;
      memset(&evt, 0, sizeof(evt));
      serverSimFillGamePhaseEvent(sim, &evt);
      serverSimPublishControl(sim, &evt);
    }
    /* Push the freshly-reset map to every audience — same reasoning
     * as the serverSimReturnToLobby tail. The wire helper updates
     * the UDP server's cached compressed map / JOIN_ACCEPT / per-
     * client download tracking; the CTRL_LOBBY_MAP_CHANGE publish
     * fans through the bus so in-process subscribers reinstall via
     * boundServerSim. Empty-reset is usually a no-op for the wire
     * leg (no UDP clients at the moment the reset fires), but any
     * SP host or replay-log subscriber bound to this sim still
     * needs the event. */
    if (instanceAcceptRemoteClients) {
      transportUdpServerOnLobbyMapChange(sim);
    }
    {
      ControlEvent mapEvt;
      memset(&mapEvt, 0, sizeof(mapEvt));
      mapEvt.type = CTRL_LOBBY_MAP_CHANGE;
      serverSimPublishControl(sim, &mapEvt);
    }
  }

  threadsReleaseMutex();

  if (wbnTime > 100) {
    threadsWaitForMutex();
    /* Refresh the WBN lobby snapshot so server/update carries current
     * human/bot counts, then flush a deferred lobby_update if its rate
     * window has elapsed. */
    serverSimRefreshWbnLobbyInfo(sim);
    winbolonetServerUpdate(serverSimGetNumPlayers(sim), serverSimGetNumNeutralBases(sim), serverSimGetNumNeutralPills(sim), FALSE);
    serverSimWbnLobbyTick(sim);
    threadsReleaseMutex();
    wbnTime = 0;
  }

  if (trackerTime >= 6000 && instanceUseTracker) {
    transportUdpServerSendTrackerUpdate(sim, instanceTrackerAddr, instanceTrackerPort);
    trackerTime = 0;
  }

  if (instanceUseNatKeepalive && instanceUseTracker) {
    natKeepaliveTime++;
    if (natKeepaliveTime >= 1250) {
      transportUdpServerSendNatKeepalive(sim, instanceTrackerAddr, instanceTrackerPort);
      natKeepaliveTime = 0;
    }
  }

  if (instanceUseNatPortmap) {
    natPortMapRenewIfNeeded(&instancePortMap);
  }

  if (instanceUseNatPortmap && !natPortmapNotified && !natPortmapTimedOut) {
    if (instancePortMap.mapped) {
      /* First completion — point INFO_PACKET at the external address and
       * force a tracker refresh so the registered entry self-corrects in
       * one round trip instead of waiting up to ~120s for the next
       * periodic update. */
      transportUdpServerSetPublicAddress(instancePortMap.externalIp,
                                         instancePortMap.externalPort);
      if (instanceUseTracker && instanceTrackerAddr[0] != '\0') {
        transportUdpServerSendTrackerUpdate(sim, instanceTrackerAddr,
                                            instanceTrackerPort);
        trackerTime = 0;
      }
      natPortmapNotified = TRUE;
    } else if (++natPortmapWaitTicks >= NAT_PORTMAP_TIMEOUT_TICKS) {
      natPortmapTimedOut = TRUE;
    }
  }

  if (instanceUseNatPortmap && instanceUseTracker &&
      instanceTrackerAddr[0] != '\0') {
    if (++probeWaitTicks >= PROBE_SEND_INTERVAL_TICKS) {
      transportUdpServerSendPunchProbe(instanceTrackerAddr,
                                       instanceTrackerPort);
      probeWaitTicks = 0;
    }
    if (!probeReceived) {
      if (++probeReplyWaitTicks >= PROBE_TIMEOUT_TICKS) {
        probeTimedOut = TRUE;
      }
    }
    if (!probe6Received) {
      if (++probe6ReplyWaitTicks >= PROBE_TIMEOUT_TICKS) {
        probe6TimedOut = TRUE;
      }
    }
  }

  if (manualProbeState == MANUAL_PROBE_IN_PROGRESS) {
    if (++manualProbeWaitTicks >= MANUAL_PROBE_TIMEOUT_TICKS) {
      manualProbeState = MANUAL_PROBE_TIMEOUT;
    }
  }

  Uint64 tickEnd = SDL_GetPerformanceCounter();
  double freq = (double)SDL_GetPerformanceFrequency();
  double tickMs = (double)(tickEnd - tickStart) * 1000.0 / freq;
  serverLifecycleRecordTickMs(tickMs);
  if (preTickState == serverStateRunning) {
    serverLifecycleTickStatsAdd(tickMs, lockWaitMs);
  }
  if (preTickState == serverStateRunning && sim->state == serverStateRunning) {
    /* The sim reserve's frame sample: this frame's whole work (tickStart to
     * here; the sleep to the next 20 ms frame is outside this function)
     * minus its brain dispatch. Only a frame that ran the round, so the bot
     * tick and its lastBrainPhaseMs belong to this frame. The profile line
     * prints the target and reserve this frame's thinks used. */
    botManagerRecordFrameMs(sim, tickMs);
    serverTickProfWrite(sim, tickMs);
  }
  {
    Uint64 busy = tickEnd - tickStart;
    busy = (busy > partLock) ? busy - partLock : 0;
    serverLifecycleAddBusyNs((uint64_t)((double)busy * 1e9 / freq));
  }

  /* The log_SlowTick record, for a frame that took more than 20 ms or
   * started late. The sim part is the two simulation steps less the
   * scenario hook and the round log's tick, which run inside them. Out of
   * the running state no step is timed on its own, and the whole local
   * tick less the bots stands for it. */
  {
    SlowTickParts parts;
    double botsMs     = serverLifecycleCountsMs(sim->tickPartBots, freq);
    double scenarioMs = serverLifecycleCountsMs(sim->tickPartScenario, freq);
    double logMs      = serverLifecycleCountsMs(sim->tickPartRecording, freq);
    double stepsMs    = (preTickState == serverStateRunning)
                            ? simMs
                            : serverLifecycleCountsMs(partLocal, freq) - botsMs;
    parts.netRecv   = serverLifecycleCountsMs(partRecv, freq);
    parts.lockWait  = serverLifecycleCountsMs(partLock, freq);
    parts.bots      = botsMs;
    parts.sim       = stepsMs - scenarioMs - logMs;
    if (parts.sim < 0.0) {
      parts.sim = 0.0;
    }
    parts.scenario  = scenarioMs;
    parts.recording = serverLifecycleCountsMs(partRecording, freq) + logMs;
    parts.netSend   = serverLifecycleCountsMs(partSend, freq);
    /* A frame of a paused game adds no record. The pause is read here, at
     * the end of the frame, as the overrun check below reads it, so a pause
     * turned on or off in this frame's receive step counts as its state at
     * the end. That is right both ways: the frame that turned the pause on
     * ran no tick and wrote no entry, and the frame that turned it off ran
     * one. */
    serverLifecycleSlowTickCheck(frameTick, tickStart, tickEnd, freq,
                                 preTickState == serverStateRunning &&
                                     serverSimIsGamePaused(sim),
                                 &parts);
  }

  /* The overrun lines on the console, once a minute into the round and then
   * every five minutes, and the overrun record in the round log, every 30
   * seconds of the round. After the tick's own time is recorded, so they
   * include this frame and the work is not part of the time they report.
   * Only a frame that ran the round counts, so a frame of a paused game,
   * which ran no tick and wrote no log entry, does not. */
  if (preTickState == serverStateRunning && sim->state == serverStateRunning &&
      !serverSimIsGamePaused(sim)) {
    if (serverLifecycleCountRoundFrame()) {
      threadsWaitForMutex();
      serverLifecycleReportOverrunStats(sim);
      threadsReleaseMutex();
    }
  }
}

void serverInstanceReportClosingRound(ServerSim *sim) {
  if (sim == NULL) {
    return;
  }
  /* A round still running when the server closes has a result for
   * WinBolo.net too, and so has one the server ended outside the tick (an
   * emptied server with -autoclose), which never passed the game-over edge.
   * A round whose result was reported at the edge is not reported again,
   * and with no round running or just ended there is nothing to report. */
  serverSimReportGameOver(sim, sim->state == serverStateGameOver
                                 ? sim->returnToLobbyReason
                                 : RETURN_REASON_SHUTDOWN);
}

void serverInstanceShutdown(ServerSim *sim) {
  serverLifecycleTickStatsPrint();
  /* A second game hosted in this process must not see this game's last
   * frame as its frame before. */
  serverLifecycleSlowTickForget();
  if (s_tickProf != NULL) {
    fclose(s_tickProf);
    s_tickProf = NULL;
  }
  /* Unregister + free the live ring first, so nothing taps it during the rest
   * of teardown. NULL-safe — a no-op for a sim that never had a ring. */
  serverInstanceDestroySpectatorRing();
  if (instanceAcceptRemoteClients) {
    mpDiagLogEnable(0);
  }
  if (instanceUseNatPortmap) {
    natPortMapRelease(&instancePortMap);
  }
  if (instanceUseWbn) {
    /* winbolonetDestroy posts the result ahead of the session's quit. */
    serverInstanceReportClosingRound(sim);
    winbolonetDestroy(TRUE);
  }
  if (instanceAcceptRemoteClients) {
    transportUdpServerStopMdnsAdvertiser();
    transportUdpServerDestroy();
    /* The session's uploaded scripts go with the session. After the
     * transport, so no upload can land behind the emptying. */
    serverSimEmptyScriptSessionDir(sim);
  }
  botManagerDestroy(sim);
  /* -brain-debug: the bots are gone, so nothing writes the open block's logs
   * any more. Compress it with any block still waiting, and wait for all of
   * it before the process ends. */
  if (s_braindbgSessionOpen) {
    brainRecordDeferLogCompress(brainRecordGetSessionDir());
  }
  brainRecordFinishLogCompress();
  instanceAcceptRemoteClients = FALSE;
  instanceUseWbn = FALSE;
  instanceUseTracker = FALSE;
  instanceUseNatKeepalive = FALSE;
  instanceUseNatPortmap = FALSE;
  instanceUdpPort = 0;
  natPortmapWaitTicks = 0;
  natPortmapNotified  = FALSE;
  natPortmapTimedOut  = FALSE;
  probeWaitTicks       = 0;
  probeReplyWaitTicks  = 0;
  probeReceived        = FALSE;
  probeTimedOut        = FALSE;
  probeReflexiveIp[0]  = '\0';
  probeReflexivePort   = 0;
  probe6ReplyWaitTicks = 0;
  probe6Received       = FALSE;
  probe6TimedOut       = FALSE;
  probe6ReflexiveIp[0] = '\0';
  probe6ReflexivePort  = 0;
  manualProbeState     = MANUAL_PROBE_IDLE;
  manualProbeWaitTicks = 0;
}

bool serverInstanceIsNatPunchActive(void) {
  /* No mutex needed — these are plain bools written once at startup
   * / cleared once at shutdown. */
  return instanceUseNatKeepalive && instanceUseTracker;
}

void serverInstanceGetPortmapInfo(ServerPortmapInfo *out) {
  if (out == NULL) {
    return;
  }
  threadsWaitForMutex();
  if (!instanceUseNatPortmap) {
    out->status = SERVER_PORTMAP_DISABLED;
  } else if (instancePortMap.mapped) {
    /* libplum says we have a stable external mapping. Cross-check the
     * reflexive address against what the tracker reports — if they
     * differ, a NAT layer above libplum's gateway is rewriting our
     * port per destination (symmetric NAT) and the libplum mapping
     * is unreachable from third parties. */
    if (probeReceived &&
        (strcmp(probeReflexiveIp, instancePortMap.externalIp) != 0 ||
         probeReflexivePort != instancePortMap.externalPort)) {
      out->status = SERVER_PORTMAP_SYMMETRIC_NAT;
    } else {
      out->status = SERVER_PORTMAP_SUCCEEDED;
    }
  } else if (natPortmapTimedOut) {
    /* libplum gave up. Hole-punching is the fallback — viable iff the
     * tracker probe round-trips. */
    if (probeReceived) {
      out->status = SERVER_PORTMAP_HOLE_PUNCH_OK;
    } else if (probeTimedOut) {
      out->status = SERVER_PORTMAP_FAILED;
    } else {
      out->status = SERVER_PORTMAP_PENDING;
    }
  } else {
    out->status = SERVER_PORTMAP_PENDING;
  }
  /* No IPv4 path was found, but the probe sent over IPv6 came back: joiners
   * with IPv6 can reach the server. Any IPv4 outcome above stands as it is,
   * whether or not the IPv6 probe answered. */
  if (out->status == SERVER_PORTMAP_FAILED && probe6Received) {
    out->status = SERVER_PORTMAP_IPV6_OK;
  }
  out->internalPort   = instanceUdpPort;
  out->externalIp[0]  = '\0';
  out->externalPort   = 0;
  if (out->status == SERVER_PORTMAP_SUCCEEDED) {
    strncpy(out->externalIp, instancePortMap.externalIp,
            sizeof(out->externalIp) - 1);
    out->externalIp[sizeof(out->externalIp) - 1] = '\0';
    out->externalPort = instancePortMap.externalPort;
  } else if (out->status == SERVER_PORTMAP_IPV6_OK) {
    strncpy(out->externalIp, probe6ReflexiveIp,
            sizeof(out->externalIp) - 1);
    out->externalIp[sizeof(out->externalIp) - 1] = '\0';
    out->externalPort = probe6ReflexivePort;
  } else if (probeReceived) {
    strncpy(out->externalIp, probeReflexiveIp,
            sizeof(out->externalIp) - 1);
    out->externalIp[sizeof(out->externalIp) - 1] = '\0';
    out->externalPort = probeReflexivePort;
  }
  threadsReleaseMutex();
}

void serverInstanceRecordProbeReply(const char *reflexiveIp,
                                    unsigned short reflexivePort) {
  if (reflexiveIp == NULL) return;
  threadsWaitForMutex();
  strncpy(probeReflexiveIp, reflexiveIp, sizeof(probeReflexiveIp) - 1);
  probeReflexiveIp[sizeof(probeReflexiveIp) - 1] = '\0';
  probeReflexivePort  = reflexivePort;
  probeReceived       = TRUE;
  probeTimedOut       = FALSE;       /* mapping is alive; reset deadline */
  probeReplyWaitTicks = 0;
  if (manualProbeState == MANUAL_PROBE_IN_PROGRESS) {
    manualProbeState = MANUAL_PROBE_SUCCESS;
  }
  threadsReleaseMutex();
}

void serverInstanceRecordProbeReply6(const char *reflexiveIp,
                                     unsigned short reflexivePort) {
  if (reflexiveIp == NULL) return;
  threadsWaitForMutex();
  strncpy(probe6ReflexiveIp, reflexiveIp, sizeof(probe6ReflexiveIp) - 1);
  probe6ReflexiveIp[sizeof(probe6ReflexiveIp) - 1] = '\0';
  probe6ReflexivePort  = reflexivePort;
  probe6Received       = TRUE;
  probe6TimedOut       = FALSE;
  probe6ReplyWaitTicks = 0;
  /* The manual test asks whether the tracker can reach this server; an
   * answer over IPv6 is a yes, as the status it gives says. */
  if (manualProbeState == MANUAL_PROBE_IN_PROGRESS) {
    manualProbeState = MANUAL_PROBE_SUCCESS;
  }
  threadsReleaseMutex();
}

#if defined(WB_ENABLE_NETIMPAIR) && WB_ENABLE_NETIMPAIR
void serverInstanceTestSetPortmapState(bool useNatPortmap,
                                       const char *mappedIp,
                                       unsigned short mappedPort,
                                       bool portmapTimedOut,
                                       bool probesTimedOut) {
  threadsWaitForMutex();
  instanceUseNatPortmap = useNatPortmap;
  memset(&instancePortMap, 0, sizeof(instancePortMap));
  if (mappedIp != NULL) {
    instancePortMap.mapped = TRUE;
    strncpy(instancePortMap.externalIp, mappedIp,
            sizeof(instancePortMap.externalIp) - 1);
    instancePortMap.externalPort = mappedPort;
  }
  natPortmapTimedOut   = portmapTimedOut;
  probeReplyWaitTicks  = 0;
  probeReceived        = FALSE;
  probeTimedOut        = probesTimedOut;
  probeReflexiveIp[0]  = '\0';
  probeReflexivePort   = 0;
  probe6ReplyWaitTicks = 0;
  probe6Received       = FALSE;
  probe6TimedOut       = probesTimedOut;
  probe6ReflexiveIp[0] = '\0';
  probe6ReflexivePort  = 0;
  manualProbeState     = MANUAL_PROBE_IDLE;
  manualProbeWaitTicks = 0;
  threadsReleaseMutex();
}
#endif

void serverInstanceTriggerManualProbe(void) {
  threadsWaitForMutex();
  manualProbeState     = MANUAL_PROBE_IN_PROGRESS;
  manualProbeWaitTicks = 0;
  /* Force the periodic-probe block to fire on the next tick. The block
   * tests `++probeWaitTicks >= PROBE_SEND_INTERVAL_TICKS`, so setting
   * the counter to the threshold causes an immediate send. */
  probeWaitTicks = PROBE_SEND_INTERVAL_TICKS;
  threadsReleaseMutex();
}

ManualProbeState serverInstanceGetManualProbeState(void) {
  ManualProbeState s;
  threadsWaitForMutex();
  s = manualProbeState;
  threadsReleaseMutex();
  return s;
}
