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
 * Name:          lv_embed.c
 * Purpose:
 *   The ImGui-free half of the host bring-up and teardown,
 *   shared by the standalone viewer, the spectator and the
 *   embed, plus the embedded reel API: a non-modal
 *   render-to-texture surface a host drives from inside its
 *   own ImGui frame, rather than a loop that takes the
 *   event loop over.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "backend.h"
#include "lv_players.h"   /* lv_playersSetViewByName — reel focus-on-player */
#include "lv_global.h"
#include "clientmutex.h"
#include "draw.h"
#include "sound.h"
#include "dns.h"
#include "tiles.h"
#include "logviewer.h"
#include "lv_host.h"
#include "game_view3d.h"
#include "lv_lag.h"        /* LV_LAG_PREF_KEY, lv_lagPrefIsOn */
#include "lv_dock_fit.h"   /* lvFitTilesCover */
#include "lv_spec_feed.h"   /* the embedded spectator's seed and records */
#include "lv_messages.h"    /* lv_messageCreate -- the newswire restart */

#include <SDL3/SDL.h>

/* ImGui integration headers */
#include "imgui/imgui_context.h"
#include "imgui/imgui_events.h"
#include "imgui/imgui_comments.h"

/* Platform abstraction */
#include "platform/platform_config.h"
#include "platform/platform_dialogs.h"
#include "../gui/sdl3/macos_pinch.h"
#include "../gui/sdl3/native_dialog.h"
#ifdef __APPLE__
#include "platform/mac_menubar.h"
#endif

/* File-scope pointer to the current viewer session state */
LogViewerState *g_lv = NULL;

/* Panel forwarders lv_windowStop calls. They live in logviewer.c and have no
 * header of their own; screen.c hand-declares the same pair. */
void lv_updateItem(BYTE itemType, BYTE itemNumber, BYTE owner, BYTE x, BYTE y, BYTE armour, BYTE shells, BYTE mines, bool inTank);
void lv_frontEndSetGameInformation(bool clear, BYTE versionMajor, BYTE versionMinor, BYTE versionRevision, char *mapName, BYTE gameType, bool hiddenMines, BYTE aiType, int32_t startDelay, int32_t timeLimit, BYTE *wbnKey, int32_t startTime);

/* --------------------------------------------------------------------------
 * Replay driver
 *
 * Playback speed, the SDL timer pair that steps the decoder, and the
 * play/pause/stop entry points. It sits with the embed rather than with the
 * modal viewer because every build that decodes a log needs it, and one copy
 * serves them all: SDL3 implements SDL_AddTimer / SDL_RemoveTimer on
 * emscripten_set_timeout under Emscripten and fires the callbacks on the main
 * thread from the JS event loop, so the timer bodies are correct in the
 * browser and on the desktop alike.
 * -------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------
 * lv_updateSpeed -- sets timerSleep for the given speed value.
 * Called from imgui_controls.cpp via extern, and from mainLoadPreferences.
 * -------------------------------------------------------------------------- */
void lv_updateSpeed(BYTE spd, int updateSlider) {
    (void)updateSlider; /* ImGui slider reads g_lv->speed directly */
    int ts;
    switch (spd) {
    case 2: ts = 18; break;
    case 3: ts = 16; break;
    case 4: ts = 14; break;
    case 5: ts = 12; break;
    case 6: ts = 10; break;
    case 7: ts =  8; break;
    case 8: ts =  6; break;
    case 9: ts =  1; break;
    /* Slower than real time. These sit after the fast values so a speed
     * saved by an older viewer still means what it did. */
    /* 20 / 0.75 is 26.7 ms; the timer counts whole ms, so 0.74x. */
    case LV_SPEED_THREE_QUARTER: ts =  27; break;
    case LV_SPEED_HALF:          ts =  40; break;
    case LV_SPEED_QUARTER:       ts =  80; break;
    case LV_SPEED_TENTH:         ts = 200; break;
    default:
        ts = 20;
        spd = 1;
        break;
    }
    if (g_lv != NULL) {
        g_lv->speed = spd;
        g_lv->timerSleep = ts;
    }
}

/* --------------------------------------------------------------------------
 * Screen update / redraw
 * -------------------------------------------------------------------------- */
void lv_windowNeedRedraw(void) {
    g_lv->wantScreenUpdate = TRUE;
}

/* --------------------------------------------------------------------------
 * SDL timer callbacks (called on background threads -- only set flags)
 * -------------------------------------------------------------------------- */
Uint32 SDLCALL lv_windowFrameTimer(void *userdata, SDL_TimerID timerID, Uint32 interval) {
    (void)userdata; (void)timerID; (void)interval;
    g_lv->wantScreenUpdate = TRUE;
    if (g_lv->playIsPlaying == TRUE) {
        return 50;
    }
    return 0;
}

/* Set while the host moves playback itself over a few frames (the animation
 * of Rewind and Fast Forward, lv_jump_anim.h). The timer goes on but plays
 * nothing, so Play and Pause stay what the user set. Written and read with
 * the client mutex held. A live feed has no timer: its frame update plays
 * nothing while the hold is on (lv_screenSpecSetHold). */
static bool s_tickHold = false;

void lv_windowSetTickHold(bool on) {
    s_tickHold = on;
    lv_screenSpecSetHold(on);
}

/* A tick is 20 ms of the game, and the timer plays one every timerSleep ms
 * (three with doubleSpeed). A live feed plays at the game's own pace. */
float lv_windowReplayRate(void) {
    if (g_lv == NULL || g_lv->playIsPlaying != TRUE || s_tickHold) {
        return 0.0f;
    }
    if (lv_screenSpecIsLiveMode()) {
        return 1.0f;
    }
    int sleepMs = g_lv->timerSleep > 0 ? g_lv->timerSleep : 20;
    float rate = 20.0f / (float)sleepMs;
    return g_lv->doubleSpeed == TRUE ? rate * 3.0f : rate;
}

Uint32 SDLCALL lv_windowTimer(void *userdata, SDL_TimerID timerID, Uint32 interval) {
    (void)userdata; (void)timerID; (void)interval;
    lv_clientMutexWaitFor();
    if (!s_tickHold) {
        lv_screenLogTick();
        if (g_lv->doubleSpeed == TRUE) {
            lv_screenLogTick();
            lv_screenLogTick();
        }
    }
    lv_clientMutexRelease();
    if (g_lv->playIsPlaying == TRUE) {
        return (Uint32)g_lv->timerSleep;
    }
    return 0;
}

