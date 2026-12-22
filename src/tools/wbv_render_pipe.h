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
 *Filename:      wbv_render_pipe.h
 *Purpose:
 *  Pictures sent to a program's standard input as raw
 *  pixels as they are drawn, for WbvRender's video output
 *  (wbv_render_out.h): ffmpeg reads them and writes the
 *  video, so no picture is written to disk. A
 *  thread of its own does the writing, a few pictures
 *  waiting for it, so the next picture is drawn while the
 *  last one goes down the pipe.
 *********************************************************/

#ifndef WBV_RENDER_PIPE_H
#define WBV_RENDER_PIPE_H

#include <stdbool.h>
#include <stddef.h>

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct WbvPipe WbvPipe;

/* How long the program may take no picture, a picture waiting for it, before
 * the pipe gives up on it and stops it. */
#define WBV_PIPE_LIMIT_MS 10000u

/* How long a program may take to end once its input is closed. */
#define WBV_PROGRAM_END_LIMIT_MS 120000u

/* Starts the program args (ending in NULL) in the folder `folder` (NULL or ""
 * for this program's own). With input its standard input is a pipe this
 * program writes (SDL_GetProcessInput), without it has none; with output its
 * standard output and errors are this program's, without it has none. On
 * Windows it gets no console window of its own, so nothing shows and nothing
 * takes the keyboard while it runs. NULL with SDL's error set when it cannot
 * be started. */
SDL_Process *wbvProgramStart(const char *const *args, const char *folder, bool input,
                               bool output);

/* Waits for proc to end, at most limitMs, printing a line a second while it
 * waits so whoever watches the output sees the run is alive. True with its
 * exit code in *code; false when it did not end in time, and it is then
 * stopped. */
bool wbvProgramWait(SDL_Process *proc, Uint32 limitMs, const char *name, int *code);

/* Asks Windows to run this program at full speed though it shows no window:
 * a program with no window in sight is otherwise taken for background work
 * and run slower, on the processor's efficiency cores where it has them.
 * Nothing elsewhere. */
void wbvFullSpeed(void);

/* Starts the program args (ending in NULL) as wbvProgramStart does, its
 * standard input a pipe that pictures are written to. NULL with err written
 * when it cannot be started. */
WbvPipe *wbvPipeOpen(const char *const *args, const char *folder, char *err,
                         size_t errLen);

/* Hands a picture (RGB24, the size the program was told) to the pipe, which
 * frees it once written; it waits while the pictures before it fill the
 * queue, keeping the window's messages answered. False with err written, the
 * picture freed, when the program has stopped taking pictures, or has taken
 * none for WBV_PIPE_LIMIT_MS: it is then stopped. */
bool wbvPipePut(WbvPipe *p, SDL_Surface *pic, char *err, size_t errLen);

/* Ends the pipe: the pictures waiting are written, the program's input is
 * closed and the program waited for, at most WBV_PROGRAM_END_LIMIT_MS. Its
 * exit code (-1 when the pictures could not all be written, or it did not
 * end in time); *writeMs, when
 * not NULL, the time spent writing pictures into the pipe, in ms. */
int wbvPipeClose(WbvPipe *p, double *writeMs);

#ifdef __cplusplus
}
#endif

#endif /* WBV_RENDER_PIPE_H */
