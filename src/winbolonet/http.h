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
*Filename:      http.h
*Author:        John Morrison
*Creation Date: 16/9/01
*Last Modified: 30/3/26
*Purpose:
*  Responsible for HTTP/HTTPS communication with the
*  WinBolo.net JSON REST API via libcurl.
*
*  [WINBOLO.NET] Host= in the INI file accepts:
*    hostname             (implies https://)
*    http://hostname
*    https://hostname
*********************************************************/

#ifndef __HTTP_H
#define __HTTP_H

#include "global.h"

struct cJSON;

/* The WinBolo.net host used when neither the command line nor
 * [WINBOLO.NET] Host names another. */
#define WBN_DEFAULT_HOST "wbn.winbolo.net"

/* Connect timeout, in seconds, of a post that names its own host
 * (wbn_api_post_server with a host). Shorter than the 5 seconds every other
 * post gets, because such a post is expected to fail on a machine with no
 * working route of that address family. */
#define WBN_HOSTED_CONNECT_TIMEOUT_S 2L

/*********************************************************
*NAME:          WbnHostSettings
*PURPOSE:
* The host values httpCreate read: whether a command-line
* override was given, the Host value it used (the override
* or [WINBOLO.NET] Host), and [WINBOLO.NET] Host4 and Host6
* as written (empty when absent). Every field is empty and
* hostOverridden FALSE before the first httpCreate.
*********************************************************/
typedef struct {
  bool hostOverridden;
  char host[FILENAME_MAX];
  char host4[FILENAME_MAX];
  char host6[FILENAME_MAX];
} WbnHostSettings;

/*********************************************************
*NAME:          httpGetHostSettings
*PURPOSE:
* Copies the host values httpCreate read into *out. Reads
* them only; nothing is read from the preferences file here.
*
*ARGUMENTS:
* out - Receives the settings
*********************************************************/
void httpGetHostSettings(WbnHostSettings *out);

/*********************************************************
*NAME:          httpApiUrlForHost
*PURPOSE:
* Writes the URL a post to endpoint goes to:
* <baseUrl>/api/v1/<endpoint>. With host NULL or empty the
* base URL is the configured one (httpGetBaseUrl); otherwise
* it is built from host by the rules [WINBOLO.NET] Host
* follows (a bare name is https, an http:// or https://
* prefix is kept, a trailing slash is dropped). Changes no
* state.
*
*ARGUMENTS:
* host     - Host for this request, or NULL / "" for the
*            configured one
* endpoint - API path after /api/v1/
* out      - Receives the URL
* outLen   - Size of out
*********************************************************/
void httpApiUrlForHost(const char *host, const char *endpoint,
                       char *out, size_t outLen);

/*********************************************************
*NAME:          httpSetHostOverride
*PURPOSE:
* Sets a command-line override for the WBN host. When set,
* httpCreate() will use this value instead of reading from
* the preferences file. Pass a bare hostname (defaults to
* https://), or include http:// or https:// scheme.
*
*ARGUMENTS:
* host - Host value to use
*********************************************************/
void httpSetHostOverride(const char *host);

/*********************************************************
*NAME:          httpCreate
*PURPOSE:
* Initialises the http module.  Uses the command-line host
* override if set, otherwise reads from the [WINBOLO.NET]
* Host INI key.  Off the main thread the host an earlier
* call read is used again, because the preferences have no
* lock.  Initialises libcurl.
* Returns TRUE on success.
*********************************************************/
bool httpCreate(void);

/*********************************************************
*NAME:          httpDestroy
*PURPOSE:
* Stops the http module. Safe to call while another thread
* is inside a request: libcurl's global state is released
* here when no thread is using libcurl, and otherwise when
* the last request in flight finishes.
*********************************************************/
void httpDestroy(void);

/*********************************************************
*NAME:          httpCurlHold / httpCurlRelease
*PURPOSE:
* libcurl builds only (http.c). For code that drives libcurl
* itself instead of calling the request functions here.
* Between a hold that returned true and its release,
* libcurl's global state is set up and an httpDestroy on
* another thread will not tear it down. The module does not
* have to be started. Every true hold needs one release.
*********************************************************/
bool httpCurlHold(void);
void httpCurlRelease(void);

/*********************************************************
*NAME:          httpCurlIsUp
*PURPOSE:
* libcurl builds only (http.c). Whether libcurl's global
* state is set up. For the tests.
*********************************************************/
bool httpCurlIsUp(void);

/*********************************************************
*NAME:          httpWorkerPoolBegin
*PURPOSE:
* Creates a libcurl handle that the calling thread keeps
* between posts, so its queued posts reuse one connection
* instead of opening a new one each time. Call it on the
* WinBolo.net worker thread, from that thread. Every other
* thread keeps taking a per-call handle.
*********************************************************/
void httpWorkerPoolBegin(void);

/*********************************************************
*NAME:          httpWorkerPoolEnd
*PURPOSE:
* Destroys the kept handle and clears its owning thread.
* Call it on the same thread that called
* httpWorkerPoolBegin, once that thread has stopped
* posting.
*********************************************************/
void httpWorkerPoolEnd(void);

/*********************************************************
*NAME:          wbn_api_post
*PURPOSE:
* Low-level POST of a JSON string to a WinBolo.net API
* endpoint. Builds the full URL as <baseUrl>/api/v1/<endpoint>.
* Returns the HTTP status code, or -1 on transport error.
* On success, *response_out is a heap-allocated string that
* the caller must free. On error, *response_out may be NULL.
*
*ARGUMENTS:
* endpoint     - API path after /api/v1/ (e.g. "server/register")
* json_body    - JSON request body string
* response_out - Receives heap-allocated response string (caller frees)
*********************************************************/
int wbn_api_post(const char *endpoint, const char *json_body, char **response_out);

/*********************************************************
*NAME:          wbn_api_post_server
*PURPOSE:
* Server-scoped low-level POST. Same as wbn_api_post plus
* an Authorization: Bearer <token> header sourced from the
* in-memory bearer (set after POST server/register).
* Refuses to send (returns -1) and logs to stderr when the
* bearer is empty; no curl is invoked in that case.
*
* host sends this one request to another WinBolo.net name
* (see httpApiUrlForHost); NULL or "" uses the configured
* host. A request with a host logs a transport failure at
* debug level rather than as a warning: the server/announce
* posts that use it are expected to fail on a machine with
* no route of that address family.
*
*ARGUMENTS:
* host         - Host for this request, or NULL / "" for the
*                configured one
* endpoint     - API path after /api/v1/
* json_body    - JSON request body string
* response_out - Receives heap-allocated response string (caller frees)
*********************************************************/
int wbn_api_post_server(const char *host, const char *endpoint,
                        const char *json_body, char **response_out);

/*********************************************************
*NAME:          wbn_api_call
*PURPOSE:
* High-level JSON API call. Serializes the cJSON body,
* POSTs it to the endpoint, and parses the response.
* Returns the HTTP status code, or -1 on transport error.
* On success, *response is a parsed cJSON object that the
* caller must free with cJSON_Delete().
*
*ARGUMENTS:
* endpoint - API path after /api/v1/ (e.g. "server/register")
* body     - cJSON object for the request body
* response - Receives parsed cJSON response (caller frees)
*********************************************************/
int wbn_api_call(const char *endpoint, struct cJSON *body, struct cJSON **response);

/*********************************************************
*NAME:          wbn_api_call_server
*PURPOSE:
* Server-scoped high-level JSON API call. Same shape as
* wbn_api_call but attaches Authorization: Bearer using the
* stored server bearer. Returns -1 without invoking curl
* when the bearer is empty (no *response allocated).
*
*ARGUMENTS:
* endpoint - API path after /api/v1/
* body     - cJSON object for the request body
* response - Receives parsed cJSON response (caller frees)
*********************************************************/
int wbn_api_call_server(const char *endpoint, struct cJSON *body, struct cJSON **response);

/*********************************************************
*NAME:          wbn_api_call_bearer
*PURPOSE:
* High-level JSON API call that attaches Authorization:
* Bearer <bearerToken> when bearerToken is non-empty, and
* sends no Authorization line when it is NULL/empty. Same
* signing as wbn_api_call. Used for the client-scoped
* spectator join, which authenticates a logged-in user with
* their own token and falls back to an anonymous (unauthed)
* request otherwise.
*
*ARGUMENTS:
* endpoint    - API path after /api/v1/
* body        - cJSON object for the request body
* bearerToken - User token, or NULL/"" for an anonymous call
* response    - Receives parsed cJSON response (caller frees)
*********************************************************/
int wbn_api_call_bearer(const char *endpoint, struct cJSON *body, const char *bearerToken, struct cJSON **response);

/*********************************************************
*NAME:          httpSendLogFile
*PURPOSE:
* Uploads a log file to WinBolo.net via HTTP(S) multipart
* POST.  Returns TRUE on success.
*
*ARGUMENTS:
* fileName     - Path to the log file
* key          - Null-terminated session key string
* wantFeedback - (unused, retained for API compatibility)
*********************************************************/
bool httpSendLogFile(const char *fileName, char *key, bool wantFeedback);

/*********************************************************
*NAME:          httpSetLogUploadTimeout
*PURPOSE:
* Overrides the total timeout used by subsequent
* httpSendLogFile calls.
*
*ARGUMENTS:
* seconds - Total timeout in seconds; 0 restores the default
*********************************************************/
void httpSetLogUploadTimeout(long seconds);

/*********************************************************
*NAME:          httpSetDeadline / httpClearDeadline
*PURPOSE:
* Sets a time by which every WinBolo.net request, on any
* thread, has to be over, for a shutdown that must finish
* within a fixed time (an iOS app whose background time is
* running out). A request started afterwards gets at most
* the time left, and one started past the deadline fails at
* once. With NSURLSession (http_nsurl.m) such a request is
* not sent at all, and a request already waiting is also
* stopped at the deadline; with libcurl (http.c) only
* requests started after the call are limited.
* httpClearDeadline removes the limit.
*
*ARGUMENTS:
* msFromNow - Milliseconds from now; 0 or less means the
*             deadline has already passed
*********************************************************/
void httpSetDeadline(long msFromNow);
void httpClearDeadline(void);

/*********************************************************
*NAME:          wbn_api_get
*PURPOSE:
* Low-level GET request to a WinBolo.net API endpoint.
* Builds the full URL as <baseUrl>/api/v1/<path>.
* path may include query parameters (e.g. "logs/recent?limit=20").
* Returns the HTTP status code, or -1 on transport error.
* On success, *response_out is a heap-allocated string that
* the caller must free. On error, *response_out may be NULL.
*
*ARGUMENTS:
* path         - API path after /api/v1/ (e.g. "logs/recent?limit=20")
* response_out - Receives heap-allocated response string (caller frees)
*********************************************************/
int wbn_api_get(const char *path, char **response_out);

/*********************************************************
*NAME:          wbn_api_get_timeout
*PURPOSE:
* Like wbn_api_get, but the caller gives the total time
* limit of the request (connect and reply together) in
* place of the 30 s default, and can also give a shorter
* limit for the connect phase alone (name lookup and
* connect). For a small request whose caller must know
* soon that the server did not answer: the connect limit
* ends a request to a server that is not there, and the
* total limit leaves a slow link the rest of the time to
* deliver the reply. A request that runs out of either
* time returns -1.
*
*ARGUMENTS:
* path               - API path after /api/v1/ (e.g. "maps/60")
* response_out       - Receives heap-allocated response string
*                      (caller frees)
* timeout_ms         - Total time limit in milliseconds; 0 or
*                      less selects the default
* connect_timeout_ms - Connect phase limit in milliseconds; 0
*                      or less sets none, as wbn_api_get
*********************************************************/
int wbn_api_get_timeout(const char *path, char **response_out,
                        long timeout_ms, long connect_timeout_ms);

/*********************************************************
*NAME:          wbn_api_get_cancellable
*PURPOSE:
* Like wbn_api_get, but the caller may abort the request
* mid-flight by setting *cancel_flag to non-zero (treat as
* volatile/atomic). On cancellation the partial response is
* freed and -2 is returned. Pass cancel_flag = NULL for no
* cancellation (identical to wbn_api_get).
*
*ARGUMENTS:
* path         - API path after /api/v1/ (e.g. "logs/recent?limit=20")
* response_out - Receives heap-allocated response string (caller frees)
* cancel_flag  - Pointer to an int polled during transfer
*                (NULL = no cancellation)
*********************************************************/
int wbn_api_get_cancellable(const char *path, char **response_out,
                            volatile int *cancel_flag);

/*********************************************************
*NAME:          wbn_api_get_public
*PURPOSE:
* Like wbn_api_get, but issues an unsigned GET: no
* X-WBN-Signature / X-WBN-Timestamp headers are sent. For
* public endpoints (e.g. the games list) that take no Ed25519
* signature. Builds the full URL as <baseUrl>/api/v1/<path>
* and otherwise behaves like wbn_api_get (30s timeout, follows
* redirects, returns the HTTP status code or -1 on transport
* error; *response_out is a heap-allocated string the caller
* must free, and may be NULL on error).
*
*ARGUMENTS:
* path         - API path after /api/v1/ (e.g. "games")
* response_out - Receives heap-allocated response string (caller frees)
*********************************************************/
int wbn_api_get_public(const char *path, char **response_out);

/*********************************************************
*NAME:          wbn_api_get_public_cancellable
*PURPOSE:
* wbn_api_get_public that the caller may abort through
* *cancel_flag (-2 is then returned, as for
* wbn_api_get_cancellable) and that reports the answer's
* Retry-After in seconds through *retry_after_out: -1 when
* the answer had none, or the transport cannot read it (the
* iOS and Android ones do not). For the game search, which
* takes no signature or token and answers 429 with a
* Retry-After.
*
*ARGUMENTS:
* path            - API path after /api/v1/
* response_out    - Receives heap-allocated response string (caller frees)
* cancel_flag     - Polled during the transfer (NULL = no cancellation)
* retry_after_out - Receives Retry-After seconds or -1 (may be NULL)
*********************************************************/
int wbn_api_get_public_cancellable(const char *path, char **response_out,
                                   volatile int *cancel_flag,
                                   int *retry_after_out);

/*********************************************************
*NAME:          wbn_api_get_bearer_cancellable
*PURPOSE:
* Like wbn_api_get_cancellable, but attaches Authorization:
* Bearer <bearerToken> (the logged-in user's WBN token) in
* addition to the Ed25519 signature headers. For user-scoped
* read endpoints such as the per-user game-log list
* ("logs/mine"). Returns -1 without invoking curl when
* bearerToken is NULL/empty. On cancellation (via *cancel_flag)
* the partial response is freed and -2 is returned; pass
* cancel_flag = NULL for no cancellation. Otherwise returns the
* HTTP status code, or -1 on transport error; *response_out is a
* heap-allocated string the caller must free (may be NULL on error).
*
*ARGUMENTS:
* path         - API path after /api/v1/ (e.g. "logs/mine?page=1&limit=20")
* bearerToken  - User WBN bearer token (must be non-empty)
* response_out - Receives heap-allocated response string (caller frees)
* cancel_flag  - Pointer to an int polled during transfer
*                (NULL = no cancellation)
*********************************************************/
int wbn_api_get_bearer_cancellable(const char *path, const char *bearerToken,
                                   char **response_out, volatile int *cancel_flag);

/*********************************************************
*NAME:          wbn_prefs_get
*PURPOSE:
* GET /api/v1/prefs for the cloud preferences sync. Signs the
* timestamp + an empty body like the other v1 calls and sends
* Authorization: Bearer <bearerToken> (the user WBN token).
* Returns the HTTP status code, or -1 on transport error or
* when bearerToken is NULL/empty.
* On success, *response_out is a heap-allocated response string
* the caller must free. On error, *response_out may be NULL.
*
*ARGUMENTS:
* bearerToken  - User WBN bearer token (must be non-empty)
* response_out - Receives heap-allocated response string (caller frees)
*********************************************************/
int wbn_prefs_get(const char *bearerToken, char **response_out);

/*********************************************************
*NAME:          wbn_prefs_put
*PURPOSE:
* PUT /api/v1/prefs with json_body for the cloud preferences
* sync. Signs the timestamp + json_body and sends
* Authorization: Bearer <bearerToken> (the user WBN token).
* Returns the HTTP status code, or -1 on transport error or
* when bearerToken is NULL/empty.
* On success, *response_out is a heap-allocated response string
* the caller must free. On error, *response_out may be NULL.
*
*ARGUMENTS:
* bearerToken  - User WBN bearer token (must be non-empty)
* json_body    - JSON request body string
* response_out - Receives heap-allocated response string (caller frees)
*********************************************************/
int wbn_prefs_put(const char *bearerToken, const char *json_body,
                  char **response_out);

/*********************************************************
*NAME:          httpGetBaseUrl
*PURPOSE:
* Returns the configured WBN base URL (no trailing slash,
* e.g. "https://wbn.winbolo.net"). Returns an empty string
* before httpCreate() has succeeded.
*********************************************************/
const char *httpGetBaseUrl(void);

/*********************************************************
*NAME:          WbnProgressFn
*PURPOSE:
* Progress callback invoked periodically during a download.
* dlNow is the number of bytes transferred so far; dlTotal
* is the total expected size, or 0 when the server did not
* advertise a Content-Length. Called on the download thread,
* so implementations must be thread-safe.
*
*ARGUMENTS:
* userData - Opaque pointer passed through from the caller
* dlNow    - Bytes received so far
* dlTotal  - Total bytes expected (0 if unknown)
*********************************************************/
typedef void (*WbnProgressFn)(void *userData, int64_t dlNow, int64_t dlTotal);

/*********************************************************
*NAME:          wbn_api_download
*PURPOSE:
* Downloads a file from WBN to disk. Builds the full URL
* as <baseUrl>/api/v1/<path>.
* Returns the HTTP status code, or -1 on transport error.
*
*ARGUMENTS:
* path      - API path after /api/v1/ (e.g. "logs/<key>/download")
* dest_path - Local filesystem path to write the file to
*********************************************************/
int wbn_api_download(const char *path, const char *dest_path);

/*********************************************************
*NAME:          wbn_api_download_progress
*PURPOSE:
* Like wbn_api_download, but reports transfer progress via
* progressFn as bytes arrive. Pass progressFn = NULL for no
* reporting (identical to wbn_api_download).
*
* The caller may abort the transfer mid-flight by setting
* *cancel_flag to non-zero (treat as volatile/atomic);
* in that case the partial file is removed and -2 returned.
*
*ARGUMENTS:
* path             - API path after /api/v1/
* dest_path        - Local filesystem path to write the file to
* progressFn       - Progress callback, or NULL
* progressUserData - Opaque pointer passed to progressFn
* cancel_flag      - Pointer to an int polled during transfer
*                    (NULL = no cancellation)
*********************************************************/
int wbn_api_download_progress(const char *path, const char *dest_path,
                              WbnProgressFn progressFn, void *progressUserData,
                              volatile int *cancel_flag);

/*********************************************************
*NAME:          wbn_api_download_to_memory
*PURPOSE:
* Downloads a file from WBN into a heap-allocated memory
* buffer. Builds the full URL as <baseUrl>/api/v1/<path>.
* Returns the HTTP status code, or -1 on transport error.
* On success, *data_out receives the buffer and *size_out
* receives its length. Caller must free *data_out.
*
*ARGUMENTS:
* path     - API path after /api/v1/ (e.g. "logs/<key>/download")
* data_out - Receives heap-allocated buffer (caller frees)
* size_out - Receives buffer size in bytes
*********************************************************/
int wbn_api_download_to_memory(const char *path, uint8_t **data_out, size_t *size_out);

/*********************************************************
*NAME:          wbn_api_download_to_memory_progress
*PURPOSE:
* Like wbn_api_download_to_memory, but reports transfer
* progress via progressFn as bytes arrive. Pass progressFn
* = NULL for no reporting.
*
* The caller may abort the transfer mid-flight by setting
* *cancel_flag to non-zero (treat as volatile/atomic);
* in that case any partial buffer is freed and -2 returned.
*
* maxBytes bounds the buffer. The far end decides how many
* bytes arrive, so a caller fetching something with a known
* largest legitimate size should pass it: a response that
* passes the ceiling stops there and the call fails with -1
* rather than growing the buffer to whatever was sent.
* 0 means no ceiling, which is only right where nothing
* about the response bounds it.
*
*ARGUMENTS:
* path             - API path after /api/v1/
* data_out         - Receives heap-allocated buffer (caller frees)
* size_out         - Receives buffer size in bytes
* maxBytes         - Largest response to accept, or 0 for no limit
* progressFn       - Progress callback, or NULL
* progressUserData - Opaque pointer passed to progressFn
* cancel_flag      - Pointer to an int polled during transfer
*                    (NULL = no cancellation)
*********************************************************/
int wbn_api_download_to_memory_progress(const char *path,
                                        uint8_t **data_out, size_t *size_out,
                                        size_t maxBytes,
                                        WbnProgressFn progressFn,
                                        void *progressUserData,
                                        volatile int *cancel_flag);

/*********************************************************
*NAME:          wbn_api_download_to_memory_cancellable
*PURPOSE:
* Like wbn_api_download_to_memory, but the caller can abort
* the transfer mid-flight by setting *cancel_flag to a
* non-zero value (atomic int). Returns -2 on cancel,
* otherwise the HTTP status code or -1 on transport error.
* On success, *data_out / *size_out are populated as in the
* non-cancellable variant; on any non-200 outcome they are
* left as NULL/0 and any partial buffer is freed.
*
*ARGUMENTS:
* path        - API path after /api/v1/
* data_out    - Receives heap-allocated buffer (caller frees)
* size_out    - Receives buffer size in bytes
* cancel_flag - Pointer to an int polled during transfer
*               (treat as volatile/atomic). NULL = no cancel.
*********************************************************/
int wbn_api_download_to_memory_cancellable(const char *path,
                                            uint8_t **data_out,
                                            size_t *size_out,
                                            volatile int *cancel_flag);

/*********************************************************
*NAME:          httpSetAltIpAddress
*PURPOSE:
* Sets the local interface/IP for libcurl to bind to when
* connecting (maps to CURLOPT_INTERFACE).  Pass an IP
* address, interface name, or hostname.
*
*ARGUMENTS:
* iptoset - Interface to bind to
*********************************************************/
void httpSetAltIpAddress(char *iptoset);

#if defined(WBN_HTTP_NSURL) || defined(WBN_HTTP_JNI)
/*********************************************************
*NAME:          httpGetUrlToMemory
*PURPOSE:
* NSURLSession build (http_nsurl.m) and Android build
* (http_jni.c) only; WBN_HTTP_NSURL / WBN_HTTP_JNI is
* defined by that build's winbolonet_core for everything
* that links it. A plain GET of a full URL: no /api/v1/
* prefix, no signature and no bearer. Follows redirects.
* For a caller that would otherwise reach for libcurl
* directly, such as the news popup's image cache. On a 200
* answer *data_out / *size_out receive the body (caller
* frees); otherwise they are left NULL/0. Returns the HTTP
* status code, or -1 on a transport error, a malformed URL,
* or a body larger than maxBytes.
*
*ARGUMENTS:
* url        - Full https:// URL (the iOS and Android modules
*              refuse any other scheme; the desktop's ATS-free
*              libcurl path is never given one)
* data_out   - Receives heap-allocated buffer (caller frees)
* size_out   - Receives buffer size in bytes
* maxBytes   - Largest response to accept, or 0 for no limit
* timeout_ms - Total time limit in milliseconds
*********************************************************/
int httpGetUrlToMemory(const char *url, uint8_t **data_out, size_t *size_out,
                       size_t maxBytes, long timeout_ms);
#endif

#endif /* __HTTP_H */