/* Set by a host that steps the decoder from its own loop instead of the
 * lv_windowTimer timer: the web viewer, where that timer is a setTimeout chain
 * that runs late every tick and plays the log at about half speed. */
static bool s_hostRunsTicks = false;

void lv_windowSetHostRunsTicks(bool on) {
    s_hostRunsTicks = on;
}

/* --------------------------------------------------------------------------
 * Playback control
 * -------------------------------------------------------------------------- */
void lv_windowPlay(void) {
    /* Spectator live-DVR runs in the foreground spectatorRun loop, which drives
       the decoder itself — never start the background replay timer here (it would
       double-drive lv_screenLogTick and race the live append). playIsPlaying is
       the orthogonal play/freeze flag the loop reads. */
    if (lv_screenSpecIsLiveMode()) {
        g_lv->playIsPlaying = TRUE;
        return;
    }
    /* At the end of the log there is nothing to play: the timers would tick
       a decoder that reads nothing, with the Pause button showing. A seek
       or a rewind sets the decoder going again, and Play works after it.
       Not for the viewer the game embeds (the recap reel): the game drives
       that one, and what it sees from a Play at the end stays as it was. */
    if (!lvEmbedIsActive() && g_lv->isLoaded && g_lv->isPlaying == FALSE) {
        return;
    }
    if (g_lv->playIsPlaying == FALSE) {
        if (!s_hostRunsTicks) {
            g_lv->timerGameID = SDL_AddTimer(20, lv_windowTimer, NULL);
        }
        g_lv->timerFrameID = SDL_AddTimer(50,  lv_windowFrameTimer, NULL);
    }
    g_lv->playIsPlaying = TRUE;
}

void lv_windowPause(void) {
    if (lv_screenSpecIsLiveMode()) {
        g_lv->playIsPlaying = FALSE;
        return;
    }
    lv_clientMutexWaitFor();
    if (g_lv->playIsPlaying == TRUE) {
        if (g_lv->timerGameID != 0) {
            SDL_RemoveTimer(g_lv->timerGameID);
        }
        SDL_RemoveTimer(g_lv->timerFrameID);
        g_lv->timerGameID  = 0;
        g_lv->timerFrameID = 0;
    }
    g_lv->playIsPlaying = FALSE;
    lv_clientMutexRelease();
}

/* Set by a host with no screen (WbvRender): errors go to stderr, because a
 * message box would open a window. */
static bool s_errorsToStderr = false;

void lvEmbedSetErrorsToStderr(bool on) {
    s_errorsToStderr = on;
}

void lv_windowStop(int corruptLog) {
    /* Nothing holds the timer of a log that is stopped. */
    s_tickHold = false;
    lv_screenSpecSetHold(false);
    /* Spectator: the panel's Stop button freezes the feed rather than closing the
       live log out from under the foreground host loop. */
    if (lv_screenSpecIsLiveMode()) {
        g_lv->playIsPlaying = FALSE;
        return;
    }
    if (corruptLog == TRUE) {
        if (s_errorsToStderr) {
            fprintf(stderr, "Error: Corrupt Log File\n");
        } else {
            nativeDialogShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, DIALOG_BOX_TITLE,
                                             "Error: Corrupt Log File", NULL);
        }
    }
    lv_windowPause();
#ifndef __EMSCRIPTEN__
    /* Gives a timer callback that was already running when the pause removed
       its timer time to finish before the log is closed under it. The web
       build is single-threaded, so there is no such callback to wait for, and
       it links without ASYNCIFY, so a delay there would block the tab. */
    SDL_Delay(500);
#endif
    lv_clientMutexWaitFor();
    lv_frontEndSetGameInformation(TRUE, 0, 0, 0, NULL, 0, 0, 0, 0, 0, NULL, 0);
    lv_updateItem(0, 0, 0, 0, 0, 0, 0, 0, FALSE);
    lv_screenCloseLog();
    g_lv->isLoaded = FALSE;
    lv_imgui_events_clear();
    lv_clientMutexRelease();
    lv_windowNeedRedraw();
}

/* --------------------------------------------------------------------------
 * Decoder callbacks
 *
 * The two backend callbacks the decode path reaches on its own: one from
 * lv_screenUpdate on every repaint, one from lv_screenLogTick when the log
 * runs out. They sit with the replay driver rather than with the modal viewer
 * for the same reason it does — every build that decodes a log needs them, and
 * one copy serves them all.
 * -------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------
 * Playback drawing
 * -------------------------------------------------------------------------- */
void lv_frontEndDrawMainScreen(screen *value, screenMines *mineView, screenTanks *tks,
                            screenGunsight *gs, screenBullets *sBullet, screenLgm *lgms,
                            int32_t srtDelay, bool isPillView, int edgeX, int edgeY) {
    lv_drawMainScreen(value, mineView, tks, gs, sBullet, lgms,
                   FALSE, FALSE, srtDelay, isPillView, edgeX, edgeY, FALSE, 0, 0);
}

/* --------------------------------------------------------------------------
 * End-of-log callback from backend
 * -------------------------------------------------------------------------- */
void lv_finished(void) {
    g_lv->playIsPlaying = FALSE;
}

/* --------------------------------------------------------------------------
 * lvHostSetupCore -- ImGui-free half of the host bring-up.
 *
 * Allocates g_lv and brings up the platform layer, mutex, draw module and
 * dialog window association. Everything here is safe with no ImGui context of
 * the viewer's own, so the embedded reel shares it with the standalone viewer
 * and the spectator. Returns TRUE on success; on any failure it unwinds
 * whatever it brought up and returns FALSE with g_lv cleared.
 * -------------------------------------------------------------------------- */
