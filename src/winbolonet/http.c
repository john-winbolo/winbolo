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
*Name:          http
*Filename:      http.c
*Author:        John Morrison
*Creation Date: 16/9/01
*Last Modified: 30/3/26
*Purpose:
*  Responsible for HTTP/HTTPS communication with the
*  WinBolo.net JSON REST API via libcurl.
*
*  INI [WINBOLO.NET] Host= accepts:
*    wbn.winbolo.net          -> https://wbn.winbolo.net  (default)
*    http://wbn.winbolo.net   -> http://wbn.winbolo.net
*    https://wbn.winbolo.net  -> https://wbn.winbolo.net
*********************************************************/

/* This file embeds the WBN Ed25519 signing key (via wbn_signing_key.h) and
 * depends on libcurl. It must NEVER be compiled into the WASM/browser build —
 * that build replaces all of winbolonet/*.c with the no-op winbolonet_wasm.c
 * stub. If this fires, someone added http.c back to the WASM source list and
 * would otherwise ship the private signing key to every browser client. */
#ifdef __EMSCRIPTEN__
#error "http.c (embeds WBN_SIGNING_KEY) must never be compiled for the WASM build"
#endif

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <curl/curl.h>
#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>
#include <SDL3/SDL_timer.h>
#include "tweetnacl.h"
#include "cJSON.h"
#include "wbn_signing_key.h"

/* TweetNaCl requires randombytes() for key generation functions.
   We only use crypto_sign() (deterministic), but the linker needs the symbol. */
void randombytes(unsigned char *buf, unsigned long long len) {
  (void)buf; (void)len;
}

#include "global.h"
#include "http.h"
#include "../common/wb_log.h"
#include "../common/prefs.h"
#include "winbolonet_core.h"
#include "wbn_bearer.h"

static bool httpStarted = false;
static char wbnHostString[FILENAME_MAX]; /* hostname only, no scheme */
static char wbnBaseUrl[FILENAME_MAX];    /* full base URL, e.g. https://wbn.winbolo.net */
static char altIpAddress[FILENAME_MAX];
static char wbnHostOverride[FILENAME_MAX]; /* command-line override for WBN host */

/* What httpCreate read, for httpGetHostSettings: whether the override was
 * used, the Host value it used, and [WINBOLO.NET] Host4 / Host6. */
static bool wbnHostWasOverridden = false;
static char wbnHostUsed[FILENAME_MAX];
static char wbnHost4[FILENAME_MAX];
static char wbnHost6[FILENAME_MAX];

/* Per-call override for the log-upload total timeout, in seconds. 0 selects
 * the default. Lets a caller that must not block for long (e.g. shutting a
 * hosted game down) cap the upload without changing it for everyone else. */
static long s_logUploadTimeoutOverride = 0;

/* httpSetDeadline: the SDL_GetTicks value every request has to be over by,
 * or 0 for none. Under the spinlock because the worker thread reads it while
 * another thread sets it. */
static SDL_SpinLock s_deadlineLock = 0;
static Uint64       s_deadlineMs   = 0;

/* A request's total limit in milliseconds, cut to the time left before the
 * deadline. Past it the limit is 1 ms, the shortest curl takes (0 would mean
 * none), so the request fails at once. */
static long httpDeadlineCapMs(long ms) {
  Uint64 deadline;
  SDL_LockSpinlock(&s_deadlineLock);
  deadline = s_deadlineMs;
  SDL_UnlockSpinlock(&s_deadlineLock);
  if (deadline == 0) {
    return ms;
  }
  Uint64 now = SDL_GetTicks();
  if (now >= deadline) {
    return 1L;
  }
  if ((Uint64)ms > deadline - now) {
    return (long)(deadline - now);
  }
  return ms;
}

/* The WinBolo.net worker thread's own easy handle, kept between posts so a
 * queued post costs one round trip rather than a TCP connect plus a TLS
 * handshake. curl_easy_reset does not discard live connections, the TLS
 * session cache or the DNS cache, so resetting it per request keeps the
 * pool.
 *
 * s_workerCurlThread records the thread that created it. An easy handle
 * must not be used by two threads, and the GUI-thread client callers reach
 * wbn_api_post_impl too, so the comparison there is what keeps them on
 * their own per-call handles. */
static CURL        *s_workerCurl = NULL;
static SDL_ThreadID s_workerCurlThread = 0;

/* A post or an upload slower than these leaves one line in the log. The
 * thread is in the line on purpose: these calls belong on the WinBolo.net
 * worker, and one that ran on the server tick thread stalls the tick for
 * every connected client for as long as it takes.
 *
 * There are two values because only a call off the worker does harm by
 * being slow. Off the worker the limit stays at 100 ms, so a blocking call
 * on the tick thread or the GUI thread is reported even when the only cause
 * is network latency. On the worker a slow call stalls nothing, and network
 * latency alone exceeds 100 ms for a server far from wbn.winbolo.net: from
 * Australia one round trip is about 200 ms, a post on a reused connection
 * takes about 200-250 ms and one on a fresh connection (TCP + TLS +
 * request) about 500-650 ms, with up to about 950 ms seen. 1000 ms is above
 * all of those, so the worker line only appears when something else is
 * wrong, such as a slow backend query, a retry or a DNS stall. */
#define WBN_SLOW_CALL_WARN_MS_OFF_WORKER 100u
#define WBN_SLOW_CALL_WARN_MS_ON_WORKER  1000u

/* Report a curl_easy_perform that ran long. startMs is SDL_GetTicks taken
 * immediately before the perform. */
static void wbnLogSlowCall(const char *what, Uint64 startMs) {
  Uint64 elapsedMs = SDL_GetTicks() - startMs;
  SDL_ThreadID self = SDL_GetCurrentThreadID();
  bool onWorker = (s_workerCurlThread != 0 && self == s_workerCurlThread);
  Uint64 warnMs = onWorker ? WBN_SLOW_CALL_WARN_MS_ON_WORKER
                           : WBN_SLOW_CALL_WARN_MS_OFF_WORKER;
  if (elapsedMs > warnMs) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "slow WBN call [%s]: %llu ms on thread %llu%s",
                what,
                (unsigned long long)elapsedMs,
                (unsigned long long)self,
                onWorker ? " (wbn worker)" : "");
  }
}

/* Writes the base URL (scheme + hostname, no trailing slash) for a host value
 * in any of the three accepted formats into out. Shared by buildBaseUrl and
 * httpApiUrlForHost, so a per-request host is read by the same rules as the
 * configured one. */
static void baseUrlFromValue(const char *value, char *out, size_t outLen) {
  if (strncmp(value, "https://", 8) == 0 || strncmp(value, "http://", 7) == 0) {
    snprintf(out, outLen, "%s", value);
  } else {
    /* No scheme — default to HTTPS */
    snprintf(out, outLen, "https://%s", value);
  }

  /* Strip trailing slash from base URL */
  size_t len = strlen(out);
  if (len > 0 && out[len - 1] == '/') {
    out[len - 1] = '\0';
  }
}

/*********************************************************
*NAME:          buildBaseUrl
*PURPOSE:
* Parses the INI host value into wbnHostString (bare hostname)
* and wbnBaseUrl (scheme + hostname, no trailing slash).
*
* Accepted INI formats:
*   wbn.winbolo.net           -> https://wbn.winbolo.net
*   http://wbn.winbolo.net    -> http://wbn.winbolo.net
*   https://wbn.winbolo.net   -> https://wbn.winbolo.net
*********************************************************/
static void buildBaseUrl(const char *iniValue) {
  const char *host;

  if (strncmp(iniValue, "https://", 8) == 0) {
    host = iniValue + 8;
  } else if (strncmp(iniValue, "http://", 7) == 0) {
    host = iniValue + 7;
  } else {
    host = iniValue;
  }
  baseUrlFromValue(iniValue, wbnBaseUrl, sizeof(wbnBaseUrl));

  /* Store bare hostname (stop at any path separator) */
  snprintf(wbnHostString, sizeof(wbnHostString), "%s", host);
  char *slash = strchr(wbnHostString, '/');
  if (slash) *slash = '\0';
}

