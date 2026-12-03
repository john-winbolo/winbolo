/*
 * imgui_clip_gif.cpp - GIFs of the map and the Clips window in the Log Viewer
 *
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * See imgui_clip_gif.h. Recording mode is the game's (lobby_reel.cpp), made
 * with the same code: its state, the length, the crop and the file name come
 * from clip_gif_core.h, its controls from clip_gif_controls.h, and Preview
 * clip, Save clip, the progress window and where the GIF goes from
 * clip_gif_capture.h. This file gives that code the viewer's log as a
 * ClipGifReplay, the part of the map that shows and the players of the log.
 */

#include "imgui_clip_gif.h"

#include "../../gui/sdl3/dialogs/clip_gif_gallery.h"  /* CLIP_GIF_GALLERY_BUILT */

#if CLIP_GIF_GALLERY_BUILT

#include "imgui.h"
#include "../../gui/lang.h"
#include "../../gui/sdl3/dialogs/clip_gif_core.h"
#include "../../gui/sdl3/dialogs/clip_gif_controls.h"
#include "../../gui/sdl3/dialogs/clip_gif_capture.h"
#include "../../gui/sdl3/dialogs/imgui_dialog_utils.h"  /* imguiLoadSvgIconWhite */
#include "imgui_game_viewport.h"  /* lv_imgui_game_viewport_mouse_held */
#include "imgui_main_menu.h"      /* lv_g_reset_window_positions */
#include "platform_config.h"      /* the GIF window's place */
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" {
#include "logviewer.h"
#include "../lv_host.h"
#include "../lv_host_dock.h"   /* lvHostMapArea */
#include "../backend.h"
#include "../draw.h"
#include "../blocks.h"
#include "../clientmutex.h"
#include "../tiles.h"
#include "../game_view3d.h"
}

/* The size the GIF button's picture is made at. */
static const int LV_GIF_PICTURE_PX = 32;

typedef struct LvGifState {
    /* Recording mode: on or off, the crop frame and the length. Back to
     * CLIP_GIF_MODE_INIT with each log that opens. */
    ClipGifMode     mode       = CLIP_GIF_MODE_INIT;
    /* Which part of the crop frame the mouse holds. */
    ClipGifCropDrag drag       = { 0, false };
    /* The GIF button's picture (data/ui/picture.svg, as the game's), and
     * the renderer it was made for. Made the first time it is drawn. */
    SDL_Renderer   *pictureFor = nullptr;
    SDL_Texture    *picture    = nullptr;

    /* The preview and the capture (clip_gif_capture.h). */
    ClipGifSession  session    = {};
    /* The size of the render target when the capture started. A zoom or a
     * window size change makes a new target, and the crop then means
     * nothing, so the capture stops. */
    int         targetW        = 0;
    int         targetH        = 0;
    /* The capture is of the 3D scene, which was on when it started: its
     * frames are the scene drawn again for each (lv_view3dCaptureFrame). */
    bool        scene3d        = false;
    /* Whether the sounds played before the capture, to put back after it. */
    bool        restoreSound   = false;

    /* The id of the open log (clipGifGameIdFromBytes), and what it was made
     * from, so a log is read for it once only. */
    char        gameId[CLIP_GIF_META_GAME_LEN] = "";
    char        gameIdPath[1024]               = "";
    const void *gameIdData                     = nullptr;
    size_t      gameIdLen                      = 0;
    bool        gameIdSet                      = false;
} LvGifState;

static LvGifState s_gif;

/* ── The open log's id ────────────────────────────────────────────── */

/* The id the gallery puts the GIFs of the open log first with. It is the
 * id of the log file's bytes, the same id the game's replay gives the same
 * file, so a GIF made in either place is listed with its game in both. */