bool lvHostSetupCore(SDL_Window *window, SDL_Renderer *renderer,
                     bool fromMainMenu) {
    char line[256];
    int  sizeX, sizeY;

    /* Allocate central logviewer state */
    g_lv = lv_decoderCreate(fromMainMenu);
    if (g_lv == NULL) {
        return FALSE;
    }

    /* Platform abstraction init */
    lv_platform_config_init("WinBolo");
    lv_platform_dialogs_init();

    /* The lag display (lv_lag.h): off until set to Yes in the file. Read here,
       not with the menu's preferences, so the standalone viewer, the
       spectator, the browser build and the in-game reel all take it. */
    lv_platform_config_get_string("LOGVIEWER", LV_LAG_PREF_KEY, LV_LAG_PREF_DEFAULT, line,
                                  sizeof(line));
    lv_screenSetLagFeature(lv_lagPrefIsOn(line) ? 1 : 0);

    if (lv_clientMutexCreate() == FALSE) {
        if (s_errorsToStderr) {
            fprintf(stderr, "Could not create mutex\n");
        } else {
            lv_platform_dialog_error("WinBolo Log Viewer", "Could not create mutex");
        }
        if (window == NULL) { lv_platform_config_shutdown(); lv_platform_dialogs_shutdown(); }
        free(g_lv);
        g_lv = NULL;
        return FALSE;
    }

    /* Load screen size before setting up draw */
    lv_platform_config_get_string("LOGVIEWER", "ScreenSizeX", "50", line, sizeof(line));
    sizeX = atoi(line);
    if (sizeX < 5 || sizeX > 99) sizeX = 50;

    lv_platform_config_get_string("LOGVIEWER", "ScreenSizeY", "38", line, sizeof(line));
    sizeY = atoi(line);
    if (sizeY < 5 || sizeY > 99) sizeY = 38;

    lv_screenSetSizeX((BYTE)sizeX);
    lv_screenSetSizeY((BYTE)sizeY);

    if (window == NULL) {
        /* Standalone mode: create own window/renderer */
        g_lv->ownsWindow = TRUE;
        if (lv_drawSetup() == FALSE) {
            lv_clientMutexDestroy();
            lv_platform_config_shutdown();
            lv_platform_dialogs_shutdown();
            free(g_lv);
            g_lv = NULL;
            return FALSE;
        }
        g_lv->window = lv_drawGetSDLWindow();
        g_lv->renderer = lv_drawGetSDLRenderer();
        /* Standalone: init audio subsystem (embedded gets it from main app) */
        SDL_InitSubSystem(SDL_INIT_AUDIO);
    } else {
        /* Embedded mode: borrow caller's window/renderer */
        g_lv->window = window;
        g_lv->renderer = renderer;
        g_lv->ownsWindow = FALSE;
        if (lv_drawSetupWithHandles(window, renderer) == FALSE) {
            lv_clientMutexDestroy();
            free(g_lv);
            g_lv = NULL;
            return FALSE;
        }
    }

    /* Associate the window with dialogs (needed on Linux/Wayland for portal) */
    lv_platform_dialogs_set_window(g_lv->window);

    /* macOS trackpad pinch-to-zoom (no-op if already initialised or non-macOS) */
    macOSPinchZoomInit();

    return TRUE;
}

/* --------------------------------------------------------------------------
 * lvHostTeardownCommon -- Host shutdown up to (but not including) releasing
 * g_lv.
 *
 * Stops the decoder, tears down draw / mutex / DNS and (when standalone) the
 * platform layer. withImGui also tears down the viewer's ImGui context, its
 * comments panel, the native menu bar and sound — the pieces the embedded reel
 * never brought up. Ordering matches the standalone shutdown exactly.
 * -------------------------------------------------------------------------- */
void lvHostTeardownCommon(bool withImGui) {
    /* The 3D view's textures and meshes are made on the renderer's device. */
    lv_view3dShutdown();
    lv_windowStop(FALSE);
    if (withImGui) {
#if defined(__APPLE__) && !defined(__IPHONEOS__)  /* iOS has no menu bar */
        /* Restore the previously-installed NSMenu (WinBolo's, when embedded;
         * empty stub when standalone since the process is exiting). */
        lv_mac_menubar_uninstall();
#endif
        lv_imgui_comments_shutdown();
        lv_imgui_context_shutdown();
    }
    if (withImGui) {
        lv_soundCleanup();
    }
    {
        bool standalone = g_lv->ownsWindow;
        lv_drawCleanup();
        lv_clientMutexDestroy();
        lv_dnsShutdown();
        if (standalone) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            lv_platform_config_shutdown();
            lv_platform_dialogs_shutdown();
        }
    }
}

/* --------------------------------------------------------------------------
 * Embedded reel API
 *
 * Drives the decoder and the block-grid render-to-texture for a host that
 * already owns an ImGui frame, so the round can be drawn as a texture inside
 * that frame. Only the ImGui-free half of the host is brought up: no viewer
 * ImGui context, no panels, no sound, no preferences (saving them would
 * persist the host's panel-sized tile counts as the standalone viewer's
 * window size). There is one decoder singleton in the process, so an embed
 * and a full viewer/spectator session can never be live at the same time.
 *
 * Signatures carry scalars and void * only: the host hand-declares them
 * instead of including this header, whose backend types collide with the
 * client's.
 * -------------------------------------------------------------------------- */
static bool s_embedActive = false;

/* Pan latch, in zoom-1 native pixels, taken when the drag starts. */
static int s_embedPanStartPxX = 0;
static int s_embedPanStartPxY = 0;

/* Zoom step the embed found on entry, handed back on teardown. Only ever read
 * after lvEmbedBegin has stored it. */
static int s_embedSavedZoomStep = 0;

/* The host's rect for the reel, in its points, as last given to
 * lvEmbedSetViewportSize. */
static int s_embedViewW = 0;
static int s_embedViewH = 0;

/* The player watching the reel, by name — the only key the host shares with the
 * log. Empty when the host named nobody (a spectator has no slot of their own),
 * and the reel then draws exactly as it did before it could be told. */
static char s_embedSelfName[PLAYER_NAME_LEN];

/* True while the embed is showing the live spectator feed rather than a log:
 * set from lvEmbedSpecBegin to lvEmbedEnd. */
static bool s_embedSpectating = false;

/* True while the drawing's clock is the recording's own time
 * (lvEmbedSetFixedClock). */
static bool s_embedFixedClock = false;

