/*
 * $Id$
 *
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
*Name:          WinBolo.net Client
*Filename:      winbolonet_client.c
*Author:        John Morrison
*Creation Date: 23/09/01
*Last Modified: 30/03/26
*Purpose:
*  Client-side WinBolo.net auth: login (username/password),
*  Steam ticket exchange, and token validate; and the
*  Supporter claim.
*********************************************************/

#include <stdlib.h>
#include "cJSON.h"
#include "winbolonet_client.h"
#include "winbolonet_core.h"
#include "http.h"
#include "../bolo/public/util.h"  /* bolo_detect_client_type / bolo_client_type_name */
#include "wbn_supporter.h"         /* wbnSupporterReadInfo, wbnSupporterParseClaimReply */

/* Defined in winbolonet_core.c; consulted before httpDestroy() so the
 * one-shot auth calls below don't tear down a shared HTTP handle that
 * a running server/client session owns. Without the guard the session's
 * log upload and downloads, which do not start the module themselves,
 * return -1 until something starts it again. (wbn_api_post and wbn_api_get
 * start it on demand.) */
extern bool winboloNetRunning;

/*********************************************************
*NAME:          wbnParseRank
*PURPOSE:
* Extracts the optional top-level 1v1 ladder position from
* an auth response. `rank` is JSON null/absent when the
* player is unranked, mapped to -1; an integer is the
* 1-based position. `rank_total` is the ranked-player
* count, 0 when absent. Either out-param may be NULL.
* Tolerates older servers that omit both fields.
*********************************************************/
static void wbnParseRank(cJSON *resp, int *rankOut, int *rankTotalOut) {
  if (rankOut) {
    cJSON *rankObj = cJSON_GetObjectItem(resp, "rank");
    *rankOut = (rankObj && cJSON_IsNumber(rankObj)) ? rankObj->valueint : -1;
  }
  if (rankTotalOut) {
    cJSON *totalObj = cJSON_GetObjectItem(resp, "rank_total");
    *rankTotalOut = (totalObj && cJSON_IsNumber(totalObj)) ? totalObj->valueint : 0;
  }
}

/*********************************************************
*NAME:          wbnJsonInt
*PURPOSE:
* Reads an integer member from a JSON object, returning
* `absent` when the object or member is missing or not a
* number (e.g. an explicit null rank).
*********************************************************/
static int wbnJsonInt(cJSON *obj, const char *key, int absent) {
  cJSON *item = cJSON_GetObjectItem(obj, key);
  return (item && cJSON_IsNumber(item)) ? item->valueint : absent;
}

/*********************************************************
*NAME:          wbnParseModeStats
*PURPOSE:
* Fills one WbnModeStats from a per-mode stats object.
* Every absent field maps to -1, including a null rank.
* `mode` may be NULL (e.g. the response omits that mode),
* in which case all fields come out -1.
*********************************************************/
static void wbnParseModeStats(cJSON *mode, WbnModeStats *out) {
  out->numGames = wbnJsonInt(mode, "num_games", -1);
  out->numBases = wbnJsonInt(mode, "num_bases", -1);
  out->numPills = wbnJsonInt(mode, "num_pills", -1);
  out->numTanks = wbnJsonInt(mode, "num_tanks", -1);
  out->score = wbnJsonInt(mode, "score", -1);
  out->wins = wbnJsonInt(mode, "wins", -1);
  out->loses = wbnJsonInt(mode, "loses", -1);
  out->rank = wbnJsonInt(mode, "rank", -1);
  out->rankTotal = wbnJsonInt(mode, "rank_total", -1);
}

/*********************************************************
*NAME:          wbnParseStats
*PURPOSE:
* Extracts the optional per-mode `stats` object from an auth
* response into `out`. `valid` is set when the response
* carried a stats object; each mode's absent fields map to
* -1 (a null rank included). Tolerates older servers that
* omit the object entirely.
*********************************************************/
static void wbnParseStats(cJSON *resp, WbnStats *out) {
  cJSON *stats = cJSON_GetObjectItem(resp, "stats");
  out->valid = (stats != NULL && cJSON_IsObject(stats));
  wbnParseModeStats(cJSON_GetObjectItem(stats, "open"), &out->open);
  wbnParseModeStats(cJSON_GetObjectItem(stats, "tourn"), &out->tourn);
  wbnParseModeStats(cJSON_GetObjectItem(stats, "strict"), &out->strict);
}

