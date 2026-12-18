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
*Filename:      winbolonet_client.h
*Author:        John Morrison
*Creation Date: 23/09/01
*Last Modified: 30/03/26
*Purpose:
*  Client-side WinBolo.net surface: user auth. Linked into
*  binaries with a UI (SDL3 client, LogViewer).
*********************************************************/

#ifndef __WINBOLO_NET_CLIENT_H
#define __WINBOLO_NET_CLIENT_H

#include <stdio.h>
#include <string.h>
#include "global.h"
#include "wbn_supporter.h"

/*********************************************************
* Per-mode WinBolo.net play stats, parsed from the auth/login,
* auth/steam and auth/validate responses. Each integer is -1 when
* the field is absent from the response: the "open" mode carries
* only the counter fields, while "tourn"/"strict" also carry
* score (ELO), win/loss tallies and a ladder rank (rank -1 means
* unranked or absent). `valid` is FALSE when the response carried
* no stats object at all.
*********************************************************/
typedef struct {
  int numGames, numBases, numPills, numTanks;  /* -1 if absent */
  int score, wins, loses;                       /* -1 if absent (e.g. open) */
  int rank, rankTotal;                          /* rank -1 = unranked/absent */
} WbnModeStats;

typedef struct {
  bool valid;
  WbnModeStats open, tourn, strict;
} WbnStats;

/*********************************************************
*NAME:          winbolonetAuthLogin
*PURPOSE:
* Authenticates with WinBolo.net via POST /api/v1/auth/login.
* On success, writes the token and expiry into the provided
* buffers and returns TRUE.
*
*ARGUMENTS:
* username      - WinBolo.net username
* password      - WinBolo.net password
* tokenOut      - Buffer for token (must be >= 256 bytes)
* expiryOut     - Buffer for expiry string (must be >= 256 bytes)
* playerNameOut - Buffer for player name (must be >= PLAYER_NAME_LEN)
* rankOut       - 1v1 ladder position; -1 when unranked. May be NULL.
* rankTotalOut  - Total ranked players; 0 when absent. May be NULL.
* supporterOut  - The account's "supporter" and "supporter_platforms";
*                 not a supporter when absent. May be NULL.
* errorMsg      - Buffer for error message on failure
*********************************************************/
bool winbolonetAuthLogin(const char *username, const char *password, char *tokenOut, char *expiryOut, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg);

/*********************************************************
*NAME:          winbolonetAuthSteam
*PURPOSE:
* Authenticates with WinBolo.net via POST /api/v1/auth/steam
* using a hex-encoded Steam auth ticket. On success, writes
* the token and expiry into the provided buffers and returns
* TRUE.
*
*ARGUMENTS:
* steamTicketHex  - Hex-encoded Steam auth ticket
* tokenOut        - Buffer for token (must be >= 256 bytes)
* expiryOut       - Buffer for expiry string (must be >= 256 bytes)
* playerNameOut   - Buffer for player name (must be >= PLAYER_NAME_LEN)
* rankOut         - 1v1 ladder position; -1 when unranked. May be NULL.
* rankTotalOut    - Total ranked players; 0 when absent. May be NULL.
* supporterOut    - As winbolonetAuthLogin. May be NULL.
* errorMsg        - Buffer for error message on failure
*********************************************************/
bool winbolonetAuthSteam(const char *steamTicketHex, char *tokenOut, char *expiryOut, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg);

/*********************************************************
*NAME:          winbolonetAuthSteamRegister
*PURPOSE:
* Registers a new WinBolo.net account via
* POST /api/v1/auth/steam/register using a hex-encoded
* Steam auth ticket, a chosen username and an optional
* email. On success, writes the token and expiry into the
* provided buffers and returns TRUE.
*
*ARGUMENTS:
* steamTicketHex  - Hex-encoded Steam auth ticket
* username        - Chosen WinBolo.net username
* email           - Optional email; omitted when NULL or empty
* tokenOut        - Buffer for token (must be >= 256 bytes)
* expiryOut       - Buffer for expiry string (must be >= 256 bytes)
* playerNameOut   - Buffer for player name (must be >= PLAYER_NAME_LEN)
* rankOut         - 1v1 ladder position; -1 when unranked. May be NULL.
* rankTotalOut    - Total ranked players; 0 when absent. May be NULL.
* supporterOut    - As winbolonetAuthLogin. May be NULL.
* errorMsg        - Buffer for the server's human error message on failure
* errorCodeOut    - Buffer for the server's machine error code (e.g.
*                   "steam_already_linked") on failure; empty when absent.
*                   May be NULL.
*********************************************************/
bool winbolonetAuthSteamRegister(const char *steamTicketHex, const char *username, const char *email, char *tokenOut, char *expiryOut, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg, char *errorCodeOut);

/*********************************************************
*NAME:          winbolonetAuthValidate
*PURPOSE:
* Validates a stored auth token by calling
* POST /api/v1/auth/validate.
* Returns TRUE if the token is valid.
*
*ARGUMENTS:
* token         - The auth token to validate
* playerNameOut - Buffer for player name (must be >= PLAYER_NAME_LEN), may be NULL
* rankOut       - 1v1 ladder position; -1 when unranked. May be NULL.
* rankTotalOut  - Total ranked players; 0 when absent. May be NULL.
* errorMsg      - Buffer for error message on failure
*********************************************************/
bool winbolonetAuthValidate(const char *token, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, char *errorMsg);