/* With the fixed clock on, the drawing's clock set to where the recording
 * stands now. Called after every step and seek. */
static void lvEmbedClockFollow(void) {
    if (s_embedFixedClock && g_lv != NULL) {
        lv_drawSetFixedClock(true, lv_screenGetTimeRunning());
    }
}

bool lvEmbedBegin(SDL_Window *window, SDL_Renderer *renderer,
                  uint8_t *zipData, size_t zipLen, int viewW, int viewH) {
    /* The buffer is ours from the call on (lv_screenLoadMapFromMemory takes
     * ownership even when it fails), so every refusal here releases it. */
    if (window == NULL || renderer == NULL || zipData == NULL || zipLen == 0 ||
        g_lv != NULL) {
        if (zipData != NULL) {
            free(zipData);
        }
        return false;
    }

    lv_drawSetEmbedded(1);
    lv_drawSetEmbedViewport(viewW, viewH);
    if (lvHostSetupCore(window, renderer, /* fromMainMenu */ false) == FALSE) {
        lv_drawSetEmbedded(0);
        free(zipData);
        return false;
    }
    s_embedActive = true;

    /* Defaults the skipped halves would otherwise supply: no sound
     * (lv_soundSetup never ran), the reel always opens at game start rather
     * than inheriting the viewer's hide-lobby preference, and a non-zero
     * timerSleep — lv_decoderCreate callocs it to 0 and lv_windowTimer
     * cancels its own SDL timer when it returns 0, so playback would stop
     * after a single tick. */
    g_lv->isSoundsPlaying = FALSE;
    lv_screenSetHideLobby(1);
    lv_updateSpeed(1, FALSE);
    lv_imgui_events_clear();
    s_embedSelfName[0] = '\0';

    /* Open at the widest zoom step (0.5x) so a panel-sized rect shows a
     * useful slice of the map, then size the tile grid to that rect. The step
     * is a process-wide static, so save what was there for the teardown to
     * put back — otherwise the next full-window viewer session opens at the
     * reel's zoom. */
    s_embedSavedZoomStep = lv_drawGetZoomStepIndex();
    lv_drawSetZoomStep(0, viewW / 2, viewH / 2);
    lvEmbedSetViewportSize(viewW, viewH);

    if (lv_screenLoadMapFromMemory(zipData, zipLen) == FALSE) {
        lvEmbedEnd();
        return false;
    }
    g_lv->isLoaded = TRUE;
    lv_windowNeedRedraw();
    lv_windowPlay();
    return true;
}

void lvEmbedEnd(void) {
    if (!s_embedActive) {
        return;
    }
    if (s_embedSpectating) {
        /* Leave live-DVR mode so the stream pump reverts to file playback for
         * any later session in this process, and drop the seed's control
         * stash, as spectatorRun does on its way out. */
        lv_screenSpecSetLiveMode(FALSE);
        lv_specSeedControlClear();
        s_embedSpectating = false;
    }
    /* The panels' context holds a texture on the renderer the host is about
     * to take back. */
    lvEmbedPanelsShutdown();
    lvHostTeardownCommon(false);
    /* lv_decoderDestroy rather than the standalone path's bare free(): it
     * closes the log and clears the decoder's active-state pointer, which
     * matters when the host tears an embed down every round. */
    lv_decoderDestroy(g_lv);
    g_lv = NULL;
    s_embedActive = false;
    if (s_embedFixedClock) {
        s_embedFixedClock = false;
        lv_drawSetFixedClock(false, 0);
    }
    lv_drawSetEmbedded(0);
    /* Hand the zoom step back to whatever session runs next. The raw setter,
     * because the anchored path resizes the tile grid through decoder state
     * that no longer exists. */
    lv_drawSetZoomStepIndexRaw(s_embedSavedZoomStep);
}

bool lvEmbedIsActive(void) {
    return s_embedActive;
}

/* Name the player the reel is being watched by. Everything the decoder bakes
 * relative to "self" — the tanks' good/evil frames, and the good/evil/neutral
 * pill and base tiles — then describes that player rather than log slot 0,
 * whoever that happened to be, and the tanks are drawn green for their allies
 * and red for their enemies instead of from the team palette the reel loads no
 * preferences for. An empty name (a spectator, watching a round they had no
 * slot in) leaves both alone. */
void lvEmbedSetSelfName(const char *name) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    if (name == NULL) {
        name = "";
    }
    lv_clientMutexWaitFor();
    strncpy(s_embedSelfName, name, sizeof(s_embedSelfName) - 1);
    s_embedSelfName[sizeof(s_embedSelfName) - 1] = '\0';
    g_lv->allyColours = (s_embedSelfName[0] != '\0');
    lv_clientMutexRelease();
    lv_windowNeedRedraw();
}

/* Re-fit the tile grid to a host rect that changed size. Mirrors
 * lvHostHandleResize without the window snap (the host owns the window) and
 * with no menu bar. The decode timers are live, so the mutation is held under
 * lv_clientMutex. */
void lvEmbedSetViewportSize(int viewW, int viewH) {
    float zoom, tilePxX, tilePxY;
    int   newTilesX, newTilesY;

    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    s_embedViewW = viewW;
    s_embedViewH = viewH;
    lv_drawSetEmbedViewport(viewW, viewH);

    zoom = lv_drawGetZoomLevel();
    if (zoom <= 0.0f) zoom = 1.0f;
    tilePxX = (float)TILE_SIZE_X * zoom;
    tilePxY = (float)TILE_SIZE_Y * zoom;
    /* Enough squares to reach the far edges, as a zoom step gives
     * (lv_drawApplyZoomStep), so the map fills the rectangle at every zoom. */
    newTilesX = lvFitTilesCover(viewW, tilePxX);
    newTilesY = lvFitTilesCover(viewH, tilePxY);

    if ((BYTE)newTilesX == lv_screenGetSizeX() &&
        (BYTE)newTilesY == lv_screenGetSizeY()) {
        return;
    }

    lv_clientMutexWaitFor();
    /* The size setters keep the offset inside the map for the new grid. The
     * sub-pixel pan is reset here because a resize carries no in-flight
     * drag. */
    lv_screenSetSizeX((BYTE)newTilesX);
    lv_screenSetSizeY((BYTE)newTilesY);
    lv_screenSetSubOffset(0, 0);
    lv_drawResizeRenderTarget();
    lv_clientMutexRelease();
    g_lv->wantScreenUpdate = TRUE;
}

