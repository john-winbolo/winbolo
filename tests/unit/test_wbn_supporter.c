/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Tests for wbn_supporter.c: reading "supporter" and "supporter_platforms"
 * from WinBolo.net replies written as JSON text, reading supporter/claim
 * replies, and the client's decision whether to send a claim and whether a
 * result stops further claims this run.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "test_harness.h"
#include "wbn_supporter.h"

/* Parse text, read it with wbnSupporterReadInfo, free it. */
static WbnSupporterInfo readInfo(const char *json) {
  WbnSupporterInfo info;
  cJSON *resp = cJSON_Parse(json);
  info.supporter = true;      /* prove the reader overwrites both fields */
  info.platforms = 0xFFu;
  wbnSupporterReadInfo(resp, &info);
  cJSON_Delete(resp);
  return info;
}

static bool readFlag(const char *json) {
  cJSON *resp = cJSON_Parse(json);
  bool v = wbnSupporterReadFlag(resp);
  cJSON_Delete(resp);
  return v;
}

/* An auth reply with both fields, one without, and mistyped ones. */
static int auth_reply_fields(void) {
  WbnSupporterInfo info;

  info = readInfo("{\"token\":\"t\",\"expires_at\":\"x\",\"supporter\":true,"
                  "\"supporter_platforms\":[\"steam\",\"google\"]}");
  UT_ASSERT(info.supporter == true);
  UT_ASSERT_MSG(info.platforms == (WBN_SUPPORTER_PLATFORM_STEAM |
                                   WBN_SUPPORTER_PLATFORM_GOOGLE),
                "platforms 0x%x", info.platforms);

  info = readInfo("{\"supporter\":true,\"supporter_platforms\":[\"apple\"]}");
  UT_ASSERT(info.platforms == WBN_SUPPORTER_PLATFORM_APPLE);

  /* Missing fields: not a supporter, no platforms. */
  info = readInfo("{\"token\":\"t\",\"expires_at\":\"x\"}");
  UT_ASSERT(info.supporter == false);
  UT_ASSERT(info.platforms == 0);

  /* No reply at all. */
  info.supporter = true;
  info.platforms = 7;
  wbnSupporterReadInfo(NULL, &info);
  UT_ASSERT(info.supporter == false && info.platforms == 0);

  /* Mistyped: a string "true" is not true; a non-array list is empty;
   * unknown names and non-strings in the list are skipped. */
  info = readInfo("{\"supporter\":\"true\",\"supporter_platforms\":\"steam\"}");
  UT_ASSERT(info.supporter == false);
  UT_ASSERT(info.platforms == 0);
  info = readInfo("{\"supporter\":false,"
                  "\"supporter_platforms\":[\"xbox\",3,null,\"steam\"]}");
  UT_ASSERT(info.supporter == false);
  /* The two fields are read independently. */
  UT_ASSERT(info.platforms == WBN_SUPPORTER_PLATFORM_STEAM);
  return 0;
}

/* The verify replies the server reads (client/verify and
 * client/verify_join_code) carry only "supporter". */
static int verify_reply_flag(void) {
  UT_ASSERT(readFlag("{\"has_steam\":true,\"supporter\":true}") == true);
  UT_ASSERT(readFlag("{\"has_steam\":true,\"supporter\":false}") == false);
  UT_ASSERT(readFlag("{\"has_steam\":true}") == false);
  UT_ASSERT(readFlag("{\"ok\":true,\"is_logged_in\":true,"
                     "\"player_name\":\"Web\",\"supporter\":true}") == true);
  UT_ASSERT(readFlag("{\"supporter\":1}") == false);
  UT_ASSERT(readFlag("{\"supporter\":null}") == false);
  UT_ASSERT(wbnSupporterReadFlag(NULL) == false);
  return 0;
}

