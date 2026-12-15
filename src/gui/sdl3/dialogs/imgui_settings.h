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
 * Name:          imgui_settings.h
 * Purpose:       ImGui pre-game settings dialog.
 *********************************************************/

#ifndef IMGUI_SETTINGS_H
#define IMGUI_SETTINGS_H

#include "../../lang.h"  /* LangFileEntry for the shared language picker */

#ifdef __cplusplus
extern "C" {
#endif

/* Show the pre-game settings dialog as a blocking modal loop. */
void imguiSettingsShow(void);

/* The same dialog opened from a tool run inside WinBolo's window: the map
 * editor or the Log Viewer (Watch a Log).  The window keeps its size and
 * title, and the tutorial button and the Controls tab (key setup) are left
 * out.  In place of the background game it draws backdrop, the tool's last
 * frame, dimmed as the game is; with a NULL backdrop the background is plain.
 * The caller owns the backdrop and the ImGui context it returns to: this
 * makes and destroys its own context.  A quit taken while it is up is not
 * acted on here; it is pushed back as SDL_EVENT_QUIT for the tool to
 * handle.
 *
 * redraw, when not NULL, is called after a change of skin or Tile Detail,
 * between this window's frames: the tool draws its frame again in the new
 * look and returns it, to be drawn behind the window from then on, as the
 * background game is redrawn behind the pre-game window.  It returns NULL to
 * keep the backdrop it had.  The tool owns what it returns, and frees the
 * backdrop it replaces.  It is called with this window's ImGui context
 * current and must leave it current. */
struct SDL_Texture;
typedef struct SDL_Texture *(*SettingsBackdropRedrawFn)(void);
void imguiSettingsShowInTool(struct SDL_Texture *backdrop,
                             SettingsBackdropRedrawFn redraw);

typedef struct SettingsRenderCtx {
    struct ClientSim *cs;       /* NULL pre-game; live sim in a game or lobby */
    bool inGame;                /* true = in-game overlay shell */
    bool inLobby;               /* true = the lobby's panel; cs is the live sim,
                                   which has no tank yet, and inGame is false */
    unsigned char pendingZoom;  /* in-game window-size pick: a ZOOM_FACTOR_*, or
                                   255 = no change (0 is ZOOM_FACTOR_CUSTOM, a
                                   valid value, so it can't be the sentinel) */
    signed char pendingFullScreen;  /* -1 = no change, 0 = turn off, 1 = turn on */
    /* outputs the section sets, handled by the shell after the frame: */
    bool wantKeySetup;          /* Set Keys pressed */
    bool wantAtlasRebuild;      /* a section needs a font-atlas rebuild
                                   (CJK language pick OR UI-scale change) */
    bool wantSkinReload;        /* the skin changed; shell calls
                                   gameFrontReloadSkins() after the frame */
} SettingsRenderCtx;

/* Render the shared Display tab (frame rate, window size, UI scale, letterbox,
 * full screen).  Window size and UI scale only apply in-game; their results
 * are returned via ctx->pendingZoom / ctx->wantAtlasRebuild for the shell to
 * act on after the frame, and the full screen pick likewise via
 * ctx->pendingFullScreen — the window must not be moved mid-frame. */
void imguiSettingsRenderDisplayTab(SettingsRenderCtx *ctx);

/* Render the shared Skin tab (the skin picker, tile detail, animation
 * smoothness, texture filter, fog of war style).  A skin or tile detail pick
 * is returned via ctx->wantSkinReload for the shell to act on after the
 * frame. */
void imguiSettingsRenderSkinTab(SettingsRenderCtx *ctx);

/* The 3D tab is offered wherever there is a 3D view to set: the desktop's
 * 3D build and the web client (src/wasm/web3d.c). */
#if defined(WINBOLO_SCENE3D) || defined(__EMSCRIPTEN__)
#define IMGUI_SETTINGS_3D_TAB 1
#else
#define IMGUI_SETTINGS_3D_TAB 0
#endif

#if IMGUI_SETTINGS_3D_TAB
/* Render the shared 3D Renderer tab: the tick for the 3D skin in the 2D view
 * (not on the web), the Enable 3D Renderer switch, then the 3D view's quality
 * and a plain list of the skins by name at the top, then the rest of the 3D
 * view's settings under headings.  Each setting applies and is saved as it is
 * changed; a skin pick is returned via ctx->wantSkinReload, as the Skin
 * tab's is.  Shown where the Display tab showed the 3D view's settings: not
 * on the touch layout. */
void imguiSettingsRender3dTab(SettingsRenderCtx *ctx);
/* The names of a Custom quality value's levels (scene3d_detail.h), in
   order, as the 3D tab's Quality details show them: written to out, which
   has room for 8; returns how many. */
int imguiSettings3dDetailLevelNames(int which, const char **out);
#endif

/* Render the shared Sound tab (sound toggles, volume, and the voice section).
 * Every control applies through its own setter as it is changed, so the shell
 * has nothing to act on afterwards. */
void imguiSettingsRenderSoundTab(SettingsRenderCtx *ctx);

/* Render the shared Game/HUD tab (scrolling behaviour, gunsight).  ctx->cs is
 * NULL pre-game; the toggles tolerate it. */
void imguiSettingsRenderGameHudTab(SettingsRenderCtx *ctx);

/* Render the shared Hosting tab (settings for a game hosted from the finder).
 * Shown in every settings shell; in the lobby of a game whose server runs here
 * the settings that server was started with are greyed (settings_locks.h).
 * Renders the port, spectator, map-upload,
 * replay-logging and visibility rows, with the apply-note last. */
void imguiSettingsRenderHostingTab(SettingsRenderCtx *ctx);

#if !defined(__EMSCRIPTEN__)
/* Render the Network tab (port mapping and NAT traversal on the desktop, and
 * the news popup) for the pre-game dialog and the lobby's panel.  The two
 * connection boxes are greyed in the lobby of a game hosted here. */
void imguiSettingsRenderNetworkTab(SettingsRenderCtx *ctx);
#endif

#if defined(__IPHONEOS__)
/* Render the General tab's crash reporting block (iOS). */
void imguiSettingsRenderCrashReporting(void);
#endif

/* Render the shared General tab (validated player name + WinBolo.net account).
 * On a successful name change it always persists via gameFrontSetPlayerName,
 * and updates the live sim too when ctx->cs is non-NULL. */
void imguiSettingsRenderGeneralTab(SettingsRenderCtx *ctx);

/* Seed the shared player-name edit buffer from the persisted name. Call when
 * opening a settings shell and after the pre-game modal rebuilds its context. */
void imguiSettingsSeedPlayerName(void);

/* Render the shared language picker (combo + info popup) into the current tab.
 * Each shell passes its own scanned entries and owns their lifecycle.  Sets
 * ctx->wantAtlasRebuild only when the pick changes the CJK font region. */
void imguiSettingsRenderLanguagePicker(LangFileEntry *entries, int count,
                                       SettingsRenderCtx *ctx);

/* Render the shared Controls tab content (the Set Keys button).  Sets
 * ctx->wantKeySetup when pressed; each shell launches key setup after the
 * frame in its own way.  In-game-only controls stay inline in that shell. */
void imguiSettingsRenderControlsTab(SettingsRenderCtx *ctx);

/* Render the shared Blocked players tab: the saved mute list with a switch
 * each for chat, voice and pings, Remove, an add-by-WinBolo.net-name field,
 * and the players seen this session with a Block button each. Every change
 * is saved and applied to a game in progress as it is made. */
void imguiSettingsRenderBlockedTab(SettingsRenderCtx *ctx);

#if defined(WINBOLO_VOICE)
/* Render the shared voice mode combo (off, push to talk, open mic).  The pick
 * applies through windowSetVoiceMode as it is made. */
void imguiSettingsVoiceModeCombo(float comboWidth);

/* Render the shared voice device combo — the microphone when recording is
 * true, the playback device when it is false.  Returns false having drawn
 * nothing where there is no device to choose between. */
bool imguiSettingsVoiceDeviceCombo(bool recording, float comboWidth);

/* Render the shared microphone gain slider. */
void imguiSettingsVoiceMicGainSlider(float sliderWidth);

/* Render the shared input level meter, with the transmitting / not
 * transmitting text beside it. */
void imguiSettingsVoiceLevelMeter(float barWidth);

/* Render the shared microphone test: the loopback button while it is idle,
 * and cancel plus the recording / playing progress while it runs. */
void imguiSettingsVoiceMicTest(float barWidth);
#endif

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_SETTINGS_H */
