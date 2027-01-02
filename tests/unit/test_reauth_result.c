/*
 * A re-authentication's client/verify is off the tick thread
 * (test_reauth_result.c).
 *
 * transportUdpServerHandleWbnReauth used to call client/verify inline: one
 * HTTPS round trip, up to 30 s of it, inside serverInstanceTick and under the
 * tick lock. After a rekey every WBN player re-auths at once, so a slow
 * WinBolo.net stopped the whole game.
 *
 * It now captures the slot, queues the verify for the WinBolo.net worker and
 * returns. The reply comes back through winbolonetThreadDrainResults at the
 * top of a later tick, and udpServerApplyReauthResult does the stamping the
 * reauth used to do: the flags, the deferred PLAYER_JOIN, the lobby publish
 * and the provisional-claim resolve, plus the write of the slot's WinBolo.net
 * key that the verify call itself used to do.
 *
 * What these two cases pin:
 *
 *   reauth_result_after_slot_reuse_discarded — the slot can be freed and
 *     handed to somebody else while the verify is out. A result whose connId
 *     no longer matches the slot's is dropped, with one log line, before
 *     anything reads or writes the slot. Stamping a new player with the
 *     previous occupant's identity is the failure this check exists to
 *     prevent, and it is not observable any other way: the wire looks the
 *     same either way.
 *
 *   reauth_result_stamps_slot — the happy path end to end over the loopback
 *     transport. The tick the REAUTH lands on queues the verify and stamps
 *     nothing; delivering a success result stamps the slot, fires the
 *     deferred join exactly once, and settles the provisional name claim.
 *
 * The other three are the anonymous fallback's side of it. A slot with a
 * deferred PLAYER_JOIN owed announces it un-keyed once the grace window
 * elapses, and the verify result announces it keyed. Those are different
 * events, not duplicates: winbolonetAddEvent resolves the slot's key when it
 * is called and winbolonetServerUpdate leaves player_a out when that key is
 * empty, so one names the account and one names nobody. Exactly one may go
 * out, and while a verify can still answer it is the verify's to make —
 * publishing the fallback's would leave the account with keyed kills, wins
 * and a leave against no join.
 *
 *   reauth_result_outruns_grace_stamps_once — the grace elapses with a verify
 *     still out. Nothing is announced while it can still answer; the success
 *     then announces once, keyed.
 *
 *   reauth_result_failure_releases_anonymous_join — same, but the verify
 *     refuses. The slot is not stamped and the fallback announces un-keyed,
 *     which is what it would have done with no verify at all.
 *
 *   reauth_result_lost_still_announces — the result never arrives. The hold
 *     has an absolute deadline (WBN_REAUTH_HOLD_TICKS) so a lost reply cannot
 *     take the announcement with it: past it the fallback announces un-keyed,
 *     once. This is the case that stops the fix turning a duplicate join into
 *     a missing one.
 *
 * The web cases at the end are the join-code route: its player_key stored
 * for guest and account alike, the guest stamp, a WinBolo.net name another
 * slot already holds, the refused rename, the keep-alive that verifies the
 * kept code again, and the verify each session rotation queues for the new
 * game's key.
 *
 * The recorded cases follow a sign-in into the recording and out of
 * wbvsummary: in the lobby, in the round, and for a web slot across a return
 * to the lobby.
 *
 * Keyed versus un-keyed is read off wbnStubLastJoinKey, which the stub's
 * event spy fills from the slot's key at publish time the way the real
 * winbolonetAddEvent does.
 *
 * The WinBolo.net stub (test_stubs.c) records the enqueue, holds the reply
 * until the test releases it, and decides what it says. Its verify answers
 * FALSE by default, which is what the old synchronous stub always answered,
 * so the success body here is the first test to reach it.
 *
 * Log capture is SDL_SetLogOutputFunction, as test_hitch_logged.c does it.
 * test_main.c has already opened every category to WARN, so the discard line
 * reaches the sink.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "client_sim.h"
#include "client_net.h"            /* clientSimGetConnectState */
#include "client_connect_state.h"  /* CLIENT_CONNECT_CONNECTED */
#include "client_command.h"
#include "game_sim.h"
#include "players.h"
#include "server_sim.h"
#include "server_sim_lifecycle.h"
#include "transport_udp.h"
#include "transport_udp_server_internal.h"  /* udpServer,
                                             * WBN_JOIN_REGISTER_GRACE_TICKS */
#include "threads.h"
#include "everard_map.h"
#include "../../src/winbolonet/winbolonet_core.h"   /* WINBOLONET_KEY_LEN */
#include "../../src/common/wb_log.h"
#include "playername_validate.h"  /* playerNameCompare */
#include "log.h"                /* the recording of a reauth */
#include "cJSON.h"
#include "lv_summary.h"         /* lvSummaryRun: what wbvsummary says of it */
#include "test_harness.h"
#include "loopback_harness.h"

/* WinBolo.net stub surface, defined in test_stubs.c. */
extern bool     wbnStubRunning;
extern char     wbnStubServerKey[];
extern char     wbnStubPlayerKey[][WINBOLONET_KEY_LEN];
extern int      wbnStubJoinEventCalls;
extern uint16_t wbnStubJoinEventMask;
extern char     wbnStubLastJoinKey[];
extern int      wbnStubJoinCodeQueueCalls;
extern char     wbnStubJoinCodeLast[];
extern int      wbnStubApplyJoinCodeCalls;
extern bool     wbnStubJoinCodeOk;
extern bool     wbnStubJoinCodeLoggedIn;
extern char     wbnStubJoinCodeName[];
extern char     wbnStubJoinCodeCountry[];
extern int      wbnStubVerifyQueueCalls;
extern uint32_t wbnStubVerifyJobId;
extern char     wbnStubVerifyLastKey[];
extern char     wbnStubVerifyLastName[];
extern bool     wbnStubVerifyResultReady;
extern int      wbnStubApplyVerifyCalls;
extern bool     wbnStubVerifyOk;
extern int      wbnStubVerifyResultStatus;
extern char     wbnStubJoinCodePlayerKey[];
extern int      wbnStubLeaveCalls;
extern char     wbnStubLastLeaveKey[];

/* A session key for the stub to hold. The queue path checks nothing here, but
 * a server with no key is not a server anyone re-auths against. */
#define RR_SERVER_KEY "0123456789abcdef0123456789abcdef"

/* The key the server holds after a session rotation. */
#define RR_SERVER_KEY_NEXT "abcdef0123456789abcdef0123456789"

/* The token the client presents. Its only job is to be non-empty and to come
 * back out of the stub unchanged, which is how the capture is observed. */
#define RR_TOKEN "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"

/* The bare name a provisional claim is waiting to be promoted to. */
#define RR_DESIRED_NAME "Reauther"

/* The name the client joins under. It must be one the server will accept:
 * playerNameValidate reserves the -unverified suffix (rule 8,
 * PLAYER_NAME_ERR_RESERVED_SUFFIX) because that form is the server's own, and
 * serverHandleJoinRequest turns a name carrying it away with a JOIN_REJECT
 * before any other check. The temp name a provisional claim really wears is
 * built server-side by playerNameMakeUnverifiedSuffix and never comes off the
 * wire, so a joiner cannot ask for one. */
#define RR_JOIN_NAME "Provisional"

/* Pumps allowed for the join to converge. The map download dominates it, which
 * is why the clean-path loopback cases budget this much (loopback_quit_keeps_
 * peer 2000, loopback_hitch_recovers 4000) rather than a couple of hundred. */
#define RR_CONNECT_PUMPS 2000

/* Clear everything the stub carries between cases so neither case can read
 * the other's leavings. */
static void rrResetStub(void) {
    int i;
    wbnStubVerifyQueueCalls  = 0;
    wbnStubVerifyJobId       = 0;
    wbnStubVerifyResultReady = FALSE;
    wbnStubApplyVerifyCalls  = 0;
    wbnStubVerifyOk          = FALSE;
    wbnStubJoinEventCalls    = 0;
    wbnStubJoinEventMask     = 0;
    wbnStubLastJoinKey[0]    = '\0';
    wbnStubJoinCodeQueueCalls = 0;
    wbnStubApplyJoinCodeCalls = 0;
    wbnStubJoinCodeOk         = FALSE;
    wbnStubJoinCodeLoggedIn   = FALSE;
    wbnStubJoinCodeLast[0]    = '\0';
    wbnStubJoinCodeName[0]    = '\0';
    wbnStubJoinCodeCountry[0] = '\0';
    wbnStubJoinCodePlayerKey[0] = '\0';
    wbnStubVerifyResultStatus = 200;
    wbnStubLeaveCalls         = 0;
    wbnStubLastLeaveKey[0]    = '\0';
    wbnStubVerifyLastKey[0]  = '\0';
    wbnStubVerifyLastName[0] = '\0';
    for (i = 0; i < MAX_TANKS; i++) {
        wbnStubPlayerKey[i][0] = '\0';
    }
}

/* ---------------------------------------------------------------- */
/* Log capture                                                       */
/* ---------------------------------------------------------------- */

static int                   s_netWarnings;
static char                  s_lastWarning[512];
static SDL_LogOutputFunction s_prevSink;
static void                 *s_prevSinkData;

static void SDLCALL rrSink(void *userdata, int category,
                           SDL_LogPriority priority, const char *message) {
    (void)userdata;
    if (category == WB_LOG_CAT_NET && priority == SDL_LOG_PRIORITY_WARN) {
        s_netWarnings++;
        if (message != NULL) {
            SDL_strlcpy(s_lastWarning, message, sizeof(s_lastWarning));
        }
    }
}

static void rrCaptureBegin(void) {
    s_netWarnings = 0;
    s_lastWarning[0] = '\0';
    SDL_GetLogOutputFunction(&s_prevSink, &s_prevSinkData);
    SDL_SetLogOutputFunction(rrSink, NULL);
}

static void rrCaptureEnd(void) {
    SDL_SetLogOutputFunction(s_prevSink, s_prevSinkData);
}

/* ================================================================ */
/* The discard path                                                  */
/* ================================================================ */

/* Drive the reauth against a bare sim with the transport's client table
 * seeded by hand: the case is about what the handler does with a result, and
 * a real connection cannot be recycled to order. */