static const char *lvGifGameId(void) {
    if (g_lv == NULL || !g_lv->isLoaded) {
        return "";
    }
    const char    *path = NULL;
    const uint8_t *data = NULL;
    size_t         len  = 0;
    lv_clientMutexWaitFor();
    int src = lv_blocksGetSource(&path, &data, &len);
    lv_clientMutexRelease();

    if (src == LV_LOG_SOURCE_FILE && path != NULL) {
        if (s_gif.gameIdSet && s_gif.gameIdData == NULL &&
            SDL_strcmp(s_gif.gameIdPath, path) == 0) {
            return s_gif.gameId;
        }
        s_gif.gameId[0] = '\0';
        /* Read a piece at a time: the id is the same as the one of the
         * whole file's bytes, without the whole log in memory. */
        SDL_IOStream *io = SDL_IOFromFile(path, "rb");
        if (io != NULL) {
            uint64_t h = clipGifGameIdBegin();
            uint64_t total = 0;
            static unsigned char buf[64 * 1024];
            size_t got;
            while ((got = SDL_ReadIO(io, buf, sizeof(buf))) > 0) {
                h = clipGifGameIdAdd(h, buf, got);
                total += got;
            }
            /* A read that stopped before the end of the file: the hash is
             * of a part only, so keep no id. */
            if (SDL_GetIOStatus(io) != SDL_IO_STATUS_EOF) {
                total = 0;
            }
            SDL_CloseIO(io);
            if (total > 0) {
                clipGifGameIdEnd(h, s_gif.gameId, sizeof(s_gif.gameId));
            }
        }
        SDL_strlcpy(s_gif.gameIdPath, path, sizeof(s_gif.gameIdPath));
        s_gif.gameIdData = NULL;
        s_gif.gameIdLen  = 0;
        s_gif.gameIdSet  = true;
        return s_gif.gameId;
    }
    if (src == LV_LOG_SOURCE_MEMORY && data != NULL) {
        if (s_gif.gameIdSet && s_gif.gameIdData == data &&
            s_gif.gameIdLen == len) {
            return s_gif.gameId;
        }
        clipGifGameIdFromBytes(data, len, s_gif.gameId, sizeof(s_gif.gameId));
        s_gif.gameIdPath[0] = '\0';
        s_gif.gameIdData = data;
        s_gif.gameIdLen  = len;
        s_gif.gameIdSet  = true;
        return s_gif.gameId;
    }
    return "";
}

static void lvGifForgetGameId(void) {
    s_gif.gameId[0]     = '\0';
    s_gif.gameIdPath[0] = '\0';
    s_gif.gameIdData    = nullptr;
    s_gif.gameIdLen     = 0;
    s_gif.gameIdSet     = false;
}

/* ── The log, as the shared capture sees it ───────────────────────── */

/* The log time now and the length of the log, both from the start of the
 * part of the log the viewer shows (as the Controls panel shows them). */
static void lvGifProgress(void *user, uint32_t *curMs, uint32_t *totalMs) {
    (void)user;
    size_t pos = 0, size = 0;
    uint32_t cur = 0, total = 0;
    lv_clientMutexWaitFor();
    lv_screenGetLogProgress(&pos, &size, &cur, &total);
    lv_clientMutexRelease();
    *curMs   = cur;
    *totalMs = total;
}

static bool lvGifIsPlaying(void *user) {
    (void)user;
    return g_lv != NULL && g_lv->playIsPlaying;
}

static void lvGifPlay(void *user) {
    (void)user;
    if (g_lv == NULL || !g_lv->isLoaded) {
        return;
    }
    lv_windowPlay();
}

static void lvGifPause(void *user) {
    (void)user;
    lv_windowPause();
}

/* ms is from the start of the part of the log the viewer shows; the seek
 * takes an absolute log time. */
static void lvGifSeek(void *user, uint32_t ms) {
    (void)user;
    lv_clientMutexWaitFor();
    lv_screenSeekToTimeMs(lv_screenWindowStartMs() + ms);
    lv_clientMutexRelease();
    if (g_lv != NULL) {
        g_lv->wantScreenUpdate = TRUE;
    }
    lv_windowNeedRedraw();
}

