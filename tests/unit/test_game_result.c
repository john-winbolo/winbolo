/*
 * The result of a round, as WinBolo.net is told it (test_game_result.c).
 *
 * When a round ends the sim builds a WbnGameResult (serverSimBuildGameResult)
 * and hands it to the WinBolo.net module, which posts it to server/game_over
 * ahead of the session's quit. The result says why the round ended, which
 * teams won, what each team held, and lists every stay of every player who
 * was in the round, the ones who left before the end included.
 *
 * What these cases pin:
 *   - the reason and the winning teams for every way a round ends: a sweep
 *     by an alliance, a sweep by a lobby team, a surrender (with a third,
 *     bot-only team), the time limit, a limit of ticks, a vote, the last
 *     human leaving, a scenario with a winner and with none, a round of bots
 *     only, a server with no lobby, an emptied server and a closing one;
 *   - the list of stays: a row per connected seat at the start, a row for a
 *     join during the round, a leave and a rejoin giving two rows, the key a
 *     leaver held kept after the seat's key is emptied, the list capped at
 *     64 with the oldest finished stay dropped and the cut reported;
 *   - the result is handed over once per round, at the game-over edge, on a
 *     server with no lobby too, and the WIN events are still sent.
 *
 * The result is read two ways: straight from serverSimBuildGameResult, and
 * from the winbolonetServerSetGameOver spy in test_stubs.c
 * (wbnStubLastGameOver), which only records while wbnStubRunning is TRUE.
 * A seat's WinBolo.net key is whatever the case puts in wbnStubPlayerKey.
 * Base state is poked directly on the GameSim, as test_base_win_resolve.c
 * does.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* returnToLobby*, roundStays, botMgr */
#include "server_sim_scenario.h"   /* serverSimApplyScenarioOp — end_round */
#include "server_sim_lifecycle.h"  /* serverSimBuildGameResult and the rest */
#include "control_event.h"
#include "client_sim.h"            /* GAME_VOTE_KIND_* / GAME_VOTE_TOGGLE_* */
#include "game_sim.h"              /* GameSim.bs */
#include "bases.h"                 /* basesGetNumBases */
#include "everard_map.h"           /* E_MAP */
#include "../../src/winbolonet/winbolonet_core.h"
#include "../../src/winbolonet/winbolonet_server.h"  /* WbnGameResult */
#include "test_harness.h"

/* WinBolo.net stub surface, defined in test_stubs.c. */
extern bool          wbnStubRunning;
extern char          wbnStubPlayerKey[][WINBOLONET_KEY_LEN];
extern int           wbnStubGameOverCalls;
extern bool          wbnStubGameOverHeld;
extern WbnGameResult wbnStubLastGameOver;
extern int           wbnStubWinEventCalls;
extern uint16_t      wbnStubWinEventMask;

/* Keys as WinBolo.net issues them: 32 lower-case hex characters. */
#define GR_KEY_A "a1b2c3d4e5f60718293a4b5c6d7e8f90"
#define GR_KEY_B "b2c3d4e5f60718293a4b5c6d7e8f90a1"
#define GR_KEY_C "c3d4e5f60718293a4b5c6d7e8f90a1b2"

/* Armour comfortably above the capture threshold: a held base. */
#define GR_ARMOUR_HELD 50

/* Generous: a countdown that never expires still ends the loop. */
#define GR_TICK_GUARD 1200

/* serverSimTick runs two half-steps, and the round's clock counts
 * half-steps at 100 a second, so 50 calls are one second of play. */
#define GR_CALLS_PER_SEC 50

/* ----------------------------------------------------------------
 * Fixtures.
 * ---------------------------------------------------------------- */

static void grResetStubs(void) {
    int i;
    wbnStubRunning = FALSE;
    wbnStubGameOverCalls = 0;
    wbnStubGameOverHeld = FALSE;
    memset(&wbnStubLastGameOver, 0, sizeof(wbnStubLastGameOver));
    wbnStubWinEventCalls = 0;
    wbnStubWinEventMask = 0;
    for (i = 0; i < MAX_TANKS; i++) {
        wbnStubPlayerKey[i][0] = '\0';
    }
}

/* A running server with no players yet. */
static ServerSim *grRunningSim(bool lobby) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim;

    grResetStubs();
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, lobby);
    serverSimSetQuitOnWin(sim, !lobby);
    serverSimStartGame(sim);
    return sim;
}

static void grDestroy(ServerSim *sim) {
    int i;
    /* The bots here are a flag on the seat, with no runner behind them for
     * the bot manager to tear down. */
    for (i = 0; i < MAX_TANKS; i++) {
        sim->botMgr.bots[i].active = false;
    }
    serverSimDestroy(sim);
    grResetStubs();
}

static void grAddHuman(ServerSim *sim, BYTE slot, const char *name, BYTE team,
                       const char *key) {
    serverSimAddPlayer(sim, slot, name, false);
    serverSimSetTeam(sim, slot, team);
    SDL_strlcpy(wbnStubPlayerKey[slot], key, WINBOLONET_KEY_LEN);
}

/* A seat the sim reads as a bot, with the path its brain was loaded from. */
static void grAddBot(ServerSim *sim, BYTE slot, const char *name, BYTE team,
                     const char *brainPath) {
    serverSimAddPlayer(sim, slot, name, false);
    serverSimSetTeam(sim, slot, team);
    sim->lobbyPlayers[slot].isBot = TRUE;
    sim->botMgr.bots[slot].active = true;
    SDL_strlcpy(sim->botMgr.bots[slot].brainPath, brainPath,
                sizeof(sim->botMgr.bots[slot].brainPath));
}

