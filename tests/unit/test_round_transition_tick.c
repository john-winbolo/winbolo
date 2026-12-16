/*
 * The round transition does not run WinBolo.net on the tick thread
 * (test_round_transition_tick.c).
 *
 * A round boundary used to do three HTTPS calls inside serverInstanceTick,
 * under the tick lock: server/quit, a multipart upload of the whole round's
 * log with a 60s timeout, and server/register. Every player in the lobby sat
 * through all three, and a slow WinBolo.net was enough to time them out with
 * nobody quitting.
 *
 * The transition now queues the three for the WinBolo.net worker and returns.
 * The worker sends them in the order they were queued, which is the order the
 * tracker requires — quit before the upload, upload before the key swap — and
 * the tail that needs the new key waits for the register's reply, which comes
 * back through winbolonetThreadDrainResults at the top of a later tick.
 *
 * What this case pins, driving a real lobby game over a loopback transport:
 *   - the tick that performs the transition returns in under 50ms
 *   - quit, upload and register are queued, in that order
 *   - the rotation window stays open and no rekey reaches the client while
 *     the register is still outstanding
 *   - delivering the register result closes the window and sends the rekey,
 *     within two pumps
 *
 * The third is the one that matters: it is what says the tail belongs to the
 * completion handler rather than to the tick that queued the work.
 *
 * The rekey is observed through the deferred-join arm the broadcast sets on
 * each rekeyed slot (wbnJoinArm, udp_server_wbn.c). It is the server-side
 * mark of "a rekey went out to this client", it is cleared here before the
 * transition so only a new one can set it, and nothing else arms it once the
 * slot has joined.
 *
 * The WinBolo.net stub (test_stubs.c) records what the lifecycle queued and
 * holds the register result until this test releases it, so the handoff
 * happens on the test's schedule rather than a live host's.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "client_sim.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* wbnSessionRotating, countdownTicks */
#include "server_sim_lifecycle.h"  /* serverSimEnterGameOver */
#include "server_lifecycle.h"      /* serverLifecycleSetRoundLogHooks */
#include "transport_udp.h"
#include "transport_udp_server_internal.h" /* udpServer */
#include "threads.h"
#include "../../src/winbolonet/winbolonet_core.h"   /* WINBOLONET_KEY_LEN */
#include "../../src/winbolonet/winbolonet_server.h" /* WbnGameResult */
#include "../../src/winbolonet/winbolonetthread.h"  /* winbolonetThreadAddUpload */
#include "test_harness.h"
#include "loopback_harness.h"

/* WinBolo.net stub surface, defined in test_stubs.c. */
extern bool     wbnStubRunning;
extern char     wbnStubServerKey[];
extern int      wbnStubJobCount;
extern char     wbnStubJobs[][16];
extern bool     wbnStubRegisterResultReady;
extern int      wbnStubApplyRegisterCalls;
extern bool     wbnStubApplyRegisterOk;
extern bool     wbnStubWorkerRefuses;
extern int      wbnStubEndSessionCalls;
extern int      wbnStubBeginSessionCalls;
extern bool     wbnStubBeginSessionOk;
extern int      wbnStubAnnounceCalls;
extern int           wbnStubGameOverCalls;
extern bool          wbnStubGameOverHeld;
extern WbnGameResult wbnStubLastGameOver;

/* A key for the finished round. transportUdpServerSendWbnRekey drops the
 * broadcast when the server holds no key, so the stub has to answer with one
 * for the rekey to be observable at all. */
#define RT_SERVER_KEY "0123456789abcdef0123456789abcdef"

/* A sanity bound on the transition tick, not the proof. WinBolo.net is fully
 * stubbed in this binary, so nothing here can do a real HTTPS call and the
 * tick would come in under this even if the transition still ran the three
 * calls inline. What actually pins the behaviour is the ordering of the three
 * queued jobs and the rotation window staying open until the register result
 * is delivered; the bound only catches a transition that started sleeping or
 * spinning on the tick. */
#define RT_TICK_MAX_MS 50.0

/* Round-log hooks. The dedicated-log module installs its own pair on a real
 * server; this is what its flush now does, which is what puts the upload
 * between the quit and the register. */
static int s_stashCalls = 0;

static void rtRoundLogStash(void) {
  s_stashCalls++;
}

static void rtRoundLogFlush(void) {
  winbolonetThreadAddUpload("round_transition_tick.log", wbnStubServerKey);
}

static bool rtStateIsRunning(LoopbackHarness *h, void *user) {
  (void)user;
  return serverSimGetState(h->sim) == serverStateRunning;
}

static bool rtStateIsLobby(LoopbackHarness *h, void *user) {
  (void)user;
  return serverSimGetState(h->sim) == serverStateLobby;
}

