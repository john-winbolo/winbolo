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
*Name:          winbolonetThread
*Filename:      winbolonetThread.c
*Author:        John Morrison
*Creation Date: 16/02/03
*Last Modified: 30/03/26
*Purpose:
*  WinBolo.net Thread manager - Queues JSON API requests
*  to avoid blocking the game loop
*********************************************************/

#ifdef _WIN32
/* Windows path: HANDLE and DWORD come via WinSock2.h → windows.h in global.h */
#else
#include <SDL3/SDL.h>
typedef SDL_Mutex *HANDLE;
/* DWORD is now uint32_t from platform_types.h — no local typedef needed */
#endif
/* The wake is an SDL semaphore on every platform, including the Windows
 * path above, which otherwise uses Win32 primitives. */
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_atomic.h>   /* SDL_SpinLock, for the key below */
#include <SDL3/SDL_timer.h>    /* SDL_GetTicks, for the drain deadline */
#include <string.h>
#include <stdlib.h>
#include "global.h"
#include "http.h"
#include "cJSON.h"
#include "../common/wb_log.h"
#include "winbolonet_core.h"   /* WINBOLONET_KEY_LEN */
#include "winbolonetthread.h"

HANDLE hWbnMutexHandle = NULL;

/* The session key, defined in winbolonet_core.c. The tick writes it when a
 * register's result is applied and the worker reads it when a keyed job
 * fires, so both go through wbnKeyLock below. A spinlock rather than the
 * queue mutex: it exists before the thread does, and a key can be set with
 * no thread running. */
extern char winboloNetServerKey[WINBOLONET_KEY_LEN];
static SDL_SpinLock wbnKeyLock = 0;
#ifdef _WIN32
  HANDLE hWbnThread;
  DWORD wbnThreadID;
#else
  SDL_Thread *hWbnThread;
#endif

wbnList wbnProcessing;
wbnList wbnWaiting;
bool wbnShouldRun;
bool wbnFinished;

/* Signalled when a request is queued and when the stop flag is set, so the
 * loop below picks a post up as it arrives rather than at the end of its
 * next wait, and shutdown does not have to wait one out. */
static SDL_Semaphore *wbnWake = NULL;

/* One finished job's reply, waiting for the thread that asked for it. Held
 * oldest first so a drain hands them over in the order they completed. */
typedef struct wbnResultObj *wbnResult;
struct wbnResultObj {
  wbnResult next;
  uint32_t  id;
  uint8_t   kind;
  int       status;
  char     *response;  /* Heap, and NULL when the post never sent */
};

static wbnResult wbnResults = NULL;      /* Oldest */
static wbnResult wbnResultsTail = NULL;  /* Newest */
static int wbnResultCount = 0;

/* Set while a job is out of the queue and being posted, so a drain does not
 * read an empty queue with a post still in flight. */
static bool wbnJobInFlight = FALSE;

/* NONE jobs queued and not yet sent, against WBN_WAITING_NONE_MAX. */
static int  wbnWaitingNone = 0;
static bool wbnWaitingNoneWarned = FALSE;  /* one warning per fill */

/* Job ids, handed out under the mutex below. Never 0, which is what a
 * caller reads as "not queued", and not reset by a create, so an id names
 * the same job for the life of the process. */
static uint32_t wbnNextJobId = 1;

/* Defined below beside the rest of the job handling. winbolonetThreadDestroy
   comes first in the file and empties the queues with it. */
static void freeJob(wbnList job);

/*********************************************************
*NAME:          wbnQueueLock
*PURPOSE:
*  Takes the mutex that covers the request queues, the
*  results list, the in-flight flag and the id counter.
*********************************************************/
static void wbnQueueLock(void) {
#ifdef _WIN32
  WaitForSingleObject(hWbnMutexHandle, INFINITE);
#else
  SDL_LockMutex(hWbnMutexHandle);
#endif
}

/*********************************************************
*NAME:          wbnQueueUnlock
*PURPOSE:
*  Releases the mutex wbnQueueLock took.
*********************************************************/
static void wbnQueueUnlock(void) {
#ifdef _WIN32
  ReleaseMutex(hWbnMutexHandle);
#else
  SDL_UnlockMutex(hWbnMutexHandle);
#endif
}

