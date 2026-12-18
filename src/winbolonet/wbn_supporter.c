/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          wbn_supporter
 * Filename:      wbn_supporter.c
 * Purpose:
 *   Readers for WinBolo.net's Supporter fields and the
 *   supporter/claim reply, and the client's claim decision.
 *   See wbn_supporter.h.
 *********************************************************/

#include "wbn_supporter.h"

#include <string.h>

#include "cJSON.h"

unsigned wbnSupporterPlatformBit(const char *name) {
  if (name == NULL) return 0;
  if (strcmp(name, "steam") == 0) return WBN_SUPPORTER_PLATFORM_STEAM;
  if (strcmp(name, "apple") == 0) return WBN_SUPPORTER_PLATFORM_APPLE;
  if (strcmp(name, "google") == 0) return WBN_SUPPORTER_PLATFORM_GOOGLE;
  return 0;
}

bool wbnSupporterReadFlag(const struct cJSON *resp) {
  const cJSON *obj;
  if (resp == NULL) return false;
  obj = cJSON_GetObjectItemCaseSensitive(resp, "supporter");
  return obj != NULL && cJSON_IsTrue(obj);
}

void wbnSupporterReadInfo(const struct cJSON *resp, WbnSupporterInfo *out) {
  const cJSON *list;
  const cJSON *item;
  if (out == NULL) return;
  out->supporter = wbnSupporterReadFlag(resp);
  out->platforms = 0;
  if (resp == NULL) return;
  list = cJSON_GetObjectItemCaseSensitive(resp, "supporter_platforms");
  if (list == NULL || !cJSON_IsArray(list)) return;
  cJSON_ArrayForEach(item, list) {
    if (cJSON_IsString(item)) {
      out->platforms |= wbnSupporterPlatformBit(item->valuestring);
    }
  }
}

WbnClaimResult wbnSupporterClaimResultFromString(const char *s) {
  if (s == NULL) return WBN_CLAIM_NO_ANSWER;
  if (strcmp(s, "claimed") == 0) return WBN_CLAIM_CLAIMED;
  if (strcmp(s, "already_yours") == 0) return WBN_CLAIM_ALREADY_YOURS;
  if (strcmp(s, "claimed_by_other") == 0) return WBN_CLAIM_CLAIMED_BY_OTHER;
  if (strcmp(s, "invalid") == 0) return WBN_CLAIM_INVALID;
  if (strcmp(s, "revoked") == 0) return WBN_CLAIM_REVOKED;
  if (strcmp(s, "store_unavailable") == 0) return WBN_CLAIM_STORE_UNAVAILABLE;
  if (strcmp(s, "not_configured") == 0) return WBN_CLAIM_NOT_CONFIGURED;
  return WBN_CLAIM_NO_ANSWER;
}

const char *wbnSupporterClaimResultName(WbnClaimResult r) {
  switch (r) {
  case WBN_CLAIM_NONE:              return "none";
  case WBN_CLAIM_CLAIMED:           return "claimed";
  case WBN_CLAIM_ALREADY_YOURS:     return "already_yours";
  case WBN_CLAIM_CLAIMED_BY_OTHER:  return "claimed_by_other";
  case WBN_CLAIM_INVALID:           return "invalid";
  case WBN_CLAIM_REVOKED:           return "revoked";
  case WBN_CLAIM_STORE_UNAVAILABLE: return "store_unavailable";
  case WBN_CLAIM_NOT_CONFIGURED:    return "not_configured";
  case WBN_CLAIM_NO_ANSWER:         return "no_answer";
  }
  return "no_answer";
}

WbnClaimResult wbnSupporterParseClaimReply(int status, const struct cJSON *resp,
                                           WbnSupporterInfo *infoOut) {
  const cJSON *resultObj;
  WbnClaimResult r;
  if (status < 0 || resp == NULL) return WBN_CLAIM_NO_ANSWER;
  resultObj = cJSON_GetObjectItemCaseSensitive(resp, "result");
  if (resultObj == NULL || !cJSON_IsString(resultObj)) {
    return WBN_CLAIM_NO_ANSWER;
  }
  r = wbnSupporterClaimResultFromString(resultObj->valuestring);
  if (r != WBN_CLAIM_NO_ANSWER && infoOut != NULL) {
    wbnSupporterReadInfo(resp, infoOut);
  }
  return r;
}

bool wbnSupporterClaimFinal(WbnClaimResult r) {
  return r == WBN_CLAIM_CLAIMED_BY_OTHER || r == WBN_CLAIM_INVALID ||
         r == WBN_CLAIM_REVOKED || r == WBN_CLAIM_NOT_CONFIGURED;
}

bool wbnSupporterClaimWanted(bool ownedLocally, unsigned platformBit,
                             const WbnSupporterInfo *account,
                             bool finalThisRun) {
  if (!ownedLocally || platformBit == 0 || finalThisRun) return false;
  if (account != NULL && (account->platforms & platformBit) != 0) return false;
  return true;
}