/*********************************************************
*NAME:          writeCallback
*PURPOSE:
* libcurl write callback for fixed-size buffers (used by
* httpSendLogFile). Appends received data, never exceeding
* the buffer capacity.
*********************************************************/
typedef struct {
  BYTE *buf;
  int   pos;
  int   maxSize;
} WriteCtx;

static size_t writeCallback(char *ptr, size_t size, size_t nmemb, void *userdata) {
  WriteCtx *ctx = (WriteCtx *)userdata;
  size_t incoming = size * nmemb;
  size_t space    = (size_t)(ctx->maxSize - ctx->pos);
  size_t toCopy   = incoming < space ? incoming : space;
  if (toCopy > 0) {
    memcpy(ctx->buf + ctx->pos, ptr, toCopy);
    ctx->pos += (int)toCopy;
  }
  return incoming;
}

/*********************************************************
*NAME:          DynBuf / dynWriteCallback
*PURPOSE:
* Dynamic growing buffer and libcurl write callback for
* JSON API responses.
*********************************************************/
typedef struct {
  char  *data;
  size_t size;
  size_t capacity;
  /* Bytes this buffer will accept before it stops the transfer, or 0 for no
   * ceiling. A response grows this buffer as it arrives and the far end
   * decides how much arrives, so any caller reading something with a known
   * largest legitimate size should say so. */
  size_t limit;
} DynBuf;

static void dynBufInit(DynBuf *buf) {
  buf->capacity = 1024;
  buf->size = 0;
  buf->limit = 0;
  buf->data = malloc(buf->capacity);
  if (buf->data) {
    buf->data[0] = '\0';
  }
}

static size_t dynWriteCallback(char *ptr, size_t size, size_t nmemb, void *userdata) {
  DynBuf *buf = (DynBuf *)userdata;
  size_t incoming = size * nmemb;
  size_t needed = buf->size + incoming + 1;
  /* Short of what curl handed us, which fails the transfer with
   * CURLE_WRITE_ERROR. Refusing here rather than checking the total at the end
   * is the point: an endpoint that means to exhaust this client's memory never
   * finishes, so a size checked afterwards is a size never reached. */
  if (buf->limit != 0 && buf->size + incoming > buf->limit) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "response exceeds its %zu byte ceiling — transfer stopped",
                buf->limit);
    return 0;
  }
  if (needed > buf->capacity) {
    size_t newcap = buf->capacity * 2;
    if (newcap < needed) newcap = needed;
    char *tmp = realloc(buf->data, newcap);
    if (!tmp) return 0;
    buf->data = tmp;
    buf->capacity = newcap;
  }
  memcpy(buf->data + buf->size, ptr, incoming);
  buf->size += incoming;
  buf->data[buf->size] = '\0';
  return incoming;
}

/*********************************************************
*NAME:          wbnLogKeyIsSensitive / wbnLogRedactNode /
*               wbnLogRedactJson / wbnLogRedactedJsonDebug
*PURPOSE:
* Credential-safe debug logging of JSON request/response
* bodies. Any object member whose key names a secret
* (token, *_key, password, player_a/player_b, bearer, ...)
* has its value replaced with "***" before the body is
* logged. Non-JSON input is never echoed — only its length
* is logged, since an error body could itself carry a token.
*
* The whole redaction path is compiled out unless DEBUG
* logging is enabled, so there is no parse cost in release.
*********************************************************/
static bool wbnLogKeyIsSensitive(const char *name) {
  char   low[64];
  size_t i;
  if (name == NULL) return false;
  for (i = 0; name[i] != '\0' && i < sizeof(low) - 1; i++) {
    low[i] = (char)tolower((unsigned char)name[i]);
  }
  low[i] = '\0';
  if (strstr(low, "token"))  return true;
  if (strstr(low, "key"))    return true;
  if (strstr(low, "pass"))   return true;
  if (strstr(low, "secret")) return true;
  if (strstr(low, "auth"))   return true;
  if (strstr(low, "bearer")) return true;
  /* WBN per-player credentials are carried as player_a / player_b */
  if (strcmp(low, "player_a") == 0 || strcmp(low, "player_b") == 0) return true;
  return false;
}

static void wbnLogRedactNode(cJSON *node) {
  cJSON *child = node->child;
  while (child != NULL) {
    cJSON *next = child->next;
    if (child->string != NULL && wbnLogKeyIsSensitive(child->string)) {
      cJSON *repl = cJSON_CreateString("***");
      if (repl != NULL) {
        cJSON_ReplaceItemViaPointer(node, child, repl);
      }
    } else if (cJSON_IsObject(child) || cJSON_IsArray(child)) {
      wbnLogRedactNode(child);
    }
    child = next;
  }
}

/* Returns a malloc'd, credential-redacted copy of json (caller frees),
   or NULL on allocation failure / NULL input. */
static char *wbnLogRedactJson(const char *json) {
  cJSON *root;
  char  *out;
  if (json == NULL) return NULL;
  root = cJSON_Parse(json);
  if (root == NULL) {
    /* Not parseable as JSON: never echo raw bytes (an error body could
     * carry a token). Report length only. */
    out = malloc(48);
    if (out != NULL) {
      snprintf(out, 48, "(%lu bytes, non-JSON)", (unsigned long)strlen(json));
    }
    return out;
  }
  wbnLogRedactNode(root);
  out = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return out;
}

static void wbnLogRedactedJsonDebug(int cat, const char *prefix, const char *json) {
#if WB_LOG_LEVEL <= WB_LOG_LEVEL_DEBUG
  char *redacted = wbnLogRedactJson(json);
  WB_LOG_DEBUG(cat, "%s%s", prefix, redacted ? redacted : "(null)");
  free(redacted);
#else
  (void)cat; (void)prefix; (void)json;
#endif
}

/* One lock for everything below that more than one thread reaches:
 * httpStarted, the host strings, and when libcurl's global state is set up
 * and torn down. The game finder's map preview workers, the server list
 * fetch, the cloud-prefs sync and the WinBolo.net worker thread all call in
 * here while the GUI thread starts and stops the module around a login
 * check, a game and the map browser.
 *
 * The rule the lock keeps: libcurl's global state is up while the module is
 * started OR any thread is using libcurl (s_curlUsers), and it is torn down
 * only when both are over. curl_global_cleanup must not run while another
 * thread is inside a transfer, so an httpDestroy that arrives during one
 * marks the module stopped and leaves the teardown to the last user out.
 * The lock is never held across a transfer.
 *
 * The mutex is made on first use; the spinlock only covers making it. */
static SDL_SpinLock s_httpLockMake = 0;
static SDL_Mutex   *s_httpLock = NULL;
static bool         s_curlUp = false;      /* curl_global_init is in effect */
static int          s_curlUsers = 0;       /* transfers in flight + the worker's kept handle */
static bool         s_hostWrittenBack = false;

static void httpLock(void) {
  SDL_LockSpinlock(&s_httpLockMake);
  if (s_httpLock == NULL) {
    s_httpLock = SDL_CreateMutex();
  }
  SDL_UnlockSpinlock(&s_httpLockMake);
  SDL_LockMutex(s_httpLock);
}

static void httpUnlock(void) {
  SDL_UnlockMutex(s_httpLock);
}

/* Sets up libcurl's global state if it is not up. Lock held. */
static bool httpCurlUpLocked(void) {
  CURLcode res;
  if (s_curlUp) {
    return true;
  }
  res = curl_global_init(CURL_GLOBAL_ALL);
  if (res != CURLE_OK) {
    WB_CONSOLE_WARN(WB_LOG_CAT_NET, "WinBolo.net: curl_global_init failed: %s",
                    curl_easy_strerror(res));
    return false;
  }
  s_curlUp = true;
  return true;
}

/* Tears libcurl's global state down once the module is stopped and no
 * thread is using libcurl. Lock held. */
static void httpCurlDownIfIdleLocked(void) {
  if (s_curlUp && !httpStarted && s_curlUsers == 0) {
    curl_global_cleanup();
    s_curlUp = false;
  }
}

/*********************************************************
*NAME:          httpSetHostOverride
*PURPOSE:
* Sets a command-line override for the WBN host. When set,
* httpCreate() will use this value instead of reading from
* the preferences file.
*
*ARGUMENTS:
* host - Host value (bare hostname defaults to https://,
*        or include http:// or https:// scheme)
*********************************************************/
void httpSetHostOverride(const char *host) {
  httpLock();
  strncpy(wbnHostOverride, host, FILENAME_MAX - 1);
  wbnHostOverride[FILENAME_MAX - 1] = '\0';
  httpUnlock();
}