/*********************************************************
*NAME:          wbnSleep
*PURPOSE:
*  The wait between checks in the spins below.
*********************************************************/
static void wbnSleep(void) {
#ifdef _WIN32
  Sleep(WBN_SHUTDOWN_SLEEP_TIME);
#else
  SDL_Delay(WBN_SHUTDOWN_SLEEP_TIME);
#endif
}

/*********************************************************
*NAME:          winbolonetThreadCreate
*PURPOSE:
*  Creates the winbolonet update thread. Returns success.
*  Reports success and changes nothing when the thread is
*  already running.
*********************************************************/
bool winbolonetThreadCreate(void) {
  bool returnValue;        /* Value to return */
#ifdef _WIN32
  char name[FILENAME_MAX]; /* Used in Mutex creation */
#endif

  /* Already up. The session boundary drains the worker instead of
     destroying it, so the create after the first server/register is the
     only one; a second create would orphan the running thread, leak its
     mutex and semaphore, and drop whatever was queued. */
  if (hWbnMutexHandle != NULL) {
    return TRUE;
  }

  returnValue = TRUE;
  wbnProcessing = NULL;
  wbnWaiting = NULL;
  wbnResults = NULL;
  wbnResultsTail = NULL;
  wbnResultCount = 0;
  wbnJobInFlight = FALSE;
  wbnWaitingNone = 0;
  wbnWaitingNoneWarned = FALSE;
  wbnShouldRun = TRUE;
  wbnFinished = FALSE;

  wbnWake = SDL_CreateSemaphore(0);
  if (wbnWake == NULL) {
    /* Clear the flag before returning: enqueueJob reads it as "there is
       a queue to link into", and there is not. */
    wbnShouldRun = FALSE;
    return FALSE;
  }

#ifdef _WIN32
  sprintf(name, "%s%d", "WBNUPDATE", GetTickCount());
  hWbnMutexHandle = CreateMutex(NULL, FALSE, (LPCTSTR ) name);
#else
  hWbnMutexHandle = SDL_CreateMutex();
#endif
  if (hWbnMutexHandle == NULL) {
    returnValue = FALSE;
  }

  /* create thread and run */
#ifdef _WIN32
  if (returnValue == TRUE) {
    hWbnThread = CreateThread((LPSECURITY_ATTRIBUTES) NULL, 0, (LPTHREAD_START_ROUTINE) winbolonetThreadRun, 0, 0, &wbnThreadID);
    if (hWbnThread == NULL) {
      CloseHandle(hWbnMutexHandle);
      hWbnMutexHandle = NULL;
      returnValue = FALSE;
    }
  }
#else
  if (returnValue == TRUE) {
    hWbnThread = SDL_CreateThread(winbolonetThreadRun, "WbnUpdate", NULL);
    if (hWbnThread  == NULL) {
      SDL_DestroyMutex(hWbnMutexHandle);
      hWbnMutexHandle = NULL;
      returnValue = FALSE;
    }
  }
#endif

  if (returnValue == FALSE) {
    SDL_DestroySemaphore(wbnWake);
    wbnWake = NULL;
    wbnShouldRun = FALSE;
  }

  return returnValue;
}

