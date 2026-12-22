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
 *Name:          WbvRender Pipe
 *Filename:      wbv_render_pipe.c
 *Purpose:
 *  See wbv_render_pipe.h.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#endif

#include "wbv_render_pipe.h"

/* Pictures that may wait for the writing thread. */
#define DIR_PIPE_QUEUE 3

struct WbvPipe {
  SDL_Process   *proc;
  SDL_IOStream  *in;
  SDL_Thread    *thread;
  SDL_Mutex     *lock;
  SDL_Condition *changed;
  SDL_Surface   *queue[DIR_PIPE_QUEUE];
  int            head, count;
  bool           closing;
  bool           inWrite;   /* the thread is writing a picture */
  bool           stalled;   /* stopped for taking no picture in time */
  bool           failed;    /* the program stopped taking pictures */
  char           why[256];
  Uint64         writing;   /* counter time in SDL_WriteIO */
};

#ifdef _WIN32
/* A stream that carries this program's standard handle `which`, for SDL to
   give to a program it starts; NULL when this program has none. */
static SDL_IOStream *dirStdStream(DWORD which) {
  static Uint8 unused;
  HANDLE h = GetStdHandle(which);
  SDL_IOStream *io;

  if (h == NULL || h == INVALID_HANDLE_VALUE) return NULL;
  io = SDL_IOFromMem(&unused, 1);
  if (io != NULL) {
    SDL_SetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER,
                           h);
  }
  return io;
}
#endif

SDL_Process *wbvProgramStart(const char *const *args, const char *folder, bool input,
                               bool output) {
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_Process *proc;
#ifdef _WIN32
  SDL_IOStream *out = output ? dirStdStream(STD_OUTPUT_HANDLE) : NULL;
  SDL_IOStream *errs = output ? dirStdStream(STD_ERROR_HANDLE) : NULL;
#endif

  if (props == 0) return NULL;
  SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
  if (folder != NULL && folder[0] != '\0') {
    SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, folder);
  }
  SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,
                        input ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_NULL);
#ifdef _WIN32
  /* This program has no console, so a console program it starts (wsl.exe)
     would get a new console window, which shows and takes the keyboard (or
     opens in the terminal set as the system's default). Started in the
     background it gets a console with no window. SDL then gives it no
     output unless handed one, so this program's own output and errors are
     handed over. */
  SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
  if (out != NULL) {
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                          SDL_PROCESS_STDIO_REDIRECT);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, out);
  } else {
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
  }
  if (errs != NULL) {
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,
                          SDL_PROCESS_STDIO_REDIRECT);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_POINTER, errs);
  } else {
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
  }
#else
  SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                        output ? SDL_PROCESS_STDIO_INHERITED : SDL_PROCESS_STDIO_NULL);
  SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,
                        output ? SDL_PROCESS_STDIO_INHERITED : SDL_PROCESS_STDIO_NULL);
#endif
  proc = SDL_CreateProcessWithProperties(props);
  SDL_DestroyProperties(props);
#ifdef _WIN32
  /* SDL has its own copies of the handles by now. */
  if (out != NULL) SDL_CloseIO(out);
  if (errs != NULL) SDL_CloseIO(errs);
#endif
  return proc;
}

/* The exit code of proc, which has ended. SDL gives 0 for every program
   started in the background, so on Windows it is asked of the system; SDL
   still holds the program's handle, so its id names it still. */
static int dirExitCode(SDL_Process *proc, int sdlCode) {
#ifdef _WIN32
  DWORD pid = (DWORD)SDL_GetNumberProperty(SDL_GetProcessProperties(proc),
                                           SDL_PROP_PROCESS_PID_NUMBER, 0);
  HANDLE h = (pid != 0) ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
  DWORD code = 0;
  bool got = false;

  (void)sdlCode;
  if (h != NULL) {
    got = GetExitCodeProcess(h, &code) != 0;
    CloseHandle(h);
  }
  return got ? (int)code : -1;
#else
  (void)proc;
  return sdlCode;
#endif
}

bool wbvProgramWait(SDL_Process *proc, Uint32 limitMs, const char *name, int *code) {
  Uint64 start = SDL_GetTicks();
  Uint64 said = start;
  int sdlCode = -1;

  for (;;) {
    Uint64 now;
    if (SDL_WaitProcess(proc, false, &sdlCode)) {
      *code = dirExitCode(proc, sdlCode);
      return true;
    }
    now = SDL_GetTicks();
    if (now - start >= limitMs) {
      fprintf(stderr, "  %s did not end within %u s: stopped\n", name, (unsigned)(limitMs / 1000u));
      SDL_KillProcess(proc, true);
      SDL_WaitProcess(proc, true, &sdlCode);
      *code = -1;
      return false;
    }
    if (now - said >= 1000) {
      said = now;
      fprintf(stderr, "  waiting for %s to end: %.0f s\n", name, (double)(now - start) / 1000.0);
    }
    SDL_Delay(10);
  }
}

