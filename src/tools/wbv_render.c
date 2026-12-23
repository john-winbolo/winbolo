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
 * Name:          wbv_render.c
 * Purpose:
 *   WbvRender: draws a round log (.wbv) to video frames with
 *   no window, so ffmpeg can make clips of a game.
 *
 *   WbvRender <in.wbv> -out <dir | -> | -video <file> [options]
 *
 *     -out <dir>     write <dir>/frame_000000.png, frame_000001.png, ...
 *     -out -         write raw rgb24 frames to stdout, for an ffmpeg pipe
 *     -video <file>  start ffmpeg and write the frames into a video
 *                    (H.264, yuv420p); -crf <n> and -preset <name> are
 *                    libx264's (default 18 and slow)
 *     -from <sec>    start this far into the game (default 0)
 *     -to <sec>      stop here (default: the end of the log)
 *     -fps <n>       frames per second of replay time, 1-200 (default 50)
 *     -view x y w h  a fixed view: top-left map square and size in squares
 *     -follow <p>    follow a player, by name or by player number
 *     -size w h      the view size in squares when not -view (default 40 30)
 *
 *   With neither -view nor -follow the view follows the lowest-numbered
 *   player who has a tank.
 *     -self <name>   draw the round from this player's side
 *     -scale <n>     make each pixel n by n (default 1)
 *     -panels        draw the scenario's panel square, status line and
 *                    announcement over the frames, as the followed player
 *                    had them (lv_scn_overlay.h)
 *     -quiet         no progress lines on stderr
 *
 *   WbvRender -script FILE [-video <file>] [-quiet] [-script-skip-unbuilt]
 *
 *     draws the shots of a director script (src/director/director_file.h):
 *     each shot's recording, times, view, camera, text and fades, and where
 *     its pictures go, are the script's (wbv_render_script.c). A script with
 *     a 3d shot or a change between the map and the 3D view is drawn through
 *     the graphics card, on SDL's offscreen video driver (on Apple systems the
 *     default one, with the window hidden). Where that driver or a graphics
 *     device cannot be had the run goes back to the dummy driver and the
 *     software renderer, and -script-skip-unbuilt leaves those shots out
 *     (without it the run stops before the first picture).
 *
 *   Times are seconds ("75", "75.5" or "1:15.5") from the start of the
 *   game; the lobby before it is not shown. One log entry is one tick,
 *   20 ms of play, and frame n is the tick n * 50 / fps after the first
 *   frame, so the frames are at exact replay times whatever the speed of
 *   the machine.
 *
 *   ffmpeg, with the frames on a pipe (the size is printed on stderr):
 *     WbvRender round.wbv -out - -from 60 -to 70 -follow Bob | \
 *       ffmpeg -f rawvideo -pixel_format rgb24 -video_size 640x480 \
 *              -framerate 50 -i - -c:v libx264 -pix_fmt yuv420p \
 *              -crf 20 clip.mp4
 *   or from PNG frames:
 *     ffmpeg -framerate 50 -i out/frame_%06d.png -c:v libx264
 *            -pix_fmt yuv420p -crf 20 clip.mp4
 *
 *   The drawing is the log viewer's own: this is a host for the
 *   embedded reel (lv_embed.c), the same one the lobby's recap and its
 *   GIF export use. SDL runs on its "dummy" video driver and the
 *   reel draws with a software renderer into memory, so no window ever
 *   opens (a script with the 3D view: see -script above). The sprite
 *   and tile files load from the data folder beside the program, as the
 *   viewer's do.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "logviewer.h"
#include "lv_host.h"
#include "lv_players.h"
#include "draw.h"
#include "clientmutex.h"
#include "tiles.h"
#include "wbv_render_args.h"
#include "wbv_render_out.h"
#include "wbv_render_script.h"
#include "director/director_file.h"  /* lvDirCommandWords */

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

/* The longest frame file path, with its terminating zero. */
#define WBV_RENDER_PATH_MAX 1024

