/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          wbn_supporter
 * Filename:      wbn_supporter.h
 * Purpose:
 *   The WinBolo.net side of Supporter status: reading the
 *   "supporter" and "supporter_platforms" fields of the auth
 *   and verify replies, reading a POST /api/v1/supporter/claim
 *   reply, and deciding whether a client should send a claim.
 *   Pure cJSON with no transport, so the server and client
 *   parsers share it and the unit tests link it on its own.
 *********************************************************/

#ifndef __WBN_SUPPORTER_H
#define __WBN_SUPPORTER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cJSON;

/* One bit per store in "supporter_platforms". */
#define WBN_SUPPORTER_PLATFORM_STEAM  0x01u
#define WBN_SUPPORTER_PLATFORM_APPLE  0x02u
#define WBN_SUPPORTER_PLATFORM_GOOGLE 0x04u

/* An account's Supporter answer. A reply without the fields reads as
 * not a supporter with no platforms. */
typedef struct {
  bool supporter;       /* "supporter" */
  unsigned platforms;   /* "supporter_platforms" as WBN_SUPPORTER_PLATFORM_* */
} WbnSupporterInfo;

/* The "result" of a supporter/claim reply. */
typedef enum {
  WBN_CLAIM_NONE = 0,           /* no claim has been answered */
  WBN_CLAIM_CLAIMED,            /* "claimed" */
  WBN_CLAIM_ALREADY_YOURS,      /* "already_yours" */
  WBN_CLAIM_CLAIMED_BY_OTHER,   /* "claimed_by_other" */
  WBN_CLAIM_INVALID,            /* "invalid" */
  WBN_CLAIM_REVOKED,            /* "revoked" */
  WBN_CLAIM_STORE_UNAVAILABLE,  /* "store_unavailable" */
  WBN_CLAIM_NOT_CONFIGURED,     /* "not_configured" */
  WBN_CLAIM_NO_ANSWER           /* no reply, or one without a known result */
} WbnClaimResult;

/*********************************************************
 *NAME:          wbnSupporterPlatformBit
 *PURPOSE:
 * The WBN_SUPPORTER_PLATFORM_* bit for a platform name
 * ("steam", "apple", "google"), or 0 for NULL or any other
 * string.
 *********************************************************/
unsigned wbnSupporterPlatformBit(const char *name);

/*********************************************************
 *NAME:          wbnSupporterReadFlag
 *PURPOSE:
 * The "supporter" member of a reply object: TRUE only when it
 * is present and JSON true. NULL reads as FALSE.
 *********************************************************/
bool wbnSupporterReadFlag(const struct cJSON *resp);

/*********************************************************
 *NAME:          wbnSupporterReadInfo
 *PURPOSE:
 * Reads "supporter" and "supporter_platforms" from a reply
 * object into out. A missing or mistyped field reads as
 * false / no platforms; unknown platform names are skipped.
 * resp may be NULL.
 *********************************************************/
void wbnSupporterReadInfo(const struct cJSON *resp, WbnSupporterInfo *out);

/*********************************************************
 *NAME:          wbnSupporterClaimResultFromString
 *PURPOSE:
 * Maps a claim reply's "result" string to WbnClaimResult.
 * NULL or an unknown string is WBN_CLAIM_NO_ANSWER.
 *********************************************************/
WbnClaimResult wbnSupporterClaimResultFromString(const char *s);

/*********************************************************
 *NAME:          wbnSupporterClaimResultName
 *PURPOSE:
 * The wire name of a result ("claimed", ...), "none" for
 * WBN_CLAIM_NONE and "no_answer" for WBN_CLAIM_NO_ANSWER.
 * For logs.
 *********************************************************/
const char *wbnSupporterClaimResultName(WbnClaimResult r);

/*********************************************************
 *NAME:          wbnSupporterParseClaimReply
 *PURPOSE:
 * Reads a supporter/claim reply. Returns the result. When the
 * reply carries a known result, infoOut is set from it, since
 * "supporter" describes the account after the call whatever
 * the result; otherwise infoOut is left alone. The HTTP status
 * is not consulted beyond -1 (nothing was sent): WinBolo.net
 * may answer a refusal with an error status and still name
 * the result.
 *
 *ARGUMENTS:
 * status  - HTTP status, or -1 when the post never went out
 * resp    - Parsed reply, or NULL
 * infoOut - Account state after the call. May be NULL.
 *********************************************************/
WbnClaimResult wbnSupporterParseClaimReply(int status, const struct cJSON *resp,
                                           WbnSupporterInfo *infoOut);

/*********************************************************
 *NAME:          wbnSupporterClaimFinal
 *PURPOSE:
 * TRUE for the results after which the client does not send
 * the same claim again in this run of the program:
 * claimed_by_other, invalid, revoked and not_configured.
 * store_unavailable and no answer are tried again at the next
 * sign-in or token validation.
 *********************************************************/
bool wbnSupporterClaimFinal(WbnClaimResult r);

/*********************************************************
 *NAME:          wbnSupporterClaimWanted
 *PURPOSE:
 * Whether a signed-in client should send a claim now: the
 * store reports the Supporter item owned on this device, the
 * store has a platform, the account does not already list
 * that platform, and no final answer has come back this run.
 *
 *ARGUMENTS:
 * ownedLocally  - The store's local answer
 * platformBit   - WBN_SUPPORTER_PLATFORM_* of this build's
 *                 store, 0 when it sells through none
 * account       - The signed-in account's answer
 * finalThisRun  - A final result came back this run
 *********************************************************/
bool wbnSupporterClaimWanted(bool ownedLocally, unsigned platformBit,
                             const WbnSupporterInfo *account,
                             bool finalThisRun);

#ifdef __cplusplus
}
#endif

#endif /* __WBN_SUPPORTER_H */