void wbvFullSpeed(void) {
#if defined(_WIN32) && defined(PROCESS_POWER_THROTTLING_EXECUTION_SPEED)
  PROCESS_POWER_THROTTLING_STATE state;

  memset(&state, 0, sizeof(state));
  state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
  state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
#ifdef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
  state.ControlMask |= PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
#endif
  state.StateMask = 0;
  SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
#endif
}

/* SDL gives the program's input as a pipe that does not wait, so a write
   puts in only what fits; it is made one that waits, so each write goes in
   whole while the program reads. */
static void dirPipeWait(SDL_IOStream *in) {
  SDL_PropertiesID props = SDL_GetIOProperties(in);
#ifdef _WIN32
  HANDLE h = (HANDLE)SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER,
                                            NULL);
  if (h != NULL) {
    DWORD mode = PIPE_WAIT;
    SetNamedPipeHandleState(h, &mode, NULL, NULL);
  }
#else
  int fd = (int)SDL_GetNumberProperty(props, SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);
  if (fd >= 0) {
    int flags = fcntl(fd, F_GETFL);
    if (flags != -1) fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
  }
#endif
}

/* Writes len bytes, waiting while the pipe is full. */
static bool dirPipeWrite(WbvPipe *p, const Uint8 *data, size_t len) {
  while (len > 0) {
    size_t n = SDL_WriteIO(p->in, data, len);
    if (n == 0) {
      if (SDL_GetIOStatus(p->in) == SDL_IO_STATUS_NOT_READY) {
        SDL_Delay(1);
        continue;
      }
      snprintf(p->why, sizeof(p->why), "the program stopped reading the pictures: %s",
               SDL_GetError());
      return false;
    }
    data += n;
    len -= n;
  }
  return true;
}

static bool dirPipeWritePicture(WbvPipe *p, SDL_Surface *pic) {
  size_t row = (size_t)pic->w * 3;
  int y;

  if (pic->format != SDL_PIXELFORMAT_RGB24) {
    snprintf(p->why, sizeof(p->why), "a picture is not RGB24");
    return false;
  }
  if ((size_t)pic->pitch == row) {
    return dirPipeWrite(p, (const Uint8 *)pic->pixels, row * (size_t)pic->h);
  }
  for (y = 0; y < pic->h; y++) {
    if (!dirPipeWrite(p, (const Uint8 *)pic->pixels + (size_t)y * (size_t)pic->pitch, row)) {
      return false;
    }
  }
  return true;
}

/* The writing thread: each picture in turn into the pipe. After a fault the
   pictures still handed over are let go unwritten. */
static int SDLCALL dirPipeThread(void *data) {
  WbvPipe *p = (WbvPipe *)data;

  for (;;) {
    SDL_Surface *pic;
    bool ok = true;
    Uint64 t0;

    SDL_LockMutex(p->lock);
    while (p->count == 0 && !p->closing) SDL_WaitCondition(p->changed, p->lock);
    if (p->count == 0) {
      SDL_UnlockMutex(p->lock);
      break;
    }
    pic = p->queue[p->head];
    p->head = (p->head + 1) % DIR_PIPE_QUEUE;
    p->count--;
    p->inWrite = true;
    SDL_BroadcastCondition(p->changed);
    SDL_UnlockMutex(p->lock);

    t0 = SDL_GetPerformanceCounter();
    if (!p->failed) ok = dirPipeWritePicture(p, pic);
    p->writing += SDL_GetPerformanceCounter() - t0;
    SDL_DestroySurface(pic);
    SDL_LockMutex(p->lock);
    p->inWrite = false;
    if (!ok) p->failed = true;
    SDL_BroadcastCondition(p->changed);
    SDL_UnlockMutex(p->lock);
  }
  return 0;
}

WbvPipe *wbvPipeOpen(const char *const *args, const char *folder, char *err,
                         size_t errLen) {
  WbvPipe *p = (WbvPipe *)SDL_calloc(1, sizeof(WbvPipe));

  if (p == NULL) {
    snprintf(err, errLen, "out of memory");
    return NULL;
  }
#ifndef _WIN32
  /* A program that ends early makes a write fail rather than end this one. */
  signal(SIGPIPE, SIG_IGN);
#endif
  p->proc = wbvProgramStart(args, folder, true, true);
  if (p->proc == NULL) {
    snprintf(err, errLen, "cannot start %s: %s", args[0], SDL_GetError());
    SDL_free(p);
    return NULL;
  }
  p->in = SDL_GetProcessInput(p->proc);
  p->lock = SDL_CreateMutex();
  p->changed = SDL_CreateCondition();
  if (p->in == NULL || p->lock == NULL || p->changed == NULL) {
    snprintf(err, errLen, "cannot write to %s: %s", args[0], SDL_GetError());
    wbvPipeClose(p, NULL);
    return NULL;
  }
  dirPipeWait(p->in);
  p->thread = SDL_CreateThread(dirPipeThread, "WbvRender pipe", p);
  if (p->thread == NULL) {
    snprintf(err, errLen, "cannot start the pipe's thread: %s", SDL_GetError());
    wbvPipeClose(p, NULL);
    return NULL;
  }
  return p;
}