/* On: the sounds stop (the ticks of a capture go by many times faster than
 * real time, and their sounds would all play at once). Off: they go back. */
static void lvGifCaptureMode(void *user, bool on) {
    (void)user;
    if (on) {
        s_gif.restoreSound = (g_lv != NULL && g_lv->isSoundsPlaying);
        if (g_lv != NULL) {
            g_lv->isSoundsPlaying = FALSE;
        }
        return;
    }
    if (g_lv != NULL) {
        g_lv->isSoundsPlaying = s_gif.restoreSound ? TRUE : FALSE;
        g_lv->wantScreenUpdate = TRUE;
    }
    lv_windowNeedRedraw();
}

/* Render-target pixels to each pixel of the map at 1x (16 a square): the
 * map is drawn into the target at more than one when it is zoomed in. The
 * crop and the view below are in pixels of the map at 1x, so a GIF shows
 * the same part of the map, at the same size, at every scale. */
static int lvGifTexelScale(void *user) {
    (void)user;
    int k = (int)lv_windowGetZoomFactor();
    return (k > 0) ? k : 1;
}

/* The scale the map is drawn at: frame buffer pixels per pixel of the map
 * at 1x at the last blit (the zoom times the display's pixel density). 1
 * before the map has been drawn. */
static float lvGifScale(void *user) {
    float src[4], dst[4], pxScale = 1.0f;
    /* The 3D scene is drawn at the window's own pixels. */
    if (lv_view3dHasInput()) {
        return 1.0f;
    }
    if (!lv_drawGetMapBlit(src, dst, &pxScale) || src[2] <= 0.0f) {
        return 1.0f;
    }
    return dst[2] / (src[2] / (float)lvGifTexelScale(user));
}

/* The names over a GIF frame, as the blit draws them over the map. */
static void lvGifDrawNames(void *user, SDL_Renderer *renderer,
                           const SDL_FRect *src, const SDL_FRect *dst) {
    (void)user;
    (void)renderer;
    /* The 3D scene's names are drawn with the panels, not into the scene. */
    if (s_gif.scene3d) {
        return;
    }
    lv_drawTankLabelsOver(LV_TANK_LABELS_EXPORT, src, dst);
}

/* One frame: the log moves on one frame's ticks and the map is drawn into
 * the render target. False when the frame cannot be made: no map shows, or
 * the render target is not the one the crop was made for. *ended is set
 * when the log has no more to play. */
static bool lvGifAdvance(void *user, bool *ended) {
    (void)user;
    *ended = false;
    if (g_lv == NULL || !g_lv->isLoaded || g_lv->gameView) {
        return false;
    }
    int texW = 0, texH = 0;
    if (s_gif.scene3d) {
        /* The log moves on and the scene is drawn again into its copy. */
        lv_clientMutexWaitFor();
        for (int i = 0; i < CLIP_GIF_TICKS_PER_FRAME; i++) {
            lv_screenLogTick();
        }
        bool playing3d = g_lv->isPlaying ? true : false;
        lv_clientMutexRelease();
        if (!lv_view3dCaptureSize(&texW, &texH) || texW != s_gif.targetW ||
            texH != s_gif.targetH ||
            lv_view3dCaptureFrame((float)CLIP_GIF_TICKS_PER_FRAME * 0.02f) == NULL) {
            return false;
        }
        *ended = !playing3d;
        return true;
    }
    lv_clientMutexWaitFor();
    for (int i = 0; i < CLIP_GIF_TICKS_PER_FRAME; i++) {
        lv_screenLogTick();
    }
    lv_screenUpdate(redraw);
    lv_drawGetGameTargetSize(&texW, &texH);
    bool playing = g_lv->isPlaying ? true : false;
    lv_clientMutexRelease();

    if (texW != s_gif.targetW || texH != s_gif.targetH) {
        return false;
    }
    *ended = !playing;
    return true;
}

