/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * playerClientFlagsMerge: the clientFlags the server gives a connection.
 * A player WinBolo.net verified is gold only on WinBolo.net's answer and its
 * own Supporter hint is ignored; an unverified player is gold on its hint.
 * PLAYER_FLAG_STEAM_BUILD is the hint either way, and no hint can set a
 * server-only bit.
 */

#include <stdbool.h>
#include <stdint.h>

#include "global.h"
#include "player_flags.h"
#include "transport_udp.h"   /* playerClientFlagsMerge */
#include "test_harness.h"

static int unverified_uses_hint(void) {
  uint8_t f;

  f = playerClientFlagsMerge(PLAYER_FLAG_SUPPORTER, false, false, false);
  UT_ASSERT_MSG(f == PLAYER_FLAG_SUPPORTER, "flags 0x%02x", f);

  f = playerClientFlagsMerge(0, false, false, false);
  UT_ASSERT_MSG(f == 0, "flags 0x%02x", f);

  /* WinBolo.net's bits count for nothing without verification. */
  f = playerClientFlagsMerge(0, false, true, true);
  UT_ASSERT_MSG(f == 0, "flags 0x%02x", f);
  f = playerClientFlagsMerge(PLAYER_FLAG_SUPPORTER | PLAYER_FLAG_STEAM_BUILD,
                             false, true, false);
  UT_ASSERT_MSG(f == (PLAYER_FLAG_SUPPORTER | PLAYER_FLAG_STEAM_BUILD),
                "flags 0x%02x", f);
  return 0;
}

static int verified_uses_wbn_only(void) {
  uint8_t f;

  /* Hint says supporter, WinBolo.net says not: not gold. */
  f = playerClientFlagsMerge(PLAYER_FLAG_SUPPORTER, true, false, false);
  UT_ASSERT_MSG(f == PLAYER_FLAG_WBN_VERIFIED, "flags 0x%02x", f);

  /* No hint, WinBolo.net says supporter (bought on another device): gold. */
  f = playerClientFlagsMerge(0, true, false, true);
  UT_ASSERT_MSG(f == (PLAYER_FLAG_WBN_VERIFIED | PLAYER_FLAG_SUPPORTER),
                "flags 0x%02x", f);

  /* Both agree. */
  f = playerClientFlagsMerge(PLAYER_FLAG_SUPPORTER, true, false, true);
  UT_ASSERT_MSG(f == (PLAYER_FLAG_WBN_VERIFIED | PLAYER_FLAG_SUPPORTER),
                "flags 0x%02x", f);

  /* Steam-linked and the Steam build hint ride alongside. */
  f = playerClientFlagsMerge(PLAYER_FLAG_SUPPORTER | PLAYER_FLAG_STEAM_BUILD,
                             true, true, false);
  UT_ASSERT_MSG(f == (PLAYER_FLAG_WBN_VERIFIED | PLAYER_FLAG_WBN_STEAM_LINKED |
                      PLAYER_FLAG_STEAM_BUILD), "flags 0x%02x", f);
  return 0;
}

static int hint_cannot_set_server_bits(void) {
  uint8_t f;

  f = playerClientFlagsMerge(0xFF, false, false, false);
  UT_ASSERT_MSG(f == PLAYER_CLIENT_HINT_MASK, "flags 0x%02x", f);

  f = playerClientFlagsMerge(0xFF, true, false, false);
  UT_ASSERT_MSG(f == (PLAYER_FLAG_WBN_VERIFIED | PLAYER_FLAG_STEAM_BUILD),
                "flags 0x%02x", f);
  return 0;
}

int run_player_client_flags_merge(void) {
  int rc;
  rc = unverified_uses_hint();         if (rc) return rc;
  rc = verified_uses_wbn_only();       if (rc) return rc;
  rc = hint_cannot_set_server_bits();  if (rc) return rc;
  return 0;
}