bool wbvPipePut(WbvPipe *p, SDL_Surface *pic, char *err, size_t errLen) {
  Uint64 start = SDL_GetTicks();
  Uint64 said = start;

  SDL_LockMutex(p->lock);
  while (p->count == DIR_PIPE_QUEUE && !p->failed) {
    SDL_WaitConditionTimeout(p->changed, p->lock, 100);
    if (p->count < DIR_PIPE_QUEUE || p->failed) break;
    /* The window's messages answered while this waits: a window that
       answers none holds up any program that sends it one and waits. */
    SDL_UnlockMutex(p->lock);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    if (SDL_GetTicks() - said >= 1000) {
      said = SDL_GetTicks();
      fprintf(stderr, "  waiting for the program to take a picture: %.0f s\n",
             (double)(said - start) / 1000.0);
    }
    SDL_LockMutex(p->lock);
    if (p->count == DIR_PIPE_QUEUE && !p->failed &&
        SDL_GetTicks() - start >= WBV_PIPE_LIMIT_MS) {
      p->failed = true;
      snprintf(p->why, sizeof(p->why),
               "the program took no picture for %u s, and was stopped (it may not have "
               "started)",
               WBV_PIPE_LIMIT_MS / 1000u);
      /* Stopped, its end of the pipe closes, so a write the thread is in
         fails rather than waits on. */
      p->stalled = true;
      SDL_KillProcess(p->proc, true);
    }
  }
  if (p->failed) {
    SDL_UnlockMutex(p->lock);
    snprintf(err, errLen, "%s", p->why);
    SDL_DestroySurface(pic);
    return false;
  }
  p->queue[(p->head + p->count) % DIR_PIPE_QUEUE] = pic;
  p->count++;
  SDL_BroadcastCondition(p->changed);
  SDL_UnlockMutex(p->lock);
  return true;
}

int wbvPipeClose(WbvPipe *p, double *writeMs) {
  int code = -1;
  bool failed;

  if (p == NULL) return -1;
  if (p->thread != NULL) {
    Uint64 last = SDL_GetTicks();
    int left = -1;
    SDL_LockMutex(p->lock);
    p->closing = true;
    SDL_BroadcastCondition(p->changed);
    /* The pictures still waiting written, each within the limit: a program
       that takes none for that long is stopped, so the thread is not left
       in a write for ever. */
    while ((p->count > 0 || p->inWrite) && !p->failed) {
      int now = p->count + (p->inWrite ? 1 : 0);
      if (now != left) {
        left = now;
        last = SDL_GetTicks();
      } else if (SDL_GetTicks() - last >= WBV_PIPE_LIMIT_MS) {
        p->failed = true;
        snprintf(p->why, sizeof(p->why), "the program took no picture for %u s, and was stopped",
                 WBV_PIPE_LIMIT_MS / 1000u);
        p->stalled = true;
        SDL_KillProcess(p->proc, true);
        break;
      }
      SDL_WaitConditionTimeout(p->changed, p->lock, 100);
    }
    if (p->stalled) {
      /* Stopped, the program's end of the pipe closes and the write the
         thread is in fails. Where a program it started holds that end open
         the write never ends: the thread is then left, with all it uses,
         to end with this program. */
      Uint64 since = SDL_GetTicks();
      while (p->inWrite && SDL_GetTicks() - since < 2000) {
        SDL_WaitConditionTimeout(p->changed, p->lock, 100);
      }
      if (p->inWrite) {
        SDL_UnlockMutex(p->lock);
        SDL_DetachThread(p->thread);
        return -1;
      }
    }
    SDL_UnlockMutex(p->lock);
    SDL_WaitThread(p->thread, NULL);
  }
  failed = p->failed;
  /* Its input closed, the program sees the end of the pictures. */
  if (p->in != NULL) SDL_CloseIO(p->in);
  if (p->proc != NULL) {
    if (!wbvProgramWait(p->proc, WBV_PROGRAM_END_LIMIT_MS, "ffmpeg", &code)) code = -1;
    SDL_DestroyProcess(p->proc);
  }
  if (writeMs != NULL) {
    *writeMs = (double)p->writing * 1000.0 / (double)SDL_GetPerformanceFrequency();
  }
  if (p->changed != NULL) SDL_DestroyCondition(p->changed);
  if (p->lock != NULL) SDL_DestroyMutex(p->lock);
  SDL_free(p);
  return failed ? -1 : code;
}