static bool lvGifTarget(void *user, SDL_Renderer **renderer,
                        SDL_Texture **texture) {
    (void)user;
    if (g_lv == NULL) {
        return false;
    }
    *renderer = g_lv->renderer;
    /* The copy the last advance drew; a frame of it now when there has been
     * none yet. */
    *texture  = s_gif.scene3d ? lv_view3dCaptureFrame(0.0f)
                              : lv_drawGetGameTexture();
    return *texture != NULL;
}

static const ClipGifReplay s_lvReplay = {
    NULL, lvGifProgress, lvGifIsPlaying, lvGifPlay, lvGifPause, lvGifSeek,
    lvGifCaptureMode, lvGifAdvance, lvGifTarget, lvGifScale, lvGifDrawNames,
    lvGifTexelScale
};

/* ── Save clip ────────────────────────────────────────────────────── */

/* The map as the last blit drew it into the window: the pixels of the map at
 * 1x that show in the map area (*slice, see clipGifBlitView), and the box in
 * window points they are drawn in (*view), which the crop frame is drawn on
 * and is a fraction of. *blitX, *blitY are where the blit's own slice of the
 * map started. False in the game view, and when no map shows. */
static bool lvGifMapView(ClipGifRect *slice, ClipGifBox *view, int *blitX,
                         int *blitY) {
    float src[4], dst[4], pxScale = 1.0f;
    if (g_lv == NULL || !g_lv->isLoaded || g_lv->gameView) {
        return false;
    }
    /* lv_drawGetMapBlit gives the slice in render-target pixels. */
    {
        const float k = (float)lvGifTexelScale(nullptr);
        src[0] /= k;
        src[1] /= k;
        src[2] /= k;
        src[3] /= k;
    }
    float ax = 0.0f, ay = 0.0f, aw = 0.0f, ah = 0.0f;
    lvHostMapArea(&ax, &ay, &aw, &ah);
    {
        /* The 3D scene: all of it shows, over the map's part of the window. */
        int sceneW = 0, sceneH = 0;
        if (lv_view3dHasInput()) {
            if (!lv_view3dCaptureSize(&sceneW, &sceneH)) {
                return false;
            }
            slice->x = 0;
            slice->y = 0;
            slice->w = sceneW;
            slice->h = sceneH;
            view->x0 = ax;
            view->y0 = ay;
            view->x1 = ax + aw;
            view->y1 = ay + ah;
            if (blitX != NULL) *blitX = 0;
            if (blitY != NULL) *blitY = 0;
            return true;
        }
    }
    if (!lv_drawGetMapBlit(src, dst, &pxScale)) {
        return false;
    }
    const ClipGifBox s = { src[0], src[1], src[0] + src[2], src[1] + src[3] };
    const ClipGifBox d = { dst[0], dst[1], dst[0] + dst[2], dst[1] + dst[3] };
    const ClipGifBox a = { ax, ay, ax + aw, ay + ah };
    if (!clipGifBlitView(&s, &d, &a, pxScale, slice, view)) {
        return false;
    }
    if (blitX != NULL) *blitX = (int)floorf(src[0] + 0.5f);
    if (blitY != NULL) *blitY = (int)floorf(src[1] + 0.5f);
    return true;
}

/* The gallery's metadata: the time now, the map, the players of the log and
 * the id of the log. */
static void lvGifFillMeta(ClipGifMeta *m, const char *mapName) {
    clipGifMetaBeginNow(m, lvGifGameId(), mapName);

    static LvRosterRow rows[LV_ROSTER_MAX];
    lv_clientMutexWaitFor();
    int n = lv_screenGetRoster(rows, LV_ROSTER_MAX);
    lv_clientMutexRelease();
    for (int i = 0; i < n; i++) {
        clipGifMetaAddPlayer(m, rows[i].name);
    }
}