int run_reauth_result_after_slot_reuse_discarded(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim;
    const BYTE slot = 1;
    const uint64_t joinedConnId = 0x00000000deadbeefULL;
    const uint64_t reusedConnId = 0x0000000012345678ULL;
    uint32_t jobId;
    uint8_t flagsBefore;
    uint8_t flagsAfter;

    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    serverSimSetLobbyEnabled(sim, true);
    serverSimAddPlayer(sim, slot, "Occupant", false);

    rrResetStub();
    wbnStubRunning = TRUE;
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY, WINBOLONET_KEY_LEN);

    memset(&udpServer.clients[slot], 0, sizeof(udpServer.clients[slot]));
    udpServer.clients[slot].connected = true;
    udpServer.clients[slot].connId    = joinedConnId;
    SDL_strlcpy(udpServer.clients[slot].playerName, "Occupant",
                PACKET_MAX_PLAYER_NAME);

    flagsBefore = playersGetClientFlags(&serverSimGetGameSim(sim)->plyrs, slot);

    /* The reauth queues and returns. */
    transportUdpServerHandleWbnReauth(sim, slot, RR_TOKEN);
    UT_ASSERT_MSG(wbnStubVerifyQueueCalls == 1,
                  "the reauth must queue exactly one client/verify (queued %d)",
                  wbnStubVerifyQueueCalls);
    jobId = wbnStubVerifyJobId;
    UT_ASSERT_MSG(jobId != 0, "the queued verify must have a job id");

    /* The slot is freed and handed to somebody else while the verify is out.
     * A fresh occupant gets a fresh connId. */
    udpServer.clients[slot].connId = reusedConnId;

    wbnStubVerifyOk = TRUE;   /* a result that WOULD stamp, if it were applied */
    rrCaptureBegin();
    udpServerApplyReauthResult(sim, jobId, 200, "{}");
    rrCaptureEnd();

    UT_ASSERT_MSG(wbnStubApplyVerifyCalls == 0,
                  "the connId check must run before the reply is even read "
                  "(the reply was read %d times)", wbnStubApplyVerifyCalls);

    flagsAfter = playersGetClientFlags(&serverSimGetGameSim(sim)->plyrs, slot);
    UT_ASSERT_MSG(flagsAfter == flagsBefore,
                  "slot %d flags changed on a discarded result: 0x%02x -> 0x%02x",
                  (int)slot, (unsigned)flagsBefore, (unsigned)flagsAfter);
    UT_ASSERT_MSG((flagsAfter & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "slot %d must not be stamped verified by a discarded result "
                  "(flags 0x%02x)", (int)slot, (unsigned)flagsAfter);
    UT_ASSERT_MSG(wbnStubPlayerKey[slot][0] == '\0',
                  "slot %d must keep no WinBolo.net key on a discarded result "
                  "(got '%s')", (int)slot, wbnStubPlayerKey[slot]);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWasVerified == false,
                  "slot %d must not gain the durable rekey bit on a discarded "
                  "result", (int)slot);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "a discarded result must emit no PLAYER_JOIN (emitted %d)",
                  wbnStubJoinEventCalls);

    UT_ASSERT_MSG(s_netWarnings == 1,
                  "the discard must write exactly one log line (wrote %d, last "
                  "'%s')", s_netWarnings, s_lastWarning);

    /* A second delivery of the same job finds no entry and stays quiet, so a
     * repeated drain cannot multiply the line. */
    rrCaptureBegin();
    udpServerApplyReauthResult(sim, jobId, 200, "{}");
    rrCaptureEnd();
    UT_ASSERT_MSG(s_netWarnings == 0,
                  "re-delivering job %u wrote %d log lines, expected none - "
                  "the pending entry was not consumed",
                  (unsigned)jobId, s_netWarnings);

    memset(&udpServer.clients[slot], 0, sizeof(udpServer.clients[slot]));
    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    serverSimDestroy(sim);
    return 0;
}

/* ================================================================ */
/* The stamping path                                                 */
/* ================================================================ */

/* The client has joined when its OWN state says so. Watching only the server
 * side is not enough: clientSimGetMyPlayerNum returns 0 for a client that has
 * not joined at all (ClientSim starts myPlayerNum at 0, and the accessor
 * returns BYTE, so there is no out-of-range value to test), which would read
 * as slot 0 and go true the moment the server marked slot 0 connected —
 * before the accept had been read back. CLIENT_CONNECT_CONNECTED is also
 * exactly what transportUdpClientSubmitCommand requires before it will put a
 * command on the wire. The server-side check stays because the setup below
 * reaches into udpServer.clients[slot] straight after. */
static bool rrClientJoined(LoopbackHarness *h, void *user) {
    BYTE slot;
    (void)user;
    if (clientSimGetConnectState(h->cs) != CLIENT_CONNECT_CONNECTED) {
        return false;
    }
    slot = clientSimGetMyPlayerNum(h->cs);
    return slot < MAX_TANKS && udpServer.clients[slot].connected;
}

static bool rrVerifyQueued(LoopbackHarness *h, void *user) {
    (void)h; (void)user;
    return wbnStubVerifyQueueCalls > 0;
}

int run_reauth_result_stamps_slot(void) {
    LoopbackHarness h;
    ClientCommand cmd;
    BYTE slot;
    uint8_t flags;
    char nameAfter[PACKET_MAX_PLAYER_NAME];

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 9119));

    UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, RR_CONNECT_PUMPS,
                                           rrClientJoined, NULL) > 0,
                  "the client never finished joining: connect state %d",
                  (int)clientSimGetConnectState(h.cs));
    slot = clientSimGetMyPlayerNum(h.cs);
    UT_ASSERT_MSG(slot < MAX_TANKS,
                  "the client has no server slot (got %d)", (int)slot);

    rrResetStub();
    wbnStubRunning = TRUE;
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY, WINBOLONET_KEY_LEN);

    /* Put the slot where a fresh WBN joiner sits: a provisional claim on the
     * bare name it will be promoted to once WBN vouches for it, and a
     * deferred join owed. Re-arming rather than trusting the one the join
     * left keeps the case independent of how many pumps the join took. */
    threadsWaitForMutex();
    udpServer.clients[slot].claimPending = true;
    SDL_strlcpy(udpServer.clients[slot].claimDesiredName, RR_DESIRED_NAME,
                PACKET_MAX_PLAYER_NAME);
    wbnJoinArm(&udpServer.clients[slot].wbnJoin, udpServer.tickCount,
               WBN_JOIN_REGISTER_GRACE_TICKS);
    threadsReleaseMutex();
    wbnStubJoinEventCalls = 0;
    wbnStubJoinEventMask  = 0;

    /* The client re-authenticates. */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_WBN_REAUTH;
    SDL_strlcpy(cmd.u.wbnReauth.token, RR_TOKEN, sizeof(cmd.u.wbnReauth.token));
    clientSimSubmitCommand(h.cs, &cmd);

    UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 200, rrVerifyQueued, NULL) > 0,
                  "the REAUTH never reached the server: %d verifies queued",
                  wbnStubVerifyQueueCalls);

    /* Queued with what the reauth captured: the presented key, and the
     * claim's desired bare name rather than the temp display name. */
    UT_ASSERT_MSG(strcmp(wbnStubVerifyLastKey, RR_TOKEN) == 0,
                  "client/verify was queued with key '%s', expected '%s'",
                  wbnStubVerifyLastKey, RR_TOKEN);
    UT_ASSERT_MSG(strcmp(wbnStubVerifyLastName, RR_DESIRED_NAME) == 0,
                  "client/verify was queued under name '%s', expected '%s'",
                  wbnStubVerifyLastName, RR_DESIRED_NAME);

    /* Nothing was stamped on the tick that queued it. */
    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "slot %d was stamped verified on the tick that queued the "
                  "verify (flags 0x%02x)", (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(wbnStubPlayerKey[slot][0] == '\0',
                  "slot %d holds key '%s' before the verify came back",
                  (int)slot, wbnStubPlayerKey[slot]);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the deferred join fired %d times before the verify came "
                  "back", wbnStubJoinEventCalls);
    UT_ASSERT_MSG(udpServer.clients[slot].claimPending == true,
                  "slot %d's provisional claim resolved before the verify came "
                  "back", (int)slot);

    /* Deliver a success for the slot's current connId. */
    wbnStubVerifyOk          = TRUE;
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubApplyVerifyCalls == 1,
                  "the verify reply was read %d times, expected once",
                  wbnStubApplyVerifyCalls);

    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    SDL_strlcpy(nameAfter, udpServer.clients[slot].playerName,
                sizeof(nameAfter));
    threadsReleaseMutex();

    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "slot %d did not gain PLAYER_FLAG_WBN_VERIFIED within two "
                  "pumps of the result (flags 0x%02x)",
                  (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWasVerified == true,
                  "slot %d did not gain the durable rekey bit", (int)slot);
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_TOKEN) == 0,
                  "slot %d holds key '%s', expected '%s' - the key must be "
                  "written when the result is applied",
                  (int)slot, wbnStubPlayerKey[slot], RR_TOKEN);

    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the deferred PLAYER_JOIN fired %d times, expected once",
                  wbnStubJoinEventCalls);
    UT_ASSERT_MSG((wbnStubJoinEventMask & (uint16_t)(1u << slot)) != 0,
                  "the PLAYER_JOIN named no slot %d (mask 0x%04x)",
                  (int)slot, (unsigned)wbnStubJoinEventMask);
    UT_ASSERT_MSG(strcmp(wbnStubLastJoinKey, RR_TOKEN) == 0,
                  "the PLAYER_JOIN went out under key '%s', expected the "
                  "account's '%s' - a join published before the key is "
                  "written carries no player_a",
                  wbnStubLastJoinKey, RR_TOKEN);

    /* The claim settles: nobody else holds the bare name, so the slot is
     * promoted straight to it. */
    UT_ASSERT_MSG(udpServer.clients[slot].claimPending == false,
                  "slot %d's provisional claim is still pending", (int)slot);
    UT_ASSERT_MSG(strcmp(nameAfter, RR_DESIRED_NAME) == 0,
                  "slot %d is named '%s', expected the promoted '%s'",
                  (int)slot, nameAfter, RR_DESIRED_NAME);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* ================================================================ */
/* The fallback's side: what happens when the grace runs out first   */
/* ================================================================ */