int run_round_transition_tick_does_not_block(void) {
  LoopbackHarness h;
  Uint64 freq = SDL_GetPerformanceFrequency();
  Uint64 started;
  double transitionMs = 0.0;
  int slot;
  int i;
  int transitionPump = -1;

  memset(&h, 0, sizeof(h));
  UT_ASSERT(loopbackHarnessStart(&h, "Rotator", /*lobbyMode*/ true, NULL,
                                 /*seed*/ 4242));

  /* Let the join settle and read back the slot the client landed in. */
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 400, NULL, NULL) > 0,
                "the client never finished joining");
  slot = clientSimGetMyPlayerNum(h.cs);
  UT_ASSERT_MSG(slot >= 0 && slot < MAX_TANKS,
                "the client has no server slot (got %d)", slot);
  UT_ASSERT_MSG(udpServer.clients[slot].connected,
                "slot %d is not connected on the server", slot);

  wbnStubRunning = TRUE;
  SDL_strlcpy(wbnStubServerKey, RT_SERVER_KEY, WINBOLONET_KEY_LEN);
  serverLifecycleSetRoundLogHooks(rtRoundLogStash, rtRoundLogFlush);

  /* Play a round: lobby -> countdown -> running. */
  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for game start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the game never reached the running state");

  /* The rekey broadcast only targets a slot that was WBN-verified last round,
   * and the join already armed this slot's deferred join. Set the one and
   * clear the other so the arm below can only come from a new rekey. */
  threadsWaitForMutex();
  udpServer.clients[slot].wbnWasVerified = true;
  udpServer.clients[slot].wbnJoin.pending = false;
  threadsReleaseMutex();

  wbnStubJobCount = 0;
  wbnStubApplyRegisterCalls = 0;
  wbnStubApplyRegisterOk = TRUE;
  wbnStubRegisterResultReady = FALSE;
  wbnStubAnnounceCalls = 0;
  s_stashCalls = 0;

  /* End the round and let the game-over countdown expire inside
   * serverInstanceTick, which is what runs the transition. */
  threadsWaitForMutex();
  serverSimEnterGameOver(h.sim);
  h.sim->countdownTicks = 1;
  threadsReleaseMutex();

  for (i = 0; i < 40 && transitionPump < 0; i++) {
    started = SDL_GetPerformanceCounter();
    loopbackHarnessPump(&h);
    if (wbnStubJobCount > 0) {
      transitionMs = (double)(SDL_GetPerformanceCounter() - started) * 1000.0 /
                     (double)freq;
      transitionPump = i;
    }
  }

  UT_ASSERT_MSG(transitionPump >= 0,
                "the round transition never ran: state %d, %d jobs queued",
                (int)serverSimGetState(h.sim), wbnStubJobCount);
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the game never reached the lobby");

  UT_ASSERT_MSG(transitionMs < RT_TICK_MAX_MS,
                "the transition tick took %.1fms, expected under %.1fms - the "
                "WinBolo.net calls are back on the tick thread",
                transitionMs, RT_TICK_MAX_MS);

  /* Queued, in the order WinBolo.net requires. */
  UT_ASSERT_MSG(wbnStubJobCount == 3,
                "the transition queued %d jobs, expected 3 (quit, upload, "
                "register)", wbnStubJobCount);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[0], "quit") == 0,
                "job 0 was '%s', expected 'quit'", wbnStubJobs[0]);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[1], "upload") == 0,
                "job 1 was '%s', expected 'upload'", wbnStubJobs[1]);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[2], "register") == 0,
                "job 2 was '%s', expected 'register'", wbnStubJobs[2]);

  /* Nothing that needs the new key may have happened yet. */
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);
  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 0,
                "the register result was applied %d times before the test "
                "delivered it", wbnStubApplyRegisterCalls);
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == TRUE,
                "the rotation window closed before the register result came "
                "back");
  UT_ASSERT_MSG(udpServer.clients[slot].wbnJoin.pending == false,
                "a rekey reached slot %d before the register result came back",
                slot);
  UT_ASSERT_MSG(wbnStubAnnounceCalls == 0,
                "server/announce was queued %d times before the register "
                "result came back", wbnStubAnnounceCalls);

  /* Deliver it: the handler owns everything that needed the new key. */
  wbnStubRegisterResultReady = TRUE;
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);

  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 1,
                "the register result was applied %d times, expected once",
                wbnStubApplyRegisterCalls);
  UT_ASSERT_MSG(wbnStubAnnounceCalls == 1,
                "server/announce was queued %d times after the register "
                "succeeded, expected once", wbnStubAnnounceCalls);
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == FALSE,
                "the register result must close the rotation window");
  UT_ASSERT_MSG(udpServer.clients[slot].wbnJoin.pending == true,
                "no rekey reached slot %d within two pumps of the register "
                "result", slot);

  serverLifecycleSetRoundLogHooks(NULL, NULL);
  wbnStubRunning = FALSE;
  wbnStubServerKey[0] = '\0';
  wbnStubJobCount = 0;
  wbnStubRegisterResultReady = FALSE;
  loopbackHarnessStop(&h);
  return 0;
}

