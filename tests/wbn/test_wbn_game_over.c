/*
 * server/game_over: the request body, and its place ahead of server/quit.
 *
 * When a round ends the server hands the WinBolo.net module the round's
 * result (winbolonetServerSetGameOver). The module holds it and posts it to
 * server/game_over from each place that posts the session's server/quit,
 * ahead of the quit. The order is the point: WinBolo.net works a game's
 * result out when the quit arrives and answers a result that comes after it
 * with a 404, so a result posted late is a result lost.
 *
 * What these cases pin:
 *   - game_over_json: the body for every kind of ending carries each field
 *     WinBolo.net requires with the type it requires, null where a field has
 *     no value, the optional fields only when they have one, and a player's
 *     key exactly as it was issued. No network.
 *   - game_over_before_quit_queued: on the worker (winbolonetQueueEndSession)
 *     the result arrives after the forced server/update and before the quit,
 *     and when the first post is answered 500 the second one arrives before
 *     the quit too.
 *   - game_over_before_quit_on_caller: the same with the worker gone, where
 *     winbolonetQueueEndSession refuses and winbolonetEndSession posts on
 *     the calling thread.
 *   - game_over_before_quit_goodbye: the same at shutdown, where
 *     winbolonetDestroy stops the worker and winbolonetGoodbye posts.
 *   - game_over_deferred_rotation: a result handed over while the previous
 *     rotation's register has not been applied is still held when that
 *     register lands, and goes out ahead of the quit that follows it, under
 *     the session key.
 *   - game_over_refused_not_repeated: a 400 is posted once, and a quit with
 *     no result held posts no server/game_over at all.
 *
 * winboloNetRunning and winboloNetServerKey are module-global state defined
 * in winbolonet_core.c; winbolonet_server.c reaches them by extern
 * declaration and so do these cases.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wbn_test_harness.h"

#include "cJSON.h"
#include "http.h"
#include "wbn_bearer.h"
#include "winbolonet_core.h"
#include "winbolonet_server.h"
#include "winbolonetevents.h"
#include "winbolonetthread.h"

extern bool winboloNetRunning;
extern char winboloNetServerKey[WINBOLONET_KEY_LEN];

/* Nothing is held, so this only has to cover a worker sweep. */
#define GO_DRAIN_MS 15000

#define GO_PATH_REGISTER "/api/v1/server/register"
#define GO_PATH_UPDATE   "/api/v1/server/update"
#define GO_PATH_GAMEOVER "/api/v1/server/game_over"
#define GO_PATH_QUIT     "/api/v1/server/quit"

/* Keys as WinBolo.net issues them: 32 lower-case hex characters. */
#define GO_KEY_A "a1b2c3d4e5f60718293a4b5c6d7e8f90"
#define GO_KEY_B "b2c3d4e5f60718293a4b5c6d7e8f90a1"

/* ----------------------------------------------------------------
 * Results to send.
 * ---------------------------------------------------------------- */

static void goStay(WbnGameResult *r, BYTE slot, const char *name,
                   const char *key, bool bot, const char *brain, BYTE team,
                   uint32_t joinedS, bool left, uint32_t leftS) {
  WbnGameResultStay *p = &r->stays[r->numStays++];

  p->slot = slot;
  snprintf(p->name, sizeof(p->name), "%s", name);
  snprintf(p->playerKey, sizeof(p->playerKey), "%s", key);
  p->bot = bot;
  snprintf(p->brain, sizeof(p->brain), "%s", brain);
  p->team = team;
  p->joinedS = joinedS;
  p->left = left;
  p->leftS = leftS;
}

static void goTeam(WbnGameResult *r, BYTE team, const char *name, BYTE result,
                   BYTE bases, BYTE pills) {
  WbnGameResultTeam *t = &r->teams[r->numTeams++];

  t->team = team;
  snprintf(t->name, sizeof(t->name), "%s", name);
  t->result = result;
  t->bases = bases;
  t->pills = pills;
}

/* A two-team round with one keyed player, one player with no key, one who
 * left and a bot, ended for the reason given. Winners and the surrendered
 * team are the caller's to add. */
static void goBaseResult(WbnGameResult *r, WbnGameOverReason reason) {
  memset(r, 0, sizeof(*r));
  r->reason = reason;
  r->durationS = 2315;
  r->endTick = 231540;
  goStay(r, 0, "Acro", GO_KEY_A, FALSE, "", 1, 0, FALSE, 0);
  goStay(r, 1, "Visitor", "", FALSE, "", 1, 12, FALSE, 0);
  goStay(r, 2, "Drifter", GO_KEY_B, FALSE, "", 2, 0, TRUE, 904);
  goStay(r, 3, "GoalHunter 1", "", TRUE, "GoalHunter", 2, 0, FALSE, 0);
  goTeam(r, 1, "Red", WBN_TEAM_RESULT_NONE, 7, 6);
  goTeam(r, 2, "", WBN_TEAM_RESULT_NONE, 5, 8);
}

static void goSetWinner(WbnGameResult *r, BYTE team) {
  int i;

  r->winnerTeams[r->numWinnerTeams++] = team;
  for (i = 0; i < r->numTeams; i++) {
    bool won = FALSE;
    int w;
    for (w = 0; w < r->numWinnerTeams; w++) {
      if (r->winnerTeams[w] == r->teams[i].team) won = TRUE;
    }
    r->teams[i].result = won ? WBN_TEAM_RESULT_WIN : WBN_TEAM_RESULT_LOSS;
  }
}

/* ----------------------------------------------------------------
 * Reading a body back. The checks are the "required" and "type" rules of
 * the request's JSON Schema, which are the ones WinBolo.net answers 400 on,
 * and the rules that tie one field to another.
 * ---------------------------------------------------------------- */

static bool goFail(const char *what, const char *why) {
  fprintf(stderr, "gameOverJson: %s: %s\n", what, why);
  return FALSE;
}

static bool goIsInt(const cJSON *item, double min, double max) {
  if (!cJSON_IsNumber(item)) return FALSE;
  if (item->valuedouble != (double)(long long)item->valuedouble) return FALSE;
  return item->valuedouble >= min && item->valuedouble <= max;
}