/*********************************************************
*NAME:          winbolonetAuthLogin
*PURPOSE:
* Authenticates via POST /api/v1/auth/login and returns
* the token and expiry on success.
*********************************************************/
bool winbolonetAuthLogin(const char *username, const char *password, char *tokenOut, char *expiryOut, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  bool ok = FALSE;

  if (rankOut) *rankOut = -1;
  if (rankTotalOut) *rankTotalOut = 0;
  if (statsOut) statsOut->valid = FALSE;
  if (supporterOut) wbnSupporterReadInfo(NULL, supporterOut);

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return FALSE;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "username", username);
  cJSON_AddStringToObject(body, "password", password);

  status = wbn_api_call("auth/login", body, &resp);
  cJSON_Delete(body);

  if (status == 200 && resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      cJSON *tokenObj = cJSON_GetObjectItem(resp, "token");
      cJSON *expiryObj = cJSON_GetObjectItem(resp, "expires_at");
      if (tokenObj && cJSON_IsString(tokenObj) && expiryObj && cJSON_IsString(expiryObj)) {
        snprintf(tokenOut, 256, "%s", tokenObj->valuestring);
        snprintf(expiryOut, 256, "%s", expiryObj->valuestring);
        playerNameOut[0] = '\0';
        cJSON *nameObj = cJSON_GetObjectItem(resp, "display_name");
        if (nameObj && cJSON_IsString(nameObj)) {
          strncpy(playerNameOut, nameObj->valuestring, PLAYER_NAME_LEN - 1);
          playerNameOut[PLAYER_NAME_LEN - 1] = '\0';
        }
        wbnParseRank(resp, rankOut, rankTotalOut);
        if (statsOut) wbnParseStats(resp, statsOut);
        if (supporterOut) wbnSupporterReadInfo(resp, supporterOut);
        ok = TRUE;
      } else {
        strcpy(errorMsg, "Invalid response from WinBolo.net");
      }
    }
  } else if (resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      strcpy(errorMsg, "Login failed");
    }
  } else {
    strcpy(errorMsg, "No response from WinBolo.net");
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return ok;
}

/*********************************************************
*NAME:          winbolonetAuthSteam
*PURPOSE:
* Authenticates via POST /api/v1/auth/steam using a
* hex-encoded Steam auth ticket. Returns token and expiry
* on success, just like winbolonetAuthLogin.
*********************************************************/
bool winbolonetAuthSteam(const char *steamTicketHex, char *tokenOut, char *expiryOut, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  bool ok = FALSE;

  if (rankOut) *rankOut = -1;
  if (rankTotalOut) *rankTotalOut = 0;
  if (statsOut) statsOut->valid = FALSE;
  if (supporterOut) wbnSupporterReadInfo(NULL, supporterOut);

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return FALSE;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "ticket", steamTicketHex);

  status = wbn_api_call("auth/steam", body, &resp);
  cJSON_Delete(body);

  if (status == 200 && resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      cJSON *tokenObj = cJSON_GetObjectItem(resp, "token");
      cJSON *expiryObj = cJSON_GetObjectItem(resp, "expires_at");
      if (tokenObj && cJSON_IsString(tokenObj) && expiryObj && cJSON_IsString(expiryObj)) {
        snprintf(tokenOut, 256, "%s", tokenObj->valuestring);
        snprintf(expiryOut, 256, "%s", expiryObj->valuestring);
        playerNameOut[0] = '\0';
        cJSON *nameObj = cJSON_GetObjectItem(resp, "display_name");
        if (nameObj && cJSON_IsString(nameObj)) {
          strncpy(playerNameOut, nameObj->valuestring, PLAYER_NAME_LEN - 1);
          playerNameOut[PLAYER_NAME_LEN - 1] = '\0';
        }
        wbnParseRank(resp, rankOut, rankTotalOut);
        if (statsOut) wbnParseStats(resp, statsOut);
        if (supporterOut) wbnSupporterReadInfo(resp, supporterOut);
        ok = TRUE;
      } else {
        strcpy(errorMsg, "Invalid response from WinBolo.net");
      }
    }
  } else if (resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      strcpy(errorMsg, "Steam authentication failed");
    }
  } else {
    strcpy(errorMsg, "No response from WinBolo.net");
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return ok;
}