/* What the server's transport does when a player goes: the key is copied
 * into the stay, WinBolo.net is told and empties the seat's key, and the
 * seat is cleared. */
static void grLeave(ServerSim *sim, BYTE slot) {
    serverSimRoundStayKeepKey(sim, slot);
    winboloNetClientLeaveGame(slot, 0, 0, 0);
    serverSimRemovePlayer(sim, slot);
}

/* What botManagerRemoveBot does around the removal: the bot stops reading
 * as active first, and the slot is flagged for the length of the call. */
static void grRemoveBot(ServerSim *sim, BYTE slot) {
    sim->botMgr.bots[slot].active = false;
    sim->botMgr.removingBotSlot = (BYTE)(slot + 1);
    serverSimRemovePlayer(sim, slot);
    sim->botMgr.removingBotSlot = 0;
}

static void grSetAllBases(ServerSim *sim, BYTE owner) {
    GameSim *gs = serverSimGetGameSim(sim);
    BYTE n, i;
    if (gs == NULL) return;
    n = basesGetNumBases(&gs->bs);
    for (i = 0; i < n; i++) {
        (*gs->bs).item[i].owner  = owner;
        (*gs->bs).item[i].armour = GR_ARMOUR_HELD;
    }
}

static void grPlay(ServerSim *sim, int calls) {
    int i;
    for (i = 0; i < calls && serverSimGetState(sim) == serverStateRunning; i++) {
        serverSimTick(sim);
    }
}

static bool grTickToGameOver(ServerSim *sim) {
    grPlay(sim, GR_TICK_GUARD);
    return serverSimGetState(sim) == serverStateGameOver;
}

/* The result as the sim builds it for the reason the round ended with. The
 * struct is some 12 KB, so the cases keep it on the heap. */
static WbnGameResult *grBuild(ServerSim *sim) {
    WbnGameResult *r = (WbnGameResult *)malloc(sizeof(*r));
    if (r == NULL) return NULL;
    if (!serverSimBuildGameResult(sim, sim->returnToLobbyReason, r)) {
        free(r);
        return NULL;
    }
    return r;
}

static const WbnGameResultTeam *grTeam(const WbnGameResult *r, BYTE team) {
    int i;
    for (i = 0; i < r->numTeams; i++) {
        if (r->teams[i].team == team) return &r->teams[i];
    }
    return NULL;
}

/* The n-th stay (0-based) of a seat, in the order the result lists them. */
static const WbnGameResultStay *grStay(const WbnGameResult *r, BYTE slot, int n) {
    int i;
    for (i = 0; i < r->numStays; i++) {
        if (r->stays[i].slot != slot) continue;
        if (n == 0) return &r->stays[i];
        n--;
    }
    return NULL;
}

static bool grWinnersAre(const WbnGameResult *r, int count, BYTE a, BYTE b) {
    if (r->numWinnerTeams != count) return false;
    if (count >= 1 && r->winnerTeams[0] != a) return false;
    if (count >= 2 && r->winnerTeams[1] != b) return false;
    return true;
}

/* Every team row agrees with the winners: null results with none, win for
 * the winners and loss for the rest with some. */
static bool grTeamResultsAgree(const WbnGameResult *r) {
    int i, w;
    for (i = 0; i < r->numTeams; i++) {
        bool won = false;
        for (w = 0; w < r->numWinnerTeams; w++) {
            if (r->winnerTeams[w] == r->teams[i].team) won = true;
        }
        if (r->numWinnerTeams == 0) {
            if (r->teams[i].result != WBN_TEAM_RESULT_NONE) return false;
        } else if (r->teams[i].result !=
                   (won ? WBN_TEAM_RESULT_WIN : WBN_TEAM_RESULT_LOSS)) {
            return false;
        }
    }
    return true;
}

#define GR_FAIL(...)                                                        \
    do {                                                                    \
        fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                \
        fprintf(stderr, __VA_ARGS__);                                       \
        fprintf(stderr, "\n");                                              \
        rc = 1;                                                             \
        goto done;                                                          \
    } while (0)

#define GR_CHECK(cond, ...)                                                 \
    do {                                                                    \
        if (!(cond)) GR_FAIL(__VA_ARGS__);                                  \
    } while (0)

/* ================================================================
 * 1. A sweep by two players who are allied, with a leaver and a bot.
 * ================================================================ */