static int platform_bits(void) {
  UT_ASSERT(wbnSupporterPlatformBit("steam") == WBN_SUPPORTER_PLATFORM_STEAM);
  UT_ASSERT(wbnSupporterPlatformBit("apple") == WBN_SUPPORTER_PLATFORM_APPLE);
  UT_ASSERT(wbnSupporterPlatformBit("google") == WBN_SUPPORTER_PLATFORM_GOOGLE);
  UT_ASSERT(wbnSupporterPlatformBit("Steam") == 0);
  UT_ASSERT(wbnSupporterPlatformBit("") == 0);
  UT_ASSERT(wbnSupporterPlatformBit(NULL) == 0);
  return 0;
}

/* Parse a claim reply and return its result, with the account state. */
static WbnClaimResult parseClaim(int status, const char *json,
                                 WbnSupporterInfo *info) {
  cJSON *resp = json ? cJSON_Parse(json) : NULL;
  WbnClaimResult r = wbnSupporterParseClaimReply(status, resp, info);
  cJSON_Delete(resp);
  return r;
}

static int claim_reply(void) {
  static const struct {
    const char *name;
    WbnClaimResult result;
  } names[] = {
    { "claimed",           WBN_CLAIM_CLAIMED },
    { "already_yours",     WBN_CLAIM_ALREADY_YOURS },
    { "claimed_by_other",  WBN_CLAIM_CLAIMED_BY_OTHER },
    { "invalid",           WBN_CLAIM_INVALID },
    { "revoked",           WBN_CLAIM_REVOKED },
    { "store_unavailable", WBN_CLAIM_STORE_UNAVAILABLE },
    { "not_configured",    WBN_CLAIM_NOT_CONFIGURED },
  };
  WbnSupporterInfo info;
  char json[256];
  size_t i;

  for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    UT_ASSERT_MSG(wbnSupporterClaimResultFromString(names[i].name) ==
                      names[i].result, "result \"%s\"", names[i].name);
    UT_ASSERT_MSG(strcmp(wbnSupporterClaimResultName(names[i].result),
                         names[i].name) == 0, "name of \"%s\"", names[i].name);
    snprintf(json, sizeof(json),
             "{\"result\":\"%s\",\"supporter\":true,"
             "\"supporter_platforms\":[\"steam\"]}", names[i].name);
    memset(&info, 0, sizeof(info));
    UT_ASSERT_MSG(parseClaim(200, json, &info) == names[i].result,
                  "parse of \"%s\"", names[i].name);
    /* "supporter" describes the account whatever the result. */
    UT_ASSERT(info.supporter == true);
    UT_ASSERT(info.platforms == WBN_SUPPORTER_PLATFORM_STEAM);
  }

  /* A refusal sent with an error status still names its result, and an
   * account that is not a supporter afterwards reads as such. */
  info.supporter = true;
  info.platforms = WBN_SUPPORTER_PLATFORM_STEAM;
  UT_ASSERT(parseClaim(409, "{\"result\":\"claimed_by_other\","
                            "\"supporter\":false,\"supporter_platforms\":[]}",
                       &info) == WBN_CLAIM_CLAIMED_BY_OTHER);
  UT_ASSERT(info.supporter == false && info.platforms == 0);

  /* No answer: the account state is left as it was. */
  info.supporter = true;
  info.platforms = WBN_SUPPORTER_PLATFORM_APPLE;
  UT_ASSERT(parseClaim(-1, NULL, &info) == WBN_CLAIM_NO_ANSWER);
  UT_ASSERT(parseClaim(500, NULL, &info) == WBN_CLAIM_NO_ANSWER);
  UT_ASSERT(parseClaim(401, "{\"error\":\"Unauthorized\"}", &info) ==
            WBN_CLAIM_NO_ANSWER);
  UT_ASSERT(parseClaim(200, "{\"result\":\"maybe\",\"supporter\":false}",
                       &info) == WBN_CLAIM_NO_ANSWER);
  UT_ASSERT(parseClaim(200, "{\"result\":7,\"supporter\":false}", &info) ==
            WBN_CLAIM_NO_ANSWER);
  UT_ASSERT(info.supporter == true);
  UT_ASSERT(info.platforms == WBN_SUPPORTER_PLATFORM_APPLE);

  /* A reply that leaves out the account fields reads them as empty. */
  UT_ASSERT(parseClaim(200, "{\"result\":\"store_unavailable\"}", &info) ==
            WBN_CLAIM_STORE_UNAVAILABLE);
  UT_ASSERT(info.supporter == false && info.platforms == 0);

  /* infoOut may be NULL. */
  UT_ASSERT(parseClaim(200, "{\"result\":\"claimed\"}", NULL) ==
            WBN_CLAIM_CLAIMED);
  UT_ASSERT(wbnSupporterClaimResultFromString(NULL) == WBN_CLAIM_NO_ANSWER);
  return 0;
}