/*********************************************************
*NAME:          winbolonetAuthSteamRegister
*PURPOSE:
* Registers a new WinBolo.net account via
* POST /api/v1/auth/steam/register using a hex-encoded
* Steam auth ticket plus a chosen username (and optional
* email). Returns token and expiry on success, just like
* winbolonetAuthSteam.
*********************************************************/
bool winbolonetAuthSteamRegister(const char *steamTicketHex, const char *username, const char *email, char *tokenOut, char *expiryOut, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg, char *errorCodeOut) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  bool ok = FALSE;

  if (rankOut) *rankOut = -1;
  if (rankTotalOut) *rankTotalOut = 0;
  if (statsOut) statsOut->valid = FALSE;
  if (supporterOut) wbnSupporterReadInfo(NULL, supporterOut);
  if (errorCodeOut) errorCodeOut[0] = '\0';

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return FALSE;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "ticket", steamTicketHex);
  cJSON_AddStringToObject(body, "username", username);
  if (email && email[0] != '\0') {
    cJSON_AddStringToObject(body, "email", email);
  }

  status = wbn_api_call("auth/steam/register", body, &resp);
  cJSON_Delete(body);

  /* The server pairs a human "error" message with a machine "code"
   * (e.g. "steam_already_linked") on failure; capture the code so the
   * caller can map it to a localized message. */
  if (resp && errorCodeOut) {
    cJSON *codeObj = cJSON_GetObjectItem(resp, "code");
    if (codeObj && cJSON_IsString(codeObj)) {
      snprintf(errorCodeOut, 128, "%s", codeObj->valuestring);
    }
  }

  if (status == 200 && resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      cJSON *tokenObj = cJSON_GetObjectItem(resp, "token");
      cJSON *expiryObj = cJSON_GetObjectItem(resp, "expires_at");
      if (tokenObj && cJSON_IsString(tokenObj) && expiryObj && cJSON_IsString(expiryObj)) {
        snprintf(tokenOut, 256, "%s", tokenObj->valuestring);
        snprintf(expiryOut, 256, "%s", expiryObj->valuestring);
        playerNameOut[0] = '\0';
        cJSON *nameObj = cJSON_GetObjectItem(resp, "display_name");
        if (nameObj && cJSON_IsString(nameObj)) {
          strncpy(playerNameOut, nameObj->valuestring, PLAYER_NAME_LEN - 1);
          playerNameOut[PLAYER_NAME_LEN - 1] = '\0';
        }
        wbnParseRank(resp, rankOut, rankTotalOut);
        if (statsOut) wbnParseStats(resp, statsOut);
        if (supporterOut) wbnSupporterReadInfo(resp, supporterOut);
        ok = TRUE;
      } else {
        strcpy(errorMsg, "Invalid response from WinBolo.net");
      }
    }
  } else if (resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      strcpy(errorMsg, "Steam registration failed");
    }
  } else {
    strcpy(errorMsg, "No response from WinBolo.net");
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return ok;
}

/*********************************************************
*NAME:          winbolonetAuthValidate
*PURPOSE:
* Validates a token via POST /api/v1/auth/validate.
* Returns TRUE if the token is still valid.
*********************************************************/
bool winbolonetAuthValidate(const char *token, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, char *errorMsg) {
  return winbolonetAuthValidateEx(token, playerNameOut, rankOut, rankTotalOut,
                                  statsOut, NULL, errorMsg, NULL);
}

bool winbolonetAuthValidateEx(const char *token, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg, bool *tokenRejectedOut) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  bool ok = FALSE;

  if (tokenRejectedOut) *tokenRejectedOut = FALSE;
  if (rankOut) *rankOut = -1;
  if (rankTotalOut) *rankTotalOut = 0;
  if (statsOut) statsOut->valid = FALSE;
  if (supporterOut) wbnSupporterReadInfo(NULL, supporterOut);

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return FALSE;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "token", token);

  status = wbn_api_call("auth/validate", body, &resp);
  cJSON_Delete(body);

  if (status == 200 && resp) {
    cJSON *validObj = cJSON_GetObjectItem(resp, "valid");
    if (validObj && cJSON_IsTrue(validObj)) {
      if (playerNameOut) {
        playerNameOut[0] = '\0';
        cJSON *nameObj = cJSON_GetObjectItem(resp, "display_name");
        if (nameObj && cJSON_IsString(nameObj)) {
          strncpy(playerNameOut, nameObj->valuestring, PLAYER_NAME_LEN - 1);
          playerNameOut[PLAYER_NAME_LEN - 1] = '\0';
        }
      }
      wbnParseRank(resp, rankOut, rankTotalOut);
      if (statsOut) wbnParseStats(resp, statsOut);
      if (supporterOut) wbnSupporterReadInfo(resp, supporterOut);
      ok = TRUE;
    } else {
      cJSON *errObj = cJSON_GetObjectItem(resp, "error");
      if (errObj && cJSON_IsString(errObj)) {
        snprintf(errorMsg, 512, "%s", errObj->valuestring);
      } else {
        strcpy(errorMsg, "Token is no longer valid");
      }
      if (tokenRejectedOut) *tokenRejectedOut = TRUE;
    }
  } else if (resp) {
    if (tokenRejectedOut && (status == 401 || status == 403)) {
      *tokenRejectedOut = TRUE;
    }
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      strcpy(errorMsg, "Validation failed");
    }
  } else {
    strcpy(errorMsg, "No response from WinBolo.net");
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return ok;
}