int run_game_result_all_bases_alliance(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    const WbnGameResultStay *p;
    const WbnGameResultTeam *t;
    BYTE numBases;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    /* Two on one side, one alone who leaves, and a bot alone. */
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 1, GR_KEY_B);
    grAddHuman(sim, 2, "Drifter", 3, GR_KEY_C);
    grAddBot(sim, 3, "GoalHunter 1", 4, "Brains/GoalHunter/init.lua");
    numBases = basesGetNumBases(&serverSimGetGameSim(sim)->bs);

    grPlay(sim, 3 * GR_CALLS_PER_SEC);
    grLeave(sim, 2);
    GR_CHECK(wbnStubPlayerKey[2][0] == '\0',
             "setup: the leave did not empty the seat's key");
    grPlay(sim, 2 * GR_CALLS_PER_SEC);

    grSetAllBases(sim, 0);
    GR_CHECK(grTickToGameOver(sim), "the sweep never ended the round");
    GR_CHECK(sim->returnToLobbyReason == RETURN_REASON_BASE_WIN,
             "the round ended for reason %u, expected a base win",
             (unsigned)sim->returnToLobbyReason);

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverAllBases, "reason %d, expected all_bases",
             (int)r->reason);
    GR_CHECK(grWinnersAre(r, 1, 1, 0),
             "the winners are %d team(s) starting with %u, expected team 1 "
             "alone", (int)r->numWinnerTeams, (unsigned)r->winnerTeams[0]);
    GR_CHECK(r->surrenderedTeam == 0, "a sweep named a surrendered team");
    GR_CHECK(r->durationS >= 5 && r->durationS <= 6,
             "the round lasted %u s, expected about 5", (unsigned)r->durationS);
    GR_CHECK(r->endTick == sim->tick, "end_tick is not the sim's tick");
    GR_CHECK(r->text[0] == '\0', "a sweep carried a scenario line");
    GR_CHECK(grTeamResultsAgree(r), "a team's result disagrees with the winners");

    t = grTeam(r, 1);
    GR_CHECK(t != NULL && t->result == WBN_TEAM_RESULT_WIN,
             "team 1 is not listed as the winner");
    GR_CHECK(t->bases == numBases, "team 1 holds %u bases, expected all %u",
             (unsigned)t->bases, (unsigned)numBases);
    t = grTeam(r, 4);
    GR_CHECK(t != NULL && t->result == WBN_TEAM_RESULT_LOSS && t->bases == 0,
             "the bot's team is not listed as a loser with no bases");
    /* The leaver's team is still there: the rejoin record is holding it for
     * them. */
    t = grTeam(r, 3);
    GR_CHECK(t != NULL && t->result == WBN_TEAM_RESULT_LOSS,
             "the leaver's team, held by their rejoin record, is not listed "
             "as a loser");

    GR_CHECK(r->numStays == 4, "%d stays, expected 4", (int)r->numStays);
    GR_CHECK(r->staysTruncated == false, "the list reads as cut short");
    p = grStay(r, 0, 0);
    GR_CHECK(p != NULL && strcmp(p->name, "Acro") == 0 && p->team == 1 &&
             !p->bot && !p->left && p->joinedS == 0,
             "seat 0's stay is wrong");
    GR_CHECK(strcmp(p->playerKey, GR_KEY_A) == 0,
             "seat 0's key is '%s', expected the key it was issued",
             p->playerKey);
    p = grStay(r, 2, 0);
    GR_CHECK(p != NULL && strcmp(p->name, "Drifter") == 0,
             "the leaver's stay does not carry their name");
    GR_CHECK(p->team == 3, "the leaver's team is %u, expected 3",
             (unsigned)p->team);
    GR_CHECK(p->left && p->leftS == 3,
             "the leaver left at %u s (left=%d), expected 3",
             (unsigned)p->leftS, (int)p->left);
    GR_CHECK(strcmp(p->playerKey, GR_KEY_C) == 0,
             "the leaver's key is '%s': it was not kept when the seat's key "
             "was emptied", p->playerKey);
    p = grStay(r, 3, 0);
    GR_CHECK(p != NULL && p->bot && p->playerKey[0] == '\0',
             "the bot's stay is not a bot with no key");
    GR_CHECK(strcmp(p->brain, "GoalHunter") == 0,
             "the bot's brain is '%s', expected GoalHunter", p->brain);
    GR_CHECK(grStay(r, 0, 0)->brain[0] == '\0', "a human has a brain name");

    /* The edge hands it over once, and still sends the WIN events. */
    wbnStubRunning = TRUE;
    serverSimResolveGameOver(sim);
    GR_CHECK(wbnStubGameOverCalls == 1 && wbnStubGameOverHeld == TRUE,
             "the game-over edge handed over %d results, expected 1",
             wbnStubGameOverCalls);
    GR_CHECK(wbnStubLastGameOver.reason == wbnGameOverAllBases &&
             wbnStubLastGameOver.numStays == 4,
             "the result handed over is not the round's");
    GR_CHECK((wbnStubWinEventMask & 0x3u) == 0x3u,
             "the WIN events were not sent for both winners, mask 0x%04x",
             (unsigned)wbnStubWinEventMask);
    serverSimResolveGameOver(sim);
    GR_CHECK(wbnStubGameOverCalls == 1,
             "a second resolve handed the result over again");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 2. A lobby team sweeps; a player with no key; a late joiner.
 * ================================================================ */