/* Bring a client up, put its slot where a fresh WBN joiner sits, send a REAUTH
 * and pump until the verify is queued — then expire the grace.
 *
 * The order matters. The join is armed with its real grace first, so the sweep
 * stays quiet through the pumps that carry the REAUTH to the server; only once
 * the verify is outstanding is the arm re-made with a zero grace, which puts
 * its deadline on the current tick. From there the only thing keeping the
 * anonymous join from firing is the hold. That is how these cases reach the
 * expired-grace path without running five seconds of clock.
 *
 * Returns 0 with *outSlot set, or 1 with the failure already reported. */
static int rrSetupHeldReauth(LoopbackHarness *h, BYTE *outSlot) {
    ClientCommand cmd;
    BYTE slot;

    UT_ASSERT_MSG(loopbackHarnessPumpUntil(h, RR_CONNECT_PUMPS,
                                           rrClientJoined, NULL) > 0,
                  "the client never finished joining: connect state %d",
                  (int)clientSimGetConnectState(h->cs));
    slot = clientSimGetMyPlayerNum(h->cs);
    UT_ASSERT_MSG(slot < MAX_TANKS,
                  "the client has no server slot (got %d)", (int)slot);

    rrResetStub();
    wbnStubRunning = TRUE;
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY, WINBOLONET_KEY_LEN);

    threadsWaitForMutex();
    udpServer.clients[slot].claimPending = true;
    SDL_strlcpy(udpServer.clients[slot].claimDesiredName, RR_DESIRED_NAME,
                PACKET_MAX_PLAYER_NAME);
    wbnJoinArm(&udpServer.clients[slot].wbnJoin, udpServer.tickCount,
               WBN_JOIN_REGISTER_GRACE_TICKS);
    threadsReleaseMutex();
    wbnStubJoinEventCalls = 0;
    wbnStubJoinEventMask  = 0;

    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_WBN_REAUTH;
    SDL_strlcpy(cmd.u.wbnReauth.token, RR_TOKEN, sizeof(cmd.u.wbnReauth.token));
    clientSimSubmitCommand(h->cs, &cmd);

    UT_ASSERT_MSG(loopbackHarnessPumpUntil(h, 200, rrVerifyQueued, NULL) > 0,
                  "the REAUTH never reached the server: %d verifies queued",
                  wbnStubVerifyQueueCalls);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the fallback fired %d times before the grace was expired",
                  wbnStubJoinEventCalls);

    /* A zero grace puts the anonymous deadline on this tick: the sweep would
     * announce on its next pass if it were not deferring to the verify. */
    threadsWaitForMutex();
    wbnJoinArm(&udpServer.clients[slot].wbnJoin, udpServer.tickCount, 0);
    threadsReleaseMutex();

    *outSlot = slot;
    return 0;
}

/* The grace runs out with the verify still outstanding — reachable only since
 * the verify came off the tick thread. Nothing is announced while it can still
 * answer, and the success then announces once, carrying the account's key. */
int run_reauth_result_outruns_grace_stamps_once(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    uint8_t flags;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 5150));
    UT_ASSERT(rrSetupHeldReauth(&h, &slot) == 0);

    /* Well past the anonymous deadline, and still nothing: the sweep is
     * deferring to the outstanding verify. */
    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the anonymous fallback published %d joins for slot %d with "
                  "the verify still outstanding, expected none (last key '%s')",
                  wbnStubJoinEventCalls, (int)slot, wbnStubLastJoinKey);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnJoin.pending == true,
                  "slot %d's deferred join was consumed while the verify was "
                  "still outstanding", (int)slot);

    /* The verify answers. Its announcement is the keyed one. */
    wbnStubVerifyOk          = TRUE;
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the join was published %d times, expected once",
                  wbnStubJoinEventCalls);
    UT_ASSERT_MSG(strcmp(wbnStubLastJoinKey, RR_TOKEN) == 0,
                  "the join went out under key '%s', expected the account's "
                  "'%s'", wbnStubLastJoinKey, RR_TOKEN);
    UT_ASSERT_MSG((wbnStubJoinEventMask & (uint16_t)(1u << slot)) != 0,
                  "the join named no slot %d (mask 0x%04x)",
                  (int)slot, (unsigned)wbnStubJoinEventMask);

    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "slot %d was not stamped verified (flags 0x%02x)",
                  (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_TOKEN) == 0,
                  "slot %d holds key '%s', expected '%s'",
                  (int)slot, wbnStubPlayerKey[slot], RR_TOKEN);
    UT_ASSERT_MSG(udpServer.clients[slot].claimPending == false,
                  "slot %d's provisional claim is still pending", (int)slot);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].playerName,
                         RR_DESIRED_NAME) == 0,
                  "slot %d is named '%s', expected the promoted '%s'",
                  (int)slot, udpServer.clients[slot].playerName,
                  RR_DESIRED_NAME);

    /* And the fallback stays quiet behind it. */
    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the join was published %d times in total, expected once",
                  wbnStubJoinEventCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* The verify refuses. The slot is not stamped, so there is no account to
 * announce — the hold is released and the fallback announces un-keyed, which
 * is what it would have done with no verify at all. */
int run_reauth_result_failure_releases_anonymous_join(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    uint8_t flags;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 5151));
    UT_ASSERT(rrSetupHeldReauth(&h, &slot) == 0);

    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the anonymous fallback published %d joins with the verify "
                  "still outstanding, expected none", wbnStubJoinEventCalls);

    /* The verify refuses (the stub's default answer). */
    wbnStubVerifyOk          = FALSE;
    wbnStubVerifyResultReady = TRUE;
    for (i = 0; i < 3; i++) loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubApplyVerifyCalls == 1,
                  "the verify reply was read %d times, expected once",
                  wbnStubApplyVerifyCalls);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the fallback published %d joins after the refusal, "
                  "expected once", wbnStubJoinEventCalls);
    UT_ASSERT_MSG(wbnStubLastJoinKey[0] == '\0',
                  "the join went out under key '%s', expected none - a refused "
                  "verify leaves the slot with no account to name",
                  wbnStubLastJoinKey);

    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "slot %d was stamped verified by a refused verify "
                  "(flags 0x%02x)", (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(wbnStubPlayerKey[slot][0] == '\0',
                  "slot %d holds key '%s' after a refused verify",
                  (int)slot, wbnStubPlayerKey[slot]);

    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the join was published %d times in total, expected once",
                  wbnStubJoinEventCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* The result never arrives — the worker was torn down with the job queued, the
 * reply was dropped at the results cap, or WinBolo.net simply never answered.
 * The hold must not take the announcement with it, so it lapses at
 * WBN_REAUTH_HOLD_TICKS and the fallback announces un-keyed, once.
 *
 * The hold is 1750 ticks (35 s @ 50 Hz), so the case ages it through the test
 * hook rather than pumping it out. */
int run_reauth_result_lost_still_announces(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 5152));
    UT_ASSERT(rrSetupHeldReauth(&h, &slot) == 0);

    /* The hold is live and nothing is announced. */
    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the fallback published %d joins while the hold was live, "
                  "expected none", wbnStubJoinEventCalls);

    /* No result is ever delivered; the hold simply runs out. */
    threadsWaitForMutex();
    transportUdpServerExpireReauthHoldForTest(slot);
    threadsReleaseMutex();
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubApplyVerifyCalls == 0,
                  "a verify reply was read %d times, expected none - this case "
                  "is the one where none arrives", wbnStubApplyVerifyCalls);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the fallback published %d joins once the hold lapsed, "
                  "expected once", wbnStubJoinEventCalls);
    UT_ASSERT_MSG(wbnStubLastJoinKey[0] == '\0',
                  "the join went out under key '%s', expected none - no verify "
                  "ever answered", wbnStubLastJoinKey);
    UT_ASSERT_MSG((wbnStubJoinEventMask & (uint16_t)(1u << slot)) != 0,
                  "the join named no slot %d (mask 0x%04x)",
                  (int)slot, (unsigned)wbnStubJoinEventMask);

    /* Exactly once: a lapsed hold must not turn into a join every tick. */
    for (i = 0; i < 20; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the fallback published %d joins in total, expected once - a "
                  "lapsed hold must announce once, not once per tick",
                  wbnStubJoinEventCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* ================================================================ */
/* The web slot's join code                                          */
/* ================================================================ */

/* A web client has no libcurl and cannot mint a player_key, so it presents
 * the single-use join_code it was launched with, raw, in the reauth token.
 * The server resolves it through the read-only client/verify_join_code route,
 * which is the last WinBolo.net call that ran on the tick thread. It now takes
 * the same road as the key route: captured, queued, and placed by
 * udpServerApplyReauthResult when the reply lands.
 *
 * The code resolves an identity rather than confirming a key, so what comes
 * back is the slot's name and country — WBN-authoritative, because a web
 * client never sends a name for the backend to bind against. The handler
 * caches it on the slot, which is why the connId check now matters here: it
 * did not before, when nothing could move between the resolve and the stamp.
 *
 * The join_code the cases present. Nothing parses it; it only has to come back
 * out of the stub unchanged, which is how the capture is observed. */
#define RR_JOIN_CODE "jc-0123456789abcdef"

/* The name WinBolo.net resolves the code to. It must be a name the sim will
 * accept: no -unverified suffix, which playerNameValidate reserves. */
#define RR_WEB_NAME "Webby"
#define RR_WEB_COUNTRY "NZ"

/* A guest's name and country, as WinBolo.net gives them. */
#define RR_GUEST_NAME "Guest4821"
#define RR_GUEST_COUNTRY "AU"

/* The player_key a verify_join_code reply carries, before and after a
 * session rotation: 32 hex characters, the native key's format. */
#define RR_WEB_KEY      "fedcba9876543210fedcba9876543210"
#define RR_WEB_KEY_NEXT "00112233445566778899aabbccddeeff"

static bool rrJoinCodeQueued(LoopbackHarness *h, void *user) {
    (void)h; (void)user;
    return wbnStubJoinCodeQueueCalls > 0;
}

/* Turn the harness client into a web slot and send a reauth carrying a join
 * code. On return the code is queued and nothing has been stamped. */
static int rrSetupWebReauth(LoopbackHarness *h, BYTE *outSlot) {
    ClientCommand cmd;
    BYTE slot;

    UT_ASSERT_MSG(loopbackHarnessPumpUntil(h, RR_CONNECT_PUMPS,
                                           rrClientJoined, NULL) > 0,
                  "the client never finished joining: connect state %d",
                  (int)clientSimGetConnectState(h->cs));
    slot = clientSimGetMyPlayerNum(h->cs);
    UT_ASSERT_MSG(slot < MAX_TANKS,
                  "the client has no server slot (got %d)", (int)slot);

    rrResetStub();
    wbnStubRunning = TRUE;
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY, WINBOLONET_KEY_LEN);

    /* The server reads the slot's clientType to tell a web reauth from a
     * native one. The harness client reports its own platform, so the slot is
     * marked here rather than pretending the wire said so. */
    threadsWaitForMutex();
    udpServer.clients[slot].clientType = CLIENT_TYPE_WEB;
    wbnJoinArm(&udpServer.clients[slot].wbnJoin, udpServer.tickCount,
               WBN_JOIN_REGISTER_GRACE_TICKS);
    threadsReleaseMutex();
    wbnStubJoinEventCalls = 0;
    wbnStubJoinEventMask  = 0;

    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_WBN_REAUTH;
    SDL_strlcpy(cmd.u.wbnReauth.token, RR_JOIN_CODE,
                sizeof(cmd.u.wbnReauth.token));
    clientSimSubmitCommand(h->cs, &cmd);

    UT_ASSERT_MSG(loopbackHarnessPumpUntil(h, 200, rrJoinCodeQueued, NULL) > 0,
                  "the web REAUTH never reached the server: %d join codes "
                  "queued", wbnStubJoinCodeQueueCalls);

    *outSlot = slot;
    return 0;
}