/* The part of the map that showed at the last blit (lvGifMapView), read
 * before the start draws the map again. */
typedef struct LvGifShown {
    bool        have;
    ClipGifRect shown;
    int         blitX;
    int         blitY;
} LvGifShown;

/* After the seek: the map drawn again, and the part of the map that shows,
 * in pixels of the map at 1x, from where the camera is now. */
static bool lvGifStartView(void *user, ClipGifRect *out, int *texW,
                           int *texH) {
    const LvGifShown *was = (const LvGifShown *)user;
    int srcX = 0, srcY = 0;
    if (s_gif.scene3d) {
        if (!lv_view3dCaptureSize(texW, texH)) {
            return false;
        }
        s_gif.targetW = *texW;
        s_gif.targetH = *texH;
        out->x = 0;
        out->y = 0;
        out->w = *texW;
        out->h = *texH;
        return lv_view3dCaptureFrame(0.0f) != NULL;
    }
    lv_clientMutexWaitFor();
    lv_screenUpdate(redraw);
    lv_screenGetSubOffset(&srcX, &srcY);
    int srcW = (int)lv_screenGetSizeX() * TILE_SIZE_X;
    int srcH = (int)lv_screenGetSizeY() * TILE_SIZE_Y;
    lv_drawGetGameTargetSize(texW, texH);
    lv_clientMutexRelease();
    if (was->have) {
        /* Only the part that shows: the drawing above can have moved the
         * camera, and the crop frame names a place on the view, not on the
         * map. */
        srcX += was->shown.x - was->blitX;
        srcY += was->shown.y - was->blitY;
        srcW = was->shown.w;
        srcH = was->shown.h;
    }
    /* The target's size in its own pixels, for lvGifAdvance to see a new
     * target by; the capture is given it in pixels of the map at 1x, the
     * units of the crop. */
    s_gif.targetW = *texW;
    s_gif.targetH = *texH;
    *texW /= lvGifTexelScale(nullptr);
    *texH /= lvGifTexelScale(nullptr);
    out->x = srcX;
    out->y = srcY;
    out->w = srcW;
    out->h = srcH;
    return lv_drawGetGameTexture() != NULL;
}

/* Starts a capture of the GIF's span on the zoomed timeline
 * (clipGifCaptureStart). The frames are the map as it is shown now: the
 * same zoom, the same place, the same camera, the same colours, and they
 * are the part of the map in the crop frame (clipGifChooseCrop, as the
 * game's replay has it). */
static void lvGifStart(void) {
    if (!lv_clip_gif_can_make()) {
        return;
    }
    LvGifShown was = { false, { 0, 0, 0, 0 }, 0, 0 };
    ClipGifBox view = { 0.0f, 0.0f, 0.0f, 0.0f };
    s_gif.scene3d = lv_view3dHasInput();
    was.have = lvGifMapView(&was.shown, &view, &was.blitX, &was.blitY);

    ClipGifStartFrom from = {};
    from.user = &was;
    from.view = lvGifStartView;
    char mapName[64];
    mapName[0] = '\0';
    /* The timer thread may still be playing the log, so the name is read
     * under the client mutex, as logviewer.c reads it. */
    lv_clientMutexWaitFor();
    lv_screenGetMapName(mapName);
    lv_clientMutexRelease();
    mapName[sizeof(mapName) - 1] = '\0';
    ClipGifMeta meta;
    lvGifFillMeta(&meta, mapName);
    clipGifCaptureStart(&s_gif.session, &s_lvReplay, &s_gif.mode, &from,
                        mapName, &meta);
}

/* ── The calls the host makes ─────────────────────────────────────── */

bool lv_clip_gif_available(void) {
    return true;
}