static void printUsage(void) {
    fprintf(stderr,
        "Usage: WbvRender <in.wbv> -out <dir | -> | -video <file> [options]\n"
        "       WbvRender -script FILE [-video <file>] [-quiet] [-script-skip-unbuilt]\n"
        "  -out <dir>     write <dir>/frame_%%06d.png\n"
        "  -out -         write raw rgb24 frames to stdout\n"
        "  -video <file>  start ffmpeg and write the frames into a video\n"
        "  -crf <n>       libx264's quality for -video, 0-51 (default %d)\n"
        "  -preset <name> libx264's preset for -video (default slow)\n"
        "  -from <sec>    start this far into the game (default 0)\n"
        "  -to <sec>      stop here (default: the end of the log)\n"
        "  -fps <n>       frames per second of replay time, 1-200 (default 50)\n"
        "  -view x y w h  fixed view: top-left map square, size in squares\n"
        "  -follow <p>    follow a player, by name or player number\n"
        "  -size w h      view size in squares when not -view (default %d %d)\n"
        "  -self <name>   draw the round from this player's side\n"
        "  -scale <n>     make each pixel n by n (default 1)\n"
        "  -panels        draw the scenario's panel, status line and\n"
        "                 announcement over the frames\n"
        "  -quiet         no progress lines on stderr\n"
        "  -script FILE   draw the shots of a director script\n"
        "  -script-skip-unbuilt  leave out a script's 3d shots and shots with a change\n"
        "                 when no graphics device can be made for them\n"
        "With neither -view nor -follow the view follows the lowest-numbered\n"
        "player who has a tank.\n",
        WBV_RENDER_DEFAULT_CRF, WBV_RENDER_DEFAULT_W, WBV_RENDER_DEFAULT_H);
}

/* Reads the whole file into a malloc'd buffer. */
static uint8_t *readFile(const char *path, size_t *outLen) {
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    Sint64 size;
    uint8_t *buf;

    if (io == NULL) {
        return NULL;
    }
    size = SDL_GetIOSize(io);
    if (size <= 0) {
        SDL_CloseIO(io);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)size);
    if (buf == NULL) {
        SDL_CloseIO(io);
        return NULL;
    }
    if (SDL_ReadIO(io, buf, (size_t)size) != (size_t)size) {
        free(buf);
        SDL_CloseIO(io);
        return NULL;
    }
    SDL_CloseIO(io);
    *outLen = (size_t)size;
    return buf;
}

/* Writes the players in the log at this moment, so a -follow name or number
 * can be picked from them. */
static void listPlayers(void) {
    BYTE i;
    char name[PLAYER_NAME_LEN + 1];
    bool any = false;

    for (i = 0; i < MAX_TANKS; i++) {
        if (!lv_playersIsInUse(i)) {
            continue;
        }
        lv_playersGetPlayerName(i, name, sizeof(name));
        fprintf(stderr, "  player %u: %s\n", (unsigned)i, name);
        any = true;
    }
    if (!any) {
        fprintf(stderr, "  (no players yet)\n");
    }
}

/* The name -follow means: the text itself, or the name of that player number
 * when it is all digits and that player is in the game. A number for a player
 * who has not joined yet stays as the digits, so the caller asks again on a
 * later frame. */
static void followName(const char *follow, char *dest, size_t destLen) {
    int n = wbvRenderFollowNumber(follow, MAX_TANKS);

    snprintf(dest, destLen, "%s", follow);
    if (n >= 0 && lv_playersIsInUse((BYTE)n)) {
        lv_playersGetPlayerName((BYTE)n, dest, destLen);
    }
}

/* The place of 1.0 in draw.c's zoom table, or -1 when it has none. The reel
 * opens at the widest step, 0.5; the frames are drawn at 1x and scaled here
 * if -scale asks. */
static int zoomStep1x(void) {
    int i, count = lv_drawGetZoomStepCount();

    for (i = 0; i < count; i++) {
        if (lv_drawGetZoomStepValue(i) == 1.0f) {
            return i;
        }
    }
    return -1;
}

/* With no -view and no -follow: follow the lowest-numbered player who has a
 * tank on the map. Writes their name into dest. */