/* The code is resolved off the tick, and the identity it names is stamped when
 * the reply lands — not before. */
int run_reauth_web_code_verified_off_tick(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    uint8_t flags;
    char nameAfter[PACKET_MAX_PLAYER_NAME];
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 6301));
    UT_ASSERT(rrSetupWebReauth(&h, &slot) == 0);

    /* Queued verbatim, and down the join-code road rather than the key one. */
    UT_ASSERT_MSG(strcmp(wbnStubJoinCodeLast, RR_JOIN_CODE) == 0,
                  "client/verify_join_code was queued with '%s', expected '%s'",
                  wbnStubJoinCodeLast, RR_JOIN_CODE);
    UT_ASSERT_MSG(wbnStubVerifyQueueCalls == 0,
                  "a web reauth queued %d client/verify posts, expected none - "
                  "a join code must not take the player_key route",
                  wbnStubVerifyQueueCalls);

    /* Nothing stamped on the tick that queued it. */
    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "slot %d was stamped verified on the tick that queued the "
                  "join code (flags 0x%02x)", (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIdentityCached == false,
                  "slot %d cached a web identity before the reply came back",
                  (int)slot);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the deferred join fired %d times before the reply came back",
                  wbnStubJoinEventCalls);

    /* WinBolo.net resolves the code to a logged-in account. */
    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = TRUE;
    SDL_strlcpy(wbnStubJoinCodeName, RR_WEB_NAME, PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodeCountry, RR_WEB_COUNTRY, 3);
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubApplyJoinCodeCalls == 1,
                  "the join-code reply was read %d times, expected once",
                  wbnStubApplyJoinCodeCalls);

    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    SDL_strlcpy(nameAfter, udpServer.clients[slot].playerName,
                sizeof(nameAfter));
    threadsReleaseMutex();

    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIdentityCached == true,
                  "slot %d did not cache the resolved web identity", (int)slot);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIsLoggedIn == true,
                  "slot %d was not recorded as logged in", (int)slot);
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "slot %d did not gain PLAYER_FLAG_WBN_VERIFIED within two "
                  "pumps of the reply (flags 0x%02x)",
                  (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(strcmp(nameAfter, RR_WEB_NAME) == 0,
                  "slot %d is named '%s', expected the WBN-resolved '%s' - the "
                  "server, not the client, decides a web slot's name",
                  (int)slot, nameAfter, RR_WEB_NAME);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].countryCode,
                         RR_WEB_COUNTRY) == 0,
                  "slot %d has country '%s', expected '%s'",
                  (int)slot, udpServer.clients[slot].countryCode,
                  RR_WEB_COUNTRY);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the deferred PLAYER_JOIN fired %d times, expected once",
                  wbnStubJoinEventCalls);

    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the join was published %d times in total, expected once",
                  wbnStubJoinEventCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* The slot can be freed and handed to somebody else while the code is out.
 * Stamping the previous occupant's WinBolo.net identity onto the new player is
 * what the connId check prevents — a check this path did not need while the
 * resolve ran inline on one tick. */
int run_reauth_web_code_after_slot_reuse_discarded(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    uint8_t flags;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 6302));
    UT_ASSERT(rrSetupWebReauth(&h, &slot) == 0);

    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    udpServer.clients[slot].connId ^= 0xa5a5a5a5ULL;   /* a new occupant */
    threadsReleaseMutex();

    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = TRUE;
    SDL_strlcpy(wbnStubJoinCodeName, RR_WEB_NAME, PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodeCountry, RR_WEB_COUNTRY, 3);
    wbnStubVerifyResultReady = TRUE;

    rrCaptureBegin();
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);
    rrCaptureEnd();

    UT_ASSERT_MSG(wbnStubApplyJoinCodeCalls == 0,
                  "the connId check must run before the reply is read (the "
                  "reply was read %d times)", wbnStubApplyJoinCodeCalls);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIdentityCached == false,
                  "slot %d cached a web identity from a discarded result",
                  (int)slot);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].playerName,
                         RR_WEB_NAME) != 0,
                  "slot %d was renamed to '%s' by a discarded result",
                  (int)slot, udpServer.clients[slot].playerName);
    UT_ASSERT_MSG(s_netWarnings == 1,
                  "the discard must write exactly one log line (wrote %d, last "
                  "'%s')", s_netWarnings, s_lastWarning);

    for (i = 0; i < 5; i++) loopbackHarnessPump(&h);
    {
        uint8_t flagsAfter;
        threadsWaitForMutex();
        flagsAfter = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs,
                                           slot);
        threadsReleaseMutex();
        UT_ASSERT_MSG(flagsAfter == flags,
                      "slot %d flags changed on a discarded result: "
                      "0x%02x -> 0x%02x",
                      (int)slot, (unsigned)flags, (unsigned)flagsAfter);
    }

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* A code that resolves to a guest verified fine: it names a guest, not an
 * account. The slot takes the guest name and country WinBolo.net gave it, but
 * no badge, and none of the Steam or supporter bits the client claimed. The
 * reply's player_key is stored all the same — the backend records a guest as
 * a non-participant under it — so the join goes out keyed when the result
 * lands, and the guest's leave and team lists carry it too. */
int run_reauth_web_code_guest_stamped(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    uint8_t flags;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 6303));
    UT_ASSERT(rrSetupWebReauth(&h, &slot) == 0);

    /* The client claimed to be a supporter on a Steam build, and has a mic:
     * the claims go, the mic stays. */
    threadsWaitForMutex();
    udpServer.clients[slot].clientHints =
        PLAYER_FLAG_SUPPORTER | PLAYER_FLAG_STEAM_BUILD;
    playersSetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot,
                          PLAYER_FLAG_SUPPORTER | PLAYER_FLAG_STEAM_BUILD |
                          PLAYER_FLAG_WBN_STEAM_LINKED | PLAYER_FLAG_HAS_MIC);
    /* The anonymous deadline on this tick: only the hold keeps it back. */
    wbnJoinArm(&udpServer.clients[slot].wbnJoin, udpServer.tickCount, 0);
    threadsReleaseMutex();

    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the fallback published %d joins while the join code was "
                  "still outstanding, expected none", wbnStubJoinEventCalls);

    /* Resolved, to a guest. */
    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = FALSE;
    SDL_strlcpy(wbnStubJoinCodeName, RR_GUEST_NAME, PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodeCountry, RR_GUEST_COUNTRY, 3);
    SDL_strlcpy(wbnStubJoinCodePlayerKey, RR_WEB_KEY, WINBOLONET_KEY_LEN);
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubApplyJoinCodeCalls == 1,
                  "the join-code reply was read %d times, expected once",
                  wbnStubApplyJoinCodeCalls);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIdentityCached == true,
                  "slot %d must cache a guest resolve too", (int)slot);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIsLoggedIn == false,
                  "slot %d was recorded as logged in for a guest code",
                  (int)slot);

    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG((flags & (PLAYER_FLAG_WBN_VERIFIED |
                            PLAYER_FLAG_WBN_STEAM_LINKED |
                            PLAYER_FLAG_SUPPORTER |
                            PLAYER_FLAG_STEAM_BUILD)) == 0,
                  "slot %d is a guest but carries flags 0x%02x - no badge, "
                  "Steam or supporter bit may survive", (int)slot,
                  (unsigned)flags);
    UT_ASSERT_MSG((flags & PLAYER_FLAG_HAS_MIC) != 0,
                  "slot %d lost its mic bit to the stamp (flags 0x%02x)",
                  (int)slot, (unsigned)flags);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWasVerified == false,
                  "slot %d gained the durable verified bit as a guest",
                  (int)slot);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].playerName,
                         RR_GUEST_NAME) == 0,
                  "slot %d is named '%s', expected the guest name '%s'",
                  (int)slot, udpServer.clients[slot].playerName,
                  RR_GUEST_NAME);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].countryCode,
                         RR_GUEST_COUNTRY) == 0,
                  "slot %d has country '%s', expected '%s'", (int)slot,
                  udpServer.clients[slot].countryCode, RR_GUEST_COUNTRY);
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_WEB_KEY) == 0,
                  "slot %d holds key '%s', expected the guest's '%s'",
                  (int)slot, wbnStubPlayerKey[slot], RR_WEB_KEY);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the join was published %d times when the guest resolve "
                  "landed, expected once", wbnStubJoinEventCalls);
    UT_ASSERT_MSG(strcmp(wbnStubLastJoinKey, RR_WEB_KEY) == 0,
                  "the join went out under key '%s', expected the guest's "
                  "'%s'", wbnStubLastJoinKey, RR_WEB_KEY);

    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the join was published %d times in total, expected once",
                  wbnStubJoinEventCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* A logged-in code: its player_key is stored for the slot, the deferred
 * PLAYER_JOIN goes out under it, and the leave the disconnect posts names the
 * account under the same key. Before the key was read off the reply a web
 * slot was a participant nowhere: an un-keyed join and no leave at all. */
