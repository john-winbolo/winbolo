/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          store_google
 * Filename:      store_google.c
 * Purpose:
 *   The store on a Google Play build. The Supporter item is a
 *   one-time product that is bought once and kept, handled
 *   with the Play Billing Library in WinBoloBilling.java (the
 *   driver's package); this file builds store.h on that
 *   class's static methods, called through JNI.
 *
 *   Play answers on Java threads at any time, and the Java
 *   side keeps what it learns behind its own lock. So that
 *   what store.h reports changes only between frames, as on
 *   Steam, storeUpdate copies that state into this file once
 *   a frame, and the read functions answer from the copy. A
 *   purchase or restore that is started marks the copy in
 *   progress at once.
 *
 *   The proof WinBolo.net checks is the purchase token.
 *********************************************************/

#include <jni.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "store.h"
#include "../common/wb_log.h"

#define STORE_JAVA_CLASS "com/winbolo/android/WinBoloBilling"

/* How WinBoloBilling.state() packs its answer (its STATE_ constants). Its
 * status and op values are those of StoreStatus and StoreOp. */
#define STORE_STATE_OWNED         0x1
#define STORE_STATE_CAN_BUY       0x2
#define STORE_STATE_STATUS_SHIFT  4
#define STORE_STATE_OP_SHIFT      8
#define STORE_STATE_FIELD_MASK    0xf
#define STORE_STATE_SERIAL_SHIFT  16
#define STORE_STATE_SERIAL_MASK   0x7fff

/* Room for any localised price string. */
#define STORE_GOOGLE_PRICE_MAX 64

static bool      s_bindTried = false;
static jclass    s_class = NULL;          /* global reference */
static jmethodID s_midState = NULL;
static jmethodID s_midPrice = NULL;
static jmethodID s_midToken = NULL;
static jmethodID s_midBeginPurchase = NULL;
static jmethodID s_midBeginRestore = NULL;
static jmethodID s_midClearStatus = NULL;

static bool        s_owned = false;
static bool        s_canBuy = false;
static char        s_price[STORE_GOOGLE_PRICE_MAX];
static int         s_priceSerial = 0;     /* the serial s_price was read at */
static StoreStatus s_status = STORE_STATUS_IDLE;
static StoreOp     s_op = STORE_OP_NONE;

/* The purchase token storeRequestProof read, until storePollProof hands it
 * over. */
static bool s_proofReady = false;
static char s_proof[STORE_PROOF_MAX];

/* Drops a pending Java exception, logging it, and says whether there was one. */
static bool storeGoogleClearException(JNIEnv *env, const char *what) {
  if ((*env)->ExceptionCheck(env)) {
    WB_LOG_WARN(WB_LOG_CAT_PLATFORM, "store JNI: Java exception in %s", what);
    (*env)->ExceptionDescribe(env);
    (*env)->ExceptionClear(env);
    return true;
  }
  return false;
}

/* A static method of the class, with the NoSuchMethodError a failed lookup
 * raises cleared before the next JNI call, which is not allowed with one
 * pending. */
static jmethodID storeGoogleMethod(JNIEnv *env, jclass cls, const char *name,
                                   const char *sig) {
  jmethodID mid = (*env)->GetStaticMethodID(env, cls, name, sig);
  if (mid == NULL) storeGoogleClearException(env, name);
  return mid;
}

/* Resolves the class and its methods and starts the Java side. */
static bool storeGoogleBind(JNIEnv *env) {
  jclass local;
  jmethodID midStart;
  jboolean started;

  if ((*env)->PushLocalFrame(env, 8) < 0) return false;

  /* FindClass sees the app's classes from this thread, which Java created
     (http_jni.c resolves its class the same way). */
  local = (*env)->FindClass(env, STORE_JAVA_CLASS);
  if (local == NULL) {
    (*env)->ExceptionClear(env);
    WB_LOG_ERROR(WB_LOG_CAT_PLATFORM, "store JNI: class %s not found", STORE_JAVA_CLASS);
    (*env)->PopLocalFrame(env, NULL);
    return false;
  }
  midStart = storeGoogleMethod(env, local, "start", "()Z");
  s_midState = storeGoogleMethod(env, local, "state", "()I");
  s_midPrice = storeGoogleMethod(env, local, "price", "()Ljava/lang/String;");
  s_midToken = storeGoogleMethod(env, local, "token", "()Ljava/lang/String;");
  s_midBeginPurchase = storeGoogleMethod(env, local, "beginPurchase", "()Z");
  s_midBeginRestore = storeGoogleMethod(env, local, "beginRestore", "()Z");
  s_midClearStatus = storeGoogleMethod(env, local, "clearStatus", "()V");
  if (midStart == NULL || s_midState == NULL || s_midPrice == NULL ||
      s_midToken == NULL || s_midBeginPurchase == NULL ||
      s_midBeginRestore == NULL || s_midClearStatus == NULL) {
    (*env)->PopLocalFrame(env, NULL);
    return false;
  }
  started = (*env)->CallStaticBooleanMethod(env, local, midStart);
  if (storeGoogleClearException(env, "start") || !started) {
    WB_LOG_WARN(WB_LOG_CAT_PLATFORM, "store: the billing client did not start");
    (*env)->PopLocalFrame(env, NULL);
    return false;
  }
  s_class = (jclass)(*env)->NewGlobalRef(env, local);
  (*env)->PopLocalFrame(env, NULL);
  if (s_class == NULL) return false;
  WB_LOG_INFO(WB_LOG_CAT_PLATFORM, "store: billing client started");
  return true;
}

/* The JNI environment once the class is bound, or NULL when the store
 * cannot be reached. The first call binds; a binding that failed is not
 * tried again, and the store then reports nothing owned and nothing to
 * buy. */
static JNIEnv *storeGoogleEnv(void) {
  JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
  if (env == NULL) return NULL;
  if (!s_bindTried) {
    s_bindTried = true;
    if (!storeGoogleBind(env)) s_class = NULL;
  }
  return (s_class != NULL) ? env : NULL;
}

/* Copies a Java string into out with its NUL. False, leaving out empty,
 * when the string is NULL or does not fit. */
static bool storeGoogleCopyString(JNIEnv *env, jstring text, char *out,
                                  size_t outSize) {
  const char *chars;
  bool ok = false;
  out[0] = '\0';
  if (text == NULL) return false;
  chars = (*env)->GetStringUTFChars(env, text, NULL);
  if (chars == NULL) {
    storeGoogleClearException(env, "GetStringUTFChars");
    return false;
  }
  if (strlen(chars) < outSize) {
    memcpy(out, chars, strlen(chars) + 1);
    ok = true;
  }
  (*env)->ReleaseStringUTFChars(env, text, chars);
  return ok;
}

static StoreStatus storeGoogleStatusFrom(int v) {
  switch (v) {
  case STORE_STATUS_IN_PROGRESS: return STORE_STATUS_IN_PROGRESS;
  case STORE_STATUS_SUCCEEDED:   return STORE_STATUS_SUCCEEDED;
  case STORE_STATUS_FAILED:      return STORE_STATUS_FAILED;
  case STORE_STATUS_CANCELLED:   return STORE_STATUS_CANCELLED;
  default:                       return STORE_STATUS_IDLE;
  }
}

static StoreOp storeGoogleOpFrom(int v) {
  switch (v) {
  case STORE_OP_PURCHASE: return STORE_OP_PURCHASE;
  case STORE_OP_RESTORE:  return STORE_OP_RESTORE;
  default:                return STORE_OP_NONE;
  }
}

StorePlatform storePlatform(void) { return STORE_PLATFORM_GOOGLE; }

void storeUpdate(void) {
  JNIEnv *env = storeGoogleEnv();
  jint state;
  int serial;

  if (env == NULL) return;
  state = (*env)->CallStaticIntMethod(env, s_class, s_midState);
  if (storeGoogleClearException(env, "state")) return;

  s_owned = (state & STORE_STATE_OWNED) != 0;
  s_canBuy = (state & STORE_STATE_CAN_BUY) != 0;
  s_status = storeGoogleStatusFrom((state >> STORE_STATE_STATUS_SHIFT) &
                                   STORE_STATE_FIELD_MASK);
  s_op = storeGoogleOpFrom((state >> STORE_STATE_OP_SHIFT) &
                           STORE_STATE_FIELD_MASK);

  /* The price text is fetched only when the Java side says it changed. */
  serial = (state >> STORE_STATE_SERIAL_SHIFT) & STORE_STATE_SERIAL_MASK;
  if (serial != s_priceSerial) {
    jstring price = (jstring)(*env)->CallStaticObjectMethod(env, s_class, s_midPrice);
    if (!storeGoogleClearException(env, "price")) {
      (void)storeGoogleCopyString(env, price, s_price, sizeof(s_price));
      s_priceSerial = serial;
    }
    if (price != NULL) (*env)->DeleteLocalRef(env, price);
  }
}

bool storeSupporterOwned(void) { return s_owned; }

/* True once Play is connected and the product's details are in. */
bool storeCanBuy(void) { return s_canBuy; }

const char *storePriceText(void) {
  return (s_price[0] != '\0') ? s_price : NULL;
}

/* Play reads a user's purchases back on its own after a reinstall or on a
 * new device, and does not ask for a restore control. storeBeginRestore
 * still works. */
bool storeCanRestore(void) { return false; }

bool storeBeginPurchase(void) {
  JNIEnv *env;
  jboolean begun;
  if (s_status == STORE_STATUS_IN_PROGRESS) return false;
  env = storeGoogleEnv();
  if (env == NULL) return false;
  begun = (*env)->CallStaticBooleanMethod(env, s_class, s_midBeginPurchase);
  if (storeGoogleClearException(env, "beginPurchase") || !begun) return false;
  s_status = STORE_STATUS_IN_PROGRESS;
  s_op = STORE_OP_PURCHASE;
  return true;
}

bool storeBeginRestore(void) {
  JNIEnv *env;
  jboolean begun;
  if (s_status == STORE_STATUS_IN_PROGRESS) return false;
  env = storeGoogleEnv();
  if (env == NULL) return false;
  begun = (*env)->CallStaticBooleanMethod(env, s_class, s_midBeginRestore);
  if (storeGoogleClearException(env, "beginRestore") || !begun) return false;
  s_status = STORE_STATUS_IN_PROGRESS;
  s_op = STORE_OP_RESTORE;
  return true;
}

StoreStatus storeStatus(void) { return s_status; }

StoreOp storeStatusOp(void) { return s_op; }

void storeClearStatus(void) {
  JNIEnv *env;
  if (s_status == STORE_STATUS_IN_PROGRESS) return;
  env = storeGoogleEnv();
  if (env != NULL) {
    (*env)->CallStaticVoidMethod(env, s_class, s_midClearStatus);
    storeGoogleClearException(env, "clearStatus");
  }
  s_status = STORE_STATUS_IDLE;
  s_op = STORE_OP_NONE;
}

/* The token is already in hand on the Java side, so the request is answered
 * here and the next poll finds it ready. */
bool storeRequestProof(void) {
  JNIEnv *env = storeGoogleEnv();
  jstring token;

  s_proofReady = false;
  memset(s_proof, 0, sizeof(s_proof));
  if (env == NULL) return false;

  /* NULL when the item is not owned. */
  token = (jstring)(*env)->CallStaticObjectMethod(env, s_class, s_midToken);
  if (storeGoogleClearException(env, "token") || token == NULL) return false;
  s_proofReady = storeGoogleCopyString(env, token, s_proof, sizeof(s_proof)) &&
                 s_proof[0] != '\0';
  (*env)->DeleteLocalRef(env, token);
  if (!s_proofReady) {
    WB_LOG_WARN(WB_LOG_CAT_PLATFORM,
                "store: the purchase token is empty or longer than %d bytes",
                STORE_PROOF_MAX - 1);
  }
  return s_proofReady;
}

StoreProofState storePollProof(char *out, size_t outSize) {
  StoreProofState answer = STORE_PROOF_NONE;
  if (out != NULL && outSize > 0) out[0] = '\0';
  if (!s_proofReady) return STORE_PROOF_NONE;
  if (out != NULL && strlen(s_proof) < outSize) {
    memcpy(out, s_proof, strlen(s_proof) + 1);
    answer = STORE_PROOF_READY;
  }
  /* The request is finished either way, and the token leaves this file. */
  s_proofReady = false;
  memset(s_proof, 0, sizeof(s_proof));
  return answer;
}