static bool goIsLowerHexKey(const char *key) {
  size_t i;
  if (strlen(key) != 32) return FALSE;
  for (i = 0; i < 32; i++) {
    char ch = key[i];
    if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return FALSE;
  }
  return TRUE;
}

static bool goIsReasonWord(const char *word) {
  static const char *known[] = {
    "all_bases", "surrender", "time_limit", "scenario", "vote_lobby",
    "abandoned", "tick_limit", "server_empty", "shutdown",
  };
  size_t i;
  for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
    if (strcmp(word, known[i]) == 0) return TRUE;
  }
  return FALSE;
}

/* Checks one body against the schema. wantKey says whether "server_key"
 * must be there: the module builds the body without it and it is added when
 * the body is sent. */
static bool goCheckBody(const char *what, const char *json, bool wantKey) {
  cJSON *body = cJSON_Parse(json);
  const cJSON *item;
  const cJSON *row;
  const cJSON *reason;
  const cJSON *winners;
  const cJSON *teams;
  int numWinners;
  bool ok = TRUE;

  if (body == NULL || !cJSON_IsObject(body)) {
    cJSON_Delete(body);
    return goFail(what, "the body is not a JSON object");
  }

  item = cJSON_GetObjectItemCaseSensitive(body, "server_key");
  if (wantKey) {
    if (!cJSON_IsString(item) || !goIsLowerHexKey(item->valuestring)) {
      ok = goFail(what, "server_key is not a 32 character lower-case hex string");
    }
  } else if (item != NULL) {
    ok = goFail(what, "server_key is in a body that has not been sent yet");
  }

  if (!goIsInt(cJSON_GetObjectItemCaseSensitive(body, "format"), 1, 1)) {
    ok = goFail(what, "format is not the integer 1");
  }
  reason = cJSON_GetObjectItemCaseSensitive(body, "reason");
  if (!cJSON_IsString(reason) || !goIsReasonWord(reason->valuestring)) {
    cJSON_Delete(body);
    return goFail(what, "reason is not one of the nine reason words");
  }

  winners = cJSON_GetObjectItemCaseSensitive(body, "winner_teams");
  if (!cJSON_IsArray(winners)) {
    cJSON_Delete(body);
    return goFail(what, "winner_teams is not a list");
  }
  numWinners = cJSON_GetArraySize(winners);
  cJSON_ArrayForEach(row, winners) {
    if (!goIsInt(row, 1, 15)) {
      ok = goFail(what, "winner_teams holds something that is not a team number");
    }
  }

  item = cJSON_GetObjectItemCaseSensitive(body, "surrendered_team");
  if (item == NULL) {
    ok = goFail(what, "surrendered_team is missing");
  } else if (strcmp(reason->valuestring, "surrender") == 0) {
    if (!goIsInt(item, 1, 15)) {
      ok = goFail(what, "surrendered_team is not a team number on a surrender");
    }
  } else if (!cJSON_IsNull(item)) {
    ok = goFail(what, "surrendered_team is not null on a round nobody surrendered");
  }

  if (!goIsInt(cJSON_GetObjectItemCaseSensitive(body, "duration_s"), 0, 4294967295.0)) {
    ok = goFail(what, "duration_s is not a non-negative integer");
  }
  if (!goIsInt(cJSON_GetObjectItemCaseSensitive(body, "end_tick"), 0, 4294967295.0)) {
    ok = goFail(what, "end_tick is not a non-negative integer");
  }

  item = cJSON_GetObjectItemCaseSensitive(body, "text");
  if (item != NULL) {
    if (!cJSON_IsString(item) || item->valuestring[0] == '\0') {
      ok = goFail(what, "text is there and is not a non-empty string");
    }
    if (strcmp(reason->valuestring, "scenario") != 0) {
      ok = goFail(what, "text is sent for a reason other than scenario");
    }
  }

  teams = cJSON_GetObjectItemCaseSensitive(body, "teams");
  if (!cJSON_IsArray(teams)) {
    ok = goFail(what, "teams is not a list");
  } else {
    cJSON_ArrayForEach(row, teams) {
      const cJSON *result = cJSON_GetObjectItemCaseSensitive(row, "result");
      if (!goIsInt(cJSON_GetObjectItemCaseSensitive(row, "team"), 1, 15)) {
        ok = goFail(what, "a team's team is not a team number");
      }
      if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(row, "name"))) {
        ok = goFail(what, "a team's name is not a string");
      }
      if (result == NULL) {
        ok = goFail(what, "a team's result is missing");
      } else if (numWinners == 0) {
        if (!cJSON_IsNull(result)) {
          ok = goFail(what, "a team's result is not null with no winner");
        }
      } else if (!cJSON_IsString(result) ||
                 (strcmp(result->valuestring, "win") != 0 &&
                  strcmp(result->valuestring, "loss") != 0)) {
        ok = goFail(what, "a team's result is not win or loss with a winner");
      }
      if (!goIsInt(cJSON_GetObjectItemCaseSensitive(row, "bases"), 0, 255)) {
        ok = goFail(what, "a team's bases is not a count");
      }
      if (!goIsInt(cJSON_GetObjectItemCaseSensitive(row, "pills"), 0, 255)) {
        ok = goFail(what, "a team's pills is not a count");
      }
      item = cJSON_GetObjectItemCaseSensitive(row, "score");
      if (item != NULL && !goIsInt(item, -2147483648.0, 2147483647.0)) {
        ok = goFail(what, "a team's score is not an integer");
      }
    }
  }

  item = cJSON_GetObjectItemCaseSensitive(body, "players");
  if (!cJSON_IsArray(item) || cJSON_GetArraySize(item) > 64) {
    ok = goFail(what, "players is not a list of at most 64");
  } else {
    cJSON_ArrayForEach(row, item) {
      const cJSON *key = cJSON_GetObjectItemCaseSensitive(row, "player_key");
      const cJSON *bot = cJSON_GetObjectItemCaseSensitive(row, "bot");
      const cJSON *brain = cJSON_GetObjectItemCaseSensitive(row, "brain");
      const cJSON *left = cJSON_GetObjectItemCaseSensitive(row, "left_s");
      const cJSON *score = cJSON_GetObjectItemCaseSensitive(row, "score");

      if (!goIsInt(cJSON_GetObjectItemCaseSensitive(row, "slot"), 0, 15)) {
        ok = goFail(what, "a player's slot is not a seat number");
      }
      if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(row, "name"))) {
        ok = goFail(what, "a player's name is not a string");
      }
      if (!cJSON_IsBool(bot)) {
        ok = goFail(what, "a player's bot is not a boolean");
      }
      if (key == NULL) {
        ok = goFail(what, "a player's player_key is missing");
      } else if (cJSON_IsTrue(bot)) {
        if (!cJSON_IsNull(key)) {
          ok = goFail(what, "a bot's player_key is not null");
        }
      } else if (!cJSON_IsNull(key) &&
                 !(cJSON_IsString(key) && goIsLowerHexKey(key->valuestring))) {
        ok = goFail(what, "a player's player_key is neither null nor a "
                          "32 character lower-case hex string");
      }
      if (brain != NULL && (!cJSON_IsString(brain) || !cJSON_IsTrue(bot))) {
        ok = goFail(what, "brain is there for a player who is not a bot, or "
                          "is not a string");
      }
      if (!goIsInt(cJSON_GetObjectItemCaseSensitive(row, "team"), 0, 15)) {
        ok = goFail(what, "a player's team is not 0 or a team number");
      }
      if (!goIsInt(cJSON_GetObjectItemCaseSensitive(row, "joined_s"), 0, 4294967295.0)) {
        ok = goFail(what, "a player's joined_s is not a non-negative integer");
      }
      if (left == NULL ||
          !(cJSON_IsNull(left) || goIsInt(left, 0, 4294967295.0))) {
        ok = goFail(what, "a player's left_s is neither null nor a "
                          "non-negative integer");
      }
      if (score != NULL && !goIsInt(score, -2147483648.0, 2147483647.0)) {
        ok = goFail(what, "a player's score is not an integer");
      }
    }
  }

  if (!cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(body, "players_truncated"))) {
    ok = goFail(what, "players_truncated is not a boolean");
  }

  /* What a reason allows. */
  if (strcmp(reason->valuestring, "all_bases") == 0 && numWinners < 1) {
    ok = goFail(what, "all_bases names no winner");
  }
  if ((strcmp(reason->valuestring, "time_limit") == 0 ||
       strcmp(reason->valuestring, "vote_lobby") == 0 ||
       strcmp(reason->valuestring, "abandoned") == 0 ||
       strcmp(reason->valuestring, "tick_limit") == 0 ||
       strcmp(reason->valuestring, "server_empty") == 0 ||
       strcmp(reason->valuestring, "shutdown") == 0) && numWinners != 0) {
    ok = goFail(what, "a reason that has no winner names one");
  }

  cJSON_Delete(body);
  return ok;
}