static bool followFirstTank(char *dest, size_t destLen) {
    BYTE i;

    for (i = 0; i < MAX_TANKS; i++) {
        if (!lv_playersIsInUse(i)) {
            continue;
        }
        lv_playersGetPlayerName(i, dest, destLen);
        if (lvEmbedFocusPlayerByName(dest)) {
            return true;
        }
    }
    return false;
}

/* Draws the visible slice of the reel's texture into frame (a render target
 * of outW by outH) with nearest-pixel scaling, puts the tank names over it as
 * the GIF export does, and reads the result back as an RGB24 surface; NULL on
 * a fault. */
static SDL_Surface *readFrame(SDL_Renderer *renderer, SDL_Texture *frame, int scale,
                              int outW, int outH) {
    void *tex = NULL;
    int texW = 0, texH = 0, srcX = 0, srcY = 0, srcW = 0, srcH = 0;
    SDL_FRect src, dst;
    float s[4], d[4];
    SDL_Surface *raw, *conv;
    bool ok;

    if (!lvEmbedFrameTexture(&tex, &texW, &texH, &srcX, &srcY, &srcW, &srcH) ||
        tex == NULL) {
        return NULL;
    }
    src.w = (float)(outW / scale);
    src.h = (float)(outH / scale);
    if (srcX + (int)src.w > texW) srcX = texW - (int)src.w;
    if (srcY + (int)src.h > texH) srcY = texH - (int)src.h;
    if (srcX < 0 || srcY < 0) {
        return NULL;
    }
    src.x = (float)srcX;
    src.y = (float)srcY;
    dst.x = 0.0f;
    dst.y = 0.0f;
    dst.w = (float)outW;
    dst.h = (float)outH;

    if (!SDL_SetRenderTarget(renderer, frame)) {
        return NULL;
    }
    SDL_SetTextureScaleMode((SDL_Texture *)tex, SDL_SCALEMODE_NEAREST);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    ok = SDL_RenderTexture(renderer, (SDL_Texture *)tex, &src, &dst);
    if (ok) {
        s[0] = src.x; s[1] = src.y; s[2] = src.w; s[3] = src.h;
        d[0] = dst.x; d[1] = dst.y; d[2] = dst.w; d[3] = dst.h;
        lvEmbedDrawTankLabels(s, d);
        /* Nothing unless -panels turned them on. */
        lvEmbedDrawPanels(d);
        raw = SDL_RenderReadPixels(renderer, NULL);
    } else {
        raw = NULL;
    }
    SDL_SetRenderTarget(renderer, NULL);
    if (raw == NULL) {
        return NULL;
    }
    if (raw->w != outW || raw->h != outH) {
        SDL_DestroySurface(raw);
        return NULL;
    }
    conv = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGB24);
    SDL_DestroySurface(raw);
    return conv;
}