/* Bring the render target up to date when the decode timers asked for it, and
 * hand back the texture plus the visible slice within it. Never clears and
 * never presents — the host's frame owns the framebuffer. */
/* Sub-tile blit origin latched at the moment the render target was last
 * painted — see the note in lvEmbedFrameTexture. Only ever written under
 * lv_clientMutex. */
static int s_embedSubX = 0;
static int s_embedSubY = 0;
/* The square at the render target's top left, latched with the offset. */
static int s_embedOffX = 0;
static int s_embedOffY = 0;

bool lvEmbedFrameTexture(void **outTexture, int *outTexW, int *outTexH,
                         int *outSrcX, int *outSrcY, int *outSrcW, int *outSrcH) {
    SDL_Texture *tex;
    int subX = 0, subY = 0;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return false;
    }

    /* Latch the sub-tile offset WITH the render, under the same lock.
     *
     * lv_screenLogTick runs on the SDL timer thread (lv_windowTimer, 20 ms)
     * and moves the camera there — lv_screenFollowCentredTank writes xOffset
     * and subPxX/subPxY every tick. Reading subPx after releasing the mutex
     * could therefore pick up a camera one or more ticks newer than the tile
     * grid baked into the render target: when the camera crossed a tile
     * boundary in that gap, xOffset had advanced a tile while the texture
     * still held the old grid, so the blit's source origin jumped a whole tile
     * the wrong way and corrected on the next frame — the reel's flicker.
     *
     * Latching inside the lock makes the offset handed out always describe the
     * content actually in the texture. On frames that do not re-render, the
     * previous latch still matches the texture, which is exactly right:
     * stale-but-matched is correct, fresh-but-torn is the bug. */
    lv_clientMutexWaitFor();
    if (g_lv->wantScreenUpdate == TRUE) {
        /* Point self at the watching player for the length of the build, the
         * way the viewer's game view points it at the camera tank: the tank,
         * pill and base sprite indices are baked from lv_playersGetSelf here,
         * so without it they describe log slot 0. Restored straight after
         * because self doubles as the follow camera's target, which the host
         * moves with lvEmbedFocusPlayerByName — clicking a name to follow
         * somebody must not repaint the round from their side. */
        BYTE savedSelf = lv_playersGetSelf();
        BYTE watching = lv_playersFindByName(s_embedSelfName);
        if (watching != NEUTRAL) {
            lv_playersSetSelf(watching);
        }
        lv_screenUpdate(redraw);
        lv_playersSetSelf(savedSelf);
        g_lv->wantScreenUpdate = FALSE;
        lv_screenGetSubOffset(&s_embedSubX, &s_embedSubY);
        {
            BYTE ox = 0, oy = 0;
            lv_screenGetOffsets(&ox, &oy);
            s_embedOffX = ox;
            s_embedOffY = oy;
        }
    }
    subX = s_embedSubX;
    subY = s_embedSubY;
    lv_clientMutexRelease();

    tex = lv_drawGetGameTexture();
    if (tex == NULL) {
        return false;
    }
    if (outTexture != NULL) *outTexture = tex;
    /* The size and the slice in pixels of the map at 1x, 16 a square. The
     * texture holds lvEmbedTexelScale of its own pixels to each of them, so
     * UVs made from these pick the same part of it at every scale. */
    {
        int texW = 0, texH = 0, k = (int)lv_windowGetZoomFactor();
        if (k < 1) k = 1;
        lv_drawGetGameTargetSize(&texW, &texH);
        if (outTexW != NULL) *outTexW = texW / k;
        if (outTexH != NULL) *outTexH = texH / k;
    }
    if (outSrcX != NULL) *outSrcX = subX;
    if (outSrcY != NULL) *outSrcY = subY;
    if (outSrcW != NULL) *outSrcW = lv_screenGetSizeX() * TILE_SIZE_X;
    if (outSrcH != NULL) *outSrcH = lv_screenGetSizeY() * TILE_SIZE_Y;
    return true;
}

/* Where the slice lvEmbedFrameTexture last reported starts on the map, in
 * map pixels at 1x (16 a square), so a host can put its own marks over the
 * picture on the squares they belong to. */
void lvEmbedFrameMapOrigin(int *outPxX, int *outPxY) {
    int x, y;
    lv_clientMutexWaitFor();
    x = s_embedOffX * TILE_SIZE_X + s_embedSubX;
    y = s_embedOffY * TILE_SIZE_Y + s_embedSubY;
    lv_clientMutexRelease();
    if (outPxX != NULL) *outPxX = x;
    if (outPxY != NULL) *outPxY = y;
}

/* Scale the slice reported by lvEmbedFrameTexture is meant to be drawn at:
 * one source pixel becomes this many host pixels. 1.0 while no embed is
 * running, so a host that asks too early still gets a usable number. */
float lvEmbedGetZoomLevel(void) {
    float zoom;

    if (!s_embedActive || g_lv == NULL) {
        return 1.0f;
    }
    zoom = lv_drawGetZoomLevel();
    return (zoom > 0.0f) ? zoom : 1.0f;
}

/* Pixels of the texture lvEmbedFrameTexture hands out to each pixel of its
 * slice: the map is drawn into it at more than one pixel an art pixel when
 * the reel is zoomed in (lv_windowGetZoomFactor). A host that reads the
 * texture's pixels itself, as a GIF export does, multiplies the slice by
 * this. 1 while no embed is running. */
int lvEmbedTexelScale(void) {
    int k;

    if (!s_embedActive || g_lv == NULL) {
        return 1;
    }
    k = (int)lv_windowGetZoomFactor();
    return (k > 0) ? k : 1;
}

/* The tank names for the texture the last lvEmbedFrameTexture reported: the
 * names are not in it, so the host draws them over its image. Count rasterizes
 * them at pxPerSourcePx host pixels per texture pixel and returns how many;
 * each one is then a white texture to tint, its top-left in texture pixels (the
 * space srcX/srcY are in) and its size in pixels. The list is rebuilt only when
 * the texture is, so the two always match. */
