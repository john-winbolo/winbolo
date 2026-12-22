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
 * Name:          wbv_render_out.c
 * Purpose:
 *   See wbv_render_out.h.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "wbv_render_out.h"
#include "wbv_render_args.h"
#include "wbv_render_pipe.h"

#include "third_party/stb/stb_image_write.h"

struct WbvOut {
  int      kind;
  /* PNG */
  char     folder[WBV_OUT_PATH_MAX];      /* put before each name as it is, "" for none */
  char     pattern[WBV_OUT_PATH_MAX];
  int      digits;
  char     madeFolder[WBV_OUT_PATH_MAX];  /* the last folder made, "" for none */
  /* raw */
  bool     gone;
  uint8_t *row;                           /* one frame's packed rows */
  size_t   rowLen;
  /* ffmpeg */
  WbvPipe *pipe;
  char     video[WBV_OUT_PATH_MAX];
};

/* ------------------------------------------------------------------ */
/* Names                                                               */
/* ------------------------------------------------------------------ */

bool wbvOutFramePath(const char *pattern, const char *shot, int frame, int digits,
                     char *dest, size_t destLen) {
  size_t o = 0;
  const char *p = pattern;

  if (dest == NULL || destLen == 0) return false;
  if (shot == NULL) shot = "";
  while (*p != '\0') {
    int n;
    if (strncmp(p, "{shot}", 6) == 0) {
      n = snprintf(dest + o, destLen - o, "%s", shot);
      p += 6;
    } else if (strncmp(p, "{frame}", 7) == 0) {
      n = snprintf(dest + o, destLen - o, "%0*d", digits, frame);
      p += 7;
    } else {
      n = (o + 1 < destLen) ? 1 : -1;
      if (n == 1) dest[o] = *p;
      p++;
    }
    if (n < 0 || (size_t)n >= destLen - o) return false;
    o += (size_t)n;
  }
  dest[o] = '\0';
  return true;
}

static const char *outNameOf(const char *path) {
  const char *slash = strrchr(path, '/');
  const char *back = strrchr(path, '\\');
  if (back != NULL && (slash == NULL || back > slash)) slash = back;
  return slash != NULL ? slash + 1 : path;
}

/* ------------------------------------------------------------------ */
/* Making the outputs                                                  */
/* ------------------------------------------------------------------ */

WbvOut *wbvOutPng(const char *folder, const char *pattern, int digits, char *err,
                  size_t errLen) {
  WbvOut *out;
  char probe[WBV_OUT_PATH_MAX];

  if (folder == NULL) folder = "";
  if (pattern == NULL || strlen(pattern) >= sizeof(out->pattern) ||
      strlen(folder) >= sizeof(out->folder) ||
      !wbvOutFramePath(pattern, "", 0, digits, probe, sizeof(probe)) ||
      (folder[0] != '\0' && strlen(folder) + 1 + strlen(probe) >= sizeof(probe))) {
    snprintf(err, errLen, "the frames' file names are too long (at most %d bytes)",
             WBV_OUT_PATH_MAX - 1);
    return NULL;
  }
  out = (WbvOut *)calloc(1, sizeof(WbvOut));
  if (out == NULL) {
    snprintf(err, errLen, "out of memory");
    return NULL;
  }
  out->kind = WBV_OUT_PNG;
  snprintf(out->folder, sizeof(out->folder), "%s", folder);
  snprintf(out->pattern, sizeof(out->pattern), "%s", pattern);
  out->digits = digits > 0 ? digits : 1;
  return out;
}

WbvOut *wbvOutRaw(char *err, size_t errLen) {
  WbvOut *out = (WbvOut *)calloc(1, sizeof(WbvOut));
  if (out == NULL) {
    snprintf(err, errLen, "out of memory");
    return NULL;
  }
  out->kind = WBV_OUT_RAW;
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#else
  /* When the reader stops (ffmpeg quits), a write to the closed pipe must
   * return short, as it does on Windows, and not end the process with
   * SIGPIPE. */
  signal(SIGPIPE, SIG_IGN);
#endif
  return out;
}

WbvOut *wbvOutFfmpeg(const char *const *command, const char *path, int w, int h,
                     int rate, int crf, const char *preset, char *err, size_t errLen) {
  static const char *const plain[] = {"ffmpeg", NULL};
  char folder[WBV_OUT_PATH_MAX];
  char size[32], rateText[16], crfText[16];
  const char *args[WBV_OUT_COMMAND_WORDS_MAX + 40];
  const char *rest[] = {"-y", "-hide_banner", "-loglevel", "error", "-nostats",
                        "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", size, "-r", rateText,
                        "-i", "-",
                        "-c:v", "libx264", "-preset", preset, "-crf", crfText,
                        "-pix_fmt", "yuv420p", "-movflags", "+faststart",
                        outNameOf(path), NULL};
  WbvOut *out;
  int n = 0, i;

  if (w % 2 != 0 || h % 2 != 0) {
    snprintf(err, errLen, "a video needs an even width and height, not %dx%d", w, h);
    return NULL;
  }
  if (outNameOf(path)[0] == '-') {
    /* ffmpeg is given the file's name alone, and reads such a name as an
       option. */
    snprintf(err, errLen, "a video's file name cannot start with -: %s", path);
    return NULL;
  }
  if (strlen(path) >= sizeof(out->video)) {
    snprintf(err, errLen, "the video's path is too long");
    return NULL;
  }
  if (command == NULL || command[0] == NULL) command = plain;
  for (i = 0; command[i] != NULL; i++) {
    if (n + 1 >= WBV_OUT_COMMAND_WORDS_MAX) {
      snprintf(err, errLen, "the ffmpeg command has too many words");
      return NULL;
    }
    args[n++] = command[i];
  }
  for (i = 0; rest[i] != NULL; i++) args[n++] = rest[i];
  args[n] = NULL;
  snprintf(size, sizeof(size), "%dx%d", w, h);
  snprintf(rateText, sizeof(rateText), "%d", rate);
  snprintf(crfText, sizeof(crfText), "%d", crf);

  if (wbvRenderFolderOf(path, folder, sizeof(folder)) && !SDL_CreateDirectory(folder)) {
    snprintf(err, errLen, "cannot make the folder %s: %s", folder, SDL_GetError());
    return NULL;
  }
  out = (WbvOut *)calloc(1, sizeof(WbvOut));
  if (out == NULL) {
    snprintf(err, errLen, "out of memory");
    return NULL;
  }
  out->kind = WBV_OUT_FFMPEG;
  snprintf(out->video, sizeof(out->video), "%s", path);
  out->pipe = wbvPipeOpen(args, folder, err, errLen);
  if (out->pipe == NULL) {
    free(out);
    return NULL;
  }
  return out;
}