bool lv_clip_gif_can_toggle_mode(void) {
    return g_lv != NULL && g_lv->isLoaded && !lv_screenSpecIsLiveMode() &&
           !clipGifCaptureActive(&s_gif.session);
}

bool lv_clip_gif_mode_on(void) {
    return s_gif.mode.on;
}

void lv_clip_gif_toggle_mode(void) {
    if (lv_clip_gif_can_toggle_mode()) {
        clipGifModeToggle(&s_gif.mode, clipGifCaptureActive(&s_gif.session));
    }
}

bool lv_clip_gif_tools_shown(void) {
    return g_lv != NULL && g_lv->isLoaded && !lv_screenSpecIsLiveMode() &&
           clipGifToolsShown(s_gif.mode.on,
                             clipGifCaptureActive(&s_gif.session));
}

bool lv_clip_gif_can_make(void) {
    return lv_clip_gif_can_toggle_mode() && !g_lv->gameView;
}

void lv_clip_gif_debug_make(void) {
    if (!lv_clip_gif_can_toggle_mode()) {
        return;
    }
    if (!s_gif.mode.on) {
        lv_clip_gif_toggle_mode();
    }
    lvGifStart();
}

bool lv_clip_gif_active(void) {
    return clipGifCaptureActive(&s_gif.session);
}

void lv_clip_gif_capture_step(void) {
    clipGifCaptureStep(&s_gif.session, &s_lvReplay);
}

/* ── The crop frame on the map ────────────────────────────────────── */

/* True when the crop frame shows on the map now (whenever the GIF controls
 * show), with *view the box of the map it is drawn on and *slice the
 * pixels of the map at 1x that show in it. */
static bool lvGifFrameView(ClipGifBox *view, ClipGifRect *slice) {
    if (!lv_clip_gif_tools_shown()) {
        return false;
    }
    return lvGifMapView(slice, view, NULL, NULL);
}

bool lv_clip_gif_frame_has_mouse(void) {
    if (s_gif.drag.dragging) {
        return true;
    }
    ClipGifBox  view;
    ClipGifRect slice;
    if (clipGifCaptureActive(&s_gif.session) ||
        !lvGifFrameView(&view, &slice)) {
        return false;
    }
    clipGifModeFitFrame(&s_gif.mode, slice.w, slice.h);
    const ImGuiIO &io = ImGui::GetIO();
    if (io.WantCaptureMouse || !ImGui::IsMousePosValid()) {
        return false;
    }
    const ClipGifBox box = clipGifFrameToBox(&s_gif.mode.frame, &view);
    return clipGifFrameHit(&box, io.MousePos.x, io.MousePos.y,
                           CLIP_GIF_CROP_GRAB_PX) != 0;
}

/* The crop frame over the map. The map is not an ImGui item (draw.c blits
 * it straight into the window), so the frame goes on the background draw
 * list, under every panel, and takes a press only where no panel is. */
static void lvGifRenderFrame(void) {
    ClipGifBox  view;
    ClipGifRect slice;
    if (!lvGifFrameView(&view, &slice)) {
        s_gif.drag.grab = 0;
        s_gif.drag.dragging = false;
        return;
    }
    clipGifCropFrame("##lvgifcrop", ImGui::GetBackgroundDrawList(),
                     ImVec2(view.x0, view.y0),
                     ImVec2(view.x1 - view.x0, view.y1 - view.y0),
                     &s_gif.mode, slice.w, slice.h, &s_gif.drag,
                     clipGifCaptureActive(&s_gif.session),
                     lv_imgui_game_viewport_mouse_held(), false);
}

/* ── The GIF window ───────────────────────────────────────────────── */

/* The GIF button's picture, made the first time it is drawn on a renderer.
 * 0 when the file is not there: the button then shows "GIF". */