/*********************************************************
*NAME:          httpCreate
*PURPOSE:
* Initialises the http module and libcurl global state.
* Uses the command-line override if set, otherwise reads
* [WINBOLO.NET] Host from the INI file. Off the main
* thread the host an earlier start read is used again.
* Returns success.
*********************************************************/
/* The body of httpCreate, lock held. onDemand is true for a start that may be
 * on any thread: a request that found the module stopped, or httpCreate
 * called off the main thread, as the sign-in calls do from a worker. Such a
 * start reuses the host an earlier start worked out, so it reads the
 * preferences (which have no lock of their own) only when no start has run
 * yet in this process. */
static bool httpCreateLocked(bool onDemand) {
  char iniValue[FILENAME_MAX];
  bool readPrefs = !onDemand || wbnBaseUrl[0] == '\0';

  if (wbnHostOverride[0] != '\0') {
    /* Use command-line override */
    strncpy(iniValue, wbnHostOverride, sizeof(iniValue) - 1);
    iniValue[sizeof(iniValue) - 1] = '\0';
    buildBaseUrl(iniValue);
    snprintf(wbnHostUsed, sizeof(wbnHostUsed), "%s", iniValue);
    wbnHostWasOverridden = true;
  } else if (readPrefs) {
    /* Read from preferences */
    iniValue[0] = '\0';
    prefsGetString("WINBOLO.NET", "Host", WBN_DEFAULT_HOST,
                   iniValue, (unsigned int)sizeof(iniValue));
    /* Write back so servers without a client config get a default entry.
     * Once is enough: nothing here changes the value afterwards. */
    if (!s_hostWrittenBack) {
      prefsSetString("WINBOLO.NET", "Host", iniValue);
      s_hostWrittenBack = true;
    }
    buildBaseUrl(iniValue);
    snprintf(wbnHostUsed, sizeof(wbnHostUsed), "%s", iniValue);
    wbnHostWasOverridden = false;
  }

  /* The per-family names server/announce goes to. Read whether or not the
   * command line overrode Host; empty when absent, and not written back.
   * Like Host, read again only by a start that reads the preferences. */
  if (readPrefs) {
    wbnHost4[0] = '\0';
    wbnHost6[0] = '\0';
    prefsGetString("WINBOLO.NET", "Host4", "", wbnHost4,
                   (unsigned int)sizeof(wbnHost4));
    prefsGetString("WINBOLO.NET", "Host6", "", wbnHost6,
                   (unsigned int)sizeof(wbnHost6));
  }

  altIpAddress[0] = '\0';

  if (!httpCurlUpLocked()) {
    httpStarted = false;
    return false;
  }

  httpStarted = true;
  return true;
}

bool httpCreate(void) {
  bool ok;
  httpLock();
  ok = httpCreateLocked(!SDL_IsMainThread());
  httpUnlock();
  return ok;
}

/*********************************************************
*NAME:          httpGetHostSettings
*PURPOSE:
* Copies the host values httpCreate read.
*********************************************************/
void httpGetHostSettings(WbnHostSettings *out) {
  if (out == NULL) {
    return;
  }
  httpLock();
  out->hostOverridden = wbnHostWasOverridden;
  snprintf(out->host, sizeof(out->host), "%s", wbnHostUsed);
  snprintf(out->host4, sizeof(out->host4), "%s", wbnHost4);
  snprintf(out->host6, sizeof(out->host6), "%s", wbnHost6);
  httpUnlock();
}

/* Writes <base>/api/v1/<endpoint>, base coming from host when one is given
 * and from baseUrl otherwise. */
static void apiUrlFromBase(const char *baseUrl, const char *host,
                           const char *endpoint, char *out, size_t outLen) {
  char base[FILENAME_MAX];

  if (out == NULL || outLen == 0) {
    return;
  }
  if (host != NULL && host[0] != '\0') {
    baseUrlFromValue(host, base, sizeof(base));
  } else {
    snprintf(base, sizeof(base), "%s", baseUrl != NULL ? baseUrl : "");
  }
  snprintf(out, outLen, "%s/api/v1/%s", base,
           endpoint != NULL ? endpoint : "");
}

/*********************************************************
*NAME:          httpApiUrlForHost
*PURPOSE:
* Writes <baseUrl>/api/v1/<endpoint>, the base URL coming
* from host when one is given and from the configured host
* otherwise.
*********************************************************/
void httpApiUrlForHost(const char *host, const char *endpoint,
                       char *out, size_t outLen) {
  char baseUrl[FILENAME_MAX];

  httpLock();
  snprintf(baseUrl, sizeof(baseUrl), "%s", wbnBaseUrl);
  httpUnlock();
  apiUrlFromBase(baseUrl, host, endpoint, out, outLen);
}

/*********************************************************
*NAME:          httpDestroy
*PURPOSE:
* Stops the http module. libcurl's global state is released
* here when no thread is using libcurl, and otherwise by
* the last transfer to finish (see s_httpLock).
*********************************************************/
void httpDestroy(void) {
  httpLock();
  httpStarted = false;
  httpCurlDownIfIdleLocked();
  httpUnlock();
}

/*********************************************************
*NAME:          httpCurlIsUp
*PURPOSE:
* Whether libcurl's global state is set up. For the tests.
*********************************************************/
bool httpCurlIsUp(void) {
  bool up;
  httpLock();
  up = s_curlUp;
  httpUnlock();
  return up;
}

/* Every request calls this before it touches libcurl and httpTransferEnd
 * when it is done with it. It counts the caller as a libcurl user, so an
 * httpDestroy on another thread cannot tear libcurl down under the
 * transfer, and copies the base URL out under the lock, so the caller never
 * reads wbnBaseUrl while a start is rewriting it.
 *
 * startIfStopped starts the module when it is stopped. False when the
 * module is stopped and was not started; the caller must then not call
 * httpTransferEnd. */
static bool httpTransferBegin(bool startIfStopped, char *baseUrlOut,
                              size_t baseUrlLen) {
  httpLock();
  if (!httpStarted && startIfStopped) {
    (void)httpCreateLocked(true);
  }
  if (!httpStarted) {
    httpUnlock();
    return false;
  }
  s_curlUsers++;
  snprintf(baseUrlOut, baseUrlLen, "%s", wbnBaseUrl);
  httpUnlock();
  return true;
}

static void httpTransferEnd(void) {
  httpLock();
  if (s_curlUsers > 0) {
    s_curlUsers--;
  }
  httpCurlDownIfIdleLocked();
  httpUnlock();
}

/*********************************************************
*NAME:          httpCurlHold / httpCurlRelease
*PURPOSE:
* For code that drives libcurl itself, outside the request
* functions here (the news image fetch, and the WinBolo.net
* worker's kept handle below). Between a hold that returned
* true and its release, libcurl's global state is set up
* and an httpDestroy on another thread will not tear it
* down. The module does not have to be started.
*********************************************************/
bool httpCurlHold(void) {
  bool up;
  httpLock();
  up = httpCurlUpLocked();
  if (up) {
    s_curlUsers++;
  }
  httpUnlock();
  return up;
}

void httpCurlRelease(void) {
  httpTransferEnd();
}

/*********************************************************
*NAME:          wbn_sign_request
*PURPOSE:
* Produces a hex-encoded Ed25519 signature over the
* concatenation of timestamp_str and json_body.
* sig_hex_out must be at least 129 bytes.
*********************************************************/
static void wbn_sign_request(const char *timestamp_str, const char *json_body, char *sig_hex_out) {
  size_t ts_len   = strlen(timestamp_str);
  size_t body_len = strlen(json_body);
  size_t msg_len  = ts_len + body_len;

  unsigned char *message = malloc(msg_len);
  memcpy(message, timestamp_str, ts_len);
  memcpy(message + ts_len, json_body, body_len);

  /* crypto_sign outputs (signature ∥ message); we only need the first 64 bytes */
  unsigned long long smlen;
  unsigned char *sm = malloc(crypto_sign_BYTES + msg_len);
  crypto_sign(sm, &smlen, message, msg_len, WBN_SIGNING_KEY);

  /* Convert the 64-byte signature to hex */
  for (int i = 0; i < crypto_sign_BYTES; i++) {
    sprintf(sig_hex_out + i * 2, "%02x", sm[i]);
  }
  sig_hex_out[crypto_sign_BYTES * 2] = '\0';

  free(sm);
  free(message);
}