int lvEmbedTankLabelCount(float pxPerSourcePx) {
    if (!s_embedActive || g_lv == NULL) {
        return 0;
    }
    return lv_drawTankLabelCount(pxPerSourcePx);
}

bool lvEmbedTankLabel(int index, void **outTexture, int *outX, int *outY,
                      int *outW, int *outH) {
    SDL_Texture *tex = NULL;

    if (!s_embedActive || g_lv == NULL ||
        !lv_drawTankLabelGet(index, &tex, outX, outY, outW, outH)) {
        return false;
    }
    *outTexture = tex;
    return true;
}

/* The names drawn over an image of the texture on the host's current render
 * target (the GIF export's frame): src is the part of the texture the image
 * holds and dst where it went, each x, y, w, h in pixels of its texture.
 * Rasterized at dst's scale over src's, in the game's look. */
void lvEmbedDrawTankLabels(const float src[4], const float dst[4]) {
    SDL_FRect s, d;

    if (!s_embedActive || g_lv == NULL || src == NULL || dst == NULL) {
        return;
    }
    s.x = src[0]; s.y = src[1]; s.w = src[2]; s.h = src[3];
    d.x = dst[0]; d.y = dst[1]; d.w = dst[2]; d.h = dst[3];
    lv_drawTankLabelsOver(LV_TANK_LABELS_EXPORT, &s, &d);
}

void lvEmbedPlay(void) {
    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return;
    }
    lv_windowPlay();
}

void lvEmbedPause(void) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    lv_windowPause();
}

bool lvEmbedIsPlaying(void) {
    return s_embedActive && g_lv != NULL && g_lv->playIsPlaying == TRUE;
}

/* Cursor-anchored wheel zoom. Coordinates are image-local; embed mode forces
 * the menu-bar offset to 0, so they need no adjustment. The zoom reallocates
 * the screen buffer and the render target, so it takes the mutex. */
void lvEmbedWheel(int localX, int localY, float wheelY) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    lv_clientMutexWaitFor();
    if (wheelY > 0.0f) {
        lv_drawZoomIn(localX, localY);
    } else if (wheelY < 0.0f) {
        lv_drawZoomOut(localX, localY);
    }
    lv_clientMutexRelease();
}

void lvEmbedPanBegin(void) {
    BYTE ox = 0, oy = 0;
    int  sx = 0, sy = 0;

    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    /* Both halves of the camera under one lock. A replay tick on the SDL timer
     * thread can land between the two reads, and the pair is exactly where
     * that hurts: at a tile crossing the tile index advances while subPx wraps
     * 15 -> 0, so a torn pair anchors the drag a full tile away from where the
     * view actually is and the whole drag is offset by 16 px.
     *
     * Live values, not the render-time snapshot: a drag anchors to where the
     * camera IS, not to what the last painted texture shows. */
    lv_clientMutexWaitFor();
    lv_screenGetOffsets(&ox, &oy);
    lv_screenGetSubOffset(&sx, &sy);
    lv_clientMutexRelease();
    s_embedPanStartPxX = (int)ox * TILE_SIZE_X + sx;
    s_embedPanStartPxY = (int)oy * TILE_SIZE_Y + sy;
}

/* Drag delta in host screen pixels, measured from where lvEmbedPanBegin
 * latched. Each on-screen pixel is 1/zoom native pixels, and dragging right
 * reveals more of the map's left, so the delta is subtracted.
 *
 * A drag that moves turns off following the tank lvEmbedFocusPlayerByName
 * picked; otherwise the next replay tick puts the camera back on it. A zero
 * delta (a click that has not moved yet) leaves following on. */
void lvEmbedPanDelta(float dxScreenPx, float dyScreenPx) {
    float zoom;
    int   totalPxX, totalPxY;

    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    zoom = lv_drawGetZoomLevel();
    if (zoom <= 0.0f) zoom = 1.0f;
    totalPxX = s_embedPanStartPxX - (int)(dxScreenPx / zoom);
    totalPxY = s_embedPanStartPxY - (int)(dyScreenPx / zoom);

    lv_clientMutexWaitFor();
    if (dxScreenPx != 0.0f || dyScreenPx != 0.0f) {
        g_lv->centredTank = FALSE;
    }
    lv_screenPanToTotalPixels(totalPxX, totalPxY);
    lv_clientMutexRelease();
    g_lv->wantScreenUpdate = TRUE;
}

void lvEmbedSetViewTopLeft(int mapX, int mapY) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    lv_clientMutexWaitFor();
    g_lv->centredTank = FALSE;
    lv_screenPanToTotalPixels(mapX * TILE_SIZE_X, mapY * TILE_SIZE_Y);
    lv_clientMutexRelease();
    g_lv->wantScreenUpdate = TRUE;
}

/* The 2D view as the reel had it before the host's player moved it: the zoom
 * step, the place in whole map pixels and whether it was following a tank.
 * lvEmbedViewKeep writes it, lvEmbedViewPutBack puts the view back to it. */
static int  s_embedKeptZoomStep = 0;
static int  s_embedKeptPxX = 0;
static int  s_embedKeptPxY = 0;
static bool s_embedKeptCentred = false;

void lvEmbedViewKeep(void) {
    BYTE ox = 0, oy = 0;
    int  sx = 0, sy = 0;

    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    lv_clientMutexWaitFor();
    s_embedKeptZoomStep = lv_drawGetZoomStepIndex();
    lv_screenGetOffsets(&ox, &oy);
    lv_screenGetSubOffset(&sx, &sy);
    s_embedKeptCentred = g_lv->centredTank;
    lv_clientMutexRelease();
    s_embedKeptPxX = (int)ox * TILE_SIZE_X + sx;
    s_embedKeptPxY = (int)oy * TILE_SIZE_Y + sy;
}

void lvEmbedViewPutBack(void) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    lv_clientMutexWaitFor();
    /* The zoom first, since it sizes the tile grid the place is kept in. */
    lv_drawSetZoomStep(s_embedKeptZoomStep, 0, 0);
    lv_screenPanToTotalPixels(s_embedKeptPxX, s_embedKeptPxY);
    g_lv->centredTank = s_embedKeptCentred;
    if (s_embedKeptCentred) {
        lv_screenFollowCentredTank();
    }
    lv_clientMutexRelease();
    lv_windowNeedRedraw();
    g_lv->wantScreenUpdate = TRUE;
}