static ImTextureID lvGifPicture(void) {
    if (g_lv == NULL || g_lv->renderer == NULL) {
        return (ImTextureID)0;
    }
    if (s_gif.pictureFor != g_lv->renderer) {
        /* The picture of another renderer went with that renderer. */
        s_gif.pictureFor = g_lv->renderer;
        s_gif.picture = imguiLoadSvgIconWhite(g_lv->renderer,
                                              "data/ui/picture.svg",
                                              LV_GIF_PICTURE_PX);
        if (s_gif.picture == NULL) {
            /* An installed build finds data/ from where the program is, not
             * from the working directory. */
            const char *base = SDL_GetBasePath();
            if (base != NULL) {
                char path[1024];
                SDL_snprintf(path, sizeof(path), "%sdata/ui/picture.svg", base);
                s_gif.picture = imguiLoadSvgIconWhite(g_lv->renderer, path,
                                                      LV_GIF_PICTURE_PX);
            }
        }
        if (s_gif.picture != NULL) {
            SDL_SetTextureScaleMode(s_gif.picture, SDL_SCALEMODE_LINEAR);
        }
    }
    return (ImTextureID)(intptr_t)s_gif.picture;
}

/* The box the GIF window goes over: the Controls panel, or none. */
static bool  s_anchorSet = false;
static float s_anchor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
/* View > Reset Window Positions was chosen. The host clears its flag after
 * the panels and before lv_clip_gif_render, so the panel's call here sees
 * it for the GIF window. */
static bool  s_placeReset = false;

void lv_clip_gif_set_anchor(bool set, float x0, float y0, float x1, float y1) {
    if (lv_g_reset_window_positions) {
        s_placeReset = true;
    }
    s_anchorSet = set;
    s_anchor[0] = x0;
    s_anchor[1] = y0;
    s_anchor[2] = x1;
    s_anchor[3] = y1;
}

/* The GIF window of recording mode (clipGifToolsWindow): Preview clip,
 * Save clip, Cancel, the length, the Clips button and the zoomed timeline.
 * Over the Controls panel until the player drags it; the dragged place is
 * kept in [LOGVIEWER] "GifWindow.X" and "GifWindow.Y" (-1 for never moved),
 * and View > Reset Window Positions forgets it. */
static void lvGifRenderWindow(void) {
    static ClipGifWindowPlace s_place = CLIP_GIF_WINDOW_PLACE_INIT;
    static bool s_placeRead = false;
    if (!s_placeRead) {
        s_placeRead = true;
        clipGifWindowPlaceLoad(
            &s_place, lv_platform_config_get_int("LOGVIEWER", "GifWindow.X", -1),
            lv_platform_config_get_int("LOGVIEWER", "GifWindow.Y", -1));
    }
    if (s_placeReset) {
        s_placeReset = false;
        if (clipGifWindowPlaceForget(&s_place)) {
            lv_platform_config_set_int("LOGVIEWER", "GifWindow.X", -1);
            lv_platform_config_set_int("LOGVIEWER", "GifWindow.Y", -1);
        }
    }
    if (!lv_clip_gif_tools_shown()) {
        return;
    }
    /* With the Controls panel shut: the bottom middle of the screen. */
    float ax0 = s_anchor[0], ay0 = s_anchor[1], ax1 = s_anchor[2], ay1 = s_anchor[3];
    if (!s_anchorSet) {
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        const float w = 420.0f;
        ax0 = vp->Pos.x + (vp->Size.x - w) * 0.5f;
        ax1 = ax0 + w;
        ay0 = ay1 = vp->Pos.y + vp->Size.y;
    }
    const ImTextureID picture = lvGifPicture();
    const ClipGifWindowPressed pressed = clipGifToolsWindow(
        "LvGifWindow", &s_gif.session, &s_lvReplay, &s_gif.mode,
        lv_clip_gif_can_make(), (const void *)(intptr_t)picture, ax0, ay0,
        ax1, ay1, &s_place);
    int px = 0, py = 0;
    if (clipGifWindowPlaceTake(&s_place, &px, &py)) {
        lv_platform_config_set_int("LOGVIEWER", "GifWindow.X", px);
        lv_platform_config_set_int("LOGVIEWER", "GifWindow.Y", py);
    }
    if (pressed.preview) {
        clipGifPreviewToggle(&s_gif.session, &s_lvReplay, &s_gif.mode);
    }
    if (pressed.save) {
        lvGifStart();
    }
    if (pressed.gallery) {
        clipGifGalleryOpen();
    }
}