/* A round that ends while the previous transition's register is still
 * unanswered must not queue a second quit and register. The quit would carry
 * the key the outstanding register is about to replace, ending a session
 * already ended and leaving the one it installs registered for good. The
 * lifecycle defers the rotation instead: when the register's result lands,
 * the handler quits the session it just installed, uploads that round's log
 * and registers again, and the window stays open until that second register
 * answers. No rekey goes out for the session that is quit straight away. */
int run_round_transition_during_rotation_deferred(void) {
  LoopbackHarness h;
  int slot;
  int i;

  memset(&h, 0, sizeof(h));
  UT_ASSERT(loopbackHarnessStart(&h, "Rotator", /*lobbyMode*/ true, NULL,
                                 /*seed*/ 4243));

  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 400, NULL, NULL) > 0,
                "the client never finished joining");
  slot = clientSimGetMyPlayerNum(h.cs);
  UT_ASSERT_MSG(slot >= 0 && slot < MAX_TANKS,
                "the client has no server slot (got %d)", slot);

  wbnStubRunning = TRUE;
  SDL_strlcpy(wbnStubServerKey, RT_SERVER_KEY, WINBOLONET_KEY_LEN);
  serverLifecycleSetRoundLogHooks(rtRoundLogStash, rtRoundLogFlush);

  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for game start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the first game never reached the running state");

  threadsWaitForMutex();
  udpServer.clients[slot].wbnWasVerified = true;
  udpServer.clients[slot].wbnJoin.pending = false;
  threadsReleaseMutex();

  wbnStubJobCount = 0;
  wbnStubApplyRegisterCalls = 0;
  wbnStubApplyRegisterOk = TRUE;
  wbnStubRegisterResultReady = FALSE;
  wbnStubAnnounceCalls = 0;
  s_stashCalls = 0;

  /* First round ends. Three jobs, register outstanding. */
  threadsWaitForMutex();
  serverSimEnterGameOver(h.sim);
  h.sim->countdownTicks = 1;
  threadsReleaseMutex();
  for (i = 0; i < 40 && wbnStubJobCount == 0; i++) loopbackHarnessPump(&h);
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the first round never reached the lobby");
  UT_ASSERT_MSG(wbnStubJobCount == 3,
                "the first transition queued %d jobs, expected 3",
                wbnStubJobCount);
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == TRUE,
                "the rotation window is not open after the first transition");

  /* Second round, played and ended with that register still unanswered. */
  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for the second start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the second game never reached the running state");
  threadsWaitForMutex();
  serverSimEnterGameOver(h.sim);
  h.sim->countdownTicks = 1;
  threadsReleaseMutex();
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 240, rtStateIsLobby, NULL) > 0,
                "the second round never reached the lobby");

  UT_ASSERT_MSG(wbnStubJobCount == 3,
                "the second transition queued %d jobs in total, expected the "
                "3 from the first: a quit now would name the key the "
                "outstanding register is about to replace", wbnStubJobCount);
  UT_ASSERT_MSG(h.sim->wbnRotateDeferred == TRUE,
                "the second transition was not deferred");
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == TRUE,
                "the rotation window closed with a register still out");
  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 0,
                "the register result was applied %d times before the test "
                "delivered it", wbnStubApplyRegisterCalls);

  /* The first register answers: its session is quit at once, that round's
   * log goes up, and the server registers again. Nothing rekeys yet. */
  wbnStubRegisterResultReady = TRUE;
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);
  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 1,
                "the first register result was applied %d times, expected "
                "once", wbnStubApplyRegisterCalls);
  UT_ASSERT_MSG(wbnStubJobCount == 6,
                "the deferred rotation queued %d jobs in total, expected 6",
                wbnStubJobCount);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[3], "quit") == 0,
                "job 3 was '%s', expected 'quit'", wbnStubJobs[3]);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[4], "upload") == 0,
                "job 4 was '%s', expected 'upload'", wbnStubJobs[4]);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[5], "register") == 0,
                "job 5 was '%s', expected 'register'", wbnStubJobs[5]);
  UT_ASSERT_MSG(h.sim->wbnRotateDeferred == FALSE,
                "the deferral was not cleared by running it");
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == TRUE,
                "the rotation window closed with the second register still "
                "out");
  UT_ASSERT_MSG(udpServer.clients[slot].wbnJoin.pending == false,
                "a rekey reached slot %d for a session that was quit at once",
                slot);
  UT_ASSERT_MSG(wbnStubAnnounceCalls == 0,
                "server/announce was queued %d times for a session that was "
                "quit at once", wbnStubAnnounceCalls);

  /* The second register answers: now the window closes and the rekey goes. */
  wbnStubRegisterResultReady = TRUE;
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);
  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 2,
                "the register results were applied %d times, expected 2",
                wbnStubApplyRegisterCalls);
  UT_ASSERT_MSG(wbnStubAnnounceCalls == 1,
                "server/announce was queued %d times after the second "
                "register, expected once", wbnStubAnnounceCalls);
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == FALSE,
                "the second register result must close the rotation window");
  UT_ASSERT_MSG(udpServer.clients[slot].wbnJoin.pending == true,
                "no rekey reached slot %d within two pumps of the second "
                "register result", slot);

  serverLifecycleSetRoundLogHooks(NULL, NULL);
  wbnStubRunning = FALSE;
  wbnStubServerKey[0] = '\0';
  wbnStubJobCount = 0;
  wbnStubRegisterResultReady = FALSE;
  loopbackHarnessStop(&h);
  return 0;
}