/* Elapsed and total milliseconds of the presented window. An embed hides the
 * lobby, so that window is the game portion of the round. Either out-param may
 * be NULL; both read 0 while no embed is running, so a host can drive its
 * transport without checking first. */
void lvEmbedGetProgress(uint32_t *outCurMs, uint32_t *outTotalMs) {
    size_t   pos = 0, size = 0;
    uint32_t cur = 0, total = 0;

    if (s_embedActive && g_lv != NULL && g_lv->isLoaded == TRUE) {
        lv_screenGetLogProgress(&pos, &size, &cur, &total);
    }
    if (outCurMs != NULL) {
        *outCurMs = cur;
    }
    if (outTotalMs != NULL) {
        *outTotalMs = total;
    }
}

/* The seeks below walk the log and rebuild the world — the same state
 * lv_windowTimer ticks on the SDL timer thread under lv_clientMutex — so
 * playback is stopped and the lock held across the seek exactly as the
 * standalone scrubber does. Without that, a seek during playback lands
 * lv_shellsAddItem and lv_shellsDestroy on the same list from two threads and
 * corrupts the heap. wantScreenUpdate is what makes lvEmbedFrameTexture
 * repaint, so a reel seeked while paused still shows the new moment. */
void lvEmbedSeekRatio(float ratio) {
    unsigned char wasPlaying;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return;
    }
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    wasPlaying = g_lv->playIsPlaying;
    if (wasPlaying) {
        lv_windowPause();
    }
    lv_clientMutexWaitFor();
    lv_screenSeekToPosition(ratio);
    lv_clientMutexRelease();
    lvEmbedClockFollow();
    lv_windowNeedRedraw();
    if (wasPlaying) {
        lv_windowPlay();
    }
    g_lv->wantScreenUpdate = TRUE;
}

/* Jump to a moment measured from the start of the presented window, optionally
 * centring the view on the cell it happened at. Callers pass a round-relative
 * time and the window origin is added here, so if the round clock and the log
 * clock ever turn out to disagree this is the single place that gets the
 * correction. No camera re-init afterwards: that pans to the camera tank, which
 * is only wanted in the viewer's game view and would undo the centring. */
static void lvEmbedSeekWindowMs(uint32_t roundRelMs, bool centreOnCell,
                                int mapX, int mapY) {
    unsigned char wasPlaying;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return;
    }
    wasPlaying = g_lv->playIsPlaying;
    if (wasPlaying) {
        lv_windowPause();
    }
    lv_clientMutexWaitFor();
    lv_screenSeekToTimeMs(lv_screenWindowStartMs() + roundRelMs);
    if (centreOnCell) {
        lv_screenCentreOnCell(mapX, mapY);
    }
    lv_clientMutexRelease();
    lvEmbedClockFollow();
    lv_windowNeedRedraw();
    if (wasPlaying) {
        lv_windowPlay();
    }
    g_lv->wantScreenUpdate = TRUE;
}

/* Point the reel at a named player: adopt them as the followed tank, turn the
 * follow camera on, and move to them now rather than waiting for the next
 * decoded tick (a paused reel would otherwise not move at all).
 *
 * Name is the key because the lobby's slot numbering and the log's player
 * numbering are separate spaces and the name is what both carry. False when
 * nobody matches or the match has no tank on the map at this point in the
 * replay — dead, or not yet joined — and the caller leaves the view where the
 * player had it rather than jumping somewhere arbitrary. */
bool lvEmbedFocusPlayerByName(const char *name) {
    bool found;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return false;
    }
    lv_clientMutexWaitFor();
    found = lv_playersSetViewByName(name);
    if (found) {
        g_lv->centredTank = TRUE;
        lv_screenFollowCentredTank();
    }
    lv_clientMutexRelease();
    if (found) {
        lv_windowNeedRedraw();
        g_lv->wantScreenUpdate = TRUE;
    }
    return found;
}

/* A clip names a place as well as a moment, so the view follows it there. */
void lvEmbedSeekToClip(uint32_t roundRelMs, int mapX, int mapY) {
    lvEmbedSeekWindowMs(roundRelMs, true, mapX, mapY);
    /* And the 3D reel's camera, which has its own. */
    lv_view3dReelLookAt((float)mapX + 0.5f, (float)mapY + 0.5f);
}

/* A timestamp names only a moment — the view stays where the player left it. */
void lvEmbedSeekToTime(uint32_t roundRelMs) {
    lvEmbedSeekWindowMs(roundRelMs, false, 0, 0);
}

/* Zoom in on a map square and put it in the middle of the reel: the nearest
 * zoom step at which the shorter side of the reel still shows at least
 * `squares` squares, so the place and what is round it fill the picture.
 * Stops the camera following a tank, as a drag does. The 3D reel's camera
 * looks there as well, as it does for a clip. */
void lvEmbedShowPlace(int mapX, int mapY, int squares) {
    int   step, best = 0, n;
    float side;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return;
    }
    if (squares < 1) squares = 1;
    side = (float)(s_embedViewW < s_embedViewH ? s_embedViewW : s_embedViewH);
    n = lv_drawGetZoomStepCount();
    for (step = 0; step < n; step++) {
        if ((float)(squares * TILE_SIZE_X) * lv_drawGetZoomStepValue(step) <= side) best = step;
    }
    lv_clientMutexWaitFor();
    lv_drawView2dPut(best, (float)mapX + 0.5f, (float)mapY + 0.5f,
                     (float)s_embedViewW, (float)s_embedViewH);
    lv_screenFirstViewCancel();
    lv_clientMutexRelease();
    lv_view3dReelLookAt((float)mapX + 0.5f, (float)mapY + 0.5f);
}

/* The whole map in the reel: the box round everything that is not deep sea,
 * in the middle, at the closest zoom step it fits at (or the furthest out). */
