/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          store
 * Filename:      store.h
 * Purpose:
 *   The store this build sells the Supporter item through:
 *   Steam on a Steam build, the App Store on iOS, Google Play
 *   on Android, or none. One implementation is linked into
 *   each client binary (store_steam.c, store_apple.c,
 *   store_google.c, store_stub.c);
 *   the server and the bolo core never link any of them.
 *
 *   Every store answers asynchronously on some platform, so
 *   nothing here waits on one: a purchase, restore or proof
 *   request is started, and its outcome is read by polling.
 *   storeUpdate moves that work along and is called once a
 *   frame. All functions are for the main thread.
 *********************************************************/

#ifndef WINBOLO_STORE_H
#define WINBOLO_STORE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The store a build sells through. */
typedef enum {
  STORE_PLATFORM_NONE = 0,
  STORE_PLATFORM_STEAM,
  STORE_PLATFORM_APPLE,
  STORE_PLATFORM_GOOGLE
} StorePlatform;

/* Where the last purchase or restore stands. A finished outcome stays
 * until storeClearStatus or the next storeBeginPurchase / storeBeginRestore. */
typedef enum {
  STORE_STATUS_IDLE = 0,     /* nothing started, or cleared */
  STORE_STATUS_IN_PROGRESS,
  STORE_STATUS_SUCCEEDED,    /* the Supporter item is now owned */
  STORE_STATUS_FAILED,
  STORE_STATUS_CANCELLED     /* the player backed out */
} StoreStatus;

/* Which operation storeStatus describes. */
typedef enum {
  STORE_OP_NONE = 0,
  STORE_OP_PURCHASE,
  STORE_OP_RESTORE
} StoreOp;

/* Where a proof request stands. */
typedef enum {
  STORE_PROOF_NONE = 0,  /* not requested, or the store could not give one */
  STORE_PROOF_PENDING,   /* requested; poll again */
  STORE_PROOF_READY      /* written to the caller's buffer */
} StoreProofState;

/* A buffer this size holds any store's proof string and its NUL. */
#define STORE_PROOF_MAX 16384

/* The name WinBolo.net uses for a store: "steam", "apple", "google", or
 * NULL for STORE_PLATFORM_NONE. */
static inline const char *storePlatformName(StorePlatform p) {
  switch (p) {
  case STORE_PLATFORM_STEAM:  return "steam";
  case STORE_PLATFORM_APPLE:  return "apple";
  case STORE_PLATFORM_GOOGLE: return "google";
  case STORE_PLATFORM_NONE:   break;
  }
  return NULL;
}

/* The store this build sells through. */
StorePlatform storePlatform(void);

/* Moves started work along and picks up answers the store delivered since
 * the last call. Call once a frame. */
void storeUpdate(void);

/* Whether the store says this device's user owns the Supporter item right
 * now. Cheap enough to call every frame; on stores that answer
 * asynchronously this is the last answer storeUpdate picked up. */
bool storeSupporterOwned(void);

/* Whether storeBeginPurchase can do anything on this build and device. */
bool storeCanBuy(void);

/* The store's own price for the Supporter item, formatted for the player's
 * region and currency, or NULL when the store has not given one (and
 * always on stores that show the price on their own page). The string
 * stays valid until the next store call. */
const char *storePriceText(void);

/* Whether the player has to be offered a way to restore purchases: true on
 * stores whose ownership is not read back on its own after a reinstall or
 * on a new device. */
bool storeCanRestore(void);

/* Starts buying the Supporter item. Returns false, with nothing started,
 * when buying is not available or an operation is already in progress;
 * otherwise storeStatus reports STORE_STATUS_IN_PROGRESS until it ends. */
bool storeBeginPurchase(void);

/* Starts asking the store again which items this user owns, as after a
 * reinstall. Returns false, with nothing started, when this build has no
 * store or an operation is already in progress. On success storeStatus
 * ends STORE_STATUS_SUCCEEDED if the Supporter item is owned and
 * STORE_STATUS_FAILED if it is not. */
bool storeBeginRestore(void);

/* The state of the last purchase or restore, and which one it was. */
StoreStatus storeStatus(void);
StoreOp storeStatusOp(void);

/* Back to STORE_STATUS_IDLE once a finished outcome has been shown. Does
 * nothing while an operation is in progress. */
void storeClearStatus(void);

/* Starts getting the proof of ownership WinBolo.net checks a claim
 * against. Returns false when there is nothing to prove (no store, or the
 * item is not owned). A new request replaces any earlier one. */
bool storeRequestProof(void);

/* The state of the last proof request. On STORE_PROOF_READY the proof is
 * copied into out (outSize >= STORE_PROOF_MAX is always enough) and the
 * request is finished: the next poll answers STORE_PROOF_NONE. A proof
 * that does not fit answers STORE_PROOF_NONE. */
StoreProofState storePollProof(char *out, size_t outSize);

#ifdef __cplusplus
}
#endif

#endif /* WINBOLO_STORE_H */