/*********************************************************
*NAME:          winbolonetThreadDrainFor
*PURPOSE:
*  Waits until every queued request has been sent, leaving
*  the thread running and taking nothing on. A session
*  boundary uses this where it used to destroy the thread,
*  so the worker keeps its pooled connection across a round.
*  Returns at once when nothing is queued, and when no
*  thread was ever created.
*
*  maxMs bounds the wait: once it has elapsed the call
*  returns with the rest of the queue still there, for a
*  caller that cannot sit behind an unreachable WinBolo.net.
*  Each post can take up to 35s, so an unbounded wait is a
*  wait for as many of those as are queued. 0 means no
*  deadline.
*
*RETURNS:
*  TRUE when the queue was emptied, FALSE when the deadline
*  passed first.
*
*ARGUMENTS:
* maxMs - Milliseconds to wait, or 0 for no deadline
*********************************************************/
bool winbolonetThreadDrainFor(uint32_t maxMs) {
  bool busy;
  uint64_t deadline = 0;

  if (hWbnMutexHandle == NULL) {
    return TRUE;
  }
  if (maxMs > 0) {
    deadline = SDL_GetTicks() + (uint64_t)maxMs;
  }

  /* The wake goes out before the wait: the loop parks on the semaphore
     between passes, so a queue handed to it a moment ago would otherwise
     sit there until the end of that wait. */
  if (wbnWake != NULL) {
    SDL_SignalSemaphore(wbnWake);
  }

  /* Wait for all events to be sent... The check is under the mutex because
     that is where the worker moves the queues and raises the in-flight
     flag, not because the unlocked read this replaces was misreading:
     the sleep in the loop stopped the compiler holding the values in a
     register, and this path has never been seen to return early. */
  for (;;) {
    wbnQueueLock();
    busy = (wbnProcessing != NULL || wbnWaiting != NULL ||
            wbnJobInFlight == TRUE);
    wbnQueueUnlock();
    if (busy == FALSE) {
      return TRUE;
    }
    if (deadline != 0 && SDL_GetTicks() >= deadline) {
      WB_LOG_WARN(WB_LOG_CAT_NET,
                  "WinBolo.net drain gave up after %u ms with posts still "
                  "queued", (unsigned int)maxMs);
      return FALSE;
    }
    wbnSleep();
  }
}

/*********************************************************
*NAME:          winbolonetThreadDrain
*PURPOSE:
*  winbolonetThreadDrainFor with no deadline: waits for the
*  whole queue however long it takes.
*********************************************************/
void winbolonetThreadDrain(void) {
  winbolonetThreadDrainFor(0);
}

/*********************************************************
*NAME:          winbolonetThreadDestroy
*PURPOSE:
*  Destroys the WBN update thread.
*********************************************************/
void winbolonetThreadDestroy(void) {
  wbnList del;      /* Use to delete our queues */
  wbnResult delRes; /* Use to delete any undrained results */
#ifdef _WIN32
  DWORD val = 0;    /* Thread Exit Value for WIN32 */
#endif

  if (hWbnMutexHandle != NULL) {
    winbolonetThreadDrain();

    /* Wait for current to finish. The wake goes out after the flag so a
       loop parked on the semaphore returns now rather than at the end of
       its timeout. */
    wbnShouldRun = FALSE;
    if (wbnWake != NULL) {
      SDL_SignalSemaphore(wbnWake);
    }
    while (wbnFinished == FALSE) {
      wbnSleep();
    }

    /* End Thread */
#ifdef _WIN32
    WaitForSingleObject(hWbnThread, WBN_WAIT_THREAD_EXIT);
    GetExitCodeThread(hWbnThread, &val);
    if (val == STILL_ACTIVE) {
      TerminateThread(hWbnThread, 0);
    }

    CloseHandle(hWbnThread);
#else
    SDL_WaitThread(hWbnThread, NULL);
#endif

    /* Free our list queues */
    wbnQueueLock();

    while (NonEmpty(wbnProcessing)) {
      del = wbnProcessing;
      wbnProcessing = wbnProcessing->next;
      freeJob(del);
    }
    while (NonEmpty(wbnWaiting)) {
      del = wbnWaiting;
      wbnWaiting = wbnWaiting->next;
      freeJob(del);
    }

    /* And any result nobody came back for, so the thread leaves nothing
       behind for a later session to find. */
    while (wbnResults != NULL) {
      delRes = wbnResults;
      wbnResults = wbnResults->next;
      free(delRes->response);
      Dispose(delRes);
    }
    wbnResultsTail = NULL;
    wbnResultCount = 0;
    wbnJobInFlight = FALSE;
    wbnWaitingNone = 0;
    wbnWaitingNoneWarned = FALSE;

#ifdef _WIN32
    ReleaseMutex(hWbnMutexHandle);
    CloseHandle(hWbnMutexHandle);
#else
    SDL_UnlockMutex(hWbnMutexHandle);
    SDL_DestroyMutex(hWbnMutexHandle);
#endif

    hWbnMutexHandle = NULL;
  }

  /* After the join above: nothing is left to wait on it. */
  if (wbnWake != NULL) {
    SDL_DestroySemaphore(wbnWake);
    wbnWake = NULL;
  }
}