int run_reauth_web_code_key_stored_and_left(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 6304));
    UT_ASSERT(rrSetupWebReauth(&h, &slot) == 0);

    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = TRUE;
    SDL_strlcpy(wbnStubJoinCodeName, RR_WEB_NAME, PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodeCountry, RR_WEB_COUNTRY, 3);
    SDL_strlcpy(wbnStubJoinCodePlayerKey, RR_WEB_KEY, WINBOLONET_KEY_LEN);
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);

    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_WEB_KEY) == 0,
                  "slot %d holds key '%s', expected the reply's '%s'",
                  (int)slot, wbnStubPlayerKey[slot], RR_WEB_KEY);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the deferred PLAYER_JOIN fired %d times, expected once",
                  wbnStubJoinEventCalls);
    UT_ASSERT_MSG(strcmp(wbnStubLastJoinKey, RR_WEB_KEY) == 0,
                  "the join went out under key '%s', expected '%s'",
                  wbnStubLastJoinKey, RR_WEB_KEY);

    /* The player leaves. */
    threadsWaitForMutex();
    serverDisconnectClient(h.sim, slot, FALSE);
    serverSimRemovePlayer(h.sim, slot);
    threadsReleaseMutex();

    UT_ASSERT_MSG(wbnStubLeaveCalls == 1,
                  "%d keyed leaves were posted for slot %d, expected one",
                  wbnStubLeaveCalls, (int)slot);
    UT_ASSERT_MSG(strcmp(wbnStubLastLeaveKey, RR_WEB_KEY) == 0,
                  "the leave went out under key '%s', expected '%s'",
                  wbnStubLastLeaveKey, RR_WEB_KEY);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* ================================================================ */
/* A web name another slot already holds                             */
/* ================================================================ */

/* These run against a bare sim with the client table seeded by hand, as the
 * discard case does: the case is the stamp's choice of names, and a second
 * real connection under a chosen name is not something the harness makes. */

/* A slot seated under name, connected, with clientType given. verified puts
 * PLAYER_FLAG_WBN_VERIFIED on it. */
static void rrBareSeat(ServerSim *sim, BYTE slot, const char *name,
                       uint8_t clientType, bool verified) {
    serverSimAddPlayer(sim, slot, name, false);
    memset(&udpServer.clients[slot], 0, sizeof(udpServer.clients[slot]));
    udpServer.clients[slot].connected  = true;
    udpServer.clients[slot].connId     = 0x1000u + slot;
    udpServer.clients[slot].clientType = clientType;
    udpServer.clients[slot].wbnWebUserId = -1;
    SDL_strlcpy(udpServer.clients[slot].playerName, name,
                PACKET_MAX_PLAYER_NAME);
    playersSetClientFlags(&serverSimGetGameSim(sim)->plyrs, slot,
                          verified ? PLAYER_FLAG_WBN_VERIFIED : 0);
}

/* A bare lobby sim with WinBolo.net running in the stub. */
static ServerSim *rrBareSim(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island", gameOpen,
                                               false, 0, -1);
    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, true);
    rrResetStub();
    wbnStubRunning = TRUE;
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY, WINBOLONET_KEY_LEN);
    return sim;
}

static void rrBareEnd(ServerSim *sim) {
    int i;
    for (i = 0; i < MAX_TANKS; i++) {
        udpServerClearReauthPending((BYTE)i);
        memset(&udpServer.clients[i], 0, sizeof(udpServer.clients[i]));
    }
    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    serverSimDestroy(sim);
}

/* Seat a web slot under joinName, send its reauth, and give the join-code
 * verify the answer: an account or a guest named wbnName, with RR_WEB_KEY.
 * Returns 0, or 1 with the failure reported. Holds the mutex. */
static int rrBareWebVerify(ServerSim *sim, BYTE slot, const char *joinName,
                           bool loggedIn, const char *wbnName) {
    uint32_t jobId;
    rrBareSeat(sim, slot, joinName, CLIENT_TYPE_WEB, false);
    transportUdpServerHandleWbnReauth(sim, slot, RR_JOIN_CODE);
    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == 1,
                  "the web reauth queued %d join-code verifies, expected one",
                  wbnStubJoinCodeQueueCalls);
    jobId = wbnStubVerifyJobId;
    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = loggedIn;
    SDL_strlcpy(wbnStubJoinCodeName, wbnName, PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodeCountry, RR_WEB_COUNTRY, 3);
    SDL_strlcpy(wbnStubJoinCodePlayerKey, RR_WEB_KEY, WINBOLONET_KEY_LEN);
    udpServerApplyReauthResult(sim, jobId, 200, "{}");
    return 0;
}

static uint8_t rrBareFlags(ServerSim *sim, BYTE slot) {
    return playersGetClientFlags(&serverSimGetGameSim(sim)->plyrs, slot);
}

/* A guest whose WinBolo.net name a connected slot already holds takes the
 * name with the server's own -unverified suffix. The holder is not moved:
 * only an account may claim a name off someone. */
int run_reauth_web_guest_name_taken_suffixed(void) {
    ServerSim *sim = rrBareSim();
    const BYTE holder = 1;
    const BYTE web = 2;
    char want[PACKET_MAX_PLAYER_NAME];

    UT_ASSERT(sim != NULL);
    snprintf(want, sizeof(want), "%s-unverified", RR_WEB_NAME);
    threadsWaitForMutex();
    rrBareSeat(sim, holder, RR_WEB_NAME, CLIENT_TYPE_WINDOWS, false);
    if (rrBareWebVerify(sim, web, "web1234", /*loggedIn*/ false,
                        RR_WEB_NAME) != 0) {
        threadsReleaseMutex();
        rrBareEnd(sim);
        return 1;
    }
    threadsReleaseMutex();

    UT_ASSERT_MSG(strcmp(udpServer.clients[holder].playerName,
                         RR_WEB_NAME) == 0,
                  "the holder was renamed to '%s' by a guest",
                  udpServer.clients[holder].playerName);
    UT_ASSERT_MSG(strcmp(udpServer.clients[web].playerName, want) == 0,
                  "the guest is named '%s', expected '%s'",
                  udpServer.clients[web].playerName, want);
    UT_ASSERT_MSG((rrBareFlags(sim, web) & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "the guest carries the badge (flags 0x%02x)",
                  (unsigned)rrBareFlags(sim, web));
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[web], RR_WEB_KEY) == 0,
                  "the suffixed guest holds key '%s', expected '%s'",
                  wbnStubPlayerKey[web], RR_WEB_KEY);
    UT_ASSERT_MSG(udpServer.clients[web].claimPending == false,
                  "the guest's provisional claim is still pending");
    rrBareEnd(sim);
    return 0;
}

/* A guest name the game's own name rules refuse is not put on the slot: the
 * slot keeps the name it joined under. The name is the guest's own text and
 * goes to every client, so the server checks it itself. The rest of the
 * stamp is as for any guest: the key is stored and there is no badge. */
int run_reauth_web_guest_refused_name_keeps_join_name(void) {
    ServerSim *sim = rrBareSim();
    const BYTE web = 2;

    UT_ASSERT(sim != NULL);
    threadsWaitForMutex();
    /* A leading '*' is reserved. */
    if (rrBareWebVerify(sim, web, "web1234", /*loggedIn*/ false,
                        "*Admin") != 0) {
        threadsReleaseMutex();
        rrBareEnd(sim);
        return 1;
    }
    threadsReleaseMutex();

    UT_ASSERT_MSG(strcmp(udpServer.clients[web].playerName, "web1234") == 0,
                  "the guest is named '%s', expected the join name 'web1234'",
                  udpServer.clients[web].playerName);
    UT_ASSERT_MSG(udpServer.clients[web].wbnWebIdentityCached == true,
                  "a refused name left the code's identity uncached");
    UT_ASSERT_MSG((rrBareFlags(sim, web) & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "the guest carries the badge (flags 0x%02x)",
                  (unsigned)rrBareFlags(sim, web));
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[web], RR_WEB_KEY) == 0,
                  "the guest holds key '%s', expected '%s'",
                  wbnStubPlayerKey[web], RR_WEB_KEY);
    rrBareEnd(sim);
    return 0;
}

/* The first verify of a web slot's code fails with something other than a
 * 404. Nothing has named the slot yet, so it has no name and no badge, and
 * the next verify is due in WBN_WEB_RETRY_TICKS, not at the 10 minute
 * keep-alive. After WBN_WEB_RETRY_LIMIT failures in a row the slot goes back
 * to the keep-alive interval. A verify that succeeds is stamped as usual. */