/* Which results stop further claims this run. */
static int claim_final(void) {
  UT_ASSERT(wbnSupporterClaimFinal(WBN_CLAIM_CLAIMED_BY_OTHER));
  UT_ASSERT(wbnSupporterClaimFinal(WBN_CLAIM_INVALID));
  UT_ASSERT(wbnSupporterClaimFinal(WBN_CLAIM_REVOKED));
  UT_ASSERT(wbnSupporterClaimFinal(WBN_CLAIM_NOT_CONFIGURED));
  UT_ASSERT(!wbnSupporterClaimFinal(WBN_CLAIM_STORE_UNAVAILABLE));
  UT_ASSERT(!wbnSupporterClaimFinal(WBN_CLAIM_NO_ANSWER));
  UT_ASSERT(!wbnSupporterClaimFinal(WBN_CLAIM_CLAIMED));
  UT_ASSERT(!wbnSupporterClaimFinal(WBN_CLAIM_ALREADY_YOURS));
  UT_ASSERT(!wbnSupporterClaimFinal(WBN_CLAIM_NONE));
  return 0;
}

/* When a signed-in client sends a claim. */
static int claim_wanted(void) {
  WbnSupporterInfo none = { false, 0 };
  WbnSupporterInfo steamHeld = { true, WBN_SUPPORTER_PLATFORM_STEAM };
  WbnSupporterInfo appleHeld = { true, WBN_SUPPORTER_PLATFORM_APPLE };
  const unsigned steam = WBN_SUPPORTER_PLATFORM_STEAM;

  /* Owned here, account holds nothing: claim. */
  UT_ASSERT(wbnSupporterClaimWanted(true, steam, &none, false));
  /* Owned here, account is a supporter through another store: still
   * claim, so this purchase is recorded too. */
  UT_ASSERT(wbnSupporterClaimWanted(true, steam, &appleHeld, false));
  /* Account already lists this store: nothing to send. */
  UT_ASSERT(!wbnSupporterClaimWanted(true, steam, &steamHeld, false));
  /* Not owned here, or no store: nothing to prove. */
  UT_ASSERT(!wbnSupporterClaimWanted(false, steam, &none, false));
  UT_ASSERT(!wbnSupporterClaimWanted(true, 0, &none, false));
  /* A final answer this run stops it. */
  UT_ASSERT(!wbnSupporterClaimWanted(true, steam, &none, true));
  /* No account answer yet reads as holding nothing. */
  UT_ASSERT(wbnSupporterClaimWanted(true, steam, NULL, false));
  return 0;
}

int run_wbn_supporter(void) {
  int rc;
  rc = auth_reply_fields();  if (rc) return rc;
  rc = verify_reply_flag();  if (rc) return rc;
  rc = platform_bits();      if (rc) return rc;
  rc = claim_reply();        if (rc) return rc;
  rc = claim_final();        if (rc) return rc;
  rc = claim_wanted();       if (rc) return rc;
  return 0;
}