bool wbvOutGone(const WbvOut *out) {
  return out != NULL && out->gone;
}

/* ------------------------------------------------------------------ */
/* Frames                                                              */
/* ------------------------------------------------------------------ */

static bool outPutPng(WbvOut *out, SDL_Surface *frame, const char *shot, int number,
                      char *err, size_t errLen) {
  char path[WBV_OUT_PATH_MAX];
  char name[WBV_OUT_PATH_MAX];
  char folder[WBV_OUT_PATH_MAX];
  int n;

  /* The folder is put in as it is, so a {shot} or {frame} in its name stays. */
  if (!wbvOutFramePath(out->pattern, shot, number, out->digits, name, sizeof(name))) {
    snprintf(err, errLen, "the frame's file name is too long");
    return false;
  }
  n = (out->folder[0] != '\0') ? snprintf(path, sizeof(path), "%s/%s", out->folder, name)
                                : snprintf(path, sizeof(path), "%s", name);
  if (n < 0 || (size_t)n >= sizeof(path)) {
    snprintf(err, errLen, "the frame's file name is too long");
    return false;
  }
  if (wbvRenderFolderOf(path, folder, sizeof(folder)) &&
      strcmp(folder, out->madeFolder) != 0) {
    if (!SDL_CreateDirectory(folder)) {
      snprintf(err, errLen, "cannot make the folder %s: %s", folder, SDL_GetError());
      return false;
    }
    snprintf(out->madeFolder, sizeof(out->madeFolder), "%s", folder);
  }
  if (!stbi_write_png(path, frame->w, frame->h, 3, frame->pixels, frame->pitch)) {
    snprintf(err, errLen, "could not write %s", path);
    return false;
  }
  return true;
}

static bool outPutRaw(WbvOut *out, SDL_Surface *frame) {
  size_t row = (size_t)frame->w * 3u;
  size_t len = row * (size_t)frame->h;
  const uint8_t *data = (const uint8_t *)frame->pixels;
  int y;

  if (out->gone) return true;
  if ((size_t)frame->pitch != row) {
    /* Packed into one buffer, so a frame is one write. */
    if (out->rowLen < len) {
      uint8_t *grown = (uint8_t *)realloc(out->row, len);
      if (grown == NULL) {
        out->gone = true;
        return true;
      }
      out->row = grown;
      out->rowLen = len;
    }
    for (y = 0; y < frame->h; y++) {
      memcpy(out->row + (size_t)y * row,
             (const uint8_t *)frame->pixels + (size_t)y * (size_t)frame->pitch, row);
    }
    data = out->row;
  }
  if (fwrite(data, 1, len, stdout) != len) {
    /* The reader went away (ffmpeg stopped): not an error. */
    out->gone = true;
  }
  return true;
}

bool wbvOutPut(WbvOut *out, SDL_Surface *frame, const char *shot, int number,
               char *err, size_t errLen) {
  bool ok;

  if (frame == NULL) {
    snprintf(err, errLen, "no frame");
    return false;
  }
  if (frame->format != SDL_PIXELFORMAT_RGB24) {
    snprintf(err, errLen, "a frame is not RGB24");
    SDL_DestroySurface(frame);
    return false;
  }
  switch (out->kind) {
  case WBV_OUT_PNG:
    ok = outPutPng(out, frame, shot, number, err, errLen);
    SDL_DestroySurface(frame);
    return ok;
  case WBV_OUT_RAW:
    ok = outPutRaw(out, frame);
    SDL_DestroySurface(frame);
    return ok;
  default:
    /* The pipe takes the frame and frees it once written. */
    return wbvPipePut(out->pipe, frame, err, errLen);
  }
}

bool wbvOutClose(WbvOut *out, char *err, size_t errLen) {
  bool ok = true;

  if (out == NULL) return true;
  if (out->kind == WBV_OUT_RAW) {
    fflush(stdout);
  } else if (out->kind == WBV_OUT_FFMPEG && out->pipe != NULL) {
    int code = wbvPipeClose(out->pipe, NULL);
    if (code != 0) {
      snprintf(err, errLen, "ffmpeg did not make %s (exit %d)", out->video, code);
      ok = false;
    }
  }
  free(out->row);
  free(out);
  return ok;
}