int run_reauth_web_first_verify_failure_retries_soon(void) {
    ServerSim *sim = rrBareSim();
    const BYTE web = 2;
    int32_t wait;
    int i;

    UT_ASSERT(sim != NULL);
    threadsWaitForMutex();
    rrBareSeat(sim, web, "web1234", CLIENT_TYPE_WEB, false);
    transportUdpServerHandleWbnReauth(sim, web, RR_JOIN_CODE);
    for (i = 1; i <= WBN_WEB_RETRY_LIMIT + 1; i++) {
        if (wbnStubJoinCodeQueueCalls != i) {
            threadsReleaseMutex();
            rrBareEnd(sim);
            UT_FAIL("%d join-code verifies queued, expected %d",
                    wbnStubJoinCodeQueueCalls, i);
        }
        wbnStubJoinCodeOk = FALSE;
        udpServerApplyReauthResult(sim, wbnStubVerifyJobId, 503, "");
        wait = (int32_t)(udpServer.clients[web].wbnWebNextVerifyTick -
                         udpServer.tickCount);
        if (udpServer.clients[web].wbnWebCodeDead) {
            threadsReleaseMutex();
            rrBareEnd(sim);
            UT_FAIL("a 503 marked the code dead");
        }
        if (i <= WBN_WEB_RETRY_LIMIT && wait != WBN_WEB_RETRY_TICKS) {
            threadsReleaseMutex();
            rrBareEnd(sim);
            UT_FAIL("after failure %d the next verify is due in %d ticks, "
                    "expected %d", i, (int)wait, WBN_WEB_RETRY_TICKS);
        }
        if (i > WBN_WEB_RETRY_LIMIT && wait != WBN_WEB_REVERIFY_TICKS) {
            threadsReleaseMutex();
            rrBareEnd(sim);
            UT_FAIL("after failure %d the next verify is due in %d ticks, "
                    "expected the keep-alive's %d", i, (int)wait,
                    WBN_WEB_REVERIFY_TICKS);
        }
        /* The retry falls due. */
        transportUdpServerDueWebReverifyForTest(web);
        udpServerWebKeepAlive(web);
    }

    /* The retry that is out now succeeds. */
    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = TRUE;
    SDL_strlcpy(wbnStubJoinCodeName, RR_WEB_NAME, PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodePlayerKey, RR_WEB_KEY, WINBOLONET_KEY_LEN);
    udpServerApplyReauthResult(sim, wbnStubVerifyJobId, 200, "{}");
    threadsReleaseMutex();

    UT_ASSERT_MSG(strcmp(udpServer.clients[web].playerName, RR_WEB_NAME) == 0,
                  "the slot is named '%s' after the retry succeeded, "
                  "expected '%s'", udpServer.clients[web].playerName,
                  RR_WEB_NAME);
    UT_ASSERT_MSG((rrBareFlags(sim, web) & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "the retry that succeeded gave no badge (flags 0x%02x)",
                  (unsigned)rrBareFlags(sim, web));
    UT_ASSERT_MSG(udpServer.clients[web].wbnWebRetries == 0,
                  "the failure count was not cleared by a verify that "
                  "succeeded");
    rrBareEnd(sim);
    return 0;
}

/* An account whose name an unverified slot holds claims it, as a verified
 * native joiner does: the holder is renamed off to -unverified and the web
 * slot takes the bare name. Before this the web stamp set the name without
 * looking, and two slots ended up sharing it. */
int run_reauth_web_account_renames_unverified_holder(void) {
    ServerSim *sim = rrBareSim();
    const BYTE holder = 1;
    const BYTE web = 2;
    char holderWant[PACKET_MAX_PLAYER_NAME];

    UT_ASSERT(sim != NULL);
    snprintf(holderWant, sizeof(holderWant), "%s-unverified", RR_WEB_NAME);
    threadsWaitForMutex();
    rrBareSeat(sim, holder, RR_WEB_NAME, CLIENT_TYPE_WINDOWS, false);
    if (rrBareWebVerify(sim, web, "web1234", /*loggedIn*/ true,
                        RR_WEB_NAME) != 0) {
        threadsReleaseMutex();
        rrBareEnd(sim);
        return 1;
    }
    threadsReleaseMutex();

    UT_ASSERT_MSG(playerNameCompare(udpServer.clients[holder].playerName,
                                    udpServer.clients[web].playerName) != 0,
                  "slots %d and %d both answer to '%s'", (int)holder,
                  (int)web, udpServer.clients[web].playerName);
    UT_ASSERT_MSG(strcmp(udpServer.clients[web].playerName, RR_WEB_NAME) == 0,
                  "the account is named '%s', expected the bare '%s'",
                  udpServer.clients[web].playerName, RR_WEB_NAME);
    UT_ASSERT_MSG(strcmp(udpServer.clients[holder].playerName,
                         holderWant) == 0,
                  "the unverified holder is named '%s', expected '%s'",
                  udpServer.clients[holder].playerName, holderWant);
    UT_ASSERT_MSG((rrBareFlags(sim, web) & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "the account lost its badge (flags 0x%02x)",
                  (unsigned)rrBareFlags(sim, web));
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[web], RR_WEB_KEY) == 0,
                  "the account holds key '%s', expected '%s'",
                  wbnStubPlayerKey[web], RR_WEB_KEY);
    rrBareEnd(sim);
    return 0;
}

/* The same account is already seated verified, from the desktop. Both
 * sessions share one backend row and one key, so the web slot is seated
 * unverified beside it: suffixed, no badge, no key, and nothing re-verifies
 * it later — the keep-alive passes it by even when it falls due. */
int run_reauth_web_account_beside_verified_keyless(void) {
    ServerSim *sim = rrBareSim();
    const BYTE holder = 1;
    const BYTE web = 2;
    char want[PACKET_MAX_PLAYER_NAME];
    int queued;

    UT_ASSERT(sim != NULL);
    snprintf(want, sizeof(want), "%s-unverified", RR_WEB_NAME);
    threadsWaitForMutex();
    rrBareSeat(sim, holder, RR_WEB_NAME, CLIENT_TYPE_WINDOWS, true);
    if (rrBareWebVerify(sim, web, "web1234", /*loggedIn*/ true,
                        RR_WEB_NAME) != 0) {
        threadsReleaseMutex();
        rrBareEnd(sim);
        return 1;
    }
    queued = wbnStubJoinCodeQueueCalls;
    transportUdpServerDueWebReverifyForTest(web);
    udpServerWebKeepAlive(web);
    threadsReleaseMutex();

    UT_ASSERT_MSG(strcmp(udpServer.clients[holder].playerName,
                         RR_WEB_NAME) == 0,
                  "the verified holder was renamed to '%s'",
                  udpServer.clients[holder].playerName);
    UT_ASSERT_MSG(strcmp(udpServer.clients[web].playerName, want) == 0,
                  "the second session is named '%s', expected '%s'",
                  udpServer.clients[web].playerName, want);
    UT_ASSERT_MSG((rrBareFlags(sim, web) & PLAYER_FLAG_WBN_VERIFIED) == 0,
                  "the second session carries the badge (flags 0x%02x)",
                  (unsigned)rrBareFlags(sim, web));
    UT_ASSERT_MSG(udpServer.clients[web].wbnWasVerified == false,
                  "the second session gained the durable verified bit");
    UT_ASSERT_MSG(wbnStubPlayerKey[web][0] == '\0',
                  "the second session holds key '%s', expected none",
                  wbnStubPlayerKey[web]);
    UT_ASSERT_MSG(udpServer.clients[web].wbnWebKeyless == true,
                  "the second session is not marked keyless");
    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == queued,
                  "a keyless slot's keep-alive queued %d verifies, expected "
                  "none", wbnStubJoinCodeQueueCalls - queued);
    rrBareEnd(sim);
    return 0;
}

/* A web JOIN sets JOIN_FLAG_WILL_AUTHENTICATE, so its seat may be a
 * provisional claim. The stamp settles the name itself, and the claim must
 * not be left pending behind it. */
int run_reauth_web_code_clears_claim(void) {
    ServerSim *sim = rrBareSim();
    const BYTE web = 2;
    int pass;

    UT_ASSERT(sim != NULL);
    for (pass = 0; pass < 2; pass++) {
        bool loggedIn = pass == 0;
        uint32_t jobId;
        threadsWaitForMutex();
        rrBareSeat(sim, web, "web1234", CLIENT_TYPE_WEB, false);
        udpServer.clients[web].claimPending = true;
        SDL_strlcpy(udpServer.clients[web].claimDesiredName, RR_WEB_NAME,
                    PACKET_MAX_PLAYER_NAME);
        wbnStubJoinCodeQueueCalls = 0;
        transportUdpServerHandleWbnReauth(sim, web, RR_JOIN_CODE);
        jobId = wbnStubVerifyJobId;
        wbnStubJoinCodeOk       = TRUE;
        wbnStubJoinCodeLoggedIn = loggedIn;
        SDL_strlcpy(wbnStubJoinCodeName, RR_WEB_NAME, PACKET_MAX_PLAYER_NAME);
        udpServerApplyReauthResult(sim, jobId, 200, "{}");
        threadsReleaseMutex();

        UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == 1,
                      "%s pass: %d join-code verifies queued, expected one",
                      loggedIn ? "account" : "guest",
                      wbnStubJoinCodeQueueCalls);
        UT_ASSERT_MSG(udpServer.clients[web].claimPending == false,
                      "%s pass: the claim is still pending after the stamp",
                      loggedIn ? "account" : "guest");
        UT_ASSERT_MSG(udpServer.clients[web].claimDesiredName[0] == '\0',
                      "%s pass: the claim still names '%s'",
                      loggedIn ? "account" : "guest",
                      udpServer.clients[web].claimDesiredName);
        serverSimRemovePlayer(sim, web);
    }
    rrBareEnd(sim);
    return 0;
}

/* A web slot's name is WinBolo.net's, so CMD_NAME_CHANGE is refused for it
 * whether it is a guest or an account. A native slot without a key is still
 * free to rename, which shows the refusal is the web one. */
int run_reauth_web_rename_refused(void) {
    ServerSim *sim = rrBareSim();
    const BYTE web = 2;
    ClientCommand cmd;
    CmdResult r;
    int pass;

    UT_ASSERT(sim != NULL);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_NAME_CHANGE;
    SDL_strlcpy(cmd.u.nameChange.newName, "Renamed",
                sizeof(cmd.u.nameChange.newName));

    for (pass = 0; pass < 2; pass++) {
        bool loggedIn = pass == 0;
        threadsWaitForMutex();
        wbnStubJoinCodeQueueCalls = 0;
        if (rrBareWebVerify(sim, web, "web1234", loggedIn,
                            RR_WEB_NAME) != 0) {
            threadsReleaseMutex();
            rrBareEnd(sim);
            return 1;
        }
        r = serverSimApplyCommand(sim, web, &cmd);
        threadsReleaseMutex();
        UT_ASSERT_MSG(r == CMD_REJECT_BAD_STATE,
                      "%s web slot: rename answered %d, expected "
                      "CMD_REJECT_BAD_STATE", loggedIn ? "account" : "guest",
                      (int)r);
        UT_ASSERT_MSG(strcmp(udpServer.clients[web].playerName,
                             RR_WEB_NAME) == 0,
                      "%s web slot was renamed to '%s'",
                      loggedIn ? "account" : "guest",
                      udpServer.clients[web].playerName);
        threadsWaitForMutex();
        serverDisconnectClient(sim, web, FALSE);
        serverSimRemovePlayer(sim, web);
        threadsReleaseMutex();
    }

    /* The same seat, native and unkeyed, may rename. */
    threadsWaitForMutex();
    rrBareSeat(sim, web, "Native", CLIENT_TYPE_WINDOWS, false);
    wbnStubPlayerKey[web][0] = '\0';
    r = serverSimApplyCommand(sim, web, &cmd);
    threadsReleaseMutex();
    UT_ASSERT_MSG(r == CMD_OK,
                  "a native unkeyed slot's rename answered %d, expected "
                  "CMD_OK", (int)r);
    rrBareEnd(sim);
    return 0;
}

/* ================================================================ */
/* Verifying the code again                                          */
/* ================================================================ */

/* Bring a harness client up as a logged-in web slot whose code has verified
 * with RR_WEB_KEY. Returns 0 with *outSlot set, or 1 with the failure
 * reported. */