/* The worker is not running - winbolonetThreadCreate failed at boot and
 * nothing recreates it - so every queued post is refused. Without a fallback
 * the round would end with no quit, no upload and no register, and the
 * finished session would stay listed on WinBolo.net for good. The lifecycle
 * sends the three on the tick instead, in the same order, and runs the
 * register tail itself: the window closes and the rekey goes out without a
 * result to wait for.
 *
 * The stub refuses the queued forms the way a worker that was never created
 * does, and records the synchronous pair in the same job list, so the order
 * this reads is the order WinBolo.net is given. */
int run_round_transition_worker_down_sends_inline(void) {
  LoopbackHarness h;
  int slot;
  int i;
  int transitionPump = -1;

  memset(&h, 0, sizeof(h));
  UT_ASSERT(loopbackHarnessStart(&h, "Rotator", /*lobbyMode*/ true, NULL,
                                 /*seed*/ 4244));

  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 400, NULL, NULL) > 0,
                "the client never finished joining");
  slot = clientSimGetMyPlayerNum(h.cs);
  UT_ASSERT_MSG(slot >= 0 && slot < MAX_TANKS,
                "the client has no server slot (got %d)", slot);

  wbnStubRunning = TRUE;
  SDL_strlcpy(wbnStubServerKey, RT_SERVER_KEY, WINBOLONET_KEY_LEN);
  serverLifecycleSetRoundLogHooks(rtRoundLogStash, rtRoundLogFlush);

  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for game start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the game never reached the running state");

  threadsWaitForMutex();
  udpServer.clients[slot].wbnWasVerified = true;
  udpServer.clients[slot].wbnJoin.pending = false;
  threadsReleaseMutex();

  wbnStubJobCount = 0;
  wbnStubApplyRegisterCalls = 0;
  wbnStubApplyRegisterOk = TRUE;
  wbnStubRegisterResultReady = FALSE;
  wbnStubEndSessionCalls = 0;
  wbnStubBeginSessionCalls = 0;
  wbnStubBeginSessionOk = TRUE;
  wbnStubWorkerRefuses = TRUE;
  wbnStubAnnounceCalls = 0;
  s_stashCalls = 0;

  threadsWaitForMutex();
  serverSimEnterGameOver(h.sim);
  h.sim->countdownTicks = 1;
  threadsReleaseMutex();

  for (i = 0; i < 40 && transitionPump < 0; i++) {
    loopbackHarnessPump(&h);
    if (wbnStubJobCount > 0) {
      transitionPump = i;
    }
  }
  UT_ASSERT_MSG(transitionPump >= 0,
                "the round transition never ran: state %d",
                (int)serverSimGetState(h.sim));
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the game never reached the lobby");

  UT_ASSERT_MSG(wbnStubEndSessionCalls == 1,
                "the session was quit %d times on this thread, expected once",
                wbnStubEndSessionCalls);
  UT_ASSERT_MSG(wbnStubBeginSessionCalls == 1,
                "the next session was registered %d times on this thread, "
                "expected once", wbnStubBeginSessionCalls);
  UT_ASSERT_MSG(wbnStubJobCount == 3,
                "the transition sent %d posts, expected 3 (quit, upload, "
                "register)", wbnStubJobCount);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[0], "quit") == 0,
                "post 0 was '%s', expected 'quit'", wbnStubJobs[0]);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[1], "upload") == 0,
                "post 1 was '%s', expected 'upload' - WinBolo.net refuses a "
                "round log for a session that is still live", wbnStubJobs[1]);
  UT_ASSERT_MSG(strcmp(wbnStubJobs[2], "register") == 0,
                "post 2 was '%s', expected 'register'", wbnStubJobs[2]);

  /* No result is coming, so the tail cannot wait for one. */
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == FALSE,
                "the rotation window is still open with no register queued");
  UT_ASSERT_MSG(h.sim->wbnRegisterJob == 0,
                "the lifecycle is waiting on register job %u that was never "
                "queued", (unsigned)h.sim->wbnRegisterJob);
  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 0,
                "a queued register result was applied %d times with no job "
                "queued", wbnStubApplyRegisterCalls);
  UT_ASSERT_MSG(wbnStubAnnounceCalls == 1,
                "server/announce was asked for %d times after the "
                "synchronous register, expected once", wbnStubAnnounceCalls);
  loopbackHarnessPump(&h);
  UT_ASSERT_MSG(udpServer.clients[slot].wbnJoin.pending == true,
                "no rekey reached slot %d after the synchronous register",
                slot);

  serverLifecycleSetRoundLogHooks(NULL, NULL);
  wbnStubWorkerRefuses = FALSE;
  wbnStubBeginSessionOk = FALSE;
  wbnStubRunning = FALSE;
  wbnStubServerKey[0] = '\0';
  wbnStubJobCount = 0;
  wbnStubRegisterResultReady = FALSE;
  loopbackHarnessStop(&h);
  return 0;
}

