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
 * Name:          wbv_render_out.h
 * Purpose:
 *   Where WbvRender's frames go: one writer with three
 *   kinds of output, so every way of drawing frames hands
 *   them over the same way.
 *
 *     PNG     one file a frame, named from a pattern in
 *             which {shot} is a name and {frame} the frame's
 *             number with leading zeros
 *     raw     rgb24 bytes on stdout, a frame after another,
 *             for a pipe into ffmpeg
 *     ffmpeg  ffmpeg started here, reading the frames as raw
 *             rgb24 on its standard input and writing a
 *             video (H.264, yuv420p, no sound)
 *
 *   A frame is an RGB24 SDL_Surface, which the writer takes.
 *********************************************************/

#ifndef WBV_RENDER_OUT_H
#define WBV_RENDER_OUT_H

#include <stdbool.h>
#include <stddef.h>

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WBV_OUT_PNG    0
#define WBV_OUT_RAW    1
#define WBV_OUT_FFMPEG 2

/* The longest path the writer makes, with its terminating zero. */
#define WBV_OUT_PATH_MAX 1024
/* The most words of the command ffmpeg is run as. */
#define WBV_OUT_COMMAND_WORDS_MAX 16
/* ffmpeg's defaults: libx264's quality and speed. */
#define WBV_OUT_DEFAULT_CRF    18
#define WBV_OUT_DEFAULT_PRESET "slow"

typedef struct WbvOut WbvOut;

/* PNG files named from pattern ({shot}, {frame}), the frame's number written
 * with digits digits at least, in folder (NULL or "" for none: the pattern
 * says where), which is used as it is: a {shot} or {frame} in its name is
 * kept. The folder of each file is made as it is needed. NULL with err written
 * when the names are too long. */
WbvOut *wbvOutPng(const char *folder, const char *pattern, int digits, char *err,
                  size_t errLen);

/* Raw rgb24 frames on stdout. stdout is put in binary mode (Windows), and a
 * reader that goes away makes a write come back short rather than end the
 * program (SIGPIPE). */
WbvOut *wbvOutRaw(char *err, size_t errLen);

/* ffmpeg started with command (its words, ending in NULL; NULL for plain
 * "ffmpeg"), writing the video at path from w x h frames at rate a second,
 * libx264 at crf and preset. It is run in the video's folder and given the
 * file's name alone, so an ffmpeg on the other side of wsl.exe finds it. w
 * and h must be even. NULL with err written when it cannot be started. */
WbvOut *wbvOutFfmpeg(const char *const *command, const char *path, int w, int h,
                     int rate, int crf, const char *preset, char *err, size_t errLen);

/* The kind of output, WBV_OUT_*. */
int wbvOutKind(const WbvOut *out);

/* Hands over one frame, an RGB24 surface the writer takes and frees (also on
 * a fault): written as frame number frame of shot (NULL or "" for none). False
 * with err written on a fault. A raw reader that has gone away is not a
 * fault: the frame is dropped and wbvOutGone says so. */
bool wbvOutPut(WbvOut *out, SDL_Surface *frame, const char *shot, int number,
               char *err, size_t errLen);

/* Whether the raw output's reader has gone away (ffmpeg stopped). */
bool wbvOutGone(const WbvOut *out);

/* Finishes the output: flushes stdout, or closes ffmpeg's input and waits
 * for it to write the video. False with err written when ffmpeg failed. Frees
 * out; NULL is let be. */
bool wbvOutClose(WbvOut *out, char *err, size_t errLen);

/* A file's name from pattern: {shot} as shot, {frame} as frame with at least
 * digits digits. False when it does not fit in dest. */
bool wbvOutFramePath(const char *pattern, const char *shot, int frame, int digits,
                     char *dest, size_t destLen);

#ifdef __cplusplus
}
#endif

#endif /* WBV_RENDER_OUT_H */
