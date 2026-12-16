/*
 * The HTTP layer is started from a worker thread.
 *
 * The sign-in calls start it themselves, and the check made before a join
 * runs them on a thread of its own. The preferences have no lock and belong
 * to the main thread, so a start on a worker must not read or write them.
 *
 * What this case pins: once a start on the main thread has read the host, a
 * start on another thread keeps that host although the preference has
 * changed since; the next start on the main thread reads the new one.
 *
 * No listener: nothing is sent.
 */

#include <stdio.h>
#include <string.h>

#include "wbn_test_harness.h"

#include "http.h"
#include "common/prefs.h"

#define START_PREFS_FILE "wbn_start_off_main_thread.json"
#define START_HOST_FIRST  "http://127.0.0.1:9"
#define START_HOST_SECOND "http://127.0.0.1:10"

static int startThread(void *data) {
  bool *started = (bool *)data;
  *started = httpCreate();
  httpDestroy();
  return 0;
}

static bool startHostIs(const char *when, const char *want) {
  WbnHostSettings settings;

  httpGetHostSettings(&settings);
  if (strcmp(settings.host, want) != 0) {
    fprintf(stderr, "startOffMainThread: %s the host was '%s', expected '%s'\n",
            when, settings.host, want);
    return FALSE;
  }
  return TRUE;
}

bool wbnTestStartOffMainThread(void) {
  SDL_Thread *thread;
  bool started = FALSE;
  bool ok = TRUE;

  remove(START_PREFS_FILE);
  prefsInit(START_PREFS_FILE);
  prefsSetString("WINBOLO.NET", "Host", START_HOST_FIRST);
  if (!httpCreate()) {
    fprintf(stderr, "startOffMainThread: httpCreate failed\n");
    ok = FALSE;
  }
  ok = startHostIs("after the first start", START_HOST_FIRST) && ok;

  prefsSetString("WINBOLO.NET", "Host", START_HOST_SECOND);
  thread = SDL_CreateThread(startThread, "StartHttp", &started);
  if (thread == NULL) {
    fprintf(stderr, "startOffMainThread: SDL_CreateThread failed\n");
    ok = FALSE;
  } else {
    SDL_WaitThread(thread, NULL);
    if (!started) {
      fprintf(stderr, "startOffMainThread: the worker's start failed\n");
      ok = FALSE;
    }
    ok = startHostIs("after the worker's start", START_HOST_FIRST) && ok;
  }

  if (!httpCreate()) {
    fprintf(stderr, "startOffMainThread: the last httpCreate failed\n");
    ok = FALSE;
  }
  ok = startHostIs("after the next main thread start", START_HOST_SECOND) && ok;

  httpDestroy();
  prefsShutdown();
  remove(START_PREFS_FILE);
  return ok;
}