/*********************************************************
*NAME:          newJob
*PURPOSE:
*  Allocates a job of the given kind with every field of
*  both shapes cleared, so whichever one the caller fills
*  in, the other reads as absent and freeJob has nothing to
*  free that was never set.
*********************************************************/
static wbnList newJob(uint8_t kind) {
  wbnList add;

  New(add);
  add->next = NULL;
  add->id = 0;
  add->kind = kind;
  add->endpoint[0] = '\0';
  add->json_body = NULL;
  add->needs_bearer = FALSE;
  add->stamp_server_key = FALSE;
  add->host[0] = '\0';
  add->file_name = NULL;
  add->upload_key = NULL;
  return add;
}

/*********************************************************
*NAME:          freeJob
*PURPOSE:
*  Frees a job and everything it holds. free ignores a NULL,
*  so the fields the job's kind never used cost nothing.
*********************************************************/
static void freeJob(wbnList job) {
  free(job->json_body);
  free(job->file_name);
  free(job->upload_key);
  Dispose(job);
}

/*********************************************************
*NAME:          linkJob
*PURPOSE:
*  Gives a job its id, links it onto the waiting queue and
*  wakes the worker. Returns the id. Shared by every
*  enqueue, so an id is handed out in one place.
*********************************************************/
static uint32_t linkJob(wbnList add) {
  uint32_t id;

  wbnQueueLock();
  id = wbnNextJobId;
  wbnNextJobId++;
  if (wbnNextJobId == 0) {
    /* Wrapped. 0 is the refusal answer, so it is not an id. */
    wbnNextJobId = 1;
  }
  add->id = id;
  add->next = wbnWaiting;
  wbnWaiting = add;
  if (add->kind == WBN_JOB_NONE) {
    wbnWaitingNone++;
  }
  wbnQueueUnlock();

  /* After the mutex is released: the loop wakes, takes the mutex and swaps
     the queue, so signalling under it would only make it wait. */
  if (wbnWake != NULL) {
    SDL_SignalSemaphore(wbnWake);
  }
  return id;
}

/*********************************************************
*NAME:          enqueueJob
*PURPOSE:
*  Shared queue-add. needs_bearer chooses between the
*  bare wbn_api_post and the bearer-bearing
*  wbn_api_post_server at thread-fire time; kind decides
*  whether the reply is kept for the caller.
*  Returns the job's id, or 0 when the worker is not running
*  and nothing was taken. The answer is the one the caller
*  acts on, so it is given by the call that would have
*  queued the work rather than by a separate question asked
*  beforehand. host is NULL for the configured host.
*********************************************************/
static uint32_t enqueueJob(const char *host, const char *endpoint,
                           const char *json_body,
                           bool needs_bearer, bool stamp_server_key,
                           uint8_t kind) {
  wbnList add;

  if (wbnShouldRun != TRUE) {
    return 0;
  }
  add = newJob(kind);
  strncpy(add->endpoint, endpoint, sizeof(add->endpoint) - 1);
  add->endpoint[sizeof(add->endpoint) - 1] = '\0';
  if (host != NULL) {
    strncpy(add->host, host, sizeof(add->host) - 1);
    add->host[sizeof(add->host) - 1] = '\0';
  }
  add->json_body = strdup(json_body);
  add->needs_bearer = needs_bearer;
  add->stamp_server_key = stamp_server_key;
  return linkJob(add);
}

/*********************************************************
*NAME:          winbolonetThreadSetServerKey
*PURPOSE:
*  Writes winboloNetServerKey under the key lock. The
*  worker reads it under the same lock when a keyed job
*  fires (see stampServerKey below).
*********************************************************/
void winbolonetThreadSetServerKey(const char *key) {
  SDL_LockSpinlock(&wbnKeyLock);
  if (key == NULL || key[0] == '\0') {
    winboloNetServerKey[0] = '\0';
  } else {
    strncpy(winboloNetServerKey, key, WINBOLONET_KEY_LEN - 1);
    winboloNetServerKey[WINBOLONET_KEY_LEN - 1] = '\0';
  }
  SDL_UnlockSpinlock(&wbnKeyLock);
}