/* A register that fails leaves no session and no bearer, so nothing may be
 * announced: the round transition runs as in the first case, but the stub
 * answers the register's result as a failure. The rotation window still
 * closes, and server/announce is never asked for. */
int run_round_transition_failed_register_no_announce(void) {
  LoopbackHarness h;
  int slot;
  int i;

  memset(&h, 0, sizeof(h));
  UT_ASSERT(loopbackHarnessStart(&h, "Rotator", /*lobbyMode*/ true, NULL,
                                 /*seed*/ 4245));

  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 400, NULL, NULL) > 0,
                "the client never finished joining");
  slot = clientSimGetMyPlayerNum(h.cs);
  UT_ASSERT_MSG(slot >= 0 && slot < MAX_TANKS,
                "the client has no server slot (got %d)", slot);

  wbnStubRunning = TRUE;
  SDL_strlcpy(wbnStubServerKey, RT_SERVER_KEY, WINBOLONET_KEY_LEN);
  serverLifecycleSetRoundLogHooks(rtRoundLogStash, rtRoundLogFlush);

  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for game start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the game never reached the running state");

  wbnStubJobCount = 0;
  wbnStubApplyRegisterCalls = 0;
  wbnStubApplyRegisterOk = FALSE;
  wbnStubRegisterResultReady = FALSE;
  wbnStubAnnounceCalls = 0;
  s_stashCalls = 0;

  threadsWaitForMutex();
  serverSimEnterGameOver(h.sim);
  h.sim->countdownTicks = 1;
  threadsReleaseMutex();
  for (i = 0; i < 40 && wbnStubJobCount == 0; i++) loopbackHarnessPump(&h);
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the game never reached the lobby");
  UT_ASSERT_MSG(wbnStubJobCount == 3,
                "the transition queued %d jobs, expected 3 (quit, upload, "
                "register)", wbnStubJobCount);

  wbnStubRegisterResultReady = TRUE;
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);

  UT_ASSERT_MSG(wbnStubApplyRegisterCalls == 1,
                "the register result was applied %d times, expected once",
                wbnStubApplyRegisterCalls);
  UT_ASSERT_MSG(h.sim->wbnSessionRotating == FALSE,
                "a failed register must still close the rotation window");
  UT_ASSERT_MSG(wbnStubAnnounceCalls == 0,
                "server/announce was queued %d times after a failed register",
                wbnStubAnnounceCalls);

  serverLifecycleSetRoundLogHooks(NULL, NULL);
  wbnStubApplyRegisterOk = TRUE;
  wbnStubRunning = FALSE;
  wbnStubServerKey[0] = '\0';
  wbnStubJobCount = 0;
  wbnStubRegisterResultReady = FALSE;
  loopbackHarnessStop(&h);
  return 0;
}

/* ── The round's result ahead of the quit ────────────────────────────────
 * The sim hands WinBolo.net the round's result where the round ends
 * (winbolonetServerSetGameOver), and the WinBolo.net module holds it and
 * posts it to server/game_over from the place that posts server/quit, ahead
 * of the quit: WinBolo.net works a game out at the quit and refuses a result
 * that arrives after it. What the cases below pin is the lifecycle's half:
 * that a result has been handed over by the time the lifecycle asks for the
 * quit, on every path that ends a round, and that a rotation which waits
 * for a register does not lose it.
 *
 * The stub models the module's half: a result handed over is held, and the
 * two quits record "game_over" ahead of "quit" when one is held, so the job
 * list reads in the order the real module sends. tests/wbn pins that order
 * for the real module against a listener. */

static bool rtStateIsGameOver(LoopbackHarness *h, void *user) {
  (void)user;
  return serverSimGetState(h->sim) == serverStateGameOver;
}

static void rtResetStubs(void) {
  wbnStubJobCount = 0;
  wbnStubApplyRegisterCalls = 0;
  wbnStubApplyRegisterOk = TRUE;
  wbnStubRegisterResultReady = FALSE;
  wbnStubEndSessionCalls = 0;
  wbnStubBeginSessionCalls = 0;
  wbnStubAnnounceCalls = 0;
  wbnStubGameOverCalls = 0;
  wbnStubGameOverHeld = FALSE;
  s_stashCalls = 0;
}

static void rtStopStubs(void) {
  serverLifecycleSetRoundLogHooks(NULL, NULL);
  wbnStubWorkerRefuses = FALSE;
  wbnStubBeginSessionOk = FALSE;
  wbnStubRunning = FALSE;
  wbnStubServerKey[0] = '\0';
  wbnStubJobCount = 0;
  wbnStubRegisterResultReady = FALSE;
  wbnStubGameOverCalls = 0;
  wbnStubGameOverHeld = FALSE;
}

