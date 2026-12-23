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
 * Name:          wbv_render_args.h
 * Purpose:
 *   The command line of WbvRender and the arithmetic that
 *   maps an output frame to a replay tick. Plain C with no
 *   SDL, so the unit tests link it on its own.
 *********************************************************/

#ifndef WBV_RENDER_ARGS_H
#define WBV_RENDER_ARGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One log entry is one game tick, 20 ms of play. */
#define WBV_RENDER_TICKS_PER_SEC  50u

/* What the view shows when neither -view nor -follow is given, and the size
 * -follow uses unless -size says otherwise, in map squares. */
#define WBV_RENDER_DEFAULT_W      40
#define WBV_RENDER_DEFAULT_H      30
/* The tile grid holds at most this many squares on a side. */
#define WBV_RENDER_MAX_SQUARES    255
#define WBV_RENDER_MAX_SCALE      8
#define WBV_RENDER_MAX_FPS        200
/* libx264's -crf range, and its default here. */
#define WBV_RENDER_MAX_CRF        51
#define WBV_RENDER_DEFAULT_CRF    18

typedef struct {
    const char *inPath;     /* the .wbv to read */
    const char *outDir;     /* folder for frame_%06d.png; NULL with rawOut */
    bool        rawOut;     /* "-out -": raw rgb24 frames on stdout */
    const char *video;      /* "-video PATH": ffmpeg started here writes it */
    int         crf;        /* libx264's -crf for -video */
    const char *preset;     /* libx264's -preset for -video */
    uint32_t    fromMs;     /* start, from the start of the game */
    bool        haveTo;     /* false: run to the end of the log */
    uint32_t    toMs;       /* end, from the start of the game */
    int         fps;        /* output frames per second of replay time */
    bool        haveView;   /* a fixed view was given with -view */
    int         viewX;      /* top-left map square of the fixed view */
    int         viewY;
    int         viewW;      /* view size in map squares */
    int         viewH;
    const char *follow;     /* player name or number to follow; NULL for none */
    const char *self;       /* player whose side the round is drawn from */
    int         scale;      /* whole-number pixel scale of the output */
    bool        quiet;      /* no progress lines on stderr */
    bool        panels;     /* draw the scenario's panel, status line and
                               announcement over the frames */
    const char *script;     /* "-script FILE": a director script; NULL for none */
    bool        skipUnbuilt; /* "-script-skip-unbuilt": leave out 3d shots and
                               shots with a change when no graphics device
                               can be made */
} WbvRenderArgs;

/* Fills out from argv (argv[0] is the program). Returns true on success. On
 * failure writes a one-line reason into err and returns false. "-h",
 * "-help" and "--help" also return false, with an empty err. With -script
 * the script says what to draw and where: no input file, and only -video,
 * -quiet and -script-skip-unbuilt go with it. */
bool wbvRenderParseArgs(int argc, char **argv, WbvRenderArgs *out,
                        char *err, size_t errLen);

/* The number of ticks from the first frame to frame number frame, at fps
 * frames per second of replay time. Frame n shows the moment n / fps seconds
 * after the first frame, rounded down to a whole tick, so every frame is at an
 * exact replay time and none is stepped by the wall clock. */
uint32_t wbvRenderFrameTicks(uint32_t frame, int fps);

/* How many frames cover durationMs of replay at fps: the frames whose time is
 * before the end. */
uint32_t wbvRenderFrameCount(uint32_t durationMs, int fps);

/* Parses a time in seconds ("12", "12.5", "1:05", "1:05.25") into whole
 * milliseconds. Returns false for anything else or a negative time. */
bool wbvRenderParseSeconds(const char *text, uint32_t *outMs);

/* The player number in a -follow value: the number when the text is all
 * digits and below maxPlayers, or -1 when it is a name. */
int wbvRenderFollowNumber(const char *follow, int maxPlayers);

/* Whether name is one of libx264's presets, ultrafast to placebo. */
bool wbvRenderPresetOk(const char *name);

/* The folder of path: what comes before its last '/' or '\', "" for a name
 * with no folder. A root keeps its separator: "/" for "/x.mp4", "C:\" for
 * "C:\x.mp4", "C:/" for "C:/x.mp4". True when the folder is one that may need
 * making; false for "" and for a root, which is always there (and which
 * Windows will not make). False with dest "" when it does not fit. */
bool wbvRenderFolderOf(const char *path, char *dest, size_t destLen);

#endif /* WBV_RENDER_ARGS_H */