/* Builds the body for a result and checks it. On success *out is the parsed
 * body for the caller's own checks, which the caller deletes. */
static bool goBuildAndCheck(const char *what, const WbnGameResult *r,
                            cJSON **out) {
  char *json = winbolonetGameOverBuildJson(r);
  bool ok;

  *out = NULL;
  if (json == NULL) {
    return goFail(what, "no body was built");
  }
  ok = goCheckBody(what, json, /*wantKey*/ FALSE);
  if (ok) {
    *out = cJSON_Parse(json);
  }
  free(json);
  return ok;
}

static const cJSON *goPlayer(const cJSON *body, int index) {
  return cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "players"),
                            index);
}

static const cJSON *goTeamRow(const cJSON *body, int index) {
  return cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "teams"),
                            index);
}

static bool goReasonIs(const cJSON *body, const char *word) {
  const cJSON *reason = cJSON_GetObjectItemCaseSensitive(body, "reason");
  return cJSON_IsString(reason) && strcmp(reason->valuestring, word) == 0;
}

bool wbnTestGameOverJson(void) {
  static const struct {
    WbnGameOverReason reason;
    const char *word;
  } kNoWinner[] = {
    { wbnGameOverTimeLimit,   "time_limit" },
    { wbnGameOverVoteLobby,   "vote_lobby" },
    { wbnGameOverAbandoned,   "abandoned" },
    { wbnGameOverTickLimit,   "tick_limit" },
    { wbnGameOverServerEmpty, "server_empty" },
    { wbnGameOverShutdown,    "shutdown" },
  };
  WbnGameResult *r = (WbnGameResult *)malloc(sizeof(*r));
  cJSON *body;
  const cJSON *item;
  size_t i;
  bool ok = TRUE;

  if (r == NULL) {
    return FALSE;
  }

  /* A sweep, team 1 the winner. */
  goBaseResult(r, wbnGameOverAllBases);
  goSetWinner(r, 1);
  if (!goBuildAndCheck("all_bases", r, &body)) {
    ok = FALSE;
  } else {
    if (!goReasonIs(body, "all_bases")) {
      ok = goFail("all_bases", "the reason word is wrong");
    }
    item = cJSON_GetObjectItemCaseSensitive(body, "winner_teams");
    if (cJSON_GetArraySize(item) != 1 ||
        cJSON_GetArrayItem(item, 0)->valueint != 1) {
      ok = goFail("all_bases", "winner_teams is not [1]");
    }
    item = cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 0), "result");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "win") != 0) {
      ok = goFail("all_bases", "team 1 is not marked win");
    }
    item = cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 1), "result");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "loss") != 0) {
      ok = goFail("all_bases", "team 2 is not marked loss");
    }
    item = cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 0), "bases");
    if (!cJSON_IsNumber(item) || item->valueint != 7) {
      ok = goFail("all_bases", "team 1's bases is not the 7 it was given");
    }
    /* The key is sent as it was issued, character for character. */
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0), "player_key");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, GO_KEY_A) != 0) {
      ok = goFail("all_bases", "the first player's key is not the key it "
                               "was given");
    }
    /* A player with no key and a bot both send null. */
    if (!cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(goPlayer(body, 1),
                                                       "player_key"))) {
      ok = goFail("all_bases", "a player with no key did not send null");
    }
    if (!cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(goPlayer(body, 3),
                                                       "player_key"))) {
      ok = goFail("all_bases", "the bot did not send a null key");
    }
    /* The one who left has a time, the ones who stayed have null. */
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 2), "left_s");
    if (!cJSON_IsNumber(item) || item->valueint != 904) {
      ok = goFail("all_bases", "the leaver's left_s is not 904");
    }
    if (!cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0),
                                                       "left_s"))) {
      ok = goFail("all_bases", "a player there at the end has a left_s");
    }
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 1), "joined_s");
    if (!cJSON_IsNumber(item) || item->valueint != 12) {
      ok = goFail("all_bases", "the late joiner's joined_s is not 12");
    }
    /* brain for the bot only; no score and no text unless one was given. */
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 3), "brain");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "GoalHunter") != 0) {
      ok = goFail("all_bases", "the bot's brain is not GoalHunter");
    }
    if (cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0), "brain") != NULL ||
        cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0), "score") != NULL ||
        cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 0), "score") != NULL ||
        cJSON_GetObjectItemCaseSensitive(body, "text") != NULL) {
      ok = goFail("all_bases", "an optional field with no value was sent");
    }
    if (!cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(body,
                                                       "players_truncated"))) {
      ok = goFail("all_bases", "players_truncated is not false");
    }
    cJSON_Delete(body);
  }

  /* A key in a bot's row is never sent, whatever the row holds. */
  goBaseResult(r, wbnGameOverAllBases);
  goSetWinner(r, 1);
  snprintf(r->stays[3].playerKey, sizeof(r->stays[3].playerKey), "%s", GO_KEY_B);
  if (!goBuildAndCheck("bot with a key", r, &body)) {
    ok = FALSE;
  } else {
    cJSON_Delete(body);
  }

  /* A surrender with three teams: the two that did not give up both win. */
  goBaseResult(r, wbnGameOverSurrender);
  goStay(r, 4, "Third", "", FALSE, "", 3, 0, FALSE, 0);
  goTeam(r, 3, "Green", WBN_TEAM_RESULT_NONE, 1, 1);
  r->surrenderedTeam = 2;
  goSetWinner(r, 1);
  goSetWinner(r, 3);
  if (!goBuildAndCheck("surrender", r, &body)) {
    ok = FALSE;
  } else {
    item = cJSON_GetObjectItemCaseSensitive(body, "surrendered_team");
    if (!cJSON_IsNumber(item) || item->valueint != 2) {
      ok = goFail("surrender", "surrendered_team is not 2");
    }
    item = cJSON_GetObjectItemCaseSensitive(body, "winner_teams");
    if (cJSON_GetArraySize(item) != 2 ||
        cJSON_GetArrayItem(item, 0)->valueint != 1 ||
        cJSON_GetArrayItem(item, 1)->valueint != 3) {
      ok = goFail("surrender", "winner_teams is not [1,3]");
    }
    item = cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 1), "result");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "loss") != 0) {
      ok = goFail("surrender", "the team that gave up is not marked loss");
    }
    cJSON_Delete(body);
  }

  /* The endings with no winner: null results and no winners, whatever the
   * result struct was handed. */
  for (i = 0; i < sizeof(kNoWinner) / sizeof(kNoWinner[0]); i++) {
    goBaseResult(r, kNoWinner[i].reason);
    /* A surrendered team left over from another ending must not be sent. */
    r->surrenderedTeam = 2;
    if (!goBuildAndCheck(kNoWinner[i].word, r, &body)) {
      ok = FALSE;
      continue;
    }
    if (!goReasonIs(body, kNoWinner[i].word)) {
      ok = goFail(kNoWinner[i].word, "the reason word is wrong");
    }
    if (!cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 0),
                                                       "result"))) {
      ok = goFail(kNoWinner[i].word, "a team's result is not null");
    }
    cJSON_Delete(body);
  }

  /* A scenario that named a winner, gave a line and wrote scores. */
  goBaseResult(r, wbnGameOverScenario);
  goSetWinner(r, 2);
  snprintf(r->text, sizeof(r->text), "The keep held.");
  r->teams[0].hasScore = TRUE;
  r->teams[0].score = -3;
  r->stays[0].hasScore = TRUE;
  r->stays[0].score = 40;
  if (!goBuildAndCheck("scenario with a winner", r, &body)) {
    ok = FALSE;
  } else {
    item = cJSON_GetObjectItemCaseSensitive(body, "text");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "The keep held.") != 0) {
      ok = goFail("scenario with a winner", "text is not the scenario's line");
    }
    item = cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 0), "score");
    if (!cJSON_IsNumber(item) || item->valueint != -3) {
      ok = goFail("scenario with a winner", "team 1's score is not -3");
    }
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0), "score");
    if (!cJSON_IsNumber(item) || item->valueint != 40) {
      ok = goFail("scenario with a winner", "the first player's score is not 40");
    }
    if (cJSON_GetObjectItemCaseSensitive(goPlayer(body, 1), "score") != NULL) {
      ok = goFail("scenario with a winner", "a player with no score sent one");
    }
    cJSON_Delete(body);
  }

  /* A scenario that named nobody and gave no line. */
  goBaseResult(r, wbnGameOverScenario);
  if (!goBuildAndCheck("scenario with no winner", r, &body)) {
    ok = FALSE;
  } else {
    if (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(body,
                                                            "winner_teams")) != 0) {
      ok = goFail("scenario with no winner", "winner_teams is not empty");
    }
    if (cJSON_GetObjectItemCaseSensitive(body, "text") != NULL) {
      ok = goFail("scenario with no winner", "an empty text was sent");
    }
    cJSON_Delete(body);
  }

  /* Bots only. */
  memset(r, 0, sizeof(*r));
  r->reason = wbnGameOverAllBases;
  r->durationS = 1544;
  r->endTick = 154420;
  goStay(r, 0, "GoalHunter 1", "", TRUE, "GoalHunter", 1, 0, FALSE, 0);
  goStay(r, 1, "GoalHunter 2", "", TRUE, "", 2, 0, FALSE, 0);
  goTeam(r, 1, "Red", WBN_TEAM_RESULT_NONE, 0, 2);
  goTeam(r, 2, "Blue", WBN_TEAM_RESULT_NONE, 8, 5);
  goSetWinner(r, 2);
  if (!goBuildAndCheck("bots only", r, &body)) {
    ok = FALSE;
  } else {
    /* A bot whose brain has no name sends no brain rather than "". */
    if (cJSON_GetObjectItemCaseSensitive(goPlayer(body, 1), "brain") != NULL) {
      ok = goFail("bots only", "an empty brain was sent");
    }
    cJSON_Delete(body);
  }

  /* A full list of stays, cut short. */
  memset(r, 0, sizeof(*r));
  r->reason = wbnGameOverAbandoned;
  for (i = 0; i < WBN_GAME_RESULT_STAYS_MAX; i++) {
    goStay(r, (BYTE)(i % 16), "Comer", "", FALSE, "", 0, (uint32_t)i, TRUE,
           (uint32_t)i + 1);
  }
  r->staysTruncated = TRUE;
  if (!goBuildAndCheck("64 stays", r, &body)) {
    ok = FALSE;
  } else {
    if (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(body, "players")) !=
        WBN_GAME_RESULT_STAYS_MAX) {
      ok = goFail("64 stays", "players does not hold all 64");
    }
    if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(body,
                                                      "players_truncated"))) {
      ok = goFail("64 stays", "players_truncated is not true");
    }
    /* On no team: 0, and no team row. */
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0), "team");
    if (!cJSON_IsNumber(item) || item->valueint != 0) {
      ok = goFail("64 stays", "a player on no team did not send team 0");
    }
    if (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(body, "teams")) != 0) {
      ok = goFail("64 stays", "teams is not empty with nobody on a team");
    }
    cJSON_Delete(body);
  }

  /* Bytes that are not UTF-8 go in as '?', one for each, and text that is
   * UTF-8 goes in as it is: a body that is not UTF-8 may be refused whole.
   * The cases are a byte no sequence starts with, a sequence cut short by
   * the end of the text, one longer than its character needs, and a
   * surrogate. */
  memset(r, 0, sizeof(*r));
  r->reason = wbnGameOverAbandoned;
  goStay(r, 0, "Zo\xC3\xAB \xE6\x97\xA5 \xF0\x9F\x98\x80", "", FALSE, "", 1, 0,
         FALSE, 0);
  goStay(r, 1, "Bad\xFFName", "", FALSE, "", 1, 0, FALSE, 0);
  goStay(r, 2, "Cut\xE6\x97", "", TRUE, "Br\xC0\xAF" "ain", 1, 0, FALSE, 0);
  goTeam(r, 1, "Red\xED\xA0\x80", WBN_TEAM_RESULT_NONE, 0, 0);
  if (!goBuildAndCheck("bytes that are not UTF-8", r, &body)) {
    ok = FALSE;
  } else {
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 0), "name");
    if (!cJSON_IsString(item) ||
        strcmp(item->valuestring,
               "Zo\xC3\xAB \xE6\x97\xA5 \xF0\x9F\x98\x80") != 0) {
      ok = goFail("bytes that are not UTF-8", "a UTF-8 name was changed");
    }
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 1), "name");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "Bad?Name") != 0) {
      ok = goFail("bytes that are not UTF-8",
                  "a byte no sequence starts with was not sent as ?");
    }
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 2), "name");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "Cut??") != 0) {
      ok = goFail("bytes that are not UTF-8",
                  "a sequence cut short was not sent as ?");
    }
    item = cJSON_GetObjectItemCaseSensitive(goPlayer(body, 2), "brain");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "Br??ain") != 0) {
      ok = goFail("bytes that are not UTF-8",
                  "a sequence longer than it needs to be was not sent as ?");
    }
    item = cJSON_GetObjectItemCaseSensitive(goTeamRow(body, 0), "name");
    if (!cJSON_IsString(item) || strcmp(item->valuestring, "Red???") != 0) {
      ok = goFail("bytes that are not UTF-8", "a surrogate was not sent as ?");
    }
    cJSON_Delete(body);
  }

  /* Nothing is held with WinBolo.net off. */
  winboloNetRunning = FALSE;
  goBaseResult(r, wbnGameOverShutdown);
  winbolonetServerSetGameOver(r);
  if (winbolonetServerGameOverHeld() != FALSE) {
    ok = goFail("WinBolo.net off", "a result was held with WinBolo.net off");
  }

  free(r);
  return ok;
}

