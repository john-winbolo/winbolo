/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          store_stub
 * Filename:      store_stub.c
 * Purpose:
 *   The store for a build that sells through none: owns
 *   nothing, cannot buy, restore or prove anything.
 *********************************************************/

#include "store.h"

StorePlatform storePlatform(void) { return STORE_PLATFORM_NONE; }

void storeUpdate(void) {}

bool storeSupporterOwned(void) { return false; }

bool storeCanBuy(void) { return false; }

const char *storePriceText(void) { return NULL; }

bool storeCanRestore(void) { return false; }

bool storeBeginPurchase(void) { return false; }

bool storeBeginRestore(void) { return false; }

StoreStatus storeStatus(void) { return STORE_STATUS_IDLE; }

StoreOp storeStatusOp(void) { return STORE_OP_NONE; }

void storeClearStatus(void) {}

bool storeRequestProof(void) { return false; }

StoreProofState storePollProof(char *out, size_t outSize) {
  if (out != NULL && outSize > 0) out[0] = '\0';
  return STORE_PROOF_NONE;
}