void lv_clip_gif_seek_marker(float minX, float minY, float maxX, float maxY,
                             bool seeking, uint32_t seekMs, uint32_t totalMs) {
    if (!lv_clip_gif_tools_shown()) {
        return;
    }
    /* A press or a drag on the slider takes the span with it, so the span
     * and the playhead stay together. Not while a GIF is made. */
    const bool capturing = clipGifCaptureActive(&s_gif.session);
    if (seeking && !capturing) {
        clipGifSpanCentre(&s_gif.mode, seekMs, totalMs);
    }
    clipGifSpanTint(ImVec2(minX, minY), ImVec2(maxX, maxY), &s_gif.mode,
                    totalMs, capturing);
}

/* ── Windows ──────────────────────────────────────────────────────── */

void lv_clip_gif_render(void) {
    if (g_lv == NULL) {
        return;
    }
    const float s = ImGui::GetFontSize() / 18.0f;
    /* The preview ends at the end of its clip, and lets go when the player
     * pauses or moves the log, or turns recording mode off. */
    clipGifPreviewPoll(&s_gif.session, &s_lvReplay,
                       s_gif.mode.on && lv_clip_gif_tools_shown());
    clipGifGalleryPoll();
    lvGifRenderFrame();
    lvGifRenderWindow();
    /* The Controls panel sets the box again next frame if it is drawn; the
     * game view draws no panel. */
    s_anchorSet = false;
    clipGifCaptureRender(&s_gif.session, &s_lvReplay, s);

    ClipGifGalleryHost host;
    host.renderer  = g_lv->renderer;
    host.window    = g_lv->window;
    host.gameId    = clipGifGalleryIsOpen() ? lvGifGameId() : "";
    host.emptyText = STR_LV_CLIPS_EMPTY;
    clipGifGalleryRender(s, &host);
}

void lv_clip_gif_toggle_gallery(void) {
    /* Not while a GIF is made: its progress window is over everything. */
    if (clipGifCaptureActive(&s_gif.session)) {
        return;
    }
    if (clipGifGalleryIsOpen()) {
        clipGifGalleryClose();
    } else {
        clipGifGalleryOpen();
    }
}

bool lv_clip_gif_gallery_is_open(void) {
    return clipGifGalleryIsOpen();
}

void lv_clip_gif_cancel(void) {
    /* The log is not moved back: another log is about to open. */
    clipGifSessionReset(&s_gif.session, &s_lvReplay, false);
    /* A new log starts with recording mode off, as a new replay does in the
     * game. */
    clipGifModeReset(&s_gif.mode);
    s_gif.drag.grab = 0;
    s_gif.drag.dragging = false;
    lvGifForgetGameId();
}

void lv_clip_gif_session_end(void) {
    lv_clip_gif_cancel();
    /* Only on the renderer it was made on, while that renderer is still
     * there; the picture of a renderer that is gone went with it. */
    if (s_gif.picture != NULL && g_lv != NULL &&
        g_lv->renderer == s_gif.pictureFor) {
        SDL_DestroyTexture(s_gif.picture);
    }
    s_gif.picture = nullptr;
    s_gif.pictureFor = nullptr;
    clipGifGalleryShutdown();
}

/* Where CLIP_GIF_GALLERY_BUILT is 0, imgui_clip_gif.h has static inline
 * versions of these calls that do nothing, so this file defines none. */

#endif /* CLIP_GIF_GALLERY_BUILT */