/* ----------------------------------------------------------------
 * The order of the posts.
 * ---------------------------------------------------------------- */

static bool goRegister(void) {
  char mapName[] = "wbn_test_map";

  return winbolonetCreateServer(mapName, /*port*/ 5187, /*gameType*/ 0,
                                /*ai*/ 0, /*mines*/ FALSE,
                                /*password*/ FALSE, /*numBases*/ 4,
                                /*numPills*/ 8, /*freeBases*/ 4,
                                /*freePills*/ 8, /*numPlayers*/ 0);
}

static uint32_t goQueueRegister(void) {
  char mapName[] = "wbn_test_map";

  return winbolonetQueueBeginSession(mapName, /*port*/ 5187, /*gameType*/ 0,
                                     /*ai*/ 0, /*mines*/ FALSE,
                                     /*password*/ FALSE, /*numBases*/ 4,
                                     /*numPills*/ 8, /*freeBases*/ 4,
                                     /*freePills*/ 8, /*numPlayers*/ 0);
}

/* A listener, the HTTP layer pointed at it, and the real startup path:
 * httpCreate, server/register and the worker. */
static bool goStart(const char *name, WbnTestListener *ln) {
  unsigned short port = 0;
  char baseUrl[64];

  if (!wbnTestListenerStart(ln, &port, /*holdMs*/ 0)) {
    return FALSE;
  }
  snprintf(baseUrl, sizeof(baseUrl), "http://127.0.0.1:%u",
           (unsigned int)port);
  httpSetHostOverride(baseUrl);
  if (!goRegister()) {
    fprintf(stderr, "%s: winbolonetCreateServer failed\n", name);
    wbnTestListenerStop(ln);
    return FALSE;
  }
  return TRUE;
}