/*********************************************************
*NAME:          winbolonetClientJoinSession
*PURPOSE:
* Exchanges (apiToken, serverKey) for a server-scoped
* player_key via POST /api/v1/client/join. The API token
* never leaves the client; only the issued player_key gets
* shipped in the JOIN packet's wire field.
*********************************************************/
bool winbolonetClientJoinSession(const char *apiToken, const char *serverKey, char *playerKeyOut, char *errorMsg) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  bool ok = FALSE;

  playerKeyOut[0] = '\0';

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return FALSE;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "token", apiToken);
  cJSON_AddStringToObject(body, "server_key", serverKey);
  cJSON_AddStringToObject(body, "platform",
                          bolo_client_type_name(bolo_detect_client_type()));

  status = wbn_api_call("client/join", body, &resp);
  cJSON_Delete(body);

  if (status == 200 && resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      cJSON *keyObj = cJSON_GetObjectItem(resp, "player_key");
      if (keyObj && cJSON_IsString(keyObj)) {
        strncpy(playerKeyOut, keyObj->valuestring, WINBOLONET_KEY_LEN - 1);
        playerKeyOut[WINBOLONET_KEY_LEN - 1] = '\0';
        ok = TRUE;
      } else {
        strcpy(errorMsg, "WinBolo.net returned no player key");
      }
    }
  } else if (resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      strcpy(errorMsg, "WinBolo.net join failed");
    }
  } else {
    strcpy(errorMsg, "No response from WinBolo.net");
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return ok;
}

/*********************************************************
*NAME:          winbolonetClientJoinSpectatorSession
*PURPOSE:
* Exchanges a logged-in user's apiToken (bearer) or an
* anonymous {server_key, player_name} for a server-scoped
* spectator_key via POST /api/v1/client/join_spectator.
* Mirrors winbolonetClientJoinSession; the apiToken never
* leaves the client (it rides only as the Authorization
* bearer), and only the issued spectator_key is shipped in
* the JOIN packet.
*********************************************************/
bool winbolonetClientJoinSpectatorSession(const char *apiToken, const char *serverKey, const char *playerName, char *spectatorKeyOut, char *errorMsg) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  bool ok = FALSE;
  bool loggedIn = (apiToken != NULL && apiToken[0] != '\0');

  spectatorKeyOut[0] = '\0';

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return FALSE;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "server_key", serverKey);
  /* Outside the branch below: this names the build, not the viewer, so a
   * signed-in and an anonymous spectator report it alike. */
  cJSON_AddStringToObject(body, "platform",
                          bolo_client_type_name(bolo_detect_client_type()));
  if (!loggedIn) {
    /* Anonymous viewer: no bearer; the backend mints an
     * unattributed spectator_key against the supplied name. */
    cJSON_AddStringToObject(body, "player_name", playerName ? playerName : "");
  }

  status = wbn_api_call_bearer("client/join_spectator", body,
                               loggedIn ? apiToken : NULL, &resp);
  cJSON_Delete(body);

  if (status == 200 && resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      cJSON *keyObj = cJSON_GetObjectItem(resp, "spectator_key");
      if (keyObj && cJSON_IsString(keyObj)) {
        strncpy(spectatorKeyOut, keyObj->valuestring, WINBOLONET_KEY_LEN - 1);
        spectatorKeyOut[WINBOLONET_KEY_LEN - 1] = '\0';
        ok = TRUE;
      } else {
        strcpy(errorMsg, "WinBolo.net returned no spectator key");
      }
    }
  } else if (resp) {
    cJSON *errObj = cJSON_GetObjectItem(resp, "error");
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else {
      strcpy(errorMsg, "WinBolo.net spectator join failed");
    }
  } else {
    strcpy(errorMsg, "No response from WinBolo.net");
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return ok;
}