/*********************************************************
*NAME:          stampServerKey
*PURPOSE:
*  Returns a heap copy of json_body with "server_key" set
*  to the key that is current now, or NULL when the body
*  does not parse as a JSON object, in which case the
*  caller posts the body as it was queued. Runs on the
*  worker at fire time.
*********************************************************/
static char *stampServerKey(const char *json_body) {
  char key[WINBOLONET_KEY_LEN];
  cJSON *body;
  char *out;

  body = cJSON_Parse(json_body);
  if (body == NULL || !cJSON_IsObject(body)) {
    cJSON_Delete(body);
    return NULL;
  }
  SDL_LockSpinlock(&wbnKeyLock);
  strncpy(key, winboloNetServerKey, WINBOLONET_KEY_LEN - 1);
  key[WINBOLONET_KEY_LEN - 1] = '\0';
  SDL_UnlockSpinlock(&wbnKeyLock);
  /* Replace rather than add, so a caller that stamped one itself is not
     sent with two. */
  cJSON_DeleteItemFromObject(body, "server_key");
  cJSON_AddStringToObject(body, "server_key", key);
  out = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  return out;
}

/*********************************************************
*NAME:          wbnBacklogRefuses
*PURPOSE:
*  Answers whether the waiting queue already holds
*  WBN_WAITING_NONE_MAX fire-and-forget posts, in which case
*  another one is refused and the caller takes its FALSE
*  path. Warns once per fill rather than once per refusal:
*  the callers that fill it are per-tick.
*
*ARGUMENTS:
* endpoint - The endpoint being refused, for the warning
*********************************************************/
static bool wbnBacklogRefuses(const char *endpoint) {
  bool full;
  bool warn = FALSE;

  /* No thread, no queue and no mutex: the enqueue behind this refuses on
     its own, so there is nothing to count and no lock to take. */
  if (wbnShouldRun != TRUE) {
    return FALSE;
  }

  wbnQueueLock();
  full = (wbnWaitingNone >= WBN_WAITING_NONE_MAX);
  if (full) {
    if (wbnWaitingNoneWarned != TRUE) {
      wbnWaitingNoneWarned = TRUE;
      warn = TRUE;
    }
  } else {
    wbnWaitingNoneWarned = FALSE;
  }
  wbnQueueUnlock();

  if (warn) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "WinBolo.net queue full at %d posts; refusing %s and further "
                "posts until it drains", WBN_WAITING_NONE_MAX, endpoint);
  }
  return full;
}

/*********************************************************
*NAME:          winbolonetThreadAddRequest
*PURPOSE:
*  Adds a JSON API request to the background queue.
*  The json_body string is copied internally.
*********************************************************/
bool winbolonetThreadAddRequest(const char *endpoint, const char *json_body) {
  if (wbnBacklogRefuses(endpoint)) {
    return FALSE;
  }
  return enqueueJob(NULL, endpoint, json_body, FALSE, FALSE, WBN_JOB_NONE) != 0;
}

/*********************************************************
*NAME:          winbolonetThreadAddServerRequest
*PURPOSE:
*  Adds a JSON API request to the background queue, flagged
*  to send through wbn_api_post_server so the thread attaches
*  the Authorization: Bearer header at fire time.
*********************************************************/
bool winbolonetThreadAddServerRequest(const char *endpoint, const char *json_body) {
  if (wbnBacklogRefuses(endpoint)) {
    return FALSE;
  }
  return enqueueJob(NULL, endpoint, json_body, TRUE, FALSE, WBN_JOB_NONE) != 0;
}

/*********************************************************
*NAME:          winbolonetThreadAddServerKeyedRequest
*PURPOSE:
*  As winbolonetThreadAddServerRequest, with "server_key"
*  added to the body by the worker when the job fires.
*********************************************************/
bool winbolonetThreadAddServerKeyedRequest(const char *endpoint,
                                           const char *json_body) {
  if (wbnBacklogRefuses(endpoint)) {
    return FALSE;
  }
  return enqueueJob(NULL, endpoint, json_body, TRUE, TRUE, WBN_JOB_NONE) != 0;
}