/*********************************************************
*NAME:          httpWorkerPoolBegin
*PURPOSE:
* Creates the handle the WinBolo.net worker thread keeps
* between posts and records the calling thread as its
* owner. Called by the worker thread, on itself.
*********************************************************/
void httpWorkerPoolBegin(void) {
  if (s_workerCurl != NULL) {
    return;
  }
  /* The kept handle is a libcurl user for as long as it exists: this thread
   * can outlive the session that started it, and an httpDestroy must not
   * tear libcurl's global state down while the handle is alive. */
  if (!httpCurlHold()) {
    return;
  }
  s_workerCurl = curl_easy_init();
  if (s_workerCurl == NULL) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "httpWorkerPoolBegin: curl_easy_init failed");
    httpCurlRelease();
    return;
  }
  s_workerCurlThread = SDL_GetCurrentThreadID();
}

/*********************************************************
*NAME:          httpWorkerPoolEnd
*PURPOSE:
* Destroys the worker thread's kept handle and clears the
* owning thread. Called by the worker thread, on itself,
* once it has stopped posting.
*********************************************************/
void httpWorkerPoolEnd(void) {
  if (s_workerCurl != NULL) {
    curl_easy_cleanup(s_workerCurl);
    s_workerCurl = NULL;
    httpCurlRelease();
  }
  s_workerCurlThread = 0;
}

/*********************************************************
*NAME:          wbn_api_post_run
*PURPOSE:
* The POST itself, between httpTransferBegin and
* httpTransferEnd. baseUrl is the copy httpTransferBegin
* made. extra_header is appended to the curl slist when
* non-NULL (used to attach the bearer Authorization line on
* server-scoped calls). host, when non-empty, replaces
* baseUrl for this one request (see httpApiUrlForHost), and
* its transport failure is logged at debug level.
*********************************************************/
static int wbn_api_post_run(const char *baseUrl, const char *host,
                            const char *endpoint, const char *json_body,
                            const char *extra_header, char **response_out) {
  bool hosted = (host != NULL && host[0] != '\0');

  /* An easy handle must not be used by two threads at once, so the kept
   * handle is taken only by the thread that created it. The GUI-thread
   * client callers come through here as well and keep taking their own
   * per-call handle. */
  bool pooled = (s_workerCurl != NULL &&
                 SDL_GetCurrentThreadID() == s_workerCurlThread);
  CURL *curl = pooled ? s_workerCurl : curl_easy_init();
  if (!curl) return -1;
  if (pooled) {
    curl_easy_reset(curl);
  }

  /* Build URL: <baseUrl>/api/v1/<endpoint> */
  char url[FILENAME_MAX + 64];
  apiUrlFromBase(baseUrl, host, endpoint, url, sizeof(url));

  /* Generate timestamp and Ed25519 signature */
  char timestamp_str[32];
  snprintf(timestamp_str, sizeof(timestamp_str), "%ld", (long)time(NULL));

  char sig_hex[129];
  wbn_sign_request(timestamp_str, json_body, sig_hex);

  char sig_header[256];
  char ts_header[64];
  snprintf(sig_header, sizeof(sig_header), "X-WBN-Signature: %s", sig_hex);
  snprintf(ts_header, sizeof(ts_header), "X-WBN-Timestamp: %s", timestamp_str);

  struct curl_slist *headers = NULL;
  headers = curl_slist_append(headers, "Content-Type: application/json");
  headers = curl_slist_append(headers, sig_header);
  headers = curl_slist_append(headers, ts_header);
  if (extra_header != NULL) {
    headers = curl_slist_append(headers, extra_header);
  }

  DynBuf respBuf;
  dynBufInit(&respBuf);
  if (!respBuf.data) {
    curl_slist_free_all(headers);
    if (!pooled) {
      curl_easy_cleanup(curl);
    }
    return -1;
  }

  curl_easy_setopt(curl, CURLOPT_URL,            url);
  curl_easy_setopt(curl, CURLOPT_POST,           1L);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS,     json_body);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER,     headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  dynWriteCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &respBuf);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,     httpDeadlineCapMs(30000L));
  /* Timeouts must not use signals: these posts also run on the hosted
   * server's tick thread (round-transition server/quit + register), and
   * libcurl's SIGALRM timeout path is only safe on the main thread. */
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL,       1L);
  /* Cap the connect phase so an unreachable server fails fast rather than
   * stalling teardown-time posts (e.g. the server/quit on leaving a hosted
   * game); a reachable server connects well within this. */
  /* A post to a host of its own (server/announce) gets a shorter connect
   * time: on a machine whose route for that family drops packets it fails
   * every time, and the worker sends one post at a time. */
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT,
                   hosted ? WBN_HOSTED_CONNECT_TIMEOUT_S : 5L);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  if (altIpAddress[0] != '\0') {
    curl_easy_setopt(curl, CURLOPT_INTERFACE, altIpAddress);
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_api_post: POST %s", url);
  wbnLogRedactedJsonDebug(WB_LOG_CAT_NET, "wbn_api_post: body=", json_body);

  Uint64 performStartMs = SDL_GetTicks();
  CURLcode res = curl_easy_perform(curl);
  /* A request to another host that failed is not reported as slow: a
   * server/announce to a family this machine has no working route for runs
   * out its connect time, and that is the expected result. */
  if (!hosted || res == CURLE_OK) {
    wbnLogSlowCall(endpoint, performStartMs);
  }

  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

  curl_slist_free_all(headers);
  if (!pooled) {
    curl_easy_cleanup(curl);
  }

  if (res != CURLE_OK) {
    if (hosted) {
      WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_api_post [%s] to %s: curl error: %s",
                   endpoint, host, curl_easy_strerror(res));
    } else {
      WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_api_post [%s]: curl error: %s", endpoint, curl_easy_strerror(res));
    }
    free(respBuf.data);
    return -1;
  }

  {
    char respPrefix[FILENAME_MAX + 64];
    snprintf(respPrefix, sizeof(respPrefix), "wbn_api_post [%s]: HTTP %ld, response=",
             endpoint, http_code);
    wbnLogRedactedJsonDebug(WB_LOG_CAT_NET, respPrefix, respBuf.data);
  }

  if (response_out) {
    *response_out = respBuf.data;
  } else {
    free(respBuf.data);
  }
  return (int)http_code;
}

/*********************************************************
*NAME:          wbn_api_post_impl
*PURPOSE:
* Shared low-level POST. host, when non-empty, is the
* WinBolo.net name this one request goes to. All other
* behavior matches wbn_api_post.
*********************************************************/
static int wbn_api_post_impl(const char *host, const char *endpoint,
                             const char *json_body,
                             const char *extra_header, char **response_out) {
  char baseUrl[FILENAME_MAX];
  int  rc;
  if (response_out) *response_out = NULL;
  /* Start the module when nothing has yet, as wbn_api_get_impl does. The
   * one-shot auth calls, leaving a game and closing the WinBolo.net map
   * browser all end in httpDestroy(), and the game finder's map lookup
   * posts here with no httpCreate() of its own, so without this the lookup
   * returned -1 whenever one of those had run last. */
  if (!httpTransferBegin(true, baseUrl, sizeof(baseUrl))) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
        "wbn_api_post [%s]: SKIP — the http module would not start; "
        "curl init or INI Host= is broken",
        endpoint ? endpoint : "(null)");
    return -1;
  }
  rc = wbn_api_post_run(baseUrl, host, endpoint, json_body, extra_header,
                        response_out);
  httpTransferEnd();
  return rc;
}

/*********************************************************
*NAME:          wbn_api_post
*PURPOSE:
* Low-level POST of a JSON string to a WinBolo.net API
* endpoint. Builds the full URL as <baseUrl>/api/v1/<endpoint>.
* Returns the HTTP status code, or -1 on transport error.
*********************************************************/
int wbn_api_post(const char *endpoint, const char *json_body, char **response_out) {
  return wbn_api_post_impl(NULL, endpoint, json_body, NULL, response_out);
}