/*********************************************************
*NAME:          winbolonetSupporterClaim
*PURPOSE:
* Asks WinBolo.net to record a store purchase of the
* Supporter item against the signed-in account, via
* POST /api/v1/supporter/claim with the user's token as the
* bearer. Blocks for the round trip, so callers run it off
* the UI thread.
*
* Returns the reply's result. When the reply names one,
* *supporterOut is the account's state after the call
* whatever the result; otherwise (no reply, or one without a
* known result) it is left alone and WBN_CLAIM_NO_ANSWER is
* returned with errorMsg filled.
*********************************************************/
WbnClaimResult winbolonetSupporterClaim(const char *token, const char *platform,
                                        const char *proof,
                                        WbnSupporterInfo *supporterOut,
                                        char *errorMsg) {
  cJSON *body = NULL;
  cJSON *resp = NULL;
  int status;
  WbnClaimResult result;

  errorMsg[0] = '\0';
  if (token == NULL || token[0] == '\0' || platform == NULL ||
      proof == NULL || proof[0] == '\0') {
    strcpy(errorMsg, "Nothing to claim");
    return WBN_CLAIM_NO_ANSWER;
  }

  if (httpCreate() != TRUE) {
    strcpy(errorMsg, "Could not initialise HTTP");
    return WBN_CLAIM_NO_ANSWER;
  }

  body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "platform", platform);
  cJSON_AddStringToObject(body, "proof", proof);

  status = wbn_api_call_bearer("supporter/claim", body, token, &resp);
  cJSON_Delete(body);

  result = wbnSupporterParseClaimReply(status, resp, supporterOut);
  if (result == WBN_CLAIM_NO_ANSWER) {
    cJSON *errObj = resp ? cJSON_GetObjectItem(resp, "error") : NULL;
    if (errObj && cJSON_IsString(errObj)) {
      snprintf(errorMsg, 512, "%s", errObj->valuestring);
    } else if (resp) {
      snprintf(errorMsg, 512, "Unreadable claim reply (HTTP %d)", status);
    } else {
      strcpy(errorMsg, "No response from WinBolo.net");
    }
  }

  cJSON_Delete(resp);
  if (winboloNetRunning != TRUE) {
    httpDestroy();
  }
  return result;
}

/*********************************************************
*NAME:          winbolonetFetchMyLogs
*PURPOSE:
* Fetches the signed-in player's own game logs via
* GET /api/v1/logs/mine?page=<page>&limit=<limit>, newest
* first. The user's WBN token rides only as the
* Authorization: Bearer header (never a query param, so it
* can't leak into proxy/access logs). page is clamped to
* 1..10000 and limit to 1..100 to match the server caps.
*
* Returns the HTTP status code (200 on success, 401 when the
* token is missing/expired), -1 on transport error or when
* token is NULL/empty, or -2 if cancelled via *cancel_flag.
* On success *response_out is the heap-allocated JSON body the
* caller must free and parse ({logs, total, page, limit,
* total_pages}); on error it may be NULL.
*
*ARGUMENTS:
* token        - User WBN bearer token (must be non-empty)
* page         - 1-based page number (clamped 1..10000)
* limit        - Results per page (clamped 1..100)
* response_out - Receives heap-allocated response string (caller frees)
* cancel_flag  - Pointer to an int polled during transfer
*                (NULL = no cancellation)
*********************************************************/
int winbolonetFetchMyLogs(const char *token, int page, int limit,
                          char **response_out, volatile int *cancel_flag) {
  char path[64];

  if (response_out) *response_out = NULL;
  if (token == NULL || token[0] == '\0') return -1;

  if (page < 1) page = 1;
  if (page > 10000) page = 10000;
  if (limit < 1) limit = 1;
  if (limit > 100) limit = 100;

  snprintf(path, sizeof(path), "logs/mine?page=%d&limit=%d", page, limit);
  return wbn_api_get_bearer_cancellable(path, token, response_out, cancel_flag);
}