/*********************************************************
*NAME:          winbolonetThreadAddHostedServerRequest
*PURPOSE:
*  As winbolonetThreadAddServerRequest, sent to host rather
*  than the configured WinBolo.net host. Counted against the
*  backlog cap like every other fire-and-forget post.
*********************************************************/
bool winbolonetThreadAddHostedServerRequest(const char *host,
                                            const char *endpoint,
                                            const char *json_body) {
  if (host == NULL || host[0] == '\0') {
    return FALSE;
  }
  if (wbnBacklogRefuses(endpoint)) {
    return FALSE;
  }
  return enqueueJob(host, endpoint, json_body, TRUE, FALSE, WBN_JOB_NONE) != 0;
}

/*********************************************************
*NAME:          winbolonetThreadAddSessionRequest
*PURPOSE:
*  As winbolonetThreadAddServerKeyedRequest, for a post the
*  round transition cannot do without: server/quit and the
*  forced server/update flush sent from the tick before it.
*  The backlog cap does not apply, so FALSE means one thing:
*  the worker is not running and the caller has to send the
*  post itself.
*********************************************************/
bool winbolonetThreadAddSessionRequest(const char *endpoint,
                                       const char *json_body) {
  return enqueueJob(NULL, endpoint, json_body, TRUE, TRUE, WBN_JOB_NONE) != 0;
}

/*********************************************************
*NAME:          winbolonetThreadAddGameOver
*PURPOSE:
*  Queues a finished round's server/game_over. Outside the
*  backlog cap, as the quit behind it is: FALSE means the
*  worker is not running.
*********************************************************/
bool winbolonetThreadAddGameOver(const char *json_body) {
  if (json_body == NULL) {
    return FALSE;
  }
  return enqueueJob(NULL, "server/game_over", json_body, TRUE, TRUE,
                    WBN_JOB_GAME_OVER) != 0;
}

/*********************************************************
*NAME:          winbolonetThreadAddJob
*PURPOSE:
*  Adds a request whose reply is kept for the caller.
*  Returns the job id, or 0 when nothing was taken.
*********************************************************/
uint32_t winbolonetThreadAddJob(const char *endpoint, const char *json_body,
                                bool needs_bearer, uint8_t kind) {
  return enqueueJob(NULL, endpoint, json_body, needs_bearer, FALSE, kind);
}

/*********************************************************
*NAME:          winbolonetThreadAddUpload
*PURPOSE:
*  Adds the round-log upload to the background queue.
*  Returns the job id, or 0 when nothing was taken.
*********************************************************/
uint32_t winbolonetThreadAddUpload(const char *fileName, const char *key) {
  wbnList add;

  if (wbnShouldRun != TRUE || fileName == NULL || key == NULL) {
    return 0;
  }
  add = newJob(WBN_JOB_UPLOAD);
  add->file_name = strdup(fileName);
  add->upload_key = strdup(key);
  return linkJob(add);
}

/*********************************************************
*NAME:          pushResult
*PURPOSE:
*  Links one finished job's reply onto the results list,
*  newest last. Takes over the response buffer. Called by
*  the worker; the list is handed out by
*  winbolonetThreadDrainResults on the caller's thread.
*********************************************************/
static void pushResult(uint32_t id, uint8_t kind, int status, char *response) {
  wbnResult add;
  wbnResult drop = NULL;

  New(add);
  if (add == NULL) {
    free(response);
    return;
  }
  add->next = NULL;
  add->id = id;
  add->kind = kind;
  add->status = status;
  add->response = response;

  wbnQueueLock();
  if (wbnResultCount >= WBN_MAX_RESULTS) {
    /* Nobody is draining. Drop the oldest rather than grow without bound;
       the freeing and the log line are outside the mutex below. */
    drop = wbnResults;
    wbnResults = drop->next;
    if (wbnResults == NULL) {
      wbnResultsTail = NULL;
    }
    wbnResultCount--;
  }
  if (wbnResultsTail != NULL) {
    wbnResultsTail->next = add;
  } else {
    wbnResults = add;
  }
  wbnResultsTail = add;
  wbnResultCount++;
  wbnQueueUnlock();

  if (drop != NULL) {
    WB_LOG_WARN(WB_LOG_CAT_NET,
                "WinBolo.net results full at %d, dropped job %u kind %u",
                WBN_MAX_RESULTS, (unsigned int)drop->id,
                (unsigned int)drop->kind);
    free(drop->response);
    Dispose(drop);
  }
}

