/*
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
 *Name:          GPU Usage
 *Filename:      gpu_usage.c
 *Purpose:
 *  See gpu_usage.h. The reading thread and the rows; the
 *  figures themselves come from the platform's file.
 *********************************************************/

#include "gpu_usage.h"

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

/* Whether this platform has a source of figures (gpu_usage_win.c,
 * gpu_usage_linux.c); elsewhere the stub at the end gives none, and no
 * reading thread is started. */
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
#define GPU_USAGE_HAVE_SOURCE 1
#else
#define GPU_USAGE_HAVE_SOURCE 0
#endif

/* How often the figures are read, and how long after the last ask the
 * thread stops. */
#define GPU_USAGE_PERIOD_MS 1000
#define GPU_USAGE_IDLE_MS   3000

static SDL_Mutex       *s_lock = NULL;     /* over everything below */
static SDL_Condition   *s_wake = NULL;     /* a stop asked for */
static SDL_Thread      *s_thread = NULL;
static bool             s_running = false; /* the thread has not ended */
static bool             s_stop = false;
#if GPU_USAGE_HAVE_SOURCE
static Uint64           s_lastAsk = 0;
static char             s_deviceName[256];
#endif
static GpuUsageFigures  s_figures;
static bool             s_haveFigures = false;

int gpuUsageRows(const GpuUsageFigures *f, bool shown[GPU_USAGE_ROWS]) {
  int count = 0;
  for (int i = 0; i < GPU_USAGE_ROWS; i++) shown[i] = false;
  if (f == NULL) return 0;
  shown[GPU_USAGE_ROW_USAGE] = f->haveUsage && !f->usageWholeCard;
  shown[GPU_USAGE_ROW_USAGE_CARD] = f->haveUsage && f->usageWholeCard;
  shown[GPU_USAGE_ROW_LOCAL] = f->haveLocal;
  shown[GPU_USAGE_ROW_SHARED] = f->haveShared;
  shown[GPU_USAGE_ROW_CARD_MEM] = f->haveCardMem && f->cardTotal > 0;
  for (int i = 0; i < GPU_USAGE_ROWS; i++) count += shown[i] ? 1 : 0;
  return count;
}

bool gpuUsageEngineMatch(const char *name, unsigned long pid, bool haveLuid,
                         uint32_t luidHigh, uint32_t luidLow) {
  static const char tail[] = "engtype_3D";
  char prefix[40], luid[48];
  size_t nameLen, prefixLen, tailLen = sizeof tail - 1;
  if (name == NULL) return false;
  snprintf(prefix, sizeof prefix, "pid_%lu_", pid);
  prefixLen = strlen(prefix);
  nameLen = strlen(name);
  if (nameLen < prefixLen + tailLen ||
      memcmp(name, prefix, prefixLen) != 0 ||
      memcmp(name + nameLen - tailLen, tail, tailLen) != 0) {
    return false;
  }
  if (!haveLuid) return true;
  snprintf(luid, sizeof luid, "luid_0x%08lX_0x%08lX_",
           (unsigned long)luidHigh, (unsigned long)luidLow);
  /* The hex digits in either case. */
  size_t luidLen = strlen(luid);
  for (size_t at = 0; at + luidLen <= nameLen; at++) {
    size_t i = 0;
    while (i < luidLen && SDL_toupper((unsigned char)name[at + i]) ==
                              SDL_toupper((unsigned char)luid[i])) {
      i++;
    }
    if (i == luidLen) return true;
  }
  return false;
}

#if GPU_USAGE_HAVE_SOURCE
static int SDLCALL gpuUsageMain(void *unused) {
  (void)unused;
  char name[sizeof s_deviceName];
  SDL_LockMutex(s_lock);
  SDL_strlcpy(name, s_deviceName, sizeof name);
  SDL_UnlockMutex(s_lock);
  GpuUsageSource *src = gpuUsageSourceOpen(name[0] != '\0' ? name : NULL);
  for (;;) {
    GpuUsageFigures f;
    gpuUsageSourceRead(src, &f);
    SDL_LockMutex(s_lock);
    s_figures = f;
    s_haveFigures = true;
    if (!s_stop) {
      SDL_WaitConditionTimeout(s_wake, s_lock, GPU_USAGE_PERIOD_MS);
    }
    bool idle = SDL_GetTicks() - s_lastAsk > GPU_USAGE_IDLE_MS;
    bool end = s_stop || idle;
    if (end) {
      s_running = false;
      /* Nothing reads them from here on, so they are not given out as the
       * figures of now; the next thread's first read brings them back. */
      s_haveFigures = false;
    }
    SDL_UnlockMutex(s_lock);
    if (end) break;
  }
  gpuUsageSourceClose(src);
  return 0;
}
#endif

void gpuUsageWanted(const char *deviceName) {
#if !GPU_USAGE_HAVE_SOURCE
  (void)deviceName;
  return;
#else
  static SDL_SpinLock making = 0;
  SDL_LockSpinlock(&making);
  if (s_lock == NULL) {
    s_lock = SDL_CreateMutex();
    s_wake = SDL_CreateCondition();
  }
  SDL_UnlockSpinlock(&making);
  if (s_lock == NULL || s_wake == NULL) return;

  SDL_Thread *ended = NULL;
  bool start = false;
  SDL_LockMutex(s_lock);
  s_lastAsk = SDL_GetTicks();
  if (!s_running && !s_stop) {
    /* A thread that stopped for want of asking is waited for, and a new
     * one started. */
    ended = s_thread;
    s_thread = NULL;
    SDL_strlcpy(s_deviceName, deviceName != NULL ? deviceName : "",
                sizeof s_deviceName);
    s_running = true;
    start = true;
  }
  SDL_UnlockMutex(s_lock);
  if (ended != NULL) SDL_WaitThread(ended, NULL);
  if (start) {
    SDL_Thread *t = SDL_CreateThread(gpuUsageMain, "gpu usage", NULL);
    SDL_LockMutex(s_lock);
    s_thread = t;
    if (t == NULL) s_running = false;
    SDL_UnlockMutex(s_lock);
  }
#endif
}

bool gpuUsageGet(GpuUsageFigures *out) {
  bool have = false;
  if (out == NULL) return false;
  memset(out, 0, sizeof *out);
  if (s_lock == NULL) return false;
  SDL_LockMutex(s_lock);
  have = s_haveFigures;
  if (have) *out = s_figures;
  SDL_UnlockMutex(s_lock);
  return have;
}

void gpuUsageShutdown(void) {
  if (s_lock == NULL) return;
  SDL_LockMutex(s_lock);
  s_stop = true;
  SDL_Thread *t = s_thread;
  s_thread = NULL;
  SDL_SignalCondition(s_wake);
  SDL_UnlockMutex(s_lock);
  if (t != NULL) SDL_WaitThread(t, NULL);
  SDL_LockMutex(s_lock);
  s_stop = false;
  s_running = false;
  s_haveFigures = false;
  SDL_UnlockMutex(s_lock);
}

#if !GPU_USAGE_HAVE_SOURCE
/* No figures on this platform. */
struct GpuUsageSource {
  int unused;
};

GpuUsageSource *gpuUsageSourceOpen(const char *deviceName) {
  (void)deviceName;
  return NULL;
}

void gpuUsageSourceRead(GpuUsageSource *src, GpuUsageFigures *out) {
  (void)src;
  memset(out, 0, sizeof *out);
}

void gpuUsageSourceClose(GpuUsageSource *src) {
  (void)src;
}
#endif