/* Ends the running round inside the tick, the way a passed back-to-lobby
 * vote does, so the tick's own game-over edge runs; then cuts the game-over
 * hold short. Returns false when the round never ended. */
static bool rtEndRoundInTick(LoopbackHarness *h) {
  threadsWaitForMutex();
  h->sim->returnToLobbyReason = RETURN_REASON_MANUAL_VOTE;
  h->sim->returnToLobbyTicks = 1;
  threadsReleaseMutex();
  if (loopbackHarnessPumpUntil(h, 200, rtStateIsGameOver, NULL) <= 0) {
    return false;
  }
  threadsWaitForMutex();
  h->sim->countdownTicks = 1;
  threadsReleaseMutex();
  return true;
}

/* The four jobs of a rotation with a result, starting at job `first`. */
static int rtCheckRotationJobs(int first) {
  static const char *want[4] = { "game_over", "quit", "upload", "register" };
  int i;

  for (i = 0; i < 4; i++) {
    UT_ASSERT_MSG(strcmp(wbnStubJobs[first + i], want[i]) == 0,
                  "job %d was '%s', expected '%s' - the round's result has "
                  "to reach WinBolo.net ahead of the session's quit",
                  first + i, wbnStubJobs[first + i], want[i]);
  }
  return 0;
}

static int rtStartLobbyRound(LoopbackHarness *h, uint64_t seed) {
  memset(h, 0, sizeof(*h));
  UT_ASSERT(loopbackHarnessStart(h, "Rotator", /*lobbyMode*/ true, NULL, seed));
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(h, 400, NULL, NULL) > 0,
                "the client never finished joining");
  wbnStubRunning = TRUE;
  SDL_strlcpy(wbnStubServerKey, RT_SERVER_KEY, WINBOLONET_KEY_LEN);
  serverLifecycleSetRoundLogHooks(rtRoundLogStash, rtRoundLogFlush);
  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(h),
                "the client's slot was never ready for game start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(h, 600, rtStateIsRunning, NULL) > 0,
                "the game never reached the running state");
  rtResetStubs();
  return 0;
}

/* A round that ends in the tick: the edge hands the result over, and the
 * return to the lobby queues it ahead of the quit. */
int run_round_transition_game_over_ahead_of_quit(void) {
  LoopbackHarness h;

  if (rtStartLobbyRound(&h, 4246) != 0) return 1;

  UT_ASSERT_MSG(rtEndRoundInTick(&h), "the round never ended");
  UT_ASSERT_MSG(wbnStubGameOverCalls == 1 && wbnStubGameOverHeld == TRUE,
                "the game-over edge handed over %d results, expected 1",
                wbnStubGameOverCalls);
  UT_ASSERT_MSG(wbnStubLastGameOver.reason == wbnGameOverVoteLobby,
                "the result's reason is %d, expected vote_lobby",
                (int)wbnStubLastGameOver.reason);
  UT_ASSERT_MSG(wbnStubLastGameOver.numStays == 1 &&
                strcmp(wbnStubLastGameOver.stays[0].name, "Rotator") == 0 &&
                wbnStubLastGameOver.stays[0].left == FALSE,
                "the result does not list the one player as there at the end");
  UT_ASSERT_MSG(wbnStubJobCount == 0,
                "%d jobs were queued during the game-over hold, expected none",
                wbnStubJobCount);

  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the game never reached the lobby");
  UT_ASSERT_MSG(wbnStubJobCount == 4,
                "the transition queued %d jobs, expected 4 (game_over, quit, "
                "upload, register)", wbnStubJobCount);
  if (rtCheckRotationJobs(0) != 0) return 1;
  UT_ASSERT_MSG(wbnStubGameOverHeld == FALSE,
                "the result is still held after the quit was queued");

  rtStopStubs();
  loopbackHarnessStop(&h);
  return 0;
}

/* The same with the worker down: the lifecycle sends the rotation on its
 * own thread, and the result still goes first. */
int run_round_transition_worker_down_game_over_first(void) {
  LoopbackHarness h;

  if (rtStartLobbyRound(&h, 4247) != 0) return 1;
  wbnStubBeginSessionOk = TRUE;
  wbnStubWorkerRefuses = TRUE;

  UT_ASSERT_MSG(rtEndRoundInTick(&h), "the round never ended");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the game never reached the lobby");
  UT_ASSERT_MSG(wbnStubEndSessionCalls == 1,
                "the session was quit %d times on this thread, expected once",
                wbnStubEndSessionCalls);
  UT_ASSERT_MSG(wbnStubJobCount == 4,
                "the transition sent %d posts, expected 4 (game_over, quit, "
                "upload, register)", wbnStubJobCount);
  if (rtCheckRotationJobs(0) != 0) return 1;

  rtStopStubs();
  loopbackHarnessStop(&h);
  return 0;
}

/* A round that ends while the previous rotation's register is unanswered:
 * the rotation is deferred, the result waits with it, and when the register
 * lands the result goes out ahead of the deferred quit. */