/*********************************************************
*NAME:          winbolonetThreadDrainResults
*PURPOSE:
*  Hands every completed job's result to handler on the
*  calling thread, oldest first, and frees it.
*********************************************************/
void winbolonetThreadDrainResults(WbnResultHandler handler, void *ctx) {
  wbnResult list;
  wbnResult item;

  if (hWbnMutexHandle == NULL) {
    return;
  }

  /* Take the whole list and let go of the mutex before anything is
     dispatched: a handler runs server code that takes locks of its own,
     and the worker must not be held off behind it. */
  wbnQueueLock();
  list = wbnResults;
  wbnResults = NULL;
  wbnResultsTail = NULL;
  wbnResultCount = 0;
  wbnQueueUnlock();

  while (list != NULL) {
    item = list;
    list = list->next;
    if (handler != NULL) {
      handler(item->id, item->kind, item->status, item->response, ctx);
    }
    free(item->response);
    Dispose(item);
  }
}

/*********************************************************
*NAME:          fireRequest
*PURPOSE:
*  Posts one queued request and returns its status. The
*  reply goes to response_out when the caller wants it, and
*  is freed here when it does not — no caller of a
*  WBN_JOB_NONE endpoint reads one — so a failure is
*  reported here instead. host is the job's own host, empty
*  for the configured one; a failed post to a host of its
*  own is logged at debug level, since the per-family names
*  are expected to fail on a machine with no route of that
*  family.
*********************************************************/
static int fireRequest(const char *host, const char *endpoint,
                       const char *json_body,
                       bool needs_bearer, char **response_out) {
  char *resp = NULL;
  int status;

  if (needs_bearer) {
    status = wbn_api_post_server(host, endpoint, json_body, &resp);
  } else {
    status = wbn_api_post(endpoint, json_body, &resp);
  }
  if (status < 200 || status > 299) {
    if (host[0] != '\0') {
      WB_LOG_DEBUG(WB_LOG_CAT_NET, "WinBolo.net %s to %s failed: HTTP %d",
                   endpoint, host, status);
    } else {
      WB_LOG_WARN(WB_LOG_CAT_NET, "WinBolo.net %s failed: HTTP %d", endpoint, status);
    }
  }
  if (response_out != NULL) {
    *response_out = resp;
  } else {
    free(resp);
  }
  return status;
}

/*********************************************************
*NAME:          runUpload
*PURPOSE:
*  Sends one round-log upload. The job itself is the
*  caller's to free.
*********************************************************/
static void runUpload(wbnList job) {
  /* httpSendLogFile takes the key as char * — the signature predates this,
     and the copy handed to it is the job's own. It opens a handle of its
     own rather than the worker's pooled one, which is where the multipart
     upload has always run from. */
  if (httpSendLogFile(job->file_name, job->upload_key, FALSE) != TRUE) {
    WB_LOG_WARN(WB_LOG_CAT_NET, "WinBolo.net log upload of %s failed",
                job->file_name);
  }
}