static int rrSetupWebStamped(LoopbackHarness *h, BYTE *outSlot,
                             bool loggedIn) {
    BYTE slot = MAX_TANKS;
    UT_ASSERT(rrSetupWebReauth(h, &slot) == 0);
    wbnStubJoinCodeOk       = TRUE;
    wbnStubJoinCodeLoggedIn = loggedIn;
    SDL_strlcpy(wbnStubJoinCodeName, loggedIn ? RR_WEB_NAME : RR_GUEST_NAME,
                PACKET_MAX_PLAYER_NAME);
    SDL_strlcpy(wbnStubJoinCodeCountry, RR_WEB_COUNTRY, 3);
    SDL_strlcpy(wbnStubJoinCodePlayerKey, RR_WEB_KEY, WINBOLONET_KEY_LEN);
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(h);
    loopbackHarnessPump(h);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebIdentityCached == true,
                  "slot %d's join code did not verify", (int)slot);
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_WEB_KEY) == 0,
                  "slot %d holds key '%s', expected '%s'", (int)slot,
                  wbnStubPlayerKey[slot], RR_WEB_KEY);
    *outSlot = slot;
    return 0;
}

/* The keep-alive. A connected web slot's code is verified again every
 * WBN_WEB_REVERIFY_TICKS, or WinBolo.net lets it expire. A failure that is
 * not a 404 changes nothing — name, badge and key stay — and the next one
 * tries again. A 404 means the code is gone, and it is never sent again. */
int run_reauth_web_keepalive_reverifies(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    uint8_t flags;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 6305));
    UT_ASSERT(rrSetupWebStamped(&h, &slot, /*loggedIn*/ true) == 0);

    /* Not due yet: nothing goes out. */
    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == 1,
                  "%d join-code verifies queued before the keep-alive fell "
                  "due, expected only the first", wbnStubJoinCodeQueueCalls);

    /* Due: the kept code goes out again. */
    threadsWaitForMutex();
    transportUdpServerDueWebReverifyForTest(slot);
    threadsReleaseMutex();
    loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == 2,
                  "%d join-code verifies queued once the keep-alive fell due, "
                  "expected 2", wbnStubJoinCodeQueueCalls);
    UT_ASSERT_MSG(strcmp(wbnStubJoinCodeLast, RR_JOIN_CODE) == 0,
                  "the keep-alive verified '%s', expected the kept '%s'",
                  wbnStubJoinCodeLast, RR_JOIN_CODE);

    /* A 5xx: nothing changes. */
    wbnStubJoinCodeOk         = FALSE;
    wbnStubVerifyResultStatus = 503;
    wbnStubVerifyResultReady  = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);
    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG(wbnStubApplyJoinCodeCalls == 2,
                  "the keep-alive reply was not read (%d replies read)",
                  wbnStubApplyJoinCodeCalls);
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "a failed keep-alive took the badge (flags 0x%02x)",
                  (unsigned)flags);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].playerName,
                         RR_WEB_NAME) == 0,
                  "a failed keep-alive left the name '%s', expected '%s'",
                  udpServer.clients[slot].playerName, RR_WEB_NAME);
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_WEB_KEY) == 0,
                  "a failed keep-alive left key '%s', expected '%s'",
                  wbnStubPlayerKey[slot], RR_WEB_KEY);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebCodeDead == false,
                  "a 503 marked the code dead");

    /* It tries again at the next interval. */
    threadsWaitForMutex();
    transportUdpServerDueWebReverifyForTest(slot);
    threadsReleaseMutex();
    loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == 3,
                  "%d join-code verifies queued after a 503 and the next "
                  "interval, expected 3", wbnStubJoinCodeQueueCalls);

    /* A 404: the code is gone for good. */
    wbnStubVerifyResultStatus = 404;
    wbnStubVerifyResultReady  = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);
    UT_ASSERT_MSG(udpServer.clients[slot].wbnWebCodeDead == true,
                  "a 404 did not mark the code dead");
    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    transportUdpServerDueWebReverifyForTest(slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG((flags & PLAYER_FLAG_WBN_VERIFIED) != 0,
                  "a 404 took the badge (flags 0x%02x)", (unsigned)flags);
    for (i = 0; i < 5; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == 3,
                  "a dead code was verified again (%d verifies queued, "
                  "expected 3)", wbnStubJoinCodeQueueCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* What a session rotation does to the slot before the rekey broadcast: the
 * old session's keys are gone, the sim has cleared every badge, and the
 * server holds a new key. */
static void rrRotate(LoopbackHarness *h, BYTE slot) {
    uint8_t flags;
    threadsWaitForMutex();
    wbnStubPlayerKey[slot][0] = '\0';
    flags = playersGetClientFlags(&serverSimGetGameSim(h->sim)->plyrs, slot);
    playersSetClientFlags(&serverSimGetGameSim(h->sim)->plyrs, slot,
                          (uint8_t)(flags & ~PLAYER_FLAG_WBN_VERIFIED));
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY_NEXT, WINBOLONET_KEY_LEN);
    wbnStubJoinEventCalls = 0;
    wbnStubJoinEventMask  = 0;
    wbnStubLastJoinKey[0] = '\0';
    transportUdpServerBroadcastWbnRekey(h->sim);
    threadsReleaseMutex();
}

/* One rotation for a web slot, account or guest. The broadcast queues a
 * verify of the kept code under the new server key; an account has its badge
 * back at once. The verify's reply carries the new game's player_key, and the
 * new game's join goes out once, under it. With failVerify the verify fails
 * instead: the grace sweep then announces the join un-keyed, once, and the
 * name and badge stay. */
static int rrRotationCase(bool loggedIn, bool failVerify, uint32_t seed) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    const char *name = loggedIn ? RR_WEB_NAME : RR_GUEST_NAME;
    uint8_t flags;
    int queued;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, seed));
    UT_ASSERT(rrSetupWebStamped(&h, &slot, loggedIn) == 0);
    queued = wbnStubJoinCodeQueueCalls;

    SDL_strlcpy(wbnStubJoinCodePlayerKey, RR_WEB_KEY_NEXT, WINBOLONET_KEY_LEN);
    rrRotate(&h, slot);

    UT_ASSERT_MSG(wbnStubJoinCodeQueueCalls == queued + 1,
                  "the rotation queued %d join-code verifies for the %s, "
                  "expected one", wbnStubJoinCodeQueueCalls - queued,
                  loggedIn ? "account" : "guest");
    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    if (failVerify) {
        /* The anonymous deadline on this tick: only the verify holds it. */
        wbnJoinArm(&udpServer.clients[slot].wbnJoin, udpServer.tickCount, 0);
    }
    threadsReleaseMutex();
    UT_ASSERT_MSG(((flags & PLAYER_FLAG_WBN_VERIFIED) != 0) == loggedIn,
                  "after the rotation the %s's flags are 0x%02x",
                  loggedIn ? "account" : "guest", (unsigned)flags);
    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 0,
                  "the new game's join went out %d times before the verify "
                  "answered, expected none", wbnStubJoinEventCalls);

    if (failVerify) {
        wbnStubJoinCodeOk         = FALSE;
        wbnStubVerifyResultStatus = 503;
    }
    wbnStubVerifyResultReady = TRUE;
    for (i = 0; i < 3; i++) loopbackHarnessPump(&h);

    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the new game's join went out %d times, expected once",
                  wbnStubJoinEventCalls);
    if (failVerify) {
        UT_ASSERT_MSG(wbnStubLastJoinKey[0] == '\0',
                      "the join went out under key '%s' after a failed "
                      "verify, expected none", wbnStubLastJoinKey);
        UT_ASSERT_MSG(wbnStubPlayerKey[slot][0] == '\0',
                      "slot %d holds key '%s' after a failed verify",
                      (int)slot, wbnStubPlayerKey[slot]);
    } else {
        UT_ASSERT_MSG(strcmp(wbnStubLastJoinKey, RR_WEB_KEY_NEXT) == 0,
                      "the join went out under key '%s', expected the new "
                      "game's '%s'", wbnStubLastJoinKey, RR_WEB_KEY_NEXT);
        UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_WEB_KEY_NEXT) == 0,
                      "slot %d holds key '%s', expected the new game's '%s'",
                      (int)slot, wbnStubPlayerKey[slot], RR_WEB_KEY_NEXT);
    }
    threadsWaitForMutex();
    flags = playersGetClientFlags(&serverSimGetGameSim(h.sim)->plyrs, slot);
    threadsReleaseMutex();
    UT_ASSERT_MSG(((flags & PLAYER_FLAG_WBN_VERIFIED) != 0) == loggedIn,
                  "the %s's flags are 0x%02x once the verify answered",
                  loggedIn ? "account" : "guest", (unsigned)flags);
    UT_ASSERT_MSG(strcmp(udpServer.clients[slot].playerName, name) == 0,
                  "the slot is named '%s' after the rotation, expected '%s'",
                  udpServer.clients[slot].playerName, name);

    for (i = 0; i < 10; i++) loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubJoinEventCalls == 1,
                  "the new game's join went out %d times in total, expected "
                  "once", wbnStubJoinEventCalls);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

int run_reauth_web_rotation_reverify_keys_join(void) {
    UT_ASSERT(rrRotationCase(/*loggedIn*/ true, /*failVerify*/ false,
                             6306) == 0);
    UT_ASSERT(rrRotationCase(/*loggedIn*/ false, /*failVerify*/ false,
                             6307) == 0);
    return 0;
}

int run_reauth_web_rotation_reverify_failure_unkeyed(void) {
    UT_ASSERT(rrRotationCase(/*loggedIn*/ true, /*failVerify*/ true,
                             6308) == 0);
    UT_ASSERT(rrRotationCase(/*loggedIn*/ false, /*failVerify*/ true,
                             6309) == 0);
    return 0;
}

/* A second reauth while the slot's verify is still out is refused: one verify
 * per slot on the worker, however many REAUTH datagrams arrive. The token is
 * the client's to send, and each verify holds the worker for a round trip, so
 * without the refusal one client could queue a verify per datagram behind the
 * register and the leaves every other slot depends on. The refusal ends with
 * the hold: once it lapses (or the result lands) a reauth queues again. */