int run_round_transition_deferred_keeps_game_over(void) {
  LoopbackHarness h;

  if (rtStartLobbyRound(&h, 4248) != 0) return 1;

  /* First round: four jobs, register outstanding. */
  UT_ASSERT_MSG(rtEndRoundInTick(&h), "the first round never ended");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the first round never reached the lobby");
  UT_ASSERT_MSG(wbnStubJobCount == 4,
                "the first transition queued %d jobs, expected 4",
                wbnStubJobCount);
  if (rtCheckRotationJobs(0) != 0) return 1;

  /* Second round, played and ended with that register still unanswered. */
  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for the second start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the second game never reached the running state");
  UT_ASSERT_MSG(rtEndRoundInTick(&h), "the second round never ended");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 240, rtStateIsLobby, NULL) > 0,
                "the second round never reached the lobby");

  UT_ASSERT_MSG(h.sim->wbnRotateDeferred == TRUE,
                "the second transition was not deferred");
  UT_ASSERT_MSG(wbnStubJobCount == 4,
                "the deferred transition queued jobs: %d in total, expected "
                "the 4 from the first", wbnStubJobCount);
  UT_ASSERT_MSG(wbnStubGameOverCalls == 2 && wbnStubGameOverHeld == TRUE,
                "the second round's result is not held while its rotation "
                "waits (%d handed over, held %d)", wbnStubGameOverCalls,
                (int)wbnStubGameOverHeld);

  /* The register answers: the deferred rotation runs, result first. */
  wbnStubRegisterResultReady = TRUE;
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);
  UT_ASSERT_MSG(wbnStubJobCount == 8,
                "the deferred rotation queued %d jobs in total, expected 8",
                wbnStubJobCount);
  if (rtCheckRotationJobs(4) != 0) return 1;
  UT_ASSERT_MSG(wbnStubGameOverHeld == FALSE,
                "the result is still held after the deferred quit was queued");

  rtStopStubs();
  loopbackHarnessStop(&h);
  return 0;
}

/* An empty lobby server resetting from a running round. No game-over edge
 * is passed on this path, so the reset hands the result over itself, with
 * the player who left in it. */
int run_round_transition_empty_reset_reports(void) {
  LoopbackHarness h;
  int i;

  if (rtStartLobbyRound(&h, 4249) != 0) return 1;

  /* Everyone goes. roundHadHuman is cleared so the tick does not end the
   * round as abandoned first: this is a round the empty reset gets to, one
   * that never saw a human play. */
  threadsWaitForMutex();
  h.sim->emptyResetEnabled = TRUE;
  h.sim->emptyResetMinutes = 0;
  transportUdpServerDisconnectAll(h.sim);
  h.sim->roundHadHuman = false;
  threadsReleaseMutex();

  for (i = 0; i < 40 && wbnStubJobCount == 0; i++) loopbackHarnessPump(&h);

  UT_ASSERT_MSG(serverSimGetState(h.sim) == serverStateLobby,
                "the empty reset did not return the server to its lobby "
                "(state %d)", (int)serverSimGetState(h.sim));
  UT_ASSERT_MSG(wbnStubGameOverCalls == 1,
                "the empty reset handed over %d results, expected 1",
                wbnStubGameOverCalls);
  UT_ASSERT_MSG(wbnStubLastGameOver.reason == wbnGameOverServerEmpty &&
                wbnStubLastGameOver.numWinnerTeams == 0,
                "the result is reason %d with %d winner(s), expected "
                "server_empty with none", (int)wbnStubLastGameOver.reason,
                (int)wbnStubLastGameOver.numWinnerTeams);
  UT_ASSERT_MSG(wbnStubLastGameOver.numStays == 1 &&
                strcmp(wbnStubLastGameOver.stays[0].name, "Rotator") == 0 &&
                wbnStubLastGameOver.stays[0].left == TRUE,
                "the player who left is not in the result as a leaver");
  UT_ASSERT_MSG(wbnStubJobCount == 4,
                "the reset queued %d jobs, expected 4", wbnStubJobCount);
  if (rtCheckRotationJobs(0) != 0) return 1;

  rtStopStubs();
  loopbackHarnessStop(&h);
  return 0;
}

/* A map-rotation server with no lobby, emptied: it rotates to a new round
 * without a game-over edge, and the rotation hands the old round's result
 * over before it resets the world. */