/*********************************************************
*NAME:          runJob
*PURPOSE:
*  Posts one job, keeping the reply when its kind asks for
*  one. The job itself is the caller's to free.
*********************************************************/
static void runJob(wbnList job) {
  char *resp = NULL;
  char *stamped = NULL;
  const char *body;
  int status;

  if (job->kind == WBN_JOB_UPLOAD) {
    /* No result: nothing reads the outcome of an upload, and one that
       nobody drains would sit against the results cap and push out a
       result that is read. The failure is logged in runUpload. */
    runUpload(job);
    return;
  }
  body = job->json_body;
  if (job->stamp_server_key) {
    stamped = stampServerKey(job->json_body);
    if (stamped != NULL) {
      body = stamped;
    } else {
      WB_LOG_WARN(WB_LOG_CAT_NET,
                  "WinBolo.net %s body is not a JSON object; sent unkeyed",
                  job->endpoint);
    }
  }
  if (job->kind == WBN_JOB_NONE) {
    fireRequest(job->host, job->endpoint, body, job->needs_bearer, NULL);
    free(stamped);
    return;
  }
  if (job->kind == WBN_JOB_GAME_OVER) {
    /* One more post when the first got no reply or a 5xx, and none after a
       4xx, whose answer would be the same. Both happen here, before the
       worker takes the next job: that is the session's quit, and
       WinBolo.net refuses a result that arrives after it. No result is
       kept: nobody reads one, and the failure is logged in fireRequest. */
    status = fireRequest(job->host, job->endpoint, body, job->needs_bearer, NULL);
    if (status < 0 || status >= 500) {
      WB_LOG_WARN(WB_LOG_CAT_NET, "WinBolo.net %s: posting once more",
                  job->endpoint);
      status = fireRequest(job->host, job->endpoint, body, job->needs_bearer,
                           NULL);
      if (status < 200 || status > 299) {
        WB_LOG_WARN(WB_LOG_CAT_NET,
                    "WinBolo.net %s: the round's result was not recorded",
                    job->endpoint);
      }
    }
    free(stamped);
    return;
  }
  status = fireRequest(job->host, job->endpoint, body, job->needs_bearer, &resp);
  free(stamped);
  pushResult(job->id, job->kind, status, resp);
}

/*********************************************************
*NAME:          takeOldestJob
*PURPOSE:
*  Unlinks the oldest queued job and returns it, or NULL
*  when there is nothing to send. Takes the waiting queue
*  over when the processing one runs out. Raises the
*  in-flight flag with the job still to post, so a drain
*  waiting on the queue does not read it as empty.
*********************************************************/
static wbnList takeOldestJob(void) {
  wbnList job = NULL;
  wbnList prev;
  wbnList q;

  wbnQueueLock();
  if (wbnProcessing == NULL) {
    wbnProcessing = wbnWaiting;
    wbnWaiting = NULL;
  }
  if (wbnProcessing != NULL) {
    if (wbnProcessing->next == NULL) {
      /* Only one entry */
      job = wbnProcessing;
      wbnProcessing = NULL;
    } else {
      /* An enqueue links at the head, so the last entry is the oldest. */
      prev = wbnProcessing;
      q = wbnProcessing;
      while (q->next != NULL) {
        prev = q;
        q = q->next;
      }
      prev->next = NULL;
      job = q;
    }
    job->next = NULL;
    wbnJobInFlight = TRUE;
  }
  wbnQueueUnlock();
  return job;
}

/*********************************************************
*NAME:          finishedJob
*PURPOSE:
*  Frees a job that has been posted and lowers the
*  in-flight flag.
*********************************************************/
static void finishedJob(wbnList job) {
  uint8_t kind = job->kind;

  freeJob(job);

  wbnQueueLock();
  wbnJobInFlight = FALSE;
  if (kind == WBN_JOB_NONE && wbnWaitingNone > 0) {
    wbnWaitingNone--;
  }
  wbnQueueUnlock();
}

/*********************************************************
*NAME:          winbolonetThreadRun
*PURPOSE:
*  The background thread run method. Processes queued
*  JSON API requests via wbn_api_post.
*********************************************************/
int winbolonetThreadRun(void *data) {
  (void)data;
  wbnList job;

  /* One libcurl handle for the life of this thread, so the queued posts
   * below reuse a connection instead of opening one each time. */
  httpWorkerPoolBegin();

  while (wbnShouldRun == TRUE) {

    /* Oldest first, one at a time. The stop flag is read before each job is
       unlinked, so a stop leaves the rest of the queue where
       winbolonetThreadDestroy frees it. */
    while (wbnShouldRun == TRUE) {
      job = takeOldestJob();
      if (job == NULL) {
        break;
      }
      runJob(job);
      finishedJob(job);
    }

    /* The old sleep value, now the longest this waits with nothing queued:
       an enqueue or the stop flag returns it at once. */
    SDL_WaitSemaphoreTimeout(wbnWake, WBN_THREAD_SLEEP_TIME);
  }
  httpWorkerPoolEnd();
  wbnFinished = TRUE;
  return 0;
}