static void goStop(WbnTestListener *ln) {
  winbolonetThreadDestroy();
  httpDestroy();
  httpClearServerBearerToken();
  winboloNetRunning = FALSE;
  winboloNetServerKey[0] = '\0';
  winbolonetEventsDestroy();
  wbnTestListenerStop(ln);
}

/* Hands the module a result for the reason given. */
static void goSetResult(WbnGameOverReason reason) {
  WbnGameResult *r = (WbnGameResult *)malloc(sizeof(*r));

  if (r == NULL) {
    return;
  }
  goBaseResult(r, reason);
  if (reason == wbnGameOverAllBases) {
    goSetWinner(r, 1);
  }
  winbolonetServerSetGameOver(r);
  free(r);
}

/* The requests the listener saw against the ones expected, in order. Read
 * after goStop has joined the listener thread. */
static bool goCheckPaths(const char *name, WbnTestListener *ln,
                         const char **expected, int count) {
  int requests = SDL_GetAtomicInt(&ln->requests);
  bool ok = TRUE;
  int i;

  if (requests != count) {
    fprintf(stderr, "%s: listener saw %d requests, expected %d\n", name,
            requests, count);
    ok = FALSE;
  }
  for (i = 0; i < requests && i < count && i < WBN_TEST_MAX_PATHS; i++) {
    if (strcmp(ln->path[i], expected[i]) != 0) {
      fprintf(stderr, "%s: request %d was %s, expected %s\n", name, i,
              ln->path[i], expected[i]);
      ok = FALSE;
    }
  }
  if (!ok) {
    for (i = 0; i < requests && i < WBN_TEST_MAX_PATHS; i++) {
      fprintf(stderr, "%s:   %d: %s\n", name, i, ln->path[i]);
    }
  }
  return ok;
}