int run_reauth_repeat_while_verify_out_refused(void) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true,
                                   NULL, /*seed*/ 5151));
    UT_ASSERT(rrSetupHeldReauth(&h, &slot) == 0);
    UT_ASSERT_MSG(wbnStubVerifyQueueCalls == 1,
                  "the setup queued %d verifies, expected 1",
                  wbnStubVerifyQueueCalls);

    /* Five more, straight into the handler the dispatcher calls, with the
     * first verify still unanswered. */
    threadsWaitForMutex();
    for (i = 0; i < 5; i++) {
        transportUdpServerHandleWbnReauth(h.sim, slot, RR_TOKEN);
    }
    threadsReleaseMutex();
    UT_ASSERT_MSG(wbnStubVerifyQueueCalls == 1,
                  "%d verifies queued for slot %d with one already "
                  "outstanding, expected the repeats refused",
                  wbnStubVerifyQueueCalls, (int)slot);
    UT_ASSERT_MSG(udpServerReauthVerifyOutstanding(slot, udpServer.tickCount),
                  "slot %d's pending entry was lost to a refused reauth",
                  (int)slot);

    /* The hold lapses with no result: the slot may ask again. */
    threadsWaitForMutex();
    transportUdpServerExpireReauthHoldForTest(slot);
    transportUdpServerHandleWbnReauth(h.sim, slot, RR_TOKEN);
    threadsReleaseMutex();
    UT_ASSERT_MSG(wbnStubVerifyQueueCalls == 2,
                  "a reauth after the hold lapsed left %d verifies queued in "
                  "total, expected 2", wbnStubVerifyQueueCalls);

    /* And that one is the entry: its result stamps the slot. */
    wbnStubVerifyOk          = TRUE;
    wbnStubVerifyResultReady = TRUE;
    loopbackHarnessPump(&h);
    loopbackHarnessPump(&h);
    UT_ASSERT_MSG(wbnStubApplyVerifyCalls == 1,
                  "the replacement verify's result was applied %d times, "
                  "expected once", wbnStubApplyVerifyCalls);
    UT_ASSERT_MSG(strcmp(wbnStubPlayerKey[slot], RR_TOKEN) == 0,
                  "slot %d holds key '%s', expected '%s'",
                  (int)slot, wbnStubPlayerKey[slot], RR_TOKEN);

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);
    return 0;
}

/* ================================================================ */
/* The recording of a sign-in                                        */
/* ================================================================ */

/* Starts the round in the open recording on the first tick the server runs,
 * as server_dedicated_log.c's pre-tick hook does. A lobby snapshot, with every
 * seat empty, comes first: serverSimLogTick writes one there when the tick is
 * due a snapshot, as the first tick of a dedicated server's round is. */
static ServerSim *s_recSim;
static bool       s_recRoundPending;

static void rrRecordHook(void) {
    if (s_recRoundPending && s_recSim != NULL &&
        serverSimGetState(s_recSim) == serverStateRunning) {
        s_recRoundPending = false;
        logWriteSnapshot(s_recSim, TRUE);
        logSetLobbyMode(FALSE);
        logAddEvent(log_LobbyExit, 0, 0, 0, 0, 0, NULL);
        logWriteSnapshot(s_recSim, TRUE);
    }
}

/* Opens a lobby recording of sim and announces the player in slot, as
 * server_dedicated_log.c does at the top of a lobby. */
static bool rrRecordLobby(ServerSim *sim, const char *fname, BYTE slot, const char *name) {
    char pstr[64];
    remove(fname);
    s_recSim = sim;
    s_recRoundPending = true;
    logSetStopHook(NULL);
    logSetPreTickHook(rrRecordHook);
    logSetLobbyMode(TRUE);
    if (!logStart((char *)fname, sim, 0, MAX_TANKS, FALSE)) return false;
    logAddEvent(log_LobbyEnter, 0, 0, 0, 0, 0, NULL);
    pstr[0] = (char)strlen(name);
    memcpy(pstr + 1, name, strlen(name));
    logAddEvent(log_PlayerJoined, slot, 'X', 'X',
                playersGetAccountFlags(&serverSimGetGameSim(sim)->plyrs, slot), 0, pstr);
    return true;
}

static void rrRecordEnd(void) {
    logStop();
    logSetPreTickHook(NULL);
    logSetLobbyMode(FALSE);
    s_recSim = NULL;
}

/* What wbvsummary says of the player in slot, in the file's first round:
 * account 1, 0 or -1 for null, and bot. -2 when there is no such player. */
static int rrSummaryAccount(const char *fname, BYTE slot, bool *bot) {
    LvSummaryOptions opt;
    LvSummaryOutput out;
    cJSON *doc, *pl;
    uint8_t *bytes;
    long sz;
    int got = -2;
    FILE *f = fopen(fname, "rb");
    if (f == NULL) return -2;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    bytes = (uint8_t *)malloc((size_t)sz);
    if (bytes == NULL || fread(bytes, 1, (size_t)sz, f) != (size_t)sz) sz = 0;
    fclose(f);
    memset(&opt, 0, sizeof(opt));
    if (lvSummaryRun(bytes, (size_t)sz, &opt, &out) != LV_SUMMARY_OK) {
        free(bytes);
        return -2;
    }
    free(bytes);
    doc = cJSON_Parse(out.summary);
    lvSummaryOutputFree(&out);
    cJSON_ArrayForEach(pl, cJSON_GetObjectItem(
                               cJSON_GetArrayItem(cJSON_GetObjectItem(doc, "rounds"), 0),
                               "players")) {
        const cJSON *s = cJSON_GetObjectItem(pl, "slot");
        const cJSON *a = cJSON_GetObjectItem(pl, "account");
        if (!cJSON_IsNumber(s) || s->valueint != slot) continue;
        got = cJSON_IsTrue(a) ? 1 : cJSON_IsFalse(a) ? 0 : cJSON_IsNull(a) ? -1 : -2;
        *bot = cJSON_IsTrue(cJSON_GetObjectItem(pl, "bot"));
        break;
    }
    cJSON_Delete(doc);
    return got;
}

static bool rrRoundRunning(LoopbackHarness *h, void *user) {
    (void)user;
    return serverSimGetState(h->sim) == serverStateRunning;
}

/* A player who joined the lobby unverified signs in over the wire, in the
 * lobby or once the round runs, in a recording of both. */
static int rrRecordedCase(const char *fname, bool inRound, uint32_t seed) {
    LoopbackHarness h;
    BYTE slot = MAX_TANKS;
    char got[256], want[64];
    int i, account;
    bool bot = true;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, RR_JOIN_NAME, /*lobbyMode*/ true, NULL, seed));
    UT_ASSERT(loopbackHarnessPumpUntil(&h, RR_CONNECT_PUMPS, rrClientJoined, NULL) > 0);
    threadsWaitForMutex();
    UT_ASSERT(rrRecordLobby(h.sim, fname, clientSimGetMyPlayerNum(h.cs), RR_JOIN_NAME));
    threadsReleaseMutex();
    for (i = 0; i < 20; i++) loopbackHarnessPump(&h);

    for (i = 0; i < 2; i++) {
        if (i == (inRound ? 1 : 0)) {
            if (rrSetupHeldReauth(&h, &slot) != 0) return 1;
            wbnStubVerifyOk          = TRUE;
            wbnStubVerifyResultReady = TRUE;
            loopbackHarnessPump(&h);
            loopbackHarnessPump(&h);
        } else {
            UT_ASSERT(loopbackHarnessTriggerGameStart(&h));
            UT_ASSERT_MSG(loopbackHarnessPumpUntil(&h, 4000, rrRoundRunning, NULL) > 0,
                          "the round never started");
        }
    }
    for (i = 0; i < 120; i++) loopbackHarnessPump(&h);
    threadsWaitForMutex();
    rrRecordEnd();
    threadsReleaseMutex();

    wbnStubRunning = FALSE;
    wbnStubServerKey[0] = '\0';
    rrResetStub();
    loopbackHarnessStop(&h);

    UT_ASSERT(ut_logAccountText(fname, got, sizeof(got)));
    account = rrSummaryAccount(fname, slot, &bot);
    remove(fname);
    snprintf(want, sizeof(want), "J%d A%d:00 A%d:01", slot, slot, slot);
    UT_ASSERT_MSG(strcmp(got, want) == 0, "the recording has '%s', expected '%s'", got, want);
    UT_ASSERT_MSG(account == 1, "wbvsummary's account is %d, expected true", account);
    UT_ASSERT(!bot);
    return 0;
}

int run_reauth_recorded_in_lobby(void) {
    return rrRecordedCase("test_reauth_recorded_lobby.wbv", false, 9140);
}

int run_reauth_recorded_in_round(void) {
    return rrRecordedCase("test_reauth_recorded_round.wbv", true, 9141);
}

/* A web account is stamped from its join code. The return to the lobby takes
 * the flag away and the next lobby's recording says so, until the slot is
 * verified for the new game. */
int run_reauth_web_recorded(void) {
    static const char fname[] = "test_reauth_recorded_web.wbv";
    ServerSim *sim = rrBareSim();
    const BYTE web = 2;
    char first[256], second[256];

    UT_ASSERT(sim != NULL);
    threadsWaitForMutex();
    logCreate();
    rrBareSeat(sim, 1, "Desk", CLIENT_TYPE_WINDOWS, false);
    UT_ASSERT(rrRecordLobby(sim, fname, 1, "Desk"));
    logWriteTick();
    if (rrBareWebVerify(sim, web, "web1234", /*loggedIn*/ true, RR_WEB_NAME) != 0) {
        threadsReleaseMutex();
        return 1;
    }
    logWriteTick();
    rrRecordEnd();
    UT_ASSERT(ut_logAccountText(fname, first, sizeof(first)));

    serverSimReturnToLobby(sim);
    UT_ASSERT(rrRecordLobby(sim, fname, web, RR_WEB_NAME));
    logWriteTick();
    SDL_strlcpy(wbnStubServerKey, RR_SERVER_KEY_NEXT, WINBOLONET_KEY_LEN);
    transportUdpServerBroadcastWbnRekey(sim);
    logWriteTick();
    rrRecordEnd();
    UT_ASSERT(ut_logAccountText(fname, second, sizeof(second)));
    remove(fname);
    threadsReleaseMutex();
    rrBareEnd(sim);

    UT_ASSERT_MSG(strcmp(first, "J1 A1:00 J2 A2:01") == 0, "first file: %s", first);
    UT_ASSERT_MSG(strcmp(second, "J2 A1:00 A2:00 A2:01") == 0, "second file: %s", second);
    return 0;
}