int run_game_result_team_win(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    const WbnGameResultStay *p;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Visitor", 1, "");
    grAddHuman(sim, 2, "Min", 2, GR_KEY_B);
    serverSimSetTeamMeta(sim, 1, 0, 0, 0, (const uint8_t *)"Red", 3);
    serverSimSetTeamMeta(sim, 2, 1, 1, 0, (const uint8_t *)"Blue", 4);
    grPlay(sim, 4 * GR_CALLS_PER_SEC);
    grAddHuman(sim, 3, "Latecomer", 2, GR_KEY_C);
    grPlay(sim, GR_CALLS_PER_SEC);

    grSetAllBases(sim, 2);
    GR_CHECK(grTickToGameOver(sim), "the sweep never ended the round");
    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverAllBases && grWinnersAre(r, 1, 2, 0),
             "expected all_bases won by team 2");
    GR_CHECK(grTeamResultsAgree(r), "a team's result disagrees with the winners");
    GR_CHECK(r->numTeams == 2, "%d team rows, expected 2", (int)r->numTeams);
    GR_CHECK(strcmp(grTeam(r, 1)->name, "Red") == 0 &&
             strcmp(grTeam(r, 2)->name, "Blue") == 0,
             "the team names are '%s' and '%s', expected Red and Blue",
             grTeam(r, 1)->name, grTeam(r, 2)->name);
    GR_CHECK(grTeam(r, 1)->result == WBN_TEAM_RESULT_LOSS &&
             grTeam(r, 2)->result == WBN_TEAM_RESULT_WIN,
             "the results are not loss for team 1 and win for team 2");
    p = grStay(r, 1, 0);
    GR_CHECK(p != NULL && p->playerKey[0] == '\0' && !p->bot,
             "a player with no key does not read as a human with no key");
    p = grStay(r, 3, 0);
    GR_CHECK(p != NULL && p->joinedS == 4 && !p->left && p->team == 2,
             "the late joiner joined at %u s, expected 4",
             p != NULL ? (unsigned)p->joinedS : 0u);
    GR_CHECK(strcmp(p->playerKey, GR_KEY_C) == 0,
             "the late joiner's key is not the key it was issued");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 3. A surrender. The vote needs exactly two teams with a human on them, so
 *    a third team is a team of bots: it wins with the side that held out.
 * ================================================================ */
int run_game_result_surrender(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Quitter", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Sidekick", 1, GR_KEY_B);
    grAddHuman(sim, 2, "Holdout", 2, GR_KEY_C);
    grAddBot(sim, 3, "Bot 1", 3, "Brains/GoalHunter/init.lua");

    serverSimGameVoteToggle(sim, 0, GAME_VOTE_KIND_SURRENDER,
                            GAME_VOTE_TOGGLE_OPEN_ONLY);
    serverSimGameVoteToggle(sim, 1, GAME_VOTE_KIND_SURRENDER,
                            GAME_VOTE_TOGGLE_YES);
    GR_CHECK(sim->returnToLobbyReason == RETURN_REASON_SURRENDER,
             "setup: the surrender did not pass (reason %u)",
             (unsigned)sim->returnToLobbyReason);
    GR_CHECK(grTickToGameOver(sim), "the surrender never ended the round");

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverSurrender, "reason %d, expected surrender",
             (int)r->reason);
    GR_CHECK(r->surrenderedTeam == 1, "team %u surrendered, expected 1",
             (unsigned)r->surrenderedTeam);
    GR_CHECK(grWinnersAre(r, 2, 2, 3),
             "%d winning team(s), expected teams 2 and 3",
             (int)r->numWinnerTeams);
    GR_CHECK(grTeamResultsAgree(r), "a team's result disagrees with the winners");
    GR_CHECK(grTeam(r, 1) != NULL &&
             grTeam(r, 1)->result == WBN_TEAM_RESULT_LOSS,
             "the team that gave up is not listed as the loser");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 4. The endings with no winner, each with one side holding every base:
 *    what the bases say does not make a winner of anybody.
 * ================================================================ */

/* A two-team round a second in, about to end. */
static ServerSim *grNoWinnerSim(void) {
    ServerSim *sim = grRunningSim(true);
    if (sim == NULL) return NULL;
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    grPlay(sim, GR_CALLS_PER_SEC);
    return sim;
}

static int grExpectNoWinner(ServerSim *sim, uint8_t wantStored,
                            WbnGameOverReason wantReason) {
    WbnGameResult *r = NULL;
    int rc = 0;

    GR_CHECK(serverSimGetState(sim) == serverStateGameOver,
             "the round did not end (state %d)", (int)serverSimGetState(sim));
    GR_CHECK(sim->returnToLobbyReason == wantStored,
             "the round ended for reason %u, expected %u",
             (unsigned)sim->returnToLobbyReason, (unsigned)wantStored);
    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wantReason, "reason %d, expected %d", (int)r->reason,
             (int)wantReason);
    GR_CHECK(r->numWinnerTeams == 0, "%d winning team(s), expected none",
             (int)r->numWinnerTeams);
    GR_CHECK(r->surrenderedTeam == 0, "a surrendered team was named");
    GR_CHECK(grTeamResultsAgree(r), "a team has a result with no winner");
    GR_CHECK(r->numTeams == 2 && r->numStays == 2,
             "%d team rows and %d stays, expected 2 and 2", (int)r->numTeams,
             (int)r->numStays);

done:
    free(r);
    return rc;
}

int run_game_result_time_limit(void) {
    ServerSim *sim = grNoWinnerSim();
    int rc;

    UT_ASSERT(sim != NULL);
    sim->gameLength = 3;
    grPlay(sim, 20);
    rc = grExpectNoWinner(sim, RETURN_REASON_TIME_LIMIT, wbnGameOverTimeLimit);
    grDestroy(sim);
    return rc;
}