/* A posted server/game_over: the schema's rules with the key in place, the
 * session's key, the bearer, and the reason the result was handed over
 * with. */
static bool goCheckPosted(const char *name, WbnTestListener *ln, int index,
                          const char *reasonWord) {
  cJSON *body;
  const cJSON *item;
  bool ok = TRUE;

  if (index >= SDL_GetAtomicInt(&ln->requests) || index >= WBN_TEST_MAX_PATHS) {
    return FALSE;
  }
  if (ln->bodyLen[index] >= WBN_TEST_BODY_LEN) {
    fprintf(stderr, "%s: request %d's body is too long for the harness to "
                    "keep whole\n", name, index);
    return FALSE;
  }
  if (!goCheckBody(name, ln->body[index], /*wantKey*/ TRUE)) {
    ok = FALSE;
  }
  if (ln->bearer[index] != TRUE) {
    fprintf(stderr, "%s: request %d carried no bearer\n", name, index);
    ok = FALSE;
  }
  body = cJSON_Parse(ln->body[index]);
  item = cJSON_GetObjectItemCaseSensitive(body, "server_key");
  if (!cJSON_IsString(item) ||
      strcmp(item->valuestring, WBN_TEST_REGISTER_KEY) != 0) {
    fprintf(stderr, "%s: request %d does not name the session's key\n", name,
            index);
    ok = FALSE;
  }
  if (!goReasonIs(body, reasonWord)) {
    fprintf(stderr, "%s: request %d's reason is not %s\n", name, index,
            reasonWord);
    ok = FALSE;
  }
  cJSON_Delete(body);
  return ok;
}

bool wbnTestGameOverBeforeQuitQueued(void) {
  static const char *kName = "gameOverBeforeQuitQueued";
  static const char *kExpected[] = {
    GO_PATH_REGISTER,
    GO_PATH_UPDATE,
    GO_PATH_GAMEOVER,   /* answered 500 */
    GO_PATH_GAMEOVER,   /* the one retry */
    GO_PATH_QUIT,
    GO_PATH_REGISTER,
  };
  const int count = (int)(sizeof(kExpected) / sizeof(kExpected[0]));
  WbnTestListener ln;
  bool queued;
  bool heldBefore;
  bool heldAfter;
  bool ok = TRUE;

  if (!goStart(kName, &ln)) {
    return FALSE;
  }
  wbnTestListenerFailNext(&ln, "server/game_over", 500, 1);

  /* The round ends: the result is handed over, and about three seconds
   * later the lifecycle flushes the events and queues the rotation. */
  goSetResult(wbnGameOverAllBases);
  heldBefore = winbolonetServerGameOverHeld();
  winbolonetServerUpdate(/*numPlayers*/ 1, /*numFreeBases*/ 1,
                         /*numFreePills*/ 1, /*sendNow*/ TRUE);
  queued = winbolonetQueueEndSession();
  heldAfter = winbolonetServerGameOverHeld();
  goQueueRegister();

  wbnTestWaitForRequests(&ln, count, GO_DRAIN_MS);
  goStop(&ln);

  if (heldBefore != TRUE) {
    fprintf(stderr, "%s: no result was held after it was handed over\n", kName);
    ok = FALSE;
  }
  if (queued != TRUE) {
    fprintf(stderr, "%s: the worker refused the quit\n", kName);
    ok = FALSE;
  }
  if (heldAfter != FALSE) {
    fprintf(stderr, "%s: the result was still held after the quit was "
                    "queued\n", kName);
    ok = FALSE;
  }
  if (!goCheckPaths(kName, &ln, kExpected, count)) {
    ok = FALSE;
  } else {
    if (!goCheckPosted(kName, &ln, 2, "all_bases")) ok = FALSE;
    if (!goCheckPosted(kName, &ln, 3, "all_bases")) ok = FALSE;
  }
  return ok;
}