int run_round_transition_empty_rotation_reports(void) {
  LoopbackHarness h;
  int i;

  memset(&h, 0, sizeof(h));
  UT_ASSERT(loopbackHarnessStart(&h, "Rotator", /*lobbyMode*/ false, NULL,
                                 /*seed*/ 4250));
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 400, NULL, NULL) > 0,
                "the client never finished joining");
  UT_ASSERT_MSG(serverSimGetState(h.sim) == serverStateRunning,
                "setup: the server with no lobby is not running");

  wbnStubRunning = TRUE;
  SDL_strlcpy(wbnStubServerKey, RT_SERVER_KEY, WINBOLONET_KEY_LEN);
  serverLifecycleSetRoundLogHooks(rtRoundLogStash, rtRoundLogFlush);
  rtResetStubs();

  /* Rotation on, and a few frames so the empty check has seen the player. */
  threadsWaitForMutex();
  serverSimSetMapRotate(h.sim, true);
  threadsReleaseMutex();
  for (i = 0; i < 5; i++) loopbackHarnessPump(&h);
  UT_ASSERT_MSG(h.sim->hadPlayersEver == TRUE,
                "setup: the empty check never saw the player");
  UT_ASSERT_MSG(h.sim->roundStayCount == 1,
                "setup: the join during the round started %d stays, expected 1",
                (int)h.sim->roundStayCount);
  UT_ASSERT_MSG(wbnStubJobCount == 0, "setup: jobs were queued early");

  threadsWaitForMutex();
  transportUdpServerDisconnectAll(h.sim);
  threadsReleaseMutex();
  for (i = 0; i < 40 && wbnStubJobCount == 0; i++) loopbackHarnessPump(&h);

  UT_ASSERT_MSG(wbnStubGameOverCalls == 1,
                "the rotation handed over %d results, expected 1",
                wbnStubGameOverCalls);
  UT_ASSERT_MSG(wbnStubLastGameOver.reason == wbnGameOverServerEmpty,
                "the result's reason is %d, expected server_empty",
                (int)wbnStubLastGameOver.reason);
  UT_ASSERT_MSG(wbnStubLastGameOver.numStays == 1 &&
                strcmp(wbnStubLastGameOver.stays[0].name, "Rotator") == 0 &&
                wbnStubLastGameOver.stays[0].left == TRUE,
                "the player who left is not in the result as a leaver");
  UT_ASSERT_MSG(wbnStubJobCount == 4,
                "the rotation queued %d jobs, expected 4", wbnStubJobCount);
  if (rtCheckRotationJobs(0) != 0) return 1;
  /* The new round has begun: nobody in it, and nothing reported for it. */
  UT_ASSERT_MSG(serverSimGetState(h.sim) == serverStateRunning &&
                h.sim->roundStayCount == 0 &&
                h.sim->roundResultReported == false,
                "the rotation did not leave a fresh running round");

  rtStopStubs();
  serverSimSetMapRotate(h.sim, false);
  loopbackHarnessStop(&h);
  return 0;
}

/* The server closing. With a round running the result is "shutdown"; with a
 * round the server ended outside the tick (an emptied -autoclose server) it
 * is the reason that was recorded; a round reported at the edge and a lobby
 * hand over nothing more. */
int run_round_transition_closing_reports(void) {
  LoopbackHarness h;

  if (rtStartLobbyRound(&h, 4251) != 0) return 1;

  threadsWaitForMutex();
  serverInstanceReportClosingRound(h.sim);
  serverInstanceReportClosingRound(h.sim);
  threadsReleaseMutex();
  UT_ASSERT_MSG(wbnStubGameOverCalls == 1,
                "closing a running round handed over %d results, expected 1",
                wbnStubGameOverCalls);
  UT_ASSERT_MSG(wbnStubLastGameOver.reason == wbnGameOverShutdown &&
                wbnStubLastGameOver.numStays == 1 &&
                wbnStubLastGameOver.stays[0].left == FALSE,
                "the result is not shutdown with the player still there");

  /* Back to a lobby: nothing to report from there. */
  UT_ASSERT_MSG(rtEndRoundInTick(&h), "the round never ended");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rtStateIsLobby, NULL) > 0,
                "the game never reached the lobby");
  UT_ASSERT_MSG(wbnStubGameOverCalls == 1,
                "a round already reported was reported again at its edge");
  threadsWaitForMutex();
  serverInstanceReportClosingRound(h.sim);
  threadsReleaseMutex();
  UT_ASSERT_MSG(wbnStubGameOverCalls == 1,
                "closing from a lobby handed over a result");

  /* A second round, ended the way the emptied -autoclose server ends one:
   * outside the tick, so no edge runs. */
  wbnStubRegisterResultReady = TRUE;
  loopbackHarnessPump(&h);
  loopbackHarnessPump(&h);
  UT_ASSERT_MSG(loopbackHarnessTriggerGameStart(&h),
                "the client's slot was never ready for the second start");
  UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 600, rtStateIsRunning, NULL) > 0,
                "the second game never reached the running state");
  threadsWaitForMutex();
  h.sim->returnToLobbyReason = RETURN_REASON_SERVER_EMPTY;
  serverSimEnterGameOver(h.sim);
  serverInstanceReportClosingRound(h.sim);
  threadsReleaseMutex();
  UT_ASSERT_MSG(wbnStubGameOverCalls == 2,
                "closing after a game over outside the tick handed over %d "
                "results in all, expected 2", wbnStubGameOverCalls);
  UT_ASSERT_MSG(wbnStubLastGameOver.reason == wbnGameOverServerEmpty,
                "the result's reason is %d, expected server_empty",
                (int)wbnStubLastGameOver.reason);

  rtStopStubs();
  loopbackHarnessStop(&h);
  return 0;
}