int run_game_result_tick_limit(void) {
    ServerSim *sim = grNoWinnerSim();
    int rc;

    UT_ASSERT(sim != NULL);
    sim->gameTickLimit = 4;
    sim->gameTicksRun = 0;
    grPlay(sim, 20);
    rc = grExpectNoWinner(sim, RETURN_REASON_TICK_LIMIT, wbnGameOverTickLimit);
    grDestroy(sim);
    if (rc != 0) return rc;

    /* -ticklimit, the other limit of ticks. */
    sim = grNoWinnerSim();
    UT_ASSERT(sim != NULL);
    sim->tickLimit = 4;
    sim->ticksRun = 0;
    grPlay(sim, 20);
    rc = grExpectNoWinner(sim, RETURN_REASON_TICK_LIMIT, wbnGameOverTickLimit);
    grDestroy(sim);
    return rc;
}

int run_game_result_vote_lobby(void) {
    ServerSim *sim = grNoWinnerSim();
    int rc;

    UT_ASSERT(sim != NULL);
    /* The state a passed back-to-lobby vote leaves, with one side holding
     * the whole map when its countdown runs out. */
    sim->returnToLobbyReason = RETURN_REASON_MANUAL_VOTE;
    sim->returnToLobbyTicks = 6;
    grSetAllBases(sim, 0);
    grPlay(sim, 20);
    rc = grExpectNoWinner(sim, RETURN_REASON_MANUAL_VOTE, wbnGameOverVoteLobby);
    grDestroy(sim);
    return rc;
}

/* A limit that runs out while a vote's countdown is running leaves the
 * round the vote's: the lobby line and the result both say so. */
int run_game_result_limit_keeps_vote_reason(void) {
    ServerSim *sim = grNoWinnerSim();
    int rc;

    UT_ASSERT(sim != NULL);
    sim->returnToLobbyReason = RETURN_REASON_MANUAL_VOTE;
    sim->returnToLobbyTicks = 600;
    sim->gameLength = 3;
    grPlay(sim, 20);
    rc = grExpectNoWinner(sim, RETURN_REASON_MANUAL_VOTE, wbnGameOverVoteLobby);
    grDestroy(sim);
    return rc;
}

int run_game_result_abandoned(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    const WbnGameResultStay *p;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 1, GR_KEY_B);
    grAddBot(sim, 2, "GoalHunter 1", 2, "Brains/GoalHunter/init.lua");
    grPlay(sim, 2 * GR_CALLS_PER_SEC);
    grLeave(sim, 0);
    grPlay(sim, GR_CALLS_PER_SEC);
    grSetAllBases(sim, 2);
    grLeave(sim, 1);
    serverSimTick(sim);

    GR_CHECK(serverSimGetState(sim) == serverStateGameOver &&
             sim->returnToLobbyReason == RETURN_REASON_ABANDONED,
             "the last human leaving did not end the round as abandoned");
    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverAbandoned && r->numWinnerTeams == 0,
             "expected abandoned with no winner");
    GR_CHECK(grTeamResultsAgree(r), "a team has a result with no winner");
    /* Both humans are in it although neither is here, and their team is
     * listed: the rejoin records hold it. */
    GR_CHECK(r->numStays == 3, "%d stays, expected 3", (int)r->numStays);
    p = grStay(r, 0, 0);
    GR_CHECK(p != NULL && p->left && p->leftS == 2 &&
             strcmp(p->playerKey, GR_KEY_A) == 0 && p->team == 1,
             "the first leaver's stay is wrong");
    p = grStay(r, 1, 0);
    GR_CHECK(p != NULL && p->left && p->leftS == 3 &&
             strcmp(p->playerKey, GR_KEY_B) == 0,
             "the last leaver's stay is wrong");
    p = grStay(r, 2, 0);
    GR_CHECK(p != NULL && p->bot && !p->left, "the bot's stay is wrong");
    GR_CHECK(grTeam(r, 1) != NULL && grTeam(r, 2) != NULL,
             "both teams should be listed");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 5. A scenario ends the round, naming a winner and naming none.
 * ================================================================ */
static ScnOpResult grEndRound(ServerSim *sim, const char *text, BYTE winner) {
    ScenarioOp op;
    memset(&op, 0, sizeof(op));
    op.type = SCN_OP_END_ROUND;
    op.u.endRound.winnerTeam = winner;
    SDL_strlcpy(op.u.endRound.text, text, sizeof(op.u.endRound.text));
    return serverSimApplyScenarioOp(sim, &op, NULL);
}

int run_game_result_scenario_winner(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    grPlay(sim, GR_CALLS_PER_SEC);
    /* The other side holds every base: the script's word is what counts. */
    grSetAllBases(sim, 1);
    sim->scenarioTeamScores[1].valid = true;
    sim->scenarioTeamScores[1].score = 3;
    sim->scenarioPlayerScores[0].valid = true;
    sim->scenarioPlayerScores[0].score = -40;
    GR_CHECK(grEndRound(sim, "The keep held.", 1) == SCN_OP_OK,
             "setup: end_round was refused");

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverScenario, "reason %d, expected scenario",
             (int)r->reason);
    GR_CHECK(grWinnersAre(r, 1, 1, 0), "the winner is not the team the script "
             "named");
    GR_CHECK(strcmp(r->text, "The keep held.") == 0,
             "the line is '%s', expected the script's", r->text);
    GR_CHECK(grTeamResultsAgree(r), "a team's result disagrees with the winners");
    GR_CHECK(grTeam(r, 1)->hasScore && grTeam(r, 1)->score == 3 &&
             !grTeam(r, 2)->hasScore,
             "the team scores are not 3 for team 1 and none for team 2");
    GR_CHECK(grStay(r, 0, 0)->hasScore && grStay(r, 0, 0)->score == -40 &&
             !grStay(r, 1, 0)->hasScore,
             "the player scores are not -40 for seat 0 and none for seat 1");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