/*********************************************************
*NAME:          wbn_api_post_server
*PURPOSE:
* Server-scoped POST. Attaches Authorization: Bearer <token>
* using the stored server bearer; refuses to send (returns -1)
* when no bearer is set. host, when non-empty, is the
* WinBolo.net name this one request goes to.
*********************************************************/
int wbn_api_post_server(const char *host, const char *endpoint,
                        const char *json_body, char **response_out) {
  if (response_out) *response_out = NULL;

  char token[WBN_SERVER_TOKEN_LEN];
  winboloNetGetServerToken(token, sizeof(token));
  if (token[0] == '\0') {
    WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                    "WBN bearer token missing for endpoint %s", endpoint);
    return -1;
  }

  char auth_header[32 + WBN_SERVER_TOKEN_LEN];
  snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", token);
  return wbn_api_post_impl(host, endpoint, json_body, auth_header, response_out);
}

/*********************************************************
*NAME:          wbn_api_call
*PURPOSE:
* High-level JSON API call. Serializes the cJSON body,
* POSTs it, and parses the JSON response.
* Returns the HTTP status code, or -1 on error.
*********************************************************/
int wbn_api_call(const char *endpoint, cJSON *body, cJSON **response) {
  if (response) *response = NULL;

  char *json_str = cJSON_PrintUnformatted(body);
  if (!json_str) return -1;

  char *resp_str = NULL;
  int status = wbn_api_post(endpoint, json_str, &resp_str);
  free(json_str);

  if (resp_str && response) {
    *response = cJSON_Parse(resp_str);
    if (!*response) {
      WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                      "WinBolo.net: failed to parse JSON response from %s", endpoint);
    }
  }
  free(resp_str);

  return status;
}

/*********************************************************
*NAME:          wbn_api_call_server
*PURPOSE:
* Server-scoped JSON API call. Same shape as wbn_api_call
* but attaches Authorization: Bearer using the stored
* server bearer. Refuses to send (returns -1) when no
* bearer is set; no curl is invoked and no *response is
* allocated in that case.
*********************************************************/
int wbn_api_call_server(const char *endpoint, cJSON *body, cJSON **response) {
  if (response) *response = NULL;

  char *json_str = cJSON_PrintUnformatted(body);
  if (!json_str) return -1;

  char *resp_str = NULL;
  int status = wbn_api_post_server(NULL, endpoint, json_str, &resp_str);
  free(json_str);

  if (resp_str && response) {
    *response = cJSON_Parse(resp_str);
    if (!*response) {
      WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                      "WinBolo.net: failed to parse JSON response from %s", endpoint);
    }
  }
  free(resp_str);

  return status;
}

/*********************************************************
*NAME:          wbn_api_call_bearer
*PURPOSE:
* High-level JSON API call that attaches a caller-supplied
* Authorization: Bearer header when bearerToken is non-empty,
* and sends no Authorization line otherwise. Reuses the same
* signed POST path as wbn_api_call.
*********************************************************/
int wbn_api_call_bearer(const char *endpoint, cJSON *body, const char *bearerToken, cJSON **response) {
  if (response) *response = NULL;

  char *json_str = cJSON_PrintUnformatted(body);
  if (!json_str) return -1;

  char auth_header[128];
  const char *extra_header = NULL;
  if (bearerToken != NULL && bearerToken[0] != '\0') {
    snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", bearerToken);
    extra_header = auth_header;
  }

  char *resp_str = NULL;
  int status = wbn_api_post_impl(NULL, endpoint, json_str, extra_header, &resp_str);
  free(json_str);

  if (resp_str && response) {
    *response = cJSON_Parse(resp_str);
    if (!*response) {
      WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                      "WinBolo.net: failed to parse JSON response from %s", endpoint);
    }
  }
  free(resp_str);

  return status;
}

/*********************************************************
*NAME:          httpSetLogUploadTimeout
*PURPOSE:
* Overrides the total timeout used by the next
* httpSendLogFile calls. seconds > 0 sets the cap; 0
* restores the default. Callers set it around their own
* upload and reset it afterwards.
*********************************************************/
void httpSetLogUploadTimeout(long seconds) {
  s_logUploadTimeoutOverride = seconds;
}

/*********************************************************
*NAME:          httpSetDeadline / httpClearDeadline
*PURPOSE:
* See http.h. Here only requests started after the call are
* limited, through httpDeadlineCapMs.
*********************************************************/
void httpSetDeadline(long msFromNow) {
  Uint64 now = SDL_GetTicks();
  SDL_LockSpinlock(&s_deadlineLock);
  /* At least 1 so a deadline already passed is not read as none. */
  s_deadlineMs = msFromNow > 0 ? now + (Uint64)msFromNow : (now > 0 ? now : 1);
  SDL_UnlockSpinlock(&s_deadlineLock);
}

void httpClearDeadline(void) {
  SDL_LockSpinlock(&s_deadlineLock);
  s_deadlineMs = 0;
  SDL_UnlockSpinlock(&s_deadlineLock);
}

/*********************************************************
*NAME:          httpSendLogFile
*PURPOSE:
* Uploads a log file to WinBolo.net via HTTP(S) multipart
* POST.  Returns TRUE on success.
*********************************************************/
static bool httpSendLogFileRun(const char *baseUrl, const char *fileName,
                               char *key);

bool httpSendLogFile(const char *fileName, char *key, bool wantFeedback) {
  char baseUrl[FILENAME_MAX];
  bool ok;
  (void)wantFeedback;

  if (fileName == NULL || key == NULL ||
      !httpTransferBegin(false, baseUrl, sizeof(baseUrl))) {
    WB_LOG_DEBUG(WB_LOG_CAT_NET, "httpSendLogFile: skipped (stopped or no file or key; fileName=%s, key=%s)",
            fileName ? fileName : "NULL", key ? "(set)" : "NULL");
    return false;
  }
  ok = httpSendLogFileRun(baseUrl, fileName, key);
  httpTransferEnd();
  return ok;
}

