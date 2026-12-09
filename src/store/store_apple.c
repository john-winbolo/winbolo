/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          store_apple
 * Filename:      store_apple.c
 * Purpose:
 *   The store on an App Store build. The Supporter item is a
 *   non-consumable in-app purchase, handled with StoreKit 2 in
 *   src/gui/ios/ios_store.swift; this file builds store.h on
 *   the winbolo_store_* functions that file exports.
 *
 *   StoreKit answers on its own threads at any time. So that
 *   what store.h reports changes only between frames, as on
 *   Steam, storeUpdate copies the Swift side's state into this
 *   file once a frame, and the read functions answer from that
 *   copy. A purchase or restore that is started marks the copy
 *   in progress at once.
 *
 *   The proof WinBolo.net checks is the verified transaction's
 *   signed JWS.
 *********************************************************/

#include <stdint.h>

#include "store.h"

/* The StoreKit side, in src/gui/ios/ios_store.swift. Its status, op and
 * proof values are those of StoreStatus, StoreOp and StoreProofState. */
extern void winbolo_store_start(void);
extern void winbolo_store_update(void);
extern bool winbolo_store_owned(void);
extern bool winbolo_store_can_buy(void);
extern bool winbolo_store_copy_price(char *out, int32_t size);
extern bool winbolo_store_begin_purchase(void);
extern bool winbolo_store_begin_restore(void);
extern int32_t winbolo_store_status(void);
extern int32_t winbolo_store_status_op(void);
extern void winbolo_store_clear_status(void);
extern bool winbolo_store_request_proof(void);
extern int32_t winbolo_store_poll_proof(char *out, int32_t size);

/* Room for any localised price string. */
#define STORE_APPLE_PRICE_MAX 64

static bool        s_owned = false;
static bool        s_canBuy = false;
static bool        s_havePrice = false;
static char        s_price[STORE_APPLE_PRICE_MAX];
static StoreStatus s_status = STORE_STATUS_IDLE;
static StoreOp     s_op = STORE_OP_NONE;

static StoreStatus storeAppleStatusFrom(int32_t v) {
  switch (v) {
  case STORE_STATUS_IN_PROGRESS: return STORE_STATUS_IN_PROGRESS;
  case STORE_STATUS_SUCCEEDED:   return STORE_STATUS_SUCCEEDED;
  case STORE_STATUS_FAILED:      return STORE_STATUS_FAILED;
  case STORE_STATUS_CANCELLED:   return STORE_STATUS_CANCELLED;
  default:                       return STORE_STATUS_IDLE;
  }
}

static StoreOp storeAppleOpFrom(int32_t v) {
  switch (v) {
  case STORE_OP_PURCHASE: return STORE_OP_PURCHASE;
  case STORE_OP_RESTORE:  return STORE_OP_RESTORE;
  default:                return STORE_OP_NONE;
  }
}

StorePlatform storePlatform(void) { return STORE_PLATFORM_APPLE; }

void storeUpdate(void) {
  /* winbolo_ios.m starts the store at launch; this covers a build that
   * does not. Only the first start does anything. */
  winbolo_store_start();
  winbolo_store_update();
  s_owned = winbolo_store_owned();
  s_canBuy = winbolo_store_can_buy();
  s_havePrice = winbolo_store_copy_price(s_price, (int32_t)sizeof(s_price));
  s_status = storeAppleStatusFrom(winbolo_store_status());
  s_op = storeAppleOpFrom(winbolo_store_status_op());
}

bool storeSupporterOwned(void) { return s_owned; }

bool storeCanBuy(void) { return s_canBuy; }

const char *storePriceText(void) {
  return (s_havePrice && s_price[0] != '\0') ? s_price : NULL;
}

/* The App Store requires an app that sells a non-consumable to offer a
 * restore. */
bool storeCanRestore(void) { return true; }

bool storeBeginPurchase(void) {
  if (s_status == STORE_STATUS_IN_PROGRESS) return false;
  if (!winbolo_store_begin_purchase()) return false;
  s_status = STORE_STATUS_IN_PROGRESS;
  s_op = STORE_OP_PURCHASE;
  return true;
}

bool storeBeginRestore(void) {
  if (s_status == STORE_STATUS_IN_PROGRESS) return false;
  if (!winbolo_store_begin_restore()) return false;
  s_status = STORE_STATUS_IN_PROGRESS;
  s_op = STORE_OP_RESTORE;
  return true;
}

StoreStatus storeStatus(void) { return s_status; }

StoreOp storeStatusOp(void) { return s_op; }

void storeClearStatus(void) {
  if (s_status == STORE_STATUS_IN_PROGRESS) return;
  winbolo_store_clear_status();
  s_status = STORE_STATUS_IDLE;
  s_op = STORE_OP_NONE;
}

bool storeRequestProof(void) {
  return winbolo_store_request_proof();
}

StoreProofState storePollProof(char *out, size_t outSize) {
  int32_t size;
  if (out == NULL || outSize == 0) {
    char discard[1];
    (void)winbolo_store_poll_proof(discard, 0);
    return STORE_PROOF_NONE;
  }
  size = outSize > (size_t)INT32_MAX ? INT32_MAX : (int32_t)outSize;
  switch (winbolo_store_poll_proof(out, size)) {
  case STORE_PROOF_PENDING: return STORE_PROOF_PENDING;
  case STORE_PROOF_READY:   return STORE_PROOF_READY;
  default:                  return STORE_PROOF_NONE;
  }
}