int run_game_result_scenario_no_winner(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    grPlay(sim, GR_CALLS_PER_SEC);
    grSetAllBases(sim, 1);
    GR_CHECK(grEndRound(sim, "", 0) == SCN_OP_OK,
             "setup: end_round was refused");

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverScenario && r->numWinnerTeams == 0,
             "expected scenario with no winner, got %d winner(s)",
             (int)r->numWinnerTeams);
    GR_CHECK(r->text[0] == '\0', "an empty line was not left empty");
    GR_CHECK(grTeamResultsAgree(r), "a team has a result with no winner");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 6. A round of bots only.
 * ================================================================ */
int run_game_result_bots_only(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddBot(sim, 0, "GoalHunter 1", 1, "Brains/GoalHunter/init.lua");
    grAddBot(sim, 1, "Raider 1", 2, "Brains/Raider/opt/init.lua");
    grPlay(sim, GR_CALLS_PER_SEC);
    grSetAllBases(sim, 1);
    GR_CHECK(grTickToGameOver(sim), "the sweep never ended the round");

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverAllBases && grWinnersAre(r, 1, 2, 0),
             "expected all_bases won by team 2");
    GR_CHECK(r->numStays == 2 && r->stays[0].bot && r->stays[1].bot,
             "the two stays are not both bots");
    GR_CHECK(r->stays[0].playerKey[0] == '\0' &&
             r->stays[1].playerKey[0] == '\0', "a bot has a key");
    GR_CHECK(strcmp(r->stays[0].brain, "GoalHunter") == 0 &&
             strcmp(r->stays[1].brain, "Raider") == 0,
             "the brains are '%s' and '%s', expected GoalHunter and Raider",
             r->stays[0].brain, r->stays[1].brain);

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 7. A server with no lobby: the sweep ends the round and the edge hands
 *    the result over, which before this it had nothing to do at.
 * ================================================================ */
