/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          SDL3 ImGui Menu Bar
*Filename:      sdl3imgui.h
*Purpose:
*  C-compatible wrapper around the ImGui menu bar and
*  dialog panels rendered into the SDL3 window.  C++
*  implementation lives in sdl3imgui.cpp.
*
*  Include AFTER <SDL3/SDL.h> (sdl3draw.c already does this).
*********************************************************/

#ifndef SDL3IMGUI_H
#define SDL3IMGUI_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "platform_types.h"  /* PlayerBitMap */

struct ClientSim;

#ifdef __cplusplus
extern "C" {
#endif

/*********************************************************
*NAME:          sdl3ImguiSetup
*PURPOSE:
*  Initialise ImGui, attach the SDL3 + SDLRenderer3
*  backends to the given window and renderer.
*  Must be called after SDL_CreateWindow /
*  SDL_CreateRenderer.  Returns true on success.
*********************************************************/
bool sdl3ImguiSetup(SDL_Window *window, SDL_Renderer *renderer);

/* UI scale applied to the main ImGui context (font + style) in sdl3ImguiSetup. */
float sdl3ImguiGetUiScale(void);

/*********************************************************
*NAME:          sdl3ImguiPumpAndRender
*PURPOSE:
*  1. Drains the SDL event queue and forwards each event
*     to ImGui_ImplSDL3_ProcessEvent so mouse / keyboard
*     input reaches the menu bar.
*  2. Builds and renders a single ImGui frame containing
*     only the main menu bar (mirroring the Win32 menu).
*  Call this every frame immediately before
*  SDL_RenderPresent.
*********************************************************/
/*********************************************************
*NAME:          sdl3ImguiProcessEvents
*PURPOSE:
*  Drains the SDL event queue and forwards each event to
*  ImGui so that mouse/keyboard input reaches the menu bar.
*  MUST be called from the main thread only (SDL asserts
*  this). Call from the main event loop, NOT from a timer
*  callback thread.
*********************************************************/
void sdl3ImguiProcessEvents(struct ClientSim *cs);
void sdl3ImguiResetFrameState(void);

void sdl3ImguiPumpAndRender(struct ClientSim *cs);

/* The work sdl3ImguiPumpAndRender does that is not drawing, for a pass of
   the game loop that draws no frame: the preferences' trailing write, the
   per-frame mirrors of the sim, the Steam Input action set and the macOS
   menu bar refresh. sdl3ImguiPumpAndRender calls it first, so a loop calls
   one or the other on a pass, never both. Starts no ImGui frame, queues no
   ImGui input and touches no renderer. */
void sdl3ImguiPumpNoDraw(struct ClientSim *cs);

/* True when at least one pop-out window of the game (a panel, the map
   overview, a scenario panel or the Scenario Text window) is open, shown
   and not minimised. Pop-outs are drawn and presented by
   sdl3ImguiPumpAndRender, so while this is true the game loop must keep
   drawing frames even when the game window is minimised. Always false
   where there are no pop-outs (the web, iOS, Android). */
bool sdl3ImguiAnyPopoutVisible(void);

void sdl3ImguiClearNavFocus(void);

/*********************************************************
*NAME:          sdl3ImguiNewGame
*PURPOSE:
*  Drops what the last game left in the draw, ImGui and
*  input state as a game view opens: the build selection
*  and build target, an unanswered alliance request, the
*  full screen map's camera and the tablet overlay's
*  message and armour tracking. Runs on the main thread.
*********************************************************/
void sdl3ImguiNewGame(struct ClientSim *cs);
void sdl3ImguiForwardEvent(const void *event);
bool sdl3ImguiWantCaptureMouse(void);
/* WantCaptureMouse, less the wheel over a scenario window frame's bar or
   grip, which goes to the game. */
bool sdl3ImguiWheelCapturedByUi(void);
/* Whether the pointer, where it is now, is over an ImGui window on screen —
   what WantCaptureMouse will say once the next NewFrame has seen it. */
bool sdl3ImguiMouseOverWindow(void);
bool sdl3ImguiIsDialogOpen(void);

/*********************************************************
*NAME:          sdl3ImguiSetExtraRenderCallback
*PURPOSE:
*  Register a callback that is invoked during each ImGui
*  frame, after the menu bar and info panels but before
*  EndFrame/Render.  Used by Android/iOS to inject the
*  players panel into the ImGui frame.  Pass NULL to clear.
*********************************************************/
typedef void (*sdl3ImguiExtraRenderFn)(struct ClientSim *cs);
void sdl3ImguiSetExtraRenderCallback(sdl3ImguiExtraRenderFn fn);

/*********************************************************
*NAME:          sdl3ImguiSetDialogFrameWait
*PURPOSE:
*  Sets the wait that every dialog's own loop makes after
*  its present on the desktop (dialogFrameCapEnd in
*  dialogs/imgui_dialog_utils.h). The desktop game calls it
*  once at startup with the Frame rate setting's wait, so a
*  dialog opened during a game is paced when the setting has
*  turned vsync off. Nothing else calls it; without a call,
*  or with NULL, a dialog's loop makes only the fallback wait
*  (frame_fallback.h), which waits only when the present did
*  not. Has no effect on Android, iOS and the web, whose
*  dialog loops have a wait of their own.
*********************************************************/
void sdl3ImguiSetDialogFrameWait(void (*fn)(void));

/*********************************************************
*NAME:          sdl3ImguiCleanup
*PURPOSE:
*  Shutdown ImGui backends and destroy the ImGui context.
*********************************************************/
void sdl3ImguiCleanup(void);
/* True from the game window's setup to sdl3ImguiCleanup: a game is up, and
   none of the screens outside one is. */
bool sdl3ImguiIsGameWindowUp(void);
/* Writes the WINBOLO_DEBUG_SHOTS pictures; does nothing without the
   variable. Called just before the in-game frame is presented. */
void sdl3ImguiDebugShots(struct ClientSim *cs);
#if defined(WINBOLO_SCENE3D) && defined(WINBOLO_DEBUG_SWITCHES)
/* While those pictures have the 3D view setting and the camera's slide
   changed: true, with the values they found, which are the ones to save. */
bool sdl3ImguiDebugViewHeld(bool *view3d, float *slide);
#endif
/* True while a running game is about to open in the 3D view and has not yet:
   the frame loop leaves the classic picture out of that frame. */
bool sdl3ImguiView3dAboutToOpen(struct ClientSim *cs);

/*********************************************************
*NAME:          sdl3ImguiDestroyPopOuts
*PURPOSE:
*  Destroy every pop-out window with its renderer and ImGui
*  context. Process exit only: sdl3ImguiCleanup runs at the
*  end of every game and only hides them, because destroying
*  a Metal renderer while the main window is still presenting
*  crashes the Steam overlay. Call after sdl3ImguiCleanup.
*********************************************************/
void sdl3ImguiDestroyPopOuts(void);

/*********************************************************
*NAME:          sdl3ImguiShowSysInfo / ShowNetInfo / ShowGameInfo
*PURPOSE:
*  Open (true) or close (false) the corresponding info
*  window.  May be called from menu command handlers
*  instead of creating separate dialog windows.
*********************************************************/
void sdl3ImguiShowSysInfo(bool open);
void sdl3ImguiShowNetInfo(bool open);
void sdl3ImguiShowGameInfo(bool open);
void sdl3ImguiShowSendMsg(bool open);
/* What Ctrl/Cmd+M does. Opens or brings forward the Send Message pop-out, or
 * the in-window panel the full screen map draws, with the caret in its box,
 * and never closes either: the key press lands on the main window, so a
 * toggle would close the window the player meant to bring forward. */
void sdl3ImguiSendMsgShortcut(void);
/* What a click on the macOS menu bar's ticked Players > Send Message item
 * does: closes the in-window panel when it is open, else the same as
 * sdl3ImguiSendMsgShortcut. */
void sdl3ImguiSendMsgMenuItem(void);
void sdl3ImguiShowMapOverview(bool open);
/* In-window Map Overview: the map fills the game window and the window goes
 * fullscreen. Desktop only, like the pop-out above. */
void sdl3ImguiShowOverviewInWindow(bool active);
/* The one full screen command. In a game it is the full screen map above, or
 * with the 3D view up that view in the full screen layout, and either carries
 * the window full screen with it; outside one there is no map to show, so it
 * is the plain app full screen flag. Alt+Enter and the macOS Window menu item
 * both come through here so the two routes cannot drift. */
void sdl3ImguiToggleFullScreen(struct ClientSim *cs);
void sdl3ImguiShowPlayersPanel(bool open);

/* The saved mute list (client_frontend/mute_session.h) against the slots this
 * file mirrors. sdl3ImguiSyncMutes applies the list to whoever holds each
 * slot now; every game loop's pump and the lobby frame call it.
 * sdl3ImguiPlayerSavedMutes answers the SAVED_MUTE_* parts on in the entry
 * that applies to a slot's player: 0 when there is none, the slot is empty
 * or it holds a bot. sdl3ImguiSetPlayerSavedMute turns the named parts of
 * that player's entry on or off, saves the list and applies it at once;
 * false for an empty slot, a bot, or a list that could not take the
 * change. sdl3ImguiSetPlayerGameMute is what a caller does then: it turns
 * the named parts on or off for the player in that slot for this game only
 * (a bot's pings, or a player the full list has no room for), and the
 * player's muted toggles say in their tooltip that the list is full. */
#define SAVED_MUTE_CHAT  0x1u
#define SAVED_MUTE_VOICE 0x2u
#define SAVED_MUTE_PINGS 0x4u
#define SAVED_MUTE_ALL   (SAVED_MUTE_CHAT | SAVED_MUTE_VOICE | SAVED_MUTE_PINGS)
struct ClientSim;
void     sdl3ImguiSyncMutes(struct ClientSim *cs);
unsigned sdl3ImguiPlayerSavedMutes(unsigned char playerNum);
bool     sdl3ImguiSetPlayerSavedMute(struct ClientSim *cs,
                                     unsigned char playerNum,
                                     unsigned parts, bool on);
void     sdl3ImguiSetPlayerGameMute(struct ClientSim *cs,
                                    unsigned char playerNum,
                                    unsigned parts, bool on);
void sdl3ImguiTogglePlayersPanel(void);
/* Whether the players panel is showing, docked or popped out. */
bool sdl3ImguiPlayersPanelShown(void);
/* The macOS native WinBolo menu's Pause Game item: does what the in-window
 * item does, pausing or resuming a single player game, or in a network game
 * sending the player's pause or resume. Does nothing where the item is
 * hidden or greyed. keyRepeat is true when the item was chosen by a held
 * key equivalent repeating; a network game ignores such a repeat. */
void sdl3ImguiTogglePauseGame(struct ClientSim *cs, bool keyRepeat);

/* True iff the corresponding info / send-message popout is currently
 * open. On desktop the popout lives in its own native window; on the
 * web / Android / iOS / tablet builds it lives inline in the ImGui
 * frame. The wrappers above hide that split — these accessors return
 * the matching open-state from the same branch. */
bool sdl3ImguiIsSysInfoOpen(void);
bool sdl3ImguiIsNetInfoOpen(void);
bool sdl3ImguiIsGameInfoOpen(void);
bool sdl3ImguiIsSendMsgOpen(void);
/* The map overview is a desktop-only pop-out with no in-window twin, so it
 * always reports closed in tablet mode. */
bool sdl3ImguiIsMapOverviewOpen(void);
bool sdl3ImguiIsOverviewInWindowOpen(void);
/* False while the connected server withholds the map overview from this
 * player, as last read at the start of the frame. */
bool sdl3ImguiIsOverviewOffered(void);

/* True while keyboard focus is on a window the player drives the game
 * from: the main window, or the Map Overview pop-out. The other pop-outs
 * are deliberately excluded — typing in Send Message must never steer the
 * tank. */
bool sdl3ImguiGameInputWindowHasFocus(void);

/*********************************************************
*NAME:          sdl3ImguiAllianceReqInCooldown
*PURPOSE:
*  Is an alliance-request cooldown currently active? Mirrors
*  the in-window Players menu's gating so the native macOS
*  menu items grey out identically.
*********************************************************/
bool sdl3ImguiAllianceReqInCooldown(void);

/*********************************************************
*NAME:          sdl3ImguiNoteAllianceRequested
*PURPOSE:
*  Mark an alliance request as just-fired. Starts the
*  standard cooldown window; the matching menu items will
*  report inCooldown=true until it elapses.
*********************************************************/
void sdl3ImguiNoteAllianceRequested(void);

/*********************************************************
*NAME:          sdl3ImguiShowAllianceRequest
*PURPOSE:
*  Open the "Alliance Request" modal.  playerName is the
*  requester; playerNum is passed to netAllianceAccept()
*  if the user clicks Accept.  Safe to call from the game
*  logic thread (state is set; modal opens next frame).
*********************************************************/
void sdl3ImguiShowAllianceRequest(const char *playerName,
                                  unsigned char playerNum);

/*********************************************************
*NAME:          sdl3ImguiShowKeySetup
*PURPOSE:
*  Open the Key Setup modal dialog allowing the user to
*  rebind all game keys.  Keyboard and mouse events are
*  fully consumed by the modal until it is dismissed.
*********************************************************/
void sdl3ImguiShowKeySetup(void);

/*********************************************************
*NAME:          sdl3ImguiShowSettings
*PURPOSE:
*  Toggle the Settings panel.  Collects display, label,
*  sound, message, and player options into one window.
*  On mobile this is the primary way to access settings
*  since there is no menu bar.
*********************************************************/
void sdl3ImguiShowSettings(void);

/*********************************************************
*NAME:          sdl3ImguiOpenSettings
*PURPOSE:
*  Open the Settings panel, or bring it to the front when
*  it is already open; never closes it. The Settings key
*  (Ctrl+comma, Cmd+comma on Apple), the WinBolo menu item
*  that shows that key and the macOS Preferences item call
*  this. Outside a game, on the welcome screen, it asks the
*  welcome screen for its Settings dialog instead; on the
*  other screens before a game it does nothing.
*********************************************************/
void sdl3ImguiOpenSettings(void);

void sdl3ImguiShowAbout(void);
void sdl3ImguiShowChangeName(void);

/* Thin int-parameter wrappers used by the native macOS menu bar so the
 * .mm file doesn't need to pull in bolo enum / dialog-utils headers. */
void sdl3ImguiSetZoom(int zoom);
void sdl3ImguiSetMessageLabelLen(struct ClientSim *cs, int len);
void sdl3ImguiSetTankLabelLen(struct ClientSim *cs, int len);

/*********************************************************
*NAME:          sdl3ImguiStopBrain
*PURPOSE:
*  Stop whichever brain (Lua or ONNX) is currently running.
*  No-op if none is running. Called from the macOS native
*  Brains > Manual menu item.
*********************************************************/
void sdl3ImguiStopBrain(void);

/*********************************************************
*NAME:          sdl3ImguiStartBrain
*PURPOSE:
*  Start the brain at index `idx`. Routes to luaBrainStart()
*  for Lua brains and mlBrainStartSingleton() for ONNX brains;
*  also resets the brain-settings descriptor so a re-open of
*  the Settings dialog rebuilds it for the new brain. No-op
*  if idx is out of range or the brain has no path.
*********************************************************/
void sdl3ImguiStartBrain(int idx, struct ClientSim *cs);

/*********************************************************
*NAME:          sdl3ImguiShowBrainSettings
*PURPOSE:
*  Open the brain-settings dialog. Re-fetches the settings
*  descriptor so values reflect the currently-running brain.
*  Called from the macOS native Brains > Settings menu item.
*********************************************************/
void sdl3ImguiShowBrainSettings(void);

/*********************************************************
*NAME:          sdl3ImguiToggleScnPanelShown
*PURPOSE:
*  Show or hide one script's scenario panel, or the Scenario
*  Text window, the toggle the Brains > Info Overlay checkbox
*  makes. owner is the script's position on the round's list,
*  or one past the last script's for the Scenario Text
*  window. No-op for an owner with no panel this round.
*  Called from the macOS native menu's Info Overlay rows.
*********************************************************/
void sdl3ImguiToggleScnPanelShown(int owner);

/*********************************************************
*NAME:          sdl3ImguiWantsKeyboard
*PURPOSE:
*  Returns true when ImGui has an active text input widget
*  (e.g. the Send Message box).  input.c checks this before
*  polling GetAsyncKeyState() so game keys are suppressed
*  while the user is typing.
*********************************************************/
bool sdl3ImguiWantsKeyboard(void);

/*********************************************************
*NAME:          sdl3ImguiPhotoModeOn / sdl3ImguiPhotoModeOffered
*               / sdl3ImguiPhotoModeEnter
*PURPOSE:
*  The 3D view's photo mode (scene3d_photo.h). On: it is
*  up, and has every key, button and stick. Offered: it can
*  be had in the game as it stands now. Enter: puts it up
*  from a menu (the pause menu's button), or says in a line
*  why it cannot be had. A build without the 3D view has
*  none of it.
*********************************************************/
bool sdl3ImguiPhotoModeOn(void);
bool sdl3ImguiPhotoModeOffered(void);
void sdl3ImguiPhotoModeEnter(void);

/*********************************************************
*NAME:          sdl3ImguiSetPlayer / ClearPlayer / SetPlayerCheckState
*PURPOSE:
*  Update the Players menu state.  Called from the frontend
*  callbacks (frontEndSetPlayer etc.) in winbolo.c so that
*  the ImGui Players menu reflects the current player list.
*  playerNum is 0-based (player01 == 0).
*********************************************************/
void sdl3ImguiSetPlayer(unsigned char playerNum, const char *name, const char *countryCode);
void sdl3ImguiClearPlayer(unsigned char playerNum);
void sdl3ImguiSetPlayerCheckState(unsigned char playerNum, bool isChecked);
void sdl3ImguiUpdatePlayerMeta(unsigned char playerNum, uint16_t ping,
                               uint8_t clientType, uint8_t clientFlags);
void sdl3ImguiUpdatePlayerFlags(unsigned char playerNum, uint8_t clientType, uint8_t clientFlags);
/* Ping-only counterpart called from the per-tick snapshot apply path —
 * preserves the cached clientType/clientFlags that the full meta
 * updater would otherwise overwrite. */
void sdl3ImguiUpdatePlayerPing(unsigned char playerNum, uint16_t ping);

/*********************************************************
*NAME:          sdl3ImguiGetPlayerName
*PURPOSE:
*  The display name last pushed for a player slot, or ""
*  when the slot is empty or out of range. Same mirror the
*  Players menu draws from, so it tracks in-game name
*  changes. Never NULL; the pointer stays valid until the
*  next update for that slot.
*********************************************************/
const char *sdl3ImguiGetPlayerName(unsigned char playerNum);

/*********************************************************
*NAME:          sdl3ImguiGetSteamIcon
*PURPOSE:
*  Returns the SDL_Texture for the Steam icon.  Loads the SVG
*  lazily on first call.  Returns NULL if it could not be loaded.
*  (The WBN-verified shield is drawn procedurally, not from a
*  texture — see imguiShieldBadge.)
*********************************************************/
SDL_Texture *sdl3ImguiGetSteamIcon(void);

/*********************************************************
*NAME:          sdl3ImguiSpeakerIconTexture
*PURPOSE:
*  Returns the speaker icon (data/ui/speaker.svg) for the
*  active renderer, white on transparent for tinting.
*  Loads the icons lazily on first call. Available in every
*  build, voice or not. Returns NULL if it could not be
*  loaded.
*********************************************************/
SDL_Texture *sdl3ImguiSpeakerIconTexture(void);

/*********************************************************
*NAME:          sdl3ImguiGetBotIconSurface
*PURPOSE:
*  Returns the chip icon — the badge shown for a computer
*  player — as an SDL_Surface, renderer-free, so the
*  tank-label caches can texture it on whichever renderer
*  hosts them.
*
*  isAlly picks the artwork: the green chip for a player
*  allied with this client, the red one otherwise. The two
*  are separate files drawn as authored, not one shape
*  recoloured, and they keep their own colours — a tank
*  label alpha-mods its icon but never colour-mods it, the
*  same reason a country flag stays coloured out on the map.
*
*  Owned by this module; do not destroy. Both are loaded
*  lazily on first call and freed once in sdl3ImguiCleanup.
*  Returns NULL if the SVG could not be loaded.
*********************************************************/
SDL_Surface *sdl3ImguiGetBotIconSurface(bool isAlly);

/*********************************************************
*NAME:          sdl3ImguiCreateBotIconSurface
*PURPOSE:
*  The same chip as sdl3ImguiGetBotIconSurface, rasterized
*  afresh at size by size pixels (RGBA32), for a picture
*  bigger than the tank label's, such as the flag a bot's
*  tank flies in the 3D view. The caller owns what comes
*  back and destroys it. NULL if the SVG could not be
*  loaded.
*********************************************************/
SDL_Surface *sdl3ImguiCreateBotIconSurface(bool isAlly, int size);

/*********************************************************
*NAME:          sdl3ImguiPlayerIsAlly
*AUTHOR:        Andrew Roth
*CREATION DATE: 12/9/26
*LAST MODIFIED: 12/9/26
*PURPOSE:
* Is that player allied with this client? Answered from a mirror refreshed
* once a frame in sdl3ImguiPumpAndRender, so callers with no ClientSim can
* ask — the tank labels on the map are why it exists: they pick a bot's chip
* by it and are handed a player number and a font, nothing more.
*
* False for your own slot, and false with no game running.
*
*ARGUMENTS:
* playerNum - the slot to ask about
*********************************************************/
bool sdl3ImguiPlayerIsAlly(unsigned char playerNum);

#if defined(WINBOLO_VOICE)
/* Which voice glyph to rasterize. The shape says which end the state belongs
   to, the same way it does in the players panel: a speaker for what is played
   here, a microphone for what is captured at the other end. */
typedef enum {
    MIC_GLYPH_MIC,
    MIC_GLYPH_MIC_MUTED,
    MIC_GLYPH_SPEAKER,
    MIC_GLYPH_SPEAKER_MUTED
} MicIconGlyph;

/*********************************************************
*NAME:          sdl3ImguiCreateMicIconSurface
*PURPOSE:
*  Rasterizes one voice glyph at exactly the pixel size
*  asked for, for the two places that draw these from C at a
*  size that follows the window: the game view's own mute
*  indicator and the on-map tank labels. Neither wants any
*  scaling at draw time — the barred glyphs cut their slash
*  with a gap about a unit wide in the SVG's 24-unit
*  viewBox, and a downscale averages it away.
*
*  Unlike the …Get…Surface accessors above, the surface is
*  the CALLER'S: destroy it with SDL_DestroySurface once it
*  has been textured. size is clamped to a legible range.
*  Returns NULL if the SVG could not be loaded.
*
*ARGUMENTS:
*  glyph - which of the four to draw
*  size  - wanted width and height in pixels
*********************************************************/
SDL_Surface *sdl3ImguiCreateMicIconSurface(MicIconGlyph glyph, int size);

/*********************************************************
*NAME:          sdl3ImguiPlayerFlags
*PURPOSE:
*  Returns the cached PLAYER_FLAG_* bits for a slot, as the
*  server last published them, so a drawer outside this file
*  can resolve a player's voice state the way the players
*  panel does. Returns 0 for an out-of-range slot.
*
*ARGUMENTS:
*  playerNum - slot to read
*********************************************************/
uint8_t sdl3ImguiPlayerFlags(unsigned char playerNum);

/*********************************************************
*NAME:          sdl3ImguiPlayerIsSelf
*PURPOSE:
*  Returns true if the slot is the local player's. The slot
*  is read once a frame in sdl3ImguiPumpAndRender, which is
*  the only place with a ClientSim to ask; until the first
*  read, and whenever that runs without one, the answer is
*  false for every slot rather than for slot 0 by accident.
*
*ARGUMENTS:
*  playerNum - slot to test
*********************************************************/
bool sdl3ImguiPlayerIsSelf(unsigned char playerNum);
#endif

/*********************************************************
*NAME:          sdl3ImguiPlayerIsBot
*PURPOSE:
*  Returns true if the given player slot is flagged as a
*  bot (PLAYER_FLAG_BOT) in the cached player list.
*********************************************************/
bool sdl3ImguiPlayerIsBot(unsigned char playerNum);

/*********************************************************
*NAME:          sdl3ImguiPlayerCountry
*PURPOSE:
*  The two-letter country the given player slot is known
*  by in the cached player list (the same the players
*  panel draws a flag for), lower case, into out. False,
*  with out empty, for an empty slot or a country not
*  known: none given, or the unknown "XX".
*********************************************************/
bool sdl3ImguiPlayerCountry(unsigned char playerNum, char out[3]);

/* Whether tank labels are the long kind, name and location. The bot chip
 * beside a name rides with the location: a short label is the bare name
 * for a person and a bot alike. */
bool sdl3ImguiTankLabelsLong(void);

/*********************************************************
*NAME:          sdl3ImguiScnPanelShown
*PURPOSE:
*  Whether the scenario has a panel to show: a list on
*  the ClientSim with at least one primitive in it. The
*  desktop window and the tablet slot both draw only when
*  this is true.
*********************************************************/
bool sdl3ImguiScnPanelShown(struct ClientSim *cs);

/*********************************************************
*NAME:          sdl3ImguiScnPanelDraw
*PURPOSE:
*  Draws the scenario panel's list into the current ImGui
*  window, as a square of the given side with its top-left
*  at (originX, originY) in screen pixels. The list is
*  scaled so its 128 units fill the side.
*
*  alpha fades what the scenario drew, from 0 to 1. With
*  backing set, the panel's dim backing is drawn under the
*  list at the same alpha; the desktop window leaves it off
*  because its window background is that backing.
*
*  Draws nothing when sdl3ImguiScnPanelShown is false.
*********************************************************/
void sdl3ImguiScnPanelDraw(struct ClientSim *cs, float originX, float originY,
                           float side, float alpha, bool backing);

#if defined(WINBOLO_SCENE3D)
/*********************************************************
*NAME:          sdl3ImguiScnNeedleTargets
*PURPOSE:
*  The places the scenario panels' needle_to primitives
*  point at right now, for the 3D view to show as well:
*  each script's panel in turn, in list order, up to max of
*  them. Answers how many were written; 0 with no ClientSim
*  or no needle_to on any panel.
*********************************************************/
struct ScnPanelNeedleTarget;
int sdl3ImguiScnNeedleTargets(struct ClientSim *cs,
                              struct ScnPanelNeedleTarget *out, int max);
#endif

/*********************************************************
*NAME:          sdl3ImguiGetPlatformIcon
*PURPOSE:
*  Returns the SDL_Texture for the platform icon matching
*  clientType (a CLIENT_TYPE_* enum value). Loads the SVGs
*  lazily on first call. Returns NULL for CLIENT_TYPE_UNKNOWN
*  or out-of-range values. CLIENT_TYPE_WEB falls back to the
*  globe icon since no dedicated web.svg exists.
*********************************************************/
SDL_Texture *sdl3ImguiGetPlatformIcon(uint8_t clientType);

/*********************************************************
*NAME:          renderPlayerName
*PURPOSE:
*  Renders a player name with its decorations as a single
*  inline ImGui run: platform icon (gold-tinted if supporter)
*  then WBN verified shield then Steam icon to the left of
*  the name, optional country flag to the right when
*  showCountry is true and countryCode is a real ISO 3166
*  alpha-2 code. Steam badge surfaces for either a
*  WBN-linked Steam account or a player running the Steam
*  build of the client (intentional widening: previously
*  WBN-link only).
*
*ARGUMENTS:
*  name        - UTF-8 NUL-terminated display name. NULL or
*                "" emits just the icon sequence (icon-only
*                mode) — useful for surfaces that render the
*                name via their own widget (Selectable,
*                TextColored, etc.). In that mode
*                countryCode/showCountry are ignored.
*  flags       - PLAYER_FLAG_* bits (see players.h)
*  clientType  - CLIENT_TYPE_* enum — drives platform icon.
*                CLIENT_TYPE_UNKNOWN renders no platform icon.
*  countryCode - 2-letter ISO 3166 code, "" or "XX" for
*                unknown
*  showCountry - whether to render the country flag
*********************************************************/
void renderPlayerName(const char *name, uint8_t flags, uint8_t clientType,
                      const char *countryCode, bool showCountry);

/*********************************************************
*NAME:          RenderPlayerNameOpts
*AUTHOR:        Andrew Roth
*CREATION DATE: 12/9/26
*LAST MODIFIED: 14/9/26
*PURPOSE:
* The optional, per-call choices renderPlayerNameEx offers, in one struct so
* that a caller says everything it wants in the call itself.
*
* A struct and not two more parameters because this header has C linkage, so
* a default argument will not compile and every new choice would otherwise
* have to be spelled out at all seven call sites. Callers pass NULL for the
* plain behaviour, and the next flag added here changes neither the
* signature nor any call site that does not want it.
*
*ARGUMENTS:
* botIsAlly  - true draws the green bot chip instead of the red one. Which
*              chip a bot gets is the caller's to know: renderPlayerNameEx is
*              given a player's flags, not their slot, so it cannot work out
*              who is allied with whom, while the players panel and the
*              in-game player menu already compute that for the mark they
*              draw in front of the name. The green and red chips are
*              separate artwork, drawn as authored rather than one shape
*              recoloured: each is gold pins around a dark body with a
*              coloured die, and a tinted silhouette loses all of it.
* keepIconY  - true holds every badge in the run at the y the call started
*              at, instead of snapping back to the line's top on each
*              SameLine. For a caller that centres the run inside a row
*              taller than the icons: on the line's top the first icon lands
*              on the row's midline and the rest sit above it. A caller that
*              starts its run at the line's top sees no difference.
*********************************************************/
typedef struct RenderPlayerNameOpts {
    bool botIsAlly;   /* green chip rather than red for a bot */
    bool keepIconY;   /* hold every badge at the starting y */
} RenderPlayerNameOpts;

/*********************************************************
*NAME:          renderPlayerNameEx
*AUTHOR:        Andrew Roth
*CREATION DATE: 12/9/26
*LAST MODIFIED: 14/9/26
*PURPOSE:
* renderPlayerName with the per-call choices in RenderPlayerNameOpts. This
* is where the drawing actually happens; renderPlayerName is the same call
* with no options.
*
*ARGUMENTS: as renderPlayerName, plus
*  opts - the choices for this call, or NULL for both false
*********************************************************/
void renderPlayerNameEx(const char *name, uint8_t flags, uint8_t clientType,
                        const char *countryCode, bool showCountry,
                        const RenderPlayerNameOpts *opts);

/* The three toggles on another player's row, shared by the lobby's player
 * list and the in-game players panel so the two look and behave alike: chat,
 * voice and pings, in that order. Each is a button `hitW` x `hitH` (either
 * may be 0, meaning `size`) with its icon, `size` square, centred in it, so a
 * caller can give a touch screen a bigger target than the icon. While a part
 * reaches you the icon is grey; while you have muted it, it is a red badge
 * with the glyph struck through. The tooltip names the state and what a
 * click does. A click turns that part of the player's entry in the saved
 * mute list (sdl3ImguiSetPlayerSavedMute) on or off. Each is an ordinary
 * item, so a controller can move to it and press it. Draws only; the caller
 * owns layout (SameLine, cursor positioning). */

/*********************************************************
*NAME:          renderPlayerChatMuteCell
*PURPOSE:
*  The chat toggle: a speech bubble, grey while their chat
*  shows, the red badge while you have muted it. The own row
*  and a bot's row get a blank of the same size.
*ARGUMENTS:
*  cs          - client sim, for the chat mute in force
*  playerNum   - player slot; also keys the ImGui id
*  clientFlags - that player's PLAYER_FLAG_* bits (BOT)
*  isSelf      - true when playerNum is the local player
*  size        - icon edge length in pixels
*  hitW, hitH  - the button's size, at least `size`
*********************************************************/
void renderPlayerChatMuteCell(struct ClientSim *cs, int playerNum,
                              uint8_t clientFlags, bool isSelf, float size,
                              float hitW, float hitH);

#if defined(WINBOLO_VOICE)
/*********************************************************
*NAME:          renderPlayerMicCell
*PURPOSE:
*  The voice toggle. Its icon reflects the player's voice
*  state, resolved in precedence order (muted by this
*  client, voice switched off on the own row, no microphone,
*  talking, muted their own microphone, idle), with a tooltip
*  naming that state and what a click does. A talking
*  player's speaker is drawn dim and filled from the bottom,
*  in the talking colour, to how loud they are right now —
*  the glyph is the meter, so a filled cell is the same size
*  as an empty one. Muted by this client is the red badge.
*
*  The shape says which end the state belongs to. A speaker
*  for the states about playback here — a remote player
*  idle, talking, or muted by this client, which is what
*  clicking the cell changes — and a microphone for the two
*  about capture at the other end, no microphone and muted
*  their own. Every state on the local player's own row is
*  about this client's own capture, so that row is
*  microphones throughout, and a click there turns this
*  client's own microphone off and on.
*
*ARGUMENTS:
*  cs          - client sim, for the server-side mute send
*  playerNum   - player slot (0..MAX_PLAYERS-1); also keys
*                the ImGui id so each row's button is unique
*  clientFlags - that player's PLAYER_FLAG_* bits (HAS_MIC,
*                VOICE_MUTED, BOT)
*  talkingMap  - PlayerBitMap of players producing voice now
*  isSelf      - true when playerNum is the local player
*  size        - icon edge length in pixels
*  hitW, hitH  - the button's size, at least `size`
*  showNoMic   - whether a remote player with no microphone
*                gets a glyph. False leaves that cell blank,
*                holding its width; a player muted by this
*                client is drawn either way.
*********************************************************/
void renderPlayerMicCell(struct ClientSim *cs, int playerNum, uint8_t clientFlags,
                         PlayerBitMap talkingMap, bool isSelf, float size,
                         float hitW, float hitH, bool showNoMic);
#endif

/*********************************************************
*NAME:          renderPlayerPingMuteCell
*PURPOSE:
*  The smart-ping toggle: hides or shows that player's smart
*  pings for this client, locally and on the server
*  (CMD_PLAYER_PING_MUTE). A player's goes into the saved
*  list; a bot's lasts for this game only. Independent of the
*  voice mute, so it is not inside the WINBOLO_VOICE test.
*  The local player's own row draws a blank of the same size
*  — you always see your own pings.
*ARGUMENTS:
*  cs        - client sim, for the server-side mute send and
*              the reflected client-side muted state
*  playerNum - player slot; also keys the ImGui id
*  isSelf    - true when playerNum is the local player
*  size      - icon edge length in pixels
*  hitW, hitH - the button's size, at least `size`
*********************************************************/
void renderPlayerPingMuteCell(struct ClientSim *cs, int playerNum, bool isSelf,
                              float size, float hitW, float hitH);

/* The size the badge run beside a player name draws at — the platform icon,
 * the WBN shield, the Steam mark, the bot chip, the smart-ping mute cell and
 * the mic cell. One font size, which is what the config cog beside the run
 * and the tank badge in front of it already use, so every glyph on the row
 * comes out the same height at every UI scale. Call inside a frame: it reads
 * the active context's font, so the lobby's dialog context and the in-game
 * one each get their own. */
float sdl3ImguiWbnIconPx(void);

/* The country flag's drawn size in that same run. A flag is wider than it is
 * tall, so it keeps its own proportion rather than going square: the 16x11
 * artwork scaled by whatever sdl3ImguiWbnIconPx is against a 14 px badge.
 * Either out pointer may be NULL. */
void sdl3ImguiFlagSize(float *outW, float *outH);

/* Draws the country flag for an alpha-2 code and, on hover, a localized
 * country-name tooltip. Returns true iff a flag image was drawn (false for
 * the "XX" sentinel, a null/too-short code, or a missing SVG). Caller owns
 * layout (SameLine, cursor positioning). */
bool drawCountryFlagWithTip(const char *countryCode);

#ifdef __cplusplus
}
#endif

#endif /* SDL3IMGUI_H */