/* The upload itself, between httpTransferBegin and httpTransferEnd. */
static bool httpSendLogFileRun(const char *baseUrl, const char *fileName,
                               char *key) {
  /* Build: <baseUrl>/log.php?key=<key> */
  char url[FILENAME_MAX + 64];
  snprintf(url, sizeof(url), "%s/log.php?key=%s", baseUrl, key);

  /* Don't log the URL verbatim — the ?key= query is an upload secret. */
  WB_LOG_DEBUG(WB_LOG_CAT_NET, "httpSendLogFile: POST %s/log.php?key=***", baseUrl);
  WB_LOG_DEBUG(WB_LOG_CAT_NET, "httpSendLogFile: file=%s", fileName);

  /* Check file exists and log its size */
  {
    FILE *f = fopen(fileName, "rb");
    if (f) {
      fseek(f, 0, SEEK_END);
      long fsize = ftell(f);
      fclose(f);
      WB_LOG_DEBUG(WB_LOG_CAT_NET, "httpSendLogFile: file size=%ld bytes", fsize);
    } else {
      WB_LOG_WARN(WB_LOG_CAT_NET, "httpSendLogFile: cannot open file '%s': %s", fileName, strerror(errno));
    }
  }

  CURL *curl = curl_easy_init();
  if (!curl) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "httpSendLogFile: curl_easy_init failed");
    return false;
  }

  curl_mime     *mime = curl_mime_init(curl);
  curl_mimepart *part = curl_mime_addpart(mime);
  curl_mime_name(part,     "logfile");
  curl_mime_filedata(part, fileName);
  curl_mime_filename(part, "log.dat");
  curl_mime_type(part,     "application/octet-stream");

  char respBuf[1024];
  WriteCtx ctx = { (BYTE *)respBuf, 0, (int)sizeof(respBuf) };

  /* Attach Authorization: Bearer when a server bearer is set.
   * Log upload is permissive: if no bearer is set we send
   * unauthenticated (don't refuse the way wbn_api_post_server does). */
  struct curl_slist *authHeaders = NULL;
  char token[WBN_SERVER_TOKEN_LEN];
  winboloNetGetServerToken(token, sizeof(token));
  if (token[0] != '\0') {
    char auth_header[32 + WBN_SERVER_TOKEN_LEN];
    snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", token);
    authHeaders = curl_slist_append(authHeaders, auth_header);
  }

  curl_easy_setopt(curl, CURLOPT_URL,            url);
  curl_easy_setopt(curl, CURLOPT_MIMEPOST,       mime);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  writeCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &ctx);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,
                   httpDeadlineCapMs((s_logUploadTimeoutOverride > 0
                                          ? s_logUploadTimeoutOverride
                                          : 60L) * 1000L));
  /* Timeouts must not use signals: a hosted game uploads its round log from
   * the server's tick thread at round transitions, and libcurl's SIGALRM
   * timeout path is only safe on the main thread. */
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL,       1L);
  /* Cap the connect phase so an unreachable server fails fast instead of
   * stalling a shutdown-time upload; a reachable server connects well
   * within this. */
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  if (authHeaders != NULL) {
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, authHeaders);
  }
  if (altIpAddress[0] != '\0') {
    curl_easy_setopt(curl, CURLOPT_INTERFACE, altIpAddress);
  }

  Uint64 performStartMs = SDL_GetTicks();
  CURLcode res = curl_easy_perform(curl);
  wbnLogSlowCall("log.php upload", performStartMs);
  long httpCode = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
  curl_mime_free(mime);
  if (authHeaders != NULL) {
    curl_slist_free_all(authHeaders);
  }
  curl_easy_cleanup(curl);

  /* Null-terminate the response buffer */
  if (ctx.pos < ctx.maxSize) {
    ((char *)ctx.buf)[ctx.pos] = '\0';
  } else {
    ((char *)ctx.buf)[ctx.maxSize - 1] = '\0';
  }

  if (res != CURLE_OK) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "httpSendLogFile: curl error: %s", curl_easy_strerror(res));
    return false;
  }

  {
    char respPrefix[64];
    snprintf(respPrefix, sizeof(respPrefix), "httpSendLogFile: HTTP %ld, response=", httpCode);
    wbnLogRedactedJsonDebug(WB_LOG_CAT_NET, respPrefix, respBuf);
  }
  return true;
}

/*********************************************************
*NAME:          wbn_api_get
*PURPOSE:
* Low-level GET request to a WinBolo.net API endpoint.
* Builds the full URL as <baseUrl>/api/v1/<path>.
* Returns the HTTP status code, or -1 on transport error.
*********************************************************/
const char *httpGetBaseUrl(void) {
  return wbnBaseUrl;
}

/*********************************************************
*NAME:          XferProgressCtx / wbnXferInfoProgress
*PURPOSE:
* Bridges libcurl's xferinfo callback to a WbnProgressFn,
* forwarding the received/total byte counts to the caller
* and aborting the transfer when the caller's cancel flag
* becomes non-zero. Shared by the GET and download paths.
*********************************************************/
typedef struct {
  WbnProgressFn fn;
  void         *user;
  volatile int *cancel;
} XferProgressCtx;

static int wbnXferInfoProgress(void *userPtr,
                               curl_off_t dltotal, curl_off_t dlnow,
                               curl_off_t ultotal, curl_off_t ulnow) {
  (void)ultotal; (void)ulnow;
  XferProgressCtx *ctx = (XferProgressCtx *)userPtr;
  if (ctx) {
    if (ctx->cancel && *ctx->cancel) return 1; /* -> CURLE_ABORTED_BY_CALLBACK */
    if (ctx->fn) ctx->fn(ctx->user, (int64_t)dlnow, (int64_t)dltotal);
  }
  return 0;
}

/* Total time limit of a WinBolo.net API GET when the caller does not
 * give its own (see wbn_api_get_timeout). The connect phase has no
 * default here: it is limited only for a caller that gives a limit. */
#define WBN_API_GET_TIMEOUT_MS 30000L

static int wbn_api_get_run(const char *baseUrl, const char *path,
                           char **response_out, volatile int *cancel_flag,
                           bool sign, const char *bearerToken,
                           long timeout_ms, long connect_timeout_ms,
                           int *retry_after_out);

static int wbn_api_get_impl(const char *path, char **response_out,
                            volatile int *cancel_flag, bool sign,
                            const char *bearerToken, long timeout_ms,
                            long connect_timeout_ms, int *retry_after_out) {
  char baseUrl[FILENAME_MAX];
  int  rc;
  if (response_out) *response_out = NULL;
  if (retry_after_out) *retry_after_out = -1;
  /* Starts the module when it is stopped: the WBN map browser uses this
   * API even when the client isn't logged in / WBN subsystem isn't
   * otherwise active. */
  if (!httpTransferBegin(true, baseUrl, sizeof(baseUrl))) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
        "wbn_api_get [%s]: SKIP — the http module would not start; "
        "curl init or INI Host= is broken",
        path ? path : "(null)");
    return -1;
  }
  rc = wbn_api_get_run(baseUrl, path, response_out, cancel_flag, sign,
                       bearerToken, timeout_ms, connect_timeout_ms,
                       retry_after_out);
  httpTransferEnd();
  return rc;
}

/* The GET itself, between httpTransferBegin and httpTransferEnd. */
static int wbn_api_get_run(const char *baseUrl, const char *path,
                           char **response_out, volatile int *cancel_flag,
                           bool sign, const char *bearerToken,
                           long timeout_ms, long connect_timeout_ms,
                           int *retry_after_out) {
  if (cancel_flag && *cancel_flag) return -2;

  CURL *curl = curl_easy_init();
  if (!curl) return -1;

  /* Build URL: <baseUrl>/api/v1/<path> */
  char url[FILENAME_MAX + 256];
  snprintf(url, sizeof(url), "%s/api/v1/%s", baseUrl, path);

  struct curl_slist *headers = NULL;
  if (sign) {
    /* Generate timestamp and Ed25519 signature (sign empty body for GET) */
    char timestamp_str[32];
    snprintf(timestamp_str, sizeof(timestamp_str), "%ld", (long)time(NULL));

    char sig_hex[129];
    wbn_sign_request(timestamp_str, "", sig_hex);

    char sig_header[256];
    char ts_header[64];
    snprintf(sig_header, sizeof(sig_header), "X-WBN-Signature: %s", sig_hex);
    snprintf(ts_header, sizeof(ts_header), "X-WBN-Timestamp: %s", timestamp_str);

    headers = curl_slist_append(headers, sig_header);
    headers = curl_slist_append(headers, ts_header);
  }

  /* Authenticated GET: attach the user's bearer when supplied. */
  if (bearerToken != NULL && bearerToken[0] != '\0') {
    char auth_header[256];
    snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", bearerToken);
    headers = curl_slist_append(headers, auth_header);
  }

  DynBuf respBuf;
  dynBufInit(&respBuf);
  if (!respBuf.data) {
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return -1;
  }

  XferProgressCtx progressCtx = { NULL, NULL, cancel_flag };

  curl_easy_setopt(curl, CURLOPT_URL,            url);
  curl_easy_setopt(curl, CURLOPT_HTTPGET,         1L);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER,     headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  dynWriteCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &respBuf);
  /* Total time for the request, connect and reply together. */
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,
                   httpDeadlineCapMs(timeout_ms > 0 ? timeout_ms
                                                    : WBN_API_GET_TIMEOUT_MS));
  /* Timeouts must not use signals: this GET is run from worker threads
   * (the map list, the log browser, the news), and libcurl's SIGALRM
   * timeout path is only safe on the main thread. Same as the post and
   * download paths above. */
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL,       1L);
  /* A limit on the connect phase (name lookup and connect) only when the
   * caller gives one. Without one this code sets nothing and libcurl's
   * own connect limit applies, as it always has for these GETs. */
  if (connect_timeout_ms > 0) {
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, connect_timeout_ms);
  }
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  if (cancel_flag) {
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS,       0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, wbnXferInfoProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA,     &progressCtx);
  }
  if (altIpAddress[0] != '\0') {
    curl_easy_setopt(curl, CURLOPT_INTERFACE, altIpAddress);
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_api_get: GET %s", url);

  CURLcode res = curl_easy_perform(curl);

  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
  if (retry_after_out && res == CURLE_OK) {
    /* Seconds, whether the header gave seconds or a date; 0 without one. */
    curl_off_t retryAfter = 0;
    if (curl_easy_getinfo(curl, CURLINFO_RETRY_AFTER, &retryAfter) == CURLE_OK &&
        retryAfter > 0) {
      *retry_after_out = retryAfter > 86400 ? 86400 : (int)retryAfter;
    }
  }

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (res == CURLE_ABORTED_BY_CALLBACK) {
    free(respBuf.data);
    return -2;
  }
  if (res != CURLE_OK) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_api_get [%s]: curl error: %s", path, curl_easy_strerror(res));
    free(respBuf.data);
    return -1;
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_api_get [%s]: HTTP %ld", path, http_code);

  if (response_out) {
    *response_out = respBuf.data;
  } else {
    free(respBuf.data);
  }
  return (int)http_code;
}