void lvEmbedShowWholeMap(void) {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, has, w, h;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return;
    }
    lv_clientMutexWaitFor();
    has = lv_screenLandBox(&x0, &y0, &x1, &y1);
    lv_clientMutexRelease();
    if (!has) {
        return;
    }
    w = x1 - x0 + 1;
    h = y1 - y0 + 1;
    /* The reel's shorter side is the one lvEmbedShowPlace fits; the box's
       longer side goes across it. */
    lvEmbedShowPlace((x0 + x1) / 2, (y0 + y1) / 2, w > h ? w : h);
}

/* Walk the log forward by whole ticks with no timer driving it, for a host that
 * wants the round a fixed step at a time rather than in real time. Same list
 * lv_windowTimer walks on the SDL timer thread, so the mutex is held across the
 * whole step exactly as it is there — a caller that paused first still shares
 * the decode lists with a frame timer that may not have retired yet. Marking
 * the screen stale is what makes the next lvEmbedFrameTexture repaint, so the
 * caller sees the moment it stepped to. */
void lvEmbedStepTicks(int ticks) {
    int i;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE || ticks <= 0) {
        return;
    }
    lv_clientMutexWaitFor();
    for (i = 0; i < ticks; i++) {
        lv_screenLogTick();
    }
    lv_clientMutexRelease();
    lvEmbedClockFollow();
    g_lv->wantScreenUpdate = TRUE;
}

/* The drawing's clock on the recording's time: the scenario markers' pulse
 * and, in the classic view, the newswire's scroll and the death static go by
 * where the recording stands, moved on by each step and seek, and not by the
 * wall clock. So the same span of a recording gives the same frames on every
 * run, however fast the machine draws. Off puts the wall clock back. */
void lvEmbedSetFixedClock(bool on) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    s_embedFixedClock = on;
    if (on) {
        lvEmbedClockFollow();
    } else {
        lv_drawSetFixedClock(false, 0);
    }
}

/* The newswire emptied and started afresh: no lines waiting to scroll, and
 * the next line shows its header whatever came before. What it then shows
 * is what the recording gives it from here, so a host that restarts it at
 * the same place gets the same newswire whatever it played before. */
void lvEmbedNewswireRestart(void) {
    if (!s_embedActive || g_lv == NULL) {
        return;
    }
    lv_clientMutexWaitFor();
    lv_messageDestroy();
    lv_messageCreate();
    lv_screenNewswireRestart();
    lv_clientMutexRelease();
}

/* Where the recording stands, in ms from the start of the presented window
 * (the game's start): the moment the next frame shows. 0 while no embed is
 * running. */
uint32_t lvEmbedNowMs(void) {
    uint32_t now, start;

    if (!s_embedActive || g_lv == NULL || g_lv->isLoaded == FALSE) {
        return 0;
    }
    now = lv_screenGetTimeRunning();
    start = lv_screenWindowStartMs();
    return now > start ? now - start : 0;
}

/* --------------------------------------------------------------------------
 * Embedded spectator — the live delayed feed in the embed, for clients that
 * build only the reel host (iOS). The modal viewer's spectatorRun does the
 * same work with its own window and panels; the seed and record routing both
 * use is lv_spec_feed.c. The host owns the loop: it pumps the transport and
 * drains the seam (spectator_drain.h), hands the seed and each record over
 * here, and calls lvEmbedSpecFrame once a frame. Nothing here starts the
 * playback timers: the feed is advanced by lvEmbedSpecFrame alone, as
 * spectatorRun's loop advances it, so lvEmbedPlay / lvEmbedPause / the seek
 * calls are not for a spectating embed.
 * -------------------------------------------------------------------------- */

/* Bring the host up with no log, waiting for the feed's seed. The picture is
 * empty (lvEmbedFrameTexture answers false) until lvEmbedSpecSeed loads one. */
bool lvEmbedSpecBegin(SDL_Window *window, SDL_Renderer *renderer,
                      int viewW, int viewH) {
    if (window == NULL || renderer == NULL || g_lv != NULL) {
        return false;
    }
    lv_drawSetEmbedded(1);
    lv_drawSetEmbedViewport(viewW, viewH);
    if (lvHostSetupCore(window, renderer, /* fromMainMenu */ true) == FALSE) {
        lv_drawSetEmbedded(0);
        return false;
    }
    s_embedActive = true;
    s_embedSpectating = true;
    g_lv->isSoundsPlaying = FALSE;
    lv_imgui_events_clear();
    s_embedSelfName[0] = '\0';
    s_embedSavedZoomStep = lv_drawGetZoomStepIndex();
    lv_drawSetZoomStep(0, viewW / 2, viewH / 2);
    lvEmbedSetViewportSize(viewW, viewH);
    return true;
}

/* Load the feed's opening seed and enter live-DVR mode, following the head.
 * The seed stays the caller's. */
bool lvEmbedSpecSeed(const uint8_t *seed, uint32_t seedLen) {
    if (!s_embedActive || !s_embedSpectating || g_lv == NULL) {
        return false;
    }
    if (!lvSpecFeedSeed(seed, seedLen)) {
        return false;
    }
    g_lv->wantScreenUpdate = TRUE;
    lv_screenSpecSetLiveMode(TRUE);
    return true;
}

/* Hand one drained record to the decoder. False once a new segment failed to
 * load and there is no decoder left to draw from; the host should leave. The
 * record's payload stays the caller's. */
bool lvEmbedSpecRecord(const SpecDrainRecord *rec) {
    if (!s_embedActive || !s_embedSpectating || g_lv == NULL ||
        g_lv->isLoaded == FALSE) {
        return false;
    }
    return lvSpecFeedRecord(rec) != LV_SPEC_FEED_LOST;
}

/* Advance the decoder for this frame — follow-live slams to the head — and
 * ask for a repaint, as spectatorRun's loop does each frame. */
void lvEmbedSpecFrame(void) {
    if (!s_embedActive || !s_embedSpectating || g_lv == NULL ||
        g_lv->isLoaded == FALSE) {
        return;
    }
    lv_screenSpecFrameUpdate((uint32_t)SDL_GetTicks());
    g_lv->wantScreenUpdate = TRUE;
}

/* The feed's game phase, one of spectator_drain.h's SPEC_PHASE_* values. */
int lvEmbedSpecPhase(void) {
    if (!s_embedActive || g_lv == NULL) {
        return SPEC_PHASE_UNKNOWN;
    }
    return (int)g_lv->gamePhase;
}