bool wbnTestGameOverBeforeQuitOnCaller(void) {
  static const char *kName = "gameOverBeforeQuitOnCaller";
  static const char *kExpected[] = {
    GO_PATH_REGISTER,
    GO_PATH_GAMEOVER,   /* answered 500 */
    GO_PATH_GAMEOVER,   /* the one retry */
    GO_PATH_QUIT,
  };
  const int count = (int)(sizeof(kExpected) / sizeof(kExpected[0]));
  WbnTestListener ln;
  bool queued;
  bool heldAfterRefusal;
  bool heldAfterEnd;
  bool ok = TRUE;

  if (!goStart(kName, &ln)) {
    return FALSE;
  }
  wbnTestListenerFailNext(&ln, "server/game_over", 500, 1);

  /* A server whose worker never started: the queued quit is refused and the
   * lifecycle sends the rotation on its own thread. */
  winbolonetThreadDestroy();

  goSetResult(wbnGameOverVoteLobby);
  queued = winbolonetQueueEndSession();
  heldAfterRefusal = winbolonetServerGameOverHeld();
  winbolonetEndSession(/*drainMaxMs*/ 0);
  heldAfterEnd = winbolonetServerGameOverHeld();

  wbnTestWaitForRequests(&ln, count, GO_DRAIN_MS);
  goStop(&ln);

  if (queued != FALSE) {
    fprintf(stderr, "%s: the quit was queued with no worker running\n", kName);
    ok = FALSE;
  }
  if (heldAfterRefusal != TRUE) {
    fprintf(stderr, "%s: the refused quit dropped the result instead of "
                    "leaving it for winbolonetEndSession\n", kName);
    ok = FALSE;
  }
  if (heldAfterEnd != FALSE) {
    fprintf(stderr, "%s: the result was still held after "
                    "winbolonetEndSession\n", kName);
    ok = FALSE;
  }
  if (!goCheckPaths(kName, &ln, kExpected, count)) {
    ok = FALSE;
  } else {
    if (!goCheckPosted(kName, &ln, 1, "vote_lobby")) ok = FALSE;
    if (!goCheckPosted(kName, &ln, 2, "vote_lobby")) ok = FALSE;
  }
  return ok;
}

bool wbnTestGameOverBeforeQuitGoodbye(void) {
  static const char *kName = "gameOverBeforeQuitGoodbye";
  static const char *kExpected[] = {
    GO_PATH_REGISTER,
    GO_PATH_UPDATE,     /* the case's own, so the flush below has a change */
    GO_PATH_UPDATE,     /* winbolonetGoodbye's flush */
    GO_PATH_GAMEOVER,   /* answered 500 */
    GO_PATH_GAMEOVER,   /* the one retry */
    GO_PATH_QUIT,
  };
  const int count = (int)(sizeof(kExpected) / sizeof(kExpected[0]));
  WbnTestListener ln;
  bool ok = TRUE;

  if (!goStart(kName, &ln)) {
    return FALSE;
  }
  wbnTestListenerFailNext(&ln, "server/game_over", 500, 1);

  /* An update with a player in it, drained, so the flush winbolonetGoodbye
   * makes with no players has something to say and is posted. */
  winbolonetServerUpdate(/*numPlayers*/ 1, /*numFreeBases*/ 1,
                         /*numFreePills*/ 1, /*sendNow*/ TRUE);
  wbnTestWaitForRequests(&ln, 2, GO_DRAIN_MS);

  /* The server is closed with a round running: the result is handed over
   * and winbolonetDestroy stops the worker and says goodbye. */
  goSetResult(wbnGameOverShutdown);
  winbolonetDestroy(/*isServer*/ TRUE);

  wbnTestWaitForRequests(&ln, count, GO_DRAIN_MS);
  if (winbolonetServerGameOverHeld() != FALSE) {
    fprintf(stderr, "%s: the result was still held after the goodbye\n", kName);
    ok = FALSE;
  }
  httpClearServerBearerToken();
  winboloNetRunning = FALSE;
  winboloNetServerKey[0] = '\0';
  wbnTestListenerStop(&ln);

  if (!goCheckPaths(kName, &ln, kExpected, count)) {
    ok = FALSE;
  } else {
    if (!goCheckPosted(kName, &ln, 3, "shutdown")) ok = FALSE;
    if (!goCheckPosted(kName, &ln, 4, "shutdown")) ok = FALSE;
  }
  return ok;
}

/* The register result the deferred case waits for. */
typedef struct {
  uint32_t wantId;
  bool     applied;
  bool     appliedOk;
} GoRegisterWait;

static void goApplyRegister(uint32_t id, uint8_t kind, int status,
                            const char *response, void *ctx) {
  GoRegisterWait *w = (GoRegisterWait *)ctx;

  if (kind != WBN_JOB_REGISTER || id != w->wantId) {
    return;
  }
  w->applied = TRUE;
  w->appliedOk = winbolonetApplyRegisterResult(status, response);
}

bool wbnTestGameOverDeferredRotation(void) {
  static const char *kName = "gameOverDeferredRotation";
  static const char *kExpected[] = {
    GO_PATH_REGISTER,
    GO_PATH_GAMEOVER,   /* the first round's */
    GO_PATH_QUIT,
    GO_PATH_REGISTER,   /* the second round's session */
    GO_PATH_GAMEOVER,   /* the second round's, held across that register */
    GO_PATH_QUIT,
    GO_PATH_REGISTER,
  };
  const int count = (int)(sizeof(kExpected) / sizeof(kExpected[0]));
  WbnTestListener ln;
  GoRegisterWait wait;
  bool heldWhileOut;
  bool heldAfterApply;
  int waited = 0;
  bool ok = TRUE;

  if (!goStart(kName, &ln)) {
    return FALSE;
  }

  /* The first round ends and its rotation is queued. */
  goSetResult(wbnGameOverAllBases);
  if (winbolonetQueueEndSession() != TRUE) {
    fprintf(stderr, "%s: the worker refused the first quit\n", kName);
    ok = FALSE;
  }
  memset(&wait, 0, sizeof(wait));
  wait.wantId = goQueueRegister();

  /* The second round ends before that register's result has been applied.
   * The lifecycle defers its rotation, so no quit is queued here: the
   * result has to wait in the module. */
  goSetResult(wbnGameOverAbandoned);
  heldWhileOut = winbolonetServerGameOverHeld();

  /* The register answers and is applied on this thread, as the tick does
   * it. */
  while (waited < GO_DRAIN_MS && wait.applied != TRUE) {
    winbolonetThreadDrainResults(goApplyRegister, &wait);
    if (wait.applied == TRUE) {
      break;
    }
    SDL_Delay(WBN_TEST_POLL_MS);
    waited += WBN_TEST_POLL_MS;
  }
  heldAfterApply = winbolonetServerGameOverHeld();

  /* And the deferred rotation runs. */
  if (winbolonetQueueEndSession() != TRUE) {
    fprintf(stderr, "%s: the worker refused the deferred quit\n", kName);
    ok = FALSE;
  }
  goQueueRegister();

  wbnTestWaitForRequests(&ln, count, GO_DRAIN_MS);
  goStop(&ln);

  if (wait.applied != TRUE || wait.appliedOk != TRUE) {
    fprintf(stderr, "%s: the register between the two rounds was never "
                    "applied\n", kName);
    ok = FALSE;
  }
  if (heldWhileOut != TRUE || heldAfterApply != TRUE) {
    fprintf(stderr, "%s: the second round's result was not held until its "
                    "quit (held with the register out: %d, after it was "
                    "applied: %d)\n", kName, (int)heldWhileOut,
            (int)heldAfterApply);
    ok = FALSE;
  }
  if (!goCheckPaths(kName, &ln, kExpected, count)) {
    ok = FALSE;
  } else {
    if (!goCheckPosted(kName, &ln, 1, "all_bases")) ok = FALSE;
    if (!goCheckPosted(kName, &ln, 4, "abandoned")) ok = FALSE;
  }
  return ok;
}