int wbn_api_get(const char *path, char **response_out) {
  return wbn_api_get_impl(path, response_out, NULL, true, NULL, 0L, 0L, NULL);
}

int wbn_api_get_timeout(const char *path, char **response_out,
                        long timeout_ms, long connect_timeout_ms) {
  return wbn_api_get_impl(path, response_out, NULL, true, NULL, timeout_ms,
                          connect_timeout_ms, NULL);
}

int wbn_api_get_cancellable(const char *path, char **response_out,
                            volatile int *cancel_flag) {
  return wbn_api_get_impl(path, response_out, cancel_flag, true, NULL, 0L, 0L, NULL);
}

int wbn_api_get_public(const char *path, char **response_out) {
  return wbn_api_get_impl(path, response_out, NULL, false, NULL, 0L, 0L, NULL);
}

int wbn_api_get_public_cancellable(const char *path, char **response_out,
                                   volatile int *cancel_flag,
                                   int *retry_after_out) {
  return wbn_api_get_impl(path, response_out, cancel_flag, false, NULL, 0L, 0L,
                          retry_after_out);
}

int wbn_api_get_bearer_cancellable(const char *path, const char *bearerToken,
                                   char **response_out, volatile int *cancel_flag) {
  if (response_out) *response_out = NULL;
  if (bearerToken == NULL || bearerToken[0] == '\0') return -1;
  return wbn_api_get_impl(path, response_out, cancel_flag, true, bearerToken,
                          0L, 0L, NULL);
}

/*********************************************************
*NAME:          wbn_prefs_request_impl
*PURPOSE:
* Shared low-level body for the cloud-prefs sync transport.
* When is_put is false, issues a GET with no body and signs an
* empty body; when true, issues a PUT of json_body and signs
* over json_body. Always attaches the signature/timestamp
* headers and Authorization: Bearer <bearerToken>. Refuses
* (returns -1) when bearerToken is NULL/empty. Captures the
* response body via DynBuf like the other helpers.
* Returns the HTTP status code, or -1 on transport error.
*********************************************************/
static int wbn_prefs_request_run(const char *baseUrl, const char *bearerToken,
                                 bool is_put, const char *json_body,
                                 char **response_out);

static int wbn_prefs_request_impl(const char *bearerToken, bool is_put,
                                  const char *json_body, char **response_out) {
  char baseUrl[FILENAME_MAX];
  int  rc;
  if (response_out) *response_out = NULL;
  if (bearerToken == NULL || bearerToken[0] == '\0') {
    WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_prefs %s: aborted — empty bearer token",
                is_put ? "PUT" : "GET");
    return -1;
  }
  /* Starts the module when it is stopped, like wbn_api_get: cloud-prefs
   * sync can fire on a worker thread after a logout/re-login that left the
   * module stopped (a token-based re-login never re-runs httpCreate). */
  if (!httpTransferBegin(true, baseUrl, sizeof(baseUrl))) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_prefs %s: aborted — http subsystem not started",
                is_put ? "PUT" : "GET");
    return -1;
  }
  rc = wbn_prefs_request_run(baseUrl, bearerToken, is_put, json_body,
                             response_out);
  httpTransferEnd();
  return rc;
}

/* The request itself, between httpTransferBegin and httpTransferEnd. */
static int wbn_prefs_request_run(const char *baseUrl, const char *bearerToken,
                                 bool is_put, const char *json_body,
                                 char **response_out) {
  const char *sign_body = is_put ? json_body : "";

  CURL *curl = curl_easy_init();
  if (!curl) return -1;

  /* Build URL: <baseUrl>/api/v1/prefs */
  char url[FILENAME_MAX + 64];
  snprintf(url, sizeof(url), "%s/api/v1/prefs", baseUrl);

  /* Generate timestamp and Ed25519 signature */
  char timestamp_str[32];
  snprintf(timestamp_str, sizeof(timestamp_str), "%ld", (long)time(NULL));

  char sig_hex[129];
  wbn_sign_request(timestamp_str, sign_body, sig_hex);

  char sig_header[256];
  char ts_header[64];
  snprintf(sig_header, sizeof(sig_header), "X-WBN-Signature: %s", sig_hex);
  snprintf(ts_header, sizeof(ts_header), "X-WBN-Timestamp: %s", timestamp_str);

  char auth_header[256];
  snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", bearerToken);

  struct curl_slist *headers = NULL;
  headers = curl_slist_append(headers, "Content-Type: application/json");
  headers = curl_slist_append(headers, sig_header);
  headers = curl_slist_append(headers, ts_header);
  headers = curl_slist_append(headers, auth_header);

  DynBuf respBuf;
  dynBufInit(&respBuf);
  if (!respBuf.data) {
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return -1;
  }

  curl_easy_setopt(curl, CURLOPT_URL,            url);
  if (is_put) {
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS,    json_body);
  } else {
    curl_easy_setopt(curl, CURLOPT_HTTPGET,       1L);
  }
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER,     headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  dynWriteCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &respBuf);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,     httpDeadlineCapMs(30000L));
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  if (altIpAddress[0] != '\0') {
    curl_easy_setopt(curl, CURLOPT_INTERFACE, altIpAddress);
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_prefs: %s %s", is_put ? "PUT" : "GET", url);

  Uint64 performStartMs = SDL_GetTicks();
  CURLcode res = curl_easy_perform(curl);
  if (is_put) {
    wbnLogSlowCall("prefs PUT", performStartMs);
  }

  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (res != CURLE_OK) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_prefs %s: curl error: %s",
                is_put ? "PUT" : "GET", curl_easy_strerror(res));
    free(respBuf.data);
    return -1;
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_prefs %s: HTTP %ld",
               is_put ? "PUT" : "GET", http_code);

  if (response_out) {
    *response_out = respBuf.data;
  } else {
    free(respBuf.data);
  }
  return (int)http_code;
}

/*********************************************************
*NAME:          wbn_prefs_get
*PURPOSE:
* GET /api/v1/prefs. Authorization: Bearer <bearerToken>;
* signs the timestamp + an empty body like the other v1 calls.
* Returns the HTTP status code, or -1 on transport error or
* empty bearer.
*********************************************************/
int wbn_prefs_get(const char *bearerToken, char **response_out) {
  return wbn_prefs_request_impl(bearerToken, false, "", response_out);
}

/*********************************************************
*NAME:          wbn_prefs_put
*PURPOSE:
* PUT /api/v1/prefs with json_body. Authorization: Bearer
* <bearerToken>; signs the timestamp + json_body.
* Returns the HTTP status code, or -1 on transport error or
* empty bearer.
*********************************************************/
int wbn_prefs_put(const char *bearerToken, const char *json_body,
                  char **response_out) {
  return wbn_prefs_request_impl(bearerToken, true, json_body, response_out);
}

/*********************************************************
*NAME:          fileWriteCallback
*PURPOSE:
* libcurl write callback that writes directly to a FILE*.
*********************************************************/
static size_t fileWriteCallback(char *ptr, size_t size, size_t nmemb, void *userdata) {
  FILE *fp = (FILE *)userdata;
  return fwrite(ptr, size, nmemb, fp);
}

/*********************************************************
*NAME:          wbn_api_download / wbn_api_download_progress
*PURPOSE:
* Downloads a file from WBN to disk. The _progress variant
* reports transfer progress via progressFn as bytes arrive;
* wbn_api_download forwards to it with no callback.
* Returns the HTTP status code, or -1 on transport error.
*********************************************************/
int wbn_api_download(const char *path, const char *dest_path) {
  return wbn_api_download_progress(path, dest_path, NULL, NULL, NULL);
}