int main(int argc, char **argv) {
    WbvRenderArgs args;
    char err[256];
    uint8_t *zip;
    size_t zipLen = 0;
    SDL_Window *window = NULL;
    SDL_Surface *canvas = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *frameTex = NULL;
    const char *driver;
    const char *wantDriver;
    bool gpu;
    char gpuWhyNot[512];
    int viewPxW, viewPxH, outW, outH;
    WbvOut *out = NULL;
    uint32_t startMs = 0, totalMs = 0, endMs, frames, frame, ticksDone = 0;
    char followTarget[PLAYER_NAME_LEN + 1];
    bool following = false;
    int zoomIndex;
    int rc = 1;

    if (!wbvRenderParseArgs(argc, argv, &args, err, sizeof(err))) {
        if (err[0] != '\0') {
            fprintf(stderr, "WbvRender: %s\n\n", err);
        }
        printUsage();
        return err[0] != '\0' ? 2 : 0;
    }

    /* A script that draws the 3D view needs the graphics card. The dummy
     * driver cannot load Vulkan, so such a run uses SDL's offscreen driver,
     * which opens no window either. On Apple systems the GPU's Metal driver
     * takes only a video driver that can make Metal views, which offscreen
     * cannot: there the default driver is used, and the one window made
     * (for the reel to borrow) is hidden. */
    gpu = args.script != NULL && wbvRenderScriptWantsGpu(args.script);
#if defined(__APPLE__)
    wantDriver = gpu ? NULL : "dummy";
#else
    wantDriver = gpu ? "offscreen" : "dummy";
#endif
    /* A run without the 3D view takes the dummy driver or nothing: a
     * build of SDL without it is a failure, not a reason to open a window
     * on a real one. A run with the 3D view that cannot get its driver
     * goes back to the dummy one below. */
    if (wantDriver != NULL) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, wantDriver);
    }
    gpuWhyNot[0] = '\0';
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        if (!gpu) {
            fprintf(stderr, "WbvRender: SDL_Init failed: %s\n", SDL_GetError());
            return 1;
        }
        snprintf(gpuWhyNot, sizeof(gpuWhyNot), "SDL's video for the graphics card did "
                 "not start: %s", SDL_GetError());
    } else {
        driver = SDL_GetCurrentVideoDriver();
        if (wantDriver != NULL && (driver == NULL || strcmp(driver, wantDriver) != 0)) {
            if (!gpu) {
                fprintf(stderr, "WbvRender: the %s video driver is not available "
                                "(got %s)\n", wantDriver, driver != NULL ? driver : "none");
                SDL_Quit();
                return 1;
            }
            snprintf(gpuWhyNot, sizeof(gpuWhyNot), "the %s video driver is not "
                     "available (got %s)", wantDriver, driver != NULL ? driver : "none");
        }
    }
    if (gpuWhyNot[0] != '\0') {
        /* A script with the 3D view whose graphics card cannot be reached
         * (macOS with no screen, say) draws the rest as a script without
         * it does, on the dummy driver; its 3D shots are left out or stop
         * the run as -script-skip-unbuilt says. */
        gpu = false;
        if (!args.quiet) {
            fprintf(stderr, "note: %s; the run goes on with the software renderer\n",
                    gpuWhyNot);
        }
        if (!wbvRenderScriptDummyVideo()) {
            SDL_Quit();
            return 1;
        }
    }
    if (!TTF_Init()) {
        fprintf(stderr, "WbvRender: TTF_Init failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    if (args.script != NULL) {
        WbvScriptArgs script;
        script.script = args.script;
        script.video = args.video;
        script.quiet = args.quiet;
        script.skipUnbuilt = args.skipUnbuilt;
        script.gpu = gpu;
        script.gpuWhyNot = gpuWhyNot[0] != '\0' ? gpuWhyNot : NULL;
        rc = wbvRenderScriptMain(&script);
        TTF_Quit();
        SDL_Quit();
        return rc;
    }

    viewPxW = args.viewW * TILE_SIZE_X;
    viewPxH = args.viewH * TILE_SIZE_Y;
    outW = viewPxW * args.scale;
    outH = viewPxH * args.scale;

    /* The reel wants a window to borrow. On the dummy driver it is only
     * a record in memory. */
    window = SDL_CreateWindow("WbvRender", viewPxW, viewPxH, SDL_WINDOW_HIDDEN);
    canvas = SDL_CreateSurface(viewPxW, viewPxH, SDL_PIXELFORMAT_ARGB8888);
    if (window == NULL || canvas == NULL) {
        fprintf(stderr, "WbvRender: could not make the dummy window: %s\n",
                SDL_GetError());
        goto done;
    }
    renderer = SDL_CreateSoftwareRenderer(canvas);
    if (renderer == NULL) {
        fprintf(stderr, "WbvRender: could not make the software renderer: %s\n",
                SDL_GetError());
        goto done;
    }

    zip = readFile(args.inPath, &zipLen);
    if (zip == NULL) {
        fprintf(stderr, "WbvRender: could not read %s\n", args.inPath);
        goto done;
    }

    /* This program steps the decoder itself, so the reel starts no timer
     * that would play ticks by the wall clock. */
    lvEmbedSetErrorsToStderr(true);
    lv_windowSetHostRunsTicks(true);
    if (!lvEmbedBegin(window, renderer, zip, zipLen, viewPxW, viewPxH)) {
        fprintf(stderr, "WbvRender: %s is not a log the viewer can load "
                        "(or the data folder beside WbvRender is missing)\n",
                args.inPath);
        goto done;
    }
    lvEmbedPause();
    /* The markers' pulse on the recording's time, not the wall clock's, so
     * the same span gives the same frames on every run. */
    lvEmbedSetFixedClock(true);
    zoomIndex = zoomStep1x();
    if (zoomIndex < 0) {
        fprintf(stderr, "WbvRender: the log viewer has no 1x zoom step\n");
        goto done;
    }
    lv_clientMutexWaitFor();
    lv_drawSetZoomStep(zoomIndex, viewPxW / 2, viewPxH / 2);
    lv_clientMutexRelease();
    lvEmbedSetViewportSize(viewPxW, viewPxH);
    if (lv_screenGetSizeX() != args.viewW || lv_screenGetSizeY() != args.viewH) {
        fprintf(stderr, "WbvRender: the view is %ux%u squares, not %dx%d\n",
                (unsigned)lv_screenGetSizeX(), (unsigned)lv_screenGetSizeY(),
                args.viewW, args.viewH);
        goto done;
    }
    if (args.self != NULL) {
        lvEmbedSetSelfName(args.self);
    }
    lvEmbedSetShowPanels(args.panels);

    lvEmbedSeekToTime(args.fromMs);
    lvEmbedGetProgress(&startMs, &totalMs);
    endMs = totalMs;
    if (args.haveTo && args.toMs < endMs) {
        endMs = args.toMs;
    }
    if (startMs >= endMs) {
        fprintf(stderr, "WbvRender: the game is %u.%03u s long; nothing to draw "
                        "from %u.%03u s\n",
                totalMs / 1000u, totalMs % 1000u, startMs / 1000u, startMs % 1000u);
        goto done;
    }
    frames = wbvRenderFrameCount(endMs - startMs, args.fps);

    if (!args.quiet) {
        fprintf(stderr, "WbvRender: %s, game %u.%03u s; frames %u.%03u s to "
                        "%u.%03u s, %u frames at %d fps, %dx%d pixels\n",
                args.inPath, totalMs / 1000u, totalMs % 1000u,
                startMs / 1000u, startMs % 1000u, endMs / 1000u, endMs % 1000u,
                frames, args.fps, outW, outH);
        fprintf(stderr, "WbvRender: players at the first frame:\n");
        listPlayers();
    }

    if (args.haveView) {
        lvEmbedSetViewTopLeft(args.viewX, args.viewY);
    }

    if (args.rawOut) {
        out = wbvOutRaw(err, sizeof(err));
    } else if (args.video != NULL) {
        /* WINBOLO_FFMPEG, when set, says how ffmpeg is run, as it does for a
         * script. */
        static char ffBuf[LV_DIR_PATH_MAX];
        static const char *ffWords[LV_DIR_COMMAND_WORDS_MAX];
        const char *env = SDL_getenv("WINBOLO_FFMPEG");
        const char *const *command = NULL;

        if (env != NULL && env[0] != '\0') {
            if (lvDirCommandWords(env, ffBuf, sizeof(ffBuf), ffWords,
                                  LV_DIR_COMMAND_WORDS_MAX) < 1) {
                fprintf(stderr, "WbvRender: WINBOLO_FFMPEG is not a command: %s\n", env);
                goto done;
            }
            command = ffWords;
        }
        out = wbvOutFfmpeg(command, args.video, outW, outH, args.fps, args.crf,
                           args.preset, err, sizeof(err));
    } else {
        /* The longest name is the last frame's; refuse a folder too long for
         * it here rather than cut every name short. The folder itself is made
         * first, so a folder that cannot be made is said as such and not as a
         * frame that could not be written. Its name is used as it is, so a
         * {frame} or {shot} in it stays. */
        char probe[WBV_RENDER_PATH_MAX];
        int len = snprintf(probe, sizeof(probe), "%s/frame_%06u.png",
                           args.outDir, frames - 1u);
        if (len < 0 || (size_t)len >= sizeof(probe)) {
            fprintf(stderr, "WbvRender: the -out folder name is too long "
                            "(the frame paths must be under %d bytes)\n",
                    WBV_RENDER_PATH_MAX);
            goto done;
        }
        if (!SDL_CreateDirectory(args.outDir)) {
            fprintf(stderr, "WbvRender: could not make the folder %s: %s\n",
                    args.outDir, SDL_GetError());
            goto done;
        }
        out = wbvOutPng(args.outDir, "frame_{frame}.png", 6, err, sizeof(err));
    }
    if (out == NULL) {
        fprintf(stderr, "WbvRender: %s\n", err);
        goto done;
    }

    /* Each frame is drawn here at the output size, then read back. */
    frameTex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                 SDL_TEXTUREACCESS_TARGET, outW, outH);
    if (frameTex == NULL) {
        fprintf(stderr, "WbvRender: could not make the frame texture: %s\n",
                SDL_GetError());
        goto done;
    }

    for (frame = 0; frame < frames; frame++) {
        uint32_t want = wbvRenderFrameTicks(frame, args.fps);
        if (want > ticksDone) {
            lvEmbedStepTicks((int)(want - ticksDone));
            ticksDone = want;
        }
        /* A player who has not joined yet, or is dead, has no tank to
         * follow; keep asking until they have one. After that the camera
         * stays with them on its own. A player number is turned into a name
         * again on each try, so it works from the frame that player joins. */
        if (!args.haveView && !following) {
            if (args.follow != NULL) {
                followName(args.follow, followTarget, sizeof(followTarget));
                following = lvEmbedFocusPlayerByName(followTarget);
            } else {
                following = followFirstTank(followTarget, sizeof(followTarget));
            }
            if (following && !args.quiet) {
                fprintf(stderr, "WbvRender: following %s from frame %u\n",
                        followTarget, frame);
            }
        }
        lv_windowNeedRedraw();
        {
            SDL_Surface *pic = readFrame(renderer, frameTex, args.scale, outW, outH);
            if (pic == NULL) {
                fprintf(stderr, "WbvRender: could not read frame %u: %s\n", frame,
                        SDL_GetError());
                goto done;
            }
            if (!wbvOutPut(out, pic, NULL, (int)frame, err, sizeof(err))) {
                fprintf(stderr, "WbvRender: %s\n", err);
                goto done;
            }
        }
        if (wbvOutGone(out)) {
            /* The reader went away (ffmpeg stopped): not an error. */
            break;
        }
        if (!args.quiet && (frame % 250u) == 0u && frame > 0u) {
            fprintf(stderr, "WbvRender: frame %u of %u\n", frame, frames);
        }
    }
    if (args.follow != NULL && !following) {
        fprintf(stderr, "WbvRender: never found a tank for '%s' to follow; "
                        "the players are:\n", args.follow);
        listPlayers();
    }
    {
        WbvOut *closing = out;
        out = NULL;
        if (!wbvOutClose(closing, err, sizeof(err))) {
            fprintf(stderr, "WbvRender: %s\n", err);
            goto done;
        }
    }
    if (!args.quiet) {
        fprintf(stderr, "WbvRender: wrote %u frames%s%s\n", frame,
                args.video != NULL ? " into " : "",
                args.video != NULL ? args.video : "");
    }
    rc = 0;

done:
    if (out != NULL) {
        wbvOutClose(out, err, sizeof(err));
    }
    if (frameTex != NULL) SDL_DestroyTexture(frameTex);
    lvEmbedEnd();
    if (renderer != NULL) SDL_DestroyRenderer(renderer);
    if (canvas != NULL) SDL_DestroySurface(canvas);
    if (window != NULL) SDL_DestroyWindow(window);
    TTF_Quit();
    SDL_Quit();
    return rc;
}
