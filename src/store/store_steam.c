/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          store_steam
 * Filename:      store_steam.c
 * Purpose:
 *   The store on a Steam build. The Supporter item is a DLC:
 *   owning it is a Steam licence check, buying it opens the
 *   overlay on the DLC's store page, restoring re-reads the
 *   licence, and the proof WinBolo.net checks is a Steam auth
 *   session ticket in hex, the form auth/steam sends.
 *
 *   Everything goes through steam_wrapper.h, so this file
 *   needs no Steamworks headers.
 *********************************************************/

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "store.h"
#include "../steam/steam_wrapper.h"

/* Supporter DLC AppID on Steam (the base game is 4672140). A licence check
 * (BIsSubscribedApp) rather than an install check, since the DLC ships no
 * depot content — owners would otherwise read as "not installed". */
#define SUPPORTER_DLC_APPID 4708600u

/* How long a purchase waits for the overlay to open before it counts as
 * failed, and how long after the overlay closes it keeps watching the
 * licence before it counts as cancelled: Steam can take a moment to report
 * a licence it has just granted. */
#define STORE_STEAM_OVERLAY_OPEN_MS 5000u
#define STORE_STEAM_LICENCE_WAIT_MS 5000u

static StoreStatus s_status = STORE_STATUS_IDLE;
static StoreOp     s_op = STORE_OP_NONE;
static bool        s_overlaySeen = false;
static Uint64      s_waitStartMs = 0;

static bool        s_proofReady = false;
static char        s_proof[STORE_PROOF_MAX];

StorePlatform storePlatform(void) { return STORE_PLATFORM_STEAM; }

bool storeSupporterOwned(void) {
  return steam_owns_dlc(SUPPORTER_DLC_APPID);
}

void storeUpdate(void) {
  Uint64 now;
  if (s_status != STORE_STATUS_IN_PROGRESS || s_op != STORE_OP_PURCHASE) {
    return;
  }
  if (storeSupporterOwned()) {
    s_status = STORE_STATUS_SUCCEEDED;
    return;
  }
  now = SDL_GetTicks();
  if (steam_overlay_is_active()) {
    s_overlaySeen = true;
    s_waitStartMs = now;  /* the licence wait counts from the close */
    return;
  }
  if (!s_overlaySeen) {
    if (now - s_waitStartMs >= STORE_STEAM_OVERLAY_OPEN_MS) {
      s_status = STORE_STATUS_FAILED;
    }
    return;
  }
  if (now - s_waitStartMs >= STORE_STEAM_LICENCE_WAIT_MS) {
    s_status = STORE_STATUS_CANCELLED;
  }
}

bool storeCanBuy(void) {
  /* steam_get_steam_id is 0 when Steam is not running. */
  return steam_get_steam_id() != 0 && !storeSupporterOwned();
}

/* The price is shown on the DLC's store page, which is all a purchase
 * opens. */
const char *storePriceText(void) { return NULL; }

/* Steam re-reads the licence list itself at sign-in. */
bool storeCanRestore(void) { return false; }

bool storeBeginPurchase(void) {
  if (s_status == STORE_STATUS_IN_PROGRESS || !storeCanBuy()) return false;
  if (!steam_open_store_page(SUPPORTER_DLC_APPID)) return false;
  s_op = STORE_OP_PURCHASE;
  s_status = STORE_STATUS_IN_PROGRESS;
  s_overlaySeen = false;
  s_waitStartMs = SDL_GetTicks();
  return true;
}

bool storeBeginRestore(void) {
  if (s_status == STORE_STATUS_IN_PROGRESS) return false;
  if (steam_get_steam_id() == 0) return false;
  /* Steam keeps the licence list current itself, so a restore is a fresh
   * read of it and ends at once. */
  s_op = STORE_OP_RESTORE;
  s_status = storeSupporterOwned() ? STORE_STATUS_SUCCEEDED
                                   : STORE_STATUS_FAILED;
  return true;
}

StoreStatus storeStatus(void) { return s_status; }

StoreOp storeStatusOp(void) { return s_op; }

void storeClearStatus(void) {
  if (s_status == STORE_STATUS_IN_PROGRESS) return;
  s_status = STORE_STATUS_IDLE;
  s_op = STORE_OP_NONE;
}

bool storeRequestProof(void) {
  uint8_t ticket[1024];
  uint32_t len = 0;
  uint32_t i;

  s_proofReady = false;
  s_proof[0] = '\0';
  if (!storeSupporterOwned()) return false;
  /* Steam hands the ticket over at once. Each call replaces the ticket
   * the wrapper holds, as a sign-in's does. */
  if (!steam_get_auth_ticket(ticket, sizeof(ticket), &len) || len == 0) {
    return false;
  }
  if ((size_t)len * 2 + 1 > sizeof(s_proof)) return false;
  for (i = 0; i < len; i++) {
    snprintf(s_proof + i * 2, 3, "%02x", ticket[i]);
  }
  s_proof[len * 2] = '\0';
  s_proofReady = true;
  return true;
}

StoreProofState storePollProof(char *out, size_t outSize) {
  size_t need;
  if (out != NULL && outSize > 0) out[0] = '\0';
  if (!s_proofReady) return STORE_PROOF_NONE;
  s_proofReady = false;
  need = strlen(s_proof) + 1;
  if (out == NULL || outSize < need) return STORE_PROOF_NONE;
  memcpy(out, s_proof, need);
  return STORE_PROOF_READY;
}