static int wbn_api_download_run(const char *baseUrl, const char *path,
                                const char *dest_path,
                                WbnProgressFn progressFn,
                                void *progressUserData,
                                volatile int *cancel_flag);

int wbn_api_download_progress(const char *path, const char *dest_path,
                              WbnProgressFn progressFn, void *progressUserData,
                              volatile int *cancel_flag) {
  char baseUrl[FILENAME_MAX];
  int  rc;
  if (!httpTransferBegin(false, baseUrl, sizeof(baseUrl))) return -1;
  rc = wbn_api_download_run(baseUrl, path, dest_path, progressFn,
                            progressUserData, cancel_flag);
  httpTransferEnd();
  return rc;
}

/* The download itself, between httpTransferBegin and httpTransferEnd. */
static int wbn_api_download_run(const char *baseUrl, const char *path,
                                const char *dest_path,
                                WbnProgressFn progressFn,
                                void *progressUserData,
                                volatile int *cancel_flag) {
  if (cancel_flag && *cancel_flag) return -2;

  FILE *fp = fopen(dest_path, "wb");
  if (!fp) return -1;

  CURL *curl = curl_easy_init();
  if (!curl) { fclose(fp); return -1; }

  char url[FILENAME_MAX + 256];
  snprintf(url, sizeof(url), "%s/api/v1/%s", baseUrl, path);

  char timestamp_str[32];
  snprintf(timestamp_str, sizeof(timestamp_str), "%ld", (long)time(NULL));
  char sig_hex[129];
  wbn_sign_request(timestamp_str, "", sig_hex);

  char sig_header[256];
  char ts_header[64];
  snprintf(sig_header, sizeof(sig_header), "X-WBN-Signature: %s", sig_hex);
  snprintf(ts_header, sizeof(ts_header), "X-WBN-Timestamp: %s", timestamp_str);

  struct curl_slist *headers = NULL;
  headers = curl_slist_append(headers, sig_header);
  headers = curl_slist_append(headers, ts_header);

  XferProgressCtx progressCtx = { progressFn, progressUserData, cancel_flag };

  curl_easy_setopt(curl, CURLOPT_URL,            url);
  curl_easy_setopt(curl, CURLOPT_HTTPGET,         1L);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER,     headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  fileWriteCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA,      fp);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,     httpDeadlineCapMs(120000L));
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  if (progressFn || cancel_flag) {
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS,       0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, wbnXferInfoProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA,     &progressCtx);
  }
  if (altIpAddress[0] != '\0') {
    curl_easy_setopt(curl, CURLOPT_INTERFACE, altIpAddress);
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_api_download: GET %s -> %s", url, dest_path);

  CURLcode res = curl_easy_perform(curl);

  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);
  fclose(fp);

  if (res == CURLE_ABORTED_BY_CALLBACK) {
    remove(dest_path);
    return -2;
  }
  if (res != CURLE_OK) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_api_download: curl error: %s", curl_easy_strerror(res));
    remove(dest_path);
    return -1;
  }

  if (http_code != 200) {
    remove(dest_path);
  }

  return (int)http_code;
}

/*********************************************************
*NAME:          wbn_api_download_to_memory_cancellable
*PURPOSE:
* Cancellable in-memory download. Thin wrapper over
* wbn_api_download_to_memory_progress with no progress
* callback — the cancel_flag is passed straight through.
*********************************************************/
int wbn_api_download_to_memory_cancellable(const char *path,
                                           uint8_t **data_out,
                                           size_t *size_out,
                                           volatile int *cancel_flag) {
  return wbn_api_download_to_memory_progress(path, data_out, size_out, 0,
                                             NULL, NULL, cancel_flag);
}

int wbn_api_download_to_memory(const char *path, uint8_t **data_out, size_t *size_out) {
  return wbn_api_download_to_memory_progress(path, data_out, size_out, 0,
                                             NULL, NULL, NULL);
}

static int wbn_api_download_to_memory_run(const char *baseUrl,
                                          const char *path,
                                          uint8_t **data_out, size_t *size_out,
                                          size_t maxBytes,
                                          WbnProgressFn progressFn,
                                          void *progressUserData,
                                          volatile int *cancel_flag);

int wbn_api_download_to_memory_progress(const char *path,
                                        uint8_t **data_out, size_t *size_out,
                                        size_t maxBytes,
                                        WbnProgressFn progressFn,
                                        void *progressUserData,
                                        volatile int *cancel_flag) {
  char baseUrl[FILENAME_MAX];
  int  rc;
  if (data_out) *data_out = NULL;
  if (size_out) *size_out = 0;
  if (!httpTransferBegin(false, baseUrl, sizeof(baseUrl))) return -1;
  rc = wbn_api_download_to_memory_run(baseUrl, path, data_out, size_out,
                                      maxBytes, progressFn, progressUserData,
                                      cancel_flag);
  httpTransferEnd();
  return rc;
}

/* The download itself, between httpTransferBegin and httpTransferEnd. */
static int wbn_api_download_to_memory_run(const char *baseUrl,
                                          const char *path,
                                          uint8_t **data_out, size_t *size_out,
                                          size_t maxBytes,
                                          WbnProgressFn progressFn,
                                          void *progressUserData,
                                          volatile int *cancel_flag) {
  if (cancel_flag && *cancel_flag) return -2;

  CURL *curl = curl_easy_init();
  if (!curl) return -1;

  char url[FILENAME_MAX + 256];
  snprintf(url, sizeof(url), "%s/api/v1/%s", baseUrl, path);

  char timestamp_str[32];
  snprintf(timestamp_str, sizeof(timestamp_str), "%ld", (long)time(NULL));
  char sig_hex[129];
  wbn_sign_request(timestamp_str, "", sig_hex);

  char sig_header[256];
  char ts_header[64];
  snprintf(sig_header, sizeof(sig_header), "X-WBN-Signature: %s", sig_hex);
  snprintf(ts_header, sizeof(ts_header), "X-WBN-Timestamp: %s", timestamp_str);

  struct curl_slist *headers = NULL;
  headers = curl_slist_append(headers, sig_header);
  headers = curl_slist_append(headers, ts_header);

  DynBuf respBuf;
  dynBufInit(&respBuf);
  if (!respBuf.data) {
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return -1;
  }

  respBuf.limit = maxBytes;

  XferProgressCtx progressCtx = { progressFn, progressUserData, cancel_flag };

  curl_easy_setopt(curl, CURLOPT_URL,            url);
  curl_easy_setopt(curl, CURLOPT_HTTPGET,         1L);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER,     headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  dynWriteCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &respBuf);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,     httpDeadlineCapMs(120000L));
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  if (progressFn || cancel_flag) {
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS,       0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, wbnXferInfoProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA,     &progressCtx);
  }
  if (altIpAddress[0] != '\0') {
    curl_easy_setopt(curl, CURLOPT_INTERFACE, altIpAddress);
  }

  WB_LOG_DEBUG(WB_LOG_CAT_NET, "wbn_api_download_to_memory: GET %s", url);

  CURLcode res = curl_easy_perform(curl);

  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (res == CURLE_ABORTED_BY_CALLBACK) {
    free(respBuf.data);
    return -2;
  }
  if (res != CURLE_OK) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "wbn_api_download_to_memory: curl error: %s", curl_easy_strerror(res));
    free(respBuf.data);
    return -1;
  }

  if (http_code == 200 && data_out && size_out) {
    *data_out = (uint8_t *)respBuf.data;
    *size_out = respBuf.size;
  } else {
    free(respBuf.data);
  }

  return (int)http_code;
}

/*********************************************************
*NAME:          httpSetAltIpAddress
*PURPOSE:
* Sets the alternate local interface/IP address that
* libcurl will bind to when connecting (CURLOPT_INTERFACE).
*********************************************************/
void httpSetAltIpAddress(char *iptoset) {
  strncpy(altIpAddress, iptoset, sizeof(altIpAddress) - 1);
  altIpAddress[sizeof(altIpAddress) - 1] = '\0';
}