bool wbnTestGameOverRefusedNotRepeated(void) {
  static const char *kName = "gameOverRefusedNotRepeated";
  static const char *kExpected[] = {
    GO_PATH_REGISTER,
    GO_PATH_GAMEOVER,   /* answered 400: not posted again */
    GO_PATH_QUIT,
    GO_PATH_QUIT,       /* a quit with no result held */
  };
  const int count = (int)(sizeof(kExpected) / sizeof(kExpected[0]));
  WbnTestListener ln;
  bool ok = TRUE;

  if (!goStart(kName, &ln)) {
    return FALSE;
  }
  wbnTestListenerFailNext(&ln, "server/game_over", 400, 1);

  goSetResult(wbnGameOverTimeLimit);
  if (winbolonetQueueEndSession() != TRUE) {
    fprintf(stderr, "%s: the worker refused the quit\n", kName);
    ok = FALSE;
  }
  /* A session quit with no round behind it, as when a lobby is closed. */
  if (winbolonetQueueEndSession() != TRUE) {
    fprintf(stderr, "%s: the worker refused the second quit\n", kName);
    ok = FALSE;
  }

  wbnTestWaitForRequests(&ln, count, GO_DRAIN_MS);
  /* Room for a post that should not come. */
  SDL_Delay(300);
  goStop(&ln);

  if (!goCheckPaths(kName, &ln, kExpected, count)) {
    ok = FALSE;
  } else if (!goCheckPosted(kName, &ln, 1, "time_limit")) {
    ok = FALSE;
  }
  return ok;
}

bool wbnTestGameOverDroppedWhenSwitchedOff(void) {
  static const char *kName = "gameOverDroppedWhenSwitchedOff";
  static const char *kExpected[] = {
    GO_PATH_REGISTER,   /* the first game's */
    GO_PATH_REGISTER,   /* the second game's */
    GO_PATH_QUIT,       /* the second game's, with no result ahead of it */
  };
  const int count = (int)(sizeof(kExpected) / sizeof(kExpected[0]));
  WbnTestListener ln;
  bool heldBefore;
  bool applied;
  bool heldAfterRegister;
  bool heldAfterDestroy;
  bool ok = TRUE;

  if (!goStart(kName, &ln)) {
    return FALSE;
  }

  /* A game ends while the register for its session is still out, so its
   * rotation is deferred and the result waits in the module. That register
   * then gets no reply: WinBolo.net is switched off, and no quit will ever
   * be queued for the result to go ahead of. */
  goSetResult(wbnGameOverAllBases);
  heldBefore = winbolonetServerGameOverHeld();
  applied = winbolonetApplyRegisterResult(/*status*/ -1, /*response*/ NULL);
  heldAfterRegister = winbolonetServerGameOverHeld();

  /* The same for a result that is held when the module is torn down with
   * WinBolo.net already off, which posts no quit. */
  winboloNetRunning = TRUE;
  goSetResult(wbnGameOverTimeLimit);
  winboloNetRunning = FALSE;
  winbolonetDestroy(/*isServer*/ TRUE);
  heldAfterDestroy = winbolonetServerGameOverHeld();
  winbolonetThreadDestroy();
  httpDestroy();
  httpClearServerBearerToken();
  winboloNetServerKey[0] = '\0';

  /* The host starts another game in the same process and leaves it from
   * the lobby. Its quit must not carry the earlier game's result. */
  if (!goRegister()) {
    fprintf(stderr, "%s: the second winbolonetCreateServer failed\n", kName);
    ok = FALSE;
  }
  winbolonetDestroy(/*isServer*/ TRUE);

  wbnTestWaitForRequests(&ln, count, GO_DRAIN_MS);
  /* Room for a post that should not come. */
  SDL_Delay(300);
  httpClearServerBearerToken();
  winboloNetRunning = FALSE;
  winboloNetServerKey[0] = '\0';
  wbnTestListenerStop(&ln);

  if (heldBefore != TRUE) {
    fprintf(stderr, "%s: no result was held after it was handed over\n", kName);
    ok = FALSE;
  }
  if (applied != FALSE) {
    fprintf(stderr, "%s: a register with no reply was applied\n", kName);
    ok = FALSE;
  }
  if (heldAfterRegister != FALSE) {
    fprintf(stderr, "%s: the result was still held after the register "
                    "failed\n", kName);
    ok = FALSE;
  }
  if (heldAfterDestroy != FALSE) {
    fprintf(stderr, "%s: the result was still held after "
                    "winbolonetDestroy\n", kName);
    ok = FALSE;
  }
  if (!goCheckPaths(kName, &ln, kExpected, count)) {
    ok = FALSE;
  }
  return ok;
}