int run_game_result_no_lobby_reports(void) {
    ServerSim *sim = grRunningSim(false);
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    grPlay(sim, GR_CALLS_PER_SEC);
    grSetAllBases(sim, 1);
    grPlay(sim, 4);
    GR_CHECK(serverSimGetState(sim) == serverStateGameOver,
             "the sweep did not end the round on a server with no lobby");
    GR_CHECK(sim->returnToLobbyReason == RETURN_REASON_BASE_WIN,
             "the round ended for reason %u, expected a base win",
             (unsigned)sim->returnToLobbyReason);

    wbnStubRunning = TRUE;
    serverSimResolveGameOver(sim);
    GR_CHECK(wbnStubGameOverCalls == 1,
             "the edge handed over %d results on a server with no lobby, "
             "expected 1", wbnStubGameOverCalls);
    GR_CHECK(wbnStubLastGameOver.reason == wbnGameOverAllBases &&
             grWinnersAre(&wbnStubLastGameOver, 1, 2, 0),
             "the result handed over is not all_bases won by team 2");

done:
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 8. The endings that never reach the edge: an emptied server and a
 *    closing one. Each is reported once, with the players who had left.
 * ================================================================ */
int run_game_result_server_empty_and_shutdown(void) {
    ServerSim *sim = grRunningSim(true);
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grPlay(sim, 2 * GR_CALLS_PER_SEC);
    grLeave(sim, 0);

    /* With WinBolo.net off there is nobody to tell, and the round still
     * counts as reported: nothing is built a second time for it. */
    serverSimReportGameOver(sim, RETURN_REASON_SERVER_EMPTY);
    GR_CHECK(wbnStubGameOverCalls == 0, "a result was handed over with "
             "WinBolo.net off");
    GR_CHECK(sim->roundResultReported, "the round does not read as reported");

    /* A new round: the list starts again and the round can be reported. */
    serverSimStartGame(sim);
    GR_CHECK(sim->roundStayCount == 0 && !sim->roundResultReported,
             "a new round kept the last one's stays or its reported mark");
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    grPlay(sim, 2 * GR_CALLS_PER_SEC);
    grLeave(sim, 0);
    grLeave(sim, 1);
    grSetAllBases(sim, 0);

    wbnStubRunning = TRUE;
    serverSimReportGameOver(sim, RETURN_REASON_SERVER_EMPTY);
    GR_CHECK(wbnStubGameOverCalls == 1, "%d results handed over, expected 1",
             wbnStubGameOverCalls);
    GR_CHECK(wbnStubLastGameOver.reason == wbnGameOverServerEmpty &&
             wbnStubLastGameOver.numWinnerTeams == 0,
             "the result is not server_empty with no winner");
    GR_CHECK(wbnStubLastGameOver.numStays == 2 &&
             wbnStubLastGameOver.stays[0].left &&
             strcmp(wbnStubLastGameOver.stays[0].playerKey, GR_KEY_A) == 0 &&
             strcmp(wbnStubLastGameOver.stays[1].playerKey, GR_KEY_B) == 0,
             "the players who had left are not in the result with their keys");
    serverSimReportGameOver(sim, RETURN_REASON_SHUTDOWN);
    GR_CHECK(wbnStubGameOverCalls == 1,
             "the same round was reported a second time");

    /* The server closing with a round running. */
    serverSimStartGame(sim);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grPlay(sim, GR_CALLS_PER_SEC);
    grSetAllBases(sim, 0);
    serverSimReportGameOver(sim, RETURN_REASON_SHUTDOWN);
    GR_CHECK(wbnStubGameOverCalls == 2, "the closing round was not reported");
    GR_CHECK(wbnStubLastGameOver.reason == wbnGameOverShutdown &&
             wbnStubLastGameOver.numWinnerTeams == 0 &&
             wbnStubLastGameOver.numStays == 1 &&
             !wbnStubLastGameOver.stays[0].left,
             "the result is not shutdown with no winner and the player "
             "still there");

done:
    grDestroy(sim);
    return rc;
}

/* A lobby has no round to report. */
int run_game_result_lobby_reports_nothing(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim;
    int rc = 0;

    grResetStubs();
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    serverSimSetLobbyEnabled(sim, true);
    serverSimAddPlayer(sim, 0, "Acro", false);
    wbnStubRunning = TRUE;
    GR_CHECK(serverSimGetState(sim) == serverStateLobby,
             "setup: the server is not in its lobby");
    serverSimReportGameOver(sim, RETURN_REASON_SHUTDOWN);
    GR_CHECK(wbnStubGameOverCalls == 0,
             "a result was handed over from a lobby");
    GR_CHECK(sim->roundStayCount == 0, "a lobby join started a stay");

    /* The round starts with a stay for everyone in the lobby. */
    serverSimAddPlayer(sim, 1, "Min", false);
    serverSimStartGame(sim);
    GR_CHECK(sim->roundStayCount == 2 && sim->roundStays[0].open &&
             sim->roundStays[1].open && sim->roundStays[0].joinedTick ==
             sim->roundStartTick,
             "the start did not open a stay for each of the two seats "
             "(%d stays)", (int)sim->roundStayCount);

done:
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 9. The winner is a seat on no team. A team number cannot name it, so
 *    the result has no winner; the seat is listed on team 0 with no row.
 * ================================================================ */
int run_game_result_winner_on_no_team(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Loner", 0, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    GR_CHECK(sim->lobbyPlayers[0].teamNumber == 0,
             "setup: seat 0 is on team %u, expected none",
             (unsigned)sim->lobbyPlayers[0].teamNumber);
    grPlay(sim, GR_CALLS_PER_SEC);
    grSetAllBases(sim, 0);
    GR_CHECK(grTickToGameOver(sim), "the sweep never ended the round");

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    GR_CHECK(r->reason == wbnGameOverAllBases, "reason %d, expected all_bases",
             (int)r->reason);
    GR_CHECK(r->numWinnerTeams == 0, "a seat on no team was named by a team "
             "number");
    GR_CHECK(grStay(r, 0, 0) != NULL && grStay(r, 0, 0)->team == 0,
             "the seat on no team is not listed on team 0");
    GR_CHECK(grTeam(r, 0) == NULL && r->numTeams == 1,
             "%d team rows, expected team 2 alone", (int)r->numTeams);

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* ================================================================
 * 10. The list of stays.
 * ================================================================ */

/* A leave and a rejoin are two rows; the first keeps the key the seat held
 * then, and a different player in the same seat is a row of their own. */
int run_game_result_leave_and_rejoin_two_rows(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    const WbnGameResultStay *p;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Host", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Comer", 2, GR_KEY_B);
    grPlay(sim, 2 * GR_CALLS_PER_SEC);
    grLeave(sim, 1);
    grPlay(sim, 2 * GR_CALLS_PER_SEC);
    /* Back in the same seat, under a new key: every join is issued one. */
    grAddHuman(sim, 1, "Comer", 2, GR_KEY_C);
    grPlay(sim, GR_CALLS_PER_SEC);
    grLeave(sim, 1);
    /* And somebody else takes the seat. */
    grAddHuman(sim, 1, "Other", 3, "");
    grPlay(sim, GR_CALLS_PER_SEC);

    r = (WbnGameResult *)malloc(sizeof(*r));
    GR_CHECK(r != NULL &&
             serverSimBuildGameResult(sim, RETURN_REASON_SHUTDOWN, r),
             "no result was built");
    GR_CHECK(r->numStays == 4, "%d stays, expected 4", (int)r->numStays);
    p = grStay(r, 1, 0);
    GR_CHECK(p != NULL && p->left && p->joinedS == 0 && p->leftS == 2 &&
             strcmp(p->name, "Comer") == 0 &&
             strcmp(p->playerKey, GR_KEY_B) == 0,
             "the first stay in seat 1 is wrong (key '%s')",
             p != NULL ? p->playerKey : "");
    p = grStay(r, 1, 1);
    GR_CHECK(p != NULL && p->left && p->joinedS == 4 && p->leftS == 5 &&
             strcmp(p->playerKey, GR_KEY_C) == 0,
             "the second stay in seat 1 is wrong (key '%s')",
             p != NULL ? p->playerKey : "");
    p = grStay(r, 1, 2);
    GR_CHECK(p != NULL && !p->left && p->joinedS == 5 &&
             strcmp(p->name, "Other") == 0 && p->playerKey[0] == '\0' &&
             p->team == 3,
             "the third stay in seat 1 is wrong");
    p = grStay(r, 0, 0);
    GR_CHECK(p != NULL && !p->left && strcmp(p->playerKey, GR_KEY_A) == 0,
             "the host's stay is wrong");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* A bot taken out and put back is two rows, and the one taken out keeps its
 * brain's name although the seat no longer reads as a bot by then. */
int run_game_result_bot_removed_and_added(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    const WbnGameResultStay *p;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Host", 1, GR_KEY_A);
    grAddBot(sim, 1, "GoalHunter 1", 2, "Brains/GoalHunter/init.lua");
    grPlay(sim, GR_CALLS_PER_SEC);
    grRemoveBot(sim, 1);
    grPlay(sim, GR_CALLS_PER_SEC);
    grAddBot(sim, 1, "Raider 1", 2, "Brains/Raider/init.lua");
    grPlay(sim, GR_CALLS_PER_SEC);

    r = (WbnGameResult *)malloc(sizeof(*r));
    GR_CHECK(r != NULL &&
             serverSimBuildGameResult(sim, RETURN_REASON_SHUTDOWN, r),
             "no result was built");
    GR_CHECK(r->numStays == 3, "%d stays, expected 3", (int)r->numStays);
    p = grStay(r, 1, 0);
    GR_CHECK(p != NULL && p->bot && p->left && p->leftS == 1 &&
             strcmp(p->brain, "GoalHunter") == 0 && p->team == 2,
             "the removed bot's stay is wrong (brain '%s')",
             p != NULL ? p->brain : "");
    p = grStay(r, 1, 1);
    GR_CHECK(p != NULL && p->bot && !p->left && p->joinedS == 2 &&
             strcmp(p->brain, "Raider") == 0,
             "the added bot's stay is wrong (brain '%s')",
             p != NULL ? p->brain : "");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* More stays than fit: the list holds 64, the oldest finished ones are the
 * ones dropped, the stays still going are all kept, and the cut is told. */
int run_game_result_stays_capped(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    char name[32];
    int i;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Host", 1, GR_KEY_A);
    /* 70 comings and goings in seat 1, then one who stays. */
    for (i = 0; i < 70; i++) {
        snprintf(name, sizeof(name), "Comer%d", i);
        grAddHuman(sim, 1, name, 2, GR_KEY_B);
        serverSimTick(sim);
        grLeave(sim, 1);
        if (i == 62) {
            GR_CHECK(sim->roundStayCount == 64 && !sim->roundStaysTruncated,
                     "64 stays did not fit without a cut (%d held)",
                     (int)sim->roundStayCount);
        }
    }
    grAddHuman(sim, 1, "Stayer", 2, GR_KEY_C);

    GR_CHECK(sim->roundStayCount == ROUND_STAYS_MAX,
             "%d stays held, expected %d", (int)sim->roundStayCount,
             ROUND_STAYS_MAX);
    GR_CHECK(sim->roundStaysTruncated, "the cut was not recorded");

    r = (WbnGameResult *)malloc(sizeof(*r));
    GR_CHECK(r != NULL &&
             serverSimBuildGameResult(sim, RETURN_REASON_SHUTDOWN, r),
             "no result was built");
    GR_CHECK(r->numStays == WBN_GAME_RESULT_STAYS_MAX && r->staysTruncated,
             "the result has %d stays (truncated=%d), expected 64 and true",
             (int)r->numStays, (int)r->staysTruncated);
    /* The host's stay is the oldest of all and is still going: kept. */
    GR_CHECK(r->stays[0].slot == 0 && !r->stays[0].left &&
             strcmp(r->stays[0].name, "Host") == 0,
             "the host's stay, still going, was dropped to make room");
    /* 72 stays in all and 64 kept: the 8 oldest finished ones went. */
    GR_CHECK(strcmp(r->stays[1].name, "Comer8") == 0,
             "the oldest stay kept in seat 1 is '%s', expected Comer8",
             r->stays[1].name);
    GR_CHECK(strcmp(r->stays[63].name, "Stayer") == 0 && !r->stays[63].left &&
             strcmp(r->stays[63].playerKey, GR_KEY_C) == 0,
             "the newest stay is not the player who stayed");
    GR_CHECK(strcmp(r->stays[62].name, "Comer69") == 0 && r->stays[62].left &&
             strcmp(r->stays[62].playerKey, GR_KEY_B) == 0,
             "the last leaver's stay is wrong");

done:
    free(r);
    grDestroy(sim);
    return rc;
}

/* A player who goes once the round has ended was there at the end. */
int run_game_result_leave_after_end_not_a_leaver(void) {
    ServerSim *sim = grRunningSim(true);
    WbnGameResult *r = NULL;
    const WbnGameResultStay *p;
    int rc = 0;

    UT_ASSERT(sim != NULL);
    grAddHuman(sim, 0, "Acro", 1, GR_KEY_A);
    grAddHuman(sim, 1, "Min", 2, GR_KEY_B);
    grPlay(sim, GR_CALLS_PER_SEC);
    sim->gameLength = 3;
    grPlay(sim, 20);
    GR_CHECK(serverSimGetState(sim) == serverStateGameOver,
             "setup: the time limit did not end the round");
    grLeave(sim, 1);

    r = grBuild(sim);
    GR_CHECK(r != NULL, "no result was built");
    p = grStay(r, 1, 0);
    GR_CHECK(p != NULL && !p->left && strcmp(p->name, "Min") == 0 &&
             p->team == 2 && strcmp(p->playerKey, GR_KEY_B) == 0,
             "a player who went after the end is not listed as there at the "
             "end, with name, team and key");

done:
    free(r);
    grDestroy(sim);
    return rc;
}