/*********************************************************
*NAME:          winbolonetAuthValidateEx
*PURPOSE:
* winbolonetAuthValidate, also telling a token the server
* turned down from a check that never got an answer.
* *tokenRejectedOut is TRUE only when WinBolo.net answered
* and said the token is not valid (HTTP 200 with valid
* false, or 401 / 403); a caller clears the stored token
* only then, so a dropped connection does not sign the
* player out. May be NULL. supporterOut is as
* winbolonetAuthLogin's and may be NULL.
*********************************************************/
bool winbolonetAuthValidateEx(const char *token, char *playerNameOut, int *rankOut, int *rankTotalOut, WbnStats *statsOut, WbnSupporterInfo *supporterOut, char *errorMsg, bool *tokenRejectedOut);

/*********************************************************
*NAME:          winbolonetSupporterClaim
*PURPOSE:
* Asks WinBolo.net to record a store purchase of the
* Supporter item against the signed-in account
* (POST /api/v1/supporter/claim, the token as the bearer).
* The first account to claim a purchase keeps it. Blocks for
* the round trip: run it off the UI thread.
*
* Returns the reply's result, or WBN_CLAIM_NO_ANSWER when no
* reply with a known result came back (errorMsg says why).
* With a result, *supporterOut is the account's state after
* the call, whatever the result.
*
*ARGUMENTS:
* token        - User WBN token
* platform     - "steam", "apple" or "google"
* proof        - The store's proof string (for Steam, the hex
*                auth ticket)
* supporterOut - Account state after the call
* errorMsg     - Buffer (>= 512) for the reason there was no result
*********************************************************/
WbnClaimResult winbolonetSupporterClaim(const char *token, const char *platform, const char *proof, WbnSupporterInfo *supporterOut, char *errorMsg);

/*********************************************************
*NAME:          winbolonetClientJoinSession
*PURPOSE:
* Exchange (apiToken, serverKey) for a server-scoped
* player_key via POST /api/v1/client/join. The apiToken is
* the long-lived WBN credential stored in prefs; the
* player_key is short-lived and scoped to one server's
* session and is what the client ships on the JOIN wire.
* Returns TRUE on success (playerKeyOut populated), FALSE
* on failure (errorMsg populated).
*
*ARGUMENTS:
* apiToken     - WBN API token (from prefs)
* serverKey    - server_key of the server we're about to join
* playerKeyOut - Buffer for issued player_key
*                (must be >= WINBOLONET_KEY_LEN bytes)
* errorMsg     - Buffer for error message on failure
*********************************************************/
bool winbolonetClientJoinSession(const char *apiToken, const char *serverKey, char *playerKeyOut, char *errorMsg);

/*********************************************************
*NAME:          winbolonetClientJoinSpectatorSession
*PURPOSE:
* Mints a server-scoped spectator_key via POST
* /api/v1/client/join_spectator. A logged-in viewer
* authenticates with their apiToken as a bearer and sends
* only {server_key}; an anonymous viewer sends no auth and
* {server_key, player_name}. The spectator_key is what the
* viewer ships in the JOIN packet's key field; the server
* checks it with /client/verify_spectator. Returns TRUE on
* success (spectatorKeyOut populated), FALSE on failure
* (errorMsg populated).
*
*ARGUMENTS:
* apiToken        - WBN API token, or NULL/"" when anonymous
* serverKey       - server_key of the server being watched
* playerName      - Display name (used by the anonymous path)
* spectatorKeyOut - Buffer for the issued spectator_key
*                   (must be >= WINBOLONET_KEY_LEN bytes)
* errorMsg        - Buffer for error message on failure
*********************************************************/
bool winbolonetClientJoinSpectatorSession(const char *apiToken, const char *serverKey, const char *playerName, char *spectatorKeyOut, char *errorMsg);

/*********************************************************
*NAME:          winbolonetFetchMyLogs
*PURPOSE:
* Fetches the signed-in player's own game logs via
* GET /api/v1/logs/mine?page=<page>&limit=<limit> (newest
* first). The token is sent only as Authorization: Bearer,
* never as a query param. page is clamped to 1..10000 and
* limit to 1..100 server-side caps.
*
* Returns the HTTP status code (200 ok, 401 missing/expired
* token), -1 on transport error or empty token, or -2 if
* cancelled via *cancel_flag. On success *response_out is the
* heap-allocated JSON body the caller must free and parse
* ({logs, total, page, limit, total_pages}); may be NULL on
* error.
*
*ARGUMENTS:
* token        - User WBN bearer token (must be non-empty)
* page         - 1-based page number (clamped 1..10000)
* limit        - Results per page (clamped 1..100)
* response_out - Receives heap-allocated response string (caller frees)
* cancel_flag  - Pointer to an int polled during transfer
*                (NULL = no cancellation)
*********************************************************/
int winbolonetFetchMyLogs(const char *token, int page, int limit, char **response_out, volatile int *cancel_flag);

#endif /* __WINBOLO_NET_CLIENT_H */
